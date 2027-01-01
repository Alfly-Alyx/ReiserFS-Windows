/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             fsctl.c
 * PURPOSE:          
 * PROGRAMMER:       Mark Piper, Matt Wu, Bo Brantén.
 * HOMEPAGE:         
 * UPDATE HISTORY: 
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"
#include <ntstrsafe.h>

/* GLOBALS ***************************************************************/

extern PRFSD_GLOBAL RfsdGlobal;

/* DEFINITIONS *************************************************************/

NTSTATUS
RfsdIsMediaWriteProtected (
    IN PRFSD_IRP_CONTEXT  IrpContext,
    IN PDEVICE_OBJECT     TargetDevice);

static NTSTATUS
RfsdAskVolume (IN PRFSD_IRP_CONTEXT IrpContext, IN ULONG Code);

#if RFSD_JOURNAL_WRITE
static NTSTATUS
RfsdKeepInPlace (IN PRFSD_IRP_CONTEXT IrpContext);

static NTSTATUS
RfsdMoveClusters (IN PRFSD_IRP_CONTEXT IrpContext);

static NTSTATUS
RfsdTellPlaces (IN PRFSD_IRP_CONTEXT IrpContext);
#endif

#ifdef ALLOC_PRAGMA
//#pragma alloc_text(PAGE, RfsdSetVpbFlag)
//#pragma alloc_text(PAGE, RfsdClearVpbFlag)
#pragma alloc_text(PAGE, RfsdIsHandleCountZero)
#pragma alloc_text(PAGE, RfsdLockVcb)
#pragma alloc_text(PAGE, RfsdLockVolume)
#pragma alloc_text(PAGE, RfsdUnlockVcb)
#pragma alloc_text(PAGE, RfsdUnlockVolume)
#pragma alloc_text(PAGE, RfsdAllowExtendedDasdIo)
#pragma alloc_text(PAGE, RfsdIsVolumeDirty)
#pragma alloc_text(PAGE, RfsdAskVolume)
#if RFSD_JOURNAL_WRITE
#pragma alloc_text(PAGE, RfsdKeepInPlace)
#pragma alloc_text(PAGE, RfsdMoveClusters)
#pragma alloc_text(PAGE, RfsdTellPlaces)
#endif
#pragma alloc_text(PAGE, RfsdUserFsRequest)
#pragma alloc_text(PAGE, RfsdIsMediaWriteProtected)
#pragma alloc_text(PAGE, RfsdMountVolume)
#pragma alloc_text(PAGE, RfsdPurgeVolume)
#pragma alloc_text(PAGE, RfsdPurgeFile)
#pragma alloc_text(PAGE, RfsdDismountVolume)
#pragma alloc_text(PAGE, RfsdIsVolumeMounted)
#pragma alloc_text(PAGE, RfsdVerifyVolume)
#pragma alloc_text(PAGE, RfsdFileSystemControl)
#endif

VOID
RfsdSetVpbFlag (
        IN PVPB     Vpb,
        IN USHORT   Flag )
{
    KIRQL OldIrql;
    
    IoAcquireVpbSpinLock(&OldIrql);
    
    Vpb->Flags |= Flag;
    
    IoReleaseVpbSpinLock(OldIrql);
}

VOID
RfsdClearVpbFlag (
          IN PVPB     Vpb,
          IN USHORT   Flag )
{
    KIRQL OldIrql;
    
    IoAcquireVpbSpinLock(&OldIrql);
    
    Vpb->Flags &= ~Flag;
    
    IoReleaseVpbSpinLock(OldIrql);
}

BOOLEAN
RfsdIsHandleCountZero(IN PRFSD_VCB Vcb)
{
    PRFSD_FCB   Fcb;
    PLIST_ENTRY List;

    PAGED_CODE();

    for( List = Vcb->FcbList.Flink;
         List != &Vcb->FcbList;
         List = List->Flink )  {

        Fcb = CONTAINING_RECORD(List, RFSD_FCB, Next);

        ASSERT((Fcb->Identifier.Type == RFSDFCB) &&
               (Fcb->Identifier.Size == sizeof(RFSD_FCB)));

        RfsdPrint((DBG_INFO, "RfsdIsHandleCountZero: Key:%x,%xh File:%S OpenHandleCount=%xh\n",
			Fcb->RfsdMcb->Key.k_dir_id, Fcb->RfsdMcb->Key.k_objectid, Fcb->RfsdMcb->ShortName.Buffer, Fcb->OpenHandleCount));

        if (Fcb->OpenHandleCount) {
            return FALSE;
        }
    }

    return TRUE;
}

NTSTATUS
RfsdLockVcb (IN PRFSD_VCB    Vcb,
             IN PFILE_OBJECT FileObject,
             IN BOOLEAN      Gone)
{
    NTSTATUS           Status;

    PAGED_CODE();

    __try {

        if (FlagOn(Vcb->Flags, VCB_VOLUME_LOCKED)) {
            RfsdPrint((DBG_INFO, "RfsdLockVolume: Volume is already locked.\n"));
            
            Status = STATUS_ACCESS_DENIED;
            
            __leave;
        }
        
        if (Vcb->OpenFileHandleCount > (ULONG)(FileObject ? 1 : 0)) {
            RfsdPrint((DBG_INFO, "RfsdLockVcb: There are still opened files.\n"));
            
            Status = STATUS_ACCESS_DENIED;
            
            __leave;
        }
        
        if (!RfsdIsHandleCountZero(Vcb)) {
            RfsdPrint((DBG_INFO, "RfsdLockVcb: Thare are still opened files.\n"));
            
            Status = STATUS_ACCESS_DENIED;
            
            __leave;
        }
        
#if RFSD_JOURNAL_WRITE
        // Once it is locked, the cache is given up: not while the disk refuses what it holds.  When the disk is gone, or
        // the journal has failed, waiting would change nothing.
        if (!Gone) {
            Status = RfsdFlushFiles(Vcb, FALSE);
            if (NT_SUCCESS(Status) && !IsFlagOn(Vcb->Flags, VCB_READ_ONLY)) {
                Status = RfsdSyncChanges(Vcb);
            }
            if (!NT_SUCCESS(Status) && !Vcb->GroupFailed) {
                __leave;
            }
        }
#endif

        SetFlag(Vcb->Flags, VCB_VOLUME_LOCKED);
        
        RfsdSetVpbFlag(Vcb->Vpb, VPB_LOCKED);

        Vcb->LockFile = FileObject;

#if RFSD_JOURNAL_WRITE
        // The tool that locks it reads, and may write, the disk itself
        RfsdSuspendWriting(Vcb, FALSE);
#endif
        
        RfsdPrint((DBG_INFO, "RfsdLockVcb: Volume locked.\n"));
        
        Status = STATUS_SUCCESS;

    } __finally {
        // Nothing
    }
    
    return Status;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdLockVolume (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIO_STACK_LOCATION IrpSp;
    PDEVICE_OBJECT  DeviceObject;
    PRFSD_VCB       Vcb = 0;
    NTSTATUS        Status;
    BOOLEAN VcbResourceAcquired = FALSE;

    PAGED_CODE();

    __try {

        ASSERT(IrpContext != NULL);
        
        ASSERT((IrpContext->Identifier.Type == RFSDICX) &&
            (IrpContext->Identifier.Size == sizeof(RFSD_IRP_CONTEXT)));
        
        DeviceObject = IrpContext->DeviceObject;
        
        Status = STATUS_UNSUCCESSFUL;

        //
        // This request is not allowed on the main device object
        //
        if (DeviceObject == RfsdGlobal->DeviceObject) {
            Status = STATUS_INVALID_PARAMETER;
            __leave;
        }
        
        Vcb = (PRFSD_VCB) DeviceObject->DeviceExtension;
        
        ASSERT(Vcb != NULL);

        ASSERT((Vcb->Identifier.Type == RFSDVCB) &&
            (Vcb->Identifier.Size == sizeof(RFSD_VCB)));

        ASSERT(IsMounted(Vcb));

        IrpSp = IoGetCurrentIrpStackLocation(IrpContext->Irp);

        // The programs that keep the volume open can close it now
        FsRtlNotifyVolumeEvent(IrpSp->FileObject, FSRTL_VOLUME_LOCK);

#if (_WIN32_WINNT >= 0x0500)
        CcWaitForCurrentLazyWriterActivity();
#endif
#if RFSD_JOURNAL_WRITE
        RfsdPauseTrims(Vcb);
#endif
        ExAcquireResourceExclusiveLite(
            &Vcb->MainResource,
            TRUE            );
        
        VcbResourceAcquired = TRUE;

        Status = RfsdLockVcb(Vcb, IrpSp->FileObject, FALSE);        
#if RFSD_JOURNAL_WRITE
        RfsdAllowTrims(Vcb);        // A locked volume frees nothing
#endif

    } __finally {

        if (VcbResourceAcquired) {
            ExReleaseResourceForThreadLite(
                &Vcb->MainResource,
                ExGetCurrentResourceThread()
                );

            if (!NT_SUCCESS(Status)) {
                FsRtlNotifyVolumeEvent(IrpContext->FileObject, FSRTL_VOLUME_LOCK_FAILED);
            }
        }
        
        if (!IrpContext->ExceptionInProgress) {
            RfsdCompleteIrpContext(IrpContext,  Status);
        }
    }
    
    return Status;
}

NTSTATUS
RfsdUnlockVcb ( IN PRFSD_VCB    Vcb,
                IN PFILE_OBJECT FileObject )
{
    NTSTATUS        Status;

    PAGED_CODE();

    __try {

        if (FileObject && FileObject->FsContext != Vcb) {

            Status = STATUS_NOT_LOCKED;
            __leave;
        }
       
        if (!FlagOn(Vcb->Flags, VCB_VOLUME_LOCKED)) {
            RfsdPrint((DBG_ERROR, ": RfsdUnlockVcb: Volume is not locked.\n"));
            Status = STATUS_NOT_LOCKED;
            __leave;
        }

        if (Vcb->LockFile == FileObject) {

            ClearFlag(Vcb->Flags, VCB_VOLUME_LOCKED);
        
            RfsdClearVpbFlag(Vcb->Vpb, VPB_LOCKED);
        
#if RFSD_JOURNAL_WRITE
            RfsdResumeWriting(Vcb);
#endif

            RfsdPrint((DBG_INFO, "RfsdUnlockVcb: Volume unlocked.\n"));
        
            Status = STATUS_SUCCESS;
        } else {
            Status = STATUS_NOT_LOCKED;
        }

    } __finally {
        // Nothing
    }

    return Status;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdUnlockVolume (
         IN PRFSD_IRP_CONTEXT IrpContext
         )
{
    PIO_STACK_LOCATION IrpSp;
    PDEVICE_OBJECT  DeviceObject;
    NTSTATUS        Status;
    PRFSD_VCB       Vcb = 0;
    BOOLEAN         VcbResourceAcquired = FALSE;
    BOOLEAN         Dismount = FALSE;

    PAGED_CODE();

    __try {

        ASSERT(IrpContext != NULL);
        
        ASSERT((IrpContext->Identifier.Type == RFSDICX) &&
            (IrpContext->Identifier.Size == sizeof(RFSD_IRP_CONTEXT)));
        
        DeviceObject = IrpContext->DeviceObject;
        
        //
        // This request is not allowed on the main device object
        //
        if (DeviceObject == RfsdGlobal->DeviceObject) {
            Status = STATUS_INVALID_PARAMETER;
            __leave;
        }
        
        Vcb = (PRFSD_VCB) DeviceObject->DeviceExtension;
        
        ASSERT(Vcb != NULL);
        
        ASSERT((Vcb->Identifier.Type == RFSDVCB) &&
            (Vcb->Identifier.Size == sizeof(RFSD_VCB)));

        ASSERT(IsMounted(Vcb));

        IrpSp = IoGetCurrentIrpStackLocation(IrpContext->Irp);

        ExAcquireResourceExclusiveLite(
            &Vcb->MainResource,
            TRUE );
        
        VcbResourceAcquired = TRUE;

        Status = RfsdUnlockVcb(Vcb, IrpSp->FileObject);

        Dismount = NT_SUCCESS(Status) && IsFlagOn(Vcb->Flags, VCB_RAW_WRITTEN) &&
            !IsFlagOn(Vcb->Flags, VCB_DISMOUNT_PENDING);

    } __finally {

        if (VcbResourceAcquired) {
            ExReleaseResourceForThreadLite(
                &Vcb->MainResource,
                ExGetCurrentResourceThread()
                );

            if (NT_SUCCESS(Status)) {
                FsRtlNotifyVolumeEvent(IrpContext->FileObject, FSRTL_VOLUME_UNLOCK);
            }
        }

        // What is mounted no longer matches the disk
        if (Dismount) {
            RfsdCheckDismount(IrpContext, Vcb, TRUE);
        }
        
        if (!IrpContext->ExceptionInProgress) {
            RfsdCompleteIrpContext(IrpContext,  Status);
        }
    }
    
    return Status;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdInvalidateVolumes ( IN PRFSD_IRP_CONTEXT IrpContext )
{
    NTSTATUS            Status;
    PIRP                Irp;
    PIO_STACK_LOCATION  IrpSp;

    HANDLE              Handle;

    PLIST_ENTRY         ListEntry;

    PFILE_OBJECT        FileObject;
    PDEVICE_OBJECT      DeviceObject;
    BOOLEAN             GlobalResourceAcquired = FALSE;

    LUID Privilege = {SE_TCB_PRIVILEGE, 0};

    __try {

        Irp   = IrpContext->Irp;
        IrpSp = IoGetCurrentIrpStackLocation(Irp);

        if (!SeSinglePrivilegeCheck(Privilege, Irp->RequestorMode)) {
            Status = STATUS_PRIVILEGE_NOT_HELD;
            __leave;
        }

        if (
#ifndef _GNU_NTIFS_
        IrpSp->Parameters.FileSystemControl.InputBufferLength
#else
        ((PEXTENDED_IO_STACK_LOCATION)(IrpSp))->
        Parameters.FileSystemControl.InputBufferLength
#endif
            != sizeof(HANDLE)) {

            Status = STATUS_INVALID_PARAMETER;

            __leave;
        }

        Handle = *(PHANDLE)Irp->AssociatedIrp.SystemBuffer;

        Status = ObReferenceObjectByHandle( Handle,
                                            0,
                                            *IoFileObjectType,
                                            KernelMode,
                                            &FileObject,
                                            NULL );

        if (!NT_SUCCESS(Status)) {
            __leave;
        } else {
            ObDereferenceObject(FileObject);
            DeviceObject = FileObject->DeviceObject;
        }

        RfsdPrint((DBG_INFO, "RfsdInvalidateVolumes: FileObject=%xh ...\n", FileObject));

        ExAcquireResourceExclusiveLite(
            &RfsdGlobal->Resource,
            TRUE );

        GlobalResourceAcquired = TRUE;

        ListEntry = RfsdGlobal->VcbList.Flink;

        while (ListEntry != &RfsdGlobal->VcbList)  {

            PRFSD_VCB Vcb;

            Vcb = CONTAINING_RECORD(ListEntry, RFSD_VCB, Next);

            ListEntry = ListEntry->Flink;

            RfsdPrint((DBG_INFO, "RfsdInvalidateVolumes: Vcb=%xh Vcb->Vpb=%xh...\n", Vcb, Vcb->Vpb));
            if (Vcb->Vpb && (Vcb->Vpb->RealDevice == DeviceObject))
            {
                ExAcquireResourceExclusiveLite(&Vcb->MainResource, TRUE);
                RfsdPrint((DBG_INFO, "RfsdInvalidateVolumes: RfsdPurgeVolume...\n"));
                SetFlag(Vcb->Flags, VCB_READ_ONLY);     // Its disk is gone
                ClearFlag(Vcb->Flags, VCB_CAN_WRITE);
#if RFSD_JOURNAL_WRITE
                RfsdAbandonWriting(Vcb);
#endif
                RfsdPurgeVolume(Vcb, FALSE);
                ClearFlag(Vcb->Flags, VCB_MOUNTED);
                ExReleaseResourceLite(&Vcb->MainResource);
        
                //
                // Vcb is still attached on the list ......
                //

                if (ListEntry->Blink == &Vcb->Next)
                {
                    RfsdPrint((DBG_INFO, "RfsdInvalidateVolumes: RfsdCheckDismount...\n"));
                    RfsdCheckDismount(IrpContext, Vcb, TRUE);     // Files still open keep the old Vcb, not the disk
                }
            }
        }

    } __finally {

        if (GlobalResourceAcquired) {
            ExReleaseResourceForThreadLite(
                &RfsdGlobal->Resource,
                ExGetCurrentResourceThread() );
        }

        RfsdCompleteIrpContext(IrpContext, Status);
    }

    return Status;
}

NTSTATUS
RfsdAllowExtendedDasdIo(IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIO_STACK_LOCATION IrpSp;
    PRFSD_VCB Vcb;
    PRFSD_CCB Ccb;

    PAGED_CODE();

    IrpSp = IoGetCurrentIrpStackLocation(IrpContext->Irp);

    Vcb = (PRFSD_VCB) IrpSp->FileObject->FsContext;
    Ccb = (PRFSD_CCB) IrpSp->FileObject->FsContext2;

    ASSERT(Vcb != NULL);
        
    ASSERT((Vcb->Identifier.Type == RFSDVCB) &&
           (Vcb->Identifier.Size == sizeof(RFSD_VCB)));

    ASSERT(IsMounted(Vcb));

    if (Ccb) {
        SetFlag(Ccb->Flags, CCB_ALLOW_EXTENDED_DASD_IO);

        RfsdCompleteIrpContext(IrpContext, STATUS_SUCCESS);

        return STATUS_SUCCESS;
    } else {
        return STATUS_INVALID_PARAMETER;
    }
}

/* Asked by Windows, chkdsk and "fsutil dirty query".  Same rules as FAT and NTFS. */
__drv_mustHoldCriticalRegion
NTSTATUS
RfsdIsVolumeDirty (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIRP                Irp = IrpContext->Irp;
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PRFSD_VCB           Vcb;
    NTSTATUS            Status;

    PAGED_CODE();

    Vcb = (PRFSD_VCB) IrpContext->DeviceObject->DeviceExtension;

    if (IrpContext->DeviceObject == RfsdGlobal->DeviceObject ||
        IrpSp->FileObject->FsContext != Vcb ||                      // A file, not the volume
        !Irp->AssociatedIrp.SystemBuffer ||
        IrpSp->Parameters.FileSystemControl.OutputBufferLength < sizeof(ULONG)) {
        Status = STATUS_INVALID_PARAMETER;
    } else if (!IsMounted(Vcb) || IsFlagOn(Vcb->Flags, VCB_DISMOUNT_PENDING)) {
        Status = STATUS_VOLUME_DISMOUNTED;
    } else {
        // GroupFailed: the disk was unplugged or changed elsewhere, so nothing is known about it
        *(PULONG) Irp->AssociatedIrp.SystemBuffer = Vcb->Damaged && !Vcb->GroupFailed ? VOLUME_IS_DIRTY : 0;
        Irp->IoStatus.Information = sizeof(ULONG);
        Status = STATUS_SUCCESS;
    }

    RfsdCompleteIrpContext(IrpContext, Status);
    return Status;
}

/*
 * What BitLocker asks before it decrypts a volume for good: without an answer, it gives up.
 * Block 0 is the start of the volume, and ReiserFS has none of the persistent states.
 */
static NTSTATUS
RfsdAskVolume (IN PRFSD_IRP_CONTEXT IrpContext, IN ULONG Code)
{
    PIRP                                    Irp = IrpContext->Irp;
    PIO_STACK_LOCATION                      IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PRFSD_VCB                               Vcb = (PRFSD_VCB) IrpContext->DeviceObject->DeviceExtension;
    PFILE_FS_PERSISTENT_VOLUME_INFORMATION  State = Irp->AssociatedIrp.SystemBuffer;
    ULONG                                   In = IrpSp->Parameters.FileSystemControl.InputBufferLength;
    ULONG                                   Out = IrpSp->Parameters.FileSystemControl.OutputBufferLength;
    ULONG                                   Size = Code == FSCTL_GET_RETRIEVAL_POINTER_BASE ? sizeof(RETRIEVAL_POINTER_BASE) : sizeof(*State);
    NTSTATUS                                Status = STATUS_SUCCESS;

    PAGED_CODE();

    if (IrpContext->DeviceObject == RfsdGlobal->DeviceObject) {
        Status = STATUS_INVALID_DEVICE_REQUEST;
    } else if (!IsMounted(Vcb) || IsFlagOn(Vcb->Flags, VCB_DISMOUNT_PENDING)) {
        Status = STATUS_VOLUME_DISMOUNTED;
    } else if (!State || Out < Size || (Code == FSCTL_QUERY_PERSISTENT_VOLUME_STATE && In < Size)) {
        Status = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == FSCTL_GET_RETRIEVAL_POINTER_BASE) {
        RtlZeroMemory(State, Size);
    } else if (State->Version != 1) {
        Status = STATUS_NOT_SUPPORTED;
    } else {
        State->VolumeFlags = State->FlagMask & PERSISTENT_VOLUME_STATE_SHORT_NAME_CREATION_DISABLED;
        State->Reserved = 0;
    }
    if (NT_SUCCESS(Status)) {
        Irp->IoStatus.Information = Size;
    }

    RfsdCompleteIrpContext(IrpContext, Status);
    return Status;
}

#if RFSD_JOURNAL_WRITE
/*
 * BitLocker is going to write in the blocks of this file without us.  The disk must know before
 * that they belong to it, and the journal must hold nothing for them.  They do not move later:
 * no file in the folder of BitLocker ever does, see RfsdFveFolder.
 */
static NTSTATUS
RfsdKeepInPlace (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIRP                Irp = IrpContext->Irp;
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PRFSD_VCB           Vcb = (PRFSD_VCB) IrpContext->DeviceObject->DeviceExtension;
    PRFSD_FCB           Fcb = (PRFSD_FCB) IrpSp->FileObject->FsContext;
    PMARK_HANDLE_INFO   Mark = Irp->AssociatedIrp.SystemBuffer;
    NTSTATUS            Status;

    PAGED_CODE();

    if (Irp->RequestorMode != KernelMode || IrpContext->DeviceObject == RfsdGlobal->DeviceObject) {
        Status = STATUS_INVALID_DEVICE_REQUEST;
    } else if (!Mark || IrpSp->Parameters.FileSystemControl.InputBufferLength < sizeof(*Mark) ||
               Mark->HandleInfo != MARK_HANDLE_PROTECT_CLUSTERS ||
               !Fcb || Fcb->Identifier.Type != RFSDFCB || IsDirectory(Fcb)) {
        Status = STATUS_INVALID_PARAMETER;
    } else if (IsFlagOn(Vcb->Flags, VCB_READ_ONLY) || IsFlagOn(Vcb->Flags, VCB_WRITE_PROTECTED)) {
        Status = STATUS_MEDIA_WRITE_PROTECTED;
    } else {
        ExAcquireResourceExclusiveLite(&Fcb->MainResource, TRUE);
        Status = RfsdFlushFile(Fcb);
        if (NT_SUCCESS(Status)) {
            Status = RfsdSyncPlaces(Vcb);
        }
        ExReleaseResourceLite(&Fcb->MainResource);
    }

    RfsdCompleteIrpContext(IrpContext, Status);
    return Status;
}

/*
 * BitLocker, and only the part of it that is in the kernel, chooses free blocks for its own files,
 * from the true map.  When this is refused it asks again for ever.
 */
static NTSTATUS
RfsdMoveClusters (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIRP                Irp = IrpContext->Irp;
    PIO_STACK_LOCATION  IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PRFSD_VCB           Vcb = (PRFSD_VCB) IrpContext->DeviceObject->DeviceExtension;
    PFILE_OBJECT        File = NULL;
    PRFSD_FCB           Fcb;
    MOVE_FILE_DATA      Move;
    NTSTATUS            Status;

    PAGED_CODE();

    if (Irp->RequestorMode != KernelMode || IrpContext->DeviceObject == RfsdGlobal->DeviceObject || !Vcb->FveCount) {
        Status = STATUS_INVALID_DEVICE_REQUEST;
        goto complete;
    }
    if (!Irp->AssociatedIrp.SystemBuffer || IrpSp->Parameters.FileSystemControl.InputBufferLength < sizeof(Move)) {
        Status = STATUS_INVALID_PARAMETER;
        goto complete;
    }
    RtlCopyMemory(&Move, Irp->AssociatedIrp.SystemBuffer, sizeof(Move));
    if (Move.StartingVcn.QuadPart < 0 || Move.StartingVcn.QuadPart > MAXLONG ||
        Move.StartingLcn.QuadPart <= 0 || Move.StartingLcn.QuadPart > 0xFFFFFFFFLL) {
        Status = STATUS_INVALID_PARAMETER;
        goto complete;
    }
    Status = ObReferenceObjectByHandle(Move.FileHandle, 0, *IoFileObjectType, KernelMode, (PVOID *) &File, NULL);
    if (!NT_SUCCESS(Status)) {
        goto complete;
    }
    Fcb = (PRFSD_FCB) File->FsContext;
    if (File->Vpb != Vcb->Vpb || !Fcb || Fcb->Identifier.Type != RFSDFCB || Fcb->Vcb != Vcb || IsDirectory(Fcb)) {
        Status = STATUS_INVALID_PARAMETER;
        goto complete;
    }

    // A free block may be on its way to the disk in a TRIM
    RfsdPauseTrims(Vcb);

    ExAcquireResourceSharedLite(&Vcb->MainResource, TRUE);
    ExAcquireResourceExclusiveLite(&Fcb->MainResource, TRUE);
    if (FlagOn(Vcb->Flags, VCB_READ_ONLY | VCB_WRITE_PROTECTED | VCB_DISMOUNT_PENDING) || Vcb->Damaged || Vcb->GroupFailed) {
        Status = STATUS_MEDIA_WRITE_PROTECTED;
    } else {
        Status = RfsdFlushFile(Fcb);
    }
    if (NT_SUCCESS(Status)) {
        ExAcquireResourceExclusiveLite(&Fcb->PagingIoResource, TRUE);
        Status = RfsdMoveOpenFile(Fcb, (ULONG) Move.StartingVcn.QuadPart, (ULONG) Move.StartingLcn.QuadPart, Move.ClusterCount);
        ExReleaseResourceLite(&Fcb->PagingIoResource);
    }
    if (NT_SUCCESS(Status)) {
        Status = RfsdSyncPlaces(Vcb);
    }
    ExReleaseResourceLite(&Fcb->MainResource);
    ExReleaseResourceLite(&Vcb->MainResource);

    RfsdAllowTrims(Vcb);

complete:

    if (File) {
        ObDereferenceObject(File);
    }
    RfsdCompleteIrpContext(IrpContext, Status);
    return Status;
}
#endif

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdUserFsRequest (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIRP                Irp;
    PIO_STACK_LOCATION  IoStackLocation;
    ULONG               FsControlCode;
    NTSTATUS            Status;

    PAGED_CODE();

    ASSERT(IrpContext);
    
    ASSERT((IrpContext->Identifier.Type == RFSDICX) &&
        (IrpContext->Identifier.Size == sizeof(RFSD_IRP_CONTEXT)));
    
    Irp = IrpContext->Irp;
    
    IoStackLocation = IoGetCurrentIrpStackLocation(Irp);
    
#ifndef _GNU_NTIFS_
    FsControlCode =
        IoStackLocation->Parameters.FileSystemControl.FsControlCode;
#else
    FsControlCode = ((PEXTENDED_IO_STACK_LOCATION)
        IoStackLocation)->Parameters.FileSystemControl.FsControlCode;
#endif
    
    switch (FsControlCode) {

    case FSCTL_LOCK_VOLUME:
        Status = RfsdLockVolume(IrpContext);
        break;
        
    case FSCTL_UNLOCK_VOLUME:
        Status = RfsdUnlockVolume(IrpContext);
        break;
        
    case FSCTL_DISMOUNT_VOLUME:
        Status = RfsdDismountVolume(IrpContext);
        break;
        
    case FSCTL_IS_VOLUME_MOUNTED:
        Status = RfsdIsVolumeMounted(IrpContext);
        break;

    case FSCTL_IS_VOLUME_DIRTY:
        Status = RfsdIsVolumeDirty(IrpContext);
        break;

    case FSCTL_INVALIDATE_VOLUMES:
        Status = RfsdInvalidateVolumes(IrpContext);
        break;

    case FSCTL_GET_RETRIEVAL_POINTER_BASE:
    case FSCTL_QUERY_PERSISTENT_VOLUME_STATE:
        Status = RfsdAskVolume(IrpContext, FsControlCode);
        break;

#if RFSD_JOURNAL_WRITE
    case FSCTL_SET_REPARSE_POINT:
        Status = RfsdSetReparsePoint(IrpContext);
        break;

    case FSCTL_MARK_HANDLE:
        Status = RfsdKeepInPlace(IrpContext);
        break;

    case FSCTL_MOVE_FILE:
        Status = RfsdMoveClusters(IrpContext);
        break;

    case FSCTL_GET_RETRIEVAL_POINTERS:
        Status = RfsdTellPlaces(IrpContext);
        break;

    case FSCTL_RFSD_OPTIMIZE:
        Status = RfsdOptimize(IrpContext);
        break;

    case FSCTL_EXTEND_VOLUME:
    case FSCTL_SHRINK_VOLUME:
    case FSCTL_GET_VOLUME_BITMAP:
    case FSCTL_GET_NTFS_VOLUME_DATA:
    case FSCTL_GET_COMPRESSION:
        Status = RfsdSizeRequest(IrpContext, FsControlCode);
        break;

    case FSCTL_RFSD_ALERT:
        Status = RfsdAskForAlert(IrpContext);
        break;
#endif

    case FSCTL_GET_REPARSE_POINT:
        Status = RfsdGetReparsePoint(IrpContext);
        break;

#if (_WIN32_WINNT >= 0x0500)
    case FSCTL_ALLOW_EXTENDED_DASD_IO:
        Status = RfsdAllowExtendedDasdIo(IrpContext);
        break;
#endif //(_WIN32_WINNT >= 0x0500)
        
    default:

        EtudeNote(Irp, "fsctl refuse", FsControlCode, STATUS_INVALID_DEVICE_REQUEST);
        Status = STATUS_INVALID_DEVICE_REQUEST;

        RfsdCompleteIrpContext(IrpContext,  Status);
    }
    
    if (!NT_SUCCESS(Status)) {      // Essai seulement : ce que BitLocker demande en vain
        WCHAR Nom[48]; static LONG Rang; ULONG C = FsControlCode;
        RtlStringCbPrintfW(Nom, sizeof(Nom), L"fsctl %05ld %08x = %08x", InterlockedIncrement(&Rang), C, Status);
        RtlWriteRegistryValue(RTL_REGISTRY_ABSOLUTE, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rfsd\\EtudeFsctl", Nom, REG_DWORD, &C, sizeof(C));
    }
    return Status;
}

/*
 * Where a file is on the disk.  BitLocker asks it for its own files before it decrypts a volume, and
 * writes there by itself.  Without BitLocker nobody needs it: the answer would only invite programs
 * to move blocks, which is refused.
 */
static NTSTATUS
RfsdTellPlaces (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIRP                        Irp = IrpContext->Irp;
    PIO_STACK_LOCATION          IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PRFSD_VCB                   Vcb = (PRFSD_VCB) IrpContext->DeviceObject->DeviceExtension;
    PRFSD_FCB                   Fcb = (PRFSD_FCB) IrpSp->FileObject->FsContext;
    PVOID                       Input = IrpSp->Parameters.FileSystemControl.Type3InputBuffer;
    PRETRIEVAL_POINTERS_BUFFER  Out = Irp->UserBuffer;
    ULONG                       Length = IrpSp->Parameters.FileSystemControl.OutputBufferLength;
    ULONG                       Room, Used = 0, Count = 0, i;
    LONGLONG                    First, Total, Vcn, Lcn, Last = 0;
    PRFSD_BDL                   Bdl = NULL;
    NTSTATUS                    Status = STATUS_SUCCESS;

    PAGED_CODE();

    if (IrpContext->DeviceObject == RfsdGlobal->DeviceObject || !Vcb->FveCount) {
        Status = STATUS_INVALID_DEVICE_REQUEST;
        goto errorout;
    }
    // The volume itself, one piece: BitLocker asks before it encrypts what was added to the partition
    if (Fcb && Fcb->Identifier.Type == RFSDVCB && Irp->RequestorMode == KernelMode && Input && Out &&
        IrpSp->Parameters.FileSystemControl.InputBufferLength >= sizeof(STARTING_VCN_INPUT_BUFFER) &&
        Length >= sizeof(RETRIEVAL_POINTERS_BUFFER) && RfsdFveAllows(Vcb, MAXLONGLONG)) {
        __try {
            RtlCopyMemory(&First, Input, sizeof(First));
            Total = (LONGLONG) (max((ULONGLONG) Vcb->PartitionInformation.PartitionLength.QuadPart, Vcb->FveGrowTo) / Vcb->BlockSize);
            if (First < 0 || First >= Total) {
                Status = STATUS_END_OF_FILE;
            } else {
                Out->ExtentCount = 1;
                Out->StartingVcn.QuadPart = 0;
                Out->Extents[0].NextVcn.QuadPart = Total;
                Out->Extents[0].Lcn.QuadPart = 0;
                Irp->IoStatus.Information = sizeof(RETRIEVAL_POINTERS_BUFFER);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Status = GetExceptionCode();
        }
        EtudeDit("places du volume", (ULONG) Total, Status);
        goto errorout;
    }
    if (!Fcb || Fcb->Identifier.Type != RFSDFCB || IsDirectory(Fcb) || !Input || !Out ||
        IrpSp->Parameters.FileSystemControl.InputBufferLength < sizeof(STARTING_VCN_INPUT_BUFFER) ||
        IoGetRequestorProcess(Irp) != PsGetCurrentProcess()) {
        Status = STATUS_INVALID_PARAMETER;
        goto errorout;
    }
    if (Length < sizeof(RETRIEVAL_POINTERS_BUFFER)) {
        Status = STATUS_BUFFER_TOO_SMALL;
        goto errorout;
    }
    Room = (Length - FIELD_OFFSET(RETRIEVAL_POINTERS_BUFFER, Extents)) / sizeof(Out->Extents[0]);

    __try {
        if (Irp->RequestorMode != KernelMode) {
            ProbeForRead(Input, sizeof(First), sizeof(UCHAR));
            ProbeForWrite(Out, Length, sizeof(UCHAR));
        }
        RtlCopyMemory(&First, Input, sizeof(First));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Status = GetExceptionCode();
        goto errorout;
    }

    // What still waits in the cache has no place yet
    ExAcquireResourceExclusiveLite(&Fcb->MainResource, TRUE);
    if (!IsFlagOn(Vcb->Flags, VCB_READ_ONLY)) {
        Status = RfsdFlushFile(Fcb);
    }
    if (NT_SUCCESS(Status)) {
        ExAcquireSharedStarveExclusive(&Vcb->TreeResource, TRUE);
        Status = RfsdBuildBDL2(Vcb, &Fcb->RfsdMcb->Key, Fcb->Inode, 0, Fcb->Inode->i_size, &Count, &Bdl);
        ExReleaseResourceLite(&Vcb->TreeResource);
    }
    ExReleaseResourceLite(&Fcb->MainResource);
    if (!NT_SUCCESS(Status)) {
        goto errorout;
    }

    // Whole blocks only: a tail is inside the tree, and has no place of its own
    for (i = 0; i < Count && (Bdl[i].Lba == 0 || Bdl[i].Lba % Vcb->BlockSize == 0); i++);
    Count = i;
    Total = Count ? (LONGLONG) (Bdl[Count - 1].Offset / Vcb->BlockSize) + 1 : 0;
    if (First < 0 || First >= Total) {
        Status = STATUS_END_OF_FILE;
        goto errorout;
    }

    __try {
        for (i = 0; i < Count; i++) {
            Vcn = Bdl[i].Offset / Vcb->BlockSize;
            Lcn = Bdl[i].Lba ? (LONGLONG) (Bdl[i].Lba / Vcb->BlockSize) : -1;
            if (Vcn < First) {
                continue;
            }
            if (Used == 0) {
                Out->StartingVcn.QuadPart = Vcn;
            } else if (Lcn == Last) {
                Out->Extents[Used - 1].NextVcn.QuadPart = Vcn + 1;      // Goes on
                Last = Lcn == -1 ? -1 : Lcn + 1;
                continue;
            } else if (Used == Room) {
                Status = STATUS_BUFFER_OVERFLOW;
                break;
            }
            Out->Extents[Used].NextVcn.QuadPart = Vcn + 1;
            Out->Extents[Used].Lcn.QuadPart = Lcn;
            Last = Lcn == -1 ? -1 : Lcn + 1;
            Used++;
        }
        Out->ExtentCount = Used;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Status = GetExceptionCode();
        goto errorout;
    }
    Irp->IoStatus.Information = FIELD_OFFSET(RETRIEVAL_POINTERS_BUFFER, Extents) + Used * sizeof(Out->Extents[0]);

errorout:
    if (Bdl) {
        ExFreePool(Bdl);
    }
    RfsdCompleteIrpContext(IrpContext, Status);
    return Status;
}

NTSTATUS
RfsdIsMediaWriteProtected (
    IN PRFSD_IRP_CONTEXT   IrpContext,
    IN PDEVICE_OBJECT TargetDevice
    )
{
    PIRP            Irp;
    KEVENT          Event;
    NTSTATUS        Status;
    IO_STATUS_BLOCK IoStatus;

    PAGED_CODE();

    KeInitializeEvent(&Event, NotificationEvent, FALSE);

    Irp = IoBuildDeviceIoControlRequest( IOCTL_DISK_IS_WRITABLE,
                                         TargetDevice,
                                         NULL,
                                         0,
                                         NULL,
                                         0,
                                         FALSE,
                                         &Event,
                                         &IoStatus );

    if (Irp == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    SetFlag(IoGetNextIrpStackLocation(Irp)->Flags, SL_OVERRIDE_VERIFY_VOLUME);

    Status = IoCallDriver(TargetDevice, Irp);

    if (Status == STATUS_PENDING) {

        (VOID) KeWaitForSingleObject( &Event,
                                      Executive,
                                      KernelMode,
                                      FALSE,
                                      (PLARGE_INTEGER)NULL );

        Status = IoStatus.Status;
    }

    return Status;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdMountVolume (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PDEVICE_OBJECT              MainDeviceObject;
    BOOLEAN                     GlobalDataResourceAcquired = FALSE;
    PIRP                        Irp;
    PIO_STACK_LOCATION          IoStackLocation = NULL;
    PDEVICE_OBJECT              TargetDeviceObject;
    NTSTATUS                    Status = STATUS_UNRECOGNIZED_VOLUME;
    PDEVICE_OBJECT              VolumeDeviceObject = NULL;
    PRFSD_VCB                   Vcb;
    PRFSD_SUPER_BLOCK           RfsdSb = NULL;
    ULONG                       dwBytes;
    DISK_GEOMETRY               DiskGeometry;
    PLIST_ENTRY                 ListEntry;
    int                         Other = 0;
    PFILE_OBJECT                Mounted = NULL;
    NTSTATUS                    Protected;
    ULONG                       Try = 0;

    __try {


        ASSERT(IrpContext != NULL);
        
        ASSERT((IrpContext->Identifier.Type == RFSDICX) &&
            (IrpContext->Identifier.Size == sizeof(RFSD_IRP_CONTEXT)));
        
        MainDeviceObject = IrpContext->DeviceObject;

        //
        //  Make sure we can wait.
        //

        SetFlag(IrpContext->Flags, IRP_CONTEXT_FLAG_WAIT);

        //
        // This request is only allowed on the main device object
        //
        if (MainDeviceObject != RfsdGlobal->DeviceObject) {
            Status = STATUS_INVALID_DEVICE_REQUEST;
            __leave;
        }
        
        ExAcquireResourceExclusiveLite(
            &(RfsdGlobal->Resource),
            TRUE );
        
        GlobalDataResourceAcquired = TRUE;
        
        if (FlagOn(RfsdGlobal->Flags, RFSD_UNLOAD_PENDING)) {
            Status = STATUS_UNRECOGNIZED_VOLUME;
            __leave;
        }
        
        //
        // Free the volumes dismounted earlier whose last user is gone.
        //

        for (ListEntry = RfsdGlobal->VcbList.Flink;
             ListEntry != &RfsdGlobal->VcbList; ) {

            Vcb = CONTAINING_RECORD(ListEntry, RFSD_VCB, Next);
            ListEntry = ListEntry->Flink;

            if (RfsdDetachVcb(Vcb, 0)) {
                RfsdFreeVcb(Vcb);
            }
        }

        Irp = IrpContext->Irp;
        
        IoStackLocation = IoGetCurrentIrpStackLocation(Irp);
        
        TargetDeviceObject =
            IoStackLocation->Parameters.MountVolume.DeviceObject;

        dwBytes = sizeof(DISK_GEOMETRY);
        Status = RfsdDiskIoControl(
            TargetDeviceObject,
            IOCTL_DISK_GET_DRIVE_GEOMETRY,
            NULL,
            0,
            &DiskGeometry,
            &dwBytes );
        
        if (!NT_SUCCESS(Status)) {
            __leave;
        }
        
        Status = IoCreateDevice(
            MainDeviceObject->DriverObject,
            sizeof(RFSD_VCB),
            NULL,
            FILE_DEVICE_DISK_FILE_SYSTEM,
            0,
            FALSE,
            &VolumeDeviceObject );
        
        if (!NT_SUCCESS(Status)) {
            __leave;
        }

        VolumeDeviceObject->StackSize = (CCHAR)(TargetDeviceObject->StackSize + 1);

        if (TargetDeviceObject->AlignmentRequirement > 
            VolumeDeviceObject->AlignmentRequirement) {

            VolumeDeviceObject->AlignmentRequirement = 
                TargetDeviceObject->AlignmentRequirement;
        }

        (IoStackLocation->Parameters.MountVolume.Vpb)->DeviceObject =
            VolumeDeviceObject;
        
        Vcb = (PRFSD_VCB) VolumeDeviceObject->DeviceExtension;

        RtlZeroMemory(Vcb, sizeof(RFSD_VCB));
        
        Vcb->Identifier.Type = RFSDVCB;
        Vcb->Identifier.Size = sizeof(RFSD_VCB);

        Vcb->TargetDeviceObject = TargetDeviceObject;
        Vcb->DiskGeometry = DiskGeometry;

        RfsdSb = RfsdLoadSuper(Vcb, FALSE, &Status);

        if (RfsdSb) {
            // The block size is used for every offset and length from here on.
            if ( SuperblockContainsMagicKey(RfsdSb) &&
                 RfsdSb->s_blocksize >= SECTOR_SIZE &&
                 (RfsdSb->s_blocksize & (RfsdSb->s_blocksize - 1)) == 0 ) {
                RfsdPrint((DBG_INFO, "Volume of ReiserFS rfsd file system is found.\n"));
                Status = STATUS_SUCCESS;
            } else  {
                Status = STATUS_UNRECOGNIZED_VOLUME;
            }
        } else if (!RfsdIsMemoryShort(Status)) {
            // Not readable: the disk may have just been unplugged
            Status = STATUS_UNRECOGNIZED_VOLUME;
        }

        if (NT_SUCCESS(Status)) {
            // An old super block, on what is now a part of a RAID array, for instance: not ours any more
            Other = RfsdBelongsToOther(TargetDeviceObject);
            if (Other > 0) {
                Status = STATUS_UNRECOGNIZED_VOLUME;
            } else if (Other == -2) {
                Status = STATUS_INSUFFICIENT_RESOURCES;     // Not mounted now, rather than mounted on a guess
            }
        }

        if (!NT_SUCCESS(Status)) {
            __leave;
        }
		
		Vcb->BlockSize = RfsdSb->s_blocksize;		// NOTE: FFS also does this here, since LoadGroup is not called in the non-ext2 drivers
		Vcb->GroupDesc = NULL;						// NOTE: GroupDesc is not used for ReiserFS.  Setting it to NULL will keep other code from barfing.
		// Vcb->SectorBits = RFSDLog(SECTOR_SIZE);	// NOTE: SectorBits are unused for ReiserFS
        
		Status = RfsdReplayJournal(Vcb, RfsdSb);
		if (Status == STATUS_FILE_CORRUPT_ERROR) {
			// Refused, the volume would be shown as RAW and Windows would offer to format it
			RfsdReportDamage(Vcb);
			Status = STATUS_SUCCESS;
		}
		if (!NT_SUCCESS(Status)) {
			__leave;
		}

        do {
            Protected = RfsdIsMediaWriteProtected(IrpContext, TargetDeviceObject);
        } while (RfsdAskAgain(Protected, &Try));
        if (RfsdIsMemoryShort(Protected)) {
            Status = Protected;
            __leave;
        }

		Status = RfsdInitializeVcb(IrpContext, Vcb, RfsdSb, TargetDeviceObject, 
                    VolumeDeviceObject, IoStackLocation->Parameters.MountVolume.Vpb);

        if (NT_SUCCESS(Status))  {
            if (Protected == STATUS_MEDIA_WRITE_PROTECTED) {
                SetFlag(Vcb->Flags, VCB_WRITE_PROTECTED);
            } else {
                ClearFlag(Vcb->Flags, VCB_WRITE_PROTECTED);
            }

            SetFlag(Vcb->Flags, VCB_MOUNTED);

            RfsdInsertVcb(Vcb);

            //
            // Keep the Vpb until RfsdFreeVcb.
            //

            RfsdReferenceVpb(Vcb->Vpb);

            // reiserfsck found errors, or was stopped while repairing them
            if (RfsdSb->s_fs_state != 0) {
                RfsdReportDamage(Vcb);
            }
            Vcb->DamageKnown = (BOOLEAN) (Vcb->Damaged != 0);

#if RFSD_JOURNAL_WRITE
            // Never on a volume that may belong to something else
            if (Other == 0) {
                RfsdAllowWriting(Vcb);
            }
#endif

            ClearFlag(VolumeDeviceObject->Flags, DO_DEVICE_INITIALIZING);

            Mounted = Vcb->StreamObj;
            ObReferenceObject(Mounted);
        }

    } __finally {

        if (GlobalDataResourceAcquired) {
            ExReleaseResourceForThreadLite(
                &RfsdGlobal->Resource,
                ExGetCurrentResourceThread() );
        }

        if (Mounted) {
            FsRtlNotifyVolumeEvent(Mounted, FSRTL_VOLUME_MOUNT);
            ObDereferenceObject(Mounted);
        }

        if (!NT_SUCCESS(Status)) {

            if (RfsdSb) {
                ExFreePool(RfsdSb);
            }

            if (VolumeDeviceObject) {
                RfsdFreeReplay((PRFSD_VCB) VolumeDeviceObject->DeviceExtension);
                IoStackLocation->Parameters.MountVolume.Vpb->DeviceObject = NULL;
                IoDeleteDevice(VolumeDeviceObject);
            }
        }
        
        if (!IrpContext->ExceptionInProgress) {
            if (NT_SUCCESS(Status)) {
                ClearFlag(VolumeDeviceObject->Flags, DO_DEVICE_INITIALIZING);
            }
            RfsdCompleteIrpContext(IrpContext,  Status);
        }
    }
    
    return Status;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdVerifyVolume (IN PRFSD_IRP_CONTEXT IrpContext)
{

    PDEVICE_OBJECT          DeviceObject;
    NTSTATUS                Status = STATUS_UNSUCCESSFUL;
    PRFSD_SUPER_BLOCK       rfsd_sb = NULL;
    PRFSD_VCB               Vcb = 0;
    BOOLEAN                 VcbResourceAcquired = FALSE;
    BOOLEAN                 GlobalResourceAcquired = FALSE;
    PIRP                    Irp;
    PIO_STACK_LOCATION      IoStackLocation;
    ULONG                   ChangeCount = 0;
    ULONG                   dwReturn;
    BOOLEAN                 Same;
    NTSTATUS                Protected, Answer;
    ULONG                   Try = 0;

    PAGED_CODE();

    __try {

        ASSERT(IrpContext != NULL);
        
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

        ExAcquireResourceExclusiveLite(
            &RfsdGlobal->Resource,
            TRUE );
        
        GlobalResourceAcquired = TRUE;
        
        Vcb = (PRFSD_VCB) DeviceObject->DeviceExtension;
        
        ASSERT(Vcb != NULL);
        
        ASSERT((Vcb->Identifier.Type == RFSDVCB) &&
            (Vcb->Identifier.Size == sizeof(RFSD_VCB)));

        ExAcquireResourceExclusiveLite(
            &Vcb->MainResource,
            TRUE );
        
        VcbResourceAcquired = TRUE;
        
        if (!FlagOn(Vcb->TargetDeviceObject->Flags | Vcb->Vpb->RealDevice->Flags, DO_VERIFY_VOLUME)) {
            Status = STATUS_SUCCESS;
            __leave;
        }

        if (!IsMounted(Vcb)) {
            Status = STATUS_WRONG_VOLUME;
            __leave;
        }

        dwReturn = sizeof(ULONG);
        Status = RfsdAskDisk(
                Vcb->TargetDeviceObject,
                IOCTL_DISK_CHECK_VERIFY,
                &ChangeCount,
                &dwReturn );
        do {
            Protected = RfsdIsMediaWriteProtected(IrpContext, Vcb->TargetDeviceObject);
        } while (RfsdAskAgain(Protected, &Try));

        Irp = IrpContext->Irp;

        IoStackLocation = IoGetCurrentIrpStackLocation(Irp);
        
        do {
            rfsd_sb = RfsdLoadSuper(Vcb, TRUE, &Answer);
        } while (RfsdAskAgain(Answer, &Try));

        // Not known: Windows will ask again, and nothing that waits to be written is given up
        if (RfsdIsMemoryShort(Status) || RfsdIsMemoryShort(Protected) || RfsdIsMemoryShort(Answer)) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
            __leave;
        }

        // Another ReiserFS volume is not this one: this number is drawn when it is formatted.  A copy of this one
        // has the same: what we write must find the disk as we left it.
        Same = rfsd_sb != NULL && rfsd_sb->s_journal.jp_journal_magic == Vcb->SuperBlock->s_journal.jp_journal_magic;
#if RFSD_JOURNAL_WRITE
        if (Same && Vcb->JournalReady) {
            Answer = RfsdIsSameDisk(Vcb);
            if (RfsdIsMemoryShort(Answer)) {
                Status = Answer;
                __leave;
            }
            Same = NT_SUCCESS(Answer);
            if (Same && NT_SUCCESS(Status)) {
                Vcb->ChangeCount = ChangeCount;
            }
        } else
#endif
        if (NT_SUCCESS(Status) && ChangeCount != Vcb->ChangeCount) {
            Same = FALSE;
        }
        if (Same) {
            ClearFlag(Vcb->TargetDeviceObject->Flags, DO_VERIFY_VOLUME);
            ClearFlag(Vcb->Vpb->RealDevice->Flags, DO_VERIFY_VOLUME);       // It refuses every read until then

            if (Protected == STATUS_MEDIA_WRITE_PROTECTED) {
                SetFlag(Vcb->Flags, VCB_WRITE_PROTECTED);
            } else {
                ClearFlag(Vcb->Flags, VCB_WRITE_PROTECTED);
            }
                
            RfsdPrint((DBG_INFO, "RfsdVerifyVolume: Volume verify succeeded.\n"));

            Status = STATUS_SUCCESS;
        } else {
            Status = STATUS_WRONG_VOLUME;

#if RFSD_JOURNAL_WRITE
            RfsdAbandonWriting(Vcb);
#endif
            RfsdPurgeVolume(Vcb, FALSE);
             
            SetFlag(Vcb->Flags, VCB_DISMOUNT_PENDING);
            
            ClearFlag(Vcb->TargetDeviceObject->Flags, DO_VERIFY_VOLUME);
            ClearFlag(Vcb->Vpb->RealDevice->Flags, DO_VERIFY_VOLUME);
            
            RfsdPrint((DBG_INFO, "RfsdVerifyVolume: Volume verify failed.\n"));
        }

    } __finally {

        if (rfsd_sb)
            ExFreePool(rfsd_sb);

        if (VcbResourceAcquired) {
            ExReleaseResourceForThreadLite(
                &Vcb->MainResource,
                ExGetCurrentResourceThread()
                );
        }

        if (GlobalResourceAcquired) {
            ExReleaseResourceForThreadLite(
                &RfsdGlobal->Resource,
                ExGetCurrentResourceThread() );
        }
        
        if (!IrpContext->ExceptionInProgress) {
            RfsdCompleteIrpContext(IrpContext,  Status);
        }
    }
    
    return Status;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdIsVolumeMounted (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PAGED_CODE();

    ASSERT(IrpContext);

    ASSERT((IrpContext->Identifier.Type == RFSDICX) &&
           (IrpContext->Identifier.Size == sizeof(RFSD_IRP_CONTEXT)));

    return RfsdVerifyVolume(IrpContext);
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdDismountVolume (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PDEVICE_OBJECT  DeviceObject;
    NTSTATUS        Status = STATUS_UNSUCCESSFUL;
    PRFSD_VCB       Vcb = 0;
    PDEVICE_OBJECT  Target = NULL;
    BOOLEAN         VcbResourceAcquired = FALSE;

    PAGED_CODE();

    __try {

        ASSERT(IrpContext != NULL);
        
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

        Target = Vcb->TargetDeviceObject;
        FsRtlNotifyVolumeEvent(IrpContext->FileObject, FSRTL_VOLUME_DISMOUNT);

#if RFSD_JOURNAL_WRITE
        RfsdPauseTrims(Vcb);
#endif
        ExAcquireResourceExclusiveLite(
            &Vcb->MainResource,
            TRUE );
        
        VcbResourceAcquired = TRUE;
#if RFSD_JOURNAL_WRITE
        RfsdSuspendWriting(Vcb, TRUE);
        RfsdAllowTrims(Vcb);
#endif

        if ( IsFlagOn(Vcb->Flags, VCB_DISMOUNT_PENDING)) {
            Status = STATUS_VOLUME_DISMOUNTED;
            __leave;
        }

/*        
        if (!FlagOn(Vcb->Flags, VCB_VOLUME_LOCKED)) {
            RfsdPrint((DBG_ERROR, "RfsdDismount: Volume is not locked.\n"));
            
            Status = STATUS_ACCESS_DENIED;
           
            __leave;
        }
*/
        //
        // A tool locks the volume, dismounts it, then writes on the disk through the
        // same handle.  Nobody may mount the volume before it has finished: it is
        // dismounted when it is unlocked, or when the handle is closed.
        //
        if (IsFlagOn(Vcb->Flags, VCB_VOLUME_LOCKED) && Vcb->LockFile == IrpContext->FileObject) {
            InterlockedOr((LONG *) &Vcb->Flags, VCB_RAW_WRITTEN);
            RfsdSetVpbFlag(Vcb->Vpb, VPB_DIRECT_WRITES_ALLOWED);
            Status = STATUS_SUCCESS;
            __leave;
        }

        ExReleaseResourceForThreadLite(
                &Vcb->MainResource,
                ExGetCurrentResourceThread() );

        VcbResourceAcquired = FALSE;

        RfsdCheckDismount(IrpContext, Vcb, TRUE);

        RfsdPrint((DBG_INFO, "RfsdDismount: Volume dismount pending.\n"));

        Status = STATUS_SUCCESS;

    } __finally {

        if (VcbResourceAcquired) {
            ExReleaseResourceForThreadLite(
                &Vcb->MainResource,
                ExGetCurrentResourceThread()
                );
        }

        // What is below, such as BitLocker, is told that the volume is free
        if (Target) {
            FsRtlDismountComplete(Target, Status);
        }
        
        if (!IrpContext->ExceptionInProgress) {
            RfsdCompleteIrpContext(IrpContext,  Status);
        }
    }
    
    return Status;
}

__drv_mustHoldCriticalRegion
BOOLEAN
RfsdCheckDismount (
    IN PRFSD_IRP_CONTEXT IrpContext,
    IN PRFSD_VCB         Vcb,
    IN BOOLEAN           bForce   )
{
    KIRQL   Irql;
    PVPB    Vpb = Vcb->Vpb;
    PVPB    NewVpb;
    BOOLEAN bDismounted = FALSE;
    BOOLEAN bFree = FALSE;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(IrpContext);

    NewVpb = ExAllocatePoolWithTag(NonPagedPool, sizeof(VPB), RFSD_POOL_TAG);
    if (!NewVpb) {
        return FALSE;
    }

    ExAcquireResourceExclusiveLite(
        &RfsdGlobal->Resource, TRUE );

    ExAcquireResourceExclusiveLite(
        &Vcb->MainResource, TRUE );

    if (bForce) {

        //
        // What the cache keeps of closed files would hold the volume, and the disk
        // below, long after the dismount.
        //

#if RFSD_JOURNAL_WRITE
        Vcb->NoAhead = TRUE;        // Nor may a program still fill the cache behind the purge: see RfsdWriteFile
#endif
        RfsdPurgeVolume(Vcb, FALSE);
    }

    if (bForce || Vcb->ReferenceCount == 0) {

        //
        // The device gets a new, unmounted Vpb: the next open mounts the volume
        // again. Handles opened before keep the old Vpb, and the Vcb, until the
        // last one is closed.
        //

        IoAcquireVpbSpinLock (&Irql);

#pragma prefast( suppress: 28175, "allowed in file system drivers" )
        if (Vpb->RealDevice->Vpb == Vpb) {
            RtlZeroMemory(NewVpb, sizeof(VPB));
            NewVpb->Type = IO_TYPE_VPB;
            NewVpb->Size = sizeof(VPB);
            NewVpb->RealDevice = Vpb->RealDevice;
            NewVpb->Flags = Vpb->Flags & VPB_REMOVE_PENDING;
#pragma prefast( suppress: 28175, "allowed in file system drivers" )
            Vpb->RealDevice->Vpb = NewVpb;
            NewVpb = NULL;
        }

        IoReleaseVpbSpinLock(Irql);

        SetFlag(Vcb->Flags, VCB_DISMOUNT_PENDING);
        bDismounted = TRUE;

        bFree = RfsdDetachVcb(Vcb, 0);
    }

    ExReleaseResourceForThreadLite(
        &Vcb->MainResource,
        ExGetCurrentResourceThread() );

    ExReleaseResourceForThreadLite(
        &RfsdGlobal->Resource,
        ExGetCurrentResourceThread() );

    if (NewVpb) {
        ExFreePool(NewVpb);
    }

    if (bFree) {
        RfsdFreeVcb(Vcb);
    }

    return bDismounted;
}

//
// Take a dismounted Vcb out of service if nothing uses it any more. The caller
// holds RfsdGlobal->Resource and, on TRUE, must call RfsdFreeVcb.
//
// InFlight is the number of Vpb references the I/O manager holds for the request
// being processed: 1 for IRP_MJ_CREATE and IRP_MJ_CLOSE, 0 otherwise. It must be
// called before that request is completed.
//

BOOLEAN
RfsdDetachVcb (
    IN PRFSD_VCB         Vcb,
    IN LONG              InFlight )
{
    KIRQL   Irql;
    PVPB    Vpb = Vcb->Vpb;
    BOOLEAN bFree = FALSE;

    IoAcquireVpbSpinLock (&Irql);

    //
    // Two references are ours: the one taken by the mount and StreamObj.
    //

#pragma prefast( suppress: 28175, "allowed in file system drivers" )
    if (IsFlagOn(Vcb->Flags, VCB_DISMOUNT_PENDING) &&
        Vcb->ReferenceCount == 0 &&
        Vpb->DeviceObject == Vcb->DeviceObject &&
        Vpb->RealDevice->Vpb != Vpb &&
        (LONG)Vpb->ReferenceCount <= 2 + InFlight) {

        ClearFlag(Vpb->Flags, VPB_MOUNTED);
        ClearFlag(Vpb->Flags, VPB_LOCKED);
        Vpb->DeviceObject = NULL;
        bFree = TRUE;
    }

    IoReleaseVpbSpinLock(Irql);

    if (bFree) {
        RfsdRemoveVcb(Vcb);
    }

    return bFree;
}

//
// These routines hold a spin lock: they must not be in a pageable section.
//

VOID
RfsdSetVpbDevice (IN PVPB Vpb, IN PDEVICE_OBJECT DeviceObject)
{
    KIRQL   Irql;

    IoAcquireVpbSpinLock (&Irql);
    Vpb->DeviceObject = DeviceObject;
    IoReleaseVpbSpinLock(Irql);
}

VOID
RfsdReferenceVpb (IN PVPB Vpb)
{
    KIRQL   Irql;

    IoAcquireVpbSpinLock (&Irql);
    Vpb->ReferenceCount++;
    IoReleaseVpbSpinLock(Irql);
}

//
// Drop the Vpb reference taken by the mount, once the Vcb is gone.
//

VOID
RfsdReleaseVpb (IN PVPB Vpb)
{
    KIRQL   Irql;
    BOOLEAN bFree;

    IoAcquireVpbSpinLock (&Irql);
    Vpb->ReferenceCount--;
#pragma prefast( suppress: 28175, "allowed in file system drivers" )
    bFree = (Vpb->ReferenceCount == 0 && Vpb->RealDevice->Vpb != Vpb);
    IoReleaseVpbSpinLock(Irql);

    //
    // Otherwise the I/O manager frees it with the last reference.
    //

    if (bFree) {
        ExFreePool(Vpb);
    }
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdPurgeVolume (IN PRFSD_VCB Vcb,
                 IN BOOLEAN  FlushBeforePurge )
{
    PRFSD_FCB       Fcb;
    LIST_ENTRY      FcbList;
    PLIST_ENTRY     ListEntry;
    PFCB_LIST_ENTRY FcbListEntry;
    ULONG           Tries = 0;
    NTSTATUS        Status = STATUS_SUCCESS, FileStatus;

    PAGED_CODE();

    __try {

        ASSERT(Vcb != NULL);
        
        ASSERT((Vcb->Identifier.Type == RFSDVCB) &&
            (Vcb->Identifier.Size == sizeof(RFSD_VCB)));
        
        if ( IsFlagOn(Vcb->Flags, VCB_READ_ONLY) ||
             IsFlagOn(Vcb->Flags, VCB_WRITE_PROTECTED)) {
            FlushBeforePurge = FALSE;
        }

        // The cache can keep the last file of a volume dismounted earlier: its close, from here, would free the Vcb
        // under us and our caller.  Whoever looks at the dismounted volumes next frees it: see RfsdCheckDismount.
        Vcb->ReferenceCount++;

        FcbListEntry= NULL;
        InitializeListHead(&FcbList);
        
        for (ListEntry = Vcb->FcbList.Flink;
             ListEntry != &Vcb->FcbList;
             ListEntry = ListEntry->Flink  ) {

            Fcb = CONTAINING_RECORD(ListEntry, RFSD_FCB, Next);

            Fcb->ReferenceCount++;

            RfsdPrint((DBG_INFO, "RfsdPurgeVolume: %s refercount=%xh\n", Fcb->AnsiFileName.Buffer, Fcb->ReferenceCount));
            
            FcbListEntry = ExAllocatePoolWithTag(PagedPool, sizeof(FCB_LIST_ENTRY), RFSD_POOL_TAG);

            if (FcbListEntry) {

                FcbListEntry->Fcb = Fcb;
            
                InsertTailList(&FcbList, &FcbListEntry->Next);
            } else {
                Fcb->ReferenceCount--;
                RfsdPrint((DBG_ERROR, "RfsdPurgeVolume: Error allocating FcbListEntry ...\n"));
            }
        }
        
        while (!IsListEmpty(&FcbList)) {

            ListEntry = RemoveHeadList(&FcbList);
            
            FcbListEntry = CONTAINING_RECORD(ListEntry, FCB_LIST_ENTRY, Next);
            
            Fcb = FcbListEntry->Fcb;

            if (ExAcquireResourceExclusiveLite(
                &Fcb->MainResource,
                TRUE )) {

                FileStatus = RfsdPurgeFile(Fcb, FlushBeforePurge);
                if (NT_SUCCESS(Status)) {
                    Status = FileStatus;        // The first file that the disk refused, and that stays in the cache
                }

                // Windows can hold a page of a closed file for a moment.  A little time for the whole volume, no more:
                // a file that stays in the cache keeps its Fcb, and the Vcb
                while (NT_SUCCESS(FileStatus) && Fcb->CacheEnd > 0 && !Fcb->OpenHandleCount && Fcb->SectionObject.DataSectionObject && Tries < 100) {
                    LARGE_INTEGER Delay;

                    Delay.QuadPart = -10 * 10000;       // 10 ms
                    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
                    Tries++;
                    RfsdPurgeCache(Fcb);
                }

                if (!Fcb->OpenHandleCount && Fcb->ReferenceCount == 1) {
                    RemoveEntryList(&Fcb->Next);
                    RfsdFreeFcb(Fcb);
                } else {
                    // Give back the reference taken above.
                    Fcb->ReferenceCount--;
                    ExReleaseResourceForThreadLite(
                        &Fcb->MainResource,
                        ExGetCurrentResourceThread());
                }
            }
           
            ExFreePool(FcbListEntry);
        }

        if (FlushBeforePurge) {
            ExAcquireSharedStarveExclusive(&Vcb->PagingIoResource, TRUE);
            ExReleaseResourceLite(&Vcb->PagingIoResource);

            CcFlushCache(&Vcb->SectionObject, NULL, 0, NULL);
        }

        if (Vcb->SectionObject.ImageSectionObject) {
            MmFlushImageSection(&Vcb->SectionObject, MmFlushForWrite);
        }
    
        if (Vcb->SectionObject.DataSectionObject) {
            RfsdPurgeRange(&Vcb->SectionObject, 0, Vcb->Header.AllocationSize.QuadPart);
        }

        Vcb->ReferenceCount--;
        
        RfsdPrint((DBG_INFO, "RfsdPurgeVolume: Volume flushed and purged.\n"));

    } __finally {
        // Nothing
    }

    return Status;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdPurgeFile ( IN PRFSD_FCB Fcb,
                IN BOOLEAN  FlushBeforePurge )
{
    PAGED_CODE();

    ASSERT(Fcb != NULL);
        
    ASSERT((Fcb->Identifier.Type == RFSDFCB) &&
        (Fcb->Identifier.Size == sizeof(RFSD_FCB)));

    // The disk may be gone: what waited in the cache is then lost, and must not be so in silence
    if( IsFlagOn(Fcb->Flags, FCB_AHEAD) ||
        (!IsFlagOn(Fcb->Vcb->Flags, VCB_READ_ONLY) && FlushBeforePurge &&
         !IsFlagOn(Fcb->Vcb->Flags, VCB_WRITE_PROTECTED))) {

        RfsdPrint((DBG_INFO, "RfsdPurgeFile: CcFlushCache on %s.\n", 
                             Fcb->AnsiFileName.Buffer));

        ExAcquireSharedStarveExclusive(&Fcb->PagingIoResource, TRUE);
        ExReleaseResourceLite(&Fcb->PagingIoResource);

        if (!NT_SUCCESS(RfsdFlushContents(Fcb)) && FlushBeforePurge) {
            return STATUS_IO_DEVICE_ERROR;
        }

        ClearFlag(Fcb->Flags, FCB_FILE_MODIFIED);
    }
    
    if (Fcb->SectionObject.ImageSectionObject) {

        RfsdPrint((DBG_INFO, "RfsdPurgeFile: MmFlushImageSection on %s.\n", 
                             Fcb->AnsiFileName.Buffer));
    
        MmFlushImageSection(&Fcb->SectionObject, MmFlushForWrite);
    }
    
    if (Fcb->SectionObject.DataSectionObject) {

        RfsdPrint((DBG_INFO, "RfsdPurgeFile: CcPurgeCacheSection on %s.\n",
                             Fcb->AnsiFileName.Buffer));

        RfsdPurgeCache(Fcb);
    }

    return STATUS_SUCCESS;
}

__drv_mustHoldCriticalRegion
NTSTATUS
RfsdFileSystemControl (IN PRFSD_IRP_CONTEXT IrpContext)
{
    NTSTATUS    Status;

    PAGED_CODE();

    ASSERT(IrpContext);
    
    ASSERT((IrpContext->Identifier.Type == RFSDICX) &&
        (IrpContext->Identifier.Size == sizeof(RFSD_IRP_CONTEXT)));
    
    switch (IrpContext->MinorFunction) {

        case IRP_MN_USER_FS_REQUEST:
            Status = RfsdUserFsRequest(IrpContext);
            break;
        
        case IRP_MN_MOUNT_VOLUME:
            Status = RfsdMountVolume(IrpContext);
            break;
        
        case IRP_MN_VERIFY_VOLUME:
            Status = RfsdVerifyVolume(IrpContext);
            break;
        
        default:

            RfsdPrint((DBG_ERROR, "RfsdFilsSystemControl: Invalid Device Request.\n"));
            Status = STATUS_INVALID_DEVICE_REQUEST;
            RfsdCompleteIrpContext(IrpContext,  Status);
    }
    
    return Status;
}
