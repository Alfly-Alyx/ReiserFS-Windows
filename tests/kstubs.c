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
int   host_flush(void);
void  host_left(void);

PRFSD_GLOBAL RfsdGlobal = NULL;
static RFSD_VCB TestVcb;

/* La memoire manque a la demande MemoryFails, puis MemoryShort - 1 fois de suite. Chaque echange avec le disque en demande aussi */
long MemoryAsked = 0, MemoryFails = 0, MemoryShort = 1;
/* 1 : le driver a une demande en reserve pour chaque echange avec le disque (blockio.c, qui n'est pas ici) */
long DiskReserve = 0;
NTSTATUS RfsdPrepareReserve(PRFSD_VCB Vcb) { UNREFERENCED_PARAMETER(Vcb); return STATUS_SUCCESS; }
VOID RfsdFreeReserve(PRFSD_VCB Vcb) { UNREFERENCED_PARAMETER(Vcb); }
static int no_memory(void) { MemoryAsked++; return MemoryFails && MemoryAsked >= MemoryFails && MemoryAsked < MemoryFails + MemoryShort; }

PVOID NTAPI ExAllocatePoolWithTag(POOL_TYPE Type, SIZE_T Size, ULONG Tag)
{
    UNREFERENCED_PARAMETER(Type);
    UNREFERENCED_PARAMETER(Tag);
    return no_memory() ? NULL : host_alloc(Size);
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
    if (!DiskReserve && no_memory()) return STATUS_INSUFFICIENT_RESOURCES;
    return host_read(Offset, Buffer, Size) ? STATUS_SUCCESS : STATUS_END_OF_FILE;
}

NTSTATUS RfsdWriteDisk(PRFSD_VCB Vcb, ULONGLONG Offset, ULONG Size, PVOID Buffer)
{
    UNREFERENCED_PARAMETER(Vcb);
    if (!DiskReserve && no_memory()) return STATUS_INSUFFICIENT_RESOURCES;
    return host_write(Offset, Buffer, Size) ? STATUS_SUCCESS : STATUS_IO_DEVICE_ERROR;
}

/* Le lecteur de cartes : combien de fois la carte a change ; negatif : il n'y en a plus */
long MediaCount = 0;
NTSTATUS RfsdAskMedia(PRFSD_VCB Vcb, PULONG ChangeCount)
{
    UNREFERENCED_PARAMETER(Vcb);
    *ChangeCount = (ULONG) MediaCount;
    return MediaCount < 0 ? STATUS_NO_MEDIA_IN_DEVICE : STATUS_SUCCESS;
}

NTSTATUS RfsdFlushDisk(PRFSD_VCB Vcb)
{
    UNREFERENCED_PARAMETER(Vcb);
    if (!DiskReserve && no_memory()) return STATUS_INSUFFICIENT_RESOURCES;
    return host_flush() ? STATUS_SUCCESS : STATUS_IO_DEVICE_ERROR;
}

/* Un disque peut rendre n'importe quoi pour un bloc qu'on lui a dit libre : ici, 0xDD */
/* Un seul fil : rien a proteger */
VOID ExAcquireFastMutex(PFAST_MUTEX Mutex) { UNREFERENCED_PARAMETER(Mutex); }
VOID ExReleaseFastMutex(PFAST_MUTEX Mutex) { UNREFERENCED_PARAMETER(Mutex); }
LONG NTAPI KeSetEvent(PRKEVENT Event, KPRIORITY Increment, BOOLEAN Wait) { UNREFERENCED_PARAMETER(Increment); UNREFERENCED_PARAMETER(Wait); Event->Header.SignalState = 1; return 0; }
VOID NTAPI KeInitializeEvent(PRKEVENT Event, EVENT_TYPE Type, BOOLEAN State) { UNREFERENCED_PARAMETER(Type); Event->Header.SignalState = State; }
VOID NTAPI KeClearEvent(PRKEVENT Event) { Event->Header.SignalState = 0; }

/* Le disque repond plus tard : d'autres operations passent entre le depart d'un TRIM et sa reponse */
static PRFSD_TRIM Flying = NULL;
unsigned long LateTrims = 0, ShortTrims = 0;
static void trim_answer(void)
{
    ULONGLONG Told = 0;
    PRFSD_TRIM Trim = Flying;
    Flying = NULL;
    if (Trim) { RfsdSendTrim(&TestVcb, Trim, &Told); LateTrims++; }
}
/* Personne n'attend sous un verrou plus que ce delai : ici, le disque finit par repondre */
NTSTATUS NTAPI KeWaitForSingleObject(PVOID Object, KWAIT_REASON Reason, KPROCESSOR_MODE Mode, BOOLEAN Alertable, PLARGE_INTEGER Timeout)
{
    UNREFERENCED_PARAMETER(Object); UNREFERENCED_PARAMETER(Reason); UNREFERENCED_PARAMETER(Mode); UNREFERENCED_PARAMETER(Alertable); UNREFERENCED_PARAMETER(Timeout);
    ShortTrims++;
    trim_answer();
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI KeDelayExecutionThread(KPROCESSOR_MODE Mode, BOOLEAN Alertable, PLARGE_INTEGER Interval) { UNREFERENCED_PARAMETER(Mode); UNREFERENCED_PARAMETER(Alertable); UNREFERENCED_PARAMETER(Interval); return STATUS_SUCCESS; }
BOOLEAN RfsdTryPagesAgain(NTSTATUS Status, PULONG Try) { return RfsdIsMemoryShort(Status) && ++*Try <= RFSD_PAGE_TRIES; }
BOOLEAN RfsdStartTrims(PRFSD_VCB Vcb) { UNREFERENCED_PARAMETER(Vcb); return TRUE; }
/* Un pas du fil qui envoie les TRIM. All : jusqu'au bout. */
void k_trims(int All)
{
    do {
        if (Flying) trim_answer();
        else if (TestVcb.TrimWorker) Flying = RfsdNextTrim(&TestVcb);
        else break;
    } while (All);
}
PRFSD_VCB k_vcb(void) { return &TestVcb; }
int k_failed(void) { return TestVcb.GroupFailed; }
void k_pause(void) { RfsdPauseTrims(&TestVcb); RfsdAllowTrims(&TestVcb); }
unsigned long k_reserved(void) { return TestVcb.TrimBlocks; }

NTSTATUS RfsdTrimDisk(PRFSD_VCB Vcb, PRFSD_RUN Runs, ULONG Count)
{
    static UCHAR Junk[65536];
    ULONG i, b, n;
    if (!Junk[0]) memset(Junk, 0xDD, sizeof(Junk));
    for (i = 0; i < Count; i++)
        for (b = 0; b < Runs[i].Count; b += n) {
            n = min(Runs[i].Count - b, sizeof(Junk) / Vcb->BlockSize);
            if (!host_write((ULONGLONG) (Runs[i].Block + b) * Vcb->BlockSize, Junk, n * Vcb->BlockSize)) return STATUS_IO_DEVICE_ERROR;
        }
    return STATUS_SUCCESS;
}

/* 0 : chaque operation est aussitot validee. 1 : elles restent groupees jusqu'a k_sync. 2 : validees
   aussitot, sans attendre le disque a la fin, comme pour un disque USB. */
int Grouped = 0;

/* La valeur du pilote, sauf sur l'image de -arbre : trop petite, elle n'aurait jamais de groupe */
unsigned long FewBlocks = 4096;

/* Le plus de blocs de contenu qui ont attendu ensemble */
unsigned long Gathered = 0;
unsigned __int64 SimClock = 1000000000;

long k_sync(void) { return RfsdSyncVolume(&TestVcb); }
/* Les blocs que seul le journal contient encore, gardes en memoire ; k_place les met a leur place */
long k_logged(void) { return (long) TestVcb.LoggedCount; }
long k_place(void) { return RfsdPutInPlace(&TestVcb); }
/* Le PC dort deux secondes apres chaque operation : le disque est donc controle a chaque fois */
static LONGLONG SleepTime = 0;
LONGLONG RfsdSleepTime(VOID) { return SleepTime; }

long Awake = 0;              /* il ne dort pas : seul le lecteur de cartes dit alors que le disque a change */
void k_sleep(void) { if (!Awake && !TestVcb.Trims) SleepTime += 20000000; }     /* un TRIM d'avant la veille ne part plus */

/* Le pilote passe alors en lecture seule et demande une reparation : jamais sur un volume sain */
unsigned long Damage = 0;
VOID RfsdReportDamage(PRFSD_VCB Vcb) { Damage++; }

static long done(long Status)
{
    if (Status == (long) 0xC0000102) Damage++;      /* STATUS_FILE_CORRUPT_ERROR, comme RfsdEndChange */
    long Sync = Grouped == 2 ? RfsdSendVolume(&TestVcb) : Grouped ? 0 : k_sync();
    k_sleep();
    return Status < 0 ? Status : Sync < 0 && Sync != STATUS_INSUFFICIENT_RESOURCES ? Sync : Status;    /* Sans memoire, c'est fait et cela attend */
}

/* Le bloc tel que les operations groupees l'ont laisse, ou NULL s'il est sur le disque */
const unsigned char *k_changed(unsigned long Block) { return RfsdGroupBlock(&TestVcb, Block); }

/* Un volume BitLocker dont une zone va du bloc First au bloc Last ; First 0 : pas de BitLocker */
void k_fve(int Which, unsigned long First, unsigned long Last)
{
    if (!First) { TestVcb.FveCount = 0; return; }
    TestVcb.FveFirst[Which] = First; TestVcb.FveLast[Which] = Last; TestVcb.FveCount = Which + 1;
}
int k_fve_owned(void) { return RfsdFveBlocksAreOwned(&TestVcb); }

static RFSD_OPTIMIZE Optimize;

static long trim_step(PRFSD_OPTIMIZE Step)
{
    PRFSD_TRIM Trim;
    long Status = RfsdTrimFreeBlocks(&TestVcb, Step, &Trim), Sent = Trim ? RfsdSendTrim(&TestVcb, Trim, &Step->Trimmed) : 0;
    return Status < 0 ? Status : Sent;
}

/* Une etape. Action : 1 analyse, 2 defragmentation, 3 TRIM ; 0 : continue. Renvoie 1 a la fin. */
long k_optimize(unsigned long Action)
{
    long Status;
    if (Action) { memset(&Optimize, 0, sizeof(Optimize)); Optimize.Action = Action; }
    if (Optimize.Done || !Optimize.Action) return 1;
    Status = done(Optimize.Action == RFSD_OPTIMIZE_TRIM ? trim_step(&Optimize) : RfsdOptimizeFiles(&TestVcb, &Optimize));
    return Status < 0 ? Status : Optimize.Done != 0;
}
/* Change la taille du volume, en blocs : une etape. Renvoie 1 a la fin. Le pilote arrete les TRIM autour. */
static RFSD_OPTIMIZE Resize;
int k_resizing(void) { return Resize.Action && !Resize.Done; }
unsigned long k_total_blocks(void) { return TestVcb.SuperBlock->s_blocks_count; }
long k_resize_step(unsigned long Blocks)
{
    long Status;
    if (!k_resizing()) {
        memset(&Resize, 0, sizeof(Resize));
        Resize.Action = RFSD_OPTIMIZE_RESIZE;
        Resize.Block = Blocks;
        if (Blocks > TestVcb.SuperBlock->s_blocks_count) TestVcb.Header.FileSize.QuadPart = (LONGLONG) Blocks * TestVcb.BlockSize;
    }
    RfsdPauseTrims(&TestVcb);
    Status = done(RfsdResizeStep(&TestVcb, &Resize));
    RfsdAllowTrims(&TestVcb);
    if (Status < 0) memset(&Resize, 0, sizeof(Resize));
    return Status < 0 ? Status : Resize.Done != 0;
}
/* Jusqu'au bout. Renvoie le nombre d'etapes */
long k_resize_volume(unsigned long Blocks)
{
    long Status, Steps = 0;
    memset(&Resize, 0, sizeof(Resize));
    do { Status = k_resize_step(Blocks); Steps++; } while (Status == 0);
    return Status < 0 ? Status : Steps;
}
unsigned long k_smallest(void)
{
    ULONG Blocks;
    if (!NT_SUCCESS(RfsdSyncVolume(&TestVcb)) || !NT_SUCCESS(RfsdSmallestSize(&TestVcb, &Blocks))) return 0;
    return Blocks;
}
/* 0 fichiers, 1 en morceaux, 2 sans place, 3 morceaux, 4 blocs, 5 deplaces, 6 TRIM */
unsigned __int64 k_total(int Which)
{
    unsigned __int64 Totals[] = { Optimize.Files, Optimize.Fragmented, Optimize.Skipped, Optimize.Pieces, Optimize.Blocks, Optimize.Moved, Optimize.Trimmed };
    return Totals[Which];
}
/* TRIM de tout l'espace libre, sans deranger la defragmentation en cours */
long k_trim(void)
{
    RFSD_OPTIMIZE Trim = { RFSD_OPTIMIZE_TRIM };
    long Status = 0;
    while (Status >= 0 && !Trim.Done) Status = trim_step(&Trim);
    return done(Status);
}
void k_trim_freed(int On) { TestVcb.TrimFreed = (BOOLEAN) On; }

int k_mount(void)
{
    static int Ready = 0; NTSTATUS Status;
    if (!Ready++) { RfsdInitializeTrims(); }
    TestVcb.JournalReady = TestVcb.GroupFailed = FALSE;
    TestVcb.ChangeCount = (ULONG) MediaCount;
    TestVcb.TrimWorker = FALSE;
    TestVcb.ShrinkTo = TestVcb.ShrinkLost = 0;
    memset(&Resize, 0, sizeof(Resize));
    Flying = NULL;
    RfsdFreeGroup(&TestVcb);
    RfsdFreeReplay(&TestVcb);
    if (TestVcb.SuperBlock)
        ExFreePool(TestVcb.SuperBlock);
    host_left();            /* Demonte : tout doit etre rendu, meme apres un refus du disque */
    TestVcb.SuperBlock = RfsdLoadSuper(&TestVcb, FALSE, &Status);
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
    long Status;
    /* Groupees : trois ecritures sur quatre attendent en memoire, comme celles du cache sur un disque interne */
    TestVcb.MayGather = Grouped == 1 && (Offset / 7 + Length + Time) % 4 != 0;
    Status = RfsdWriteToFile(&TestVcb, &Key, Offset, Data, Length, Time);
    TestVcb.MayGather = FALSE;
    if (TestVcb.GatherCount > Gathered) Gathered = TestVcb.GatherCount;
    return done(Status);
}

/* Un objet est designe par les deux premiers nombres de sa cle. */
#define KEY_OF(k) { (k)[0], (k)[1] }

/* Les recherches de blocs libres repartent du debut du disque. */
void k_rewind(void) { TestVcb.NextFreeBlock = 0; }
void k_next(unsigned long Block) { TestVcb.NextFreeBlock = Block; }
/* Le fichier que la defragmentation est en train de deplacer, et ou elle en est */
int k_moving(unsigned long *Object, unsigned long *Index)
{
    Object[0] = Optimize.DirId; Object[1] = Optimize.ObjectId; *Index = Optimize.Index;
    return Optimize.Busy && !Optimize.Done;
}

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
    long Status = RfsdCreateObject(&TestVcb, &Directory, Name, (ULONG) strlen(Name), (BOOLEAN) IsDir, NULL, 0, Time, &Key);
    Status = done(Status);
    Created[0] = Key.k_dir_id;
    Created[1] = Key.k_objectid;
    return Status;
}

long k_symlink(const unsigned long *Dir, const char *Name, const char *Target, unsigned long Time, unsigned long *Created)
{
    RFSD_KEY_IN_MEMORY Directory = KEY_OF(Dir), Key = { 0, 0 };
    long Status = RfsdCreateObject(&TestVcb, &Directory, Name, (ULONG) strlen(Name), FALSE, Target, (ULONG) strlen(Target), Time, &Key);
    Status = done(Status);
    Created[0] = Key.k_dir_id;
    Created[1] = Key.k_objectid;
    return Status;
}

long k_hardlink(const unsigned long *Object, const unsigned long *Dir, const char *Name, int Replace, unsigned long Time)
{
    RFSD_KEY_IN_MEMORY File = KEY_OF(Object), Directory = KEY_OF(Dir);
    return done(RfsdLinkObject(&TestVcb, &File, &Directory, Name, (ULONG) strlen(Name), (BOOLEAN) Replace, Time));
}

/* Le type du fichier, 0xA000 pour un lien symbolique */
unsigned long k_type(const unsigned long *Object)
{
    RFSD_KEY_IN_MEMORY Key = KEY_OF(Object);
    RFSD_INODE Inode;
    return RfsdLoadInode(&TestVcb, &Key, &Inode) ? Inode.i_mode & 0xF000 : 0;
}

long k_remove(const unsigned long *Dir, const char *Name, unsigned long Time)
{
    RFSD_KEY_IN_MEMORY Directory = KEY_OF(Dir);
    return done(RfsdRemoveObject(&TestVcb, &Directory, Name, (ULONG) strlen(Name), Time));
}

long k_rename(const unsigned long *From, const char *Old, const unsigned long *To, const char *New, int Replace, unsigned long Time)
{
    RFSD_KEY_IN_MEMORY A = KEY_OF(From), B = KEY_OF(To);
    return done(RfsdRenameObject(&TestVcb, &A, Old, (ULONG) strlen(Old), &B, New, (ULONG) strlen(New), (BOOLEAN) Replace, Time));
}

long k_resize(const unsigned long *Object, unsigned __int64 Size, unsigned long Time)
{
    RFSD_KEY_IN_MEMORY Key = KEY_OF(Object);
    return done(RfsdSetFileSize(&TestVcb, &Key, Size, Time));
}

long k_readonly(const unsigned long *Object, int On, unsigned long Time)
{
    RFSD_KEY_IN_MEMORY Key = KEY_OF(Object);
    return done(RfsdSetObjectInfo(&TestVcb, &Key, (BOOLEAN) (On != 0), (BOOLEAN) (On == 0), Time, Time, Time));
}

/* FSCTL_MOVE_FILE de BitLocker, comme RfsdMoveOpenFile */
long k_move(const unsigned long *Object, unsigned long Index, unsigned long Target, unsigned long Count)
{
    RFSD_KEY_IN_MEMORY Key = KEY_OF(Object);
    long Status;
    RfsdPauseTrims(&TestVcb);
    Status = RfsdSyncVolume(&TestVcb);
    if (Status >= 0) Status = done(RfsdMoveFile(&TestVcb, &Key, Index, Target, Count));
    RfsdAllowTrims(&TestVcb);
    return Status;
}
/* Le bloc du disque ou se trouve ce bloc du fichier, 0 pour un trou, -1 sinon */
unsigned long k_where(const unsigned long *Object, unsigned long Index)
{
    RFSD_KEY_IN_MEMORY Key = KEY_OF(Object);
    PRFSD_BDL Bdl = NULL;
    RFSD_INODE Inode;
    ULONG Count = 0, i;
    unsigned long Found = (unsigned long) -1;
    if (!RfsdLoadInode(&TestVcb, &Key, &Inode) || RfsdBuildBDL2(&TestVcb, &Key, &Inode, 0, Inode.i_size, &Count, &Bdl) < 0) return Found;
    for (i = 0; i < Count; i++) if (Bdl[i].Offset / TestVcb.BlockSize == Index) Found = (unsigned long) (Bdl[i].Lba / TestVcb.BlockSize);
    if (Bdl) ExFreePool(Bdl);
    return Found;
}

/* --- Noms : les vrais create.c, memory.c et misc.c ------------------------------- */

static RFSD_GLOBAL TestGlobal;
static struct nls_table Utf8 = { "utf8" };
static RFSD_MCB RootMcb;

BOOLEAN NTAPI ExAcquireSharedStarveExclusive(PERESOURCE Resource, BOOLEAN Wait)
{
    return TRUE;
}

#undef ExReleaseResourceLite
VOID FASTCALL ExReleaseResourceLite(PERESOURCE Resource)
{
}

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
