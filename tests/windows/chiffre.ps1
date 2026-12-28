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
$opt = "$outils\rfsdopt.exe"; $x = 'V:'; $r = 'V:\'
Copy-Item "$outils\urfsd.dll" "$env:SystemRoot\System32" -Force
$null = New-Item HKLM:\SOFTWARE\rfsd -Force; Set-ItemProperty HKLM:\SOFTWARE\rfsd Dossier $outils

# Combien d'objets "Device" dans Windows : ce que le demontage laisse derriere lui
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class Objets {
  [DllImport("ntdll")] static extern int NtQueryObject(IntPtr h, int c, IntPtr b, int n, out int r);
  public static uint Devices() { int n = 1 << 20, r; var b = Marshal.AllocHGlobal(n); try { if (NtQueryObject(IntPtr.Zero, 3, b, n, out r) < 0) return 0;
    int types = Marshal.ReadInt32(b); long p = b.ToInt64() + 8;
    for (int i = 0; i < types; i++) { var q = new IntPtr(p); int max = (ushort)Marshal.ReadInt16(q, 2); string nom = Marshal.PtrToStringUni(Marshal.ReadIntPtr(q, 8), (ushort)Marshal.ReadInt16(q) / 2);
      if (nom == "Device") return (uint)Marshal.ReadInt32(q, 16); p = Marshal.ReadIntPtr(q, 8).ToInt64() + max; p = (p + 7) & ~7L; } return 0; } finally { Marshal.FreeHGlobal(b); } }
}
'@
# Relit les options de VeraCrypt dans le registre, comme sa fenetre de reglages
Add-Type -TypeDefinition @'
using System; using System.ComponentModel; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Options {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, IntPtr i, int ni, IntPtr o, int no, out int r, IntPtr v);
  public static string Relit() { int r; using (var h = CreateFileW(@"\\.\VeraCrypt", 0, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { if (h.IsInvalid) return "ouverture " + Marshal.GetLastWin32Error();
    return DeviceIoControl(h, 0x222094, IntPtr.Zero, 0, IntPtr.Zero, 0, out r, IntPtr.Zero) ? "" : "demande " + Marshal.GetLastWin32Error(); } }
}
'@
$verifie = ${function:Verifie}
function Verifie { & $verifie @args; Note "         objets : $([Objets]::Devices())" }
function Ouvre($volume) { $c = Programme $vc "/volume `"$volume`" /letter V /password $mdp /pim 1 /nowaitdlg y /quit /silent"; for ($i = 0; $i -lt 20 -and -not (Test-Path '\\.\V:'); $i++) { Start-Sleep -Milliseconds 500 }; Start-Sleep 2; $c }
function Ferme { $c = Programme $vc '/unmount V /force /quit /silent'; Start-Sleep 1; Note "         objets Device : $([Objets]::Devices())"; $c }

function Parcours($nom, $volume) {
    Note "[chiffre] $nom"
    $c = Ouvre $volume; Verifie "$nom : deverrouille" ($c -eq 0) $c; if ($c) { return }
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Verifie "$nom : formate en ReiserFS" ($LASTEXITCODE -eq 0) $o
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    $s = [Vol]::Systeme($r); Verifie "$nom : monte par le driver" ($s -like '*RFSD*') $s; if ($s -notlike '*RFSD*') { $null = Ferme; return }
    Note "         type $((New-Object IO.DriveInfo $x).DriveType), dans la liste des volumes : $((Lance 'mountvol.exe' @($x, '/L')).Trim())"
    $m = "$t\chiffre"; Remove-Item $m -Recurse -Force -ErrorAction SilentlyContinue; $null = New-Item -ItemType Directory $m, "${r}h"
    Essaie "$nom : operations au hasard" { Note "         $([Miroir]::Hasard("${r}h\", "$m\", 11, 400))" }
    $z = New-Object byte[] 9000; foreach ($i in 1..60) { foreach ($k in 1..4) { $s = New-Object IO.FileStream "${r}morceau$k", 'Append'; $s.Write($z, 0, 9000); $s.Close() } }
    foreach ($a in '/A', '/O', '/D', '/L') { $o = Lance $opt @($x, $a); Verifie "$nom : rfsdopt $a" ($LASTEXITCODE -eq 0 -or ($a -ne '/A' -and $LASTEXITCODE -eq 4)) $LASTEXITCODE; Note "         $o" }
    $o = Lance $opt @('/AUTO'); Verifie "$nom : rfsdopt /AUTO" ($LASTEXITCODE -eq 0) $LASTEXITCODE; Note "         $o"
    if ($nom -like 'coffre*') {
        $cree = $false; $mutex = New-Object Threading.Mutex $true, 'Global\VolFormatOptimize-NoDisk', ([ref]$cree)
        $o = Lance $opt @($x, '/D'); Verifie "$nom : rfsdopt attend son tour" ($cree -and $LASTEXITCODE -eq 3) "$cree $LASTEXITCODE"; $mutex.ReleaseMutex(); $mutex.Dispose()
    }
    $c = Pareil "${r}h\" "$m\"; Verifie "$nom : contenu inchange" ($c -eq '') $c
    $c = Ferme; Verifie "$nom : verrouille" ($c -eq 0 -and -not (Test-Path $r)) $c
    $c = Ouvre $volume; $c = Pareil "${r}h\" "$m\"; Verifie "$nom : relu apres un nouveau deverrouillage" ($c -eq '') $c
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$nom : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    $null = Ferme

    # Abime : signale, en lecture seule, repare
    $c = Ouvre $volume; $o = Lance 'python' @('-I', "$here\brut.py", '\\.\V:', "$t\abime-chiffre.img"); Verifie "$nom : volume abime pose" ($LASTEXITCODE -eq 0) $o
    $null = Ferme; $c = Ouvre $volume
    $e = [Etat]::Volume($x); Verifie "$nom : signale abime" ($e -eq '1') $e
    Refuse "$nom : abime, lecture seule" { [IO.File]::WriteAllText("${r}nouveau", 'x') }
    $o = [Etat]::Fenetre($x); Verifie "$nom : ChkdskEx repare" ($o -eq 'True 1 0') $o
    $e = [Etat]::Volume($x); Verifie "$nom : plus signale" ($e -eq '0') $e
    Essaie "$nom : s'ecrit de nouveau" { [IO.File]::WriteAllText("${r}repare", 'x') }
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$nom : reiserfsck apres reparation" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    $null = Ferme
}

Copy-Item "$t\ecrit.img" "$t\abime-chiffre.img"
$o = Lance 'python' @('-I', "$here\abimer.py", "$t\abime-chiffre.img", 0, 'etat'); Verifie 'image abimee' ($LASTEXITCODE -eq 0) $o
$hc = "$t\coffre.hc"
$c = Programme $vf "/create $hc /size 180M /password $mdp /pim 1 /hash sha512 /encryption AES /filesystem None /force /silent" 240
Verifie 'coffre cree' ($c -eq 0 -and (Test-Path $hc)) $c
Copy-Item $hc "$t\vide.hc"
foreach ($i in 1, 2) { $null = Ouvre $hc; $null = Ferme }     # temoin, sans ReiserFS
$null = Ouvre $hc; $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); $null = Ferme
foreach ($i in 1, 2, 3) { $null = Ouvre $hc; Note "         $([Vol]::Systeme($r)), objets : $([Objets]::Devices())"; $null = Ferme }     # monte, rien d'autre
Parcours 'coffre en fichier' $hc

# Une partition chiffree a le meme contenu qu'un coffre en fichier de la meme taille
$d = "$t\chiffre.vhd"; python -I "$here\disque.py" "$t\vide.hc" $d gpt 0 windows
$null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite -NoDriveLetter; Start-Sleep 5
$p = Partition1 $d; $dev = "\Device\Harddisk$($p.DiskNumber)\Partition$($p.PartitionNumber)"
$s = [Vol]::Systeme("\\?\GLOBALROOT$dev\"); Verifie 'partition verrouillee : pas montee' ($s -notlike '*RFSD*') $s
Parcours 'partition' $dev
$s = [Vol]::Systeme("\\?\GLOBALROOT$dev\"); Verifie 'partition reverrouillee : pas montee' ($s -notlike '*RFSD*') $s

# Les trois options de VeraCrypt : demandes etendues, TRIM, defragmentation par Windows
Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\veracrypt VeraCryptConfig 0x290 -Type DWord
$c = [Options]::Relit(); Verifie 'VeraCrypt relit ses options' ($c -eq '') $c
Parcours 'partition, options permises' $dev

# Disque arrache pendant l'ecriture, volume deverrouille : ReiserFS et NTFS, avec et sans demande d'enregistrement
foreach ($fs in 'ReiserFS', 'NTFS') { foreach ($force in $true, $false) {
    $cas = "arrachage, $fs, $(if ($force) { 'enregistrement demande' } else { 'ecriture simple' })"; Note "[chiffre] $cas"
    $c = Ouvre $dev; if ($c) { Verifie "$cas : deverrouille" $false $c; continue }
    if ($force) {
        if ($fs -eq 'NTFS') { $null = Lance 'format.com' @($x, '/FS:NTFS', '/Q', '/Y', '/V:essai') } else { $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x) }
        for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike "*$(if ($fs -eq 'NTFS') { 'NTFS' } else { 'RFSD' })*"; $i++) { Start-Sleep 1 }
    }
    Note "         $([Vol]::Systeme($r))"
    $m = "${r}arrache$force\"; $null = New-Item -ItemType Directory $m; Start-Sleep 6
    [Miroir]::Demarre($m, $force); Start-Sleep 3; Dismount-DiskImage $d | Out-Null
    $c = [Miroir]::Arrete(); $n = [Miroir]::Finis; Verifie "$cas : le programme s'arrete" $c
    $null = Ferme; $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite -NoDriveLetter; Start-Sleep 5
    $p = Partition1 $d; $dev = "\Device\Harddisk$($p.DiskNumber)\Partition$($p.PartitionNumber)"
    $c = Ouvre $dev; $e = [Etat]::Volume($x); $c = [Miroir]::Perdus($m, $n); Note "         $n fichiers annonces ecrits : $c ; signale abime : $e"
    if ($force) { Verifie "$cas : rien de perdu" ($n -gt 0 -and $c -like '0 absents et 0 faux*') $c }
    if ($fs -eq 'ReiserFS') { $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$cas : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o" }
    $null = Ferme
} }
$o = Lance 'sc.exe' @('stop', 'veracrypt'); for ($i = 0; $i -lt 15 -and (Get-Service veracrypt).Status -ne 'Stopped'; $i++) { Start-Sleep 1 }
Verifie 'plus rien ne retient le driver de VeraCrypt' ((Get-Service veracrypt).Status -eq 'Stopped') (Get-Service veracrypt).Status
$o = Lance 'sc.exe' @('start', 'veracrypt'); Note "         $o $(Lance 'sc.exe' @('qc', 'veracrypt'))"
Dismount-DiskImage $d | Out-Null
