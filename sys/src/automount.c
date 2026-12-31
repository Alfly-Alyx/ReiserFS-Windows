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
 *
 * Windows even hides these partitions: their volumes only have the "hidden volume"
 * interface, which neither the mount manager nor Disk Management looks at.  Giving a
 * ReiserFS one the interface of ordinary volumes makes Windows treat it as it treats an
 * NTFS one.  Plug and play turns that interface off when the volume goes away.
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"
#include <initguid.h>
#include <wdmguid.h>
#include <mountmgr.h>
#include <ntddstor.h>
#include <ntddvol.h>
#include <ntstrsafe.h>
#include "rfsfve.h"

/* GLOBALS ******************************************************************/

extern PRFSD_GLOBAL RfsdGlobal;

/* DEFINITIONS **************************************************************/

#define AUTOMOUNT_TRIES         5
#define AUTOMOUNT_DELAY         (-10 * 1000 * 1000)     // 1 second
#define AUTOMOUNT_READ_SIZE     4096                    // a multiple of every sector size
#define AUTOMOUNT_NAME_SIZE     512

typedef struct _RFSD_ARRIVAL {
    PIO_WORKITEM    WorkItem;
    BOOLEAN         Hidden;         // Announced as a hidden volume
    UNICODE_STRING  VolumeName;     // The characters follow the structure
} RFSD_ARRIVAL, *PRFSD_ARRIVAL;

static PVOID    AutoMountEntry[2];  // Plug and play registrations: ordinary and hidden volumes
static KEVENT   AutoMountStop;      // Set when the driver is about to unload
static KEVENT   AutoMountIdle;      // Set when AutoMountPending is zero
static LONG     AutoMountPending;   // Work items not finished, plus one until the stop

DRIVER_NOTIFICATION_CALLBACK_ROUTINE RfsdVolumeArrival;
IO_WORKITEM_ROUTINE RfsdAutoMountWorker;
static NTSTATUS RfsdShowVolume(IN PDEVICE_OBJECT Volume);
static NTSTATUS RfsdReadAt(IN PDEVICE_OBJECT Volume, IN LONGLONG Position, IN PVOID Buffer);
static RFSD_OTHER_READ RfsdReadOther;
static RFSD_OTHER_READ RfsdReadPart;
static ULONGLONG RfsdGptAttributes(IN PDEVICE_OBJECT Volume);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(INIT, RfsdStartAutoMount)
#pragma alloc_text(PAGE, RfsdStopAutoMount)
#pragma alloc_text(PAGE, RfsdVolumeArrival)
#pragma alloc_text(PAGE, RfsdAutoMountWorker)
#pragma alloc_text(PAGE, RfsdAssignDriveLetter)
#pragma alloc_text(PAGE, RfsdProbeVolume)
#pragma alloc_text(PAGE, RfsdReadAt)
#pragma alloc_text(PAGE, RfsdReadOther)
#pragma alloc_text(PAGE, RfsdBelongsToOther)
#pragma alloc_text(PAGE, RfsdReadPart)
#pragma alloc_text(PAGE, RfsdFveAreasReserved)
#pragma alloc_text(PAGE, RfsdIsUnderBitLocker)
#pragma alloc_text(PAGE, RfsdGptAttributes)
#pragma alloc_text(PAGE, RfsdShowVolume)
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
    static const GUID * const   Interface[] = { &MOUNTDEV_MOUNTED_DEVICE_GUID, &GUID_DEVINTERFACE_HIDDEN_VOLUME };
    NTSTATUS                    Status;
    ULONG                       i;

    KeInitializeEvent(&AutoMountStop, NotificationEvent, FALSE);
    KeInitializeEvent(&AutoMountIdle, NotificationEvent, FALSE);
    AutoMountPending = 1;

    for (i = 0; i < RTL_NUMBER_OF(AutoMountEntry); i++) {
        Status = IoRegisterPlugPlayNotification(
            EventCategoryDeviceInterfaceChange,
            PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES,
            (PVOID) Interface[i],
            RfsdGlobal->DriverObject,
            RfsdVolumeArrival,
            NULL,
            &AutoMountEntry[i] );

        if (!NT_SUCCESS(Status)) {
            AutoMountEntry[i] = NULL;
            RfsdPrint((DBG_ERROR, "RfsdStartAutoMount: no notification, status %xh\n", Status));
        }
    }
}

/*
 * The registrations hold a reference on the driver object, so this must be called
 * before the driver is asked to unload and not from DriverUnload.
 */
VOID
RfsdStopAutoMount (VOID)
{
    ULONG i;

    PAGED_CODE();

    for (i = 0; i < RTL_NUMBER_OF(AutoMountEntry); i++) {
        if (AutoMountEntry[i]) {
            // No callback runs any more when this returns
            IoUnregisterPlugPlayNotificationEx(AutoMountEntry[i]);
            AutoMountEntry[i] = NULL;
        }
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

    Arrival->Hidden = IsEqualGUID(&Change->InterfaceClassGuid, &GUID_DEVINTERFACE_HIDDEN_VOLUME) ? TRUE : FALSE;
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
        Status = RfsdAssignDriveLetter(&Arrival->VolumeName, Arrival->Hidden);
        if (NT_SUCCESS(Status) || Status == STATUS_UNRECOGNIZED_VOLUME || Try == AUTOMOUNT_TRIES) {
            break;
        }
        KeWaitForSingleObject(&AutoMountStop, Executive, KernelMode, FALSE, &Delay);
    }

    IoFreeWorkItem(Arrival->WorkItem);
    ExFreePool(Arrival);
    RfsdAutoMountDone();
}

/* Reads AUTOMOUNT_READ_SIZE bytes, whether the volume is mounted or not.  Buffer is not paged. */
static NTSTATUS
RfsdReadAt (IN PDEVICE_OBJECT Volume, IN LONGLONG Position, IN PVOID Buffer)
{
    KEVENT          Event;
    IO_STATUS_BLOCK IoStatus;
    LARGE_INTEGER   Offset;
    NTSTATUS        Status;
    PIRP            Irp;

    PAGED_CODE();

    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    Offset.QuadPart = Position;
    IoStatus.Information = 0;

    Irp = IoBuildSynchronousFsdRequest(IRP_MJ_READ, Volume, Buffer, AUTOMOUNT_READ_SIZE, &Offset, &Event, &IoStatus);
    if (!Irp) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    SetFlag(IoGetNextIrpStackLocation(Irp)->Flags, SL_OVERRIDE_VERIFY_VOLUME);

    Status = IoCallDriver(Volume, Irp);
    if (Status == STATUS_PENDING) {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = IoStatus.Status;
    }
    return NT_SUCCESS(Status) && IoStatus.Information < AUTOMOUNT_READ_SIZE ? STATUS_END_OF_FILE : Status;
}

static int
RfsdReadOther (void *Context, unsigned __int64 Offset, unsigned char *Page)
{
    PAGED_CODE();

    return NT_SUCCESS(RfsdReadAt((PDEVICE_OBJECT) Context, (LONGLONG) Offset, Page));
}

int
RfsdBelongsToOther (IN PDEVICE_OBJECT Volume)
{
    GET_LENGTH_INFORMATION  Length = { 0 };
    ULONG                   Size = sizeof(Length);
    PUCHAR                  Page;
    int                     Other;

    C_ASSERT(AUTOMOUNT_READ_SIZE == RFSD_OTHER_PAGE);

    PAGED_CODE();

    Page = ExAllocatePoolWithTag(NonPagedPool, RFSD_OTHER_PAGE, RFSD_POOL_TAG);
    if (!Page) {
        return -1;
    }
    if (!NT_SUCCESS(RfsdDiskIoControl(Volume, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &Length, &Size))) {
        Length.Length.QuadPart = 0;
    }
    Other = RfsdHoldsOther(RfsdReadOther, Volume, (ULONGLONG) Length.Length.QuadPart, Page);
    if (Other == 0 && Length.Length.QuadPart == 0) {
        Other = -1;                                 // The end, where some RAID arrays have their mark, was not seen
    }
    ExFreePool(Page);
    return Other;
}

typedef struct { PDEVICE_OBJECT Disk; LONGLONG Start; } RFSD_PART;

static int
RfsdReadPart (void *Context, unsigned __int64 Offset, unsigned char *Page)
{
    RFSD_PART *Part = Context;

    PAGED_CODE();

    return NT_SUCCESS(RfsdReadAt(Part->Disk, Part->Start + (LONGLONG) Offset, Page));
}

/*
 * The places that BitLocker keeps, read on the disk itself, below BitLocker.  Returns their number,
 * 0 without BitLocker, -1 if they cannot be known.  Page is non-paged.
 */
static int
RfsdReadFveAreas (IN PRFSD_VCB Vcb, IN PUCHAR Page, OUT RFSD_FVE_AREA *Areas)
{
    struct { VOLUME_DISK_EXTENTS E; DISK_EXTENT More[7]; } Disks;
    RFSD_PART       Part;
    WCHAR           Text[48];
    UNICODE_STRING  Name;
    PFILE_OBJECT    File;
    ULONG           Size = sizeof(Disks);
    int             Count;

    PAGED_CODE();

    // Without a known disk below, as with VeraCrypt, this is not BitLocker
    if (!NT_SUCCESS(RfsdDiskIoControl(Vcb->TargetDeviceObject, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, &Disks, &Size)) ||
        Disks.E.NumberOfDiskExtents == 0) {
        return 0;
    }
    if (!NT_SUCCESS(RtlStringCbPrintfW(Text, sizeof(Text), L"\\GLOBAL??\\PhysicalDrive%lu", Disks.E.Extents[0].DiskNumber))) {
        return -1;
    }
    RtlInitUnicodeString(&Name, Text);
    if (!NT_SUCCESS(IoGetDeviceObjectPointer(&Name, FILE_READ_ATTRIBUTES, &File, &Part.Disk))) {
        return 0;                                   // A volume without a disk of its own
    }
    Part.Start = Disks.E.Extents[0].StartingOffset.QuadPart;
    Count = RfsdFindFveAreas(RfsdReadPart, &Part, (ULONGLONG) Vcb->PartitionInformation.PartitionLength.QuadPart, Page, Areas);
    ObDereferenceObject(File);
    return Count;
}

/* Now, not only when it was mounted: BitLocker can be turned on since.  In doubt, yes. */
BOOLEAN
RfsdIsUnderBitLocker (IN PRFSD_VCB Vcb)
{
    RFSD_FVE_AREA   Areas[RFSD_FVE_AREAS];
    PUCHAR          Page;
    int             Count;

    PAGED_CODE();

    if (Vcb->FveCount) {
        return TRUE;
    }
    Page = ExAllocatePoolWithTag(NonPagedPool, RFSD_OTHER_PAGE, RFSD_POOL_TAG);
    { RTL_QUERY_REGISTRY_TABLE T[2] = { 0 }; ULONG V = 0; T[0].Flags = RTL_QUERY_REGISTRY_DIRECT; T[0].Name = L"MarqueFve"; T[0].EntryContext = &V;
      RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rfsd\\Parameters", T, NULL, NULL);
      if (V && Page && NT_SUCCESS(RfsdReadAt(Vcb->TargetDeviceObject, 0, Page))) { if (V == 1) RtlCopyMemory(Page + 3, "-FVE-FS-", 8); else RtlZeroMemory(Page + 3, 8); RfsdWriteDisk(Vcb, 0, RFSD_OTHER_PAGE, Page); } }
    Count = Page ? RfsdReadFveAreas(Vcb, Page, Areas) : -1;
    if (Page) {
        ExFreePool(Page);
    }
    return Count != 0;
}

/*
 * An unlocked BitLocker volume refuses writes in some places.  mkreiserfs and reiserfsck mark
 * them as used; a volume where they are not could fail in the middle of a change.  Looked for at
 * each mount, as BitLocker may move them.  This is a first look, before anything is written: the
 * journal is not replayed yet, so RfsdFveBlocksAreOwned looks again.
 */
BOOLEAN
RfsdFveAreasReserved (IN PRFSD_VCB Vcb)
{
    RFSD_FVE_AREA   Areas[RFSD_FVE_AREAS];
    PUCHAR          Page;
    ULONGLONG       Block, Map, Loaded = 0;
    int             i, Count;

    PAGED_CODE();

    Page = ExAllocatePoolWithTag(NonPagedPool, RFSD_OTHER_PAGE, RFSD_POOL_TAG);
    Count = Page ? RfsdReadFveAreas(Vcb, Page, Areas) : -1;

    if (Count > 0 && Vcb->BlockSize != RFSD_OTHER_PAGE) {
        Count = -1;
    }
    for (i = 0; i < Count; i++) {
        Vcb->FveFirst[i] = (ULONG) (Areas[i].Start / RFSD_OTHER_PAGE);
        Vcb->FveLast[i] = (ULONG) ((Areas[i].End - 1) / RFSD_OTHER_PAGE);
        Vcb->FveCount = i + 1;
    }
    for (i = 0; i < Count; i++) {
        for (Block = Areas[i].Start / RFSD_OTHER_PAGE;
             Block * RFSD_OTHER_PAGE < Areas[i].End && Block < Vcb->SuperBlock->s_blocks_count; Block++) {

            // One bitmap every 32768 blocks, the first one right after the super block
            Map = Block / (RFSD_OTHER_PAGE * 8) * (RFSD_OTHER_PAGE * 8);
            Map = Map ? Map : SUPER_BLOCK_OFFSET / RFSD_OTHER_PAGE + 1;

            if (Map != Loaded && !NT_SUCCESS(RfsdReadAt(Vcb->TargetDeviceObject, (LONGLONG) (Map * RFSD_OTHER_PAGE), Page))) {
                Count = -1;
                break;
            }
            Loaded = Map;
            if (!(Page[Block % (RFSD_OTHER_PAGE * 8) / 8] & (1 << (Block & 7)))) {
                Count = -1;
                break;
            }
        }
    }
    if (Page) {
        ExFreePool(Page);
    }
    return Count >= 0;
}

BOOLEAN
RfsdIsOfBitLocker (IN PRFSD_VCB Vcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name OPTIONAL)
{
    UNICODE_STRING  Folder = RTL_CONSTANT_STRING(L"System Volume Information");
    UNICODE_STRING  Start = RTL_CONSTANT_STRING(L"FVE2.");

    PAGED_CODE();

    return Vcb->FveCount && Directory && Directory->Parent && !Directory->Parent->Parent &&
           RtlEqualUnicodeString(&Directory->ShortName, &Folder, TRUE) &&
           (!Name || RtlPrefixUnicodeString(&Start, Name, TRUE));
}

/* STATUS_SUCCESS if the volume holds a ReiserFS super block that this driver mounts. */
NTSTATUS
RfsdProbeVolume (IN PDEVICE_OBJECT Volume)
{
    NTSTATUS        Status;
    PVOID           Buffer;

    PAGED_CODE();

    Buffer = ExAllocatePoolWithTag(NonPagedPool, AUTOMOUNT_READ_SIZE, RFSD_POOL_TAG);
    if (!Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Status = RfsdReadAt(Volume, SUPER_BLOCK_OFFSET, Buffer);

    if (Status == STATUS_END_OF_FILE || Status == STATUS_INVALID_PARAMETER) {
        Status = STATUS_UNRECOGNIZED_VOLUME;        // Too small to hold a super block
    } else if (NT_SUCCESS(Status) &&
               (!SuperblockContainsMagicKey((PRFSD_SUPER_BLOCK) Buffer) || RfsdBelongsToOther(Volume) > 0)) {
        Status = STATUS_UNRECOGNIZED_VOLUME;
    }

    ExFreePool(Buffer);
    return Status;
}

/*
 * The attributes of a GPT partition, or 0.  Windows only looks at them for its own types of
 * partitions.  Linux gives the same meaning to the "no drive letter" one, "no-auto".
 */
static ULONGLONG
RfsdGptAttributes (IN PDEVICE_OBJECT Volume)
{
    PARTITION_INFORMATION_EX    Partition;
    ULONG                       Size = sizeof(Partition);

    PAGED_CODE();

    if (!NT_SUCCESS(RfsdDiskIoControl(Volume, IOCTL_DISK_GET_PARTITION_INFO_EX, NULL, 0, &Partition, &Size)) ||
        Partition.PartitionStyle != PARTITION_STYLE_GPT) {
        return 0;
    }
    return Partition.Gpt.Attributes;
}

/*
 * Give a hidden volume the interface of the ordinary ones.  Its arrival is then announced
 * again, to the mount manager and to this driver, and the letter is given at that time.
 */
static NTSTATUS
RfsdShowVolume (IN PDEVICE_OBJECT Volume)
{
    PDEVICE_OBJECT  Base = IoGetDeviceAttachmentBaseRef(Volume);
    UNICODE_STRING  Link;
    NTSTATUS        Status;

    PAGED_CODE();

    Status = IoRegisterDeviceInterface(Base, &MOUNTDEV_MOUNTED_DEVICE_GUID, NULL, &Link);
    if (NT_SUCCESS(Status)) {
        Status = IoSetDeviceInterfaceState(&Link, TRUE);
        if (Status == STATUS_OBJECT_NAME_EXISTS) {
            Status = STATUS_SUCCESS;                // It was already on
        }
        RtlFreeUnicodeString(&Link);
    }
    ObDereferenceObject(Base);

    RfsdPrint((DBG_INFO, "RfsdShowVolume: status %xh\n", Status));
    return Status;
}

NTSTATUS
RfsdAssignDriveLetter (IN PUNICODE_STRING VolumeName, IN BOOLEAN Hidden)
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
    ULONGLONG                           Attributes;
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

    Attributes = RfsdGptAttributes(Volume);
    if (Attributes & (GPT_BASIC_DATA_ATTRIBUTE_HIDDEN | GPT_BASIC_DATA_ATTRIBUTE_NO_DRIVE_LETTER)) {
        // A hidden volume stays so: once shown, the mount manager gives it a letter by itself
        Status = STATUS_SUCCESS;
        goto errorout;
    }
    if (Hidden) {
        Status = RfsdShowVolume(Volume);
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
