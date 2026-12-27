# Outils ReiserFS pour Windows / ReiserFS tools for Windows

**Français** · [English below](#english)

Portage de `mkreiserfs` (formatage) et `reiserfsck` (vérification et réparation), tirés de reiserfsprogs 3.6.27.

- `reiserfsprogs/` : sources d'origine. Le premier commit les importe sans changement ; les suivants montrent chaque adaptation.
- `windows/` : couche de compatibilité et script de compilation.

**Images seulement pour l'instant.** Les outils refusent les disques et les volumes (`X:`, `\\.\PhysicalDriveN`...). L'accès aux vrais volumes demandera de les verrouiller et de les démonter d'abord ; il n'est pas écrit.

```powershell
pwsh outils/windows/build.ps1
outils\windows\out\mkreiserfs.exe -f -f -l MonDisque image.img
outils\windows\out\reiserfsck.exe --check image.img
```

`mkreiserfs` efface l'image donnée. Même `--check` relit le journal et peut donc écrire. `--rebuild-tree` doit se faire sur une copie, ou avec `-R fichier` pour pouvoir annuler.

## Tests

```powershell
python -I tests/test_outils.py outils/windows/out DOSSIER_DE_TRAVAIL [IMAGE_REISERFS]
```

Ils formatent des images de 40 Mio, 200 Mio et 5 Gio, vérifient le refus des disques et, avec une vraie image, détruisent la racine de l'arbre puis contrôlent que `--rebuild-tree` retrouve tous les fichiers à l'identique.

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

**Image files only for now.** The tools refuse disks and volumes (`X:`, `\\.\PhysicalDriveN`...). Real volumes must first be locked and dismounted; that is not written yet.

Build with `pwsh outils/windows/build.ps1`. `mkreiserfs` erases the given image. Even `--check` replays the journal and may write. Run `--rebuild-tree` on a copy, or with `-R file` so that it can be undone.

Tests: `python -I tests/test_outils.py outils/windows/out WORK_FOLDER [REISERFS_IMAGE]`. They format 40 MiB, 200 MiB and 5 GiB images, check that disks are refused and, given a real image, destroy the tree root and check that `--rebuild-tree` recovers every file unchanged.

Original defects fixed: undo block list offsets counted in bytes instead of elements and position truncated to 8 bits; inverted undo file check; 32-bit mask when looking for the start of the tail of a file over 4 GiB.

License: GPL v2, with the authors' clause that their credits must be kept: see `reiserfsprogs/README`.
