# Agrandir et retrecir un volume ReiserFS monte et sa partition, avec rfsdopt. Lance par ecriture.ps1, etape "taille". ASCII seulement.
. "$here\taille-outils.ps1"
$f = "$t\taille.vhdx"
# Une image copiee pendant qu'elle servait a un journal a rejouer : Get-DiskImage, qui lit seulement, la refuse jusqu'a ce que diskpart l'attache
function Rebranche { if ((Get-DiskImage $f -ErrorAction SilentlyContinue).Attached) { Dismount-DiskImage $f | Out-Null; Start-Sleep 1 }; $null = Diskpart "select vdisk file=$f", 'attach vdisk'; Attend; $script:n = (Get-DiskImage $f).Number }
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
