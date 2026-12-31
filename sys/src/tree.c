/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             tree.c
 * PURPOSE:          Changes to the tree and to the bitmaps, inside a transaction.
 *
 * Called by change.c, which decides when a volume can be changed.
 *
 * Every function works on the copies of the transaction: after an error, the caller drops the
 * transaction and the volume is unchanged.
 *
 * The rules that must hold after each change:
 *  - the key that separates two nodes is the key of the first item on its right;
 *  - an internal node knows how much of each child is used;
 *  - two items of one object and of the same kind are never neighbours in a leaf (they are
 *    joined, or a leaf ends between them);
 *  - an internal node has at least two children.
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"

#if RFSD_JOURNAL_WRITE

/* DEFINITIONS *************************************************************/

/* A child of an internal node.  Without KeyKnown, its first key did not change. */
typedef struct _RFSD_TREE_CHILD {
    RFSD_KEY_ON_DISK    Key;
    BOOLEAN             KeyKnown;
    RFSD_DISK_NODE_REF  Ref;
} RFSD_TREE_CHILD, *PRFSD_TREE_CHILD;

#define RFSD_NODE_KEYS(Node)        ((PRFSD_KEY_ON_DISK) ((Node) + sizeof(RFSD_BLOCK_HEAD)))
#define RFSD_NODE_REFS(Node, Keys)  ((PRFSD_DISK_NODE_REF) (RFSD_NODE_KEYS(Node) + (Keys)))
#define RFSD_LEAF_ROOM(BlockSize)   ((BlockSize) - sizeof(RFSD_BLOCK_HEAD))
#define RFSD_MAX_CHILDREN(BlockSize) \
    ((ULONG) ((RFSD_LEAF_ROOM(BlockSize) + sizeof(RFSD_KEY_ON_DISK)) / (sizeof(RFSD_KEY_ON_DISK) + sizeof(RFSD_DISK_NODE_REF))))

/* The tree of Linux has at most MAX_HEIGHT levels, counting one that does not exist */
#define RFSD_MAX_DEPTH              (RFSD_MAX_BLOCK_LEVEL - 1)

static LONG RfsdCompareTreeKeys(IN PRFSD_TREE_KEY A, IN PRFSD_TREE_KEY B);
static NTSTATUS RfsdGetNode(IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block, IN ULONG Level, OUT PUCHAR *Buffer);
static BOOLEAN RfsdAreNeighbours(IN PRFSD_ITEM_HEAD A, IN PRFSD_ITEM_HEAD B);
static NTSTATUS RfsdJoinItems(IN OUT PRFSD_TRANSACTION Transaction, IN OUT PRFSD_TREE_ITEM A, IN PRFSD_TREE_ITEM B);
static NTSTATUS RfsdAddLeafItems(IN OUT PRFSD_TRANSACTION Transaction, IN PUCHAR Leaf, IN ULONG First, IN ULONG End, IN OUT PRFSD_TREE_ITEM List, IN OUT PULONG Count);
static NTSTATUS RfsdAddItem(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_ITEM Item, IN OUT PRFSD_TREE_ITEM List, IN OUT PULONG Count);
static ULONG RfsdLayOutItems(IN PRFSD_VCB Vcb, IN PRFSD_TREE_ITEM List, IN ULONG Count, IN BOOLEAN Append, OUT PULONG Start);
static VOID RfsdWriteLeaf(IN PRFSD_VCB Vcb, OUT PUCHAR Leaf, IN PRFSD_TREE_ITEM Items, IN ULONG Count);
static VOID RfsdWriteNode(IN PRFSD_VCB Vcb, OUT PUCHAR Node, IN ULONG Level, IN PRFSD_TREE_CHILD Children, IN ULONG Count);
static VOID RfsdReadChildren(IN PUCHAR Node, OUT PRFSD_TREE_CHILD Children);
static NTSTATUS RfsdPlaceNodes(IN OUT PRFSD_TRANSACTION Transaction, IN PULONG Old, IN ULONG OldCount, IN ULONG NewCount, OUT PULONG Block, OUT PUCHAR *Buffer);
static NTSTATUS RfsdUpdateParents(IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_PATH Path, IN ULONG Position, IN ULONG Replaced, IN PRFSD_TREE_CHILD New, IN ULONG NewCount);
static NTSTATUS RfsdGetBitmap(IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block, OUT PRFSD_TRANSACTION_BLOCK *Entry);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdCompareTreeKeys)
#pragma alloc_text(PAGE, RfsdUnpackKey)
#pragma alloc_text(PAGE, RfsdMakeItem)
#pragma alloc_text(PAGE, RfsdGetNode)
#pragma alloc_text(PAGE, RfsdSearchTree)
#pragma alloc_text(PAGE, RfsdGetRightKey)
#pragma alloc_text(PAGE, RfsdUnpackEntries)
#pragma alloc_text(PAGE, RfsdPackEntries)
#pragma alloc_text(PAGE, RfsdAreNeighbours)
#pragma alloc_text(PAGE, RfsdJoinItems)
#pragma alloc_text(PAGE, RfsdAddItem)
#pragma alloc_text(PAGE, RfsdAddLeafItems)
#pragma alloc_text(PAGE, RfsdLayOutItems)
#pragma alloc_text(PAGE, RfsdWriteLeaf)
#pragma alloc_text(PAGE, RfsdWriteNode)
#pragma alloc_text(PAGE, RfsdReadChildren)
#pragma alloc_text(PAGE, RfsdPlaceNodes)
#pragma alloc_text(PAGE, RfsdUpdateParents)
#pragma alloc_text(PAGE, RfsdReplaceItems)
#pragma alloc_text(PAGE, RfsdGetSuperToChange)
#pragma alloc_text(PAGE, RfsdGetBitmap)
#pragma alloc_text(PAGE, RfsdAllocateBlock)
#pragma alloc_text(PAGE, RfsdReleaseBlock)
#pragma alloc_text(PAGE, RfsdFindFreeBlocks)
#endif

/* KEYS *********************************************************************/

static LONG
RfsdCompareTreeKeys (IN PRFSD_TREE_KEY A, IN PRFSD_TREE_KEY B)
{
    PAGED_CODE();

    if (A->DirId != B->DirId)       return A->DirId < B->DirId ? -1 : 1;
    if (A->ObjectId != B->ObjectId) return A->ObjectId < B->ObjectId ? -1 : 1;
    if (A->Offset != B->Offset)     return A->Offset < B->Offset ? -1 : 1;
    if (A->Type != B->Type)         return A->Type < B->Type ? -1 : 1;
    return 0;
}

/* The format of a key shows in its last four bits, as in Linux (le_key_version). */
VOID
RfsdUnpackKey (IN PRFSD_KEY_ON_DISK Disk, OUT PRFSD_TREE_KEY Key)
{
    ULONG Type = (ULONG) Disk->u.k_offset_v2.k_type;

    PAGED_CODE();

    Key->DirId = Disk->k_dir_id;
    Key->ObjectId = Disk->k_objectid;

    if (Type >= RFSD_KEY_TYPE_v2_INDIRECT && Type <= RFSD_KEY_TYPE_v2_DIRENTRY) {
        Key->Offset = Disk->u.k_offset_v2.k_offset;
        Key->Type = Type;
        return;
    }

    Key->Offset = Disk->u.k_offset_v1.k_offset;
    switch (Disk->u.k_offset_v1.k_uniqueness) {
    case RFSD_KEY_TYPE_v1_STAT_DATA:    Key->Type = RFSD_KEY_TYPE_v2_STAT_DATA; break;
    case RFSD_KEY_TYPE_v1_INDIRECT:     Key->Type = RFSD_KEY_TYPE_v2_INDIRECT;  break;
    case RFSD_KEY_TYPE_v1_DIRECT:       Key->Type = RFSD_KEY_TYPE_v2_DIRECT;    break;
    case RFSD_KEY_TYPE_v1_DIRENTRY:     Key->Type = RFSD_KEY_TYPE_v2_DIRENTRY;  break;
    default:                            Key->Type = 15;                         break;
    }
}

/* Directories keep the old format of key; everything else that is created has the new one. */
VOID
RfsdMakeItem (OUT PRFSD_TREE_ITEM Item, IN PRFSD_TREE_KEY Key, IN PVOID Body, IN ULONG Length)
{
    PAGED_CODE();

    RtlZeroMemory(Item, sizeof(*Item));
    Item->Head.ih_key.k_dir_id = Key->DirId;
    Item->Head.ih_key.k_objectid = Key->ObjectId;
    if (Key->Type == RFSD_KEY_TYPE_v2_DIRENTRY) {
        Item->Head.ih_key.u.k_offset_v1.k_offset = (ULONG) Key->Offset;
        Item->Head.ih_key.u.k_offset_v1.k_uniqueness = RFSD_KEY_TYPE_v1_DIRENTRY;
    } else {
        Item->Head.ih_key.u.k_offset_v2.k_offset = Key->Offset;
        Item->Head.ih_key.u.k_offset_v2.k_type = Key->Type;
        Item->Head.ih_version = 1;
        Item->Head.u.ih_free_space_reserved = Key->Type == RFSD_KEY_TYPE_v2_INDIRECT ? 0 : 0xFFFF;
    }
    Item->Head.ih_item_len = (USHORT) Length;
    Item->Body = Body;
}

/* SEARCH *******************************************************************/

/* A block of the tree, as the transaction sees it. */
static NTSTATUS
RfsdGetNode (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block, IN ULONG Level, OUT PUCHAR *Buffer)
{
    PRFSD_TRANSACTION_BLOCK Entry;
    NTSTATUS                Status;

    PAGED_CODE();

    Status = RfsdGetBlockToRead(Transaction, Block, &Entry);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (!Entry->Checked) {
        if (!RfsdIsTreeBlockValid(Transaction->Vcb, Entry->Buffer)) {
            return STATUS_FILE_CORRUPT_ERROR;
        }
        Entry->Checked = TRUE;
    }
    if (((PRFSD_BLOCK_HEAD) Entry->Buffer)->blk_level != Level) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    *Buffer = Entry->Buffer;
    return STATUS_SUCCESS;
}

/* The path is only good until the next change of the tree. */
NTSTATUS
RfsdSearchTree (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_KEY Key, OUT PRFSD_TREE_PATH Path)
{
    ULONG                   BlockSize = Transaction->Vcb->BlockSize;
    PRFSD_TRANSACTION_BLOCK Entry;
    PRFSD_SUPER_BLOCK       Sb;
    PUCHAR                  Node;
    RFSD_TREE_KEY           Other;
    ULONG                   Block, Depth, Low, High, Middle, d;
    NTSTATUS                Status;

    PAGED_CODE();

    Status = RfsdGetBlockToRead(Transaction, SUPER_BLOCK_OFFSET / BlockSize, &Entry);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Sb = (PRFSD_SUPER_BLOCK) (Entry->Buffer + SUPER_BLOCK_OFFSET % BlockSize);
    Block = Sb->s_root_block;
    Depth = Sb->s_tree_height - 1;
    if (Depth == 0 || Depth > RFSD_MAX_BLOCK_LEVEL) {
        return STATUS_FILE_CORRUPT_ERROR;
    }

    Path->Depth = Depth;
    for (d = 0; ; d++) {
        ULONG Count;

        Status = RfsdGetNode(Transaction, Block, Depth - d, &Node);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        Count = ((PRFSD_BLOCK_HEAD) Node)->blk_nr_item;

        // How many keys are not after the one searched
        for (Low = 0, High = Count; Low < High; ) {
            Middle = (Low + High) / 2;
            RfsdUnpackKey(d == Depth - 1 ? &RFSD_ITEMS(Node)[Middle].ih_key : &RFSD_NODE_KEYS(Node)[Middle], &Other);
            if (RfsdCompareTreeKeys(&Other, Key) <= 0) {
                Low = Middle + 1;
            } else {
                High = Middle;
            }
        }

        Path->Node[d].Block = Block;
        Path->Node[d].Position = Low;
        if (d == Depth - 1) {
            Path->Leaf = Node;
            Path->Item = (LONG) Low - 1;
            return STATUS_SUCCESS;
        }
        Block = RFSD_NODE_REFS(Node, Count)[Low].dc_block_number;
    }
}

/* The key of the first item of the next leaf. */
BOOLEAN
RfsdGetRightKey (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_PATH Path, OUT PRFSD_TREE_KEY Key)
{
    PUCHAR  Node;
    ULONG   d;

    PAGED_CODE();

    for (d = Path->Depth - 1; d-- > 0; ) {
        if (!NT_SUCCESS(RfsdGetNode(Transaction, Path->Node[d].Block, Path->Depth - d, &Node))) {
            return FALSE;
        }
        if (Path->Node[d].Position < ((PRFSD_BLOCK_HEAD) Node)->blk_nr_item) {
            RfsdUnpackKey(&RFSD_NODE_KEYS(Node)[Path->Node[d].Position], Key);
            return TRUE;
        }
    }
    return FALSE;
}

/* DIRECTORY ITEMS **********************************************************/

/* The names stay where they are: Body must live as long as the entries. */
NTSTATUS
RfsdUnpackEntries (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_ITEM_HEAD          Head,
    IN PUCHAR                   Body,
    IN ULONG                    Spare,
    OUT PRFSD_TREE_ENTRY        *Entries )
{
    ULONG               Count = Head->u.ih_entry_count, End = Head->ih_item_len, i;
    PRFSD_DENTRY_HEAD   Dentry = (PRFSD_DENTRY_HEAD) Body;

    PAGED_CODE();

    *Entries = RfsdTransactionMemory(Transaction, (Count + Spare) * sizeof(RFSD_TREE_ENTRY));
    if (!*Entries) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (i = 0; i < Count; i++) {
        if (Dentry[i].deh_location > End || Dentry[i].deh_location < Count * sizeof(RFSD_DENTRY_HEAD)) {
            return STATUS_FILE_CORRUPT_ERROR;
        }
        (*Entries)[i].Head = Dentry[i];
        (*Entries)[i].Name = Body + Dentry[i].deh_location;
        (*Entries)[i].Length = End - Dentry[i].deh_location;
        End = Dentry[i].deh_location;
    }
    return STATUS_SUCCESS;
}

NTSTATUS
RfsdPackEntries (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_ITEM_HEAD          Like,
    IN PRFSD_TREE_ENTRY         Entries,
    IN ULONG                    Count,
    OUT PRFSD_TREE_ITEM         Item )
{
    ULONG               Length = 0, i;
    PRFSD_DENTRY_HEAD   Dentry;

    PAGED_CODE();

    for (i = 0; i < Count; i++) {
        Length += sizeof(RFSD_DENTRY_HEAD) + Entries[i].Length;
    }
    if (Count == 0 || Length > RFSD_ITEM_MAX(Transaction->Vcb->BlockSize)) {
        return STATUS_INVALID_PARAMETER;
    }
    Item->Head = *Like;
    Item->Head.ih_key.u.k_offset_v1.k_offset = Entries[0].Head.deh_offset;
    Item->Head.u.ih_entry_count = (USHORT) Count;
    Item->Head.ih_item_len = (USHORT) Length;
    Item->Body = RfsdTransactionMemory(Transaction, Length);
    if (!Item->Body) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Dentry = (PRFSD_DENTRY_HEAD) Item->Body;
    for (i = 0; i < Count; i++) {
        Length -= Entries[i].Length;
        Dentry[i] = Entries[i].Head;
        Dentry[i].deh_location = (USHORT) Length;
        RtlCopyMemory(Item->Body + Length, Entries[i].Name, Entries[i].Length);
    }
    return STATUS_SUCCESS;
}

/* LEAVES *******************************************************************/

/* Items of one object and of the same kind, that a leaf may not hold side by side. */
static BOOLEAN
RfsdAreNeighbours (IN PRFSD_ITEM_HEAD A, IN PRFSD_ITEM_HEAD B)
{
    RFSD_TREE_KEY KeyA, KeyB;

    PAGED_CODE();

    RfsdUnpackKey(&A->ih_key, &KeyA);
    RfsdUnpackKey(&B->ih_key, &KeyB);
    return KeyA.DirId == KeyB.DirId && KeyA.ObjectId == KeyB.ObjectId && KeyA.Type == KeyB.Type &&
        KeyA.Type >= RFSD_KEY_TYPE_v2_INDIRECT && KeyA.Type <= RFSD_KEY_TYPE_v2_DIRENTRY;
}

static NTSTATUS
RfsdJoinItems (IN OUT PRFSD_TRANSACTION Transaction, IN OUT PRFSD_TREE_ITEM A, IN PRFSD_TREE_ITEM B)
{
    ULONG               Length = A->Head.ih_item_len + B->Head.ih_item_len;
    RFSD_TREE_KEY       KeyA, KeyB;
    PRFSD_TREE_ENTRY    First = NULL, Second = NULL;
    RFSD_TREE_ITEM      Joined;
    NTSTATUS            Status;

    PAGED_CODE();

    RfsdUnpackKey(&A->Head.ih_key, &KeyA);
    RfsdUnpackKey(&B->Head.ih_key, &KeyB);

    if (KeyA.Type == RFSD_KEY_TYPE_v2_DIRENTRY) {
        Status = RfsdUnpackEntries(Transaction, &A->Head, A->Body, B->Head.u.ih_entry_count, &First);
        if (NT_SUCCESS(Status)) {
            Status = RfsdUnpackEntries(Transaction, &B->Head, B->Body, 0, &Second);
        }
        if (NT_SUCCESS(Status)) {
            RtlCopyMemory(First + A->Head.u.ih_entry_count, Second, B->Head.u.ih_entry_count * sizeof(RFSD_TREE_ENTRY));
            Status = RfsdPackEntries(Transaction, &A->Head, First, A->Head.u.ih_entry_count + B->Head.u.ih_entry_count, &Joined);
        }
        if (NT_SUCCESS(Status)) {
            *A = Joined;
        }
        return Status;
    }

    // The second must continue the first
    if (KeyB.Offset != KeyA.Offset + (KeyA.Type == RFSD_KEY_TYPE_v2_DIRECT ? A->Head.ih_item_len :
            (ULONGLONG) A->Head.ih_item_len / sizeof(ULONG) * Transaction->Vcb->BlockSize)) {
        return STATUS_FILE_CORRUPT_ERROR;
    }
    Joined.Head = A->Head;
    Joined.Head.ih_item_len = (USHORT) Length;
    Joined.Head.u = B->Head.u;
    Joined.Body = RfsdTransactionMemory(Transaction, Length);
    if (!Joined.Body) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlCopyMemory(Joined.Body, A->Body, A->Head.ih_item_len);
    RtlCopyMemory(Joined.Body + A->Head.ih_item_len, B->Body, B->Head.ih_item_len);
    *A = Joined;
    return STATUS_SUCCESS;
}

static NTSTATUS
RfsdAddItem (IN OUT PRFSD_TRANSACTION Transaction, IN PRFSD_TREE_ITEM Item, IN OUT PRFSD_TREE_ITEM List, IN OUT PULONG Count)
{
    PAGED_CODE();

    if (*Count > 0 && RfsdAreNeighbours(&List[*Count - 1].Head, &Item->Head) &&
        (ULONG) List[*Count - 1].Head.ih_item_len + Item->Head.ih_item_len <= RFSD_ITEM_MAX(Transaction->Vcb->BlockSize)) {
        return RfsdJoinItems(Transaction, &List[*Count - 1], Item);
    }
    List[(*Count)++] = *Item;
    return STATUS_SUCCESS;
}

static NTSTATUS
RfsdAddLeafItems (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PUCHAR                   Leaf,
    IN ULONG                    First,
    IN ULONG                    End,
    IN OUT PRFSD_TREE_ITEM      List,
    IN OUT PULONG               Count )
{
    RFSD_TREE_ITEM  Item;
    NTSTATUS        Status = STATUS_SUCCESS;

    PAGED_CODE();

    for (; NT_SUCCESS(Status) && First < End; First++) {
        Item.Head = RFSD_ITEMS(Leaf)[First];
        Item.Body = RFSD_ITEM_BODY(Leaf, First);
        Status = RfsdAddItem(Transaction, &Item, List, Count);
    }
    return Status;
}

/*
 * Shares the items between leaves.  Start receives the first item of each leaf, and has room
 * for one leaf for each item.  Returns the number of leaves.
 */
static ULONG
RfsdLayOutItems (IN PRFSD_VCB Vcb, IN PRFSD_TREE_ITEM List, IN ULONG Count, IN BOOLEAN Append, OUT PULONG Start)
{
    ULONG   Room = (ULONG) RFSD_LEAF_ROOM(Vcb->BlockSize), Leaves = 0, Used = 0, Total = 0;
    ULONG   Left, Difference, Best = MAXULONG, i;

    PAGED_CODE();

    for (i = 0; i < Count; i++) {
        ULONG Size = sizeof(RFSD_ITEM_HEAD) + List[i].Head.ih_item_len;

        if (i == 0 || Used + Size > Room || RfsdAreNeighbours(&List[i - 1].Head, &List[i].Head)) {
            Start[Leaves++] = i;
            Used = 0;
        }
        Used += Size;
        Total += Size;
    }

    // Two leaves: share evenly, unless items are being added at the end
    if (Leaves == 2 && !Append && !RfsdAreNeighbours(&List[Start[1] - 1].Head, &List[Start[1]].Head)) {
        for (Left = 0, i = 1; i < Count; i++) {
            Left += sizeof(RFSD_ITEM_HEAD) + List[i - 1].Head.ih_item_len;
            Difference = Left > Total - Left ? Left - (Total - Left) : Total - Left - Left;
            if (Left <= Room && Total - Left <= Room && Difference < Best) {
                Best = Difference;
                Start[1] = i;
            }
        }
    }
    return Leaves;
}

static VOID
RfsdWriteLeaf (IN PRFSD_VCB Vcb, OUT PUCHAR Leaf, IN PRFSD_TREE_ITEM Items, IN ULONG Count)
{
    PRFSD_BLOCK_HEAD    Head = (PRFSD_BLOCK_HEAD) Leaf;
    ULONG               Location = Vcb->BlockSize, i;

    PAGED_CODE();

    RtlZeroMemory(Leaf, Vcb->BlockSize);
    for (i = 0; i < Count; i++) {
        Location -= Items[i].Head.ih_item_len;
        RFSD_ITEMS(Leaf)[i] = Items[i].Head;
        RFSD_ITEMS(Leaf)[i].ih_item_location = (USHORT) Location;
        RtlCopyMemory(Leaf + Location, Items[i].Body, Items[i].Head.ih_item_len);
    }
    Head->blk_level = RFSD_LEAF_BLOCK_LEVEL;
    Head->blk_nr_item = (USHORT) Count;
    Head->blk_free_space = (USHORT) (Location - sizeof(RFSD_BLOCK_HEAD) - Count * sizeof(RFSD_ITEM_HEAD));
}

/* INTERNAL NODES ***********************************************************/

static VOID
RfsdWriteNode (IN PRFSD_VCB Vcb, OUT PUCHAR Node, IN ULONG Level, IN PRFSD_TREE_CHILD Children, IN ULONG Count)
{
    PRFSD_BLOCK_HEAD    Head = (PRFSD_BLOCK_HEAD) Node;
    ULONG               i;

    PAGED_CODE();

    RtlZeroMemory(Node, Vcb->BlockSize);
    for (i = 0; i < Count; i++) {
        if (i > 0) {
            RFSD_NODE_KEYS(Node)[i - 1] = Children[i].Key;
        }
        RFSD_NODE_REFS(Node, Count - 1)[i] = Children[i].Ref;
    }
    Head->blk_level = (USHORT) Level;
    Head->blk_nr_item = (USHORT) (Count - 1);
    Head->blk_free_space = (USHORT) (Vcb->BlockSize - sizeof(RFSD_BLOCK_HEAD) -
        (Count - 1) * sizeof(RFSD_KEY_ON_DISK) - Count * sizeof(RFSD_DISK_NODE_REF));
}

/* The node does not contain the key of its first child. */
static VOID
RfsdReadChildren (IN PUCHAR Node, OUT PRFSD_TREE_CHILD Children)
{
    ULONG Keys = ((PRFSD_BLOCK_HEAD) Node)->blk_nr_item, i;

    PAGED_CODE();

    for (i = 0; i <= Keys; i++) {
        RtlZeroMemory(&Children[i], sizeof(Children[i]));
        if (i > 0) {
            Children[i].Key = RFSD_NODE_KEYS(Node)[i - 1];
            Children[i].KeyKnown = TRUE;
        }
        Children[i].Ref = RFSD_NODE_REFS(Node, Keys)[i];
    }
}

/* Finds a block for each new node, first among the old ones, and frees those left over. */
static NTSTATUS
RfsdPlaceNodes (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PULONG                   Old,
    IN ULONG                    OldCount,
    IN ULONG                    NewCount,
    OUT PULONG                  Block,
    OUT PUCHAR                  *Buffer )
{
    NTSTATUS    Status = STATUS_SUCCESS;
    ULONG       i;

    PAGED_CODE();

    for (i = 0; NT_SUCCESS(Status) && i < NewCount; i++) {
        if (i < OldCount) {
            Block[i] = Old[i];
            Status = RfsdGetBlockToChange(Transaction, Old[i], &Buffer[i]);
        } else {
            Status = RfsdAllocateBlock(Transaction, &Block[i]);
            if (NT_SUCCESS(Status)) {
                Status = RfsdGetNewBlock(Transaction, Block[i], &Buffer[i]);
            }
        }
    }
    for (; NT_SUCCESS(Status) && i < OldCount; i++) {
        RfsdForgetBlock(Transaction, Old[i]);
        Status = RfsdReleaseBlock(Transaction, Old[i]);
    }
    return Status;
}

/*
 * The children of a node changed: Replaced of them, from Position, become New.  Goes up as long
 * as something changes.
 */
static NTSTATUS
RfsdUpdateParents (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_TREE_PATH          Path,
    IN ULONG                    Position,
    IN ULONG                    Replaced,
    IN PRFSD_TREE_CHILD         New,
    IN ULONG                    NewCount )
{
    PRFSD_VCB           Vcb = Transaction->Vcb;
    ULONG               Max = RFSD_MAX_CHILDREN(Vcb->BlockSize);
    PRFSD_SUPER_BLOCK   Sb = NULL;
    PRFSD_TREE_CHILD    Children, Extra;
    PUCHAR              Node, Upper, Buffer[2];
    ULONG               Old[2], Block[2], OldCount, Before, Count, Level, Side, Half, d, i;
    BOOLEAN             KeyKnown;
    NTSTATUS            Status;

    PAGED_CODE();

    // d is the depth of the nodes that were replaced
    for (d = Path->Depth - 1; d > 0; d--) {

        ULONG Up = d - 1;

        Level = Path->Depth - Up;
        Status = RfsdGetNode(Transaction, Path->Node[Up].Block, Level, &Node);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        Before = ((PRFSD_BLOCK_HEAD) Node)->blk_nr_item + 1;
        if (Position + Replaced > Before) {
            return STATUS_FILE_CORRUPT_ERROR;
        }

        // Room for this node, what is new, and a neighbour
        Children = RfsdTransactionMemory(Transaction, (2 * Max + 2 + NewCount) * sizeof(RFSD_TREE_CHILD));
        Extra = RfsdTransactionMemory(Transaction, 2 * sizeof(RFSD_TREE_CHILD));
        if (!Children || !Extra || Before > Max) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RfsdReadChildren(Node, Children);
        Count = Before - Replaced + NewCount;

        for (i = 0; i < NewCount && i < Replaced; i++) {
            if (!New[i].KeyKnown) {
                New[i].Key = Children[Position + i].Key;
                New[i].KeyKnown = Children[Position + i].KeyKnown;
            }
        }
        // Children[0].KeyKnown stays FALSE unless the first key of this node changes
        RtlMoveMemory(Children + Position + NewCount, Children + Position + Replaced,
            (Before - Position - Replaced) * sizeof(RFSD_TREE_CHILD));
        RtlCopyMemory(Children + Position, New, NewCount * sizeof(RFSD_TREE_CHILD));

        if (Up == 0 && Count == 1) {
            // The root has one child left, which becomes the root
            Status = RfsdGetSuperToChange(Transaction, &Sb);
            if (NT_SUCCESS(Status)) {
                Sb->s_root_block = Children[0].Ref.dc_block_number;
                Sb->s_tree_height--;
                RfsdForgetBlock(Transaction, Path->Node[0].Block);
                Status = RfsdReleaseBlock(Transaction, Path->Node[0].Block);
            }
            return Status;
        }

        Old[0] = Path->Node[Up].Block;
        OldCount = 1;
        Position = Up > 0 ? Path->Node[Up - 1].Position : 0;

        // A node that shrinks joins one of its neighbours when both fit in a block.  A node
        // with one child shares the children of its neighbour.
        if (Up > 0 && Count > 0 && Count < Before) {
            Status = RfsdGetNode(Transaction, Path->Node[Up - 1].Block, Level + 1, &Upper);
            if (!NT_SUCCESS(Status)) {
                return Status;
            }
            for (Side = 0; Side < 2 && OldCount == 1; Side++) {
                PUCHAR  Other;
                ULONG   OtherCount, OtherBlock, Separator;

                if (Side == 0 ? Position == 0 : Position >= ((PRFSD_BLOCK_HEAD) Upper)->blk_nr_item) {
                    continue;
                }
                OtherBlock = RFSD_NODE_REFS(Upper, ((PRFSD_BLOCK_HEAD) Upper)->blk_nr_item)[Side == 0 ? Position - 1 : Position + 1].dc_block_number;
                Status = RfsdGetNode(Transaction, OtherBlock, Level, &Other);
                if (!NT_SUCCESS(Status)) {
                    return Status;
                }
                OtherCount = ((PRFSD_BLOCK_HEAD) Other)->blk_nr_item + 1;
                if (Count + OtherCount > Max && Count > 1) {
                    continue;
                }

                // The key between the two nodes is in the node above
                Separator = Side == 0 ? Position - 1 : Position;
                if (Side == 0) {
                    if (!Children[0].KeyKnown) {
                        Children[0].Key = RFSD_NODE_KEYS(Upper)[Separator];
                        Children[0].KeyKnown = TRUE;
                    }
                    RtlMoveMemory(Children + OtherCount, Children, Count * sizeof(RFSD_TREE_CHILD));
                    RfsdReadChildren(Other, Children);
                    Old[0] = OtherBlock;
                    Old[1] = Path->Node[Up].Block;
                    Position--;
                } else {
                    RfsdReadChildren(Other, Children + Count);
                    Children[Count].Key = RFSD_NODE_KEYS(Upper)[Separator];
                    Children[Count].KeyKnown = TRUE;
                    Old[1] = OtherBlock;
                }
                Count += OtherCount;
                OldCount = 2;
            }
        }

        // One node, or two
        NewCount = Count == 0 ? 0 : Count <= Max ? 1 : 2;
        Status = RfsdPlaceNodes(Transaction, Old, OldCount, NewCount, Block, Buffer);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        KeyKnown = Count > 0 && Children[0].KeyKnown;
        Half = NewCount == 2 ? Count / 2 : Count;
        for (i = 0; i < NewCount; i++) {
            PRFSD_TREE_CHILD    First = Children + (i == 0 ? 0 : Half);
            ULONG               Number = i == 0 ? Half : Count - Half;

            RfsdWriteNode(Vcb, Buffer[i], Level, First, Number);
            RtlZeroMemory(&Extra[i], sizeof(Extra[i]));
            Extra[i].Key = First->Key;
            Extra[i].KeyKnown = First->KeyKnown;
            Extra[i].Ref.dc_block_number = Block[i];
            Extra[i].Ref.dc_size = (USHORT) (RFSD_LEAF_ROOM(Vcb->BlockSize) - ((PRFSD_BLOCK_HEAD) Buffer[i])->blk_free_space);
        }

        // Nothing to say to the node above
        if (OldCount == 1 && NewCount == 1 && Count == Before && !KeyKnown) {
            return STATUS_SUCCESS;
        }
        New = Extra;
        Replaced = OldCount;
    }

    if (NewCount == 1) {
        return STATUS_SUCCESS;
    }
    if (NewCount == 0) {
        return STATUS_FILE_CORRUPT_ERROR;       // The root directory is never removed
    }

    // The root was divided: a new one above
    if (Path->Depth >= RFSD_MAX_DEPTH) {
        return STATUS_DISK_FULL;
    }
    Status = RfsdPlaceNodes(Transaction, NULL, 0, 1, Block, Buffer);
    if (NT_SUCCESS(Status)) {
        RfsdWriteNode(Vcb, Buffer[0], Path->Depth + 1, New, NewCount);
        Status = RfsdGetSuperToChange(Transaction, &Sb);
    }
    if (NT_SUCCESS(Status)) {
        Sb->s_root_block = Block[0];
        Sb->s_tree_height++;
    }
    return Status;
}

/*
 * Removes items of the leaf of Path, from First, and puts New in their place.  An item changes
 * its size this way too.  New may point into the leaf.
 */
NTSTATUS
RfsdReplaceItems (
    IN OUT PRFSD_TRANSACTION    Transaction,
    IN PRFSD_TREE_PATH          Path,
    IN ULONG                    First,
    IN ULONG                    Remove,
    IN PRFSD_TREE_ITEM          New,
    IN ULONG                    NewCount )
{
    PRFSD_VCB           Vcb = Transaction->Vcb;
    ULONG               Room = (ULONG) RFSD_LEAF_ROOM(Vcb->BlockSize);
    ULONG               Most = Room / sizeof(RFSD_ITEM_HEAD);
    ULONG               Items = ((PRFSD_BLOCK_HEAD) Path->Leaf)->blk_nr_item;
    ULONG               Depth = Path->Depth;
    ULONG               Position = Depth > 1 ? Path->Node[Depth - 2].Position : 0;
    PUCHAR              Copy, Parent, Other;
    PRFSD_TREE_ITEM     List;
    PRFSD_TREE_CHILD    Children;
    PULONG              Start, Block;
    PUCHAR              *Buffer;
    ULONG               Old[2], OldCount = 1, Count = 0, Before = 0, After = 0, Leaves, Side, i;
    RFSD_KEY_ON_DISK    OldKey;
    NTSTATUS            Status;

    PAGED_CODE();

    if (First + Remove > Items) {
        return STATUS_INVALID_PARAMETER;
    }
    for (i = 0; i < NewCount; i++) {
        if (New[i].Head.ih_item_len > RFSD_ITEM_MAX(Vcb->BlockSize)) {
            return STATUS_INVALID_PARAMETER;
        }
    }

    // The leaf is written again from a copy
    Copy = RfsdTransactionMemory(Transaction, Vcb->BlockSize);
    List = RfsdTransactionMemory(Transaction, (Items + NewCount + Most) * sizeof(RFSD_TREE_ITEM));
    if (!Copy || !List) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlCopyMemory(Copy, Path->Leaf, Vcb->BlockSize);
    for (i = 0; i < NewCount; i++) {
        if (New[i].Body >= Path->Leaf && New[i].Body < Path->Leaf + Vcb->BlockSize) {
            New[i].Body = Copy + (New[i].Body - Path->Leaf);
        }
    }

    Status = RfsdAddLeafItems(Transaction, Copy, 0, First, List, &Count);
    for (i = 0; NT_SUCCESS(Status) && i < NewCount; i++) {
        Status = RfsdAddItem(Transaction, &New[i], List, &Count);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdAddLeafItems(Transaction, Copy, First + Remove, Items, List, &Count);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    for (i = 0; i < Items; i++) {
        Before += sizeof(RFSD_ITEM_HEAD) + RFSD_ITEMS(Copy)[i].ih_item_len;
    }
    for (i = 0; i < Count; i++) {
        After += sizeof(RFSD_ITEM_HEAD) + List[i].Head.ih_item_len;
    }
    Old[0] = Path->Node[Depth - 1].Block;
    RtlZeroMemory(&OldKey, sizeof(OldKey));
    if (Items > 0) {
        OldKey = RFSD_ITEMS(Copy)[0].ih_key;
    }

    // A leaf that shrinks joins one of its neighbours when both fit in a block
    if (Depth > 1 && Count > 0 && After < Before) {
        Status = RfsdGetNode(Transaction, Path->Node[Depth - 2].Block, RFSD_LEAF_BLOCK_LEVEL + 1, &Parent);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        for (Side = 0; Side < 2 && OldCount == 1; Side++) {
            ULONG               Keys = ((PRFSD_BLOCK_HEAD) Parent)->blk_nr_item, OtherItems, OtherCount = 0;
            PRFSD_DISK_NODE_REF Ref;
            PRFSD_TREE_ITEM     Whole;

            if (Side == 0 ? Position == 0 : Position >= Keys) {
                continue;
            }
            Ref = &RFSD_NODE_REFS(Parent, Keys)[Side == 0 ? Position - 1 : Position + 1];
            if (After + Ref->dc_size > Room) {
                continue;
            }
            Status = RfsdGetNode(Transaction, Ref->dc_block_number, RFSD_LEAF_BLOCK_LEVEL, &Other);
            if (!NT_SUCCESS(Status)) {
                return Status;
            }
            OtherItems = ((PRFSD_BLOCK_HEAD) Other)->blk_nr_item;
            Copy = RfsdTransactionMemory(Transaction, Vcb->BlockSize);
            Whole = RfsdTransactionMemory(Transaction, (Count + OtherItems) * sizeof(RFSD_TREE_ITEM));
            if (!Copy || !Whole) {
                return STATUS_INSUFFICIENT_RESOURCES;
            }
            RtlCopyMemory(Copy, Other, Vcb->BlockSize);
            if (Side == 0) {
                Status = RfsdAddLeafItems(Transaction, Copy, 0, OtherItems, Whole, &OtherCount);
            }
            for (i = 0; NT_SUCCESS(Status) && i < Count; i++) {
                Status = RfsdAddItem(Transaction, &List[i], Whole, &OtherCount);
            }
            if (NT_SUCCESS(Status) && Side == 1) {
                Status = RfsdAddLeafItems(Transaction, Copy, 0, OtherItems, Whole, &OtherCount);
            }
            if (!NT_SUCCESS(Status)) {
                return Status;
            }
            if (Side == 0) {
                Old[1] = Old[0];
                Old[0] = Ref->dc_block_number;
                OldKey = RFSD_ITEMS(Copy)[0].ih_key;
                Position--;
            } else {
                Old[1] = Ref->dc_block_number;
            }
            List = Whole;
            Count = OtherCount;
            OldCount = 2;
        }
    }

    Start = RfsdTransactionMemory(Transaction, (Count + 1) * sizeof(ULONG));
    Block = RfsdTransactionMemory(Transaction, (Count + 1) * sizeof(ULONG));
    Buffer = RfsdTransactionMemory(Transaction, (Count + 1) * sizeof(PUCHAR));
    Children = RfsdTransactionMemory(Transaction, (Count + 1) * sizeof(RFSD_TREE_CHILD));
    if (!Start || !Block || !Buffer || !Children) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Leaves = RfsdLayOutItems(Vcb, List, Count, (BOOLEAN) (First + Remove == Items), Start);
    Start[Leaves] = Count;

    Status = RfsdPlaceNodes(Transaction, Old, OldCount, Leaves, Block, Buffer);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    for (i = 0; i < Leaves; i++) {
        RfsdWriteLeaf(Vcb, Buffer[i], List + Start[i], Start[i + 1] - Start[i]);
        RtlZeroMemory(&Children[i], sizeof(Children[i]));
        Children[i].Key = List[Start[i]].Head.ih_key;
        Children[i].KeyKnown = (BOOLEAN) (i > 0 || RtlCompareMemory(&Children[i].Key, &OldKey, sizeof(OldKey)) != sizeof(OldKey));
        Children[i].Ref.dc_block_number = Block[i];
        Children[i].Ref.dc_size = (USHORT) (Room - ((PRFSD_BLOCK_HEAD) Buffer[i])->blk_free_space);
    }

    if (OldCount == 1 && Leaves == 1 && After == Before && !Children[0].KeyKnown) {
        return STATUS_SUCCESS;
    }
    return RfsdUpdateParents(Transaction, Path, Position, OldCount, Children, Leaves);
}

/* BITMAPS ******************************************************************/

NTSTATUS
RfsdGetSuperToChange (IN OUT PRFSD_TRANSACTION Transaction, OUT PRFSD_SUPER_BLOCK *Sb)
{
    ULONG       BlockSize = Transaction->Vcb->BlockSize;
    PUCHAR      Buffer;
    NTSTATUS    Status;

    PAGED_CODE();

    Status = RfsdGetBlockToChange(Transaction, SUPER_BLOCK_OFFSET / BlockSize, &Buffer);
    *Sb = NT_SUCCESS(Status) ? (PRFSD_SUPER_BLOCK) (Buffer + SUPER_BLOCK_OFFSET % BlockSize) : NULL;
    return Status;
}

/* The first bitmap follows the super block, the others are the first block of what they describe. */
static NTSTATUS
RfsdGetBitmap (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block, OUT PRFSD_TRANSACTION_BLOCK *Entry)
{
    ULONG Bits = Transaction->Vcb->BlockSize * 8;

    PAGED_CODE();

    return RfsdGetBlockToRead(Transaction,
        Block < Bits ? SUPER_BLOCK_OFFSET / Transaction->Vcb->BlockSize + 1 : Block - Block % Bits, Entry);
}

/*
 * A freed block is not given again before the next commit: until then, it still belongs to
 * what is on the disk.
 */
NTSTATUS
RfsdAllocateBlock (IN OUT PRFSD_TRANSACTION Transaction, OUT PULONG Block)
{
    PRFSD_VCB               Vcb = Transaction->Vcb;
    ULONG                   Bits = Vcb->BlockSize * 8;
    ULONG                   Blocks = Vcb->ShrinkTo ? Vcb->ShrinkTo : Vcb->SuperBlock->s_blocks_count;
    ULONG                   Bitmaps = Blocks / Bits + (Blocks % Bits != 0);
    PRFSD_TRANSACTION_BLOCK Entry;
    PRFSD_SUPER_BLOCK       Sb;
    ULONG                   From, Turn, Base, Known, Bit, End;
    NTSTATUS                Status;

    PAGED_CODE();

    Status = RfsdGetSuperToChange(Transaction, &Sb);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (Sb->s_free_blocks_count == 0) {
        return STATUS_DISK_FULL;
    }

again:

    From = Vcb->NextFreeBlock < Blocks ? Vcb->NextFreeBlock : 0;

    // One more turn, for the beginning of the first bitmap
    for (Turn = 0; Turn <= Bitmaps; Turn++) {
        Base = (From / Bits + Turn) % Bitmaps * Bits;
        End = min(Bits, Blocks - Base);
        Known = Transaction->Count;

        Status = RfsdGetBitmap(Transaction, Base, &Entry);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        for (Bit = Turn == 0 ? From % Bits : 0; Bit < End; Bit++) {
            UCHAR Mask = (UCHAR) (1 << (Bit % 8));

            if (Bit % 8 == 0 && Entry->Buffer[Bit / 8] == 0xFF) {
                Bit += 7;
                continue;
            }
            if ((Entry->Buffer[Bit / 8] & Mask) || (Entry->Released && (Entry->Released[Bit / 8] & Mask)) ||
                RfsdIsTrimmed(Vcb, Base + Bit)) {
                continue;
            }
            Entry->Buffer[Bit / 8] |= Mask;
            Entry->Dirty = TRUE;
            Sb->s_free_blocks_count--;
            *Block = Base + Bit;
            Vcb->NextFreeBlock = *Block + 1;
            return STATUS_SUCCESS;
        }

        // Do not keep the bitmaps that are full
        if (Transaction->Count > Known) {
            Transaction->Count--;
            ExFreePool(Transaction->Entry[Transaction->Count].Buffer);
            if (Transaction->Entry[Transaction->Count].Released) {
                ExFreePool(Transaction->Entry[Transaction->Count].Released);
            }
        }
    }

    // The disk is being told that some are free: not worth a refusal
    if (RfsdTakeTrimsBack(Vcb, TRUE)) {
        goto again;
    }
    return STATUS_DISK_FULL;
}

/* The first free blocks that follow one another, all in one bitmap, or STATUS_DISK_FULL. */
NTSTATUS
RfsdFindFreeBlocks (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Count, OUT PULONG Block)
{
    PRFSD_VCB               Vcb = Transaction->Vcb;
    ULONG                   Bits = Vcb->BlockSize * 8;
    ULONG                   Blocks = Vcb->ShrinkTo ? Vcb->ShrinkTo : Vcb->SuperBlock->s_blocks_count;
    PRFSD_TRANSACTION_BLOCK Entry;
    ULONG                   Base, Known, Bit, End, Free;
    NTSTATUS                Status;

    PAGED_CODE();

    for (Base = 0; Base < Blocks; Base += Bits) {
        End = min(Bits, Blocks - Base);
        Known = Transaction->Count;

        Status = RfsdGetBitmap(Transaction, Base, &Entry);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        for (Bit = 0, Free = 0; Bit < End && Free < Count; Bit++) {
            UCHAR Mask = (UCHAR) (1 << (Bit % 8));

            Free = (Entry->Buffer[Bit / 8] & Mask) || (Entry->Released && (Entry->Released[Bit / 8] & Mask)) ||
                   RfsdIsTrimmed(Vcb, Base + Bit) ? 0 : Free + 1;
        }
        if (Transaction->Count > Known) {
            Transaction->Count--;
            ExFreePool(Transaction->Entry[Transaction->Count].Buffer);
            if (Transaction->Entry[Transaction->Count].Released) {
                ExFreePool(Transaction->Entry[Transaction->Count].Released);
            }
        }
        if (Free == Count) {
            *Block = Base + Bit - Count;
            return STATUS_SUCCESS;
        }
        if (Blocks - Base <= Bits) {
            break;
        }
    }
    return STATUS_DISK_FULL;
}

NTSTATUS
RfsdReleaseBlock (IN OUT PRFSD_TRANSACTION Transaction, IN ULONG Block)
{
    PRFSD_VCB               Vcb = Transaction->Vcb;
    ULONG                   Bits = Vcb->BlockSize * 8, Bit = Block % Bits;
    PRFSD_SUPER_BLOCK       Sb = Vcb->SuperBlock;
    PRFSD_TRANSACTION_BLOCK Entry = NULL;
    NTSTATUS                Status;

    PAGED_CODE();

    // Never the super block, a bitmap or the journal
    if (Block >= Sb->s_blocks_count || Block <= SUPER_BLOCK_OFFSET / Vcb->BlockSize + 1 || Bit == 0 ||
        (Block >= Sb->s_journal.jp_journal_1st_block &&
         Block <= Sb->s_journal.jp_journal_1st_block + Sb->s_journal.jp_journal_size)) {
        return STATUS_FILE_CORRUPT_ERROR;
    }

    Status = RfsdGetSuperToChange(Transaction, &Sb);
    if (NT_SUCCESS(Status)) {
        Status = RfsdGetBitmap(Transaction, Block, &Entry);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (!(Entry->Buffer[Bit / 8] & (1 << (Bit % 8)))) {
        return STATUS_FILE_CORRUPT_ERROR;       // Already free
    }
    if (!Entry->Released) {
        Entry->Released = ExAllocatePoolWithTag(PagedPool, Vcb->BlockSize, RFSD_POOL_TAG);
        if (!Entry->Released) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RtlZeroMemory(Entry->Released, Vcb->BlockSize);
    }
    Entry->Released[Bit / 8] |= 1 << (Bit % 8);
    Transaction->Released++;
    Entry->Buffer[Bit / 8] &= ~(1 << (Bit % 8));
    Entry->Dirty = TRUE;
    Sb->s_free_blocks_count++;
    return STATUS_SUCCESS;
}

#endif // RFSD_JOURNAL_WRITE
