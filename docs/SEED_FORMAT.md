# Seed Format v5 (`seedlab.seed`)

A seed describes a computational process, not the resulting image. Version 5 is a strict, human-inspectable JSON
document for the `landscape` domain. Relative to v4 it adds `water.model = "shallow"` and the `water.shallow` block
for the deterministic 2D linear shallow-water solver (staggered C-grid, fixed dt, periodic/closed walls).

Version 4 added the `water.model` selector and `water.spectral` block for the deterministic spectral ocean (sum of
directional waves with finite-depth dispersion).

Version 3 added:

- `animation`: duration, fps, deterministic camera orbit sway and water advection speed;
- `clouds`: optional procedural cloud layer (coverage, scale, speed, height, opacity);
- `ecosystem`: palette preset or `"auto"` (deterministically chosen from the seed number).

Versions 1, 2 and 3 remain loadable (see [Versioning policy](#versioning-policy)). The representation is
versioned and may later gain compact binary forms or operation graphs; JSON is the current development encoding.

## Example v3 seed (coast)

The checked-in coastal seed is [`seeds/coast.seed.json`](../seeds/coast.seed.json):

```json
{
  "format": "seedlab.seed",
  "version": 3,
  "id": "coast-range",
  "description": "Coastal mountain range over an ocean with sun, animated clouds and a deterministic auto ecosystem.",
  "domain": "landscape",
  "seed": 20,
  "resolution": { "width": 1280, "height": 720 },
  "camera": {
    "position": [60, 20, 100],
    "target": [60, 14, -60],
    "fov_degrees": 60
  },
  "sun": {
    "azimuth_degrees": 200,
    "elevation_degrees": 18,
    "intensity": 1.25,
    "color": [1.0, 0.76, 0.48]
  },
  "terrain": {
    "octaves": 6,
    "amplitude": 55,
    "base_frequency": 0.012,
    "lacunarity": 2.03,
    "gain": 0.5,
    "ridge_mix": 0.75,
    "warp": 0.4
  },
  "atmosphere": {
    "fog_density": 0.003,
    "fog_height_falloff": 0.04,
    "ambient": 0.22,
    "exposure": 1.05,
    "sky_zenith": [0.03, 0.12, 0.48],
    "sky_horizon": [0.50, 0.62, 0.76]
  },
  "water": { "enabled": true, "level": 15.5 },
  "animation": {
    "duration_seconds": 8,
    "fps": 30,
    "camera_orbit_degrees": 10,
    "camera_orbit_period": 24,
    "water_speed": 0.35
  },
  "clouds": {
    "enabled": true,
    "coverage": 0.58,
    "scale": 0.008,
    "speed": 0.12,
    "height": 80,
    "opacity": 0.9
  },
  "ecosystem": { "type": "auto" },
  "execution": {
    "backend": "gpu",
    "max_steps": 256,
    "shadow_steps": 12,
    "samples": 2,
    "render_scale": 1
  }
}
```

The checked-in lake seed [`seeds/landscape.seed.json`](../seeds/landscape.seed.json) is a valid **v2** seed (no
animation/clouds/ecosystem sections, 4 AA samples) and remains supported unchanged.

The checked-in v5 shallow-water seed is [`seeds/shallow.seed.json`](../seeds/shallow.seed.json); its water block is:

```json
"water": {
  "enabled": true,
  "level": 15.5,
  "model": "shallow",
  "spectral": { "waves": 12, "amplitude": 1.8, "wavelength_min": 10, "wavelength_max": 90,
                "wind_direction_degrees": 190, "spread_degrees": 40, "depth": 35 },
  "shallow": {
    "grid": 128,
    "domain_size": 320,
    "center_x": 50,
    "center_z": 0,
    "dt": 0.0333333,
    "depth": 8,
    "initial_amplitude": 0.9,
    "damping": 0.08,
    "boundary": "periodic"
  }
}
```

The v4 spectral ocean seed is [`seeds/swell.seed.json`](../seeds/swell.seed.json); its water block is:

```json
"water": {
  "enabled": true,
  "level": 15.5,
  "model": "spectral",
  "spectral": {
    "waves": 12,
    "amplitude": 1.8,
    "wavelength_min": 10,
    "wavelength_max": 90,
    "wind_direction_degrees": 190,
    "spread_degrees": 40,
    "depth": 35
  }
}
```

## Field reference

All fields are required except `description`. Unknown fields anywhere in the document are errors. Input field
order does not matter; canonical output uses a fixed order.

### Identification

| Field | Type | Rules | Meaning |
| --- | --- | --- | --- |
| `format` | string | must equal `"seedlab.seed"` | format discriminator |
| `version` | integer | `1`, `2`, `3`, `4` or `5` | format version; unsupported versions rejected |
| `id` | string | non-empty, ≤128 chars | human-readable seed name (part of the id hash) |
| `description` | string | optional, default `""`, ≤1024 chars | human note (part of the id hash) |
| `domain` | string | must equal `"landscape"` | computational domain |
| `seed` | integer | 0..4294967295 | root procedural noise seed (hash/PCG chain, cloud layer, auto ecosystem) |

### Resolution / camera / sun

| Field | Type | Valid range (finite) | Notes |
| --- | --- | --- | --- |
| `resolution.width`, `.height` | integers | 16..16384 | default render resolution (scaled by `render_scale`) |
| `camera.position` | 3 floats | finite | eye position, Y up (base position; orbit sway is added at time t) |
| `camera.target` | 3 floats | finite, must differ from position | look-at point (fixed under orbit sway) |
| `camera.fov_degrees` | float | 10..120 | vertical field of view |
| `sun.azimuth_degrees` | float | finite | compass direction toward sun; 0 = +Z, 90 = +X |
| `sun.elevation_degrees` | float | -10..90 | angle above horizon |
| `sun.intensity` | float | 0..20 | sun radiance multiplier |
| `sun.color` | 3 floats | each 0..10 | linear RGB sun colour |

Sun direction = `normalize([cos(el)·sin(az), sin(el), cos(el)·cos(az)])`.

### Terrain / atmosphere / water

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `terrain.octaves` | integer | 1..10 | fBm octave count |
| `terrain.amplitude` | float | 0.1..500 | world-unit height scale; height ∈ [-0.35·amp, 0.65·amp] |
| `terrain.base_frequency` | float | 0.0001..1 | base noise frequency (cycles per world unit) |
| `terrain.lacunarity` | float | 1.1..4 | frequency multiplier per octave |
| `terrain.gain` | float | 0.1..0.95 | amplitude multiplier per octave |
| `terrain.ridge_mix` | float | 0..1 | blend between smooth value noise and ridged (`1-|2n-1|`) |
| `terrain.warp` | float | 0..2 | domain-warp strength (0 disables warp lookups) |
| `atmosphere.fog_density` | float | 0..0.2 | fog optical density per world unit (0 disables fog) |
| `atmosphere.fog_height_falloff` | float | 0..1 | exponential density reduction with `max(height, 0)` |
| `atmosphere.ambient` | float | 0..2 | ambient sky-light multiplier |
| `atmosphere.exposure` | float | 0.05..10 | exposure before ACES tone mapping |
| `atmosphere.sky_zenith` | 3 floats | each 0..10 | linear RGB sky at zenith |
| `atmosphere.sky_horizon` | 3 floats | each 0..10 | linear RGB sky at horizon (also fog base colour) |
| `water.enabled` | boolean | true/false | enables the flat reflective water plane (lake or ocean) and shore tint |
| `water.level` | float | -100..100 | world Y of the water plane |

### Animation (v3 only)

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `animation.duration_seconds` | float | 0.05..600 | default length for `seedlab video` and looping bounds |
| `animation.fps` | integer | 1..120 | default video frame rate |
| `animation.camera_orbit_degrees` | float | 0..90 | sway amplitude around `camera.target`; 0 = static camera |
| `animation.camera_orbit_period` | float | 0.5..600 | seconds for one full sway cycle |
| `animation.water_speed` | float | 0..5 | ripple pattern advection speed; 0 = static water |

Camera sway at time `t`: `angle = radians(camera_orbit_degrees) · sin(2π·t / camera_orbit_period)`; the eye
offset from target is rotated around the Y axis by `angle`. Static renders use `t = 0`; CLI `--time S` sets `t`
for `render`/`benchmark`/`experiment`, and `video` renders `t = start + frame/fps`.

### Clouds (v3 only)

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `clouds.enabled` | boolean | true/false | enables the procedural cloud layer (when false, sky math is the old clear-sky path) |
| `clouds.coverage` | float | 0..1 | fraction of sky covered (threshold = 1 − coverage) |
| `clouds.scale` | float | 0.00005..0.2 | cloud-noise cells per world unit on the cloud plane |
| `clouds.speed` | float | 0..5 | pattern advection speed in noise cells per second |
| `clouds.height` | float | 1..1000 | cloud-plane height used for ray/plane intersection (visual scale) |
| `clouds.opacity` | float | 0..1 | maximum cloud opacity |

Cloud density is a 5-octave value-noise fBm (`lacunarity 2.07`, `gain 0.5`, seeds derived from `seed + 211`)
sampled on the projected cloud plane, advected by `speed · t` (wind `(1, 0.6)`), softly thresholded by coverage,
faded near the horizon, shaded with a lit colour from sun+ambient and a darker thickness colour, and blended over
the sky/reflected in water. It is a procedural sky layer, not volumetric simulation.

### Ecosystem (v3 only)

| Field | Type | Allowed values | Meaning |
| --- | --- | --- | --- |
| `ecosystem.type` | string | `"auto"`, `"alpine"`, `"tropical"`, `"temperate"`, `"volcanic"` | palette preset for terrain/water/reflection colours and snow-line height |

`"auto"` resolves deterministically from the seed number via `pcgHash(seed ^ 0x9e3779b9) % 4` to one of the four
presets (0 alpine, 1 tropical, 2 temperate, 3 volcanic). Changing `seed` therefore changes both terrain noise and
the randomly selected ecosystem. The resolved palette id is sent to the GPU in `Globals.info.w`; the CPU
reference and shader share the same palette table.

### Execution

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `execution.backend` | string | `"gpu"` or `"cpu"` | default backend when CLI does not override `--backend` |
| `execution.max_steps` | integer | 8..1024 | maximum adaptive march iterations per pixel |
| `execution.shadow_steps` | integer | 0..128 | sun visibility samples (0 disables solar shadow marching) |
| `execution.samples` | integer | 1..16 (v2/v3 required; absent in v1) | deterministic spatial AA samples per pixel (R2 jitter + per-pixel hash rotation) |
| `execution.render_scale` | float | 0.25..2 | resolution multiplier applied to `resolution` |

`execution.samples` accumulates linear radiance across `samples` jittered rays and applies exposure/ACES/gamma
once; `samples = 1` is the pixel-centre sample (no AA). CLI `--width/--height`, `--scale`, `--samples` override
resolution/scale/samples for one run; `--time` sets simulation time. The seed file is not modified by overrides.

## Canonical serialization and seed identifier

`seed::canonicalJson(seed)` emits compact JSON in fixed key order:

- Always: format, version, id, description, domain, seed, resolution, camera, sun, terrain, atmosphere, water.
- v3 only (after water): `animation`, `clouds`, `ecosystem` (with fields in the order of the tables/examples).
- v4 water: inside `water` for version ≥ 4, after `enabled`/`level`: `model` and `spectral` with fields in the
  order waves, amplitude, wavelength_min, wavelength_max, wind_direction_degrees, spread_degrees, depth.
- v5 water: when `model == "shallow"`, a `shallow` object follows `spectral` inside `water` with fields in the
  order grid, domain_size, center_x, center_z, dt, depth, initial_amplitude, damping, boundary.
- Then execution: `backend`, `max_steps`, `shadow_steps`, `samples` (only version ≥ 2), `render_scale`.

Floats use the shortest round-trip decimal representation via `std::to_chars` on the 32-bit float
(`core::formatFloat`), with `-0` normalized to `0`; integral values print without a decimal point. Legacy v1/v2
canonical output omits the v3 sections (and v1 omits `samples`), so old seeds keep their ids.

`seedId = SHA-256(canonicalJson bytes)` as 64 lowercase hex digits. Because the canonical form includes all
parameters, labels and execution fields, changing any of them changes the id. `prettyJson` is the human-readable
form used for preserved baseline/candidate/best seeds; parsing it back yields the same id.

## Error behavior

`seedlab validate <file>` prints field-path errors and exits non-zero on failure:

- JSON syntax errors with byte offsets, duplicate object keys, strict escapes/numbers;
- missing required fields, unknown fields (including v3 sections in a v1/v2 seed, or `samples` in v1);
- wrong types or non-integer values for integer fields;
- range violations with allowed range and received value;
- unsupported `format`, `domain`, backend, ecosystem type or `version` (supported: 1–4);
- bad `water.model` or `water.spectral` waves/amplitude/wavelength-order/depth out of range;
- missing required fields (including v3 sections in v1/v2, samples in v1, or v4 water model/spectral in older
  versions where those fields are unknown).

### Water model and spectral ocean (v4 only)

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `water.model` | string | `"flat"`, `"spectral"` or `"shallow"` (v5) | `flat` = legacy noise-ripple plane; `spectral` = sum-of-waves ocean; `shallow` = 2D shallow-water solver |
| `water.spectral.waves` | integer | 1..16 | number of directional wave components |
| `water.spectral.amplitude` | float | 0..20 | total maximum displacement (each wave gets `amplitude / waves`); 0 = flat equilibrium |
| `water.spectral.wavelength_min` | float | 0.5..500 | shortest wavelength (world units) |
| `water.spectral.wavelength_max` | float | 0.5..2000, ≥ min | longest wavelength; wavelengths are log-uniform between min and max |
| `water.spectral.wind_direction_degrees` | float | finite | mean travel direction (0 = +Z, 90 = +X) |
| `water.spectral.spread_degrees` | float | 0..180 | angular spread around wind direction |
| `water.spectral.depth` | float | 0.5..500 | water depth for finite-depth dispersion |

Wave components are generated deterministically from `seed` and index with `hash1(seed + i·const + constant)`
(see `buildWaveTable` in `src/synthesis/landscape.cpp` and `README`/`BENCHMARKS` for the seed sample). For each
wave: `k = 2π/λ`, direction around wind, dispersion `omega = sqrt(9.81·k·tanh(k·depth))`, phase in `[0, 2π)`.
Surface: `height(x,z,t) = level + Σ amp·cos(kx·x + kz·z - omega·t + phase)` with analytic gradient; both CPU and
GPU evaluate the same wave table (GPU receives it in binding 2, `StructuredBuffer<Wave>`). `amplitude = 0` is the
equilibrium invariant: flat surface at `water.level`, zero gradient for all `t`. Displacement is bounded by
`level ± amplitude`. v4 requires the `spectral` block even when `model = "flat"` (ignored by the flat renderer).

### Shallow-water block (v5 only, required when `water.model == "shallow"`; forbidden otherwise)

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `water.shallow.grid` | integer | 16..256 | cells per side of the square staggered C-grid |
| `water.shallow.domain_size` | float | 10..2000 | world size covered by the domain, centered at (center_x, center_z) |
| `water.shallow.center_x`, `center_z` | float | finite | world center of the domain |
| `water.shallow.dt` | float | 0.001..0.1 | fixed simulation step in seconds; `targetSteps = floor(time/dt + 1e-4)` |
| `water.shallow.depth` | float | 0.1..100 | mean depth H0; gravity wave speed `c = sqrt(9.81·depth)` |
| `water.shallow.initial_amplitude` | float | 0..10 | bound of the four-mode initial elevation perturbation (0 = flat equilibrium) |
| `water.shallow.damping` | float | 0..2 | linear velocity damping (1/s), applied as `drag = 1 − damping·dt` |
| `water.shallow.boundary` | string | `"periodic"` or `"closed"` | horizontal boundary condition (closed = zero normal velocity on walls) |

The model is **linear** shallow water: `u ← drag·u − g·dt·Δη/Δx`, `v ← drag·v − g·dt·Δη/Δx`,
`η ← η − depth·dt·(Δu·u + Δv·v)/Δx` on a staggered grid; initial `η` is four hash-seeded sinusoidal modes with
integer domain wave numbers and `u = v = 0`. Validation requires CFL
`sqrt(9.81·depth)·dt/(domain_size/grid) ≤ 0.7`. Mass `Ση` is conserved for periodic/closed walls and
`initial_amplitude = 0` stays flat and still forever (both tested). Updates run deterministically to
`floor(time/dt + 1e-4)` steps; the GPU caches ping-pong state across renders and replays on seed/time reset.
This is not a nonlinear Navier–Stokes/shallow-water solver (no advection, wet-dry, topography or breaking waves).

## Versioning policy

- Current version is `5`; supported versions are `1`, `2`, `3`, `4`, `5`.
- **v1 → v2:** added `execution.samples` (1..16). v1 seeds load with `samples = 1`, no `samples` field allowed,
  canonical v1 omits it and keeps its id.
- **v2 → v3:** adds required top-level `animation`, `clouds`, `ecosystem`. v2 seeds load with static defaults
  (camera sway 0, water speed 0, clouds disabled, alpine palette) and canonical v2 omits the new sections, keeping
  their ids. A v2 seed containing v3 sections is rejected as an unknown field. No automatic v2→v3 rewrite is
  performed; copy/migrate explicitly when you want the new features.
- **v3 → v4:** adds required `water.model` and `water.spectral`. v1/v2/v3 seeds load with `model = "flat"` and
  default spectral params (unused) and canonical v1/v2/v3 omit the v4 water fields, keeping their ids. An older
  seed containing `water.model` or `water.spectral` is rejected as an unknown field; copy/migrate explicitly.
- **v4 → v5:** adds `water.model = "shallow"` and the `shallow` block (required only for shallow models; rejected
  as an unknown field in v4 seeds or in v5 non-shallow models). v1–v4 seeds load with identical canonical bytes
  and ids; v5 flat/spectral seeds canonicalize like v4.
- Any further schema change bumps `VERSION` and updates `docs/SEED_FORMAT.md`, `src/seed/seed.cpp`, tests, seeds
  and the `VERSION`/`LEGACY_VERSION`/`OLDEST_VERSION` constants together.
- Unknown fields are always rejected so newer seeds cannot be silently mis-executed by older builds.

## Extensibility notes

The seed is inspectable JSON for development, not a permanent readability requirement. Future representations
may encode operation graphs or compact binary seeds; the invariant is a deterministic canonical byte
representation from which the SHA-256 identifier is computed and under which execution/reproducibility is
recorded.
