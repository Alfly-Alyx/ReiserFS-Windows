/*
 * Programme de test : lit chaque cas de cases.txt et compare au contenu attendu.
 * Chaque allocation se termine contre une page interdite, donc tout depassement
 * de memoire arrete le test.
 *
 * Usage : lecture.exe DOSSIER GROUPE
 *         lecture.exe -image IMAGE DOSSIER   (dossier prepare par lire_image.py)
 *         lecture.exe -hasard DOSSIER        (arbre abime au hasard : aucun plantage permis)
 *         lecture.exe -coupures IMAGE DOSSIER [REISERFSCK]   (ecriture arrachee a tout moment)
 *         lecture.exe -arbre IMAGE DOSSIER [REISERFSCK [TIRAGE]] (creer, renommer, supprimer, avec coupures)
 *         lecture.exe -nombreux IMAGE [REISERFSCK]           (gros dossiers, gros fichiers, disque plein)
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int  k_mount(void);
long k_read(unsigned long, unsigned long, unsigned __int64, void *, unsigned long, unsigned __int64 *, unsigned long *);

extern unsigned long Damage;     /* fois ou le pilote a signale un volume abime */

static FILE *Image;
static unsigned char *Memory;    /* image abimee, a la place du fichier */
static size_t MemorySize;
static unsigned long Seed;
static unsigned long RandomState = 2463534242UL;
static long Allocated;           /* blocs de memoire que le pilote n'a pas rendus */

void *host_alloc(size_t size)
{
    size_t body = (size + 4095) & ~(size_t) 4095;
    unsigned char *base;
    DWORD old;
    if (!body) body = 4096;
    base = VirtualAlloc(NULL, body + 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!base) return NULL;
    Allocated++;
    memset(base, 0xCD, body);
    VirtualProtect(base + body, 4096, PAGE_NOACCESS, &old);
    return base + body - size;
}

void host_free(void *p)
{
    MEMORY_BASIC_INFORMATION info;
    if (p && VirtualQuery(p, &info, sizeof(info)))
        if (VirtualFree(info.AllocationBase, 0, MEM_RELEASE)) Allocated--;
}

/* Le volume vient d'etre demonte. Le premier montage dit ce qui est deja pris par l'essai. */
static long Mounts, AtFirst, Leaks;
void host_left(void)
{
    if (!Mounts++) AtFirst = Allocated;
    else if (Allocated != AtFirst && !Leaks++) printf("  ECHEC  %ld blocs de memoire gardes au demontage %ld\n", Allocated - AtFirst, Mounts);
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
    RandomState ^= RandomState << 13; RandomState ^= RandomState >> 17; RandomState ^= RandomState << 5;
    return RandomState;
}

/* Abime les blocs de l'arbre (racine 40, feuilles 41 et 42), puis lit tous les fichiers. */
static int check_damaged(const char *dir)
{
    enum { BLOCK = 4096, TREE = 40, DRAWS = 3000 };
    char path[MAX_PATH];
    unsigned char *original, *buffer = host_alloc(16384);
    unsigned long i, obj, clean = 0, read = 0, told = 0, silent = 0;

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
        Damage = 0;
        for (obj = 10; obj <= 14; obj++) {
            unsigned __int64 size = 0;
            unsigned long returned = 0;
            if (k_read(2, obj, 0, buffer, 12000, &size, &returned) < 0) clean++; else read++;
        }
        if (Damage) told++; else if (Seed / 3 % 4 == 3) silent++;
    }
    printf("  %d arbres abimes : %lu erreurs propres, %lu lectures, aucun plantage\n", DRAWS, clean, read);
    printf("  %lu signales a Windows, %lu noeuds qui se designent eux-memes sans signalement\n", told, silent);
    return silent != 0;
}

/* --- Ecriture et coupures ------------------------------------------------------- */

long k_start(void);
long k_stop(void);
int  k_state(void);
unsigned long k_mtime(unsigned long, unsigned long);
long k_write(unsigned long, unsigned long, unsigned __int64, void *, unsigned long, unsigned long);
unsigned long k_map(unsigned long);
long k_sync(void);
long k_logged(void);
long k_place(void);
const unsigned char *k_changed(unsigned long);
extern int Grouped;
extern unsigned long Gathered;
extern unsigned long FewBlocks;

enum { SECTOR = 512, FILES = 60, WRITES = 150, CUTS = 3000, CHECKS = 40, FIRST_TIME = 2000000000 };

typedef struct {                /* une ecriture recue par le disque, ou un vidage de son cache */
    unsigned __int64 offset;
    unsigned long size;         /* 0 : vidage */
    unsigned char *data, *old;
    int step;                   /* modification en cours */
} REQUEST;

typedef struct { unsigned long dir, obj, size, time; unsigned char *data; } CONTENT;
typedef struct { int file; unsigned long offset, length; unsigned char *old, *data; } CHANGE;

static REQUEST *Requests;
static unsigned long RequestCount, RequestMax, WritesLeft = ~0UL;
static int Step;
static unsigned long RefuseAfter = ~0UL, RefuseCount, Refused;  /* des demandes refusees, puis de nouveau acceptees */
int RefuseContents = 0;       /* le disque refuse le contenu des fichiers, mais ni le journal, ni les cartes, ni l'arbre */
unsigned long ContentsRefused = 0;
static unsigned long Flushed;  /* les demandes d'avant sont sur le disque */
static int KeepLog = 1;       /* 0 : trop d'ecritures pour les garder */

static void add_request(unsigned __int64 offset, const void *buffer, unsigned long size)
{
    REQUEST *r;
    if (RequestCount == RequestMax) {
        RequestMax = RequestMax ? 2 * RequestMax : 4096;
        Requests = realloc(Requests, RequestMax * sizeof(*Requests));
        if (!Requests) ExitProcess(4);
    }
    r = &Requests[RequestCount++];
    r->offset = offset;
    r->size = size;
    r->step = Step;
    r->data = r->old = NULL;
    if (size) {
        r->data = malloc(size);
        r->old = malloc(size);
        if (!r->data || !r->old) ExitProcess(4);
        memcpy(r->data, buffer, size);
        memcpy(r->old, Memory + offset, size);
    }
}

static int refuse(void)
{
    if (RefuseAfter == ~0UL) return 0;
    if (RefuseAfter) { RefuseAfter--; return 0; }
    if (!RefuseCount) return 0;
    RefuseCount--;
    Refused++;
    return 1;
}

extern unsigned long BlockSize;
static int is_content(unsigned __int64 offset, const unsigned char *b)
{
    unsigned long block = (unsigned long) (offset / BlockSize);
    if (block <= 65536 / BlockSize + 2 + 8193 || block % (8 * BlockSize) == 0) return 0;
    return !(b[0] >= 1 && b[0] <= 5 && b[1] == 0 && b[2] + 256 * b[3] <= BlockSize / 8 && b[4] + 256 * b[5] < BlockSize);
}

int host_write(unsigned __int64 offset, const void *buffer, unsigned long size)
{
    if (offset % SECTOR || size % SECTOR || offset + size > MemorySize) return 0;
    if (!WritesLeft) return 0;      /* le disque a disparu */
    if (refuse()) return 0;
    if (RefuseContents && is_content(offset, buffer)) { ContentsRefused++; return 0; }
    WritesLeft--;
    if (KeepLog) add_request(offset, buffer, size);
    memcpy(Memory + offset, buffer, size);
    return 1;
}

static void undo_from(unsigned long from);

/* Refuse, le disque peut avoir perdu tout ce que son cache contenait, et accepter le vidage suivant */
int host_flush(void)
{
    if (refuse()) {
        if (next_random() % 2) undo_from(Flushed);
        return 0;
    }
    if (KeepLog) add_request(0, NULL, 0);
    Flushed = RequestCount;
    return 1;
}

/* Remet le disque comme avant la demande `from`, et oublie la suite. */
static void undo_from(unsigned long from)
{
    while (RequestCount > from) {
        REQUEST *r = &Requests[--RequestCount];
        if (r->size) memcpy(Memory + r->offset, r->old, r->size);
        free(r->data);
        free(r->old);
    }
}

/* Une ecriture non encore videe peut manquer, ou n'etre faite que pour certains secteurs. */
static void write_torn(const REQUEST *r)
{
    unsigned long s, how = next_random() % 3;
    unsigned char *mixed;
    if (how == 0) return;
    mixed = malloc(r->size);
    if (!mixed) ExitProcess(4);
    memcpy(mixed, r->data, r->size);
    if (how == 1)
        for (s = 0; s < r->size; s += SECTOR)
            if (next_random() % 2) memcpy(mixed + s, Memory + r->offset + s, SECTOR);
    host_write(r->offset, mixed, r->size);
    free(mixed);
}

/* Compare le disque avec ce qui est permis quand la modification `step` a ete coupee. */
static int check_state(CONTENT *files, int count, const CHANGE *changes, int done, int step, const char *when)
{
    static unsigned char *buffer;
    int i;
    unsigned long k;
    if (!buffer) buffer = malloc(1 << 20);
    for (i = 0; i < count; i++) {
        CONTENT *f = &files[i];
        const CHANGE *c = step > done && step <= WRITES && changes[step - 1].file == i ? &changes[step - 1] : NULL;
        unsigned __int64 size = 0;
        unsigned long got = 0, time = k_mtime(f->dir, f->obj);
        int is_new = c && time == FIRST_TIME + (unsigned long) step;
        long status = k_read(f->dir, f->obj, 0, buffer, f->size, &size, &got);
        if (status < 0 || size != f->size || got != f->size || (time != f->time && !is_new)) {
            printf("  ECHEC  %s, modification %d : objet %lu/%lu, statut %08lx, date %lu\n", when, step, f->dir, f->obj, status, time);
            return 0;
        }
        for (k = 0; k < f->size; k++) {
            int inside = c && k >= c->offset && k < c->offset + c->length;
            unsigned char after = inside ? c->data[k - c->offset] : f->data[k];
            if (buffer[k] != after && (is_new || buffer[k] != f->data[k])) {
                printf("  ECHEC  %s, modification %d : objet %lu/%lu faux a l'octet %lu\n", when, step, f->dir, f->obj, k);
                return 0;
            }
        }
    }
    return 1;
}

/* Recopie le disque en memoire dans un fichier (seuls les blocs changes), puis le fait controler. */
static int run_fsck(const char *fsck, const char *path)
{
    static unsigned char *shadow;
    static FILE *file;
    char command[2 * MAX_PATH + 64];
    size_t b;
    if (!shadow) {
        shadow = malloc(MemorySize);
        file = fopen(path, "wb");
        if (!shadow || !file || fwrite(Memory, 1, MemorySize, file) != MemorySize) return -1;
        memcpy(shadow, Memory, MemorySize);
        fclose(file);
    } else {
        file = fopen(path, "r+b");
        if (!file) return -1;
        for (b = 0; b < MemorySize; b += 4096) {
            if (memcmp(shadow + b, Memory + b, 4096)) {
                memcpy(shadow + b, Memory + b, 4096);
                _fseeki64(file, b, SEEK_SET);
                if (fwrite(Memory + b, 1, 4096, file) != 4096) return -1;
            }
        }
        fclose(file);
    }
    snprintf(command, sizeof(command), "\"\"%s\" --check --yes \"%s\" >\"%s.txt\" 2>&1 <nul\"", fsck, path, path);
    return system(command);
}

static int check_cuts(const char *image, const char *dir, const char *fsck)
{
    static CONTENT files[FILES];
    static CHANGE changes[WRITES];
    char path[MAX_PATH];
    unsigned long d, o, size, seen = 0, *cuts, base, i, j, checked = 0, again = 0;
    int count = 0, done, step;
    long status;
    REQUEST *log;
    unsigned long log_count;
    FILE *f;

    /* Tout le disque en memoire */
    f = fopen(image, "rb");
    if (!f) return 2;
    _fseeki64(f, 0, SEEK_END);
    MemorySize = (size_t) _ftelli64(f);
    rewind(f);
    Memory = malloc(MemorySize);
    if (!Memory || fread(Memory, 1, MemorySize, f) != MemorySize) return 2;
    fclose(f);

    /* Des fichiers au hasard */
    snprintf(path, sizeof(path), "%s\\fichiers.txt", dir);
    f = fopen(path, "r");
    if (!f || !k_mount()) { printf("  ECHEC  image illisible\n"); return 2; }
    while (fscanf(f, "%lu %lu %lu", &d, &o, &size) == 3) {
        int slot = count < FILES ? count : (int) (next_random() % ++seen);
        if (!size || size > 1 << 20) continue;
        if (count < FILES) { count++; seen = count; }
        if (slot >= FILES) continue;
        files[slot].dir = d; files[slot].obj = o; files[slot].size = size;
    }
    fclose(f);
    for (step = 0; step < count; step++) {
        CONTENT *c = &files[step];
        snprintf(path, sizeof(path), "%s\\%lu_%lu.bin", dir, c->dir, c->obj);
        f = fopen(path, "rb");
        c->data = malloc(c->size);
        if (!f || !c->data || fread(c->data, 1, c->size, f) != c->size) return 2;
        fclose(f);
        c->time = k_mtime(c->dir, c->obj);
    }

    /* Les transactions doivent passer par la fin du journal et revenir au debut */
    {
        unsigned long *sb = (unsigned long *) (Memory + 65536), first = sb[3], length = sb[5];
        unsigned long *header = (unsigned long *) (Memory + (unsigned __int64) (first + length) * 4096);
        if (header[1] < length - 300) header[1] = length - 300;
        if (!k_mount()) return 2;
    }

    /* Les modifications, d'une traite */
    Step = 0;
    status = k_start();
    if (status < 0) { printf("  ECHEC  demarrage, statut %08lx\n", status); return 1; }
    for (step = 1; step <= WRITES; step++) {
        CHANGE *c = &changes[step - 1];
        CONTENT *t;
        c->file = next_random() % count;
        t = &files[c->file];
        c->offset = next_random() % t->size;
        if (next_random() % 3 == 0) c->offset = t->size > 3000 ? t->size - 1 - next_random() % 3000 : 0;
        c->length = 1 + next_random() % min(t->size - c->offset, 20000);
        c->data = malloc(c->length);
        c->old = malloc(c->length);
        if (!c->data || !c->old) return 2;
        for (i = 0; i < c->length; i++) c->data[i] = (unsigned char) next_random();
        Step = step;
        status = k_write(t->dir, t->obj, c->offset, c->data, c->length, FIRST_TIME + step);
        if (status < 0) { printf("  ECHEC  objet %lu/%lu, position %lu, statut %08lx\n", t->dir, t->obj, c->offset, status); return 1; }
    }
    Step = WRITES + 1;
    if (k_stop() < 0) { printf("  ECHEC  arret\n"); return 1; }
    log = Requests;
    log_count = RequestCount;
    printf("  %d modifications de %d fichiers, %lu demandes au disque\n", WRITES, count, log_count);

    /* Etat final, puis retour au depart */
    if (fsck) {
        status = run_fsck(fsck, "coupures.img");
        if (status) { printf("  ECHEC  reiserfsck, etat final : code %ld\n", status); return 1; }
    }
    if (!k_mount() || k_state() != 1) { printf("  ECHEC  volume non demonte proprement\n"); return 1; }
    for (i = log_count; i-- > 0; )
        if (log[i].size) memcpy(Memory + log[i].offset, log[i].old, log[i].size);
    Requests = NULL;
    RequestCount = RequestMax = 0;

    /* Les coupures, dans l'ordre */
    cuts = malloc(CUTS * sizeof(*cuts));
    for (i = 0; i < CUTS; i++) cuts[i] = next_random() % (log_count + 1);
    for (i = 1; i < CUTS; i++) {
        unsigned long c = cuts[i];
        for (j = i; j > 0 && cuts[j - 1] > c; j--) cuts[j] = cuts[j - 1];
        cuts[j] = c;
    }
    for (base = 0, done = 0, i = 0; i < CUTS; i++) {
        unsigned long safe = cuts[i];
        char when[64];

        /* Tout ce qui precede le dernier vidage est sur le disque */
        while (safe > 0 && log[safe - 1].size) safe--;
        for (; base < safe; base++)
            if (log[base].size) memcpy(Memory + log[base].offset, log[base].data, log[base].size);
        step = cuts[i] < log_count ? log[cuts[i]].step : WRITES + 1;
        for (; done < step - 1; done++) {
            CHANGE *c = &changes[done];
            memcpy(files[c->file].data + c->offset, c->data, c->length);
            files[c->file].time = FIRST_TIME + done + 1;
        }
        Seed = i;
        for (j = safe; j < cuts[i]; j++) write_torn(&log[j]);

        snprintf(when, sizeof(when), "coupure %lu", cuts[i]);
        if (!k_mount() || !check_state(files, count, changes, done, step, when)) { printf("  ECHEC  %s\n", when); return 1; }
        if (fsck && i % (CUTS / CHECKS) == 0) {
            status = run_fsck(fsck, "coupures.img");
            if (status) { printf("  ECHEC  reiserfsck, %s : code %ld\n", when, status); return 1; }
            checked++;
        }

        /* Reprise, elle-meme coupee une fois sur deux, puis reprise encore */
        if (i % 4 == 0) {
            Step = 0;
            if (i % 8 == 0) {
                WritesLeft = next_random() % 8;
                k_start();
                WritesLeft = ~0UL;
                if (!k_mount() || !check_state(files, count, changes, done, step, "reprise coupee")) return 1;
            }
            if (k_start() < 0 || k_stop() < 0 || !k_mount() || k_state() != 1 ||
                !check_state(files, count, changes, done, step, "reprise")) {
                printf("  ECHEC  reprise apres %s\n", when);
                return 1;
            }
            again++;
            if (fsck && i % (CUTS / CHECKS) == 0) {
                status = run_fsck(fsck, "coupures.img");
                if (status) { printf("  ECHEC  reiserfsck, reprise apres %s : code %ld\n", when, status); return 1; }
                checked++;
            }
        }
        undo_from(0);
    }
    printf("  %d coupures, %lu reprises, %lu controles par reiserfsck : tout est coherent\n", CUTS, again, checked);
    return 0;
}

#include "arbre.c"
#include "noms.c"

static int run(int argc, char **argv)
{
    char path[MAX_PATH], group[32];
    unsigned long obj, off, len, size;
    int failures = 0, count = 0;
    FILE *cases;

    SetUnhandledExceptionFilter(on_crash);
    if (argc == 4 && !strcmp(argv[1], "-image")) return check_image(argv[2], argv[3]);
    if (argc >= 4 && !strcmp(argv[1], "-coupures")) return check_cuts(argv[2], argv[3], argc > 4 && argv[4][0] ? argv[4] : NULL);
    if (argc >= 6) RandomState += strtoul(argv[5], NULL, 10) * 2654435761UL;       /* autre tirage */
    Grouped = getenv("RFSD_GROUPE") ? atoi(getenv("RFSD_GROUPE")) : 0;
    if (argc >= 4 && !strcmp(argv[1], "-arbre")) return check_changes(argv[2], argv[3], argc > 4 && argv[4][0] ? argv[4] : NULL);
    if (argc >= 4 && !strcmp(argv[1], "-taille")) return check_sizes(argv[2], argv[3], argc > 4 && argv[4][0] ? argv[4] : NULL);
    if (argc >= 3 && !strcmp(argv[1], "-refus")) return check_refused(argv[2], argc > 3 && argv[3][0] ? argv[3] : NULL);
    if (argc >= 3 && !strcmp(argv[1], "-deplace")) return check_moving(argv[2], argc > 3 && argv[3][0] ? argv[3] : NULL);
    if (argc >= 3 && !strcmp(argv[1], "-zones")) return check_zones(argv[2], argc > 3 && argv[3][0] ? argv[3] : NULL);
    if (argc >= 3 && !strcmp(argv[1], "-nombreux")) return check_many(argv[2], argc > 3 && argv[3][0] ? argv[3] : NULL);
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

/* Un volume sain n'est jamais signale abime, meme apres une coupure ; un volume abime l'est toujours */
/* Jamais plus de 3 Go, reiserfsck compris : Windows refuse le reste et l'essai s'arrete, au lieu d'etouffer le PC.
   RFSD_MEMOIRE : une autre limite, en Mo. */
static HANDLE Job;
static int limit_memory(void)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = { 0 };
    const char *other = getenv("RFSD_MEMOIRE");

    Job = CreateJobObjectW(NULL, NULL);
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_JOB_MEMORY;
    limits.JobMemoryLimit = (SIZE_T) (other ? atoi(other) : 3072) << 20;
    return Job && SetInformationJobObject(Job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) && AssignProcessToJobObject(Job, GetCurrentProcess());
}

static int run_all(int argc, char **argv);
int main(int argc, char **argv)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION used = { 0 };
    int status;

    if (!limit_memory()) { printf("  ECHEC  pas de limite de memoire\n"); return 5; }
    status = run_all(argc, argv);
    QueryInformationJobObject(Job, JobObjectExtendedLimitInformation, &used, sizeof(used), NULL);
    if (Mounts > 1) printf("  memoire du driver : %ld demontages, %ld avec des blocs gardes\n", Mounts - 1, Leaks);
    if (!status && Leaks) status = 1;
    if (used.PeakJobMemoryUsed >> 20 > 500) printf("  memoire : %llu Mo au plus\n", (unsigned long long) (used.PeakJobMemoryUsed >> 20));
    return status;
}

static int run_all(int argc, char **argv)
{
    int status = run(argc, argv);
    int damaged = argc == 3 && (!strcmp(argv[2], "abime") || !strcmp(argv[1], "-hasard"));

    if (!status && !damaged != !Damage) {
        printf("  ECHEC  volume %s, signale abime %lu fois\n", damaged ? "abime" : "sain", Damage);
        return 1;
    }
    return status;
}
