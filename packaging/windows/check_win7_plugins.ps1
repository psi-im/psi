param(
    [ValidateSet("x64", "x86")] [string]$Arch = "x64",
    [Parameter(Mandatory)] [string]$Stage,
    [Parameter(Mandatory)] [string]$Artifacts
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$plugins = @(Get-ChildItem "$Stage/plugins" -Filter '*.dll' -File)
$names = $plugins | ForEach-Object { $_.BaseName -replace '^lib', '' }
# Validate the official set by name so an unrelated DLL cannot hide a missing plugin.
$requiredPlugins = @(
    'attentionplugin', 'autoreplyplugin', 'battleshipgameplugin', 'birthdayreminderplugin',
    'chessplugin', 'cleanerplugin', 'clientcapabilitiesplugin', 'clientswitcherplugin',
    'conferenceloggerplugin', 'contentdownloaderplugin', 'enummessagesplugin', 'extendedmenuplugin',
    'extendedoptionsplugin', 'gomokugameplugin', 'imageplugin', 'imagepreviewplugin',
    'jabberdiskplugin', 'mediaplugin', 'messagefilterplugin', 'openpgpplugin',
    'otrplugin', 'pepchangenotifyplugin', 'qipxstatusesplugin', 'seasonalsnowplugin',
    'skinsplugin', 'stopspamplugin', 'storagenotesplugin', 'translateplugin',
    'videostatusplugin', 'watcherplugin'
)
foreach ($required in $requiredPlugins) {
    if ($required -notin $names) { throw "Missing Win7 plugin $required" }
}
if ('historykeeperplugin' -in $names) { throw "Unexpected retired HistoryKeeper plugin" }
$files = @($plugins) + @(Get-ChildItem "$Stage/gstreamer-1.0" -Filter '*.dll' -File) +
    @(Get-ChildItem "$Stage" -Filter '*.dll' -File) + @(Get-Item "$Stage/gstreamer-runtime.txt")
$root = (Resolve-Path $Stage).Path
foreach ($pattern in "*-win7-$Arch.zip", "*-win7-$Arch-setup.exe") {
    $packages = @(Get-ChildItem $Artifacts -Filter $pattern -File)
    if ($packages.Count -ne 1) { throw "Expected one package matching $pattern" }
    $dest = Join-Path $env:RUNNER_TEMP ([guid]::NewGuid().ToString())
    try {
        & 7z x -y "-o$dest" $packages[0].FullName
        if ($LASTEXITCODE) { throw "Cannot unpack $pattern" }
        foreach ($file in $files) {
            $relative = [IO.Path]::GetRelativePath($root, $file.FullName)
            $copy = Join-Path $dest $relative
            if ((Get-FileHash -LiteralPath $copy).Hash -ne (Get-FileHash -LiteralPath $file.FullName).Hash) {
                throw "$relative differs from the staged file in $pattern"
            }
        }
        Write-Host "Verified $($plugins.Count) Psi plugins and their runtime in $pattern"
    } finally {
        if (Test-Path $dest) { Remove-Item -LiteralPath $dest -Recurse -Force }
    }
}
