/*
 * Remplace en mode utilisateur les services du noyau dont la lecture a besoin.
 * Les vrais fichiers rfsd.c, rfsdblock.c et read.c du pilote sont compiles et
 * testes sans etre modifies.
 */
#include "rfsd.h"

void *host_alloc(size_t size);
void  host_free(void *p);
int   host_read(unsigned __int64 offset, void *buffer, unsigned long size);
int   host_write(unsigned __int64 offset, const void *buffer, unsigned long size);
void  host_flush(void);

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

NTSTATUS RfsdWriteDisk(PRFSD_VCB Vcb, ULONGLONG Offset, ULONG Size, PVOID Buffer)
{
    UNREFERENCED_PARAMETER(Vcb);
    return host_write(Offset, Buffer, Size) ? STATUS_SUCCESS : STATUS_IO_DEVICE_ERROR;
}

NTSTATUS RfsdFlushDisk(PRFSD_VCB Vcb)
{
    UNREFERENCED_PARAMETER(Vcb);
    host_flush();
    return STATUS_SUCCESS;
}

int k_mount(void)
{
    TestVcb.JournalReady = FALSE;
    RfsdFreeReplay(&TestVcb);
    if (TestVcb.SuperBlock)
        ExFreePool(TestVcb.SuperBlock);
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

long k_start(void) { TestVcb.JournalReady = FALSE; return RfsdStartWriting(&TestVcb); }
long k_stop(void)  { return RfsdStopWriting(&TestVcb); }
int  k_state(void) { return TestVcb.SuperBlock->s_umount_state; }

/* Date de modification, ou 0 si le fichier est introuvable. */
unsigned long k_mtime(unsigned long DirId, unsigned long ObjectId)
{
    RFSD_KEY_IN_MEMORY Key = { DirId, ObjectId };
    RFSD_INODE Inode;
    return RfsdLoadInode(&TestVcb, &Key, &Inode) ? Inode.i_mtime : 0;
}

long k_write(unsigned long DirId, unsigned long ObjectId, unsigned __int64 Offset, void *Data, unsigned long Length, unsigned long Time)
{
    RFSD_KEY_IN_MEMORY Key = { DirId, ObjectId };
    return RfsdWriteToFile(&TestVcb, &Key, Offset, Data, Length, Time);
}

/* Un objet est designe par les deux premiers nombres de sa cle. */
#define KEY_OF(k) { (k)[0], (k)[1] }

/* Les recherches de blocs libres repartent du debut du disque. */
void k_rewind(void) { TestVcb.NextFreeBlock = 0; }

unsigned long k_links(const unsigned long *Object)
{
    RFSD_KEY_IN_MEMORY Key = KEY_OF(Object);
    RFSD_INODE Inode;
    return RfsdLoadInode(&TestVcb, &Key, &Inode) ? Inode.i_links_count : 0;
}

unsigned long k_free(void) { return TestVcb.SuperBlock->s_free_blocks_count; }

long k_lookup(const unsigned long *Dir, const char *Name, unsigned long *Found)
{
    RFSD_KEY_IN_MEMORY Directory = KEY_OF(Dir), Key = { 0, 0 };
    BOOLEAN Ready = TestVcb.JournalReady;
    long Status;

    TestVcb.JournalReady = TRUE;        /* passe par une transaction, sans rien ecrire */
    Status = RfsdLookupName(&TestVcb, &Directory, Name, (ULONG) strlen(Name), &Key);
    TestVcb.JournalReady = Ready;
    Found[0] = Key.k_dir_id;
    Found[1] = Key.k_objectid;
    return Status;
}

long k_create(const unsigned long *Dir, const char *Name, int IsDir, unsigned long Time, unsigned long *Created)
{
    RFSD_KEY_IN_MEMORY Directory = KEY_OF(Dir), Key = { 0, 0 };
    long Status = RfsdCreateObject(&TestVcb, &Directory, Name, (ULONG) strlen(Name), (BOOLEAN) IsDir, Time, &Key);
    Created[0] = Key.k_dir_id;
    Created[1] = Key.k_objectid;
    return Status;
}

long k_remove(const unsigned long *Dir, const char *Name, unsigned long Time)
{
    RFSD_KEY_IN_MEMORY Directory = KEY_OF(Dir);
    return RfsdRemoveObject(&TestVcb, &Directory, Name, (ULONG) strlen(Name), Time);
}

long k_rename(const unsigned long *From, const char *Old, const unsigned long *To, const char *New, int Replace, unsigned long Time)
{
    RFSD_KEY_IN_MEMORY A = KEY_OF(From), B = KEY_OF(To);
    return RfsdRenameObject(&TestVcb, &A, Old, (ULONG) strlen(Old), &B, New, (ULONG) strlen(New), (BOOLEAN) Replace, Time);
}

long k_resize(const unsigned long *Object, unsigned __int64 Size, unsigned long Time)
{
    RFSD_KEY_IN_MEMORY Key = KEY_OF(Object);
    return RfsdSetFileSize(&TestVcb, &Key, Size, Time);
}
