/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows.
 * FILE:             rfsfve.h
 * PURPOSE:          Find the parts of an unlocked BitLocker volume that cannot be written.
 *
 * BitLocker keeps its keys in three places inside the volume, and the first sectors of the
 * partition in a fourth one.  They are read as zeros, and nothing else can be written there.
 * The volume does not tell: the partition has to be read from the disk itself.  Layout:
 * https://github.com/libyal/libbde, "BitLocker Drive Encryption (BDE) format".
 *
 * Shared by the driver, reiserfsck and mkreiserfs: only plain C here.
 */
#ifndef RFSD_FVE_H
#define RFSD_FVE_H

#include "rfsother.h"

#define RFSD_FVE_AREAS  4
#define RFSD_FVE_LENGTH 0x10000

typedef struct { unsigned __int64 Start, End; } RFSD_FVE_AREA;      /* In bytes */

/*
 * Read gives the partition as it is on the disk, encrypted.  Returns the number of areas, 0 if
 * this is not BitLocker, -1 if they cannot be known: nothing must be written then.
 */
static int RfsdFindFveAreas(RFSD_OTHER_READ *Read, void *Context, unsigned __int64 Size, unsigned char *Page, RFSD_FVE_AREA *Areas)
{
    unsigned __int64 First;
    int i, At;

    if (!Read(Context, 0, Page)) {
        return -1;
    }
    if (RfsdOtherSame(Page + 3, "-FVE-FS-", 8)) {
        At = 176;
    } else if (RfsdOtherSame(Page + 424, "\x3b\xd6\x67\x49\x29\x2e\xd8\x4a\x83\x99\xf6\xa3\x39\xe3\xd0\x01", 16)) {
        At = 440;                                           /* BitLocker To Go */
    } else {
        return 0;
    }
    for (i = 0; i < 3; i++) {
        Areas[i].Start = RfsdOtherNumber(Page + At + 8 * i, 8);
        Areas[i].End = Areas[i].Start + RFSD_FVE_LENGTH;
    }
    First = Areas[0].Start;
    if (First == 0 || First % RFSD_OTHER_PAGE || First >= Size || !Read(Context, First, Page) ||
        !RfsdOtherSame(Page, "-FVE-FS-", 8) || Page[10] != 2) {
        return -1;                                          /* Of Windows Vista, or not known */
    }
    Areas[3].Start = RfsdOtherNumber(Page + 56, 8);
    Areas[3].End = Areas[3].Start + RfsdOtherNumber(Page + 28, 4) * 512;

    for (i = 0; i < RFSD_FVE_AREAS; i++) {
        if (Areas[i].Start == 0 || Areas[i].Start >= Areas[i].End || Areas[i].End > Size) {
            return -1;
        }
    }
    return RFSD_FVE_AREAS;
}

#endif /* RFSD_FVE_H */
