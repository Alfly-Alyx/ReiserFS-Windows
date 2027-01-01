# Un fichier qui s'allonge, encore ouvert, quand le disque "Suppression rapide" est retire : combien d'ecritures qui avaient
# reussi manquent ensuite ? Puis ce que coute, en vitesse, de ne rien perdre. ReiserFS+ : chaque ajout envoye tout de suite
# (reglage SyncAppends). Lance par vitesse.ps1, qui a fait le disque $f et la classe Vit. ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.Diagnostics; using System.IO; using System.Threading; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Ajout {
  static Thread fil; static volatile bool assez; static volatile int reussies; static volatile string dit; static FileStream s; static ManualResetEvent pret;
  // Le bloc numero i porte son numero partout : un bloc absent, vide ou d'un autre fichier se voit
  static void Marque(byte[] b, int tour, int i) { for (int k = 0; k < b.Length; k += 512) { BitConverter.GetBytes(tour).CopyTo(b, k); BitConverter.GetBytes(i).CopyTo(b, k + 4); } }
  public static void Commence(string n, int tour, int bloc, int attente) { assez = false; reussies = 0; dit = ""; pret = new ManualResetEvent(false);
    fil = new Thread(() => { var b = new byte[bloc]; try { s = new FileStream(n, FileMode.Create, FileAccess.Write, FileShare.Read, 1); while (!assez && reussies < 8000) { Marque(b, tour, reussies); s.Write(b, 0, bloc); reussies++; if (reussies == 3) pret.Set(); if (attente > 0) Thread.Sleep(attente); } }
      catch (Exception e) { dit = e.GetType().Name; } pret.Set(); }); fil.IsBackground = true; fil.Start(); pret.WaitOne(20000); }
  // Le fichier n'est ferme qu'apres le retrait
  public static int Finis() { Thread.Sleep(200); assez = true; if (!fil.Join(60000)) return -1; try { s.Dispose(); } catch (Exception) { } return reussies; }
  public static string Dit() { return dit; }
  // Arrete l'ecriture, fichier toujours ouvert, et lit aussitot tout le disque lui-meme : ce qu'un arrachage a cet instant laisserait.
  // Detacher un disque virtuel laisse au contraire au systeme le temps de tout ecrire
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool ReadFile(SafeFileHandle h, IntPtr b, int n, out int lu, IntPtr o);
  [DllImport("kernel32")] static extern IntPtr VirtualAlloc(IntPtr a, IntPtr n, uint t, uint p);
  static IntPtr photo; static int prise;
  public static long[] Photo(string disque, int mo) { if (photo == IntPtr.Zero) { photo = VirtualAlloc(IntPtr.Zero, (IntPtr)((long)mo << 20), 0x3000, 4); for (int k = 0; k < mo << 8; k++) Marshal.WriteInt32(photo, k << 12, 1); }
    using (var h = CreateFileW(disque, 0x80000000, 3, IntPtr.Zero, 3, 0x20000000, IntPtr.Zero)) { assez = true; if (!fil.Join(60000)) return new long[] { -1, 0 }; var w = Stopwatch.StartNew(); prise = 0;
      for (int k = 0, n; k < mo; k++) { if (!ReadFile(h, new IntPtr(photo.ToInt64() + ((long)k << 20)), 1 << 20, out n, IntPtr.Zero) || n == 0) break; prise += n; } return new long[] { reussies, w.ElapsedMilliseconds, prise }; } }
  // La photo prend la place du contenu du disque virtuel fixe, detache ; ses 512 derniers octets restent
  public static void Remet(string vhd) { var b = new byte[1 << 20]; using (var g = new FileStream(vhd, FileMode.Open, FileAccess.Write)) for (int k = 0; k < prise; k += b.Length) { int n = Math.Min(b.Length, prise - k); Marshal.Copy(new IntPtr(photo.ToInt64() + k), b, 0, n); g.Write(b, 0, n); } }
  // Le nombre de blocs justes depuis le debut, et la longueur
  public static long[] Relit(string n, int tour, int bloc) { var b = new byte[bloc]; var c = new byte[bloc]; long j = 0; using (var f = new FileStream(n, FileMode.Open, FileAccess.Read)) { for (;;) { int k = f.Read(b, 0, bloc); if (k < bloc) break; Marque(c, tour, (int)j); int q = 0; while (q < bloc && b[q] == c[q]) q++; if (q < bloc) break; j++; } return new long[] { j, f.Length }; } }
  // Mo par seconde, fichier ferme compris
  public static double Vitesse(string n, int bloc, int octets) { var b = new byte[bloc]; new Random(5).NextBytes(b); var w = Stopwatch.StartNew(); using (var f = new FileStream(n, FileMode.Create, FileAccess.Write, FileShare.None, 1)) for (int i = 0; i < octets / bloc; i++) f.Write(b, 0, bloc); double t = w.Elapsed.TotalSeconds; File.Delete(n); return octets / 1e6 / t; }
}
'@
$cle = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters'; if (-not (Test-Path $cle)) { $null = New-Item $cle -Force }
function Prepare($fs) {
    if ($fs -like 'ReiserFS*') { $null = New-ItemProperty $cle SyncAppends -PropertyType DWord -Value ([int]($fs -eq 'ReiserFS+')) -Force; $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x) } else { $o = Lance 'format.com' @($x, "/FS:$fs", '/Q', '/Y') }
    Verifie "formate en $fs" ($LASTEXITCODE -eq 0) $o; Retirable }
# Le reglage est celui du disque branche : a refaire a chaque fois, puis le volume le relit
function Retirable { $script:dis = "\\.\PhysicalDrive$((Get-DiskImage $f).Number)"; [Vit]::Retirable($dis, $true); [Vit]::Remonte($v); $null = [IO.Directory]::GetFileSystemEntries($r) }
Dismount-DiskImage $f | Out-Null; $f = "$t\ajouts.vhd"; $mo = 100
"create vdisk file=$f maximum=$mo type=fixed`nselect vdisk file=$f`nattach vdisk`ncreate partition primary`nformat fs=ntfs quick`nassign letter=V" | Set-Content "$t\dp.txt"; $o = Lance 'diskpart.exe' @('/s', "$t\dp.txt"); if ($LASTEXITCODE) { $o }
$tous = 'NTFS', 'FAT32', 'ReiserFS', 'ReiserFS+'; $bilan = [ordered]@{}; $numero = 0
foreach ($fs in $tous) {
    Prepare $fs; Note "[ajouts] $fs : $([Vit]::Reglage($dis))"
    foreach ($cas in @(65536, 0), @(65536, 50), @(4096, 0), @(4096, 50)) {
        $nom = "$fs, blocs de $($cas[0] / 1024) Kio, $(if ($cas[1]) { "un toutes les $($cas[1]) ms" } else { 'sans pause' })"; $pertes = @(); $faux = 0
        foreach ($k in 1..5) {
            $numero++; $q = "${r}ajout$numero"; [Ajout]::Commence($q, $numero, $cas[0], $cas[1]); Start-Sleep -Milliseconds (900 + 230 * $k)
            $p = [Ajout]::Photo($dis, $mo); $null = [Ajout]::Finis(); Dismount-DiskImage $f | Out-Null; [Ajout]::Remet($f); $null = Mount-DiskImage $f -Access ReadWrite
            for ($i = 0; $i -lt 60 -and [Vol]::Systeme($r) -like 'erreur*'; $i++) { Start-Sleep -Milliseconds 250 }
            $lu = try { [Ajout]::Relit($q, $numero, $cas[0]) } catch { 0, 0 }; $pertes += $p[0] - $lu[0]; if ($lu[1] -gt $lu[0] * $cas[0]) { $faux++ }
            Note "         $nom, photo $k : $($p[0]) ecritures reussies ($([Ajout]::Dit())), disque lu en $($p[1]) ms, $($p[2]) octets ; $($lu[0]) relues, longueur $($lu[1])"
            if ($fs -like 'ReiserFS*') { $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$nom, photo $k : reiserfsck" ($LASTEXITCODE -eq 0) $o }
            Retirable; Remove-Item $q -ErrorAction SilentlyContinue; Start-Sleep -Milliseconds 300
        }
        $bilan[$nom] = $pertes; if ($faux) { Note "         $nom : $faux fois, une fin de fichier qui n'est pas ce qui a ete ecrit" }
    }
}
foreach ($k in $bilan.Keys) { Note "         PERDUES $k : $($bilan[$k] -join ', ')" }
Verifie 'le disque a ete lu en entier, en moins d une seconde' ($p[2] -ge ($mo - 2) * 1MB -and $p[1] -lt 1000) "$($p[1]) ms, $($p[2])"
Remove-ItemProperty $cle SyncAppends; Dismount-DiskImage $f | Out-Null
