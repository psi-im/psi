param(
    [Parameter(Mandatory=$true)][string]$Launcher,
    [Parameter(Mandatory=$true)][string]$Updater,
    [Parameter(Mandatory=$true)][string]$Probe
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$root = Join-Path $env:RUNNER_TEMP ("psi-switch-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
function Assert-Pointer([string]$File, [string]$Value) {
    $actual = (Get-Content (Join-Path $root $File) -Raw).Trim()
    if ($actual -cne $Value) { throw "Expected ${File}=$Value, got $actual" }
}
function Wait-Observed([string]$Value) {
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    do {
        $path = Join-Path $root 'observed.version'
        if ((Test-Path $path) -and (Get-Content $path -Raw).Trim() -eq $Value) { return }
        Start-Sleep -Milliseconds 150
    } while ([DateTime]::UtcNow -lt $deadline)
    throw "Launcher did not execute version $Value"
}
function Switch-Version([string]$Version, [int]$Expected) {
    # Hold a real process open, then exit it: the switcher must wait for it.
    $wait = Start-Process powershell.exe -ArgumentList '-NoProfile -Command "Start-Sleep -Seconds 3"' -PassThru
    $helper = Join-Path $root "versions/$Version/Psi/bin/PsiUpdater.exe"
    $process = Start-Process $helper -ArgumentList @('--root', ('"' + $root + '"'),
        '--target', $Version, '--wait-pid', $wait.Id, '--profile', 'Synthetic') -PassThru
    if (-not $process.WaitForExit(150000)) { Stop-Process -Id $process.Id -Force; throw 'Updater timed out' }
    if ($process.ExitCode -ne $Expected) { throw "Updater exited $($process.ExitCode), expected $Expected" }
}
try {
    Copy-Item $Launcher (Join-Path $root 'PsiLauncher.exe')
    foreach ($version in @('8.0', '8.1', '8.2')) {
        $bin = Join-Path $root "versions/$version/Psi/bin"
        New-Item -ItemType Directory -Force -Path $bin | Out-Null
        Copy-Item $Probe (Join-Path $bin 'psi.exe')
        Copy-Item $Updater (Join-Path $bin 'PsiUpdater.exe')
    }
    Set-Content (Join-Path $root 'current.version') '8.0' -Encoding ascii
    $shell = New-Object -ComObject WScript.Shell
    $link = Join-Path $root 'Psi.lnk'
    $shortcut = $shell.CreateShortcut($link)
    $shortcut.TargetPath = Join-Path $root 'PsiLauncher.exe'
    $shortcut.Save()
    $stamp = Start-Process $shortcut.TargetPath -ArgumentList @('--set-shortcut-app-id', ('"' + $link + '"')) -Wait -PassThru
    if ($stamp.ExitCode -ne 0) { throw "Could not stamp the real ShellLink: $($stamp.ExitCode)" }
    $shortcutHash = (Get-FileHash $link -Algorithm SHA256).Hash

    Start-Process $link
    Wait-Observed '8.0'
    Switch-Version '8.1' 0
    Assert-Pointer 'previous.version' '8.0'
    Assert-Pointer 'current.version' '8.1'
    Remove-Item (Join-Path $root 'observed.version')
    Start-Process $link
    Wait-Observed '8.1'
    # A stale pinned runtime path must go through the stable launcher.
    Remove-Item (Join-Path $root 'observed.version')
    Start-Process (Join-Path $root 'versions/8.0/Psi/bin/psi.exe')
    Wait-Observed '8.1'

    # A failed new process must restore the old pointer and restart it.
    New-Item -ItemType File (Join-Path $root 'versions/8.2/Psi/bin/broken.flag') | Out-Null
    Switch-Version '8.2' 16
    Assert-Pointer 'current.version' '8.1'
    Assert-Pointer 'failed.version' '8.2'
    Wait-Observed '8.1'

    # Simulate power loss after switching current.version but before health confirmation.
    Set-Content (Join-Path $root 'current.version') '8.2' -Encoding ascii
    Set-Content (Join-Path $root 'pending.version') '8.2' -Encoding ascii
    Remove-Item (Join-Path $root 'observed.version')
    Start-Process $link
    Wait-Observed '8.1'
    Assert-Pointer 'current.version' '8.1'
    if (Test-Path (Join-Path $root 'pending.version')) { throw 'Pending transaction was not cleared' }
    if ((Get-FileHash $link -Algorithm SHA256).Hash -ne $shortcutHash) { throw 'Update changed the pinned shortcut' }
    Write-Host 'Launcher, same ShellLink, stale-runtime routing, switch, rollback and interruption recovery passed.'
} finally {
    Start-Sleep -Milliseconds 500
    Remove-Item $root -Recurse -Force
}
