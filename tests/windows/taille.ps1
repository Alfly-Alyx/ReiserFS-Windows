# ETUDE : agrandir par les outils de Windows, en donnant un autre nom a vds.exe seulement. ASCII seulement.
. "$here\taille-outils.ps1"
$etude = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Etude'; $null = New-Item $etude -Force; $f = "$t\gest.vhdx"
function Vide { $k = Get-Item $etude; foreach ($q in $k.GetValueNames() | Where-Object { $_ -ne 'Mode' }) { Remove-ItemProperty $etude $q } }
function Demandes { $k = Get-Item $etude; foreach ($q in $k.GetValueNames() | Where-Object { $_ -ne 'Mode' } | Sort-Object) { Note "           $q : $($k.GetValue($q)) fois" } }
function Dit($o) { "$o" -split "`r?`n" | Where-Object { $_.Trim() -and $_ -notmatch 'DiskPart version|Copyright|On computer' } | Select-Object -First 25 | ForEach-Object { Note "           | $($_.Trim())" } }
function Part { Update-Disk $n -ErrorAction SilentlyContinue; (Get-Partition -DiskNumber $n -PartitionNumber $num).Size / 1MB }
function Tente($quoi, $faire) {
    Vide; $p0 = Part; $v0 = [Proto]::Volume($x); $o = try { & $faire 2>&1 | Out-String } catch { "ERREUR : $($_.Exception.Message)" }; Start-Sleep 2
    Note "  $quoi : partition $p0 -> $(Part) Mo, volume $v0 -> $([Proto]::Volume($x)) Mo, $([Vol]::Systeme($r))"; Dit $o; Demandes
    $c = [Proto]::Relit($r); Verifie "$quoi : fichiers identiques" ($c -eq '') $c
}
function Journal($depuis) { foreach ($j in 'System', 'Application', 'Microsoft-Windows-Ntfs/Operational', 'Microsoft-Windows-ReFS/Operational') { Get-WinEvent -FilterHashtable @{ LogName = $j; StartTime = $depuis } -ErrorAction SilentlyContinue | Where-Object { $_.ProviderName -match 'ntfs|refs|disk|volmgr|virtual disk|vds|chkdsk|wininit|defrag|volsnap' } | Group-Object ProviderName, Id | ForEach-Object { Note "           evenement $($_.Name), $($_.Count) fois : $(("$($_.Group[0].Message)" -replace '\s+', ' ').PadRight(160).Substring(0, 160))" } } }
foreach ($mode in 0, 1, 2) {
    $q = @('le vrai nom', 'ReFS', 'NTFS')[$mode]; Note "[gestionnaire] vds.exe voit : $q"; Set-ItemProperty $etude Mode $mode; $debut = Get-Date
    Get-Service vds | Stop-Service -Force -ErrorAction SilentlyContinue
    $null = Diskpart "create vdisk file=$f maximum=1200 type=expandable", 'attach vdisk', 'convert gpt', 'create partition primary size=400', 'assign letter=V'
    Start-Sleep 2; $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend; $n = (Get-DiskImage $f).Number; $num = (Get-Partition -DriveLetter V).PartitionNumber
    Note "         $([Proto]::Remplit($r, 10, 40))"
    Tente "$q, diskpart : volume et systemes" { Diskpart 'rescan', 'list volume', 'select volume V', 'detail volume', 'filesystems' }
    Tente "$q, Get-Volume, fsutil" { Get-Volume V | Format-List FileSystem, FileSystemType, HealthStatus, OperationalStatus; fsutil fsinfo volumeinfo V:; fsutil dirty query V: }
    Tente "$q, tailles annoncees" { Get-PartitionSupportedSize -DiskNumber $n -PartitionNumber $num -ErrorAction Stop | Format-List SizeMin, SizeMax }
    [Proto]::Travaille($r); Tente "$q, diskpart extend pendant des ecritures" { Diskpart 'select volume V', 'extend size=100' }; $e = [Proto]::Cesse($r); Verifie "$q : le programme ecrit toujours" ($e -eq '') $e
    Tente "$q, Resize-Partition plus grand" { Resize-Partition -DiskNumber $n -PartitionNumber $num -Size ((Part) * 1MB + 50MB) -ErrorAction Stop }
    Tente "$q, diskpart shrink querymax" { Diskpart 'select volume V', 'shrink querymax' }
    Tente "$q, diskpart shrink" { Diskpart 'select volume V', 'shrink desired=50' }
    Tente "$q, Resize-Partition plus petit" { Resize-Partition -DiskNumber $n -PartitionNumber $num -Size ((Part) * 1MB - 50MB) -ErrorAction Stop }
    Tente "$q, defrag" { defrag.exe V: /A /V; Optimize-Volume V -Analyze -Verbose -ErrorAction Continue; Optimize-Volume V -ReTrim -Verbose -ErrorAction Continue }
    Tente "$q, tache d'optimisation de Windows" { schtasks.exe /run /tn '\Microsoft\Windows\Defrag\ScheduledDefrag'; Start-Sleep 25; schtasks.exe /query /tn '\Microsoft\Windows\Defrag\ScheduledDefrag' /v /fo list | Select-String 'Status|Last' }
    Tente "$q, reparation" { chkdsk.exe V:; Repair-Volume V -Scan -ErrorAction Continue }
    Tente "$q, copie instantanee" { vssadmin.exe create shadow /for=V: }
    # Un volume a reparer, puis agrandi : que devient la partition ?
    $o = python -I "$here\etat-fs.py" "\\.\$x" 1; Attend; Tente "$q, volume a reparer, diskpart extend" { Diskpart 'select volume V', 'extend size=70' }
    $o = python -I "$here\etat-fs.py" "\\.\$x" 0; Attend
    $c = Fsck; Verifie "$q : reiserfsck a la fin" ($c -eq '') $c; Note "         $([Proto]::Volume($x)) Mo, partition $(Part) Mo"
    Journal $debut; Dismount-DiskImage $f | Out-Null; Remove-Item $f
}

Note '[taille] programme arrete au milieu, puis le disque arrache'
Fabrique 'gpt' 700; $pendant = 0; $anciens = 0; $tues = 0
foreach ($ms in 30, 60, 100, 150, 250, 400) {
    Taille ':700'; Get-ChildItem $r | Remove-Item -Recurse -Force; $c = [Proto]::Remplit($r, 10, 50); $petit = (Tailles)[1]
    $k = Start-Process "$outils\rfsdopt.exe" "$x /SIZE:$($petit + 30)" -PassThru -WindowStyle Hidden; Start-Sleep -Milliseconds $ms; $vivant = -not $k.HasExited; if ($vivant) { $k.Kill() }; $k.WaitForExit()
    $v = [Proto]::Volume($x); if ($vivant -and $v -eq 700) { $tues++ }; Note "         $c, tue apres $ms ms : $vivant, volume de $v Mo"
    Verifie "programme tue apres $ms ms : une des deux tailles" ($v -in 700, ($petit + 30)) $v; Controle "programme tue apres $ms ms" $v
}
Note "         $tues fois au milieu"
Taille ':700'; Verifie 'programme tue : la place est rendue' ($code -eq 0) $code
try { [Proto]::Fichier($r, 'plein', 80, 200000000); $c = '' } catch { $c = "$_" }; Verifie 'programme tue : tout le volume sert' ($c -eq '') $c; Controle 'programme tue, rempli' 700
foreach ($tour in 1..8) {
    if ($tour -gt 1) { Get-ChildItem $r -Recurse -Force | Where-Object { -not $_.PSIsContainer } | Remove-Item -Force; Get-ChildItem $r -Directory | Remove-Item -Recurse -Force; Taille ':700'; $null = [Proto]::Remplit($r, 10, 50) } else { [IO.File]::Delete("${r}plein"); [Proto]::Fichier($r, 'plein', 81, 1) }
    $petit = (Tailles)[1]; $but = $petit + 30
    [Proto]::Lance($x, $but); while ([Proto]::Etat -eq 'en cours' -and [Proto]::Etapes -lt 20 * $tour) { }
    $e = [Proto]::Etapes; Dismount-DiskImage $f | Out-Null; $null = [Proto]::Fini(20000); $s = [Proto]::Etat
    $null = Diskpart "select vdisk file=$f", 'attach vdisk'; Attend; $n = (Get-DiskImage $f).Number
    $v = [Proto]::Volume($x); if ($s) { $pendant++ }; if ($v -eq 700) { $anciens++ }
    Note "         tour $tour : arrache a l'etape $e, $([Proto]::Deplaces) blocs deplaces, '$s', volume de $v Mo"
    Verifie "tour $tour : l'ancienne taille ou la nouvelle" ($v -in 700, $but) $v; Controle "tour $tour, apres l'arrachage" $v
    Taille ":$but"; Verifie "tour $tour : repris et fini" ($code -eq 0) $code; Tout "tour $tour, repris" $but
}
Note "         $pendant arrachages pendant la reduction, $anciens anciennes tailles"; Verifie 'des arrachages pendant la reduction' ($pendant -ge 4) $pendant

Note '[taille] courant coupe : copie du disque prise pendant la reduction'
# Detacher un disque virtuel vide d'abord son cache ; une copie instantanee du lecteur qui le porte, non
function Photo { $c = Invoke-CimMethod -ClassName Win32_ShadowCopy -MethodName Create -Arguments @{ Volume = "$($f.Substring(0, 2))\"; Context = 'ClientAccessible' }
    if ($c.ReturnValue) { throw "copie instantanee : $($c.ReturnValue)" }; Get-CimInstance Win32_ShadowCopy | Where-Object ID -eq $c.ShadowID }
$vrai = $f; $au = 0
foreach ($tour in 1..3) {
    Taille ':700'; Get-ChildItem $r -Recurse -Force | Where-Object { -not $_.PSIsContainer } | Remove-Item -Force; Get-ChildItem $r -Directory | Remove-Item -Recurse -Force; Note "         $([Proto]::Remplit($r, 10, 50))"
    $but = (Tailles)[1] + 30; [Proto]::Repos = 100 + 60 * $tour; [Proto]::Lance($x, $but); while ([Proto]::Etat -eq 'en cours' -and [Proto]::Etapes -lt 5) { Start-Sleep -Milliseconds 5 }
    $a = [Proto]::Etapes; $photo = try { Photo } catch { "$_" }; $e = [Proto]::Etapes; $s = [Proto]::Etat; $q = [Proto]::Deplaces; if ($s -eq 'en cours') { $au++ }
    [Proto]::Repos = 0; $null = [Proto]::Fini(30000); Note "         tour $tour : copie entre les etapes $a et $e, $q blocs deplaces, '$s', puis '$([Proto]::Etat)'"
    Verifie "copie $tour : prise" ([bool]$photo.DeviceObject) "$photo"; if (-not $photo.DeviceObject) { continue }
    Dismount-DiskImage $vrai | Out-Null; $f = "$t\photo.vhdx"
    $null = Lance 'cmd.exe' @('/c', "copy /y /b $($photo.DeviceObject)$($vrai.Substring(2)) $f"); Remove-CimInstance $photo; Rebranche
    $v = [Proto]::Volume($x); Verifie "copie $tour : l'ancienne taille ou la nouvelle" ($v -in 700, $but) $v; Note "         volume de $v Mo"; Controle "copie $tour" $v
    Taille ":$but"; Verifie "copie $tour : repris et fini" ($code -eq 0) $code; Tout "copie $tour, repris" $but
    Dismount-DiskImage $f | Out-Null; Remove-Item $f; $f = $vrai; Rebranche
}
Verifie 'des copies pendant la reduction' ($au -ge 2) $au

Note '[taille] volume a reparer'
# s_fs_state : reiserfsck a ete arrete pendant une reparation
$o = python -I "$here\etat-fs.py" "\\.\$x" 1; Verifie 'volume marque a reparer' ($LASTEXITCODE -eq 0) $o; Attend
$v = [Proto]::Volume($x); $p = Partition; Taille ':700'; Verifie 'a reparer : refuse' ($code -in 5, 8) $code; Verifie 'a reparer : rien ne change' ([Proto]::Volume($x) -eq $v -and (Partition) -eq $p)

Note '[taille] retreci par Windows avant le chargement du driver, puis partition rendue a sa taille'
Dismount-DiskImage $f | Out-Null
$null = Diskpart "select vdisk file=$sans", 'attach vdisk'; Start-Sleep 4; $r2 = "$((Get-DiskImage $sans | Get-Disk | Get-Partition | Where-Object Type -ne 'Reserved' | Select-Object -First 1).DriveLetter):\"; $s = [Vol]::Systeme($r2); Verifie 'recupere : monte par le driver' ($s -like '*RFSD*') $s
$o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $r2.Substring(0, 2)); Verifie 'recupere : reiserfsck' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
Essaie 'recupere : s''ecrit' { [IO.File]::WriteAllText("${r2}recupere", 'x') }
Dismount-DiskImage $sans | Out-Null; Remove-Item $f
