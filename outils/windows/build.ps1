# Compile les outils ReiserFS pour Windows x64. Usage : pwsh outils/windows/build.ps1 [-Out dossier]
param([string]$Out = (Join-Path $PSScriptRoot 'out'))
$ErrorActionPreference = 'Stop'
$src = Join-Path (Split-Path $PSScriptRoot) 'reiserfsprogs'
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$msvc = (Get-ChildItem "$vs\VC\Tools\MSVC" -Directory | Sort-Object Name | Select-Object -Last 1).FullName
$kit = "${env:ProgramFiles(x86)}\Windows Kits\10"
$ver = Get-ChildItem "$kit\Include\*\um\windows.h" | ForEach-Object { $_.Directory.Parent.Name } | Sort-Object | Select-Object -Last 1
$bin = "$msvc\bin\Hostx64\x64"
$env:PATH = "$kit\bin\$ver\x64;$env:PATH"      # rc.exe, pour le manifeste de urfsd.dll
$flags = '/nologo', '/c', '/MP4', '/O2', '/MT', '/GS', '/guard:cf', '/W3', '/wd4244', '/wd4267', '/wd4018', '/wd4146', '/wd4305', '/wd4311', '/wd4114', '/Zc:preprocessor', '/std:c17', '/utf-8',
    "/FI$PSScriptRoot\win_compat.h", "/I$PSScriptRoot\compat", "/I$PSScriptRoot", "/I$src\include", "/I$src\reiserfscore",
    "/I$msvc\include", "/I$kit\Include\$ver\ucrt", "/I$kit\Include\$ver\um", "/I$kit\Include\$ver\shared"
$sets = [ordered]@{
    commun     = @(Get-ChildItem "$src\lib\*.c", "$src\reiserfscore\*.c" -Exclude 'xattr_acl.c', 'parse_time.c') + (Get-Item "$PSScriptRoot\win_compat.c", "$PSScriptRoot\win_device.c")
    mkreiserfs = Get-ChildItem "$src\mkreiserfs\*.c"
    reiserfsck = Get-ChildItem "$src\fsck\*.c"
}
foreach ($n in $sets.Keys) {
    New-Item -ItemType Directory -Force "$Out\$n" | Out-Null
    $log = & "$bin\cl.exe" @flags "/Fo$Out\$n\" @($sets[$n].FullName) 2>&1
    $log | Where-Object { $_ -match 'error|warning' }
    if ($LASTEXITCODE) { throw "Compilation impossible : $n" }
}
foreach ($n in 'mkreiserfs', 'reiserfsck') {
    & "$bin\link.exe" /nologo /guard:cf /subsystem:console "/out:$Out\$n.exe" "$Out\$n\*.obj" "$Out\commun\*.obj" `
        "/LIBPATH:$msvc\lib\x64" "/LIBPATH:$kit\Lib\$ver\ucrt\x64" "/LIBPATH:$kit\Lib\$ver\um\x64" kernel32.lib bcrypt.lib
    if ($LASTEXITCODE) { throw "Edition de liens impossible : $n" }
}
# Module charge par chkdsk, format, VolFormat et le menu « Déverrouiller avec ReiserFS »
$racine = Split-Path $PSScriptRoot
New-Item -ItemType Directory -Force "$Out\argon2" | Out-Null
$inc = "/I$msvc\include", "/I$kit\Include\$ver\ucrt", "/I$kit\Include\$ver\um", "/I$kit\Include\$ver\shared"
# Argon2 : code de reference, non modifie ; 4996 : sprintf dans une partie qui ne sert pas ici
& "$bin\cl.exe" /nologo /c /O2 /MT /GS /guard:cf /W3 /wd4996 /utf-8 @inc "/I$racine\argon2" (Get-ChildItem "$racine\argon2\*.c", "$racine\argon2\blake2\*.c").FullName "/Fo$Out\argon2\" | Where-Object { $_ -match 'error|warning' }
if ($LASTEXITCODE) { throw 'Compilation impossible : argon2' }
& "$bin\cl.exe" /nologo /LD /O2 /MT /GS /guard:cf /W4 /wd4201 /utf-8 @inc `
    "$PSScriptRoot\urfsd.c" "$PSScriptRoot\luks.c" "$PSScriptRoot\lvm.c" "$PSScriptRoot\unlock.c" "$PSScriptRoot\resize.c" "$racine\volformat\volume.c" "/Fo$Out\" "/Fe$Out\urfsd.dll" /link (Get-ChildItem "$Out\argon2\*.obj").FullName `
    /guard:cf /export:FormatVolume /export:LuksOpen /export:LuksClose /export:UnlockW /export:ResizeQuery /export:ResizeSet "/MANIFEST:EMBED,ID=2" "/MANIFESTUAC:NO" `
    "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'" `
    "/LIBPATH:$msvc\lib\x64" "/LIBPATH:$kit\Lib\$ver\ucrt\x64" "/LIBPATH:$kit\Lib\$ver\um\x64" kernel32.lib advapi32.lib ntdll.lib bcrypt.lib user32.lib shell32.lib credui.lib cfgmgr32.lib | Where-Object { $_ -match 'error|warning' }
if ($LASTEXITCODE) { throw 'Compilation impossible : urfsd.dll' }
# Optimisation et changement de taille : le travail est fait par le driver
& "$bin\cl.exe" /nologo /O2 /MT /GS /guard:cf /W4 /wd4201 /utf-8 "/I$msvc\include" "/I$kit\Include\$ver\ucrt" "/I$kit\Include\$ver\um" "/I$kit\Include\$ver\shared" `
    "$PSScriptRoot\rfsdopt.c" "$PSScriptRoot\resize.c" "/Fo$Out\" "/Fe$Out\rfsdopt.exe" /link /guard:cf /subsystem:console `
    "/LIBPATH:$msvc\lib\x64" "/LIBPATH:$kit\Lib\$ver\ucrt\x64" "/LIBPATH:$kit\Lib\$ver\um\x64" kernel32.lib advapi32.lib | Where-Object { $_ -match 'error|warning' }
if ($LASTEXITCODE) { throw 'Compilation impossible : rfsdopt.exe' }
Get-Item "$Out\*.exe", "$Out\*.dll" | Select-Object Name, Length
