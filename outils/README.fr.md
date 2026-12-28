# Outils ReiserFS pour Windows

[English](README.md)

Portage de `mkreiserfs` (formatage) et `reiserfsck` (vérification et réparation), tirés de reiserfsprogs 3.6.27.

- `reiserfsprogs/` : sources d'origine. Le premier commit les importe sans changement ; les suivants montrent chaque adaptation.
- `windows/` : couche de compatibilité et script de compilation.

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

**`chkdsk X:` ne marche pas sur un volume ReiserFS.** Constaté sous Windows Server 2022 : `chkdsk` ne demande pas son nom au pilote, voit « RAW » et n'appelle pas `urfsd.dll`, quel que soit le type de la partition. En attendant le module commun prévu dans VolFormat, lancer la commande de vérification :

- `reiserfsck --check X:` contrôle sans rien écrire ;
- `reiserfsck --fix-fixable X:` répare les erreurs simples.

`urfsd.dll` fait la même chose avec sa fonction `ChkdskEx`, qui suit l'interface de ce module commun (`volformat/volchk.h`, publié par VolFormat mais pas encore déclaré définitif). Avec `chkdsk /x`, un volume utilisé est démonté avant la réparation. Essayé sous Windows Server 2022 à travers une version d'essai du module : `chkdsk` signale une erreur et `chkdsk /F /X` la répare. Elle contrôle d'abord, en lecture seule, que le volume est bien du ReiserFS et qu'il ne porte pas la marque d'un autre système. Sinon elle rend la main sans rien écrire. `--rebuild-tree` reste à lancer à la main.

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

Pour `chkdsk`, l'installateur écrit aussi `Library` et `Signatures` dans `HKLM\SOFTWARE\VolFormat\Checkers\ReiserFS`. Il le fait même sans VolFormat, qui peut être installé plus tard. Il n'installe et ne modifie jamais `uraw.dll`.

- Le volume doit faire au moins 33 Mio : le journal en prend 32.
- Sans l'option de formatage rapide, tout le volume est d'abord rempli de zéros.
- Le superbloc est écrit en dernier : un formatage interrompu ne ressemble pas à un volume valide.

`mkreiserfs.exe` et `reiserfsck.exe` sont cherchés dans le dossier noté dans `HKLM\SOFTWARE\rfsd` (valeur `Dossier`), sinon à côté de `urfsd.dll`.

## Écriture

L'installateur allume l'écriture : `WritingSupport` = 1 dans `HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters`. Rien d'autre n'est à faire. Pour l'éteindre, lancer cette commande en administrateur, puis redémarrer :

```
reg add HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters /v WritingSupport /t REG_DWORD /d 0 /f
```

Une valeur déjà présente est gardée lors d'une mise à jour. Le pilote seul, sans cet installateur, reste en lecture seule. Certains volumes aussi : volume marqué abîmé par `reiserfsck`, format 3.5, noms qui ne sont pas classés par `r5`, journal non pris en charge, disque protégé en écriture.

Quand le pilote vient de démarrer, l'installateur lance `rfsdopt /MOUNT` : un volume ReiserFS déjà branché, que Windows avait ouvert comme « RAW », est démonté pour que le pilote le prenne. Un volume utilisé à ce moment demande un redémarrage. Cette commande n'a pas encore été essayée sous Windows.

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

Une seule optimisation à la fois par disque : le programme tient `Global\VolFormatOptimize-Disk<n>`, le même nom que VolFormat. L'installateur ajoute la tâche `ReiserFS for Windows\Optimize` (`installation/optimisation.xml`), avec les mêmes réglages que la tâche `ScheduledDefrag` de Windows : maintenance automatique, tous les 7 jours, pas sur batterie. Il ne remplace jamais `defrag.exe`. Pour le `defrag.com` commun de VolFormat, il écrit les valeurs `Optimize...` dans `HKLM\SOFTWARE\VolFormat\Checkers\ReiserFS` (`volformat/volopt.h`, un brouillon pas encore déclaré définitif). Essayé sous Windows Server 2022, sauf le TRIM et le lancement automatique.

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
