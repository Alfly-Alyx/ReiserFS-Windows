# Un ancien superbloc ReiserFS sur un disque donne depuis a un RAID, a LVM ou a LUKS : jamais monte, jamais ecrit.
# Lance par ecriture.ps1, etape "autres". ASCII seulement.
function Noyau($d) { $p = Partition1 $d; "\\?\GLOBALROOT\Device\Harddisk$($p.DiskNumber)\Partition$($p.PartitionNumber)\" }
function Empreinte($d) { python -I -c "import sys,hashlib; f=open(sys.argv[1],'rb'); f.seek(1<<20); print(hashlib.sha256(f.read(int(sys.argv[2]))).hexdigest())" $d $script:taille }

$d = Attache "$t\ecrit.img" @('gpt')
$r = "$(Lettre $d):\"; [IO.File]::WriteAllText("${r}garde", 'garde')
$taille = (Partition1 $d).Size; $n = Noyau $d
$s = [Vol]::Systeme($n); Verifie 'temoin : par le nom du noyau, le volume est du ReiserFS' ($s -like '*RFSD*') "$s $n"
Detache $d; Copy-Item $d "$d.sain"
foreach ($marque in 'RAID md 1.2', 'RAID md 1.1', 'RAID md 1.0', 'RAID md 0.90', 'LVM', 'LUKS', 'LUKS 2, copie', 'bcache', 'BitLocker', 'ext') {
    Copy-Item "$d.sain" $d -Force
    python -I "$root\tests\marques.py" $d (1MB) $taille $marque
    Verifie "$marque : marque posee" ($LASTEXITCODE -eq 0)
    $avant = Empreinte $d
    $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite; Start-Sleep 6      # le temps de la lettre automatique
    $s = [Vol]::Systeme((Noyau $d)); Verifie "$marque : pas monte" ($s -notlike '*RFSD*') $s; Note "         $s"
    $l = (Partition1 $d).DriveLetter; Verifie "$marque : pas de lettre" (-not [int]$l) $l
    Detache $d
    Verifie "$marque : rien n'est ecrit" ((Empreinte $d) -eq $avant)
}
# Marque laissee par un RAID que le disque a quitte avant d'etre formate en ReiserFS
foreach ($marque in '1.0, plus ancien', '0.90, plus ancien', '1.0, utilise apres') {
    Copy-Item "$d.sain" $d -Force
    python -I "$root\tests\marques.py" $d (1MB) $taille $marque
    $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite; Start-Sleep 6
    $s = [Vol]::Systeme((Noyau $d)); Verifie "ancien RAID $marque : $(if ($marque -like '*plus ancien') { 'monte' } else { 'pas monte' })" (($s -like '*RFSD*') -eq ($marque -like '*plus ancien')) "$s, taille $taille"
    Detache $d
}
Copy-Item "$d.sain" $d -Force
$r = Rattache $d; Verifie 'sans la marque, le volume revient' ([IO.File]::ReadAllText("${r}garde") -eq 'garde'); Essaie 'et s''ecrit' { [IO.File]::WriteAllText("${r}encore", 'x') }
Detache $d; Fsck $d 'apres les marques'
. "$here\fenetre.ps1"
