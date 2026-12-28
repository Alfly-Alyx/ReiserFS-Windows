# Photographie le noyau pendant qu'il tourne, et la lit avec le debogueur de Windows. ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices;
public static class Noyau {
  [StructLayout(LayoutKind.Sequential)] struct C { public uint Version, Code; public IntPtr A, B, D, E, Fichier, Arret; public uint Options, Pages; }
  [DllImport("ntdll")] static extern int NtSystemDebugControl(int c, ref C i, int n, IntPtr o, int m, out int r);
  [DllImport("ntdll")] static extern int RtlAdjustPrivilege(int p, bool e, bool t, out bool a);
  public static string Image(string f) {
    bool a; int r; RtlAdjustPrivilege(20, true, false, out a);
    using (var s = new FileStream(f, FileMode.Create, FileAccess.ReadWrite, FileShare.None, 4096, FileOptions.WriteThrough)) {
      var c = new C(); c.Version = 1; c.Code = 0x161; c.Fichier = s.SafeFileHandle.DangerousGetHandle();
      return NtSystemDebugControl(37, ref c, Marshal.SizeOf(typeof(C)), IntPtr.Zero, 0, out r).ToString("x");
    }
  }
}
'@
function Kd($commandes, $secondes) {
    $kd = "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\kd.exe"
    @($commandes) + 'q' | Set-Content "$t\kd.cmd" -Encoding ASCII
    $k = Start-Process $kd -PassThru -WindowStyle Hidden -RedirectStandardOutput "$t\kd-sortie.txt" -ArgumentList "-z $t\noyau.dmp -y srv*$t\sym*https://msdl.microsoft.com/download/symbols;$t\pilote -cf $t\kd.cmd"
    if (-not $k.WaitForExit(1000 * $secondes)) { $k.Kill() }
    $l = @(Get-Content "$t\kd-sortie.txt"); $n = [array]::IndexOf($l, 'DEBUT'); if ($n -ge 0) { $l[($n + 1)..($l.Count - 1)] } else { $l | Select-Object -Last 30 }
}
