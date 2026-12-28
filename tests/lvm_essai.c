/* Essai de lvm.c sur un fichier : lvm_essai image [decoupes]. Avec decoupes, abime la description au hasard autant de fois. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "../outils/windows/lvm.h"

static BYTE *memory;
static ULONGLONG memory_size;

static BOOL read_memory(void *context, ULONGLONG offset, void *data, DWORD size)
{
	(void)context;
	if (offset % 4096 || offset > memory_size || size > memory_size - offset)
		return FALSE;
	memcpy(data, memory + offset, size);
	return TRUE;
}

static DWORD crc(DWORD value, const BYTE *p, size_t n)
{
	int i;

	while (n--)
		for (value ^= *p++, i = 0; i < 8; i++)
			value = value & 1 ? value >> 1 ^ 0xEDB88320 : value >> 1;
	return value;
}

int main(int argc, char **argv)
{
	struct lvm_volume *list;
	FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
	int count, rc, i, turn, turns = argc > 2 ? atoi(argv[2]) : 0, opened = 0;
	DWORD j;

	if (!f)
		return 99;
	fseek(f, 0, SEEK_END);
	memory_size = _ftelli64(f);
	rewind(f);
	memory = malloc((size_t)memory_size);
	fread(memory, 1, (size_t)memory_size, f);
	fclose(f);
	rc = lvm_scan(read_memory, NULL, memory_size, &list, &count);
	printf("%d\n", rc);
	for (i = 0; !rc && i < count; i++) {
		printf("%s %d %s %llu", list[i].name, list[i].reason, list[i].read_only ? "lecture" : "ecriture", list[i].length);
		for (j = 0; j < list[i].count; j++)
			printf(" %llu+%llu", list[i].extent[j].Start, list[i].extent[j].Length);
		if (!list[i].reason && list[i].count > 1) {
			struct lvm_map map = { read_memory, NULL, list[i].extent, list[i].count };
			BYTE two[8192];

			/* A cheval sur les deux premiers morceaux */
			if (!lvm_read(&map, list[i].extent[0].Length - 4096, two, 8192) ||
			    memcmp(two, memory + list[i].extent[0].Start + list[i].extent[0].Length - 4096, 4096) ||
			    memcmp(two + 4096, memory + list[i].extent[1].Start, 4096) || lvm_read(&map, list[i].length - 4096, two, 8192))
				printf(" FAUX");
		}
		printf("\n");
	}
	free(list);
	if (turns) {
		BYTE *header = memory + 4096, *good;
		DWORD offset = *(DWORD *)(header + 40), size = *(DWORD *)(header + 48);

		good = malloc(size);
		memcpy(good, header + offset, size);
		srand(1);
		for (turn = 0; turn < turns; turn++) {
			for (i = rand() % 4; i >= 0; i--)
				header[offset + (rand() * 32768u + rand()) % size] = rand() % 3 ? "{}[]=\",0123456789 \\#"[rand() % 20] : (BYTE)rand();
			*(DWORD *)(header + 56) = crc(0xF597A6CF, header + offset, size);
			*(DWORD *)header = crc(0xF597A6CF, header + 4, 508);
			list = NULL;
			if (!lvm_scan(read_memory, NULL, memory_size, &list, &count))
				for (i = 0; i < count; i++)
					for (j = 0; !list[i].reason && j < list[i].count; j++) {
						opened++;
						if (list[i].extent[j].Start < 1048576 || list[i].extent[j].Length > memory_size - list[i].extent[j].Start)
							return printf("HORS DU DISQUE, tour %d\n", turn), 1;
					}
			free(list);
			memcpy(header + offset, good, size);
		}
		printf("%d descriptions abimees : rien hors du disque, %d morceaux acceptes\n", turns, opened);
	}
	return 0;
}
