param(
    [Parameter(Mandatory = $true)]
    [string]$SdkDir,

    [Parameter(Mandatory = $true)]
    [string]$OutputDir,

    [string]$ReleaseVersion = '',

    [switch]$PsiPlus,
    [switch]$BuildOnly,

    [switch]$RunTests
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

. (Join-Path $PSScriptRoot 'invoke_checked.ps1')

if ($PsiPlus -and ($ReleaseVersion -or $BuildOnly)) {
    throw 'Psi+ packaging cannot override the Git version or use build-only mode'
}
if ($ReleaseVersion) {
    Invoke-Checked cmake @("-DPSI_RELEASE_VERSION=$ReleaseVersion", '-P', 'cmake/modules/psi-release-version.cmake')
}

$sourceDir = (Get-Location).Path
$sdkDir = (Resolve-Path $SdkDir).Path
New-Item -ItemType Directory -Force $OutputDir | Out-Null
$outputDir = (Resolve-Path $OutputDir).Path

$ccache = (Get-Command ccache.exe -ErrorAction Stop).Source
$ccacheDir = Join-Path $sourceDir '.ccache'
New-Item -ItemType Directory -Force $ccacheDir | Out-Null
$env:CCACHE_DIR = $ccacheDir
Invoke-Checked $ccache @('--max-size=1G')
Invoke-Checked $ccache @('--zero-stats')

$buildDir = Join-Path $sourceDir 'build-msvc-modern'
$stageDir = Join-Path $sourceDir 'package-msvc-modern'
$l10nDir = Join-Path $sourceDir '.packaging-psi-l10n-msvc-modern'
$report = Join-Path $outputDir 'dependencies-modern.txt'

Remove-Item $buildDir, $stageDir, $l10nDir -Recurse -Force -ErrorAction SilentlyContinue

# Psi translations live in psi-l10n. Keep the release package independent of
# whatever translation checkout happens to exist in the source workspace.
if (-not $env:PSI_L10N_REF -or $env:PSI_L10N_REF -notmatch '^[a-f0-9]{40}$') {
    throw 'Expected an exact Psi translations SHA from dependencies.lock.json'
}
# Fetch only the locked revision, not the default branch first. Retry
# transient network failures without changing the pinned source.
Invoke-Checked git @('init', '--quiet', $l10nDir)
Invoke-Checked git @('-C', $l10nDir, 'remote', 'add', 'origin', 'https://github.com/psi-im/psi-l10n.git')
for ($attempt = 1; $attempt -le 3; $attempt++) {
    try {
        Invoke-Checked git @('-C', $l10nDir, '-c', 'http.lowSpeedLimit=1024', '-c', 'http.lowSpeedTime=60',
            'fetch', '--no-tags', '--depth', '1', 'origin', $env:PSI_L10N_REF)
        break
    } catch {
        if ($attempt -eq 3) { throw }
        Write-Warning "Fetching locked translations failed (attempt $attempt/3); retrying"
        Start-Sleep -Seconds (5 * $attempt)
    }
}
Invoke-Checked git @('-C', $l10nDir, 'checkout', '--detach', 'FETCH_HEAD')
$l10nRevision = (git -C $l10nDir rev-parse HEAD).Trim()
if ($l10nRevision -ne $env:PSI_L10N_REF) { throw 'Psi translations checkout differs from lock' }

$qtKeychainDir = Join-Path $sdkDir 'lib\cmake\Qt6Keychain'
if (-not (Test-Path (Join-Path $qtKeychainDir 'Qt6KeychainConfig.cmake'))) {
    throw "Qt6Keychain SDK is missing: $qtKeychainDir"
}
# Psi and its dynamically loaded plugins (OTR) must share one QCA instance,
# so QCA comes from the SDK as a shared library, never bundled into Psi.
$qcaDir = Join-Path $sdkDir 'lib\cmake\Qca3-qt6'
if (-not (Test-Path (Join-Path $qcaDir 'Qca3-qt6Config.cmake'))) {
    throw "Shared QCA SDK is missing: $qcaDir"
}
$qcaPluginPath = Join-Path $sdkDir 'lib\qca3-qt6'

$updatePublicKey = Join-Path $sourceDir 'packaging/windows/keys/update-public.pem'
if (-not (Test-Path -LiteralPath $updatePublicKey -PathType Leaf)) { throw 'Pinned Windows update public key is missing' }
$configureLog = Join-Path $outputDir 'configure-modern.log'
$configureArgs = @(
    '-S', '.',
    '-B', $buildDir,
    '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release',
    '-DUSE_CRASH=ON',
    "-DCMAKE_INSTALL_PREFIX=$stageDir",
    "-DCMAKE_PREFIX_PATH=$sdkDir;$env:QT_ROOT_DIR",
    "-DSDK_PATH=$sdkDir",
    "-DPSI_WINDOWS_RUNTIME_SDK=$sdkDir",
    "-DPSI_WINDOWS_QT_ROOT=$env:QT_ROOT_DIR",
    "-DPSI_WINDOWS_DEPENDENCY_REPORT=$report",
    "-DQt6Keychain_DIR=$qtKeychainDir",
    "-DQca3-qt6_DIR=$qcaDir",
    "-DTRANSLATIONS_DIR=$l10nDir\translations",
    '-DCMAKE_C_FLAGS=/D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00',
    '-DCMAKE_CXX_FLAGS=/D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 /Z7',
    '-DQT_DEFAULT_MAJOR_VERSION=6',
    '-DUSE_QT6=ON',
    '-DUSE_MXE=OFF',
    '-DUSE_CCACHE=OFF',
    '-DCMAKE_C_COMPILER_LAUNCHER=ccache',
    '-DCMAKE_CXX_COMPILER_LAUNCHER=ccache',
    '-DBUNDLED_IRIS=ON',
    '-DBUNDLED_IRIS_ALL=OFF',
    '-DIRIS_BUNDLED_QCA=OFF',
    '-DIRIS_SYSTEM_QCA=3',
    # Not in the MSVC SDK and not shared with plugins: keep them in Iris.
    '-DIRIS_BUNDLED_USRSCTP=ON',
    '-DIRIS_BUNDLED_OMEMO_C=ON',
    '-DENABLE_OMEMO=ON', '-DPSI_REQUIRE_PQOMEMO=ON',
    "-DPQOmemo_DIR=$sourceDir/pqomemo-sdk/lib/cmake/PQOmemo",
    '-DUSE_HUNSPELL=ON',
    '-DUSE_KEYCHAIN=ON',
    '-DBUNDLED_KEYCHAIN=OFF',
    "-DOPENSSL_ROOT_DIR=$sdkDir",
    '-DOPENSSL_USE_STATIC_LIBS=OFF',
    "-DHUNSPELL_ROOT=$sdkDir",
    "-DMINIZIP_ROOT=$sdkDir",
    '-DBUILD_TESTING=OFF',
    '-DENABLE_PLUGINS=OFF',
    '-DBUILD_PSIMEDIA=OFF',
    '-DONLY_BINARY=OFF',
    '-DINSTALL_EXTRA_FILES=ON'
)

if ($PsiPlus) {
    if ((git rev-parse --is-shallow-repository) -ne 'false') { throw 'Nightly builds require full history' }
    $installId = "$(git rev-list --count HEAD)-$(git rev-parse HEAD)"
    $configureArgs += @('-DPSI_PLUS=ON', "-DPSI_INSTALL_ID=$installId")
} else {
    $configureArgs += @('-DPSI_PLUS=OFF')
}
$configureArgs += @('-DPSI_WINDOWS_AUTO_UPDATE=ON', "-DPSI_UPDATE_VERIFY_KEY_FILE=$updatePublicKey")

# This profile builds directly from Git, not a source export. A requested
# release may not be tagged yet, so pass its validated explicit version.
if ($ReleaseVersion) {
    $configureArgs += @("-DPSI_VERSION=$ReleaseVersion", "-DPSI_INSTALL_ID=$ReleaseVersion")
}

& cmake @configureArgs 2>&1 | Tee-Object -FilePath $configureLog
if ($LASTEXITCODE -ne 0) {
    throw "CMake configure failed with exit code $LASTEXITCODE"
}

$trustHeader = Join-Path $buildDir 'src/UpdateTrustConfig.h'
$trustText = (Get-Content -LiteralPath $trustHeader -Raw).Replace("`r`n", "`n")
$keyText = (Get-Content -LiteralPath $updatePublicKey -Raw).Replace("`r`n", "`n").Trim()
if (-not $trustText.Contains('signaturesRequired = 1 != 0;') -or -not $trustText.Contains($keyText)) {
    throw 'Official Windows build does not require the pinned update signature'
}

$configureText = Get-Content $configureLog -Raw
foreach ($required in @(
    'QCA: selected system QCA 3',
    'Psi SDK Found at',
    'Qt6 found'
)) {
    if ($configureText -notmatch [regex]::Escape($required)) {
        throw "Expected configure marker was not found: $required"
    }
}
$cacheText = Get-Content (Join-Path $buildDir 'CMakeCache.txt') -Raw
foreach ($required in @(
    'IRIS_BUNDLED_QCA:BOOL=OFF',
    'IRIS_BUNDLED_USRSCTP:BOOL=ON',
    'IRIS_BUNDLED_OMEMO_C:BOOL=ON'
)) {
    if ($cacheText -notmatch "(?m)^$([regex]::Escape($required))\r?$") {
        throw "Expected CMake cache entry was not found: $required"
    }
}

Invoke-Checked cmake @('--build', $buildDir, '--parallel', '4')
Invoke-Checked cmake @('--build', $buildDir, '--target', 'PsiCrashProbe', '--parallel', '4')
$dumpSyms = (Get-Command dump_syms.exe -ErrorAction Stop).Source
$env:PATH = "$env:QT_ROOT_DIR\bin;$env:PATH"
Invoke-Checked python @('packaging/windows/test_crash_symbols.py', "$buildDir\psi",
    "$buildDir\symbols\PsiCrashProbe.pdb", $dumpSyms)
$symbolTag = if ($ReleaseVersion) { $ReleaseVersion } else { 'updates-nightly' }
$symbolName = if ($PsiPlus) { 'psi-plus' } else { 'psi' }
Invoke-Checked python @('packaging/windows/crash_symbols.py', 'package',
    "$buildDir\psi\$symbolName.exe", $outputDir, '--tag', $symbolTag,
    '--pdb', "$buildDir\symbols\$symbolName.pdb", '--dump-syms', $dumpSyms)
if (-not $PsiPlus) {
    Invoke-Checked cmake @('--build', $buildDir, '--target', 'PsiUpdateProbe', 'PsiUpdateArchiveTest', 'PsiSignedUpdateProbe', 'PsiUpdateBannerTest', '--parallel', '4')
    $launcher = Get-ChildItem $buildDir -Recurse -Filter 'PsiLauncher.exe' -File | Select-Object -First 1
    $updater = Get-ChildItem $buildDir -Recurse -Filter 'PsiUpdater.exe' -File | Select-Object -First 1
    $probe = Get-ChildItem $buildDir -Recurse -Filter 'PsiUpdateProbe.exe' -File | Select-Object -First 1
    $archiveTest = Get-ChildItem $buildDir -Recurse -Filter 'PsiUpdateArchiveTest.exe' -File | Select-Object -First 1
    $signedProbe = Get-ChildItem $buildDir -Recurse -Filter 'PsiSignedUpdateProbe.exe' -File | Select-Object -First 1
    $bannerTest = Get-ChildItem $buildDir -Recurse -Filter 'PsiUpdateBannerTest.exe' -File | Select-Object -First 1
    if (-not $launcher -or -not $updater -or -not $probe -or -not $archiveTest -or -not $signedProbe -or -not $bannerTest) {
        throw 'Windows updater smoke binaries are missing'
    }
    & tests/windows-update/smoke.ps1 -Launcher $launcher.FullName -Updater $updater.FullName -Probe $probe.FullName
    $fixtures = Join-Path $buildDir 'update-fixtures'
    Invoke-Checked python @('tests/windows-update/make-fixtures.py', $fixtures)
    $testOldPath = $env:PATH
    $oldQcaPluginPath = $env:QCA_PLUGIN_PATH
    $oldQpa = $env:QT_QPA_PLATFORM
    try {
        $env:PATH = "$(Join-Path $env:QT_ROOT_DIR 'bin');$(Join-Path $sdkDir 'bin');$env:PATH"
        $env:QCA_PLUGIN_PATH = $qcaPluginPath
        $env:QT_QPA_PLATFORM = 'offscreen'
        Invoke-Checked $archiveTest.FullName @($fixtures)
        Invoke-Checked $bannerTest.FullName @('-v1')
        Invoke-Checked python @('tests/windows-update/signed_https_smoke.py', '--probe', $signedProbe.FullName,
            '--launcher', $launcher.FullName, '--updater', $updater.FullName, '--stub', $probe.FullName)
    } finally {
        $env:PATH = $testOldPath
        $env:QCA_PLUGIN_PATH = $oldQcaPluginPath
        $env:QT_QPA_PLATFORM = $oldQpa
    }
}

if ($RunTests) {
    $testingArg = [Array]::IndexOf($configureArgs, '-DBUILD_TESTING=OFF')
    if ($testingArg -lt 0) {
        throw 'BUILD_TESTING configure argument is missing'
    }
    $configureArgs[$testingArg] = '-DBUILD_TESTING=ON'
    $configureArgs += '-DIRIS_BUILD_TESTS=ON'
    Invoke-Checked cmake $configureArgs
    $testTargets = @(
        'account_pqomemo_test', 'account_chat_message_content_test', 'console_output_test',
        'avcallpolicy_test', 'avcall_backend_lifecycle_test', 'avcall_capability_refresh_test',
        'discovery_items_test', 'crypto_native_provider_test',
        'omemo_element_test', 'omemo_bundle_item_test', 'omemo_jet_test',
        'jingle_jetcipher_test', 'jingle_jet_connection_test'
    )
    Invoke-Checked cmake (@('--build', $buildDir, '--target') + $testTargets + @('--parallel', '4'))
    $testPath = "$(Join-Path $env:QT_ROOT_DIR 'bin');$(Join-Path $sdkDir 'bin');$env:PATH"
    # The test binaries run from the build tree; point QCA at the SDK providers
    # and fail instead of skipping when DTLS-SRTP or a required OMEMO primitive
    # is unavailable. The Iris tests exercise both message profiles and JET.
    $testArgs = @(
        '-E', 'env', "PATH=$testPath", "QCA_PLUGIN_PATH=$qcaPluginPath", 'PSI_TEST_REQUIRE_DTLS=1', 'PSI_TEST_DTLS_PROVIDER=qca-wincrypto',
        'QT_FORCE_STDERR_LOGGING=1', 'QT_QPA_PLATFORM=offscreen', 'ctest',
        '--test-dir', $buildDir,
        '--output-on-failure',
        '--no-tests=error',
        '-R', '^(account_pqomemo|console_output|account_chat_message_content|avcall(policy|_(backend_lifecycle|capability_refresh))_test|discovery_items|crypto_native_provider|omemo_(element|bundle_item|jet)|jingle_(jetcipher|jet_connection))$',
        '-j', '1'
    )
    & cmake @testArgs
    if ($LASTEXITCODE -ne 0) {
        $ctestStatus = $LASTEXITCODE
        # QTest's console output can be lost on Windows; write it to a file
        # and report the raw exit status (an NTSTATUS for crashes).
        $previousPath = $env:PATH
        $env:PATH = $testPath
        $env:QCA_PLUGIN_PATH = $qcaPluginPath
        $env:PSI_TEST_REQUIRE_DTLS = '1'
        $env:PSI_TEST_DTLS_PROVIDER = 'qca-wincrypto'
        $env:QT_QPA_PLATFORM = 'offscreen'
        foreach ($name in $testTargets) {
            $exe = Get-ChildItem -Path $buildDir -Recurse -Filter "$name.exe" | Select-Object -First 1
            if (-not $exe) { continue }
            $log = Join-Path $buildDir "$name-qtest.txt"
            & $exe.FullName -o "$log,txt"
            $status = $LASTEXITCODE
            if ($status -ne 0) {
                Write-Host ("{0} exited with {1} (0x{2:X8})" -f $name, $status, $status)
                if (Test-Path $log) { Get-Content $log }
            }
        }
        $env:PATH = $previousPath
        throw "Regression tests failed with exit code $ctestStatus"
    }
}
if ($BuildOnly) {
    if ($ReleaseVersion) { throw 'BuildOnly must not set a release version' }
    Invoke-Checked cmake @('--install', $buildDir)
    Invoke-Checked cmake @('--build', $buildDir, '--target', 'windeploy')
    Invoke-Checked python @('.github/scripts/pqomemo.py', '--verify', (Join-Path $stageDir 'psi.exe'))
    Write-Host 'CI deployment verified; archive and installer disabled.'
    return
}

if (-not $ReleaseVersion -and -not $PsiPlus) {
    throw 'All-in-one packaging requires an explicit release version'
}
Invoke-Checked cmake @('--install', $buildDir)

if ($ReleaseVersion -or $PsiPlus) {
    Invoke-Checked python @('packaging/windows/stage_released_extensions.py',
        '--root', $stageDir,
        '--plugins', (Join-Path $sourceDir 'released-plugins'),
        '--media', (Join-Path $sourceDir 'released-media'),
        '--lock', (Join-Path $sourceDir 'dependencies.lock.json'))
}

$clientName = if ($PsiPlus) { 'Psi+' } else { 'Psi' }
$binary = if ($PsiPlus) { 'psi-plus.exe' } else { 'psi.exe' }
Copy-Item "$buildDir\psi\psi-crash.id" $stageDir
if (-not (Test-Path "$stageDir\PsiCrashReporter.exe")) { throw 'Missing crash reporter' }
$psiExe = Join-Path $stageDir $binary
Invoke-Checked python @('.github/scripts/pqomemo.py', '--verify', $psiExe)
if (-not (Test-Path $psiExe)) {
    throw "Installed Psi executable is missing: $psiExe"
}

$translation = Get-ChildItem (Join-Path $stageDir 'translations') -Filter 'psi_*.qm' -File -ErrorAction SilentlyContinue |
    Select-Object -First 1
if (-not $translation) {
    throw 'No installed Psi translations were found'
}

Copy-Item (Join-Path $sourceDir 'COPYING') (Join-Path $stageDir 'COPYING')
Copy-Item (Join-Path $sourceDir 'pqomemo-sdk/LICENSE') (Join-Path $stageDir 'PQOmemo-LICENSE.txt')
Copy-Item (Join-Path $sourceDir 'README.html') (Join-Path $stageDir 'README.html')

Invoke-Checked cmake @('--build', $buildDir, '--target', 'windeploy')

# CMake owns the version mapping. NSIS must use the same display version
# and numeric fields as the actual executable, not a second parser.
$versionInfo = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($psiExe)
$appVersion = $ReleaseVersion
if ($PsiPlus) {
    if ($versionInfo.ProductName -cne 'Psi+' -or $configureText -notmatch 'Psi\+ version set: ([0-9.]+) \(') {
        throw 'Missing Psi+ branding or Git snapshot version'
    }
    $appVersion = $Matches[1]
}
if ($versionInfo.ProductVersion -cne $appVersion) {
    throw "Psi executable version '$($versionInfo.ProductVersion)' differs from '$appVersion'"
}
$numericVersion = @($versionInfo.FileMajorPart, $versionInfo.FileMinorPart,
    $versionInfo.FileBuildPart, $versionInfo.FilePrivatePart) -join '.'

$psiRevision = (git rev-parse HEAD).Trim()
$qtVersion = (& "$env:QT_ROOT_DIR\bin\qmake.exe" -query QT_VERSION).Trim()
@"
$clientName Windows package
===================
$clientName version: $appVersion
$clientName revision: $psiRevision
Windows profile: modern
Compiler: MSVC $env:VCToolsVersion
Target baseline: Windows 10 (_WIN32_WINNT=0x0A00, WINVER=0x0A00)
Qt: $qtVersion
Chat rendering: Native
Translations: psi-im/psi-l10n $l10nRevision
"@ | Set-Content (Join-Path $stageDir 'BUILD-INFO.txt') -Encoding utf8

$packageBase = if ($PsiPlus) { "psi-plus-$appVersion-$($psiRevision.Substring(0,8))-win10-x64" } else { "psi-$appVersion-win10-x64" }
$zipFile = Join-Path $outputDir "$packageBase.zip"
$setupFile = Join-Path $outputDir "$packageBase-setup.exe"
$manifest = Join-Path $outputDir 'uninstall-modern.nsh'
$versionedStage = Join-Path $sourceDir 'package-msvc-versioned'
Remove-Item $versionedStage -Recurse -Force -ErrorAction SilentlyContinue
if (-not $PsiPlus) { $installId = $appVersion }
$destination = Join-Path $versionedStage $clientName
Invoke-Checked python @('packaging/windows/stage_versioned.py',
    '--runtime', $stageDir, '--destination', $destination, '--version', $installId)
$stageDir = $destination

Invoke-Checked python @('packaging/windows/generate_nsis_manifest.py',
    '--root', $stageDir, '--output', $manifest)

Remove-Item $zipFile, $setupFile -Force -ErrorAction SilentlyContinue
Push-Location $versionedStage
try {
    Invoke-Checked cmake @('-E', 'tar', 'cf', $zipFile, '--format=zip', $clientName)
} finally {
    Pop-Location
}
Invoke-Checked cmake @('-E', 'tar', 'tf', $zipFile)

if ($PsiPlus) {
    Invoke-Checked cmake @('--build', $buildDir, '--target', 'PsiUpdateArchiveTest', '--parallel', '4')
    $archiveTest = Get-ChildItem $buildDir -Recurse -Filter 'PsiUpdateArchiveTest.exe' -File | Select-Object -First 1
    $oldPath = $env:PATH
    try {
        $env:PATH = "$(Join-Path $env:QT_ROOT_DIR 'bin');$(Join-Path $sdkDir 'bin');$oldPath"
        Invoke-Checked $archiveTest.FullName @($zipFile, $installId)
    } finally {
        $env:PATH = $oldPath
    }
}

$makensis = (Get-Command makensis.exe -ErrorAction Stop).Source
$icon = if ($PsiPlus) { 'win32/app-plus.ico' } else { 'win32/app.ico' }
$scriptPath = 'packaging/windows/psi-versioned.nsi'
$nsisArgs = @(
    "-DAPP_VERSION=$appVersion",
    "-DAPP_VERSION_NUMERIC=$numericVersion",
    "-DSOURCE_DIR=$stageDir",
    "-DUNINSTALL_MANIFEST=$manifest",
    "-DOUTPUT_FILE=$setupFile",
    "-DAPP_ICON=$(Join-Path $sourceDir $icon)",
    "-DLICENSE_FILE=$(Join-Path $sourceDir 'COPYING')",
    (Join-Path $sourceDir $scriptPath)
)

if ($PsiPlus) { $nsisArgs = @('-DPSI_PLUS') + $nsisArgs }
Invoke-Checked $makensis $nsisArgs

if (-not (Test-Path $setupFile) -or (Get-Item $setupFile).Length -eq 0) {
    throw "Installer was not created: $setupFile"
}

$installerInfo = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($setupFile)
$installerNumericVersion = @($installerInfo.FileMajorPart, $installerInfo.FileMinorPart,
    $installerInfo.FileBuildPart, $installerInfo.FilePrivatePart) -join '.'
if ($installerInfo.ProductVersion -cne $appVersion -or $installerNumericVersion -ne $numericVersion) {
    throw 'Installer version metadata differs from psi.exe'
}

Set-Content (Join-Path $outputDir 'version-modern.txt') $appVersion -Encoding ascii
Write-Host "Created $zipFile"
Write-Host "Created $setupFile"
