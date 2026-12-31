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
