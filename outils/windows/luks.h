/*
 * luks.h : retrouve la cle d'un volume LUKS1 ou LUKS2 a partir de son mot de passe.
 * Rien n'est jamais ecrit sur le volume. Licence : GPL v2.
 */
#ifndef LUKS_H
#define LUKS_H

#include <windows.h>
#include <winioctl.h>
#include "../../sys/inc/rfsluks.h"

/* Lit size octets a l'octet offset ; tous deux multiples de 4096, sauf a la fin du volume. Rend FALSE en cas d'echec. */
typedef BOOL LUKS_READ(void *context, ULONGLONG offset, void *data, DWORD size);

/* Pourquoi un volume n'est pas ouvert */
enum luks_result {
	LUKS_OK,
	LUKS_NOT_LUKS,
	LUKS_BAD_PASSWORD,
	LUKS_DAMAGED,		/* en-tete illisible, ou somme de controle fausse */
	LUKS_CIPHER,		/* chiffrement que nous ne savons pas lire */
	LUKS_HASH,		/* empreinte que Windows n'a pas */
	LUKS_REENCRYPT,		/* rechiffrement commence sous Linux et pas fini */
	LUKS_INTEGRITY,		/* controle d'integrite (dm-integrity) */
	LUKS_DETACHED,		/* les donnees ne sont pas dans ce volume */
	LUKS_UNSUPPORTED,	/* autre exigence inconnue de l'en-tete */
	LUKS_MEMORY,		/* pas assez de memoire pour Argon2 */
	LUKS_READ_ERROR,
	LUKS_SYSTEM		/* une fonction de Windows a echoue */
};

/*
 * size : taille du volume chiffre. En cas de succes, key contient la cle et la place des donnees :
 * a effacer par SecureZeroMemory des qu'elle a servi.
 */
enum luks_result luks_unlock(LUKS_READ *read, void *context, ULONGLONG size,
			     const void *password, DWORD length, RFSD_LUKS_KEY *key);

/* Lit et dechiffre size octets des donnees, a l'octet offset ; tous deux multiples de 4096. */
BOOL luks_read(LUKS_READ *read, void *context, const RFSD_LUKS_KEY *key, ULONGLONG offset, void *data, DWORD size);

#endif
