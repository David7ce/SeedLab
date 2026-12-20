# SeedLab 64K Intro (`seedlab64k.exe`)

Standalone Windows x64 64K Intro, separate from the main `seedlab.exe` runtime. It renders one fixed
960x540 animated scene — a procedural volcanic coast with fBm terrain, ray-marched terrain shadows, reflective
water with foam, layered clouds, glowing lava crater and slope veins, a volumetric ash plume and three neon rings
orbiting the volcano — while the camera slowly orbits, with a synthesized stereo audio loop.

- **Platform:** Windows x64, MSVC build only (`if(MSVC AND WIN32)` in `CMakeLists.txt`); Vulkan 1.1+ via
  `vulkan-1.dll` at runtime, optional `winmm.dll` playback; no CRT, STL, SDL, JSON/seed loader or external asset
  files. Runs until `Esc` or close.
- **Space budget:** CTest `intro64k-size` enforces **≤ 65,536 bytes** on disk. Current build:
  **36,352 bytes** (55.5% of budget, 29,184 bytes free): 20,696 bytes packed SPIR-V + 15,656 bytes runtime/PE
  (including audio synth). The raw SPIR-V shader is 65,144 bytes and is embedded raw-deflate compressed (decoded at
  startup by the tiny inflate in `main.cpp`); no external packer/UPX. Heavy shader helpers use `[noinline]` so
  Slang `-O2` keeps the raw SPIR-V compact (without it the same shader is ~142 KB).
- **Source:**
  - `intro64k/main.cpp` — minimal Win32 window + dynamic Vulkan loader + compute dispatch + blit/present +
    embedded inflate decoder + procedural audio synth/streaming via dynamic `winmm.dll` (no CRT; custom
    `memset`/`memcpy`/entry point; missing sound device never blocks rendering).
  - `shaders/intro64k.slang` — standalone compact compute shader (does not import `common.slang`; fixed scene
    constants, no seed file or runtime options).
  - `intro64k/shader_data.inc` — generated C array of the raw-deflate compressed SPIR-V.
  - `intro64k/check_size.cmake` — CTest helper enforcing the 64 KiB budget.
- **Scene:** 5-octave fBm island, 110-step adaptive terrain march + 6-step refine, 12-step shadows, multi-octave
  water normals with terrain reflections/Fresnel/foam/sun sparkle, warped layered fBm3 clouds and sun glow, dark
  volcanic cone with crater lava/veins, 16-sample volumetric eruption plume with embers/underglow, three orbiting
  neon torus rings with additive halo, fog, ACES, vignette and 1/255 dither.
- **Audio:** 8 s stereo 44.1 kHz 16-bit loop synthesized at startup (~32 ms measured) into ~1.4 MiB BSS: 120 BPM
  Am-F-C-G pad, bass pulse, arp pluck, kick/snare/hat and ping-pong echo; two 4 s buffers are queued and
  re-submitted from the frame loop. No audio file asset; fixed level (no mute/volume/device selection).
- **Build:** `pwsh build.ps1` builds `build\seedlab64k.exe` and runs `ctest -R intro64k-size`.
- **Regenerate embedded shader after editing `shaders/intro64k.slang`:**

```powershell
$slang = Join-Path $env:LOCALAPPDATA 'SeedLab\cache\slang\bin\slangc.exe'
& $slang shaders\intro64k.slang -target spirv -profile spirv_1_5 -entry main -stage compute `
    -fvk-use-entrypoint-name -O2 -o build\intro64k.spv
python scripts\pack-intro64k.py build\intro64k.spv intro64k\shader_data.inc
pwsh build.ps1
```

- **Limits:** fixed 960x540 window, single scene, no text/logo, no CPU fallback, no resize handling; audio has no
  mute/volume/device selection and plays whenever a default output device exists; the main `seedlab.exe` engine,
  seeds, shaders, hashes and tests are unaffected. The packed shader header is committed so the build itself needs
  no Python; only regeneration does. Verified on RTX 2060 SUPER / Windows x64 MSVC only (no second GPU yet).
