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

#define RFSD_LUKS_READ_ONLY     1       // Flags of OPEN and LIST
#define RFSD_LUKS_FORCE         2       // Flags of CLOSE: even if files are open

typedef struct _RFSD_LUKS_OPEN {
    ULONG           Size;               // of this structure
    ULONG           Flags;
    WCHAR           Source[RFSD_LUKS_NAME];     // In: device name of the encrypted volume, \Device\HarddiskVolume3
    RFSD_LUKS_KEY   Key;
} RFSD_LUKS_OPEN, *PRFSD_LUKS_OPEN;

// OPEN gives one back; CLOSE takes one, where only Flags and Name are used; LIST gives one for each open volume
typedef struct _RFSD_LUKS_ENTRY {
    ULONG           Flags;
    WCHAR           Source[RFSD_LUKS_NAME];
    WCHAR           Name[RFSD_LUKS_NAME];       // Device name of the decrypted volume
} RFSD_LUKS_ENTRY, *PRFSD_LUKS_ENTRY;

#endif
