# Compile et lance les tests de lecture en mode utilisateur, sans charger de pilote.
# Usage : pwsh tests/run-tests.ps1 [-Out dossier] [-Image image_reiserfs [-Fsck reiserfsck.exe] [-Vide image_vide_de_256_Mo] [-Format mkreiserfs.exe]]
param([string]$Out = (Join-Path $PSScriptRoot 'out'), [string]$Image, [string]$Fsck, [string]$Vide, [string]$Format)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$msvc = (Get-ChildItem "$vs\VC\Tools\MSVC" -Directory | Sort-Object Name | Select-Object -Last 1).FullName
$kit = "${env:ProgramFiles(x86)}\Windows Kits\10"
$ver = (Get-ChildItem "$kit\Include\*\km\ntifs.h" | ForEach-Object { $_.Directory.Parent.Name } | Sort-Object | Select-Object -Last 1)
$cl = "$msvc\bin\Hostx64\x64\cl.exe"
New-Item -ItemType Directory -Force $Out | Out-Null

python -I "$PSScriptRoot\make_image.py" $Out
if ($LASTEXITCODE) { throw 'Image non creee' }

$common = '/nologo', '/c', '/W3', '/wd4996', '/Zi', "/Fd$Out\test.pdb"
$kernel = '/DRFSD_JOURNAL_WRITE=1', '/DRFSD_FEW_BLOCKS=FewBlocks', '/FIseuil.h', "/I$PSScriptRoot", '/GS-', '/Gy', '/D_AMD64_', '/DAMD64', '/D_WIN64', '/D_NTSYSTEM_', '/D_WIN32_WINNT=0x0A00', '/DNTDDI_VERSION=0x0A000000',
    "/I$root\sys\inc", "/I$kit\Include\$ver\km", "/I$kit\Include\$ver\shared", "/I$kit\Include\$ver\km\crt", "/I$msvc\include"
$user = "/I$msvc\include", "/I$kit\Include\$ver\ucrt", "/I$kit\Include\$ver\um", "/I$kit\Include\$ver\shared"
$log = & $cl @common @kernel "/Fo$Out\" "$PSScriptRoot\kstubs.c" "$root\sys\src\rfsd.c" "$root\sys\src\rfsdblock.c" "$root\sys\src\read.c" "$root\sys\src\create.c" "$root\sys\src\memory.c" "$root\sys\src\misc.c" "$root\sys\src\journal.c" "$root\sys\src\transact.c" "$root\sys\src\tree.c" "$root\sys\src\object.c" "$root\sys\src\link.c" "$root\sys\src\optimize.c" "$root\sys\src\resize.c" 2>&1
if ($LASTEXITCODE) { $log; throw 'Compilation du pilote impossible' }
$log = & $cl @common @user '/D_CRT_SECURE_NO_WARNINGS' "/Fo$Out\" "$PSScriptRoot\host.c" 2>&1
if ($LASTEXITCODE) { $log; throw 'Compilation du programme de test impossible' }
# Les fonctions de read.c hors du test citent d'autres services du noyau : leurs symboles restent absents.
$log = & "$msvc\bin\Hostx64\x64\link.exe" /nologo /debug /subsystem:console /FORCE:UNRESOLVED /OPT:REF "/out:$Out\lecture.exe" `
    "$Out\host.obj" "$Out\kstubs.obj" "$Out\rfsd.obj" "$Out\rfsdblock.obj" "$Out\read.obj" "$Out\create.obj" "$Out\memory.obj" "$Out\misc.obj" "$Out\journal.obj" "$Out\transact.obj" "$Out\tree.obj" "$Out\object.obj" "$Out\link.obj" "$Out\optimize.obj" "$Out\resize.obj" `
    "/LIBPATH:$msvc\lib\x64" "/LIBPATH:$kit\Lib\$ver\ucrt\x64" "/LIBPATH:$kit\Lib\$ver\um\x64" kernel32.lib ntdll.lib 2>&1
if (-not (Test-Path "$Out\lecture.exe")) { $log; throw 'Edition de liens impossible' }

$failed = @()
foreach ($group in 'base', 'decalage', 'creux', 'abime') {
    "[$group]"
    & "$Out\lecture.exe" $Out $group
    if ($LASTEXITCODE) { $failed += $group }
}
if ($Image) {
    '[image]'
    python -I "$PSScriptRoot\lire_image.py" $Image "$Out\attendu" | Select-Object -Last 1
    & "$Out\lecture.exe" -image $Image "$Out\attendu"
    if ($LASTEXITCODE) { $failed += 'image' }
    '[coupures]'
    Push-Location $Out
    & "$Out\lecture.exe" -coupures $Image "$Out\attendu" $Fsck
    if ($LASTEXITCODE) { $failed += 'coupures' }
    '[arbre]'
    & "$Out\lecture.exe" -arbre $Image "$Out\attendu" $Fsck
    if ($LASTEXITCODE) { $failed += 'arbre' }
    '[arbre, operations groupees]'
    $env:RFSD_GROUPE = 1
    foreach ($n in 0..2) {
        & "$Out\lecture.exe" -arbre $Image "$Out\attendu" $Fsck $n
        if ($LASTEXITCODE) { $failed += "arbre groupe $n" }
    }
    '[arbre, validations sans attendre le disque]'
    $env:RFSD_GROUPE = 2
    foreach ($n in 0..2) {
        & "$Out\lecture.exe" -arbre $Image "$Out\attendu" $Fsck $n
        if ($LASTEXITCODE) { $failed += "arbre sans attendre $n" }
    }
    Remove-Item env:RFSD_GROUPE
    '[taille du volume]'
    & "$Out\lecture.exe" -taille $Image "$Out\attendu" $Fsck
    if ($LASTEXITCODE) { $failed += 'taille' }
    $env:RFSD_TAILLE = 1
    foreach ($n in 0..2) {
        $env:RFSD_GROUPE = $n; if ($n -eq 0) { Remove-Item env:RFSD_GROUPE }
        & "$Out\lecture.exe" -arbre $Image "$Out\attendu" $Fsck (10 + $n)
        if ($LASTEXITCODE) { $failed += "taille pendant les operations $n" }
        if ($Vide) {
            & "$Out\lecture.exe" -refus $Vide $Fsck
            if ($LASTEXITCODE) { $failed += "taille et refus $n" }
        }
    }
    Remove-Item env:RFSD_TAILLE, env:RFSD_GROUPE
    if ($Vide) {
        '[fichiers changes pendant leur deplacement]'
        foreach ($n in 0..2) {
            $env:RFSD_GROUPE = $n; if ($n -eq 0) { Remove-Item env:RFSD_GROUPE }
            & "$Out\lecture.exe" -deplace $Vide $Fsck
            if ($LASTEXITCODE) { $failed += "deplacements $n" }
        }
        Remove-Item env:RFSD_GROUPE
        '[nombreux]'
        & "$Out\lecture.exe" -nombreux $Vide $Fsck
        if ($LASTEXITCODE) { $failed += 'nombreux' }
        '[nombreux, operations groupees]'
        $env:RFSD_GROUPE = 1
        & "$Out\lecture.exe" -nombreux $Vide $Fsck
        if ($LASTEXITCODE) { $failed += 'nombreux groupes' }
        '[refus, puis coupure]'
        foreach ($n in 0..2) {
            $env:RFSD_GROUPE = $n
            & "$Out\lecture.exe" -refus $Vide $Fsck
            if ($LASTEXITCODE) { $failed += "refus $n" }
        }
        Remove-Item env:RFSD_GROUPE
    }
    if ($Format) {
        '[zones]'
        $f = [IO.File]::Create("$Out\zones.img"); $f.SetLength(256MB); $f.Dispose()
        9000..9016 + 20000..20015 | Set-Content "$Out\zones.txt" -Encoding ascii
        & $Format -f -f -q -B "$Out\zones.txt" "$Out\zones.img" | Out-Null
        if ($LASTEXITCODE) { $failed += 'zones : formatage' }
        & "$Out\lecture.exe" -zones "$Out\zones.img" $Fsck
        if ($LASTEXITCODE) { $failed += 'zones' }
    }
    Pop-Location
}
'[journal]'
& "$Out\lecture.exe" "$Out\journal" journal
if ($LASTEXITCODE) { $failed += 'journal' }
'[noms]'
& "$Out\lecture.exe" -noms "$Out\noms"
if ($LASTEXITCODE) { $failed += 'noms' }
'[hasard]'
& "$Out\lecture.exe" -hasard $Out
if ($LASTEXITCODE) { $failed += 'hasard' }
if ($failed) { "ECHEC : $($failed -join ', ')"; exit 1 }
'Tous les tests passent.'
