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
  // Ecritures recues par le disque, et combien etaient en route a la fois : 1 au plus si elles passent une par une
  public static string Route(string r, string v, string disque, int combien) { var a = Demande(disque, 0x70020, null, 88); Directory.CreateDirectory(r + "route"); var s = Stopwatch.StartNew();
    for (int i = 0; i < combien; i++) using (var f = new FileStream(r + "route\\f" + i, FileMode.Create, FileAccess.Write, FileShare.None, 1)) f.Write(mega, i, 16384);
    double cree = s.Elapsed.TotalSeconds; Vide(v); double t = s.Elapsed.TotalSeconds; var b = Demande(disque, 0x70020, null, 88);
    return combien + " fichiers : crees en " + cree.ToString("f2") + " s, vides en " + (t - cree).ToString("f2") + " s ; " + (BitConverter.ToInt32(b, 44) - BitConverter.ToInt32(a, 44)) + " ecritures, " + ((BitConverter.ToInt64(b, 8) - BitConverter.ToInt64(a, 8)) >> 10) + " Kio, en route en moyenne " + ((BitConverter.ToInt64(b, 24) - BitConverter.ToInt64(a, 24)) / 1e7 / t).ToString("f2"); }
  // Le nom est-il dans les 100 premiers Mio du disque lui-meme, lu sans aucun cache ?
  static bool Present(string disque, string nom) { var c = new List<byte[]> { System.Text.Encoding.ASCII.GetBytes(nom), System.Text.Encoding.Unicode.GetBytes(nom) }; int n;
    using (var h = Ouvre(disque, 0x20000000)) for (int i = 0; i < 100; i++) { if (!ReadFile(h, tampon, 1 << 20, out n, IntPtr.Zero)) Faux("disque"); var z = new byte[n]; Marshal.Copy(tampon, z, 0, n);
      foreach (var m in c) for (int k = Array.IndexOf(z, m[0]); k >= 0 && k <= n - m.Length; k = Array.IndexOf(z, m[0], k + 1)) { int j = 1; while (j < m.Length && z[k + j] == m[j]) j++; if (j == m.Length) return true; } }
    return false; }
  // Un fichier cree et pas encore ferme : son nom est-il deja sur le disque ?
  static int numero = 10000;                 // Un formatage rapide laisse les anciens noms sur le disque
  public static string Ouvert(string r, string disque, bool contenu) { string nom = "NOM" + ++numero, dit = ""; System.Threading.Thread.Sleep(2500);
    using (var f = new FileStream(r + nom, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1)) { if (contenu) f.Write(mega, 0, 16384); var s = Stopwatch.StartNew();
      foreach (int ms in new[] { 0, 400, 1000, 3000, 8000 }) { int w = ms - (int)s.ElapsedMilliseconds; if (w > 0) System.Threading.Thread.Sleep(w); long d = s.ElapsedMilliseconds; bool p = Present(disque, nom); dit += d + " ms " + (p ? "oui" : "non") + ", "; if (p) break; } }
    return dit + "ferme " + (Present(disque, nom) ? "oui" : "non"); }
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
$gros = 256; $mesures = @{}
function Garde($cle, $x) { if (-not $mesures.ContainsKey($cle)) { $mesures[$cle] = New-Object Collections.ArrayList }; $null = $mesures[$cle].Add($x) }
# Etude, sur cette branche seulement : ce cas a la place des vitesses habituelles
. "$here\ajouts.ps1"; return
Note '[un fichier cree, pas encore ferme : son nom est-il sur le disque ?]'
[Vit]::Retirable($dis, $true); Note "         $([Vit]::Reglage($dis))"
foreach ($fs in 'FAT32', 'exFAT', 'ReiserFS') {
    if ($fs -eq 'ReiserFS') { $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x) } else { $o = Lance 'format.com' @($x, "/FS:$fs", '/Q', '/Y') }
    [Vit]::Remonte($v)
    foreach ($c in $false, $true) { foreach ($i in 1..3) { Note "         OUVERT $fs $(if ($c) { 'avec contenu' } else { 'vide' }) : $([Vit]::Ouvert($r, $dis, $c))" } }
}
Note '[ce que le disque recoit, USB : 20 fichiers de 16 Kio crees, puis effaces]'
foreach ($fs in 'FAT32', 'NTFS', 'ReiserFS') {
    if ($fs -eq 'ReiserFS') { $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x) } else { $o = Lance 'format.com' @($x, "/FS:$fs", '/Q', '/Y') }
    [Vit]::Remonte($v); $null = New-Item -ItemType Directory "${r}trace"; Start-Sleep 3
    foreach ($quoi in 'cree', 'efface') {
        $null = logman.exe start 'NT Kernel Logger' -p 'Windows Kernel Trace' '(disk)' -o "$t\$quoi.etl" -ets; Start-Sleep 1
        if ($quoi -eq 'cree') { foreach ($i in 1..20) { [IO.File]::WriteAllBytes("${r}trace\f$i", (New-Object byte[] 16384)) } } else { foreach ($i in 1..20) { [IO.File]::Delete("${r}trace\f$i") } }
        $null = logman.exe stop 'NT Kernel Logger' -ets; $null = tracerpt.exe "$t\$quoi.etl" -o "$t\$quoi.csv" -of CSV -y
        $l = @(Get-Content "$t\$quoi.csv" | Where-Object { $_ -match '^\s*DiskIo' }); if ($fs -eq 'FAT32' -and $quoi -eq 'cree') { $l | Select-Object -First 12 | ForEach-Object { Note "         TRACE brut $_" } }
        # Le disque est le premier champ propre a ces evenements
        Note "         TRACE $fs $quoi, disque $($q.Number) : $(@($l | ForEach-Object { $c = $_ -split ',' | ForEach-Object Trim; "$($c[1]) disque $(try { [Convert]::ToInt32($c[19], 16) } catch { $c[19] })" } | Group-Object | ForEach-Object { "$($_.Count) $($_.Name)" }) -join ' ; ')"
    }
}
$fin = (Get-Date).AddSeconds(420)
for ($tour = 1; $tour -le 3 -and (Get-Date) -lt $fin; $tour++) {
    foreach ($mode in 'interne', 'USB') {
        try { [Vit]::Retirable($dis, $mode -eq 'USB') } catch { Note "         reglage refuse : $_" }
        Note "[tour $tour, $mode] $([Vit]::Reglage($dis)) ; disque seul en lecture $([int][Vit]::DisqueLit($dis, 256)) Mo/s"
        $petits = if ($mode -eq 'USB') { 500 } else { 1000 }
        foreach ($fs in 'ReiserFS', 'NTFS', 'FAT32') {
            if ($fs -eq 'ReiserFS') { $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x) } else { $o = Lance 'format.com' @($x, "/FS:$fs", '/Q', '/Y') }
            $s = [Vol]::Systeme($r); if ($tour -eq 1) { Verifie "$mode : formate en $fs" ($LASTEXITCODE -eq 0 -and ($s -eq $fs -or ($fs -eq 'ReiserFS' -and $s -like '*RFSD*'))) "$LASTEXITCODE $s $o" }
            try {
                [Vit]::Remonte($v); $k = "$mode|$fs|"; $m = [ordered]@{}
                if ($tour -eq 1) { Note "         $fs : $([Vit]::Fermeture($r, $dis))" }
                $m['ecrit gros Mo/s'] = [Vit]::EcritGros($r, $gros); [Vit]::Remonte($v); $m['lit gros Mo/s'] = [Vit]::LitGros($r); [Vit]::Remonte($v)
                $m['lit 4K /s'] = [Vit]::Hasard($r, $false, 1500); $m['ecrit 4K /s'] = [Vit]::Hasard($r, $true, 1500)
                $m['cree petits /s'] = [Vit]::EcritPetits($r, $v, $petits); [Vit]::Remonte($v); $m['lit petits /s'] = [Vit]::LitPetits($r, $petits); $m['efface petits /s'] = [Vit]::EffacePetits($r, $v, $petits)
                if ($mode -eq 'interne') { [Vit]::Remonte($v); Note "         ROUTE $fs : $([Vit]::Route($r, $v, $dis, 1000))" }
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
