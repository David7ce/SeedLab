# SeedLab

[![CI](https://github.com/David7ce/SeedLab/actions/workflows/ci.yml/badge.svg)](https://github.com/David7ce/SeedLab/actions/workflows/ci.yml)

SeedLab is an experimental computational synthesis system. It discovers, represents, executes, measures and
optimizes computational processes (seeds) that produce complex digital results. The first domain is procedural
landscape synthesis with real-time GPU graphics; the long-term objective is a system that can discover better ways
to produce a specified result, independently of any particular AI provider.

This repository is the **initial bootstrap (v0.1.0; M0 complete, M1 in progress)**. It is a small, working,
measurable foundation, not an editor, game engine or content generator:

- A versioned JSON seed format (**v13**; v1-v12 seeds remain loadable) with validation, canonical serialization
  and a SHA-256 seed identifier.
- Deterministic hashing, RNG and procedural operations: value noise, fBm, ridged fBm, domain warp, heightfield
  ray marching, lighting, soft terrain shadows, sky, sun, height fog, flat procedural water, **spectral (sum-of-waves)
  ocean water with finite-depth dispersion (v4)**, **deterministic 2D shallow-water simulation (v5)**, a
  **unified stylized effective-field model (v6: gravity, wind/gusts, electric/magnetic Lorentz forces, charged
  falling objects with zero-mean splash kernels)**, **water optics (v7: Beer-Lambert depth absorption, Snell
  refraction of the seabed view, Schlick Fresnel)**, **declarative world operations (v8: valley/river carve,
  volcano cone/crater, snow/glacier materials, dense/dark clouds, rain/hail/snow overlay + rain water source)**,
  **SDF/CSG geometry (v9: spheres/ellipsoids, boxes, n-gonal prisms/pyramids/polygon plates, torus, capsule,
  hyperboloid, platonic solids, union/subtract/intersect)**, **slice 3 world ops (v10: local 3D ellipsoid cave
  cavities, forest canopy material, emissive animated lava, eruption plume)**, procedural clouds and ecosystem
  palettes.
- Optional **v13 cached-terrain fast path** (`execution.terrain_cache`): a deterministic 1024×1024 static
  terrain+world-op grid is sampled bilinearly by CPU reference and GPU shader; measured ~72% lower wall time and
  ~76% lower J/frame on representative seeds (with a small MAE 1.0–2.1/255 fidelity trade-off), while v1-v12
  seeds stay analytic and bit-identical.
- Temporal evolution: deterministic camera orbit sway, animated water ripples, drifting clouds and a fixed-step
  stateful shallow-water solver driven by simulation time `t` (`--time`; state replayed/advanced deterministically).
- Deterministic spatial anti-aliasing: R2-jittered sub-pixel samples with a per-pixel hash rotation
  (`execution.samples`, 1..16, `--samples` override), identical in CPU reference and GPU shader.
- A Vulkan 1.3 compute backend (Slang → SPIR-V, RTX 2060 SUPER verified) and a CPU reference implementation of
  every shader operation.
- Clip export with `seedlab video` (deterministic frame sequence piped to `ffmpeg` → H.264 MP4) and a live,
  animated `preview` window (SDL3 + Vulkan swapchain).
- A standalone **64K Intro** target `seedlab64k.exe` (Windows x64 MSVC only, **36,352 / 65,536 bytes**): fixed
  960x540 animated volcanic-island scene with fBm terrain/shadows, water with terrain reflections and foam,
  layered clouds, lava crater and veins, a volumetric ash plume and three glowing neon orbiting rings, plus a
  procedurally synthesized 8 s stereo audio loop; compact embedded deflate-compressed Slang shader and a CRT-free
  dynamic-Vulkan/WinMM runtime ([`intro64k/README.md`](intro64k/README.md), D36/D37).
- A CLI for `info`, `validate`, `render`, `benchmark`, `experiment`, `generate` (deterministic procedural motifs
  plus optional offline LLM authoring adapters, D28/D31), `synthesize` (bounded goal -> candidates -> validate ->
  render/measure -> archive loop with procedural, deterministic execution/visual/mixed/world mutation,
  two-seed crossover or optional provider/AI proposers, visible-difference gate, guided feedback/Pareto
  objectives, D38–D43/D46), `video`, `preview`,
  plus CTest unit tests, including CPU-vs-GPU checks and an objective AA-quality check.
- Benchmarking with CPU wall time, Vulkan GPU timestamps, memory/VRAM measurements, determinism checks, image
  metrics (MAE/RMSE/PSNR plus SSIM and edge error, D35), and a deterministic experiment runner with Pareto
  frontier + best-candidate preservation.

See [`docs/HANDOFF.md`](docs/HANDOFF.md) (handoff for Claude Code / future agents),
[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md),
[`docs/SEED_FORMAT.md`](docs/SEED_FORMAT.md), [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md),
[`docs/EXPERIMENTS.md`](docs/EXPERIMENTS.md), [`docs/DECISIONS.md`](docs/DECISIONS.md),
[`docs/RESEARCH.md`](docs/RESEARCH.md), [`intro64k/README.md`](intro64k/README.md),
[`docs/SYNTHESIS_ENGINE.md`](docs/SYNTHESIS_ENGINE.md) and the active
[`docs/plans/synthesis-engine/TASK_GUIDE.md`](docs/plans/synthesis-engine/TASK_GUIDE.md) task guide.

## Non-goals (at this stage)

SeedLab is not a game engine, a 3D editor, a dashboard, a universal simulation platform or an autonomous AI
research system. There is no CUDA requirement, no external engine, no UI framework and no mandatory LLM at runtime.
Heavyweight visuals (vegetation, hydraulic erosion, fluid simulation, volumetric clouds) are deliberately out of
scope for the first milestone.

## Requirements and verified environment

| Component | Verified version / note |
| --- | --- |
| OS | Windows 11 |
| Compiler | Visual Studio 2026 18.13.2 (MSVC 19.52), C++23 |
| CMake / Ninja | CMake 4.4.4, Ninja from Visual Studio |
| GPU | NVIDIA GeForce RTX 2060 SUPER, driver 621.47, Vulkan 1.4.357 (Vulkan 1.3 device features) |
| Slang | 2026.24.1 (`%LOCALAPPDATA%\SeedLab\cache\slang\bin\slangc.exe`, downloaded by `scripts/bootstrap.ps1`) |
| SDL3 | 3.4.22, fetched by CMake FetchContent (static) |
| Vulkan-Headers / volk | 1.4.370.0, fetched by CMake FetchContent |
| Video export (optional) | `ffmpeg` with `libx264` on `PATH`, or pass `--ffmpeg PATH` |

Nothing is installed system-wide and no tool binaries live in the synced repo tree. `scripts/bootstrap.ps1`
downloads pinned Slang (SHA-256 checked) into the regenerable cache **`%LOCALAPPDATA%\SeedLab\cache`**
(`slang/`); `-Validation` optionally adds the Vulkan SDK copy with validation layers there (`VulkanSDK/`);
`-Force` re-downloads the requested tools. Override the cache location with `SEEDLAB_CACHE_DIR` (Linux default:
`~/.cache/seedlab`). A legacy `tools/` folder next to the repo is migrated automatically.
CMake fetches SDL3, Vulkan-Headers and volk into the same cache (`fetchcontent/`), so `build.ps1 -Clean` keeps the
dependencies. `build/` (CMake build output), `experiments/`, `*.png`, `*.mp4` and `*.wav` are the only generated
paths inside the repo; FreeFileSync should exclude those (no long `tools/` exclusion is needed).
Linux/WSL2 is verified with GCC 15, CMake + Ninja and `scripts/bootstrap.sh` (pinned Slang, SHA-256 checked, same
cache layout). The WSL2 run used Mesa `llvmpipe` Vulkan and passed all tests, including CPU/GPU parity (llvmpipe
is software rendering, so timings/energy there are not comparable to native NVIDIA). GitHub Actions runs Windows
and Ubuntu builds in `.github/workflows/ci.yml`; GPU parity tests skip via return code 77 when no Vulkan device is
available.

## Build and test

```powershell
pwsh scripts/bootstrap.ps1        # first time: pinned Slang compiler in the tool cache
pwsh scripts/bootstrap.ps1 -Validation   # optional: + Vulkan validation layers
pwsh scripts/bootstrap.ps1 -Force # re-download the requested tools
pwsh build.ps1                    # configure + build + CTest (Windows also builds seedlab64k.exe)
pwsh build.ps1 -Run               # ... and render seeds/landscape.seed.json to landscape.png
pwsh build.ps1 -Clean             # remove build/ first
build\seedlab64k.exe              # standalone 64K Intro (960x540 + synthesized audio; Esc quits)
```

`build.ps1` also builds `seedlab64k.exe` on Windows/MSVC and runs `intro64k-size` (≤ 65,536 bytes). On Linux the
64K target is omitted. Regenerate its embedded shader after editing `shaders/intro64k.slang`:

```powershell
$slang = Join-Path $env:LOCALAPPDATA 'SeedLab\cache\slang\bin\slangc.exe'
& $slang shaders\intro64k.slang -target spirv -profile spirv_1_5 -entry main -stage compute -fvk-use-entrypoint-name -O2 -o build\intro64k.spv
python scripts\pack-intro64k.py build\intro64k.spv intro64k\shader_data.inc
```

Linux / WSL2 (Ubuntu; X11/Wayland dev headers are needed for SDL3 to configure):

```bash
sudo apt-get install -y build-essential cmake ninja-build pkg-config \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev \
  libxtst-dev libxkbcommon-dev libwayland-dev
bash scripts/bootstrap.sh
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux
ctest --test-dir build-linux --output-on-failure
```

Build artifacts go to `build/`, compiled shaders to `build/shaders/`. `SEEDLAB_SHADERS` or `--shaders DIR`
overrides shader lookup (default: `shaders/` next to the `seedlab` executable, then `./shaders`).

## Usage

```powershell
build\seedlab.exe info
build\seedlab.exe validate seeds\coast.seed.json
build\seedlab.exe validate seeds\landscape.seed.json

# Static renders (GPU default; --backend cpu for reference)
build\seedlab.exe render seeds\coast.seed.json --output coast.png
build\seedlab.exe render seeds\swell.seed.json --output swell.png
build\seedlab.exe render seeds\shallow.seed.json --output shallow.png
build\seedlab.exe render seeds\shallow.seed.json --time 2 --output shallow_t2.png
build\seedlab.exe render seeds\currents.seed.json --time 3 --output currents.png
build\seedlab.exe render seeds\optics.seed.json --time 3 --output optics.png
build\seedlab.exe render seeds\world.seed.json --time 3 --output world.png
build\seedlab.exe render seeds\geometry.seed.json --time 3 --output geometry.png
build\seedlab.exe render seeds\volcano.seed.json --time 3 --output volcano.png
build\seedlab.exe render seeds\undersea_cave.seed.json --time 3 --output undersea_cave.png
build\seedlab.exe render seeds\archipelago.seed.json --time 3 --output archipelago.png
build\seedlab.exe render seeds\glacier.seed.json --time 3 --output glacier.png
build\seedlab.exe render seeds\canyon.seed.json --time 3 --output canyon.png
build\seedlab.exe render seeds\archipelago_cached.seed.json --time 3 --output archipelago_cached.png
build\seedlab.exe render seeds\glacier_cached.seed.json --time 3 --output glacier_cached.png
build\seedlab.exe render seeds\swell.seed.json --time 3.5 --output swell_t3.png
build\seedlab.exe render seeds\landscape.seed.json --samples 1 --output landscape-noaa.png
build\seedlab.exe render seeds\coast.seed.json --backend cpu --width 320 --height 180 --output coast_cpu.png

# Generate procedural world variants (deterministic motifs -> strict v13 seeds, cached terrain)
# Motifs: volcanic-coast, rings-storm, undersea-cave, archipelago, glacier, canyon
build\seedlab.exe generate --list-motifs
build\seedlab.exe generate --motif rings-storm --seed 7 --variants 3 --output worlds

# Contact sheet of generated variants (labeled PNG grid; 3 columns, 320x180 tiles, t=3 by default)
build\seedlab.exe generate --motif archipelago --seed 7 --variants 6 --output worlds --sheet worlds\sheet.png

# Optional offline LLM authoring (D28/D31; strict v13 seeds + provenance sidecar; never used at runtime).
# Needs curl on PATH and DEEPSEEK_API_KEY or ANTHROPIC_API_KEY in the environment (approved models only),
# or a logged-in OpenCode CLI with --provider opencode (no API key, D46).
build\seedlab.exe generate --list-providers
build\seedlab.exe generate --prompt "an icy fjord at dusk with aurora" --provider deepseek --seed 7 --variants 2 --output worlds

# Benchmark
build\seedlab.exe benchmark seeds\coast.seed.json
build\seedlab.exe benchmark seeds\swell.seed.json --warmup 5 --frames 30
build\seedlab.exe benchmark seeds\shallow.seed.json --warmup 5 --frames 30
build\seedlab.exe benchmark seeds\currents.seed.json --warmup 5 --frames 30
build\seedlab.exe benchmark seeds\optics.seed.json --warmup 5 --frames 30
build\seedlab.exe benchmark seeds\world.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\geometry.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\volcano.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\coast.seed.json --samples 1 --warmup 5 --frames 30 --json build\bench.json
build\seedlab.exe benchmark seeds\landscape.seed.json --backend cpu --width 640 --height 360 --frames 3

# Experiment (landscape v2 seed; see EXPERIMENTS.md)
build\seedlab.exe experiment seeds\landscape.seed.json --output experiments\run

# Synthesis loop v0 (D38; offline procedural or optional --provider LLM; never writes seeds/)
build\seedlab.exe synthesize --prompt "calm volcanic coast at dusk" --motif volcanic-coast --seed 3 --variants 2 --output experiments\synthesis
build\seedlab.exe synthesize --prompt "match this reference coast" --motif volcanic-coast --seed 3 --variants 2 --reference-seed experiments\ref.seed.json --objectives wall_ms,mae --max-wall-ms 1000 --backend gpu --output experiments\synthesis-ref
build\seedlab.exe synthesize --prompt "tune base coast" --proposer mutations --base-seed experiments\ref.seed.json --seed 123 --variants 3 --reference-seed experiments\ref.seed.json --objectives wall_ms,mae --output experiments\synthesis-mutations
build\seedlab.exe synthesize --prompt "guided mixed search" --proposer mutations --mutation-space mixed --base-seed experiments\ref.seed.json --seed 123 --variants 2 --rounds 2 --reference-seed experiments\ref.seed.json --objectives wall_ms,mae --output experiments\synthesis-guided
# Breed two small worlds into six distinct-looking children, one contact sheet (D41/D42)
build\seedlab.exe synthesize --prompt "two small worlds as digital DNA" --proposer crossover --base-seed seeds\dna_isle.seed.json --partner-seed seeds\dna_peaks.seed.json --variants 6 --mutations 2 --min-difference default --seed 7 --width 400 --height 225 --time 3 --sheet-columns 4 --output experiments\dna-demo
# Optional offline AI proposer for structures/combinations of already registered operators (D43; approved provider + env key)
build\seedlab.exe synthesize --prompt "river cave with forest and orbiting rings" --proposer ai --provider deepseek --variants 2 --min-difference default --output experiments\synthesis-ai

# Video: deterministic frames piped to ffmpeg (seed duration/fps by default)
build\seedlab.exe video seeds\coast.seed.json --output coast.mp4
build\seedlab.exe video seeds\coast.seed.json --output coast_1080.mp4 --width 1920 --height 1080 --seconds 12 --fps 30 --samples 2

# Live animated preview (Space pause/play; accepts multiple seeds or a directory)
build\seedlab.exe preview seeds\coast.seed.json
build\seedlab.exe play seeds\shallow.seed.json
build\seedlab.exe preview seeds
build\seedlab.exe preview seeds\coast.seed.json seeds\volcano.seed.json seeds\archipelago.seed.json
```

Run `build\seedlab.exe help` for all options. Common options: `--backend gpu|cpu`, `--width/--height`,
`--scale`, `--samples`, `--time`, `--threads`, `--shaders`, `--validate`.

`render` prints backend/device/driver, seed id, resolution, AA samples, time, wall time, GPU pass time (Vulkan
timestamp), host/GPU memory, process VRAM (when `VK_EXT_memory_budget` is available), output image SHA-256 and
path. `benchmark` prints mean/median/p95/min/max and can write JSON with `--json`. `video` prints frame progress,
elapsed time, average frame time and output path.

### Sample seeds and images

- [`seeds/archipelago_cached.seed.json`](seeds/archipelago_cached.seed.json) — **v13 cached fast path (D34)**:
  the archipelago scene with `execution.terrain_cache: true` (binding-7 1024×1024 terrain grid, bilinear CPU/GPU
  sampling, no geometry). Seed id `428bf8dbbf66a2c1da11d03410ac20c0bedcfcd3f937b1424ab34e18116c9844`; rendered still
  `archipelago_cached.png` at `t=3 s` hash `aae58fa27bac871738e0406c16989e572bb8fd7352775bcc60bcebdf55a472b5`.
- [`seeds/glacier_cached.seed.json`](seeds/glacier_cached.seed.json) — **v13 cached fast path (D34)**:
  the glacial fjord with terrain cache plus rotated geometry icebergs. Seed id
  `675eb60d2b3b342f334bbead197aa3805edc08c25680c232d46657d6c9f21d24`; rendered still `glacier_cached.png` at
  `t=3 s` hash `1f3719e308df7626194e2e239b9e6db3a77a59a25af2b7f03ba83a428289c0a1`.
- [`seeds/undersea_cave.seed.json`](seeds/undersea_cave.seed.json) — **v12 gallery (D32)**: tropical shallow sea
  with a large submerged ellipsoidal cave visible through low-absorption water optics, river-carved seabed, three
  charged objects and soft clouds. Seed id
  `45d4cfdde0dd6729d30f1d6d05871e3e267c7f5a20eccb27847b7bb986399524`; rendered still `undersea_cave.png` at
  `t=3 s` hash `ca87e8664885ae90090d31533ab7ef3ddebc56dea055db6f1761aec750e00856`.
- [`seeds/archipelago.seed.json`](seeds/archipelago.seed.json) — **v12 gallery (D32)**: tropical archipelago of four
  volcanic forested islands over turquoise shallow water with erosion and soft clouds. Seed id
  `c6d7e96e3ff3a65162189ef8fa50d68080ece9753a3b4a1e30ba5d175adc4c64`; rendered still `archipelago.png` at
  `t=3 s` hash `be479437df45f9346135b99d79708e43084ad505d688feaba26de265105bd37d`.
- [`seeds/glacier.seed.json`](seeds/glacier.seed.json) — **v12 gallery (D32)**: alpine glacial fjord with
  snow/glacier caps, river valley, dark forest slopes, snowfall, and three rotated geometry icebergs. Seed id
  `229e5e39b00ed10efed43e35fb229417a8330b06c9462a2a01bfaea99625b139`; rendered still `glacier.png` at `t=3 s`
  hash `cb50773879f5547e4073bca3cc71b177cb3c7b028e68a41ec190423183249ca4`.
- [`seeds/canyon.seed.json`](seeds/canyon.seed.json) — **v12 gallery (D32)**: volcanic-palette river canyon at
  sunset with confluent main/tributary valleys, rim forest, wet river beds and low water level inside the gorge.
  Seed id `57d56cdab9186b2a29105037737d7ff08f4f6766a5909095c17e8b0fd8b7add5`; rendered still `canyon.png` at
  `t=3 s` hash `08affe429ff839f4cf80c4527c4cdd38b849ed7e4b046dec99fe489d505c7a96`.
- [`seeds/volcano.seed.json`](seeds/volcano.seed.json) — **v10 slice 3**: volcanic coast with local 3D cave
  cavity (`terrain.cave`), forest canopy (`flora.forest`), emissive animated lava (`material.lava`), eruption
  plume (`weather.eruption`), valley/river, volcano, snow/glacier, dark clouds, charged objects and water optics.
  Seed id `984cab1ebf1bb0efcd1c1a0c897ad87177b22d111cb10bf06c0d0ee8a575236d`; rendered still `volcano.png` at
  `t=3 s` hash `0bf66a145fc2ea31afab542bb27cb29493d4e54f13b6bb2b65904f271a054908`.
- [`seeds/geometry.seed.json`](seeds/geometry.seed.json) — **v9 SDF/CSG geometry**: the world scene plus 10 shapes
  (sphere, box minus sphere, hexagonal prism, pentagonal pyramid, pentagon plate, ellipsoid, hyperboloid, torus,
  icosahedron) sphere-traced/CSG-combined and shaded with the scene. Seed id
  `aaef2919d38362dd026176cf9a558647e914539e2bbe60cdeeff95baf927e735`; rendered still `geometry.png` at `t=3 s`
  hash `c60fd09660e01d76ed3f0a43db923ddef900014b154f61a9f85698bc4fd42f3e`.
- [`seeds/world.seed.json`](seeds/world.seed.json) — **v8 world operations (slice 1)**: the `optics` scene plus
  `world.operations`: meandering river valley carve + wet river channel, volcano cone/crater, snow and glacier
  material caps, dense dark clouds, slanted rain overlay with shallow-water rain source, charged objects and
  water optics. Seed id `fa89c49ed5e94e7047f54bc9bd60c6702c1cb66fe34777e32e410c09f0cabd68`; rendered still
  `world.png` at `t=3 s` hash `4666b056da49292a93d8c5a1d346d9125d06dedf039fd15d2bfb31235b02275f`.
- [`seeds/optics.seed.json`](seeds/optics.seed.json) — **v7 water optics**: the `currents` shallow-water scene
  with `water.optics` enabled (`absorption [0.55, 0.16, 0.07]` per world unit RGB, `ior 1.333`, `fresnel 0.02`):
  seabed visible through depth-absorbed, refracted water with physical Fresnel reflection. Seed id
  `04f152fa467d36dbfcee46db4f2452c816008677c1a0dd0ff4fed5895f44b654`; rendered still `optics.png` at `t=3 s`
  hash `ce7a3a311f3e3ba507b02006b238301c1fd8e7bbfefe76604a86d9b3b4a31c6e`.
- [`seeds/currents.seed.json`](seeds/currents.seed.json) — **v6 unified fields on shallow water**: same coastal
  scene with `fields` (gravity 9.81, wind `[3.5, 0, -2]` with 0.65 gusts, electric `[0.4, 0, 0]`, magnetic
  `[0, 0, 0.35]`, shallow-water wind/electric couplings) and three charged objects (radii 1.3–2.0) that fall,
  deflect under Lorentz/Coulomb forces and splash into the water. Seed id
  `b3010ef453e2c4ad8d9ea6204ead0160068b7d3c2c675060daa41974fb32e075`; rendered still `currents.png` at `t=3 s`
  hash `902f9514fc7c39774e92aee94c07406e51ba258ae9804c6983d7507f58427864`; sample clip `currents.mp4` (4 s,
  30 fps, deterministic frame sequence).
- [`seeds/shallow.seed.json`](seeds/shallow.seed.json) — **v5 shallow-water ocean**: coastal scene with
  `water.model: "shallow"` (2D linear shallow water on a 128×128 staggered C-grid, 320-unit domain, fixed
  `dt = 1/30`, depth 8, initial amplitude 0.9, damping 0.08, periodic walls; deterministic state replay). Seed id
  `31135dc5ef58cab617ef1857d18181747282862effd489d6987123504ff047ff`; rendered still `shallow.png` hash
  `f08600f5abb0478adae02e5b23ec9a4e3625f7e69523cb270650aef2a957685a`; sample clip `shallow.mp4` (4 s, 30 fps,
  1280×720).
- [`seeds/swell.seed.json`](seeds/swell.seed.json) — **v4 spectral ocean**: same coastal mountain range and auto
  ecosystem, now with `water.model: "spectral"` (12 directional waves, 1.8 world-unit amplitude, wavelengths
  10–90, finite-depth dispersion `omega = sqrt(g·k·tanh(k·depth))`, wind 190°, spread 40°). Seed id
  `fab22c99a9862eae8c7031653a18d93f268e3ee31d941974edcbb2aa4abc5b64`; rendered still `swell.png` hash
  `ab686d20e84853d9d4ba31556b115f3ec822705e266959d11036bfd4083893cb`.
- [`seeds/coast.seed.json`](seeds/coast.seed.json) — **v3 coast scene** (flat legacy water): coastal mountain range over an ocean,
  low sun, animated procedural clouds, drifting water ripples, slow camera orbit and `"ecosystem": "auto"`
  (randomly chosen deterministic palette; seed 20 resolves to tropical). Seed id
  `ca42b3af219173d312401e88b90a2115884258586f96d2c9be5f4ab1d35df448`; rendered still `coast.png` (1280×720,
  2 AA samples) hash `ef54fe15fa1ec848222063bb58c5cb89525bdb2b06cdc5742c498f4159797501`; sample clip `coast.mp4`
  (8 s, 30 fps, 1280×720, H.264).
- [`seeds/landscape.seed.json`](seeds/landscape.seed.json) — **v2 alpine lake** legacy seed (4 AA samples, no
  clouds): seed id `36585f3dbcdc032d4bbe0ed08aa16030755cdc2c726c266543953cde092f94be`, rendered still
  `landscape.png` hash `3f38e4101d723cfed580932285075f536a10f810a44c2c89b0a406e86e9de76c`.

Ecosystems: `"alpine"`, `"tropical"`, `"temperate"`, `"volcanic"`, or `"auto"` (derived from `seed`). Change
`"seed"`, camera/sun/water/cloud fields in a copy of a seed to explore; `video` and `preview` use the v3
`animation`/`clouds`/`water_speed` fields for live motion.

### Preview controls

`preview` (alias `play`) opens a window (SDL3 + Vulkan swapchain) rendering the seed with the GPU backend and
animating deterministically when the seed has clouds/camera sway/water motion/shallow-water simulation. It accepts
one or more seed files and/or directories of `*.seed.json` (directory entries sorted by name); `PageUp`/`PageDown`
or `B`/`N` cycle through the loaded gallery (wrapping, resetting time to 0 and unpausing). It shows a
slim English single-line HUD bar (no external font or GUI library): left-aligned status (seed index/name, time, FPS,
speed, PLAY/PAUSE, EROSION ON/OFF) and right-aligned key hints. No last-key echo. Keys: `Space` pause/play,
mouse drag orbit camera, mouse wheel zoom, `,`/`.` step time -/+0.5 s (pauses), `←`/`→` sun azimuth,
`↑`/`↓` sun elevation, `+`/`-` exposure, `[`/`]` playback speed (0.25×–4×), `PageUp`/`PageDown` or `B`/`N`
previous/next seed, `F` fullscreen, `R` reset (current seed, time 0),
`S` save `preview.png` at the current time, `H`/`Tab` show/hide HUD, `F1`/`?` toggle the multi-line help overlay,
`E` toggles erosion on/off for v11 shallow seeds at the same time (replays the simulation deterministically), `Esc`
quit. `pwsh scripts/package.ps1` builds a portable `dist/SeedLab-win64.zip` with the executable, shaders, seeds,
rendered gallery, demo video (when `ffmpeg` is available) and launcher `.cmd` files. Preview options: `--no-hud`
starts hidden, `--fullscreen` starts fullscreen, `--no-vsync` uncaps presentation, `--samples 1` is the fastest
live preview. Static v2 seeds simply show the still frame and update on key edits. Shaders/seed edits are not
persisted. The HUD is a 3×5 bitmap font (2× scale, 20 px bar) drawn into a small host buffer and copied into the
swapchain image (≈5 KiB of executable growth, no dependency).

## Reproducibility

- A seed's identifier is SHA-256 of its canonical JSON (`validate` prints it; `render`/`video` report it with
  backend, resolution, samples, device/driver and output hash).
- Within one backend/device/driver, the same seed, backend, resolution, sample count and time reproduce identical
  image bytes (`benchmark` verifies by double render + hash; `video` frames are deterministic functions of seed and
  time — shallow-water state is advanced/replayed to `floor(time/dt)`).
- CPU and GPU agree closely but not byte-identically due to floating-point rounding: measured 128×72
  `backend-check` with the coast seed (clouds, water motion, auto ecosystem): MAE 0.0312/255, RMSE 0.1768/255,
  PSNR 63.18 dB; swell v4 spectral ocean: MAE 0.0316/255, RMSE 0.1779/255, PSNR 63.13 dB; landscape v2 seed
  (4 samples): MAE 0.0288/255, PSNR 63.29 dB; currents v6 unified fields + shallow objects at `t = 3 s` (90 steps):
  MAE 0.0302/255, RMSE 0.1739/255, PSNR 63.33 dB; optics v7 at `t = 3 s` (90 steps, water optics on): MAE
  0.0316/255, RMSE 0.1778/255, PSNR 63.13 dB; world v8 at `t = 3 s` (90 steps, world ops + rain + materials +
  water optics): MAE 0.0322/255, RMSE 0.1803/255, PSNR 63.01 dB; geometry v9 at `t = 3 s` (90 steps, 10 SDF/CSG
  shapes): MAE 0.0323/255, RMSE 0.1798/255, PSNR 63.03 dB; volcano v10 at `t = 3 s` (90 steps, cave/forest/lava/
  eruption + world/optics): MAE 0.0317/255, RMSE 0.1781/255, PSNR 63.12 dB. The cross-backend tests
  (`backend-cpu-gpu-match`, `backend-cpu-gpu-coast`, `backend-cpu-gpu-swell`, `backend-cpu-gpu-shallow`,
  `backend-cpu-gpu-currents`, `backend-cpu-gpu-optics`, `backend-cpu-gpu-world`, `backend-cpu-gpu-geometry`,
  `backend-cpu-gpu-volcano`) enforce MAE ≤ 3/255, PSNR ≥ 28 dB. Shallow v5 at 128×72,
  `t = 1 s` (30 steps of stateful simulation): MAE 0.0290/255, RMSE 0.1704/255, PSNR 63.50 dB, GPU deterministic.
- Seed format v4 adds `water.model` plus `water.spectral` (waves, amplitude, wavelength range, wind, spread,
  depth) for the spectral ocean; v5 adds `water.model: "shallow"` and `water.shallow` (grid, domain, center, dt,
  depth, initial amplitude, damping, periodic/closed boundary; CFL validated ≤ 0.7); v6 adds `fields` (gravity,
  wind/gust, electric, magnetic, drag, water couplings) and `objects` (up to 8 charged spheres with Lorentz/Coulomb
  forces and splash kernels on shallow water); v7 adds `water.optics` (enabled, RGB absorption per world unit,
  IOR, Fresnel F0); v8 adds `world.operations` (ordered declarative ops: `terrain.valley`, `hydrology.river`,
  `terrain.volcano`, `material.snow`, `material.glacier`, `weather.clouds`, `weather.precipitation`, max 16);
  v9 adds `world.geometry` (max 12 shapes: sphere/ellipsoid/box/prism/pyramid/polygon/torus/capsule/hyperboloid
  and tetrahedron/octahedron/dodecahedron/icosahedron, with combine union/subtract/intersect); v10 extends
  `world.operations` with `terrain.cave`, `flora.forest`, `material.lava`, `weather.eruption`. v12 adds optional
  geometry `rotation`/`spin`/`orbit_*` transforms; v13 adds required `execution.terrain_cache` (true = cached
  terrain fast path, false = analytic; rejected in v1-v12). The flat model is unchanged; `amplitude = 0` /
  `initial_amplitude = 0` are flat-equilibrium invariants. v1-v12 seeds load unchanged and keep their canonical
  bytes/ids and pixels; cached v13 parity checks measured MAE 0.0334/255 (PSNR 62.89 dB) on
  `archipelago_cached` and 0.0306/255 (63.27 dB) on `glacier_cached`.
- AA error vs a 16-sample CPU reference at 96×54 decreases with samples: MAE 3.10 / 2.31 / 1.34 / 0.72 per 255,
  PSNR 30.85 / 33.80 / 38.11 / 42.96 dB, **SSIM 0.9466 / 0.9682 / 0.9884 / 0.9960** and **edge_mae
  2.64 / 1.88 / 1.12 / 0.62 per 255** for samples 1 / 2 / 4 / 8 (`aa-quality-check` test; D35).
- Perceptual/structural image metrics (`ssim`, `edge_mae`) are included in `experiment.json` and CLI tables next to
  MAE/RMSE/PSNR; CPU cost ~70–80 ms per 1280×720 image pair (tooling only, no render change).

## Measured performance (RTX 2060 SUPER)

| Scene / configuration | Wall mean | GPU mean | GPU p95 | Throughput | Process VRAM |
| --- | --- | --- | --- | --- | --- |
| Volcano v10, 1280x720, 2 samples, t=0 (30 frames) | 29.40 ms | 29.17 ms | 30.12 ms | 31.36 MPix/s | 13.4 MiB |
| Geometry v9, 1280x720, 2 samples, t=0 (30 frames) | 32.96 ms | 32.69 ms | 34.34 ms | 27.96 MPix/s | 10.8 MiB |
| World v8, 1280x720, 2 samples, t=0 (30 frames) | 26.25 ms | 26.02 ms | 26.86 ms | 35.11 MPix/s | 10.3 MiB |
| Optics v7, 1280x720, 2 samples, t=0 (30 frames) | 19.29 ms | 18.88 ms | 21.64 ms | 47.77 MPix/s | 11.7 MiB |
| Currents v6, 1280x720, 2 samples, t=0 (30 frames) | 9.71 ms | 9.49 ms | 11.93 ms | 94.88 MPix/s | 9.8 MiB |
| Shallow v5, 1280x720, 2 samples, t=0 (30 frames) | 9.74 ms | 9.37 ms | 10.79 ms | 94.66 MPix/s | 7.9 MiB |
| Swell v4 spectral ocean, 1280x720, 2 samples (30 frames) | 8.90 ms | 8.74 ms | 11.60 ms | 103.59 MPix/s | 7.9 MiB |
| Coast v3, 1280×720, 2 samples (30 frames) | 8.16 ms | 8.01 ms | 10.76 ms | 112.98 MPix/s | 8.1 MiB |
| Landscape v2, 1280×720, 4 samples (60 frames) | 18.87 ms | 18.70 ms | 20.34 ms | 48.84 MPix/s | 9.8 MiB |
| Landscape v2, 1280×720, 1 sample (60 frames) | 4.64 ms | 4.50 ms | 5.13 ms | 198.79 MPix/s | 9.8 MiB |
| Landscape v2, 1920×1080, 4 samples (30 frames) | 38.89 ms | 38.71 ms | 40.87 ms | 53.32 MPix/s | 14.4 MiB |
| Coast video, 1280×720, 2 samples, 30 fps, 240 frames | — | — | — | 31.4 ms/frame end-to-end (7.53 s) | — |
| Shallow video, 1280x720, 2 samples, 30 fps, 120 frames | - | - | - | 34.0 ms/frame end-to-end (4.08 s) | - |

Cached terrain fast path (v13, D34; A/B alternating 3 runs on RTX 2060 SUPER, 1280×720, 2 AA, warmup 10/frames
30): `archipelago` 35.95 → 9.99 ms (-72.2% wall) and 5.126 → 1.182 J/frame (-76.9% energy); `glacier` 35.52 →
9.77 ms (-72.5%) and 4.710 → 1.147 J/frame (-75.6%). Cache build adds ~24 ms once per seed and 4 MiB VRAM; visual
fidelity vs analytic v12 is MAE 2.10/255 (PSNR 33.33 dB) for archipelago and 1.01/255 (34.97 dB) for glacier.

64K Intro (`seedlab64k.exe`, D36/D37; Windows x64 MSVC): **36,352 / 65,536 bytes** (55.5% of budget, 29,184 bytes
free) = 20,696 bytes packed SPIR-V + 15,656 bytes runtime/PE/audio; raw SPIR-V 65,144 bytes (raw-deflate packed
ratio 31.8%; `[noinline]` shader helpers); fixed 960x540 animated window, 8 s synthesized stereo audio loop
(120 BPM Am-F-C-G, 32 ms startup synthesis); temporary instrumentation measured 2.70 ms/frame submit-to-idle
(uncapped, `IMMEDIATE` present) and verified `waveOutOpen=0` with playback advancing; `intro64k-size` CTest
enforces the budget. CTest count: 25 on Windows (including `intro64k-size` and `synthesis-engine-tests`),
24 on Linux CI (Windows-only `intro64k-size` omitted).

Full methodology, profiling/energy tables, memory figures, backend agreement, experiment results and
optimization log are in [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md).

## Project layout

```
seeds/archipelago_cached.seed.json v13 cached terrain fast path: archipelago scene (no geometry)
seeds/glacier_cached.seed.json   v13 cached terrain fast path + geometry icebergs
seeds/undersea_cave.seed.json   v12 gallery: tropical sea + submerged cave visible through water optics
seeds/archipelago.seed.json     v12 gallery: tropical volcanic islands over shallow water with forests
seeds/glacier.seed.json         v12 gallery: alpine glacial fjord, snow, snowfall, rotated iceberg geometry
seeds/canyon.seed.json          v12 gallery: volcanic-palette sunset river canyon with tributary
seeds/volcano.seed.json         v10 sample: slice 3 (cave, forest, lava, eruption) + world/optics
seeds/geometry.seed.json       v9 sample: world scene + SDF/CSG geometry primitives (10 shapes)
seeds/world.seed.json          v8 sample: currents + world operations (valley/river, volcano, snow/glacier, clouds, rain)
seeds/optics.seed.json         v7 sample: currents + water optics (Beer-Lambert, Snell refraction, Fresnel)
seeds/currents.seed.json        v6 sample: coast + shallow water + unified fields + charged objects/splashes
seeds/shallow.seed.json         v5 sample: coast + 2D shallow-water solver (fixed dt, periodic/closed walls)
seeds/swell.seed.json           v4 sample: coast + spectral ocean (sum of waves, finite-depth dispersion)
seeds/coast.seed.json           v3 sample: coast mountains, flat ocean, clouds, animation, auto ecosystem
seeds/landscape.seed.json       v2 sample legacy: alpine lake, 4 AA samples
shaders/common.slang            shared Globals layout (384 B) + GeomShape/WorldOp/SimObject/SimCell/Wave
shaders/landscape.slang         GPU compute shader (legacy, SEEDLAB_WORLD, SEEDLAB_GEOMETRY, SEEDLAB_NEXT variants)
shaders/shallow.slang           shallow-water simulation compute pass (field forcing + splash + rain source)
shaders/objects.slang           charged-object simulation compute pass (gravity, drag, Lorentz, Coulomb, impact)
src/core/                       types, math, SHA-256/PCG hashes, PCG32 RNG, JSON DOM/parser
src/seed/                       seed structs, strict loader/validator (v1..v12), canonical JSON, seed id
src/synthesis/                  procedural landscape operations (CPU reference), clouds, ecosystems, candidates,
                               motif generator, optional offline LLM authoring adapters and bounded
                               `synthesize` loop (GoalSpec -> runSynthesis -> synthesis.json)
src/runtime/                    backend boundary, CPU renderer, Session, resolution/samples/time rules
src/graphics/                   Vulkan device (headless + window), compute renderer, PNG writer
src/optimization/               image metrics, benchmark statistics, experiment runner
src/cli/main.cpp                CLI + video export + live preview + generate contact sheet + synthesize
src/cli/hud.hpp                 tiny dependency-free HUD bitmap font/bar/help panel
src/cli/sheet.hpp               header-only contact-sheet grid composition and label truncation
tests/                          unit tests, CPU/GPU checks, AA quality check
docs/                           architecture, roadmap, decisions, benchmarks, seed format, experiments,
                               synthesis engine, plans (synthesis-engine task guide)
scripts/bootstrap.ps1           pinned tool download (Slang, optional Vulkan validation)
scripts/package.ps1             portable Windows x64 release ZIP (seeds, docs, gallery, demo, 64K intro)
scripts/pack-intro64k.py        packs intro64k.spv into intro64k/shader_data.inc (raw deflate)
intro64k/                       standalone 64K Intro: CRT-free Win32+Vulkan+WinMM runtime, check_size.cmake, README
shaders/intro64k.slang          compact standalone 64K Intro compute shader (no common.slang import)
build.ps1                       configure, build, test helper for Windows
experiments/run/                generated example experiment (ignored by git)
```

## Known limitations

- Water has three models: legacy flat procedural ripples (lake v2 / coast v3, no mass/momentum conservation),
  v4 spectral ocean (sum of 1–16 waves, pure function of time) and v5 linear shallow water (staggered C-grid,
  fixed dt, periodic/closed walls, mass-conserving, damping; v6 adds wind/electric forcing, up to 8 charged
  objects with gravity/drag/Lorentz/Coulomb and splash kernels; still no nonlinear advection, wet/dry shoreline
  or bottom topography). Optional v7 water optics add Beer-Lambert absorption, Snell refraction of the seabed
  view, Schlick Fresnel and depth-tinted colour; no caustics, underwater multiple scattering or total internal
  reflection yet. v8 world operations are a first vertical slice: valley/river height carve with wet river bed,
  volcano cone/crater, snow/glacier albedo caps, cloud overrides/darkness, screen-space rain/hail/snow overlay and
  a uniform rain source in shallow water; v9 adds SDF/CSG geometry shapes ray-marched into the scene; v10 adds
  slice 3: ellipsoid cave cavity carving through terrain (cave walls dark, no full voxel cave system), procedural
  forest canopy material (no per-tree geometry/instancing yet), emissive animated lava disk and analytic eruption
  plume (no fluid/thermal simulation, no ash/ember particles or fire spread). No mesh pipeline, textures,
  arbitrary rotations/transforms, triangles-mesh CSG, physics on geometry, caustics, underwater multiple
  scattering or total internal reflection yet. Flow-solved rivers, flood/wet-dry and nonlinear shallow water are
  later slices. Animation is deterministic motion (camera sway, cloud drift, water advection/waves); no motion blur or temporal
  AA accumulation (spatial AA only). The fixed landscape v2 seed remains static by design.
- Spatial AA costs nearly linearly with sample count (~4× at 4 samples at 720p); grazing silhouettes can still
  show crest skipping within a single sample.
- The CPU reference is single-threaded per pixel, includes AA/cloud work, and is much slower than the GPU
  (~120–280× depending on scene/samples); it is a correctness reference, not a performance target.
- Video export requires an external `ffmpeg` with `libx264`; SeedLab does not bundle it and writes no audio.
- Clouds are a 2D projected fBm layer (no volumetric scattering). Water refraction and absorption are opt-in (v7
  `water.optics`); there are no caustics, underwater multiple scattering or total internal reflection.
- Energy is measured only as an optional NVML GPU board-power estimate over the timed benchmark loop (includes
  idle/desktop draw; no CPU/DRAM energy; unavailable on non-NVIDIA/no-sensor systems).
- Linux, AMD and Intel GPUs are untested here; no CPU SIMD path yet.
- The v6 effective-field model is a deterministic stylized interaction system (gravity/wind treated as effective
  fields alongside E/B), not a claim that gravity/wind are electromagnetism in real physics.
- The seed format is readable JSON (v13); it is versioned and backward-compatible for v1-v12 but not compact.
- The experiment runner uses a simple deterministic scalar score to select one best candidate; the Pareto
  frontier and raw measurements are preserved for re-evaluation.
- Optional offline LLM authoring (D31) requires an external `curl` and a provider API key, accepts only DeepSeek
  V4.1 Flash 1214 and Claude Sonnet 5.6, and live calls have been verified through the OpenCode CLI on Linux and
  Windows; the API-key routes are tested with fake
  transports (no live provider call in CI). Authored drafts are validated/repaired into ordinary strict v13 seeds; their
  `*.provenance.json` sidecar is not part of the seed id or execution.
- v13 cached terrain (`execution.terrain_cache: true`) samples a fixed 1024×1024 grid (~1 world-unit cells),
  falls back to analytic fBm outside the grid, excludes erosion delta from the cache (still added per sample),
  keeps geometry analytic, and costs 4 MiB VRAM while active. Legacy v1-v12 seeds render analytically and remain
  bit-identical.
- 64K Intro (`seedlab64k.exe`, D36/D37) is Windows x64 MSVC-only, fixed 960x540 single scene, no text/logo, no
  CPU fallback or resize handling; its 8 s synthesized audio loop plays at fixed level through dynamic `winmm.dll`
  (no mute, volume or device selection; missing audio never blocks rendering); its embedded
  `intro64k/shader_data.inc` is regenerated manually via `scripts/pack-intro64k.py` after editing
  `shaders/intro64k.slang`. 29,184 bytes of the 64 KiB budget remain free.
- Contact sheets (`generate --sheet`) use fixed 320x180 tiles with 2 AA samples from the seed, 20 px label bars and
  the uncompressed PNG writer (~1 MiB for six tiles); columns, simulation time and backend are configurable.
  Preview gallery selection is session-local and does not persist edits or selection.
- Synthesis Loop (`synthesize`, D38–D43/D46) is bounded to 8 variants x 2 rounds (16 candidates), prompt <=16,384 chars
  and sequential provider calls; it requires v13 seeds (including `--reference-seed`), never writes `seeds/`, and
  has no semantic/vision score or energy constraint in this version (NVML energy remains in `benchmark`).
  `max_gpu_ms` and the `gpu_ms` objective need valid Vulkan timestamps; otherwise candidates/constraint checks are
  reported as `unverified`/`unavailable`. Offline `--proposer mutations` keeps the legacy `execution` space
  (`max_steps`, `shadow_steps`, `octaves`, `samples`), adds `visual` bounded single-knob terrain/sun/atmosphere
  mutations (plus applicable clouds/water amplitude knobs), `mixed` and `world` (world-operation/geometry parameter
  and add/remove changes, `--mutations N`); `--rounds 2` guides deterministic parents by feasibility/local Pareto
  (fallbacks recorded). `--proposer crossover` breeds two v13 seeds by coupled gene groups, and
  `--min-difference` gates `world`/`crossover`/`ai` children with a deterministic CPU visible-difference probe
  (D41/D42). The base is archived but is not an implicit reference. `--proposer ai --provider deepseek|claude|opencode`
  (D43/D46) proposes structures/combinations of already registered operators through the offline `authorSeed`
  adapter (strict v13 validation/repair, provenance, optional `--min-difference`, no generated code); live provider
  quality is not measured, fake transports cover LLM paths except the OpenCode subscription route, and generated
  algorithm/kernel variants remain pending.

## Licence

MIT — see [`LICENSE`](LICENSE).
