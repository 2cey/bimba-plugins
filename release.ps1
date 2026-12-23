# Makes a release:   powershell -ExecutionPolicy Bypass -File release.ps1 1.0.1
# And uploads it:    powershell -ExecutionPolicy Bypass -File release.ps1 1.0.1 -Publish
# Every installed copy with automatic updates installs a published release by itself.
param(
    [Parameter(Mandatory = $true)][version]$Version,
    [switch]$Publish
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$dist = Join-Path $root 'dist'
$repo = '2cey/bimba-plugins'
New-Item -ItemType Directory -Force $dist | Out-Null

# The signing key never leaves this PC. Back it up: without it, installed copies reject new releases.
$privateKey = Join-Path $env:USERPROFILE '.bimbatune-signing\private-key.xml'
$publicKey = Join-Path $root 'installer\public-key.xml'
$rsa = New-Object Security.Cryptography.RSACryptoServiceProvider 3072
$rsa.PersistKeyInCsp = $false
if (Test-Path $privateKey) {
    $rsa.FromXmlString((Get-Content $privateKey -Raw))
} else {
    if (Test-Path $publicKey) { throw "Signing key missing: restore $privateKey from your backup." }
    New-Item -ItemType Directory -Force (Split-Path $privateKey) | Out-Null
    Set-Content $privateKey $rsa.ToXmlString($true) -Encoding ascii
    "New signing key: $privateKey (back it up)"
}
Set-Content $publicKey $rsa.ToXmlString($false) -Encoding ascii

$cmakeFile = Join-Path $root 'CMakeLists.txt'
$text = [IO.File]::ReadAllText($cmakeFile) -replace 'project\(BimbaTune VERSION [\d.]+', "project(BimbaTune VERSION $Version"
[IO.File]::WriteAllText($cmakeFile, $text)

powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'build.ps1')
if ($LASTEXITCODE) { throw 'Build or tests failed: nothing released.' }

# Licence notices of the libraries built into the plugins.
$modules = Join-Path $root 'build\_deps\juce-src\modules'
$licences = 'juce_audio_processors_headless\format_types\VST3_SDK\LICENSE.txt', 'juce_audio_formats\codecs\flac\Flac Licence.txt',
    'juce_audio_formats\codecs\oggvorbis\Ogg Vorbis Licence.txt', 'juce_core\zip\zlib\LICENSE', 'juce_graphics\image_formats\pnglib\LICENSE',
    'juce_graphics\image_formats\jpglib\README', 'juce_graphics\fonts\harfbuzz\COPYING', 'juce_graphics\unicode\sheenbidi\LICENSE'
$notices = @('Bimba-Tune, Bimba-Key and Bimba-Tone are built with JUCE (https://juce.com) and the libraries below.',
    'This software is based in part on the work of the Independent JPEG Group.', 'VST is a trademark of Steinberg Media Technologies GmbH.')
foreach ($file in $licences) { $notices += "`r`n===== $file =====`r`n" + (Get-Content (Join-Path $modules $file) -Raw) }
Set-Content (Join-Path $dist 'NOTICES.txt') $notices -Encoding utf8

$iscc = "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 not found' }
& $iscc /Qp "/DVersion=$Version" (Join-Path $root 'installer\bimba.iss')
if ($LASTEXITCODE) { throw 'Installer build failed' }

$setup = Join-Path $dist 'Bimba-Setup.exe'
$manifest = [Text.Encoding]::UTF8.GetBytes((@{ version = "$Version"; sha256 = (Get-FileHash $setup -Algorithm SHA256).Hash } | ConvertTo-Json -Compress))
[IO.File]::WriteAllBytes((Join-Path $dist 'update.json'), $manifest)
[IO.File]::WriteAllBytes((Join-Path $dist 'update.sig'), $rsa.SignData($manifest, 'SHA256'))
"Built $setup, version $Version"

if ($Publish) {
    gh release create "v$Version" $setup (Join-Path $dist 'update.json') (Join-Path $dist 'update.sig') --repo $repo `
        --title "Bimba Plugins $Version" --notes "Download Bimba-Setup.exe and run it. Bimba-Tune, Bimba-Key and Bimba-Tone, VST3 for Windows 64-bit. Bimba-Tune now has a vocal chain in place of Ref Sound; it starts at 100%, set VOCAL CHAIN to 0% for plain hard tune."
    if ($LASTEXITCODE) { throw 'Upload failed' }
}
