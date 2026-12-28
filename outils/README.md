# ReiserFS tools for Windows

[Français](README.fr.md)

Port of `mkreiserfs` (formatting) and `reiserfsck` (check and repair) from reiserfsprogs 3.6.27.

- `reiserfsprogs/`: original sources. The first commit imports them unchanged; later commits show every adaptation.
- `windows/`: compatibility layer and build script.

**Not yet tried on a real disk.** Tests cover image files, and virtual disks on Windows Server 2022. The code for volumes (`X:`, run as administrator) is written: a volume is opened for writing only once locked, nothing is written if it is in use, and whole disks and the Windows volume are refused.

Build with `pwsh outils/windows/build.ps1`. `mkreiserfs` erases the target. `--check` replays the journal in memory and never writes, unlike the original version. Run `--rebuild-tree` on a copy, or with `-R file` so that it can be undone.

## `chkdsk` and `format`

**`chkdsk X:` does not work on a ReiserFS volume.** Seen on Windows Server 2022: `chkdsk` does not ask the driver for its name, sees "RAW" and does not call `urfsd.dll`, whatever the partition type. Until VolFormat brings its shared module, use `reiserfsck --check X:`, which writes nothing, and `reiserfsck --fix-fixable X:` for simple errors. `urfsd.dll` does the same with its `ChkdskEx` function, which follows the interface of that module (`volformat/volchk.h`, published by VolFormat but not declared final yet). With `chkdsk /x`, a volume in use is dismounted before the repair. Tried on Windows Server 2022 through a test build of the module: `chkdsk` reports an error and `chkdsk /F /X` repairs it. It first checks, read-only, that the volume is ReiserFS and does not carry the signature of another file system; if not, it returns without writing anything. `--rebuild-tree` stays a manual command.

`format X: /fs:rfsd /q` does load `urfsd.dll`, from `System32`, and runs `mkreiserfs`. This interface is not documented by Microsoft; it was read from Windows 10 (19045) and Windows 11 (26100).

## Formatting with VolFormat

[VolFormat](https://github.com/Alfly-Alyx/VolFormat) is the formatting window. `urfsd.dll` adds ReiserFS to it with the function `FormatVolume`; `volformat/` holds the files copied from its SDK (MIT license). It only needs the registry key below, whether VolFormat is already installed or not. The volume must be at least 33 MiB, because the journal takes 32. Without the quick option the whole volume is filled with zeros first. The super block is written last, so an interrupted format does not look like a valid volume. The two programs are looked up in the folder named by the value `Dossier` of `HKLM\SOFTWARE\rfsd`, else next to `urfsd.dll`.

| `HKLM\SOFTWARE\VolFormat\FileSystems\ReiserFS` | |
|---|---|
| `Library` (REG_SZ) | `C:\Windows\System32\urfsd.dll` |
| `BlockSizes` (REG_SZ) | `4096` |
| `LabelMax` (REG_DWORD) | `16` |

For `chkdsk`, the installer also writes `Library` and `Signatures` in `HKLM\SOFTWARE\VolFormat\Checkers\ReiserFS`. It does so even without VolFormat, which may be installed later. It never installs or changes `uraw.dll`.

## Writing

The installer turns writing on: `WritingSupport` = 1 in `HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters`. Nothing else is needed. To turn it off, run this as administrator, then restart:

```
reg add HKLM\SYSTEM\CurrentControlSet\Services\rfsd\Parameters /v WritingSupport /t REG_DWORD /d 0 /f
```

An update keeps a value that is already there. The driver alone, without this installer, stays read-only. So do some volumes: marked as damaged by `reiserfsck`, format 3.5, names not sorted by `r5`, unsupported journal, write-protected disk.

When the driver has just started, the installer runs `rfsdopt /MOUNT`: a ReiserFS volume that was already connected, and that Windows had opened as "RAW", is dismounted so that the driver takes it. A volume in use at that time needs a restart. This command has not been tried on Windows yet.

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

Only one optimization runs per disk: the program holds `Global\VolFormatOptimize-Disk<n>`, the same name as VolFormat. The installer adds the task `ReiserFS for Windows\Optimize` (`installation/optimisation.xml`), with the same settings as the `ScheduledDefrag` task of Windows: automatic maintenance, every 7 days, not on battery. It never replaces `defrag.exe`. For the shared `defrag.com` of VolFormat, it writes the `Optimize...` values in `HKLM\SOFTWARE\VolFormat\Checkers\ReiserFS` (`volformat/volopt.h`, a draft that is not declared final yet). Tried on Windows Server 2022, except TRIM and the automatic start.

## Tests

Run `python -I tests/test_outils.py outils/windows/out WORK_FOLDER [REISERFS_IMAGE]`. They format 40 MiB, 200 MiB and 5 GiB images, check refused targets and, given a real image, simulate unplugging during a write, destroy the tree root and check that `--rebuild-tree` recovers every file unchanged.

## Original defects fixed

Three are fixed: undo block list offsets counted in bytes instead of elements and position truncated to 8 bits; inverted undo file check; 32-bit mask when looking for the start of the tail of a file over 4 GiB.

## License

GPL v2, with the authors' clause that their credits must be kept: see `reiserfsprogs/README`.

`argon2/` is the Argon2 reference code, unmodified, by Daniel Dinu, Dmitry Khovratovich, Jean-Philippe Aumasson and Samuel Neves. Its authors offer it under CC0 1.0 or Apache 2.0; this project uses it under CC0 1.0. See `argon2/LICENSE`.
