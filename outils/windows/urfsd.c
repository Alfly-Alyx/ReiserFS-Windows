/*
 * urfsd.dll : module que chkdsk, format et VolFormat chargent pour un volume RFSD.
 * Windows forme le nom du module avec "U" suivi du systeme de fichiers annonce par le driver.
 * Le travail est fait par reiserfsck.exe et mkreiserfs.exe, dans le dossier note dans
 * HKLM\SOFTWARE\rfsd (valeur Dossier) ou, a defaut, dans celui de cette DLL.
 *
 * ChkdskEx : interface commune de VolFormat, dont uraw.dll nous appelle ; voir volformat/volchk.h.
 * FormatEx : interface non documentee par Microsoft, relevee sur format.com de Windows 10 (19045) et
 * Windows 11 (26100) ; elle y est identique.
 * FormatVolume : interface de VolFormat, https://github.com/Alfly-Alyx/VolFormat
 * Licence : GPL v2.
 */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include "../volformat/volume.h"
#include "../volformat/volchk.h"

/* Chaine de ulib.dll : seul le texte, a l'octet 16, nous interesse. */
typedef struct { void *table; void *reserved; WCHAR *text; } ULIB_STRING;

typedef struct {
	USHORT major, minor;
	ULONG flags;
	ULIB_STRING *label;
	ULONG cluster_size;
} FORMAT_PARAM;

#define FORMAT_QUICK 1
#define LABEL_MAX 16
#define BLOCK 4096
#define CHUNK (1024 * 1024)

#define CHKDSK_DISMOUNT 0x100	/* chkdsk /x */

/* Codes de sortie de reiserfsck */
#define FSCK_OK 0
#define FSCK_FIXED 1
#define FSCK_REBOOT 2
#define FSCK_FATAL 4
#define FSCK_FIXABLE 6

static HMODULE self;

static void say(const char *text)
{
	HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
	DWORD n;

	if (out && out != INVALID_HANDLE_VALUE)
		WriteFile(out, text, (DWORD)strlen(text), &n, NULL);
}

/* Le nom vient de Windows, mais il finit sur une ligne de commande : seuls les noms de volume passent. */
static BOOL valid_volume(const WCHAR *s)
{
	size_t n = s ? wcsnlen(s, 100) : 0;

	return n >= 2 && n < 100 &&
	    wcsspn(s, L"\\?.:{}-0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") == n;
}

static BOOL tool_path(const WCHAR *tool, WCHAR *path)
{
	WCHAR *slash;
	DWORD n = MAX_PATH * sizeof(WCHAR);

	if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\rfsd", L"Dossier", RRF_RT_REG_SZ, NULL, path, &n) != ERROR_SUCCESS) {
		n = GetModuleFileNameW(self, path, MAX_PATH);
		if (!n || n >= MAX_PATH || !(slash = wcsrchr(path, L'\\')))
			return FALSE;
		*slash = 0;
	}
	if (wcslen(path) + wcslen(tool) + 2 > MAX_PATH)
		return FALSE;
	wcscat_s(path, MAX_PATH, L"\\");
	wcscat_s(path, MAX_PATH, tool);
	return TRUE;
}

/* Lance un outil et rend son code de sortie, ou -1. */
static int run(const WCHAR *tool, const WCHAR *arguments, BOOL protect)
{
	WCHAR path[MAX_PATH], line[1024];
	STARTUPINFOW si = { sizeof(si) };
	PROCESS_INFORMATION pi;
	DWORD code = (DWORD)-1;

	if (!tool_path(tool, path))
		return -1;
	if (swprintf_s(line, _countof(line), L"\"%s\" %s", path, arguments) < 0)
		return -1;
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
	si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
	si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
	/* Pendant une ecriture, Ctrl+C ne doit pas arreter l'outil au milieu : groupe a part. */
	if (!CreateProcessW(path, line, NULL, NULL, TRUE,
			    (protect ? CREATE_NEW_PROCESS_GROUP : 0) | (GetConsoleWindow() ? 0 : CREATE_NO_WINDOW),
			    NULL, NULL, &si, &pi)) {
		say("urfsd : outil ReiserFS introuvable / ReiserFS tool not found.\r\n");
		return -1;
	}
	CloseHandle(pi.hThread);
	WaitForSingleObject(pi.hProcess, INFINITE);
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hProcess);
	return (int)code;
}

/* Marques d'un autre systeme de fichiers. Une ancienne marque ReiserFS peut rester apres un formatage en NTFS. */
static BOOL other_filesystem(const BYTE *b)
{
	static const struct { USHORT offset; const char *text; } marks[] = {
		{ 3, "NTFS    " }, { 3, "EXFAT   " }, { 3, "ReFS" }, { 3, "-FVE-FS-" }, { 54, "FAT1" }, { 82, "FAT32" },
		{ 0, "XFSB" }, { 1080, "\x53\xEF" }, { 1024, "H+" }, { 1024, "HX" }, { 32769, "CD001" },
		{ 0, "LUKS\xBA\xBE" }, { 512, "LABELONE" }, { 4086, "SWAPSPACE2" },
	};
	size_t i;

	for (i = 0; i < _countof(marks); i++)
		if (!memcmp(b + marks[i].offset, marks[i].text, strlen(marks[i].text)))
			return TRUE;
	return FALSE;
}

/* Chemin NT (\??\X: ou \Device\...) ou nom ordinaire, ouvert avec tous les partages. */
static HANDLE open_volume(const WCHAR *name, DWORD access)
{
	WCHAR path[160];
	const WCHAR *prefix = L"";

	if (!wcsncmp(name, L"\\??\\", 4)) {
		prefix = L"\\\\?\\";
		name += 4;
	} else if (!_wcsnicmp(name, L"\\Device\\", 8)) {
		prefix = L"\\\\?\\GLOBALROOT";
	}
	if (swprintf_s(path, _countof(path), L"%s%s", prefix, name) < 0) {
		SetLastError(ERROR_INVALID_NAME);
		return INVALID_HANDLE_VALUE;
	}
	return CreateFileW(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
}

/*
 * Rend 0 si le volume est bien du ReiserFS, sinon un code d'erreur Win32. Ouvert en lecture seule : le module
 * commun de VolFormat, ou un autre programme, peut nous passer n'importe quel disque, et rien ne doit y etre ecrit.
 */
static DWORD check_reiserfs(const WCHAR *name)
{
	enum { SUPER = 65536, LENGTH = 2 * SUPER };
	GET_LENGTH_INFORMATION length;
	LARGE_INTEGER size;
	ULONG blocks;
	USHORT block;
	HANDLE volume;
	BYTE *b;
	DWORD n, rc = ERROR_UNRECOGNIZED_VOLUME;

	volume = open_volume(name, GENERIC_READ);
	if (volume == INVALID_HANDLE_VALUE)
		return GetLastError();
	b = VirtualAlloc(NULL, LENGTH, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
	if (DeviceIoControl(volume, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &length, sizeof(length), &n, NULL))
		size = length.Length;
	else if (!GetFileSizeEx(volume, &size))
		size.QuadPart = 0;
	if (!b) {
		rc = ERROR_NOT_ENOUGH_MEMORY;
	} else if (size.QuadPart < LENGTH) {
		;	/* trop petit pour du ReiserFS */
	} else if (!ReadFile(volume, b, LENGTH, &n, NULL)) {
		rc = GetLastError();
	} else if (n == LENGTH && !other_filesystem(b)) {
		memcpy(&blocks, b + SUPER, 4);
		memcpy(&block, b + SUPER + 44, 2);
		if ((!memcmp(b + SUPER + 52, "ReIsErFs", 8) || !memcmp(b + SUPER + 52, "ReIsEr2Fs", 9) ||
		      !memcmp(b + SUPER + 52, "ReIsEr3Fs", 9)) &&
		    block >= 512 && !(block & (block - 1)) && blocks && (ULONGLONG)blocks * block <= (ULONGLONG)size.QuadPart)
			rc = ERROR_SUCCESS;
	}
	if (b)
		VirtualFree(b, 0, MEM_RELEASE);
	CloseHandle(volume);
	return rc;
}

/* chkdsk /x : les fichiers ouverts deviennent invalides, puis reiserfsck verrouille le volume lui-meme. */
static void dismount(const WCHAR *name)
{
	HANDLE volume = open_volume(name, GENERIC_READ | GENERIC_WRITE);
	DWORD n;

	if (volume == INVALID_HANDLE_VALUE)
		return;
	if (!DeviceIoControl(volume, FSCTL_LOCK_VOLUME, NULL, 0, NULL, 0, &n, NULL))
		DeviceIoControl(volume, FSCTL_DISMOUNT_VOLUME, NULL, 0, NULL, 0, &n, NULL);
	CloseHandle(volume);
}

/* Le pilote a rencontre un defaut, ou reiserfsck a laisse sa marque : le volume reste en lecture seule. */
static BOOL is_dirty(const WCHAR *name)
{
	HANDLE volume = open_volume(name, GENERIC_READ);
	DWORD n;
	ULONG state = 0;
	BOOL ok;

	if (volume == INVALID_HANDLE_VALUE)
		return FALSE;
	ok = DeviceIoControl(volume, FSCTL_IS_VOLUME_DIRTY, NULL, 0, &state, sizeof(state), &n, NULL);
	CloseHandle(volume);
	return ok && (state & VOLUME_IS_DIRTY);
}

/*
 * chkdsk ne regarde que *status : toujours rempli. Rien n'est ecrit sans fix, quelles que soient les options.
 * De celles-ci, seule /x sert ; /v, /r et les autres n'ont pas d'equivalent dans reiserfsck.
 */
__declspec(dllexport) BOOL WINAPI ChkdskEx(PVOLCHK_STRING volume, PVOID message, BOOLEAN fix, PVOLCHK_OPTIONS options, PULONG status)
{
	WCHAR arguments[256];
	DWORD rc;
	int code;
	BOOL dirty;

	(void)message;
	if (status)
		*status = VOLCHK_FAILED;
	if (!volume || !valid_volume(volume->String)) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return FALSE;
	}
	rc = check_reiserfs(volume->String);
	if (rc) {
		say(rc == ERROR_UNRECOGNIZED_VOLUME ?
		    "urfsd : ce volume n'est pas du ReiserFS, rien n'a ete ecrit / not a ReiserFS volume, nothing was written.\r\n" :
		    "urfsd : volume illisible, rien n'a ete ecrit / the volume cannot be read, nothing was written.\r\n");
		SetLastError(rc);
		return FALSE;
	}
	dirty = is_dirty(volume->String);
	if (fix && options && (options->Flags & CHKDSK_DISMOUNT))
		dismount(volume->String);
	/* reiserfsck --fix-fixable rend FSCK_FIXED meme s'il n'a rien trouve : seul --check dit si le volume etait sain. */
	swprintf_s(arguments, _countof(arguments), L"--check --yes --quiet %s", volume->String);
	code = run(L"reiserfsck.exe", arguments, FALSE);
	/* Un journal illisible ou la marque seule passent --check : la reparation les efface, et remonte le volume. */
	if (fix && (code == FSCK_FIXABLE || (code == FSCK_OK && dirty))) {
		swprintf_s(arguments, _countof(arguments), L"--fix-fixable --yes --quiet %s", volume->String);
		code = run(L"reiserfsck.exe", arguments, TRUE);
	}
	if (code == FSCK_OK || (fix && (code == FSCK_FIXED || code == FSCK_REBOOT))) {
		if (status)
			*status = code == FSCK_OK ? VOLCHK_CLEAN : VOLCHK_FIXED;
		return TRUE;
	}
	if (code != FSCK_FATAL && code != FSCK_FIXABLE) {	/* pas verifie : volume occupe, outil absent... */
		SetLastError(code == -1 ? ERROR_FILE_NOT_FOUND : ERROR_CAN_NOT_COMPLETE);
		return FALSE;
	}
	if (!fix)
		say("\r\nchkdsk /F repare les erreurs simples / fixes simple errors.\r\n");
	say("Si reiserfsck demande --rebuild-tree : sauvegarder d'abord le disque, puis lancer reiserfsck --rebuild-tree.\r\n"
	    "If reiserfsck asks for --rebuild-tree: back up the disk first, then run reiserfsck --rebuild-tree.\r\n");
	return TRUE;	/* verifie, il reste des erreurs */
}

/* 16 octets dans le superbloc ; le nom finit sur une ligne de commande : jeu de caracteres reduit. */
static DWORD check_label(const WCHAR *s)
{
	size_t i;

	if (s && wcsnlen(s, LABEL_MAX + 1) > LABEL_MAX)
		return ERROR_LABEL_TOO_LONG;
	for (i = 0; s && s[i]; i++)
		if (s[i] <= 32 || s[i] > 126 || wcschr(L"\"\\%", s[i]))
			return ERROR_INVALID_NAME;
	return ERROR_SUCCESS;
}

static int make(const WCHAR *volume, const WCHAR *label)
{
	WCHAR arguments[256];

	if (!label)
		label = L"";
	swprintf_s(arguments, _countof(arguments), L"-f -f %s%s%s %s", *label ? L"-l \"" : L"", label, *label ? L"\"" : L"", volume);
	return run(L"mkreiserfs.exe", arguments, TRUE);
}

/* format a deja demande la confirmation : -f -f evite de la redemander. */
__declspec(dllexport) BOOLEAN WINAPI FormatEx(ULIB_STRING *volume, void *message, FORMAT_PARAM *param, ULONG media)
{
	const WCHAR *label = param && param->label ? param->label->text : NULL;

	(void)message;
	(void)media;
	if (!volume || !valid_volume(volume->text))
		return FALSE;
	switch (check_label(label)) {
	case ERROR_LABEL_TOO_LONG:
		say("Nom de volume trop long : 16 caracteres au plus / label too long: 16 characters at most.\r\n");
		return FALSE;
	case ERROR_INVALID_NAME:
		say("Nom de volume : lettres sans accent, chiffres et - _ . seulement / label: plain letters, digits and - _ . only.\r\n");
		return FALSE;
	}
	if (param && param->cluster_size && param->cluster_size != BLOCK) {
		say("ReiserFS : seule la taille d'unite de 4096 octets est acceptee / only 4096-byte units are accepted.\r\n");
		return FALSE;
	}
	if (!param || !(param->flags & FORMAT_QUICK))
		say("ReiserFS : formatage rapide seulement, la surface n'est pas verifiee / quick format only, no surface scan.\r\n");
	return make(volume->text, label) == 0;
}

static DWORD wipe(const VOLFMT_REQUEST *request, VOLUME *volume, const void *zeros)
{
	ULONGLONG size = volume->Size / volume->SectorSize * volume->SectorSize, done, length;
	DWORD rc, n;

	/* D'abord les deux bouts : c'est la que se trouvent les signatures de l'ancien systeme. */
	rc = VolumeWrite(volume, 0, zeros, CHUNK);
	if (!rc)
		rc = VolumeWrite(volume, size - CHUNK, zeros, CHUNK);
	length = request->Flags & VOLFMT_QUICK ? 0 : size;
	for (done = 0; !rc && done < length; done += n) {
		n = length - done < CHUNK ? (DWORD)(length - done) : CHUNK;
		rc = VolumeWrite(volume, done, zeros, n);
		if (!rc && !request->Progress(request->Context, (ULONG)((done + n) * 95 / length)))
			rc = ERROR_CANCELLED;
	}
	return rc ? rc : VolumeFlush(volume);
}

/* Interface de VolFormat : rend un code d'erreur Win32, voir volfmt.h. */
DWORD WINAPI FormatVolume(const VOLFMT_REQUEST *request)
{
	WCHAR path[MAX_PATH];
	VOLUME volume;
	void *zeros;
	DWORD rc;
	int code;

	/* Tout ce qui peut etre refuse l'est avant de toucher au volume. */
	if (!request || request->Size < sizeof(*request) || !request->Progress || !valid_volume(request->Volume) ||
	    (request->BlockSize && request->BlockSize != BLOCK))
		return ERROR_INVALID_PARAMETER;
	rc = check_label(request->Label);
	if (rc)
		return rc;
	if (!tool_path(L"mkreiserfs.exe", path) || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
		return ERROR_FILE_NOT_FOUND;
	zeros = VirtualAlloc(NULL, CHUNK, MEM_COMMIT, PAGE_READONLY);
	if (!zeros)
		return ERROR_NOT_ENOUGH_MEMORY;
	rc = VolumeAcquire(request, &volume);
	if (!rc) {
		if (volume.Size < 33ULL * CHUNK)	/* le journal seul prend 32 Mio */
			rc = ERROR_DISK_FULL;
		else if (volume.Size / BLOCK > 0xffffffffULL)
			rc = ERROR_NOT_SUPPORTED;
		else
			rc = wipe(request, &volume, zeros);
		VolumeRelease(request, &volume);
	}
	VirtualFree(zeros, 0, MEM_RELEASE);
	if (rc)
		return rc;
	/* mkreiserfs verrouille le volume a son tour et ecrit le superbloc en dernier. */
	code = make(request->Volume, request->Label);
	if (code)
		return code == -1 ? ERROR_OPEN_FAILED : ERROR_WRITE_FAULT;
	request->Progress(request->Context, 100);
	return ERROR_SUCCESS;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
	(void)reserved;
	if (reason == DLL_PROCESS_ATTACH) {
		self = instance;
		DisableThreadLibraryCalls(instance);
	}
	return TRUE;
}
