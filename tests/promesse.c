/*
 * Ecritures acceptees par le cache, puis un volume que des noms remplissent jusqu'au refus : tout ce qui a ete accepte doit
 * arriver sur le disque. Le vrai code du driver decide ce que le cache peut accepter (promesse-noyau.c).
 * Usage : promesse.exe IMAGE TIRAGE TOURS SORTIE
 */
#define main host_main
#include "host.c"
#undef main
void p_start(void), p_lazy(int), p_close(int), p_room(void); int p_open(const unsigned long *), p_ahead(int);
long p_write(int, unsigned long, void *, unsigned long), p_flush(int); unsigned long p_size(int), p_promised(void);
extern unsigned long Lost, Promises;
#define FULL ((long) 0xC000007F)
enum { MANY = 300, PART = 1 << 20 };
static struct { int slot; unsigned long key[2], size, seed; } F[MANY];
static unsigned char buffer[PART], back[PART];
static unsigned char byte_of(unsigned long seed, unsigned long at) { return (unsigned char) ((seed * 2654435761u + at * 31 + (at >> 9) * 7) >> 3); }
static int bad(const char *what, long st) { printf("  ECHEC  tour %lu : %s %08lx, libres %lu, promis %lu\n", Step, what, st, k_free(), p_promised()); return 0; }
static int dump(const char *out) { FILE *f = fopen(out, "wb"); int ok = f && fwrite(Memory, 1, MemorySize, f) == MemorySize; if (f) fclose(f); return ok; }
static int append(int i, unsigned long n)
{
    unsigned long k; long st;
    for (k = 0; k < n; k++) buffer[k] = byte_of(F[i].seed, F[i].size + k);
    st = p_write(F[i].slot, F[i].size, buffer, n);
    if (st >= 0) F[i].size += n; else if (st != FULL) return bad("ecriture", st);
    return p_size(F[i].slot) == F[i].size ? 1 : bad("taille apres l'ecriture", p_size(F[i].slot));
}
static int same(int i)
{
    unsigned long at, got, k; unsigned __int64 size = 0;
    for (at = 0; at < F[i].size || !at; at += PART) {
        got = 0; if (k_read(F[i].key[0], F[i].key[1], at, back, PART, &size, &got) < 0 && F[i].size) return bad("relecture", i);
        if (size != F[i].size || got != min(PART, F[i].size - at)) return bad("taille relue", (long) size);
        for (k = 0; k < got; k++) if (back[k] != byte_of(F[i].seed, at + k)) return bad("contenu relu", at + k);
    }
    return 1;
}
int main(int argc, char **argv)
{
    unsigned long root[2] = { 1, 2 }, big[2], dir[2], key[2], turns = atoi(argv[3]), t, n, at, cached, most = 0, promised, names = 0, refused = 0; unsigned long long hold; int i, files, small; char target[4000], name[300], out[200]; long st;
    RandomState += atoi(argv[2]) * 7919;
    Grouped = 1;
    if (!load_image(argv[1]) || !check_tree("depart") || k_start() < 0) { printf("  ECHEC depart\n"); return 2; }
    KeepLog = 0; p_start(); memset(target, 't', sizeof(target)); target[min(3900, BlockSize - 300)] = 0;
    for (t = 1; t <= turns; t++) {
        Step = t; small = t % 3 == 0; files = small ? MANY : 1 + next_random() % 6;
        cached = (small ? 2u << 20 : t % 3 == 1 ? (getenv("RFSD_CACHE") ? atoi(getenv("RFSD_CACHE")) : 60u) << 20 : 4u << 20) + next_random() % (1u << 20);
        sprintf(name, "tour %lu", t); if (k_create(root, name, 1, t, dir) < 0 || k_create(dir, "gros", 0, t, big) < 0) return bad("depart du tour", 0), 1;
        for (i = 0; i < files; i++) {
            sprintf(name, "ecrit %d", i); if (k_create(dir, name, 0, t, F[i].key) < 0) return bad("creer", 0), 1;
            F[i].size = 0; F[i].seed = next_random(); if ((F[i].slot = p_open(F[i].key)) < 0) return bad("ouvrir", 0), 1;
        }
        k_sync();
        /* Il reste un peu plus que ce que le cache va recevoir */
        hold = (unsigned long long) cached / BlockSize * (100 + next_random() % 6) / 100 + 2048 + files + next_random() % 600;
        memset(buffer, 0xA5, PART);
        for (at = 0; k_free() > hold; at += n) { n = (unsigned long) min((unsigned long long) PART, (k_free() - hold) * BlockSize); if (k_write(big[0], big[1], at, buffer, n, t) < 0) return bad("remplir", 0), 1; }
        k_sync();
        for (n = cached; n > 0; ) { unsigned long part = small ? 1 + next_random() % 12000 : 1 + next_random() % PART; part = min(part, n); if (!append(next_random() % files, part)) return 1; n -= part; if (next_random() % 200 == 0) p_lazy(F[next_random() % files].slot); }
        promised = p_promised(); most = max(most, promised);
        /* Des noms jusqu'au refus, parfois pendant que l'ecrivain differe travaille */
        for (n = 0, st = 0; n < 200000; n++) {
            sprintf(name, "nom %lu %0*d", n, 1 + (int) (next_random() % 220), 7);       /* assez long pour que l'arbre grandisse vite */
            p_room(); st = n % 3 ? k_symlink(dir, name, target, t, key) : k_create(dir, name, next_random() % 4 == 0, t, key);
            if (st < 0) break;
            if (t % 2 && next_random() % 300 == 0) p_lazy(F[next_random() % files].slot);
            if (next_random() % 500 == 0) k_sync();
        }
        if (st != FULL) return bad("les noms n'ont pas rempli le volume", st), 1;
        names += n; refused++;
        for (i = 0; i < files; i++) if ((st = p_flush(F[i].slot)) < 0) return bad("ACCEPTE PUIS PERDU", st), 1;
        if (Lost || p_promised()) return bad("pages refusees", Lost), 1;
        k_sync(); if (!check_tree("plein")) return 1;
        for (i = 0; i < files; i++) { if (!same(i)) return 1; p_close(F[i].slot); }
        if (k_stop() < 0 || !k_mount()) return 1;
        for (i = 0; i < files; i++) if (!same(i)) return 1;
        sprintf(out, "%s.%lu", argv[4], t); if (!dump(out) || !load_image(argv[1]) || k_start() < 0) return 1;
    }
    printf("  blocs de %lu : %lu tours, %lu ecritures en cache, jusqu'a %lu blocs promis, %lu noms avant le refus ; rien de perdu\n", BlockSize, refused, Promises, most, names);
    return Damage ? 1 : 0;
}
