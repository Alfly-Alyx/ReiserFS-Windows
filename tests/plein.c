/*
 * Un volume plein jusqu'au dernier bloc : dossiers et fichiers crees dedans, ecritures refusees faute de place. Un objet
 * refuse ne doit laisser aucune trace, un objet accepte doit se relire. Lance par tests/linux/simulation.sh.
 * Usage : plein.exe IMAGE TIRAGE OPERATIONS SORTIE   (SORTIE.1, SORTIE.2... : images pour reiserfsck)
 */
#define main host_main
#include "host.c"
#undef main
enum { OBJECTS = 6000, LONGEST = 40000 };
#define FULL ((long) 0xC000007F)
static struct { int kind, parent; unsigned long key[2], size, seed; char name[72]; } O[OBJECTS];     /* 1 dossier, 2 fichier */
static int count;
static unsigned long tally[8];          /* dossiers, fichiers, ecritures : acceptes, refuses */
static unsigned char want[LONGEST], got_data[1 << 20];
static unsigned char byte_of(unsigned long seed, unsigned long at) { return (unsigned char) ((seed * 2654435761u + at * 31 + (at >> 9)) >> 3); }
static unsigned long *parent_key(int i) { static unsigned long root[2] = { 1, 2 }; return i < 0 ? root : O[i].key; }
static int bad(const char *what, const char *name, long st) { printf("  ECHEC  etape %lu : %s %s %08lx\n", Step, what, name, st); return 0; }
static int reread(const char *when)
{
    int i; unsigned long k, got; unsigned __int64 size; unsigned long key[2];
    if (!check_tree(when)) return 0;
    for (i = 0; i < count; i++) if (O[i].kind) {
        if (k_lookup(parent_key(O[i].parent), O[i].name, key) < 0 || key[0] != O[i].key[0] || key[1] != O[i].key[1]) return bad("nom perdu", O[i].name, 0);
        if (O[i].kind == 2) {
            size = 0; got = 0;
            if (k_read(O[i].key[0], O[i].key[1], 0, got_data, LONGEST, &size, &got) < 0 || size != O[i].size || got != O[i].size) return bad("taille fausse", O[i].name, (long) size);
            for (k = 0; k < got; k++) if (got_data[k] != byte_of(O[i].seed, k)) return bad("contenu faux", O[i].name, k);
        }
    }
    return 1;
}
static int dump(const char *out) { FILE *f = fopen(out, "wb"); int ok = f && fwrite(Memory, 1, MemorySize, f) == MemorySize; if (f) fclose(f); return ok; }
static int make(int kind, int parent, unsigned long time)
{
    unsigned long key[2]; long st; int n = count;
    if (n == OBJECTS) return 1;
    sprintf(O[n].name, "%s %04d %.*s", kind == 1 ? "dossier" : "fichier", n, (int) (next_random() % 50), "un nom assez long pour que l'arbre doive se diviser");
    st = k_create(parent_key(parent), O[n].name, kind == 1, time, O[n].key);
    if (st < 0 && st != FULL) return bad("creer", O[n].name, st);
    tally[(kind - 1) * 2 + (st < 0)]++;
    if (st < 0) return k_lookup(parent_key(parent), O[n].name, key) < 0 ? 1 : bad("refuse mais present", O[n].name, st);
    O[n].kind = kind; O[n].parent = parent; O[n].size = 0; O[n].seed = next_random(); count++;
    return 1;
}
static int append(int i, unsigned long time)        /* comme RfsdWriteFile : apres un refus, le fichier reprend sa taille */
{
    unsigned long n = 1 + next_random() % (next_random() % 2 ? 300 : 20000), k; long st;
    if (O[i].size + n > LONGEST) return 1;
    for (k = 0; k < n; k++) want[k] = byte_of(O[i].seed, O[i].size + k);
    st = k_write(O[i].key[0], O[i].key[1], O[i].size, want, n, time);
    tally[4 + (st < 0)]++;
    if (st < 0 && st != FULL) return bad("ecrire", O[i].name, st);
    if (st >= 0) O[i].size += n;
    else if ((st = k_resize(O[i].key, O[i].size, time)) < 0 && st != FULL) return bad("rendre la taille", O[i].name, st);
    return 1;
}
static int fill(unsigned long *key, unsigned __int64 *at, unsigned long time)       /* jusqu'au dernier bloc */
{
    unsigned long part = sizeof(got_data); long st;
    memset(got_data, 0xA5, sizeof(got_data));
    while (part >= BlockSize) {
        st = k_write(key[0], key[1], *at, got_data, part, time);
        if (st >= 0) *at += part;
        else if (st != FULL) return bad("remplir", "", st);
        else { if ((st = k_resize(key, *at, time)) < 0) return bad("remplir, taille", "", st); part /= 2; }
    }
    return 1;
}
int main(int argc, char **argv)     /* image tirage etapes sortie */
{
    unsigned long root[2] = { 1, 2 }, big[2], steps = atoi(argv[3]), s, n, dumps = 0, zero = 0; unsigned __int64 at = 0; int i; char out[200];
    RandomState += atoi(argv[2]) * 7919;
    Grouped = getenv("RFSD_GROUPE") ? atoi(getenv("RFSD_GROUPE")) : 0;
    FewBlocks = 512;
    if (!load_image(argv[1]) || !check_tree("depart") || (k_trim_freed(Grouped != 2), k_start()) < 0) { printf("  ECHEC depart\n"); return 2; }
    KeepLog = 0;
    if (k_create(root, "gros", 0, 1, big) < 0) return 1;
    for (i = 0; i < 12; i++) if (!make(1 + (i > 5), i > 5 ? i - 6 : -1, 1)) return 1;
    for (s = 1; s <= steps; s++) {
        Step = Seed = s;
        if (s % 50 == 1) { k_sync(); if (!fill(big, &at, s)) return 1; k_sync(); if (!fill(big, &at, s)) return 1; zero += k_free() == 0; }
        do i = next_random() % count; while (O[i].kind != 1);
        n = next_random() % 20;
        if (n < 6) { if (!make(1, next_random() % 4 ? i : -1, s)) return 1; }
        else if (n < 14) { if (!make(2, i, s)) return 1; }
        else if (n < 18) { do i = next_random() % count; while (O[i].kind != 2); if (!append(i, s)) return 1; }
        else if (n < 19 && at > 4 * BlockSize) { at -= (1 + next_random() % 3) * BlockSize; if (k_resize(big, at, s) < 0) return bad("raccourcir", "gros", 0); }     /* un peu de place */
        else { do i = next_random() % count; while (O[i].kind != 2); long st = k_remove(parent_key(O[i].parent), O[i].name, s); if (st < 0 && st != FULL) return bad("supprimer", O[i].name, st); if (st >= 0) O[i].kind = 0; else printf("  note : suppression refusee faute de place\n"); }
        /* Un attribut et des dates ne demandent aucune place */
        do i = next_random() % count; while (!O[i].kind); if (k_readonly(O[i].key, s % 2, s) < 0) return bad("attribut", O[i].name, 0);
        if (Grouped && next_random() % 9 == 0) k_sync();
        if (s % 25 == 0 && !reread("plein")) return 1;
        if (s % (steps / 4) == 0) {
            if (k_stop() < 0 || !k_mount() || !reread("remonte")) return 1;
            sprintf(out, "%s.%lu", argv[4], ++dumps); if (!dump(out)) return 1;
            k_trim_freed(Grouped != 2); if (k_start() < 0) return 1;
        }
    }
    printf("  blocs de %lu, plein %lu fois ; acceptes/refuses : dossiers %lu/%lu, fichiers %lu/%lu, ecritures %lu/%lu ; tout se relit\n", BlockSize, zero, tally[0], tally[1], tally[2], tally[3], tally[4], tally[5]);
    return Damage ? 1 : 0;
}
