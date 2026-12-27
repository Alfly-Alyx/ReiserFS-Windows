# Installe les outils ReiserFS : programmes, module de chkdsk et format, menu du clic droit.
# Ne touche pas au driver. A lancer en administrateur. -Desinstaller retire tout.
param([string]$Source = (Join-Path $PSScriptRoot 'out'), [switch]$Desinstaller)
#Requires -RunAsAdministrator
$ErrorActionPreference = 'Stop'
$dossier = Join-Path $env:ProgramFiles 'rfsd'
$module = Join-Path $env:SystemRoot 'System32\urfsd.dll'
$cle = 'HKLM:\SOFTWARE\rfsd'
$menu = 'HKLM:\SOFTWARE\Classes\Drive\shell\rfsd.formater'
$programmes = 'mkreiserfs.exe', 'reiserfsck.exe', 'formater.exe'

if ($Desinstaller) {
    foreach ($c in $menu, $cle) { if (Test-Path $c) { Remove-Item $c -Recurse } }
    foreach ($f in @($module) + @($programmes | ForEach-Object { Join-Path $dossier $_ })) { if (Test-Path $f) { Remove-Item $f } }
    if ((Test-Path $dossier) -and -not (Get-ChildItem $dossier)) { Remove-Item $dossier }
    return 'Outils ReiserFS retires.'
}
foreach ($f in $programmes + 'urfsd.dll') { if (-not (Test-Path "$Source\$f")) { throw "Fichier absent : $Source\$f" } }
New-Item -ItemType Directory -Force $dossier | Out-Null
foreach ($f in $programmes) { Copy-Item "$Source\$f" $dossier -Force }
Copy-Item "$Source\urfsd.dll" $module -Force

# urfsd.dll cherche les programmes dans ce dossier.
New-Item $cle -Force | Out-Null
Set-ItemProperty $cle Dossier $dossier
# Un autre systeme de fichiers s'ajoute avec une cle de plus a cote de ReiserFS.
$fs = "$cle\Formatage\ReiserFS"
New-Item $fs -Force | Out-Null
Set-ItemProperty $fs Titre 'ReiserFS 3.6'
Set-ItemProperty $fs Commande "`"$dossier\mkreiserfs.exe`" -f -f %N %V"
Set-ItemProperty $fs OptionNom '-l "%L"'
Set-ItemProperty $fs NomMax 16 -Type DWord

$francais = (Get-UICulture).TwoLetterISOLanguageName -eq 'fr'
New-Item "$menu\command" -Force | Out-Null
Set-ItemProperty $menu MUIVerb $(if ($francais) { 'Formater en ReiserFS ou autre...' } else { 'Format as ReiserFS or other...' })
Set-ItemProperty $menu HasLUAShield ''
Set-ItemProperty "$menu\command" '(default)' "`"$dossier\formater.exe`" `"%1`""
'Outils ReiserFS installes.'
