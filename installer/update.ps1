# Keeps the Bimba plugins current. Runs as SYSTEM from Program Files and installs only releases
# signed with the publisher's key. -Source, -Installed, -Vst3Dir and -CheckOnly are for testing.
param(
    [switch]$Register,
    [switch]$Unregister,
    [switch]$CheckOnly,
    [string]$Source = 'https://github.com/2cey/bimba-plugins/releases/latest/download',
    [string]$Installed,
    [string]$Vst3Dir = "$env:CommonProgramW6432\VST3"
)
$ErrorActionPreference = 'Stop'
$task = 'Bimba Plugins Update'
$here = Split-Path -Parent $PSCommandPath

if ($Register) {
    if (Get-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue) { return } # may be the one running us
    $action = New-ScheduledTaskAction -Execute "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" `
        -Argument "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    $triggers = (New-ScheduledTaskTrigger -AtStartup),
        (New-ScheduledTaskTrigger -Once -At (Get-Date).AddMinutes(10) -RepetitionInterval (New-TimeSpan -Hours 4))
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable `
        -ExecutionTimeLimit (New-TimeSpan -Minutes 30)
    $system = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
    Register-ScheduledTask -TaskName $task -Action $action -Trigger $triggers -Principal $system -Settings $settings | Out-Null
    return
}
if ($Unregister) {
    Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction SilentlyContinue
    return
}

function Write-Note($text) {
    Write-Output $text
    $log = Join-Path $here 'update.log'
    try {
        if ((Test-Path $log) -and (Get-Item $log).Length -gt 100KB) { Remove-Item $log }
        Add-Content $log ("{0:yyyy-MM-dd HH:mm}  {1}" -f (Get-Date), $text)
    } catch {} # not writable when tested without admin rights
}

try {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $web = New-Object Net.WebClient
    $manifest = $web.DownloadData("$Source/update.json")
    $signature = $web.DownloadData("$Source/update.sig")

    $rsa = New-Object Security.Cryptography.RSACryptoServiceProvider
    $rsa.PersistKeyInCsp = $false
    $rsa.FromXmlString((Get-Content (Join-Path $here 'public-key.xml') -Raw))
    if (-not $rsa.VerifyData($manifest, 'SHA256', $signature)) { throw 'signature does not match: release ignored' }
    $release = [Text.Encoding]::UTF8.GetString($manifest) | ConvertFrom-Json

    if (-not $Installed) {
        $key = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{8F3B6C1E-5A2D-4E7B-9C41-6D1AB1BA0001}_is1'
        $Installed = (Get-ItemProperty $key).DisplayVersion
    }
    if ([version]$release.version -le [version]$Installed) { return }

    # Music software holds a loaded plugin open: leave it alone and try again later.
    foreach ($name in 'Bimba-Tune', 'Bimba-Key', 'Bimba-Tone') {
        $dll = Join-Path $Vst3Dir "$name.vst3\Contents\x86_64-win\$name.vst3"
        if (Test-Path $dll) {
            try { [IO.File]::Open($dll, 'Open', 'ReadWrite', 'None').Close() }
            catch { Write-Note "$name is in use: version $($release.version) waits"; return }
        }
    }
    if ($CheckOnly) { Write-Note "would install version $($release.version)"; return }

    $setup = Join-Path $here 'Bimba-Setup-update.exe' # inside Program Files, so only admins can swap it
    $web.DownloadFile("$Source/Bimba-Setup.exe", $setup)
    try {
        if ((Get-FileHash $setup -Algorithm SHA256).Hash -ne $release.sha256) { throw 'installer does not match the signed release' }
        $run = Start-Process $setup -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART' -PassThru -Wait
        Write-Note "installed version $($release.version), setup exit $($run.ExitCode)"
    } finally {
        Remove-Item $setup -ErrorAction SilentlyContinue
    }
} catch {
    Write-Note "update check failed: $($_.Exception.Message)"
}
