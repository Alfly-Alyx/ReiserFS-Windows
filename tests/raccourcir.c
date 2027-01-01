/*
 * Un fichier est raccourci, un autre prend ses blocs, le premier est supprime : apres chaque operation, tous les
 * fichiers sont relus, et les tables comparees a l'arbre. Lance par tests/linux/simulation.sh.
 * Usage : raccourcir.exe IMAGE TIRAGE OPERATIONS SORTIE   (SORTIE.1, SORTIE.2... : images pour reiserfsck)
 */
#define main host_main
#include "host.c"
#undef main
long k_move(const unsigned long *, unsigned long, unsigned long, unsigned long);
unsigned long k_where(const unsigned long *, unsigned long);
enum { FILES_MAX = 12 };
static struct { int alive; unsigned long key[2], size; unsigned char *data; char name[16]; } F[FILES_MAX];
static unsigned char *got_data;
static unsigned long LIM;
static void fill(unsigned char *p, unsigned long n) { while (n--) *p++ = (unsigned char) (next_random() >> 7); }
static int reread(const char *when)
{
    int f; unsigned __int64 size; unsigned long got;
    if (!check_tree(when)) return 0;
    for (f = 0; f < FILES_MAX; f++) if (F[f].alive) {
        size = 0; got = 0;
        if (F[f].size && (k_read(F[f].key[0], F[f].key[1], 0, got_data, F[f].size, &size, &got) < 0 || size != F[f].size || got != F[f].size || memcmp(got_data, F[f].data, F[f].size)))
            { unsigned long i; for (i = 0; i < got && got_data[i] == F[f].data[i]; i++); printf("  ECHEC  %s : %s faux, taille %lu/%lu, octet %lu\n", when, F[f].name, (unsigned long) size, F[f].size, i); return 0; }
    }
    return 1;
}
static int dump(const char *out) { FILE *f = fopen(out, "wb"); int ok = f && fwrite(Memory, 1, MemorySize, f) == MemorySize; if (f) fclose(f); return ok; }
int main(int argc, char **argv)     /* image tirage etapes sortie */
{
    unsigned long root[2] = { 1, 2 }, steps = atoi(argv[3]), s, n, at, cuts = 0, dels = 0, writes = 0, moves = 0, taken = 0, i, dumps = 0; int f; char when[80], out[200]; long st;
    RandomState += atoi(argv[2]) * 7919; 
    Grouped = getenv("RFSD_GROUPE") ? atoi(getenv("RFSD_GROUPE")) : 0;
    FewBlocks = 512;
    if (!load_image(argv[1]) || !check_tree("depart") || (k_trim_freed(Grouped != 2), k_start()) < 0) { printf("  ECHEC depart\n"); return 2; }
    KeepLog = 0;
    LIM = (unsigned long) min(12UL << 20, (unsigned __int64) k_free() * BlockSize / 8);
    got_data = malloc(LIM);
    printf("  blocs de %lu, %lu libres, fichiers jusqu'a %lu Kio\n", BlockSize, k_free(), LIM >> 10);
    unsigned long start = k_free();
    for (s = 1; s <= steps; s++) {
        Step = Seed = s; f = next_random() % FILES_MAX; n = next_random() % 10;
        if (!F[f].alive) {
            sprintf(F[f].name, "f%d", f);
            if ((st = k_create(root, F[f].name, 0, s, F[f].key)) < 0) { printf("  ECHEC creer %08lx\n", st); return 1; }
            F[f].alive = 1; F[f].size = 0; F[f].data = calloc(1, LIM); n = 9;
        }
        if (n < 3) {            /* raccourcir, vers tout, presque rien, une queue, un bord de bloc */
            unsigned long to = next_random() % 4 == 0 ? next_random() % 3000 : next_random() % (F[f].size + 1);
            if (next_random() % 3 == 0) to -= to % BlockSize;
            if (next_random() % 5 == 0) to = 0;
            if (to > F[f].size) to = F[f].size;
            sprintf(when, "etape %lu raccourcir", s); cuts++;
            if ((st = k_resize(F[f].key, to, s)) < 0) { printf("  ECHEC %s %08lx\n", when, st); return 1; }
            memset(F[f].data + to, 0, LIM - to); F[f].size = to;
        } else if (n < 5) {     /* supprimer, souvent juste apres qu'un autre a grandi */
            sprintf(when, "etape %lu supprimer", s); dels++;
            if ((st = k_remove(root, F[f].name, s)) < 0) { printf("  ECHEC %s %08lx\n", when, st); return 1; }
            F[f].alive = 0; free(F[f].data);
        } else if (n < 7 && F[f].size) {        /* deplacer a un endroit choisi, comme le fait BitLocker : tout ou un peu, trous compris */
            unsigned long all = (F[f].size + BlockSize - 1) / BlockSize, to = 20 + next_random() % (unsigned long) (MemorySize / BlockSize - 20);
            at = next_random() % 3 ? next_random() % all : 0; i = next_random() % 3 ? 1 + next_random() % (all - at) : all - at;
            sprintf(when, "etape %lu deplacer", s);
            st = k_move(F[f].key, at, to, i);
            if (st == (long) 0xC0000021 || st == (long) 0xC000000D) taken++;
            else if (st < 0) { printf("  ECHEC %s %08lx\n", when, st); return 1; }
            else { moves++; for (n = 0; n < i; n += 1 + i / 7) if (k_where(F[f].key, at + n) != to + n) { printf("  ECHEC %s : bloc %lu en %lu, pas en %lu\n", when, at + n, k_where(F[f].key, at + n), to + n); return 1; } }
        } else {
            at = next_random() % 2 ? F[f].size : next_random() % (F[f].size + 1);
            if (next_random() % 6 == 0) at += next_random() % (40 * BlockSize);    /* un trou */
            i = 1 + next_random() % (next_random() % 3 ? LIM / 3 : 5000);
            if (at >= LIM) at = 0; if (at + i > LIM) i = LIM - at;
            sprintf(when, "etape %lu ecrire", s); writes++;
            fill(F[f].data + at, i);
            if ((st = k_write(F[f].key[0], F[f].key[1], at, F[f].data + at, i, s)) < 0) { printf("  ECHEC %s %08lx\n", when, st); return 1; }
            if (at + i > F[f].size) F[f].size = at + i;
        }
        if (Grouped && next_random() % 7 == 0) k_sync();
        if (!reread(when)) return 1;
        if (s % (steps / 4) == 0) {
            if (k_stop() < 0 || !k_mount() || !reread("remonte")) return 1;
            sprintf(out, "%s.%lu", argv[4], ++dumps); if (!dump(out)) return 1;
            k_trim_freed(Grouped != 2); if (k_start() < 0) return 1;
        }
    }
    for (f = 0; f < FILES_MAX; f++) if (F[f].alive && k_remove(root, F[f].name, s) < 0) return 1;
    memset(F, 0, sizeof(F));
    if (k_stop() < 0 || !k_mount() || !reread("vide")) return 1;
    sprintf(out, "%s.%lu", argv[4], ++dumps); if (!dump(out)) return 1;
    if (k_free() != start) { printf("  ECHEC %lu blocs libres au lieu de %lu\n", k_free(), start); return 1; }
    printf("  %lu deplacements, %lu refuses, %lu ecritures, %lu raccourcis, %lu suppressions : contenu, tables et compte exacts apres chaque etape\n", moves, taken, writes, cuts, dels);
    return Damage ? 1 : 0;
}
