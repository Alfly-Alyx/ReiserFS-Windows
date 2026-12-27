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
