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

foreach ($cas in @('fichiers', 100, { [Mem]::Fichiers($v) }), @('operations refusees', 150, { $k = [Mem]::Erreurs($v); if ($k -lt 14) { "$k refus" } }), @('demonter et remonter', 60, { [Mem]::Remonte($v) }), @('remonter apres des fichiers', 25, { [Mem]::Fichiers($v) + [Mem]::Remonte($v) })) {
    Note "[memoire] $($cas[0])"
    $v = 'W:'; Series "temoin NTFS, $($cas[0])" $cas[1] $cas[2]; $temoin = $script:grossit | ForEach-Object { ($_ -split ' ')[0] }
    $v = 'V:'; Fuit $cas[0] $cas[1] $cas[2]
    $autres = @($script:grossit | Where-Object { ($_ -split ' ')[0] -notin $temoin }); Note "         grossissent ici et pas avec NTFS : $(if ($autres) { $autres -join ' | ' } else { 'rien' })"
}

Note '[memoire] ouvertures refusees, chaque fois d''un autre fichier'
# Rien n'est efface : ce qu'une ouverture refusee garderait s'ajouterait a chaque tour jusqu'au demontage
$script:k = 0; $script:n = 0; $dec = [Text.Encoding]::ASCII.GetBytes('abc')
foreach ($v in 'W:', 'V:') {
    foreach ($i in 0..299) { $null = [IO.Directory]::CreateDirectory("$v\ref\d$i"); [IO.File]::WriteAllBytes("$v\ref\f$i", $dec); [IO.File]::SetAttributes("$v\ref\f$i", 'ReadOnly') }
    foreach ($i in 0..299) { $null = [IO.File]::ReadAllBytes("$v\ref\f$i"); $null = [IO.Directory]::GetFileSystemEntries("$v\ref\d$i") }
}
$ouvre = { $q = 0; foreach ($j in 0..2) { $i = $script:k++ % 300
        try { ([IO.File]::Open("$v\ref\f$i", 'Open', 'ReadWrite')).Dispose() } catch { $q++ }; try { ([IO.File]::Open("$v\ref\d$i\absent", 'Open')).Dispose() } catch { $q++ } }; if ($q -ne 6) { "$q refus sur 6" } }
$v = 'W:'; Series 'temoin NTFS, ouvertures refusees' 45 $ouvre
$v = 'V:'; $script:k = 0; Fuit 'ouvertures refusees' 45 $ouvre
$partage = { $h = [Mem]::Ouvre($v, 0); try { $q = 0; foreach ($j in 0..4) { $u = [Mem]::Ouvre($v, 3); if ($u.IsInvalid) { $q++ } else { $u.Dispose() } }; if ($q -ne 5) { "$q refus sur 5" } } finally { $h.Dispose() } }
Fuit 'volume deja pris' 30 $partage
$h = [Mem]::Ouvre($v, 3); Verifie 'volume deja pris : il s''ouvre encore ensuite' (-not $h.IsInvalid); $h.Dispose()

Note '[memoire] defragmentation, TRIM et changement de taille'
$null = [Proto]::Remplit($r, 60, 12)
Fuit 'defragmentation' 12 { $null = & "$outils\rfsdopt.exe" $x /D /ANYDISK; if ($LASTEXITCODE) { "code $LASTEXITCODE" } } 3
Fuit 'TRIM' 12 { $null = & "$outils\rfsdopt.exe" $x /L; if ($LASTEXITCODE -notin 0, 4) { "code $LASTEXITCODE" } } 3
$petit = (Tailles)[1]
Fuit 'changement de taille' 10 { foreach ($k in ($petit + 15), 300) { $null = & "$outils\rfsdopt.exe" $x "/SIZE:$k"; if ($LASTEXITCODE) { return "code $LASTEXITCODE" } } } 2
Fuit 'retrecissement abandonne' 10 { $null = & "$outils\rfsdopt.exe" $x /SIZE:20; $k = Start-Process "$outils\rfsdopt.exe" "$x /SIZE:$($petit + 15)" -PassThru -WindowStyle Hidden; Start-Sleep -Milliseconds 60; if (-not $k.HasExited) { $k.Kill() }; $k.WaitForExit(); $null = & "$outils\rfsdopt.exe" $x /SIZE:300; if ($LASTEXITCODE) { "code $LASTEXITCODE" } } 2
$env:PYTHONIOENCODING = 'utf-8'; $o = Lance 'python.exe' @('-I', "$root\tests\fuites_outils.py", $outils, $x, ($petit + 15), 300); $rendu = $LASTEXITCODE
$o -split '[\r\n]+' | Where-Object { $_ -match '^  (ok|ECHEC) |Error|reste' } | ForEach-Object { Note "       $_" }; Verifie 'les programmes rendent tout, appeles beaucoup de fois' ($rendu -eq 0) $rendu
$c = [Proto]::Relit($r); Verifie 'tous les fichiers sont identiques' ($c -eq '') $c

Note '[memoire] disque branche, puis retire avec des fichiers ouverts'
function Branche($f) { $null = Mount-DiskImage $f -Access ReadWrite; Attend }
# Brancher un disque laisse aussi des identifiants a Windows, quel que soit le systeme de fichiers : NTFS, puis un disque sans rien, servent de temoins
Series 'temoin NTFS, disque arrache' 10 { $s = New-Object IO.FileStream('W:\ouvert', 'Create', 'ReadWrite', 'ReadWrite'); $s.Write((New-Object byte[] 300000), 0, 300000); Dismount-DiskImage $g | Out-Null; try { $s.Close() } catch { }; try { $s.Dispose() } catch { }
    $null = Mount-DiskImage $g -Access ReadWrite; for ($i = 0; $i -lt 40 -and [Vol]::Systeme('W:\') -notlike 'NTFS'; $i++) { Start-Sleep -Milliseconds 250 } } 3
$temoin = $script:parTour
Fuit 'disque arrache' 10 {
    $s = New-Object IO.FileStream("${r}ouvert", 'Create', 'ReadWrite', 'ReadWrite'); $s.Write((New-Object byte[] 300000), 0, 300000)
    $e = [IO.Directory]::EnumerateFileSystemEntries($r).GetEnumerator(); $null = $e.MoveNext()
    Dismount-DiskImage $f | Out-Null; try { $e.Dispose() } catch { }; try { $s.Close() } catch { }; try { $s.Dispose() } catch { }; Branche $f
    if ([Vol]::Systeme($r) -notlike '*RFSD*') { 'pas remonte' }
} 3 $temoin
$o = Fsck; Verifie 'reiserfsck apres les arrachages' ($o -eq '') $o

Note '[memoire] disque retire pendant une ecriture'
# Ce qui n'est pas encore ecrit ne peut plus l'etre : le cache de Windows ne doit pas garder le fichier, donc le volume.
# Un retrait sur deux, le fichier n'est ferme qu'apres ; sinon il l'est aussitot, par l'erreur
function Pendant($d, $v, $sorte) { $script:coups++; [Mem]::Commence($v, $script:coups % 2); Start-Sleep -Milliseconds (40 + 97 * ($script:coups % 9)); Dismount-DiskImage $d | Out-Null; $e = [Mem]::Arrete()
    if ($e -eq 0) { $script:calmes++ }; $null = Mount-DiskImage $d -Access ReadWrite; for ($i = 0; $i -lt 40 -and [Vol]::Systeme("$v\") -notlike $sorte; $i++) { Start-Sleep -Milliseconds 250 }; if ($i -eq 40) { 'pas remonte' } }
$script:coups = 0; $script:calmes = 0; $v = 'W:'; Series 'temoin NTFS, retire pendant une ecriture' 6 { Pendant $g 'W:' 'NTFS' } 2; Note "         retraits sans ecriture refusee : $($script:calmes) sur $($script:coups)$(if ($script:souci) { ", $script:souci" })"
$script:coups = 0; $script:calmes = 0; $v = 'V:'; Fuit 'retire pendant une ecriture' 6 { Pendant $f 'V:' '*RFSD*' } 2
Verifie 'retire pendant une ecriture : presque tous les retraits ont coupe une ecriture' ($script:calmes -le $script:coups / 4) "$($script:calmes) sur $($script:coups)"
if ($script:fuite) { $m = Memoire; $a = ($notre | ForEach-Object { Combien $m $_ }) -join ' et '; Start-Sleep 30; $m = Memoire; Note "         blocs gardes : $a, puis $(($notre | ForEach-Object { Combien $m $_ }) -join ' et ') trente secondes apres" }
$o = Fsck; Verifie 'reiserfsck apres les retraits pendant une ecriture' ($o -eq '') $o

Note '[memoire] disque qui refuse des ecritures, puis retire'
# Des donnees refusees restent dans le cache : elles ne doivent pas retenir le volume abandonne
Dismount-DiskImage $f | Out-Null
$null = Diskpart "create vdisk file=$t\memhote.vhdx maximum=600 type=expandable", 'attach vdisk', 'create partition primary', 'format fs=ntfs quick', 'assign letter=H'
python -I "$here\disque.py" "$t\ecrit.img" "$t\memfixe.vhd" gpt; $null = python -I "$here\dynamique.py" "$t\memfixe.vhd" "$t\mempetit.vhd" '0-40'; Remove-Item "$t\memfixe.vhd"
$script:refuses = 0; $script:tours = 0; $gros = New-Object byte[] 3000000; for ($i = 0; $i -lt $gros.Length; $i += 512) { $gros[$i] = 77 }
Fuit 'refus puis retrait' 8 {
    $script:tours++; $p = 'H:\petit.vhd'; Remove-Item H:\bourre, $p -ErrorAction SilentlyContinue; Copy-Item "$t\mempetit.vhd" $p
    $null = Mount-DiskImage $p -StorageType VHD -Access ReadWrite; $l = $null; for ($i = 0; $i -lt 40 -and -not ($l -and [int]$l); $i++) { Start-Sleep -Milliseconds 200; $l = (Partition1 $p).DriveLetter }
    if (-not ($l -and [int]$l)) { Dismount-DiskImage $p | Out-Null; return 'pas de lettre' }
    $b = [IO.File]::Create('H:\bourre'); $q = (New-Object IO.DriveInfo 'H').AvailableFreeSpace; try { $b.SetLength($q - ($q % 65536)) } catch { }; $b.Dispose()
    $non = 0; $s = $null
    try { $s = [IO.File]::Create("${l}:\ouvert"); $s.Write($gros, 0, $gros.Length) } catch { $non++ }
    foreach ($i in 1..48) { try { [IO.File]::WriteAllBytes("${l}:\g$i", $gros) } catch { $non++ }; if ($non -gt 2) { break } }
    try { $s.Flush($true) } catch { $non++ }
    if ($non) { $script:refuses++ }
    Dismount-DiskImage $p | Out-Null; if ($s) { try { $s.Dispose() } catch { } }
} 2
Verifie 'refus puis retrait : le disque a refuse a chaque tour' ($script:refuses -eq $script:tours) "$($script:refuses) sur $($script:tours)"
Remove-Item H:\bourre -ErrorAction SilentlyContinue; Dismount-DiskImage "$t\memhote.vhdx" | Out-Null

Note '[memoire] volumes que le driver refuse ou trouve abimes'
. "$here\noyau.ps1"
# Les identifiants du processus System : le genre et l'adresse de ce que chacun designe
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Runtime.InteropServices;
public static class Poignees {
  [DllImport("ntdll")] static extern int NtQuerySystemInformation(int c, IntPtr b, int n, out int r);
  [DllImport("ntdll")] static extern int NtQueryObject(IntPtr h, int c, IntPtr b, int n, out int r);
  public static List<string> Lit() { int r; var b = Marshal.AllocHGlobal(1 << 20); NtQueryObject(IntPtr.Zero, 3, b, 1 << 20, out r); int k = Marshal.ReadInt32(b); var noms = new Dictionary<int, string>(); long p = b.ToInt64() + 8;
    for (int i = 0; i < k; i++) { int l = Marshal.ReadInt16(new IntPtr(p)), m = Marshal.ReadInt16(new IntPtr(p + 2)); noms[Marshal.ReadByte(new IntPtr(p + 0x5A))] = Marshal.PtrToStringUni(new IntPtr(p + 0x68), l / 2); p += 0x68 + (m + 7) / 8 * 8; }
    Marshal.FreeHGlobal(b); int n = 1 << 24; var t = Marshal.AllocHGlobal(n); while (NtQuerySystemInformation(64, t, n, out r) != 0) { Marshal.FreeHGlobal(t); n *= 2; if (n > 1 << 28) return new List<string>(); t = Marshal.AllocHGlobal(n); }
    long z = Marshal.ReadInt64(t); var s = new List<string>(); for (long i = 0; i < z; i++) { long e = t.ToInt64() + 16 + i * 40; if (Marshal.ReadInt64(new IntPtr(e + 8)) != 4) continue; int g = Marshal.ReadInt16(new IntPtr(e + 30)); string q; s.Add((noms.TryGetValue(g, out q) ? q : g.ToString()) + " " + Marshal.ReadInt64(new IntPtr(e)).ToString("x")); }
    Marshal.FreeHGlobal(t); return s; }
}
'@
function Genres { $l = @([Poignees]::Lit()); $n = @{}; $l | ForEach-Object { $y = $_ -replace ' [0-9a-f]+$'; $n[$y] = 1 + [int]$n[$y] }; Note "         $($l.Count) identifiants lus"; @{ N = $n; L = $l } }
$abime = "$t\memabime.vhd"
$temoin = 0
foreach ($cas in 'temoin sans systeme', 'superbloc', 'journal', 'racine') {
    Copy-Item "$t\ecrit.img" "$t\memabime.img" -Force; if ($cas -like 'temoin*') { $h = [IO.File]::OpenWrite("$t\memabime.img"); $h.Write((New-Object byte[] 200000), 0, 200000); $h.Dispose(); $global:LASTEXITCODE = 0 } else { python -I "$here\memoire.py" "$t\memabime.img" $cas }; Verifie "$cas abime : image prete" ($LASTEXITCODE -eq 0)
    python -I "$here\disque.py" "$t\memabime.img" $abime gpt
    Fuit "$cas abime" 8 { $null = Mount-DiskImage $abime -StorageType VHD -Access ReadWrite; Start-Sleep -Milliseconds 800; $l = (Partition1 $abime).DriveLetter; if ($l -and [int]$l) { try { $null = [IO.Directory]::GetFileSystemEntries("${l}:\"); [IO.File]::WriteAllText("${l}:\x", 'x') } catch { } }; Dismount-DiskImage $abime | Out-Null } 2 $(if ($cas -like 'temoin*') { 1000 } else { [Math]::Max($temoin, 8) })      # chaque alerte est deux annonces, et Windows garde trois identifiants pour chacune : voir plus bas
        if ($cas -like 'temoin*') { $temoin = $script:parTour; $genres = Genres } elseif ($cas -eq 'racine') {
        $g2 = Genres; Note "         identifiants en plus, par genre : $(($g2.N.Keys | Where-Object { $g2.N[$_] - [int]$genres.N[$_] -ge 8 } | ForEach-Object { "$_ +$($g2.N[$_] - [int]$genres.N[$_])" }) -join ', ')"
        $plus = @($g2.L | Where-Object { $_ -notin $genres.L } | Group-Object { $_ -replace ' [0-9a-f]+$' } | Where-Object Count -ge 8 | ForEach-Object { $_.Group | Select-Object -Last 4 }); $null = [Noyau]::Image("$t\noyau.dmp")
        if ($plus) { Kd (@('.echo DEBUT') + @($plus | ForEach-Object { ".echo == $_"; "!object $($_ -replace '^.* ')"; if ($_ -match '^Thread') { "!thread $($_ -replace '^.* ') 16" } })) 120 | Select-Object -First 160 | ForEach-Object { Note "           $_" } } }
    if ($cas -eq 'racine') {      # L'alerte seule, le volume restant branche : deux annonces de Windows a chaque fois
        $null = Mount-DiskImage $abime -StorageType VHD -Access ReadWrite; Start-Sleep 3; $g1 = Genres; foreach ($i in 1..20) { $o = Lance "$outils\rfsdopt.exe" @('/ALERTNOW') }; Start-Sleep 5; $g2 = Genres
        Note "         20 alertes ($o) : $(($g2.N.Keys | Where-Object { $g2.N[$_] - [int]$g1.N[$_] -ge 8 } | ForEach-Object { "$_ +$($g2.N[$_] - [int]$g1.N[$_])" }) -join ', ')"; Dismount-DiskImage $abime | Out-Null }
    Remove-Item $abime
}

Note '[memoire] dechargement'
Dismount-DiskImage $g | Out-Null; Start-Sleep 3
$o = & verifier.exe /query | Out-String; Note "         Driver Verifier : $((($o -split '[\r\n]+') | Where-Object { $_ -match 'Pool|Allocations' }) -join ' ; ')"
$k = -1; for ($i = 0; $i -lt 20 -and $k; $i++) { $k = [Mem]::Prepare(); if ($k) { Start-Sleep 1 } }; Verifie 'le driver accepte de partir' ($k -eq 0) $k
$m = Memoire; Note "         reste avant le dechargement : $(($notre | ForEach-Object { "$_ $(Combien $m $_) blocs, $(Combien $m $_ 1) octets" }) -join ' ; ')"
$null = [Noyau]::Image("$t\noyau.dmp"); $l = @(Kd @('.reload /f rfsd.sys', '.echo DEBUT', '!drvobj \FileSystem\rfsd 1') 200)
foreach ($u in @([regex]::Matches((($l | Where-Object { $_ -notmatch 'Driver object|kd>' }) -join ' '), '\bffff[0-9a-f]{12}\b') | ForEach-Object { $_.Value } | Select-Object -Unique -First 3)) { Kd @('.echo DEBUT', "!devobj $u", "!object $u", "!devstack $u", "dt nt!_DEVICE_OBJECT $u", "dt nt!_DRIVER_OBJECT poi($u+8)") 100 | Select-Object -First 90 | ForEach-Object { Note "           avant : $_" } }
Start-Sleep 5      # le suivi de l'essai a le temps de noter ou il en est
$o = Lance 'sc.exe' @('stop', 'rfsd'); Note "         $(($o -split '[\r\n]+' | Where-Object { $_ }) -join ' | ')"; Start-Sleep 3
$o = Lance 'sc.exe' @('query', 'rfsd'); for ($i = 0; $i -lt 10 -and $o -notmatch 'STOPPED'; $i++) { Start-Sleep 3; $o = & sc.exe query rfsd | Out-String }; $parti = $o -match 'STOPPED'
if (-not $parti) {      # Quel objet du driver est encore tenu, et par qui
    Note "         image du noyau : $([Noyau]::Image("$t\noyau.dmp"))"
    $l = @(Kd @('.reload /f rfsd.sys', '.echo DEBUT', '!drvobj \FileSystem\rfsd 3') 200); $l | Select-Object -First 40 | ForEach-Object { Note "           $_" }
    $u = @([regex]::Matches(($l -join ' '), '\bffff[0-9a-f]{12}\b') | ForEach-Object { $_.Value } | Select-Object -Unique -First 12)
    Kd (@('.echo DEBUT') + @($u | ForEach-Object { "!devobj $_"; "!object $_"; "!devstack $_" }) + @('!object \FileSystem', '!stacks 2 rfsd')) 200 | Select-Object -First 260 | ForEach-Object { Note "           $_" }
} Verifie 'driver decharge, sans arret de la machine par Driver Verifier' $parti $o
$m = Memoire; $reste = ($notre | ForEach-Object { Combien $m $_ } | Measure-Object -Sum).Sum; Verifie 'plus un seul bloc de memoire du driver' ($parti -and $reste -eq 0) "$reste blocs"
$o = Lance 'sc.exe' @('start', 'rfsd'); Verifie 'charge de nouveau' ($LASTEXITCODE -eq 0) $o; Branche $f
$lu = try { [IO.File]::ReadAllText("${r}reste") } catch { "$_" }; Verifie 'le volume se lit encore' ($lu -eq 'toujours la') $lu
$o = Fsck; Verifie 'reiserfsck a la fin' ($o -eq '') $o; Dismount-DiskImage $f | Out-Null
