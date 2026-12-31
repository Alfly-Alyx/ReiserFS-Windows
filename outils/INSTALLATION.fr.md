# Installer et désinstaller à la main

[English](INSTALLATION.md)

Il n'y a pas d'installateur. Tout se fait avec les commandes ci-dessous, dans une fenêtre PowerShell 64 bits ouverte en administrateur, la même de la première commande à la dernière. Pour Windows 10 version 2004 ou plus récent, et Windows 11, en 64 bits.

**Ce pilote est en développement : ne pas l'utiliser sur des données sans copie.**

## Avant

- Compiler le pilote (`sys/src/rfsd.vcxproj`, x64) et les outils (`outils/windows/build.ps1`).
- Mettre ces fichiers dans un même dossier, ici `C:\rfsd` : `rfsd.sys`, `urfsd.dll`, `mkreiserfs.exe`, `reiserfsck.exe`, `rfsdopt.exe`, ainsi que `optimisation.xml` et `alerte.xml`, pris dans `outils/taches`.
- Le pilote n'est pas signé par Microsoft. Windows ne le charge qu'avec une signature de test et le mode test actif, ce qui demande de couper Secure Boot. Cela baisse la protection de tout le PC : ne le faire que sur une machine d'essai.

## Installer

1. Copier les fichiers :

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

2. Inscrire le pilote, en lecture et en écriture, et le démarrer. La dernière commande monte les disques ReiserFS déjà branchés ; si `$LASTEXITCODE` n'est pas 0 ensuite, l'un d'eux était utilisé : redémarrer le PC :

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

3. L'optimisation automatique, et l'alerte de Windows pour un disque abîmé déjà branché à l'ouverture de session :

```powershell
schtasks.exe /Create /F /TN "ReiserFS for Windows\Optimize" /XML "$source\optimisation.xml"
schtasks.exe /Create /F /TN "ReiserFS for Windows\Damage alert" /XML "$source\alerte.xml"
```

4. Pour `chkdsk`, `defrag` et la fenêtre de formatage. Cela n'a d'effet qu'une fois [VolFormat](https://github.com/Alfly-Alyx/VolFormat) installé, avant ou après ; il a son propre installateur :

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

5. « Déverrouiller avec ReiserFS » dans le menu du clic droit, pour les disques LUKS. Sur Ce PC, l'entrée n'est ajoutée que pour le compte qui lance la commande :

```powershell
$text = "D$([char]233)verrouiller avec ReiserFS"
$unlock = "`"$system\rundll32.exe`" `"$system\urfsd.dll`",Unlock"
foreach ($place in @('HKLM:\SOFTWARE\Classes\Drive\shell\ReiserFS.Unlock', "$unlock %1"), @('HKCU:\Software\Classes\CLSID\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\shell\ReiserFS.Unlock', $unlock)) {
    $null = New-Item "$($place[0])\command" -Force
    Set-ItemProperty $place[0] MUIVerb $text
    Set-ItemProperty $place[0] HasLUAShield ''
    Set-ItemProperty "$($place[0])\command" '(default)' $place[1]
}
```

## Mettre à jour

Windows ne peut pas remplacer un pilote de système de fichiers qui tourne. L'éteindre, puis redémarrer :

```powershell
sc.exe config rfsd start= disabled
```

Refaire ensuite l'étape 1 avec les nouveaux fichiers, le rallumer, et redémarrer :

```powershell
sc.exe config rfsd start= system
```

Les autres réglages restent en place.

## Désinstaller

1. Retirer le pilote, les tâches et les clés du registre. VolFormat et les clés des autres pilotes restent :

```powershell
schtasks.exe /Delete /F /TN "ReiserFS for Windows\Optimize"
schtasks.exe /Delete /F /TN "ReiserFS for Windows\Damage alert"
sc.exe delete rfsd
$keys = 'HKLM:\SOFTWARE\rfsd', 'HKLM:\SYSTEM\CurrentControlSet\Services\EventLog\System\rfsd', 'HKLM:\SOFTWARE\VolFormat\Checkers\ReiserFS', 'HKLM:\SOFTWARE\VolFormat\FileSystems\ReiserFS', 'HKLM:\SOFTWARE\Classes\Drive\shell\ReiserFS.Unlock', 'HKCU:\Software\Classes\CLSID\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\shell\ReiserFS.Unlock'
$keys | Where-Object { Test-Path $_ } | Remove-Item -Recurse
```

2. **Redémarrer le PC.** Windows ne décharge pas un pilote de système de fichiers avant cela.

3. Effacer les fichiers :

```powershell
Remove-Item "$env:ProgramFiles\rfsd" -Recurse
Remove-Item "$env:windir\System32\urfsd.dll"
Remove-Item "$env:windir\System32\drivers\rfsd.sys"
```

Les disques gardent leurs données.

## Ce que cela ne fait pas

- Rien n'apparaît dans les applications installées de Windows : on ne peut donc rien retirer de là.
- Rien ne contrôle la version de Windows, ni les fichiers, ni leur origine.
- VolFormat n'est ni téléchargé ni mis à jour.
- Sur Ce PC, l'entrée du menu manque aux autres comptes : chacun doit lancer l'étape 5. L'entrée sur les disques est là pour tous.
- Après une désinstallation, redémarrer avant d'installer de nouveau : d'ici là, Windows prévoit encore d'effacer le service.
