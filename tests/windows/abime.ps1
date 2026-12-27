# Volumes abimes, lance a la fin de ecriture.ps1 (chkdsk et urfsd.dll sont en place). ASCII seulement.
function Attends($code) { for ($i = 0; $i -lt 40; $i++) { if (& $code) { return $true }; Start-Sleep -Milliseconds 250 }; $false }
function Abime($d, $mode) { $o = Lance 'python' @('-I', "$here\abimer.py", $d, 1MB, $mode); Verifie "image abimee : $mode" ($LASTEXITCODE -eq 0) $o; Note "         $o" }

Note '[abime] un volume sain'
$r = Rattache $d; $x = $r.Substring(0, 2)
$null = New-Item -ItemType Directory "${r}plein"
foreach ($i in 1..30) { $null = New-Item -ItemType Directory "${r}plein\d$i"; foreach ($j in 1..60) { [IO.File]::WriteAllText("${r}plein\d$i\fichier$j", ('contenu ' * 50)) } }
[IO.File]::WriteAllText("${r}bon", 'bon')
Verifie 'sain : rien a lire ne manque' ([Etat]::LitTout("${r}plein") -eq 0)
Start-Sleep 2
$e = [Etat]::Volume($x); Verifie 'sain : FSCTL_IS_VOLUME_DIRTY repond 0' ($e -eq '0') $e
Verifie 'un dossier ou une place trop courte : refuses' ([Etat]::Dossier("${r}plein") -eq 87 -and [Etat]::Court($x) -eq 87) "$([Etat]::Dossier("${r}plein")) $([Etat]::Court($x))"
$o = Lance 'fsutil.exe' @('dirty', 'query', $x); Note "         $o"
Detache $d

Note '[abime] un defaut rencontre pendant l''usage'
Abime $d 'feuille'
$r = Rattache $d; $x = $r.Substring(0, 2)
$e = [Etat]::Ecoute($x); Verifie 'inscription aux evenements du volume' ($e -eq 0) $e
$avant = [Etat]::Volume($x); $n = [Etat]::LitTout("${r}plein"); Note "         etat avant : $avant ; $n lectures refusees"
Verifie 'le defaut est rencontre' ($n -gt 0)
Verifie 'l''evenement GUID_IO_VOLUME_NEED_CHKDSK arrive' (Attends { [Etat]::Recus -gt 0 })
$e = [Etat]::Volume($x); Verifie 'FSCTL_IS_VOLUME_DIRTY repond 1' ($e -eq '1') $e
$o = Lance 'fsutil.exe' @('dirty', 'query', $x); Note "         $o"
Refuse 'plus rien ne s''ecrit' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
Verifie 'le reste se lit encore' ([IO.File]::ReadAllText("${r}bon") -eq 'bon')
$null = [Etat]::LitTout("${r}plein"); Start-Sleep 3
Verifie 'un seul evenement, sans repetition' ([Etat]::Recus -eq 1) ([Etat]::Recus)
[Etat]::Cesse()
$o = Lance 'chkdsk.exe' @($x); Verifie 'chkdsk signale les erreurs' ($LASTEXITCODE -eq 3) "$LASTEXITCODE $o"
$o = Lance 'cmd.exe' @('/c', "echo Yes| $outils\reiserfsck.exe --rebuild-tree --quiet $x"); Verifie 'reiserfsck --rebuild-tree, accepte a la main' ($LASTEXITCODE -le 1) "$LASTEXITCODE $o"
$e = [Etat]::Volume($x); Verifie 'repare : plus signale, sans redemarrer' ($e -eq '0') $e
Essaie 'repare : le volume s''ecrit' { [IO.File]::WriteAllText("${r}repare", 'x') }
Detache $d
Fsck $d 'apres la reconstruction'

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
