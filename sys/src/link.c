/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             link.c
 * PURPOSE:          Show the symbolic links of ReiserFS as those of Windows.
 *
 * On disk, a symbolic link is a small file that holds the path of its target.  Windows
 * wants a reparse point.  The driver never follows a link to open a file: it gives the
 * target to the I/O manager, which starts again from there.  The I/O manager is also what
 * stops a loop, and what refuses a path that goes above the root of the volume.
 *
 * A Linux target that starts with "/" is taken from the root of this volume.
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"

/* DEFINITIONS **************************************************************/

#define LINK_MAX_TARGET     4096        // As Linux
#define LINK_MAX_FOLLOWED   40          // As Linux

#define LINK_HEADER_SIZE    FIELD_OFFSET(REPARSE_DATA_BUFFER, SymbolicLinkReparseBuffer.PathBuffer)

static NTSTATUS RfsdReadLink(IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Key, IN PRFSD_INODE Inode, OUT POEM_STRING Target);
static BOOLEAN RfsdNextComponent(IN OUT POEM_STRING Path, OUT POEM_STRING Component);
static BOOLEAN RfsdTargetIsDirectory(IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Directory, IN PRFSD_KEY_IN_MEMORY Key, IN PRFSD_INODE Inode);

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdReadLink)
#pragma alloc_text(PAGE, RfsdNextComponent)
#pragma alloc_text(PAGE, RfsdTargetIsDirectory)
#pragma alloc_text(PAGE, RfsdLinkAttributes)
#pragma alloc_text(PAGE, RfsdBuildReparsePoint)
#pragma alloc_text(PAGE, RfsdGetReparsePoint)
#endif

/* FUNCTIONS ****************************************************************/

/* The path that the link holds.  The caller frees the buffer. */
static NTSTATUS
RfsdReadLink (IN PRFSD_VCB Vcb, IN PRFSD_KEY_IN_MEMORY Key, IN PRFSD_INODE Inode, OUT POEM_STRING Target)
{
    NTSTATUS    Status;
    ULONG       Length;
    ULONG       Returned = 0;

    PAGED_CODE();

    Target->Buffer = NULL;

    if (Inode->i_size == 0 || Inode->i_size > LINK_MAX_TARGET) {
        return STATUS_IO_REPARSE_DATA_INVALID;
    }
    Length = (ULONG) Inode->i_size;

    Target->Buffer = ExAllocatePoolWithTag(PagedPool, Length, RFSD_POOL_TAG);
    if (!Target->Buffer) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Status = RfsdReadInode(NULL, Vcb, Key, Inode, 0, Target->Buffer, Length, &Returned);
    if (NT_SUCCESS(Status) && Returned != Length) {
        RfsdReportDamage(Vcb);
        Status = STATUS_FILE_CORRUPT_ERROR;
    }
    if (!NT_SUCCESS(Status)) {
        ExFreePool(Target->Buffer);
        Target->Buffer = NULL;
        return Status;
    }

    Target->MaximumLength = (USHORT) Length;
    Target->Length = RfsdStringLength(Target->Buffer, (USHORT) Length);
    return STATUS_SUCCESS;
}

/* Takes the first name off the path.  FALSE at the end. */
static BOOLEAN
RfsdNextComponent (IN OUT POEM_STRING Path, OUT POEM_STRING Component)
{
    PAGED_CODE();

    while (Path->Length && Path->Buffer[0] == '/') {
        Path->Buffer++;
        Path->Length--;
    }

    Component->Buffer = Path->Buffer;
    Component->Length = 0;
    while (Path->Length && Path->Buffer[0] != '/') {
        Path->Buffer++;
        Path->Length--;
        Component->Length++;
    }
    Component->MaximumLength = Component->Length;

    return Component->Length != 0;
}

#define IS_DOT(Name)        ((Name).Length == 1 && (Name).Buffer[0] == '.')
#define IS_DOT_DOT(Name)    ((Name).Length == 2 && (Name).Buffer[0] == '.' && (Name).Buffer[1] == '.')

/*
 * Windows has two kinds of symbolic links, to a file and to a directory, and Explorer only
 * enters the second kind.  Linux does not record it, so look at the target.  A link that is
 * broken, loops or leaves the volume counts as a link to a file.
 */
static BOOLEAN
RfsdTargetIsDirectory (
    IN PRFSD_VCB            Vcb,
    IN PRFSD_KEY_IN_MEMORY  Directory,      // The one that holds the link
    IN PRFSD_KEY_IN_MEMORY  Key,
    IN PRFSD_INODE          Inode)
{
    typedef struct _LINK_WALK {             // Too large for the stack
        RFSD_MCB            Here;           // Only its key is used
        RFSD_INODE          Inode;
        RFSD_DENTRY_HEAD    Entry;
        CHAR                Path[2 * LINK_MAX_TARGET];
        CHAR                Next[2 * LINK_MAX_TARGET];
        WCHAR               Name[RFSD_NAME_LEN + 1];
    } LINK_WALK, *PLINK_WALK;

    PLINK_WALK          Walk;
    OEM_STRING          Target, Rest, Component;
    UNICODE_STRING      Name, Found;
    RFSD_KEY_IN_MEMORY  Current = *Key;
    ULONG               Followed = 0;
    ULONG               Index;
    BOOLEAN             IsDirectory = FALSE;
    BOOLEAN             IsLink;

    PAGED_CODE();

    Walk = ExAllocatePoolWithTag(PagedPool, sizeof(LINK_WALK), RFSD_POOL_TAG);
    if (!Walk) {
        return FALSE;
    }
    RtlZeroMemory(&Walk->Here, sizeof(Walk->Here));
    Walk->Here.Key = *Directory;
    Walk->Inode = *Inode;
    RtlZeroMemory(&Rest, sizeof(Rest));

    for (;;) {

        // Current is a link: put its target in front of what remains of the path
        if (++Followed > LINK_MAX_FOLLOWED || !NT_SUCCESS(RfsdReadLink(Vcb, &Current, &Walk->Inode, &Target))) {
            break;
        }
        if (Target.Length + 1 + Rest.Length > sizeof(Walk->Next)) {
            ExFreePool(Target.Buffer);
            break;
        }
        RtlCopyMemory(Walk->Next, Target.Buffer, Target.Length);
        Walk->Next[Target.Length] = '/';
        RtlCopyMemory(Walk->Next + Target.Length + 1, Rest.Buffer, Rest.Length);
        Rest.Length = Rest.MaximumLength = (USHORT) (Target.Length + 1 + Rest.Length);
        RtlCopyMemory(Walk->Path, Walk->Next, Rest.Length);
        Rest.Buffer = Walk->Path;
        ExFreePool(Target.Buffer);

        if (Rest.Buffer[0] == '/') {
            Walk->Here.Key = Vcb->McbTree->Key;
        }

        // Go down from directory to directory, until another link or the end
        for (IsLink = FALSE; ; ) {
            if (!RfsdNextComponent(&Rest, &Component)) {
                IsDirectory = TRUE;
                break;
            }
            if (IS_DOT(Component)) {
                continue;
            }
            if (IS_DOT_DOT(Component) && RFSD_IS_ROOT_KEY(Walk->Here.Key)) {
                break;
            }

            Name.Buffer = Walk->Name;
            Name.MaximumLength = sizeof(Walk->Name);
            Name.Length = 0;
            if (RfsdOEMToUnicodeSize(&Component) > Name.MaximumLength ||
                !NT_SUCCESS(RfsdOEMToUnicode(&Name, &Component))) {
                break;
            }

            Index = 0;
            if (!NT_SUCCESS(RfsdScanDir(Vcb, &Walk->Here, &Name, &Index, &Walk->Entry, &Found))) {
                break;
            }
            ExFreePool(Found.Buffer);

            RtlZeroMemory(&Current, sizeof(Current));
            Current.k_dir_id = Walk->Entry.deh_dir_id;
            Current.k_objectid = Walk->Entry.deh_objectid;
            if (!RfsdLoadInode(Vcb, &Current, &Walk->Inode)) {
                break;
            }
            IsLink = S_ISLNK(Walk->Inode.i_mode);
            if (!S_ISDIR(Walk->Inode.i_mode)) {
                break;
            }
            Walk->Here.Key = Current;
        }

        if (!IsLink) {
            break;
        }
    }

    ExFreePool(Walk);
    return IsDirectory;
}

/* What to add to the attributes of a file: nothing unless it is a symbolic link. */
ULONG
RfsdLinkAttributes (
    IN PRFSD_VCB            Vcb,
    IN PRFSD_KEY_IN_MEMORY  Directory,
    IN PRFSD_KEY_IN_MEMORY  Key,
    IN PRFSD_INODE          Inode)
{
    PAGED_CODE();

    if (!S_ISLNK(Inode->i_mode)) {
        return 0;
    }
    return FILE_ATTRIBUTE_REPARSE_POINT |
           (RfsdTargetIsDirectory(Vcb, Directory, Key, Inode) ? FILE_ATTRIBUTE_DIRECTORY : 0);
}

/* The link as Windows describes it.  The caller, or the I/O manager, frees Data. */
NTSTATUS
RfsdBuildReparsePoint (
    IN PRFSD_VCB                Vcb,
    IN PRFSD_KEY_IN_MEMORY      Key,
    IN PRFSD_INODE              Inode,
    OUT PREPARSE_DATA_BUFFER *  Data,
    OUT PULONG                  Size)
{
    PREPARSE_DATA_BUFFER    Reparse = NULL;
    OEM_STRING              Target, Rest, Component;
    UNICODE_STRING          Path, Name;
    NTSTATUS                Status;

    PAGED_CODE();

    *Data = NULL;
    *Size = 0;

    if (!S_ISLNK(Inode->i_mode)) {
        return STATUS_NOT_A_REPARSE_POINT;
    }

    Status = RfsdReadLink(Vcb, Key, Inode, &Target);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    // In UTF-16, a name never has more characters than it has bytes on the disk
    Path.MaximumLength = (USHORT) ((Target.Length + 2) * sizeof(WCHAR));
    Path.Length = 0;
    Reparse = ExAllocatePoolWithTag(PagedPool, LINK_HEADER_SIZE + Path.MaximumLength, RFSD_POOL_TAG);
    if (!Reparse) {
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto errorout;
    }
    RtlZeroMemory(Reparse, LINK_HEADER_SIZE + Path.MaximumLength);
    Path.Buffer = Reparse->SymbolicLinkReparseBuffer.PathBuffer;

    Rest = Target;
    if (Rest.Length && Rest.Buffer[0] == '/') {
        Path.Buffer[0] = L'\\';
        Path.Length = sizeof(WCHAR);
    }

    while (RfsdNextComponent(&Rest, &Component)) {
        if (Path.Length > sizeof(WCHAR) || (Path.Length && Path.Buffer[0] != L'\\')) {
            Path.Buffer[Path.Length / sizeof(WCHAR)] = L'\\';
            Path.Length += sizeof(WCHAR);
        }
        Name.Buffer = Path.Buffer + Path.Length / sizeof(WCHAR);
        Name.MaximumLength = Path.MaximumLength - Path.Length;
        Name.Length = 0;
        Status = RfsdOEMToUnicode(&Name, &Component);
        if (!NT_SUCCESS(Status)) {
            goto errorout;
        }
        Path.Length += Name.Length;
    }

    if (Path.Length == 0) {
        Status = STATUS_IO_REPARSE_DATA_INVALID;
        goto errorout;
    }

    // "Relative" covers a path from the root of the volume, as "mklink link \folder" does
    Reparse->ReparseTag = IO_REPARSE_TAG_SYMLINK;
    Reparse->ReparseDataLength = (USHORT) (LINK_HEADER_SIZE - REPARSE_DATA_BUFFER_HEADER_SIZE + Path.Length);
    Reparse->SymbolicLinkReparseBuffer.SubstituteNameLength = Path.Length;
    Reparse->SymbolicLinkReparseBuffer.PrintNameLength = Path.Length;
    Reparse->SymbolicLinkReparseBuffer.Flags = SYMLINK_FLAG_RELATIVE;

    *Data = Reparse;
    *Size = LINK_HEADER_SIZE + Path.Length;
    Status = STATUS_SUCCESS;

errorout:

    ExFreePool(Target.Buffer);
    if (Reparse && !NT_SUCCESS(Status)) {
        ExFreePool(Reparse);
    }
    return Status;
}

/* FSCTL_GET_REPARSE_POINT */
__drv_mustHoldCriticalRegion
NTSTATUS
RfsdGetReparsePoint (IN PRFSD_IRP_CONTEXT IrpContext)
{
    PIRP                    Irp = IrpContext->Irp;
    PIO_STACK_LOCATION      IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PRFSD_FCB               Fcb = (PRFSD_FCB) IrpSp->FileObject->FsContext;
    ULONG                   Length = IrpSp->Parameters.FileSystemControl.OutputBufferLength;
    PREPARSE_DATA_BUFFER    Data;
    ULONG                   Size;
    NTSTATUS                Status;

    PAGED_CODE();

    Irp->IoStatus.Information = 0;

    if (!Fcb || Fcb->Identifier.Type != RFSDFCB) {
        Status = STATUS_INVALID_PARAMETER;
    } else if (!Irp->AssociatedIrp.SystemBuffer || Length < (ULONG) REPARSE_DATA_BUFFER_HEADER_SIZE) {
        Status = STATUS_BUFFER_TOO_SMALL;
    } else {
        Status = RfsdBuildReparsePoint(Fcb->Vcb, &Fcb->RfsdMcb->Key, Fcb->Inode, &Data, &Size);
        if (NT_SUCCESS(Status)) {
            if (Size > Length) {
                Size = Length;
                Status = STATUS_BUFFER_OVERFLOW;
            }
            RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer, Data, Size);
            Irp->IoStatus.Information = Size;
            ExFreePool(Data);
        }
    }

    RfsdCompleteIrpContext(IrpContext, Status);
    return Status;
}
