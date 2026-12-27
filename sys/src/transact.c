/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             transact.c
 * PURPOSE:          Change the volume through its journal.
 *
 * Called by change.c, which decides when a volume can be changed.
 *
 * Blocks of the tree are never changed directly.  A transaction works on copies in
 * memory, then RfsdCommitTransaction writes, waiting for the disk between each step:
 *
 *   1. the description and the copies, in the journal
 *   2. the commit block: from here on, the change has taken place
 *   3. the copies, in their place
 *   4. the header of the journal, which says that the transaction is no longer needed
 *
 * Unplugged before 2, the volume is as it was before; after 2, the replay finishes the
 * work.  File contents are not logged: they are written before step 1, and are therefore
 * on the disk before step 2.
 *
 * The caller holds Vcb->MainResource exclusively from RfsdStartWriting to
 * RfsdStopWriting, or around each call.
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"

#if RFSD_JOURNAL_WRITE

/* DEFINITIONS **************************************************************/

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdBeginTransaction)
#pragma alloc_text(PAGE, RfsdTransactionRoom)
#pragma alloc_text(PAGE, RfsdTransactionMemory)
#pragma alloc_text(PAGE, RfsdGetBlockToRead)
#pragma alloc_text(PAGE, RfsdGetBlockToChange)
#pragma alloc_text(PAGE, RfsdGetNewBlock)
#pragma alloc_text(PAGE, RfsdForgetBlock)
#pragma alloc_text(PAGE, RfsdCommitStep)
#pragma alloc_text(PAGE, RfsdEndTransaction)
#pragma alloc_text(PAGE, RfsdCommitTransaction)
#pragma alloc_text(PAGE, RfsdStartWriting)
#pragma alloc_text(PAGE, RfsdStopWriting)
#endif

/* FUNCTIONS ****************************************************************/

NTSTATUS
RfsdWriteBlock (IN PRFSD_VCB Vcb, IN ULONG Block, IN PVOID Buffer)
{
    return RfsdWriteDisk(Vcb, (ULONGLONG) Block * Vcb->BlockSize, Vcb->BlockSize, Buffer);
}

/* Every write done so far is safe on the disk when this returns.  Nothing before Offset will
   be replayed any more once the disk is flushed again; until then, replaying the last
   transaction only writes again what is already there: a block that it holds can only get
   another use from the next one, whose own commit flushes the disk.
   Buffer is a work area of one block. */
static NTSTATUS
RfsdWriteJournalHeader (IN PRFSD_VCB Vcb, IN ULONG LastTransaction, IN ULONG Offset, IN PVOID Buffer)
{
    ULONG                   Block = Vcb->SuperBlock->s_journal.jp_journal_1st_block +
                                    Vcb->SuperBlock->s_journal.jp_journal_size;
    PRFSD_JOURNAL_HEADER    Header = Buffer;
    NTSTATUS                Status;

    Status = RfsdReadDisk(Vcb, (ULONGLONG) Block * Vcb->BlockSize, Vcb->BlockSize, Buffer, FALSE);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    Header->LastFlushedTransaction = LastTransaction;
    Header->FirstUnflushedOffset = Offset;
    Header->MountId = Vcb->JournalMountId;

    Status = RfsdFlushDisk(Vcb);
    if (NT_SUCCESS(Status)) {
        Status = RfsdWriteBlock(Vcb, Block, Buffer);
    }
    return Status;
}

/* How many blocks a transaction may still touch. */
ULONG
RfsdTransactionRoom (IN PRFSD_TRANSACTION Transaction)
{
    PRFSD_SUPER_BLOCK   Sb = Transaction->Vcb->SuperBlock;
    ULONG               Limit = min(RFSD_TRANSACTION_MAX, (ULONG) JOURNAL_TRANS_HALF(Transaction->Vcb->BlockSize));

    PAGED_CODE();

    Limit = min(Limit, min(Sb->s_journal.jp_journal_trans_max, Sb->s_journal.jp_journal_size - 2));
    return Limit > Transaction->Count ? Limit - Transaction->Count : 0;
}

NTSTATUS
RfsdBeginTransaction (IN PRFSD_VCB Vcb, OUT PRFSD_TRANSACTION Transaction)
{
    PAGED_CODE();

    RtlZeroMemory(Transaction, sizeof(*Transaction));
    Transaction->Vcb = Vcb;
    if (!Vcb->JournalReady) {
        return STATUS_MEDIA_WRITE_PROTECTED;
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
        }
    }
}

/* Frees the copies.  Without a commit before, the volume is unchanged. */
VOID
RfsdEndTransaction (IN OUT PRFSD_TRANSACTION Transaction)
{
    PRFSD_TRANSACTION_MEMORY    Memory;
    ULONG                       i;

    PAGED_CODE();

    for (i = 0; i < Transaction->Count; i++) {
        ExFreePool(Transaction->Entry[i].Buffer);
        if (Transaction->Entry[i].Original) {
            ExFreePool(Transaction->Entry[i].Original);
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

/* Makes what was done so far permanent, and goes on with an empty transaction. */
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

/*
 * If this fails before the commit block, nothing has changed.  If it fails later, the
 * change is made and is read from the journal.  Either way nothing more can be written:
 * the state of the disk is no longer known.
 */
NTSTATUS
RfsdCommitTransaction (IN OUT PRFSD_TRANSACTION Transaction)
{
    PRFSD_VCB               Vcb = Transaction->Vcb;
    PRFSD_TRANSACTION_BLOCK Entry = Transaction->Entry;
    ULONG                   Count = 0;
    ULONG                   First = Vcb->SuperBlock->s_journal.jp_journal_1st_block;
    ULONG                   Size = Vcb->SuperBlock->s_journal.jp_journal_size;
    ULONG                   Start = Vcb->JournalOffset;
    ULONG                   SuperBlock = SUPER_BLOCK_OFFSET / Vcb->BlockSize;
    PRFSD_JOURNAL_DESC      Desc;
    PRFSD_JOURNAL_COMMIT    Commit;
    PRFSD_REPLAY            Replay;
    NTSTATUS                Status;
    ULONG                   i, j;

    PAGED_CODE();

    // The changed blocks first; the others were only read
    for (i = 0; i < Transaction->Count; i++) {
        if (Entry[i].Dirty) {
            RFSD_TRANSACTION_BLOCK Swap = Entry[Count];
            Entry[Count++] = Entry[i];
            Entry[i] = Swap;
        }
    }

    if (Count == 0) {
        return STATUS_SUCCESS;
    }

    if (!Vcb->JournalReady) {
        return STATUS_MEDIA_WRITE_PROTECTED;
    }
    if (Count + 2 > Size || Count > Vcb->SuperBlock->s_journal.jp_journal_trans_max ||
        Count > JOURNAL_TRANS_HALF(Vcb->BlockSize)) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    // Allocate everything first, so that only the disk can fail afterwards
    Desc = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    Replay = ExAllocatePoolWithTag(PagedPool, Count * sizeof(RFSD_REPLAY), RFSD_POOL_TAG);
    if (!Desc || !Replay) {
        if (Desc) ExFreePool(Desc);
        if (Replay) ExFreePool(Replay);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Vcb->JournalReady = FALSE;      // until everything has succeeded

    // 1. Description and copies
    RtlZeroMemory(Desc, Vcb->BlockSize);
    Desc->TransactionId = Vcb->JournalTransaction;
    Desc->Length = Count;
    Desc->MountId = Vcb->JournalMountId;
    for (i = 0; i < Count; i++) {
        Desc->RealBlock[i] = Entry[i].Block;
    }
    RtlCopyMemory((PUCHAR) Desc + Vcb->BlockSize - JOURNAL_MAGIC_FROM_END, JOURNAL_DESC_MAGIC, 8);

    Status = RfsdWriteBlock(Vcb, First + Start, Desc);
    for (i = 0; NT_SUCCESS(Status) && i < Count; i++) {
        ULONG JournalBlock = First + (Start + 1 + i) % Size;

        Status = RfsdWriteBlock(Vcb, JournalBlock, Entry[i].Buffer);

        // Sorted, for RfsdMapBlock
        for (j = i; j > 0 && Replay[j - 1].Block > Entry[i].Block; j--) {
            Replay[j] = Replay[j - 1];
        }
        Replay[j].Block = Entry[i].Block;
        Replay[j].JournalBlock = JournalBlock;
        Replay[j].Order = i;
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdFlushDisk(Vcb);
    }
    if (!NT_SUCCESS(Status)) {
        goto errorout;
    }

    // 2. Commit block
    Commit = (PRFSD_JOURNAL_COMMIT) Desc;
    RtlZeroMemory(Commit, Vcb->BlockSize);
    Commit->TransactionId = Vcb->JournalTransaction;
    Commit->Length = Count;
    Status = RfsdWriteBlock(Vcb, First + (Start + 1 + Count) % Size, Commit);
    if (NT_SUCCESS(Status)) {
        Status = RfsdFlushDisk(Vcb);
    }
    if (!NT_SUCCESS(Status)) {
        goto errorout;
    }

    // From here on the change exists: read it from the journal until it is in place
    Vcb->Replay = Replay;
    Vcb->ReplayCount = Count;
    Replay = NULL;
    for (i = 0; i < Count; i++) {
        if (Entry[i].Block == SuperBlock) {
            RtlCopyMemory(Vcb->SuperBlock, Entry[i].Buffer + SUPER_BLOCK_OFFSET % Vcb->BlockSize, SUPER_BLOCK_SIZE);
        }
    }

    // 3. In place
    for (i = 0; NT_SUCCESS(Status) && i < Count; i++) {
        Status = RfsdWriteBlock(Vcb, Entry[i].Block, Entry[i].Buffer);
    }

    // 4. Header
    if (NT_SUCCESS(Status)) {
        Status = RfsdWriteJournalHeader(Vcb, Vcb->JournalTransaction, (Start + Count + 2) % Size, Desc);
    }
    if (NT_SUCCESS(Status)) {
        Vcb->JournalOffset = (Start + Count + 2) % Size;
        Vcb->JournalTransaction++;
        Vcb->JournalReady = TRUE;
        RfsdFreeReplay(Vcb);
    }

errorout:

    if (Replay) {
        ExFreePool(Replay);
    }
    ExFreePool(Desc);

    return Status;
}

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
        ((PRFSD_SUPER_BLOCK) (Buffer + SUPER_BLOCK_OFFSET % Vcb->BlockSize))->s_umount_state = State;
        Status = RfsdCommitTransaction(&Transaction);
    }
    RfsdEndTransaction(&Transaction);
    return Status;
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
    if (Vcb->JournalReady || Vcb->JournalTransaction == 0 || Sb->s_fs_state != 0 ||
        Sb->s_journal.jp_journal_trans_max == 0) {
        return STATUS_MEDIA_WRITE_PROTECTED;
    }

    Buffer = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    if (!Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    for (i = 0; NT_SUCCESS(Status) && i < Vcb->ReplayCount; i++) {
        Status = RfsdReadDisk(Vcb, (ULONGLONG) Vcb->Replay[i].JournalBlock * Vcb->BlockSize, Vcb->BlockSize, Buffer, FALSE);
        if (NT_SUCCESS(Status)) {
            Status = RfsdWriteBlock(Vcb, Vcb->Replay[i].Block, Buffer);
        }
    }

    // A new mount number, so that no older transaction can be mistaken for a new one
    if (NT_SUCCESS(Status)) {
        Vcb->JournalMountId++;
        Status = RfsdWriteJournalHeader(Vcb, Vcb->JournalTransaction - 1, Vcb->JournalOffset, Buffer);
        if (NT_SUCCESS(Status)) {
            Status = RfsdFlushDisk(Vcb);
        }
    }
    ExFreePool(Buffer);

    if (NT_SUCCESS(Status)) {
        RfsdFreeReplay(Vcb);
        Vcb->JournalReady = TRUE;
        Status = RfsdSetVolumeState(Vcb, REISERFS_ERROR_FS);
    }
    return Status;
}

/* Marks the volume as properly unmounted. */
NTSTATUS
RfsdStopWriting (IN PRFSD_VCB Vcb)
{
    NTSTATUS Status;

    PAGED_CODE();

    Status = RfsdSetVolumeState(Vcb, REISERFS_VALID_FS);
    Vcb->JournalReady = FALSE;
    return Status;
}

#endif // RFSD_JOURNAL_WRITE
