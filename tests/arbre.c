/*
 * Creer, agrandir, raccourcir, renommer et supprimer, au hasard, puis couper a tout moment.
 * Inclus par host.c.
 *
 * Avec RFSD_GROUPE, les operations sont validees par groupes, a des moments choisis au hasard :
 * le volume doit alors etre dans l'etat d'apres l'une des operations faites depuis la derniere
 * validation. Le contenu d'un fichier change depuis peut etre en avance sur cet etat.
 *
 * Un modele en memoire dit ce que le volume doit contenir apres chaque operation. Apres une
 * coupure, le volume doit etre exactement dans l'etat d'avant ou d'apres l'operation coupee.
 *
 * Deux noms d'un meme fichier sont deux noeuds avec la meme cle et les memes donnees. Un lien
 * symbolique contient le chemin d'un autre noeud : rien de ce qu'on lui fait ne doit toucher ce noeud.
 */

unsigned long k_free(void);
void k_rewind(void);
long k_optimize(unsigned long);
long k_resize_volume(unsigned long);
unsigned long k_smallest(void);
void k_next(unsigned long);
int k_moving(unsigned long *, unsigned long *);
int k_resizing(void);
long k_resize_step(unsigned long);
unsigned long k_total_blocks(void);
void k_fve(int, unsigned long, unsigned long);
int k_fve_owned(void);
unsigned __int64 k_total(int);
void k_trim_freed(int);
long k_trim(void);
void k_trims(int);
void k_pause(void);
int k_failed(void);
unsigned long k_reserved(void);
extern unsigned long LateTrims, ShortTrims;
unsigned long k_links(const unsigned long *);
long k_lookup(const unsigned long *, const char *, unsigned long *);
long k_create(const unsigned long *, const char *, int, unsigned long, unsigned long *);
long k_symlink(const unsigned long *, const char *, const char *, unsigned long, unsigned long *);
long k_hardlink(const unsigned long *, const unsigned long *, const char *, int, unsigned long);
unsigned long k_type(const unsigned long *);
long k_remove(const unsigned long *, const char *, unsigned long);
long k_rename(const unsigned long *, const char *, const unsigned long *, const char *, int, unsigned long);
long k_resize(const unsigned long *, unsigned __int64, unsigned long);

#define NOT_FOUND       ((long) 0xC0000034)
#define COLLISION       ((long) 0xC0000035)
#define NOT_EMPTY       ((long) 0xC0000101)
#define BAD_PARAMETER   ((long) 0xC000000D)
#define IS_DIRECTORY    ((long) 0xC00000BA)

enum { NODES = 160, OPS = 500, TREE_CUTS = 2500, ADOPTED = 25, FILE_MAX = 300000, NAME = 256 };

typedef struct {
    char alive, is_dir, is_link, fixed; /* fixed : deja dans l'image, reste en place */
    int parent;
    char name[NAME];
    unsigned long key[2], size;
    unsigned char *data;            /* jamais modifie : chaque etat garde le sien */
} NODE;

typedef struct { int file; unsigned long offset, length; const char *what; } OP;

static NODE Model[NODES];
static NODE (*States)[NODES];
static OP Ops[OPS + 2];
static int SameFile;
static int Synced[OPS + 2];             /* derniere operation validee quand celle-ci commence */
static int NewestStep;                  /* controle d'un groupe coupe : operations faites */
static int ModelStep;                   /* et etat compare */

/* --- Controle de l'arbre et des tables de blocs ----------------------------------- */

typedef struct { unsigned long dir, obj; unsigned __int64 offset; unsigned long type; } KEY;

static unsigned char *Used;
static unsigned long BlockSize, Blocks, TreeBlocks;
static const char *TreeError;
static unsigned long TreeErrorBlock;

#define U16(p) (*(const unsigned short *) (p))
#define U32(p) (*(const unsigned long *) (p))
#define U64(p) (*(const unsigned __int64 *) (p))

static const unsigned char *block_at(unsigned long b)
{
    const unsigned char *changed = k_changed(b);
    return changed ? changed : Memory + (unsigned __int64) k_map(b) * BlockSize;
}

static int tree_error(unsigned long block, const char *what)
{
    if (!TreeError) { TreeError = what; TreeErrorBlock = block; }
    return 0;
}

static KEY read_key(const unsigned char *p)
{
    KEY k;
    unsigned long type = (unsigned long) (U64(p + 8) >> 60);
    k.dir = U32(p);
    k.obj = U32(p + 4);
    if (type >= 1 && type <= 3) {
        k.offset = U64(p + 8) & 0x0FFFFFFFFFFFFFFFULL;
        k.type = type;
    } else {
        k.offset = U32(p + 8);
        k.type = U32(p + 12) == 0 ? 0 : U32(p + 12) == 0xFFFFFFFE ? 1 : U32(p + 12) == 0xFFFFFFFF ? 2 : U32(p + 12) == 500 ? 3 : 15;
    }
    return k;
}

static int compare_keys(const KEY *a, const KEY *b)
{
    if (a->dir != b->dir) return a->dir < b->dir ? -1 : 1;
    if (a->obj != b->obj) return a->obj < b->obj ? -1 : 1;
    if (a->offset != b->offset) return a->offset < b->offset ? -1 : 1;
    return a->type == b->type ? 0 : a->type < b->type ? -1 : 1;
}

static int use_block(unsigned long b)
{
    if (b >= Blocks || (Used[b / 8] >> (b % 8) & 1)) return 0;
    Used[b / 8] |= 1 << (b % 8);
    return 1;
}

/* left : cle exacte du premier element ; right : cle que tout doit preceder */
static int walk(unsigned long b, unsigned long level, const KEY *left, const KEY *right, unsigned long size)
{
    const unsigned char *p;
    unsigned long n, i, j, used;
    KEY k, before, next;

    if (!use_block(b)) return tree_error(b, "bloc utilise deux fois");
    TreeBlocks++;
    p = block_at(b);
    n = U16(p + 2);
    used = BlockSize - 24 - U16(p + 4);
    if (U16(p) != level) return tree_error(b, "niveau");
    if (size && used != size) return tree_error(b, "taille notee dans le parent");

    if (level > 1) {
        if (n < 1) return tree_error(b, "noeud avec un seul enfant");
        if (used != n * 16 + (n + 1) * 8) return tree_error(b, "place libre du noeud");
        for (i = 0; i <= n; i++) {
            const unsigned char *ref = p + 24 + n * 16 + i * 8;
            if (i > 0) k = read_key(p + 24 + (i - 1) * 16);
            if (i < n) next = read_key(p + 24 + i * 16);
            if (i > 0 && i < n && compare_keys(&k, &next) >= 0) return tree_error(b, "ordre des cles");
            if (!walk(U32(ref), level - 1, i > 0 ? &k : left, i < n ? &next : right, U16(ref + 4))) return 0;
        }
        return 1;
    }

    if (n < 1) return tree_error(b, "feuille vide");
    for (j = 0, i = 0; i < n; i++) {
        const unsigned char *h = p + 24 + i * 24, *body;
        unsigned long len = U16(h + 18), location = U16(h + 20);
        k = read_key(h);
        if (location + len != (i ? U16(h - 24 + 20) : BlockSize)) return tree_error(b, "place d'un element");
        body = p + location;
        j += 24 + len;
        if (i == 0 && left && compare_keys(&k, left)) return tree_error(b, "cle de gauche");
        if (i == n - 1 && right && compare_keys(&k, right) >= 0) return tree_error(b, "cle de droite");
        if (i > 0) {
            if (compare_keys(&before, &k) >= 0) return tree_error(b, "ordre des elements");
            if (before.dir == k.dir && before.obj == k.obj && before.type == k.type) return tree_error(b, "elements a reunir");
        }
        before = k;
        if (k.type == 1) {
            unsigned long u;
            for (u = 0; u < len / 4; u++)
                if (U32(body + u * 4) && !use_block(U32(body + u * 4))) return tree_error(b, "bloc de donnees utilise deux fois");
        }
        if (k.type == 3) {
            unsigned long u, count = U16(h + 16), end = len, last = 0;
            if (!count || U32(body) != k.offset) return tree_error(b, "cle du dossier");
            for (u = 0; u < count; u++) {
                unsigned long at = U16(body + u * 16 + 12);
                if (at >= end || U32(body + u * 16) <= last) return tree_error(b, "entrees du dossier");
                last = U32(body + u * 16);
                end = at;
            }
            if (end != count * 16) return tree_error(b, "noms du dossier");
        }
    }
    return j == used || tree_error(b, "place libre de la feuille");
}

/* Tout l'arbre, puis les blocs utilises compares aux tables et au compte du super bloc. */
static int check_tree(const char *when)
{
    const unsigned char *sb;
    unsigned long i, b, bits, freed = 0, journal;

    BlockSize = U16(Memory + 65536 + 44);
    sb = block_at(65536 / BlockSize) + 65536 % BlockSize;
    Blocks = U32(sb);
    bits = BlockSize * 8;
    if (!Used) Used = malloc(1 << 20);
    memset(Used, 0, Blocks / 8 + 1);
    TreeError = NULL;
    TreeBlocks = 0;
    for (b = 0; b <= 65536 / BlockSize; b++) use_block(b);
    use_block(65536 / BlockSize + 1);
    for (b = bits; b < Blocks; b += bits) use_block(b);
    journal = U32(sb + 12);
    for (i = 0; i <= U32(sb + 20); i++) use_block(journal + i);

    if (walk(U32(sb + 8), U16(sb + 68) - 1, NULL, NULL, 0)) {
        for (b = 0; b < Blocks; b++) {
            const unsigned char *map = block_at(b < bits ? 65536 / BlockSize + 1 : b - b % bits);
            int used = map[b % bits / 8] >> (b % 8) & 1;
            if (!used) freed++;
            if (used != (Used[b / 8] >> (b % 8) & 1)) { tree_error(b, used ? "bloc perdu" : "bloc utilise mais libre"); break; }
        }
        if (!TreeError && freed != U32(sb + 4)) tree_error(freed, "compte des blocs libres");
    }
    if (TreeError) printf("  ECHEC  %s : %s (bloc %lu)\n", when, TreeError, TreeErrorBlock);
    return !TreeError;
}

/* --- Modele ------------------------------------------------------------------------ */

static char Why[400];

static int find_node(const NODE *m, int parent, const char *name)
{
    int i;
    for (i = 1; i < NODES; i++)
        if (m[i].alive && m[i].parent == parent && !strcmp(m[i].name, name)) return i;
    return 0;
}

static int is_same(const NODE *a, const NODE *b)
{
    return a->key[0] == b->key[0] && a->key[1] == b->key[1];
}

static int check_content(const NODE *n, const OP *torn, const NODE *after)
{
    static unsigned char *buffer;
    unsigned __int64 size = 0;
    unsigned long got = 0, k;
    long status;
    if (!buffer) buffer = malloc(FILE_MAX * 2);
    status = k_read(n->key[0], n->key[1], 0, buffer, n->size ? n->size : 1, &size, &got);
    if (size != n->size || (n->size && (status < 0 || got != n->size))) {
        snprintf(Why, sizeof(Why), "%s : taille %lu au lieu de %lu, statut %08lx", n->name, (unsigned long) size, n->size, status);
        return 0;
    }
    if (n->size && memcmp(buffer, n->data, n->size) && NewestStep > ModelStep) {
        /* Chaque octet vient de cet etat ou d'une ecriture plus recente du meme fichier */
        static unsigned char *right;
        int s, i;
        unsigned long whole = n->size;
        if (!right) right = malloc(FILE_MAX * 2);
        for (k = 0; k < n->size; k++) right[k] = buffer[k] == n->data[k];
        for (s = ModelStep + 1; s <= NewestStep; s++) {
            const unsigned char *data = n->data;
            unsigned long size = 0;
            for (i = 1; i < NODES; i++)
                if (States[s][i].alive && !States[s][i].is_dir && is_same(&States[s][i], n)) { data = States[s][i].data; size = States[s][i].size; }
            if (data == n->data) continue;
            /* Raccourci, puis rallonge ou reecrit plus loin : rien de cela avant que la coupe soit validee */
            if (size < whole) whole = size;
            for (k = 0; k < whole; k++) if (buffer[k] == data[k]) right[k] = 1;
        }
        for (k = 0; k < n->size; k++) if (!right[k]) {
            snprintf(Why, sizeof(Why), "%s : contenu faux a l'octet %lu", n->name, k);
            return 0;
        }
    } else if (n->size && memcmp(buffer, n->data, n->size)) {
        for (k = 0; k < n->size; k++)
            if (buffer[k] != n->data[k] &&
                !(torn && k >= torn->offset && k < torn->offset + torn->length && k < after->size && buffer[k] == after->data[k])) {
                snprintf(Why, sizeof(Why), "%s : contenu faux a l'octet %lu", n->name, k);
                return 0;
            }
    }
    return 1;
}

/* Le volume est-il exactement `m` ? `other` : l'autre etat possible, dont les noms doivent
 * manquer.  `torn` : l'ecriture `op` peut etre faite en partie. */
static int is_model(const NODE *m, const NODE *other, const OP *op, int torn, int all)
{
    unsigned long key[2];
    long status;
    int i, target = op->file;
    for (i = 1; i < NODES; i++) {
        const NODE *n = &m[i];
        if (n->alive) {
            status = k_lookup(m[n->parent].key, n->name, key);
            if (status < 0 || key[0] != n->key[0] || key[1] != n->key[1]) {
                snprintf(Why, sizeof(Why), "%s : introuvable, statut %08lx", n->name, status);
                return 0;
            }
            if (!n->fixed) {
                unsigned long links = n->is_dir ? 2 : 1;
                int j;
                for (j = 1; j < NODES; j++) if (m[j].alive && j != i && (n->is_dir ? m[j].is_dir && m[j].parent == i : is_same(&m[j], n))) links++;
                if (k_type(key) != (n->is_dir ? 0x4000u : n->is_link ? 0xA000u : 0x8000u)) {
                    snprintf(Why, sizeof(Why), "%s : type %lx", n->name, k_type(key));
                    return 0;
                }
                if (k_links(key) != links) {
                    snprintf(Why, sizeof(Why), "%s : %lu liens au lieu de %lu", n->name, k_links(key), links);
                    return 0;
                }
            }
            if (!n->is_dir) {
                int written = target > 0 && is_same(n, &m[target]);
                if ((all || i == target || written || next_random() % 16 == 0) &&
                    !check_content(n, written && torn ? op : NULL, &other[i])) return 0;
            }
        }
        n = &other[i];
        if (n->alive && m[n->parent].alive && m[n->parent].key[1] == other[n->parent].key[1] && !find_node(m, n->parent, n->name)) {
            status = k_lookup(m[n->parent].key, n->name, key);
            if (status != NOT_FOUND) {
                snprintf(Why, sizeof(Why), "%s : ne devrait plus exister, statut %08lx", n->name, status);
                return 0;
            }
        }
    }
    return 1;
}

/* Des noms de toutes tailles. "bn" et "cc" donnent le meme r5 : un nom sur trois a des jumeaux. */
static void make_name(char *name)
{
    unsigned long i, len;
    if (next_random() % 3 == 0) {
        strcpy(name, "jumeau");
        for (i = 0; i < 5; i++) strcat(name, next_random() % 2 ? "bn" : "cc");
        return;
    }
    len = next_random() % 5 == 0 ? 100 + next_random() % 156 : 1 + next_random() % 40;
    for (i = 0; i < len; i++) name[i] = "abcdefghijklmnopqrstuvwxyzABCDEF0123456789._- \xC3\xA9"[next_random() % 48];
    name[len] = 0;
    if (name[0] == '.') name[0] = 'x';
}

static int pick(int is_dir, int movable)
{
    int tries, i;
    for (tries = 0; tries < 2000; tries++) {
        i = (int) (next_random() % NODES);
        if (Model[i].alive && Model[i].is_dir == is_dir && !(movable && Model[i].fixed)) return i;
    }
    return is_dir ? 0 : -1;
}

/* Un fichier ordinaire, qui peut etre ecrit */
static int pick_file(void)
{
    int tries, i;
    for (tries = 0; tries < 100; tries++) if ((i = pick(0, 0)) >= 0 && !Model[i].is_link) return i;
    return -1;
}

/* Toutes les entrees du fichier changent ensemble */
static void set_data(const NODE *file, unsigned long size, unsigned char *data)
{
    NODE same = *file;
    int i;
    for (i = 1; i < NODES; i++) if (Model[i].alive && !Model[i].is_dir && is_same(&Model[i], &same)) { Model[i].size = size; Model[i].data = data; }
}

static int free_node(void)
{
    int i;
    for (i = 1; i < NODES && Model[i].alive; i++);
    return i < NODES ? i : 0;
}

static int is_inside(int node, int dir)
{
    for (; node; node = Model[node].parent) if (node == dir) return 1;
    return dir == 0;
}

/* Une operation au hasard, sur le volume et sur le modele. `limit` : taille des ecritures. */
static int random_op(int step, unsigned long limit)
{
    OP *op = &Ops[step <= OPS ? step : 0];
    unsigned long time = FIRST_TIME + step, what = next_random() % 100, i;
    char name[NAME];
    long status, expected = 0;
    int node, dir, target;

    memset(op, 0, sizeof(*op));
    make_name(name);
    if (next_random() % 2) k_rewind();
    if (step <= 5) what = 65;           /* d'abord des fichiers qui ont leur fin dans l'arbre */

    if (step > 5 && next_random() % 6 == 0) {           /* quelques etapes d'optimisation : rien ne doit changer */
        op->what = "optimisation";
        node = 0;
        for (i = 1 + next_random() % 6; i > 0; i--) {
            status = k_optimize(0);
            if (status > 0) status = k_optimize(2);
            if (status < 0) break;
        }
        if (status > 0) status = 0;
        if (status == 0 && next_random() % 4 == 0) status = k_trim();
    } else if (what < 25 && next_random() % 3 == 0) {   /* lien physique, vers un fichier ou un lien symbolique */
        int replace = next_random() % 2;
        op->what = "lien physique";
        i = next_random() % 20 == 0 ? pick(1, 1) : pick(0, 0);
        node = free_node();
        if ((int) i <= 0 || !node) return 1;
        dir = pick(1, 0);
        if (next_random() % 4 == 0) {
            target = pick(0, 1);
            if (target > 0) { dir = Model[target].parent; strcpy(name, Model[target].name); }
        }
        target = find_node(Model, dir, name);
        if (Model[i].is_dir) expected = IS_DIRECTORY;
        else if (target && (!replace || Model[target].is_dir)) expected = COLLISION;
        status = k_hardlink(Model[i].key, Model[dir].key, name, replace, time);
        if (!expected && status >= 0 && !(target && is_same(&Model[target], &Model[i]))) {
            if (target) Model[target].alive = 0;
            Model[node] = Model[i];
            Model[node].fixed = 0;
            Model[node].parent = dir;
            strcpy(Model[node].name, name);
        }
    } else if (what < 25 && next_random() % 3 == 0) {   /* lien symbolique, casse ou non */
        static char path[4096];
        op->what = "lien symbolique";
        dir = pick(1, 0);
        node = free_node();
        if (!node) return 1;
        i = next_random() % NODES;
        snprintf(path, sizeof(path), "%s%s", next_random() % 2 ? "/" : "../", Model[i].name[0] ? Model[i].name : ".");
        if (next_random() % 5 == 0) {
            unsigned long length = 1 + next_random() % 3976;
            memset(path, 'l', length);
            path[length] = 0;
        }
        if (find_node(Model, dir, name)) expected = COLLISION;
        status = k_symlink(Model[dir].key, name, path, time, Model[node].key);
        if (status >= 0 && !expected) {
            Model[node].alive = Model[node].is_link = 1;
            Model[node].is_dir = Model[node].fixed = 0;
            Model[node].parent = dir;
            Model[node].size = (unsigned long) strlen(path);
            Model[node].data = (unsigned char *) _strdup(path);
            strcpy(Model[node].name, name);
        }
    } else if (what < 25) {                             /* creer */
        int is_dir = next_random() % 4 == 0;
        op->what = is_dir ? "nouveau dossier" : "nouveau fichier";
        dir = pick(1, 0);
        node = free_node();
        if (!node) return 1;
        if (find_node(Model, dir, name)) expected = COLLISION;
        status = k_create(Model[dir].key, name, is_dir, time, Model[node].key);
        if (status >= 0 && !expected) {
            Model[node].alive = 1;
            Model[node].is_dir = (char) is_dir;
            Model[node].is_link = Model[node].fixed = 0;
            Model[node].parent = dir;
            Model[node].size = 0;
            Model[node].data = NULL;
            strcpy(Model[node].name, name);
        }
    } else if (what < 60) {                             /* ecrire : dedans, a la suite, ou plus loin */
        unsigned long offset, length, size;
        unsigned char *data;
        NODE *n;
        op->what = "ecriture";
        node = pick_file();
        if (node < 0) return 1;
        n = &Model[node];
        offset = next_random() % 3 == 0 ? n->size : next_random() % (n->size + (next_random() % 4 ? 1 : 60000));
        length = 1 + next_random() % (next_random() % 2 ? 500 : limit);
        if (offset + length > FILE_MAX) return 1;
        size = max(n->size, offset + length);
        data = calloc(1, size);
        if (!data) return 0;
        if (n->size) memcpy(data, n->data, n->size);
        for (i = 0; i < length; i++) data[offset + i] = (unsigned char) next_random();
        op->offset = offset;
        op->length = length;
        status = k_write(n->key[0], n->key[1], offset, data + offset, length, time);
        set_data(n, size, data);
    } else if (what < 70) {                             /* changer la taille */
        unsigned long size;
        unsigned char *data = NULL;
        NODE *n;
        op->what = "taille";
        node = pick_file();
        if (node < 0) return 1;
        n = &Model[node];
        size = step <= 5 || next_random() % 4 == 0 ? 0 : next_random() % (n->size + (next_random() % 3 ? 1 : 80000));
        if (size > FILE_MAX) return 1;
        if (size) {
            data = calloc(1, size);
            if (!data) return 0;
            if (n->size) memcpy(data, n->data, min(size, n->size));
        }
        status = k_resize(n->key, size, time);
        set_data(n, size, data);
    } else if (what < 85) {                             /* renommer, deplacer, remplacer */
        int replace = next_random() % 2;
        op->what = "renommage";
        node = pick(next_random() % 3 == 0, 1);
        if (node <= 0) return 1;
        dir = next_random() % 2 ? Model[node].parent : pick(1, 0);
        if (next_random() % 3 == 0) {
            i = pick(0, 1);
            if ((int) i > 0) { dir = Model[i].parent; strcpy(name, Model[i].name); }
        }
        if (next_random() % 4 == 0) {                   /* un nom a la place d'un autre nom du meme fichier */
            int one, two;
            for (one = 1; one < NODES; one++)
                for (two = 1; two < NODES; two++)
                    if (one != two && Model[one].alive && Model[two].alive && !Model[one].is_dir && is_same(&Model[one], &Model[two]) && next_random() % 3 == 0) {
                        node = one;
                        dir = Model[two].parent;
                        strcpy(name, Model[two].name);
                        op->what = "renommage sur le meme fichier";
                        one = two = NODES;
                    }
        }
        target = find_node(Model, dir, name);
        if (Model[node].is_dir && dir != Model[node].parent && is_inside(dir, node)) expected = BAD_PARAMETER;
        else if (target && target != node && (!replace || Model[node].is_dir || Model[target].is_dir)) expected = COLLISION;
        status = k_rename(Model[Model[node].parent].key, Model[node].name, Model[dir].key, name, replace, time);
        if (!expected && status >= 0) {
            if (target && target != node) Model[target].alive = 0;
            Model[node].parent = dir;
            strcpy(Model[node].name, name);
        }
    } else {                                            /* supprimer */
        op->what = "suppression";
        node = pick(next_random() % 4 == 0, 1);
        if (node <= 0) return 1;
        for (i = 1; i < NODES; i++) if (Model[i].alive && Model[i].parent == node) expected = NOT_EMPTY;
        status = k_remove(Model[Model[node].parent].key, Model[node].name, time);
        if (!expected && status >= 0) Model[node].alive = 0;
    }
    if (status >= 0 && !strcmp(op->what, "renommage sur le meme fichier")) SameFile++;
    op->file = node;
    if (status != expected) {
        printf("  ECHEC  operation %d, %s : statut %08lx au lieu de %08lx\n", step, op->what, status, expected);
        return 0;
    }
    return 1;
}

/* Prend des fichiers de l'image avec leur chemin : ils ont des fins dans l'arbre. */
static int adopt_files(const char *dir)
{
    char path[1024], line[4096], *part, *end;
    unsigned long d, o, size, count = 0, row;
    FILE *list, *names, *f;

    memset(Model, 0, sizeof(Model));
    Model[0].alive = Model[0].is_dir = Model[0].fixed = 1;
    Model[0].key[0] = 1;
    Model[0].key[1] = 2;
    snprintf(path, sizeof(path), "%s\\fichiers.txt", dir);
    list = fopen(path, "r");
    snprintf(path, sizeof(path), "%s\\SHA256.txt", dir);
    names = fopen(path, "r");
    if (!list || !names) return 0;
    for (row = 0; count < ADOPTED && fscanf(list, "%lu %lu %lu", &d, &o, &size) == 3 && fgets(line, sizeof(line), names); row++) {
        int parent = 0, node = 0;
        if (row % 37 || !size || size > FILE_MAX / 2) continue;
        line[strcspn(line, "\r\n")] = 0;
        part = strchr(line, '/');
        for (; part && *part; part = end) {
            part++;
            end = strchr(part, '/');
            if (end) *end = 0;
            node = find_node(Model, parent, part);
            if (!node) {
                node = free_node();
                if (!node) return 0;
                strcpy(Model[node].name, part);
                Model[node].parent = parent;
                Model[node].alive = 1;
                Model[node].is_dir = Model[node].fixed = end != NULL;
                if (k_lookup(Model[parent].key, part, Model[node].key) < 0) { printf("  ECHEC  %s introuvable\n", part); return 0; }
            }
            parent = node;
            if (end) *end = '/';
        }
        if (Model[node].key[0] != d || Model[node].key[1] != o) { printf("  ECHEC  %s : mauvais objet\n", Model[node].name); return 0; }
        snprintf(path, sizeof(path), "%s\\%lu_%lu.bin", dir, d, o);
        f = fopen(path, "rb");
        Model[node].size = size;
        Model[node].data = malloc(size);
        if (!f || !Model[node].data || fread(Model[node].data, 1, size, f) != size) return 0;
        fclose(f);
        count++;
    }
    fclose(list);
    fclose(names);
    return count > 0 || row == 0;       /* une liste vide : depuis un volume vide */
}

static int load_image(const char *image)
{
    FILE *f = fopen(image, "rb");
    unsigned long *sb, *header;
    if (!f) return 0;
    _fseeki64(f, 0, SEEK_END);
    MemorySize = (size_t) _ftelli64(f);
    rewind(f);
    free(Memory);
    Memory = malloc(MemorySize);
    if (!Memory || fread(Memory, 1, MemorySize, f) != MemorySize) return 0;
    fclose(f);
    sb = (unsigned long *) (Memory + 65536);
    header = (unsigned long *) (Memory + (unsigned __int64) (sb[3] + sb[5]) * *(unsigned short *) (Memory + 65536 + 44));
    if (header[1] < sb[5] - 300) header[1] = sb[5] - 300;     /* passer par la fin du journal */
    return k_mount();
}

static int fsck_now(const char *fsck, const char *when)
{
    int status = k_sync() < 0 ? -1 : fsck ? run_fsck(fsck, "arbre.img") : 0;
    if (status) printf("  ECHEC  reiserfsck, %s : code %d\n", when, status);
    return !status;
}

/* reiserfsck, apres une coupure. Entre le superbloc et la fin de la derniere table, il peut signaler des bits
   apres la fin du volume, et rien d'autre : le montage suivant les remet. */
static unsigned long Ends;
static int fsck_cut(const char *fsck, const char *when)
{
    static char line[1 << 20];
    FILE *f;
    int only = 0, other = 0;
    if (!fsck || !run_fsck(fsck, "arbre.img")) return 1;
    f = fopen("arbre.img.txt", "rb");
    while (f && fgets(line, sizeof(line), f)) {
        if (strstr(line, "Zero bit found in on-disk bitmap")) only = 1;
        if (strstr(line, "vpf-") || strstr(line, "bad_") || (strstr(line, "found corruptions") && strncmp(line, "1 found", 7))) other = 1;
    }
    if (f) fclose(f);
    if (only && !other && k_start() >= 0 && k_stop() >= 0 && k_mount()) { Ends++; return fsck_now(fsck, when); }
    printf("\n  ECHEC  reiserfsck, %s\n", when);
    return 0;
}

/* Une etape d'un changement de taille, entre deux operations. RFSD_TAILLE seulement. */
static unsigned long OldSize, SizeSteps, SizesChanged;
static int resize_between(void)
{
    unsigned long to = 0, now = U32(Memory + 65536);
    long status;
    if (!OldSize) OldSize = now;
    if (!k_resizing()) {
        unsigned long least = k_smallest();
        if (next_random() % 6) return 1;
        to = k_total_blocks() < OldSize && next_random() % 2 ? OldSize : least + 900;
        if (to >= OldSize) to = OldSize;
        if (to % (BlockSize * 8) == 1) to++;
    }
    status = k_resize_step(to);
    if (status < 0 && status != (long) 0xC000007F) { printf("  ECHEC  changement de taille vers %lu : %08lx\n", to, status); return 0; }
    SizeSteps++;
    SizesChanged += status == 1;
    return 1;
}

static int check_changes(const char *image, const char *dir, const char *fsck)
{
    int resize = getenv("RFSD_TAILLE") != NULL;
    unsigned long *cuts, log_count, base, i, j, checked = 0, again = 0, before = 0, after = 0, reserved = 0;
    REQUEST *log;
    char when[80];
    int step;
    long allocated, most = 0;

    if (!load_image(image) || !adopt_files(dir)) { printf("  ECHEC  image illisible\n"); return 2; }
    States = malloc((OPS + 2) * sizeof(*States));
    if (!States || !check_tree("avant de commencer")) return 1;
    Step = 0;
    FewBlocks = 512;
    k_trim_freed(Grouped != 2);     /* avec le TRIM, un bloc libere attend toujours le disque */
    if (k_start() < 0) return 1;
    allocated = Allocated;
    memcpy(States[0], Model, sizeof(Model));
    for (step = 1; step <= OPS; step++) {
        Step = Seed = step;
        if (!random_op(step, resize ? 9000 : 40000)) return 1;
        for (j = next_random() % 12; resize && j > 0; j--) if (!resize_between()) return 1;
        if (next_random() % 3 == 0) k_trims(next_random() % 8 == 0);
        if (next_random() % 40 == 0) k_pause();
        if (k_reserved() > reserved) reserved = k_reserved();
        if (Grouped && next_random() % 12 == 0) {
            if (k_sync() < 0) return 1;
            Synced[step] = step;
        }
        if (step % 23 == 0 && (k_place() < 0 || k_logged())) { printf("  ECHEC  operation %d : le journal ne se vide pas\n", step); return 1; }
        if (k_logged() > most) most = k_logged();
        snprintf(when, sizeof(when), "operation %d, %s", step, Ops[step].what);
        if (!check_tree(when)) return 1;
        if ((!Grouped || Synced[step] == step) && !k_reserved() && Allocated != allocated + k_logged()) { printf("  ECHEC  %s : %ld blocs de memoire non rendus\n", when, Allocated - allocated - k_logged()); return 1; }
        memcpy(States[step], Model, sizeof(Model));
        if (!is_model(Model, States[step - 1], &Ops[step], 0, 0)) { printf("  ECHEC  %s : %s\n", when, Why); return 1; }
    }
    memcpy(States[OPS + 1], Model, sizeof(Model));
    Ops[OPS + 1].what = "arret";
    Step = OPS + 1;
    k_trims(1);
    while (k_resizing()) if (k_resize_step(0) < 0) return 1;
    if (k_stop() < 0 || !k_mount() || !is_model(Model, Model, &Ops[0], 0, 1)) { printf("  ECHEC  etat final : %s\n", Why); return 1; }
    if (!fsck_now(fsck, "etat final")) return 1;
    for (step = 1; step <= OPS + 1; step++) if (!Synced[step]) Synced[step] = Synced[step - 1];
    log = Requests;
    log_count = RequestCount;
    if (resize) printf("  %lu etapes de changement de taille entre les operations, %lu tailles changees\n", SizeSteps, SizesChanged);
    printf("  %lu TRIM partis pendant d'autres operations, %lu blocs reserves au plus, %lu attentes\n", LateTrims, reserved, ShortTrims);
    printf("  %d operations, dont %d renommages sur le meme fichier, %lu demandes au disque, jusqu'a %ld blocs dans le seul journal, %lu blocs de contenu en attente\n", OPS, SameFile, log_count, most, Gathered);

    for (i = log_count; i-- > 0; )
        if (log[i].size) memcpy(Memory + log[i].offset, log[i].old, log[i].size);
    Requests = NULL;
    RequestCount = RequestMax = 0;

    cuts = malloc(TREE_CUTS * sizeof(*cuts));
    for (i = 0; i < TREE_CUTS; i++) {
        unsigned long c = next_random() % (log_count + 1);
        for (j = i; j > 0 && cuts[j - 1] > c; j--) cuts[j] = cuts[j - 1];
        cuts[j] = c;
    }
    for (base = 0, i = 0; i < TREE_CUTS; i++) {
        unsigned long safe = cuts[i];
        const NODE *a, *b, *now;

        while (safe > 0 && log[safe - 1].size) safe--;
        for (; base < safe; base++)
            if (log[base].size) memcpy(Memory + log[base].offset, log[base].data, log[base].size);
        step = cuts[i] < log_count ? log[cuts[i]].step : OPS + 1;
        a = States[step ? step - 1 : 0];
        b = States[step];
        Seed = i;
        for (j = safe; j < cuts[i]; j++) write_torn(&log[j]);

        snprintf(when, sizeof(when), "coupure %lu, operation %d, %s", cuts[i], step, Ops[step].what ? Ops[step].what : "depart");
        if (!k_mount() || !check_tree(when)) { printf("  ECHEC  %s\n", when); return 1; }
        if (Grouped) {
            /* Du plus recent au plus ancien ; `step` lui-meme, si la validation a suivi */
            int oldest = step ? Synced[step - 1] : 0;
            NewestStep = step;
            for (ModelStep = step; ModelStep >= oldest; ModelStep--)
                if (is_model(States[ModelStep], States[ModelStep ? ModelStep - 1 : 0], &Ops[0], 0, 1)) break;
            if (ModelStep < oldest) { printf("  ECHEC  %s : aucun etat de %d a %d (%s)\n", when, oldest, step, Why); return 1; }
            now = States[ModelStep];
            if (ModelStep == step) after++; else before++;
        } else if (is_model(b, a, &Ops[step], 0, i % 50 == 0)) {
            now = b;
            after++;
        } else {
            char first[400];
            strcpy(first, Why);
            if (!is_model(a, b, &Ops[step], Ops[step].length > 0, i % 50 == 0)) {
                printf("  ECHEC  %s : ni apres (%s) ni avant (%s)\n", when, first, Why);
                return 1;
            }
            now = a;
            before++;
        }
        if (i % (TREE_CUTS / CHECKS) == 0) {
            if (resize ? !fsck_cut(fsck, when) : !fsck_now(fsck, when)) return 1;
            checked++;
        }

        /* Reprise, une fois sur deux coupee aussi, puis une suite : creer, ecrire, supprimer */
        if (i % 4 == 0) {
            unsigned long key[2];
            int torn = now == a && Ops[step].length > 0;
            Step = 0;
            if (i % 8 == 0) {
                WritesLeft = next_random() % 8;
                k_start();
                WritesLeft = ~0UL;
                if (!k_mount()) return 1;
            }
            if (k_start() < 0 || k_create(Model[0].key, "apres la coupure", 0, 1, key) < 0 ||
                k_write(key[0], key[1], 5000, when, 80, 2) < 0 || !check_tree(when) ||
                k_remove(Model[0].key, "apres la coupure", 3) < 0 || k_stop() < 0 || !k_mount() || k_state() != 1 ||
                !check_tree(when)) {
                printf("  ECHEC  reprise apres %s\n", when);
                return 1;
            }
            if (Grouped ? !is_model(now, now, &Ops[0], 0, 0) : !is_model(now, now == a ? b : a, &Ops[step], torn, 0)) { printf("  ECHEC  reprise apres %s : %s\n", when, Why); return 1; }
            again++;
            if (i % (TREE_CUTS / CHECKS) == 0) {
                if (!fsck_now(fsck, "reprise")) return 1;
                checked++;
            }
        }
        undo_from(0);
        NewestStep = ModelStep = 0;
    }
    printf("  %d coupures (%lu avant, %lu apres), %lu reprises, %lu controles par reiserfsck : tout est coherent\n",
        TREE_CUTS, before, after, again, fsck ? checked : 0);
    return 0;
}

#define TRY(call) if ((status = (call)) < 0) { printf("  ECHEC  %s, statut %08lx\n", #call, status); return 1; }
/* Beaucoup de noms et de gros fichiers : l'arbre monte d'un etage, puis redescend. */
static int check_many(const char *image, const char *fsck)
{
    enum { MANY = 20000, TWINS = 100, BIG = 24 << 20 };
    unsigned long root[2] = { 1, 2 }, dir[2], key[2], at, i, start, height, highest, got, turn, ids;
    unsigned __int64 size;
    unsigned char *data, *copy;
    char name[NAME];
    unsigned char map[400];
    int *order;
    long status = 0;

    if (!load_image(image) || !check_tree("avant de commencer") || k_start() < 0) return 1;
    KeepLog = 0;
    start = k_free();
    height = highest = U16(Memory + 65536 + 68);
    if (k_create(root, "beaucoup", 1, 1, dir) < 0) return 1;
    TRY(k_sync());
    memcpy(map, Memory + 65536 + 204, sizeof(map));
    ids = U16(Memory + 65536 + 48);
#define MUST(test) if (!(test)) { printf("  ECHEC  %s\n", #test); return 1; }
    /* Assez de noms de meme r5 pour remplir plusieurs elements */
    for (turn = 0; turn < 3; turn++) {
        for (i = 0; i < TWINS; i++) {
            memset(name, 'x', 200);
            name[200] = 0;
            for (at = 0; at < 7; at++) strcat(name, i >> at & 1 ? "bn" : "cc");
            if (turn == 0) { TRY(k_create(dir, name, 0, 1, key)); }
            else if (turn == 1) { TRY(k_lookup(dir, name, key)); MUST(k_create(dir, name, 0, 1, key) == COLLISION); }
            else { TRY(k_remove(dir, name, 1)); MUST(k_lookup(dir, name, key) == NOT_FOUND); }
        }
        MUST(check_tree("noms jumeaux"));
    }

    /* Un dossier ne va pas dans lui-meme */
    {
        unsigned long a[2], b[2];
        TRY(k_create(dir, "a", 1, 1, a));
        TRY(k_create(a, "b", 1, 1, b));
        MUST(k_rename(dir, "a", b, "c", 0, 1) == BAD_PARAMETER);
        MUST(k_remove(dir, "a", 1) == NOT_EMPTY);
        TRY(k_remove(a, "b", 1));
        TRY(k_remove(dir, "a", 1));
    }

    TRY(k_sync());
    MUST(ids == U16(Memory + 65536 + 48) && !memcmp(map, Memory + 65536 + 204, ids * 4));       /* tous les numeros sont rendus */

    order = malloc(MANY * sizeof(int));
    for (i = 0; i < MANY; i++) {
        at = next_random() % (i + 1);
        order[i] = order[at];
        order[at] = i;
    }
    for (turn = 0; turn < 2; turn++) {
        for (i = 0; status >= 0 && i < MANY; i++) {
            Seed = i;
            snprintf(name, sizeof(name), "%0*d fichier", 20 + order[i] % 180, order[i]);
            if (turn == 0) {
                status = k_create(dir, name, order[i] % 10 == 0, 1, key);
                if (status >= 0 && order[i] % 10 == 1) status = k_write(key[0], key[1], order[i] * 3UL, name, 20, 2);
            } else {
                status = k_remove(dir, name, 3);
            }
            if (status >= 0 && i % 500 == 0 && !check_tree(name)) return 1;
            highest = max(highest, U16(Memory + 65536 + 68));
        }
        if (status < 0) { printf("  ECHEC  %s, statut %08lx\n", name, status); return 1; }
        if (!check_tree(turn ? "tout supprime" : "tout cree") || !fsck_now(fsck, turn ? "tout supprime" : "tout cree")) return 1;
        if (turn == 0) printf("  %d noms dans un dossier, hauteur %lu puis %lu, %lu blocs d'arbre\n", MANY, height, highest, TreeBlocks);
    }

    /* Un gros fichier, en plusieurs transactions, avec un trou */
    data = malloc(BIG);
    copy = malloc(BIG);
    if (!data || !copy) return 2;
    for (i = 0; i < BIG; i++) data[i] = (unsigned char) (i * 2654435761UL >> 24);
    memset(data + (3 << 20), 0, 9 << 20);
    /* Ce qui reste dans le dernier bloc ne revient pas quand le fichier grandit */
    TRY(k_create(dir, "court", 0, 4, key));
    TRY(k_write(key[0], key[1], 0, data, 7000, 4));
    TRY(k_resize(key, 5000, 4));
    TRY(k_resize(key, 6500, 4));
    TRY(k_read(key[0], key[1], 0, copy, 6500, &size, &got));
    MUST(size == 6500 && !memcmp(copy, data, 5000));
    for (i = 5000; i < 6500; i++) MUST(copy[i] == 0);
    TRY(k_remove(dir, "court", 4));

    TRY(k_create(dir, "gros", 0, 4, key));
    TRY(k_write(key[0], key[1], 0, data, 3 << 20, 5));
    TRY(k_write(key[0], key[1], 12 << 20, data + (12 << 20), 12 << 20, 6));
    TRY(k_read(key[0], key[1], 0, copy, BIG, &size, &got));
    for (i = 0; i < BIG && data[i] == copy[i]; i++);
    if (size != BIG || got != BIG || i < BIG) {
        printf("  ECHEC  gros fichier : taille %lu, lu %lu, faux a l'octet %lu\n", (unsigned long) size, got, i);
        return 1;
    }
    if (!check_tree("gros fichier") || !fsck_now(fsck, "gros fichier")) return 1;
    /* Un trou de 2 Go au bout, puis tout retirer */
    if (k_resize(key, 1ULL << 31, 7) < 0 || !check_tree("trou") || k_resize(key, 12345, 8) < 0 || !check_tree("raccourci") ||
        k_read(key[0], key[1], 0, copy, 12345, &size, &got) < 0 || size != 12345 || memcmp(data, copy, 12345) ||
        k_remove(dir, "gros", 9) < 0 || k_remove(root, "beaucoup", 9) < 0 || !check_tree("fin")) {
        printf("  ECHEC  gros fichier raccourci\n");
        return 1;
    }

    /* Disque plein : une erreur propre, et tout revient */
    if (k_create(root, "plein", 0, 10, key) < 0) return 1;
    for (i = 0; (status = k_write(key[0], key[1], (unsigned __int64) i * BIG, data, BIG, 11)) >= 0 && i < 4096; i++)
        if (k_free() == 0) break;
    if (status != (long) 0xC000007F && k_free() != 0) { printf("  ECHEC  disque plein, statut %08lx\n", status); return 1; }
    if (!check_tree("disque plein") || !fsck_now(fsck, "disque plein") || k_remove(root, "plein", 12) < 0 || !check_tree("disque vide")) return 1;
    /* Des fichiers ecrits a tour de role, donc en morceaux, puis remis d'un seul tenant */
    {
        unsigned long keys[8][2];
        int f;
        TRY(k_create(root, "morceaux", 1, 13, dir));
        for (f = 0; f < 8; f++) {
            snprintf(name, sizeof(name), "f%d", f);
            TRY(k_create(dir, name, 0, 13, keys[f]));
        }
        for (i = 0; i < 300; i++)
            for (f = 0; f < 8; f++)
                if (i % 7 != 3 || f != 5) TRY(k_write(keys[f][0], keys[f][1], (unsigned __int64) i * 9000, data + i * 9000 + f, 9000, 13));    /* f5 a des trous */
        for (status = k_optimize(1); status == 0; status = k_optimize(0));
        MUST(status == 1 && k_total(0) == 8 && k_total(1) == 8);
        printf("  8 fichiers en %lu morceaux", (unsigned long) k_total(3));
        for (status = k_optimize(2); status == 0; status = k_optimize(0));
        MUST(status == 1 && k_total(2) == 0 && k_total(5) == k_total(4));
        printf(", %lu blocs deplaces", (unsigned long) k_total(5));
        for (status = k_optimize(1); status == 0; status = k_optimize(0));
        printf(", puis %lu morceaux\n", (unsigned long) k_total(3));
        MUST(status == 1 && k_total(1) == 0 && k_total(3) == 8);
        for (status = k_optimize(3); status == 0; status = k_optimize(0));
        MUST(status == 1 && k_total(6) == k_free());
        for (f = 0; f < 8; f++) {
            TRY(k_read(keys[f][0], keys[f][1], 0, copy, 2700000, &size, &got));
            MUST(size == 2700000 && got == size);
            for (i = 0; i < 2700000; i++) MUST(copy[i] == (f == 5 && i / 9000 % 7 == 3 ? 0 : data[i + f]));
            snprintf(name, sizeof(name), "f%d", f);
        }
        MUST(check_tree("defragmente") && fsck_now(fsck, "defragmente"));
        for (f = 0; f < 8; f++) {
            snprintf(name, sizeof(name), "f%d", f);
            TRY(k_remove(dir, name, 13));
        }
        TRY(k_remove(root, "morceaux", 13));
    }

    /* Presque plein : ce qu'une operation rend sert a la suivante, meme sans validation demandee */
    TRY(k_create(root, "bouchon", 0, 13, key));
    for (i = 0; k_free() > 3000; i++) TRY(k_write(key[0], key[1], (unsigned __int64) i << 20, data, min(1UL << 20, (k_free() - 2900) * 4096), 13));
    for (i = 0; i < 20; i++) {
        TRY(k_create(root, "tour", 0, 14, key));
        TRY(k_write(key[0], key[1], 0, data, 8 << 20, 14));
        TRY(k_remove(root, "tour", 14));
    }
    TRY(k_remove(root, "bouchon", 15));
    MUST(check_tree("presque plein"));
    if (k_stop() < 0 || !fsck_now(fsck, "fin")) return 1;
    printf("  gros fichier, trou et disque plein : corrects ; blocs libres %lu au depart, %lu a la fin\n", start, k_free());

    /* Pendant que le PC dort, un autre systeme monte le volume : plus rien n'est ecrit */
    for (turn = 0; turn < 2; turn++) {
        unsigned char *header = Memory + (unsigned __int64) (U32(Memory + 65536 + 12) + U32(Memory + 65536 + 20)) * 4096, *after;
        MUST(k_mount() && k_start() >= 0);
        TRY(k_create(root, "avant", 0, 16, key));
        TRY(k_write(key[0], key[1], 0, data, 100, 16));
        if (turn == 0) header[8]++;                                 /* numero de montage du journal */
        else { TRY(k_sync()); Memory[65536 + 50] ^= 3; }            /* seulement le superbloc */
        k_sleep();
        after = malloc(MemorySize);
        MUST(after);
        memcpy(after, Memory, MemorySize);
        MUST(k_create(root, "apres", 0, 17, key) < 0);           /* d'abord : sans contenu, il ne toucherait pas au disque */
        MUST(k_write(key[0], key[1], 0, data, 100, 17) < 0);
        MUST(k_optimize(3) < 0);
        MUST(k_trim() < 0);
        MUST(k_sync() < 0 && k_stop() < 0 && k_start() < 0);
        MUST(!memcmp(after, Memory, MemorySize));
        free(after);
        MUST(k_mount() && k_start() >= 0);                          /* monte de nouveau, il s'ecrit */
        if (k_lookup(root, "avant", key) >= 0) TRY(k_remove(root, "avant", 18));
        MUST(check_tree("apres la veille") && k_stop() >= 0 && fsck_now(fsck, "apres la veille"));
    }
    printf("  volume modifie pendant la veille : plus rien n'est ecrit avant un nouveau montage\n");
    return 0;
}

/* Les blocs reserves, ou dans les fichiers de BitLocker : un bit chacun */
static unsigned long owned_blocks(unsigned char *map)
{
    unsigned long b, count = 0, blocks = U32(Memory + 65536);
    memset(map, 0, blocks / 8 + 1);
    for (b = 1; b < blocks; b++) {
        k_fve(0, b, b);
        if (k_fve_owned()) { map[b / 8] |= 1 << b % 8; count++; }
    }
    k_fve(0, 1, 1);
    return count;
}

/* Le contenu ne depend que du fichier et de la place : quelle que soit la taille apres une coupure, il se verifie */
static unsigned char refused_byte(int file, unsigned long at) { return (unsigned char) ((file * 37 + at * 13 + at / 4096) % 250 + 1); }

enum { SLOTS = 12, LIMIT = 60000 };
static struct { int exists, sure; unsigned long size, key[2]; } slot[SLOTS];
static unsigned char written[SLOTS][LIMIT + 60000];

/* Apres un montage : ce qui etait sur est la, le reste est avant ou apres. Tout devient alors connu. */
static int check_slots(const char *when)
{
    static unsigned char data[LIMIT + 60000];
    unsigned long root[2] = { 1, 2 }, i, got;
    unsigned __int64 size;
    char name[8];
    long status;
    int s;
    for (s = 0; s < SLOTS; s++) {
        snprintf(name, sizeof(name), "r%d", s);
        status = k_lookup(root, name, slot[s].key);
        if (slot[s].sure == 1 && (status >= 0) != slot[s].exists) { printf("  ECHEC  %s : %s devrait %s\n", when, name, slot[s].exists ? "exister" : "etre supprime"); return 0; }
        size = 0;
        if (status >= 0) {
            int found = k_read(slot[s].key[0], slot[s].key[1], 0, data, sizeof(data), &size, &got) >= 0;
            if (!found && size) { printf("  ECHEC  %s : %s illisible\n", when, name); return 0; }
            if (slot[s].sure == 1 && size != slot[s].size) { printf("  ECHEC  %s : %s a %lu octets au lieu de %lu\n", when, name, (unsigned long) size, slot[s].size); return 0; }
            for (i = 0; i < size; i++) if (slot[s].sure == 1 ? data[i] != (written[s][i] ? refused_byte(s, i) : 0) : data[i] && data[i] != refused_byte(s, i)) {
                printf("  ECHEC  %s : %s contient autre chose a l'octet %lu sur %lu\n", when, name, i, (unsigned long) size); return 0;
            }
        }
        slot[s].exists = status >= 0;
        slot[s].size = (unsigned long) size;
        slot[s].sure = 1;
        for (i = 0; i < sizeof(written[s]); i++) written[s][i] = i < size && data[i];
    }
    return 1;
}

/*
 * Le disque refuse quelques ecritures ou vidages, les accepte de nouveau, puis disparait. Le volume doit rester
 * coherent, sans contenu etranger dans un fichier, et tout ce qui avait reussi doit y etre.
 */
static int check_refused(const char *image, const char *fsck)
{
    enum { TURNS = 1500 };
    int sizes = getenv("RFSD_TAILLE") != NULL;
    unsigned long total;
    unsigned long root[2] = { 1, 2 }, i, j, changed = 0, stopped = 0, again = 0, went_on = 0, silent = 0, failed_at, checked = 0;
    static unsigned char data[LIMIT + 60000];
    char name[8], when[100];
    int turn, op, s;
    long status;

    FewBlocks = 512;
    if (!load_image(image) || !check_tree("avant")) return 1;
    total = Blocks;
    for (turn = 0; turn < TURNS; turn++) {
        Seed = turn;
        undo_from(0); Flushed = 0;
        k_trim_freed(turn % 3 == 0);
        MUST(k_mount() && k_start() >= 0);
        memset(slot, 0, sizeof(slot));
        memset(written, 0, sizeof(written));
        for (s = 0; s < SLOTS; s++) slot[s].sure = 1;
        RefuseAfter = 20 + next_random() % 120; RefuseCount = 1 + next_random() % 4; Refused = 0; failed_at = 0;
        for (op = 0; op < 60; op++) {
            unsigned long at, length, was = Refused, requests;
            int what = next_random() % 10;
            s = next_random() % SLOTS;
            snprintf(name, sizeof(name), "r%d", s);
            if (slot[s].sure < 0) continue;                 /* une operation y a echoue : avant ou apres, on ne sait plus */
            requests = RequestCount;
            if (!slot[s].exists) {
                status = k_create(root, name, 0, 5, slot[s].key);
                if (status >= 0) { slot[s].exists = 1; slot[s].size = 0; }
            } else if (what < 7 && slot[s].size < LIMIT) {  /* ajout a la fin, ou contenu recrit */
                at = what < 5 ? slot[s].size : next_random() % (slot[s].size + 1);
                if (next_random() % 5 == 0) at = slot[s].size + next_random() % 40000;      /* un trou */
                length = 1 + next_random() % (next_random() % 2 ? 8192 : 300);
                for (i = 0; i < length; i++) data[i] = refused_byte(s, at + i);
                status = k_write(slot[s].key[0], slot[s].key[1], at, data, length, 6);
                if (status >= 0) slot[s].size = max(slot[s].size, at + length);
                memset(written[s] + at, 1, length);     /* meme refuse : une partie a pu passer */
            } else {
                status = k_remove(root, name, 7);
                if (status >= 0) { slot[s].exists = 0; memset(written[s], 0, sizeof(written[s])); }
            }
            slot[s].sure = status < 0 ? -1 : !Grouped ? 1 : 0;
            if (Refused > was && status >= 0 && !Grouped) silent++;
            if (next_random() % 3 == 0) k_trims(0);
            if (Grouped && next_random() % 10 == 0 && k_sync() >= 0)
                for (j = 0; j < SLOTS; j++) if (slot[j].sure == 0) slot[j].sure = 1;
            if (next_random() % 12 == 0) k_place();
            if (sizes && (k_resizing() || next_random() % 8 == 0)) {
                unsigned long to = next_random() % 2 ? total : k_smallest() + 600 + next_random() % 3000;
                changed += 1 == k_resize_step(to % (BlockSize * 8) == 1 ? to + 1 : to > total ? total : to);
            }

            /* Une fois sur deux, le volume est remonte, et le disque peut refuser encore */
            if (k_failed() && turn % 2 && next_random() % 4 == 0) {
                if (next_random() % 2) { RefuseAfter = next_random() % 60; RefuseCount = 1 + next_random() % 3; }
                failed_at = 0;
                snprintf(when, sizeof(when), "refus %d, remonte", turn);
                MUST(k_mount() && check_tree(when) && check_slots(when));
                if (k_start() < 0) for (j = 0; j < SLOTS; j++) slot[j].sure = -1;   /* rien n'a encore atteint le disque a coup sur */
                again++;
            }
            if (failed_at && RequestCount != failed_at - 1) { printf("  ECHEC  tour %d, operation %d : une ecriture repart apres l'arret\n", turn, op); return 1; }
            if (k_failed() && !failed_at) { failed_at = RequestCount + 1; stopped++; }
        }
        if (Refused && !k_failed()) went_on++;
        RefuseAfter = ~0UL;

        /* Coupure : ce qui n'a pas ete vide peut manquer, en tout ou en partie */
        for (i = RequestCount; i-- > Flushed; ) if (Requests[i].size) memcpy(Memory + Requests[i].offset, Requests[i].old, Requests[i].size);
        for (i = Flushed, j = RequestCount; i < j; i++) if (Requests[i].size) write_torn(&Requests[i]);
        snprintf(when, sizeof(when), "refus %d", turn);
        MUST(k_mount() && check_tree(when));
        if (!check_slots(when)) return 1;
        if (turn % 25 == 0) { MUST(k_start() >= 0 && k_stop() >= 0 && fsck_now(fsck, when)); checked++; }
    }
    if (sizes) printf("  %lu tailles changees\n", changed);
    printf("  %d disques qui refusent puis acceptent : %lu arrets sans plus rien ecrire, %lu remontages, %lu continuent sans dommage, %lu refus sans effet, %lu controles par reiserfsck\n",
        TURNS, stopped, again, went_on, silent, checked);
    return 0;
}

/* Image formatee avec les blocs 9000 a 9016 et 20000 a 20015 reserves, comme mkreiserfs le fait pour BitLocker. */
static int check_zones(const char *image, const char *fsck)
{
    unsigned long root[2] = { 1, 2 }, dir[2], other[2], keys[4][2], b;
    static unsigned char before[1 << 16], after[1 << 16];
    unsigned char *data = malloc(3 << 20);
    long status;
    int i, f;

    if (!data || !load_image(image) || k_start() < 0) return 1;
    for (i = 0; i < 3 << 20; i++) data[i] = (unsigned char) (i * 7 + i / 4096);
    k_fve(0, 9000, 9016); k_fve(1, 20000, 20015); MUST(k_fve_owned());
    k_fve(2, 9010, 9016); MUST(k_fve_owned());                      /* deux zones dans les memes blocs */
    k_fve(2, 9010, 9017); MUST(!k_fve_owned());                     /* un bloc libre */
    MUST(owned_blocks(before) == 33);

    /* Un dossier, un fichier de BitLocker et des voisins, ecrits a tour de role */
    TRY(k_create(root, "System Volume Information", 1, 5, dir));
    TRY(k_create(root, "autre", 1, 5, other));
    TRY(k_create(dir, "FVE2.{24e6f0ae-6a00-4f73-984b-75ce9942852d}", 0, 5, keys[0]));
    for (f = 1; f < 4; f++) { char name[] = "f0"; name[1] += (char) f; TRY(k_create(other, name, 0, 5, keys[f])); }
    for (i = 0; i < 64; i++) for (f = 0; f < 4; f++) TRY(k_write(keys[f][0], keys[f][1], (unsigned __int64) i * 8192, data + i * 8192 + f, 8192, 5));
    MUST(owned_blocks(before) == 33 + 128);                         /* le fichier de BitLocker compte, pas les autres */
    for (status = k_optimize(1); status == 0; status = k_optimize(0));
    MUST(status == 1 && k_total(0) == 3 && k_total(1) == 3);
    for (status = k_optimize(2); status == 0; status = k_optimize(0));
    MUST(status == 1 && k_total(5) == 3 * 128);
    MUST(owned_blocks(after) == 33 + 128 && !memcmp(before, after, sizeof(before)));    /* la defragmentation l'a laisse en place */
    for (b = 1; !(after[b / 8] & 1 << b % 8) || (b >= 9000 && b <= 9016); b++);
    k_fve(0, b, b); MUST(k_fve_owned());
    TRY(k_remove(dir, "FVE2.{24e6f0ae-6a00-4f73-984b-75ce9942852d}", 6));
    k_fve(0, b, b); MUST(!k_fve_owned());                           /* parti : sa place n'est plus gardee */
    MUST(owned_blocks(after) == 33);
    k_fve(0, 0, 0);
    MUST(check_tree("zones de BitLocker") && k_stop() >= 0 && fsck_now(fsck, "zones de BitLocker"));
    printf("  zones de BitLocker : reservees ou dans ses fichiers, qui ne bougent pas ; sinon refusees\n");
    free(data);
    return 0;
}

/* Reduire puis agrandir un volume, et couper a tout moment : tous les fichiers restent, dans l'une des deux tailles. */
static int check_sizes(const char *image, const char *dir, const char *fsck)
{
    enum { SIZE_CUTS = 1200 };
    unsigned long root[2] = { 1, 2 }, old, less, i, j, n, turn, sizes[2] = { 0, 0 }, log_count, again = 0;
    unsigned char *data = malloc(FILE_MAX);
    char when[80], name[40];
    REQUEST *log;
    long status;

    if (!load_image(image) || !adopt_files(dir) || !data) return 2;
    Step = 0;
    KeepLog = 0;
    if (k_start() < 0) return 1;
    for (i = 0; i < FILE_MAX; i++) data[i] = (unsigned char) next_random();
    /* Remplir jusqu'au bout, puis retirer au debut : il reste des fichiers tout a la fin */
    for (n = 0; k_free() > 300 && n < 100; n++) {
        unsigned long key[2];
        snprintf(name, sizeof(name), "taille %lu", n);
        if ((status = k_create(root, name, 0, 1, key)) < 0 || (status = k_write(key[0], key[1], 0, data + n, FILE_MAX - n, 1)) < 0) { printf("  ECHEC  remplir %08lx\n", status); return 1; }
        i = free_node();
        Model[i].alive = 1; strcpy(Model[i].name, name); Model[i].key[0] = key[0]; Model[i].key[1] = key[1];
        Model[i].size = FILE_MAX - n; Model[i].data = data + n;
    }
    for (i = 0; i < n * 2 / 3; i++) {
        snprintf(name, sizeof(name), "taille %lu", i);
        MUST(k_remove(root, name, 2) >= 0);
        Model[find_node(Model, 0, name)].alive = 0;
    }
    MUST(check_tree("avant") && k_sync() >= 0 && is_model(Model, Model, &Ops[0], 0, 1));
    old = Blocks;
    less = k_smallest();                           /* presque plein ensuite */
    MUST(less > 0 && less < old && k_resize_volume(less - 1) == (long) 0xC000007F && k_resize_volume(9000) == (long) 0xC000007F);      /* trop petit : refuse */
    MUST(check_tree("refuse") && Blocks == old);
    printf("  %lu blocs, %lu libres, vers %lu\n", old, k_free(), less);

    for (turn = 0; turn < 2; turn++) {
        unsigned long from = turn ? less : old, to = turn ? old : less, base = 0;
        Requests = NULL; RequestCount = RequestMax = 0; KeepLog = 1;
        status = k_resize_volume(to);
        if (status < 0) { printf("  ECHEC  de %lu a %lu blocs : %08lx\n", from, to, status); return 1; }
        snprintf(when, sizeof(when), "%lu a %lu blocs", from, to);
        MUST(check_tree(when) && Blocks == to && is_model(Model, Model, &Ops[0], 0, 1));
        MUST(k_stop() >= 0 && k_mount() && check_tree(when) && is_model(Model, Model, &Ops[0], 0, 1) && fsck_now(fsck, when));
        log = Requests; log_count = RequestCount;
        printf("  %s : %ld etapes, %lu demandes au disque, %lu blocs libres", when, status, log_count, k_free());
        for (i = log_count; i-- > 0; ) if (log[i].size) memcpy(Memory + log[i].offset, log[i].old, log[i].size);
        Requests = NULL; RequestCount = RequestMax = 0; sizes[0] = sizes[1] = again = 0;
        {
            unsigned long *cuts = malloc(SIZE_CUTS * sizeof(*cuts));
            for (i = 0; i < SIZE_CUTS; i++) {
                /* la moitie parmi les dernieres : c'est la que la taille change */
                unsigned long c = i % 2 && log_count > 60 ? log_count - next_random() % 60 : next_random() % (log_count + 1);
                for (j = i; j > 0 && cuts[j - 1] > c; j--) cuts[j] = cuts[j - 1];
                cuts[j] = c;
            }
            for (i = 0; i < SIZE_CUTS; i++) {
                unsigned long safe = cuts[i];
                while (safe > 0 && log[safe - 1].size) safe--;
                for (; base < safe; base++) if (log[base].size) memcpy(Memory + log[base].offset, log[base].data, log[base].size);
                for (j = safe; j < cuts[i]; j++) write_torn(&log[j]);
                snprintf(when, sizeof(when), "de %lu a %lu, coupure %lu sur %lu", from, to, cuts[i], log_count);
                if (!k_mount() || !check_tree(when) || (Blocks != from && Blocks != to) || !is_model(Model, Model, &Ops[0], 0, i % 20 == 0)) { printf("\n  ECHEC  %s, %lu blocs : %s\n", when, Blocks, Why); return 1; }
                sizes[Blocks == to]++;
                if (i % 40 < 2 && !fsck_cut(fsck, when)) return 1;
                if (i % 10 == 0) {          /* reprendre, et finir */
                    if (k_start() < 0 || (status = k_resize_volume(to)) < 0 || k_stop() < 0 || !k_mount() || !check_tree(when) || Blocks != to || !is_model(Model, Model, &Ops[0], 0, 0) || (i % 100 == 0 && !fsck_now(fsck, when))) {
                        printf("\n  ECHEC  reprise, %s : %08lx %s\n", when, status, Why); return 1; }
                    again++;
                }
                undo_from(0);
            }
            for (; base < log_count; base++) if (log[base].size) memcpy(Memory + log[base].offset, log[base].data, log[base].size);
        }
        printf(" ; %d coupures : %lu a l'ancienne taille, %lu a la nouvelle, %lu reprises, %lu fois la fin de la table a remettre\n", SIZE_CUTS, sizes[0], sizes[1], again, Ends);
        KeepLog = 0;
        MUST(k_mount() && k_start() >= 0);
    }
    return 0;
}

/* Des fichiers changes entre deux etapes de leur defragmentation, ou d'un retrecissement du volume : chacun garde son
   contenu et ses blocs. Image vide. */
static int check_moving(const char *image, const char *fsck)
{
    enum { TURNS = 600, FILES = 4, PIECE = 8192, PIECES = 160, MOST = 2 * PIECE * PIECES, ACTS = 8 };
    static const char *acts[ACTS] = { "raccourci", "raccourci puis rallonge", "recrit au milieu", "recrit en entier", "rallonge", "supprime puis refait", "vide puis recrit", "supprime" };
    unsigned long root[2] = { 1, 2 }, keys[FILES][2], sizes[FILES], now[2], index, total, to, i, j, t, hits[2][ACTS] = { 0 }, after = 0, checked = 0;
    unsigned char *want[FILES], *data = malloc(MOST), *read = malloc(MOST);
    char name[8], when[100];
    unsigned __int64 size;
    unsigned long got;
    long status;
    int f, act, shrink;

    KeepLog = 0;                                                   /* aucune coupure ici */
    for (f = 0; f < FILES; f++) want[f] = malloc(MOST);
    for (t = 0; t < TURNS; t++) {
        int done = 0, gone[FILES] = { 0 };
        Seed = 5000 + t;
        if (t % 50 == 0) MUST(load_image(image));
        MUST(k_start() >= 0 && check_tree("deplacements"));
        total = Blocks;
        shrink = t % 2;
        act = t / 2 % ACTS;
        k_next(shrink ? total - 4 * 1024 : 0);
        for (f = 0; f < FILES; f++) {
            for (i = 0; i < MOST; i++) want[f][i] = (unsigned char) next_random();
            snprintf(name, sizeof(name), "d%d", f);
            TRY(k_create(root, name, 0, 5, keys[f]));
            sizes[f] = PIECE * PIECES;
        }
        for (i = 0; i < PIECES; i++) for (f = 0; f < FILES; f++) TRY(k_write(keys[f][0], keys[f][1], (unsigned __int64) i * PIECE, want[f] + i * PIECE, PIECE, 5));
        TRY(k_sync());
        to = k_smallest() + 1500;
        MUST(!shrink || to < total - 3000);
        snprintf(when, sizeof(when), "tour %lu, %s, %s", t, shrink ? "retrecissement" : "defragmentation", acts[act]);

        for (status = 0, j = 0; status == 0 && j < 5000; j++) {
            status = shrink ? k_resize_step(to) : k_optimize(j ? 0 : 2);
            if (status) break;
            f = -1;
            index = 0;
            if (shrink) f = next_random() % FILES;
            else if (k_moving(now, &index)) for (i = 0; i < FILES; i++) if (keys[i][0] == now[0] && keys[i][1] == now[1]) f = (int) i;
            if (f < 0 || gone[f] || done == 3 || next_random() % 3) continue;
            /* le fichier meme qui est en train de bouger */
            done++;
            hits[shrink][act]++;
            {
                unsigned long cut = next_random() % (sizes[f] + 1), more = 1 + next_random() % (PIECE * 20), from;
                if (act == 0 || act == 1 || act == 6) {
                    if (act == 6) cut = 0;
                    else if (index && next_random() % 2) cut = min(sizes[f], index * BlockSize + next_random() % 9000);       /* tout pres de la ou elle en est */
                    TRY(k_resize(keys[f], cut, 6));
                    sizes[f] = cut;
                }
                /* Un voisin prend les blocs rendus : la suite ne doit pas les croire encore au premier */
                for (i = (f + 1) % FILES; gone[i]; i = (i + 1) % FILES);
                from = next_random() % (sizes[i] + 1);
                if (from + more > MOST) more = MOST - from;
                k_next(next_random() % total);
                for (cut = 0; cut < more; cut++) want[i][from + cut] = (unsigned char) next_random();
                if (more) TRY(k_write(keys[i][0], keys[i][1], from, want[i] + from, more, 6));
                sizes[i] = max(sizes[i], from + more);
                if (act == 7) {
                    snprintf(name, sizeof(name), "d%d", f);
                    TRY(k_remove(root, name, 6));
                    sizes[f] = 0;
                    gone[f] = 1;
                } else if (act == 5) {
                    snprintf(name, sizeof(name), "d%d", f);
                    TRY(k_remove(root, name, 6));
                    TRY(k_create(root, name, 0, 6, keys[f]));
                    sizes[f] = 0;
                }
                if (act && act != 7) {
                    from = act == 2 ? next_random() % (sizes[f] + 1) : act == 3 ? 0 : sizes[f];
                    more = act == 3 ? max(sizes[f], 1) : act == 5 || act == 6 ? PIECE * PIECES : 1 + next_random() % (PIECE * 40);
                    if (from + more > MOST) more = MOST - from;
                    for (cut = 0; cut < more; cut++) want[f][from + cut] = (unsigned char) next_random();
                    if (more) TRY(k_write(keys[f][0], keys[f][1], from, want[f] + from, more, 6));
                    sizes[f] = max(sizes[f], from + more);
                }
            }
            if (next_random() % 2) TRY(k_sync());
            if (next_random() % 4 == 0 && !check_tree(when)) return 1;
        }
        if (status != 1) { printf("  ECHEC  %s : %08lx\n", when, status); return 1; }
        after += shrink ? done > 0 : k_total(5) > 0;
        for (i = 0; i < 2; i++) {           /* en memoire, puis remonte */
            if (!check_tree(when)) return 1;
            for (f = 0; f < FILES; f++) {
                if (sizes[f] && ((status = k_read(keys[f][0], keys[f][1], 0, read, sizes[f], &size, &got)) < 0 || got != sizes[f] || size != sizes[f] || memcmp(read, want[f], sizes[f]))) {
                    printf("  ECHEC  %s : le fichier %d a change, %08lx\n", when, f, status); return 1; }
            }
            if (!i) MUST(k_stop() >= 0 && k_mount());
        }
        if (t % 20 < 2) { if (!fsck_now(fsck, when)) return 1; checked++; }
        MUST(k_start() >= 0);
        if (shrink) TRY(k_resize_volume(total));
        for (f = 0; f < FILES; f++) { snprintf(name, sizeof(name), "d%d", f); if (!gone[f]) TRY(k_remove(root, name, 7)); }
        MUST(k_stop() >= 0 && k_mount());
    }
    for (shrink = 0; shrink < 2; shrink++) {
        printf("  %s :", shrink ? "retrecissement" : "defragmentation");
        for (act = 0; act < ACTS; act++) { printf(" %s %lu fois%s", acts[act], hits[shrink][act], act < ACTS - 1 ? "," : "\n"); MUST(hits[shrink][act] >= 20); }
    }
    printf("  %d tours : tous les fichiers sont justes, %lu controles par reiserfsck\n", TURNS, checked);
    free(data);
    return 0;
}
