/*
 * Acces aux images et aux volumes pour les outils ReiserFS.
 * - Un volume n'est ouvert en ecriture qu'une fois verrouille ; il est demonte a la fin.
 * - Si win_never_write est mis, rien n'est ecrit : les changements restent en memoire.
 * - Les disques entiers (PhysicalDrive) et le volume de Windows sont refuses.
 * Licence : GPL v2, comme reiserfsprogs.
 */
#include "misc.h"
#undef vfprintf
#undef fprintf
#undef printf
#define timeval win_timeval	/* deja defini dans win_compat.h */
#include <windows.h>
#undef timeval
#include <winioctl.h>
#include "../../sys/inc/rfsfve.h"

#define FIRST_FD 100
#define MAX_FD 64
#define MAX_TARGET 8
#define PAGE 4096

struct page { struct page *next; __s64 number; unsigned char data[PAGE]; };
struct target {
	char name[MAX_PATH];
	int volume;
	HANDLE locked;		/* volume verrouille, garde jusqu'a la fin du programme */
	int replaced;		/* l'ancien systeme de fichiers est demonte : win_replace */
	struct page *pages[4096];	/* ecritures retenues en memoire */
};
static struct target *targets[MAX_TARGET];
static struct { struct target *target; HANDLE handle; __s64 pos; int writable; } files[MAX_FD];
int win_never_write;

static int is_volume_guid(const char *s)
{
	return !_strnicmp(s, "Volume{", 7) && strlen(s) == 44 && s[43] == '}';
}

/* Rend 1 pour un volume, 0 pour une image, -1 pour un nom refuse. */
static int device_name(const char *name, char *out)
{
	const char *s = name;
	size_t n;
	char windows[MAX_PATH], copy[MAX_PATH], *c;
	DWORD attributes;

	if (strlen(name) >= MAX_PATH - 30)
		return -1;
	strcpy(copy, name);
	for (c = copy; *c; c++)
		if (*c == '/')
			*c = '\\';
	s = copy;
	if (!_strnicmp(s, "\\Device\\HarddiskVolume", 22)) {	/* ou HarddiskVolumeShadowCopy, un cliche instantane */
		const char *number = s + (_strnicmp(s + 22, "ShadowCopy", 10) ? 22 : 32);

		if (!*number || strspn(number, "0123456789") != strlen(number))
			return -1;
		sprintf(out, "\\\\?\\GLOBALROOT%s", s);
		return 1;
	}
	if (!strncmp(s, "\\\\.\\", 4) || !strncmp(s, "\\\\?\\", 4) || !strncmp(s, "\\??\\", 4))
		s += 4;
	n = strlen(s);
	if (n && s[n - 1] == '\\' && (n == 3 || s != copy))
		copy[s - copy + --n] = 0;
	if (n == 2 && isalpha((unsigned char)s[0]) && s[1] == ':') {
		if (GetWindowsDirectoryA(windows, sizeof(windows)) && toupper(windows[0]) == toupper(s[0])) {
			fprintf(stderr, "%s contient Windows : refuse / holds Windows: refused.\n", s);
			return -1;
		}
		sprintf(out, "\\\\.\\%c:", toupper(s[0]));
		return 1;
	}
	if (is_volume_guid(s)) {
		sprintf(out, "\\\\?\\%s", s);
		return 1;
	}
	if (s != copy)
		return -1;
	attributes = GetFileAttributesA(name);
	if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_DIRECTORY)))
		return -1;
	strcpy(out, name);
	return 0;
}

static struct target *find_target(const char *name)
{
	char path[MAX_PATH];
	int i, volume = device_name(name, path);

	if (volume < 0) {
		fprintf(stderr, "'%s' n'est ni une image ni un volume accepte / is neither an image nor an accepted volume.\n", name);
		errno = EACCES;
		return NULL;
	}
	for (i = 0; i < MAX_TARGET && targets[i]; i++)
		if (!_stricmp(targets[i]->name, path))
			return targets[i];
	if (i == MAX_TARGET || !(targets[i] = calloc(1, sizeof(struct target)))) {
		errno = ENOMEM;
		return NULL;
	}
	strcpy(targets[i]->name, path);
	targets[i]->volume = volume;
	return targets[i];
}

static void set_errno(void)
{
	switch (GetLastError()) {
	case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: errno = ENOENT; break;
	case ERROR_ACCESS_DENIED: case ERROR_WRITE_PROTECT: errno = EACCES; break;
	default: errno = EIO;
	}
}

static BOOL flush_volume(struct target *t);

static HANDLE open_handle(struct target *t, int writable)
{
	HANDLE h = CreateFileA(t->name, GENERIC_READ | (writable ? GENERIC_WRITE : 0), FILE_SHARE_READ | FILE_SHARE_WRITE,
			       NULL, OPEN_EXISTING, 0, NULL);
	DWORD n;

	if (h == INVALID_HANDLE_VALUE) {
		set_errno();
		if (t->volume)
			fprintf(stderr, "%s : ouverture impossible, erreur %lu ; lancer en administrateur / cannot open, run as administrator.\n",
				t->name, GetLastError());
		return h;
	}
	if (t->volume)	/* permet d'atteindre les derniers secteurs du volume */
		DeviceIoControl(h, FSCTL_ALLOW_EXTENDED_DASD_IO, NULL, 0, NULL, 0, &n, NULL);
	return h;
}

/* Les programmes sortent par exit() : c'est ici que les volumes sont rendus a Windows. */
static void release_volumes(void)
{
	int i;
	DWORD n;

	for (i = 0; i < MAX_TARGET && targets[i]; i++) {
		HANDLE h = targets[i]->locked;

		if (!h)
			continue;
		if (!flush_volume(targets[i]))
			fprintf(stderr, "%s : vidage du cache impossible, erreur %lu / flush failed.\n", targets[i]->name, GetLastError());
		h = targets[i]->locked;
		if (!h)
			continue;
		if (targets[i]->replaced) {
			/* Un programme a pu ouvrir le volume pendant le formatage : on oublie ce que Windows y a vu */
			DeviceIoControl(h, FSCTL_UNLOCK_VOLUME, NULL, 0, NULL, 0, &n, NULL);
			CloseHandle(h);
			targets[i]->locked = NULL;
			h = open_handle(targets[i], 1);
			if (h == INVALID_HANDLE_VALUE)
				continue;
			if (DeviceIoControl(h, FSCTL_LOCK_VOLUME, NULL, 0, NULL, 0, &n, NULL))
				DeviceIoControl(h, FSCTL_DISMOUNT_VOLUME, NULL, 0, NULL, 0, &n, NULL);
			CloseHandle(h);
			continue;
		}
		/* Demonter oblige Windows a relire le volume modifie. */
		if (!DeviceIoControl(h, FSCTL_DISMOUNT_VOLUME, NULL, 0, NULL, 0, &n, NULL))
			fprintf(stderr, "%s : demontage impossible, erreur %lu / dismount failed.\n", targets[i]->name, GetLastError());
		DeviceIoControl(h, FSCTL_UNLOCK_VOLUME, NULL, 0, NULL, 0, &n, NULL);
		CloseHandle(h);
		targets[i]->locked = NULL;
	}
}

static HANDLE lock_volume(struct target *t)
{
	static int registered;
	HANDLE h;
	DWORD n;
	int attempt;

	if (t->locked)
		return t->locked;
	h = open_handle(t, 1);
	if (h == INVALID_HANDLE_VALUE)
		return h;
	for (attempt = 0; !DeviceIoControl(h, FSCTL_LOCK_VOLUME, NULL, 0, NULL, 0, &n, NULL); attempt++) {
		if (attempt == 10) {
			fprintf(stderr, "%s est utilise par un autre programme ; rien n'a ete ecrit / is in use, nothing was written.\n", t->name);
			CloseHandle(h);
			errno = EBUSY;
			return INVALID_HANDLE_VALUE;
		}
		Sleep(300);
	}
	if (!registered++)
		atexit(release_volumes);
	return t->locked = h;
}

/*
 * L'ancien systeme de fichiers va etre remplace : il doit partir avant la premiere ecriture. Celui d'exFAT, demonte
 * apres, remet son premier secteur sur le nouveau, qui n'est alors plus reconnu.
 */
int win_replace(int fd)
{
	struct target *t = files[fd - FIRST_FD].target;
	DWORD n;

	if (!t->volume || !t->locked || t->replaced)
		return 0;
	if (!DeviceIoControl(t->locked, FSCTL_DISMOUNT_VOLUME, NULL, 0, NULL, 0, &n, NULL)) {
		fprintf(stderr, "%s : demontage impossible, erreur %lu ; rien n'a ete ecrit / dismount failed, nothing was written.\n",
			t->name, GetLastError());
		return -1;
	}
	t->replaced = 1;
	return 0;
}

/* Une fois demontes, les drivers de FAT et d'exFAT ne vident plus le cache du disque : il faut rouvrir le volume. */
static BOOL flush_volume(struct target *t)
{
	HANDLE h;
	DWORD n;
	int i;

	if (FlushFileBuffers(t->locked))
		return TRUE;
	if (!t->replaced || GetLastError() != ERROR_NOT_READY)
		return FALSE;
	/* Tant que l'ancien acces existe, exFAT refuse le nouveau */
	DeviceIoControl(t->locked, FSCTL_UNLOCK_VOLUME, NULL, 0, NULL, 0, &n, NULL);
	CloseHandle(t->locked);
	for (i = 0; (h = CreateFileA(t->name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
				     0, NULL)) == INVALID_HANDLE_VALUE && GetLastError() == ERROR_NOT_READY && i < 10; i++)
		Sleep(300);
	if (h != INVALID_HANDLE_VALUE)
		DeviceIoControl(h, FSCTL_ALLOW_EXTENDED_DASD_IO, NULL, 0, NULL, 0, &n, NULL);
	for (i = 0; i < MAX_FD; i++)
		if (files[i].target == t && files[i].handle == t->locked)
			files[i].handle = h;
	t->locked = h == INVALID_HANDLE_VALUE ? NULL : h;
	if (!t->locked)
		return FALSE;
	for (i = 0; !DeviceIoControl(h, FSCTL_LOCK_VOLUME, NULL, 0, NULL, 0, &n, NULL); i++) {
		if (i == 10) {
			SetLastError(ERROR_BUSY);
			return FALSE;
		}
		Sleep(300);
	}
	return FlushFileBuffers(h);
}

int win_open(const char *name, int flags, ...)
{
	struct target *t = find_target(name);
	int i, writable = (flags & (O_RDWR | O_WRONLY)) != 0;
	HANDLE h;

	if (!t)
		return -1;
	for (i = 0; i < MAX_FD && files[i].target; i++)
		;
	if (i == MAX_FD) {
		errno = EMFILE;
		return -1;
	}
	h = t->volume && writable && !win_never_write ? lock_volume(t) :
	    t->locked ? t->locked : open_handle(t, writable && !win_never_write);
	if (h == INVALID_HANDLE_VALUE)
		return -1;
	files[i].target = t;
	files[i].handle = h;
	files[i].pos = 0;
	files[i].writable = writable;
	return FIRST_FD + i;
}

static int slot(int fd)
{
	fd -= FIRST_FD;
	if (fd >= 0 && fd < MAX_FD && files[fd].target)
		return fd;
	errno = EBADF;
	return -1;
}

int win_close(int fd)
{
	int i = slot(fd);

	if (i < 0)
		return -1;
	if (files[i].handle != files[i].target->locked)
		CloseHandle(files[i].handle);
	memset(&files[i], 0, sizeof(files[i]));
	return 0;
}

__s64 win_lseek(int fd, __s64 offset, int from)
{
	int i = slot(fd);

	if (i < 0)
		return -1;
	if (from == SEEK_CUR)
		offset += files[i].pos;
	if (from == SEEK_END || offset < 0) {
		errno = EINVAL;
		return -1;
	}
	return files[i].pos = offset;
}

/* Un volume se lit et s'ecrit par secteurs entiers : tout passe par des pages de 4 Kio. */
static int transfer(int i, __s64 pos, void *data, DWORD size, int write)
{
	OVERLAPPED o = { 0 };
	DWORD done = 0;

	o.Offset = (DWORD)pos;
	o.OffsetHigh = (DWORD)(pos >> 32);
	if (!(write ? WriteFile(files[i].handle, data, size, &done, &o) : ReadFile(files[i].handle, data, size, &done, &o)) &&
	    GetLastError() != ERROR_HANDLE_EOF) {
		set_errno();
		return -1;
	}
	return (int)done;
}

static struct page *find_page(struct target *t, __s64 number)
{
	struct page *p = t->pages[number & 4095];

	while (p && p->number != number)
		p = p->next;
	return p;
}

/* Lit la page qui contient pos ; rend le nombre d'octets valables. */
static int read_page(int i, __s64 number, unsigned char *data)
{
	int n = transfer(i, number * PAGE, data, PAGE, 0);

	if (n < 0 && files[i].target->volume) {	/* derniers secteurs d'un volume non multiple de 4 Kio */
		for (n = 0; n < PAGE && transfer(i, number * PAGE + n, data + n, 512, 0) == 512; n += 512)
			;
		if (!n)
			return -1;
	}
	return n;
}

int win_read(int fd, void *buffer, unsigned size)
{
	int i = slot(fd);
	unsigned char data[PAGE], *out = buffer;
	unsigned done = 0;

	if (i < 0)
		return -1;
	while (done < size) {
		__s64 number = files[i].pos / PAGE;
		unsigned at = (unsigned)(files[i].pos % PAGE), n = size - done;
		struct page *p = find_page(files[i].target, number);
		int have;

		if (!at && n >= PAGE && !files[i].target->pages[number & 4095]) {
			/* Sans page retenue ni decalage : lecture directe d'une page. */
			have = read_page(i, number, out + done);
			n = PAGE;
		} else {
			have = p ? PAGE : read_page(i, number, data);
			if (n > PAGE - at)
				n = PAGE - at;
			if (have > (int)at)
				memcpy(out + done, (p ? p->data : data) + at, min(n, have - at));
		}
		if (have < 0)
			return done ? (int)done : -1;
		if (have <= (int)at)
			break;
		if (n > have - at)
			n = have - at;
		files[i].pos += n;
		done += n;
	}
	return (int)done;
}

int win_write(int fd, const void *buffer, unsigned size)
{
	int i = slot(fd);
	const unsigned char *in = buffer;
	unsigned done = 0;

	if (i < 0)
		return -1;
	if (!files[i].writable) {
		errno = EBADF;
		return -1;
	}
	if (!win_never_write && !(files[i].pos % 512) && !(size % 512)) {
		int n = transfer(i, files[i].pos, (void *)buffer, size, 1);

		if (n > 0)
			files[i].pos += n;
		return n;
	}
	while (done < size) {
		__s64 number = files[i].pos / PAGE;
		unsigned at = (unsigned)(files[i].pos % PAGE), n = min(size - done, PAGE - at);
		struct page *p = find_page(files[i].target, number), local;
		int have = PAGE;

		if (!p) {
			p = win_never_write ? calloc(1, sizeof(*p)) : &local;
			if (!p) {
				errno = ENOMEM;
				return -1;
			}
			have = read_page(i, number, p->data);
			if (have < (int)(at + n)) {
				if (win_never_write)
					free(p);
				errno = EIO;
				return -1;
			}
			if (win_never_write) {
				p->number = number;
				p->next = files[i].target->pages[number & 4095];
				files[i].target->pages[number & 4095] = p;
			}
		}
		memcpy(p->data + at, in + done, n);
		if (!win_never_write && transfer(i, number * PAGE, p->data, have, 1) != have)
			return -1;
		files[i].pos += n;
		done += n;
	}
	return (int)done;
}

int win_fsync(int fd)
{
	int i = slot(fd);

	if (i < 0)
		return -1;
	if (!files[i].writable || win_never_write)
		return 0;
	if (files[i].target->locked && files[i].handle == files[i].target->locked ? flush_volume(files[i].target) :
	    FlushFileBuffers(files[i].handle))
		return 0;
	set_errno();
	return -1;
}

static int fill_stat(HANDLE h, struct target *t, struct win_stat *st)
{
	LARGE_INTEGER size;
	GET_LENGTH_INFORMATION length;
	const char *c;
	DWORD n;

	memset(st, 0, sizeof(*st));
	if (t->volume) {
		if (!DeviceIoControl(h, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &length, sizeof(length), &n, NULL)) {
			set_errno();
			return -1;
		}
		size = length.Length;
	} else if (!GetFileSizeEx(h, &size)) {
		set_errno();
		return -1;
	}
	st->st_mode = t->volume ? S_IFBLK : S_IFREG;
	st->st_size = size.QuadPart;
	if (t->volume) {	/* numero stable d'une execution a l'autre, pour l'annulation */
		for (c = t->name; *c; c++)
			st->st_rdev = st->st_rdev * 31 + toupper((unsigned char)*c);
		st->st_rdev = 0x10000 | (st->st_rdev & 0xffff);
	}
	return 0;
}

int win_fstat(int fd, struct win_stat *st)
{
	int i = slot(fd);

	return i < 0 ? -1 : fill_stat(files[i].handle, files[i].target, st);
}

/* Pour un nom quelconque, y compris un fichier d'annulation ou un journal. */
int win_stat(const char *name, struct win_stat *st)
{
	struct _stat64 file;
	char path[MAX_PATH];
	int volume = device_name(name, path), ret;
	struct target *t;
	HANDLE h;

	if (volume == 1) {
		if (!(t = find_target(name)) || (h = t->locked ? t->locked : open_handle(t, 0)) == INVALID_HANDLE_VALUE)
			return -1;
		ret = fill_stat(h, t, st);
		if (h != t->locked)
			CloseHandle(h);
		return ret;
	}
	if (_stat64(name, &file))
		return -1;
	memset(st, 0, sizeof(*st));
	st->st_mode = file.st_mode;
	st->st_size = file.st_size;
	return 0;
}

unsigned long count_blocks(const char *filename, int blocksize)
{
	struct win_stat st;
	__u64 blocks;

	if (!find_target(filename) || win_stat(filename, &st))
		return 0;
	/* Comme sous Linux : multiple de 64 Kio. */
	blocks = (__u64)st.st_size / 65536 * 65536 / blocksize;
	if (blocks > 0xffffffffULL)
		die("count_blocks: volume too large");
	return (unsigned long)blocks;
}

static int read_other(void *context, unsigned __int64 offset, unsigned char *page)
{
	int fd = *(int *)context;

	return win_lseek(fd, offset, SEEK_SET) == (__s64)offset && win_read(fd, page, PAGE) == PAGE;
}

/*
 * Un ancien superbloc ReiserFS peut rester sur un disque donne depuis a un RAID, a LVM, a LUKS ou a un autre
 * systeme de fichiers. Le reparer detruirait ce qui s'y trouve. Rend 0 si rien de tel n'est la.
 */
int win_holds_other(int fd)
{
	unsigned char page[PAGE];
	struct win_stat st;
	int other = win_fstat(fd, &st) ? -1 : RfsdHoldsOther(read_other, &fd, st.st_size, page);

	win_lseek(fd, 0, SEEK_SET);
	if (other > 0)
		fprintf(stderr, "Ce volume appartient a un RAID, a LVM, a LUKS ou a un autre systeme de fichiers : refuse, rien n'a ete ecrit.\n"
			"This volume belongs to a RAID array, LVM, LUKS or another file system: refused, nothing was written.\n");
	else if (other < 0)
		fprintf(stderr, "Le debut ou la fin du volume est illisible : copier d'abord le disque, puis reparer la copie. Rien n'a ete ecrit.\n"
			"The beginning or the end of the volume cannot be read: copy the disk first, then repair the copy. Nothing was written.\n");
	return other;
}

struct part { HANDLE disk; __s64 start; };

static int read_part(void *context, unsigned __int64 offset, unsigned char *page)
{
	struct part *part = context;
	LARGE_INTEGER at;
	DWORD n;

	at.QuadPart = part->start + offset;
	return SetFilePointerEx(part->disk, at, NULL, FILE_BEGIN) && ReadFile(part->disk, page, PAGE, &n, NULL) && n == PAGE;
}

/*
 * Les endroits d'un volume BitLocker deverrouille ou rien ne peut etre ecrit. Seule la partition, lue par le
 * disque, les donne. Rend leur nombre, 0 si ce n'est pas BitLocker, -1 s'ils ne peuvent pas etre connus.
 */
int win_fve_areas(int fd, unsigned __int64 areas[4][2])
{
	int i = slot(fd), n;
	unsigned char *page;
	struct { VOLUME_DISK_EXTENTS e; DISK_EXTENT more[31]; } disks;
	struct win_stat st;
	struct part part;
	char name[40];
	DWORD got;

	if (i < 0 || win_fstat(fd, &st))
		return -1;
	if (!files[i].target->volume)
		return 0;
	/* Sans disque connu dessous, comme avec VeraCrypt, ce n'est pas BitLocker. */
	if (!DeviceIoControl(files[i].handle, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, &disks, sizeof(disks), &got, NULL)) {
		DWORD error = GetLastError();

		if (error == ERROR_INVALID_FUNCTION || error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_PARAMETER)
			return 0;
		/* Une question sans reponse n'est pas un non */
		fprintf(stderr, "Windows ne dit pas sur quel disque est ce volume (erreur %lu) : refuse, rien n'a ete ecrit.\n"
			"Windows does not say which disk this volume is on (error %lu): refused, nothing was written.\n", error, error);
		return -1;
	}
	if (!disks.e.NumberOfDiskExtents)
		return 0;
	sprintf(name, "\\\\.\\PhysicalDrive%lu", disks.e.Extents[0].DiskNumber);
	part.start = disks.e.Extents[0].StartingOffset.QuadPart;
	part.disk = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	page = _aligned_malloc(PAGE, PAGE);
	n = page && part.disk != INVALID_HANDLE_VALUE ? RfsdFindFveAreas(read_part, &part, st.st_size, page, (RFSD_FVE_AREA *)areas) : -1;
	_aligned_free(page);
	if (part.disk != INVALID_HANDLE_VALUE)
		CloseHandle(part.disk);
	if (n < 0)
		fprintf(stderr, "Les zones de BitLocker ne peuvent pas etre lues sur le disque : refuse, rien n'a ete ecrit.\n"
			"The areas of BitLocker cannot be read from the disk: refused, nothing was written.\n");
	return n;
}

/* mkreiserfs efface deja le debut ; la marque d'un ancien RAID peut aussi etre a la fin. */
void win_clear_raid(int fd)
{
	unsigned char page[PAGE];
	struct win_stat st;
	unsigned __int64 offset;
	int i;

	if (win_fstat(fd, &st))
		return;
	for (i = 0; i < 2; i++) {
		offset = RfsdRaidOffset(st.st_size, i);
		if (!offset || !read_other(&fd, offset, page) || !RfsdIsRaid(page, offset))
			continue;
		memset(page, 0, PAGE);
		if (win_lseek(fd, offset, SEEK_SET) != (__s64)offset || win_write(fd, page, PAGE) != PAGE)
			fprintf(stderr, "L'ancienne marque de RAID n'a pas pu etre effacee / the old RAID mark could not be cleared.\n");
	}
}
