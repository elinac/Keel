#requires -Version 7.2
param(
    [ValidateSet('windows', 'win81')][string]$Channel = 'windows',
    [string]$BuildDir = 'build-ci',
    [switch]$SkipTests
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
Set-Location $repo
& python (Join-Path $repo 'scripts/test_release_packs.py')
if ($LASTEXITCODE -ne 0) { throw 'Release pack catalog validation failed before compilation' }
$build = [IO.Path]::GetFullPath((Join-Path $repo $BuildDir))
if (-not $build.StartsWith($repo + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'BuildDir must be inside the repository'
}
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$toolsetEnvironment = ''
$compilerArguments = ''
if (-not $vs) {
    # A local extracted v143 toolset can share the installed Windows SDK.
    $toolset = Join-Path $repo 'tools/win81-toolchain/VC/Tools/MSVC/14.44.35207'
    if (-not (Test-Path "$toolset/bin/Hostx64/x64/cl.exe")) { throw 'Visual Studio 2022 C++ tools are required' }
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'An installed Windows SDK developer environment is required' }
    $toolsetEnvironment = @"
set "PATH=$toolset\bin\Hostx64\x64;%PATH%"
set "INCLUDE=$toolset\include;%WindowsSdkDir%Include\%WindowsSDKVersion%ucrt;%WindowsSdkDir%Include\%WindowsSDKVersion%shared;%WindowsSdkDir%Include\%WindowsSDKVersion%um;%WindowsSdkDir%Include\%WindowsSDKVersion%winrt"
set "LIB=$toolset\lib\x64;%WindowsSdkDir%Lib\%WindowsSDKVersion%ucrt\x64;%WindowsSdkDir%Lib\%WindowsSDKVersion%um\x64"
"@
    $compilerArguments = "-DCMAKE_C_COMPILER=`"$toolset/bin/Hostx64/x64/cl.exe`" -DCMAKE_CXX_COMPILER=`"$toolset/bin/Hostx64/x64/cl.exe`" -DCMAKE_LINKER=`"$toolset/bin/Hostx64/x64/link.exe`""
}
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
# The release tag pins the complete SDK; CI verifies it before configuring CMake.
$sdkRoot = & (Join-Path $PSScriptRoot 'verify_lumatext_sdk.ps1')
$candidate = if ($Channel -eq 'win81') { 'ON' } else { 'OFF' }
$manifest = if ($Channel -eq 'win81') { 'update-manifest-win81.json' } else { 'update-manifest.json' }
$publicKey = (Get-Content (Join-Path $repo 'cmake/update-public-key.txt') -Raw).Trim()
New-Item -ItemType Directory -Path $build -Force | Out-Null
# Release verification is scoped to the changes being shipped. keel already
# depends on all three packaged hosts; standalone tests need explicit targets.
$testNames = @('keel_rename_ops_test', 'keel_child_edit_test', 'keel_localization_test',
    'keel_update_test', 'keel_update_installer_test', 'keel_update_session_test', 'keel_app_controllers_test',
    'keel_change_tracking_polling_test', 'keel_change_tracking_test', 'keel_index_delta_replay_test',
    'keel_runtime_log_test', 'keel_diagnostics_export_test', 'keel_shell_command_test', 'keel_reparse_entry_test',
    'keel_link_destination_test', 'keel_link_pill_test', 'keel_shell_icons_test', 'keel_network_locations_test',
    'keel_archive_integrity_test', 'keel_document_completeness_test', 'keel_preview_command_test',
    'keel_image_preview_integrity_test', 'keel_udf_listing_test', 'keel_preview_integrity_test',
    'keel_change_tracking_memory_test', 'keel_change_feed_memory_test', 'keel_usn_packet_queue_test',
    'keel_content_progress_ui_test', 'keel_operation_presentation_test', 'keel_column_strip_test', 'keel_entry_sort_key_test',
    'keel_file_lock_test', 'keel_dialogs_test',
    # AI enhancement pack: catalog/install, JSON, broker, tools, MCP over real pipes.
    'keel_ai_pack_test', 'keel_ai_json_test', 'keel_ai_broker_test', 'keel_ai_tools_test', 'keel_ai_mcp_test')
$testTargets = (@('keel', 'keel_index_engine_test', 'keel_index_host_stress',
    'keel_preview_test', 'keel_preview_handler_probe', 'keel_playback_controls_test', 'keel_ops_test') + $testNames) -join ' '
$testConfiguration = '-DKEEL_WITH_SELFTEST=ON -DKEEL_BUILD_PROGRESS_UI_TESTS=ON'
if ($SkipTests) {
    Write-Output 'Quick release: reuse local test results; build production only and retain all payload/pack/compatibility checks.'
    $testTargets = 'keel'
    $testConfiguration = '-DKEEL_WITH_SELFTEST=OFF -DKEEL_WITH_TEST_HOOKS=OFF -DKEEL_BUILD_PROGRESS_UI_TESTS=OFF'
}
$batch = Join-Path $build 'compile-release.bat'
@"
@echo off
call "$vcvars"
if errorlevel 1 exit /b 1
chcp 65001 >nul
set "VSLANG=1033"
$toolsetEnvironment
cmake -S "$repo" -B "$build" -G Ninja $compilerArguments -DCMAKE_BUILD_TYPE=Release -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DKEEL_WIN81_CANDIDATE=$candidate $testConfiguration -DKEEL_WITH_LUMATEXT=ON -DLUMATEXT_SOURCE_DIR= -DCMAKE_PREFIX_PATH="$sdkRoot" -DKEEL_UPDATE_MANIFEST_URL="https://github.com/elinac/Keel/releases/latest/download/$manifest" -DKEEL_UPDATE_PUBLIC_KEY_HEX=$publicKey
if errorlevel 1 exit /b 1
cmake --build "$build" --parallel 4 --target $testTargets
exit /b %errorlevel%
"@ | Set-Content -LiteralPath $batch -Encoding ascii
& $batch
if ($LASTEXITCODE -ne 0) { throw 'Release compilation failed' }
if (-not $SkipTests) {
    $releaseTestFailures = [System.Collections.Generic.List[string]]::new()
    function Record-ReleaseTestFailure([string]$message) {
        $releaseTestFailures.Add($message)
        Write-Output "[FAIL] $message"
    }
    foreach ($testName in $testNames) {
        & (Join-Path $build "$testName.exe")
        if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure "$testName failed" }
    }
    & (Join-Path $build 'keel_ops_test.exe') --update-shutdown
    if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure 'Update shutdown and automatic wait regression failed' }
    & (Join-Path $build 'keel_ops_test.exe') --delete-progress-only
    if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure 'Delete progress rate and remaining-time regression failed' }
    & (Join-Path $build 'keel_playback_controls_test.exe') --timeline-only
    if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure 'Playback timeline regression failed' }
    & (Join-Path $build 'keel_preview_test.exe') --vector-only
    if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure 'Vector preview regression failed' }
    & (Join-Path $build 'keel_preview_handler_probe.exe') --cooldown-test
    if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure 'Preview provider cooldown regression failed' }
    foreach ($mode in @('--startup-stop', '--shell-roundtrip')) {
        & (Join-Path $build 'keel_rename_ops_test.exe') $mode
        if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure "Rename lifecycle check $mode failed" }
    }
    $env:KEEL_SELFTEST_NO_SCREENSHOTS = '1'
    foreach ($mode in @('--parent-cycle-only', '--quiet-maintenance-only', '--name-pool-only',
        '--maintenance-only', '--usn-only', '--feed-only', '--folder-sizes-only', '--hierarchy-only', '--visibility-cache-only')) {
        & (Join-Path $build 'keel_index_engine_test.exe') $mode
        if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure "Index regression $mode failed" }
    }
    & (Join-Path $build 'keel_app_controllers_test.exe') --layout-search-prefs
    if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure 'Panel layout/preferences regression failed' }
    foreach ($mode in @('--layout-active-pane', '--network-locations-view')) {
        & (Join-Path $build 'keel_app_controllers_test.exe') $mode
        if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure "Panel/network navigation regression $mode failed" }
    }
    & (Join-Path $build 'keel_change_feed_memory_test.exe') --probe
    if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure 'Opt-in memory probe regression failed' }
    foreach ($mode in @('--service-start-only', '--shutdown-only', '--live-dedup-only', '--folder-sizes-only')) {
        & (Join-Path $build 'keel_index_host_stress.exe') $mode
        if ($LASTEXITCODE -ne 0) { Record-ReleaseTestFailure "Index lifecycle check $mode failed" }
    }
    $selftestCases = @('rename-editor', 'rename-editor-native', 'operation-toast',
        'filter-controls', 'rename-outside', 'address-editor', 'address-editor-native', 'release-panels-hidden', 'pr-shell', 'pin-reorder', 'snapshot-patch', 'list-columns',
        'filename-render', 'filename-render-native', 'folder-views', 'pane-header-icons', 'folder-sizes', 'tray-stack')
    $selftestLogs = @{
        'folder-sizes' = 'bench_data/folder-sizes/results.log'
        'pane-header-icons' = 'bench_data/pane-header-icons/results.log'
        'filename-render' = 'bench_data/filename-render/results.log'
        'filename-render-native' = 'bench_data/filename-render/results.log'
        'rename-editor' = 'bench_data/rename-editor/results.log'
        'rename-editor-native' = 'bench_data/rename-editor/results.log'
        'operation-toast' = 'bench_data/operation-toast/results.log'
        'address-editor' = 'bench_data/address-editor/results.log'
        'address-editor-native' = 'bench_data/address-editor/results.log'
    }
    foreach ($testCase in $selftestCases) {
        $env:KEEL_SELFTEST_CASE = $testCase -replace '-native$', ''
        $env:KEEL_LUMATEXT = if ($testCase.EndsWith('-native')) { '0' } else { '1' }
        $selftest = Start-Process -FilePath (Join-Path $build 'keel.exe') -ArgumentList '--selftest' -WindowStyle Hidden -PassThru
        $finished = $selftest.WaitForExit(120000)
        if (-not $finished) { $selftest.Kill(); $selftest.WaitForExit() }
        $selftest.Refresh()
        $caseLog = Join-Path $build "selftest-$testCase.log"
        $sourceLog = if ($selftestLogs.ContainsKey($testCase)) { $selftestLogs[$testCase] } else { 'bench_data/selftest_1b2_last.log' }
        Copy-Item $sourceLog $caseLog -ErrorAction SilentlyContinue
        if (-not $finished) { Record-ReleaseTestFailure "Selftest $testCase timed out"; continue }
        if ($selftest.ExitCode -ne 0) {
            Get-Content $caseLog -ErrorAction SilentlyContinue | Select-String '\[FAIL\]'
            Record-ReleaseTestFailure "Selftest $testCase failed: $($selftest.ExitCode)"
        }
    }
    Remove-Item Env:KEEL_SELFTEST_CASE
    $liveLog = Join-Path $build 'content-live-selection.log'
    $env:KEEL_TEST_SEARCH_FLOW = $liveLog
    $env:KEEL_TEST_CONTENT_LIVE_SELECTION = '1'
    $live = Start-Process -FilePath (Join-Path $build 'keel.exe') -ArgumentList '--test-instance', '--shot',
        (Join-Path $build 'content-live-selection.png'), $env:TEMP -WindowStyle Hidden -PassThru
    $liveDone = $live.WaitForExit(60000)
    if (-not $liveDone) { $live.Kill(); $live.WaitForExit() }
    $live.Refresh()
    Remove-Item Env:KEEL_TEST_SEARCH_FLOW, Env:KEEL_TEST_CONTENT_LIVE_SELECTION
    if (-not $liveDone -or $live.ExitCode -ne 0) {
        Get-Content $liveLog -ErrorAction SilentlyContinue
        Record-ReleaseTestFailure 'Live content selection regression failed'
    }
    Remove-Item Env:KEEL_LUMATEXT
    if ($releaseTestFailures.Count -ne 0) {
        throw ("Release verification failed ({0}): {1}" -f $releaseTestFailures.Count,
            ($releaseTestFailures -join '; '))
    }
    # Strip the embedded test suite and GUI probes from the shipped executable after verification.
    (Get-Content -LiteralPath $batch -Raw).Replace('-DKEEL_WITH_SELFTEST=ON', '-DKEEL_WITH_SELFTEST=OFF -DKEEL_WITH_TEST_HOOKS=OFF').Replace("--target $testTargets", '--target keel') |
        Set-Content -LiteralPath $batch -Encoding ascii
    & $batch
    if ($LASTEXITCODE -ne 0) { throw 'Production compilation failed' }
}
& (Join-Path $repo 'scripts/check_release_payload.ps1') -BuildDir $build
# Content enhancement pack assets of this channel, matching the catalog in keel.exe.
$contentPack = Join-Path $build 'content-pack'
& (Join-Path $repo 'scripts/check_content_pack.ps1') -PackDir $contentPack -BuildDir $build
$contentDist = Join-Path $repo "dist/content-pack-$Channel"
New-Item -ItemType Directory -Path $contentDist -Force | Out-Null
Copy-Item -Path (Join-Path $contentPack '*') -Destination $contentDist -Force
# AI enhancement pack assets of this channel, likewise.
$aiPack = Join-Path $build 'ai-pack'
& (Join-Path $repo 'scripts/check_content_pack.ps1') -Key ai -PackDir $aiPack -BuildDir $build
$aiDist = Join-Path $repo "dist/ai-pack-$Channel"
New-Item -ItemType Directory -Path $aiDist -Force | Out-Null
Copy-Item -Path (Join-Path $aiPack '*') -Destination $aiDist -Force
if ($Channel -eq 'win81') {
    python tools/audit_win81_imports.py $build
    if ($LASTEXITCODE -ne 0) { throw 'Windows 8.1 startup import guard failed' }
}
$licenses = Join-Path $build 'licenses/LumaText'
New-Item -ItemType Directory -Path $licenses -Force | Out-Null
Copy-Item -Path (Join-Path $sdkRoot 'share/LumaText/licenses/*') -Destination $licenses
# Keel setup: bootstrapper + xz payload (scripts/pack_setup.bat).
& (Join-Path $repo 'scripts/pack_setup.bat') $build $Channel
if ($LASTEXITCODE -ne 0) { throw 'Installer packaging failed' }
