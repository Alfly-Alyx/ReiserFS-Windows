# Tests

[English](README.md)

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

Les tests `arbre` et `nombreux` passent une seconde fois avec des changements groupés, comme dans le pilote : les validations viennent à des moments choisis au hasard. Après une coupure, le volume doit être exactement comme après l'une des opérations faites depuis la dernière validation. Un fichier changé depuis peut déjà avoir un contenu plus récent.

Parmi les opérations d'`arbre` se trouvent des étapes de défragmentation et de TRIM, qui ne doivent rien changer de visible. Un bloc annoncé libre est rempli de n'importe quoi, comme un disque peut le faire. `nombreux` écrit huit fichiers à tour de rôle, en plus de 2 000 morceaux, puis remet chacun d'un seul tenant.

Après chaque opération, le PC est censé avoir dormi : le pilote contrôle donc chaque fois que le disque est resté comme il l'a laissé. `nombreux` finit par un volume monté par un autre système pendant la veille : plus rien ne doit être écrit avant le montage suivant.

Avec `-Vide VIDE`, une image vide de 256 Mo faite par `mkreiserfs`, `nombreux` crée puis supprime 20000 noms dans un dossier, des noms de même empreinte, un gros fichier avec des trous, et remplit le disque.

L'image vient de `make_image.py`, écrit d'après le format décrit dans `sys/inc/reiserfs.h`. Elle ne remplace pas un essai sur une image créée par `mkreiserfs`, ni un essai du pilote dans Windows.
