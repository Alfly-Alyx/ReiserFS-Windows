# Les fonctions du driver sur un volume BitLocker deverrouille. Lance par ecriture.ps1, etape "bitlocker". ASCII seulement.
$f = Install-WindowsFeature BitLocker -IncludeAllSubFeature -IncludeManagementTools; Note "         BitLocker : $($f.ExitCode), redemarrage $($f.RestartNeeded)"
Import-Module BitLocker -WarningAction SilentlyContinue
$mdp = [guid]::NewGuid().ToString('N')      # pour cette machine jetable
$secret = ConvertTo-SecureString $mdp -AsPlainText -Force
. "$here\parcours.ps1"
function Diskpart($lignes) { [IO.File]::WriteAllText($dp, ($lignes -join "`r`n") + "`r`n"); Lance 'diskpart.exe' @('/s', $dp) }
function Verrou { "$((Get-BitLockerVolume $x -ErrorAction SilentlyContinue).LockStatus)" }
function Ouvre($volume) { Unlock-BitLocker $x -Password $secret -ErrorAction Continue | Out-Null; Start-Sleep 2; if ((Verrou) -eq 'Unlocked') { 0 } else { 1 } }
function Ferme { Lock-BitLocker $x -ForceDismount -ErrorAction Continue | Out-Null; Start-Sleep 1; if ((Verrou) -eq 'Locked') { 0 } else { 1 } }
function Lit($n, $position, $longueur) { $h = [IO.File]::Open("\\.\PhysicalDrive$n", 'Open', 'Read', 'ReadWrite'); $b = New-Object byte[] $longueur; $null = $h.Seek($position, 'Begin'); $null = $h.Read($b, 0, $longueur); $h.Dispose(); , $b }
# Combien de blocs des zones de BitLocker sont marques occupes dans les bitmaps de ReiserFS
function Reserves { python -I "$here\reserves.py" @zones 2>&1 | Out-String }
function Remplit($quoi) {
    $n = 0; $null = New-Item -ItemType Directory "${r}plein"; $e = ''; $zero = New-Object byte[] 900000
    while ($n -lt 400) { try { $b = [Miroir]::Contenu($n); $h = [IO.File]::Create("${r}plein\p$n"); try { $h.Write($b, 0, $b.Length); $h.Write($zero, 0, 900000) } finally { $h.Dispose() }; $n++ } catch { $e = "$(if ($_.Exception.InnerException) { $_.Exception.InnerException.Message } else { $_ })"; break } }
    $faux = 0; for ($i = 0; $i -lt $n; $i++) { $a = [IO.File]::ReadAllBytes("${r}plein\p$i"); $b = [Miroir]::Contenu($i); if ($a.Length -ne $b.Length + 900000 -or [Convert]::ToBase64String($a, 0, $b.Length) -ne [Convert]::ToBase64String($b)) { $faux++ } }
    Verifie "$quoi : volume rempli, tout se relit" ($n -gt 50 -and $faux -eq 0 -and $e -like '*space*') "$n fichiers, $faux faux, $e"; Note "         $n fichiers, puis : $e"
    Remove-Item "${r}plein" -Recurse -Force
}

# Chiffre V:, note les quatre zones dans $zones, et rend l'etat
function Chiffre($d, $mo) {
    $null = Diskpart "create vdisk file=$d maximum=$mo type=expandable", 'attach vdisk', 'create partition primary', 'format fs=ntfs quick', 'assign letter=V'
    Enable-BitLocker $x -EncryptionMethod XtsAes128 -PasswordProtector -Password $secret -UsedSpaceOnly -ErrorAction Continue | Out-Null
    for ($i = 0; $i -lt 60; $i++) { $s = Get-BitLockerVolume $x -ErrorAction SilentlyContinue; if ("$($s.VolumeStatus)" -like 'FullyEncrypted*' -and "$($s.ProtectionStatus)" -eq 'On') { break }; Start-Sleep 2 }
    if ("$($s.VolumeStatus)" -like 'FullyEncrypted*') {
        $script:numero = (Get-DiskImage $d).Number; $script:debut = (Get-Partition -DiskNumber $numero | Select-Object -First 1).Offset
        $b = Lit $numero $debut 4096; $z = 176, 184, 192 | ForEach-Object { [BitConverter]::ToInt64($b, $_) }
        foreach ($p in $z) { $c = Lit $numero ($debut + $p) 4096; Note "         copie a $p (bloc $($p / 4096)) : version $($c[10]), $(32, 40, 48, 56 | ForEach-Object { [BitConverter]::ToInt64($c, $_) }), $([BitConverter]::ToInt32($c, 28)) secteurs" }
        $script:zones = @($z | ForEach-Object { "${_}:65536" }) + "$([BitConverter]::ToInt64($c, 56)):$(512 * [BitConverter]::ToInt32($c, 28))"; Note "         $([Text.Encoding]::ASCII.GetString($b, 3, 8)), zones : $zones"
    }
    "$($s.VolumeStatus)"
}

$d = "$t\bit.vhdx"; $dp = "$t\dp.txt"
$s = Chiffre $d 400; Verifie 'volume chiffre par BitLocker' ($s -like 'FullyEncrypted*') $s
if ($s -like 'FullyEncrypted*') {
    $c = Ferme; Verifie 'verrouille' ($c -eq 0) (Verrou)
    $avant = [Convert]::ToBase64String((Lit $numero $debut 1048576))
    $s = [Vol]::Systeme($r); Verifie 'verrouille : pas monte' ($s -notlike '*RFSD*') $s
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Verifie 'verrouille : formatage refuse' ($LASTEXITCODE -ne 0) $o
    Verifie 'verrouille : rien n''est ecrit' ([Convert]::ToBase64String((Lit $numero $debut 1048576)) -eq $avant)

    Parcours 'BitLocker' $x

    $null = Ouvre $x
    $c = Reserves; Verifie 'zones reservees par la reparation' ($c -like '50 sur 50*') $c
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); $c = Reserves; Verifie 'zones reservees au formatage' ($c -like '50 sur 50*') "$c $o"
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    Remplit 'apres formatage'
    $o = Lance 'cmd.exe' @('/c', "echo Yes| $outils\reiserfsck.exe --rebuild-tree --quiet $x"); $k = $LASTEXITCODE; $c = Reserves; Verifie 'zones gardees par --rebuild-tree' ($k -in 0, 1 -and $c -like '50 sur 50*') "$k $c $o"
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    Remplit 'apres --rebuild-tree'
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie 'reiserfsck a la fin' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"

    # Un ReiserFS qui ne connait pas ces zones : lecture seule, sans etre dit abime
    $o = Lance 'python' @('-I', "$here\brut.py", '\\.\V:', "$t\ecrit.img"); Start-Sleep 2
    $s = [Vol]::Systeme($r); Verifie 'zones non reservees : monte' ($s -like '*RFSD*') "$s $o"
    Refuse 'zones non reservees : lecture seule' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
    $e = [Etat]::Volume($x); Verifie 'zones non reservees : pas dit abime' ($e -eq '0') $e
    $null = Ferme
}
Dismount-DiskImage $d | Out-Null

# Au-dela de 3 Go, la zone de 8 Kio est loin des autres
$d = "$t\grand.vhdx"; $s = Chiffre $d 20480; Verifie '20 Go : chiffre par BitLocker' ($s -like 'FullyEncrypted*') $s
if ($s -like 'FullyEncrypted*') {
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); $c = Reserves; Verifie '20 Go : zones reservees au formatage' ($c -like '50 sur 50*') "$c $o"
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    Essaie '20 Go : s''ecrit' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie '20 Go : reiserfsck' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    $null = Ferme
}
Dismount-DiskImage $d | Out-Null
