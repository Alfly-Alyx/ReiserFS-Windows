# Roadmap

[Français](feuille-de-route.fr.md)

Written on 27 December 2026. Base: rfsd 0.27b by Bo Brantén (24 June 2024). The 2005 code is on https://sourceforge.net/projects/rfsd/.

## State of 0.27b

- It builds for x64 unchanged with Visual Studio Build Tools 2022 and WDK 10.0.26100.0, in Debug and Release.
- It already fixes the 2005 memory overflow (`RfsdBuildBDL2`, fixed in 0.25), folder listings and file tails.
- License: GPL v2 or later, text in `COPYING.TXT`.
- It is read-only and **ignores the journal** of the volume. After a crash under Linux it can therefore show an old or inconsistent state. Fixed in `ajout/relecture-journal`.
- Built as is with this WDK, it does not load on Windows 10: see `fix/chargement-windows-10`.

## Fixes that are ready

| Branch | Problem in 0.27b | Checked |
|---|---|---|
| `tests/lecture` | No tests | 20 read cases, without loading a driver |
| `fix/lecture-fichiers` | Wrong data when an uncached read starts inside a block; contents of block 0 instead of zeros in sparse files; memory left unfilled when a file ends with a hole | Reproduced, then fixed in the tests |
| `fix/volume-abime` | A damaged volume overflows kernel memory | Reproduced, then fixed in the tests, including 3000 randomly damaged trees. Still to be tried in Windows: the sandbox stopped when it opened such a volume |
| `fix/alignement-x64` | Lists, locks and pointers misaligned on x64 | Build and size checks |
| `fix/memoire-non-executable` | Executable kernel memory, discouraged with memory integrity | Build only |
| `fix/chargement-windows-10` | Built with WDK 26100, the driver needed four functions missing from Windows 10 and did not load (error 127) | Seen in the sandbox; once fixed, the driver loads there and reads 3483 files out of 3483 unchanged |
| `fix/demontage` | Forced dismount or unplugging: the volume was freed while files were still open | Build only |
| `fix/montage-echoue` | A failed mount left the volume cache behind, and could be reported as a success when memory ran out; a disk unplugged during the mount crashed Windows | Crash seen, then gone, on Windows Server 2022; the rest: build only |
| `ajout/ecriture-volume-verrouille` | `chkdsk /F` and `format` could not write to a volume mounted by rfsd. Now only the program that locked the volume can | Build only |
| `ajout/relecture-journal` | After unplugging, the driver showed an old state, or no files at all | 3483 files out of 3483 read, with 866 blocks good only in the journal |
| `ajout/montage-automatique` | No drive letter for ReiserFS volumes, which Windows hides even from the mount manager | Windows Server 2022 |
| `fix/noms` | Wrong accents, invalid names, `Makefile` mistaken for `makefile` | Tests and Windows Server 2022 |
| `fix/taille-partition-gpt` | Approximate partition size on GPT disks | Build only |

`integration/0.28` holds them all, with writing and link creation: every test passes and the x64 build gives no warning. The pull request texts are in [propositions-pr](propositions-pr).

Bo Brantén has no public repository for rfsd, only archives on his site. Pull requests can therefore be opened in this repository, and the fixes offered to him by e-mail.

## Requested features

rfsd stays a native Windows driver: neither WinFsp nor Dokan.

### 1. Automatic mounting

Written in `ajout/montage-automatique` and tried on Windows Server 2022: letter given, removed, changed, kept when plugged in again, mounting in a folder, hidden partitions and partitions without a letter respected, `mountvol /N` respected. One difference from NTFS: a Linux partition marked "no drive letter" stays invisible. Still to try: startup, offline disk, hibernation. The driver watches for new volumes. When one holds a ReiserFS super block, it asks the Windows mount manager for the next free letter. An existing letter is kept, and `mountvol /N` turns this off. No service or separate program is needed.

The installer is written in `integration/0.28`. It installs the driver, started with Windows, the tools and `urfsd.dll`. If VolFormat is missing, it downloads version 1.0 from GitHub, checks its SHA-256 and installs it without a window. If that fails, everything else is installed anyway.

Fully tried on Windows Server 2022, as a silent installation (43 checks): with and without access to GitHub, displayed names, icon, keys, task started by hand, update, uninstallation. Windows does not unload a file system driver, so an update (exit code 3010) and an uninstallation finish at the next restart. Installing again before that restart is refused, and nothing is written. Installing the same version again needs no restart. Left for the VMs: the window itself and the restart.

### 2. Unplugging without dismounting

In read-only mode the driver writes nothing to the disk: unplugging it cannot damage data. Checked on Windows Server 2022 with an open file and an open folder.

With writing, what the journal can guarantee is that **the file system stays consistent** after unplugging. No driver can save data the disk has not received yet. The risk can be reduced by writing without delay on removable disks and committing the journal often.

Done:
1. replay the journal when mounting, in memory, without changing the disk: `ajout/relecture-journal`;
2. change the volume through transactions, flushing the disk cache at the right moments: `ajout/ecriture-journalisee`;
3. grow, shorten, create, rename, move, replace and delete files and folders, in the same branch (`tree.c` and `object.c`);
4. simulate power cuts at any time. Over 60 sequences of 500 random operations and 150,000 cuts, the volume is always exactly as before or as after the operation that was cut. `reiserfsck` finds no error in the states it checked. Mistakes added to the code on purpose are caught by these tests.

Known limits:
- format 3.6 and names sorted by `r5` only, which `mkreiserfs` chooses by default. Other volumes stay read-only;
- file contents are not in the journal, as in Linux by default: an interrupted overwrite can mix old and new contents;
- a very large write or deletion takes several transactions. If interrupted, it leaves a correct volume, but a file shorter than expected;
- the end of small files takes a whole block, which uses more space;
- Linux extended attributes are not deleted with their file;
- changed volumes have not been read by a real Linux yet.

Linked to the driver in `ajout/ecriture-journalisee` (`change.c`), off by default: `WritingSupport` = 1 in the registry turns it on. On Windows Server 2022, 76 checks out of 76 pass: 1,800 random operations compared with NTFS, `robocopy`, full disk, four unpluggings of a virtual disk during writing. `reiserfsck` finds no error afterwards. Snapshots (`vssadmin`) are refused by Windows for this volume.

Grouped transactions, in `ajout/regroupement`, so that many small files are written faster. Changes are committed together after about one second, instead of one by one. They are committed at once when a program flushes a file or writes through, and when a changed file is closed on a disk that can be unplugged. After a cut, the volume is exactly as one of the operations since the last commit left it. A block freed in a group is not used again before the commit. Passed off Windows with 2,500 cuts on each of three sequences; mistakes added on purpose are caught. On Windows Server 2022, 1,000 small files take 2 seconds instead of about 20.

Hibernation, in `ajout/veille`: if another system changed the volume while the PC slept, nothing more is written until the next mount. Not tried yet with a real hibernation.

This is by far the largest part. `write.c` and part of `rfsd.c` come from Ext2fsd, are disabled and do not suit ReiserFS. As ReiserFS was removed from Linux 6.13, the reference is the code of earlier kernels, under GPL v2.

### 3. Formatting

In Windows, formatting is not done by the driver but by a program that locks the volume and writes to it. Written, tried on images only:

- `mkreiserfs` from reiserfsprogs 3.6.27, ported to Windows;
- `urfsd.dll`, the module that `format X: /fs:rfsd` loads. Windows builds its name from "U" followed by the file system the driver reports. Checked in the programs of Windows 10 (19045) and 11 (26100);
- [VolFormat](https://github.com/Alfly-Alyx/VolFormat), the formatting window. Branch `ajout/volformat`: `urfsd.dll` adds ReiserFS to it, with a registry key. This branch will be a separate pull request.

The Windows "Format" window is left alone: according to WinBtrfs, its list is fixed. rfsd adds nothing to the right-click menu; our attempt stays in the history of `integration/0.28` (commit b9693ae). VolFormat installs its own entry.

### 4. Repair

Same principle, with `reiserfsck`. `reiserfsck --check X:` checks without writing, `reiserfsck --fix-fixable X:` repairs simple errors. `chkdsk /F` checks first and repairs only if needed: a healthy volume is not changed and gives code 0. The Windows `chkdsk` sees "RAW" and does not call `urfsd.dll`: the VolFormat project is preparing a shared module (`uraw.dll`), which rfsd does not install itself. A full rebuild stays a separate command: `reiserfsck --rebuild-tree` can lose data if interrupted, so copy the disk first.

### 5. Links

- Followed from Windows as reparse points: `ajout/liens`, 42 checks out of 42 on Windows Server 2022.
- Created with `mklink`, `/D`, `/J` and `/H`: `ajout/creation-liens`, checked on Windows Server 2022.
- ReiserFS has no junctions: `/J` is stored as a relative symbolic link, which Linux follows too. It reads back as a symbolic link. A target on another volume is refused. Moving a folder that holds such a link can break it.
- `mklink /H` refuses any volume that is not called NTFS. As WinBtrfs does, the driver gives that name to `cmd.exe` only, and only when writing is on.
- Deleting or renaming a link never touches its target, even when a whole folder is deleted: checked in the same tests.

### 6. TRIM and defragmentation

After writing. Optimization must be automatic, without user action, and follow what Windows does on NTFS disks.

The Windows `defrag` refuses the volume (0x8900002F). Nothing is intercepted: it will be a task of our own, and a separate command to start it by hand. A command shared by all the drivers may replace it.

What Windows does, recorded on 27 December 2026:

| Point | Windows on NTFS | Source |
|---|---|---|
| Start | Automatic maintenance, every 7 days, caught up after a month; no fixed time | `ScheduledDefrag` task of Windows 10 (19045) |
| Command | `defrag -c -h -o -$`: all volumes, the right operation for each disk | same task |
| Same command on Server 2022 and 2025 | `defrag -c -h -k -g -$`, task disabled by default | recorded by the Ext4Fsd project, not checked again here |
| Priority | Normal (`-h`), not low | defrag |
| Battery | Does not start on battery, stops if the PC switches to it | same task |
| PC in use | Stops when idle time ends, without restarting by itself (`RestartOnIdle` false); does not wake the PC | same task |
| Hard disk | Analysis, then defragmentation | [Optimize-Volume](https://learn.microsoft.com/powershell/module/storage/optimize-volume) |
| SSD with TRIM | TRIM of the free space | Optimize-Volume |
| SSD, once a month | Traditional defragmentation as well as TRIM | [defrag](https://learn.microsoft.com/windows-server/administration/windows-commands/defrag), and the event log of a Windows 10 PC |
| SSD without TRIM, unknown type | Nothing | Optimize-Volume |
| Volume marked damaged, or locked | Skipped | defrag |
| Fragments of 64 MB or more | Left in place, according to a text about Vista | [Microsoft storage team](https://techcommunity.microsoft.com/blog/filecab/disk-defragmenter-faq/423239) |
| Less than 15% free space | Partial defragmentation | defrag |
| External disk | TRIM seen on a volume named "External"; the documentation does not mention it | event log of the same PC |
| Deleting a file | TRIM sent at once | [fsutil behavior](https://learn.microsoft.com/windows-server/administration/windows-commands/fsutil-behavior), `DisableDeleteNotify` = 0 |

Not documented: the fragmentation level that starts defragmentation, and the case of a read-only volume.

Safeguards: TRIM only once the transaction is committed in the journal; every block move goes through the journal, with the same simulated cuts; nothing on a damaged or read-only volume. The monthly defragmentation of SSDs is the only known difference from Windows. According to [the Microsoft storage team](https://www.hanselman.com/blog/the-real-and-complete-story-does-windows-defragment-your-ssd), it only helps volumes that have snapshots. It stays off unless decided otherwise; whether Windows accepts a snapshot of an rfsd volume is still to be checked.

Decided: both, automatic optimization in each driver and, later, an optional shared `defrag.com` prepared by the VolFormat project. rfsd neither develops nor installs that `defrag.com`. Our command must therefore:
- refuse a second optimization of a disk while a first one is running;
- be callable by another program: simple arguments, clear exit code;
- check that the volume really is ReiserFS before doing anything.

Rule shared by all the drivers against two optimizations of one disk, proposed by the VolFormat project:
- mutex `Global\VolFormatOptimize-Disk<number>`, with the decimal number of the physical disk (`IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS`), taken by our tool and held during the whole optimization, except for an analysis alone;
- `CreateMutexW`, then a wait of 0 ms. `WAIT_OBJECT_0` or `WAIT_ABANDONED`: go on. `WAIT_TIMEOUT` or access denied: disk busy, do nothing, say so and return a non-zero code (0 for the automatic start, which will try again);
- volume on several disks: all the mutexes in ascending order, and release them all if one is busy;
- known limit: the Windows `defrag.exe` ignores this name.

Compared, and chosen: both together. The driver makes the changes, under its own locks and through the journal; a maintenance task, with the settings of `ScheduledDefrag`, only chooses the moment.

**State:** the driver part, the command `rfsdopt` and the task are in `integration/0.28`. So are the registrations for the shared `chkdsk` and `defrag.com` modules of VolFormat, whose interfaces are not declared final yet. On Windows Server 2022, defragmentation, TRIM on virtual disks, the refusal of a second optimization, the creation of the task, and the real `chkdsk` and `defrag` through test builds of the VolFormat modules pass. Still to check: the automatic start of the task, and real disks.

### 7. Diagnostics and sleep

- A diagnostic mode with a log, requested as early as 2005.
- With writing: write everything before shutdown and hibernation, and check on wake-up that Linux has not changed the volume.

## Tests in Windows

`.github/workflows/essai-windows.yml` builds the driver and tries it on a disposable Windows Server 2022 machine, started by hand and at no cost. The final tests on Windows 10 and 11 are still to be done.

## Proposed order

1. Try `integration/0.28` read-only in the Windows sandbox, on ReiserFS images: done on Windows 10, Windows 11 remains.
2. Installer and automatic mounting: written, tried on Windows Server 2022.
3. Journal replay in memory: written, to be tried in Windows.
4. Formatting, checking and repair: written, to be tried on real volumes.
5. Journaled writing, off by default: linked to the driver, tested on Windows Server 2022.

## VM stage: one Windows 10 VM and one Windows 11 VM

This stage starts once the whole driver and the pull request texts are ready, and once the other drivers of the same family and VolFormat are finished and pass on GitHub. No VM before that. A version is then built that stays **local**: no release, no compiled file in the repository, no GitHub Actions artifact.

In each VM, with test signing on and a snapshot taken before installation, to start again from scratch:

| Test | What must happen |
|---|---|
| Installation, with then without a network | Driver, tools and `urfsd.dll` in place. VolFormat is installed if missing; without a network the rest is installed anyway, without a ReiserFS entry |
| `essai.ps1`, then `essai.ps1 -Ecriture` | Every check already done on Server 2022 passes |
| Startup | Internal ReiserFS disk present at startup: same letter as before; normal startup without this disk, and with a damaged volume |
| Disk offline, then online | The letter comes back, as on NTFS |
| Sleep and hibernation | Files intact on wake-up, even during a copy; disk removed or changed by Linux during sleep |
| Shutdown and restart during a copy, VM powered off abruptly | `reiserfsck` finds no error; finished files are intact |
| `chkdsk` and `reiserfsck` | Check and repair a healthy volume, then a damaged one. `chkdsk` depends on the shared VolFormat module |
| `format` and VolFormat | Volume formatted, mounted and usable at once |
| Links | `mklink`, `/D`, `/J`, `/H`, shortcuts, in Explorer and on the command line; deleting a link keeps its target |
| Unplugging | During a read, a write and a listing |
| Optimization | TRIM on a disk reported as an SSD, defragmentation on a hard disk, nothing on a damaged or read-only volume, automatic start, two starts at the same time |
| Explorer | Copy, move, rename, Recycle Bin, properties, opening and saving from common programs |
| Reading with a real Linux | Volume written by Windows, mounted by a kernel that still has ReiserFS, then `reiserfsck` |
| Uninstallation, then restart | No driver, key or task left; VolFormat stays; volumes keep their data |
| Windows 11 only | With and without memory integrity |

## Last stage: a real disk and a real PC

Order: GitHub first, then the VMs, then a real PC with Windows 10. This stage starts only once the first two have passed, on an explicit go-ahead. Only use disks without important data, and keep a copy of anything else on the PC. Checks to do by hand, once on a hard disk and once on an SSD:

- [ ] Plug in, internal and USB: the letter appears by itself, and is the same after a restart.
- [ ] Copy a large folder in both directions, then compare the files.
- [ ] Pull out the USB cable during a write, then plug in again: the volume mounts, the finished files are intact, `reiserfsck --check` finds no error.
- [ ] Sleep, then hibernation, with a file open and during a copy: files intact on wake-up.
- [ ] Shut down and restart normally during a copy.
- [ ] Optimization: TRIM on the SSD, defragmentation on the hard disk; files unchanged afterwards.
- [ ] Format with VolFormat, then check with `reiserfsck`.
- [ ] Read the disk again under a Linux whose kernel still has ReiserFS, compare the files, run `reiserfsck`, write a few files there, then come back to Windows.
- [ ] Uninstall: Windows starts normally, the disk keeps its data.
