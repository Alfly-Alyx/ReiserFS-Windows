# Outils ReiserFS pour Windows

[English](README.md)

Portage de `mkreiserfs` (formatage) et `reiserfsck` (vérification et réparation), tirés de reiserfsprogs 3.6.27.

- `reiserfsprogs/` : sources d'origine. Le premier commit les importe sans changement ; les suivants montrent chaque adaptation.
- `windows/` : couche de compatibilité et script de compilation.
- `taches/` : les deux tâches planifiées, optimisation et alerte.

[Installer et désinstaller à la main](INSTALLATION.fr.md)

**Pas encore essayé sur un vrai disque.** Les tests portent sur des images, et sur des disques virtuels sous Windows Server 2022. Le code pour les volumes (`X:`, à lancer en administrateur) est écrit :

- un volume n'est ouvert en écriture qu'après verrouillage ; s'il est utilisé, rien n'est écrit ;
- les disques entiers (`\\.\PhysicalDriveN`) et le volume de Windows sont refusés.

```powershell
pwsh outils/windows/build.ps1
outils\windows\out\mkreiserfs.exe -f -f -l MonDisque image.img
outils\windows\out\reiserfsck.exe --check image.img
```

`mkreiserfs` efface la cible. `--check` rejoue le journal en mémoire et n'écrit jamais, contrairement à la version d'origine. `--rebuild-tree` doit se faire sur une copie, ou avec `-R fichier` pour pouvoir annuler.

## `chkdsk` et `format`

**`chkdsk X:` a besoin de VolFormat 1.1 ou plus récent**, à installer à part. Seul, le `chkdsk` de Windows voit « RAW » et n'appelle pas `urfsd.dll`, quel que soit le type de la partition. Sans VolFormat, lancer la commande de vérification :

- `reiserfsck --check X:` contrôle sans rien écrire ;
- `reiserfsck --fix-fixable X:` répare les erreurs simples.

`urfsd.dll` fait la même chose avec sa fonction `ChkdskEx`, qui suit l'interface de ce module commun (`volformat/volchk.h`, publié par VolFormat). Avec `chkdsk /x`, un volume utilisé est démonté avant la réparation. Essayé sous Windows Server 2022 : `chkdsk` signale une erreur et `chkdsk /F /X` la répare. Elle contrôle d'abord, en lecture seule, que le volume est bien du ReiserFS et qu'il ne porte pas la marque d'un autre système. Sinon elle rend la main sans rien écrire. `--rebuild-tree` reste à lancer à la main.

`format`, lui, charge bien `urfsd.dll`, qui doit être dans `System32` :

- `format X: /fs:rfsd /q` lance `mkreiserfs`. La surface n'est jamais vérifiée, même sans `/q`.

L'interface n'est pas documentée par Microsoft. Elle a été relevée sur Windows 10 (19045) et Windows 11 (26100).

## Formatage avec VolFormat

[VolFormat](https://github.com/Alfly-Alyx/VolFormat) est la fenêtre de formatage. `urfsd.dll` lui ajoute ReiserFS par la fonction `FormatVolume` ; `volformat/` contient les fichiers copiés de son SDK (licence MIT). Il suffit d'une clé dans le registre, que VolFormat soit déjà installé ou non :

| `HKLM\SOFTWARE\VolFormat\FileSystems\ReiserFS` | |
|---|---|
| `Library` (REG_SZ) | `C:\Windows\System32\urfsd.dll` |
| `BlockSizes` (REG_SZ) | `4096` |
| `LabelMax` (REG_DWORD) | `16` |

Pour `chkdsk`, il faut aussi `Library` et `Signatures` dans `HKLM\SOFTWARE\VolFormat\Checkers\ReiserFS`. Les commandes sont dans le [guide d'installation](INSTALLATION.fr.md). `uraw.dll` appartient à VolFormat : ne pas la modifier.

- Le volume doit faire au moins 33 Mio : le journal en prend 32.
- Sans l'option de formatage rapide, tout le volume est d'abord rempli de zéros.
- Le superbloc est écrit en dernier : un formatage interrompu ne ressemble pas à un volume valide.

`mkreiserfs.exe` et `reiserfsck.exe` sont cherchés dans le dossier noté dans `HKLM\SOFTWARE\rfsd` (valeur `Dossier`), sinon à côté de `urfsd.dll`.

## Écriture

Le [guide d'installation](INSTALLATION.fr.md) allume l'écriture : `WritingSupport` = 1 dans `HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters`. Rien d'autre n'est à faire. Pour l'éteindre, lancer cette commande en administrateur, puis redémarrer :

```
reg add HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters /v WritingSupport /t REG_DWORD /d 0 /f
```

Sans cette valeur, le pilote reste en lecture seule. Certains volumes aussi : volume marqué abîmé par `reiserfsck`, format 3.5, noms qui ne sont pas classés par `r5`, journal non pris en charge, disque protégé en écriture.

Quand le pilote vient de démarrer pour la première fois, `rfsdopt /MOUNT` sert aux disques déjà branchés : un volume ReiserFS déjà branché, que Windows avait ouvert comme « RAW », est démonté pour que le pilote le prenne. Un volume utilisé à ce moment demande un redémarrage.

Un volume trouvé abîmé passe aussi en lecture seule jusqu'à sa réparation, et Windows en est averti. `reiserfsck --check X:` montre ce qui ne va pas, `reiserfsck --fix-fixable X:` répare les erreurs simples, puis le volume s'écrit de nouveau sans redémarrer. Si `reiserfsck` demande `--rebuild-tree`, copier d'abord le disque : des fichiers peuvent être perdus.

## Disques internes et disques USB

Le driver suit le réglage que Windows garde pour chaque disque (Gestion des disques, propriétés du disque, Stratégies) :

- **Suppression rapide**, le réglage par défaut des disques USB depuis Windows 10 1809 : rien n'attend dans la mémoire de Windows. Ce qu'un programme écrit va aussitôt sur le disque, et un fichier y est entier quand il est fermé. Les nouveaux noms, les renommages et les suppressions sont sur le disque quand l'opération finit. Attendre la fin de la copie avant de débrancher.
- **Meilleures performances**, ou un disque dans l'ordinateur : Windows garde d'abord en mémoire le contenu des fichiers et l'écrit un peu plus tard, comme avec NTFS. Les noms et les tailles sont groupés et écrits environ une fois par seconde. Après une coupure de courant, les derniers fichiers peuvent manquer, être plus courts ou finir par des zéros, mais ne montrent jamais ce qu'un autre fichier contenait à cet endroit. Quand un programme demande que son fichier soit écrit tout de suite, c'est fait avant qu'il reçoive la réponse. Utiliser « Retirer le périphérique en toute sécurité » pour un disque USB.

Dans les deux cas, le journal garde le volume cohérent si le disque est débranché. Une carte mémoire est toujours traitée comme retirable, de même qu'un disque qui ne le dit pas. Pour choisir pour tous les disques ReiserFS, mettre `SyncOnClose` (REG_DWORD) à 1 (toujours) ou 0 (jamais) dans `HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters`, puis rebrancher le disque. Le cache d'écriture du disque lui-même reste réglé par Windows : le driver n'y touche pas, et demande au disque de le vider à chaque validation du journal.

## Disques qui appartiennent maintenant à autre chose

Un disque qui a contenu du ReiserFS peut en garder l'ancien superbloc après avoir été donné à un RAID Linux (md), à LVM, à LUKS, à bcache, à BitLocker ou à un autre système de fichiers. Y écrire détruirait ce qu'il contient maintenant. Le driver ne monte pas un tel disque, et `reiserfsck` et `chkdsk` le refusent : rien n'est écrit. Pour le rendre à ReiserFS, le formater avec `mkreiserfs`.

Un disque formaté en ReiserFS sous Linux après avoir quitté un RAID peut garder la marque de ce RAID à sa fin (formats 0.90 et 1.0). Il est accepté quand les dates et la taille prouvent que ReiserFS est venu en dernier. Quand elles ne le prouvent pas, il est refusé : s'il est vraiment sain, effacer la marque sous Linux avec `mdadm --zero-superblock`.

## Changer la taille d'un volume

`rfsdopt X: /SIZE` indique la taille du volume, la plus petite et la plus grande possibles, et ne change rien. `rfsdopt X: /SIZE:20000` donne 20 000 Mo au volume et à sa partition, `/SIZE:MAX` prend toute la place libre juste après la partition. Les fichiers restent en place et le volume reste utilisable pendant ce temps. Il doit être lancé par un administrateur.

- Une taille impossible est refusée et rien ne change. La plus petite taille dépend des fichiers, du journal de ReiserFS et des blocs que le driver ne peut pas déplacer ; un peu de place libre est toujours gardée. Un volume abîmé est refusé : le réparer d'abord.
- Pour rétrécir, les fichiers de la fin sont copiés plus haut, à travers le journal, avant que le volume change. La partition ne change qu'ensuite. Pour agrandir, c'est l'inverse.
- Si le disque est débranché ou si le courant est coupé pendant ce temps, le volume a son ancienne taille ou la nouvelle, avec tous ses fichiers. Refaire la même commande finit le travail.
- Seule la fin de la partition bouge. La place libre doit donc être juste après elle. Une partition logique d'un disque MBR et un disque dynamique sont refusés.
- **BitLocker** : refusé, rien ne change. BitLocker garde ses propres zones à des places fixes de la partition, et ce qui est écrit dans une place ajoutée par un autre programme que Windows reste en clair sur le disque.
- **VeraCrypt, LUKS et LVM** : seul le volume ReiserFS change, à l'intérieur. Le coffre, la partition ou le volume logique qui le contient garde sa taille.
- La Gestion des disques, `diskpart` et `Resize-Partition` refusent ReiserFS, comme ils refusent FAT32 : ils ne demandent rien au driver.

**Ne jamais rétrécir un volume ReiserFS sur un PC sans le driver.** Windows le voit alors comme une partition sans format (RAW) : il accepte de la raccourcir, annonce une réussite, et la fin des fichiers est coupée. Le driver monte ensuite ce volume en lecture seule, et `reiserfsck` et `chkdsk` le refusent sans rien écrire. Ne rien créer à la place libérée, et rendre aussitôt à la partition sa taille exacte d'avant.

Une partition agrandie par un autre programme ne pose pas de problème : le volume garde son ancienne taille, et `/SIZE:MAX` lui donne la place ajoutée.

Un autre programme peut faire la même chose avec `ResizeQuery` et `ResizeSet` de `urfsd.dll` (`windows/resize.h`).

## Disques chiffrés

Le driver ne chiffre rien lui-même. Une fois un volume déverrouillé par VeraCrypt ou BitLocker, il s'utilise comme un autre : formatage, lecture, écriture, vérification, réparation et optimisation. Tant qu'il est verrouillé, rien n'est monté et rien n'est écrit. Essayé sous Windows Server 2022 avec VeraCrypt 1.26.31, avec un coffre dans un fichier et avec une partition chiffrée, et avec BitLocker sur des volumes de 400 Mo et de 20 Go. Les volumes chiffrés avec LUKS sont ouverts par le driver lui-même, voir plus bas.

**VeraCrypt** décide de ce que l'optimisation peut faire. Il ne laisse pas passer le TRIM pour un coffre dans un fichier. `rfsdopt` retrouve le disque où est ce fichier : sur un disque dur il défragmente, sur un SSD il ne fait rien. Pour une partition chiffrée, le TRIM n'atteint le disque que s'il est permis dans les options de VeraCrypt ; sinon, VeraCrypt répond quand même que c'est fait. Si le disque reste introuvable, le programme prend `Global\VolFormatOptimize-NoDisk` à la place du nom avec le numéro du disque : une autre partition du même disque peut alors être optimisée en même temps, ce qui est plus lent.

**BitLocker** garde pour lui quatre petites zones du volume. Ce qui y est écrit est refusé ou perdu. `mkreiserfs` et `reiserfsck` marquent ces zones comme occupées, pour qu'aucun fichier n'y aille, et refusent le volume s'ils ne les trouvent pas. Un volume ReiserFS où elles ne sont pas marquées, par exemple fait avant l'activation de BitLocker, est monté en lecture seule. Il n'est pas abîmé : `chkdsk X: /F` ou `reiserfsck --fix-fixable X:` les marque, et l'écriture devient possible. Si une de ces zones tombe sur le journal ou sur une autre partie fixe de ReiserFS, le volume reste en lecture seule ou ne peut pas être formaté. Le driver cherche de nouveau ces zones à chaque montage, et n'écrit que si chacune est réservée ou dans un fichier de `System Volume Information`. Les programmes ne peuvent pas changer les fichiers `FVE2.*` que BitLocker peut y mettre, et l'optimisation ne déplace rien de ce dossier. Formater avec `format` ou VolFormat peut retirer BitLocker, comme avec NTFS : vérifier le cadenas ensuite.

**LUKS** est le chiffrement habituel de Linux. Faire un clic droit sur Ce PC et choisir « Déverrouiller avec ReiserFS » : les volumes LUKS trouvés sont listés, même sans lettre. La même entrée est sur chaque disque. Sous Windows 11, elle est dans « Afficher plus d'options ». Windows demande les droits d'administrateur, puis le mot de passe, et le volume déchiffré reçoit sa propre lettre. La même entrée le verrouille de nouveau.

Le driver n'ouvre jamais un volume LUKS de lui-même. Si l'intérieur n'est pas du ReiserFS, il est refermé aussitôt, sa clé est effacée, rien n'est écrit, et le format vu est indiqué.

- Ouverts : LUKS1 et LUKS2, en AES-XTS ou AES-CBC-ESSIV, secteurs de 512 à 4096 octets, mots de passe protégés par PBKDF2 (SHA-1, SHA-256, SHA-512) ou Argon2.
- Refusés, avec la raison : les autres chiffrements (Serpent, Twofish), RIPEMD-160 et Whirlpool, un en-tête gardé sur un autre disque, le contrôle d'intégrité, un changement de chiffrement pas terminé, un en-tête abîmé.
- LVM, dans les deux sens : des volumes logiques ReiserFS dans un volume LUKS, et des volumes LUKS dans des volumes logiques. Un mot de passe ouvre tous les volumes logiques ReiserFS d'un volume LUKS, chacun avec sa lettre, et la même entrée les verrouille ensemble. Seuls les volumes logiques simples sont ouverts : sur un seul disque, en 64 morceaux au plus. Le RAID, la répartition par bandes, un cache, l'allocation à la demande, les instantanés et un volume réparti sur plusieurs disques ne sont jamais ouverts : rien n'y est donc jamais écrit. Un volume logique qui a un instantané est en lecture seule, car y écrire fausserait l'instantané. LVM sans LUKS n'est pas ouvert.
- Seul un mot de passe peut être tapé, de 256 caractères au plus. Les fichiers de clé, les jetons et le TPM ne sont pas pris en charge.
- Un disque chiffré en entier, sans partition, n'est pas listé.
- Argon2 demande la mémoire choisie à la création du volume, souvent 1 Go, pendant quelques secondes.
- Les fichiers écrits sous Windows ont été relus identiques par un noyau Linux, avec les trois sortes de volumes essayées (LUKS2, LUKS1 en CBC, LUKS2 à secteurs de 4096 octets).
- Le volume se ferme quand le disque est arraché ou retiré, et avant la veille ou la veille prolongée : il faut retaper le mot de passe. Le TRIM n'est pas transmis au disque.
- Le mot de passe est effacé dès que la clé est trouvée. La clé reste dans la mémoire du driver tant que le volume est ouvert, comme avec les autres programmes de chiffrement. Si Windows plante à ce moment et qu'il est réglé pour écrire un vidage complet ou du noyau, la clé peut être dans ce fichier. Garder un tel vidage comme un secret, ou désactiver les vidages.
- L'entrée sur Ce PC n'est ajoutée que pour le compte qui a lancé la commande. Les autres se servent de l'entrée sur les disques.

## Optimisation

`rfsdopt X:` fait ce que Windows fait pour NTFS : TRIM si le disque l'accepte, défragmentation s'il est connu comme disque dur, rien sinon. `/A` analyse seulement, `/D` défragmente, `/L` envoie le TRIM, `/AUTO` traite tous les volumes ReiserFS des disques fixes. Il ne demande rien et n'ouvre aucune fenêtre. Il doit être lancé par un administrateur, et l'écriture doit être allumée dans le pilote.

C'est le pilote qui fait chaque changement, par petites étapes qui passent par le journal : le programme peut être arrêté à tout moment. Les morceaux de 64 Mo ou plus restent où ils sont.

| Code de sortie | |
|---|---|
| 0 | fait ; aussi sans `/A`, `/D` ni `/L` quand il n'y a rien à faire pour ce disque |
| 1 | arguments faux |
| 2 | pas un volume de ce pilote |
| 3 | le disque est déjà en cours d'optimisation |
| 4 | `/D` ou `/L` ne convient pas à ce disque |
| 5 | lecture seule, verrouillé, ou écriture éteinte dans le pilote |
| 6 | échec |
| 7 | `/SIZE` : taille impossible, rien n'a changé |
| 8 | `/SIZE` : volume abîmé, à réparer d'abord |

Une seule optimisation à la fois par disque : le programme tient `Global\VolFormatOptimize-Disk<n>`, le même nom que VolFormat. La tâche `ReiserFS for Windows\Optimize` (`taches/optimisation.xml`) a les mêmes réglages que la tâche `ScheduledDefrag` de Windows : maintenance automatique, tous les 7 jours, pas sur batterie. `defrag.exe` n'est jamais remplacé. Le `defrag.com` commun de VolFormat lit les valeurs `Optimize...` dans `HKLM\SOFTWARE\VolFormat\Checkers\ReiserFS` (`volformat/volopt.h`). `defrag X:` marchera avec les disques ReiserFS une fois installée la prochaine version de VolFormat, qui apporte un `defrag.com` commun. VolFormat 1.1 ne le contient pas, et Windows seul refuse le volume. Essayé sous Windows Server 2022, sauf le TRIM et le lancement automatique.

## Tests

```powershell
python -I tests/test_outils.py outils/windows/out DOSSIER_DE_TRAVAIL [IMAGE_REISERFS]
python -I tests/test_urfsd.py outils/windows/out
```

Ils formatent des images de 40 Mio, 200 Mio et 5 Gio, vérifient les cibles refusées et, avec une vraie image, imitent un arrachage pendant une écriture, détruisent la racine de l'arbre puis contrôlent que `--rebuild-tree` retrouve tous les fichiers à l'identique.

## Défauts d'origine corrigés

- Liste des blocs sauvegardés par `-R` : décalages comptés en octets au lieu d'éléments, et position tronquée à 8 bits.
- Reconnaissance du fichier d'annulation : test inversé.
- Recherche du début de la fin d'un fichier de plus de 4 Gio : masque sur 32 bits.

## Licence

GPL v2, avec la clause des auteurs qui demande de garder leurs crédits : voir `reiserfsprogs/README`.

`argon2/` est le code de référence d'Argon2, non modifié, de Daniel Dinu, Dmitry Khovratovich, Jean-Philippe Aumasson et Samuel Neves. Ses auteurs le proposent sous CC0 1.0 ou Apache 2.0 ; ce projet l'utilise sous CC0 1.0. Voir `argon2/LICENSE`.
