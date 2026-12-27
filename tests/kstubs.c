/*
 * Remplace en mode utilisateur les services du noyau dont la lecture a besoin.
 * Les vrais fichiers rfsd.c, rfsdblock.c et read.c du pilote sont compiles et
 * testes sans etre modifies.
 */
#include "rfsd.h"

void *host_alloc(size_t size);
void  host_free(void *p);
int   host_read(unsigned __int64 offset, void *buffer, unsigned long size);

PRFSD_GLOBAL RfsdGlobal = NULL;
static RFSD_VCB TestVcb;

PVOID NTAPI ExAllocatePoolWithTag(POOL_TYPE Type, SIZE_T Size, ULONG Tag)
{
    UNREFERENCED_PARAMETER(Type);
    UNREFERENCED_PARAMETER(Tag);
    return host_alloc(Size);
}

VOID NTAPI ExFreePoolWithTag(PVOID P, ULONG Tag)
{
    UNREFERENCED_PARAMETER(Tag);
    host_free(P);
}

#undef ExFreePool
VOID NTAPI ExFreePool(PVOID P)
{
    host_free(P);
}

ULONG __cdecl DbgPrint(PCSTR Format, ...)
{
    UNREFERENCED_PARAMETER(Format);
    return 0;
}

BOOLEAN NTAPI CcCopyRead(PFILE_OBJECT FileObject, PLARGE_INTEGER FileOffset, ULONG Length,
                         BOOLEAN Wait, PVOID Buffer, PIO_STATUS_BLOCK IoStatus)
{
    UNREFERENCED_PARAMETER(FileObject);
    UNREFERENCED_PARAMETER(Wait);
    if (!host_read((unsigned __int64) FileOffset->QuadPart, Buffer, Length)) {
        IoStatus->Status = STATUS_END_OF_FILE;
        IoStatus->Information = 0;
        return TRUE;
    }
    IoStatus->Status = STATUS_SUCCESS;
    IoStatus->Information = Length;
    return TRUE;
}

NTSTATUS RfsdReadDisk(PRFSD_VCB Vcb, ULONGLONG Offset, ULONG Size, PVOID Buffer, BOOLEAN bVerify)
{
    UNREFERENCED_PARAMETER(Vcb);
    UNREFERENCED_PARAMETER(bVerify);
    return host_read(Offset, Buffer, Size) ? STATUS_SUCCESS : STATUS_END_OF_FILE;
}

int k_mount(void)
{
    RfsdFreeReplay(&TestVcb);
    TestVcb.SuperBlock = RfsdLoadSuper(&TestVcb, FALSE);
    if (!TestVcb.SuperBlock || !SuperblockContainsMagicKey(TestVcb.SuperBlock))
        return 0;
    TestVcb.BlockSize = TestVcb.SuperBlock->s_blocksize;
    TestVcb.Header.FileSize.QuadPart = (LONGLONG) TestVcb.SuperBlock->s_blocks_count * TestVcb.BlockSize;
    return NT_SUCCESS(RfsdReplayJournal(&TestVcb, TestVcb.SuperBlock));
}

/* Pour comparer avec un autre outil : bloc du disque lu a la place de Block. */
unsigned long k_map(unsigned long Block)
{
    return RfsdMapBlock(&TestVcb, Block);
}

/* Renvoie le code NTSTATUS. *Size recoit la taille lue dans les metadonnees. */
long k_read(unsigned long DirId, unsigned long ObjectId, unsigned __int64 Offset, void *Buffer, unsigned long Length,
            unsigned __int64 *Size, unsigned long *Returned)
{
    RFSD_KEY_IN_MEMORY Key;
    RFSD_INODE Inode;

    RtlZeroMemory(&Key, sizeof(Key));
    Key.k_dir_id = DirId;
    Key.k_objectid = ObjectId;
    if (!RfsdLoadInode(&TestVcb, &Key, &Inode))
        return STATUS_OBJECT_NAME_NOT_FOUND;
    *Size = Inode.i_size;
    return RfsdReadInode(NULL, &TestVcb, &Key, &Inode, Offset, Buffer, Length, Returned);
}

/* --- Noms : les vrais create.c, memory.c et misc.c ------------------------------- */

static RFSD_GLOBAL TestGlobal;
static struct nls_table Utf8 = { "utf8" };
static RFSD_MCB RootMcb;

BOOLEAN NTAPI ExAcquireResourceExclusiveLite(PERESOURCE Resource, BOOLEAN Wait)
{
    UNREFERENCED_PARAMETER(Resource);
    UNREFERENCED_PARAMETER(Wait);
    return TRUE;
}

VOID NTAPI ExReleaseResourceForThreadLite(PERESOURCE Resource, ERESOURCE_THREAD Thread)
{
    UNREFERENCED_PARAMETER(Resource);
    UNREFERENCED_PARAMETER(Thread);
}

#undef ExpInterlockedPopEntrySList
PSLIST_ENTRY NTAPI ExpInterlockedPopEntrySList(PSLIST_HEADER Head)
{
    UNREFERENCED_PARAMETER(Head);
    return NULL;
}

void k_names_start(void)
{
    RtlZeroMemory(&TestGlobal, sizeof(TestGlobal));
    RtlZeroMemory(&RootMcb, sizeof(RootMcb));
    TestGlobal.CodePage.PageTable = &Utf8;
    TestGlobal.MaxDepth = 1000;
    TestGlobal.RfsdMcbLookasideList.L.Allocate = ExAllocatePoolWithTag;
    TestGlobal.RfsdMcbLookasideList.L.Size = sizeof(RFSD_MCB);
    RfsdGlobal = &TestGlobal;
    InitializeListHead(&TestVcb.McbList);
    RootMcb.Key.k_dir_id = 1;
    RootMcb.Key.k_objectid = 2;
    RootMcb.FileAttr = FILE_ATTRIBUTE_DIRECTORY;
    TestVcb.McbTree = &RootMcb;
}

/* Cherche un chemin comme le fait une ouverture. Renvoie le noeud, et son nom dans Shown. */
void *k_open(const unsigned short *Path, unsigned long *Object, unsigned long *Mode, unsigned long *Links,
             unsigned __int64 *Size, unsigned short *Shown, unsigned long *Attributes)
{
    UNICODE_STRING Name;
    PRFSD_MCB Mcb = NULL;
    RFSD_INODE Inode;

    RtlInitUnicodeString(&Name, Path);
    if (!NT_SUCCESS(RfsdLookupFileName(&TestVcb, &Name, NULL, &Mcb, &Inode, NULL)) || !Mcb)
        return NULL;
    *Object = Mcb->Key.k_objectid;
    *Mode = Inode.i_mode;
    *Links = Inode.i_links_count;
    *Size = Inode.i_size;
    *Attributes = Mcb->FileAttr;
    RtlCopyMemory(Shown, Mcb->ShortName.Buffer, Mcb->ShortName.Length + 2);
    return Mcb;
}

/* Ce que Windows recoit en ouvrant un lien : la cible, et la suite du chemin en octets. 0 si ce n'est pas un lien. */
int k_link(const unsigned short *Path, unsigned short *Target, unsigned long *Rest)
{
    UNICODE_STRING Name;
    PRFSD_MCB Mcb = NULL;
    RFSD_INODE Inode;
    PREPARSE_DATA_BUFFER Data;
    ULONG Size;
    USHORT Remaining = 0;
    int Length;

    RtlInitUnicodeString(&Name, Path);
    if (!NT_SUCCESS(RfsdLookupFileName(&TestVcb, &Name, NULL, &Mcb, &Inode, &Remaining)) ||
        !NT_SUCCESS(RfsdBuildReparsePoint(&TestVcb, &Mcb->Key, &Inode, &Data, &Size)))
        return 0;
    Length = Data->SymbolicLinkReparseBuffer.SubstituteNameLength;
    if (Data->ReparseTag != IO_REPARSE_TAG_SYMLINK || Data->SymbolicLinkReparseBuffer.Flags != SYMLINK_FLAG_RELATIVE ||
        Size != (ULONG) Data->ReparseDataLength + 8 || Size != 20u + Length || Data->SymbolicLinkReparseBuffer.PrintNameLength != Length)
        Length = 0;
    RtlCopyMemory(Target, Data->SymbolicLinkReparseBuffer.PathBuffer, Length);
    Target[Length / 2] = 0;
    *Rest = Remaining;
    ExFreePool(Data);
    return Length / 2;
}

/* Aller et retour entre le disque et Windows. Renvoie le nombre de caracteres, -1 si refuse. */
int k_to_windows(const unsigned char *Name, unsigned long Length, unsigned short *Out)
{
    OEM_STRING Oem = { (USHORT) Length, (USHORT) Length, (PCHAR) Name };
    UNICODE_STRING Unicode = { 0, (USHORT) RfsdOEMToUnicodeSize(&Oem), Out };
    return NT_SUCCESS(RfsdOEMToUnicode(&Unicode, &Oem)) ? Unicode.Length / 2 : -1;
}

int k_to_disk(const unsigned short *Name, unsigned long Length, unsigned char *Out)
{
    UNICODE_STRING Unicode = { (USHORT) (Length * 2), (USHORT) (Length * 2), (PWCH) Name };
    ULONG Size = RfsdUnicodeToOEMSize(&Unicode);
    OEM_STRING Oem = { 0, (USHORT) Size, (PCHAR) Out };
    return Size && NT_SUCCESS(RfsdUnicodeToOEM(&Oem, &Unicode)) ? Oem.Length : -1;
}
