/*
 * Compatibilite Windows pour reiserfsprogs, incluse d'office (/FI) dans chaque fichier.
 * Licence : GPL v2, comme reiserfsprogs.
 */
#ifndef RFSD_WIN_COMPAT_H
#define RFSD_WIN_COMPAT_H

#define _CRT_SECURE_NO_WARNINGS
#define _CRT_NONSTDC_NO_WARNINGS
#define _CRT_RAND_S
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <malloc.h>
#include <errno.h>
#include <time.h>
#include <signal.h>
#include <../ucrt/io.h>	/* pas include/io.h de reiserfsprogs */
#include <fcntl.h>
#include <process.h>
#include <sys/types.h>
#include <sys/stat.h>

#define HAVE_LIBUUID 1
#define HAVE_UUID_UUID_H 1
#define VERSION "3.6.27"

typedef unsigned char __u8;
typedef unsigned short __u16, __le16;
typedef unsigned int __u32, __le32;
typedef unsigned __int64 __u64, __le64;
typedef int __s32;
typedef __int64 __s64;
typedef __int64 loff_t, ssize_t;
typedef unsigned short mode_t;
typedef int (*__compar_fn_t)(const void *, const void *);
typedef __compar_fn_t comparison_fn_t;

#define __attribute__(x)
#define __bitwise
#define __force
typedef unsigned int __wsum;
#define __LITTLE_ENDIAN 1234
#define __BIG_ENDIAN 4321
#define __BYTE_ORDER __LITTLE_ENDIAN

/* x64 accepte les acces non alignes. */
#define get_unaligned(ptr) (*(ptr))
#define put_unaligned(val, ptr) ((void)(*(ptr) = (val)))

/* Fichiers : positions sur 64 bits, mode binaire, images ordinaires seulement. */
#define off_t __int64
#define stat _stat64
#define fstat _fstat64
#define lseek _lseeki64
int win_open(const char *name, int flags, ...);
#define open win_open
#define O_LARGEFILE 0
#define S_IFBLK 0x6000
#define S_IFLNK 0xA000
#define S_IFSOCK 0xC000
#ifndef S_IFIFO
#define S_IFIFO 0x1000
#endif
#define S_ISREG(m) (((m) & 0xF000) == S_IFREG)
#define S_ISDIR(m) (((m) & 0xF000) == S_IFDIR)
#define S_ISCHR(m) (((m) & 0xF000) == S_IFCHR)
#define S_ISBLK(m) (((m) & 0xF000) == S_IFBLK)
#define S_ISLNK(m) (((m) & 0xF000) == S_IFLNK)
#define S_ISFIFO(m) (((m) & 0xF000) == S_IFIFO)
#define S_ISSOCK(m) (((m) & 0xF000) == S_IFSOCK)
#define S_IRUSR 0400
#define S_IWUSR 0200
#define S_IXUSR 0100
#define S_IRWXU 0700
#define S_IRWXG 0070
#define S_IRWXO 0007
#define S_ISUID 04000
#define S_ISGID 02000
#define S_ISVTX 01000
#define major(d) ((int)((d) >> 8))
#define minor(d) ((int)((d) & 0xff))
#define MAJOR(d) major(d)
#define MINOR(d) minor(d)
#define SCSI_DISK0_MAJOR 8
#define SCSI_DISK1_MAJOR 65
#define SCSI_DISK7_MAJOR 71
#define SCSI_CDROM_MAJOR 11
#define IDE0_MAJOR 3
#define IDE1_MAJOR 22
#define IDE2_MAJOR 33
#define IDE3_MAJOR 34
#define IDE4_MAJOR 56
#define IDE5_MAJOR 57

/* Affichage : ajoute %Lu, %Lx et les formats propres a reiserfsprogs (%k, %K, %H...). */
struct printf_info { int width; int left; };
int win_vfprintf(FILE *stream, const char *fmt, va_list args);
int win_fprintf(FILE *stream, const char *fmt, ...);
int win_printf(const char *fmt, ...);
int win_custom_printf(FILE *stream, char spec, const struct printf_info *info, const void *const *args);
#define vfprintf win_vfprintf
#define fprintf win_fprintf
#define printf win_printf
int vasprintf(char **out, const char *fmt, va_list args);
int asprintf(char **out, const char *fmt, ...);
ssize_t getline(char **line, size_t *size, FILE *stream);

/* Options longues, comme getopt_long de la bibliotheque GNU. */
struct option { const char *name; int has_arg; int *flag; int val; };
enum { no_argument, required_argument, optional_argument };
extern char *optarg;
extern int optind;
int getopt_long(int argc, char *const argv[], const char *shorts, const struct option *longs, int *index);

void uuid_generate(unsigned char *uuid);
int uuid_is_null(const unsigned char *uuid);
int uuid_parse(const char *text, unsigned char *uuid);
void uuid_unparse(const unsigned char *uuid, char *text);

struct utsname { char release[32]; };
static __inline int uname(struct utsname *u) { strcpy(u->release, "2.4 (Windows)"); return 0; }

struct error_table;
struct et_list;
const char *error_message(long code);

struct rlimit { int cur, max; };
#define RLIM_INFINITY 0
#define RLIMIT_FSIZE 0
#define setrlimit(what, limit) ((void)(limit), 0)
#define MCL_CURRENT 0
#define mlockall(x) (0)
#define SIGALRM 0
#define alarm(x) ((void)0)
#define getpagesize() 4096
#define sync() ((void)_flushall())
#define fsync(fd) _commit(fd)
#define getuid() 0
#define getgid() 0
#define ctime_r(t, buffer) (ctime_s(buffer, 26, t) ? NULL : (buffer))
static __inline int fork(void) { errno = ENOSYS; return -1; }
long random(void);
#define srandom(x) ((void)(x))
struct timeval { long tv_sec; long tv_usec; };
int gettimeofday(struct timeval *tv, void *zone);

#endif
