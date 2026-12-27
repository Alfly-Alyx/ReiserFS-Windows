# rfsd in 64-bit on Windows 10 and 11

[Français](etat-des-lieux-64-bits.fr.md)

Written on 27 December 2026 about the CVS code of 1 August 2005, published on https://sourceforge.net/projects/rfsd/ and not kept here. The repository has since moved to 0.27b: see the [roadmap](feuille-de-route.md). Bo Brantén's release notes confirm point 6, fixed in 0.25.

## In short

- The 2005 code does not build as is for x64 with the current WDK.
- With four adaptations on a working copy, the driver compiles and links for x64. **It was neither loaded nor tested**: nothing proves yet that it works.
- A memory overflow visible in the code very probably explains the `BAD_POOL_HEADER` blue screens reported since 2005. It must be fixed before any test.
- Bo Brantén continued this driver after 2005. He announces 64-bit Vista support from 0.25 (2008) and a 0.27b (2024) that builds with a recent WDK. It is the recommended base. His code had not been examined here yet.
- Driver signing is the other obstacle, above all on Windows 11.

## x64 build attempt

Tools: MSVC 14.44.35207, WDK 10.0.26100.0, x64, debug mode (`DBG=1`), without `write.c`.

| Step | Result |
|---|---|
| Original code | All 25 driver files fail (and `write.c`, tried as well) |
| WDK `ntifs.h` instead of the 2003 one, `__debugbreak()` instead of `__asm { int 3 }` | 23 files out of 25 compile |
| Fixes in `dircontrol.c` and `fastio.c` | 25 out of 25 |
| `nls` character tables | Compile unchanged |
| Linking | Succeeds, no missing symbol |

Stack checking (`/GS`) was off and the resource file was not included. These adaptations are not in the repository, which holds the original code.

## To fix in the code

### Prevents building

1. `ntifs.h` is a free 2003 version that conflicts with the WDK headers. Use the WDK one.
2. `rfsdfs.h:27`: inline assembly, not accepted by MSVC for x64.
3. `dircontrol.c:364-368`: `PEXTENDED_IO_STACK_LOCATION` does not exist in the WDK. `PIO_STACK_LOCATION` fits.
4. `fastio.c:925`: reads `ImageFileName` directly from an internal Windows structure.
5. Build project: `Sources`, `nmake` and a 2003 `.vcproj` must be replaced by an MSBuild/WDK project.

### Prevents testing

6. **Memory overflow when reading a file**, `rfsd.c:682-684`. Memory is reserved for `i_size / BlockSize + 3` elements, then cleared over `sd_blocks + 1` elements. ReiserFS counts `sd_blocks` in units of 512 bytes: with 4 KB blocks, about eight times too many elements are cleared. This matches the crashes when opening a file in tickets 1, 3, 5 and 6 and in the forum. Concluded from reading the code; the crash was not reproduced.
7. **Packed kernel structures**, `rfsdfs.h:22` to `789`: `#pragma pack(1)` also applies to the driver's internal structures. On x64, pointers, lists and locks end up misaligned (measured: `RFSD_VCB.FcbList` at 0x16C, `RFSD_FCB.FileLockAnchor` at 0x14C, `RFSD_MCB.Parent` at 0x0C, `RFSD_IRP_CONTEXT.FileObject` at 0x26). Packing must be limited to the on-disk structures.

### Needed for a reliable driver

8. Non-paged memory allocated with `ExAllocatePool(NonPagedPool, ...)`, therefore executable. Move to `ExAllocatePool2` or `NonPagedPoolNx`, notably for memory integrity (HVCI).
9. Partition size read with `IOCTL_DISK_GET_PARTITION_INFO` (`memory.c:1390`), meant for MBR disks. If it fails, the code uses the disk geometry, which is less exact. Use `IOCTL_DISK_GET_PARTITION_INFO_EX` or `IOCTL_DISK_GET_LENGTH_INFO` for GPT.
10. Bugs announced as fixed by Bo Brantén in 2008, so to be looked for in this code: folders listed in several calls, missing end of file, error in `RfsdReadInode()`. 0.27 also fixes memory leaks.
11. Installation: no INF file, and the `.reg` provided does not give the path of the `.sys` (ticket 4).

Writing: absent. `write.c` comes from Ext2fsd and is not a ReiserFS implementation. Outside the scope of a 64-bit port.

## Driver signing

| Situation | Windows 10 (1607 and later) | Windows 11 24H2 and later |
|---|---|---|
| Driver signed through Microsoft (WHCP) | Accepted | Accepted |
| Old cross-signing (announced for 0.25.5-signed) | Accepted under conditions, for example a certificate issued before 29 July 2015 | Default trust removed since April 2026: audit, then blocking outside a list of exceptions |
| Test-signed driver | `testsigning` mode, Secure Boot off | `testsigning` mode, Secure Boot off |

For personal use or tests, test mode is enough, preferably in a virtual machine. To distribute the driver, it must go through Microsoft's Hardware Dev Center. According to Microsoft, an administrator can turn off the new Windows 11 policy since the July 2026 update, which lowers the security of the PC.

## Old issues

Recovered from SourceForge: 7 bugs, 3 requests and 6 forum topics, in [issues-sourceforge](issues-sourceforge). E-mail addresses are masked and duplicate comments removed.

| Ticket | Subject | Current reading |
|---|---|---|
| Bugs 1, 3, 5, 6 | Blue screens, mostly `BAD_POOL_HEADER` | Very probably point 6 |
| Bug 2 | `PAGE_FAULT_IN_NONPAGED_AREA` according to the description | Cause not established, point 6 is possible |
| Bug 4 | Incomplete installation | Confirmed, point 11 |
| Bug 7 | Crash in some folders, disk write-protected | Crash not established; read-only is intended |
| Request 1 | Installer | Point 11 |
| Request 2 | Writing | Not supported |
| Request 3 | x64 | Subject of this document |

The mailing list (2005-2014) was browsed by topic and partly read. It is not archived here: https://sourceforge.net/p/rfsd/mailman/rfsd-reiserdriver/

## Recommended next steps

1. Examine Bo Brantén's 0.27b and compare it with this code.
2. Build it for x64, then check points 6 to 9.
3. Try it in test mode in a virtual machine, on a ReiserFS image and never on a disk in use, with Driver Verifier.
4. Repeat the tests on Windows 10, then Windows 11.

ReiserFS was removed from Linux in version 6.13: an older kernel is needed to create test images. Bo Brantén also offers some on his site.

## Sources

- Bo Brantén's version: https://www.acc.umu.se/~bosse/
- Announcements 0.25 to 0.25.2: https://sourceforge.net/p/rfsd/mailman/rfsd-reiserdriver/?viewmonth=200809
- Signing rules: https://learn.microsoft.com/en-us/windows-hardware/drivers/install/kernel-mode-code-signing-policy--windows-vista-and-later-
- Windows 11 policy of April 2026: https://support.microsoft.com/en-us/windows/hardware/drivers/the-windows-driver-policy
- Removal of ReiserFS from Linux: https://phoronix.com/news/ReiserFS-Deleted-Linux-6.13
