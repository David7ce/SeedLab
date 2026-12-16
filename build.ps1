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
    $env:PATH += ";$(Split-Path $vswhere)"   # VsDevCmd calls vswhere by name
    Import-Module "$vs/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
}

# A build tree configured with a Visual Studio that has since been removed cannot be reused.
$cache = "$root/build/CMakeCache.txt"
if (Test-Path $cache) {
    $tools = Select-String $cache -Pattern '^CMAKE_(MAKE_PROGRAM|CXX_COMPILER):\w+=(.+)$' | ForEach-Object { $_.Matches[0].Groups[2].Value }
    if ($tools | Where-Object { -not (Test-Path $_) }) { Remove-Item -Recurse -Force "$root/build" }
}

cmake -S $root -B "$root/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build "$root/build"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
ctest --test-dir "$root/build" --output-on-failure
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if ($Run) { & "$root/build/reality-engine.exe" }
