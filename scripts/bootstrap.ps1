# Downloads the pinned tools into tools/ (nothing is installed system-wide).
#   pwsh scripts/bootstrap.ps1              Slang compiler (required)
#   pwsh scripts/bootstrap.ps1 -Validation  + Vulkan SDK copy with validation layers (~300 MB download)
param([switch]$Validation)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$tools = Join-Path (Split-Path -Parent $PSScriptRoot) 'tools'
$slang = '2026.24.1'
$sdk = '1.4.370.0'
New-Item -ItemType Directory -Force $tools | Out-Null

function Get-Checked($url, $file, $sha256) {
    Invoke-WebRequest $url -OutFile $file
    $got = (Get-FileHash $file -Algorithm SHA256).Hash
    if ($got -ne $sha256.ToUpper()) { Remove-Item $file; throw "SHA-256 mismatch for $url" }
}

if (-not (Test-Path "$tools/slang/bin/slangc.exe")) {
    $zip = "$tools/slang.zip"
    Get-Checked "https://github.com/shader-slang/slang/releases/download/v$slang/slang-$slang-windows-x86_64.zip" $zip `
        'ce59e80bc83f2d7356e77ee5bb91ba28fa22efed293c1215e1cf3ed99c2a4cd2'
    Expand-Archive $zip "$tools/slang" -Force
    Remove-Item $zip
}
if ($Validation -and -not (Test-Path "$tools/VulkanSDK/Bin/VkLayer_khronos_validation.dll")) {
    $exe = "$tools/vulkansdk.exe"
    $name = "vulkansdk-windows-X64-$sdk.exe"
    $sha = (Invoke-RestMethod "https://sdk.lunarg.com/sdk/sha/$sdk/windows/$name.json").sha
    Get-Checked "https://sdk.lunarg.com/sdk/download/$sdk/windows/$name" $exe $sha
    & $exe --root "$tools/VulkanSDK" --accept-licenses --default-answer --confirm-command install copy_only=1 | Out-Null
    Remove-Item $exe
}
Write-Host "tools ready in $tools"
