/*
 * lvm.h : volumes logiques de LVM2 (Linux) trouves dans un volume, chiffre ou non. Rien n'est jamais ecrit.
 * Ecrit d'apres le format sur le disque, sans code de LVM. Licence : GPL v2.
 */
#ifndef LVM_H
#define LVM_H

#include "luks.h"

/* Pourquoi un volume logique n'est pas ouvert. A la suite de enum luks_result. */
enum lvm_result {
	LVM_OK,
	LVM_NONE = 50,		/* pas de LVM ici */
	LVM_DAMAGED,		/* description illisible, ou qui se contredit */
	LVM_UNFINISHED,		/* changement commence sous Linux et pas fini */
	LVM_OTHER_DISK,		/* une partie est sur un autre disque, ou manque */
	LVM_KIND		/* RAID, cache, thin... ou volume dont un autre depend */
};

struct lvm_volume {
	char name[260];		/* groupe/volume */
	char id[40];		/* celui de LVM, unique */
	int reason;		/* enum lvm_result */
	BOOL read_only;		/* protege en ecriture sous Linux, ou dont un instantane depend */
	ULONGLONG length;	/* octets */
	DWORD count;
	RFSD_LUKS_EXTENT extent[RFSD_LUKS_EXTENTS];
};

/*
 * size : taille de ce que read sait lire. En cas de succes, *list (a rendre par free) donne les volumes visibles sous
 * Linux ; il peut n'y en avoir aucun.
 */
enum lvm_result lvm_scan(LUKS_READ *read, void *context, ULONGLONG size, struct lvm_volume **list, int *count);

/* Lit dans un volume logique, comme LUKS_READ ; le contexte est un struct lvm_map. */
struct lvm_map {
	LUKS_READ *read;
	void *context;
	const RFSD_LUKS_EXTENT *extent;
	DWORD count;
};
BOOL lvm_read(void *map, ULONGLONG offset, void *data, DWORD size);

#endif
