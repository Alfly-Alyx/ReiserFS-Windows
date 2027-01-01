# Ce que le driver garde de la memoire du noyau, compte par etiquette. ASCII seulement.
# Rfsd et EXT2 sont celles du driver ; les autres peuvent grossir a cause de lui (demandes, objets) : NTFS sert de temoin.
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Text; using System.Threading; using System.Collections.Generic; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Mem {
  [DllImport("ntdll")] static extern int NtQuerySystemInformation(int c, IntPtr b, int n, out int r);
  // Blocs pris et pas rendus, puis octets, par etiquette
  public static SortedDictionary<string, long[]> Lit() { int n = 1 << 20, r; for (;;) { var b = Marshal.AllocHGlobal(n); try {
      if (NtQuerySystemInformation(22, b, n, out r) < 0) { n *= 2; if (n > 1 << 26) throw new Exception("etiquettes illisibles"); continue; }
      var d = new SortedDictionary<string, long[]>(StringComparer.Ordinal); int k = Marshal.ReadInt32(b); var t = new byte[4];
      for (int i = 0; i < k; i++) { var p = new IntPtr(b.ToInt64() + 8 + 40L * i); Marshal.Copy(p, t, 0, 4); string e = Encoding.ASCII.GetString(t);
        long nb = (long)(uint)(Marshal.ReadInt32(p, 4) - Marshal.ReadInt32(p, 8)) + (uint)(Marshal.ReadInt32(p, 24) - Marshal.ReadInt32(p, 28)), o = Marshal.ReadInt64(p, 16) + Marshal.ReadInt64(p, 32);
        long[] v; if (d.TryGetValue(e, out v)) { v[0] += nb; v[1] += o; } else d[e] = new long[] { nb, o }; }
      return d; } finally { Marshal.FreeHGlobal(b); } } }
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int ni, byte[] o, int no, out int r, IntPtr v);
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool CreateHardLinkW(string n, string e, IntPtr s);
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern byte CreateSymbolicLinkW(string n, string c, uint f);
  public static SafeFileHandle Ouvre(string x, uint partage) { return CreateFileW(@"\\.\" + x, 0x80000000, partage, IntPtr.Zero, 3, 0, IntPtr.Zero); }
  static int Ctl(SafeFileHandle h, uint c) { int n; return DeviceIoControl(h, c, null, 0, null, 0, out n, IntPtr.Zero) ? 0 : Marshal.GetLastWin32Error(); }
  // Demonter, puis remonter a la premiere lecture
  public static string Remonte(string x) { int e = 0; for (int i = 0; i < 40; i++) { using (var h = CreateFileW(@"\\.\" + x, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { if (h.IsInvalid) return "ouverture " + Marshal.GetLastWin32Error();
      e = Ctl(h, 0x90018); if (e == 0) { e = Ctl(h, 0x90020); if (e == 0) break; } } Thread.Sleep(50); }
    if (e != 0) return "demontage " + e; Directory.GetFileSystemEntries(x + "\\"); return ""; }
  static int tour;
  public static string Fichiers(string x) { string d = x + "\\mem\\", c = "..\\mem\\a1"; tour++; Directory.CreateDirectory(d);
    for (int i = 0; i < 12; i++) { var b = new byte[1 + (i * 7919 + tour * 131) % 90000]; b[0] = (byte)i; File.WriteAllBytes(d + "a" + i, b); if (File.ReadAllBytes(d + "a" + i).Length != b.Length) return "a" + i; }
    if (!CreateHardLinkW(d + "dur", d + "a1", IntPtr.Zero)) return "lien " + Marshal.GetLastWin32Error();
    if (CreateSymbolicLinkW(d + "sym", c, 2) == 0) return "symbolique " + Marshal.GetLastWin32Error(); File.ReadAllBytes(d + "sym");
    // Un lien vers un dossier, ouvert avec une barre a la fin et a travers lui : Windows garde de la memoire si le reste du nom lui est mal rendu
    Directory.CreateDirectory(d + "vrai\\bas"); if (CreateSymbolicLinkW(d + "symd", "vrai", 3) == 0) return "symbolique, dossier " + Marshal.GetLastWin32Error();
    for (int i = 0; i < 3; i++) foreach (var q in new[] { "symd\\", "symd", "symd\\bas", "symd\\bas\\", "sym\\" }) using (var h = CreateFileW(d + q, 0x80000000, 7, IntPtr.Zero, 3, 0x02000000, IntPtr.Zero)) if (h.IsInvalid && q != "sym\\") return q + " " + Marshal.GetLastWin32Error();
    Directory.Delete(d + "symd");
    Directory.CreateDirectory(d + "sous\\deux"); File.Move(d + "a2", d + "sous\\deux\\b"); Directory.Move(d + "sous", d + "autre"); File.Delete(d + "a3"); File.Move(d + "a4", d + "a3");
    using (var s = new FileStream(d + "a5", FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite)) { s.Lock(0, 10); s.SetLength(200000); s.Flush(true); s.SetLength(10); s.Unlock(0, 10); }
    using (var m = System.IO.MemoryMappedFiles.MemoryMappedFile.CreateFromFile(d + "a6", FileMode.Open, null, 131072)) using (var v = m.CreateViewAccessor()) v.Write(5000, tour);
    using (var w = new FileSystemWatcher(d)) { w.EnableRaisingEvents = true; File.WriteAllText(d + "vu", "x"); File.SetAttributes(d + "vu", FileAttributes.ReadOnly); File.SetAttributes(d + "vu", FileAttributes.Normal); File.SetLastWriteTime(d + "vu", DateTime.Now.AddDays(-tour % 100)); }
    foreach (var f in Directory.GetFiles(d, "*", SearchOption.AllDirectories)) new FileInfo(f).Length.ToString(); new DriveInfo(x).AvailableFreeSpace.ToString();
    Directory.Delete(d, true); return Directory.Exists(d) ? "dossier reste" : ""; }
  // Tout ce qui suit doit etre refuse. Rend le nombre de refus
  static int Refuse(Action a) { try { a(); return 0; } catch (Exception) { return 1; } }
  public static int Erreurs(string x) { string d = x + "\\err\\"; int n = 0; Directory.CreateDirectory(d + "plein\\x"); File.WriteAllText(d + "f", "abc"); File.WriteAllText(d + "g", "abc");
    n += Refuse(() => File.ReadAllText(d + "absent")); n += Refuse(() => File.WriteAllText(d + "pas\\la\\f", "x")); n += Refuse(() => Directory.Delete(d + "plein")); n += Refuse(() => File.Move(d + "f", d + "g"));
    n += Refuse(() => File.Move(d + "absent", d + "h")); n += Refuse(() => File.ReadAllText(d + "f\\dessous")); n += Refuse(() => File.WriteAllText(d + "plein", "x")); n += Refuse(() => new FileStream(d + "f", FileMode.CreateNew).Close());
    n += Refuse(() => File.WriteAllText(d + new string('n', 256), "x")); n += Refuse(() => Directory.Move(d + "plein", d + "plein\\x\\y"));
    using (var s = new FileStream(d + "f", FileMode.Open, FileAccess.ReadWrite, FileShare.None)) { n += Refuse(() => File.ReadAllText(d + "f")); n += Refuse(() => File.Delete(d + "f")); n += Refuse(() => s.SetLength(1L << 50)); }
    using (var s = new FileStream(d + "f", FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite)) using (var u = new FileStream(d + "f", FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite)) { s.Lock(0, 5); n += Refuse(() => u.Lock(0, 5)); n += Refuse(() => { u.Position = 0; u.WriteByte(1); u.Flush(); }); s.Unlock(0, 5); }
    using (var h = CreateFileW(d + "f", 0xC0000000, 7, IntPtr.Zero, 3, 0, IntPtr.Zero)) { foreach (uint c in new uint[] { 0x900A8, 0x900A4, 0x900AC, 0x9EEE0, 0x94064, 0x90073, 0x980C8 }) if (Ctl(h, c) != 0) n++; }
    using (var h = CreateFileW(@"\\.\" + x, 0x80000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { foreach (uint c in new uint[] { 0x90064, 0x9006F, 0x9EEE0, 0x9FFF0 }) if (Ctl(h, c) != 0) n++; }
    CreateSymbolicLinkW(d + "casse", "nulle\\part", 2); n += Refuse(() => File.ReadAllText(d + "casse")); CreateSymbolicLinkW(d + "rond", "rond", 2); n += Refuse(() => File.ReadAllText(d + "rond"));
    Directory.Delete(d, true); return n; }
  // Ecrire sans fin dans deux fichiers, par le cache, jusqu'au premier refus ; garde : fermer seulement apres Arrete
  static Thread[] ecrit; static volatile bool assez; static int erreurs; static List<FileStream> tenus = new List<FileStream>();
  public static void Commence(string x, int garde) { assez = false; erreurs = 0; ecrit = new Thread[2]; var pret = new CountdownEvent(2);
    for (int k = 0; k < 2; k++) { int q = k; ecrit[k] = new Thread(() => { FileStream s = null; var b = new byte[q == 0 ? 1 << 20 : 5000]; bool dit = false; for (int i = 0; i < b.Length; i += 512) b[i] = 77;
      try { s = new FileStream(x + "\\pendant" + q, FileMode.Create, FileAccess.ReadWrite, FileShare.ReadWrite, 4096); while (!assez) { if (s.Position > 60 << 20) s.Position = 0; s.Write(b, 0, b.Length); if (!dit) { dit = true; pret.Signal(); } } }
      catch (Exception) { Interlocked.Increment(ref erreurs); if (!dit) pret.Signal(); }
      if (s != null) { if (garde != 0) lock (tenus) tenus.Add(s); else Ferme(s); } }); ecrit[k].IsBackground = true; ecrit[k].Start(); } pret.Wait(20000); }
  static void Ferme(FileStream s) { try { s.Dispose(); } catch (Exception) { } try { s.SafeFileHandle.Dispose(); } catch (Exception) { } }
  // Rend le nombre d'ecritures refusees
  public static int Arrete() { Thread.Sleep(300); assez = true; foreach (var f in ecrit) if (!f.Join(60000)) return -1; foreach (var s in tenus) Ferme(s); tenus.Clear(); return erreurs; }
  public static int Prepare() { using (var h = CreateFileW(@"\\.\Rfsd", 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) return h.IsInvalid ? 100000 + Marshal.GetLastWin32Error() : Ctl(h, 0x22A003); }
  public static int Poignees() { return System.Diagnostics.Process.GetProcessById(4).HandleCount; }
}
'@
$script:notre = 'Rfsd', 'EXT2'
function Memoire { $q = $null; for ($i = 0; $i -lt 12; $i++) { Start-Sleep -Milliseconds 700; $m = [Mem]::Lit(); $c = ($notre | ForEach-Object { if ($m[$_]) { $m[$_][0] } else { 0 } }) -join ' '; if ($c -eq $q) { break }; $q = $c }; @{ T = $m; P = [Mem]::Poignees() } }
function Combien($m, $e, $i = 0) { if ($m.T[$e]) { $m.T[$e][$i] } else { 0 } }
# Mise en route, puis deux series de $fois tours : une fuite grossit pendant les deux. Rend les etiquettes qui grossissent, avec les blocs gardes par tour
# Les blocs lances d'ici voient les variables d'ici : des noms que personne d'autre ne prend
function Series($quoi, $fois, $bloc, $chauffe = 5, $admis = 0) {
    $script:souci = ''; $refait = { param($combien) for ($letour = 0; $letour -lt $combien; $letour++) { $rendu1 = try { & $bloc } catch { "exception : $_" }; if ($rendu1 -and -not $script:souci) { $script:souci = "tour $letour : $rendu1" } } }
    $debut = Get-Date; & $refait $chauffe; $a = Memoire; & $refait $fois; $b = Memoire; & $refait $fois; $c = Memoire; if (@($notre | Where-Object { (Combien $c $_) -gt (Combien $b $_) }).Count) { Start-Sleep 15; $c = Memoire }; $duree = [int]((Get-Date) - $debut).TotalSeconds
    $l = foreach ($e in $c.T.Keys) { $u = (Combien $b $e) - (Combien $a $e); $v = (Combien $c $e) - (Combien $b $e); if ($u -ge $fois / 2 -and $v -ge $fois / 2) { '{0} +{1:n1} par tour, {2} octets' -f $e.Trim(), ($v / $fois), ((Combien $c $e 1) - (Combien $b $e 1)) } }
    $k = foreach ($e in $notre) { '{0} {1} > {2} > {3} blocs, {4} > {5} > {6} octets' -f $e, (Combien $a $e), (Combien $b $e), (Combien $c $e), (Combien $a $e 1), (Combien $b $e 1), (Combien $c $e 1) }
    Note "  $quoi : 2 x $fois tours en $duree s ; $($k -join ' ; ') ; identifiants du noyau $($a.P) > $($b.P) > $($c.P) ; IoFc $(Combien $a 'IoFc') > $(Combien $b 'IoFc') > $(Combien $c 'IoFc') blocs"
    if ($l) { Note "         grossissent : $($l -join ' | ')" }
    $script:fuite = @($notre | Where-Object { (Combien $c $_) - (Combien $b $_) -ge [Math]::Max(2, $fois / 4) -and (Combien $b $_) -ge (Combien $a $_) }) -join ' '
    $script:iofc = (Combien $c 'IoFc') - (Combien $b 'IoFc'); $script:parTour = [Math]::Max(0, [Math]::Min($c.P - $b.P, $b.P - $a.P) / $fois); $script:garde = $script:parTour - $admis -ge 0.5; $script:grossit = @($l)
}
function Fuit($quoi, $fois, $bloc, $chauffe = 5, $admis = 0) {      # $admis : identifiants que Windows garde par tour sans nous
    Series $quoi $fois $bloc $chauffe $admis
    Verifie "$quoi : les operations passent" ($script:souci -eq '') $script:souci; Verifie "$quoi : le driver rend sa memoire" ($script:fuite -eq '') $script:fuite; Verifie "$quoi : IoFc ne grossit pas" ($script:iofc -lt $fois / 2) $script:iofc; Verifie "$quoi : pas d'identifiant garde" (-not $script:garde) "$($script:parTour) par tour, temoin $admis"
}
