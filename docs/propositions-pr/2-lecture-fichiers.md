# Fix unaligned reads and sparse files

## English

RfsdReadInode() always read from the start of the first block. An uncached read aligned on a sector but not on a block returned the wrong bytes without an error. Unallocated blocks of sparse files returned the content of block 0 of the partition instead of zeros. When the size of a file goes past what its items describe (after ftruncate, for example), the end of the buffer was left untouched and the read reported success.

**Checked:** The unaligned and sparse test groups fail before and pass after. x64 Release build. The driver was not loaded in Windows.

**Issues:** none reported.

## Français

RfsdReadInode() lisait toujours depuis le début du premier bloc. Une lecture sans cache alignée sur un secteur, mais pas sur un bloc, renvoyait de mauvais octets sans erreur. Les blocs non alloués des fichiers creux renvoyaient le contenu du bloc 0 de la partition au lieu de zéros. Quand la taille d'un fichier dépasse ce que ses éléments décrivent (après ftruncate, par exemple), la fin de la mémoire de l'appelant n'était pas remplie et la lecture était annoncée réussie.

**Vérifié :** Les groupes de tests « decalage » et « creux » échouent avant et passent après. Compilation x64 Release. Le pilote n'a pas été chargé dans Windows.

**Issues :** aucune signalée.
