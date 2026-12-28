# La fenetre "Repair this drive" de Windows, celle de l'explorateur, ouverte sur un volume abime. ASCII seulement.
# Classe et interface relevees par VolFormat dans shell32.dll ; Microsoft ne les documente pas.
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type -Name W -Namespace N -MemberDefinition '[DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, int m, IntPtr w, IntPtr l);'
$ouvre = "$t\ouvre.ps1"
@'
param($lecteur)
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices;
[ComImport, Guid("504b27aa-001f-4179-9ad0-663a37c317a9"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)] public interface IVerifie { [PreserveSig] int Montre(IntPtr parent, [MarshalAs(UnmanagedType.LPWStr)] string lecteur); }
public static class Ouvre {
  [StructLayout(LayoutKind.Sequential)] struct Options { public int taille, f, mode, delai, suivi, contexte, langue; public IntPtr serveur, parent; }
  [DllImport("ole32", CharSet=CharSet.Unicode, PreserveSig=false)] static extern void CoGetObject(string nom, ref Options o, ref Guid i, [MarshalAs(UnmanagedType.Interface)] out IVerifie v);
  public static string Va(string l) { var o = new Options(); o.taille = Marshal.SizeOf(o); o.contexte = 4; var i = typeof(IVerifie).GUID; IVerifie v;
    CoGetObject("Elevation:Administrator!new:{A4C31131-FF70-4984-AFD6-0609CED53AD6}", ref o, ref i, out v); return v.Montre(IntPtr.Zero, l).ToString("x"); } }'
[Ouvre]::Va($lecteur)
'@ | Set-Content $ouvre
$tout = [Windows.Automation.Condition]::TrueCondition
function Fenetres { foreach ($w in [Windows.Automation.AutomationElement]::RootElement.FindAll('Children', $tout)) { try {
    if ($w.Current.ClassName -notin '#32770', 'NativeHWNDHost') { continue }
    $p = (Get-Process -Id $w.Current.ProcessId -ErrorAction SilentlyContinue).ProcessName
    if ($p -in 'dllhost', 'explorer', 'powershell') { [pscustomobject]@{ Programme = $p; Fenetre = $w } } } catch { } } }
function Textes($f) { try { "$($f.Fenetre.Current.Name) | $(@($f.Fenetre.FindAll('Descendants', $tout) | ForEach-Object { $_.Current.Name } | Where-Object { $_ }) -join ' | ')" } catch { '' } }
function AttendsFenetre($texte, $secondes = 25) { for ($n = 0; $n -lt 2 * $secondes; $n++) { foreach ($f in @(Fenetres)) { if ((Textes $f) -like $texte) { return $f } }; Start-Sleep -Milliseconds 500 } }
function Appuie($f, $texte) { foreach ($e in $f.Fenetre.FindAll('Descendants', $tout)) { if ($e.Current.Name -like $texte -and $e.Current.NativeWindowHandle) { $null = [N.W]::PostMessage([IntPtr]$e.Current.NativeWindowHandle, 0xF5, [IntPtr]0, [IntPtr]0); return $true } }; $false }
function Ferme { foreach ($i in 1, 2) { foreach ($f in @(Fenetres)) { if (-not (Appuie $f 'Close')) { $null = [N.W]::PostMessage([IntPtr]$f.Fenetre.Current.NativeWindowHandle, 0x10, [IntPtr]0, [IntPtr]0) } }; Start-Sleep 1 } }
function Ouvre($x) { Start-Process powershell.exe -WindowStyle Hidden -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File $ouvre $x\" -RedirectStandardOutput "$t\ouvre.txt" -RedirectStandardError "$t\ouvre-err.txt" }

Copy-Item "$outils\urfsd.dll" "$env:SystemRoot\System32" -Force
$null = New-Item HKLM:\SOFTWARE\rfsd -Force; Set-ItemProperty HKLM:\SOFTWARE\rfsd Dossier $outils
foreach ($mode in 'etat', 'journal') {
    Note "[fenetre] $mode"
    $o = Lance 'python' @('-I', "$here\abimer.py", $d, 1MB, $mode); Verifie "image abimee : $mode" ($LASTEXITCODE -eq 0) $o
    $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite; $r = "$(Lettre $d):\"; $x = $r.Substring(0, 2)
    $e = [Etat]::Volume($x); Verifie "$mode : signale abime" ($e -eq '1') $e
    $q = AttendsFenetre '*scan and fix*' 12; Note "         question de Windows au branchement : $(if ($q) { Textes $q } else { 'aucune' })"; Ferme
    Ouvre $x
    $f = AttendsFenetre '*Repair this drive*'; Verifie "$mode : la fenetre de Windows propose de reparer" ([bool]$f) "$(Get-Content "$t\ouvre.txt", "$t\ouvre-err.txt" -ErrorAction SilentlyContinue) $(@(Fenetres | ForEach-Object { Textes $_ }) -join ' // ')"
    if ($f) { Note "         $($f.Programme) : $(Textes $f)" }
    if ($mode -eq 'etat') {     # refuser : rien ne change
        Ferme; $e = [Etat]::Volume($x); Verifie 'refuse : toujours signale' ($e -eq '1') $e
        Refuse 'refuse : toujours en lecture seule' { [IO.File]::WriteAllText("${r}nouveau", 'x') }
        Ouvre $x; $f = AttendsFenetre '*Repair this drive*'
    }
    if ($f) { Verifie "$mode : bouton de reparation" (Appuie $f 'Repair drive') (Textes $f) }
    $f = AttendsFenetre '*successfully*' 40; Verifie "$mode : la fenetre annonce la reparation" ([bool]$f) "$(@(Fenetres | ForEach-Object { Textes $_ }) -join ' // ')"
    if ($f) { Note "         $(Textes $f)" }
    $e = [Etat]::Volume($x); Verifie "$mode : plus signale" ($e -eq '0') $e
    Essaie "$mode : le volume s'ecrit de nouveau" { [IO.File]::WriteAllText("${r}repare-$mode", 'x') }
    Ferme; Detache $d; Fsck $d "$mode, repare par la fenetre"
}
