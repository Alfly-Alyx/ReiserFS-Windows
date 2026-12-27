# Essai du pilote dans une machine Windows jetable (GitHub, ou une VM Windows 10, 11 ou Server).
# A lancer en administrateur, signature de test active, jamais sur un PC de travail.
# Windows PowerShell 5.1. ASCII seulement.
param([string]$Pilote, [switch]$SansVerifier)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot; $root = Split-Path (Split-Path $here); $t = Join-Path $env:SystemDrive 'rfsd-essai'
New-Item -ItemType Directory -Force $t | Out-Null
$script:echecs = 0; $script:reussis = 0
function Note($m) { [Console]::Out.WriteLine(('{0:HH:mm:ss} {1}' -f (Get-Date), $m)); [Console]::Out.Flush() }
function Verifie($quoi, $ok, $detail = '') {
    if ($ok) { $script:reussis++; Note "  ok     $quoi" } else { $script:echecs++; Note "  ECHEC  $quoi $detail" }
}
function Lance($exe, $a) { $ErrorActionPreference = 'Continue'; $o = & $exe @a 2>&1 | Out-String; Note "$exe $($a -join ' ') : code $LASTEXITCODE"; $o }

Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices; using System.Text;
public static class Vol {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool GetVolumeInformationW(string r, StringBuilder v, int vl, out uint s, out uint m, out uint f, StringBuilder fs, int fl);
  [StructLayout(LayoutKind.Sequential)] public struct I { public uint Length, Options; }
  [DllImport("ntdll")] static extern int NtQuerySystemInformation(int c, ref I i, int n, out int r);
  public static uint Integrite() { var i = new I(); i.Length = 8; int r; return NtQuerySystemInformation(103, ref i, 8, out r) < 0 ? 0 : i.Options; }
  public static string Systeme(string racine) { var f = new StringBuilder(261); uint s, m, fl; return GetVolumeInformationW(racine, null, 0, out s, out m, out fl, f, 261) ? f.ToString() : "erreur " + Marshal.GetLastWin32Error(); }
}
'@

if (-not ([Vol]::Integrite() -band 2)) { throw 'La signature de test est inactive : le pilote ne peut pas etre charge.' }

# --- Compiler, signer, charger ---------------------------------------------------------
if (-not $Pilote) {
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
    $o = Lance "$vs\MSBuild\Current\Bin\amd64\MSBuild.exe" @("$root\sys\src\rfsd.vcxproj", '/nologo', '/v:m', '/p:Configuration=Release', '/p:Platform=x64', '/p:SignMode=Off', "/p:OutDir=$t\pilote\", "/p:IntDir=$t\pilote\obj\")
    if ($LASTEXITCODE) { $o; throw 'Compilation impossible' }
    $Pilote = "$t\pilote\rfsd.sys"
}
python -I "$root\tests\make_image.py" "$t\images"
if ($LASTEXITCODE) { throw 'Images non creees' }
$drv = "$env:SystemRoot\System32\drivers\rfsd.sys"
Copy-Item $Pilote $drv -Force
$c = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=Essai rfsd' -CertStoreLocation Cert:\LocalMachine\My
$null = Set-AuthenticodeSignature $drv $c -HashAlgorithm SHA256
$null = Lance 'sc.exe' @('create', 'rfsd', 'type=', 'filesys', 'start=', 'demand', 'error=', 'normal', 'binPath=', '\SystemRoot\System32\drivers\rfsd.sys')
if (-not $SansVerifier) {
    $null = Lance 'verifier.exe' @('/volatile', '/adddriver', 'rfsd.sys')
    $null = Lance 'verifier.exe' @('/volatile', '/flags', '0x9ab')
}
# --- Disques ---------------------------------------------------------------------------
function Attache($image, $options) {
    $f = "$t\$([IO.Path]::GetRandomFileName()).vhd"
    python -I "$here\disque.py" $image $f @options
    if ($LASTEXITCODE) { throw 'Disque non cree' }
    $null = Mount-DiskImage $f -StorageType VHD -Access ReadWrite -NoDriveLetter:$false
    $f
}
function Partition1($f) { Get-DiskImage $f | Get-Disk | Get-Partition | Select-Object -First 1 }
function Lettre($f) {           # le pilote donne la lettre un peu apres l'arrivee du disque
    for ($i = 0; $i -lt 20; $i++) {
        $l = (Partition1 $f).DriveLetter
        if ($l -and [int]$l) { return "$l" }
        Start-Sleep -Milliseconds 500
    }
}
function Detache($f) { Dismount-DiskImage $f | Out-Null; Start-Sleep 1 }

# Ce que Windows fait tout seul, sans le pilote : la reference pour les lettres
function Cas($type, $attributs) {
    $d = Attache "$t\images\noms\reiserfs.img" @('gpt', $attributs, $type)
    Start-Sleep 5
    $p = Partition1 $d
    Note "  type $type, attributs $attributs : lettre '$(if ([int]$p.DriveLetter) { $p.DriveLetter })', cachee $($p.IsHidden), sans lettre $($p.NoDefaultDriveLetter), volume $($p.AccessPaths -join ' ')"
    Detache $d
}
Note '[temoin] sans le pilote'
foreach ($type in 'windows', 'linux') { foreach ($a in '0', '8000000000000000', '4000000000000000') { Cas $type $a } }

$o = Lance 'sc.exe' @('start', 'rfsd')
if ($LASTEXITCODE) { $o; throw 'Le pilote ne se charge pas' }
Note 'pilote charge'

Note '[temoin] avec le pilote'
foreach ($type in 'windows', 'linux') { foreach ($a in '0', '8000000000000000', '4000000000000000') { Cas $type $a } }

Note '[montage] disque MBR, partition de type Linux'
$d = Attache "$t\images\noms\reiserfs.img" @('mbr')
$l = Lettre $d
Verifie 'une lettre est donnee toute seule' $l
if (-not $l) {
    "NoAutoMount : $((Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\mountmgr).NoAutoMount)"
    Get-DiskImage $d | Get-Disk | Format-List Number, OperationalStatus, IsOffline, IsReadOnly, PartitionStyle, Size
    Get-DiskImage $d | Get-Disk | Get-Partition | Format-List PartitionNumber, Type, MbrType, Offset, Size, DriveLetter, AccessPaths, NoDefaultDriveLetter, IsHidden
    mountvol.exe
    $n = (Get-DiskImage $d | Get-Disk).Number
    "volume en direct : $([Vol]::Systeme("\\?\GLOBALROOT\Device\Harddisk$n\Partition1\"))"
    (Get-ItemProperty HKLM:\SYSTEM\MountedDevices).PSObject.Properties.Name
    fltmc.exe volumes
    throw 'Pas de lettre'
}
$r = "${l}:\"
Note "lettre $l, systeme de fichiers $([Vol]::Systeme($r))"

Note '[noms, liens et fichiers speciaux]'
$attendus = New-Object Collections.Hashtable ([StringComparer]::Ordinal)
foreach ($x in Get-Content "$t\images\noms\noms.txt") {
    $p = $x -split ' '
    $n = -join (0..($p[4].Length / 4 - 1) | ForEach-Object { [char][Convert]::ToInt32($p[4].Substring($_ * 4, 4), 16) })
    $attendus[$n + '|' + $p[0]] = @{ Nom = $n; Objet = $p[0]; Mode = [int]$p[1]; Taille = [long]$p[3] }
}
$vus = [IO.Directory]::GetFileSystemEntries($r) | ForEach-Object { $_.Substring(3) }
$manque = @($attendus.Values | Where-Object { $vus -cnotcontains $_.Nom })
Verifie "la racine montre les $($attendus.Count) noms" ($vus.Count -eq $attendus.Count -and -not $manque) "$($vus.Count) vus ; manquent : $(($manque | ForEach-Object Nom) -join ', ')"
$faux = @()
foreach ($a in $attendus.Values) {
    if (($a.Mode -shr 12) -eq 4) { continue }
    try {
        $lu = [IO.File]::ReadAllBytes($r + $a.Nom)
        if ([Convert]::ToBase64String($lu) -ne [Convert]::ToBase64String([IO.File]::ReadAllBytes("$t\images\noms\$($a.Objet).bin"))) { $faux += "$($a.Nom) : contenu" }
    } catch { $faux += "$($a.Nom) : $($_.Exception.InnerException.Message)" }
}
Verifie 'chaque fichier rend son contenu' (-not $faux) ($faux -join ' ; ')
Verifie 'un sous-dossier se lit' ([IO.File]::ReadAllText($r + 'dossier\dedans') -eq 'simple')
$ecrit = try { [IO.File]::WriteAllText($r + 'nouveau', 'x'); $true } catch { $false }
Verifie 'le volume refuse les ecritures' (-not $ecrit)

Note '[lettre] comme un disque NTFS'
$o = Lance 'mountvol.exe' @("${l}:", '/D')
Detache $d
$null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite
Start-Sleep 5
$p = (Partition1 $d).DriveLetter
Verifie 'une lettre retiree ne revient pas' (-not ($p -and [int]$p)) "$p"
$guid = (Partition1 $d).AccessPaths | Where-Object { $_ -like '\\?\Volume*' } | Select-Object -First 1
$dossier = New-Item -ItemType Directory -Force "$t\point"
$o = Lance 'mountvol.exe' @("$($dossier.FullName)", $guid)
Verifie 'montage dans un dossier NTFS' (Test-Path "$($dossier.FullName)\dossier\dedans") $o
$o = Lance 'mountvol.exe' @("$($dossier.FullName)", '/D')
$libre = 'T'
$o = Lance 'mountvol.exe' @("${libre}:", $guid)
Verifie 'une lettre choisie a la main' (Test-Path "${libre}:\dossier\dedans") $o
Detache $d
$null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite
$l = Lettre $d
Verifie 'la lettre choisie est gardee' ($l -eq $libre) "$l"
Detache $d

Note '[arrachage] fichier et dossier ouverts'
$d = Attache "$t\images\noms\reiserfs.img" @('mbr')
$l = Lettre $d
$f = [IO.File]::OpenRead("${l}:\Makefile"); $null = $f.ReadByte()
$e = [IO.Directory]::EnumerateFileSystemEntries("${l}:\").GetEnumerator(); $null = $e.MoveNext()
Detache $d
$e.Dispose(); $f.Close(); Start-Sleep 2
Verifie 'le systeme tient' $true

Note '[journal] volume arrache, a relire depuis son journal'
$d = Attache "$t\images\noms-journal\reiserfs.img" @('gpt')
$l = Lettre $d
Verifie 'disque GPT monte, relu depuis le journal' ($l -and (Test-Path "${l}:\dossier\dedans") -and [IO.File]::ReadAllText("${l}:\nom1") -eq 'trois noms') "$l"

Note '[defrag] ce que Windows repond pour ce volume'
Lance 'defrag.exe' @("${l}:", '/A', '/V')
Lance 'defrag.exe' @("${l}:", '/L', '/V')
Lance 'defrag.exe' @("${l}:", '/O', '/V')
try { Optimize-Volume -DriveLetter $l -Analyze -ErrorAction Stop } catch { "Optimize-Volume : $_" }
Detache $d

foreach ($cas in @('8000000000000000', 'sans lettre'), @('4000000000000000', 'cachee')) {
    Note "[partition GPT $($cas[1])]"
    $d = Attache "$t\images\noms\reiserfs.img" @('gpt', $cas[0])
    Start-Sleep 5
    $p = (Partition1 $d).DriveLetter
    Verifie 'aucune lettre' (-not ($p -and [int]$p)) "$p"
    Detache $d
}

Note '[automontage coupe]'
$o = Lance 'mountvol.exe' @('/N')
$d = Attache "$t\images\noms\reiserfs.img" @('mbr')
Start-Sleep 5
$p = (Partition1 $d).DriveLetter
Verifie 'aucune lettre' (-not ($p -and [int]$p)) "$p"
$o = Lance 'mountvol.exe' @('/E')
Detache $d

Note '[outils] chkdsk et format de Windows'
$outils = "$t\outils"
& "$root\outils\windows\build.ps1" -Out $outils | Out-String
Copy-Item "$outils\urfsd.dll" "$env:SystemRoot\System32\urfsd.dll"
$null = New-Item HKLM:\SOFTWARE\rfsd -Force; $null = New-ItemProperty HKLM:\SOFTWARE\rfsd Dossier -Value $outils -Force
[IO.File]::WriteAllBytes("$t\grand.img", (New-Object byte[] (64MB)))
Lance "$outils\mkreiserfs.exe" @('-f', '-f', "$t\grand.img")
$null = Register-CimIndicationEvent -Query "SELECT * FROM Win32_ModuleLoadTrace WHERE FileName LIKE '%\\u%.dll'" -SourceIdentifier modules
function Avec($exe, $a) {
    Get-Event -SourceIdentifier modules -ErrorAction SilentlyContinue | Remove-Event
    Lance $exe $a
    Start-Sleep 2
    $m = @(Get-Event -SourceIdentifier modules -ErrorAction SilentlyContinue | ForEach-Object { Split-Path $_.SourceEventArgs.NewEvent.FileName -Leaf } | Sort-Object -Unique)
    $script:modules = $m
    Note "  modules charges : $($m -join ', ')"
}
foreach ($type in 'linux', 'windows') {
    Note "[outils] partition de type $type"
    $d = Attache "$t\grand.img" @('gpt', '0', $type)
    $l = Lettre $d
    Note "lettre $l, systeme $([Vol]::Systeme("${l}:\")), Get-Volume : $((Get-Volume -DriveLetter $l).FileSystem) / $((Get-Volume -DriveLetter $l).FileSystemType)"
    Avec 'chkdsk.exe' @("${l}:")        # connu : Windows voit RAW et n'appelle pas urfsd.dll
    Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', "${l}:")
    Verifie 'reiserfsck --check' ($LASTEXITCODE -eq 0) "$LASTEXITCODE"
    Lance "$outils\reiserfsck.exe" @('--fix-fixable', '--yes', '--quiet', "${l}:")
    Verifie 'reiserfsck --fix-fixable' ($LASTEXITCODE -le 1) "$LASTEXITCODE"
    Avec 'cmd.exe' @('/c', "format.com ${l}: /FS:RFSD /Q /Y /V:essai")
    Verifie 'format appelle urfsd.dll' ($modules -contains 'urfsd.dll') ($modules -join ', ')
    Note "apres format : $([Vol]::Systeme("${l}:\"))"
    Detache $d
}

Note '[outils] urfsd.dll ne touche pas aux autres systemes'
$images = foreach ($fs in 'NTFS', 'FAT32', 'exFAT') {
    $v = "$t\$fs.vhd"
    "create vdisk file=$v maximum=100 type=fixed`nselect vdisk file=$v`nattach vdisk`ncreate partition primary`nformat fs=$fs quick`ndetach vdisk" | Set-Content "$t\dp.txt" -Encoding ascii
    $null = Lance 'diskpart.exe' @('/s', "$t\dp.txt")
    python -I -c "import sys,struct; d=open(sys.argv[1],'rb').read(); a,n=struct.unpack_from('<II',d,454); open(sys.argv[2],'wb').write(d[a*512:(a+n)*512])" $v "$t\$fs.img"
    "$t\$fs.img"
}
$o = Lance 'python' (@('-I', "$root\tests\test_urfsd.py", $outils) + $images)
$ok = $LASTEXITCODE -eq 0
$o -split "`n" | Where-Object { $_ -match 'ECHEC|\.img|Tous' }
Verifie 'test_urfsd.py' $ok

Note "FIN : $script:reussis reussis, $script:echecs en echec"
exit [int]($script:echecs -gt 0)
