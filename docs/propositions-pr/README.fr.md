# Propositions de PR

[English](README.md)

Aucune PR n'est ouverte. Ordre conseillé : 1 à 6. La PR 7, pour le formatage, est à part. Les PR 2 et 3 s'appuient sur la branche de la PR 1, la PR 8 sur `fix/demontage`, la PR 9 sur `integration/0.28`. Les PR 13 à 19 viennent après les autres, dans cet ordre.

| N° | Branche | Texte |
|---|---|---|
| 1 | `tests/lecture` | [1-tests-lecture.md](1-tests-lecture.md) |
| 2 | `fix/lecture-fichiers` | [2-lecture-fichiers.md](2-lecture-fichiers.md) |
| 3 | `fix/volume-abime` | [3-volume-abime.md](3-volume-abime.md) |
| 4 | `fix/alignement-x64` | [4-alignement-x64.md](4-alignement-x64.md) |
| 5 | `fix/memoire-non-executable` | [5-memoire-non-executable.md](5-memoire-non-executable.md) |
| 6 | `fix/taille-partition-gpt` | [6-taille-partition-gpt.md](6-taille-partition-gpt.md) |
| 7 | `ajout/volformat` | [7-formatage.md](7-formatage.md) |
| 8 | `ajout/montage-automatique` | [8-montage-automatique.md](8-montage-automatique.md) |
| 9 | `ajout/relecture-journal` | [9-relecture-journal.md](9-relecture-journal.md) |
| 10 | `fix/noms` | [10-noms.md](10-noms.md) |
| 11 | `fix/chargement-windows-10`, `fix/demontage`, `ajout/ecriture-volume-verrouille` | [11-chargement-demontage.md](11-chargement-demontage.md) |
| 12 | `fix/montage-echoue` | [12-montage-echoue.md](12-montage-echoue.md) |
| 13 | `ajout/liens` | [13-liens.md](13-liens.md) |
| 14 | `ajout/ecriture-journalisee` | [14-ecriture.md](14-ecriture.md) |
| 15 | `ajout/creation-liens` | [15-creation-liens.md](15-creation-liens.md) |
| 16 | `ajout/regroupement` | [16-regroupement.md](16-regroupement.md) |
| 17 | `ajout/optimisation` | [17-optimisation.md](17-optimisation.md) |
| 18 | `ajout/veille` | [18-veille.md](18-veille.md) |
| 19 | `ajout/volume-abime` | [19-signaler-volume-abime.md](19-signaler-volume-abime.md) |

Chaque texte indique ses issues : `Fixes #N` si elle est réglée et vérifiée, `Refs #N` si elle ne l'est qu'en partie ou reste à confirmer. Pour Bo Brantén, garder les liens d'origine : nos numéros ne lui diront rien.

## Dernier commit de chaque branche

Ces branches ont été fusionnées dans `integration/0.28`, puis supprimées le 31 décembre 2026. Pour en refaire une pour une PR : `git branch <nom> <commit>`.

| Branche | Dernier commit |
|---|---|
| `ajout/creation-liens` | `ed9adea7036dbf40f8828d5fd7c2dc572cf997ea` |
| `ajout/ecriture-journalisee` | `806ee38c4ea1819fbcc07d55c8d60e2ca9879217` |
| `ajout/ecriture-volume-verrouille` | `c7335086111b521d1a498e98883f30c2b2177198` |
| `ajout/liens` | `43bebaa13fd7bc61e02dab92273084ccb593c696` |
| `ajout/montage-automatique` | `a19dbf8c46b5fc2c47cb1a82a34b1ab917d0dcc5` |
| `ajout/optimisation` | `7a39483aaf40c73395d0ab819bc7b40bd5e2b2ff` |
| `ajout/outil-optimisation` | `c54a887cb166ecb0c4491e4ad3330e484b26dc62` |
| `ajout/regroupement` | `02a8e087013c7035abb36590e5c99b36d2c0670f` |
| `ajout/relecture-journal` | `14daf732387bf9b73e03fe61889cdc4f2aa29cd5` |
| `ajout/veille` | `c6fdf9949e5685012c9e43e163a65a43ab639c5a` |
| `ajout/volformat` | `9e99f9dd65272f8d113fbd4027581dfb1e984cff` |
| `ajout/volume-abime` | `3f8887ec69e1d28518e09e66cb4a3ce1f8d1012c` |
| `fix/alignement-x64` | `d984ee427277f5ec55979902fe8ec5f80bf3682a` |
| `fix/chargement-windows-10` | `6dd4799a91d01635c9ae213b33b92b497dc0ef69` |
| `fix/demontage` | `3c7127b0b9540933d37fef7f7220cc362890fd0e` |
| `fix/lecture-fichiers` | `c35fb0d5e1b8bc06634f0acdf4422a6733cb26ba` |
| `fix/memoire-non-executable` | `672d15e844276fed8cbe6a4d9e4dbc5c2d4911bc` |
| `fix/montage-echoue` | `5aded42992cfc937c0b09ee2d5c0c8445f2e2f93` |
| `fix/noms` | `3d6993f3de7a1084b6aa120bee1bfea8803e4de6` |
| `fix/taille-partition-gpt` | `9ef405c9d9be9747d0c31fddaacb8deefaf11d40` |
| `fix/volume-abime` | `bc3defec83a41dcfe3139f6dddc2e11853409893` |
| `tests/lecture` | `3ee761760930b0a233cc5230cd3d364b136c7173` |
