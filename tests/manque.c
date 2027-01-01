/*
 * La memoire manque, une fois ou jusqu'a la fin, a chaque demande possible l'une apres l'autre, pendant que des fichiers sont crees, ecrits,
 * renommes et supprimes. Le volume ne doit ni refuser les ecritures suivantes, ni se dire abime, ni garder un bloc.
 * Lance par tests/linux/simulation.sh.  Usage : manque.exe IMAGE TIRAGE PAS SORTIE
 */
#define main host_main
#include "host.c"
#undef main
extern long DiskReserve, MemoryAsked, MemoryFails, MemoryShort;
static unsigned char data[60000], back[60000];
static const char *where = "";
static long first_error;
static long say(const char *what, long st) { if (st < 0 && !first_error) { first_error = st; where = what; } return st; }
static unsigned long root[2] = { 1, 2 };
static void work(unsigned long t)
{
    unsigned long dir[2], f[2], g[2];
    if (say("dossier", k_create(root, "essai", 1, t, dir)) < 0) return;
    if (say("fichier", k_create(dir, "un", 0, t, f)) >= 0) {
        say("ecrire", k_write(f[0], f[1], 0, data, 60000, t));
        say("ajouter", k_write(f[0], f[1], 60000, data, 300, t));
        say("raccourcir", k_resize(f, 20000, t));
        say("renommer", k_rename(dir, "un", root, "essai un", 0, t));
    }
    if (say("fichier 2", k_create(dir, "deux", 0, t, g)) >= 0) { say("ecrire 2", k_write(g[0], g[1], 0, data, 700, t)); say("supprimer", k_remove(dir, "deux", t)); }
    say("valider", k_sync());
    say("mettre en place", k_place());
}
static int gone(const unsigned long *dir, const char *name, unsigned long t) { unsigned long k[2]; long st; return k_lookup(dir, name, k) < 0 || (st = k_remove(dir, name, t)) >= 0 || (printf("  ECHEC  retirer %s %08lx\n", name, st), 0); }
static int clean(unsigned long t) { unsigned long dir[2]; if (k_lookup(root, "essai", dir) >= 0 && (!gone(dir, "un", t) || !gone(dir, "deux", t))) return 0; long a, b = 0; if (!gone(root, "essai un", t) || !gone(root, "essai", t)) return 0; if ((a = k_sync()) < 0 || (b = k_place()) < 0) printf("  ECHEC  valider %08lx %08lx\n", a, b); return a >= 0 && b >= 0; }
int main(int argc, char **argv)
{
    unsigned long keep[2], got, free, tries = 0, refused = 0, step = atoi(argv[3]); unsigned __int64 size; long at, start, st; char out[200]; FILE *f; int bad = 0, i;
    Grouped = getenv("RFSD_GROUPE") ? atoi(getenv("RFSD_GROUPE")) : 0; FewBlocks = 512;
    DiskReserve = atoi(argv[2]) == 3; MemoryShort = atoi(argv[2]) == 1 ? 1 : 100000000;       /* une fois ; jusqu'a la fin ; jusqu'apres le demontage, avec la reserve */
    for (i = 0; i < 60000; i++) data[i] = (unsigned char) (i * 7 + i / 251);
    if (!load_image(argv[1]) || (k_trim_freed(Grouped != 2), k_start()) < 0) { printf("  ECHEC depart\n"); return 2; }
    KeepLog = 0;
    if (k_create(root, "garde", 0, 1, keep) < 0 || k_write(keep[0], keep[1], 0, data, 60000, 1) < 0) return 1;
    work(1); if (!clean(1)) return 1;
    free = k_free();
    for (at = 1; ; at += step) {
        if (DiskReserve) {      /* ce qui attend dans le groupe doit survivre a un demontage sans memoire */
            for (i = 0; i < 300; i++) data[i] = (unsigned char) (at * 13 + i);
            if (k_write(keep[0], keep[1], 0, data, 300, at + 1) < 0) return 1;
        }
        first_error = 0; where = ""; start = MemoryAsked; MemoryFails = start + at; work(at + 1);
        i = MemoryAsked < MemoryFails;
        if (DiskReserve) {
            if ((st = k_stop()) < 0 || k_failed()) { printf("  ECHEC  demande %ld (%s %08lx) : demontage %08lx\n", at, where, first_error, st); return 1; }
            MemoryFails = 0;
            if (!k_mount() || k_read(keep[0], keep[1], 0, back, 60000, &size, &got) < 0 || got != 60000 || memcmp(back, data, 60000)) { printf("  ECHEC  demande %ld (%s %08lx) : changement perdu au demontage\n", at, where, first_error); return 1; }
            k_trim_freed(Grouped != 2); if (k_start() < 0) return 1;
        }
        MemoryFails = 0;
        if (Grouped == 1 && tries % 3 == 0) { work(at + 1); if (k_failed()) { printf("  ECHEC  demande %ld : apres\n", at); return 1; } }
        tries++; refused += first_error < 0;
        if (k_failed() || Damage) { printf("  ECHEC  demande %ld (%s %08lx) : %s\n", at, where, first_error, k_failed() ? "le volume refuse toute ecriture" : "fausse corruption"); if (++bad > 15) return 1; Damage = 0; if (!k_mount() || k_start() < 0) return 1; }
        if (!clean(at + 1)) { printf("  ECHEC  demande %ld (%s %08lx) : nettoyage\n", at, where, first_error); return 1; }
        if (k_free() != free) { printf("  ECHEC  demande %ld (%s %08lx) : %ld blocs perdus\n", at, where, first_error, (long) free - (long) k_free()); free = k_free(); if (++bad > 15) return 1; }
        if (i) break;
    }
    if (k_stop() < 0 || !k_mount() || !check_tree("a la fin")) return 1;
    if (k_read(keep[0], keep[1], 0, back, 60000, &size, &got) < 0 || got != 60000 || memcmp(back, data, 60000)) { printf("  ECHEC  contenu garde\n"); return 1; }
    sprintf(out, "%s.1", argv[4]); f = fopen(out, "wb"); fwrite(Memory, 1, MemorySize, f); fclose(f);
    printf("  blocs de %lu, groupe %d : %lu manques de memoire, %lu operations refusees\n", BlockSize, Grouped, tries, refused);
    return bad || Damage;
}
