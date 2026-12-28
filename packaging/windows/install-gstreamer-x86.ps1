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
foreach ($name in $files.Keys) {
    $path = Get-VerifiedDownload -Uri "$base/$name" -Target "$Root/installers/$name" -Sha256 $files[$name]
    $proc = Start-Process msiexec.exe -ArgumentList @('/a', "`"$path`"", '/qn',
        "TARGETDIR=`"$Root/extracted`"") -Wait -PassThru
    if ($proc.ExitCode -notin @(0, 3010)) { throw "Cannot extract $name ($($proc.ExitCode))" }
}
'installers_verified=true' >> $env:GITHUB_OUTPUT
$pc = @(Get-ChildItem "$Root/extracted" -Filter gstreamer-1.0.pc -Recurse -File)
if ($pc.Count -ne 1) { throw 'Expected one x86 SDK' }
$sdk = $pc[0].Directory.Parent.Parent.FullName
"GSTREAMER_1_0_ROOT_MSVC_X86=$sdk" >> $env:GITHUB_ENV
"$sdk/bin" >> $env:GITHUB_PATH
