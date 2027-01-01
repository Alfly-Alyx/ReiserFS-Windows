# Essais de l'ecriture, lances par essai.ps1 -Ecriture (WritingSupport = 1). ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.IO; using System.IO.MemoryMappedFiles; using System.Collections.Generic; using System.Runtime.InteropServices; using System.Text;
public static class Miroir {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] public static extern bool CreateHardLinkW(string nouveau, string existant, IntPtr s);
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] public static extern bool MoveFileExW(string a, string b, uint f);
  static byte[] Octets(Random r, int n) { var b = new byte[n]; r.NextBytes(b); return b; }
  static void Tous(string[] racines, string quoi, Action<string> f) {
    foreach (var x in racines) try { f(x); } catch (Exception e) { throw new Exception(quoi + " sur " + x + " : " + e.Message + " (0x" + e.HResult.ToString("x") + ")"); }
  }
  // Les memes operations au hasard sur le volume et sur un dossier NTFS
  public static string Hasard(string volume, string temoin, int graine, int fois) {
    var R = new[] { volume, temoin }; var r = new Random(graine);
    var F = new List<string>(); var D = new List<string> { "" }; int numero = 0; var compte = new int[13];
    for (int i = 0; i < fois; i++) {
      int op = r.Next(13); string f = F.Count > 0 ? F[r.Next(F.Count)] : null, d = D[r.Next(D.Count)];
      string neuf = Path.Combine(d, (r.Next(4) == 0 ? "\u00e9t\u00e9 " : "f") + numero++ + new string('x', r.Next(40)));
      if (f == null && op != 1) op = 0;
      if (F.Count > 60 && op == 0) op = 7;
      compte[op]++;
      switch (op) {
      case 0: { var b = Octets(r, r.Next(3) == 0 ? r.Next(600000) : r.Next(9000)); Tous(R, "creer " + neuf, x => File.WriteAllBytes(x + neuf, b)); F.Add(neuf); break; }
      case 1: if (D.Count < 25) { Tous(R, "dossier " + neuf, x => Directory.CreateDirectory(x + neuf)); D.Add(neuf); } break;
      case 2: { var b = Octets(r, r.Next(70000)); long max = new FileInfo(temoin + f).Length + 20000; long o = (long)(r.NextDouble() * max);
        Tous(R, "ecrire " + f, x => { using (var s = new FileStream(x + f, FileMode.Open, FileAccess.ReadWrite, FileShare.Read, 1)) { s.Position = o; s.Write(b, 0, b.Length); s.Position = 0; s.ReadByte(); } }); break; }
      case 3: { var b = Octets(r, r.Next(5000)); Tous(R, "ajouter " + f, x => { using (var s = new FileStream(x + f, FileMode.Append)) s.Write(b, 0, b.Length); }); break; }
      case 4: { long n = (long)(r.NextDouble() * (new FileInfo(temoin + f).Length + 30000)); Tous(R, "taille " + f, x => { using (var s = new FileStream(x + f, FileMode.Open)) { s.ReadByte(); s.SetLength(n); } }); break; }
      case 5: { Tous(R, "renommer " + f, x => File.Move(x + f, x + neuf)); F.Remove(f); F.Add(neuf); break; }
      case 6: { string g = F[r.Next(F.Count)]; if (g == f) break; Tous(R, "remplacer " + g, x => { if (!MoveFileExW(x + f, x + g, 1)) throw new System.ComponentModel.Win32Exception(); }); F.Remove(f); break; }
      case 7: { Tous(R, "supprimer " + f, x => File.Delete(x + f)); F.Remove(f); break; }
      case 8: { Tous(R, "lien physique " + neuf, x => { if (!CreateHardLinkW(x + neuf, x + f, IntPtr.Zero)) throw new System.ComponentModel.Win32Exception(); }); F.Add(neuf); break; }
      case 9: { long n = new FileInfo(temoin + f).Length; if (n < 10) break; int o = r.Next((int)Math.Min(n - 1, 500000)); var b = Octets(r, (int)Math.Min(n - o, 9000));
        Tous(R, "projeter " + f, x => { using (var s = new FileStream(x + f, FileMode.Open)) using (var m = MemoryMappedFile.CreateFromFile(s, null, 0, MemoryMappedFileAccess.ReadWrite, null, HandleInheritability.None, true)) using (var v = m.CreateViewAccessor(0, n)) { v.WriteArray(o, b, 0, b.Length); } }); break; }
      case 10: { var b = Octets(r, r.Next(20000)); Tous(R, "recreer " + f, x => { using (var s = new FileStream(x + f, FileMode.Create)) s.Write(b, 0, b.Length); }); break; }
      case 11: { int n = 4096 * (1 + r.Next(8)); var b = Octets(r, n);      // sans cache
        Tous(R, "ecrire sans cache " + f, x => { using (var s = new FileStream(x + f, FileMode.OpenOrCreate, FileAccess.Write, FileShare.None, 8, FileOptions.WriteThrough)) { s.Position = 4096 * (n % 3); s.Write(b, 0, n); } }); break; }
      case 12: { if (D.Count < 3) break; string e = D[1 + r.Next(D.Count - 1)]; bool plein = Directory.GetFileSystemEntries(temoin + e).Length > 0;
        if (plein) { bool refuse = false; try { Directory.Delete(volume + e); } catch (IOException) { refuse = true; } if (!refuse) throw new Exception("dossier plein supprime : " + e); }
        else { Tous(R, "supprimer le dossier " + e, x => Directory.Delete(x + e)); D.Remove(e); } break; }
      }
      if (i % 25 == 24) { var c = Compare(volume, temoin); if (c != "") throw new Exception("operation " + i + " (" + op + " " + f + ") : " + c); }
    }
    return string.Join(" ", compte);
  }
  static void Liste(string racine, string d, SortedDictionary<string, long> l) {
    foreach (var e in new DirectoryInfo(racine + d).GetFileSystemInfos()) { string n = Path.Combine(d, e.Name); var f = e as FileInfo; l[n] = f != null ? f.Length : -1; if (f == null) Liste(racine, n, l); }
  }
  public static string Compare(string a, string b) {
    var A = new SortedDictionary<string, long>(StringComparer.Ordinal); var B = new SortedDictionary<string, long>(StringComparer.Ordinal);
    Liste(a, "", A); Liste(b, "", B);
    foreach (var k in A.Keys) if (!B.ContainsKey(k)) return "en trop : " + k;
    foreach (var k in B.Keys) { if (!A.ContainsKey(k)) return "manque : " + k; if (B[k] < 0) { if (A[k] >= 0) return "pas un dossier : " + k; continue; }
      var x = File.ReadAllBytes(a + k); var y = File.ReadAllBytes(b + k); if (x.Length != y.Length) return k + " : " + x.Length + " octets au lieu de " + y.Length;
      for (int i = 0; i < x.Length; i++) if (x[i] != y[i]) return k + " : octet " + i + " sur " + x.Length + " (" + x[i] + " au lieu de " + y[i] + ")"; }
    return "";
  }
  // Ecrit des fichiers jusqu'a ce que le disque parte ; rend le nombre de fichiers finis
  public static int Finis; static System.Threading.Thread fil;
  public static void Demarre(string d, bool force = false) { Finis = 0; fil = new System.Threading.Thread(() => { try { for (int i = 0; i < 100000; i++) { using (var f = File.Create(d + "a" + i)) { var x = Contenu(i); f.Write(x, 0, x.Length); if (force) f.Flush(true); } Finis = i + 1; if (i > 40) File.Delete(d + "a" + (i - 40)); } } catch { } }); fil.Start(); }
  public static bool Arrete() { return fil.Join(30000); }
  public static string Perdus(string d, int finis) { int absents = 0, faux = 0, debut = Math.Max(0, finis - 39); for (int i = debut; i < finis; i++) { try { if (Convert.ToBase64String(File.ReadAllBytes(d + "a" + i)) != Convert.ToBase64String(Contenu(i))) faux++; } catch { absents++; } } return absents + " absents et " + faux + " faux sur " + (finis - debut); }
  public static byte[] Contenu(int i) { return Octets(new Random(i), 100 + i * 977 % 60000); }
  public static string Relit(string d, int finis) { for (int i = Math.Max(0, finis - 39); i < finis; i++) { var x = File.ReadAllBytes(d + "a" + i); var y = Contenu(i); if (Convert.ToBase64String(x) != Convert.ToBase64String(y)) return "a" + i + " : " + x.Length + " octets, attendu " + y.Length; } return ""; }
}
'@

. "$here\etat.ps1"
$outils = "$t\outils"
& "$root\outils\windows\build.ps1" -Out $outils | Out-Null
[IO.File]::WriteAllBytes("$t\ecrit.img", (New-Object byte[] (160MB)))
$null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', "$t\ecrit.img")

function Fsck($d, $quoi) {      # l'image de la partition, disque detache
    python -I -c "import sys; f=open(sys.argv[1],'rb'); f.seek(1<<20); open(sys.argv[2],'wb').write(f.read(160<<20))" $d "$t\fsck.img"
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', "$t\fsck.img")
    $bon = $LASTEXITCODE -eq 0
    Verifie "reiserfsck : $quoi" $bon; if (-not $bon) { $o }
}
function Pareil($a, $b) { try { [Miroir]::Compare($a, $b) } catch { "$_" } }
function Rattache($d) { $null = Mount-DiskImage $d -StorageType VHD -Access ReadWrite; "$(Lettre $d):\" }
function Essaie($quoi, $code) { try { & $code; Verifie $quoi $true } catch { Verifie $quoi $false "$(if ($_.Exception.InnerException) { $_.Exception.InnerException.Message } else { $_ })" } }
function Refuse($quoi, $code) { $m = try { & $code | Out-Null; '' } catch { "$(if ($_.Exception.InnerException) { $_.Exception.InnerException.Message } else { $_ })" }; Verifie $quoi ($m -ne '') 'accepte'; Note "         $m" }

# Les etapes "abime", "autres", "chiffre" et "bitlocker" ne font que cela : tout ensemble depassent les 15 minutes de la machine
if ($env:ETAPE -notin 'abime', 'autres', 'chiffre', 'arrachage', 'bitlocker', 'plein', 'luks', 'vitesse', 'coupe', 'refus', 'taille', 'memoire') {

# Ce disque virtuel se dit interne : le traiter comme un disque USB, sauf la ou l'essai dit le contraire
$null = New-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters' SyncOnClose -PropertyType DWord -Value 1 -Force
$d = Attache "$t\ecrit.img" @('gpt')
$r = "$(Lettre $d):\"
Note "[ecriture] lettre $r"

Essaie 'creer un fichier et le relire' { [IO.File]::WriteAllText("${r}un.txt", 'bonjour'); if ([IO.File]::ReadAllText("${r}un.txt") -ne 'bonjour') { throw 'contenu' } }
Essaie 'creer un dossier' { $null = [IO.Directory]::CreateDirectory("${r}dossier\sous\dossier") }
Essaie 'changer la casse d''un nom' { [IO.File]::Move("${r}un.txt", "${r}UN.txt"); if ((Get-ChildItem $r -File).Name -cne 'UN.txt') { throw "$((Get-ChildItem $r).Name)" } }
Essaie 'date de modification' { $q = [datetime]'2011-02-03T04:05:06Z'; [IO.File]::SetLastWriteTime("${r}UN.txt", $q); if ([IO.File]::GetLastWriteTime("${r}UN.txt") -ne $q) { throw "$([IO.File]::GetLastWriteTime("${r}UN.txt"))" } }
Essaie 'lecture seule' { [IO.File]::SetAttributes("${r}UN.txt", 'ReadOnly'); if (-not ([IO.File]::GetAttributes("${r}UN.txt") -band 1)) { throw 'non posee' } }
Refuse 'un fichier en lecture seule refuse l''ecriture' { [IO.File]::WriteAllText("${r}UN.txt", 'x') }
Refuse 'un fichier en lecture seule refuse la suppression' { [IO.File]::Delete("${r}UN.txt") }
Essaie 'lecture seule retiree' { [IO.File]::SetAttributes("${r}UN.txt", 'Normal'); [IO.File]::AppendAllText("${r}UN.txt", ' x'); if ([IO.File]::ReadAllText("${r}UN.txt") -ne 'bonjour x') { throw 'contenu' } }
Refuse 'un nom interdit' { $o = [IO.File]::Create("${r}a:b") }
Refuse 'un dossier plein ne se supprime pas' { [IO.Directory]::Delete("${r}dossier") }
$f = [IO.File]::Open("${r}dossier\sous\ouvert", 'Create', 'ReadWrite', 'None')
Refuse 'renommer un dossier dont un fichier est ouvert' { [IO.Directory]::Move("${r}dossier", "${r}autre") }
Refuse 'supprimer un fichier ouvert' { [IO.File]::Delete("${r}dossier\sous\ouvert") }
$f.Close()
Essaie 'renommer un dossier' { [IO.Directory]::Move("${r}dossier", "${r}autre"); if (-not (Test-Path "${r}autre\sous\ouvert")) { throw 'contenu' } }
Refuse 'deplacer un dossier dans lui-meme' { [IO.Directory]::Move("${r}autre", "${r}autre\sous\dedans") }

Note '[ecriture] un dossier dans lui-meme, par MoveFileEx, comme NTFS'
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using System.Threading;
public static class Boucle {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool MoveFileExW(string a, string b, uint f);
  static int Bouge(string a, string b, uint f) { return MoveFileExW(a, b, f) ? 0 : Marshal.GetLastWin32Error(); }
  static bool La(string d) { try { return File.ReadAllText(d + "\\f") == "f" && File.ReadAllText(d + "\\b\\c\\g") == "g"; } catch { return false; } }
  // Chaque cas : le code rendu, puis si le dossier et ses fichiers sont toujours a leur place
  public static string Cas(string d) { string s = ""; var a = d + "a";
    foreach (var c in new[] { "\\a|direct", "\\b\\a|profond 1", "\\b\\c\\a|profond 2", "\\b\\B|autre nom", "|lui-meme", "\\|lui-meme, barre", "\\.\\x|point", "\\b\\..\\x|remonte" })
      foreach (uint f in new uint[] { 0, 1, 3, 8 }) { var q = c.Split('|'); int e = Bouge(a, a + q[0], f); s += q[1] + "/" + f + "=" + e + (La(a) ? "" : " PERDU") + "; "; }
    foreach (var l in new[] { "lien", "jonc" }) foreach (uint f in new uint[] { 0, 1 }) { int e = Bouge(a, d + l + "\\x", f); s += l + "/" + f + "=" + e + (La(a) ? "" : " PERDU") + "; "; e = Bouge(a, d + l + "\\c\\x", f); s += l + " profond/" + f + "=" + e + (La(a) ? "" : " PERDU") + "; "; }
    // Un nouveau nom fini par une barre : bon pour un dossier, pas pour un fichier ; deja pris ou non
    foreach (uint f in new uint[] { 0, 1, 3 }) { int e = Bouge(a, d + "neuf\\", f); s += "neuf, barre/" + f + "=" + e; if (e == 0) { s += La(d + "neuf") ? "" : " PERDU"; e = Bouge(d + "neuf", a + "\\", f); s += ", retour " + e; } s += (La(a) ? "" : " PERDU") + "; ";
      File.WriteAllText(d + "seul", "s"); Directory.CreateDirectory(d + "pris"); foreach (var v in new[] { "seul2\\", "pris\\", "pris" }) { e = Bouge(d + "seul", d + v, f); s += "fichier vers " + v + "/" + f + "=" + e + "; "; if (e == 0) break; } e = Bouge(a, d + "pris\\", f); s += "dossier vers pris, barre/" + f + "=" + e + (La(a) ? "" : " PERDU") + "; "; }
    return s; }
  // Deux deplacements a la fois, p dans q et q dans p : un seul peut reussir, et rien ne disparait
  public static string Course(string d, int fois) { int un = 0, aucun = 0;
    for (int i = 0; i < fois; i++) { string p = d + "p" + i, q = d + "q" + i; Directory.CreateDirectory(p + "\\s"); Directory.CreateDirectory(q + "\\s"); File.WriteAllText(p + "\\s\\f", "p"); File.WriteAllText(q + "\\s\\f", "q");
      int x = -1, y = -1; using (var b = new Barrier(2)) { var t = new Thread(() => { b.SignalAndWait(); x = Bouge(p, q + "\\s\\p", 0); }); t.Start(); b.SignalAndWait(); y = Bouge(q, p + "\\s\\q", 0); t.Join(); }
      if (x == 0 && y == 0) return "les deux ont reussi au tour " + i;
      try { if (File.ReadAllText((x == 0 ? q + "\\s\\p" : p) + "\\s\\f") != "p" || File.ReadAllText((y == 0 ? p + "\\s\\q" : q) + "\\s\\f") != "q") return "contenu faux au tour " + i; } catch (Exception e) { return "perdu au tour " + i + " (" + x + ", " + y + ") : " + e.Message; }
      if (x == 0 || y == 0) un++; else aucun++; }
    return "ok, " + un + " fois un deplacement, " + aucun + " fois aucun"; }
}
'@
$vu = @{}
foreach ($q in $r, "$env:SystemDrive\") {
    $b = "${q}boucle"; $null = New-Item -ItemType Directory -Force "$b\a\b\c"; [IO.File]::WriteAllText("$b\a\f", 'f'); [IO.File]::WriteAllText("$b\a\b\c\g", 'g')
    $null = Lance 'cmd.exe' @('/c', "mklink /D $b\lien $b\a\b && mklink /J $b\jonc $b\a\b"); $vu[$q] = [Boucle]::Cas("$b\"); $c = [Boucle]::Course("$b\", 300); Note "         $q : $($vu[$q])"
    Verifie "$q dossier dans lui-meme : rien de perdu" ($vu[$q] -notlike '*PERDU*'); Verifie "$q deux deplacements qui feraient une boucle" ($c -like 'ok,*') $c; Note "         $c"
}
Verifie 'dossier dans lui-meme : les memes reponses que NTFS' ($vu[$r] -eq $vu["$env:SystemDrive\"])

Note '[ecriture] un fichier en lecture seule, comme NTFS'
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Fige {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr z, uint c, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool MoveFileExW(string a, string b, uint f);
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool DeleteFileW(string a);
  static void Neuf(string f) { if (File.Exists(f)) File.SetAttributes(f, FileAttributes.Normal); File.WriteAllText(f, "garde"); File.SetAttributes(f, FileAttributes.ReadOnly); }
  static string Reste(string f) { try { return File.ReadAllText(f) == "garde" && (File.GetAttributes(f) & FileAttributes.ReadOnly) != 0 ? "" : " CHANGE"; } catch { return " PERDU"; } }
  static string Ouvre(string n, string f, uint acces, uint creation, uint drapeaux) { Neuf(f); int e = 0; using (var h = CreateFileW(f, acces, 7, IntPtr.Zero, creation, drapeaux, IntPtr.Zero)) if (h.IsInvalid) e = Marshal.GetLastWin32Error(); return n + "=" + e + Reste(f) + "; "; }
  public static string Cas(string d) { string f = d + "fige", s = "";
    s += Ouvre("lire", f, 0x80000000, 3, 0) + Ouvre("ecrire", f, 0x40000000, 3, 0) + Ouvre("ajouter", f, 4, 3, 0) + Ouvre("vider", f, 0x40000000, 5, 0) + Ouvre("recreer", f, 0x40000000, 2, 0) + Ouvre("recreer fige", f, 0x40000000, 2, 1);
    s += Ouvre("droit d'effacer", f, 0x10000, 3, 0) + Ouvre("effacer a la fermeture", f, 0x10000, 3, 0x04000000) + Ouvre("lire, effacer a la fermeture", f, 0x80010000, 3, 0x04000000);
    Neuf(f); s += "effacer=" + (DeleteFileW(f) ? 0 : Marshal.GetLastWin32Error()) + Reste(f) + "; ";
    foreach (uint m in new uint[] { 0, 1 }) { Neuf(f); File.WriteAllText(d + "autre", "autre"); s += "remplacer/" + m + "=" + (MoveFileExW(d + "autre", f, m) ? 0 : Marshal.GetLastWin32Error()) + Reste(f) + (File.Exists(d + "autre") ? "" : " SOURCE PARTIE") + "; "; }
    Neuf(f); s += "renommer=" + (MoveFileExW(f, d + "fige2", 0) ? 0 : Marshal.GetLastWin32Error()) + Reste(d + "fige2") + "; "; if (File.Exists(d + "fige2")) { File.SetAttributes(d + "fige2", FileAttributes.Normal); File.Delete(d + "fige2"); }
    return s; }
}
'@
foreach ($q in $r, "$env:SystemDrive\") { $null = New-Item -ItemType Directory -Force "${q}fige"; $vu[$q] = [Fige]::Cas("${q}fige\"); Note "         $q : $($vu[$q])"; Remove-Item -Recurse -Force "${q}fige" }
Verifie 'fichier en lecture seule : rien de change, rien de perdu' ($vu[$r] -notmatch 'CHANGE|PERDU|PARTIE') $vu[$r]
Verifie 'fichier en lecture seule : les memes reponses que NTFS' ($vu[$r] -eq $vu["$env:SystemDrive\"])

Note '[ecriture] deux noms du meme fichier'
$o = Lance 'cmd.exe' @('/c', "mklink /H ${r}second ${r}UN.txt")
Verifie 'un dossier plein de dossiers a un seul lien, comme sous NTFS' ([Vol]::Identite("${r}") -like '1 lie*') ([Vol]::Identite("${r}"))
Verifie 'mklink /H' ([Vol]::Identite("${r}second") -like '2 liens*') "$o $([Vol]::Identite("${r}second"))"
Essaie 'ce qui est ecrit par un nom se lit par l''autre' { [IO.File]::WriteAllText("${r}second", 'par le second'); if ([IO.File]::ReadAllText("${r}UN.txt") -ne 'par le second') { throw [IO.File]::ReadAllText("${r}UN.txt") } }
Essaie 'supprimer un nom garde l''autre' { [IO.File]::Delete("${r}UN.txt"); if ([IO.File]::ReadAllText("${r}second") -ne 'par le second') { throw 'contenu' } }

Note '[ecriture] raccourci, programme, surveillance'
Essaie 'raccourci .lnk cree et relu' { $s = New-Object -ComObject WScript.Shell; $k = $s.CreateShortcut("${r}vers.lnk"); $k.TargetPath = "${r}second"; $k.Save(); if ($s.CreateShortcut("${r}vers.lnk").TargetPath -ne "${r}second") { throw 'cible' } }
Essaie 'supprimer le raccourci garde la cible' { [IO.File]::Delete("${r}vers.lnk"); if (-not (Test-Path "${r}second")) { throw 'cible perdue' } }
Copy-Item "$env:SystemRoot\System32\whoami.exe" $r
$o = Lance "${r}whoami.exe" @(); Verifie 'un programme copie s''execute' ($LASTEXITCODE -eq 0) $o
Essaie 'puis se supprime' { Start-Sleep 1; [IO.File]::Delete("${r}whoami.exe") }
$w = New-Object IO.FileSystemWatcher $r; $w.IncludeSubdirectories = $true
$vu = foreach ($n in 'Created', 'Renamed', 'Deleted') { $null = Register-ObjectEvent $w $n -SourceIdentifier "w$n" }
$w.EnableRaisingEvents = $true
[IO.File]::WriteAllText("${r}autre\s1", 'x'); [IO.File]::Move("${r}autre\s1", "${r}autre\s2"); [IO.File]::Delete("${r}autre\s2"); Start-Sleep 2
$vu = @(foreach ($n in 'Created', 'Renamed', 'Deleted') { Get-Event -SourceIdentifier "w$n" -ErrorAction SilentlyContinue | ForEach-Object { "$n $($_.SourceEventArgs.Name)" } })
Verifie 'les programmes sont prevenus des changements' (($vu -join ', ') -eq 'Created autre\s1, Renamed autre\s2, Deleted autre\s2') ($vu -join ', ')
$w.Dispose()

Note '[ecriture] beaucoup de fichiers'
$null = New-Item -ItemType Directory "${r}plein"; 1..400 | ForEach-Object { [IO.File]::WriteAllText("${r}plein\fichier numero $_.txt", "$_") }
Verifie '400 fichiers listes' ([IO.Directory]::GetFiles("${r}plein").Count -eq 400) "$([IO.Directory]::GetFiles("${r}plein").Count)"
$o = Lance 'cmd.exe' @('/c', "del /q ${r}plein\*7.txt"); Verifie 'del avec un joker' ([IO.Directory]::GetFiles("${r}plein").Count -eq 360) "$([IO.Directory]::GetFiles("${r}plein").Count) $o"
$o = Lance 'cmd.exe' @('/c', "rd /s /q ${r}plein"); Verifie 'rd /s' (-not (Test-Path "${r}plein")) $o
$o = Lance 'robocopy.exe' @("$env:SystemRoot\System32\WindowsPowerShell\v1.0", "${r}ps", '/E', '/R:0', '/W:0', '/NP', '/NFL', '/NDL', '/XJ')
Verifie 'robocopy vers le volume' ($LASTEXITCODE -lt 8) $o
$c = Pareil "${r}ps\" "$env:SystemRoot\System32\WindowsPowerShell\v1.0\"; Verifie 'copie identique' ($c -eq '') $c

Note '[ecriture] liens crees par mklink'
$null = New-Item -ItemType Directory "${r}cible\bas", "${r}liens\bas"
[IO.File]::WriteAllText("${r}cible\f", 'la cible'); [IO.File]::WriteAllText("${r}cible\bas\g", 'plus bas')
function Lien($options, $nom, $cible, $dedans, $attendu, $type) {
    $o = Lance 'cmd.exe' @('/c', "mklink $options ${r}liens\$nom $cible")
    $lu = try { [IO.File]::ReadAllText("${r}liens\$nom$dedans") } catch { "$($_.Exception.InnerException.Message)" }
    $i = Get-Item -LiteralPath "${r}liens\$nom" -Force -ErrorAction SilentlyContinue
    Verifie "mklink $options $nom" ($lu -eq $attendu -and $i.LinkType -eq 'SymbolicLink' -and $i.PSIsContainer -eq ($type -eq 'dossier')) "$o ; lu : $lu ; $($i.LinkType) $($i.Attributes)"
    Note "         $nom -> $($i.Target)"
}
Lien '' 'relatif' '..\cible\f' '' 'la cible' 'fichier'
Lien '' 'absolu' "${r}cible\f" '' 'la cible' 'fichier'
Lien '' 'racine' '\cible\f' '' 'la cible' 'fichier'
Lien '/D' 'drelatif' '..\cible' '\f' 'la cible' 'dossier'
Lien '/D' 'dabsolu' "${r}cible" '\bas\g' 'plus bas' 'dossier'
Lien '/J' 'jonction' "${r}cible" '\f' 'la cible' 'dossier'
Lien '/J' 'bas\profonde' "${r}cible\bas" '\g' 'plus bas' 'dossier'
Lance 'cmd.exe' @('/c', "dir ${r}liens")
$o = Lance 'cmd.exe' @('/c', "mklink /J ${r}liens\ailleurs $env:SystemRoot"); Verifie 'une jonction vers un autre disque est refusee' ($LASTEXITCODE -ne 0) $o; Note "         $o"
if (Test-Path "${r}liens\ailleurs") { [IO.Directory]::Delete("${r}liens\ailleurs") }
$o = Lance 'cmd.exe' @('/c', "mklink ${r}liens\avant ..\cible\plus-tard")
[IO.File]::WriteAllText("${r}cible\plus-tard", 'venu apres'); Verifie 'un lien cree avant sa cible' ([IO.File]::ReadAllText("${r}liens\avant") -eq 'venu apres') $o
$o = Lance 'cmd.exe' @('/c', "mklink /D ${r}liens\davant ..\cible\dplus-tard")
$null = New-Item -ItemType Directory "${r}cible\dplus-tard"; Verifie 'un lien de dossier cree avant sa cible' ((Get-Item "${r}liens\davant").PSIsContainer) $o
Essaie 'ecrire a travers un lien' { [IO.File]::WriteAllText("${r}liens\relatif", 'par le lien'); if ([IO.File]::ReadAllText("${r}cible\f") -ne 'par le lien') { throw 'contenu' } }
Essaie 'creer un fichier a travers une jonction' { [IO.File]::WriteAllText("${r}liens\jonction\h", 'x'); if (-not (Test-Path "${r}cible\h")) { throw 'absent' } }
# Renommer, deplacer et lier vers un dossier atteint par un lien ; la meme chose sur NTFS
foreach ($ou in @("${r}passe", 'ReiserFS'), @("$env:SystemDrive\passe", 'NTFS')) {
    $b = $ou[0]; $null = New-Item -ItemType Directory "$b\vrai\bas", "$b\ici"
    $null = Lance 'cmd.exe' @('/c', "mklink /D $b\ici\rel ..\vrai && mklink /D $b\ici\abs $b\vrai && mklink /J $b\ici\jonc $b\vrai && mklink /D $b\ici\deux jonc")
    foreach ($l in 'rel', 'abs', 'jonc', 'deux') {
        foreach ($sous in '', 'bas\') {
            $faux = @(); $v = "$b\vrai\$sous"; $p = "$b\ici\$l\$sous"
            foreach ($cas in 'move', 'remplace', 'ren', 'sort', 'dossier', 'mklink') {
                [IO.File]::WriteAllText("$b\ici\a", "$l $sous$cas"); $c = "$l $sous$cas"
                switch ($cas) {
                    'move'     { $q = Lance 'cmd.exe' @('/c', "move $b\ici\a ${p}b"); $ou2 = "${v}b" }
                    'remplace' { $q = Lance 'cmd.exe' @('/c', "move /y $b\ici\a ${p}b"); $ou2 = "${v}b" }
                    'ren'      { $q = Lance 'cmd.exe' @('/c', "move /y $b\ici\a ${p}b && ren ${p}b c"); $ou2 = "${v}c" }
                    'sort'     { $q = Lance 'cmd.exe' @('/c', "move /y $b\ici\a ${p}d && move ${p}d $b\ici\e"); $ou2 = "$b\ici\e" }
                    'dossier'  { $null = New-Item -ItemType Directory "$b\ici\x"; [IO.File]::Move("$b\ici\a", "$b\ici\x\a"); $q = try { [IO.Directory]::Move("$b\ici\x", "${p}x") } catch { "$_" }; $ou2 = "${v}x\a" }
                    'mklink'   { $q = Lance 'cmd.exe' @('/c', "mklink /H ${p}h $b\ici\a"); $ou2 = "${v}h" }
                }
                $lu = try { [IO.File]::ReadAllText($ou2) } catch { 'absent' }
                if ($lu -cne $c -or ($cas -ne 'mklink' -and (Test-Path "$b\ici\a"))) { $faux += "$cas : $lu, $q" }
                Remove-Item "$b\ici\a", "$b\ici\e", "$b\ici\x", "${v}c", "${v}x", "${v}h" -Recurse -Force -ErrorAction SilentlyContinue
            }
            Verifie "$($ou[1]) : renommer, deplacer et lier par $l\$sous" ($faux.Count -eq 0) ($faux -join ' ; ')
        }
    }
    $null = Lance 'cmd.exe' @('/c', "rd /s /q $b"); Verifie "$($ou[1]) : dossier retire" (-not (Test-Path $b))
}
$avant = (Get-ChildItem "${r}cible" -Recurse).Count
$o = Lance 'cmd.exe' @('/c', "ren ${r}liens\relatif renomme && ren ${r}liens\jonction jrenommee"); Verifie 'renommer un lien et une jonction' ((Get-Item "${r}liens\renomme").LinkType -and [IO.File]::ReadAllText("${r}liens\jrenommee\f") -eq 'par le lien') $o
$o = Lance 'cmd.exe' @('/c', "del ${r}liens\renomme && rd ${r}liens\drelatif && rd ${r}liens\jrenommee")
Verifie 'supprimer des liens garde les cibles' (-not (Test-Path "${r}liens\drelatif") -and -not (Test-Path "${r}liens\jrenommee") -and (Get-ChildItem "${r}cible" -Recurse).Count -eq $avant) $o
# Supprimer puis refaire aussitot, sous le meme nom : rien de l'ancien ne doit rester en memoire
$faux = @(); $null = New-Item -ItemType Directory "${r}refaits"
foreach ($i in 1..60) {
    $n = "${r}refaits\l$($i % 3)"; $c = "..\cible-$('{0:d3}' -f $i)$('x' * ($i % 5 * 40))"
    try { [IO.File]::Delete($n) } catch { $faux += "effacer $i : $_" }
    $null = Lance 'cmd.exe' @('/c', "mklink $n $c"); $lu = "$((Get-Item -LiteralPath $n -Force -ErrorAction SilentlyContinue).Target)"
    if ($lu -notlike "*$($c.Substring(3))") { $faux += "$i : $lu au lieu de $c" }
}
Verifie 'lien supprime puis refait aussitot : sa nouvelle cible' ($faux.Count -eq 0) ($faux -join ' ; ')
$faux = @()
foreach ($i in 1..60) {
    $n = "${r}refaits\f"; [IO.File]::Delete($n); $x = "$i ".PadRight(@(20, 3000, 9000, 70000)[$i % 4], [char](65 + $i % 26))
    [IO.File]::WriteAllText($n, $x); if ([IO.File]::ReadAllText($n) -cne $x) { $faux += "$i" }
}
Verifie 'fichier supprime puis refait aussitot : son nouveau contenu' ($faux.Count -eq 0) "$faux"
Essaie 'un nom devient fichier, lien, dossier, puis lien' {
    $n = "${r}refaits\n"; [IO.File]::WriteAllText($n, 'fichier'); [IO.File]::Delete($n)
    $null = Lance 'cmd.exe' @('/c', "mklink $n ..\cible\f"); if ((Get-Item -LiteralPath $n -Force).LinkType -ne 'SymbolicLink') { throw 'pas un lien' }
    [IO.File]::Delete($n); $null = [IO.Directory]::CreateDirectory($n); $g = Get-Item -LiteralPath $n -Force; if ($g.LinkType -or -not $g.PSIsContainer) { throw "pas un dossier : $($g.LinkType) $($g.Attributes)" }
    [IO.Directory]::Delete($n); $null = Lance 'cmd.exe' @('/c', "mklink $n ..\cible\plus-tard"); if ("$((Get-Item -LiteralPath $n -Force).Target)" -notlike '*plus-tard') { throw 'ancienne cible' }
}
$null = Lance 'cmd.exe' @('/c', "rd /s /q ${r}refaits")
$o = Lance 'cmd.exe' @('/c', "rd /s /q ${r}liens")
Verifie 'rd /s sur un dossier plein de liens garde les cibles' (-not (Test-Path "${r}liens") -and (Get-ChildItem "${r}cible" -Recurse).Count -eq $avant) $o
$null = New-Item -ItemType Directory "${r}restent"; $o = Lance 'cmd.exe' @('/c', "mklink /J ${r}restent\j ${r}cible && mklink ${r}restent\s ..\cible\f")
$o = python -I "$here\liens.py" ecrit "${r}longs" 2>&1 | Out-String; Verifie 'liens vers des chemins de 1 a 3976 octets' ($LASTEXITCODE -eq 0) $o; Note $o

Note '[ecriture] operations au hasard, comparees a NTFS'
foreach ($g in 1, 2, 3) {
    $m = "$t\miroir$g\"; $null = New-Item -ItemType Directory -Force $m, "${r}hasard$g"
    Essaie "600 operations, tirage $g" { Note "         par sorte : $([Miroir]::Hasard("${r}hasard$g\", $m, $g, 600))" }
}
$o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $r.Substring(0, 2)); Verifie 'verification du volume monte, puis ecriture' ($LASTEXITCODE -eq 0) $o
Essaie 'le volume accepte encore les ecritures' { [IO.File]::WriteAllText("${r}apres", 'x') }
Detache $d
Fsck $d 'apres les operations'
$r = Rattache $d
foreach ($g in 1, 2, 3) { $c = Pareil "${r}hasard$g\" "$t\miroir$g\"; Verifie "tirage $g relu apres remontage" ($c -eq '') $c }

Note '[ecriture] fichiers changes pendant leur defragmentation'
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Collections.Generic;
public static class Bouge {
  // De grands fichiers ecrits a tour de role, donc en morceaux, puis raccourcis, recrits, rallonges ou supprimes ; compares a la memoire
  public static string Tourne(string d, int graine, int secondes) { var r = new Random(graine); var M = new byte[6][]; var compte = new int[6]; int faux = 0, tours = 0; string premier = ""; Directory.CreateDirectory(d);
    var fin = DateTime.Now.AddSeconds(secondes);
    while (DateTime.Now < fin) { tours++;
      var S = new FileStream[6]; for (int k = 0; k < 6; k++) { S[k] = new FileStream(d + "b" + k, FileMode.Create); M[k] = new byte[2500000 + r.Next(3000000)]; r.NextBytes(M[k]); }
      for (int p = 0; p < 5500000; p += 8192) for (int k = 0; k < 6; k++) if (p < M[k].Length) { S[k].Write(M[k], p, Math.Min(8192, M[k].Length - p)); if (p % 65536 == 0) S[k].Flush(true); }
      foreach (var q in S) q.Close();
      for (int i = 0; i < 60; i++) { int k = r.Next(6), op = r.Next(6); string f = d + "b" + k; compte[op]++;
        if (op == 0 || op == 1) { int t = r.Next(M[k].Length + 1); using (var q = new FileStream(f, FileMode.Open)) { q.SetLength(t); Array.Resize(ref M[k], t); if (op == 1) { var b = new byte[r.Next(900000)]; r.NextBytes(b); q.Position = t; q.Write(b, 0, b.Length); Array.Resize(ref M[k], t + b.Length); Array.Copy(b, 0, M[k], t, b.Length); } } }
        else if (op == 2) { var b = new byte[Math.Min(M[k].Length, r.Next(700000))]; r.NextBytes(b); int o = r.Next(M[k].Length - b.Length + 1); using (var q = new FileStream(f, FileMode.Open)) { q.Position = o; q.Write(b, 0, b.Length); } Array.Copy(b, 0, M[k], o, b.Length); }
        else if (op == 3) { M[k] = new byte[r.Next(3000000)]; r.NextBytes(M[k]); File.WriteAllBytes(f, M[k]); }
        else if (op == 4) { var b = new byte[r.Next(500000)]; r.NextBytes(b); int t = M[k].Length; using (var q = new FileStream(f, FileMode.Append)) q.Write(b, 0, b.Length); Array.Resize(ref M[k], t + b.Length); Array.Copy(b, 0, M[k], t, b.Length); }
        else { File.Delete(f); if (r.Next(2) == 0) System.Threading.Thread.Sleep(15); M[k] = new byte[r.Next(2000000)]; r.NextBytes(M[k]); File.WriteAllBytes(f, M[k]); }
        if (r.Next(3) == 0) System.Threading.Thread.Sleep(r.Next(25)); }
      for (int k = 0; k < 6; k++) if (!Pareil(File.ReadAllBytes(d + "b" + k), M[k])) { faux++; if (premier == "") premier = "tour " + tours + ", b" + k; } }
    Attendu = M; return faux == 0 ? "" : faux + " faux : " + premier + "|" + tours; }
  public static byte[][] Attendu; public static bool Pareil(byte[] a, byte[] b) { if (a.Length != b.Length) return false; for (int i = 0; i < a.Length; i++) if (a[i] != b[i]) return false; return true; }
  public static int Relit(string d) { int faux = 0; for (int k = 0; k < 6; k++) if (!Pareil(File.ReadAllBytes(d + "b" + k), Attendu[k])) faux++; return faux; }
}
'@
$x = $r.Substring(0, 2); $avant = [Etat]::Volume($x); $k = Start-Process cmd.exe "/c for /L %i in (1,1,100000) do @$outils\rfsdopt.exe $x /D /ANYDISK >> $t\bouge.txt" -PassThru -WindowStyle Hidden
$c = [Bouge]::Tourne("${r}bouge\", 3, 40); $vivant = -not $k.HasExited; taskkill.exe /f /t /pid $k.Id | Out-Null; Start-Sleep 1
$q = Get-Content "$t\bouge.txt"; $mo = 0; $q | ForEach-Object { if ($_ -match '^(\d+) M[Bo] ') { $mo += [int]$Matches[1] } }
Note "         $(@($q -match 'files,|fichiers,').Count) defragmentations, $mo Mo deplaces ; $(($q -match 'ailure|chec|amag') -join ' ; ')"
Verifie 'defragmentation : tous les fichiers changes sont justes' ($c -eq '' -and $vivant -and $mo -gt 50) "$c, $vivant, $mo Mo"; Verifie 'defragmentation : aucune erreur' (-not ($q -match 'ailure|chec|amag')) "$($q -match 'ailure|chec|amag' | Select-Object -First 3)"
$e = [Etat]::Volume($x); Verifie 'defragmentation : volume pas signale abime' ($e -eq $avant) "$avant $e"
Detache $d; Fsck $d 'fichiers changes pendant leur defragmentation'; $r = Rattache $d; $c = [Bouge]::Relit("${r}bouge\"); Verifie 'defragmentation : relus apres remontage' ($c -eq 0) $c
Remove-Item "${r}bouge" -Recurse -Force

Note '[ecriture] optimisation'
$x = $r.Substring(0, 2); $opt = "$outils\rfsdopt.exe"
$null = New-Item -ItemType Directory "${r}morceaux"
$h = [Diagnostics.Stopwatch]::StartNew(); 1..1000 | ForEach-Object { [IO.File]::WriteAllText("${r}morceaux\petit$_", "$_") }; Note "         1000 petits fichiers : $($h.ElapsedMilliseconds) ms"
$z = New-Object byte[] 9000; $al = New-Object Random 5
foreach ($i in 1..120) { foreach ($k in 1..5) { $al.NextBytes($z); $s = New-Object IO.FileStream "${r}morceaux\grand$k", 'Append'; $s.Write($z, 0, 9000); $s.Close() } }
$avant = 1..5 | ForEach-Object { (Get-FileHash "${r}morceaux\grand$_").Hash }
$o = Lance $opt @($x, '/A'); Verifie 'rfsdopt /A' ($LASTEXITCODE -eq 0) $o; Note "         $o"
$o = Lance $opt @("$env:SystemDrive", '/O'); Verifie 'rfsdopt refuse un volume NTFS' ($LASTEXITCODE -eq 2) "$LASTEXITCODE $o"
$n = (Get-Partition -DriveLetter $r[0]).DiskNumber
$cree = $false; $mutex = New-Object Threading.Mutex $true, "Global\VolFormatOptimize-Disk$n", ([ref]$cree)
$o = Lance $opt @($x, '/D', '/ANYDISK'); Verifie 'rfsdopt attend son tour' ($cree -and $LASTEXITCODE -eq 3) "$LASTEXITCODE $o"
$mutex.ReleaseMutex(); $mutex.Dispose()
$o = Lance $opt @($x, '/O'); Verifie 'rfsdopt /O : fait, ou sans objet pour ce disque' ($LASTEXITCODE -in 0, 4) "$LASTEXITCODE $o"; Note "         code $LASTEXITCODE $o"
$o = Lance $opt @($x, '/D', '/ANYDISK'); Verifie 'rfsdopt /D' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"; Note "         $o"
$o = "$(Lance $opt @($x, '/A'))"; Verifie 'plus aucun fichier en morceaux' ($o -match ' 0 fragment') $o
$o = Lance $opt @($x, '/L'); Verifie 'rfsdopt /L : fait, ou pas de TRIM' ($LASTEXITCODE -in 0, 4) "$LASTEXITCODE $o"; Note "         code $LASTEXITCODE $o"
$apres = 1..5 | ForEach-Object { (Get-FileHash "${r}morceaux\grand$_").Hash }
Verifie 'contenu inchange' ("$avant" -eq "$apres")
$o = Lance 'schtasks.exe' @('/Create', '/F', '/TN', 'ReiserFS for Windows\Optimize', '/XML', "$root\outils\taches\optimisation.xml"); Verifie 'tache de maintenance creee' ($LASTEXITCODE -eq 0) $o
Get-ScheduledTask -TaskPath '\ReiserFS for Windows\' | ForEach-Object { Note "         $($_.TaskName) $($_.Settings.MaintenanceSettings.Period) $($_.Principal.UserId)" }
$o = Lance 'schtasks.exe' @('/Delete', '/F', '/TN', 'ReiserFS for Windows\Optimize')
Detache $d
Fsck $d 'apres l''optimisation'
$r = Rattache $d
$apres = 1..5 | ForEach-Object { (Get-FileHash "${r}morceaux\grand$_").Hash }
Verifie 'contenu inchange apres remontage' ("$avant" -eq "$apres")
$null = Lance 'cmd.exe' @('/c', "rd /s /q ${r}morceaux")

Note '[ecriture] TRIM sur un disque VHDX, qui l''accepte'
Detache $d
$vx = "$t\trim.vhdx"; $dp = "$t\dp.txt"
[IO.File]::WriteAllText($dp, "create vdisk file=$vx source=$d type=expandable`r`n")
$o = Lance 'diskpart.exe' @('/s', $dp); Verifie 'VHDX cree' (Test-Path $vx) $o
$null = Mount-DiskImage $vx -StorageType VHDX -Access ReadWrite
$rx = "$(Lettre $vx):"
$o = Lance $opt @($rx, '/L'); Verifie 'TRIM de l''espace libre' ($LASTEXITCODE -eq 0 -and $o -notmatch ' 0 MB') "$LASTEXITCODE $o"; Note "         code $LASTEXITCODE $o"
$o = Lance $opt @($rx, '/O'); Note "         /O : code $LASTEXITCODE $o"
$o = Lance $opt @('/AUTO'); Verifie 'rfsdopt /AUTO' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"; Note "         $o"
Essaie 'ecrire et supprimer avec TRIM' { 1..60 | ForEach-Object { [IO.File]::WriteAllBytes("$rx\t$_", (New-Object byte[] 50000)) }; 1..60 | ForEach-Object { if ($_ % 3) { [IO.File]::Delete("$rx\t$_") } } }
# Des TRIM en route pendant que d'autres fichiers reprennent les blocs, puis un verrouillage aussitot
$fond = Start-Process cmd.exe -ArgumentList '/c', "for /L %i in (1,1,40) do $opt $rx /L" -PassThru -WindowStyle Hidden
Essaie 'reprendre les blocs pendant les TRIM' {
    foreach ($tour in 1..12) {
        1..80 | ForEach-Object { $b = New-Object byte[] (3000 + 700 * $_); for ($i = 0; $i -lt $b.Length; $i += 512) { $b[$i] = ($_ + $tour) % 251 }; [IO.File]::WriteAllBytes("$rx\r$_", $b) }
        1..80 | ForEach-Object { if ($_ % 4) { [IO.File]::Delete("$rx\r$_") } }
    }
    foreach ($k in 4, 40, 80) { $b = [IO.File]::ReadAllBytes("$rx\r$k"); for ($i = 0; $i -lt $b.Length; $i += 512) { if ($b[$i] -ne ($k + 12) % 251) { throw "r$k change a l'octet $i" } } }
}
Verifie 'optimisation en meme temps : finie' ($fond.WaitForExit(120000)) "toujours en cours"
foreach ($tour in 1..5) {
    1..80 | ForEach-Object { [IO.File]::WriteAllBytes("$rx\r$_", (New-Object byte[] 30000)) }; 1..80 | ForEach-Object { [IO.File]::Delete("$rx\r$_") }
    $o = Lance 'fsutil.exe' @('volume', 'dismount', $rx); if ($LASTEXITCODE) { Verifie "demontage $tour juste apres des suppressions" $false "$LASTEXITCODE $o" }
}
Verifie 'cinq demontages juste apres des suppressions' (Test-Path "$rx\hasard1") ''
$c = Pareil "$rx\hasard1\" "$t\miroir1\"; Verifie 'contenu inchange apres TRIM' ($c -eq '') $c
Detache $vx
$null = Mount-DiskImage $vx -StorageType VHDX -Access ReadWrite; $rx = "$(Lettre $vx):"
$c = Pareil "$rx\hasard1\" "$t\miroir1\"; Verifie 'contenu inchange apres TRIM et remontage' ($c -eq '') $c
Detache $vx
[IO.File]::WriteAllText($dp, "create vdisk file=$t\retour.vhd source=$vx type=fixed`r`n"); $null = Lance 'diskpart.exe' @('/s', $dp)
Fsck "$t\retour.vhd" 'apres TRIM'
# Reference : la meme demande de NTFS sur les deux sortes de disques virtuels
foreach ($k in 'vhd', 'vhdx') {
    [IO.File]::WriteAllText($dp, "create vdisk file=$t\ntfs.$k maximum=64 type=$(if ($k -eq 'vhd') { 'fixed' } else { 'expandable' })`r`nattach vdisk`r`ncreate partition primary`r`nformat fs=ntfs quick`r`nassign letter=T`r`n")
    $null = Lance 'diskpart.exe' @('/s', $dp)
    Note "         NTFS sur ${k} : $(Lance 'defrag.exe' @('T:', '/L') | Select-String 'trim|error|not|0x' | Out-String)"
    Dismount-DiskImage "$t\ntfs.$k" | Out-Null
}

Note '[ecriture] validation toutes les secondes, comme sur un disque interne'
$cle = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters'
$null = New-ItemProperty $cle SyncOnClose -PropertyType DWord -Value 0 -Force
$r = Rattache $d
$null = New-Item -ItemType Directory "${r}rapide", "${r}hasard4"
$h = [Diagnostics.Stopwatch]::StartNew(); 1..1000 | ForEach-Object { [IO.File]::WriteAllText("${r}rapide\petit$_", "$_") }; Note "         1000 petits fichiers : $($h.ElapsedMilliseconds) ms"
$null = New-Item -ItemType Directory "$t\petits"; $h.Restart(); 1..1000 | ForEach-Object { [IO.File]::WriteAllText("$t\petits\petit$_", "$_") }; Note "         les memes sur le disque NTFS de la machine : $($h.ElapsedMilliseconds) ms"
$m = "$t\miroir4\"; $null = New-Item -ItemType Directory -Force $m
Essaie '600 operations, validees par groupes' { $null = [Miroir]::Hasard("${r}hasard4\", $m, 4, 600) }
$f = [IO.File]::Create("${r}vide"); $f.WriteByte(7); $f.Flush($true)      # Flush(true) : tout ce qui precede est sur le disque
Start-Sleep 20      # Windows ecrit les contenus un peu plus tard
Detache $d; try { $f.Dispose() } catch { }
Fsck $d 'validation par groupes'
$r = Rattache $d
$c = Pareil "${r}rapide\" "$t\petits\"; Verifie 'les 1000 fichiers sont la apres 20 secondes' ($c -eq '') $c
$c = Pareil "${r}hasard4\" $m; Verifie 'les operations groupees aussi' ($c -eq '') $c
foreach ($g in 5, 6) {
    $null = New-Item -ItemType Directory "${r}arrache$g"
    [Miroir]::Demarre("${r}arrache$g\"); Start-Sleep -Milliseconds (600 * $g)
    Detache $d; $null = [Miroir]::Arrete()
    Fsck $d "arrachage $g, validation par groupes"
    $r = Rattache $d
    Verifie "arrachage ${g} : le dossier se lit" ($null -ne [IO.Directory]::GetFiles("${r}arrache$g")) ; Note "         $([IO.Directory]::GetFiles("${r}arrache$g").Count) fichiers, $([Miroir]::Finis) crees"
    $c = Pareil "${r}hasard4\" $m; Verifie "arrachage ${g} : les autres sont intacts" ($c -eq '') $c
}
$null = Lance 'cmd.exe' @('/c', "rd /s /q ${r}rapide ${r}hasard4 ${r}arrache5 ${r}arrache6")
$null = New-ItemProperty $cle SyncOnClose -PropertyType DWord -Value 1 -Force
Detache $d
$r = Rattache $d

Note '[ecriture] disque plein'
$libre = (Get-PSDrive $r.Substring(0, 1)).Free
Refuse 'un fichier trop grand' { [IO.File]::WriteAllBytes("${r}trop", (New-Object byte[] 170MB)) }
Remove-Item "${r}trop" -ErrorAction SilentlyContinue
Verifie 'la place est rendue' ([math]::Abs((Get-PSDrive $r.Substring(0, 1)).Free - $libre) -lt 1MB) "$libre puis $((Get-PSDrive $r.Substring(0, 1)).Free)"

Note '[ecriture] arrachage pendant l''ecriture'
foreach ($g in 1..4) {
    $null = New-Item -ItemType Directory "${r}arrache$g"
    [Miroir]::Demarre("${r}arrache$g\"); Start-Sleep -Milliseconds (700 * $g)
    Detache $d
    Verifie "arrachage ${g} : le programme s'arrete" ([Miroir]::Arrete())
    $n = [Miroir]::Finis
    $r = Rattache $d
    $c = try { [Miroir]::Relit("${r}arrache$g\", $n) } catch { "$_" }
    Verifie "arrachage ${g} : les $n fichiers finis sont intacts" ($n -gt 0 -and $c -eq '') $c
    $c = Pareil "${r}hasard1\" "$t\miroir1\"; Verifie "arrachage ${g} : les autres aussi" ($c -eq '') $c
    Verifie "arrachage ${g} : pas signale abime" (([Etat]::Volume($r.Substring(0, 2))) -eq '0')
    Essaie "arrachage ${g} : le volume s'ecrit encore" { [IO.File]::WriteAllText("${r}apres$g", 'x') }
    Detache $d
    Fsck $d "apres l'arrachage $g"
    $r = Rattache $d
}
$o = python -I "$here\liens.py" relit "${r}longs" 2>&1 | Out-String; Verifie 'les memes, apres plusieurs montages' ($LASTEXITCODE -eq 0) $o; Note $o
Verifie 'les liens crees sont toujours la' ([IO.File]::ReadAllText("${r}restent\j\f") -eq 'par le lien' -and [IO.File]::ReadAllText("${r}restent\s") -eq 'par le lien')
$o = Lance 'cmd.exe' @('/c', "rd /s /q ${r}hasard1 ${r}hasard2 ${r}hasard3 ${r}ps"); Verifie 'tout supprimer' (-not (Test-Path "${r}hasard3")) $o
Note '[ecriture] cliche instantane'
Lance 'vssadmin.exe' @('create', 'shadow', "/for=$r")      # Windows accepte-t-il un cliche ?
Detache $d
Fsck $d 'a la fin'
} else { $d = Attache "$t\ecrit.img" @('gpt'); Detache $d }

# Les vrais chkdsk et defrag de Windows, par les modules communs de VolFormat, dans sa branche main.
# uraw.dll et defrag.com ne vont que sur cette machine jetable : notre guide ne les pose jamais.
Note '[commun] chkdsk et defrag de Windows'
$vf = "$t\VolFormat"
$null = Lance 'git.exe' @('clone', '-q', 'https://github.com/Alfly-Alyx/VolFormat', $vf)
$null = Lance 'git.exe' @('-C', $vf, 'checkout', '-q', '7c03c43478abc1ea729e34a908db3e7eeb9b7621')
$ms = (& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath) + '\MSBuild\Current\Bin\amd64\MSBuild.exe'
foreach ($projet in 'chkdsk\uraw.vcxproj', 'defrag\defrag.vcxproj') { $o = Lance $ms @("$vf\$projet", '/nologo', '/v:m', '/p:Configuration=Release', '/p:Platform=x64'); if ($LASTEXITCODE) { Note $o } }
$sys32 = "$env:SystemRoot\System32"
Copy-Item "$vf\build\Release\x64\uraw.dll", "$vf\build\Release\x64\defrag.com" $sys32 -Force
Copy-Item "$outils\urfsd.dll" $sys32 -Force
$null = New-Item HKLM:\SOFTWARE\rfsd -Force; Set-ItemProperty HKLM:\SOFTWARE\rfsd Dossier $outils
$prog = "$env:ProgramFiles\rfsd"; $null = New-Item -ItemType Directory -Force $prog; Copy-Item "$outils\rfsdopt.exe" $prog
# Les commandes exactes du guide d'installation, pour VolFormat
$system = $sys32; $tools = $prog; $cle = 'HKLM:\SOFTWARE\VolFormat\Checkers\ReiserFS'
$guide = @([regex]::Matches([IO.File]::ReadAllText("$root\outils\INSTALLATION.md").Replace("`r", ''), '(?s)```powershell\n(.*?)\n```') | ForEach-Object { $_.Groups[1].Value } | Where-Object { $_ -like '*Checkers*OptimizeProgram*' })
. ([scriptblock]::Create($guide[0]))
$k = Get-Item $cle; Verifie 'inscription lue dans le guide' ($guide.Count -eq 1 -and @($k.GetValueNames() -like 'Optimize*').Count -eq 5 -and $k.GetValue('Signatures') -like '65588:*') $guide.Count

if ($env:ETAPE -notin 'chiffre', 'arrachage', 'bitlocker', 'plein', 'luks', 'vitesse', 'coupe', 'refus', 'taille', 'memoire') {
$r = Rattache $d; $x = $r.Substring(0, 2)
$o = Lance 'chkdsk.exe' @($x); Verifie 'chkdsk' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
$o = Lance 'chkdsk.exe' @($x, '/F', '/X'); Verifie 'chkdsk /F /X : volume sain' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
foreach ($a in @(@('/A'), @('/O'), @())) { $o = Lance "$sys32\defrag.com" (@($x) + $a); Verifie "defrag $a" ($LASTEXITCODE -eq 0 -and $o -notmatch '0x89') "$LASTEXITCODE $o"; Note "         $o" }
$o = Lance "$sys32\defrag.com" @($env:SystemDrive, '/A'); Verifie 'defrag d''un volume NTFS : celui de Windows' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
Detache $d
Fsck $d 'apres chkdsk et defrag'

# Un nombre de blocs libres faux, dans le superbloc : chkdsk le signale, /F le corrige
$f = [IO.File]::Open($d, 'Open', 'ReadWrite'); $f.Position = 1MB + 65536 + 4; $b = $f.ReadByte(); $f.Position = 1MB + 65536 + 4; $f.WriteByte($b -bxor 1); $f.Dispose()
$r = Rattache $d; $x = $r.Substring(0, 2)
$o = Lance 'chkdsk.exe' @($x); Verifie 'chkdsk signale l''erreur' ($LASTEXITCODE -eq 3 -and $o -notmatch 'could not be loaded') "$LASTEXITCODE $o"
$o = Lance 'chkdsk.exe' @($x, '/F', '/X'); Verifie 'chkdsk /F /X la corrige' ($LASTEXITCODE -eq 1) "$LASTEXITCODE $o"
Detache $d
Fsck $d 'corrige par chkdsk'
}

$comptees = $script:reussis + $script:echecs
if ($env:ETAPE -eq 'ecriture') { . "$here\partage.ps1"; . "$here\fin.ps1" }
if ($env:ETAPE -eq 'abime') { . "$here\abime.ps1"; . "$here\manque.ps1" }
if ($env:ETAPE -eq 'autres') { . "$here\autres.ps1" }
if ($env:ETAPE -eq 'arrachage') { . "$here\lecture.ps1" }
if ($env:ETAPE -in 'chiffre', 'arrachage') { . "$here\chiffre.ps1" }
if ($env:ETAPE -in 'bitlocker', 'plein') { . "$here\bitlocker.ps1" }
if ($env:ETAPE -eq 'luks') { . "$here\luks.ps1" }
if ($env:ETAPE -eq 'vitesse') { . "$here\photo.ps1" }      # ETUDE : a la place de vitesse.ps1
if ($env:ETAPE -eq 'coupe') { . "$here\coupe.ps1" }
if ($env:ETAPE -eq 'refus') { . "$here\refus.ps1" }
if ($env:ETAPE -eq 'taille') { . "$here\taille.ps1" }
if ($env:ETAPE -eq 'memoire') { . "$here\memoire.ps1" }
if ($env:ETAPE -eq 'autres') { . "$here\demonte.ps1" }
if ($env:ETAPE -and $env:ETAPE -ne 'ecriture') { Verifie "l'etape $env:ETAPE a eu lieu" ($script:reussis + $script:echecs -gt $comptees) }
