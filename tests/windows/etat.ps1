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
  static Rappel garde = Recoit; static IntPtr inscrit; static SafeFileHandle volume; public static volatile int Recus;
  static uint Recoit(IntPtr h, IntPtr c, int action, IntPtr d, uint n) {
    if (action == 7 && (Guid)Marshal.PtrToStructure(new IntPtr(d.ToInt64() + 8), typeof(Guid)) == new Guid("799a0960-0a0b-4e03-ad88-2fa7c6ce748a")) Recus++;
    return 0; }
  public static int Ecoute(string x) { Recus = 0; volume = CreateFileW(@"\\.\" + x, 0x80000000, 7, IntPtr.Zero, 3, 0, IntPtr.Zero); var f = Marshal.AllocHGlobal(416);
    for (int i = 0; i < 416; i += 4) Marshal.WriteInt32(f, i, 0); Marshal.WriteInt32(f, 416); Marshal.WriteInt32(f, 8, 1); Marshal.WriteIntPtr(f, 16, volume.DangerousGetHandle());
    int r = CM_Register_Notification(f, IntPtr.Zero, garde, out inscrit); Marshal.FreeHGlobal(f); return r; }
  public static void Cesse() { if (inscrit != IntPtr.Zero) CM_Unregister_Notification(inscrit); inscrit = IntPtr.Zero; volume.Close(); }
  public static int LitTout(string d) { int n = 0; try { foreach (var e in Directory.GetFileSystemEntries(d)) { if (Directory.Exists(e)) n += LitTout(e); else try { File.ReadAllBytes(e); } catch (Exception) { n++; } } } catch (Exception) { n++; } return n; }
}
'@
