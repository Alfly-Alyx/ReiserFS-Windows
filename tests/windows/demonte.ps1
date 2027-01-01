# Ce que des fichiers et des dossiers restes ouverts ecrivent encore : apres un changement de taille, c'est juste ;
# apres un demontage force, rien n'arrive sur le disque, ni sur le volume formate a la place. ASCII seulement.
. "$here\taille-outils.ps1"
Add-Type -TypeDefinition @'
using System; using System.IO; using System.IO.MemoryMappedFiles; using System.Security.Cryptography; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class Reste {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int ni, byte[] o, int no, out int r, IntPtr v);
  [DllImport("kernel32", SetLastError=true)] static extern bool SetFileInformationByHandle(SafeFileHandle h, int c, byte[] i, int n);
  [DllImport("kernel32", SetLastError=true)] static extern bool WriteFile(SafeFileHandle h, byte[] b, int n, out int f, IntPtr o);
  [DllImport("kernel32", SetLastError=true)] static extern bool FlushFileBuffers(SafeFileHandle h);
  [DllImport("kernel32")] static extern IntPtr VirtualAlloc(IntPtr a, IntPtr n, uint t, uint p);
  [DllImport("kernel32", SetLastError=true, EntryPoint="WriteFile")] static extern bool Direct(SafeFileHandle h, IntPtr b, int n, out int f, IntPtr o);
  [DllImport("ntdll")] static extern int NtSetEaFile(SafeFileHandle h, IntPtr[] io, byte[] b, int n);
  static SafeFileHandle dossier, parti, effface, cache, direct, lie; static MemoryMappedFile carte; static MemoryMappedViewAccessor vue;
  static SafeFileHandle Ouvre(string n, uint d, uint f) { var h = CreateFileW(n, 0xC0010000, 7, IntPtr.Zero, d, 0x02000000 | f, IntPtr.Zero); if (h.IsInvalid) throw new Exception(n + " : erreur " + Marshal.GetLastWin32Error()); return h; }
  // Un dossier, un dossier et un fichier a supprimer a la fermeture, trois fichiers ouverts de trois facons, et un fichier projete
  public static void Ouvre(string r) { foreach (var q in new[] { "ouvert", "parti", "ouvert\\sous" }) Directory.CreateDirectory(r + q);
    foreach (var q in new[] { "efface", "cache", "direct", "projete", "lie" }) File.WriteAllBytes(r + q, new byte[1000000]);
    dossier = CreateFileW(r + "ouvert", 0xC0000000, 7, IntPtr.Zero, 3, 0x02000000, IntPtr.Zero);      // sans DELETE, qui empecherait de renommer dedans, comme avec NTFS
    parti = Ouvre(r + "parti", 3, 0x04000000); effface = Ouvre(r + "efface", 3, 0x04000000); cache = Ouvre(r + "cache", 3, 0); direct = Ouvre(r + "direct", 3, 0x20000000); lie = Ouvre(r + "lie", 3, 0);
    carte = MemoryMappedFile.CreateFromFile(new FileStream(r + "projete", FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite | FileShare.Delete), null, 0, MemoryMappedFileAccess.ReadWrite, null, HandleInheritability.None, false); vue = carte.CreateViewAccessor(); vue.Write(0, (byte)1); int t = 0; for (int i = 0; i < 1000000; i += 4096) t += vue.ReadByte(i); }
  static string Dit(bool b) { return b ? "0" : Marshal.GetLastWin32Error().ToString(); }
  // Une page deja relue peut etre absente : la memoire projetee echoue alors, et c'est juste
  [System.Runtime.ExceptionServices.HandleProcessCorruptedStateExceptions, System.Security.SecurityCritical]
  static string Projete() { int i = 0; try { for (; i < 1000000; i += 4096) vue.Write(i, (byte)9); vue.Flush(); return "0"; } catch (Exception e) { return e.GetType().Name + " a la page " + i / 4096; } }
  // Chaque chemin d'ecriture, par les identifiants deja ouverts. Rend les codes d'erreur ; 0 : accepte
  public static string Ecrit(string r, bool renomme = true) { int n; var b = new byte[65536]; for (int i = 0; i < b.Length; i++) b[i] = (byte)(i * 7 + 1); string s = "";
    var d = new byte[40]; BitConverter.GetBytes(DateTime.UtcNow.AddDays(-3).ToFileTimeUtc()).CopyTo(d, 16); BitConverter.GetBytes(0x10).CopyTo(d, 32);
    s += "date du dossier " + Dit(SetFileInformationByHandle(dossier, 0, d, 40));
    var ea = new byte[16]; ea[5] = 2; ea[6] = 2; ea[8] = 65; ea[9] = 66; ea[11] = 1; ea[12] = 2; s += ", attribut etendu du dossier " + NtSetEaFile(dossier, new IntPtr[2], ea, 13).ToString("x");
    s += ", cache " + Dit(WriteFile(cache, b, b.Length, out n, IntPtr.Zero)) + ", vidage " + Dit(FlushFileBuffers(cache));
    IntPtr p = VirtualAlloc(IntPtr.Zero, (IntPtr)65536, 0x3000, 4); Marshal.Copy(b, 0, p, 65536); s += ", direct " + Dit(Direct(direct, p, 65536, out n, IntPtr.Zero));
    s += ", projete " + Projete();
    if (!renomme) return s + ", fin " + Dit(SetFileInformationByHandle(cache, 6, BitConverter.GetBytes(500000L), 8));
    var nom = System.Text.Encoding.Unicode.GetBytes(r + "ouvert\\renomme"); var l = new byte[24 + nom.Length]; BitConverter.GetBytes(nom.Length).CopyTo(l, 16); nom.CopyTo(l, 20); s += ", renommer " + Dit(SetFileInformationByHandle(lie, 3, l, l.Length));
    var j = new byte[24]; BitConverter.GetBytes(0xA0000003u).CopyTo(j, 0); BitConverter.GetBytes((ushort)16).CopyTo(j, 4); s += ", fin " + Dit(SetFileInformationByHandle(cache, 6, BitConverter.GetBytes(500000L), 8)); return s; }
  public static string Ferme() { string s = ""; try { vue.Dispose(); } catch (Exception e) { s = e.Message; } carte.Dispose(); foreach (var h in new[] { dossier, parti, effface, cache, direct, lie }) h.Dispose(); return s; }
  // Demontage sans verrou, alors que des fichiers sont ouverts
  public static int Demonte(string v) { int n; using (var h = CreateFileW(@"\\.\" + v, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) return DeviceIoControl(h, 0x90020, null, 0, null, 0, out n, IntPtr.Zero) ? 0 : Marshal.GetLastWin32Error(); }
  // Cinq programmes ecrivent sans arret pendant le demontage.  Ce que le driver a accepte doit etre la ensuite
  static System.Threading.Thread[] fils; static volatile bool arret; static long[] bons = new long[5]; static SafeFileHandle[] suivis = new SafeFileHandle[4]; public static string Refus;
  static byte[] Marque(int f, long k) { var b = new byte[4096]; for (int i = 0; i < 4096; i += 8) BitConverter.GetBytes(k * 1000003 + f * 7 + i + 1).CopyTo(b, i); return b; }
  // 0 ajoute ; 1 ajoute sans cache ; 2 reecrit une place deja prise ; 3 change la taille ; 4 cree des fichiers
  static void Un(string r, int f) { int n; long k = 0; string e = ""; IntPtr p = VirtualAlloc(IntPtr.Zero, (IntPtr)4096, 0x3000, 4);
    for (; !arret; k++) { bool b = true;
      if (f == 4) { try { File.WriteAllBytes(r + "suivi4_" + k, Marque(4, k)); } catch (Exception x) { e = x.GetType().Name; break; } }
      else if (f == 3) b = SetFileInformationByHandle(suivis[3], 6, BitConverter.GetBytes((k + 1) * 100), 8);
      else if (f == 1) { Marshal.Copy(Marque(1, k), 0, p, 4096); b = Direct(suivis[1], p, 4096, out n, IntPtr.Zero) && n == 4096; }
      else b = WriteFile(suivis[f], Marque(f, k), 4096, out n, IntPtr.Zero) && n == 4096;
      if (!b) { e = Marshal.GetLastWin32Error().ToString(); break; } if (f == 2 && k == 1999) { k++; break; } }
    bons[f] = k; lock (bons) Refus += " " + f + ":" + k + (e == "" ? "" : "(" + e + ")"); }
  public static void Suit(string r) { arret = false; Refus = ""; File.WriteAllBytes(r + "suivi2", new byte[2000 * 4096]); foreach (var q in new[] { 0, 1, 3 }) File.WriteAllBytes(r + "suivi" + q, new byte[0]);
    for (int f = 0; f < 4; f++) suivis[f] = Ouvre(r + "suivi" + f, 3, f == 1 ? 0x20000000u : 0);
    fils = new System.Threading.Thread[5]; for (int f = 0; f < 5; f++) { int g = f; fils[f] = new System.Threading.Thread(() => Un(r, g)); fils[f].Start(); } }
  public static string Arrete() { arret = true; foreach (var q in fils) if (!q.Join(60000)) return "fige"; foreach (var h in suivis) h.Dispose(); return ""; }
  public static string Verifie(string r) { string s = ""; for (int f = 0; f < 3; f++) { var b = File.ReadAllBytes(r + "suivi" + f); long faux = 0, premier = -1;
      for (long k = 0; k < bons[f]; k++) { var m = Marque(f, k); bool bon = (k + 1) * 4096 <= b.Length; for (int i = 0; bon && i < 4096; i++) bon = b[k * 4096 + i] == m[i]; if (!bon) { faux++; if (premier < 0) premier = k; } }
      if (faux > 0) s += " suivi" + f + " : " + faux + " blocs acceptes et perdus sur " + bons[f] + ", premier " + premier + ";"; }
    long t = new FileInfo(r + "suivi3").Length; if (t < bons[3] * 100) s += " taille " + t + " au lieu de " + bons[3] * 100 + ";"; int absents = 0;
    for (long k = 0; k < bons[4]; k++) { try { var b = File.ReadAllBytes(r + "suivi4_" + k); var m = Marque(4, k); bool bon = b.Length == 4096; for (int i = 0; bon && i < 4096; i++) bon = b[i] == m[i]; if (!bon) absents++; } catch (IOException) { absents++; } }
    return absents > 0 ? s + " " + absents + " fichiers crees et perdus sur " + bons[4] : s; }
  // Le volume, bloc par bloc ; Ecart dit ce qui a change entre les deux dernieres lectures.  Un montage par Windows lui-meme, entre
  // les deux, ecrit le superbloc et le journal : le numero de montage, dans l'en-tete du journal, le dit
  static ulong[] avant, apres; static uint montage, montageAvant, journal, longueur;
  public static string Somme(int disque, long debut, long taille) { avant = apres; montageAvant = montage; apres = new ulong[taille / 4096]; using (var h = CreateFileW(@"\\.\PhysicalDrive" + disque, 0x80000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) using (var f = new FileStream(h, FileAccess.Read, 4096)) {
    var b = new byte[1 << 20]; f.Position = debut; ulong tout = 14695981039346656037UL; journal = longueur = 0; for (long i = 0; i + 4096 <= taille; ) { int n = f.Read(b, 0, (int) Math.Min(b.Length, taille / 4096 * 4096 - i)); for (int o = 0; o + 4096 <= n; o += 4096, i += 4096) { ulong s = 14695981039346656037UL; for (int k = 0; k < 4096; k += 8) s = (s ^ BitConverter.ToUInt64(b, o + k)) * 1099511628211UL; apres[i / 4096] = s; tout = (tout ^ s) * 1099511628211UL;
      if (i == 65536) { journal = BitConverter.ToUInt32(b, o + 12); longueur = BitConverter.ToUInt32(b, o + 20); } if (journal > 0 && i / 4096 == journal + longueur) montage = BitConverter.ToUInt32(b, o + 8); } } return tout.ToString("x"); } }
  public static int Ailleurs; public static bool Remonte;
  public static string Ecart() { string l = ""; int n = 0; Ailleurs = 0; for (int i = 0; i < apres.Length; i++) if (avant[i] != apres[i]) { n++; if (i != 16 && (i < journal || i > journal + longueur)) Ailleurs++; if (n <= 12) l += " " + i; } Remonte = montage != montageAvant; return n + " blocs changes, dont " + Ailleurs + " hors du superbloc et du journal :" + l + " ; montage " + montageAvant + " puis " + montage; }
}
'@
$f = "$t\demonte.vhdx"
function Neuf($mo) {
    if (Test-Path $f) { Dismount-DiskImage $f | Out-Null; Remove-Item $f }
    $null = Diskpart "create vdisk file=$f maximum=$mo type=expandable", 'attach vdisk', 'convert gpt', 'create partition primary', 'assign letter=V'
    Start-Sleep 2; $null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Attend; $script:n = (Get-DiskImage $f).Number; $script:part = Get-Partition -DriveLetter V
}
function Rouvre { Dismount-DiskImage $f | Out-Null; Start-Sleep 1; $null = Mount-DiskImage $f; Attend; if (-not (Test-Path $r)) { $null = Diskpart "select vdisk file=$f", 'select partition 1', 'assign letter=V'; Attend } }

Note '[reste ouvert] changement de taille'
Neuf 400; Note "         $([Proto]::Remplit($r, 120, 20))"; $grand = [Proto]::Volume($x); [Reste]::Ouvre($r)
Taille ':300'; Verifie 'retreci, des fichiers et des dossiers ouverts' ($code -eq 0) $dit
$o = [Reste]::Ecrit($r); Note "           $o"; Verifie 'retreci : ce qui est ouvert s''ecrit' ($o -match 'dossier 0,.*cache 0, vidage 0, direct 0, projete 0, renommer 0, fin 0') $o
Taille ':MAX'; Verifie 'agrandi, des fichiers et des dossiers ouverts' ($code -eq 0) $dit
$o = [Reste]::Ecrit($r); Note "           $o"; $o = [Reste]::Ferme(); Verifie 'agrandi : tout se ferme' ($o -eq '') $o
Verifie 'agrandi : les deux supprimes a la fermeture ne sont plus la' (-not (Test-Path "${r}parti") -and -not (Test-Path "${r}efface"))
foreach ($q in 'changement de taille', 'changement de taille, rebranche') {
    Verifie "$q : le reste est la" ((Test-Path "${r}ouvert\sous") -and (Test-Path "${r}ouvert\renomme") -and -not (Test-Path "${r}lie"))
    $b = [IO.File]::ReadAllBytes("${r}direct"); $c = [IO.File]::ReadAllBytes("${r}projete"); Verifie "$q : contenus" ($b.Length -eq 1000000 -and $b[1] -eq 8 -and $c[4096] -eq 9 -and $c[4097] -eq 0 -and (Get-Item "${r}cache").Length -eq 500000) "$($b[1]) $($c[4096])"
    Controle $q ([Proto]::Volume($x)); if ($q -notmatch 'rebranche') { Rouvre } }

Note '[reste ouvert] demontage force'
function Empreinte { [Reste]::Somme($n, $part.Offset, $part.Size) }
# Windows peut remonter le volume de lui-meme : son montage ecrit, et rejoue le journal apres un volume invalide ($rejoue)
function Intact($quoi, $a, $b, $rejoue) { if ($a -eq $b) { Verifie $quoi $true; return }; $d = [Reste]::Ecart(); Note "         $quoi, remonte par Windows ? $d"; Verifie $quoi ([Reste]::Remonte -and ($rejoue -or [Reste]::Ailleurs -eq 0)) $d }
Neuf 200; $null = [Proto]::Remplit($r, 60, 10); [Reste]::Ouvre($r); [IO.File]::WriteAllBytes("${r}attend", (New-Object byte[] 3000000)); $k = [Reste]::Demonte($x); Verifie 'demonte de force' ($k -eq 0) $k
Start-Sleep 4; $a = Empreinte; Start-Sleep 3; $b = Empreinte; Intact 'temoin : sans rien faire, le disque ne change pas' $a $b $false
# Renommer nomme le dossier d'arrivee, que Windows ouvre : il monterait le volume, et un montage ecrit
$o = [Reste]::Ecrit($r, $false); Note "           $o"; Verifie 'ce qui etait ouvert ne s''ecrit plus' ($o -notmatch '(cache|direct|fin|dossier) 0') $o
$o = [Reste]::Ferme(); Start-Sleep 4; $c = Empreinte; Intact 'apres ces ecritures et la fermeture : aucun octet du disque n''a change' $b $c $false
Attend; Controle 'demonte de force, remonte' ([Proto]::Volume($x))
Verifie 'demonte de force : rien n''a ete supprime' ((Test-Path "${r}parti") -and (Test-Path "${r}efface") -and (Test-Path "${r}attend"))

Note '[reste ouvert] demontage force pendant des ecritures'
foreach ($ms in 50, 150, 400, 900, 1500, 2500) { foreach ($sens in $(if ($ms -in 150, 900, 2500) { 2 } else { 1 })) {
    Neuf 300; [Reste]::Suit($r); Start-Sleep -Milliseconds $ms; $k = [Reste]::Demonte($x); $o = [Reste]::Arrete(); $q = "demonte pendant des ecritures, $ms ms, tour $sens"; Note "           $q :$([Reste]::Refus)"; Verifie "$q : demonte, rien ne fige" ($k -eq 0 -and $o -eq '') "$k $o"
    Attend; if ($sens -eq 2) { Rouvre }; $o = try { [Reste]::Verifie($r) } catch { "$_" }; Verifie "$q : tout ce qui a ete accepte est la" ($o -eq '') $o; $c = Fsck; Verifie "$q : reiserfsck" ($c -eq '') $c } }

Note '[reste ouvert] volume invalide, comme quand Windows perd le disque'
# Cette demande est reservee a SYSTEM : une tache planifiee l'envoie au driver, avec le volume pour argument
[IO.File]::WriteAllText("$t\invalide.ps1", @"
Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles; public static class Inv {
  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint d, uint f, IntPtr t);
  [DllImport("kernel32", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int ni, byte[] o, int no, out int r, IntPtr v);
  [DllImport("ntdll")] static extern int RtlAdjustPrivilege(int p, bool a, bool t, out bool avant);
  public static string Va(string v) { bool b; int n, e = RtlAdjustPrivilege(7, true, false, out b); using (var d = CreateFileW(@"\\.\Rfsd", 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) using (var h = CreateFileW(@"\\.\" + v, 0x80000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
    if (d.IsInvalid || h.IsInvalid) return "ouverture " + d.IsInvalid + h.IsInvalid + " " + Marshal.GetLastWin32Error();
    return DeviceIoControl(d, 0x90054, BitConverter.GetBytes(h.DangerousGetHandle().ToInt64()), 8, null, 0, out n, IntPtr.Zero) ? "0" : "erreur " + Marshal.GetLastWin32Error() + ", privilege " + e; } } }'
[IO.File]::WriteAllText('$t\invalide.txt', [Inv]::Va('$x'))
"@)
function Invalide { Remove-Item "$t\invalide.txt" -ErrorAction SilentlyContinue
    $null = Register-ScheduledTask -TaskName 'rfsd-invalide' -Action (New-ScheduledTaskAction -Execute powershell.exe -Argument "-NoProfile -ExecutionPolicy Bypass -File $t\invalide.ps1") -User SYSTEM -RunLevel Highest -Force
    Start-ScheduledTask 'rfsd-invalide'; for ($i = 0; $i -lt 60 -and -not (Test-Path "$t\invalide.txt"); $i++) { Start-Sleep -Milliseconds 500 }; Start-Sleep 1; Unregister-ScheduledTask 'rfsd-invalide' -Confirm:$false; if (Test-Path "$t\invalide.txt") { [IO.File]::ReadAllText("$t\invalide.txt") } else { 'pas de reponse' } }
Neuf 200; $null = [Proto]::Remplit($r, 60, 10); [Reste]::Ouvre($r); [IO.File]::WriteAllBytes("${r}attend", (New-Object byte[] 3000000)); $k = Invalide; Verifie 'invalide' ($k -eq '0') $k
Start-Sleep 4; $a = Empreinte; Start-Sleep 3; $b = Empreinte; Intact 'invalide, temoin : le disque ne change pas' $a $b $true
$o = [Reste]::Ecrit($r, $false); Note "           $o"; Verifie 'invalide : ce qui etait ouvert ne s''ecrit plus' ($o -notmatch '(cache|direct|fin|dossier) 0') $o; Start-Sleep 4; $c = Empreinte; Intact 'invalide : aucun octet du disque n''a change' $b $c $true
Attend; Essaie 'invalide, fichiers encore ouverts : le volume est remonte et s''ecrit' { [IO.File]::WriteAllText("${r}neuf", 'x') }
$o = [Reste]::Ferme(); Start-Sleep 2; Controle 'invalide, remonte' ([Proto]::Volume($x)); Verifie 'invalide : rien n''a ete supprime' ((Test-Path "${r}parti") -and (Test-Path "${r}efface"))
Rouvre; Controle 'invalide, rebranche' ([Proto]::Volume($x))

Note '[reste ouvert] demontage force, puis volume formate'
Neuf 200; $null = [Proto]::Remplit($r, 60, 10); [Reste]::Ouvre($r); $k = [Reste]::Demonte($x); $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Verifie 'formate a la place' ($LASTEXITCODE -eq 0) $o
Attend; Note "         $([Proto]::Remplit($r, 60, 10))"; $o = [Reste]::Ecrit($r); Note "           $o"; $o = [Reste]::Ferme(); Start-Sleep 3
Controle 'volume neuf' ([Proto]::Volume($x)); $q = @(Get-ChildItem $r | Where-Object Name -match '^(ouvert|parti|efface|cache|direct|projete|lie)$'); Verifie 'volume neuf : rien de l''ancien' ($q.Count -eq 0) $q.Count
Rouvre; Controle 'volume neuf, rebranche' ([Proto]::Volume($x))

Note '[TRIM complet] un petit volume rend sa place au disque virtuel'
function Pese { Dismount-DiskImage $f | Out-Null; Start-Sleep 1; (Get-Item $f).Length / 1MB }
foreach ($mo in 200, 400) { foreach ($s in 'ReiserFS', 'NTFS') {
    Neuf $mo; if ($s -eq 'NTFS') { $null = Diskpart 'select volume V', 'format fs=ntfs quick' }
    $null = Lance 'fsutil.exe' @('behavior', 'set', 'DisableDeleteNotify', '1')      # seulement le TRIM complet
    if ($s -eq 'ReiserFS') { Rouvre }
    $b = New-Object byte[] 1048576; (New-Object Random 5).NextBytes($b); $g = [IO.File]::Create("${r}gros"); 1..($mo * 6 / 10) | ForEach-Object { $g.Write($b, 0, $b.Length) }; $g.Dispose(); $plein = Pese
    $null = Mount-DiskImage $f; Start-Sleep 3; Remove-Item "${r}gros"; Start-Sleep 3; $vide = Pese; $null = Mount-DiskImage $f; Start-Sleep 3
    $o = if ($s -eq 'NTFS') { try { Optimize-Volume V -ReTrim -ErrorAction Stop 4>&1 | Out-String } catch { "$_" } } else { Lance "$outils\rfsdopt.exe" @($x, '/L') }; $apres = Pese
    Note "         $s, $mo Mo : plein $plein, efface $vide, apres le TRIM complet $apres Mo ; $(("$o" -replace '\s+', ' ').Trim())"; if ($s -eq 'ReiserFS') { $reste = $apres; Verifie "$mo Mo : le TRIM complet rend de la place" ($apres -lt $vide - 32) "$vide, $apres" } else { Verifie "$mo Mo : ReiserFS ne laisse pas plus que NTFS, a 32 Mo pres" ($reste -le $apres + 32) "$reste, NTFS $apres" }
    $null = Lance 'fsutil.exe' @('behavior', 'set', 'DisableDeleteNotify', '0') } }
Remove-Item $f
