/*
 * Programme de test : lit chaque cas de cases.txt et compare au contenu attendu.
 * Chaque allocation se termine contre une page interdite, donc tout depassement
 * de memoire arrete le test.
 *
 * Usage : lecture.exe DOSSIER GROUPE
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

int  k_mount(void);
long k_read(unsigned long, unsigned __int64, void *, unsigned long, unsigned __int64 *, unsigned long *);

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

int main(int argc, char **argv)
{
    char path[MAX_PATH], group[32];
    unsigned long obj, off, len, size;
    int failures = 0, count = 0;
    FILE *cases;

    if (argc != 3) return 2;
    SetUnhandledExceptionFilter(on_crash);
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
        status = k_read(obj, off, buffer, len, &inode_size, &returned);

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
