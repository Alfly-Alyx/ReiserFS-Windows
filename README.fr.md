# ReiserFS-Windows (rfsd)

[English](README.md)

Pilote de système de fichiers Windows pour les partitions ReiserFS v3. La version 0.28, en préparation, les lit et les écrit une fois [installée à la main](https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/integration/0.28/outils/INSTALLATION.fr.md). Elle n'a été essayée que sous Windows Server 2022, avec des disques virtuels. En développement : à ne pas utiliser sur des données sans copie. Basé sur la version 0.27b de Bo Brantén.

- `main` : rfsd 0.27b du 24 juin 2024, sans les binaires fournis, depuis https://www.acc.umu.se/~bosse/
- `integration/0.28` : la 0.27b avec les corrections et les tests préparés. Elle compile en x64 et passe ses essais de lecture, d'écriture et de réparation sous Windows Server 2022.
- Le code d'origine de 2005, de Mark W Piper, n'est pas dans ce dépôt : https://sourceforge.net/projects/rfsd/
- Avant d'installer : [bugs restants et limites connues](docs/bugs-et-limites.fr.md).
- Suite : [feuille de route](docs/feuille-de-route.fr.md), [PR préparées](docs/propositions-pr), [correctifs d'Ext4Fsd utiles](docs/correctifs-ext4fsd.fr.md), [état des lieux 64 bits du code de 2005](docs/etat-des-lieux-64-bits.fr.md)
- Anciens tickets SourceForge : [docs/issues-sourceforge](docs/issues-sourceforge)

Pour compiler : ouvrir `sys/rfsd.sln` avec Visual Studio 2022 et le WDK, plateforme x64.

## Reprendre et contribuer

Ce projet est open source. Vous pouvez le reprendre, le modifier et le partager, en respectant sa licence. Bo n'a pas de dépôt public pour ce driver : si possible, proposez vos changements ici, par une issue ou une pull request, pour que tout le monde en profite.

## Auteurs et historique

**Le driver**

- **Mark Piper** est l'auteur d'origine. Il l'a écrit pour ReiserFS à partir de deux autres drivers : **Ext2fsd** de Matt Wu et **Romfsd** de Bo Brantén. Son code est publié sur SourceForge.
- **Bo Brantén** l'a ensuite fait évoluer pour les versions suivantes de Windows, jusqu'à la 0.27b du 24 juin 2024 (https://www.acc.umu.se/~bosse/). Elle sert de base à celle-ci.
- Les changements de ce dépôt viennent des contributeurs de ReiserFS for Windows.

**ReiserFS et son code Linux**

- **Hans Reiser** a lancé le projet ReiserFS, en a été l'architecte principal et l'un des programmeurs. Son entreprise, Namesys, l'a développé. Le driver utilise des définitions et des en-têtes de la version Linux.
- Parmi les programmeurs de la version 3 : **Vladimir Saveliev**, **Anatoly Pinchuk** (éléments indirects et nœuds non formatés), **Chris Mason** (journal), **Jeff Mahoney** (tables de blocs, gros-boutisme), **Oleg Drokin** (mise au point, grosses écritures), **Alexander Zarochentcev** (changement de taille), **Yury Rupasov** (hachage r5), **Jeremy Fitzhardinge** et **Colin Plumb** (hachage tea). Le texte complet est dans [reiserfs/README](sys/inc/linux/reiserfs/README).

**Les outils**

`mkreiserfs` et `reiserfsck` viennent de reiserfsprogs 3.6.27 et sont préparés pour Windows dans la branche `ajout/volformat`. **Vitaly Fertman** a écrit l'outil de vérification et de réparation de la version 3 et a maintenu l'ensemble. La communauté de développement de ReiserFS a pris la suite après la fermeture de Namesys. Les crédits complets, avec les soutiens financiers, sont dans le [fichier CREDITS de reiserfsprogs](https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/ajout/volformat/outils/reiserfsprogs/CREDITS).

## Licence

GPL v2 ou ultérieure, voir [COPYING.TXT](COPYING.TXT) et [readme.txt](readme.txt).

- Copyright (C) 1999-2020 Mark Piper, Matt Wu, Bo Brantén
- En-têtes ReiserFS du noyau Linux : copyright Hans Reiser, voir [reiserfs/README](sys/inc/linux/reiserfs/README). Les autres fichiers gardent le nom de leurs auteurs.
- Changements de cette version : Copyright (c) 2026 ReiserFS for Windows contributors
