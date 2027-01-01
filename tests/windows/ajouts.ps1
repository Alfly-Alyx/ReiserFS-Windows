# Un fichier qui s'allonge, encore ouvert, quand le disque "Suppression rapide" est retire : combien d'ecritures qui avaient
# reussi manquent ensuite ? Puis ce que coute, en vitesse, de ne rien perdre. ReiserFS+ : chaque ajout envoye tout de suite
# (reglage SyncAppends). Lance par vitesse.ps1, qui a fait le disque $f et la classe Vit. ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.Diagnostics; using System.IO; using System.Threading;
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
$tous = 'NTFS', 'FAT32', 'ReiserFS', 'ReiserFS+'; $bilan = [ordered]@{}; $numero = 0
foreach ($fs in $tous) {
    Prepare $fs; Note "[ajouts] $fs : $([Vit]::Reglage($dis))"
    foreach ($cas in @(65536, 0), @(65536, 50), @(4096, 0)) {
        $nom = "$fs, blocs de $($cas[0] / 1024) Kio, $(if ($cas[1]) { "un toutes les $($cas[1]) ms" } else { 'sans pause' })"; $pertes = @(); $faux = 0
        foreach ($k in 1..3) {
            $numero++; $q = "${r}ajout$numero"; [Ajout]::Commence($q, $numero, $cas[0], $cas[1]); Start-Sleep -Milliseconds (1100 + 370 * $k)
            Dismount-DiskImage $f | Out-Null; $n = [Ajout]::Finis(); $null = Mount-DiskImage $f -Access ReadWrite
            for ($i = 0; $i -lt 60 -and [Vol]::Systeme($r) -like 'erreur*'; $i++) { Start-Sleep -Milliseconds 250 }
            $lu = try { [Ajout]::Relit($q, $numero, $cas[0]) } catch { 0, 0 }; $pertes += $n - $lu[0]; if ($lu[1] -gt $lu[0] * $cas[0]) { $faux++ }
            Note "         $nom, retrait $k : $n ecritures reussies ($([Ajout]::Dit())), $($lu[0]) relues, longueur $($lu[1])"
            Retirable; Remove-Item $q -ErrorAction SilentlyContinue
        }
        $bilan[$nom] = $pertes; if ($fs -eq 'ReiserFS+') { Verifie "$nom : aucune ecriture reussie ne manque" (-not ($pertes | Where-Object { $_ -ne 0 })) ($pertes -join ', ') }
        if ($faux) { Note "         $nom : $faux fois, une fin de fichier qui n'est pas ce qui a ete ecrit" }
    }
    if ($fs -like 'ReiserFS*') { $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$fs : reiserfsck apres les retraits" ($LASTEXITCODE -eq 0) $o }
}
foreach ($k in $bilan.Keys) { Note "         PERDUES $k : $($bilan[$k] -join ', ')" }
Note '[ajouts] vitesse, Mo par seconde'
foreach ($tour in 1..3) { foreach ($fs in $tous) { Prepare $fs; foreach ($cas in @(4096, 4MB), @(65536, 64MB), @(1MB, 128MB)) { [Vit]::Remonte($v); Garde "$($cas[0] / 1024) Kio|$fs" ([Ajout]::Vitesse("${r}vite", $cas[0], $cas[1])) } } }
foreach ($k in $mesures.Keys | Sort-Object) { $l = @($mesures[$k] | Sort-Object); Note "         MEDIANE $k : $([Math]::Round($l[1], 1)) ($([Math]::Round($l[0], 1)) a $([Math]::Round($l[-1], 1)))" }
Remove-ItemProperty $cle SyncAppends; Dismount-DiskImage $f | Out-Null
