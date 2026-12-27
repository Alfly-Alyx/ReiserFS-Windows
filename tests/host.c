/*
 * Programme de test : lit chaque cas de cases.txt et compare au contenu attendu.
 * Chaque allocation se termine contre une page interdite, donc tout depassement
 * de memoire arrete le test.
 *
 * Usage : lecture.exe DOSSIER GROUPE
 *         lecture.exe -image IMAGE DOSSIER   (dossier prepare par lire_image.py)
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int  k_mount(void);
long k_read(unsigned long, unsigned long, unsigned __int64, void *, unsigned long, unsigned __int64 *, unsigned long *);

static FILE *Image;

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
    return _fseeki64(Image, (__int64) offset, SEEK_SET) == 0 && fread(buffer, 1, size, Image) == size;
}

static LONG WINAPI on_crash(EXCEPTION_POINTERS *e)
{
    printf("  ECHEC  plantage %08lx (depassement de memoire probable)\n", e->ExceptionRecord->ExceptionCode);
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

int main(int argc, char **argv)
{
    char path[MAX_PATH], group[32];
    unsigned long obj, off, len, size;
    int failures = 0, count = 0;
    FILE *cases;

    SetUnhandledExceptionFilter(on_crash);
    if (argc == 4 && !strcmp(argv[1], "-image")) return check_image(argv[2], argv[3]);
    if (argc != 3) return 2;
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
