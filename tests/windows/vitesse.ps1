# Vitesses de ReiserFS a cote de NTFS, FAT32 et exFAT, sur le meme disque virtuel, avec les deux reglages de Windows :
# "Meilleures performances" (disque interne) et "Suppression rapide" (disque USB). Lance par ecriture.ps1. ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Diagnostics; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Vit {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int ni, byte[] o, int no, out int r, IntPtr v);
  [DllImport("kernel32", SetLastError=true)] static extern bool ReadFile(SafeFileHandle h, IntPtr b, int n, out int lu, IntPtr o);
  [DllImport("kernel32", SetLastError=true)] static extern bool WriteFile(SafeFileHandle h, IntPtr b, int n, out int lu, IntPtr o);
  [DllImport("kernel32", SetLastError=true)] static extern bool SetFilePointerEx(SafeFileHandle h, long d, out long p, uint m);
  [DllImport("kernel32", SetLastError=true)] static extern bool FlushFileBuffers(SafeFileHandle h);
  [DllImport("kernel32")] static extern IntPtr VirtualAlloc(IntPtr a, IntPtr n, uint t, uint p);
  static IntPtr tampon = VirtualAlloc(IntPtr.Zero, (IntPtr)(1 << 20), 0x3000, 4); static byte[] mega = new byte[1 << 20];
  static Vit() { new Random(7).NextBytes(mega); Marshal.Copy(mega, 0, tampon, mega.Length); }
  static void Faux(string q) { throw new Exception(q + " : erreur " + Marshal.GetLastWin32Error()); }
  static SafeFileHandle Ouvre(string n, uint f = 0) { var h = CreateFileW(n, 0xC0000000, 3, IntPtr.Zero, 3, f, IntPtr.Zero); if (h.IsInvalid) Faux(n); return h; }
  static byte[] Demande(string n, uint code, byte[] i, int no) { using (var h = Ouvre(n)) { var o = new byte[Math.Max(no, 1)]; int r; if (!DeviceIoControl(h, code, i, i == null ? 0 : i.Length, o, no, out r, IntPtr.Zero)) Faux(code.ToString("x")); return o; } }
  public static string Reglage(string disque) { var o = Demande(disque, 0x2D0C14, null, 8); var c = Demande(disque, 0x740D4, null, 24); return "carte retirable " + o[4] + ", carte a chaud " + o[5] + ", disque a chaud " + o[6] + " ; cache du disque en ecriture " + c[3]; }
  public static void Retirable(string disque, bool oui) { var o = Demande(disque, 0x2D0C14, null, 8); o[6] = (byte)(oui ? 1 : 0); Demande(disque, 0x2DCC18, o, 0); }
  // Le systeme de fichiers relit le reglage et perd son cache ; la lettre reste
  public static void Remonte(string volume) { using (var h = Ouvre(volume)) { var o = new byte[1]; int r; for (int i = 0; !DeviceIoControl(h, 0x90018, null, 0, null, 0, out r, IntPtr.Zero); i++) { if (i == 40) Faux("verrou"); System.Threading.Thread.Sleep(100); }
    if (!DeviceIoControl(h, 0x90020, null, 0, null, 0, out r, IntPtr.Zero)) Faux("demontage"); } }
  static void Vide(string volume) { using (var h = Ouvre(volume)) if (!FlushFileBuffers(h)) Faux("vidage"); }
  static double Mo(double octets, Stopwatch s) { return octets / 1e6 / s.Elapsed.TotalSeconds; }
  public static double DisqueLit(string disque, int mo) { using (var h = Ouvre(disque, 0x20000000)) { long p; int n; SetFilePointerEx(h, 64 << 20, out p, 0); var s = Stopwatch.StartNew(); for (int i = 0; i < mo; i++) if (!ReadFile(h, tampon, 1 << 20, out n, IntPtr.Zero)) Faux("disque"); return Mo((double)mo * (1 << 20), s); } }
  public static double EcritGros(string r, int mo) { var s = Stopwatch.StartNew(); using (var f = new FileStream(r + "gros", FileMode.Create, FileAccess.Write, FileShare.None, 1)) { for (int i = 0; i < mo; i++) f.Write(mega, 0, mega.Length); f.Flush(true); } return Mo((double)mo * (1 << 20), s); }
  public static double LitGros(string r) { var b = new byte[1 << 20]; long t = 0; int n; var s = Stopwatch.StartNew(); using (var f = new FileStream(r + "gros", FileMode.Open, FileAccess.Read, FileShare.Read, 1, FileOptions.SequentialScan)) while ((n = f.Read(b, 0, b.Length)) > 0) { t += n; if (b[5] != mega[5]) throw new Exception("contenu"); } return Mo(t, s); }
  // Fichiers par seconde, tout vide sur le disque a la fin
  public static double EcritPetits(string r, string v, int combien) { Directory.CreateDirectory(r + "petits"); var s = Stopwatch.StartNew(); for (int i = 0; i < combien; i++) using (var f = new FileStream(r + "petits\\f" + i, FileMode.Create, FileAccess.Write, FileShare.None, 1)) f.Write(mega, i, 16384); Vide(v); return combien / s.Elapsed.TotalSeconds; }
  public static double LitPetits(string r, int combien) { var s = Stopwatch.StartNew(); for (int i = 0; i < combien; i++) { var b = File.ReadAllBytes(r + "petits\\f" + i); if (b.Length != 16384 || b[100] != mega[i + 100]) throw new Exception("contenu f" + i); } return combien / s.Elapsed.TotalSeconds; }
  public static double EffacePetits(string r, string v, int combien) { var s = Stopwatch.StartNew(); for (int i = 0; i < combien; i++) File.Delete(r + "petits\\f" + i); Vide(v); return combien / s.Elapsed.TotalSeconds; }
  // Blocs de 4 Kio au hasard, un a la fois, sans le cache de Windows : par seconde
  public static double Hasard(string r, bool ecrit, int ms) { using (var h = Ouvre(r + "gros", 0x20000000)) { long t = new FileInfo(r + "gros").Length / 4096, p; int n = 0, k; var a = new Random(3); var s = Stopwatch.StartNew(); while (s.ElapsedMilliseconds < ms) { SetFilePointerEx(h, (long)(a.NextDouble() * t) * 4096, out p, 0); if (!(ecrit ? WriteFile(h, tampon, 4096, out k, IntPtr.Zero) : ReadFile(h, tampon, 4096, out k, IntPtr.Zero))) Faux("hasard"); n++; } if (ecrit) FlushFileBuffers(h); return n / s.Elapsed.TotalSeconds; } }
  static long Ecrits(string disque) { return BitConverter.ToInt64(Demande(disque, 0x70020, null, 88), 8); }
  // Ce que le disque a recu quand un fichier de 1 Mio vient d'etre ferme, puis cinq secondes apres
  public static string Fermeture(string r, string disque) { System.Threading.Thread.Sleep(3000); long a = Ecrits(disque); using (var f = new FileStream(r + "ferme", FileMode.Create, FileAccess.Write, FileShare.None, 1)) for (int i = 0; i < 256; i++) f.Write(mega, i * 4096, 4096); long b = Ecrits(disque); System.Threading.Thread.Sleep(5000); long c = Ecrits(disque); return ((b - a) >> 10) + " Kio a la fermeture, " + ((c - a) >> 10) + " Kio apres 5 s"; }
}
'@
$c = Get-CimInstance Win32_Processor | Select-Object -First 1; Note "[vitesse] $($c.Name), $($c.NumberOfLogicalProcessors) processeurs, $((Get-CimInstance Win32_OperatingSystem).Caption) $([Environment]::OSVersion.Version)"
$f = "$t\vitesse.vhd"; $x = 'V:'; $r = 'V:\'; $v = '\\.\V:'
"create vdisk file=$f maximum=1500 type=fixed`nselect vdisk file=$f`nattach vdisk`ncreate partition primary`nformat fs=ntfs quick`nassign letter=V" | Set-Content "$t\dp.txt"
$o = Lance 'diskpart.exe' @('/s', "$t\dp.txt"); if ($LASTEXITCODE) { $o }
$q = Get-DiskImage $f | Get-Disk; $dis = "\\.\PhysicalDrive$($q.Number)"
Note "         disque virtuel VHD fixe de 1500 Mo, bus $($q.BusType), sur le disque $((Get-Partition -DriveLetter $env:SystemDrive[0] | Get-Disk).FriendlyName) ; antivirus actif : $((Get-MpComputerStatus -ErrorAction SilentlyContinue).RealTimeProtectionEnabled)"
$gros = 256; $petits = 1000; $mesures = @{}
function Garde($cle, $x) { if (-not $mesures.ContainsKey($cle)) { $mesures[$cle] = New-Object Collections.ArrayList }; $null = $mesures[$cle].Add($x) }
$fin = (Get-Date).AddSeconds(420)
for ($tour = 1; $tour -le 3 -and (Get-Date) -lt $fin; $tour++) {
    foreach ($mode in 'interne', 'USB') {
        try { [Vit]::Retirable($dis, $mode -eq 'USB') } catch { Note "         reglage refuse : $_" }
        Note "[tour $tour, $mode] $([Vit]::Reglage($dis)) ; disque seul en lecture $([int][Vit]::DisqueLit($dis, 256)) Mo/s"
        foreach ($fs in 'ReiserFS', 'NTFS', 'FAT32', 'exFAT') {
            if ($fs -eq 'ReiserFS') { $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x) } else { $o = Lance 'format.com' @($x, "/FS:$fs", '/Q', '/Y') }
            $s = [Vol]::Systeme($r); if ($tour -eq 1) { Verifie "$mode : formate en $fs" ($LASTEXITCODE -eq 0 -and ($s -eq $fs -or ($fs -eq 'ReiserFS' -and $s -like '*RFSD*'))) "$LASTEXITCODE $s $o" }
            try {
                [Vit]::Remonte($v); $k = "$mode|$fs|"; $m = [ordered]@{}
                if ($tour -eq 1) { Note "         $fs : $([Vit]::Fermeture($r, $dis))" }
                $m['ecrit gros Mo/s'] = [Vit]::EcritGros($r, $gros); [Vit]::Remonte($v); $m['lit gros Mo/s'] = [Vit]::LitGros($r); [Vit]::Remonte($v)
                $m['lit 4K /s'] = [Vit]::Hasard($r, $false, 1500); $m['ecrit 4K /s'] = [Vit]::Hasard($r, $true, 1500)
                $m['cree petits /s'] = [Vit]::EcritPetits($r, $v, $petits); [Vit]::Remonte($v); $m['lit petits /s'] = [Vit]::LitPetits($r, $petits); $m['efface petits /s'] = [Vit]::EffacePetits($r, $v, $petits)
                foreach ($c in $m.Keys) { Garde "$k$c" $m[$c] }
                Note "         $fs : $(($m.Keys | ForEach-Object { "$_ $([int]$m[$_])" }) -join ' ; ')"
            } catch { Verifie "$mode, $fs, tour $tour" $false "$(if ($_.Exception.InnerException) { $_.Exception.InnerException.Message } else { $_ })" }
        }
    }
}
Note '[medianes]'
foreach ($k in $mesures.Keys | Sort-Object) { $l = @($mesures[$k] | Sort-Object); Note "         MEDIANE $k|$([int]$l[[int][math]::Floor(($l.Count - 1) / 2)])|$([int]$l[0]) a $([int]$l[-1])|$($l.Count) mesures" }
$o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); [Vit]::Remonte($v); $null = [Vit]::EcritPetits($r, $v, 200); $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie 'reiserfsck a la fin' ($LASTEXITCODE -eq 0) $o
Dismount-DiskImage $f | Out-Null
