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
  public static string Liste() { using (var h = CreateFileW(@"\\.\Rfsd", 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { var b = new byte[260 * 26]; int n;
    if (h.IsInvalid || !DeviceIoControl(h, 0x222F10, null, 0, b, b.Length, out n, IntPtr.Zero)) return "erreur " + Marshal.GetLastWin32Error(); return (n / 260).ToString(); } }
  // Empreinte d'une partie du disque, telle qu'elle est ecrite
  public static string Brut(int disque, int partition, long debut, long taille) { using (var h = CreateFileW(@"\\?\GLOBALROOT\Device\Harddisk" + disque + @"\Partition" + partition, 0x80000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
    if (h.IsInvalid) return "erreur " + Marshal.GetLastWin32Error(); using (var s = SHA256.Create()) { var b = new byte[1 << 20]; int n; long p, lue = taille;
      SetFilePointerEx(h, debut, out p, 0); while (taille > 0 && ReadFile(h, b, (int)Math.Min(b.Length, taille), out n, IntPtr.Zero) && n > 0) { s.TransformBlock(b, 0, n, b, 0); taille -= n; } if (p != debut || taille == lue) return "rien lu " + Guid.NewGuid(); s.TransformFinalBlock(b, 0, 0); return BitConverter.ToString(s.Hash); } } }
  static void Tous(string d, string nom, List<string> l) { foreach (var e in new DirectoryInfo(d).GetFileSystemInfos()) if (e is DirectoryInfo) Tous(e.FullName, nom + e.Name + "/", l); else using (var s = SHA256.Create()) using (var f = File.OpenRead(e.FullName))
    l.Add(BitConverter.ToString(s.ComputeHash(f)).Replace("-", "").ToLower() + "  " + nom + e.Name); }
  public static string[] Sommes(string d) { var l = new List<string>(); Tous(d, "", l); l.Sort(StringComparer.Ordinal); return l.ToArray(); }
}
'@
function Octets($hexa) { [byte[]]@(for ($i = 0; $i -lt $hexa.Length; $i += 2) { [Convert]::ToByte($hexa.Substring($i, 2), 16) }) }
function Attache2 { $null = Mount-DiskImage $disque -StorageType VHD -Access ReadWrite -NoDriveLetter; Start-Sleep 3; (Get-DiskImage $disque | Get-Disk).Number }
function OuvreLuks($p, $mdp, $lecture) {       # la lettre, ou '' ; le code dans $script:code
    $script:code = [Luks]::Ouvre([Luks]::Volume($n, $p), $mdp, $lecture); $script:nom = [Luks]::Nom
    if ($code) { return '' }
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

foreach ($c in $cas | Where-Object Droits -eq 'ecriture') {
    Note "[luks] $($c.Nom)"
    $entete = if ($c.Nom -like '*luks1*') { 1MB } else { 16MB }; $avant = [Luks]::Brut($n, $c.P, 0, $entete)
    $r = OuvreLuks $c.P $c.Mdp $false; Verifie "$($c.Nom) : ouvert" ($r -and $code -eq 0) "$code $([Luks]::Erreur)"; if (-not $r) { continue }
    if (Test-Path "$src\sommes-$($c.P).txt") { Verifie "$($c.Nom) : contenu de Linux" (Pareils @([IO.File]::ReadAllLines("$src\sommes-$($c.P).txt")) @([Luks]::Sommes($r))) }
    $m = "$t\luks$($c.P)"; $null = New-Item -ItemType Directory $m, "${r}h" -Force
    Essaie "$($c.Nom) : operations au hasard" { Note "         $([Miroir]::Hasard("${r}h\", "$m\", 20 + $c.P, 250))" }
    $null = [Luks]::Ferme($nom, $false); $r = OuvreLuks $c.P $c.Mdp $false; $s = Pareil "${r}h\" "$m\"; Verifie "$($c.Nom) : relu apres un nouveau deverrouillage" ($s -eq '') $s
    # Arrache pendant une ecriture : ce que Windows a dit ecrit doit rester
    [Miroir]::Demarre("${r}", $true); Start-Sleep 3; Dismount-DiskImage $disque | Out-Null; $null = [Miroir]::Arrete(); $finis = [Miroir]::Finis
    for ($i = 0; $i -lt 20 -and [Luks]::Liste() -ne '0'; $i++) { Start-Sleep -Milliseconds 500 }
    $n = Attache2; $r = OuvreLuks $c.P $c.Mdp $false; Verifie "$($c.Nom) : rouvert apres l'arrachage" $r "$code $([Luks]::Erreur)"; if (-not $r) { continue }
    $p = [Miroir]::Perdus($r, $finis); Verifie "$($c.Nom) : les derniers des $finis fichiers finis sont la" ($finis -gt 5 -and $p -like '0 absents et 0 faux*') $p
    $s = Pareil "${r}h\" "$m\"; Verifie "$($c.Nom) : le reste est intact" ($s -eq '') $s
    $x = $r.Substring(0, 2); $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$($c.Nom) : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    # Ce que Linux doit retrouver
    [IO.File]::WriteAllLines("$src\windows-$($c.P).txt", [Luks]::Sommes($r), (New-Object Text.UTF8Encoding $false))
    $k = [Luks]::Ferme($nom, $false); Verifie "$($c.Nom) : verrouille" ($k -eq 0) "$k $([Luks]::Erreur)"
    Verifie "$($c.Nom) : l'en-tete LUKS n'a pas change" ([Luks]::Brut($n, $c.P, 0, $entete) -eq $avant)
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
