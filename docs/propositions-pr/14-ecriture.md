# Write through the journal, off by default

## English

The driver could only read. It can now create, write, resize, rename, move, replace and delete files and folders.

Every change of the tree goes through the ReiserFS journal, so a disk unplugged at any time stays consistent. File contents are not in the journal, as in Linux by default: an interrupted overwrite can mix old and new contents.

**Off by default.** `WritingSupport` = 1 in `HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters` turns it on. Without it, nothing changes. The installation guide of ReiserFS for Windows sets it. Only format 3.6 volumes whose names are sorted by `r5` can be written.

**Known limits:** the end of small files takes a whole block; Linux extended attributes are not deleted with their file; the Linux kernel has read changed volumes in one test only, every file identical.

**Branch:** `ajout/ecriture-journalisee` (`transact.c`, `tree.c`, `object.c`, `change.c`).

**Checked:** off Windows, 150,000 simulated cuts leave the volume exactly as before or after the operation. Windows Server 2022, x64: 1,800 random operations give the same result as NTFS, `robocopy`, full disk, four unpluggings of a virtual disk during writing, `reiserfsck` clean every time. Not tried on Windows 10 or 11, nor on a real disk.

**Issues:** Fixes #9 ([SourceForge feature request 2](https://sourceforge.net/p/rfsd/feature-requests/2/)). Refs #7 ([SourceForge bug 7](https://sourceforge.net/p/rfsd/bugs/7/)).

## Français

Le pilote ne savait que lire. Il peut maintenant créer, écrire, redimensionner, renommer, déplacer, remplacer et supprimer des fichiers et des dossiers.

Chaque changement de l'arbre passe par le journal de ReiserFS : un disque arraché à tout moment reste cohérent. Le contenu des fichiers n'est pas dans le journal, comme sous Linux par défaut : un remplacement interrompu peut mélanger ancien et nouveau contenu.

**Éteinte par défaut.** `WritingSupport` = 1 dans `HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters` l'allume. Sans cela, rien ne change. Le guide d'installation de ReiserFS for Windows la met. Seuls les volumes au format 3.6 dont les noms sont classés par `r5` peuvent être écrits.

**Limites connues :** la fin des petits fichiers prend un bloc entier ; les attributs étendus de Linux ne sont pas supprimés avec leur fichier ; le noyau Linux n'a relu des volumes modifiés que dans un essai, tous les fichiers identiques.

**Branche :** `ajout/ecriture-journalisee` (`transact.c`, `tree.c`, `object.c`, `change.c`).

**Vérifié :** hors de Windows, 150 000 coupures simulées laissent le volume exactement comme avant ou après l'opération. Windows Server 2022, x64 : 1 800 opérations au hasard donnent le même résultat que NTFS, `robocopy`, disque plein, quatre arrachages d'un disque virtuel pendant l'écriture, `reiserfsck` sans erreur à chaque fois. Non essayé sous Windows 10 ou 11, ni sur un vrai disque.

**Issues :** Fixes #9 ([SourceForge feature request 2](https://sourceforge.net/p/rfsd/feature-requests/2/)). Refs #7 ([SourceForge bug 7](https://sourceforge.net/p/rfsd/bugs/7/)).
