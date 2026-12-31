# Stop writing to a damaged volume, and tell Windows

## English

When the driver finds that a volume contradicts itself, it goes on reading but stops writing. The same goes for a volume that `reiserfsck` has marked, or whose journal is unreadable.

- `FSCTL_IS_VOLUME_DIRTY` is now answered, as FAT and NTFS do.
- The event `GUID_IO_VOLUME_NEED_CHKDSK` is sent and event 55 is written in the System log, once for each mount, so that a program can offer a repair.
- A folder or a file that cannot be read completely gives an error. Before, a folder could be listed without the entries that follow the damage, and its files were said not to exist.
- A volume whose root folder is unreadable still answers with the name of its file system, which Windows asks for before a repair.
- After the repair the volume is mounted again and can be written, without a restart.
- A volume whose journal is unreadable is mounted read-only. Before, the mount failed, and Windows showed the volume as RAW and offered to format it.
- A disk that was only unplugged is not reported.

**Known limits:** a defect is only seen when the driver meets it. If it is not repaired, it is forgotten at the next mount until it is met again, except for the mark of `reiserfsck`. A volume whose super block is destroyed is still not recognized.

**Branch:** `ajout/volume-abime`, on top of `ajout/veille`.

**Checked:** off Windows, with 3,000 trees damaged at random; no healthy volume is reported, even after simulated cuts. Windows Server 2022, x64: damaged leaf, damaged root folder, `reiserfsck` mark and unreadable journal, event received, writing refused, then repair and writing again. Not tried on Windows 10 or 11.

**Issues:** none reported.

## Français

Quand le pilote constate qu'un volume se contredit, il continue de le lire mais arrête d'y écrire. De même pour un volume que `reiserfsck` a marqué, ou dont le journal est illisible.

- `FSCTL_IS_VOLUME_DIRTY` reçoit maintenant une réponse, comme avec FAT et NTFS.
- L'évènement `GUID_IO_VOLUME_NEED_CHKDSK` est envoyé et l'évènement 55 est noté dans le journal Système, une fois par montage, pour qu'un programme propose une réparation.
- Un dossier ou un fichier qui ne peut pas être lu en entier donne une erreur. Avant, un dossier pouvait être montré sans les noms qui suivent le défaut, et ses fichiers étaient dits absents.
- Un volume dont le dossier racine est illisible donne encore le nom de son système de fichiers, que Windows demande avant une réparation.
- Après la réparation, le volume est remonté et s'écrit, sans redémarrer.
- Un volume au journal illisible est monté en lecture seule. Avant, le montage échouait, Windows montrait le volume comme RAW et proposait de le formater.
- Un disque seulement arraché n'est pas signalé.

**Limites connues :** un défaut n'est vu que quand le pilote le rencontre. S'il n'est pas réparé, il est oublié au montage suivant jusqu'à la prochaine rencontre, sauf la marque de `reiserfsck`. Un volume dont le superbloc est détruit n'est toujours pas reconnu.

**Branche :** `ajout/volume-abime`, au-dessus d'`ajout/veille`.

**Vérifié :** hors de Windows, avec 3 000 arbres abîmés au hasard ; aucun volume sain n'est signalé, même après des coupures simulées. Windows Server 2022, x64 : feuille abîmée, dossier racine abîmé, marque de `reiserfsck` et journal illisible, évènement reçu, écriture refusée, puis réparation et écriture de nouveau. Non essayé sous Windows 10 ou 11.

**Issues :** aucune signalée.
