# Remaining bugs and known limits

State of the 0.28 test version. To be read before installing. The details are in the [guide of the tools](https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/integration/0.28/outils/README.md).

## Remaining bugs

- `reiserfsck --check` could wrongly announce damage if a file that BitLocker itself put in `System Volume Information` held one of the places BitLocker reserves. Found by reading the code, never seen in a test.

## Not tried yet

- Windows 10 and Windows 11, a real disk, a real USB stick, a restart, sleep and hibernation. Everything was tried on Windows Server 2022, partly on 2025, with virtual disks.
- An update from an older version, and the restarts it needs.

## Installation

- There is no installer: the driver is installed, updated and removed [by hand](https://github.com/Alfly-Alyx/ReiserFS-Windows/blob/integration/0.28/outils/INSTALLATION.md), as administrator. Nothing is listed in the installed apps, and VolFormat is installed separately.
- The driver is not signed by Microsoft: it needs test mode, with Secure Boot off.
- On This PC, "Unlock with ReiserFS" is only added for the account that ran the command.

## Damaged disks

- A damaged place is only seen when the driver meets it. The driver then marks the disk, and Windows offers the repair, now and each time the disk is plugged in. A volume that cannot be written is not marked: it is only reported again when the place is met again.
- When Windows shows its message for a disk in use, a folder of this disk that is open in Explorer is closed.
- No message on Windows Server, for a volume that cannot be mounted, for a volume opened from LUKS, or at logon if the task `Damage alert` was removed.
- The message itself has not been seen yet with ReiserFS on Windows 10 and 11.

## Volumes that stay read-only

- Format 3.5, names not sorted by `r5`, an unsupported or unreadable journal, a volume marked as damaged.
- A volume larger than its partition.
- A volume where the places reserved by BitLocker are not marked as used, until `chkdsk X: /F`.
- Reiser4 is not read at all.

## Writing

- The driver never saves data that the disk has not received. On a disk inside the computer, the last files written before a power cut can be missing, shorter or end with zeros, as with NTFS. The volume stays consistent.
- File contents are not in the journal: an interrupted overwrite can mix old and new contents.
- A very large write or deletion that is interrupted leaves a correct volume, but a file shorter than expected.
- The end of small files takes a whole block, which uses more space than under Linux.
- Linux extended attributes are not deleted with their file. Their space stays used; a new file does not take them over.
- On a USB disk, a file is on the disk once it is closed, and a deletion or a new name at once. Deleting is therefore much slower than on an internal disk, as with NTFS and FAT32.
- On a USB disk, creating many small files is slower than with FAT32 and NTFS. In the last measurement, 62 per second against 89 with FAT32 and 122 with NTFS; deleting them, 108 against 112 and 209. The driver waits for the disk between the copy in the journal and the block that validates it. This wait is kept on purpose: without it, a power cut could leave a damaged volume, because the ReiserFS journal has no checksum that would reveal an incomplete copy. FAT32 has no journal and never waits.
- Inside VeraCrypt, or on a disk that Windows calls internal, the files of the last seconds can be lost if the disk is unplugged. This was seen with VeraCrypt, with ReiserFS and with NTFS alike.
- On an internal disk, creating and deleting many small files is not slower than with NTFS. In the last measurement, 2,144 created per second against 1,120 with NTFS and 446 with FAT32. All these speeds come from virtual disks under Windows Server 2022; a real disk will give others.
- When the disk refuses to write the journal, or on an internal disk the contents of small files, the volume becomes read-only until it is mounted again, and the last names, sizes and deletions are lost. Windows says so.
- The message "Delayed Write Failed" may not name the file that was lost. The name is in the System log, event 50. Seen under Windows Server 2022.
- When a disk refuses to write, every loss is announced, but not always file by file: when only the names could not be written, one event speaks for the whole volume. A file can also be announced twice, by Windows (event 141) and by the driver (event 50). This is kept on purpose: two messages are better than a silent loss.

## Windows functions

- The size of a volume is changed by `rfsdopt X: /SIZE`, not by the tools of Windows: Disk Management, `diskpart` and `Resize-Partition` refuse ReiserFS, as they refuse FAT32.
- Changing the size is refused under BitLocker, before anything is written. BitLocker keeps its own places in the partition, and what is written in added room stays unencrypted on the disk. How NTFS does it is noted, to be studied later.
- Inside VeraCrypt, LUKS or LVM, only the ReiserFS volume changes. What holds it keeps its size.
- Never shrink a ReiserFS volume on a PC without the driver: Windows accepts, and the end of the files is cut off. The driver then mounts it read-only. If nothing was created in the freed room, giving the partition its exact former size back restores everything: this was tried, and no byte had changed.
- For a change of size, removing the disk and stopping the program in the middle were tried under Windows. The loss of what the disk still had in its cache is only proved by simulation.
- Snapshots are refused by Windows for this volume.
- `chkdsk` needs VolFormat 1.1 or later. Without it, use `reiserfsck`.
- `defrag X:` will work with ReiserFS disks once the next version of VolFormat is installed, which brings a shared `defrag.com`. VolFormat 1.1 does not contain it, and Windows alone refuses the volume. Until then, optimization is done by our own task and by `rfsdopt`.
- `rfsdopt` never moves pieces of 64 MB or more.
- An update and a removal need a restart: Windows does not unload a file system driver.
- `--rebuild-tree` is never started automatically, because files can be lost. Copy the disk first.

## Encryption

- BitLocker cannot be turned off, nor turned on, on a volume that already holds ReiserFS. Both are being studied. Copy the files elsewhere, then format.
- Formatting with the functions of Windows removes BitLocker, whatever the file system. Check the padlock afterwards.
- LUKS: only a password, AES only, no key file, no whole disk without a partition, no TRIM. The volume is closed before sleep.
- LVM: only inside LUKS or around it, and only simple logical volumes on one disk.
- VeraCrypt does not let TRIM through for a container in a file.
