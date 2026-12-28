/*
 * luks.c : retrouve la cle d'un volume LUKS1 ou LUKS2 a partir de son mot de passe.
 *
 * D'apres la description publique des deux formats : « LUKS On-Disk Format Specification » 1.2.3 et
 * « LUKS2 On-Disk Format Specification » 1.1. AES, les empreintes et PBKDF2 viennent de Windows (CNG),
 * Argon2 du code de reference (outils/argon2). Aucune fonction de chiffrement n'est ecrite ici.
 *
 * L'en-tete vient d'un disque inconnu : chaque nombre lu est borne avant de servir.
 * Rien n'est jamais ecrit sur le volume. Licence : GPL v2.
 */
#include "luks.h"
#include <bcrypt.h>
#include <stdlib.h>
#include <string.h>
#include "../argon2/argon2.h"

#ifndef BCRYPT_XTS_AES_ALGORITHM
#define BCRYPT_XTS_AES_ALGORITHM L"XTS-AES"
#endif

#define PAGE 4096
#define SECTOR 512
#define STRIPES 4000			/* seule valeur que cryptsetup ecrit */
#define JSON_MAX (4 * 1024 * 1024)	/* plus grand en-tete de la specification */
#define SLOTS 32
#define ARGON2_MEMORY_MAX (4u * 1024 * 1024)	/* Kio, limite de cryptsetup */

/* ------------------------------------------------------------------ nombres */

static ULONG be16(const BYTE *p) { return (ULONG)p[0] << 8 | p[1]; }
static ULONG be32(const BYTE *p) { return be16(p) << 16 | be16(p + 2); }
static ULONGLONG be64(const BYTE *p) { return (ULONGLONG)be32(p) << 32 | be32(p + 4); }

static BOOL same(const void *a, const void *b, size_t n)
{
	const BYTE *x = a, *y = b;
	BYTE d = 0;

	while (n--)
		d |= *x++ ^ *y++;
	return !d;
}

/* ------------------------------------------------------------------ empreintes */

struct hash {
	BCRYPT_ALG_HANDLE plain, keyed;
	DWORD size;
};

static void hash_close(struct hash *h)
{
	if (h->plain)
		BCryptCloseAlgorithmProvider(h->plain, 0);
	if (h->keyed)
		BCryptCloseAlgorithmProvider(h->keyed, 0);
	memset(h, 0, sizeof(*h));
}

static enum luks_result hash_open(struct hash *h, const char *name)
{
	static const struct { const char *name; const WCHAR *id; } known[] = {
		{ "sha1", BCRYPT_SHA1_ALGORITHM }, { "sha256", BCRYPT_SHA256_ALGORITHM },
		{ "sha384", BCRYPT_SHA384_ALGORITHM }, { "sha512", BCRYPT_SHA512_ALGORITHM },
	};
	DWORD n;
	int i;

	memset(h, 0, sizeof(*h));
	for (i = 0; i < _countof(known); i++) {
		if (_stricmp(known[i].name, name))
			continue;
		if (BCryptOpenAlgorithmProvider(&h->plain, known[i].id, NULL, 0) ||
		    BCryptOpenAlgorithmProvider(&h->keyed, known[i].id, NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG) ||
		    BCryptGetProperty(h->plain, BCRYPT_HASH_LENGTH, (PUCHAR)&h->size, sizeof(h->size), &n, 0)) {
			hash_close(h);
			return LUKS_SYSTEM;
		}
		return LUKS_OK;
	}
	return LUKS_HASH;
}

static BOOL hash_two(const struct hash *h, const void *a, DWORD na, const void *b, DWORD nb, BYTE *out)
{
	BCRYPT_HASH_HANDLE d;
	BOOL ok;

	if (BCryptCreateHash(h->plain, &d, NULL, 0, NULL, 0, 0))
		return FALSE;
	ok = !BCryptHashData(d, (PUCHAR)a, na, 0) && (!nb || !BCryptHashData(d, (PUCHAR)b, nb, 0)) &&
	    !BCryptFinishHash(d, out, h->size, 0);
	BCryptDestroyHash(d);
	return ok;
}

static BOOL pbkdf2(const struct hash *h, const void *password, DWORD length, const BYTE *salt, DWORD salt_size,
		   ULONG iterations, BYTE *out, DWORD size)
{
	return iterations && !BCryptDeriveKeyPBKDF2(h->keyed, (PUCHAR)password, length, (PUCHAR)salt, salt_size,
						     iterations, out, size, 0);
}

/* ------------------------------------------------------------------ dechiffrement */

/* Nom de cryptsetup, « aes-xts-plain64 », vers le notre. 0 : inconnu. */
static ULONG cipher_id(const char *name, ULONG key_size, ULONGLONG size)
{
	if (!strcmp(name, "aes-xts-plain64") || (!strcmp(name, "aes-xts-plain") && size / SECTOR <= 0xffffffff))
		return key_size == 32 || key_size == 64 ? RFSD_LUKS_XTS : 0;
	if (!strcmp(name, "aes-cbc-essiv:sha256"))
		return key_size == 16 || key_size == 24 || key_size == 32 ? RFSD_LUKS_CBC_ESSIV : 0;
	return 0;
}

struct cipher {
	BCRYPT_ALG_HANDLE algorithm, ecb;
	BCRYPT_KEY_HANDLE key, essiv;
	ULONG id, unit;
};

static void cipher_close(struct cipher *c)
{
	if (c->key)
		BCryptDestroyKey(c->key);
	if (c->essiv)
		BCryptDestroyKey(c->essiv);
	if (c->algorithm)
		BCryptCloseAlgorithmProvider(c->algorithm, 0);
	if (c->ecb)
		BCryptCloseAlgorithmProvider(c->ecb, 0);
	memset(c, 0, sizeof(*c));
}

static BOOL cipher_open(struct cipher *c, ULONG id, const BYTE *key, ULONG size, ULONG unit)
{
	struct hash h = { 0 };
	BYTE digest[32];
	BOOL ok;

	memset(c, 0, sizeof(*c));
	c->id = id;
	c->unit = unit;
	if (id == RFSD_LUKS_XTS) {
		ok = !BCryptOpenAlgorithmProvider(&c->algorithm, BCRYPT_XTS_AES_ALGORITHM, NULL, 0) &&
		    !BCryptGenerateSymmetricKey(c->algorithm, &c->key, NULL, 0, (PUCHAR)key, size, 0) &&
		    !BCryptSetProperty(c->key, BCRYPT_MESSAGE_BLOCK_LENGTH, (PUCHAR)&unit, sizeof(unit), 0);
	} else {
		ok = hash_open(&h, "sha256") == LUKS_OK && hash_two(&h, key, size, NULL, 0, digest) &&
		    !BCryptOpenAlgorithmProvider(&c->algorithm, BCRYPT_AES_ALGORITHM, NULL, 0) &&
		    !BCryptSetProperty(c->algorithm, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_CBC, sizeof(BCRYPT_CHAIN_MODE_CBC), 0) &&
		    !BCryptGenerateSymmetricKey(c->algorithm, &c->key, NULL, 0, (PUCHAR)key, size, 0) &&
		    !BCryptOpenAlgorithmProvider(&c->ecb, BCRYPT_AES_ALGORITHM, NULL, 0) &&
		    !BCryptSetProperty(c->ecb, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB, sizeof(BCRYPT_CHAIN_MODE_ECB), 0) &&
		    !BCryptGenerateSymmetricKey(c->ecb, &c->essiv, NULL, 0, digest, sizeof(digest), 0);
		hash_close(&h);
		SecureZeroMemory(digest, sizeof(digest));
	}
	if (!ok)
		cipher_close(c);
	return ok;
}

/* sector : numero du premier secteur, toujours compte en unites de 512 octets. */
static BOOL cipher_decrypt(struct cipher *c, ULONGLONG sector, BYTE *data, DWORD size)
{
	ULONGLONG iv[2];
	DWORD at, n;

	for (at = 0; at < size; at += c->unit, sector += c->unit / SECTOR) {
		iv[0] = sector;
		iv[1] = 0;
		if (c->essiv && BCryptEncrypt(c->essiv, (PUCHAR)iv, 16, NULL, NULL, 0, (PUCHAR)iv, 16, &n, 0))
			return FALSE;
		if (BCryptDecrypt(c->key, data + at, c->unit, NULL, (PUCHAR)iv, c->id == RFSD_LUKS_XTS ? 8 : 16,
				  data + at, c->unit, &n, 0) || n != c->unit)
			return FALSE;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ cle d'un emplacement */

static BOOL read_area(LUKS_READ *read, void *context, ULONGLONG size, ULONGLONG offset, BYTE **data, DWORD length)
{
	ULONGLONG start = offset & ~(ULONGLONG)(PAGE - 1), end = (offset + length + PAGE - 1) & ~(ULONGLONG)(PAGE - 1);
	BYTE *b;

	*data = NULL;
	if (offset > size || length > size - offset)
		return FALSE;
	end = min(end, size);		/* le dernier morceau d'un volume peut etre plus court */
	b = malloc((size_t)(end - start));
	if (!b || !read(context, start, b, (DWORD)(end - start))) {
		free(b);
		return FALSE;
	}
	memmove(b, b + (offset - start), length);
	*data = b;
	return TRUE;
}

/* « Anti-forensic splitter » de LUKS : la cle est repartie sur toutes les tranches. */
static BOOL merge(const struct hash *h, const BYTE *split, DWORD size, DWORD stripes, BYTE *key)
{
	BYTE digest[64], number[4];
	DWORD i, j, at, n;

	memset(key, 0, size);
	for (i = 0; i < stripes; i++) {
		for (j = 0; j < size; j++)
			key[j] ^= split[i * size + j];
		if (i == stripes - 1)
			break;
		for (at = 0, j = 0; at < size; at += n, j++) {
			n = min(h->size, size - at);
			number[0] = (BYTE)(j >> 24);
			number[1] = (BYTE)(j >> 16);
			number[2] = (BYTE)(j >> 8);
			number[3] = (BYTE)j;
			if (!hash_two(h, number, 4, key + at, n, digest))
				return FALSE;
			memcpy(key + at, digest, n);
		}
	}
	SecureZeroMemory(digest, sizeof(digest));
	return TRUE;
}

struct slot {
	ULONGLONG area;			/* place de la cle repartie */
	ULONG key_size, stripes;
	ULONG cipher, cipher_key;	/* de cette place */
	const char *split_hash, *hash;	/* empreintes de la repartition et de PBKDF2 */
	int argon2;			/* -1 : PBKDF2, sinon argon2_type */
	ULONG iterations, memory, cpus;
	BYTE salt[64];
	ULONG salt_size;
};

/* La cle rendue n'est pas encore verifiee : un mauvais mot de passe donne une cle fausse. */
static enum luks_result open_slot(LUKS_READ *read, void *context, ULONGLONG size, const struct slot *s,
				  const void *password, DWORD length, BYTE *key)
{
	struct hash h = { 0 };
	struct cipher c = { 0 };
	BYTE derived[RFSD_LUKS_KEY_MAX], *split = NULL;
	DWORD n = s->key_size * s->stripes, padded = (n + SECTOR - 1) & ~(SECTOR - 1);
	enum luks_result rc;
	int e;

	if (s->argon2 < 0) {
		rc = hash_open(&h, s->hash);
		if (!rc && !pbkdf2(&h, password, length, s->salt, s->salt_size, s->iterations, derived, s->cipher_key))
			rc = LUKS_SYSTEM;
		hash_close(&h);
	} else {
		e = argon2_hash(s->iterations, s->memory, s->cpus, password, length, s->salt, s->salt_size,
				derived, s->cipher_key, NULL, 0, (argon2_type)s->argon2, ARGON2_VERSION_13);
		rc = !e ? LUKS_OK : e == ARGON2_MEMORY_ALLOCATION_ERROR ? LUKS_MEMORY :
		    e == ARGON2_THREAD_FAIL ? LUKS_SYSTEM : LUKS_DAMAGED;
	}
	if (!rc)
		rc = hash_open(&h, s->split_hash);
	if (!rc && !read_area(read, context, size, s->area, &split, padded))
		rc = LUKS_READ_ERROR;
	if (!rc && (!cipher_open(&c, s->cipher, derived, s->cipher_key, SECTOR) || !cipher_decrypt(&c, 0, split, padded) ||
		    !merge(&h, split, s->key_size, s->stripes, key)))
		rc = LUKS_SYSTEM;
	if (split) {
		SecureZeroMemory(split, padded);
		free(split);
	}
	SecureZeroMemory(derived, sizeof(derived));
	cipher_close(&c);
	hash_close(&h);
	return rc;
}

/* ------------------------------------------------------------------ LUKS1 */

static enum luks_result unlock1(LUKS_READ *read, void *context, ULONGLONG size, const BYTE *h,
				const void *password, DWORD length, RFSD_LUKS_KEY *key)
{
	char cipher[72], hash[33], mode[33];
	enum luks_result rc, worst = LUKS_BAD_PASSWORD;
	struct hash d;
	struct slot s;
	BYTE digest[20];
	int i;

	memcpy(cipher, h + 8, 32);
	cipher[32] = 0;
	memcpy(mode, h + 40, 32);
	mode[32] = 0;
	memcpy(hash, h + 72, 32);
	hash[32] = 0;
	strcat_s(cipher, sizeof(cipher), "-");
	strcat_s(cipher, sizeof(cipher), mode);

	key->SectorSize = SECTOR;
	key->KeySize = be32(h + 108);
	key->Offset = (ULONGLONG)be32(h + 104) * SECTOR;
	key->FirstSector = 0;
	if (!key->Offset)
		return LUKS_DETACHED;
	if (key->Offset >= size)
		return LUKS_DAMAGED;
	key->Length = size - key->Offset;
	key->Cipher = cipher_id(cipher, key->KeySize, key->Length);
	if (!key->Cipher)
		return LUKS_CIPHER;
	rc = hash_open(&d, hash);
	if (rc)
		return rc;
	for (i = 0; i < 8; i++) {
		const BYTE *k = h + 208 + 48 * i;

		if (be32(k) != 0x00AC71F3)
			continue;
		memset(&s, 0, sizeof(s));
		s.area = (ULONGLONG)be32(k + 40) * SECTOR;
		s.stripes = be32(k + 44);
		s.key_size = s.cipher_key = key->KeySize;
		s.cipher = key->Cipher;
		s.split_hash = s.hash = hash;
		s.argon2 = -1;
		s.iterations = be32(k + 4);
		s.salt_size = 32;
		memcpy(s.salt, k + 8, 32);
		rc = s.stripes == STRIPES && s.iterations ? open_slot(read, context, size, &s, password, length, key->Key) : LUKS_DAMAGED;
		if (!rc && !pbkdf2(&d, key->Key, key->KeySize, h + 132, 32, be32(h + 164), digest, sizeof(digest)))
			rc = LUKS_SYSTEM;
		if (!rc && same(digest, h + 112, sizeof(digest))) {
			hash_close(&d);
			return LUKS_OK;
		}
		if (rc)
			worst = rc;
	}
	hash_close(&d);
	return worst;
}

/* ------------------------------------------------------------------ JSON de LUKS2 */

/*
 * Lecture directe dans le texte : une valeur est un pointeur sur son premier caractere. Le texte finit par un zero
 * et a ete verifie par json_skip avant toute recherche.
 */
#define DEPTH 32

static const char *blank(const char *p)
{
	while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
		p++;
	return p;
}

/* Rend ce qui suit la valeur, ou NULL si elle est mal formee. */
static const char *json_skip(const char *p, int depth)
{
	char end;

	p = blank(p);
	if (*p == '"') {
		for (p++; *p != '"'; p++) {
			if (*p == '\\')
				p++;
			if (!*p)
				return NULL;
		}
		return p + 1;
	}
	if (*p == '{' || *p == '[') {
		if (!depth)
			return NULL;
		end = *p == '{' ? '}' : ']';
		p = blank(p + 1);
		if (*p == end)
			return p + 1;
		for (;;) {
			if (end == '}') {
				p = blank(p);
				if (*p != '"' || !(p = json_skip(p, 0)))
					return NULL;
				p = blank(p);
				if (*p++ != ':')
					return NULL;
			}
			p = json_skip(p, depth - 1);
			if (!p)
				return NULL;
			p = blank(p);
			if (*p == end)
				return p + 1;
			if (*p++ != ',')
				return NULL;
		}
	}
	if (*p == '-' || (*p >= '0' && *p <= '9') || *p == 't' || *p == 'f' || *p == 'n') {
		while (*p == '-' || *p == '+' || *p == '.' || (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || *p == 'E')
			p++;
		return p;
	}
	return NULL;
}

/* Element suivant d'un objet ou d'un tableau ; at part de l'accolade. name : la cle, dans un objet. */
static const char *json_next(const char **at, const char **name)
{
	const char *p = blank(*at), *value;
	BOOL object;

	if (*p == '{' || *p == '[')
		object = *p == '{';
	else if (*p == ',')
		object = name != NULL;
	else
		return NULL;
	p = blank(p + 1);
	if (*p == '}' || *p == ']')
		return NULL;
	if (object) {
		if (name)
			*name = p + 1;
		p = blank(json_skip(p, 0)) + 1;
	}
	value = blank(p);
	*at = json_skip(value, DEPTH);
	return *at ? value : NULL;
}

static BOOL text_is(const char *p, const char *text)
{
	size_t n = strlen(text);

	return !strncmp(p, text, n) && p[n] == '"';
}

static const char *json_get(const char *object, const char *key)
{
	const char *at = object, *name, *value;

	if (!object || *blank(object) != '{')
		return NULL;
	while ((value = json_next(&at, &name)) != NULL)
		if (text_is(name, key))
			return value;
	return NULL;
}

/* Les textes utiles de LUKS2 n'ont pas de caractere echappe : les autres sont refuses. */
static BOOL json_text(const char *object, const char *key, char *out, size_t size)
{
	const char *p = json_get(object, key);
	size_t n;

	*out = 0;
	if (!p || *p != '"')
		return FALSE;
	n = strcspn(++p, "\"\\");
	if (p[n] != '"' || n >= size)
		return FALSE;
	memcpy(out, p, n);
	out[n] = 0;
	return TRUE;
}

/* Un nombre, ecrit tel quel ou entre guillemets. */
static BOOL json_number(const char *object, const char *key, ULONGLONG *out)
{
	const char *p = json_get(object, key);
	ULONGLONG v = 0;

	*out = 0;
	if (!p)
		return FALSE;
	if (*p == '"')
		p++;
	if (*p < '0' || *p > '9')
		return FALSE;
	for (; *p >= '0' && *p <= '9'; p++) {
		if (v > (~0ULL - 9) / 10)
			return FALSE;
		v = v * 10 + (*p - '0');
	}
	*out = v;
	return *p == '"' || *p == ',' || *p == '}' || *p == ']' || *blank(p) != *p;
}

static BOOL json_ulong(const char *object, const char *key, ULONG *out)
{
	ULONGLONG v;
	BOOL ok = json_number(object, key, &v) && v <= 0xffffffff;

	*out = ok ? (ULONG)v : 0;
	return ok;
}

/* Le tableau de textes contient-il ce nom, lui-meme pris dans le JSON (fini par un guillemet) ? */
static BOOL json_lists(const char *array, const char *name)
{
	const char *at = array, *value;
	size_t n = strcspn(name, "\"") + 1;

	while (array && *blank(array) == '[' && (value = json_next(&at, NULL)) != NULL)
		if (*value == '"' && !strncmp(value + 1, name, n))
			return TRUE;
	return FALSE;
}

static BOOL base64(const char *object, const char *key, BYTE *out, ULONG size, ULONG *length)
{
	static const char set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	const char *p = json_get(object, key), *c;
	ULONG v = 0, bits = 0, n = 0;

	*length = 0;
	if (!p || *p++ != '"')
		return FALSE;
	for (; *p && *p != '"' && *p != '='; p++) {
		if (*p == '\\' && p[1] == '/')		/* json-c ecrit « \/ » */
			p++;
		c = strchr(set, *p);
		if (!c)
			return FALSE;
		v = v << 6 | (ULONG)(c - set);
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			if (n == size)
				return FALSE;
			out[n++] = (BYTE)(v >> bits);
		}
	}
	*length = n;
	return n > 0;
}

/* ------------------------------------------------------------------ LUKS2 */

/* Une des deux copies de l'en-tete, verifiee. Le texte JSON rendu est a liberer. */
static char *header2(LUKS_READ *read, void *context, ULONGLONG size, ULONGLONG offset, ULONGLONG *sequence, ULONGLONG *area)
{
	BYTE first[PAGE], digest[64], *b;
	char algorithm[33], *text = NULL;
	struct hash h;
	ULONGLONG length;

	if (offset + PAGE > size || !read(context, offset, first, PAGE) ||
	    memcmp(first, offset ? "SKUL\xBA\xBE" : "LUKS\xBA\xBE", 6) || be16(first + 6) != 2)
		return NULL;
	length = be64(first + 8);
	if (length < 2 * PAGE || length > JSON_MAX || length % PAGE || be64(first + 256) != offset || offset + length > size)
		return NULL;
	b = malloc((size_t)length + 1);
	if (!b)
		return NULL;
	memcpy(algorithm, first + 72, 32);
	algorithm[32] = 0;
	if (read(context, offset, b, (DWORD)length) && !hash_open(&h, algorithm)) {
		memcpy(digest, b + 448, 64);
		memset(b + 448, 0, 64);
		if (hash_two(&h, b, (DWORD)length, NULL, 0, first) && same(first, digest, h.size)) {
			b[length] = 0;
			if (json_skip((char *)b + PAGE, DEPTH) && *blank((char *)b + PAGE) == '{') {
				memmove(b, b + PAGE, (size_t)length - PAGE + 1);
				text = (char *)b;
				*sequence = be64(first + 16);
			}
		}
		hash_close(&h);
	}
	if (!text) {
		free(b);
		return NULL;
	}
	*area = length;
	return text;
}

/* La copie valide la plus recente. */
static char *find2(LUKS_READ *read, void *context, ULONGLONG size)
{
	ULONGLONG at, sequence[2] = { 0 }, length;
	char *a, *b = NULL;

	a = header2(read, context, size, 0, &sequence[0], &length);
	/* Sans la premiere, la longueur est inconnue : la seconde ne peut etre qu'a l'une de ces places. */
	for (at = 16384; !b && at <= JSON_MAX; at *= 2)
		if (!a || at == length)
			b = header2(read, context, size, at, &sequence[1], &length);
	if (a && b && sequence[1] > sequence[0]) {
		free(a);
		return b;
	}
	if (a) {
		free(b);
		return a;
	}
	return b;
}

static enum luks_result slot2(const char *slot, ULONGLONG size, struct slot *s, char names[3][72])
{
	const char *af = json_get(slot, "af"), *area = json_get(slot, "area"), *kdf = json_get(slot, "kdf");
	ULONGLONG priority;
	char type[32];

	memset(s, 0, sizeof(*s));
	if (json_number(slot, "priority", &priority) && !priority)
		return LUKS_NOT_LUKS;		/* a n'essayer que sur demande */
	if (!json_text(slot, "type", type, sizeof(type)))
		return LUKS_DAMAGED;
	if (strcmp(type, "luks2"))
		return LUKS_NOT_LUKS;		/* emplacement du rechiffrement : pas un mot de passe */
	if (!json_ulong(slot, "key_size", &s->key_size) || !json_text(af, "type", type, sizeof(type)) || strcmp(type, "luks1") ||
	    !json_ulong(af, "stripes", &s->stripes) || s->stripes != STRIPES || !json_text(af, "hash", names[0], 72) ||
	    !json_text(area, "type", type, sizeof(type)) || strcmp(type, "raw") || !json_number(area, "offset", &s->area) ||
	    !json_ulong(area, "key_size", &s->cipher_key) || !json_text(area, "encryption", names[1], 72) ||
	    !json_text(kdf, "type", type, sizeof(type)) || !base64(kdf, "salt", s->salt, sizeof(s->salt), &s->salt_size))
		return LUKS_DAMAGED;
	if (!s->key_size || s->key_size > RFSD_LUKS_KEY_MAX)
		return LUKS_CIPHER;
	s->cipher = cipher_id(names[1], s->cipher_key, size);
	if (!s->cipher)
		return LUKS_CIPHER;
	s->split_hash = names[0];
	s->hash = names[2];
	if (!strcmp(type, "pbkdf2")) {
		s->argon2 = -1;
		return json_text(kdf, "hash", names[2], 72) && json_ulong(kdf, "iterations", &s->iterations) && s->iterations ?
		    LUKS_OK : LUKS_DAMAGED;
	}
	s->argon2 = !strcmp(type, "argon2id") ? Argon2_id : !strcmp(type, "argon2i") ? Argon2_i : -1;
	if (s->argon2 < 0)
		return LUKS_UNSUPPORTED;
	return json_ulong(kdf, "time", &s->iterations) && json_ulong(kdf, "memory", &s->memory) && json_ulong(kdf, "cpus", &s->cpus) &&
	    s->iterations && s->memory <= ARGON2_MEMORY_MAX && s->cpus && s->cpus <= 64 ? LUKS_OK : LUKS_DAMAGED;
}

/* La cle est la bonne si une empreinte rattachee a cet emplacement et aux donnees la reconnait. */
static enum luks_result digest2(const char *json, const char *slot, const char *segment, const BYTE *key, ULONG size)
{
	const char *at = json_get(json, "digests"), *name, *d;
	BYTE salt[64], wanted[64], digest[64];
	ULONG salt_size, digest_size, iterations;
	char text[32];
	struct hash h;
	enum luks_result rc;

	while (at && (d = json_next(&at, &name)) != NULL) {
		if (!json_lists(json_get(d, "keyslots"), slot) || !json_lists(json_get(d, "segments"), segment))
			continue;
		if (!json_text(d, "type", text, sizeof(text)) || strcmp(text, "pbkdf2") || !json_text(d, "hash", text, sizeof(text)) ||
		    !json_ulong(d, "iterations", &iterations) || !base64(d, "salt", salt, sizeof(salt), &salt_size) ||
		    !base64(d, "digest", wanted, sizeof(wanted), &digest_size) || digest_size < 16)
			return LUKS_DAMAGED;
		rc = hash_open(&h, text);
		if (rc)
			return rc;
		if (!pbkdf2(&h, key, size, salt, salt_size, iterations, digest, digest_size))
			rc = LUKS_SYSTEM;
		hash_close(&h);
		return rc ? rc : same(digest, wanted, digest_size) ? LUKS_OK : LUKS_BAD_PASSWORD;
	}
	return LUKS_NOT_LUKS;		/* cle sans rapport avec les donnees */
}

static enum luks_result unlock2(LUKS_READ *read, void *context, ULONGLONG size, const char *json,
				const void *password, DWORD length, RFSD_LUKS_KEY *key)
{
	const char *at, *name, *value, *segment = NULL, *segment_name = NULL;
	char text[72], names[3][72];
	enum luks_result rc, worst = LUKS_BAD_PASSWORD;
	struct slot s;
	int count = 0;

	/* Une exigence inconnue interdit de toucher au volume, d'apres la specification. */
	value = json_get(json_get(json_get(json, "config"), "requirements"), "mandatory");
	for (at = value; at && *at == '[' && (value = json_next(&at, NULL)) != NULL; )
		return *value == '"' && !strncmp(value + 1, "online-reencrypt", 16) ? LUKS_REENCRYPT : LUKS_UNSUPPORTED;

	at = json_get(json, "segments");
	while (at && (value = json_next(&at, &name)) != NULL) {
		if (json_get(value, "flags"))
			return LUKS_REENCRYPT;		/* segments de travail du rechiffrement */
		segment = value;
		segment_name = name;
		count++;
	}
	if (!count)
		return LUKS_DETACHED;
	if (count > 1)
		return LUKS_REENCRYPT;
	if (json_get(segment, "integrity"))
		return LUKS_INTEGRITY;
	if (!json_text(segment, "type", text, sizeof(text)))
		return LUKS_DAMAGED;
	if (strcmp(text, "crypt"))
		return LUKS_CIPHER;			/* disque qui chiffre lui-meme (Opal) */
	if (!json_number(segment, "offset", &key->Offset) || !json_number(segment, "iv_tweak", &key->FirstSector) ||
	    !json_ulong(segment, "sector_size", &key->SectorSize))
		return LUKS_DAMAGED;
	if (!key->Offset)
		return LUKS_DETACHED;
	if (key->SectorSize < SECTOR || key->SectorSize > PAGE || (key->SectorSize & (key->SectorSize - 1)) ||
	    key->Offset % PAGE || key->Offset >= size)
		return LUKS_DAMAGED;
	key->Length = size - key->Offset;
	if (json_text(segment, "size", text, sizeof(text)) && strcmp(text, "dynamic")) {
		ULONGLONG fixed;

		if (!json_number(segment, "size", &fixed) || !fixed || fixed > key->Length)
			return LUKS_DAMAGED;
		key->Length = fixed;
	}
	key->Length -= key->Length % key->SectorSize;
	if (!json_text(segment, "encryption", text, sizeof(text)))
		return LUKS_DAMAGED;

	at = json_get(json, "keyslots");
	for (count = 0; at && count < SLOTS && (value = json_next(&at, &name)) != NULL; count++) {
		rc = slot2(value, size, &s, names);
		if (rc == LUKS_NOT_LUKS)
			continue;
		if (!rc) {
			key->KeySize = s.key_size;
			key->Cipher = cipher_id(text, s.key_size, key->Length);
			if (!key->Cipher)
				rc = LUKS_CIPHER;
		}
		if (!rc)
			rc = open_slot(read, context, size, &s, password, length, key->Key);
		if (!rc)
			rc = digest2(json, name, segment_name, key->Key, key->KeySize);
		if (!rc)
			return LUKS_OK;
		if (rc != LUKS_BAD_PASSWORD && rc != LUKS_NOT_LUKS)
			worst = rc;
	}
	return worst;
}

/* ------------------------------------------------------------------ */

enum luks_result luks_unlock(LUKS_READ *read, void *context, ULONGLONG size,
			     const void *password, DWORD length, RFSD_LUKS_KEY *key)
{
	enum luks_result rc;
	BYTE first[PAGE];
	char *json;

	memset(key, 0, sizeof(*key));
	if (size < 2 * PAGE || !read(context, 0, first, PAGE))
		return LUKS_READ_ERROR;
	if (!memcmp(first, "LUKS\xBA\xBE", 6) && be16(first + 6) == 1) {
		rc = unlock1(read, context, size, first, password, length, key);
	} else {
		json = find2(read, context, size);
		if (json) {
			rc = unlock2(read, context, size, json, password, length, key);
			free(json);
		} else {
			rc = memcmp(first, "LUKS\xBA\xBE", 6) ? LUKS_NOT_LUKS : LUKS_DAMAGED;
		}
	}
	if (rc)
		SecureZeroMemory(key, sizeof(*key));
	return rc;
}

BOOL luks_read(LUKS_READ *read, void *context, const RFSD_LUKS_KEY *key, ULONGLONG offset, void *data, DWORD size)
{
	ULONGLONG start = key->Offset + offset;
	struct cipher c;
	BYTE *b;
	BOOL ok;

	if (offset > key->Length || size > key->Length - offset || !cipher_open(&c, key->Cipher, key->Key, key->KeySize, key->SectorSize))
		return FALSE;
	/* Un volume LUKS1 peut commencer ailleurs que sur un multiple de 4096. */
	ok = read_area(read, context, key->Offset + key->Length, start, &b, size) || (b = NULL, FALSE);
	if (ok) {
		memcpy(data, b, size);
		free(b);
		ok = cipher_decrypt(&c, key->FirstSector + offset / SECTOR, data, size);
	}
	cipher_close(&c);
	return ok;
}
