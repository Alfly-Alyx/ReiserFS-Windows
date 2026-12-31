# Commit the changes together, once per second

## English

Each change had its own journal transaction, with three flushes of the disk: creating many small files was slow. Changes are now gathered in memory and committed together after about one second.

They are committed at once when a program flushes a file or writes through, and when a changed file is closed on a disk that can be unplugged. After a cut, the volume is exactly as one of the operations since the last commit left it. A freed block is not used again before the commit.

**Branch:** `ajout/regroupement`, on top of writing.

**Checked:** off Windows, 2,500 simulated cuts on each of three sequences. Faults added on purpose are caught. Windows Server 2022, x64: the whole writing test passes with it, on a virtual disk that counts as removable, so with a commit at each close: 1,000 small files take 22 seconds there. With the commit once per second, meant for internal disks, they take 2 seconds; they are all there when the disk is unplugged 3 seconds later. Not tried on a real disk.

**Issues:** Refs #9 ([SourceForge feature request 2](https://sourceforge.net/p/rfsd/feature-requests/2/)).

## Français

Chaque changement avait sa propre transaction du journal, avec trois vidages du disque : créer beaucoup de petits fichiers était lent. Les changements sont maintenant réunis en mémoire et validés ensemble au bout d'une seconde environ.

Ils le sont aussitôt quand un programme vide un fichier ou écrit sans cache, et quand un fichier modifié est fermé sur un disque qui peut être arraché. Après une coupure, le volume est exactement tel que l'une des opérations faites depuis la dernière validation l'a laissé. Un bloc libéré ne resert pas avant la validation.

**Branche :** `ajout/regroupement`, au-dessus de l'écriture.

**Vérifié :** hors de Windows, 2 500 coupures simulées sur chacune de trois suites. Des fautes ajoutées exprès sont bien vues. Windows Server 2022, x64 : tout l'essai d'écriture passe avec, sur un disque virtuel considéré comme amovible, donc avec une validation à chaque fermeture : 1 000 petits fichiers y prennent 22 secondes. Avec la validation une fois par seconde, prévue pour les disques internes, ils prennent 2 secondes ; ils sont tous là si le disque est arraché 3 secondes plus tard. Non essayé sur un vrai disque.

**Issues :** Refs #9 ([SourceForge feature request 2](https://sourceforge.net/p/rfsd/feature-requests/2/)).
