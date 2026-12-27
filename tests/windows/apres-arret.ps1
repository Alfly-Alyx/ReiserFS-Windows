# Lance par une tache au demarrage : si la machine d'essai a plante, envoie a GitHub ce qu'il en reste.
# Prepare par surveille.ps1, dans une machine jetable seulement. ASCII seulement.
param([string]$Depot, [string]$Commit, [string]$Titre)
$t = "$env:SystemDrive\rfsd-essai"; $jeton = (Get-Content "$t\jeton.txt" -Raw).Trim()
$Base = if (Test-Path "$t\base.txt") { (Get-Content "$t\base.txt" -Raw).Trim() } else { '0' }
$ErrorActionPreference = 'Continue'
$x = New-Object Text.StringBuilder
function Dit($m) { $null = $x.AppendLine("$m") }
Dit "redemarrage : $(Get-Date -Format s), rfsd.sys etait a $Base"
Dit '--- fin du journal'
Get-Content "$t\direct.txt" -Tail 60 | ForEach-Object { Dit $_ }
Dit '--- evenements'
for ($i = 0; $i -lt 24; $i++) {
    $e = Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 41; StartTime = (Get-Date).AddMinutes(-15) } -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($e) { break }; Start-Sleep 5
}
$code = 0; $p = @()
if ($e) {
    $d = ([xml]$e.ToXml()).Event.EventData.Data
    $d | ForEach-Object { Dit "$($_.Name) = $($_.'#text')" }
    $code = [int64]($d | Where-Object Name -eq 'BugcheckCode').'#text'
    $p = 1..4 | ForEach-Object { ($d | Where-Object Name -eq "BugcheckParameter$_").'#text' }
    Dit ('code 0x{0:X} ({1})' -f $code, ($p -join ', '))
}
Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 1001; StartTime = (Get-Date).AddMinutes(-15) } -ErrorAction SilentlyContinue | ForEach-Object { Dit $_.Message }
$kd = "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\kd.exe"
Dit "kd.exe : $(Test-Path $kd)"
if (Test-Path $kd) {
    $sym = "srv*$t\sym*https://msdl.microsoft.com/download/symbols;$t\pilote"
    foreach ($v in $p) {        # une adresse dans le pilote ?
        $o = [Convert]::ToUInt64($v.Replace('0x', ''), 16); $b = [Convert]::ToUInt64($Base.Replace('0x', ''), 16)
        if ($b -and $o -ge $b -and $o -lt $b + 0x200000) {
            Dit "--- $v = rfsd+0x$(($o - $b).ToString('x'))"
            Dit ((& $kd -z "$t\pilote\rfsd.sys" -y "$t\pilote" -c ".reload /f; ln rfsd+0x$(($o - $b).ToString('x')); q" 2>&1 | Select-Object -Last 14) -join "`n")
        }
    }
    foreach ($f in @("$env:SystemRoot\MEMORY.DMP") + @(Get-ChildItem "$env:SystemRoot\Minidump\*.dmp" -ErrorAction SilentlyContinue | ForEach-Object FullName)) {
        if (Test-Path $f) {
            Dit "--- $f, $((Get-Item $f).Length) octets"
            Dit ((& $kd -z $f -y $sym -c '.reload /f rfsd.sys; !analyze -v; k 60; q' 2>&1 | Select-Object -Last 260) -join "`n")
            break
        }
    }
}
$texte = $x.ToString(); if ($texte.Length -gt 60000) { $texte = $texte.Substring(0, 60000) }
$corps = @{ name = "$Titre, apres plantage"; head_sha = $Commit; status = 'completed'; conclusion = 'failure'; output = @{ title = ('arret 0x{0:X}' -f $code); summary = 'La machine a redemarre pendant l''essai.'; text = $texte } } | ConvertTo-Json -Depth 5
for ($i = 0; $i -lt 10; $i++) {
    try { $null = Invoke-RestMethod -Method Post -UseBasicParsing "https://api.github.com/repos/$Depot/check-runs" -Headers @{ Authorization = "Bearer $jeton" } -Body ([Text.Encoding]::UTF8.GetBytes($corps)); break } catch { Start-Sleep 10 }
}
