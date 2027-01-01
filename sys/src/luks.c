/*
 * COPYRIGHT:        See COPYING.TXT
 * PROJECT:          ReiserFS file system driver for Windows
 * FILE:             luks.c
 * PURPOSE:          Show the inside of a LUKS volume as a volume of its own.
 *
 * urfsd.dll finds the key and gives it here (rfsluks.h).  This file then makes a disk device
 * whose sectors are those of the encrypted volume, decrypted.  Windows, this driver, chkdsk and
 * the ReiserFS tools see an ordinary volume and need to know nothing about LUKS.
 *
 * Rules that everything below follows:
 *  - Nothing is opened unless urfsd.dll asks for it, and a volume without ReiserFS inside is
 *    given back at once, without a write.
 *  - The LUKS header is never written: every position is checked to be inside the data.
 *  - With LVM, urfsd.dll says where the pieces of a logical volume are.  Two open volumes never
 *    share a sector, and nothing outside the pieces is read or written.
 *  - The encrypted volume stays locked by this driver as long as the decrypted one exists.
 *  - The key only lives in Entry->Key and in the key objects of the threads.  All are erased
 *    when the volume is closed, when its disk goes away, and before the computer sleeps.
 *
 * Life of an entry: RfsdLuksOpen makes it; RfsdLuksShut stops it once, whoever calls first.  The
 * device object, and with it the entry, goes when the last file on it is closed: until then
 * every request gets STATUS_DEVICE_DOES_NOT_EXIST.
 *
 * Several entries can be on one encrypted volume (LVM).  They share a LUKS_DISK, which goes with
 * the last of them.
 *
 * Locks: LuksMutex protects the table of entries and the LUKS_DISK, and is never held while calling another
 * driver.  Entry->Guard counts the requests in progress, and is what RfsdLuksShut waits for.
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"
#include <bcrypt.h>
#include <wdmsec.h>
#include <initguid.h>
#include <wdmguid.h>
#include <mountmgr.h>
#include <mountdev.h>
#include <ntddstor.h>
#include <ntddvol.h>
#include <ntstrsafe.h>
#include "rfsluks.h"

/* GLOBALS ******************************************************************/

extern PRFSD_GLOBAL RfsdGlobal;

/* DEFINITIONS **************************************************************/

#define LUKS_THREADS    4
#define LUKS_BUFFER     (256 * 1024)
#define LUKS_SECTOR     512                 // What LUKS counts in
#define LUKS_MEDIA_DELAY    2500000         // A quarter of a second: nobody changes a card faster

typedef struct _LUKS_ENTRY *PLUKS_ENTRY;

// The encrypted volume, or the one that holds it
typedef struct _LUKS_DISK {
    LONG                Users;              // Entries, under LuksMutex
    HANDLE              Handle;             // Kernel handle, keeps everybody else out
    PFILE_OBJECT        File;
} LUKS_DISK, *PLUKS_DISK;

// One of the threads that read, write and decrypt.  All it needs is allocated once and for all,
// so that a write never fails for lack of memory.
typedef struct _LUKS_WORKER {
    PLUKS_ENTRY         Entry;
    PKTHREAD            Thread;
    PUCHAR              Buffer;
    PMDL                Mdl;
    PIRP                Irp;
    ULONG               Count;              // What the reader of cards answers
    BCRYPT_KEY_HANDLE   Cipher;
    BCRYPT_KEY_HANDLE   Essiv;
} LUKS_WORKER, *PLUKS_WORKER;

// The device extension of a decrypted volume
typedef struct _LUKS_ENTRY {
    PDEVICE_OBJECT      Device;
    ULONG               Slot;               // In LuksTable
    ULONG               Number;             // Never used twice
    BOOLEAN             ReadOnly;
    BOOLEAN             Shown;              // The mount manager knows it
    ULONG               SectorSize;         // Of the decrypted volume, not below that of the disk
    WCHAR               Source[RFSD_LUKS_NAME];
    WCHAR               Name[RFSD_LUKS_NAME];
    CHAR                Id[56];             // "RfsdLuks", the UUID of the header and a number
    USHORT              IdLength;

    PLUKS_DISK          Disk;
    PDEVICE_OBJECT      Lower;              // Its device
    ULONGLONG           Length;             // Of the decrypted volume, in bytes
    PVOID               Notification;       // Plug and play: the disk goes away
    BOOLEAN             Removable;          // A card, that can be changed without plug and play
    BOOLEAN             MediaKnown;
    ULONG               MediaCount;         // How many times the reader had seen its card change
    LONG                Changed;            // It did since: nothing more is read nor written until it is unlocked again
    LONGLONG            MediaAsked;

    IO_REMOVE_LOCK      Guard;              // One count for each request in progress
    LONG                Closing;            // Set once, by the only call of RfsdLuksShut that does the work
    LIST_ENTRY          Queue;
    KSPIN_LOCK          QueueLock;
    KSEMAPHORE          Work;
    LUKS_WORKER         Worker[LUKS_THREADS];

    CHAR                Volume[RFSD_LUKS_ID];   // Which logical volume, for LIST
    BOOLEAN             InLvm;              // The pieces are on the disk, and hold the LUKS volume
    ULONG               ExtentCount;        // 0: all the data of the LUKS volume
    RFSD_LUKS_EXTENT    Extent[RFSD_LUKS_EXTENTS];

    RFSD_LUKS_KEY       Key;
} LUKS_ENTRY;

// Work that must not be done where it was noticed
typedef struct _LUKS_LATER {
    PIO_WORKITEM        WorkItem;
    PDEVICE_OBJECT      Device;             // Referenced
    PVOID               Notification;       // To take back; NULL: close the volume
} LUKS_LATER, *PLUKS_LATER;

static FAST_MUTEX       LuksMutex;
static PDEVICE_OBJECT   LuksTable[RFSD_LUKS_MAX];   // Each one referenced
static LONG             LuksNumber;                 // Of the last volume
static BCRYPT_ALG_HANDLE LuksXts, LuksCbc, LuksEcb;
static PVOID            LuksPower;          // Registration for the sleep of the computer
static PCALLBACK_OBJECT LuksPowerObject;

KSTART_ROUTINE RfsdLuksThread;
IO_COMPLETION_ROUTINE RfsdLuksDone;
DRIVER_NOTIFICATION_CALLBACK_ROUTINE RfsdLuksDiskChange;
IO_WORKITEM_ROUTINE RfsdLuksLater;
CALLBACK_FUNCTION RfsdLuksSleep;

/* CIPHER *******************************************************************/

static VOID
RfsdLuksDropCiphers (IN PLUKS_WORKER Worker)
{
    // CNG erases a key object when it destroys it
    if (Worker->Cipher) {
        BCryptDestroyKey(Worker->Cipher);
        Worker->Cipher = NULL;
    }
    if (Worker->Essiv) {
        BCryptDestroyKey(Worker->Essiv);
        Worker->Essiv = NULL;
    }
}

/* Opened with the first volume and kept: BCryptOpenAlgorithmProvider is slow. */
static NTSTATUS
RfsdLuksProvider (IN OUT BCRYPT_ALG_HANDLE *Handle, IN PCWSTR Name, IN PCWSTR Mode OPTIONAL, IN ULONG ModeSize)
{
    BCRYPT_ALG_HANDLE   New;
    NTSTATUS            Status;

    if (*Handle) {
        return STATUS_SUCCESS;
    }
    Status = BCryptOpenAlgorithmProvider(&New, Name, NULL, 0);
    if (NT_SUCCESS(Status) && Mode) {
        Status = BCryptSetProperty(New, BCRYPT_CHAINING_MODE, (PUCHAR) Mode, ModeSize, 0);
        if (!NT_SUCCESS(Status)) {
            BCryptCloseAlgorithmProvider(New, 0);
        }
    }
    if (NT_SUCCESS(Status) && InterlockedCompareExchangePointer(Handle, New, NULL)) {
        BCryptCloseAlgorithmProvider(New, 0);       // Another volume was faster
    }
    return Status;
}

static NTSTATUS
RfsdLuksMakeCiphers (IN PLUKS_WORKER Worker)
{
    PRFSD_LUKS_KEY      Key = &Worker->Entry->Key;
    BCRYPT_ALG_HANDLE   Sha = NULL;
    BCRYPT_HASH_HANDLE  Hash = NULL;
    UCHAR               Digest[32];
    NTSTATUS            Status;

    if (Key->Cipher == RFSD_LUKS_XTS) {

        Status = RfsdLuksProvider(&LuksXts, BCRYPT_XTS_AES_ALGORITHM, NULL, 0);
        if (NT_SUCCESS(Status)) {
            Status = BCryptGenerateSymmetricKey(LuksXts, &Worker->Cipher, NULL, 0, Key->Key, Key->KeySize, 0);
        }
        if (NT_SUCCESS(Status)) {
            Status = BCryptSetProperty(Worker->Cipher, BCRYPT_MESSAGE_BLOCK_LENGTH, (PUCHAR) &Key->SectorSize, sizeof(ULONG), 0);
        }
        return Status;
    }

    // CBC, where the first block of each sector depends on its number encrypted with the hash of the key
    Status = RfsdLuksProvider(&LuksCbc, BCRYPT_AES_ALGORITHM, BCRYPT_CHAIN_MODE_CBC, sizeof(BCRYPT_CHAIN_MODE_CBC));
    if (NT_SUCCESS(Status)) {
        Status = RfsdLuksProvider(&LuksEcb, BCRYPT_AES_ALGORITHM, BCRYPT_CHAIN_MODE_ECB, sizeof(BCRYPT_CHAIN_MODE_ECB));
    }
    if (NT_SUCCESS(Status)) {
        Status = BCryptOpenAlgorithmProvider(&Sha, BCRYPT_SHA256_ALGORITHM, NULL, 0);
    }
    if (NT_SUCCESS(Status)) {
        Status = BCryptCreateHash(Sha, &Hash, NULL, 0, NULL, 0, 0);
    }
    if (NT_SUCCESS(Status)) {
        Status = BCryptHashData(Hash, Key->Key, Key->KeySize, 0);
    }
    if (NT_SUCCESS(Status)) {
        Status = BCryptFinishHash(Hash, Digest, sizeof(Digest), 0);
    }
    if (NT_SUCCESS(Status)) {
        Status = BCryptGenerateSymmetricKey(LuksCbc, &Worker->Cipher, NULL, 0, Key->Key, Key->KeySize, 0);
    }
    if (NT_SUCCESS(Status)) {
        Status = BCryptGenerateSymmetricKey(LuksEcb, &Worker->Essiv, NULL, 0, Digest, sizeof(Digest), 0);
    }
    if (Hash) {
        BCryptDestroyHash(Hash);
    }
    if (Sha) {
        BCryptCloseAlgorithmProvider(Sha, 0);
    }
    RtlSecureZeroMemory(Digest, sizeof(Digest));
    return Status;
}

/* Position: in the decrypted data, in bytes.  Works in place in the buffer of the thread. */
static NTSTATUS
RfsdLuksCrypt (IN PLUKS_WORKER Worker, IN ULONGLONG Position, IN ULONG Length, IN BOOLEAN Encrypt)
{
    PRFSD_LUKS_KEY  Key = &Worker->Entry->Key;
    ULONGLONG       Vector[2];
    ULONG           At, Done, VectorSize = Key->Cipher == RFSD_LUKS_XTS ? 8 : 16;
    PUCHAR          Data;
    NTSTATUS        Status = STATUS_SUCCESS;

    for (At = 0; At < Length && NT_SUCCESS(Status); At += Key->SectorSize) {

        // Sectors are numbered in units of 512 bytes, even when they are larger
        Vector[0] = Key->FirstSector + (Position + At) / LUKS_SECTOR;
        Vector[1] = 0;
        Data = Worker->Buffer + At;

        if (Worker->Essiv) {
            Status = BCryptEncrypt(Worker->Essiv, (PUCHAR) Vector, 16, NULL, NULL, 0, (PUCHAR) Vector, 16, &Done, 0);
            if (!NT_SUCCESS(Status)) {
                break;
            }
        }
        Status = Encrypt ?
            BCryptEncrypt(Worker->Cipher, Data, Key->SectorSize, NULL, (PUCHAR) Vector, VectorSize, Data, Key->SectorSize, &Done, 0) :
            BCryptDecrypt(Worker->Cipher, Data, Key->SectorSize, NULL, (PUCHAR) Vector, VectorSize, Data, Key->SectorSize, &Done, 0);
    }
    return Status;
}

/* THREADS ******************************************************************/

_Use_decl_annotations_
NTSTATUS
RfsdLuksDone (PDEVICE_OBJECT DeviceObject, PIRP Irp, PVOID Context)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Irp);

    KeSetEvent((PKEVENT) Context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;         // The thread owns the request
}

/*
 * Encrypted data must not go to the card that took the place of this one.  Windows would only say so to the
 * file system of the encrypted volume, and there is none.
 */
static NTSTATUS
RfsdLuksAskMedia (IN PLUKS_WORKER Worker)
{
    PLUKS_ENTRY         Entry = Worker->Entry;
    LONGLONG            Now = (LONGLONG) KeQueryInterruptTime();
    PIO_STACK_LOCATION  Next;
    KEVENT              Event;
    PIRP                Irp = Worker->Irp;

    if (ReadNoFence(&Entry->Changed)) {
        return STATUS_NO_SUCH_DEVICE;
    }
    if (!Entry->Removable || Now - ReadNoFence64(&Entry->MediaAsked) < LUKS_MEDIA_DELAY) {
        return STATUS_SUCCESS;
    }
    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    IoReuseIrp(Irp, STATUS_NOT_SUPPORTED);
    Irp->Tail.Overlay.Thread = PsGetCurrentThread();
    Irp->AssociatedIrp.SystemBuffer = &Worker->Count;
    Next = IoGetNextIrpStackLocation(Irp);
    Next->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    Next->FileObject = Entry->Disk->File;
    Next->Flags = SL_OVERRIDE_VERIFY_VOLUME;
    Next->Parameters.DeviceIoControl.IoControlCode = IOCTL_DISK_CHECK_VERIFY;
    Next->Parameters.DeviceIoControl.OutputBufferLength = sizeof(ULONG);
    IoSetCompletionRoutine(Irp, RfsdLuksDone, &Event, TRUE, TRUE, TRUE);
    (VOID) IoCallDriver(Entry->Lower, Irp);
    KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
    Irp->AssociatedIrp.SystemBuffer = NULL;

    if (!NT_SUCCESS(Irp->IoStatus.Status)) {
        return Irp->IoStatus.Status;
    }
    if (Irp->IoStatus.Information >= sizeof(ULONG) && Entry->MediaKnown && Worker->Count != Entry->MediaCount) {
        InterlockedExchange(&Entry->Changed, TRUE);
        return STATUS_NO_SUCH_DEVICE;
    }
    WriteNoFence64(&Entry->MediaAsked, Now);
    return STATUS_SUCCESS;
}

/* Position: in the encrypted volume.  The request and the memory of the thread are used again. */
static NTSTATUS
RfsdLuksDisk (IN PLUKS_WORKER Worker, IN UCHAR Function, IN ULONGLONG Position, IN ULONG Length, IN UCHAR Flags)
{
    PIO_STACK_LOCATION  Next;
    KEVENT              Event;
    PIRP                Irp = Worker->Irp;
    NTSTATUS            Status = RfsdLuksAskMedia(Worker);

    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    KeInitializeEvent(&Event, NotificationEvent, FALSE);

    IoReuseIrp(Irp, STATUS_NOT_SUPPORTED);
    Irp->Tail.Overlay.Thread = PsGetCurrentThread();
    if (Function != IRP_MJ_FLUSH_BUFFERS) {
        MmInitializeMdl(Worker->Mdl, Worker->Buffer, Length);
        MmBuildMdlForNonPagedPool(Worker->Mdl);
        Irp->MdlAddress = Worker->Mdl;
        Irp->Flags = IRP_NOCACHE;
    }

    Next = IoGetNextIrpStackLocation(Irp);
    Next->MajorFunction = Function;
    Next->FileObject = Worker->Entry->Disk->File;
    Next->Flags = Flags | SL_OVERRIDE_VERIFY_VOLUME;
    if (Function == IRP_MJ_WRITE) {
        // The encrypted volume is open here without sharing: nobody else writes there
        Next->Flags |= SL_FORCE_DIRECT_WRITE;
        Next->Flags &= ~SL_OVERRIDE_VERIFY_VOLUME;  // Another card must refuse it
        Next->Parameters.Write.Length = Length;
        Next->Parameters.Write.ByteOffset.QuadPart = (LONGLONG) Position;
    } else if (Function == IRP_MJ_READ) {
        Next->Parameters.Read.Length = Length;
        Next->Parameters.Read.ByteOffset.QuadPart = (LONGLONG) Position;
    }
    IoSetCompletionRoutine(Irp, RfsdLuksDone, &Event, TRUE, TRUE, TRUE);

    (VOID) IoCallDriver(Worker->Entry->Lower, Irp);
    KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);

    Irp->MdlAddress = NULL;                         // Ours, not to be freed with the request
    if (Irp->IoStatus.Status == STATUS_VERIFY_REQUIRED) {
        InterlockedExchange(&Worker->Entry->Changed, TRUE);
        return STATUS_NO_SUCH_DEVICE;
    }
    if (NT_SUCCESS(Irp->IoStatus.Status) && Function != IRP_MJ_FLUSH_BUFFERS && Irp->IoStatus.Information != Length) {
        return STATUS_IO_DEVICE_ERROR;
    }
    return Irp->IoStatus.Status;
}

/*
 * Where a position of the decrypted volume is: in the decrypted data, which the cipher counts from,
 * and on the disk.  Gives back how much of Length is there in one piece, 0 if nothing is.
 */
static ULONG
RfsdLuksWhere (IN PLUKS_ENTRY Entry, IN ULONGLONG Position, IN ULONG Length, OUT PULONGLONG Data, OUT PULONGLONG Disk)
{
    ULONGLONG   At = Entry->InLvm ? Entry->Key.Offset + Position : Position;
    ULONG       i;

    if (!Entry->ExtentCount) {
        *Data = Position;
        *Disk = Entry->Key.Offset + Position;
        return Length;
    }
    for (i = 0; i < Entry->ExtentCount; i++) {
        if (At < Entry->Extent[i].Length) {
            *Data = Entry->InLvm ? Position : Entry->Extent[i].Start + At;
            *Disk = Entry->Extent[i].Start + At + (Entry->InLvm ? 0 : Entry->Key.Offset);
            return (ULONG) min(Length, Entry->Extent[i].Length - At);
        }
        At -= Entry->Extent[i].Length;
    }
    return 0;
}

/* Reads or writes for a request already checked by RfsdLuksQueue. */
static NTSTATUS
RfsdLuksTransfer (IN PLUKS_WORKER Worker, IN PIRP Irp)
{
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PLUKS_ENTRY         Entry = Worker->Entry;
    BOOLEAN             Write = IrpSp->MajorFunction == IRP_MJ_WRITE;
    ULONG               Length = IrpSp->Parameters.Read.Length;
    ULONGLONG           Position = (ULONGLONG) IrpSp->Parameters.Read.ByteOffset.QuadPart;
    ULONGLONG           Inside, Disk;
    ULONG               At, Size;
    PUCHAR              Data;
    NTSTATUS            Status = STATUS_SUCCESS;

    Data = MmGetSystemAddressForMdlSafe(Irp->MdlAddress, (Write ? HighPagePriority | MdlMappingNoWrite : HighPagePriority) | MdlMappingNoExecute);
    if (!Data) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    for (At = 0; At < Length && NT_SUCCESS(Status); At += Size) {

        Size = RfsdLuksWhere(Entry, Position + At, min(Length - At, LUKS_BUFFER), &Inside, &Disk);
        if (!Size) {
            return STATUS_INVALID_PARAMETER;
        }

        if (Write) {
            // What the caller gave is never changed: it is encrypted in the buffer of the thread
            RtlCopyMemory(Worker->Buffer, Data + At, Size);
            Status = RfsdLuksCrypt(Worker, Inside, Size, TRUE);
            if (NT_SUCCESS(Status)) {
                Status = RfsdLuksDisk(Worker, IRP_MJ_WRITE, Disk, Size,
                                      IrpSp->Flags & SL_WRITE_THROUGH);
            }
        } else {
            Status = RfsdLuksDisk(Worker, IRP_MJ_READ, Disk, Size, 0);
            if (NT_SUCCESS(Status)) {
                Status = RfsdLuksCrypt(Worker, Inside, Size, FALSE);
            }
            if (NT_SUCCESS(Status)) {
                RtlCopyMemory(Data + At, Worker->Buffer, Size);
            }
        }
    }
    if (NT_SUCCESS(Status)) {
        Irp->IoStatus.Information = Length;
    }
    return Status;
}

static VOID
RfsdLuksComplete (IN PLUKS_ENTRY Entry, IN PIRP Irp, IN NTSTATUS Status)
{
    if (!NT_SUCCESS(Status)) {
        Irp->IoStatus.Information = 0;
    }
    Irp->IoStatus.Status = Status;
    IoCompleteRequest(Irp, IO_DISK_INCREMENT);
    IoReleaseRemoveLock(&Entry->Guard, Irp);
}

_Use_decl_annotations_
VOID
RfsdLuksThread (PVOID Context)
{
    PLUKS_WORKER    Worker = Context;
    PLUKS_ENTRY     Entry = Worker->Entry;
    PLIST_ENTRY     Item;
    PIRP            Irp;

    // Writes of the memory manager wait for this thread; but it must not slow the whole computer down
    KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY - 3);

    for (;;) {
        KeWaitForSingleObject(&Entry->Work, Executive, KernelMode, FALSE, NULL);

        Item = ExInterlockedRemoveHeadList(&Entry->Queue, &Entry->QueueLock);
        if (!Item) {
            break;                                  // Only when RfsdLuksShut stops the threads
        }
        Irp = CONTAINING_RECORD(Item, IRP, Tail.Overlay.ListEntry);

        RfsdLuksComplete(Entry, Irp,
            IoGetCurrentIrpStackLocation(Irp)->MajorFunction == IRP_MJ_FLUSH_BUFFERS ?
                RfsdLuksDisk(Worker, IRP_MJ_FLUSH_BUFFERS, 0, 0, 0) :
                RfsdLuksTransfer(Worker, Irp));
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* REQUESTS *****************************************************************/

/* Reads, writes and flushes: checked here, done by a thread. */
static NTSTATUS
RfsdLuksQueue (IN PLUKS_ENTRY Entry, IN PIRP Irp)
{
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(Irp);
    ULONG               Length = IrpSp->Parameters.Read.Length;
    LONGLONG            Position = IrpSp->Parameters.Read.ByteOffset.QuadPart;
    NTSTATUS            Status = STATUS_PENDING;

    if (IrpSp->MajorFunction == IRP_MJ_FLUSH_BUFFERS) {
        if (Entry->ReadOnly) {
            Status = STATUS_SUCCESS;
        }
    } else if (IrpSp->MajorFunction == IRP_MJ_WRITE && Entry->ReadOnly) {
        Status = STATUS_MEDIA_WRITE_PROTECTED;
    } else if (Position < 0 || ((ULONG) Position | Length) & (Entry->SectorSize - 1)) {
        Status = STATUS_INVALID_PARAMETER;
    } else if ((ULONGLONG) Position >= Entry->Length) {
        Status = STATUS_END_OF_FILE;
    } else if (Length > Entry->Length - (ULONGLONG) Position) {
        Status = STATUS_INVALID_PARAMETER;          // Never past the data, nor in the header
    } else if (Length == 0) {
        Status = STATUS_SUCCESS;
    } else if (!Irp->MdlAddress) {
        Status = STATUS_INVALID_PARAMETER;
    }

    if (Status != STATUS_PENDING) {
        RfsdLuksComplete(Entry, Irp, Status);
        return Status;
    }

    IoMarkIrpPending(Irp);
    ExInterlockedInsertTailList(&Entry->Queue, &Irp->Tail.Overlay.ListEntry, &Entry->QueueLock);
    KeReleaseSemaphore(&Entry->Work, IO_DISK_INCREMENT, 1, FALSE);
    return STATUS_PENDING;
}

static NTSTATUS
RfsdLuksProperty (IN PLUKS_ENTRY Entry, IN PVOID Buffer, IN ULONG In, IN OUT PULONG Out)
{
    PSTORAGE_PROPERTY_QUERY Query = Buffer;
    STORAGE_PROPERTY_QUERY  Asked;

    if (In < sizeof(STORAGE_PROPERTY_QUERY)) {
        return STATUS_INVALID_PARAMETER;
    }
    Asked = *Query;

    switch (Asked.PropertyId) {

        // What the disk is: whether to defragment, and how far to trust its cache
        case StorageDeviceProperty:
        case StorageDeviceSeekPenaltyProperty:
        case StorageDeviceWriteCacheProperty:
        case StorageAccessAlignmentProperty:
            return RfsdDiskIoControl(Entry->Lower, IOCTL_STORAGE_QUERY_PROPERTY, &Asked, sizeof(Asked), Buffer, Out);

        // TRIM would tell anybody which part of the disk is free.  cryptsetup refuses it too, unless asked.
        case StorageDeviceTrimProperty:
            if (Asked.QueryType == PropertyExistsQuery) {
                *Out = 0;
                return STATUS_SUCCESS;
            }
            if (*Out < sizeof(DEVICE_TRIM_DESCRIPTOR)) {
                return STATUS_BUFFER_TOO_SMALL;
            }
            ((PDEVICE_TRIM_DESCRIPTOR) Buffer)->Version = sizeof(DEVICE_TRIM_DESCRIPTOR);
            ((PDEVICE_TRIM_DESCRIPTOR) Buffer)->Size = sizeof(DEVICE_TRIM_DESCRIPTOR);
            ((PDEVICE_TRIM_DESCRIPTOR) Buffer)->TrimEnabled = FALSE;
            *Out = sizeof(DEVICE_TRIM_DESCRIPTOR);
            return STATUS_SUCCESS;
    }
    return STATUS_INVALID_DEVICE_REQUEST;
}

/* Buffer: both what is given and what is given back.  Out: its size, then what is used of it. */
static NTSTATUS
RfsdLuksIoctl (IN PLUKS_ENTRY Entry, IN ULONG Code, IN PVOID Buffer, IN ULONG In, IN OUT PULONG Out)
{
    ULONG   Room = *Out;

    *Out = 0;

// Fails if there is not enough room for a structure of this type, else clears it
#define ANSWER(Type)                                    \
    if (Room < sizeof(Type)) {                          \
        return STATUS_BUFFER_TOO_SMALL;                 \
    }                                                   \
    RtlZeroMemory(Buffer, sizeof(Type));                \
    *Out = sizeof(Type)

    switch (Code) {

        case IOCTL_MOUNTDEV_QUERY_DEVICE_NAME:
        {
            PMOUNTDEV_NAME  Name = Buffer;
            USHORT          Length = (USHORT) (wcslen(Entry->Name) * sizeof(WCHAR));

            if (Room < sizeof(MOUNTDEV_NAME)) {
                return STATUS_INVALID_PARAMETER;
            }
            Name->NameLength = Length;
            if (Room < FIELD_OFFSET(MOUNTDEV_NAME, Name) + (ULONG) Length) {
                *Out = sizeof(MOUNTDEV_NAME);
                return STATUS_BUFFER_OVERFLOW;
            }
            RtlCopyMemory(Name->Name, Entry->Name, Length);
            *Out = FIELD_OFFSET(MOUNTDEV_NAME, Name) + Length;
            return STATUS_SUCCESS;
        }

        case IOCTL_MOUNTDEV_QUERY_UNIQUE_ID:
        {
            PMOUNTDEV_UNIQUE_ID Id = Buffer;

            if (Room < sizeof(MOUNTDEV_UNIQUE_ID)) {
                return STATUS_INVALID_PARAMETER;
            }
            Id->UniqueIdLength = Entry->IdLength;
            if (Room < FIELD_OFFSET(MOUNTDEV_UNIQUE_ID, UniqueId) + (ULONG) Entry->IdLength) {
                *Out = sizeof(MOUNTDEV_UNIQUE_ID);
                return STATUS_BUFFER_OVERFLOW;
            }
            RtlCopyMemory(Id->UniqueId, Entry->Id, Entry->IdLength);
            *Out = FIELD_OFFSET(MOUNTDEV_UNIQUE_ID, UniqueId) + Entry->IdLength;
            return STATUS_SUCCESS;
        }

        case IOCTL_MOUNTDEV_LINK_CREATED:
        case IOCTL_MOUNTDEV_LINK_DELETED:
        case IOCTL_VOLUME_ONLINE:
        case IOCTL_VOLUME_POST_ONLINE:
        case IOCTL_DISK_CHECK_VERIFY:
        case IOCTL_STORAGE_CHECK_VERIFY:
        case IOCTL_STORAGE_CHECK_VERIFY2:
            return Entry->Changed ? STATUS_NO_SUCH_DEVICE : STATUS_SUCCESS;

        case IOCTL_DISK_IS_WRITABLE:
            return Entry->ReadOnly ? STATUS_MEDIA_WRITE_PROTECTED :
                   RfsdDiskIoControl(Entry->Lower, IOCTL_DISK_IS_WRITABLE, NULL, 0, NULL, NULL);

        case IOCTL_DISK_GET_LENGTH_INFO:
        {
            ANSWER(GET_LENGTH_INFORMATION);
            ((PGET_LENGTH_INFORMATION) Buffer)->Length.QuadPart = (LONGLONG) Entry->Length;
            return STATUS_SUCCESS;
        }

        case IOCTL_DISK_GET_DRIVE_GEOMETRY:
        case IOCTL_DISK_GET_DRIVE_GEOMETRY_EX:
        case IOCTL_DISK_GET_MEDIA_TYPES:
        case IOCTL_STORAGE_GET_MEDIA_TYPES:
        {
            PDISK_GEOMETRY  Geometry = Buffer;

            ANSWER(DISK_GEOMETRY);
            if (Code == IOCTL_DISK_GET_DRIVE_GEOMETRY_EX) {
                if (Room < (ULONG) FIELD_OFFSET(DISK_GEOMETRY_EX, Data)) {
                    *Out = 0;
                    return STATUS_BUFFER_TOO_SMALL;
                }
                ((PDISK_GEOMETRY_EX) Buffer)->DiskSize.QuadPart = (LONGLONG) Entry->Length;
                *Out = FIELD_OFFSET(DISK_GEOMETRY_EX, Data);
            }
            Geometry->MediaType = FixedMedia;
            Geometry->BytesPerSector = Entry->SectorSize;
            Geometry->SectorsPerTrack = 63;
            Geometry->TracksPerCylinder = 255;
            Geometry->Cylinders.QuadPart = (LONGLONG) (Entry->Length / Entry->SectorSize / (63 * 255));
            return STATUS_SUCCESS;
        }

        case IOCTL_DISK_GET_PARTITION_INFO:
        {
            PPARTITION_INFORMATION  Partition = Buffer;

            ANSWER(PARTITION_INFORMATION);
            Partition->PartitionLength.QuadPart = (LONGLONG) Entry->Length;
            Partition->PartitionType = PARTITION_IFS;
            Partition->RecognizedPartition = TRUE;
            return STATUS_SUCCESS;
        }

        case IOCTL_DISK_GET_PARTITION_INFO_EX:
        {
            PPARTITION_INFORMATION_EX   Partition = Buffer;

            ANSWER(PARTITION_INFORMATION_EX);
            Partition->PartitionStyle = PARTITION_STYLE_MBR;
            Partition->PartitionLength.QuadPart = (LONGLONG) Entry->Length;
            Partition->Mbr.PartitionType = PARTITION_IFS;
            Partition->Mbr.RecognizedPartition = TRUE;
            return STATUS_SUCCESS;
        }

        case IOCTL_DISK_VERIFY:
        {
            PVERIFY_INFORMATION Verify = Buffer;

            if (In < sizeof(VERIFY_INFORMATION)) {
                return STATUS_INVALID_PARAMETER;
            }
            return Verify->StartingOffset.QuadPart >= 0 &&
                   (ULONGLONG) Verify->StartingOffset.QuadPart <= Entry->Length &&
                   Verify->Length <= Entry->Length - (ULONGLONG) Verify->StartingOffset.QuadPart ?
                   STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
        }

        case IOCTL_STORAGE_GET_HOTPLUG_INFO:
            *Out = Room;
            return RfsdDiskIoControl(Entry->Lower, Code, NULL, 0, Buffer, Out);

        case IOCTL_STORAGE_QUERY_PROPERTY:
            *Out = Room;
            return RfsdLuksProperty(Entry, Buffer, In, Out);
    }
#undef ANSWER

    // Among them those that name the disk: this volume has none that Windows can look at
    return STATUS_INVALID_DEVICE_REQUEST;
}

/* Every request for a decrypted volume.  Called by RfsdBuildRequest before anything else. */
NTSTATUS
RfsdLuksDispatch (IN PDEVICE_OBJECT DeviceObject, IN PIRP Irp)
{
    PLUKS_ENTRY         Entry = DeviceObject->DeviceExtension;
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS            Status;
    ULONG               Size;

    Irp->IoStatus.Information = 0;

    // Files opened before the volume went away still have to be closed
    if (IrpSp->MajorFunction == IRP_MJ_CLEANUP || IrpSp->MajorFunction == IRP_MJ_CLOSE) {
        Irp->IoStatus.Status = STATUS_SUCCESS;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }

    Status = IoAcquireRemoveLock(&Entry->Guard, Irp);
    if (!NT_SUCCESS(Status)) {
        Status = STATUS_DEVICE_DOES_NOT_EXIST;
        Irp->IoStatus.Status = Status;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return Status;
    }

    switch (IrpSp->MajorFunction) {

        case IRP_MJ_READ:
        case IRP_MJ_WRITE:
        case IRP_MJ_FLUSH_BUFFERS:
            return RfsdLuksQueue(Entry, Irp);

        case IRP_MJ_CREATE:
            Irp->IoStatus.Information = FILE_OPENED;
            Status = STATUS_SUCCESS;
            break;

        case IRP_MJ_SHUTDOWN:
            Status = STATUS_SUCCESS;
            break;

        case IRP_MJ_DEVICE_CONTROL:
            Status = STATUS_INVALID_DEVICE_REQUEST;
            if (METHOD_FROM_CTL_CODE(IrpSp->Parameters.DeviceIoControl.IoControlCode) == METHOD_BUFFERED &&
                KeGetCurrentIrql() == PASSIVE_LEVEL) {
                Size = IrpSp->Parameters.DeviceIoControl.OutputBufferLength;
                Status = RfsdLuksIoctl(Entry, IrpSp->Parameters.DeviceIoControl.IoControlCode, Irp->AssociatedIrp.SystemBuffer,
                                       IrpSp->Parameters.DeviceIoControl.InputBufferLength, &Size);
                Irp->IoStatus.Information = NT_ERROR(Status) ? 0 : Size;
            }
            break;

        case IRP_MJ_PNP:
            // Not a plug and play device: the answer stays the one the request came with
            Status = Irp->IoStatus.Status;
            break;

        default:
            Status = STATUS_INVALID_DEVICE_REQUEST;
    }

    Irp->IoStatus.Status = Status;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    IoReleaseRemoveLock(&Entry->Guard, Irp);
    return Status;
}

/* OPENING AND CLOSING ******************************************************/

static NTSTATUS
RfsdLuksOpenDevice (IN PCWSTR Name, IN ACCESS_MASK Access, IN ULONG Share, OUT PHANDLE Handle)
{
    OBJECT_ATTRIBUTES   Attributes;
    UNICODE_STRING      Text;
    IO_STATUS_BLOCK     IoStatus;

    RtlInitUnicodeString(&Text, Name);
    InitializeObjectAttributes(&Attributes, &Text, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    return ZwCreateFile(Handle, Access | SYNCHRONIZE, &Attributes, &IoStatus, NULL, 0, Share, FILE_OPEN,
                        FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT | FILE_NO_INTERMEDIATE_BUFFERING, NULL, 0);
}

static NTSTATUS
RfsdLuksFsctl (IN HANDLE Handle, IN ULONG Code)
{
    IO_STATUS_BLOCK IoStatus;

    return ZwFsControlFile(Handle, NULL, NULL, NULL, &IoStatus, Code, NULL, 0, NULL, 0);
}

/* Tells the mount manager that the volume is there, or takes its letter and its names back. */
static NTSTATUS
RfsdLuksTellManager (IN PLUKS_ENTRY Entry, IN BOOLEAN There)
{
    UCHAR               Buffer[sizeof(MOUNTMGR_MOUNT_POINT) + sizeof(MOUNTMGR_TARGET_NAME) + RFSD_LUKS_NAME * sizeof(WCHAR)];
    PMOUNTMGR_TARGET_NAME   Target = (PMOUNTMGR_TARGET_NAME) Buffer;
    PMOUNTMGR_MOUNT_POINT   Point = (PMOUNTMGR_MOUNT_POINT) Buffer;
    USHORT              Length = (USHORT) (wcslen(Entry->Name) * sizeof(WCHAR));
    UNICODE_STRING      Name;
    PFILE_OBJECT        File;
    PDEVICE_OBJECT      Manager;
    PVOID               Points = NULL;
    NTSTATUS            Status;
    ULONG               Size;

    RtlInitUnicodeString(&Name, MOUNTMGR_DEVICE_NAME);
    Status = IoGetDeviceObjectPointer(&Name, FILE_READ_ATTRIBUTES, &File, &Manager);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    RtlZeroMemory(Buffer, sizeof(Buffer));
    if (There) {
        Target->DeviceNameLength = Length;
        RtlCopyMemory(Target->DeviceName, Entry->Name, Length);
        Status = RfsdDiskIoControl(Manager, IOCTL_MOUNTMGR_VOLUME_ARRIVAL_NOTIFICATION, Target,
                                   FIELD_OFFSET(MOUNTMGR_TARGET_NAME, DeviceName) + Length, NULL, NULL);
    } else {
        Point->DeviceNameOffset = sizeof(MOUNTMGR_MOUNT_POINT);
        Point->DeviceNameLength = Length;
        RtlCopyMemory(Point + 1, Entry->Name, Length);
        Size = PAGE_SIZE;
        Points = ExAllocatePoolWithTag(NonPagedPool, Size, RFSD_POOL_TAG);
        Status = Points ? RfsdDiskIoControl(Manager, IOCTL_MOUNTMGR_DELETE_POINTS, Point, sizeof(MOUNTMGR_MOUNT_POINT) + Length, Points, &Size) :
                          STATUS_INSUFFICIENT_RESOURCES;
        if (Points) {
            ExFreePool(Points);
        }
    }
    ObDereferenceObject(File);
    return Status;
}

static VOID
RfsdLuksStopThreads (IN PLUKS_ENTRY Entry)
{
    PLUKS_WORKER    Worker;
    ULONG           i;

    // The queue is empty by now: each thread takes one count, finds nothing and ends
    KeReleaseSemaphore(&Entry->Work, IO_NO_INCREMENT, LUKS_THREADS, FALSE);

    for (i = 0; i < LUKS_THREADS; i++) {
        Worker = &Entry->Worker[i];
        if (Worker->Thread) {
            KeWaitForSingleObject(Worker->Thread, Executive, KernelMode, FALSE, NULL);
            ObDereferenceObject(Worker->Thread);
            Worker->Thread = NULL;
        }
        RfsdLuksDropCiphers(Worker);
        if (Worker->Irp) {
            IoFreeIrp(Worker->Irp);
            Worker->Irp = NULL;
        }
        if (Worker->Mdl) {
            IoFreeMdl(Worker->Mdl);
            Worker->Mdl = NULL;
        }
        if (Worker->Buffer) {
            RtlSecureZeroMemory(Worker->Buffer, LUKS_BUFFER);       // It held decrypted data
            ExFreePool(Worker->Buffer);
            Worker->Buffer = NULL;
        }
    }
}

/* Closes the volume by force, or takes a notification back, in another thread. */
static NTSTATUS
RfsdLuksDoLater (IN PDEVICE_OBJECT Device, IN PVOID Notification OPTIONAL)
{
    PLUKS_LATER Later = ExAllocatePoolWithTag(NonPagedPool, sizeof(LUKS_LATER), RFSD_POOL_TAG);

    if (!Later) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Later->WorkItem = IoAllocateWorkItem(RfsdGlobal->DeviceObject);
    if (!Later->WorkItem) {
        ExFreePool(Later);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Later->Device = Device;
    Later->Notification = Notification;
    ObReferenceObject(Device);
    IoQueueWorkItem(Later->WorkItem, RfsdLuksLater, DelayedWorkQueue, Later);
    return STATUS_SUCCESS;
}

/* The entry does without the disk.  The last one gives it back: others may open it again. */
static VOID
RfsdLuksDropDisk (IN PLUKS_ENTRY Entry)
{
    PLUKS_DISK  Disk;

    ExAcquireFastMutex(&LuksMutex);
    Disk = Entry->Disk;
    Entry->Disk = NULL;
    if (Disk && --Disk->Users) {
        Disk = NULL;
    }
    ExReleaseFastMutex(&LuksMutex);
    if (Disk) {
        if (Disk->File) {
            ObDereferenceObject(Disk->File);
        }
        ZwClose(Disk->Handle);
        ExFreePool(Disk);
    }
}

/*
 * Closes a volume.  Without Force, only if no file is open there; then nothing is lost.  With it,
 * what Windows still kept in memory is written if the disk is there, and open files become invalid.
 * Notified: called by RfsdLuksDiskChange, where the registration cannot be taken back.
 * PASSIVE_LEVEL.  Device is referenced by the caller.
 */
static NTSTATUS
RfsdLuksShut (IN PDEVICE_OBJECT Device, IN BOOLEAN Force, IN BOOLEAN Notified)
{
    PLUKS_ENTRY Entry = Device->DeviceExtension;
    HANDLE      Handle = NULL;
    PVOID       Notification;
    NTSTATUS    Status;

    if (Entry->Shown) {
        Status = RfsdLuksOpenDevice(Entry->Name, FILE_READ_DATA | FILE_WRITE_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &Handle);
        if (NT_SUCCESS(Status)) {
            Status = RfsdLuksFsctl(Handle, FSCTL_LOCK_VOLUME);
        } else {
            Handle = NULL;
        }
        if (!NT_SUCCESS(Status) && !Force) {
            if (Handle) {
                ZwClose(Handle);
            }
            return Status;
        }
    }
    if (InterlockedExchange(&Entry->Closing, 1)) {
        if (Handle) {
            ZwClose(Handle);
        }
        return STATUS_DEVICE_DOES_NOT_EXIST;        // Somebody else is closing it
    }
    if (Entry->Shown) {
        RfsdLuksTellManager(Entry, FALSE);
        if (Handle) {
            RfsdLuksFsctl(Handle, FSCTL_DISMOUNT_VOLUME);
            ZwClose(Handle);
        }
    }

    // From here on every request fails.  Those in progress are waited for.
    if (NT_SUCCESS(IoAcquireRemoveLock(&Entry->Guard, Entry))) {
        IoReleaseRemoveLockAndWait(&Entry->Guard, Entry);
    }
    RfsdLuksStopThreads(Entry);
    RtlSecureZeroMemory(&Entry->Key, sizeof(Entry->Key));

    Notification = InterlockedExchangePointer(&Entry->Notification, NULL);
    if (Notification && (!Notified || !NT_SUCCESS(RfsdLuksDoLater(Device, Notification)))) {
        // Only the lack of memory leaves it in place when Notified: the driver then cannot unload
        if (!Notified) {
            IoUnregisterPlugPlayNotificationEx(Notification);
        }
    }
    RfsdLuksDropDisk(Entry);

    ExAcquireFastMutex(&LuksMutex);
    if (LuksTable[Entry->Slot] == Device) {
        LuksTable[Entry->Slot] = NULL;
        ObDereferenceObject(Device);
    }
    ExReleaseFastMutex(&LuksMutex);

    IoDeleteDevice(Device);                         // Really gone with the last open file
    return STATUS_SUCCESS;
}

_Use_decl_annotations_
VOID
RfsdLuksLater (PDEVICE_OBJECT DeviceObject, PVOID Context)
{
    PLUKS_LATER Later = Context;

    UNREFERENCED_PARAMETER(DeviceObject);

    if (Later->Notification) {
        IoUnregisterPlugPlayNotificationEx(Later->Notification);
    } else {
        RfsdLuksShut(Later->Device, TRUE, FALSE);
    }
    ObDereferenceObject(Later->Device);
    IoFreeWorkItem(Later->WorkItem);
    ExFreePool(Later);
}

/* The disk of the encrypted volume is about to go, or is gone. */
_Use_decl_annotations_
NTSTATUS
RfsdLuksDiskChange (PVOID NotificationStructure, PVOID Context)
{
    PTARGET_DEVICE_REMOVAL_NOTIFICATION Change = NotificationStructure;
    PDEVICE_OBJECT                      Device = Context;
    NTSTATUS                            Status;

    if (IsEqualGUID(&Change->Event, &GUID_TARGET_DEVICE_QUERY_REMOVE)) {
        // "Safely remove": Windows waits for the answer.  With files in use the disk stays, as with NTFS.
        // Each logical volume is asked in turn: one without files in use may be closed before another refuses.
        Status = RfsdLuksShut(Device, FALSE, TRUE);
        return NT_SUCCESS(Status) || Status == STATUS_DEVICE_DOES_NOT_EXIST ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    }
    if (IsEqualGUID(&Change->Event, &GUID_TARGET_DEVICE_REMOVE_COMPLETE)) {
        RfsdLuksDoLater(Device, NULL);
    }
    return STATUS_SUCCESS;
}

/* Closes everything.  Force: even with open files. */
static VOID
RfsdLuksShutAll (IN BOOLEAN Force)
{
    PDEVICE_OBJECT  Device;
    ULONG           i;

    for (i = 0; i < RFSD_LUKS_MAX; i++) {
        ExAcquireFastMutex(&LuksMutex);
        Device = LuksTable[i];
        if (Device) {
            ObReferenceObject(Device);
        }
        ExReleaseFastMutex(&LuksMutex);
        if (Device) {
            RfsdLuksShut(Device, Force, FALSE);
            ObDereferenceObject(Device);
        }
    }
}

/*
 * The computer is about to leave its working state.  Hibernation, hybrid sleep and the "fast
 * startup" of Windows write the memory of the kernel to the disk, and nothing here says which
 * kind of sleep comes: the volumes are closed and their keys erased before all of them.
 */
_Use_decl_annotations_
VOID
RfsdLuksSleep (PVOID CallbackContext, PVOID Argument1, PVOID Argument2)
{
    UNREFERENCED_PARAMETER(CallbackContext);

    if ((ULONG_PTR) Argument1 == PO_CB_SYSTEM_STATE_LOCK && !Argument2 && KeGetCurrentIrql() == PASSIVE_LEVEL) {
        RfsdLuksShutAll(TRUE);
    }
}

static BOOLEAN
RfsdLuksKeyIsValid (IN PRFSD_LUKS_KEY Key, IN ULONGLONG Size)
{
    if (Key->Cipher == RFSD_LUKS_XTS ? Key->KeySize != 32 && Key->KeySize != 64 :
        Key->Cipher != RFSD_LUKS_CBC_ESSIV || (Key->KeySize != 16 && Key->KeySize != 24 && Key->KeySize != 32)) {
        return FALSE;
    }
    // The data come after the header, which no write must reach
    return Key->SectorSize >= LUKS_SECTOR && Key->SectorSize <= 4096 && !(Key->SectorSize & (Key->SectorSize - 1)) &&
           Key->Offset >= 4096 && !(Key->Offset % LUKS_SECTOR) && Key->Offset < Size &&
           Key->Length && !(Key->Length % LUKS_SECTOR) && Key->Length <= Size - Key->Offset;
}

/* Every piece is in the volume, where nothing but data can be, and no sector belongs to two of them. */
static BOOLEAN
RfsdLuksExtentsAreValid (IN PLUKS_ENTRY Entry, IN ULONGLONG Size, OUT PULONGLONG Total)
{
    PRFSD_LUKS_EXTENT   Extent = Entry->Extent;
    ULONG               i, j;

    *Total = 0;
    for (i = 0; i < Entry->ExtentCount; i++) {
        // The first page holds the label of LVM
        if (Extent[i].Start < 4096 || Extent[i].Start % 4096 || !Extent[i].Length || Extent[i].Length % 4096 ||
            Extent[i].Start >= Size || Extent[i].Length > Size - Extent[i].Start) {
            return FALSE;
        }
        for (j = 0; j < i; j++) {
            if (Extent[i].Start < Extent[j].Start + Extent[j].Length && Extent[j].Start < Extent[i].Start + Extent[i].Length) {
                return FALSE;
            }
        }
        *Total += Extent[i].Length;                 // Cannot overflow: the pieces are apart, inside Size
    }
    return TRUE;
}

/* Another open volume of the same disk: both must be logical volumes, of the same kind, and apart. */
static BOOLEAN
RfsdLuksMayShare (IN PLUKS_ENTRY Entry, IN PLUKS_ENTRY Other)
{
    ULONG   i, j;

    if (!Entry->ExtentCount || !Other->ExtentCount || Entry->InLvm != Other->InLvm) {
        return FALSE;
    }
    if (!Entry->InLvm && RtlCompareMemory(&Entry->Key, &Other->Key, sizeof(RFSD_LUKS_KEY)) != sizeof(RFSD_LUKS_KEY)) {
        return FALSE;
    }
    for (i = 0; i < Entry->ExtentCount; i++) {
        for (j = 0; j < Other->ExtentCount; j++) {
            if (Entry->Extent[i].Start < Other->Extent[j].Start + Other->Extent[j].Length &&
                Other->Extent[j].Start < Entry->Extent[i].Start + Entry->Extent[i].Length) {
                return FALSE;
            }
        }
    }
    return TRUE;
}

/* The disk that another entry already has, or a new one.  Entry->Extent has been checked, except its end. */
static NTSTATUS
RfsdLuksTakeDisk (IN PLUKS_ENTRY Entry)
{
    PLUKS_DISK  Disk = NULL;
    PLUKS_ENTRY Other;
    BOOLEAN     Refused = FALSE;
    NTSTATUS    Status;
    ULONG       i;

    ExAcquireFastMutex(&LuksMutex);
    for (i = 0; i < RFSD_LUKS_MAX; i++) {
        Other = LuksTable[i] ? LuksTable[i]->DeviceExtension : NULL;
        if (!Other || Other == Entry || !Other->Disk || _wcsicmp(Other->Source, Entry->Source)) {
            continue;
        }
        if (Other->Closing || !RfsdLuksMayShare(Entry, Other)) {
            Refused = TRUE;
        } else {
            Disk = Other->Disk;
        }
    }
    if (Disk && !Refused) {
        Disk->Users++;
        Entry->Disk = Disk;
    }
    ExReleaseFastMutex(&LuksMutex);
    if (Refused) {
        return STATUS_SHARING_VIOLATION;
    }
    if (Disk) {
        return STATUS_SUCCESS;
    }

    Disk = ExAllocatePoolWithTag(NonPagedPool, sizeof(LUKS_DISK), RFSD_POOL_TAG);
    if (!Disk) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Disk->Users = 1;
    Disk->File = NULL;

    // Nobody else may have it open: not even for reading, since the disk must not change under us.
    // Other logical volumes are the exception: urfsd.dll must read them to find their own LUKS volumes.
    // No FSCTL_LOCK_VOLUME: when a locked handle closes, the raw file system waits for plug and play,
    // and RfsdLuksDiskChange closes this one while plug and play waits for it.
    Status = RfsdLuksOpenDevice(Entry->Source, FILE_READ_DATA | (Entry->ReadOnly ? 0 : FILE_WRITE_DATA),
                                Entry->InLvm ? FILE_SHARE_READ : 0, &Disk->Handle);
    if (!NT_SUCCESS(Status)) {
        ExFreePool(Disk);
        return Status;
    }
    Status = ObReferenceObjectByHandle(Disk->Handle, 0, *IoFileObjectType, KernelMode, &Disk->File, NULL);
    if (!NT_SUCCESS(Status)) {
        Disk->File = NULL;
    }
    ExAcquireFastMutex(&LuksMutex);
    Entry->Disk = Disk;                             // On failure, RfsdLuksShut gives it back
    ExReleaseFastMutex(&LuksMutex);
    return Status;
}

/* Takes the encrypted volume, checks that it is one, and reads what the decrypted one must know. */
static NTSTATUS
RfsdLuksOpenLower (IN PLUKS_ENTRY Entry)
{
    GET_LENGTH_INFORMATION  Length;
    DISK_GEOMETRY           Geometry;
    IO_STATUS_BLOCK         IoStatus;
    LARGE_INTEGER           Start = { 0 };
    ULONGLONG               Total = 0;
    NTSTATUS                Status;
    PUCHAR                  Page;
    ULONG                   Size;

    if (!RfsdLuksExtentsAreValid(Entry, MAXLONGLONG, &Total) || (Entry->InLvm && !Entry->ExtentCount)) {
        return STATUS_INVALID_PARAMETER;
    }
    Status = RfsdLuksTakeDisk(Entry);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Entry->Lower = Entry->Disk->File->DeviceObject;     // The volume itself, below the raw file system
    if (Entry->Lower->DeviceType != FILE_DEVICE_DISK || Entry->Lower->DriverObject == RfsdGlobal->DriverObject) {
        return STATUS_UNRECOGNIZED_VOLUME;              // A volume in a volume would only use up the stack
    }
    Entry->Removable = BooleanFlagOn(Entry->Lower->Characteristics, FILE_REMOVABLE_MEDIA);
    Entry->Lower = IoGetAttachedDevice(Entry->Lower);
    if (Entry->Removable) {
        Size = sizeof(Entry->MediaCount);
        Status = RfsdAskDisk(Entry->Lower, IOCTL_DISK_CHECK_VERIFY, &Entry->MediaCount, &Size);
        if (RfsdIsMemoryShort(Status)) {
            return Status;                              // Another card would not be noticed
        }
        Entry->MediaKnown = NT_SUCCESS(Status) && Size == sizeof(Entry->MediaCount);
    }

    if (Entry->InLvm) {
        Start.QuadPart = (LONGLONG) Entry->Extent[0].Start;     // The LUKS header is at the start of the logical volume
    }
    Page = ExAllocatePoolWithTag(NonPagedPool, PAGE_SIZE, RFSD_POOL_TAG);
    if (!Page) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Status = ZwReadFile(Entry->Disk->Handle, NULL, NULL, NULL, &IoStatus, Page, PAGE_SIZE, &Start, NULL);
    if (NT_SUCCESS(Status) && RtlCompareMemory(Page, "LUKS\xBA\xBE", 6) != 6) {
        Status = STATUS_UNRECOGNIZED_VOLUME;
    }
    if (NT_SUCCESS(Status)) {
        RtlCopyMemory(Entry->Id, "RfsdLuks", 8);
        RtlCopyMemory(Entry->Id + 8, Page + 168, 40);   // The UUID, at the same place in LUKS1 and LUKS2
        // Two copies of a disk have the same UUID, and the mount manager must not take one for the other
        RtlStringCbPrintfA(Entry->Id + 48, sizeof(Entry->Id) - 48, "%07lx", Entry->Number);
        Entry->IdLength = sizeof(Entry->Id);
    }
    ExFreePool(Page);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    Size = sizeof(Length);
    Status = RfsdDiskIoControl(Entry->Lower, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &Length, &Size);
    if (NT_SUCCESS(Status)) {
        Size = sizeof(Geometry);
        Status = RfsdDiskIoControl(Entry->Lower, IOCTL_DISK_GET_DRIVE_GEOMETRY, NULL, 0, &Geometry, &Size);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    // What the pieces are in: the disk, or the data of the LUKS volume
    if (!RfsdLuksKeyIsValid(&Entry->Key, Entry->InLvm ? Total : (ULONGLONG) Length.Length.QuadPart) ||
        !RfsdLuksExtentsAreValid(Entry, Entry->InLvm ? (ULONGLONG) Length.Length.QuadPart : Entry->Key.Length, &Total)) {
        return STATUS_INVALID_PARAMETER;
    }
    Entry->SectorSize = max(Entry->Key.SectorSize, Geometry.BytesPerSector);
    if (Entry->SectorSize > PAGE_SIZE || Entry->SectorSize & (Entry->SectorSize - 1) || Entry->Key.Offset % Geometry.BytesPerSector) {
        return STATUS_NOT_SUPPORTED;
    }
    if (Entry->InLvm && Entry->Key.Offset % Entry->SectorSize) {
        return STATUS_NOT_SUPPORTED;                // A sector could be in two pieces
    }
    Entry->Length = Entry->ExtentCount && !Entry->InLvm ? Total : Entry->Key.Length;
    Entry->Length -= Entry->Length % Entry->SectorSize;
    return Entry->Length ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

static NTSTATUS
RfsdLuksStartThreads (IN PLUKS_ENTRY Entry)
{
    OBJECT_ATTRIBUTES   Attributes;
    PLUKS_WORKER        Worker;
    HANDLE              Handle = NULL;
    NTSTATUS            Status = STATUS_SUCCESS;
    ULONG               i;

    InitializeObjectAttributes(&Attributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);

    for (i = 0; i < LUKS_THREADS && NT_SUCCESS(Status); i++) {

        Worker = &Entry->Worker[i];
        Worker->Entry = Entry;
        Worker->Buffer = ExAllocatePoolWithTag(NonPagedPool, LUKS_BUFFER, RFSD_POOL_TAG);
        Worker->Irp = IoAllocateIrp(Entry->Lower->StackSize, FALSE);
        Worker->Mdl = Worker->Buffer ? IoAllocateMdl(Worker->Buffer, LUKS_BUFFER, FALSE, FALSE, NULL) : NULL;
        if (!Worker->Irp || !Worker->Mdl) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }

        Status = RfsdLuksMakeCiphers(Worker);
        if (NT_SUCCESS(Status)) {
            Status = PsCreateSystemThread(&Handle, THREAD_ALL_ACCESS, &Attributes, NULL, NULL, RfsdLuksThread, Worker);
        }
        if (NT_SUCCESS(Status)) {
            ObReferenceObjectByHandle(Handle, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, &Worker->Thread, NULL);
            ZwClose(Handle);
        }
    }
    return Status;
}

static VOID
RfsdLuksDescribe (IN PLUKS_ENTRY Entry, OUT PRFSD_LUKS_ENTRY Answer)
{
    Answer->Flags = (Entry->ReadOnly ? RFSD_LUKS_READ_ONLY : 0) | (Entry->InLvm ? RFSD_LUKS_IN_LVM : 0);
    RtlCopyMemory(Answer->Source, Entry->Source, sizeof(Answer->Source));
    RtlCopyMemory(Answer->Name, Entry->Name, sizeof(Answer->Name));
    RtlCopyMemory(Answer->Id, Entry->Volume, sizeof(Answer->Id));
}

static NTSTATUS
RfsdLuksOpen (IN PRFSD_LUKS_OPEN Request, OUT PRFSD_LUKS_ENTRY Answer)
{
    // Like a real disk: administrators do what they want, users may only go through it to its files
    DECLARE_CONST_UNICODE_STRING(Security, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GX;;;WD)(A;;GX;;;RC)");
    WCHAR               Text[RFSD_LUKS_NAME];
    UNICODE_STRING      Name;
    PDEVICE_OBJECT      Device;
    PLUKS_ENTRY         Entry;
    NTSTATUS            Status;
    ULONG               Number, i;

    RtlZeroMemory(Text, sizeof(Text));              // All of it is given back to the program

    // The mount manager remembers names: one that was used is not given to another volume
    Number = (ULONG) InterlockedIncrement(&LuksNumber);
    Status = RtlStringCbPrintfW(Text, sizeof(Text), RFSD_LUKS_DEVICE L"%lu", Number);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    RtlInitUnicodeString(&Name, Text);
    Status = IoCreateDeviceSecure(RfsdGlobal->DriverObject, sizeof(LUKS_ENTRY), &Name, FILE_DEVICE_DISK, 0, FALSE,
                                  &Security, NULL, &Device);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    Entry = Device->DeviceExtension;
    RtlZeroMemory(Entry, sizeof(LUKS_ENTRY));
    Entry->Device = Device;
    Entry->Number = Number;
    Entry->ReadOnly = (Request->Flags & RFSD_LUKS_READ_ONLY) != 0;
    RtlCopyMemory(Entry->Name, Text, sizeof(Text));
    RtlCopyMemory(Entry->Source, Request->Source, sizeof(Entry->Source));
    Entry->Key = Request->Key;
    RtlCopyMemory(Entry->Volume, Request->Id, sizeof(Entry->Volume));
    Entry->InLvm = (Request->Flags & RFSD_LUKS_IN_LVM) != 0;
    Entry->ExtentCount = Request->ExtentCount;
    RtlCopyMemory(Entry->Extent, Request->Extent, sizeof(Entry->Extent));
    IoInitializeRemoveLock(&Entry->Guard, RFSD_POOL_TAG, 0, 0);
    InitializeListHead(&Entry->Queue);
    KeInitializeSpinLock(&Entry->QueueLock);
    KeInitializeSemaphore(&Entry->Work, 0, MAXLONG);

    ExAcquireFastMutex(&LuksMutex);
    for (i = 0; i < RFSD_LUKS_MAX && LuksTable[i]; i++) {
    }
    if (i < RFSD_LUKS_MAX) {
        ObReferenceObject(Device);                  // For the table
        LuksTable[i] = Device;
        Entry->Slot = i;
    }
    ExReleaseFastMutex(&LuksMutex);
    if (i == RFSD_LUKS_MAX) {
        RtlSecureZeroMemory(&Entry->Key, sizeof(Entry->Key));
        IoDeleteDevice(Device);
        return STATUS_TOO_MANY_OPENED_FILES;
    }
    ObReferenceObject(Device);                      // For this function

    Status = RfsdLuksOpenLower(Entry);
    if (NT_SUCCESS(Status)) {
        Status = RfsdLuksStartThreads(Entry);
    }
    if (NT_SUCCESS(Status)) {
        Device->Flags |= DO_DIRECT_IO;
        Device->SectorSize = (USHORT) Entry->SectorSize;
        Device->AlignmentRequirement = FILE_WORD_ALIGNMENT;
        Device->Flags &= ~DO_DEVICE_INITIALIZING;

        // Anything else than ReiserFS is given back without having been shown to anybody
        Status = RfsdProbeVolume(Device);
    }
    if (NT_SUCCESS(Status)) {
        Status = IoRegisterPlugPlayNotification(EventCategoryTargetDeviceChange, 0, Entry->Disk->File,
                                                RfsdGlobal->DriverObject, RfsdLuksDiskChange, Device, &Entry->Notification);
    }
    if (NT_SUCCESS(Status)) {
        Entry->Shown = TRUE;
        RtlInitUnicodeString(&Name, Entry->Name);
        Status = RfsdLuksTellManager(Entry, TRUE);
        if (NT_SUCCESS(Status)) {
            // Without a letter, for instance after "mountvol /N", the volume still has its name
            RfsdAssignDriveLetter(&Name, FALSE);
        }
    }

    if (NT_SUCCESS(Status)) {
        RfsdLuksDescribe(Entry, Answer);
    } else {
        RfsdLuksShut(Device, TRUE, FALSE);
    }
    ObDereferenceObject(Device);
    return Status;
}

static NTSTATUS
RfsdLuksClose (IN PRFSD_LUKS_ENTRY Request)
{
    PDEVICE_OBJECT  Device = NULL;
    PLUKS_ENTRY     Entry;
    NTSTATUS        Status;
    ULONG           i;

    ExAcquireFastMutex(&LuksMutex);
    for (i = 0; i < RFSD_LUKS_MAX && !Device; i++) {
        if (LuksTable[i]) {
            Entry = LuksTable[i]->DeviceExtension;
            if (!wcscmp(Entry->Name, Request->Name)) {
                Device = LuksTable[i];
                ObReferenceObject(Device);
            }
        }
    }
    ExReleaseFastMutex(&LuksMutex);
    if (!Device) {
        return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    Status = RfsdLuksShut(Device, (Request->Flags & RFSD_LUKS_FORCE) != 0, FALSE);
    ObDereferenceObject(Device);
    return Status;
}

/*
 * IOCTL_RFSD_LUKS_*, sent to \Rfsd.  Called by RfsdBuildRequest before it enters the file system:
 * this code opens files and volumes, as a program would.  FALSE: not for us.
 */
BOOLEAN
RfsdLuksControl (IN PDEVICE_OBJECT DeviceObject, IN PIRP Irp, OUT PNTSTATUS Result)
{
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PVOID               Buffer = Irp->AssociatedIrp.SystemBuffer;
    ULONG               Code, In, Out, Count = 0, i;
    PRFSD_LUKS_OPEN     Request;
    PRFSD_LUKS_ENTRY    Answer = Buffer;
    PLUKS_ENTRY         Entry;
    NTSTATUS            Status;

    if (DeviceObject != RfsdGlobal->DeviceObject || IrpSp->MajorFunction != IRP_MJ_DEVICE_CONTROL) {
        return FALSE;
    }
    Code = IrpSp->Parameters.DeviceIoControl.IoControlCode;
    In = IrpSp->Parameters.DeviceIoControl.InputBufferLength;
    Out = IrpSp->Parameters.DeviceIoControl.OutputBufferLength;
    if (Code != IOCTL_RFSD_LUKS_OPEN && Code != IOCTL_RFSD_LUKS_CLOSE && Code != IOCTL_RFSD_LUKS_LIST) {
        return FALSE;
    }

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        Status = STATUS_INVALID_DEVICE_REQUEST;
    } else if (!SeSinglePrivilegeCheck(RtlConvertLongToLuid(SE_MANAGE_VOLUME_PRIVILEGE), Irp->RequestorMode)) {
        Status = STATUS_PRIVILEGE_NOT_HELD;         // Only an elevated administrator has it
    } else if (Code == IOCTL_RFSD_LUKS_OPEN) {

        Status = STATUS_INVALID_PARAMETER;
        if (In == sizeof(RFSD_LUKS_OPEN) && Out >= sizeof(RFSD_LUKS_ENTRY)) {
            Request = ExAllocatePoolWithTag(NonPagedPool, sizeof(RFSD_LUKS_OPEN), RFSD_POOL_TAG);
            if (Request) {
                RtlCopyMemory(Request, Buffer, sizeof(RFSD_LUKS_OPEN));
                if (Request->Size == sizeof(RFSD_LUKS_OPEN) && !(Request->Flags & ~(RFSD_LUKS_READ_ONLY | RFSD_LUKS_IN_LVM)) &&
                    Request->ExtentCount <= RFSD_LUKS_EXTENTS) {
                    Request->Source[RFSD_LUKS_NAME - 1] = 0;
                    Request->Id[RFSD_LUKS_ID - 1] = 0;
                    RtlSecureZeroMemory(Buffer, In);
                    RtlZeroMemory(Answer, sizeof(RFSD_LUKS_ENTRY));
                    Status = RfsdLuksOpen(Request, Answer);
                    Count = 1;
                }
                RtlSecureZeroMemory(Request, sizeof(RFSD_LUKS_OPEN));
                ExFreePool(Request);
            } else {
                Status = STATUS_INSUFFICIENT_RESOURCES;
            }
        }

    } else if (Code == IOCTL_RFSD_LUKS_CLOSE) {

        Status = STATUS_INVALID_PARAMETER;
        if (In == sizeof(RFSD_LUKS_ENTRY)) {
            Answer->Name[RFSD_LUKS_NAME - 1] = 0;
            Status = RfsdLuksClose(Answer);
        }

    } else {

        Status = STATUS_SUCCESS;
        ExAcquireFastMutex(&LuksMutex);
        for (i = 0; i < RFSD_LUKS_MAX; i++) {
            if (!LuksTable[i]) {
                continue;
            }
            Entry = LuksTable[i]->DeviceExtension;
            if (!Entry->Shown || Entry->Closing) {
                continue;
            }
            if ((Count + 1) * sizeof(RFSD_LUKS_ENTRY) > Out) {
                Status = STATUS_BUFFER_OVERFLOW;
                break;
            }
            RfsdLuksDescribe(Entry, &Answer[Count]);
            Count++;
        }
        ExReleaseFastMutex(&LuksMutex);
    }

    // Whatever happened, the key does not stay in the buffer of the request
    if (Code == IOCTL_RFSD_LUKS_OPEN && !NT_SUCCESS(Status) && Buffer) {
        RtlSecureZeroMemory(Buffer, max(In, Out));
    }
    Irp->IoStatus.Information = NT_ERROR(Status) ? 0 : Count * sizeof(RFSD_LUKS_ENTRY);
    Irp->IoStatus.Status = Status;
    *Result = Status;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return TRUE;
}

/* STARTING AND STOPPING ****************************************************/

VOID
RfsdLuksStart (VOID)
{
    OBJECT_ATTRIBUTES   Attributes;
    UNICODE_STRING      Name;

    ExInitializeFastMutex(&LuksMutex);

    RtlInitUnicodeString(&Name, L"\\Callback\\PowerState");
    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ExCreateCallback(&LuksPowerObject, &Attributes, FALSE, TRUE))) {
        LuksPower = ExRegisterCallback(LuksPowerObject, RfsdLuksSleep, NULL);
    } else {
        LuksPowerObject = NULL;
    }
}

/* Before the driver unloads.  TRUE if no decrypted volume is left. */
BOOLEAN
RfsdLuksIsIdle (VOID)
{
    BOOLEAN Idle = TRUE;
    ULONG   i;

    ExAcquireFastMutex(&LuksMutex);
    for (i = 0; i < RFSD_LUKS_MAX; i++) {
        if (LuksTable[i]) {
            Idle = FALSE;
        }
    }
    ExReleaseFastMutex(&LuksMutex);
    return Idle;
}

VOID
RfsdLuksStop (VOID)
{
    if (LuksPower) {
        ExUnregisterCallback(LuksPower);
        LuksPower = NULL;
    }
    if (LuksPowerObject) {
        ObDereferenceObject(LuksPowerObject);
        LuksPowerObject = NULL;
    }
    if (LuksXts) {
        BCryptCloseAlgorithmProvider(LuksXts, 0);
        LuksXts = NULL;
    }
    if (LuksCbc) {
        BCryptCloseAlgorithmProvider(LuksCbc, 0);
        LuksCbc = NULL;
    }
    if (LuksEcb) {
        BCryptCloseAlgorithmProvider(LuksEcb, 0);
        LuksEcb = NULL;
    }
}
