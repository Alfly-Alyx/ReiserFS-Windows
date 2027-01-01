# Un disque qui refuse des ecritures : un VHD qui grandit, sur un volume plein. Rien ne doit se perdre en silence.
# Lance par ecriture.ps1. ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Collections.Generic;
public static class Perte {
  public static SortedDictionary<string, string> Dit = new SortedDictionary<string, string>();   // ce que le programme a appris : "" si tout allait bien
  static byte[] Contenu(string n) { int g = 17; foreach (char c in n) g = g * 31 + c; var r = new Random(g); var b = new byte[n[0] == 'p' ? 3000 : 3000000 + r.Next(90000)]; r.NextBytes(b); return b; }
  static string Message(Exception e) { return e.HResult.ToString("x") + " " + e.Message; }
  // g : gros, comme une copie ; v : gros, puis FlushFileBuffers ; p : petit
  public static void Ecrit(string d, string n) { var b = Contenu(n); string m = "";
    try { using (var f = new FileStream(d + n, FileMode.Create, FileAccess.Write, FileShare.Read, 1)) { for (int k = 0; k < b.Length; k += 65536) f.Write(b, k, Math.Min(65536, b.Length - k)); if (n[0] == 'v') f.Flush(true); } } catch (Exception e) { m = Message(e); } Dit[n] = m; }
  public static string Vide(string d) { try { using (var f = new FileStream(d, FileMode.Open, FileAccess.ReadWrite)) f.Flush(true); return ""; } catch (Exception e) { return Message(e); } }
  // Les fichiers que le programme croit bons et qui ne le sont pas
  public static List<string> Faux(string d) { var l = new List<string>(); foreach (var p in Dit) { if (p.Value != "") continue; bool bon = false; try { var a = File.ReadAllBytes(d + p.Key); var b = Contenu(p.Key); bon = a.Length == b.Length; for (int k = 0; bon && k < b.Length; k++) bon = a[k] == b[k]; } catch (IOException) { } if (!bon) l.Add(p.Key); } return l; }
}
'@
$cle = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters'
$null = @("create vdisk file=$t\hote.vhdx maximum=600 type=expandable", 'attach vdisk', 'create partition primary', 'format fs=ntfs quick', 'assign letter=H') | diskpart.exe
function Bourre { $f = [IO.File]::Create('H:\bourre'); $n = (New-Object IO.DriveInfo 'H').AvailableFreeSpace; try { $f.SetLength($n - ($n % 65536)) } catch { Note "         $_" }; $f.Dispose(); Note "         reste sur l'hote : $((New-Object IO.DriveInfo 'H').AvailableFreeSpace)" }
function Evenements { @(Get-WinEvent -FilterHashtable @{ LogName = 'System'; StartTime = $script:depuis } -ErrorAction SilentlyContinue | Where-Object { $_.Id -in 50, 26, 140, 141, 57, 137 }) }
# Un disque qui refuse ne doit pas etre assailli : ce qu'il recoit en cinq secondes, une fois la copie finie
function Assaut($n) { $l = { $s = [uint64]0; Get-CimInstance Win32_PerfRawData_PerfDisk_PhysicalDisk | Where-Object { $_.Name -match "^$n( |$)" } | ForEach-Object { $s += $_.DiskWritesPersec }; $s }; $a = & $l; Start-Sleep 5; (& $l) - $a }
function Dit($e) { "$($e.ProviderName) $($e.Id) : $(@($e.Properties | ForEach-Object { if ($_.Value -is [string]) { $_.Value } }) -join ' | ')$(if ($e.Id -eq 50) { ' ; etat ' + (@($e.Properties | ForEach-Object { if ($_.Value -is [byte[]]) { [BitConverter]::ToString($_.Value) } }) -join ' ') })" }
foreach ($cas in 'NTFS, contenu', 'interne, contenu', 'USB, contenu', 'NTFS, direct', 'interne, direct', 'USB, direct', 'interne, journal', 'USB, journal') {
    $mode, $quoi = $cas -split ', '; Note "[refus] $cas"
    Remove-Item H:\bourre, H:\petit.vhd* -ErrorAction SilentlyContinue
    if ($mode -eq 'NTFS') {
        $d = 'H:\petit.vhdx'
        $null = @("create vdisk file=$d maximum=200 type=expandable", 'attach vdisk', 'create partition primary', 'format fs=ntfs quick', 'assign') | diskpart.exe
    } else {
        $null = New-ItemProperty $cle SyncOnClose -PropertyType DWord -Value ([int]($mode -eq 'USB')) -Force
        $d = 'H:\petit.vhd'
        python -I "$here\disque.py" "$t\ecrit.img" "$t\fixe.vhd" gpt
        Note "         $(python -I "$here\dynamique.py" "$t\fixe.vhd" $d $(if ($quoi -eq 'journal') { '4-32', 'sauf' } else { '0-40' }))"
        $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite
    }
    $r = "$(Lettre $d):\"; $x = $r.Substring(0, 2)
    if ($quoi -eq 'direct') { [IO.File]::WriteAllBytes("${r}ajout", (New-Object byte[] 100000)); $f = [IO.File]::Create("${r}trous"); $f.SetLength(70MB); $f.Dispose(); $null = [Perte]::Vide("${r}ajout"); $avant = '' }
    Bourre
    $depuis = Get-Date; [Perte]::Dit.Clear(); Start-Sleep 1
    if ($quoi -eq 'contenu') { foreach ($i in 1..8) { [Perte]::Ecrit($r, "g$i"); [Perte]::Ecrit($r, "v$i"); [Perte]::Ecrit($r, "p$i") } }
    elseif ($quoi -eq 'journal') { foreach ($i in 1..1500) { [Perte]::Ecrit($r, "p$i"); if ([Perte]::Dit["p$i"]) { break }; if ($mode -eq 'interne' -and $i % 3 -eq 0) { if ([Perte]::Vide("${r}p$i")) { break } } elseif ($i % 50 -eq 0) { Start-Sleep -Milliseconds 1200 } } }
    # 48 Mo : plus que ce que les blocs deja donnes au disque virtuel peuvent recevoir.
    # Ecritures directes refusees : un ajout rend la taille d'avant, un trou reste a zero. Seules dans leur tour : Windows retire
    # parfois le disque virtuel (NTFS y perd aussi sa lettre) quelques secondes apres les premiers refus
    if ($quoi -eq 'direct') {
        $z = New-Object byte[] 48MB; for ($i = 0; $i -lt $z.Length; $i += 1000) { $z[$i] = 90 }; $non = 0
        $deux = @('ajout', 100000), @('trous', 10MB); if ($mode -eq 'USB') { $deux = $deux[1], $deux[0] }
        foreach ($q in $deux) {
            $m = ''; $f = try { New-Object IO.FileStream "${r}$($q[0])", 'Open', 'ReadWrite', 'ReadWrite', 1, 'WriteThrough' } catch { Note "         $($q[0]) : ouverture $_"; $null }
            if (-not $f) { $la = Test-Path $r; Note "         volume encore la : $la"; if ($la -and $mode -ne 'NTFS') { Verifie "$cas : $($q[0]) s'ouvre" $false }; continue }
            try { $null = $f.Seek($q[1], 'Begin'); $f.Write($z, 0, $z.Length) } catch { $m = "$($_.Exception.InnerException.Message)"; $non++ }; try { $f.Dispose() } catch { }
            $l = try { (Get-Item "${r}$($q[0])").Length } catch { -1 }; Note "         $($q[0]) : '$m', taille $l"; if ($q[0] -eq 'ajout') { $avant = $l }
            if ($m -and $l -ge 0 -and $mode -ne 'NTFS') {
                # Tout envoye, puis la fin refusee : jusqu'au prochain montage, la memoire garde la taille neuve ; le disque, l'ancienne
                if ($q[0] -eq 'ajout' -and $l -eq 100000 + $z.Length) { Note '         ajout : seule la fin a ete refusee, le disque doit garder 100000'; $avant = 100000 }
                else { Verifie "$cas : $($q[0]) refuse, meme taille qu'avant" ($l -eq $(if ($q[0] -eq 'ajout') { 100000 } else { 70MB })) $l }
                try { $lu = [IO.File]::ReadAllBytes("${r}$($q[0])"); $k = 0; for ($i = [int]$q[1]; $i -lt [Math]::Min($lu.Length, $q[1] + $z.Length); $i += 100) { if ($lu[$i] -ne 0 -and $lu[$i] -ne $z[$i - $q[1]]) { $k++ } }; Verifie "$cas : $($q[0]) refuse, rien d'etranger dedans" ($k -eq 0) $k } catch { Note "         relecture : $_" }
            }
        }
        if ($mode -ne 'NTFS') { Verifie "$cas : le disque a bien refuse" ($non -gt 0) $non }
        Detache $d; Start-Sleep 2; Remove-Item H:\bourre
        if ($mode -ne 'NTFS') { $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite; $r = "$(Lettre $d):\"
            $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $r.Substring(0, 2)); Verifie "$cas : reiserfsck apres un nouveau branchement" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
            $l = (Get-Item "${r}ajout").Length; if ($avant -ge 100000) { Verifie "$cas : taille gardee apres un nouveau branchement" ($l -eq $avant) "$avant, $l" }; Detache $d }
        continue
    }
    Start-Sleep 25
    $refus = @([Perte]::Dit.GetEnumerator() | Where-Object Value); $v = @([Perte]::Dit.GetEnumerator() | Where-Object { -not $_.Value })
    Note "         $([Perte]::Dit.Count) fichiers, $($refus.Count) erreurs dites au programme : $(@($refus | Select-Object -First 12 | ForEach-Object Key) -join ' ')"
    @($refus | ForEach-Object Value | Sort-Object -Unique) | Select-Object -First 4 | ForEach-Object { Note "           $_" }
    $a = Assaut (Get-DiskImage $d).Number; Note "         ecritures recues dans les 5 s suivantes : $a"; if ($mode -ne 'NTFS') { Verifie "$cas : pas d'essais en boucle" ($a -lt 50) $a }
    if ($quoi -eq 'journal') { Verifie "$cas : FlushFileBuffers rend l'erreur" ([Perte]::Vide("${r}p1") -ne ''); Refuse "$cas : plus rien ne s'ecrit" { [IO.File]::WriteAllText("${r}encore", 'x') } }
    $e = Evenements; $dit = @($e | ForEach-Object { Dit $_ })
    $dit | Group-Object | Select-Object -First 25 | ForEach-Object { Note "           $($_.Count) x $($_.Name)" }
    Detache $d; Start-Sleep 2; $dit = @(Evenements | ForEach-Object { Dit $_ })
    Remove-Item H:\bourre
    if ($mode -eq 'NTFS') { $null = Mount-DiskImage $d -StorageType VHDX -Access ReadWrite } else { $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite }
    $r = "$(Lettre $d):\"
    $faux = [Perte]::Faux($r); Note "         $($faux.Count) fichiers abimes que le programme croit bons : $($faux -join ' ')"
    $muets = @($faux | Where-Object { $n = $_; -not ($dit | Where-Object { $_ -match "[\\/]$n( |$)" }) })
    if ($mode -ne 'NTFS') {
        Verifie "$cas : le disque a bien refuse des ecritures" ($refus.Count + $faux.Count -gt 0)
        Verifie "$cas : FlushFileBuffers n'a jamais menti" (-not ($faux | Where-Object { $_ -like 'v*' })) "$faux"
        if ($mode -eq 'USB' -and $quoi -eq 'contenu') { Verifie "$cas : l'erreur est rendue au programme" ($faux.Count -eq 0) "$faux" }
        # Un journal perdu est dit une fois, au nom du volume
        $volume = @($dit | Where-Object { $_ -match 'rfsd 50 : .*\\Device\\HarddiskVolume\d+( |$)' }).Count
        Verifie "$cas : aucune perte en silence" ($muets.Count -eq 0 -or $volume -gt 0) "$muets"
        $deux = @($dit | Where-Object { $_ -match '^rfsd 50 ' } | Group-Object | Where-Object Count -gt 1 | ForEach-Object Name); Verifie "$cas : chaque perte dite une seule fois" ($deux.Count -eq 0) "$deux"
        if ($quoi -eq 'journal') { Verifie "$cas : evenement 50 au nom du volume" ($volume -gt 0) "$dit" }
        $x = $r.Substring(0, 2); $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$cas : reiserfsck apres un nouveau branchement" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
        Essaie "$cas : le volume s'ecrit de nouveau" { [IO.File]::WriteAllText("${r}apres", 'x') }
    } else { Note "         NTFS : $($muets.Count) sans evenement a leur nom : $($muets -join ' ')" }
    Detache $d
}
# Une simple copie, sans FlushFileBuffers, puis aussitot la fin du volume : Windows n'a pas encore ecrit de lui-meme
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Fin {
  [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint c, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError = true)] static extern bool FlushFileBuffers(SafeFileHandle h);
  [DllImport("kernel32", SetLastError = true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int ni, byte[] o, int no, out int r, IntPtr v);
  static string Rendu(bool b) { return b ? "0" : Marshal.GetLastWin32Error().ToString(); }
  public static string Fait(string volume, string quoi) { int r;
    using (var h = CreateFileW(@"\\.\" + volume, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
      if (h.IsInvalid) return "ouverture " + Marshal.GetLastWin32Error();
      if (quoi == "vidage") return Rendu(FlushFileBuffers(h));
      if (quoi == "demontage") return Rendu(DeviceIoControl(h, 0x90020, null, 0, null, 0, out r, IntPtr.Zero));
      string s = ""; for (int k = 0; k < (quoi == "verrou" ? 1 : 20); k++) { s = Rendu(DeviceIoControl(h, 0x90018, null, 0, null, 0, out r, IntPtr.Zero)); if (s == "0") break; System.Threading.Thread.Sleep(100); }
      return s; } }
  // Ouvert sans cache, et ferme : le contenu en attente est ecrit, puis le cache jete
  public static string SansCache(string f) { using (var h = CreateFileW(f, 0x80000000, 7, IntPtr.Zero, 3, 0x20000000, IntPtr.Zero)) return h.IsInvalid ? Marshal.GetLastWin32Error().ToString() : "0"; }
}
'@
# Un refus qui ne dure pas : le cache a la seule copie, et ne doit pas etre jete avant que le disque l'accepte
foreach ($mode in 'NTFS', 'interne') { foreach ($quoi in 'verrouillage', 'ouverture sans cache') { $fait = $false; foreach ($essai in 1..3) { if ($fait) { continue }
    $cas = "$mode, refus passager, $quoi"; Note "[refus] $cas, essai $essai"
    Remove-Item H:\bourre, H:\petit.vhd* -ErrorAction SilentlyContinue
    if ($mode -eq 'NTFS') { $d = 'H:\petit.vhdx'; $type = 'VHDX'; $null = @("create vdisk file=$d maximum=200 type=expandable", 'attach vdisk', 'create partition primary', 'format fs=ntfs quick', 'assign') | diskpart.exe }
    else { $null = New-ItemProperty $cle SyncOnClose -PropertyType DWord -Value 0 -Force; $d = 'H:\petit.vhd'; $type = 'VHD'
        python -I "$here\disque.py" "$t\ecrit.img" "$t\fixe.vhd" gpt; $null = python -I "$here\dynamique.py" "$t\fixe.vhd" $d '0-40'; $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite }
    $r = "$(Lettre $d):\"; $x = $r.Substring(0, 2); [IO.File]::WriteAllText("${r}amorce", 'x'); $null = [Perte]::Vide("${r}amorce"); Bourre; [Perte]::Dit.Clear()
    foreach ($i in 1..4) { [Perte]::Ecrit($r, "g$i") }
    $rendu = if ($quoi -eq 'verrouillage') { [Fin]::Fait($x, 'verrou') } else { @(1..4 | ForEach-Object { [Fin]::SansCache("${r}g$_") }) -join ' ' }
    Remove-Item H:\bourre
    $v = @(1..4 | ForEach-Object { [Perte]::Vide("${r}g$_") }); $v = @(1..4 | ForEach-Object { [Perte]::Vide("${r}g$_") }); $la = Test-Path "${r}amorce"
    $refus = @([Perte]::Dit.GetEnumerator() | Where-Object Value).Count
    Note "         rendu : $rendu ; erreurs dites au programme : $refus ; volume encore la : $la ; puis : $($v -join ' ')"
    $faux = if ($la) { @([Perte]::Faux($r)) } else { @() }
    Detache $d; Start-Sleep 1
    if ($la -and $refus -eq 0) { $fait = $true; $null = Mount-DiskImage $d -StorageType $type -Access ReadWrite; $r = "$(Lettre $d):\"; $apres = @([Perte]::Faux($r)); Note "         faux tout de suite : $faux ; apres un nouveau branchement : $apres"
        if ($mode -ne 'NTFS') {
            if ($quoi -eq 'verrouillage') { Verifie "$cas : verrouillage refuse" ($rendu -ne '0') $rendu }
            Verifie "$cas : aucun fichier perdu" ($faux.Count + $apres.Count -eq 0) "$faux ; $apres"
            $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $r.Substring(0, 2)); Verifie "$cas : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o" }
        Detache $d } }
    if (-not $fait -and $mode -ne 'NTFS') { Verifie "$cas : essai fait" $false 'Windows a retire le disque trois fois' } } }
foreach ($cas in 'NTFS, vidage', 'interne, vidage', 'NTFS, verrouillage', 'interne, verrouillage', 'NTFS, demontage', 'interne, demontage', 'NTFS, hors ligne', 'interne, hors ligne', 'NTFS, retrait', 'interne, retrait', 'NTFS, lecture seule', 'interne, lecture seule', 'USB, lecture seule') {
    $mode, $quoi = $cas -split ', '; Note "[refus] simple copie, puis aussitot : $cas"
    Remove-Item H:\bourre, H:\petit.vhd* -ErrorAction SilentlyContinue
    if ($mode -eq 'NTFS') { $d = 'H:\petit.vhdx'; $type = 'VHDX'; $null = @("create vdisk file=$d maximum=200 type=expandable", 'attach vdisk', 'create partition primary', 'format fs=ntfs quick', 'assign') | diskpart.exe }
    else {
        $null = New-ItemProperty $cle SyncOnClose -PropertyType DWord -Value ([int]($mode -eq 'USB')) -Force; $d = 'H:\petit.vhd'; $type = 'VHD'
        python -I "$here\disque.py" "$t\ecrit.img" "$t\fixe.vhd" gpt; $null = python -I "$here\dynamique.py" "$t\fixe.vhd" $d '0-40'; $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite
    }
    $r = "$(Lettre $d):\"; $x = $r.Substring(0, 2); $numero = (Get-DiskImage $d).Number; if ($quoi -ne 'lecture seule') { Bourre }
    [IO.File]::WriteAllText("${r}amorce", 'x'); $depuis = Get-Date; [Perte]::Dit.Clear(); Start-Sleep 2
    foreach ($i in 1..8) { [Perte]::Ecrit($r, "g$i"); [Perte]::Ecrit($r, "p$i"); if ($i -eq 4 -and $quoi -eq 'lecture seule') { Set-Disk $numero -IsReadOnly $true } }
    $rendu = switch ($quoi) { 'hors ligne' { try { Set-Disk $numero -IsOffline $true -ErrorAction Stop; '0' } catch { "$_" } } 'lecture seule' { Start-Sleep 15; "ecritures recues dans les 5 s suivantes : $(Assaut $numero)" } 'retrait' { Dismount-DiskImage $d | Out-Null; '0' } default { [Fin]::Fait($x, $quoi) } }
    Start-Sleep 2; $dit = @(Evenements | ForEach-Object { Dit $_ }); $pendant = @($dit | Where-Object { $_ -match '^(rfsd|Ntfs|Microsoft-Windows-Ntfs) ' }).Count
    $refus = @([Perte]::Dit.GetEnumerator() | Where-Object Value)
    Note "         rendu : $rendu ; $($refus.Count) erreurs dites au programme ; $pendant evenements a cet instant"
    @($refus | ForEach-Object Value | Sort-Object -Unique) | Select-Object -First 3 | ForEach-Object { Note "           $_" }
    if ($quoi -eq 'lecture seule') { Set-Disk $numero -IsReadOnly $false -ErrorAction SilentlyContinue }
    if ($quoi -eq 'hors ligne') { Set-Disk $numero -IsOffline $false -ErrorAction SilentlyContinue }
    Dismount-DiskImage $d -ErrorAction SilentlyContinue | Out-Null; Start-Sleep 3
    $dit = @(Evenements | ForEach-Object { Dit $_ }); $dit | Group-Object | Select-Object -First 12 | ForEach-Object { Note "           $($_.Count) x $($_.Name)" }
    Remove-Item H:\bourre -ErrorAction SilentlyContinue; $null = Mount-DiskImage $d -StorageType $type -Access ReadWrite; $r = "$(Lettre $d):\"
    $faux = [Perte]::Faux($r); $muets = @($faux | Where-Object { $n = $_; -not ($dit | Where-Object { $_ -match "[\\/]$n( |$)" }) })
    $volume = @($dit | Where-Object { $_ -match 'rfsd 50 : .*\\Device\\HarddiskVolume\d+( |$)' }).Count
    Note "         $($faux.Count) fichiers abimes que le programme croit bons : $($faux -join ' ') ; sans evenement a leur nom : $($muets -join ' ') ; au nom du volume : $volume"
    $deux = @($faux | Where-Object { $n = $_; @($dit | Where-Object { $_ -match "[\\/]$n( |$)" }).Count -gt 1 }); Note "         annonces plus d'une fois, tous evenements compris : $deux"
    if ($mode -ne 'NTFS') {
        if ($quoi -eq 'lecture seule') { Verifie "$cas : pas d'essais en boucle" ([int]($rendu -replace '.* : ') -lt 50) $rendu }
        Verifie "$cas : le disque a bien refuse des ecritures" ($refus.Count + $faux.Count -gt 0)
        Verifie "$cas : perte dite des cet instant" ($faux.Count -eq 0 -or $pendant -gt 0) "$dit"
        Verifie "$cas : aucune perte en silence" ($muets.Count -eq 0 -or $volume -gt 0) "$muets"
        if ($quoi -eq 'vidage') { Verifie "$cas : l'erreur est rendue" ($rendu -ne '0') $rendu }
        # Windows peut dire de son cote (141) un fichier que le driver dit aussi (50) : note plus haut
        $deux = @($dit | Where-Object { $_ -match '^rfsd 50 ' } | Group-Object | Where-Object Count -gt 1 | ForEach-Object Name); Verifie "$cas : le driver dit chaque perte une seule fois" ($deux.Count -eq 0) "$deux"
        $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $r.Substring(0, 2)); Verifie "$cas : reiserfsck apres un nouveau branchement" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    }
    Detache $d
}
Remove-ItemProperty $cle SyncOnClose
Dismount-DiskImage "$t\hote.vhdx" | Out-Null
