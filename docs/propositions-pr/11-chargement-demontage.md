# Load on Windows 10, and keep a volume while files are open

## English

The build targets a version of Windows that has the functions it uses, so that the driver loads on Windows 10 version 2004 and later. Before, Windows refused it.

A volume dismounted while files were still open was freed too early, which could crash the system. It is now kept until its last user is gone.

A program that has locked a volume, such as `format` or `reiserfsck`, can write to it directly. Nothing can be written without the lock.

**Branches:** `fix/chargement-windows-10`, `fix/demontage` and `ajout/ecriture-volume-verrouille`, one pull request each if preferred.

**Checked:** Windows Server 2022, x64: loading, unplugging with an open file and an open folder, `format` and `reiserfsck --fix-fixable`. Not tried on Windows 10 or 11.

**Issues:** none reported.

## Français

La compilation vise une version de Windows qui possède les fonctions utilisées, pour que le pilote se charge sous Windows 10 version 2004 et suivantes. Avant, Windows le refusait.

Un volume démonté alors que des fichiers étaient encore ouverts était libéré trop tôt, ce qui pouvait planter le système. Il est maintenant gardé jusqu'au départ de son dernier utilisateur.

Un programme qui a verrouillé un volume, comme `format` ou `reiserfsck`, peut y écrire directement. Rien ne peut être écrit sans ce verrou.

**Branches :** `fix/chargement-windows-10`, `fix/demontage` et `ajout/ecriture-volume-verrouille`, une PR chacune si c'est préférable.

**Vérifié :** Windows Server 2022, x64 : chargement, arrachage avec un fichier et un dossier ouverts, `format` et `reiserfsck --fix-fixable`. Non essayé sous Windows 10 ou 11.

**Issues :** aucune signalée.
