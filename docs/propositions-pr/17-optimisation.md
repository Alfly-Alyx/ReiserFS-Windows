# TRIM for SSDs, defragmentation for hard disks

## English

As Windows does for NTFS:

- when a transaction is committed, the blocks it has freed are reported to an SSD (TRIM), unless `DisableDeleteNotify` is set;
- a request to the driver, `FSCTL_RFSD_OPTIMIZE`, sends TRIM for the whole free space, or puts the pieces of files back together on a hard disk. The driver refuses to defragment a disk that is not known to be a hard disk. Pieces of 64 MB or more stay in place.

Each step is short and goes through the journal. Nothing is done on a read-only or locked volume.

The command `rfsdopt` and its maintenance task are in `ajout/outil-optimisation`, with the other tools. They choose TRIM or defragmentation for each disk and never replace `defrag.exe`.

**Compared:** a task alone would need its own access to the blocks, and a driver alone would have to guess when the PC is idle. The driver makes the changes, under its own locks; the Windows task only chooses the moment.

**Difference from Windows:** no monthly defragmentation of SSDs.

**Branch:** `ajout/optimisation`, on top of `ajout/regroupement`.

**Checked:** off Windows, with simulated cuts and free blocks filled with junk; eight files in 2,357 pieces come back to 8, with the same contents. Windows Server 2022, x64: defragmentation of 35 files, contents unchanged after mounting again, `reiserfsck` clean; two optimizations of one disk refused; maintenance task created. Windows and two kinds of virtual disk accept the TRIM of the free space, and contents are unchanged after mounting again. How much room the disk really gets back was not measured. Not tried on a real SSD or hard disk.

**Issues:** Refs #17: the automatic start and real disks still have to be checked.

## Français

Comme Windows le fait pour NTFS :

- quand une transaction est validée, les blocs qu'elle a libérés sont signalés à un SSD (TRIM), sauf si `DisableDeleteNotify` est réglé ;
- une demande au pilote, `FSCTL_RFSD_OPTIMIZE`, envoie le TRIM de tout l'espace libre, ou rassemble les morceaux des fichiers sur un disque dur. Le pilote refuse de défragmenter un disque qui n'est pas connu comme disque dur. Les morceaux de 64 Mo ou plus restent en place.

Chaque étape est courte et passe par le journal. Rien n'est fait sur un volume en lecture seule ou verrouillé.

La commande `rfsdopt` et sa tâche de maintenance sont dans `ajout/outil-optimisation`, avec les autres outils. Elles choisissent TRIM ou défragmentation pour chaque disque et ne remplacent jamais `defrag.exe`.

**Comparé :** une tâche seule devrait accéder elle-même aux blocs, et un pilote seul devrait deviner quand le PC est au repos. Le pilote fait les changements, sous ses propres verrous ; la tâche de Windows choisit seulement le moment.

**Écart avec Windows :** pas de défragmentation mensuelle des SSD.

**Branche :** `ajout/optimisation`, au-dessus d'`ajout/regroupement`.

**Vérifié :** hors de Windows, avec des coupures simulées et des blocs libres remplis de n'importe quoi ; huit fichiers en 2 357 morceaux reviennent à 8, avec le même contenu. Windows Server 2022, x64 : défragmentation de 35 fichiers, contenu inchangé après remontage, `reiserfsck` sans erreur ; deux optimisations du même disque refusées ; tâche de maintenance créée. Windows et deux sortes de disque virtuel acceptent le TRIM de l'espace libre, et le contenu est inchangé après remontage. La place vraiment récupérée par le disque n'a pas été mesurée. Non essayé sur un vrai SSD ni un vrai disque dur.

**Issues :** Refs #17 : le lancement automatique et les vrais disques restent à vérifier.
