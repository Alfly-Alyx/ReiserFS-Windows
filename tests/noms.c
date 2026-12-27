/*
 * Noms, liens et fichiers speciaux. Inclus par host.c.
 *
 * Un lien symbolique est montre a Windows comme un point d'analyse. Le pilote ne le suit jamais
 * pour ouvrir un fichier : il rend la cible a Windows, qui repart de la.
 */

void  k_names_start(void);
void *k_open(const unsigned short *, unsigned long *, unsigned long *, unsigned long *, unsigned __int64 *, unsigned short *, unsigned long *);
int   k_link(const unsigned short *, unsigned short *, unsigned long *);
int   k_to_windows(const unsigned char *, unsigned long, unsigned short *);
int   k_to_disk(const unsigned short *, unsigned long, unsigned char *);

static int check_names(const char *dir)
{
    unsigned long obj, mode, links, size, count = 0, i, got_obj, got_mode, got_links, attributes, returned;
    unsigned __int64 got_size;
    char path[1100], wide[1100], raw[1100];
    unsigned short name[300], shown[300], back[300], target[1100];
    unsigned long rest;
    unsigned char disk[600], again[600], data[700], want[700];
    int failures = 0, length;
    void *first, *second;
    FILE *list, *f;

    snprintf(path, sizeof(path), "%s\\reiserfs.img", dir);
    Image = fopen(path, "rb");
    snprintf(path, sizeof(path), "%s\\noms.txt", dir);
    list = fopen(path, "r");
    if (!Image || !list || !k_mount()) { printf("  ECHEC  image illisible\n"); return 2; }
    k_names_start();

    while (fscanf(list, "%lu %lu %lu %lu %1099s %1099s", &obj, &mode, &links, &size, wide, raw) == 6) {
        unsigned long chars = (unsigned long) strlen(wide) / 4, bytes = (unsigned long) strlen(raw) / 2, v;
        name[0] = '\\';
        for (i = 0; i < chars; i++) { sscanf(wide + i * 4, "%4lx", &v); name[i + 1] = (unsigned short) v; }
        name[chars + 1] = 0;
        for (i = 0; i < bytes; i++) { sscanf(raw + i * 2, "%2lx", &v); disk[i] = (unsigned char) v; }
        count++;
        length = k_to_windows(disk, bytes, back);
        if (length != (int) chars || memcmp(back, name + 1, chars * 2) ||
            k_to_disk(name + 1, chars, again) != (int) bytes || memcmp(again, disk, bytes)) {
            printf("  ECHEC  nom %s : conversion\n", raw);
            failures++;
            continue;
        }
        got_obj = 0;
        if (!k_open(name, &got_obj, &got_mode, &got_links, &got_size, shown, &attributes) || got_obj != obj || got_mode != mode ||
            got_links != links || got_size != size || memcmp(shown, name + 1, chars * 2 + 2) ||
            attributes != (FILE_ATTRIBUTE_NORMAL | (mode >> 12 == 10 ? FILE_ATTRIBUTE_REPARSE_POINT : 0) |
                           (mode >> 12 == 4 || obj == 30 || obj == 37 || obj == 38 ? FILE_ATTRIBUTE_DIRECTORY : 0))) {
            printf("  ECHEC  nom %s : objet %lu au lieu de %lu\n", raw, got_obj, obj);
            failures++;
            continue;
        }
        if (mode >> 12 == 4) continue;
        snprintf(path, sizeof(path), "%s\\%lu.bin", dir, obj);
        f = fopen(path, "rb");
        if (!f || fread(want, 1, size, f) != size) return 2;
        fclose(f);
        returned = 0;
        if ((size && k_read(2, obj, 0, data, size, &got_size, &returned) < 0) || returned != size || memcmp(data, want, size)) {
            printf("  ECHEC  nom %s : contenu\n", raw);
            failures++;
        }
    }
    fclose(list);

#define OPEN(path) k_open(path, &got_obj, &got_mode, &got_links, &got_size, shown, &attributes)
#define EXPECT(test) if (!(test)) { printf("  ECHEC  %s\n", #test); failures++; }
    /* La casse : un seul noeud par fichier, et jamais un fichier pour un autre */
    first = OPEN(L"\\RELATIF");
    second = OPEN(L"\\relatif");
    EXPECT(first && first == second && !wcscmp(shown, L"relatif"));
    first = OPEN(L"\\Makefile");
    EXPECT(got_obj == 20);
    second = OPEN(L"\\makefile");
    EXPECT(got_obj == 21 && first != second);
    second = OPEN(L"\\MAKEFILE");
    EXPECT(second && (got_obj == 20 || got_obj == 21));
    /* Deux noms du meme fichier sont deux noeuds, avec la meme cle */
    first = OPEN(L"\\nom1");
    EXPECT(got_obj == 22);
    second = OPEN(L"\\nom2");
    EXPECT(got_obj == 22 && first != second);
#define LINK(path, want, after) EXPECT(k_link(path, target, &rest) && !wcscmp(target, want) && rest == 2 * wcslen(after) && \
                                       !wcscmp((path) + wcslen(path) - rest / 2, after))
    LINK(L"\\relatif", L"Makefile", L"");
    LINK(L"\\absolu", L"\\usr\\share\\doc", L"");
    LINK(L"\\casse", L"nulle part", L"");
    LINK(L"\\boucle1\\x", L"boucle2", L"\\x");
    LINK(L"\\sort", L"..\\..\\dehors", L"");
    LINK(L"\\vers dossier\\dedans", L"dossier", L"\\dedans");
    LINK(L"\\VERS DOSSIER\\absent\\y", L"dossier", L"\\absent\\y");
    LINK(L"\\rond", L"\\dossier\\..\\dossier\\.", L"");
    LINK(L"\\vers dedans", L"dossier\\dedans", L"");
    EXPECT(!k_link(L"\\Makefile", target, &rest));
    EXPECT(!k_link(L"\\dossier", target, &rest));
    /* Sans la demande de suivre, rien n'est ouvert derriere un lien */
    EXPECT(OPEN(L"\\dossier\\dedans"));
    EXPECT(!OPEN(L"\\vers dossier\\dedans"));
    EXPECT(!OPEN(L"\\boucle1\\x"));
    EXPECT(!OPEN(L"\\Makefile\\x"));
    EXPECT(!OPEN(L"\\absent"));

    /* Tout nom, meme fait d'octets au hasard, revient a l'identique */
    for (i = 0; i < 200000; i++) {
        unsigned long len = 1 + next_random() % 12, j;
        for (j = 0; j < len; j++) {
            do disk[j] = (unsigned char) (next_random() % 3 ? 0x80 + next_random() % 128 : next_random()); while (!disk[j] || disk[j] == '/');
        }
        length = k_to_windows(disk, len, back);
        if (length <= 0 || k_to_disk(back, length, again) != (int) len || memcmp(again, disk, len)) {
            printf("  ECHEC  nom au hasard %lu\n", i);
            return 1;
        }
        for (j = 0; j < (unsigned long) length; j++)
            if (back[j] < 32 || (back[j] < 128 && strchr("\"*:<>?\\|/", back[j]))) { printf("  ECHEC  caractere refuse par Windows\n"); return 1; }
    }
    /* Une moitie de caractere venue de Windows est refusee */
    EXPECT(k_to_disk(L"\xD800x", 2, again) == -1);
    EXPECT(k_to_disk(L"\xDC00", 1, again) == -1);
    if (!failures) printf("  %lu noms, liens et fichiers speciaux, 200000 noms au hasard : corrects\n", count);
    return failures || !count;
}
