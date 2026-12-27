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

`urfsd.dll` est le module que `chkdsk` et `format` cherchent pour un volume annoncé « RFSD ». Il doit être dans `System32`, avec `mkreiserfs.exe` et `reiserfsck.exe`.

- `chkdsk X:` lance `reiserfsck --check`, sans rien écrire.
- `chkdsk X: /F` lance `reiserfsck --fix-fixable`. `--rebuild-tree` reste à lancer à la main.
- `format X: /fs:rfsd /q` lance `mkreiserfs`. La surface n'est jamais vérifiée, même sans `/q`.

L'interface n'est pas documentée par Microsoft. Elle a été relevée sur Windows 10 (19045) et Windows 11 (26100).

## Fenêtre de formatage

`formater.exe X:` ouvre une fenêtre qui propose les formats installés. Elle n'a pas encore été essayée. L'entrée au clic droit sur un disque est mise de côté dans la branche `ajout/menu-contextuel`.

`windows/installer.ps1` (en administrateur) installe les outils, le module et cette fenêtre, sans toucher au pilote ; `-Desinstaller` retire tout. Pour ajouter un système de fichiers, créer une clé sous `HKLM\SOFTWARE\rfsd\Formatage` avec `Titre`, `Commande`, `OptionNom` et `NomMax` : voir le début de `formater/formater.c`.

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

`urfsd.dll` is the module `chkdsk` and `format` look for on a volume reported as "RFSD". Put it in `System32` with `mkreiserfs.exe` and `reiserfsck.exe`. `chkdsk X:` runs `--check`, `chkdsk X: /F` runs `--fix-fixable`, `format X: /fs:rfsd /q` runs `mkreiserfs`; `--rebuild-tree` stays a manual command. This interface is not documented by Microsoft; it was read from Windows 10 (19045) and Windows 11 (26100).

`formater.exe X:` opens a window listing the installed formats; it has not been tried yet. The right-click entry on a disk is set aside in the `ajout/menu-contextuel` branch. `windows/installer.ps1` (as administrator) installs the tools, the module and this window, not the driver; `-Desinstaller` removes everything. To add a file system, create a key under `HKLM\SOFTWARE\rfsd\Formatage` with `Titre`, `Commande`, `OptionNom` and `NomMax`: see the top of `formater/formater.c`.

Tests: `python -I tests/test_outils.py outils/windows/out WORK_FOLDER [REISERFS_IMAGE]`. They format 40 MiB, 200 MiB and 5 GiB images, check refused targets and, given a real image, simulate unplugging during a write, destroy the tree root and check that `--rebuild-tree` recovers every file unchanged.

Original defects fixed: undo block list offsets counted in bytes instead of elements and position truncated to 8 bits; inverted undo file check; 32-bit mask when looking for the start of the tail of a file over 4 GiB.

License: GPL v2, with the authors' clause that their credits must be kept: see `reiserfsprogs/README`.
