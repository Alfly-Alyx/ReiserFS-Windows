# Agrandir et retrecir un volume ReiserFS monte et sa partition, avec rfsdopt. Lance par ecriture.ps1, etape "taille". ASCII seulement.
. "$here\taille-outils.ps1"
$f = "$t\taille.vhdx"
function Rebranche { Dismount-DiskImage $f | Out-Null; Start-Sleep 1; $null = Diskpart "select vdisk file=$f", 'attach vdisk'; Attend; $script:n = (Get-DiskImage $f).Number }
function Fabrique($style, $mo) {
    if (Test-Path $f) { Dismount-DiskImage $f | Out-Null; Remove-Item $f }
    $null = Diskpart "create vdisk file=$f maximum=1200 type=expandable", 'attach vdisk', "convert $style", "create partition primary size=$mo", 'assign letter=V'
    Start-Sleep 2; $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend
    $script:n = (Get-DiskImage $f).Number; $script:num = (Get-Partition -DriveLetter V).PartitionNumber
}
function Partition { Update-Disk $n -ErrorAction SilentlyContinue; (Get-Partition -DiskNumber $n -PartitionNumber $num).Size / 1MB }
function Tout($quoi, $mo) { Controle $quoi $mo; $p = Partition; $l = [Proto]::Longueur($x) / 1MB; Verifie "$quoi : partition de $mo Mo" ($p -eq $mo -and $l -eq $mo) "$p, $l vu du volume" }

foreach ($style in 'gpt', 'mbr') {
    Note "[taille] disque $style"
    Fabrique $style 400; Note "         $([Vol]::Systeme($r)), $([Proto]::Remplit($r, 10, 50))"; Tout "$style, avant" 400
    $s = Tailles; Verifie "$style : tailles annoncees" ($code -eq 0 -and $s[0] -eq 400 -and $s[1] -gt 40 -and $s[1] -lt 400 -and $s[2] -gt 1150 -and $s[2] -le 1200) "$code $s"; Tout "$style, tailles demandees" 400
    Taille ':700'; Verifie "$style : agrandi" ($code -eq 0) $code; Tout "$style, agrandi" 700
    Rebranche; Tout "$style, agrandi, rebranche" 700
    [Proto]::Fichier($r, 'neuf', 77, 250000000); Controle "$style, 250 Mo de plus" 700; [IO.File]::Delete("${r}neuf"); [Proto]::Fichier($r, 'neuf', 78, 10)
    Taille ":$($s[1] - 20)"; Verifie "$style : trop petit, refuse" ($code -eq 7) $code
    Taille ':5000'; Verifie "$style : trop grand, refuse" ($code -eq 7) $code; Tout "$style, refus" 700
    $petit = (Tailles)[1]
    [Proto]::Travaille($r); Taille ":$($petit + 15)"; $tours = [Proto]::Tours; $e = [Proto]::Cesse($r)
    Verifie "$style : retreci pendant qu'un programme ecrit" ($code -eq 0 -and $e -eq '' -and $tours -gt 0) "$code, $tours ecritures, $e"; Note "         $tours ecritures"; Tout "$style, retreci en travaillant" ($petit + 15)
    $petit = (Tailles)[1]; Taille ":$petit"; Verifie "$style : retreci au plus petit" ($code -eq 0) $code; Tout "$style, presque plein" $petit
    Rebranche; Tout "$style, presque plein, rebranche" $petit; Note "         libre : $((New-Object IO.DriveInfo 'V').AvailableFreeSpace) octets"
    Note '         une autre partition juste apres'
    $null = Diskpart "select disk $n", 'create partition primary size=100'; $m = (Tailles)[2]; Verifie "$style : la partition suivante arrete tout" ($m -le $petit + 1) "$m $petit"
    Taille ":$($petit + 50)"; Verifie "$style : agrandir par-dessus, refuse" ($code -eq 7) $code; Tout "$style, partition voisine" $petit
    Get-Partition -DiskNumber $n | Where-Object PartitionNumber -ne $num | Where-Object Type -ne 'Reserved' | Remove-Partition -Confirm:$false
    Taille ':MAX'; Verifie "$style : le plus grand possible" ($code -eq 0) $code; $v = [Proto]::Volume($x); Verifie "$style : plus de 1150 Mo" ($v -gt 1150) $v; Tout "$style, au plus grand" $v
}

Note '[taille] programme arrete au milieu, puis le disque arrache'
Fabrique 'gpt' 700; Note "         $([Proto]::Remplit($r, 10, 50))"; $petit = (Tailles)[1]; $pendant = 0; $anciens = 0
$k = Start-Process "$outils\rfsdopt.exe" "$x /SIZE:$($petit + 30)" -PassThru -WindowStyle Hidden; Start-Sleep -Milliseconds 150; Note "         deja fini : $($k.HasExited)"; if (-not $k.HasExited) { $k.Kill() }; $k.WaitForExit()
$v = [Proto]::Volume($x); Verifie 'programme tue : une des deux tailles' ($v -in 700, ($petit + 30)) $v; Controle 'programme tue' $v
Taille ':700'; Verifie 'programme tue : la place est rendue' ($code -eq 0) $code
try { [Proto]::Fichier($r, 'plein', 80, 200000000); $c = '' } catch { $c = "$_" }; Verifie 'programme tue : tout le volume sert' ($c -eq '') $c; Controle 'programme tue, rempli' 700
foreach ($tour in 1..8) {
    if ($tour -gt 1) { Get-ChildItem $r -Recurse -Force | Where-Object { -not $_.PSIsContainer } | Remove-Item -Force; Get-ChildItem $r -Directory | Remove-Item -Recurse -Force; Taille ':700'; $null = [Proto]::Remplit($r, 10, 50) } else { [IO.File]::Delete("${r}plein"); [Proto]::Fichier($r, 'plein', 81, 1) }
    $petit = (Tailles)[1]; $but = $petit + 30
    [Proto]::Lance($x, $but); while ([Proto]::Etat -eq 'en cours' -and [Proto]::Etapes -lt 5 * $tour) { }
    $e = [Proto]::Etapes; Dismount-DiskImage $f | Out-Null; $null = [Proto]::Fini(20000); $s = [Proto]::Etat
    $null = Diskpart "select vdisk file=$f", 'attach vdisk'; Attend; $n = (Get-DiskImage $f).Number
    $v = [Proto]::Volume($x); if ($s) { $pendant++ }; if ($v -eq 700) { $anciens++ }
    Note "         tour $tour : arrache a l'etape $e, '$s', volume de $v Mo"
    Verifie "tour $tour : l'ancienne taille ou la nouvelle" ($v -in 700, $but) $v; Controle "tour $tour, apres l'arrachage" $v
    Taille ":$but"; Verifie "tour $tour : repris et fini" ($code -eq 0) $code; Tout "tour $tour, repris" $but
}
Note "         $pendant arrachages pendant la reduction, $anciens anciennes tailles"; Verifie 'des arrachages pendant la reduction' ($pendant -ge 4) $pendant

Note '[taille] volume a reparer'
# s_fs_state : reiserfsck a ete arrete pendant une reparation
$o = python -I "$here\etat-fs.py" "\\.\$x" 1; Verifie 'volume marque a reparer' ($LASTEXITCODE -eq 0) $o; Attend
$v = [Proto]::Volume($x); $p = Partition; Taille ':700'; Verifie 'a reparer : refuse' ($code -in 5, 8) $code; Verifie 'a reparer : rien ne change' ([Proto]::Volume($x) -eq $v -and (Partition) -eq $p)

Note '[taille] retreci par Windows sans le driver, puis partition rendue a sa taille'
Fabrique 'gpt' 400; Note "         $([Proto]::Remplit($r, 10, 50))"; $v = [Proto]::Volume($x); Dismount-DiskImage $f | Out-Null; Start-Sleep 1
$o = Lance 'sc.exe' @('stop', 'rfsd'); Note "         $((Get-Service rfsd).Status)"; $null = Diskpart "select vdisk file=$f", 'attach vdisk'; Start-Sleep 4; $n = (Get-DiskImage $f).Number
Note "         systeme : $([Vol]::Systeme($r))"
$null = Diskpart 'select volume V', 'shrink desired=120'; $p = Partition; Verifie 'sans le driver, Windows raccourcit la partition' ($p -eq 280) $p
Dismount-DiskImage $f | Out-Null; Start-Sleep 1; $o = Lance 'sc.exe' @('start', 'rfsd'); $null = Diskpart "select vdisk file=$f", 'attach vdisk'; Start-Sleep 4; $n = (Get-DiskImage $f).Number
$s = [Vol]::Systeme($r); Note "         vu par le driver : $s, $([Proto]::Longueur($x) / 1MB) Mo"; try { [IO.File]::WriteAllText("${r}trop", 'x'); $c = 'ecriture acceptee' } catch { $c = "$($_.Exception.InnerException.Message)" }; Note "         $c"; Verifie 'raccourci : le driver n''ecrit pas' ($c -ne 'ecriture acceptee') $c
Taille ':280'; Verifie 'raccourci : la commande refuse' ($code -ne 0) $code
$k = [Proto]::Partition($n, $num, 120MB); Start-Sleep 1; Verifie 'partition rendue a sa taille' ($k -eq 0 -and (Partition) -eq 400) "$k $(Partition)"
Rebranche; Tout 'recupere' 400; Taille ':450'; Verifie 'recupere : change encore de taille' ($code -eq 0) $code; Tout 'recupere, agrandi' 450
Dismount-DiskImage $f | Out-Null; Remove-Item $f
