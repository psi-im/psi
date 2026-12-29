param([Parameter(Mandatory)] [string]$Root)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/../../external/psimedia/ci/windows/download-verified.ps1"
$base = 'https://gstreamer.freedesktop.org/pkg/windows/1.24.13/msvc'
$files = [ordered]@{
    'gstreamer-1.0-msvc-x86-1.24.13.msi' = '5961505be436199532599c2041193ca534aae60ec55199747a7ce22e20ebdeb6'
    'gstreamer-1.0-devel-msvc-x86-1.24.13.msi' = '2de4255076e38a5996d4a7156a4ded01c39429e06ea36dc89cb4cf47084d5aa3'
}
New-Item -ItemType Directory -Force "$Root/installers" | Out-Null
$Root = (Resolve-Path -LiteralPath $Root).Path
$prefix = Join-Path $Root 'extracted'
$cache = Join-Path $Root 'installers'
foreach ($name in $files.Keys) {
    Get-VerifiedDownload -Uri "$base/$name" -Target (Join-Path $cache $name) -Sha256 $files[$name] | Out-Null
}
'installers_verified=true' >> $env:GITHUB_OUTPUT
foreach ($name in $files.Keys) {
    $path = (Resolve-Path -LiteralPath (Join-Path $cache $name)).Path
    $log = Join-Path $Root "$name.log"
    $proc = Start-Process msiexec.exe -ArgumentList @('/a', "`"$path`"", '/qn',
        "TARGETDIR=`"$prefix`"", '/L*v', "`"$log`"") -Wait -PassThru
    if ($proc.ExitCode -notin @(0, 3010)) {
        if (Test-Path $log) { Get-Content $log -Tail 30 }
        throw "Cannot extract $name ($($proc.ExitCode))"
    }
}
$pc = @(Get-ChildItem $prefix -Filter gstreamer-1.0.pc -Recurse -File)
if ($pc.Count -ne 1) { throw 'Expected one x86 SDK' }
$sdk = $pc[0].Directory.Parent.Parent.FullName
"GSTREAMER_1_0_ROOT_MSVC_X86=$sdk" >> $env:GITHUB_ENV
"$sdk/bin" >> $env:GITHUB_PATH
