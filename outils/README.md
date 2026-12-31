# ReiserFS tools for Windows

[Français](README.fr.md)

Port of `mkreiserfs` (formatting) and `reiserfsck` (check and repair) from reiserfsprogs 3.6.27.

- `reiserfsprogs/`: original sources. The first commit imports them unchanged; later commits show every adaptation.
- `windows/`: compatibility layer and build script.

**Not yet tried on a real disk.** Tests cover image files, and virtual disks on Windows Server 2022. The code for volumes (`X:`, run as administrator) is written: a volume is opened for writing only once locked, nothing is written if it is in use, and whole disks and the Windows volume are refused.

[Installing and removing by hand](INSTALLATION.md). `taches/` holds the two scheduled tasks, optimization and alert.

Build with `pwsh outils/windows/build.ps1`. `mkreiserfs` erases the target. `--check` replays the journal in memory and never writes, unlike the original version. Run `--rebuild-tree` on a copy, or with `-R file` so that it can be undone.

## `chkdsk` and `format`

**`chkdsk X:` needs VolFormat 1.1 or later**, to install separately. Alone, the `chkdsk` of Windows sees "RAW" and does not call `urfsd.dll`, whatever the partition type. Without VolFormat, use `reiserfsck --check X:`, which writes nothing, and `reiserfsck --fix-fixable X:` for simple errors. `urfsd.dll` does the same with its `ChkdskEx` function, which follows the interface of that module (`volformat/volchk.h`, published by VolFormat). With `chkdsk /x`, a volume in use is dismounted before the repair. Tried on Windows Server 2022: `chkdsk` reports an error and `chkdsk /F /X` repairs it. It first checks, read-only, that the volume is ReiserFS and does not carry the signature of another file system; if not, it returns without writing anything. `--rebuild-tree` stays a manual command.

`format X: /fs:rfsd /q` does load `urfsd.dll`, from `System32`, and runs `mkreiserfs`. This interface is not documented by Microsoft; it was read from Windows 10 (19045) and Windows 11 (26100).

## Formatting with VolFormat

[VolFormat](https://github.com/Alfly-Alyx/VolFormat) is the formatting window. `urfsd.dll` adds ReiserFS to it with the function `FormatVolume`; `volformat/` holds the files copied from its SDK (MIT license). It only needs the registry key below, whether VolFormat is already installed or not. The volume must be at least 33 MiB, because the journal takes 32. Without the quick option the whole volume is filled with zeros first. The super block is written last, so an interrupted format does not look like a valid volume. The two programs are looked up in the folder named by the value `Dossier` of `HKLM\SOFTWARE\rfsd`, else next to `urfsd.dll`.

| `HKLM\SOFTWARE\VolFormat\FileSystems\ReiserFS` | |
|---|---|
| `Library` (REG_SZ) | `C:\Windows\System32\urfsd.dll` |
| `BlockSizes` (REG_SZ) | `4096` |
| `LabelMax` (REG_DWORD) | `16` |

`chkdsk` also needs `Library` and `Signatures` in `HKLM\SOFTWARE\VolFormat\Checkers\ReiserFS`. The commands are in the [installation guide](INSTALLATION.md). `uraw.dll` belongs to VolFormat: do not change it.

## Writing

The [installation guide](INSTALLATION.md) turns writing on: `WritingSupport` = 1 in `HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters`. Nothing else is needed. To turn it off, run this as administrator, then restart:

```
reg add HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters /v WritingSupport /t REG_DWORD /d 0 /f
```

Without this value, the driver stays read-only. So do some volumes: marked as damaged by `reiserfsck`, format 3.5, names not sorted by `r5`, unsupported journal, write-protected disk.

When the driver has just started for the first time, `rfsdopt /MOUNT` is for the disks already connected: a ReiserFS volume that was already connected, and that Windows had opened as "RAW", is dismounted so that the driver takes it. A volume in use at that time needs a restart.

A volume found damaged also becomes read-only until it is repaired, and Windows is told. `reiserfsck --check X:` shows what is wrong, `reiserfsck --fix-fixable X:` repairs simple errors, and the volume can then be written again without a restart. If `reiserfsck` asks for `--rebuild-tree`, copy the disk first: files can be lost.

## Internal and USB disks

The driver follows the setting that Windows keeps for each disk (Disk Management, properties of the disk, Policies):

- **Quick removal**, the default for USB disks since Windows 10 1809: nothing waits in the memory of Windows. What a program writes goes to the disk at once, and a file is complete there when it is closed. New names, renamings and deletions are on the disk when the operation ends. Wait until the copy has ended before unplugging.
- **Better performance**, or a disk inside the computer: Windows keeps the contents of files in memory first and writes them a little later, as it does with NTFS. Names and sizes are grouped and written about once a second. After a power cut, the last files can be missing, shorter or end with zeros, but never show what another file held there before. When a program asks for its file to be written at once, this is done before it gets the answer. Use "Safely Remove Hardware" for a USB disk.

In both cases the journal keeps the volume consistent if the disk is unplugged. A memory card is always treated as removable, and so is a disk that does not tell. To choose for all ReiserFS disks, set `SyncOnClose` (REG_DWORD) to 1 (always) or 0 (never) in `HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters`, then plug the disk in again. The write cache of the disk itself stays under the control of Windows: the driver does not change it, and asks the disk to empty it at each commit of the journal.

## Disks that now belong to something else

A disk that once held ReiserFS can still carry its old super block after it was given to Linux RAID (md), LVM, LUKS, bcache, BitLocker or another file system. Writing there would destroy what the disk holds now. The driver does not mount such a disk, and `reiserfsck` and `chkdsk` refuse it: nothing is written. To use it for ReiserFS again, format it with `mkreiserfs`.

A disk formatted as ReiserFS under Linux after having left a RAID can still carry the mark of that RAID at its end (formats 0.90 and 1.0). It is accepted when the dates and the size prove that ReiserFS came last. When they do not prove it, the disk is refused: if it really is healthy, remove the mark under Linux with `mdadm --zero-superblock`.

## Changing the size of a volume

`rfsdopt X: /SIZE` gives the size of the volume, the smallest and the largest possible, and changes nothing. `rfsdopt X: /SIZE:20000` gives 20,000 MB to the volume and its partition, `/SIZE:MAX` takes all the free room just after the partition. The files stay and the volume can be used meanwhile. An administrator must run it.

- A size that is not possible is refused and nothing changes. The smallest size depends on the files, on the journal of ReiserFS and on the blocks the driver cannot move; a little room is always kept free. A damaged volume is refused: repair it first.
- To shrink, the files at the end are copied lower, through the journal, before the volume changes. The partition only changes afterwards. To enlarge, it is the other way round.
- If the disk is unplugged or the power is cut meanwhile, the volume has its old size or the new one, with all its files. Running the same command again finishes the work.
- Only the end of the partition moves, so the free room must be just after it. A logical partition of an MBR disk and a dynamic disk are refused.
- **BitLocker**: refused, nothing changes. BitLocker keeps its own areas at fixed places of the partition, and what is written in room added by another program than Windows stays unencrypted on the disk.
- **VeraCrypt, LUKS and LVM**: only the ReiserFS volume changes, inside. The container, the partition or the logical volume that holds it keeps its size.
- Disk Management, `diskpart` and `Resize-Partition` refuse ReiserFS, as they refuse FAT32: they ask the driver nothing.

**Never shrink a ReiserFS volume on a PC without the driver.** Windows then sees it as a partition without a format (RAW): it accepts to shorten it, says it succeeded, and the end of the files is cut off. The driver then mounts this volume read-only, and `reiserfsck` and `chkdsk` refuse it without writing anything. Create nothing in the freed room, and give the partition its exact former size back at once.

A partition enlarged by another program is not a problem: the volume keeps its old size, and `/SIZE:MAX` gives it the added room.

Another program can do the same with `ResizeQuery` and `ResizeSet` of `urfsd.dll` (`windows/resize.h`).

## Encrypted disks

Encryption is not done by this driver. Once VeraCrypt or BitLocker has unlocked a volume, it is used like any other: formatting, reading, writing, checking, repair and optimization. While it is locked, nothing is mounted and nothing is written. Tried on Windows Server 2022 with VeraCrypt 1.26.31, with a container in a file and with an encrypted partition, and with BitLocker on volumes of 400 MB and 20 GB. Volumes encrypted with LUKS are opened by the driver itself, see below.

**VeraCrypt** decides what the optimization can do. It does not let TRIM through for a container in a file. `rfsdopt` finds the disk that holds the file: on a hard disk it defragments, on an SSD it does nothing. For an encrypted partition, TRIM only reaches the disk if it is allowed in the options of VeraCrypt; otherwise VeraCrypt answers that it was done. If the disk cannot be found, the program holds `Global\VolFormatOptimize-NoDisk` instead of the name with the number of the disk: another partition of the same disk can then be optimized at the same time, which is slower.

**BitLocker** keeps four small places of the volume for itself. What is written there is refused or lost. `mkreiserfs` and `reiserfsck` mark these places as used, so that no file goes there, and refuse the volume if they cannot find them. A ReiserFS volume where they are not marked, for example one made before BitLocker was turned on, is mounted read-only. It is not damaged: `chkdsk X: /F` or `reiserfsck --fix-fixable X:` marks them, and writing is then possible. If one of these places falls on the journal or on another fixed part of ReiserFS, the volume stays read-only or cannot be formatted. The driver looks for these places again at each mount, and writes only if each one is reserved or in a file of `System Volume Information`. Programs cannot change the files `FVE2.*` that BitLocker may put there, and the optimization never moves what is in this folder. Formatting with `format` or VolFormat may remove BitLocker, as it does with NTFS: check the padlock afterwards.

**LUKS** is the usual encryption of Linux. Right-click This PC and choose "Unlock with ReiserFS": the LUKS volumes found are listed, even without a drive letter. The same entry is on each disk. On Windows 11 it is under "Show more options". Windows asks for the administrator rights, then for the password, and the decrypted volume gets its own letter. The same entry locks it again.

The driver never opens a LUKS volume by itself. If what is inside is not ReiserFS, it is closed at once, its key is erased, nothing is written, and the format that was seen is shown.

- Opened: LUKS1 and LUKS2, with AES-XTS or AES-CBC-ESSIV, sectors of 512 to 4096 bytes, passwords protected by PBKDF2 (SHA-1, SHA-256, SHA-512) or Argon2.
- Refused, with the reason: other ciphers (Serpent, Twofish), RIPEMD-160 and Whirlpool, a header kept on another disk, integrity protection, a change of encryption that is not finished, a damaged header.
- LVM, in both directions: ReiserFS logical volumes inside a LUKS volume, and LUKS volumes inside logical volumes. One password opens all the ReiserFS logical volumes of a LUKS volume, each with its letter, and the same entry locks them together. Only simple logical volumes are opened: on one disk, in at most 64 pieces. RAID, striping, a cache, thin provisioning, snapshots and a volume spread over several disks are never opened, so nothing is ever written there. A logical volume that has a snapshot is read-only, because writing would make the snapshot wrong. LVM without LUKS is not opened.
- Only a password can be typed, of at most 256 characters. Key files, tokens and TPM are not supported.
- A disk encrypted as a whole, without a partition, is not listed.
- Argon2 needs the memory chosen when the volume was made, often 1 GB, for a few seconds.
- The files written under Windows were read back identical by a Linux kernel, with the three kinds of volume tried (LUKS2, LUKS1 in CBC, LUKS2 with sectors of 4096 bytes).
- The volume is closed when the disk is unplugged or safely removed, and before sleep or hibernation: the password has to be typed again. TRIM is not passed to the disk.
- The password is erased as soon as the key is found. The key stays in the memory of the driver while the volume is open, as with other encryption programs. If Windows crashes at that time and is set to write a complete or kernel memory dump, the key can be in that file. Treat such a dump as a secret, or turn dumps off.
- The entry on This PC is only added for the account that ran the command. The others use the entry on the disks.

## Optimization

`rfsdopt X:` does what Windows does for NTFS: TRIM if the disk supports it, defragmentation if it is known to be a hard disk, nothing otherwise. `/A` only analyses, `/D` defragments, `/L` sends TRIM, `/AUTO` treats every ReiserFS volume of the fixed disks. It asks nothing and opens no window. An administrator must run it, and writing must be on in the driver.

The driver makes every change, in short steps that go through the journal: the program can be stopped at any time. Pieces of 64 MB or more stay where they are.

| Exit code | |
|---|---|
| 0 | done; also without `/A`, `/D` or `/L` when there is nothing to do for this disk |
| 1 | wrong arguments |
| 2 | not a volume of this driver |
| 3 | the disk is already being optimized |
| 4 | `/D` or `/L` does not suit this disk |
| 5 | read-only, locked, or writing off in the driver |
| 6 | failure |
| 7 | `/SIZE`: size not possible, nothing has changed |
| 8 | `/SIZE`: damaged volume, repair it first |

Only one optimization runs per disk: the program holds `Global\VolFormatOptimize-Disk<n>`, the same name as VolFormat. The task `ReiserFS for Windows\Optimize` (`taches/optimisation.xml`) has the same settings as the `ScheduledDefrag` task of Windows: automatic maintenance, every 7 days, not on battery. `defrag.exe` is never replaced. The shared `defrag.com` of VolFormat reads the `Optimize...` values in `HKLM\SOFTWARE\VolFormat\Checkers\ReiserFS` (`volformat/volopt.h`). `defrag X:` will work with ReiserFS disks once the next version of VolFormat is installed, which brings a shared `defrag.com`. VolFormat 1.1 does not contain it, and Windows alone refuses the volume. Tried on Windows Server 2022, except TRIM and the automatic start.

## Tests

Run `python -I tests/test_outils.py outils/windows/out WORK_FOLDER [REISERFS_IMAGE]`. They format 40 MiB, 200 MiB and 5 GiB images, check refused targets and, given a real image, simulate unplugging during a write, destroy the tree root and check that `--rebuild-tree` recovers every file unchanged.

## Original defects fixed

Three are fixed: undo block list offsets counted in bytes instead of elements and position truncated to 8 bits; inverted undo file check; 32-bit mask when looking for the start of the tail of a file over 4 GiB.

## License

GPL v2, with the authors' clause that their credits must be kept: see `reiserfsprogs/README`.

`argon2/` is the Argon2 reference code, unmodified, by Daniel Dinu, Dmitry Khovratovich, Jean-Philippe Aumasson and Samuel Neves. Its authors offer it under CC0 1.0 or Apache 2.0; this project uses it under CC0 1.0. See `argon2/LICENSE`.
