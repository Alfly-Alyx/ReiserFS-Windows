# Essai de l'installateur, lance par essai.ps1 -Installateur dans une machine jetable. ASCII seulement.
# Rien n'est garde : ni l'installateur ni le pilote ne quittent la machine.
$nsis = "${env:ProgramFiles(x86)}\NSIS\makensis.exe"
if (-not (Test-Path $nsis)) { throw 'NSIS absent de cette machine' }
$sys32 = "$env:SystemRoot\System32"; $prog = "$env:ProgramFiles\rfsd"; $outils = "$t\outils"; $setup = "$t\rfsd-setup.exe"
$desinst = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
$verifs = 'HKLM:\SOFTWARE\VolFormat\Checkers'; $formats = 'HKLM:\SOFTWARE\VolFormat\FileSystems'
$tache = @{ TaskPath = '\ReiserFS for Windows\'; TaskName = 'Optimize' }

$c = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=Essai rfsd' -CertStoreLocation Cert:\LocalMachine\My
$null = Set-AuthenticodeSignature $Pilote $c -HashAlgorithm SHA256
& "$root\outils\windows\build.ps1" -Out $outils | Out-String
& "$root\outils\installation\build.ps1" -Sys $Pilote -Outils $outils -Sortie $setup -Nsis $nsis | Out-String

foreach ($n in 1033, 1036) { & "$root\outils\installation\build.ps1" -Sys $Pilote -Outils $outils -Sortie "$t\setup-$n.exe" -Nsis $nsis -Langue $n | Out-String }

function Attend($fichier, $a) { $p = Start-Process $fichier -ArgumentList $a -PassThru; if (-not $p.WaitForExit(240000)) { $p.Kill(); return -99 }; $p.ExitCode }
function Valeur($cle, $nom) { $k = Get-Item $cle -ErrorAction SilentlyContinue; if ($k) { $k.GetValue($nom) } }
function Service { Get-CimInstance Win32_SystemDriver -Filter "Name='rfsd'" }
function Image($icone) { $b = $icone.ToBitmap(); $s = New-Object Text.StringBuilder; for ($y = 0; $y -lt $b.Height; $y++) { for ($x = 0; $x -lt $b.Width; $x++) { $p = $b.GetPixel($x, $y); $null = $s.Append($(if ($p.A) { $p.ToArgb() } else { 0 })).Append(' ') } }; "$($b.Width)x$($b.Height) $s" }
Add-Type -AssemblyName System.Drawing

$menuDisque = 'HKLM:\SOFTWARE\Classes\Drive\shell\ReiserFS.Unlock'; $menuPC = 'HKCU:\SOFTWARE\Classes\CLSID\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\shell'
# Ce que tout passage doit laisser
function Installe($cas) {
    foreach ($f in "$sys32\drivers\rfsd.sys", "$sys32\urfsd.dll", "$prog\mkreiserfs.exe", "$prog\reiserfsck.exe", "$prog\rfsdopt.exe", "$prog\COPYING.txt", "$prog\CREDITS-reiserfsprogs.txt", "$prog\Uninstall.exe") { if (-not (Test-Path $f)) { Verifie "$cas : fichiers" $false $f } }
    Verifie "$cas : le pilote est celui de l'installateur" ((Get-FileHash "$sys32\drivers\rfsd.sys").Hash -eq (Get-FileHash $Pilote).Hash)
    $s = Service
    Verifie "$cas : service lance, au demarrage de Windows" ($s.State -eq 'Running' -and $s.StartMode -eq 'System' -and $s.ServiceType -eq 'File System Driver') "$($s.State) $($s.StartMode) $($s.ServiceType)"
    Verifie "$cas : nom du service" ($s.DisplayName -eq 'ReiserFS for Windows') $s.DisplayName
    $k = Get-Item "$desinst\rfsd"
    Verifie "$cas : nom et version dans les applications" ($k.GetValue('DisplayName') -eq 'ReiserFS for Windows' -and $k.GetValue('DisplayVersion') -eq '0.28') "$($k.GetValue('DisplayName')) $($k.GetValue('DisplayVersion'))"
    Verifie "$cas : pas d'editeur" ($k.GetValueNames() -notcontains 'Publisher' -and -not (Get-Item $setup).VersionInfo.CompanyName)
    Verifie "$cas : cle Checkers\ReiserFS" ((Valeur "$verifs\ReiserFS" 'Library') -eq "$sys32\urfsd.dll" -and (Valeur "$verifs\ReiserFS" 'Signatures') -like '65588:*' -and (Valeur "$verifs\ReiserFS" 'OptimizeProgram') -eq "$prog\rfsdopt.exe")
    Verifie "$cas : texte des evenements" ((Get-ItemProperty $journal -ErrorAction SilentlyContinue).EventMessageFile -like '*IoLogMsg.dll')
    $q = '"{0}\rundll32.exe" "{0}\urfsd.dll",Unlock' -f $sys32
    Verifie "$cas : menu, sur les disques" ((Valeur "$menuDisque\command" '') -eq "$q %1" -and (Valeur $menuDisque 'MUIVerb') -like '*ReiserFS') "$(Valeur "$menuDisque\command" '')"
    Verifie "$cas : menu, sur Ce PC" ((Valeur "$menuPC\ReiserFS.Unlock\command" '') -eq $q -and (Valeur "$menuPC\ReiserFS.Unlock" 'Icon') -eq "$prog\Uninstall.exe,0") "$(Valeur "$menuPC\ReiserFS.Unlock\command" '')"
    Verifie "$cas : tache creee" (Get-ScheduledTask @tache -ErrorAction SilentlyContinue)
    $a = Get-ScheduledTask -TaskPath $tache.TaskPath -TaskName 'Damage alert' -ErrorAction SilentlyContinue
    Verifie "$cas : tache d'alerte a l'ouverture de session" ($a -and $a.Triggers[0].CimClass.CimClassName -eq 'MSFT_TaskLogonTrigger' -and $a.Actions[0].Arguments -eq '/ALERT') "$($a.Actions[0].Execute) $($a.Actions[0].Arguments)"
    # uraw.dll est celle de VolFormat : jamais la sans lui
    Verifie "$cas : pas d'uraw.dll a nous, ni de defrag.com" ((Test-Path "$sys32\uraw.dll") -eq [bool](Valeur "$desinst\VolFormat" 'DisplayVersion') -and -not (Test-Path "$sys32\defrag.com"))
    Verifie "$cas : cles des autres drivers" ((Valeur "$verifs\Autre" 'Library') -eq 'x' -and (Valeur "$formats\Autre" 'Library') -eq 'x')
    Verifie "$cas : rien ne traine dans le dossier" (-not (Get-ChildItem $prog -Filter 'VolFormat-setup.exe'))
}

# Les cles d'un autre driver, a ne jamais toucher
foreach ($k in "$verifs\Autre", "$formats\Autre") { $null = New-Item $k -Force; Set-ItemProperty $k Library x }
$reglages = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd\Parameters'
# Deux volumes branches avant l'installation : un que Windows ouvre comme RAW avec une lettre, un qu'il cache
[IO.File]::WriteAllBytes("$t\avant.img", (New-Object byte[] (128MB)))
$null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', "$t\avant.img")
$dw = Attache "$t\avant.img" @('gpt', '0', 'windows'); $dl = Attache "$t\avant.img" @('gpt', '0', 'linux'); Start-Sleep 5
$lw = Lettre $dw; Note "  avant : windows '$lw' $([Vol]::Systeme("${lw}:\"))"
function Ecrit($l) { try { [IO.File]::WriteAllText("${l}:\essai.txt", 'essai'); [IO.File]::ReadAllText("${l}:\essai.txt") } catch { "$_" } }
$null = Lance 'wevtutil.exe' @('sl', 'Microsoft-Windows-TaskScheduler/Operational', '/e:true')
$ouvert = Get-Date
$journal = 'HKLM:\SYSTEM\CurrentControlSet\Services\EventLog\System\rfsd'
Verifie 'depart : VolFormat absent' (-not (Test-Path "$desinst\VolFormat"))

. "$here\choix.ps1"
Choix 'francais, annule' 1036 $true 'Annule'
Verifie 'annule : rien n''est installe' (-not (Test-Path "$sys32\drivers\rfsd.sys") -and -not (Test-Path "$desinst\rfsd") -and -not (Test-Path "$desinst\VolFormat"))
Choix 'anglais, case decochee' 1033 $false 'Installe'
Installe 'case decochee'
Verifie 'case decochee : ni VolFormat, ni entree de formatage' (-not (Test-Path "$desinst\VolFormat") -and -not (Test-Path "$formats\ReiserFS"))

Note '[installateur] sans acces a GitHub, donc sans VolFormat'
$hosts = "$sys32\drivers\etc\hosts"; $avant = [IO.File]::ReadAllBytes($hosts)
[IO.File]::AppendAllText($hosts, "`r`n127.0.0.1 github.com`r`n"); Clear-DnsClientCache
$code = Attend $setup '/S'
[IO.File]::WriteAllBytes($hosts, $avant); Clear-DnsClientCache
Verifie 'sans VolFormat : code 0' ($code -eq 0) $code
Installe 'sans VolFormat'
Verifie 'ecriture allumee par l''installateur' ((Valeur $reglages 'WritingSupport') -eq 1)
foreach ($x in @(@('ouvert comme RAW', $dw), @('cache par Windows', $dl))) { $l = Lettre $x[1]; $e = Ecrit $l; Verifie "volume deja branche, $($x[0]) : monte et ecrit sans rien faire" ($e -eq 'essai') "'$l' $e"; Detache $x[1] }
Verifie 'sans VolFormat : pas d''entree de formatage' (-not (Test-Path "$formats\ReiserFS") -and -not (Test-Path "$desinst\VolFormat"))
$ico = Image (New-Object Drawing.Icon("$root\setup\reiserfs.ico", 32, 32))
foreach ($f in $setup, "$prog\Uninstall.exe") { Verifie "icone de $(Split-Path $f -Leaf)" ((Image ([Drawing.Icon]::ExtractAssociatedIcon($f))) -eq $ico) }
Verifie 'icone des applications' ((Valeur "$desinst\rfsd" 'DisplayIcon') -eq "$prog\Uninstall.exe")

Note '[installateur] avec acces a GitHub : VolFormat vraiment telecharge'
$code = Attend $setup '/S /NOVOLFORMAT'; Verifie '/NOVOLFORMAT : code 0, sans VolFormat' ($code -eq 0 -and -not (Test-Path "$desinst\VolFormat") -and -not (Test-Path "$formats\ReiserFS")) $code
Choix 'francais, case cochee' 1036 $true 'Installe'
Installe 'case cochee'
$vf = Valeur "$desinst\VolFormat" 'DisplayVersion'; Verifie 'case cochee : VolFormat 1.1 telecharge et installe' ($vf -eq '1.1') $vf
Note '[installateur] relance'
$code = Attend $setup '/S'
Verifie 'relance : code 0' ($code -eq 0) $code
Installe 'relance'
$vf = Valeur "$desinst\VolFormat" 'DisplayVersion'; Verifie 'relance : VolFormat 1.1 garde' ($vf -eq '1.1') $vf
Verifie 'entree ReiserFS dans VolFormat' ((Valeur "$formats\ReiserFS" 'Library') -eq "$sys32\urfsd.dll" -and (Valeur "$formats\ReiserFS" 'BlockSizes') -eq '4096' -and (Valeur "$formats\ReiserFS" 'LabelMax') -eq 16)

# Quelle version de VolFormat reste, selon celle qui est deja la
function Avec($ici, $attendu, $quoi, $a = '/S') {
    Set-ItemProperty "$desinst\VolFormat" DisplayVersion $ici; $f = "$sys32\uraw.dll"; $h = (Get-Item $f).LastWriteTimeUtc; (Get-Item $f).LastWriteTimeUtc = [DateTime]'2001-01-01'
    $code = Attend $setup $a; $vf = Valeur "$desinst\VolFormat" 'DisplayVersion'; $neuf = (Get-Item $f).LastWriteTimeUtc.Year -ne 2001; (Get-Item $f).LastWriteTimeUtc = $h
    Verifie "VolFormat $ici, $quoi : $attendu ensuite, code 0" ($code -eq 0 -and $vf -eq $attendu) "$code $vf, uraw.dll remplacee : $neuf"; Note "         uraw.dll remplacee : $neuf"
    Verifie "VolFormat $ici, $quoi : entree ReiserFS" ((Valeur "$formats\ReiserFS" 'Library') -eq "$sys32\urfsd.dll" -and (Valeur "$formats\ReiserFS" 'Description-fr'))
}
Avec '1.1' '1.1' 'deja la'
Avec '1.0.1' '1.0.1' 'case decochee' '/S /NOVOLFORMAT'
Avec '1.0.1' '1.1' 'plus ancien'
Avec '1.2' '1.2' 'plus recent'
[IO.File]::AppendAllText($hosts, "`r`n127.0.0.1 github.com`r`n"); Clear-DnsClientCache
Avec '1.0' '1.0' 'plus ancien, sans acces a GitHub'
[IO.File]::WriteAllBytes($hosts, $avant); Clear-DnsClientCache; Set-ItemProperty "$desinst\VolFormat" DisplayVersion '1.1'

Note '[installateur] un volume, avec ce qui vient d''etre installe'
[IO.File]::WriteAllBytes("$t\vide.img", (New-Object byte[] (128MB)))
$null = Lance "$prog\mkreiserfs.exe" @('-f', '-f', "$t\vide.img")
$d = Attache "$t\vide.img" @('gpt', '0', 'linux'); $l = Lettre $d
Verifie 'le volume a une lettre' $l
$ecrit = Ecrit $l
Verifie 'le volume se lit et s''ecrit' ($ecrit -eq 'essai') $ecrit
foreach ($a in @(@(), @('/F', '/X'))) { $o = Lance 'chkdsk.exe' (@("${l}:") + $a); Verifie "chkdsk $a, apres une installation normale" ($LASTEXITCODE -eq 0 -and $o -match 'RFSD|ReiserFS') "$LASTEXITCODE $o"; Note "         $o" }
Verifie 'le volume se lit encore apres chkdsk' ((Ecrit $l) -eq 'essai')
$avant = Get-ScheduledTaskInfo @tache; Note "         avant : etat $((Get-ScheduledTask @tache).State), dernier depart $($avant.LastRunTime), code $($avant.LastTaskResult), manques $($avant.NumberOfMissedRuns)"
Start-ScheduledTask @tache; Start-Sleep 5
$etat = (Get-ScheduledTask @tache).State; $r = Get-ScheduledTaskInfo @tache
# Une tache de maintenance peut rester en attente sur ces machines, celle de Windows aussi : la meme, sans maintenance, doit reussir
$w = @{ TaskPath = '\Microsoft\Windows\Defrag\'; TaskName = 'ScheduledDefrag' }
$null = Enable-ScheduledTask @w; Start-ScheduledTask @w; Start-Sleep 5; $e = (Get-ScheduledTask @w).State; Stop-ScheduledTask @w; $null = Disable-ScheduledTask @w
Verifie 'la tache part, ou attend comme ScheduledDefrag de Windows' (($r.LastTaskResult -eq 0) -or ($etat -eq $e)) "$etat code $($r.LastTaskResult), ScheduledDefrag $e"
Stop-ScheduledTask @tache
$x = [xml](Export-ScheduledTask @tache); $m = $x.Task.Settings['MaintenanceSettings']; $null = $x.Task.Settings.RemoveChild($m)
$null = Register-ScheduledTask -TaskName rfsd-essai -Xml $x.OuterXml; Start-ScheduledTask rfsd-essai
for ($i = 0; $i -lt 60; $i++) { Start-Sleep 1; $r = Get-ScheduledTaskInfo rfsd-essai; if ($r.LastTaskResult -eq 0) { break } }
Verifie 'la meme tache sans la maintenance tourne et reussit' ($r.LastTaskResult -eq 0) "code $($r.LastTaskResult), $((Get-ScheduledTask rfsd-essai).State)"
Unregister-ScheduledTask rfsd-essai -Confirm:$false
Get-WinEvent Microsoft-Windows-TaskScheduler/Operational -ErrorAction SilentlyContinue | Where-Object { $_.Message -like '*ReiserFS for Windows*' } | Sort-Object TimeCreated | ForEach-Object { Note "         $($_.TimeCreated.ToString('HH:mm:ss.fff')) $($_.Id) $($_.Message)" }
$o = Lance "$prog\rfsdopt.exe" @('/AUTO'); Verifie 'la meme commande a la main' ($LASTEXITCODE -eq 0 -and $o -match 'Volume\{') "$LASTEXITCODE $o"; Note "         $o"
Detache $d

Note '[installateur] choix de l''utilisateur'
Set-ItemProperty $reglages WritingSupport 0 -Type DWord
$code = Attend $setup '/S'; Verifie 'ecriture eteinte expres : gardee, code 0' ($code -eq 0 -and (Valeur $reglages 'WritingSupport') -eq 0) $code
Remove-ItemProperty $reglages WritingSupport          # comme la premiere version d'essai
$code = Attend $setup '/S'; Verifie 'aucun choix : ecriture allumee, code 3010' ($code -eq 3010 -and (Valeur $reglages 'WritingSupport') -eq 1) $code

Note '[installateur] mise a jour, un autre driver a la place de celui qui tourne'
[IO.File]::WriteAllBytes("$t\rfsd2.sys", [byte[]]([IO.File]::ReadAllBytes($Pilote) + 0))      # jamais charge
& "$root\outils\installation\build.ps1" -Sys "$t\rfsd2.sys" -Outils $outils -Sortie "$t\rfsd-setup2.exe" -Nsis $nsis | Out-Null
$code = Attend "$t\rfsd-setup2.exe" '/S'
Verifie 'mise a jour : code 3010, redemarrer' ($code -eq 3010) $code
Verifie 'mise a jour : le nouveau driver est en place, l''ancien tourne' ((Get-FileHash "$sys32\drivers\rfsd.sys").Hash -eq (Get-FileHash "$t\rfsd2.sys").Hash -and (Service).State -eq 'Running') (Service).State

Note '[installateur] menu, comme l''explorateur le montre'
$pc = (New-Object -ComObject Shell.Application).Namespace(17).Self; $noms = @($pc.Verbs() | ForEach-Object Name); Verifie 'Ce PC montre l''entree' ($noms -like '*ReiserFS') ($noms -join ' | ')
$noms = @((New-Object -ComObject Shell.Application).Namespace(17).ParseName("$env:SystemDrive\").Verbs() | ForEach-Object Name); Verifie 'un disque montre l''entree' ($noms -like '*ReiserFS') ($noms -join ' | ')
$null = New-Item "$menuPC\Autre" -Force

Note '[installateur] desinstallation'
$code = Attend "$prog\Uninstall.exe" '/S'
for ($i = 0; $i -lt 60 -and (Test-Path "$desinst\rfsd"); $i++) { Start-Sleep 1 }; Start-Sleep 3     # le vrai travail se fait dans une copie
$s = Service; Note "  apres : code $code, service '$($s.State)', marque pour suppression : $((Valeur HKLM:\SYSTEM\CurrentControlSet\Services\rfsd 'DeleteFlag'))"
Verifie 'desinstalle : service retire, ou au redemarrage' (-not (Test-Path HKLM:\SYSTEM\CurrentControlSet\Services\rfsd) -or (Valeur HKLM:\SYSTEM\CurrentControlSet\Services\rfsd 'DeleteFlag') -eq 1)
$reste = @("$sys32\drivers\rfsd.sys", "$sys32\urfsd.dll") + @(Get-ChildItem $prog -ErrorAction SilentlyContinue | ForEach-Object FullName) | Where-Object { Test-Path $_ }
$attente = @(Valeur 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' 'PendingFileRenameOperations')
$oublies = $reste | Where-Object { $x = $_; -not ($attente | Where-Object { "$_".EndsWith("\??\$x") }) }      # Windows met parfois *1 devant
Verifie 'desinstalle : fichiers retires, ou au redemarrage' (-not $oublies) "$($oublies -join ', ') ; en attente : $($attente -join ' | ')"; Note "  au redemarrage : $($reste -join ', ')"
Verifie 'desinstalle : nos cles' (-not (Test-Path "$desinst\rfsd") -and -not (Test-Path HKLM:\SOFTWARE\rfsd) -and -not (Test-Path "$verifs\ReiserFS") -and -not (Test-Path "$formats\ReiserFS") -and -not (Test-Path $journal))
Verifie 'desinstalle : entrees du menu, celles des autres gardees' (-not (Test-Path $menuDisque) -and -not (Test-Path "$menuPC\ReiserFS.Unlock") -and (Test-Path "$menuPC\Autre"))
Verifie 'desinstalle : tache retiree' (-not (Get-ScheduledTask @tache -ErrorAction SilentlyContinue))
$dossiers = New-Object -ComObject Schedule.Service; $dossiers.Connect(); $vide = try { $null = $dossiers.GetFolder('\ReiserFS for Windows'); $true } catch { $false }
Verifie 'desinstalle : dossier de la tache' (-not $vide)
Verifie 'desinstalle : cles des autres drivers gardees' ((Valeur "$verifs\Autre" 'Library') -eq 'x' -and (Valeur "$formats\Autre" 'Library') -eq 'x')
Verifie 'desinstalle : VolFormat garde' (Valeur "$desinst\VolFormat" 'DisplayVersion')

Note '[installateur] reinstallation aussitot, sans redemarrer'
$code = Attend $setup '/S'
Verifie 'reinstalle trop tot : code 3, rien n''est ecrit' ($code -eq 3 -and -not (Test-Path "$sys32\drivers\rfsd.sys") -and -not (Test-Path "$desinst\rfsd")) $code
# Le service deja parti, mais nos fichiers encore a effacer au redemarrage : le meme refus
$sm = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager'; $cle = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd'
$attente = [string[]]@(Valeur $sm 'PendingFileRenameOperations')
Remove-ItemProperty $cle DeleteFlag -ErrorAction SilentlyContinue
Set-ItemProperty $sm PendingFileRenameOperations ([string[]](@($attente | Where-Object { $_ -ne $null }) + "\??\$sys32\urfsd.dll" + '')) -Type MultiString
$code = Attend $setup '/S'
Verifie 'fichiers a effacer au redemarrage : code 3, rien n''est ecrit' ($code -eq 3 -and -not (Test-Path "$sys32\drivers\rfsd.sys") -and -not (Test-Path "$desinst\rfsd")) "$code, $($attente -join ' | ')"
