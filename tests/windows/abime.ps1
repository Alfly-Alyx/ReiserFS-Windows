# Volumes abimes, lance a la fin de ecriture.ps1 (chkdsk et urfsd.dll sont en place). ASCII seulement.
function Attends($code) { for ($i = 0; $i -lt 40; $i++) { if (& $code) { return $true }; Start-Sleep -Milliseconds 250 }; $false }
function Abime($d, $mode, $position = 50) { $o = Lance 'python' @('-I', "$here\abimer.py", $d, 1MB, $mode, $position); Verifie "image abimee : $mode" ($LASTEXITCODE -eq 0) $o; Note "         $o" }

# Ce que lit la tache de VolFormat : une fois par montage, evenement 55 du driver avec le nom du volume
$depuis = Get-Date
function Journal { @(Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 55; StartTime = $script:depuis } -ErrorAction SilentlyContinue) }
function Peripherique($x) { $s = New-Object Text.StringBuilder 260; $null = [Nom]::QueryDosDevice($x, $s, 260); $s.ToString() }
Add-Type 'using System.Runtime.InteropServices; using System.Text; public static class Nom { [DllImport("kernel32", CharSet=CharSet.Unicode)] public static extern uint QueryDosDevice(string n, StringBuilder s, int l); }'
function Journalise($cas, $x) {
    $null = Attends { (Journal).Count -gt 0 }; Start-Sleep 2; $j = Journal; $p = Peripherique $x
    Verifie "$cas : un seul evenement 55, au nom du volume" ($j.Count -eq 1 -and @($j[0].Properties | ForEach-Object Value) -contains $p) "$($j.Count) $p $($j | ForEach-Object { "[$($_.ProviderName) $(@($_.Properties | ForEach-Object Value) -join '|')]" })"
}
# Le retrait et le retour du support, que Windows attend pour poser sa question. Sous Windows Server, il ne la pose jamais.
function Signaux { "$(([regex]::Matches([Etat]::Tous, 'd07433c1-')).Count) $(([regex]::Matches([Etat]::Tous, 'd07433c0-')).Count)" }
Note '[abime] un volume sain'
$r = Rattache $d; $x = $r.Substring(0, 2)
$null = New-Item -ItemType Directory "${r}plein"
foreach ($i in 1..30) { $null = New-Item -ItemType Directory "${r}plein\d$i"; foreach ($j in 1..60) { [IO.File]::WriteAllText("${r}plein\d$i\fichier$j", ('contenu ' * 50)) } }
[IO.File]::WriteAllText("${r}bon", 'bon')
$null = New-Item -ItemType Directory "${r}bords"      # tailles inegales, leur nom
foreach ($j in 1..300) { $n = 150 + $j * 30; [IO.File]::WriteAllText("${r}bords\$n", ('c' * $n)) }
[Etat]::Lit("${r}plein"); Verifie 'sain : rien a lire ne manque' ([Etat]::Refus -eq 0 -and [Etat]::Muets -eq 0) ([Etat]::Detail)
Start-Sleep 2
$e = [Etat]::Volume($x); Verifie 'sain : FSCTL_IS_VOLUME_DIRTY repond 0' ($e -eq '0') $e
Note "         sans droit d'ecriture : $x $([Etat]::SansDroit($x, 0x80)) / $([Etat]::SansDroit($x, 0)), C: $([Etat]::SansDroit('C:', 0x80)) / $([Etat]::SansDroit('C:', 0))"
$null = [Etat]::Ecoute($x); $o = Lance "$outils\rfsdopt.exe" @('/ALERTNOW'); $k = $LASTEXITCODE; Start-Sleep 2; $s = Signaux; Verifie 'sain : rfsdopt /ALERT ne signale rien' ($k -eq 0 -and $s -eq '0 0') "$k $o $s"; [Etat]::Cesse()
Verifie 'un dossier ou une place trop courte : refuses' ([Etat]::Dossier("${r}plein") -eq 87 -and [Etat]::Court($x) -eq 87) "$([Etat]::Dossier("${r}plein")) $([Etat]::Court($x))"
$o = Lance 'fsutil.exe' @('dirty', 'query', $x); Note "         $o"
Detache $d

Copy-Item $d "$d.sain"
foreach ($position in 30, 50, 'contenu') {
Note "[abime] un defaut rencontre pendant l'usage, $position"
Copy-Item "$d.sain" $d -Force
Verifie 'pas d''evenement 55 avant le defaut' ((Journal).Count -eq 0) (Journal).Count
if ($position -eq 'contenu') { Abime $d 'contenu' } else { Abime $d 'feuille' $position }
$r = Rattache $d; $x = $r.Substring(0, 2)
$e = [Etat]::Ecoute($x); Verifie 'inscription aux evenements du volume' ($e -eq 0) $e
$avant = [Etat]::Volume($x); [Etat]::Lit("${r}plein"); Note "         etat avant : $avant ; $([Etat]::Refus) refus, $([Etat]::Muets) manques muets :$([Etat]::Detail)"
Verifie 'le defaut est rencontre' ([Etat]::Refus -gt 0)
Verifie 'chaque refus dit que le fichier est abime' (-not [Etat]::Etranges) ([Etat]::Etranges)
Verifie 'rien ne manque sans erreur' ([Etat]::Muets -eq 0) ([Etat]::Detail)
Verifie 'l''evenement GUID_IO_VOLUME_NEED_CHKDSK arrive' (Attends { [Etat]::Recus -gt 0 }) ([Etat]::Tous)
$e = [Etat]::Volume($x); Verifie 'FSCTL_IS_VOLUME_DIRTY repond 1' ($e -eq '1') $e
$o = Lance 'fsutil.exe' @('dirty', 'query', $x); Note "         $o"
Refuse 'plus rien ne s''ecrit' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
Verifie 'le reste se lit encore' ([IO.File]::ReadAllText("${r}bon") -eq 'bon')
[Etat]::Lit("${r}plein"); Start-Sleep 3
Verifie 'un seul evenement, sans repetition' ([Etat]::Recus -eq 1) ([Etat]::Tous)
$s = Signaux; Verifie 'Windows est averti une fois : support retire, support revenu' ($s -eq '1 1') "$s $([Etat]::Tous)"
[Etat]::Cesse()
Journalise "feuille $position" $x
# Le dommage est note sur le disque : au branchement suivant, Windows le sait sans signal
Detache $d; $r = Rattache $d; $x = $r.Substring(0, 2)
$e = [Etat]::Volume($x); Verifie 'rebranche : encore dit abime' ($e -eq '1') $e
Verifie 'rebranche : se lit' ([IO.File]::ReadAllText("${r}bon") -eq 'bon')
$e = [Etat]::Ecoute($x); [Etat]::Lit("${r}plein"); Start-Sleep 3; $s = Signaux; Verifie 'rebranche : aucun signal' ($s -eq '0 0') "$s $([Etat]::Tous)"
$o = Lance "$outils\rfsdopt.exe" @('/ALERTNOW'); $k = $LASTEXITCODE; $null = Attends { (Signaux) -eq '1 1' }; Start-Sleep 1
$s = Signaux; Verifie 'ouverture de session : un seul signal, a la demande' ($k -eq 0 -and $s -eq '1 1') "$k $o $s"; [Etat]::Cesse()
Verifie 'apres le signal : le volume se lit toujours, meme lettre' ([IO.File]::ReadAllText("${r}bon") -eq 'bon')
$o = Lance 'chkdsk.exe' @($x); Verifie 'chkdsk signale les erreurs' ($LASTEXITCODE -eq 3) "$LASTEXITCODE $o"
$o = Lance 'cmd.exe' @('/c', "echo Yes| $outils\reiserfsck.exe --rebuild-tree --quiet $x"); Verifie 'reiserfsck --rebuild-tree, accepte a la main' ($LASTEXITCODE -le 1) "$LASTEXITCODE $o"
$e = [Etat]::Volume($x); Verifie 'repare : plus signale, sans redemarrer' ($e -eq '0') $e
Essaie 'repare : le volume s''ecrit' { [IO.File]::WriteAllText("${r}repare", 'x') }
Detache $d
Fsck $d 'apres la reconstruction'
Verifie 'pas d''evenement de plus apres la reparation' ((Journal).Count -eq 2) (Journal).Count
Start-Sleep 1; $depuis = Get-Date
}

Note '[abime] le dossier racine illisible'
Copy-Item "$d.sain" $d -Force
Abime $d 'feuille' 0
$r = Rattache $d; $x = $r.Substring(0, 2)
foreach ($i in 1, 2) { $s = [Vol]::Systeme($r); Verifie "racine : GetVolumeInformation repond, appel $i" ($s -like '*RFSD*') $s }
$e = [Etat]::Volume($x); Verifie 'racine : FSCTL_IS_VOLUME_DIRTY repond 1' ($e -eq '1') $e
$m = try { "$([IO.Directory]::GetFileSystemEntries($r).Count) noms" } catch { $_.Exception.InnerException.HResult.ToString('x') }
Verifie 'racine : la liste est refusee, et non vide' ($m -eq '80070570') $m
$m = try { [IO.File]::ReadAllText("${r}bon") } catch { $_.Exception.InnerException.HResult.ToString('x') }
Verifie 'racine : un fichier est dit abime, et non absent' ($m -in 'bon', '80070570') $m
Refuse 'racine : rien ne s''ecrit' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
Journalise 'racine' $x
$o = [Etat]::Fenetre($x); Verifie 'racine : ChkdskEx est appele, des erreurs restent' ($o -eq 'True 3 0') $o
$o = Lance 'cmd.exe' @('/c', "echo Yes| $outils\reiserfsck.exe --rebuild-tree --quiet $x"); Verifie 'racine : reiserfsck --rebuild-tree' ($LASTEXITCODE -le 1) "$LASTEXITCODE $o"
Essaie 'racine : reparee, le volume s''ecrit' { [IO.File]::WriteAllText("${r}repare", 'x') }
Detache $d
Fsck $d 'racine, apres la reconstruction'
Start-Sleep 1; $depuis = Get-Date
Copy-Item "$d.sain" $d -Force     # la reconstruction met les fichiers dans lost+found
Remove-Item "$d.sain"

Note '[abime] un defaut deja connu au montage'
foreach ($cas in 'etat', 'journal', 'etat par la fenetre', 'journal par la fenetre') {
    $mode = $cas.Split(' ')[0]; Note "[abime] $cas"
    Abime $d $mode
    $r = Rattache $d; $x = $r.Substring(0, 2)
    $s = [Vol]::Systeme($r); Verifie "$mode : monte, et non RAW" ($s -notlike 'erreur*') $s
    $e = [Etat]::Volume($x); Verifie "$mode : signale des le montage" ($e -eq '1') $e
    Journalise $cas $x
    Refuse "$mode : lecture seule" { [IO.File]::WriteAllText("${r}nouveau", 'x') }
    Verifie "$mode : se lit" ([IO.File]::ReadAllText("${r}bon") -eq 'bon')
    Note "         sans droit d'ecriture : $([Etat]::SansDroit($x, 0x80)) / $([Etat]::SansDroit($x, 0))"
    if ($cas -like '*fenetre') { $o = [Etat]::Fenetre($x); Verifie "$cas : ChkdskEx repare" ($o -eq 'True 1 0') $o }
    else { $o = Lance 'chkdsk.exe' @($x, '/F', '/X'); Verifie "$mode : chkdsk /F /X repare" ($LASTEXITCODE -in 0, 1) "$LASTEXITCODE $o" }
    $e = [Etat]::Volume($x); Verifie "$mode : plus signale, sans redemarrer" ($e -eq '0') $e
    Essaie "$mode : le volume s'ecrit" { [IO.File]::WriteAllText("${r}repare-$($cas.Length)", 'x') }
    Detache $d
    Fsck $d "$mode, apres reparation"
    Start-Sleep 1; $depuis = Get-Date
}
