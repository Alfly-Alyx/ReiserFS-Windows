# Changer la taille d'un volume ReiserFS monte : commun aux essais taille*.ps1. ASCII seulement.
$outils = "$t\outils"; if (-not (Test-Path "$outils\mkreiserfs.exe")) { & "$root\outils\windows\build.ps1" -Out $outils | Out-Null }
$x = 'V:'; $r = 'V:\'; $dp = "$t\dp.txt"
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Text; using System.Threading; using System.Collections.Generic; using System.Security.Cryptography; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Proto {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int ni, byte[] o, int no, out int r, IntPtr v);
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool CreateHardLinkW(string n, string e, IntPtr s);
  public static volatile int Etapes; public static int Repos; public static uint Deplaces; public static volatile string Etat = "";
  // Le volume a Mo mega-octets ; 0 : toute la partition. Rend "" ou l'erreur
  public static string Taille(string v, int mo) { Etat = "en cours"; Etapes = 0; var b = new byte[96]; BitConverter.GetBytes(4).CopyTo(b, 0); BitConverter.GetBytes((uint)(mo * 256)).CopyTo(b, 40); int n;
    using (var h = CreateFileW(@"\\.\" + v, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { if (h.IsInvalid) return Etat = "ouverture " + Marshal.GetLastWin32Error();
      while (BitConverter.ToInt32(b, 8) == 0) { if (!DeviceIoControl(h, 0x9EEE0, b, 96, b, 96, out n, IntPtr.Zero)) return Etat = "erreur " + Marshal.GetLastWin32Error() + " a l'etape " + Etapes; Etapes++; Deplaces = BitConverter.ToUInt32(b, 80); if (Repos > 0) Thread.Sleep(Repos); } }
    return Etat = ""; }
  static Thread fil; public static void Lance(string v, int mo) { Etat = "en cours"; fil = new Thread(() => Taille(v, mo)); fil.Start(); } public static bool Fini(int ms) { return fil.Join(ms); }
  // IOCTL_DISK_GROW_PARTITION, negatif pour reduire
  public static int Partition(int disque, int partition, long octets) { using (var h = CreateFileW(@"\\.\PhysicalDrive" + disque, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
    var b = new byte[16]; BitConverter.GetBytes(partition).CopyTo(b, 0); BitConverter.GetBytes(octets).CopyTo(b, 8); int n; return !h.IsInvalid && DeviceIoControl(h, 0x7C0D0, b, 16, null, 0, out n, IntPtr.Zero) ? 0 : Marshal.GetLastWin32Error(); } }
  public static long Longueur(string v) { using (var h = CreateFileW(@"\\.\" + v, 0x80000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { int n; var b = new byte[8]; return !h.IsInvalid && DeviceIoControl(h, 0x7405C, null, 0, b, 8, out n, IntPtr.Zero) ? BitConverter.ToInt64(b, 0) : -Marshal.GetLastWin32Error(); } }
  // Taille ReiserFS ecrite dans le superbloc, en Mo
  public static double Volume(string v) { using (var h = CreateFileW(@"\\.\" + v, 0x80000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { if (h.IsInvalid) return -1; var b = new byte[4096]; using (var f = new FileStream(h, FileAccess.Read, 4096)) { f.Position = 65536; f.Read(b, 0, 4096); } return BitConverter.ToUInt32(b, 0) / 256.0; } }

  static SortedDictionary<string, string> attendu = new SortedDictionary<string, string>(StringComparer.Ordinal);
  static byte[] Octets(int g, int n) { var b = new byte[n]; new Random(g).NextBytes(b); return b; }
  static string Somme(byte[] b) { using (var s = SHA256.Create()) return Convert.ToBase64String(s.ComputeHash(b)); }
  public static void Fichier(string d, string nom, int g, int n) { var b = Octets(g, n); File.WriteAllBytes(d + nom, b); attendu[nom] = Somme(b); }
  // Petits fichiers, dossiers, liens physiques, puis de grands fichiers jusqu'a ce qu'il reste `reste` Mo ; ensuite, la plupart sont effaces
  public static string Remplit(string d, int reste, int garde) { attendu.Clear(); var i = new DriveInfo(d);
    for (int k = 0; k < 30; k++) { Directory.CreateDirectory(d + "d" + k); for (int j = 0; j < 40; j++) Fichier(d, "d" + k + "\\petit" + j, k * 40 + j, 1 + (k * 40 + j) * 37 % 9000); }
    for (int k = 0; k < 20; k++) { string n = "lien" + k, e = "d" + k + "\\petit3"; if (!CreateHardLinkW(d + n, d + e, IntPtr.Zero)) return "lien " + Marshal.GetLastWin32Error(); attendu[n] = attendu[e]; }
    int g = 0; while (i.AvailableFreeSpace > (reste + 4L) << 20) { Fichier(d, "grand" + g, 5000 + g, 3000000 + g); g++; }
    // garde fichiers, repartis dans tout le volume : il y en a aussi a la fin
    for (int k = 0; k < g; k++) if (k % Math.Max(1, g / garde) != 0) { File.Delete(d + "grand" + k); attendu.Remove("grand" + k); }
    return attendu.Count + " fichiers, " + (i.AvailableFreeSpace >> 20) + " Mo libres sur " + (i.TotalSize >> 20); }
  public static string Relit(string d) { int faux = 0, absents = 0; string premier = ""; foreach (var p in attendu) { try { if (Somme(File.ReadAllBytes(d + p.Key)) != p.Value) { faux++; if (premier == "") premier = p.Key; } } catch (Exception e) { absents++; if (premier == "") premier = p.Key + " " + e.Message; } }
    return faux == 0 && absents == 0 ? "" : faux + " faux et " + absents + " illisibles sur " + attendu.Count + " : " + premier; }
  // Pendant le changement de taille : ecrit, relit et efface sans arret
  static Thread autre; static volatile bool arret; public static int Tours; public static string Erreur;
  public static void Travaille(string d) { arret = false; Tours = 0; Erreur = ""; autre = new Thread(() => { try { for (int k = 0; !arret; k++) { var b = Octets(k, 1 + k * 7919 % 400000); string n = d + "travail" + k % 25; File.WriteAllBytes(n, b); if (Somme(File.ReadAllBytes(n)) != Somme(b)) { Erreur = "relu faux : " + n; return; } if (k % 3 == 0) File.Delete(n); Tours++; } } catch (Exception e) { Erreur = e.Message; } }); autre.Start(); }
  public static string Cesse(string d) { arret = true; autre.Join(20000); for (int k = 0; k < 25; k++) try { File.Delete(d + "travail" + k); } catch { } return Erreur; }
}
'@
function Diskpart($lignes) { [IO.File]::WriteAllText($dp, ($lignes -join "`r`n") + "`r`n"); Lance 'diskpart.exe' @('/s', $dp) }
function Attend { for ($i = 0; $i -lt 20 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep -Milliseconds 500 } }
function Fsck { $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); if ($LASTEXITCODE) { "$LASTEXITCODE $((("$o" -split '[\r\n]+') | Where-Object { $_ -match 'vpf|bad|Zero|corrupt|rror' } | Select-Object -First 5) -join ' / ')" } else { '' } }
function Controle($quoi, $mo) {
    $c = [Proto]::Relit($r); Verifie "$quoi : tous les fichiers sont identiques" ($c -eq '') $c
    $v = [Proto]::Volume($x); $w = (New-Object IO.DriveInfo 'V').TotalSize / 1MB; Verifie "$quoi : taille $mo Mo" ([Math]::Abs($v - $mo) -lt 0.1 -and $w -eq $v) "superbloc $v, annonce $w"
    $c = Fsck; Verifie "$quoi : reiserfsck" ($c -eq '') $c
}
# Notre commande. $code recoit son code de sortie
function Taille($option) { $script:dit = Lance "$outils\rfsdopt.exe" @($x, "/SIZE$option"); $script:code = $LASTEXITCODE; Note "         $(($dit -split '[\r\n]+' | Where-Object { $_ }) -join ' | ')" }
function Tailles { Taille ''; if ($dit -match '(\d+) M[Bo]\D+(\d+) M[Bo]\D+(\d+) M[Bo]') { [int]$Matches[1]; [int]$Matches[2]; [int]$Matches[3] } }
