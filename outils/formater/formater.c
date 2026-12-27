/*
 * Fenetre de formatage ouverte par le clic droit sur un disque.
 * La liste des systemes de fichiers vient du registre, une cle par systeme :
 *   HKLM\SOFTWARE\rfsd\Formatage\<cle>
 *     Titre      texte affiche
 *     Commande   ligne de commande ; %V = volume, %N = remplace par OptionNom si un nom est donne
 *     OptionNom  par exemple -l "%L" ; %L = nom du volume
 *     NomMax     longueur maximale du nom
 * La commande doit rendre 0 en cas de succes.
 * Licence : GPL v2.
 */
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <commctrl.h>
#include <winioctl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <wchar.h>

#define KEY L"SOFTWARE\\rfsd\\Formatage"
#define MAX_SYSTEMS 32
#define WM_DONE (WM_APP + 1)
#define COUNT(a) (sizeof(a) / sizeof(*(a)))
enum { ID_INFO = 100, ID_SYSTEM, ID_LABEL, ID_BAR, ID_LOG, ID_START, ID_CLOSE };

struct fs { WCHAR title[64], command[512], label_option[64]; DWORD label_max; };
static struct fs systems[MAX_SYSTEMS];
static int system_count, french, running;
static WCHAR letter, volume[64], info[512], log_text[8192];
static WCHAR command_line[1200];
static HWND window, combo, edit, bar, log_box, start_button, close_button;
static HFONT font;

#define T(fr, en) (french ? fr : en)

static BOOL read_text(HKEY key, const WCHAR *name, WCHAR *out, DWORD bytes)
{
	return RegGetValueW(key, NULL, name, RRF_RT_REG_SZ, NULL, out, &bytes) == ERROR_SUCCESS;
}

static void load_systems(void)
{
	HKEY root, key;
	WCHAR name[128];
	DWORD i, n, size;

	if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, KEY, 0, KEY_READ | KEY_WOW64_64KEY, &root))
		return;
	for (i = 0; system_count < MAX_SYSTEMS; i++) {
		struct fs *f = &systems[system_count];

		n = COUNT(name);
		if (RegEnumKeyExW(root, i, name, &n, NULL, NULL, NULL, NULL))
			break;
		if (RegOpenKeyExW(root, name, 0, KEY_READ, &key))
			continue;
		memset(f, 0, sizeof(*f));
		size = sizeof(f->label_max);
		RegGetValueW(key, NULL, L"NomMax", RRF_RT_REG_DWORD, NULL, &f->label_max, &size);
		read_text(key, L"OptionNom", f->label_option, sizeof(f->label_option));
		if (read_text(key, L"Titre", f->title, sizeof(f->title)) &&
		    read_text(key, L"Commande", f->command, sizeof(f->command)) && wcsstr(f->command, L"%V"))
			system_count++;
		RegCloseKey(key);
	}
	RegCloseKey(root);
}

/* Rend FALSE, avec un message, si ce volume ne doit pas etre formate ici. */
static BOOL describe_volume(WCHAR *error, size_t length)
{
	WCHAR root[] = L"X:\\", windows[MAX_PATH], label[64] = L"", type[32] = L"", model[128] = L"", size[64] = L"?";
	HANDLE h;
	GET_LENGTH_INFORMATION bytes;
	DWORD n;
	UINT kind;

	root[0] = letter;
	kind = GetDriveTypeW(root);
	if (kind != DRIVE_FIXED && kind != DRIVE_REMOVABLE) {
		swprintf_s(error, length, T(L"%c: n'est pas un disque local.", L"%c: is not a local disk."), letter);
		return FALSE;
	}
	if (GetWindowsDirectoryW(windows, MAX_PATH) && towupper(windows[0]) == letter) {
		swprintf_s(error, length, T(L"%c: contient Windows et ne peut pas être formaté.", L"%c: holds Windows and cannot be formatted."), letter);
		return FALSE;
	}
	/* L'identifiant du volume ne change pas, meme si la lettre passe a un autre disque. */
	if (!GetVolumeNameForVolumeMountPointW(root, volume, COUNT(volume))) {
		swprintf_s(error, length, T(L"Volume %c: introuvable.", L"Volume %c: not found."), letter);
		return FALSE;
	}
	volume[wcslen(volume) - 1] = 0;
	GetVolumeInformationW(root, label, COUNT(label), NULL, NULL, NULL, type, COUNT(type));
	h = CreateFileW(volume, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	if (h != INVALID_HANDLE_VALUE) {
		STORAGE_PROPERTY_QUERY query = { StorageDeviceProperty, PropertyStandardQuery };
		union { STORAGE_DEVICE_DESCRIPTOR d; char raw[1024]; } b = { 0 };

		if (DeviceIoControl(h, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &bytes, sizeof(bytes), &n, NULL))
			swprintf_s(size, COUNT(size), T(L"%.1f Go", L"%.1f GB"), bytes.Length.QuadPart / 1e9);
		if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &b, sizeof(b) - 1, &n, NULL) &&
		    b.d.ProductIdOffset && b.d.ProductIdOffset < sizeof(b))
			swprintf_s(model, COUNT(model), L"%.100hs", b.raw + b.d.ProductIdOffset);
		CloseHandle(h);
	}
	swprintf_s(info, COUNT(info), T(L"Volume : %c:  %s\nTaille : %s\nFormat actuel : %s\nDisque : %s",
					L"Volume: %c:  %s\nSize: %s\nCurrent format: %s\nDisk: %s"),
		   letter, label, size, *type ? type : T(L"inconnu", L"unknown"), *model ? model : L"?");
	return TRUE;
}

/* Remplace la premiere occurrence de mark dans text. */
static BOOL substitute(WCHAR *text, size_t length, const WCHAR *mark, const WCHAR *value)
{
	WCHAR *at = wcsstr(text, mark), rest[600];

	if (!at)
		return TRUE;
	if (wcslen(text) - wcslen(mark) + wcslen(value) >= length || wcslen(at) >= COUNT(rest))
		return FALSE;
	wcscpy_s(rest, COUNT(rest), at + wcslen(mark));
	*at = 0;
	wcscat_s(text, length, value);
	wcscat_s(text, length, rest);
	return TRUE;
}

static BOOL build_command(const struct fs *f, const WCHAR *label)
{
	WCHAR option[200] = L"";
	const WCHAR *c;

	/* Le nom finit sur une ligne de commande d'administrateur : jeu de caracteres reduit. */
	for (c = label; *c; c++)
		if (*c <= 32 || *c > 126 || wcschr(L"\"\\%", *c))
			return FALSE;
	if (*label) {
		wcscpy_s(option, COUNT(option), f->label_option);
		if (!substitute(option, COUNT(option), L"%L", label))
			return FALSE;
	}
	wcscpy_s(command_line, COUNT(command_line), f->command);
	return substitute(command_line, COUNT(command_line), L"%V", volume) &&
	    substitute(command_line, COUNT(command_line), L"%N", option);
}

static DWORD WINAPI worker(void *unused)
{
	SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
	STARTUPINFOW si = { sizeof(si) };
	PROCESS_INFORMATION pi;
	HANDLE out_read, out_write, in_read, in_write;
	DWORD code = (DWORD)-1, n;
	char buffer[4096], all[sizeof(log_text) / sizeof(WCHAR)];
	size_t used = 0;

	(void)unused;
	log_text[0] = 0;
	if (!CreatePipe(&out_read, &out_write, &sa, 0) || !CreatePipe(&in_read, &in_write, &sa, 0))
		goto done;
	SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);
	SetHandleInformation(in_write, HANDLE_FLAG_INHERIT, 0);
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdInput = in_read;
	si.hStdOutput = si.hStdError = out_write;
	if (!CreateProcessW(NULL, command_line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
		swprintf_s(log_text, COUNT(log_text), T(L"Outil de formatage introuvable (erreur %lu) :\r\n%s", L"Formatting tool not found (error %lu):\r\n%s"),
			   GetLastError(), command_line);
		CloseHandle(out_write);
		CloseHandle(in_write);
		CloseHandle(out_read);
		CloseHandle(in_read);
		goto done;
	}
	/* Entree fermee : un outil qui poserait une question s'arrete au lieu d'attendre. */
	CloseHandle(in_write);
	CloseHandle(in_read);
	CloseHandle(out_write);
	while (ReadFile(out_read, buffer, sizeof(buffer), &n, NULL) && n) {
		DWORD i;

		for (i = 0; i < n; i++) {
			if (used >= sizeof(all) - 3) {	/* garder la fin, la plus utile */
				memmove(all, all + sizeof(all) / 2, used - sizeof(all) / 2);
				used -= sizeof(all) / 2;
			}
			if (buffer[i] == '\b') {
				if (used)
					used--;
			} else if (buffer[i] == '\n') {
				all[used++] = '\r';
				all[used++] = '\n';
			} else if (buffer[i] != '\r')
				all[used++] = buffer[i];
		}
	}
	all[used] = 0;
	MultiByteToWideChar(CP_UTF8, 0, all, -1, log_text, COUNT(log_text));
	CloseHandle(out_read);
	WaitForSingleObject(pi.hProcess, INFINITE);
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hProcess);
	CloseHandle(pi.hThread);
done:
	PostMessageW(window, WM_DONE, code, 0);
	return 0;
}

static void set_running(int on)
{
	running = on;
	EnableWindow(combo, !on);
	EnableWindow(edit, !on);
	EnableWindow(start_button, !on);
	EnableWindow(close_button, !on);
	ShowWindow(bar, on ? SW_SHOW : SW_HIDE);
	SendMessageW(bar, PBM_SETMARQUEE, on, 30);
}

static void update_label_limit(void)
{
	int i = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);

	if (i >= 0 && i < system_count) {
		SendMessageW(edit, EM_SETLIMITTEXT, systems[i].label_max ? systems[i].label_max : 11, 0);
		if (!running)
			EnableWindow(edit, *systems[i].label_option != 0);
	}
}

static void start(void)
{
	WCHAR label[64], question[1024], now[64], root[] = L"X:\\";
	int i = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
	DWORD max;
	HANDLE thread;

	if (i < 0 || i >= system_count)
		return;
	GetWindowTextW(edit, label, COUNT(label));
	max = systems[i].label_max ? systems[i].label_max : 11;
	if (wcslen(label) > max || !build_command(&systems[i], label)) {
		swprintf_s(question, COUNT(question), T(L"Nom du volume : %lu caractères au plus, lettres sans accent, chiffres et ponctuation simple, sans espace.",
							L"Volume label: at most %lu characters, plain letters, digits and simple punctuation, no spaces."), max);
		MessageBoxW(window, question, T(L"Nom refusé", L"Label refused"), MB_ICONWARNING);
		return;
	}
	root[0] = letter;
	if (!GetVolumeNameForVolumeMountPointW(root, now, COUNT(now)) || wcsncmp(now, volume, wcslen(volume))) {
		MessageBoxW(window, T(L"Le disque a changé depuis l'ouverture de cette fenêtre. Fermez-la et recommencez.",
				      L"The disk has changed since this window was opened. Close it and start again."), L"rfsd", MB_ICONERROR);
		return;
	}
	swprintf_s(question, COUNT(question), T(L"Toutes les données de ce volume seront effacées.\n\n%s\n\nNouveau format : %s\n\nFormater ?",
						L"All data on this volume will be erased.\n\n%s\n\nNew format: %s\n\nFormat it?"), info, systems[i].title);
	if (MessageBoxW(window, question, T(L"Confirmer le formatage", L"Confirm formatting"), MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
		return;
	SetWindowTextW(log_box, T(L"Formatage en cours. Ne débranchez pas le disque.", L"Formatting. Do not unplug the disk."));
	set_running(1);
	thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
	if (thread)
		CloseHandle(thread);
	else
		PostMessageW(window, WM_DONE, (WPARAM)-1, 0);
}

static HWND add(const WCHAR *class, const WCHAR *text, DWORD style, int x, int y, int w, int h, int id)
{
	UINT dpi = GetDpiForWindow(window);
	HWND c = CreateWindowExW(!wcscmp(class, L"EDIT") ? WS_EX_CLIENTEDGE : 0, class, text, WS_CHILD | WS_VISIBLE | style,
				 MulDiv(x, dpi, 96), MulDiv(y, dpi, 96), MulDiv(w, dpi, 96), MulDiv(h, dpi, 96),
				 window, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);

	SendMessageW(c, WM_SETFONT, (WPARAM)font, 0);
	return c;
}

static void create_controls(void)
{
	NONCLIENTMETRICSW m = { sizeof(m) };
	int i;

	SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(m), &m, 0, GetDpiForWindow(window));
	font = CreateFontIndirectW(&m.lfMessageFont);
	add(L"STATIC", info, SS_NOPREFIX, 16, 14, 388, 76, ID_INFO);
	add(L"STATIC", T(L"&Système de fichiers", L"File &system"), 0, 16, 98, 388, 18, 0);
	combo = add(L"COMBOBOX", NULL, CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 16, 117, 388, 200, ID_SYSTEM);
	add(L"STATIC", T(L"&Nom du volume (facultatif)", L"Volume &label (optional)"), 0, 16, 152, 388, 18, 0);
	edit = add(L"EDIT", NULL, ES_AUTOHSCROLL | WS_TABSTOP, 16, 171, 388, 24, ID_LABEL);
	bar = add(PROGRESS_CLASSW, NULL, PBS_MARQUEE, 16, 206, 388, 14, ID_BAR);
	log_box = add(L"EDIT", T(L"Le formatage efface toutes les données du volume.", L"Formatting erases all data on the volume."),
		      ES_MULTILINE | ES_READONLY | WS_VSCROLL | WS_TABSTOP, 16, 228, 388, 110, ID_LOG);
	start_button = add(L"BUTTON", T(L"&Formater", L"&Format"), WS_TABSTOP, 204, 350, 96, 28, ID_START);
	close_button = add(L"BUTTON", T(L"Fermer", L"Close"), BS_DEFPUSHBUTTON | WS_TABSTOP, 308, 350, 96, 28, ID_CLOSE);
	for (i = 0; i < system_count; i++)
		SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)systems[i].title);
	SendMessageW(combo, CB_SETCURSEL, 0, 0);
	update_label_limit();
	set_running(0);
	SetFocus(combo);
}

static LRESULT CALLBACK proc(HWND h, UINT message, WPARAM w, LPARAM l)
{
	switch (message) {
	case WM_CREATE:
		window = h;
		create_controls();
		return 0;
	case WM_CTLCOLORSTATIC:
		SetBkMode((HDC)w, TRANSPARENT);
		return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
	case WM_COMMAND:
		if (LOWORD(w) == ID_START && !running)
			start();
		else if ((LOWORD(w) == ID_CLOSE || LOWORD(w) == IDCANCEL) && !running)
			DestroyWindow(h);
		else if (LOWORD(w) == ID_SYSTEM && HIWORD(w) == CBN_SELCHANGE)
			update_label_limit();
		return 0;
	case WM_DONE:
		set_running(0);
		update_label_limit();
		SetWindowTextW(log_box, log_text);
		SHChangeNotify(SHCNE_MEDIAINSERTED, SHCNF_PATHW, (WCHAR[]){ letter, L':', L'\\', 0 }, NULL);
		if (w == 0)
			MessageBoxW(h, T(L"Formatage terminé.", L"Formatting complete."), L"rfsd", MB_ICONINFORMATION);
		else
			MessageBoxW(h, T(L"Le formatage a échoué. Le détail est dans la fenêtre.", L"Formatting failed. See the details in the window."), L"rfsd", MB_ICONERROR);
		return 0;
	case WM_CLOSE:
		if (!running)
			DestroyWindow(h);
		return 0;
	case WM_QUERYENDSESSION:
		return !running;
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(h, message, w, l);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR unused, int show)
{
	WNDCLASSW class = { 0 };
	INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
	WCHAR title[64], error[256];
	RECT r = { 0, 0, 420, 392 };
	int count;
	WCHAR **arguments = CommandLineToArgvW(GetCommandLineW(), &count);
	UINT dpi;
	MSG m;

	(void)previous;
	(void)unused;
	french = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_FRENCH;
	/* L'Explorateur donne "X:\" ; la barre et le guillemet final sont mal decoupes, seule la lettre compte. */
	if (!arguments || count < 2 || !iswalpha(arguments[1][0]) || arguments[1][0] > 'z' || arguments[1][1] != L':') {
		MessageBoxW(NULL, T(L"Usage : formater.exe X:", L"Usage: formater.exe X:"), L"rfsd", MB_ICONERROR);
		return 2;
	}
	letter = towupper(arguments[1][0]);
	load_systems();
	if (!describe_volume(error, COUNT(error)) ||
	    (!system_count && wcscpy_s(error, COUNT(error), T(L"Aucun système de fichiers n'est installé.", L"No file system is installed.")) == 0)) {
		MessageBoxW(NULL, error, L"rfsd", MB_ICONERROR);
		return 1;
	}
	InitCommonControlsEx(&controls);
	class.lpfnWndProc = proc;
	class.hInstance = instance;
	class.hCursor = LoadCursorW(NULL, IDC_ARROW);
	class.hIcon = LoadIconW(NULL, IDI_APPLICATION);
	class.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
	class.lpszClassName = L"RfsdFormater";
	RegisterClassW(&class);
	dpi = GetDpiForSystem();
	r.right = MulDiv(r.right, dpi, 96);
	r.bottom = MulDiv(r.bottom, dpi, 96);
	AdjustWindowRectExForDpi(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0, dpi);
	swprintf_s(title, COUNT(title), T(L"Formater %c:", L"Format %c:"), letter);
	if (!CreateWindowExW(0, class.lpszClassName, title, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
			     CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, instance, NULL))
		return 1;
	ShowWindow(window, show);
	while (GetMessageW(&m, NULL, 0, 0) > 0)
		if (!IsDialogMessageW(window, &m)) {
			TranslateMessage(&m);
			DispatchMessageW(&m);
		}
	return 0;
}
