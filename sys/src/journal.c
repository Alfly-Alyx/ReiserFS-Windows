/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             journal.c
 * PURPOSE:          Replay the journal in memory, without writing to the disk.
 *
 * A volume that was not unmounted properly holds, in its journal, changes that were
 * committed but not yet written to their place.  Instead of copying these blocks, this
 * file builds a sorted table: block of the volume -> block of the journal that holds
 * its latest version.  Every read of a block goes through RfsdMapBlock.
 *
 * On disk, a transaction is a description block, the logged blocks and a commit block,
 * one after the other in a circular area.  It counts only if the description and the
 * commit agree.
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"
#include <stdlib.h>

/* DEFINITIONS **************************************************************/

#define JOURNAL_DESC_MAGIC      "ReIsErLB"
#define JOURNAL_MAGIC_FROM_END  12          // The magic starts 12 bytes before the end

typedef struct _RFSD_JOURNAL_HEADER {       // In the block that follows the circular area
    ULONG   LastFlushedTransaction;         // Transactions up to this one are in place
    ULONG   FirstUnflushedOffset;           // Where the next one starts
    ULONG   MountId;
} RFSD_JOURNAL_HEADER, *PRFSD_JOURNAL_HEADER;

typedef struct _RFSD_JOURNAL_DESC {
    ULONG   TransactionId;
    ULONG   Length;                         // Number of logged blocks
    ULONG   MountId;
    ULONG   RealBlock[1];                   // Continued in the commit block
} RFSD_JOURNAL_DESC, *PRFSD_JOURNAL_DESC;

typedef struct _RFSD_JOURNAL_COMMIT {
    ULONG   TransactionId;
    ULONG   Length;
    ULONG   RealBlock[1];
} RFSD_JOURNAL_COMMIT, *PRFSD_JOURNAL_COMMIT;

// Number of real blocks in the description block
#define JOURNAL_TRANS_HALF(BlockSize) \
    (((BlockSize) - FIELD_OFFSET(RFSD_JOURNAL_DESC, RealBlock) - JOURNAL_MAGIC_FROM_END) / sizeof(ULONG))

static int __cdecl RfsdCompareReplay(const void *a, const void *b);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdReplayJournal)
#pragma alloc_text(PAGE, RfsdMapBlock)
#pragma alloc_text(PAGE, RfsdFreeReplay)
#pragma alloc_text(PAGE, RfsdCompareReplay)
#endif

/* FUNCTIONS ****************************************************************/

// Same block: the one logged last comes first
static int __cdecl
RfsdCompareReplay (const void *a, const void *b)
{
    const RFSD_REPLAY *x = a, *y = b;

    if (x->Block != y->Block) {
        return x->Block < y->Block ? -1 : 1;
    }
    return x->Order > y->Order ? -1 : x->Order < y->Order;
}

/* Block of the disk to read for this block of the volume. */
ULONG
RfsdMapBlock (IN PRFSD_VCB Vcb, IN ULONG Block)
{
    ULONG Low = 0, High = Vcb->ReplayCount;

    PAGED_CODE();

    while (Low < High) {
        ULONG Middle = Low + (High - Low) / 2;
        if (Vcb->Replay[Middle].Block == Block) {
            return Vcb->Replay[Middle].JournalBlock;
        }
        if (Vcb->Replay[Middle].Block < Block) {
            Low = Middle + 1;
        } else {
            High = Middle;
        }
    }
    return Block;
}

VOID
RfsdFreeReplay (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    if (Vcb->Replay) {
        ExFreePool(Vcb->Replay);
        Vcb->Replay = NULL;
    }
    Vcb->ReplayCount = 0;
}

/*
 * Fills Vcb->Replay and brings Sb up to date.  Vcb->BlockSize must be set.
 *
 * An error means that the journal could not be read, or not be trusted, and that the
 * volume must not be shown.  A transaction cut short is not an error: it never took
 * place, and neither did those after it.
 */
NTSTATUS
RfsdReplayJournal (IN PRFSD_VCB Vcb, IN OUT PRFSD_SUPER_BLOCK Sb)
{
    ULONG                   BlockSize = Vcb->BlockSize;
    ULONG                   First = Sb->s_journal.jp_journal_1st_block;
    ULONG                   Size = Sb->s_journal.jp_journal_size;
    ULONG                   Half = JOURNAL_TRANS_HALF(BlockSize);
    ULONG                   Offset, Expected, MountId, Used, Count, i;
    PRFSD_JOURNAL_HEADER    Header;
    PRFSD_JOURNAL_DESC      Desc = NULL;
    PRFSD_JOURNAL_COMMIT    Commit;
    PRFSD_REPLAY            Replay = NULL;
    NTSTATUS                Status = STATUS_SUCCESS;

    PAGED_CODE();

    Vcb->Replay = NULL;
    Vcb->ReplayCount = 0;

    if (Size == 0) {
        return STATUS_SUCCESS;
    }

    if (Sb->s_journal.jp_journal_dev != 0) {
        // The journal is on another disk: show the volume as it is, like before
        RfsdPrint((DBG_ERROR, "RfsdReplayJournal: external journal, not replayed\n"));
        return STATUS_SUCCESS;
    }

    if (First >= Sb->s_blocks_count || Size >= Sb->s_blocks_count - First ||
        Size > MAXULONG / sizeof(RFSD_REPLAY)) {
        return STATUS_FILE_CORRUPT_ERROR;
    }

    Desc = ExAllocatePoolWithTag(PagedPool, 2 * (SIZE_T) BlockSize, RFSD_POOL_TAG);
    if (!Desc) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Commit = (PRFSD_JOURNAL_COMMIT) ((PUCHAR) Desc + BlockSize);

    Header = (PRFSD_JOURNAL_HEADER) Desc;
    Status = RfsdReadDisk(Vcb, (ULONGLONG) (First + Size) * BlockSize, sizeof(*Header), Header, FALSE);
    if (!NT_SUCCESS(Status)) {
        goto errorout;
    }

    if (Header->LastFlushedTransaction != 0 && Header->FirstUnflushedOffset < Size) {
        Offset = Header->FirstUnflushedOffset;
        Expected = Header->LastFlushedTransaction + 1;
        MountId = Header->MountId;
    } else {
        // Nothing was ever flushed: the first transaction, if any, is at the start
        Offset = 0;
        Expected = 0;
        MountId = 0;
    }

    for (Used = 0, Count = 0; ; ) {

        ULONG Length, CommitOffset;

        Status = RfsdReadDisk(Vcb, (ULONGLONG) (First + Offset) * BlockSize, BlockSize, Desc, FALSE);
        if (!NT_SUCCESS(Status)) {
            goto errorout;
        }

        Length = Desc->Length;

        if (RtlCompareMemory((PUCHAR) Desc + BlockSize - JOURNAL_MAGIC_FROM_END, JOURNAL_DESC_MAGIC, 8) != 8 ||
            Desc->TransactionId == 0 ||
            (Expected != 0 && (Desc->TransactionId != Expected || Desc->MountId != MountId)) ||
            Length == 0 || Length > Size - 2 || Length > 2 * Half ||
            Length + 2 > Size - Used) {
            break;
        }

        CommitOffset = (Offset + Length + 1) % Size;
        Status = RfsdReadDisk(Vcb, (ULONGLONG) (First + CommitOffset) * BlockSize, BlockSize, Commit, FALSE);
        if (!NT_SUCCESS(Status)) {
            goto errorout;
        }

        if (Commit->TransactionId != Desc->TransactionId || Commit->Length != Length) {
            break;
        }

        if (!Replay) {
            // The transactions share the circular area, so they can't log more blocks than that
            Replay = ExAllocatePoolWithTag(PagedPool, (SIZE_T) Size * sizeof(RFSD_REPLAY), RFSD_POOL_TAG);
            if (!Replay) {
                Status = STATUS_INSUFFICIENT_RESOURCES;
                goto errorout;
            }
        }

        for (i = 0; i < Length; i++) {
            ULONG Block = i < Half ? Desc->RealBlock[i] : Commit->RealBlock[i - Half];

            if (Block >= Sb->s_blocks_count || (Block >= First && Block <= First + Size)) {
                RfsdPrint((DBG_ERROR, "RfsdReplayJournal: transaction %u logs block %u\n", Desc->TransactionId, Block));
                Status = STATUS_FILE_CORRUPT_ERROR;
                goto errorout;
            }
            Replay[Count].Block = Block;
            Replay[Count].JournalBlock = First + (Offset + 1 + i) % Size;
            Replay[Count].Order = Count;
            Count++;
        }

        Expected = Desc->TransactionId + 1;
        MountId = Desc->MountId;
        Used += Length + 2;
        Offset = (CommitOffset + 1) % Size;

        if (Size - Used < 3) {
            break;
        }
    }

    if (Count) {

        ULONG   Kept = 1;
        ULONG   SuperBlock = SUPER_BLOCK_OFFSET / BlockSize;

        qsort(Replay, Count, sizeof(RFSD_REPLAY), RfsdCompareReplay);
        for (i = 1; i < Count; i++) {
            if (Replay[i].Block != Replay[Kept - 1].Block) {
                Replay[Kept++] = Replay[i];
            }
        }

        Vcb->Replay = Replay;
        Vcb->ReplayCount = Kept;
        Replay = NULL;

        // The super block is logged like any other: its copy may give another root
        if (RfsdMapBlock(Vcb, SuperBlock) != SuperBlock) {

            PRFSD_SUPER_BLOCK Logged = (PRFSD_SUPER_BLOCK) Desc;

            Status = RfsdReadDisk(Vcb,
                (ULONGLONG) RfsdMapBlock(Vcb, SuperBlock) * BlockSize + SUPER_BLOCK_OFFSET % BlockSize,
                SUPER_BLOCK_SIZE, Logged, FALSE);
            if (!NT_SUCCESS(Status)) {
                goto errorout;
            }
            if (!SuperblockContainsMagicKey(Logged) || Logged->s_blocksize != Sb->s_blocksize ||
                Logged->s_blocks_count != Sb->s_blocks_count) {
                Status = STATUS_FILE_CORRUPT_ERROR;
                goto errorout;
            }
            RtlCopyMemory(Sb, Logged, SUPER_BLOCK_SIZE);
        }

        RfsdPrint((DBG_INFO, "RfsdReplayJournal: %u blocks read from the journal\n", Kept));
    }

    Status = STATUS_SUCCESS;

errorout:

    if (!NT_SUCCESS(Status)) {
        RfsdFreeReplay(Vcb);
    }
    if (Replay) {
        ExFreePool(Replay);
    }
    ExFreePool(Desc);

    return Status;
}
