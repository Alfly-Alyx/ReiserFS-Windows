# La fenetre de l'installateur, cliquee comme par une personne. ASCII seulement.
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
Add-Type -Name F -Namespace N -MemberDefinition '[DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, int m, IntPtr w, IntPtr l); [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, int f);'
function Morceaux($w) { @($w.FindAll('Descendants', [Windows.Automation.Condition]::TrueCondition)) }
function Bouton($w, $id) { $b = @(Morceaux $w | Where-Object { $_.Current.AutomationId -eq "$id" -and $_.Current.ClassName -eq 'Button' })[0]; $null = [N.F]::PostMessage([IntPtr]$b.Current.NativeWindowHandle, 0xF5, [IntPtr]0, [IntPtr]0) }
function Coche($e) { "$($e.GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern).Current.ToggleState)" }
# L'image va dans le journal, en base64 : rien n'est garde ailleurs
function Capture($w, $nom) { $q = $w.Current.BoundingRectangle; $b = New-Object Drawing.Bitmap ([int]$q.Width), ([int]$q.Height); $g = [Drawing.Graphics]::FromImage($b); $dc = $g.GetHdc()
    $null = [N.F]::PrintWindow([IntPtr]$w.Current.NativeWindowHandle, $dc, 2); $g.ReleaseHdc($dc); $m = New-Object IO.MemoryStream; $b.Save($m, [Drawing.Imaging.ImageFormat]::Png)
    $s = [Convert]::ToBase64String($m.ToArray()); for ($i = 0; $i -lt $s.Length; $i += 2000) { Write-Host "CAPTURE $nom $($s.Substring($i, [Math]::Min(2000, $s.Length - $i)))" } }
function Choix($cas, $langue, $avecVolFormat, $fin) {
    Note "[choix] $cas"
    $p = Start-Process "$t\setup-$langue.exe" -PassThru; $null = $p.Handle; $w = $null
    for ($i = 0; $i -lt 60 -and -not $w; $i++) { Start-Sleep -Milliseconds 500; $p.Refresh(); if ($p.MainWindowHandle -ne 0) { $w = [Windows.Automation.AutomationElement]::FromHandle($p.MainWindowHandle) } }
    if (-not $w) { Verifie "$cas : la fenetre s'ouvre" $false; if (-not $p.HasExited) { $p.Kill() }; return }
    Start-Sleep 1; Verifie "$cas : titre" ($w.Current.Name -like 'ReiserFS for Windows 0.28*') $w.Current.Name
    Bouton $w 1; Start-Sleep 2                      # la licence
    $nom = "$langue-$fin"; Capture $w $nom
    $m = Morceaux $w; $noms = @($m | ForEach-Object { $_.Current.Name } | Where-Object { $_ }); Note "         $($noms -join ' | ')"
    $c = @($m | Where-Object { $_.Current.ControlType.ProgrammaticName -eq 'ControlType.CheckBox' })
    Verifie "$cas : pilote coche et grise" ($c.Count -eq 2 -and (Coche $c[0]) -eq 'On' -and -not $c[0].Current.IsEnabled) $c.Count
    Verifie "$cas : VolFormat coche et modifiable" ($c.Count -eq 2 -and (Coche $c[1]) -eq 'On' -and $c[1].Current.IsEnabled)
    $mots = if ($langue -eq 1036) { 'Pilote', 'Documentation du pilote (GitHub)', 'VolFormat (utilitaire de formatage)', 'Documentation de VolFormat (GitHub)', 'Installer', 'Annuler' } else { 'Driver', 'Driver documentation (GitHub)', 'VolFormat (formatting utility)', 'VolFormat documentation (GitHub)', 'Install', 'Cancel' }
    $absents = @($mots | Where-Object { $x = $_; -not ($noms | Where-Object { $_.Replace('&', '') -eq $x }) }); Verifie "$cas : textes de sa langue" ($absents.Count -eq 0) "absents : $($absents -join ', ')"
    if (-not $avecVolFormat) { $c[1].GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern).Toggle(); Verifie "$cas : la case se decoche" ((Coche $c[1]) -eq 'Off') }
    if ($fin -eq 'Annule') { Bouton $w 2 } else {
        Bouton $w 1
        # A la fin, le bouton Fermer s'allume
        for ($i = 0; $i -lt 180 -and -not $p.HasExited; $i++) { Start-Sleep 1; $b = @(Morceaux $w | Where-Object { $_.Current.AutomationId -eq '1' })[0]; if ($b -and $b.Current.IsEnabled) { break } }
        Capture $w "$nom-fini"; Bouton $w 1
    }
    if (-not $p.WaitForExit(20000)) { Verifie "$cas : la fenetre se ferme" $false; $p.Kill(); return }
    if ($fin -ne 'Annule') { Verifie "$cas : code 0" ($p.ExitCode -eq 0) $p.ExitCode }
}
