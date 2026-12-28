/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows.
 * FILE:             rfsother.h
 * PURPOSE:          Tell whether a volume belongs to something else than ReiserFS.
 *
 * A ReiserFS super block may be left on a disk that was given to a RAID array, to LVM, to
 * LUKS or to another file system since.  Mounting or repairing it would destroy what is there
 * now.  mkreiserfs clears the first 64 KB, so a mark found there is newer than ReiserFS.
 *
 * Shared by the driver, urfsd.dll, reiserfsck and mkreiserfs: only plain C here.
 */
#ifndef RFSD_OTHER_H
#define RFSD_OTHER_H

#define RFSD_OTHER_PAGE 4096

/* Reads RFSD_OTHER_PAGE bytes at Offset, a multiple of that size.  Returns 0 on failure. */
typedef int RFSD_OTHER_READ(void *Context, unsigned __int64 Offset, unsigned char *Page);

static int RfsdOtherSame(const unsigned char *a, const char *b, int n)
{
    while (n > 0 && a[n - 1] == (unsigned char) b[n - 1]) {
        n--;
    }
    return n == 0;
}

static unsigned __int64 RfsdOtherNumber(const unsigned char *p, int n)
{
    unsigned __int64 Value = 0;

    while (n-- > 0) {
        Value = Value << 8 | p[n];
    }
    return Value;
}

/* A member of a Linux RAID array (md).  Offset: where the page is on the volume. */
static int RfsdIsRaid(const unsigned char *p, unsigned __int64 Offset)
{
    if (RfsdOtherSame(p, "\xfc\x4e\x2b\xa9", 4)) {
        return RfsdOtherNumber(p + 4, 4) == 0 ||            /* 0.90 */
               (RfsdOtherNumber(p + 4, 4) == 1 &&           /* 1.x says where it is, in sectors */
                RfsdOtherNumber(p + 144, 8) == Offset / 512);
    }
    return RfsdOtherSame(p, "\xa9\x2b\x4e\xfc\0\0\0\0", 8);   /* 0.90 of a big-endian computer */
}

/* Where md 1.0 (i = 0) and 0.90 (i = 1) keep their super block, near the end.  0: volume too small. */
static unsigned __int64 RfsdRaidOffset(unsigned __int64 Size, int i)
{
    if (Size < 256 * 1024) {
        return 0;
    }
    return i == 0 ? ((Size / 512 - 16) & ~(unsigned __int64) 7) * 512
                  : (Size & ~(unsigned __int64) 0xffff) - 0x10000;
}

/*
 * A disk that left its RAID array and was formatted since may keep the mark at its end.  Page:
 * the page with the mark, lost here.  Only certain when ReiserFS covers the mark without going
 * past the volume, which neither a ReiserFS inside a mirror nor one spread over several disks
 * does, and was made after the array was last used.  A date before 2000 means no clock.
 */
static int RfsdIsRaidStale(RFSD_OTHER_READ *Read, void *Context, unsigned __int64 Offset, unsigned __int64 Size, unsigned char *Page)
{
    unsigned __int64 Made, Used, End;

    if (!RfsdOtherSame(Page, "\xfc\x4e\x2b\xa9", 4)) {
        return 0;
    }
    if (RfsdOtherNumber(Page + 4, 4) == 1) {
        Made = RfsdOtherNumber(Page + 72, 5);                /* Seconds; the rest is microseconds */
        Used = RfsdOtherNumber(Page + 192, 5);
    } else {
        Made = RfsdOtherNumber(Page + 24, 4);
        Used = RfsdOtherNumber(Page + 128, 4);
    }
    if (Made < 946684800 || Used < Made || !Read(Context, 0x10000, Page) || !RfsdOtherSame(Page + 52, "ReIsEr2Fs", 9)) {
        return 0;
    }
    End = RfsdOtherNumber(Page, 4) * RfsdOtherNumber(Page + 44, 2);
    return Offset < End && End <= Size && RfsdOtherNumber(Page + 120, 4) > Used;
}

/*
 * 1: the volume holds something else.  0: no mark of anything else.  -1: a part could not be
 * read, so it is not known.  Size may be 0 when unknown: the end is then not looked at.
 */
static int RfsdHoldsOther(RFSD_OTHER_READ *Read, void *Context, unsigned __int64 Size, unsigned char *Page)
{
    static const struct { unsigned short Page, At, Length; const char *Text; } Marks[] = {
        { 0, 0, 6, "LUKS\xBA\xBE" }, { 4, 0, 6, "SKUL\xBA\xBE" }, { 8, 0, 6, "SKUL\xBA\xBE" },
        { 0, 0, 8, "LABELONE" }, { 0, 512, 8, "LABELONE" }, { 0, 1024, 8, "LABELONE" }, { 0, 1536, 8, "LABELONE" },
        { 0, 0, 4, "HM\1\0" }, { 0, 0, 4, "HM\2\0" },                                       /* LVM 1 */
        { 1, 24, 16, "\xc6\x85\x73\xf6\x4e\x1a\x45\xca\x82\x65\xf5\x7f\x48\xba\x6d\x81" },  /* bcache */
        { 0, 3, 8, "NTFS    " }, { 0, 3, 8, "EXFAT   " }, { 0, 3, 4, "ReFS" }, { 0, 3, 8, "-FVE-FS-" },
        { 0, 54, 4, "FAT1" }, { 0, 82, 5, "FAT32" }, { 0, 0, 4, "XFSB" }, { 0, 1080, 2, "\x53\xEF" },
        { 0, 1024, 2, "H+" }, { 0, 1024, 2, "HX" }, { 0, 1024, 4, "\x10\x20\xF5\xF2" },      /* HFS+, F2FS */
        { 8, 0, 4, "JFS1" }, { 8, 1, 5, "CD001" }, { 0, 4086, 10, "SWAPSPACE2" }, { 0, 4086, 10, "SWAP-SPACE" },
    };
    static const unsigned char Pages[] = { 0, 1, 4, 8 };
    int i, j, Unknown = 0;

    for (i = 0; i < (int) sizeof(Pages); i++) {
        if (!Read(Context, (unsigned __int64) Pages[i] * RFSD_OTHER_PAGE, Page)) {
            Unknown = -1;
            continue;
        }
        if (RfsdIsRaid(Page, (unsigned __int64) Pages[i] * RFSD_OTHER_PAGE)) {              /* md 1.1 and 1.2 */
            return 1;
        }
        for (j = 0; j < (int) (sizeof(Marks) / sizeof(Marks[0])); j++) {
            if (Marks[j].Page == Pages[i] && RfsdOtherSame(Page + Marks[j].At, Marks[j].Text, Marks[j].Length)) {
                return 1;
            }
        }
    }
    for (i = 0; i < 2; i++) {
        unsigned __int64 Offset = RfsdRaidOffset(Size, i);

        if (Offset == 0) {
            continue;
        }
        if (!Read(Context, Offset, Page)) {
            Unknown = -1;
        } else if (RfsdIsRaid(Page, Offset) && !RfsdIsRaidStale(Read, Context, Offset, Size, Page)) {
            return 1;
        }
    }
    return Unknown;
}

#endif /* RFSD_OTHER_H */
