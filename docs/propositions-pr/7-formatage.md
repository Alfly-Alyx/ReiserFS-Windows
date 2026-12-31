# Add the formatting and checking tools

## English

rfsd had no way to create or check a ReiserFS volume from Windows. This adds, without touching the driver:

- `mkreiserfs` and `reiserfsck` from reiserfsprogs 3.6.27, ported to Windows. The first commit imports the original sources unchanged, so the adaptations can be read one by one.
- `urfsd.dll`, which Windows loads for `format X: /fs:rfsd`. It also exports `ChkdskEx`, for a module that VolFormat will share between drivers: on its own, `chkdsk X:` sees "RAW" and never calls it. `ChkdskEx` first checks, read-only, that the volume is ReiserFS; if not, it writes nothing.
- in the same DLL, `FormatVolume`, which adds ReiserFS to the list of [VolFormat](https://github.com/Alfly-Alyx/VolFormat), a formatting window that any file system driver can extend.

A volume is written only once locked. Whole disks and the Windows volume are refused. The super block is written last. `reiserfsck --check` replays the journal in memory and never writes.

**License:** reiserfsprogs is GPL v2, with a clause that keeps the authors' credits. The three files of VolFormat are MIT.

**Checked:** x64 build; tests on image files, including a simulated unplugging and a destroyed tree root. On Windows Server 2022, with a virtual disk mounted by the driver: `format`, `reiserfsck --check` and `--fix-fixable` succeed. NTFS, FAT32 and exFAT images given to `ChkdskEx` stay identical. With a test build of the VolFormat module, `chkdsk` reports a wrong count of free blocks on a mounted volume, and `chkdsk /F /X` repairs it. Not tried on Windows 10 and 11.

**Depends on:** `ajout/ecriture-volume-verrouille`, for `reiserfsck --fix-fixable` and `format` on a volume mounted by rfsd.

**Issues:** Refs #18: `chkdsk` works once the VolFormat module is installed, and that module is not released yet.

## Français

rfsd ne permettait ni de créer ni de vérifier un volume ReiserFS depuis Windows. Cette PR ajoute, sans toucher au pilote :

- `mkreiserfs` et `reiserfsck` de reiserfsprogs 3.6.27, portés sous Windows. Le premier commit importe les sources d'origine sans changement : chaque adaptation se lit séparément.
- `urfsd.dll`, que Windows charge pour `format X: /fs:rfsd`. Elle exporte aussi `ChkdskEx`, pour un module que VolFormat partagera entre les pilotes : seul, `chkdsk X:` voit « RAW » et ne l'appelle jamais. `ChkdskEx` contrôle d'abord, en lecture seule, que le volume est du ReiserFS ; sinon elle n'écrit rien.
- dans la même DLL, `FormatVolume`, qui ajoute ReiserFS à la liste de [VolFormat](https://github.com/Alfly-Alyx/VolFormat), une fenêtre de formatage que tout pilote de système de fichiers peut compléter.

Un volume n'est écrit qu'après verrouillage. Les disques entiers et le volume de Windows sont refusés. Le superbloc est écrit en dernier. `reiserfsck --check` rejoue le journal en mémoire et n'écrit jamais.

**Licence :** reiserfsprogs est sous GPL v2, avec une clause qui garde les crédits des auteurs. Les trois fichiers de VolFormat sont sous licence MIT.

**Vérifié :** Compilation x64 ; tests sur des images, avec un arrachage imité et une racine d'arbre détruite. Sous Windows Server 2022, sur un disque virtuel monté par le pilote : `format`, `reiserfsck --check` et `--fix-fixable` réussissent. Les images NTFS, FAT32 et exFAT données à `ChkdskEx` restent identiques. Avec une version d'essai du module de VolFormat, `chkdsk` signale un nombre de blocs libres faux sur un volume monté, et `chkdsk /F /X` le répare. Non essayé sous Windows 10 et 11.

**Dépend de :** `ajout/ecriture-volume-verrouille`, pour `reiserfsck --fix-fixable` et `format` sur un volume monté par rfsd.

**Issues :** Refs #18 : `chkdsk` marche une fois le module de VolFormat installé, et ce module n'est pas encore publié.
