/*
 * Le cache de Windows en deux cents lignes, sous le vrai code des ecritures du driver (change.c et flush.c) : ce que
 * CcCopyWrite accepte attend en memoire, et revient plus tard au driver comme le ferait l'ecrivain differe.
 */
/* Ce que les en-tetes de mingw n'ont pas, et que l'essai n'appelle pas */
#define RTL_QUERY_REGISTRY_TYPECHECK 0x100
#define RTL_QUERY_REGISTRY_TYPECHECK_SHIFT 24
#define IOCTL_VOLUME_PREPARE_FOR_SHRINK 0x56C05C
typedef struct { unsigned __int64 VolumeSize; } VOLUME_SHRINK_INFO, *PVOLUME_SHRINK_INFO;
#undef KeQuerySystemTime
#define KeQuerySystemTime(p) ((p)->QuadPart = 134000000000000000LL)
#include "../sys/src/change.c"

PRFSD_VCB k_vcb(void); void *host_alloc(size_t); void host_free(void *);
enum { SLOTS = 400 };
typedef struct { RFSD_FCB Fcb; RFSD_MCB Mcb; RFSD_INODE Inode; FILE_OBJECT File; PUCHAR Data, Dirty; ULONG Room, Cursor; BOOLEAN Used; } SLOT;
static SLOT Slot[SLOTS];
static NTSTATUS Last;
unsigned long Told = 0;      /* pertes annoncees */
unsigned long Lost = 0, Promises = 0;      /* blocs refuses a l'ecrivain differe ; ecritures acceptees d'avance */
int Forgets = 0;                           /* 1 : et le vidage dit alors que tout va bien ; 2 : Windows garde la page et la redemandera */
static SLOT *of_section(PSECTION_OBJECT_POINTERS S) { return CONTAINING_RECORD(S, SLOT, Fcb.SectionObject); }
static SLOT *of_file(PFILE_OBJECT F) { return CONTAINING_RECORD(F, SLOT, File); }

/* Un seul fil : rien a proteger */
BOOLEAN NTAPI ExAcquireResourceExclusiveLite(PERESOURCE R, BOOLEAN W) { return TRUE; }
BOOLEAN NTAPI ExAcquireResourceSharedLite(PERESOURCE R, BOOLEAN W) { return TRUE; }
BOOLEAN NTAPI ExAcquireSharedStarveExclusive(PERESOURCE R, BOOLEAN W) { return TRUE; }
VOID FASTCALL ExReleaseResourceLite(PERESOURCE R) { }
BOOLEAN NTAPI ExIsResourceAcquiredExclusiveLite(PERESOURCE R) { return FALSE; }
NTSTATUS NTAPI ObQueryNameString(PVOID O, POBJECT_NAME_INFORMATION N, ULONG L, PULONG R) { Told++; return STATUS_UNSUCCESSFUL; }
LONG NTAPI KeReadStateEvent(PRKEVENT E) { return 1; }
VOID NTAPI KeQuerySystemTimePrecise(PLARGE_INTEGER T) { T->QuadPart = 134000000000000000LL; }
BOOLEAN NTAPI FsRtlCheckLockForWriteAccess(PFILE_LOCK L, PIRP I) { return TRUE; }
BOOLEAN NTAPI FsRtlIsNtstatusExpected(NTSTATUS S) { return TRUE; }
NTSTATUS RfsdLockUserBuffer(PIRP Irp, ULONG Length, LOCK_OPERATION Operation) { return STATUS_SUCCESS; }
PVOID RfsdGetUserBuffer(PIRP Irp) { return Irp->UserBuffer; }
NTSTATUS RfsdCompleteIrpContext(PRFSD_IRP_CONTEXT C, NTSTATUS Status) { return Last = Status; }
NTSTATUS RfsdQueueRequest(PRFSD_IRP_CONTEXT C) { return Last = STATUS_PENDING; }

VOID NTAPI CcInitializeCacheMap(PFILE_OBJECT F, PCC_FILE_SIZES S, BOOLEAN P, PCACHE_MANAGER_CALLBACKS C, PVOID X) { F->PrivateCacheMap = F; of_file(F)->Fcb.SectionObject.DataSectionObject = F; of_file(F)->Fcb.SectionObject.SharedCacheMap = F; }
BOOLEAN NTAPI CcCanIWrite(PFILE_OBJECT F, ULONG L, BOOLEAN W, BOOLEAN R) { return TRUE; }
VOID NTAPI CcSetFileSizes(PFILE_OBJECT F, PCC_FILE_SIZES S) { }
BOOLEAN NTAPI CcPurgeCacheSection(PSECTION_OBJECT_POINTERS S, PLARGE_INTEGER O, ULONG L, ULONG U) { return TRUE; }
BOOLEAN NTAPI CcCopyWrite(PFILE_OBJECT F, PLARGE_INTEGER O, ULONG Length, BOOLEAN W, PVOID Buffer)
{
    SLOT *s = of_file(F); ULONG p, End = O->LowPart + Length;
    if (End > s->Room) {
        ULONG Room = (max(End, s->Room * 2) + 2 * PAGE_SIZE) & ~(PAGE_SIZE - 1); PUCHAR d = host_alloc(Room), m = host_alloc(Room / PAGE_SIZE + 1);
        memset(d, 0, Room); memset(m, 0, Room / PAGE_SIZE + 1);
        if (s->Data) { memcpy(d, s->Data, s->Room); memcpy(m, s->Dirty, s->Room / PAGE_SIZE); host_free(s->Data); host_free(s->Dirty); }
        s->Data = d; s->Dirty = m; s->Room = Room;
    }
    memcpy(s->Data + O->LowPart, Buffer, Length);
    for (p = O->LowPart / PAGE_SIZE; p <= (End - 1) / PAGE_SIZE; p++) s->Dirty[p] = 1;
    Promises++;
    return TRUE;
}

static NTSTATUS write_irp(SLOT *s, ULONG Offset, PVOID Buffer, ULONG Length, BOOLEAN Paging)
{
    IRP Irp; IO_STACK_LOCATION Sp; RFSD_IRP_CONTEXT C;
    memset(&Irp, 0, sizeof(Irp)); memset(&Sp, 0, sizeof(Sp)); memset(&C, 0, sizeof(C));
    Irp.UserBuffer = Buffer; Irp.Tail.Overlay.CurrentStackLocation = &Sp; Irp.Flags = Paging ? IRP_PAGING_IO | IRP_NOCACHE : 0;
    Sp.Parameters.Write.Length = Length; Sp.Parameters.Write.ByteOffset.QuadPart = Offset; Sp.FileObject = &s->File;
    C.Irp = &Irp; C.FileObject = &s->File; C.IsSynchronous = TRUE; C.DeviceObject = NULL;
    Last = STATUS_SUCCESS;
    RfsdWriteFile(&C);
    return Last;
}

/* Au plus Most morceaux de 1 Mio de pages modifiees, comme l'ecrivain differe */
static NTSTATUS flush_some(SLOT *s, ULONG Most)
{
    ULONG Pages = (s->Room + PAGE_SIZE - 1) / PAGE_SIZE, p, n; NTSTATUS Status = STATUS_SUCCESS, One;
    for (p = 0; p < Pages && Most; p++) if (s->Dirty[p]) {
        for (n = 1; n < 256 && p + n < Pages && s->Dirty[p + n]; n++) ;
        One = write_irp(s, p * PAGE_SIZE, s->Data + p * PAGE_SIZE, n * PAGE_SIZE, TRUE);
        if (NT_SUCCESS(One) || Forgets != 2) memset(s->Dirty + p, 0, n);    /* Refusee ou non, Windows peut oublier la page */
        if (!NT_SUCCESS(One)) { Lost += n; if (!Forgets) Status = One; }
        p += n - 1; Most--;
    }
    return Status;
}
VOID NTAPI CcFlushCache(PSECTION_OBJECT_POINTERS S, PLARGE_INTEGER O, ULONG L, PIO_STATUS_BLOCK Io) { Io->Status = flush_some(of_section(S), ~0u); Io->Information = 0; }

/* Ce que l'essai appelle */
void p_start(void)
{
    PRFSD_VCB Vcb = k_vcb(); static RFSD_GLOBAL Global;
    InitializeListHead(&Vcb->FcbList); InitializeListHead(&Vcb->AheadList);
    RfsdGlobal = &Global; CommitThread = (PVOID) 1; Vcb->SyncOnClose = FALSE; Vcb->NoAhead = FALSE; Vcb->AheadBlocks = 0;
}
int p_open(const unsigned long *Key)
{
    int i; SLOT *s; PRFSD_VCB Vcb = k_vcb();
    for (i = 0; i < SLOTS && Slot[i].Used; i++) ;
    if (i == SLOTS) return -1;
    s = &Slot[i]; memset(s, 0, sizeof(*s));
    s->Used = TRUE; s->Fcb.Identifier.Type = RFSDFCB; s->Fcb.Identifier.Size = sizeof(RFSD_FCB); s->Fcb.Vcb = Vcb; s->Fcb.RfsdMcb = &s->Mcb; s->Fcb.Inode = &s->Inode;
    s->Mcb.Key.k_dir_id = Key[0]; s->Mcb.Key.k_objectid = Key[1]; s->Fcb.ReferenceCount = 1;
    s->File.FsContext = &s->Fcb; s->File.Flags = FO_SYNCHRONOUS_IO;
    RfsdReloadInode(&s->Fcb); RfsdSetSizes(&s->Fcb, s->Inode.i_size);
    InsertTailList(&Vcb->FcbList, &s->Fcb.Next);
    return i;
}
long p_write(int i, unsigned long Offset, void *Buffer, unsigned long Length)
{
    SLOT *s = &Slot[i]; long Status = write_irp(s, Offset, Buffer, Length, FALSE);
    if (NT_SUCCESS(Status) && !IsFlagOn(s->Fcb.Flags, FCB_AHEAD)) {     /* Ecrit sans le cache : la prochaine page lue le contiendrait */
        LARGE_INTEGER O; ULONG p;
        O.QuadPart = Offset; CcCopyWrite(&s->File, &O, Length, TRUE, Buffer); Promises--;
        for (p = Offset / PAGE_SIZE; p <= (Offset + Length - 1) / PAGE_SIZE; p++) s->Dirty[p] = 0;
    }
    return Status;
}
/* Une projection en memoire : les pages changent sans que le driver le sache */
void p_map(int i, unsigned long Offset, void *Buffer, unsigned long Length) { LARGE_INTEGER O; O.QuadPart = Offset; Slot[i].Fcb.SectionObject.DataSectionObject = &Slot[i].File; CcCopyWrite(&Slot[i].File, &O, Length, TRUE, Buffer); Promises--; }
unsigned long p_size(int i) { return Slot[i].Fcb.Header.FileSize.LowPart; }
int  p_ahead(int i) { return Slot[i].Used && IsFlagOn(Slot[i].Fcb.Flags, FCB_AHEAD) != 0; }
long p_flush(int i) { return RfsdFlushFile(&Slot[i].Fcb); }
void p_lazy(int i) { if (Slot[i].Used && Slot[i].Data) flush_some(&Slot[i], 1); }
/* Windows avait oublie les pages refusees : il les relit, puis un programme les change de nouveau */
void p_reread(int i) { SLOT *s = &Slot[i]; RfsdNotePagesRead(&s->Fcb, 0, s->Room); memset(s->Dirty, 1, (s->Fcb.Header.FileSize.LowPart + PAGE_SIZE - 1) / PAGE_SIZE); }
void p_close(int i) { SLOT *s = &Slot[i]; RemoveEntryList(&s->Fcb.Next); if (s->Data) { host_free(s->Data); host_free(s->Dirty); } s->Used = FALSE; }
void p_room(void) { RfsdMakeRoom(k_vcb(), 0); }       /* avant un nouveau nom ou un changement de nom */
unsigned long p_promised(void) { return k_vcb()->AheadBlocks; }
