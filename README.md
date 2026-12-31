# ReiserFS-Windows (rfsd)

[Français](README.fr.md)

Windows file system driver for ReiserFS v3 partitions. Version 0.28, in preparation, reads and writes them once [installed by hand](https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/integration/0.28/outils/INSTALLATION.md). So far it has been tried only on Windows Server 2022, with virtual disks. In development: do not use it on data you have no copy of. Based on version 0.27b by Bo Brantén.

- `main`: rfsd 0.27b of 24 June 2024, without the prebuilt binaries, from https://www.acc.umu.se/~bosse/
- `integration/0.28`: 0.27b plus the prepared fixes and tests. It builds for x64 and passes its read, write and repair tests on Windows Server 2022.
- The original 2005 code by Mark W Piper is not in this repository: https://sourceforge.net/projects/rfsd/
- Before installing: [remaining bugs and known limits](docs/bugs-et-limites.md).
- Plans: [roadmap](docs/feuille-de-route.md), [prepared pull requests](docs/propositions-pr), [useful Ext4Fsd fixes](docs/correctifs-ext4fsd.md), [64-bit assessment of the 2005 code](docs/etat-des-lieux-64-bits.md)
- Old SourceForge tickets: [docs/issues-sourceforge](docs/issues-sourceforge)

To build: open `sys/rfsd.sln` with Visual Studio 2022 and the WDK, platform x64.

## Reuse and contribute

This project is open source. You may take it over, change it and share it, under its license. Bo has no public repository for this driver: if possible, offer your changes here, as an issue or a pull request, so that everyone benefits.

## Authors and history

**The driver**

- **Mark Piper** is the original author. He wrote it for ReiserFS from two other drivers: **Ext2fsd** by Matt Wu and **Romfsd** by Bo Brantén. His code is published on SourceForge.
- **Bo Brantén** then maintained it for later versions of Windows, up to 0.27b of 24 June 2024 (https://www.acc.umu.se/~bosse/). That version is the base of this one.
- The changes in this repository come from the ReiserFS for Windows contributors.

**ReiserFS and its Linux code**

- **Hans Reiser** started the ReiserFS project, was its main architect and one of its programmers. His company, Namesys, developed it. The driver uses definitions and headers from the Linux version.
- Among the programmers of version 3: **Vladimir Saveliev**, **Anatoly Pinchuk** (indirect items and unformatted nodes), **Chris Mason** (journal), **Jeff Mahoney** (bitmaps, big-endian), **Oleg Drokin** (debugging, large writes), **Alexander Zarochentcev** (resizer), **Yury Rupasov** (r5 hash), **Jeremy Fitzhardinge** and **Colin Plumb** (tea hash). The full text is in [reiserfs/README](sys/inc/linux/reiserfs/README).

**The tools**

`mkreiserfs` and `reiserfsck` come from reiserfsprogs 3.6.27 and are being prepared for Windows in the branch `ajout/volformat`. **Vitaly Fertman** wrote the check and repair tool for version 3 and maintained the package. The ReiserFS development community took over after Namesys closed. The complete credits, sponsors included, are in the [CREDITS file of reiserfsprogs](https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/ajout/volformat/outils/reiserfsprogs/CREDITS).

## License

GPL v2 or later, see [COPYING.TXT](COPYING.TXT) and [readme.txt](readme.txt).

- Copyright (C) 1999-2020 Mark Piper, Matt Wu, Bo Brantén
- ReiserFS headers from the Linux kernel: copyright Hans Reiser, see [reiserfs/README](sys/inc/linux/reiserfs/README). The other files keep the names of their authors.
- Changes in this version: Copyright (c) 2026 ReiserFS for Windows contributors
