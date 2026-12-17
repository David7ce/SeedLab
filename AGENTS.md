# AGENTS.md — SeedLab persistent instructions

Read `README.md`, `docs/ARCHITECTURE.md`, `docs/DECISIONS.md`, `docs/SEED_FORMAT.md`, `docs/BENCHMARKS.md` and
`docs/EXPERIMENTS.md` before changing code.

## What SeedLab is

SeedLab is an experimental computational synthesis system. A **seed** describes a computational process capable of
producing a result; it does not need to store the result. Seeds may contain initial conditions, parameters,
functions, procedural structures, dependencies, execution instructions, deterministic randomness and temporal rules.
The first domain is procedural natural landscapes / demoscene-style real-time graphics. The long-term goal is to
discover better ways to produce a specified result, optimizing multiple objectives (time, memory, GPU resources,
seed/executable size, fidelity, determinism, portability) and exposing trade-offs.

**Not goals now:** game engine, 3D editor, dashboard, universal language/simulation, content generator, mandatory
LLM at runtime, microservices/background daemons. The CLI is the primary interface.

This repository is at the **initial bootstrap (v0.1.0, milestone M0)**. Preserve its small, measurable foundation
rather than rewriting it into a larger framework.

## Hard invariants

1. **Shader/C++ state stays in step.** `Globals` in `shaders/common.slang` mirrors
   `synthesis::SceneUniforms` in `src/synthesis/landscape.hpp` (12 × 16 bytes = 192 bytes; `static_assert`
   enforces the size). Change both together and update `makeUniforms`.
2. **CPU reference and GPU shader implement the same math.** `src/synthesis/landscape.cpp` is the reference for
   `shaders/landscape.slang`: hash/noise/fBm, terrain height/normal, ray marching, shadow visibility, sky, water,
   fog, ACES tone mapping and gamma, plus the shared spatial-AA sample offsets (`sampleOffset`). If you change an
   operation, change both and keep `backend-cpu-gpu-match` passing (currently MAE ~0.029/255, PSNR ~63.3 dB at
   4 samples; threshold in `tests/backend_check.cpp` is MAE ≤ 3/255, PSNR ≥ 28 dB). Do not loosen thresholds to
   hide divergence.
3. **Determinism.** No global mutable state, no wall-clock or address-dependent randomness in synthesis/metrics.
   Use `core::Rng`/`core::pcgHash` and explicit seeds from the seed file. Tooling timestamps are measurements only.
   The same seed + backend + resolution + device/driver must produce identical image bytes; `benchmark` checks it.
4. **Seed format is versioned.** Current `format = "seedlab.seed"`, `version = 2`, strict known fields,
   canonical serialization and SHA-256 seed id (`src/seed/seed.cpp`). v2 adds required `execution.samples`
   (1..16); legacy v1 seeds load with `samples = 1` and round-trip with canonical v1 bytes/id (no `samples`
   field). Any further incompatible change bumps `VERSION` and updates `docs/SEED_FORMAT.md`, tests and seeds.
   Do not silently accept unknown fields. `execution.samples` is on the wire in `SceneUniforms.info[2]`.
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

## Build and test commands (Windows)

```powershell
pwsh build.ps1                    # configure + build (Release) + CTest
pwsh build.ps1 -Run               # ... and render seeds/landscape.seed.json to landscape.png
pwsh build.ps1 -Clean             # clean rebuild
```

`build.ps1` enters the Visual Studio dev shell automatically (VS 2026 here; VS with C++ workload + Ninja). Direct
`cmake --build` from a plain PowerShell session fails because the MSVC include environment is not loaded; use
`pwsh build.ps1` or `Enter-VsDevShell` first.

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
$env:VK_LAYER_PATH = "$PWD\tools\VulkanSDK\Bin"
build\seedlab.exe render seeds\landscape.seed.json --validate --output validate.png
```

Experiment smoke test:

```powershell
build\seedlab.exe experiment seeds\landscape.seed.json --output experiments\run --candidates 6 --seed 1
```

Tests are registered in `CMakeLists.txt` (`core-tests`, `seed-tests`, `synthesis-tests`, `optimization-tests`,
`backend-cpu-gpu-match`, `aa-quality-check`; the backend test returns 77 → CTest skip when no Vulkan device
exists). Add tests for new core logic, seed rules, synthesis operations and backend consistency.

## Architecture map

| Path | Responsibility |
| --- | --- |
| `src/core/` | math types, SHA-256 + PCG hash, PCG32 `Rng`, JSON DOM/parser/dump, `Image` |
| `src/seed/` | `Seed` structs, loader, validator, canonical/pretty JSON, seed id |
| `src/synthesis/` | procedural landscape operations + `shadePixel` (CPU reference), candidate generation |
| `src/runtime/` | `renderCpu`, `Session` (reusable backend), `RenderOptions`/`RenderReport`, resolution rules |
| `src/graphics/` | `vk` device/swapchain/pipeline helpers, `GpuRenderer`, `png.hpp` |
| `src/optimization/` | image metrics/hash, `runBenchmark`, `runExperiment`, JSON records |
| `src/cli/` | command parsing, reports, optional `preview` loop |
| `shaders/` | Slang source; CMake compiles `landscape.main.spv` to `build/shaders/` |
| `tests/` | standalone test executables (no test framework dependency) |

Current shader pipeline: one compute pass, 8×8 groups, binding 0 uniform buffer (`Globals`), binding 1 storage
image (`R8G8B8A8_UNORM`, `GENERAL` layout), per-pixel loop of `samples` (uniform `info.z`) R2-jittered linear
shading evaluations averaged before tone mapping, optional copy-image-to-buffer readback, Vulkan timestamps over
the whole dispatch. Pass ordering and full details are in `docs/ARCHITECTURE.md`.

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
  the seed; `--samples` override). No temporal AA/animation yet; grazing silhouettes within a single sample can
  still step at grazing angles. Error against a 16-sample CPU reference at 96×54 is measured by the
  `aa-quality-check` test (MAE 3.10 → 2.31 → 1.34 → 0.72 /255 for 1/2/4/8 samples); AA costs ~linear in samples
  (~4× wall time at 4 samples at 720p).
- CPU reference is ~122× slower than GPU at 1280×720 with 4 samples (12 threads); not a performance target.
- Energy is unmeasured (no Vulkan counter); reported as unavailable.
- No Linux/AMD/Intel verification yet; no code signing/installers; no CPU SIMD path yet.
- `experiments/run/` and `landscape.png` are generated artifacts (git-ignored); regenerate them rather than
  depending on them. Process VRAM readings vary between runs with system/GPU activity.

## Definition of done for changes

1. `pwsh build.ps1` passes all CTest entries.
2. `render` succeeds on GPU and CPU; inspect `landscape.png`; `backend-check` passes.
3. Measured changes are recorded in `docs/BENCHMARKS.md` (numbers + methodology) and decisions in
   `docs/DECISIONS.md` when relevant.
4. Docs and `AGENTS.md` updated if behavior/invariants/architecture changed.
