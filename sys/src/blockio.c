/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             blockio.c
 * PURPOSE:          
 * PROGRAMMER:       Mark Piper, Matt Wu, Bo Brantén.
 * HOMEPAGE:         
 * UPDATE HISTORY: 
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"

/* GLOBALS ***************************************************************/

extern PRFSD_GLOBAL RfsdGlobal;

/* DEFINITIONS *************************************************************/

typedef struct _RFSD_RW_CONTEXT {
        PIRP        MasterIrp;
        KEVENT      Event;
        BOOLEAN     Wait;
        ULONG       Blocks;
        ULONG       Length;
} RFSD_RW_CONTEXT, *PRFSD_RW_CONTEXT;

#ifdef _PREFAST_
IO_COMPLETION_ROUTINE RfsdReadWriteBlockSyncCompletionRoutine;
IO_COMPLETION_ROUTINE RfsdReadWriteBlockAsyncCompletionRoutine;
IO_COMPLETION_ROUTINE RfsdMediaEjectControlCompletion;
#endif // _PREFAST_

NTSTATUS
RfsdReadWriteBlockSyncCompletionRoutine (
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PVOID Context    );

NTSTATUS
RfsdReadWriteBlockAsyncCompletionRoutine (
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PVOID Context    );

NTSTATUS
RfsdMediaEjectControlCompletion (
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PVOID Contxt     );

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdLockUserBuffer)
#pragma alloc_text(PAGE, RfsdGetUserBuffer)
#pragma alloc_text(PAGE, RfsdReadSync)
#pragma alloc_text(PAGE, RfsdReadDisk)
#pragma alloc_text(PAGE, RfsdDiskIoControl)
#pragma alloc_text(PAGE, RfsdAskAgain)
#pragma alloc_text(PAGE, RfsdTryPagesAgain)
#pragma alloc_text(PAGE, RfsdAskDisk)
#if RFSD_JOURNAL_WRITE
#pragma alloc_text(PAGE, RfsdWriteDisk)
#pragma alloc_text(PAGE, RfsdPrepareReserve)
#pragma alloc_text(PAGE, RfsdFreeReserve)
#pragma alloc_text(PAGE, RfsdTrimDisk)
#pragma alloc_text(PAGE, RfsdFlushDisk)
#endif
#pragma alloc_text(PAGE, RfsdReadWriteBlocks)
#pragma alloc_text(PAGE, RfsdMediaEjectControl)
#pragma alloc_text(PAGE, RfsdDiskShutDown)
#endif

/* FUNCTIONS ***************************************************************/

NTSTATUS
RfsdLockUserBuffer (IN PIRP     Irp,
            IN ULONG            Length,
            IN LOCK_OPERATION   Operation)
{
    NTSTATUS Status;

    PAGED_CODE();

    ASSERT(Irp != NULL);
    
    if (Irp->MdlAddress != NULL) {

        return STATUS_SUCCESS;
    }
    
    IoAllocateMdl(Irp->UserBuffer, Length, FALSE, FALSE, Irp);
    
    if (Irp->MdlAddress == NULL) {

        return STATUS_INSUFFICIENT_RESOURCES;
    }
    
    __try {

        MmProbeAndLockPages(Irp->MdlAddress, Irp->RequestorMode, Operation);
        
        Status = STATUS_SUCCESS;
    } __except (EXCEPTION_EXECUTE_HANDLER) {

        IoFreeMdl(Irp->MdlAddress);
        
        Irp->MdlAddress = NULL;

        DbgBreak();
        
        Status = STATUS_INVALID_USER_BUFFER;
    }
    
    return Status;
}

PVOID
RfsdGetUserBuffer (IN PIRP Irp )
{
    PAGED_CODE();

    ASSERT(Irp != NULL);
    
    if (Irp->MdlAddress) {

#if (_WIN32_WINNT >= 0x0500)
        return MmGetSystemAddressForMdlSafe(Irp->MdlAddress, NormalPagePriority);
#else
        return MmGetSystemAddressForMdl(Irp->MdlAddress);
#endif
    } else {

        return Irp->UserBuffer;
    }
}

NTSTATUS
RfsdReadWriteBlockSyncCompletionRoutine (
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PVOID Context    )
{
    PRFSD_RW_CONTEXT pContext = (PRFSD_RW_CONTEXT)Context;

    if (!NT_SUCCESS( Irp->IoStatus.Status )) {
		DbgBreak(); // [mark]
        pContext->MasterIrp->IoStatus = Irp->IoStatus;
    }

    IoFreeMdl( Irp->MdlAddress );
    IoFreeIrp( Irp );

    if (InterlockedDecrement(&pContext->Blocks) == 0) {

        pContext->MasterIrp->IoStatus.Information = 0;

        if (NT_SUCCESS(pContext->MasterIrp->IoStatus.Status)) {

            pContext->MasterIrp->IoStatus.Information =
                pContext->Length;
        }

        KeSetEvent( &pContext->Event, 0, FALSE );
    }

    UNREFERENCED_PARAMETER( DeviceObject );

    return STATUS_MORE_PROCESSING_REQUIRED;
}

NTSTATUS
RfsdReadWriteBlockAsyncCompletionRoutine (
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PVOID Context
    )
{
    PRFSD_RW_CONTEXT pContext = (PRFSD_RW_CONTEXT)Context;

    if (!NT_SUCCESS( Irp->IoStatus.Status )) {
		DbgBreak(); // [mark]
        pContext->MasterIrp->IoStatus = Irp->IoStatus;
    }

    if (InterlockedDecrement(&pContext->Blocks) == 0) {

        pContext->MasterIrp->IoStatus.Information = 0;

        if (NT_SUCCESS(pContext->MasterIrp->IoStatus.Status)) {

            pContext->MasterIrp->IoStatus.Information =
                pContext->Length;
        }

        IoMarkIrpPending( pContext->MasterIrp );

        ExFreePool(pContext);
    }

    UNREFERENCED_PARAMETER( DeviceObject );

    return STATUS_SUCCESS;
}

// Looks like this is really just getting an MDL (memory descriptor list) from the MM and doing its business...
// ... but IoCallDriver is what will actually read from the disk device to furnish non-chached or paging IO operations!
// NOTE: It is vital that IoCallDriver use sector-aligned offset and length (otherwise, 0xc000000d = STATUS_INVALID_PARAMETER) will result!
NTSTATUS
RfsdReadWriteBlocks(
    IN PRFSD_IRP_CONTEXT IrpContext,
    IN PRFSD_VCB        Vcb,
    IN PRFSD_BDL        RfsdBDL,		// The block-description list
    IN ULONG            Length,			// Length of data to read
    IN ULONG            Count,			// Count of blocks inside the BDL
    IN BOOLEAN          bVerify )
{
    PMDL                Mdl;
    PIRP                Irp;
    PIRP                MasterIrp = IrpContext->Irp;
    PIO_STACK_LOCATION  IrpSp;
    NTSTATUS            Status = STATUS_SUCCESS;
    PRFSD_RW_CONTEXT    pContext = NULL;
    ULONG               i = 0;
    BOOLEAN             bBugCheck = FALSE;

    PAGED_CODE();

    ASSERT(MasterIrp);

    __try {

        pContext = ExAllocatePoolWithTag(NonPagedPool, sizeof(RFSD_RW_CONTEXT), RFSD_POOL_TAG);

        if (!pContext) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
            __leave;
        }

        RtlZeroMemory(pContext, sizeof(RFSD_RW_CONTEXT));

        pContext->Wait = IrpContext->IsSynchronous;
        pContext->MasterIrp = MasterIrp;
        pContext->Blocks = Count;
        pContext->Length = 0;

        if (pContext->Wait) {
            KeInitializeEvent(&(pContext->Event), NotificationEvent, FALSE);
        }

        for (i = 0; i < Count; i++) {

            Irp = IoMakeAssociatedIrp( 
                        MasterIrp,
                        (CCHAR)(Vcb->TargetDeviceObject->StackSize + 1) );

            if (!Irp) {
                ExFreePool(pContext);
                pContext = NULL;
                Status = STATUS_INSUFFICIENT_RESOURCES;
                __leave;
            }

            Mdl = IoAllocateMdl( (PCHAR)MasterIrp->UserBuffer +
                    RfsdBDL[i].Offset,
                    RfsdBDL[i].Length,
                    FALSE,
                    FALSE,
                    Irp );

            if (!Mdl)  {
                IoFreeIrp(Irp);
                ExFreePool(pContext);
                pContext = NULL;
                Status = STATUS_INSUFFICIENT_RESOURCES;
                __leave;
            }
            
            IoBuildPartialMdl( MasterIrp->MdlAddress,
                        Mdl,
                        (PCHAR)MasterIrp->UserBuffer + RfsdBDL[i].Offset,
                        RfsdBDL[i].Length );
                
            IoSetNextIrpStackLocation( Irp );
            IrpSp = IoGetCurrentIrpStackLocation( Irp );
                
            
            IrpSp->MajorFunction = IrpContext->MajorFunction;
            IrpSp->Parameters.Read.Length = RfsdBDL[i].Length;
            IrpSp->Parameters.Read.ByteOffset.QuadPart = RfsdBDL[i].Lba;

            IoSetCompletionRoutine(
                    Irp,
                    ((IrpContext->IsSynchronous) ?
						(&RfsdReadWriteBlockSyncCompletionRoutine) :
						(&RfsdReadWriteBlockAsyncCompletionRoutine)),
                    (PVOID) pContext,
                    TRUE,
                    TRUE,
                    TRUE );

            IrpSp = IoGetNextIrpStackLocation( Irp );

            IrpSp->MajorFunction = IrpContext->MajorFunction;
            IrpSp->Parameters.Read.Length = RfsdBDL[i].Length;
            IrpSp->Parameters.Read.ByteOffset.QuadPart = RfsdBDL[i].Lba;

            if (bVerify) {
                SetFlag( IrpSp->Flags, SL_OVERRIDE_VERIFY_VOLUME );
            }

            RfsdBDL[i].Irp = Irp;
        }

        MasterIrp->AssociatedIrp.IrpCount = Count;

        if (IrpContext->IsSynchronous) {
            MasterIrp->AssociatedIrp.IrpCount += 1;
        }

        pContext->Length = Length;

        bBugCheck = TRUE;

        for (i = 0; i < Count; i++) {
            Status = IoCallDriver ( Vcb->TargetDeviceObject,
                                    RfsdBDL[i].Irp);
        }

        if (IrpContext->IsSynchronous) {
            KeWaitForSingleObject( &(pContext->Event),
                                   Executive, KernelMode, FALSE, NULL );

            KeClearEvent( &(pContext->Event) );
        }

    } __finally {

        if (!bBugCheck && !AbnormalTermination()) {

            // Nothing was sent to the disk: Status says why, and the caller completes the request
            while (i-- > 0) {
                IoFreeMdl( RfsdBDL[i].Irp->MdlAddress );
                IoFreeIrp( RfsdBDL[i].Irp );
                RfsdBDL[i].Irp = NULL;
            }

        } else if (IrpContext->IsSynchronous) {
            if (MasterIrp)
                Status = MasterIrp->IoStatus.Status;

            if (pContext)
                ExFreePool(pContext);

        } else {
            IrpContext->Irp = NULL;
            Status = STATUS_PENDING;
        }

        if (AbnormalTermination()) {
            if (bBugCheck) {
                RfsdBugCheck(RFSD_BUGCHK_BLOCK, 0, 0, 0);
            }

            for (i = 0; i < Count; i++)  {
                if (RfsdBDL[i].Irp != NULL ) {
                    if ( RfsdBDL[i].Irp->MdlAddress != NULL ) {
                        IoFreeMdl( RfsdBDL[i].Irp->MdlAddress );
                    }

                    IoFreeIrp( RfsdBDL[i].Irp );
                }
            }
        }
    }

    return Status;
}

static IO_COMPLETION_ROUTINE RfsdSendSyncCompletion;

static NTSTATUS NTAPI
RfsdSendSyncCompletion (
    IN PDEVICE_OBJECT   DeviceObject,
    IN PIRP             Irp,
    IN PVOID            Event)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Irp);

    KeSetEvent((PKEVENT) Event, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;             // RfsdSendSync frees it
}

#define RESERVE_LENGTH  0x10000

typedef struct _RFSD_RESERVE {
    KEVENT  Free;                   // Nobody is using it
    PIRP    Irp;
    PMDL    Mdl;                    // For RESERVE_LENGTH bytes, wherever they start in a page
    ULONG   Count;                  // For RfsdAskMedia
} RFSD_RESERVE, *PRFSD_RESERVE;

/* The same as RfsdSendSync, when there is no memory for a new request. */
LONG EtudeReserve;     // ETUDE : tout passe par la reserve
static NTSTATUS
RfsdSendFromReserve (
    IN PRFSD_VCB    Vcb,
    IN ULONG        MajorFunction,
    IN OUT PVOID    Buffer,
    IN ULONG        Length,
    IN ULONGLONG    Offset,
    IN BOOLEAN      Override)
{
    PRFSD_RESERVE       Reserve = Vcb->Reserve;
    PDEVICE_OBJECT      Device = Vcb->TargetDeviceObject;
    PIO_STACK_LOCATION  Stack;
    KEVENT              Event;
    NTSTATUS            Status = STATUS_SUCCESS;
    ULONG               Done = 0, Part;
    PIRP                Irp;

    if (!Reserve || (Length && !FlagOn(Device->Flags, DO_DIRECT_IO))) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    KeWaitForSingleObject(&Reserve->Free, Executive, KernelMode, FALSE, NULL);
    Irp = Reserve->Irp;

    do {
        Part = min(Length - Done, RESERVE_LENGTH);
        IoReuseIrp(Irp, STATUS_SUCCESS);
        if (Part) {
            MmInitializeMdl(Reserve->Mdl, (PUCHAR) Buffer + Done, Part);
            __try {
                MmProbeAndLockPages(Reserve->Mdl, KernelMode, MajorFunction == IRP_MJ_READ ? IoWriteAccess : IoReadAccess);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                Status = STATUS_INSUFFICIENT_RESOURCES;
            }
            if (!NT_SUCCESS(Status)) {
                break;
            }
            Irp->MdlAddress = Reserve->Mdl;
        }
        KeInitializeEvent(&Event, NotificationEvent, FALSE);
        Irp->Tail.Overlay.Thread = PsGetCurrentThread();
        Stack = IoGetNextIrpStackLocation(Irp);
        Stack->MajorFunction = (UCHAR) MajorFunction;
        if (Part) {                                     // Parameters.Read has the same fields
            Stack->Parameters.Write.Length = Part;
            Stack->Parameters.Write.ByteOffset.QuadPart = (LONGLONG) (Offset + Done);
        }
        if (Override) {
            SetFlag(Stack->Flags, SL_OVERRIDE_VERIFY_VOLUME);
        }
        IoSetCompletionRoutine(Irp, RfsdSendSyncCompletion, &Event, TRUE, TRUE, TRUE);
        (VOID) IoCallDriver(Device, Irp);
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = Irp->IoStatus.Status;
        if (Part) {
            Irp->MdlAddress = NULL;
            MmUnlockPages(Reserve->Mdl);
        }
        Done += Part;
    } while (NT_SUCCESS(Status) && Done < Length);

    KeSetEvent(&Reserve->Free, IO_NO_INCREMENT, FALSE);
    return Status;
}

/*
 * Sends a request to the disk and waits for it.  Not with IoBuildSynchronousFsdRequest: that one ends by a kernel APC,
 * which Windows holds back while it reads a file ahead or answers a page fault, and the wait would never end.
 */
static NTSTATUS
RfsdSendSync (
    IN PRFSD_VCB    Vcb,
    IN ULONG        MajorFunction,
    IN OUT PVOID    Buffer,
    IN ULONG        Length,
    IN ULONGLONG    Offset,
    IN BOOLEAN      Override)
{
    KEVENT          Event;
    LARGE_INTEGER   Position;
    NTSTATUS        Status;
    PIRP            Irp;
    PMDL            Mdl;

    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    Position.QuadPart = (LONGLONG) Offset;

    Irp = EtudeReserve && Vcb->Reserve ? NULL : IoBuildAsynchronousFsdRequest(MajorFunction, Vcb->TargetDeviceObject, Buffer, Length, &Position, NULL);
    if (!Irp) {
        return RfsdSendFromReserve(Vcb, MajorFunction, Buffer, Length, Offset, Override);
    }
    if (Override) {
        SetFlag(IoGetNextIrpStackLocation(Irp)->Flags, SL_OVERRIDE_VERIFY_VOLUME);
    }
    IoSetCompletionRoutine(Irp, RfsdSendSyncCompletion, &Event, TRUE, TRUE, TRUE);

    // The event is on this stack: only a wait in kernel mode keeps it in memory
    (VOID) IoCallDriver(Vcb->TargetDeviceObject, Irp);
    KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
    Status = Irp->IoStatus.Status;

    if (FlagOn(Irp->Flags, IRP_BUFFERED_IO) && Irp->AssociatedIrp.SystemBuffer) {
        if (MajorFunction == IRP_MJ_READ && NT_SUCCESS(Status)) {
            RtlCopyMemory(Buffer, Irp->AssociatedIrp.SystemBuffer, min(Length, Irp->IoStatus.Information));
        }
        if (FlagOn(Irp->Flags, IRP_DEALLOCATE_BUFFER)) {
            ExFreePool(Irp->AssociatedIrp.SystemBuffer);
        }
    }
    while ((Mdl = Irp->MdlAddress) != NULL) {
        Irp->MdlAddress = Mdl->Next;
        MmUnlockPages(Mdl);
        IoFreeMdl(Mdl);
    }
    IoFreeIrp(Irp);
    return Status;
}

NTSTATUS
RfsdReadSync(
    IN PRFSD_VCB        Vcb,
    IN ULONGLONG        Offset,
    IN ULONG            Length,
    OUT PVOID           Buffer,
    BOOLEAN             bVerify
    )
{
    PAGED_CODE();

    ASSERT(Vcb != NULL);
    ASSERT(Vcb->TargetDeviceObject != NULL);
    ASSERT(Buffer != NULL);

    return RfsdSendSync(Vcb, IRP_MJ_READ, Buffer, Length, Offset, bVerify);
}

NTSTATUS
RfsdReadDisk(
         IN PRFSD_VCB   Vcb,
         IN ULONGLONG   Offset,			// Byte offset (relative to disk) to read from (need not be sector-aligned!)
         IN ULONG       Size,
         IN OUT	PVOID   Buffer,			
         IN BOOLEAN     bVerify )		// True if the volume should be verified before reading
{
    NTSTATUS    Status;
    PUCHAR      Buf;
    ULONG       Length;
    ULONGLONG   Lba;

    PAGED_CODE();

	// Align the offset and length to the sector boundaries
    Lba = Offset & (~((ULONGLONG)SECTOR_SIZE - 1));
    Length = (ULONG)(Size + Offset + SECTOR_SIZE - 1 - Lba) &
             (~((ULONG)SECTOR_SIZE - 1));

	// Allocate a temporary buffer to read the sector-aligned data into
    Buf = ExAllocatePoolWithTag(PagedPool, Length, RFSD_POOL_TAG);
    if (!Buf) {
        RfsdPrint((DBG_ERROR, "RfsdReadDisk: no enough memory.\n"));
        Status = STATUS_INSUFFICIENT_RESOURCES;

        goto errorout;
    }

	// Read the data
    Status = RfsdReadSync(  Vcb, 
                            Lba,
                            Length,
                            Buf,
                            bVerify );

    if (!NT_SUCCESS(Status)) {
        RfsdPrint((DBG_ERROR, "RfsdReadDisk: Read Block Device error.\n"));

        goto errorout;
    }

	// Copy the requested data into the user's buffer
    RtlCopyMemory(Buffer, &Buf[Offset - Lba], Size);

errorout:

    if (Buf)
        ExFreePool(Buf);

    return Status;
}

#if RFSD_JOURNAL_WRITE

/* A commit that has begun must end, and the end of a volume cannot wait: one request at a time needs no new memory. */
NTSTATUS
RfsdPrepareReserve (IN PRFSD_VCB Vcb)
{
    PRFSD_RESERVE Reserve;

    PAGED_CODE();

    if (Vcb->Reserve) {
        return STATUS_SUCCESS;
    }
    Reserve = ExAllocatePoolWithTag(NonPagedPool, sizeof(RFSD_RESERVE), RFSD_POOL_TAG);
    if (!Reserve) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    KeInitializeEvent(&Reserve->Free, SynchronizationEvent, TRUE);
    Reserve->Irp = IoAllocateIrp(Vcb->TargetDeviceObject->StackSize, FALSE);
    Reserve->Mdl = IoAllocateMdl(NULL, RESERVE_LENGTH + PAGE_SIZE, FALSE, FALSE, NULL);
    Vcb->Reserve = Reserve; EtudeReserve = (LONG) EtudeOption(L"Reserve"); if (EtudeReserve) EtudeDit("reserve", 1, 0);
    if (!Reserve->Irp || !Reserve->Mdl) {
        RfsdFreeReserve(Vcb);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    return STATUS_SUCCESS;
}

/* Nobody reads or writes this volume any more. */
VOID
RfsdFreeReserve (IN PRFSD_VCB Vcb)
{
    PRFSD_RESERVE Reserve = Vcb->Reserve;

    PAGED_CODE();

    if (Reserve) {
        Vcb->Reserve = NULL;
        if (Reserve->Irp) {
            IoFreeIrp(Reserve->Irp);
        }
        if (Reserve->Mdl) {
            IoFreeMdl(Reserve->Mdl);
        }
        ExFreePool(Reserve);
    }
}

#define MEDIA_DELAY     2500000     // A quarter of a second: nobody changes a card faster

/*
 * How many times the reader has seen its card change.  The next write would go to the new one before Windows
 * asks what it is.  Another disk than a card is asked nothing, and the answer is kept for a short while.
 */
NTSTATUS
RfsdAskMedia (IN PRFSD_VCB Vcb, OUT PULONG ChangeCount)
{
    LONGLONG            Now = (LONGLONG) KeQueryInterruptTime();
    KEVENT              Event;
    PIO_STACK_LOCATION  Stack;
    PRFSD_RESERVE       Reserve = NULL;
    PULONG              Count;
    NTSTATUS            Status;
    PIRP                Irp;

    *ChangeCount = Vcb->ChangeCount;
    if (!IsFlagOn(Vcb->Flags, VCB_REMOVABLE_MEDIA) || Now - ReadNoFence64(&Vcb->MediaAsked) < MEDIA_DELAY) {
        return STATUS_SUCCESS;
    }
    Count = EtudeReserve ? NULL : ExAllocatePoolWithTag(NonPagedPool, sizeof(ULONG), RFSD_POOL_TAG);
    Irp = IoAllocateIrp(Vcb->TargetDeviceObject->StackSize, FALSE);
    if (!Count || !Irp) {
        if (Count) ExFreePool(Count);
        if (Irp) IoFreeIrp(Irp);
        Reserve = Vcb->Reserve;
        if (!Reserve) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        KeWaitForSingleObject(&Reserve->Free, Executive, KernelMode, FALSE, NULL);
        Irp = Reserve->Irp;
        IoReuseIrp(Irp, STATUS_SUCCESS);
        Count = &Reserve->Count;
    }

    // Not with IoBuildDeviceIoControlRequest: see RfsdSendSync
    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    Irp->AssociatedIrp.SystemBuffer = Count;
    Irp->Tail.Overlay.Thread = PsGetCurrentThread();
    Stack = IoGetNextIrpStackLocation(Irp);
    Stack->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    Stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_DISK_CHECK_VERIFY;
    Stack->Parameters.DeviceIoControl.OutputBufferLength = sizeof(ULONG);
    IoSetCompletionRoutine(Irp, RfsdSendSyncCompletion, &Event, TRUE, TRUE, TRUE);
    (VOID) IoCallDriver(Vcb->TargetDeviceObject, Irp);
    KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
    Status = Irp->IoStatus.Status;
    if (NT_SUCCESS(Status)) {
        if (Irp->IoStatus.Information >= sizeof(ULONG)) {
            *ChangeCount = *Count;
        }
        if (*ChangeCount == Vcb->ChangeCount) {
            WriteNoFence64(&Vcb->MediaAsked, Now);      // Otherwise whoever asks next must know it too
        }
    }
    if (Reserve) {
        KeSetEvent(&Reserve->Free, IO_NO_INCREMENT, FALSE);
    } else {
        IoFreeIrp(Irp);
        ExFreePool(Count);
    }
    return Status;
}

/*
 * Another card may have taken the place of this one: nothing that is there is ours, until Windows has checked.
 * Any other failure: no card, and the next one can come before the request that the caller was about to send.
 */
NTSTATUS
RfsdCheckMedia (IN PRFSD_VCB Vcb)
{
    ULONG       ChangeCount;
    NTSTATUS    Status = RfsdAskMedia(Vcb, &ChangeCount);

    if (Status == STATUS_VERIFY_REQUIRED) {
        Status = RfsdAskMedia(Vcb, &ChangeCount);       // The reader says it once, then answers
    }
    return NT_SUCCESS(Status) && ChangeCount != Vcb->ChangeCount ? STATUS_WRONG_VOLUME : Status;
}

/* Writes whole sectors, and drops them from the cache that the reads go through. */
NTSTATUS
RfsdWriteDisk (
         IN PRFSD_VCB   Vcb,
         IN ULONGLONG   Offset,
         IN ULONG       Size,
         IN PVOID       Buffer)
{
    LARGE_INTEGER   Position;
    PVOID           Copy = NULL;
    NTSTATUS        Status;

    PAGED_CODE();

    ASSERT(Offset % SECTOR_SIZE == 0 && Size % SECTOR_SIZE == 0);

    // The buffer of a program can start anywhere, and a disk refuses an odd address.  Memory
    // from the pool, as for the journal, never needs the copy.
    if ((ULONG_PTR) Buffer & (Vcb->TargetDeviceObject->AlignmentRequirement | (MEMORY_ALLOCATION_ALIGNMENT - 1))) {
        Copy = ExAllocatePoolWithTag(PagedPool, max(Size, PAGE_SIZE), RFSD_POOL_TAG);   // Starts a page
        if (!Copy) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RtlCopyMemory(Copy, Buffer, Size);
    }

    Status = RfsdSendSync(Vcb, IRP_MJ_WRITE, Copy ? Copy : Buffer, Size, Offset, FALSE);
    if (Copy) {
        ExFreePool(Copy);
    }

    Position.QuadPart = (LONGLONG) Offset;
    if (!CcPurgeCacheSection(&Vcb->SectionObject, &Position, Size, FALSE) && NT_SUCCESS(Status)) {
        Status = STATUS_UNSUCCESSFUL;       // Old data would still be read
    }
    return Status;
}

/* Returns once everything written so far is on the disk, and not only in its cache. */
NTSTATUS
RfsdFlushDisk (IN PRFSD_VCB Vcb)
{
    PAGED_CODE();

    return RfsdSendSync(Vcb, IRP_MJ_FLUSH_BUFFERS, NULL, 0, 0, FALSE);
}

// Windows refuses the request (error 87) when the ranges do not start on a multiple of their alignment
#define RFSD_TRIM_RANGES    ALIGN_UP_BY(sizeof(DEVICE_MANAGE_DATA_SET_ATTRIBUTES), __alignof(DEVICE_DATA_SET_RANGE))

/* Tells the disk that nothing is in these blocks any more.  What they contain is then lost. */
NTSTATUS
RfsdTrimDisk (IN PRFSD_VCB Vcb, IN PRFSD_RUN Runs, IN ULONG Count)
{
    PDEVICE_MANAGE_DATA_SET_ATTRIBUTES  Request;
    PDEVICE_DATA_SET_RANGE              Range;
    ULONG                               Size, i;
    NTSTATUS                            Status;

    PAGED_CODE();

    Size = (ULONG) RFSD_TRIM_RANGES + Count * sizeof(*Range);
    Request = ExAllocatePoolWithTag(NonPagedPool, Size, RFSD_POOL_TAG);
    if (!Request) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(Request, Size);
    Request->Size = sizeof(*Request);
    Request->Action = DeviceDsmAction_Trim;
    Request->DataSetRangesOffset = (ULONG) RFSD_TRIM_RANGES;
    Request->DataSetRangesLength = Count * sizeof(*Range);

    Range = (PDEVICE_DATA_SET_RANGE) ((PUCHAR) Request + RFSD_TRIM_RANGES);
    for (i = 0; i < Count; i++) {
        Range[i].StartingOffset = (LONGLONG) Runs[i].Block * Vcb->BlockSize;
        Range[i].LengthInBytes = (ULONGLONG) Runs[i].Count * Vcb->BlockSize;
    }
    Status = RfsdDiskIoControl(Vcb->TargetDeviceObject, IOCTL_STORAGE_MANAGE_DATA_SET_ATTRIBUTES, Request, Size, NULL, NULL);
    ExFreePool(Request);
    return Status;
}

#endif // RFSD_JOURNAL_WRITE

NTSTATUS 
RfsdDiskIoControl (
           IN PDEVICE_OBJECT   DeviceObject,
           IN ULONG            IoctlCode,
           IN PVOID            InputBuffer,
           IN ULONG            InputBufferSize,
           IN OUT PVOID        OutputBuffer,
           IN OUT PULONG       OutputBufferSize)
{
    ULONG           OutBufferSize = 0;
    KEVENT          Event;
    PIRP            Irp;
    IO_STATUS_BLOCK IoStatus;
    NTSTATUS        Status;

    PAGED_CODE();

    ASSERT(DeviceObject != NULL);
    
    if (OutputBufferSize)
    {
        OutBufferSize = *OutputBufferSize;
    }
    
    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    
    Irp = IoBuildDeviceIoControlRequest(
        IoctlCode,
        DeviceObject,
        InputBuffer,
        InputBufferSize,
        OutputBuffer,
        OutBufferSize,
        FALSE,
        &Event,
        &IoStatus
        );
    
    if (Irp == NULL) {
        RfsdPrint((DBG_ERROR, "RfsdDiskIoControl: Building IRQ error!\n"));
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    
    Status = IoCallDriver(DeviceObject, Irp);
    
    if (Status == STATUS_PENDING)  {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = IoStatus.Status;
    }
    
    if (OutputBufferSize) {
        *OutputBufferSize = (ULONG) IoStatus.Information;
    }
    
    return Status;
}

/* A question to the disk failed: TRUE, after a short wait, when it was only for lack of memory.  One second at most. */
BOOLEAN
RfsdAskAgain (IN NTSTATUS Status, IN OUT PULONG Try)
{
    LARGE_INTEGER Delay;

    PAGED_CODE();

    if (!RfsdIsMemoryShort(Status) || ++*Try > RFSD_ASK_TRIES) {
        return FALSE;
    }
    Delay.QuadPart = -50 * 1000 * 10;
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    return TRUE;
}

/*
 * The same for what Windows does not ask twice: pages that its cache writes, a file that closes.  It can
 * forget a page that was refused, although the program was told that it is written.  Five seconds at most.
 */
BOOLEAN
RfsdTryPagesAgain (IN NTSTATUS Status, IN OUT PULONG Try)
{
    LARGE_INTEGER Delay;

    PAGED_CODE();

    if (!RfsdIsMemoryShort(Status) || ++*Try > RFSD_PAGE_TRIES) {
        return FALSE;
    }
    Delay.QuadPart = -10 * 1000 * 10;
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    return TRUE;
}

/* For a question whose lack of answer must not be taken for a "no". */
NTSTATUS
RfsdAskDisk (
    IN PDEVICE_OBJECT   DeviceObject,
    IN ULONG            IoctlCode,
    OUT PVOID           Answer OPTIONAL,
    IN OUT PULONG       Size OPTIONAL
    )
{
    ULONG       Room = Size ? *Size : 0, Try = 0;
    NTSTATUS    Status;

    PAGED_CODE();

    do {
        if (Size) {
            *Size = Room;
        }
        Status = RfsdDiskIoControl(DeviceObject, IoctlCode, NULL, 0, Answer, Size);
    } while (RfsdAskAgain(Status, &Try));
    return Status;
}

NTSTATUS
RfsdMediaEjectControlCompletion (
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PVOID Contxt
    )
{
    PKEVENT Event = (PKEVENT)Contxt;

    KeSetEvent( Event, 0, FALSE );

    UNREFERENCED_PARAMETER( DeviceObject );

    return STATUS_SUCCESS;
}

__drv_mustHoldCriticalRegion
VOID
RfsdMediaEjectControl (
    IN PRFSD_IRP_CONTEXT IrpContext,
    IN PRFSD_VCB Vcb,
    IN BOOLEAN bPrevent
    )
{
    PIRP                    Irp;
    KEVENT                  Event;
    NTSTATUS                Status;
    PREVENT_MEDIA_REMOVAL   Prevent;
    IO_STATUS_BLOCK         IoStatus;

    PAGED_CODE();

    ExAcquireResourceExclusiveLite(
            &Vcb->MainResource,
            TRUE            );

    if (bPrevent != IsFlagOn(Vcb->Flags, VCB_REMOVAL_PREVENTED)) {
        if (bPrevent) {
            SetFlag(Vcb->Flags, VCB_REMOVAL_PREVENTED);
        } else {
            ClearFlag(Vcb->Flags, VCB_REMOVAL_PREVENTED);
        }
    }

    ExReleaseResourceForThreadLite(
            &Vcb->MainResource,
            ExGetCurrentResourceThread());

    Prevent.PreventMediaRemoval = bPrevent;

    KeInitializeEvent( &Event, NotificationEvent, FALSE );

    Irp = IoBuildDeviceIoControlRequest( IOCTL_DISK_MEDIA_REMOVAL,
                                         Vcb->TargetDeviceObject,
                                         &Prevent,
                                         sizeof(PREVENT_MEDIA_REMOVAL),
                                         NULL,
                                         0,
                                         FALSE,
                                         NULL,
                                         &IoStatus );

    if (Irp != NULL) {
        IoSetCompletionRoutine( Irp,
                                RfsdMediaEjectControlCompletion,
                                &Event,
                                TRUE,
                                TRUE,
                                TRUE );

        Status = IoCallDriver(Vcb->TargetDeviceObject, Irp);

        if (Status == STATUS_PENDING) {
            Status = KeWaitForSingleObject( &Event,
                                            Executive,
                                            KernelMode,
                                            FALSE,
                                            NULL );
        }
    }
}

NTSTATUS
RfsdDiskShutDown(PRFSD_VCB Vcb)
{
    PIRP                Irp;
    KEVENT              Event;
    NTSTATUS            Status;
    IO_STATUS_BLOCK     IoStatus;

    PAGED_CODE();

    KeInitializeEvent(&Event, NotificationEvent, FALSE);

    Irp = IoBuildSynchronousFsdRequest(IRP_MJ_SHUTDOWN,
                                       Vcb->TargetDeviceObject,
                                       NULL,
                                       0,
                                       NULL,
                                       &Event,
                                       &IoStatus);

    if (Irp) {
        Status = IoCallDriver(Vcb->TargetDeviceObject, Irp);

        if (Status == STATUS_PENDING) {
            KeWaitForSingleObject(&Event,
                                  Executive,
                                  KernelMode,
                                  FALSE,
                                  NULL);

            Status = IoStatus.Status;
        }
    } else  {
        Status = IoStatus.Status;
    }

    return Status;
}
