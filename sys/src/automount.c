/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             automount.c
 * PURPOSE:          Give a drive letter to ReiserFS volumes as they arrive.
 *
 * Windows does not give a letter to partitions of a type it does not know, such as
 * the Linux ones.  When a volume arrives, this file reads its super block and, if it
 * is a ReiserFS one, asks the mount manager for the next free letter.  The mount
 * manager keeps an existing letter, and gives none to a volume whose letter the user
 * has removed.  Nothing is written to the volume.
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"
#include <initguid.h>
#include <wdmguid.h>
#include <mountmgr.h>

/* GLOBALS ******************************************************************/

extern PRFSD_GLOBAL RfsdGlobal;

/* DEFINITIONS **************************************************************/

#define AUTOMOUNT_TRIES         5
#define AUTOMOUNT_DELAY         (-10 * 1000 * 1000)     // 1 second
#define AUTOMOUNT_READ_SIZE     4096                    // a multiple of every sector size
#define AUTOMOUNT_NAME_SIZE     512

typedef struct _RFSD_ARRIVAL {
    PIO_WORKITEM    WorkItem;
    UNICODE_STRING  VolumeName;     // The characters follow the structure
} RFSD_ARRIVAL, *PRFSD_ARRIVAL;

static PVOID    AutoMountEntry;     // Plug and play registration
static KEVENT   AutoMountStop;      // Set when the driver is about to unload
static KEVENT   AutoMountIdle;      // Set when AutoMountPending is zero
static LONG     AutoMountPending;   // Work items not finished, plus one until the stop

DRIVER_NOTIFICATION_CALLBACK_ROUTINE RfsdVolumeArrival;
IO_WORKITEM_ROUTINE RfsdAutoMountWorker;
static NTSTATUS RfsdAssignDriveLetter(IN PUNICODE_STRING VolumeName);
static NTSTATUS RfsdProbeVolume(IN PDEVICE_OBJECT Volume);
static BOOLEAN RfsdRefusesLetter(IN PDEVICE_OBJECT Volume);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(INIT, RfsdStartAutoMount)
#pragma alloc_text(PAGE, RfsdStopAutoMount)
#pragma alloc_text(PAGE, RfsdVolumeArrival)
#pragma alloc_text(PAGE, RfsdAutoMountWorker)
#pragma alloc_text(PAGE, RfsdAssignDriveLetter)
#pragma alloc_text(PAGE, RfsdProbeVolume)
#pragma alloc_text(PAGE, RfsdRefusesLetter)
#endif

/* FUNCTIONS ****************************************************************/

static VOID
RfsdAutoMountDone (VOID)
{
    if (InterlockedDecrement(&AutoMountPending) == 0) {
        KeSetEvent(&AutoMountIdle, IO_NO_INCREMENT, FALSE);
    }
}

/*
 * Watch for volumes, including those already present.  Without the notification the
 * driver still works: letters can be given by hand.
 */
VOID
RfsdStartAutoMount (VOID)
{
    NTSTATUS Status;

    KeInitializeEvent(&AutoMountStop, NotificationEvent, FALSE);
    KeInitializeEvent(&AutoMountIdle, NotificationEvent, FALSE);
    AutoMountPending = 1;

    Status = IoRegisterPlugPlayNotification(
        EventCategoryDeviceInterfaceChange,
        PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES,
        (PVOID) &MOUNTDEV_MOUNTED_DEVICE_GUID,
        RfsdGlobal->DriverObject,
        RfsdVolumeArrival,
        NULL,
        &AutoMountEntry );

    if (!NT_SUCCESS(Status)) {
        AutoMountEntry = NULL;
        RfsdPrint((DBG_ERROR, "RfsdStartAutoMount: no notification, status %xh\n", Status));
    }
}

/*
 * The registration holds a reference on the driver object, so this must be called
 * before the driver is asked to unload and not from DriverUnload.
 */
VOID
RfsdStopAutoMount (VOID)
{
    PAGED_CODE();

    if (AutoMountEntry) {
        // No callback runs any more when this returns
        IoUnregisterPlugPlayNotificationEx(AutoMountEntry);
        AutoMountEntry = NULL;
    }

    KeSetEvent(&AutoMountStop, IO_NO_INCREMENT, FALSE);
    RfsdAutoMountDone();
    KeWaitForSingleObject(&AutoMountIdle, Executive, KernelMode, FALSE, NULL);
}

/* Called by the plug and play manager, which must not wait: leave the work to a thread. */
_Use_decl_annotations_
NTSTATUS
RfsdVolumeArrival (PVOID NotificationStructure, PVOID Context)
{
    PDEVICE_INTERFACE_CHANGE_NOTIFICATION   Change = NotificationStructure;
    PRFSD_ARRIVAL                           Arrival;
    USHORT                                  Length;

    UNREFERENCED_PARAMETER(Context);
    PAGED_CODE();

    if (!IsEqualGUID(&Change->Event, &GUID_DEVICE_INTERFACE_ARRIVAL)) {
        return STATUS_SUCCESS;
    }

    Length = Change->SymbolicLinkName->Length;
    Arrival = ExAllocatePoolWithTag(NonPagedPool, sizeof(RFSD_ARRIVAL) + Length, RFSD_POOL_TAG);
    if (!Arrival) {
        return STATUS_SUCCESS;
    }

    Arrival->WorkItem = IoAllocateWorkItem(RfsdGlobal->DeviceObject);
    if (!Arrival->WorkItem) {
        ExFreePool(Arrival);
        return STATUS_SUCCESS;
    }

    Arrival->VolumeName.Buffer = (PWCH) (Arrival + 1);
    Arrival->VolumeName.Length = Length;
    Arrival->VolumeName.MaximumLength = Length;
    RtlCopyMemory(Arrival->VolumeName.Buffer, Change->SymbolicLinkName->Buffer, Length);

    InterlockedIncrement(&AutoMountPending);
    IoQueueWorkItem(Arrival->WorkItem, RfsdAutoMountWorker, DelayedWorkQueue, Arrival);

    return STATUS_SUCCESS;
}

_Use_decl_annotations_
VOID
RfsdAutoMountWorker (PDEVICE_OBJECT DeviceObject, PVOID Context)
{
    PRFSD_ARRIVAL   Arrival = Context;
    LARGE_INTEGER   Delay;
    NTSTATUS        Status;
    ULONG           Try;

    UNREFERENCED_PARAMETER(DeviceObject);
    PAGED_CODE();

    Delay.QuadPart = AUTOMOUNT_DELAY;

    // The mount manager learns about the volume at the same time as this driver, and
    // may not know it yet or not have brought it online: try again a few times.
    for (Try = 1; ; Try++) {
        if (KeReadStateEvent(&AutoMountStop)) {
            break;
        }
        Status = RfsdAssignDriveLetter(&Arrival->VolumeName);
        if (NT_SUCCESS(Status) || Status == STATUS_UNRECOGNIZED_VOLUME || Try == AUTOMOUNT_TRIES) {
            break;
        }
        KeWaitForSingleObject(&AutoMountStop, Executive, KernelMode, FALSE, &Delay);
    }

    IoFreeWorkItem(Arrival->WorkItem);
    ExFreePool(Arrival);
    RfsdAutoMountDone();
}

/* STATUS_SUCCESS if the volume holds a ReiserFS super block that this driver mounts. */
static NTSTATUS
RfsdProbeVolume (IN PDEVICE_OBJECT Volume)
{
    KEVENT          Event;
    IO_STATUS_BLOCK IoStatus;
    LARGE_INTEGER   Offset;
    NTSTATUS        Status;
    PVOID           Buffer;
    PIRP            Irp;

    PAGED_CODE();

    Buffer = ExAllocatePoolWithTag(NonPagedPool, AUTOMOUNT_READ_SIZE, RFSD_POOL_TAG);
    if (!Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    Offset.QuadPart = SUPER_BLOCK_OFFSET;
    IoStatus.Information = 0;

    Irp = IoBuildSynchronousFsdRequest(IRP_MJ_READ, Volume, Buffer, AUTOMOUNT_READ_SIZE, &Offset, &Event, &IoStatus);
    if (!Irp) {
        ExFreePool(Buffer);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    SetFlag(IoGetNextIrpStackLocation(Irp)->Flags, SL_OVERRIDE_VERIFY_VOLUME);

    Status = IoCallDriver(Volume, Irp);
    if (Status == STATUS_PENDING) {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = IoStatus.Status;
    }

    if (Status == STATUS_END_OF_FILE || Status == STATUS_INVALID_PARAMETER) {
        Status = STATUS_UNRECOGNIZED_VOLUME;        // Too small to hold a super block
    } else if (NT_SUCCESS(Status) &&
               (IoStatus.Information < sizeof(RFSD_SUPER_BLOCK) ||
                !SuperblockContainsMagicKey((PRFSD_SUPER_BLOCK) Buffer))) {
        Status = STATUS_UNRECOGNIZED_VOLUME;
    }

    ExFreePool(Buffer);
    return Status;
}

/*
 * TRUE if the partition table says that the partition is hidden or gets no letter.  Windows
 * only looks at these bits for its own types of partitions.  Linux gives the same meaning to
 * the second one, "no-auto".
 */
static BOOLEAN
RfsdRefusesLetter (IN PDEVICE_OBJECT Volume)
{
    PARTITION_INFORMATION_EX    Partition;
    ULONG                       Size = sizeof(Partition);

    PAGED_CODE();

    return NT_SUCCESS(RfsdDiskIoControl(Volume, IOCTL_DISK_GET_PARTITION_INFO_EX, NULL, 0, &Partition, &Size)) &&
           Partition.PartitionStyle == PARTITION_STYLE_GPT &&
           (Partition.Gpt.Attributes & (GPT_BASIC_DATA_ATTRIBUTE_HIDDEN | GPT_BASIC_DATA_ATTRIBUTE_NO_DRIVE_LETTER)) != 0;
}

static NTSTATUS
RfsdAssignDriveLetter (IN PUNICODE_STRING VolumeName)
{
    PFILE_OBJECT                        VolumeFile = NULL;
    PFILE_OBJECT                        ManagerFile = NULL;
    PDEVICE_OBJECT                      Volume;
    PDEVICE_OBJECT                      Manager;
    UNICODE_STRING                      ManagerName;
    MOUNTMGR_QUERY_AUTO_MOUNT           AutoMount;
    MOUNTMGR_DRIVE_LETTER_INFORMATION   Letter;
    PMOUNTDEV_NAME                      Name = NULL;
    NTSTATUS                            Status;
    ULONG                               Size;

    PAGED_CODE();

    // With this access right alone, no file system gets mounted
    Status = IoGetDeviceObjectPointer(VolumeName, FILE_READ_ATTRIBUTES, &VolumeFile, &Volume);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    if (Volume->DeviceType != FILE_DEVICE_DISK) {
        Status = STATUS_UNRECOGNIZED_VOLUME;
        goto errorout;
    }

    Status = RfsdProbeVolume(Volume);
    if (!NT_SUCCESS(Status)) {
        goto errorout;
    }

    if (RfsdRefusesLetter(Volume)) {
        Status = STATUS_SUCCESS;        // A letter can still be given by hand
        goto errorout;
    }

    RtlInitUnicodeString(&ManagerName, MOUNTMGR_DEVICE_NAME);
    Status = IoGetDeviceObjectPointer(&ManagerName, FILE_READ_ATTRIBUTES, &ManagerFile, &Manager);
    if (!NT_SUCCESS(Status)) {
        ManagerFile = NULL;
        goto errorout;
    }

    // "mountvol /N" turns automatic letters off for the whole computer
    Size = sizeof(AutoMount);
    Status = RfsdDiskIoControl(Manager, IOCTL_MOUNTMGR_QUERY_AUTO_MOUNT, NULL, 0, &AutoMount, &Size);
    if (!NT_SUCCESS(Status) || AutoMount.CurrentState == Disabled) {
        goto errorout;
    }

    Name = ExAllocatePoolWithTag(NonPagedPool, AUTOMOUNT_NAME_SIZE, RFSD_POOL_TAG);
    if (!Name) {
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto errorout;
    }

    Size = AUTOMOUNT_NAME_SIZE;
    Status = RfsdDiskIoControl(Volume, IOCTL_MOUNTDEV_QUERY_DEVICE_NAME, NULL, 0, Name, &Size);
    if (Status != STATUS_SUCCESS) {
        // A warning such as STATUS_BUFFER_OVERFLOW leaves the name incomplete
        Status = STATUS_UNSUCCESSFUL;
        goto errorout;
    }

    // MOUNTDEV_NAME and MOUNTMGR_DRIVE_LETTER_TARGET are the same: a length and a name
    C_ASSERT(sizeof(MOUNTDEV_NAME) == sizeof(MOUNTMGR_DRIVE_LETTER_TARGET));
    C_ASSERT(FIELD_OFFSET(MOUNTDEV_NAME, Name) == FIELD_OFFSET(MOUNTMGR_DRIVE_LETTER_TARGET, DeviceName));

    RtlZeroMemory(&Letter, sizeof(Letter));
    Size = sizeof(Letter);
    Status = RfsdDiskIoControl(
        Manager,
        IOCTL_MOUNTMGR_NEXT_DRIVE_LETTER,
        Name,
        FIELD_OFFSET(MOUNTDEV_NAME, Name) + Name->NameLength,
        &Letter,
        &Size );

    RfsdPrint((DBG_INFO, "RfsdAssignDriveLetter: status %xh, assigned %u, letter %c\n",
               Status, Letter.DriveLetterWasAssigned,
               Letter.CurrentDriveLetter ? Letter.CurrentDriveLetter : '-'));

errorout:

    if (Name) {
        ExFreePool(Name);
    }
    if (ManagerFile) {
        ObDereferenceObject(ManagerFile);
    }
    ObDereferenceObject(VolumeFile);

    return Status;
}
