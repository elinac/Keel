$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$keelExe = Join-Path $repoRoot 'build\keel.exe'
$manifest = Join-Path $PSScriptRoot 'manifest.json'
if (!(Test-Path -LiteralPath $keelExe)) { throw 'Build the keel target first.' }
$check = Start-Process -FilePath $keelExe -ArgumentList @('--extension-check', ('"' + $manifest + '"')) -PassThru -Wait -WindowStyle Hidden
if ($check.ExitCode -ne 0) { throw "Manifest validation failed: $($check.ExitCode)" }
Start-Process -FilePath $keelExe -ArgumentList @('--extension-manifest', ('"' + $manifest + '"')) -WorkingDirectory $repoRoot -WindowStyle Normal
