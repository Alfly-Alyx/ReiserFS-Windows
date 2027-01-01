/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             object.c
 * PURPOSE:          Files and directories: grow, shorten, create, rename, delete.
 *
 * Called by change.c, which decides when a volume can be changed.
 *
 * Each function is one transaction, so that it is done entirely or not at all.  Only the
 * files that touch more blocks than a transaction can hold need several.  The volume is
 * correct after each of them, and an interruption leaves:
 *   - a file being written that contains the beginning of what was written;
 *   - a file being shortened or deleted that is not yet as short as asked.
 *
 * Contents go straight to their blocks before the commit, as in transact.c.  A block that
 * is not part of the file yet can be written at any time: nothing refers to it.
 *
 * Only for volumes and files of format 3.6, and for directories sorted with the r5 hash.
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"

#if RFSD_JOURNAL_WRITE

/* DEFINITIONS *************************************************************/

/* What one step may still need: two paths, their neighbours, new nodes, bitmaps */
#define RFSD_ROOM_FOR_STEP      64

#define RFSD_MAX_NAME           255
#define RFSD_LINK_MAX           64535       /* Directories with more have a count of 1 */
#define RFSD_ENTRY_VISIBLE      4
#define RFSD_DOT_OFFSET         1
#define RFSD_DOT_DOT_OFFSET     2

#define RFSD_IS_TYPE(Inode, Type)   (((Inode)->i_mode & 0xF000) == (Type))
#define RFSD_REGULAR            0x8000
#define RFSD_DIRECTORY          0x4000
#define RFSD_SYMLINK            0xA000

#define MOVE_AT_ONCE    256                     /* Blocks copied together by RfsdMoveFile */
#define RFSD_MAX_POINTERS(BlockSize)    ((ULONG) (RFSD_ITEM_MAX(BlockSize) / sizeof(ULONG)))

/* Where a name is, or would be, in a directory */
typedef struct _RFSD_NAME_PLACE {
    BOOLEAN             Found;
    RFSD_TREE_KEY       Target;             // Object, if found
    ULONG               Offset;             // Of the entry, or for a new one
} RFSD_NAME_PLACE, *PRFSD_NAME_PLACE;

static VOID RfsdMakeKey(OUT PRFSD_TREE_KEY TreeKey, IN ULONG DirId, IN ULONG ObjectId, IN ULONGLONG Offset, IN ULONG Type);
static NTSTATUS RfsdGetInode(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object, IN BOOLEAN Change, OUT PRFSD_INODE *Inode);
static NTSTATUS RfsdGetLastItem(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object, IN ULONGLONG Offset, OUT PRFSD_TREE_PATH Path, OUT PRFSD_TREE_KEY Key, OUT PRFSD_ITEM_HEAD *Head);
static NTSTATUS RfsdGetPointers(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object, IN ULONG Index, OUT PRFSD_TREE_PATH Path, OUT PBOOLEAN Replace, OUT PRFSD_TREE_KEY Key, OUT PULONG Pointers, OUT PULONG Count);
static NTSTATUS RfsdPutPointers(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_PATH Path, IN BOOLEAN Replace, IN PRFSD_TREE_KEY Key, IN PULONG Pointers, IN ULONG Count);
static NTSTATUS RfsdMoveTailToBlock(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object);
static NTSTATUS RfsdCommitCut(IN PRFSD_VCB Vcb, IN ULONGLONG Size);
static NTSTATUS RfsdClearBlockEnd(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object, IN ULONGLONG Size);
static NTSTATUS RfsdCutFile(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object, IN ULONGLONG Size, IN ULONG Time);
static ULONG RfsdHashName(IN PCSTR Name, IN ULONG Length);
static NTSTATUS RfsdCheckName(IN PRFSD_VCB Vcb, IN PCSTR Name, IN ULONG Length);
static NTSTATUS RfsdFindName(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Directory, IN PCSTR Name, IN ULONG Length, OUT PRFSD_NAME_PLACE Place);
static NTSTATUS RfsdGetEntries(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Directory, IN ULONG Offset, IN ULONG Spare, OUT PRFSD_TREE_PATH Path, OUT PRFSD_TREE_ENTRY *Entries, OUT PULONG Count, OUT PULONG Index);
static NTSTATUS RfsdPutEntries(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_PATH Path, IN PRFSD_TREE_ENTRY Entries, IN ULONG Count);
static NTSTATUS RfsdChangeDirectory(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Directory, IN LONG Size, IN LONG Links, IN ULONG Time);
static NTSTATUS RfsdAddName(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Directory, IN PCSTR Name, IN ULONG Length, IN ULONG Offset, IN PRFSD_TREE_KEY Target, IN LONG Links, IN ULONG Time);
static NTSTATUS RfsdRemoveName(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Directory, IN ULONG Offset, IN LONG Links, IN ULONG Time);
static NTSTATUS RfsdNewObjectId(IN OUT PRFSD_TRANSACTION Transaction, OUT PULONG ObjectId);
static NTSTATUS RfsdFreeObjectId(IN OUT PRFSD_TRANSACTION Transaction, IN ULONG ObjectId);
static NTSTATUS RfsdDropLink(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object, IN ULONG Time);
static NTSTATUS RfsdIsEmptyDirectory(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Directory);
static NTSTATUS RfsdFinish(IN OUT PRFSD_TRANSACTION Transaction, IN NTSTATUS Status);
static BOOLEAN RfsdIsZero(IN PUCHAR Data, IN ULONG Length);

static NTSTATUS RfsdReplaceName(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Directory, IN PRFSD_NAME_PLACE Place, IN PRFSD_TREE_KEY Object, IN ULONG Time);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdMakeKey)
#pragma alloc_text(PAGE, RfsdGetInode)
#pragma alloc_text(PAGE, RfsdGetLastItem)
#pragma alloc_text(PAGE, RfsdFindItemStart)
#pragma alloc_text(PAGE, RfsdGetPointers)
#pragma alloc_text(PAGE, RfsdPutPointers)
#pragma alloc_text(PAGE, RfsdMoveTailToBlock)
#pragma alloc_text(PAGE, RfsdCommitCut)
#pragma alloc_text(PAGE, RfsdClearBlockEnd)
#pragma alloc_text(PAGE, RfsdCutFile)
#pragma alloc_text(PAGE, RfsdHashName)
#pragma alloc_text(PAGE, RfsdCheckName)
#pragma alloc_text(PAGE, RfsdFindName)
#pragma alloc_text(PAGE, RfsdGetEntries)
#pragma alloc_text(PAGE, RfsdPutEntries)
#pragma alloc_text(PAGE, RfsdChangeDirectory)
#pragma alloc_text(PAGE, RfsdAddName)
#pragma alloc_text(PAGE, RfsdRemoveName)
#pragma alloc_text(PAGE, RfsdNewObjectId)
#pragma alloc_text(PAGE, RfsdFreeObjectId)
#pragma alloc_text(PAGE, RfsdDropLink)
#pragma alloc_text(PAGE, RfsdIsEmptyDirectory)
#pragma alloc_text(PAGE, RfsdFinish)
#pragma alloc_text(PAGE, RfsdLookupName)
#pragma alloc_text(PAGE, RfsdIsZero)
#pragma alloc_text(PAGE, RfsdWriteToFile)
#pragma alloc_text(PAGE, RfsdSetFileSize)
#pragma alloc_text(PAGE, RfsdMoveFile)
#pragma alloc_text(PAGE, RfsdCreateObject)
#pragma alloc_text(PAGE, RfsdRemoveObject)
#pragma alloc_text(PAGE, RfsdReplaceName)
#pragma alloc_text(PAGE, RfsdLinkObject)
#pragma alloc_text(PAGE, RfsdSetObjectInfo)
#pragma alloc_text(PAGE, RfsdCheckEmptyDirectory)
#pragma alloc_text(PAGE, RfsdRenameObject)
#endif

/* STAT DATA ****************************************************************/

static VOID
RfsdMakeKey (OUT PRFSD_TREE_KEY TreeKey, IN ULONG DirId, IN ULONG ObjectId, IN ULONGLONG Offset, IN ULONG Type)
{
    PAGED_CODE();

    TreeKey->DirId = DirId;
    TreeKey->ObjectId = ObjectId;
    TreeKey->Offset = Offset;
    TreeKey->Type = Type;
}

/* The result is only good until the next change of the tree. */
static NTSTATUS
RfsdGetInode (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object, IN BOOLEAN Change, OUT PRFSD_INODE *Inode)
{
    RFSD_TREE_KEY   StatKey, Found;
    RFSD_TREE_PATH  Path;
    PUCHAR          Leaf;
    NTSTATUS        Status;

    PAGED_CODE();

    RfsdMakeKey(&StatKey, Object->DirId, Object->ObjectId, 0, RFSD_KEY_TYPE_v2_STAT_DATA);
    Status = RfsdSearchTree(Transaction, &StatKey, &Path);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Path.Item < 0) {
        return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    RfsdUnpackKey(&RFSD_ITEMS(Path.Leaf)[Path.Item].ih_key, &Found);
    if (Found.DirId != Object->DirId || Found.ObjectId != Object->ObjectId || Found.Type != RFSD_KEY_TYPE_v2_STAT_DATA) {
        return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    if (RFSD_ITEMS(Path.Leaf)[Path.Item].ih_item_len != sizeof(RFSD_INODE)) {
        return STATUS_NOT_SUPPORTED;        // Format 3.5
    }
    Leaf = Path.Leaf;
    if (Change) {
        Status = RfsdGetBlockToChange(Transaction, Path.Node[Path.Depth - 1].Block, &Leaf);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
    }
    *Inode = (PRFSD_INODE) RFSD_ITEM_BODY(Leaf, Path.Item);
    return STATUS_SUCCESS;
}

/* Commits, or drops everything after an error. */
static NTSTATUS
RfsdFinish (IN OUT PRFSD_TRANSACTION Transaction, IN NTSTATUS Status)
{
    PAGED_CODE();

    if (NT_SUCCESS(Status)) {
        Status = RfsdCommitTransaction(Transaction);
    }
    RfsdEndTransaction(Transaction);
    return Status;
}

/* CONTENTS OF A FILE *******************************************************/

/* The last item of the object that does not begin after Offset.  It may be the stat data. */
static NTSTATUS
RfsdGetLastItem (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_TREE_KEY           Object,
    IN ULONGLONG                Offset,
    OUT PRFSD_TREE_PATH         Path,
    OUT PRFSD_TREE_KEY          Key,
    OUT PRFSD_ITEM_HEAD         *Head )
{
    RFSD_TREE_KEY   Search;
    NTSTATUS        Status;

    PAGED_CODE();

    RfsdMakeKey(&Search, Object->DirId, Object->ObjectId, Offset, RFSD_KEY_TYPE_v2_DIRENTRY);
    Status = RfsdSearchTree(Transaction, &Search, Path);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Path->Item < 0) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    *Head = &RFSD_ITEMS(Path->Leaf)[Path->Item];
    RfsdUnpackKey(&(*Head)->ih_key, Key);
    return Key->DirId == Object->DirId && Key->ObjectId == Object->ObjectId ? STATUS_SUCCESS : STATUS_FILE_CORRUPT_ERROR;
}

/*
 * Where the item that describes Offset begins in the file, so that a read does not go through all the items before it.
 * Without an answer, 0: everything is read from the beginning, and errors are found there.  Changes nothing, and needs
 * no journal.
 */
ULONGLONG
RfsdFindItemStart (IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Key, IN ULONGLONG Offset)
{
    RFSD_TRANSACTION    Search = { 0 };
    RFSD_TREE_KEY       Object, Found;
    RFSD_TREE_PATH      Path;
    PRFSD_ITEM_HEAD     Head;
    ULONGLONG           Start = 0;

    PAGED_CODE();

    Search.Vcb = Vcb;
    Search.Entry = ExAllocatePoolWithTag(PagedPool, RFSD_TRANSACTION_MAX * sizeof(RFSD_TRANSACTION_BLOCK), RFSD_POOL_TAG);
    if (!Search.Entry) {
        return 0;
    }
    RfsdMakeKey(&Object, Key->k_dir_id, Key->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);
    if (NT_SUCCESS(RfsdGetLastItem(&Search, &Object, Offset + 1, &Path, &Found, &Head)) &&
        (Found.Type == RFSD_KEY_TYPE_v2_INDIRECT || Found.Type == RFSD_KEY_TYPE_v2_DIRECT) &&
        Found.Offset % Vcb->BlockSize == 1 && Found.Offset <= Offset + 1) {
        Start = Found.Offset - 1;
    }
    RfsdEndTransaction(&Search);
    return Start;
}

/*
 * Copies the item where the pointer of block Index is, or the one to lengthen, or an empty
 * one that continues the file.  Pointers has room for a full item.
 */
static NTSTATUS
RfsdGetPointers (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_TREE_KEY           Object,
    IN ULONG                    Index,
    OUT PRFSD_TREE_PATH         Path,
    OUT PBOOLEAN                Replace,
    OUT PRFSD_TREE_KEY          Key,
    OUT PULONG                  Pointers,
    OUT PULONG                  Count )
{
    ULONG           BlockSize = Transaction->Vcb->BlockSize;
    ULONG           Max = RFSD_MAX_POINTERS(BlockSize);
    PRFSD_ITEM_HEAD Head;
    NTSTATUS        Status;

    PAGED_CODE();

    RtlZeroMemory(Pointers, Max * sizeof(ULONG));
    *Count = 0;
    *Replace = FALSE;

    Status = RfsdGetLastItem(Transaction, Object, (ULONGLONG) Index * BlockSize + 1, Path, Key, &Head);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Key->Type == RFSD_KEY_TYPE_v2_STAT_DATA) {
        RfsdMakeKey(Key, Object->DirId, Object->ObjectId, 1, RFSD_KEY_TYPE_v2_INDIRECT);
        return STATUS_SUCCESS;
    }
    if (Key->Type != RFSD_KEY_TYPE_v2_INDIRECT || Head->ih_item_len % sizeof(ULONG) || Key->Offset % BlockSize != 1 ||
        Head->ih_item_len / sizeof(ULONG) > Max) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    if (Head->ih_item_len / sizeof(ULONG) == Max && (Key->Offset - 1) / BlockSize + Max <= Index) {
        Key->Offset += (ULONGLONG) Max * BlockSize;     // Full: a new one after it
        return STATUS_SUCCESS;
    }
    *Replace = TRUE;
    *Count = Head->ih_item_len / sizeof(ULONG);
    RtlCopyMemory(Pointers, RFSD_ITEM_BODY(Path->Leaf, Path->Item), Head->ih_item_len);
    return STATUS_SUCCESS;
}

static NTSTATUS
RfsdPutPointers (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_TREE_PATH          Path,
    IN BOOLEAN                  Replace,
    IN PRFSD_TREE_KEY           Key,
    IN PULONG                   Pointers,
    IN ULONG                    Count )
{
    RFSD_TREE_ITEM  Item;

    PAGED_CODE();

    RfsdMakeItem(&Item, Key, Pointers, Count * sizeof(ULONG));
    return RfsdReplaceItems(Transaction, Path, Replace ? Path->Item : Path->Item + 1, Replace ? 1 : 0, &Item, Count > 0 ? 1 : 0);
}

/* The end of a small file may be in the tree.  Moves it to a block of its own. */
static NTSTATUS
RfsdMoveTailToBlock (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object)
{
    PRFSD_VCB       Vcb = Transaction->Vcb;
    PUCHAR          Tail = NULL;
    PULONG          Pointers;
    RFSD_TREE_PATH  Path;
    RFSD_TREE_KEY   Key;
    PRFSD_ITEM_HEAD Head;
    ULONG           Block, Count, Index = 0, First;
    BOOLEAN         Replace;
    NTSTATUS        Status;

    PAGED_CODE();

    for (;;) {
        Status = RfsdGetLastItem(Transaction, Object, RFSD_FILE_MAX(Vcb->BlockSize), &Path, &Key, &Head);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        if (Key.Type != RFSD_KEY_TYPE_v2_DIRECT) {
            break;
        }
        First = (ULONG) ((Key.Offset - 1) % Vcb->BlockSize);
        if (Key.Offset == 0 || First + Head->ih_item_len > Vcb->BlockSize) {
            return STATUS_FILE_CORRUPT_ERROR;
        }
        if (!Tail) {
            Tail = RfsdTransactionMemory(Transaction, Vcb->BlockSize);
            if (!Tail) {
                return STATUS_INSUFFICIENT_RESOURCES;
            }
            RtlZeroMemory(Tail, Vcb->BlockSize);
            Index = (ULONG) ((Key.Offset - 1) / Vcb->BlockSize);
        } else if (Index != (Key.Offset - 1) / Vcb->BlockSize) {
            return STATUS_FILE_CORRUPT_ERROR;
        }
        RtlCopyMemory(Tail + First, RFSD_ITEM_BODY(Path.Leaf, Path.Item), Head->ih_item_len);
        Status = RfsdReplaceItems(Transaction, &Path, Path.Item, 1, NULL, 0);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
    }
    if (!Tail) {
        return STATUS_SUCCESS;
    }

    Pointers = RfsdTransactionMemory(Transaction, RFSD_MAX_POINTERS(Vcb->BlockSize) * sizeof(ULONG));
    if (!Pointers) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Status = RfsdAllocateBlock(Transaction, &Block);
    if (NT_SUCCESS(Status)) {
        Status = RfsdWriteBlock(Vcb, Block, Tail);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetPointers(Transaction, Object, Index, &Path, &Replace, &Key, Pointers, &Count);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if ((Key.Offset - 1) / Vcb->BlockSize + Count != Index) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    Pointers[Count] = Block;
    // The stat data already counts one block for the tail
    return RfsdPutPointers(Transaction, &Path, Replace, &Key, Pointers, Count + 1);
}

/*
 * Before anything is written after the end of a file, in its last block.  If the group has cut a file inside a
 * block, the disk still has the longer file: it must learn of the cut first, or a power failure would give the
 * longer file back with zeros, or new contents, in its place.  The transaction has changed nothing yet.
 */
static NTSTATUS
RfsdCommitCut (IN PRFSD_VCB Vcb, IN ULONGLONG Size)
{
    PAGED_CODE();

    return Vcb->GroupCut && Size % Vcb->BlockSize != 0 ? RfsdSyncVolume(Vcb) : STATUS_SUCCESS;
}

/* The last block of a file may contain anything after the end: it must be zeros before the file grows. */
static NTSTATUS
RfsdClearBlockEnd (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object, IN ULONGLONG Size)
{
    PRFSD_VCB       Vcb = Transaction->Vcb;
    ULONG           InBlock = (ULONG) (Size % Vcb->BlockSize), Index = (ULONG) (Size / Vcb->BlockSize), Block;
    RFSD_TREE_PATH  Path;
    RFSD_TREE_KEY   Key;
    PRFSD_ITEM_HEAD Head;
    PUCHAR          Buffer;
    NTSTATUS        Status;

    PAGED_CODE();

    if (InBlock == 0) {
        return STATUS_SUCCESS;
    }
    Status = RfsdGetLastItem(Transaction, Object, Size, &Path, &Key, &Head);
    if (!NT_SUCCESS(Status) || Key.Type != RFSD_KEY_TYPE_v2_INDIRECT) {
        return Status;
    }
    Index -= (ULONG) ((Key.Offset - 1) / Vcb->BlockSize);
    if (Index >= Head->ih_item_len / sizeof(ULONG)) {
        return STATUS_SUCCESS;
    }
    Block = ((PULONG) RFSD_ITEM_BODY(Path.Leaf, Path.Item))[Index];
    if (Block == 0) {
        return STATUS_SUCCESS;
    }
    Buffer = RfsdTransactionMemory(Transaction, Vcb->BlockSize);
    if (!Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (!RfsdLoadBlock(Vcb, Block, Buffer)) {
        return STATUS_IO_DEVICE_ERROR;
    }
    RtlZeroMemory(Buffer + InBlock, Vcb->BlockSize - InBlock);
    return RfsdWriteBlock(Vcb, Block, Buffer);
}

/*
 * Removes from the end what is after Size, and sets the size.  A tail that is needed was moved
 * to a block before.
 */
static NTSTATUS
RfsdCutFile (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object, IN ULONGLONG Size, IN ULONG Time)
{
    PRFSD_VCB       Vcb = Transaction->Vcb;
    ULONGLONG       Blocks = Size / Vcb->BlockSize + (Size % Vcb->BlockSize != 0);
    RFSD_TREE_PATH  Path;
    RFSD_TREE_KEY   Key;
    RFSD_TREE_ITEM  Item;
    PRFSD_ITEM_HEAD Head;
    PRFSD_INODE     Inode = NULL;
    PULONG          Pointers;
    ULONG           Count, Keep, Freed;
    ULONGLONG       First, Now;
    NTSTATUS        Status;

    PAGED_CODE();

    for (;;) {
        Status = RfsdGetLastItem(Transaction, Object, RFSD_FILE_MAX(Vcb->BlockSize), &Path, &Key, &Head);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        Now = Size;
        Freed = 0;

        if (Key.Type == RFSD_KEY_TYPE_v2_DIRECT && Key.Offset > Size) {
            // The stat data counts one block for the tail, whatever its number of items
            Freed = Key.Offset % Vcb->BlockSize == 1 ? 1 : 0;
            Now = max(Size, Key.Offset - 1);
            Status = RfsdReplaceItems(Transaction, &Path, Path.Item, 1, NULL, 0);

        } else if (Key.Type == RFSD_KEY_TYPE_v2_INDIRECT) {

            First = (Key.Offset - 1) / Vcb->BlockSize;
            Count = Head->ih_item_len / sizeof(ULONG);
            Keep = Blocks <= First ? 0 : (ULONG) min(Blocks - First, Count);

            if (Keep < Count) {
                Item.Head = *Head;
                Item.Body = RfsdTransactionMemory(Transaction, Head->ih_item_len);
                if (!Item.Body) {
                    return STATUS_INSUFFICIENT_RESOURCES;
                }
                RtlCopyMemory(Item.Body, RFSD_ITEM_BODY(Path.Leaf, Path.Item), Head->ih_item_len);
                Pointers = (PULONG) Item.Body;

                while (Count > Keep && RfsdTransactionRoom(Transaction) > RFSD_ROOM_FOR_STEP / 2) {
                    Count--;
                    if (Pointers[Count] != 0) {
                        Status = RfsdReleaseBlock(Transaction, Pointers[Count]);
                        if (!NT_SUCCESS(Status)) {
                            return Status;
                        }
                        Freed++;
                    }
                }
                Item.Head.ih_item_len = (USHORT) (Count * sizeof(ULONG));
                Now = max(Size, (First + Count) * Vcb->BlockSize);
                Status = RfsdReplaceItems(Transaction, &Path, Path.Item, 1, &Item, Count > 0 ? 1 : 0);
            } else {
                Key.Type = RFSD_KEY_TYPE_v2_STAT_DATA;      // Finished
            }
        } else {
            Key.Type = RFSD_KEY_TYPE_v2_STAT_DATA;
        }

        if (NT_SUCCESS(Status)) {
            Status = RfsdGetInode(Transaction, Object, TRUE, &Inode);
        }
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        if (Key.Type == RFSD_KEY_TYPE_v2_STAT_DATA && Size < Inode->i_size && Size % Vcb->BlockSize != 0) {
            Transaction->Cut = TRUE;
        }
        Inode->i_size = Key.Type == RFSD_KEY_TYPE_v2_STAT_DATA ? Size : min(Inode->i_size, Now);
        Inode->sd_blocks -= min(Inode->sd_blocks, Freed * (Vcb->BlockSize / 512));
        Inode->i_mtime = Time;
        Inode->i_ctime = Time;
        if (Key.Type == RFSD_KEY_TYPE_v2_STAT_DATA) {
            return STATUS_SUCCESS;
        }
        if (RfsdTransactionRoom(Transaction) < RFSD_ROOM_FOR_STEP) {
            Status = RfsdCommitStep(Transaction);
            if (!NT_SUCCESS(Status)) {
                return Status;
            }
        }
    }
}

static BOOLEAN
RfsdIsZero (IN PUCHAR Data, IN ULONG Length)
{
    PAGED_CODE();

    return Length == 0 || (Data[0] == 0 && RtlCompareMemory(Data, Data + 1, Length - 1) == Length - 1);
}

NTSTATUS
RfsdWriteToFile (
    IN PRFSD_VCB            Vcb,
    IN PRFSD_KEY_IN_MEMORY  Key,
    IN ULONGLONG            Offset,
    IN PVOID                Data,
    IN ULONG                Length,
    IN ULONG                Time )
{
    ULONG               BlockSize = Vcb->BlockSize, Max = RFSD_MAX_POINTERS(Vcb->BlockSize);
    RFSD_TRANSACTION    Transaction;
    RFSD_TREE_KEY       Object, ItemKey;
    RFSD_TREE_PATH      Path;
    PRFSD_INODE         Inode = NULL;
    PULONG              Pointers;
    PUCHAR              Buffer = NULL, Source, RunData = NULL;
    ULONGLONG           Position = Offset, End = Offset + Length;
    ULONG               Index, Base, Count, Before, Added, InBlock, Part, RunBlock = 0, Run = 0;
    BOOLEAN             Replace, New;
    NTSTATUS            Status;

    PAGED_CODE();

    if (End < Offset || End > RFSD_FILE_MAX(BlockSize)) {
        return STATUS_INVALID_PARAMETER;
    }
    if (Length == 0) {
        return STATUS_SUCCESS;
    }
    RfsdMakeKey(&Object, Key->k_dir_id, Key->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);

    Status = RfsdBeginTransaction(Vcb, &Transaction);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Status = RfsdGetInode(&Transaction, &Object, FALSE, &Inode);
    if (NT_SUCCESS(Status) && !RFSD_IS_TYPE(Inode, RFSD_REGULAR)) {
        Status = STATUS_INVALID_PARAMETER;
    }
    if (NT_SUCCESS(Status) && End > Inode->i_size) {
        Status = RfsdCommitCut(Vcb, Inode->i_size);
    }
    if (NT_SUCCESS(Status)) {
        Buffer = ExAllocatePoolWithTag(PagedPool, BlockSize, RFSD_POOL_TAG);
        Status = Buffer ? RfsdMoveTailToBlock(&Transaction, &Object) : STATUS_INSUFFICIENT_RESOURCES;
    }

    // Beyond the end: the file first grows up to there
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetInode(&Transaction, &Object, TRUE, &Inode);
    }
    if (NT_SUCCESS(Status)) {
        Inode->i_mtime = Time;
        Inode->i_ctime = max(Inode->i_ctime, Time);     // What the cache kept can be older
        if (End > Inode->i_size) {
            ULONGLONG Size = Inode->i_size;

            Inode->i_size = max(Size, Offset);
            Status = RfsdClearBlockEnd(&Transaction, &Object, Size);
        }
    }

    // One item of pointers at a time
    while (NT_SUCCESS(Status) && Position < End) {

        if (RfsdTransactionRoom(&Transaction) < RFSD_ROOM_FOR_STEP) {
            Status = RfsdCommitStep(&Transaction);
            if (!NT_SUCCESS(Status)) {
                break;
            }
        }
        Pointers = RfsdTransactionMemory(&Transaction, Max * sizeof(ULONG));
        if (!Pointers) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
            break;
        }
        Index = (ULONG) (Position / BlockSize);
        Status = RfsdGetPointers(&Transaction, &Object, Index, &Path, &Replace, &ItemKey, Pointers, &Count);
        if (!NT_SUCCESS(Status)) {
            break;
        }
        Base = (ULONG) ((ItemKey.Offset - 1) / BlockSize);
        Before = Count;
        Added = 0;

        // Zeros are holes, up to the first block written
        Count = max(Count, min(Index - Base, Max));

        for (Index -= Base; Position < End && Index < Max; Index++) {
            if (RfsdTransactionRoom(&Transaction) < RFSD_ROOM_FOR_STEP / 2) {
                break;
            }
            InBlock = (ULONG) (Position % BlockSize);
            Part = (ULONG) min(BlockSize - InBlock, End - Position);
            Source = (PUCHAR) Data + (Position - Offset);
            New = Pointers[Index] == 0;

            if (New && Vcb->KeepHoles && RfsdIsZero(Source, Part)) {
                if (Run > 0) {
                    Status = RfsdWriteBlocks(Vcb, RunBlock, Run, RunData);
                    Run = 0;
                    if (!NT_SUCCESS(Status)) {
                        break;
                    }
                }
                Position += Part;
                continue;
            }
            if (New) {
                Status = RfsdAllocateBlock(&Transaction, &Pointers[Index]);
                if (!NT_SUCCESS(Status)) {
                    break;
                }
                Added++;
                Count = max(Count, Index + 1);
            }
            if (Part < BlockSize) {
                if (New) {
                    RtlZeroMemory(Buffer, BlockSize);
                } else if (!RfsdLoadBlock(Vcb, Pointers[Index], Buffer)) {
                    Status = STATUS_IO_DEVICE_ERROR;
                    break;
                }
                RtlCopyMemory(Buffer + InBlock, Source, Part);
                Source = Buffer;
            }

            // Whole blocks that follow one another on the disk go there together
            if (Run > 0 && (Part < BlockSize || Pointers[Index] != RunBlock + Run)) {
                Status = RfsdWriteBlocks(Vcb, RunBlock, Run, RunData);
                Run = 0;
            }
            if (NT_SUCCESS(Status) && Part < BlockSize) {
                Status = RfsdWriteBlock(Vcb, Pointers[Index], Source);
            } else if (Run++ == 0) {
                RunBlock = Pointers[Index];
                RunData = Source;
            }
            if (!NT_SUCCESS(Status)) {
                break;
            }
            Position += Part;
        }

        // Before anything refers to them.  After a failure nothing will: the transaction is dropped.
        if (NT_SUCCESS(Status) && Run > 0) {
            Status = RfsdWriteBlocks(Vcb, RunBlock, Run, RunData);
        }
        Run = 0;

        if (NT_SUCCESS(Status) && (Added > 0 || Count > Before)) {
            Status = RfsdPutPointers(&Transaction, &Path, Replace, &ItemKey, Pointers, Count);
        }
        if (NT_SUCCESS(Status)) {
            Status = RfsdGetInode(&Transaction, &Object, TRUE, &Inode);
        }
        if (NT_SUCCESS(Status)) {
            Inode->i_size = max(Inode->i_size, Position);
            Inode->sd_blocks += Added * (BlockSize / 512);
            Inode->i_mtime = Time;
            Inode->i_ctime = max(Inode->i_ctime, Time);
        }
    }

    if (Buffer) {
        ExFreePool(Buffer);
    }
    return RfsdFinish(&Transaction, Status);
}

NTSTATUS
RfsdSetFileSize (IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Key, IN ULONGLONG Size, IN ULONG Time)
{
    RFSD_TRANSACTION    Transaction;
    RFSD_TREE_KEY       Object;
    PRFSD_INODE         Inode = NULL;
    ULONGLONG           Before = 0;
    NTSTATUS            Status;

    PAGED_CODE();

    if (Size > RFSD_FILE_MAX(Vcb->BlockSize)) {
        return STATUS_INVALID_PARAMETER;
    }
    RfsdMakeKey(&Object, Key->k_dir_id, Key->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);

    Status = RfsdBeginTransaction(Vcb, &Transaction);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Status = RfsdGetInode(&Transaction, &Object, FALSE, &Inode);
    if (NT_SUCCESS(Status)) {
        Before = Inode->i_size;
        if (!RFSD_IS_TYPE(Inode, RFSD_REGULAR)) {
            Status = STATUS_INVALID_PARAMETER;
        }
    }
    if (NT_SUCCESS(Status) && Size > Before) {
        Status = RfsdCommitCut(Vcb, Before);
    }
    if (NT_SUCCESS(Status) && Size > 0) {
        Status = RfsdMoveTailToBlock(&Transaction, &Object);
    }
    if (NT_SUCCESS(Status) && Size > Before) {
        // What is added is a hole: it takes no block
        Status = RfsdClearBlockEnd(&Transaction, &Object, Before);
        if (NT_SUCCESS(Status)) {
            Status = RfsdGetInode(&Transaction, &Object, TRUE, &Inode);
        }
        if (NT_SUCCESS(Status)) {
            Inode->i_size = Size;
            Inode->i_mtime = Time;
            Inode->i_ctime = Time;
        }
    } else if (NT_SUCCESS(Status)) {
        Status = RfsdCutFile(&Transaction, &Object, Size, Time);
    }
    return RfsdFinish(&Transaction, Status);
}

/*
 * Count blocks of the file, from its block Index on, go to Target and after.  A hole gets a block of
 * zeros there: BitLocker makes its files longer, then says where they must be, and writes in these
 * blocks without us.  Each step is committed with its copy made: the file is whole at any moment.
 */
NTSTATUS
RfsdMoveFile (IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Key, IN ULONG Index, IN ULONG Target, IN ULONG Count)
{
    ULONG               BlockSize = Vcb->BlockSize, Max = RFSD_MAX_POINTERS(Vcb->BlockSize);
    RFSD_TRANSACTION    Transaction;
    RFSD_TREE_KEY       Object, ItemKey;
    RFSD_TREE_PATH      Path;
    PRFSD_INODE         Inode = NULL;
    PULONG              Pointers, From, To;
    PUCHAR              Zeros = NULL;
    ULONGLONG           Blocks;
    ULONG               Base, Known, Added, Copied, At, Block, i;
    BOOLEAN             Replace;
    NTSTATUS            Status;

    PAGED_CODE();

    RfsdMakeKey(&Object, Key->k_dir_id, Key->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);

    Status = RfsdBeginTransaction(Vcb, &Transaction);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Status = RfsdGetInode(&Transaction, &Object, FALSE, &Inode);
    if (NT_SUCCESS(Status)) {
        Blocks = Inode->i_size / BlockSize + (Inode->i_size % BlockSize != 0);
        if (!RFSD_IS_TYPE(Inode, RFSD_REGULAR) || Count == 0 || Index >= Blocks ||
            Target >= Vcb->SuperBlock->s_blocks_count || Count > Vcb->SuperBlock->s_blocks_count - Target) {
            Status = STATUS_INVALID_PARAMETER;
        } else {
            Count = (ULONG) min(Count, Blocks - Index);
        }
    }
    if (NT_SUCCESS(Status)) {
        Zeros = ExAllocatePoolWithTag(PagedPool, BlockSize, RFSD_POOL_TAG);
        if (Zeros) {
            RtlZeroMemory(Zeros, BlockSize);
            Status = RfsdMoveTailToBlock(&Transaction, &Object);
        } else {
            Status = STATUS_INSUFFICIENT_RESOURCES;
        }
    }

    while (NT_SUCCESS(Status) && Count > 0) {

        if (RfsdTransactionRoom(&Transaction) < RFSD_ROOM_FOR_STEP) {
            Status = RfsdCommitStep(&Transaction);
            if (!NT_SUCCESS(Status)) {
                break;
            }
        }
        Pointers = RfsdTransactionMemory(&Transaction, 3 * Max * sizeof(ULONG));
        if (!Pointers) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
            break;
        }
        From = Pointers + Max;
        To = From + Max;
        Status = RfsdGetPointers(&Transaction, &Object, Index, &Path, &Replace, &ItemKey, Pointers, &Known);
        if (!NT_SUCCESS(Status)) {
            break;
        }
        Base = (ULONG) ((ItemKey.Offset - 1) / BlockSize);
        Known = max(Known, min(Index - Base, Max));         // Holes up to there
        Added = 0;
        Copied = 0;

        for (At = Index - Base; Count > 0 && At < Max && Copied < MOVE_AT_ONCE; At++, Index++, Target++, Count--) {
            if (RfsdTransactionRoom(&Transaction) < RFSD_ROOM_FOR_STEP / 2) {
                break;
            }
            if (Pointers[At] != Target) {
                Vcb->NextFreeBlock = Target;
                Status = RfsdAllocateBlock(&Transaction, &Block);
                if (NT_SUCCESS(Status) && Block != Target) {
                    Status = STATUS_ALREADY_COMMITTED;      // As NTFS says that it is in use
                }
                if (NT_SUCCESS(Status) && Pointers[At] == 0) {
                    Status = RfsdWriteBlock(Vcb, Target, Zeros);
                    Added++;
                } else if (NT_SUCCESS(Status)) {
                    From[Copied] = Pointers[At];
                    To[Copied++] = Target;
                }
                if (!NT_SUCCESS(Status)) {
                    break;
                }
                Pointers[At] = Target;
            }
            Known = max(Known, At + 1);
        }

        if (NT_SUCCESS(Status) && Copied > 0) {
            Status = RfsdCopyBlocks(Vcb, From, To, Copied);
        }
        for (i = 0; NT_SUCCESS(Status) && i < Copied; i++) {
            Status = RfsdReleaseBlock(&Transaction, From[i]);
        }
        Vcb->NextFreeBlock = Target + Count;        // A new node must not take the place of what follows
        if (NT_SUCCESS(Status) && Added + Copied > 0) {
            Status = RfsdPutPointers(&Transaction, &Path, Replace, &ItemKey, Pointers, Known);
        }
        if (NT_SUCCESS(Status) && Added > 0) {
            Status = RfsdGetInode(&Transaction, &Object, TRUE, &Inode);
            if (NT_SUCCESS(Status)) {
                Inode->sd_blocks += Added * (BlockSize / 512);
            }
        }
    }

    if (Zeros) {
        ExFreePool(Zeros);
    }
    return RfsdFinish(&Transaction, Status);
}

/* Dates that are zero stay as they are.  Writable for the owner only, as Linux creates files. */
NTSTATUS
RfsdSetObjectInfo (
    IN PRFSD_VCB            Vcb,
    IN PRFSD_KEY_IN_MEMORY  Key,
    IN BOOLEAN              SetReadOnly,
    IN BOOLEAN              SetWritable,
    IN ULONG                Atime,
    IN ULONG                Mtime,
    IN ULONG                Time )
{
    RFSD_TRANSACTION    Transaction;
    RFSD_TREE_KEY       Object;
    PRFSD_INODE         Inode = NULL;
    NTSTATUS            Status;

    PAGED_CODE();

    RfsdMakeKey(&Object, Key->k_dir_id, Key->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);

    Status = RfsdBeginTransaction(Vcb, &Transaction);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Status = RfsdGetInode(&Transaction, &Object, TRUE, &Inode);
    if (NT_SUCCESS(Status)) {
        if (SetReadOnly) {
            Inode->i_mode &= ~(S_IWUSR | S_IWGRP | S_IWOTH);
        } else if (SetWritable) {
            Inode->i_mode |= S_IWUSR;
        }
        if (Atime) {
            Inode->i_atime = Atime;
        }
        if (Mtime) {
            Inode->i_mtime = Mtime;
        }
        Inode->i_ctime = Time;
    }
    return RfsdFinish(&Transaction, Status);
}

/* NAMES ********************************************************************/

/* r5 of Linux.  The last seven bits number the names that have the same hash. */
static ULONG
RfsdHashName (IN PCSTR Name, IN ULONG Length)
{
    ULONG Hash = 0, i;

    PAGED_CODE();

    for (i = 0; i < Length; i++) {
        LONG Letter = (signed char) Name[i];

        Hash += (ULONG) (Letter * 16);
        Hash += (ULONG) (Letter >> 4);
        Hash *= 11;
    }
    Hash &= 0x7FFFFF80;
    return Hash ? Hash : 128;
}

static NTSTATUS
RfsdCheckName (IN PRFSD_VCB Vcb, IN PCSTR Name, IN ULONG Length)
{
    PRFSD_SUPER_BLOCK   Sb = Vcb->SuperBlock;
    ULONG               i;

    PAGED_CODE();

    if (Sb->s_hash_function_code != R5_HASH) {
        return STATUS_NOT_SUPPORTED;
    }
    if (Length == 0 || Length > RFSD_MAX_NAME || (Length == 1 && Name[0] == '.') ||
        (Length == 2 && Name[0] == '.' && Name[1] == '.')) {
        return STATUS_OBJECT_NAME_INVALID;
    }
    for (i = 0; i < Length; i++) {
        if (Name[i] == '/' || Name[i] == 0) {
            return STATUS_OBJECT_NAME_INVALID;
        }
    }
    return STATUS_SUCCESS;
}

/* The directory item where the entry of this offset is, or would be. */
static NTSTATUS
RfsdGetEntries (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_TREE_KEY           Directory,
    IN ULONG                    Offset,
    IN ULONG                    Spare,
    OUT PRFSD_TREE_PATH         Path,
    OUT PRFSD_TREE_ENTRY        *Entries,
    OUT PULONG                  Count,
    OUT PULONG                  Index )
{
    PRFSD_ITEM_HEAD Head;
    RFSD_TREE_KEY   Key;
    NTSTATUS        Status;

    PAGED_CODE();

    Status = RfsdGetLastItem(Transaction, Directory, Offset, Path, &Key, &Head);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Key.Type != RFSD_KEY_TYPE_v2_DIRENTRY || Head->u.ih_entry_count == 0) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    *Count = Head->u.ih_entry_count;
    Status = RfsdUnpackEntries(Transaction, Head, RFSD_ITEM_BODY(Path->Leaf, Path->Item), Spare, Entries);
    if (NT_SUCCESS(Status)) {
        for (*Index = 0; *Index < *Count && (*Entries)[*Index].Head.deh_offset < Offset; (*Index)++);
    }
    return Status;
}

static NTSTATUS
RfsdFindName (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_TREE_KEY           Directory,
    IN PCSTR                    Name,
    IN ULONG                    Length,
    OUT PRFSD_NAME_PLACE        Place )
{
    ULONG               Hash = RfsdHashName(Name, Length), Offset = Hash, Count, i, j;
    PRFSD_TREE_ENTRY    Entries = NULL;
    RFSD_TREE_PATH      Path;
    RFSD_TREE_KEY       Next;
    NTSTATUS            Status;

    PAGED_CODE();

    Place->Found = FALSE;
    Place->Offset = Hash;

    for (;;) {
        Status = RfsdGetEntries(Transaction, Directory, Offset, 0, &Path, &Entries, &Count, &i);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        for (; i < Count && (Entries[i].Head.deh_offset & ~0x7F) == Hash; i++) {
            for (j = 0; j < Entries[i].Length && Entries[i].Name[j]; j++);
            if (j == Length && RtlCompareMemory(Entries[i].Name, Name, Length) == Length) {
                Place->Found = TRUE;
                Place->Offset = Entries[i].Head.deh_offset;
                RfsdMakeKey(&Place->Target, Entries[i].Head.deh_dir_id, Entries[i].Head.deh_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);
                return STATUS_SUCCESS;
            }
            // The first number not in use
            if (Entries[i].Head.deh_offset == Place->Offset) {
                Place->Offset++;
            }
        }

        // The names with this hash may go on in the next item
        if (i < Count || !RfsdGetRightKey(Transaction, &Path, &Next) || Next.DirId != Directory->DirId ||
            Next.ObjectId != Directory->ObjectId || (Next.Offset & ~(ULONGLONG) 0x7F) != Hash || Next.Offset <= Offset) {
            return STATUS_SUCCESS;
        }
        Offset = (ULONG) Next.Offset;
    }
}

/* Writes the entries back, in two items if they no longer fit in one. */
static NTSTATUS
RfsdPutEntries (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_PATH Path, IN PRFSD_TREE_ENTRY Entries, IN ULONG Count)
{
    RFSD_ITEM_HEAD  Head = RFSD_ITEMS(Path->Leaf)[Path->Item];
    RFSD_TREE_ITEM  Items[2];
    ULONG           Total = 0, Half = 0, First, i;
    NTSTATUS        Status;

    PAGED_CODE();

    if (Count == 0) {
        return RfsdReplaceItems(Transaction, Path, Path->Item, 1, NULL, 0);
    }
    for (i = 0; i < Count; i++) {
        Total += sizeof(RFSD_DENTRY_HEAD) + Entries[i].Length;
    }
    if (Total <= RFSD_ITEM_MAX(Transaction->Vcb->BlockSize)) {
        Status = RfsdPackEntries(Transaction, &Head, Entries, Count, &Items[0]);
        return NT_SUCCESS(Status) ? RfsdReplaceItems(Transaction, Path, Path->Item, 1, Items, 1) : Status;
    }

    // The names are too short for "." and ".." to be separated here
    for (First = 0; First < Count - 1 && Half < Total / 2; First++) {
        Half += sizeof(RFSD_DENTRY_HEAD) + Entries[First].Length;
    }
    Status = RfsdPackEntries(Transaction, &Head, Entries, First, &Items[0]);
    if (NT_SUCCESS(Status)) {
        Status = RfsdPackEntries(Transaction, &Head, Entries + First, Count - First, &Items[1]);
    }
    return NT_SUCCESS(Status) ? RfsdReplaceItems(Transaction, Path, Path->Item, 1, Items, 2) : Status;
}

/* Size, number of links and times of a directory.  Links is the change in subdirectories. */
static NTSTATUS
RfsdChangeDirectory (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Directory, IN LONG Size, IN LONG Links, IN ULONG Time)
{
    PRFSD_INODE Inode = NULL;
    NTSTATUS    Status;

    PAGED_CODE();

    Status = RfsdGetInode(Transaction, Directory, TRUE, &Inode);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (!RFSD_IS_TYPE(Inode, RFSD_DIRECTORY)) {
        return STATUS_NOT_A_DIRECTORY;
    }
    if (Size < 0 && Inode->i_size < (ULONG) -Size) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    Inode->i_size += Size;
    Inode->sd_blocks = (ULONG) ((Inode->i_size + 511) / 512);
    // As in Linux: 1 means "too many to count", and stays
    if (Inode->i_links_count != 1) {
        Inode->i_links_count += Links;
        if (Inode->i_links_count >= RFSD_LINK_MAX) {
            Inode->i_links_count = 1;
        }
    }
    Inode->i_mtime = Time;
    Inode->i_ctime = Time;
    return STATUS_SUCCESS;
}

static NTSTATUS
RfsdAddName (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_TREE_KEY           Directory,
    IN PCSTR                    Name,
    IN ULONG                    Length,
    IN ULONG                    Offset,
    IN PRFSD_TREE_KEY           Target,
    IN LONG                     Links,
    IN ULONG                    Time )
{
    ULONG               Padded = (Length + 7) & ~7, Count, Index;
    PRFSD_TREE_ENTRY    Entries = NULL;
    RFSD_TREE_PATH      Path;
    PUCHAR              Copy;
    NTSTATUS            Status;

    PAGED_CODE();

    if ((Offset & 0x7F) == 0x7F) {
        return STATUS_DISK_FULL;            // Too many names with one hash
    }
    // Checks the format of the directory first
    Status = RfsdChangeDirectory(Transaction, Directory, sizeof(RFSD_DENTRY_HEAD) + Padded, Links, Time);
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetEntries(Transaction, Directory, Offset, 1, &Path, &Entries, &Count, &Index);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Index < Count && Entries[Index].Head.deh_offset == Offset) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    Copy = RfsdTransactionMemory(Transaction, Padded);
    if (!Copy) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(Copy, Padded);
    RtlCopyMemory(Copy, Name, Length);

    RtlMoveMemory(Entries + Index + 1, Entries + Index, (Count - Index) * sizeof(RFSD_TREE_ENTRY));
    RtlZeroMemory(&Entries[Index], sizeof(RFSD_TREE_ENTRY));
    Entries[Index].Head.deh_offset = Offset;
    Entries[Index].Head.deh_dir_id = Target->DirId;
    Entries[Index].Head.deh_objectid = Target->ObjectId;
    Entries[Index].Head.deh_state = RFSD_ENTRY_VISIBLE;
    Entries[Index].Name = Copy;
    Entries[Index].Length = Padded;
    return RfsdPutEntries(Transaction, &Path, Entries, Count + 1);
}

static NTSTATUS
RfsdRemoveName (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Directory, IN ULONG Offset, IN LONG Links, IN ULONG Time)
{
    PRFSD_TREE_ENTRY    Entries = NULL;
    RFSD_TREE_PATH      Path;
    ULONG               Count, Index;
    LONG                Size;
    NTSTATUS            Status;

    PAGED_CODE();

    Status = RfsdGetEntries(Transaction, Directory, Offset, 0, &Path, &Entries, &Count, &Index);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Index == Count || Entries[Index].Head.deh_offset != Offset) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    Size = (LONG) (sizeof(RFSD_DENTRY_HEAD) + Entries[Index].Length);
    RtlMoveMemory(Entries + Index, Entries + Index + 1, (Count - Index - 1) * sizeof(RFSD_TREE_ENTRY));
    Status = RfsdPutEntries(Transaction, &Path, Entries, Count - 1);
    return NT_SUCCESS(Status) ? RfsdChangeDirectory(Transaction, Directory, -Size, Links, Time) : Status;
}

/* OBJECTS ******************************************************************/

/*
 * The numbers in use are kept after the super block, as an increasing list: from the first to
 * the second are in use, from the second to the third are free, and so on.
 */
static NTSTATUS
RfsdNewObjectId (IN OUT PRFSD_TRANSACTION Transaction, OUT PULONG ObjectId)
{
    PRFSD_SUPER_BLOCK   Sb = NULL;
    PULONG              Map;
    NTSTATUS            Status;

    PAGED_CODE();

    Status = RfsdGetSuperToChange(Transaction, &Sb);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (RtlCompareMemory(Sb->s_magic, REISER2FS_SUPER_MAGIC_STRING, 9) != 9 &&
        (RtlCompareMemory(Sb->s_magic, REISER2FS_JR_SUPER_MAGIC_STRING, 9) != 9 || Sb->s_version != REISERFS_VERSION_2)) {
        return STATUS_NOT_SUPPORTED;        // Format 3.5
    }
    if (Sb->s_oid_cursize < 2 || Sb->s_oid_cursize % 2 || Sb->s_oid_cursize > Sb->s_oid_maxsize ||
        SUPER_BLOCK_OFFSET % Transaction->Vcb->BlockSize + SB_SIZE + Sb->s_oid_maxsize * sizeof(ULONG) > Transaction->Vcb->BlockSize) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    Map = (PULONG) ((PUCHAR) Sb + SB_SIZE);
    if (Map[0] != 1 || Map[1] >= 0xFFFFFFF0) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    *ObjectId = Map[1]++;
    if (Sb->s_oid_cursize > 2 && Map[1] == Map[2]) {
        RtlMoveMemory(Map + 1, Map + 3, (Sb->s_oid_cursize - 3) * sizeof(ULONG));
        Sb->s_oid_cursize -= 2;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
RfsdFreeObjectId (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG ObjectId)
{
    PRFSD_SUPER_BLOCK   Sb = NULL;
    PULONG              Map;
    ULONG               Count, i;
    NTSTATUS            Status;

    PAGED_CODE();

    Status = RfsdGetSuperToChange(Transaction, &Sb);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Sb->s_oid_cursize % 2 || Sb->s_oid_cursize > Sb->s_oid_maxsize ||
        SUPER_BLOCK_OFFSET % Transaction->Vcb->BlockSize + SB_SIZE + Sb->s_oid_maxsize * sizeof(ULONG) > Transaction->Vcb->BlockSize) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    // The server of Linux tells the successive files of one number apart with this
    ((struct reiserfs_super_block *) Sb)->s_inode_generation++;

    Map = (PULONG) ((PUCHAR) Sb + SB_SIZE);
    Count = Sb->s_oid_cursize;
    for (i = 0; i < Count; i += 2) {
        if (ObjectId < Map[i] || ObjectId >= Map[i + 1]) {
            continue;
        }
        if (ObjectId == Map[i]) {
            Map[i]++;
            if (Map[i] == Map[i + 1]) {
                RtlMoveMemory(Map + i, Map + i + 2, (Count - i - 2) * sizeof(ULONG));
                Sb->s_oid_cursize -= 2;
            }
        } else if (ObjectId + 1 == Map[i + 1]) {
            Map[i + 1]--;
        } else if (Count + 2 <= Sb->s_oid_maxsize) {
            RtlMoveMemory(Map + i + 3, Map + i + 1, (Count - i - 1) * sizeof(ULONG));
            Map[i + 1] = ObjectId;
            Map[i + 2] = ObjectId + 1;
            Sb->s_oid_cursize += 2;
        }
        // Otherwise the list is full, and the number is lost, as in Linux
        break;
    }
    return STATUS_SUCCESS;
}

/*
 * One name less.  Without any left, the contents were removed before if they were large, and
 * the object disappears.
 */
static NTSTATUS
RfsdDropLink (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Object, IN ULONG Time)
{
    PRFSD_INODE     Inode = NULL;
    RFSD_TREE_PATH  Path;
    RFSD_TREE_KEY   Key;
    PRFSD_ITEM_HEAD Head;
    NTSTATUS        Status;

    PAGED_CODE();

    Status = RfsdGetInode(Transaction, Object, TRUE, &Inode);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (!RFSD_IS_TYPE(Inode, RFSD_DIRECTORY) && Inode->i_links_count > 1) {
        Inode->i_links_count--;
        Inode->i_ctime = Time;
        return STATUS_SUCCESS;
    }

    // Everything that is left, up to the stat data
    do {
        Status = RfsdGetLastItem(Transaction, Object, RFSD_FILE_MAX(Transaction->Vcb->BlockSize), &Path, &Key, &Head);
        if (NT_SUCCESS(Status) && Key.Type == RFSD_KEY_TYPE_v2_INDIRECT) {
            Status = STATUS_FILE_CORRUPT_ERROR;
        }
        if (NT_SUCCESS(Status)) {
            Status = RfsdReplaceItems(Transaction, &Path, Path.Item, 1, NULL, 0);
        }
    } while (NT_SUCCESS(Status) && Key.Type != RFSD_KEY_TYPE_v2_STAT_DATA);

    return NT_SUCCESS(Status) ? RfsdFreeObjectId(Transaction, Object->ObjectId) : Status;
}

static NTSTATUS
RfsdIsEmptyDirectory (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Directory)
{
    RFSD_TREE_PATH  Path;
    RFSD_TREE_KEY   Key;
    PRFSD_ITEM_HEAD Head;
    NTSTATUS        Status;

    PAGED_CODE();

    Status = RfsdGetLastItem(Transaction, Directory, 0xFFFFFFFF, &Path, &Key, &Head);
    if (NT_SUCCESS(Status) && (Key.Type != RFSD_KEY_TYPE_v2_DIRENTRY || Key.Offset != RFSD_DOT_OFFSET || Head->u.ih_entry_count > 2)) {
        Status = STATUS_DIRECTORY_NOT_EMPTY;
    }
    return Status;
}

/* Before Windows promises to delete it. */
NTSTATUS
RfsdCheckEmptyDirectory (IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Key)
{
    RFSD_TRANSACTION    Transaction;
    RFSD_TREE_KEY       Directory;
    NTSTATUS            Status;

    PAGED_CODE();

    RfsdMakeKey(&Directory, Key->k_dir_id, Key->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);

    Status = RfsdBeginTransaction(Vcb, &Transaction);
    if (NT_SUCCESS(Status)) {
        Status = RfsdIsEmptyDirectory(&Transaction, &Directory);
        RfsdEndTransaction(&Transaction);
    }
    return Status;
}

NTSTATUS
RfsdLookupName (
    IN PRFSD_VCB            Vcb,
    IN PRFSD_KEY_IN_MEMORY  Directory,
    IN PCSTR                Name,
    IN ULONG                Length,
    OUT PRFSD_KEY_IN_MEMORY Key )
{
    RFSD_TRANSACTION    Transaction;
    RFSD_TREE_KEY       Parent;
    RFSD_NAME_PLACE     Place;
    NTSTATUS            Status;

    PAGED_CODE();

    Status = RfsdCheckName(Vcb, Name, Length);
    if (NT_SUCCESS(Status)) {
        Status = RfsdBeginTransaction(Vcb, &Transaction);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    RfsdMakeKey(&Parent, Directory->k_dir_id, Directory->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);
    Status = RfsdFindName(&Transaction, &Parent, Name, Length, &Place);
    if (NT_SUCCESS(Status) && !Place.Found) {
        Status = STATUS_OBJECT_NAME_NOT_FOUND;
    }
    if (NT_SUCCESS(Status)) {
        RtlZeroMemory(Key, sizeof(*Key));
        Key->k_dir_id = Place.Target.DirId;
        Key->k_objectid = Place.Target.ObjectId;
    }
    RfsdEndTransaction(&Transaction);
    return Status;
}

ULONG
RfsdFveFolder (IN PRFSD_VCB Vcb)
{
    static const CHAR   Folder[] = "System Volume Information";
    RFSD_KEY_IN_MEMORY  Root = { 1, 2 }, Key;

    PAGED_CODE();

    return Vcb->FveCount && NT_SUCCESS(RfsdLookupName(Vcb, &Root, Folder, sizeof(Folder) - 1, &Key)) ? Key.k_objectid : 0;
}

/* With LinkTarget, creates a symbolic link.  Nothing checks that the target exists. */
NTSTATUS
RfsdCreateObject (
    IN PRFSD_VCB            Vcb,
    IN PRFSD_KEY_IN_MEMORY  Directory,
    IN PCSTR                Name,
    IN ULONG                Length,
    IN BOOLEAN              IsDirectory,
    IN PCSTR                LinkTarget OPTIONAL,
    IN ULONG                TargetLength,
    IN ULONG                Time,
    OUT PRFSD_KEY_IN_MEMORY Key )
{
    RFSD_TRANSACTION    Transaction;
    RFSD_TREE_KEY       Parent, Object, BodyKey;
    RFSD_NAME_PLACE     Place;
    RFSD_TREE_ITEM      Items[2];
    RFSD_TREE_PATH      Path;
    RFSD_INODE          Inode;
    PRFSD_INODE         ParentInode = NULL;
    PRFSD_SUPER_BLOCK   Sb = NULL;
    UCHAR               Body[2 * sizeof(RFSD_DENTRY_HEAD) + 16];
    PRFSD_DENTRY_HEAD   Dot = (PRFSD_DENTRY_HEAD) Body;
    ULONG               ObjectId = 0, Padded = (TargetLength + 7) & ~7;
    PUCHAR              Target = NULL;
    NTSTATUS            Status;

    PAGED_CODE();

    // As Linux, a target fits in a leaf with the stat data
    if (LinkTarget && (IsDirectory || TargetLength == 0 || TargetLength > Vcb->BlockSize ||
        Padded > Vcb->BlockSize - 24 - 2 * sizeof(RFSD_ITEM_HEAD) - sizeof(RFSD_INODE))) {
        return STATUS_INVALID_PARAMETER;
    }

    Status = RfsdCheckName(Vcb, Name, Length);
    if (NT_SUCCESS(Status)) {
        Status = RfsdBeginTransaction(Vcb, &Transaction);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    RfsdMakeKey(&Parent, Directory->k_dir_id, Directory->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);
    RtlZeroMemory(&Inode, sizeof(Inode));

    Status = RfsdGetInode(&Transaction, &Parent, FALSE, &ParentInode);
    if (NT_SUCCESS(Status)) {
        Inode.i_uid = ParentInode->i_uid;
        Inode.i_gid = ParentInode->i_gid;
        Status = RfsdFindName(&Transaction, &Parent, Name, Length, &Place);
    }
    if (NT_SUCCESS(Status) && Place.Found) {
        Status = STATUS_OBJECT_NAME_COLLISION;
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdNewObjectId(&Transaction, &ObjectId);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetSuperToChange(&Transaction, &Sb);
    }
    if (NT_SUCCESS(Status) && LinkTarget) {
        Target = RfsdTransactionMemory(&Transaction, Padded);
        if (!Target) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    if (NT_SUCCESS(Status)) {
        // Objects are kept near the others of their directory
        RfsdMakeKey(&Object, Parent.ObjectId, ObjectId, 0, RFSD_KEY_TYPE_v2_STAT_DATA);

        Inode.i_mode = IsDirectory ? RFSD_DIRECTORY | 0755 : LinkTarget ? RFSD_SYMLINK | 0777 : RFSD_REGULAR | 0644;
        Inode.i_links_count = IsDirectory ? 2 : 1;
        Inode.i_atime = Inode.i_mtime = Inode.i_ctime = Time;
        Inode.u.i_generation = ((struct reiserfs_super_block *) Sb)->s_inode_generation;
        if (IsDirectory) {
            Inode.i_size = sizeof(Body);
            Inode.sd_blocks = 1;

            RtlZeroMemory(Body, sizeof(Body));
            Dot[0].deh_offset = RFSD_DOT_OFFSET;
            Dot[0].deh_dir_id = Object.DirId;
            Dot[0].deh_objectid = Object.ObjectId;
            Dot[0].deh_location = sizeof(Body) - 8;
            Dot[0].deh_state = RFSD_ENTRY_VISIBLE;
            Dot[1].deh_offset = RFSD_DOT_DOT_OFFSET;
            Dot[1].deh_dir_id = Parent.DirId;
            Dot[1].deh_objectid = Parent.ObjectId;
            Dot[1].deh_location = sizeof(Body) - 16;
            Dot[1].deh_state = RFSD_ENTRY_VISIBLE;
            Body[sizeof(Body) - 8] = '.';
            Body[sizeof(Body) - 16] = '.';
            Body[sizeof(Body) - 15] = '.';

            RfsdMakeKey(&BodyKey, Object.DirId, Object.ObjectId, RFSD_DOT_OFFSET, RFSD_KEY_TYPE_v2_DIRENTRY);
            RfsdMakeItem(&Items[1], &BodyKey, Body, sizeof(Body));
            Items[1].Head.u.ih_entry_count = 2;
        }
        if (LinkTarget) {
            Inode.i_size = TargetLength;
            Inode.sd_blocks = (Padded + 511) / 512;

            RtlZeroMemory(Target, Padded);
            RtlCopyMemory(Target, LinkTarget, TargetLength);
            RfsdMakeKey(&BodyKey, Object.DirId, Object.ObjectId, 1, RFSD_KEY_TYPE_v2_DIRECT);
            RfsdMakeItem(&Items[1], &BodyKey, Target, Padded);

            // Linux and reiserfsck want the target in the old format
            Items[1].Head.ih_version = 0;
            Items[1].Head.ih_key.u.k_offset_v1.k_offset = 1;
            Items[1].Head.ih_key.u.k_offset_v1.k_uniqueness = RFSD_KEY_TYPE_v1_DIRECT;
        }
        RfsdMakeItem(&Items[0], &Object, &Inode, sizeof(Inode));

        Status = RfsdSearchTree(&Transaction, &Object, &Path);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdReplaceItems(&Transaction, &Path, Path.Item + 1, 0, Items, IsDirectory || LinkTarget ? 2 : 1);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdAddName(&Transaction, &Parent, Name, Length, Place.Offset, &Object, IsDirectory ? 1 : 0, Time);
    }
    Status = RfsdFinish(&Transaction, Status);
    if (NT_SUCCESS(Status)) {
        RtlZeroMemory(Key, sizeof(*Key));
        Key->k_dir_id = Object.DirId;
        Key->k_objectid = Object.ObjectId;
    }
    return Status;
}

NTSTATUS
RfsdRemoveObject (IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Directory, IN PCSTR Name, IN ULONG Length, IN ULONG Time)
{
    RFSD_TRANSACTION    Transaction;
    RFSD_TREE_KEY       Parent;
    RFSD_NAME_PLACE     Place;
    PRFSD_INODE         Inode = NULL;
    BOOLEAN             IsDirectory = FALSE;
    NTSTATUS            Status;

    PAGED_CODE();

    Status = RfsdCheckName(Vcb, Name, Length);
    if (NT_SUCCESS(Status)) {
        Status = RfsdBeginTransaction(Vcb, &Transaction);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    RfsdMakeKey(&Parent, Directory->k_dir_id, Directory->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);

    Status = RfsdFindName(&Transaction, &Parent, Name, Length, &Place);
    if (NT_SUCCESS(Status) && !Place.Found) {
        Status = STATUS_OBJECT_NAME_NOT_FOUND;
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetInode(&Transaction, &Place.Target, FALSE, &Inode);
    }
    if (NT_SUCCESS(Status)) {
        IsDirectory = RFSD_IS_TYPE(Inode, RFSD_DIRECTORY);
        if (IsDirectory) {
            Status = RfsdIsEmptyDirectory(&Transaction, &Place.Target);
        } else if (Inode->i_links_count <= 1) {
            Status = RfsdCutFile(&Transaction, &Place.Target, 0, Time);
        }
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdDropLink(&Transaction, &Place.Target, Time);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdRemoveName(&Transaction, &Parent, Place.Offset, IsDirectory ? -1 : 0, Time);
    }
    return RfsdFinish(&Transaction, Status);
}

/*
 * Takes a name from a file, to give it to Object.  A directory never loses its name.  When
 * Object already has the name, it keeps its others: Windows does so too.
 */
static NTSTATUS
RfsdReplaceName (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_TREE_KEY           Directory,
    IN PRFSD_NAME_PLACE         Place,
    IN PRFSD_TREE_KEY           Object,
    IN ULONG                    Time )
{
    PRFSD_INODE     Inode = NULL;
    NTSTATUS        Status;

    PAGED_CODE();

    Status = RfsdGetInode(Transaction, &Place->Target, FALSE, &Inode);
    if (NT_SUCCESS(Status) && RFSD_IS_TYPE(Inode, RFSD_DIRECTORY)) {
        Status = STATUS_OBJECT_NAME_COLLISION;
    }
    if (NT_SUCCESS(Status) && Inode->i_links_count <= 1) {
        if (Place->Target.DirId == Object->DirId && Place->Target.ObjectId == Object->ObjectId) {
            Status = STATUS_FILE_CORRUPT_ERROR;     // Two names, and a count of one
        } else {
            Status = RfsdCutFile(Transaction, &Place->Target, 0, Time);
        }
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdDropLink(Transaction, &Place->Target, Time);
    }
    return NT_SUCCESS(Status) ? RfsdRemoveName(Transaction, Directory, Place->Offset, 0, Time) : Status;
}

/* One more name for a file, or for a symbolic link itself. */
NTSTATUS
RfsdLinkObject (
    IN PRFSD_VCB            Vcb,
    IN PRFSD_KEY_IN_MEMORY  Object,
    IN PRFSD_KEY_IN_MEMORY  Directory,
    IN PCSTR                Name,
    IN ULONG                Length,
    IN BOOLEAN              Replace,
    IN ULONG                Time )
{
    RFSD_TRANSACTION    Transaction;
    RFSD_TREE_KEY       Parent, File;
    RFSD_NAME_PLACE     Place;
    PRFSD_INODE         Inode = NULL;
    NTSTATUS            Status;

    PAGED_CODE();

    Status = RfsdCheckName(Vcb, Name, Length);
    if (NT_SUCCESS(Status)) {
        Status = RfsdBeginTransaction(Vcb, &Transaction);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    RfsdMakeKey(&Parent, Directory->k_dir_id, Directory->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);
    RfsdMakeKey(&File, Object->k_dir_id, Object->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);

    Status = RfsdGetInode(&Transaction, &File, FALSE, &Inode);
    if (NT_SUCCESS(Status) && RFSD_IS_TYPE(Inode, RFSD_DIRECTORY)) {
        Status = STATUS_FILE_IS_A_DIRECTORY;
    }
    if (NT_SUCCESS(Status) && Inode->i_links_count >= RFSD_LINK_MAX) {
        Status = STATUS_TOO_MANY_LINKS;
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdFindName(&Transaction, &Parent, Name, Length, &Place);
    }
    if (NT_SUCCESS(Status) && Place.Found) {
        if (!Replace) {
            Status = STATUS_OBJECT_NAME_COLLISION;
        } else if (Place.Target.DirId == File.DirId && Place.Target.ObjectId == File.ObjectId) {
            RfsdEndTransaction(&Transaction);       // It has this name
            return STATUS_SUCCESS;
        } else {
            Status = RfsdReplaceName(&Transaction, &Parent, &Place, &File, Time);
            if (NT_SUCCESS(Status)) {
                Status = RfsdFindName(&Transaction, &Parent, Name, Length, &Place);
            }
        }
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdAddName(&Transaction, &Parent, Name, Length, Place.Offset, &File, 0, Time);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetInode(&Transaction, &File, TRUE, &Inode);
    }
    if (NT_SUCCESS(Status)) {
        Inode->i_links_count++;
        Inode->i_ctime = Time;
    }
    return RfsdFinish(&Transaction, Status);
}

/* With Replace, a file that has the new name disappears.  A directory never does. */
NTSTATUS
RfsdRenameObject (
    IN PRFSD_VCB            Vcb,
    IN PRFSD_KEY_IN_MEMORY  OldDirectory,
    IN PCSTR                OldName,
    IN ULONG                OldLength,
    IN PRFSD_KEY_IN_MEMORY  NewDirectory,
    IN PCSTR                NewName,
    IN ULONG                NewLength,
    IN BOOLEAN              Replace,
    IN ULONG                Time )
{
    RFSD_TRANSACTION    Transaction;
    RFSD_TREE_KEY       From, To, Above;
    RFSD_NAME_PLACE     Old, New;
    PRFSD_INODE         Inode = NULL;
    PRFSD_TREE_ENTRY    Entries = NULL;
    RFSD_TREE_PATH      Path;
    ULONG               Count, Index, Turn;
    LONG                Links = 0;
    BOOLEAN             IsDirectory = FALSE, Moved;
    NTSTATUS            Status;

    PAGED_CODE();

    Status = RfsdCheckName(Vcb, OldName, OldLength);
    if (NT_SUCCESS(Status)) {
        Status = RfsdCheckName(Vcb, NewName, NewLength);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdBeginTransaction(Vcb, &Transaction);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    RfsdMakeKey(&From, OldDirectory->k_dir_id, OldDirectory->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);
    RfsdMakeKey(&To, NewDirectory->k_dir_id, NewDirectory->k_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);
    Moved = From.DirId != To.DirId || From.ObjectId != To.ObjectId;

    Status = RfsdFindName(&Transaction, &From, OldName, OldLength, &Old);
    if (NT_SUCCESS(Status) && !Old.Found) {
        Status = STATUS_OBJECT_NAME_NOT_FOUND;
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetInode(&Transaction, &Old.Target, FALSE, &Inode);
    }
    if (NT_SUCCESS(Status)) {
        IsDirectory = RFSD_IS_TYPE(Inode, RFSD_DIRECTORY);
        Links = IsDirectory ? 1 : 0;
        Status = RfsdFindName(&Transaction, &To, NewName, NewLength, &New);
    }

    // A directory does not go into itself
    for (Above = To, Turn = 0; NT_SUCCESS(Status) && IsDirectory && Moved; Turn++) {
        if (Above.DirId == Old.Target.DirId && Above.ObjectId == Old.Target.ObjectId) {
            Status = STATUS_INVALID_PARAMETER;
        } else if (Above.ObjectId == REISERFS_ROOT_OBJECTID) {
            break;
        } else if (Turn == 4096 || RfsdTransactionRoom(&Transaction) < RFSD_ROOM_FOR_STEP) {
            Status = STATUS_FILE_CORRUPT_ERROR;
        } else {
            Status = RfsdGetEntries(&Transaction, &Above, RFSD_DOT_DOT_OFFSET, 0, &Path, &Entries, &Count, &Index);
            if (NT_SUCCESS(Status) && (Index == Count || Entries[Index].Head.deh_offset != RFSD_DOT_DOT_OFFSET)) {
                Status = STATUS_FILE_CORRUPT_ERROR;
            }
            if (NT_SUCCESS(Status)) {
                RfsdMakeKey(&Above, Entries[Index].Head.deh_dir_id, Entries[Index].Head.deh_objectid, 0, RFSD_KEY_TYPE_v2_STAT_DATA);
            }
        }
    }

    if (NT_SUCCESS(Status) && New.Found) {
        if (!Moved && New.Offset == Old.Offset) {
            RfsdEndTransaction(&Transaction);       // Its own name: nothing to do
            return STATUS_SUCCESS;
        }
        Status = Replace && !IsDirectory ? RfsdReplaceName(&Transaction, &To, &New, &Old.Target, Time) : STATUS_OBJECT_NAME_COLLISION;
    }

    if (NT_SUCCESS(Status)) {
        Status = RfsdRemoveName(&Transaction, &From, Old.Offset, -Links, Time);
    }
    // The old name is gone: its number may be the one to use
    if (NT_SUCCESS(Status)) {
        Status = RfsdFindName(&Transaction, &To, NewName, NewLength, &New);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdAddName(&Transaction, &To, NewName, NewLength, New.Offset, &Old.Target, Links, Time);
    }

    // ".." of a directory that moved
    if (NT_SUCCESS(Status) && IsDirectory && Moved) {
        Status = RfsdGetEntries(&Transaction, &Old.Target, RFSD_DOT_DOT_OFFSET, 0, &Path, &Entries, &Count, &Index);
        if (NT_SUCCESS(Status) && (Index == Count || Entries[Index].Head.deh_offset != RFSD_DOT_DOT_OFFSET)) {
            Status = STATUS_FILE_CORRUPT_ERROR;
        }
        if (NT_SUCCESS(Status)) {
            Entries[Index].Head.deh_dir_id = To.DirId;
            Entries[Index].Head.deh_objectid = To.ObjectId;
            Status = RfsdPutEntries(&Transaction, &Path, Entries, Count);
        }
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetInode(&Transaction, &Old.Target, TRUE, &Inode);
    }
    if (NT_SUCCESS(Status)) {
        Inode->i_ctime = Time;
    }
    return RfsdFinish(&Transaction, Status);
}

#endif // RFSD_JOURNAL_WRITE
