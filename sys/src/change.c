/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             change.c
 * PURPOSE:          What Windows asks to change, turned into the transactions of object.c.
 *
 * Off unless the registry value WritingSupport is set, and only for volumes that object.c
 * can change safely.  Any other volume stays read-only, as before.
 *
 * On a disk that can be unplugged, what a program writes goes there before its request ends.
 *
 * On the others, as Windows does with its own file systems, it stays in the cache first and
 * Windows writes it a little later, with paging requests.  Meanwhile the file is "ahead" of the
 * disk:
 *   - the blocks it will need are promised to it at once, so that a full disk is reported to
 *     the program, never discovered later;
 *   - on the disk the file only grows with its contents: after a power cut the end is missing,
 *     or reads as zeros, but nothing old ever shows;
 *   - flushing the file or the volume, writing through and writing without the cache leave
 *     nothing behind.
 * Files changed through a mapping are written later on every disk.
 *
 * The names, the sizes and the places of the blocks follow within a second, together, in one
 * transaction (see transact.c).  They do not wait when a program flushes the file or writes
 * through, nor, on a disk that can be unplugged, when it closes a file it has changed or when
 * it creates, renames or deletes one.
 *
 * Locks, in this order:
 *   Vcb->MainResource       names and lists; exclusive for everything but reads and writes
 *   Fcb->MainResource       contents of a file, as seen by programs; Windows takes it before us to create a
 *                           section, and then may ask for a new size: see RfsdChangeInformation
 *   Fcb->PagingIoResource   sizes and blocks of a file; never held during a flush or a purge
 *   Vcb->TreeResource       the blocks of the tree: shared to read, exclusive for a transaction
 *   Vcb->AheadMutex         the files that are ahead; only TrimMutex is taken while it is held
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"
#include <initguid.h>
#include <ioevent.h>
#include <ntddstor.h>
#include <ntddvol.h>

#if RFSD_JOURNAL_WRITE

NTKERNELAPI PUCHAR NTAPI PsGetProcessImageFileName(PEPROCESS Process);

/* GLOBALS ******************************************************************/

extern PRFSD_GLOBAL RfsdGlobal;

/* DEFINITIONS **************************************************************/

#define WRITE_PART      (1024 * 1024)       // Lets the readers in between two parts

#define AHEAD_MARGIN    2048                // Free blocks that no file waiting in the cache can count on
#define ROOM_MARGIN     256                 // For the names and the tree

#define COMMIT_DELAY    (-10 * 1000 * 1000)     // 1 second

static KEVENT   CommitStop;     // Set when the driver is about to unload
static KEVENT   CommitWake;     // Set when a volume has changes to commit
static PVOID    CommitThread;   // Without it, every change is committed at once

static KSTART_ROUTINE RfsdCommitThread;
static VOID RfsdLogDamage(IN PRFSD_VCB Vcb);
static VOID RfsdTellFailure(IN PRFSD_VCB Vcb);
static PDEVICE_OBJECT RfsdFindPdo(IN PDEVICE_OBJECT TargetDevice);
static NTSTATUS RfsdAlertDamage(IN PRFSD_VCB Vcb);
static VOID RfsdTellDamage(IN PRFSD_VCB Vcb);
static BOOLEAN RfsdCanBeUnplugged(IN PRFSD_VCB Vcb);
static BOOLEAN RfsdDiskSays(IN PRFSD_VCB Vcb, IN STORAGE_PROPERTY_ID Property);
static ULONG RfsdGetSetting(IN ULONG Root, IN PCWSTR Path, IN PCWSTR Name, IN ULONG Default);
static ULONG RfsdNow(VOID);
static NTSTATUS RfsdEndChange(IN PRFSD_VCB Vcb, IN NTSTATUS Status);
static NTSTATUS RfsdSyncNames(IN PRFSD_VCB Vcb, IN NTSTATUS Status);
static NTSTATUS RfsdNameToDisk(IN PUNICODE_STRING Name, OUT POEM_STRING Disk);
static BOOLEAN RfsdIsNewNameValid(IN PUNICODE_STRING Name);
static NTSTATUS RfsdResize(IN PRFSD_VCB Vcb, IN OUT PRFSD_OPTIMIZE Optimize, IN PFILE_OBJECT FileObject, IN BOOLEAN Tool);
static NTSTATUS RfsdResizeToEnd(IN PRFSD_VCB Vcb, IN ULONG Blocks, IN PFILE_OBJECT FileObject);
static VOID RfsdGrowUnderFve(IN PRFSD_VCB Vcb);
static VOID RfsdLetVcbGo(IN PRFSD_VCB Vcb);
static BOOLEAN RfsdIsLinuxName(IN PRFSD_MCB Directory, IN PUNICODE_STRING Name);
static VOID RfsdReloadInodes(IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Key);
static VOID RfsdSetSizes(IN PRFSD_FCB Fcb, IN LONGLONG Size);
static NTSTATUS RfsdWriteParts(IN PRFSD_FCB Fcb, IN LONGLONG Offset, IN PUCHAR Buffer, IN ULONG Length, IN ULONG Time, IN BOOLEAN Later, IN BOOLEAN KeepHoles, OUT PULONG Written);
static ULONG RfsdBlocksFor(IN PRFSD_VCB Vcb, IN LONGLONG Size);
static VOID RfsdPromise(IN PRFSD_FCB Fcb, IN ULONG Blocks);
static BOOLEAN RfsdGoAhead(IN PRFSD_FCB Fcb, IN LONGLONG Size);
static VOID RfsdCatchUp(IN PRFSD_FCB Fcb, IN LONGLONG Offset, IN LONGLONG End);
static VOID RfsdMakeRoom(IN PRFSD_VCB Vcb, IN ULONG Blocks);
static VOID RfsdSetSizeAhead(IN PRFSD_FCB Fcb, IN LONGLONG Size);
static NTSTATUS RfsdWriteAhead(IN PRFSD_FCB Fcb, IN PFILE_OBJECT FileObject, IN PLARGE_INTEGER Offset, IN ULONG Length, IN PVOID Buffer);
static VOID RfsdZeroOldEnd(IN PRFSD_FCB Fcb, IN PFILE_OBJECT FileObject, IN LONGLONG OldSize, IN LONGLONG Next);
static VOID RfsdForgetMcb(IN PRFSD_VCB Vcb, IN PRFSD_MCB Mcb);
static BOOLEAN RfsdIsBelow(IN PRFSD_MCB Mcb, IN PRFSD_MCB Top);
static VOID RfsdNotifyName(IN PRFSD_VCB Vcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name, IN ULONG Filter, IN ULONG Action);
static NTSTATUS RfsdFindReplaced(IN PRFSD_VCB Vcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name, IN PRFSD_MCB Source, IN BOOLEAN Replace, OUT PRFSD_MCB *Found);
static NTSTATUS RfsdMoveMcb(IN PRFSD_VCB Vcb, IN PRFSD_MCB Mcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name, IN PRFSD_MCB Replaced OPTIONAL);
static NTSTATUS RfsdRename(IN PRFSD_IRP_CONTEXT IrpContext, IN PRFSD_FCB Fcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name, IN BOOLEAN Replace);
static NTSTATUS RfsdLink(IN PRFSD_FCB Fcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name, IN BOOLEAN Replace);
static NTSTATUS RfsdSetDisposition(IN PRFSD_IRP_CONTEXT IrpContext, IN PRFSD_FCB Fcb, IN BOOLEAN Delete);
static NTSTATUS RfsdSetBasic(IN PRFSD_FCB Fcb, IN PFILE_BASIC_INFORMATION Info);
static NTSTATUS RfsdSkipVolumeName(IN PRFSD_VCB Vcb, IN OUT PUNICODE_STRING Path);
static NTSTATUS RfsdTrueBitmap(IN PRFSD_VCB Vcb, IN PIRP Irp);
static NTSTATUS RfsdLinkTarget(IN PRFSD_MCB Directory, IN PUNICODE_STRING Path, IN BOOLEAN FromRoot, OUT POEM_STRING Target);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(INIT, RfsdStartCommits)
#pragma alloc_text(PAGE, RfsdStopCommits)
#pragma alloc_text(PAGE, RfsdCommitThread)
#pragma alloc_text(PAGE, RfsdReportDamage)
#pragma alloc_text(PAGE, RfsdLogDamage)
#pragma alloc_text(PAGE, RfsdTellFailure)
#pragma alloc_text(PAGE, RfsdTellLoss)
#pragma alloc_text(PAGE, RfsdNotePages)
#pragma alloc_text(PAGE, RfsdNotePagesRead)
#pragma alloc_text(PAGE, RfsdIsRefused)
#pragma alloc_text(PAGE, RfsdTakeLoss)
#pragma alloc_text(PAGE, RfsdFlushContents)
#pragma alloc_text(PAGE, RfsdFindPdo)
#pragma alloc_text(PAGE, RfsdAlertDamage)
#pragma alloc_text(PAGE, RfsdAskForAlert)
#pragma alloc_text(PAGE, RfsdTellDamage)
#pragma alloc_text(PAGE, RfsdSyncChanges)
#pragma alloc_text(PAGE, RfsdSyncPlaces)
#pragma alloc_text(PAGE, RfsdMoveOpenFile)
#pragma alloc_text(PAGE, RfsdSyncNames)
#pragma alloc_text(PAGE, RfsdSendChanges)
#pragma alloc_text(PAGE, RfsdCanBeUnplugged)
#pragma alloc_text(PAGE, RfsdDiskSays)
#pragma alloc_text(PAGE, RfsdGetSetting)
#pragma alloc_text(PAGE, RfsdOptimize)
#pragma alloc_text(PAGE, RfsdIsSizeTool)
#pragma alloc_text(PAGE, RfsdCanResize)
#pragma alloc_text(PAGE, RfsdRefuseTool)
#pragma alloc_text(PAGE, RfsdTrueBitmap)
#pragma alloc_text(PAGE, RfsdSizeRequest)
#pragma alloc_text(PAGE, RfsdResize)
#pragma alloc_text(PAGE, RfsdResizeToEnd)
#pragma alloc_text(PAGE, RfsdGrowUnderFve)
#pragma alloc_text(PAGE, RfsdLetVcbGo)
#pragma alloc_text(PAGE, RfsdNow)
#pragma alloc_text(PAGE, RfsdEndChange)
#pragma alloc_text(PAGE, RfsdNameToDisk)
#pragma alloc_text(PAGE, RfsdIsNewNameValid)
#pragma alloc_text(PAGE, RfsdIsLinuxName)
#pragma alloc_text(PAGE, RfsdReloadInode)
#pragma alloc_text(PAGE, RfsdReloadInodes)
#pragma alloc_text(PAGE, RfsdSetSizes)
#pragma alloc_text(PAGE, RfsdWriteParts)
#pragma alloc_text(PAGE, RfsdBlocksFor)
#pragma alloc_text(PAGE, RfsdPromise)
#pragma alloc_text(PAGE, RfsdGoAhead)
#pragma alloc_text(PAGE, RfsdCatchUp)
#pragma alloc_text(PAGE, RfsdMakeRoom)
#pragma alloc_text(PAGE, RfsdLeaveAhead)
#pragma alloc_text(PAGE, RfsdLookAhead)
#pragma alloc_text(PAGE, RfsdSettleFile)
#pragma alloc_text(PAGE, RfsdSetSizeAhead)
#pragma alloc_text(PAGE, RfsdWriteAhead)
#pragma alloc_text(PAGE, RfsdForgetMcb)
#pragma alloc_text(PAGE, RfsdIsBelow)
#pragma alloc_text(PAGE, RfsdNotifyName)
#pragma alloc_text(PAGE, RfsdFindReplaced)
#pragma alloc_text(PAGE, RfsdMoveMcb)
#pragma alloc_text(PAGE, RfsdRename)
#pragma alloc_text(PAGE, RfsdLink)
#pragma alloc_text(PAGE, RfsdSetDisposition)
#pragma alloc_text(PAGE, RfsdSetBasic)
#pragma alloc_text(PAGE, RfsdSkipVolumeName)
#pragma alloc_text(PAGE, RfsdLinkTarget)
#pragma alloc_text(PAGE, RfsdSetReparsePoint)
#pragma alloc_text(PAGE, RfsdAllowWriting)
#pragma alloc_text(PAGE, RfsdSuspendWriting)
#pragma alloc_text(PAGE, RfsdAbandonWriting)
#pragma alloc_text(PAGE, RfsdResumeWriting)
#pragma alloc_text(PAGE, RfsdWriteFile)
#pragma alloc_text(PAGE, RfsdZeroOldEnd)
#pragma alloc_text(PAGE, RfsdChangeSize)
#pragma alloc_text(PAGE, RfsdNewObject)
#pragma alloc_text(PAGE, RfsdCheckOtherNames)
#pragma alloc_text(PAGE, RfsdDeleteOnCleanup)
#pragma alloc_text(PAGE, RfsdChangeInformation)
#endif

#define RfsdBeginChange(Vcb)    ExAcquireResourceExclusiveLite(&(Vcb)->TreeResource, TRUE)

#define SAME_OBJECT(A, B)       ((A)->k_dir_id == (B)->k_dir_id && (A)->k_objectid == (B)->k_objectid)

/* TOOLS ********************************************************************/

static ULONG
RfsdNow (VOID)
{
    LARGE_INTEGER Time;

    PAGED_CODE();

    KeQuerySystemTime(&Time);
    return RfsdInodeTime(Time);
}

/* After a failed commit nothing more can be written: programs must be told so. */
static NTSTATUS
RfsdEndChange (IN PRFSD_VCB Vcb, IN NTSTATUS Status)
{
    PAGED_CODE();

    Vcb->MayGather = Vcb->KeepHoles = FALSE;
    if ((Vcb->GroupCount > 0 || Vcb->GatherCount > 0) && Vcb->JournalReady) {
        if (!CommitThread) {
            NTSTATUS SyncStatus = RfsdSyncVolume(Vcb);

            if (NT_SUCCESS(Status) && !RfsdIsMemoryShort(SyncStatus)) {      // Then it only waits
                Status = SyncStatus;
            }
        } else if (!KeReadStateEvent(&CommitWake)) {
            KeSetEvent(&CommitWake, IO_NO_INCREMENT, FALSE);
        }
    }
    if (Status == STATUS_FILE_CORRUPT_ERROR) {
        RfsdReportDamage(Vcb);
    }
    if (!Vcb->JournalReady) {
        InterlockedOr((LONG *) &Vcb->Flags, VCB_READ_ONLY);
    }
    if (Vcb->GroupFailed) {
        InterlockedAnd((LONG *) &Vcb->Flags, ~VCB_CAN_WRITE);   // until the next mount
        RfsdTellFailure(Vcb);
    }
    ExReleaseResourceLite(&Vcb->TreeResource);
    return Status;
}

/* The bytes of a name.  The caller frees the buffer. */
static NTSTATUS
RfsdNameToDisk (IN PUNICODE_STRING Name, OUT POEM_STRING Disk)
{
    NTSTATUS    Status;
    ULONG       Size;

    PAGED_CODE();

    RtlZeroMemory(Disk, sizeof(*Disk));
    Size = RfsdUnicodeToOEMSize(Name);
    if (Size == 0 || Size > RFSD_NAME_LEN) {
        return STATUS_OBJECT_NAME_INVALID;
    }
    Disk->Buffer = ExAllocatePoolWithTag(PagedPool, Size + 1, RFSD_POOL_TAG);
    if (!Disk->Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(Disk->Buffer, Size + 1);
    Disk->MaximumLength = (USHORT) (Size + 1);

    Status = RfsdUnicodeToOEM(Disk, Name);
    if (!NT_SUCCESS(Status)) {
        ExFreePool(Disk->Buffer);
        Disk->Buffer = NULL;
        return STATUS_OBJECT_NAME_INVALID;
    }
    return STATUS_SUCCESS;
}

/* This name would give a file that nobody can open: see RfsdIsLinuxFolder. */
static BOOLEAN
RfsdIsLinuxName (IN PRFSD_MCB Directory, IN PUNICODE_STRING Name)
{
    OEM_STRING  Disk;
    BOOLEAN     Is;

    PAGED_CODE();

    if (!NT_SUCCESS(RfsdNameToDisk(Name, &Disk))) {
        return FALSE;
    }
    Is = RfsdIsLinuxFolder(&Directory->Key, &Disk);
    ExFreePool(Disk.Buffer);
    return Is;
}

/* No stream either: ReiserFS has none. */
static BOOLEAN
RfsdIsNewNameValid (IN PUNICODE_STRING Name)
{
    static const WCHAR  Refused[] = L"\"*/:<>?\\|";
    ULONG               i, j;

    PAGED_CODE();

    if (Name->Length == 0) {
        return FALSE;
    }
    for (i = 0; i < Name->Length / sizeof(WCHAR); i++) {
        if (Name->Buffer[i] < 0x20) {
            return FALSE;
        }
        for (j = 0; Refused[j]; j++) {
            if (Name->Buffer[i] == Refused[j]) {
                return FALSE;
            }
        }
    }
    return TRUE;
}

/* What the disk says, but for what only the cache knows yet. */
VOID
RfsdReloadInode (IN PRFSD_FCB Fcb)
{
    PRFSD_VCB   Vcb = Fcb->Vcb;
    RFSD_INODE  Inode;

    PAGED_CODE();

    if (!RfsdLoadInode(Vcb, &Fcb->RfsdMcb->Key, &Inode)) {
        return;
    }
    ExAcquireFastMutex(&Vcb->AheadMutex);
    if (IsFlagOn(Fcb->Flags, FCB_AHEAD)) {
        // The lazy writer may have made it longer since it was read
        Fcb->DiskSize = max(Fcb->DiskSize, (LONGLONG) Inode.i_size);
        Inode.i_size = Fcb->Header.FileSize.QuadPart;
        if (Fcb->AheadTime) {
            Inode.i_mtime = Fcb->AheadTime;
        }
    } else {
        Fcb->DiskSize = (LONGLONG) Inode.i_size;
    }
    RtlCopyMemory(Fcb->Inode, &Inode, sizeof(Inode));
    ExReleaseFastMutex(&Vcb->AheadMutex);
}

/* Every open name of this object.  The caller holds Vcb->MainResource. */
static VOID
RfsdReloadInodes (IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Key)
{
    PLIST_ENTRY Entry;
    PRFSD_FCB   Fcb;

    PAGED_CODE();

    for (Entry = Vcb->FcbList.Flink; Entry != &Vcb->FcbList; Entry = Entry->Flink) {
        Fcb = CONTAINING_RECORD(Entry, RFSD_FCB, Next);
        if (!IsFlagOn(Fcb->Flags, FCB_FILE_DELETED) && SAME_OBJECT(&Fcb->RfsdMcb->Key, Key)) {
            RfsdReloadInode(Fcb);
        }
    }
}

static VOID
RfsdSetSizes (IN PRFSD_FCB Fcb, IN LONGLONG Size)
{
    PAGED_CODE();

    if (Size < Fcb->Header.FileSize.QuadPart) {
        Fcb->CacheEnd = max(Fcb->CacheEnd, Fcb->Header.AllocationSize.QuadPart);
    }
    Fcb->Header.FileSize.QuadPart = Size;
    Fcb->Header.AllocationSize.QuadPart = CEILING_ALIGNED(Size, (ULONGLONG) Fcb->Vcb->BlockSize);
}

/* COMMITS ******************************************************************/

/*
 * How long the PC has slept since it started.  Hibernation counts, and so does the fast
 * startup of Windows, which hibernates it instead of stopping it.  Callable at any IRQL.
 */
LONGLONG
RfsdSleepTime (VOID)
{
    ULONGLONG Awake = KeQueryUnbiasedInterruptTime();

    return (LONGLONG) (KeQueryInterruptTime() - Awake);
}

/* Tells the disk what is free, without any lock. */
static IO_WORKITEM_ROUTINE_EX RfsdTrimLater;

_Use_decl_annotations_
static VOID NTAPI
RfsdTrimLater (PVOID IoObject, PVOID Context, PIO_WORKITEM WorkItem)
{
    PRFSD_VCB   Vcb = Context;
    PRFSD_TRIM  Trim;
    ULONGLONG   Told = 0;

    UNREFERENCED_PARAMETER(IoObject);

    while ((Trim = RfsdNextTrim(Vcb)) != NULL) {
        RfsdSendTrim(Vcb, Trim, &Told);
    }
    IoFreeWorkItem(WorkItem);           // The Vcb may be freed by now
}

BOOLEAN
RfsdStartTrims (IN PRFSD_VCB Vcb)
{
    PIO_WORKITEM WorkItem = IoAllocateWorkItem(RfsdGlobal->DeviceObject);

    if (!WorkItem) {
        return FALSE;
    }
    IoQueueWorkItemEx(WorkItem, RfsdTrimLater, DelayedWorkQueue, Vcb);
    return TRUE;
}

VOID
RfsdStartCommits (VOID)
{
    HANDLE Thread;

    RfsdInitializeTrims();
    KeInitializeEvent(&CommitStop, NotificationEvent, FALSE);
    KeInitializeEvent(&CommitWake, NotificationEvent, FALSE);

    if (NT_SUCCESS(PsCreateSystemThread(&Thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, RfsdCommitThread, NULL))) {
        if (!NT_SUCCESS(ObReferenceObjectByHandle(Thread, THREAD_ALL_ACCESS, NULL, KernelMode, &CommitThread, NULL))) {
            CommitThread = NULL;
            KeSetEvent(&CommitStop, IO_NO_INCREMENT, FALSE);
            ZwWaitForSingleObject(Thread, FALSE, NULL);
        }
        ZwClose(Thread);
    }
}

/* No volume is mounted any more.  The caller can hold RfsdGlobal->Resource. */
VOID
RfsdStopCommits (VOID)
{
    PAGED_CODE();

    if (CommitThread) {
        KeSetEvent(&CommitStop, IO_NO_INCREMENT, FALSE);
        KeWaitForSingleObject(CommitThread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(CommitThread);
        CommitThread = NULL;
    }
}

/*
 * What the volume contains contradicts itself: only a repair makes it safe to change again.
 * A disk that can't be read, or that was unplugged, is not damaged.  The caller can hold any
 * lock of the volume, so the thread does the rest.
 */
VOID
RfsdReportDamage (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    if (InterlockedExchange(&Vcb->Damaged, TRUE)) {
        return;
    }
    RfsdPrint((DBG_ERROR, "RfsdReportDamage: the volume must be repaired\n"));

    if (CommitThread) {
        KeSetEvent(&CommitWake, IO_NO_INCREMENT, FALSE);
    } else {
        InterlockedOr((LONG *) &Vcb->Flags, VCB_READ_ONLY);
        InterlockedAnd((LONG *) &Vcb->Flags, ~VCB_CAN_WRITE);
    }
}

/*
 * Event 55 in the System log, "the file system structure on the disk is corrupt", with the name
 * of the volume: VolFormat waits for it to offer a repair.
 */
static VOID
RfsdLogDamage (IN PRFSD_VCB Vcb)
{
    struct {
        OBJECT_NAME_INFORMATION Info;
        WCHAR                   Text[64];       // \Device\HarddiskVolume5
    } Name;
    PIO_ERROR_LOG_PACKET    Packet;
    ULONG                   Size;

    PAGED_CODE();

    if (!NT_SUCCESS(ObQueryNameString(Vcb->RealDevice, &Name.Info, sizeof(Name), &Size))) {
        return;
    }

    Size = sizeof(IO_ERROR_LOG_PACKET) + Name.Info.Name.Length + sizeof(WCHAR);
    if (Size > ERROR_LOG_MAXIMUM_SIZE) {
        return;
    }

    Packet = IoAllocateErrorLogEntry(RfsdGlobal->DriverObject, (UCHAR) Size);
    if (!Packet) {
        return;
    }
    RtlZeroMemory(Packet, Size);
    C_ASSERT((ULONG) IO_FILE_SYSTEM_CORRUPT_WITH_NAME == 0xC0040037);     // 55
    Packet->ErrorCode = IO_FILE_SYSTEM_CORRUPT_WITH_NAME;
    Packet->FinalStatus = STATUS_DISK_CORRUPT_ERROR;
    Packet->NumberOfStrings = 1;
    Packet->StringOffset = sizeof(IO_ERROR_LOG_PACKET);
    RtlCopyMemory(Packet + 1, Name.Info.Name.Buffer, Name.Info.Name.Length);
    IoWriteErrorLogEntry(Packet);
}

/*
 * What a program believes written is lost, and nobody is left to be told by a status: the
 * message "Delayed Write Failed" and event 50, as Windows does when its own cache cannot be
 * written.  Without Fcb, the last names, sizes and deletions of the volume are lost.
 */
VOID
RfsdTellLoss (IN PRFSD_VCB Vcb, IN PRFSD_FCB Fcb OPTIONAL)
{
    struct {
        OBJECT_NAME_INFORMATION Info;
        WCHAR                   Text[64];       // \Device\HarddiskVolume5
    } Volume;
    PIO_ERROR_LOG_PACKET    Packet;
    UNICODE_STRING          Name;
    ULONG                   Size, Length;

    PAGED_CODE();

    if (Fcb) {
        if (IsFlagOn(Fcb->Flags, FCB_LOSS_TOLD)) {
            return;
        }
        SetFlag(Fcb->Flags, FCB_LOSS_TOLD);
    }
    if (!NT_SUCCESS(ObQueryNameString(Vcb->RealDevice, &Volume.Info, sizeof(Volume), &Size))) {
        return;
    }
    Length = Volume.Info.Name.Length + (Fcb && Fcb->LongName.Buffer ? Fcb->LongName.Length : 0);
    if (Length > 0x7FF0) {
        Length = Volume.Info.Name.Length;
    }
    Name.Buffer = ExAllocatePoolWithTag(PagedPool, Length, RFSD_POOL_TAG);
    if (!Name.Buffer) {
        return;
    }
    Name.Length = 0;
    Name.MaximumLength = (USHORT) Length;
    RtlAppendUnicodeStringToString(&Name, &Volume.Info.Name);
    if (Length > Volume.Info.Name.Length) {
        RtlAppendUnicodeStringToString(&Name, &Fcb->LongName);
    }

    IoRaiseInformationalHardError(STATUS_LOST_WRITEBEHIND_DATA, &Name, NULL);

    // A long name is cut
    Size = min(Name.Length, (ULONG) (ERROR_LOG_MAXIMUM_SIZE - sizeof(IO_ERROR_LOG_PACKET) - sizeof(WCHAR)) & ~1UL);
    Packet = IoAllocateErrorLogEntry(RfsdGlobal->DriverObject, (UCHAR) (sizeof(IO_ERROR_LOG_PACKET) + Size + sizeof(WCHAR)));
    if (Packet) {
        RtlZeroMemory(Packet, sizeof(IO_ERROR_LOG_PACKET) + Size + sizeof(WCHAR));
        C_ASSERT(((ULONG) IO_LOST_DELAYED_WRITE & 0xFFFF) == 50);
        Packet->ErrorCode = IO_LOST_DELAYED_WRITE;
        Packet->FinalStatus = STATUS_LOST_WRITEBEHIND_DATA;
        Packet->NumberOfStrings = 1;
        Packet->StringOffset = sizeof(IO_ERROR_LOG_PACKET);
        RtlCopyMemory(Packet + 1, Name.Buffer, Size);
        IoWriteErrorLogEntry(Packet);
    }
    ExFreePool(Name.Buffer);
}

/* The journal could not be written.  Said once: nothing more is written until the next mount. */
static VOID
RfsdTellFailure (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    if (!InterlockedExchange(&Vcb->LossTold, TRUE)) {
        RfsdTellLoss(Vcb, NULL);
    }
}

/*
 * The cache had these pages written, or was refused them, by the disk or for lack of memory.  After a refusal Windows
 * asks again later, or forgets the page and then says that all is well.  So the refused bytes are
 * remembered until they are written, and the next flush tells of those that were not.
 */
VOID
RfsdNotePages (IN PRFSD_FCB Fcb, IN LONGLONG Start, IN LONGLONG End, IN NTSTATUS Status)
{
    BOOLEAN Left = FALSE;
    ULONG   i, Free = RTL_NUMBER_OF(Fcb->Refused);

    PAGED_CODE();

    if (End <= Start || (NT_SUCCESS(Status) && NT_SUCCESS(Fcb->PagesLost))) {
        return;
    }

    ExAcquireFastMutex(&Fcb->Vcb->AheadMutex);
    if (!NT_SUCCESS(Status)) {
        for (i = 0; i < RTL_NUMBER_OF(Fcb->Refused); i++) {
            if (Fcb->Refused[i].End == 0) {
                Free = i;
            } else if (Start <= Fcb->Refused[i].End && Fcb->Refused[i].Start <= End) {
                break;
            }
        }
        if (i == RTL_NUMBER_OF(Fcb->Refused)) {
            i = min(Free, RTL_NUMBER_OF(Fcb->Refused) - 1);     // No room: the last one also covers what lies between
        }
        if (Fcb->Refused[i].End == 0) {
            Fcb->Refused[i].Start = Start;
            Fcb->Refused[i].End = End;
        } else {
            Fcb->Refused[i].Start = min(Fcb->Refused[i].Start, Start);
            Fcb->Refused[i].End = max(Fcb->Refused[i].End, End);
        }
        Fcb->PagesLost = Status;

    } else {
        // What is written in the middle of a refused part changes nothing: the rest will follow, or is lost
        for (i = 0; i < RTL_NUMBER_OF(Fcb->Refused); i++) {
            if (Start <= Fcb->Refused[i].Start && End > Fcb->Refused[i].Start) {
                Fcb->Refused[i].Start = min(End, Fcb->Refused[i].End);
            }
            if (End >= Fcb->Refused[i].End && Start < Fcb->Refused[i].End) {
                Fcb->Refused[i].End = max(Start, Fcb->Refused[i].Start);
            }
            if (Fcb->Refused[i].Start >= Fcb->Refused[i].End) {
                Fcb->Refused[i].Start = Fcb->Refused[i].End = 0;
            } else {
                Left = TRUE;
            }
        }
        if (!Left && !Fcb->PagesForgotten) {
            Fcb->PagesLost = STATUS_SUCCESS;
        }
    }
    ExReleaseFastMutex(&Fcb->Vcb->AheadMutex);
}

/* Windows reads these pages from the disk: if one was refused, it no longer has what was to be written. */
VOID
RfsdNotePagesRead (IN PRFSD_FCB Fcb, IN LONGLONG Start, IN LONGLONG End)
{
    ULONG i;

    PAGED_CODE();

    if (NT_SUCCESS(Fcb->PagesLost)) {
        return;
    }

    ExAcquireFastMutex(&Fcb->Vcb->AheadMutex);
    for (i = 0; i < RTL_NUMBER_OF(Fcb->Refused); i++) {
        if (Start < Fcb->Refused[i].End && End > Fcb->Refused[i].Start) {
            Fcb->PagesForgotten = TRUE;
        }
    }
    ExReleaseFastMutex(&Fcb->Vcb->AheadMutex);
}

/* Was one of these bytes refused and never written since?  The disk then has something older there. */
BOOLEAN
RfsdIsRefused (IN PRFSD_FCB Fcb, IN LONGLONG Start, IN LONGLONG End)
{
    BOOLEAN Found = FALSE;
    ULONG   i;

    PAGED_CODE();

    if (!NT_SUCCESS(Fcb->PagesLost)) {
        ExAcquireFastMutex(&Fcb->Vcb->AheadMutex);
        for (i = 0; i < RTL_NUMBER_OF(Fcb->Refused); i++) {
            if (Start < Fcb->Refused[i].End && End > Fcb->Refused[i].Start) {
                Found = TRUE;
            }
        }
        ExReleaseFastMutex(&Fcb->Vcb->AheadMutex);
    }
    return Found;
}

/* The status of the pages that were refused and never written since; it is told only once, to a program that waits for it. */
NTSTATUS
RfsdTakeLoss (IN PRFSD_FCB Fcb)
{
    NTSTATUS Status;

    PAGED_CODE();

    ExAcquireFastMutex(&Fcb->Vcb->AheadMutex);
    Status = Fcb->PagesLost;
    Fcb->PagesLost = STATUS_SUCCESS;
    Fcb->PagesForgotten = FALSE;
    RtlZeroMemory(Fcb->Refused, sizeof(Fcb->Refused));
    ExReleaseFastMutex(&Fcb->Vcb->AheadMutex);
    return Status;
}

/*
 * For a flush whose result no program waits for.  Same locks as RfsdFlushFile.  After a failure the cache holds the
 * only copy: unless the disk is gone, the caller must keep it, and Windows tries again later.
 */
NTSTATUS
RfsdFlushContents (IN PRFSD_FCB Fcb)
{
    IO_STATUS_BLOCK IoStatus;
    NTSTATUS        Lost;

    PAGED_CODE();

    CcFlushCache(&Fcb->SectionObject, NULL, 0, &IoStatus);
    Lost = Fcb->OpenHandleCount > 0 ? Fcb->PagesLost : RfsdTakeLoss(Fcb);       // A program can still ask
    if (IsFlagOn(Fcb->Flags, FCB_FILE_DELETED)) {
        return STATUS_SUCCESS;
    }
    if (!NT_SUCCESS(IoStatus.Status) || !NT_SUCCESS(Lost)) {
        RfsdTellLoss(Fcb->Vcb, Fcb);
    }
    return IoStatus.Status;         // What is already lost is no reason to keep the rest
}

/* The plug and play object of the volume, referenced, or NULL: a LUKS volume has none. */
static PDEVICE_OBJECT
RfsdFindPdo (IN PDEVICE_OBJECT TargetDevice)
{
    KEVENT              Event;
    IO_STATUS_BLOCK     Io;
    PIRP                Irp;
    PIO_STACK_LOCATION  IrpSp;
    PDEVICE_RELATIONS   Relations;
    PDEVICE_OBJECT      Pdo = NULL;
    NTSTATUS            Status;

    PAGED_CODE();

    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    Io.Status = STATUS_NOT_SUPPORTED;
    Io.Information = 0;

    Irp = IoBuildSynchronousFsdRequest(IRP_MJ_PNP, TargetDevice, NULL, 0, NULL, &Event, &Io);
    if (!Irp) {
        return NULL;
    }
    Irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    IrpSp = IoGetNextIrpStackLocation(Irp);
    IrpSp->MinorFunction = IRP_MN_QUERY_DEVICE_RELATIONS;
    IrpSp->Parameters.QueryDeviceRelations.Type = TargetDeviceRelation;

    Status = IoCallDriver(TargetDevice, Irp);
    if (Status == STATUS_PENDING) {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = Io.Status;
    }
    if (NT_SUCCESS(Status) && Io.Information) {
        Relations = (PDEVICE_RELATIONS) Io.Information;
        if (Relations->Count > 0) {
            Pdo = Relations->Objects[0];
        }
        ExFreePool(Relations);
    }
    return Pdo;
}

/*
 * Windows only asks whether a volume is damaged when its disk arrives.  So it is told that the
 * medium went away and came back: it asks again, and offers the repair.  The volume stays
 * mounted.  The caller holds no lock, but something that keeps the Vcb: a reference or a handle.
 */
static NTSTATUS
RfsdAlertDamage (IN PRFSD_VCB Vcb)
{
    TARGET_DEVICE_CUSTOM_NOTIFICATION   Notification;
    PDEVICE_OBJECT                      Target = NULL, Pdo;
    NTSTATUS                            Status;

    PAGED_CODE();

    FsRtlEnterFileSystem();
    ExAcquireResourceSharedLite(&Vcb->MainResource, TRUE);
    if (Vcb->Damaged && !Vcb->GroupFailed && IsMounted(Vcb) && !FlagOn(Vcb->Flags, VCB_VOLUME_LOCKED | VCB_DISMOUNT_PENDING)) {
        Target = Vcb->TargetDeviceObject;
        ObReferenceObject(Target);
    }
    ExReleaseResourceLite(&Vcb->MainResource);
    FsRtlExitFileSystem();
    if (!Target) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    // Vpb->RealDevice is not always the right object, and Windows stops with another one
    Pdo = RfsdFindPdo(Target);
    ObDereferenceObject(Target);
    if (!Pdo) {
        return STATUS_NOT_SUPPORTED;
    }

    RtlZeroMemory(&Notification, sizeof(Notification));
    Notification.Version = 1;
    Notification.Size = sizeof(Notification);
    Notification.NameBufferOffset = -1;
    Notification.Event = GUID_IO_MEDIA_REMOVAL;
    Status = IoReportTargetDeviceChangeAsynchronous(Pdo, &Notification, NULL, NULL);
    if (NT_SUCCESS(Status)) {
        Notification.Event = GUID_IO_MEDIA_ARRIVAL;
        Status = IoReportTargetDeviceChangeAsynchronous(Pdo, &Notification, NULL, NULL);
    }
    ObDereferenceObject(Pdo);
    return NT_SUCCESS(Status) ? STATUS_SUCCESS : Status;
}

/* FSCTL_RFSD_ALERT, sent once for each logon by rfsdopt /ALERT. */
NTSTATUS
RfsdAskForAlert (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(IrpContext->Irp);
    PRFSD_VCB           Vcb = (PRFSD_VCB) IrpSp->FileObject->FsContext;
    NTSTATUS            Status;

    PAGED_CODE();

    IrpContext->Irp->IoStatus.Information = 0;

    if (!Vcb || Vcb->Identifier.Type != RFSDVCB || !IrpSp->FileObject->FsContext2) {
        Status = STATUS_INVALID_PARAMETER;
    } else {
        Status = RfsdAlertDamage(Vcb);
    }

    RfsdCompleteIrpContext(IrpContext, Status);
    return Status;
}

/*
 * Programs that registered for the events of the volume can offer to repair it.  They may
 * open it at once, so no lock is held.  The caller has added one to Vcb->ReferenceCount.
 */
static VOID
RfsdTellDamage (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    FsRtlNotifyVolumeEvent(Vcb->StreamObj, FSRTL_VOLUME_NEEDS_CHKDSK);
    RfsdLogDamage(Vcb);

    if (!Vcb->DamageKnown) {
        RfsdAlertDamage(Vcb);
    }
    RfsdLetVcbGo(Vcb);
}

/* Gives back the one that RfsdCommitThread added to Vcb->ReferenceCount. */
static VOID
RfsdLetVcbGo (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    FsRtlEnterFileSystem();
    ExAcquireResourceExclusiveLite(&RfsdGlobal->Resource, TRUE);

    ExAcquireResourceExclusiveLite(&Vcb->MainResource, TRUE);
    Vcb->ReferenceCount--;
    ExReleaseResourceLite(&Vcb->MainResource);

    // It went away in the meantime
    if (!IsMounted(Vcb) || IsFlagOn(Vcb->Flags, VCB_DISMOUNT_PENDING)) {
        RfsdCheckDismount(NULL, Vcb, FALSE);
    }

    ExReleaseResourceLite(&RfsdGlobal->Resource);
    FsRtlExitFileSystem();
}

/* One second after a change, commits it with those that followed. */
_Use_decl_annotations_
static VOID
RfsdCommitThread (PVOID Context)
{
    PVOID           Events[2] = { &CommitStop, &CommitWake };
    LARGE_INTEGER   Delay;
    PLIST_ENTRY     Entry;
    PRFSD_VCB       Vcb;
    PRFSD_VCB       Damaged;
    PRFSD_VCB       Waiting;
    BOOLEAN         Again;

    UNREFERENCED_PARAMETER(Context);
    PAGED_CODE();

    Delay.QuadPart = COMMIT_DELAY;

    while (KeWaitForMultipleObjects(2, Events, WaitAny, Executive, KernelMode, FALSE, NULL, NULL) != STATUS_WAIT_0 &&
           KeWaitForSingleObject(&CommitStop, Executive, KernelMode, FALSE, &Delay) != STATUS_SUCCESS) {

        KeClearEvent(&CommitWake);
        Again = FALSE;
        Damaged = NULL;
        Waiting = NULL;

        FsRtlEnterFileSystem();

        // Never waits for it: a mount can hold it for long, and RfsdStopCommits waits for us
        if (ExAcquireResourceSharedLite(&RfsdGlobal->Resource, FALSE)) {
            for (Entry = RfsdGlobal->VcbList.Flink; Entry != &RfsdGlobal->VcbList; Entry = Entry->Flink) {
                Vcb = CONTAINING_RECORD(Entry, RFSD_VCB, Next);
                if ((Vcb->GroupCount > 0 || Vcb->GatherCount > 0) && !Vcb->GroupFailed && !NT_SUCCESS(RfsdSyncChanges(Vcb)) && !Vcb->GroupFailed) {
                    Again = TRUE;                   // Not enough memory
                }
                // One quiet second later, the journal is emptied too
                if (Vcb->LoggedCount > 0 && !Vcb->GroupFailed) {
                    if (!Vcb->LoggedIdle) {
                        Vcb->LoggedIdle = TRUE;
                        Again = TRUE;
                    } else if (!NT_SUCCESS(RfsdSyncPlaces(Vcb)) && !Vcb->GroupFailed) {
                        Again = TRUE;
                    }
                }
                // Every second, then every 30 seconds
                if (Vcb->FveGrowTo) {
                    Again = TRUE;
                    Vcb->FveGrowTurn++;
                    if (!Waiting && (Vcb->FveGrowTurn < 120 || Vcb->FveGrowTurn % 30 == 0) &&
                        ExAcquireResourceExclusiveLite(&Vcb->MainResource, FALSE)) {
                        if (IsMounted(Vcb) && !IsFlagOn(Vcb->Flags, VCB_DISMOUNT_PENDING)) {
                            Vcb->ReferenceCount++;
                            Waiting = Vcb;
                        }
                        ExReleaseResourceLite(&Vcb->MainResource);
                    }
                }
                if (Vcb->Damaged && !Vcb->DamageHandled) {
                    if (Damaged || !ExAcquireResourceExclusiveLite(&Vcb->MainResource, FALSE)) {
                        Again = TRUE;
                        continue;
                    }
                    RfsdSuspendWriting(Vcb, TRUE);  // What programs have already written is kept
                    Vcb->DamageHandled = TRUE;
                    if (IsMounted(Vcb) && !IsFlagOn(Vcb->Flags, VCB_DISMOUNT_PENDING) && !Vcb->GroupFailed) {
                        Vcb->ReferenceCount++;
                        Damaged = Vcb;
                    }
                    ExReleaseResourceLite(&Vcb->MainResource);
                }
            }
            ExReleaseResourceLite(&RfsdGlobal->Resource);
        } else {
            Again = TRUE;
        }

        FsRtlExitFileSystem();

        if (Damaged) {
            RfsdTellDamage(Damaged);
        }
        if (Waiting) {
            RfsdGrowUnderFve(Waiting);
            RfsdLetVcbGo(Waiting);
        }
        if (Again) {
            KeSetEvent(&CommitWake, IO_NO_INCREMENT, FALSE);
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* Everything done so far is on the disk when this returns.  The caller does not hold Vcb->TreeResource. */
NTSTATUS
RfsdSyncChanges (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    if (Vcb->GroupCount == 0 && Vcb->GatherCount == 0 && !Vcb->DataWritten) {
        return Vcb->GroupFailed ? STATUS_IO_DEVICE_ERROR : STATUS_SUCCESS;
    }
    RfsdBeginChange(Vcb);
    return RfsdEndChange(Vcb, RfsdSyncVolume(Vcb));
}

/* Everything done so far has been sent to the disk, which may still have the end in its cache. */
NTSTATUS
RfsdSendChanges (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    if (Vcb->GroupCount == 0 && Vcb->GatherCount == 0) {
        return Vcb->GroupFailed ? STATUS_IO_DEVICE_ERROR : STATUS_SUCCESS;
    }
    RfsdBeginChange(Vcb);
    return RfsdEndChange(Vcb, RfsdSendVolume(Vcb));
}

/* The same as RfsdSyncChanges, and the journal is empty: the disk can be read without looking there. */
NTSTATUS
RfsdSyncPlaces (IN PRFSD_VCB Vcb)
{
    NTSTATUS Status;

    PAGED_CODE();

    if (Vcb->LoggedCount == 0) {
        Status = RfsdSyncChanges(Vcb);
        if (!NT_SUCCESS(Status) || Vcb->LoggedCount == 0) {
            return Status;
        }
    }
    RfsdBeginChange(Vcb);
    Status = RfsdSyncVolume(Vcb);
    if (NT_SUCCESS(Status)) {
        Status = RfsdPutInPlace(Vcb);
    }
    return RfsdEndChange(Vcb, Status);
}

/* After a new name, a renaming or a deletion: a disk that can be unplugged has it at once. */
static NTSTATUS
RfsdSyncNames (IN PRFSD_VCB Vcb, IN NTSTATUS Status)
{
    NTSTATUS SyncStatus;

    PAGED_CODE();

    if (NT_SUCCESS(Status) && Vcb->SyncOnClose) {
        SyncStatus = RfsdSendChanges(Vcb);
        if (!NT_SUCCESS(SyncStatus) && Vcb->GroupFailed) {      // Otherwise it is only late
            return SyncStatus;
        }
    }
    return Status;
}

/* VOLUME *******************************************************************/

/* Both answers begin in the same way.  FALSE when the disk does not know. */
static BOOLEAN
RfsdDiskSays (IN PRFSD_VCB Vcb, IN STORAGE_PROPERTY_ID Property)
{
    STORAGE_PROPERTY_QUERY  Query = { Property, PropertyStandardQuery };
    DEVICE_TRIM_DESCRIPTOR  Answer = { 0 };
    ULONG                   Size = sizeof(Answer);

    C_ASSERT(sizeof(DEVICE_TRIM_DESCRIPTOR) == sizeof(DEVICE_SEEK_PENALTY_DESCRIPTOR) &&
             FIELD_OFFSET(DEVICE_TRIM_DESCRIPTOR, TrimEnabled) == FIELD_OFFSET(DEVICE_SEEK_PENALTY_DESCRIPTOR, IncursSeekPenalty));

    PAGED_CODE();

    return NT_SUCCESS(RfsdDiskIoControl(Vcb->TargetDeviceObject, IOCTL_STORAGE_QUERY_PROPERTY, &Query, sizeof(Query), &Answer, &Size)) &&
           Size >= sizeof(Answer) && Answer.TrimEnabled;
}

static ULONG
RfsdGetSetting (IN ULONG Root, IN PCWSTR Path, IN PCWSTR Name, IN ULONG Default)
{
    RTL_QUERY_REGISTRY_TABLE    Table[2] = { 0 };
    ULONG                       Value = Default;

    PAGED_CODE();

    Table[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_REQUIRED | RTL_QUERY_REGISTRY_TYPECHECK;
    Table[0].Name = (PWSTR) Name;
    Table[0].EntryContext = &Value;
    Table[0].DefaultType = REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT;
    return NT_SUCCESS(RtlQueryRegistryValues(Root, Path, Table, NULL, NULL)) ? Value : Default;
}

/*
 * The choice of Windows, the one that FAT follows too: "Quick removal", the default for USB disks since Windows 10 1809,
 * or "Better performance", for disks inside the computer and for USB disks where the user asked for it.  A card in its
 * reader can always go.  A disk that does not answer is one that can go: slower, but nothing is lost.
 */
static BOOLEAN
RfsdCanBeUnplugged (IN PRFSD_VCB Vcb)
{
    STORAGE_HOTPLUG_INFO        Plug = { 0 };
    ULONG                       Size = sizeof(Plug);

    PAGED_CODE();

    return !NT_SUCCESS(RfsdDiskIoControl(Vcb->TargetDeviceObject, IOCTL_STORAGE_GET_HOTPLUG_INFO, NULL, 0, &Plug, &Size)) ||
           Size < sizeof(Plug) || Plug.MediaRemovable || Plug.MediaHotplug || Plug.DeviceHotplug;
}

/* Called once by the mount, when the Vcb is complete. */
VOID
RfsdAllowWriting (IN PRFSD_VCB Vcb)
{
    PRFSD_SUPER_BLOCK   Sb = Vcb->SuperBlock;

    PAGED_CODE();

    if (!IsFlagOn(RfsdGlobal->Flags, RFSD_SUPPORT_WRITING) ||
        IsFlagOn(Vcb->Flags, VCB_WRITE_PROTECTED) ||
        IsFlagOn(Vcb->Flags, VCB_FLOPPY_DISK)) {
        return;
    }

    // Format 3.6 with the usual hash, entirely inside its partition
    if ((RtlCompareMemory(Sb->s_magic, REISER2FS_SUPER_MAGIC_STRING, 9) != 9 &&
         (RtlCompareMemory(Sb->s_magic, REISER2FS_JR_SUPER_MAGIC_STRING, 9) != 9 || Sb->s_version != REISERFS_VERSION_2)) ||
        Sb->s_hash_function_code != R5_HASH ||
        (LONGLONG) Sb->s_blocks_count * Vcb->BlockSize > Vcb->PartitionInformation.PartitionLength.QuadPart ||
        !RfsdFveAreasReserved(Vcb)) {
        return;
    }

    // Blocks read ahead could be older than the ones just written
    SetFlag(Vcb->StreamObj->Flags, FO_RANDOM_ACCESS);

    // 0: never, 1: always, otherwise as the disk is.  Read at each mount.
    Vcb->SyncOnClose = RfsdGetSetting(RTL_REGISTRY_SERVICES, L"rfsd\\Parameters", L"SyncOnClose", RfsdCanBeUnplugged(Vcb)) != 0;
    Vcb->SyncAppends = Vcb->SyncOnClose && RfsdGetSetting(RTL_REGISTRY_SERVICES, L"rfsd\\Parameters", L"SyncAppends", 0) != 0;
    Vcb->IsHardDisk = RfsdDiskSays(Vcb, StorageDeviceSeekPenaltyProperty);
    Vcb->CanTrim = RfsdDiskSays(Vcb, StorageDeviceTrimProperty);

    // The setting of "fsutil behavior set DisableDeleteNotify" is for every file system
    Vcb->TrimFreed = Vcb->CanTrim && !RfsdGetSetting(RTL_REGISTRY_CONTROL, L"FileSystem", L"DisableDeleteNotification", 0);
    SetFlag(Vcb->Flags, VCB_CAN_WRITE);
    RfsdResumeWriting(Vcb);
}

/* The volume becomes read-only, and clean on the disk.  The caller holds Vcb->MainResource. */
VOID
RfsdSuspendWriting (IN PRFSD_VCB Vcb, IN BOOLEAN ForGood)
{
    PAGED_CODE();

    if (!IsFlagOn(Vcb->Flags, VCB_READ_ONLY)) {

        // A program can still be writing: once its file is flushed, nothing more may wait
        Vcb->NoAhead = TRUE;
        Vcb->Unwritten = FALSE;
        RfsdFlushFiles(Vcb, FALSE);

        InterlockedOr((LONG *) &Vcb->Flags, VCB_READ_ONLY);

        RfsdBeginChange(Vcb);
        if (Vcb->JournalReady) {
            RfsdStopWriting(Vcb);
        }
        if (Vcb->GroupFailed) {
            RfsdTellFailure(Vcb);
        }
        ExReleaseResourceLite(&Vcb->TreeResource);
    }

    if (ForGood) {
        InterlockedAnd((LONG *) &Vcb->Flags, ~VCB_CAN_WRITE);
    }
}

/*
 * The disk is gone, or has been replaced: nothing that waits may reach what is there now, neither from
 * the thread that commits nor from a file that is still open.  The caller holds Vcb->MainResource exclusively.
 */
VOID
RfsdAbandonWriting (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    Vcb->NoAhead = TRUE;
    InterlockedOr((LONG *) &Vcb->Flags, VCB_READ_ONLY);
    InterlockedAnd((LONG *) &Vcb->Flags, ~VCB_CAN_WRITE);

    RfsdBeginChange(Vcb);
    if (Vcb->JournalReady && (Vcb->GroupCount > 0 || Vcb->GatherCount > 0)) {
        RfsdTellFailure(Vcb);
    }
    Vcb->GroupFailed = TRUE;
    Vcb->JournalReady = FALSE;
    RfsdTakeTrimsBack(Vcb, FALSE);
    ExReleaseResourceLite(&Vcb->TreeResource);
}

/* The caller holds Vcb->MainResource, or is mounting the volume. */
VOID
RfsdResumeWriting (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    if (Vcb->Damaged || !IsFlagOn(Vcb->Flags, VCB_CAN_WRITE) || !IsFlagOn(Vcb->Flags, VCB_READ_ONLY) ||
        FlagOn(Vcb->Flags, VCB_RAW_WRITTEN | VCB_DISMOUNT_PENDING | VCB_WRITE_PROTECTED)) {
        return;
    }

    RfsdBeginChange(Vcb);
    if (NT_SUCCESS(RfsdStartWriting(Vcb))) {
        if (Vcb->FveCount && !RfsdFveBlocksAreOwned(Vcb)) {
            RfsdStopWriting(Vcb);
            InterlockedAnd((LONG *) &Vcb->Flags, ~VCB_CAN_WRITE);
        } else {
            Vcb->NoAhead = FALSE;
            InterlockedAnd((LONG *) &Vcb->Flags, ~VCB_READ_ONLY);
        }
    } else {
        InterlockedAnd((LONG *) &Vcb->Flags, ~VCB_CAN_WRITE);
    }
    ExReleaseResourceLite(&Vcb->TreeResource);
}

/* CONTENTS *****************************************************************/

static ULONG
RfsdBlocksFor (IN PRFSD_VCB Vcb, IN LONGLONG Size)
{
    PAGED_CODE();

    return (ULONG) ((Size + Vcb->BlockSize - 1) / Vcb->BlockSize);
}

/* The caller holds Vcb->AheadMutex. */
static VOID
RfsdPromise (IN PRFSD_FCB Fcb, IN ULONG Blocks)
{
    PAGED_CODE();

    Fcb->Vcb->AheadBlocks += Blocks - Fcb->AheadBlocks;
    Fcb->AheadBlocks = Blocks;
}

/*
 * Can the cache hold what the disk does not have yet, in a file that will reach this size?  Only
 * if every block that may be missing is free, and nobody else counts on it.  The caller holds
 * Fcb->MainResource exclusively.
 */
static BOOLEAN
RfsdGoAhead (IN PRFSD_FCB Fcb, IN LONGLONG Size)
{
    PRFSD_VCB   Vcb = Fcb->Vcb;
    LONGLONG    Safe;
    ULONG       Blocks;
    ULONGLONG   Needed;
    BOOLEAN     Enough;

    PAGED_CODE();

    ExAcquireFastMutex(&Vcb->AheadMutex);

    if (IsFlagOn(Fcb->Flags, FCB_AHEAD)) {
        Safe = Fcb->AheadSafe;
    } else {
        // With a hole, any block may be missing
        Safe = (ULONGLONG) Fcb->Inode->sd_blocks * 512 >= (ULONGLONG) RfsdBlocksFor(Vcb, Fcb->DiskSize) * Vcb->BlockSize ?
               Fcb->DiskSize : 0;
    }
    Blocks = RfsdBlocksFor(Vcb, Size) - RfsdBlocksFor(Vcb, min(Safe, Size)) + 1;     // One for a tail that moves to a block

    Needed = RFSD_AHEAD_ROOM(Vcb, Vcb->AheadBlocks - Fcb->AheadBlocks + Blocks) + AHEAD_MARGIN;
    Enough = Blocks <= Fcb->AheadBlocks || Needed + Vcb->TrimBlocks + Vcb->ShrinkLost <= Vcb->SuperBlock->s_free_blocks_count ||
             (RfsdTakeTrimsBack(Vcb, FALSE) && Needed + Vcb->TrimBlocks + Vcb->ShrinkLost <= Vcb->SuperBlock->s_free_blocks_count);
    if (RFSD_TREE_IS_HIGH(Vcb)) {
        Enough = FALSE;
    }
    if (Enough) {
        if (Blocks > Fcb->AheadBlocks) {
            RfsdPromise(Fcb, Blocks);
        }
        if (!IsFlagOn(Fcb->Flags, FCB_AHEAD)) {
            Fcb->AheadSafe = Safe;
            Fcb->AheadTime = 0;
            InsertTailList(&Vcb->AheadList, &Fcb->AheadLink);
            SetFlag(Fcb->Flags, FCB_AHEAD);
        }
    }

    ExReleaseFastMutex(&Vcb->AheadMutex);
    return Enough;
}

/* This part of the file has just reached the disk. */
static VOID
RfsdCatchUp (IN PRFSD_FCB Fcb, IN LONGLONG Offset, IN LONGLONG End)
{
    PRFSD_VCB   Vcb = Fcb->Vcb;
    ULONG       Blocks;

    PAGED_CODE();

    ExAcquireFastMutex(&Vcb->AheadMutex);
    Fcb->DiskSize = max(Fcb->DiskSize, End);
    if (IsFlagOn(Fcb->Flags, FCB_AHEAD) && Offset <= Fcb->AheadSafe && End > Fcb->AheadSafe) {
        Fcb->AheadSafe = End;
        Blocks = RfsdBlocksFor(Vcb, max(Fcb->Header.FileSize.QuadPart, End)) - RfsdBlocksFor(Vcb, End) + 1;
        if (Blocks < Fcb->AheadBlocks) {
            RfsdPromise(Fcb, Blocks);
        }
    }
    ExReleaseFastMutex(&Vcb->AheadMutex);
}

/* Nothing of this file waits in the cache any more, or it does not matter: it is deleted. */
VOID
RfsdLeaveAhead (IN PRFSD_FCB Fcb)
{
    PRFSD_VCB Vcb = Fcb->Vcb;

    PAGED_CODE();

    ExAcquireFastMutex(&Vcb->AheadMutex);
    if (IsFlagOn(Fcb->Flags, FCB_AHEAD)) {
        RfsdPromise(Fcb, 0);
        RemoveEntryList(&Fcb->AheadLink);
        ClearFlag(Fcb->Flags, FCB_AHEAD);
    }
    ExReleaseFastMutex(&Vcb->AheadMutex);
}

/* For a directory: the size and the date that a program would see in the file itself. */
VOID
RfsdLookAhead (IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Key, IN OUT PRFSD_INODE Inode)
{
    PLIST_ENTRY Entry;
    PRFSD_FCB   Fcb;

    PAGED_CODE();

    ExAcquireFastMutex(&Vcb->AheadMutex);
    for (Entry = Vcb->AheadList.Flink; Entry != &Vcb->AheadList; Entry = Entry->Flink) {
        Fcb = CONTAINING_RECORD(Entry, RFSD_FCB, AheadLink);
        if (SAME_OBJECT(&Fcb->RfsdMcb->Key, Key)) {
            Inode->i_size = Fcb->Header.FileSize.QuadPart;
            if (Fcb->AheadTime) {
                Inode->i_mtime = Fcb->AheadTime;
            }
            break;
        }
    }
    ExReleaseFastMutex(&Vcb->AheadMutex);
}

/*
 * The cache of this file has just been flushed, without a failure: the disk has everything.  The
 * caller holds Fcb->MainResource exclusively.
 */
NTSTATUS
RfsdSettleFile (IN PRFSD_FCB Fcb)
{
    PRFSD_VCB   Vcb = Fcb->Vcb;
    NTSTATUS    Status = STATUS_SUCCESS;

    PAGED_CODE();

    ExAcquireResourceExclusiveLite(&Fcb->PagingIoResource, TRUE);

    // After a write that failed halfway, the two sizes can differ
    if (Fcb->DiskSize != Fcb->Header.FileSize.QuadPart && !IsFlagOn(Fcb->Flags, FCB_FILE_DELETED)) {
        RfsdBeginChange(Vcb);
        Status = RfsdEndChange(Vcb, RfsdSetFileSize(Vcb, &Fcb->RfsdMcb->Key, (ULONGLONG) Fcb->Header.FileSize.QuadPart,
                                                    Fcb->AheadTime ? Fcb->AheadTime : RfsdNow()));
    }
    if (NT_SUCCESS(Status)) {
        RfsdLeaveAhead(Fcb);
        if (!IsFlagOn(Fcb->Flags, FCB_FILE_DELETED)) {
            RfsdReloadInode(Fcb);
        }
    }
    ExReleaseResourceLite(&Fcb->PagingIoResource);
    return Status;
}

/*
 * This many blocks are about to be used by something else than the files that are ahead.  When
 * few are left, what was promised to them must first be on the disk.  The caller holds no
 * Fcb->MainResource, or also Vcb->MainResource exclusively.
 */
static VOID
RfsdMakeRoom (IN PRFSD_VCB Vcb, IN ULONG Blocks)
{
    PLIST_ENTRY Entry;
    PRFSD_FCB   Fcb;

    PAGED_CODE();

    if (Vcb->AheadBlocks == 0 ||
        (!RFSD_TREE_IS_HIGH(Vcb) && Vcb->SuperBlock->s_free_blocks_count >=
         RFSD_AHEAD_ROOM(Vcb, Vcb->AheadBlocks) + Vcb->TrimBlocks + Vcb->ShrinkLost + RFSD_AHEAD_ROOM(Vcb, Blocks) + ROOM_MARGIN)) {
        return;
    }
    ExAcquireResourceSharedLite(&Vcb->MainResource, TRUE);
    for (Entry = Vcb->FcbList.Flink; Entry != &Vcb->FcbList; ) {
        Fcb = CONTAINING_RECORD(Entry, RFSD_FCB, Next);
        if (IsFlagOn(Fcb->Flags, FCB_AHEAD)) {
            RfsdFlushInList(Vcb, Fcb, FALSE, &Entry);
        } else {
            Entry = Entry->Flink;
        }
    }
    ExReleaseResourceLite(&Vcb->MainResource);
}

/* The size that programs see, before the disk knows it. */
static VOID
RfsdSetSizeAhead (IN PRFSD_FCB Fcb, IN LONGLONG Size)
{
    PAGED_CODE();

    ExAcquireResourceExclusiveLite(&Fcb->PagingIoResource, TRUE);
    ExAcquireFastMutex(&Fcb->Vcb->AheadMutex);
    RfsdSetSizes(Fcb, Size);
    Fcb->Inode->i_size = Size;
    ExReleaseFastMutex(&Fcb->Vcb->AheadMutex);
    ExReleaseResourceLite(&Fcb->PagingIoResource);
}

/* RfsdGoAhead has agreed.  The write begins in the file or at its end. */
static NTSTATUS
RfsdWriteAhead (IN PRFSD_FCB Fcb, IN PFILE_OBJECT FileObject, IN PLARGE_INTEGER Offset, IN ULONG Length, IN PVOID Buffer)
{
    LONGLONG    OldSize = Fcb->Header.FileSize.QuadPart;
    LONGLONG    End = Offset->QuadPart + Length;
    NTSTATUS    Status = STATUS_SUCCESS;

    PAGED_CODE();

    if (End > OldSize) {
        RfsdSetSizeAhead(Fcb, End);
    }
    __try {
        if (!FileObject->PrivateCacheMap) {
            CcInitializeCacheMap(FileObject, (PCC_FILE_SIZES) &Fcb->Header.AllocationSize, FALSE,
                                 &RfsdGlobal->CacheManagerCallbacks, Fcb);
        }
        if (End > OldSize) {
            CcSetFileSizes(FileObject, (PCC_FILE_SIZES) &Fcb->Header.AllocationSize);
        }
        if (!CcCopyWrite(FileObject, Offset, Length, TRUE, Buffer)) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
        }
    } __except (FsRtlIsNtstatusExpected(GetExceptionCode()) ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        Status = GetExceptionCode();
    }

    if (NT_SUCCESS(Status)) {
        ExAcquireFastMutex(&Fcb->Vcb->AheadMutex);
        Fcb->AheadTime = RfsdNow();
        Fcb->Inode->i_mtime = Fcb->AheadTime;
        ExReleaseFastMutex(&Fcb->Vcb->AheadMutex);
        ClearFlag(Fcb->Flags, FCB_LOSS_TOLD);
        return Status;
    }

    if (End > OldSize) {
        RfsdSetSizeAhead(Fcb, OldSize);
        __try {
            if (FileObject->PrivateCacheMap) {
                CcSetFileSizes(FileObject, (PCC_FILE_SIZES) &Fcb->Header.AllocationSize);
            }
        } __except (FsRtlIsNtstatusExpected(GetExceptionCode()) ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
            NOTHING;
        }
    }
    return Status;
}

/* Later: small contents may wait for the commit.  Whoever needs them on the disk asks for one. */
static NTSTATUS
RfsdWriteParts (IN PRFSD_FCB Fcb, IN LONGLONG Offset, IN PUCHAR Buffer, IN ULONG Length, IN ULONG Time, IN BOOLEAN Later, IN BOOLEAN KeepHoles, OUT PULONG Written)
{
    PRFSD_VCB   Vcb = Fcb->Vcb;
    NTSTATUS    Status = STATUS_SUCCESS;
    ULONG       Part;

    PAGED_CODE();

    for (*Written = 0; NT_SUCCESS(Status) && *Written < Length; ) {
        // The parts end where a multiple of WRITE_PART does, so that no block is written twice
        Part = min(Length - *Written, WRITE_PART - (ULONG) ((Offset + *Written) % WRITE_PART));

        RfsdBeginChange(Vcb);
        Vcb->MayGather = Later;
        Vcb->KeepHoles = KeepHoles;
        Status = RfsdEndChange(Vcb, RfsdWriteToFile(Vcb, &Fcb->RfsdMcb->Key, Offset + *Written, Buffer + *Written, Part, Time));
        if (NT_SUCCESS(Status)) {
            *Written += Part;
        }
    }
    return Status;
}

/* IRP_MJ_WRITE on a file. */
NTSTATUS
RfsdWriteFile (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIRP                Irp = IrpContext->Irp;
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PFILE_OBJECT        FileObject = IrpContext->FileObject;
    PRFSD_FCB           Fcb = (PRFSD_FCB) FileObject->FsContext;
    PRFSD_VCB           Vcb = Fcb->Vcb;
    ULONG               Length = IrpSp->Parameters.Write.Length;
    LARGE_INTEGER       Offset = IrpSp->Parameters.Write.ByteOffset;
    BOOLEAN             PagingIo = BooleanFlagOn(Irp->Flags, IRP_PAGING_IO);
    BOOLEAN             MainAcquired = FALSE, PagingIoAcquired = FALSE;
    BOOLEAN             Cached, Purged = TRUE, Ahead;
    IO_STATUS_BLOCK     IoStatus;
    LARGE_INTEGER       First;
    LONGLONG            OldSize, NewSize, Range;
    ULONG               Written = 0, Try = 0, OldBlocks;
    PUCHAR              Buffer;
    NTSTATUS            Status = STATUS_SUCCESS;

    PAGED_CODE();

    __try {

        Irp->IoStatus.Information = 0;

        if (FlagOn(IrpContext->MinorFunction, IRP_MN_COMPLETE | IRP_MN_MDL) ||
            IsDirectory(Fcb) || IsFlagOn(Fcb->RfsdMcb->FileAttr, FILE_ATTRIBUTE_REPARSE_POINT)) {
            Status = STATUS_INVALID_DEVICE_REQUEST;
            __leave;
        }

        // What a mapping still held when its file was deleted
        if (IsFlagOn(Fcb->Flags, FCB_FILE_DELETED)) {
            Status = PagingIo ? STATUS_SUCCESS : STATUS_FILE_DELETED;
            Irp->IoStatus.Information = PagingIo ? Length : 0;
            __leave;
        }

        if (FlagOn(Vcb->Flags, VCB_READ_ONLY | VCB_WRITE_PROTECTED)) {
            Status = STATUS_MEDIA_WRITE_PROTECTED;
            if (PagingIo && Offset.QuadPart < Fcb->Header.FileSize.QuadPart) {
                RfsdNotePages(Fcb, Offset.QuadPart, Offset.QuadPart + Length, Status);      // The journal has failed
            }
            __leave;
        }

        if (Length == 0) {
            __leave;
        }

        // From here on, reading the buffer cannot cause a page fault
        Status = RfsdLockUserBuffer(Irp, Length, IoReadAccess);
        if (!NT_SUCCESS(Status)) {
            __leave;
        }
        if (!IrpContext->IsSynchronous) {
            Status = STATUS_PENDING;
            __leave;
        }
        do {
            Buffer = RfsdGetUserBuffer(Irp);
        } while (!Buffer && PagingIo && RfsdTryPagesAgain(STATUS_INSUFFICIENT_RESOURCES, &Try));
        if (!Buffer) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
            if (PagingIo) {
                RfsdNotePages(Fcb, Offset.QuadPart, Offset.QuadPart + Length, Status);
            }
            __leave;
        }

        if (PagingIo) {

            // Never wait behind a thread that waits for this very write
            ExAcquireSharedStarveExclusive(&Fcb->PagingIoResource, TRUE);
            PagingIoAcquired = TRUE;

            // Such a write never makes the file longer
            OldSize = Fcb->Header.FileSize.QuadPart;
            if (Offset.QuadPart < OldSize && !IsFlagOn(Fcb->Flags, FCB_FILE_DELETED)) {
                ULONG Time, Most = (ULONG) min((LONGLONG) Length, OldSize - Offset.QuadPart), Part;

                // The cache writes whole pages.  In a file to which nothing was promised, what a page has beside
                // the blocks that were written must not take room, whose lack would lose those blocks too
                Ahead = BooleanFlagOn(Fcb->Flags, FCB_AHEAD);
                Time = Ahead ? Fcb->AheadTime : 0;

                do {
                    Status = RfsdWriteParts(Fcb, Offset.QuadPart + Written, Buffer + Written, Most - Written,
                                            Time ? Time : RfsdNow(), CommitThread != NULL, !Ahead, &Part);
                    Written += Part;
                } while (RfsdTryPagesAgain(Status, &Try));
                if (!NT_SUCCESS(Status)) {
                    RfsdNotePages(Fcb, Offset.QuadPart + Written, Offset.QuadPart + Length, Status);
                }
                if (Written > 0) {
                    RfsdCatchUp(Fcb, Ahead ? Offset.QuadPart : MAXLONGLONG, Offset.QuadPart + Written);
                }
            }
            if (NT_SUCCESS(Status)) {
                RfsdNotePages(Fcb, Offset.QuadPart, Offset.QuadPart + Length, Status);
                Irp->IoStatus.Information = Length;
            }
            __leave;
        }

        // Whoever asks for the disk, or has one that can be unplugged, does not get the cache
        Ahead = !Vcb->SyncOnClose && CommitThread &&
                !IsFlagOn(Irp->Flags, IRP_NOCACHE) && !IsFlagOn(IrpSp->Flags, SL_WRITE_THROUGH) &&
                !FlagOn(FileObject->Flags, FO_WRITE_THROUGH | FO_NO_INTERMEDIATE_BUFFERING);

        // Both can wait for the lazy writer, so no lock is held
        if (Ahead && !CcCanIWrite(FileObject, Length, TRUE, FALSE)) {
            Ahead = FALSE;
        }
        RfsdMakeRoom(Vcb, Length / Vcb->BlockSize + 1);

        ExAcquireResourceExclusiveLite(&Fcb->MainResource, TRUE);
        MainAcquired = TRUE;

        OldSize = Fcb->Header.FileSize.QuadPart;

        if (Offset.LowPart == FILE_WRITE_TO_END_OF_FILE && Offset.HighPart == -1) {
            Offset.QuadPart = OldSize;
        } else if (Offset.LowPart == FILE_USE_FILE_POINTER_POSITION && Offset.HighPart == -1) {
            Offset = FileObject->CurrentByteOffset;
        }
        IrpSp->Parameters.Write.ByteOffset = Offset;    // For the locks

        if (Offset.QuadPart < 0 || Offset.QuadPart + Length < Offset.QuadPart ||
            (FlagOn(Irp->Flags, IRP_NOCACHE) &&
             (FlagOn(Offset.LowPart, SECTOR_SIZE - 1) || FlagOn(Length, SECTOR_SIZE - 1)))) {
            Status = STATUS_INVALID_PARAMETER;
            __leave;
        }

        if (!FsRtlCheckLockForWriteAccess(&Fcb->FileLockAnchor, Irp)) {
            Status = STATUS_FILE_LOCK_CONFLICT;
            __leave;
        }

        // A file with several names has several caches
        if (Ahead && !Vcb->NoAhead && Offset.QuadPart <= OldSize && Fcb->Inode->i_links_count == 1 &&
            (ULONGLONG) Offset.QuadPart + Length <= RFSD_FILE_MAX(Vcb->BlockSize) &&
            RfsdGoAhead(Fcb, max(Offset.QuadPart + Length, OldSize))) {

            Status = RfsdWriteAhead(Fcb, FileObject, &Offset, Length, Buffer);
            if (NT_SUCCESS(Status)) {
                SetFlag(FileObject->Flags, FO_FILE_MODIFIED);
                SetFlag(Fcb->Flags, FCB_FILE_MODIFIED);
                if (Fcb->Header.FileSize.QuadPart != OldSize) {
                    SetFlag(FileObject->Flags, FO_FILE_SIZE_CHANGED);
                }
                Irp->IoStatus.Information = Length;
                if (IsFlagOn(FileObject->Flags, FO_SYNCHRONOUS_IO)) {
                    FileObject->CurrentByteOffset.QuadPart = Offset.QuadPart + Length;
                }
            }
            __leave;
        }
        if (IsFlagOn(Fcb->Flags, FCB_AHEAD)) {
            Status = RfsdFlushFile(Fcb);
            if (!NT_SUCCESS(Status)) {
                __leave;
            }
        }

        // The pages that change, with the one that holds the current end of the file
        First.QuadPart = min(Offset.QuadPart, OldSize) & ~((LONGLONG) PAGE_SIZE - 1);
        Range = Offset.QuadPart + Length - First.QuadPart;
        if (Range > 0x10000000) {
            First.QuadPart = 0;
            Range = 0;                                  // Everything
        }

        Cached = Fcb->SectionObject.DataSectionObject != NULL;
        if (Cached) {
            CcFlushCache(&Fcb->SectionObject, Range ? &First : NULL, (ULONG) Range, &IoStatus);
            if (!NT_SUCCESS(IoStatus.Status)) {
                Status = IoStatus.Status;
                __leave;
            }
            // What the disk refused can be a page that the cache holds and no longer knows to be changed: the only copy
            Purged = !RfsdIsRefused(Fcb, First.QuadPart, Range ? First.QuadPart + Range : MAXLONGLONG) &&
                     (Range ? RfsdPurgeRange(&Fcb->SectionObject, First.QuadPart, First.QuadPart + Range) : RfsdPurgeCache(Fcb));
        }

        ExAcquireResourceExclusiveLite(&Fcb->PagingIoResource, TRUE);
        PagingIoAcquired = TRUE;

        OldBlocks = Fcb->Inode->sd_blocks;
        Status = RfsdWriteParts(Fcb, Offset.QuadPart, Buffer, Length, RfsdNow(), FALSE, FALSE, &Written);

        // After a failure, part of it may be written: the file gets its size back, as with NTFS
        RfsdReloadInode(Fcb);
        if (!NT_SUCCESS(Status) && (LONGLONG) Fcb->Inode->i_size > OldSize) {
            RfsdBeginChange(Vcb);
            RfsdEndChange(Vcb, RfsdSetFileSize(Vcb, &Fcb->RfsdMcb->Key, (ULONGLONG) OldSize, RfsdNow()));
            RfsdReloadInode(Fcb);
            Fcb->Inode->i_size = OldSize;       // Even if the disk refuses that too
            Written = 0;
        }
        RfsdNotePages(Fcb, Offset.QuadPart, Offset.QuadPart + Written, STATUS_SUCCESS);
        NewSize = (LONGLONG) Fcb->Inode->i_size;
        RfsdSetSizes(Fcb, NewSize);

        ExReleaseResourceLite(&Fcb->PagingIoResource);
        PagingIoAcquired = FALSE;

        SetFlag(FileObject->Flags, FO_FILE_MODIFIED);
        SetFlag(Fcb->Flags, FCB_FILE_MODIFIED);
        if (NewSize != OldSize) {
            SetFlag(FileObject->Flags, FO_FILE_SIZE_CHANGED);
        }

        // Looked at again: a program can map the file at any time
        if (Fcb->SectionObject.DataSectionObject) {
            __try {
                if (NewSize != OldSize) {
                    CcSetFileSizes(FileObject, (PCC_FILE_SIZES) &Fcb->Header.AllocationSize);
                }

                // Pages that a program has mapped cannot be dropped: change them too
                if (Purged) {
                    Purged = Range ? RfsdPurgeRange(&Fcb->SectionObject, First.QuadPart, First.QuadPart + Range) : RfsdPurgeCache(Fcb);
                }
                if (!Purged && Written > 0) {
                    if (!FileObject->PrivateCacheMap) {
                        CcInitializeCacheMap(FileObject, (PCC_FILE_SIZES) &Fcb->Header.AllocationSize, FALSE,
                                             &RfsdGlobal->CacheManagerCallbacks, Fcb);
                    }
                    if (Offset.QuadPart > OldSize) {
                        RfsdZeroOldEnd(Fcb, FileObject, OldSize, Offset.QuadPart);
                    }
                    CcCopyWrite(FileObject, &Offset, Written, TRUE, Buffer);
                }
            } __except (FsRtlIsNtstatusExpected(GetExceptionCode()) ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
                Status = GetExceptionCode();
            }
        }

        if (NT_SUCCESS(Status) && (IsFlagOn(FileObject->Flags, FO_WRITE_THROUGH) || IsFlagOn(IrpSp->Flags, SL_WRITE_THROUGH))) {
            Status = RfsdSyncChanges(Vcb);

            // The disk kept the old file: programs must not see the size that it refused
            if (!NT_SUCCESS(Status) && NewSize > OldSize) {
                RfsdSetSizeAhead(Fcb, OldSize);
                __try {
                    if (Fcb->SectionObject.DataSectionObject) {
                        CcSetFileSizes(FileObject, (PCC_FILE_SIZES) &Fcb->Header.AllocationSize);
                    }
                } __except (FsRtlIsNtstatusExpected(GetExceptionCode()) ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
                    NOTHING;
                }
            }
        } else if (NT_SUCCESS(Status) && Vcb->SyncAppends && (NewSize != OldSize || Fcb->Inode->sd_blocks != OldBlocks)) {
            Status = RfsdSendChanges(Vcb);
            if (!NT_SUCCESS(Status) && !Vcb->GroupFailed) {     // It is only late
                Status = STATUS_SUCCESS;
            }
        }

        if (NT_SUCCESS(Status)) {
            Irp->IoStatus.Information = Length;
            if (IsFlagOn(FileObject->Flags, FO_SYNCHRONOUS_IO)) {
                FileObject->CurrentByteOffset.QuadPart = Offset.QuadPart + Length;
            }
        }

    } __finally {

        if (PagingIoAcquired) {
            ExReleaseResourceLite(&Fcb->PagingIoResource);
        }
        if (MainAcquired) {
            ExReleaseResourceLite(&Fcb->MainResource);
        }

        if (!IrpContext->ExceptionInProgress) {
            if (Status == STATUS_PENDING) {
                Status = RfsdQueueRequest(IrpContext);
            } else {
                RfsdCompleteIrpContext(IrpContext, Status);
            }
        }
    }

    return Status;
}

/*
 * The cache could not give back the page that holds the end of the file, when it was cut there or before it grows.
 * What this page has after that end is not part of the file, and must read as zeros once it is, as on the disk.
 * The caller holds Fcb->MainResource exclusively, catches exceptions, and has told the cache the new size.
 */
static VOID
RfsdZeroOldEnd (IN PRFSD_FCB Fcb, IN PFILE_OBJECT FileObject, IN LONGLONG OldSize, IN LONGLONG Next)
{
    static const UCHAR  Zeros[PAGE_SIZE] = { 0 };
    LARGE_INTEGER       From;
    ULONG               Count;
    IO_STATUS_BLOCK     IoStatus;

    PAGED_CODE();

    From.QuadPart = OldSize;
    Count = (ULONG) min(Next - OldSize, (PAGE_SIZE - OldSize % PAGE_SIZE) % PAGE_SIZE);
    if (Count > 0) {
        CcCopyWrite(FileObject, &From, Count, TRUE, (PVOID) Zeros);
        CcFlushCache(&Fcb->SectionObject, &From, Count, &IoStatus);     // If it fails, the page still waits
    }
}

/*
 * The caller holds Fcb->MainResource.  ForSection: Windows makes the file longer while it creates a section on
 * it, in this thread.  DataSectionObject may already be there, but unfinished: a cache made now would wait for
 * it, that is for us, for ever.  Without a cache there is nothing to tell either.  With one, it learns the new
 * size and nothing else: after the end, its last page already has zeros.
 */
NTSTATUS
RfsdChangeSize (IN PRFSD_FCB Fcb, IN PFILE_OBJECT FileObject, IN LONGLONG Size, IN BOOLEAN ForSection)
{
    PRFSD_VCB       Vcb = Fcb->Vcb;
    LONGLONG        OldSize = Fcb->Header.FileSize.QuadPart;
    LARGE_INTEGER   NewSize, First;
    BOOLEAN         Initialized = FALSE;
    NTSTATUS        Status;

    PAGED_CODE();

    if (Size < 0) {
        return STATUS_INVALID_PARAMETER;
    }
    if (Size == OldSize) {
        return STATUS_SUCCESS;
    }

    NewSize.QuadPart = Size;
    if (Size < OldSize && !MmCanFileBeTruncated(&Fcb->SectionObject, &NewSize)) {
        return STATUS_USER_MAPPED_FILE;
    }

    if (Fcb->SectionObject.DataSectionObject &&
        (!ForSection || IsFlagOn(Fcb->Flags, FCB_AHEAD))) {
        Status = RfsdFlushFile(Fcb);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
    }

    ExAcquireResourceExclusiveLite(&Fcb->PagingIoResource, TRUE);

    RfsdBeginChange(Vcb);
    Status = RfsdEndChange(Vcb, RfsdSetFileSize(Vcb, &Fcb->RfsdMcb->Key, (ULONGLONG) Size, RfsdNow()));
    RfsdReloadInode(Fcb);
    RfsdSetSizes(Fcb, (LONGLONG) Fcb->Inode->i_size);

    ExReleaseResourceLite(&Fcb->PagingIoResource);

    SetFlag(FileObject->Flags, FO_FILE_MODIFIED | FO_FILE_SIZE_CHANGED);
    SetFlag(Fcb->Flags, FCB_FILE_MODIFIED);

    if (Fcb->SectionObject.DataSectionObject && (!ForSection || Fcb->SectionObject.SharedCacheMap)) {
        __try {
            if (!Fcb->SectionObject.SharedCacheMap) {
                CcInitializeCacheMap(FileObject, (PCC_FILE_SIZES) &Fcb->Header.AllocationSize, FALSE,
                                     &RfsdGlobal->CacheManagerNoOpCallbacks, Fcb);
                Initialized = TRUE;
            }
            CcSetFileSizes(FileObject, (PCC_FILE_SIZES) &Fcb->Header.AllocationSize);

            // The page with the end of the file: what followed it must read as zeros
            First.QuadPart = min(Size, OldSize) & ~((LONGLONG) PAGE_SIZE - 1);
            if (!ForSection && !RfsdPurgeRange(&Fcb->SectionObject, First.QuadPart, max(OldSize, Fcb->CacheEnd)) && NT_SUCCESS(Status)) {
                if (!FileObject->PrivateCacheMap) {
                    CcInitializeCacheMap(FileObject, (PCC_FILE_SIZES) &Fcb->Header.AllocationSize, FALSE,
                                         &RfsdGlobal->CacheManagerCallbacks, Fcb);
                }
                RfsdZeroOldEnd(Fcb, FileObject, min(Size, OldSize), Size > OldSize ? Size : MAXLONGLONG);
            }

            if (Initialized) {
                CcUninitializeCacheMap(FileObject, NULL, NULL);
            }
        } __except (FsRtlIsNtstatusExpected(GetExceptionCode()) ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
            Status = GetExceptionCode();
        }
    }
    return Status;
}

/* The caller holds both resources of the file, and its data are on the disk. */
NTSTATUS
RfsdMoveOpenFile (IN PRFSD_FCB Fcb, IN ULONG Index, IN ULONG Target, IN ULONG Count)
{
    PRFSD_VCB   Vcb = Fcb->Vcb;
    NTSTATUS    Status;

    PAGED_CODE();

    RfsdBeginChange(Vcb);
    Status = RfsdSyncVolume(Vcb);           // What was released is free only then
    if (NT_SUCCESS(Status)) {
        Status = RfsdMoveFile(Vcb, &Fcb->RfsdMcb->Key, Index, Target, Count);
    }
    Status = RfsdEndChange(Vcb, Status);
    RfsdReloadInode(Fcb);
    return Status;
}

/* NAMES ********************************************************************/

/*
 * Two names of one file have two caches.  They are never both in use when one of them can
 * change the contents: the second open is refused, as for a file that is not shared.
 */
NTSTATUS
RfsdCheckOtherNames (IN PRFSD_FCB Fcb, IN BOOLEAN Write)
{
    PRFSD_VCB   Vcb = Fcb->Vcb;
    PLIST_ENTRY Entry;
    PRFSD_FCB   Other;
    BOOLEAN     Purged;

    PAGED_CODE();

    if (Fcb->Inode->i_links_count <= 1 || IsDirectory(Fcb)) {
        return STATUS_SUCCESS;
    }

Again:
    for (Entry = Vcb->FcbList.Flink; Entry != &Vcb->FcbList; Entry = Entry->Flink) {

        Other = CONTAINING_RECORD(Entry, RFSD_FCB, Next);
        if (Other == Fcb || IsFlagOn(Other->Flags, FCB_FILE_DELETED) ||
            !SAME_OBJECT(&Other->RfsdMcb->Key, &Fcb->RfsdMcb->Key)) {
            continue;
        }
        if (Other->OpenHandleCount > 0) {
            if (Write || Other->ShareAccess.Writers > 0) {
                return STATUS_SHARING_VIOLATION;
            }
            continue;
        }
        if (!Other->SectionObject.DataSectionObject) {
            continue;
        }

        // Closed, but its cache is still there.  Dropping it can close it for good.
        Other->ReferenceCount++;
        ExAcquireResourceExclusiveLite(&Other->MainResource, TRUE);
        Purged = NT_SUCCESS(RfsdFlushContents(Other)) && RfsdPurgeCache(Other);
        ExReleaseResourceLite(&Other->MainResource);
        Other->ReferenceCount--;

        if (!Purged && Write) {
            return STATUS_SHARING_VIOLATION;
        }
        if (Other->ReferenceCount == 0) {
            RemoveEntryList(&Other->Next);
            RfsdFreeFcb(Other);
            goto Again;
        }
    }
    return STATUS_SUCCESS;
}

/* A new file or directory.  The caller holds Vcb->MainResource. */
NTSTATUS
RfsdNewObject (IN PRFSD_VCB Vcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name, IN BOOLEAN IsDirectory, IN ULONG Attributes)
{
    RFSD_KEY_IN_MEMORY  Key;
    OEM_STRING          Disk;
    NTSTATUS            Status;

    PAGED_CODE();

    if (!IsFlagOn(Directory->FileAttr, FILE_ATTRIBUTE_DIRECTORY) || IsFlagOn(Directory->FileAttr, FILE_ATTRIBUTE_REPARSE_POINT)) {
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }
    if (Directory->RfsdFcb && FlagOn(Directory->RfsdFcb->Flags, FCB_DELETE_PENDING | FCB_FILE_DELETED)) {
        return STATUS_DELETE_PENDING;
    }
    if (!RfsdIsNewNameValid(Name)) {
        return STATUS_OBJECT_NAME_INVALID;
    }
    if (RfsdIsLinuxName(Directory, Name)) {
        return STATUS_ACCESS_DENIED;
    }
    Status = RfsdNameToDisk(Name, &Disk);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    RfsdMakeRoom(Vcb, 0);

    RfsdBeginChange(Vcb);
    Status = RfsdCreateObject(Vcb, &Directory->Key, Disk.Buffer, Disk.Length, IsDirectory, NULL, 0, RfsdNow(), &Key);
    if (NT_SUCCESS(Status) && !IsDirectory && IsFlagOn(Attributes, FILE_ATTRIBUTE_READONLY)) {
        Status = RfsdSetObjectInfo(Vcb, &Key, TRUE, FALSE, 0, 0, RfsdNow());
    }
    Status = RfsdSyncNames(Vcb, RfsdEndChange(Vcb, Status));

    RfsdReloadInodes(Vcb, &Directory->Key);
    ExFreePool(Disk.Buffer);
    return Status;
}

/* This name no longer exists.  Its Fcb, if still in use, stays until its last reference. */
static VOID
RfsdForgetMcb (IN PRFSD_VCB Vcb, IN PRFSD_MCB Mcb)
{
    PRFSD_FCB Fcb = Mcb->RfsdFcb;

    PAGED_CODE();

    RfsdDeleteMcbNode(Vcb, Vcb->McbTree, Mcb);

    if (!Fcb) {
        RfsdFreeMcb(Mcb);
        return;
    }
    SetFlag(Fcb->Flags, FCB_FILE_DELETED);
    RfsdLeaveAhead(Fcb);
    if (Fcb->ReferenceCount == 0) {
        RemoveEntryList(&Fcb->Next);
        RfsdFreeFcb(Fcb);                   // and the Mcb with it
    }
}

static BOOLEAN
RfsdIsBelow (IN PRFSD_MCB Mcb, IN PRFSD_MCB Top)
{
    PAGED_CODE();

    while (Mcb && Mcb != Top) {
        Mcb = Mcb->Parent;
    }
    return Mcb != NULL;
}

/* For a name that has no Fcb. */
static VOID
RfsdNotifyName (IN PRFSD_VCB Vcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name, IN ULONG Filter, IN ULONG Action)
{
    UNICODE_STRING  Path = { 0 }, Full;
    USHORT          Offset;

    PAGED_CODE();

    if (!RfsdGetFullFileName(Directory, &Path)) {
        return;
    }
    if ((ULONG) Path.Length + Name->Length + sizeof(WCHAR) <= 0xFFFE) {
        Full.MaximumLength = Path.Length + Name->Length + sizeof(WCHAR);
        Full.Buffer = ExAllocatePoolWithTag(PagedPool, Full.MaximumLength, RFSD_POOL_TAG);
        if (Full.Buffer) {
            RtlCopyMemory(Full.Buffer, Path.Buffer, Path.Length);
            Offset = Path.Length;
            if (Path.Length > sizeof(WCHAR)) {
                Full.Buffer[Offset / sizeof(WCHAR)] = L'\\';
                Offset += sizeof(WCHAR);
            }
            RtlCopyMemory((PUCHAR) Full.Buffer + Offset, Name->Buffer, Name->Length);
            Full.Length = Offset + Name->Length;

            FsRtlNotifyFullReportChange(Vcb->NotifySync, &Vcb->NotifyList, (PSTRING) &Full, Offset, NULL, NULL, Filter, Action, NULL);
            ExFreePool(Full.Buffer);
        }
    }
    ExFreePool(Path.Buffer);
}

/*
 * Who has this name already, whatever the case.  Found is NULL if nobody does, and can be
 * Source.  Fails when Windows would not replace it.
 */
static NTSTATUS
RfsdFindReplaced (
    IN PRFSD_VCB        Vcb,
    IN PRFSD_MCB        Directory,
    IN PUNICODE_STRING  Name,
    IN PRFSD_MCB        Source,
    IN BOOLEAN          Replace,
    OUT PRFSD_MCB       *Found )
{
    PRFSD_MCB   Mcb = NULL;
    PRFSD_FCB   Fcb;
    RFSD_INODE  Inode;
    NTSTATUS    Status;

    PAGED_CODE();

    *Found = NULL;
    if (RfsdIsLinuxName(Directory, Name)) {
        return STATUS_ACCESS_DENIED;
    }
    Status = RfsdLookupFileName(Vcb, Name, Directory, &Mcb, &Inode, NULL);
    if (RfsdIsReadError(Status)) {
        return Status;
    }
    if (!NT_SUCCESS(Status) || !Mcb) {
        return STATUS_SUCCESS;
    }
    *Found = Mcb;
    if (Mcb == Source) {
        return STATUS_SUCCESS;
    }
    if (!Replace) {
        return STATUS_OBJECT_NAME_COLLISION;
    }
    if (S_ISDIR(Inode.i_mode) || (!S_ISLNK(Inode.i_mode) && RfsdIsReadOnly(Inode.i_mode))) {
        return STATUS_ACCESS_DENIED;
    }
    Fcb = Mcb->RfsdFcb;
    if (Fcb && (Fcb->OpenHandleCount > 0 || !MmFlushImageSection(&Fcb->SectionObject, MmFlushForDelete))) {
        return STATUS_ACCESS_DENIED;
    }
    if (Fcb && Fcb->SectionObject.DataSectionObject) {
        // Its other names, if any, keep the contents
        Fcb->ReferenceCount++;
        ExAcquireResourceExclusiveLite(&Fcb->MainResource, TRUE);
        Status = RfsdFlushContents(Fcb);
        if (NT_SUCCESS(Status)) {
            RfsdPurgeCache(Fcb);
        }
        ExReleaseResourceLite(&Fcb->MainResource);
        Fcb->ReferenceCount--;
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
    }
    return STATUS_SUCCESS;
}

/* Gives another name to a file or a directory, on the disk and then in memory. */
static NTSTATUS
RfsdMoveMcb (IN PRFSD_VCB Vcb, IN PRFSD_MCB Mcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name, IN PRFSD_MCB Replaced OPTIONAL)
{
    OEM_STRING      Old = { 0 }, New = { 0 };
    UNICODE_STRING  Copy, LongName;
    PLIST_ENTRY     Entry;
    PRFSD_FCB       Fcb;
    NTSTATUS        Status;

    PAGED_CODE();

    // Everything that can fail comes before the change
    Copy.Length = Name->Length;
    Copy.MaximumLength = Name->Length + sizeof(WCHAR);
    Copy.Buffer = ExAllocatePoolWithTag(PagedPool, Copy.MaximumLength, RFSD_POOL_TAG);
    if (!Copy.Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(Copy.Buffer, Copy.MaximumLength);
    RtlCopyMemory(Copy.Buffer, Name->Buffer, Name->Length);

    Status = RfsdNameToDisk(&Mcb->ShortName, &Old);
    if (NT_SUCCESS(Status)) {
        Status = RfsdNameToDisk(Name, &New);
    }
    if (NT_SUCCESS(Status)) {
        RfsdBeginChange(Vcb);
        Status = RfsdEndChange(Vcb, RfsdRenameObject(Vcb, &Mcb->Parent->Key, Old.Buffer, Old.Length,
                                                     &Directory->Key, New.Buffer, New.Length, Replaced != NULL, RfsdNow()));
    }
    if (Old.Buffer) ExFreePool(Old.Buffer);
    if (New.Buffer) ExFreePool(New.Buffer);
    if (!NT_SUCCESS(Status)) {
        ExFreePool(Copy.Buffer);
        return Status;
    }

    if (Replaced) {
        RFSD_KEY_IN_MEMORY Key = Replaced->Key;

        RfsdForgetMcb(Vcb, Replaced);
        RfsdReloadInodes(Vcb, &Key);
    }
    RfsdDeleteMcbNode(Vcb, Vcb->McbTree, Mcb);
    ExFreePool(Mcb->ShortName.Buffer);
    Mcb->ShortName = Copy;
    RfsdAddMcbNode(Vcb, Directory, Mcb);

    // The programs that watch a directory are found by these names
    for (Entry = Vcb->FcbList.Flink; Entry != &Vcb->FcbList; Entry = Entry->Flink) {
        Fcb = CONTAINING_RECORD(Entry, RFSD_FCB, Next);
        if (Fcb->LongName.Buffer && !IsFlagOn(Fcb->Flags, FCB_FILE_DELETED) && RfsdIsBelow(Fcb->RfsdMcb, Mcb)) {
            RtlZeroMemory(&LongName, sizeof(LongName));
            if (RfsdGetFullFileName(Fcb->RfsdMcb, &LongName)) {
                PWCH Before = Fcb->LongName.Buffer;

                Fcb->LongName = LongName;
                ExFreePool(Before);
            }
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
RfsdRename (IN PRFSD_IRP_CONTEXT IrpContext, IN PRFSD_FCB Fcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name, IN BOOLEAN Replace)
{
    PRFSD_VCB           Vcb = Fcb->Vcb;
    PRFSD_MCB           Mcb = Fcb->RfsdMcb, Before = Mcb->Parent, Replaced;
    RFSD_KEY_IN_MEMORY  OldDirectory;
    PLIST_ENTRY         Entry;
    PRFSD_FCB           Other;
    ULONG               Filter = S_ISDIR(Fcb->Inode->i_mode) ? FILE_NOTIFY_CHANGE_DIR_NAME : FILE_NOTIFY_CHANGE_FILE_NAME;
    NTSTATUS            Status;

    PAGED_CODE();

    if (!Before || RFSD_IS_ROOT_KEY(Mcb->Key)) {
        return STATUS_ACCESS_DENIED;
    }

    // As NTFS, a directory in which something is open keeps its name
    if (S_ISDIR(Fcb->Inode->i_mode)) {
        for (Entry = Vcb->FcbList.Flink; Entry != &Vcb->FcbList; Entry = Entry->Flink) {
            Other = CONTAINING_RECORD(Entry, RFSD_FCB, Next);
            if (Other != Fcb && Other->OpenHandleCount > 0 && !IsFlagOn(Other->Flags, FCB_FILE_DELETED) &&
                RfsdIsBelow(Other->RfsdMcb, Mcb)) {
                return STATUS_ACCESS_DENIED;
            }
        }
    }

    Status = RfsdFindReplaced(Vcb, Directory, Name, Mcb, Replace, &Replaced);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Replaced == Mcb) {
        Replaced = NULL;                    // At most the case changes
        if (RtlEqualUnicodeString(&Mcb->ShortName, Name, FALSE)) {
            return STATUS_SUCCESS;
        }
    }

    // Programs save a file by writing another one that takes its place: never leave the new name
    // with neither the old contents nor the new ones
    if (Replaced && IsFlagOn(Fcb->Flags, FCB_AHEAD)) {
        Status = RfsdFlushFile(Fcb);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
    }

    OldDirectory = Before->Key;
    RfsdNotifyReportChange(IrpContext, Vcb, Fcb, Filter,
                           Before == Directory ? FILE_ACTION_RENAMED_OLD_NAME : FILE_ACTION_REMOVED);

    // The replaced name may differ by case: take it first, so that the file never disappears
    if (Replaced && !RtlEqualUnicodeString(&Replaced->ShortName, Name, FALSE)) {
        UNICODE_STRING  Taken = { 0 };

        Taken.Length = Taken.MaximumLength = Replaced->ShortName.Length;
        Taken.Buffer = ExAllocatePoolWithTag(PagedPool, Taken.Length, RFSD_POOL_TAG);
        if (!Taken.Buffer) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RtlCopyMemory(Taken.Buffer, Replaced->ShortName.Buffer, Taken.Length);
        Status = RfsdMoveMcb(Vcb, Mcb, Directory, &Taken, Replaced);
        ExFreePool(Taken.Buffer);
        Replaced = NULL;
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdMoveMcb(Vcb, Mcb, Directory, Name, Replaced);
    }

    // After a failure, says that the name is back
    RfsdNotifyReportChange(IrpContext, Vcb, Fcb, Filter,
                           Before == Directory ? FILE_ACTION_RENAMED_NEW_NAME : FILE_ACTION_ADDED);

    RfsdReloadInodes(Vcb, &Mcb->Key);
    RfsdReloadInodes(Vcb, &OldDirectory);
    RfsdReloadInodes(Vcb, &Directory->Key);
    return Status;
}

/* One more name for the file. */
static NTSTATUS
RfsdLink (IN PRFSD_FCB Fcb, IN PRFSD_MCB Directory, IN PUNICODE_STRING Name, IN BOOLEAN Replace)
{
    PRFSD_VCB   Vcb = Fcb->Vcb;
    PRFSD_MCB   Mcb = Fcb->RfsdMcb, Replaced;
    OEM_STRING  New = { 0 }, Old = { 0 };
    NTSTATUS    Status;

    PAGED_CODE();

    if (S_ISDIR(Fcb->Inode->i_mode)) {
        return STATUS_FILE_IS_A_DIRECTORY;
    }
    Status = RfsdFindReplaced(Vcb, Directory, Name, Mcb, Replace, &Replaced);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Replaced == Mcb) {
        return Replace ? STATUS_SUCCESS : STATUS_OBJECT_NAME_COLLISION;
    }

    // The new name will have its own cache
    if (IsFlagOn(Fcb->Flags, FCB_AHEAD)) {
        Status = RfsdFlushFile(Fcb);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
    }

    Status = RfsdNameToDisk(Name, &New);
    if (NT_SUCCESS(Status) && Replaced) {
        Status = RfsdNameToDisk(&Replaced->ShortName, &Old);
        if (NT_SUCCESS(Status)) {
            RfsdBeginChange(Vcb);
            Status = RfsdEndChange(Vcb, RfsdRemoveObject(Vcb, &Directory->Key, Old.Buffer, Old.Length, RfsdNow()));
        }
        if (NT_SUCCESS(Status)) {
            RFSD_KEY_IN_MEMORY Key = Replaced->Key;

            RfsdNotifyName(Vcb, Directory, &Replaced->ShortName, FILE_NOTIFY_CHANGE_FILE_NAME, FILE_ACTION_REMOVED);
            RfsdForgetMcb(Vcb, Replaced);
            RfsdReloadInodes(Vcb, &Key);
        }
    }
    if (NT_SUCCESS(Status)) {
        RfsdBeginChange(Vcb);
        Status = RfsdEndChange(Vcb, RfsdLinkObject(Vcb, &Mcb->Key, &Directory->Key, New.Buffer, New.Length, FALSE, RfsdNow()));
    }
    if (NT_SUCCESS(Status)) {
        RfsdNotifyName(Vcb, Directory, Name, FILE_NOTIFY_CHANGE_FILE_NAME, FILE_ACTION_ADDED);
        RfsdReloadInodes(Vcb, &Mcb->Key);
        RfsdReloadInodes(Vcb, &Directory->Key);
    }

    if (New.Buffer) ExFreePool(New.Buffer);
    if (Old.Buffer) ExFreePool(Old.Buffer);
    return Status;
}

/* The last handle of a file to delete is being closed.  The caller holds both main resources. */
NTSTATUS
RfsdDeleteOnCleanup (IN PRFSD_IRP_CONTEXT IrpContext, IN PRFSD_FCB Fcb, IN PFILE_OBJECT FileObject)
{
    PRFSD_VCB           Vcb = Fcb->Vcb;
    PRFSD_MCB           Mcb = Fcb->RfsdMcb;
    RFSD_KEY_IN_MEMORY  Key = Mcb->Key, Directory;
    OEM_STRING          Name;
    NTSTATUS            Status;

    PAGED_CODE();

    ClearFlag(Fcb->Flags, FCB_DELETE_PENDING);

    if (!Mcb->Parent || !IsFlagOn(Mcb->Flags, MCB_IN_TREE) || FlagOn(Vcb->Flags, VCB_READ_ONLY | VCB_WRITE_PROTECTED)) {
        return STATUS_CANNOT_DELETE;
    }
    Directory = Mcb->Parent->Key;

    Status = RfsdNameToDisk(&Mcb->ShortName, &Name);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    // The other names keep the contents
    if (Fcb->Inode->i_links_count > 1 && Fcb->SectionObject.DataSectionObject) {
        RfsdFlushContents(Fcb);
    }

    ExAcquireResourceExclusiveLite(&Fcb->PagingIoResource, TRUE);
    RfsdBeginChange(Vcb);
    Status = RfsdEndChange(Vcb, RfsdRemoveObject(Vcb, &Directory, Name.Buffer, Name.Length, RfsdNow()));
    if (NT_SUCCESS(Status)) {
        SetFlag(Fcb->Flags, FCB_FILE_DELETED);
        RfsdLeaveAhead(Fcb);                // What the cache still holds is of no use
        RfsdSetSizes(Fcb, 0);
    }
    ExReleaseResourceLite(&Fcb->PagingIoResource);
    ExFreePool(Name.Buffer);

    if (NT_SUCCESS(Status)) {
        if (CcIsFileCached(FileObject)) {
            CcSetFileSizes(FileObject, (PCC_FILE_SIZES) &Fcb->Header.AllocationSize);
        }
        RfsdNotifyReportChange(IrpContext, Vcb, Fcb,
                               S_ISDIR(Fcb->Inode->i_mode) ? FILE_NOTIFY_CHANGE_DIR_NAME : FILE_NOTIFY_CHANGE_FILE_NAME,
                               FILE_ACTION_REMOVED);
        RfsdDeleteMcbNode(Vcb, Vcb->McbTree, Mcb);
        RfsdReloadInodes(Vcb, &Key);
        RfsdReloadInodes(Vcb, &Directory);
        RfsdSyncNames(Vcb, Status);
    } else {
        RfsdReloadInode(Fcb);               // A long file may have been shortened
        RfsdSetSizes(Fcb, IsFlagOn(Mcb->FileAttr, FILE_ATTRIBUTE_REPARSE_POINT) ? 0 : (LONGLONG) Fcb->Inode->i_size);
    }
    return Status;
}

/* INFORMATION **************************************************************/

static NTSTATUS
RfsdSetDisposition (IN PRFSD_IRP_CONTEXT IrpContext, IN PRFSD_FCB Fcb, IN BOOLEAN Delete)
{
    PRFSD_VCB   Vcb = Fcb->Vcb;
    NTSTATUS    Status = STATUS_SUCCESS;

    PAGED_CODE();

    if (!Delete) {
        ClearFlag(Fcb->Flags, FCB_DELETE_PENDING);
        IrpContext->FileObject->DeletePending = FALSE;
        return STATUS_SUCCESS;
    }

    if (!Fcb->RfsdMcb->Parent || RFSD_IS_ROOT_KEY(Fcb->RfsdMcb->Key)) {
        return STATUS_CANNOT_DELETE;
    }
    if (S_ISDIR(Fcb->Inode->i_mode)) {
        ExAcquireSharedStarveExclusive(&Vcb->TreeResource, TRUE);
        Status = RfsdCheckEmptyDirectory(Vcb, &Fcb->RfsdMcb->Key);
        ExReleaseResourceLite(&Vcb->TreeResource);
    } else if ((!S_ISLNK(Fcb->Inode->i_mode) && RfsdIsReadOnly(Fcb->Inode->i_mode)) ||
               !MmFlushImageSection(&Fcb->SectionObject, MmFlushForDelete)) {
        Status = STATUS_CANNOT_DELETE;
    }
    if (NT_SUCCESS(Status)) {
        SetFlag(Fcb->Flags, FCB_DELETE_PENDING);
        IrpContext->FileObject->DeletePending = TRUE;
    }
    return Status;
}

/* ReiserFS does not record when a file was created: that date is ignored. */
static NTSTATUS
RfsdSetBasic (IN PRFSD_FCB Fcb, IN PFILE_BASIC_INFORMATION Info)
{
    PRFSD_VCB   Vcb = Fcb->Vcb;
    ULONG       Atime = Info->LastAccessTime.QuadPart > 0 ? RfsdInodeTime(Info->LastAccessTime) : 0;
    ULONG       Mtime = Info->LastWriteTime.QuadPart > 0 ? RfsdInodeTime(Info->LastWriteTime) : 0;
    BOOLEAN     ReadOnly = BooleanFlagOn(Info->FileAttributes, FILE_ATTRIBUTE_READONLY);
    BOOLEAN     SetReadOnly, SetWritable;
    NTSTATUS    Status;

    PAGED_CODE();

    // On a directory, Linux would refuse new files, which Windows does not mean
    SetReadOnly = Info->FileAttributes && ReadOnly && S_ISREG(Fcb->Inode->i_mode) && !RfsdIsReadOnly(Fcb->Inode->i_mode);
    SetWritable = Info->FileAttributes && !ReadOnly && S_ISREG(Fcb->Inode->i_mode) && RfsdIsReadOnly(Fcb->Inode->i_mode);

    if (!Atime && !Mtime && !SetReadOnly && !SetWritable) {
        return STATUS_SUCCESS;
    }

    RfsdBeginChange(Vcb);
    Status = RfsdEndChange(Vcb, RfsdSetObjectInfo(Vcb, &Fcb->RfsdMcb->Key, SetReadOnly, SetWritable, Atime, Mtime, RfsdNow()));
    if (Mtime && NT_SUCCESS(Status)) {
        ExAcquireFastMutex(&Vcb->AheadMutex);
        Fcb->AheadTime = Mtime;             // The contents that follow do not change it
        ExReleaseFastMutex(&Vcb->AheadMutex);
    }
    RfsdReloadInodes(Vcb, &Fcb->RfsdMcb->Key);

    if (NT_SUCCESS(Status) && SetReadOnly) {
        SetFlag(Fcb->RfsdMcb->FileAttr, FILE_ATTRIBUTE_READONLY);
    }
    if (NT_SUCCESS(Status) && SetWritable) {
        ClearFlag(Fcb->RfsdMcb->FileAttr, FILE_ATTRIBUTE_READONLY);
    }
    return Status;
}

/* IRP_MJ_SET_INFORMATION on a volume that can be changed.  Does not complete the request. */
NTSTATUS
RfsdChangeInformation (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIO_STACK_LOCATION      IrpSp = IoGetCurrentIrpStackLocation(IrpContext->Irp);
    PFILE_OBJECT            FileObject = IrpContext->FileObject;
    PFILE_OBJECT            Target = IrpSp->Parameters.SetFile.FileObject;
    PRFSD_FCB               Fcb = (PRFSD_FCB) FileObject->FsContext, TargetFcb;
    PRFSD_VCB               Vcb = Fcb->Vcb;
    FILE_INFORMATION_CLASS  Class = IrpSp->Parameters.SetFile.FileInformationClass;
    ULONG                   Length = IrpSp->Parameters.SetFile.Length;
    PVOID                   Buffer = IrpContext->Irp->AssociatedIrp.SystemBuffer;
    PFILE_RENAME_INFORMATION Rename = Buffer;
    PRFSD_MCB               Directory;
    UNICODE_STRING          Name;
    ULONG                   Filter = 0, Needed;
    LONGLONG                Size;
    BOOLEAN                 ForSection, VcbAcquired;
    NTSTATUS                Status;

    PAGED_CODE();

    // From the lazy writer: sizes are always up to date
    if (Class == FileEndOfFileInformation && IrpSp->Parameters.SetFile.AdvanceOnly) {
        return STATUS_SUCCESS;
    }

    Needed = Class == FileBasicInformation ? sizeof(FILE_BASIC_INFORMATION) :
             Class == FileDispositionInformation ? sizeof(FILE_DISPOSITION_INFORMATION) :
             Class == FileAllocationInformation || Class == FileEndOfFileInformation ? sizeof(LARGE_INTEGER) :
             Class == FileRenameInformation || Class == FileLinkInformation ? FIELD_OFFSET(FILE_RENAME_INFORMATION, FileName) : 0;
    if (Needed == 0) {
        return STATUS_INVALID_INFO_CLASS;
    }
    if (Length < Needed) {
        return STATUS_INFO_LENGTH_MISMATCH;
    }

    // Windows makes the file longer for a section, and has already taken the file: whoever has the volume may be
    // waiting for this file, so waiting for the volume here would be for ever.  As a write, this does without
    ForSection = Class == FileEndOfFileInformation && ExIsResourceAcquiredExclusiveLite(&Fcb->MainResource);
    VcbAcquired = !ForSection;
    if (!ForSection) {
        RfsdMakeRoom(Vcb, 0);
        ExAcquireResourceExclusiveLite(&Vcb->MainResource, TRUE);
    }
    ExAcquireResourceExclusiveLite(&Fcb->MainResource, TRUE);

    __try {

        if (FlagOn(Vcb->Flags, VCB_READ_ONLY | VCB_WRITE_PROTECTED)) {
            Status = STATUS_MEDIA_WRITE_PROTECTED;
            __leave;
        }
        if (IsFlagOn(Fcb->Flags, FCB_FILE_DELETED)) {
            Status = STATUS_FILE_DELETED;
            __leave;
        }

        switch (Class) {

        case FileBasicInformation:
            Status = RfsdSetBasic(Fcb, Buffer);
            Filter = FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_LAST_ACCESS;
            break;

        case FileAllocationInformation:
        case FileEndOfFileInformation:
            Size = ((PLARGE_INTEGER) Buffer)->QuadPart;
            if (!S_ISREG(Fcb->Inode->i_mode)) {
                Status = STATUS_INVALID_DEVICE_REQUEST;
            } else if (Class == FileAllocationInformation && Size >= Fcb->Header.FileSize.QuadPart) {
                Status = STATUS_SUCCESS;                // Blocks are not reserved
            } else {
                Status = RfsdChangeSize(Fcb, FileObject, Size, BooleanFlagOn(IrpContext->Irp->Flags, IRP_PAGING_IO));
                Filter = FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE;
            }
            break;

        case FileDispositionInformation:
            Status = RfsdSetDisposition(IrpContext, Fcb, ((PFILE_DISPOSITION_INFORMATION) Buffer)->DeleteFile);
            break;

        default:                                        // Another name, or one more
            if (Rename->FileNameLength > Length - Needed || Rename->FileNameLength > 0xFFFE || (Rename->FileNameLength & 1)) {
                Status = STATUS_INVALID_PARAMETER;
                __leave;
            }

            // Only the last part: the I/O manager has opened the directory
            Name.Length = Name.MaximumLength = (USHORT) Rename->FileNameLength;
            Name.Buffer = Rename->FileName;
            if (Name.Length > sizeof(WCHAR) &&
                Name.Buffer[Name.Length / sizeof(WCHAR) - 1] == L'\\') {
                Name.Length -= sizeof(WCHAR);               // "name\", as NTFS, even for a file
            }
            for (Needed = Name.Length / sizeof(WCHAR); Needed > 0 && Name.Buffer[Needed - 1] != L'\\'; Needed--);
            Name.Buffer += Needed;
            Name.Length -= (USHORT) (Needed * sizeof(WCHAR));
            Name.MaximumLength = Name.Length;

            Directory = Fcb->RfsdMcb->Parent;
            if (Target) {
                TargetFcb = (PRFSD_FCB) Target->FsContext;
                if (!TargetFcb || TargetFcb->Identifier.Type != RFSDFCB || TargetFcb->Vcb != Vcb) {
                    Status = STATUS_NOT_SAME_DEVICE;
                    __leave;
                }
                Directory = TargetFcb->RfsdMcb;
            }
            if (!Directory || !IsFlagOn(Directory->FileAttr, FILE_ATTRIBUTE_DIRECTORY) ||
                IsFlagOn(Directory->FileAttr, FILE_ATTRIBUTE_REPARSE_POINT)) {
                Status = STATUS_OBJECT_PATH_NOT_FOUND;
                __leave;
            }
            if (Directory->RfsdFcb && FlagOn(Directory->RfsdFcb->Flags, FCB_DELETE_PENDING | FCB_FILE_DELETED)) {
                Status = STATUS_DELETE_PENDING;
                __leave;
            }
            if (!RfsdIsNewNameValid(&Name)) {
                Status = STATUS_OBJECT_NAME_INVALID;
                __leave;
            }

            // Neither the files of BitLocker, nor their folder, nor another file in their place
            if (IrpContext->Irp->RequestorMode != KernelMode &&
                (RfsdIsOfBitLocker(Vcb, Fcb->RfsdMcb, NULL) || RfsdIsOfBitLocker(Vcb, Directory, &Name) ||
                 (Fcb->RfsdMcb->Parent && RfsdIsOfBitLocker(Vcb, Fcb->RfsdMcb->Parent, &Fcb->RfsdMcb->ShortName)))) {
                Status = STATUS_ACCESS_DENIED;
                __leave;
            }

            Status = Class == FileRenameInformation ?
                RfsdRename(IrpContext, Fcb, Directory, &Name, IrpSp->Parameters.SetFile.ReplaceIfExists) :
                RfsdLink(Fcb, Directory, &Name, IrpSp->Parameters.SetFile.ReplaceIfExists);
        }

        // Names need the volume.  Without it, the cleanup of this file object will tell
        if (ForSection) {
            VcbAcquired = ExAcquireResourceSharedLite(&Vcb->MainResource, FALSE);
        }
        if (NT_SUCCESS(Status) && Filter && VcbAcquired) {
            RfsdNotifyReportChange(IrpContext, Vcb, Fcb, Filter, FILE_ACTION_MODIFIED);
        }
        // A new size waits for the contents, and for the end of the program that writes them
        if (Class != FileEndOfFileInformation && Class != FileAllocationInformation) {
            Status = RfsdSyncNames(Vcb, Status);
        }

    } __finally {

        ExReleaseResourceLite(&Fcb->MainResource);
        if (VcbAcquired) {
            ExReleaseResourceLite(&Vcb->MainResource);
        }
    }

    return Status;
}

/* LINKS ********************************************************************/

/* Takes "\??\X:" or "\??\Volume{...}" off the path, if it is a name of this volume. */
static NTSTATUS
RfsdSkipVolumeName (IN PRFSD_VCB Vcb, IN OUT PUNICODE_STRING Path)
{
    static const UNICODE_STRING Prefix = RTL_CONSTANT_STRING(L"\\??\\");
    OBJECT_ATTRIBUTES           Attributes;
    UNICODE_STRING              Name = *Path, Device;
    POBJECT_NAME_INFORMATION    Ours = NULL;
    ULONG                       Size = 1024;
    HANDLE                      Link;
    NTSTATUS                    Status;

    PAGED_CODE();

    if (!RtlPrefixUnicodeString(&Prefix, Path, TRUE)) {
        return STATUS_IO_REPARSE_DATA_INVALID;
    }
    for (Name.Length = Prefix.Length;
         Name.Length < Path->Length && Name.Buffer[Name.Length / sizeof(WCHAR)] != L'\\';
         Name.Length += sizeof(WCHAR));

    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    Status = ZwOpenSymbolicLinkObject(&Link, GENERIC_READ, &Attributes);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    // The first half for the name of our device, the second for the one the path leads to
    Ours = ExAllocatePoolWithTag(PagedPool, 2 * Size, RFSD_POOL_TAG);
    if (Ours) {
        Device.Buffer = (PWCH) ((PUCHAR) Ours + Size);
        Device.MaximumLength = (USHORT) Size;
        Device.Length = 0;
        Status = ZwQuerySymbolicLinkObject(Link, &Device, NULL);
        if (NT_SUCCESS(Status)) {
            Status = ObQueryNameString(Vcb->Vpb->RealDevice, Ours, Size, &Size);
        }
        if (NT_SUCCESS(Status) && !RtlEqualUnicodeString(&Device, &Ours->Name, TRUE)) {
            Status = STATUS_NOT_SAME_DEVICE;
        }
        ExFreePool(Ours);
    } else {
        Status = STATUS_INSUFFICIENT_RESOURCES;
    }
    ZwClose(Link);

    Path->Buffer += Name.Length / sizeof(WCHAR);
    Path->Length -= Name.Length;
    return Status;
}

/*
 * The path as Linux writes it.  One that starts from the root of the volume is made relative
 * to the directory of the link: under Linux, "/" is seldom the root of this volume.
 */
static NTSTATUS
RfsdLinkTarget (IN PRFSD_MCB Directory, IN PUNICODE_STRING Path, IN BOOLEAN FromRoot, OUT POEM_STRING Target)
{
    UNICODE_STRING  Name;
    OEM_STRING      Disk;
    ULONG           Position = 0;
    USHORT          i = 0, Count = Path->Length / sizeof(WCHAR);
    NTSTATUS        Status = STATUS_SUCCESS;

    PAGED_CODE();

    Target->Buffer = ExAllocatePoolWithTag(PagedPool, PAGE_SIZE, RFSD_POOL_TAG);
    if (!Target->Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    for (; FromRoot && Directory->Parent && NT_SUCCESS(Status); Directory = Directory->Parent) {
        if (Position + 3 > PAGE_SIZE) {
            Status = STATUS_NAME_TOO_LONG;
        } else {
            RtlCopyMemory(Target->Buffer + Position, "../", 3);
            Position += 3;
        }
    }

    while (NT_SUCCESS(Status)) {
        while (i < Count && (Path->Buffer[i] == L'\\' || Path->Buffer[i] == L'/')) i++;
        if (i == Count) {
            break;
        }
        Name.Buffer = Path->Buffer + i;
        for (Name.Length = 0; i < Count && Path->Buffer[i] != L'\\' && Path->Buffer[i] != L'/'; i++) {
            Name.Length += sizeof(WCHAR);
        }
        Name.MaximumLength = Name.Length;

        Status = RfsdIsNewNameValid(&Name) ? RfsdNameToDisk(&Name, &Disk) : STATUS_OBJECT_NAME_INVALID;
        if (NT_SUCCESS(Status)) {
            if (Position + Disk.Length + 1 > PAGE_SIZE) {
                Status = STATUS_NAME_TOO_LONG;
            } else {
                RtlCopyMemory(Target->Buffer + Position, Disk.Buffer, Disk.Length);
                Position += Disk.Length;
                Target->Buffer[Position++] = '/';
            }
            ExFreePool(Disk.Buffer);
        }
    }

    if (NT_SUCCESS(Status) && Position == 0) {
        Target->Buffer[0] = '.';            // The directory of the link itself
        Position = 2;
    }
    if (!NT_SUCCESS(Status)) {
        ExFreePool(Target->Buffer);
        Target->Buffer = NULL;
        return Status;
    }
    Target->Length = Target->MaximumLength = (USHORT) (Position - 1);
    return STATUS_SUCCESS;
}

/*
 * FSCTL_SET_REPARSE_POINT: mklink has created an empty file or directory, and wants it to be
 * a link.  ReiserFS has no junctions: they become symbolic links too, which Linux follows.
 */
__drv_mustHoldCriticalRegion
NTSTATUS
RfsdSetReparsePoint (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIRP                    Irp = IrpContext->Irp;
    PIO_STACK_LOCATION      IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PRFSD_FCB               Fcb = (PRFSD_FCB) IrpSp->FileObject->FsContext;
    PREPARSE_DATA_BUFFER    Data = Irp->AssociatedIrp.SystemBuffer;
    ULONG                   Length = IrpSp->Parameters.FileSystemControl.InputBufferLength;
    PRFSD_VCB               Vcb;
    PRFSD_MCB               Mcb;
    RFSD_KEY_IN_MEMORY      Key;
    UNICODE_STRING          Path;
    OEM_STRING              Target = { 0 }, Name = { 0 };
    BOOLEAN                 Relative = FALSE, WasDirectory;
    NTSTATUS                Status;

    PAGED_CODE();

    Irp->IoStatus.Information = 0;

    if (!Fcb || Fcb->Identifier.Type != RFSDFCB || !Data) {
        Status = STATUS_INVALID_PARAMETER;
        goto complete;
    }
    Vcb = Fcb->Vcb;
    Mcb = Fcb->RfsdMcb;

    Status = FsRtlValidateReparsePointBuffer(Length, Data);
    if (!NT_SUCCESS(Status)) {
        goto complete;
    }
    if (Data->ReparseTag == IO_REPARSE_TAG_SYMLINK) {
        Path.Buffer = Data->SymbolicLinkReparseBuffer.PathBuffer + Data->SymbolicLinkReparseBuffer.SubstituteNameOffset / sizeof(WCHAR);
        Path.Length = Data->SymbolicLinkReparseBuffer.SubstituteNameLength;
        Relative = BooleanFlagOn(Data->SymbolicLinkReparseBuffer.Flags, SYMLINK_FLAG_RELATIVE);
    } else if (Data->ReparseTag == IO_REPARSE_TAG_MOUNT_POINT) {
        Path.Buffer = Data->MountPointReparseBuffer.PathBuffer + Data->MountPointReparseBuffer.SubstituteNameOffset / sizeof(WCHAR);
        Path.Length = Data->MountPointReparseBuffer.SubstituteNameLength;
    } else {
        Status = STATUS_NOT_SUPPORTED;      // Nothing on the disk can hold it
        goto complete;
    }
    Path.MaximumLength = Path.Length;

    if (!Relative) {
        Status = RfsdSkipVolumeName(Vcb, &Path);
        if (!NT_SUCCESS(Status)) {
            goto complete;
        }
    } else if (Path.Length && Path.Buffer[0] == L'\\') {
        Relative = FALSE;                   // From the root of the volume
    }

    ExAcquireResourceExclusiveLite(&Vcb->MainResource, TRUE);
    ExAcquireResourceExclusiveLite(&Fcb->MainResource, TRUE);

    WasDirectory = S_ISDIR(Fcb->Inode->i_mode);
    Key = Mcb->Key;

    if (FlagOn(Vcb->Flags, VCB_READ_ONLY | VCB_WRITE_PROTECTED)) {
        Status = STATUS_MEDIA_WRITE_PROTECTED;
    } else if (!Mcb->Parent || !IsFlagOn(Mcb->Flags, MCB_IN_TREE) || IsFlagOn(Fcb->Flags, FCB_FILE_DELETED)) {
        Status = STATUS_ACCESS_DENIED;
    } else if (Data->ReparseTag == IO_REPARSE_TAG_MOUNT_POINT && !WasDirectory) {
        Status = STATUS_NOT_A_DIRECTORY;
    } else if (WasDirectory) {
        ExAcquireSharedStarveExclusive(&Vcb->TreeResource, TRUE);
        Status = RfsdCheckEmptyDirectory(Vcb, &Mcb->Key);
        ExReleaseResourceLite(&Vcb->TreeResource);
    } else if (!S_ISREG(Fcb->Inode->i_mode) || Fcb->Inode->i_size != 0 || Fcb->Inode->i_links_count != 1 ||
               Fcb->SectionObject.DataSectionObject) {
        Status = STATUS_NOT_SUPPORTED;      // Only a new file: a link has no contents of its own
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdLinkTarget(Mcb->Parent, &Path, !Relative, &Target);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdNameToDisk(&Mcb->ShortName, &Name);
    }

    if (NT_SUCCESS(Status)) {
        RfsdBeginChange(Vcb);
        Status = RfsdRemoveObject(Vcb, &Mcb->Parent->Key, Name.Buffer, Name.Length, RfsdNow());
        if (NT_SUCCESS(Status)) {
            Status = RfsdCreateObject(Vcb, &Mcb->Parent->Key, Name.Buffer, Name.Length, FALSE,
                                      Target.Buffer, Target.Length, RfsdNow(), &Key);
            if (!NT_SUCCESS(Status) &&
                !NT_SUCCESS(RfsdCreateObject(Vcb, &Mcb->Parent->Key, Name.Buffer, Name.Length, WasDirectory,
                                             NULL, 0, RfsdNow(), &Key))) {
                SetFlag(Fcb->Flags, FCB_FILE_DELETED);
            }
            Mcb->Key.k_dir_id = Key.k_dir_id;
            Mcb->Key.k_objectid = Key.k_objectid;
        }
        Status = RfsdSyncNames(Vcb, RfsdEndChange(Vcb, Status));

        if (IsFlagOn(Fcb->Flags, FCB_FILE_DELETED)) {
            RfsdDeleteMcbNode(Vcb, Vcb->McbTree, Mcb);
        } else {
            RfsdReloadInode(Fcb);
        }
        RfsdReloadInodes(Vcb, &Mcb->Parent->Key);

        if (NT_SUCCESS(Status)) {
            // While it is open, its kind does not change; the next open looks at the target
            SetFlag(Mcb->FileAttr, FILE_ATTRIBUTE_REPARSE_POINT);
            RfsdNotifyReportChange(IrpContext, Vcb, Fcb, FILE_NOTIFY_CHANGE_ATTRIBUTES, FILE_ACTION_MODIFIED);
        }
    }

    ExReleaseResourceLite(&Fcb->MainResource);
    ExReleaseResourceLite(&Vcb->MainResource);

    if (Target.Buffer) ExFreePool(Target.Buffer);
    if (Name.Buffer) ExFreePool(Name.Buffer);

complete:

    RfsdCompleteIrpContext(IrpContext, Status);
    return Status;
}

/* OPTIMIZATION *************************************************************/

/*
 * One step of a change of size.  The partition may have changed since the mount, or since the last
 * step: raw reads and writes stop where it ends now.  Block 0: all of the partition.
 */
static NTSTATUS
RfsdResize (IN PRFSD_VCB Vcb, IN OUT PRFSD_OPTIMIZE Optimize, IN PFILE_OBJECT FileObject, IN BOOLEAN Tool)
{
    GET_LENGTH_INFORMATION  Length = { 0 };
    CC_FILE_SIZES           Sizes;
    ULONG                   Size = sizeof(Length);
    ULONGLONG               Blocks;
    NTSTATUS                Status;

    PAGED_CODE();

    if (Vcb->ShrinkTo && Vcb->ShrinkFile != FileObject) {
        return STATUS_DEVICE_BUSY;
    }
    // BitLocker keeps its places in the partition, and leaves in clear what is written in added room
    if (RfsdIsUnderBitLocker(Vcb) && (!Tool || !RfsdFveAllows(Vcb, (ULONGLONG) Optimize->Block * Vcb->BlockSize))) {
        return STATUS_NOT_SUPPORTED;
    }
    Status = RfsdDiskIoControl(Vcb->TargetDeviceObject, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &Length, &Size);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Blocks = min((ULONGLONG) Length.Length.QuadPart / Vcb->BlockSize, 0xFFFFFFFF);
    if (Blocks % (Vcb->BlockSize * 8) == 1) {
        Blocks--;                                                   // Its bitmap would be alone
    }
    // mkreiserfs and reiserfsck, here and under Linux, count a disk in steps of 64 KiB: a volume that goes
    // further than what they count is refused by them
    Size = 0x10000 / Vcb->BlockSize;
    if (Blocks - Blocks % Size >= Vcb->SuperBlock->s_blocks_count) {
        Blocks -= Blocks % Size;
    }
    if (Optimize->Block > Vcb->SuperBlock->s_blocks_count && Optimize->Block - Optimize->Block % Size >= Vcb->SuperBlock->s_blocks_count) {
        Optimize->Block -= Optimize->Block % Size;
    }
    if (Optimize->Block == 0) {
        Optimize->Block = (ULONG) Blocks;
    }
    if (Blocks < Vcb->SuperBlock->s_blocks_count || Blocks < Optimize->Block) {
        return Blocks < Vcb->SuperBlock->s_blocks_count ? STATUS_FILE_CORRUPT_ERROR : STATUS_DISK_FULL;
    }
    if (Length.Length.QuadPart != Vcb->PartitionInformation.PartitionLength.QuadPart) {
        Vcb->PartitionInformation.PartitionLength = Length.Length;
        Vcb->Header.AllocationSize = Vcb->Header.FileSize = Length.Length;
        Sizes.AllocationSize = Sizes.FileSize = Length.Length;
        Sizes.ValidDataLength.QuadPart = MAXLONGLONG;
        CcSetFileSizes(Vcb->StreamObj, &Sizes);
    }

    Vcb->ShrinkFile = FileObject;
    Status = RfsdResizeStep(Vcb, Optimize);
    if (!Vcb->ShrinkTo) {
        Vcb->ShrinkFile = NULL;
    }
    return Status;
}

/* One step for the program that optimizes the volume: see rfsdopt.h. */
NTSTATUS
RfsdOptimize (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIRP                Irp = IrpContext->Irp;
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PRFSD_VCB           Vcb = (PRFSD_VCB) IrpSp->FileObject->FsContext;
    PRFSD_OPTIMIZE      Optimize = Irp->AssociatedIrp.SystemBuffer;
    PRFSD_TRIM          Trim = NULL;
    BOOLEAN             Resize, Changed = FALSE;
    NTSTATUS            Status;

    PAGED_CODE();

    Irp->IoStatus.Information = 0;

    if (!Vcb || Vcb->Identifier.Type != RFSDVCB || !IrpSp->FileObject->FsContext2 || !Optimize ||
        IrpSp->Parameters.FileSystemControl.InputBufferLength < sizeof(*Optimize) ||
        IrpSp->Parameters.FileSystemControl.OutputBufferLength < sizeof(*Optimize)) {
        Status = STATUS_INVALID_PARAMETER;
        goto complete;
    }

    // What the end of the volume holds may soon be somebody else's: no TRIM may still be on its way there
    Resize = Optimize->Action == RFSD_OPTIMIZE_RESIZE;
    if (Resize) {
        RfsdPauseTrims(Vcb);
    }

    FsRtlEnterFileSystem();
    ExAcquireResourceSharedLite(&Vcb->MainResource, TRUE);

    if (FlagOn(Vcb->Flags, VCB_READ_ONLY | VCB_WRITE_PROTECTED | VCB_VOLUME_LOCKED | VCB_DISMOUNT_PENDING)) {
        Status = STATUS_MEDIA_WRITE_PROTECTED;
    } else if ((Optimize->Action == RFSD_OPTIMIZE_TRIM && !Vcb->CanTrim) ||
               (Optimize->Action == RFSD_OPTIMIZE_DEFRAG && !Vcb->IsHardDisk && !FlagOn(Optimize->Flags, RFSD_OPTIMIZE_ANY_DISK))) {
        Status = STATUS_NOT_SUPPORTED;
    } else if (Optimize->Action < RFSD_OPTIMIZE_ANALYZE || Optimize->Action > RFSD_OPTIMIZE_SMALLEST) {
        Status = STATUS_INVALID_PARAMETER;
    } else {
        RfsdBeginChange(Vcb);
        Optimize->BlockSize = Vcb->BlockSize;
        if (Resize) {
            Status = RfsdResize(Vcb, Optimize, IrpSp->FileObject, FALSE);
            Changed = NT_SUCCESS(Status) && Optimize->Done;
        } else if (Optimize->Action == RFSD_OPTIMIZE_SMALLEST) {
            Status = RfsdSyncVolume(Vcb);
            if (NT_SUCCESS(Status)) {
                Status = RfsdSmallestSize(Vcb, &Optimize->Block);
            }
            Optimize->Left = Vcb->SuperBlock->s_blocks_count;
            Optimize->Done = TRUE;
        } else {
            Status = Optimize->Action == RFSD_OPTIMIZE_TRIM ? RfsdTrimFreeBlocks(Vcb, Optimize, &Trim) : RfsdOptimizeFiles(Vcb, Optimize);
        }
        Status = RfsdEndChange(Vcb, Status);
    }

    ExReleaseResourceLite(&Vcb->MainResource);
    FsRtlExitFileSystem();

    if (Resize) {
        RfsdAllowTrims(Vcb);
        if (Changed) {
            FsRtlNotifyVolumeEvent(Vcb->StreamObj, FSRTL_VOLUME_CHANGE_SIZE);
        }
    }

    // The handle of the program keeps the Vcb
    if (Trim) {
        NTSTATUS TrimStatus = RfsdSendTrim(Vcb, Trim, &Optimize->Trimmed);

        if (NT_SUCCESS(Status)) {
            Status = TrimStatus;
        }
    }

    if (NT_SUCCESS(Status)) {
        Irp->IoStatus.Information = sizeof(*Optimize);
    }

complete:

    RfsdCompleteIrpContext(IrpContext, Status);
    return Status;
}

/* DISK MANAGEMENT **********************************************************/

/*
 * Disk Management and diskpart are served by vds.exe, and to shrink by the service that optimizes
 * disks, defragsvc.  They change the size of NTFS alone, so these two processes, and no other, are
 * told that the volume is NTFS, and get the few answers they need:
 *
 *   to enlarge    the partition grows first, then FSCTL_EXTEND_VOLUME asks us to follow;
 *   to shrink     FSCTL_GET_VOLUME_BITMAP shows how small the volume can be, FSCTL_SHRINK_VOLUME
 *                 makes it smaller, and the partition only shrinks after that.
 *
 * That map is not the one of the disk: it shows everything at the beginning, as it could be.  What
 * they would do with it, moving blocks or sending TRIM, is refused, see RfsdRefuseTool.
 */

/* S-1-5-80-...: NT SERVICE\defragsvc, the same on every PC. */
static const struct {
    UCHAR   Revision, Count, Authority[6];
    ULONG   Sub[6];
} DefragService = { 1, 6, { 0, 0, 0, 0, 0, 5 }, { 80, 654447679, 1163530548, 981569129, 3608673666, 3128964045 } };

/* Is this request from one of these two processes? */
RFSD_SIZE_TOOL
RfsdIsSizeTool (IN PIRP Irp)
{
    PEPROCESS       Process = IoGetRequestorProcess(Irp);
    PCSTR           Name;
    PACCESS_TOKEN   Token;
    PTOKEN_GROUPS   Groups;
    BOOLEAN         Found = FALSE;
    ULONG           i;

    PAGED_CODE();

    if (Irp->RequestorMode != UserMode || !Process) {
        return NotSizeTool;
    }
    Name = (PCSTR) PsGetProcessImageFileName(Process);
    if (_stricmp(Name, "vds.exe") == 0) {       // Anyone can give this name to a program: the token says more
        Token = PsReferencePrimaryToken(Process);
        Found = SeTokenIsAdmin(Token);          // Not a privilege: the service does not enable it
        PsDereferencePrimaryToken(Token);
        return Found ? DiskService : NotSizeTool;
    }
    if (_stricmp(Name, "svchost.exe") != 0) {
        return NotSizeTool;
    }
    Token = PsReferencePrimaryToken(Process);
    if (NT_SUCCESS(SeQueryInformationToken(Token, TokenGroups, (PVOID *) &Groups))) {
        for (i = 0; i < Groups->GroupCount && !Found; i++) {
            Found = RtlEqualSid(Groups->Groups[i].Sid, (PSID) &DefragService);
        }
        ExFreePool(Groups);
    }
    PsDereferencePrimaryToken(Token);
    return Found ? OptimizeService : NotSizeTool;
}

/*
 * Windows makes the partition larger before it asks us to follow: whatever would be refused must be
 * known before.  BitLocker, for one, is suspended by the change of the partition alone.
 */
BOOLEAN
RfsdCanResize (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    return !FlagOn(Vcb->Flags, VCB_READ_ONLY | VCB_WRITE_PROTECTED | VCB_VOLUME_LOCKED | VCB_DISMOUNT_PENDING) &&
           !Vcb->GroupFailed && !Vcb->Damaged && Vcb->SuperBlock->s_fs_state == 0 &&
           !Vcb->ShrinkTo &&
           Vcb->Vpb->RealDevice->DriverObject != RfsdGlobal->DriverObject &&    // Not inside LUKS or LVM
           (!RfsdIsUnderBitLocker(Vcb) || RfsdFveAllows(Vcb, MAXLONGLONG));
}

/*
 * A TRIM sent through the volume by one of these tools would follow the wrong map, and erase files.
 * It is refused even when they are told the right name: they may have read the map just before.
 */
BOOLEAN
RfsdRefuseTool (IN PRFSD_VCB Vcb, IN PIRP Irp)
{
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(Irp);
    ULONGLONG           Blocks;

    PAGED_CODE();

    switch (IrpSp->Parameters.DeviceIoControl.IoControlCode) {

    case IOCTL_STORAGE_MANAGE_DATA_SET_ATTRIBUTES:
        switch (RfsdIsSizeTool(Irp)) {
        case OptimizeService:
            return TRUE;
        case DiskService:
            return !IsFlagOn(Vcb->Flags, VCB_VOLUME_LOCKED);        // Locked: it is formatted
        }
        return FALSE;

    case IOCTL_VOLUME_PREPARE_FOR_SHRINK:
        // Sent between the two halves of FSCTL_SHRINK_VOLUME.  The partition is about to end there:
        // never before the end that was accepted, or that the volume has.
        if (IrpSp->Parameters.DeviceIoControl.InputBufferLength < sizeof(VOLUME_SHRINK_INFO) || !Irp->AssociatedIrp.SystemBuffer) {
            return FALSE;
        }
        Blocks = Vcb->ToolShrinkTo ? Vcb->ToolShrinkTo : Vcb->SuperBlock->s_blocks_count;
        return ((PVOLUME_SHRINK_INFO) Irp->AssociatedIrp.SystemBuffer)->VolumeSize < Blocks * Vcb->BlockSize;
    }
    return FALSE;
}

/* All the steps to a new size, for a program that only waits for the end. */
static NTSTATUS
RfsdResizeToEnd (IN PRFSD_VCB Vcb, IN ULONG Blocks, IN PFILE_OBJECT FileObject)
{
    RFSD_OPTIMIZE   Optimize = { 0 };
    ULONG           Rest = 0;           // Study: time to copy the disk between two steps
    LARGE_INTEGER   Pause;
    NTSTATUS        Status = STATUS_SUCCESS;

    PAGED_CODE();

    Optimize.Block = Blocks;
    { RTL_QUERY_REGISTRY_TABLE T[2] = { 0 }; T[0].Flags = RTL_QUERY_REGISTRY_DIRECT; T[0].Name = L"Repos"; T[0].EntryContext = &Rest;
      RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rfsd\\Parameters", T, NULL, NULL); Pause.QuadPart = -10000LL * min(Rest, 1000); }
    RfsdPauseTrims(Vcb);
    while (NT_SUCCESS(Status) && !Optimize.Done) {
        FsRtlEnterFileSystem();
        ExAcquireResourceSharedLite(&Vcb->MainResource, TRUE);
        if (FlagOn(Vcb->Flags, VCB_READ_ONLY | VCB_WRITE_PROTECTED | VCB_VOLUME_LOCKED | VCB_DISMOUNT_PENDING)) {
            Status = STATUS_MEDIA_WRITE_PROTECTED;
        } else {
            RfsdBeginChange(Vcb);
            Status = RfsdEndChange(Vcb, RfsdResize(Vcb, &Optimize, FileObject, TRUE));
        }
        ExReleaseResourceLite(&Vcb->MainResource);
        FsRtlExitFileSystem();
        if (Rest) {
            KeDelayExecutionThread(KernelMode, FALSE, &Pause);
        }
    }
    RfsdAllowTrims(Vcb);
    if (NT_SUCCESS(Status)) {
        FsRtlNotifyVolumeEvent(Vcb->StreamObj, FSRTL_VOLUME_CHANGE_SIZE);
    }
    return Status;
}

/* How small the volume can be now.  What still waits in memory is written first. */
static NTSTATUS
RfsdAskSmallest (IN PRFSD_VCB Vcb, OUT PULONG Blocks)
{
    NTSTATUS Status = STATUS_MEDIA_WRITE_PROTECTED;

    PAGED_CODE();

    if (Vcb->FveGrowTo) {
        return STATUS_DEVICE_BUSY;
    }
    FsRtlEnterFileSystem();
    ExAcquireResourceSharedLite(&Vcb->MainResource, TRUE);
    if (RfsdCanResize(Vcb)) {
        RfsdBeginChange(Vcb);
        Status = RfsdSyncVolume(Vcb);
        if (NT_SUCCESS(Status)) {
            Status = RfsdSmallestSize(Vcb, Blocks);
        }
        Status = RfsdEndChange(Vcb, Status);
    }
    ExReleaseResourceLite(&Vcb->MainResource);
    FsRtlExitFileSystem();
    return Status;
}

/* FSCTL_GET_VOLUME_BITMAP: the smallest volume, full, then nothing. */
static NTSTATUS
RfsdToolBitmap (IN PRFSD_VCB Vcb, IN PIRP Irp)
{
    PIO_STACK_LOCATION      IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PVOID                   Input = IrpSp->Parameters.FileSystemControl.Type3InputBuffer;
    PVOLUME_BITMAP_BUFFER   Map = Irp->UserBuffer;
    ULONG                   Out = IrpSp->Parameters.FileSystemControl.OutputBufferLength, Smallest;
    ULONG                   Head = FIELD_OFFSET(VOLUME_BITMAP_BUFFER, Buffer), Bytes, i;
    LONGLONG                First, Total = Vcb->SuperBlock->s_blocks_count;
    UCHAR                   Bits;
    NTSTATUS                Status = STATUS_SUCCESS;

    PAGED_CODE();

    // The buffers of this request are addresses of the caller
    if (!Input || !Map || IoGetRequestorProcess(Irp) != PsGetCurrentProcess() ||
        IrpSp->Parameters.FileSystemControl.InputBufferLength < sizeof(STARTING_LCN_INPUT_BUFFER)) {
        return STATUS_INVALID_PARAMETER;
    }
    if (Out <= Head) {
        return STATUS_BUFFER_TOO_SMALL;
    }
    __try {
        ProbeForRead(Input, sizeof(STARTING_LCN_INPUT_BUFFER), sizeof(UCHAR));
        RtlCopyMemory(&First, Input, sizeof(First));
        ProbeForWrite(Map, Out, sizeof(UCHAR));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    if (First < 0 || First >= Total) {
        return STATUS_INVALID_PARAMETER;
    }
    First &= ~7LL;

    // A long map is asked for in parts: the same answer for all of them
    Smallest = Vcb->ToolSmallest;
    if (First == 0 || Smallest == 0) {
        Status = RfsdAskSmallest(Vcb, &Smallest);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        Vcb->ToolSmallest = Smallest;
    }

    Bytes = (ULONG) ((Total - First + 7) / 8);
    if (Bytes > Out - Head) {
        Bytes = Out - Head;
        Status = STATUS_BUFFER_OVERFLOW;                    // The beginning, as NTFS does
    }
    __try {
        Total -= First;
        RtlCopyMemory(&Map->StartingLcn, &First, sizeof(First));
        RtlCopyMemory(&Map->BitmapSize, &Total, sizeof(Total));
        for (i = 0; i < Bytes; i++, First += 8) {
            Bits = First + 8 <= Smallest ? 0xFF : First >= Smallest ? 0 : (UCHAR) ((1 << (Smallest - First)) - 1);
            Map->Buffer[i] = Bits;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    Irp->IoStatus.Information = Head + Bytes;
    return Status;
}

/* FSCTL_GET_NTFS_VOLUME_DATA: the size and the free room.  There is no MFT. */
static NTSTATUS
RfsdToolData (IN PRFSD_VCB Vcb, IN PIRP Irp)
{
    PIO_STACK_LOCATION          IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PNTFS_VOLUME_DATA_BUFFER    Data = Irp->AssociatedIrp.SystemBuffer;

    PAGED_CODE();

    if (!Data || IrpSp->Parameters.FileSystemControl.OutputBufferLength < sizeof(*Data)) {
        return STATUS_BUFFER_TOO_SMALL;
    }
    RtlZeroMemory(Data, sizeof(*Data));
    Data->VolumeSerialNumber.QuadPart = Vcb->Vpb->SerialNumber;
    Data->TotalClusters.QuadPart = Vcb->SuperBlock->s_blocks_count;
    Data->FreeClusters.QuadPart = Vcb->SuperBlock->s_free_blocks_count;
    Data->NumberSectors.QuadPart = Data->TotalClusters.QuadPart * (Vcb->BlockSize / 512);
    Data->BytesPerSector = 512;
    Data->BytesPerCluster = Vcb->BlockSize;
    Data->BytesPerFileRecordSegment = 1024;
    Irp->IoStatus.Information = sizeof(*Data);
    return STATUS_SUCCESS;
}

/* FSCTL_SHRINK_VOLUME: nothing changes before the commit, and all of it is on the disk after. */
static NTSTATUS
RfsdToolShrink (IN PRFSD_VCB Vcb, IN PIRP Irp)
{
    PIO_STACK_LOCATION          IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PSHRINK_VOLUME_INFORMATION  Shrink = Irp->AssociatedIrp.SystemBuffer;
    ULONGLONG                   Blocks;
    ULONG                       Smallest, Wanted;
    NTSTATUS                    Status;

    PAGED_CODE();

    if (!Shrink || IrpSp->Parameters.FileSystemControl.InputBufferLength < sizeof(*Shrink)) {
        return STATUS_INVALID_PARAMETER;
    }
    switch (Shrink->ShrinkRequestType) {

    case ShrinkPrepare:
        Vcb->ToolShrinkTo = 0;
        Blocks = (ULONGLONG) Shrink->NewNumberOfSectors / (Vcb->BlockSize / 512);
        Blocks -= Blocks % (Vcb->BlockSize * 8) == 1;       // Its bitmap would be alone
        if (Shrink->NewNumberOfSectors <= 0 || Blocks == 0 || Blocks >= Vcb->SuperBlock->s_blocks_count) {
            return STATUS_INVALID_PARAMETER;
        }
        Status = RfsdAskSmallest(Vcb, &Smallest);
        if (NT_SUCCESS(Status) && Blocks < Smallest) {
            Status = STATUS_DISK_FULL;
        }
        if (NT_SUCCESS(Status)) {
            Vcb->ToolShrinkTo = (ULONG) Blocks;
        }
        return Status;

    case ShrinkCommit:
        Wanted = InterlockedExchange((LONG *) &Vcb->ToolShrinkTo, 0);
        { RTL_QUERY_REGISTRY_TABLE T[2] = { 0 }; ULONG V = 0; T[0].Flags = RTL_QUERY_REGISTRY_DIRECT; T[0].Name = L"RefuseFin"; T[0].EntryContext = &V;
          RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rfsd\\Parameters", T, NULL, NULL); if (V) return STATUS_IO_DEVICE_ERROR; }
        return Wanted ? RfsdResizeToEnd(Vcb, Wanted, IrpSp->FileObject) : STATUS_INVALID_PARAMETER;

    case ShrinkAbort:
        Vcb->ToolShrinkTo = 0;
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_PARAMETER;
}

/*
 * The room added under BitLocker waits until it is encrypted: Windows is told that the volume has
 * followed, and ReiserFS takes the room a little later.  A power cut before that loses nothing, the
 * volume keeps its size.  Called every second by RfsdCommitThread.
 */
static VOID
RfsdGrowUnderFve (IN PRFSD_VCB Vcb)
{
    ULONG       Blocks = Vcb->FveGrowBlocks;
    ULONGLONG   To = Vcb->FveGrowTo;
    BOOLEAN     Encrypted = FALSE;
    NTSTATUS    Status;

    PAGED_CODE();

    if (!To || (ULONGLONG) Blocks * Vcb->BlockSize > To) {  // Being replaced by a larger one
        return;
    }
    Status = RfsdFveRoomIsEncrypted(Vcb, (ULONGLONG) Vcb->SuperBlock->s_blocks_count * Vcb->BlockSize, To, &Encrypted);
    if ((NT_SUCCESS(Status) && !Encrypted) || RfsdIsMemoryShort(Status) || Status == STATUS_DEVICE_BUSY) {
        return;                                             // Asked again in a second
    }
    if (InterlockedCompareExchange64((LONGLONG *) &Vcb->FveGrowTo, 0, (LONGLONG) To) != (LONGLONG) To) {
        return;                                             // Larger again in the meantime
    }
    if (Encrypted) {
        Status = Blocks > Vcb->SuperBlock->s_blocks_count ? RfsdResizeToEnd(Vcb, Blocks, NULL) : STATUS_SUCCESS;
        if (RfsdIsMemoryShort(Status)) {
            InterlockedCompareExchange64((LONGLONG *) &Vcb->FveGrowTo, (LONGLONG) To, 0);
        }
    }
    EtudeDit("agrandi apres attente", Vcb->SuperBlock->s_blocks_count, Status);
}

/* FSCTL_EXTEND_VOLUME: the partition is larger, and Windows gives the sectors of the volume. */
static NTSTATUS
RfsdToolExtend (IN PRFSD_VCB Vcb, IN PIRP Irp)
{
    PIO_STACK_LOCATION      IrpSp = IoGetCurrentIrpStackLocation(Irp);
    GET_LENGTH_INFORMATION  Length = { 0 };
    ULONG                   Size = sizeof(Length);
    ULONGLONG               Blocks;
    BOOLEAN                 Encrypted;
    ULONG                   Try = 0;
    NTSTATUS                Status;

    PAGED_CODE();

    if (!Irp->AssociatedIrp.SystemBuffer || IrpSp->Parameters.FileSystemControl.InputBufferLength < sizeof(ULONGLONG)) {
        return STATUS_INVALID_PARAMETER;
    }
    Blocks = *(PULONGLONG) Irp->AssociatedIrp.SystemBuffer / (Vcb->BlockSize / 512);
    Blocks -= Blocks % (Vcb->BlockSize * 8) == 1;
    // mkreiserfs and reiserfsck, here and under Linux, count a disk in steps of 64 KiB: a volume that goes
    // further than what they count is refused by them
    if (Blocks - Blocks % (0x10000 / Vcb->BlockSize) >= Vcb->SuperBlock->s_blocks_count) {
        Blocks -= Blocks % (0x10000 / Vcb->BlockSize);
    }
    if (Blocks < Vcb->SuperBlock->s_blocks_count || Blocks > 0xFFFFFFFF) {
        return STATUS_INVALID_PARAMETER;
    }
    if (Vcb->FveCount && Blocks > Vcb->SuperBlock->s_blocks_count) {
        Status = RfsdDiskIoControl(Vcb->TargetDeviceObject, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &Length, &Size);
        if (NT_SUCCESS(Status) && (ULONGLONG) Length.Length.QuadPart < Blocks * Vcb->BlockSize) {
            Status = STATUS_INVALID_PARAMETER;
        }
        if (NT_SUCCESS(Status)) {                           // Writes the known text
            do {                                            // Busy: the volume has just taken the room added before
                Status = RfsdFveRoomIsEncrypted(Vcb, (ULONGLONG) Vcb->SuperBlock->s_blocks_count * Vcb->BlockSize,
                                                (ULONGLONG) Length.Length.QuadPart, &Encrypted);
            } while (Status == STATUS_DEVICE_BUSY && ++Try < 10);
        }
        if (NT_SUCCESS(Status)) {
            Vcb->FveGrowBlocks = (ULONG) Blocks;
            Vcb->FveGrowTurn = 0;
            InterlockedExchange64((LONGLONG *) &Vcb->FveGrowTo, Length.Length.QuadPart);
            if (CommitThread) {
                KeSetEvent(&CommitWake, IO_NO_INCREMENT, FALSE);
            }
        }
        return Status;
    }
    return RfsdResizeToEnd(Vcb, (ULONG) Blocks, IrpSp->FileObject);
}

/*
 * FSCTL_GET_VOLUME_BITMAP, the true one: BitLocker asks for it before it decrypts a volume.  What it is
 * told is free may never be decrypted: the disk must agree, and no damaged volume gets an answer.
 */
#define BITMAP_AT_ONCE  0x1000000                           // Bytes; the rest is asked for as if room was missing

static NTSTATUS
RfsdTrueBitmap (IN PRFSD_VCB Vcb, IN PIRP Irp)
{
    PIO_STACK_LOCATION      IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PVOID                   Input = IrpSp->Parameters.FileSystemControl.Type3InputBuffer;
    PVOLUME_BITMAP_BUFFER   Out = Irp->UserBuffer;
    ULONG                   Length = IrpSp->Parameters.FileSystemControl.OutputBufferLength;
    ULONG                   Head = FIELD_OFFSET(VOLUME_BITMAP_BUFFER, Buffer), Bytes = 0, Done, Part, Skip, Group;
    LONGLONG                First, Total, Left = 0;
    PUCHAR                  Bits = NULL, Map = NULL;
    NTSTATUS                Status = STATUS_SUCCESS;

    PAGED_CODE();

    // The buffers of this request are addresses of the caller
    if (!Input || !Out || IrpSp->Parameters.FileSystemControl.InputBufferLength < sizeof(STARTING_LCN_INPUT_BUFFER) ||
        (Irp->RequestorMode != KernelMode && IoGetRequestorProcess(Irp) != PsGetCurrentProcess())) {
        return STATUS_INVALID_PARAMETER;
    }
    if (Length <= Head) {
        return STATUS_BUFFER_TOO_SMALL;
    }
    __try {
        if (Irp->RequestorMode != KernelMode) {
            ProbeForRead(Input, sizeof(First), sizeof(UCHAR));
            ProbeForWrite(Out, Length, sizeof(UCHAR));
        }
        RtlCopyMemory(&First, Input, sizeof(First));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }

    Map = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    if (!Map) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    FsRtlEnterFileSystem();
    ExAcquireResourceSharedLite(&Vcb->MainResource, TRUE);
    if (FlagOn(Vcb->Flags, VCB_READ_ONLY | VCB_WRITE_PROTECTED | VCB_DISMOUNT_PENDING)) {
        Status = STATUS_MEDIA_WRITE_PROTECTED;
    } else if (Vcb->Damaged || Vcb->GroupFailed || Vcb->SuperBlock->s_fs_state != 0) {
        Status = STATUS_FILE_CORRUPT_ERROR;
    } else {
        RfsdBeginChange(Vcb);
        Total = max(Vcb->SuperBlock->s_blocks_count, (LONGLONG) (Vcb->FveGrowTo / Vcb->BlockSize));     // What was added is free
        if (First < 0 || First >= Total) {
            Status = STATUS_INVALID_PARAMETER;
        } else {
            First &= ~7LL;
            Left = Total - First;
            Bytes = (ULONG) min(min((LONGLONG) (Length - Head), BITMAP_AT_ONCE), (Left + 7) / 8);
            Bits = ExAllocatePoolWithTag(PagedPool, Bytes, RFSD_POOL_TAG);
            // A block freed since the last commit still belongs to a file on the disk
            Status = Bits ? RfsdSyncVolume(Vcb) : STATUS_INSUFFICIENT_RESOURCES;
        }
        for (Done = 0; NT_SUCCESS(Status) && Done < Bytes; Done += Part) {
            Skip = (ULONG) ((First / 8 + Done) % Vcb->BlockSize);
            Group = (ULONG) ((First / 8 + Done) / Vcb->BlockSize);
            Part = min(Bytes - Done, Vcb->BlockSize - Skip);
            if (((ULONGLONG) First + Done * 8ULL) >= Vcb->SuperBlock->s_blocks_count) {
                RtlZeroMemory(Bits + Done, Part);
            } else if (RfsdLoadBlock(Vcb, Group ? Group * Vcb->BlockSize * 8 : SUPER_BLOCK_OFFSET / Vcb->BlockSize + 1, Map)) {
                RtlCopyMemory(Bits + Done, Map + Skip, Part);
            } else {
                Status = STATUS_IO_DEVICE_ERROR;
            }
        }
        // ReiserFS marks as used what follows its last block, in the last bitmap
        if (Vcb->FveGrowTo && NT_SUCCESS(Status)) {
            LONGLONG Bit = max((LONGLONG) Vcb->SuperBlock->s_blocks_count, First) - First;

            for (; Bit < Bytes * 8LL && ((Bit & 7) || (First + Bit) % (Vcb->BlockSize * 8) != 0); Bit++) {
                Bits[Bit / 8] &= (UCHAR) ~(1 << (Bit & 7));
            }
        }
        Status = RfsdEndChange(Vcb, Status);
    }
    ExReleaseResourceLite(&Vcb->MainResource);
    FsRtlExitFileSystem();
    EtudeDit("carte", (ULONG) First, Status);

    if (NT_SUCCESS(Status)) {
        __try {
            RtlCopyMemory(&Out->StartingLcn, &First, sizeof(First));
            RtlCopyMemory(&Out->BitmapSize, &Left, sizeof(Left));
            RtlCopyMemory(Out->Buffer, Bits, Bytes);
            Irp->IoStatus.Information = Head + Bytes;
            Status = Bytes < (Left + 7) / 8 ? STATUS_BUFFER_OVERFLOW : STATUS_SUCCESS;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Status = GetExceptionCode();
        }
    }
    if (Bits) {
        ExFreePool(Bits);
    }
    ExFreePool(Map);
    return Status;
}

/* The requests above, on the volume itself. */
NTSTATUS
RfsdSizeRequest (IN PRFSD_IRP_CONTEXT IrpContext, IN ULONG Code)
{
    PIRP                Irp = IrpContext->Irp;
    PFILE_OBJECT        FileObject = IoGetCurrentIrpStackLocation(Irp)->FileObject;
    PRFSD_VCB           Vcb = (PRFSD_VCB) FileObject->FsContext;
    NTSTATUS            Status;

    PAGED_CODE();

    Irp->IoStatus.Information = 0;

    if (Code == FSCTL_GET_COMPRESSION) {                    // Of a file too: nothing is compressed
        Status = STATUS_INVALID_DEVICE_REQUEST;
        if (IrpContext->DeviceObject != RfsdGlobal->DeviceObject && RfsdIsSizeTool(Irp) && Irp->AssociatedIrp.SystemBuffer &&
            IoGetCurrentIrpStackLocation(Irp)->Parameters.FileSystemControl.OutputBufferLength >= sizeof(USHORT)) {
            *(PUSHORT) Irp->AssociatedIrp.SystemBuffer = COMPRESSION_FORMAT_NONE;
            Irp->IoStatus.Information = sizeof(USHORT);
            Status = STATUS_SUCCESS;
        }
    } else if (IrpContext->DeviceObject == RfsdGlobal->DeviceObject || !Vcb || Vcb->Identifier.Type != RFSDVCB ||
               !FileObject->FsContext2) {
        Status = STATUS_INVALID_DEVICE_REQUEST;
    } else if (!RfsdIsSizeTool(Irp)) {
        Status = STATUS_INVALID_DEVICE_REQUEST;
        if (Code == FSCTL_GET_VOLUME_BITMAP && Vcb->FveCount) {
            Status = Irp->RequestorMode == KernelMode || FileObject->ReadAccess || FileObject->WriteAccess ? RfsdTrueBitmap(Vcb, Irp) : STATUS_ACCESS_DENIED;
        }
    } else if (!RfsdCanResize(Vcb)) {
        Status = STATUS_NOT_SUPPORTED;
    } else if (Code == FSCTL_GET_VOLUME_BITMAP) {
        Status = RfsdToolBitmap(Vcb, Irp);
    } else if (Code == FSCTL_GET_NTFS_VOLUME_DATA) {
        Status = RfsdToolData(Vcb, Irp);
    } else if (!FileObject->ReadAccess && !FileObject->WriteAccess) {       // Only administrators have either
        Status = STATUS_ACCESS_DENIED;
    } else {
        Status = Code == FSCTL_EXTEND_VOLUME ? RfsdToolExtend(Vcb, Irp) : RfsdToolShrink(Vcb, Irp);
    }
    EtudeNote(Irp, "taille", Code, Status);

    RfsdCompleteIrpContext(IrpContext, Status);
    return Status;
}

#endif // RFSD_JOURNAL_WRITE
