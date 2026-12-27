# Compile les outils ReiserFS pour Windows x64. Usage : pwsh outils/windows/build.ps1 [-Out dossier]
param([string]$Out = (Join-Path $PSScriptRoot 'out'))
$ErrorActionPreference = 'Stop'
$src = Join-Path (Split-Path $PSScriptRoot) 'reiserfsprogs'
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$msvc = (Get-ChildItem "$vs\VC\Tools\MSVC" -Directory | Sort-Object Name | Select-Object -Last 1).FullName
$kit = "${env:ProgramFiles(x86)}\Windows Kits\10"
$ver = Get-ChildItem "$kit\Include\*\um\windows.h" | ForEach-Object { $_.Directory.Parent.Name } | Sort-Object | Select-Object -Last 1
$bin = "$msvc\bin\Hostx64\x64"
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
# Module charge par chkdsk et format
& "$bin\cl.exe" /nologo /LD /O2 /MT /GS /guard:cf /W4 /utf-8 "/I$msvc\include" "/I$kit\Include\$ver\ucrt" "/I$kit\Include\$ver\um" "/I$kit\Include\$ver\shared" `
    "$PSScriptRoot\urfsd.c" "/Fo$Out\urfsd.obj" "/Fe$Out\urfsd.dll" /link /guard:cf `
    "/LIBPATH:$msvc\lib\x64" "/LIBPATH:$kit\Lib\$ver\ucrt\x64" "/LIBPATH:$kit\Lib\$ver\um\x64" kernel32.lib advapi32.lib | Where-Object { $_ -match 'error|warning' }
if ($LASTEXITCODE) { throw 'Compilation impossible : urfsd.dll' }
# Fenetre du clic droit (mt.exe, pour le manifeste, vient du kit Windows)
$env:Path = "$kit\bin\$ver\x64;$env:Path"
$formater = Join-Path (Split-Path $PSScriptRoot) 'formater'
& "$bin\cl.exe" /nologo /O2 /MT /GS /guard:cf /W4 /utf-8 /std:c17 "/I$msvc\include" "/I$kit\Include\$ver\ucrt" "/I$kit\Include\$ver\um" "/I$kit\Include\$ver\shared" `
    "$formater\formater.c" "/Fo$Out\formater.obj" "/Fe$Out\formater.exe" /link /guard:cf /subsystem:windows /manifest:embed "/manifestinput:$formater\formater.manifest" /manifestuac:no `
    "/LIBPATH:$msvc\lib\x64" "/LIBPATH:$kit\Lib\$ver\ucrt\x64" "/LIBPATH:$kit\Lib\$ver\um\x64" kernel32.lib user32.lib gdi32.lib advapi32.lib shell32.lib comctl32.lib | Where-Object { $_ -match 'error|warning' }
if ($LASTEXITCODE) { throw 'Compilation impossible : formater.exe' }
Get-Item "$Out\*.exe", "$Out\*.dll" | Select-Object Name, Length
