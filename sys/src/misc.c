/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             misc.c
 * PURPOSE:          
 * PROGRAMMER:       Mark Piper, Matt Wu, Bo Brantén.
 * HOMEPAGE:         
 * UPDATE HISTORY: 
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"
// ETUDE SEULEMENT, jamais dans le driver
#include <ntstrsafe.h>
NTKERNELAPI PUCHAR NTAPI PsGetProcessImageFileName(PEPROCESS Process);
VOID EtudeNote (PIRP Irp, PCSTR Quoi, ULONG Code, NTSTATUS Status)
{
    static LONG Rang; WCHAR Nom[100]; ULONG V;
    if (!RfsdIsSizeTool(Irp)) return;
    V = (ULONG) InterlockedIncrement(&Rang);
    RtlStringCbPrintfW(Nom, sizeof(Nom), L"%05u %S %S %08x = %08x", V, (PCSTR) PsGetProcessImageFileName(IoGetRequestorProcess(Irp)), Quoi, Code, Status);
    RtlWriteRegistryValue(RTL_REGISTRY_ABSOLUTE, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rfsd\\Etude", Nom, REG_DWORD, &V, sizeof(V));
}

// Sans filtre : ce que BitLocker demande, et ce que la preuve trouve
VOID EtudeDit (PCSTR Quoi, ULONG A, ULONG B)
{
    static LONG Rang; WCHAR Nom[100]; ULONG V = (ULONG) InterlockedIncrement(&Rang);
    if (V > 3000) return;
    RtlStringCbPrintfW(Nom, sizeof(Nom), L"f%04u %S %08x = %08x", V, Quoi, A, B);
    RtlWriteRegistryValue(RTL_REGISTRY_ABSOLUTE, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rfsd\\Etude", Nom, REG_DWORD, &V, sizeof(V));
}
ULONG EtudeOption (PWSTR Nom)
{
    RTL_QUERY_REGISTRY_TABLE T[2] = { 0 }; ULONG V = 0;
    T[0].Flags = RTL_QUERY_REGISTRY_DIRECT; T[0].Name = Nom; T[0].EntryContext = &V;
    RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rfsd\\Parameters", T, NULL, NULL);
    return V;
}

/* GLOBALS ***************************************************************/

extern PRFSD_GLOBAL RfsdGlobal;

/* DEFINITIONS *************************************************************/

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdLog2)
#pragma alloc_text(PAGE, RfsdSysTime)
#pragma alloc_text(PAGE, RfsdInodeTime)
#pragma alloc_text(PAGE, RfsdOEMToUnicode)
#pragma alloc_text(PAGE, RfsdUnicodeToOEM)
#pragma alloc_text(PAGE, RfsdPurgeRange)
#pragma alloc_text(PAGE, RfsdPurgeCache)
#endif

ULONG
RfsdLog2(ULONG Value)
{
    ULONG Order = 0;

    PAGED_CODE();

    ASSERT(Value > 0);

    while (Value) {
        Order++;
        Value >>= 1;
    }

    return (Order - 1);
}

LARGE_INTEGER
RfsdSysTime (IN ULONG i_time)
{
    LARGE_INTEGER SysTime;

    PAGED_CODE();

    RtlSecondsSince1970ToTime(i_time, &SysTime);

    return SysTime;
}

ULONG
RfsdInodeTime (IN LARGE_INTEGER SysTime)
{
    ULONG   RfsdTime;

    PAGED_CODE();

    RtlTimeToSecondsSince1970(&SysTime, &RfsdTime);

    return RfsdTime;
}

/*
 * UTF-8.  Every name found on the volume must be shown, and must be found again from what was
 * shown.  The bytes that are not valid UTF-8 and the characters that Windows refuses in a name
 * become U+F000 plus the byte, as Cygwin and Services for Mac do.
 */

static BOOLEAN
RfsdIsUtf8 (VOID)
{
    return PAGE_TABLE && !strcmp(PAGE_TABLE->charset, "utf8");
}

static BOOLEAN
RfsdIsMappedByte (IN UCHAR Byte)
{
    return Byte != 0 && (Byte < 0x20 || Byte >= 0x80 || strchr("\"*:<>?\\| .", Byte) != NULL);
}

/* The number of bytes of the character, or 0 if these are not valid. */
static ULONG
RfsdReadUtf8 (IN const UCHAR *Source, IN ULONG Length, OUT PULONG Character)
{
    static const ULONG  Smallest[] = { 0, 0, 0x80, 0x800, 0x10000 };
    ULONG               Count, Value, i;

    if (Source[0] < 0x80) {
        *Character = Source[0];
        return 1;
    }
    Count = Source[0] >= 0xF0 ? 4 : Source[0] >= 0xE0 ? 3 : 2;
    if (Source[0] < 0xC0 || Source[0] > 0xF4 || Count > Length) {
        return 0;
    }
    Value = Source[0] & (0x7F >> Count);
    for (i = 1; i < Count; i++) {
        if ((Source[i] & 0xC0) != 0x80) {
            return 0;
        }
        Value = Value << 6 | (Source[i] & 0x3F);
    }
    if (Value < Smallest[Count] || Value > 0x10FFFF || (Value >= 0xD800 && Value < 0xE000)) {
        return 0;
    }
    // These stand for bytes: the ones of the disk are shown one by one
    if (Value > 0xF000 && Value < 0xF100 && RfsdIsMappedByte((UCHAR) Value)) {
        return 0;
    }
    *Character = Value;
    return Count;
}

/* Returns the size in bytes, or 0 if Unicode is too small. */
static ULONG
RfsdUtf8ToUnicode (IN OUT PUNICODE_STRING Unicode OPTIONAL, IN PANSI_STRING Mbs)
{
    const UCHAR *Source = (const UCHAR *) Mbs->Buffer;
    ULONG       Length = Mbs->Length, Size = 0, Count, Character = 0, i;
    BOOLEAN     IsDots = (Length == 1 && Source[0] == '.') || (Length == 2 && Source[0] == '.' && Source[1] == '.');
    WCHAR       Pair[2];

    for (i = 0; i < Length; i += Count) {
        Count = RfsdReadUtf8(&Source[i], Length - i, &Character);
        if (Count == 0 ||
            (Count == 1 && RfsdIsMappedByte(Source[i]) &&
             ((Source[i] != ' ' && Source[i] != '.') || (i == Length - 1 && !IsDots)))) {
            // Windows removes the spaces and the dots that end a name
            Count = 1;
            Character = 0xF000 + Source[i];
        }
        Pair[0] = Character < 0x10000 ? (WCHAR) Character : (WCHAR) (0xD800 + ((Character - 0x10000) >> 10));
        Pair[1] = (WCHAR) (0xDC00 + ((Character - 0x10000) & 0x3FF));
        if (Unicode) {
            if (Size + (Character < 0x10000 ? 2 : 4) > Unicode->MaximumLength) {
                return 0;
            }
            RtlCopyMemory((PUCHAR) Unicode->Buffer + Size, Pair, Character < 0x10000 ? 2 : 4);
        }
        Size += Character < 0x10000 ? 2 : 4;
    }
    if (Unicode) {
        Unicode->Length = (USHORT) Size;
    }
    return Size;
}

/* The reverse.  Returns 0 if a character is not valid or if Mbs is too small. */
static ULONG
RfsdUnicodeToUtf8 (IN OUT PANSI_STRING Mbs OPTIONAL, IN PUNICODE_STRING Unicode)
{
    ULONG   Length = Unicode->Length / 2, Size = 0, Count, Character, i, j;
    UCHAR   Bytes[4];

    for (i = 0; i < Length; i++) {
        Character = Unicode->Buffer[i];
        if (Character > 0xF000 && Character < 0xF100 && RfsdIsMappedByte((UCHAR) Character)) {
            Count = 1;
            Bytes[0] = (UCHAR) Character;
        } else {
            if (Character >= 0xD800 && Character < 0xE000) {
                if (Character >= 0xDC00 || i + 1 == Length ||
                    Unicode->Buffer[i + 1] < 0xDC00 || Unicode->Buffer[i + 1] >= 0xE000) {
                    return 0;
                }
                Character = 0x10000 + ((Character - 0xD800) << 10) + (Unicode->Buffer[++i] - 0xDC00);
            }
            Count = Character < 0x80 ? 1 : Character < 0x800 ? 2 : Character < 0x10000 ? 3 : 4;
            for (j = Count - 1; j > 0; j--) {
                Bytes[j] = (UCHAR) (0x80 | (Character & 0x3F));
                Character >>= 6;
            }
            Bytes[0] = (UCHAR) (Count == 1 ? Character : (0xF00 >> Count & 0xFF) | Character);
        }
        if (Mbs) {
            if (Size + Count > Mbs->MaximumLength) {
                return 0;
            }
            RtlCopyMemory(Mbs->Buffer + Size, Bytes, Count);
        }
        Size += Count;
    }
    if (Mbs) {
        Mbs->Length = (USHORT) Size;
    }
    return Size;
}

ULONG
RfsdMbsToUnicode(
    IN OUT PUNICODE_STRING Unicode,
    IN     PANSI_STRING    Mbs   )
{
    ULONG Length = 0;
    int i, mbc = 0;
    WCHAR  uc;

    if (RfsdIsUtf8()) {
        return RfsdUtf8ToUnicode(Unicode, Mbs);
    }

    /* Count the length of the resulting Unicode. */
    for (i = 0; i < Mbs->Length; i += mbc) {

        mbc = PAGE_TABLE->char2uni(
                    (PUCHAR)&(Mbs->Buffer[i]),
                    Mbs->Length - i,
                    &uc
                    );

        if (mbc <= 0) {

            /* Invalid character. */
            return 0;
        }

        Length += 2;
    }

    if (Unicode) {
        if (Unicode->MaximumLength < Length) {

            DbgBreak();
            return 0;
        }

        Unicode->Length = 0;
        mbc = 0;

        for (i = 0; i < Mbs->Length; i += mbc) {

            mbc = PAGE_TABLE->char2uni(
                    (PUCHAR)&(Mbs->Buffer[i]),
                    Mbs->Length - i,
                    &uc
                    );
            Unicode->Buffer[Unicode->Length/2] = uc;

            Unicode->Length += 2;
        }
    }

    return Length;
}

ULONG
RfsdUnicodeToMbs (
         IN OUT PANSI_STRING Mbs,
         IN PUNICODE_STRING  Unicode)
{
    ULONG Length = 0;
    UCHAR mbs[0x10];
    int i, mbc;

    if (RfsdIsUtf8()) {
        return RfsdUnicodeToUtf8(Mbs, Unicode);
    }

    /* Count the length of the resulting mbc-8. */
    for (i = 0; i < (Unicode->Length / 2); i++) {

        RtlZeroMemory(mbs, 0x10);
        mbc = PAGE_TABLE->uni2char(
                    Unicode->Buffer[i],
                    mbs,
                    0x10
                    );

        if (mbc <= 0) {

            /* Invalid character. */
            return 0;
        }

        Length += mbc;
    }

    if (Mbs) {

        if (Mbs->MaximumLength < Length) {

            DbgBreak();
            return 0;
        }

        Mbs->Length = 0;

        for (i = 0; i < (Unicode->Length / 2); i++) {

            mbc = PAGE_TABLE->uni2char(
                    Unicode->Buffer[i],
                    mbs,
                    0x10
                    );

            RtlCopyMemory(
                    (PUCHAR)&(Mbs->Buffer[Mbs->Length]),
                    &mbs[0],
                    mbc
                    );

            Mbs->Length += (USHORT)mbc;
        }
    }

    return Length;
}

ULONG
RfsdOEMToUnicodeSize(
        IN PANSI_STRING Oem
        )
{
    if (PAGE_TABLE) {
        return RfsdMbsToUnicode(NULL, Oem);
    }

    return RtlOemStringToCountedUnicodeSize(Oem);
}

NTSTATUS
RfsdOEMToUnicode(
         IN OUT PUNICODE_STRING Unicode,
         IN     POEM_STRING     Oem    )
{
    NTSTATUS  Status;

    PAGED_CODE();

    if (PAGE_TABLE) {
        Status = RfsdMbsToUnicode(Unicode, Oem);

        if (Status == Unicode->Length) {
            Status = STATUS_SUCCESS;
        } else {
            Status = STATUS_UNSUCCESSFUL;
        }

        goto errorout;
    }


    Status = RtlOemStringToUnicodeString(
                    Unicode, 
                    Oem,
                    FALSE );

    if (!NT_SUCCESS(Status))
    {
        DbgBreak();
        goto errorout;
    }

errorout:

    return Status;
}

ULONG
RfsdUnicodeToOEMSize(
        IN PUNICODE_STRING Unicode
        )
{
    if (PAGE_TABLE) {

        return RfsdUnicodeToMbs(NULL, Unicode);
    }

    return RtlxUnicodeStringToOemSize(Unicode);
}

NTSTATUS
RfsdUnicodeToOEM (
         IN OUT POEM_STRING Oem,
         IN PUNICODE_STRING Unicode)
{
    NTSTATUS Status;

    PAGED_CODE();

    if (PAGE_TABLE) {

        Status = RfsdUnicodeToMbs(Oem, Unicode);

        if (Status == Oem->Length) {
            Status = STATUS_SUCCESS;
        } else {
            Status = STATUS_UNSUCCESSFUL;
        }

        goto errorout;
    }

    Status = RtlUnicodeStringToOemString(
                            Oem,
                            Unicode,
                            FALSE );

    if (!NT_SUCCESS(Status))
    {
        DbgBreak();
        goto errorout;
    }
    
errorout:

    return Status;
}

/*
 * CcPurgeCacheSection, always with a range: when asked for everything at once, without one, it may not return as
 * long as something else holds a page, and the caller has locks.  FALSE: some pages are still there.
 */
BOOLEAN
RfsdPurgeRange (IN PSECTION_OBJECT_POINTERS Section, IN LONGLONG From, IN LONGLONG End)
{
    const ULONG     Part = 0x40000000;
    LARGE_INTEGER   Offset;
    BOOLEAN         Purged = TRUE;

    PAGED_CODE();

    Offset.QuadPart = From & ~((LONGLONG) PAGE_SIZE - 1);
    do {
        if (!CcPurgeCacheSection(Section, &Offset, (ULONG) min(max(End - Offset.QuadPart, PAGE_SIZE), Part), FALSE)) {
            Purged = FALSE;
        }
        Offset.QuadPart += Part;
    } while (Offset.QuadPart < End && Section->DataSectionObject);
    return Purged;
}

/* All that the cache has of a file, even after an end that was cut. */
BOOLEAN
RfsdPurgeCache (IN PRFSD_FCB Fcb)
{
    LONGLONG    End = max(Fcb->Header.AllocationSize.QuadPart, Fcb->CacheEnd);
    BOOLEAN     Purged;

    PAGED_CODE();

    Purged = RfsdPurgeRange(&Fcb->SectionObject, 0, End);
    Fcb->CacheEnd = Purged ? 0 : End;
    return Purged;
}
