# Installing and removing by hand

[Français](INSTALLATION.fr.md)

There is no installer. Everything is done with the commands below, in a 64-bit PowerShell window opened as administrator, in the same window from the first command to the last. For 64-bit Windows 10 version 2004 or later, and Windows 11.

**This driver is in development: do not use it on data without a copy.**

## Before

- Build the driver (`sys/src/rfsd.vcxproj`, x64) and the tools (`outils/windows/build.ps1`).
- Put these files in one folder, here `C:\rfsd`: `rfsd.sys`, `urfsd.dll`, `mkreiserfs.exe`, `reiserfsck.exe`, `rfsdopt.exe`, and `optimisation.xml` and `alerte.xml` from `outils/taches`.
- The driver is not signed by Microsoft. Windows only loads it with a test signature and test mode on, which needs Secure Boot off. This lowers the protection of the whole PC: do it on a test machine only.

## Install

1. Copy the files:

```powershell
$ErrorActionPreference = 'Stop'
$source = 'C:\rfsd'
$tools = "$env:ProgramFiles\rfsd"
$system = "$env:windir\System32"
$null = New-Item -ItemType Directory -Force $tools
Copy-Item "$source\mkreiserfs.exe", "$source\reiserfsck.exe", "$source\rfsdopt.exe" $tools -Force
Copy-Item "$source\urfsd.dll" $system -Force
Copy-Item "$source\rfsd.sys" "$system\drivers" -Force
```

2. Register the driver, with reading and writing, and start it. The last command mounts the ReiserFS disks that are already connected; if `$LASTEXITCODE` is not 0 afterwards, one of them was in use: restart the PC:

```powershell
$null = New-Item HKLM:\SOFTWARE\rfsd -Force
Set-ItemProperty HKLM:\SOFTWARE\rfsd Dossier $tools
$log = 'HKLM:\SYSTEM\CurrentControlSet\Services\EventLog\System\rfsd'
$null = New-Item $log -Force
Set-ItemProperty $log EventMessageFile '%SystemRoot%\System32\IoLogMsg.dll' -Type ExpandString
Set-ItemProperty $log TypesSupported 7 -Type DWord
sc.exe create rfsd type= filesys start= system error= normal group= "File System" binPath= \SystemRoot\System32\drivers\rfsd.sys DisplayName= "ReiserFS for Windows"
$settings = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters'
$null = New-Item $settings -Force
Set-ItemProperty $settings WritingSupport 1 -Type DWord
sc.exe start rfsd
& "$tools\rfsdopt.exe" /MOUNT
```

3. Automatic optimization, and the alert of Windows for a damaged disk that is already connected when you sign in:

```powershell
schtasks.exe /Create /F /TN "ReiserFS for Windows\Optimize" /XML "$source\optimisation.xml"
schtasks.exe /Create /F /TN "ReiserFS for Windows\Damage alert" /XML "$source\alerte.xml"
```

4. For `chkdsk`, `defrag` and the formatting window. This only takes effect once [VolFormat](https://github.com/Alfly-Alyx/VolFormat) is installed, before or after; it has its own installer:

```powershell
$key = 'HKLM:\SOFTWARE\VolFormat\Checkers\ReiserFS'
$null = New-Item $key -Force
Set-ItemProperty $key Library "$system\urfsd.dll"
Set-ItemProperty $key Signatures '65588:5265497345724673+1080!53EF+0!58465342+1024!482B+1024!4858 65588:526549734572324673+1080!53EF+0!58465342+1024!482B+1024!4858 65588:526549734572334673+1080!53EF+0!58465342+1024!482B+1024!4858'
Set-ItemProperty $key OptimizeProgram "$tools\rfsdopt.exe"
Set-ItemProperty $key OptimizeArguments '%1 /O'
Set-ItemProperty $key OptimizeAnalyze '%1 /A'
Set-ItemProperty $key OptimizeDefrag '%1 /D'
Set-ItemProperty $key OptimizeTrim '%1 /L'
$key = 'HKLM:\SOFTWARE\VolFormat\FileSystems\ReiserFS'
$null = New-Item $key -Force
Set-ItemProperty $key Library "$system\urfsd.dll"
Set-ItemProperty $key BlockSizes '4096'
Set-ItemProperty $key LabelMax 16 -Type DWord
Set-ItemProperty $key Description 'For Linux systems that still use ReiserFS (version 3). Recent Linux kernels no longer read it. Windows needs ReiserFS for Windows. Up to 16 characters for the name.'
Set-ItemProperty $key Description-fr "Pour les syst$([char]232)mes Linux qui utilisent encore ReiserFS (version 3). Les noyaux Linux r$([char]233)cents ne le lisent plus. Windows a besoin de ReiserFS for Windows. Nom de 16 caract$([char]232)res au plus."
```

5. "Unlock with ReiserFS" on the right-click menu, for LUKS disks. On This PC, the entry is only added for the account that runs the command:

```powershell
$text = 'Unlock with ReiserFS'
$unlock = "`"$system\rundll32.exe`" `"$system\urfsd.dll`",Unlock"
foreach ($place in @('HKLM:\SOFTWARE\Classes\Drive\shell\ReiserFS.Unlock', "$unlock %1"), @('HKCU:\Software\Classes\CLSID\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\shell\ReiserFS.Unlock', $unlock)) {
    $null = New-Item "$($place[0])\command" -Force
    Set-ItemProperty $place[0] MUIVerb $text
    Set-ItemProperty $place[0] HasLUAShield ''
    Set-ItemProperty "$($place[0])\command" '(default)' $place[1]
}
```

## Update

Windows cannot replace a file system driver that is running. Turn it off, then restart:

```powershell
sc.exe config rfsd start= disabled
```

Then do step 1 again with the new files, turn it back on, and restart:

```powershell
sc.exe config rfsd start= system
```

The other settings stay as they are.

## Remove

1. Remove the driver, the tasks and the registry keys. VolFormat and the keys of other drivers stay:

```powershell
schtasks.exe /Delete /F /TN "ReiserFS for Windows\Optimize"
schtasks.exe /Delete /F /TN "ReiserFS for Windows\Damage alert"
sc.exe delete rfsd
$keys = 'HKLM:\SOFTWARE\rfsd', 'HKLM:\SYSTEM\CurrentControlSet\Services\EventLog\System\rfsd', 'HKLM:\SOFTWARE\VolFormat\Checkers\ReiserFS', 'HKLM:\SOFTWARE\VolFormat\FileSystems\ReiserFS', 'HKLM:\SOFTWARE\Classes\Drive\shell\ReiserFS.Unlock', 'HKCU:\Software\Classes\CLSID\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\shell\ReiserFS.Unlock'
$keys | Where-Object { Test-Path $_ } | Remove-Item -Recurse
```

2. **Restart the PC.** Windows does not unload a file system driver before that.

3. Delete the files:

```powershell
Remove-Item "$env:ProgramFiles\rfsd" -Recurse
Remove-Item "$env:windir\System32\urfsd.dll"
Remove-Item "$env:windir\System32\drivers\rfsd.sys"
```

The disks keep their data.

## What this does not do

- Nothing is listed in the installed apps of Windows, so nothing can be removed from there.
- Nothing checks the version of Windows, the files or their origin.
- VolFormat is neither downloaded nor updated.
- On This PC, the menu entry is missing for the other accounts: each one has to run step 5. The entry on the disks is there for everyone.
- After removing the driver, restart before installing it again: until then Windows still plans to delete the service.
