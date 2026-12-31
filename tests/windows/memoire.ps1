# Fuites de memoire du driver : beaucoup de tours de chaque sorte, NTFS a cote, puis dechargement sous Driver Verifier,
# qui arrete la machine s'il reste un seul bloc. Lance par ecriture.ps1, etape "memoire". ASCII seulement.
. "$here\taille-outils.ps1"
. "$here\memoire-outils.ps1"
$f = "$t\mem.vhdx"; $g = "$t\memntfs.vhdx"
$null = Diskpart "create vdisk file=$f maximum=400 type=expandable", 'attach vdisk', 'convert gpt', 'create partition primary size=300', 'assign letter=V'
Start-Sleep 2; $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend
$null = Diskpart "create vdisk file=$g maximum=400 type=expandable", 'attach vdisk', 'convert gpt', 'create partition primary size=300', 'format fs=ntfs quick', 'assign letter=W'
$n = (Get-DiskImage $f).Number; Note "         $([Vol]::Systeme($r)) et $([Vol]::Systeme('W:\'))"
Verifie 'les deux volumes sont prets' ([Vol]::Systeme($r) -like '*RFSD*' -and [Vol]::Systeme('W:\') -eq 'NTFS')
[IO.File]::WriteAllText("${r}reste", 'toujours la')

foreach ($cas in @('fichiers', 100, { [Mem]::Fichiers($v) }), @('operations refusees', 150, { $k = [Mem]::Erreurs($v); if ($k -lt 14) { "$k refus" } }), @('demonter et remonter', 60, { [Mem]::Remonte($v) }), @('remonter apres des fichiers', 25, { [Mem]::Fichiers($v); [Mem]::Remonte($v) })) {
    Note "[memoire] $($cas[0])"
    $v = 'W:'; Series "temoin NTFS, $($cas[0])" $cas[1] $cas[2]; $temoin = $script:grossit | ForEach-Object { ($_ -split ' ')[0] }
    $v = 'V:'; Fuit $cas[0] $cas[1] $cas[2]
    $autres = @($script:grossit | Where-Object { ($_ -split ' ')[0] -notin $temoin }); Note "         grossissent ici et pas avec NTFS : $(if ($autres) { $autres -join ' | ' } else { 'rien' })"
}

Note '[memoire] defragmentation, TRIM et changement de taille'
$null = [Proto]::Remplit($r, 60, 12)
Fuit 'defragmentation' 12 { $null = & "$outils\rfsdopt.exe" $x /D /ANYDISK; if ($LASTEXITCODE) { "code $LASTEXITCODE" } } 3
Fuit 'TRIM' 12 { $null = & "$outils\rfsdopt.exe" $x /L; if ($LASTEXITCODE -notin 0, 4) { "code $LASTEXITCODE" } } 3
$petit = (Tailles)[1]
Fuit 'changement de taille' 10 { foreach ($k in ($petit + 15), 300) { $null = & "$outils\rfsdopt.exe" $x "/SIZE:$k"; if ($LASTEXITCODE) { return "code $LASTEXITCODE" } } } 2
Fuit 'retrecissement abandonne' 10 { $null = & "$outils\rfsdopt.exe" $x /SIZE:20; $k = Start-Process "$outils\rfsdopt.exe" "$x /SIZE:$($petit + 15)" -PassThru -WindowStyle Hidden; Start-Sleep -Milliseconds 60; if (-not $k.HasExited) { $k.Kill() }; $k.WaitForExit(); $null = & "$outils\rfsdopt.exe" $x /SIZE:300; if ($LASTEXITCODE) { "code $LASTEXITCODE" } } 2
$c = [Proto]::Relit($r); Verifie 'tous les fichiers sont identiques' ($c -eq '') $c

Note '[memoire] disque branche, puis retire avec des fichiers ouverts'
function Branche($f) { $null = Mount-DiskImage $f -Access ReadWrite; Attend }
Fuit 'disque arrache' 10 {
    $s = New-Object IO.FileStream("${r}ouvert", 'Create', 'ReadWrite', 'ReadWrite'); $s.Write((New-Object byte[] 300000), 0, 300000)
    $e = [IO.Directory]::EnumerateFileSystemEntries($r).GetEnumerator(); $null = $e.MoveNext()
    Dismount-DiskImage $f | Out-Null; try { $e.Dispose() } catch { }; try { $s.Close() } catch { }; try { $s.Dispose() } catch { }; Branche $f
    if ([Vol]::Systeme($r) -notlike '*RFSD*') { 'pas remonte' }
} 3
$o = Fsck; Verifie 'reiserfsck apres les arrachages' ($o -eq '') $o

Note '[memoire] volumes que le driver refuse ou trouve abimes'
Dismount-DiskImage $f | Out-Null; $abime = "$t\memabime.vhd"
foreach ($cas in 'superbloc', 'journal', 'racine') {
    Copy-Item "$t\ecrit.img" "$t\memabime.img" -Force; python -I "$here\memoire.py" "$t\memabime.img" $cas; Verifie "$cas abime : image prete" ($LASTEXITCODE -eq 0)
    python -I "$here\disque.py" "$t\memabime.img" $abime gpt
    Fuit "$cas abime" 8 { $null = Mount-DiskImage $abime -StorageType VHD -Access ReadWrite; Start-Sleep -Milliseconds 800; $l = (Partition1 $abime).DriveLetter; if ($l -and [int]$l) { try { $null = [IO.Directory]::GetFileSystemEntries("${l}:\"); [IO.File]::WriteAllText("${l}:\x", 'x') } catch { } }; Dismount-DiskImage $abime | Out-Null } 2
    Remove-Item $abime
}

Note '[memoire] dechargement'
Dismount-DiskImage $g | Out-Null; Start-Sleep 3
$o = & verifier.exe /query | Out-String; Note "         Driver Verifier : $((($o -split '[\r\n]+') | Where-Object { $_ -match 'Pool|Allocations' }) -join ' ; ')"
$k = -1; for ($i = 0; $i -lt 20 -and $k; $i++) { $k = [Mem]::Prepare(); if ($k) { Start-Sleep 1 } }; Verifie 'le driver accepte de partir' ($k -eq 0) $k
$m = Memoire; Note "         reste avant le dechargement : $(($notre | ForEach-Object { "$_ $(Combien $m $_) blocs, $(Combien $m $_ 1) octets" }) -join ' ; ')"
Start-Sleep 5      # le suivi de l'essai a le temps de noter ou il en est
$o = Lance 'sc.exe' @('stop', 'rfsd'); Note "         $(($o -split '[\r\n]+' | Where-Object { $_ }) -join ' | ')"; Start-Sleep 3
$o = Lance 'sc.exe' @('query', 'rfsd'); $parti = $o -match 'STOPPED'; Verifie 'driver decharge, sans arret de la machine par Driver Verifier' $parti $o
$m = Memoire; $reste = ($notre | ForEach-Object { Combien $m $_ } | Measure-Object -Sum).Sum; Verifie 'plus un seul bloc de memoire du driver' ($parti -and $reste -eq 0) "$reste blocs"
$o = Lance 'sc.exe' @('start', 'rfsd'); Verifie 'charge de nouveau' ($LASTEXITCODE -eq 0) $o; Branche $f
$lu = try { [IO.File]::ReadAllText("${r}reste") } catch { "$_" }; Verifie 'le volume se lit encore' ($lu -eq 'toujours la') $lu
$o = Fsck; Verifie 'reiserfsck a la fin' ($o -eq '') $o; Dismount-DiskImage $f | Out-Null
