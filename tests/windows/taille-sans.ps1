# Avant le chargement du driver : Windows retrecit un volume ReiserFS, puis la partition reprend sa taille. Lance par essai.ps1. ASCII seulement.
. "$here\taille-outils.ps1"
function Empreinte($d) {      # tous les octets de la partition telle qu'elle etait
    $p = Get-Partition -DiskNumber $d | Where-Object Type -ne 'Reserved' | Select-Object -First 1; $h = [IO.File]::Open("\\.\PhysicalDrive$d", 'Open', 'Read', 'ReadWrite'); $null = $h.Seek($p.Offset, 'Begin')
    $a = [Security.Cryptography.SHA256]::Create(); $b = New-Object byte[] 1048576; for ($k = 0; $k -lt $script:entiere / 1MB; $k++) { $q = $h.Read($b, 0, 1048576); $null = $a.TransformBlock($b, 0, $q, $null, 0) }; $null = $a.TransformFinalBlock($b, 0, 0); $h.Close(); [Convert]::ToBase64String($a.Hash)
}
$sans = "$t\sans.vhdx"; $null = Diskpart "create vdisk file=$sans maximum=300 type=expandable", 'attach vdisk', 'convert gpt', 'create partition primary size=200', 'assign letter=V'; Start-Sleep 2
$o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); $l = 'V'; $n = (Get-DiskImage $sans).Number; $q = Get-Partition -DriveLetter V; $entiere = $q.Size
# Des octets au hasard dans les blocs libres, sauf au debut : la fin coupee n'est pas vide
[IO.File]::WriteAllText("$t\hasard.py", "import os`nf = open(r'\\.\V:', 'r+b', buffering=0)`nf.seek(120 << 20)`nfor i in range(7): f.write(os.urandom(1 << 20))`nf.seek(130 << 20)`nfor i in range(65): f.write(os.urandom(1 << 20))`n")
$o = python -I "$t\hasard.py" 2>&1 | Out-String; Verifie 'fin du volume remplie' ($LASTEXITCODE -eq 0) $o
$avant = Empreinte $n; Note "         $($entiere / 1MB) Mo, systeme : $([Vol]::Systeme("${l}:\"))"
$o = Diskpart "select volume $l", 'shrink desired=60'; $c = (Get-Partition -DiskNumber $n -PartitionNumber $q.PartitionNumber).Size; Verifie 'sans le driver, Windows raccourcit la partition' ($c -lt $entiere) "$c $o"
$k = [Proto]::Partition($n, $q.PartitionNumber, $entiere - $c); Start-Sleep 2; Update-Disk $n -ErrorAction SilentlyContinue; $c = (Get-Partition -DiskNumber $n -PartitionNumber $q.PartitionNumber).Size
Verifie 'partition rendue a sa taille exacte' ($k -eq 0 -and $c -eq $entiere) "$k $c $entiere"; Verifie 'pas un octet du volume n''a change' ((Empreinte $n) -eq $avant)
Dismount-DiskImage $sans | Out-Null; Start-Sleep 1
