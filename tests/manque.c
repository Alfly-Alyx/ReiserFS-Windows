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
/*
 * Tirage 4 : toutes les demandes de memoire echouent a partir d'un moment, jusqu'au premier refus.  Un refus doit vouloir dire que rien
 * n'a ete fait, et la meme demande, renvoyee avec de la memoire, doit reussir.  Valider ne dit jamais « reussi » s'il reste quelque chose.
 */
static char before[4][2000], now[2000];
static void look(char *s, const unsigned long *dir)
{
    static const char *names[] = { "un", "deux", "essai un", "essai" }; unsigned long k[2], got, sum; unsigned __int64 size; int i, d, j; *s = 0;
    for (d = 0; d < 2; d++) for (i = 0; i < 4; i++) { const unsigned long *w = d ? dir : root; if (!w[0] || k_lookup(w, names[i], k) < 0) continue;
        got = 0; size = 0; sum = 0; if (k_type(k) == 8) { k_read(k[0], k[1], 0, back, 60000, &size, &got); for (j = 0; j < (int) got; j++) sum = sum * 31 + back[j]; }
        sprintf(s + strlen(s), "%d %s %lu %lu : %lu octets %08lx, %lu liens ; ", d, names[i], k[0], k[1], (unsigned long) size, sum, k_links(k)); }
}
static int wrong; static unsigned long again;
#define TRY(what, op) { long st; look(before[0], dir); MemoryFails = fails; st = (op); if (MemoryAsked >= fails) fails = 0; MemoryFails = 0; if (st < 0) { again++; look(now, dir); \
    if (strcmp(now, before[0]) && !wrong++) printf("  ECHEC  demande %ld, %s %08lx : refuse, mais\n    avant %s\n    apres %s\n", at, what, st, before[0], now); \
    if ((st = (op)) < 0) { printf("  ECHEC  demande %ld, %s : refuse encore %08lx\n", at, what, st); return 0; } } \
    else if (k_failed()) { printf("  ECHEC  demande %ld, %s\n", at, what); return 0; } }
static int retry(long at, unsigned long t)
{
    unsigned long dir[2] = { 0, 0 }, made[2], f[2], g[2]; long fails = MemoryAsked + at;
    TRY("dossier", k_create(root, "essai", 1, t, made)); k_lookup(root, "essai", dir);
    TRY("fichier", k_create(dir, "un", 0, t, f));
    TRY("ecrire", k_write(f[0], f[1], 0, data, 60000, t));
    TRY("ajouter", k_write(f[0], f[1], 60000, data, 300, t));
    TRY("raccourcir", k_resize(f, 20000, t));
    TRY("agrandir", k_resize(f, 30000, t));
    TRY("valider", k_sync());
    TRY("renommer", k_rename(dir, "un", root, "essai un", 0, t));
    TRY("fichier 2", k_create(dir, "deux", 0, t, g));
    TRY("ecrire 2", k_write(g[0], g[1], 0, data, 700, t));
    TRY("remplacer", k_rename(dir, "deux", root, "essai un", 1, t));
    TRY("mettre en place", k_place());
    TRY("supprimer", k_remove(root, "essai un", t));
    TRY("supprimer le dossier", k_remove(root, "essai", t));
    TRY("valider 2", k_sync());
    return fails ? 2 : 1;       /* 2 : rien n'a manque, c'est fini */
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
    if (atoi(argv[2]) == 4) {
        MemoryShort = 100000000;
        for (at = 1; ; at += step) {
            i = retry(at, at + 1); if (!i || k_failed() || Damage || wrong > 15) { printf("  ECHEC  demande %ld\n", at); return 1; }
            if (k_sync() < 0 || k_place() < 0) return 1;
            if (k_free() != free) { printf("  ECHEC  demande %ld : %ld blocs perdus\n", at, (long) free - (long) k_free()); return 1; }
            if (i == 2) break;
        }
        if (k_stop() < 0 || !k_mount() || !check_tree("a la fin")) return 1;
        if (k_read(keep[0], keep[1], 0, back, 60000, &size, &got) < 0 || got != 60000 || memcmp(back, data, 60000)) { printf("  ECHEC  contenu garde\n"); return 1; }
        sprintf(out, "%s.1", argv[4]); f = fopen(out, "wb"); fwrite(Memory, 1, MemorySize, f); fclose(f);
        printf("  blocs de %lu, groupe %d : refus puis reprise, %ld moments, %lu refus, %d pas entiers\n", BlockSize, Grouped, at, again, wrong);
        return wrong != 0;
    }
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
