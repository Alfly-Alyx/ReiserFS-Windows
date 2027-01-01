# La fenetre de la Gestion des disques, conduite par UI Automation : un volume, une entree de son menu, puis l'assistant. ASCII seulement.
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Windows.Forms
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class Fen { [DllImport("user32")] public static extern bool SetForegroundWindow(IntPtr h); [DllImport("user32")] public static extern bool ShowWindow(IntPtr h, int c); }'
# La liste des volumes ne montre pas toujours ses lignes a UI Automation : la lire et y choisir une ligne par ses messages
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Runtime.InteropServices; using System.Text;
public static class Lignes {
  delegate bool Un(IntPtr h, IntPtr p);
  [DllImport("user32")] static extern bool EnumChildWindows(IntPtr h, Un e, IntPtr p);
  [DllImport("user32", CharSet=CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder b, int n);
  [DllImport("user32")] static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("kernel32")] static extern IntPtr OpenProcess(uint a, bool i, int p);
  [DllImport("kernel32")] static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32")] static extern IntPtr VirtualAllocEx(IntPtr p, IntPtr a, IntPtr n, uint t, uint f);
  [DllImport("kernel32")] static extern bool VirtualFreeEx(IntPtr p, IntPtr a, IntPtr n, uint t);
  [DllImport("kernel32")] static extern bool WriteProcessMemory(IntPtr p, IntPtr a, byte[] b, IntPtr n, out IntPtr k);
  [DllImport("kernel32")] static extern bool ReadProcessMemory(IntPtr p, IntPtr a, byte[] b, IntPtr n, out IntPtr k);
  delegate bool Haut(IntPtr h, IntPtr p);
  [DllImport("user32")] static extern bool EnumWindows(Haut e, IntPtr p);
  [DllImport("user32")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32")] static extern int GetWindowThreadProcessId(IntPtr h, out int p);
  [DllImport("user32")] static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32")] static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32")] static extern bool ClientToScreen(IntPtr h, int[] p);
  [DllImport("user32")] static extern bool SetCursorPos(int x, int y);
  [DllImport("user32")] static extern void mouse_event(uint f, int x, int y, int d, IntPtr e);
  public static string Vu = "";
  // Le menu ouvert, que UI Automation ne montre pas : rend l'etat de l'entree, et la choisit a la souris
  [DllImport("user32", CharSet=CharSet.Unicode)] static extern IntPtr FindWindowExW(IntPtr p, IntPtr a, string c, string t);
  [DllImport("user32")] static extern int GetMenuItemCount(IntPtr m);
  [DllImport("user32")] static extern uint GetMenuState(IntPtr m, uint i, uint f);
  [DllImport("user32", CharSet=CharSet.Unicode)] static extern int GetMenuStringW(IntPtr m, uint i, StringBuilder b, int n, uint f);
  [DllImport("user32")] static extern bool GetMenuItemRect(IntPtr h, IntPtr m, uint i, int[] r);
  public static string Menu(string entree) { for (int q = 0; q < 20; q++) { for (IntPtr h = IntPtr.Zero; (h = FindWindowExW(IntPtr.Zero, h, "#32768", null)) != IntPtr.Zero; ) { if (!IsWindowVisible(h)) continue; IntPtr m = SendMessageW(h, 0x1E1, IntPtr.Zero, IntPtr.Zero);
      for (uint i = 0; i < (uint)Math.Max(0, GetMenuItemCount(m)); i++) { var b = new StringBuilder(200); GetMenuStringW(m, i, b, 200, 0x400); var s = b.ToString().Replace("&", ""); Vu += s + ", "; if (!s.StartsWith(entree)) continue;
        if ((GetMenuState(m, i, 0x400) & 3) != 0) return "grisee"; var r = new int[4]; if (!GetMenuItemRect(IntPtr.Zero, m, i, r)) return "sans place"; SetCursorPos((r[0] + r[2]) / 2, (r[1] + r[3]) / 2); System.Threading.Thread.Sleep(300); mouse_event(2, 0, 0, 0, IntPtr.Zero); mouse_event(4, 0, 0, 0, IntPtr.Zero); return "choisie"; } }
    System.Threading.Thread.Sleep(250); } return "absente"; }
  // Les boutons et les champs de l'assistant, que UI Automation montre sans leur role
  [DllImport("user32", CharSet=CharSet.Unicode, EntryPoint="SendMessageW")] static extern IntPtr Lit(IntPtr h, uint m, IntPtr w, StringBuilder l);
  [DllImport("user32", CharSet=CharSet.Unicode, EntryPoint="SendMessageW")] static extern IntPtr Pose(IntPtr h, uint m, IntPtr w, string l);
  [DllImport("user32")] static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32")] static extern bool IsWindowEnabled(IntPtr h);
  [DllImport("user32")] static extern int GetWindowLongW(IntPtr h, int i);
  static string Texte(IntPtr h) { var b = new StringBuilder(2000); Lit(h, 0xD, (IntPtr)2000, b); return b.ToString().Replace("&", ""); }
  static string Classe(IntPtr h) { var b = new StringBuilder(99); GetClassNameW(h, b, 99); return b.ToString(); }
  static List<IntPtr> Enfants(IntPtr w) { var l = new List<IntPtr>(); EnumChildWindows(w, (h, x) => { if (IsWindowVisible(h)) l.Add(h); return true; }, IntPtr.Zero); return l; }
  static List<IntPtr> Dialogues(int pid) { var l = new List<IntPtr>(); EnumWindows((h, x) => { int p; GetWindowThreadProcessId(h, out p); if (p == pid && IsWindowVisible(h) && Classe(h) == "#32770") l.Add(h); return true; }, IntPtr.Zero); return l; }
  public static IntPtr Dialogue(int pid, string titre, int secondes) { for (int i = 0; i < secondes * 4; i++) { foreach (var h in Dialogues(pid)) if (Texte(h).StartsWith(titre)) return h; System.Threading.Thread.Sleep(250); } return IntPtr.Zero; }
  public static string Textes(IntPtr w) { string s = Texte(w); foreach (var h in Enfants(w)) { var t = Texte(h).Trim(); if (t != "") s += " ; " + t; } return s; }
  public static string Clique(IntPtr w, string texte, int secondes) { string e = "absent"; for (int i = 0; i < secondes * 4; i++) { foreach (var h in Enfants(w)) if (Classe(h) == "Button" && Texte(h).StartsWith(texte)) { if (IsWindowEnabled(h)) { PostMessageW(h, 0xF5, IntPtr.Zero, IntPtr.Zero); return ""; } e = "gris"; } System.Threading.Thread.Sleep(250); } return e; }
  public static string Ecrit(IntPtr w, string valeur) { foreach (var h in Enfants(w)) if (Classe(h) == "Edit" && IsWindowEnabled(h) && (GetWindowLongW(h, -16) & 0x800) == 0) { var avant = Texte(h); Pose(h, 0xC, IntPtr.Zero, valeur); return avant; } return "pas de champ"; }
  // Les messages poses par-dessus : les rend, et les accepte
  public static string Messages(int pid, IntPtr sauf) { string s = ""; foreach (var h in Dialogues(pid)) if (h != sauf) { s += "MESSAGE : " + Textes(h) + " "; if (Clique(h, "Yes", 1) != "") Clique(h, "OK", 1); } return s; }
  // Les autres fenetres du bureau, console comprise, couvriraient la souris
  static void Degage(int pid) { EnumWindows((h, x) => { int p; GetWindowThreadProcessId(h, out p); var b = new StringBuilder(99); GetClassNameW(h, b, 99); var c = b.ToString(); if (p != pid && IsWindowVisible(h) && c != "Progman" && c != "WorkerW" && c != "Shell_TrayWnd") ShowWindow(h, 6); return true; }, IntPtr.Zero); }
  // Choisit la ligne qui contient ce texte et demande son menu. Rend le texte de la ligne, ou ''
  public static string Choisit(IntPtr fenetre, int pid, string texte) {
    var l = new List<IntPtr>(); EnumChildWindows(fenetre, (h, x) => { var b = new StringBuilder(99); GetClassNameW(h, b, 99); if (b.ToString() == "SysListView32") l.Add(h); return true; }, IntPtr.Zero);
    Vu = l.Count + " listes : "; IntPtr p = OpenProcess(0x38, false, pid), m = VirtualAllocEx(p, IntPtr.Zero, (IntPtr)8192, 0x3000, 4), k; string trouve = "";
    try { foreach (var h in l) { int n = (int)SendMessageW(h, 0x1004, IntPtr.Zero, IntPtr.Zero); Vu += n + " lignes ";
      for (int i = 0; i < n && trouve == ""; i++) { var s = "";
        for (int c = 0; c < 6; c++) { var q = new byte[88]; BitConverter.GetBytes(1).CopyTo(q, 0); BitConverter.GetBytes(i).CopyTo(q, 4); BitConverter.GetBytes(c).CopyTo(q, 8); BitConverter.GetBytes(m.ToInt64() + 1024).CopyTo(q, 24); BitConverter.GetBytes(500).CopyTo(q, 32);
          WriteProcessMemory(p, m, q, (IntPtr)88, out k); int g = (int)SendMessageW(h, 0x1073, (IntPtr)i, m); var t = new byte[1002]; ReadProcessMemory(p, new IntPtr(m.ToInt64() + 1024), t, (IntPtr)1000, out k); s += (c > 0 ? " | " : "") + Encoding.Unicode.GetString(t, 0, Math.Max(0, Math.Min(g, 499)) * 2); }
        Vu += "[" + s + "] "; if (!s.Contains(texte)) continue;
        trouve = s; var e = new byte[88]; BitConverter.GetBytes(0).CopyTo(e, 12); BitConverter.GetBytes(3).CopyTo(e, 16); WriteProcessMemory(p, m, e, (IntPtr)88, out k); SendMessageW(h, 0x102B, (IntPtr)(-1), m);
        BitConverter.GetBytes(3).CopyTo(e, 12); WriteProcessMemory(p, m, e, (IntPtr)88, out k); SendMessageW(h, 0x102B, (IntPtr)i, m); SendMessageW(h, 0x1013, (IntPtr)i, IntPtr.Zero);
        WriteProcessMemory(p, m, new byte[16], (IntPtr)16, out k); SendMessageW(h, 0x100E, (IntPtr)i, m); var z = new byte[16]; ReadProcessMemory(p, m, z, (IntPtr)16, out k);
        Degage(pid); ShowWindow(fenetre, 3); SetForegroundWindow(fenetre); System.Threading.Thread.Sleep(700);
        var ou = new[] { BitConverter.ToInt32(z, 0) + 20, (BitConverter.ToInt32(z, 4) + BitConverter.ToInt32(z, 12)) / 2 }; ClientToScreen(h, ou); SetCursorPos(ou[0], ou[1]); Vu += "souris en " + ou[0] + "," + ou[1] + " ";
        mouse_event(2, 0, 0, 0, IntPtr.Zero); mouse_event(4, 0, 0, 0, IntPtr.Zero); System.Threading.Thread.Sleep(1200); mouse_event(8, 0, 0, 0, IntPtr.Zero); mouse_event(16, 0, 0, 0, IntPtr.Zero); } } }
    finally { VirtualFreeEx(p, m, IntPtr.Zero, 0x8000); CloseHandle(p); }
    return trouve; }
}
'@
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
# L'ecran tel qu'il est, dans le journal : une petite image en base64
function Ecran($quoi) { try { Add-Type -AssemblyName System.Drawing; $z = [Windows.Forms.Screen]::PrimaryScreen.Bounds; $b = New-Object Drawing.Bitmap $z.Width, $z.Height; $d = [Drawing.Graphics]::FromImage($b); $d.CopyFromScreen($z.Location, [Drawing.Point]::Empty, $z.Size)
    $m = New-Object IO.MemoryStream; $q = New-Object Drawing.Imaging.EncoderParameters 1; $q.Param[0] = New-Object Drawing.Imaging.EncoderParameter ([Drawing.Imaging.Encoder]::Quality), 35L
    $b.Save($m, ([Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object MimeType -eq 'image/jpeg'), $q); $s = [Convert]::ToBase64String($m.ToArray()); [Console]::Out.WriteLine("ECRAN $quoi $($z.Width)x$($z.Height)"); for ($i = 0; $i -lt $s.Length; $i += 4000) { [Console]::Out.WriteLine('IMG ' + $s.Substring($i, [Math]::Min(4000, $s.Length - $i))) }; [Console]::Out.WriteLine('FIN ECRAN') } catch { Note "           ecran : $_" } }
# Ouvre le menu du volume et choisit une entree ; rend l'etat de cette entree : absente, grisee ou choisie
function FenetreMenu($lettre, $entree) {
    $v = Sous $fen "\($($lettre):\)" 'ListItem' 15; if (-not $v) { $v = Sous $fen "\($($lettre):\)" 'DataItem' 2 }
    if (-not $v) {
        $null = [Fen]::SetForegroundWindow($mmc.MainWindowHandle); for ($i = 0; $i -lt 30; $i++) { $script:ligne = [Lignes]::Choisit($mmc.MainWindowHandle, $mmc.Id, "($($lettre):)"); if ($ligne) { break }; Start-Sleep 1 }
        if (-not $ligne) { Note "           fenetre : $([Lignes]::Vu) ; $(Noms $fen) ; $(Noms $Auto::RootElement)"; return 'volume absent' }
    } else {
    $script:ligne = ($v.FindAll($Portee::Children, $tout) | ForEach-Object { $_.Current.Name }) -join ' | '
    $s = $null; if ($v.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$s)) { $s.Select() }
    $null = [Fen]::SetForegroundWindow($mmc.MainWindowHandle); try { $v.SetFocus() } catch { }; Start-Sleep 1; [Windows.Forms.SendKeys]::SendWait('+{F10}') }; Start-Sleep 1
    $k = [Lignes]::Menu($entree.TrimStart('^')); if ($k -eq 'choisie') { return $k }; if ($k -eq 'grisee') { Ecran $entree; [Windows.Forms.SendKeys]::SendWait('{ESC}{ESC}'); return $k }
    $m = Sous $Auto::RootElement $entree 'MenuItem' 3; if (-not $m) { Ecran $entree; Note "           menu : $([Lignes]::Vu) ; $(Noms $Auto::RootElement)"; [Windows.Forms.SendKeys]::SendWait('{ESC}'); return 'absente' }
    if (-not $m.Current.IsEnabled) { [Windows.Forms.SendKeys]::SendWait('{ESC}{ESC}'); return 'grisee' }
    Appuie $m; 'choisie'
}
# Suivant, suivant, terminer. Rend les textes de l'assistant et le message d'erreur s'il y en a un
function FenetreAssistant($titre) {
    $w = [Lignes]::Dialogue($mmc.Id, $titre, 20); if ($w -eq 0) { Ecran 'assistant'; return "pas d'assistant : $(Noms $Auto::RootElement)" }
    $dit = ''; foreach ($b in 'Next', 'Next', 'Finish') { $dit = [Lignes]::Textes($w); $e = [Lignes]::Clique($w, $b, 15); if ($e) { Ecran $b; $null = [Lignes]::Clique($w, 'Cancel', 2); return "bouton $b $e : $dit" }; Start-Sleep 2 }
    for ($i = 0; $i -lt 8; $i++) { $m = [Lignes]::Messages($mmc.Id, $w); if ($m) { $dit += " $m" }; Start-Sleep 1 }
    $dit
}
# Le dialogue de reduction : note la place proposee, demande $mo, puis valide. Un avertissement qui suit est rendu et accepte
function FenetreReduit($mo) {
    $w = [Lignes]::Dialogue($mmc.Id, 'Shrink', 90); if ($w -eq 0) { Ecran 'dialogue'; return "pas de dialogue : $(Noms $Auto::RootElement)" }
    $l = [Lignes]::Ecrit($w, "$mo"); Start-Sleep 1; Note "           dialogue, $l propose : $([Lignes]::Textes($w))"
    $e = [Lignes]::Clique($w, 'Shrink', 5); if ($e) { Ecran 'Shrink'; $null = [Lignes]::Clique($w, 'Cancel', 2); return "bouton $e" }
    Start-Sleep 2; $dit = ''; for ($i = 0; $i -lt 12; $i++) { $dit += [Lignes]::Messages($mmc.Id, $w); Start-Sleep 1 }
    $dit
}
