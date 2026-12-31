# Create links with `mklink`

## English

With writing on, `mklink`, `mklink /D`, `/J` and `/H` work. Symbolic links are written as Linux writes them.

- ReiserFS has no junctions: `/J` makes a relative symbolic link to the folder. A junction to another disk is refused, because Linux could not follow it.
- `cmd.exe` only allows `mklink /H` on a volume that calls itself NTFS. The driver therefore answers "NTFS" to `cmd.exe` alone, and only when writing is on. Every other program sees the real name.

**Branch:** `ajout/creation-liens`, on top of writing and links.

**Checked:** Windows Server 2022, x64: all forms of `mklink`, links made before their target, renaming, `del`, `rd` and `rd /s` on folders full of links. The targets stay intact.

**Issues:** Fixes #16.

## Français

Avec l'écriture allumée, `mklink`, `mklink /D`, `/J` et `/H` fonctionnent. Les liens symboliques sont écrits comme Linux les écrit.

- ReiserFS n'a pas de jonctions : `/J` crée un lien symbolique relatif vers le dossier. Une jonction vers un autre disque est refusée, car Linux ne pourrait pas la suivre.
- `cmd.exe` n'autorise `mklink /H` que sur un volume qui se dit NTFS. Le pilote répond donc « NTFS » à `cmd.exe` seulement, et seulement quand l'écriture est allumée. Tous les autres programmes voient le vrai nom.

**Branche :** `ajout/creation-liens`, au-dessus de l'écriture et des liens.

**Vérifié :** Windows Server 2022, x64 : toutes les formes de `mklink`, liens créés avant leur cible, renommage, `del`, `rd` et `rd /s` sur des dossiers pleins de liens. Les cibles restent intactes.

**Issues :** Fixes #16.
