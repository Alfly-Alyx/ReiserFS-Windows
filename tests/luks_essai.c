/* Essai de luks.c sur un fichier : luks_essai image mot-de-passe [octets]. Rend la raison, et l'empreinte de ce qui est dechiffre. */
#include <windows.h>
#include <stdio.h>
#include <bcrypt.h>
#include "../outils/windows/luks.h"

static BOOL read_file(void *context, ULONGLONG offset, void *data, DWORD size)
{
	OVERLAPPED o = { 0 };
	DWORD n;

	o.Offset = (DWORD)offset;
	o.OffsetHigh = (DWORD)(offset >> 32);
	return ReadFile((HANDLE)context, data, size, &n, &o) && n == size;
}

int main(int argc, char **argv)
{
	static BYTE b[65536], first[1024];
	RFSD_LUKS_KEY key;
	LARGE_INTEGER size;
	ULONGLONG at, end;
	BCRYPT_ALG_HANDLE a;
	BCRYPT_HASH_HANDLE h;
	BYTE digest[32];
	HANDLE f;
	int rc, i;

	if (argc < 3)
		return 99;
	f = CreateFileA(argv[1], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if (f == INVALID_HANDLE_VALUE || !GetFileSizeEx(f, &size))
		return 98;
	rc = luks_unlock(read_file, f, size.QuadPart, argv[2], (DWORD)strlen(argv[2]), &key);
	printf("%d", rc);
	if (rc)
		return rc;
	printf(" chiffrement %lu cle %lu secteur %lu debut %llu longueur %llu", key.Cipher, key.KeySize, key.SectorSize, key.Offset, key.Length);
	end = argc > 3 ? strtoull(argv[3], NULL, 10) : key.Length;
	if (end > key.Length)
		end = key.Length;
	BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, NULL, 0);
	BCryptCreateHash(a, &h, NULL, 0, NULL, 0, 0);
	for (at = 0; at < end; at += sizeof(b)) {
		DWORD n = (DWORD)min(sizeof(b), end - at);

		if (!luks_read(read_file, f, &key, at, b, n)) {
			printf(" illisible a %llu\n", at);
			return 97;
		}
		if (!at)
			memcpy(first, b, sizeof(first));
		BCryptHashData(h, b, n, 0);
	}
	BCryptFinishHash(h, digest, 32, 0);
	printf(" sha256 ");
	for (i = 0; i < 32; i++)
		printf("%02x", digest[i]);
	printf(" debut '%.8s'\n", first + 3);
	return 0;
}
