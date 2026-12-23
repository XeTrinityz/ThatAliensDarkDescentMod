param([string]$Preset)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

if (-not $Preset) {
    # The dev preset is in the gitignored user presets and builds on the xtkit working copy.
    $Preset = if (Test-Path 'CMakeUserPresets.json') { 'dev' } else { 'release' }
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found. Install Visual Studio with the C++ desktop workload.' }

$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'No Visual Studio with the x64 C++ tools was found.' }

# VsDevCmd calls vswhere by bare name.
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
$devShell = Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll'
Import-Module $devShell
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) { throw "CMake is missing. Add 'C++ CMake tools for Windows' in the Visual Studio Installer." }
if (-not $env:VCPKG_ROOT) { $env:VCPKG_ROOT = Join-Path $vs 'VC\vcpkg' }
if (-not (Test-Path (Join-Path $env:VCPKG_ROOT 'scripts\buildsystems\vcpkg.cmake'))) { throw "vcpkg not found at $env:VCPKG_ROOT. Set VCPKG_ROOT." }

cmake --preset $Preset
if ($LASTEXITCODE) { exit $LASTEXITCODE }

cmake --build --preset $Preset
exit $LASTEXITCODE
