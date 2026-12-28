/*
 * lvm.c : ou sont, dans un volume physique de LVM2, les volumes logiques que nous savons lire en entier.
 *
 * Seuls les volumes simples (« linear ») dont tous les morceaux sont dans ce volume physique sont rendus avec leur
 * place. Les autres sont rendus avec la raison. Tout ce qui ne se comprend pas compte comme abime ou non pris en
 * charge : rien n'est devine, puisque le driver ecrira a ces endroits.
 * Licence : GPL v2.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvm.h"

#define SECTOR 512
#define PAGE 4096
#define TEXT_MAX (16 * 1024 * 1024)
#define DEPTH_MAX 12
#define NODES_MAX 400000

#define U32(p) (*(const UNALIGNED DWORD *)(p))
#define U64(p) (*(const UNALIGNED ULONGLONG *)(p))

/* ------------------------------------------------------------------ texte de LVM */

/* nom { ... }, nom = valeur, nom = [ valeurs ] */
struct node {
	struct node *next, *child;	/* child : contenu d'une section ou d'une liste */
	const char *name;		/* NULL dans une liste */
	const char *value;		/* NULL pour une section ou une liste */
	BOOL text;			/* la valeur etait entre guillemets */
	BOOL section;
};

struct parser {
	char *at, *end;			/* *end vaut 0 */
	struct node *nodes;
	DWORD used;
	BOOL bad;
};

static struct node *new_node(struct parser *p)
{
	if (p->used == NODES_MAX) {
		p->bad = TRUE;
		return NULL;
	}
	return &p->nodes[p->used++];
}

static void blanks(struct parser *p)
{
	for (;;) {
		while (p->at < p->end && (*p->at == ' ' || *p->at == '\t' || *p->at == '\n' || *p->at == '\r'))
			p->at++;
		if (p->at < p->end && *p->at == '#')
			while (p->at < p->end && *p->at != '\n')
				p->at++;
		else
			return;
	}
}

static BOOL is_word(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '+';
}

/* Une valeur : un mot, ou un texte entre guillemets. */
static struct node *parse_value(struct parser *p)
{
	struct node *n = new_node(p);
	char *start, *out;

	if (!n)
		return NULL;
	if (p->at < p->end && *p->at == '"') {
		start = out = ++p->at;
		while (p->at < p->end && *p->at != '"') {
			if (*p->at == '\\' && p->at + 1 < p->end)
				p->at++;
			*out++ = *p->at++;
		}
		if (p->at == p->end) {
			p->bad = TRUE;
			return NULL;
		}
		p->at++;
		*out = 0;
		n->value = start;
		n->text = TRUE;
		return n;
	}
	start = p->at;
	while (p->at < p->end && is_word(*p->at))
		p->at++;
	if (start == p->at) {
		p->bad = TRUE;
		return NULL;
	}
	/* Recule d'un caractere, deja lu, pour marquer la fin sans ecraser celui qui suit */
	memmove(start - 1, start, p->at - start);
	p->at[-1] = 0;
	n->value = start - 1;
	return n;
}

static struct node *parse_section(struct parser *p, int depth)
{
	struct node *first = NULL, **last = &first, *n, **item;
	char *start, *name, c;

	if (depth > DEPTH_MAX) {
		p->bad = TRUE;
		return NULL;
	}
	for (;;) {
		blanks(p);
		if (p->bad || p->at >= p->end) {
			if (depth)
				p->bad = TRUE;
			break;
		}
		if (*p->at == '}') {
			if (!depth)
				p->bad = TRUE;
			p->at++;
			break;
		}
		start = p->at;
		while (p->at < p->end && is_word(*p->at))
			p->at++;
		if (p->at == start) {
			p->bad = TRUE;
			break;
		}
		name = p->at;
		blanks(p);
		c = p->at < p->end ? *p->at : 0;
		if (c != '=' && c != '{') {
			p->bad = TRUE;
			break;
		}
		*name = 0;		/* un blanc, ou le signe deja lu */
		p->at++;
		n = new_node(p);
		if (!n)
			break;
		n->name = start;
		*last = n;
		last = &n->next;
		if (c == '{') {
			n->section = TRUE;
			n->child = parse_section(p, depth + 1);
			continue;
		}
		blanks(p);
		if (p->at < p->end && *p->at == '[') {
			p->at++;
			item = &n->child;
			for (;;) {
				blanks(p);
				if (p->bad || p->at >= p->end) {
					p->bad = TRUE;
					break;
				}
				if (*p->at == ']') {
					p->at++;
					break;
				}
				if (*p->at == ',' && n->child) {
					p->at++;
					continue;
				}
				*item = parse_value(p);
				if (!*item)
					break;
				item = &(*item)->next;
			}
		} else {
			struct node *v = parse_value(p);

			if (v) {
				n->value = v->value;
				n->text = v->text;
			}
		}
	}
	return first;
}

static const struct node *find(const struct node *section, const char *name)
{
	const struct node *n;

	for (n = section ? section->child : NULL; n; n = n->next)
		if (n->name && !strcmp(n->name, name))
			return n;
	return NULL;
}

static BOOL number(const struct node *section, const char *name, ULONGLONG *value)
{
	const struct node *n = find(section, name);
	const char *p;

	if (!n || !n->value || n->text || !*n->value || strlen(n->value) > 18)
		return FALSE;
	for (*value = 0, p = n->value; *p; p++) {
		if (*p < '0' || *p > '9')
			return FALSE;
		*value = *value * 10 + (*p - '0');
	}
	return TRUE;
}

static const char *string(const struct node *section, const char *name)
{
	const struct node *n = find(section, name);

	return n && n->text ? n->value : NULL;
}

static BOOL has(const struct node *section, const char *list, const char *word)
{
	const struct node *n = find(section, list);

	for (n = n ? n->child : NULL; n; n = n->next)
		if (n->text && !strcmp(n->value, word))
			return TRUE;
	return FALSE;
}

/* Un drapeau que nous ne connaissons pas peut vouloir dire que le contenu n'est pas la ou il semble etre. */
static BOOL only(const struct node *section, const char *list, const char *const *known)
{
	const struct node *n = find(section, list);
	int i;

	if (n && n->value && n->text && !*n->value)
		return TRUE;
	if (n && n->value)
		return FALSE;
	for (n = n ? n->child : NULL; n; n = n->next) {
		if (!n->text)
			return FALSE;
		for (i = 0; known[i] && strcmp(known[i], n->value); i++)
			;
		if (!known[i])
			return FALSE;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ volume physique */

static DWORD crc(DWORD value, const BYTE *p, size_t n)
{
	int i;

	while (n--) {
		value ^= *p++;
		for (i = 0; i < 8; i++)
			value = value & 1 ? value >> 1 ^ 0xEDB88320 : value >> 1;
	}
	return value;
}
#define CRC_START 0xF597A6CF

#define AREAS_MAX 4
struct source {
	LUKS_READ *read;
	void *context;
	ULONGLONG size;
	int areas;			/* zones de description de LVM : jamais dans un volume logique */
	RFSD_LUKS_EXTENT area[AREAS_MAX];
};

/* A n'importe quelle place ; la lecture se fait par pages. */
static BOOL read_bytes(const struct source *s, ULONGLONG offset, BYTE *data, DWORD size)
{
	ULONGLONG first = offset / PAGE * PAGE, last;
	BYTE *b;
	BOOL ok;

	if (!size || offset > s->size || size > s->size - offset)
		return FALSE;
	last = min((offset + size + PAGE - 1) / PAGE * PAGE, s->size);
	b = malloc((size_t)(last - first));
	ok = b && s->read(s->context, first, b, (DWORD)(last - first));
	if (ok)
		memcpy(data, b + (offset - first), size);
	free(b);
	return ok;
}

/* Le texte le plus recent d'une zone de description. NULL : aucun ; *why dit si c'est grave. */
static char *read_text(const struct source *s, ULONGLONG area, ULONGLONG area_size, DWORD *length, enum lvm_result *why)
{
	static const BYTE magic[16] = { ' ', 'L', 'V', 'M', '2', ' ', 'x', '[', '5', 'A', '%', 'r', '0', 'N', '*', '>' };
	BYTE h[SECTOR];
	ULONGLONG offset, size, first;
	char *text;

	*why = LVM_DAMAGED;
	if (!read_bytes(s, area, h, sizeof(h)) || memcmp(h + 4, magic, 16) || crc(CRC_START, h + 4, SECTOR - 4) != U32(h) ||
	    U32(h + 20) != 1 || U64(h + 24) != area || U64(h + 32) > area_size || U64(h + 32) <= SECTOR)
		return NULL;
	area_size = U64(h + 32);
	/* Deux places : la description en service, puis celle d'un changement prepare */
	if (U64(h + 64) || U64(h + 72)) {
		*why = LVM_UNFINISHED;
		return NULL;
	}
	offset = U64(h + 40);
	size = U64(h + 48);
	if (!offset || !size) {
		*why = LVM_OK;		/* pas encore de groupe */
		return NULL;
	}
	if (U32(h + 60) & 1) {
		*why = LVM_OTHER_DISK;	/* zone que LVM laisse de cote, peut-etre ancienne : la bonne est ailleurs */
		return NULL;
	}
	if (offset < SECTOR || offset >= area_size || size > area_size - SECTOR || size > TEXT_MAX)
		return NULL;
	text = malloc((size_t)size + 1);
	if (!text)
		return NULL;
	/* La zone est circulaire, sauf son premier secteur */
	first = min(size, area_size - offset);
	if (!read_bytes(s, area + offset, (BYTE *)text, (DWORD)first) ||
	    (first < size && !read_bytes(s, area + SECTOR, (BYTE *)text + first, (DWORD)(size - first))) ||
	    crc(CRC_START, (BYTE *)text, (size_t)size) != U32(h + 56)) {
		free(text);
		return NULL;
	}
	while (size && !text[size - 1])
		size--;
	text[size] = 0;
	if (memchr(text, 0, (size_t)size)) {
		free(text);
		return NULL;
	}
	*length = (DWORD)size;
	return text;
}

static BOOL same_id(const char *text, const BYTE *raw)
{
	int i = 0;

	for (; text && *text; text++)
		if (*text != '-') {
			if (i == 32 || (BYTE)*text != raw[i])
				return FALSE;
			i++;
		}
	return i == 32;
}

struct group {
	const struct node *vg, *pvs, *lvs, *pv;
	ULONGLONG extent;		/* octets */
	ULONGLONG start, count;		/* premier morceau, en octets ; nombre */
};

/* Un autre volume se sert de celui-ci. « snapshot » : un instantane simple, qui ne demande que de ne pas ecrire. */
static BOOL is_used(const struct group *g, const char *name, BOOL *snapshot)
{
	const struct node *lv, *segment, *n, *i;
	BOOL used = FALSE;

	for (lv = g->lvs->child; lv; lv = lv->next)
		for (segment = lv->child; segment; segment = segment->next) {
			const char *type = segment->section ? string(segment, "type") : NULL;

			if (!segment->section)
				continue;
			for (n = segment->child; n; n = n->next) {
				if (!strcmp(n->name, "type") || !strcmp(n->name, "tags"))
					continue;
				if (n->text && !strcmp(n->value, name)) {
					if (type && !strcmp(type, "snapshot") && !strcmp(n->name, "origin") && string(segment, "cow_store"))
						*snapshot = TRUE;
					else
						used = TRUE;
				}
				if (!strcmp(n->name, "stripes") && find(g->pvs, name))
					continue;	/* un disque du meme nom : LVM regarde les disques d'abord */
				for (i = n->child; i; i = i->next)
					if (i->text && !strcmp(i->value, name))
						used = TRUE;
			}
		}
	return used;
}

/* La place d'un volume logique, morceau apres morceau. */
static enum lvm_result place(const struct group *g, const struct node *lv, struct lvm_volume *v)
{
	static const char *const status[] = { "READ", "WRITE", "VISIBLE", "FIXED_MINOR", NULL };
	static const char *const flags[] = { "ACTIVATION_SKIP", NULL };
	ULONGLONG segments, start, count, at = 0, physical, stripes;
	const struct node *segment, *pv, *n;
	const char *type;
	char name[24];
	ULONGLONG i;

	if (!only(lv, "status", status) || !only(lv, "flags", flags))
		return LVM_KIND;
	if (!number(lv, "segment_count", &segments) || !segments || segments > 100000)
		return LVM_DAMAGED;
	for (i = 1; i <= segments; i++) {
		sprintf_s(name, sizeof(name), "segment%llu", i);
		segment = find(lv, name);
		type = segment ? string(segment, "type") : NULL;
		if (!type || !number(segment, "start_extent", &start) || !number(segment, "extent_count", &count) || start != at || !count)
			return LVM_DAMAGED;
		if (strcmp(type, "striped") && strcmp(type, "linear"))
			return LVM_KIND;
		if (!number(segment, "stripe_count", &stripes))
			return LVM_DAMAGED;
		n = find(segment, "stripes");
		n = n ? n->child : NULL;
		if (stripes != 1) {
			for (; n; n = n->next)
				if (n->text && find(g->pvs, n->value) && find(g->pvs, n->value) != g->pv)
					return LVM_OTHER_DISK;
			return LVM_KIND;
		}
		if (!n || !n->text || !n->next || n->next->text || !n->next->value || n->next->next)
			return LVM_DAMAGED;
		pv = find(g->pvs, n->value);
		if (!pv)
			return LVM_KIND;	/* pose sur un autre volume logique */
		if (pv != g->pv)
			return LVM_OTHER_DISK;
		physical = strtoull(n->next->value, NULL, 10);
		if (physical >= g->count || count > g->count - physical)
			return LVM_DAMAGED;
		if (v->count && v->extent[v->count - 1].Start + v->extent[v->count - 1].Length == g->start + physical * g->extent) {
			v->extent[v->count - 1].Length += count * g->extent;
		} else {
			if (v->count == RFSD_LUKS_EXTENTS)
				return LVM_KIND;
			v->extent[v->count].Start = g->start + physical * g->extent;
			v->extent[v->count++].Length = count * g->extent;
		}
		at += count;
		v->length += count * g->extent;
	}
	return LVM_OK;
}

/* Deux volumes au meme endroit : la description est fausse, et ecrire dans l'un abimerait l'autre. */
static BOOL overlaps(const struct lvm_volume *a, const struct lvm_volume *b)
{
	DWORD i, j;

	for (i = 0; i < a->count; i++)
		for (j = 0; j < b->count; j++)
			if ((a != b || i != j) && a->extent[i].Start < b->extent[j].Start + b->extent[j].Length &&
			    b->extent[j].Start < a->extent[i].Start + a->extent[i].Length)
				return TRUE;
	return FALSE;
}

static enum lvm_result read_group(const struct source *s, const BYTE *id, const struct node *root, struct lvm_volume **list, int *count)
{
	static const char *const status[] = { "RESIZEABLE", "READ", "WRITE", "SHARED", "CLUSTERED", "PVMOVE", "EXPORTED", NULL };
	static const char *const none[] = { NULL };
	struct group g = { 0 };
	const struct node *n, *lv;
	const char *text;
	struct lvm_volume *v;
	ULONGLONG sectors;
	BOOL read_only;
	int all = 0, visible = 0, i, j;

	for (n = root->child; n; n = n->next)
		if (n->section) {
			if (g.vg)
				return LVM_DAMAGED;
			g.vg = n;
		}
	if (!g.vg || !number(g.vg, "extent_size", &sectors) || !sectors || sectors > (1ULL << 40))
		return LVM_DAMAGED;
	text = string(g.vg, "format");
	if (text && strcmp(text, "lvm2"))
		return LVM_KIND;
	g.extent = sectors * SECTOR;
	/* Exporte vers une autre machine, ou partage entre plusieurs */
	text = string(g.vg, "lock_type");
	if (!only(g.vg, "status", status) || !only(g.vg, "flags", none) || has(g.vg, "status", "EXPORTED") ||
	    has(g.vg, "status", "CLUSTERED") || has(g.vg, "status", "SHARED") || has(g.vg, "status", "PVMOVE") ||
	    (text && *text && strcmp(text, "none")))
		return LVM_KIND;
	/* Un groupe marque comme etant celui d'un ordinateur precis : les autres n'y ecrivent pas */
	text = string(g.vg, "system_id");
	read_only = !has(g.vg, "status", "WRITE") || (text && *text);

	g.pvs = find(g.vg, "physical_volumes");
	for (n = g.pvs ? g.pvs->child : NULL; n; n = n->next)
		if (n->section && same_id(string(n, "id"), id)) {
			if (g.pv)
				return LVM_DAMAGED;
			g.pv = n;
		}
	if (!g.pv || !number(g.pv, "pe_start", &sectors) || !number(g.pv, "pe_count", &g.count))
		return LVM_DAMAGED;
	if (has(g.pv, "status", "MISSING") || has(g.pv, "flags", "MISSING"))
		return LVM_OTHER_DISK;		/* LVM a continue sans ce disque : ce qui est ici peut etre ancien */
	g.start = sectors * SECTOR;
	if (g.start < PAGE || g.start > s->size || g.count > (s->size - g.start) / g.extent)
		return LVM_DAMAGED;
	if (g.start % PAGE || g.extent % PAGE)
		return LVM_KIND;
	for (i = 0; i < s->areas; i++)
		if (s->area[i].Start < g.start + g.count * g.extent && g.start < s->area[i].Start + s->area[i].Length)
			return LVM_DAMAGED;

	g.lvs = find(g.vg, "logical_volumes");
	if (!g.lvs)
		return LVM_OK;
	for (lv = g.lvs->child; lv; lv = lv->next)
		all++;
	v = calloc(all + 1, sizeof(*v));
	if (!v)
		return LVM_DAMAGED;
	for (i = 0, lv = g.lvs->child; lv; lv = lv->next, i++) {
		BOOL snapshot = FALSE;

		if (!lv->section || (text = string(lv, "id")) == NULL || strlen(text) >= sizeof(v->id) ||
		    strlen(g.vg->name) + strlen(lv->name) + 2 > sizeof(v->name)) {
			free(v);
			return LVM_DAMAGED;
		}
		strcpy_s(v[i].id, sizeof(v->id), text);
		sprintf_s(v[i].name, sizeof(v->name), "%s/%s", g.vg->name, lv->name);
		v[i].reason = place(&g, lv, &v[i]);
		if (!v[i].reason && is_used(&g, lv->name, &snapshot))
			v[i].reason = LVM_KIND;
		v[i].read_only = read_only || snapshot || !has(lv, "status", "WRITE");
	}
	for (i = 0; i < all; i++)
		for (j = i; j < all; j++)
			if (overlaps(&v[i], &v[j])) {
				free(v);
				return LVM_DAMAGED;
			}
	/* Les volumes caches sont des morceaux d'un autre */
	for (i = 0, lv = g.lvs->child; lv; lv = lv->next, i++)
		if (has(lv, "status", "VISIBLE")) {
			const struct node *first = find(lv, "segment1");

			/* L'entree qui relie un instantane a son origine n'est pas un volume */
			text = first ? string(first, "type") : NULL;
			if (!text || strcmp(text, "snapshot"))
				v[visible++] = v[i];
		}
	*list = v;
	*count = visible;
	return LVM_OK;
}

enum lvm_result lvm_scan(LUKS_READ *read, void *context, ULONGLONG size, struct lvm_volume **list, int *count)
{
	struct source s = { read, context, size, 0 };
	BYTE page[PAGE], *label = NULL, *at, *end;
	enum lvm_result rc = LVM_DAMAGED, why;
	char *text = NULL, *other;
	DWORD length = 0, other_length;
	ULONGLONG best = 0;
	int i, areas = 0, empty = 0, ignored = 0;

	*list = NULL;
	*count = 0;
	if (!read_bytes(&s, 0, page, sizeof(page)))
		return LVM_NONE;
	for (i = 0; i < 4 && !label; i++)
		if (!memcmp(page + i * SECTOR, "LABELONE", 8))
			label = page + i * SECTOR;
	if (!label)
		return LVM_NONE;
	if (U64(label + 8) != (ULONGLONG)(label - page) / SECTOR || memcmp(label + 24, "LVM2 001", 8) ||
	    crc(CRC_START, label + 20, SECTOR - 20) != U32(label + 16) || U32(label + 20) < 32 || U32(label + 20) > SECTOR - 40 - 32)
		return LVM_DAMAGED;
	at = label + U32(label + 20) + 40;	/* apres le nom unique et la taille */
	end = label + SECTOR;
	/* Les zones de donnees, puis les zones de description ; chaque liste finit par une zone vide */
	while (at + 16 <= end && U64(at))
		at += 16;
	at += 16;
	for (; at + 16 <= end && U64(at); at += 16) {
		if (areas == AREAS_MAX || U64(at) >= size || U64(at + 8) > size - U64(at)) {
			free(text);
			return LVM_DAMAGED;
		}
		s.area[areas].Start = U64(at);
		s.area[areas++].Length = U64(at + 8);
		s.areas = areas;
		other = read_text(&s, U64(at), U64(at + 8), &other_length, &why);
		if (!other) {
			if (why == LVM_UNFINISHED) {
				free(text);
				return why;
			}
			empty += why == LVM_OK;
			ignored += why == LVM_OTHER_DISK;
			continue;
		}
		{
			/* Le numero de version de chaque copie : la plus recente gagne */
			const char *seqno = strstr(other, "seqno = ");
			ULONGLONG version = seqno ? strtoull(seqno + 8, NULL, 10) : 0;

			if (!text || version > best) {
				free(text);
				text = other;
				length = other_length;
				best = version;
			} else {
				free(other);
			}
		}
	}
	if (!text)
		/* Sans aucune zone ici, la description est sur un autre disque du groupe */
		return ignored == areas ? LVM_OTHER_DISK : empty == areas ? LVM_OK : LVM_DAMAGED;

	{
		struct parser p = { text, text + length };
		struct node root = { 0 };

		p.nodes = calloc(NODES_MAX, sizeof(*p.nodes));
		if (p.nodes) {
			root.child = parse_section(&p, 0);
			if (!p.bad)
				rc = read_group(&s, label + U32(label + 20), &root, list, count);
			free(p.nodes);
		}
	}
	free(text);
	return rc;
}

BOOL lvm_read(void *map, ULONGLONG offset, void *data, DWORD size)
{
	const struct lvm_map *m = map;
	BYTE *to = data;
	DWORD i, part;

	for (i = 0; i < m->count && size; i++) {
		if (offset >= m->extent[i].Length) {
			offset -= m->extent[i].Length;
			continue;
		}
		part = (DWORD)min(size, m->extent[i].Length - offset);
		if (!m->read(m->context, m->extent[i].Start + offset, to, part))
			return FALSE;
		to += part;
		size -= part;
		offset = 0;
	}
	return !size;
}
