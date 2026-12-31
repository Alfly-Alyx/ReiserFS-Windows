# La fenetre de la Gestion des disques, conduite par UI Automation : un volume, une entree de son menu, puis l'assistant. ASCII seulement.
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Windows.Forms
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class Fen { [DllImport("user32")] public static extern bool SetForegroundWindow(IntPtr h); [DllImport("user32")] public static extern bool ShowWindow(IntPtr h, int c); }'
$Auto = [Windows.Automation.AutomationElement]; $Portee = [Windows.Automation.TreeScope]; $tout = [Windows.Automation.Condition]::TrueCondition
function Sous($e, $motif, $genre = '', $attente = 15) {
    for ($i = 0; $i -lt $attente * 4; $i++) {
        foreach ($u in $e.FindAll($Portee::Descendants, $tout)) { try { if ($u.Current.Name -match $motif -and "$($u.Current.ControlType.ProgrammaticName)" -like "*$genre") { return $u } } catch { } }
        Start-Sleep -Milliseconds 250 }
}
function Noms($e) { ($e.FindAll($Portee::Descendants, $tout) | ForEach-Object { try { "$($_.Current.ControlType.ProgrammaticName -replace '.*\.'):$($_.Current.Name)" } catch { } } | Select-Object -Unique | Select-Object -First 70) -join ' ; ' }
function Appuie($e) { $m = $null; if ($e.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$m)) { $m.Invoke() } else { $e.SetFocus(); [Windows.Forms.SendKeys]::SendWait(' ') } }
function FenetreOuvre {
    $script:mmc = Start-Process mmc.exe 'diskmgmt.msc' -PassThru
    for ($i = 0; $i -lt 120; $i++) { $mmc.Refresh(); if ($mmc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 500 }
    $null = [Fen]::ShowWindow($mmc.MainWindowHandle, 3); $script:fen = $Auto::FromHandle($mmc.MainWindowHandle)
}
function FenetreFerme { if (-not $mmc.HasExited) { $mmc.Kill(); $mmc.WaitForExit() } }
# Ouvre le menu du volume et choisit une entree ; rend l'etat de cette entree : absente, grisee ou choisie
function FenetreMenu($lettre, $entree) {
    $v = Sous $fen "\($($lettre):\)" 'ListItem' 40; if (-not $v) { $v = Sous $fen "\($($lettre):\)" 'DataItem' 2 }
    if (-not $v) { Note "           fenetre : $(Noms $fen)"; return 'volume absent' }
    $script:ligne = ($v.FindAll($Portee::Children, $tout) | ForEach-Object { $_.Current.Name }) -join ' | '
    $s = $null; if ($v.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$s)) { $s.Select() }
    $null = [Fen]::SetForegroundWindow($mmc.MainWindowHandle); try { $v.SetFocus() } catch { }; Start-Sleep 1; [Windows.Forms.SendKeys]::SendWait('+{F10}'); Start-Sleep 1
    $m = Sous $Auto::RootElement $entree 'MenuItem' 8; if (-not $m) { Note "           menu : $(Noms $Auto::RootElement)"; [Windows.Forms.SendKeys]::SendWait('{ESC}'); return 'absente' }
    if (-not $m.Current.IsEnabled) { [Windows.Forms.SendKeys]::SendWait('{ESC}{ESC}'); return 'grisee' }
    Appuie $m; 'choisie'
}
# Suivant, suivant, terminer. Rend les textes de l'assistant et le message d'erreur s'il y en a un
function FenetreAssistant($titre) {
    $w = Sous $Auto::RootElement $titre 'Window' 20; if (-not $w) { return "pas d'assistant : $(Noms $Auto::RootElement)" }
    foreach ($b in 'Next', 'Next', 'Finish') { $u = Sous $w "^&?$b" 'Button' 10; if (-not $u) { return "pas de bouton $b : $(Noms $w)" }; $dit = Noms $w; for ($i = 0; $i -lt 40 -and -not $u.Current.IsEnabled; $i++) { Start-Sleep -Milliseconds 250 }; Appuie $u; Start-Sleep 1 }
    $dit
}
# Le dialogue de reduction : note la place proposee, demande $mo, puis valide. Un avertissement qui suit est rendu et accepte
function FenetreReduit($mo) {
    $w = Sous $Auto::RootElement '^Shrink [A-Z]:|^Shrink Volume' 'Window' 90; if (-not $w) { return "pas de dialogue : $(Noms $Auto::RootElement)" }
    $l = foreach ($e in $w.FindAll($Portee::Descendants, (New-Object Windows.Automation.PropertyCondition $Auto::ControlTypeProperty, ([Windows.Automation.ControlType]::Edit)))) { $m = $null; if ($e.TryGetCurrentPattern([Windows.Automation.ValuePattern]::Pattern, [ref]$m)) { "$($e.Current.Name) $($m.Current.Value)"; if (-not $m.Current.IsReadOnly -and $e.Current.IsEnabled) { $m.SetValue("$mo") } } }
    Note "           dialogue : $($l -join ' ; ') ; $(Noms $w)"
    $b = Sous $w '^&?Shrink$' 'Button' 5; if (-not $b -or -not $b.Current.IsEnabled) { $c = Sous $w '^Cancel' 'Button' 3; if ($c) { Appuie $c }; return 'bouton gris' }
    $j = $b.Current.NativeWindowHandle; [Windows.Forms.SendKeys]::Flush(); $b.SetFocus(); [Windows.Forms.SendKeys]::SendWait('{ENTER}'); Start-Sleep 2; $dit = ''
    for ($i = 0; $i -lt 8; $i++) { $y = Sous $Auto::RootElement '^&?(Yes|OK)$' 'Button' 1; if ($y) { $u = [Windows.Automation.TreeWalker]::ControlViewWalker.GetParent($y); $dit += "AVERTISSEMENT : $(Noms $u) "; Appuie $y; Start-Sleep 2 } else { Start-Sleep -Milliseconds 500 } }
    $dit
}
