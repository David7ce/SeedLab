# Configure, build and test on Windows with the compiler and Ninja that ship with Visual Studio.
#   pwsh build.ps1             release build in build/
#   pwsh build.ps1 -Run        ... and start it
param([switch]$Run)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

if (-not (Test-Path "$root/tools/slang/bin/slangc.exe")) { & "$root/scripts/bootstrap.ps1" }

if (-not (Get-Command cl -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Visual Studio with the C++ workload is required.' }
    Import-Module "$vs/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
}

cmake -S $root -B "$root/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build "$root/build"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
ctest --test-dir "$root/build" --output-on-failure
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if ($Run) { & "$root/build/reality-engine.exe" }
