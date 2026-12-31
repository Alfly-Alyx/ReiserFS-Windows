/*
 * COPYRIGHT:        See COPYING.TXT
 * PROJECT:          ReiserFS file system driver for Windows
 * FILE:             rfsdopt.c
 * PURPOSE:          Optimizes ReiserFS volumes, as defrag.exe does for NTFS.
 *
 * Every change is made by the driver, in short steps that are each entirely done or not at
 * all (see sys/inc/rfsdopt.h): this program can be stopped at any time.  It only chooses
 * what to do: TRIM for a disk that supports it, defragmentation for a hard disk, nothing for
 * the others.
 */

#include <windows.h>
#include <winioctl.h>
#include <sddl.h>
#include <stdio.h>
#include <tlhelp32.h>
#include <wchar.h>
#include "../../sys/inc/rfsdopt.h"
#include "../volformat/volopt.h"
#include "resize.h"

enum {  /* Codes de sortie */
    DONE = 0,
    BAD_ARGUMENTS = 1,
    NOT_REISERFS = 2,
    BUSY = 3,               /* Une autre optimisation du meme disque est en cours */
    NOT_FOR_THIS_DISK = 4,  /* /L sans TRIM, ou /D sur un disque qui n'est pas connu comme disque dur */
    NOT_WRITABLE = 5,       /* Lecture seule, verrouille, ou ecriture eteinte dans le driver */
    FAILED = 6,
    BAD_SIZE = 7,
    DAMAGED = 8
};

#define ANALYZE     RFSD_OPTIMIZE_ANALYZE
#define DEFRAG      RFSD_OPTIMIZE_DEFRAG
#define TRIM        RFSD_OPTIMIZE_TRIM
#define MAX_DISKS   32
#define NO_DISK_MUTEX L"Global\\VolFormatOptimize-NoDisk"

static BOOL French, Quiet;

static void say(const wchar_t *english, const wchar_t *french, ...)
{
    wchar_t text[1024];
    DWORD done;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    va_list list;

    if (Quiet) return;
    va_start(list, french);
    _vsnwprintf_s(text, ARRAYSIZE(text), _TRUNCATE, French ? french : english, list);
    va_end(list);
    if (!WriteConsoleW(out, text, (DWORD) wcslen(text), &done, NULL)) {
        char bytes[4096];
        int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, bytes, sizeof(bytes), NULL, NULL);
        if (n > 1) WriteFile(out, bytes, n - 1, &done, NULL);
    }
}

static int usage(void)      /* /MOUNT sert apres l'installation, /ALERT pour la tache d'ouverture de session */
{
    say(L"Optimizes a ReiserFS volume, or changes its size.\n\n"
        L"rfsdopt X: [/O | /A | /D | /L]\n"
        L"rfsdopt /AUTO\n"
        L"rfsdopt X: /SIZE[:MB | :MAX]\n\n"
        L"  /O     what suits the disk: TRIM or defragmentation (default)\n"
        L"  /A     analysis only, changes nothing\n"
        L"  /D     defragmentation, for a hard disk only\n"
        L"  /L     TRIM of the free space\n"
        L"  /AUTO  every ReiserFS volume of the fixed disks, as /O; those that are busy or read-only are left\n"
        L"  /SIZE  alone: the size of the volume, the smallest and the largest possible; changes nothing\n"
        L"         with a number of MB, or MAX: changes the volume and its partition, and keeps all the files\n\n"
        L"Exit code: 0 done, 1 arguments, 2 not ReiserFS, 3 disk being optimized, 4 not for this disk,\n"
        L"5 volume not writable, 6 failure, 7 size not possible, 8 damaged volume, repair it first.\n",
        L"Optimise un volume ReiserFS, ou change sa taille.\n\n"
        L"rfsdopt X: [/O | /A | /D | /L]\n"
        L"rfsdopt /AUTO\n"
        L"rfsdopt X: /SIZE[:MB | :MAX]\n\n"
        L"  /O     ce qui convient au disque : TRIM ou défragmentation (par défaut)\n"
        L"  /A     analyse seulement, ne modifie rien\n"
        L"  /D     défragmentation, pour un disque dur seulement\n"
        L"  /L     TRIM de l'espace libre\n"
        L"  /AUTO  tous les volumes ReiserFS des disques fixes, comme /O ; ceux qui sont occupés ou en lecture seule sont laissés\n"
        L"  /SIZE  seul : la taille du volume, la plus petite et la plus grande possibles ; ne change rien\n"
        L"         avec un nombre de Mo, ou MAX : change le volume et sa partition, en gardant tous les fichiers\n\n"
        L"Code de sortie : 0 fait, 1 arguments, 2 pas ReiserFS, 3 disque déjà en cours d'optimisation, 4 pas pour ce disque,\n"
        L"5 volume non modifiable, 6 échec, 7 taille impossible, 8 volume abîmé, à réparer d'abord.\n");
    return BAD_ARGUMENTS;
}

typedef union { VOLUME_DISK_EXTENTS e; BYTE bytes[sizeof(VOLUME_DISK_EXTENTS) + MAX_DISKS * sizeof(DISK_EXTENT)]; } DISKS;

static BOOL disks_of(HANDLE volume, DISKS *disks)
{
    DWORD size;

    if (DeviceIoControl(volume, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, disks, sizeof(*disks), &size, NULL)) return TRUE;
    disks->e.NumberOfDiskExtents = 0;
    return FALSE;
}

/*
 * Les disques du volume. Un coffre de VeraCrypt garde dans un fichier n'en a pas : on prend ceux du volume ou est ce
 * fichier, et on rend TRUE. Le numero de la demande et la place du nom viennent de Common/Apidrvr.h, de VeraCrypt.
 */
static BOOL find_disks(const wchar_t *name, HANDLE volume, DISKS *disks)
{
    static const wchar_t device[] = L"\\Device\\VeraCryptVolume";
    union { int drive; BYTE bytes[8192]; } properties = { 0 };
    wchar_t *path = (wchar_t *) (properties.bytes + 2 * sizeof(int)), target[MAX_PATH], root[MAX_PATH];
    HANDLE h;
    DWORD size;
    BOOL ok;

    if (disks_of(volume, disks)) return FALSE;
    if (!QueryDosDeviceW(name + 4, target, ARRAYSIZE(target)) || wcsncmp(target, device, ARRAYSIZE(device) - 1)) return FALSE;
    properties.drive = target[ARRAYSIZE(device) - 1] - L'A';

    h = CreateFileW(L"\\\\.\\VeraCrypt", 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    ok = DeviceIoControl(h, CTL_CODE(FILE_DEVICE_UNKNOWN, 0x807, METHOD_BUFFERED, FILE_ANY_ACCESS),
                         &properties, sizeof(properties), &properties, sizeof(properties), &size, NULL);
    CloseHandle(h);
    path[MAX_PATH - 1] = 0;
    if (!ok || wcsncmp(path, L"\\??\\", 4)) return FALSE;

    if (!GetVolumePathNameW(path + 4, root, ARRAYSIZE(root)) || !GetVolumeNameForVolumeMountPointW(root, target, ARRAYSIZE(target))) return FALSE;
    target[wcslen(target) - 1] = 0;
    h = CreateFileW(target, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    ok = disks_of(h, disks);
    CloseHandle(h);
    return ok;
}

/* Un seul programme a la fois par disque, avec le meme nom que VolFormat et son defrag ; un seul nom pour tous les disques inconnus. */
static int lock_disks(const DISKS *disks, HANDLE *locks, DWORD *count)
{
    const VOLUME_DISK_EXTENTS *extents = &disks->e;
    SECURITY_ATTRIBUTES access = { sizeof(access) };
    DWORD i, j, wait, names = extents->NumberOfDiskExtents ? extents->NumberOfDiskExtents : 1;
    int result = DONE;

    *count = 0;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)", SDDL_REVISION_1, &access.lpSecurityDescriptor, NULL)) return FAILED;

    for (i = 0; result == DONE && i < names; i++) {
        wchar_t name[64];
        for (j = 0; j < i && extents->Extents[j].DiskNumber != extents->Extents[i].DiskNumber; j++);
        if (j < i) continue;
        if (extents->NumberOfDiskExtents) {
            swprintf_s(name, ARRAYSIZE(name), VOLOPT_MUTEX L"%lu", extents->Extents[i].DiskNumber);
        } else {
            wcscpy_s(name, ARRAYSIZE(name), NO_DISK_MUTEX);
        }
        locks[*count] = CreateMutexW(&access, FALSE, name);
        if (!locks[*count] && GetLastError() == ERROR_ACCESS_DENIED) locks[*count] = OpenMutexW(SYNCHRONIZE, FALSE, name);
        if (!locks[*count]) {
            result = FAILED;
            break;
        }
        wait = WaitForSingleObject(locks[*count], 0);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
            ++*count;
        } else {
            CloseHandle(locks[*count]);
            result = wait == WAIT_TIMEOUT ? BUSY : FAILED;
        }
    }
    LocalFree(access.lpSecurityDescriptor);
    return result;
}

enum { NO = 0, YES = 1, UNKNOWN = 2 };

static int disk_says(HANDLE volume, STORAGE_PROPERTY_ID property)
{
    STORAGE_PROPERTY_QUERY query = { property, PropertyStandardQuery };
    DEVICE_TRIM_DESCRIPTOR answer = { 0 };      /* Comme DEVICE_SEEK_PENALTY_DESCRIPTOR */
    DWORD size;

    return DeviceIoControl(volume, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &answer, sizeof(answer), &size, NULL) &&
           size >= sizeof(answer) ? answer.TrimEnabled ? YES : NO : UNKNOWN;
}

/* Le volume le dit ; sinon, ou si c'est un fichier, les disques sur lesquels il est. */
static int is_hard_disk(HANDLE volume, const DISKS *disks, BOOL in_file)
{
    int says = in_file ? UNKNOWN : disk_says(volume, StorageDeviceSeekPenaltyProperty);
    DWORD i;

    if (says != UNKNOWN || !disks->e.NumberOfDiskExtents) return says;
    for (i = 0; i < disks->e.NumberOfDiskExtents; i++) {
        wchar_t name[32];
        HANDLE disk;

        swprintf_s(name, ARRAYSIZE(name), L"\\\\.\\PhysicalDrive%lu", disks->e.Extents[i].DiskNumber);
        disk = CreateFileW(name, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (disk == INVALID_HANDLE_VALUE) return UNKNOWN;
        says = disk_says(disk, StorageDeviceSeekPenaltyProperty);
        CloseHandle(disk);
        if (says != YES) return says;
    }
    return YES;
}

static int run(HANDLE volume, ULONG action, ULONG flags, RFSD_OPTIMIZE *o)
{
    DWORD size;

    ZeroMemory(o, sizeof(*o));
    o->Action = action;
    o->Flags = flags;
    while (!o->Done) {
        if (!DeviceIoControl(volume, FSCTL_RFSD_OPTIMIZE, o, sizeof(*o), o, sizeof(*o), &size, NULL)) {
            DWORD error = GetLastError();
            if (error == ERROR_WRITE_PROTECT) {
                say(L"The volume is read-only or locked, or writing is off in the driver.\n",
                    L"Le volume est en lecture seule ou verrouillé, ou l'écriture est éteinte dans le driver.\n");
                return NOT_WRITABLE;
            }
            if (error == ERROR_NOT_SUPPORTED) {
                say(L"This operation does not suit this disk.\n", L"Cette opération ne convient pas à ce disque.\n");
                return NOT_FOR_THIS_DISK;
            }
            say(L"Failure, Windows error %lu.\n", L"Échec, erreur Windows %lu.\n", error);
            return FAILED;
        }
        if (size != sizeof(*o)) return FAILED;
    }
    return DONE;
}

/* `name` : \\.\X: ou \\?\Volume{...}, sans barre a la fin */
static int optimize(const wchar_t *name, ULONG action, ULONG flags)
{
    wchar_t root[MAX_PATH], system[MAX_PATH + 1] = L"";
    HANDLE volume, locks[MAX_DISKS + 1];
    DWORD count = 0;
    RFSD_OPTIMIZE o = { 0 };
    DISKS disks;
    int result, hard;
    BOOL in_file;

    swprintf_s(root, ARRAYSIZE(root), L"%s\\", name);
    if (!GetVolumeInformationW(root, NULL, 0, NULL, NULL, NULL, system, ARRAYSIZE(system)) || wcscmp(system, L"RFSD")) {
        say(L"%s is not a volume of this ReiserFS driver.\n", L"%s n'est pas un volume de ce driver ReiserFS.\n", name + 4);
        return NOT_REISERFS;
    }
    volume = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (volume == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        say(L"The volume cannot be opened, Windows error %lu. An administrator must run this command.\n",
            L"Le volume ne peut pas être ouvert, erreur Windows %lu. Cette commande demande un administrateur.\n", error);
        return error == ERROR_WRITE_PROTECT ? NOT_WRITABLE : FAILED;
    }

    in_file = find_disks(name, volume, &disks);
    result = action == ANALYZE ? DONE : lock_disks(&disks, locks, &count);
    if (result == BUSY) {
        say(L"This disk is already being optimized.\n", L"Ce disque est déjà en cours d'optimisation.\n");
    } else if (result == DONE) {
        hard = is_hard_disk(volume, &disks, in_file);
        if (action == 0) {
            action = disk_says(volume, StorageDeviceTrimProperty) == YES ? TRIM : hard == YES ? DEFRAG : 0;
        } else if (action == DEFRAG && hard == UNKNOWN && disk_says(volume, StorageDeviceTrimProperty) != YES) {
            flags |= RFSD_OPTIMIZE_ANY_DISK;        /* Demande expres, et rien ne dit que ce serait un SSD */
        }
        if (action == DEFRAG && hard == YES) {
            flags |= RFSD_OPTIMIZE_ANY_DISK;        /* Le driver ne connait que ce que dit le volume */
        }
        if (action == 0) {
            say(L"Nothing to do: this disk has no TRIM, and is not known to be a hard disk.\n",
                L"Rien à faire : ce disque n'a pas de TRIM, et n'est pas connu comme disque dur.\n");
            /* Rien n'etait demande de precis : c'est fait. defrag.com attend 0 ici. */
        } else if (action == DEFRAG && in_file && hard == NO) {     /* Le volume, lui, peut se dire disque dur */
            say(L"This operation does not suit this disk.\n", L"Cette opération ne convient pas à ce disque.\n");
            result = NOT_FOR_THIS_DISK;
        } else {
            result = run(volume, action, flags, &o);
        }
        if (result == DONE && action == TRIM) {
            say(L"TRIM: %llu MB of free space.\n", L"TRIM : %llu Mo d'espace libre.\n", o.Trimmed * o.BlockSize >> 20);
        } else if (result == DONE) {
            say(L"%lu files, %llu pieces, %lu fragmented.\n", L"%lu fichiers, %llu morceaux, %lu fragmentés.\n", o.Files, o.Pieces, o.Fragmented);
            if (action == DEFRAG) {
                say(L"%llu MB moved, %lu files left for lack of room.\n", L"%llu Mo déplacés, %lu fichiers laissés faute de place.\n", o.Moved * o.BlockSize >> 20, o.Skipped);
            }
        }
    }
    while (count > 0) {
        ReleaseMutex(locks[--count]);
        CloseHandle(locks[count]);
    }
    CloseHandle(volume);
    return result;
}

static BOOL WINAPI resize_progress(void *context, ULONGLONG moved)
{
    ULONGLONG *last = context;

    if (GetTickCount64() - *last >= 5000) {
        say(L"%llu blocks moved...\n", L"%llu blocs déplacés...\n", moved);
        *last = GetTickCount64();
    }
    return TRUE;
}

/* `megabytes` : 0, seulement dire les tailles ; MAXULONGLONG, le plus grand possible */
static int resize(const wchar_t *name, ULONGLONG megabytes)
{
    wchar_t root[MAX_PATH], system[MAX_PATH + 1] = L"";
    RESIZE_SIZES sizes = { sizeof(sizes) };
    ULONGLONG last = GetTickCount64();
    HANDLE volume, locks[MAX_DISKS + 1];
    DWORD count = 0, error;
    DISKS disks;
    int result = DONE;

    swprintf_s(root, ARRAYSIZE(root), L"%s\\", name);
    if (!GetVolumeInformationW(root, NULL, 0, NULL, NULL, NULL, system, ARRAYSIZE(system)) || wcscmp(system, L"RFSD")) {
        say(L"%s is not a volume of this ReiserFS driver.\n", L"%s n'est pas un volume de ce driver ReiserFS.\n", name + 4);
        return NOT_REISERFS;
    }
    error = ResizeQuery(name, &sizes);
    if (!error) {
        say(L"Volume: %llu MB.  Smallest: %llu MB.  Largest: %llu MB.\n", L"Volume : %llu Mo. Le plus petit : %llu Mo. Le plus grand : %llu Mo.\n",
            sizes.Volume >> 20, sizes.Smallest >> 20, sizes.Largest >> 20);
        if (sizes.Kind == RESIZE_NO_PARTITION) {
            say(L"The volume is in an encrypted container: only the volume can change, not what contains it.\n",
                L"Le volume est dans un conteneur chiffré : seul le volume peut changer, pas ce qui le contient.\n");
        } else if (sizes.Kind == RESIZE_UNKNOWN) {
            say(L"Its size cannot be changed: BitLocker, dynamic disk or logical partition.\n",
                L"Sa taille ne peut pas être changée : BitLocker, disque dynamique ou partition logique.\n");
        }
    }
    if (!error && megabytes) {
        volume = CreateFileW(name, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (volume == INVALID_HANDLE_VALUE) return FAILED;
        find_disks(name, volume, &disks);
        CloseHandle(volume);
        result = lock_disks(&disks, locks, &count);
        if (result == BUSY) say(L"This disk is being optimized.\n", L"Ce disque est en cours d'optimisation.\n");
        if (result == DONE) {
            error = megabytes != MAXULONGLONG && megabytes > MAXULONGLONG >> 20 ? ERROR_DISK_FULL :
                    ResizeSet(name, megabytes == MAXULONGLONG ? 0 : megabytes << 20, resize_progress, &last);
            if (!error && !ResizeQuery(name, &sizes)) {
                say(L"Done: the volume now has %llu MB, its partition %llu MB.\n", L"Fait : le volume a maintenant %llu Mo, sa partition %llu Mo.\n",
                    sizes.Volume >> 20, sizes.Partition >> 20);
            }
        }
        while (count > 0) {
            ReleaseMutex(locks[--count]);
            CloseHandle(locks[count]);
        }
    }
    if (error == ERROR_WRITE_PROTECT) {
        say(L"The volume is read-only or locked, or writing is off in the driver.\n",
            L"Le volume est en lecture seule ou verrouillé, ou l'écriture est éteinte dans le driver.\n");
        return NOT_WRITABLE;
    }
    if (error == ERROR_FILE_CORRUPT) {
        say(L"The volume is damaged: repair it first.\n", L"Le volume est abîmé : réparez-le d'abord.\n");
        return DAMAGED;
    }
    if (error == ERROR_DISK_FULL) {
        say(L"This size is not possible.  Nothing has changed.\n", L"Cette taille n'est pas possible. Rien n'a changé.\n");
        return BAD_SIZE;
    }
    if (error == ERROR_NOT_SUPPORTED) return NOT_FOR_THIS_DISK;
    if (error) {
        say(L"Failure, Windows error %lu.  The files are intact.\n", L"Échec, erreur Windows %lu. Les fichiers sont intacts.\n", error);
        return FAILED;
    }
    return result;
}

/* Un volume chiffre ouvert sans passer par le gestionnaire de montage n'a qu'une lettre. */
static BOOL only_letter(const wchar_t *root)
{
    wchar_t name[MAX_PATH];

    return !GetVolumeNameForVolumeMountPointW(root, name, ARRAYSIZE(name));
}

static int optimize_if_ours(wchar_t *name)
{
    wchar_t system[MAX_PATH + 1];

    if (GetDriveTypeW(name) != DRIVE_FIXED ||
        !GetVolumeInformationW(name, NULL, 0, NULL, NULL, NULL, system, ARRAYSIZE(system)) || wcscmp(system, L"RFSD")) return DONE;
    name[wcslen(name) - 1] = 0;
    say(L"%s\n", L"%s\n", name);
    return optimize(name, 0, 0);
}

/* Lancement automatique : ce qui ne peut pas etre fait maintenant le sera la fois suivante. */
static int optimize_all(void)
{
    wchar_t name[MAX_PATH], root[] = L"X:\\";
    HANDLE search = FindFirstVolumeW(name, ARRAYSIZE(name));
    DWORD letters = GetLogicalDrives();
    int result = DONE, i;

    if (search == INVALID_HANDLE_VALUE) return FAILED;
    SetErrorMode(SEM_FAILCRITICALERRORS);
    do {
        if (optimize_if_ours(name) == FAILED) result = FAILED;
    } while (FindNextVolumeW(search, name, ARRAYSIZE(name)));
    FindVolumeClose(search);

    for (i = 0; i < 26; i++) {
        root[0] = (wchar_t) (L'A' + i);
        if (!(letters >> i & 1) || GetDriveTypeW(root) != DRIVE_FIXED || !only_letter(root)) continue;
        swprintf_s(name, ARRAYSIZE(name), L"\\\\.\\%s", root);
        if (optimize_if_ours(name) == FAILED) result = FAILED;
    }
    return result;
}

/*
 * Apres l'installation : un volume deja branche, que Windows a ouvert comme RAW avant l'arrivee du driver, le
 * reste jusqu'a son demontage. Ceux qui portent la marque de ReiserFS sont demontes, si personne ne s'en sert,
 * et Windows demande alors aux drivers a qui ils sont. Rien n'y est ecrit.
 */
static int mount_all(void)
{
    static const char * const magic[] = { "ReIsErFs", "ReIsEr2Fs", "ReIsEr3Fs" };
    wchar_t name[MAX_PATH], root[MAX_PATH];
    HANDLE volume, search = FindFirstVolumeW(name, ARRAYSIZE(name));
    BYTE *buffer = VirtualAlloc(NULL, 4096, MEM_COMMIT, PAGE_READWRITE);
    int result = DONE;

    if (search == INVALID_HANDLE_VALUE || !buffer) return FAILED;
    SetErrorMode(SEM_FAILCRITICALERRORS);
    do {
        LARGE_INTEGER place = { .QuadPart = 65536 };
        DWORD type = GetDriveTypeW(name), size = 0, i;
        BOOL ours = FALSE;

        if ((type != DRIVE_FIXED && type != DRIVE_REMOVABLE) || GetVolumeInformationW(name, NULL, 0, NULL, NULL, NULL, NULL, 0) ||
            GetLastError() != ERROR_UNRECOGNIZED_VOLUME) continue;
        wcscpy_s(root, ARRAYSIZE(root), name);
        name[wcslen(name) - 1] = 0;
        volume = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING, NULL);
        if (volume == INVALID_HANDLE_VALUE) continue;
        if (SetFilePointerEx(volume, place, NULL, FILE_BEGIN) && ReadFile(volume, buffer, 4096, &size, NULL) && size == 4096) {
            for (i = 0; i < ARRAYSIZE(magic); i++) ours |= !memcmp(buffer + 52, magic[i], strlen(magic[i]));
        }
        if (ours) {
            BOOL done = FALSE;
            for (i = 0; i < 10 && !done; i++) {     /* Un antivirus peut l'avoir ouvert un instant */
                if (i) Sleep(200);
                done = DeviceIoControl(volume, FSCTL_LOCK_VOLUME, NULL, 0, NULL, 0, &size, NULL);
            }
            done = done && DeviceIoControl(volume, FSCTL_DISMOUNT_VOLUME, NULL, 0, NULL, 0, &size, NULL);
            CloseHandle(volume);
            if (done) GetVolumeInformationW(root, NULL, 0, NULL, NULL, NULL, NULL, 0);      /* Le fait monter */
            else result = BUSY;
        } else {
            CloseHandle(volume);
        }
    } while (FindNextVolumeW(search, name, ARRAYSIZE(name)));
    FindVolumeClose(search);
    VirtualFree(buffer, 0, MEM_RELEASE);
    return result;
}

/* L'Explorateur le plus recent : depuis combien de temps il tourne, en millisecondes, ou -1. */
static LONGLONG explorer_age(void)
{
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0), process;
    PROCESSENTRY32W entry = { sizeof(entry) };
    FILETIME start, now, unused[3];
    LONGLONG age, least = -1;
    BOOL more;

    if (list == INVALID_HANDLE_VALUE) return -1;
    GetSystemTimeAsFileTime(&now);
    for (more = Process32FirstW(list, &entry); more; more = Process32NextW(list, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"explorer.exe")) continue;
        process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!process) continue;
        if (GetProcessTimes(process, &start, &unused[0], &unused[1], &unused[2])) {
            age = ((LONGLONG) ((ULONGLONG) now.dwHighDateTime << 32 | now.dwLowDateTime) -
                   (LONGLONG) ((ULONGLONG) start.dwHighDateTime << 32 | start.dwLowDateTime)) / 10000;
            if (age < 0) age = 0;
            if (least < 0 || age < least) least = age;
        }
        CloseHandle(process);
    }
    CloseHandle(list);
    return least;
}

/*
 * A l'ouverture d'une session : Windows ne dit rien d'un disque abime deja branche. Le driver le lui fait
 * redire, pour chaque volume qui a une lettre. L'Explorateur n'ecoute qu'une fois bien lance : 15 secondes.
 * Rien n'est ecrit sur le disque.
 */
static int alert_all(BOOL now)
{
    wchar_t root[] = L"X:\\", name[] = L"\\\\.\\X:", system[MAX_PATH + 1];
    ULONGLONG started = GetTickCount64();
    DWORD letters, dirty, size;
    LONGLONG age;
    HANDLE volume;
    int i, result = DONE;

    while (!now) {
        ULONGLONG spent = GetTickCount64() - started;
        age = explorer_age();
        /* Celui de cette session, et non celui d'une autre, ouverte depuis longtemps */
        if (age >= 15000 && (ULONGLONG) age <= spent + 60000) break;
        if (spent > 180000) return DONE;
        Sleep(1000);
    }
    SetErrorMode(SEM_FAILCRITICALERRORS);
    letters = GetLogicalDrives();
    for (i = 0; i < 26; i++) {
        root[0] = name[4] = (wchar_t) (L'A' + i);
        if (!(letters >> i & 1) || (GetDriveTypeW(root) != DRIVE_FIXED && GetDriveTypeW(root) != DRIVE_REMOVABLE) ||
            !GetVolumeInformationW(root, NULL, 0, NULL, NULL, NULL, system, ARRAYSIZE(system)) || wcscmp(system, L"RFSD")) continue;
        volume = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (volume == INVALID_HANDLE_VALUE) continue;
        dirty = 0;
        if (DeviceIoControl(volume, FSCTL_IS_VOLUME_DIRTY, NULL, 0, &dirty, sizeof(dirty), &size, NULL) && (dirty & VOLUME_IS_DIRTY)) {
            if (DeviceIoControl(volume, FSCTL_RFSD_ALERT, NULL, 0, NULL, 0, &size, NULL)) {
                say(L"%c: must be repaired.\n", L"%c: doit être réparé.\n", root[0]);
            } else {
                say(L"%c: must be repaired, but Windows cannot be told (error %lu).\n",
                    L"%c: doit être réparé, mais Windows ne peut pas être averti (erreur %lu).\n", root[0], GetLastError());
                result = FAILED;
            }
        }
        CloseHandle(volume);
    }
    return result;
}

int wmain(int argc, wchar_t **argv)
{
    wchar_t name[] = L"\\\\.\\X:";
    ULONG action = 0, flags = 0;
    ULONGLONG size = 0;
    int i, chosen = 0, drive = 0, automatic = 0, sized = 0;

    French = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_FRENCH;

    if (argc == 2 && !_wcsicmp(argv[1], L"/MOUNT")) return mount_all();
    if (argc == 2 && !_wcsicmp(argv[1], L"/ALERT")) return alert_all(FALSE);
    if (argc == 2 && !_wcsicmp(argv[1], L"/ALERTNOW")) return alert_all(TRUE);

    for (i = 1; i < argc; i++) {
        const wchar_t *a = argv[i];
        if (((a[0] | 32) >= L'a' && (a[0] | 32) <= L'z') && a[1] == L':' && (!a[2] || (a[2] == L'\\' && !a[3])) && !drive) {
            name[4] = a[0];
            drive = 1;
        } else if (!_wcsicmp(a, L"/AUTO")) {
            automatic = 1;
        } else if (!_wcsnicmp(a, L"/SIZE", 5) && (!a[5] || a[5] == L':') && !sized) {
            wchar_t *end = L"";
            sized = 1;
            if (a[5] && !_wcsicmp(a + 6, L"MAX")) size = MAXULONGLONG;
            else if (a[5]) size = a[6] >= L'1' && a[6] <= L'9' ? _wcstoui64(a + 6, &end, 10) : 0;
            if (*end || (a[5] && !size)) return usage();
        } else if (!_wcsicmp(a, L"/ANYDISK")) {     /* Pour les essais : /D sur un disque virtuel */
            flags = RFSD_OPTIMIZE_ANY_DISK;
        } else if (!_wcsicmp(a, L"/O") || !_wcsicmp(a, L"/A") || !_wcsicmp(a, L"/D") || !_wcsicmp(a, L"/L")) {
            action = (a[1] | 32) == L'a' ? ANALYZE : (a[1] | 32) == L'd' ? DEFRAG : (a[1] | 32) == L'l' ? TRIM : 0;
            chosen++;
        } else {
            return usage();
        }
    }
    if (sized) return drive && !automatic && !chosen && !flags ? resize(name, size) : usage();
    if (chosen > 1 || automatic == drive || (automatic && (chosen || flags)) || (flags && action != DEFRAG)) return usage();
    return automatic ? optimize_all() : optimize(name, action, flags);
}
