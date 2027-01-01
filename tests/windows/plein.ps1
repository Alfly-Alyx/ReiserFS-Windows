# Volume BitLocker rempli jusqu'au bout, puis verrouille, deverrouille et relu en entier, plusieurs fois. Lance par bitlocker.ps1. ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Collections.Generic;
public static class Plein {
  static byte[] Octets(int i, int n) { var b = new byte[n]; new Random(i).NextBytes(b); return b; }
  public static SortedDictionary<int, int> Tailles = new SortedDictionary<int, int>(); public static string Fin = "";
  // De grands fichiers, puis de plus en plus petits, jusqu'a ce qu'il n'y ait plus de place
  public static void Remplit(string d) { int i = Tailles.Count == 0 ? 0 : 1000 * (1 + Max() / 1000);
    foreach (int n in new[] { 1000003, 100003, 10007, 1009 }) for (int k = 0; k < 900; k++, i++) {
      try { using (var f = new FileStream(d + "p" + i, FileMode.CreateNew)) { var b = Octets(i, n); f.Write(b, 0, n); } Dit("ecrits : " + Tailles.Count); Tailles[i] = n; }
      catch (Exception e) { Fin = n + " octets : " + e.Message; try { File.Delete(d + "p" + i); } catch { } i++; break; } } }
  static DateTime dit = DateTime.Now; static void Dit(string m) { if ((DateTime.Now - dit).TotalSeconds < 10) return; dit = DateTime.Now; Console.Out.WriteLine(DateTime.Now.ToString("HH:mm:ss") + "          " + m); Console.Out.Flush(); }
  static int Max() { int m = 0; foreach (var k in Tailles.Keys) m = k; return m; }
  public static void Efface(string d, int combien) { var l = new List<int>(Tailles.Keys); for (int j = 0; j < combien; j++) { int i = l[j * l.Count / combien]; File.Delete(d + "p" + i); Tailles.Remove(i); } }
  public static string Relit(string d) { int faux = 0, erreurs = 0; string premier = "";
    foreach (var p in Tailles) { Dit("relit p" + p.Key); try { var a = File.ReadAllBytes(d + "p" + p.Key); var b = Octets(p.Key, p.Value); int j = 0; while (j < a.Length && j < b.Length && a[j] == b[j]) j++;
        if (a.Length != b.Length || j < b.Length) { faux++; if (premier == "") premier = "p" + p.Key + " octet " + j + " sur " + p.Value; } }
      catch (Exception e) { erreurs++; if (premier == "") premier = "p" + p.Key + " : " + e.Message; } }
    return faux + " faux et " + erreurs + " illisibles sur " + Tailles.Count + (premier == "" ? "" : ", " + premier); }
}
'@
# Tout ce qu'on sait du volume a cet instant
function Toutes($c) { $c -match '^(\d+) sur \1\b' -and [int]$Matches[1] -ge 50 }      # tous les blocs des zones sont reserves
function Etape($quoi) {
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    $s = [Vol]::Systeme($r); Verifie "$quoi : monte" ($s -like '*RFSD*') $s
    $avant = "$zones"; Zones $d; if ("$zones" -ne $avant) { Note "         LES ZONES ONT CHANGE, avant : $avant" }
    $f = Fve; Note "         fichiers de BitLocker : '$f'"
    Get-ChildItem "${r}System Volume Information" -Force -ErrorAction SilentlyContinue | ForEach-Object { Note "           $($_.Name) $($_.Length) : $((& fsutil.exe file queryextents $_.FullName 2>&1 | Out-String) -replace '\s+', ' ')" }
    $c = Reserves; Verifie "$quoi : zones reservees" (Toutes $c) $c
    $c = [Plein]::Relit("${r}plein\"); Verifie "$quoi : tout se relit" ($c -like '0 faux et 0 illisibles*' -and [Plein]::Tailles.Count -gt 50) $c; Note "         $c"
    $c = [Etat]::Volume($x); Verifie "$quoi : pas dit abime" ($c -eq '0') $c
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$quoi : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
}
Note "         $((Get-CimInstance Win32_OperatingSystem).Caption) $([Environment]::OSVersion.Version)"
$d = "$t\plein.vhdx"; $dp = "$t\dp.txt"
$s = Chiffre $d 400; Verifie 'volume chiffre par BitLocker' ($s -like 'FullyEncrypted*') $s
if ($s -like 'FullyEncrypted*') {
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); $c = Reserves; Verifie 'zones reservees au formatage' (Toutes $c) "$c $o"
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    $null = New-Item -ItemType Directory "${r}plein"; [Plein]::Remplit("${r}plein\"); Note "         $([Plein]::Tailles.Count) fichiers, puis $([Plein]::Fin) ; libre : $((New-Object IO.DriveInfo 'V').AvailableFreeSpace)"
    Etape 'rempli'
    # Ce que BitLocker fait hors du verrouillage : une cle de plus, protection suspendue puis reprise, et enfin dechiffrement
    Remove-Item HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\EtudeFsctl -Recurse -ErrorAction SilentlyContinue; $null = New-Item HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\EtudeFsctl -Force
    # Sans place libre, BitLocker repond qu'il en manque
    [Plein]::Efface("${r}plein\", 4); Start-Sleep 5; Note "         libre avant l'arret : $((New-Object IO.DriveInfo 'V').AvailableFreeSpace)"
    $w = Get-CimInstance -Namespace root\cimv2\Security\MicrosoftVolumeEncryption Win32_EncryptableVolume | Where-Object DriveLetter -eq $x
    Note "         Decrypt : $('{0:x}' -f (Invoke-CimMethod -InputObject $w -MethodName Decrypt).ReturnValue)"
    $e = Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\EtudeFsctl; $e.PSObject.Properties | Where-Object Name -like 'fsctl*' | Group-Object { $_.Name.Substring(12) } | ForEach-Object { Note "         FSCTL refuse $($_.Name) : $($_.Count) fois" }
    Essaie 'dechiffrement demande' { Disable-BitLocker $x -ErrorAction Stop | Out-Null }
    for ($i = 0; $i -lt 60; $i++) { $s = Get-BitLockerVolume $x -ErrorAction SilentlyContinue; if ($i % 5 -eq 0) { Note "         $($s.VolumeStatus) $($s.EncryptionPercentage) %, fichiers de BitLocker : '$(Fve)'" }; if ("$($s.VolumeStatus)" -eq 'FullyDecrypted' -or ($i -ge 10 -and "$($s.VolumeStatus)" -like 'FullyEncrypted*')) { break }; if (-not $s -and $i -ge 15) { break }; Start-Sleep 2 }
    # Une fois le volume en clair, Windows ne le connait plus comme volume BitLocker : seul le debut du disque le dit
    $b = [Text.Encoding]::ASCII.GetString((Lit $numero $debut 4096), 0, 16) -replace '[^ -~]', '.'; $clair = "$($s.VolumeStatus)" -eq 'FullyDecrypted' -or ($b -notmatch 'FVE-FS|MSWIN' -and -not "$($s.VolumeStatus)")
    Note "         etat '$($s.VolumeStatus)', debut du disque '$b', fichiers de BitLocker : '$(Fve)'"
    $c = [Plein]::Relit("${r}plein\"); Verifie 'dechiffrement : tout se relit' ($c -like '0 faux et 0 illisibles*') $c
    if ($clair) {
        Dismount-DiskImage $d | Out-Null; Start-Sleep 2; $null = Diskpart "select vdisk file=$d", 'attach vdisk'; Start-Sleep 4
        $s = [Vol]::Systeme($r); Verifie 'dechiffre, rebranche : monte' ($s -like '*RFSD*') $s
        $c = [Plein]::Relit("${r}plein\"); Verifie 'dechiffre, rebranche : tout se relit' ($c -like '0 faux et 0 illisibles*') $c; Note "         $c"
        Essaie 'dechiffre : s''ecrit' { [Plein]::Efface("${r}plein\", 5); [IO.File]::WriteAllText("${r}apres", 'x') }
        $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie 'dechiffre : reiserfsck' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    } else { Verifie 'BitLocker desactive jusqu''au bout' $false "$($s.VolumeStatus)" }
    # Etude : et l'activer de nouveau sur ce volume rempli, maintenant en clair ?
    if ($clair) {
        Remove-Item HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\EtudeFsctl -Recurse; $null = New-Item HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\EtudeFsctl -Force
        try { Enable-BitLocker $x -EncryptionMethod XtsAes128 -PasswordProtector -Password $secret -ErrorAction Stop | Out-Null; Note '         activation acceptee' } catch { Note "         activation refusee : $_" }
        for ($i = 0; $i -lt 30; $i++) { $q = Get-BitLockerVolume $x -ErrorAction SilentlyContinue; if ("$($q.VolumeStatus)" -in 'FullyEncrypted', 'FullyDecrypted') { break }; Start-Sleep 2 }
        Note "         apres activation : $($q.VolumeStatus) $($q.EncryptionPercentage) %, $([Plein]::Relit("${r}plein\")), fichiers de BitLocker : '$(Fve)'"
        $e = Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\EtudeFsctl; $e.PSObject.Properties | Where-Object Name -like 'fsctl*' | Group-Object { $_.Name.Substring(12) } | ForEach-Object { Note "         FSCTL refuse $($_.Name) : $($_.Count) fois" }
        $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Note "         reiserfsck apres activation : $LASTEXITCODE $o"
    }
    Get-WinEvent -FilterHashtable @{ LogName = 'System', 'Microsoft-Windows-BitLocker/BitLocker Management'; Level = 1, 2, 3 } -MaxEvents 200 -ErrorAction SilentlyContinue | Where-Object { $_.ProviderName -like '*BitLocker*' -or $_.ProviderName -in 'Ntfs', 'rfsd', 'disk' } | Select-Object -First 12 | ForEach-Object { Note "         evenement $($_.ProviderName) $($_.Id) : $(("$($_.Message)" -split "`n")[0])" }
    $null = Ferme
}
Dismount-DiskImage $d | Out-Null

# BitLocker To Go, celui des cles USB : demande a BitLocker directement, avec sa partition FAT32 de lecture. Sa quatrieme
# zone fait plusieurs Mo. Server 2025 le refuse.
function ToGo($d, $mo) {
    $null = Diskpart "create vdisk file=$d maximum=$mo type=expandable", 'attach vdisk', 'create partition primary', 'format fs=exfat quick', 'assign letter=V'
    $v = Get-CimInstance -Namespace root\cimv2\Security\MicrosoftVolumeEncryption Win32_EncryptableVolume | Where-Object DriveLetter -eq $x
    $etapes = @(('PrepareVolume', @{ DiscoveryVolumeType = 'FAT32'; ForceEncryptionType = [uint32]0 }),
        ('ProtectKeyWithPassphrase', @{ FriendlyName = 'essai'; PassPhrase = (New-Object Net.NetworkCredential '', $secret).Password }),
        ('Encrypt', @{ EncryptionMethod = [uint32]6; EncryptionFlags = [uint32]1 }))
    foreach ($e in $etapes) {
        $k = (Invoke-CimMethod -InputObject $v -MethodName $e[0] -Arguments $e[1]).ReturnValue
        if ($k) { return '{0} : {1:x}' -f $e[0], $k }
    }
    for ($i = 0; $i -lt 60; $i++) { $s = "$((Get-BitLockerVolume $x -ErrorAction SilentlyContinue).VolumeStatus)"; if ($s -like 'FullyEncrypted*') { Zones $d; break }; Start-Sleep 2 }
    $s
}
Note '[bitlocker] BitLocker To Go'
$d = "$t\togo.vhdx"; $s = ToGo $d 256; Note "         $s"
$b = if ($s -like 'FullyEncrypted*') { Lit $numero $debut 4096 } else { New-Object byte[] 4096 }
if ([Text.Encoding]::ASCII.GetString($b, 3, 8) -eq 'MSWIN4.1') { Verifie 'To Go : reconnu a sa marque' ([BitConverter]::ToString($b, 424, 4) -eq '3B-D6-67-49') ([BitConverter]::ToString($b, 424, 16)) }
if ([BitConverter]::ToString($b, 424, 4) -ne '3B-D6-67-49') { Note '         cette machine ne cree pas de volume BitLocker To Go : rien d''essaye' }
else {
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); $k = $LASTEXITCODE; Note "         mkreiserfs : $k $o"
    if ($k) { Verifie 'To Go : formatage refuse, avec une raison' ($o -match 'BitLocker') $o }
    else {
        $c = Reserves; Verifie 'To Go : zones reservees au formatage' (Toutes $c) $c; Note "         $c"
        for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
        [Plein]::Tailles.Clear(); $null = New-Item -ItemType Directory "${r}plein"; [Plein]::Remplit("${r}plein\"); Note "         $([Plein]::Tailles.Count) fichiers, puis $([Plein]::Fin)"
        $c = Ferme; Verifie 'To Go : verrouille' ($c -eq 0) $c; $c = Ouvre $x; Verifie 'To Go : deverrouille' ($c -eq 0) (Verrou)
        Etape 'To Go'
        $o = Lance 'python' @('-I', "$here\brut.py", '\\.\V:', "$t\ecrit.img"); Start-Sleep 2
        $s = [Vol]::Systeme($r); Verifie 'To Go, zones non reservees : monte' ($s -like '*RFSD*') "$s $o"
        Refuse 'To Go, zones non reservees : lecture seule' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
    }
    $null = Ferme
}
Dismount-DiskImage $d | Out-Null
