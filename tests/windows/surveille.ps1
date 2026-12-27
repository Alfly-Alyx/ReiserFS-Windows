# Lance essai.ps1 a part et suit son journal. Un essai fige est arrete, et l'etat du noyau montre ou.
# Avec GH_TOKEN, la derniere ligne est aussi notee sur le commit : elle reste si la machine meurt. ASCII seulement.
param([switch]$Ecriture, [switch]$Installateur, [int]$Silence = 150, [int]$Total = 660)
$t = Join-Path $env:SystemDrive 'rfsd-essai'; New-Item -ItemType Directory -Force $t | Out-Null
$journal = "$t\journal.txt"; '' | Set-Content $journal
$sha = "$(git rev-parse HEAD)"
function Marque($m) {
    if (-not $env:GH_TOKEN) { return }
    $m = $m.Trim(); if ($m.Length -gt 130) { $m = $m.Substring(0, 130) }
    try { $null = Invoke-RestMethod -Method Post -TimeoutSec 10 -UseBasicParsing "https://api.github.com/repos/$env:GITHUB_REPOSITORY/statuses/$sha" -Headers @{ Authorization = "Bearer $env:GH_TOKEN" } -Body (@{ state = 'pending'; context = "essai $env:GITHUB_RUN_ID"; description = $m } | ConvertTo-Json) } catch { }
}

# Apres un plantage, la machine redemarre et cette tache envoie le code de l'arret
$jeton = $env:GH_TOKEN
if ($jeton) {
    $jeton | Set-Content "$t\jeton.txt"
    Copy-Item "$PSScriptRoot\apres-arret.ps1" $t
    Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices; using System.Text;
public static class Pilotes {
  [DllImport("psapi")] static extern bool EnumDeviceDrivers(IntPtr[] b, int n, out int m);
  [DllImport("psapi", CharSet=CharSet.Unicode)] static extern int GetDeviceDriverBaseNameW(IntPtr b, StringBuilder s, int n);
  public static string Base(string nom) { var b = new IntPtr[4096]; int m; EnumDeviceDrivers(b, b.Length * 8, out m); for (int i = 0; i < m / 8; i++) { var s = new StringBuilder(260); GetDeviceDriverBaseNameW(b[i], s, 260); if (string.Equals(s.ToString(), nom, StringComparison.OrdinalIgnoreCase)) return b[i].ToInt64().ToString("x"); } return "0"; }
}
'@
    Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Control\CrashControl | Format-List CrashDumpEnabled, DumpFile, MinidumpDir, AutoReboot, DedicatedDumpFile | Out-String
    Get-CimInstance Win32_PageFileUsage | Format-List Name, AllocatedBaseSize | Out-String
    $a = New-ScheduledTaskAction -Execute powershell.exe -Argument "-NoProfile -ExecutionPolicy Bypass -File $t\apres-arret.ps1 -Depot $env:GITHUB_REPOSITORY -Commit $sha -Titre `"essai $env:GITHUB_RUN_ID`""
    $null = Register-ScheduledTask -TaskName 'rfsd-apres-arret' -Action $a -Trigger (New-ScheduledTaskTrigger -AtStartup) -User SYSTEM -RunLevel Highest -Force
    Write-VolumeCache C
}
$tache = $false
$env:GH_TOKEN = ''       # l'essai n'en a pas besoin
$options = if ($Installateur) { '-Installateur' } elseif ($Ecriture) { '-Ecriture' } else { '' }
$p = Start-Process cmd.exe -PassThru -NoNewWindow -ArgumentList "/c powershell -NoProfile -ExecutionPolicy Bypass -File `"$PSScriptRoot\essai.ps1`" $options > `"$journal`" 2>&1"
$null = $p.Handle; $env:GH_TOKEN = $jeton
$s = New-Object IO.StreamReader([IO.File]::Open($journal, 'Open', 'Read', 'ReadWrite'), [Text.Encoding]::Default)
$debut = Get-Date; $dernier = Get-Date; $marque = Get-Date; $ligne = ''; $notee = ''
while ($true) {
    $fini = $p.HasExited
    $x = $s.ReadToEnd()
    if ($x) {
        [Console]::Out.Write($x); [Console]::Out.Flush(); $dernier = Get-Date
        $l = @($x -split "`r?`n" | Where-Object { $_.Trim() }); if ($l) { $ligne = $l[-1] }
    }
    if ($jeton -and -not $tache) {
        $base = [Pilotes]::Base('rfsd.sys')
        if ($base -ne '0') {
            $base | Set-Content "$t\base.txt"; Write-VolumeCache C       # le pilote compile et l'adresse, avant tout plantage
            $tache = $true; [Console]::Out.WriteLine("rfsd.sys a $base")
        }
    }
    if ($ligne -ne $notee -and ((Get-Date) - $marque).TotalSeconds -ge 8) { Marque $ligne; $notee = $ligne; $marque = Get-Date }
    if ($fini) { Marque "code $($p.ExitCode) : $ligne"; exit $p.ExitCode }
    if (((Get-Date) - $dernier).TotalSeconds -gt $Silence -or ((Get-Date) - $debut).TotalSeconds -gt $Total) { break }
    Start-Sleep -Milliseconds 500
}
Marque "FIGE apres : $ligne"
[Console]::Out.WriteLine("`r`nFIGE ou trop long, apres : $ligne")
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices;
public static class Noyau {
  [StructLayout(LayoutKind.Sequential)] struct C { public uint Version, Code; public IntPtr A, B, D, E, Fichier, Arret; public uint Options, Pages; }
  [DllImport("ntdll")] static extern int NtSystemDebugControl(int c, ref C i, int n, IntPtr o, int m, out int r);
  [DllImport("ntdll")] static extern int RtlAdjustPrivilege(int p, bool e, bool t, out bool a);
  public static string Image(string f) {
    bool a; int r; RtlAdjustPrivilege(20, true, false, out a);
    using (var s = new FileStream(f, FileMode.Create, FileAccess.ReadWrite, FileShare.None, 4096, FileOptions.WriteThrough)) {
      var c = new C(); c.Version = 1; c.Code = 0x161; c.Fichier = s.SafeFileHandle.DangerousGetHandle();
      return NtSystemDebugControl(37, ref c, Marshal.SizeOf(typeof(C)), IntPtr.Zero, 0, out r).ToString("x");
    }
  }
}
'@
"image du noyau : $([Noyau]::Image("$t\noyau.dmp")), $((Get-Item "$t\noyau.dmp").Length) octets"
$kd = "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\kd.exe"
if (Test-Path $kd) {
    $k = Start-Process $kd -PassThru -NoNewWindow -RedirectStandardOutput "$t\kd.txt" -ArgumentList "-z $t\noyau.dmp -y srv*$t\sym*https://msdl.microsoft.com/download/symbols;$t\pilote -c `".reload /f rfsd.sys; !stacks 2 rfsd; !locks; q`""
    if (-not $k.WaitForExit(100000)) { $k.Kill() }
    Get-Content "$t\kd.txt" | Select-Object -First 700
} else { "pas de kd.exe : $kd" }
[Console]::Out.Flush()
exit 1
