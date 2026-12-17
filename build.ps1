# Configure, build and test SeedLab on Windows with the compiler and Ninja that ship with Visual Studio.
#   pwsh build.ps1             release build in build/ and run CTest
#   pwsh build.ps1 -Run        ... then render seeds/landscape.seed.json to landscape.png
#   pwsh build.ps1 -Clean      remove build/ first (the tool/dependency cache is kept)
param([switch]$Run, [switch]$Clean)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

if ($env:SEEDLAB_CACHE_DIR) { $toolCache = [System.IO.Path]::GetFullPath($env:SEEDLAB_CACHE_DIR) }
elseif ($env:OS -eq 'Windows_NT') { $toolCache = Join-Path $env:LOCALAPPDATA 'SeedLab\cache' }
else { $toolCache = Join-Path $HOME '.cache/seedlab' }

$slangOk = (Test-Path "$toolCache/slang/bin/slangc.exe") -or (Test-Path "$root/tools/slang/bin/slangc.exe")
if (-not $slangOk) { & "$root/scripts/bootstrap.ps1" }

if ($Clean -and (Test-Path "$root/build")) { Remove-Item -Recurse -Force "$root/build" }

if (-not (Get-Command cl -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Visual Studio with the C++ workload is required.' }
    $env:PATH += ";$(Split-Path $vswhere)"   # VsDevCmd calls vswhere by name
    Import-Module "$vs/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
}

# A build tree configured with a Visual Studio that has since been removed cannot be reused.
$cmakeCache = "$root/build/CMakeCache.txt"
if (Test-Path $cmakeCache) {
    $tools = Select-String $cmakeCache -Pattern '^CMAKE_(MAKE_PROGRAM|CXX_COMPILER):\w+=(.+)$' | ForEach-Object { $_.Matches[0].Groups[2].Value }
    if ($tools | Where-Object { -not (Test-Path $_) }) { Remove-Item -Recurse -Force "$root/build" }
}

cmake -S $root -B "$root/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build "$root/build"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
ctest --test-dir "$root/build" --output-on-failure
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if ($Run) {
    & "$root/build/seedlab.exe" render "$root/seeds/landscape.seed.json" --output "$root/landscape.png"
    exit $LASTEXITCODE
}
