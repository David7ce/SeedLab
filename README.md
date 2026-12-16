# reality-engine

A small native, GPU-first procedural graphics engine for demoscene-style productions: C++23, Vulkan 1.3 compute,
Slang shaders, SDL3 and miniaudio. No textures, models or audio files: everything is generated.

The first scene: a gyroid shell around a pulsing core, three rings, a pillar field, a million particles in spiral arms,
light shafts in fog, and a 128 BPM soundtrack that drives all of it (intro, build, drop, break).

## Build and run (Windows)

Needs Visual Studio 2022 with C++ (its CMake and Ninja are enough), git and PowerShell 7.

```powershell
pwsh build.ps1 -Run                          # first run downloads Slang and the libraries
pwsh scripts/bootstrap.ps1 -Validation       # optional: Vulkan validation layers, copied into tools/
```

Nothing is installed system-wide. Versions are pinned in `CMakeLists.txt` and `scripts/bootstrap.ps1`.

## Linux

Not yet built or run on Linux. The code uses no Windows API and the CMake file has the GCC/Clang branch; you need
`slangc` on `PATH` (or `VULKAN_SDK` set), a C++23 compiler, Ninja and SDL3's usual X11/Wayland development packages.

## Options

`build/reality-engine --help` lists them. The useful ones:

| Option | Use |
| --- | --- |
| `--bench 1200 --time 30` | GPU time per pass, CPU time and VRAM, without vsync or audio |
| `--screenshot out.png --time 33` | render one deterministic instant |
| `--wav track.wav` | export the soundtrack |
| `--validate` | Vulkan validation and synchronisation checks (set `VK_LAYER_PATH=tools\VulkanSDK\Bin`) |
| `--particles`, `--volume-steps`, `--scale` | quality against cost |

Keys: space pause, `f` fullscreen, `r` reload shaders (after `cmake --build build --target shaders`), left/right jump
8 bars (with `--no-audio`), escape quit.

## Measured

RTX 2060 SUPER, Windows 11, driver 621.47, 1,048,576 particles, `--bench 900`/`1200 --time 30`:

| Render size | GPU ms (mean) | p95 | VRAM of the process |
| --- | --- | --- | --- |
| 1920×1080 | 3.63 | 4.14 | 142 MiB |
| 2560×1440 | 5.58 | 6.14 | 223 MiB |
| 3840×2160 | 10.42 | 10.89 | 435 MiB |
| 1080p, 4,194,304 particles | 6.86 | 7.37 | 241 MiB |

CPU recording and submission: about 0.1 ms per frame.

Design and trade-offs: [`docs/architecture.md`](docs/architecture.md). Licence: MIT.
