# Use natural alignment for in-memory structures

## English

pragma pack(1) also covered the driver's own structures, so on x64 some lists, locks and pointers were misaligned. On-disk structures stay packed in reiserfs.h, and their sizes are now checked at compile time.

**Checked:** x64 Release build with the size checks. The driver was not loaded in Windows.

**Issues:** Refs #10 ([SourceForge feature request 3](https://sourceforge.net/p/rfsd/feature-requests/3/)).

## Français

pragma pack(1) couvrait aussi les structures internes du pilote : en x64, des listes, verrous et pointeurs étaient mal alignés. Les structures du disque restent compactées dans reiserfs.h et leur taille est contrôlée à la compilation.

**Vérifié :** Compilation x64 Release avec les contrôles de taille. Le pilote n'a pas été chargé dans Windows.

**Issues :** Refs #10 ([SourceForge feature request 3](https://sourceforge.net/p/rfsd/feature-requests/3/)).
