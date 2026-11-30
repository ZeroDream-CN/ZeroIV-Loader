param(
    [switch]$En,
    [switch]$Once,
    [switch]$Fast
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $Root 'BUILD'
New-Item -ItemType Directory -Force $BuildDir | Out-Null

$vcvars = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found at $vcvars"
}

$exe = Join-Path $BuildDir 'progress_ui_preview.exe'
$src1 = Join-Path $Root 'scratch\progress_ui_preview.cpp'
$src2 = Join-Path $Root 'src\utils\progress_ui.cpp'
$inc = Join-Path $Root 'src'
$incMh = Join-Path $Root 'src\vendor\minhook\include'

$compileCmd = "`"$vcvars`" >nul && cl /nologo /EHsc /std:c++20 /utf-8 /I`"$inc`" /I`"$incMh`" `"$src1`" `"$src2`" user32.lib gdi32.lib /Fe:`"$exe`" /Fo:`"$BuildDir\\`""
cmd /c $compileCmd
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$argsList = @()
if ($En) { $argsList += '--en' }
if ($Once) { $argsList += '--once' }
if ($Fast) { $argsList += '--fast' }

& $exe @argsList
