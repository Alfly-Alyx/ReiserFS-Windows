/*
 * Une carte remplacee pendant que des ecritures attendent : rien ne doit arriver sur la nouvelle, qu'elle porte un autre
 * volume, un autre systeme, ou une copie du meme a un etat d'avant. La meme carte remise : tout continue.
 * Usage : remplace.exe IMAGE TIRAGE TOURS SORTIE
 */
#define main host_main
#include "host.c"
#undef main
extern long MediaCount, Awake;
static unsigned char Content[60000];
static int bad(const char *what, unsigned long turn, long st) { printf("  ECHEC  tour %lu : %s %08lx\n", turn, what, st); return 1; }
/* Cree, ecrit, et laisse selon le tirage : dans le groupe, dans le journal, ou a sa place */
static long work(unsigned long n, unsigned long count)
{
    unsigned long root[2] = { 1, 2 }, key[2], i; long st = 0; char name[40];
    for (i = 0; i < count && st >= 0; i++) {
        sprintf(name, "carte %lu %lu", n, i);
        if ((st = k_create(root, name, 0, 1, key)) >= 0) st = k_write(key[0], key[1], 0, Content + i, 1 + next_random() % 50000, 1);
        if (st >= 0 && next_random() % 3 == 0) st = k_sync();
        if (st >= 0 && next_random() % 6 == 0) st = k_place();
    }
    return st;
}
int main(int argc, char **argv)
{
    unsigned long turn, turns = atoi(argv[3]), kinds[5] = { 0 }, i, size; unsigned char *first, *old, *other, *card;
    RandomState += atoi(argv[2]) * 7919; Grouped = getenv("RFSD_GROUPE") ? atoi(getenv("RFSD_GROUPE")) : 1; FewBlocks = 512;
    for (i = 0; i < sizeof(Content); i++) Content[i] = (unsigned char) next_random();
    if (!load_image(argv[1])) return 2;
    KeepLog = 0; Awake = 1; size = (unsigned long) MemorySize; first = malloc(size); old = malloc(size); other = malloc(size); card = malloc(size);
    if (!first || !old || !other || !card) return 2;
    memcpy(first, Memory, size);
    for (turn = 1; turn <= turns; turn++) {
        int kind = next_random() % 5, copied = next_random() % 6; long st; unsigned long before;
        memcpy(Memory, first, size); MediaCount = 0;
        if (!k_mount() || k_start() < 0 || work(turn, copied) < 0) return bad("depart", turn, 0);
        if (k_sync() < 0) return bad("depart, journal", turn, 0);
        memcpy(old, Memory, size);                              /* la copie est faite ici */
        if ((st = work(1000 + turn, 1 + next_random() % 6)) < 0) return bad("ecrire", turn, st);
        /* Une copie faite au moment exact du dernier journal ne se distingue pas : seuls des contenus y manquent */
        if (kind == 2 && (st = k_sync()) < 0) return bad("journal", turn, st);
        before = k_logged(); memcpy(card, Memory, size);
        if (kind == 0) { memset(other, 0xE5, size); }           /* vierge */
        else if (kind == 1) { memcpy(other, first, size); }     /* le meme volume, avant le montage */
        else if (kind == 2) { memcpy(other, old, size); if (!memcmp(other, card, size)) continue; }     /* une copie faite pendant le montage */
        else if (kind == 3) { memcpy(other, card, size); }      /* la meme carte, remise */
        else { memcpy(other, first, size); for (i = 0; i < 4096; i++) other[65536 + 1024 + i] ^= 1; }
        memcpy(Memory, other, size); MediaCount = -1;
        if (k_sync() >= 0 && work(2000 + turn, 1) >= 0 && k_sync() >= 0) return bad("ecrit sans carte", turn, 0);
        if (memcmp(Memory, other, size)) return bad("ecrit sans carte", turn, 0);
        MediaCount = 1; kinds[kind]++;
        st = work(3000 + turn, 3); if (st >= 0) st = k_sync(); if (st >= 0) st = k_place();
        if (kind == 3) { if (st < 0 || !check_tree("meme carte") || k_stop() < 0 || !k_mount() || !check_tree("meme carte, remontee")) return bad("meme carte remise", turn, st); }
        else if (st >= 0 || memcmp(Memory, other, size)) { printf("  genre %d, %lu blocs dans le journal\n", kind, before); return bad("la nouvelle carte a change", turn, st); }
        k_stop(); if (kind != 3 && memcmp(Memory, other, size)) return bad("la nouvelle carte a change au demontage", turn, 0);
    }
    printf("  blocs de %lu, groupe %d : %lu cartes vierges, %lu d'avant le montage, %lu copies en route, %lu remises, %lu autres ; rien d'ecrit a tort\n", BlockSize, Grouped, kinds[0], kinds[1], kinds[2], kinds[3], kinds[4]);
    return 0;
}
