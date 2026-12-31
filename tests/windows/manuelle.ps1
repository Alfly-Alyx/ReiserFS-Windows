# Installation et desinstallation a la main : les commandes de outils/INSTALLATION.md, telles quelles, dans une
# machine jetable. Lance par essai.ps1 -Manuelle. ASCII seulement.
$sys32 = "$env:SystemRoot\System32"; $prog = "$env:ProgramFiles\rfsd"; $outils = "$t\outils"; $service = 'HKLM:\SYSTEM\CurrentControlSet\Services\rfsd'
$verifs = 'HKLM:\SOFTWARE\VolFormat\Checkers'; $formats = 'HKLM:\SOFTWARE\VolFormat\FileSystems'; $journal = 'HKLM:\SYSTEM\CurrentControlSet\Services\EventLog\System\rfsd'
$menuDisque = 'HKLM:\SOFTWARE\Classes\Drive\shell\ReiserFS.Unlock'; $menuPC = 'HKCU:\Software\Classes\CLSID\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\shell\ReiserFS.Unlock'
function Valeur($cle, $nom) { $k = Get-Item $cle -ErrorAction SilentlyContinue; if ($k) { $k.GetValue($nom) } }
function Ecrit($l) { try { [IO.File]::WriteAllText("${l}:\essai.txt", 'essai'); [IO.File]::ReadAllText("${l}:\essai.txt") } catch { "$_" } }
function Blocs($f) { $x = [IO.File]::ReadAllText("$root\outils\$f", [Text.Encoding]::UTF8).Replace("`r", ''); @([regex]::Matches($x, '(?s)```powershell\n(.*?)\n```') | ForEach-Object { $_.Groups[1].Value }) }

$b = Blocs 'INSTALLATION.md'; $fr = Blocs 'INSTALLATION.fr.md'
Verifie 'neuf blocs de commandes dans chaque langue' ($b.Count -eq 9 -and $fr.Count -eq 9) "$($b.Count) $($fr.Count)"
$differents = @(0..8 | Where-Object { $b[$_] -ne $fr[$_] }); Verifie 'les memes, sauf le texte du menu' ("$differents" -eq '4' -and $b[4].Substring($b[4].IndexOf("`n")) -eq $fr[4].Substring($fr[4].IndexOf("`n"))) "$differents"

$c = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=Essai rfsd' -CertStoreLocation Cert:\LocalMachine\My
$null = Set-AuthenticodeSignature $Pilote $c -HashAlgorithm SHA256
& "$root\outils\windows\build.ps1" -Out $outils | Out-String
$null = New-Item -ItemType Directory -Force C:\rfsd
Copy-Item $Pilote, "$outils\urfsd.dll", "$outils\mkreiserfs.exe", "$outils\reiserfsck.exe", "$outils\rfsdopt.exe", "$root\outils\taches\optimisation.xml", "$root\outils\taches\alerte.xml" C:\rfsd

# Les cles d'un autre driver, a ne jamais toucher
foreach ($k in "$verifs\Autre", "$formats\Autre") { $null = New-Item $k -Force; Set-ItemProperty $k Library x }
# Deux volumes branches avant l'installation : un que Windows ouvre comme RAW avec une lettre, un qu'il cache
[IO.File]::WriteAllBytes("$t\avant.img", (New-Object byte[] (128MB)))
$null = Lance "$outils\mkreiserfs.exe" @('-f', '-f', "$t\avant.img")
$dw = Attache "$t\avant.img" @('gpt', '0', 'windows'); $dl = Attache "$t\avant.img" @('gpt', '0', 'linux'); Start-Sleep 5

function Bloc($n, $quoi) {      # dans la meme session, comme le guide le demande
    Note "[manuelle] $quoi"
    $ErrorActionPreference = 'Continue'; $Error.Clear(); $global:LASTEXITCODE = 0
    $o = . ([scriptblock]::Create($b[$n])) 2>&1 | Out-String; Note "         code $LASTEXITCODE $($o.Trim())"
    foreach ($v in 'source', 'tools', 'system') { $x = Get-Variable $v -ErrorAction SilentlyContinue; if ($x) { Set-Variable $v $x.Value -Scope Script } }
    $script:erreurs = @($Error | ForEach-Object { "$_" }); $script:code = $LASTEXITCODE
}
Bloc 0 'copier les fichiers'; Verifie 'fichiers copies' ($erreurs.Count -eq 0 -and (Test-Path "$sys32\drivers\rfsd.sys") -and (Test-Path "$sys32\urfsd.dll") -and (Test-Path "$prog\rfsdopt.exe")) "$erreurs"
Bloc 1 'inscrire et demarrer'
$s = Get-CimInstance Win32_SystemDriver -Filter "Name='rfsd'"
Verifie 'le pilote tourne, et demarrera avec Windows' ($erreurs.Count -eq 0 -and $code -eq 0 -and $s.State -eq 'Running' -and $s.StartMode -eq 'System' -and $s.DisplayName -eq 'ReiserFS for Windows') "$code $($s.State) $($s.StartMode) $erreurs"
foreach ($x in @(@('ouvert comme RAW', $dw), @('cache par Windows', $dl))) { $l = Lettre $x[1]; $e = Ecrit $l; Verifie "volume deja branche, $($x[0]) : monte et ecrit" ($e -eq 'essai') "'$l' $e"; Detache $x[1] }
Bloc 2 'les deux taches'
$a = Get-ScheduledTask -TaskPath '\ReiserFS for Windows\' -ErrorAction SilentlyContinue
Verifie 'les deux taches sont la' ($code -eq 0 -and @($a).Count -eq 2) "$($a.TaskName -join ', ') $erreurs"
Verifie 'alerte a l''ouverture de session' ((@($a | Where-Object TaskName -eq 'Damage alert')[0]).Triggers[0].CimClass.CimClassName -eq 'MSFT_TaskLogonTrigger')
$o = Lance "$prog\rfsdopt.exe" @('/AUTO'); Verifie 'la commande de la tache d''optimisation' ($LASTEXITCODE -eq 0) "$LASTEXITCODE $o"
Bloc 3 'inscription a VolFormat'
Verifie 'cles de VolFormat' ($erreurs.Count -eq 0 -and (Valeur "$verifs\ReiserFS" 'Library') -eq "$sys32\urfsd.dll" -and (Valeur "$verifs\ReiserFS" 'Signatures') -like '65588:*' -and (Valeur "$verifs\ReiserFS" 'OptimizeProgram') -eq "$prog\rfsdopt.exe" -and (Valeur "$formats\ReiserFS" 'LabelMax') -eq 16) "$erreurs"
$e = [string][char]233; Verifie 'accents du texte en francais' ((Valeur "$formats\ReiserFS" 'Description-fr') -like "*r${e}cents ne le lisent plus*") (Valeur "$formats\ReiserFS" 'Description-fr')
Bloc 4 'menu du clic droit'
$q = '"{0}\rundll32.exe" "{0}\urfsd.dll",Unlock' -f $sys32
Verifie 'menu, sur les disques et sur Ce PC' ($erreurs.Count -eq 0 -and (Valeur "$menuDisque\command" '') -eq "$q %1" -and (Valeur "$menuPC\command" '') -eq $q) "$(Valeur "$menuDisque\command" '') ; $(Valeur "$menuPC\command" '') $erreurs"
$noms = @((New-Object -ComObject Shell.Application).Namespace(17).ParseName("$env:SystemDrive\").Verbs() | ForEach-Object Name); Verifie 'un disque montre l''entree' ($noms -like '*ReiserFS') ($noms -join ' | ')
$noms = @((New-Object -ComObject Shell.Application).Namespace(17).Self.Verbs() | ForEach-Object Name); Verifie 'Ce PC montre l''entree' ($noms -like '*ReiserFS') ($noms -join ' | ')

Note '[manuelle] un volume, avec ce qui vient d''etre pose'
[IO.File]::WriteAllBytes("$t\vide.img", (New-Object byte[] (128MB)))
$null = Lance "$prog\mkreiserfs.exe" @('-f', '-f', "$t\vide.img")
$d = Attache "$t\vide.img" @('gpt', '0', 'linux'); $l = Lettre $d; $e = Ecrit $l; Verifie 'le volume se lit et s''ecrit' ($e -eq 'essai') "'$l' $e"
Detache $d

Bloc 5 'mise a jour : eteindre'; Verifie 'eteint au prochain demarrage' ((Valeur $service 'Start') -eq 4) (Valeur $service 'Start')
Bloc 6 'mise a jour : rallumer'; Verifie 'rallume au prochain demarrage, ecriture gardee' ((Valeur $service 'Start') -eq 1 -and (Valeur "$service\Parameters" 'WritingSupport') -eq 1) (Valeur $service 'Start')

Bloc 7 'desinstaller'
Verifie 'service retire, ou au redemarrage' (-not (Test-Path $service) -or (Valeur $service 'DeleteFlag') -eq 1)
Verifie 'taches et cles retirees' ($erreurs.Count -eq 0 -and -not (Get-ScheduledTask -TaskPath '\ReiserFS for Windows\' -ErrorAction SilentlyContinue) -and -not (@('HKLM:\SOFTWARE\rfsd', $journal, "$verifs\ReiserFS", "$formats\ReiserFS", $menuDisque, $menuPC) | Where-Object { Test-Path $_ })) "$erreurs"
Verifie 'cles des autres drivers gardees' ((Valeur "$verifs\Autre" 'Library') -eq 'x' -and (Valeur "$formats\Autre" 'Library') -eq 'x')
Bloc 8 'effacer les fichiers, ici sans le redemarrage demande'
$reste = @("$prog", "$sys32\urfsd.dll", "$sys32\drivers\rfsd.sys" | Where-Object { Test-Path $_ }); Note "         reste jusqu'au redemarrage : $($reste -join ', ')"
Verifie 'seul le pilote encore charge peut rester' (-not ($reste | Where-Object { $_ -ne "$sys32\drivers\rfsd.sys" })) "$erreurs"
