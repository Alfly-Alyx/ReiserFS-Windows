# Correctifs d'Ext4Fsd utiles

[English](correctifs-ext4fsd.md)

Relevé du 27 décembre 2026, en lecture seule. Bo Brantén n'a pas de dépôt public pour rfsd ; [Ext4Fsd](https://github.com/bobranten/Ext4Fsd) a la même origine et des défauts parfois communs. Rien n'a été copié : seul ce qui s'applique est réécrit pour rfsd. Licence d'Ext4Fsd : GPL v2, d'après son README.

| PR | Auteur | Sujet | Pour rfsd |
|---|---|---|---|
| [114](https://github.com/bobranten/Ext4Fsd/pull/114), ouverte | Alfly-Alyx | Écran bleu quand un montage échoue | **À reprendre.** rfsd laissait le cache du volume derrière lui, et pouvait annoncer un montage réussi alors que la mémoire manquait. Réécrit dans `fix/montage-echoue`, compilé ; pas encore provoqué dans Windows |
| [93](https://github.com/bobranten/Ext4Fsd/pull/93), fusionnée | HorusGod007 | Blocage quand un disque USB est retiré | Même attente sans limite dans rfsd. **Non repris tel quel** : après 30 secondes, le code annule la demande puis attend encore sans limite, et `Ext2ReadWriteBlocks` rend la main alors que le disque peut encore écrire dans la mémoire. L'arrachage de rfsd est couvert par nos propres essais |
| [89](https://github.com/bobranten/Ext4Fsd/pull/89), fusionnée | DymOK93 | En-tête avancé des fichiers effacé après son initialisation | Sans objet : rfsd utilise l'en-tête simple |
| [62](https://github.com/bobranten/Ext4Fsd/pull/62), fusionnée | Vince1171, d'après ReactOS | Lecture jamais terminée sur un volume verrouillé | Sans objet : rfsd n'a pas ce passage |
| [59](https://github.com/bobranten/Ext4Fsd/pull/59), fusionnée | Vince1171, d'après ReactOS | `=` à la place de `==` | Sans objet : rfsd n'a pas ces réglages |
| [101](https://github.com/bobranten/Ext4Fsd/pull/101), ouverte | Avalonia-0 | Dossier vide annoncé comme absent | Sans objet : rfsd montre déjà `.` et `..` |
| [43](https://github.com/bobranten/Ext4Fsd/pull/43), fusionnée | Olof-Lagerkvist | Compilation avec des outils récents | Sans objet : rfsd compile déjà |
| [102](https://github.com/bobranten/Ext4Fsd/pull/102), [103](https://github.com/bobranten/Ext4Fsd/pull/103), [110](https://github.com/bobranten/Ext4Fsd/pull/110), ouvertes | Obsidian-Jackal, PULLUP114514 | Programme Ext2Mgr et son service | Sans objet : rfsd n'a pas ces programmes |
| [115 à 120](https://github.com/bobranten/Ext4Fsd/pulls), ouvertes | Alfly-Alyx | Lettres, formatage, VolFormat, arrachage, réparation | rfsd a déjà son propre équivalent |

Les PR 38, 60 et 61 ne changent que la présentation ou la compilation.
