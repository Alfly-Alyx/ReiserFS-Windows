# Agrandir un volume ReiserFS avec les outils de Windows : diskpart, puis la fenetre de la Gestion des disques. ASCII seulement.
. "$here\taille-outils.ps1"
. "$here\fenetre.ps1"
$f = "$t\gestion.vhdx"; $debut = Get-Date
function Rebranche { if ((Get-DiskImage $f).Attached) { Dismount-DiskImage $f | Out-Null; Start-Sleep 1 }; $null = Diskpart "select vdisk file=$f", 'attach vdisk'; Attend; $script:n = (Get-DiskImage $f).Number }
function Fabrique($mo) {
    if (Test-Path $f) { Dismount-DiskImage $f | Out-Null; Remove-Item $f }
    $null = Diskpart "create vdisk file=$f maximum=1200 type=expandable", 'attach vdisk', 'convert gpt', "create partition primary size=$mo", 'assign letter=V'
    Start-Sleep 2; $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend; $script:n = (Get-DiskImage $f).Number; $script:num = (Get-Partition -DriveLetter V).PartitionNumber
}
function Partition { Update-Disk $n -ErrorAction SilentlyContinue; (Get-Partition -DiskNumber $n -PartitionNumber $num).Size / 1MB }
function Tout($quoi, $mo) { Controle $quoi $mo; $p = Partition; Verifie "$quoi : partition de $mo Mo" ($p -eq $mo) $p }
function Dit($o) { "$o" -split "`r?`n" | Where-Object { $_.Trim() -and $_ -notmatch 'DiskPart version|Copyright|On computer|code 0' } | ForEach-Object { Note "           | $($_.Trim())" } }

$etude = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Etude'; $null = New-Item $etude -Force
function Demandes($quoi) { $k = Get-Item $etude; $l = @($k.GetValueNames() | Sort-Object); $l | ForEach-Object { Remove-ItemProperty $etude $_ }; $q = $null; $c = 0; Note "           demandes, $quoi : $($l.Count)"
    foreach ($e in @($l | ForEach-Object { $_.Substring(6) }) + '') { if ($e -eq $q) { $c++ } else { if ($q) { Note "             $c x $q" }; $q = $e; $c = 1 } } }
# Un programme qui s'appelle vds.exe : le driver lui montre la carte tassee, donc aucun TRIM ni deplacement ne doit passer
$null = New-Item -ItemType Directory -Force "$t\faux"
Add-Type -OutputType ConsoleApplication -OutputAssembly "$t\faux\vds.exe" -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Faux {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int ni, byte[] o, int no, out int r, IntPtr v);
  static int Va(SafeFileHandle h, uint c, byte[] i, byte[] o) { int n; return DeviceIoControl(h, c, i, i.Length, o, o == null ? 0 : o.Length, out n, IntPtr.Zero) ? 0 : Marshal.GetLastWin32Error(); }
  static byte[] De(params object[] v) { var m = new MemoryStream(); var w = new BinaryWriter(m); foreach (var x in v) { if (x is int) w.Write((int)x); else w.Write((long)x); } return m.ToArray(); }
  static void Main(string[] a) { long octets = long.Parse(a[1]);
    using (var h = CreateFileW(@"\\.\" + a[0], 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) using (var f = CreateFileW(a[0] + "\\garde", 0xC0000000, 7, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
      Console.WriteLine("systeme " + new DriveInfo(a[0]).DriveFormat);
      var o = new byte[65536]; int e = Va(h, 0x9006F, De(0L), o); Console.WriteLine("carte " + e + ", " + BitConverter.ToInt64(o, 8) + " blocs");
      Console.WriteLine("trim par le volume " + Va(h, 0x2D9404, De(28, 1, 0, 0, 0, 32, 16, 0, 0L, octets), null));
      Console.WriteLine("trim par le fichier " + Va(f, 0x98208, De(0, 1, 0L, 1048576L), new byte[8]));
      Console.WriteLine("deplacement " + Va(h, 0x90074, De(f.DangerousGetHandle().ToInt64(), 0L, 60000L, 16, 0), null));
      Console.WriteLine("partition trop petite " + Va(h, 0x56C05C, De(octets / 2), null));
      Console.WriteLine("reduction impossible " + Va(h, 0x901B0, De(1, 0, 0L, 4096L), null));
      Console.WriteLine("fin sans debut " + Va(h, 0x901B0, De(2, 0, 0L, 0L), null)); } }
}
'@
function Imposteur($quoi) { [Proto]::Fichier($r, 'garde', 5, 3000000); $p = Partition; $o = & "$t\faux\vds.exe" $x ([int64]([Proto]::Volume($x) * 1MB)) 2>&1 | Out-String; Dit $o
    Verifie "$quoi : la carte est donnee" ($o -match 'systeme NTFS' -and $o -match 'carte 0,'); foreach ($q in 'trim par le volume', 'trim par le fichier', 'deplacement', 'partition trop petite', 'reduction impossible', 'fin sans debut') { Verifie "$quoi : $q refuse" ($o -match "$q [1-9]") $o }
    Rebranche; Tout "$quoi, rebranche" $p }

Note '[gestion] diskpart'
Fabrique 400; Note "         $([Proto]::Remplit($r, 10, 40))"; Dit (Diskpart 'select volume V', 'detail volume', 'filesystems')
$s = [Vol]::Systeme($r); Verifie 'les autres programmes voient toujours ReiserFS' ($s -like '*RFSD*') $s
$g = Get-Volume V; Note "         Get-Volume : $($g.FileSystem) $($g.FileSystemType) $($g.HealthStatus)"; Verifie 'Get-Volume ne le prend ni pour du ReFS ni pour du NTFS' ("$($g.FileSystem) $($g.FileSystemType)" -notmatch 'ReFS|NTFS')
[Proto]::Travaille($r); Dit (Diskpart 'select volume V', 'extend size=100'); $e = [Proto]::Cesse($r); Verifie 'agrandi de 100 Mo pendant des ecritures' ($e -eq '') $e; Tout 'diskpart, agrandi' 500
Rebranche; Tout 'diskpart, agrandi, rebranche' 500
Demandes 'agrandir par diskpart'
Imposteur 'faux vds.exe'; Demandes 'faux vds.exe'
Dit (Diskpart 'select volume V', 'shrink querymax'); Demandes 'shrink querymax'
[Proto]::Travaille($r); Dit (Diskpart 'select volume V', 'shrink desired=50'); $e = [Proto]::Cesse($r); Verifie 'retreci par diskpart pendant des ecritures' ($e -eq '') $e; Tout 'diskpart, retreci' 450; Demandes 'shrink desired=50'
Rebranche; Tout 'diskpart, retreci, rebranche' 450
# La fin de la reduction echoue : la partition ne doit pas avoir bouge
$pa = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters'; $null = New-ItemProperty $pa RefuseFin -PropertyType DWord -Value 1 -Force; Dit (Diskpart 'select volume V', 'shrink desired=50'); Remove-ItemProperty $pa RefuseFin
Tout 'fin refusee : rien ne change' 450; Demandes 'fin refusee'
# La marque de BitLocker arrive au debut de la partition apres le montage : plus aucun changement de taille
$null = New-ItemProperty $pa MarqueFve -PropertyType DWord -Value 1 -Force; $o = Lance "$outils\rfsdopt.exe" @($x, '/SIZE:440'); $k = $LASTEXITCODE; Verifie 'marque BitLocker apres le montage : rfsdopt refuse' ($k -ne 0) "$k $o"
$h = [IO.File]::Open("\\.\PhysicalDrive$n", 'Open', 'Read', 'ReadWrite'); $b = New-Object byte[] 4096; $null = $h.Seek((Get-Partition -DiskNumber $n -PartitionNumber $num).Offset, 'Begin'); $null = $h.Read($b, 0, 4096); $h.Dispose(); $m = [Text.Encoding]::ASCII.GetString($b, 3, 8); Verifie 'la marque est bien sur le disque' ($m -eq '-FVE-FS-') $m
foreach ($q in 'extend size=50', 'shrink desired=50') { Dit (Diskpart 'select volume V', $q); Verifie "marque BitLocker, diskpart $q : partition inchangee" ((Partition) -eq 450) (Partition) }
$null = New-ItemProperty $pa MarqueFve -PropertyType DWord -Value 2 -Force; $null = Diskpart 'select volume V', 'detail volume', 'filesystems'; $null = Lance "$outils\rfsdopt.exe" @($x, '/SIZE:445'); $null = Diskpart 'select volume V', 'filesystems'; $null = Lance "$outils\rfsdopt.exe" @($x, '/SIZE:450'); Remove-ItemProperty $pa MarqueFve
Tout 'marque BitLocker enlevee : rien n a change' 450; Demandes 'marque BitLocker'; Rebranche; Tout 'marque BitLocker enlevee, rebranche' 450
Dit (Diskpart 'select volume V', 'shrink desired=5000'); Tout 'diskpart, trop retrecir : refuse' 450
Dit (Diskpart 'select volume V', 'extend size=50'); Tout 'diskpart, de nouveau 500' 500; Demandes 'le reste'
$q = try { Get-PartitionSupportedSize -DiskNumber $n -PartitionNumber $num -ErrorAction Stop | Format-List SizeMin, SizeMax | Out-String; Resize-Partition -DiskNumber $n -PartitionNumber $num -Size 480MB -ErrorAction Stop } catch { "Resize-Partition : $_" }; Dit $q; Tout 'Resize-Partition' (Partition); Demandes 'Resize-Partition'
if ((Partition) -ne 500) { Dit (Diskpart 'select volume V', 'extend size=20') }

Note '[gestion] un volume a reparer : refuse avant de toucher a la partition'
$null = python -I "$here\etat-fs.py" "\\.\$x" 1; Attend; Dit (Diskpart 'rescan', 'select volume V', 'extend size=70'); $p = Partition; Verifie 'a reparer : partition inchangee' ($p -eq 500) $p; $v = [Proto]::Volume($x); Verifie 'a reparer : volume inchange' ($v -eq 500) $v
$null = python -I "$here\etat-fs.py" "\\.\$x" 0; Attend; Tout 'remis en etat' 500

Note '[gestion] la fenetre'
Get-Service vds | Stop-Service -Force -ErrorAction SilentlyContinue
FenetreOuvre; $k = FenetreMenu 'V' '^Extend Volume'; Note "         ligne du volume : $ligne"; Verifie 'fenetre : Etendre le volume est propose' ($k -eq 'choisie') $k
if ($k -eq 'choisie') { [Proto]::Travaille($r); $o = FenetreAssistant 'Extend Volume'; Note "         $o"; for ($i = 0; $i -lt 60 -and [Proto]::Volume($x) -eq 500; $i++) { Start-Sleep -Milliseconds 500 }; $e = [Proto]::Cesse($r); Verifie 'fenetre : un programme ecrit toujours' ($e -eq '') $e
    $p = Partition; $v = [Proto]::Volume($x); Verifie 'fenetre : agrandi jusqu au bout' ($p -gt 1150 -and [Math]::Abs($p - $v) -lt 0.1) "$p, volume $v"; Tout 'fenetre, agrandi' $p; Start-Sleep 2; Note "         apres : $(Noms $fen)" }
FenetreFerme; if ($p -gt 1150) { Rebranche; Tout 'fenetre, agrandi, rebranche' $p; [Proto]::Fichier($r, 'neuf', 77, 400000000); Controle '400 Mo de plus' $p }
Demandes 'la fenetre, agrandir'
FenetreOuvre; $k = FenetreMenu 'V' '^Shrink Volume'; Verifie 'fenetre : Reduire le volume est propose' ($k -eq 'choisie') $k; $avant = Partition
if ($k -eq 'choisie') { [Proto]::Travaille($r); $o = FenetreReduit 100; for ($i = 0; $i -lt 60 -and (Partition) -eq $avant; $i++) { Start-Sleep -Milliseconds 500 }; Start-Sleep 2; $e = [Proto]::Cesse($r); Verifie 'fenetre, reduire : un programme ecrit toujours' ($e -eq '') $e
    Verifie 'fenetre, reduire : aucun avertissement faux' ($o -eq '') $o; Verifie 'fenetre : reduit de 100 Mo' ((Partition) -eq $avant - 100) "$avant, $(Partition)"; Tout 'fenetre, reduit' (Partition) }
FenetreFerme; Demandes 'la fenetre, reduire'; Rebranche; Tout 'fenetre, reduit, rebranche' (Partition)

Note '[gestion] les outils de Windows, une fois agrandi'
foreach ($q in @('chkdsk.exe', 'V:'), @('defrag.exe', 'V:', '/A'), @('fsutil.exe', 'fsinfo', 'volumeinfo', 'V:'), @('fsutil.exe', 'dirty', 'query', 'V:')) { Dit (Lance $q[0] $q[1..9]) }
Dit $(try { Optimize-Volume V -Analyze -ErrorAction Stop 4>&1 | Out-String } catch { "Optimize-Volume : $_" }); Dit $(try { Repair-Volume V -Scan -ErrorAction Stop | Out-String } catch { "Repair-Volume : $_" })
Dit $(try { Optimize-Volume V -ReTrim -ErrorAction Stop 4>&1 | Out-String } catch { "Optimize-Volume -ReTrim : $_" }); Dit $(try { Optimize-Volume V -Defrag -ErrorAction Stop 4>&1 | Out-String } catch { "Optimize-Volume -Defrag : $_" }); Demandes 'Optimize-Volume'
$null = schtasks.exe /run /tn '\Microsoft\Windows\Defrag\ScheduledDefrag'; Start-Sleep 20; Demandes 'entretien automatique de Windows'; $o = Lance "$outils\rfsdopt.exe" @($x, '/A'); Verifie 'notre optimisation marche toujours' ($LASTEXITCODE -eq 0) $o; $q = Partition; Rebranche; Tout 'apres l entretien, rebranche' $q
$c = [Proto]::Relit($r); Verifie 'apres ces outils : fichiers identiques' ($c -eq '') $c
$l = @(Get-WinEvent -FilterHashtable @{ LogName = 'System', 'Application'; StartTime = $debut } -ErrorAction SilentlyContinue | Where-Object { $_.ProviderName -match 'ntfs|refs|chkdsk|wininit|defrag|virtual disk|volsnap' } | Group-Object ProviderName, Id); $l | ForEach-Object { Note "           evenement $($_.Name), $($_.Count) fois : $(("$($_.Group[0].Message)" -replace '\s+', ' ').PadRight(160).Substring(0, 160))" }
Verifie 'aucun evenement de ReFS' (-not ($l | Where-Object Name -match 'refs'))

Note '[gestion] disque retire, ou service arrete, pendant l agrandissement'
foreach ($tour in 1..4) {
    Fabrique 300; $null = [Proto]::Remplit($r, 10, 20); [IO.File]::WriteAllText($dp, "select volume V`r`nextend`r`n"); $j = Start-Process diskpart.exe "/s $dp" -PassThru -WindowStyle Hidden
    if ($tour % 2) { Start-Sleep -Milliseconds (150 * $tour + 500); Dismount-DiskImage $f | Out-Null } else { for ($i = 0; $i -lt 400 -and (Get-Partition -DiskNumber $n -PartitionNumber $num -ErrorAction SilentlyContinue).Size -eq 300MB; $i++) { Start-Sleep -Milliseconds 5 }; Stop-Process -Name vds -Force -ErrorAction SilentlyContinue }
    if (-not $j.WaitForExit(30000)) { $j.Kill() }; Rebranche; $p = Partition; $v = [Proto]::Volume($x); Note "         tour $tour : partition $p Mo, volume $v Mo"
    Verifie "coupe $tour : l'ancienne taille ou la nouvelle" ($v -eq 300 -or [Math]::Abs($p - $v) -lt 0.1) $v; Controle "coupe $tour" $v; Taille ':MAX'; Verifie "coupe $tour : repris et fini" ($code -eq 0) $code; Controle "coupe $tour, repris" (Partition)
}
Dismount-DiskImage $f | Out-Null

Note '[gestion] disque retire, ou service arrete, pendant la reduction'
foreach ($tour in 1..6) {
    Fabrique 700; $null = [Proto]::Remplit($r, 10, 40); [IO.File]::WriteAllText($dp, "select volume V`r`nshrink desired=450`r`n"); $j = Start-Process diskpart.exe "/s $dp" -PassThru -WindowStyle Hidden; Start-Sleep -Milliseconds (1500 + 500 * $tour)
    $m = [Proto]::Volume($x); if ($tour % 2) { Dismount-DiskImage $f | Out-Null } else { foreach ($q in @(Get-CimInstance Win32_Service -Filter "Name='defragsvc'").ProcessId, (Get-Process vds -ErrorAction SilentlyContinue).Id) { if ($q) { Stop-Process -Id $q -Force -ErrorAction SilentlyContinue } } }
    if (-not $j.WaitForExit(30000)) { $j.Kill() }; Rebranche; $p = Partition; $v = [Proto]::Volume($x); Note "         tour $tour : volume $m Mo a l'arret ; ensuite partition $p Mo, volume $v Mo"
    Verifie "reduction coupee $tour : le volume tient dans la partition" ($v -le $p) "$v $p"; Controle "reduction coupee $tour" $v; Taille ':MAX'; Verifie "reduction coupee $tour : rendu a sa taille" ($code -eq 0) $code; Controle "reduction coupee $tour, rendu" (Partition)
}
Dismount-DiskImage $f | Out-Null; $null = Get-Item $etude | ForEach-Object { $_.GetValueNames() } | ForEach-Object { Remove-ItemProperty $etude $_ }

Note '[gestion] formater depuis diskpart'
Fabrique 400; Dit (Diskpart 'select volume V', 'format fs=ntfs quick'); $s = [Vol]::Systeme($r); Verifie 'diskpart formate toujours en NTFS' ($s -like '*NTFS*') $s; Demandes 'formater'
Dismount-DiskImage $f | Out-Null; Remove-Item $f
