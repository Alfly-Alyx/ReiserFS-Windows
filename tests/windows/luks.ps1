# Volumes LUKS faits par cryptsetup sous Linux, ouverts par urfsd.dll et le driver. Lance par ecriture.ps1, etape "luks". ASCII seulement.
$src = "$root\luks-essai"; $disque = "$src\disque.vhd"
Copy-Item "$outils\urfsd.dll" "$env:SystemRoot\System32" -Force
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.IO; using System.Runtime.InteropServices; using System.Security.Cryptography; using System.Text; using Microsoft.Win32.SafeHandles;
public static class Luks {
  [DllImport("urfsd.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern uint LuksOpen(string d, byte[] p, uint n, uint f, StringBuilder nom, uint c);
  [DllImport("urfsd.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern uint LuksClose(string nom, bool force);
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int ni, byte[] o, int no, out int r, IntPtr v);
  [DllImport("kernel32", SetLastError=true)] static extern bool ReadFile(SafeFileHandle h, byte[] b, int n, out int lu, IntPtr o);
  [DllImport("kernel32", SetLastError=true)] static extern bool SetFilePointerEx(SafeFileHandle h, long d, out long p, uint m);
  [DllImport("kernel32", CharSet=CharSet.Unicode)] static extern uint QueryDosDeviceW(string n, StringBuilder b, uint c);
  [DllImport("cfgmgr32", CharSet=CharSet.Unicode)] static extern uint CM_Locate_DevNodeW(out uint d, string id, uint f);
  [DllImport("cfgmgr32", CharSet=CharSet.Unicode)] static extern uint CM_Query_And_Remove_SubTreeW(uint d, out int veto, StringBuilder nom, uint n, uint f);
  // 0 : parti ; 23 : refuse, avec la raison et qui a refuse
  public static string Retire(string id) { uint d; int v = 0; var b = new StringBuilder(260); uint r = CM_Locate_DevNodeW(out d, id, 0); if (r == 0) r = CM_Query_And_Remove_SubTreeW(d, out v, b, 260, 2); return r + " veto " + v + " " + b; }
  public static string Nom; public static int Erreur;
  // Le nom que Windows donne a une partition : \Device\HarddiskVolume7
  public static string Volume(int disque, int partition) { using (var h = CreateFileW(@"\\?\GLOBALROOT\Device\Harddisk" + disque + @"\Partition" + partition, 0, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
    var b = new byte[300]; int n; return !h.IsInvalid && DeviceIoControl(h, 0x4D0008, null, 0, b, 300, out n, IntPtr.Zero) ? Encoding.Unicode.GetString(b, 2, BitConverter.ToUInt16(b, 0)) : "erreur " + Marshal.GetLastWin32Error(); } }
  public static uint Ouvre(string volume, byte[] mdp, bool lecture) { var b = new StringBuilder(64); uint r = LuksOpen(volume, mdp, (uint)mdp.Length, lecture ? 1u : 0u, b, 64); Erreur = Marshal.GetLastWin32Error(); Nom = b.ToString(); return r; }
  public static uint Ferme(string nom, bool force) { uint r = LuksClose(nom, force); Erreur = Marshal.GetLastWin32Error(); return r; }
  public static string Lettre(string nom) { for (char c = 'A'; c <= 'Z'; c++) { var b = new StringBuilder(200); if (QueryDosDeviceW(c + ":", b, 200) > 0 && b.ToString() == nom) return c + ":\\"; } return ""; }
  // Volumes ouverts, d'apres le driver ; "erreur 1314" : droit absent
  public static string Liste() { using (var h = CreateFileW(@"\\.\Rfsd", 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { var b = new byte[300 * 26]; int n;
    if (h.IsInvalid || !DeviceIoControl(h, 0x222F10, null, 0, b, b.Length, out n, IntPtr.Zero)) return "erreur " + Marshal.GetLastWin32Error(); Ouverts.Clear();
    for (int i = 0; i + 300 <= n; i += 300) Ouverts.Add(BitConverter.ToUInt32(b, i) + "|" + Encoding.ASCII.GetString(b, i + 260, 40).TrimEnd('\0') + "|" + Encoding.Unicode.GetString(b, i + 132, 128).Split('\0')[0]); return (n / 300).ToString(); } }
  public static List<string> Ouverts = new List<string>();
  // Empreinte d'une partie du disque, telle qu'elle est ecrite
  public static string Brut(int disque, int partition, long debut, long taille) { using (var h = CreateFileW(@"\\?\GLOBALROOT\Device\Harddisk" + disque + @"\Partition" + partition, 0x80000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
    if (h.IsInvalid) return "erreur " + Marshal.GetLastWin32Error(); using (var s = SHA256.Create()) { var b = new byte[1 << 20]; int n; long p, lue = taille;
      SetFilePointerEx(h, debut, out p, 0); while (taille > 0 && ReadFile(h, b, (int)Math.Min(b.Length, taille), out n, IntPtr.Zero) && n > 0) { s.TransformBlock(b, 0, n, b, 0); taille -= n; } if (p != debut || taille == lue) return "rien lu " + Guid.NewGuid(); s.TransformFinalBlock(b, 0, 0); return BitConverter.ToString(s.Hash); } } }
  static void Tous(string d, string nom, List<string> l) { foreach (var e in new DirectoryInfo(d).GetFileSystemInfos()) if ((e.Attributes & FileAttributes.ReparsePoint) != 0 || nom == "" && e.Name == ".reiserfs_priv") continue; else if (e is DirectoryInfo) Tous(e.FullName, nom + e.Name + "/", l); else using (var s = SHA256.Create()) using (var f = File.OpenRead(e.FullName))
    l.Add(BitConverter.ToString(s.ComputeHash(f)).Replace("-", "").ToLower() + "  " + nom + e.Name); }
  public static string[] Sommes(string d) { var l = new List<string>(); Tous(d, "", l); l.Sort(StringComparer.Ordinal); return l.ToArray(); }
}
'@
function Octets($hexa) { [byte[]]@(for ($i = 0; $i -lt $hexa.Length; $i += 2) { [Convert]::ToByte($hexa.Substring($i, 2), 16) }) }
function Attache2 { $null = Mount-DiskImage $disque -StorageType VHD -Access ReadWrite -NoDriveLetter; Start-Sleep 3; (Get-DiskImage $disque | Get-Disk).Number }
function OuvreLuks($p, $mdp, $lecture) {       # la lettre, ou '' ; le code dans $script:code
    $script:code = [Luks]::Ouvre([Luks]::Volume($n, $p), $mdp, $lecture); $script:nom = [Luks]::Nom
    if ($script:code) { return '' }
    for ($i = 0; $i -lt 20; $i++) { $l = [Luks]::Lettre($nom); if ($l) { break }; Start-Sleep -Milliseconds 250 }
    $l
}
function Pareils($a, $b) { (($a | Sort-Object) -join "`n") -ceq (($b | Sort-Object) -join "`n") }

$cas = @(Get-Content "$src\cas.txt" | ForEach-Object { $q = $_ -split ' '; [pscustomobject]@{ P = [int]$q[0]; Nom = $q[1]; Mdp = Octets $q[2]; Code = [int]$q[3]; Droits = $q[4] } })
Note "[luks] $($cas.Count) volumes faits par cryptsetup"
$e = [Luks]::Liste(); Verifie 'le driver refuse sans le droit d''administrer les volumes' ($e -eq 'erreur 1314') $e
$n = Attache2; Note "         disque $n"
foreach ($c in $cas) { if ([Luks]::Volume($n, $c.P) -like 'erreur*') { Note "         partition $($c.P) : $([Luks]::Volume($n, $c.P))" } }

foreach ($c in $cas | Where-Object Droits -ne 'ecriture') {
    Note "[luks] $($c.Nom)"
    $avant = [Luks]::Brut($n, $c.P, 0, 200MB)
    if ($c.Code -eq 0) { $null = OuvreLuks $c.P (Octets '6661757878') $true; Verifie "$($c.Nom) : mauvais mot de passe" ($code -eq 2) "$code $([Luks]::Erreur)" }
    $debut = Get-Date; $r = OuvreLuks $c.P $c.Mdp $true; $duree = [int]((Get-Date) - $debut).TotalMilliseconds
    Verifie "$($c.Nom) : code $($c.Code)" ($code -eq $c.Code) "$code $([Luks]::Erreur) $nom"; Note "         $duree ms, $nom $r"
    if (-not $code) {
        Verifie "$($c.Nom) : une lettre" $r
        if ($r) {
            $s = [Vol]::Systeme($r); Verifie "$($c.Nom) : monte par le driver" ($s -like '*RFSD*') $s
            if (Test-Path "$src\sommes-$($c.P).txt") {
                $voulu = @([IO.File]::ReadAllLines("$src\sommes-$($c.P).txt")); $vu = @([Luks]::Sommes($r))
                Verifie "$($c.Nom) : $($voulu.Count) fichiers identiques a ceux de Linux" ($voulu.Count -gt 50 -and (Pareils $voulu $vu)) "$($vu.Count) : $(Compare-Object $voulu $vu | Select-Object -First 3 | Out-String)"
            }
            $ecrit = try { [IO.File]::WriteAllText("${r}nouveau", 'x'); $true } catch { $false }; Verifie "$($c.Nom) : lecture seule" (-not $ecrit)
            $x = $r.Substring(0, 2); $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$($c.Nom) : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
        }
        $e = [Luks]::Liste(); Verifie "$($c.Nom) : dans la liste" ($e -eq '1') $e
        $k = [Luks]::Ferme($nom, $false); Verifie "$($c.Nom) : verrouille" ($k -eq 0 -and -not ($r -and (Test-Path $r))) "$k $([Luks]::Erreur)"
    } elseif ($code -eq 100) { Verifie "$($c.Nom) : dit ce qu'il contient" ($nom -like "*$($c.Droits)*") $nom }
    $e = [Luks]::Liste(); Verifie "$($c.Nom) : plus rien d'ouvert" ($e -eq '0') $e
    Verifie "$($c.Nom) : rien n'est ecrit sur le disque" ([Luks]::Brut($n, $c.P, 0, 200MB) -eq $avant)
}

Note '[luks] fichiers ouverts, puis arrachage'
$c = $cas | Where-Object P -eq 2; $r = OuvreLuks 2 $c.Mdp $true
$f = [IO.File]::OpenRead("${r}gros"); $null = $f.ReadByte()
$k = [Luks]::Ferme($nom, $false); Verifie 'fichier ouvert : refuse de verrouiller' ($k -eq 101 -and (Test-Path $r)) "$k $([Luks]::Erreur)"
$k = [Luks]::Ferme($nom, $true); Verifie 'fichier ouvert : verrouille de force' ($k -eq 0 -and -not (Test-Path $r)) "$k $([Luks]::Erreur)"
$lu = try { $f.Position = 10MB; $f.ReadByte(); $true } catch { $false }; Verifie 'le fichier ouvert ne se lit plus' (-not $lu); $f.Close()
$r = OuvreLuks 2 $c.Mdp $true; Verifie 'ouvert de nouveau' $r "$code $([Luks]::Erreur)"; $f = [IO.File]::OpenRead("${r}gros"); $null = $f.ReadByte()
Dismount-DiskImage $disque | Out-Null; for ($i = 0; $i -lt 20 -and [Luks]::Liste() -ne '0'; $i++) { Start-Sleep -Milliseconds 500 }
Verifie 'arrache : le volume part tout seul' ([Luks]::Liste() -eq '0' -and -not (Test-Path $r)) ([Luks]::Liste()); try { $f.Close() } catch { }
$n = Attache2
. "$here\memoire-outils.ps1"; $c = $cas | Where-Object P -eq 2; $mdp2 = $c.Mdp      # $code et $c sont aussi des noms de Fuit et de Series
Fuit 'LUKS ouvert, lu et ferme' 8 { $l = OuvreLuks 2 $mdp2 $true; if (-not $l) { return "ouverture $($script:code)" }; $null = [IO.Directory]::GetFileSystemEntries($l); $k = [Luks]::Ferme($nom, $false); if ($k) { "fermeture $k" } } 2
Fuit 'LUKS, mauvais mot de passe' 6 { $null = OuvreLuks 2 (Octets '6661757878') $true; if ($script:code -ne 2) { "code $($script:code)" } } 2

foreach ($c in $cas | Where-Object Droits -eq 'ecriture') {
    Note "[luks] $($c.Nom)"
    $entete = if ($c.Nom -like '*luks1*') { 1MB } else { 16MB }; $avant = [Luks]::Brut($n, $c.P, 0, $entete)
    $r = OuvreLuks $c.P $c.Mdp $false; Verifie "$($c.Nom) : ouvert" ($r -and $code -eq 0) "$code $([Luks]::Erreur)"; if (-not $r) { continue }
    if (Test-Path "$src\sommes-$($c.P).txt") { Verifie "$($c.Nom) : contenu de Linux" (Pareils @([IO.File]::ReadAllLines("$src\sommes-$($c.P).txt")) @([Luks]::Sommes($r))) }
    # Linux garde les attributs etendus dans un dossier qu'il cache
    if (Test-Path "${r}attributs") {
        $p = "${r}.reiserfs_priv"; $l = @([IO.Directory]::GetFileSystemEntries($r)) + @(cmd.exe /c dir /a /b $r)
        Verifie "$($c.Nom) : dossier des attributs de Linux cache" (-not ($l -match 'reiserfs_priv') -and -not (Test-Path $p) -and -not (Test-Path "$p\xattrs")) "$l"
        [IO.File]::WriteAllText("${r}autre", 'x')
        Refuse "$($c.Nom) : en faire un autre" { $null = New-Item -ItemType Directory $p -ErrorAction Stop }
        Refuse "$($c.Nom) : un fichier de ce nom" { [IO.File]::WriteAllText($p, 'x') }
        Refuse "$($c.Nom) : renommer vers ce nom" { [IO.File]::Move("${r}autre", $p) }
        Refuse "$($c.Nom) : le renommer" { [IO.Directory]::Move($p, "${r}vole") }
        Refuse "$($c.Nom) : le supprimer" { [IO.Directory]::Delete($p, $true) }
        $null = Lance 'cmd.exe' @('/c', "mklink /h $p ${r}autre"); Verifie "$($c.Nom) : lien de ce nom refuse" ($LASTEXITCODE -ne 0)
        Essaie "$($c.Nom) : ce nom reste permis ailleurs" { $null = New-Item -ItemType Directory "${r}attributs\.reiserfs_priv" -ErrorAction Stop; [IO.Directory]::Delete("${r}attributs\.reiserfs_priv") }
        [IO.File]::Delete("${r}autre")
        Essaie "$($c.Nom) : fichiers avec des attributs de Linux" {
            [IO.File]::WriteAllBytes("${r}attributs\ecrit", (New-Object byte[] 70000)); [IO.File]::Move("${r}attributs\renomme", "${r}attributs\renomme2")
            [IO.File]::WriteAllText("${r}attributs\tmp", 'neuf'); Move-Item "${r}attributs\tmp" "${r}attributs\remplace" -Force -ErrorAction Stop
            [IO.File]::Delete("${r}attributs\supprime"); 1..3 | ForEach-Object { [IO.File]::WriteAllText("${r}attributs\nouveau$_", "$_") }
        }
    }
    $m = "$t\luks$($c.P)"; $null = New-Item -ItemType Directory $m, "${r}h" -Force
    Essaie "$($c.Nom) : operations au hasard" { Note "         $([Miroir]::Hasard("${r}h\", "$m\", 20 + $c.P, 250))" }
    $o = python -I "$here\liens.py" ecrit "${r}longs" 2>&1 | Out-String; Verifie "$($c.Nom) : liens de toutes les longueurs" ($LASTEXITCODE -eq 0) $o; python -I "$here\liens.py" liste "$src\liens.txt"
    $null = [Luks]::Ferme($nom, $false); $r = OuvreLuks $c.P $c.Mdp $false; $s = Pareil "${r}h\" "$m\"; Verifie "$($c.Nom) : relu apres un nouveau deverrouillage" ($s -eq '') $s
    # Arrache pendant une ecriture : ce que Windows a dit ecrit doit rester
    [Miroir]::Demarre("${r}", $true); Start-Sleep 3; Dismount-DiskImage $disque | Out-Null; $null = [Miroir]::Arrete(); $finis = [Miroir]::Finis
    for ($i = 0; $i -lt 20 -and [Luks]::Liste() -ne '0'; $i++) { Start-Sleep -Milliseconds 500 }
    $n = Attache2; $r = OuvreLuks $c.P $c.Mdp $false; Verifie "$($c.Nom) : rouvert apres l'arrachage" $r "$code $([Luks]::Erreur)"; if (-not $r) { continue }
    $p = [Miroir]::Perdus($r, $finis); Verifie "$($c.Nom) : les derniers des $finis fichiers finis sont la" ($finis -gt 5 -and $p -like '0 absents et 0 faux*') $p
    $s = Pareil "${r}h\" "$m\"; Verifie "$($c.Nom) : le reste est intact" ($s -eq '') $s
    $x = $r.Substring(0, 2); $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$($c.Nom) : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    $o = python -I "$here\liens.py" relit "${r}longs" 2>&1 | Out-String; Verifie "$($c.Nom) : ces liens apres l'arrachage" ($LASTEXITCODE -eq 0) $o
    # Les volumes pairs restent au plus petit : Linux doit les lire ainsi
    . "$here\taille-dedans.ps1"; Dedans "$($c.Nom)" $(if ($c.P % 2) { '' } else { 'petit' }) { $null = [Luks]::Ferme($nom, $false); $script:r = OuvreLuks $c.P $c.Mdp $false; $script:x = $script:r.Substring(0, 2) }
    PasEnClair "$($c.Nom)" "\\.\PhysicalDrive$n"
    # Ce que Linux doit retrouver
    [IO.File]::WriteAllLines("$src\windows-$($c.P).txt", [Luks]::Sommes($r), (New-Object Text.UTF8Encoding $false))
    $k = [Luks]::Ferme($nom, $false); Verifie "$($c.Nom) : verrouille" ($k -eq 0) "$k $([Luks]::Erreur)"
    Verifie "$($c.Nom) : l'en-tete LUKS n'a pas change" ([Luks]::Brut($n, $c.P, 0, $entete) -eq $avant)
}

# LVM : les volumes logiques de Linux dans un volume LUKS, puis des volumes LUKS dans des volumes logiques
function Ouverts { $null = [Luks]::Liste(); foreach ($q in [Luks]::Ouverts) { $q = $q -split '\|'; for ($i = 0; $i -lt 20; $i++) { $l = [Luks]::Lettre($q[2]); if ($l) { break }; Start-Sleep -Milliseconds 250 }; [pscustomobject]@{ Droits = [int]$q[0]; Id = $q[1]; Nom = $q[2]; R = $l } } }
function FermeTout { foreach ($o in @(Ouverts)) { $k = [Luks]::Ferme($o.Nom, $false); Verifie "$($o.R) verrouille" ($k -eq 0) "$k $([Luks]::Erreur)" }; Verifie 'plus rien d''ouvert' ([Luks]::Liste() -eq '0') }
$mdp = [Text.Encoding]::ASCII.GetBytes('motdepasse'); $lvm = @(Get-Content "$src\lvm.txt" | ForEach-Object { , ($_ -split ' ') })
Note '[luks] LVM dans LUKS'
$avant = [Luks]::Brut($n, 16, 0, 270MB); $k = [Luks]::Ouvre([Luks]::Volume($n, 16), $mdp, $true); $l = @(Ouverts)
Verifie 'LVM dans LUKS : les deux volumes ReiserFS s''ouvrent, ni l''ext4 ni l''instantane' ($k -eq 0 -and $l.Count -eq 2) "$k $([Luks]::Erreur) $([Luks]::Nom) $($l | Out-String)"
FermeTout; Verifie 'LVM dans LUKS, lecture seule : rien n''est ecrit' ([Luks]::Brut($n, 16, 0, 270MB) -eq $avant)
function Reconnait { $noms = @{}; foreach ($o in @(Ouverts)) { foreach ($q in 'coupe', 'fige', 'coffre', 'deux') { if (Test-Path "$src\sommes-$q.txt") { if (Pareils @([IO.File]::ReadAllLines("$src\sommes-$q.txt")) @([Luks]::Sommes($o.R))) { $noms[$q] = $o } } } }; $noms }
$k = [Luks]::Ouvre([Luks]::Volume($n, 16), $mdp, $false); $v = Reconnait
Verifie 'LVM dans LUKS : contenu de Linux dans les deux' ($v.coupe -and $v.fige) "$k $($v.Keys)"
if ($v.coupe -and $v.fige) {
    $rf = $v.fige.R; $s = $v.fige.Droits; Refuse 'volume avec un instantane : lecture seule' { [IO.File]::WriteAllText("${rf}nouveau", 'x') }; Verifie 'et le driver le dit' ($s -band 1) $s
    [IO.File]::WriteAllLines("$src\windows-fige.txt", [Luks]::Sommes($rf), (New-Object Text.UTF8Encoding $false))
}
$k = [Luks]::Ouvre([Luks]::Volume($n, 16), $mdp, $false); Verifie 'LVM dans LUKS : deja ouvert, refuse une seconde fois' ($k -ne 0 -and [Luks]::Liste() -eq '2') "$k $([Luks]::Liste())"
FermeTout
Note '[luks] LUKS dans LVM'
$dev = [Luks]::Volume($n, 17); $ids = @{}; $lvm | Where-Object { $_[0] -eq '17' } | ForEach-Object { $ids[$_[1]] = "$dev|$($_[2])" }
$k = [Luks]::Ouvre($dev, $mdp, $true); Verifie 'le disque de LVM lui-meme n''est pas un volume LUKS' ($k -eq 1) $k
$avant = [Luks]::Brut($n, 17, 0, 275MB)
$k = [Luks]::Ouvre($ids.cheval, $mdp, $true); Verifie 'volume logique sur deux disques : refuse, avec la raison' ($k -eq 53) $k
$k = [Luks]::Ouvre("$dev|pas-la", $mdp, $true); Verifie 'volume logique inconnu : refuse' ($k -eq 1) $k
$k = [Luks]::Ouvre($ids.coffre, [byte[]](1, 2, 3), $true); Verifie 'LUKS dans LVM : mauvais mot de passe' ($k -eq 2) $k
$k = [Luks]::Ouvre($ids.coffre, $mdp, $true); $k2 = [Luks]::Ouvre($ids.deux, $mdp, $true); $v = Reconnait
Verifie 'LUKS dans LVM : deux volumes du meme disque ouverts ensemble, contenu de Linux' ($k -eq 0 -and $k2 -eq 0 -and $v.coffre -and $v.deux) "$k $k2 $([Luks]::Erreur) $($v.Keys)"
FermeTout; Verifie 'LUKS dans LVM, lecture seule : rien n''est ecrit' ([Luks]::Brut($n, 17, 0, 275MB) -eq $avant)

# Ecriture dans chacun, les deux de la partition 17 en meme temps, puis arrachage
$quoi = @(@('coupe', [Luks]::Volume($n, 16)), @('coffre', $ids.coffre), @('deux', $ids.deux)); $graine = 40; $entete = [Luks]::Brut($n, 17, 0, 1MB)
function OuvreLvm { foreach ($q in $quoi) { $k = [Luks]::Ouvre($q[1], $mdp, $false); if ($k) { Note "         $($q[0]) : $k $([Luks]::Erreur)" } } }
OuvreLvm; $v = Reconnait; Verifie 'trois volumes ouverts pour ecrire' ($v.coupe -and $v.coffre -and $v.deux) "$($v.Keys)"
if ($v.coupe -and $v.coffre -and $v.deux) {
    $noms = @{}; foreach ($q in 'coupe', 'coffre', 'deux') { $noms[$q] = $v[$q].Id }
    # coffre et deux : un seul volume LUKS chacun, reconnu a son volume logique ; coupe est un volume logique dans LUKS
    foreach ($q in 'coupe', 'coffre', 'deux') { $r = $v[$q].R; $m = "$t\lvm-$q"; $null = New-Item -ItemType Directory $m, "${r}h" -Force; $graine++; Essaie "$q : operations au hasard" { Note "         $([Miroir]::Hasard("${r}h\", "$m\", $graine, 200))" } }
    [Miroir]::Demarre($v.coffre.R, $true); Start-Sleep 3; Dismount-DiskImage $disque | Out-Null; $null = [Miroir]::Arrete(); $finis = [Miroir]::Finis
    for ($i = 0; $i -lt 20 -and [Luks]::Liste() -ne '0'; $i++) { Start-Sleep -Milliseconds 500 }; Verifie 'arrache : tous les volumes logiques partent' ([Luks]::Liste() -eq '0') ([Luks]::Liste())
    $n = Attache2; $dev = [Luks]::Volume($n, 17); $quoi = @(@('coupe', [Luks]::Volume($n, 16)), @('coffre', "$dev|$($noms.coffre)"), @('deux', "$dev|$($noms.deux)")); OuvreLvm; $l = @(Ouverts)
    foreach ($q in 'coupe', 'coffre', 'deux') {
        $o = $l | Where-Object Id -eq $noms[$q]; $r = $o.R; Verifie "$q : rouvert apres l'arrachage" $r; if (-not $r) { continue }
        $s = Pareil "${r}h\" "$t\lvm-$q\"; Verifie "$q : relu intact" ($s -eq '') $s
        if ($q -eq 'coffre') { $p = [Miroir]::Perdus($r, $finis); Verifie "$q : les derniers des $finis fichiers finis sont la" ($finis -gt 5 -and $p -like '0 absents et 0 faux*') $p }
        $x = $r.Substring(0, 2); $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$q : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
        [IO.File]::WriteAllLines("$src\windows-$q.txt", [Luks]::Sommes($r), (New-Object Text.UTF8Encoding $false))
    }
    FermeTout; Verifie 'la description de LVM n''a pas change' ([Luks]::Brut($n, 17, 0, 1MB) -eq $entete)
}

Note '[luks] retrait propre du disque : Windows attend la reponse du driver'
# La question que pose "Retirer le peripherique en toute securite"
$id = (Get-CimInstance Win32_DiskDrive -Filter "Index=$n").PNPDeviceID; $c = $cas | Where-Object P -eq 2; $r = OuvreLuks 2 $c.Mdp $true
$f = [IO.File]::OpenRead("${r}gros"); $null = $f.ReadByte()
$k = [Luks]::Brut($n, 2, 0, 1MB); Verifie 'ouvert : personne d''autre n''ouvre la partition chiffree' ($k -eq 'erreur 32') $k
$k = [Luks]::Retire($id); Verifie 'fichier ouvert : le disque reste' ($k -like '23 *') $k; Note "         $k"
Verifie 'fichier ouvert : il se lit encore' ([Luks]::Liste() -eq '1' -and $(try { $f.Position = 5MB; $f.ReadByte() -ge 0 } catch { $false })) ([Luks]::Liste()); $f.Close()
$k = [Luks]::Retire($id); Note "         $k"; Start-Sleep 1
Verifie 'rien d''ouvert : le volume se ferme et le disque part' ($k -like '0 *' -and [Luks]::Liste() -eq '0' -and -not (Test-Path $r)) "$k $([Luks]::Liste())"
Dismount-DiskImage $disque | Out-Null
$o = Lance 'sc.exe' @('query', 'rfsd'); Verifie 'le driver tient' ($o -match 'RUNNING') $o
