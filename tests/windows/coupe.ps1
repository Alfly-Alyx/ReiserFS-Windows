# Le disque part pendant l'ecriture, avec les deux reglages : "interne" (les contenus attendent dans le cache de Windows)
# et "USB" (tout est sur le disque quand l'operation finit). Lance par ecriture.ps1. ASCII seulement.
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Collections.Generic; using System.Runtime.InteropServices; using System.Threading; using Microsoft.Win32.SafeHandles;
public static class Coupe {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool MoveFileExW(string a, string b, uint f);
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool WriteFile(SafeFileHandle h, IntPtr b, int n, out int lu, IntPtr o);
  [DllImport("kernel32", SetLastError=true)] static extern bool ReadFile(SafeFileHandle h, IntPtr b, int n, out int lu, IntPtr o);
  [DllImport("kernel32", SetLastError=true)] static extern bool FlushFileBuffers(SafeFileHandle h);
  [DllImport("kernel32")] static extern IntPtr VirtualAlloc(IntPtr a, IntPtr n, uint t, uint p);
  static IntPtr tampon = VirtualAlloc(IntPtr.Zero, (IntPtr)(1 << 20), 0x3000, 4);
  const byte Vieux = 0xA5;
  public static int Finis; public static string Erreur; static bool tout; static Thread fil;
  static HashSet<int> surs = new HashSet<int>(); static HashSet<int> partis = new HashSet<int>(); static List<int> documents = new List<int>();
  // Ni zero ni l'ancien contenu : chaque octet relu dit d'ou il vient
  static byte[] Contenu(int i, int multiple = 1) { var r = new Random(i + 77); var b = new byte[(200 + (int)((long)i * 7919 % 150000) + multiple - 1) / multiple * multiple]; r.NextBytes(b); for (int k = 0; k < b.Length; k++) { if (b[k] == 0) b[k] = 1; if (b[k] == Vieux) b[k] = 0xA6; } return b; }
  static byte[] Attendu(int i) { return Contenu(i, i % 7 == 4 ? 4096 : 1); }
  public static void Vide(string volume) { using (var h = CreateFileW(volume, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) if (h.IsInvalid || !FlushFileBuffers(h)) throw new System.ComponentModel.Win32Exception(); }
  // Les blocs libres gardent un ancien contenu reconnaissable
  public static long Salit(string r, string volume) { var b = new byte[1 << 20]; for (int k = 0; k < b.Length; k++) b[k] = Vieux; long n = 0;
    using (var f = new FileStream(r + "sale", FileMode.Create, FileAccess.Write, FileShare.None, 1)) { try { for (; ; n++) f.Write(b, 0, b.Length); } catch (IOException) { } f.Flush(true); } File.Delete(r + "sale"); Vide(volume); return n; }
  static void Morceaux(Stream f, byte[] b, Random r) { for (int k = 0; k < b.Length; ) { int n = Math.Min(b.Length - k, 1 + r.Next(20000)); f.Write(b, k, n); k += n; } }
  static void Un(string d, int i) {
    var b = Attendu(i); var r = new Random(i); string nom = d + "a" + i; bool sur = tout;
    switch (i % 7) {
    case 0: using (var f = new FileStream(nom, FileMode.Create, FileAccess.Write, FileShare.Read, 1)) Morceaux(f, b, r); break;
    case 1: using (var f = new FileStream(nom, FileMode.Create, FileAccess.Write, FileShare.Read, 1)) { f.SetLength(b.Length); Morceaux(f, b, r); } break;
    case 2: using (var f = new FileStream(nom, FileMode.Create, FileAccess.Write, FileShare.Read, 1)) { Morceaux(f, b, r); f.Flush(true); lock (surs) surs.Add(i); } break;
    case 3: using (var f = new FileStream(nom, FileMode.Create, FileAccess.Write, FileShare.Read, 1, FileOptions.WriteThrough)) { Morceaux(f, b, r); lock (surs) surs.Add(i); } break;
    case 4: using (var h = CreateFileW(nom, 0x40000000, 1, IntPtr.Zero, 2, 0x20000000, IntPtr.Zero)) { if (h.IsInvalid) throw new IOException("ouvrir"); int n; Marshal.Copy(b, 0, tampon, b.Length); if (!WriteFile(h, tampon, b.Length, out n, IntPtr.Zero) || !FlushFileBuffers(h)) throw new IOException("sans cache"); lock (surs) surs.Add(i); } break;
    case 5: // Comme un programme qui enregistre : un nouveau fichier prend la place de l'ancien
      using (var f = new FileStream(d + "nouveau", FileMode.Create, FileAccess.Write, FileShare.Read, 1)) Morceaux(f, b, r);
      lock (surs) documents.Add(i); if (!MoveFileExW(d + "nouveau", d + "document", 1)) throw new IOException("remplacer"); return;
    case 6: // Un nom cree, un autre change, un troisieme supprime
      File.WriteAllBytes(d + "t" + i, b); File.WriteAllBytes(d + "s" + i, b); File.Move(d + "t" + i, nom); File.Delete(d + "s" + i); if (tout) lock (surs) partis.Add(i); break;
    }
    if (sur) lock (surs) surs.Add(i);
  }
  // Un fichier plein de 5A est raccourci, puis rallonge plus loin qu'avant, par sa taille ou par des 3C : rien de ce qui etait
  // apres la coupe ne doit revenir. Sa taille dit ou il en etait.
  static void Bornes(int i, out int plein, out int court, out int grand) { var r = new Random(i + 5); plein = 3000 + r.Next(200000); court = r.Next(3) == 0 ? r.Next(plein / 4096 + 1) * 4096 : r.Next(plein); grand = plein + 1 + r.Next(100000); }
  public static int Coupes; static Thread fil2;
  static void Raccourcit(string d) { for (int i = 0; i < 1000000; i++) { int p, c, g; Bornes(i, out p, out c, out g); var v = new byte[p]; var n = new byte[g - c]; for (int k = 0; k < p; k++) v[k] = 0x5A; for (int k = 0; k < n.Length; k++) n[k] = 0x3C;
      using (var f = new FileStream(d + "r" + i, FileMode.Create, FileAccess.Write, FileShare.Read, 1)) { f.Write(v, 0, p); if (i % 4 != 0) f.Flush(true); f.SetLength(c); if (i % 2 == 0) { f.SetLength(g); if (i % 3 == 0) { f.Position = c + n.Length / 2; f.Write(n, 0, n.Length / 3); } } else { f.Position = c; f.Write(n, 0, n.Length); } }
      Coupes = i + 1; if (i >= 200) File.Delete(d + "r" + (i - 200)); } }
  static string Retrouve(string d, out string compte) { int avant = 0, courts = 0, longs = 0; compte = ""; foreach (var nom in Directory.GetFiles(d, "r*")) { int i = int.Parse(Path.GetFileName(nom).Substring(1)), p, c, g; Bornes(i, out p, out c, out g); var x = File.ReadAllBytes(nom);
      if (x.Length > g) return nom + " trop long"; bool apres = x.Length > p || x.Length < p && i % 4 != 0; if (x.Length == p) avant++; else if (x.Length <= c) courts++; else longs++;
      for (int k = 0; k < x.Length; k++) { byte o = x[k]; if (o == 0) continue; if (k < c ? o != 0x5A : o == 0x5A ? apres : o != 0x3C) return nom + " : octet " + k + " = " + o.ToString("x") + ", taille " + x.Length + ", plein " + p + ", coupe a " + c + ", rallonge a " + g; } }
    compte = " ; raccourcis puis rallonges : " + avant + " avant la coupe, " + courts + " courts, " + longs + " rallonges"; return ""; }
  public static void Demarre(string d, bool toutSur) { Coupes = 0; fil2 = new Thread(() => { try { Raccourcit(d); } catch (Exception e) { Erreur = e.Message; } }); tout = toutSur; Finis = 0; Erreur = ""; surs.Clear(); partis.Clear(); documents.Clear();
    fil = new Thread(() => { try { for (int i = 0; i < 1000000; i++) { Un(d, i); Finis = i + 1; if (i >= 700) lock (surs) { surs.Remove(i - 700); partis.Remove(i - 700); } if (i >= 700) File.Delete(d + "a" + (i - 700)); } } catch (Exception e) { Erreur = e.Message; } }); fil.Start(); fil2.Start(); }
  static HashSet<int> surs0, partis0; static int documents0;
  // Ce qui est deja promis maintenant : une image du disque prise ensuite doit le contenir
  public static void Fige() { lock (surs) { surs0 = new HashSet<int>(surs); partis0 = new HashSet<int>(partis); documents0 = documents.Count; } }
  public static bool Arrete() { return fil.Join(60000) && fil2.Join(60000); }
  static bool Egal(byte[] a, byte[] b) { if (a.Length != b.Length) return false; for (int k = 0; k < a.Length; k++) if (a[k] != b[k]) return false; return true; }
  // "" si tout ce qui devait etre sur le disque y est, et si rien d'ancien ne se voit
  public static string Relit(string d, bool image, out string compte) { var surs = image ? surs0 : Coupe.surs; var partis = image ? partis0 : Coupe.partis; int promis = image ? documents0 : documents.Count;
    int entiers = 0, courts = 0, zeros = 0, absents = 0; compte = "";
    for (int i = Math.Max(0, Finis - 700); i <= Finis; i++) { if (i % 7 == 5) continue; string nom = d + "a" + i; var y = Attendu(i); bool sur = surs.Contains(i);
      if (!File.Exists(nom)) { if (sur) return "a" + i + " manque"; absents++; continue; }
      var x = File.ReadAllBytes(nom); if (sur && !Egal(x, y)) return "a" + i + " (sorte " + i % 7 + ") devait etre entier : " + x.Length + " octets, attendu " + y.Length;
      if (x.Length > y.Length) return "a" + i + " est trop long"; int z = 0;
      for (int k = 0; k < x.Length; k++) { if (x[k] == Vieux) return "a" + i + " montre un ancien contenu, octet " + k; if (x[k] == 0) z++; else if (x[k] != y[k]) return "a" + i + " : octet " + k + " d'un autre fichier"; }
      if (z > 0) zeros++; else if (x.Length < y.Length) courts++; else entiers++; }
    foreach (int i in partis) if (File.Exists(d + "s" + i) || File.Exists(d + "t" + i)) return "l'ancien nom de " + i + " est revenu";
    if (File.Exists(d + "document")) { var x = File.ReadAllBytes(d + "document"); int v = documents.FindLastIndex(i => Egal(x, Attendu(i))); if (v < 0) return "le document enregistre n'est aucune de ses versions"; if (tout && v < promis - 2) return "le document est une vieille version"; compte = "document : version " + (v + 1) + " sur " + documents.Count + " ; "; }
    else if (promis > 300 || tout && promis > 1) return "le document manque";
    string aussi, faute = Retrouve(d, out aussi); compte += entiers + " entiers, " + courts + " plus courts, " + zeros + " finis par des zeros, " + absents + " absents" + aussi; return faute; }
  // Remplit le disque par le cache ; rend ce que le programme croit avoir ecrit
  public static long Plein(string n) { long t = 0; var b = Contenu(5); try { using (var f = new FileStream(n, FileMode.Create, FileAccess.Write, FileShare.None, 1)) for (; ; ) { f.Write(b, 0, b.Length); t += b.Length; } } catch (IOException e) { Erreur = e.Message; } return t; }
  public static string RelitPlein(string n, long t) { var b = Contenu(5); var x = new byte[b.Length]; using (var f = File.OpenRead(n)) { if (f.Length < t) return f.Length + " octets, attendu " + t; for (long p = 0; p < t; p += b.Length) { int k = 0, j; while (k < x.Length && (j = f.Read(x, k, x.Length - k)) > 0) k += j; if (!Egal(x, b)) return "different vers " + p; } } return ""; }
  // Lu sans le cache pendant qu'un autre programme le tient ouvert
  public static string SansCache(string n) { var b = Contenu(9, 4096); using (var f = new FileStream(n, FileMode.Create, FileAccess.Write, FileShare.ReadWrite, 1)) { f.Write(b, 0, b.Length); using (var h = CreateFileW(n, 0x80000000, 3, IntPtr.Zero, 3, 0x20000000, IntPtr.Zero)) { int lu; if (h.IsInvalid || !ReadFile(h, tampon, b.Length, out lu, IntPtr.Zero)) return "erreur " + Marshal.GetLastWin32Error(); var x = new byte[lu]; Marshal.Copy(tampon, x, 0, lu); return Egal(x, b) ? "" : lu + " octets differents"; } } }
  public static string Dossier(string d) { var date = new DateTime(2019, 5, 4, 3, 2, 0); using (var f = new FileStream(d + "date", FileMode.Create, FileAccess.Write, FileShare.ReadWrite, 1)) { f.Write(new byte[12345], 0, 12345); foreach (var e in new DirectoryInfo(d).GetFiles("date")) if (e.Length != 12345) return "taille dans le dossier : " + e.Length; } File.SetLastWriteTime(d + "date", date); foreach (var e in new DirectoryInfo(d).GetFiles("date")) if (e.LastWriteTime != date) return "date dans le dossier : " + e.LastWriteTime; return ""; }
  public static string Date(string d) { var e = new FileInfo(d + "date"); return e.Length == 12345 && e.LastWriteTime == new DateTime(2019, 5, 4, 3, 2, 0) ? "" : e.Length + " " + e.LastWriteTime; }
}
'@
$cle = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters'
# Detacher le disque laisse peut-etre a Windows le temps de vider sa memoire. Une copie instantanee du lecteur qui porte
# le fichier du disque donne ce qu'une coupure de courant aurait laisse, sans que rien ne soit prevenu.
function Photo { $c = Invoke-CimMethod -ClassName Win32_ShadowCopy -MethodName Create -Arguments @{ Volume = "$($d.Substring(0, 2))\"; Context = 'ClientAccessible' }
    if ($c.ReturnValue) { throw "copie instantanee : $($c.ReturnValue)" }; Get-CimInstance Win32_ShadowCopy | Where-Object ID -eq $c.ShadowID }
$d = Attache "$t\ecrit.img" @('gpt')
foreach ($mode in 'interne', 'USB') {
    $null = New-ItemProperty $cle SyncOnClose -PropertyType DWord -Value ([int]($mode -eq 'USB')) -Force
    Detache $d; $r = Rattache $d; $v = "\\.\$($r.Substring(0, 2))"
    Note "[coupe, $mode]"
    $m = "$t\temoin$mode\"; $null = New-Item -ItemType Directory -Force $m, "${r}hasard"
    Essaie "$mode : 800 operations comme sur NTFS" { $null = [Miroir]::Hasard("${r}hasard\", $m, 11, 800) }
    foreach ($essai in 'Dossier', 'SansCache') { $c = try { [Coupe]::$essai("$r$(if ($essai -eq 'SansCache') { 'sans' })") } catch { "$_" }; Verifie "$mode : $essai" ($c -eq '') $c }
    $n = [Coupe]::Plein("${r}plein"); Note "         disque plein apres $n octets : $([Coupe]::Erreur)"
    # Dossiers et fichiers crees quand il ne reste presque rien : ce qui est refuse ne laisse rien, ce qui est accepte reste
    $la = New-Object Collections.ArrayList; $non = 0; $traces = 0
    foreach ($i in 0..1499) { $q = "${r}sous$([Math]::Floor($i / 40))"; $k = "$q\un nom assez long pour que l'arbre doive se diviser $i"
        try { if ($i % 40 -eq 0) { $k = $q; $null = [IO.Directory]::CreateDirectory($q) } elseif ($i % 5 -eq 0) { $null = [IO.Directory]::CreateDirectory($k) } else { [IO.File]::WriteAllText($k, "contenu $i") }; $null = $la.Add(@($k, $i)) }
        catch { $non++; if ((Test-Path -LiteralPath $k) -and -not ((Test-Path -LiteralPath $k -PathType Leaf) -and (Get-Item -LiteralPath $k).Length -eq 0)) { $traces++ } } }
    Note "         disque plein : $($la.Count) dossiers et fichiers acceptes, $non refuses"; Verifie "$mode, disque plein : un refus ne laisse rien" ($non -gt 0 -and $traces -eq 0) "$non refus, $traces"
    $c = try { foreach ($a in 'Hidden', 'ReadOnly, Hidden', 'Normal') { foreach ($k in "${r}plein", "${r}sous0") { if (Test-Path -LiteralPath $k) { $null = attrib.exe $(if ($a -like '*Hidden*') { '+h' } else { '-h' }) $k; [IO.File]::SetAttributes($k, 'Normal'); $(if ([IO.Directory]::Exists($k)) { [IO.Directory]::SetLastWriteTime($k, [datetime]'2020-02-02') } else { [IO.File]::SetLastWriteTime($k, [datetime]'2020-02-02') }); [IO.File]::SetAttributes($k, $a) } } }; $null = [IO.Directory]::GetFileSystemEntries($r); [IO.File]::Delete($(if ($la.Count -gt 1) { $la[1][0] } else { "${r}rien" })); if ($la.Count -gt 1) { $la.RemoveAt(1) }; '' } catch { "$_" }
    Verifie "$mode, disque plein : attributs et dates, et le volume s'ecrit encore" ($c -eq '') $c
    [Coupe]::Vide($v); Detache $d; Fsck $d "$mode, disque plein"; $r = Rattache $d
    $k = @($la | Where-Object { $p = $_[0]; -not ((Test-Path -LiteralPath $p -PathType Container) -or $(try { [IO.File]::ReadAllText($p) -ceq "contenu $($_[1])" } catch { $false })) }).Count; Verifie "$mode, disque plein : tout ce qui a ete accepte se relit" ($k -eq 0) $k
    $c = [Coupe]::RelitPlein("${r}plein", $n); Verifie "$mode : tout ce que le disque plein a accepte est la" ($n -gt 50MB -and $c -eq '') $c
    $c = [Coupe]::Date($r); Verifie "$mode : la date choisie par le programme reste" ($c -eq '') $c
    [IO.File]::Delete("${r}plein"); [Coupe]::Vide($v)
    # 12 Mo acceptes par le cache et pas encore ecrits, puis des fichiers jusqu'au refus : ils ne doivent pas prendre leur place
    $libre = (New-Object IO.DriveInfo $r.Substring(0, 1)).AvailableFreeSpace; $z = New-Object byte[] ([Math]::Max(0, $libre - 26MB)); [IO.File]::WriteAllBytes("${r}bouche", $z); [Coupe]::Vide($v)
    $z = New-Object byte[] 12MB; (New-Object Random 5).NextBytes($z); $f = New-Object IO.FileStream "${r}attend", 'Create', 'Write', 'Read', 1; $non = ''; $la = 0
    try { $f.Write($z, 0, $z.Length); $null = New-Item -ItemType Directory "${r}petits"; for ($i = 0; $i -lt 20000; $i++) { [IO.File]::WriteAllText("${r}petits\nom assez long pour remplir l'arbre $i", "$i " * 200); $la++ } } catch { $non = "$($_.Exception.InnerException.Message)" }
    $c = try { $f.Flush($true); $f.Dispose(); '' } catch { "$_" }; Note "         $($z.Length) octets en cache, puis $la fichiers ; refus : '$non'"
    Verifie "$mode, cache puis volume rempli : ce qui a ete accepte s'ecrit" ($non -ne '' -and $c -eq '') "$non ; $c"
    [Coupe]::Vide($v); Detache $d; Fsck $d "$mode, cache puis volume rempli"; $r = Rattache $d
    $s = [Security.Cryptography.SHA1]::Create(); $c = [Convert]::ToBase64String($s.ComputeHash([IO.File]::ReadAllBytes("${r}attend"))) -eq [Convert]::ToBase64String($s.ComputeHash($z))
    $k = 0; for ($i = 0; $i -lt $la; $i++) { if ([IO.File]::ReadAllText("${r}petits\nom assez long pour remplir l'arbre $i") -ne ("$i " * 200)) { $k++ } }
    Verifie "$mode, cache puis volume rempli : tout se relit" ($c -and $k -eq 0) "$c, $k faux"
    Remove-Item "${r}petits" -Recurse -Force; [IO.File]::Delete("${r}attend"); [IO.File]::Delete("${r}bouche"); [Coupe]::Vide($v)
    $c = Pareil "${r}hasard\" $m; Verifie "$mode : les 800 operations apres remontage" ($c -eq '') $c
    Note "         $([Coupe]::Salit($r, $v)) Mio d'ancien contenu dans l'espace libre"
    $n = 0
    foreach ($ms in 700, 1600, 3000, 5000, 8000, 12000) {
        $n++; $null = New-Item -ItemType Directory "${r}c$n"; [Coupe]::Vide($v)
        [Coupe]::Demarre("${r}c$n\", $mode -eq 'USB'); Start-Sleep -Milliseconds $ms
        [Coupe]::Fige(); $photo = try { Photo } catch { "$_" }
        Verifie "$mode, courant coupe $n : image prise pendant l'ecriture" ($photo.DeviceObject -and [Coupe]::Erreur -eq '') "$photo $([Coupe]::Erreur)"
        Detache $d; Verifie "$mode, coupure $n : le programme s'arrete" ([Coupe]::Arrete())
        if ($photo.DeviceObject) {
            $null = Lance 'cmd.exe' @('/c', "copy /y /b $($photo.DeviceObject)$($d.Substring(2)) $t\photo.vhd"); Remove-CimInstance $photo
            Fsck "$t\photo.vhd" "$mode, courant coupe $n"
            $r = Rattache "$t\photo.vhd"; $k = ''
            $c = try { [Coupe]::Relit("${r}c$n\", $true, [ref]$k) } catch { "$_" }
            Verifie "$mode, courant coupe $n : contenu" ($c -eq '') $c; Note "         $k"
            $c = Pareil "${r}hasard\" $m; Verifie "$mode, courant coupe $n : les autres fichiers" ($c -eq '') $c
            Essaie "$mode, courant coupe $n : s'ecrit de nouveau" { [IO.File]::WriteAllText("${r}apres", 'x') }
            Detache "$t\photo.vhd"
        }
        Fsck $d "$mode, coupure $n"
        $r = Rattache $d; $k = ''
        $c = try { [Coupe]::Relit("${r}c$n\", $false, [ref]$k) } catch { "$_" }
        Verifie "$mode, coupure $n apres $ms ms, $([Coupe]::Finis) fichiers, $([Coupe]::Coupes) raccourcis" ($c -eq '' -and [Coupe]::Finis -gt 0 -and [Coupe]::Coupes -gt 0) $c; Note "         $k"
        $c = Pareil "${r}hasard\" $m; Verifie "$mode, coupure $n : les autres fichiers" ($c -eq '') $c
        $null = Lance 'cmd.exe' @('/c', "rd /s /q ${r}c$n")
    }
    $null = Lance 'cmd.exe' @('/c', "rd /s /q ${r}hasard")
    Detache $d; Fsck $d "$mode, a la fin"; $r = Rattache $d
}
Remove-ItemProperty $cle SyncOnClose
Detache $d
