# Ce que le pilote dit d'un volume a Windows. ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Etat {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, IntPtr i, int il, ref uint o, int ol, out int n, IntPtr z);
  static uint Demande(string nom, uint drapeaux, int place, out int erreur) { using (var h = CreateFileW(nom, 0x80000000, 7, IntPtr.Zero, 3, drapeaux, IntPtr.Zero)) {
    uint o = 0; int n; erreur = h.IsInvalid ? Marshal.GetLastWin32Error() : DeviceIoControl(h, 0x90078, IntPtr.Zero, 0, ref o, place, out n, IntPtr.Zero) ? 0 : Marshal.GetLastWin32Error(); return o; } }
  public static string Volume(string x) { int e; uint o = Demande(@"\\.\" + x, 0, 4, out e); return e != 0 ? "erreur " + e : o.ToString(); }      // FSCTL_IS_VOLUME_DIRTY
  public static int Dossier(string p) { int e; Demande(p, 0x02000000, 4, out e); return e; }
  public static int Court(string x) { int e; Demande(@"\\.\" + x, 0, 2, out e); return e; }

  // Les evenements du volume, comme les recevrait un programme qui propose de reparer
  delegate uint Rappel(IntPtr h, IntPtr c, int action, IntPtr d, uint n);
  [DllImport("cfgmgr32")] static extern int CM_Register_Notification(IntPtr filtre, IntPtr c, Rappel r, out IntPtr h);
  [DllImport("cfgmgr32")] static extern int CM_Unregister_Notification(IntPtr h);
  static Rappel garde = Recoit; static IntPtr inscrit; static SafeFileHandle volume; public static volatile int Recus; public static string Tous = "";
  static uint Recoit(IntPtr h, IntPtr c, int action, IntPtr d, uint n) {
    Tous += " " + action + (action == 6 ? ":" + (Guid)Marshal.PtrToStructure(new IntPtr(d.ToInt64() + 8), typeof(Guid)) : "");
    if (action == 6 && (Guid)Marshal.PtrToStructure(new IntPtr(d.ToInt64() + 8), typeof(Guid)) == new Guid("799a0960-0a0b-4e03-ad88-2fa7c6ce748a")) Recus++;
    return 0; }
  public static int Ecoute(string x) { Recus = 0; Tous = ""; volume = CreateFileW(@"\\.\" + x, 0x80000000, 7, IntPtr.Zero, 3, 0, IntPtr.Zero); var f = Marshal.AllocHGlobal(416);
    for (int i = 0; i < 416; i += 4) Marshal.WriteInt32(f, i, 0); Marshal.WriteInt32(f, 416); Marshal.WriteInt32(f, 8, 1); Marshal.WriteIntPtr(f, 16, volume.DangerousGetHandle());
    int r = CM_Register_Notification(f, IntPtr.Zero, garde, out inscrit); Marshal.FreeHGlobal(f); return r; }
  public static void Cesse() { if (inscrit != IntPtr.Zero) CM_Unregister_Notification(inscrit); inscrit = IntPtr.Zero; volume.Close(); }
  // 30 dossiers de 60 fichiers : ce qui manque doit etre refuse par une erreur, jamais passe sous silence
  public static int Refus, Muets; public static string Detail = "";
  public static void Lit(string plein) { Refus = Muets = 0; Detail = "";
    string[] D; try { D = Directory.GetDirectories(plein); } catch (IOException e) { Refus++; Detail += " [" + e.Message.Trim() + "]"; D = new string[0]; }
    if (Refus == 0 && D.Length != 30) { if (Directory.GetFiles(plein).Length + D.Length == 30) Refus += 30 - D.Length; else { Muets++; Detail += " " + D.Length + " dossiers"; } }
    foreach (var d in D) { string[] F; try { F = Directory.GetFiles(d); } catch (IOException e) { Refus++; if (Refus < 4) Detail += " [" + e.Message.Trim() + "]"; continue; }
      if (F.Length != 60) { Muets++; Detail += " " + d + " : " + F.Length + " fichiers"; }
      foreach (var f in F) try { if (File.ReadAllText(f).Length != 400) { Muets++; Detail += " " + f + " : contenu"; } }
        catch (FileNotFoundException) { Muets++; Detail += " " + f + " : introuvable"; } catch (IOException e) { Refus++; if (Refus < 4) Detail += " [" + e.Message.Trim() + "]"; } } }
}
'@
