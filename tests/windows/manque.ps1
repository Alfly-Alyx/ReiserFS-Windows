# La memoire manque au driver, au hasard (Driver Verifier, faible memoire), pendant des ecritures, des vidages et des demontages.
# Un refus est permis ; ce qui a ete accepte et vide doit rester, et le volume doit s'ecrire apres. Ce qui a ete accepte sans
# vidage, ou par une projection, doit rester apres un demontage propre. ASCII seulement.
. "$here\taille-outils.ps1"
Add-Type -TypeDefinition @'
using System; using System.IO; using System.IO.MemoryMappedFiles; using System.Collections.Generic; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Manque {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int ni, byte[] o, int no, out int r, IntPtr v);
  static Dictionary<string, int> sur = new Dictionary<string, int>(), attend = new Dictionary<string, int>(); static Random g = new Random(3);
  public static int Acceptes, Refuses; public static string Dernier = "";
  static byte[] Contenu(int k) { var b = new byte[1 + k * 7919 % 300000]; new Random(k).NextBytes(b); return b; }
  // Une operation refusee laisse le fichier inconnu : il n'est plus compare
  public static void Travaille(string r, int tour, int combien) { for (int i = 0; i < combien; i++) { string n = "m" + g.Next(150); int k = tour * 1000 + i + 1; bool efface = g.Next(5) == 0 && (sur.ContainsKey(n) || attend.ContainsKey(n)); int mode = g.Next(4); sur.Remove(n); attend.Remove(n);
      try { if (efface) File.Delete(r + n); else { var b = Contenu(k);
        if (mode == 3) { using (var f = new FileStream(r + n, FileMode.Create, FileAccess.ReadWrite, FileShare.Read, 4096)) using (var m = MemoryMappedFile.CreateFromFile(f, null, b.Length, MemoryMappedFileAccess.ReadWrite, null, HandleInheritability.None, true)) using (var v = m.CreateViewAccessor(0, b.Length)) v.WriteArray(0, b, 0, b.Length); }
        else using (var f = new FileStream(r + n, FileMode.Create, FileAccess.Write, FileShare.Read, 4096)) { f.Write(b, 0, b.Length); if (mode < 2) f.Flush(true); }
        if (mode < 2) sur[n] = k; else attend[n] = k; } Acceptes++; } catch (Exception e) { Refuses++; Dernier = e.Message; } } }
  public static int Combien() { return sur.Count; }  public static int EnAttente() { return attend.Count; }
  // Un disque retire sans demontage perd le droit de ne pas perdre ce qui n'etait pas vide
  public static void Oublie() { attend.Clear(); }
  public static string Relit(string r) { int faux = 0; string un = ""; foreach (var d in new[] { sur, attend }) { string c = Compare(r, d, ref faux); if (un == "") un = c; } return faux == 0 ? "" : faux + " fichiers faux, dont " + un; }
  static string Compare(string r, Dictionary<string, int> d, ref int faux) { string un = ""; foreach (var p in d) { string c = Un(r, p); if (c != "") { faux++; if (un == "") un = (d == attend ? "sans vidage, " : "vide, ") + c; } } return un; }
  static string Un(string r, KeyValuePair<string, int> p) { { try { var a = File.ReadAllBytes(r + p.Key); var b = Contenu(p.Value); if (a.Length != b.Length) return p.Key + " : " + a.Length + " octets, attendu " + b.Length; for (int i = 0; i < a.Length; i++) if (a[i] != b[i]) return p.Key + " : different a " + i; } catch (Exception e) { return p.Key + " : " + e.Message; } } return ""; }
  public static int Demonte(string v) { int n; using (var h = CreateFileW(@"\\.\" + v, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { if (h.IsInvalid) return Marshal.GetLastWin32Error(); for (int i = 0; i < 20; i++) { if (DeviceIoControl(h, 0x90018, null, 0, null, 0, out n, IntPtr.Zero)) return DeviceIoControl(h, 0x90020, null, 0, null, 0, out n, IntPtr.Zero) ? 0 : Marshal.GetLastWin32Error(); System.Threading.Thread.Sleep(100); } return Marshal.GetLastWin32Error(); } }
}
'@
function Faible($oui) { $null = Lance 'verifier.exe' @('/volatile', '/flags', $(if ($oui) { '0x9af' } else { '0x9ab' })); Note "         faible memoire $oui : $((& verifier.exe /query | Where-Object { $_ -match 'Faults|low resources' }) -join ' ; ')" }
Note '[manque de memoire]'
$f = "$t\manque.vhdx"; $null = Diskpart "create vdisk file=$f maximum=300 type=expandable", 'attach vdisk', 'convert gpt', 'create partition primary', 'assign letter=V'
Start-Sleep 2; $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend
# Driver Verifier ne refuse rien pendant les 8 premieres minutes de Windows
while ($true) { $age = ((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).TotalMinutes; Note "         Windows a demarre il y a $([Math]::Round($age, 1)) minutes"; if ($age -gt 8.5) { break }; Start-Sleep 45 }
foreach ($tour in 1..6) {
    Faible $true; [Manque]::Travaille($r, $tour, 250)
    $k = 'pas demande'; if ($tour % 3 -eq 1) { $k = [Manque]::Demonte($x) } elseif ($tour % 3 -eq 2) { Dismount-DiskImage $f | Out-Null; $k = 'detache' }
    if ($tour % 3 -eq 2) { [Manque]::Oublie() }
    Faible $false; if ($tour % 3 -eq 0) { $k = [Manque]::Demonte($x) }; if ($tour % 3 -eq 2) { Start-Sleep 1; $null = Mount-DiskImage $f }; Attend
    Note "         tour $tour, demontage : $k ; $([Manque]::Acceptes) acceptees, $([Manque]::Refuses) refusees ($([Manque]::Dernier)), $([Manque]::Combien()) fichiers vides et $([Manque]::EnAttente()) sans vidage compares"
    $c = [Manque]::Relit($r); Verifie "manque de memoire, tour $tour : tout ce qui a ete accepte est la" ($c -eq '') $c
    $c = try { [IO.File]::WriteAllText("${r}apres", "tour $tour"); [IO.File]::ReadAllText("${r}apres") } catch { "$_" }; Verifie "manque de memoire, tour $tour : le volume s'ecrit" ($c -eq "tour $tour") $c
}
Verifie 'manque de memoire : des operations acceptees et des refus' ([Manque]::Acceptes -gt 100 -and [Manque]::Refuses -gt 10) "$([Manque]::Acceptes), $([Manque]::Refuses)"
$c = Fsck; Verifie 'manque de memoire : reiserfsck' ($c -eq '') $c; Dismount-DiskImage $f | Out-Null; Start-Sleep 1; $null = Mount-DiskImage $f; Attend; $c = [Manque]::Relit($r); Verifie 'manque de memoire : rebranche' ($c -eq '') $c; Dismount-DiskImage $f | Out-Null; Remove-Item $f
