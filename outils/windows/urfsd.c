/*
 * urfsd.dll : module que chkdsk et format chargent pour un volume RFSD.
 * Windows forme le nom du module avec "U" suivi du systeme de fichiers annonce par le driver.
 * Le travail est fait par reiserfsck.exe et mkreiserfs.exe, dans le dossier note dans
 * HKLM\SOFTWARE\rfsd (valeur Dossier) ou, a defaut, dans celui de cette DLL.
 *
 * Interface non documentee par Microsoft, relevee sur chkdsk.exe et format.com de
 * Windows 10 (19045) et Windows 11 (26100) ; elle y est identique.
 * Licence : GPL v2.
 */
#include <windows.h>
#include <stdio.h>

/* Chaine de ulib.dll : seul le texte, a l'octet 16, nous interesse. */
typedef struct { void *table; void *reserved; WCHAR *text; } ULIB_STRING;

typedef struct {
	USHORT major, minor;
	ULONG flags;
	ULIB_STRING *label;
	ULONG cluster_size;
} FORMAT_PARAM;

#define FORMAT_QUICK 1

/* Codes de sortie de chkdsk */
#define CHKDSK_CLEAN 0
#define CHKDSK_FIXED 1
#define CHKDSK_FAILED 3

/* Codes de sortie de reiserfsck */
#define FSCK_OK 0
#define FSCK_FIXED 1
#define FSCK_REBOOT 2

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

/* Lance un outil et rend son code de sortie, ou -1. */
static int run(const WCHAR *tool, const WCHAR *arguments, BOOL protect)
{
	WCHAR path[MAX_PATH], line[1024], *slash;
	STARTUPINFOW si = { sizeof(si) };
	PROCESS_INFORMATION pi;
	DWORD code = (DWORD)-1, n = sizeof(path);

	if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\rfsd", L"Dossier", RRF_RT_REG_SZ, NULL, path, &n) != ERROR_SUCCESS) {
		n = GetModuleFileNameW(self, path, MAX_PATH);
		if (!n || n >= MAX_PATH || !(slash = wcsrchr(path, L'\\')))
			return -1;
		*slash = 0;
	}
	if (wcslen(path) + wcslen(tool) + 2 > MAX_PATH)
		return -1;
	wcscat_s(path, MAX_PATH, L"\\");
	wcscat_s(path, MAX_PATH, tool);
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

/* message et param (/V, /R, /X...) ne servent pas : reiserfsck n'a pas d'equivalent. */
__declspec(dllexport) BOOLEAN WINAPI ChkdskEx(ULIB_STRING *volume, void *message, BOOLEAN fix, void *param, ULONG *status)
{
	WCHAR arguments[256];
	int code;

	(void)message;
	(void)param;
	if (status)
		*status = CHKDSK_FAILED;
	if (!volume || !valid_volume(volume->text))
		return FALSE;
	swprintf_s(arguments, _countof(arguments), L"%s --yes --quiet %s", fix ? L"--fix-fixable" : L"--check", volume->text);
	code = run(L"reiserfsck.exe", arguments, fix);
	if (status)
		*status = code == FSCK_OK ? CHKDSK_CLEAN : fix && (code == FSCK_FIXED || code == FSCK_REBOOT) ? CHKDSK_FIXED : CHKDSK_FAILED;
	if (code == FSCK_OK || (fix && (code == FSCK_FIXED || code == FSCK_REBOOT)))
		return TRUE;
	if (!fix)
		say("\r\nchkdsk /F repare les erreurs simples / fixes simple errors.\r\n");
	say("Si reiserfsck demande --rebuild-tree : sauvegarder d'abord le disque, puis lancer reiserfsck --rebuild-tree.\r\n"
	    "If reiserfsck asks for --rebuild-tree: back up the disk first, then run reiserfsck --rebuild-tree.\r\n");
	return FALSE;
}

/* format a deja demande la confirmation : -f -f evite de la redemander. */
__declspec(dllexport) BOOLEAN WINAPI FormatEx(ULIB_STRING *volume, void *message, FORMAT_PARAM *param, ULONG media)
{
	WCHAR arguments[256], label[17] = L"";
	const WCHAR *c = param && param->label ? param->label->text : NULL;
	size_t i;

	(void)message;
	(void)media;
	if (!volume || !valid_volume(volume->text))
		return FALSE;
	if (c && wcsnlen(c, 17) > 16) {
		say("Nom de volume trop long : 16 caracteres au plus / label too long: 16 characters at most.\r\n");
		return FALSE;
	}
	for (i = 0; c && c[i]; i++) {
		if (c[i] <= 32 || c[i] > 126 || wcschr(L"\"\\%", c[i])) {
			say("Nom de volume : lettres sans accent, chiffres et - _ . seulement / label: plain letters, digits and - _ . only.\r\n");
			return FALSE;
		}
		label[i] = c[i];
	}
	if (param && param->cluster_size && param->cluster_size != 4096) {
		say("ReiserFS : seule la taille d'unite de 4096 octets est acceptee / only 4096-byte units are accepted.\r\n");
		return FALSE;
	}
	if (!param || !(param->flags & FORMAT_QUICK))
		say("ReiserFS : formatage rapide seulement, la surface n'est pas verifiee / quick format only, no surface scan.\r\n");
	swprintf_s(arguments, _countof(arguments), L"-f -f %s%s%s %s", *label ? L"-l \"" : L"", label, *label ? L"\"" : L"", volume->text);
	return run(L"mkreiserfs.exe", arguments, TRUE) == 0;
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
