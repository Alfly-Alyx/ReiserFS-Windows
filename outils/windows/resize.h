/*
 * Changer la taille d'un volume ReiserFS monte et de sa partition. Tout est ici et dans le driver (rfsdopt.h) : un
 * autre programme peut appeler ResizeQuery et ResizeSet, que urfsd.dll exporte aussi.
 */
#ifndef RESIZE_H
#define RESIZE_H

#include <windows.h>

/* Ce qui empeche de toucher a la partition */
enum {
    RESIZE_PARTITION = 0,       /* Rien : elle suit le volume */
    RESIZE_NO_PARTITION = 1,    /* Le volume est dans un coffre ou un volume chiffre ouvert : seul le volume change */
    RESIZE_UNKNOWN = 2          /* Disque dynamique, partition logique, BitLocker... : rien ne change */
};

typedef struct {
    DWORD       Size;           /* Celle de cette structure, donnee par l'appelant */
    DWORD       Kind;           /* RESIZE_... */
    ULONGLONG   Volume;         /* Octets : le volume maintenant */
    ULONGLONG   Smallest;       /* Le plus petit possible maintenant */
    ULONGLONG   Partition;      /* La partition, ou ce qui contient le volume */
    ULONGLONG   Largest;        /* Avec la place libre qui suit la partition */
} RESIZE_SIZES;

/* Blocs deplaces jusqu'ici. Rendre FALSE arrete tout : le volume garde sa taille */
typedef BOOL (WINAPI *RESIZE_PROGRESS)(void *context, ULONGLONG moved);

/*
 * `volume` : \\.\X: ou \\?\Volume{...}, sans barre a la fin. Rendent une erreur de Windows, 0 si tout va bien.
 * `bytes` est arrondi au Mio superieur ; 0 : le plus grand possible. Ne change rien si c'est impossible
 * (ERROR_DISK_FULL : trop petit ou trop grand, ERROR_FILE_CORRUPT : a reparer d'abord, ERROR_NOT_SUPPORTED : voir Kind).
 */
DWORD WINAPI ResizeQuery(const wchar_t *volume, RESIZE_SIZES *sizes);
DWORD WINAPI ResizeSet(const wchar_t *volume, ULONGLONG bytes, RESIZE_PROGRESS progress, void *context);

#endif
