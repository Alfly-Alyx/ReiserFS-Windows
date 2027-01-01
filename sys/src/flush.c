/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             flush.c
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

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdFlushFile)
#pragma alloc_text(PAGE, RfsdFlushFileAnd)
#pragma alloc_text(PAGE, RfsdFlushInList)
#pragma alloc_text(PAGE, RfsdFlushFiles)
#pragma alloc_text(PAGE, RfsdFlushVolume)
#pragma alloc_text(PAGE, RfsdFlush)
#endif

#ifdef _PREFAST_
IO_COMPLETION_ROUTINE RfsdFlushCompletionRoutine;
#endif // _PREFAST_

NTSTATUS
RfsdFlushCompletionRoutine (
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PVOID Contxt  )

{
    if (Irp->PendingReturned)
        IoMarkIrpPending( Irp );


    if (Irp->IoStatus.Status == STATUS_INVALID_DEVICE_REQUEST)
        Irp->IoStatus.Status = STATUS_SUCCESS;

    return STATUS_SUCCESS;
}

/*
 * One file of Vcb->FcbList, for a caller that goes through all of them; Next is the one after it.
 * The flush can close the last file object of a closed file, in this very thread, which already
 * has the resources that the close asks for: without a reference the Fcb would be freed under us.
 * The caller holds Vcb->MainResource; if it is only shared, that close waits in a queue.
 */
__drv_mustHoldCriticalRegion
NTSTATUS
RfsdFlushInList (IN PRFSD_VCB Vcb, IN PRFSD_FCB Fcb, IN BOOLEAN Tell, OUT PLIST_ENTRY *Next)
{
    BOOLEAN     Used = Fcb->ReferenceCount != 0;
    NTSTATUS    Status;

    PAGED_CODE();

    InterlockedIncrement((LONG *) &Fcb->ReferenceCount);
    ExAcquireResourceExclusiveLite(&Fcb->MainResource, TRUE);
    Status = RfsdFlushFileAnd(Fcb, Tell && Fcb->OpenHandleCount == 0);      // Otherwise a program can still ask for it
#if RFSD_JOURNAL_WRITE
    if (Tell && !NT_SUCCESS(Status) && !IsFlagOn(Fcb->Flags, FCB_FILE_DELETED)) {
        RfsdTellLoss(Vcb, Fcb);         // Many callers have nobody to tell
        Vcb->Unwritten = TRUE;          // For RfsdFlush, if the volume becomes read-only
    }
#endif
    ExReleaseResourceLite(&Fcb->MainResource);

    *Next = Fcb->Next.Flink;
    if (InterlockedDecrement((LONG *) &Fcb->ReferenceCount) == 0 && Used &&
        ExIsResourceAcquiredExclusiveLite(&Vcb->MainResource)) {
        RemoveEntryList(&Fcb->Next);
        RfsdFreeFcb(Fcb);
    }
    return Status;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdFlushFiles (IN PRFSD_VCB Vcb, BOOLEAN bShutDown)
{
    NTSTATUS        Status = STATUS_SUCCESS, FileStatus;
    PRFSD_FCB       Fcb;
    PLIST_ENTRY     ListEntry;

    PAGED_CODE();

    if (IsFlagOn(Vcb->Flags, VCB_READ_ONLY) ||
        IsFlagOn(Vcb->Flags, VCB_WRITE_PROTECTED)) {
        return STATUS_SUCCESS;
    }

    RfsdPrint((DBG_INFO, "Flushing Files ...\n"));

    // Flush all Fcbs in Vcb list queue.
    {
        for (ListEntry = Vcb->FcbList.Flink;
             ListEntry != &Vcb->FcbList; ) {

            Fcb = CONTAINING_RECORD(ListEntry, RFSD_FCB, Next);

            FileStatus = RfsdFlushInList(Vcb, Fcb, TRUE, &ListEntry);
            if (NT_SUCCESS(Status)) {
                Status = FileStatus;            // The first failure, after trying them all
            }
        }
    }

    return Status;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdFlushVolume (IN PRFSD_VCB Vcb, BOOLEAN bShutDown)
{
    IO_STATUS_BLOCK    IoStatus;

    PAGED_CODE();

    if (IsFlagOn(Vcb->Flags, VCB_READ_ONLY) ||
        IsFlagOn(Vcb->Flags, VCB_WRITE_PROTECTED)) {
        return STATUS_SUCCESS;
    }

    RfsdPrint((DBG_INFO, "RfsdFlushVolume: Flushing Vcb ...\n"));

    ExAcquireSharedStarveExclusive(&Vcb->PagingIoResource, TRUE);
    ExReleaseResourceLite(&Vcb->PagingIoResource);

    CcFlushCache(&(Vcb->SectionObject), NULL, 0, &IoStatus);

#if RFSD_JOURNAL_WRITE
    {
        NTSTATUS Status = RfsdSyncPlaces(Vcb);         // Whoever flushes the volume may read the disk itself

        if (!NT_SUCCESS(Status)) {
            return Status;
        }
    }
#endif

    return IoStatus.Status;
}

NTSTATUS
RfsdFlushFile (IN PRFSD_FCB Fcb)
{
    PAGED_CODE();

    return RfsdFlushFileAnd(Fcb, TRUE);
}

/* Without Tell, the pages that were refused are still to be told by the next flush. */
NTSTATUS
RfsdFlushFileAnd (IN PRFSD_FCB Fcb, IN BOOLEAN Tell)
{
    IO_STATUS_BLOCK    IoStatus;

    PAGED_CODE();

    ASSERT(Fcb != NULL);
        
    ASSERT((Fcb->Identifier.Type == RFSDFCB) &&
        (Fcb->Identifier.Size == sizeof(RFSD_FCB)));

    if (IsDirectory(Fcb))
        return STATUS_SUCCESS;

    RfsdPrint((DBG_INFO, "RfsdFlushFile: Flushing File Key=%x,%xh %S ...\n", 
		Fcb->RfsdMcb->Key.k_dir_id, Fcb->RfsdMcb->Key.k_objectid, Fcb->RfsdMcb->ShortName.Buffer));
/*
    {
        ULONG ResShCnt, ResExCnt; 
        ResShCnt = ExIsResourceAcquiredSharedLite(&Fcb->PagingIoResource);
        ResExCnt = ExIsResourceAcquiredExclusiveLite(&Fcb->PagingIoResource);

        RfsdPrint((DBG_INFO, "RfsdFlushFile: PagingIoRes: %xh:%xh\n", ResShCnt, ResExCnt));
    }
*/
    CcFlushCache(&(Fcb->SectionObject), NULL, 0, &IoStatus);

    ClearFlag(Fcb->Flags, FCB_FILE_MODIFIED);

#if RFSD_JOURNAL_WRITE
    {
        NTSTATUS Lost = Tell ? RfsdTakeLoss(Fcb) : Fcb->PagesLost;

        // The cache may have forgotten the page, and then it says that all is well
        if (NT_SUCCESS(IoStatus.Status) && !NT_SUCCESS(Lost) && !IsFlagOn(Fcb->Flags, FCB_FILE_DELETED)) {
            IoStatus.Status = Lost;
        }
    }
    if (NT_SUCCESS(IoStatus.Status) && IsFlagOn(Fcb->Flags, FCB_AHEAD)) {
        ULONG Try = 0;

        do {
            IoStatus.Status = RfsdSettleFile(Fcb);      // The last close may be next, and the size would be lost
        } while (RfsdTryPagesAgain(IoStatus.Status, &Try));
    }
#endif

    return IoStatus.Status;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdFlush (IN PRFSD_IRP_CONTEXT IrpContext)
{
    NTSTATUS                Status;

    PIRP                    Irp;
    PIO_STACK_LOCATION      IrpSp;

    PRFSD_VCB               Vcb = 0;
    PRFSD_FCBVCB            FcbOrVcb = 0;
    PFILE_OBJECT            FileObject;

    PDEVICE_OBJECT          DeviceObject;

    BOOLEAN                 MainResourceAcquired = FALSE;

    PAGED_CODE();

    __try {

        ASSERT(IrpContext);
    
        ASSERT((IrpContext->Identifier.Type == RFSDICX) &&
            (IrpContext->Identifier.Size == sizeof(RFSD_IRP_CONTEXT)));

        DeviceObject = IrpContext->DeviceObject;
        
        //
        // This request is not allowed on the main device object
        //
        if (DeviceObject == RfsdGlobal->DeviceObject) {
            Status = STATUS_INVALID_DEVICE_REQUEST;
            __leave;
        }
        
        Vcb = (PRFSD_VCB) DeviceObject->DeviceExtension;
       
        ASSERT(Vcb != NULL);

        ASSERT((Vcb->Identifier.Type == RFSDVCB) &&
            (Vcb->Identifier.Size == sizeof(RFSD_VCB)));

        ASSERT(IsMounted(Vcb));

        if ( IsFlagOn(Vcb->Flags, VCB_READ_ONLY) ||
             IsFlagOn(Vcb->Flags, VCB_WRITE_PROTECTED)) {
            // After a failure, what was written before is not all on the disk
            Status = Vcb->GroupFailed || Vcb->Unwritten ? STATUS_IO_DEVICE_ERROR : STATUS_SUCCESS;
            __leave;
        }

        Irp = IrpContext->Irp;
    
        IrpSp = IoGetCurrentIrpStackLocation(Irp);

        FileObject = IrpContext->FileObject;
        
        FcbOrVcb = (PRFSD_FCBVCB) FileObject->FsContext;
        
        ASSERT(FcbOrVcb != NULL);

#pragma prefast( suppress: 28137, "by design" )
        if (!ExAcquireResourceExclusiveLite(
                &FcbOrVcb->MainResource,
                IrpContext->IsSynchronous )) {
            Status = STATUS_PENDING;
            __leave;
        }
            
        MainResourceAcquired = TRUE;

        if (FcbOrVcb->Identifier.Type == RFSDVCB) {

            Status = RfsdFlushFiles((PRFSD_VCB)(FcbOrVcb), FALSE);

#if !RFSD_JOURNAL_WRITE
            if (NT_SUCCESS(Status)) {
                __leave;
            }
#endif

            {
                NTSTATUS VolumeStatus = RfsdFlushVolume((PRFSD_VCB)(FcbOrVcb), FALSE);

                if (NT_SUCCESS(Status)) {
                    Status = VolumeStatus;
                }
            }

            if (NT_SUCCESS(Status) && IsFlagOn(Vcb->StreamObj->Flags, FO_FILE_MODIFIED)) {
                ClearFlag(Vcb->StreamObj->Flags, FO_FILE_MODIFIED);
            }

        } else if (FcbOrVcb->Identifier.Type == RFSDFCB) {

            Status = RfsdFlushFile((PRFSD_FCB)(FcbOrVcb));

#if RFSD_JOURNAL_WRITE
            {
                NTSTATUS SyncStatus = RfsdSyncChanges(Vcb);

                if (NT_SUCCESS(Status)) {
                    Status = SyncStatus;
                }
            }
#endif

            if (NT_SUCCESS(Status) && IsFlagOn(FileObject->Flags, FO_FILE_MODIFIED)) {
                ClearFlag(FileObject->Flags, FO_FILE_MODIFIED);
            }
        }

#if RFSD_JOURNAL_WRITE
        // While this waited for the lock, the disk may have gone with what had to be written
        if (NT_SUCCESS(Status) && IsFlagOn(Vcb->Flags, VCB_READ_ONLY) && (Vcb->GroupFailed || Vcb->Unwritten)) {
            Status = STATUS_IO_DEVICE_ERROR;
        }
#endif

    } __finally {

        if (MainResourceAcquired) {
            ExReleaseResourceForThreadLite(
                &FcbOrVcb->MainResource,
                ExGetCurrentResourceThread() );
        }

        if (!IrpContext->ExceptionInProgress) {

            // RfsdSyncChanges has already flushed the physical media
            if (!RFSD_JOURNAL_WRITE && Status != STATUS_PENDING && !IsFlagOn(Vcb->Flags, VCB_READ_ONLY)) {

                // Call the disk driver to flush the physial media.
                NTSTATUS DriverStatus;
                PIO_STACK_LOCATION IrpSp;
                PIO_STACK_LOCATION NextIrpSp;

                IrpSp = IoGetCurrentIrpStackLocation(IrpContext->Irp);
                NextIrpSp = IoGetNextIrpStackLocation(IrpContext->Irp);

                *NextIrpSp = *IrpSp;

                IoSetCompletionRoutine( IrpContext->Irp,
                                        RfsdFlushCompletionRoutine,
                                        NULL,
                                        TRUE,
                                        TRUE,
                                        TRUE );

                DriverStatus = IoCallDriver(Vcb->TargetDeviceObject, IrpContext->Irp);

                Status = (DriverStatus == STATUS_INVALID_DEVICE_REQUEST) ?
                         Status : DriverStatus;

                IrpContext->Irp = Irp = NULL;
            }

            if (Status == STATUS_PENDING && IrpContext->Irp) {
                RfsdQueueRequest(IrpContext);
            } else {
                RfsdCompleteIrpContext(IrpContext, Status);
            }
        }
    }

    return Status;
}
