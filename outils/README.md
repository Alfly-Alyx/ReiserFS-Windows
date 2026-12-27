# Outils ReiserFS pour Windows / ReiserFS tools for Windows

**Français** · [English below](#english)

Portage de `mkreiserfs` (formatage) et `reiserfsck` (vérification et réparation), tirés de reiserfsprogs 3.6.27.

- `reiserfsprogs/` : sources d'origine. Le premier commit les importe sans changement ; les suivants montrent chaque adaptation.
- `windows/` : couche de compatibilité et script de compilation.

**Pas encore essayé sur un vrai volume.** Les tests ne portent que sur des images. Le code pour les volumes (`X:`, à lancer en administrateur) est écrit :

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

`urfsd.dll` fait la même chose avec sa fonction `ChkdskEx`, prête pour ce module commun. Elle contrôle d'abord, en lecture seule, que le volume est bien du ReiserFS et qu'il ne porte pas la marque d'un autre système. Sinon elle rend la main sans rien écrire. `--rebuild-tree` reste à lancer à la main.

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

- Le volume doit faire au moins 33 Mio : le journal en prend 32.
- Sans l'option de formatage rapide, tout le volume est d'abord rempli de zéros.
- Le superbloc est écrit en dernier : un formatage interrompu ne ressemble pas à un volume valide.

`mkreiserfs.exe` et `reiserfsck.exe` sont cherchés dans le dossier noté dans `HKLM\SOFTWARE\rfsd` (valeur `Dossier`), sinon à côté de `urfsd.dll`.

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

---

## English

Port of `mkreiserfs` (formatting) and `reiserfsck` (check and repair) from reiserfsprogs 3.6.27.

- `reiserfsprogs/`: original sources. The first commit imports them unchanged; later commits show every adaptation.
- `windows/`: compatibility layer and build script.

**Not yet tried on a real volume.** Tests only cover image files. The code for volumes (`X:`, run as administrator) is written: a volume is opened for writing only once locked, nothing is written if it is in use, and whole disks and the Windows volume are refused.

Build with `pwsh outils/windows/build.ps1`. `mkreiserfs` erases the target. `--check` replays the journal in memory and never writes, unlike the original version. Run `--rebuild-tree` on a copy, or with `-R file` so that it can be undone.

**`chkdsk X:` does not work on a ReiserFS volume.** Seen on Windows Server 2022: `chkdsk` does not ask the driver for its name, sees "RAW" and does not call `urfsd.dll`, whatever the partition type. Until VolFormat brings its shared module, use `reiserfsck --check X:`, which writes nothing, and `reiserfsck --fix-fixable X:` for simple errors. `urfsd.dll` does the same with its `ChkdskEx` function, ready for that module. It first checks, read-only, that the volume is ReiserFS and does not carry the signature of another file system; if not, it returns without writing anything. `--rebuild-tree` stays a manual command.

`format X: /fs:rfsd /q` does load `urfsd.dll`, from `System32`, and runs `mkreiserfs`. This interface is not documented by Microsoft; it was read from Windows 10 (19045) and Windows 11 (26100).

[VolFormat](https://github.com/Alfly-Alyx/VolFormat) is the formatting window. `urfsd.dll` adds ReiserFS to it with the function `FormatVolume`; `volformat/` holds the files copied from its SDK (MIT license). It only needs the registry key shown in the table above, whether VolFormat is already installed or not. The volume must be at least 33 MiB, because the journal takes 32. Without the quick option the whole volume is filled with zeros first. The super block is written last, so an interrupted format does not look like a valid volume. The two programs are looked up in the folder named by the value `Dossier` of `HKLM\SOFTWARE\rfsd`, else next to `urfsd.dll`.

Tests: `python -I tests/test_outils.py outils/windows/out WORK_FOLDER [REISERFS_IMAGE]`. They format 40 MiB, 200 MiB and 5 GiB images, check refused targets and, given a real image, simulate unplugging during a write, destroy the tree root and check that `--rebuild-tree` recovers every file unchanged.

Original defects fixed: undo block list offsets counted in bytes instead of elements and position truncated to 8 bits; inverted undo file check; 32-bit mask when looking for the start of the tail of a file over 4 GiB.

License: GPL v2, with the authors' clause that their credits must be kept: see `reiserfsprogs/README`.
