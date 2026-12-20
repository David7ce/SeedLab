# Builds a portable Windows release folder and ZIP: executable, SPIR-V shaders, seeds, docs,
# rendered seed gallery and an erosion demo video (when ffmpeg is available).
param([switch]$SkipMedia)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root 'dist'
$stage = Join-Path $dist 'SeedLab-win64'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force $stage, (Join-Path $stage 'shaders'), (Join-Path $stage 'seeds'), (Join-Path $stage 'gallery') | Out-Null

Copy-Item (Join-Path $root 'build\seedlab.exe') $stage
Copy-Item (Join-Path $root 'build\shaders\*.spv') (Join-Path $stage 'shaders')
Copy-Item (Join-Path $root 'seeds\*.seed.json') (Join-Path $stage 'seeds')
Copy-Item (Join-Path $root 'README.md'), (Join-Path $root 'LICENSE') $stage
New-Item -ItemType Directory -Force (Join-Path $stage 'docs') | Out-Null
Copy-Item (Join-Path $root 'docs\*.md') (Join-Path $stage 'docs')

$exe = Join-Path $stage 'seedlab.exe'
$quick = @'
SeedLab portable (Windows x64, Vulkan 1.3 GPU)
================================================
Quick start:
  seedlab.exe help
  seedlab.exe info
  seedlab.exe preview seeds\erosion.seed.json
  seedlab.exe render seeds\erosion.seed.json --time 3 --output erosion.png
  seedlab.exe benchmark seeds\erosion.seed.json --warmup 10 --frames 30

64K Intro (standalone, <=64 KiB):
  seedlab64k.exe        (960x540 animated volcanic island + synth audio; Esc quits)

Preview keys: Space pause, mouse drag orbit, wheel zoom, [ ] speed, , . time step,
E erosion on/off (v11 shallow seeds), Left/Right/Up/Down sun, +/- exposure,
F fullscreen, R reset, S save preview.png, H HUD, F1/? help, Esc quit.

See gallery\ for rendered examples and erosion_demo.mp4 for a short clip.
Seeds are strict JSON files in seeds\; copy one, edit parameters, validate with:
  seedlab.exe validate seeds\my.seed.json
'@
Set-Content (Join-Path $stage 'QUICKSTART.txt') $quick -Encoding ascii
Set-Content (Join-Path $stage 'preview-erosion.cmd') "@echo off`r`n`"%~dp0seedlab.exe`" preview `"%~dp0seeds\erosion.seed.json`"`r`n" -Encoding ascii
Set-Content (Join-Path $stage 'preview-volcano.cmd') "@echo off`r`n`"%~dp0seedlab.exe`" preview `"%~dp0seeds\volcano.seed.json`"`r`n" -Encoding ascii
$intro64k = Join-Path $root 'build\seedlab64k.exe'
if (Test-Path $intro64k) {
    Copy-Item $intro64k $stage
    Set-Content (Join-Path $stage 'SeedLab-64K.cmd') "@echo off`r`n`"%~dp0seedlab64k.exe`"`r`n" -Encoding ascii
}

if (-not $SkipMedia) {
    $seeds = Get-ChildItem (Join-Path $root 'seeds\*.seed.json')
    foreach ($seed in $seeds) {
        $name = [System.IO.Path]::GetFileNameWithoutExtension($seed.Name) -replace '\.seed$', ''
        $t = '0'
        if ($name -in @('currents', 'optics', 'world', 'geometry', 'volcano', 'erosion', 'undersea_cave', 'archipelago', 'glacier', 'canyon', 'archipelago_cached', 'glacier_cached')) { $t = '3' }
        if ($name -eq 'rings_rain') { $t = '2' }
        & $exe render $seed.FullName --width 640 --height 360 --time $t --output (Join-Path $stage "gallery\$name.png") | Out-Null
    }
    $ffmpeg = Get-Command ffmpeg -ErrorAction SilentlyContinue
    if ($ffmpeg) {
        & $exe video (Join-Path $stage 'seeds\erosion.seed.json') --width 960 --height 540 --seconds 6 --fps 30 --output (Join-Path $stage 'erosion_demo.mp4') | Out-Null
    }
}

$zip = Join-Path $dist 'SeedLab-win64.zip'
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path $stage -DestinationPath $zip
Write-Host "packaged: $stage"
Write-Host "archive:  $zip ($([Math]::Round((Get-Item $zip).Length / 1MB, 2)) MiB)"
