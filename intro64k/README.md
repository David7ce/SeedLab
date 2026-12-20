# SeedLab 64K Intro (`seedlab64k.exe`)

Standalone Windows x64 64K Intro, separate from the main `seedlab.exe` runtime. It renders one fixed
960×540 animated scene — a procedural volcanic coast with fBm terrain, ray-marched terrain shadows, water,
sun/clouds, glowing lava crater and three neon rings orbiting the volcano — while the camera slowly orbits.

- **Platform:** Windows x64, MSVC build only (`if(MSVC AND WIN32)` in `CMakeLists.txt`); Vulkan 1.1+ via
  `vulkan-1.dll` at runtime; no CRT, STL, SDL, JSON/seed loader or external files. Runs until `Esc` or close.
- **Space budget:** CTest `intro64k-size` enforces **≤ 65,536 bytes** on disk. Current build:
  **39,936 bytes** (60.9% of budget, 25,600 bytes free): 26,683 bytes packed SPIR-V + 13,253 bytes runtime/PE.
  The raw SPIR-V shader is 90,380 bytes and is embedded raw-deflate compressed (decoded at startup by the tiny
  inflate in `main.cpp`); no external packer/UPX.
- **Source:**
  - `intro64k/main.cpp` — minimal Win32 window + dynamic Vulkan loader + compute dispatch + blit/present +
    embedded inflate decoder (no CRT; custom `memset`/`memcpy`/entry point).
  - `shaders/intro64k.slang` — standalone compact compute shader (does not import `common.slang`; fixed scene
    constants, no seed file or runtime options).
  - `intro64k/shader_data.inc` — generated C array of the raw-deflate compressed SPIR-V.
  - `intro64k/check_size.cmake` — CTest helper enforcing the 64 KiB budget.
- **Build:** `pwsh build.ps1` builds `build\seedlab64k.exe` and runs `ctest -R intro64k-size`.
- **Regenerate embedded shader after editing `shaders/intro64k.slang`:**

```powershell
$slang = Join-Path $env:LOCALAPPDATA 'SeedLab\cache\slang\bin\slangc.exe'
& $slang shaders\intro64k.slang -target spirv -profile spirv_1_5 -entry main -stage compute `
    -fvk-use-entrypoint-name -O2 -o build\intro64k.spv
python scripts\pack-intro64k.py build\intro64k.spv intro64k\shader_data.inc
pwsh build.ps1
```

- **Limits:** fixed 960×540 window, single scene, no audio/text/logo, no CPU fallback, no resize handling; the
  main `seedlab.exe` engine, seeds, shaders, hashes and tests are unaffected. The packed shader header is
  committed so the build itself needs no Python; only regeneration does.
