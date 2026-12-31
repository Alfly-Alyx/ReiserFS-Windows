# Les fonctions du driver sur un volume chiffre par VeraCrypt et deverrouille. Lance par ecriture.ps1, etape "chiffre". ASCII seulement.
# Licence de VeraCrypt lue et acceptee par le proprietaire du depot ; rien n'en est garde ni redistribue.
$msi = "$t\veracrypt.msi"
Invoke-WebRequest -UseBasicParsing 'https://github.com/veracrypt/VeraCrypt/releases/download/VeraCrypt_1.26.31/VeraCrypt_Setup_x64_1.26.31.msi' -OutFile $msi
if ((Get-FileHash $msi).Hash -ne '6b0dbcc1d6910ec9f045689dd29172b4ae825b5fdcdae1a2d5f1e5b692782265') { throw 'VeraCrypt : somme inattendue' }
$q = Get-AuthenticodeSignature $msi; Note "         $($q.Status) $($q.SignerCertificate.Subject)"; if ($q.Status -ne 'Valid') { throw 'VeraCrypt : signature' }
function Programme($exe, $a, $secondes = 120) {
    $p = Start-Process $exe -ArgumentList $a -PassThru -WindowStyle Hidden; $null = $p.Handle
    if (-not $p.WaitForExit(1000 * $secondes)) { $p.Kill(); Note "         $(Split-Path $exe -Leaf) : trop long, arrete"; return -1 }
    $p.ExitCode
}
$c = Programme 'msiexec.exe' "/i $msi /qn /norestart /l*v $t\msi.txt ACCEPTLICENSE=YES"
Verifie 'VeraCrypt installe' ($c -in 0, 3010 -and (Test-Path "$env:ProgramFiles\VeraCrypt\VeraCrypt.exe")) "$c $(Get-Content "$t\msi.txt" -Tail 8 -ErrorAction SilentlyContinue)"
$vc = "$env:ProgramFiles\VeraCrypt\VeraCrypt.exe"; $vf = "$env:ProgramFiles\VeraCrypt\VeraCrypt Format.exe"
$mdp = [guid]::NewGuid().ToString('N')      # pour cette machine jetable
. "$here\parcours.ps1"

# Relit les options de VeraCrypt dans le registre, comme sa fenetre de reglages
Add-Type -TypeDefinition @'
using System; using System.ComponentModel; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Options {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, IntPtr i, int ni, IntPtr o, int no, out int r, IntPtr v);
  // Ouvre et referme, sans rien demander d'autre au fichier
  public static int Essaie(string nom, uint acces, uint partage) { using (var h = CreateFileW(nom, acces, partage, IntPtr.Zero, 3, 0, IntPtr.Zero)) return h.IsInvalid ? Marshal.GetLastWin32Error() : 0; }
  public static string Relit() { int r; using (var h = CreateFileW(@"\\.\VeraCrypt", 0, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { if (h.IsInvalid) return "ouverture " + Marshal.GetLastWin32Error();
    return DeviceIoControl(h, 0x222094, IntPtr.Zero, 0, IntPtr.Zero, 0, out r, IntPtr.Zero) ? "" : "demande " + Marshal.GetLastWin32Error(); } }
}
'@
function Ouvre($volume) { $c = Programme $vc "/volume `"$volume`" /letter V /password $mdp /pim 1 /nowaitdlg y /quit /silent"; for ($i = 0; $i -lt 20 -and -not (Test-Path '\\.\V:'); $i++) { Start-Sleep -Milliseconds 500 }; Start-Sleep 2; $c }
function Ferme { $c = Programme $vc '/unmount V /force /quit /silent'; Start-Sleep 1; Note "         objets Device : $([Objets]::Devices())"; $c }

$hc = "$t\coffre.hc"
$c = Programme $vf "/create $hc /size 180M /password $mdp /pim 1 /hash sha512 /encryption AES /filesystem None /force /silent" 240
Verifie 'coffre cree' ($c -eq 0 -and (Test-Path $hc)) $c
Copy-Item $hc "$t\vide.hc"
# Une ligne par reference : qui l'a prise ou rendue
function Resume { begin { $e = '' } process {
    if ($_ -match '^\s*([0-9a-f]+)\s+([+-]\d+)\s+(\S+)\s+-?\d+\s+(-?\d+)\s+(\S+)') { if ($e) { $e }; $e = "$($Matches[1]) $($Matches[2]) $($Matches[3]) $($Matches[4]) : $($Matches[5])"; $k = 0 }
    elseif ($e -and $_ -match '^\s*(\S+(!\S+)?\+[0-9a-f]+)\s*$') { if ($k++ -lt 9) { $e += " < $($Matches[1])" } }
    elseif (-not $e -and $_.Trim()) { $_ } } end { $e } }
if ($env:ETAPE -eq 'arrachage') {
    # Ce qui reste en memoire apres chaque deverrouillage
    foreach ($fs in @('ReiserFS')) {
        $null = Ouvre $hc; if ($fs -eq 'ReiserFS') { $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x) }; $null = Ferme
        $avant = [Objets]::Etiquettes(); foreach ($i in 1..4) { $null = Ouvre $hc; if ($i -eq 1) { Note "         $([Vol]::Systeme($r))" }; $null = Ferme }
        $apres = [Objets]::Etiquettes(); $reste = foreach ($k in $apres.Keys) { $n = $apres[$k] - $avant[$k]; if ($n -ge 4 -and $n -le 12) { "$k $n" } }
        $script:garde = [Math]::Max(0, $apres['Devi'] - $avant['Devi'])
        Note "         $fs, reste apres 4 fois : $($reste -join ', ')"
    }
    Verifie 'rien ne reste apres un volume ferme' ($script:garde -eq 0) $script:garde
    if ($script:garde) {
    # Ce que le noyau sait des objets restes : les Vpb que notre driver a donnes, et leur volume
    . "$here\noyau.ps1"; Note "         image du noyau : $([Noyau]::Image("$t\noyau.dmp"))"
    # Qui prend et rend le volume de VeraCrypt : suivi des references par Windows, sur un volume ouvert puis ferme
    $o = Lance "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\gflags.exe" @('/ko', '/p', '/t', 'Devi'); Note "         $o"
    $null = Ouvre $hc; Note "         $([Vol]::Systeme($r)), image $([Noyau]::Image("$t\noyau.dmp"))"
    $l = Kd @('.reload /f rfsd.sys', '.echo DEBUT', '!object \Device\VeraCryptVolumeV') 100; $l | Select-Object -First 8 | ForEach-Object { Note "           $_" }
    $a = $l | Where-Object { $_ -match '^(0: kd> .*)?Object: ([0-9a-f`]+)' } | ForEach-Object { $Matches[2] } | Select-Object -First 1
    $null = Ferme; Note "         volume $a, image $([Noyau]::Image("$t\noyau.dmp"))"
    if ($a) { Kd @('.reload /f rfsd.sys', '.echo DEBUT', "!object $a", "!devobj $a", "!obtrace $a") 100 | Resume | ForEach-Object { Note "           $_" } }
    }
}
if ($env:ETAPE -eq 'chiffre') {
    Parcours 'coffre en fichier' $hc
    . "$here\taille-dedans.ps1"; $null = Ouvre $hc; $s = [Vol]::Systeme($r); if ($s -notlike '*RFSD*') { Verifie 'coffre : ReiserFS pour changer la taille' $false $s }
    else { Dedans 'VeraCrypt' '' { $null = Ferme; $null = Ouvre $hc; $null = [Vol]::Systeme($r) } }
    $null = Ferme; PasEnClair 'VeraCrypt' $hc
}

# Une partition chiffree a le meme contenu qu'un coffre en fichier de la meme taille
$d = "$t\chiffre.vhd"; python -I "$here\disque.py" "$t\vide.hc" $d gpt 0 windows
$null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite -NoDriveLetter; Start-Sleep 5
$p = Partition1 $d; $dev = "\Device\Harddisk$($p.DiskNumber)\Partition$($p.PartitionNumber)"
$s = [Vol]::Systeme("\\?\GLOBALROOT$dev\"); Verifie 'partition verrouillee : pas montee' ($s -notlike '*RFSD*') $s

# Les trois options de VeraCrypt : demandes etendues, TRIM, defragmentation par Windows
Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\veracrypt VeraCryptConfig 0x290 -Type DWord
$c = [Options]::Relit(); Verifie 'VeraCrypt relit ses options' ($c -eq '') $c
if ($env:ETAPE -eq 'chiffre') {
    Parcours 'partition, options permises' $dev
    $s = [Vol]::Systeme("\\?\GLOBALROOT$dev\"); Verifie 'partition reverrouillee : pas montee' ($s -notlike '*RFSD*') $s
}

# Un volume encore en memoire empecherait le driver de VeraCrypt de s'arreter
function Arrete {
    $o = Lance 'sc.exe' @('stop', 'veracrypt'); for ($i = 0; $i -lt 15 -and (Get-Service veracrypt).Status -ne 'Stopped'; $i++) { Start-Sleep 1 }
    Verifie 'plus rien ne retient le driver de VeraCrypt' ((Get-Service veracrypt).Status -eq 'Stopped') (Get-Service veracrypt).Status
    $o = Lance 'sc.exe' @('start', 'veracrypt'); Note "         $o $(Lance 'sc.exe' @('qc', 'veracrypt'))"
}

# Disque arrache pendant l'ecriture, volume deverrouille : ReiserFS et NTFS, avec et sans demande d'enregistrement
if ($env:ETAPE -eq 'arrachage') { foreach ($fs in 'ReiserFS', 'NTFS') { if ($fs -eq 'NTFS') { Arrete }; foreach ($force in $true, $false) {
    $cas = "arrachage, $fs, $(if ($force) { 'enregistrement demande' } else { 'ecriture simple' })"; Note "[chiffre] $cas"
    $c = Ouvre $dev; if ($c) { Verifie "$cas : deverrouille" $false $c; continue }
    if ($force) {
        if ($fs -eq 'NTFS') { $null = Lance 'format.com' @($x, '/FS:NTFS', '/Q', '/Y', '/V:essai') } else { $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x) }
        for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike "*$(if ($fs -eq 'NTFS') { 'NTFS' } else { 'RFSD' })*"; $i++) { Start-Sleep 1 }
    }
    Note "         $([Vol]::Systeme($r))"
    $m = "${r}arrache$force\"; $null = New-Item -ItemType Directory $m; Start-Sleep 6
    $depuis = Get-Date; [Miroir]::Demarre($m, $force); Start-Sleep 3; Dismount-DiskImage $d | Out-Null
    $c = [Miroir]::Arrete(); $n = [Miroir]::Finis; if ($cas -like '*NTFS*') { Note "         le programme s'arrete : $c" } else { Verifie "$cas : le programme s'arrete" $c }
    Start-Sleep 3; Get-WinEvent -FilterHashtable @{ LogName = 'System'; StartTime = $depuis; Level = 1, 2, 3 } -ErrorAction SilentlyContinue | Group-Object ProviderName, Id | ForEach-Object { Note "         evenement $($_.Name), $($_.Count) fois : $(("$($_.Group[0].Message)" -split "`n")[0])" }
    $null = Ferme; $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite -NoDriveLetter; Start-Sleep 5
    $p = Partition1 $d; $dev = "\Device\Harddisk$($p.DiskNumber)\Partition$($p.PartitionNumber)"
    $c = Ouvre $dev; $e = [Etat]::Volume($x); $c = [Miroir]::Perdus($m, $n); Note "         $n fichiers annonces ecrits : $c ; signale abime : $e"
    if ($force -and $cas -like '*ReiserFS*') { Verifie "$cas : rien de perdu" ($n -gt 0 -and $c -like '0 absents et 0 faux*') $c }
    if ($fs -eq 'ReiserFS') { $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$cas : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o" }
    $null = Ferme
} } }
if ($env:ETAPE -eq 'arrachage') {
    # Le fichier du coffre deverrouille peut-il etre ouvert par un autre programme ? Seulement ouvert, aucun TRIM
    Note '[chiffre] ouverture du fichier du coffre'
    Verifie 'coffre verrouille : son fichier s''ouvre en ecriture' ([Options]::Essaie($hc, 3221225472, 7) -eq 0)
    $c = Ouvre $hc; Verifie 'ouverture : coffre deverrouille' ($c -eq 0) $c
    foreach ($a in @('lecture et ecriture', 3221225472), @('ecriture', 1073741824), @('lecture', 2147483648), @('attributs seulement', 128)) { Note "         $($a[0]), tout partage : erreur $([Options]::Essaie($hc, $a[1], 7))" }
    $null = Ferme
}
if ($env:ETAPE -eq 'chiffre') { Arrete }
Dismount-DiskImage $d | Out-Null
