/*
 * unlock.c : « Déverrouiller avec ReiserFS » / "Unlock with ReiserFS".
 *
 * Le menu du clic droit lance « rundll32 urfsd.dll,UnlockW X:\ » sur un disque, sans rien derriere sur « Ce PC ».
 * Cette partie de urfsd.dll montre les volumes LUKS, demande le mot de passe avec la fenetre de Windows, trouve la
 * cle (luks.c), regarde si le volume contient du ReiserFS, puis donne la cle au driver (sys/src/luks.c).
 *
 * Un volume qui contient autre chose est laisse tel quel : la cle est effacee, rien n'est ecrit.
 * Le mot de passe et la cle ne vont ni dans un fichier, ni dans un journal, ni sur une ligne de commande.
 * Licence : GPL v2.
 */
#include <windows.h>
#include <winioctl.h>
#include <initguid.h>
#include <ntddvol.h>
#include <cfgmgr32.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincred.h>
#include <stdio.h>
#include "luks.h"
#include "unlock.h"
#include "../../sys/inc/rfsother.h"

#define MOTS_MAX (CREDUI_MAX_PASSWORD_LENGTH + 1)
#define VOLUMES 64

/* De mountdev.h, qui n'est livre qu'avec de quoi compiler un driver */
#ifndef IOCTL_MOUNTDEV_QUERY_DEVICE_NAME
#define IOCTL_MOUNTDEV_QUERY_DEVICE_NAME CTL_CODE(0x4D, 2, METHOD_BUFFERED, FILE_ANY_ACCESS)
typedef struct { USHORT NameLength; WCHAR Name[1]; } MOUNTDEV_NAME;
#endif

/* {7f108a28-9833-4b3b-b780-2c6b5fa5c062} : volumes que Windows ne montre pas, comme les partitions Linux */
DEFINE_GUID(HIDDEN_VOLUMES, 0x7f108a28L, 0x9833, 0x4b3b, 0xb7, 0x80, 0x2c, 0x6b, 0x5f, 0xa5, 0xc0, 0x62);
DEFINE_GUID(VOLUMES_OF_WINDOWS, 0x53f5630dL, 0xb6bf, 0x11d0, 0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b);

struct volume {
	WCHAR device[RFSD_LUKS_NAME];	/* \Device\HarddiskVolume3 */
	WCHAR open[RFSD_LUKS_NAME];	/* nom du volume dechiffre, ou vide */
	WCHAR text[160];		/* pour l'utilisateur */
};

static HMODULE module;

void unlock_module(HMODULE m) { module = m; }

/* ------------------------------------------------------------------ textes */

static BOOL french(void)
{
	return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_FRENCH;
}
#define T(en, fr) (french() ? fr : en)

static const WCHAR *reason(DWORD rc)
{
	switch (rc) {
	case LUKS_NOT_LUKS:
		return T(L"This volume is not a LUKS volume.", L"Ce volume n'est pas un volume LUKS.");
	case LUKS_BAD_PASSWORD:
		return T(L"Wrong password.", L"Mot de passe incorrect.");
	case LUKS_DAMAGED:
		return T(L"The LUKS header is damaged. Do not write anything to this disk. A copy made by \"cryptsetup luksHeaderBackup\" can be restored under Linux.",
			 L"L'en-tête LUKS est abîmé. N'écrivez rien sur ce disque. Une copie faite par « cryptsetup luksHeaderBackup » peut être remise sous Linux.");
	case LUKS_CIPHER:
		return T(L"This volume uses an encryption that this driver does not know. It knows AES-XTS and AES-CBC-ESSIV.",
			 L"Ce volume utilise un chiffrement que ce driver ne connaît pas. Il connaît AES-XTS et AES-CBC-ESSIV.");
	case LUKS_HASH:
		return T(L"This volume uses a hash that Windows does not have, such as RIPEMD-160 or Whirlpool.",
			 L"Ce volume utilise une empreinte que Windows n'a pas, comme RIPEMD-160 ou Whirlpool.");
	case LUKS_REENCRYPT:
		return T(L"An encryption change was started on this volume and is not finished. Finish it under Linux with \"cryptsetup reencrypt\".",
			 L"Un changement de chiffrement a commencé sur ce volume et n'est pas fini. Terminez-le sous Linux avec « cryptsetup reencrypt ».");
	case LUKS_INTEGRITY:
		return T(L"This volume uses LUKS integrity protection, which this driver does not support.",
			 L"Ce volume utilise le contrôle d'intégrité de LUKS, que ce driver ne prend pas en charge.");
	case LUKS_DETACHED:
		return T(L"The LUKS header and the data of this volume are on separate disks, which this driver does not support.",
			 L"L'en-tête LUKS et les données de ce volume sont sur des disques séparés, ce que ce driver ne prend pas en charge.");
	case LUKS_UNSUPPORTED:
		return T(L"This volume uses a LUKS feature that this driver does not know.",
			 L"Ce volume utilise une fonction de LUKS que ce driver ne connaît pas.");
	case LUKS_MEMORY:
		return T(L"Not enough free memory to check the password. This volume asks for a lot of it. Close some programs and try again.",
			 L"Pas assez de mémoire libre pour vérifier le mot de passe. Ce volume en demande beaucoup. Fermez des programmes et recommencez.");
	case LUKS_READ_ERROR:
		return T(L"The disk cannot be read.", L"Le disque ne peut pas être lu.");
	case UNLOCK_NOT_REISERFS:
		return T(L"The password is right, but this volume does not contain ReiserFS. Nothing was changed on it.",
			 L"Le mot de passe est bon, mais ce volume ne contient pas de ReiserFS. Rien n'y a été changé.");
	case UNLOCK_BUSY:
		return T(L"Another program is using this volume.", L"Un autre programme utilise ce volume.");
	case UNLOCK_DENIED:
		return T(L"Administrator rights are needed.", L"Il faut les droits d'administrateur.");
	case UNLOCK_NO_DRIVER:
		return T(L"The ReiserFS driver is not running. Restart Windows and try again.",
			 L"Le driver ReiserFS n'est pas en marche. Redémarrez Windows et recommencez.");
	}
	return T(L"Windows could not open this volume.", L"Windows n'a pas pu ouvrir ce volume.");
}

/* ------------------------------------------------------------------ volumes */

static BOOL read_volume(void *context, ULONGLONG offset, void *data, DWORD size)
{
	BYTE *buffer = data;
	OVERLAPPED o;
	DWORD n;

	while (size) {
		DWORD part = min(size, 1024 * 1024);

		memset(&o, 0, sizeof(o));
		o.Offset = (DWORD)offset;
		o.OffsetHigh = (DWORD)(offset >> 32);
		if (!ReadFile((HANDLE)context, buffer, part, &n, &o) || n != part)
			return FALSE;
		buffer += part;
		offset += part;
		size -= part;
	}
	return TRUE;
}

static HANDLE open_path(const WCHAR *path, DWORD access)
{
	return CreateFileW(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
}

static HANDLE open_device(const WCHAR *device, DWORD access)
{
	WCHAR path[RFSD_LUKS_NAME + 32];

	swprintf_s(path, _countof(path), L"\\\\?\\GLOBALROOT%s", device);
	return open_path(path, access);
}

static BOOL device_name(HANDLE volume, WCHAR name[RFSD_LUKS_NAME])
{
	union { MOUNTDEV_NAME n; WCHAR room[RFSD_LUKS_NAME + 2]; } b;
	DWORD n;

	if (!DeviceIoControl(volume, IOCTL_MOUNTDEV_QUERY_DEVICE_NAME, NULL, 0, &b, sizeof(b), &n, NULL) ||
	    b.n.NameLength / sizeof(WCHAR) >= RFSD_LUKS_NAME)
		return FALSE;
	memcpy(name, b.n.Name, b.n.NameLength);
	name[b.n.NameLength / sizeof(WCHAR)] = 0;
	return TRUE;
}

static ULONGLONG volume_size(HANDLE volume)
{
	GET_LENGTH_INFORMATION length;
	DWORD n;

	return DeviceIoControl(volume, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &length, sizeof(length), &n, NULL) ?
	    (ULONGLONG)length.Length.QuadPart : 0;
}

static HANDLE driver(void)
{
	return open_path(L"\\\\.\\Rfsd", GENERIC_READ | GENERIC_WRITE);
}

/* Lettre d'un volume, ou 0. */
static WCHAR letter_of(const WCHAR *device)
{
	WCHAR name[3] = L"A:", target[RFSD_LUKS_NAME];

	for (; name[0] <= L'Z'; name[0]++)
		if (QueryDosDeviceW(name, target, _countof(target)) && !wcscmp(target, device))
			return name[0];
	return 0;
}

static DWORD open_volumes(RFSD_LUKS_ENTRY *list, DWORD count)
{
	HANDLE d = driver();
	DWORD n = 0;

	if (d == INVALID_HANDLE_VALUE)
		return 0;
	if (!DeviceIoControl(d, IOCTL_RFSD_LUKS_LIST, NULL, 0, list, count * sizeof(*list), &n, NULL))
		n = 0;
	CloseHandle(d);
	return n / sizeof(*list);
}

/* Le texte montre a l'utilisateur : disque, partition, taille, nom donne sous Linux. */
static void describe(HANDLE volume, const BYTE *header, struct volume *v)
{
	STORAGE_DEVICE_NUMBER number;
	WCHAR where[64] = L"", label[52] = L"";
	double size = (double)volume_size(volume) / (1024.0 * 1024 * 1024);
	char name[49];
	DWORD n;

	if (DeviceIoControl(volume, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, &number, sizeof(number), &n, NULL))
		swprintf_s(where, _countof(where), T(L"Disk %lu, partition %lu", L"Disque %lu, partition %lu"),
			   number.DeviceNumber, number.PartitionNumber);
	else
		wcscpy_s(where, _countof(where), wcsrchr(v->device, L'\\') + 1);
	if (header && header[7] == 2 && header[24]) {
		memcpy(name, header + 24, 48);
		name[48] = 0;
		label[0] = L' ';
		MultiByteToWideChar(CP_UTF8, 0, name, -1, label + 1, _countof(label) - 1);
	}
	swprintf_s(v->text, _countof(v->text), T(L"%s, %.1f GB%s", L"%s, %.1f Go%s"), where, size, label);
}

/* Ajoute un volume s'il est chiffre par LUKS, ou deja ouvert par le driver. */
static int add_volume(const WCHAR *path, struct volume *list, int count, const RFSD_LUKS_ENTRY *opened, DWORD opened_count)
{
	struct volume *v = &list[count];
	BYTE header[4096];
	HANDLE h;
	DWORD i;
	int k;

	if (count >= VOLUMES)
		return count;
	memset(v, 0, sizeof(*v));
	h = open_path(path, 0);
	if (h == INVALID_HANDLE_VALUE)
		return count;
	if (!device_name(h, v->device)) {
		CloseHandle(h);
		return count;
	}
	for (k = 0; k < count; k++)
		if (!wcscmp(list[k].device, v->device)) {
			CloseHandle(h);
			return count;
		}
	for (i = 0; i < opened_count; i++)
		if (!_wcsicmp(opened[i].Source, v->device)) {
			/* Le driver le garde verrouille : on ne peut plus le lire */
			wcscpy_s(v->open, _countof(v->open), opened[i].Name);
			describe(h, NULL, v);
			CloseHandle(h);
			return count + 1;
		}
	CloseHandle(h);
	h = open_path(path, GENERIC_READ);
	if (h == INVALID_HANDLE_VALUE)
		return count;
	if (read_volume(h, 0, header, sizeof(header)) && !memcmp(header, "LUKS\xBA\xBE", 6)) {
		describe(h, header, v);
		count++;
	}
	CloseHandle(h);
	return count;
}

/* Tous les volumes, y compris ceux que Windows ne montre pas. */
static int find_volumes(struct volume *list)
{
	const GUID *kinds[] = { &VOLUMES_OF_WINDOWS, &HIDDEN_VOLUMES };
	RFSD_LUKS_ENTRY opened[RFSD_LUKS_MAX];
	DWORD opened_count = open_volumes(opened, RFSD_LUKS_MAX);
	WCHAR *paths, *p;
	ULONG n;
	int i, count = 0;

	for (i = 0; i < _countof(kinds); i++) {
		if (CM_Get_Device_Interface_List_SizeW(&n, (GUID *)kinds[i], NULL, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || n < 2)
			continue;
		paths = calloc(n, sizeof(WCHAR));
		if (paths && CM_Get_Device_Interface_ListW((GUID *)kinds[i], NULL, paths, n, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) == CR_SUCCESS)
			for (p = paths; *p; p += wcslen(p) + 1)
				count = add_volume(p, list, count, opened, opened_count);
		free(paths);
	}
	return count;
}

/* ------------------------------------------------------------------ ouvrir et fermer */

struct inside {
	HANDLE volume;
	const RFSD_LUKS_KEY *key;
};

static int read_inside(void *context, unsigned __int64 offset, unsigned char *page)
{
	struct inside *in = context;

	return luks_read(read_volume, in->volume, in->key, offset, page, RFSD_OTHER_PAGE);
}

/* Le systeme de fichiers vu dans le volume dechiffre ; "" : inconnu. TRUE : c'est du ReiserFS. */
static BOOL look_inside(HANDLE volume, const RFSD_LUKS_KEY *key, WCHAR *found, DWORD chars)
{
	static const struct { ULONG page, at; const char *text; ULONG length; const WCHAR *name; } known[] = {
		{ 0, 1080, "\x53\xEF", 2, L"ext2/ext3/ext4" }, { 0, 0, "XFSB", 4, L"XFS" }, { 16, 64, "_BHRfS_M", 8, L"Btrfs" },
		{ 0, 512, "LABELONE", 8, L"LVM" }, { 0, 0, "LABELONE", 8, L"LVM" }, { 0, 3, "NTFS    ", 8, L"NTFS" },
		{ 0, 3, "EXFAT   ", 8, L"exFAT" }, { 0, 82, "FAT32", 5, L"FAT32" }, { 0, 54, "FAT1", 4, L"FAT" },
		{ 0, 1024, "\x10\x20\xF5\xF2", 4, L"F2FS" }, { 0, 4086, "SWAPSPACE2", 10, L"swap" }, { 8, 0, "JFS1", 4, L"JFS" },
	};
	struct inside in = { volume, key };
	BYTE page[RFSD_OTHER_PAGE];
	BOOL reiserfs = FALSE;
	int i;

	wcscpy_s(found, chars, L"");
	if (read_inside(&in, 65536, page) && (!memcmp(page + 52, "ReIsErFs", 8) || !memcmp(page + 52, "ReIsEr2Fs", 9) || !memcmp(page + 52, "ReIsEr3Fs", 9)))
		reiserfs = RfsdHoldsOther(read_inside, &in, key->Length, page) == 0;
	for (i = 0; !reiserfs && i < _countof(known); i++)
		if (read_inside(&in, (ULONGLONG)known[i].page * RFSD_OTHER_PAGE, page) && !memcmp(page + known[i].at, known[i].text, known[i].length)) {
			wcscpy_s(found, chars, known[i].name);
			break;
		}
	SecureZeroMemory(page, sizeof(page));
	return reiserfs;
}

/* Le driver n'obeit qu'a un administrateur, avec ce droit allume. */
static BOOL enable_privilege(void)
{
	TOKEN_PRIVILEGES p = { 1 };
	HANDLE token;
	BOOL ok;

	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
		return FALSE;
	p.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
	ok = LookupPrivilegeValueW(NULL, L"SeManageVolumePrivilege", &p.Privileges[0].Luid) &&
	    AdjustTokenPrivileges(token, FALSE, &p, 0, NULL, NULL) && GetLastError() == ERROR_SUCCESS;
	CloseHandle(token);
	return ok;
}

DWORD WINAPI LuksOpen(const WCHAR *device, const void *password, DWORD length, DWORD flags, WCHAR *name, DWORD chars)
{
	RFSD_LUKS_OPEN request;
	RFSD_LUKS_ENTRY entry;
	HANDLE volume, d;
	DWORD rc, n;

	if (!device || !password || !name || !chars || wcslen(device) >= RFSD_LUKS_NAME)
		return LUKS_SYSTEM;
	*name = 0;
	if (!enable_privilege())
		return UNLOCK_DENIED;
	volume = open_device(device, GENERIC_READ);
	if (volume == INVALID_HANDLE_VALUE)
		return GetLastError() == ERROR_ACCESS_DENIED || GetLastError() == ERROR_SHARING_VIOLATION ? UNLOCK_BUSY : LUKS_READ_ERROR;

	/* La cle ne doit pas partir dans le fichier d'echange */
	VirtualLock(&request, sizeof(request));
	memset(&request, 0, sizeof(request));
	rc = luks_unlock(read_volume, volume, volume_size(volume), password, length, &request.Key);
	if (!rc && !look_inside(volume, &request.Key, name, chars))
		rc = UNLOCK_NOT_REISERFS;
	CloseHandle(volume);		/* le driver le veut pour lui seul */

	if (!rc) {
		request.Size = sizeof(request);
		request.Flags = flags & RFSD_LUKS_READ_ONLY;
		wcscpy_s(request.Source, _countof(request.Source), device);
		d = driver();
		if (d == INVALID_HANDLE_VALUE) {
			rc = UNLOCK_NO_DRIVER;
		} else {
			if (DeviceIoControl(d, IOCTL_RFSD_LUKS_OPEN, &request, sizeof(request), &entry, sizeof(entry), &n, NULL)) {
				wcscpy_s(name, chars, entry.Name);
			} else {
				n = GetLastError();
				rc = n == ERROR_ACCESS_DENIED || n == ERROR_SHARING_VIOLATION ? UNLOCK_BUSY :
				    n == ERROR_PRIVILEGE_NOT_HELD ? UNLOCK_DENIED : n == ERROR_UNRECOGNIZED_VOLUME ? UNLOCK_NOT_REISERFS :
				    n == ERROR_INVALID_FUNCTION ? UNLOCK_NO_DRIVER : LUKS_SYSTEM;
				SetLastError(n);
			}
			CloseHandle(d);
		}
	}
	SecureZeroMemory(&request, sizeof(request));
	VirtualUnlock(&request, sizeof(request));
	return rc;
}

DWORD WINAPI LuksClose(const WCHAR *name, BOOL force)
{
	RFSD_LUKS_ENTRY entry = { 0 };
	HANDLE d;
	DWORD rc = 0, n;

	if (!name || wcslen(name) >= RFSD_LUKS_NAME)
		return LUKS_SYSTEM;
	if (!enable_privilege())
		return UNLOCK_DENIED;
	d = driver();
	if (d == INVALID_HANDLE_VALUE)
		return UNLOCK_NO_DRIVER;
	entry.Flags = force ? RFSD_LUKS_FORCE : 0;
	wcscpy_s(entry.Name, _countof(entry.Name), name);
	if (!DeviceIoControl(d, IOCTL_RFSD_LUKS_CLOSE, &entry, sizeof(entry), NULL, 0, &n, NULL))
		rc = GetLastError() == ERROR_FILE_NOT_FOUND ? LUKS_NOT_LUKS : UNLOCK_BUSY;
	CloseHandle(d);
	return rc;
}

/* ------------------------------------------------------------------ fenetres */

static const WCHAR *title(void)
{
	return T(L"Unlock with ReiserFS", L"Déverrouiller avec ReiserFS");
}

typedef HRESULT WINAPI TASK_DIALOG(const TASKDIALOGCONFIG *, int *, int *, BOOL *);

/* Rend le numero du bouton. Les boutons propres commencent a 100. */
static int ask(HWND owner, const WCHAR *main, const WCHAR *text, const WCHAR *icon, TASKDIALOG_BUTTON *buttons, UINT count,
	       TASKDIALOG_COMMON_BUTTON_FLAGS common, int first)
{
	TASKDIALOGCONFIG c = { sizeof(c) };
	TASK_DIALOG *dialog;
	HMODULE library = LoadLibraryW(L"comctl32.dll");
	int pressed = IDCANCEL;

	c.hwndParent = owner;
	c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT | (count ? TDF_USE_COMMAND_LINKS : 0);
	c.dwCommonButtons = common;
	c.pszWindowTitle = title();
	c.pszMainIcon = icon;
	c.pszMainInstruction = main;
	c.pszContent = text;
	c.pButtons = buttons;
	c.cButtons = count;
	c.nDefaultButton = first;
	dialog = library ? (TASK_DIALOG *)GetProcAddress(library, "TaskDialogIndirect") : NULL;
	if (!dialog || FAILED(dialog(&c, &pressed, NULL, NULL)))
		MessageBoxW(owner, text ? text : main, title(), MB_OK);
	if (library)
		FreeLibrary(library);
	return pressed;
}

static void tell_explorer(LONG event, WCHAR letter)
{
	WCHAR root[4] = L"?:\\";

	root[0] = letter;
	if (letter)
		SHChangeNotify(event, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, root, NULL);
}

static void close_volume(HWND owner, const struct volume *v)
{
	WCHAR letter = letter_of(v->open);
	DWORD rc = LuksClose(v->open, FALSE);

	if (rc == UNLOCK_BUSY) {
		if (ask(owner, T(L"Files are open on this volume. Lock it anyway?", L"Des fichiers sont ouverts sur ce volume. Le verrouiller quand même ?"),
			T(L"What was not saved in the programs that use it will be lost.",
			  L"Ce qui n'est pas enregistré dans les programmes qui l'utilisent sera perdu."),
			TD_WARNING_ICON, NULL, 0, TDCBF_YES_BUTTON | TDCBF_NO_BUTTON, IDNO) != IDYES)
			return;
		rc = LuksClose(v->open, TRUE);
	}
	if (rc) {
		ask(owner, reason(rc), NULL, TD_ERROR_ICON, NULL, 0, TDCBF_CLOSE_BUTTON, 0);
		return;
	}
	tell_explorer(SHCNE_DRIVEREMOVED, letter);
	ask(owner, T(L"The volume is locked.", L"Le volume est verrouillé."), v->text, TD_INFORMATION_ICON, NULL, 0, TDCBF_CLOSE_BUTTON, 0);
}

static void open_volume(HWND owner, const struct volume *v)
{
	CREDUI_INFOW ui = { sizeof(ui) };
	WCHAR user[CREDUI_MAX_USERNAME_LENGTH + 1], secret[MOTS_MAX], message[400], name[RFSD_LUKS_NAME], letter;
	char bytes[MOTS_MAX * 3];
	HCURSOR wait = LoadCursorW(NULL, (LPCWSTR)IDC_WAIT), before;
	DWORD rc, length;
	BOOL save = FALSE;

	VirtualLock(secret, sizeof(secret));
	VirtualLock(bytes, sizeof(bytes));
	swprintf_s(message, _countof(message), T(L"Password of the LUKS volume:\n%s", L"Mot de passe du volume LUKS :\n%s"), v->text);
	for (;;) {
		ui.hwndParent = owner;
		ui.pszCaptionText = title();
		ui.pszMessageText = message;
		wcscpy_s(user, _countof(user), L"LUKS");
		secret[0] = 0;
		if (CredUIPromptForCredentialsW(&ui, L"LUKS", NULL, 0, user, _countof(user), secret, _countof(secret), &save,
						CREDUI_FLAGS_GENERIC_CREDENTIALS | CREDUI_FLAGS_ALWAYS_SHOW_UI |
						CREDUI_FLAGS_DO_NOT_PERSIST | CREDUI_FLAGS_KEEP_USERNAME)) {
			rc = ERROR_CANCELLED;
			break;
		}
		length = (DWORD)WideCharToMultiByte(CP_UTF8, 0, secret, -1, bytes, sizeof(bytes), NULL, NULL);
		SecureZeroMemory(secret, sizeof(secret));
		before = SetCursor(wait);
		rc = length ? LuksOpen(v->device, bytes, length - 1, UNLOCK_FLAGS, name, _countof(name)) : LUKS_SYSTEM;
		SetCursor(before);
		SecureZeroMemory(bytes, sizeof(bytes));
		if (rc != LUKS_BAD_PASSWORD)
			break;
		swprintf_s(message, _countof(message), T(L"Wrong password. Try again:\n%s", L"Mot de passe incorrect. Recommencez :\n%s"), v->text);
	}
	SecureZeroMemory(secret, sizeof(secret));
	SecureZeroMemory(bytes, sizeof(bytes));
	VirtualUnlock(secret, sizeof(secret));
	VirtualUnlock(bytes, sizeof(bytes));

	if (rc == ERROR_CANCELLED)
		return;
	if (rc) {
		if (rc == UNLOCK_NOT_REISERFS && *name)
			swprintf_s(message, _countof(message), T(L"Found inside: %s.", L"Vu à l'intérieur : %s."), name);
		ask(owner, reason(rc), rc == UNLOCK_NOT_REISERFS && *name ? message : v->text, TD_ERROR_ICON, NULL, 0, TDCBF_CLOSE_BUTTON, 0);
		return;
	}
	letter = letter_of(name);
	tell_explorer(SHCNE_DRIVEADD, letter);
	if (letter)
		swprintf_s(message, _countof(message), T(L"The volume is open as %c:", L"Le volume est ouvert : lecteur %c:"), letter);
	else
		wcscpy_s(message, _countof(message), T(L"The volume is open, but Windows gave it no drive letter.",
						       L"Le volume est ouvert, mais Windows ne lui a pas donné de lettre."));
	ask(owner, message, UNLOCK_FLAGS & RFSD_LUKS_READ_ONLY ?
	    T(L"It is read-only. To lock it again, use the same menu entry.", L"Il est en lecture seule. Pour le verrouiller de nouveau, servez-vous de la même entrée du menu.") :
	    T(L"To lock it again, use the same menu entry.", L"Pour le verrouiller de nouveau, servez-vous de la même entrée du menu."),
	    TD_INFORMATION_ICON, NULL, 0, TDCBF_CLOSE_BUTTON, 0);
}

static void choose(HWND owner)
{
	struct volume *list = calloc(VOLUMES, sizeof(*list));
	TASKDIALOG_BUTTON buttons[VOLUMES];
	WCHAR (*texts)[260] = calloc(VOLUMES, sizeof(*texts));
	WCHAR letter;
	int i, count, pressed;

	if (!list || !texts)
		goto end;
	count = find_volumes(list);
	if (!count) {
		ask(owner, T(L"No LUKS volume was found.", L"Aucun volume LUKS n'a été trouvé."),
		    T(L"Check that the disk is plugged in. A disk encrypted as a whole, without a partition, is not shown.",
		      L"Vérifiez que le disque est branché. Un disque chiffré en entier, sans partition, n'est pas montré."),
		    TD_INFORMATION_ICON, NULL, 0, TDCBF_CLOSE_BUTTON, 0);
		goto end;
	}
	for (i = 0; i < count; i++) {
		letter = list[i].open[0] ? letter_of(list[i].open) : 0;
		if (!list[i].open[0])
			swprintf_s(texts[i], _countof(texts[i]), L"%s\n%s", list[i].text, T(L"Locked. Click to enter its password.", L"Verrouillé. Cliquez pour donner son mot de passe."));
		else if (letter)
			swprintf_s(texts[i], _countof(texts[i]), T(L"%s\nOpen as %c: Click to lock it.", L"%s\nOuvert, lecteur %c: Cliquez pour le verrouiller."), list[i].text, letter);
		else
			swprintf_s(texts[i], _countof(texts[i]), L"%s\n%s", list[i].text, T(L"Open. Click to lock it.", L"Ouvert. Cliquez pour le verrouiller."));
		buttons[i].nButtonID = 100 + i;
		buttons[i].pszButtonText = texts[i];
	}
	pressed = ask(owner, T(L"Which LUKS volume?", L"Quel volume LUKS ?"), NULL, NULL, buttons, (UINT)count, TDCBF_CANCEL_BUTTON, 100) - 100;
	if (pressed >= 0 && pressed < count) {
		if (list[pressed].open[0])
			close_volume(owner, &list[pressed]);
		else
			open_volume(owner, &list[pressed]);
	}
end:
	free(list);
	free(texts);
}

/* Le disque sur lequel on a clique : chiffre, ou deja ouvert par le driver. */
static void one(HWND owner, WCHAR letter)
{
	struct volume v;
	RFSD_LUKS_ENTRY opened[RFSD_LUKS_MAX];
	WCHAR path[] = L"\\\\.\\?:";
	DWORD count = open_volumes(opened, RFSD_LUKS_MAX), i;
	HANDLE h;

	path[4] = letter;
	memset(&v, 0, sizeof(v));
	h = open_path(path, 0);
	if (h != INVALID_HANDLE_VALUE) {
		if (device_name(h, v.device))
			for (i = 0; i < count; i++)
				if (!_wcsicmp(opened[i].Name, v.device)) {
					wcscpy_s(v.open, _countof(v.open), v.device);
					swprintf_s(v.text, _countof(v.text), L"%c:", letter);
				}
		CloseHandle(h);
	}
	if (v.open[0]) {
		if (ask(owner, T(L"This volume is open. Lock it?", L"Ce volume est ouvert. Le verrouiller ?"), v.text, NULL, NULL, 0,
			TDCBF_YES_BUTTON | TDCBF_NO_BUTTON, IDYES) == IDYES)
			close_volume(owner, &v);
		return;
	}
	if (add_volume(path, &v, 0, opened, count))
		open_volume(owner, &v);
	else
		ask(owner, reason(LUKS_NOT_LUKS),
		    T(L"To see all the LUKS volumes, use the same entry on This PC.", L"Pour voir tous les volumes LUKS, servez-vous de la même entrée sur Ce PC."),
		    TD_INFORMATION_ICON, NULL, 0, TDCBF_CLOSE_BUTTON, 0);
}

static BOOL elevated(void)
{
	TOKEN_ELEVATION e = { 0 };
	HANDLE token;
	DWORD n;

	if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
		GetTokenInformation(token, TokenElevation, &e, sizeof(e), &n);
		CloseHandle(token);
	}
	return e.TokenIsElevated != 0;
}

/* Windows demande l'accord d'un administrateur, puis relance la meme entree. */
static void elevate(HWND owner, WCHAR letter)
{
	WCHAR program[MAX_PATH], arguments[MAX_PATH + 32], path[MAX_PATH];
	SHELLEXECUTEINFOW s = { sizeof(s) };
	UINT n = GetSystemDirectoryW(program, _countof(program));

	if (!n || n > MAX_PATH - 16 || !GetModuleFileNameW(module, path, _countof(path)))
		return;
	wcscat_s(program, _countof(program), L"\\rundll32.exe");
	swprintf_s(arguments, _countof(arguments), letter ? L"\"%s\",UnlockW %c:\\" : L"\"%s\",UnlockW", path, letter);
	s.hwnd = owner;
	s.lpVerb = L"runas";
	s.lpFile = program;
	s.lpParameters = arguments;
	s.nShow = SW_SHOWNORMAL;
	ShellExecuteExW(&s);
}

/* Point d'entree de rundll32. */
void CALLBACK UnlockW(HWND owner, HINSTANCE instance, LPWSTR line, int show)
{
	ACTCTXW context = { sizeof(context) };
	HANDLE styles;
	ULONG_PTR cookie = 0;
	WCHAR letter = 0;

	(void)instance;
	(void)show;
	while (line && (*line == L' ' || *line == L'"'))
		line++;
	if (line && line[0] && line[1] == L':' && ((line[0] | 32) >= L'a' && (line[0] | 32) <= L'z'))
		letter = (WCHAR)(line[0] & ~32);
	if (!elevated()) {
		elevate(owner, letter);
		return;
	}
	enable_privilege();
	/* Le manifeste de cette DLL donne la version 6 des controles, qui a les fenetres modernes */
	context.dwFlags = ACTCTX_FLAG_HMODULE_VALID | ACTCTX_FLAG_RESOURCE_NAME_VALID;
	context.hModule = module;
	context.lpResourceName = MAKEINTRESOURCEW(2);
	styles = CreateActCtxW(&context);
	if (styles != INVALID_HANDLE_VALUE)
		ActivateActCtx(styles, &cookie);
	if (letter)
		one(owner, letter);
	else
		choose(owner);
	if (cookie)
		DeactivateActCtx(0, cookie);
	if (styles != INVALID_HANDLE_VALUE)
		ReleaseActCtx(styles);
}
