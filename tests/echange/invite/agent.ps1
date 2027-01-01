# Dans la machine d'essai : pose le driver, puis execute ce que l'hote envoie par le port serie. ASCII seulement.
# "N commande en base64" donne "R N reponse". Un nouveau "PRET" pendant un essai : Windows a redemarre.
$d = 'C:\echange'; $pilote = "$env:SystemRoot\System32\drivers\rfsd.sys"; $cle = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd'
if (-not (Test-Path $cle)) {
    Copy-Item "$d\rfsd.sys" $pilote
    $c = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=Essai rfsd' -CertStoreLocation Cert:\LocalMachine\My
    $null = Set-AuthenticodeSignature $pilote $c -HashAlgorithm SHA256
    $null = sc.exe create rfsd type= filesys start= demand error= normal binPath= \SystemRoot\System32\drivers\rfsd.sys
    $null = New-Item "$cle\Parameters" -Force; $null = New-ItemProperty "$cle\Parameters" WritingSupport -PropertyType DWord -Value 1 -Force
}
$null = New-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\CrashControl' AlwaysKeepMemoryDump -PropertyType DWord -Value 1 -Force      # Voir hote.py : nmi
$null = sc.exe start rfsd; $etat = "$(sc.exe query rfsd | Select-String STATE)".Trim()
Add-Type -Path "$d\charge.cs"
# La lettre du lecteur de cartes, quand son volume repond
function Lettre($secondes) { for ($i = 0; $i -lt $secondes; $i++) { foreach ($v in [IO.DriveInfo]::GetDrives()) { if ($v.DriveType -eq 'Removable' -and $v.IsReady) { return "$($v.Name) $($v.DriveFormat)" } }; Start-Sleep 1 }; "aucune : $(([IO.DriveInfo]::GetDrives() | ForEach-Object { "$($_.Name)$($_.DriveType)/$($_.IsReady)" }) -join ' ')" }
$p = New-Object IO.Ports.SerialPort 'COM1', 115200; $p.NewLine = "`n"; $p.ReadBufferSize = 65536; $p.Open()
$p.WriteLine("PRET $([Environment]::OSVersion.Version) ; rfsd : $etat")
while ($true) {
    $l = $p.ReadLine().Trim(); if ($l -notmatch '^(\d+) (\S+)$') { continue }
    $n = $Matches[1]
    try { $o = (Invoke-Expression ([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($Matches[2]))) | Out-String).Trim() -replace '\s+', ' ' } catch { $o = "ERREUR $_" }
    $p.WriteLine("R $n $o")
}
