/*
 * COPYRIGHT:        See COPYING.TXT
 * PROJECT:          ReiserFS file system driver for Windows
 * FILE:             resize.c
 * PURPOSE:          Changes the size of a mounted volume.
 *
 * Larger: the new bitmaps are written first, in blocks that nothing uses yet, then the end of the last
 * bitmap, that nothing reads yet, then the super block, in one sector.
 * Smaller: the blocks after the new end are copied before it and the pointers to them change, a few
 * at a time, in transactions like any other.  Then the super block, in one sector.
 * Unplugged at any time, the volume has one of the two sizes, and all of its files.
 *
 * The partition is changed by the program: before the volume if larger, after it if smaller.
 * The caller holds Vcb->TreeResource exclusively.  No TRIM is on its way: see RfsdOptimize.
 *
 * While a volume shrinks, nothing new goes after its new end, Vcb->ShrinkTo, and the room there,
 * Vcb->ShrinkLost, is no longer promised to anybody.  Both change under Vcb->AheadMutex.
 */

#include "rfsd.h"

#if RFSD_JOURNAL_WRITE

static ULONG RfsdBitmapCount(IN PRFSD_VCB Vcb, IN ULONG Blocks);
static VOID RfsdSetBits(IN OUT PUCHAR Map, IN ULONG From, IN ULONG To, IN BOOLEAN Used);
static NTSTATUS RfsdChangeEnd(IN PRFSD_VCB Vcb, IN ULONG Group, IN ULONG From, IN ULONG End);
static NTSTATUS RfsdWriteSize(IN PRFSD_VCB Vcb, IN ULONG New);
static NTSTATUS RfsdGrow(IN PRFSD_VCB Vcb, IN ULONG New, IN OUT PRFSD_OPTIMIZE Optimize);
static NTSTATUS RfsdMoveOne(IN PRFSD_TRANSACTION Transaction, IN ULONG From, OUT PULONG To);
static NTSTATUS RfsdShrinkLeaf(IN PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize);
static NTSTATUS RfsdIsEndFree(IN PRFSD_VCB Vcb, IN OUT PRFSD_OPTIMIZE Optimize, OUT PBOOLEAN Free);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdBitmapCount)
#pragma alloc_text(PAGE, RfsdSetBits)
#pragma alloc_text(PAGE, RfsdChangeEnd)
#pragma alloc_text(PAGE, RfsdWriteSize)
#pragma alloc_text(PAGE, RfsdGrow)
#pragma alloc_text(PAGE, RfsdMoveOne)
#pragma alloc_text(PAGE, RfsdShrinkLeaf)
#pragma alloc_text(PAGE, RfsdIsEndFree)
#pragma alloc_text(PAGE, RfsdSmallestSize)
#pragma alloc_text(PAGE, RfsdStopShrinking)
#pragma alloc_text(PAGE, RfsdResizeStep)
#pragma alloc_text(PAGE, RfsdRepairEnd)
#endif

#define MOVED_AT_ONCE   128
#define MAPS_AT_ONCE    64
#define LEAVES_AT_ONCE  64
#define SHRINK_MARGIN   256             /* Blocks left free, for the tree and those who write meanwhile */
#define BAD_BLOCKS      0xFFFFFFFF      /* Object of the folder 1 */
#define RFSD_NODE_KEYS(Node)        ((PRFSD_KEY_ON_DISK) ((Node) + sizeof(RFSD_BLOCK_HEAD)))
#define RFSD_NODE_REFS(Node, Keys)  ((PRFSD_DISK_NODE_REF) (RFSD_NODE_KEYS(Node) + (Keys)))

static ULONG
RfsdBitmapCount (IN PRFSD_VCB Vcb, IN ULONG Blocks)
{
    PAGED_CODE();

    return Blocks / (Vcb->BlockSize * 8) + (Blocks % (Vcb->BlockSize * 8) != 0);
}

/* Bits From to To are set or cleared. */
static VOID
RfsdSetBits (IN OUT PUCHAR Map, IN ULONG From, IN ULONG To, IN BOOLEAN Used)
{
    PAGED_CODE();

    for (; From < To; From++) {
        if (Used) {
            Map[From / 8] |= 1 << (From % 8);
        } else {
            Map[From / 8] &= ~(1 << (From % 8));
        }
    }
}

/* The bits From to Bits of the last bitmap that both sizes have.  After the end of the volume they mean
   nothing, but mkreiserfs sets them. */
static NTSTATUS
RfsdChangeEnd (IN PRFSD_VCB Vcb, IN ULONG Group, IN ULONG From, IN ULONG End)
{
    ULONG               Bits = Vcb->BlockSize * 8;
    RFSD_TRANSACTION    Transaction;
    PUCHAR              Map = NULL;
    NTSTATUS            Status;

    PAGED_CODE();

    Status = RfsdBeginTransaction(Vcb, &Transaction);
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetBlockToChange(&Transaction, Group ? Group * Bits : SUPER_BLOCK_OFFSET / Vcb->BlockSize + 1, &Map);
    }
    if (NT_SUCCESS(Status)) {
        RfsdSetBits(Map, From, End, FALSE);
        RfsdSetBits(Map, End, Bits, TRUE);
        Status = RfsdCommitTransaction(&Transaction);
    }
    RfsdEndTransaction(&Transaction);
    return NT_SUCCESS(Status) ? RfsdSyncVolume(Vcb) : Status;
}

/* A change of size may have been cut just before or after the super block: only the end of the last bitmap can then be wrong. */
NTSTATUS
RfsdRepairEnd (IN PRFSD_VCB Vcb)
{
    ULONG       Bits = Vcb->BlockSize * 8, Group = (Vcb->SuperBlock->s_blocks_count - 1) / Bits;
    ULONG       End = Vcb->SuperBlock->s_blocks_count - Group * Bits, Bit;
    PUCHAR      Map = NULL;
    NTSTATUS    Status = STATUS_SUCCESS;

    PAGED_CODE();

    Map = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    if (!Map) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (RfsdLoadBlock(Vcb, Group ? Group * Bits : SUPER_BLOCK_OFFSET / Vcb->BlockSize + 1, Map)) {
        for (Bit = End; Bit < Bits && (Map[Bit / 8] & (1 << (Bit % 8))); Bit++);
        if (Bit < Bits) {
            Status = RfsdChangeEnd(Vcb, Group, End, End);
        }
    }
    ExFreePool(Map);
    return Status;
}

/*
 * The size and the count of free blocks are in one sector.  They are not written through the journal:
 * reiserfsck keeps the size it finds in place when it replays, and would mix the old size with the rest.
 */
static NTSTATUS
RfsdWriteSize (IN PRFSD_VCB Vcb, IN ULONG New)
{
    PRFSD_SUPER_BLOCK   Sb;
    ULONG               Old = Vcb->SuperBlock->s_blocks_count, Block = SUPER_BLOCK_OFFSET / Vcb->BlockSize;
    ULONG               Maps = RfsdBitmapCount(Vcb, New);
    PUCHAR              Buffer;
    NTSTATUS            Status;

    PAGED_CODE();

    Buffer = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    if (!Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    // After this, no transaction can be replayed over the new size
    Status = RfsdSyncVolume(Vcb);
    if (NT_SUCCESS(Status)) {
        Status = RfsdPutInPlace(Vcb);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdWaitForDisk(Vcb);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdReadDisk(Vcb, (ULONGLONG) Block * Vcb->BlockSize, Vcb->BlockSize, Buffer, FALSE);
    }
    if (NT_SUCCESS(Status)) {
        Sb = (PRFSD_SUPER_BLOCK) (Buffer + SUPER_BLOCK_OFFSET % Vcb->BlockSize);
        Sb->s_free_blocks_count += (New - Maps) - (Old - RfsdBitmapCount(Vcb, Old));
        Sb->s_blocks_count = New;
        Sb->s_bmap_nr = (USHORT) (Maps > 0xFFFF ? 0 : Maps);
        Status = RfsdWriteAnywhere(Vcb, Block, 1, Buffer);
        if (NT_SUCCESS(Status)) {
            Status = RfsdWaitForDisk(Vcb);
        }
        if (NT_SUCCESS(Status)) {
            RtlCopyMemory(Vcb->DiskSuper, Sb, SUPER_BLOCK_SIZE);
            ExAcquireFastMutex(&Vcb->AheadMutex);
            RtlCopyMemory(Vcb->SuperBlock, Sb, SUPER_BLOCK_SIZE);
            Vcb->ShrinkTo = 0;
            Vcb->ShrinkLost = 0;
            ExReleaseFastMutex(&Vcb->AheadMutex);
        } else {
            Vcb->GroupFailed = TRUE;                                    // Which size is on the disk?
            Vcb->JournalReady = FALSE;
        }
    }
    ExFreePool(Buffer);
    return Status;
}

/* Optimize->Target: the next bitmap to write. */
static NTSTATUS
RfsdGrow (IN PRFSD_VCB Vcb, IN ULONG New, IN OUT PRFSD_OPTIMIZE Optimize)
{
    ULONG       Bits = Vcb->BlockSize * 8, Old = Vcb->SuperBlock->s_blocks_count, Group = (Old - 1) / Bits, i;
    PUCHAR      Map;
    NTSTATUS    Status = STATUS_SUCCESS;

    PAGED_CODE();

    if (Optimize->Busy == 0) {
        Optimize->Busy = 1;
        Optimize->Target = RfsdBitmapCount(Vcb, Old);
        Optimize->Left = Old;
    } else if (Optimize->Left != Old || Optimize->Target < RfsdBitmapCount(Vcb, Old)) {
        return STATUS_INVALID_PARAMETER;                                // Somebody else changed it
    }
    Map = ExAllocatePoolWithTag(PagedPool, max(Vcb->BlockSize, PAGE_SIZE), RFSD_POOL_TAG);
    if (!Map) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (i = 0; NT_SUCCESS(Status) && i < MAPS_AT_ONCE && Optimize->Target < RfsdBitmapCount(Vcb, New); i++) {
        ULONG Base = Optimize->Target * Bits;

        RtlZeroMemory(Map, Vcb->BlockSize);
        Map[0] = 1;                                                     // The bitmap itself
        RfsdSetBits(Map, min(New - Base, Bits), Bits, TRUE);
        Status = RfsdWriteAnywhere(Vcb, Base, 1, Map);
        Optimize->Target++;
    }
    ExFreePool(Map);
    if (!NT_SUCCESS(Status) || Optimize->Target < RfsdBitmapCount(Vcb, New)) {
        return Status;
    }
    Status = RfsdWaitForDisk(Vcb);
    if (NT_SUCCESS(Status)) {
        Status = RfsdChangeEnd(Vcb, Group, Old - Group * Bits, min(New - Group * Bits, Bits));
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdWriteSize(Vcb, New);
    }
    Optimize->Done = NT_SUCCESS(Status);
    return Status;
}

/* A block to use before the new end.  Vcb->ShrinkTo keeps the allocator there. */
static NTSTATUS
RfsdMoveOne (IN PRFSD_TRANSACTION Transaction, IN ULONG From, OUT PULONG To)
{
    NTSTATUS Status;

    PAGED_CODE();

    Status = RfsdAllocateBlock(Transaction, To);
    return NT_SUCCESS(Status) ? RfsdReleaseBlock(Transaction, From) : Status;
}

/* Moves what the path to the key of Optimize has after the new end.  Moves the key on when nothing is left there. */
static NTSTATUS
RfsdShrinkLeaf (IN PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize)
{
    PRFSD_VCB           Vcb = Transaction->Vcb;
    ULONG               New = Vcb->ShrinkTo, Folder = RfsdFveFolder(Vcb), d, i, j, Count, Block, Moved = 0;
    RFSD_TREE_KEY       Key, Other;
    RFSD_TREE_PATH      Path;
    PRFSD_SUPER_BLOCK   Sb;
    PUCHAR              Node = NULL, Copy = NULL, Parent = NULL;
    PULONG              Pointers, From, To;
    BOOLEAN             Full = FALSE, Need = FALSE;
    NTSTATUS            Status;

    PAGED_CODE();

    Key.DirId = Optimize->DirId;
    Key.ObjectId = Optimize->ObjectId;
    Key.Offset = Optimize->Pieces;
    Key.Type = Optimize->Index;
    Status = RfsdSearchTree(Transaction, &Key, &Path);

    // Most leaves have nothing to move, and must not go through the journal
    for (i = 0; NT_SUCCESS(Status) && !Need && i < ((PRFSD_BLOCK_HEAD) Path.Leaf)->blk_nr_item; i++) {
        PRFSD_ITEM_HEAD Item = &RFSD_ITEMS(Path.Leaf)[i];

        RfsdUnpackKey(&Item->ih_key, &Other);
        if (Other.Type == RFSD_KEY_TYPE_v2_INDIRECT) {
            Pointers = (PULONG) RFSD_ITEM_BODY(Path.Leaf, i);
            for (j = 0; !Need && j < Item->ih_item_len / sizeof(ULONG); j++) {
                Need = Pointers[j] >= New;
            }
        }
    }

    // The nodes, from the root down: the parent is already the new one
    for (d = 0; NT_SUCCESS(Status) && d < Path.Depth; d++) {
        if (Path.Node[d].Block < New) {
            continue;
        }
        Status = RfsdMoveOne(Transaction, Path.Node[d].Block, &Block);
        if (NT_SUCCESS(Status)) {
            Status = RfsdGetBlockToChange(Transaction, Path.Node[d].Block, &Node);
        }
        if (NT_SUCCESS(Status)) {
            Status = RfsdGetNewBlock(Transaction, Block, &Copy);
        }
        if (!NT_SUCCESS(Status)) {
            break;
        }
        RtlCopyMemory(Copy, Node, Vcb->BlockSize);
        RfsdForgetBlock(Transaction, Path.Node[d].Block);
        if (d == 0) {
            Status = RfsdGetSuperToChange(Transaction, &Sb);
            if (NT_SUCCESS(Status)) {
                Sb->s_root_block = Block;
            }
        } else {
            Status = RfsdGetBlockToChange(Transaction, Path.Node[d - 1].Block, &Parent);
            if (NT_SUCCESS(Status)) {
                RFSD_NODE_REFS(Parent, ((PRFSD_BLOCK_HEAD) Parent)->blk_nr_item)[Path.Node[d - 1].Position].dc_block_number = Block;
            }
        }
        Path.Node[d].Block = Block;
        Optimize->Moved++;
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    From = RfsdTransactionMemory(Transaction, 2 * MOVED_AT_ONCE * sizeof(ULONG));
    if (!From) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    To = From + MOVED_AT_ONCE;
    Status = Need ? RfsdGetBlockToChange(Transaction, Path.Node[Path.Depth - 1].Block, &Node) : STATUS_SUCCESS;
    for (i = 0; Need && NT_SUCCESS(Status) && !Full && i < ((PRFSD_BLOCK_HEAD) Node)->blk_nr_item; i++) {
        PRFSD_ITEM_HEAD Item = &RFSD_ITEMS(Node)[i];

        RfsdUnpackKey(&Item->ih_key, &Other);
        if (Other.Type != RFSD_KEY_TYPE_v2_INDIRECT) {
            continue;
        }
        Pointers = (PULONG) RFSD_ITEM_BODY(Node, i);
        Count = Item->ih_item_len / sizeof(ULONG);
        for (j = 0; NT_SUCCESS(Status) && j < Count; j++) {
            if (Pointers[j] < New) {
                continue;                                               // Holes too
            }
            if ((Other.DirId == 1 && Other.ObjectId == BAD_BLOCKS) || (Folder && Other.DirId == Folder)) {
                Status = STATUS_NOT_SUPPORTED;                          // See RfsdSmallestSize: made meanwhile
                break;
            }
            if (Moved == MOVED_AT_ONCE) {
                Full = TRUE;                                            // The same leaf again
                break;
            }
            Status = RfsdMoveOne(Transaction, Pointers[j], &Block);
            if (NT_SUCCESS(Status)) {
                From[Moved] = Pointers[j];
                To[Moved++] = Block;
                Pointers[j] = Block;
            }
        }
    }
    if (NT_SUCCESS(Status) && Moved > 0) {
        Status = RfsdCopyBlocks(Vcb, From, To, Moved);
        Optimize->Moved += Moved;
    }
    if (!NT_SUCCESS(Status) || Full) {
        return Status;
    }
    if (RfsdGetRightKey(Transaction, &Path, &Key)) {
        Optimize->DirId = Key.DirId;
        Optimize->ObjectId = Key.ObjectId;
        Optimize->Pieces = Key.Offset;
        Optimize->Index = (ULONG) Key.Type;
    } else {
        Optimize->Busy = 2;
    }
    return STATUS_SUCCESS;
}

/* Is anything but bitmaps still after the new end?  Optimize->Target: the next bitmap to read, 0 at the end. */
static NTSTATUS
RfsdIsEndFree (IN PRFSD_VCB Vcb, IN OUT PRFSD_OPTIMIZE Optimize, OUT PBOOLEAN Free)
{
    ULONG   Bits = Vcb->BlockSize * 8, Blocks = Vcb->SuperBlock->s_blocks_count, Base, Bit, End, i;
    PUCHAR  Map;

    PAGED_CODE();

    Map = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
    if (!Map) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    *Free = TRUE;
    Optimize->Target = max(Optimize->Target, Vcb->ShrinkTo / Bits);
    for (i = 0; *Free && i < MAPS_AT_ONCE && Optimize->Target < RfsdBitmapCount(Vcb, Blocks); i++, Optimize->Target++) {
        Base = Optimize->Target * Bits;
        End = min(Bits, Blocks - Base);
        if (!RfsdLoadBlock(Vcb, Base ? Base : SUPER_BLOCK_OFFSET / Vcb->BlockSize + 1, Map)) {
            ExFreePool(Map);
            return STATUS_IO_DEVICE_ERROR;
        }
        for (Bit = Vcb->ShrinkTo > Base ? Vcb->ShrinkTo - Base : 1; *Free && Bit < End; Bit++) {
            *Free = !(Map[Bit / 8] & (1 << (Bit % 8)));
        }
    }
    ExFreePool(Map);
    if (*Free && Optimize->Target == RfsdBitmapCount(Vcb, Blocks)) {
        Optimize->Target = 0;
    }
    return STATUS_SUCCESS;
}

/* The fewest blocks that the volume can have now.  Some of what it holds cannot move. */
NTSTATUS
RfsdSmallestSize (IN PRFSD_VCB Vcb, OUT PULONG Blocks)
{
    PRFSD_SUPER_BLOCK   Sb = Vcb->SuperBlock;
    ULONG               Bits = Vcb->BlockSize * 8, Last;
    ULONGLONG           Used, Size;
    NTSTATUS            Status;

    PAGED_CODE();

    Status = RfsdLastFixedBlock(Vcb, &Last);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Last = max(Last, Sb->s_journal.jp_journal_1st_block + Sb->s_journal.jp_journal_size);

    // Everything but the bitmaps, whose number depends on the size
    Used = (ULONGLONG) Sb->s_blocks_count - Sb->s_free_blocks_count - RfsdBitmapCount(Vcb, Sb->s_blocks_count) +
           Vcb->AheadBlocks + SHRINK_MARGIN;
    Size = Used + (Used + Bits - 2) / (Bits - 1);
    Size = max(Size, (ULONGLONG) Last + 1);
    if (Size % Bits == 1) {
        Size++;                                                         // A bitmap for nothing else
    }
    *Blocks = (ULONG) min(Size, Sb->s_blocks_count);
    return STATUS_SUCCESS;
}

/* The program is gone, or failed: the volume keeps its size, and what was moved is where it should be. */
VOID
RfsdStopShrinking (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    ExAcquireFastMutex(&Vcb->AheadMutex);
    Vcb->ShrinkTo = 0;
    Vcb->ShrinkLost = 0;
    ExReleaseFastMutex(&Vcb->AheadMutex);
}

/* Optimize->Block: blocks of the volume from now on.  Again and again until Done; any error ends it. */
NTSTATUS
RfsdResizeStep (IN PRFSD_VCB Vcb, IN OUT PRFSD_OPTIMIZE Optimize)
{
    PRFSD_SUPER_BLOCK   Sb = Vcb->SuperBlock;
    ULONG               New = Optimize->Block, Old = Sb->s_blocks_count, Bits = Vcb->BlockSize * 8, Lost, Least, i;
    RFSD_TRANSACTION    Transaction;
    RFSD_OPTIMIZE       Next = *Optimize;
    BOOLEAN             Free;
    NTSTATUS            Status;

    PAGED_CODE();

    if (Vcb->Damaged || Sb->s_fs_state != 0) {
        return STATUS_FILE_CORRUPT_ERROR;                               // To be repaired first
    }
    if (New % Bits == 1) {
        return STATUS_INVALID_PARAMETER;
    }
    if (New >= Old) {
        if (Vcb->ShrinkTo) {
            return STATUS_DEVICE_BUSY;
        }
        if (New > Old) {
            return RfsdGrow(Vcb, New, Optimize);
        }
        Optimize->Done = TRUE;
        return STATUS_SUCCESS;
    }

    if (Optimize->Busy == 0) {
        Lost = Old - New - (RfsdBitmapCount(Vcb, Old) - RfsdBitmapCount(Vcb, New));

        // Everything released before can be used, and what comes now stays before the new end
        Status = RfsdSyncVolume(Vcb);
        if (NT_SUCCESS(Status)) {
            Status = RfsdSmallestSize(Vcb, &Least);
        }
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        if (New < Least) {
            return STATUS_DISK_FULL;
        }
        ExAcquireFastMutex(&Vcb->AheadMutex);
        if (Sb->s_free_blocks_count < (ULONGLONG) Lost + RFSD_AHEAD_ROOM(Vcb, Vcb->AheadBlocks) + SHRINK_MARGIN / 2) {
            Status = STATUS_DISK_FULL;                                  // Promised meanwhile
        } else {
            Vcb->ShrinkTo = New;
            Vcb->ShrinkLost = Lost;
        }
        ExReleaseFastMutex(&Vcb->AheadMutex);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        Next.Busy = 1;
        Next.DirId = Next.ObjectId = Next.Index = Next.Target = Next.TooLong = 0;
        Next.Pieces = 0;
    } else if (Vcb->ShrinkTo != New) {
        return STATUS_INVALID_PARAMETER;                                // Mounted again meanwhile
    }

    if (Next.Busy == 1) {
        RFSD_OPTIMIZE Start = Next;

        Status = RfsdBeginTransaction(Vcb, &Transaction);
        for (i = 0; NT_SUCCESS(Status) && i < LEAVES_AT_ONCE && Next.Busy == 1 && Next.Moved == Start.Moved; i++) {
            Status = RfsdShrinkLeaf(&Transaction, &Next);
        }
        if (NT_SUCCESS(Status)) {
            Status = RfsdCommitTransaction(&Transaction);
        }
        RfsdEndTransaction(&Transaction);
        if (Status == STATUS_DISK_FULL && Vcb->GroupReleased > 0) {
            Status = RfsdSyncVolume(Vcb);                               // What the group released, then the same leaf again
            Next = Start;
        }
    } else {
        Status = RfsdIsEndFree(Vcb, &Next, &Free);
        if (NT_SUCCESS(Status) && !Free) {
            // The tree changed while it was read
            if (Next.TooLong++ > 2) {
                Status = STATUS_FILE_CORRUPT_ERROR;
            }
            Next.Busy = 1;
            Next.DirId = Next.ObjectId = Next.Index = Next.Target = 0;
            Next.Pieces = 0;
        } else if (NT_SUCCESS(Status) && Next.Target == 0) {
            Status = RfsdWriteSize(Vcb, New);
            if (NT_SUCCESS(Status)) {
                ULONG Group = (New - 1) / Bits;

                Next.Done = TRUE;
                // Otherwise the next mount does it
                RfsdChangeEnd(Vcb, Group, New - Group * Bits, New - Group * Bits);
            }
        }
    }
    if (NT_SUCCESS(Status)) {
        *Optimize = Next;
    } else {
        RfsdStopShrinking(Vcb);
    }
    return Status;
}

#endif // RFSD_JOURNAL_WRITE
