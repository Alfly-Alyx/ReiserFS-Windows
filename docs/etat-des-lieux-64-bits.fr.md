# rfsd en 64 bits sous Windows 10 et 11

[English](etat-des-lieux-64-bits.md)

Établi le 27 décembre 2026 sur le code CVS du 1er août 2005, publié sur https://sourceforge.net/projects/rfsd/ et non repris ici. Le dépôt est depuis passé à la 0.27b : voir la [feuille de route](feuille-de-route.fr.md). Les notes de version de Bo Brantén confirment le point 6, corrigé en 0.25.

## En bref

- Le code de 2005 ne compile pas tel quel en x64 avec le WDK actuel.
- Avec quatre adaptations sur une copie de travail, le pilote compile et se lie en x64. **Il n'a été ni chargé ni testé**, rien ne prouve encore qu'il fonctionne.
- Un dépassement de mémoire visible dans le code explique très probablement les écrans bleus `BAD_POOL_HEADER` signalés dès 2005. Il faut le corriger avant tout essai.
- Bo Brantén a poursuivi ce pilote après 2005. Il annonce le support de Vista 64 bits dès la 0.25 (2008) et une 0.27b (2024) qui se compile avec un WDK récent. C'est la base conseillée pour la suite. Son code n'a pas encore été examiné ici.
- La signature du pilote est l'autre obstacle, surtout sous Windows 11.

## Essai de compilation x64

Outils : MSVC 14.44.35207, WDK 10.0.26100.0, x64, mode debug (`DBG=1`), sans `write.c`.

| Étape | Résultat |
|---|---|
| Code d'origine | Échec des 25 fichiers du pilote (et de `write.c`, essayé en plus) |
| `ntifs.h` du WDK au lieu de celui de 2003, `__debugbreak()` au lieu de `__asm { int 3 }` | 23 fichiers sur 25 compilent |
| Correction de `dircontrol.c` et `fastio.c` | 25 sur 25 |
| Tables de caractères `nls` | Compilent sans changement |
| Édition de liens | Réussie, aucun symbole manquant |

Le contrôle de pile (`/GS`) était désactivé et le fichier de ressources n'était pas inclus. Ces adaptations ne sont pas dans le dépôt, qui contient le code d'origine.

## À corriger dans le code

### Bloquant pour compiler

1. `ntifs.h` est une version libre de 2003 qui entre en conflit avec les en-têtes du WDK. Utiliser celui du WDK.
2. `rfsdfs.h:27` : assembleur en ligne, non accepté par MSVC en x64.
3. `dircontrol.c:364-368` : `PEXTENDED_IO_STACK_LOCATION` n'existe pas dans le WDK. `PIO_STACK_LOCATION` convient.
4. `fastio.c:925` : lecture directe de `ImageFileName` dans une structure interne de Windows.
5. Projet de compilation : `Sources`, `nmake` et un `.vcproj` de 2003 sont à remplacer par un projet MSBuild/WDK.

### Bloquant pour essayer

6. **Dépassement de mémoire à la lecture d'un fichier**, `rfsd.c:682-684`. La mémoire est réservée pour `i_size / BlockSize + 3` éléments, puis effacée sur `sd_blocks + 1` éléments. ReiserFS compte `sd_blocks` en unités de 512 octets : avec des blocs de 4 Ko, l'effacement porte sur environ huit fois trop d'éléments. Cela correspond aux plantages à l'ouverture d'un fichier des tickets 1, 3, 5 et 6 et du forum. Conclusion tirée de la lecture du code, plantage non reproduit.
7. **Structures du noyau compactées**, `rfsdfs.h:22` à `789` : `#pragma pack(1)` s'applique aussi aux structures internes du pilote. En x64, des pointeurs, listes et verrous se retrouvent mal alignés (mesuré : `RFSD_VCB.FcbList` à 0x16C, `RFSD_FCB.FileLockAnchor` à 0x14C, `RFSD_MCB.Parent` à 0x0C, `RFSD_IRP_CONTEXT.FileObject` à 0x26). Le compactage doit être limité aux structures présentes sur le disque.

### À traiter pour un pilote fiable

8. Mémoire non paginée allouée avec `ExAllocatePool(NonPagedPool, ...)`, donc exécutable. À passer en `ExAllocatePool2` ou `NonPagedPoolNx`, notamment pour l'intégrité de la mémoire (HVCI).
9. Taille de partition lue avec `IOCTL_DISK_GET_PARTITION_INFO` (`memory.c:1390`), prévu pour les disques MBR. En cas d'échec, le code prend la géométrie du disque, moins exacte. Utiliser `IOCTL_DISK_GET_PARTITION_INFO_EX` ou `IOCTL_DISK_GET_LENGTH_INFO` pour le GPT.
10. Bogues annoncés comme corrigés par Bo Brantén en 2008, donc à rechercher dans ce code : dossiers listés en plusieurs appels, fin de fichier manquante, erreur dans `RfsdReadInode()`. La 0.27 corrige aussi des fuites de mémoire.
11. Installation : aucun fichier INF, et le `.reg` fourni n'indique pas le chemin du `.sys` (ticket 4).

Écriture : absente. `write.c` vient d'Ext2fsd et n'est pas une implémentation ReiserFS. Hors du périmètre d'un portage 64 bits.

## Signature du pilote

| Situation | Windows 10 (1607 et suivants) | Windows 11 24H2 et suivants |
|---|---|---|
| Pilote signé via Microsoft (WHCP) | Accepté | Accepté |
| Ancienne signature croisée (cas annoncé de la 0.25.5-signed) | Accepté sous conditions, par exemple certificat émis avant le 29 juillet 2015 | Confiance par défaut retirée depuis avril 2026 : audit, puis blocage hors liste d'exceptions |
| Pilote signé pour les tests | Mode `testsigning`, Secure Boot désactivé | Mode `testsigning`, Secure Boot désactivé |

Pour un usage personnel ou des essais, le mode test suffit, de préférence dans une machine virtuelle. Pour une diffusion, il faut passer par le Hardware Dev Center de Microsoft. Selon Microsoft, un administrateur peut désactiver la nouvelle politique de Windows 11 depuis la mise à jour de juillet 2026, ce qui réduit la sécurité du PC.

## Anciennes issues

Récupérées depuis SourceForge : 7 bugs, 3 demandes et 6 sujets de forum, dans [issues-sourceforge](issues-sourceforge). Les adresses e-mail sont masquées et les commentaires en double retirés.

| Ticket | Sujet | Lecture actuelle |
|---|---|---|
| Bugs 1, 3, 5, 6 | Écrans bleus, surtout `BAD_POOL_HEADER` | Très probablement le point 6 |
| Bug 2 | `PAGE_FAULT_IN_NONPAGED_AREA` d'après la description | Cause non établie, le point 6 est possible |
| Bug 4 | Installation incomplète | Confirmé, point 11 |
| Bug 7 | Plantage dans certains dossiers, disque protégé en écriture | Plantage non établi ; la lecture seule est voulue |
| Demande 1 | Installateur | Point 11 |
| Demande 2 | Écriture | Non prise en charge |
| Demande 3 | x64 | Objet de ce document |

La liste de diffusion (2005-2014) a été parcourue par sujets et partiellement lue. Elle n'est pas archivée ici : https://sourceforge.net/p/rfsd/mailman/rfsd-reiserdriver/

## Suite conseillée

1. Examiner la 0.27b de Bo Brantén et la comparer à ce code.
2. La compiler en x64, puis vérifier les points 6 à 9.
3. L'essayer en mode test dans une machine virtuelle, sur une image ReiserFS et jamais sur un disque utile, avec Driver Verifier.
4. Refaire les essais sous Windows 10 puis Windows 11.

ReiserFS a été retiré de Linux en version 6.13 : pour créer des images d'essai, il faut un noyau plus ancien. Bo Brantén en propose aussi sur son site.

## Sources

- Version de Bo Brantén : https://www.acc.umu.se/~bosse/
- Annonces 0.25 à 0.25.2 : https://sourceforge.net/p/rfsd/mailman/rfsd-reiserdriver/?viewmonth=200809
- Règles de signature : https://learn.microsoft.com/en-us/windows-hardware/drivers/install/kernel-mode-code-signing-policy--windows-vista-and-later-
- Politique Windows 11 d'avril 2026 : https://support.microsoft.com/en-us/windows/hardware/drivers/the-windows-driver-policy
- Retrait de ReiserFS de Linux : https://phoronix.com/news/ReiserFS-Deleted-Linux-6.13
