/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             dispatch.c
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
#pragma alloc_text(PAGE, RfsdQueueRequest)
#pragma alloc_text(PAGE, RfsdDeQueueRequest)
#pragma alloc_text(PAGE, RfsdDispatchRequest)
#pragma alloc_text(PAGE, RfsdFailDismounted)
#if RFSD_JOURNAL_WRITE
#pragma alloc_text(PAGE, RfsdIsAnotherVolume)
#endif
#pragma alloc_text(PAGE, RfsdBuildRequest)
#endif

NTSTATUS
RfsdQueueRequest (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PAGED_CODE();

    ASSERT(IrpContext);
    
    ASSERT((IrpContext->Identifier.Type == RFSDICX) &&
        (IrpContext->Identifier.Size == sizeof(RFSD_IRP_CONTEXT)));
    
    // IsSynchronous means we can block (so we don't requeue it)
    IrpContext->IsSynchronous = TRUE;

    SetFlag(IrpContext->Flags, IRP_CONTEXT_FLAG_REQUEUED);
    
    IoMarkIrpPending(IrpContext->Irp);
    
    ExInitializeWorkItem(
        &IrpContext->WorkQueueItem,
        RfsdDeQueueRequest,
        IrpContext );
    
    ExQueueWorkItem(&IrpContext->WorkQueueItem, CriticalWorkQueue);
    
    return STATUS_PENDING;
}

VOID
RfsdDeQueueRequest (IN PVOID Context)
{
    PRFSD_IRP_CONTEXT IrpContext;

    PAGED_CODE();

    IrpContext = (PRFSD_IRP_CONTEXT) Context;

    ASSERT(IrpContext);

    ASSERT((IrpContext->Identifier.Type == RFSDICX) &&
           (IrpContext->Identifier.Size == sizeof(RFSD_IRP_CONTEXT)));

    __try {

        __try {

            FsRtlEnterFileSystem();

            if (!IrpContext->IsTopLevel) {

                IoSetTopLevelIrp((PIRP) FSRTL_FSP_TOP_LEVEL_IRP);
            }

            RfsdDispatchRequest(IrpContext);

        } __except (RfsdExceptionFilter(IrpContext, GetExceptionInformation())) {

            RfsdExceptionHandler(IrpContext);
        }

    } __finally {

        IoSetTopLevelIrp(NULL);

        FsRtlExitFileSystem();
    }
}

__drv_mustHoldCriticalRegion
static NTSTATUS
RfsdFailDismounted (IN PRFSD_IRP_CONTEXT IrpContext, IN PRFSD_VCB Vcb, IN NTSTATUS Status)
{
    BOOLEAN bFree = FALSE;

    PAGED_CODE();

    //
    // This open may have been the last thing keeping the Vcb alive.
    //

    if (IrpContext->MajorFunction == IRP_MJ_CREATE) {

        ExAcquireResourceExclusiveLite(
            &RfsdGlobal->Resource, TRUE );

        bFree = RfsdDetachVcb(Vcb, 1);

        ExReleaseResourceForThreadLite(
            &RfsdGlobal->Resource,
            ExGetCurrentResourceThread() );
    }

    RfsdCompleteIrpContext(IrpContext, Status);

    if (bFree) {
        RfsdFreeVcb(Vcb);
    }

    return Status;
}

#if RFSD_JOURNAL_WRITE
/*
 * The card can have been replaced while nothing was read: the names in memory would be shown as those of the new one.
 * TRUE: the volume is no longer this one, and Windows must send the request to the new one.  The caller holds nothing.
 */
__drv_mustHoldCriticalRegion
static BOOLEAN
RfsdIsAnotherVolume (IN PRFSD_IRP_CONTEXT IrpContext, IN PRFSD_VCB Vcb)
{
    PDEVICE_OBJECT Device = Vcb->Vpb->RealDevice;

    PAGED_CODE();

    if (!IsMounted(Vcb) || FlagOn(Vcb->Flags, VCB_VOLUME_LOCKED | VCB_DISMOUNT_PENDING) || !RfsdIsMediaReplaced(Vcb)) {
        return FALSE;
    }
#pragma prefast( suppress: 28175, "allowed in file system drivers" )
    if (Device->Vpb == Vcb->Vpb) {
        SetFlag(Vcb->TargetDeviceObject->Flags, DO_VERIFY_VOLUME);      // For RfsdVerifyVolume
        (VOID) IoVerifyVolume(Device, FALSE);
    }
#pragma prefast( suppress: 28175, "allowed in file system drivers" )
    return IsFlagOn(Vcb->Flags, VCB_DISMOUNT_PENDING) && Device->Vpb != Vcb->Vpb &&
           IoGetCurrentIrpStackLocation(IrpContext->Irp)->FileObject->RelatedFileObject == NULL;
}
#endif

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdDispatchRequest (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PRFSD_VCB Vcb;

    PAGED_CODE();

    ASSERT(IrpContext);
    
    ASSERT((IrpContext->Identifier.Type == RFSDICX) &&
        (IrpContext->Identifier.Size == sizeof(RFSD_IRP_CONTEXT)));

    //
    // Handles opened before a dismount can only be cleaned up and closed.
    // RfsdRead and RfsdWrite make their own check.
    //

    if (IrpContext->DeviceObject != RfsdGlobal->DeviceObject) {

        Vcb = (PRFSD_VCB) IrpContext->DeviceObject->DeviceExtension;

#if RFSD_JOURNAL_WRITE
        if (IrpContext->MajorFunction == IRP_MJ_CREATE && RfsdIsAnotherVolume(IrpContext, Vcb)) {
            IrpContext->Irp->IoStatus.Information = IO_REMOUNT;
            return RfsdFailDismounted(IrpContext, Vcb, STATUS_REPARSE);
        }
#endif

        if (IsFlagOn(Vcb->Flags, VCB_DISMOUNT_PENDING)) {

            switch (IrpContext->MajorFunction) {

                case IRP_MJ_CREATE:
                case IRP_MJ_FLUSH_BUFFERS:
                case IRP_MJ_QUERY_INFORMATION:
                case IRP_MJ_SET_INFORMATION:
                case IRP_MJ_QUERY_VOLUME_INFORMATION:
                case IRP_MJ_SET_VOLUME_INFORMATION:
                case IRP_MJ_DIRECTORY_CONTROL:
                case IRP_MJ_LOCK_CONTROL:
                    return RfsdFailDismounted(IrpContext, Vcb, STATUS_VOLUME_DISMOUNTED);
            }
        }
    }

    switch (IrpContext->MajorFunction) {

        case IRP_MJ_CREATE:
            return RfsdCreate(IrpContext);
        
        case IRP_MJ_CLOSE:
            return RfsdClose(IrpContext);
        
        case IRP_MJ_READ:
            return RfsdRead(IrpContext);

        case IRP_MJ_WRITE:
            return RfsdWrite(IrpContext);

        case IRP_MJ_FLUSH_BUFFERS:
            return RfsdFlush(IrpContext);

        case IRP_MJ_QUERY_INFORMATION:
            return RfsdQueryInformation(IrpContext);

        case IRP_MJ_SET_INFORMATION:
            return RfsdSetInformation(IrpContext);

        case IRP_MJ_QUERY_VOLUME_INFORMATION:
            return RfsdQueryVolumeInformation(IrpContext);

#if !RFSD_READ_ONLY
        case IRP_MJ_SET_VOLUME_INFORMATION:
            return RfsdSetVolumeInformation(IrpContext);
#endif // !RFSD_READ_ONLY

        case IRP_MJ_DIRECTORY_CONTROL:
            return RfsdDirectoryControl(IrpContext);
        
        case IRP_MJ_FILE_SYSTEM_CONTROL:
            return RfsdFileSystemControl(IrpContext);

        case IRP_MJ_DEVICE_CONTROL:
            return RfsdDeviceControl(IrpContext);
        
        case IRP_MJ_LOCK_CONTROL:
            return RfsdLockControl(IrpContext);
        
        case IRP_MJ_CLEANUP:
            return RfsdCleanup(IrpContext);

        case IRP_MJ_SHUTDOWN:
            return RfsdShutDown(IrpContext);

#if (_WIN32_WINNT >= 0x0500)
        case IRP_MJ_PNP:
            return RfsdPnp(IrpContext);
#endif //(_WIN32_WINNT >= 0x0500)        
        default:
			{
				NTSTATUS DefaultRC = STATUS_INVALID_DEVICE_REQUEST;

				RfsdPrint((DBG_ERROR, "RfsdDispatchRequest: Unexpected major function: %xh\n",
                       IrpContext->MajorFunction));

				RfsdCompleteIrpContext(IrpContext, DefaultRC);

				return DefaultRC;
			}
    }
}

NTSTATUS
RfsdBuildRequest (PDEVICE_OBJECT   DeviceObject, PIRP Irp)
{
    BOOLEAN             AtIrqlPassiveLevel = FALSE;
    BOOLEAN             IsTopLevelIrp = FALSE;
    PRFSD_IRP_CONTEXT   IrpContext = NULL;
    NTSTATUS            Status = STATUS_UNSUCCESSFUL;

    PAGED_CODE();

    // The volumes that luks.c makes are disks, not file systems
    if (DeviceObject->DeviceType == FILE_DEVICE_DISK) {
        return RfsdLuksDispatch(DeviceObject, Irp);
    }
    if (RfsdLuksControl(DeviceObject, Irp, &Status)) {
        return Status;
    }

    __try {

        __try {

#if DBG
            RfsdDbgPrintCall(DeviceObject, Irp);
#endif
            
            AtIrqlPassiveLevel = (KeGetCurrentIrql() == PASSIVE_LEVEL);
            
            if (AtIrqlPassiveLevel) {

                FsRtlEnterFileSystem();
            }
            
            if (!IoGetTopLevelIrp()) {

                IsTopLevelIrp = TRUE;
                IoSetTopLevelIrp(Irp);
            }
            
            IrpContext = RfsdAllocateIrpContext(DeviceObject, Irp);
            
            if (!IrpContext) {

                Status = STATUS_INSUFFICIENT_RESOURCES;
                Irp->IoStatus.Status = Status;

                RfsdCompleteRequest(Irp, TRUE, IO_NO_INCREMENT);

            } else {

                if ((IrpContext->MajorFunction == IRP_MJ_CREATE) &&
                    !AtIrqlPassiveLevel) {

                    DbgBreak();
                }

                Status = RfsdDispatchRequest(IrpContext);
            }
        } __except (RfsdExceptionFilter(IrpContext, GetExceptionInformation())) {

            Status = RfsdExceptionHandler(IrpContext);
        }

    } __finally  {

        if (IsTopLevelIrp) {
            IoSetTopLevelIrp(NULL);
        }
        
        if (AtIrqlPassiveLevel) {
            FsRtlExitFileSystem();
        }       
    }
    
    return Status;
}
