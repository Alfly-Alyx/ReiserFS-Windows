/*
 * COPYRIGHT:        See COPYING.TXT
 * PROJECT:          ReiserFS file system driver for Windows
 * FILE:             rfsdopt.h
 * PURPOSE:          What the driver does for the program that optimizes a volume.
 *
 * Sent to a volume opened for reading and writing, again and again until Done.  Each call
 * is short, and takes place entirely or not at all: the program can stop at any time.
 * The caller starts with zeros, except Action and Flags.
 */

#ifndef _RFSDOPT_H_
#define _RFSDOPT_H_

#define FSCTL_RFSD_OPTIMIZE \
    CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 3000, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)

// Windows shows its message again if the volume is damaged.  No data.  See rfsdopt /ALERT.
#define FSCTL_RFSD_ALERT \
    CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 3001, METHOD_BUFFERED, FILE_READ_DATA)

#define RFSD_OPTIMIZE_ANALYZE   1       // Changes nothing
#define RFSD_OPTIMIZE_DEFRAG    2       // Refused if the disk is not known to be a hard disk
#define RFSD_OPTIMIZE_TRIM      3       // Refused if the disk does not support it

// The partition is up to the program: made larger before the volume, or smaller after it.
// Closing the volume before Done leaves it with its size.
#define RFSD_OPTIMIZE_RESIZE    4       // Block: its blocks from now on; 0: as many as the partition can hold
#define RFSD_OPTIMIZE_SMALLEST  5       // Changes nothing.  Block: the fewest it can have, Left: those it has

#define RFSD_OPTIMIZE_ANY_DISK  1       // Flags: defragment whatever the disk is (for the tests)

typedef struct _RFSD_OPTIMIZE {

    ULONG       Action;
    ULONG       Flags;
    ULONG       Done;

    // Where the next call goes on.  Not to be changed by the program.
    ULONG       DirId;
    ULONG       ObjectId;
    ULONG       Busy;                   // This file is being moved
    ULONG       Index;                  // Next block of this file
    ULONG       Target;                 // Where it goes
    ULONG       Left;                   // Blocks that still fit there
    ULONG       TooLong;                // No free run is that long; 0: not known
    ULONG       Block;                  // TRIM: next block of the volume.  RESIZE, SMALLEST: see above

    // Totals
    ULONG       BlockSize;
    ULONG       Files;                  // Files that have blocks
    ULONG       Fragmented;             // Files in pieces of less than 64 MB
    ULONG       Skipped;                // Fragmented, but there was no room
    ULONGLONG   Pieces;                 // Of all the files, before
    ULONGLONG   Blocks;                 // Of all the files
    ULONGLONG   Moved;                  // Blocks
    ULONGLONG   Trimmed;                // Blocks

} RFSD_OPTIMIZE, *PRFSD_OPTIMIZE;

#endif
