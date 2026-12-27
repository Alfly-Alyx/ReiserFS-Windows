/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             transact.c
 * PURPOSE:          Change the volume through its journal.
 *
 * NOT USED BY THE DRIVER YET: compiled only when RFSD_JOURNAL_WRITE is TRUE, which so
 * far is the case in the tests alone.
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
#pragma alloc_text(PAGE, RfsdGetBlockToChange)
#pragma alloc_text(PAGE, RfsdEndTransaction)
#pragma alloc_text(PAGE, RfsdCommitTransaction)
#pragma alloc_text(PAGE, RfsdStartWriting)
#pragma alloc_text(PAGE, RfsdStopWriting)
#pragma alloc_text(PAGE, RfsdOverwriteFile)
#endif

/* FUNCTIONS ****************************************************************/

static NTSTATUS
RfsdWriteBlock (IN PRFSD_VCB Vcb, IN ULONG Block, IN PVOID Buffer)
{
    return RfsdWriteDisk(Vcb, (ULONGLONG) Block * Vcb->BlockSize, Vcb->BlockSize, Buffer);
}

/* Every write done so far is safe on the disk when this returns: nothing before Offset
   will be replayed any more.  Buffer is a work area of one block. */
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
    if (NT_SUCCESS(Status)) {
        Status = RfsdFlushDisk(Vcb);
    }
    return Status;
}

NTSTATUS
RfsdBeginTransaction (IN PRFSD_VCB Vcb, OUT PRFSD_TRANSACTION Transaction)
{
    PAGED_CODE();

    RtlZeroMemory(Transaction, sizeof(*Transaction));
    Transaction->Vcb = Vcb;
    return Vcb->JournalReady ? STATUS_SUCCESS : STATUS_MEDIA_WRITE_PROTECTED;
}

/* The copy of a block that the transaction may change. */
NTSTATUS
RfsdGetBlockToChange (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block, OUT PUCHAR *Buffer)
{
    PRFSD_VCB   Vcb = Transaction->Vcb;
    ULONG       First = Vcb->SuperBlock->s_journal.jp_journal_1st_block;
    ULONG       i;

    PAGED_CODE();

    *Buffer = NULL;

    for (i = 0; i < Transaction->Count; i++) {
        if (Transaction->Block[i] == Block) {
            *Buffer = Transaction->Buffer[i];
            return STATUS_SUCCESS;
        }
    }

    if (Block >= Vcb->SuperBlock->s_blocks_count ||
        (Block >= First && Block <= First + Vcb->SuperBlock->s_journal.jp_journal_size)) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    if (Transaction->Count == RFSD_TRANSACTION_MAX) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    *Buffer = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    if (!*Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (!RfsdLoadBlock(Vcb, Block, *Buffer)) {
        ExFreePool(*Buffer);
        *Buffer = NULL;
        return STATUS_IO_DEVICE_ERROR;
    }

    Transaction->Block[Transaction->Count] = Block;
    Transaction->Buffer[Transaction->Count] = *Buffer;
    Transaction->Count++;
    return STATUS_SUCCESS;
}

/* Frees the copies.  Without a commit before, the volume is unchanged. */
VOID
RfsdEndTransaction (IN OUT PRFSD_TRANSACTION Transaction)
{
    ULONG i;

    PAGED_CODE();

    for (i = 0; i < Transaction->Count; i++) {
        ExFreePool(Transaction->Buffer[i]);
    }
    Transaction->Count = 0;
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
    ULONG                   Count = Transaction->Count;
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

    if (Count == 0) {
        return STATUS_SUCCESS;
    }

    ASSERT(RFSD_TRANSACTION_MAX <= JOURNAL_TRANS_HALF(512));

    if (!Vcb->JournalReady) {
        return STATUS_MEDIA_WRITE_PROTECTED;
    }
    if (Count + 2 > Size || Count > Vcb->SuperBlock->s_journal.jp_journal_trans_max) {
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
    RtlCopyMemory(Desc->RealBlock, Transaction->Block, Count * sizeof(ULONG));
    RtlCopyMemory((PUCHAR) Desc + Vcb->BlockSize - JOURNAL_MAGIC_FROM_END, JOURNAL_DESC_MAGIC, 8);

    Status = RfsdWriteBlock(Vcb, First + Start, Desc);
    for (i = 0; NT_SUCCESS(Status) && i < Count; i++) {
        ULONG JournalBlock = First + (Start + 1 + i) % Size;

        Status = RfsdWriteBlock(Vcb, JournalBlock, Transaction->Buffer[i]);

        // Sorted, for RfsdMapBlock
        for (j = i; j > 0 && Replay[j - 1].Block > Transaction->Block[i]; j--) {
            Replay[j] = Replay[j - 1];
        }
        Replay[j].Block = Transaction->Block[i];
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
        if (Transaction->Block[i] == SuperBlock) {
            RtlCopyMemory(Vcb->SuperBlock, Transaction->Buffer[i] + SUPER_BLOCK_OFFSET % Vcb->BlockSize, SUPER_BLOCK_SIZE);
        }
    }

    // 3. In place
    for (i = 0; NT_SUCCESS(Status) && i < Count; i++) {
        Status = RfsdWriteBlock(Vcb, Transaction->Block[i], Transaction->Buffer[i]);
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

/*
 * Replaces a part of a file with data of the same length.  The size of the file and the
 * blocks it uses do not change: a hole, or a position after the end, is refused before
 * anything is written.  Time is in seconds since 1970.
 *
 * The end of a small file lives in the tree and changes together with the times.  Whole
 * blocks are written in place first: unplugged at that point, the file can hold a part
 * of the new data, as on any system that does not log file contents.
 */
NTSTATUS
RfsdOverwriteFile (
    IN PRFSD_VCB            Vcb,
    IN PRFSD_KEY_IN_MEMORY  Key,
    IN ULONGLONG            Offset,
    IN PVOID                Data,
    IN ULONG                Length,
    IN ULONG                Time )
{
    RFSD_TRANSACTION    Transaction;
    RFSD_KEY_IN_MEMORY  StatKey = *Key;
    RFSD_INODE          Inode;
    PRFSD_ITEM_HEAD     Header = NULL;
    PUCHAR              Item = NULL, Leaf = NULL, Buffer;
    PRFSD_BDL           Bdl = NULL;
    ULONG               Count = 0, Block, Location, Pass, i;
    ULONGLONG           End = Offset + Length, Covered;
    NTSTATUS            Status;

    PAGED_CODE();

    Status = RfsdBeginTransaction(Vcb, &Transaction);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Length == 0) {
        return STATUS_SUCCESS;
    }

    // Times, in the stat data
    StatKey.k_offset = 0;
    StatKey.k_type = RFSD_KEY_TYPE_v2_STAT_DATA;
    Status = RfsdLoadItem(Vcb, &StatKey, &Header, &Item, &Leaf, &Block, &CompareKeys);
    if (!NT_SUCCESS(Status)) {
        goto errorout;
    }
    if (Header->ih_item_len != sizeof(RFSD_INODE)) {
        Status = STATUS_NOT_SUPPORTED;      // Format 3.5
        goto errorout;
    }
    RtlCopyMemory(&Inode, Item, sizeof(Inode));
    Location = Header->ih_item_location;

    if ((Inode.i_mode & 0xF000) != 0x8000) {
        Status = STATUS_INVALID_PARAMETER;  // Not a regular file
        goto errorout;
    }
    if (End < Offset || End > Inode.i_size) {
        Status = STATUS_END_OF_FILE;
        goto errorout;
    }

    Status = RfsdGetBlockToChange(&Transaction, Block, &Buffer);
    if (!NT_SUCCESS(Status)) {
        goto errorout;
    }
    ((PRFSD_INODE) (Buffer + Location))->i_mtime = Time;
    ((PRFSD_INODE) (Buffer + Location))->i_ctime = Time;

    Status = RfsdBuildBDL2(Vcb, Key, &Inode, &Count, &Bdl);
    if (!NT_SUCCESS(Status)) {
        goto errorout;
    }

    // First pass: check that every byte has a place, and change the copies of the tree.
    // Second pass: write the whole blocks.
    for (Pass = 0; Pass < 2; Pass++) {
        for (Covered = Offset, i = 0; i < Count; i++) {

            ULONGLONG   Start = max(Offset, (ULONGLONG) Bdl[i].Offset);
            ULONGLONG   Stop = min(End, (ULONGLONG) Bdl[i].Offset + Bdl[i].Length);
            ULONG       InBlock;

            if (Start >= Stop) {
                continue;
            }
            if (Start != Covered) {
                break;
            }
            if (Bdl[i].Lba == 0) {
                Status = STATUS_NOT_SUPPORTED;      // A hole: a block must be found first
                goto errorout;
            }
            Covered = Stop;

            Block = (ULONG) (Bdl[i].Lba / Vcb->BlockSize);
            InBlock = (ULONG) (Bdl[i].Lba % Vcb->BlockSize) + (ULONG) (Start - Bdl[i].Offset);

            // Whole blocks start at zero, and items of the tree never do
            if (Bdl[i].Lba % Vcb->BlockSize != 0) {
                if (Pass == 0) {
                    Status = RfsdGetBlockToChange(&Transaction, Block, &Buffer);
                    if (!NT_SUCCESS(Status)) {
                        goto errorout;
                    }
                    RtlCopyMemory(Buffer + InBlock, (PUCHAR) Data + (Start - Offset), (SIZE_T) (Stop - Start));
                }
            } else if (Pass == 1) {
                if (Stop - Start < Vcb->BlockSize && !RfsdLoadBlock(Vcb, Block, Leaf)) {
                    Status = STATUS_IO_DEVICE_ERROR;
                    goto errorout;
                }
                RtlCopyMemory(Leaf + InBlock, (PUCHAR) Data + (Start - Offset), (SIZE_T) (Stop - Start));
                Status = RfsdWriteBlock(Vcb, Block, Leaf);
                if (!NT_SUCCESS(Status)) {
                    goto errorout;
                }
            }
        }
        if (Covered != End) {
            Status = STATUS_FILE_CORRUPT_ERROR;
            goto errorout;
        }
    }

    // The contents must be on the disk before the tree says that they are new: the commit
    // empties the cache of the disk before it writes the commit block
    Status = RfsdCommitTransaction(&Transaction);

errorout:

    RfsdEndTransaction(&Transaction);
    if (Bdl) {
        ExFreePool(Bdl);
    }
    if (Leaf) {
        ExFreePool(Leaf);
    }
    return Status;
}

#endif // RFSD_JOURNAL_WRITE
