$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
. (Join-Path $root 'packaging/windows/invoke_checked.ps1')

# Exercise the real release-only CMake script-mode invocation on every MSVC
# run, before any expensive dependency setup or Qt compilation.
Invoke-Checked cmake @('-DPSI_RELEASE_VERSION=1.6_rc1', '-P',
    (Join-Path $root 'cmake/modules/psi-release-version.cmake'))

# Common-parameter spellings, argument boundaries and an embedded space
# must survive the wrapper verbatim.
$nativeArgs = @('-P', '-E', '-Debug', '-PipelineVariable', '-FilePath',
    '--target', 'target one', 'target-two')
$json = Invoke-Checked python (@('-c', 'import json, sys; print(json.dumps(sys.argv[1:]))') + $nativeArgs)
$actual = @($json | ConvertFrom-Json)
if ($actual.Count -ne $nativeArgs.Count) { throw 'Native argument count changed' }
for ($i = 0; $i -lt $nativeArgs.Count; ++$i) {
    if ($actual[$i] -cne $nativeArgs[$i]) { throw "Native argument $i changed" }
}
$failed = $false
try {
    Invoke-Checked python @('-c', 'import sys; sys.exit(7)')
} catch {
    if ($_.Exception.Message -notmatch 'exit code 7') { throw }
    $failed = $true
}
if (-not $failed) { throw 'Native failure was ignored' }
# Reset the expected nonzero native exit status: GitHub's pwsh wrapper exits
# with LASTEXITCODE after the script.
Invoke-Checked cmake @('--version') | Out-Null
Write-Host 'Native packaging argument regression passed'
