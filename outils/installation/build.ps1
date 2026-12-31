# Compile rfsd-setup.exe avec NSIS 3. Le driver et les outils doivent deja etre compiles.
# Usage : pwsh outils/installation/build.ps1 -Sys rfsd.sys [-Outils dossier] [-Sortie fichier] [-Nsis makensis.exe]
# -Langue 1033 ou 1036, pour les essais : anglais ou francais, quelle que soit la langue de Windows.
param(
    [Parameter(Mandatory)][string]$Sys,
    [string]$Outils = (Join-Path (Split-Path $PSScriptRoot) 'windows\out'),
    [string]$Sortie = (Join-Path $PSScriptRoot 'out\rfsd-setup.exe'),
    [string]$Nsis = "${env:ProgramFiles(x86)}\NSIS\makensis.exe",
    [int]$Langue)
$ErrorActionPreference = 'Stop'
$complet = { param($p) $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($p) }
$Sys, $Outils, $Sortie, $Nsis = $Sys, $Outils, $Sortie, $Nsis | ForEach-Object { & $complet $_ }
foreach ($f in $Nsis, $Sys, "$Outils\mkreiserfs.exe", "$Outils\reiserfsck.exe", "$Outils\rfsdopt.exe", "$Outils\urfsd.dll") {
    if (-not (Test-Path $f -PathType Leaf)) { throw "Fichier absent : $f" }
}
New-Item -ItemType Directory -Force (Split-Path $Sortie) | Out-Null
[string[]]$plus = if ($Langue) { "/DLANGUE=$Langue" }
& $Nsis /V2 /WX /INPUTCHARSET UTF8 @plus "/DSYS=$Sys" "/DOUTILS=$Outils" "/DSORTIE=$Sortie" "$PSScriptRoot\rfsd.nsi"
if ($LASTEXITCODE) { throw 'Compilation impossible : rfsd-setup.exe' }
Get-Item $Sortie | Select-Object Name, Length
