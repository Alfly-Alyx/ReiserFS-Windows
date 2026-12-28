/*
 * COPYRIGHT:        See COPYING.TXT
 * PROJECT:          ReiserFS file system driver for Windows
 * FILE:             rfsluks.h
 * PURPOSE:          How urfsd.dll asks the driver to open a LUKS volume.
 *
 * urfsd.dll reads the LUKS header, asks for the password and finds the key of the volume.  The
 * driver then makes a second volume, whose sectors are those of the first one, decrypted.  Only
 * that key is given to the driver: the password never leaves urfsd.dll.
 *
 * Sent to \Rfsd, by an administrator only.
 */

#ifndef _RFSLUKS_H_
#define _RFSLUKS_H_

// Not FILE_DEVICE_FILE_SYSTEM: DeviceIoControl would send them as file system requests
#define IOCTL_RFSD_LUKS_OPEN    CTL_CODE(FILE_DEVICE_UNKNOWN, 3010, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_RFSD_LUKS_CLOSE   CTL_CODE(FILE_DEVICE_UNKNOWN, 3011, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_RFSD_LUKS_LIST    CTL_CODE(FILE_DEVICE_UNKNOWN, 3012, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define RFSD_LUKS_DEVICE        L"\\Device\\RfsdLuks"   // and a number
#define RFSD_LUKS_NAME          64
#define RFSD_LUKS_MAX           26
#define RFSD_LUKS_KEY_MAX       64
#define RFSD_LUKS_EXTENTS       64      // Pieces of a logical volume of LVM
#define RFSD_LUKS_ID            40

// Cipher
#define RFSD_LUKS_XTS           1       // aes-xts-plain64
#define RFSD_LUKS_CBC_ESSIV     2       // aes-cbc-essiv:sha256, what cryptsetup used before 2013

typedef struct _RFSD_LUKS_KEY {
    ULONG       Cipher;
    ULONG       KeySize;                // Bytes: 32 or 64 (XTS), 16, 24 or 32 (CBC)
    ULONG       SectorSize;             // Encrypted as one: 512 to 4096
    ULONG       Reserved;
    ULONGLONG   Offset;                 // Of the data in the encrypted volume, in bytes
    ULONGLONG   Length;                 // Of the data, in bytes
    ULONGLONG   FirstSector;            // Number, in units of 512 bytes, of the first sector for the cipher
    UCHAR       Key[RFSD_LUKS_KEY_MAX];
} RFSD_LUKS_KEY, *PRFSD_LUKS_KEY;

// A piece of a logical volume, in the physical volume that holds it.  In bytes, multiples of 4096.
typedef struct _RFSD_LUKS_EXTENT {
    ULONGLONG   Start;
    ULONGLONG   Length;
} RFSD_LUKS_EXTENT, *PRFSD_LUKS_EXTENT;

#define RFSD_LUKS_READ_ONLY     1       // Flags of OPEN and LIST
#define RFSD_LUKS_FORCE         2       // Flags of CLOSE: even if files are open
#define RFSD_LUKS_IN_LVM        4       // Flags of OPEN and LIST: the LUKS volume is in a logical volume

typedef struct _RFSD_LUKS_OPEN {
    ULONG           Size;               // of this structure
    ULONG           Flags;
    WCHAR           Source[RFSD_LUKS_NAME];     // In: device name of the encrypted volume, \Device\HarddiskVolume3
    CHAR            Id[RFSD_LUKS_ID];           // Of the logical volume, or empty.  Only given back by LIST
    RFSD_LUKS_KEY   Key;

    // None: the decrypted volume is all that LUKS holds.  Otherwise the pieces of a logical volume, in order.
    // They are in the decrypted data, or in the disk with RFSD_LUKS_IN_LVM.  Several logical volumes of one
    // disk can be open together, one request each.
    ULONG               ExtentCount;
    ULONG               Reserved;
    RFSD_LUKS_EXTENT    Extent[RFSD_LUKS_EXTENTS];
} RFSD_LUKS_OPEN, *PRFSD_LUKS_OPEN;

// OPEN gives one back; CLOSE takes one, where only Flags and Name are used; LIST gives one for each open volume
typedef struct _RFSD_LUKS_ENTRY {
    ULONG           Flags;
    WCHAR           Source[RFSD_LUKS_NAME];
    WCHAR           Name[RFSD_LUKS_NAME];       // Device name of the decrypted volume
    CHAR            Id[RFSD_LUKS_ID];           // Of the logical volume, or empty
} RFSD_LUKS_ENTRY, *PRFSD_LUKS_ENTRY;

#endif
