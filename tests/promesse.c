/*
 * Ecritures acceptees par le cache, puis un volume que des noms remplissent jusqu'au refus : tout ce qui a ete accepte doit
 * arriver sur le disque. Le vrai code du driver decide ce que le cache peut accepter (promesse-noyau.c).
 * Usage : promesse.exe IMAGE TIRAGE TOURS SORTIE
 */
#define main host_main
#include "host.c"
#undef main
void p_map(int, unsigned long, void *, unsigned long), p_start(void), p_lazy(int), p_close(int), p_room(void); int p_open(const unsigned long *), p_ahead(int);
long p_write(int, unsigned long, void *, unsigned long), p_flush(int); unsigned long p_size(int), p_promised(void);
extern int RefuseContents; extern unsigned long ContentsRefused; int k_failed(void); extern unsigned __int64 SimClock; extern unsigned long Lost, Promises; extern long MemoryAsked, MemoryFails, MemoryShort; extern int Forgets;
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
/* Fichier creux, un bloc par page de 4 Kio, ecrit par le cache ou par une projection, sur un volume qui n'a que la place de ces blocs */
static int sparse(unsigned long t, int mapped)
{
    enum { PAGES = 300 }; static unsigned char want[PAGES * 4096 + 3]; unsigned long root[2] = { 1, 2 }, key[2], full[2], i, n, got, before, at; unsigned __int64 size = 0; int s; long st; char name[40];
    sprintf(name, "creux %lu %d", t, mapped); if (k_create(root, name, 0, t, key) < 0 || k_resize(key, sizeof(want), t) < 0) return bad("creux", 0);
    sprintf(name, "autour %lu %d", t, mapped); if (k_create(root, name, 0, t, full) < 0) return bad("creux", 1);
    memset(want, 0, sizeof(want)); if ((s = p_open(key)) < 0) return bad("creux, ouvrir", 0);
    /* Un premier bloc par morceau d'arbre, pour que l'arbre soit deja la */
    for (i = 0; i < PAGES; i += 20) { memset(buffer, 1 + i % 200, BlockSize); memcpy(want + i * 4096, buffer, BlockSize); if (k_write(key[0], key[1], i * 4096, buffer, BlockSize, t) < 0) return bad("creux, debut", i); }
    p_close(s); s = p_open(key); k_sync(); before = k_free(); memset(buffer, 0xA5, PART);
    if (mapped) for (at = 0; k_free() > PAGES + 40; at += n) { n = (unsigned long) min((unsigned long long) PART, (k_free() - PAGES - 40ull) * BlockSize); if ((st = k_write(full[0], full[1], at, buffer, n, t)) < 0) return bad("creux, remplir", st); }
    k_sync();
    for (i = 0; i < PAGES; i++) if (i % 20) {
        unsigned long in = BlockSize * (next_random() % (4096 / BlockSize ? 4096 / BlockSize : 1)); at = i * 4096 + in; n = BlockSize; if (n > 4096) n = 4096; memset(buffer, 1 + i % 200, n);
        if (mapped) p_map(s, at, buffer, n); else if ((st = p_write(s, at, buffer, n)) < 0) return bad("creux, ecrire", st);
        memcpy(want + at, buffer, n);
    }
    /* La projection part de ce que le disque avait */
    if (mapped) for (i = 0; i < PAGES; i += 20) p_map(s, i * 4096, want + i * 4096, 4096);
    if ((st = p_flush(s)) < 0 || Lost) return bad(mapped ? "PROJECTION PERDUE" : "CREUX PERDU", st);
    p_close(s); k_sync();
    for (at = 0; at < sizeof(want); at += PART) { got = 0; if (k_read(key[0], key[1], at, back, PART, &size, &got) < 0 || size != sizeof(want) || memcmp(back, want + at, got)) { for (i = 0; i < got && back[i] == want[at + i]; i++) ; printf("  projection %d : %lu octets sur %lu, octet %lu : %d au lieu de %d\n", mapped, got, (unsigned long) size, at + i, back[i], want[at + i]); return bad("creux, relecture", at); } }
    return check_tree("creux") && k_resize(full, 0, t) >= 0 && k_sync() >= 0;
}
/* La memoire manque pendant que le cache ecrit : courte, rien n'est perdu ; longue, le vidage suivant le dit, une fois */
static int starved(unsigned long t)
{
    unsigned long root[2] = { 1, 2 }, key[2], i, again = 0, hit = 0, starve = 0, refused = 0, asked = 0; long st; char name[40];
    sprintf(name, "faim %lu", t); if (k_create(root, name, 0, t, key) < 0) return bad("faim", 0);
    F[0].key[0] = key[0]; F[0].key[1] = key[1]; F[0].size = 0; F[0].seed = next_random(); if ((F[0].slot = p_open(key)) < 0) return bad("faim, ouvrir", 0);
    Forgets = 1;
    for (i = 0; i < 300; i++) {
        if (!append(0, 1 + next_random() % 60000)) return 0;
        MemoryFails = MemoryAsked + 1 + next_random() % 40; MemoryShort = 1 + next_random() % 60;
        if (next_random() % 3) p_lazy(F[0].slot); else if ((st = p_flush(F[0].slot)) < 0) return bad("FAIM COURTE REFUSEE", st);
        again += MemoryAsked >= MemoryFails; MemoryFails = 0;
        if (Lost) return bad("PAGE OUBLIEE", i);
    }
    if (p_flush(F[0].slot) < 0) return bad("faim, vidage", 0);
    k_sync(); if (!same(0) || !check_tree("faim")) return 0;
    /* Une lecture sans memoire est refusee ou juste, jamais fausse */
    for (i = 1; i < 400; i++) {
        unsigned long at = next_random() % F[0].size, n = 1 + next_random() % 30000, got = 0, k; unsigned __int64 size;
        MemoryFails = MemoryAsked + 1 + i % 25; MemoryShort = i % 2 ? 1 : 100000000; st = k_read(key[0], key[1], at, back, n, &size, &got); starve += MemoryAsked >= MemoryFails; MemoryFails = 0;
        if (st < 0) { refused++; continue; }
        if (got != min(n, F[0].size - at)) return bad("LECTURE COURTE DITE REUSSIE", got);
        for (k = 0; k < got; k++) if (back[k] != byte_of(F[0].seed, at + k)) return bad("LECTURE FAUSSE", at + k);
    }
    printf("  lectures sans memoire : %lu, dont %lu refusees, aucune fausse\n", starve, refused);
    for (i = 0; i < 20; i++) {
        if (!append(0, 1 + next_random() % 60000)) return 0;
        MemoryFails = MemoryAsked + 1; MemoryShort = 100000000; p_lazy(F[0].slot); MemoryFails = 0;
        if (Lost) { hit++; Lost = 0; if (p_flush(F[0].slot) >= 0) return bad("PERTE CACHEE", i); if ((st = p_flush(F[0].slot)) < 0) return bad("perte dite deux fois", st); }
    }
    /* Redemandee par Windows et ecrite : rien n'est perdu, rien n'est dit.  Oubliee, relue, recrite en partie : perdue */
    for (i = 0; i < 40; i++) {
        unsigned long k;
        Forgets = i % 2 ? 1 : 2;
        for (k = 0; k < 1 + i % 7; k++) {
            if (!append(0, 1 + next_random() % 60000)) return 0;
            MemoryFails = MemoryAsked + 1 + next_random() % 10; MemoryShort = 100000000; p_lazy(F[0].slot); MemoryFails = 0;
        }
        if (!Lost) continue;
        Lost = 0; asked++;
        if (i % 2) { p_reread(F[0].slot); if (p_flush(F[0].slot) >= 0) return bad("PAGE OUBLIEE PUIS RECRITE, NON DITE", i); }
        else { if (i % 4) p_lazy(F[0].slot); if ((st = p_flush(F[0].slot)) < 0) return bad("perte dite a tort", st); }
        if ((st = p_flush(F[0].slot)) < 0) return bad("perte dite deux fois", st);
    }
    if (asked < 10) return bad("faim jamais rencontree", asked);
    if (again < 50 || hit < 10) return bad("faim jamais rencontree", again);
    Forgets = 0; p_close(F[0].slot); printf("  faim : %lu manques courts sans perte, %lu longs, tous dits\n", again, hit);
    return check_tree("faim longue") && k_resize(key, 0, t) >= 0 && k_sync() >= 0;
}
/* Le disque refuse le contenu des fichiers un moment, puis l'accepte : rien n'est perdu, et le journal ne s'arrete pas */
static int refusing(unsigned long t)
{
    unsigned long root[2] = { 1, 2 }, i, k, told = 0, forgot = 0, before = ContentsRefused; char name[40];
    for (i = 0; i < 40; i++) {
        sprintf(name, "refus %lu %lu", t, i); if (k_create(root, name, 0, t, F[i].key) < 0) return bad("refus, creer", i);
        F[i].size = 0; F[i].seed = next_random(); if ((F[i].slot = p_open(F[i].key)) < 0) return bad("refus, ouvrir", i);
    }
    if (k_sync() < 0) return bad("refus, depart", 0);
    /* La page refusee par le disque est oubliee, et le vidage dit que tout va bien : le fichier doit le dire, une fois */
    for (k = 0, Lost = 0; k < 10; k++) {
        Forgets = 1; if (!append(1, 200000)) return 0; p_lazy(F[1].slot); RefuseContents = 1; p_flush(F[1].slot); if (!append(1, 200000)) return 0; p_lazy(F[1].slot); RefuseContents = 0;
        if (Lost) { forgot++; Lost = 0; if (p_flush(F[1].slot) >= 0 && p_flush(F[1].slot) >= 0) return bad("REFUS DU DISQUE CACHE", k); }
        Lost = 0; p_flush(F[1].slot); if (p_flush(F[1].slot) < 0) return bad("refus, reste", k);
        if (k_resize(F[1].key, 0, t) < 0) return bad("refus, vider", k);
        F[1].size = 0; p_close(F[1].slot); if ((F[1].slot = p_open(F[1].key)) < 0) return bad("refus, rouvrir", k);
    }
    if (!forgot) return bad("page jamais oubliee", 0);
    Forgets = 2;
    for (k = 0; k < 30; k++) {
        for (i = 0; i < 40; i++) if (next_random() % 3 == 0) { if (!append(i, 1 + next_random() % (i % 4 ? 9000 : 300000))) return 0; if (next_random() % 2) p_lazy(F[i].slot); }
        RefuseContents = 1;
        for (i = 0; i < 40; i++) if (next_random() % 2) { if (p_flush(F[i].slot) < 0) told++; } else p_lazy(F[i].slot);
        if (k_sync() < 0) told++;
        if (k_failed()) return bad("LE JOURNAL S'EST ARRETE", k);
        RefuseContents = 0; if (next_random() % 2) continue;
        for (i = 0; i < 40; i++) { p_flush(F[i].slot); if (p_flush(F[i].slot) < 0) return bad("REFUSE ENCORE", i); }
        if (k_sync() < 0) return bad("refus, valider", 0);
        for (i = 0; i < 40; i++) if (!same(i)) return 0;
    }
    for (i = 0; i < 40; i++) { p_flush(F[i].slot); if (p_flush(F[i].slot) < 0) return bad("REFUSE ENCORE", i); p_close(F[i].slot); }
    Forgets = 0; Lost = 0; if (k_stop() < 0 || !k_mount()) return bad("refus, remonter", 0);
    for (i = 0; i < 40; i++) if (!same(i)) return 0;
    if (k_start() < 0) return bad("refus, redemarrer", 0);
    for (i = 0; i < 40; i++) if (!same(i) || k_resize(F[i].key, 0, t) < 0) return bad("refus, apres", i);
    if (ContentsRefused - before < 50 || !told) return bad("refus jamais rencontre", told);
    printf("  contenu refuse %lu fois puis accepte, %lu fois dit, rien de perdu\n", ContentsRefused - before, told);
    if (!check_tree("refus") || k_sync() < 0) return 0;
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
        if (!refusing(t) || !starved(t) || !sparse(t, 0) || !sparse(t, 1)) return 1;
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
    /* Un refus qui dure : le journal s'arrete, comme avant */
    if (k_create(root, "sans fin", 0, t, F[0].key) < 0 || (F[0].slot = p_open(F[0].key)) < 0) return bad("sans fin", 0), 1;
    F[0].size = 0; for (i = 0; i < 40 && !k_failed(); i++) { if (!append(0, 5000)) return 1; RefuseContents = 1; p_flush(F[0].slot); if (k_sync() >= 0 && i > 2) return bad("sans fin, dit reussi", i), 1; if (i == 5 && k_failed()) return bad("arrete trop tot", 0), 1; SimClock += 20000000; }
    if (!k_failed() || i < 25) return bad("le journal continue sans fin", i), 1;
    printf("  blocs de %lu : %lu tours, %lu ecritures en cache, jusqu'a %lu blocs promis, %lu noms avant le refus ; rien de perdu\n", BlockSize, refused, Promises, most, names);
    return Damage ? 1 : 0;
}
