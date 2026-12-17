# Seed Format v2 (`seedlab.seed`)

A seed describes a computational process, not the resulting image. Version 2 is a small, strict,
human-inspectable JSON document for the `landscape` domain. It adds deterministic spatial anti-aliasing via
`execution.samples` to version 1. Version 1 seeds remain loadable (see [Versioning policy](#versioning-policy)).
The representation is versioned and intentionally replaceable later (canonical binary/compact forms and operation
graphs are roadmap items); the model must not depend on JSON being the only future encoding.

## Top-level structure

All fields are required except `description`. Unknown fields anywhere in the document are errors (this catches
typos and makes versioning explicit). Field order in input does not matter; canonical output uses a fixed order.

```json
{
  "format": "seedlab.seed",
  "version": 2,
  "id": "alpine-lake",
  "description": "Alpine lake at golden hour: ridged fBm terrain, low sun, sky, height fog and water.",
  "domain": "landscape",
  "seed": 1337,
  "resolution": { "width": 1280, "height": 720 },
  "camera": {
    "position": [0, 26, 62],
    "target": [0, 8, -60],
    "fov_degrees": 58
  },
  "sun": {
    "azimuth_degrees": 200,
    "elevation_degrees": 15,
    "intensity": 1.2,
    "color": [1.0, 0.72, 0.42]
  },
  "terrain": {
    "octaves": 6,
    "amplitude": 40,
    "base_frequency": 0.015,
    "lacunarity": 2.03,
    "gain": 0.5,
    "ridge_mix": 0.7,
    "warp": 0.4
  },
  "atmosphere": {
    "fog_density": 0.004,
    "fog_height_falloff": 0.055,
    "ambient": 0.2,
    "exposure": 1.05,
    "sky_zenith": [0.03, 0.12, 0.48],
    "sky_horizon": [0.5, 0.62, 0.76]
  },
  "water": { "enabled": true, "level": 8.0 },
  "execution": {
    "backend": "gpu",
    "max_steps": 256,
    "shadow_steps": 12,
    "samples": 4,
    "render_scale": 1
  }
}
```

The checked-in sample is [`seeds/landscape.seed.json`](../seeds/landscape.seed.json).

## Field reference

### Identification

| Field | Type | Rules | Meaning |
| --- | --- | --- | --- |
| `format` | string | must equal `"seedlab.seed"` | format discriminator |
| `version` | integer | must equal `2` (or `1` for legacy seeds) | format version; unsupported versions are rejected |
| `id` | string | non-empty, ≤128 chars | human-readable seed name (part of the id hash) |
| `description` | string | optional, default `""`, ≤1024 chars | human note (part of the id hash) |
| `domain` | string | must equal `"landscape"` | computational domain |
| `seed` | integer | 0..4294967295 | root procedural noise seed (input to hash/PCG chain) |

### Resolution / camera / sun

| Field | Type | Valid range (finite) | Notes |
| --- | --- | --- | --- |
| `resolution.width`, `.height` | integers | 16..16384 | default render resolution (scaled by `render_scale`) |
| `camera.position` | 3 floats | finite | eye position, Y up |
| `camera.target` | 3 floats | finite, must differ from position | look-at point |
| `camera.fov_degrees` | float | 10..120 | vertical field of view |
| `sun.azimuth_degrees` | float | finite | compass direction toward sun; 0 = +Z, 90 = +X |
| `sun.elevation_degrees` | float | -10..90 | angle above horizon |
| `sun.intensity` | float | 0..20 | sun radiance multiplier |
| `sun.color` | 3 floats | each 0..10 | linear RGB sun colour |

Direction to the sun is `normalize([cos(el)·sin(az), sin(el), cos(el)·cos(az)])` with radians converted from
degrees.

### Terrain

| Field | Type | Valid range | Default | Meaning |
| --- | --- | --- | --- | --- |
| `terrain.octaves` | integer | 1..10 | 6 | fBm octave count |
| `terrain.amplitude` | float | 0.1..500 | 28 (struct default) / 40 (sample) | world-unit height scale; height ∈ [-0.35·amp, 0.65·amp] |
| `terrain.base_frequency` | float | 0.0001..1 | 0.018 | base noise frequency (cycles per world unit) |
| `terrain.lacunarity` | float | 1.1..4 | 2.03 | frequency multiplier per octave |
| `terrain.gain` | float | 0.1..0.95 | 0.5 | amplitude multiplier per octave |
| `terrain.ridge_mix` | float | 0..1 | 0.55 | blend between smooth value noise and ridged (`1-|2n-1|`) |
| `terrain.warp` | float | 0..2 | 0.35 | domain-warp strength (0 disables warp lookups) |

Raw fBm and ridged values are normalized by the amplitude sum before mapping to height. Higher octaves run with
frequency `× lacunarity`, coordinates offset by `(+17.3, -9.1)` per octave.

### Atmosphere

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `atmosphere.fog_density` | float | 0..0.2 | fog optical density per world unit (0 disables fog) |
| `atmosphere.fog_height_falloff` | float | 0..1 | exponential reduction of density with `max(height, 0)` |
| `atmosphere.ambient` | float | 0..2 | ambient sky-light multiplier |
| `atmosphere.exposure` | float | 0.05..10 | exposure before ACES tone mapping |
| `atmosphere.sky_zenith` | 3 floats | each 0..10 | linear RGB sky at zenith |
| `atmosphere.sky_horizon` | 3 floats | each 0..10 | linear RGB sky at horizon (also fog base colour) |

### Water

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `water.enabled` | boolean | true/false | enables the flat reflective water plane and shoreline tint |
| `water.level` | float | -100..100 | world Y of the water plane |

### Execution

Execution fields are also part of the seed and its canonical id (they affect the result/time trade-off).

| Field | Type | Valid range | Meaning |
| --- | --- | --- | --- |
| `execution.backend` | string | `"gpu"` or `"cpu"` | default backend when CLI does not override `--backend` |
| `execution.max_steps` | integer | 8..1024 | maximum adaptive march iterations per pixel |
| `execution.shadow_steps` | integer | 0..128 | sun visibility samples (0 disables solar shadow marching) |
| `execution.samples` | integer | 1..16 (required in v2; absent in v1) | deterministic spatial AA samples per pixel (R2 jitter + per-pixel hash rotation); 1 = pixel centre, no AA |
| `execution.render_scale` | float | 0.25..2 | resolution multiplier applied to `resolution` (CLI `--scale` overrides) |

`execution.samples` renders `samples` jittered rays per pixel, accumulates linear radiance, divides by the sample
count, and applies exposure/tone mapping/gamma once after averaging. Sample offsets use the R2 low-discrepancy
sequence with a per-pixel Cranley–Patterson rotation from `hash1(pixel*2+1/2)`; sample 1 is the pixel centre so
`samples=1` matches the pre-AA image.

CLI `--width/--height` override the resolved pixel dimensions for one run; `--scale` overrides
`execution.render_scale`; `--samples` overrides `execution.samples`. The seed file itself is not modified by CLI
overrides, and overrides are reported separately from the seed id.

## Canonical serialization and seed identifier

`seed::canonicalJson(seed)` writes compact JSON with a fixed key order (the order in the example: format, version,
id, description, domain, seed, resolution, camera, sun, terrain, atmosphere, water, execution; inside execution:
backend, max_steps, shadow_steps, then `samples` only for version ≥ 2, then render_scale). Floats use the shortest
round-trip decimal representation via `std::to_chars` on the 32-bit float (`core::formatFloat`), with `-0`
normalized to `0`. Integral numbers print without a decimal point (`40`, `1`).

`seedId = SHA-256(canonicalJson bytes)` rendered as 64 lowercase hex digits. Because canonicalization normalizes
number spelling and spacing, `0.015` and `0.0150` describe the same seed and produce the same id. Because the
canonical form includes all domain, label, parameter and execution fields, changing any of them changes the id.
Two seeds with identical canonical JSON are identical processes. A v1 seed's canonical form omits `samples` and
keeps its original id; a v2 seed with otherwise identical content has a different id because its process includes
AA sample count.

`seed::prettyJson(seed)` is the same content pretty-printed for humans (used for `baseline.seed.json`,
`candidate_XX.seed.json`, `best.seed.json`). Parsing pretty JSON back yields the same canonical form and id; this
is covered by `seed-tests`.

`validate --canonical <seed.json>` prints the canonical serialization directly.

## Error behavior

`seedlab validate <file>` prints field-path errors on failure and exits non-zero. Errors include:

- JSON syntax problems with byte offsets (no trailing data, no duplicate object keys, strict escapes/numbers);
- missing required fields and unknown fields (path included);
- wrong types (`"octaves": 6.5` is not an integer; strings/booleans/numbers are checked strictly);
- range violations with the allowed range and the received value;
- unsupported `format`/`version`/`domain` or backend (`version` 1 and 2 are supported);
- `execution.samples` out of 1..16, missing in v2, or present in a v1 seed (unknown field for v1).

The CLI `render`/`benchmark`/`experiment`/`preview` commands refuse invalid seeds using the same loader.

## Versioning policy

- `version` identifies the semantic schema. Current version is `2`; legacy `1` seeds remain loadable.
- **v1 → v2:** adds `execution.samples` (1..16). A v1 seed has no samples field and loads as `samples = 1` (the
  pixel-centre sample), preserving its original single-sample result and its canonical v1 id. A v1 seed containing
  `samples` is rejected (unknown field for v1).
- **v2:** `execution.samples` is required and validated to 1..16; canonical JSON includes it.
- Adding, removing, renaming or changing the meaning/range of fields requires a version bump. Explicit loaders
  for prior versions must be kept or removed by a documented decision.
- Unknown fields are rejected so that a newer seed cannot be silently mis-executed by an older build.
- `docs/SEED_FORMAT.md`, `src/seed/seed.cpp`, `tests/seed_tests.cpp`, `seeds/` and the `VERSION`/`LEGACY_VERSION`
  constants change together.

## Extensibility notes

The seed is inspectable JSON during bootstrap for development convenience, but the architecture does not require
human readability permanently. Future representations may encode operations/dependencies as a canonical binary or
program graph; the invariant is a deterministic canonical byte representation from which the SHA-256 identifier is
computed and under which execution/reproducibility is recorded.
