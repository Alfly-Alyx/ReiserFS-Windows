# Changer la taille dans un volume chiffre et ouvert : rien autour ne doit changer. $quoi : le nom, $x : la lettre, $outils. ASCII seulement.
function Commande($option) { $script:dit = Lance "$outils\rfsdopt.exe" @($x, "/SIZE$option"); $script:code = $LASTEXITCODE; Note "         $(($dit -split '[\r\n]+' | Where-Object { $_ }) -join ' | ')" }
function Mesures { Commande ''; if ($dit -match '(\d+) M[Bo]\D+(\d+) M[Bo]\D+(\d+) M[Bo]') { [int]$Matches[1]; [int]$Matches[2]; [int]$Matches[3] } }
function Annonce { [Math]::Ceiling((New-Object IO.DriveInfo $x.Substring(0, 1)).TotalSize / 1MB) }
function Sommes2 { @(Get-ChildItem "$x\" -Recurse -Force -File -ErrorAction SilentlyContinue | Where-Object { -not ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) } | Get-FileHash | ForEach-Object { "$($_.Path) $($_.Hash)" } | Sort-Object) -join "`n" }
# Une marque dans tout un fichier, avant et apres chaque changement : elle ne doit jamais se lire sur le disque
$marque = 'CLAIR' + [guid]::NewGuid().ToString('N')
function Clair($ou) { $q = python -I "$here\clair.py" $ou $marque 2>&1 | Out-String; if ($LASTEXITCODE) { "illisible : $q" } else { [int]$q } }
function EcritMarque($nom, $fois = 40000) { $b = [Text.Encoding]::ASCII.GetBytes($marque * $fois); [IO.File]::WriteAllBytes("$x\$nom", $b) }
function PasEnClair($quoi, $ou, $attendu) { $q = Clair $ou; Verifie "$quoi : rien en clair sur le disque" ($q -is [int] -and $q -eq 0) $q }
# $fin : 'petit' laisse le volume au plus petit, sinon il reprend sa place
function Dedans($quoi, $fin, $rouvre) {
    [IO.File]::WriteAllBytes("$x\taille1", (New-Object byte[] 3000000)); [IO.File]::WriteAllText("$x\taille2", 'taille'); EcritMarque 'marque1'; $q = Clair "\\.\$x"; Verifie "$quoi : la marque se lit dans le volume ouvert" ($q -is [int] -and $q -gt 1000) $q
    $avant = Sommes2; $m = Mesures; Verifie "$quoi : tailles annoncees" ($code -eq 0 -and $m[1] -le $m[0] -and $m[0] -le $m[2]) "$code $m"
    Commande ":$($m[2] + 20)"; Verifie "$quoi : plus grand que ce qui le contient, refuse" ($code -eq 7) $code
    if ($m[1] -ge $m[0]) { Verifie "$quoi : assez de place pour l'essai" $false "$m"; return }
    Commande ":$($m[1])"; $a = Annonce; Verifie "$quoi : retreci" ($code -eq 0 -and $a -le $m[1]) "$code, $a Mo"
    if ($rouvre) { & $rouvre }; $a = Annonce; $s = Sommes2; Verifie "$quoi : retreci, fichiers identiques" ($s -ceq $avant -and $a -le $m[1]) "$a Mo"
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$quoi : retreci, reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    EcritMarque 'marque2' 10000; if ($fin -eq 'petit') { return }; $avant = Sommes2
    Commande ':MAX'; $a = Annonce; Verifie "$quoi : agrandi" ($code -eq 0 -and $a -ge $m[0]) "$code, $a Mo"
    if ($rouvre) { & $rouvre }; $s = Sommes2; Verifie "$quoi : agrandi, fichiers identiques" ($s -ceq $avant -and (Annonce) -ge $m[0])
    $q = Clair "\\.\$x"; Remove-Item "$x\taille1"; foreach ($k in 3..4) { EcritMarque "marque$k" }      # aussi dans la place rendue
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$quoi : agrandi, reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
}
