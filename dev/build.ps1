# Builds with xtkit's dev/build-mod.ps1. The kit is where the user presets or XTKIT_DIR say, or in external/xtkit.
param([string]$Preset, [string]$Target)

$root = Split-Path -Parent $PSScriptRoot
$kit = $env:XTKIT_DIR
$presets = Join-Path $root 'CMakeUserPresets.json'
if (-not $kit -and (Test-Path $presets)) {
    $kit = (Get-Content $presets -Raw | ConvertFrom-Json).configurePresets.cacheVariables.XTKIT_DIR | Select-Object -First 1
}
if (-not $kit) { $kit = Join-Path $root 'external\xtkit' }
$script = Join-Path $kit 'dev\build-mod.ps1'
if (-not (Test-Path $script)) { throw "xtkit isn't at $kit. Set XTKIT_DIR." }
& $script -Root $root -Preset $Preset -Target $Target
exit $LASTEXITCODE
