# Volumes abimes, lance a la fin de ecriture.ps1 (chkdsk et urfsd.dll sont en place). ASCII seulement.
function Attends($code) { for ($i = 0; $i -lt 40; $i++) { if (& $code) { return $true }; Start-Sleep -Milliseconds 250 }; $false }
function Abime($d, $mode, $position = 50) { $o = Lance 'python' @('-I', "$here\abimer.py", $d, 1MB, $mode, $position); Verifie "image abimee : $mode" ($LASTEXITCODE -eq 0) $o; Note "         $o" }

Note '[abime] un volume sain'
$r = Rattache $d; $x = $r.Substring(0, 2)
$null = New-Item -ItemType Directory "${r}plein"
foreach ($i in 1..30) { $null = New-Item -ItemType Directory "${r}plein\d$i"; foreach ($j in 1..60) { [IO.File]::WriteAllText("${r}plein\d$i\fichier$j", ('contenu ' * 50)) } }
[IO.File]::WriteAllText("${r}bon", 'bon')
[Etat]::Lit("${r}plein"); Verifie 'sain : rien a lire ne manque' ([Etat]::Refus -eq 0 -and [Etat]::Muets -eq 0) ([Etat]::Detail)
Start-Sleep 2
$e = [Etat]::Volume($x); Verifie 'sain : FSCTL_IS_VOLUME_DIRTY repond 0' ($e -eq '0') $e
Verifie 'un dossier ou une place trop courte : refuses' ([Etat]::Dossier("${r}plein") -eq 87 -and [Etat]::Court($x) -eq 87) "$([Etat]::Dossier("${r}plein")) $([Etat]::Court($x))"
$o = Lance 'fsutil.exe' @('dirty', 'query', $x); Note "         $o"
Detache $d

Copy-Item $d "$d.sain"
foreach ($position in 30, 50, 70) {
Note "[abime] un defaut rencontre pendant l'usage, feuille a $position %"
Copy-Item "$d.sain" $d -Force
Abime $d 'feuille' $position
$r = Rattache $d; $x = $r.Substring(0, 2)
$e = [Etat]::Ecoute($x); Verifie 'inscription aux evenements du volume' ($e -eq 0) $e
$avant = [Etat]::Volume($x); [Etat]::Lit("${r}plein"); Note "         etat avant : $avant ; $([Etat]::Refus) refus, $([Etat]::Muets) manques muets :$([Etat]::Detail)"
Verifie 'le defaut est rencontre' ([Etat]::Refus -gt 0)
Verifie 'rien ne manque sans erreur' ([Etat]::Muets -eq 0) ([Etat]::Detail)
Verifie 'l''evenement GUID_IO_VOLUME_NEED_CHKDSK arrive' (Attends { [Etat]::Recus -gt 0 }) ([Etat]::Tous)
$e = [Etat]::Volume($x); Verifie 'FSCTL_IS_VOLUME_DIRTY repond 1' ($e -eq '1') $e
$o = Lance 'fsutil.exe' @('dirty', 'query', $x); Note "         $o"
Refuse 'plus rien ne s''ecrit' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
Verifie 'le reste se lit encore' ([IO.File]::ReadAllText("${r}bon") -eq 'bon')
[Etat]::Lit("${r}plein"); Start-Sleep 3
Verifie 'un seul evenement, sans repetition' ([Etat]::Recus -eq 1) ([Etat]::Tous)
[Etat]::Cesse()
$o = Lance 'chkdsk.exe' @($x); Verifie 'chkdsk signale les erreurs' ($LASTEXITCODE -eq 3) "$LASTEXITCODE $o"
$o = Lance 'cmd.exe' @('/c', "echo Yes| $outils\reiserfsck.exe --rebuild-tree --quiet $x"); Verifie 'reiserfsck --rebuild-tree, accepte a la main' ($LASTEXITCODE -le 1) "$LASTEXITCODE $o"
$e = [Etat]::Volume($x); Verifie 'repare : plus signale, sans redemarrer' ($e -eq '0') $e
Essaie 'repare : le volume s''ecrit' { [IO.File]::WriteAllText("${r}repare", 'x') }
Detache $d
Fsck $d 'apres la reconstruction'
}
Remove-Item "$d.sain"

Note '[abime] un defaut deja connu au montage'
foreach ($mode in 'etat', 'journal') {
    Abime $d $mode
    $r = Rattache $d; $x = $r.Substring(0, 2)
    $s = [Vol]::Systeme($r); Verifie "$mode : monte, et non RAW" ($s -notlike 'erreur*') $s
    $e = [Etat]::Volume($x); Verifie "$mode : signale des le montage" ($e -eq '1') $e
    Refuse "$mode : lecture seule" { [IO.File]::WriteAllText("${r}nouveau", 'x') }
    Verifie "$mode : se lit" ([IO.File]::ReadAllText("${r}bon") -eq 'bon')
    $o = Lance 'chkdsk.exe' @($x, '/F', '/X'); Verifie "$mode : chkdsk /F /X repare" ($LASTEXITCODE -in 0, 1) "$LASTEXITCODE $o"
    $e = [Etat]::Volume($x); Verifie "$mode : plus signale, sans redemarrer" ($e -eq '0') $e
    Essaie "$mode : le volume s'ecrit" { [IO.File]::WriteAllText("${r}repare-$mode", 'x') }
    Detache $d
    Fsck $d "$mode, apres reparation"
}
