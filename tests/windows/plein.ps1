# Volume BitLocker rempli jusqu'au bout, puis verrouille, deverrouille et relu en entier, plusieurs fois. Lance par bitlocker.ps1. ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Collections.Generic;
public static class Plein {
  static byte[] Octets(int i, int n) { var b = new byte[n]; new Random(i).NextBytes(b); return b; }
  public static SortedDictionary<int, int> Tailles = new SortedDictionary<int, int>(); public static string Fin = "";
  // De grands fichiers, puis de plus en plus petits, jusqu'a ce qu'il n'y ait plus de place
  public static void Remplit(string d) { int i = Tailles.Count == 0 ? 0 : 1000 * (1 + Max() / 1000);
    foreach (int n in new[] { 1000003, 100003, 10007, 1009 }) for (int k = 0; k < 900; k++, i++) {
      try { using (var f = new FileStream(d + "p" + i, FileMode.CreateNew)) { var b = Octets(i, n); f.Write(b, 0, n); f.Flush(true); } Tailles[i] = n; }
      catch (Exception e) { Fin = n + " octets : " + e.Message; try { File.Delete(d + "p" + i); } catch { } i++; break; } } }
  static int Max() { int m = 0; foreach (var k in Tailles.Keys) m = k; return m; }
  public static void Efface(string d, int combien) { var l = new List<int>(Tailles.Keys); for (int j = 0; j < combien; j++) { int i = l[j * l.Count / combien]; File.Delete(d + "p" + i); Tailles.Remove(i); } }
  public static string Relit(string d) { int faux = 0, erreurs = 0; string premier = "";
    foreach (var p in Tailles) { try { var a = File.ReadAllBytes(d + "p" + p.Key); var b = Octets(p.Key, p.Value); int j = 0; while (j < a.Length && j < b.Length && a[j] == b[j]) j++;
        if (a.Length != b.Length || j < b.Length) { faux++; if (premier == "") premier = "p" + p.Key + " octet " + j + " sur " + p.Value; } }
      catch (Exception e) { erreurs++; if (premier == "") premier = "p" + p.Key + " : " + e.Message; } }
    return faux + " faux et " + erreurs + " illisibles sur " + Tailles.Count + (premier == "" ? "" : ", " + premier); }
}
'@
# Tout ce qu'on sait du volume a cet instant
function Etape($quoi) {
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    $s = [Vol]::Systeme($r); Verifie "$quoi : monte" ($s -like '*RFSD*') $s
    $avant = "$zones"; Zones $d; if ("$zones" -ne $avant) { Note "         LES ZONES ONT CHANGE, avant : $avant" }
    $f = Fve; Note "         fichiers de BitLocker : '$f'"
    Get-ChildItem "${r}System Volume Information" -Force -ErrorAction SilentlyContinue | ForEach-Object { Note "           $($_.Name) $($_.Length) : $((& fsutil.exe file queryextents $_.FullName 2>&1 | Out-String) -replace '\s+', ' ')" }
    $c = Reserves; Verifie "$quoi : zones reservees" ($c -like '50 sur 50*') $c
    $c = [Plein]::Relit("${r}plein\"); Verifie "$quoi : tout se relit" ($c -like '0 faux et 0 illisibles*' -and [Plein]::Tailles.Count -gt 50) $c; Note "         $c"
    $c = [Etat]::Volume($x); Verifie "$quoi : pas dit abime" ($c -eq '0') $c
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$quoi : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
}
Note "         $((Get-CimInstance Win32_OperatingSystem).Caption) $([Environment]::OSVersion.Version)"
$d = "$t\plein.vhdx"; $dp = "$t\dp.txt"
$s = Chiffre $d 400; Verifie 'volume chiffre par BitLocker' ($s -like 'FullyEncrypted*') $s
if ($s -like 'FullyEncrypted*') {
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); $c = Reserves; Verifie 'zones reservees au formatage' ($c -like '50 sur 50*') "$c $o"
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    $null = New-Item -ItemType Directory "${r}plein"; [Plein]::Remplit("${r}plein\"); Note "         $([Plein]::Tailles.Count) fichiers, puis $([Plein]::Fin) ; libre : $((New-Object IO.DriveInfo 'V').AvailableFreeSpace)"
    Etape 'rempli'
    foreach ($n in 1..4) {
        $c = Ferme; Verifie "tour $n : verrouille" ($c -eq 0) $c
        if ($n -eq 3) { Dismount-DiskImage $d | Out-Null; Start-Sleep 2; $null = Diskpart "select vdisk file=$d", 'attach vdisk'; Start-Sleep 4 }
        $c = Ouvre $x; Verifie "tour $n : deverrouille" ($c -eq 0) (Verrou)
        Etape "tour $n$(if ($n -eq 3) { ', disque rebranche' })"
        if ($n -eq 2) { [Plein]::Efface("${r}plein\", 12); [Plein]::Remplit("${r}plein\"); Note "         12 fichiers effaces, rempli de nouveau : $([Plein]::Tailles.Count) fichiers, puis $([Plein]::Fin)"; Etape 'rempli de nouveau' }
    }
    Get-WinEvent -FilterHashtable @{ LogName = 'System', 'Microsoft-Windows-BitLocker/BitLocker Management'; Level = 1, 2, 3 } -MaxEvents 200 -ErrorAction SilentlyContinue | Where-Object { $_.ProviderName -like '*BitLocker*' -or $_.ProviderName -in 'Ntfs', 'rfsd', 'disk' } | Select-Object -First 12 | ForEach-Object { Note "         evenement $($_.ProviderName) $($_.Id) : $(("$($_.Message)" -split "`n")[0])" }
    $null = Ferme
}
Dismount-DiskImage $d | Out-Null
