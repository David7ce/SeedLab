# SeedLab Architecture

This is the M0 bootstrap architecture: small, explicit modules with one working GPU path, one CPU reference path
and an optimization loop around them. The CLI is the primary interface. Optional preview is a thin frontend.

## Module map and dependency direction

```
                      +-------------------------------+
                      |           seedlab (CLI)       |
                      |  src/cli/main.cpp             |
                      +---------------+---------------+
                                      |
        +-----------------------------+-----------------------------+
        |                                                           |
+-------v---------------------+                       +-------------v--------------+
|  seedlab_gpu (static lib)   |                       |  seedlab_core (static lib) |
|  src/graphics/vk.*          |---------------------->|  src/core/*                |
|  src/graphics/gpu_renderer.*|                       |  src/seed/*                |
|  src/runtime/session.*      |                       |  src/synthesis/*           |
|  src/optimization/benchmark |                       |  src/runtime/cpu_renderer  |
|  src/optimization/experiment|                       |  src/optimization/metrics  |
+-----------------------------+                       +----------------------------+
        |  Vulkan 1.3, volk, Vulkan-Headers, SDL3               |  no Vulkan/SDL deps
        v                                                       v
  GPU backend: Vulkan compute + Slang SPIR-V             CPU reference math + unit-testable logic
```

- `seedlab_core` is pure C++23 (Threads only). It can be tested without a GPU or window.
- `seedlab_gpu` owns Vulkan and SDL3. CLI, benchmark, experiment and synthesis talk to backends through
  `runtime::Session`, `runtime::RenderOptions`, `runtime::RenderOutcome`, `runtime::RenderReport`.
- The renderer is headless-first: `graphics::Device::init(nullptr, validate)` creates a compute device with no
  surface or swapchain extensions. SDL3 is used only for the optional `preview` command (window, events, Vulkan
  surface/swapchain).
- Shaders are compiled separately from the core model: CMake invokes `slangc` on `shaders/landscape.slang`
  (`-target spirv -profile spirv_1_5 -stage compute`) into `build/shaders/landscape.main.spv`.

## Data flow of one render

```
seed JSON  ->  seed::loadSeedString  ->  Seed struct + validateSeed
                                         |
                     +-------------------+--------------------+
                     |                                        |
             CPU reference path                      GPU path
   synthesis::compileScene + shadeSamplePixel  synthesis::compileScene + makeUniforms(..., samples)
   samples x shadeLinear + one tone map        SceneUniforms (400 B CPU; 384 B legacy shader view) + buffers + landscape*.main.spv
   multi-threaded row striping                 samples x shadeLinear + one tone map per pixel
   RGBA8 Image                                 compute writes RGBA8 storage image (GENERAL layout)
                                               copy-image-to-buffer readback when requested
                     \                                        /
                      +--------------------------------------+
                                         |
                             core::Image + RenderReport
                                         |
         PNG writer / metrics / benchmark / experiment / ffmpeg video pipe / preview swapchain
```

### Shared scene compilation

`synthesis::compileScene(seed, width, height)` derives values once per frame on the CPU for both backends:

- sun direction from azimuth/elevation (azimuth measured from +Z toward +X, Y up);
- camera basis (`forward`, `right`, `up`), `tan(fov/2)` and aspect;
- terrain height bounds `[minHeight, maxHeight]` used by both the CPU and GPU march.

`makeUniforms` packs these into `SceneUniforms` (25 vectors of 4 x 32-bit words = 400 bytes in C++; legacy
shader `Globals` sees the first 24 vectors = 384 bytes because the v13 `heightCache` vector is compiled only
under `SEEDLAB_HEIGHT_CACHE`), which mirrors `Globals` in `shaders/common.slang`:

| Uniform vector | xyz / rgb | w |
| --- | --- | --- |
| `camPos` | eye position at current time | tan(fov/2) |
| `camRight` | camera right | aspect |
| `camUp` | camera up | exposure |
| `camFwd` | camera forward | simulation time (seconds) |
| `sunDir` | direction to sun | sun intensity |
| `sunColor` | sun colour | ambient |
| `skyZenith` | zenith colour | fog density |
| `skyHorizon` | horizon colour | fog height falloff |
| `terrainA` | amplitude, base frequency, lacunarity, gain | |
| `terrainB` | ridge mix, warp, water level, water enabled (0/1) | |
| `cloudsA` | clouds enabled (0/1), coverage, scale, speed | |
| `cloudsB` | clouds height, opacity, water speed, object count (v6; reserved 0 for legacy) | |
| `waterA` | water model id (0 flat, 1 spectral, 2 shallow), wave count, amplitude, wavelength min | |
| `waterB` | wavelength max, wind direction degrees, spread degrees, depth | |
| `shallowA` | shallow grid, domain size, center X, center Z | |
| `shallowB` | shallow depth, damping, boundary (0 periodic, 1 closed), reserved | |
| `misc` | width, height, max steps, shadow steps | |
| `info` | seed, octaves, AA samples, resolved ecosystem id (uints) | |
| `opticsA` | v7 optics enabled (0/1), absorption.r, absorption.g, absorption.b | |
| `opticsB` | v7 ior, Fresnel F0, reserved, reserved | |
| `worldA` | v8 op count, cloud darkness, precipitation kind (0 none/1 rain/2 hail/3 snow), intensity | |
| `worldB` | v8 precipitation rate, slant, fall speed, reserved | |
| `geomA` | v9 geometry shape count, bounds sphere center xyz | |
| `geomB` | v9 bounds sphere radius, v12 transform flag, reserved | |
| `heightCache` (v13 fast shader only) | cache origin X, origin Z, cell size | enabled (0/1) |

The `static_assert(sizeof(SceneUniforms) == 400)` in `src/synthesis/landscape.hpp` guards the layout size; field
semantics must be kept in step manually with `shaders/common.slang`. Binding 2 is a storage buffer of up to 16
`Wave` records (32 bytes each: `kx, kz, amplitude, omega, phase` + padding), filled by `GpuRenderer` from
`CompiledScene::waveTable`. Binding 3 is a storage buffer of `SimCell` records (16 bytes: `eta, u, v, pad`) for
the shallow-water state; it points to a zeroed dummy buffer for non-shallow seeds and to the current ping-pong
state buffer for shallow seeds. Binding 4 is a storage buffer of up to 8 `SimObject` records (48 bytes:
`position+radius`, `velocity+charge`, `mass+active+splash+reserved`) for v6 charged objects; it points to a zeroed
dummy buffer for non-v6 seeds and to the current object ping-pong buffer for v6. Binding 5 is a storage buffer of
up to 16 `WorldOp` records (48 bytes: three float4 parameter packs) for v8; it is used only by the
`SEEDLAB_WORLD` shader variant and is zeroed for legacy seeds. Binding 6 is a storage buffer of up to 12
`GeomShape` records (96 bytes: 6 float4; kind/combine/sides, center+radius, kind-specific params, rotation/orbit,
spin/orbit speed, orbit center/phase) for v9+; it is used only by the `SEEDLAB_GEOMETRY` shader variant. Binding 7
is a storage buffer of 1024 x 1024 floats (4 MiB) for the v13 cached terrain grid, used only by the
`SEEDLAB_HEIGHT_CACHE` fast shader variant; legacy seeds bind a 16-byte zero dummy. `compileScene` applies
deterministic camera orbit sway for time `t` on the CPU before packing, so both backends use the same eye/basis
values.

### Time, clouds and ecosystems (v3)

- **Time:** `compileScene(..., time)` stores `time`; CPU shading reads `scene.time`; the GPU reads `G.camFwd.w`.
  Time drives camera orbit sway around `camera.target`, cloud advection (wind `(1, 0.6) · speed · t`) and water
  ripple advection (`p.x += t·waterSpeed·2`, `p.z -= t·waterSpeed·1.1`). `time=0` and static settings leave
  legacy v2 pixels unchanged.
- **Clouds:** when `clouds.enabled`, `skyColor` projects the ray onto a horizontal cloud plane (`t = height /
  max(dir.y, 0.05)`), samples 5-octave value-noise fBm `cloudNoise` at `(worldXZ·scale + wind·time)`, thresholds
  by `1 - coverage`, fades near the horizon and opacity, shades with sun/ambient lit and thickness-blended shadow
  colours, and blends over the sky; sun glow/disk are attenuated by cloud coverage. The clear-sky path is kept
  verbatim when clouds are disabled. Because `skyColor` is also called by water reflection and fog, clouds appear
  in reflections; fog uses a nearly horizontal direction and does not sample the cloud plane.
- **Spectral ocean (v4):** `water.model = "spectral"` builds `CompiledScene::waveTable` on the CPU
  (`buildWaveTable`): `waves` (1..16) components from `hash1(seed + i*const + constant)` choose a log-uniform
  wavelength in `[wavelength_min, wavelength_max]`, a direction around `wind_direction_degrees` with
  `spread_degrees`, a phase, per-wave amplitude `amplitude / waves`, wave vector `k = 2π/λ` and angular frequency
  `omega = sqrt(9.81 * k * tanh(k * depth))` (finite-depth dispersion). Both backends evaluate
  `height = water.level + Σ amp·cos(kx·x + kz·z − omega·t + phase)` and analytic gradients (`waterSample` in
  Slang, `waterSurface` in C++). Rays intersect the displaced surface with a damped fixed-point iteration (5 steps,
  half-step damping) around the flat plane; shading uses the analytic normal instead of noise ripples. The model is
  a pure function of `time`, deterministic, bounded by `water.level ± amplitude`; `amplitude = 0` is the flat
  equilibrium invariant (level surface, zero gradient at every `t`). Legacy `flat` model keeps the old ripple path
  verbatim. This is not a Navier–Stokes/shallow-water solver yet (roadmap physics track).
- **Shallow water (v5):** `water.model = "shallow"` runs a deterministic 2D **linear** shallow-water solver on
  a staggered C-grid (`eta` at cell centers, `u` on x-faces, `v` on z-faces; periodic or closed walls):
  `u ← drag·u − g·dt·(η[i+1]−η[i])/dx`, `v ← drag·v − g·dt·(η[j+1]−η[j])/dx`, then
  `η ← η − depth·dt·((u[i]−u[i-1])/dx + (v[j]−v[j-1])/dx)` with `drag = 1 − damping·dt`. The step is mirrored
  between `synthesis::shallowStep` (CPU) and `shaders/shallow.slang` (`step` compute entry, compiled to
  `shallow.simulate.spv`). Initial `eta` is four deterministic hash-seeded sinusoidal modes with total bound
  `initial_amplitude`; `u = v = 0`. The grid covers `[center ± domain_size/2]`; `waterSurface` samples `eta`
  bilinearly (`shallowEtaAt` in Slang, `shallowSampleEta` in C++) and takes gradients with central differences
  (`0.75·dx` spacing); rays intersect the displaced surface with the same damped fixed-point iteration as v4.
  Time is quantized: `targetSteps = floor(time/dt + 1e-4)`. On the GPU, `GpuRenderer` keeps two host-visible
  `SimCell` state buffers (ping-pong), a small params buffer, two simulation descriptor sets and the simulation
  pipeline; it caches `(seed, simSteps, currentIndex)` and advances only the missing steps when time increases
  (or resets and replays when the seed changes or time goes backwards), all inside the same command buffer and
  timestamp range as the landscape dispatch. The CPU backend replays from step 0 on every call. Invariants
  tested: flat `initial_amplitude = 0` stays flat with zero velocity for all steps; mass `Σeta` is conserved for
  periodic and closed boundaries; energy stays finite under damping; CFL `sqrt(g·depth)·dt/dx ≤ 0.7` is validated
  in the seed. The model is linear (no advection, wet/dry, bottom topography or wave breaking yet).
- **Unified effective fields and charged objects (v6):** `fields` adds gravity, wind with sinusoidal gust
  (`gust(t) = 1 + wind_gust·sin(2πt/wind_period)`), electric `E`, magnetic `B`, object drag and water couplings.
  In the shallow solve, wind relaxation is modulated spatially by the seam-free integer mode
  `mod(x,z) = 0.5 + 0.5·sin(2π·(2(x−leftX)/domain + (z−leftZ)/domain))` and `E` contributes a uniform body force;
  forcing is applied to both the right and left staggered faces so uniform forcing has zero divergence and total
  mass stays conserved while the spatial wind mode plus gusts drive waves. `objects` (up to 8 charged spheres)
  advance before the water step with semi-implicit Euler under gravity, wind drag, Lorentz `q/m·(E + v×B)` and
  softened pairwise Coulomb forces; when a sphere reaches `level + η` it stops on the surface and injects a
  one-step zero-mean splash kernel `exp(−q) − 0.5·exp(−0.5q)` (`σ = max(1.5·radius, 1.5·dx)`) into `η`. CPU
  `synthesis::simulationStep`/`updateObjects`/`gridStep` mirror `shaders/objects.slang` (`objects.simulate.spv`)
  and `shaders/shallow.slang` (`shallow.simulate.spv`). `GpuRenderer` keeps ping-pong `SimObject` buffers and an
  `ObjectParams` UBO alongside the `SimCell` buffers (shared 4-binding simulation descriptor layout, float time
  push constant); for each step it dispatches the object pass then the shallow pass, then the landscape pass reads
  the current object buffer through binding 4. The main shader intersects object spheres and shades them (positive
  charge warm, negative cool, neutral grey, Lambert sun + terrain shadow + rim/charge term), mirrored by
  `intersectObjects`/`shadeObject` in `landscape.cpp`/`landscape.slang`. Legacy v1–v5 seeds skip the unified path
  and keep identical pixels. This is a **stylized computational model** (gravity/wind treated as effective fields
  alongside E/B), not a physical claim that gravity/wind are electromagnetism.
- **Water optics (v7):** when `version >= 7` and `water.optics.enabled`, water shading switches from the legacy
  `shadeWater` path to a separate `shadeWaterOptics` function in both `landscape.cpp` and `landscape.slang`
  (keeping the legacy body separate preserves legacy GPU codegen and bit-identical hashes). It computes the
  refracted ray via Snell's law with `ior`, marches terrain a second time from `p + 0.05·rt` along `rt` (max
  steps = `execution.max_steps`) for the seabed, shades it with `shadeTerrain`, and attenuates per channel by
  Beer-Lambert `T = exp(−absorption·(0.05 + tSeabed))`, blending `seabed·T + deep·(1−T)`; misses fall back to
  `deep`. Final surface color uses Schlick Fresnel `F = F0 + (1−F0)·(1−cosθ)^5` with `F0 = fresnel`:
  `mix(refracted, reflected, F)` plus the legacy sun specular. Works for flat/spectral/shallow water models.
  Legacy v1–v6 or `enabled=false` use `shadeWater` unchanged. Cost roughly doubles water-pixel cost because of
  the second terrain march and seabed shading (opt-in seed, benchmark recorded in BENCHMARKS.md).
- **Hydraulic erosion (v11):** the shallow grid `SimCell` grew from 16 to 32 bytes (eta, u, v, pad, height,
  sediment, pad1, pad2). `shaders/shallow.slang` and CPU `gridStep` run the same per-cell erosion/deposition block
  using flow speed and water depth (`cap = capacity*speed*max(depth+eta,0)`), with explicit conservative upwind
  sediment advection from input face velocities; capacity is multiplied by `(1 + 2*bedSlope)` where
  `bedSlope = sqrt((hE-hW)²+(hN-hS)²)/(2*dx)`, and momentum uses the effective surface gradient
  `(eta + height)` so bed changes feed back into flow (legacy seeds keep plain `eta`). Erosion/deposition relaxes
  `height`/`sediment` with `|height| <= max_delta` and conserves `height+sediment`. `objects.slang` reads the same 32-byte cell layout.
  `landscape.slang` (next variant, under `SEEDLAB_NEXT`) adds nearest-cell `erosionHeightAt` to terrain height when
  `shallowB.w > 0.5` (`makeUniforms` sets it for v11 enabled erosion); CPU mirrors it in `sceneTerrainHeight` via
  `shallowSampleHeight`. Disabled/legacy seeds keep zero fields and bit-identical hashes. Coupling is two-way
  (flow -> sediment advection + erosion -> bed surface gradient -> momentum -> rendered height); still linear
  shallow-water waves, no wet/dry, no thermal talus.
- **Animated geometry transforms (v12):** `world.geometry` shapes carry optional `rotation`/`spin` Euler degrees,
  horizontal orbit (`orbit_center`, `orbit_radius`, `orbit_speed`, `orbit_phase`); `GeomShape` is 96 B (a..f),
  bounds include orbit extents, and `geometrySdf` applies inverse rotation/orbit center in CPU and Slang under the
  `geomB.y` v12 flag. v1-v11 skip the branch and keep bit-identical hashes. No scale transforms yet.
- **World operations (v8):** `world.operations` is an ordered list of up to 16 registered ops uploaded into
  binding 5 (`WorldOp` packs: a = `{type, ...}`, b = params). `GpuRenderer` loads two landscape pipelines from
  the same source: `landscape.main.spv` compiled without `SEEDLAB_WORLD` (legacy path, source kept unchanged)
  and `landscape_world.main.spv` compiled with `-DSEEDLAB_WORLD=1`, selected when `seed.version >= 8`. In the
  world shader, `terrainHeight` adds `worldTerrainOffset` (valley/river Gaussian carve along a sinusoidal path
  `centerX + meander·sin(2πz/wavelength)`, volcano cone `height·max(0,1−r/radius)²` minus Gaussian crater) so
  marching, normals, shadows and water-optics seabed march all see the modified terrain. `applyWorldMaterials`
  blends snow `(0.88,0.91,0.95)` / glacier `(0.55,0.72,0.80)` albedo by altitude band, slope mask and blend, and
  darkens river-bed albedo by `1−0.35·wetness·exp(−d²)`. `effectiveClouds`/`makeUniforms` apply the last
  Gaussian `exp` terms in terrain offsets and river wetness are skipped when the squared scaled distance is >= 80
  (below float ulp; CPU/GPU identical). `weather.clouds` override (enables clouds; `worldA.y` carries darkness
  multiply of cloud lit/shadow terms).
  `weather.precipitation` draws a display-space overlay after tone mapping: hash2 cells (rain 18×64 px streaks
  0.55 alpha, hail 24×28 px dots 0.8 alpha radius 1.6 px, snow 26×34 px dots 0.7 alpha radius 1.25 px) sheared
  by `slant` and animated by `time·speed/cellHeight`; `intensity` selects active cell fraction
  (`hash2(cx,cy,seed+911) <= intensity`). The same op's `rate` is uploaded in `shallowParams.e.w` and CPU
  `gridStep(..., rainRate)` so each shallow step adds `rate·dt` to every `eta` cell (uniform mass source, not
  mass-conserving by design; recorded in tests). Legacy v1–v7 `operations` is empty ⇒ offset 0, materials/overlay
  skipped; CPU `sceneTerrainHeight` returns the base height directly when ops are empty.
- **Geometry SDF/CSG (v9):** `world.geometry` (≤12 shapes) packs into binding 6; `landscape.slang` is compiled a
  third time as `landscape_geo.main.spv` with `-DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1`, selected for seed version
  ≥ 9. Local SDFs: sphere; ellipsoid (k0/k1 formula); box (exact); n-gonal prism/frustum/pyramid/polygon plate via
  folded-angle regular-polygon 2D SDF evaluated at radius interpolated by height, scaled by `cos(slope)` and
  intersected with `|y|-height/2`; torus; capsule along Y; hyperboloid one-sheet
  `r(y)=sqrt(a²+(top²-a²)(y/halfH)²)` with conservative 0.7 side scaling; tetra/dodeca/icosa as max of unit
  halfspaces (`tetra d=1/3`, `dodeca d=0.982246946`, `icosa d=0.794654472`, normals embedded); octahedron
  `(|x|+|y|+|z|-1)/sqrt(3)` scaled by circumradius. Shapes combine sequentially (`union=min`, `subtract=max(acc,-d)`,
  `intersect=max(acc,d)`, first must be union). `makeUniforms`/`geometryBounds` build a bounding sphere around all
  shape bounds (`geomA/geomB`); per pixel `intersectGeometry` intersects the ray with that sphere, sphere-traces the
  combined SDF (80 steps, step `0.75·d`, hit `d<0.002`), computes normals by central differences (`eps=0.01`) and
  shades with albedo `(0.82,0.79,0.73)`, Lambert sun + terrain shadow, rim `0.28`, fog. Geometry competes by depth
  with objects, water and terrain in `shadeLinear`; CPU mirrors all SDFs/constants in `landscape.cpp`.
- **World ops slice 3 (v10):** `landscape_next.main.spv` (compiled with `-DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1
  -DSEEDLAB_NEXT=1`, selected for seed version ≥ 10) adds under `SEEDLAB_NEXT`:
  - `terrain.cave`: ellipsoid cavities `(p−c)/radii` stored as op kinds 7 in the same 16×48 B `WorldOp` buffer.
    `resolveCaveHit` is called after the heightfield march: if the terrain hit lies inside a cavity, the ray
    computes the ellipsoid exit root (max exit across containing cavities), checks whether the exit is still
    underground (`q.y <= terrainHeight`): if yes it becomes a cave-wall hit with inward normal
    `−normalize((p−c)/radii²)` shaded by `shadeCaveWall`; otherwise it resumes the terrain march from `q+0.02·rd`
    (up to 4 iterations). Cave wall shading uses dark albedo `(0.20,0.18,0.16)`, ambient × 0.55, sun × 0.25 and
    blue rim.
  - `flora.forest`: `applyNextMaterials` blends a two-octave valueNoise crown pattern (`scale`, `density`,
    `blend`, edge-noise-warped radial radius `0.86+0.26·edgeNoise`, altitude band fade) toward dark/light
    canopy greens multiplied by slope shade `clamp(0.55+0.45·n.y,0.45,1)`.
  - `material.lava`: noise-warped disk edge (`outer=radius·(0.82+0.30·edgeNoise)`), dark basalt heat halo
    (`outer·0.95..outer·1.85`, blend 0.55) that melts surrounding snow/glacier tint, dark crust albedo, animated
    valueNoise veins (`time*0.07/0.05`), emissive
    `hot·(mask·intensity·smoothstep(0.32,0.72,n)·2.4)` added to terrain radiance.
  - `weather.eruption`: analytic vertical cylinder (`maxRadius=1.25·radius`, `baseY..baseY+height`) intersected
    with the ray; sample point at the mid-depth of the depth-tested interval (clamped by nearest scene distance);
    plume widens as `radius·(0.30+0.85·hFrac)`, density is two-octave valueNoise + radial falloff, with hot
    orange base glow and high-frequency ember sparks; smoke is fogged and alpha-blended after surface shading.
  Non-NEXT shader variants have these blocks preprocessed out and keep identical source/codegen/hashes.
- **Cached terrain fast path (v13):** `execution.terrain_cache = true` (only v13) selects
  `landscape_fast.main.spv` (`-DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1 -DSEEDLAB_NEXT=1 -DSEEDLAB_HEIGHT_CACHE=1`)
  and binding 7. `synthesis::buildHeightCache(seed)` builds a 1024x1024 grid (rows across up to 16 worker
  threads, ~24 ms once per seed) of static `terrainHeight(terrain, seed, x, z) + worldTerrainOffset(x, z)` (no
  erosion delta) centered on the camera/target midpoint with `half = max(512, horizontal camera-target
  distance + 256)` and `cellSize = 2*half / 1023` (~1.0 world unit for current seeds). `GpuRenderer` uploads it
  into a lazily created 4 MiB host-visible/coherent storage buffer when `canonicalJson(seed)` changes and fills
  `heightCache` uniforms; `compileScene(..., heightCache)` shares the same `std::shared_ptr<const HeightCache>`
  with the CPU reference (built on demand for `renderCpu` and other callers). `sampleHeightCache`/shader
  `terrainHeight` do bilinear interpolation of 4 floats when in bounds (`0 <= f < 1023`), fall back to analytic
  fBm + world ops outside the grid, and then add the erosion delta if enabled. v13 with `terrain_cache=false`
  and all v1-v12 seeds stay on the analytic `next`/legacy pipelines; legacy `Globals` stays 384 bytes.
- **Ecosystems:** `ecosystem.type` selects a palette (auto = `pcgHash(seed ^ 0x9e3779b9) % 4`) that changes
  grass/rock/snow/shore colours, snow-line factor, deep-water colour and reflection tint. The resolved id is sent
  in `Globals.info.w`; `synthesis::ecosystemPalette` and Slang `ecosystemPalette` mirror the table case by case.

## Procedural landscape model

Operations implemented identically in `src/synthesis/landscape.cpp` and `shaders/landscape.slang`:

1. **Deterministic hash/noise** — PCG hash (`pcgHash`) and lattice `hash2`; value noise with quintic interpolation.
   `hash2` uses wrapping 32-bit unsigned arithmetic so negative lattice coordinates behave the same in C++ and
   SPIR-V/Slang.
2. **Domain warp + fBm** — two warp noise lookups displace the base coordinates (when `warp > 0`); octaves of value
   noise blended with a ridged variant (`1 - |2n - 1|`) by `ridge_mix`, scaled by `gain`/`lacunarity`, normalized
   by the amplitude sum, then mapped to height `(fbm - 0.35) * amplitude`. Guaranteed raw range [0,1], so terrain
   height lies within `[-0.35·amp, 0.65·amp]`.
3. **Terrain normal** — central differences with epsilon 0.2.
4. **Ray intersection** — per-pixel camera ray through a pinhole camera. Rays intersect the slab between
   `minHeight` and `maxHeight`, then adaptively march: high above the terrain the ray takes larger steps and banks
   unused iterations; near the surface the remaining budget shrinks the step. A sign change is refined with 8
   bisection steps. Max iterations = `execution.max_steps` (default 256). Rays that leave the slab or exceed 900
   units miss.
5. **Water plane** — optional flat plane at `water.level`; when a ray descends through it before the terrain hit,
   the water is shaded with rippled normal from value noise, Fresnel blend of deep-water colour and a tinted sky
   reflection, and a sun specular term. No simulation or refraction.
6. **Shadows / sun visibility** — up to `execution.shadow_steps` samples toward the sun over 160 units; soft
   penumbra from normalized clearance. Zero steps disables shadow marching.
7. **Terrain material and lighting** — slope/height/noise blended grass (low), rock (steep) and snow (above
   `0.36·amplitude`), shoreline sand when water is enabled; Lambert direct sun + sky-tinted ambient.
8. **Sky and fog** — gradient from horizon to zenith colour with `pow(up, 0.35)`, sun glow + disk from angular
   dot product, below-horizon darkening. Fog blends toward sky colour along the ray using exponential optical
   depth scaled by height `max(y, 0)`: `1 - exp(-density · dist · exp(-falloff · height))`.
9. **Anti-aliasing** — deterministic spatial AA: for `execution.samples` in 1..16, ray directions are jittered
   with the R2 low-discrepancy sequence plus a per-pixel Cranley–Patterson rotation from `hash1(pixel*2+1/2)`
   (`sampleOffset` in C++ and Slang). Linear radiance is accumulated and averaged before exposure/ACES/gamma is
   applied once. With `samples = 1` the offset is the pixel centre, matching the pre-AA result exactly.
10. **Display transform** — exposure multiply, per-channel ACES fit, gamma 1/2.2, clamped, converted to bytes
    (CPU: `floor(v·255 + 0.5)`; GPU: UNORM storage write).

The project intentionally uses a single full-screen ray-marched heightfield with no geometry pipeline, no textures
and no external assets. This gives a small, inspectable, deterministic testbed for seeds, benchmarks and
experiments. Spatial AA smooths edges and shorelines but costs nearly linearly in sample count (~4× at 4 samples).
Within one sample the march can still miss thin crests at grazing angles; temporal accumulation (TAA) is future
work. AA quality is measured by `aa-quality-check` (96×54 CPU, 1/2/4/8 samples vs 16-sample reference): MAE
3.10/2.31/1.34/0.72 /255, PSNR 30.85/33.80/38.11/42.96 dB, SSIM 0.9466/0.9682/0.9884/0.9960 and edge_mae
2.64/1.88/1.12/0.62 /255 (D35).

## Runtime and backends

`runtime::Session(Backend, shaderDir, validate)` creates either:

- **CPU:** just calls `renderCpu` per render. `RenderOptions` derives resolution (`--width/--height` or seed
  resolution × scale) and AA sample count (`--samples` or `execution.samples`, clamped 1..16).
  `renderCpu` compiles the scene, then renders rows with one or more worker threads (`std::thread` workers pull
  rows from an atomic counter; thread count defaults to hardware concurrency, clamped 1..64). Each pixel calls
  `shadeSamplePixel` (samples × `shadeLinear`, one tone map); results are independent of thread count. Time is
  steady-clock wall time around the whole render.
- **GPU:** creates one headless `graphics::Device` and one `graphics::GpuRenderer` at session construction.
  `GpuRenderer` owns a main descriptor set layout (binding 0 uniform buffer, binding 1 storage image, binding 2 wave
  storage buffer, binding 3 shallow state storage buffer, binding 4 object storage buffer, binding 5 world-op
  storage buffer, binding 6 geometry storage buffer, binding 7 v13 height-cache storage buffer), compute pipelines
  (`landscape.main.spv` legacy, `landscape_world.main.spv` v8, `landscape_geo.main.spv` v9,
  `landscape_next.main.spv` v10+, `landscape_fast.main.spv` v13 cache-true),
  simulation descriptor set layout/pipelines (`shallow`, `objects`) with a float time push constant, command
  pool/buffer, fence, query pool (2 timestamps when supported), 400-byte CPU `SceneUniforms` uploaded into a
  512-byte host-visible UBO (legacy shader block 384 B), lazily created 4 MiB height-cache buffer, RGBA8 storage
  target (`STORAGE | TRANSFER_SRC`) and host-visible readback buffer. Each `render` uploads uniforms/world
  ops/geometry,
  advances any missing simulation steps (object + shallow dispatches with barriers), records the main dispatch
  (`ceil(w/8) × ceil(h/8) × 1`), writes timestamps before/after with `ALL_COMMANDS` stage, optionally copies the
  target to the readback buffer after a full barrier, submits and waits on its fence, and reads the timestamps if
  the queue/device supports timestamps (`timestampPeriod`, `timestampValidBits`). Targets are recreated only when
  the resolution changes.

`RenderReport` is the backend-independent measurement record: backend, width/height, resolved AA sample count,
wall ms, GPU ms + validity, host framebuffer bytes, GPU allocated bytes estimate, process VRAM used via
`VK_EXT_memory_budget` (if present), device name, API version, driver info. Energy is not exposed and is recorded
as unmeasured.

`Session::render(seed, options, readback=false)` skips the GPU copy-to-host for timing loops; `benchmark` and
`experiment` do final readback renders outside timed samples to hash the result and verify determinism.

## Vulkan device details

- Instance API version 1.3; device requested with `synchronization2` and
  `shaderStorageImageWriteWithoutFormat` (the latter is required; init fails with a clear message if absent).
- Prefers discrete GPUs; select a queue family with compute (and graphics+compute+present for windowed preview).
- `volk` loads Vulkan dynamically, so build only needs headers and a loader at runtime.
- Shaders are SPIR-V 1.5 compute: legacy main `main` from `shaderDir/landscape.main.spv`, world main `main` from
  `shaderDir/landscape_world.main.spv` (compiled with `-DSEEDLAB_WORLD=1`), geometry main `main` from
  `shaderDir/landscape_geo.main.spv` (compiled with `-DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1`), next/slice-3 main
  `main` from `shaderDir/landscape_next.main.spv` (additionally `-DSEEDLAB_NEXT=1`), fast cached-terrain main
  `main` from `shaderDir/landscape_fast.main.spv` (additionally `-DSEEDLAB_HEIGHT_CACHE=1`), shallow `simulate`
  from `shaderDir/shallow.simulate.spv`, objects `simulate` from `shaderDir/objects.simulate.spv`.
- Device memory budget extension is enabled when available (reported VRAM is this process's device-local heap
  usage, not total board memory).
- Optional `--validate` enables `VK_LAYER_KHRONOS_validation` plus synchronization validation. The validation layer
  is downloaded by `scripts/bootstrap.ps1 -Validation` into `<tool cache>/VulkanSDK/Bin` (default
`%LOCALAPPDATA%\SeedLab\cache`, override with `SEEDLAB_CACHE_DIR`).

## Seed representation and validation

- `src/core/json.*` is a small JSON DOM/parser/writer (object keys in `std::map`, strict syntax, duplicate key
  rejection, `\u` escapes, nesting limit).
- `src/seed/seed.*` holds the versioned structs. Current format version is 13; legacy v2–v12 seeds load with
  static defaults for newer sections (v3 clouds/animation/ecosystem, v4 flat/spectral water, v5 shallow block,
  v6 zero/default fields and empty objects, v7 optics disabled, v8 `world.operations` empty, v9 `world.geometry`
  empty, v10 slice-3 ops empty, v11 `water.erosion` disabled/default, v12 transform fields zero, v13
  `execution.terrain_cache = false`); canonicalize without newer sections; v1 loads as `execution.samples = 1`
  without samples/v3..v13 sections. Older-version seeds containing newer sections/fields are rejected. The loader
  requires every v3 field except `description`, v6 `fields`/`objects`, v7 `water.optics`, v8
  `world.operations`, v9 `world.geometry`, v11 `water.erosion`, and v13 `execution.terrain_cache`; v10 op names
  are only accepted in version ≥ 10 and v12 transforms in ≥ 12. Unknown fields,
  wrong types, non-integers for integer fields, and out-of-range values produce explicit error strings with
  field paths. Ranges and the full schema are in [`SEED_FORMAT.md`](SEED_FORMAT.md).
- `canonicalJson` emits fixed field order and shortest round-trip floats; `seedId = sha256(canonicalJson)`.
  `prettyJson` is for humans and preserving best candidates. `seed::Seed` carries an `execution` section (backend,
  max steps, shadow steps, samples for v2+, render scale), v3 `animation`/`clouds`/`ecosystem`, v4 water
  `model`/`spectral`, v5 `shallow` (when model is shallow), v6 `fields`/`objects`, v7 `water.optics`, v8
  `world.operations`, and v9 `world.geometry`, all part of the seed id when present for that version.

## Optimization layer

- `optimization::compareImages(reference, candidate)` computes normalized mean absolute error over RGB samples
  (alpha excluded), RMSE, PSNR (infinite when identical), byte-identical flag and candidate image SHA-256, plus
  D35 perceptual/structural metrics: mean SSIM over RGB channels (8x8 windows, stride 4, C1=0.0001, C2=0.0009)
  and `edgeMeanAbsError` (mean absolute central-gradient magnitude difference per RGB channel). Metrics are CPU
  only (~70-80 ms per 1280x720 pair).
- `optimization::runBenchmark` warms up, collects wall/GPU samples, fits mean/median/p95/min/max, reads back two
  images for hash/determinism, and estimates throughput and memory.
- `synthesis::generateCandidates(base, count, experimentSeed)` uses PCG32 deterministic sampling over a small grid
  of cost/quality controls and deduplicates candidates.
- `optimization::runExperiment` renders a baseline, measures each candidate, compares images to the baseline,
  computes the documented score, marks the Pareto frontier on (wall time, mean absolute error), preserves every
  candidate seed/image and writes `experiment.json`, `best.seed.json`, `best.png` into the output directory.
- No LLM or external service is involved anywhere at runtime.

## Offline authoring layer (optional, D28/D31)

- `synthesis::generateSeed(motif, seed, variant)` (CLI `generate --motif`) deterministically explores PCG32
  parameters of procedural motifs into strict v13 seeds (with `execution.terrain_cache = true`): `volcanic-coast`,
  `rings-storm`, `undersea-cave`, `archipelago`, `glacier`, `canyon`. Dedicated gallery samples live in
  `seeds/undersea_cave.seed.json`, `seeds/archipelago.seed.json`, `seeds/glacier.seed.json` and
  `seeds/canyon.seed.json` (curated v12 strict seeds) plus `seeds/archipelago_cached.seed.json` and
  `seeds/glacier_cached.seed.json` (v13 cache-true fast path).
- `synthesis::authorSeed(request, transport)` (CLI `generate --prompt`) is the optional LLM authoring layer:
  allowlisted providers DeepSeek V4.1 Flash 1214 (`deepseek`) and Claude Sonnet 5.5 (`claude`), strict JSON seed
  extraction from model text, deterministic wrapper cleanup, `seed::loadSeedString` validation and an explicit
  repair loop (assistant reply + validation errors re-sent, default 3 attempts, 1..16). The transport is injected
  for tests; the CLI transport runs an optional external `curl` with the API key read from the environment and
  passed via a temporary config file (never argv/logs), removed on exit. Execution (`render`, `benchmark`, `video`,
  `preview`) never links or calls the authoring path.
- LLM-authored seeds are ordinary strict v13 seeds; a deterministic `<name>.provenance.json` sidecar
  (`seedlab.provenance` v1: prompt, provider, model, api_model, seed, variant, attempts, repaired, seed_id) is
  written next to them and is not part of the seed id.
- `generate --sheet FILE.png` renders the generated variants through `runtime::Session` into 320x180 tiles (seed's
  AA samples, `--time` default 3 s, `--backend gpu|cpu`, `--shaders`, `--validate`) and composes them with
  header-only `cli::composeContactSheet` (`src/cli/sheet.hpp`): `--sheet-columns` 1..16 (default 3), 4 px dark gaps,
  bottom 20 px label bar drawn with the HUD font (`<motif|provider> <seed> v<variant> | <seedid8>`, truncated with
  `...`). `--sheet` without `--output` writes seeds to `generated/`; sheet-only options require `--sheet`.

## Synthesis Loop v0 (D38, `seedlab synthesize`)

- `src/synthesis/synthesize.{hpp,cpp}` (compiled into `seedlab_gpu` because it uses `runtime::Session`; no
  Vulkan/SDL dependency added to `seedlab_core`) provides `GoalSpec` (version 1: prompt, optional provider/motif,
  seed, variants 1..8, rounds 1..2, max attempts, constraints, objectives, optional reference seed, sheet columns),
  `runSynthesis(session, goal, options, transport)` and `synthesisJson(result)`.
- Proposers: offline deterministic `generateSeed` (`proposer=procedural`), deterministic mutations
  (`proposer=mutations`, strict v13 `--base-seed` archived as `base.seed.json`, mutation strings/parents in
  provenance/JSON) via `explore::generateMutationCandidates` — `execution` (legacy four knobs), `visual` (single
  bounded terrain/sun/atmosphere knob, plus clouds/water amplitude when applicable) or `mixed`; `--rounds 2` picks
  parents deterministically from previous-round feasible/local-Pareto candidates (recorded `parent_seeds`) and
  creates derived mutations. Phase 2c (D41, `src/synthesis/breed.{hpp,cpp}`) adds the `world` space and
  `proposer=crossover` (two v13 parents, single round, parents archived and shown on the sheet). D42 `difference.{hpp,cpp}` gates their children with a CPU probe. D43 adds
  `proposer=ai` (approved `--provider`, offline `authorSeed` + injected `HttpTransport`, extra system-prompt
  catalog of registered operators only; provenance `proposer: ai`; `--min-difference` compares earlier accepted
  children and rejects too-similar proposals without extra calls). Or the existing `authorSeed` adapter through an injected `HttpTransport` (CLI uses
  `curlTransport`; tests use fake transports). The base seed is not an automatic reference. No LLM call happens in
  render/benchmark/experiment/video/preview/runtime. Every candidate passes strict v13 `validateSeed` before entering
  the renderer; resolution is locked across the run so image metrics compare equal-sized images.
- Measurement reuses the experiment-style protocol (warmup, timed renders with readback off, two readback renders
  for image/hash/determinism) and `optimization::compareImages` when a `--reference-seed` (strict v13) is rendered and
  archived. Without a reference, candidate metrics are `null`; no semantic quality score is invented.
- Constraints `max_wall_ms`/`max_gpu_ms` produce per-candidate checks (`pass`/`fail`/`unavailable`); feasibility is
  `feasible`/`infeasible`/`unverified`. Objectives (`wall_ms`, `gpu_ms`, `mae`, `ssim`, `edge_mae`) define Pareto
  dominance over feasible rendered candidates with complete values; there is no scalar score or automatic winner.
- `--rounds 2` (requires a provider) appends a structured summary of previous results to the next prompt and records
  the prompt/feedback flag in `rounds`; provenance files record authorship for every validated candidate. The archive
  contains `candidate_XX.seed.json/.png/.provenance.json`, optional `reference.seed.json/.png`, `sheet.png` contact
  sheet and `synthesis.json` (`seedlab.synthesis` v1). It never writes `seeds/`.
- The existing `experiment` runner and its `wall_ms_mean * (1 + 8 * mean_abs_error)` score are unchanged; see
  `docs/SYNTHESIS_ENGINE.md` for CLI options, archive schema details, tests and v0 limits.

## Tests

| CTest name | Source | What it covers |
| --- | --- | --- |
| `core-tests` | `tests/core_tests.cpp` | SHA-256 vectors, PCG RNG determinism/ranges, JSON parsing/serialization/errors, PNG writer header |
| `seed-tests` | `tests/seed_tests.cpp` | sample seed load, canonical/pretty round-trip and id stability, parameter mutation changes id, v1 legacy load/single-sample/canonical compatibility, v2 legacy without v3 fields, v3 coast seed round-trip/ranges (clouds, animation, ecosystem), v4 swell seed round-trip/ranges (spectral water), v5 shallow seed legacy id stability, v6 currents seed round-trip/ranges (fields/objects validation), v7 optics seed round-trip/ranges (optics validation, v6 rejects optics), v8 world seed round-trip/ranges (op fields/ranges, kind validation, v7 rejects world), v9 geometry seed round-trip/ranges (shape fields/ranges, combine/kind validation, v8 rejects geometry), v10 volcano seed round-trip/ranges (cave/forest/lava/eruption validation, v9 rejects v10 ops), invalid seeds rejected with field errors |
| `synthesis-tests` | `tests/synthesis_tests.cpp` | noise range/determinism, terrain height bounds/determinism, normal unit length, scene compilation basis/sun, uniform packing (incl. optics/world/geometry fields), CPU render determinism across runs and thread counts, spatial-AA sample override determinism/difference, coast dynamics (clouds/time/auto ecosystem), spectral water invariants (bounded height, deterministic, time evolution, amplitude 0 => flat equilibrium, wave table/uniform fields), shallow-water invariants (initial bound/zero velocity, flat equilibrium over 60 steps, mass conservation periodic/closed, bounded finite energy, closed outside-domain flat, v5 equivalence to water-only solver), v6 unified-field invariants (gravity fall/impact/splash one-step stop, zero-gravity rest, Lorentz charged vs neutral, wind waves with mass conservation, flat still equilibrium), v7 optics invariants (disabled equals v6 bit-identically; enabled changes image; absorption/IOR/Fresnel affect result; deterministic), v8 world invariants (valley/river carve, volcano cone/crater, far terrain unchanged, material/cloud/overlay effects, rain shallow mass source, determinism), v9 geometry invariants (all 13 shape kinds render differently from bare + deterministic, CSG subtract changes box render, bounds/uniforms), v10 slice-3 invariants (cave removes terrain at location, forest/lava/eruption each change image, deterministic), v13 height cache invariants (1024 grid size/domain/bilinear node equality/outside bounds/uniform fields/legacy null cache), CPU render time evolution, resolution/sample rules, backend parsing |
| `optimization-tests` | `tests/optimization_tests.cpp` | identical/changed image metrics and hashes, SSIM/edge_mae determinism and ordering (identical/tint/shifted edge), dimension mismatch error, Pareto dominance, deterministic unique candidate generation and validation, legacy execution mutation compatibility and visual/mixed mutation spaces (valid v13 seeds, unique mutation strings, deterministic) |
| `backend-cpu-gpu-match` | `tests/backend_check.cpp` | lake v2 seed at 128×72: renders with both backends, compares MAE/RMSE/PSNR, checks GPU determinism; returns 77 (skip) if no Vulkan GPU |
| `backend-cpu-gpu-coast` | `tests/backend_check.cpp` | same check on the coast v3 seed (clouds, flat water, auto ecosystem) |
| `backend-cpu-gpu-swell` | `tests/backend_check.cpp` | same check on the swell v4 seed (spectral ocean waves + clouds + auto ecosystem) |
| `backend-cpu-gpu-shallow` | `tests/backend_check.cpp` | same check on shallow v5 at t = 1 s (30 fixed steps CPU vs GPU state/step parity; MAE ~0.029/255, PSNR ~63.5 dB) |
| `backend-cpu-gpu-currents` | `tests/backend_check.cpp` | same check on currents v6 at t = 3 s (90 steps: shallow + fields + charged objects/splash/shading; MAE ~0.030/255, PSNR ~63.3 dB) |
| `backend-cpu-gpu-optics` | `tests/backend_check.cpp` | same check on optics v7 at t = 3 s (90 steps with water optics: refraction, seabed Beer-Lambert, Fresnel; MAE ~0.032/255, PSNR ~63.1 dB) |
| `backend-cpu-gpu-world` | `tests/backend_check.cpp` | same check on world v8 at t = 3 s (90 steps: terrain/hydrology ops, snow/glacier materials, dark clouds, rain overlay + source, optics; MAE ~0.032/255, PSNR ~63.0 dB) |
| `backend-cpu-gpu-geometry` | `tests/backend_check.cpp` | same check on geometry v9 at t = 3 s (90 steps: earth ops, optics, 10 SDF/CSG shapes including subtraction; MAE ~0.032/255, PSNR ~63.0 dB) |
| `backend-cpu-gpu-volcano` | `tests/backend_check.cpp` | same check on volcano v10 at t = 3 s (90 steps: cave, forest canopy, lava, eruption plume + world/optics; MAE ~0.032/255, PSNR ~63.1 dB) |
| `backend-cpu-gpu-canyon` | `tests/backend_check.cpp` | same check on canyon v12 at t = 3 s (sunset canyon, tributary, rim forest; MAE ~0.034/255, PSNR ~62.9 dB) |
| `backend-cpu-gpu-archipelago-cached` | `tests/backend_check.cpp` | same check on archipelago_cached v13 at t = 3 s (cached terrain fast path, no geometry; MAE 0.0334/255, PSNR 62.89 dB) |
| `backend-cpu-gpu-glacier-cached` | `tests/backend_check.cpp` | same check on glacier_cached v13 at t = 3 s (cached terrain + geometry icebergs; MAE 0.0306/255, PSNR 63.27 dB) |
| `aa-quality-check` | `tests/aa_check.cpp` | CPU 96×54 renders at 1/2/4/8 samples vs a 16-sample reference: checks determinism, monotonic MAE/SSIM/edge_mae, prints RMSE/PSNR/SSIM/edge_mae |
| `hud-tests` | `tests/hud_test.cpp` | built-in HUD bitmap font layout, non-empty text pixels, RGBA/BGRA channel order, clipping; contact-sheet grid layout, gaps, tile copy, label bars, column clamping, empty input and label truncation |
| `synthesis-engine-tests` | `tests/synthesis_engine_tests.cpp` | Synthesis Loop v0 validation/limits/provider/objective/proposer/mutation-space checks; offline procedural archive + deterministic re-run; reference fidelity and deterministic Pareto dominance; wall constraint fail; GPU constraint unavailable -> unverified; fake DeepSeek transport two-round feedback/repair/proposal failure; D39 execution mutation proposer (base archive/validation, deterministic mutation strings/seed ids/images, base not implicit reference); D40 guided visual round 2 (parent selection from feasible/local-Pareto frontier, recorded parents/provenance, deterministic re-run, infeasible fallback); D41 crossover archive/provenance/re-run, world-space round 2 and option validation; D42/D43 AI operator proposer validation, registered-operator prompt catalog, repair/provenance/JSON and min-difference gating on CPU low-res session (no Vulkan device/network) |
| `intro64k-size` (Windows/MSVC only) | `intro64k/check_size.cmake` | `seedlab64k.exe` exists and is ≤ 65,536 bytes; Linux CI omits the Windows-only target/test |

### 64K Intro standalone target (D36/D37)

- **64K Intro (`intro64k/`, Windows x64 MSVC only):** `seedlab64k.exe` is a standalone <=65,536-byte build
  separate from the main engine. `intro64k/main.cpp` provides a CRT-free Win32 window (960x540, Esc closes),
  dynamic `vulkan-1.dll` loading, a lazy Vulkan 1.1 instance/device/swapchain, UBO `float4(time, w, h, 0)`, one
  compute dispatch to an RGBA8 storage image, `vkCmdBlitImage` to the swapchain, and optional dynamic `winmm.dll`
  audio: an 8 s stereo 44.1 kHz 16-bit procedural loop (120 BPM Am-F-C-G pad/bass/arp/drums/echo) synthesized at
  startup into ~1.4 MiB BSS and re-queued from `pumpAudio()` in two 4 s buffers; audio failure is non-fatal.
  `shaders/intro64k.slang` is a compact standalone compute shader (no `common.slang` import) rendering a fixed
  animated volcanic coast: 5-octave fBm island with 110-step adaptive march + 6-step refine, 12-step terrain
  shadows, three-scale wave normals, terrain-reflected water with Fresnel/foam/sun sparkle, warped layered fBm3
  clouds and atmospheric sky, dark volcanic cone with crater lava/slope veins, a 16-sample volumetric eruption
  plume with embers/lava underglow, three orbiting torus SDF neon rings with additive halo, fog, ACES, vignette
  and 1/255 dither. Heavy helpers are marked `[noinline]` so Slang `-O2` emits 65,144 bytes raw SPIR-V instead of
  ~142 KB. That SPIR-V is raw-deflate compressed to 20,696 bytes in committed `intro64k/shader_data.inc`
  (regenerate with `scripts/pack-intro64k.py`) and decoded at startup by a tiny inflate decoder;
  `intro64k/check_size.cmake` / CTest `intro64k-size` enforces the size budget. `scripts/package.ps1` copies it
  and a `SeedLab-64K.cmd` launcher into the portable release.

### Video and live preview frontends

- **Video (`seedlab video`):** resolves output resolution (rounded down to even for H.264 yuv420p), defaults
  duration/fps from `animation.duration_seconds`/`fps` (CLI overrides available), starts a `Session`, renders
  each frame at `t = start + frame/fps` with readback, writes raw RGBA frames to `ffmpeg`'s stdin pipe
  (`libx264 -preset veryfast -crf 18 -pix_fmt yuv420p -movflags +faststart`, no audio), waits for close, and
  reports elapsed/average frame time. Requires an external `ffmpeg` (`--ffmpeg PATH` overrides).
- **Preview (`seedlab preview`, alias `play`):** accepts one or more seed files and/or directories of
  `*.seed.json` (directory entries sorted by filename), loads them into a gallery, opens an SDL3 Vulkan
  window/swapchain, creates `Device` + `GpuRenderer`, and renders the selected seed. For seeds with clouds/camera
  sway/water speed/shallow-or-spectral water it advances `previewTime` from the SDL performance counter (clamped dt,
  looped by `animation.duration_seconds`) and re-renders each frame; Space toggles pause, R resets the loaded
  current seed/time, S saves `preview.png`, arrows change sun, +/- exposure, `[`/`]` playback speed (0.25×–4×),
  PageUp/PageDown or B/N cycles the gallery (wrapping, resetting time to 0 and unpausing), `F` fullscreen, H/Tab
  shows/hides the HUD (`--no-hud` starts hidden; `--fullscreen` and `--no-vsync` are preview options), Esc quits.
  Static v2 seeds render only on edits/resize, and erosion support (E) follows the selected seed's version/model.
  The HUD (`src/cli/hud.hpp`) is a header-only 3×5 bitmap font (2× scale) drawn into a host-visible bar (full window
  width × 20 px, English text): left-aligned status (gallery index/total, seed name, time, FPS, speed, play/pause)
  and right-aligned key hints; if they would overlap on a narrow window the right hints clip from the left. The bar
  is copied to the top of the swapchain image with `vkCmdCopyBufferToImage` after the blit; no extra font/GUI
  dependency, no last-key echo. The F1/? overlay includes gallery switching and v12 wording. Preview is never part
  of benchmark timings.

## Deliberately absent

No scene graph, meshes, texture assets, animation timeline, audio, UI framework, editor, networking, background
services, CUDA path, or autonomous AI loop. These are not needed to establish a reliable execution/measurement
environment and will be added only with a concrete working use case and a decision record.
