/*
 * Changer la taille d'un volume ReiserFS monte et de sa partition. Voir resize.h.
 *
 * Plus grand : la partition d'abord, puis le volume. Plus petit : le volume d'abord, et la partition seulement quand
 * il est fini. Une coupure entre les deux laisse un volume plus petit que sa partition : rien n'est perdu, et refaire
 * la meme demande finit le travail.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <stdlib.h>
#include <string.h>
#include "resize.h"
#include "../../sys/inc/rfsdopt.h"

#define MIB (1024ULL * 1024)

typedef struct {
    DWORD       disk, number;
    ULONGLONG   start, length, largest;
} PARTITION;

static DWORD control(HANDLE h, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
    DWORD size = 0;

    return DeviceIoControl(h, code, in, in_size, out, out_size, &size, NULL) ? 0 : GetLastError() ? GetLastError() : ERROR_GEN_FAILURE;
}

static ULONGLONG length_of(HANDLE volume)
{
    GET_LENGTH_INFORMATION length = { 0 };

    return control(volume, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &length, sizeof(length)) ? 0 : (ULONGLONG) length.Length.QuadPart;
}

static HANDLE open_disk(DWORD disk)
{
    wchar_t name[32] = L"\\\\.\\PhysicalDrive";

    _ultow_s(disk, name + 17, 12, 10);
    return CreateFileW(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
}

/* BitLocker range ses propres zones dans la partition, et les retrouve par leur place. */
static BOOL is_bitlocker(HANDLE disk, ULONGLONG start)
{
    LARGE_INTEGER place = { .QuadPart = (LONGLONG) start };
    BYTE *sector = VirtualAlloc(NULL, 4096, MEM_COMMIT, PAGE_READWRITE);
    DWORD size = 0;
    BOOL is = !sector || !SetFilePointerEx(disk, place, NULL, FILE_BEGIN) || !ReadFile(disk, sector, 4096, &size, NULL) || size != 4096 ||
              !memcmp(sector + 3, "-FVE-FS-", 8) || !memcmp(sector + 3, "MSWIN4.1", 8);     /* Le second : BitLocker To Go */

    if (sector) VirtualFree(sector, 0, MEM_RELEASE);
    return is;
}

/* La partition du volume, et jusqu'ou elle peut aller. */
static DWORD find_partition(HANDLE volume, PARTITION *p, DWORD *kind)
{
    VOLUME_DISK_EXTENTS extents = { 0 };
    DRIVE_LAYOUT_INFORMATION_EX *layout;
    DWORD room = sizeof(*layout) + 256 * sizeof(PARTITION_INFORMATION_EX), error, i;
    ULONGLONG end;
    HANDLE disk;
    BOOL found = FALSE;

    error = control(volume, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, &extents, sizeof(extents));
    *kind = RESIZE_UNKNOWN;
    if (error == ERROR_MORE_DATA) return 0;                                 /* Plusieurs morceaux */
    if (error && error != ERROR_INVALID_FUNCTION && error != ERROR_NOT_SUPPORTED && error != ERROR_INVALID_PARAMETER) return error;
    if (error || extents.NumberOfDiskExtents == 0) {
        *kind = RESIZE_NO_PARTITION;
        return 0;
    }
    if (extents.NumberOfDiskExtents != 1) return 0;
    p->disk = extents.Extents[0].DiskNumber;
    p->start = (ULONGLONG) extents.Extents[0].StartingOffset.QuadPart;

    layout = calloc(1, room);
    if (!layout) return ERROR_NOT_ENOUGH_MEMORY;
    disk = open_disk(p->disk);
    if (disk == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        free(layout);
        return error;
    }
    error = control(disk, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, NULL, 0, layout, room);
    if (!error) {
        /* La derniere place utilisable du disque */
        end = length_of(disk);
        if (layout->PartitionStyle == PARTITION_STYLE_GPT) {
            end = (ULONGLONG) (layout->Gpt.StartingUsableOffset.QuadPart + layout->Gpt.UsableLength.QuadPart);
        } else if (layout->PartitionStyle == PARTITION_STYLE_MBR) {
            end = min(end, 0xFFFFFFFFULL * 512);                            /* Des nombres de secteurs de 32 bits */
        } else {
            end = 0;
        }
        for (i = 0; i < layout->PartitionCount; i++) {
            const PARTITION_INFORMATION_EX *e = &layout->PartitionEntry[i];

            if (e->PartitionLength.QuadPart == 0) continue;
            if ((ULONGLONG) e->StartingOffset.QuadPart == p->start && e->PartitionLength.QuadPart == extents.Extents[0].ExtentLength.QuadPart &&
                !(layout->PartitionStyle == PARTITION_STYLE_MBR && i >= 4)) {      /* Pas une partition logique */
                found = e->PartitionNumber != 0;
                p->number = e->PartitionNumber;
                p->length = (ULONGLONG) e->PartitionLength.QuadPart;
            } else if ((ULONGLONG) e->StartingOffset.QuadPart > p->start) {
                end = min(end, (ULONGLONG) e->StartingOffset.QuadPart);
            }
        }
        if (found && end >= p->start + p->length && !is_bitlocker(disk, p->start)) {
            *kind = RESIZE_PARTITION;
            p->largest = max(p->length, (end - p->start) / MIB * MIB);
        }
    }
    CloseHandle(disk);
    free(layout);
    return error;
}

/* Attend que le volume ait la nouvelle taille de sa partition. */
static DWORD change_partition(HANDLE volume, const PARTITION *p, ULONGLONG length)
{
    DISK_GROW_PARTITION grow = { 0 };
    HANDLE disk = open_disk(p->disk);
    DWORD error;
    int i;

    if (disk == INVALID_HANDLE_VALUE) return GetLastError();
    grow.PartitionNumber = p->number;
    grow.BytesToGrow.QuadPart = (LONGLONG) (length - length_of(volume));
    error = grow.BytesToGrow.QuadPart ? control(disk, IOCTL_DISK_GROW_PARTITION, &grow, sizeof(grow), NULL, 0) : 0;
    if (!error) {
        control(disk, IOCTL_DISK_UPDATE_PROPERTIES, NULL, 0, NULL, 0);
        for (i = 0; i < 100 && length_of(volume) != length; i++) Sleep(100);
        if (length_of(volume) != length) error = ERROR_TIMEOUT;
    }
    CloseHandle(disk);
    return error;
}

/* 0 bloc : toute la partition */
static DWORD change_volume(HANDLE volume, ULONG blocks, RESIZE_PROGRESS progress, void *context)
{
    RFSD_OPTIMIZE o = { 0 };
    DWORD error;

    o.Action = RFSD_OPTIMIZE_RESIZE;
    o.Block = blocks;
    while (!o.Done) {
        error = control(volume, FSCTL_RFSD_OPTIMIZE, &o, sizeof(o), &o, sizeof(o));
        if (error) return error;
        if (!o.Done && progress && !progress(context, o.Moved)) return ERROR_CANCELLED;
    }
    return 0;
}

static HANDLE open_volume(const wchar_t *name)
{
    return CreateFileW(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
}

static DWORD query(HANDLE volume, RESIZE_SIZES *sizes, PARTITION *p, ULONG *block)
{
    RFSD_OPTIMIZE o = { 0 };
    DWORD error;

    o.Action = RFSD_OPTIMIZE_SMALLEST;
    error = control(volume, FSCTL_RFSD_OPTIMIZE, &o, sizeof(o), &o, sizeof(o));
    if (error) return error;
    *block = o.BlockSize;
    sizes->Volume = (ULONGLONG) o.Left * o.BlockSize;
    sizes->Smallest = min(((ULONGLONG) o.Block * o.BlockSize + MIB - 1) / MIB * MIB, sizes->Volume);
    sizes->Partition = sizes->Largest = length_of(volume);
    if (!sizes->Partition) return ERROR_GEN_FAILURE;
    error = find_partition(volume, p, &sizes->Kind);
    if (!error && sizes->Kind == RESIZE_PARTITION) {
        if (p->length != sizes->Partition) sizes->Kind = RESIZE_UNKNOWN;    /* Quelque chose est entre les deux */
        else sizes->Largest = p->largest;
    }
    if (sizes->Kind == RESIZE_UNKNOWN) sizes->Smallest = sizes->Largest = sizes->Volume;
    return error;
}

DWORD WINAPI ResizeQuery(const wchar_t *name, RESIZE_SIZES *sizes)
{
    RESIZE_SIZES found = { sizeof(found) };
    PARTITION p = { 0 };
    HANDLE volume;
    ULONG block;
    DWORD error;

    if (!sizes || sizes->Size != sizeof(found)) return ERROR_INVALID_PARAMETER;
    volume = open_volume(name);
    if (volume == INVALID_HANDLE_VALUE) return GetLastError();
    error = query(volume, &found, &p, &block);
    CloseHandle(volume);
    if (!error) *sizes = found;
    return error;
}

DWORD WINAPI ResizeSet(const wchar_t *name, ULONGLONG bytes, RESIZE_PROGRESS progress, void *context)
{
    RESIZE_SIZES sizes = { sizeof(sizes) };
    PARTITION p = { 0 };
    HANDLE volume = open_volume(name);
    ULONG block;
    DWORD error;

    if (volume == INVALID_HANDLE_VALUE) return GetLastError();
    error = query(volume, &sizes, &p, &block);
    if (error) goto out;

    if (sizes.Kind == RESIZE_UNKNOWN) {
        error = ERROR_NOT_SUPPORTED;
        goto out;
    }
    bytes = bytes ? bytes / MIB * MIB + (bytes % MIB ? MIB : 0) : sizes.Largest;
    if (bytes < sizes.Smallest || bytes > sizes.Largest) {
        error = ERROR_DISK_FULL;
        goto out;
    }

    if (bytes > sizes.Partition) {                  /* Seulement avec une partition */
        error = change_partition(volume, &p, bytes);
        if (!error) error = change_volume(volume, 0, progress, context);
        if (error && length_of(volume) > sizes.Partition) {
            /* Le volume a-t-il change quand meme ? Dans le doute, la partition reste grande : c'est sans danger */
            RESIZE_SIZES now = { sizeof(now) };
            PARTITION same = { 0 };
            if (!query(volume, &now, &same, &block) && now.Volume == sizes.Volume) change_partition(volume, &p, sizes.Partition);
        }
    } else {
        error = change_volume(volume, bytes == sizes.Partition ? 0 : (ULONG) (bytes / block), progress, context);
        if (!error && sizes.Kind == RESIZE_PARTITION && bytes < sizes.Partition) {
            error = change_partition(volume, &p, bytes);
            /* Le driver note la fin de la partition */
            if (!error) error = change_volume(volume, (ULONG) (bytes / block), NULL, NULL);
        }
    }

out:
    CloseHandle(volume);
    return error;
}
