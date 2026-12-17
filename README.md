# SeedLab

SeedLab is an experimental computational synthesis system. It discovers, represents, executes, measures and
optimizes computational processes (seeds) that produce complex digital results. The first domain is procedural
landscape synthesis with real-time GPU graphics; the long-term objective is a system that can discover better ways
to produce a specified result, independently of any particular AI provider.

This repository is the **initial bootstrap (v0.1.0, M0 complete, M1 in progress)**. It contains a small, working,
measurable foundation, not an editor, game engine or content generator:

- A versioned JSON seed format (v2; v1 seeds remain loadable) with validation, canonical serialization and a
  SHA-256 seed identifier.
- Deterministic hashing, RNG and procedural operations (value noise, fBm, ridged fBm, domain warp, heightfield
  intersection, lighting, shadows, sky, fog and a flat water surface).
- Deterministic spatial anti-aliasing: R2-jittered sub-pixel samples with a per-pixel hash rotation
  (`execution.samples`, 1..16, `--samples` override), implemented identically in the CPU reference and GPU shader.
- A Vulkan 1.3 compute backend (Slang → SPIR-V, RTX 2060 SUPER verified) and a CPU reference implementation of
  every mathematical operation used by the shader.
- A CLI for `info`, `validate`, `render`, `benchmark`, `experiment` and an optional `preview` window.
- Benchmarking with CPU wall time, Vulkan GPU timestamps, memory/VRAM measurements and determinism checks.
- A first deterministic experiment runner: generate candidates, render, compare against the baseline, record
  multi-objective measurements, mark the Pareto frontier and preserve the best candidate seed and image.
- CTest unit tests, including a CPU-vs-GPU cross-backend tolerance test.

See [`docs/ROADMAP.md`](docs/ROADMAP.md), [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md),
[`docs/SEED_FORMAT.md`](docs/SEED_FORMAT.md), [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md),
[`docs/EXPERIMENTS.md`](docs/EXPERIMENTS.md) and [`docs/DECISIONS.md`](docs/DECISIONS.md).

## Non-goals (at this stage)

SeedLab is not a game engine, a 3D editor, a dashboard, a universal simulation platform or an autonomous AI
research system. There is no CUDA requirement, no external engine, no UI framework and no mandatory LLM at
runtime. Heavyweight visuals (vegetation, hydraulic erosion, fluid simulation, volumetric clouds) are deliberately
out of scope for the first milestone.

## Requirements and verified environment

Verified on:

| Component | Verified version / note |
| --- | --- |
| OS | Windows 11 |
| Compiler | Visual Studio 2026 18.13.2 (MSVC 19.52), C++23 |
| CMake / Ninja | CMake 4.4.4, Ninja from Visual Studio |
| GPU | NVIDIA GeForce RTX 2060 SUPER, driver 621.47, Vulkan 1.4.357 (Vulkan 1.3 device features) |
| Slang | 2026.24.1 (`tools/slang/bin/slangc.exe`, downloaded by `scripts/bootstrap.ps1`) |
| SDL3 | 3.4.22, fetched by CMake FetchContent (static) |
| Vulkan-Headers / volk | 1.4.370.0, fetched by CMake FetchContent |
| RAM | 16 GB |

Nothing is installed system-wide. `scripts/bootstrap.ps1` downloads pinned Slang (SHA-256 checked) into
`tools/slang/`; optionally `-Validation` downloads the Vulkan SDK copy with validation layers into
`tools/VulkanSDK/`. CMake fetches SDL3, Vulkan-Headers and volk at configure time.

Linux is intended to work with the same CMake files (GCC/Clang C++23, `slangc` on `PATH` or `VULKAN_SDK`,
Ninja, SDL3's usual X11/Wayland development packages), but **has not yet been built or run on Linux**. There is no
Windows-only API in the SeedLab code.

## Build and test

```powershell
pwsh scripts/bootstrap.ps1        # first time: pinned Slang compiler in tools/slang
pwsh build.ps1                    # configure + build + CTest
pwsh build.ps1 -Run               # ... and render seeds/landscape.seed.json to landscape.png
pwsh build.ps1 -Clean             # remove build/ first
pwsh scripts/bootstrap.ps1 -Validation   # optional: Vulkan validation layers
```

Build artifacts go to `build/`, compiled shaders to `build/shaders/`. `SEEDLAB_SHADERS` or `--shaders DIR`
overrides shader lookup (default: `shaders/` next to the `seedlab` executable, then `./shaders`).

## Usage

```powershell
build\seedlab.exe info
build\seedlab.exe validate seeds\landscape.seed.json
build\seedlab.exe render seeds\landscape.seed.json --output landscape.png
build\seedlab.exe render seeds\landscape.seed.json --samples 1 --output landscape-noaa.png
build\seedlab.exe render seeds\landscape.seed.json --backend cpu --output landscape-cpu.png
build\seedlab.exe benchmark seeds\landscape.seed.json
build\seedlab.exe benchmark seeds\landscape.seed.json --samples 1
build\seedlab.exe benchmark seeds\landscape.seed.json --backend cpu --width 640 --height 360 --frames 3
build\seedlab.exe experiment seeds\landscape.seed.json --output experiments\run
build\seedlab.exe preview seeds\landscape.seed.json
```

Run `build\seedlab.exe help` for all options. Common options: `--backend gpu|cpu`, `--width/--height`,
`--scale`, `--samples`, `--threads`, `--shaders`, `--validate`.

`render` prints backend/device/driver, seed id, resolution, executed AA sample count, wall time, GPU pass time
(Vulkan timestamp), host and GPU memory figures, VRAM used by the process (when `VK_EXT_memory_budget` is
available), the SHA-256 of the output RGBA bytes and the output path. `benchmark` prints mean/median/p95/min/max
and can write a JSON report with `--json`.

The sample seed is [`seeds/landscape.seed.json`](seeds/landscape.seed.json) (v2, seed id
`36585f3dbcdc032d4bbe0ed08aa16030755cdc2c726c266543953cde092f94be`): an alpine lake at golden hour with ridged
fBm terrain, a configurable low sun, sky gradient, height fog, soft terrain visibility, snow/rock/grass shading,
a flat reflective water plane and 4-sample spatial antialiasing. The rendered sample is `landscape.png`
(1280×720, image hash `3f38e4101d723cfed580932285075f536a10f810a44c2c89b0a406e86e9de76c`).

`preview` is optional and secondary to the CLI. It opens a window (SDL3 + Vulkan swapchain) rendering the seed
with the GPU backend: Left/Right change sun azimuth, Up/Down sun elevation, `+`/`-` exposure, `R` resets, `S`
writes `preview.png`, `Esc` quits. It does not persist seed edits.

## Reproducibility

- A seed's identifier is the SHA-256 of its canonical JSON serialization (`validate` prints it; `render` reports
  it with the backend, resolution, device/driver and output image SHA-256).
- Within one backend and device/driver, the same seed, backend, resolution and AA sample count reproduce the same
  image bytes (`benchmark` verifies this by rendering twice and comparing hashes). Executed resolution is the seed
  resolution × scale, overridden by `--width/--height`; executed AA sample count is `--samples` or
  `execution.samples` (seed v2). Execution overrides are reported separately from the seed id.
- CPU and GPU implementations agree closely but are not guaranteed byte-identical because of float rounding:
  measured 128×72 comparison (4 AA samples) is MAE 0.0288/255, RMSE 0.1746/255, PSNR 63.29 dB. This cross-backend
  check runs in CTest as `backend-cpu-gpu-match`.
- Seed format v2 adds `execution.samples`; v1 seeds still load with one sample per pixel, preserving their
  canonical v1 bytes and ids. `validate` reports the seed id and format version.
- RNG and hash functions are bit-identical between C++ and Slang (`core::pcgHash`, `hash2`, `valueNoise`).

## Measured performance (RTX 2060 SUPER, 1280×720, 4 AA samples, warmup 10 / 60 frames)

| Backend | Wall ms mean | GPU ms mean | GPU p95 | Throughput | Process VRAM |
| --- | --- | --- | --- | --- | --- |
| GPU (Vulkan compute) | 18.87 | 18.70 | 20.34 | 48.84 MPix/s | 9.8 MiB |
| GPU, 1920×1080 (30 frames) | 38.89 | 38.71 | 40.87 | 53.32 MPix/s | 14.4 MiB |
| CPU reference (12 threads, 3 frames) | 2307.07 | — | — | 0.40 MPix/s | — |

Single-sample comparison (same seed, `--samples 1`): GPU 720p wall 4.64 ms / GPU 4.50 ms (198.79 MPix/s, image
hash unchanged from the pre-AA render); CPU 720p wall 614.72 ms (1.50 MPix/s). Four-sample AA costs ≈4.07×
single-sample wall time and makes the GPU ~122× faster than the CPU at 720p. Full methodology, memory figures,
backend agreement and experiment results are in [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md).

## Project layout

```
seeds/landscape.seed.json       sample seed (format seedlab.seed v2, 4 AA samples)
shaders/common.slang            shared Globals layout + deterministic hashes/noise
shaders/landscape.slang         GPU compute shader (mirrors the CPU reference math)
src/core/                       types, math, SHA-256/PCG hashes, PCG32 RNG, JSON DOM/parser
src/seed/                       seed structs, strict loader/validator, canonical JSON, seed id
src/synthesis/                  procedural landscape operations (CPU reference) + candidate generation
src/runtime/                    backend boundary, CPU renderer, session, GPU session
src/graphics/                   Vulkan device (headless + window), compute renderer, PNG writer
src/optimization/               image metrics, benchmark statistics, experiment runner
src/cli/main.cpp                command-line interface and optional preview
tests/                          unit tests + CPU/GPU cross-backend check
docs/                           architecture, roadmap, decisions, benchmarks, seed format, experiments
scripts/bootstrap.ps1           pinned tool download (Slang, optional Vulkan validation)
build.ps1                       configure, build, test helper for Windows
experiments/run/                generated example experiment (ignored by git)
```

## Known limitations

- Static single frame; no temporal evolution, animation, temporal antialiasing or progressive refinement.
- Spatial anti-aliasing is available (deterministic R2-jittered samples, 1..16, default 4 in the sample seed) but
  costs nearly linearly with sample count (~4× at 4 samples); within a single sample the heightfield march can
  still show slight stair-stepping on grazing silhouettes (documented in `docs/ARCHITECTURE.md`). Objective AA
  error against a 16-sample CPU reference at 96×54 decreases with samples: 1→3.10/255, 2→2.31/255, 4→1.34/255,
  8→0.72/255 mean absolute error (`aa-quality-check` test); no perceptual metric beyond pixel error yet.
- The CPU reference is single-threaded per pixel, includes AA sample work, and is much slower than the GPU (~122×
  slower at 720p with 4 samples); it is a correctness reference, not a performance target.
- Energy consumption is not measured (no counter is exposed through Vulkan); multi-objective records preserve the
  raw measured metrics and mark energy as unavailable.
- Linux is untested; AMD/Intel GPUs are supported in principle by Vulkan but untested; no CPU SIMD path yet.
- The seed format is a readable JSON v2 development representation; it is versioned and v1-compatible but not
  compact.
- The experiment runner uses a simple deterministic scalar score for choosing one best candidate; the Pareto
  frontier and raw measurements are preserved so the choice can be re-evaluated.

## Licence

MIT — see [`LICENSE`](LICENSE).
