# One command build + test:  powershell -ExecutionPolicy Bypass -File build.ps1
$ErrorActionPreference = 'Stop'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio C++ tools not found' }
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) { $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' }
$root = $PSScriptRoot
& $cmake -S $root -B "$root\build" -A x64
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& $cmake --build "$root\build" --config Release --parallel
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& "$root\build\Release\bimbatests.exe"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& "$root\build\Release\plugintests.exe"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& "$root\build\Release\keytests.exe"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& "$root\build\Release\tonetests.exe"
exit $LASTEXITCODE
