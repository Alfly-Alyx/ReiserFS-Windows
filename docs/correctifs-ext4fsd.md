# Useful Ext4Fsd fixes

[Français](correctifs-ext4fsd.fr.md)

Recorded on 27 December 2026, read-only. Bo Brantén has no public repository for rfsd; [Ext4Fsd](https://github.com/bobranten/Ext4Fsd) has the same origin and sometimes the same defects. Nothing was copied: only what applies is rewritten for rfsd. Ext4Fsd license: GPL v2, according to its README.

| PR | Author | Subject | For rfsd |
|---|---|---|---|
| [114](https://github.com/bobranten/Ext4Fsd/pull/114), open | Alfly-Alyx | Blue screen when a mount fails | **To take.** rfsd left the volume cache behind, and could report a successful mount when memory ran out. Rewritten in `fix/montage-echoue`, builds; not triggered in Windows yet |
| [93](https://github.com/bobranten/Ext4Fsd/pull/93), merged | HorusGod007 | Hang when a USB disk is removed | rfsd has the same unlimited wait. **Not taken as is**: after 30 seconds the code cancels the request, then waits without limit again, and `Ext2ReadWriteBlocks` returns while the disk may still write to memory. Our own tests cover unplugging |
| [89](https://github.com/bobranten/Ext4Fsd/pull/89), merged | DymOK93 | Advanced file header cleared after it was set up | Not relevant: rfsd uses the simple header |
| [62](https://github.com/bobranten/Ext4Fsd/pull/62), merged | Vince1171, from ReactOS | Read never completed on a locked volume | Not relevant: rfsd does not have this code |
| [59](https://github.com/bobranten/Ext4Fsd/pull/59), merged | Vince1171, from ReactOS | `=` instead of `==` | Not relevant: rfsd does not have these settings |
| [101](https://github.com/bobranten/Ext4Fsd/pull/101), open | Avalonia-0 | Empty folder reported as missing | Not relevant: rfsd already shows `.` and `..` |
| [43](https://github.com/bobranten/Ext4Fsd/pull/43), merged | Olof-Lagerkvist | Building with recent tools | Not relevant: rfsd already builds |
| [102](https://github.com/bobranten/Ext4Fsd/pull/102), [103](https://github.com/bobranten/Ext4Fsd/pull/103), [110](https://github.com/bobranten/Ext4Fsd/pull/110), open | Obsidian-Jackal, PULLUP114514 | Ext2Mgr program and its service | Not relevant: rfsd does not have these programs |
| [115 to 120](https://github.com/bobranten/Ext4Fsd/pulls), open | Alfly-Alyx | Letters, formatting, VolFormat, unplugging, repair | rfsd already has its own equivalent |

PRs 38, 60 and 61 only change layout or building.
