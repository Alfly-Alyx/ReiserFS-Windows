# ETUDE : le disque part pendant que BitLocker prend la place ajoutee, et on agrandit de nouveau tout de suite apres.
# Lance par bitlocker.ps1, etape "plein" de cette branche d'etude. ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Collections.Generic;
public static class Place {
  // Chaque page de 4 Kio porte la marque que Clair cherche, puis un contenu qui depend de sa place
  static void Page(byte[] b, int o, long k) { ulong v = (ulong) k * 0x9E3779B97F4A7C15UL + 1; BitConverter.GetBytes(0x1122334455667788L).CopyTo(b, o); for (int i = 8; i < 4096; i += 8) { v ^= v << 13; v ^= v >> 7; v ^= v << 17; BitConverter.GetBytes(v).CopyTo(b, o + i); } }
  static byte[] Bloc(long n) { var b = new byte[1 << 20]; for (int i = 0; i < 256; i++) Page(b, i * 4096, n * 256 + i); return b; }
  static int mo;
  public static int Remplit(string n) { mo = 0; using (var f = new FileStream(n, FileMode.Create, FileAccess.Write, FileShare.None, 1)) { try { for (; ; mo++) f.Write(Bloc(mo), 0, 1 << 20); } catch (IOException) { } f.Flush(true); } return mo; }
  public static string Relit(string n) { int faux = 0, premier = -1; try { using (var f = new FileStream(n, FileMode.Open, FileAccess.Read, FileShare.Read, 4096, (FileOptions) 0x20000000)) { var b = new byte[1 << 20]; for (int k = 0; k < mo; k++) { int l = f.Read(b, 0, b.Length); var a = Bloc(k); bool bon = l == b.Length; for (int i = 0; bon && i < l; i += 8) bon = BitConverter.ToInt64(a, i) == BitConverter.ToInt64(b, i); if (!bon) { faux++; if (premier < 0) premier = k; } } } } catch (Exception e) { return e.Message; }
    return faux == 0 ? "" : faux + " Mo faux sur " + mo + ", premier " + premier; }
}
'@
# Jusqu'ou BitLocker dit avoir chiffre, dans ses trois copies, en Mo
function Chiffree { @($zones[0..2] | ForEach-Object { [Math]::Round([BitConverter]::ToInt64((Lit $numero ($debut + [long]($_ -split ':')[0]) 4096), 16) / 1MB, 1) }) -join ' ' }
function Etat2 { "$(Chiffrement) ; chiffre jusqu'a $(Chiffree) Mo ; ReiserFS $([Proto]::Volume($x)) Mo, partition $(Partition) Mo" }
function Cle { Unlock-BitLocker $x -RecoveryPassword $cle -ErrorAction Continue | Out-Null; Start-Sleep 1; Attend; if ((Verrou) -eq 'Unlocked') { 0 } else { 1 } }
function Relu($quoi) { $c = "$([Proto]::Relit($r))$([Place]::Relit("${r}place"))"; Verifie "$quoi : fichiers et place ajoutee identiques" ($c -eq '') $c }
foreach ($genre in 'place utilisee', 'tout chiffre') {
    $d = "$t\pendant.vhdx"; Dismount-DiskImage $d -ErrorAction SilentlyContinue | Out-Null; Remove-Item $d -ErrorAction SilentlyContinue
    $null = Diskpart "create vdisk file=$d maximum=1800 type=expandable", 'attach vdisk', 'create partition primary size=400', 'format fs=ntfs quick', 'assign letter=V'
    Enable-BitLocker $x -EncryptionMethod XtsAes128 -PasswordProtector -Password $secret -UsedSpaceOnly:($genre -ne 'tout chiffre') -ErrorAction Continue | Out-Null
    $cle = (Add-BitLockerKeyProtector $x -RecoveryPasswordProtector -WarningAction SilentlyContinue).KeyProtector | Where-Object RecoveryPassword | Select-Object -First 1 -ExpandProperty RecoveryPassword
    for ($i = 0; $i -lt 60; $i++) { $s = Get-BitLockerVolume $x -ErrorAction SilentlyContinue; if ("$($s.VolumeStatus)" -like 'FullyEncrypted*' -and "$($s.ProtectionStatus)" -eq 'On') { break }; Start-Sleep 2 }
    Verifie "$genre : chiffre" ("$($s.VolumeStatus)" -like 'FullyEncrypted*' -and $cle); Zones $d; $dn = $numero; $pn = (Get-Partition -DriveLetter V).PartitionNumber
    $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend; Note "[$genre] $([Proto]::Remplit($r, 60, 30))"; $null = Demandes 'avant'; $mo = 400
    # Plusieurs agrandissements de suite, sans attendre entre eux, pendant des ecritures
    [Proto]::Travaille($r); foreach ($k in 1..5) { Dit (Diskpart 'select volume V', 'extend size=24'); $mo += 24; Note "           agrandissement $k : ReiserFS $([Proto]::Volume($x)) Mo" }; Attends $mo; $e = [Proto]::Cesse($r)
    Verifie "$genre, cinq agrandissements de suite, pendant des ecritures" ($e -eq '') $e; Demandes 'de suite'; $q = "$genre, cinq de suite"; $n = [Place]::Remplit("${r}place"); Tout $q $mo; Relu $q
    $z = Get-Partition -DiskNumber $dn -PartitionNumber $pn; $c = [Clair]::Cherche($dn, $z.Offset, $z.Size); Verifie "$q : rien en clair sur le disque ($n Mo ecrits)" ($n -gt 50 -and $c -like '0 blocs en clair, 0 textes*') $c
    $k = Ferme; $k = "$k $(Cle)"; Verifie "$q : rouvert avec la cle de recuperation" ($k -eq '0 0') $k; Relu "$q, cle de recuperation"; $c = Fsck; Verifie "$q, rouvert : reiserfsck" ($c -eq '') $c; [IO.File]::Delete("${r}place")
    foreach ($ms in 0, 1000, 2500) {
        $q = "$genre, disque parti $ms ms apres"; Note "           avant : $(Etat2)"
        Dit (Diskpart 'select volume V', 'extend size=300'); Start-Sleep -Milliseconds $ms; $mo += 300; Dismount-DiskImage $d | Out-Null
        $null = Diskpart "select vdisk file=$d", 'attach vdisk'; $script:dn = $script:numero = (Get-DiskImage $d).Number
        for ($i = 0; $i -lt 20 -and (Verrou) -ne 'Unlocked'; $i++) { Start-Sleep -Milliseconds 300; Unlock-BitLocker $x -Password $secret -ErrorAction SilentlyContinue | Out-Null }; $e = Etat2; Note "           au retour : $e"; if ($e -like '*Suspended*' -or $e -like '*Paused*') { Note '           CAS CHERCHE : chiffrement suspendu' }
        # Tout de suite, sans attendre BitLocker
        Attend; Dit (Diskpart 'select volume V', 'extend size=50'); $mo += 50; Note "           agrandi de nouveau : $(Etat2)"; Attends $mo
        if ((Chiffrement) -notlike 'FullyEncrypted*') { Note "           manage-bde -resume : $((Lance 'manage-bde.exe' @('-resume', $x)) -replace '\s+', ' ')"; Attends $mo }
        for ($i = 0; $i -lt 30 -and (Chiffrement) -notlike 'FullyEncrypted*'; $i++) { Start-Sleep 1 }
        Demandes $ms; $e = Etat2; Note "           ensuite : $e"; $v = [Proto]::Volume($x); Verifie "$q : agrandi et protege" ([Math]::Abs($v - $mo) -lt 0.1 -and (Partition) -eq $mo -and $e -like 'FullyEncrypted*protection On*') $e
        $n = [Place]::Remplit("${r}place"); Relu $q; $z = Get-Partition -DiskNumber $dn -PartitionNumber $pn; $c = [Clair]::Cherche($dn, $z.Offset, $z.Size); Verifie "$q : rien en clair sur le disque ($n Mo ecrits)" ($n -gt $mo - 150 -and $c -like '0 blocs en clair, 0 textes*') $c
        $k = Ferme; $k = "$k $(Cle)"; Verifie "$q : rouvert avec la cle de recuperation" ($k -eq '0 0') $k; Relu "$q, cle de recuperation"
        Rebranche $q; Relu "$q, rebranche"; $c = Fsck; Verifie "$q : reiserfsck" ($c -eq '') $c; [IO.File]::Delete("${r}place") }
}
