# Tests

[English](#english) | [Français](#français)

## English

`pwsh tests/run-tests.ps1` builds the driver's real `rfsd.c`, `rfsdblock.c`, `read.c`, `journal.c`, `transact.c`, `tree.c` and `object.c` into a normal program and reads a small generated ReiserFS image. No driver is loaded and no administrator rights are needed. Requirements: Visual Studio Build Tools, WDK, Python 3.

| Group | What it checks |
|---|---|
| `base` | Full files, tails split over two leaves |
| `decalage` | Reads that do not start on a block boundary |
| `creux` | Sparse files, unallocated blocks must read as zeros |
| `abime` | Inconsistent metadata must not overflow memory |
| `journal` | Same files on an unplugged volume, whose tree is only good in the journal |
| `hasard` | 3000 randomly damaged trees must not crash the reader |

With `-Image IMAGE`, every file of a real ReiserFS image is read too, and `coupures` changes 60 of its files in memory through the journal. It then replays 3000 power cuts: writes still in the disk's cache may be missing or half done, and one recovery in two is itself cut. Each time, every file must hold its old or its new contents. `-Fsck reiserfsck.exe` also checks some of these states with `reiserfsck`, on a copy. The image given is never written to.

`arbre` makes 500 random operations: create, write, change the size, rename, move, replace and delete files and folders. After each one it walks the whole tree and compares the used blocks with the bitmaps. It then replays 2500 cuts: the volume must be exactly as before or as after the operation that was cut, and new operations must work. Only the bytes of an interrupted overwrite may be a mix. A fifth argument to `lecture.exe -arbre` gives another random sequence.

With `-Vide EMPTY`, an empty image of 256 MB made by `mkreiserfs`, `nombreux` creates and deletes 20000 names in one folder, names with the same hash, a large file with holes, and fills the disk.

The image comes from `make_image.py`, written from the format described in `sys/inc/reiserfs.h`. It does not replace a test on an image made by `mkreiserfs`, nor a test of the driver inside Windows.

## Français

`pwsh tests/run-tests.ps1` compile les vrais `rfsd.c`, `rfsdblock.c`, `read.c`, `journal.c`, `transact.c`, `tree.c` et `object.c` du pilote dans un programme ordinaire, qui lit une petite image ReiserFS générée. Aucun pilote n'est chargé et aucun droit administrateur n'est nécessaire. Il faut Visual Studio Build Tools, le WDK et Python 3.

| Groupe | Vérification |
|---|---|
| `base` | Fichiers complets, fins de fichier réparties sur deux feuilles |
| `decalage` | Lectures qui ne commencent pas au début d'un bloc |
| `creux` | Fichiers creux, les blocs non alloués doivent donner des zéros |
| `abime` | Des métadonnées incohérentes ne doivent pas faire déborder la mémoire |
| `journal` | Mêmes fichiers sur un volume arraché, dont l'arbre n'est bon que dans le journal |
| `hasard` | 3000 arbres abîmés au hasard ne doivent pas faire planter la lecture |

Avec `-Image IMAGE`, tous les fichiers d'une vraie image ReiserFS sont aussi lus, et `coupures` modifie 60 de ses fichiers en mémoire, à travers le journal. Il rejoue ensuite 3000 coupures : les écritures encore dans le cache du disque peuvent manquer ou n'être faites qu'à moitié, et une reprise sur deux est elle-même coupée. À chaque fois, chaque fichier doit avoir son ancien ou son nouveau contenu. `-Fsck reiserfsck.exe` fait aussi contrôler une partie de ces états par `reiserfsck`, sur une copie. L'image donnée n'est jamais modifiée.

`arbre` fait 500 opérations au hasard : créer, écrire, changer la taille, renommer, déplacer, remplacer et supprimer des fichiers et des dossiers. Après chacune, il parcourt tout l'arbre et compare les blocs utilisés aux tables de blocs. Il rejoue ensuite 2500 coupures : le volume doit être exactement comme avant ou comme après l'opération coupée, et de nouvelles opérations doivent réussir. Seuls les octets d'un remplacement interrompu peuvent être mélangés. Un cinquième argument à `lecture.exe -arbre` donne un autre tirage.

Avec `-Vide VIDE`, une image vide de 256 Mo faite par `mkreiserfs`, `nombreux` crée puis supprime 20000 noms dans un dossier, des noms de même empreinte, un gros fichier avec des trous, et remplit le disque.

L'image vient de `make_image.py`, écrit d'après le format décrit dans `sys/inc/reiserfs.h`. Elle ne remplace pas un essai sur une image créée par `mkreiserfs`, ni un essai du pilote dans Windows.
