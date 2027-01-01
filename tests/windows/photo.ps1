# Le courant coupe en plein changement de taille par la Gestion des disques : une copie instantanee du disque hote, prise
# pendant que diskpart travaille, donne le disque tel qu'une coupure l'aurait laisse. ETUDE. ASCII seulement.
. "$here\taille-outils.ps1"
$vif = "$t\vif.vhdx"; $copie = "$t\copie.vhdx"; $pa = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters'
function Branche($q) { $null = Diskpart "select vdisk file=$q", 'attach vdisk'; Start-Sleep 1; $script:n = (Get-DiskImage $q).Number
    if (-not (Test-Path $r)) { $null = Diskpart "select vdisk file=$q", "select partition $num", 'assign letter=V' }; Attend }
function Debranche($q) { Dismount-DiskImage $q -ErrorAction SilentlyContinue | Out-Null; Start-Sleep 1 }
function Partition { Update-Disk $n -ErrorAction SilentlyContinue; (Get-Partition -DiskNumber $n -PartitionNumber $num).Size / 1MB }
function Neuf($mo) {
    foreach ($q in $vif, $copie) { if (Test-Path $q) { Debranche $q; Remove-Item $q } }
    $null = Diskpart "create vdisk file=$vif maximum=1200 type=expandable", 'attach vdisk', 'convert gpt', "create partition primary size=$mo", 'assign letter=V'
    Start-Sleep 2; $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); if ($LASTEXITCODE) { Note "         $o" }; Attend; $script:n = (Get-DiskImage $vif).Number; $script:num = (Get-Partition -DriveLetter V).PartitionNumber
}
# $avant, $apres : les deux tailles permises ; $commande : pour diskpart, ou vide pour /SIZE pas a pas
function Tour($quoi, $avant, $commande, $repos, $ms) {
    Neuf $avant; Note "         $quoi : $([Proto]::Remplit($r, 10, 40))"
    $null = New-ItemProperty $pa Repos -PropertyType DWord -Value $repos -Force; [Proto]::Travaille($r); $h = Get-Date
    [IO.File]::WriteAllText($dp, "select volume V`r`n$commande`r`n"); $j = Start-Process diskpart.exe "/s $dp" -PassThru -WindowStyle Hidden
    Start-Sleep -Milliseconds $ms
    $c = Invoke-CimMethod -ClassName Win32_ShadowCopy -MethodName Create -Arguments @{ Volume = "$($t.Substring(0, 2))\"; Context = 'ClientAccessible' }
    $encours = -not $j.HasExited; $pris = ((Get-Date) - $h).TotalSeconds; $s = Get-CimInstance Win32_ShadowCopy | Where-Object ID -eq $c.ShadowID
    Verifie "$quoi : image prise" ($c.ReturnValue -eq 0 -and $s.DeviceObject) $c.ReturnValue; if (-not $s.DeviceObject) { $null = $j.WaitForExit(60000); $null = [Proto]::Cesse($r); return }
    $fini = $j.WaitForExit(120000); if (-not $fini) { $j.Kill() }; $e = [Proto]::Cesse($r); Remove-ItemProperty $pa Repos
    Verifie "$quoi : diskpart finit, un programme ecrit pendant ce temps" ($fini -and $e -eq '') "$fini $e"
    $p = Partition; $v = [Proto]::Volume($x); Note "         image entre $ms et $([int](1000 * $pris)) ms, $(if ($encours) { 'en pleine operation' } else { 'operation deja finie' }) ; fin apres $([int]((Get-Date) - $h).TotalSeconds) s : volume $v Mo, partition $p Mo"
    $c = [Proto]::Relit($r); Verifie "$quoi : le disque reste est intact" ($c -eq '' -and $v -le $p) "$c $v $p"
    $null = Lance 'cmd.exe' @('/c', "copy /y /b $($s.DeviceObject)$($vif.Substring(2)) $copie"); Remove-CimInstance $s; Debranche $vif
    Branche $copie; $p = Partition; $v = [Proto]::Volume($x); Note "         courant coupe : volume $v Mo, partition $p Mo"; if ($encours) { $script:milieu++ }
    Verifie "$quoi, courant coupe : le volume tient dans la partition" ($v -gt 0 -and $v -le $p) "$v $p"; Controle "$quoi, courant coupe" $v
    Taille ':MAX'; Verifie "$quoi, courant coupe : rendu a la partition" ($code -eq 0 -and [Math]::Abs([Proto]::Volume($x) - (Partition)) -lt 0.1) "$code $([Proto]::Volume($x)) $(Partition)"
    Essaie "$quoi, courant coupe : s'ecrit de nouveau" { [Proto]::Fichier($r, 'neuf', 78, 2000000) }; Controle "$quoi, courant coupe, rendu" ([Proto]::Volume($x))
}
Note '[photo] le courant coupe pendant la Gestion des disques'; $milieu = 0
$k = 0; foreach ($q in @(20, 1500), @(20, 4000), @(50, 3000), @(50, 7000), @(100, 5000)) { $k++; Tour "reduire $k" 700 'shrink desired=450' $q[0] $q[1] }
$k = 0; foreach ($q in @(500, 0), @(500, 800), @(1000, 1500), @(0, 300)) { $k++; Tour "agrandir $k" 300 'extend' $q[0] $q[1] }
Verifie 'des images prises en pleine operation' ($milieu -ge 3) $milieu; Note "         $milieu images en pleine operation"
foreach ($q in $vif, $copie) { if (Test-Path $q) { Debranche $q; Remove-Item $q } }
