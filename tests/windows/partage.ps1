# Le volume partage sur le reseau, vu de la meme machine : ecrire, allonger, raccourcir, renommer, supprimer, relire
# par le partage et sur place.  NTFS passe d'abord par le meme chemin : il dit ce que la machine permet. ASCII seulement.
. "$here\taille-outils.ps1"
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Threading; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Partage {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool WriteFile(SafeFileHandle h, IntPtr b, int n, out int f, ref NativeOverlapped o);
  [DllImport("kernel32", SetLastError=true)] static extern bool ReadFile(SafeFileHandle h, IntPtr b, int n, out int f, ref NativeOverlapped o);
  [DllImport("kernel32")] static extern IntPtr VirtualAlloc(IntPtr a, IntPtr n, uint t, uint p);
  [DllImport("kernel32")] static extern bool VirtualFree(IntPtr a, IntPtr n, uint t);
  static byte[] Octets(int g, int n) { var b = new byte[n]; new Random(g).NextBytes(b); return b; }
  static string Pareil(byte[] a, byte[] b) { if (a.Length != b.Length) return "longueur " + b.Length + " au lieu de " + a.Length; for (int i = 0; i < a.Length; i++) if (a[i] != b[i]) return "octet " + i; return ""; }
  static string Relit(string n, byte[] v) { try { byte[] b; using (var f = new FileStream(n, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) { b = new byte[f.Length]; int k = 0, l; while (k < b.Length && (l = f.Read(b, k, b.Length - k)) > 0) k += l; } string e = Pareil(v, b); return e == "" ? "" : n + " : " + e; } catch (Exception x) { return n + " : " + x.Message; } }
  static int Passe(SafeFileHandle h, bool ecrit, byte[] v, int morceau, out int erreur) { IntPtr p = VirtualAlloc(IntPtr.Zero, (IntPtr)morceau, 0x3000, 4); int fait = 0; erreur = 0;
    while (fait < v.Length) { int n, t = Math.Min(morceau, v.Length - fait); var o = new NativeOverlapped(); o.OffsetLow = fait; if (ecrit) Marshal.Copy(v, fait, p, t);
      if (!(ecrit ? WriteFile(h, p, t, out n, ref o) : ReadFile(h, p, t, out n, ref o)) || n == 0) { erreur = Marshal.GetLastWin32Error(); break; } if (!ecrit) Marshal.Copy(p, v, fait, n); fait += n; }
    VirtualFree(p, IntPtr.Zero, 0x8000); return fait; }
  // Chaque facon d'ouvrir et chaque taille de demande.  Avec un fichier encore ouvert, ecrit sans attendre, le disque a deja tout
  public static string Ecrit(string loin, string ici) { int numero = 0; string s = ""; var noms = new[] { "simple", "tout de suite", "sans cache", "sans cache ni attente" }; var facons = new uint[] { 0, 0x80000000, 0x20000000, 0xA0000000 };
    for (int f = 0; f < 4; f++) foreach (int morceau in new[] { 4096, 65536, 262144, 1048576, 4194304 }) foreach (int taille in f < 2 ? new[] { 1, 5000, 65537, 3000001 } : new[] { 4096, 65536, 5242880 }) {
      string n = "f" + numero, q = noms[f] + ", " + taille + " par " + morceau; var v = Octets(numero++, taille); int e, k;
      using (var h = CreateFileW(loin + n, 0xC0000000, 3, IntPtr.Zero, 2, facons[f], IntPtr.Zero)) { if (h.IsInvalid) return q + " : ouverture " + Marshal.GetLastWin32Error();
        k = Passe(h, true, v, morceau, out e); if (k != taille) { s += q + " : ecrit " + k + ", erreur " + e + "; "; continue; }
        if (f == 3) { string p = Relit(ici + n, v); if (p != "") s += q + ", encore ouvert, sur place : " + p + "; "; }
        if (f >= 2) { var r = new byte[taille]; k = Passe(h, false, r, morceau, out e); string p = k == taille ? Pareil(v, r) : "lu " + k + ", erreur " + e; if (p != "") s += q + ", relu : " + p + "; "; } }
      foreach (var d in new[] { loin, ici }) { string p = Relit(d + n, v); if (p != "") s += q + " : " + p + "; "; } }
    return s; }
  public static string Racine(string loin) { foreach (string n in new[] { loin, loin.TrimEnd('\\') }) using (var h = CreateFileW(n, 0x80, 7, IntPtr.Zero, 3, 0x02000000, IntPtr.Zero)) if (h.IsInvalid) return n + " : erreur " + Marshal.GetLastWin32Error();
    try { File.WriteAllText(loin + "liste", "x"); if (Array.IndexOf(Directory.GetFiles(loin), loin + "liste") < 0) return "liste incomplete"; File.Delete(loin + "liste"); } catch (Exception x) { return "liste : " + x.Message; } return ""; }
  // La meme liste par le reseau et sur place : noms, tailles, dates
  static string Liste(string d) { var l = new System.Collections.Generic.List<string>(); foreach (var i in new DirectoryInfo(d).GetFileSystemInfos()) if (i.Name.IndexOf("System Volume") < 0 && i.Name.IndexOf("RECYCLE") < 0) l.Add(i.Name + " " + (i is FileInfo ? ((FileInfo)i).Length : -1) + " " + i.LastWriteTimeUtc.ToString("s")); l.Sort(string.CompareOrdinal); return string.Join("|", l.ToArray()); }
  public static string Listes(string loin, string ici) { Directory.CreateDirectory(ici + "noms"); for (int i = 0; i < 1200; i++) File.WriteAllText(ici + @"noms\n" + i + new string('x', i % 90), new string('y', i % 50)); string s = ""; foreach (var q in new[] { "", "noms" }) { string a = Liste(loin + q), b = Liste(ici + q); if (a != b) s += "'" + q + "' : " + a.Split('|').Length + " noms, sur place " + b.Split('|').Length + " ; "; } if (Directory.GetFiles(loin + "noms", "n77*").Length != Directory.GetFiles(ici + "noms", "n77*").Length) s += "avec un modele ; "; return s; }
  public static string Change(string loin, string ici) { string s = ""; var v = Octets(900, 3000000); File.WriteAllBytes(loin + "c", v);
    using (var f = new FileStream(loin + "c", FileMode.Open, FileAccess.ReadWrite, FileShare.Read, 1)) { f.Position = 1000001; f.Write(v, 0, 700000); Array.Copy(v, 0, v, 1000001, 700000); f.SetLength(2000003); Array.Resize(ref v, 2000003); f.SetLength(2600000); Array.Resize(ref v, 2600000);
      f.Position = f.Length; f.Write(v, 5, 300000); int l = v.Length; Array.Resize(ref v, l + 300000); Array.Copy(v, 5, v, l, 300000); f.Flush(true); string p = Relit(ici + "c", v); if (p != "") s += "encore ouvert : " + p + "; "; }
    foreach (var d in new[] { loin, ici }) s += Relit(d + "c", v);
    Directory.CreateDirectory(loin + "d\\e"); File.Move(loin + "c", loin + "d\\e\\C2"); Directory.Move(loin + "d", loin + "D3"); s += Relit(ici + "D3\\e\\C2", v); File.SetLastWriteTimeUtc(loin + "D3\\e\\C2", new DateTime(2011, 2, 3, 4, 5, 6, DateTimeKind.Utc));
    if (File.GetLastWriteTimeUtc(ici + "D3\\e\\C2").Year != 2011) s += "date; "; File.Copy(loin + "D3\\e\\C2", loin + "copie"); s += Relit(ici + "copie", v); File.Delete(loin + "copie"); if (File.Exists(ici + "copie")) s += "pas supprime; "; return s; }
  // Par le reseau : un dossier qui contient des fichiers est refuse, puis supprime avec eux
  public static string Supprime(string loin, string ici) { string s = ""; Directory.CreateDirectory(loin + @"vide\sous"); for (int i = 0; i < 60; i++) File.WriteAllText(loin + @"vide\sous\" + i, "z"); try { Directory.Delete(loin + @"vide\sous", false); s += "dossier plein supprime ; "; } catch (IOException) { } Directory.Delete(loin + "vide", true); if (Directory.Exists(ici + "vide")) s += "encore la ; "; return s; }
  // 15 Mio ecrits, ferme, rouvert aussitot pour lire et changer : relu par le reseau, puis sur place, a chaque fois
  public static string Grand(string loin, string ici) { string s = ""; for (int k = 0; k < 12 && s == ""; k++) { string n = "grand" + k % 3; var v = Octets(5000 + k, 15 << 20); int pas = new[] { 65536, 1 << 20, 15 << 20, 4096 }[k % 4];
      using (var f = new FileStream(loin + n, FileMode.Create, FileAccess.Write, FileShare.None, 1)) for (int i = 0; i < v.Length; i += pas) f.Write(v, i, pas);
      using (var f = new FileStream(loin + n, FileMode.Open, FileAccess.ReadWrite, FileShare.Read, 1)) { var r = new byte[v.Length]; int i = 0, l; while (i < r.Length && (l = f.Read(r, i, Math.Min(r.Length - i, 1 << 20))) > 0) i += l; string p = i == r.Length ? Pareil(v, r) : "lu " + i; if (p != "") s += "tour " + k + ", rouvert : " + p + " ; "; f.Position = 7000001; f.Write(v, 0, 900000); Array.Copy(v, 0, v, 7000001, 900000); }
      foreach (var d in new[] { loin, ici }) { string p = Relit(d + n, v); if (p != "") s += "tour " + k + " : " + p + " ; "; } } return s; }
  // Ecrire sans cache dans un fichier que le cache vient de garder, ferme : Windows lache alors l'ancien objet au milieu de
  // l'ecriture. Pendant ce temps, d'autres creent et suppriment des dossiers. Personne ne doit rester fige
  public static string Lache(string ici) { string s = ""; int tours = 0, autres = 0; bool fin = false; var v = new object(); var fils = new Thread[8]; for (int i = 0; i < 8; i++) { int g = i; fils[i] = new Thread(() => { try { IntPtr p = VirtualAlloc(IntPtr.Zero, (IntPtr)65536, 0x3000, 4); for (int k = 0; !fin; k++) {
        if (g >= 4) { string q = ici + "u" + g + "_" + k % 20; Directory.CreateDirectory(q); Directory.Delete(q); Interlocked.Increment(ref autres); continue; }
        string n = ici + "l" + g + "_" + k % 5; var b = Octets(g * 1000 + k, 65536 * (1 + k % 3) + 100); File.WriteAllBytes(n, b); int f; var o = new NativeOverlapped(); Marshal.Copy(b, 100, p, 65536); Array.Copy(b, 100, b, 0, 65536);
        using (var h = CreateFileW(n, 0xC0000000, 3, IntPtr.Zero, 3, 0x20000000, IntPtr.Zero)) if (h.IsInvalid || !WriteFile(h, p, 65536, out f, ref o)) throw new Exception("erreur " + Marshal.GetLastWin32Error());
        string e = Relit(n, b); if (e != "") throw new Exception(e); Interlocked.Increment(ref tours); } } catch (Exception x) { lock (v) s += x.Message + " ; "; } }); fils[i].IsBackground = true; fils[i].Start(); }
    Thread.Sleep(30000); fin = true; int figes = 0; foreach (var f in fils) if (!f.Join(figes == 0 ? 60000 : 100)) figes++; Dit = tours + " ecritures, " + autres + " dossiers"; return s + (figes > 0 ? figes + " programmes figes" : ""); }
  public static string Dit = "";
  // Quatre programmes, chacun son fichier, et un cinquieme ecrit sur place en meme temps
  public static string Ensemble(string loin, string ici) { string s = ""; var v = new object(); var fils = new Thread[5]; for (int i = 0; i < 5; i++) { int g = i; fils[i] = new Thread(() => { string e = ""; try { for (int k = 0; k < 12 && e == ""; k++) { var b = Octets(g * 100 + k, 1 + (k * 7919 + g) % 9 * 300000); string n = "e" + g + "_" + k % 3; File.WriteAllBytes((g == 4 ? ici : loin) + n, b); e = Relit((g == 4 ? loin : ici) + n, b); } } catch (Exception x) { e = x.Message; } lock (v) s += e; }); fils[i].Start(); }
    foreach (var f in fils) if (!f.Join(120000)) return s + " fige"; return s; }
  static System.Collections.Generic.SortedDictionary<string, string> vu = new System.Collections.Generic.SortedDictionary<string, string>();
  public static string Retient(string d) { vu.Clear(); var l = new System.Collections.Generic.List<string>(Directory.GetFiles(d)); foreach (var q in Directory.GetDirectories(d)) if (q.IndexOf("System Volume") < 0 && q.IndexOf("RECYCLE") < 0) l.AddRange(Directory.GetFiles(q, "*", SearchOption.AllDirectories)); foreach (var n in l) using (var h = System.Security.Cryptography.SHA256.Create()) vu[n] = Convert.ToBase64String(h.ComputeHash(File.ReadAllBytes(n))); return vu.Count + " fichiers"; }
  public static string Compare() { string s = ""; foreach (var p in vu) try { using (var h = System.Security.Cryptography.SHA256.Create()) if (Convert.ToBase64String(h.ComputeHash(File.ReadAllBytes(p.Key))) != p.Value) s += p.Key + " faux; "; } catch (Exception x) { s += p.Key + " " + x.Message + "; "; } return s; }
}
'@
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
// Ouvrir depuis un objet deja ouvert : le meme avec un nom vide, ou un nom cherche dans ce qui n'est pas un dossier
public static class Relatif {
  [StructLayout(LayoutKind.Sequential)] struct Nom { public ushort L, M; public IntPtr B; }
  [StructLayout(LayoutKind.Sequential)] struct Attributs { public int Taille; public IntPtr Racine, Nom; public uint A; public IntPtr D, Q; }
  [DllImport("ntdll")] static extern uint NtCreateFile(out IntPtr h, uint acces, ref Attributs a, IntPtr[] io, IntPtr t, uint fa, uint partage, uint disposition, uint options, IntPtr ea, uint n);
  [DllImport("kernel32")] static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool CreateHardLinkW(string n, string o, IntPtr s);
  static uint Ouvre(string de, string nom, uint acces, uint disposition, uint options) { using (var h = CreateFileW(de, de.StartsWith(@"\\.\") ? 0x80000000 : 0x80, 7, IntPtr.Zero, 3, 0x02000000, IntPtr.Zero)) { if (h.IsInvalid) throw new Exception(de + " : erreur " + Marshal.GetLastWin32Error());
      IntPtr t = Marshal.StringToHGlobalUni(nom), u = Marshal.AllocHGlobal(16), r; Marshal.StructureToPtr(new Nom { L = (ushort)(nom.Length * 2), M = (ushort)(nom.Length * 2), B = t }, u, false);
      var a = new Attributs { Taille = Marshal.SizeOf(typeof(Attributs)), Racine = h.DangerousGetHandle(), Nom = u, A = 0x40 }; var io = new IntPtr[2];
      uint s = NtCreateFile(out r, acces | 0x100000, ref a, io, IntPtr.Zero, 0x80, 7, disposition, options | 0x20, IntPtr.Zero, 0); if (s == 0) CloseHandle(r); Marshal.FreeHGlobal(u); Marshal.FreeHGlobal(t); return s; } }
  public static string Dit = "";
  public static string Essaie(string r) { string s = ""; Dit = ""; string volume = @"\\.\" + r.Substring(0, 2), d = r + "rel", f = d + @"\f", un = d + @"\un", deux = d + @"\deux"; Directory.CreateDirectory(d); File.WriteAllText(f, "x"); File.WriteAllText(un, "xy"); if (!CreateHardLinkW(deux, un, IntPtr.Zero)) return "lien : " + Marshal.GetLastWin32Error();
    foreach (var de in new[] { r, d, f, volume }) { uint k = Ouvre(de, "", 0x80, 1, 0); Dit += de + " '' " + k.ToString("x") + " ; "; if (k != 0 && de != volume) s += de + ", nom vide : " + k.ToString("x") + " ; "; }
    if (Ouvre(d, "f", 0x80, 1, 0) != 0) s += "nom dans le dossier ; ";
    foreach (var de in new[] { volume, f }) foreach (var n in new[] { "f", "rel", @"rel\f", @"\", @"\rel" }) foreach (uint q in new uint[] { 1, 3 }) { uint k = Ouvre(de, n, 0x80, q, 0); Dit += de + " '" + n + "' " + k.ToString("x") + " ; "; if (k < 0x80000000) s += de + ", '" + n + "' : " + k.ToString("x") + " ; "; }
    foreach (var n in new[] { @"\", @"\rel" }) { uint k = Ouvre(d, n, 0x80, 1, 0); Dit += "dossier '" + n + "' " + k.ToString("x") + " ; "; if (k < 0x80000000) s += "dossier, '" + n + "' : " + k.ToString("x") + " ; "; }
    { uint k = Ouvre(deux, "", 0x10000, 1, 0x1000); if (k != 0) s += "supprimer par un nom vide : " + k.ToString("x") + " ; "; if (File.Exists(deux)) s += "le nom ouvert existe encore ; "; if (!File.Exists(un) || File.ReadAllText(un) != "xy") s += "l'autre nom est perdu ; "; }
    return s; }
}
'@
$f = "$t\partage.vhdx"; Start-Service LanmanServer, LanmanWorkstation
foreach ($s in 'NTFS', 'ReiserFS') {
    if (Test-Path $f) { Dismount-DiskImage $f | Out-Null; Remove-Item $f }
    $null = Diskpart "create vdisk file=$f maximum=500 type=expandable", 'attach vdisk', 'convert gpt', 'create partition primary', 'format fs=ntfs quick', 'assign letter=V'; Start-Sleep 2
    if ($s -eq 'ReiserFS') { $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend }
    Note "[partage] $s : $([Vol]::Systeme($r))"
    $c = try { [Relatif]::Essaie($r) } catch { "$($_.Exception.InnerException)" }; Verifie "$s : ouvrir depuis un objet deja ouvert" ($c -eq '') $c; Note "         $([Relatif]::Dit)"
    $c = [Partage]::Lache($r); Verifie "$s : ecrire sans cache ce que le cache gardait, pendant que d'autres creent" ($c -eq '') "$c, $([Partage]::Dit)"; Note "         $([Partage]::Dit)"
    # La racine du volume, puis un dossier : deux partages a la fois
    $null = New-Item -ItemType Directory "${r}dossier partage"
    foreach ($ou in @("rfsd$s", $r, $r, 'racine'), @("rfsd$s dossier", "${r}dossier partage", "${r}dossier partage\", 'dossier')) {
        $nom, $chemin, $ici, $quoi = $ou; $l = "\\localhost\$nom\"
        Essaie "$s partage, $quoi : ouvrir le partage" { $null = New-SmbShare -Name $nom -Path $chemin -FullAccess 'Everyone' -ErrorAction Stop; if (-not (Test-Path $l)) { throw 'pas de dossier' } }
        $c = [Partage]::Racine($l); Verifie "$s partage, $quoi : s'ouvre et se liste" ($c -eq '') $c
        foreach ($q in 'Ecrit', 'Change', 'Ensemble', 'Listes', 'Supprime', 'Grand') { $c = try { [Partage]::$q($l, $ici) } catch { "$(if ($_.Exception.InnerException) { $_.Exception.InnerException } else { $_ })" }; Verifie "$s partage, $quoi : $q" ($c -eq '') $c }
    }
    Note "         $([Partage]::Retient($r))"; $null = Remove-SmbShare "rfsd$s", "rfsd$s dossier" -Force
    Dismount-DiskImage $f | Out-Null; Start-Sleep 1; $null = Mount-DiskImage $f; Start-Sleep 3
    if (-not (Test-Path $r)) { $null = Diskpart "select vdisk file=$f", 'select partition 1', 'assign letter=V'; Start-Sleep 2 }
    $c = [Partage]::Compare(); Verifie "$s partage, rebranche : tous les fichiers sont identiques" ($c -eq '') $c
    if ($s -eq 'ReiserFS') { $c = Fsck; Verifie 'ReiserFS partage : reiserfsck' ($c -eq '') $c } }
Dismount-DiskImage $f | Out-Null; Remove-Item $f
