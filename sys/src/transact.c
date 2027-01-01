/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             transact.c
 * PURPOSE:          Change the volume through its journal.
 *
 * Called by change.c, which decides when a volume can be changed.
 *
 * Blocks of the tree are never changed directly.  A transaction works on copies in memory:
 * all of it takes place, or nothing.  RfsdCommitTransaction then adds the copies to those of
 * the transactions before it, the group, where every read of a block looks first.
 *
 * RfsdSyncVolume writes the whole group at once, waiting for the disk after each step:
 *
 *   1. the description and the copies, in the journal
 *   2. the commit block: from here on, the changes have taken place
 *
 * RfsdPutInPlace does the rest for several groups together, when the journal is full, when
 * the volume is quiet for a while, or when it stops being written:
 *
 *   3. the copies, in their place
 *   4. the header of the journal, which says that the groups are no longer needed
 *
 * Unplugged before 2, the volume is as the group before left it; after 2, the replay
 * finishes the work.  Until 3, reads look in the memory where the copies are kept.  A block
 * that the journal holds never receives the contents of a file before 4: the replay would
 * destroy them.  File contents are not logged: they are written before step 1, and are
 * therefore on the disk before step 2.  A block that the group frees is not used again
 * before its commit, or the contents that the disk still refers to would be lost.
 *
 * On a disk that can be unplugged, each new name is committed at once, and nobody waits for
 * the disk after step 2: FAT32 does not either.  The next step 1 does.  Until then, nothing
 * that needs this commit is written: neither step 3, nor contents in a block that it frees.
 *
 * On a disk that stays in the computer, the small contents that the cache of Windows writes
 * wait in memory too, until the commit or until there are enough of them: thousands of small
 * files then take a few long writes.  Every read of a block looks there as well.
 *
 * The caller holds Vcb->TreeResource exclusively, or shared if it only reads.
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"

#if RFSD_JOURNAL_WRITE

/* DEFINITIONS **************************************************************/

static PVOID RfsdTakeMemory(IN PRFSD_VCB Vcb, IN ULONG Which, IN SIZE_T Size);
static VOID RfsdGiveBack(IN PRFSD_VCB Vcb, IN ULONG Which, IN PVOID Memory);
static BOOLEAN RfsdWaitForMemory(IN OUT PULONG Try, IN ULONG Tries);
static NTSTATUS RfsdWriteForJournal(IN PRFSD_VCB Vcb, IN ULONG Block, IN ULONG Count, IN PVOID Buffer);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdWaitForMemory)
#pragma alloc_text(PAGE, RfsdTakeMemory)
#pragma alloc_text(PAGE, RfsdGiveBack)
#pragma alloc_text(PAGE, RfsdWriteForJournal)
#pragma alloc_text(PAGE, RfsdWriteBlocks)
#pragma alloc_text(PAGE, RfsdWriteBlock)
#pragma alloc_text(PAGE, RfsdBeginTransaction)
#pragma alloc_text(PAGE, RfsdTransactionRoom)
#pragma alloc_text(PAGE, RfsdTransactionMemory)
#pragma alloc_text(PAGE, RfsdGetBlockToRead)
#pragma alloc_text(PAGE, RfsdGetBlockToChange)
#pragma alloc_text(PAGE, RfsdGetNewBlock)
#pragma alloc_text(PAGE, RfsdForgetBlock)
#pragma alloc_text(PAGE, RfsdGroupBlock)
#pragma alloc_text(PAGE, RfsdFreeGroup)
#pragma alloc_text(PAGE, RfsdSyncVolume)
#pragma alloc_text(PAGE, RfsdSendVolume)
#pragma alloc_text(PAGE, RfsdPutInPlace)
#pragma alloc_text(PAGE, RfsdTrimFreeBlocks)
#pragma alloc_text(PAGE, RfsdIsTrimmed)
#pragma alloc_text(PAGE, RfsdTakeTrimsBack)
#pragma alloc_text(PAGE, RfsdPauseTrims)
#pragma alloc_text(PAGE, RfsdAllowTrims)
#pragma alloc_text(PAGE, RfsdNextTrim)
#pragma alloc_text(PAGE, RfsdSendTrim)
#pragma alloc_text(PAGE, RfsdCommitStep)
#pragma alloc_text(PAGE, RfsdEndTransaction)
#pragma alloc_text(PAGE, RfsdCommitTransaction)
#pragma alloc_text(PAGE, RfsdStartWriting)
#pragma alloc_text(PAGE, RfsdStopWriting)
#endif

#define RFSD_COMMIT_PART    (64 * 1024)     // Written at once
#define RFSD_GATHER         (1024 * 1024)   // Contents that wait together
#define RFSD_GATHER_PART    (64 * 1024)     // Longer ones do not wait
#define GATHER_PATIENCE     300000000       // Thirty seconds: a cable put back, a disk that wakes up
#define RFSD_NEEDS_CHECK    1               // FS_ERROR of reiserfsprogs: "set by the kernel when fsck is wanted"
#define RFSD_SHORT_SLEEP    10000000        // One second: no other system can start and stop
#ifndef RFSD_FEW_BLOCKS                     // The tests choose it
#define RFSD_FEW_BLOCKS     4096            // More than one transaction can take
#endif

/* FUNCTIONS ****************************************************************/

/* Buffer receives the whole block of the journal header. */
static NTSTATUS
RfsdReadHeader (IN PRFSD_VCB Vcb, OUT PVOID Buffer)
{
    ULONG Block = Vcb->SuperBlock->s_journal.jp_journal_1st_block + Vcb->SuperBlock->s_journal.jp_journal_size;

    PAGED_CODE();

    return RfsdReadDisk(Vcb, (ULONGLONG) Block * Vcb->BlockSize, Vcb->BlockSize, Buffer, TRUE);
}

/* The disk now holds this header, and this super block if there is one. */
static VOID
RfsdRememberDisk (IN PRFSD_VCB Vcb, IN PRFSD_JOURNAL_HEADER Header, IN PVOID SuperBlock OPTIONAL)
{
    PAGED_CODE();

    *Vcb->DiskHeader = *Header;
    if (SuperBlock) {
        RtlCopyMemory(Vcb->DiskSuper, SuperBlock, SUPER_BLOCK_SIZE);
        Vcb->DiskKnown = TRUE;
    }
}

/*
 * Without new memory, what the mount has put aside is used.  The caller holds Vcb->TreeResource
 * exclusively, and each of these has one use at a time.
 */
enum { SpareCompare, SpareDescription, SparePart, SpareCount };

static PVOID
RfsdTakeMemory (IN PRFSD_VCB Vcb, IN ULONG Which, IN SIZE_T Size)
{
    PVOID Memory = ExAllocatePoolWithTag(PagedPool, Size, RFSD_POOL_TAG);

    PAGED_CODE();

    return Memory ? Memory : Vcb->Spare[Which];
}

static VOID
RfsdGiveBack (IN PRFSD_VCB Vcb, IN ULONG Which, IN PVOID Memory)
{
    PAGED_CODE();

    if (Memory && Memory != Vcb->Spare[Which]) {
        ExFreePool(Memory);
    }
}

/*
 * Is the disk as we left it?  Mounting a volume for writing always changes the journal header or the super
 * block, so both must be the same.  A copy made since they were written lacks the last transaction that only
 * the journal has.  Otherwise nothing more is written until the next mount.
 * Windows may be asking what the disk is now: these reads pass anyway.
 */
static NTSTATUS
RfsdCompareDisk (IN PRFSD_VCB Vcb)
{
    PRFSD_JOURNAL_COMMIT    Commit;
    PUCHAR                  Buffer;
    BOOLEAN                 Same;
    NTSTATUS                Status;

    PAGED_CODE();

    Buffer = RfsdTakeMemory(Vcb, SpareCompare, Vcb->BlockSize);
    if (!Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Status = RfsdReadHeader(Vcb, Buffer);
    Same = NT_SUCCESS(Status) && RtlEqualMemory(Buffer, Vcb->DiskHeader, sizeof(RFSD_JOURNAL_HEADER));
    if (NT_SUCCESS(Status)) {
        Status = RfsdReadDisk(Vcb, (ULONGLONG) (SUPER_BLOCK_OFFSET / Vcb->BlockSize) * Vcb->BlockSize, Vcb->BlockSize, Buffer, TRUE);
        Same = Same && NT_SUCCESS(Status) &&
               RtlEqualMemory(Buffer + SUPER_BLOCK_OFFSET % Vcb->BlockSize, Vcb->DiskSuper, SUPER_BLOCK_SIZE);
    }
    if (NT_SUCCESS(Status) && Vcb->LoggedCount > 0) {
        Status = RfsdReadDisk(Vcb, (ULONGLONG) Vcb->LastCommit * Vcb->BlockSize, Vcb->BlockSize, Buffer, TRUE);
        Commit = (PRFSD_JOURNAL_COMMIT) Buffer;
        Same = Same && NT_SUCCESS(Status) && Commit->TransactionId == Vcb->JournalTransaction - 1 && Commit->Length == Vcb->LastCommitLength;
    }
    RfsdGiveBack(Vcb, SpareCompare, Buffer);

    if (NT_SUCCESS(Status) && !Same) {
        Vcb->GroupFailed = TRUE;
        Vcb->JournalReady = FALSE;
        Status = STATUS_IO_DEVICE_ERROR;
    }
    return Status;
}

/*
 * While the PC hibernates, another system can start and change the volume, and another card can take the place
 * of this one.  What is in memory is then out of date, and writing it would destroy the volume.
 */
static NTSTATUS
RfsdCheckDisk (IN PRFSD_VCB Vcb)
{
    LONGLONG    Sleep;
    ULONG       ChangeCount;
    NTSTATUS    Status;

    PAGED_CODE();

    if (Vcb->GroupFailed) {
        return STATUS_IO_DEVICE_ERROR;
    }
    Status = RfsdAskMedia(Vcb, &ChangeCount);
    if (!NT_SUCCESS(Status)) {
        return Status;                  // Nothing has changed: this card may come back
    }
    Sleep = RfsdSleepTime();
    if (ChangeCount == Vcb->ChangeCount && (!Vcb->DiskKnown || Sleep - Vcb->DiskSleep < RFSD_SHORT_SLEEP)) {
        return STATUS_SUCCESS;
    }
    if (!Vcb->DiskKnown) {
        return STATUS_WRONG_VOLUME;
    }
    Status = RfsdCompareDisk(Vcb);
    if (NT_SUCCESS(Status)) {
        Vcb->DiskSleep = Sleep;
        Vcb->ChangeCount = ChangeCount;
    }
    return Status;
}

/* Windows asks whether the volume is still the one that is mounted.  The caller holds Vcb->MainResource exclusively. */
NTSTATUS
RfsdIsSameDisk (IN PRFSD_VCB Vcb)
{
    NTSTATUS Status;

    PAGED_CODE();

    ExAcquireResourceExclusiveLite(&Vcb->TreeResource, TRUE);
    Status = Vcb->JournalReady && Vcb->DiskKnown ? RfsdCompareDisk(Vcb) : STATUS_WRONG_VOLUME;
    ExReleaseResourceLite(&Vcb->TreeResource);
    return Status;
}

/*
 * Each exchange with the disk needs a little memory.  In the middle of a commit, a short wait is better
 * than to give up: one second at most, as other programs can wait for this volume.
 */
#define MEMORY_TRIES    20
#define MEMORY_LAST     200             // When the volume closes: nobody will try again later

static BOOLEAN
RfsdWaitForMemory (IN OUT PULONG Try, IN ULONG Tries)
{
    LARGE_INTEGER Delay;

    PAGED_CODE();

    if (++*Try > Tries) {
        return FALSE;
    }
    Delay.QuadPart = -50 * 1000 * 10;
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    return TRUE;
}

/* Returns once everything written so far is on the disk, and not only in its cache. */
NTSTATUS
RfsdWaitForDisk (IN PRFSD_VCB Vcb)
{
    ULONG       Try = 0;
    NTSTATUS    Status;

    PAGED_CODE();

    while ((Status = RfsdFlushDisk(Vcb)) == STATUS_INSUFFICIENT_RESOURCES && RfsdWaitForMemory(&Try, MEMORY_TRIES));
    if (NT_SUCCESS(Status)) {
        Vcb->DataWritten = FALSE;
        Vcb->CommitSent = FALSE;
        Vcb->FreedSent = FALSE;
    } else if (Status != STATUS_INSUFFICIENT_RESOURCES) {

        // The disk may have dropped what its cache held, and succeed next time: nobody would know
        Vcb->JournalReady = FALSE;
        Vcb->GroupFailed = TRUE;
    }
    return Status;
}

/* Every write of a mounted volume comes here. */
NTSTATUS
RfsdWriteAnywhere (IN PRFSD_VCB Vcb, IN ULONG Block, IN ULONG Count, IN PVOID Buffer)
{
    NTSTATUS Status;

    PAGED_CODE();

    Status = RfsdCheckDisk(Vcb);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Vcb->DataWritten = TRUE;
    return RfsdWriteDisk(Vcb, (ULONGLONG) Block * Vcb->BlockSize, Count * Vcb->BlockSize, Buffer);
}

static NTSTATUS
RfsdWriteForJournal (IN PRFSD_VCB Vcb, IN ULONG Block, IN ULONG Count, IN PVOID Buffer)
{
    ULONG       Try = 0;
    NTSTATUS    Status;

    PAGED_CODE();

    while ((Status = RfsdWriteAnywhere(Vcb, Block, Count, Buffer)) == STATUS_INSUFFICIENT_RESOURCES && RfsdWaitForMemory(&Try, MEMORY_TRIES));
    return Status;
}

static PUCHAR
RfsdFindGathered (IN PRFSD_VCB Vcb, IN ULONG Block)
{
    ULONG i;

    PAGED_CODE();

    for (i = 0; i < Vcb->GatherCount; i++) {
        if (Vcb->GatherBlock[i] == Block) {
            return Vcb->Gather + (SIZE_T) i * Vcb->BlockSize;
        }
    }
    return NULL;
}

/*
 * Writes the contents that wait.  Windows believes that they are on the disk, and the changes that
 * refer to them are in the group: if the disk refuses them, none of these may be committed.  Nothing has begun in
 * the journal yet: all of it stays in memory and is tried again, for a while.
 */
static NTSTATUS
RfsdWriteGathered (IN PRFSD_VCB Vcb)
{
    ULONG       i, Run;
    NTSTATUS    Status;

    PAGED_CODE();

    if (Vcb->GatherCount == 0) {
        return STATUS_SUCCESS;
    }
    if (!Vcb->JournalReady) {
        return STATUS_MEDIA_WRITE_PROTECTED;
    }
    Status = RfsdCheckDisk(Vcb);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    for (i = 0; NT_SUCCESS(Status) && i < Vcb->GatherCount; i += Run) {
        for (Run = 1; i + Run < Vcb->GatherCount && Vcb->GatherBlock[i + Run] == Vcb->GatherBlock[i] + Run; Run++);
        Status = RfsdWriteAnywhere(Vcb, Vcb->GatherBlock[i], Run, Vcb->Gather + (SIZE_T) i * Vcb->BlockSize);
    }
    if (NT_SUCCESS(Status)) {
        Vcb->GatherCount = 0;
        Vcb->GatherRefused = 0;
    } else if (Status != STATUS_INSUFFICIENT_RESOURCES) {       // Otherwise nothing is lost, and this can be called again
        LONGLONG Now = (LONGLONG) KeQueryInterruptTime();

        if (!Vcb->GatherRefused) {
            Vcb->GatherRefused = Now;
        }
        if (Vcb->GroupFailed || Now - Vcb->GatherRefused >= GATHER_PATIENCE) {
            Vcb->JournalReady = FALSE;
            Vcb->GroupFailed = TRUE;
        }
    }
    return Status;
}

/* Contents of files, and the tail that moves to a block. */
NTSTATUS
RfsdWriteBlocks (IN PRFSD_VCB Vcb, IN ULONG Block, IN ULONG Count, IN PVOID Buffer)
{
    NTSTATUS    Status;
    ULONG       i;

    PAGED_CODE();

    // It may be a block that the last commit frees: a cut would give it back to its file
    if (Vcb->FreedSent) {
        Status = RfsdWaitForDisk(Vcb);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
    }

    // It was a block of the tree a short while ago: the journal must forget it first
    for (i = 0; i < Vcb->LoggedCount; i++) {
        if (Vcb->Logged[i].Block >= Block && Vcb->Logged[i].Block - Block < Count) {
            Status = RfsdPutInPlace(Vcb);
            if (!NT_SUCCESS(Status)) {
                return Status;
            }
            break;
        }
    }

    if (Vcb->Gather && Vcb->MayGather && Count * Vcb->BlockSize <= RFSD_GATHER_PART) {
        for (i = 0; i < Count; i++) {
            PUCHAR Place = RfsdFindGathered(Vcb, Block + i);

            if (!Place) {
                if (Vcb->GatherCount >= RFSD_GATHER / Vcb->BlockSize) {
                    Status = RfsdWriteGathered(Vcb);
                    if (!NT_SUCCESS(Status)) {
                        return Status;
                    }
                }
                Vcb->GatherBlock[Vcb->GatherCount] = Block + i;
                Place = Vcb->Gather + (SIZE_T) Vcb->GatherCount++ * Vcb->BlockSize;
            }
            RtlCopyMemory(Place, (PUCHAR) Buffer + (SIZE_T) i * Vcb->BlockSize, Vcb->BlockSize);
        }
        Vcb->DataWritten = TRUE;
        return STATUS_SUCCESS;
    }

    // What waits for the same place is older
    for (i = 0; i < Vcb->GatherCount; i++) {
        if (Vcb->GatherBlock[i] >= Block && Vcb->GatherBlock[i] - Block < Count) {
            Status = RfsdWriteGathered(Vcb);
            if (!NT_SUCCESS(Status)) {
                return Status;
            }
            break;
        }
    }
    return RfsdWriteAnywhere(Vcb, Block, Count, Buffer);
}

NTSTATUS
RfsdWriteBlock (IN PRFSD_VCB Vcb, IN ULONG Block, IN PVOID Buffer)
{
    PAGED_CODE();

    return RfsdWriteBlocks(Vcb, Block, 1, Buffer);
}

/* Every write done so far is safe on the disk when this returns.  Nothing before Offset will
   be replayed any more once the disk is flushed again: only then can that part of the journal
   be written again.  Buffer is a work area of one block. */
static NTSTATUS
RfsdWriteJournalHeader (IN PRFSD_VCB Vcb, IN ULONG LastTransaction, IN ULONG Offset, IN PVOID Buffer)
{
    ULONG                   Block = Vcb->SuperBlock->s_journal.jp_journal_1st_block +
                                    Vcb->SuperBlock->s_journal.jp_journal_size;
    PRFSD_JOURNAL_HEADER    Header = Buffer;
    NTSTATUS                Status;

    Status = RfsdReadHeader(Vcb, Buffer);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    Header->LastFlushedTransaction = LastTransaction;
    Header->FirstUnflushedOffset = Offset;
    Header->MountId = Vcb->JournalMountId;

    Status = RfsdWaitForDisk(Vcb);
    if (NT_SUCCESS(Status)) {
        Status = RfsdWriteForJournal(Vcb, Block, 1, Buffer);
    }
    return Status;
}

static ULONG
RfsdTransactionLimit (IN PRFSD_VCB Vcb)
{
    PRFSD_SUPER_BLOCK   Sb = Vcb->SuperBlock;
    ULONG               Limit = min(RFSD_TRANSACTION_MAX, (ULONG) JOURNAL_TRANS_HALF(Vcb->BlockSize));

    return min(Limit, min(Sb->s_journal.jp_journal_trans_max, Sb->s_journal.jp_journal_size - 2));
}

/* How many blocks a transaction may still touch. */
ULONG
RfsdTransactionRoom (IN PRFSD_TRANSACTION Transaction)
{
    ULONG Limit = RfsdTransactionLimit(Transaction->Vcb);

    PAGED_CODE();

    return Limit > Transaction->Count ? Limit - Transaction->Count : 0;
}

NTSTATUS
RfsdBeginTransaction (IN PRFSD_VCB Vcb, OUT PRFSD_TRANSACTION Transaction)
{
    NTSTATUS Status;

    PAGED_CODE();

    RtlZeroMemory(Transaction, sizeof(*Transaction));
    Transaction->Vcb = Vcb;
    if (!Vcb->JournalReady) {
        return STATUS_MEDIA_WRITE_PROTECTED;
    }
    Status = RfsdCheckDisk(Vcb);        // Now, while the program can still be told
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Transaction->Entry = ExAllocatePoolWithTag(PagedPool, RFSD_TRANSACTION_MAX * sizeof(RFSD_TRANSACTION_BLOCK), RFSD_POOL_TAG);
    return Transaction->Entry ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

/* Memory that lasts until the end of the transaction. */
PVOID
RfsdTransactionMemory (IN OUT PRFSD_TRANSACTION Transaction, IN SIZE_T Size)
{
    PRFSD_TRANSACTION_MEMORY Memory;

    PAGED_CODE();

    Memory = ExAllocatePoolWithTag(PagedPool, sizeof(*Memory) + Size, RFSD_POOL_TAG);
    if (!Memory) {
        return NULL;
    }
    Memory->Next = Transaction->Memory;
    Transaction->Memory = Memory;
    return Memory + 1;
}

static PRFSD_TRANSACTION_BLOCK RfsdFindInGroup(IN PRFSD_VCB Vcb, IN ULONG Block);

/*
 * The block as this transaction sees it, with its own changes.  With New, the block has
 * just been allocated: it is not read, and starts as zeros.
 */
static NTSTATUS
RfsdFindBlock (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block, IN BOOLEAN New, OUT PRFSD_TRANSACTION_BLOCK *Entry)
{
    PRFSD_VCB               Vcb = Transaction->Vcb;
    ULONG                   First = Vcb->SuperBlock->s_journal.jp_journal_1st_block;
    PRFSD_TRANSACTION_BLOCK Found;
    ULONG                   i;

    for (i = 0; i < Transaction->Count; i++) {
        if (Transaction->Entry[i].Block == Block) {
            *Entry = &Transaction->Entry[i];
            if (New) {
                RtlZeroMemory((*Entry)->Buffer, Vcb->BlockSize);
                (*Entry)->Checked = FALSE;
                (*Entry)->Forgotten = FALSE;
            }
            return STATUS_SUCCESS;
        }
    }

    if (Block >= Vcb->SuperBlock->s_blocks_count ||
        (Block >= First && Block <= First + Vcb->SuperBlock->s_journal.jp_journal_size)) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    if (RfsdTransactionRoom(Transaction) == 0) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Found = &Transaction->Entry[Transaction->Count];
    RtlZeroMemory(Found, sizeof(*Found));
    Found->Block = Block;
    Found->Buffer = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    if (!Found->Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (New) {
        RtlZeroMemory(Found->Buffer, Vcb->BlockSize);
    } else if (!RfsdLoadBlock(Vcb, Block, Found->Buffer)) {
        ExFreePool(Found->Buffer);
        return STATUS_IO_DEVICE_ERROR;
    } else {
        PRFSD_TRANSACTION_BLOCK Before = RfsdFindInGroup(Vcb, Block);

        if (Before && Before->Released) {
            Found->Released = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
            if (!Found->Released) {
                ExFreePool(Found->Buffer);
                return STATUS_INSUFFICIENT_RESOURCES;
            }
            RtlCopyMemory(Found->Released, Before->Released, Vcb->BlockSize);
        }
    }

    Transaction->Count++;
    *Entry = Found;
    return STATUS_SUCCESS;
}

NTSTATUS
RfsdGetBlockToRead (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block, OUT PRFSD_TRANSACTION_BLOCK *Entry)
{
    PAGED_CODE();

    return RfsdFindBlock(Transaction, Block, FALSE, Entry);
}

/* The copy of a block that the transaction may change. */
NTSTATUS
RfsdGetBlockToChange (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block, OUT PUCHAR *Buffer)
{
    PRFSD_TRANSACTION_BLOCK Entry;
    NTSTATUS                Status;

    PAGED_CODE();

    Status = RfsdFindBlock(Transaction, Block, FALSE, &Entry);
    if (!NT_SUCCESS(Status)) {
        *Buffer = NULL;
        return Status;
    }
    Entry->Dirty = TRUE;
    *Buffer = Entry->Buffer;
    return STATUS_SUCCESS;
}

/* A block just allocated for the tree. */
NTSTATUS
RfsdGetNewBlock (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block, OUT PUCHAR *Buffer)
{
    PRFSD_TRANSACTION_BLOCK Entry;
    NTSTATUS                Status;

    PAGED_CODE();

    Status = RfsdFindBlock(Transaction, Block, TRUE, &Entry);
    if (!NT_SUCCESS(Status)) {
        *Buffer = NULL;
        return Status;
    }
    Entry->Dirty = TRUE;
    *Buffer = Entry->Buffer;
    return STATUS_SUCCESS;
}

/* A block of the tree is no longer used: its last contents need not be written. */
VOID
RfsdForgetBlock (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block)
{
    ULONG i;

    PAGED_CODE();

    for (i = 0; i < Transaction->Count; i++) {
        if (Transaction->Entry[i].Block == Block) {
            Transaction->Entry[i].Dirty = FALSE;
            Transaction->Entry[i].Forgotten = TRUE;
        }
    }
}

/* Frees the copies.  Without RfsdCommitTransaction before, nothing has changed. */
VOID
RfsdEndTransaction (IN OUT PRFSD_TRANSACTION Transaction)
{
    PRFSD_TRANSACTION_MEMORY    Memory;
    ULONG                       i;

    PAGED_CODE();

    for (i = 0; i < Transaction->Count; i++) {
        ExFreePool(Transaction->Entry[i].Buffer);
        if (Transaction->Entry[i].Released) {
            ExFreePool(Transaction->Entry[i].Released);
        }
    }
    while ((Memory = Transaction->Memory) != NULL) {
        Transaction->Memory = Memory->Next;
        ExFreePool(Memory);
    }
    if (Transaction->Entry) {
        ExFreePool(Transaction->Entry);
        Transaction->Entry = NULL;
    }
    Transaction->Count = 0;
}

/* What was done so far takes place, and an empty transaction goes on. */
NTSTATUS
RfsdCommitStep (IN OUT PRFSD_TRANSACTION Transaction)
{
    PRFSD_VCB   Vcb = Transaction->Vcb;
    NTSTATUS    Status;

    PAGED_CODE();

    Status = RfsdCommitTransaction(Transaction);
    RfsdEndTransaction(Transaction);
    return NT_SUCCESS(Status) ? RfsdBeginTransaction(Vcb, Transaction) : Status;
}

/* GROUP ********************************************************************/

static PRFSD_TRANSACTION_BLOCK
RfsdFindInGroup (IN PRFSD_VCB Vcb, IN ULONG Block)
{
    ULONG i;

    PAGED_CODE();

    for (i = 0; i < Vcb->GroupCount; i++) {
        if (Vcb->Group[i].Block == Block) {
            return &Vcb->Group[i];
        }
    }
    return NULL;
}

static PRFSD_TRANSACTION_BLOCK
RfsdFindLogged (IN PRFSD_VCB Vcb, IN ULONG Block)
{
    ULONG i;

    PAGED_CODE();

    for (i = 0; i < Vcb->LoggedCount; i++) {
        if (Vcb->Logged[i].Block == Block) {
            return &Vcb->Logged[i];
        }
    }
    return NULL;
}

/* The block as the last changes left it, or NULL if the disk has it.  Not to be kept. */
PUCHAR
RfsdGroupBlock (IN PRFSD_VCB Vcb, IN ULONG Block)
{
    PRFSD_TRANSACTION_BLOCK Entry;

    PAGED_CODE();

    Entry = RfsdFindInGroup(Vcb, Block);
    if (!Entry) {
        Entry = RfsdFindLogged(Vcb, Block);
    }
    return Entry ? Entry->Buffer : RfsdFindGathered(Vcb, Block);
}

static VOID
RfsdEmptyGroup (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    while (Vcb->GroupCount > 0) {
        PRFSD_TRANSACTION_BLOCK Entry = &Vcb->Group[--Vcb->GroupCount];

        ExFreePool(Entry->Buffer);
        if (Entry->Released) {
            ExFreePool(Entry->Released);
        }
    }
    Vcb->GroupReleased = 0;
    Vcb->GroupCut = FALSE;
}

static FAST_MUTEX TrimMutex;            // See RfsdTrimGroup

static VOID RfsdForgetTrims(IN PRFSD_VCB Vcb, IN BOOLEAN Sent);

VOID
RfsdFreeGroup (IN PRFSD_VCB Vcb)
{
    ULONG i;

    PAGED_CODE();

    RfsdEmptyGroup(Vcb);
    if (Vcb->Group) {
        ExFreePool(Vcb->Group);
        Vcb->Group = NULL;
    }
    while (Vcb->LoggedCount > 0) {
        ExFreePool(Vcb->Logged[--Vcb->LoggedCount].Buffer);
    }
    if (Vcb->Logged) {
        ExFreePool(Vcb->Logged);
        Vcb->Logged = NULL;
    }
    Vcb->LoggedLength = 0;
    if (Vcb->Gather) {
        ExFreePool(Vcb->Gather);
        Vcb->Gather = NULL;
    }
    Vcb->GatherCount = 0;
    Vcb->GatherRefused = 0;
    ExAcquireFastMutex(&TrimMutex);
    RfsdForgetTrims(Vcb, TRUE);         // Nobody is sending any more: see RfsdPauseTrims
    ExReleaseFastMutex(&TrimMutex);
    for (i = 0; i < SpareCount; i++) {
        if (Vcb->Spare[i]) {
            ExFreePool(Vcb->Spare[i]);
            Vcb->Spare[i] = NULL;
        }
    }
    RfsdFreeReserve(Vcb);
    if (Vcb->DiskHeader) {
        ExFreePool(Vcb->DiskHeader);
        Vcb->DiskHeader = NULL;
    }
    if (Vcb->DiskSuper) {
        ExFreePool(Vcb->DiskSuper);
        Vcb->DiskSuper = NULL;
    }
    Vcb->DiskKnown = FALSE;
    Vcb->GroupFailed = FALSE;
    Vcb->DataWritten = FALSE;
    Vcb->CommitSent = FALSE;
    Vcb->FreedSent = FALSE;
}

#define RFSD_TRIM_RUNS      256             // Told at once to the disk
#define RFSD_TRIM_DELAY     (-2 * 10 * 1000 * 1000)     // 2 seconds

/*
 * Tells the disk about the blocks whose bit is set in Bits, from From on.  Returns the bit
 * after the last one told, or Count at the end.
 */
static NTSTATUS
RfsdTrimBits (IN PRFSD_VCB Vcb, IN ULONG Base, IN PUCHAR Bits, IN ULONG From, IN ULONG Count, OUT PULONG Next, IN OUT PULONGLONG Told)
{
    PRFSD_RUN   Runs;
    ULONG       Used = 0, Bit;
    NTSTATUS    Status = STATUS_SUCCESS;

    PAGED_CODE();

    Runs = ExAllocatePoolWithTag(PagedPool, RFSD_TRIM_RUNS * sizeof(RFSD_RUN), RFSD_POOL_TAG);
    if (!Runs) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (Bit = From; Bit < Count; Bit++) {
        if (!(Bits[Bit / 8] & (1 << (Bit % 8)))) {
            continue;
        }
        if (Used > 0 && Runs[Used - 1].Block + Runs[Used - 1].Count == Base + Bit) {
            Runs[Used - 1].Count++;
        } else if (Used == RFSD_TRIM_RUNS) {
            break;
        } else {
            Runs[Used].Block = Base + Bit;
            Runs[Used++].Count = 1;
        }
    }
    if (Used > 0) {
        Status = RfsdTrimDisk(Vcb, Runs, Used);
    }
    while (NT_SUCCESS(Status) && Used-- > 0) {
        *Told += Runs[Used].Count;
    }
    ExFreePool(Runs);
    *Next = Bit;
    return Status;
}

/*
 * What is free, but not to be used yet: the disk is being told so, or will be.
 *
 * No lock is held while the disk answers.  BitLocker keeps a TRIM until it has finished with its
 * own files, which are on this volume: whoever kept a lock meanwhile would block it for ever.  So
 * the blocks are reserved until the answer, and nobody can put anything in them.
 *
 * A TRIM is only advice: when room is short or the volume is being locked, those that have not
 * been sent are forgotten, and the next complete one will do it.
 *
 * TrimMutex protects the lists and the fields Trim* of every Vcb.  It is not in the Vcb, so that
 * the last one to leave does not touch a Vcb that is already freed.  Nothing is taken after it.
 */
struct _RFSD_TRIM {
    PRFSD_TRIM  Next;
    ULONG       Base;               // The block of the first bit
    ULONG       Count;              // Bits that are set
    BOOLEAN     Sent;               // Somebody is telling the disk
    LONGLONG    Sleep;              // Older than the last sleep: another system may have used the disk
    PUCHAR      Bits;
};

VOID
RfsdInitializeTrims (VOID)
{
    ExInitializeFastMutex(&TrimMutex);
}

static PRFSD_TRIM
RfsdNewTrim (IN PRFSD_VCB Vcb, IN ULONG Base, IN PUCHAR Bits)
{
    PRFSD_TRIM  Trim;
    ULONG       i;

    PAGED_CODE();

    Trim = ExAllocatePoolWithTag(PagedPool, sizeof(RFSD_TRIM), RFSD_POOL_TAG);
    if (Trim) {
        RtlZeroMemory(Trim, sizeof(*Trim));
        Trim->Base = Base;
        Trim->Bits = Bits;
        Trim->Sleep = RfsdSleepTime();
        for (i = 0; i < Vcb->BlockSize * 8; i++) {
            Trim->Count += (Bits[i / 8] >> (i % 8)) & 1;
        }
    }
    return Trim;
}

/* The caller holds TrimMutex. */
static VOID
RfsdForgetTrims (IN PRFSD_VCB Vcb, IN BOOLEAN Sent)
{
    PRFSD_TRIM  *Link = &Vcb->Trims, Trim;

    while ((Trim = *Link) != NULL) {
        if (Trim->Sent && !Sent) {
            Link = &Trim->Next;
            continue;
        }
        *Link = Trim->Next;
        Vcb->TrimBlocks -= Trim->Count;
        ExFreePool(Trim->Bits);
        ExFreePool(Trim);
    }
}

/* The caller holds TrimMutex, and does not touch the Vcb any more: it may be freed next. */
static VOID
RfsdTrimsAnswered (IN PRFSD_VCB Vcb)
{
    PRFSD_TRIM Trim;

    for (Trim = Vcb->Trims; Trim; Trim = Trim->Next) {
        if (Trim->Sent) {
            return;
        }
    }
    if (!Vcb->TrimWorker) {
        KeSetEvent(&Vcb->TrimIdle, IO_NO_INCREMENT, FALSE);
    }
}

/* How many blocks can be reserved: files that wait in the cache count on the others. */
static ULONG
RfsdTrimRoom (IN PRFSD_VCB Vcb)
{
    ULONGLONG Used = RFSD_AHEAD_ROOM(Vcb, Vcb->AheadBlocks) + Vcb->TrimBlocks + Vcb->ShrinkLost + RFSD_FEW_BLOCKS;

    return Vcb->SuperBlock->s_free_blocks_count > Used ? (ULONG) (Vcb->SuperBlock->s_free_blocks_count - Used) : 0;
}

/* Reserves the blocks, unless room is short or the volume is being locked. */
static BOOLEAN
RfsdReserveTrim (IN PRFSD_VCB Vcb, IN PRFSD_TRIM Trim)
{
    BOOLEAN Reserved = FALSE;

    PAGED_CODE();

    ExAcquireFastMutex(&Vcb->AheadMutex);
    ExAcquireFastMutex(&TrimMutex);
    if (RfsdTrimRoom(Vcb) < Trim->Count) {
        RfsdForgetTrims(Vcb, FALSE);
    }
    if (Vcb->TrimPaused == 0 && RfsdTrimRoom(Vcb) >= Trim->Count) {
        Trim->Next = Vcb->Trims;
        Vcb->Trims = Trim;
        Vcb->TrimBlocks += Trim->Count;
        if (Trim->Sent) {
            KeClearEvent(&Vcb->TrimIdle);
        }
        Reserved = TRUE;
    }
    ExReleaseFastMutex(&TrimMutex);
    ExReleaseFastMutex(&Vcb->AheadMutex);
    return Reserved;
}

/* Is this free block reserved?  The caller holds Vcb->TreeResource exclusively. */
BOOLEAN
RfsdIsTrimmed (IN PRFSD_VCB Vcb, IN ULONG Block)
{
    ULONG       Bits = Vcb->BlockSize * 8;
    PRFSD_TRIM  Trim;

    PAGED_CODE();

    if (!Vcb->Trims) {
        return FALSE;
    }
    ExAcquireFastMutex(&TrimMutex);
    for (Trim = Vcb->Trims; Trim; Trim = Trim->Next) {
        if (Trim->Base == Block - Block % Bits && (Trim->Bits[Block % Bits / 8] & (1 << (Block % 8)))) {
            break;
        }
    }
    ExReleaseFastMutex(&TrimMutex);
    return Trim != NULL;
}

/*
 * Room is short: what has not been sent is given back.  With Wait, a little time is left to the
 * disk for the rest, but not more, since the caller holds locks.  TRUE if something came back.
 */
BOOLEAN
RfsdTakeTrimsBack (IN PRFSD_VCB Vcb, IN BOOLEAN Wait)
{
    LARGE_INTEGER   Delay;
    ULONG           Before = Vcb->TrimBlocks;

    PAGED_CODE();

    if (Before == 0) {
        return FALSE;
    }
    ExAcquireFastMutex(&TrimMutex);
    RfsdForgetTrims(Vcb, FALSE);
    ExReleaseFastMutex(&TrimMutex);
    if (Wait && Vcb->TrimBlocks == Before) {
        Delay.QuadPart = RFSD_TRIM_DELAY;
        KeWaitForSingleObject(&Vcb->TrimIdle, Executive, KernelMode, FALSE, &Delay);
    }
    return Vcb->TrimBlocks < Before;
}

/*
 * Before another program may write on the disk itself: when this returns, no TRIM is on its way,
 * and none leaves before RfsdAllowTrims.  The caller holds no lock.
 */
VOID
RfsdPauseTrims (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    ExAcquireFastMutex(&TrimMutex);
    Vcb->TrimPaused++;
    RfsdForgetTrims(Vcb, FALSE);
    ExReleaseFastMutex(&TrimMutex);

    KeWaitForSingleObject(&Vcb->TrimIdle, Executive, KernelMode, FALSE, NULL);

    // The one that set the event has left too
    ExAcquireFastMutex(&TrimMutex);
    ExReleaseFastMutex(&TrimMutex);
}

VOID
RfsdAllowTrims (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    ExAcquireFastMutex(&TrimMutex);
    Vcb->TrimPaused--;
    ExReleaseFastMutex(&TrimMutex);
}

/* The next one to send, or NULL: the worker then has nothing more to do with the Vcb. */
PRFSD_TRIM
RfsdNextTrim (IN PRFSD_VCB Vcb)
{
    PRFSD_TRIM Trim;

    PAGED_CODE();

    ExAcquireFastMutex(&TrimMutex);
    for (Trim = Vcb->Trims; Trim && Trim->Sent; Trim = Trim->Next) {
        ;
    }
    if (Trim) {
        Trim->Sent = TRUE;
    } else {
        Vcb->TrimWorker = FALSE;
        RfsdTrimsAnswered(Vcb);
    }
    ExReleaseFastMutex(&TrimMutex);
    return Trim;
}

/* Tells the disk, then gives the blocks back.  The caller holds no lock. */
NTSTATUS
RfsdSendTrim (IN PRFSD_VCB Vcb, IN PRFSD_TRIM Trim, IN OUT PULONGLONG Told)
{
    ULONG       Bits = Vcb->BlockSize * 8, Bit = 0, ChangeCount;
    PRFSD_TRIM  *Link;
    NTSTATUS    Status = STATUS_SUCCESS;

    PAGED_CODE();

    while (NT_SUCCESS(Status) && Bit < Bits && ReadNoFence((LONG *) &Vcb->TrimPaused) == 0 && !Vcb->GroupFailed &&
           RfsdSleepTime() - Trim->Sleep < RFSD_SHORT_SLEEP) {
        Status = RfsdAskMedia(Vcb, &ChangeCount);
        if (!NT_SUCCESS(Status) || ChangeCount != Vcb->ChangeCount) {
            break;
        }
        Status = RfsdTrimBits(Vcb, Trim->Base, Trim->Bits, Bit, Bits, &Bit, Told);
    }

    ExAcquireFastMutex(&TrimMutex);
    for (Link = &Vcb->Trims; *Link != Trim; Link = &(*Link)->Next) {
        ;
    }
    *Link = Trim->Next;
    Vcb->TrimBlocks -= Trim->Count;
    ExFreePool(Trim->Bits);
    ExFreePool(Trim);
    RfsdTrimsAnswered(Vcb);
    ExReleaseFastMutex(&TrimMutex);
    return Status;
}

/*
 * The group is on the disk: what it has freed is no longer of any use, even for a replay.
 * Another thread tells the disk, once the locks are released.
 */
static VOID
RfsdTrimGroup (IN PRFSD_VCB Vcb)
{
    ULONG       First = SUPER_BLOCK_OFFSET / Vcb->BlockSize + 1;
    ULONG       i, Byte;
    PRFSD_TRIM  Trim;
    BOOLEAN     Start;

    PAGED_CODE();

    for (i = 0; i < Vcb->GroupCount; i++) {
        PRFSD_TRANSACTION_BLOCK Entry = &Vcb->Group[i];

        if (!Entry->Released) {
            continue;
        }
        for (Byte = 0; Byte < Vcb->BlockSize; Byte++) {
            Entry->Released[Byte] &= ~Entry->Buffer[Byte];
        }
        Trim = RfsdNewTrim(Vcb, Entry->Block == First ? 0 : Entry->Block, Entry->Released);
        if (Trim && Trim->Count > 0 && RfsdReserveTrim(Vcb, Trim)) {
            Entry->Released = NULL;
        } else if (Trim) {
            ExFreePool(Trim);
        }
    }

    ExAcquireFastMutex(&TrimMutex);
    for (Trim = Vcb->Trims; Trim && Trim->Sent; Trim = Trim->Next) {
        ;
    }
    Start = Trim && !Vcb->TrimWorker;
    if (Start) {
        Vcb->TrimWorker = TRUE;
        KeClearEvent(&Vcb->TrimIdle);
    }
    ExReleaseFastMutex(&TrimMutex);

    if (Start && !RfsdStartTrims(Vcb)) {
        ExAcquireFastMutex(&TrimMutex);
        RfsdForgetTrims(Vcb, FALSE);
        Vcb->TrimWorker = FALSE;
        RfsdTrimsAnswered(Vcb);
        ExReleaseFastMutex(&TrimMutex);
    }
}

/*
 * Reserves the free blocks of one bitmap, or a part of them.  The caller holds Vcb->TreeResource
 * exclusively, and calls RfsdSendTrim after releasing its locks, if there is something to send.
 */
NTSTATUS
RfsdTrimFreeBlocks (IN PRFSD_VCB Vcb, IN OUT PRFSD_OPTIMIZE Optimize, OUT PRFSD_TRIM *Trim)
{
    ULONG       Blocks = Vcb->SuperBlock->s_blocks_count;
    ULONG       Bits = Vcb->BlockSize * 8;
    ULONG       Base = Optimize->Block - Optimize->Block % Bits, Count, Room, Runs = 0, i;
    PUCHAR      Buffer, Free;
    BOOLEAN     Before = FALSE;
    NTSTATUS    Status;

    PAGED_CODE();

    *Trim = NULL;
    if (Optimize->Block >= Blocks) {
        Optimize->Done = TRUE;
        return STATUS_SUCCESS;
    }

    // Until then, some free blocks still belong to what is on the disk
    Status = RfsdSyncVolume(Vcb);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Buffer = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    Free = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    if (!Buffer || !Free) {
        Status = STATUS_INSUFFICIENT_RESOURCES;
    } else if (!RfsdLoadBlock(Vcb, Base ? Base : SUPER_BLOCK_OFFSET / Vcb->BlockSize + 1, Buffer)) {
        Status = STATUS_IO_DEVICE_ERROR;
    }
    if (!NT_SUCCESS(Status)) {
        goto errorout;
    }

    // Some room is left to those who write meanwhile
    RtlZeroMemory(Free, Vcb->BlockSize);
    Count = min(Bits, Blocks - Base);
    Room = RfsdTrimRoom(Vcb);
    for (i = Room ? Optimize->Block - Base : Count; i < Count; i++) {
        BOOLEAN Is = !(Buffer[i / 8] & (1 << (i % 8)));

        if (Is) {
            if (Room == 0 || (!Before && Runs == RFSD_TRIM_RUNS)) {
                break;
            }
            Runs += !Before;
            Room--;
            Free[i / 8] |= 1 << (i % 8);
        }
        Before = Is;
    }
    if (Runs > 0) {
        *Trim = RfsdNewTrim(Vcb, Base, Free);
        if (!*Trim) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
            goto errorout;
        }
        (*Trim)->Sent = TRUE;
        if (RfsdReserveTrim(Vcb, *Trim)) {
            Free = NULL;
        } else {
            ExFreePool(*Trim);
            *Trim = NULL;
        }
    }

    if (i >= Blocks - Base) {
        Optimize->Block = Blocks;
        Optimize->Done = TRUE;
    } else {
        Optimize->Block = Base + i;
    }

errorout:

    if (Buffer) ExFreePool(Buffer);
    if (Free) ExFreePool(Free);
    return Status;
}

/* In the order of the disk. */
static VOID
RfsdSortBlocks (IN OUT PRFSD_TRANSACTION_BLOCK Entry, IN ULONG Count)
{
    ULONG i, j;

    PAGED_CODE();

    for (i = 1; i < Count; i++) {
        RFSD_TRANSACTION_BLOCK Moved = Entry[i];

        for (j = i; j > 0 && Entry[j - 1].Block > Moved.Block; j--) {
            Entry[j] = Entry[j - 1];
        }
        Entry[j] = Moved;
    }
}

/*
 * Steps 3 and 4: what the journal holds goes to its place, and the journal is empty again.  The
 * changes themselves are already safe.  After a failure of the disk nothing more is written.
 */
NTSTATUS
RfsdPutInPlace (IN PRFSD_VCB Vcb)
{
    PRFSD_TRANSACTION_BLOCK Entry = Vcb->Logged, Super;
    ULONG                   Count = Vcb->LoggedCount;
    ULONG                   PartBlocks = max(RFSD_COMMIT_PART / Vcb->BlockSize, 1);
    PUCHAR                  Part;
    BOOLEAN                 Sent = FALSE;
    NTSTATUS                Status;
    ULONG                   i, j, Blocks;

    PAGED_CODE();

    if (Count == 0) {
        return STATUS_SUCCESS;
    }
    if (!Vcb->JournalReady) {
        return STATUS_MEDIA_WRITE_PROTECTED;
    }
    Status = RfsdCheckDisk(Vcb);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Part = RfsdTakeMemory(Vcb, SparePart, PartBlocks * Vcb->BlockSize);
    if (!Part) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Vcb->JournalReady = FALSE;      // until everything has succeeded
    RfsdSortBlocks(Entry, Count);

    // The commits must be safe before anything takes its place
    if (Vcb->CommitSent) {
        Status = RfsdWaitForDisk(Vcb);
    }

    for (i = 0; NT_SUCCESS(Status) && i < Count; i += Blocks) {
        for (Blocks = 0; Blocks < PartBlocks && i + Blocks < Count && Entry[i + Blocks].Block == Entry[i].Block + Blocks; Blocks++) {
            RtlCopyMemory(Part + Blocks * Vcb->BlockSize, Entry[i + Blocks].Buffer, Vcb->BlockSize);
        }
        Status = RfsdWriteForJournal(Vcb, Entry[i].Block, Blocks, Part);

        // What follows can be put off for lack of memory: the disk is compared with this one meanwhile
        j = SUPER_BLOCK_OFFSET / Vcb->BlockSize - Entry[i].Block;
        if (NT_SUCCESS(Status) && j < Blocks && Vcb->DiskKnown) {
            RtlCopyMemory(Vcb->DiskSuper, Part + j * Vcb->BlockSize + SUPER_BLOCK_OFFSET % Vcb->BlockSize, SUPER_BLOCK_SIZE);
        }
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdWriteJournalHeader(Vcb, Vcb->JournalTransaction - 1, Vcb->JournalOffset, Part);
    }
    if (NT_SUCCESS(Status)) {
        Sent = TRUE;
        Status = RfsdWaitForDisk(Vcb);
    }

    if (NT_SUCCESS(Status) || Sent) {
        // The changes made since then are not in this super block
        Super = RfsdFindLogged(Vcb, SUPER_BLOCK_OFFSET / Vcb->BlockSize);
        RfsdRememberDisk(Vcb, (PRFSD_JOURNAL_HEADER) Part, Super ? Super->Buffer + SUPER_BLOCK_OFFSET % Vcb->BlockSize : NULL);
    }
    if (NT_SUCCESS(Status)) {
        while (Vcb->LoggedCount > 0) {
            ExFreePool(Entry[--Vcb->LoggedCount].Buffer);
        }
        Vcb->LoggedLength = 0;
        Vcb->JournalReady = TRUE;
    } else if (Status == STATUS_INSUFFICIENT_RESOURCES) {
        Vcb->JournalReady = TRUE;       // All of it is still in memory: done again later
    } else {
        Vcb->GroupFailed = TRUE;
    }
    RfsdGiveBack(Vcb, SparePart, Part);
    return Status;
}

/*
 * If this fails before the commit block, the disk has not changed.  If it fails later, the
 * change is made and the next mount finishes it.  Either way nothing more can be written: the
 * state of the disk is no longer known.  The group then stays in memory, for the readers.
 * When only memory is missing, nothing is lost and this can be called again.
 * Without Wait, the commit block is sent, but may still be in the cache of the disk.
 */
static NTSTATUS
RfsdCommitGroup (IN PRFSD_VCB Vcb, IN BOOLEAN Wait)
{
    PRFSD_TRANSACTION_BLOCK Entry = Vcb->Group, Before;
    ULONG                   Count = Vcb->GroupCount;
    ULONG                   First = Vcb->SuperBlock->s_journal.jp_journal_1st_block;
    ULONG                   Size = Vcb->SuperBlock->s_journal.jp_journal_size;
    ULONG                   Start = Vcb->JournalOffset;
    ULONG                   PartBlocks = max(RFSD_COMMIT_PART / Vcb->BlockSize, 1);
    PRFSD_JOURNAL_DESC      Desc;
    PRFSD_JOURNAL_COMMIT    Commit;
    PUCHAR                  Part;
    NTSTATUS                Status;
    BOOLEAN                 Late = FALSE;       // Complete, but the disk could not be waited for
    ULONG                   i, j, Position, Blocks;

    PAGED_CODE();

    if (!Vcb->JournalReady) {
        return STATUS_MEDIA_WRITE_PROTECTED;
    }
    if (Count + 2 > Size || Count > Vcb->SuperBlock->s_journal.jp_journal_trans_max ||
        Count > JOURNAL_TRANS_HALF(Vcb->BlockSize)) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Status = RfsdCheckDisk(Vcb);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    // What the group refers to.  Step 1 waits for the disk.
    Status = RfsdWriteGathered(Vcb);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    // No more room, in the journal or in memory
    if (Vcb->LoggedLength + Count + 2 > Size || Vcb->LoggedCount + Count > RFSD_TRANSACTION_MAX) {
        Status = RfsdPutInPlace(Vcb);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
    }

    // Allocate everything first, so that only the disk can fail afterwards
    Desc = RfsdTakeMemory(Vcb, SpareDescription, Vcb->BlockSize);
    Part = RfsdTakeMemory(Vcb, SparePart, PartBlocks * Vcb->BlockSize);
    if (!Desc || !Part) {
        RfsdGiveBack(Vcb, SpareDescription, Desc);
        RfsdGiveBack(Vcb, SparePart, Part);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Vcb->JournalReady = FALSE;      // until everything has succeeded

    // 1. Description and copies, together: the first block is the description
    RtlZeroMemory(Desc, Vcb->BlockSize);
    Desc->TransactionId = Vcb->JournalTransaction;
    Desc->Length = Count;
    Desc->MountId = Vcb->JournalMountId;
    for (i = 0; i < Count; i++) {
        Desc->RealBlock[i] = Entry[i].Block;
    }
    RtlCopyMemory((PUCHAR) Desc + Vcb->BlockSize - JOURNAL_MAGIC_FROM_END, JOURNAL_DESC_MAGIC, 8);

    for (i = 0; NT_SUCCESS(Status) && i < Count + 1; i += Blocks) {
        Position = (Start + i) % Size;
        Blocks = min(min(PartBlocks, Count + 1 - i), Size - Position);
        for (j = 0; j < Blocks; j++) {
            RtlCopyMemory(Part + j * Vcb->BlockSize, i + j == 0 ? (PVOID) Desc : Entry[i + j - 1].Buffer, Vcb->BlockSize);
        }
        Status = RfsdWriteForJournal(Vcb, First + Position, Blocks, Part);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdWaitForDisk(Vcb);
    }
    if (!NT_SUCCESS(Status)) {
        goto errorout;
    }

    // 2. Commit block
    Commit = (PRFSD_JOURNAL_COMMIT) Desc;
    RtlZeroMemory(Commit, Vcb->BlockSize);
    Commit->TransactionId = Vcb->JournalTransaction;
    Commit->Length = Count;
    Status = RfsdWriteForJournal(Vcb, First + (Start + 1 + Count) % Size, 1, Commit);
    if (NT_SUCCESS(Status)) {
        if (Wait || (Vcb->TrimFreed && Vcb->GroupReleased > 0)) {
            Status = RfsdWaitForDisk(Vcb);
            Late = Status == STATUS_INSUFFICIENT_RESOURCES;
        }
        if (Late || !(Wait || (Vcb->TrimFreed && Vcb->GroupReleased > 0))) {
            Vcb->CommitSent = TRUE;
            Vcb->FreedSent = Vcb->GroupReleased > 0 || Vcb->GroupCut;
        }
    }
    if (!NT_SUCCESS(Status) && !Late) {
        goto errorout;
    }

    // The rest can wait: see RfsdPutInPlace
    Vcb->JournalOffset = (Start + Count + 2) % Size;
    Vcb->LastCommit = First + (Start + 1 + Count) % Size;
    Vcb->LastCommitLength = Count;
    Vcb->JournalTransaction++;
    Vcb->JournalReady = TRUE;
    if (Vcb->TrimFreed && Vcb->GroupReleased > 0 && !Late) {
        RfsdTrimGroup(Vcb);
    }
    for (i = 0; i < Count; i++) {
        Before = RfsdFindLogged(Vcb, Entry[i].Block);
        if (Before) {
            ExFreePool(Before->Buffer);
        } else {
            Before = &Vcb->Logged[Vcb->LoggedCount++];
        }
        RtlZeroMemory(Before, sizeof(*Before));
        Before->Block = Entry[i].Block;
        Before->Buffer = Entry[i].Buffer;
        if (Entry[i].Released) {
            ExFreePool(Entry[i].Released);
        }
    }
    Vcb->GroupCount = 0;
    Vcb->GroupReleased = 0;
    Vcb->GroupCut = FALSE;
    Vcb->LoggedLength += Count + 2;
    Vcb->LoggedIdle = FALSE;

errorout:

    if (Status == STATUS_INSUFFICIENT_RESOURCES) {
        Vcb->JournalReady = TRUE;       // Nothing says yet that this group is complete: written again later
    } else if (!NT_SUCCESS(Status)) {
        Vcb->GroupFailed = TRUE;
    }
    RfsdGiveBack(Vcb, SparePart, Part);
    RfsdGiveBack(Vcb, SpareDescription, Desc);

    return Status;
}

/* Every change made so far is safe on the disk when this succeeds. */
NTSTATUS
RfsdSyncVolume (IN PRFSD_VCB Vcb)
{
    NTSTATUS Status = STATUS_SUCCESS;

    PAGED_CODE();

    // Even with nothing to write: the caller may be about to send a TRIM
    Status = RfsdCheckDisk(Vcb);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Vcb->GroupCount > 0) {
        return RfsdCommitGroup(Vcb, TRUE);
    }
    Status = RfsdWriteGathered(Vcb);
    if (NT_SUCCESS(Status) && Vcb->DataWritten) {
        Status = RfsdWaitForDisk(Vcb);
    }
    return Status;
}

/* Every change made so far has left the computer when this succeeds, as with FAT32. */
NTSTATUS
RfsdSendVolume (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    if (Vcb->GroupCount > 0) {
        return RfsdCommitGroup(Vcb, FALSE);
    }
    return RfsdWriteGathered(Vcb);
}

/*
 * The change is made: it joins the others of the group, and the readers see it.  The group is
 * committed when it is full, when too few blocks are left without those it has freed, or when
 * change.c asks for it.
 */
NTSTATUS
RfsdCommitTransaction (IN OUT PRFSD_TRANSACTION Transaction)
{
    PRFSD_VCB               Vcb = Transaction->Vcb;
    ULONG                   SuperBlock = SUPER_BLOCK_OFFSET / Vcb->BlockSize;
    PRFSD_TRANSACTION_BLOCK Entry, Before;
    ULONG                   i, Dirty = 0, Added = 0;
    NTSTATUS                Status;

    PAGED_CODE();

    for (i = 0; i < Transaction->Count; i++) {
        if (Transaction->Entry[i].Dirty) {
            Dirty++;
            Added += RfsdFindInGroup(Vcb, Transaction->Entry[i].Block) == NULL;
        }
    }
    if (Dirty == 0) {
        return STATUS_SUCCESS;
    }
    if (!Vcb->JournalReady) {
        return STATUS_MEDIA_WRITE_PROTECTED;
    }

    // Each transaction works on whole blocks: this one is still right after the others are committed
    if (Vcb->GroupCount + Added > RfsdTransactionLimit(Vcb)) {
        Status = RfsdCommitGroup(Vcb, TRUE);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
    }

    // Nothing can fail here
    for (i = 0; i < Transaction->Count; i++) {
        Entry = &Transaction->Entry[i];
        Before = RfsdFindInGroup(Vcb, Entry->Block);

        if (Entry->Dirty) {
            RFSD_TRANSACTION_BLOCK Swap = *Entry;

            if (Entry->Block == SuperBlock) {
                RtlCopyMemory(Vcb->SuperBlock, Entry->Buffer + SUPER_BLOCK_OFFSET % Vcb->BlockSize, SUPER_BLOCK_SIZE);
            }
            if (Before) {
                *Entry = *Before;               // RfsdEndTransaction frees it
                *Before = Swap;
            } else {
                Vcb->Group[Vcb->GroupCount++] = Swap;
                *Entry = Transaction->Entry[--Transaction->Count];
                i--;
            }
        } else if (Entry->Forgotten && Before) {
            // Nothing refers to it any more: not worth writing
            ExFreePool(Before->Buffer);
            if (Before->Released) {
                ExFreePool(Before->Released);
            }
            *Before = Vcb->Group[--Vcb->GroupCount];
        }
    }
    Vcb->GroupReleased += Transaction->Released;
    Transaction->Released = 0;
    if (Transaction->Cut) {
        Vcb->GroupCut = TRUE;
    }
    Transaction->Cut = FALSE;

    if (Vcb->GroupReleased > 0 && Vcb->SuperBlock->s_free_blocks_count < (ULONGLONG) Vcb->GroupReleased + Vcb->ShrinkLost + RFSD_FEW_BLOCKS) {
        Status = RfsdCommitGroup(Vcb, TRUE);

        // The change is made: without memory the group only waits, and this is not a refusal
        return Status == STATUS_INSUFFICIENT_RESOURCES ? STATUS_SUCCESS : Status;
    }
    return STATUS_SUCCESS;
}

/* VOLUME *******************************************************************/

static NTSTATUS
RfsdSetVolumeState (IN PRFSD_VCB Vcb, IN USHORT State)
{
    RFSD_TRANSACTION    Transaction;
    PUCHAR              Buffer = NULL;
    NTSTATUS            Status;

    Status = RfsdBeginTransaction(Vcb, &Transaction);
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetBlockToChange(&Transaction, SUPER_BLOCK_OFFSET / Vcb->BlockSize, &Buffer);
    }
    if (NT_SUCCESS(Status)) {
        PRFSD_SUPER_BLOCK Sb = (PRFSD_SUPER_BLOCK) (Buffer + SUPER_BLOCK_OFFSET % Vcb->BlockSize);

        Sb->s_umount_state = State;
        if (Vcb->Damaged) {
            Sb->s_fs_state |= RFSD_NEEDS_CHECK;     // reiserfsck removes it once it has repaired
        }
        Status = RfsdCommitTransaction(&Transaction);
    }
    RfsdEndTransaction(&Transaction);
    return NT_SUCCESS(Status) ? RfsdSyncVolume(Vcb) : Status;
}

/*
 * To call once, after RfsdReplayJournal, before the first change.  Puts the replayed
 * blocks in place and marks the volume as in use.  Can be interrupted at any time: the
 * journal is only released once every block is in place.
 */
NTSTATUS
RfsdStartWriting (IN PRFSD_VCB Vcb)
{
    PRFSD_SUPER_BLOCK   Sb = Vcb->SuperBlock;
    PUCHAR              Buffer;
    NTSTATUS            Status = STATUS_SUCCESS;
    ULONG               i;

    PAGED_CODE();

    // JournalTransaction is zero when the journal could not be read, or is elsewhere.
    // s_fs_state is not zero when reiserfsck was stopped while repairing.
    // After a failure, what is in memory is no longer what is on the disk.
    if (Vcb->JournalReady || Vcb->GroupFailed || Vcb->JournalTransaction == 0 || Sb->s_fs_state != 0 ||
        Sb->s_journal.jp_journal_trans_max == 0) {
        return STATUS_MEDIA_WRITE_PROTECTED;
    }

    if (!Vcb->Group) {
        Vcb->Group = ExAllocatePoolWithTag(PagedPool, RFSD_TRANSACTION_MAX * sizeof(RFSD_TRANSACTION_BLOCK), RFSD_POOL_TAG);
        if (!Vcb->Group) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    if (!Vcb->Logged) {
        Vcb->Logged = ExAllocatePoolWithTag(PagedPool, RFSD_TRANSACTION_MAX * sizeof(RFSD_TRANSACTION_BLOCK), RFSD_POOL_TAG);
        if (!Vcb->Logged) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    if (!Vcb->Gather && !Vcb->SyncOnClose) {            // Without it, nothing waits
        Vcb->Gather = ExAllocatePoolWithTag(PagedPool, RFSD_GATHER + RFSD_GATHER / Vcb->BlockSize * sizeof(ULONG), RFSD_POOL_TAG);
        Vcb->GatherBlock = (PULONG) (Vcb->Gather + RFSD_GATHER);
    }
    if (!Vcb->DiskHeader) {
        Vcb->DiskHeader = ExAllocatePoolWithTag(PagedPool, sizeof(RFSD_JOURNAL_HEADER), RFSD_POOL_TAG);
    }
    if (!Vcb->DiskSuper) {
        Vcb->DiskSuper = ExAllocatePoolWithTag(PagedPool, SUPER_BLOCK_SIZE, RFSD_POOL_TAG);
    }
    for (i = 0; i < SpareCount; i++) {
        if (!Vcb->Spare[i]) {
            Vcb->Spare[i] = ExAllocatePoolWithTag(PagedPool, i == SparePart ? max(RFSD_COMMIT_PART, Vcb->BlockSize) : Vcb->BlockSize, RFSD_POOL_TAG);
        }
    }
    Buffer = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    if (!Buffer || !Vcb->DiskHeader || !Vcb->DiskSuper || !Vcb->Spare[SpareCompare] || !Vcb->Spare[SpareDescription] ||
        !Vcb->Spare[SparePart] || !NT_SUCCESS(RfsdPrepareReserve(Vcb))) {
        if (Buffer) {
            ExFreePool(Buffer);
        }
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    // Writing starts again after a pause: the PC may have slept in between
    Status = RfsdCheckDisk(Vcb);

    for (i = 0; NT_SUCCESS(Status) && i < Vcb->ReplayCount; i++) {
        Status = RfsdReadDisk(Vcb, (ULONGLONG) Vcb->Replay[i].JournalBlock * Vcb->BlockSize, Vcb->BlockSize, Buffer, FALSE);
        if (NT_SUCCESS(Status)) {
            Status = RfsdWriteAnywhere(Vcb, Vcb->Replay[i].Block, 1, Buffer);
        }
    }

    // A new mount number, so that no older transaction can be mistaken for a new one
    if (NT_SUCCESS(Status)) {
        Vcb->JournalMountId++;
        Status = RfsdWriteJournalHeader(Vcb, Vcb->JournalTransaction - 1, Vcb->JournalOffset, Buffer);
        if (NT_SUCCESS(Status)) {
            Status = RfsdWaitForDisk(Vcb);
        }
    }
    ExFreePool(Buffer);

    if (NT_SUCCESS(Status)) {
        RfsdFreeReplay(Vcb);
        Vcb->JournalReady = TRUE;
        Status = RfsdSetVolumeState(Vcb, REISERFS_ERROR_FS);
        if (NT_SUCCESS(Status)) {
            Status = RfsdRepairEnd(Vcb);
        }
        if (NT_SUCCESS(Status)) {
            Status = RfsdPutInPlace(Vcb);
        }
        if (!NT_SUCCESS(Status)) {
            Vcb->JournalReady = FALSE;
            Vcb->GroupFailed = TRUE;
        }
    }
    return Status;
}

/* Marks the volume as properly unmounted. */
NTSTATUS
RfsdStopWriting (IN PRFSD_VCB Vcb)
{
    ULONG       Try = 0;
    NTSTATUS    Status;

    PAGED_CODE();

    RfsdTakeTrimsBack(Vcb, FALSE);
    do {
        Status = RfsdSetVolumeState(Vcb, REISERFS_VALID_FS);
        if (NT_SUCCESS(Status)) {
            Status = RfsdPutInPlace(Vcb);   // Tools that know nothing of the journal can now read it
        }
        if (NT_SUCCESS(Status)) {
            Status = RfsdWaitForDisk(Vcb);
        }
    } while (Status == STATUS_INSUFFICIENT_RESOURCES && RfsdWaitForMemory(&Try, MEMORY_LAST));

    // The changes of programs need no new memory; only the mark of a clean volume does
    if (Status == STATUS_INSUFFICIENT_RESOURCES) {
        Status = RfsdSyncVolume(Vcb);
        if (NT_SUCCESS(Status)) {
            Status = RfsdPutInPlace(Vcb);
        }
        if (NT_SUCCESS(Status)) {
            Status = RfsdWaitForDisk(Vcb);
        }
    }
    if (!NT_SUCCESS(Status)) {
        Vcb->GroupFailed = TRUE;        // Another program can now change the disk: never write these
    }
    Vcb->JournalReady = FALSE;
    return Status;
}

#endif // RFSD_JOURNAL_WRITE
