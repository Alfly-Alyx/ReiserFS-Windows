# ETUDE : agrandir et retrecir un volume BitLocker par les outils de Windows. Lance par bitlocker.ps1. ASCII seulement.
# Le driver le refuse, sauf avec la valeur TailleFve de cette etude.
. "$here\taille-outils.ps1"
$pa = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters'; $null = New-ItemProperty $pa TailleFve -PropertyType DWord -Value 1 -Force
$etude = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Etude'; $null = New-Item $etude -Force
function Demandes($quoi) { $k = Get-Item $etude; $l = @($k.GetValueNames() | Sort-Object); $l | ForEach-Object { Remove-ItemProperty $etude $_ }; $q = $null; $c = 0; Note "           demandes, $quoi : $($l.Count)"
    foreach ($e in @($l | ForEach-Object { $_.Substring(6) }) + '') { if ($e -eq $q) { $c++ } else { if ($q) { Note "             $c x $q" }; $q = $e; $c = 1 } } }
function Dit($o) { "$o" -split "`r?`n" | Where-Object { $_.Trim() -and $_ -notmatch 'DiskPart version|Copyright|On computer|code 0' } | ForEach-Object { Note "           | $($_.Trim())" } }
function Partition { Update-Disk $dn -ErrorAction SilentlyContinue; (Get-Partition -DiskNumber $dn -PartitionNumber $pn).Size / 1MB }
function Attends($mo) { $d0 = Get-Date; while ([Math]::Abs([Proto]::Volume($x) - $mo) -ge 0.1 -and ((Get-Date) - $d0).TotalSeconds -lt 60) { Start-Sleep 1 }; Note "           taille $([Proto]::Volume($x)) Mo apres $([int]((Get-Date) - $d0).TotalSeconds) s ; $(Chiffrement)" }
function Tout($quoi, $mo) { Controle $quoi $mo; $p = Partition; Verifie "$quoi : partition de $mo Mo" ($p -eq $mo) $p; for ($i = 0; $i -lt 20 -and (Chiffrement) -notlike 'FullyEncrypted*'; $i++) { Start-Sleep 1 }; $c = Chiffrement; Verifie "$quoi : toujours chiffre et protege" ($c -like 'FullyEncrypted*protection On*') $c }
function Verrouille($quoi, $mo) { $k = Ferme; $k = "$k $(Ouvre $x)"; Attend; Verifie "$quoi, verrouille et rouvert" ($k -eq '0 0') $k; Tout "$quoi, rouvert" $mo }
function Rebranche($quoi) { Dismount-DiskImage $d | Out-Null; Start-Sleep 1; $null = Diskpart "select vdisk file=$d", 'attach vdisk'; Start-Sleep 2; $script:dn = (Get-DiskImage $d).Number; $script:numero = $dn; $k = Ouvre $x; Attend; Verifie "$quoi, rebranche : rouvert" ($k -eq 0) $k }
# Un texte connu, ecrit dans tout l'espace libre, ne doit se trouver nulle part en clair sur le disque
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Clair {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  static byte[] Texte() { var b = new byte[1 << 20]; for (int i = 0; i < b.Length; i += 16) { BitConverter.GetBytes(0x1122334455667788L).CopyTo(b, i); BitConverter.GetBytes(0x0102030405060708L).CopyTo(b, i + 8); } return b; }
  public static int Remplit(string n) { var b = Texte(); int k = 0; using (var f = new FileStream(n, FileMode.Create, FileAccess.Write, FileShare.None, 1)) { try { for (; ; k++) f.Write(b, 0, b.Length); } catch (IOException) { } try { f.Flush(true); } catch (IOException) { } } return k; }
  public static string Cherche(int disque, long debut, long taille) { long clairs = 0, sondes = 0, premier = -1; using (var h = CreateFileW(@"\\.\PhysicalDrive" + disque, 0x80000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) using (var f = new FileStream(h, FileAccess.Read, 4096)) { var b = new byte[1 << 20]; f.Position = debut;
      for (long p = 0; p < taille; p += b.Length) { int n = f.Read(b, 0, (int) Math.Min(b.Length, taille - p)); for (int i = 0; i + 4096 <= n; i += 4096) { if (BitConverter.ToInt64(b, i) == 0x1122334455667788L) { clairs++; if (premier < 0) premier = p + i; } if (BitConverter.ToInt64(b, i) == 0x5346726573696552L) sondes++; } } }
    return clairs + " blocs en clair, " + sondes + " textes de la preuve, premier " + premier; }
}
'@
function Secret($quoi) { $n = [Clair]::Remplit("${r}clair"); $q = Get-Partition -DiskNumber $dn -PartitionNumber $pn; $c = [Clair]::Cherche($dn, $q.Offset, $q.Size); Verifie "$quoi : rien en clair sur le disque ($n Mo ecrits)" ($n -gt 20 -and $c -like '0 blocs en clair, 0 textes*') $c; [IO.File]::Delete("${r}clair") }

if ($env:ETAPE -eq 'plein') { . "$here\pendant.ps1"; return }
Note "[taille sous BitLocker] $([Proto]::Remplit($r, 60, 30))"; $null = Get-ItemProperty $etude; Demandes 'avant'; Zones $d
[Proto]::Travaille($r); Dit (Diskpart 'select volume V', 'extend size=100'); Attends 500; $e = [Proto]::Cesse($r); Verifie 'BitLocker, agrandi pendant des ecritures' ($e -eq '') $e; Demandes 'agrandir'
Tout 'BitLocker, agrandi' 500; Secret 'BitLocker, agrandi'; Verrouille 'BitLocker, agrandi' 500; Rebranche 'BitLocker, agrandi'; Tout 'BitLocker, agrandi, rebranche' 500; Zones $d
[Proto]::Travaille($r); Dit (Diskpart 'select volume V', 'shrink desired=50'); $e = [Proto]::Cesse($r); Verifie 'BitLocker, retreci pendant des ecritures' ($e -eq '') $e; Demandes 'retrecir'
Tout 'BitLocker, retreci' 450; Verrouille 'BitLocker, retreci' 450; Rebranche 'BitLocker, retreci'; Tout 'BitLocker, retreci, rebranche' 450; Zones $d
# Le disque part a des moments differents apres l'agrandissement de la partition
$mo = 450
# Un nombre negatif : le volume a deja grandi, et le disque part 0, 30 ou 150 ms plus tard
foreach ($ms in 0, 2000, 3000, 4000, -1, -31, -151) {
    Dit (Diskpart 'select volume V', 'extend size=50'); $v0 = $mo + 49; $h = Get-Date; if ($ms -lt 0) { while ([Proto]::Volume($x) -lt $v0 -and ((Get-Date) - $h).TotalSeconds -lt 60) { Start-Sleep -Milliseconds 5 }; Start-Sleep -Milliseconds (-1 - $ms) } else { Start-Sleep -Milliseconds $ms }; $avant = [Proto]::Volume($x); Rebranche "BitLocker, coupe $ms ms apres"; Demandes "coupe $ms"; $mo += 50; $v = [Proto]::Volume($x); $p = Partition
    Note "           avant $avant Mo, apres $v Mo, partition $p Mo ; $(Chiffrement)"; Verifie "BitLocker, coupe $ms ms apres : taille" ($p -eq $mo -and $v -le $mo -and $v -ge 449.9) "$v $p"; $c = [Proto]::Relit($r); Verifie "BitLocker, coupe $ms ms apres : fichiers" ($c -eq '') $c; $c = Fsck; Verifie "BitLocker, coupe $ms ms apres : reiserfsck" ($c -eq '') $c }
Dit (Diskpart 'select volume V', 'extend size=20'); $mo += 20; Attends $mo; Demandes 'apres les coupures'; Tout 'BitLocker, agrandi apres des coupures' $mo; Secret 'BitLocker, apres des coupures'; Verrouille 'BitLocker, apres des coupures' $mo
Remove-ItemProperty $pa TailleFve; Dit (Diskpart 'select volume V', 'extend size=20'); Verifie 'BitLocker : refuse de nouveau sans la valeur' ((Partition) -eq $mo) (Partition); $c = [Proto]::Relit($r); Verifie 'BitLocker, refuse : fichiers' ($c -eq '') $c
