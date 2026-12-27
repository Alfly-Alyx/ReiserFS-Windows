# Give a drive letter to ReiserFS volumes

## English

Windows gives no letter to partitions of a type it does not know, so the letter had to be written by hand in `rfsd.reg`. The driver now watches for volumes, including those already present. When one holds a ReiserFS super block, it asks the mount manager for the next free letter.

Windows also hides these partitions: they only get the "hidden volume" interface, so even `mountvol` cannot see them. The driver gives a ReiserFS one the interface of ordinary volumes. GPT partitions marked hidden or without a letter stay hidden.

An existing letter is kept. No letter is given when automatic mounting is turned off (`mountvol /N`) or when the user has removed it. The driver writes nothing to the volume.

**Checked:** x64 Debug and Release builds without warnings, merged with the other branches. On Windows Server 2022 with virtual disks (MBR and GPT): letter given, removed, changed and kept after reconnection, mounted in an NTFS folder, `mountvol /N`. Not tried at boot, nor on Windows 10 and 11.

**Based on:** `fix/demontage`.

**Issues:** Fixes #15. Refs #4 ([SourceForge bug 4](https://sourceforge.net/p/rfsd/bugs/4/)). Refs #8 ([SourceForge feature request 1](https://sourceforge.net/p/rfsd/feature-requests/1/)). Refs #13 ([mailing list, 213790](https://sourceforge.net/p/rfsd/mailman/message/213790/)).

## Français

Windows ne donne pas de lettre aux partitions d'un type qu'il ne connaît pas : il fallait l'écrire à la main dans `rfsd.reg`. Le pilote surveille maintenant les volumes, y compris ceux déjà présents. Quand l'un d'eux contient un superbloc ReiserFS, il demande la prochaine lettre libre au gestionnaire de montage.

Windows cache aussi ces partitions : elles n'ont que l'interface « volume caché », et même `mountvol` ne les voit pas. Le pilote donne à celles en ReiserFS l'interface des volumes ordinaires. Les partitions GPT marquées cachées ou sans lettre restent cachées.

Une lettre existante est gardée. Aucune lettre n'est donnée si le montage automatique est coupé (`mountvol /N`) ou si l'utilisateur l'a retirée. Le pilote n'écrit rien sur le volume.

**Vérifié :** Compilation x64 Debug et Release sans avertissement, avec les autres branches. Sous Windows Server 2022, avec des disques virtuels MBR et GPT : lettre donnée, retirée, changée et gardée après rebranchement, montage dans un dossier NTFS, `mountvol /N`. Non essayé au démarrage, ni sous Windows 10 et 11.

**S'appuie sur :** `fix/demontage`.

**Issues :** Fixes #15. Refs #4 ([SourceForge bug 4](https://sourceforge.net/p/rfsd/bugs/4/)). Refs #8 ([SourceForge feature request 1](https://sourceforge.net/p/rfsd/feature-requests/1/)). Refs #13 ([liste de diffusion, 213790](https://sourceforge.net/p/rfsd/mailman/message/213790/)).
