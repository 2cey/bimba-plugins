# Checks the updater against the built release in dist/. Installs nothing.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$work = Join-Path $env:TEMP "bimba-updater-test-$PID"
$app = "$work\app"; $release = "$work\release"; $vst3 = "$work\vst3"
New-Item -ItemType Directory -Force $app, $release, "$vst3\Bimba-Tune.vst3\Contents\x86_64-win" | Out-Null
Copy-Item "$root\installer\update.ps1", "$root\installer\public-key.xml" $app
Set-Content "$vst3\Bimba-Tune.vst3\Contents\x86_64-win\Bimba-Tune.vst3" 'stand-in'
$failures = 0

function Reset-Release { Copy-Item "$root\dist\update.json", "$root\dist\update.sig", "$root\dist\Bimba-Setup.exe" $release -Force }
function Test-Case($name, $want, $installed, [switch]$Real) {
    $options = @('-Source', $release, '-Installed', $installed, '-Vst3Dir', $vst3)
    if (-not $Real) { $options += '-CheckOnly' }
    $got = (powershell -NoProfile -ExecutionPolicy Bypass -File "$app\update.ps1" @options) -join ' '
    $ok = if ($want) { $got -match $want } else { -not $got }
    "[{0}] {1}: {2}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $name, $got
    if (-not $ok) { $script:failures++ }
}

Reset-Release
Test-Case 'a newer signed release is taken' 'would install version' '0.9.0'
Test-Case 'the same version is left alone' $null (Get-Content "$release\update.json" -Raw | ConvertFrom-Json).version
Test-Case 'an older release is never installed' $null '99.0.0'

$held = [IO.File]::Open("$vst3\Bimba-Tune.vst3\Contents\x86_64-win\Bimba-Tune.vst3", 'Open', 'Read', 'Read')
Test-Case 'waits while a plugin is loaded' 'is in use' '0.9.0'
$held.Close()

(Get-Content "$release\update.json" -Raw) -replace '"version":"[\d.]+"', '"version":"9.9.9"' | Set-Content "$release\update.json" -NoNewline
Test-Case 'an edited release is refused' 'signature does not match' '0.9.0'

Reset-Release
$other = New-Object Security.Cryptography.RSACryptoServiceProvider 3072
$other.PersistKeyInCsp = $false
[IO.File]::WriteAllBytes("$release\update.sig", $other.SignData([IO.File]::ReadAllBytes("$release\update.json"), 'SHA256'))
Test-Case 'a release signed with another key is refused' 'signature does not match' '0.9.0'

Reset-Release
Set-Content "$release\Bimba-Setup.exe" 'not the installer'
Test-Case 'a swapped installer is never run' 'does not match the signed release' '0.9.0' -Real

Remove-Item $work -Recurse -Force
"$failures failure(s)"
exit $failures
