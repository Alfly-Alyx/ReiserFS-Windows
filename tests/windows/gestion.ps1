# Agrandir un volume ReiserFS avec les outils de Windows : diskpart, puis la fenetre de la Gestion des disques. ASCII seulement.
. "$here\taille-outils.ps1"
. "$here\fenetre.ps1"
$f = "$t\gestion.vhdx"; $debut = Get-Date
function Rebranche { Dismount-DiskImage $f | Out-Null; Start-Sleep 1; $null = Diskpart "select vdisk file=$f", 'attach vdisk'; Attend; $script:n = (Get-DiskImage $f).Number }
function Fabrique($mo) {
    if (Test-Path $f) { Dismount-DiskImage $f | Out-Null; Remove-Item $f }
    $null = Diskpart "create vdisk file=$f maximum=1200 type=expandable", 'attach vdisk', 'convert gpt', "create partition primary size=$mo", 'assign letter=V'
    Start-Sleep 2; $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend; $script:n = (Get-DiskImage $f).Number; $script:num = (Get-Partition -DriveLetter V).PartitionNumber
}
function Partition { Update-Disk $n -ErrorAction SilentlyContinue; (Get-Partition -DiskNumber $n -PartitionNumber $num).Size / 1MB }
function Tout($quoi, $mo) { Controle $quoi $mo; $p = Partition; Verifie "$quoi : partition de $mo Mo" ($p -eq $mo) $p }
function Dit($o) { "$o" -split "`r?`n" | Where-Object { $_.Trim() -and $_ -notmatch 'DiskPart version|Copyright|On computer|code 0' } | ForEach-Object { Note "           | $($_.Trim())" } }

Note '[gestion] diskpart'
Fabrique 400; Note "         $([Proto]::Remplit($r, 10, 40))"; Dit (Diskpart 'select volume V', 'detail volume', 'filesystems')
$s = [Vol]::Systeme($r); Verifie 'les autres programmes voient toujours ReiserFS' ($s -like '*RFSD*') $s
$g = Get-Volume V; Note "         Get-Volume : $($g.FileSystem) $($g.FileSystemType) $($g.HealthStatus)"; Verifie 'Get-Volume ne le prend ni pour du ReFS ni pour du NTFS' ("$($g.FileSystem) $($g.FileSystemType)" -notmatch 'ReFS|NTFS')
[Proto]::Travaille($r); Dit (Diskpart 'select volume V', 'extend size=100'); $e = [Proto]::Cesse($r); Verifie 'agrandi de 100 Mo pendant des ecritures' ($e -eq '') $e; Tout 'diskpart, agrandi' 500
Rebranche; Tout 'diskpart, agrandi, rebranche' 500
Dit (Diskpart 'select volume V', 'shrink desired=50'); Tout 'diskpart, retrecir : refuse sans rien changer' 500

Note '[gestion] un volume a reparer : refuse avant de toucher a la partition'
$null = python -I "$here\etat-fs.py" "\\.\$x" 1; Attend; Dit (Diskpart 'rescan', 'select volume V', 'extend size=70'); $p = Partition; Verifie 'a reparer : partition inchangee' ($p -eq 500) $p; $v = [Proto]::Volume($x); Verifie 'a reparer : volume inchange' ($v -eq 500) $v
$null = python -I "$here\etat-fs.py" "\\.\$x" 0; Attend; Tout 'remis en etat' 500

Note '[gestion] la fenetre'
Get-Service vds | Stop-Service -Force -ErrorAction SilentlyContinue
FenetreOuvre; $k = FenetreMenu 'V' '^Extend Volume'; Note "         ligne du volume : $ligne"; Verifie 'fenetre : Etendre le volume est propose' ($k -eq 'choisie') $k
if ($k -eq 'choisie') { [Proto]::Travaille($r); $o = FenetreAssistant 'Extend Volume'; Note "         $o"; for ($i = 0; $i -lt 60 -and [Proto]::Volume($x) -eq 500; $i++) { Start-Sleep -Milliseconds 500 }; $e = [Proto]::Cesse($r); Verifie 'fenetre : un programme ecrit toujours' ($e -eq '') $e
    $p = Partition; $v = [Proto]::Volume($x); Verifie 'fenetre : agrandi jusqu au bout' ($p -gt 1150 -and $v -eq $p) "$p, volume $v"; Tout 'fenetre, agrandi' $p; Start-Sleep 2; Note "         apres : $(Noms $fen)" }
FenetreFerme; if ($p -gt 1150) { Rebranche; Tout 'fenetre, agrandi, rebranche' $p; [Proto]::Fichier($r, 'neuf', 77, 400000000); Controle '400 Mo de plus' $p }
$k = $null; FenetreOuvre; $k = FenetreMenu 'V' '^Shrink Volume'; Note "         Reduire le volume : $k"; FenetreFerme

Note '[gestion] les outils de Windows, une fois agrandi'
foreach ($q in @('chkdsk.exe', 'V:'), @('defrag.exe', 'V:', '/A'), @('fsutil.exe', 'fsinfo', 'volumeinfo', 'V:'), @('fsutil.exe', 'dirty', 'query', 'V:')) { Dit (Lance $q[0] $q[1..9]) }
Dit (try { Optimize-Volume V -Analyze -ErrorAction Stop 4>&1 | Out-String } catch { "Optimize-Volume : $_" }); Dit (try { Repair-Volume V -Scan -ErrorAction Stop | Out-String } catch { "Repair-Volume : $_" })
$c = [Proto]::Relit($r); Verifie 'apres ces outils : fichiers identiques' ($c -eq '') $c
$l = @(Get-WinEvent -FilterHashtable @{ LogName = 'System', 'Application'; StartTime = $debut } -ErrorAction SilentlyContinue | Where-Object { $_.ProviderName -match 'ntfs|refs|chkdsk|wininit|defrag|virtual disk|volsnap' } | Group-Object ProviderName, Id); $l | ForEach-Object { Note "           evenement $($_.Name), $($_.Count) fois : $(("$($_.Group[0].Message)" -replace '\s+', ' ').PadRight(160).Substring(0, 160))" }
Verifie 'aucun evenement de ReFS' (-not ($l | Where-Object Name -match 'refs'))

Note '[gestion] disque retire, ou service arrete, pendant l agrandissement'
foreach ($tour in 1..6) {
    Fabrique 300; $null = [Proto]::Remplit($r, 10, 20); [IO.File]::WriteAllText($dp, "select volume V`r`nextend`r`n"); $j = Start-Process diskpart.exe "/s $dp" -PassThru -WindowStyle Hidden
    if ($tour % 2) { Start-Sleep -Milliseconds (150 * $tour + 500); Dismount-DiskImage $f | Out-Null } else { for ($i = 0; $i -lt 400 -and (Get-Partition -DiskNumber $n -PartitionNumber $num -ErrorAction SilentlyContinue).Size -eq 300MB; $i++) { Start-Sleep -Milliseconds 5 }; Stop-Process -Name vds -Force -ErrorAction SilentlyContinue }
    if (-not $j.WaitForExit(30000)) { $j.Kill() }; Rebranche; $p = Partition; $v = [Proto]::Volume($x); Note "         tour $tour : partition $p Mo, volume $v Mo"
    Verifie "coupe $tour : l'ancienne taille ou la nouvelle" ($v -eq 300 -or $v -eq $p) $v; Controle "coupe $tour" $v; Taille ':MAX'; Verifie "coupe $tour : repris et fini" ($code -eq 0) $code; Controle "coupe $tour, repris" (Partition)
}
Dismount-DiskImage $f | Out-Null

Note '[gestion] formater depuis diskpart'
Fabrique 400; Dit (Diskpart 'select volume V', 'format fs=ntfs quick'); $s = [Vol]::Systeme($r); Verifie 'diskpart formate toujours en NTFS' ($s -like '*NTFS*') $s
Dismount-DiskImage $f | Out-Null; Remove-Item $f
