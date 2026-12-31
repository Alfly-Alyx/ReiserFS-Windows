# Les fonctions du driver sur un volume BitLocker deverrouille. Lance par ecriture.ps1, etape "bitlocker". ASCII seulement.
# Commence par essai.ps1 : sous Server 2025 cela prend plusieurs minutes
while (-not $pose.HasExited) { Note '         BitLocker s''installe'; Start-Sleep 15 }
Note "         BitLocker : $("$(Get-Content "$t\pose.txt" -ErrorAction SilentlyContinue)")"
Import-Module BitLocker -WarningAction SilentlyContinue
$mdp = [guid]::NewGuid().ToString('N')      # pour cette machine jetable
$secret = ConvertTo-SecureString $mdp -AsPlainText -Force
. "$here\parcours.ps1"
function Diskpart($lignes) { [IO.File]::WriteAllText($dp, ($lignes -join "`r`n") + "`r`n"); Lance 'diskpart.exe' @('/s', $dp) }
function Verrou { "$((Get-BitLockerVolume $x -ErrorAction SilentlyContinue).LockStatus)" }
function Ouvre($volume) { Unlock-BitLocker $x -Password $secret -ErrorAction Continue | Out-Null; Start-Sleep 2; if ((Verrou) -eq 'Unlocked') { 0 } else { 1 } }
function Ferme { Lock-BitLocker $x -ForceDismount -ErrorAction Continue | Out-Null; Start-Sleep 1; if ((Verrou) -eq 'Locked') { 0 } else { 1 } }
# Les demandes que BitLocker envoie pendant un verrouillage, et leurs reponses, vues par le debogueur de Windows
function Trace($nom) {
    $p = Get-Process WmiPrvSE -ErrorAction SilentlyContinue | Where-Object { $_.Modules.ModuleName -contains 'fveapi.dll' } | Select-Object -First 1
    if (-not $p) { Note '         trace : BitLocker introuvable'; return Ferme }
    "bp ntdll!NtFsControlFile+0x14 `".printf \`"FSCTL %x : %x\\n\`", poi(@rsp+30)&0xffffffff, @eax; gc`"", "bp ntdll!NtDeviceIoControlFile+0x14 `".printf \`"IOCTL %x : %x\\n\`", poi(@rsp+30)&0xffffffff, @eax; gc`"", 'g' | Set-Content "$t\trace.cmd" -Encoding ASCII
    $k = Start-Process "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\cdb.exe" -PassThru -WindowStyle Hidden -ArgumentList "-G -logo $t\trace.txt -p $($p.Id) -cf $t\trace.cmd"
    Start-Sleep 6; $c = Ferme; Start-Sleep 1; Stop-Process -Id $p.Id -Force; if (-not $k.WaitForExit(5000)) { $k.Kill() }
    Note "         trace, $nom : $c"; Get-Content "$t\trace.txt" | Where-Object { $_ -match '^(FSCTL|IOCTL)' -and $_ -notmatch ' (2d148c|2d1480|45561088|45561083|455610d4|4d0008|6d0008|390400|6d0034|45565093|70048|560048|700f0) ' } | Select-Object -Last 40 | ForEach-Object { Note "           $_" }
    $c
}
function Lit($n, $position, $longueur) { $h = [IO.File]::Open("\\.\PhysicalDrive$n", 'Open', 'Read', 'ReadWrite'); $b = New-Object byte[] $longueur; $null = $h.Seek($position, 'Begin'); $null = $h.Read($b, 0, $longueur); $h.Dispose(); , $b }
# Combien de blocs des zones de BitLocker sont marques occupes dans les bitmaps de ReiserFS
function Reserves { python -I "$here\reserves.py" @zones 2>&1 | Out-String }
# Jusqu'au bout, ou seulement les premiers fichiers : remplir prend 4 minutes
function Remplit($quoi, $max = 400) {
    $n = 0; $null = New-Item -ItemType Directory "${r}plein"; $e = ''; $zero = New-Object byte[] 4000000
    while ($n -lt $max) { try { $b = [Miroir]::Contenu($n); $h = [IO.File]::Create("${r}plein\p$n"); try { $h.Write($b, 0, $b.Length); $h.Write($zero, 0, 4000000) } finally { $h.Dispose() }; $n++; if ($n % 20 -eq 0) { Note "         $n fichiers" } } catch { $e = "$(if ($_.Exception.InnerException) { $_.Exception.InnerException.Message } else { $_ })"; break } }
    $faux = 0; for ($i = 0; $i -lt $n; $i++) { $a = [IO.File]::ReadAllBytes("${r}plein\p$i"); $b = [Miroir]::Contenu($i); if ($a.Length -ne $b.Length + 4000000 -or [Convert]::ToBase64String($a, 0, $b.Length) -ne [Convert]::ToBase64String($b)) { $faux++ } }
    Verifie "$quoi : tout se relit" ($n -ge [Math]::Min($max, 50) -and $faux -eq 0 -and ($max -lt 400 -or $e -like '*space*')) "$n fichiers, $faux faux, $e"; Note "         $n fichiers, puis : $e"
    Remove-Item "${r}plein" -Recurse -Force
}

# Ou BitLocker range ses copies maintenant : dans $zones
function Zones($d) {
    $script:numero = (Get-DiskImage $d).Number; $script:debut = (Get-Partition -DiskNumber $numero | Select-Object -First 1).Offset
    $b = Lit $numero $debut 4096; $a = if ([Text.Encoding]::ASCII.GetString($b, 3, 8) -eq '-FVE-FS-') { 176 } else { 440 }      # 440 : BitLocker To Go
    $z = $a, ($a + 8), ($a + 16) | ForEach-Object { [BitConverter]::ToInt64($b, $_) }
    foreach ($p in $z) { $c = Lit $numero ($debut + $p) 4096; Note "         copie a $p (bloc $($p / 4096)) : version $($c[10]), $(32, 40, 48, 56 | ForEach-Object { [BitConverter]::ToInt64($c, $_) }), $([BitConverter]::ToInt32($c, 28)) secteurs" }
    $script:zones = @($z | ForEach-Object { "${_}:65536" }) + "$([BitConverter]::ToInt64($c, 56)):$(512 * [BitConverter]::ToInt32($c, 28))"; Note "         $([Text.Encoding]::ASCII.GetString($b, 3, 8)), zones : $zones"
}
# Encore chiffre ? L'etat selon Windows, et la marque de BitLocker au debut de la partition, lue sur le disque
function Chiffrement { $s = Get-BitLockerVolume $x -ErrorAction SilentlyContinue; "$($s.VolumeStatus) $($s.EncryptionPercentage) %, protection $($s.ProtectionStatus), marque $([Text.Encoding]::ASCII.GetString((Lit $numero $debut 512), 3, 8))" }
function Direct($quoi, $a, $attendu) {
    $o = Lance 'python' (@('-I', "$here\direct.py", "\??\$x") + $a); $k = $LASTEXITCODE; Start-Sleep 2
    $s = [Vol]::Systeme($r); $c = Chiffrement; Verifie "$quoi : formate" ($k -eq 0 -and $s -like $attendu) "$k $s $o"; Verifie "$quoi : toujours chiffre" ($c -like 'FullyEncrypted*FVE-FS-') $c; Note "         $c"
}
# Les fichiers que BitLocker pose sur le volume, avec leur taille
function Fve { @(Get-ChildItem "${r}System Volume Information" -Force -ErrorAction SilentlyContinue | Where-Object Name -like 'FVE*' | ForEach-Object { "$($_.Name) $($_.Length)" }) -join ', ' }

# Chiffre V:, note les quatre zones dans $zones, et rend l'etat
function Chiffre($d, $mo, $fs = 'ntfs') {
    $null = Diskpart "create vdisk file=$d maximum=$mo type=expandable", 'attach vdisk', 'create partition primary', "format fs=$fs quick", 'assign letter=V'
    Enable-BitLocker $x -EncryptionMethod XtsAes128 -PasswordProtector -Password $secret -UsedSpaceOnly -ErrorAction Continue | Out-Null
    for ($i = 0; $i -lt 60; $i++) { $s = Get-BitLockerVolume $x -ErrorAction SilentlyContinue; if ("$($s.VolumeStatus)" -like 'FullyEncrypted*' -and "$($s.ProtectionStatus)" -eq 'On') { break }; Start-Sleep 2 }
    if ("$($s.VolumeStatus)" -like 'FullyEncrypted*') {
        Zones $d
    }
    "$($s.VolumeStatus)"
}
if ($env:ETAPE -eq 'plein') { . "$here\plein.ps1"; return }

# ETUDE : sous BitLocker, les outils de Windows doivent refuser avant de toucher a la partition, meme quand un autre nom est permis
$d = "$t\gestbit.vhdx"; $dp = "$t\dp.txt"; $etude = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Etude'; $null = New-Item $etude -Force
$null = Diskpart "create vdisk file=$d maximum=900 type=expandable", 'attach vdisk', 'create partition primary size=400', 'format fs=ntfs quick', 'assign letter=V'
Enable-BitLocker $x -EncryptionMethod XtsAes128 -PasswordProtector -Password $secret -UsedSpaceOnly -ErrorAction Continue | Out-Null
for ($i = 0; $i -lt 60; $i++) { $s = Get-BitLockerVolume $x -ErrorAction SilentlyContinue; if ("$($s.VolumeStatus)" -like 'FullyEncrypted*' -and "$($s.ProtectionStatus)" -eq 'On') { break }; Start-Sleep 2 }
Verifie 'gestionnaire : chiffre' ("$($s.VolumeStatus)" -like 'FullyEncrypted*'); Zones $d
$o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }; [IO.File]::WriteAllText("${r}garde", 'garde'); $pn = (Get-Partition -DriveLetter V).PartitionNumber; $dn = (Get-DiskImage $d).Number
foreach ($mode in 0, 1, 2) {
    Set-ItemProperty $etude Mode $mode; Get-Service vds | Stop-Service -Force -ErrorAction SilentlyContinue; $a = "$((Get-Partition -DriveLetter V).Size) $(Chiffrement)"
    foreach ($q in 'extend size=100', 'shrink desired=50') { $o = Diskpart 'select volume V', $q; $o -split '[\r\n]+' | Where-Object { $_ -match 'rror|succes|support' } | Select-Object -First 3 | ForEach-Object { Note "           $_" }
        Update-Disk $dn -ErrorAction SilentlyContinue; Start-Sleep 5; $b = "$((Get-Partition -DiskNumber $dn -PartitionNumber $pn).Size) $(Chiffrement)"; Verifie "gestionnaire, nom $mode, $q : partition et BitLocker inchanges" ($a -eq $b) "$a > $b" }
    $o = try { Resize-Partition -DiskNumber $dn -PartitionNumber $pn -Size 450MB -ErrorAction Stop; 'accepte' } catch { "$_" }; Note "           Resize-Partition : $o"; Start-Sleep 5
    $b = "$((Get-Partition -DiskNumber $dn -PartitionNumber $pn).Size) $(Chiffrement)"; Verifie "gestionnaire, nom $mode, Resize-Partition : partition et BitLocker inchanges" ($a -eq $b) "$a > $b"
}
$null = Ferme; $null = Ouvre $x; $c = try { [IO.File]::ReadAllText("${r}garde") } catch { "$_" }; Verifie 'gestionnaire : relu apres verrouillage' ($c -eq 'garde') $c
$null = Ferme; Dismount-DiskImage $d | Out-Null; Set-ItemProperty $etude Mode 0; return

$d = "$t\bit.vhdx"; $dp = "$t\dp.txt"
$s = Chiffre $d 400; Verifie 'volume chiffre par BitLocker' ($s -like 'FullyEncrypted*') $s
if ($s -like 'FullyEncrypted*') {
    $c = Trace 'NTFS'; Verifie 'verrouille' ($c -eq 0) (Verrou)
    $avant = [Convert]::ToBase64String((Lit $numero $debut 1048576))
    $s = [Vol]::Systeme($r); Verifie 'verrouille : pas monte' ($s -notlike '*RFSD*') $s
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Note $o; Verifie 'verrouille : formatage refuse' ($LASTEXITCODE -gt 0) "$LASTEXITCODE $o"
    Verifie 'verrouille : rien n''est ecrit' ([Convert]::ToBase64String((Lit $numero $debut 1048576)) -eq $avant)

    $null = Ouvre $x; $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); $s = [Vol]::Systeme($r)
    $c = Trace 'ReiserFS'; Verifie 'ReiserFS : verrouille' ($c -eq 0) "$s, $c"
    Parcours 'BitLocker' $x

    $null = Ouvre $x
    $c = Reserves; Verifie 'zones reservees par la reparation' ($c -like '50 sur 50*') $c
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); $c = Reserves; Verifie 'zones reservees au formatage' ($c -like '50 sur 50*') "$c $o"
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    Remplit 'apres formatage' 20
    $o = Lance 'cmd.exe' @('/c', "echo Yes| $outils\reiserfsck.exe --rebuild-tree --quiet $x"); $k = $LASTEXITCODE; $c = Reserves; Verifie 'zones gardees par --rebuild-tree' ($k -in 0, 1 -and $c -like '50 sur 50*') "$k $c $o"
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    Remplit 'apres --rebuild-tree'
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie 'reiserfsck a la fin' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"

    # Les zones changent-elles de place ? Trois verrouillages, puis le disque debranche et rebranche
    $depart = "$zones"; $f = Fve; Note "         fichiers de BitLocker sur ReiserFS : '$f'"
    foreach ($i in 1..3) { $null = Ferme; $null = Ouvre $x; $null = [Vol]::Systeme($r) }
    $null = Ferme; Dismount-DiskImage $d | Out-Null; Start-Sleep 2; $null = Diskpart "select vdisk file=$d", 'attach vdisk'; Start-Sleep 4; $null = Ouvre $x; $s = [Vol]::Systeme($r)
    Zones $d; Verifie 'les zones ne bougent pas' ("$zones" -eq $depart) "$zones, avant $depart"
    $c = Reserves; Verifie 'zones toujours reservees' ($c -like '50 sur 50*') $c
    Essaie 'apres rebranchement : s''ecrit' { [IO.File]::WriteAllText("${r}rebranche", 'x') }
    $f = Fve; Note "         $s, fichiers de BitLocker : '$f'"; Verifie 'BitLocker ne pose aucun fichier sur ReiserFS' ($f -eq '') $f

    # Un ReiserFS qui ne connait pas ces zones : lecture seule, sans etre dit abime
    $o = Lance 'python' @('-I', "$here\brut.py", '\\.\V:', "$t\ecrit.img"); Start-Sleep 2
    $s = [Vol]::Systeme($r); Verifie 'zones non reservees : monte' ($s -like '*RFSD*') "$s $o"
    Refuse 'zones non reservees : lecture seule' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
    $e = [Etat]::Volume($x); Verifie 'zones non reservees : pas dit abime' ($e -eq '0') $e
    # Formatages par appel direct de la DLL, comme VolFormat : le volume reste chiffre
    foreach ($fois in 1..4) {
        Note "[formatage direct] fois $fois"
        Direct "ReiserFS par FormatEx, fois $fois" @("$outils\urfsd.dll", 'FormatEx') '*RFSD*'; $c = Reserves; Verifie "FormatEx, fois $fois : zones reservees" ($c -like '50 sur 50*') $c
        Direct "ReiserFS par FormatVolume, fois $fois" @("$outils\urfsd.dll", 'FormatVolume') '*RFSD*'; $c = Reserves; Verifie "FormatVolume, fois $fois : zones reservees" ($c -like '50 sur 50*') $c
        Essaie "s'ecrit, fois $fois".Replace("'", ' ') { [IO.File]::WriteAllText("${r}apres", 'x') }
    }
    $c = Ferme; $null = Ouvre $x; Verifie 'formate par la DLL : verrouille, deverrouille, relu' ($c -eq 0 -and [IO.File]::ReadAllText("${r}apres") -eq 'x') $c
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie 'formate par la DLL : reiserfsck' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    # BitLocker range ses zones a des places fixes de la partition : la taille ne change pas, et rien n'est touche
    . "$here\taille-dedans.ps1"; EcritMarque 'marque1'; $b = manage-bde.exe -status V: | Out-String; $c = Chiffrement; $p = (Get-Partition -DriveLetter V).Size; $m = Mesures; Verifie 'BitLocker : tailles annoncees' ($code -eq 0) "$code $m"
    foreach ($q in ":$($m[1])", ':MAX', ':200') { Commande $q; Verifie "BitLocker : /SIZE$q refuse" ($code -eq 4) $code }
    # La demande directe au driver, sans notre commande
    . "$here\taille-outils.ps1"; foreach ($q in ($m[0] - 20), 0) { $k = [Proto]::Taille($x, $q); Verifie "BitLocker : demande directe de $q Mo refusee" ($k -like 'erreur 50 *') $k }
    EcritMarque 'marque2'; $k = manage-bde.exe -status V: | Out-String; Verifie 'BitLocker : meme etat selon manage-bde, protection active' ($k -eq $b -and $k -match 'Protection On' -and $k -match '100[.,]0') $k
    PasEnClair 'BitLocker' "\\.\PhysicalDrive$numero"
    Verifie 'BitLocker : rien n''a change' ((Get-Partition -DriveLetter V).Size -eq $p -and (Chiffrement) -eq $c -and [IO.File]::ReadAllText("${r}apres") -eq 'x' -and (Mesures)[0] -eq $m[0]); $c = Reserves; Verifie 'BitLocker : zones toujours reservees' ($c -like '50 sur 50*') $c
    # Le formatage de Windows retire BitLocker lui-meme, par format.com comme par FormatEx de fmifs.dll : pour comparer
    $null = Lance 'python' @('-I', "$here\direct.py", "\??\$x", 'FAT32'); Start-Sleep 3; Note "         apres fmifs : $([Vol]::Systeme($r)), $(Chiffrement)"
    $null = Lance 'format.com' @($x, '/FS:FAT32', '/Q', '/Y'); Start-Sleep 3; Note "         apres format.com : $([Vol]::Systeme($r)), $(Chiffrement)"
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
