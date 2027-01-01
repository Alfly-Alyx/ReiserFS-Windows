/*
 * COPYRIGHT:        See COPYING.TXT
 * PROJECT:          ReiserFS file system driver for Windows
 * FILE:             optimize.c
 * PURPOSE:          Puts together the pieces of the files.
 *
 * The files are taken in the order of the tree, without opening them.  The blocks of a
 * fragmented file are copied to free ones that follow one another, then the pointers change
 * in a transaction like any other: unplugged at any time, the file is either in its old
 * blocks or in the new ones, and its contents are the same.  The old blocks are not used
 * again before the commit.
 *
 * As Windows does, pieces of 64 MB or more stay where they are: reading them from one place
 * would not be faster.
 *
 * The caller holds Vcb->TreeResource exclusively.
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"

#if RFSD_JOURNAL_WRITE

/* DEFINITIONS *************************************************************/

#define LONG_PIECE(Vcb)     ((ULONG) (64 * 1024 * 1024) / (Vcb)->BlockSize)
#define MOVE_BYTES          (1024 * 1024)       /* Moved by one call */
#define MOVE_PART           (64 * 1024)         /* Asked at once from the disk */
#define FILES_AT_ONCE       64
#define ROOM_FOR_MOVE       64                  /* Blocks of the tree and bitmaps that a move may touch */
#define SPARE_BLOCKS        1024                /* Left free for the other programs */

/* The pointers of a file, one after another, without the holes */
typedef struct _RFSD_WALK {
    PRFSD_TRANSACTION   Transaction;
    RFSD_TREE_KEY       Object;
    ULONG               Index;                  // Block of the file after the last one given
    ULONG               Base;                   // Of the item
    ULONG               Count;
    RFSD_TREE_PATH      Path;
    RFSD_TREE_KEY       Key;                    // Of the item
    PULONG              Pointers;               // Copy of the item
} RFSD_WALK, *PRFSD_WALK;

static NTSTATUS RfsdStartWalk(OUT PRFSD_WALK Walk, IN PRFSD_TRANSACTION Transaction, IN PRFSD_OPTIMIZE Optimize, IN ULONG Index);
static NTSTATUS RfsdWalk(IN OUT PRFSD_WALK Walk, OUT PULONG Block);
static BOOLEAN RfsdFollows(IN PRFSD_VCB Vcb, IN ULONG Block, IN ULONG Next);
static NTSTATUS RfsdNextFile(IN OUT PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize);
static NTSTATUS RfsdStillThere(IN PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize);
static NTSTATUS RfsdCountPieces(IN PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize, OUT PBOOLEAN Fragmented);
static NTSTATUS RfsdChooseTarget(IN PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize);
static NTSTATUS RfsdMoveBlocks(IN PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize);
static NTSTATUS RfsdCountFveBlocks(IN PRFSD_TRANSACTION Transaction, IN PRFSD_OPTIMIZE Object, IN OUT PULONG Count);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdStartWalk)
#pragma alloc_text(PAGE, RfsdLastFixedBlock)
#pragma alloc_text(PAGE, RfsdWalk)
#pragma alloc_text(PAGE, RfsdFollows)
#pragma alloc_text(PAGE, RfsdNextFile)
#pragma alloc_text(PAGE, RfsdStillThere)
#pragma alloc_text(PAGE, RfsdCountPieces)
#pragma alloc_text(PAGE, RfsdChooseTarget)
#pragma alloc_text(PAGE, RfsdCopyBlocks)
#pragma alloc_text(PAGE, RfsdMoveBlocks)
#pragma alloc_text(PAGE, RfsdOptimizeFiles)
#pragma alloc_text(PAGE, RfsdCountFveBlocks)
#pragma alloc_text(PAGE, RfsdFveBlocksAreOwned)
#endif

/* POINTERS *****************************************************************/

static NTSTATUS
RfsdStartWalk (OUT PRFSD_WALK Walk, IN PRFSD_TRANSACTION Transaction, IN PRFSD_OPTIMIZE Optimize, IN ULONG Index)
{
    PAGED_CODE();

    RtlZeroMemory(Walk, sizeof(*Walk));
    Walk->Transaction = Transaction;
    Walk->Object.DirId = Optimize->DirId;
    Walk->Object.ObjectId = Optimize->ObjectId;
    Walk->Index = Index;
    Walk->Pointers = RfsdTransactionMemory(Transaction, Transaction->Vcb->BlockSize);
    return Walk->Pointers ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

/* The next block of the file, whose index is Walk->Index - 1, or zero after the last one. */
static NTSTATUS
RfsdWalk (IN OUT PRFSD_WALK Walk, OUT PULONG Block)
{
    ULONG           BlockSize = Walk->Transaction->Vcb->BlockSize;
    PRFSD_ITEM_HEAD Head;
    RFSD_TREE_KEY   Search;
    NTSTATUS        Status;

    PAGED_CODE();

    for (;;) {
        for (; Walk->Index - Walk->Base < Walk->Count; Walk->Index++) {
            if (Walk->Pointers[Walk->Index - Walk->Base]) {
                *Block = Walk->Pointers[Walk->Index++ - Walk->Base];
                return STATUS_SUCCESS;
            }
        }
        *Block = 0;

        // A long file: what was read is no longer needed
        if (RfsdTransactionRoom(Walk->Transaction) < ROOM_FOR_MOVE) {
            Status = RfsdCommitStep(Walk->Transaction);
            if (!NT_SUCCESS(Status)) {
                return Status;
            }
            Walk->Pointers = RfsdTransactionMemory(Walk->Transaction, BlockSize);
            if (!Walk->Pointers) {
                return STATUS_INSUFFICIENT_RESOURCES;
            }
        }

        Search = Walk->Object;
        Search.Offset = (ULONGLONG) Walk->Index * BlockSize + 1;
        Search.Type = RFSD_KEY_TYPE_v2_DIRENTRY;            // After any item that begins there
        Status = RfsdSearchTree(Walk->Transaction, &Search, &Walk->Path);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        if (Walk->Path.Item < 0) {
            return STATUS_FILE_CORRUPT_ERROR;
        }
        Head = &RFSD_ITEMS(Walk->Path.Leaf)[Walk->Path.Item];
        RfsdUnpackKey(&Head->ih_key, &Walk->Key);
        if (Walk->Key.DirId != Walk->Object.DirId || Walk->Key.ObjectId != Walk->Object.ObjectId) {
            return STATUS_FILE_CORRUPT_ERROR;
        }
        if (Walk->Key.Type != RFSD_KEY_TYPE_v2_INDIRECT) {
            return STATUS_SUCCESS;                          // No block, or an end kept in the tree
        }
        if (Head->ih_item_len % sizeof(ULONG) || Head->ih_item_len > BlockSize || Walk->Key.Offset % BlockSize != 1) {
            return STATUS_FILE_CORRUPT_ERROR;
        }
        Walk->Base = (ULONG) ((Walk->Key.Offset - 1) / BlockSize);
        Walk->Count = Head->ih_item_len / sizeof(ULONG);
        if (Walk->Index - Walk->Base >= Walk->Count) {
            return STATUS_SUCCESS;                          // The end
        }
        RtlCopyMemory(Walk->Pointers, RFSD_ITEM_BODY(Walk->Path.Leaf, Walk->Path.Item), Head->ih_item_len);
    }
}

/* A bitmap between two blocks does not separate them: nothing can be put there. */
static BOOLEAN
RfsdFollows (IN PRFSD_VCB Vcb, IN ULONG Block, IN ULONG Next)
{
    PAGED_CODE();

    return Next == Block + 1 || (Next == Block + 2 && (Block + 1) % (Vcb->BlockSize * 8) == 0);
}

/* FILES ********************************************************************/

/* The first file after the one of Optimize, or Done. */
static NTSTATUS
RfsdNextFile (IN OUT PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize)
{
    RFSD_TREE_KEY   Key;
    RFSD_TREE_PATH  Path;
    PRFSD_ITEM_HEAD Head;
    NTSTATUS        Status;

    PAGED_CODE();

    for (;;) {
        if (RfsdTransactionRoom(Transaction) < ROOM_FOR_MOVE) {
            Status = RfsdCommitStep(Transaction);
            if (!NT_SUCCESS(Status)) {
                return Status;
            }
        }
        Key.DirId = Optimize->DirId;
        Key.ObjectId = Optimize->ObjectId;
        Key.Offset = MAXLONGLONG >> 4;                      // An offset has 60 bits
        Key.Type = RFSD_KEY_TYPE_v2_DIRENTRY;
        Status = RfsdSearchTree(Transaction, &Key, &Path);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        if (Path.Item + 1 < ((PRFSD_BLOCK_HEAD) Path.Leaf)->blk_nr_item) {
            Head = &RFSD_ITEMS(Path.Leaf)[Path.Item + 1];
            RfsdUnpackKey(&Head->ih_key, &Key);
        } else if (RfsdGetRightKey(Transaction, &Path, &Key)) {
            // It can be the key of an object that no longer exists
            Key.Offset = 0;
            Key.Type = RFSD_KEY_TYPE_v2_STAT_DATA;
            Status = RfsdSearchTree(Transaction, &Key, &Path);
            if (!NT_SUCCESS(Status)) {
                return Status;
            }
            Head = Path.Item < 0 ? NULL : &RFSD_ITEMS(Path.Leaf)[Path.Item];
        } else {
            Optimize->Done = TRUE;
            return STATUS_SUCCESS;
        }
        if (Key.DirId < Optimize->DirId || (Key.DirId == Optimize->DirId && Key.ObjectId <= Optimize->ObjectId)) {
            return STATUS_FILE_CORRUPT_ERROR;               // Or this would never end
        }
        Optimize->DirId = Key.DirId;
        Optimize->ObjectId = Key.ObjectId;

        if (Head) {
            RfsdUnpackKey(&Head->ih_key, &Key);
            if (Key.DirId == Optimize->DirId && Key.ObjectId == Optimize->ObjectId && Key.Type == RFSD_KEY_TYPE_v2_STAT_DATA &&
                Head->ih_item_len == sizeof(RFSD_INODE) &&
                (((PRFSD_INODE) ((PUCHAR) Path.Leaf + Head->ih_item_location))->i_mode & 0xF000) == 0x8000) {
                return STATUS_SUCCESS;
            }
        }
    }
}

/* The file being moved may have been deleted since the last step: this is not a damaged volume. */
static NTSTATUS
RfsdStillThere (IN PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize)
{
    RFSD_TREE_KEY   Key;
    RFSD_TREE_PATH  Path;
    NTSTATUS        Status;

    PAGED_CODE();

    Key.DirId = Optimize->DirId;
    Key.ObjectId = Optimize->ObjectId;
    Key.Offset = 0;
    Key.Type = RFSD_KEY_TYPE_v2_STAT_DATA;
    Status = RfsdSearchTree(Transaction, &Key, &Path);
    if (NT_SUCCESS(Status)) {
        if (Path.Item >= 0) {
            RfsdUnpackKey(&RFSD_ITEMS(Path.Leaf)[Path.Item].ih_key, &Key);
        }
        if (Path.Item < 0 || Key.DirId != Optimize->DirId || Key.ObjectId != Optimize->ObjectId) {
            Optimize->Busy = FALSE;
            Optimize->Left = 0;
        }
    }
    return Status;
}

static NTSTATUS
RfsdCountPieces (IN PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize, OUT PBOOLEAN Fragmented)
{
    PRFSD_VCB   Vcb = Transaction->Vcb;
    RFSD_WALK   Walk;
    ULONG       Block, Last = 0, Length = 0;
    NTSTATUS    Status;

    PAGED_CODE();

    *Fragmented = FALSE;

    Status = RfsdStartWalk(&Walk, Transaction, Optimize, 0);
    while (NT_SUCCESS(Status)) {
        Status = RfsdWalk(&Walk, &Block);
        if (!NT_SUCCESS(Status) || Block == 0) {
            break;
        }
        Optimize->Blocks++;
        if (Last == 0 || !RfsdFollows(Vcb, Last, Block)) {
            Optimize->Pieces++;
            if (Last != 0 && Length < LONG_PIECE(Vcb)) {
                *Fragmented = TRUE;
            }
            Length = 0;
        }
        Length++;
        Last = Block;
    }
    if (NT_SUCCESS(Status) && Last != 0) {
        Optimize->Files++;
        if (*Fragmented) {
            Optimize->Fragmented++;
        }
    }
    return Status;
}

/*
 * From Optimize->Index on, leaves the pieces that are long enough, or the last one, then
 * finds free blocks for what follows.  Not Busy if nothing is left to do.
 */
static NTSTATUS
RfsdChooseTarget (IN PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize)
{
    PRFSD_VCB   Vcb = Transaction->Vcb;
    RFSD_WALK   Walk;
    ULONG       Block, First = Optimize->Index, Last = 0, Length = 0, Count = 0;
    BOOLEAN     Broken = FALSE;
    NTSTATUS    Status;

    PAGED_CODE();

    Optimize->Left = 0;
    Optimize->Busy = FALSE;

    Status = RfsdStartWalk(&Walk, Transaction, Optimize, First);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    // Count: blocks from First on, no more than a long piece once something is to be moved
    while (!Broken || Count < LONG_PIECE(Vcb)) {
        Status = RfsdWalk(&Walk, &Block);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        if (Block == 0) {
            break;
        }
        if (Last != 0 && !RfsdFollows(Vcb, Last, Block)) {
            if (!Broken && Length >= LONG_PIECE(Vcb)) {
                First = Walk.Index - 1;
                Count = 0;
            } else {
                Broken = TRUE;
            }
            Length = 0;
        }
        Length++;
        Count++;
        Last = Block;
    }
    if (!Broken) {
        return STATUS_SUCCESS;
    }
    Count = min(Count, LONG_PIECE(Vcb));

    if ((Optimize->TooLong != 0 && Count >= Optimize->TooLong) ||
        Vcb->SuperBlock->s_free_blocks_count < (ULONGLONG) Vcb->GroupReleased + Vcb->TrimBlocks + RFSD_AHEAD_ROOM(Vcb, Vcb->AheadBlocks) + Vcb->ShrinkLost + Count + SPARE_BLOCKS) {
        Optimize->Skipped++;
        return STATUS_SUCCESS;
    }
    Status = RfsdFindFreeBlocks(Transaction, Count, &Optimize->Target);
    if (Status == STATUS_DISK_FULL) {
        Optimize->TooLong = Count;
        Optimize->Skipped++;
        return STATUS_SUCCESS;
    }
    if (NT_SUCCESS(Status)) {
        Optimize->Busy = TRUE;
        Optimize->Index = First;
        Optimize->Left = Count;
    }
    return Status;
}

/* From is read first, so that a hard disk only goes there and back. */
NTSTATUS
RfsdCopyBlocks (IN PRFSD_VCB Vcb, IN PULONG From, IN PULONG To, IN ULONG Count)
{
    ULONG       Size = Vcb->BlockSize, Part = max(MOVE_PART / Size, 1), i, n;
    PUCHAR      Buffer;
    NTSTATUS    Status = STATUS_SUCCESS;

    PAGED_CODE();

    Buffer = ExAllocatePoolWithTag(PagedPool, max((SIZE_T) Count * Size, PAGE_SIZE), RFSD_POOL_TAG);
    if (!Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (Vcb->GatherCount > 0) {             // Small contents still wait in memory
        Status = RfsdSyncVolume(Vcb);
    }
    for (i = 0; NT_SUCCESS(Status) && i < Count; i += n) {
        for (n = 1; n < Part && i + n < Count && From[i + n] == From[i] + n; n++);
        Status = RfsdReadDisk(Vcb, (ULONGLONG) From[i] * Size, n * Size, Buffer + (SIZE_T) i * Size, FALSE);
    }
    for (i = 0; NT_SUCCESS(Status) && i < Count; i += n) {
        for (n = 1; n < Part && i + n < Count && To[i + n] == To[i] + n; n++);
        Status = RfsdWriteBlocks(Vcb, To[i], n, Buffer + (SIZE_T) i * Size);
    }
    ExFreePool(Buffer);
    return Status;
}

/* The next blocks of the file, in one item, go to Optimize->Target. */
static NTSTATUS
RfsdMoveBlocks (IN PRFSD_TRANSACTION Transaction, IN OUT PRFSD_OPTIMIZE Optimize)
{
    PRFSD_VCB       Vcb = Transaction->Vcb;
    ULONG           Max = MOVE_BYTES / Vcb->BlockSize, Count = 0, Block, i, Index;
    PULONG          From, To;
    RFSD_WALK       Walk;
    RFSD_TREE_ITEM  Item;
    NTSTATUS        Status;

    PAGED_CODE();

    From = RfsdTransactionMemory(Transaction, 2 * Max * sizeof(ULONG));
    if (!From) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    To = From + Max;

    Status = RfsdStartWalk(&Walk, Transaction, Optimize, Optimize->Index);
    if (NT_SUCCESS(Status)) {
        Status = RfsdWalk(&Walk, &Block);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Block == 0) {
        Optimize->Busy = FALSE;                             // Shortened meanwhile
        return STATUS_SUCCESS;
    }

    // The search has just stopped at the item of this block: Path is still right
    Vcb->NextFreeBlock = Optimize->Target;
    for (Index = Walk.Index - 1; Index - Walk.Base < Walk.Count && Count < min(Max, Optimize->Left); Index++) {
        if (Walk.Pointers[Index - Walk.Base] == 0) {
            continue;
        }
        Status = RfsdAllocateBlock(Transaction, &To[Count]);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        if (To[Count] != Optimize->Target + Count) {
            return STATUS_RETRY;                            // Taken meanwhile
        }
        From[Count++] = Walk.Pointers[Index - Walk.Base];
        Walk.Pointers[Index - Walk.Base] = To[Count - 1];
    }
    Status = RfsdCopyBlocks(Vcb, From, To, Count);
    for (i = 0; NT_SUCCESS(Status) && i < Count; i++) {
        Status = RfsdReleaseBlock(Transaction, From[i]);
    }
    if (NT_SUCCESS(Status)) {
        RfsdMakeItem(&Item, &Walk.Key, Walk.Pointers, Walk.Count * sizeof(ULONG));
        Status = RfsdReplaceItems(Transaction, &Walk.Path, Walk.Path.Item, 1, &Item, 1);
    }
    if (NT_SUCCESS(Status)) {
        Optimize->Index = Index;
        Optimize->Target += Count;
        Optimize->Left -= Count;
        Optimize->Moved += Count;
    }
    return Status;
}

/* BITLOCKER ****************************************************************/

/* How many blocks of the places of BitLocker belong to this object. */
static NTSTATUS
RfsdCountFveBlocks (IN PRFSD_TRANSACTION Transaction, IN PRFSD_OPTIMIZE Object, IN OUT PULONG Count)
{
    PRFSD_VCB   Vcb = Transaction->Vcb;
    RFSD_WALK   Walk;
    ULONG       Block, i;
    NTSTATUS    Status;

    PAGED_CODE();

    Status = RfsdStartWalk(&Walk, Transaction, Object, 0);
    while (NT_SUCCESS(Status)) {
        Status = RfsdWalk(&Walk, &Block);
        if (!NT_SUCCESS(Status) || Block == 0) {
            break;
        }
        for (i = 0; i < Vcb->FveCount; i++) {
            if (Block >= Vcb->FveFirst[i] && Block <= Vcb->FveLast[i]) {
                (*Count)++;
                break;                                      // Two places may share a block
            }
        }
    }
    return Status;
}

/*
 * The driver never writes in a block of the reservation, nor lets a program change the FVE2 files.
 * A block in any other file, or in the tree, would lose its contents: BitLocker reads it as zeros.
 */
BOOLEAN
RfsdFveBlocksAreOwned (IN PRFSD_VCB Vcb)
{
    RFSD_TRANSACTION    Transaction;
    RFSD_OPTIMIZE       Object;
    ULONG               Folder, Block, Count = 0, Wanted = 0, i, j;
    NTSTATUS            Status;

    PAGED_CODE();

    for (i = 0; i < Vcb->FveCount; i++) {
        for (Block = Vcb->FveFirst[i]; Block <= Vcb->FveLast[i] && Block < Vcb->SuperBlock->s_blocks_count; Block++) {
            for (j = 0; j < i && !(Block >= Vcb->FveFirst[j] && Block <= Vcb->FveLast[j]); j++);
            Wanted += j == i;
        }
    }
    Folder = RfsdFveFolder(Vcb);

    Status = RfsdBeginTransaction(Vcb, &Transaction);
    if (!NT_SUCCESS(Status)) {
        return FALSE;
    }

    // The list of bad blocks, where mkreiserfs and reiserfsck put them.  Not there: nothing is counted.
    RtlZeroMemory(&Object, sizeof(Object));
    Object.DirId = 1;
    Object.ObjectId = 0xFFFFFFFF;
    Status = RfsdCountFveBlocks(&Transaction, &Object, &Count);
    if (Status == STATUS_FILE_CORRUPT_ERROR) {
        Status = STATUS_SUCCESS;
    }

    // An object keeps the number of the folder where it was made
    Object.DirId = Folder;
    Object.ObjectId = 0;
    while (NT_SUCCESS(Status) && Folder && Count < Wanted) {
        Status = RfsdNextFile(&Transaction, &Object);
        if (!NT_SUCCESS(Status) || Object.Done || Object.DirId != Folder) {
            break;
        }
        Status = RfsdCountFveBlocks(&Transaction, &Object, &Count);
    }
    RfsdEndTransaction(&Transaction);
    return NT_SUCCESS(Status) && Count == Wanted;
}

/* The last block of what cannot move: the bad blocks, and the places and the files of BitLocker.  0: none. */
NTSTATUS
RfsdLastFixedBlock (IN PRFSD_VCB Vcb, OUT PULONG Last)
{
    RFSD_TRANSACTION    Transaction;
    RFSD_OPTIMIZE       Object;
    RFSD_WALK           Walk;
    ULONG               Folder, Block, i;
    NTSTATUS            Status;

    PAGED_CODE();

    *Last = 0;
    for (i = 0; i < Vcb->FveCount; i++) {
        *Last = max(*Last, min(Vcb->FveLast[i], Vcb->SuperBlock->s_blocks_count - 1));
    }
    Folder = RfsdFveFolder(Vcb);

    Status = RfsdBeginTransaction(Vcb, &Transaction);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    RtlZeroMemory(&Object, sizeof(Object));
    Object.DirId = 1;
    Object.ObjectId = 0xFFFFFFFF;
    for (;;) {
        Status = RfsdStartWalk(&Walk, &Transaction, &Object, 0);
        while (NT_SUCCESS(Status)) {
            Status = RfsdWalk(&Walk, &Block);
            if (!NT_SUCCESS(Status) || Block == 0) {
                break;
            }
            *Last = max(*Last, Block);
        }
        if (Status == STATUS_FILE_CORRUPT_ERROR && Object.DirId == 1) {
            Status = STATUS_SUCCESS;                        // No bad blocks: see RfsdFveBlocksAreOwned
        }
        if (!NT_SUCCESS(Status) || !Folder) {
            break;
        }
        if (Object.DirId == 1) {
            Object.DirId = Folder;
            Object.ObjectId = 0;
        }
        Status = RfsdNextFile(&Transaction, &Object);
        if (!NT_SUCCESS(Status) || Object.Done || Object.DirId != Folder) {
            break;
        }
    }
    RfsdEndTransaction(&Transaction);
    return Status;
}

/* One step: some files are examined, or some blocks of a file are moved. */
NTSTATUS
RfsdOptimizeFiles (IN PRFSD_VCB Vcb, IN OUT PRFSD_OPTIMIZE Optimize)
{
    RFSD_TRANSACTION    Transaction;
    RFSD_OPTIMIZE       Next;
    BOOLEAN             Fragmented;
    ULONG               Files, Try, Folder = RfsdFveFolder(Vcb);
    NTSTATUS            Status = STATUS_SUCCESS;

    PAGED_CODE();

    Optimize->BlockSize = Vcb->BlockSize;

    for (Try = 0; Try < 2; Try++) {

        Next = *Optimize;
        Status = RfsdBeginTransaction(Vcb, &Transaction);

        for (Files = 0; NT_SUCCESS(Status) && !Next.Busy && !Next.Done && Files < FILES_AT_ONCE; Files++) {
            Status = RfsdNextFile(&Transaction, &Next);
            if (!NT_SUCCESS(Status) || Next.Done) {
                break;
            }
            if (Folder && Next.DirId == Folder) {
                continue;                   // BitLocker may keep its keys there: never moved
            }
            Status = RfsdCountPieces(&Transaction, &Next, &Fragmented);
            if (NT_SUCCESS(Status) && Fragmented && Next.Action == RFSD_OPTIMIZE_DEFRAG) {
                Next.Index = 0;
                Status = RfsdChooseTarget(&Transaction, &Next);
            }
        }
        if (NT_SUCCESS(Status) && Files == 0 && Next.Busy) {
            Status = RfsdStillThere(&Transaction, &Next);
        }
        if (NT_SUCCESS(Status) && Files == 0 && Next.Busy && !Next.Done) {
            if (Next.Left == 0) {
                Status = RfsdChooseTarget(&Transaction, &Next);
            }
            if (NT_SUCCESS(Status) && Next.Busy) {
                Status = RfsdMoveBlocks(&Transaction, &Next);
            }
        }
        if (NT_SUCCESS(Status)) {
            Status = RfsdCommitTransaction(&Transaction);
        }
        RfsdEndTransaction(&Transaction);

        if (Status != STATUS_RETRY) {
            break;
        }
        Optimize->Left = 0;                 // Chooses another place, once
        Status = STATUS_SUCCESS;
    }
    if (NT_SUCCESS(Status) && Try < 2) {
        *Optimize = Next;
    }
    return Status;
}

#endif // RFSD_JOURNAL_WRITE
