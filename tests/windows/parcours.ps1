# Ce que tout volume chiffre et deverrouille doit savoir faire. Lu par chiffre.ps1 et bitlocker.ps1, qui donnent Ouvre et Ferme. ASCII seulement.
$opt = "$outils\rfsdopt.exe"; $x = 'V:'; $r = 'V:\'
Copy-Item "$outils\urfsd.dll" "$env:SystemRoot\System32" -Force
$null = New-Item HKLM:\SOFTWARE\rfsd -Force; Set-ItemProperty HKLM:\SOFTWARE\rfsd Dossier $outils

# Combien d'objets "Device" dans Windows : ce que le demontage laisse derriere lui
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class Objets {
  [DllImport("ntdll")] static extern int NtQueryObject(IntPtr h, int c, IntPtr b, int n, out int r);
  public static uint Devices() { int n = 1 << 20, r; var b = Marshal.AllocHGlobal(n); try { if (NtQueryObject(IntPtr.Zero, 3, b, n, out r) < 0) return 0;
    int types = Marshal.ReadInt32(b); long p = b.ToInt64() + 8;
    for (int i = 0; i < types; i++) { var q = new IntPtr(p); int max = (ushort)Marshal.ReadInt16(q, 2); string nom = Marshal.PtrToStringUni(Marshal.ReadIntPtr(q, 8), (ushort)Marshal.ReadInt16(q) / 2);
      if (nom == "Device") return (uint)Marshal.ReadInt32(q, 16); p = Marshal.ReadIntPtr(q, 8).ToInt64() + max; p = (p + 7) & ~7L; } return 0; } finally { Marshal.FreeHGlobal(b); } }
  [DllImport("ntdll")] static extern int NtQuerySystemInformation(int c, IntPtr b, int n, out int r);
  // Par etiquette de quatre lettres, les morceaux de memoire du noyau encore pris
  public static System.Collections.Generic.Dictionary<string, int> Etiquettes() { var d = new System.Collections.Generic.Dictionary<string, int>(); int n = 1 << 21, r; var b = Marshal.AllocHGlobal(n); try { if (NtQuerySystemInformation(22, b, n, out r) < 0) return d;
    for (int i = 0, m = Marshal.ReadInt32(b); i < m; i++) { int p = 8 + 40 * i; var o = new byte[4]; Marshal.Copy(new IntPtr(b.ToInt64() + p), o, 0, 4);
      d[System.Text.Encoding.ASCII.GetString(o)] = Marshal.ReadInt32(b, p + 4) - Marshal.ReadInt32(b, p + 8) + Marshal.ReadInt32(b, p + 24) - Marshal.ReadInt32(b, p + 28); } return d; } finally { Marshal.FreeHGlobal(b); } }
}
'@
$verifie = ${function:Verifie}
function Verifie { & $verifie @args; Note "         objets : $([Objets]::Devices())" }

function Parcours($nom, $volume) {
    Note "[chiffre] $nom"
    $c = Ouvre $volume; Verifie "$nom : deverrouille" ($c -eq 0) $c; if ($c) { return }
    $o = Lance "$outils\mkreiserfs.exe" @('-f', '-f', '-q', $x); Verifie "$nom : formate en ReiserFS" ($LASTEXITCODE -eq 0) $o
    for ($i = 0; $i -lt 10 -and [Vol]::Systeme($r) -notlike '*RFSD*'; $i++) { Start-Sleep 1 }
    $s = [Vol]::Systeme($r); Verifie "$nom : monte par le driver" ($s -like '*RFSD*') $s; if ($s -notlike '*RFSD*') { $null = Ferme; return }
    Note "         type $((New-Object IO.DriveInfo $x).DriveType), dans la liste des volumes : $((Lance 'mountvol.exe' @($x, '/L')).Trim())"
    $m = "$t\chiffre"; Remove-Item $m -Recurse -Force -ErrorAction SilentlyContinue; $null = New-Item -ItemType Directory $m, "${r}h"
    Essaie "$nom : operations au hasard" { Note "         $([Miroir]::Hasard("${r}h\", "$m\", 11, 400))" }
    $z = New-Object byte[] 9000; foreach ($i in 1..60) { foreach ($k in 1..4) { $s = New-Object IO.FileStream "${r}morceau$k", 'Append'; $s.Write($z, 0, 9000); $s.Close() } }
    foreach ($a in '/A', '/O', '/D', '/L') { $o = Lance $opt @($x, $a); Verifie "$nom : rfsdopt $a" ($LASTEXITCODE -eq 0 -or ($a -ne '/A' -and $LASTEXITCODE -eq 4)) $LASTEXITCODE; Note "         $o" }
    $o = Lance $opt @('/AUTO'); Verifie "$nom : rfsdopt /AUTO" ($LASTEXITCODE -eq 0) $LASTEXITCODE; Note "         $o"
    if ($nom -like 'coffre*') {
        $disque = (Get-Partition -DriveLetter $t.Substring(0, 1)).DiskNumber; Note "         coffre sur le disque $disque, $((Get-PhysicalDisk | Where-Object DeviceId -eq $disque).MediaType)"
        $cree = $false; $mutex = New-Object Threading.Mutex $true, "Global\VolFormatOptimize-Disk$disque", ([ref]$cree)
        $o = Lance $opt @($x, '/D'); Verifie "$nom : rfsdopt attend son tour" ($cree -and $LASTEXITCODE -eq 3) "$cree $LASTEXITCODE"; $mutex.ReleaseMutex(); $mutex.Dispose()
    }
    $c = Pareil "${r}h\" "$m\"; Verifie "$nom : contenu inchange" ($c -eq '') $c
    $c = Ferme; Verifie "$nom : verrouille" ($c -eq 0 -and -not (Test-Path $r)) $c
    $c = Ouvre $volume; $c = Pareil "${r}h\" "$m\"; Verifie "$nom : relu apres un nouveau deverrouillage" ($c -eq '') $c
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$nom : reiserfsck" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    $null = Ferme

    # Abime : signale, en lecture seule, repare
    $c = Ouvre $volume; $o = Lance 'python' @('-I', "$here\brut.py", '\\.\V:', "$t\abime-chiffre.img"); Verifie "$nom : volume abime pose" ($LASTEXITCODE -eq 0) $o
    $null = Ferme; $c = Ouvre $volume
    $e = [Etat]::Volume($x); Verifie "$nom : signale abime" ($e -eq '1') $e
    Refuse "$nom : abime, lecture seule" { [IO.File]::WriteAllText("${r}nouveau", 'x') }
    $o = [Etat]::Fenetre($x); Verifie "$nom : ChkdskEx repare" ($o -eq 'True 1 0') $o
    $e = [Etat]::Volume($x); Verifie "$nom : plus signale" ($e -eq '0') $e
    Essaie "$nom : s'ecrit de nouveau" { [IO.File]::WriteAllText("${r}repare", 'x') }
    $o = Lance "$outils\reiserfsck.exe" @('--check', '--yes', '--quiet', $x); Verifie "$nom : reiserfsck apres reparation" ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
    $null = Ferme
}

Copy-Item "$t\ecrit.img" "$t\abime-chiffre.img"
$o = Lance 'python' @('-I', "$here\abimer.py", "$t\abime-chiffre.img", 0, 'etat'); Verifie 'image abimee' ($LASTEXITCODE -eq 0) $o
