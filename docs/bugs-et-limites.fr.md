# Bugs restants et limites connues

État de la version d'essai 0.28. À lire avant d'installer. Les détails sont dans le [guide des outils](https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/integration/0.28/outils/README.fr.md).

## Bugs restants

- `reiserfsck --check` pourrait annoncer à tort un dégât si un fichier posé par BitLocker lui-même dans `System Volume Information` contenait une des zones que BitLocker se réserve. Trouvé en lisant le code, jamais vu dans un essai.

## Pas encore essayé

- Windows 10 et Windows 11, un vrai disque, une vraie clé USB, un redémarrage, la veille et la veille prolongée. Tout a été essayé sous Windows Server 2022, en partie sous 2025, avec des disques virtuels.
- La mise à jour depuis une version plus ancienne, et les redémarrages qu'elle demande.

## Installation

- Il n'y a pas d'installateur : le driver s'installe, se met à jour et se retire [à la main](https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/integration/0.28/outils/INSTALLATION.fr.md), en administrateur. Rien n'apparaît dans les applications installées, et VolFormat s'installe à part.
- Le driver n'est pas signé par Microsoft : il demande le mode test, avec Secure Boot coupé.
- Sur Ce PC, « Déverrouiller avec ReiserFS » n'est ajouté que pour le compte qui a lancé la commande.

## Disques abîmés

- Un endroit abîmé n'est vu que quand le driver le rencontre. Le driver marque alors le disque, et Windows propose la réparation, tout de suite et à chaque branchement. Un volume qui ne peut pas être écrit n'est pas marqué : il n'est signalé de nouveau qu'à la prochaine rencontre.
- Quand Windows montre son message pour un disque en cours d'usage, un dossier de ce disque ouvert dans l'Explorateur se ferme.
- Pas de message sous Windows Server, pour un volume qui ne peut pas être monté, pour un volume ouvert depuis LUKS, ni à l'ouverture de session si la tâche `Damage alert` a été retirée.
- Le message lui-même n'a pas encore été vu avec ReiserFS sous Windows 10 et 11.

## Volumes qui restent en lecture seule

- Format 3.5, noms qui ne sont pas classés par `r5`, journal non pris en charge ou illisible, volume marqué comme abîmé.
- Volume plus grand que sa partition.
- Volume où les zones réservées par BitLocker ne sont pas marquées comme occupées, jusqu'à `chkdsk X: /F`.
- Reiser4 n'est pas lu du tout.

## Écriture

- Le driver ne sauve jamais des données que le disque n'a pas reçues. Sur un disque dans l'ordinateur, les derniers fichiers écrits avant une coupure de courant peuvent manquer, être plus courts ou finir par des zéros, comme avec NTFS. Le volume reste cohérent.
- Le contenu des fichiers n'est pas dans le journal : un remplacement interrompu peut mélanger ancien et nouveau contenu.
- Une très grosse écriture ou suppression interrompue laisse un volume correct, mais un fichier plus court que prévu.
- La fin des petits fichiers prend un bloc entier, donc plus de place que sous Linux.
- Les attributs étendus de Linux ne sont pas supprimés avec leur fichier. Leur place reste prise ; un nouveau fichier n'en hérite pas.
- Sur un disque USB, un fichier est sur le disque dès qu'il est fermé, une suppression ou un nouveau nom tout de suite. Supprimer est donc bien plus lent que sur un disque interne, comme avec NTFS et FAT32.
- Sur un disque USB, créer beaucoup de petits fichiers va moins vite qu'avec FAT32 et NTFS. À la dernière mesure, 62 par seconde contre 89 avec FAT32 et 122 avec NTFS ; pour les supprimer, 108 contre 112 et 209. Le driver attend le disque entre la copie dans le journal et le bloc qui la valide. Cette attente est gardée exprès : sans elle, une coupure de courant pourrait laisser un volume abîmé, car le journal de ReiserFS n'a pas de somme de contrôle qui révélerait une copie incomplète. FAT32 n'a pas de journal et n'attend jamais.
- Dans VeraCrypt, ou sur un disque que Windows dit interne, les fichiers des dernières secondes peuvent être perdus si le disque est arraché. Vu avec VeraCrypt, avec ReiserFS comme avec NTFS.
- Sur un disque interne, créer et supprimer beaucoup de petits fichiers ne va pas moins vite qu'avec NTFS. À la dernière mesure, 2 144 créés par seconde contre 1 120 avec NTFS et 446 avec FAT32. Toutes ces vitesses viennent de disques virtuels sous Windows Server 2022 ; un vrai disque en donnera d'autres.
- Quand le disque refuse d'écrire le journal, ou sur un disque interne le contenu de petits fichiers, le volume passe en lecture seule jusqu'au montage suivant, et les derniers noms, tailles et suppressions sont perdus. Windows le dit.
- Le message « Échec de l'écriture différée » peut ne pas nommer le fichier perdu. Son nom est dans le journal Système, événement 50. Vu sous Windows Server 2022.
- Quand un disque refuse d'écrire, chaque perte est annoncée, mais pas toujours fichier par fichier : quand seuls les noms n'ont pas pu être écrits, un événement vaut pour tout le volume. Un fichier peut aussi être annoncé deux fois, par Windows (événement 141) et par le driver (événement 50). C'est gardé exprès : mieux vaut deux messages qu'une perte silencieuse.

## Fonctions de Windows

- La taille d'un volume se change avec `rfsdopt X: /SIZE`, pas avec les outils de Windows : la Gestion des disques, `diskpart` et `Resize-Partition` refusent ReiserFS, comme ils refusent FAT32.
- Le changement de taille est refusé sous BitLocker, avant toute écriture. BitLocker garde ses propres places dans la partition, et ce qui est écrit dans la place ajoutée reste en clair sur le disque. La façon de faire de NTFS est notée, à étudier plus tard.
- Dans VeraCrypt, LUKS ou LVM, seul le volume ReiserFS change. Ce qui le contient garde sa taille.
- Ne jamais réduire un volume ReiserFS sur un PC sans le driver : Windows accepte, et la fin des fichiers est coupée. Le driver le monte ensuite en lecture seule. Si rien n'a été créé dans la place libérée, rendre à la partition son ancienne taille exacte rétablit tout : cela a été essayé, et aucun octet n'avait changé.
- Pour un changement de taille, le retrait du disque et l'arrêt du programme en plein milieu ont été essayés sous Windows. La perte de ce que le disque avait encore dans son cache n'est prouvée que par simulation.
- Windows refuse les clichés instantanés pour ce volume.
- `chkdsk` a besoin de VolFormat 1.1 ou plus récent. Sans lui, utiliser `reiserfsck`.
- `defrag X:` marchera avec les disques ReiserFS une fois installée la prochaine version de VolFormat, qui apporte un `defrag.com` commun. VolFormat 1.1 ne le contient pas, et Windows seul refuse le volume. D'ici là, l'optimisation est faite par notre propre tâche et par `rfsdopt`.
- `rfsdopt` ne déplace jamais les morceaux de 64 Mo ou plus.
- Une mise à jour et une désinstallation demandent un redémarrage : Windows ne décharge pas un driver de système de fichiers.
- `--rebuild-tree` n'est jamais lancé automatiquement, car des fichiers peuvent être perdus. Copier d'abord le disque.

## Chiffrement

- BitLocker ne peut être ni désactivé ni activé sur un volume qui contient déjà du ReiserFS. Les deux sont à l'étude. Copier les fichiers ailleurs, puis formater.
- Formater avec les fonctions de Windows retire BitLocker, quel que soit le système de fichiers. Vérifier le cadenas ensuite.
- LUKS : mot de passe seulement, AES seulement, pas de fichier de clé, pas de disque entier sans partition, pas de TRIM. Le volume est fermé avant la veille.
- LVM : seulement dans LUKS ou autour de LUKS, et seulement les volumes logiques simples sur un seul disque.
- VeraCrypt ne laisse pas passer le TRIM pour un coffre dans un fichier.
