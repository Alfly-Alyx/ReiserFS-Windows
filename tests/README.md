# Tests

[Français](README.fr.md)

`pwsh tests/run-tests.ps1` builds the driver's real `rfsd.c`, `rfsdblock.c`, `read.c`, `journal.c`, `transact.c`, `tree.c` and `object.c` into a normal program and reads a small generated ReiserFS image. No driver is loaded and no administrator rights are needed. Requirements: Visual Studio Build Tools, WDK, Python 3.

| Group | What it checks |
|---|---|
| `base` | Full files, tails split over two leaves |
| `decalage` | Reads that do not start on a block boundary |
| `creux` | Sparse files, unallocated blocks must read as zeros |
| `abime` | Inconsistent metadata must not overflow memory |
| `journal` | Same files on an unplugged volume, whose tree is only good in the journal |
| `hasard` | 3000 randomly damaged trees must not crash the reader |

With `-Image IMAGE`, every file of a real ReiserFS image is read too, and `coupures` changes 60 of its files in memory through the journal. It then replays 3000 power cuts: writes still in the disk's cache may be missing or half done, and one recovery in two is itself cut. Each time, every file must hold its old or its new contents. `-Fsck reiserfsck.exe` also checks some of these states with `reiserfsck`, on a copy. The image given is never written to.

`arbre` makes 500 random operations: create, write, change the size, rename, move, replace and delete files and folders. After each one it walks the whole tree and compares the used blocks with the bitmaps. It then replays 2500 cuts: the volume must be exactly as before or as after the operation that was cut, and new operations must work. Only the bytes of an interrupted overwrite may be a mix. A fifth argument to `lecture.exe -arbre` gives another random sequence.

The tests `arbre` and `nombreux` run a second time with grouped changes, as in the driver: the commits come at random moments. After a cut, the volume must be exactly as after one of the operations made since the last commit. A file changed since then may already hold newer contents.

Among the operations of `arbre` are steps of defragmentation and TRIM, which must not change anything that can be seen. A block told to be free is filled with junk, as a disk may do. `nombreux` writes eight files in turn, in more than 2,000 pieces, then puts each one back in one piece.

After each operation the PC is told to have slept, so the driver checks each time that the disk is still as it left it. `nombreux` ends with a volume mounted by another system during the sleep: nothing more may be written before the next mount.

With `-Vide EMPTY`, an empty image of 256 MB made by `mkreiserfs`, `nombreux` creates and deletes 20000 names in one folder, names with the same hash, a large file with holes, and fills the disk.

The image comes from `make_image.py`, written from the format described in `sys/inc/reiserfs.h`. It does not replace a test on an image made by `mkreiserfs`, nor a test of the driver inside Windows.
