/*
 * Programme de test : lit chaque cas de cases.txt et compare au contenu attendu.
 * Chaque allocation se termine contre une page interdite, donc tout depassement
 * de memoire arrete le test.
 *
 * Usage : lecture.exe DOSSIER GROUPE
 *         lecture.exe -image IMAGE DOSSIER   (dossier prepare par lire_image.py)
 *         lecture.exe -hasard DOSSIER        (arbre abime au hasard : aucun plantage permis)
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int  k_mount(void);
long k_read(unsigned long, unsigned long, unsigned __int64, void *, unsigned long, unsigned __int64 *, unsigned long *);

static FILE *Image;
static unsigned char *Memory;    /* image abimee, a la place du fichier */
static size_t MemorySize;
static unsigned long Seed;

void *host_alloc(size_t size)
{
    size_t body = (size + 4095) & ~(size_t) 4095;
    unsigned char *base;
    DWORD old;
    if (!body) body = 4096;
    base = VirtualAlloc(NULL, body + 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!base) return NULL;
    memset(base, 0xCD, body);
    VirtualProtect(base + body, 4096, PAGE_NOACCESS, &old);
    return base + body - size;
}

void host_free(void *p)
{
    MEMORY_BASIC_INFORMATION info;
    if (p && VirtualQuery(p, &info, sizeof(info)))
        VirtualFree(info.AllocationBase, 0, MEM_RELEASE);
}

int host_read(unsigned __int64 offset, void *buffer, unsigned long size)
{
    if (Memory) {
        if (offset + size > MemorySize) return 0;
        memcpy(buffer, Memory + offset, size);
        return 1;
    }
    return _fseeki64(Image, (__int64) offset, SEEK_SET) == 0 && fread(buffer, 1, size, Image) == size;
}

static LONG WINAPI on_crash(EXCEPTION_POINTERS *e)
{
    printf("  ECHEC  plantage %08lx, tirage %lu (depassement de memoire probable)\n", e->ExceptionRecord->ExceptionCode, Seed);
    fflush(stdout);
    ExitProcess(3);
}

/* Lit tous les fichiers d'une vraie image, en entier puis par morceaux decales. */
static int check_image(const char *image, const char *dir)
{
    static const unsigned long starts[] = { 0, 512, 4096, 4608, 65536, 100000 };
    char path[MAX_PATH];
    unsigned long d, o, size, files = 0, reads = 0, bad_whole = 0, bad_part = 0;
    FILE *list;

    Image = fopen(image, "rb");
    snprintf(path, sizeof(path), "%s\\fichiers.txt", dir);
    list = fopen(path, "r");
    if (!Image || !list || !k_mount()) { printf("  ECHEC  image illisible\n"); return 2; }
    while (fscanf(list, "%lu %lu %lu", &d, &o, &size) == 3) {
        unsigned char *expected = malloc(size + 1);
        FILE *f;
        int n;
        snprintf(path, sizeof(path), "%s\\%lu_%lu.bin", dir, d, o);
        f = fopen(path, "rb");
        if (!f || fread(expected, 1, size, f) != size) { printf("  ECHEC  %s manquant\n", path); return 2; }
        fclose(f);
        files++;
        for (n = -1; n < (int) (sizeof(starts) / sizeof(starts[0])); n++) {
            unsigned long off = n < 0 ? 0 : starts[n], len, got = 0;
            unsigned __int64 inode_size = 0;
            unsigned char *b;
            long status;
            if (off >= size) continue;
            len = n < 0 || size - off < 4096 ? size - off : 4096;
            b = host_alloc(len);
            status = k_read(d, o, off, b, len, &inode_size, &got);
            reads++;
            if (status < 0 || inode_size != size || got != len || memcmp(b, expected + off, len)) {
                if (n < 0) bad_whole++; else bad_part++;
                if (bad_whole + bad_part <= 5)
                    printf("  ECHEC  objet %lu/%lu, taille %lu, position %lu, statut %08lx\n", d, o, size, off, status);
            }
            host_free(b);
        }
        free(expected);
    }
    printf("  %lu fichiers, %lu lectures, %lu echecs en entier, %lu echecs par morceaux\n", files, reads, bad_whole, bad_part);
    return !files || bad_whole || bad_part;
}

static unsigned long next_random(void)
{
    static unsigned long state = 2463534242UL;
    state ^= state << 13; state ^= state >> 17; state ^= state << 5;
    return state;
}

/* Abime les blocs de l'arbre (racine 40, feuilles 41 et 42), puis lit tous les fichiers. */
static int check_damaged(const char *dir)
{
    enum { BLOCK = 4096, TREE = 40, DRAWS = 3000 };
    char path[MAX_PATH];
    unsigned char *original, *buffer = host_alloc(16384);
    unsigned long i, obj, clean = 0, read = 0;

    snprintf(path, sizeof(path), "%s\\reiserfs.img", dir);
    Image = fopen(path, "rb");
    if (!Image || !k_mount()) { printf("  ECHEC  image illisible\n"); return 2; }
    _fseeki64(Image, 0, SEEK_END);
    MemorySize = (size_t) _ftelli64(Image);
    original = malloc(MemorySize);
    rewind(Image);
    if (!original || fread(original, 1, MemorySize, Image) != MemorySize) return 2;
    Memory = malloc(MemorySize);
    if (!Memory) return 2;

    for (Seed = 0; Seed < DRAWS; Seed++) {
        unsigned char *block = Memory + (TREE + Seed % 3) * BLOCK;
        memcpy(Memory, original, MemorySize);
        switch (Seed / 3 % 4) {
        case 0:     /* bloc entier perdu */
            for (i = 0; i < BLOCK; i++) block[i] = (unsigned char) next_random();
            if (Seed % 2) block[0] = (unsigned char) (1 + next_random() % 4), block[1] = 0;
            break;
        case 1:     /* en-tete : niveau et nombre d'elements */
            *(unsigned short *) block = (unsigned short) (next_random() % 7);
            *(unsigned short *) (block + 2) = (unsigned short) next_random();
            break;
        case 2:     /* cles, positions, longueurs et references */
            for (i = 0; i < 1 + Seed % 8; i++) block[24 + next_random() % 300] = (unsigned char) next_random();
            break;
        case 3:     /* le noeud se designe lui-meme */
            *(unsigned short *) block = 2;
            *(unsigned short *) (block + 2) = 0;
            *(unsigned long *) (block + 24) = TREE + Seed % 3;
        }
        for (obj = 10; obj <= 14; obj++) {
            unsigned __int64 size = 0;
            unsigned long returned = 0;
            if (k_read(2, obj, 0, buffer, 12000, &size, &returned) < 0) clean++; else read++;
        }
    }
    printf("  %d arbres abimes : %lu erreurs propres, %lu lectures, aucun plantage\n", DRAWS, clean, read);
    return 0;
}

#include "noms.c"

int main(int argc, char **argv)
{
    char path[MAX_PATH], group[32];
    unsigned long obj, off, len, size;
    int failures = 0, count = 0;
    FILE *cases;

    SetUnhandledExceptionFilter(on_crash);
    if (argc == 4 && !strcmp(argv[1], "-image")) return check_image(argv[2], argv[3]);
    if (argc != 3) return 2;
    if (!strcmp(argv[1], "-noms")) return check_names(argv[2]);
    if (!strcmp(argv[1], "-hasard")) return check_damaged(argv[2]);
    snprintf(path, sizeof(path), "%s\\reiserfs.img", argv[1]);
    Image = fopen(path, "rb");
    snprintf(path, sizeof(path), "%s\\cases.txt", argv[1]);
    cases = fopen(path, "r");
    if (!Image || !cases || !k_mount()) { printf("  ECHEC  image illisible\n"); return 2; }

    while (fscanf(cases, "%31s %lu %lu %lu %lu", group, &obj, &size, &off, &len) == 5) {
        static unsigned char expected[65536];
        unsigned char *buffer;
        unsigned __int64 inode_size = 0;
        unsigned long returned = 0, want, i, bad;
        long status;
        FILE *f;

        if (strcmp(group, argv[2])) continue;
        count++;
        snprintf(path, sizeof(path), "%s\\%lu.bin", argv[1], obj);
        f = fopen(path, "rb");
        if (!f || fread(expected, 1, size, f) != size) return 2;
        fclose(f);

        want = off + len > size ? size - off : len;
        buffer = host_alloc(len);
        printf("  objet %lu, position %lu, longueur %lu : ", obj, off, len);
        fflush(stdout);
        status = k_read(2, obj, off, buffer, len, &inode_size, &returned);

        /* Volume abime : une erreur propre est acceptee, un plantage ne l'est pas. */
        if (!strcmp(group, "abime") && status < 0) { printf("erreur propre %08lx\n", status); host_free(buffer); continue; }

        for (i = 0, bad = want; i < want; i++)
            if (buffer[i] != expected[off + i]) { bad = i; break; }
        if (status < 0 || inode_size != size || returned != want || bad != want) {
            printf("ECHEC (statut %08lx, lu %lu/%lu, premier octet faux %lu)\n", status, returned, want, bad);
            failures++;
        } else printf("ok\n");
        host_free(buffer);
    }
    fclose(cases);
    return failures || !count ? 1 : 0;
}
