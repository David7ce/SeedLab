# Benchmarks and Measurements

This document records the measurement methodology and actual results. Claims require a recorded run; rerun the
commands below after any renderer/shader/backend change and update the tables with the new environment and numbers.

## Verified environment

| Item | Value |
| --- | --- |
| Date | 2026-12-17 |
| OS | Windows 11 |
| CPU threads available | 12 |
| GPU | NVIDIA GeForce RTX 2060 SUPER (discrete) |
| GPU driver | NVIDIA 621.47 (driverInfo `621.47`) |
| Vulkan API reported by driver | 1.4.357; SeedLab requests Vulkan 1.3 features |
| Compiler | Visual Studio 2026 18.13.2, MSVC 19.52 (`/O2 /DNDEBUG`, C++23) |
| CMake / Ninja | CMake 4.4.4, Ninja from Visual Studio |
| Slang | 2026.24.1 |
| SDL3 / Vulkan-Headers / volk | 3.4.22 / 1.4.370.0 / 1.4.370.0 |
| Seed | `seeds/landscape.seed.json` (v2, `36585f3d…`) lake; `seeds/coast.seed.json` (v3, `ca42b3af…`) coast/video; `seeds/swell.seed.json` (v4 spectral ocean, `fab22c99…`); `seeds/shallow.seed.json` (v5 shallow water, `31135dc5…`); `seeds/currents.seed.json` (v6 unified fields + objects, `b3010ef4…`); `seeds/optics.seed.json` (v7 water optics, `04f152fa…`); `seeds/world.seed.json` (v8 world ops, `fa89c49e…`); `seeds/geometry.seed.json` (v9 geometry, `aaef2919…`); `seeds/volcano.seed.json` (v10 slice 3, `984cab1e…`); `seeds/undersea_cave.seed.json` (v12 gallery, `45d4cfdd…`); `seeds/archipelago.seed.json` (v12 gallery, `c6d7e96e…`); `seeds/glacier.seed.json` (v12 gallery, `229e5e39…`); `seeds/canyon.seed.json` (v12 gallery, `57d56cda…`); `seeds/archipelago_cached.seed.json` (v13 cached, `428bf8db…`); `seeds/glacier_cached.seed.json` (v13 cached, `675eb60d…`) |
| Seed settings | 1280×720, `max_steps=256`, `shadow_steps=12`, `samples=4`, GPU backend, `render_scale=1` |

## Commands

```powershell
# GPU, 1280x720, 4 AA samples, 10 warmup + 60 measured frames, JSON report
build\seedlab.exe benchmark seeds\landscape.seed.json --backend gpu --warmup 10 --frames 60 --json build\bench-gpu-720.json

# GPU, same seed, single sample (no AA) for the cost comparison
build\seedlab.exe benchmark seeds\landscape.seed.json --backend gpu --samples 1 --warmup 10 --frames 60

# GPU, 1920x1080, 4 AA samples, 5 warmup + 30 measured frames
build\seedlab.exe benchmark seeds\landscape.seed.json --backend gpu --width 1920 --height 1080 --warmup 5 --frames 30

# CPU reference, 1280x720, 4 AA samples, 1 warmup + 3 measured frames (12 hardware threads)
build\seedlab.exe benchmark seeds\landscape.seed.json --backend cpu --warmup 1 --frames 3

# CPU reference, same seed, single sample
build\seedlab.exe benchmark seeds\landscape.seed.json --backend cpu --samples 1 --warmup 1 --frames 3

# Cross-backend correctness (CTest backend-cpu-gpu-match / backend-cpu-gpu-coast)
build\backend-check.exe seeds\landscape.seed.json
build\backend-check.exe seeds\coast.seed.json
build\backend-check.exe seeds\swell.seed.json
build\backend-check.exe seeds\shallow.seed.json 1.0
build\backend-check.exe seeds\currents.seed.json 3.0
build\backend-check.exe seeds\optics.seed.json 3.0
build\seedlab.exe benchmark seeds\swell.seed.json --warmup 5 --frames 30
build\seedlab.exe benchmark seeds\shallow.seed.json --warmup 5 --frames 30
build\seedlab.exe benchmark seeds\currents.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\optics.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\world.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\geometry.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\volcano.seed.json --warmup 10 --frames 30
build\seedlab.exe render seeds\swell.seed.json --output swell.png
build\seedlab.exe render seeds\shallow.seed.json --output shallow.png
build\seedlab.exe render seeds\currents.seed.json --time 3 --output currents.png
build\seedlab.exe render seeds\optics.seed.json --time 3 --output optics.png
build\seedlab.exe render seeds\world.seed.json --time 3 --output world.png
build\seedlab.exe render seeds\geometry.seed.json --time 3 --output geometry.png
build\seedlab.exe render seeds\volcano.seed.json --time 3 --output volcano.png
build\seedlab.exe video seeds\shallow.seed.json --output shallow.mp4 --seconds 4 --fps 30
build\seedlab.exe video seeds\currents.seed.json --output currents.mp4 --seconds 4 --fps 30

# AA error vs 16-sample reference at 96x54 (also CTest aa-quality-check)
build\aa-check.exe seeds\landscape.seed.json

# Coast benchmark and video export
build\seedlab.exe benchmark seeds\coast.seed.json --warmup 5 --frames 30
build\seedlab.exe render seeds\coast.seed.json --output coast.png
build\seedlab.exe video seeds\coast.seed.json --output coast.mp4
```

## Methodology

- **Warmup**: `warmup` renders run before timed samples, excluding one-time device/pipeline/target allocation.
- **Timed sample (GPU)**: `Session::render(seed, options, readback=false)` runs one compute dispatch and waits on
  its fence. **Wall ms** is steady-clock time around uniform upload, command recording, queue submit and fence
  wait, i.e. the single-frame end-to-end host-observed latency without readback. **GPU ms** comes from two
  `vkCmdWriteTimestamp2` queries (`ALL_COMMANDS`) surrounding the dispatch; converted with `timestampPeriod`.
  Readback is excluded from the timed loop; two additional readback renders after the loop compute the image
  SHA-256 and verify determinism (byte-identical hashes).
- **Timed sample (CPU)**: steady-clock time around the whole `renderCpu` call (all pixels and AA samples, worker
  thread startup/join). `--threads` defaults to hardware concurrency (12 here).
- **Statistics**: samples sorted; mean is arithmetic mean; median at 50th percentile index; p95 at 95th percentile
  index (`floor(0.95·(n-1))`); min/max are sample extremes.
- **Throughput**: `width·height / wall_mean` in MPix/s; single-frame FPS equivalent is `1000 / wall_mean`.
- **Host memory**: framebuffer bytes `w·h·4` (`3.52 MiB` at 1280×720, `7.91 MiB` at 1920×1080).
- **GPU allocated**: SeedLab's own target estimate = RGBA8 storage target + RGBA8 readback buffer + 512 B UBO/wave
  budget (`7.03 MiB` at 1280×720, `15.82 MiB` at 1920×1080), plus small simulation buffers when shallow/v6 is
  active; this estimate is not updated for per-grid simulation buffers. It excludes driver/loader overhead.
- **VRAM used (process)**: device-local heap usage reported by `VK_EXT_memory_budget` for this process, including
  driver overhead; it varies with other GPU activity/system state. Measured 9.8 MiB (720p run) and 14.4 MiB
  (1080p run) this pass; an earlier M0 pass reported 23.7/28.4 MiB with the same code paths, so treat it as an
  upper-bound-ish observation rather than a stable benchmark constant.
- **Energy**: during the timed render loop `GpuPowerSampler` loads NVIDIA NVML dynamically (no build or runtime
  dependency; Windows `nvml.dll`, Linux `libnvidia-ml.so.1`) and polls `nvmlDeviceGetPowerUsage` on a background
  thread every ~20 ms. Board power is integrated over the exact timed-loop window; `energy_joules_per_frame =
  joules_total / frames`. It includes GPU idle/desktop draw and is therefore an **estimate of total GPU energy
  during the loop**, not marginal render energy; compare runs on the same idle machine. Without NVML, a power
  sensor or a hardware Vulkan device (software `llvmpipe`/`lavapipe`/SwiftShader is skipped because NVML would only
  report idle board power), JSON records `energy_measured: false` (e.g. CPU backend or non-NVIDIA GPUs).

## Results

### GPU backend — 1280×720, 4 AA samples (warmup 10, frames 60)

| Metric | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms (render submit+wait, no readback) | 18.868 | 18.704 | 20.483 | 17.387 | 21.382 |
| GPU ms (Vulkan timestamp around dispatch) | 18.696 | 18.547 | 20.341 | 17.227 | 21.226 |

- Throughput: **48.84 MPix/s** (≈53 fps from mean wall time).
- Host memory: 3.52 MiB; GPU allocated (SeedLab targets estimate): 7.03 MiB; process VRAM observed: 9.8 MiB.
- Output image hash: `3f38e4101d723cfed580932285075f536a10f810a44c2c89b0a406e86e9de76c`.
- Determinism: yes (two readback renders byte-identical).

### GPU backend — 1280×720, 1 sample (no AA; warmup 10, frames 60)

| Metric | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 4.636 | 4.445 | 5.276 | 4.334 | 6.002 |
| GPU ms | 4.496 | 4.307 | 5.128 | 4.205 | 5.701 |

- Throughput: **198.79 MPix/s** (≈216 fps from mean wall time).
- Output image hash: `fc4f256f2fe4397d7c2ffc4efe55d081bd8fc60f2c8f11493606ad68b5dbbf92` (identical to the M0
  single-sample render, confirming `samples=1` preserves the old pixel-centre result).
- Determinism: yes.

### Anti-aliasing cost / quality

| Configuration | Wall mean | GPU mean | Throughput | Image hash |
| --- | --- | --- | --- | --- |
| 1280×720, samples=1 | 4.636 ms | 4.496 ms | 198.79 MPix/s | `fc4f256f…` |
| 1280×720, samples=4 | 18.868 ms | 18.696 ms | 48.84 MPix/s | `3f38e410…` |

Four jittered samples cost ≈4.07× single-sample wall time (≈4.16× GPU time) at 720p, almost exactly scaling with
sample count. Visual inspection shows smoother ridge/shore edges. Objective pixel-error quality is measured by the
`aa-quality-check` CTest entry (96×54 CPU renders vs a 16-sample reference; deterministic, monotonically
decreasing):

| Samples | MAE (/255) | RMSE (/255) | PSNR dB | SSIM | edge_mae (/255) |
| --- | --- | --- | --- | --- | --- |
| 1 | 3.10282 | 7.30882 | 30.85 | 0.9466 | 2.63999 |
| 2 | 2.30620 | 5.20533 | 33.80 | 0.9682 | 1.87700 |
| 4 | 1.33648 | 3.16861 | 38.11 | 0.9884 | 1.12259 |
| 8 | 0.72460 | 1.81421 | 42.96 | 0.9960 | 0.62382 |

The default sample seed uses `samples=4` for quality; `--samples 1`/candidate execution fields can trade quality
for speed. The reference is a finite 16-sample render; SSIM (8×8 windows, RGB mean) and edge_mae (central-gradient
magnitude error) are also monotonic here (D35) and are recorded in `experiment.json` alongside MAE/RMSE/PSNR.

### GPU backend — 1920×1080, 4 AA samples (warmup 5, frames 30)

| Metric | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 38.888 | 39.076 | 41.109 | 36.128 | 42.231 |
| GPU ms | 38.711 | 38.863 | 40.868 | 35.976 | 42.092 |

- Throughput: **53.32 MPix/s** (≈25.7 fps from mean wall time).
- Process VRAM observed: 14.4 MiB (host framebuffer 7.91 MiB, target estimate 15.82 MiB).
- Image hash: `133a589b0aac83583c6336d152b4607889a747caec7a9953ecc9191b26770523`.
- Determinism: yes.

### CPU reference — 1280×720, 4 AA samples (warmup 1, frames 3, 12 threads)

| Metric | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 2307.073 | 2308.898 | 2308.898 | 2301.243 | 2311.078 |

- Throughput: **0.40 MPix/s** (≈0.4 fps single-frame). GPU mean wall time is ~122× faster at the same quality
  (18.87 ms vs 2.31 s).
- Host memory: 3.52 MiB framebuffer.
- Output image hash: `b074731a76b2c76854b2b2a6ceb93d9f000bf9a8d5cbaf19bc7f05f99f1cef30` (differs from the GPU hash
  because some pixels round by one 8-bit step; see backend agreement below).
- Determinism: yes (same backend; byte-identical across CPU thread counts in unit tests).

### CPU reference — 1280×720, 1 sample (warmup 1, frames 3, 12 threads)

| Metric | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 614.715 | 598.029 | 598.029 | 597.641 | 648.473 |

- Throughput: 1.50 MPix/s. Output hash `d2ace95d03c9a7823fc85f7bee865c4f806fd0145fcd8eed686d88181d08e619`
  (same as the M0 CPU single-sample hash). Four CPU samples cost ≈3.75× the single-sample wall time.

### CPU/GPU agreement — `backend-check` at 128×72

| Metric | Value |
| --- | --- |
| MAE (RGB, normalized to [0,255]) | **0.0288 / 255** |
| RMSE | 0.1746 / 255 |
| PSNR | **63.29 dB** |
| Byte-identical | no (floating-point rounding) |
| GPU deterministic | yes |
| GPU pass / wall | 1.40 ms / 2.75 ms (single small dispatch, 4 samples/pixel; includes submit latency) |

The threshold in `tests/backend_check.cpp` is MAE ≤ 3/255 and PSNR ≥ 28 dB, far looser than observed so real
shader/reference divergence is caught while platform floating-point differences remain tolerable. Do not loosen
the threshold to hide divergence.

### Memory summary

| Resolution | Host framebuffer | GPU targets estimate | Process VRAM observed |
| --- | --- | --- | --- |
| 1280×720 | 3.52 MiB | 7.03 MiB | 9.8 MiB (this pass) / 23.7 MiB (earlier M0 pass) |
| 1920×1080 | 7.91 MiB | 15.82 MiB | 14.4 MiB (this pass) / 28.4 MiB (earlier M0 pass) |

VRAM figure includes device/context runtime overhead and varies with other GPU work; it is not the sum of
SeedLab's targets. `vramUsedMiB` can be `-1` (`unavailable`) when the device does not expose the memory budget
extension.

### Coast v3 seed — 1280×720, 2 AA samples, animated, clouds + auto ecosystem

Seed: `seeds/coast.seed.json` (v3, seed id `ca42b3af219173d312401e88b90a2115884258586f96d2c9be5f4ab1d35df448`,
seed 20 → auto ecosystem resolves to tropical; clouds enabled; camera orbit 10°/24 s; water speed 0.35). Static
time `t=0`; the still image hash is `ef54fe15fa1ec848222063bb58c5cb89525bdb2b06cdc5742c498f4159797501`.

| Metric (warmup 5, frames 30) | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 8.157 | 7.532 | 10.902 | 7.059 | 11.511 |
| GPU ms (timestamp) | 8.006 | 7.146 | 10.764 | 6.939 | 11.365 |

- Throughput: **112.98 MPix/s** (≈122.6 fps from mean wall time at 1280×720).
- Process VRAM: 8.1 MiB; deterministic: yes. Compared with the lake v2 seed, the coast scene uses 2 AA samples and
  adds 5-octave cloud noise, animated ripples and the tropical palette; GPU mean is 8.0 ms.
- CPU/GPU agreement (`backend-check` on coast, 128×72, 2 samples): MAE **0.0312/255**, RMSE 0.1768/255,
  PSNR **63.18 dB**, GPU deterministic. (Thresholds remain MAE ≤ 3/255, PSNR ≥ 28 dB.)
- Live preview smoke test: `preview seeds\coast.seed.json --width 960 --height 540` runs an animated window
  (Space pause/play added) and was verified alive after 4 s; not benchmarked as a present-mode measurement.

### Swell v4 seed — spectral ocean, 1280×720, 2 AA samples

Seed: `seeds/swell.seed.json` (v4, seed id `fab22c99a9862eae8c7031653a18d93f268e3ee31d941974edcbb2aa4abc5b64`,
seed 20 → tropical; 12 directional waves, amplitude 1.8, wavelengths 10–90, wind 190°, spread 40°, depth 35;
clouds enabled; time 0). Still image hash:
`ab686d20e84853d9d4ba31556b115f3ec822705e266959d11036bfd4083893cb`.

| Metric (warmup 5, frames 30) | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 8.897 | 8.046 | 11.790 | 7.739 | 12.223 |
| GPU ms (timestamp) | 8.740 | 7.918 | 11.602 | 7.590 | 12.058 |

- Throughput: **103.59 MPix/s** (≈112.4 fps from mean wall time), process VRAM 7.9 MiB, deterministic: yes.
- Cost vs flat coast v3 (8.16 ms wall): +0.74 ms mean for 12-wave spectral evaluation + 5-step surface
  intersection (runtime depends on how many pixels hit water).
- CPU/GPU agreement (`backend-check` on swell, 128×72, 2 samples): MAE **0.0316/255**, RMSE 0.1779/255,
  PSNR **63.13 dB**, GPU deterministic.
- Legacy hashes rechecked after v4: `landscape.png` still `3f38e410…`; `coast.png` still `ef54fe15…`.
- Invariants tested in `synthesis-tests`: displacement bounded by amplitude; `amplitude=0` gives flat
  `water.level` and zero gradient for all `t`; deterministic wave table and time evolution.

### Shallow v5 seed — 2D shallow-water ocean, 1280×720, 2 AA samples

Seed: `seeds/shallow.seed.json` (v5, seed id `31135dc5ef58cab617ef1857d18181747282862effd489d6987123504ff047ff`,
seed 20 → auto tropical; 128×128 staggered C-grid, domain 320, center (50, 0), fixed `dt = 1/30`, depth 8,
initial amplitude 0.9, damping 0.08, periodic walls; time 0). Still image hash:
`f08600f5abb0478adae02e5b23ec9a4e3625f7e69523cb270650aef2a957685a`.

| Metric (warmup 5, frames 30, t=0) | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 9.736 | 10.144 | 11.078 | 7.853 | 12.499 |
| GPU ms (timestamp) | 9.370 | 9.892 | 10.793 | 7.664 | 11.269 |

- Throughput: **94.66 MPix/s** (≈102.7 fps from mean wall time), process VRAM 7.9 MiB, deterministic: yes.
- CPU/GPU state/step parity (`backend-check` shallow, 128×72, t=1 s = 30 steps): MAE **0.0290/255**,
  RMSE 0.1704/255, PSNR **63.50 dB**, GPU deterministic (comparable to sampling-only models; the legacy shallow
  model state and render hash are unchanged).
- Shallow video (4 s, 30 fps, 120 frames, 720p, 2 AA): 4.08 s end-to-end (~34.0 ms/frame including simulation
  steps, readback and ffmpeg), H.264 ~1.13 MB. Benchmark timing above uses t=0 (no steps); per-frame cost grows
  with the number of simulation steps between renders.
- Invariants covered in `synthesis-tests`: initial bound and zero velocity; `initial_amplitude=0` stays flat and
  still over 60 steps/t=2 s; mass `Σeta` conserved for periodic and closed boundaries over 80 steps; finite
  stable energy; closed-domain outside returns flat; deterministic time evolution. Seed validation enforces
  CFL `sqrt(g·depth)·dt/dx ≤ 0.7`. Legacy hashes rechecked after v5: lake/coast/swell unchanged.

### Currents v6 seed — unified fields + charged objects on shallow water, 1280×720, 2 AA samples

Seed: `seeds/currents.seed.json` (v6, seed id `b3010ef453e2c4ad8d9ea6204ead0160068b7d3c2c675060daa41974fb32e075`,
seed 20 → auto tropical; shallow 128×128 grid, domain 320, `dt = 1/30`, depth 8; fields gravity 9.81, wind
`[3.5, 0, -2]` with gust 0.65 / period 8 s, electric `[0.4, 0, 0]`, magnetic `[0, 0, 0.35]`, water wind/electric
couplings 0.06/0.02; 3 charged objects). Rendered at t=3 s (90 steps) still hash:
`902f9514fc7c39774e92aee94c07406e51ba258ae9804c6983d7507f58427864`.

Command: `build\seedlab.exe benchmark seeds\currents.seed.json --warmup 10 --frames 30`.

| Metric (warmup 10, frames 30, t=0) | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 9.713 | 9.487 | 12.146 | 8.115 | 14.451 |
| GPU ms (timestamp) | 9.486 | 9.269 | 11.928 | 7.934 | 14.251 |

- Throughput: **94.88 MPix/s** (≈103.0 fps mean wall), process VRAM 9.8 MiB, GPU allocated estimate 7.03 MiB,
  deterministic: yes. Roughly equal to shallow v5 (benchmark runs at t=0; per-frame GPU cost includes simulation
  dispatches when time advances).
- CPU/GPU parity (`backend-check currents`, 128×72, t=3 s = 90 steps including impacts, splashes and object
  shading): MAE **0.0302/255**, RMSE 0.1739/255, PSNR **63.33 dB**, GPU deterministic.
- Video `currents.mp4` (720p, 2 AA, 30 fps, 120 frames = 4 s): 3.58 s end-to-end (~29.85 ms/frame including
  simulation steps, readback and ffmpeg).
- Invariants covered in `synthesis-tests`: v5 seed `simulationStep` equals water-only `shallowStep`; gravity fall,
  impact stops the sphere, one-step splash cleared next step; zero fields/gravity keep objects fixed; charged
  objects deflect under `E + v×B` while neutral objects ignore fields; wind coupling produces waves and conserves
  total mass; flat/still water is an exact equilibrium with zero forcing. `seed-tests` covers v6 canonical
  round-trip, field/object range errors, objects requiring shallow water and v5 rejecting v6 fields.
- Legacy pixel hashes rechecked after v6: landscape v2 `3f38e410…`, coast v3 `ef54fe15…`, swell v4 `ab686d20…`,
  shallow v5 `f08600f5…` unchanged.
- Footprint: `seedlab.exe` 3,270,144 bytes (3.12 MiB; +22,528 bytes vs. v5 build); shaders
  `landscape.main.spv` + `shallow.simulate.spv` + `objects.simulate.spv` = 157,352 bytes (153.7 KiB; landscape
  135,400, shallow 12,716, objects 9,236); total ≈3.27 MiB with no new dependency.

### Optics v7 seed — water optics on shallow/currents scene, 1280×720, 2 AA samples

Seed: `seeds/optics.seed.json` (v7, seed id `04f152fa467d36dbfcee46db4f2452c816008677c1a0dd0ff4fed5895f44b654`;
same as currents v6 plus `water.optics`: enabled, absorption `[0.55, 0.16, 0.07]`, ior 1.333, fresnel 0.02).
Rendered at t=3 s (90 steps) still hash:
`ce7a3a311f3e3ba507b02006b238301c1fd8e7bbfefe76604a86d9b3b4a31c6e`.

Command: `build\seedlab.exe benchmark seeds\optics.seed.json --warmup 10 --frames 30`.

| Metric (warmup 10, frames 30, t=0) | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 19.291 | 17.589 | 23.723 | 17.052 | 41.880 |
| GPU ms (timestamp) | 18.884 | 17.379 | 21.644 | 16.752 | 39.670 |

- Throughput: **47.77 MPix/s** (≈51.8 fps mean wall), process VRAM 11.7 MiB, GPU allocated estimate 7.03 MiB,
  deterministic: yes. Opt-in cost ≈2× currents because every water pixel performs a Snell-refracted second terrain
  march and shades the seabed with Beer-Lambert attenuation.
- CPU/GPU parity (`backend-check optics`, 128×72, t=3 s = 90 steps): MAE **0.0316/255**, RMSE 0.1778/255,
  PSNR **63.13 dB**, GPU deterministic.
- Invariants in `synthesis-tests`: v7 with `optics.enabled=false` equals v6 currents bit-identically on CPU;
  enabled changes the image; number determinism; absorption, ior (1.0 vs 1.333) and fresnel each change output;
  uniform tail packing (`opticsA`/`opticsB`). `seed-tests`: v7 round-trip/id, optics range/required checks, v6
  rejects optics, v7 rejects unsupported v8.
- Legacy pixel hashes rechecked after v7: landscape v2 `3f38e410…`, coast v3 `ef54fe15…`, swell v4 `ab686d20…`,
  shallow v5 `f08600f5…`, currents v6 `902f9514…` unchanged.
- Footprint: `seedlab.exe` 3,275,264 bytes (3.12 MiB; +5,120 B vs. v6 build); shaders
  `landscape.main.spv` 223,052 + `shallow.simulate.spv` 12,716 + `objects.simulate.spv` 9,236 = 245,004 bytes
  (239.3 KiB); total ≈3.36 MiB with no new dependency. The shader growth comes from compiling the separate optics
  function alongside the untouched legacy water function.

### World v8 seed — declarative world operations, 1280×720, 2 AA samples

Seed: `seeds/world.seed.json` (v8, seed id `fa89c49ed5e94e7047f54bc9bd60c6702c1cb66fe34777e32e410c09f0cabd68`;
optics base + 7 world ops: valley carve, river carve/wetness, volcano, snow, glacier, dark clouds, rain).
Rendered at t=3 s (90 steps) still hash:
`4666b056da49292a93d8c5a1d346d9125d06dedf039fd15d2bfb31235b02275f`.

Commands: `build\seedlab.exe benchmark seeds\world.seed.json --warmup 10 --frames 30`.

| Metric (warmup 10, frames 30, t=0) | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms (clean run) | 26.248 | 26.380 | 27.062 | 24.692 | 28.875 |
| GPU ms (timestamp, clean run) | 26.018 | 26.162 | 26.861 | 24.490 | 28.651 |

- Throughput: **35.11 MPix/s** (≈38.1 fps mean wall), process VRAM 10.3 MiB, GPU allocated estimate 7.03 MiB,
  deterministic: yes. An earlier run of the same command showed heavy variance (wall mean 40.371 ms, p95 67.335,
  median 29.165; GPU mean 39.504, p95 65.455, median 28.866 → 22.83 MPix/s, 10.4 MiB VRAM), likely clock/desktop
  noise; both are reported. Cost is driven by terrain ops looping per march step plus optics' second march.
- CPU/GPU parity (`backend-check world`, 128×72, t=3 s = 90 steps): MAE **0.0322/255**, RMSE 0.1803/255,
  PSNR **63.01 dB**, GPU deterministic.
- Invariants covered in `synthesis-tests`: valley/river carve lowers terrain along the meandering path
  (15+11 depth ops), volcano raises cone minus crater (>30 at center), far terrain unaffected; snow/glacier
  materials change the image; weather.clouds overrides clouds; rain/hail/snow overlays differ and are
  deterministic; `weather.precipitation.rate = 0.05` raises shallow mass by `rate·dt·steps·cells` within 5%
  (uniform source, finite). `seed-tests` covers v8 canonical round-trip/id, unknown op, width/kind/material-band
  validation, v7 rejecting world, v9 rejected.
- Legacy pixel hashes rechecked after v8: landscape `3f38e410…`, coast `ef54fe15…`, swell `ab686d20…`, shallow
  `f08600f5…`, currents `902f9514…`, optics `ce7a3a31…` unchanged.
- Footprint: `seedlab.exe` 3,297,792 bytes (3.15 MiB; +22,528 B vs v7); shaders `landscape.main.spv` 223,140 +
  `landscape_world.main.spv` 260,700 + `shallow.simulate.spv` 12,940 + `objects.simulate.spv` 9,236 = 506,016 B
  (494.2 KiB); total ≈3.63 MiB, no new dependencies.

### Geometry v9 seed — SDF/CSG primitives, 1280×720, 2 AA samples

Seed: `seeds/geometry.seed.json` (v9, seed id `aaef2919d38362dd026176cf9a558647e914539e2bbe60cdeeff95baf927e735`;
world scene with 10 shapes: sphere, box minus sphere, hex prism, pent pyramid, pentagon plate, ellipsoid,
hyperboloid, torus, icosahedron). Rendered at t=3 s (90 steps) still hash:
`c60fd09660e01d76ed3f0a43db923ddef900014b154f61a9f85698bc4fd42f3e`.

Command: `build\seedlab.exe benchmark seeds\geometry.seed.json --warmup 10 --frames 30`.

| Metric (warmup 10, frames 30, t=0) | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 32.956 | 32.686 | 34.581 | 30.622 | 35.433 |
| GPU ms (timestamp) | 32.693 | 32.423 | 34.339 | 30.393 | 35.105 |

- Throughput: **27.96 MPix/s** (≈30.3 fps mean wall), process VRAM 10.8 MiB, GPU allocated estimate 7.03 MiB,
  deterministic: yes. An earlier run before reshaping the shapes showed high variance (wall mean 47.8 ms, p95
  82.2, median 33.6; GPU mean 47.0 ms, p95 79.6 → 19.28 MPix/s); both recorded. Cost over world v8 is from
  sphere-tracing geometry pixels + central-difference normals (SDF loops evaluate up to 10 shapes).
- CPU/GPU parity (`backend-check geometry`, 128×72, t=3 s = 90 steps): MAE **0.0323/255**, RMSE 0.1798/255,
  PSNR **63.03 dB**, GPU deterministic.
- Invariants in `synthesis-tests`: every one of the 13 shape kinds renders differently from the bare scene and is
  deterministic; CSG subtract sphere on box changes the render vs box alone; geometry uniforms carry shape count
  and valid bounds; disabling geometry matches the bare world scene. `seed-tests`: v9 canonical round-trip/id,
  unknown geometry op, sides/minor-radius/first-combine validation, v8 rejects `world.geometry`, v10 rejected.
- Legacy pixel hashes rechecked after v9: landscape `3f38e410…`, coast `ef54fe15…`, swell `ab686d20…`, shallow
  `f08600f5…`, currents `902f9514…`, optics `ce7a3a31…`, world `4666b056…` unchanged.
- Footprint: `seedlab.exe` 3,323,392 bytes (3.17 MiB; +25,600 B vs v8); shaders `landscape_geo.main.spv`
  348,016 + `landscape_world.main.spv` 260,788 + `landscape.main.spv` 223,228 + `shallow.simulate.spv` 12,940 +
  `objects.simulate.spv` 9,236 = 854,208 B (834.2 KiB); total ≈4.00 MiB, no new dependencies.

### Volcano v10 seed — slice 3 ops (cave, forest canopy, lava, eruption), 1280×720, 2 AA samples

Seed: `seeds/volcano.seed.json` (v10, seed id `984cab1ebf1bb0efcd1c1a0c897ad87177b22d111cb10bf06c0d0ee8a575236d`;
10 world ops, empty geometry). Rendered at t=3 s (90 steps) still hash:
`0bf66a145fc2ea31afab542bb27cb29493d4e54f13b6bb2b65904f271a054908`.

Command: `build\seedlab.exe benchmark seeds\volcano.seed.json --warmup 10 --frames 30`.

| Metric (warmup 10, frames 30, t=0) | mean | median | p95 | min | max |
| --- | --- | --- | --- | --- | --- |
| Wall ms | 29.385 | 29.541 | 31.460 | 27.413 | 31.831 |
| GPU ms (timestamp) | 29.120 | 29.263 | 31.174 | 27.170 | 31.600 |

- Throughput: **31.36 MPix/s** (≈34.0 fps mean wall), process VRAM 13.4 MiB, GPU allocated estimate 7.03 MiB,
  deterministic: yes.
- Energy (NVML board power, RTX 2060 SUPER, 10 warmup + 30 frames): mean **149.2 W** (135.1–159.4 W, 40 samples),
  **4.42 J/frame**, 132.55 J over the timed loop (includes GPU idle/desktop draw; measured 2026-12-18).
- CPU/GPU parity (`backend-check volcano`, 128×72, t=3 s = 90 steps): MAE **0.0317/255**, RMSE 0.1780/255,
  PSNR **63.12 dB**, GPU deterministic.
- Invariants in `synthesis-tests`: full v10 seed deterministic and differs from its v8-op-only base; cave ellipsoid
  centered on the volcano surface changes the render (shows cave wall); forest canopy, lava emission and eruption
  plume each individually change the render vs base. `seed-tests`: v10 canonical round-trip/id, cave radius /
  forest band / lava inner radius / eruption intensity validation, v9 rejects v10 op names, v11 rejected.
- Legacy pixel hashes rechecked after v10: landscape `3f38e410…`, coast `ef54fe15…`, swell `ab686d20…`, shallow
  `f08600f5…`, currents `902f9514…`, optics `ce7a3a31…`, world `4666b056…`, geometry `c60fd096…` unchanged.
- Footprint: `seedlab.exe` 3,353,600 bytes (3.20 MiB; +30,208 B vs v9); shaders `landscape_next.main.spv`
  435,052 + `landscape_geo.main.spv` 348,016 + `landscape_world.main.spv` 260,788 + `landscape.main.spv` 223,228
  + `shallow.simulate.spv` 12,940 + `objects.simulate.spv` 9,236 = 1,289,260 B (1259.0 KiB); total ≈4.43 MiB,
  no new dependencies.

### Video export — coast, 1280×720, 2 AA samples, 30 fps, 8 s (240 frames)

Command: `build\seedlab.exe video seeds\coast.seed.json --output coast.mp4`.

- 240 frames rendered at `t = frame/30` and piped as raw RGBA to `ffmpeg` (libx264, yuv420p, CRF 18, veryfast).
- Elapsed **7.53 s** end-to-end → **31.38 ms/frame** average including GPU render, readback, pipe copy and
  ffmpeg encoding; output **2,519,112 bytes** (H.264, 1280×720, 8.0 s, yuv420p).
- A 1 s / 10 fps / 320×180 / 1-sample smoke clip also passed (43,102 bytes, 10 frames).
- Video requires external `ffmpeg`; timings vary with encoder load/disk and are end-to-end numbers, not pure GPU
  pass time.

## First experiment run (M1, baseline samples=4, warmup 2, frames 5, 6 candidates, experiment seed 1)

Command:

```powershell
build\seedlab.exe experiment seeds\landscape.seed.json --output experiments\run --candidates 6 --seed 1 --warmup 2 --frames 5
```

Baseline: wall 23.363 ms mean, GPU 22.139 ms mean, image `3f38e410…`, 4 samples. Candidate generation now varies
`max_steps`, `shadow_steps`, `octaves` and `samples`.

| Label | Mutation | Wall mean ms | GPU mean ms | MAE (normalized) | PSNR dB | Score | Pareto | Deterministic |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| candidate-00 | max_steps=96 shadow_steps=16 octaves=6 samples=2 | 6.300 | 6.177 | 0.00425 | 34.10 | 6.515 | yes | yes |
| candidate-01 | max_steps=64 shadow_steps=4 octaves=6 samples=4 | 11.256 | 11.097 | 0.00499 | 31.96 | 11.706 | no | yes |
| candidate-02 | max_steps=80 shadow_steps=0 octaves=6 samples=1 | 2.746 | 2.639 | 0.00727 | 31.20 | 2.906 | yes | yes |
| candidate-03 | max_steps=96 shadow_steps=0 octaves=6 samples=8 | 24.268 | 24.112 | 0.00634 | 32.34 | 25.499 | no | yes |
| candidate-04 | max_steps=112 shadow_steps=16 octaves=6 samples=4 | 13.931 | 13.824 | 0.00321 | 35.13 | 14.288 | yes | yes |
| candidate-05 | max_steps=48 shadow_steps=16 octaves=5 samples=4 | 9.701 | 9.580 | 0.01614 | 27.26 | 10.953 | no | yes |

- Best by documented score: `candidate-02` (`max_steps=80`, `shadow_steps=0`, `octaves=6`, `samples=1`) — fastest
  (2.75 ms wall), trading away AA and shadows (MAE 0.00727 normalized ≈ 1.85/255, PSNR 31.20 dB).
- Pareto frontier: **3 of 6** (candidate-00, candidate-02, candidate-04). candidate-04 has the best fidelity of
  the frontier (PSNR 35.13 dB, 13.93 ms); candidate-02 is the fastest cheap candidate; candidate-00 (6.30 ms,
  PSNR 34.10 dB) sits between. candidate-03 is dominated by candidate-04; candidate-01/05 are dominated by
  candidate-00.
- All candidates deterministic. Artifacts preserved in `experiments/run/`: `baseline.seed.json`, `baseline.png`,
  `candidate_XX.seed.json/.png`, `best.seed.json`, `best.png`, `experiment.json`.
- Baseline wall time varies a few percent between runs (22.5 ms in the preceding run); compare timings within the
  same run. With 5 frames on a desktop GPU, run-to-run variation is visible; use larger `--frames` for decisions.
  Raw metrics and the Pareto set are preserved so the score-based choice can be revisited.

### Erosion v11 seed - shallow-driven hydraulic erosion, 1280x720, 2 AA samples

Seed: `seeds/erosion.seed.json` (v11, seed id `f5b31af41ca185d2f32990429d4afff033fc1c3f9ec179d508a35fe0b0aa4ed0`)
extends the v8 world seed with `water.erosion` enabled (`capacity=0.08`, `erode_rate=1.5`, `deposit_rate=0.6`,
`max_delta=3.0`), upwind sediment advection, bed-slope capacity `(1+2*slope)` and effective-surface momentum
feedback `(eta+height)`, plus `execution.max_steps=128` (reduced from 256: A/B alternating 3 runs showed
32.4-33.9 -> 27.4-29.2 ms, 4.72-4.87 -> 4.02-4.28 J/frame, -17% time / -15% energy; visual delta MAE 0.29/255).
Rendered t=3 s still hash: `5ecfb002f26935a161c222ca180a24bee40242321ef979ee2f906f53826a1ab8`.
- CPU/GPU parity (`backend-cpu-gpu-erosion`, 128x72, t=3 s = 90 steps): MAE **0.0327/255**, RMSE 0.1811/255,
  PSNR **62.97 dB**, GPU deterministic.
- Benchmark (`--warmup 10 --frames 30`, t=0): wall mean **29.04 ms**, GPU mean **28.69 ms**, **31.73 MPix/s**,
  process VRAM 12.5 MiB; NVML energy **141.1 W mean**, **4.10 J/frame** (includes idle/desktop draw; GPU thermal
  state varied across runs). `SimCell` buffers doubled to 32 B/cell (128x128 = 0.5 MiB per ping-pong state).
- **Erosion sampling optimisation:** sampling `erosionHeightAt` bilinearly (4 loads + 4 modulo wraps per
  `terrainHeight` call) cost **+9.5 ms** (29.4 → 38.9 ms) even at t=0 with zero erosion height. Switching to a
  single nearest-cell load with power-of-two bitmask wrap cut the enabled render to **32.3 ms (-17%)** and
  **5.24 → 4.67 J/frame (-11%)**; visual delta vs bilinear is MAE **0.20/255** (edge silhouettes up to 227/255 on
  sparse edge pixels). CPU `shallowSampleHeight` mirrors the nearest-cell rule; legacy/v10 hashes unchanged.
- Invariants in `synthesis-tests`: initial height/sediment zero, bounded by `max_delta`, non-negative sediment,
  `Σ(height+sediment)` conserved, flat still water stays zero, disabled erosion is a no-op, enabled changes the rendered
  image, CPU render deterministic; `seed-tests`: v11 round-trip/id, range checks, non-shallow rejection, v10 rejects
  `erosion`. All nine legacy/v10 t=3 hashes rechecked unchanged.

### Bit-exact optimisation pass (2026-12-18) - A/B alternating runs

Changes (all bit-identical: every legacy/v9/v10 t=3 hash above rechecked unchanged): (a) `valueNoise` computes the
hash base once and derives the four corner hashes by wrapping-uint additions; (b) shadow visibility is skipped when
`ndl <= 0` (the direct term is already zero) in terrain/object/geometry shading on CPU and GPU; (c) world terrain/
material Gaussian terms `exp(-d²)`/`exp(-q²)` skip the SFU `exp` when the square is ≥ 80 (contribution < 2e-35,
far below float ulp of the height/albedo sum) on both CPU and GPU.

Method: same machine/session, old commit `c68f758` binary vs new binary, alternating old/new for 4 runs per seed
(`--warmup 10 --frames 30`, 1280x720, t=0, default AA). Because the GPU thermal/clock state drifted during the
session, absolute times are higher than the isolated section above; only the paired old/new deltas are meaningful.

| Seed | Old wall ms | New wall ms | Δ time | Old J/frame | New J/frame | Δ energy |
| --- | --- | --- | --- | --- | --- | --- |
| `volcano` v10 (2 AA) | 30.12 | 29.50 | -2.1% | 4.567 | 4.489 | -1.7% |
| `geometry` v9 (2 AA) | 35.82 | 34.44 | -3.8% | 5.208 | 5.119 | -1.7% |
| `world` v8 (2 AA) | 28.23 | 27.75 | -1.7% | 4.328 | 4.229 | -2.3% |
| `optics` v7 (2 AA) | 17.47 | 17.42 | -0.2% | 2.619 | 2.558 | -2.3% |
| `landscape` v2 (4 AA) | 20.73 | 20.52 | -1.0% | 2.989 | 2.977 | -0.4% |

- Result is a small, real **~1–4% time / ~0–2% energy** reduction with zero pixel change, not a step change: terrain
  fBm noise + ray marching dominate and must stay bit-exact for legacy hashes.
- Rejected experiment: fully unrolling the 6-octave 3D noise path (world/geo/v10) caused severe register pressure:
  `volcano`/`geometry`/`world` jumped to ~46–48 ms / 5.7–6.1 J per frame at ~120 W (stalled execution, lower power)
  vs ~27–32 ms / 4.2–4.9 J; reverted. Lower power did **not** mean lower energy - the energy metric caught it.
- Next energy wins require changing the algorithm/output (new seed version or new shader variant), not just inlining:
  e.g. fewer march/refine iterations, caching heights/normals, or decoupling expensive features behind seed flags.

### New gallery motifs: undersea cave, archipelago, glacier, canyon (2026-12-19)

Four new checked-in v12 gallery seeds exercise the extended `seedlab generate` motif set (dedicated curated seeds,
all deterministic, same strict schema v12; no schema change). Each has CPU/GPU parity and benchmark entries
(1280x720, 2 AA samples from seed execution, t=0 benchmark, `--warmup 10 --frames 30`):

| Gallery seed | Seed id | t=3s still hash | Parity MAE/255 (PSNR) | Wall mean | GPU mean | Throughput | Energy |
| --- | --- | --- | --- | ---: | ---: | ---: | ---: |
| `seeds/undersea_cave.seed.json` (tropical sea, underwater ellipsoidal cave + clear optics) | `45d4cfdde0dd6729d30f1d6d05871e3e267c7f5a20eccb27847b7bb986399524` | `ca87e8664885ae90090d31533ab7ef3ddebc56dea055db6f1761aec750e00856` | 0.0329 (62.96 dB) | 35.700 ms | 35.442 ms | 25.82 MPix/s | 132.3 W / 4.724 J/frame |
| `seeds/archipelago.seed.json` (tropical forested island chain, shallow water) | `c6d7e96e3ff3a65162189ef8fa50d68080ece9753a3b4a1e30ba5d175adc4c64` | `be479437df45f9346135b99d79708e43084ad505d688feaba26de265105bd37d` | 0.0305 (63.29 dB) | 29.569 ms | 29.328 ms | 31.17 MPix/s | 145.4 W / 4.302 J/frame |
| `seeds/glacier.seed.json` (alpine glacial fjord, snow, icebergs) | `229e5e39b00ed10efed43e35fb229417a8330b06c9462a2a01bfaea99625b139` | `cb50773879f5547e4073bca3cc71b177cb3c7b028e68a41ec190423183249ca4` | 0.0314 (63.06 dB) | 28.896 ms | 28.659 ms | 31.89 MPix/s | 133.8 W / 3.866 J/frame |
| `seeds/canyon.seed.json` (volcanic-palette river canyon at sunset) | `57d56cdab9186b2a29105037737d7ff08f4f6766a5909095c17e8b0fd8b7add5` | `08affe429ff839f4cf80c4527c4cdd38b849ed7e4b046dec99fe489d505c7a96` | 0.0337 (62.86 dB) | 26.563 ms | 26.302 ms | 34.70 MPix/s | 131.8 W / 3.503 J/frame |

- Parity tests pass at 128x72, t=3.0 s (90 shallow-water steps): `backend-cpu-gpu-undersea-cave` (RMSE
  0.1813/255), `backend-cpu-gpu-archipelago` (0.1746/255), `backend-cpu-gpu-glacier` (0.1793/255),
  `backend-cpu-gpu-canyon` (0.1835/255); all GPU deterministic; 21/21 CTest pass. Legacy v1-v12 hashes unchanged.
- Throughput uses wall mean (921600 pixels / wall mean); energy is optional NVML board-power over the timed loop
  including idle/desktop draw, measured in one session on the RTX 2060 SUPER (thermal/background state varies;
  compare within this run). All use 2 AA samples and shallow water simulation state (128x128 x 32 B cells
  ping-pong); process VRAM was not separately recorded for these four runs.
- `seedlab generate` motif validation now covers six motifs (`volcanic-coast`, `rings-storm`, `undersea-cave`,
  `archipelago`, `glacier`, `canyon`); same seed/variant is byte-identical and variants differ; gallery seed tests
  also check motif features (cave op, >=4 islands/>=3 forests, snow/glacier/snow pkind + >=3 icebergs, >=2
  valleys/rivers) and canonical round-trips.

### Structural optimisation: v13 cached-terrain fast path (D34, 2026-12-20)

Profiling probes on `seeds/volcano.seed.json` (single runs each, 1280x720, 2 AA, `--warmup 10 --frames 30`, t=0,
RTX 2060 SUPER; changing knobs also changes output and GPU thermal state varied, so this ranks hotspots rather
than measuring a single feature in isolation):

| Probe (volcano v10) | Wall mean ms | GPU mean ms | NVML J/frame | vs base wall |
| --- | ---: | ---: | ---: | ---: |
| base | 41.11 | 40.81 | 5.58 (recheck 41.35 ms / 6.07 J) | — |
| `shadow_steps = 0` | 36.13 | 35.75 | 5.00 | -12% |
| `max_steps = 64` | 28.81 | 28.51 | 4.23 | -30% |
| `max_steps = 16` | 20.84 | 20.55 | 3.06 | -49% |
| `terrain.octaves = 3` | 29.00 | 28.70 | 3.92 | -29% |
| `terrain.octaves = 1` | 24.87 | 24.53 | 3.36 | -40% |
| clouds disabled | 37.94 | 37.61 | 5.43 | -8% |
| `water.optics.enabled = false` | 16.77 | 16.40 | 2.64 | -59% |
| `execution.samples = 1` | 18.50 | 18.15 | 2.71 | -55% |

Conclusion: per-step terrain fBm and the water-optics seabed march dominate; shadows are ~12% and clouds ~8%.
`buildHeightCache` replaces per-hit fBm with a bilinear lookup in a 1024x1024 static grid (4 MiB, binding 7).

A/B alternating 3 runs each on the same machine/session (`--warmup 10 --frames 30`, 1280x720, 2 AA, t=0): old
binary `build/baseline` (v12 analytic) vs new binary (v13 cached). Seed files are the v12 gallery seed and its
cache-true v13 counterpart.

| Seed pair | Old wall / GPU / J | Cached wall / GPU / J | Δ wall | Δ energy | Visual vs v12 (1280x720 t=3) | Cached parity (128x72 t=3) |
| --- | --- | --- | ---: | ---: | --- | --- |
| `archipelago` v12 vs `archipelago_cached` v13 | 35.95 ms / 35.64 ms / 5.126 J | 9.99 ms / 9.69 ms / 1.182 J | -72.2% | -76.9% | MAE 2.10/255, PSNR 33.33 dB | MAE 0.0334/255, PSNR 62.89 dB |
| `glacier` v12 vs `glacier_cached` v13 | 35.52 ms / 35.14 ms / 4.710 J | 9.77 ms / 9.47 ms / 1.147 J | -72.5% | -75.6% | MAE 1.01/255, PSNR 34.97 dB | MAE 0.0306/255, PSNR 63.27 dB |

- Mean board power: old ~133-143 W, cached ~117-122 W. Cache build adds ~24 ms once per seed on the host
  (1024x1024 with up to 16 worker threads; warmup excludes it; tiny 64x36 first-frame render 29.0 vs 4.3 ms).
- Memory: +4 MiB device-local host-visible storage buffer (GPU allocated report 11.03 vs 7.03 MiB while active);
  process VRAM observed 9.2-9.3 MiB in these renders.
- Fidelity trade-off: differences concentrate on fine silhouettes because the 1024 grid (~1 world-unit cells) is
  bilinearly interpolated vs analytic fBm; visually inspected at 1280x720 t=3 for both cached seeds.
- Legacy untouched: all 15 existing v1-v12 seed renders rechecked at their documented hashes; 23/23 CTest pass
  (including both new cached parity tests). Rejected: no-geometry `next` shader variant (no speedup, 1-8 pixels
  differed).

### 64K Intro standalone target (D36, 2026-12-20)

Owner selected the **64K Intro** demoscene ceiling (over PC Demo). New Windows x64 MSVC-only target
`seedlab64k.exe` (`intro64k/main.cpp`, standalone compact `shaders/intro64k.slang`, committed packed header
`intro64k/shader_data.inc`). Size budget (the intro metric; no 3D render path changes in `seedlab.exe`):

| Component | Bytes | Notes |
| --- | ---: | --- |
| Embedded raw-deflate SPIR-V (`shader_data.inc` array in PE) | 26,683 | raw SPIR-V 90,380 bytes, packed ratio 29.5% |
| Runtime code + PE headers/imports | 13,253 | CRT-free Win32 window + dynamic Vulkan + own inflate decoder |
| **Total `seedlab64k.exe` on disk** | **39,936** | **60.9% of 65,536-byte budget; 25,600 bytes free** |

- `intro64k-size` CTest enforces ≤65,536 bytes: **24/24 CTest on Windows** (23 + size; Linux CI omits the
  Windows-only target and runs 23/23). `python scripts/pack-intro64k.py build/intro64k.spv intro64k/shader_data.inc`
  regenerates the packed header after editing `intro64k.slang`; no external packer/UPX.
- Runtime smoke (RTX 2060 SUPER): `seedlab64k.exe` launches its fixed 960×540 `SeedLab 64K` window, stays running
  and renders the animated volcanic coast (fBm terrain, water/Fresnel/sun, clouds, glowing crater/veins, three
  orbiting neon torus rings); screenshot captured with Win32 `PrintWindow`; `Esc`/close exits. `Esc`/close paths
  and CRT-free entry link verified by build/run; no main-engine seed/shaders/hashes changed.
- Limits: Windows x64 MSVC-only, fixed 960×540 single scene, no audio/text/logo/resize/CPU fallback; 25.6 KiB budget
  remains for follow-up polish.

### 64K Intro polish (D37, 2026-12-20)

Reflective water, richer clouds/lava, volumetric eruption plume, neon halo and procedural audio; still standalone
and within budget:

| Component | Bytes | Notes |
| --- | ---: | --- |
| Embedded raw-deflate SPIR-V (`shader_data.inc` array in PE) | 20,696 | raw SPIR-V 65,144 bytes, packed ratio 31.8% (`[noinline]` helpers) |
| Runtime code + PE headers/imports + audio synth | 15,656 | CRT-free Win32/Vulkan runtime + dynamic winmm synth loop |
| **Total `seedlab64k.exe` on disk** | **36,352** | **55.5% of 65,536-byte budget; 29,184 bytes free** |

- Visual smoke (RTX 2060 SUPER): captures at ~3 s and ~10 s differ (camera orbit, moving rings/water/plume);
  terrain reflections/foam, layered clouds, dark volcanic cone with lava veins, volumetric ash plume and glowing
  rings visible. Temporary instrumentation: submit-to-idle avg **2.70 ms/frame** (300 frames, 960x540,
  `IMMEDIATE` present, uncapped); shipped FIFO build is vsync-paced.
- Audio (temporary dev instrumentation, removed from final binary): `waveOutOpen=0`, synth 32 ms, PCM peak
  32,768 with non-zero samples, `waveOutGetPosition` 146,321 samples after 200 calls; 12 s run past the 8 s loop
  stays alive. Synthesized 120 BPM Am-F-C-G stereo loop (pad, bass, arp, drums, echo), no audio file asset.
- `pwsh build.ps1`: 24/24 Windows CTest (23/23 Linux CI). Not done: second GPU vendor/device validation.

### Synthesis Loop v0 (D38, 2026-12-20)

No renderer/shader/seed-format change; measurements below are small CLI smoke checks, not performance claims:
- `pwsh build.ps1`: **25/25 CTest on Windows** (24 functional/parity/unit + Windows-only `intro64k-size`);
  new `synthesis-engine-tests` ran in ~1.55 s on CPU. Linux CI not run locally; workflow runs 24 tests.
- CPU smoke (`--backend cpu --width 64 --height 36 --samples 1 --warmup 0 --frames 1`, 2 procedural
  candidates, v13 reference): candidate-00 wall 26.758 ms / MAE 0 / SSIM 1 / edge 0; candidate-01 wall
  25.436 ms / MAE 0.05699 / SSIM 0.6628 / edge 0.02239; both feasible, 2-objective Pareto both;
  `sheet.png` 132x36; archive complete.
- GPU smoke (RTX 2060 SUPER, Vulkan, 320x180, 1 sample, warmup 1 / frames 3, objectives
  `wall_ms,gpu_ms,mae`, constraints 1000 ms each): candidate-00 wall 1.109 ms / GPU 0.948 ms / MAE 0 /
  SSIM 1 / edge 0; candidate-01 wall 1.793 ms / GPU 1.174 ms / MAE 0.06007 / SSIM 0.6914 / edge 0.01530;
  both feasible; Pareto `candidate-00`; `sheet.png` 644x180.
- Live LLM calls are not benchmarked (no API keys); LLM paths are covered by fake-transport tests. The
  existing `experiment` score/formula and all renderer benchmarks are unchanged.

### Synthesis Loop v0.5: mutation proposer (D39, 2026-12-20)

No renderer/shader/seed-format change; small CLI smoke checks, not performance claims:
- `pwsh build.ps1`: **25/25 CTest on Windows**; extended `synthesis-engine-tests` ~2.27 s (proposer/base
  validation, base archive, deterministic mutation strings/seed ids/images, single-objective Pareto, base not
  implicit reference). Linux CI pending push (D38 was green 24/24).
- CPU mutation smoke (`--proposer mutations --base-seed <ref> --reference-seed <ref> --seed 123 --variants 3
  --backend cpu --width 64 --height 36 --warmup 0 --frames 1 --objectives wall_ms,mae --max-wall-ms 100000`):
  candidate-00 27.219 ms wall / MAE 0.00346 / SSIM 0.9847 / edge 0.00304; candidate-01 27.949 ms / 0.00283 /
  0.9850 / 0.00246; candidate-02 28.454 ms / 0.00907 / 0.9528 / 0.00764; all feasible; Pareto candidate-00/01;
  `sheet.png` 200×36; `base.seed.json` archived.
- GPU mutation smoke (RTX 2060 SUPER, 320×180, warmup 1 / frames 3, objectives `wall_ms,gpu_ms,mae`, constraints
  1000 ms each): candidate-00 3.233 ms wall / 2.578 ms GPU / MAE 0.00344 / SSIM 0.9760 / edge 0.00225;
  candidate-01 2.550 / 2.170 ms / 0.00270 / 0.9810 / 0.00200; candidate-02 7.711 / 6.882 ms / 0.00463 / 0.9720 /
  0.00352; all feasible; Pareto candidate-01; `sheet.png` 968×180.
- No live LLM calls (no API keys); existing `experiment` score/formula and renderer benchmarks are unchanged.

### Synthesis Loop v0.5: guided visual/mixed mutations (D40, 2026-12-20)

No renderer/shader/seed-format change; small CLI smoke checks, not performance claims:
- `pwsh build.ps1`: **25/25 CTest on Windows**; extended `optimization-tests` (legacy execution compatibility,
  visual/mixed valid v13 seeds/unique strings/determinism) and `synthesis-engine-tests` (~3.38 s; guided parent
  selection, provenance, deterministic rerun, infeasible fallback). D39 Linux CI green 24/24; new run pending push.
- CPU guided visual 2×2 smoke (base/ref generated v13 `volcanic-coast` seed 3, `--seed 123`, 64×36, warmup 0 /
  frames 1, objectives `wall_ms,mae`, max wall 100000 ms): round 1 `terrain.base_frequency=0.01569989`
  (27.389 ms, MAE 0.01642, SSIM 0.8648, not Pareto), `terrain.ridge_mix=0.62` (26.934 ms, MAE 0.00693,
  SSIM 0.9646, Pareto); round 2 parent candidate-01 → `terrain.warp=0.3` (25.990 ms, MAE 0.01512, Pareto),
  `sun.intensity=1.495264` (28.161 ms, MAE 0.01494); sheet 132×76.
- GPU guided mixed 2×2 smoke (RTX 2060 SUPER, 320×180, warmup 1 / frames 3, objectives `wall_ms,gpu_ms,mae`,
  constraints 1000 ms): round 1 execution `96/16/5/2` (wall 2.568 ms / GPU 1.959 ms / MAE 0.00344, Pareto)
  and visual `terrain.base_frequency=0.009419934` (3.193/2.457 ms, MAE 0.02096); round 2 parent candidate-00 →
  `192/16/4/2` (3.268/2.509 ms, MAE 0.00573) and `80/0/4/4` (4.170/3.521 ms, MAE 0.00655); Pareto candidate-00;
  sheet 644×364.

### Synthesis Loop: live OpenCode AI proposer route (D46, 2026-12-31)

Route smoke check on Windows x64 MSVC, not a quality or performance benchmark:
- `pwsh build.ps1`: **25/25 CTest** (unchanged; `synthesis-engine-tests` 11.46 s).
- Live `synthesize --prompt "a calm volcanic coast with one sea stack at dusk" --proposer ai --provider opencode
  --variants 1 --min-difference default --seed 1 --width 64 --height 36 --samples 1 --warmup 0 --frames 1
  --backend cpu` (OpenCode CLI 2.6.7, `opencode-go/deepseek-v4.1-flash`): 1 attempt, `repaired=false`, strict v13
  seed id `3a4a8465…` using only registered ops/geometry (volcano + lava, forest, clouds, columnar prism);
  rendered feasible, deterministic, wall 34.753 ms, visible difference 2.0 (no neighbours). No API key used.

## Optimisation/quality log

| Change | Measurement | Result |
| --- | --- | --- |
| Adaptive step/banking heightfield march (replacing fixed 128-step march), 1 sample | 1280×720 GPU benchmark mean, final scene | 4.50 ms GPU / 4.64 ms wall; visibly less stair-stepping than early fixed march (early scene measured 8.1 ms single-shot; not a strict A/B because scene changed) |
| Deterministic spatial AA: R2 jittered samples with per-pixel hash rotation (`execution.samples`, `--samples`) | 1280×720 GPU benchmark, samples 1 vs 4 | 4.64 ms → 18.87 ms wall (≈4.07×) for 4 samples; smoother silhouettes/shorelines; `samples=1` output hash unchanged from M0 |
| Seed format v2 with v1 compatibility | `seed-tests` | v1 seeds load at samples=1 with original canonical v1 id; v2 requires 1..16 samples; unknown fields still rejected |
| Objective AA error metric | `aa-quality-check` (96×54 CPU vs 16-sample reference) | MAE 3.10 / 2.31 / 1.34 / 0.72 per 255 and PSNR 30.85 / 33.80 / 38.11 / 42.96 dB for samples 1 / 2 / 4 / 8; deterministic, monotonic |
| Candidate generation includes `samples` | Experiment run (6 candidates) | Candidate set now mixes 1/2/4/8 samples; best by score is single-sample/no-shadow candidate-02; Pareto frontier 3 of 6 preserves higher-fidelity candidates (00, 04) |
| Bit-exact noise/shadow/Gaussian-cutoff pass | Alternating A/B, 4 runs x 30 frames, 5 seeds | -0.2% to -3.8% wall/GPU time, -0.4% to -2.3% J/frame; all hashes unchanged |
| Unrolled 6-octave world terrain noise | 30 frames, volcano/geometry/world | Reverted: ~46-48 ms and 5.7-6.1 J/frame at ~120 W (register spills/stalls); energy metric exposed the regression despite lower watts |
| Optional offline LLM authoring adapters (D31) | 17/17 CTest (including all CPU/GPU parity checks) + offline CLI smoke with fake `curl` | No runtime/render path changed; seed format/hashes unchanged; no LLM in runtime; authoring is offline tooling only |
| New gallery motifs/seeds (D32): undersea cave, archipelago, glacier, canyon | 21/21 CTest; 4 new parity checks MAE 0.0305–0.0337/255, PSNR 62.86–63.29 dB; benchmarks 26.6–35.7 ms, 3.50–4.72 J/frame | Four dedicated strict v12 gallery seeds + generator motifs; no schema/shader change; legacy hashes intact |
| Contact sheet `generate --sheet` + multi-seed preview selector (D33) | `generate --motif archipelago --seed 7 --variants 6 --sheet-columns 3 --time 3`: 968x364 PNG, 6 tiles, 688.5 ms GPU; CPU single canyon tile 223.0 ms; `hud-tests` sheet layout checks pass | Frontend-only (`src/cli/sheet.hpp`, preview gallery); no seed format/shader/runtime change; preview smoke loaded 3 explicit seeds and 15 from `seeds/` |
| v13 cached-terrain fast path (D34): `execution.terrain_cache` + binding 7 height grid + fifth shader variant | A/B alternating 3 runs: archipelago 35.95→9.99 ms / 5.126→1.182 J/frame, glacier 35.52→9.77 ms / 4.710→1.147 J/frame; cache build ~24 ms once; visual MAE 1.0–2.1/255; parity MAE 0.0306–0.0334/255; 23/23 CTest | -72% wall, -76% energy on cached v13 seeds; v1-v12 seeds/hashes unchanged; 4 MiB cache buffer, ~1 unit grid fidelity trade-off |
| Perceptual/structural metrics (D35): SSIM 8×8 + central-gradient edge_mae in `compareImages`, experiment JSON/CLI and `aa-quality-check` | `aa-quality-check`: SSIM 0.9466→0.9960 and edge_mae 2.64→0.62/255 across samples 1→8 (monotonic); experiment 8 candidates at 1280×720 total wall 2.65–2.80 s → 3.23–3.43 s | CPU-only tooling cost ~70–80 ms per 1280×720 pair; raw metrics preserved in `experiment.json`; score/frontier unchanged; no GPU/render/energy change |
| 64K Intro target `seedlab64k.exe` (D36): standalone shader/runtime, deflate-packed SPIR-V, `intro64k-size` CTest | **39,936 / 65,536 bytes** (26,683 packed SPIR-V + 13,253 runtime/PE); 960×540 window smoke + screenshot; 24/24 Windows CTest (23 Linux) | Owner chose **64K Intro** over PC Demo; no changes to main engine/seeds/hashes; 25,600 bytes budget free for future polish |
| 64K Intro polish (D37): reflective water/foam, layered clouds, tighter lava, volumetric plume, neon halo, `[noinline]` shader helpers + synthesized 8 s audio loop | **36,352 / 65,536 bytes** (20,696 packed SPIR-V + 15,656 runtime/PE/audio; raw SPIR-V 65,144); 24/24 Windows CTest; submit-to-idle 2.70 ms/frame (uncapped, temporary instrumentation); audio open ok, synth 32 ms, position advancing; 12 s smoke alive | -3,584 bytes vs D36 (-9.0%) while adding effects and audio; 29,184 bytes free; no main-engine/hash changes; second GPU not verified |

| Synthesis Loop v0.5 mutation proposer (D39): `explore::generateCandidates` offline parent mutations + base archive | CPU 64×36 3 variants: 27.219/27.949/28.454 ms, MAE 0.00346/0.00283/0.00907, Pareto candidate-00/01; GPU RTX 2060 SUPER 320×180: wall 3.233/2.550/7.711 ms, GPU 2.578/2.170/6.882 ms, MAE 0.00344/0.00270/0.00463, Pareto candidate-01; 25/25 Windows CTest | Small smoke checks; no renderer/experiment formula/seed changes; base not implicit reference; 4 execution knobs only; 25/25 Windows |

| Synthesis Loop v0.5 guided visual/mixed mutations (D40): MutationSpace + deterministic guided round 2 | CPU 64×36 visual 2×2: 27.389/26.934/25.990/28.161 ms, MAE 0.01642/0.00693/0.01512/0.01494; GPU RTX 2060 SUPER 320×180 mixed 2×2: wall 2.568/3.193/3.268/4.170 ms, GPU 1.959/2.457/2.509/3.521 ms, MAE 0.00344/0.02096/0.00573/0.00655; 25/25 Windows CTest | Small smoke checks; legacy generateCandidates/experiment unchanged; parents from feasible/local Pareto with recorded fallbacks; no world-op/geometry mutations yet |

## Known measurement limitations

- GPU memory target estimate is analytic (RGBA8 target + readback + UBO) and excludes driver overhead; process
  VRAM includes overhead and varies between runs. Neither is a full per-allocation audit.
- Energy is an NVML board-power estimate over the timed loop, including idle/desktop draw; it is not a marginal
  per-frame energy counter, ignores CPU/DRAM energy, and is unavailable on non-NVIDIA GPUs. The sampler's polling
  thread adds a small host-side overhead during the timed loop.
- The benchmark's `wall_ms` excludes image readback; use `render` wall time when end-to-end cost including readback
  is needed.
- Small sample counts (3–60 frames) can be affected by GPU clocks, desktop activity and warm-up; p95 is reported to
  expose spread. CPU 720p measurements with 3 frames are expensive (~2.3 s/frame at 4 samples); use a lower
  resolution when iterating on CPU optimizations.
- Anti-aliasing quality is recorded by `aa-quality-check` in MAE/RMSE/PSNR plus SSIM/edge_mae (D35) against a
  high-sample reference; temporal stability is still not measured.
- Cross-backend hashes differ because CPU uses scalar float operations and the GPU uses vendor math; agreement is
  measured by MAE/RMSE/PSNR rather than byte equality.
- AA quality uses metrics against a finite 16-sample CPU reference at 96×54: SSIM is a single-scale 8×8 box
  variant (not MS-SSIM), edge_mae is a central-gradient proxy, and temporal stability is not yet measured.
- Video timings include external ffmpeg encoding, pipe I/O and readback; they are not comparable to the GPU-only
  benchmark loop. `coast.mp4`/`coast.png` are generated artifacts.
- The coast scene is animated; all coast numbers above use static time `t=0` except the video run. Animated
  frames vary with time but per-frame cost is essentially constant (camera/cloud/water math does not branch on t).
- The spectral ocean is a sum-of-waves model (pure function of time), not a PDE solver. The v5/v6 shallow-water model
  is linear 2D shallow water (staggered C-grid, fixed dt, periodic/closed walls, damping) with exact mass
  conservation in that scheme and hydrostatic equilibrium; v6 adds spatially modulated wind relaxation, uniform
  electric forcing, up to 8 charged objects (gravity, drag, Lorentz E + v×B, softened Coulomb, one-step splash
  kernel) and sphere shading. It has no nonlinear advection, bottom topography,
  wet/dry shoreline or wave breaking. Shallow GPU timings include simulation steps when time advances. v7 water
  optics add Beer-Lambert absorption, Snell refraction of the seabed ray, Schlick Fresnel and depth color
  (single-ray geometric optics; no caustics, multiple scattering or total internal reflection). v8 world ops are
  phenomenological slice 1: valley/river height carve with wet river bed (no flow solver), volcano cone/crater,
  snow/glacier albedo caps, cloud coverage/opacity/darkness override, screen-space rain/hail/snow overlay and a
  uniform shallow-water rain source. v9 adds axis-aligned SDF/CSG shapes sphere-traced into the scene (13 kinds,
  sequential union/subtract/intersect, bounding-sphere acceleration, lit shading, no shape rotations or shadow
  casting onto terrain). v10 adds slice-3 op kinds: ellipsoid cave cavity through terrain, procedural forest
  canopy albedo, emissive animated lava disk and analytic eruption plume (no per-tree geometry, lava flow, ash
  particles or fire spread). See the pending physics/math track in `docs/HISTORY.md` and the central workspace roadmap.
