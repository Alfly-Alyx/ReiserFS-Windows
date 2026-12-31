# Reject inconsistent metadata instead of overflowing

## English

RfsdBuildBDL2() sized its block list from the file size but filled it from the items found on disk, without a limit. A damaged or crafted volume could overwrite kernel memory. It now returns STATUS_FILE_CORRUPT_ERROR. Items that extend past their block are refused too.

Every tree block is now checked before use: level, item count, item and entry positions, block numbers. The depth of the walk is limited, so a node that points to itself no longer loops.

**Checked:** The damaged volume test crashes before and returns a clean error after. With 3000 randomly damaged trees, the old code crashes on the first one and the new code reads or refuses them all without crashing. x64 Release build. The driver was not loaded in Windows.

**Issues:** these crashes were never reproduced on Windows XP, so they are only cited. Refs #1 ([SourceForge bug 1](https://sourceforge.net/p/rfsd/bugs/1/)). Refs #2 ([SourceForge bug 2](https://sourceforge.net/p/rfsd/bugs/2/)). Refs #3 ([SourceForge bug 3](https://sourceforge.net/p/rfsd/bugs/3/)). Refs #5 ([SourceForge bug 5](https://sourceforge.net/p/rfsd/bugs/5/)). Refs #6 ([SourceForge bug 6](https://sourceforge.net/p/rfsd/bugs/6/)). Refs #7 ([SourceForge bug 7](https://sourceforge.net/p/rfsd/bugs/7/)). Refs #11 ([mailing list, 213787](https://sourceforge.net/p/rfsd/mailman/message/213787/)).

## Français

RfsdBuildBDL2() dimensionnait sa liste de blocs d'après la taille du fichier, mais la remplissait d'après les éléments du disque, sans limite. Un volume abîmé ou piégé pouvait écraser la mémoire du noyau. La fonction renvoie maintenant STATUS_FILE_CORRUPT_ERROR. Les éléments qui dépassent de leur bloc sont aussi refusés.

Chaque bloc de l'arbre est maintenant contrôlé avant usage : niveau, nombre d'éléments, positions des éléments et des entrées, numéros de blocs. La profondeur du parcours est limitée : un nœud qui se désigne lui-même ne boucle plus.

**Vérifié :** Le test du volume abîmé plante avant et renvoie une erreur propre après. Avec 3000 arbres abîmés au hasard, l'ancien code plante dès le premier ; le nouveau les lit ou les refuse tous sans planter. Compilation x64 Release. Le pilote n'a pas été chargé dans Windows.

**Issues :** ces plantages n'ont pas été reproduits sous Windows XP, elles sont donc seulement citées. Refs #1 ([SourceForge bug 1](https://sourceforge.net/p/rfsd/bugs/1/)). Refs #2 ([SourceForge bug 2](https://sourceforge.net/p/rfsd/bugs/2/)). Refs #3 ([SourceForge bug 3](https://sourceforge.net/p/rfsd/bugs/3/)). Refs #5 ([SourceForge bug 5](https://sourceforge.net/p/rfsd/bugs/5/)). Refs #6 ([SourceForge bug 6](https://sourceforge.net/p/rfsd/bugs/6/)). Refs #7 ([SourceForge bug 7](https://sourceforge.net/p/rfsd/bugs/7/)). Refs #11 ([liste de diffusion, 213787](https://sourceforge.net/p/rfsd/mailman/message/213787/)).
