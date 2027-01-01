# Le disque part pendant que des programmes lisent des fichiers par le cache de Windows, puis revient. Rien ne doit se figer,
# et les fichiers doivent rester identiques. Lance par ecriture.ps1, etape "arrachage". ASCII seulement.
. "$here\taille-outils.ps1"
Add-Type -TypeDefinition @'
using System; using System.IO; using System.IO.MemoryMappedFiles; using System.Threading;
public static class Lecteurs {
  const int Nombre = 6; static Thread[] fils; static volatile bool arret; public static long Lus; static string faux;
  static byte Octet(int f, long o) { return (byte)((o * 2654435761L >> 13) + f * 31 + 1); }
  static byte[] Morceau(int f, long o, int n) { var b = new byte[n]; for (int i = 0; i < n; i++) b[i] = Octet(f, o + i); return b; }
  public static int Taille = 24 << 20;
  public static void Remplit(string r) { for (int f = 0; f < Nombre; f++) using (var s = new FileStream(r + "lu" + f, FileMode.Create)) { for (long o = 0; o < Taille; o += 1 << 20) s.Write(Morceau(f, o, 1 << 20), 0, 1 << 20); s.Flush(true); } }
  // Pairs : lecture ordinaire, au hasard ; impairs : a la suite ; le dernier : fichier projete
  [System.Runtime.ExceptionServices.HandleProcessCorruptedStateExceptions, System.Security.SecurityCritical]
  static void Un(string r, int f, int graine) { var h = new Random(graine * 10 + f); var b = new byte[65536]; long suite = 0;
    try {
      if (f == Nombre - 1) { using (var c = MemoryMappedFile.CreateFromFile(r + "lu" + f, FileMode.Open)) using (var v = c.CreateViewAccessor()) while (!arret) { long o = h.Next(Taille); if (v.ReadByte(o) != Octet(f, o)) faux += " projete " + o; Interlocked.Increment(ref Lus); } }
      else using (var s = new FileStream(r + "lu" + f, FileMode.Open, FileAccess.Read, FileShare.Read, 1)) while (!arret) {
        long o = f % 2 == 0 ? h.Next(Taille - 65536) : suite; suite = (suite + 65536) % Taille; s.Position = o; int n = s.Read(b, 0, 65536);
        for (int i = 0; i < n; i += 1021) if (b[i] != Octet(f, o + i)) { faux += " lu" + f + " " + (o + i); break; } Interlocked.Increment(ref Lus); }
    } catch (Exception) { } }        // le disque est parti
  public static void Demarre(string r, int graine) { arret = false; faux = ""; Lus = 0; fils = new Thread[Nombre]; for (int f = 0; f < Nombre; f++) { int g = f; fils[f] = new Thread(() => Un(r, g, graine)); fils[f].IsBackground = true; fils[f].Start(); } }
  public static string Arrete() { arret = true; foreach (var q in fils) if (!q.Join(30000)) return "un programme reste fige"; return faux == "" ? "" : "lu faux :" + faux.Substring(0, Math.Min(200, faux.Length)); }
  public static string Relit(string r) { for (int f = 0; f < Nombre; f++) { var b = File.ReadAllBytes(r + "lu" + f); if (b.Length != Taille) return "lu" + f + " : taille " + b.Length; for (int i = 0; i < b.Length; i++) if (b[i] != Octet(f, i)) return "lu" + f + " faux a " + i; } return ""; }
}
'@
$f = "$t\lecture.vhdx"; Note '[lecture] le disque part pendant des lectures'
foreach ($usb in 0, 1) {
    $null = New-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters' SyncOnClose -PropertyType DWord -Value $usb -Force
    $null = Diskpart "create vdisk file=$f maximum=400 type=expandable", 'attach vdisk', 'convert gpt', 'create partition primary', 'assign letter=V'
    Start-Sleep 2; $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend; [Lecteurs]::Remplit($r)
    $mal = @(); $lus = 0; $lent = 0
    foreach ($i in 1..25) {
        # Le cache est vide au retour du disque : les lectures vont sur le disque ; le disque part de plus en plus tard
        [Lecteurs]::Demarre($r, $usb * 100 + $i); Start-Sleep -Milliseconds (20 * $i)
        $m = [Diagnostics.Stopwatch]::StartNew(); Dismount-DiskImage $f | Out-Null; $lent = [Math]::Max($lent, $m.ElapsedMilliseconds)
        $c = [Lecteurs]::Arrete(); $lus += [Lecteurs]::Lus; if ($c) { $mal += "tour $i : $c" }; if ($c -like '*fige*') { break }
        $null = Mount-DiskImage $f; for ($k = 0; $k -lt 40 -and -not (Test-Path "${r}lu0"); $k++) { Start-Sleep -Milliseconds 100 }
        if (-not (Test-Path "${r}lu0")) { $null = Diskpart "select vdisk file=$f", 'select partition 1', 'assign letter=V'; Attend }
        if (-not (Test-Path "${r}lu0")) { $mal += "tour $i : le volume ne revient pas"; break }
        if ($i % 5 -eq 0) { Note "         tour $i, $lus lectures, retrait le plus long $lent ms" }
    }
    $q = if ($usb) { 'USB' } else { 'interne' }
    Verifie "lecture, $q : 25 retraits pendant des lectures, rien ne se fige" ($mal.Count -eq 0 -and $lus -gt 1000) "$($mal -join ' ; ') $lus lectures"
    $c = try { [Lecteurs]::Relit($r) } catch { "$_" }; Verifie "lecture, $q : fichiers identiques" ($c -eq '') $c
    # Un demontage demande pendant les lectures : il rend la main, et le volume revient
    [Lecteurs]::Demarre($r, 7); Start-Sleep -Milliseconds 300; $m = [Diagnostics.Stopwatch]::StartNew(); $o = Lance 'fsutil.exe' @('volume', 'dismount', $x); $c = [Lecteurs]::Arrete()
    Verifie "lecture, $q : demontage demande pendant des lectures" ($c -eq '' -and $m.ElapsedMilliseconds -lt 30000) "$c $($m.ElapsedMilliseconds) ms $o"
    Dismount-DiskImage $f | Out-Null; Start-Sleep 1; $null = Mount-DiskImage $f; Start-Sleep 2; if (-not (Test-Path $r)) { $null = Diskpart "select vdisk file=$f", 'select partition 1', 'assign letter=V'; Attend }
    $c = Fsck; Verifie "lecture, $q : reiserfsck" ($c -eq '') $c
    Dismount-DiskImage $f | Out-Null; Remove-Item $f
}
