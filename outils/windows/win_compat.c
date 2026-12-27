/*
 * Fonctions Linux attendues par reiserfsprogs, ecrites pour Windows.
 * Licence : GPL v2, comme reiserfsprogs.
 */
#include "misc.h"
#undef vfprintf
#undef fprintf
#undef printf
#undef open
#define timeval win_timeval	/* deja defini dans win_compat.h */
#include <windows.h>
#undef timeval
#include <bcrypt.h>

/* Les outils n'acceptent pour l'instant que des images : jamais un disque ni un volume. */
static int is_image(const char *name)
{
	struct stat st;
	DWORD attributes;

	if (!strncmp(name, "\\\\.\\", 4) || !strncmp(name, "\\\\?\\", 4) ||
	    !strncmp(name, "//./", 4) || !strncmp(name, "//?/", 4))
		return 0;
	attributes = GetFileAttributesA(name);
	if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DEVICE))
		return 0;
	return stat(name, &st) == 0 && S_ISREG(st.st_mode);
}

int win_open(const char *name, int flags, ...)
{
	if (!is_image(name)) {
		fprintf(stderr, "'%s' n'est pas un fichier image / is not an image file.\n", name);
		errno = EACCES;
		return -1;
	}
	return _open(name, flags | _O_BINARY, _S_IREAD | _S_IWRITE);
}

unsigned long count_blocks(const char *filename, int blocksize)
{
	struct stat st;
	__u64 blocks;

	if (!is_image(filename) || stat(filename, &st))
		return 0;
	/* Comme sous Linux : multiple de 64 Kio. */
	blocks = (__u64)st.st_size / 65536 * 65536 / blocksize;
	if (blocks > 0xffffffffULL)
		die("count_blocks: image too large");
	return (unsigned long)blocks;
}

int misc_device_mounted(const char *device)
{
	(void)device;
	return MF_NOT_MOUNTED;
}

int prepare_dma_check(dma_info_t *dma_info) { (void)dma_info; return 1; }
int get_dma_info(dma_info_t *dma_info) { (void)dma_info; return -1; }
void clean_after_dma_check(int fd, dma_info_t *dma_info) { (void)fd; (void)dma_info; }

int win_vfprintf(FILE *stream, const char *fmt, va_list args)
{
	int total = 0;

	while (*fmt) {
		const char *start = fmt;
		char spec[64];
		int n = 0, len, size = 0, stars[2], nstars = 0;
		struct printf_info info = { 0, 0 };

		if (*fmt != '%') {
			while (*fmt && *fmt != '%')
				fmt++;
			total += (int)fwrite(start, 1, fmt - start, stream);
			continue;
		}
		spec[n++] = *fmt++;
		while (*fmt && strchr("-+ #0", *fmt)) {
			if (*fmt == '-')
				info.left = 1;
			if (n < 40)
				spec[n++] = *fmt;
			fmt++;
		}
		while (*fmt && strchr("0123456789.*", *fmt)) {
			if (*fmt == '*')
				stars[nstars++ & 1] = va_arg(args, int);
			else if (*fmt >= '0' && *fmt <= '9' && !memchr(spec, '.', n))
				info.width = info.width * 10 + *fmt - '0';
			if (n < 40)
				spec[n++] = *fmt;
			fmt++;
		}
		while (*fmt && strchr("hlLqzjt", *fmt)) {
			size += *fmt == 'L' || *fmt == 'q' || *fmt == 'z' || *fmt == 'j' || *fmt == 't' ? 2 :
			    *fmt == 'l' ? 1 : 0;
			fmt++;
		}
		if (!*fmt)
			break;
		if (strchr("KkHbyMU", *fmt)) {
			const void *slot;
			const void *arg;
			int mode;
			if (*fmt == 'M') {
				mode = va_arg(args, int);
				arg = &mode;
			} else {
				slot = va_arg(args, const void *);
				arg = &slot;
			}
			len = win_custom_printf(stream, *fmt++, &info, &arg);
			total += len > 0 ? len : 0;
			continue;
		}
#define EMIT(value) (nstars == 0 ? fprintf(stream, spec, value) : \
		     nstars == 1 ? fprintf(stream, spec, stars[0], value) : \
		     fprintf(stream, spec, stars[0], stars[1], value))
		if (*fmt == '%') {
			fputc('%', stream);
			fmt++;
			total++;
			continue;
		}
		if (strchr("diouxXc", *fmt)) {
			if (size >= 2) {
				spec[n++] = 'l';
				spec[n++] = 'l';
			}
			spec[n++] = *fmt++;
			spec[n] = 0;
			len = size >= 2 ? EMIT(va_arg(args, __int64)) : EMIT(va_arg(args, int));
		} else if (strchr("eEfFgGaA", *fmt)) {
			spec[n++] = *fmt++;
			spec[n] = 0;
			len = EMIT(va_arg(args, double));
		} else {
			spec[n++] = *fmt++;
			spec[n] = 0;
			len = EMIT(va_arg(args, void *));
		}
		total += len > 0 ? len : 0;
	}
	return total;
}

int win_fprintf(FILE *stream, const char *fmt, ...)
{
	va_list args;
	int len;
	va_start(args, fmt);
	len = win_vfprintf(stream, fmt, args);
	va_end(args);
	return len;
}

int win_printf(const char *fmt, ...)
{
	va_list args;
	int len;
	va_start(args, fmt);
	len = win_vfprintf(stdout, fmt, args);
	va_end(args);
	return len;
}

int vasprintf(char **out, const char *fmt, va_list args)
{
	char converted[512];
	va_list copy;
	int len;
	size_t i, j = 0;

	/* %Lx de la bibliotheque GNU devient %llx. */
	for (i = 0; fmt[i] && j < sizeof(converted) - 3; i++) {
		if (fmt[i] == 'L' && i && strchr("%0123456789", fmt[i - 1]) && fmt[i + 1] && strchr("duxX", fmt[i + 1])) {
			converted[j++] = 'l';
			converted[j++] = 'l';
		} else
			converted[j++] = fmt[i];
	}
	converted[j] = 0;
	va_copy(copy, args);
	len = _vscprintf(converted, copy);
	va_end(copy);
	if (len < 0 || !(*out = malloc(len + 1)))
		return -1;
	return vsprintf(*out, converted, args);
}

int asprintf(char **out, const char *fmt, ...)
{
	va_list args;
	int len;
	va_start(args, fmt);
	len = vasprintf(out, fmt, args);
	va_end(args);
	return len;
}

ssize_t getline(char **line, size_t *size, FILE *stream)
{
	size_t used = 0;
	int c;

	while ((c = fgetc(stream)) != EOF) {
		if (used + 2 > *size) {
			char *bigger = realloc(*line, *size + 256);
			if (!bigger)
				return -1;
			*line = bigger;
			*size += 256;
		}
		(*line)[used++] = (char)c;
		if (c == '\n')
			break;
	}
	if (!used)
		return -1;
	(*line)[used] = 0;
	return (ssize_t)used;
}

char *optarg;
int optind = 1;

int getopt_long(int argc, char *const argv[], const char *shorts, const struct option *longs, int *index)
{
	static int pos;
	char **av = (char **)argv;
	const char *arg, *found;
	int i, first, needs;

	optarg = NULL;
	if (!pos) {
		/* Les options peuvent suivre le nom du volume, comme avec la bibliotheque GNU. */
		for (first = optind; first < argc && (argv[first][0] != '-' || !argv[first][1]); first++) ;
		if (first >= argc)
			return -1;
		if (first > optind) {
			char *moved = av[first];
			for (i = first; i > optind; i--)
				av[i] = av[i - 1];
			av[optind] = moved;
			/* L'argument de cette option suit aussi. */
			needs = 0;
			if (moved[1] == '-') {
				for (i = 0; longs[i].name; i++)
					if (!strcmp(longs[i].name, moved + 2))
						needs = longs[i].has_arg == required_argument;
			} else {
				found = strchr(shorts, moved[strlen(moved) - 1]);
				needs = found && found[1] == ':';
			}
			if (needs && first + 1 < argc) {
				char *value = av[first + 1];
				for (i = first + 1; i > optind + 1; i--)
					av[i] = av[i - 1];
				av[optind + 1] = value;
			}
		}
		arg = argv[optind];
		if (arg[1] == '-') {
			size_t len;
			optind++;
			if (!arg[2])
				return -1;
			found = strchr(arg, '=');
			len = found ? (size_t)(found - arg - 2) : strlen(arg + 2);
			for (i = 0; longs[i].name; i++) {
				if (strlen(longs[i].name) != len || strncmp(longs[i].name, arg + 2, len))
					continue;
				if (index)
					*index = i;
				if (longs[i].has_arg == required_argument) {
					if (found)
						optarg = (char *)found + 1;
					else if (optind < argc)
						optarg = argv[optind++];
					else
						return '?';
				} else if (found)
					return '?';
				if (longs[i].flag) {
					*longs[i].flag = longs[i].val;
					return 0;
				}
				return longs[i].val;
			}
			fprintf(stderr, "Option inconnue / unknown option: %s\n", arg);
			return '?';
		}
		pos = 1;
	}
	arg = argv[optind];
	i = arg[pos++];
	found = i == ':' ? NULL : strchr(shorts, i);
	if (found && found[1] == ':') {
		if (arg[pos])
			optarg = (char *)arg + pos;
		else if (optind + 1 < argc)
			optarg = argv[++optind];
		else
			found = NULL;
		optind++;
		pos = 0;
	} else if (!arg[pos]) {
		optind++;
		pos = 0;
	}
	if (!found) {
		fprintf(stderr, "Option inconnue / unknown option: -%c\n", i);
		return '?';
	}
	return i;
}

static void random_bytes(void *buffer, unsigned long size)
{
	if (BCryptGenRandom(NULL, buffer, size, BCRYPT_USE_SYSTEM_PREFERRED_RNG))
		die("random generator failed");
}

long random(void)
{
	long value;
	random_bytes(&value, sizeof(value));
	return value & 0x7fffffff;
}

void uuid_generate(unsigned char *uuid)
{
	random_bytes(uuid, 16);
	uuid[6] = (uuid[6] & 0x0f) | 0x40;
	uuid[8] = (uuid[8] & 0x3f) | 0x80;
}

int uuid_is_null(const unsigned char *uuid)
{
	int i;
	for (i = 0; i < 16; i++)
		if (uuid[i])
			return 0;
	return 1;
}

int uuid_parse(const char *text, unsigned char *uuid)
{
	int i;
	unsigned int byte;

	if (strlen(text) != 36)
		return -1;
	for (i = 0; i < 16; i++) {
		if (i == 4 || i == 6 || i == 8 || i == 10)
			if (*text++ != '-')
				return -1;
		if (!isxdigit((unsigned char)text[0]) || !isxdigit((unsigned char)text[1]))
			return -1;
		sscanf(text, "%2x", &byte);
		uuid[i] = (unsigned char)byte;
		text += 2;
	}
	return 0;
}

void uuid_unparse(const unsigned char *uuid, char *text)
{
	int i;
	for (i = 0; i < 16; i++)
		text += sprintf(text, i == 4 || i == 6 || i == 8 || i == 10 ? "-%02x" : "%02x", uuid[i]);
}

int gettimeofday(struct timeval *tv, void *zone)
{
	ULONGLONG ms = GetTickCount64();
	(void)zone;
	tv->tv_sec = (long)(ms / 1000);
	tv->tv_usec = (long)(ms % 1000) * 1000;
	return 0;
}
