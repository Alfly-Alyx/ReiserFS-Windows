using System; using System.IO; using System.Threading; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
// Des ecritures sans arret, dont chaque secteur commence par ANCIEN : il se reconnait s'il arrive sur un autre disque.
public static class Charge {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int ni, byte[] o, int no, out int r, IntPtr v);
  // Sans cela, Windows demande dans une fenetre de remettre l'ancien disque, et le programme attend un clic qui ne vient jamais
  [DllImport("kernel32")] static extern uint SetErrorMode(uint m); static Charge() { SetErrorMode(1); }
  static volatile bool fin; static Thread[] fils; static int ecrits, refus; static string premier;
  static byte[] Ancien(int n, int k) { var b = new byte[n]; for (int i = 0; i < n; i++) b[i] = (byte) (i * 31 + k); var m = System.Text.Encoding.ASCII.GetBytes("ANCIEN"); for (int i = 0; i + m.Length <= n; i += 512) Array.Copy(m, 0, b, i, m.Length); return b; }
  public static void Commence(string r, int combien) { fin = false; ecrits = refus = lus = autres = 0; premier = ""; fils = new Thread[combien + 1]; Lecteur(r + "temoin", combien);
    for (int t = 0; t < combien; t++) { int u = t; fils[t] = new Thread(() => { var g = new Random(u + 1); string d = r + "ancien" + u + "\\";
      for (int k = 0; !fin; k++) { try { Directory.CreateDirectory(d); string f = d + "ancien" + g.Next(40);
          if (g.Next(5) == 0) File.Delete(f); else using (var s = new FileStream(f, FileMode.OpenOrCreate, FileAccess.Write, FileShare.Read, 1)) { var b = Ancien(1 + g.Next(4) * g.Next(60000), k); if (g.Next(2) == 0) s.Position = s.Length; if (s.Length > 600000) s.SetLength(0); s.Write(b, 0, b.Length); if (g.Next(4) == 0) s.Flush(true); }
          Interlocked.Increment(ref ecrits); } catch (Exception e) { if (Interlocked.Increment(ref refus) == 1) premier = e.Message; Thread.Sleep(20); } } }); fils[t].IsBackground = true; fils[t].Start(); } }
  // Un fichier ouvert avant l'echange, lu sans cache : apres, une erreur ou les bonnes donnees, jamais celles de l'autre disque
  [DllImport("kernel32", SetLastError=true)] static extern bool ReadFile(SafeFileHandle h, IntPtr p, int n, out int f, ref NativeOverlapped o);
  [DllImport("kernel32")] static extern IntPtr VirtualAlloc(IntPtr a, IntPtr n, uint t, uint p);
  static int lus, autres;
  static void Lecteur(string n, int t) { var b = Ancien(1 << 20, 7); using (var s = new FileStream(n, FileMode.Create)) { s.Write(b, 0, b.Length); s.Flush(true); } var h = CreateFileW(n, 0x80000000, 3, IntPtr.Zero, 3, 0x20000000, IntPtr.Zero);
    fils[t] = new Thread(() => { var g = new Random(99); var a = new byte[65536]; var p = VirtualAlloc(IntPtr.Zero, (IntPtr) 65536, 0x3000, 4); while (!fin) { int o = g.Next(16) * 65536, f; var v = new NativeOverlapped(); v.OffsetLow = o;
        if (!ReadFile(h, p, 65536, out f, ref v) || f != 65536) { Thread.Sleep(20); continue; } Marshal.Copy(p, a, 0, 65536); bool bon = true; for (int i = 0; bon && i < 65536; i++) bon = a[i] == b[o + i]; if (bon) lus++; else autres++; Thread.Sleep(2); } h.Close(); }); fils[t].IsBackground = true; fils[t].Start(); }
  public static string Ou() { return ecrits + " ecritures, " + refus + " refus " + premier; }
  public static string Finit() { fin = true; int reste = 0; foreach (var f in fils) if (!f.Join(60000)) reste++; return Ou() + " ; lectures : " + lus + ", fausses : " + autres + " ; fils bloques : " + reste; }
  // L'etat du noyau pendant qu'il tourne, pour le debogueur de Windows
  [StructLayout(LayoutKind.Sequential)] struct Ctl { public uint Version, Code; public IntPtr A, B, D, E, Fichier, Arret; public uint Options, Pages; }
  [DllImport("ntdll")] static extern int NtSystemDebugControl(int c, ref Ctl i, int n, IntPtr o, int m, out int r);
  [DllImport("ntdll")] static extern int RtlAdjustPrivilege(int p, bool e, bool t, out bool a);
  public static string Image(string f) { bool a; int r; RtlAdjustPrivilege(20, true, false, out a); using (var s = new FileStream(f, FileMode.Create, FileAccess.ReadWrite, FileShare.None, 4096, FileOptions.WriteThrough)) { var c = new Ctl(); c.Version = 1; c.Code = 0x161; c.Fichier = s.SafeFileHandle.DangerousGetHandle(); return NtSystemDebugControl(37, ref c, Marshal.SizeOf(typeof(Ctl)), IntPtr.Zero, 0, out r).ToString("x") + " " + s.Length; } }
  static byte[] Neuf(int k) { var b = new byte[k < 1000 ? 1 + k * 7919 % 200000 : 3000000]; new Random(k).NextBytes(b); return b; }
  public static string Remplit(string r, int n) { Directory.CreateDirectory(r + "neuf"); for (int k = 0; k < n; k++) using (var s = new FileStream(r + "neuf\\neuf" + k, FileMode.Create)) { var b = Neuf(k); s.Write(b, 0, b.Length); s.Flush(true); } return "ok"; }
  // Des fichiers laisses au cache, sur un disque qui refuse leurs ecritures ; puis une lecture sans cache, et un verrou du volume
  // Un fichier dont l'ecriture a ete refusee au programme n'a pas a etre juste : il est compte a part
  static System.Collections.Generic.List<int> dit = new System.Collections.Generic.List<int>();
  static string Dits() { return string.Join(" ", dit.ConvertAll(k => k.ToString()).ToArray()); }
  public static string Promet(string r, int n, int m = 0) { Directory.CreateDirectory(r + "neuf"); dit.Clear(); string lecture = "", verrou;
    for (int k = m; k < m + n; k++) try { File.WriteAllBytes(r + "neuf\\neuf" + k, Neuf(k)); } catch (IOException) { dit.Add(k); }
    var p = VirtualAlloc(IntPtr.Zero, (IntPtr) 4096, 0x3000, 4); var a = new byte[4096]; int justes = 0, fausses = 0, permises = 0, refusees = 0, f;
    for (int k = m; k < m + n; k++) { var b = Neuf(k); if (b.Length < 4096) continue; var v = new NativeOverlapped(); using (var h = CreateFileW(r + "neuf\\neuf" + k, 0x80000000, 3, IntPtr.Zero, 3, 0x20000000, IntPtr.Zero)) {
        if (h.IsInvalid || !ReadFile(h, p, 4096, out f, ref v) || f != 4096) { refusees++; lecture = Marshal.GetLastWin32Error().ToString(); continue; } Marshal.Copy(p, a, 0, 4096); bool bon = true; for (int i = 0; bon && i < 4096; i++) bon = a[i] == b[i]; if (bon) justes++; else if (dit.Contains(k)) permises++; else fausses++; } }
    using (var h = CreateFileW(@"\\.\" + r.Substring(0, 2), 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) verrou = h.IsInvalid ? "ouverture " + Marshal.GetLastWin32Error() : DeviceIoControl(h, 0x90018, null, 0, null, 0, out f, IntPtr.Zero) ? "pris" : "refuse " + Marshal.GetLastWin32Error();
    return "erreurs dites " + dit.Count + " (" + Dits() + "), dont lues fausses " + permises + ", lectures justes " + justes + ", refusees " + refusees + " " + lecture + ", fausses " + fausses + ", verrou " + verrou; }
  // Le disque accepte de nouveau : tout ce qui attendait y va
  public static string Vide(string r, int n, int m = 0) { string s = ""; for (int k = m; k < m + n; k++) for (int i = 0; i < 2; i++) try { using (var f = new FileStream(r + "neuf\\neuf" + k, FileMode.Open, FileAccess.ReadWrite)) f.Flush(true); } catch (Exception e) { if (i == 1) s += k + " " + e.Message + " "; } return s == "" ? "ok" : s; }
  public static string Relit(string r, int n, int m = 0) { int faux = 0, permis = 0; string un = ""; for (int k = m; k < m + n; k++) { try { var a = File.ReadAllBytes(r + "neuf\\neuf" + k); var b = Neuf(k); bool bon = a.Length == b.Length; for (int i = 0; bon && i < a.Length; i++) bon = a[i] == b[i]; if (!bon && dit.Contains(k)) permis++; else if (!bon) { faux++; un = "contenu de " + k; } } catch (Exception e) { if (dit.Contains(k)) permis++; else { faux++; un = k + " " + e.Message; } } }
    return faux == 0 ? (permis == 0 ? "ok" : "ok, sauf " + permis + " dont l'ecriture avait ete refusee") : faux + " faux, " + un + " ; noms : " + Noms(r); }
  static string Noms(string r) { try { return string.Join(",", Directory.GetFileSystemEntries(r)); } catch (Exception e) { return e.Message; } }
  public static string Demonte(string v) { int n; using (var h = CreateFileW(@"\\.\" + v, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) { if (h.IsInvalid) return "erreur " + Marshal.GetLastWin32Error(); for (int i = 0; i < 50; i++) { if (DeviceIoControl(h, 0x90018, null, 0, null, 0, out n, IntPtr.Zero)) return DeviceIoControl(h, 0x90020, null, 0, null, 0, out n, IntPtr.Zero) ? "ok" : "erreur " + Marshal.GetLastWin32Error(); Thread.Sleep(100); } return "verrou refuse"; } }
}
