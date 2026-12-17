# Downloads the pinned tools into a regenerable cache (nothing is installed system-wide and nothing
# goes into the git/synced tree by default).
#   pwsh scripts/bootstrap.ps1              Slang compiler (required)
#   pwsh scripts/bootstrap.ps1 -Validation  + Vulkan SDK copy with validation layers (~1.2 GiB installed)
#   pwsh scripts/bootstrap.ps1 -Force       re-download the requested tools
# Cache location: $env:SEEDLAB_CACHE_DIR, else %LOCALAPPDATA%\SeedLab\cache (Windows) or ~/.cache/seedlab.
# Existing tools/ next to the repo are migrated to the cache automatically.
param([switch]$Validation, [switch]$Force)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$root = Split-Path -Parent $PSScriptRoot
$legacy = Join-Path $root 'tools'

function Get-SeedlabCacheDir {
    if ($env:SEEDLAB_CACHE_DIR) { return [System.IO.Path]::GetFullPath($env:SEEDLAB_CACHE_DIR) }
    if ($env:OS -eq 'Windows_NT') { return Join-Path $env:LOCALAPPDATA 'SeedLab\cache' }
    return Join-Path $HOME '.cache/seedlab'
}

function Move-LegacyTool([string]$name) {
    $src = Join-Path $legacy $name
    $dst = Join-Path $cacheRoot $name
    if ((Test-Path -LiteralPath $src) -and -not (Test-Path -LiteralPath $dst)) {
        New-Item -ItemType Directory -Force $cacheRoot | Out-Null
        Write-Host "migrating legacy tools/$name to $dst ..."
        Move-Item -LiteralPath $src -Destination $dst
    }
}

$cacheRoot = Get-SeedlabCacheDir
$slang = '2026.24.1'
$sdk = '1.4.370.0'
New-Item -ItemType Directory -Force $cacheRoot | Out-Null

Move-LegacyTool 'slang'
Move-LegacyTool 'VulkanSDK'
if ((Test-Path -LiteralPath $legacy) -and -not (Get-ChildItem -LiteralPath $legacy -Force)) {
    Remove-Item -LiteralPath $legacy -Force
}

function Get-Checked($url, $file, $sha256) {
    Invoke-WebRequest $url -OutFile $file
    $got = (Get-FileHash $file -Algorithm SHA256).Hash
    if ($got -ne $sha256.ToUpper()) { Remove-Item $file; throw "SHA-256 mismatch for $url" }
}

function Test-VersionMarker($dir, $version) {
    $marker = Join-Path $dir 'VERSION'
    return (Test-Path -LiteralPath $marker) -and ((Get-Content -LiteralPath $marker -Raw).Trim() -eq $version)
}

function Set-VersionMarker($dir, $version) {
    New-Item -ItemType Directory -Force $dir | Out-Null
    Set-Content -LiteralPath (Join-Path $dir 'VERSION') -Value $version -NoNewline
}

# --- Slang (required) ------------------------------------------------------------------------------------
$slangDir = Join-Path $cacheRoot 'slang'
$slangExe = Join-Path $slangDir 'bin/slangc.exe'
$slangOk = (Test-Path -LiteralPath $slangExe) -and (Test-VersionMarker $slangDir $slang)
if ($Force -or -not $slangOk) {
    $marker = Join-Path $slangDir 'VERSION'
    if ($Force -or ((Test-Path -LiteralPath $slangExe) -and (Test-Path -LiteralPath $marker))) {
        if (Test-Path -LiteralPath $slangDir) { Remove-Item -Recurse -Force -LiteralPath $slangDir }
    }
    if (Test-Path -LiteralPath $slangExe) {
        # Migrated/untracked existing install without a marker: trust it and record the pinned version.
        Set-VersionMarker $slangDir $slang
    } else {
        $zip = Join-Path $cacheRoot 'slang.zip'
        Get-Checked "https://github.com/shader-slang/slang/releases/download/v$slang/slang-$slang-windows-x86_64.zip" $zip `
            'ce59e80bc83f2d7356e77ee5bb91ba28fa22efed293c1215e1cf3ed99c2a4cd2'
        if (Test-Path -LiteralPath $slangDir) { Remove-Item -Recurse -Force -LiteralPath $slangDir }
        Expand-Archive -LiteralPath $zip -DestinationPath $slangDir -Force
        Remove-Item -LiteralPath $zip
        Set-VersionMarker $slangDir $slang
    }
}

# --- Vulkan validation layers (optional, only with -Validation) ------------------------------------------
$sdkDir = Join-Path $cacheRoot 'VulkanSDK'
$layer = Join-Path $sdkDir 'Bin/VkLayer_khronos_validation.dll'
if ($Validation) {
    $sdkOk = (Test-Path -LiteralPath $layer) -and (Test-VersionMarker $sdkDir $sdk)
    if ($Force -or -not $sdkOk) {
        $marker = Join-Path $sdkDir 'VERSION'
        if ($Force -or ((Test-Path -LiteralPath $layer) -and (Test-Path -LiteralPath $marker))) {
            if (Test-Path -LiteralPath $sdkDir) { Remove-Item -Recurse -Force -LiteralPath $sdkDir }
        }
        if (Test-Path -LiteralPath $layer) {
            # Migrated/untracked existing install without a marker: trust it and record the pinned version.
            Set-VersionMarker $sdkDir $sdk
        } else {
            $exe = Join-Path $cacheRoot 'vulkansdk.exe'
            $name = "vulkansdk-windows-X64-$sdk.exe"
            $sha = (Invoke-RestMethod "https://sdk.lunarg.com/sdk/sha/$sdk/windows/$name.json").sha
            Get-Checked "https://sdk.lunarg.com/sdk/download/$sdk/windows/$name" $exe $sha
            if (Test-Path -LiteralPath $sdkDir) { Remove-Item -Recurse -Force -LiteralPath $sdkDir }
            & $exe --root "$sdkDir" --accept-licenses --default-answer --confirm-command install copy_only=1 | Out-Null
            Remove-Item -LiteralPath $exe
            Set-VersionMarker $sdkDir $sdk
        }
    }
    Write-Host "validation layers in $sdkDir\Bin"
    Write-Host "  `$env:VK_LAYER_PATH = `"$sdkDir\Bin`""
}

Write-Host "tools cache ready in $cacheRoot"
