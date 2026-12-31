# Follow the symbolic links written by Linux

## English

Symbolic links were shown as small files holding their target. Windows now sees them as links and follows them itself, inside the volume. Relative links, links from the root, links to folders and broken links are handled. A program sees the link itself when it asks for it, so deleting or renaming a link never touches its target.

**Branch:** `ajout/liens`, on top of the names, the journal replay and automatic mounting.

**Checked:** Windows Server 2022, x64, 42 checks out of 42 on links written by Linux tools.

**Issues:** Refs #16: creation is in another pull request.

## Français

Les liens symboliques étaient montrés comme de petits fichiers contenant leur cible. Windows les voit maintenant comme des liens et les suit lui-même, à l'intérieur du volume. Les liens relatifs, depuis la racine, vers un dossier et cassés sont traités. Un programme voit le lien lui-même quand il le demande : supprimer ou renommer un lien ne touche donc jamais sa cible.

**Branche :** `ajout/liens`, au-dessus des noms, de la relecture du journal et du montage automatique.

**Vérifié :** Windows Server 2022, x64, 42 contrôles sur 42 sur des liens écrits par des outils Linux.

**Issues :** Refs #16 : la création est dans une autre PR.
