# Seed Format v13 (`seedlab.seed`)

A seed describes a computational process, not the resulting image. Version 13 adds the required boolean
`execution.terrain_cache`: `true` enables the fast cached-terrain path (a deterministic 1024 x 1024 static
terrain+world-op height grid built from the seed and sampled bilinearly by CPU reference and GPU shader via
binding 7), while `false` keeps analytic terrain. v1-v12 seeds load with the flag absent/false and keep their
canonical bytes, ids and pixels bit-identically; v1-v12 seeds containing `execution.terrain_cache` are rejected as
an unknown field. Samples: [`seeds/archipelago_cached.seed.json`](../seeds/archipelago_cached.seed.json) (no
geometry) and [`seeds/glacier_cached.seed.json`](../seeds/glacier_cached.seed.json) (geometry + icebergs).

Version 12 adds optional animated geometry fields for each `world.geometry` shape: `rotation` (Euler XYZ degrees),
`spin` (degrees/s), `orbit_center` (XYZ), `orbit_radius` (0..500), `orbit_speed` (-720..720 deg/s around Y) and
`orbit_phase` (degrees). Orbit/render math is mirrored CPU/GPU; v1-v11 reject these fields. Sample:
[`seeds/rings_rain.seed.json`](../seeds/rings_rain.seed.json). Version 12 is a strict, human-inspectable JSON
document for the `landscape` domain. Relative to v9 it extends `world.operations` with four slice-3 operations:
`terrain.cave` (local 3D ellipsoid cavity carved through the terrain heightfield), `flora.forest` (procedural
forest canopy albedo material), `material.lava` (emissive animated lava disk) and `weather.eruption` (analytic
smoke/glow plume). Legacy v1–v9 seeds keep their canonical bytes/ids and pixels bit-identically.

Version 11 adds the required `water.erosion` block (`enabled`, `capacity`, `erode_rate`, `deposit_rate`,
`max_delta`): stylized hydraulic erosion/deposition driven by the shallow-water velocity field on the same grid
(conserved `height+sediment`, `|height|<=max_delta`; enabled requires `water.model = "shallow"`; rejected in v1-v10).
The checked-in v11 sample is [`seeds/erosion.seed.json`](../seeds/erosion.seed.json).

Version 9 added the required `world.geometry` array (at most 12
SDF/CSG shapes: sphere, ellipsoid, box, n-gonal prism/pyramid/polygon plate, torus, capsule, hyperboloid and
tetrahedron/octahedron/dodecahedron/icosahedron, combined with union/subtract/intersect). Legacy v1–v8 seeds keep
their canonical bytes/ids and pixels bit-identically.

Version 8 added the required `world` block with an ordered
`operations` array of declarative, strictly typed world operations (terrain valley/river carve, volcano
cone/crater, snow/glacier materials, cloud overrides/darkness, rain/hail/snow overlay with shallow-water rain
source). Legacy v1–v7 seeds keep their canonical bytes/ids and pixels bit-identically.

Version 7 added the required `water.optics` block for physically
motivated water rendering: per-channel Beer-Lambert absorption by path length through water, Snell refraction of
the view ray with a second terrain march to the seabed, Schlick Fresnel reflection and depth-tinted water colour.
Legacy v1–v6 seeds keep the original water shading path bit-identically.

Version 6 added the `fields` block (unified stylized effective-field model: gravity, wind with gusts, electric
and magnetic fields, object drag and water couplings) and the `objects` array (up to 8 charged falling spheres
with Lorentz/Coulomb forces and zero-mean splash kernels on shallow water).

Version 5 added `water.model = "shallow"` and the `water.shallow` block for the deterministic 2D linear
shallow-water solver (staggered C-grid, fixed dt, periodic/closed walls).

Version 4 added the `water.model` selector and `water.spectral` block for the deterministic spectral ocean (sum of
directional waves with finite-depth dispersion).

Version 3 added:

- `animation`: duration, fps, deterministic camera orbit sway and water advection speed;
- `clouds`: optional procedural cloud layer (coverage, scale, speed, height, opacity);
- `ecosystem`: palette preset or `"auto"` (deterministically chosen from the seed number).

Versions 1–13 remain loadable (see [Versioning policy](#versioning-policy)). The representation is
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

The checked-in v10 seed is [`seeds/volcano.seed.json`](../seeds/volcano.seed.json); its additional slice-3
operations inside `world.operations` are:

```json
{ "op": "terrain.cave", "center_x": 103, "center_y": 27, "center_z": -16,
  "radius_x": 9, "radius_y": 7, "radius_z": 11 },
{ "op": "flora.forest", "center_x": 20, "center_z": 35, "radius": 40, "density": 0.62,
  "min_height": 17, "max_height": 34, "scale": 0.45, "blend": 0.85 },
{ "op": "material.lava", "center_x": 112, "center_z": -35, "radius": 14, "inner_radius": 5,
  "intensity": 1.3 },
{ "op": "weather.eruption", "center_x": 112, "center_z": -35, "base_y": 36, "radius": 6.5,
  "height": 52, "intensity": 0.85 }
```

The checked-in v9 seed is [`seeds/geometry.seed.json`](../seeds/geometry.seed.json); it extends the world scene
with this `world.geometry` array (snippet):

```json
"geometry": [
  { "op": "geom.sphere", "combine": "union", "center": [24, 27, 50], "radius": 3.4 },
  { "op": "geom.box", "combine": "union", "center": [36, 26, 45], "size": [5.5, 5.5, 5.5] },
  { "op": "geom.sphere", "combine": "subtract", "center": [37, 27.5, 48.2], "radius": 2.1 },
  { "op": "geom.prism", "combine": "union", "center": [48, 27, 44], "sides": 6, "radius": 3.2,
    "top_radius": 3.2, "height": 6.5 },
  { "op": "geom.pyramid", "combine": "union", "center": [60, 27, 44], "sides": 5, "radius": 3.6, "height": 6.5 },
  { "op": "geom.polygon", "combine": "union", "center": [38, 23.5, 62], "sides": 5, "radius": 2.8,
    "thickness": 1 },
  { "op": "geom.ellipsoid", "combine": "union", "center": [72, 27.5, 48], "radii": [3.6, 2.2, 2.8] },
  { "op": "geom.hyperboloid", "combine": "union", "center": [84, 27, 48], "radius": 1.8,
    "top_radius": 3.8, "height": 7.5 },
  { "op": "geom.torus", "combine": "union", "center": [54, 23.5, 64], "major_radius": 3.4, "minor_radius": 0.9 },
  { "op": "geom.icosahedron", "combine": "union", "center": [70, 26, 64], "radius": 3.4 }
]
```

The checked-in v8 world seed is [`seeds/world.seed.json`](../seeds/world.seed.json); it extends the v7 optics
scene with this top-level `world` block (up to 16 ordered operations):

```json
"world": {
  "operations": [
    { "op": "terrain.valley", "center_x": 35, "width": 24, "depth": 15, "meander": 14, "wavelength": 180 },
    { "op": "hydrology.river", "center_x": 35, "width": 12, "depth": 11, "meander": 14, "wavelength": 180, "wetness": 0.7 },
    { "op": "terrain.volcano", "center_x": 112, "center_z": -35, "height": 58, "radius": 38,
      "crater_radius": 10, "crater_depth": 14 },
    { "op": "material.snow", "min_height": 34, "max_height": 140, "slope_max": 0.55, "blend": 0.85 },
    { "op": "material.glacier", "min_height": 22, "max_height": 48, "slope_max": 0.28, "blend": 0.7 },
    { "op": "weather.clouds", "coverage": 0.86, "opacity": 0.96, "darkness": 0.65, "scale": 0.007,
      "speed": 0.16, "height": 72 },
    { "op": "weather.precipitation", "kind": "rain", "intensity": 0.65, "rate": 0.01, "slant": 0.35, "speed": 650 }
  ]
}
```

The checked-in v7 seed is [`seeds/optics.seed.json`](../seeds/optics.seed.json); it extends the v6 `currents`
seed with this `water.optics` block inside `water`:

```json
"optics": {
  "enabled": true,
  "absorption": [0.55, 0.16, 0.07],
  "ior": 1.333,
  "fresnel": 0.02
}
```

The checked-in v6 seed is [`seeds/currents.seed.json`](../seeds/currents.seed.json); its v6 blocks are:

```json
"fields": {
  "gravity": 9.81,
  "wind": [3.5, 0, -2.0],
  "wind_gust": 0.65,
  "wind_period": 8,
  "electric": [0.4, 0, 0],
  "magnetic": [0, 0, 0.35],
  "object_drag": 0.15,
  "water_wind_coupling": 0.06,
  "water_electric_coupling": 0.02
},
"objects": [
  { "position": [48, 42, 8], "velocity": [0, 0, 0], "radius": 1.8, "mass": 1.2, "charge": 2.0 },
  { "position": [66, 48, 4], "velocity": [1, 0, 0], "radius": 2.0, "mass": 1.5, "charge": -2.0 },
  { "position": [76, 38, 18], "velocity": [-1, 0, 0], "radius": 1.3, "mass": 0.8, "charge": 1.0 }
]
```

The checked-in v4 spectral ocean seed is [`seeds/swell.seed.json`](../seeds/swell.seed.json); its water block is:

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
| `version` | integer | `1`..`13` | format version; unsupported versions rejected |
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

### Unified effective fields (v6 only)

v6 treats gravity, wind and electromagnetic fields as effective fields of one deterministic interaction model
(a **stylized computational model**, not a claim that gravity or wind are electromagnetism in real physics):

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `fields.gravity` | float | 0..50 | downward effective acceleration (world Y; m/s²) for objects and shallow-water gravity waves |
| `fields.wind` | 3 floats | each -100..100 | mean wind/flow vector used by object drag and water wind coupling |
| `fields.wind_gust` | float | 0..1 | relative sinusoidal gust amplitude |
| `fields.wind_period` | float | 0.5..600 | gust period in seconds: `gust(t) = 1 + wind_gust·sin(2π·t/wind_period)` |
| `fields.electric` | 3 floats | each -100..100 | electric field `E` (Lorentz force on objects; optional water force) |
| `fields.magnetic` | 3 floats | each -100..100 | magnetic field `B` (Lorentz force `v × B` on objects) |
| `fields.object_drag` | float | 0..5 | linear drag of objects toward the wind field (1/s) |
| `fields.water_wind_coupling` | float | 0..5 | shallow-water relaxation toward the spatial wind field (1/s) |
| `fields.water_electric_coupling` | float | 0..5 | shallow-water horizontal forcing per unit `E` (1/(m·s)) |

Water wind forcing is spatially modulated by `mod(x,z) = 0.5 + 0.5·sin(2π·(2(x−leftX)/domain + (z−leftZ)/domain))`,
an integer 2D mode that is seamless on periodic domains; `E` is a uniform body force. Both are applied consistently
to every staggered face, so uniform forcing produces zero divergence and total mass is conserved; the spatial wind
mode plus temporal gust drives surface waves.

### Charged objects (v6 only)

`objects` is a required array in v6 (may be empty) with at most 8 entries; objects require
`water.enabled = true` and `water.model = "shallow"`. Each object:

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `objects[i].position` | 3 floats | each -5000..5000 | initial world position (Y up) |
| `objects[i].velocity` | 3 floats | each -500..500 | initial world velocity |
| `objects[i].radius` | float | 0.1..10 | collision/shading sphere radius |
| `objects[i].mass` | float | 0.05..1000 | inertial mass (m/s² per unit force) |
| `objects[i].charge` | float | -1000..1000 | electric charge (sign also selects render colour) |

Per fixed `dt` step `updateObjects` computes
`a = (0, −gravity, 0) + object_drag·(wind·gust − v) + (charge/mass)·(E + v × B)`
plus softened pairwise Coulomb repulsion/attraction `k·q_i·q_j·(p_i−p_j)/(|p_i−p_j|² + soft²)^(3/2) / m_i`
(`k = 1`, `soft = r_i + r_j + 0.5`), then semi-implicit Euler (`v += a·dt`, `p += v·dt`). When the sphere first
reaches the shallow surface (`p.y − radius ≤ level + η`), it rests at `level + η + radius`, stops, and emits a
one-step splash amplitude `clamp(0.12·mass·(max(0,−v.y) + 0.25·|v_horizontal|), 0, 8)` with the zero-mean Gaussian
difference kernel `exp(−q) − 0.5·exp(−0.5q)` (`σ = max(1.5·radius, 1.5·dx)`), injected into `η`. Both CPU
(`src/synthesis/shallow.cpp`) and GPU (`shaders/objects.slang` + `shaders/shallow.slang`) mirror these formulas.
Legacy v5 seeds load with zero fields/empty objects and skip the unified path (bit-identical results).

### Water optics (v7 only, required block for v7; rejected in v1–v6)

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `water.optics.enabled` | boolean | true/false | enables the v7 optical path; false renders exactly like the legacy water path |
| `water.optics.absorption` | 3 floats | each 0..10 | per-channel (RGB) extinction coefficient `sigma` per world unit |
| `water.optics.ior` | float | 1..2.5 | index of refraction used by Snell's law (`1` = straight ray, `1.333` water) |
| `water.optics.fresnel` | float | 0..1 | Schlick normal-incidence reflectance `F0` (0.02 for water) |

The optical path applies to every water model (`flat`, `spectral`, `shallow`) when `enabled` is true:
`F0 = fresnel`, `F = F0 + (1−F0)·(1−cosθ)^5` (Schlick), reflected sky = legacy `skyColor(reflectedDir)·reflectionTint`,
refracted ray from Snell `rt = normalize(η·rd + n·(η·cosθ − sqrt(max(0, 1−η²(1−cos²θ)))))` with `η = 1/ior`.
A second terrain march starts at `p + 0.05·rt` along `rt`; if it hits terrain at `tSeabed`, the seabed is shaded
with the normal terrain shader and attenuated per channel by `T = exp(−absorption·(0.05 + tSeabed))`, blended with
the legacy deep-water colour `deep` as `seabed·T + deep·(1−T)`. If no seabed is hit, refracted colour is `deep`.
Final surface colour is `mix(refracted, reflected, F)` plus the same sun specular term. Legacy seeds (v1–v6 or
`enabled=false`) use the untouched legacy `shadeWater` shader path. This is single-scatter geometric optics: no
caustics, underwater multiple scattering or total internal reflection (the camera is always in air).

### Water erosion (v11 only, required block for v11; rejected in v1-v10)

| Field | Type | Range | Meaning |
| --- | --- | --- | --- |
| `water.erosion.enabled` | boolean | true/false | enables erosion/deposition; requires `water.model = "shallow"`; false differs from v10 only by the required no-op block |
| `water.erosion.capacity` | float | 0..5 | target suspended sediment `cap = capacity * speed * (depth + eta)` |
| `water.erosion.erode_rate` | float | 0..20 | relaxation rate toward capacity when `sediment < cap` (1/s) |
| `water.erosion.deposit_rate` | float | 0..20 | relaxation rate when `sediment > cap` (1/s) |
| `water.erosion.max_delta` | float | 0..20 | clamp on `|height|` per cell (world units) |

Per shallow step and cell: suspended `sediment` is first advected by conservative explicit upwind fluxes using the
input state's face velocities (`u` east, `v` north; boundary faces zero when closed), then
speed/depth and the v11 bed-slope term (`slope = sqrt((hE-hW)²+(hN-hS)²)/(2*dx)`):
`speed=sqrt(u²+v²)`, `waterDepth=max(depth+eta,0)`, `cap=capacity*speed*waterDepth*(1+2*slope)`;
if `sediment<cap`, erode `e=min((cap-sediment)*erode_rate*dt, max(0,height+max_delta))` (`height-=e, sediment+=e`);
else deposit `d=min((sediment-cap)*deposit_rate*dt, sediment, max(0,max_delta-height))` (`height+=d, sediment-=d`).
`height` and `sediment` are stored in the 32-byte `SimCell`; rendered terrain adds nearest-cell sampled `height`
(`erosionHeightAt`, single load with power-of-two wrap for performance). When erosion is enabled, momentum uses the
effective surface gradient `(eta + height)` so the bed feeds back into the flow (two-way stylized coupling); it is
still the linear shallow-water wave equation (no nonlinear advection), no wet/dry shoreline, no thermal talus.

### World operations (v8 only, required `world.operations` array of at most 16 ops)

Ops are applied in listed order. Each entry has `"op"` plus exactly the fields listed for that op (all required;
unknown fields/op names rejected). Terrain ops change the heightfield used by marching/normals/shadows/water
optics; material ops tint surface albedo; weather ops configure clouds and precipitation (clouds ops override
the base `clouds` block; precipitation kind `rate` also adds uniform `rate·dt` to every shallow-water cell per
step).

| `op` | Fields (ranges) | Effect |
| --- | --- | --- |
| `terrain.valley` | `center_x` [-5000,5000], `width` [0.5,1000], `depth` [0,100], `meander` [0,500], `wavelength` [1,5000] | subtracts `depth·exp(-((x-(center_x+meander·sin(2πz/wavelength)))/width)²)` |
| `hydrology.river` | same as `terrain.valley` + `wetness` [0,1] | same carve plus darkens albedo by `1-0.35·wetness·exp(-d²)` near the path |
| `terrain.volcano` | `center_x`,`center_z` [-5000,5000], `height` [0,500], `radius` [0.5,2000], `crater_radius` [0,1000], `crater_depth` [0,300] | adds `height·max(0,1-r/radius)²` minus `crater_depth·exp(-(r/crater_radius)²)` |
| `material.snow` | `min_height`,`max_height` [-500,2000] (`max_height >= min_height`), `slope_max` [0,1], `blend` [0,1] | blends albedo toward `(0.88,0.91,0.95)` by altitude band × slope mask × blend |
| `material.glacier` | same fields | blends albedo toward `(0.55,0.72,0.80)` |
| `weather.clouds` | `coverage`,`opacity`,`darkness` [0,1], `scale` [0.00005,0.2], `speed` [0,5], `height` [1,1000] | overrides cloud settings, enables clouds, darkens lit/shadow cloud by `(1-0.65·darkness)`/`(1-0.5·darkness)` |
| `weather.precipitation` | `kind` `"rain"`/`"hail"`/`"snow"`, `intensity` [0,1], `rate` [0,2], `slant` [-2,2], `speed` [1,2000] | screen-space hash-cell precipitation overlay (display space; rain streaks, hail/snow dots) and shallow-water uniform mass source `rate` |
| `terrain.cave` (v10) | `center_x/z` [-5000,5000], `center_y` [-500,5000], `radius_x/y/z` [0.5,500] | ellipsoid air cavity carved through the terrain heightfield; terrain hits inside it resume to the cave wall/dark interior |
| `flora.forest` (v10) | `center_x/z` [-5000,5000], `radius` [1,2000], `density` [0,1], `min_height`/`max_height` [-500,2000] (`max_height >= min_height`), `scale` [0.02,5], `blend` [0,1] | procedural forest canopy albedo blended over terrain by noise-warped radial/altitude mask × two-octave crown valueNoise × slope shade |
| `material.lava` (v10) | `center_x/z` [-5000,5000], `radius` [1,1000], `inner_radius` [0,1000] (`<= radius`), `intensity` [0,5] | noise-warped disk edge, dark basalt heat halo that melts surrounding snow/glacier tint, dark crust + animated noise-vein emissive lava `heat·2.4` |
| `weather.eruption` (v10) | `center_x/z` [-5000,5000], `base_y` [-500,2000], `radius` [0.5,500], `height` [1,1000], `intensity` [0,1] | volumetric cylinder plume sampled at ray mid-depth, widening with height, animated two-octave smoke density, hot orange base glow and high-frequency ember sparks; depth-tested against nearest scene surface |

Multiple weather ops: the last `weather.clouds`/`weather.precipitation` wins for rendering/rain source; material
ops apply sequentially; terrain/hydrology ops accumulate in order. Validation enforces all ranges and field sets.

### Geometry SDF/CSG (v9 only, required `world.geometry` array of at most 12 shapes)

Shapes are evaluated as signed distance fields and combined sequentially in listed order (`union = min`,
`subtract = max(acc,-d)`, `intersect = max(acc,d)`; the first shape must be `union`) within a bounding sphere;
rays are sphere-traced (80 steps max, step `0.75·d`, hit eps 0.002) and shaded with a lit albedo
`(0.82,0.79,0.73)` + rim. All shapes require `op`, `combine` (`"union"`/`"subtract"`/`"intersect"`), `center`
(3 floats, each -5000..5000) plus:

| `op` | Extra fields (ranges) |
| --- | --- |
| `geom.sphere` | `radius` [0.01,1000] |
| `geom.ellipsoid` | `radii` [3 floats, each 0.01,1000] |
| `geom.box` | `size` [3 floats full extents, each 0.01,2000] |
| `geom.prism` | `sides` 3..32, `radius` [0.01,1000] bottom circumradius, `top_radius` [0,1000], `height` [0.01,2000] |
| `geom.pyramid` | `sides` 3..32, `radius` [0.01,1000], `height` [0.01,2000] (top radius 0) |
| `geom.polygon` | `sides` 3..32, `radius` [0.01,1000], `thickness` [0.01,500] (flat n-gon plate in XZ) |
| `geom.torus` | `major_radius` [0.01,1000], `minor_radius` [0.005,1000], `minor_radius <= major_radius` |
| `geom.capsule` | `radius` [0.01,500], `height` [0.02,2000], `height >= 2*radius` |
| `geom.hyperboloid` | `radius` [0.01,1000] waist, `top_radius` [0.01,2000] (`>= radius`), `height` [0.02,2000] |
| `geom.tetrahedron` / `geom.octahedron` / `geom.dodecahedron` / `geom.icosahedron` | `radius` [0.01,1000] (circumradius) |

### Execution

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `execution.backend` | string | `"gpu"` or `"cpu"` | default backend when CLI does not override `--backend` |
| `execution.max_steps` | integer | 8..1024 | maximum adaptive march iterations per pixel |
| `execution.shadow_steps` | integer | 0..128 | sun visibility samples (0 disables solar shadow marching) |
| `execution.samples` | integer | 1..16 (v2/v3 required; absent in v1) | deterministic spatial AA samples per pixel (R2 jitter + per-pixel hash rotation) |
| `execution.render_scale` | float | 0.25..2 | resolution multiplier applied to `resolution` |
| `execution.terrain_cache` | boolean | `true`/`false` (required in v13; absent in v1-v12) | `true` samples the cached 1024x1024 static terrain grid (fast shader); `false` uses analytic terrain |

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
- v6 only (after ecosystem, before execution): `fields` in the order gravity, wind, wind_gust, wind_period,
  electric, magnetic, object_drag, water_wind_coupling, water_electric_coupling; then `objects` with entries in
  the order position, velocity, radius, mass, charge.
- v7 water: inside `water`, after `shallow` when present: `optics` with fields in the order enabled, absorption,
  ior, fresnel.
- v8 only (after objects, before execution): `world` containing `operations`, an array of op objects in the field
  order of the op table (e.g. `op`, `center_x`, `width`, `depth`, `meander`, `wavelength`, `wetness`).
- v9 world: after `operations`, `geometry` array with each shape in the order `op`, `combine`, `center` and the
  op-specific fields of the geometry table.
- Then execution: `backend`, `max_steps`, `shadow_steps`, `samples` (only version >= 2), `render_scale`, `terrain_cache` (only version >= 13).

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
- unsupported `format`, `domain`, backend, ecosystem type or `version` (supported: 1-13);
- bad `water.model` or `water.spectral` waves/amplitude/wavelength-order/depth out of range;
- missing required fields (including v3 sections in v1/v2, samples in v1, v4 water model/spectral in older
  versions, v6 `fields`/`objects` in v1–v5 where those fields are unknown, v6 objects without shallow water,
  v7 `water.optics` in older versions or missing in v7, v8 `world` in older versions or missing in v8, v9
  `world.geometry` missing in v9 or present in v1–v8);
- v6 `fields` values outside their ranges, more than 8 objects, or object radius/mass/charge/position/velocity out
  of range, unknown `fields`/`objects[i]` keys, or invalid `objects` type/array shape;
- v7 `water.optics` absorption/ior/fresnel out of range, unknown keys or wrong types;
- v8 unknown `world.operations[i].op`, unknown/extraneous per-op keys, missing fields, >16 operations, invalid
  precipitation `kind`/value ranges, or `max_height < min_height` on material ops;
- v9 unknown geometry op/combine, wrong fields/types, >12 shapes, first shape not `union`, `sides` outside 3..32,
  non-positive radii/sizes/heights, torus `minor_radius > major_radius`, capsule `height < 2*radius`, or
  hyperboloid `top_radius < radius`;
- v10 slice-3 op fields missing/unknown/out of range, lava `inner_radius > radius`, forest `max_height <
  min_height`, or v1-v9 seeds using the v10 op names/fields;
- v11 `water.erosion` missing/unknown/out of range, `enabled=true` with non-shallow water, or v1-v10 seeds
  containing the `erosion` key.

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
integer domain wave numbers and `u = v = 0`. In v6 `g = fields.gravity` in both the solver and CFL validation;
in v5 `g = 9.81` is fixed. Validation requires CFL `sqrt(g·depth)·dt/(domain_size/grid) ≤ 0.7`. Mass `Ση` is
conserved for periodic/closed walls (wind forcing and splash kernels are zero-divergence/zero-mean in the scheme)
and `initial_amplitude = 0` stays flat and still forever when no wind/electric coupling is active (both tested).
v6 adds spatial wind relaxation, uniform electric forcing, charged objects and one-step splash kernels to the same
linear step; updates still run deterministically to `floor(time/dt + 1e-4)` steps, and the GPU caches ping-pong
state and object buffers across renders, replaying on seed/time reset. This is not a nonlinear Navier–Stokes /
nonlinear shallow-water solver (no advection, wet-dry, topography or breaking waves).

## Versioning policy

- Current version is `13`; supported versions are `1`..`13`.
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
- **v5 → v6:** adds required top-level `fields` and `objects`. v1–v5 seeds load with zero/default fields and empty
  objects, and canonical v1–v5 omit both blocks so their bytes, ids and rendered pixels stay unchanged. Old-version
  seeds containing `fields` or `objects` are rejected as unknown fields; v6 objects require shallow water.
- **v6 → v7:** adds required `water.optics` (enabled, absorption, ior, fresnel). v1–v6 seeds load with optics
  disabled and canonical v1–v6 omit the `optics` block so their bytes, ids and rendered pixels stay identical;
  old-version seeds containing `water.optics` are rejected as an unknown field. v7 seeds with
  `optics.enabled=false` render through the legacy water path.
- **v7 → v8:** adds required top-level `world` with `operations`. v1–v7 seeds load with empty operations and
  canonical v1–v7 omit `world` so their bytes, ids and pixels stay identical; v1–v7 seeds containing `world` are
  rejected as an unknown field. v8 seeds use the `SEEDLAB_WORLD` shader variant; all previous ops remain valid.
- **v8 → v9:** adds `world.geometry` (required in v9; rejected as an unknown field in v1–v8). v1–v8 seeds load
  with empty geometry and canonical v1–v8 omit `geometry`, keeping bytes, ids and pixels identical. v9 seeds use
  the `SEEDLAB_GEOMETRY` shader variant (which also includes v8 world operations).
- **v9 → v10:** extends `world.operations` with `terrain.cave`, `flora.forest`, `material.lava`,
  `weather.eruption` (only valid in v10; v1–v9 reject them as unknown world operations). v1–v9 seeds are
  unaffected (no new fields in canonical form, same bytes/ids/pixels) and v10 uses the `SEEDLAB_NEXT` shader
  variant (which also includes world and geometry variants).
- **v10 → v11:** adds required `water.erosion` (`enabled`, `capacity`, `erode_rate`, `deposit_rate`, `max_delta`;
  enabled requires shallow water; rejected in v1–v10) and grows `SimCell` to 32 B for `height`/`sediment`. v1–v10
  seeds load with zero erosion fields and unchanged bytes/ids/pixels.
- **v11 → v12:** adds optional per-shape `rotation`, `spin`, `orbit_center`, `orbit_radius`, `orbit_speed` and
  `orbit_phase` (rejected in v1-v11). Legacy geometry seeds remain unchanged; v12 `rings_rain` exercise the
  animated transforms.
- **v12 → v13:** adds required `execution.terrain_cache` (boolean; rejected as an unknown field in v1-v12).
  v1-v12 seeds load with cache disabled, keep canonical bytes/ids/pixels and use analytic terrain; v13 `true`
  uses the cached terrain fast path (`landscape_fast.main.spv` + binding 7 height grid, 400-byte UBO), `false`
  keeps analytic terrain with the legacy next shader.
- Any further schema change bumps `VERSION` and updates `docs/SEED_FORMAT.md`, `src/seed/seed.cpp`, tests, seeds
  and the `VERSION`/`LEGACY_VERSION`/`OLDEST_VERSION` constants together.
- Unknown fields are always rejected so newer seeds cannot be silently mis-executed by older builds.

## Authoring provenance sidecar (optional, D28/D31)

LLM-authored seeds are ordinary strict current-version (v13) seeds; their identifier remains the SHA-256 of canonical seed JSON. A
deterministic sibling file `<name>.provenance.json` (`schema: "seedlab.provenance"`, `version: 1`) records the
authoring prompt, `provider`, `model`, `api_model`, `seed`, `variant`, `attempts`, `repaired` and `seed_id`. It is
optional offline tooling metadata: the runtime never loads it and it does not affect seed ids, rendering or
reproducibility. Prompts and provenance are strict JSON produced locally; no API key is ever written to it.

## Extensibility notes

The seed is inspectable JSON for development, not a permanent readability requirement. Future representations
may encode operation graphs or compact binary seeds; the invariant is a deterministic canonical byte
representation from which the SHA-256 identifier is computed and under which execution/reproducibility is
recorded.
