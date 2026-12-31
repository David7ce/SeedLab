# Architecture and Engineering Decisions

Decisions are recorded with context and consequences. Revisit only when a concrete benchmark or use case justifies
it; record the new decision here.

## D1 — C++23, CMake, Ninja, pinned dependencies

**Decision.** Use C++23 with CMake ≥3.28 and Ninja. On Windows the build uses the Visual Studio MSVC toolchain
(verified VS 2026 18.13.2 / MSVC 19.52). Pin SDL3 `release-3.4.22`, Vulkan-Headers `vulkan-sdk-1.4.370.0`, volk at
the same tag via FetchContent, and Slang `2026.24.1` downloaded by `scripts/bootstrap.ps1` with a SHA-256 check.

**Why.** The required default stack is C++23/CMake/Ninja/Slang/Vulkan/SDL3. Pinning makes builds reproducible and
avoids machine-specific installation. `scripts/bootstrap.ps1` keeps tools in a regenerable cache outside the repo
(`%LOCALAPPDATA%\SeedLab\cache`, see D16); CMake FetchContent keeps library versions in one file.

**Consequences.** First configure needs network access for FetchContent (and first bootstrap for Slang). Linux
uses the same CMake definitions but is not yet verified. Build commands need the MSVC environment on Windows;
`build.ps1` enters the VS dev shell automatically.

## D2 — Vulkan compute only, via volk, no CUDA

**Decision.** The GPU backend is one Vulkan 1.3 compute pipeline (`landscape.main.spv`) writing an RGBA8 storage
image. Vulkan is loaded with volk and Vulkan-Headers (no link-time Vulkan library). No CUDA in the initial
implementation; no graphics/raster pipeline; no meshes, textures or render-pass framework.

**Why.** The milestone is a full-screen procedural landscape; a compute shader with ray-marched heightfield gives
the best result-to-complexity ratio and clean separation from the seed model. volk avoids requiring the Vulkan SDK
at build time (only headers + a runtime loader) while Slang compiles the shader to SPIR-V. CUDA would add a second
shader path, vendor lock and optional-SDK requirements without a measured benefit.

**Consequences.** Rendering requires a device with `shaderStorageImageWriteWithoutFormat` and Vulkan 1.3
synchronization2; init fails with an explicit message otherwise. AMD/Intel Vulkan devices are supported in
principle but untested. A future raster/geometry path can be added as another backend behind `runtime::Session`
without touching core synthesis.

## D3 — Headless CLI first; SDL3 for optional preview only

**Decision.** `render`, `benchmark`, `experiment` and `info` create a headless Vulkan device with no window,
surface or swapchain. SDL3 is initialized only by `preview`, which creates a window, Vulkan surface/swapchain and
blits the compute output.

**Why.** The CLI is the primary interface and automation/CI must work without a display. Keeping window code out
of the render path avoids coupling measurements to presentation (vsync/present mode), keeps GPU timing clean and
keeps startup small. SDL3 remains the window/input layer for optional interactive use.

**Consequences.** `graphics::Device::init(window, validate)` branches on `window == nullptr`; headless selection
only needs a compute queue, windowed selection needs graphics+compute+present. Preview does not persist seed edits
and is not part of benchmarks.

## D4 — Shared deterministic math between CPU reference and Slang shader

**Decision.** Implement the landscape model once in C++ (`synthesis::landscape.cpp`) and mirror it in
`shaders/landscape.slang`, using the same PCG hash (`pcgHash`), lattice hash (`hash2`), quintic value noise, fBm
loop, adaptive march, shading order, ACES fit and gamma. Both consume the same compiled scene values; the CPU
packs uniforms identically (`SceneUniforms` ↔ `Globals`, 288 bytes since D18; 256 in D17, 224 in D15, 192 before). A CTest executable
renders 128×72 on both
backends and enforces tolerance.

**Why.** The milestone requires a CPU reference implementation of the relevant mathematical operations and proof
that the GPU path computes the same thing. Sharing bit-identical integer hashing and keeping the float operation
order aligned makes differences tiny (measured MAE 0.0293/255, PSNR 63.47 dB at 128×72) and localizes drift.
A separate CPU-only "model" that the GPU does not share would not verify the shader.

**Consequences.** Any operation change must be made twice (C++ and Slang) and cross-checked. Exact byte identity
across CPU/GPU is not promised because of floating-point evaluation differences (GPU transcendental functions,
contraction); tolerance test catches real divergence. The adaptive march and shading must stay step-for-step
identical; do not "optimize" only one side without matching the other.

## D5 — Full-screen ray-marched heightfield, analytic water plane, soft shadow marching

**Decision.** Terrain is a procedural height function of (x, z) ray-marched between height bounds; normals via
central differences; water is a flat plane with procedural ripple normals and sky reflection; shadows use a fixed
number of samples toward the sun with clearance-based penumbra; atmosphere is a sky gradient plus exponential
height fog; display uses exposure + ACES + gamma 2.2.

**Why.** This meets "mountains, valleys, configurable sun, sky and atmospheric fog, basic lighting, controllable
camera" without assets, meshes, textures, erosion or fluid simulation (explicitly deferred). It is deterministic and
maps directly to both CPU and GPU.

**Consequences.** No geometry pipeline yet. Stair-stepping artifacts remain on grazing silhouettes (fixed step
budget/adaptive march); anti-aliasing/temporal accumulation is M1. Water has no reflection of terrain or
refraction. Future volumetric or erosion work must be justified in the roadmap and measured.

## D6 — Adaptive heightfield marching with bounded iterations

**Decision.** Instead of a fixed uniform step, march from slab entry using `dt = max(required, min(desired,
maxLeap))`: `required = remainingDistance / remainingSteps` guarantees reaching slab exit within `max_steps`;
`desired = clearance * 0.6` takes large steps high above terrain (banking iterations); `maxLeap = 6%` of slab
span caps leaps. On a sign change, 8 bisection iterations refine the hit. `execution.max_steps` defaults to 256.

**Why.** The first uniform-step version (128 steps) was visibly stepped on distant silhouettes and spent most
samples in empty air or descended with tiny steps far from ridges. Adaptive banking spends fewer steps in air and
finer steps near the surface. The design keeps a hard per-pixel iteration bound (important for GPU worst case and
determinism) and never skips slab exit due to running out of iterations.

**Consequences.** Same algorithm must exist in C++ and Slang. More iterations increase worst-case cost; the
candidate generator explores `max_steps` vs fidelity/time. Remaining stepping artfacts are documented limitations,
not hidden.

## D7 — Seed v1 as strict readable JSON; canonical SHA-256 identifier

**Decision.** `seedlab.seed` v1 is a JSON document with a fixed 14-field schema (all required except
`description`), strict unknown-field rejection, typed range validation, canonical serialization with shortest
round-trip floats, and `seedId = SHA-256(canonicalJson)`. Execution knobs are part of the seed and its id.
Seed identity includes human labels/description because they are part of the canonical document.

**Why.** Inspectability and easy authoring/tests are valuable for bootstrap; canonicalization makes the id
independent of whitespace/key order/number spelling and reproducible across tools using the same float formatting.
Strict rejection catches typos and makes versioning honest. Recording execution knobs preserves the actual process
for reproducibility and optimization (different max_steps is a different process).

**Consequences.** v1 is not compact; a canonical binary representation is a future milestone. Any schema change
requires a version bump and migration plan. The seed id changes if description/label changes even when pixels are
identical; this is documented and deliberate (the seed is the process document).

## D8 — In-repo minimal JSON parser and PNG writer; no external JSON/PNG dependency

**Decision.** Implement a small JSON DOM/parser/writer (`src/core/json.*`) and PNG writer (`src/graphics/png.hpp`,
uncompressed deflate blocks) in the repository instead of adding JSON/PNG libraries.

**Why.** The seed schema is small and strict; a dependency-free parser keeps the dependency surface small and
avoids heavyweight libraries for bootstrap. The PNG writer was already proven in this environment and removes an
image dependency for outputs; PNGs are larger (uncompressed IDAT) but valid.

**Consequences.** JSON parser covers standard JSON needed for seeds/records (no comments, nesting limit 64);
non-finite metrics are serialized as `null`. PNG files are large (~2.7 MB for 1280×720); if artifact size matters,
a small compressed writer or optional `stb_image_write` can be considered later with a use case and decision.

## D9 — CPU reference is multi-threaded by row striping; GPU timing via Vulkan timestamps

**Decision.** CPU rendering splits rows across `std::thread` workers pulling from an atomic row counter (default
hardware concurrency, max 64); results are row-independent and deterministic regardless of thread count/time.
GPU time is measured from two `vkCmdWriteTimestamp2` queries around the dispatch (when the device/queue supports
timestamps); wall time is steady-clock around the whole render including uniform upload/recording/submit/fence.
Benchmark timing loops use `readback=false`; final readback renders are outside the timing samples.

**Why.** A single-thread CPU reference at 720p is slow (~seconds); threading makes CPU reference usable for
verification on 12 threads while preserving determinism. Timestamp queries isolate shader pass time from CPU
submission/readback overhead, while wall mean exposes end-to-end single-frame cost.

**Consequences.** CPU wall time includes thread creation per call and is not a tuned CPU implementation; it is
clearly labeled reference. GPU readback cost is excluded from benchmark wall ms but included in `render` command
wall time; docs state this. Hidden-noise clock variance exists; results report median/p95/min/max, not only mean.

## D10 — Memory measurements: exact host bytes, known GPU target estimate, process VRAM via memory budget

**Decision.** Report host framebuffer bytes (`w·h·4`), GPU allocation estimate (`RGBA8 target + RGBA8 readback
buffer + 256 B uniform`), and process device-local heap usage via `VK_EXT_MEMORY_BUDGET_EXTENSION_NAME` when
present. Energy is reported as not measured. No GPU allocator suballocation or detailed per-object tracking yet.

**Why.** These are available across vendors without vendor extensions beyond the widely supported memory budget
extension. The estimate covers the two large buffers; memory budget gives real process VRAM including driver
overhead. Faking energy numbers would violate measurement honesty.

**Consequences.** `gpu_allocated_bytes` is an estimate for SeedLab's own targets, not driver/loader overhead;
`vram_used_mib` includes context/runtime overhead and can vary with other GPU activity. Future memory objective
work should replace the estimate with actual Vulkan allocation accounting.

## D11 — Experiment score is a documented heuristic; Pareto frontier + raw metrics preserved

**Decision.** The first experiment runner generates deterministic candidates by sampling `max_steps`,
`shadow_steps` and terrain `octaves` deltas (and, since D14, spatial AA `samples` ∈ {1, 2, 4, 8}), renders
baseline + candidates, compares candidate images to the baseline (MAE/RMSE/PSNR/hash), computes
`score = wall_ms_mean · (1 + 8·mean_abs_error)`, selects the lowest score (tie → lower wall), marks non-dominated
candidates on (wall time, MAE), and writes all seeds/images plus `experiment.json`, `best.seed.json`, `best.png`.

**Why.** A single scalar is needed to preserve one "best" candidate for the CLI, but optimization objectives
conflict. The weighted product is a simple explicit trade-off; preserving the Pareto set and raw metrics prevents
the choice from becoming hidden or irreversible. No autonomous or LLM-driven search is introduced yet.

**Consequences.** The score is opinionated: it can prefer removing shadows if the pixel fidelity loss is deemed
small; users must inspect the frontier and raw numbers. Later milestones should accept explicit objective
definitions/constraints rather than bake in one heuristic. Candidate generation is intentionally narrow (execution
knobs) in M0; parameter/structural synthesis is roadmap work.

## D12 — Water plane and stylized albedo included in the first landscape

**Decision.** Include an optional flat water plane with ripple-normal sky reflection/Fresnel/sun glint and a
six-line grass/rock/snow/shore albedo blend, controlled by seed fields, despite "no realistic vegetation, hydraulic
erosion, fluid simulation or complex volumetrics yet".

**Why.** Valleys and lakes make mountains/valleys and lighting legible; a flat plane is not fluid simulation and
costs only a few hash/noise evaluations. Snow/rock/grass by height/slope is a cheap procedural material that
makes the procedural terrain read clearly. All are mirrored in CPU/GPU and seed-controlled.

**Consequences.** Still far from physically based rendering; no reflections of terrain, no refraction, no mask
erosion. Any future water/terrain material upgrades must fit the same shared-math discipline.

## D13 — Build and test workflow

**Decision.** `build.ps1` configures Ninja Release, builds `seedlab` + `shaders` + tests and runs CTest; `-Run`
renders the sample seed. Tests are standalone executables with no test framework. CTest registers ten tests
(`core-tests`, `seed-tests`, `synthesis-tests`, `optimization-tests`, `backend-cpu-gpu-match`,
`backend-cpu-gpu-coast`, `backend-cpu-gpu-swell`, `backend-cpu-gpu-shallow`, `backend-cpu-gpu-currents`,
`backend-cpu-gpu-optics`, `backend-cpu-gpu-world`, `backend-cpu-gpu-geometry`, `backend-cpu-gpu-volcano`,
`aa-quality-check`, `hud-tests`);
backend tests exit 77 to request skip when no Vulkan device is available. Direct `cmake --build` outside a VS developer shell is unsupported because MSVC environment variables
are not loaded; docs and scripts use `pwsh build.ps1` or `Enter-VsDevShell`.

**Why.** Minimizes dependencies and keeps tests fast (total run ≈0.5 s on the reference machine) and readable.
Skip semantics let non-GPU machines run core tests without failing.

**Consequences.** Tests are not auto-discovered; register new ones in `CMakeLists.txt`. Skipping backend check
must be visible in CTest output (`SKIP_RETURN_CODE 77`). `SEEDLAB_SOURCE_DIR` / `SEEDLAB_SHADER_DIR` compile
definitions are only for tests, never for runtime path resolution.

## D14 — Deterministic spatial AA via R2 jitter; seed format v2 with v1 compatibility

**Decision.** Add `execution.samples` (1..16, default 4 in the sample seed; `--samples` CLI override) and bump
the seed format to version 2. For each pixel, `samples` rays are offset by the R2 low-discrepancy sequence
(`(0.5 + s·0.7548776662466927, 0.5 + s·0.5698402909980532)` fractional part) rotated per pixel by
`hash1(pixel·2+1/2)`; linear HDR radiance is accumulated across samples, divided by `samples`, and exposure/ACES/
gamma is applied once at the end. With `samples = 1` the offset is the pixel centre, so non-AA output is
bit-identical to the previous pipeline (confirmed by matching image hashes). CPU (`synthesis::shadeLinear` +
`shadeSamplePixel` + `sampleOffset`) and GPU (`shadeLinear`, `sampleOffset`, per-pixel loop over `G.info.z` in
`landscape.main.spv`) implement the same sequence and order. The executed sample count travels in
`SceneUniforms.info[2]` (previously reserved), keeping the 192-byte layout. Version 1 seeds remain loadable:
the loader ignores no fields, sets `samples = 1` for v1 and rejects a `samples` field in a v1 document; canonical
v1 output omits `samples` so v1 ids are unchanged. Version 2 requires `samples` (1..16) and includes it in
canonical form/id.

**Why.** Spatial jittered supersampling directly addresses silhouette/shoreline aliasing deterministically without
changing the static-single-frame architecture, and works identically on CPU and GPU. Putting the sample count in
the seed (not only a CLI flag) keeps the seed as the description of the executed process; `--samples` remains a
measurement/experimentation override reported alongside the seed id. Version 2 with an explicit v1 loader keeps
old seeds reproducible while allowing the feature to be required in new seeds.

**Measured cost/benefit.** At 1280×720 on the RTX 2060 SUPER, 4 samples cost 18.87 ms wall / 18.70 ms GPU
(48.84 MPix/s) vs 4.64 ms wall / 4.50 ms GPU at 1 sample (198.79 MPix/s): ~4.07× wall time, nearly linear in
sample count. Objective pixel-error quality is measured by `aa-quality-check` at 96×54 CPU against a 16-sample
reference (deterministic, monotonically decreasing): MAE 3.10282 / 2.30620 / 1.33648 / 0.72460 per 255 and PSNR
30.85 / 33.80 / 38.11 / 42.96 dB for samples 1 / 2 / 4 / 8. Backend agreement at 128×72, 4 samples:
MAE 0.0288/255, PSNR 63.29 dB, GPU deterministic. Full tables in `docs/BENCHMARKS.md`; visual inspection
confirms smoother ridge/shoreline edges.

**Consequences.** Cost scales with samples; default 4 makes 720p ~53 fps and 1080p ~26 fps on the reference GPU;
users can lower `samples`/`--samples` for speed. Each sample still uses the same adaptive heightfield march, so
single-sample crest skipping is only visually mitigated by averaging, not eliminated; temporal AA and perceptual
(not just pixel-error) quality metrics remain M1 work. Seed version handling is now version-conditional (v1
legacy/v2 current); future schema changes follow D7 + D14 policy and must keep or explicitly migrate older
versions.

## D15 — Time-parametric animation, procedural clouds, ecosystems, video export and live preview (seed v3)

**Decision.** Add deterministic simulation time `t` (`RenderOptions.time`, CLI `--time`, uniform `camFwd.w`) driving
camera orbit sway, cloud advection and water ripple advection. Add a 5-octave value-noise cloud layer projected
onto a horizontal plane (`clouds.*`), palette presets with deterministic `"auto"` selection from the seed number
(`ecosystem.type`, resolved id in `info.w`), and bump the seed format to **v3** (required `animation`, `clouds`,
`ecosystem`; v1/v2 remain loadable with static defaults and unchanged canonical bytes). Extend `SceneUniforms`
to 224 bytes (`cloudsA`, `cloudsB`) while `camFwd.w` holds time and reserved `info.w` holds ecosystem. Add
`seedlab video` (pipes raw RGBA frames through an external `ffmpeg`/libx264 to H.264 MP4) and make `preview`
advance/render animated seeds in real time (Space pause/play). Add `seeds/coast.seed.json` (coastal mountain
range over ocean, sun, clouds, animation, `ecosystem: auto`).

**Why.** The requested mountain-range + ocean + sun + clouds + random ecosystem and video/live viewing can be
derived from the same deterministic renderer without an engine rewrite: `t` is a pure input, clouds/ecosystems
keep CPU/GPU parity, and video needs only a frame loop over `Session` plus an external encoder. Keeping legacy
v1/v2 rendering bit-identical preserves prior measurements and ids; `coast.seed.json` demonstrates the new domain
without changing the lake sample.

**Measured results.** Coast v3 (1280×720, 2 AA samples, 30 frames): wall 8.16 ms / GPU 8.01 ms mean, 112.98
MPix/s, process VRAM 8.1 MiB. Coast video 8 s @30 fps = 240 frames: 7.53 s end-to-end (31.4 ms/frame including
readback and ffmpeg pipe), 2.52 MB H.264. Coast CPU/GPU agreement 128×72: MAE 0.0312/255, PSNR 63.18 dB; lake v2
unchanged (3f38e410…, 0.0288/255, 63.29 dB). Seed 20 + `auto` resolves to tropical palette. Cloud/video/preview
details and limitations are in `docs/BENCHMARKS.md`, `docs/ARCHITECTURE.md`, `docs/SEED_FORMAT.md`.

**Consequences.** `ffmpeg` is an optional external runtime requirement for video only (no build dependency; error
message explains how to pass `--ffmpeg`); video has no audio and rounds odd dimensions down to even for yuv420p.
Clouds are a 2D layer (not volumetric); water is still a flat reflective plane. `preview` re-renders each frame
for animated seeds (cost scales with window pixels/samples). Changing `seed` changes both terrain and auto
ecosystem, so high-fidelity comparisons must fix both. `SceneUniforms` grew to 224 bytes in D15 (now 256 since
D17) and `Globals` must be updated together (static_assert). Future animation/temporal AA should extend `time` semantics and seed v4+ with
the same compatibility discipline.

## D16 — Regenerable tool/dependency cache outside the synced repo tree

**Decision.** Move build-time tools and FetchContent sources/builds out of the repository into a single cache:
`%LOCALAPPDATA%\SeedLab\cache` on Windows (`~/.cache/seedlab` on Linux), overridable with `SEEDLAB_CACHE_DIR`.
The cache holds `slang/` (170 MiB), optional `VulkanSDK/` (1.2 GiB, only with `bootstrap.ps1 -Validation`) and
`fetchcontent/` (SDL3, Vulkan-Headers, volk sources/builds, ~136 MiB). `bootstrap.ps1` writes `VERSION` markers
per tool, supports `-Force` to re-download, migrates any legacy `tools/` folder into the cache and removes the
empty legacy folder. `build.ps1` looks for `slangc` in the cache first and keeps `tools/` as a legacy fallback;
`CMakeLists.txt` sets `FETCHCONTENT_BASE_DIR` to `<cache>/fetchcontent` and adds the cache to `find_program(SLANGC)`
hints. `tools/` remains in `.gitignore` only for the legacy fallback.

**Why.** `tools/` (mostly the optional 1.2 GiB Vulkan SDK) and `build/_deps` are regenerable downloads, analogous
to `node_modules`. Keeping them in the file-synced workspace caused FreeFileSync to ignore a large long path and
risked syncing gigabytes of binaries. With the cache outside the sync root, only `build/`, `experiments/` and
generated `*.png`/`*.mp4`/`*.wav` inside the repo need excluding, and `build.ps1 -Clean` no longer re-downloads
SDL3/Vulkan-Headers/volk.

**Consequences.** New machines need network access once (`pwsh build.ps1` triggers `bootstrap.ps1` and FetchContent
into the cache; offline builds require a pre-populated `SEEDLAB_CACHE_DIR`). The optional validation layers are no
longer at `tools/VulkanSDK/Bin`; docs use the cache path. Cache size is ~170 MiB minimum, ~1.5 GiB with validation
layers and FetchContent builds. If a future tool cannot be fetched from a pinned URL, it will need an explicit
cache/bootstrap entry; do not commit binaries into the repo.

## D17 — Physics/math track; spectral ocean via sum-of-waves (seed v4)

**Decision.** Treat physics and mathematics as a capability map/roadmap track rather than a universal simulator
(see `docs/ROADMAP.md`). First implementation step: add `water.model` (`flat` legacy | `spectral`) plus
`water.spectral` in seed **v4**, using a deterministic sum of 1–16 directional sine waves with log-uniform
wavelengths, angular spread around wind, per-wave amplitude `amplitude/waves`, and finite-depth dispersion
`omega = sqrt(9.81·k·tanh(k·depth))`. `buildWaveTable` generates the table on the CPU from `hash1(seed + i·const +
constant)`; CPU shading uses it directly and the GPU receives it in a 512-byte storage buffer (binding 2,
`StructuredBuffer<Wave>`, 16 × 32 B). `SceneUniforms` grows to 16 vec4 = 256 B (`waterA`/`waterB`). Rays intersect
the displaced surface with a damped fixed-point iteration (5 steps, 0.5 damping) and shade with analytic normals
(`waterSample` / `waterSurface`). `flat` water keeps the old ripple path verbatim and legacy v1–v3 seeds keep
identical canonical bytes/hashes. Invariants are tested: amplitude 0 ⇒ flat at `water.level` with zero gradient
for all t; displacement bounded by ±amplitude; deterministic wave table; CPU/GPU agreement.

**Why.** Waves are the most relevant physics block for the landscape domain and a closed-form spectral ocean is
pure `f(seed, t)`: cheap, deterministic, streamable to video/preview, and keeps the existing CPU reference/GPU
mirroring discipline without introducing stateful PDE replay yet. It validates the physics track with an
inspectable model and gives a concrete invariant (flat equilibrium with zero forcing) before tackling a solver
with state.

**Measured results.** Swell v4 at 1280×720, 2 AA, 30 frames: wall 8.897 ms / GPU 8.740 ms mean (p95 11.60 ms),
103.59 MPix/s, 7.9 MiB process VRAM; vs flat coast v3 8.16 ms wall. CPU/GPU check at 128×72: MAE 0.0316/255,
PSNR 63.13 dB. Legacy lake/coast hashes unchanged (3f38e410…, ef54fe15…). Seed `swell.seed.json` id `fab22c99…`.

**Consequences.** This is a visual/kinematic sum-of-waves model, not Navier–Stokes or shallow water: no mass or
momentum conservation, no breaking waves/wet-dry shore coupling, and the surface is still intersected
approximately. Next physics phase (roadmap): deterministic 2D shallow-water solver with fixed-step state/replay,
hydrostatic equilibrium/mass-conservation/CFL/convergence tests; then water optics (refraction/Beer–Lambert) and
later thermodynamics/volumetrics; electromagnetism deferred. Avoid implementing physics subjects without a
concrete seed operation, test invariant and benchmark.

## D18 — Deterministic 2D shallow-water solver (seed v5, physics phase 2)

**Decision.** Add `water.model = "shallow"` and `water.shallow` in seed **v5**. The solver is **linear** 2D shallow
water on a staggered C-grid (eta at cell centers, u on x-faces, v on z-faces), explicit fixed step:
`u,v ← drag·(u,v) − g·dt·Δeta/dx` then `eta ← eta − depth·dt·(Δu·u + Δv·v)/dx` with `drag = 1 − damping·dt`;
boundary is `periodic` or `closed` (zero normal face velocity at walls). Initial eta is four deterministic
hash-seeded sinusoidal modes with integer domain wave numbers (bound `initial_amplitude`, zero velocity).
`shallowStep` (CPU, `src/synthesis/shallow.cpp`) and the `simulate` compute entry (`shaders/shallow.slang`,
`shallow.simulate.spv`) mirror the same formulas. Seed validation enforces CFL `sqrt(9.81·depth)·dt/dx ≤ 0.7`.
Time is quantized to `targetSteps = floor(time/dt + 1e-4)`. `GpuRenderer` owns two host-visible `SimCell` state
buffers (ping-pong), simulation descriptor sets/pipeline, caches `(seedKey, simSteps, currentIndex)` and advances
only missing steps (resetting/replaying when seed changes or time goes backwards); the landscape shader reads the
current state through binding 3 and samples eta bilinearly with central-difference gradients. CPU `renderCpu`
replays from step 0 each call. `SceneUniforms` grows to 18 vec4 = 288 B (`shallowA`/`shallowB`); ray–surface
intersection and water shading reuse the v4 displaced-surface path with the shallow sampler. Tests:
`initial_amplitude=0` ⇒ flat and still forever; mass `Σeta` conserved over 80 steps for periodic and closed
boundaries; bounded/finite energy; closed outside-domain flat; deterministic time evolution; `backend-check`
shallow at t=1 s (30 steps) CPU vs GPU; legacy v1–v4 seeds keep canonical bytes/hashes.

**Why.** This is the first stateful physics model in SeedLab: it demonstrates fixed-step deterministic replay,
conservation/equilibrium invariants, CPU reference/GPU parity and state caching across video/preview frames
without turning SeedLab into a general physics engine. Linear shallow water is the smallest PDE that exercises
the whole stateful pipeline while remaining testable.

**Measured results.** Shallow v5 720p, 2 AA, t=0, 30 frames: wall 9.736 ms, GPU 9.370 ms mean (p95 10.793 ms),
94.66 MPix/s, 7.9 MiB VRAM. Backend check 128×72, t=1 s (30 steps): MAE 0.5399/255, RMSE 1.9362/255,
PSNR 42.39 dB, GPU deterministic (slightly larger than sampling-only models due to accumulated float rounding
over 30 steps; well within MAE ≤ 3/255). Shallow video 4 s/120 frames: 4.08 s end-to-end, H.264 ~1.13 MB.

**Consequences.** Linear model: no nonlinear advection, bottom topography, wet/dry shoreline, breaking waves or
terrain reflection into the water grid; energy is only checked finite/stable under damping, not an exact
invariant; state lives in `GpuRenderer` (sequential video/preview efficient; random-access `--time` replays/advances
deterministically; CPU replays from 0 every call). Same seed/time yields the same state regardless of cached
progress. If the simulation grows (nonlinear SWE, larger grids, GPU-only state), seed v6+ should define
substeps/checkpointing and consider a real time-integration API instead of per-render floor(time/dt). Next
physics steps: nonlinear terms/topography/wet-dry or water optics.

## D19 — Built-in preview HUD and terminal-friendly launch (tiny, dependency-free)

**Decision.** `seedlab preview` (alias `seedlab play`) draws a slim English single-line HUD bar across the top
of the window using a header-only 3×5 bitmap font (`src/cli/hud.hpp`, 2× scale, 20 px high, ASCII
uppercase/digits/symbols) rasterized on the CPU into a host-visible buffer and copied into the swapchain image
after the main blit via `vkCmdCopyBufferToImage`. Left-aligned status shows seed name, time, FPS, playback speed
and PLAY/PAUSE; right-aligned hints list the available keys (Space pause, arrows sun, +/- exposure, `[`/`]` speed,
F fullscreen, R reset, S PNG, H HUD, Esc quit). No last-key echo (it added state/complexity without value). If the
two sides would overlap on a narrow window, the right hints clip from the left. `H`/`Tab` toggles show/hide and
`--no-hud` starts hidden. Preview startup prints a compact terminal summary (seed id, GPU, window/samples, keys)
instead of the full usage text. Preview also has `[`/`]` playback speed (0.25×–4×), `F` fullscreen,
`--fullscreen` and `--no-vsync`. Shallow/spectral water count as animated in preview even without clouds/orbit.

**Why.** The user launches from Windows Terminal and wants immediate feedback about which keys exist and what was
pressed without adding a UI framework, font files or a separate text renderer. An opaque dark panel avoids alpha
blending/pipeline work; copying a small host buffer to the swapchain needs no new pipeline/layout and no external
dependency.

**Measured footprint.** `seedlab.exe` grew by ~5 KiB (3,242,496 → 3,247,616 bytes = 3.10 MiB); shader payload
unchanged at 123.1 KiB; total app ≈3.22 MiB. HUD rendering fills window_width×20×4 bytes (~100 KiB at 1280 px)
only when the render/status updates; the copy is small relative to the full-frame blit. `hud-tests` covers
left/right alignment, non-empty glyph rendering, RGBA/BGRA order and clipping.

**Consequences.** Bitmap font covers uppercase ASCII/digits/common punctuation; lowercase is uppercased and
accented characters are not supported (HUD text is English ASCII). HUD is preview-only and never affects render
hashes/benchmarks. Resizing recreates the small HUD buffer; very small windows (<32 px) skip it. Keep font/code
tiny; do not pull in SDL_ttf/ImGui for this.

## D20 — Unified effective-field model + charged objects (seed v6, physics phase 2c)

**Decision.** Add required top-level `fields` and `objects` in seed **v6**. The user asked for wind-driven wave
forcing, gravity-falling objects that splash, and an electromagnetic component, with everything interacting through
one field model; because gravity and wind are not electromagnetic in real physics, the model is explicitly a
**stylized unified effective-field computational model** (documented, not a physical claim). `fields` stores
gravity, wind vector, gust amplitude/period, electric `E`, magnetic `B`, object drag, and water wind/electric
couplings (all bounded and validated); `objects` stores up to 8 charged spheres (position, velocity, radius, mass,
charge) and requires shallow water.

Water forcing is applied consistently to every staggered face (including the left/down faces used by continuity),
so uniform forcing has zero divergence and total mass remains conserved. Wind relaxation uses the seamless integer
spatial mode `mod(x,z) = 0.5 + 0.5·sin(2π·(2(x−leftX)/domain + (z−leftZ)/domain))` and the time gust so spatial
wind stress generates waves; `E` adds a uniform body force; CFL uses `fields.gravity`.

Objects advance before the water step with semi-implicit Euler: gravity, wind drag, Lorentz `q/m·(E + v×B)`,
softened pairwise Coulomb `k·qi·qj·(pi−pj)/(|pi−pj|² + soft²)^(3/2)/mi`; when a sphere reaches the shallow surface
it stops at `level + η + radius` and emits a one-step splash amplitude
`clamp(0.12·mass·(max(0,−vy) + 0.25·|vh|), 0, 8)` with zero-mean kernel `exp(−q) − 0.5·exp(−0.5q)` into `η`.
CPU implementation is `synthesis::simulationStep`/`updateObjects`/`gridStep` (`src/synthesis/shallow.cpp`); GPU
passes are `shaders/objects.slang` (`objects.simulate.spv`) then `shaders/shallow.slang` (`shallow.simulate.spv`)
with ping-pong `SimObject` buffers, a float time push constant and a shared 4-binding simulation descriptor layout.
The main shader reads binding 4 `StructuredBuffer<SimObject>` (8 × 48 B) and renders lit spheres (warm positive
charge, cool negative, grey neutral, Lambert + shadow + rim/charge term), mirrored by
`intersectObjects`/`shadeObject` on CPU; `cloudsB.w` carries the object count (previously reserved; `SceneUniforms`
stays 288 B). Legacy v1–v5 seeds skip the unified path and keep canonical bytes/ids and bit-identical pixels.

**Why.** This is the smallest deterministic extension of the existing shallow-water state machine that exercises
external wave forcing, gravity/impact splash and EM interactions (Lorentz + Coulomb) with CPU/GPU parity, invariants
and visual output, without adding a general physics engine or dependency. Keeping gravity/wind as effective fields
gives one coherent interaction model while remaining honest about real physics.

**Measured results.** `seeds/currents.seed.json` (v6, 3 objects, wind/E/B couplings): 1280×720, 2 AA, t=0, 30
frames: wall 9.713 ms, GPU 9.486 ms mean (p95 11.928 ms), 94.88 MPix/s, 9.8 MiB process VRAM (7.03 MiB estimated
allocated), roughly equal to shallow v5. Backend check 128×72 at t=3 s (90 steps incl. impacts/splash/shading):
MAE 0.0302/255, RMSE 0.1739/255, PSNR 63.33 dB, GPU deterministic. Legacy hashes rechecked after v6: landscape v2
`3f38e410...`, coast v3 `ef54fe15...`, swell v4 `ab686d20...`, shallow v5 `f08600f5...` all unchanged.
Footprint: `seedlab.exe` 3,270,144 bytes (3.12 MiB, +22.5 KiB), shaders 157,352 bytes (153.7 KiB: landscape
135,400 + shallow 12,716 + objects 9,236), total ≈3.27 MiB, no new dependencies. Sample video `currents.mp4` (4 s,
30 fps, 720p, 2 AA, 120 frames): 3.58 s end-to-end (~29.9 ms/frame). Tests: 11/11 CTest pass including new
`backend-cpu-gpu-currents`, v6 seed validation/id round-trip, legacy v5 equivalence to the water-only solver,
gravity fall/impact/one-step splash/rest invariant, zero-field rest, charged vs neutral Lorentz deflection, wind
waves with conserved mass and flat/still equilibrium.

**Consequences.** Still linear shallow water (no nonlinear advection, wet/dry, topography or breaking waves);
objects are spheres with soft pairwise Coulomb forces and no object-object contact response beyond forces; splash
is a one-step elevation impulse, not a multiphase fluid. The unified field model is deterministic and versioned;
future EM/optics work (e.g. field visualization or water optics) should extend concrete seed operations + CPU/GPU
parity + invariants rather than adding abstract physics systems.

## D21 — Water optics (seed v7, physics phase 3 base)

**Decision.** Add required `water.optics` in seed **v7** (`enabled`, `absorption` RGB per world unit 0..10, `ior`
1..2.5, `fresnel` F0 0..1), rejected as unknown in older versions and defined as disabled defaults for legacy
v1–v6 so canonical bytes/ids and pixels stay identical. When enabled, water shading switches to a separate
`shadeWaterOptics` function (Slang + C++, kept apart from the untouched legacy `shadeWater` function to preserve
legacy GPU codegen and hashes): Snell-refracted view ray into water (`eta = 1/ior`), second terrain march from
`p + 0.05·rt` along `rt` (`execution.max_steps`) for the seabed, `shadeTerrain` at the seabed hit, per-channel
Beer-Lambert transmittance `T = exp(−absorption·(0.05 + tSeabed))`, transmission blend
`seabed·T + deep·(1−T)` (or `deep` when no seabed is hit), Schlick Fresnel `F0 + (1−F0)(1−cosθ)^5` and
`mix(refracted, reflected, F)` plus the legacy sun specular. Works for flat, spectral and shallow water models.
`SceneUniforms`/`Globals` grows from 18 to 20 vec4 = **320 B** (`opticsA`, `opticsB` appended at the end).

**Why.** Water previously was an opaque reflective plane with fake deep colour regardless of real terrain depth.
Beer-Lambert absorption + refraction of the actual terrain seabed + physical Fresnel is the standard phase-3
water optics step, gives true depth-dependent colour (turquoise shallows, darker deep water) and refraction
distortion, while staying deterministic, cheap to reason about and parity-tested. Making it seed-gated v7 keeps
the project's legacy-hash guarantee intact.

**Implementation note.** The first attempt placed the optics branch inside `shadeWater`/modified the legacy body;
the GPU shader recompiled with a 1-LSB difference on one water pixel, breaking legacy hashes. Restoring the
original `shadeWater` body as a separate function and calling `shadeWaterOptics` only when `G.opticsA.x > 0.5`
restored all legacy hashes bit-exactly. Keep both functions separate.

**Measured results.** `seeds/optics.seed.json` (v7 = currents + `optics` enabled, absorption
`[0.55, 0.16, 0.07]`, ior 1.333, fresnel 0.02, seed id `04f152fa467d36dbfcee46db4f2452c816008677c1a0dd0ff4fed5895f44b654`,
rendered at t=3 s hash `ce7a3a311f3e3ba507b02006b238301c1fd8e7bbfefe76604a86d9b3b4a31c6e`). 1280×720, 2 AA, t=0,
30 frames: wall **19.291 ms** mean (median 17.589, p95 23.723), GPU **18.884 ms** mean (p95 21.644), **47.77
MPix/s**, process VRAM 11.7 MiB, estimated allocated 7.03 MiB — roughly 2× the currents cost due to the second
terrain march and seabed shading for water pixels (opt-in). Backend check 128×72 at t=3 s: MAE **0.0316/255**,
RMSE 0.1778/255, PSNR **63.13 dB**, GPU deterministic. Legacy hashes rechecked: landscape `3f38e410…`, coast
`ef54fe15…`, swell `ab686d20…`, shallow `f08600f5…`, currents `902f9514…` all unchanged. Footprint:
`seedlab.exe` 3,275,264 bytes (3.12 MiB, +5,120 B); shader payload `landscape.main.spv` 223,052 B + shallow
12,716 B + objects 9,236 B = 245,004 B (239.3 KiB), total ≈3.36 MiB; no new dependencies. 12/12 CTest pass
including new `backend-cpu-gpu-optics` and optics unit tests (disabled == v6 bit-exact; enabled differs;
absorption/IOR/Fresnel change output).

**Consequences.** Single-ray geometric optics only: no caustics, no underwater multiple scattering/participating
media, no total internal reflection from inside water, refraction/seabed march only terrain (objects are above the
water surface spheres). Cost is about 2× when enabled; keep it opt-in for benchmarks/experiments until further
optimization (e.g. sharing march or lower refracted march budget) is measured. Next phase 3 items if desired:
caustics/underwater scattering and atmospheric scattering; or phase 2b nonlinear/wet-dry shallow water.

## D22 — Declarative world operations, slice 1 (seed v8)

**Decision.** Add required top-level `world.operations` in seed **v8** (ordered array, ≤16 registered ops, strict
per-op fields/ranges): `terrain.valley`, `hydrology.river`, `terrain.volcano`, `material.snow`,
`material.glacier`, `weather.clouds`, `weather.precipitation`. Legacy v1–v7 load with empty operations and keep
canonical bytes/ids and pixels bit-identical (verified hashes incl. optics `ce7a3a31…`). The slice deliberately
covers the first vertical slice of the world-operation program (terrain/hydrology/materials/weather) before
geometry SDFs/caves/forests/lava.

**Implementation.** `shaders/landscape.slang` is compiled twice: legacy `landscape.main.spv` (macro undefined,
source path kept intact) and `landscape_world.main.spv` (`-DSEEDLAB_WORLD=1`); `GpuRenderer` selects by seed
version ≥ 8, so adding world code does not perturb legacy GPU codegen. World ops pack into binding 5
(`StructuredBuffer<WorldOp>`, 16 × 48 B) and `SceneUniforms` grows to 22 vec4 = **352 B** (`worldA`: op count,
cloud darkness, precipitation kind/intensity; `worldB`: rain rate, slant, fall speed). CPU mirrors in
`landscape.cpp`: `worldTerrainOffset` (valley/river sinusoidal-path Gaussian carve, volcano cone minus Gaussian
crater), `sceneTerrainHeight`/`sceneTerrainNormal`, `applyWorldMaterials` (snow/glacier altitude×slope×blend
albedo, river wetness darkening), `effectiveClouds` (last `weather.clouds` overrides base clouds + darkness),
`applyPrecipOverlay` (hash2 screen-space cells in display space). `weather.precipitation.rate` is uploaded in
`shallowParams.e.w` and added as `rate·dt` to every shallow cell per step (uniform mass source, CPU `gridStep`
and shader `shallow.slang`), tested by mass gain. Weather.py overlay is applied after tone mapping per pixel on
CPU and GPU (same hash2 cell math).

**Measured results.** `seeds/world.seed.json` (v8 = optics + 7 ops; seed id
`fa89c49ed5e94e7047f54bc9bd60c6702c1cb66fe34777e32e410c09f0cabd68`, rendered t=3 s hash
`4666b056da49292a93d8c5a1d346d9125d06dedf039fd15d2bfb31235b02275f`). Backend check 128×72 t=3 s (90 steps):
MAE 0.0322/255, RMSE 0.1803/255, PSNR **63.01 dB**, GPU deterministic. Benchmark 1280×720, 2 AA, t=0, 30 frames
(second clean run): wall mean **26.248 ms** (median 26.380, p95 27.062), GPU mean **26.018 ms** (p95 26.861),
**35.11 MPix/s**, process VRAM 10.3 MiB; first run showed heavy variance (mean 40.37 ms, p95 67.3 ms) likely
desktop/clock noise — record both honestly. Footprint: `seedlab.exe` 3,297,792 B (3.15 MiB; +22,528 B vs v7);
shaders `landscape.main.spv` 223,140 + `landscape_world.main.spv` 260,700 + `shallow.simulate.spv` 12,940 +
`objects.simulate.spv` 9,236 = 506,016 B (494.2 KiB); total ≈3.63 MiB; no new dependencies. 13/13 CTest pass
with new `backend-cpu-gpu-world`; legacy hashes landscape/coast/swell/shallow/currents/optics unchanged.

**Consequences.** Ops are intentionally phenomenological: river is a terrain carve below the water plane plus
wetness (no flow solver), snow/glacier are albedo overlays without thermal simulation, precipitation is a
deterministic screen-space overlay + uniform shallow mass source (not 3D particles or drop impacts), clouds are
an overridden 2D fBm layer with darkening. Terrain height loops all ops in every march step and optics adds a
second march, so v8 is ~1.7–2× the v7 cost; further ops should be batched/typed and benchmarked. Next slices:
caves/local 3D SDF, geometry primitives (polygons/polyhedra/ellipsoids/hyperboloids/CSG), forests/instancing,
lava/eruption/fire, phase-field water/snow/glacier and hydrology coupling, or nonlinear wet-dry shallow water.

## D23 — SDF/CSG geometry primitives (seed v9, slice 2)

**Decision.** Add required `world.geometry` in seed **v9** (≤12 shapes, strict fields/ranges): `geom.sphere`,
`geom.ellipsoid`, `geom.box`, `geom.prism` (n-gonal prism/frustum), `geom.pyramid` (n-gonal pyramid),
`geom.polygon` (flat n-gon plate), `geom.torus`, `geom.capsule`, `geom.hyperboloid`, and regular polyhedra
`geom.tetrahedron|octahedron|dodecahedron|icosahedron` (unit halfspace sets embedded with 4/8/12/20 planes).
Each shape has `combine` (`union`/`subtract`/`intersect`, first must be `union`) and `center` plus kind-specific
dimensions (`sides` 3..32 covers triangles..14+ and penta/heptahedral prisms/pyramids; cube = box/prism sides 4;
ellipsoid radii; etc.). Shapes combine sequentially (`union=min`, `subtract=max(acc,-d)`, `intersect=max(acc,d)`).
A third shader variant `landscape_geo.main.spv` (`-DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1`) is selected for
seed version ≥ 9; `landscape.main.spv` and `landscape_world.main.spv` source paths stay untouched so v1–v8 hashes
stay bit-identical. `SceneUniforms` grows to 24 vec4 = **384 B** (`geomA`: count + bounds center; `geomB`: bounds
radius); binding 6 holds `GeomShape` records (12 × 64 B). `makeUniforms`/`geometryBounds` compute an enclosing sphere;
the pixel shader sphere-traces the combined SDF (80 steps, step `0.75·d`, hit eps 0.002) within that sphere, computes
normals by central differences (eps 0.01), and shades geometry with albedo `(0.82,0.79,0.73)`, Lambert sun +
terrain shadow, rim 0.28 and fog; depth competes with objects/water/terrain. CPU mirrors every SDF/constant in
`landscape.cpp`.

**Why.** Geometry is the second vertical slice of the world-program plan. SDF + CSG gives an unbounded family of
parametric 2D/3D shapes (polygon/polyhedra families, curved surfaces, combinations) with tiny code and no mesh
pipeline/assets/textures, preserving SeedLab's small footprint and deterministic CPU reference/GPU parity.

**Measured results.** `seeds/geometry.seed.json` (v9 = world scene + 10 shapes: sphere, box minus sphere, hex
prism, pent pyramid, pentagon plate, ellipsoid, hyperboloid, torus, icosahedron; seed id
`aaef2919d38362dd026176cf9a558647e914539e2bbe60cdeeff95baf927e735`, rendered t=3 s hash
`c60fd09660e01d76ed3f0a43db923ddef900014b154f61a9f85698bc4fd42f3e`). Backend check 128×72 t=3 s (90 steps):
MAE **0.0323/255**, RMSE 0.1798/255, PSNR **63.03 dB**, GPU deterministic. Benchmark 1280×720, 2 AA, t=0,
30 frames: wall mean **32.956 ms** (median 32.686, p95 34.581), GPU mean **32.693 ms** (p95 34.339), **27.96
MPix/s**, process VRAM 10.8 MiB; an earlier run before reshaping shapes showed heavy variance (mean 47.8 ms, p95
82.2, median 33.6). Footprint: `seedlab.exe` 3,323,392 B (3.17 MiB; +25,600 B vs v8); shaders 854,208 B
(834.2 KiB: `landscape_geo` 348,016 + `landscape_world` 260,788 + `landscape.main` 223,228 + shallow 12,940 +
objects 9,236); total ≈4.00 MiB; no new dependencies. 14/14 CTest pass with new `backend-cpu-gpu-geometry`,
geometry unit tests covering all 13 shape kinds + CSG subtract, and seed validation tests; all legacy hashes
including v8 world `4666b056…` unchanged.

**Consequences.** Shapes are axis-aligned local primitives (no arbitrary rotations/anisotropic transforms beyond
ellipsoid radii/box sizes/prism radii), combined linearly (no CSG tree with parentheses), sphere-traced without
shadows cast onto the terrain/water and without geometry–geometry physics. Conservative halfspace SDFs understate
corner distances (slower sphere tracing, faceted corner normals); CSG subtraction with approximate SDFs uses a
0.75 step factor. Geometry adds ~25% over the world scene cost on the sample; shape loops are evaluated only for
pixels inside the global bounding sphere. Next slice 3 items: local 3D cave volumes, forests/instancing, lava/
eruption/fire, phase fields (snow/ice/rain coupling), rotations/transforms and CSG trees if needed.

## D24 — Slice 3 world ops: local cave, forest canopy, lava and eruption (seed v10)

**Decision.** Extend `world.operations` in seed **v10** with four slice-3 op kinds while keeping the same 16×48 B
`WorldOp` buffer and 384 B uniforms: `terrain.cave` (ellipsoid air cavity: center_x/y/z + radius_x/y/z),
`flora.forest` (center_x/z, radius, density, min_height, max_height, scale, blend), `material.lava` (center_x/z,
radius, inner_radius, intensity) and `weather.eruption` (center_x/z, base_y, radius, height, intensity). v1–v9
reject these op names; legacy hashes stay bit-identical. A fourth shader variant `landscape_next.main.spv`
(`-DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1 -DSEEDLAB_NEXT=1`) is selected for seed version ≥ 10 and all new shader
code is guarded by `#if SEEDLAB_NEXT` so legacy/world/geometry variants keep identical preprocessed sources.

**Implementation.** Cave: after heightfield marching, if the hit point lies inside any cavity ellipsoid,
`resolveCaveHit` computes the ellipsoid exit root (max exit across containing cavities). If the exit point is
underground (`q.y <= terrainHeight`) it becomes a cave-wall hit with normal `−normalize((p−c)/radii²)` shaded dark
with rock valueNoise + blue rim; otherwise terrain marching resumes from `q+0.02·rd` (up to 4 loops). Forest:
`applyNextMaterials` blends two-octave `valueNoise` crowns toward dark/light canopy greens with noise-warped
radial mask (`effectiveRadius = radius·(0.86+0.26·edgeNoise)`), altitude band, density threshold, blend and slope
shade. Lava: noise-warped radial disk edge (`outer = radius·(0.82+0.30·edgeNoise)`), dark basalt heat halo that
melts surrounding snow/glacier tint, dark crust albedo, animated `valueNoise` veins (`time*0.07/0.05`) and
emissive `hot·(mask·intensity·smoothstep(0.32,0.72,n)·2.4)` added to terrain radiance. Eruption: volumetric
vertical cylinder (`maxRadius = 1.25·radius`, `baseY..baseY+height`) intersected analytically and sampled at ray
mid-depth inside the depth-tested interval; plume widens with height `radius·(0.30+0.85·hFrac)`, two-octave
`valueNoise` density + radial falloff, hot orange base glow and high-frequency ember sparks, fogged and
alpha-blended after surface shading. CPU mirrors all formulas in `landscape.cpp`; backend parity is checked by
`backend-cpu-gpu-volcano`.

**Measured results.** `seeds/volcano.seed.json` (v10 = 10 ops incl. cave/forest/lava/eruption, empty geometry;
seed id `984cab1ebf1bb0efcd1c1a0c897ad87177b22d111cb10bf06c0d0ee8a575236d`, rendered t=3 s hash
`0bf66a145fc2ea31afab542bb27cb29493d4e54f13b6bb2b65904f271a054908`). Backend check 128×72 t=3 s (90 steps):
MAE **0.0317/255**, RMSE 0.1781/255, PSNR **63.12 dB**, GPU deterministic. Benchmark 1280×720, 2 AA, t=0,
30 frames: wall mean **29.385 ms** (median 29.541, p95 31.460), GPU mean **29.120 ms** (p95 31.174), **31.36
MPix/s**, VRAM 13.4 MiB. Footprint: `seedlab.exe` 3,353,600 B (3.20 MiB; +30,208 B vs v9); shaders 1,289,260 B (1259.0 KiB: `landscape_next` 435,052 + `landscape_geo` 348,016 + `landscape_world` 260,788 + `landscape.main` 223,228 + shallow 12,940 + objects 9,236); total ≈4.43 MiB; no new dependencies. 15/15 CTest pass with new
`backend-cpu-gpu-volcano` and unit tests (cave candidate removal, forest/lava/eruption each alter image, full
determinism). Legacy hashes rechecked: landscape/coast/swell/shallow/currents/optics/world/geometry all unchanged.

**Consequences.** Cave is a single-heightfield + ellipsoid cavity trick (interior wall only, no multi-room/voxel
caves, no overhang mesh); forest is a canopy albedo material (no per-tree geometry/instancing/shadows); lava is an
emissive disk with no flow simulation; eruption is an analytic transparent plume with no particles/ash deposition
or fire spread. These are deliberately phenomenological slice-3 demonstrations; geometry still has no arbitrary
rotations/CSG trees, and water remains linear shallow without wet-dry. Next candidates: rotations/transforms + CSG
trees for geometry, cave tunnels/multiple ellipsoids & lava flow/eruption particles, flow-solved rivers + wet-dry
shallow, TAA/perceptual metrics, portability.

### D25. Optional NVML energy telemetry in `benchmark` (2026-12-18)

**Context.** Energy efficiency is a primary objective, but until now `benchmark` reported `energy_measured: false`.
Vulkan exposes no energy counter; NVIDIA's NVML does provide board power (`nvmlDeviceGetPowerUsage`, milliwatts)
through a driver library already present with the driver.

**Decision.** Add `optimization::GpuPowerSampler` (`src/optimization/energy.{hpp,cpp}`), loaded dynamically at runtime
(`LoadLibraryA("nvml.dll")` / `dlopen("libnvidia-ml.so.1")`) with a tiny hand-declared function subset: no header,
build dependency or linked library. It selects the NVML device matching `session.deviceName()` (or GPU 0), polls
power on a background thread every ~20 ms during the timed render loop, and trapezoid-integrates board power over
the exact loop window. `BenchmarkResult`/JSON add `energy_source`, `gpu_power_w{mean,min,max,samples}`,
`energy_joules_total`, `energy_joules_per_frame`; CLI prints W, J/frame and total. On CPU/non-NVIDIA/no-sensor
systems it silently degrades to `energy_measured: false`.

**Measured baseline (RTX 2060 SUPER, 1280x720, t=0, warmup 10).** Volcano v10, 2 AA, 30 frames: wall mean 29.600 ms,
GPU mean 29.340 ms, **149.2 W mean** (135.1–159.4 W, 40 samples), **4.418 J/frame**, 132.55 J total. Landscape v2,
4 AA, 60 frames: wall mean 19.041 ms, GPU mean 18.792 ms, **156.9 W mean**, **2.989 J/frame**. Values include GPU
idle/desktop draw (board power is not marginal render power); the polling thread adds small host overhead. Initial
parallel benchmark runs were discarded because concurrent GPU work inflated wall/GPU times ~2x.

**Consequences.** Future optimizations can now be judged on energy per frame alongside wall/GPU time. Energy
comparisons still need same-machine, idle-GPU runs and enough frames; CPU/DRAM energy remains unmeasured. This is
measurement infrastructure, not a runtime cost for `render`/`preview` (sampler only runs inside `benchmark`).
Software Vulkan devices (`llvmpipe`/`lavapipe`/SwiftShader) are excluded because NVML would report idle board
power while rendering happens on the CPU (observed in WSL2: 39.7 W idle reported for llvmpipe).

### D26. Bit-exact micro-optimisation pass (2026-12-18)

**Context.** After adding energy telemetry (D25), the v10/world/geometry seeds spend most time in terrain fBm noise
inside ray marching and shadows. Legacy/v8/v9/v10 hashes must stay identical, so optimisations could only remove
redundant work, not change arithmetic results.

**Decision.** Keep three bit-exact changes, mirrored on CPU and GPU: (1) `valueNoise` computes the corner hash base
once and derives the other three corners by wrapping-uint addition (`pcg(base + dx)`), avoiding repeated
multiplications; (2) `shadowVisibility` is only called when `ndl > 0` in terrain/object/geometry shading (the direct
term is zero otherwise); (3) world terrain/material Gaussian terms skip `exp()` when `d²`/`q² ≥ 80` (below float
ulp). Rejected: unrolling the 6-octave world `terrainHeight`; it blew up register pressure/slowed GPU by ~70% and
raised J/frame despite lower reported watts.

**Measured results (alternating A/B, 4 runs, 10 warmup + 30 frames, 1280x720, t=0).** `volcano` wall 30.12→29.50 ms
(-2.1%), 4.567→4.489 J/frame (-1.7%); `geometry` 35.82→34.44 ms (-3.8%), 5.208→5.119 J/frame (-1.7%); `world`
28.23→27.75 ms (-1.7%), 4.328→4.229 J/frame (-2.3%); `optics` 17.47→17.42 ms, 2.619→2.558 J/frame; `landscape`
20.73→20.52 ms, 2.989→2.977 J/frame. All nine verified pixel hashes (including v10 t=3) unchanged; 15/15 CTest pass
on Windows and WSL2/llvmpipe.

**Consequences.** Exact optimisations give only ~1–4% because terrain noise + marching dominate. Larger energy wins
require a new behavior/algorithm (new seed version or new shader variant): fewer march/refine steps, cached
heightfield samples, or gating costly features so unused code does not execute. Benchmark methodology now alternates
baselines in one session because GPU clock/thermal drift is larger than these deltas.

### D27. v11 shallow-driven hydraulic erosion (2026-12-18)

**Context.** Rain/rivers were decorative/uniform shallow sources; terrain did not respond to water. Prior-art review
(docs/RESEARCH.md) pointed to `UnityTerrainErosionGPU` (MIT) and `SimpleHydrology` (README MIT) for velocity-driven
erosion and stream/pool maps, but a full coupled shallow-water + terrain re-solve would be large, fragile and hard to
keep CPU/GPU parity/determinism.

**Decision.** Add a deterministic erosion vertical slice in seed v11: `water.erosion`
(required block, shallow-only) uploaded into `shallow.slang` params `f`; `SimCell` grows to 32 bytes carrying
`height` and `sediment`; per step the shallow velocity/depth drives stream-power target capacity
`cap=capacity*speed*max(depth+eta,0)` with erode/deposit relaxation, `|height|<=max_delta`, conserving
`height+sediment`. Rendered terrain adds sampled erosion height (`erosionHeightAt` in the next shader,
`shallowSampleHeight` in CPU). It uses **nearest-cell single-load sampling** with a power-of-two bitmask wrap:
bilinear sampling cost +9.5 ms per frame (29.4 → 38.9 ms at t=0) for 4 loads + 4 modulo ops per terrainHeight call;
nearest + bitmask gives 32.3 ms and changes the image by MAE 0.20/255 vs bilinear. Legacy/v1-v10 seeds upload zero
erosion params and keep zero fields, preserving all verified hashes. `objects.slang` uses the same 32-byte layout.

**Measured.** `seeds/erosion.seed.json` v11 id `f5b31af4...`, t=3 hash `5ecfb002...` (bed feedback + slope
capacity + sediment advection + `max_steps=128`); `backend-cpu-gpu-erosion` MAE 0.0327/255, PSNR 62.97 dB;
benchmark 29.04 ms wall / 28.69 ms GPU, 4.10 J/frame (141.1 W mean NVML; thermal state varies);
128x128 SimCell ping-pong 2x0.5 MiB. 16/16 CTest pass on Windows (15 + new erosion parity).

**Consequences / limitations.** Stylized two-way coupling: flow drives conservative upwind sediment advection +
erosion/deposition; capacity is amplified by `(1 + 2*bedSlope)`; momentum uses the effective surface gradient
`(eta + height)` so the eroded bed feeds back into flow, and rendered terrain adds sampled height. It is still the
linear shallow-water wave equation (no nonlinear advection), with no wet/dry shoreline, thermal talus/failure, or
separate lake/river pooling maps. Next natural steps: wet/dry shoreline, thermal talus, river/lake accumulation maps
inspired by SimpleHydrology, and energy-driven shader refactor.

### D28. Two-layer seed model and authoring LLM policy (2026-12-18)

**Context.** A seed is a deterministic program (same bytes for same seed/backend/device), but users also want
LLM-like authoring: a prompt or intent should yield *similar but not identical* worlds per generation.

**Decision.** Separate the **authoring layer** (intent/prompt -> concrete seed JSON; stochastic/LLM allowed) from the
**execution layer** (concrete seed -> deterministic world; never calls an LLM). Generated variants are saved as
ordinary strict seeds, optionally with provenance metadata (prompt/provider/model/variation); `seedlab generate`
will offer procedural motif recipes plus optional LLM adapters, reproducibility via `--seed`, and `--variants N`.
For now the approved authoring LLMs are **DeepSeek V4.1 Flash 1214** and **Claude Sonnet 5.5 only**. No runtime
dependency on either; the core stays dependency-free and works offline.

**Consequences.** `benchmark`, CPU/GPU parity and demoscene determinism remain untouched; LLM generation is an
optional offline tool. Any generated seed must pass strict validation/repair before rendering; the provider/model
choice is recorded in provenance so experiments remain reproducible and comparable.

### D29. v12 animated geometry transforms + rings in rain (2026-12-18)

**Decision.** Add optional v12 geometry transform fields (Euler degrees, X then Y then Z): `rotation`, `spin`
(deg/s), `orbit_center`, `orbit_radius`, `orbit_speed` (deg/s around Y), `orbit_phase` (deg). Orbit moves the shape
center around `orbit_center` in XZ; local SDF points are inverse-rotated by `rotation + spin*time`. `GpuGeomShape`
grows from 64 to 96 B (`d` rotation/orbit radius, `e` spin/orbit speed, `f` orbit center/phase); CPU `geometrySdf`
and shader `geometrySdf` mirror the same math, gated by `G.geomB.y` / `seed.version >= 12` so v1-v11 remain
bit-identical (geometry v9 hash/parity rechecked). Bounds include orbit extents. New seed `seeds/rings_rain.seed.json`
(id `00973b9230ee3b0464b55673475aa38b7910442c54bb5a1b539e66c6a836d6f7`): 6 orbiting/spinning torus rings around the
volcano in rain at t=2 hash `8c22a382...` (t=0 `889bfc22...`), parity `backend-cpu-gpu-rings` MAE 0.0297/255,
PSNR 63.40 dB; benchmark 28.83 ms wall / 27.82 ms GPU, 3.90 J/frame. 17/17 CTest. Also v12 (next shader)
`shadeWaterOptics` seabed march now runs `resolveCaveHit` and shades `shadeCaveWall`, so submerged cave cavities are
carved through the refracted-water path on CPU and GPU; existing hashes unchanged. Limitation: transforms are
Euler-only (no scale), orbit is horizontal around Y, lava/rings remain stylized; no dedicated undersea-cave gallery seed
yet.

### D30. `seedlab generate` procedural motif generator (2026-12-18)

**Decision.** Add `synthesis::generateSeed(motif, seed, variant)` + CLI `seedlab generate --list-motifs`,
`--motif`, `--seed N`, `--variants K`, `--output PATH`: deterministic PCG32 parameter exploration producing strict
validated v12 seeds. Motifs for now: `volcanic-coast`, `rings-storm` (4-8 orbiting/spinning torus rings + heavy
rain) and `undersea-cave` (shallow coast + optics + submerged ellipsoidal cave). Same motif/seed/variant is
byte-identical; variants differ; generated seeds round-trip and pass CPU/GPU parity (undersea-cave variant t=2:
MAE 0.0326/255, PSNR 63.01 dB). LLM adapters (DeepSeek V4.1 Flash 1214 / Claude Sonnet 5.5) are layer above this
and remain optional.

### D31. Optional offline LLM authoring adapters for `generate` (2026-12-19)

**Context.** D28 fixed the two-layer policy and approved models but left `seedlab generate` procedural-only. The
authoring layer now needs real provider adapters (request shaping, response extraction, strict validation and
repair) without adding any dependency or LLM path to execution.

**Decision.** Add `src/synthesis/authoring.{hpp,cpp}` (in `seedlab_core`, namespace `synthesis`, never called by
render/benchmark/video/preview) with exactly two approved providers: `deepseek` = **DeepSeek V4.1 Flash 1214**
(API model `deepseek-flash`, `DEEPSEEK_API_KEY`, OpenAI-style `/chat/completions` request) and `claude` =
**Claude Sonnet 5.5** (API model `claude-sonnet-5.5`, `ANTHROPIC_API_KEY`, Anthropic `/v1/messages` request with
`anthropic-version: 2023-06-01`). Any other provider is rejected. The system prompt includes a valid v12 schema
example generated procedurally and requires one strict JSON seed; the user prompt carries the intent, seed number
and variant. Responses are extracted from prose/markdown fences into the first balanced JSON object, with
deterministic structural repair (single `{ "seed": {...} }` / root-array unwrap, drop root `provenance`), then
loaded through `seed::loadSeedString` and required to be version 12. Invalid replies are repaired by appending the
assistant text and the exact validation errors and retrying up to `--attempts` (default 3, 1..16); exhaustion throws
with the last errors. There is no silent fallback. The HTTP transport is injectable for tests; the CLI transport
runs an external `curl` (override `SEEDLAB_CURL`), reading the API key from the environment and passing it through
a temporary curl config file (owner-only permissions where supported) rather than argv or logs, deleting the temp
files on every exit path. `curl` + a key are optional offline tooling dependencies only.

CLI: `seedlab generate --list-providers` and `seedlab generate --prompt TEXT --provider deepseek|claude [--seed N]
[--variants K] [--attempts N] [--output PATH]`; `--motif` and `--prompt` are mutually exclusive. Each generated
seed is an ordinary strict v12 seed (same format/hash/determinism rules) and writes a deterministic provenance
sidecar next to it (`*.provenance.json`, schema `seedlab.provenance` v1): prompt, provider, model, api_model, seed,
variant, attempts, repaired flag and seed_id. No timestamps or secrets enter the sidecar. The seed format itself is
unchanged (v12; old seeds/hashes untouched).

**Measured/verified.** `seed-tests` covers provider allowlist, both request shapes, response parsing, extraction,
wrapper repair, validation-repair loop (malformed reply, fenced valid reply, v11 rejection -> v12), exhaustion,
provenance JSON and missing-key transport error; 17/17 CTest pass, all CPU/GPU parity tests unchanged. Offline CLI
smoke with a fake `curl` (dummy key, env-local only) produced a valid seed + provenance sidecar and round-tripped;
missing-key and `--list-providers` paths verified. No live provider API call was made (no key). Runtime benchmark
paths are untouched (no runtime LLM; render determinism/parity suites unchanged).

**Consequences.** Authoring is stochastic by design (same prompt may yield different worlds); provenance makes each
saved seed comparable/reproducible, while execution stays deterministic. Actual provider API model identifiers are
fixed constants in `authoring.cpp` and may need updating if a provider renames the approved model; only the two
approved models are accepted. Failed model output never renders silently: it must pass the same strict validation
as hand-written seeds. Live adapter testing waits on provider keys; later work can add a replay/saved-response mode
if offline reproducibility of a specific LLM draft is needed.

### D32. Dedicated gallery motifs and seeds: undersea cave, archipelago, glacier, canyon (2026-12-19)

**Context.** D30 introduced the procedural motif generator with three motifs but no dedicated gallery seed for
the submerged cave (and no other biome examples beyond the original coast/volcano family). The next catalog slice
needs broader world examples while preserving v12 schema, determinism and CPU/GPU parity.

**Decision.** Extend `synthesis::generateSeed` with three motifs and retune `undersea-cave`:
- `undersea-cave`: tropical shallow sea with clear optics (absorption ~[0.10–0.14, 0.036–0.046, 0.015–0.022]) and
  a larger, lower submerged cave ellipsoid (centerY ~5.2–6.7, radiusY ~8.6–10.2) that intersects the seabed so the
  dark cave wall reads through the refracted-water march; river bed, three charged objects, light rain on variants
  not divisible by 3. Camera looks down into the cove.
- `archipelago`: four randomized volcanic islands over tropical shallow water, three forest-canopy regions
  (`flora.forest`), clear optics, soft clouds, optional rain variant (variant 5 mod).
- `glacier`: high-relief alpine fjord with valley/river, a volcano peak, snow and glacier material bands, forest
  lower slopes, snowfall precipitation (`kind: "snow"`) and three rotated v12 geometry icebergs (icosahedron,
  ellipsoid shelf, octahedron); world stays shallow-water with cold optics.
- `canyon`: volcanic-palette sunset canyon with a deep meandering main valley/river plus tributary valley/river,
  rim forest, low water level (`0.8–2.2`) so canyon walls/floor are visible, warm sky/fog, optional lava pool on a
  rim for odd variants.

Add four dedicated strict v12 gallery seeds next to the existing samples, each a curated seed-20 variant-0 output
with bespoke id/description: `seeds/undersea_cave.seed.json` (`undersea-cave`), `seeds/archipelago.seed.json`
(`archipelago`), `seeds/glacier.seed.json` (`glacier-fjord`), `seeds/canyon.seed.json` (`canyon-sunset`). They are
ordinary v12 seeds (canonical ids and t=3 still hashes recorded in `docs/BENCHMARKS.md` and README) and need no
format/shader change. `scripts/package.ps1` renders all four at t=3 in the portable gallery.

**Measured/verified.** `seed-tests` iterates all six motifs (same seed/variant byte-identical, variants differ,
strict validation round-trip) and checks the four gallery seeds' version/round-trip plus motif features (cave op
and optics; >=4 volcanoes/>=3 forests; snow+glacier+kind-3 precipitation+>=3 geometry shapes; >=2 valleys/>=2
rivers+volcanic ecosystem+water level <5). Four new parity tests pass at 128x72, t=3 s (90 steps):
`backend-cpu-gpu-undersea-cave` MAE 0.0329/255, PSNR 62.96 dB; `backend-cpu-gpu-archipelago` 0.0305, 63.29 dB;
`backend-cpu-gpu-glacier` 0.0314, 63.06 dB; `backend-cpu-gpu-canyon` 0.0337, 62.86 dB; all GPU deterministic.
21/21 CTest pass; all legacy/v12 hashes remain unchanged. Benchmarks (1280x720, 2 AA, t=0, 10 warmup/30 frames):
undersea_cave 35.70 ms / 4.724 J/frame; archipelago 29.57 ms / 4.302 J/frame; glacier 28.90 ms / 3.866 J/frame;
canyon 26.56 ms / 3.503 J/frame (RTX 2060 SUPER, NVML board power including idle; thermal state varies). Visuals
inspected at 1280x720 t=3 (cave cavity, island chain, iceberg fjord, canyon river all visible).

**Consequences.** Catalog now has 15 checked-in seeds across 12 features and 6 generator motifs; the generator
remains deterministic PCG32 parameter exploration with no format/runtime dependency. Icebergs are static rotated
geometry (no bobbing); canyon uses a low water plane rather than a flow solver; the curated gallery seeds are
snapshots (generator output for other seed numbers/variants will vary parametrically). Next catalog work remains
the preview seed selector and `generate --sheet` contact sheet.

### D33. Contact sheet `generate --sheet` and multi-seed preview selector (2026-12-19)

**Context.** D32 completed dedicated gallery seeds; the remaining authoring/catalog slice is browsing generated
variants and checked-in seeds without opening individual files or launching one render per seed.

**Decision.** Two CLI features, both frontend-only (no seed format, shader or runtime changes):
- **`seedlab generate --sheet FILE.png`:** after generating the requested variants (procedural or LLM), renders them
  into one grid PNG via `runtime::Session` + `cli::composeContactSheet`. Options: `--sheet-columns N` (1..16,
  default 3), `--time S` (default 3.0 s), `--backend gpu|cpu` (default gpu), `--shaders DIR`, `--validate`. Tiles
  are fixed 320x180 rendered at the seed's AA samples; 4 px dark gaps; a 20 px dark label bar overlays each tile
  bottom using the dependency-free 3x5 HUD font (`<motif|provider> <seed> v<variant> | <seedid8>`, truncated with
  `...`). When `--sheet` is given without `--output`, seeds default to the `generated/` directory. The sheet options
  require `--sheet` (otherwise rejected). Composition lives in header-only `src/cli/sheet.hpp`
  (`composeContactSheet`, `truncateSheetLabel`).
- **Preview gallery selector:** `seedlab preview` (alias `play`) now accepts one or more seed files and/or
  directories containing `*.seed.json` (directory entries sorted by filename). It loads all seeds, starts at the
  first, and `PageUp`/`PageDown` or `B`/`N` cycle (wrapping; switching resets time to 0, unpauses and re-renders).
  `R` resets to the loaded current seed, HUD/title show `index/total filename` and erosion hints adapt to the
  current seed's version/model. The `F1`/`?` help overlay now lists seed switching and v12 wording. Single-seed
  invocation behaves as before.

**Measured/verified.** `hud-tests` now checks contact-sheet grid dimensions, gap background, tile copy, label bar
glyph pixels, column clamping (0 -> 1, > count -> one row), empty input and label truncation (`...` to width);
21/21 CTest pass (all parity/hashes unchanged). CLI smoke: `generate --motif archipelago --seed 7 --variants 6
--sheet-columns 3 --time 3 --output build/sheet-smoke/seeds --sheet build/sheet-smoke/sheet.png` produced six seeds
and a 968x364 PNG in 688.5 ms GPU (labels and variants visible, including the rain variant); `--backend cpu` single
canyon tile 320x180 took 223.0 ms; missing `--sheet` guards (`--sheet-columns requires --sheet`) verified. Preview
smoke loaded 3 explicit seeds and the `seeds/` directory (15 loaded, sorted with `archipelago.seed.json` first);
no-arg/nonexistent-seed errors verified.

**Consequences.** Browsing generated variants and seeds is fast and dependency-free; contact-sheet tiles are small
320x180 and the PNG writer is uncompressed (about 1 MiB for six tiles), intended for local preview/docs rather than
print quality. Preview edits and selected seed remain session-local and are not persisted; generated seeds still
write individually next to the sheet. Next roadmap work is the demoscene/energy and world-improvement tracks.

### D34. v13 cached-terrain fast path (`execution.terrain_cache`) (2026-12-20)

**Context.** Profiling `volcano` v10 with knob probes showed terrain fBm and the water-optics seabed march dominate
frame cost; the bit-exact pass (D26) had already exhausted easy inlining wins and noted that further energy wins
need an algorithm/output change behind a new seed version or shader variant. Target: a measured structural
optimisation with CPU/GPU parity and zero pixel change for legacy v1-v12 seeds.

**Decision.**
- **Seed format v13** adds required boolean `execution.terrain_cache` (v1-v12 load with cache absent/false and
  keep canonical bytes/ids/pixels; v1-v12 seeds containing the field are rejected). `seed::VERSION = 13`,
  `LEGACY_VERSION = 12`. `execution.terrain_cache = false` is allowed in v13 and keeps analytic terrain via the old
  `next` shader; `true` selects the fast path. Procedural motifs (`seedlab generate`) now emit v13 with cache true.
- **Height cache:** `synthesis::buildHeightCache` precomputes a deterministic 1024x1024 grid of static terrain
  heights including v8/v10 world terrain operations but excluding time-varying erosion. Domain is centered on the
  midpoint of `camera.position`/`camera.target` with `half = max(512, horizontal camera-target distance + 256)`
  world units, `cellSize = 2*half / 1023` (~1.0 world unit for current seeds). Rows are built with up to 16
  standard worker threads (deterministic values; ~24 ms once per seed on this machine). `sampleHeightCache` does
  bilinear interpolation with the exact shader formula; outside the grid (or v1-v12/v13-false) it falls back to
  analytic `terrainHeight`. Erosion delta is still added per sample on top of the cached base.
- **GPU:** binding 7 is a `StructuredBuffer<float>` height grid (`SEEDLAB_HEIGHT_CACHE` only, 4 MiB host-visible
  storage buffer created lazily on the first cached seed and reused while `canonicalJson(seed)` is unchanged).
  `SceneUniforms` grows to 400 bytes (`heightCache = originX, originZ, cellSize, enabled`) while legacy shaders
  compile `Globals` without the guarded vector (unchanged 384-byte layout). New fifth shader variant
  `landscape_fast.main.spv` compiles `landscape.slang` with `SEEDLAB_WORLD=1 SEEDLAB_GEOMETRY=1 SEEDLAB_NEXT=1
  SEEDLAB_HEIGHT_CACHE=1`; selection: v13+cache -> fast, otherwise the existing legacy/world/geo/next pipelines.
  `terrainHeight` in the fast variant samples the grid (4 loads + lerp) or falls back to analytic fBm out of bounds.
- **Samples/tests:** `seeds/archipelago_cached.seed.json` (no geometry) and `seeds/glacier_cached.seed.json`
  (geometry/icebergs) are v13 cache-true variants of the D32 gallery seeds with new ids/hashes; old v12 seeds and
  all legacy hashes remain unchanged.

**Measured (RTX 2060 SUPER, 1280x720, 2 AA, warmup 10/frames 30, alternating 3 runs per seed).**
- Profiling probes on `volcano` (single runs, knob changes also change output; thermal varies): optics off -59%
  wall (16.8 vs 41.1 ms), samples 1 -55% (18.5), octaves 3 -29% (29.0), max_steps 64 -30% (28.8), max_steps 16
  -49% (20.8), shadows off -12% (36.1), clouds off -8% (37.9).
- A/B old v12 analytic vs new v13 cached: `archipelago` wall 35.95 -> 9.99 ms (-72.2%), GPU 35.64 -> 9.69 ms,
  energy 5.126 -> 1.182 J/frame (-76.9%); `glacier` wall 35.52 -> 9.77 ms (-72.5%), GPU 35.14 -> 9.47 ms,
  energy 4.710 -> 1.147 J/frame (-75.6%). New mean board power ~117-122 W vs ~133-143 W old. Cache build adds
  ~24 ms once per seed (warmup excludes it); GPU allocated footprint +4 MiB (11.03 vs 7.03 MiB).
- Fidelity vs the analytic v12 reference at 1280x720, t=3 s: `archipelago` MAE 2.10/255, PSNR 33.33 dB;
  `glacier` MAE 1.01/255, PSNR 34.97 dB (differences concentrated in fine terrain silhouettes; visuals inspected).
- CPU/GPU parity for the cached path (128x72, t=3 s): `backend-cpu-gpu-archipelago-cached` MAE 0.0334/255,
  PSNR 62.89 dB; `backend-cpu-gpu-glacier-cached` MAE 0.0306/255, PSNR 63.27 dB; both GPU deterministic.
  23/23 CTest pass. All 15 existing v1-v12 seeds re-rendered to their documented hashes unchanged.
- Rejected: a separate no-geometry `next` shader variant (removing unused geometry code) measured no speedup
  (35.92 -> 36.06 ms within noise) and changed 1-8 pixels on affected seeds; not kept.

**Consequences.** v13 cached path cuts frame time ~72% and energy ~76% on representative shallow/geo seeds at the
cost of a one-time cache build and a small, measured fidelity trade-off; legacy seeds/hashes are untouched.
Limitations: fixed 1024 grid (~1 world unit cells), static cache excludes erosion delta (still sampled), analytic
fallback outside the grid, geometry still ray-marched analytically, and the cache costs 4 MiB VRAM while active.
Next energy/quality work: richer clouds/atmosphere (volumetric/scattering), TAA/perceptual metrics, and the
PC Demo vs 64K Intro scope decision.

### D35. Perceptual/structural image metrics: SSIM and edge error (2026-12-20)

**Context.** `compareImages` reported only pixel error (MAE, RMSE, PSNR); the roadmap's demoscene/quality track asks
for perceptual/structural metrics beyond pixel error, useful for AA quality, cached terrain fidelity and future
cloud/TAA comparisons.

**Decision.** Extend `optimization::ImageMetrics` (`src/optimization/metrics.{hpp,cpp}`) with two deterministic,
dependency-free metrics over RGB channels (alpha excluded, samples normalized to [0,1]):
- **`ssim`**: mean SSIM over RGB channels using 8×8 windows with stride 4 (single full-image window when an
  image dimension is ≤ 8), L=1, K1=0.01 (C1=0.0001), K2=0.03 (C2=0.0009), population variance/covariance per
  window; identical images return exactly 1.0 via the identical fast path. Printed as `ssim` in `experiment.json`.
- **`edge_mae`** (`edgeMeanAbsError`): mean absolute difference of gradient magnitudes per RGB channel;
  per-pixel gradient is central differences `(0.5*(p[x+1]-p[x-1]), 0.5*(p[y+1]-p[y-1]))` with clamped borders,
  magnitude `sqrt(gx²+gy²)`, averaged over W×H×3; identical images return 0. Captures silhouette/edge errors that
  blur into low MAE. Printed as `edge_mae` in `experiment.json`.
- `aa-quality-check` now prints and asserts monotonicity of SSIM (non-decreasing) and edge error (non-increasing)
  in addition to MAE; `experiment` CLI adds `ssim`/`edge_mae` table columns and JSON fields under each candidate's
  metrics. The scalar `score` and `pareto` flag remain wall×MAE for continuity; perceptual metrics are preserved
  raw for re-evaluation (a future multi-objective frontier can use them).

**Measured (2026-12-20, RTX 2060 SUPER / CPU metrics).**
- `aa-quality-check` 96×54 vs 16-sample reference: samples 1/2/4/8 → MAE 3.10282/2.30620/1.33648/0.72460 per 255,
  PSNR 30.85/33.80/38.11/42.96 dB, **SSIM 0.9466/0.9682/0.9884/0.9960**, **edge_mae 2.63999/1.87700/1.12259/
  0.62382 per 255**; all deterministic and monotonic.
- Experiment smoke (`archipelago` v12, 320×180, 3 candidates): JSON fields present; candidate SSIM 0.9874 /
  0.9794 / 0.9586 and edge_mae 0.00108 / 0.00300 / 0.00472 correspond inversely to wall time and MAE.
- CPU overhead: `experiment --candidates 8 --warmup 0 --frames 1` at 1280×720 changed total run wall from
  2.65–2.80 s (old binary) to 3.23–3.43 s (+~0.5–0.7 s for 8 candidate comparisons, ~70–80 ms per 1280×720 pair
  single-threaded). No GPU/render/runtime/energy change; 23/23 CTest pass; legacy hashes untouched.
- `optimization-tests` covers identical fast-path SSIM=1/edge=0, changed-pixel SSIM<1, uniform-tint vs sharp-edge
  ordering, shifted-edge error and metric determinism.

**Consequences.** Experiments and AA checks expose structural/perceptual quality alongside pixel error at a small
CPU tooling cost; the score/frontier formula is unchanged until a deliberate multi-objective redesign. SSIM is a
single-scale 8×8 box-window variant (not MS-SSIM); edge_mae is a simple central-difference structural proxy, not
a learned perceptual metric. Next: richer clouds/atmosphere and TAA.

### D36. Demoscene scope: 64K Intro build (`seedlab64k.exe`) (2026-12-20)

**Context.** The owner chose **64K Intro** over the PC Demo option (D28-adjacent demoscene ceiling decision).
This requires a separate, tiny, self-contained Windows intro binary rather than growing the main engine.

**Decision.** Add a standalone CRT-free/minimal **Windows x64 MSVC** target `seedlab64k` (`intro64k/main.cpp`,
`shaders/intro64k.slang`, committed generated `intro64k/shader_data.inc`), built only under
`if(MSVC AND WIN32)`:
- Minimal Win32 window (fixed 960×540 client area, `Esc`/close quits), dynamic `vulkan-1.dll` loading (no
  import lib/volk/SDL), own CRT-less entry (`/ENTRY:entry /NODEFAULTLIB /GS- /GR- /EHs-c- /Oi- /Zl`, custom
  `memset`/`memcpy`/`_fltused`), lazy Vulkan 1.1 instance/device/swapchain, own RGBA8 storage target, compute
  dispatch, `vkCmdBlitImage` to swapchain, FIFO present, UBO `float4(time, width, height, 0)`.
- Compact standalone Slang shader `intro64k.slang` (no `common.slang` import): fixed 5-octave fBm volcanic island
  with crater, 110-step adaptive terrain march + 6-step refine, 12-step terrain shadows, sun/sky/clouds, water
  plane with procedural ripples/Fresnel/sun specular, animated glowing lava crater + slope veins, three neon
  orbiting rings (torus SDF bounding-sphere march), ACES/gamma/vignette, slowly orbiting camera.
- SPIR-V (90,380 bytes raw) is embedded raw-deflate compressed (26,683 bytes) and decoded at startup by a tiny
  inflate implementation in `main.cpp` (stored/fixed/dynamic Huffman). `scripts/pack-intro64k.py <spv> <inc>`
  regenerates `intro64k/shader_data.inc`; the generated header is committed so builds need no Python.
- CTest `intro64k-size` (`intro64k/check_size.cmake`) fails if `seedlab64k.exe` exceeds 65,536 bytes.
  `scripts/package.ps1` copies `seedlab64k.exe` and a `SeedLab-64K.cmd` launcher into the portable release.

**Measured/verified (2026-12-20, RTX 2060 SUPER, Windows x64 MSVC 19.52).**
- Binary size **39,936 bytes** (60.9% of 64 KiB budget; 25,600 bytes free): 26,683 packed SPIR-V + 13,253
  runtime/PE; raw SPIR-V 90,380 bytes (packed ratio 29.5%); no external packer.
- `pwsh build.ps1`: **24/24 CTest on Windows** (the usual 23 + `intro64k-size`; on Linux CI the Windows-only
  target/test is omitted so 23/23); all main engine hashes/tests untouched.
- Manual smoke launch: window `SeedLab 64K` stays up and renders an animated 960×540 scene (screenshot captured
  via PrintWindow; visible volcano island, water reflections, clouds, glowing crater and three orbiting rings);
  `Esc`/close paths and no-CRT entry link verified by build/run.
- `intro64k/README.md` documents platform, budget, regeneration and limits.

**Consequences.** SeedLab now has a real ≤64 KiB standalone intro alongside the full engine, without bloating
`seedlab.exe` or touching seed format/legacy hashes. Limits: single fixed scene/resolution, no audio/text/logo,
no CPU fallback, Windows x64 MSVC-only, no resize handling; 25.6 KiB budget remains for future effects/music or
shader/runtime polish. The embedded header must be regenerated manually after shader edits (documented).

### D37. 64K Intro polish: reflective water, eruption plume, neon halo, procedural audio (2026-12-20)

**Context.** D36 left 25,600 bytes free in `seedlab64k.exe` and documented limits (water reflected only sky, flat
clouds, no audio, most bytes in inlined SPIR-V). Next roadmap step: polish the 64K Intro inside the budget
(effects/quality, optional audio, another GPU).

**Decision.** Keep the standalone Windows x64 MSVC target and change only `shaders/intro64k.slang` and
`intro64k/main.cpp` (plus regenerated `intro64k/shader_data.inc`):
- Shader: three-scale wave normals with terrain-reflected water rays (settled into background/fog), Schlick
  Fresnel, sun sparkle and shoreline foam; warped fBm3 cloud layer with directional light and warm sun glow;
  richer terrain albedo (grass/rock/volcanic/snow/beach) and darker volcanic cone with tighter crater pool and
  glowing slope veins; analytical volumetric eruption plume (cylinder slab intersection, 16 samples with fixed
  jitter, two-scale noise billows, lava underglow and embers, depth tested against `dist`); three slightly larger
  orbiting neon tori with additive halo (halo no longer replaces the background; fixes dark outline seen in
  development) and closer colors; ACES, vignette and 1/255 output dither. `marchTerrain` initializes `tHit`.
- `[noinline]` on heavy shader helpers (`terrainHeight`, `terrainNormal`, `skyColor`, `shadowAt`, `shadeTerrain`,
  `waterHeight`, `reflectTerrain`, `shadeWater`, `ringsSdf`, `eruptionPlume`): Slang `-O2` had ballooned raw
  SPIR-V to ~142 KB when inlined; noinline brings it to 65,144 bytes with no visible change at 960x540.
- Runtime: dynamic `winmm.dll` audio (`waveOutOpen`, `waveOutPrepareHeader`, `waveOutWrite`; if unavailable or
  `waveOutOpen` fails the intro stays silent and keeps rendering). Startup synthesizes an 8 s stereo 44.1 kHz
  16-bit PCM loop (~1.4 MiB BSS, no CRT math: own polynomial oscillator): 120 BPM Am-F-C-G pad, bass pulse,
  arp pluck, kick/snare/hat, ping-pong echo and short edge fades; two 4 s buffers are queued and re-submitted from
  `pumpAudio()` in the frame loop. `g_spirv` scratch buffer raised to 262,144 bytes (raw shader 65,144 bytes).
- CTest `intro64k-size` remains the only new Windows-only test (<= 65,536 bytes); no main-engine seed/shader/
  hash/test changes.

**Measured/verified (2026-12-20, RTX 2060 SUPER, Windows x64 MSVC 19.52).**
- `seedlab64k.exe` is **36,352 bytes** (55.5% of the 64 KiB budget; **29,184 bytes free**) = 20,696 bytes packed
  SPIR-V + 15,656 bytes runtime/PE (including audio synth); raw SPIR-V 65,144 bytes (raw-deflate ratio 31.8%).
  That is 3,584 bytes smaller than D36 (39,936) despite the added effects and audio; no external packer.
- `pwsh build.ps1`: **24/24 CTest on Windows** (23/23 on Linux CI, Windows-only target/test omitted); main
  engine hashes/parity tests untouched.
- Visual smoke via `PrintWindow` at ~3 s and ~10 s: window `SeedLab 64K` stays running; frames differ (camera
  orbits, water/foam, moving neon rings, rotating plume/clouds); lava crater and ash column visible.
- Audio verified with temporary dev instrumentation (removed from final binary): `waveOutOpen=0`, synthesis
  32 ms, PCM peak 32,768 with non-zero samples, `waveOutGetPosition` 146,321 samples after 200 loop iterations;
  a 12 s run (past the 8 s loop) stays alive and keeps rendering.
- Render cost: temporary instrumentation + `VK_PRESENT_MODE_IMMEDIATE_KHR` measured 2,698 us/frame average
  (300 frames, submit-to-idle, 960x540, RTX 2060 SUPER); the shipped FIFO build is vsync-paced (~60 Hz).
- Not done: second GPU vendor/device validation (only the RTX 2060 SUPER was available); CI does not launch the
  GUI/audio runtime, only `intro64k-size`.

**Consequences.** The intro gets substantially better water, clouds, lava, volumetric smoke, glowing rings and
procedural music while shrinking ~9% on disk and leaving 29,184 bytes for future work. Limits remain: fixed
960x540 single scene, Windows x64 MSVC-only, no text/logo/CPU fallback/resize handling, fixed audio level with no
mute/volume/device selection, and the embedded shader header must still be regenerated manually after edits.

### D38. Synthesis Loop v0: bounded goal -> candidates -> evidence (`seedlab synthesize`) (2026-12-20)

**Context.** The synthesis-engine task guide (`docs/plans/synthesis-engine/TASK_GUIDE.md`, organized from the
incoming Codex package) asks for the first end-to-end AI-assisted synthesis loop over existing SeedLab
capabilities: explicit goal -> candidates -> validation -> runtime measurement -> evidence/archive, without
expanding graphics, inventing a universal quality score or making an LLM mandatory at runtime. Audit of current
HEAD confirmed reusable pieces: `authorSeed`/`HttpTransport`/repair/provenance, deterministic `generateSeed`,
`runtime::Session`, metrics and `composeContactSheet`; existing `experiment` retains its own formula.

**Decision.** Add `synthesis::GoalSpec` (version 1 prompt/constraints/provider/motif/variants/rounds/objectives/
reference path) and `runSynthesis` in `src/synthesis/synthesize.{hpp,cpp}` (linked into `seedlab_gpu`, because it
uses `runtime::Session`; `seedlab_core` stays Vulkan/SDL-free), plus CLI `seedlab synthesize`:
- **Proposers:** offline deterministic `generateSeed(motif, seed, variant)` when `--provider` is omitted (no API
  key/network); otherwise the existing `authorSeed` adapter with explicit provider and injected `HttpTransport`
  (CLI passes `curlTransport`). Sequential calls only; max 8 variants × 2 rounds = 16 candidates.
- **Validation:** every seed passes strict current v13 validation before rendering; invalid or failed proposals
  are recorded (`proposal_failed`/`validation_failed`) without blocking other candidates. `seeds/` is never written.
- **Measurement:** same protocol as `experiment` (warmup, timed frames without readback collecting wall and valid
  GPU timestamps, two readback renders for image/hash/determinism). Resolution is locked for the run (from the
  reference or first valid candidate) so image metrics compare equal sizes.
- **Evaluation:** no scalar score. Reference `--reference-seed` (strict v13, rendered by the runtime, archived as
  `reference.seed.json`/`reference.png`) enables MAE/RMSE/PSNR/SSIM/edge_mae; without it, metrics are `null` and
  raw technical metrics + contact sheet are left for human visual review. Objectives are explicit (`wall_ms`,
  `gpu_ms`, `mae`, `ssim`, `edge_mae`); default `wall_ms` (+ `mae` with reference); Pareto is computed only over
  feasible rendered candidates with all configured objective values.
- **Constraints:** `max_wall_ms` (always measured) and `max_gpu_ms` (only valid GPU timestamps; otherwise
  constraint `unavailable` -> candidate `unverified`, never claimed as passed). No energy constraint in v0; NVML
  energy stays in `benchmark`.
- **Second round:** `--rounds 2` requires `--provider`; the round-2 prompt appends a structured summary of prior
  results (status, seed id, feasibility, raw wall/GPU means, reference metrics, unmet constraints), recorded in
  `rounds[].prompt` and provenance. No parallel provider calls.
- **Archive:** `candidate_XX.seed.json`, `.png`, `.provenance.json`, `synthesis.json` (format
  `seedlab.synthesis` v1), optional reference files and `sheet.png` contact sheet using `cli::sheet.hpp`.
- **Docs/tests:** new `docs/SYNTHESIS_ENGINE.md`; task guide moved/renamed to `docs/plans/synthesis-engine/`
  (`TASK_GUIDE.md`, `IMPLEMENTATION_PLAN.md`, `REPOSITORY_BASELINE.md`, `README.md`); new test
  `synthesis-engine-tests` with fake transport and CPU-only low-res sessions.

**Measured/verified (2026-12-20, Windows x64 MSVC 19.52, RTX 2060 SUPER; D37 + guide reorg HEAD `7dc3a78`).**
- `pwsh build.ps1`: **25/25 CTest on Windows** (24 functional/parity/unit + Windows-only `intro64k-size`), all
  passed; `synthesis-engine-tests` ~1.55 s; no existing test/hash/threshold changed. Linux CI not run locally;
  workflow will run 24 tests after push (`intro64k-size` omitted).
- CLI CPU smoke (64×36, 1 sample, 0 warmup / 1 frame, 2 procedural candidates, v13 reference): candidate-00 wall
  26.758 ms / MAE 0 / SSIM 1 / edge 0; candidate-01 wall 25.436 ms / MAE 0.05699 / SSIM 0.6628 / edge 0.02239;
  both feasible, 2-objective Pareto both; `sheet.png` 132×36.
- CLI GPU smoke (RTX 2060 SUPER, 320×180, 1 sample, 1 warmup / 3 frames, objectives `wall_ms,gpu_ms,mae`,
  constraints 1000 ms): candidate-00 1.109 ms wall / 0.948 ms GPU / MAE 0 / SSIM 1 / edge 0; candidate-01
  1.793 ms / 1.174 ms / MAE 0.06007 / SSIM 0.6914 / edge 0.01530; both feasible; Pareto `candidate-00`;
  sheet 644×180. Values are small smoke measurements, not a benchmark claim.
- Live provider calls not exercised (no API keys); fake DeepSeek transport tests two rounds/feedback, repair
  (attempts 2, repaired true) and proposal failure while another candidate renders. Fake/CPU tests require no
  Vulkan device or network; `synthesis-engine-tests` links `seedlab_gpu` only for `runtime::Session`.

**Consequences.** SeedLab now has a bounded, auditable synthesis loop over v13 seeds with offline and optional
LLM proposers, hard constraints, raw evidence, optional reference fidelity and explicit Pareto objectives, while
keeping deterministic runtime/render paths and existing `experiment` behavior untouched. Limits: no vision
judge/semantic score, no energy constraint, no auto-accepted winner, max 16 candidates/2 rounds, no arbitrary code
generation; live provider quality and Phase 2 guided mutations/operator discovery remain future work.

### D39. Phase 2a: deterministic mutation proposer in `seedlab synthesize` (2026-12-20)

**Context.** D38 delivered the bounded Synthesis Loop v0 (procedural/LLM proposers, optional v13 reference,
constraints, explicit objectives/Pareto, self-contained archive). The task guide and roadmap next step is
Phase 2: bring `explore`-style deterministic parameter mutations into the loop as an offline proposer alongside
the LLM, using explicit objectives/constraints instead of the old scalar experiment score, without changing
`experiment` semantics. `explore::generateCandidates` already tests deterministic mutation of four execution knobs
(`max_steps`, `shadow_steps`, `terrain.octaves`, `execution.samples`).

**Decision.** Extend `GoalSpec`/CLI with an offline mutation proposer:
- `GoalSpec` adds `proposer` (`procedural` default | `mutations`) and `baseSeedPath`; validation rejects unknown
  proposers, `mutations` without a base seed, `base-seed` outside `mutations`, and `mutations` combined with a
  provider or multiple rounds. `--proposer mutations --base-seed PATH` uses strict v13 parent seeds; the parent is
  validated before any output is created, archived as `base.seed.json`, and is **not** an implicit visual reference.
  Users pass the parent also as `--reference-seed` if fidelity against it is wanted.
- `--seed N` is the deterministic experiment seed for `generateCandidates(base, variants, N)`; candidate seeds are
  validated with `validateSeed` before rendering, rewritten to `candidate_XX.seed.json`, and measured with the
  existing resolution locking/warmup/timed/readback protocol. Fewer unique mutations than requested records the
  missing slot as `proposal_failed`.
- Provenance and `synthesis.json` record `authoring=mutation`, provider `mutations`, model `generateCandidates`,
  the exact mutation string (`max_steps=… shadow_steps=… octaves=… samples=…`) and `base_seed_id`; top-level JSON
  gains `goal.proposer`, `goal.base_seed_file` and `base {seed_id, seed_file}` (`null` otherwise). CLI prints the
  base id and each mutation line. No automatic winner/`seeds/` write; no renderer/shader/seed-format changes.
- Evaluation stays D38: optional reference metrics, constraints `max_wall_ms`/`max_gpu_ms`, feasibility and Pareto
  only over feasible candidates with all configured objectives; `experiment` and its formula are untouched.

**Measured/verified (2026-12-20, Windows x64 MSVC 19.52; CPU smoke + RTX 2060 SUPER GPU smoke).**
- `pwsh build.ps1`: **25/25 CTest on Windows** (same count; extended `synthesis-engine-tests` ran ~2.27 s).
  Earlier D38 Linux CI was green at 24/24; new Linux CI run is pending push.
- CPU mutation smoke (base = reference = generated v13 `volcanic-coast` seed 3 id `3d41cb16…`, `--seed 123`,
  3 variants, 64×36, warmup 0/frames 1, objectives `wall_ms,mae`, `--max-wall-ms 100000`): mutation strings
  `max_steps=96 shadow_steps=16 octaves=5 samples=2`, `96/6/7/2`, `48/16/6/8`; wall 27.219 / 27.949 / 28.454 ms;
  MAE 0.00346 / 0.00283 / 0.00907; SSIM 0.9847 / 0.9850 / 0.9528; edge 0.00304 / 0.00246 / 0.00764; all feasible;
  Pareto candidate-00 and candidate-01; sheet 200×36; archive includes `base.seed.json`.
- GPU mutation smoke (RTX 2060 SUPER, 320×180, warmup 1/frames 3, objectives `wall_ms,gpu_ms,mae`, constraints
  1000 ms): candidate-00 wall/GPU 3.233/2.578 ms, MAE 0.00344, SSIM 0.9760, edge 0.00225; candidate-01
  2.550/2.170 ms, MAE 0.00270, SSIM 0.9810, edge 0.00200; candidate-02 7.711/6.882 ms, MAE 0.00463, SSIM
  0.9720, edge 0.00352; all feasible; Pareto candidate-01; sheet 968×180. Small smoke checks, not benchmark claims.
- Tests cover proposer/base validation, base archive, deterministic mutation strings/seed ids/images across two
  runs, single-objective reference Pareto, provenance fields and proof that base is not an implicit reference.
  No live LLM calls (no API keys); LLM paths remain fake-transport tested.

**Consequences.** Synthesis Loop v0.5 can now search deterministic execution-knob mutations offline and score them
with real constraints/objectives/Pareto, while keeping D38 offline/LLM separation and `experiment` untouched.
Limits: mutations still cover only four execution knobs; no guided mutation selection or world/visual parameter
space yet (Phase 2b), no mutation+LLM rounds, no energy constraint/vision judge; the base seed is archived for
lineage but only an explicit `--reference-seed` provides fidelity metrics.

### D40. Phase 2b: visual/mixed mutation spaces and guided mutation round 2 (2026-12-20)

**Context.** D39 wired the legacy `explore::generateCandidates` execution-knob mutations into `synthesize` but
only varied four cost/quality knobs (`max_steps`, `shadow_steps`, `octaves`, `samples`), and rounds > 1 required an
LLM provider. The task guide Phase 2 asks to widen the mutation space to visual parameters and make selection
depend on declared constraints/objectives, keeping the legacy `experiment` formula and candidate generator intact.

**Decision.** Extend `explore` and `synthesize` with bounded, guided deterministic mutation search:
- `src/synthesis/explore.{hpp,cpp}` adds `MutationSpace { Execution, Visual, Mixed }` and
  `generateMutationCandidates(base, count, experimentSeed, space)`. `Execution` delegates to the untouched legacy
  `generateCandidates` (D39/experiment behavior preserved). `Visual` samples one bounded single-knob mutation per
  candidate from: terrain amplitude/baseFrequency/ridgeMix/warp, sun elevation/azimuth/intensity, atmosphere
  fogDensity/fogHeightFalloff/ambient/exposure, plus clouds coverage/opacity only when clouds are enabled and
  spectral/shallow water amplitude only for those water models. Values are clamped to validator ranges, no-op draws
  are rejected, mutation strings use `field=<core::formatFloat>` and duplicates are skipped. `Mixed` alternates
  execution and visual attempts. No new dependencies or seed-format changes.
- `GoalSpec`/CLI add `mutationSpace` (`--mutation-space execution|visual|mixed`, default `execution`); validation
  rejects unknown spaces and mutation spaces outside `--proposer mutations`. For mutations, `--rounds 2` is now
  allowed without a provider; procedural rounds >1 still require a provider and mutation+provider stays rejected.
- Guided round 2 for mutations is deterministic: select parents from round-1 rendered candidates, preferring the
  feasible local Pareto set (using D38 objectives/feasibility), then all feasible, then all rendered, then the
  archived base; cycle selected parents across slots and derive per-slot deterministic mutation seeds
  (`seedNumber + 1,000,003*round + 7,919*slot`). Candidates record `parent_seed_id`/`parent_label`; base
  `base_seed_id` stays the original parent; provenance and JSON record both. Rounds record `parent_seeds`
  (`{label, seed_id}`); mutation rounds keep `feedback_included=false` (no LLM feedback prompt). Model label is
  `generateCandidates` for execution and `generateMutationCandidates` for visual/mixed. Failed/empty proposals are
  recorded per candidate as before.
- Evaluation, constraints, Pareto, archive layout, `seeds/` non-writing and `experiment` behavior are unchanged.
  Tests extended in `optimization-tests` (legacy compatibility + visual/mixed validity/determinism) and
  `synthesis-engine-tests` (mutation-space validation, guided round 2 parent selection/reference Pareto, provenance,
  deterministic re-run, infeasible fallback). Docs updated (`SYNTHESIS_ENGINE.md`, README, ROADMAP, HANDOFF,
  ARCHITECTURE, EXPERIMENTS, BENCHMARKS).

**Measured/verified (2026-12-20, Windows x64 MSVC 19.52, CPU + RTX 2060 SUPER GPU smoke).**
- `pwsh build.ps1`: **25/25 CTest on Windows** (`synthesis-engine-tests` ~3.38 s); D39 Linux CI was green 24/24;
  new Linux CI run pending push. No shader/seed-format/renderer change.
- CPU guided visual smoke (base = reference = generated v13 `volcanic-coast` seed 3 id `3d41cb16…`, `--seed 123`,
  2 variants × 2 rounds, 64×36, warmup 0/frames 1, objectives `wall_ms,mae`, `--max-wall-ms 100000`): round 1
  `terrain.base_frequency=0.01569989` (wall 27.389 ms, MAE 0.01642, SSIM 0.8648, edge 0.00967, not Pareto) and
  `terrain.ridge_mix=0.62` (26.934 ms, 0.00693, 0.9646, 0.00515, Pareto); round 2 selected parent candidate-01 and
  produced `terrain.warp=0.3` (25.990 ms, MAE 0.01512, SSIM 0.8769, edge 0.00869, Pareto) and
  `sun.intensity=1.495264` (28.161 ms, MAE 0.01494, SSIM 0.9628, edge 0.00620); sheet 132×76; all feasible.
- GPU guided mixed smoke (RTX 2060 SUPER, 320×180, warmup 1/frames 3, objectives `wall_ms,gpu_ms,mae`, constraints
  1000 ms): round 1 execution `max_steps=96 shadow_steps=16 octaves=5 samples=2` (wall/GPU 2.568/1.959 ms, MAE
  0.00344, SSIM 0.9760, Pareto) and visual `terrain.base_frequency=0.009419934` (3.193/2.457 ms, MAE 0.02096,
  SSIM 0.8837, not Pareto); round 2 selected parent candidate-00 and produced execution
  `max_steps=192 shadow_steps=16 octaves=4 samples=2` (3.268/2.509 ms, MAE 0.00573, SSIM 0.9616) and
  `max_steps=80 shadow_steps=0 octaves=4 samples=4` (4.170/3.521 ms, MAE 0.00655, SSIM 0.9613); all feasible;
  Pareto candidate-00; sheet 644×364. Small smoke checks, not benchmarks. No live LLM calls.

**Consequences.** Offline synthesis search now explores bounded visual terrain/sun/atmosphere knobs and feeds
round-2 mutations from evidence-selected parents (feasibility/local Pareto), while preserving legacy execution
mutations and `experiment`. Limits: visual mutations are single-knob (no combinations/world operations/geometry
parameters yet — Phase 2c), no mutation+LLM hybrid rounds, no energy constraint/vision judge; guided parent
selection uses only observed feasibility/objectives, not an external semantic judge.

## D41 — World mutations and two-parent crossover (synthesis phase 2c)

**Context.** D40 mutated one execution or visual knob. The product goal is many worlds from very small seeds
("digital DNA"), which needs changes to what is in the world and recombination of two seeds.

**Decision.** New `src/synthesis/breed.{hpp,cpp}`: a `world` mutation space (operation/geometry parameters and
add/remove) and a `crossover` proposer. Crossover exchanges coupled gene groups, not individual fields, so that
camera and terrain, water and its forcing, or a volcano and its lava are never split (details in
`SYNTHESIS_ENGINE.md`). Children are accepted only after a strict loader round trip. A separate space keeps
`execution`/`visual`/`mixed` outputs byte-identical. No seed format, shader or renderer change, no new dependency.

**Rejected.** Field-by-field crossover (cameras inside mountains, broken CFL, orphaned lava); crossover in round 2
(existing parent selection can depend on wall time, which is not deterministic); generating `intersect` combines
(usually erases all geometry).

**Verified (2026-12-21, Windows x64 MSVC, RTX 2060 SUPER).** 25/25 CTest; ids and image hashes of the versioned
seeds (GPU at t=0 and t=3, CPU at t=3), of the procedural motifs, and of the D39/D40 mutation outputs identical
before and after; 56 bred children pass `backend-check` at t=3 (MAE 0.029-0.035/255, PSNR >= 62.56 dB) and
re-render standalone to the hash recorded in the run; the demo sheet is byte-identical across two runs.

**Consequences.** Validity is structural only: some children contain changes that are not visible.

## D42 — Visible-difference gate for bred children (phase 3, first step)

**Context.** D41 validity is structural: some children looked like a parent or a sibling. Searching over new
operators would spend candidates on changes nobody can see.

**Decision.** Fraction of pixels differing by more than 24/255 between 96x54 CPU reference probes, against parents
and earlier accepted children; recorded for `world`/`crossover`, gating only with `--min-difference`. Defaults
0.003 (world) and 0.05 (crossover), chosen from hand-judged pairs (`SYNTHESIS_ENGINE.md`). No new dependency.

**Rejected.** MAE (faint global shifts outrank local changes), an 8/255 pixel delta (water tint counts everywhere),
GPU probes (accept/reject would depend on the device), on by default (would change existing D41 outputs).

**Consequences.** Not semantic: related children can pass and small striking changes can be rejected. Each draft
costs one CPU render.

## D43 — Registered-operator AI proposer (phase 3, first step)

**Context.** D42 added the visible-difference gate. The next phase-3 step in the plan is an optional AI proposer
that proposes structures and combinations of operators that are already registered, without letting the model
invent code or new operators. The existing `authorSeed` path (D28/D31) accepts a free-form seed prompt; it needs
an explicit operator-aware proposal mode while keeping the generic `generate --prompt` and legacy provider paths
unchanged.

**Decision.** Add `GoalSpec.proposer = "ai"` (CLI `--proposer ai`), reusing the offline authoring adapter:
- `ai` requires an approved provider (`deepseek` = DeepSeek V4.1 Flash 1214 or `claude` = Claude Sonnet 5.5)
  and the injected `HttpTransport` (CLI keeps `curlTransport` + environment keys). It cannot be combined with
  `--base-seed`/`--partner-seed` or `--mutation-space`; rounds 1–2 use the existing structured feedback path.
  `--proposer procedural --provider ...` remains the legacy generic LLM path.
- `AuthoringRequest` gains an optional `proposerInstructions` string appended to the system prompt; empty keeps
  existing authoring requests byte-identical. For `ai`, `synthesize` supplies a static catalog of registered
  v13 operators: all registered `world.operations` kinds with their JSON fields/ranges, all registered
  `world.geometry` primitives with combine modes/optional v12 transforms/limits, and the registered water
  models/ecosystems. It instructs the model to use only those registered names and to return strict v13 JSON,
  never code, scripts, URLs or unknown fields.
- Proposals still go through `authorSeed`'s strict `loadSeedString`/v13 validation and repair attempts, then
  `synthesize`'s `validateSeed` gate before rendering. Provenance sidecars record `authoring: "llm"` plus
  `proposer: "ai"`, provider/model/api_model, prompt, seed/variant, attempts/repaired and seed id;
  `synthesis.json` records `goal.proposer: "ai"`, candidate `authoring.proposer: "ai"` and the visible-difference
  probe. The existing archive, constraints, objectives/Pareto and contact-sheet output are unchanged, and no
  runtime/shader path can call the proposer.
- `--min-difference` is allowed for `ai` (CLI `default` uses 0.003 as for `world`). Probes compare an accepted
  AI child against earlier accepted children (same CPU 96x54 probe/24 delta); the first child has no parent
  probes (`nearest: 2.0`, `nearest_label: "none"`). Without the option the fraction is recorded only. With the
  option, a too-similar proposal is recorded as `proposal_failed` and increments `difference_probe.rejected_similar`;
  it is not redrawn so provider calls stay bounded at one proposal per slot (plus bounded repair attempts).

**Rejected.** Letting the model emit C++/Slang or free-form operator definitions (phase 3b needs isolated
compilation/verification and must never execute model code in the main process); adding base-seed context or
mutation semantics to `ai` now; multiple provider redraws per slot (cost/latency and hidden network calls);
changing seed v13, shaders, renderer or required build/CI dependencies.

**Verified (2026-12-22, Windows x64 MSVC 19.52, CPU low-res fake transport).** `pwsh build.ps1`: **25/25 CTest
Windows** (`synthesis-engine-tests` extended with AI validation, operator-catalog request body, repair via
`authorSeed`, provenance/synthesis JSON fields, sibling probe comparison and `--min-difference` rejection; no
network/API key/live provider call). All CPU/GPU parity tests and legacy hashes passed unchanged.

**Consequences.** Phase 3 now has an audited offline AI proposer restricted to combinations of already
registered operators, with the existing bounded synthesis archive and optional visible-difference filtering.
Live provider output quality is still untested without API keys; no new operators, generated algorithm/Slang
kernel variants, vision judge or semantic score yet. The isolated compilation/parity path for generated
algorithm/kernel variants remains the next phase-3 step.

## D44 — Clamping shallow-water `dt` to the CFL limit in bred candidates: not needed (2026-12-22)

**Question.** Validation rejects shallow-water seeds with `sqrt(g·depth)·dt/dx > 0.7` (`validateSeed`). Would a
helper that lowers `dt` whenever a mutation changes depth, gravity, domain or grid avoid wasted candidates?
(Origin: reading the sound/light `c² = K/ρ` diagrams; the shallow wave speed `c = sqrt(g·h)` already is that form.)

**Audit.** No mutation space in `breed.cpp` (`execution`, `visual`, `mixed`, `world`) or `explore.cpp` touches
`water.shallow.depth/domain_size/grid/dt` or `fields.gravity`; `explore.cpp` only scales
`initial_amplitude`. Crossover moves `water`, `fields`, `objects` and `animation` together from one parent, so the
CFL inputs stay consistent. Procedural motifs in `generate.cpp` use fixed, valid values. The only way to get a
CFL-invalid candidate is the LLM authoring path, which already reports the error and repairs it through
`authorSeed` (the system prompt states "CFL must be <= 0.7").

**Decision.** No helper and no code change: it would be dead code in every deterministic path. The strict
validation stays the single source of truth. Revisit if a mutation space is added that edits shallow-water
depth, gravity, domain or grid; then lower `dt` there, never raise it, and keep valid seeds byte-identical.

**Rejected.** Auto-repairing `dt` inside `loadSeedString` for authoring (it would loosen the strict v13
validation of D28 to save a repair call); a new seed field for a target CFL (format change for no measured gain).

## D45 — Claude authoring route moved to Claude Sonnet 5.6 (2026-12-22)

**Context.** D28 approved Claude Sonnet 5.5, but the adapter sent the model ID `claude-sonnet-5.5` (the API ID uses
dashes) and a `temperature`, which the model rejects with a 400. Only fake transports had exercised it.

**Decision.** The approved Claude model is now **Claude Sonnet 5.6** (`claude-sonnet-5-6`), replacing 5.5 wherever
D28/D43 name it. The request sends no sampling parameters, sets `output_config.effort = "medium"` and raises
`max_tokens` to 16000 because thinking counts against it. DeepSeek requests are unchanged.

**Rejected.** Server-side `fallbacks`: it could answer with a model outside the approved list and blur provenance.

**Consequences.** Still untested against the live API.

## D46 — `opencode` authoring provider: a subscription instead of an API key (2026-12-26)

**Context.** The owner has no DeepSeek or Anthropic API key, only subscriptions, so `--proposer ai` had never
run against a real model.

**Decision.** A third provider, `opencode`, runs `opencode run` with the approved DeepSeek model. The agent it
defines denies every permission, runs in an empty temporary directory, and never gets `--auto`; the model can
only answer with text, which goes through the same validation as the other routes.

**Consequences.** Needs the OpenCode CLI, logged in. Sampling parameters (temperature, token limit) are the
CLI's, not ours. Initially verified on Linux only; **verified on Windows (2026-12-31)**: OpenCode CLI 2.6.7,
one live `synthesize --proposer ai --provider opencode --variants 1 --min-difference default` run at 64x36 CPU
(seed 1, warmup 0/frames 1) returned a strict v13 seed on the first attempt (`repaired=false`, seed id `3a4a8465…`)
using only registered world operations/geometry (volcano + lava, forest, clouds, columnar prism), rendered
feasible (34.753 ms, deterministic).

## Open questions / revisit triggers

- Replace adaptive heightfield march with a better silhouette method when AA/TAA work lands (D5/D6).
- Add real Vulkan allocation accounting if memory becomes a primary optimization objective (D10).
- Define objective schemas/constraints for experiments and richer candidate transformations in M2–M4 (D11).
- Evaluate packed seed encoding and a program/operation graph once seed size and structural search matter (D7).
- Decide whether a small compressed PNG writer/dependency is worth artifact size (D8).
