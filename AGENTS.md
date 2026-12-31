# AGENTS.md — SeedLab persistent instructions

Engineering standard: follow [STANDARDS.md](https://github.com/David7ce/AgenticHub/blob/main/STANDARDS.md); the rules in this file add to it.

Read `README.md`, `docs/ARCHITECTURE.md`, `docs/DECISIONS.md`, `docs/SEED_FORMAT.md`,
`docs/BENCHMARKS.md`, `docs/EXPERIMENTS.md` and `docs/RESEARCH.md` (prior-art/licensing notes; verify licenses
before porting external code) before changing code.

## What SeedLab is

SeedLab is an experimental computational synthesis system. A **seed** describes a computational process capable of
producing a result; it does not need to store the result. Seeds may contain initial conditions, parameters,
functions, procedural structures, dependencies, execution instructions, deterministic randomness and temporal rules.
The first domain is procedural natural landscapes / demoscene-style real-time graphics. The long-term goal is to
discover better ways to produce a specified result, optimizing multiple objectives (time, memory, GPU resources,
seed/executable size, fidelity, determinism, portability) and exposing trade-offs.

**Not goals now:** game engine, 3D editor, dashboard, universal language/simulation, content generator, mandatory
LLM at runtime, microservices/background daemons. The CLI is the primary interface.
Authoring-layer policy (D28): generated worlds separate prompt/intent (offline, may use an LLM) from execution
(deterministic, never calls an LLM). Approved authoring LLMs for now: DeepSeek V4.1 Flash 1214 and Claude Sonnet 5.6
only; concrete seeds are saved with optional provenance. The optional adapters live in
`src/synthesis/authoring.{hpp,cpp}` (`generate --prompt`, external `curl` + env key, strict v13 validation/repair and
`*.provenance.json` sidecar); never call them from the runtime/shader path.

This repository is at the **initial bootstrap (v0.1.0, milestone M0)**. Preserve its small, measurable foundation
rather than rewriting it into a larger framework.

## Hard invariants

1. **Shader/C++ state stays in step.** `Globals` in `shaders/common.slang` mirrors
   `synthesis::SceneUniforms` in `src/synthesis/landscape.hpp` (25 × 16 bytes = 400 bytes in C++; legacy shaders
   see 24 × 16 = 384 bytes because the trailing `heightCache` vector is compiled only under
   `SEEDLAB_HEIGHT_CACHE`; `static_assert` enforces 400). Change both together and update `makeUniforms`.
   `camFwd.w` carries simulation time, `cloudsA/cloudsB` carry cloud + water-speed params (`cloudsB.w` is the v6
   object count; reserved 0 for legacy seeds), `waterA/waterB` carry water model id/wave count/spectral params,
   `shallowA/shallowB` carry shallow grid/domain/center/depth/damping/boundary (v11 `shallowB.w` = erosion render
   flag), `info.z` = AA samples, `info.w` = resolved ecosystem id, `opticsA` = v7 optics enabled + absorption RGB,
   `opticsB` = v7 ior + fresnel F0, `worldA` = v8 op count, cloud darkness, precipitation kind (0 none/1 rain/2
   hail/3 snow), intensity; `worldB` = v8 precipitation rate, slant, fall speed, reserved; `geomA` = v9 geometry
   count + bounds center xyz; `geomB` = v9 bounds radius + v12 transform flag + reserved; `heightCache` (v13 fast
   shader only) = origin X, origin Z, cell size, enabled (0/1). Binding 2 is a 512-byte storage buffer of `Wave`
   records (16 × 32 B); binding 3 is the current 32-byte-per-cell `SimCell` shallow-water/erosion state buffer
   (grid² cells: eta, u, v, pad, height, sediment, pad1, pad2; v11 height/sediment zero for legacy); binding 4 is
   the current 48-byte `SimObject` buffer (up to 8 objects; zeroed dummy for non-v6 seeds); binding 5 is the
   16 × 48 B `WorldOp` buffer used only by the `SEEDLAB_WORLD` shader variant; binding 6 is the 12 × 96 B
   `GeomShape` buffer used only by the `SEEDLAB_GEOMETRY` shader variant; binding 7 is the 1024 × 1024 float
   (4 MiB) height-cache buffer used only by the `SEEDLAB_HEIGHT_CACHE` fast shader variant (legacy binds a 16-byte
   zero dummy).
2. **CPU reference and GPU shader implement the same math.** `src/synthesis/landscape.cpp` is the reference for
   `shaders/landscape.slang`: hash/noise/fBm, cloud-noise fBm (`cloudNoise`), terrain height/normal, ray marching,
   shadow visibility, sky/clouds, water animation, spectral water (`waterSample`), shallow-water surface
   (`shallowWaterSample`/`shallowEtaAt`), ecosystem palettes (`ecosystemPalette`), fog, ACES tone mapping and
   gamma, plus the shared spatial-AA sample offsets (`sampleOffset`) and object sphere intersection/shading
   (`intersectObjects`/`shadeObject` ↔ `intersectObjects`/`shadeObject` in Slang). Water optics (v7) are
   `shadeWaterOptics` in both `landscape.cpp` and `landscape.slang`: Snell refraction of the view ray, a second
   terrain march for the seabed, Beer-Lambert transmittance `exp(-absorption·dist)` per channel blended with
   `deep`, Schlick Fresnel `F0 + (1-F0)(1-cosθ)^5`. Keep the legacy `shadeWater` function untouched and separate
   from `shadeWaterOptics` (sharing the body changes GPU codegen and breaks legacy bit-identical hashes).
   `src/synthesis/shallow.cpp`
   (`shallowStep`, `simulationStep`/`updateObjects`/`gridStep`) mirrors `shaders/shallow.slang` (`simulate`) and
   `shaders/objects.slang` (`simulate`) for v6 unified fields (spatially modulated wind relaxation, uniform E,
   gravity) and charged objects (drag, Lorentz `E + v×B`, softened Coulomb pairs, zero-mean splash kernels).
   v8 world operations: CPU `worldTerrainOffset`/`sceneTerrainHeight`/`sceneTerrainNormal`/`applyWorldMaterials`/
   `effectiveClouds`/`applyPrecipOverlay` mirror the shader `worldTerrainOffset`/`applyWorldMaterials`, cloud
   darkness, and `applyWeatherOverlay` under `SEEDLAB_WORLD`; shallow rain source is `gridStep(..., rainRate)` ↔
   `shallow.slang` `P.e.w`.
   v9 geometry SDF/CSG: CPU `geometryShapeRadius`/`geometryBounds`/`sd*`/`geometryShapeSdf`/`geometrySdf`/
   `intersectGeometry`/`shadeGeometry` mirror the shader functions under `SEEDLAB_GEOMETRY` (sphere, ellipsoid,
   box, n-gonal prism/pyramid/polygon plate, torus, capsule, hyperboloid, tetra/octa/dodeca/icosa halfspace
   sets; sequential union/subtract/intersect fold; bounding-sphere ray interval + 80-step sphere tracing with
   step 0.75·d and 0.002 hit eps; central-difference normal eps 0.01; albedo 0.82/0.79/0.73 + rim 0.28).
   v10 slice 3 under `SEEDLAB_NEXT`: CPU `applyNextMaterials`/`caveContains`/`caveExitAt`/`resolveCaveHit`/
   `shadeCaveWall`/`applyEruptions` mirror the shader functions (forest canopy valueNoise albedo, lava emissive
   veins with `heat*2.4`, ellipsoid cave cavity removing terrain with ellipsoid exit + cave wall shading, analytic
   volumetric cylinder plume sampled at ray mid-depth, depth-tested, with orange base glow and ember sparks; lava heat halo melts snow/glacier tint; forest edge/altitude noise and slope shade; cave rock noise). `landscape_next.main.spv`
   is compiled with `-DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1 -DSEEDLAB_NEXT=1` and selected for version ≥ 10;
   existing variants keep their preprocessed source unchanged.
   If you change an operation, change both and keep `backend-cpu-gpu-match`, `backend-cpu-gpu-coast`,
   `backend-cpu-gpu-swell`, `backend-cpu-gpu-shallow`, `backend-cpu-gpu-currents`, `backend-cpu-gpu-optics`,
   `backend-cpu-gpu-world`, `backend-cpu-gpu-geometry` and `backend-cpu-gpu-volcano` passing (currently MAE
   ~0.029–0.033/255 for sampling/currents/optics/world/geometry/volcano/erosion, ~0.029/255 for shallow at t=1 s / 30
   steps; threshold in `tests/backend_check.cpp` is MAE ≤ 3/255, PSNR ≥ 28 dB). Do not loosen thresholds to hide
   divergence. With clouds disabled or `time = 0`, and for flat-water seeds, legacy v1–v9 pixels must stay
   bit-identical (verified hashes: landscape `3f38e410…`, coast `ef54fe15…`, swell `ab686d20…`, shallow
   `f08600f5…`, currents `902f9514…`, optics `ce7a3a31…`, world `4666b056…`, geometry `c60fd096…`).
   `landscape.slang` is compiled four times: `landscape.main.spv` (legacy; source-identical path),
   `landscape_world.main.spv` (`-DSEEDLAB_WORLD=1`, v8), `landscape_geo.main.spv`
   (`-DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1`, v9) and `landscape_next.main.spv` (additionally `-DSEEDLAB_NEXT=1`,
   v10; selected for seed version ≥ 10 by `GpuRenderer`).
   Spectral water invariants: `amplitude = 0` ⇒ flat at `water.level`, zero gradient for all t; displacement
   bounded by `amplitude`; deterministic wave table. Shallow invariants:
   `initial_amplitude = 0` ⇒ flat and still forever when no forcing is active; mass `Σeta` conserved for
   periodic/closed walls including wind/electric forcing and splash kernels (zero-divergence/zero-mean in the
   scheme); finite stable energy; CFL ≤ 0.7 validated in seed (using `fields.gravity` in v6+, fixed 9.81 in v5).
   v6 object invariants: deterministic gravity fall, impact turns active off and stops the sphere on the surface,
   one-step splash only, Lorentz force `q/m·(E + v×B)` acts on charged objects and not neutral ones; v6 effective
   fields are a stylized computational model (not a statement that gravity/wind are real electromagnetism). v7
   optics invariants: with optics disabled, v7 output is bit-identical to the same v6 seed; enabled changes the
   image; absorption/IOR/Fresnel params affect it; refraction uses Snell with `ior` (1 = straight ray); fresnel=1
   is pure reflection; all CPU/GPU parity checks pass. v8 world-op invariants: valley/river carve lowers terrain
   along the meandering path, volcano raises a cone minus Gaussian crater, far terrain unaffected (Gaussian `exp`
   terms are skipped at scaled squared distance >= 80, below float ulp, mirrored CPU/GPU); snow/glacier
   tint changes surfaces; weather.clouds overrides coverage/opacity/darkness; precipitation overlay draws
   rain/hail/snow and its `rate` adds uniform mass to shallow water (`ΔΣη ≈ rate·t·cells`); all ops deterministic
   and CPU/GPU parity-checked. v9 geometry invariants: every shape kind renders differently from the bare scene
   and is deterministic; CSG subtract changes the box render; shape bounding sphere covers union of shape bounds;
   geometry is occluded by nearer terrain/water/objects and vice versa; CPU/GPU parity on 10-shape seed. v10
   slice 3 invariants: cave cavity removes terrain at its location and shows dark cave wall; forest canopy, lava
   emission and eruption plume each change the rendered image; all deterministic and CPU/GPU parity-checked.
   v11 erosion invariants: height/sediment start zero, stay bounded (`|height|<=max_delta`, `sediment>=0`), conserve
   `Σ(height+sediment)`, remain zero for flat still water, disabled is a no-op, enabled changes the rendered image;
   CPU/GPU parity on `seeds/erosion.seed.json` (`backend-cpu-gpu-erosion`). v12 geometry transforms: rotation/spin/
   orbit are applied identically on CPU/GPU, orbit bounds cover swept centers, t=0/t=2 differ, legacy geometry v9
   hash/parity unchanged; `backend-cpu-gpu-rings` on `seeds/rings_rain.seed.json`. v13 cached terrain: CPU
   `buildHeightCache`/`sampleHeightCache`/`sceneTerrainHeight` mirror the binding-7 bilinear lookup + analytic
   out-of-bounds fallback + erosion delta added on top; `execution.terrain_cache=true` requires v13 and selects
   `landscape_fast.main.spv` (WORLD+GEOMETRY+NEXT+HEIGHT_CACHE), false/legacy stays analytic; cached parity on
   `seeds/archipelago_cached.seed.json` and `seeds/glacier_cached.seed.json`, while all v1-v12 hashes stay intact.
3. **Determinism.** No global mutable state, no wall-clock or address-dependent randomness in synthesis/metrics.
   Use `core::Rng`/`core::pcgHash` and explicit seeds from the seed file. Tooling timestamps are measurements only.
   The same seed + backend + resolution + device/driver must produce identical image bytes; `benchmark` checks it.
4. **Seed format is versioned.** Current `format = "seedlab.seed"`, `version = 13`, strict known fields,
   canonical serialization and SHA-256 seed id (`src/seed/seed.cpp`). v2 added required `execution.samples`
   (1..16); v3 added `animation`, `clouds`, `ecosystem`; v4 added `water.model` (`flat`/`spectral`) and
   `water.spectral`; v5 adds `water.model: "shallow"` and `water.shallow` (grid, domain/center, dt, depth,
   initial_amplitude, damping, boundary periodic/closed; CFL validated); v6 adds required `fields` (gravity, wind,
   wind_gust, wind_period, electric, magnetic, object_drag, water_wind_coupling, water_electric_coupling) and
   `objects` (up to 8 charged spheres; forbid objects on non-shallow water); v7 adds required `water.optics`
   (enabled, absorption RGB 0..10 per world unit, ior 1..2.5, fresnel 0..1; rejected as unknown field in v1–v6);
   v8 adds required `world` with `operations` array (≤16 registered ops: `terrain.valley`, `hydrology.river`,
   `terrain.volcano`, `material.snow`, `material.glacier`, `weather.clouds`, `weather.precipitation` with
   per-op strict fields; rejected as unknown field in v1–v7); v9 adds `world.geometry` array (≤12 shapes:
   `geom.sphere|ellipsoid|box|prism|pyramid|polygon|torus|capsule|hyperboloid|tetrahedron|octahedron|dodecahedron|icosahedron`
   with `combine` union/subtract/intersect, center and kind-specific fields; first shape must be union; rejected
   in v1–v8); v10 adds world op kinds 7..10: `terrain.cave`, `flora.forest`, `material.lava`,
   `weather.eruption` (strict
   per-op fields; rejected in v1–v9); v11 adds required `water.erosion` object (`enabled`, `capacity`,
   `erode_rate`, `deposit_rate`, `max_delta`, enabled requires shallow water; rejected in v1–v10); v12 adds optional
   per-shape `rotation`/`spin`/`orbit_center`/`orbit_radius`/`orbit_speed`/`orbit_phase` (rejected in v1-v11);
   v13 adds required `execution.terrain_cache` boolean (true = cached 1024x1024 terrain fast path, false =
   analytic; rejected in v1-v12).
   Legacy v1 loads with `samples = 1`; legacy v1-v12 load with defaults/empty
   lists and canonical v1-v12 omit newer sections so old ids survive. Old-version seeds containing newer fields are
   rejected. Any incompatible change bumps `VERSION` and updates `docs/SEED_FORMAT.md`, tests and seeds. Do not
   silently accept unknown fields.
5. **Backend boundary.** `seedlab_core` has no Vulkan/SDL dependency. `seedlab_gpu` owns Vulkan + SDL. CLI and
   optimization code talk to backends through `runtime::Session` / `RenderOptions` / `RenderReport`. The GPU
   renderer is headless-capable (`Device::init(nullptr, ...)`).
6. **No speculative dependencies/abstractions.** Add a library, abstraction or dependency only for a use that
   exists now. Current intentional deps: C++23, CMake, Ninja, Slang, Vulkan 1.3 via volk + headers, SDL3
   (preview + Vulkan WSI), and a tiny in-repo JSON parser + PNG writer (no external JSON/PNG library).
7. **No hardcoded machine-specific paths.** Locate shaders from the executable directory, `SEEDLAB_SHADERS` or
   `--shaders`. `SEEDLAB_SOURCE_DIR` / `SEEDLAB_SHADER_DIR` are compile-time definitions for tests only.
8. **Measure before claiming.** Performance claims require a benchmark run with the documented methodology and an
   entry in `docs/BENCHMARKS.md`. Record raw metrics and trade-offs; do not hide objectives behind a single score.
9. **64K Intro stays standalone and <=64 KiB.** `intro64k/main.cpp` + `shaders/intro64k.slang` build the
   Windows x64 MSVC-only `seedlab64k.exe` (no CRT/STL/SDL/seed runtime; dynamic `vulkan-1.dll`; optional
   dynamic `winmm.dll` procedural audio). CTest `intro64k-size` enforces <=65,536 bytes on disk. The compressed
   SPIR-V lives in committed generated `intro64k/shader_data.inc`, regenerated by `scripts/pack-intro64k.py`
   after shader edits; heavy shader helpers use `[noinline]` to keep SPIR-V small. It is independent of the main
   shader variants, seeds and legacy hashes; changing the intro must never change `seedlab.exe` renders.

## Build and test commands (Windows)

```powershell
pwsh build.ps1                    # configure + build (Release) + CTest (also builds seedlab64k.exe)
pwsh build.ps1 -Run               # ... and render seeds/landscape.seed.json to landscape.png
pwsh build.ps1 -Clean             # clean rebuild
build\seedlab64k.exe              # standalone 64K Intro (960x540 + synthesized audio; Esc quits)
```

`build.ps1` enters the Visual Studio dev shell automatically (VS 2026 here; VS with C++ workload + Ninja). Direct
`cmake --build` from a plain PowerShell session fails because the MSVC include environment is not loaded; use
`pwsh build.ps1` or `Enter-VsDevShell` first.

Linux / WSL2 and CI (Ubuntu runner; X11/Wayland dev headers let SDL3 configure):

```bash
sudo apt-get install -y build-essential cmake ninja-build pkg-config \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev \
  libxtst-dev libxkbcommon-dev libwayland-dev
bash scripts/bootstrap.sh       # pinned Slang into ~/.cache/seedlab (SEEDLAB_CACHE_DIR)
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux
ctest --test-dir build-linux --output-on-failure
```

`.github/workflows/ci.yml` runs the Windows (`build.ps1`) and Ubuntu builds; on runners without a Vulkan device the
`backend-cpu-gpu-*` tests return 77 and CTest reports them skipped. WSL2 with Mesa `llvmpipe` actually passes all 15
tests (software Vulkan; not a performance/energy reference).

Verification after renderer/shader changes:

```powershell
build\seedlab.exe render seeds\landscape.seed.json --output landscape.png
# inspect landscape.png
build\seedlab.exe benchmark seeds\landscape.seed.json --warmup 10 --frames 60
build\seedlab.exe benchmark seeds\landscape.seed.json --backend cpu --warmup 2 --frames 5
ctest --test-dir build --output-on-failure
```

Validation layers:

```powershell
# Tools/deps cache: %LOCALAPPDATA%\SeedLab\cache (override with SEEDLAB_CACHE_DIR; Linux ~/.cache/seedlab).
$env:VK_LAYER_PATH = Join-Path (Join-Path $env:LOCALAPPDATA 'SeedLab\cache') 'VulkanSDK\Bin'
build\seedlab.exe render seeds\coast.seed.json --validate --output build\validate.png
Remove-Item Env:\VK_LAYER_PATH
```

`scripts/bootstrap.ps1` manages Slang and the optional Vulkan SDK in that cache (`-Force` re-downloads, legacy
`tools/` is migrated); CMake FetchContent caches SDL3/Vulkan-Headers/volk in `<cache>/fetchcontent`. Nothing in
the tool cache is committed or synced; `build/`, `experiments/`, `*.png`, `*.mp4`, `*.wav` are the repo-local
generated paths.

Experiment smoke test:

```powershell
build\seedlab.exe experiment seeds\landscape.seed.json --output experiments\run --candidates 6 --seed 1
```

Tests are registered in `CMakeLists.txt` (`core-tests`, `seed-tests`, `synthesis-tests`, `optimization-tests`,
`backend-cpu-gpu-match`, `backend-cpu-gpu-coast`, `backend-cpu-gpu-swell`, `backend-cpu-gpu-shallow`,
`backend-cpu-gpu-currents`, `backend-cpu-gpu-optics`, `backend-cpu-gpu-world`, `backend-cpu-gpu-geometry`,
`backend-cpu-gpu-volcano`, `backend-cpu-gpu-erosion`, `backend-cpu-gpu-rings`, `backend-cpu-gpu-undersea-cave`,
`backend-cpu-gpu-archipelago`, `backend-cpu-gpu-glacier`, `backend-cpu-gpu-canyon`,
`backend-cpu-gpu-archipelago-cached`, `backend-cpu-gpu-glacier-cached`, `aa-quality-check`, `hud-tests`,
`synthesis-engine-tests`, `intro64k-size` on Windows/MSVC only; the backend tests return 77 → CTest skip when no
Vulkan device exists). Add tests for new core logic, seed rules, synthesis operations, physics invariants (flat
equilibrium, mass conservation, CFL/stability, object gravity/Lorentz/Coulomb/splash) and backend consistency.
`backend-check` accepts an optional third argument: simulation time (shallow uses 1.0, currents/optics/world/
geometry/volcano use 3.0). Video export is not in CTest because it needs external `ffmpeg`; verify manually with
a short clip (e.g. `--seconds 1 --fps 10 --width 320 --height 180 --samples 1`).

## Architecture map

| Path | Responsibility |
| --- | --- |
| `src/core/` | math types, SHA-256 + PCG hash, PCG32 `Rng`, JSON DOM/parser/dump, `Image` |
| `src/seed/` | `Seed` structs, loader, validator, canonical/pretty JSON, seed id |
| `src/synthesis/` | procedural landscape operations + `shadePixel` (CPU reference), height cache + shallow-water/erosion solver, `generate` motif/authoring adapters, `explore::generateMutationCandidates` (execution/visual/mixed spaces; legacy `generateCandidates` untouched), `breed` world mutations + two-seed crossover (phase 2c; every child passes a strict load round trip and records its changes), `difference` CPU-probe visible-difference gate (phase 3 first step), `synthesize` bounded synthesis loop (`GoalSpec`/`runSynthesis`/`synthesis.json`, procedural/mutation/crossover/LLM proposers including `ai` registered-operator proposals, guided mutation round 2; compiled in `seedlab_gpu` because it uses `runtime::Session`) |
| `src/runtime/` | `renderCpu`, `Session` (reusable backend), `RenderOptions`/`RenderReport`, resolution rules |
| `src/graphics/` | `vk` device/swapchain/pipeline helpers, `GpuRenderer`, `png.hpp` |
| `src/optimization/` | image metrics/hash (MAE/RMSE/PSNR + SSIM/edge_mae), `runBenchmark`, `runExperiment`, JSON records |
| `src/cli/` | command parsing, reports, HUD + `sheet.hpp` contact-sheet composition, optional multi-seed `preview` loop |
| `shaders/` | Slang source; CMake compiles `landscape.main.spv`, `landscape_world.main.spv`, `landscape_geo.main.spv`, `landscape_next.main.spv`, `landscape_fast.main.spv`, `shallow.simulate.spv` and `objects.simulate.spv` to `build/shaders/`; `intro64k.slang` is a separate compact 64K Intro shader packed into `intro64k/shader_data.inc` |
| `intro64k/` | standalone Windows 64K Intro (`main.cpp` with dynamic Vulkan + winmm synth audio, `shader_data.inc`, `check_size.cmake`, `README.md`); no CRT/SDL/seed runtime |
| `tests/` | standalone test executables (no test framework dependency) |

Current shader pipeline: one compute pass, 8×8 groups, binding 0 uniform buffer (`Globals`, 384 B legacy view /
400 B cached fast view), binding 1 storage image (`R8G8B8A8_UNORM`, `GENERAL` layout), binding 2 storage buffer
(`StructuredBuffer<Wave>`, 16 × 32 B spectral wave table), binding 3 storage buffer (`StructuredBuffer<SimCell>`,
shallow-water state), binding 4 storage buffer (`StructuredBuffer<SimObject>`, 8 × 48 B v6 objects; dummy zeroed
buffer for legacy seeds), binding 5 storage buffer (`StructuredBuffer<WorldOp>`, 16 × 48 B v8 ops, `SEEDLAB_WORLD`
variants only), binding 6 storage buffer (`StructuredBuffer<GeomShape>`, 12 × 96 B v9+ shapes, `SEEDLAB_GEOMETRY`
variant only), binding 7 storage buffer (`StructuredBuffer<float>`, 1024 × 1024 height cache, `SEEDLAB_HEIGHT_CACHE`
variant only), per-pixel loop of `samples` (uniform `info.z`) R2-jittered linear shading evaluations averaged
before tone mapping, optional copy-image-to-buffer readback, Vulkan timestamps over the whole dispatch (including
simulation steps). `GpuRenderer` loads all five `landscape*.main.spv` variants and chooses legacy / world (v8) /
geometry (v9) / next (v10+ analytic or v13 cache=false) / fast (v13 cache=true) per seed.
Simulation time (`camFwd.w`) drives camera orbit sway (computed in `compileScene`),
cloud advection and water ripple advection. Pass ordering and full details are in `docs/ARCHITECTURE.md`.
`seedlab video` renders frames `t = start + frame/fps` through `Session` and pipes raw RGBA to `ffmpeg`
(libx264 → yuv420p MP4); `preview` (alias `play`) advances `previewTime` from the SDL performance counter and
re-renders each frame for animated seeds (Space toggles pause). It draws a slim English single-line HUD bar (`src/cli/hud.hpp`, 3×5
bitmap font at 2×, 20 px high, no external libs) into a host buffer: left-aligned status (seed, time, FPS, speed,
play/pause) and right-aligned key hints; no last-key echo. `H`/`Tab` shows/hides the HUD; `--no-hud` starts
hidden. Preview also supports `[`/`]` playback speed (0.25×–4×), `F` fullscreen, `--fullscreen`, `--no-vsync`,
and `E` toggles `water.erosion.enabled` for v11 shallow seeds at the current time (deterministic replay; HUD/title
show `EROSION ON/OFF`). Preview also supports left-drag orbit, wheel zoom, `,`/`.` time steps (-/+0.5 s, pauses),
multiple seed files and/or `*.seed.json` directories with `PageUp`/`PageDown` or `B`/`N` gallery switching
(wrapping; resets time/pause; HUD/title show `i/N filename`), and `F1`/`?` multi-line help overlay
(`cli::renderHudPanel` in `src/cli/hud.hpp`). `generate --sheet FILE.png` renders generated variants into a labeled
contact-sheet PNG via `runtime::Session` + `cli::composeContactSheet` (`src/cli/sheet.hpp`, 320x180 tiles, default
3 columns, `--sheet-columns`, `--time`, `--backend`, `--shaders`, `--validate`; default seed output `generated/` when
`--sheet` is set without `--output`). `scripts/package.ps1` builds the
portable `dist/SeedLab-win64.zip` (exe, shaders, seeds, docs, gallery, demo video, .cmd launchers).
Keep the HUD dependency-free and tiny (~5 KiB). For shallow-water seeds (v5 and v6), `GpuRenderer` keeps
ping-pong state buffers and object buffers (`shallow.simulate.spv` and `objects.simulate.spv` passes with a float
time push constant) and advances to `floor(time/dt)` steps deterministically, reusing state when time increases and
resetting to the initial state when the seed changes or time goes backwards. `renderCpu` replays from the initial
state to `floor(time/dt)` on every call (reference; slower).

## Extending without rewriting

- **New scene parameter:** add field to seed struct (`src/seed/seed.hpp`), loader parsing + validation
  (`seed.cpp`), canonical JSON, uniforms UBO + `shaders/common.slang` + `makeUniforms`, CPU math and GPU shader,
  tests, `docs/SEED_FORMAT.md` (bump `VERSION` and keep legacy loading policy explicit).
- **New procedural operation:** implement in `src/synthesis/landscape.cpp` and mirror in
  `shaders/landscape.slang` (or a new Slang module/entry registered in `CMakeLists.txt`). Add unit properties
  (range/determinism) in `tests/synthesis_tests.cpp`.
- **New backend:** satisfy the `runtime::Session` semantics (report backend, wall/GPU time, memory, determinism);
  keep it behind `seedlab::runtime`/`graphics` boundaries, not in core. Add cross-backend test.
- **New optimization objective/experiment:** extend `optimization/metrics` or `benchmark` with raw fields, not
  only a composite score; preserve measurements in JSON; update `docs/EXPERIMENTS.md`.
- **New domain:** add a new `domain` value, its own seed sub-struct or versioned extension, synthesis module,
  renderer/backend use and docs. Do not bolt domain concepts into the landscape math.

## Conventions

- C++23, `/W4 /permissive- /utf-8` clean; no warnings introduced. No global mutable state. Explicit error handling
  with exceptions at CLI/boundary or `LoadResult`/`ValidationResult` errors; RAII handles for Vulkan objects.
- Namespaces `seedlab::{core, seed, synthesis, runtime, graphics, optimization}`. Avoid `using namespace` in
  headers. Keep hot paths allocation-light; avoid unnecessary abstractions.
- Floats in canonical seed JSON use `core::formatFloat` (shortest round-trip); keep cross-platform deterministic.
- `shaders/common.slang` uses HLSL-style Slang; hash/noise must remain bit-identical to `src/core/hash.cpp` and
  `src/synthesis/landscape.cpp` (hash2 uses wrapping uint arithmetic).
- Keep docs current whenever architecture, seed format, decisions, benchmarks or experiment methodology change.
- Only change files relevant to the task; do not delete or rewrite unrelated components. Never silently substitute
  an incompatible technology for a missing dependency: document the issue and the smallest workaround.

## Current known limitations to remember

- Deterministic spatial anti-aliasing exists (R2 jitter + per-pixel hash rotation, 1..16 samples, 4 default in
  the lake seed, 2 in the coast seed; `--samples` override). No temporal AA/motion blur yet; grazing silhouettes
  within a single sample can still step at grazing angles. Error against a 16-sample CPU reference at 96×54 is
  measured by `aa-quality-check` (MAE 3.10 → 2.31 → 1.34 → 0.72 /255, SSIM 0.9466 → 0.9682 → 0.9884 → 0.9960,
  edge_mae 2.64 → 1.88 → 1.12 → 0.62 /255 for 1/2/4/8 samples; D35); AA costs ~linear in samples.
- Shallow-water model (v5/v6) is **linear** 2D shallow water on a staggered C-grid with fixed dt, periodic or closed
  walls, linear damping and deterministic initial sinusoidal modes; it conserves mass and hydrostatic equilibrium
  but has no nonlinear advection, wet/dry shoreline, breaking waves or bottom topography. v6 adds a stylized
  unified effective-field model (gravity, wind/gust relaxation with a seam-free spatial mode, uniform electric force)
  and up to 8 charged objects (drag, Lorentz E + v×B, softened Coulomb pairs, gravity, impact splash kernels)
  rendered as lit spheres. v7 adds opt-in water optics (seed-gated, legacy path unchanged): Snell refraction into
  water, a second terrain march for the seabed, Beer-Lambert per-channel absorption `exp(-absorption·dist)`
  blended with deep-water colour, Schlick Fresnel and physical specular. v8 adds a first vertical slice of
  declarative world operations: valley/river height carve with wet river bed, volcano cone + Gaussian crater,
  snow/glacier albedo material caps, cloud coverage/opacity/darkness overrides, screen-space rain/hail/snow
  overlay (hash cell particles in display space) and a uniform rain mass source in shallow water. v9 adds
  declarative SDF/CSG geometry primitives (sphere, ellipsoid, box, n-gonal prism/pyramid/polygon plate, torus,
  capsule, hyperboloid, tetrahedron/octahedron/dodecahedron/icosahedron, sequential union/subtract/intersect)
  ray-marched per pixel into the scene with simple lit shading. v10 adds slice 3 world ops: ellipsoid cave
  cavity carved through the terrain heightfield (ray enters through removed terrain and hits dark cave wall),
  procedural forest canopy albedo material, emissive animated lava disk and analytic eruption smoke/glow plume.
  Still no nonlinear advection, wet/dry, bottom topography, full 3D cave/voxel volumes, per-tree instancing,
  flood/flow-solved rivers, fire spread/ash particles, lava flow simulation, arbitrary shape rotations/scales,
  mesh CSG or physics on geometry, caustics, underwater multiple scattering or total internal reflection. Legacy flat water has no
  conservation tracking; spectral water is pure f(t). No volumetric/thermodynamic simulation; video export
  needs external `ffmpeg` with libx264 and no audio.
- CPU reference is much slower than GPU (landscape 4-sample 720p ~122×; coast 2-sample 720p is heavier per pixel
  with clouds; see `docs/BENCHMARKS.md`); not a performance target.
- Energy is an optional NVML board-power estimate over the benchmark's timed loop (includes GPU idle/desktop draw,
  no CPU/DRAM energy; unavailable on non-NVIDIA/no-sensor systems); `benchmark` reports mean W, J/frame, J total
  and JSON fields `energy_measured`, `gpu_power_w`, `energy_joules_per_frame`, `energy_joules_total`.
- No Linux/AMD/Intel verification yet; no code signing/installers; no CPU SIMD path yet.
- `experiments/run/`, `landscape.png`, `coast.png`, `coast.mp4` are generated artifacts (png/mp4 ignored); regenerate
  them rather than depending on them. Process VRAM readings vary between runs with system/GPU activity.

- Optional LLM authoring (D31) needs external `curl` + a provider API key, or a logged-in OpenCode CLI (`--provider opencode`, D46), and is
  limited to DeepSeek V4.1 Flash 1214 / Claude Sonnet 5.6; live calls verified through OpenCode on Linux and
  Windows (the API key routes are tested with fake transports). Authored drafts
  are strict v13 seeds with a `*.provenance.json` sidecar; runtime has zero LLM dependency.
- v13 cached terrain fast path (D34) trades ~1 world-unit 1024x1024 grid fidelity (MAE 1.0-2.1/255 vs analytic at
  1280x720 t=3) for ~72% wall / ~76% energy reduction; cache is static per seed (erosion delta added separately),
  outside-grid samples fall back to analytic fBm, geometry remains analytic, and the active cache costs 4 MiB VRAM.
  Legacy v1-v12 seeds always use analytic terrain and keep their hashes.
- Synthesis Loop v0/v0.5 (D38/D39, `seedlab synthesize`) is bounded to 8 variants x 2 rounds, stays v13-only, reuses
  `authorSeed`/`generateSeed`/`generateCandidates`/`Session`/metrics/sheet and never writes `seeds/`; proposers are
  procedural, `--proposer crossover` (D41), deterministic `--proposer mutations` (`--mutation-space
  execution|visual|mixed|world`; round 2 guided by
  feasibility/local Pareto parents; base archived as `base.seed.json`, not implicit reference) or optional LLM.
  No universal score, no energy constraint and no vision judge. `max_gpu_ms`/`gpu_ms` require valid Vulkan
  timestamps or report unavailable/unverified. Legacy `experiment` still uses the original `generateCandidates`
  execution space unchanged. `--proposer ai --provider deepseek|claude` (D43) requests structures/combinations of
  already registered operators only via offline `authorSeed` + injected transport (strict v13, provenance
  `proposer: ai`, optional `--min-difference` rejecting similar proposals); no new operator/code generation yet.
  Runtime/render paths and `experiment` semantics are unchanged; see `docs/SYNTHESIS_ENGINE.md`.
- 64K Intro (D36/D37) is Windows x64 MSVC-only; current `seedlab64k.exe` is 36,352 / 65,536 bytes (29,184 free),
  fixed 960x540 single scene with reflective water/foam, layered clouds, lava, volumetric ash plume, neon rings
  and an 8 s synthesized stereo loop (dynamic winmm; no mute/volume/device selection), no text/logo/resize/CPU
  fallback; its committed packed shader header uses `[noinline]` helpers and is regenerated manually via
  `scripts/pack-intro64k.py`; the scene is independent of seeds and does not alter main hashes.

## Definition of done for changes

1. `pwsh build.ps1` passes all CTest entries.
2. `render` succeeds on GPU and CPU; inspect `landscape.png`; `backend-check` passes.
3. Measured changes are recorded in `docs/BENCHMARKS.md` (numbers + methodology) and decisions in
   `docs/DECISIONS.md` when relevant.
4. Docs and `AGENTS.md` updated if behavior/invariants/architecture changed.
