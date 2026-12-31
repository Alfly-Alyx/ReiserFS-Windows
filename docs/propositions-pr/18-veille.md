# Stop writing if another system changed the volume while the PC slept

## English

While the PC hibernates, or is off after a fast startup shutdown, Linux can start and change the volume. What the driver then has in memory is out of date, and writing it would destroy the volume.

After each sleep, and before the next write, the driver reads the journal header and the super block again. If they are not as it left them, nothing more is written until the volume is mounted again, and programs receive an error.

**Known limit:** Windows can still show the old contents until the volume is mounted again. Restart Windows (Restart does not use fast startup), or unplug the disk and plug it in again.

**Branch:** `ajout/veille`, on top of `ajout/optimisation`.

**Checked:** off Windows, with a sleep imitated after every operation, and a volume changed by another system during the sleep. Faults added on purpose are caught. Not tried with a real hibernation.

**Issues:** none reported.

## Français

Pendant la veille prolongée, ou quand le PC est arrêté avec le démarrage rapide, Linux peut démarrer et modifier le volume. Ce que le pilote a en mémoire est alors périmé, et l'écrire détruirait le volume.

Après chaque veille, et avant l'écriture suivante, le pilote relit l'en-tête du journal et le superbloc. S'ils ne sont plus comme il les a laissés, plus rien n'est écrit jusqu'au montage suivant, et les programmes reçoivent une erreur.

**Limite connue :** Windows peut encore montrer l'ancien contenu jusqu'au montage suivant. Redémarrer Windows (Redémarrer n'utilise pas le démarrage rapide), ou débrancher et rebrancher le disque.

**Branche :** `ajout/veille`, au-dessus d'`ajout/optimisation`.

**Vérifié :** hors de Windows, avec une veille imitée après chaque opération, et un volume modifié par un autre système pendant la veille. Des fautes ajoutées exprès sont bien vues. Non essayé avec une vraie veille prolongée.

**Issues :** aucune signalée.
