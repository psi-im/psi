param(
    [Parameter(Mandatory = $true)]
    [string]$Installer,
    [switch]$PsiPlus
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# Loader error dialogs must not hang an unattended CI runner.
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class PsiSmokeErrorMode {
    [DllImport("kernel32.dll")]
    public static extern uint SetErrorMode(uint flags);
}
'@
[void][PsiSmokeErrorMode]::SetErrorMode(0x0001 -bor 0x0002)

$installerPath = (Resolve-Path $Installer).Path
$installDir = Join-Path $env:RUNNER_TEMP ("psi-smoke-" + [guid]::NewGuid().ToString('N'))
$psi = $null

try {
    Write-Host "Installing NSIS package into: $installDir"
    # NSIS requires /D= to be the LAST argument and unquoted.
    $install = Start-Process -FilePath $installerPath -ArgumentList @('/S', "/D=$installDir") -Wait -PassThru
    if ($install.ExitCode -ne 0) {
        throw "NSIS installer failed with exit code $($install.ExitCode)"
    }

    $launcher = Join-Path $installDir 'PsiLauncher.exe'
    $brand = if ($PsiPlus) { 'Psi+' } else { 'Psi' }
    $progId = if ($PsiPlus) { 'PsiPlus.XMPP' } else { 'Psi.XMPP' }
    $software = 'HKCU:\Software'
    $caps = (Get-Item "$software\RegisteredApplications").GetValue($brand)
    if ($caps -ne "Software\psi-im.org\$brand\Capabilities" -or
        (Get-Item "HKCU:\$caps\URLAssociations").GetValue('xmpp') -ne $progId) {
        throw "Missing XMPP capability for $brand"
    }
    $command = (Get-Item "$software\Classes\$progId\shell\open\command").GetValue('')
    if ($command -ne ('"{0}" --uri="%1"' -f $launcher)) { throw "Unexpected XMPP handler: $command" }
    $identity = (Get-Content (Join-Path $installDir 'current.version') -Raw).Trim()
    $runtime = Join-Path $installDir "versions/$identity/Psi/bin"
    $processName = if ($PsiPlus) { 'psi-plus' } else { 'psi' }
    $exe = Join-Path $runtime "$processName.exe"
    $required = @("$processName.exe", 'Qt6Core.dll', 'PsiUpdater.exe')
    if ($PsiPlus) {
        if ($identity -cne "$(git rev-list --count HEAD)-$(git rev-parse HEAD)") { throw 'Wrong nightly identity' }
        $required += @('PLUGINS-MANIFEST.json', 'plugins/mediaplugin.dll')
    }

    foreach ($name in $required) {
        $path = Join-Path $runtime $name
        if (-not (Test-Path $path -PathType Leaf)) {
            throw "Installed package is missing $name"
        }
        Write-Host ("{0}: {1}" -f $name,
            [System.Diagnostics.FileVersionInfo]::GetVersionInfo($path).FileVersion)
    }

    foreach ($obsolete in @('Qt6WebEngineCore.dll', 'Qt6WebEngineWidgets.dll')) {
        if (Test-Path (Join-Path $runtime $obsolete)) {
            throw "Windows installer unexpectedly contains $obsolete"
        }
    }

    $buildInfo = Join-Path $runtime 'BUILD-INFO.txt'
    if (-not (Test-Path $buildInfo)) {
        throw 'Installed package is missing BUILD-INFO.txt'
    }
    if ((Get-Content $buildInfo -Raw) -notmatch "(?m)^Chat rendering: Native\r?$") {
        throw "Installed package does not report Chat rendering: Native"
    }

    Write-Host "Launching installed Psi (without SDK or build-tree DLLs)"
    $oldPath = $env:PATH
    try {
        # Avoid accidentally resolving DLLs against the runner's Qt and SDK paths.
        $env:PATH = "$env:SystemRoot\system32;$env:SystemRoot;$env:SystemRoot\System32\Wbem"
        $launch = Start-Process -FilePath $launcher -WorkingDirectory $installDir -PassThru
        if (-not $launch.WaitForExit(15000)) { throw "Launcher timed out" }
        if ($launch.ExitCode -ne 0) { throw "Launcher failed: $($launch.ExitCode)" }
        $psi = Get-Process $processName -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe } | Select-Object -First 1
        if (-not $psi) { throw "Launcher did not start the expected runtime: $exe" }

        if ($psi.WaitForExit(12000)) {
            $status = [int64]$psi.ExitCode
            $hex = ([uint32]($status -band 0xffffffffL)).ToString('X8')
            if ($status -ne 0) {
                throw "Installed psi.exe failed to start: exit $status (0x$hex). 0xC0000139 means a missing DLL entry point."
            }
            Write-Host 'Installed Psi exited cleanly (0).'
        } else {
            Write-Host 'Installed Psi is still running after 12 seconds: loader/startup passed.'
        }
    } finally {
        $env:PATH = $oldPath
    }
} finally {
    if ($null -ne $psi) {
        try {
            $psi.Refresh()
            if (-not $psi.HasExited) {
                Stop-Process -Id $psi.Id -Force -ErrorAction SilentlyContinue
                $psi.WaitForExit(5000) | Out-Null
            }
        } catch { Write-Warning "Psi cleanup: $_" }
    }
    $uninstaller = Join-Path $installDir 'uninstall.exe'
    if (Test-Path $uninstaller) {
        try {
            $uninstall = Start-Process -FilePath $uninstaller -ArgumentList '/S' -PassThru
            if (-not $uninstall.WaitForExit(60000)) {
                Stop-Process -Id $uninstall.Id -Force -ErrorAction SilentlyContinue
                Write-Warning 'Silent uninstaller timed out'
            } elseif ($uninstall.ExitCode -ne 0) {
                Write-Warning "Uninstaller exited with $($uninstall.ExitCode)"
            }
        } catch { Write-Warning "Uninstaller cleanup: $_" }
    }
}
