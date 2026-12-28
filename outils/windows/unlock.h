/* unlock.h : ouverture des volumes LUKS par urfsd.dll. Licence : GPL v2. */
#ifndef UNLOCK_H
#define UNLOCK_H

#include <windows.h>

/* Suite de enum luks_result (luks.h) : ce que l'ouverture ajoute */
enum {
	UNLOCK_NOT_REISERFS = 100,	/* mot de passe bon, mais autre chose dedans */
	UNLOCK_BUSY,			/* volume utilise par un autre programme, ou fichiers ouverts */
	UNLOCK_DENIED,
	UNLOCK_NO_DRIVER
};

/* Ce que fait le menu. L'ecriture ne sera permise qu'une fois prouvee par une relecture sous Linux. */
#define UNLOCK_FLAGS RFSD_LUKS_READ_ONLY

void unlock_module(HMODULE module);

/*
 * device : \Device\HarddiskVolume3. name recoit le nom du volume dechiffre ou, avec UNLOCK_NOT_REISERFS, le
 * systeme de fichiers vu a l'interieur. Rend 0, une valeur de enum luks_result ou une de celles d'ici.
 */
DWORD WINAPI LuksOpen(const WCHAR *device, const void *password, DWORD length, DWORD flags, WCHAR *name, DWORD chars);
/* name : celui rendu par LuksOpen. Sans force, rend UNLOCK_BUSY si des fichiers sont ouverts. */
DWORD WINAPI LuksClose(const WCHAR *name, BOOL force);
void CALLBACK UnlockW(HWND owner, HINSTANCE instance, LPWSTR line, int show);

#endif
