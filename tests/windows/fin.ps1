# Un fichier raccourci au milieu d'une page, puis rallonge : ce qui suit l'ancienne fin se lit comme des zeros, par le cache,
# sans lui, et apres un nouveau branchement. Six programmes a la fois ; NTFS comme temoin. ASCII seulement.
. "$here\taille-outils.ps1"
Add-Type -TypeDefinition @'
using System; using System.IO; using System.IO.MemoryMappedFiles; using System.Threading; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Bout {
  const int Fils = 6, Noms = 40; static byte[][] attendu; public static int Tours; static volatile string premier; static int faux;
  static void Dit(string s) { Interlocked.Increment(ref faux); if (premier == null) premier = s; }
  static string Ecart(byte[] v, byte[] b, int fin) { if (v.Length != b.Length) return b.Length + " octets, attendu " + v.Length; for (int i = 0; i < v.Length; i++) if (v[i] != b[i]) return "octet " + i + (v[i] == 0 ? ", ancien contenu" : ", contenu faux") + ", derniere fin " + fin; return ""; }
  static byte[] Lit(FileStream f) { f.Position = 0; var b = new byte[f.Length]; int k = 0, l; while (k < b.Length && (l = f.Read(b, k, b.Length - k)) > 0) k += l; return b; }
  static DateTime limite; static volatile bool fini;
  // Un autre programme ouvre, lit et ferme les memes fichiers : le cache et la carte du fichier vont et viennent pendant les changements
  static void Gene(string d, int fil) { var g = new Random(fil + 5); var b = new byte[9000]; while (!fini) { try { using (var f = new FileStream(d + "b" + g.Next(Fils * Noms), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) { f.Read(b, 0, b.Length); } } catch { } } }
  static void Un(string d, int fil, int combien) { var g = new Random(fil + 77); string suite = ""; try { for (int i = 0; i < combien && DateTime.Now < limite; i++) { int q = fil * Noms + g.Next(Noms); string n = d + "b" + q; var v = attendu[q] ?? new byte[0]; suite = ""; int fin = 0;
      using (var f = new FileStream(n, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.ReadWrite, 1)) {
        if (v.Length == 0 || g.Next(3) == 0) { v = new byte[1 + g.Next(g.Next(2) == 0 ? 3000 : 40000)]; for (int k = 0; k < v.Length; k++) v[k] = (byte)(1 + (k + i) % 251); f.SetLength(0); f.Position = 0; f.Write(v, 0, v.Length); suite += "ecrit " + v.Length; }
        for (int t = 1 + g.Next(3); t > 0; t--) {
          fin = v.Length < 2 ? v.Length : g.Next(1, v.Length); f.SetLength(fin); Array.Resize(ref v, fin); suite += ", coupe " + fin; if (g.Next(4) == 0) Lit(f); if (g.Next(6) == 0) f.Flush(true);
          int grand = fin + 1 + g.Next(g.Next(2) == 0 ? 2000 : 20000); int genre = g.Next(4); suite += ", " + new[] { "fin", "fin", "ecrit plus loin", "projete" }[genre] + " " + grand;
          if (genre < 2) { f.SetLength(grand); Array.Resize(ref v, grand); }
          else if (genre == 2) { f.Position = grand; f.Write(new byte[] { 9, 9, 9 }, 0, 3); Array.Resize(ref v, grand + 3); v[grand] = v[grand + 1] = v[grand + 2] = 9; }
          else { using (var m = MemoryMappedFile.CreateFromFile(f, null, grand, MemoryMappedFileAccess.ReadWrite, null, HandleInheritability.None, true)) using (var w = m.CreateViewAccessor(0, grand)) { w.Write(grand - 1, (byte)8); } Array.Resize(ref v, grand); v[grand - 1] = 8; }
          string e = Ecart(v, Lit(f), fin); if (e != "") { Dit("b" + q + " tour " + i + " (" + suite + ") : " + e); v = Lit(f); } } }
      attendu[q] = v; Interlocked.Increment(ref Tours); } } catch (Exception x) { Dit("fil " + fil + " (" + suite + ") : " + x.Message); } }
  public static string Travaille(string d, int combien) { attendu = new byte[Fils * Noms][]; Tours = faux = 0; premier = null; var t = new Thread[Fils]; fini = false; limite = DateTime.Now.AddSeconds(90); var u = new Thread[2]; for (int i = 0; i < 2; i++) { int g = i; u[i] = new Thread(() => Gene(d, g)); u[i].IsBackground = true; u[i].Start(); }
    for (int i = 0; i < Fils; i++) { int g = i; t[i] = new Thread(() => Un(d, g, combien)); t[i].IsBackground = true; t[i].Start(); } foreach (var f in t) if (!f.Join(125000)) { fini = true; return "fige, " + premier; } fini = true; foreach (var f in u) if (!f.Join(20000)) return "lecteur fige, " + premier; return faux == 0 ? "" : faux + " lectures fausses, " + premier; }
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool ReadFile(SafeFileHandle h, IntPtr b, int n, out int f, IntPtr o);
  [DllImport("kernel32")] static extern IntPtr VirtualAlloc(IntPtr a, IntPtr n, uint t, uint p);
  // sans : sans le cache
  public static string Relit(string d, bool sans) { IntPtr p = VirtualAlloc(IntPtr.Zero, (IntPtr)65536, 0x3000, 4); int mauvais = 0; string un = ""; for (int q = 0; q < attendu.Length; q++) if (attendu[q] != null) { string e; try { byte[] b; if (!sans) b = File.ReadAllBytes(d + "b" + q); else using (var h = CreateFileW(d + "b" + q, 0x80000000, 7, IntPtr.Zero, 3, 0x20000000, IntPtr.Zero)) { var m = new MemoryStream(); int n; var c = new byte[65536]; while (ReadFile(h, p, 65536, out n, IntPtr.Zero) && n > 0) { Marshal.Copy(p, c, 0, n); m.Write(c, 0, n); } b = m.ToArray(); } e = Ecart(attendu[q], b, 0); } catch (Exception x) { e = x.Message; }
      if (e != "") { mauvais++; if (un == "") un = "b" + q + " : " + e; } } return mauvais == 0 ? "" : mauvais + " fichiers faux, " + un; }
  // Rallonge sans rien ecrire, garde ouvert plus longtemps qu'une validation, puis ferme ; pour la moitie, un lecteur ferme le dernier
  public static void Tailles(string d) { var f = new FileStream[20]; var l = new FileStream[20]; for (int i = 0; i < 20; i++) { f[i] = new FileStream(d + "taille" + i, FileMode.Create, FileAccess.ReadWrite, FileShare.ReadWrite, 1); f[i].Write(new byte[100 + i * 301], 0, 100 + i * 301); if (i % 4 > 1) f[i].Flush(true); f[i].SetLength(169144 + i * 777); if (i % 2 == 1) l[i] = new FileStream(d + "taille" + i, FileMode.Open, FileAccess.Read, FileShare.ReadWrite); }
    Thread.Sleep(3000); foreach (var x in f) x.Dispose(); foreach (var x in l) if (x != null) x.Dispose(); }
  public static string TaillesVues(string d) { string s = ""; for (int i = 0; i < 20; i++) { long n = new FileInfo(d + "taille" + i).Length; if (n != 169144 + i * 777) s += "taille" + i + " : " + n + ", attendu " + (169144 + i * 777) + " ; "; } return s; }
  // Une projection ecrit dans la derniere page, apres la fin : ce que le systeme de fichiers doit en faire n'est pas dit, NTFS repond
  public static int Apres(string d) { int vus = 0; for (int i = 0; i < 40; i++) { int fin = 100 + i * 301; using (var f = new FileStream(d + "apres" + i, FileMode.Create, FileAccess.ReadWrite, FileShare.ReadWrite, 1)) { f.Write(new byte[fin], 0, fin); using (var m = MemoryMappedFile.CreateFromFile(f, null, 0, MemoryMappedFileAccess.ReadWrite, null, HandleInheritability.None, true)) using (var w = m.CreateViewAccessor(0, 0)) { long bout = Math.Min((long)w.Capacity, (fin / 4096 + 1) * 4096L); for (long k = fin; k < bout; k++) w.Write(k, (byte)7); } f.SetLength(fin + 9000); foreach (var b in Lit(f)) if (b != 0) { vus++; break; } } } return vus; }
}
'@
$f = "$t\fin.vhdx"; $pa = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters'; $avant = (Get-ItemProperty $pa).SyncOnClose; $apresNtfs = 0
foreach ($s in 'NTFS', 'ReiserFS, interne', 'ReiserFS, USB') {
    if (Test-Path $f) { Dismount-DiskImage $f | Out-Null; Remove-Item $f }
    $null = New-ItemProperty $pa SyncOnClose -PropertyType DWord -Value ([int]($s -like '*USB')) -Force
    $null = Diskpart "create vdisk file=$f maximum=300 type=expandable", 'attach vdisk', 'convert gpt', 'create partition primary', 'format fs=ntfs quick', 'assign letter=V'; Start-Sleep 2
    if ($s -ne 'NTFS') { $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend }
    Note "[raccourci puis rallonge] $s : $([Vol]::Systeme($r))"
    $c = [Bout]::Travaille($r, $(if ($s -like '*USB') { 250 } else { 1500 })); Note "         $([Bout]::Tours) fichiers changes"; Verifie "$s : des zeros apres l'ancienne fin" ($c -eq '' -and [Bout]::Tours -gt 1000) $c
    $c = [Bout]::Relit($r, $true); Verifie "$s : relu sans le cache" ($c -eq '') $c; $c = [Bout]::Relit($r, $false); Verifie "$s : relu par le cache" ($c -eq '') $c
    $k = [Bout]::Apres($r); Note "         ecrit apres la fin par une projection, puis rallonge : vu $k fois sur 40"; if ($s -eq 'NTFS') { $apresNtfs = $k } else { Verifie "$s : pas plus visible qu'avec NTFS" ($k -le $apresNtfs) "$k, NTFS $apresNtfs" }
    [Bout]::Tailles($r); Dismount-DiskImage $f | Out-Null; Start-Sleep 1; $null = Mount-DiskImage $f; Start-Sleep 3
    if (-not (Test-Path $r)) { $null = Diskpart "select vdisk file=$f", 'select partition 1', 'assign letter=V'; Start-Sleep 2 }
    $c = try { [Bout]::TaillesVues($r) } catch { "$_" }; Verifie "$s, rebranche : rallonge sans rien ecrire, la taille reste" ($c -eq '') $c
    $c = [Bout]::Relit($r, $false); Verifie "$s, rebranche : relu" ($c -eq '') $c; if ($s -ne 'NTFS') { $c = Fsck; Verifie "$s : reiserfsck" ($c -eq '') $c } }
$null = New-ItemProperty $pa SyncOnClose -PropertyType DWord -Value ([int]$avant) -Force; Dismount-DiskImage $f | Out-Null; Remove-Item $f
