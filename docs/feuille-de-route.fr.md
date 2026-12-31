# Feuille de route

[English](feuille-de-route.md)

Établie le 27 décembre 2026. Base : rfsd 0.27b de Bo Brantén (24 juin 2024). Le code de 2005 est sur https://sourceforge.net/projects/rfsd/.

## Où en est la 0.27b

- Elle compile en x64 sans modification avec Visual Studio Build Tools 2022 et le WDK 10.0.26100.0, en Debug et en Release.
- Elle corrige déjà le dépassement de mémoire de 2005 (`RfsdBuildBDL2`, corrigé en 0.25), la liste des dossiers et les fins de fichier.
- Licence : GPL v2 ou ultérieure, texte fourni dans `COPYING.TXT`.
- Elle est en lecture seule et **ignore le journal** du volume. Après un arrêt brutal sous Linux, elle peut donc montrer un état ancien ou incohérent. Corrigé dans `ajout/relecture-journal`.
- Compilée telle quelle avec ce WDK, elle ne se charge pas sous Windows 10 : voir `fix/chargement-windows-10`.

## Corrections prêtes

| Branche | Problème dans la 0.27b | Vérification |
|---|---|---|
| `tests/lecture` | Aucun test | 20 cas de lecture, sans charger de pilote |
| `fix/lecture-fichiers` | Mauvaises données si une lecture sans cache commence au milieu d'un bloc ; contenu du bloc 0 au lieu de zéros dans les fichiers creux ; mémoire non remplie quand un fichier finit par un trou | Reproduit puis corrigé dans les tests |
| `fix/volume-abime` | Un volume abîmé fait déborder la mémoire du noyau | Reproduit puis corrigé dans les tests, dont 3000 arbres abîmés au hasard. Reste à revoir dans le bac à sable, qui s'est arrêté en ouvrant un tel volume |
| `fix/alignement-x64` | Listes, verrous et pointeurs mal alignés en x64 | Compilation et contrôle des tailles |
| `fix/memoire-non-executable` | Mémoire du noyau exécutable, déconseillée avec l'intégrité de la mémoire | Compilation seulement |
| `fix/chargement-windows-10` | Compilé avec le WDK 26100, le pilote demandait quatre fonctions absentes de Windows 10 et ne se chargeait pas (erreur 127) | Constaté dans le bac à sable ; après correction, le pilote s'y charge et relit 3483 fichiers sur 3483 à l'identique |
| `fix/demontage` | Démontage forcé ou arrachage : le volume était libéré alors que des fichiers étaient encore ouverts ; un volume verrouillé de nouveau pendant qu'il était monté pouvait planter Windows | Windows Server 2022 : arrachage pendant des écritures, comparé à NTFS, 18 contrôles |
| `fix/montage-echoue` | Un montage raté laissait le cache du volume derrière lui, et pouvait être annoncé réussi quand la mémoire manquait ; un disque débranché pendant le montage faisait planter Windows | Plantage constaté, puis disparu, sous Windows Server 2022 ; le reste : compilation seulement |
| `ajout/ecriture-volume-verrouille` | `chkdsk /F` et `format` ne pouvaient pas écrire sur un volume monté par rfsd. Seul le programme qui a verrouillé le volume le peut désormais | Compilation seulement |
| `ajout/relecture-journal` | Après un arrachage, le pilote montrait un état ancien, ou plus aucun fichier | 3483 fichiers sur 3483 relus avec 866 blocs bons seulement dans le journal |
| `ajout/montage-automatique` | Aucune lettre donnée aux volumes ReiserFS, que Windows cache même au gestionnaire de montage | Windows Server 2022 |
| `fix/noms` | Accents faux, noms invalides, `Makefile` confondu avec `makefile` | Tests et Windows Server 2022 |
| `fix/taille-partition-gpt` | Taille de partition approximative sur les disques GPT | Compilation seulement |

`integration/0.28` les réunit toutes, avec l'écriture et la création de liens : tous les tests passent, compilation x64 sans avertissement. Les textes des PR sont dans [propositions-pr](propositions-pr).

Bo Brantén n'a pas de dépôt public pour rfsd, seulement des archives sur son site. Les PR peuvent donc être ouvertes dans ce dépôt, et les correctifs lui être proposés par e-mail.

## Fonctions demandées

rfsd reste un pilote natif de Windows : ni WinFsp ni Dokan.

### 1. Montage automatique

Écrit dans la branche `ajout/montage-automatique` et essayé sous Windows Server 2022 : lettre donnée, retirée, changée, gardée au rebranchement, montage dans un dossier, partitions cachées ou sans lettre respectées, `mountvol /N` respecté. Une seule différence avec NTFS : une partition Linux « sans lettre » reste invisible. À essayer : le démarrage, le disque hors ligne, la veille prolongée. Le pilote surveille l'arrivée des volumes. Quand l'un d'eux contient un superbloc ReiserFS, il demande la prochaine lettre libre au gestionnaire de montage de Windows. Une lettre existante est gardée, et `mountvol /N` coupe cette attribution. Aucun service ni programme à part n'est nécessaire.

Il n'y a pas d'installateur. Le [guide](https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/integration/0.28/outils/INSTALLATION.fr.md) donne les commandes pour installer, mettre à jour et retirer le pilote à la main. Elles inscrivent le pilote, démarré avec Windows et écriture allumée, et montent les disques ReiserFS déjà branchés.

Windows ne décharge pas un pilote de système de fichiers : une mise à jour et une désinstallation demandent donc un redémarrage. Un essai lance les commandes du guide telles quelles sous Windows Server 2022, sauf le redémarrage, laissé aux VM.

### 2. Arrachage sans démontage

En lecture seule, le pilote n'écrit rien sur le disque : l'arracher ne peut pas abîmer les données. Vérifié sous Windows Server 2022 avec un fichier et un dossier ouverts.

Avec l'écriture, ce que le journal peut garantir est que **le système de fichiers reste cohérent** après un arrachage. Aucun pilote ne peut sauver des données que le disque n'a pas encore reçues. On peut réduire ce risque en écrivant sans attendre sur les disques amovibles et en validant le journal souvent.

Fait :
1. relire le journal au montage, en mémoire, sans modifier le disque : `ajout/relecture-journal` ;
2. modifier le volume par transactions, en vidant le cache du disque aux bons moments : `ajout/ecriture-journalisee` ;
3. agrandir, raccourcir, créer, renommer, déplacer, remplacer et supprimer fichiers et dossiers, dans la même branche (`tree.c` et `object.c`) ;
4. simuler des coupures à tout moment. Sur 60 suites de 500 opérations au hasard et 150 000 coupures, le volume est toujours exactement dans l'état d'avant ou d'après l'opération coupée. `reiserfsck` ne trouve aucune erreur sur les états qu'il a contrôlés. Des fautes ajoutées exprès dans le code sont bien vues par ces essais.

Limites connues :
- format 3.6 et noms classés par `r5` seulement, ce que `mkreiserfs` choisit par défaut. Les autres volumes restent en lecture seule ;
- le contenu des fichiers n'est pas dans le journal, comme sous Linux par défaut : un remplacement interrompu peut mélanger ancien et nouveau contenu ;
- une très grosse écriture ou suppression se fait en plusieurs transactions. Interrompue, elle laisse un volume correct, mais un fichier plus court que prévu ;
- la fin des petits fichiers est rangée dans un bloc entier, ce qui prend plus de place ;
- les attributs étendus de Linux ne sont pas supprimés avec leur fichier ;
- le noyau Linux n'a relu des volumes modifiés que dans l'essai de LUKS et LVM : tous les fichiers identiques, `reiserfsck` de Linux sans erreur.

Reliée au pilote dans `ajout/ecriture-journalisee` (`change.c`), éteinte par défaut ; les commandes du guide d'installation l'allument (`WritingSupport` = 1). Sous Windows Server 2022, 76 contrôles sur 76 passent : 1 800 opérations au hasard comparées à NTFS, `robocopy`, disque plein, quatre arrachages d'un disque virtuel pendant l'écriture. `reiserfsck` ne trouve ensuite aucune erreur. Windows refuse les clichés instantanés (`vssadmin`) pour ce volume.

Transactions regroupées, dans `ajout/regroupement`, pour écrire plus vite de nombreux petits fichiers. Les changements sont validés ensemble au bout d'une seconde environ, au lieu d'un par un. Ils le sont aussitôt quand un programme vide un fichier ou écrit sans cache. Sur un disque qui peut être arraché, ils le sont aussi quand un fichier modifié est fermé et après chaque nouveau nom, renommage ou suppression. Les blocs modifiés vont à leur place définitive plus tard, plusieurs validations ensemble : d'ici là, le journal les garde, et le montage suivant finit le travail après une coupure. Sur un disque dans l'ordinateur, le contenu des fichiers attend d'abord dans le cache de Windows, comme avec NTFS. Après une coupure, le volume est exactement tel que l'une des opérations faites depuis la dernière validation l'a laissé. Un bloc libéré dans un groupe ne resert pas avant la validation. Réussi hors de Windows avec 2 500 coupures sur chacune de trois suites ; des fautes ajoutées exprès sont bien vues. Sous Windows Server 2022, 1 000 petits fichiers prennent 2 secondes au lieu de 20 environ.

Volumes abîmés, dans `ajout/volume-abime`. Quand le pilote rencontre une chose impossible dans un volume, quand `reiserfsck` l'a marqué, ou quand son journal est illisible, l'écriture s'arrête : le volume se lit encore. Le pilote répond `VOLUME_IS_DIRTY` à `FSCTL_IS_VOLUME_DIRTY`, envoie l'évènement `GUID_IO_VOLUME_NEED_CHKDSK` et note l'évènement 55 dans le journal Système, pour qu'un programme propose une réparation. Un dossier ou un fichier qui ne peut pas être lu en entier donne maintenant une erreur : avant, un dossier pouvait être montré sans une partie de ses fichiers. Après la réparation, l'écriture revient sans redémarrer. Un disque simplement arraché n'est pas signalé, et le pilote ne note aucun évènement pour lui. Un volume au journal illisible est maintenant monté en lecture seule : avant, Windows le montrait comme RAW et proposait de le formater. Essayé sous Windows Server 2022 (120 contrôles dans l'essai des volumes abîmés). Limites connues : un défaut n'est vu que quand le pilote le rencontre ; s'il n'est pas réparé, il est oublié au montage suivant, jusqu'à la prochaine rencontre, sauf la marque de `reiserfsck`. Le pilote n'a pas de fenêtre à lui : Windows ou VolFormat pose la question et appelle `urfsd.dll`. La fenêtre de réparation de Windows a été essayée sous Windows Server 2022 : refusée, rien n'est écrit ; acceptée, le volume est réparé et s'écrit de nouveau. Dans `integration/0.28`, le driver marque aussi le disque, et dit à Windows que le disque est parti puis revenu, une fois par montage, pour que Windows propose lui-même la réparation d'un dommage rencontré en cours d'usage. La tâche `Damage alert` fait de même à l'ouverture de session. Windows Server ne montre jamais ce message : à voir dans les VM. Les limites sont dans la [liste](bugs-et-limites.fr.md).

Veille prolongée, dans `ajout/veille` : si un autre système a modifié le volume pendant que le PC dormait, plus rien n'est écrit jusqu'au montage suivant. Pas encore essayé avec une vraie veille prolongée.

C'est de loin le plus gros morceau. `write.c` et une partie de `rfsd.c` viennent d'Ext2fsd, sont désactivés et ne conviennent pas à ReiserFS. ReiserFS ayant été retiré de Linux 6.13, la référence est le code des noyaux précédents, sous GPL v2.

### 3. Formatage

Sous Windows, le formatage n'est pas fait par le pilote mais par un programme qui verrouille le volume et écrit dessus. Écrit, essayé sur des images seulement :

- `mkreiserfs` de reiserfsprogs 3.6.27, porté sous Windows ;
- `urfsd.dll`, le module que `format X: /fs:rfsd` charge. Windows forme son nom avec « U » suivi du système de fichiers annoncé par le pilote. Vérifié dans les programmes de Windows 10 (19045) et 11 (26100) ;
- [VolFormat](https://github.com/Alfly-Alyx/VolFormat), la fenêtre de formatage. Branche `ajout/volformat` : `urfsd.dll` lui ajoute ReiserFS, avec une clé dans le registre. Cette branche fera l'objet d'une PR à part.

La fenêtre « Formater » de Windows reste à part : d'après WinBtrfs, sa liste est figée. rfsd n'ajoute pas d'entrée au clic droit ; notre essai reste dans l'historique de `integration/0.28` (commit b9693ae). VolFormat, lui, installe la sienne.

### 4. Réparation

Même principe, avec `reiserfsck`. `reiserfsck --check X:` vérifie sans rien écrire, `reiserfsck --fix-fixable X:` répare les erreurs simples. `chkdsk /F` vérifie d'abord et ne répare que s'il le faut : un volume sain n'est pas modifié et donne le code 0. Le `chkdsk` de Windows, seul, voit « RAW » et n'appelle pas `urfsd.dll` : VolFormat 1.1 apporte le module commun (`uraw.dll`) qui le fait, et rfsd n'en installe pas lui-même. La reconstruction complète reste une commande à part : `reiserfsck --rebuild-tree` peut perdre des données en cas d'interruption et doit être précédé d'une copie du disque.

### 5. Liens

- Suivis depuis Windows comme points d'analyse (« reparse points ») : `ajout/liens`, 42 contrôles sur 42 sous Windows Server 2022.
- Créés avec `mklink`, `/D`, `/J` et `/H` : `ajout/creation-liens`, vérifiés sous Windows Server 2022.
- ReiserFS n'a pas de jonction : `/J` est enregistré comme un lien symbolique relatif, que Linux suit aussi. Il se relit comme un lien symbolique. Une cible sur un autre volume est refusée. Déplacer un dossier qui contient un tel lien peut le casser.
- `mklink /H` refuse tout volume qui ne s'appelle pas NTFS. Comme WinBtrfs, le pilote donne ce nom à `cmd.exe` seulement, et seulement quand l'écriture est allumée.
- Supprimer ou renommer un lien ne touche jamais sa cible, même quand on supprime un dossier entier : vérifié dans les mêmes essais.

### 6. TRIM et défragmentation

Après l'écriture. L'optimisation doit être automatique, sans action de l'utilisateur, et suivre ce que Windows fait sur les disques NTFS.

Le `defrag` de Windows refuse le volume (0x8900002F). On n'intercepte rien : ce sera une tâche à nous, et une commande séparée pour la lancer à la main. Une commande commune à tous les pilotes pourra la remplacer.

Ce que Windows fait, relevé le 27 décembre 2026 :

| Point | Windows sur NTFS | Source |
|---|---|---|
| Lancement | Maintenance automatique, tous les 7 jours, rattrapage au bout d'un mois ; aucune heure fixe | tâche `ScheduledDefrag` de Windows 10 (19045) |
| Commande | `defrag -c -h -o -$` : tous les volumes, opération propre à chaque disque | la même tâche |
| Même commande sous Server 2022 et 2025 | `defrag -c -h -k -g -$`, tâche désactivée d'origine | relevé par le projet Ext4Fsd, non revérifié ici |
| Priorité | Normale (`-h`), et non basse | defrag |
| Batterie | Ne démarre pas sur batterie, s'arrête si le PC y passe | la même tâche |
| PC utilisé | S'arrête à la fin de l'inactivité, sans reprendre d'elle-même (`RestartOnIdle` faux) ; ne réveille pas le PC | la même tâche |
| Disque dur | Analyse puis défragmentation | [Optimize-Volume](https://learn.microsoft.com/powershell/module/storage/optimize-volume) |
| SSD avec TRIM | TRIM de l'espace libre | Optimize-Volume |
| SSD, une fois par mois | Défragmentation classique en plus du TRIM | [defrag](https://learn.microsoft.com/windows-server/administration/windows-commands/defrag), et le journal d'événements d'un PC sous Windows 10 |
| SSD sans TRIM, type inconnu | Rien | Optimize-Volume |
| Volume marqué abîmé ou verrouillé | Laissé de côté | defrag |
| Morceaux de 64 Mo ou plus | Laissés en place, d'après un texte sur Vista | [équipe stockage de Microsoft](https://techcommunity.microsoft.com/blog/filecab/disk-defragmenter-faq/423239) |
| Moins de 15 % d'espace libre | Défragmentation partielle | defrag |
| Disque externe | TRIM constaté sur un volume nommé « External » ; la documentation n'en parle pas | journal d'événements du même PC |
| Suppression d'un fichier | TRIM envoyé aussitôt | [fsutil behavior](https://learn.microsoft.com/windows-server/administration/windows-commands/fsutil-behavior), `DisableDeleteNotify` = 0 |

Non documenté : le seuil de fragmentation qui déclenche la défragmentation, et le cas d'un volume en lecture seule.

Garde-fous : TRIM seulement quand la transaction est validée dans le journal ; chaque déplacement de bloc passe par le journal, avec les mêmes coupures simulées ; rien sur un volume abîmé ou en lecture seule. La défragmentation mensuelle des SSD est le seul écart connu avec Windows. D'après [l'équipe stockage de Microsoft](https://www.hanselman.com/blog/the-real-and-complete-story-does-windows-defragment-your-ssd), elle ne sert qu'aux volumes qui ont des clichés instantanés. Elle reste coupée sauf décision contraire ; reste à vérifier si Windows accepte un cliché d'un volume rfsd.

Décidé : les deux, l'optimisation automatique dans chaque pilote et un `defrag.com` commun préparé par le projet VolFormat, installé d'office à partir de sa prochaine version. VolFormat 1.1 ne le contient pas. rfsd ne développe ni n'installe ce `defrag.com`. Notre commande doit donc :
- refuser une seconde optimisation du même disque pendant qu'une première est en cours ;
- pouvoir être appelée par un autre programme : arguments simples, code de retour clair ;
- vérifier que le volume est bien du ReiserFS avant toute action.

Règle commune à tous les pilotes contre deux optimisations du même disque, proposée par le projet VolFormat :
- mutex `Global\VolFormatOptimize-Disk<numéro>`, avec le numéro décimal du disque physique (`IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS`), pris par notre outil et gardé pendant toute l'optimisation, sauf pour une analyse seule ;
- `CreateMutexW`, puis attente de 0 ms. `WAIT_OBJECT_0` ou `WAIT_ABANDONED` : continuer. `WAIT_TIMEOUT` ou accès refusé : disque occupé, ne rien faire, le dire et rendre un code non nul (0 pour le lancement automatique, qui réessaiera) ;
- volume sur plusieurs disques : tous les mutex dans l'ordre croissant, et tout rendre si l'un est occupé ;
- limite connue : le `defrag.exe` de Windows ignore ce nom.

Comparé, et choisi : les deux ensemble. Le pilote fait les changements, sous ses propres verrous et par le journal ; une tâche de maintenance, avec les réglages de `ScheduledDefrag`, choisit seulement le moment.

**État :** la partie du pilote, la commande `rfsdopt` et la tâche sont dans `integration/0.28`. Les inscriptions aux modules communs `chkdsk` et `defrag.com` de VolFormat y sont aussi. Sous Windows Server 2022, la défragmentation, le TRIM sur des disques virtuels, le refus d'une seconde optimisation, la création de la tâche, et les vrais `chkdsk` et `defrag` par des versions d'essai des modules de VolFormat passent. Reste à vérifier : le lancement automatique de la tâche, et de vrais disques.

### 7. Disques chiffrés

Une fois déverrouillé par VeraCrypt ou BitLocker, un volume s'utilise comme un autre ; le driver tient les fichiers à l'écart des zones que BitLocker se réserve. Les volumes LUKS sont ouverts par le driver lui-même, sur demande seulement. Détails et limites : [outils/README.fr.md](https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/integration/0.28/outils/README.fr.md#disques-chiffrés). Sous Windows Server 2022 : 170 contrôles pour LUKS, seul ou avec LVM, et les fichiers écrits là sont relus identiques par un noyau Linux.

### 8. Changer la taille d'un volume

Impossible sous Windows dans cette version : la gestion des disques et `diskpart` ne le font que pour NTFS, et dans quelques cas pour ReFS ou RAW. À l'étude, dans une branche séparée.

### 9. Diagnostic et mise en veille

- Un mode de diagnostic avec journal, demandé dès 2005.
- Avec l'écriture : tout écrire avant l'arrêt et la veille prolongée, et vérifier au réveil que Linux n'a pas modifié le volume.

## Essais dans Windows

`.github/workflows/essai-windows.yml` compile le pilote et l'essaie sur une machine Windows Server 2022 jetable, à la main et sans dépense. Les essais finaux sous Windows 10 et 11 restent à faire.

## Ordre proposé

1. Essayer `integration/0.28` en lecture seule dans le bac à sable Windows, sur des images ReiserFS : fait sous Windows 10, reste Windows 11.
2. Montage automatique : écrit, essayé sous Windows Server 2022. Installation à la main : écrite.
3. Relecture du journal en mémoire : écrite, à essayer dans Windows.
4. Formatage, vérification et réparation : écrits, à essayer sur de vrais volumes.
5. Écriture journalisée, allumée dès l'installation : essayée sous Windows Server 2022.

## Étape VM : une VM Windows 10 et une VM Windows 11

Elle commence une fois tout le pilote et les textes des PR prêts, et une fois les autres pilotes de la même famille et VolFormat finis et réussis sur GitHub. Aucune VM avant. On compile alors une version qui reste **en local** : ni release, ni fichier compilé dans le dépôt, ni artefact GitHub Actions.

Dans chaque VM, signature de test active et instantané pris avant l'installation, pour repartir de zéro :

| Essai | Ce qui doit se passer |
|---|---|
| Installation à la main, avec les commandes du guide | Pilote, outils et `urfsd.dll` en place, pilote démarré. Avec VolFormat, installé avant ou après, ReiserFS est dans sa liste |
| `essai.ps1`, puis `essai.ps1 -Ecriture` | Tous les contrôles déjà faits sous Server 2022 passent |
| Démarrage | Disque interne ReiserFS présent au démarrage : même lettre qu'avant ; démarrage normal sans ce disque, et avec un volume abîmé |
| Disque hors ligne, puis en ligne | La lettre revient, comme sur NTFS |
| Mise en veille et veille prolongée | Fichiers intacts au réveil, y compris pendant une copie ; disque retiré ou modifié par Linux pendant la veille |
| Arrêt et redémarrage pendant une copie, coupure brutale de la VM | `reiserfsck` ne trouve aucune erreur ; les fichiers finis sont intacts |
| `chkdsk` et `reiserfsck` | Vérifier et réparer un volume sain, puis abîmé. Avec un volume abîmé : une fenêtre propose la réparation, rien n'est écrit avant, un refus est respecté. `chkdsk` dépend du module commun de VolFormat |
| Message de Windows pour un disque abîmé | Apparaît de trois façons : disque branché déjà abîmé, dommage rencontré en cours d'usage, disque abîmé présent à l'ouverture de session. Une fois à chaque fois, même lettre ensuite, rien de réparé sans un oui. Débrancher et rebrancher dix fois sous Windows 11 : la lettre revient à chaque fois |
| Disque qui refuse des écritures | Windows dit que des données sont perdues, pour un fichier et pour le journal |
| `format` et VolFormat | Volume formaté, monté et utilisable aussitôt |
| Liens | `mklink`, `/D`, `/J`, `/H`, raccourcis, dans l'Explorateur et en ligne de commande ; supprimer un lien garde sa cible |
| Arrachage | Pendant une lecture, une écriture et un listage |
| Optimisation | TRIM sur un disque annoncé comme SSD, défragmentation sur un disque dur, rien sur un volume abîmé ou en lecture seule, lancement automatique, deux lancements en même temps |
| Explorateur | Copier, déplacer, renommer, Corbeille, propriétés, ouverture et enregistrement depuis des programmes courants |
| Relecture sous un vrai Linux | Volume écrit par Windows, monté par un noyau qui a encore ReiserFS, puis `reiserfsck` |
| Mise à jour, puis désinstallation avec les commandes du guide, chacune avec son redémarrage | Plus de pilote, de clé ni de tâche ; VolFormat reste ; les volumes gardent leurs données |
| Windows 11 seulement | Avec et sans intégrité de la mémoire |

## Dernière étape : un vrai disque et un vrai PC

Ordre : d'abord GitHub, puis les VM, puis un vrai PC sous Windows 10. Cette étape ne commence qu'une fois les deux premières réussies, sur accord explicite. N'utiliser que des disques sans données importantes, et garder une copie du reste du PC. Contrôles à faire à la main, une fois sur un disque dur et une fois sur un SSD :

- [ ] Brancher, en interne et en USB : la lettre apparaît toute seule, et reste la même après un redémarrage.
- [ ] Copier un gros dossier dans les deux sens, puis comparer les fichiers.
- [ ] Arracher le câble USB pendant une écriture, puis rebrancher : le volume se monte, les fichiers finis sont intacts, `reiserfsck --check` ne trouve aucune erreur.
- [ ] Mise en veille, puis veille prolongée, avec un fichier ouvert et pendant une copie : fichiers intacts au réveil.
- [ ] Arrêter et redémarrer normalement pendant une copie.
- [ ] Optimisation : TRIM sur le SSD, défragmentation sur le disque dur ; fichiers inchangés ensuite.
- [ ] Formater avec VolFormat, puis vérifier avec `reiserfsck`.
- [ ] Relire le disque sous un Linux dont le noyau a encore ReiserFS, comparer les fichiers, lancer `reiserfsck`, y écrire quelques fichiers, puis revenir sous Windows.
- [ ] Désinstaller à la main : Windows démarre normalement, le disque garde ses données.
