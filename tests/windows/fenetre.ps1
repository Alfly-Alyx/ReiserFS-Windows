# La fenetre de la Gestion des disques, conduite par UI Automation : un volume, une entree de son menu, puis l'assistant. ASCII seulement.
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Windows.Forms
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class Fen { [DllImport("user32")] public static extern bool SetForegroundWindow(IntPtr h); [DllImport("user32")] public static extern bool ShowWindow(IntPtr h, int c); }'
$A = [Windows.Automation.AutomationElement]; $P = [Windows.Automation.TreeScope]; $tout = [Windows.Automation.Condition]::TrueCondition
function Sous($e, $motif, $genre = '', $attente = 15) {
    for ($i = 0; $i -lt $attente * 4; $i++) {
        foreach ($u in $e.FindAll($P::Descendants, $tout)) { try { if ($u.Current.Name -match $motif -and "$($u.Current.ControlType.ProgrammaticName)" -like "*$genre") { return $u } } catch { } }
        Start-Sleep -Milliseconds 250 }
}
function Noms($e) { ($e.FindAll($P::Descendants, $tout) | ForEach-Object { try { "$($_.Current.ControlType.ProgrammaticName -replace '.*\.'):$($_.Current.Name)" } catch { } } | Select-Object -Unique | Select-Object -First 70) -join ' ; ' }
function Appuie($e) { $m = $null; if ($e.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$m)) { $m.Invoke() } else { $e.SetFocus(); [Windows.Forms.SendKeys]::SendWait(' ') } }
function FenetreOuvre {
    $script:mmc = Start-Process mmc.exe 'diskmgmt.msc' -PassThru
    for ($i = 0; $i -lt 120; $i++) { $mmc.Refresh(); if ($mmc.MainWindowHandle -ne 0) { break }; Start-Sleep -Milliseconds 500 }
    $null = [Fen]::ShowWindow($mmc.MainWindowHandle, 3); $script:fen = $A::FromHandle($mmc.MainWindowHandle)
}
function FenetreFerme { if (-not $mmc.HasExited) { $mmc.Kill(); $mmc.WaitForExit() } }
# Ouvre le menu du volume et choisit une entree ; rend l'etat de cette entree : absente, grisee ou choisie
function FenetreMenu($lettre, $entree) {
    $v = Sous $fen "\($($lettre):\)" 'ListItem' 40; if (-not $v) { $v = Sous $fen "\($($lettre):\)" 'DataItem' 2 }
    if (-not $v) { Note "           fenetre : $(Noms $fen)"; return 'volume absent' }
    $script:ligne = ($v.FindAll($P::Children, $tout) | ForEach-Object { $_.Current.Name }) -join ' | '
    $s = $null; if ($v.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$s)) { $s.Select() }
    $null = [Fen]::SetForegroundWindow($mmc.MainWindowHandle); try { $v.SetFocus() } catch { }; Start-Sleep 1; [Windows.Forms.SendKeys]::SendWait('+{F10}'); Start-Sleep 1
    $m = Sous $A::RootElement $entree 'MenuItem' 8; if (-not $m) { Note "           menu : $(Noms $A::RootElement)"; [Windows.Forms.SendKeys]::SendWait('{ESC}'); return 'absente' }
    if (-not $m.Current.IsEnabled) { [Windows.Forms.SendKeys]::SendWait('{ESC}{ESC}'); return 'grisee' }
    Appuie $m; 'choisie'
}
# Suivant, suivant, terminer. Rend les textes de l'assistant et le message d'erreur s'il y en a un
function FenetreAssistant($titre) {
    $w = Sous $A::RootElement $titre 'Window' 20; if (-not $w) { return "pas d'assistant : $(Noms $A::RootElement)" }
    foreach ($b in 'Next', 'Next', 'Finish') { $u = Sous $w "^&?$b" 'Button' 10; if (-not $u) { return "pas de bouton $b : $(Noms $w)" }; $dit = Noms $w; for ($i = 0; $i -lt 40 -and -not $u.Current.IsEnabled; $i++) { Start-Sleep -Milliseconds 250 }; Appuie $u; Start-Sleep 1 }
    $dit
}
