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
# Windows reformate un volume ReiserFS : son dernier fichier se ferme quand l'autre systeme est deja monte
$r = Rattache $d; $x = $r.Substring(0, 2)
# exFAT remettait son premier secteur apres notre formatage
foreach ($i in @(1)) { foreach ($fs in 'NTFS', 'FAT32', 'exFAT') {
    try { [IO.File]::WriteAllText("${r}reformate", 'x'); $null = [IO.Directory]::GetFiles($r) } catch { Note "         $_" }
    $o = Lance 'format.com' @($x, "/FS:$fs", '/Q', '/Y'); $s = [Vol]::Systeme($r); Verifie "reformate en $fs, fois $i" ($LASTEXITCODE -eq 0 -and $s -eq $fs) "$LASTEXITCODE $s $o"
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); $s = [Vol]::Systeme($r); Verifie "puis de nouveau en ReiserFS, fois $i" ($LASTEXITCODE -eq 0 -and $s -like '*RFSD*') "$LASTEXITCODE $s $o"
} }
Essaie 'et s''ecrit apres ces formatages' { [IO.File]::WriteAllText("${r}fin", 'x') }
Detache $d
# Un autre outil a change la taille de la partition sans toucher a ReiserFS, un journal attendant d'etre recopie
python -I -c "import sys; f=open(sys.argv[1],'rb'); f.seek(1<<20); open(sys.argv[2],'wb').write(f.read(int(sys.argv[3])))" "$d.sain" "$t\taille.img" $taille   # Avec un fichier : ecrit.img est vide
python -I -c "import re,sys,random,struct; s=open(sys.argv[1],encoding='utf-8').read(); i=s.index('def pending'); exec(s[i:i+re.search(r'\n(?=\S)', s[i+9:]).start()+9]); pending(sys.argv[2])" "$root\tests\test_outils.py" "$t\taille.img"
Verifie 'taille changee : journal en attente' ($LASTEXITCODE -eq 0)
foreach ($c in @(-8, 'reduite'), @(64, 'agrandie')) {
    $f = "$t\taille2.img"; Copy-Item "$t\taille.img" $f -Force; $h = [IO.File]::Open($f, 'Open'); $h.SetLength($h.Length + $c[0] * 1MB); $h.Dispose()
    $d = Attache $f @('gpt'); $taille = (Partition1 $d).Size; $r = "$(Lettre $d):\"; Start-Sleep 2
    $s = [Vol]::Systeme($r); Verifie "partition $($c[1]) : montee" ($s -like '*RFSD*') $s
    $l = foreach ($i in 1..5) { try { "$([IO.Directory]::GetFileSystemEntries($r).Count) noms, $([IO.File]::ReadAllText("${r}garde"))"; break } catch { "$($_.Exception.InnerException.Message) 0x$('{0:x}' -f $_.Exception.InnerException.HResult) (systeme : $([Vol]::Systeme($r)))"; Start-Sleep 1 } }
    Verifie "partition $($c[1]) : se liste" ("$(@($l)[0])" -match '^[1-9]\d* noms, garde$') "$($l -join ' | ')"; Note "         $($l -join ' | ')"
    if ($c[0] -lt 0) {
        Refuse 'partition reduite : lecture seule' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
        $o = Lance "$outils\reiserfsck.exe" @('--fix-fixable', '--yes', '--quiet', $r.Substring(0, 2)); Verifie 'partition reduite : reparation refusee, avec la raison' ($LASTEXITCODE -gt 1 -and $o -match 'not big enough') "$LASTEXITCODE $o"
        Detache $d; $k = python -I -c "import sys; a=open(sys.argv[1],'rb'); a.seek(1<<20); b=open(sys.argv[2],'rb').read(); print(a.read(len(b)) == b)" $d $f
        Verifie 'partition reduite : rien n''est ecrit, meme le journal' ($k -eq 'True') $k
    } else {
        $avant = (New-Object IO.DriveInfo $r).TotalSize
        Essaie 'partition agrandie : s''ecrit' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
        $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $r.Substring(0, 2)); Verifie 'partition agrandie : reiserfsck' ($LASTEXITCODE -eq 0) $o
        Verifie 'partition agrandie : ReiserFS garde sa taille' ($avant -le (Get-Item "$t\taille.img").Length) "$avant"
        Detache $d
    }
}
. "$here\fenetre.ps1"

# Une partition de type Linux, que Windows cache, formatee en ReiserFS : une lettre au rebranchement, comme NTFS, et le meme type
Add-Type -TypeDefinition 'using System.Runtime.InteropServices; using System.Text; public static class Nom { [DllImport("kernel32", CharSet=CharSet.Unicode)] static extern uint QueryDosDeviceW(string n, StringBuilder b, int c); public static string Cible(string n) { var b = new StringBuilder(1000); return QueryDosDeviceW(n, b, 1000) == 0 ? "" : b.ToString(); } }'
[IO.File]::WriteAllBytes("$t\nu.img", (New-Object byte[] (64MB)))
foreach ($style in 'gpt', 'mbr') {
    $d = Attache "$t\nu.img" @($style); Start-Sleep 3; $p = Partition1 $d; $type = "$($p.GptType)$($p.MbrType)"
    Verifie "$style Linux vide : pas de lettre" (-not [int]$p.DriveLetter) "$($p.DriveLetter)"
    # Le programme veut le nom du volume, pas celui de la partition
    $nom = [Nom]::Cible("Harddisk$($p.DiskNumber)Partition$($p.PartitionNumber)"); Note "         $nom"
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $nom); Verifie "$style Linux : formate" ($LASTEXITCODE -eq 0) $o
    Note "         lettre sans rebrancher : '$(Lettre $d)'"
    Detache $d; $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite; $l = Lettre $d; Verifie "$style Linux, rebranche : une lettre" $l
    if ($l) { Essaie "$style Linux : se lit et s'ecrit" { [IO.File]::WriteAllText("${l}:\x", 'x'); if ([IO.File]::ReadAllText("${l}:\x") -ne 'x') { throw 'contenu' } } }
    $p = Partition1 $d; Verifie "$style Linux : type de partition garde" ("$($p.GptType)$($p.MbrType)" -eq $type) "$type, $($p.GptType)$($p.MbrType)"; Note "         type $type, lettre $l"; Detache $d
}
