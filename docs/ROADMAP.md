# SeedLab Roadmap

This document tracks milestones and future research directions. Each milestone must end with working code, tests,
measurements and updated docs. Do not skip the measurement foundation to chase visuals or autonomy.

## M0 — Initial bootstrap (complete)

Objective: establish the smallest reliable, reproducible, measurable foundation.

Delivered:

- Versioned `seedlab.seed` v1 JSON with strict validation, canonical serialization and SHA-256 seed id.
- Deterministic core (SHA-256, PCG hash/noise, PCG32 RNG) shared bit-identically between C++ and Slang.
- Procedural landscape generator: ridged fBm terrain, mountains/valleys, configurable sun, soft terrain shadows,
  sky gradient with sun disk/glow, height fog, snow/rock/grass shading and a flat reflective lake plane.
- GPU path: headless Vulkan 1.3 compute device + Slang SPIR-V full-screen ray-marched shader + PNG readback.
- CPU reference path implementing the same math, multi-threaded by row, deterministic across thread counts.
- CLI: `info`, `validate`, `render`, `benchmark`, `experiment`, optional `preview`.
- Benchmarking: wall time, Vulkan GPU timestamps, mean/median/p95/min/max, host/GPU memory, process VRAM via
  memory budget, throughput, determinism verification, JSON report.
- Experiment runner: deterministic candidate generation, baseline image comparison (MAE/RMSE/PSNR/hash),
  Pareto marking, score-based best selection, preservation of all candidates + best seed/image + `experiment.json`.
- CTest: 7 test executables including CPU-vs-GPU consistency checks and an AA quality check (expanded in M1).
- Documentation: README, AGENTS.md, architecture, roadmap, decisions, benchmarks, seed format, experiments.

Exit criteria verified: build passes, tests pass, seed loads/validates, GPU and CPU renders produce PNGs, results
are reproducible, measurements recorded, docs sufficient to continue.

## Track transversal - Física y matemáticas (fases 1–5: v4–v9)

Mapa de referencia (no es un checklist de "asignaturas": cada bloque entra solo cuando una operación/seed concreta
lo necesita, con CPU de referencia, GPU equivalente, tests de invariantes y benchmark):

| Área | Uso en SeedLab | Estado / prioridad |
| --- | --- | --- |
| Álgebra lineal y geometría | vectores, bases de cámara, normales, transformaciones | ya usado; base permanente |
| Cálculo vectorial (gradiente, divergencia, rotacional) | normales, gradiente del agua espectral, forzamiento espacial del viento, Lorentz `v×B` | parcial; alta para fluidos |
| EDO / EDP y métodos numéricos | integradores estables, paso fijo, CFL, convergencia, rejillas, Euler semi-implícito | **parcial**: shallow water v5/v6 con paso fijo y CFL; falta convergencia/refinamiento y modelos no lineales |
| Transformadas (Fourier) | espectro de olas, síntesis espectral, filtros | **hecho**: océano espectral v4 (suma de ondas) |
| Probabilidad / estadística | RNG determinista, métricas/benchmarks; falta incertidumbre | parcial; media-alta |
| Cinemática y mecánica clásica | cámara, órbitas, `time`, objetos con gravedad/drag/impacto | parcial; v6 cubre caída/colisión/splash |
| Dinámica de fluidos | agua plana procedural + océano espectral (puro `t`) + **shallow water 2D lineal v5/v6 (estado/paso fijo, forzamiento de viento/E)** | **hecho** fase 2 lineal; siguiente: no lineal/topografía/wet-dry |
| Ondas (propagación, interferencia) | olas direccionales con dispersión de profundidad finita (v4) + ecuación de aguas someras con forzamiento espacial (v5/v6) | **hecho** fases 1–2 |
| Termodinámica (difusión, convección, cambios de estado) | nubes volumétricas/evaporación/niebla térmica | diferido hasta caso de uso visual claro |
| Óptica (reflexión, refracción, Fresnel) | Fresnel, reflexión de cielo; **v7: refracción Snell del fondo, Beer-Lambert por profundidad, Fresnel Schlick, color por profundidad** | **hecho** base fase 3; falta caústicas/scattering y óptica atmosférica |
| Electromagnetismo | **campos efectivos E/B v6**: fuerza de Lorentz en objetos, Coulomb entre cargas, acoplamiento E al agua; gravedad/viento como campos efectivos estilizados | **hecho** fase 2c; ampliar solo con operación/seed concreta |
| Mundo procedural / operadores | **v8 slice 1**: `world.operations` declarativas (valle/río, volcán, nieve/glaciar, nubes densas/oscuras, lluvia/granizo/nieve + fuente de masa shallow); registro estricto y variante de shader `SEEDLAB_WORLD` | **hecho** slice 1 |
| Geometría / SDF-CSG | **v9 slice 2**: `world.geometry` (≤12): esfera, elipsoide, caja, prisma/pirámide/polygon n-gonal, toro, cápsula, hiperboloide, platónicos; union/subtract/intersect; sphere tracing + normales; `SEEDLAB_GEOMETRY` | **hecho** slice 2; falta rotaciones/transformaciones, CSG árbol, sombras proyectadas y cuevas 3D |

Fases:

- [x] **Fase 1 - Océano espectral (v4, puro `t`):** `water.model: "spectral"`, 1–16 olas direccionales,
      dispersión de profundidad finita, tabla de olas determinista en CPU + `StructuredBuffer<Wave>` en GPU,
      intersección de superficie desplazada, normales analíticas, CPU/GPU paridad (PSNR 63.13 dB), invariantes
      (`amplitude=0` ⇒ plano en `water.level` con gradiente nulo; altura acotada por `±amplitude`; evolución
      temporal determinista), benchmark y seed `swell.seed.json`.
- [x] **Fase 2 - Shallow water 2D determinista (v5):** `water.model: "shallow"`, rejilla C escalonada 16–256²,
      paso fijo `dt`, fronteras `periodic`/`closed`, damping, modos iniciales deterministas, CFL ≤ 0.7 validado;
      `shallowStep` CPU ↔ `shallow.simulate.spv` GPU (ping-pong de estado cacheado en `GpuRenderer`, replay por
      `floor(time/dt)`), intersección de superficie y normales analíticas; invariantes testeadas: equilibrio plano
      (`initial_amplitude=0` ⇒ plano y quieto), conservación de masa `Σeta` en periódico y cerrado, energía
      finita/estable, fuera de dominio cerrado plano; CPU/GPU a t=1 s (30 pasos) PSNR 63.50 dB; benchmark y seed
      `shallow.seed.json`. Modelo **lineal** (sin advección no lineal, topografía, wet/dry ni rompiente).
- [x] **Fase 2c - Modelo de campos efectivos unificados + objetos cargados (v6):** `fields` (gravedad, viento con
      rachas, E, B, drag, acoplamientos agua viento/E) y `objects` (hasta 8 esferas cargadas): relajación de viento
      espacialmente modulada (modo entero sin costura en periódico) aplicada a todas las caras → olas y masa
      conservada; fuerza eléctrica uniforme; objetos con Euler semi-implícito (gravedad, drag, Lorentz `E + v×B`,
      Coulomb suavizado por pares), impacto en la superficie con splash de media cero de un paso; render de esferas
      iluminadas (carga + cálida / − fría / neutra gris); CPU `shallow.cpp` ↔ GPU `objects.simulate.spv` +
      `shallow.simulate.spv` + `render` con binding 4; invariantes testeadas; CPU/GPU a t=3 s (90 pasos) PSNR
      63.33 dB; benchmark 9.71 ms wall / 94.88 MPix/s; seed `currents.seed.json` (+22.5 KiB exe, +30.6 KiB shaders).
      Documentado explícitamente como modelo computacional estilizado (gravedad/viento no son EM en física real).
- [ ] **Fase 2b - Shallow water no lineal / topografía / convergencia:** términos advectivos, fondo variable,
      límites húmedo/seco, test de convergencia al refinar rejilla/dt, posible checkpoint/replay de estado en una
      versión futura del seed.
- [x] **Fase 3 - Óptica del agua (base v7):** `water.optics` (enabled, absorption RGB por unidad de mundo, ior,
      fresnel F0) en seed v7 opt-in; refracción Snell del rayo de vista, segundo ray-march del terreno para el
      fondo, transmitancia Beer-Lambert `exp(−σ·dist)` mezclada con color profundo, Fresnel Schlick y especular;
      función `shadeWaterOptics` separada de `shadeWater` legacy para conservar hashes GPU bit-idénticos; CPU/GPU
      a t=3 s PSNR 63.13 dB; invariantes (disabled == v6, enabled difiere, parámetros afectan, determinismo);
      benchmark 19.29 ms wall (≈2× currents), seed `optics.seed.json`. Queda: caústicas, scattering/medio
      participante, reflexión total interna y scattering atmosférico.
- [ ] **Fase 4 - Termodinámica / volumétricos:** difusión de calor, convección, evaporación/nubes volumétricas
      cuando el coste esté medido y haya caso de uso.
- [ ] **Fase 5 - Electromagnetismo / mecánica de cuerpos (parcial v6):** base v6 con campos E/B efectivos,
      Lorentz/Coulomb, gravedad/viento/drag e impactos/splashes; ampliar (p. ej. colisiones rígidas, más partículas,
      visualización de campo) solo con un seed/dominio concreto y sin convertir SeedLab en un motor físico universal.
- [x] **Fase 4 / Slice 1 - Operaciones de mundo (v8):** `world.operations` declarativas (≤16): `terrain.valley`,
      `hydrology.river` (surco + humedad; el agua lo llena), `terrain.volcano` (cono + cráter), `material.snow`,
      `material.glacier`, `weather.clouds` (densidad/oscuridad), `weather.precipitation` (overlay pantalla
      lluvia/granizo/nieve + fuente uniforme de masa en shallow). Dos pipelines de shader: legacy
      `landscape.main.spv` intacto + `landscape_world.main.spv` (`-DSEEDLAB_WORLD=1`); binding 5 `WorldOp`;
      uniforms 352 B (`worldA/worldB`). Invariantes y CPU/GPU a t=3 s PSNR 63.01 dB; benchmark 26.25 ms wall /
      35.11 MPix/s; seed `world.seed.json`; hashes v1–v7 sin cambios.
- [x] **Slice 2 - Geometría SDF/CSG (v9):** `world.geometry` (≤12 formas): esfera, elipsoide, caja, prisma/
      pirámide/polygon n-gonal (3..32 lados), toro, cápsula, hiperboloide, tetraedro/octaedro/dodecaedro/
      icosaedro; combine union/subtract/intersect secuencial; SDF + sphere tracing 80 pasos en esfera envolvente,
      normales por diferencias centrales, sombreado Lambert+sombra+rim; tercer shader `landscape_geo.main.spv`
      (`-DSEEDLAB_GEOMETRY=1`); binding 6 `GeomShape`; uniforms 384 B; invariantes de 13 formas y CSG; CPU/GPU a
      t=3 s PSNR 63.03 dB; benchmark 32.96 ms wall / 27.96 MPix/s; seed `geometry.seed.json`; hashes v1–v8 intactos.
- [x] **Slice 3 (núcleo v10): cueva local 3D, bosque/copa, lava y erupción:** `terrain.cave` (cavidad elipsoidal
      que elimina el terreno y muestra pared oscura con reflexión/rim), `flora.forest` (copa procedural por
      valueNoise), `material.lava` (disco emisivo animado con halo térmico), `weather.eruption` (penacho cilíndrico
      volumétrico con glow y chispas); cuarta variante `landscape_next.main.spv` (`-DSEEDLAB_NEXT=1`); invariantes y CPU/GPU a t=3 s PSNR
      63.12 dB; benchmark 29.40 ms wall / 31.35 MPix/s; seed `volcano.seed.json`; hashes v1–v9 intactos.
- [ ] **Slice 3b - Ampliaciones:** cuevas multi-cavidad/túneles y volúmenes 3D, instancias de árboles con
      impostores/sombra, flujo de lava y partículas de erupción/ceniza, propagación de fuego, fases agua-nieve-hielo
      (temperatura/congelación/derretimiento), lluvia con impactos en shallow, ríos por flujo; rotaciones/transformaciones
      y árboles CSG en geometría; solo con invariantes y benchmark.

Regla de diseño: los modelos con estado (PDE/partículas) deben reproducirse con `seed + dt fijo + pasos +
condiciones iniciales/frontera`; el `preview` no debe usar `dt` variable del reloj de pared para simulación con
estado (usar pasos fijos/substeps). Los modelos analíticos puros de `t` (como el océano espectral) siguen siendo la
opción preferida cuando la física requerida puede expresarse de forma cerrada.


## M1 — Rendering fidelity and robustness (in progress)

Goal: make the landscape result visibly solid and portable before expanding the seed/optimization complexity.

Status (2026-12-17):

- [x] Validation-layer pass (`--validate`, including synchronization validation) completed on the sample seed.
- [x] CPU reference vs GPU shader agreement test in CTest; preview smoke test.
- [x] Built-in preview HUD (bitmap font, no external dependency): slim English single-line bar (20 px), left-aligned
      status and right-aligned key hints, show/hide via `H`/`Tab`, no last-key echo; `play` alias, `--no-hud`,
      `--fullscreen`, `--no-vsync`, `[`/`]` playback speed, `F` fullscreen, compact terminal launch output
      (+~5 KiB exe, `hud-tests`).
- [x] Project roadmap/benchmark/decision docs established.
- [x] Deterministic spatial anti-aliasing with CPU/GPU parity: `execution.samples` 1..16 (seed format **v2**,
      v1 seeds load at samples=1 with original canonical bytes/id), `--samples` override, R2 jitter + per-pixel
      hash rotation, linear accumulation before tone mapping; `samples=1` output hash unchanged from M0.
- Measurements recorded: 720p RTX 2060 SUPER, samples 1 → 4: GPU wall 4.64 → 18.87 ms (~4.07×), 198.8 → 48.8
      MPix/s; backend-check 4 samples: MAE 0.0288/255, PSNR 63.29 dB; experiment rerun updated. See
      `docs/BENCHMARKS.md` / `docs/EXPERIMENTS.md`.
- [x] Objective AA quality metric against a 16-sample reference: CTest `aa-quality-check` at 96×54 (CPU) —
      samples 1/2/4/8: MAE 3.103/2.306/1.336/0.725 per 255, PSNR 30.85/33.80/38.11/42.96 dB, monotonically
      decreasing and deterministic; not a perceptual metric yet.
- [x] Temporal evolution / animation controls: seed v3 `animation` (duration, fps, camera orbit sway, water
      speed), `clouds` layer and deterministic world time `--time`; `seedlab video` (ffmpeg/libx264 MP4) and live
      animated `preview` (Space pause). Coast sample (`seeds/coast.seed.json`) shows mountains + ocean + sun +
      clouds + auto ecosystem. Not temporal AA/motion blur yet.
- [x] Clouds, ocean-style water, deterministic auto ecosystem palettes; candidate generation explores
      `execution.samples` alongside march/shadow/octave knobs (see `docs/EXPERIMENTS.md`).
- [ ] Linux build and run: verify CMake/GCC/Clang/SDL3/Slang on Linux; document distro packages and differences.
- [ ] AMD/Intel GPU smoke test if hardware becomes available; CPU SIMD (e.g. 4-wide row math) experiment and record
      speedup vs scalar reference (keep bit-level agreement or document tolerance).
- [ ] Improve remaining visible artifacts found in review (e.g. crest skipping at grazing angles, shadow banding)
      only if measured.
- [x] v7 opt-in water optics: Beer-Lambert absorption, Snell refraction/seabed march, Schlick Fresnel, depth-tinted
      water (`shadeWaterOptics` separate from legacy `shadeWater`; legacy v1–v6 hashes bit-identical); seed
      `optics.seed.json`, CPU/GPU PSNR 63.13 dB, benchmark recorded (~2× cost when enabled).
- [ ] Perceptual/structural quality metrics beyond pixel error; validate with a small reference set.
- [ ] Temporal AA/motion blur, optional audio track for video, richer cloud layers (only if measured/needed).

Exit: updated `landscape.png` accepted visually, cross-backend tolerance and determinism preserved, benchmark
before/after recorded in `docs/BENCHMARKS.md`, seed format/docs updated.

## M2 — Richer procedural domain (within the landscape domain)

Goal: broaden expressive range without architectural rewrites.

- More procedural operations with CPU/GPU parity: e.g. terraced plateaus, directional ridges, flat-shaded strata,
  river/lake carving via analytic masks, atmospheric scattering approximation, cloud layer (analytic or simple
  ray-marched noise) only after a use case is defined.
- Seed composition: multiple operations in a small ordered program (e.g. height = fbm -> warp -> terrace) with
  versioned operation list; keep v1 seeds loading (bump format version if needed and migrate old seeds).
- Parameter exploration beyond execution knobs: deterministic synthesis candidate generation over visual
  parameters with objective-relative metrics (target image, structural similarity or user-selected objectives).
- Visual quality metrics: add structural/edge or luminance/contrast metrics alongside MAE/RMSE/PSNR; validate they
  discriminate what humans see (with a small reference set).
- Energy proxy research: investigate best-effort measurement paths (vendor APIs such as NVML/RAPL are optional and
  platform-specific; keep unmeasured when unavailable; do not fake numbers).

Exit: new operations covered by tests and cross-backend check; v1 seeds still load or are cleanly migrated; new
metrics recorded with raw values and rationale.

## M3 — Seed as an executable computational process

Goal: move from "parameters + fixed renderer" to seeds that describe the computation itself.

- Seed schema for operations/dependencies: ordered procedural graph/AST with deterministic evaluation, parameter
  references, a small standard operation set and versioned semantics.
- Portable seed representation: canonical JSON for development, defined canonical binary encoding for compact seeds
  and size measurement; exact float semantics documented; seed-size objective becomes measurable.
- Specialized implementations: allow a seed to carry an optimized variant/implementation reference and validate
  equivalence against a reference computation within tolerance (this is the basis for candidate acceptance).
- CPU interpreter for the operation program (reference) and GPU lowering/compilation path (Slang/SPIR-V generation
  or a compute interpreter); keep both within the same seed semantics.
- Reproducibility manifest: record seed id, canonical bytes size, shader/binary hash, backend, driver, resolution,
  image hash, tolerances and environment in every render/experiment record.

Exit: a seed can define a small computation program (not only fixed landscape parameters), CPU reference and GPU
execute it, tests validate semantics and tolerance, size/time/memory recorded.

## M4 — Optimization loop without a mandatory LLM

Goal: automated search over seeds/implementations with correctness gates and multi-objective records.

- Candidate transformation framework: mutate numeric parameters, restructure operation graphs, try execution knobs
  and implementation variants; deterministic experiment seeds and unique candidate ids.
- Correctness gate: accept a candidate only if its output matches the specified result within a declared tolerance
  or satisfies declared constraints; record failure reasons.
- Search policies: grid/random over parameters, local search, evolutionary or bandit-style selection over the
  Pareto frontier; keep policies external/pluggable (not baked into seed execution).
- Multi-objective archive: preserve Pareto-optimal candidates with full measurements (time, memory, GPU resources,
  seed size, fidelity, determinism, portability, energy when measurable); selection policy is explicit and
  re-runnable from records.
- Experiment report format v2 with before/after comparisons, objective definitions, budgets and acceptance gates.
- Optional external AI agent integration at the boundary: agents may propose seeds/patches through files/CLI, but
  runtime execution, validation and measurement never require an LLM.

Exit: experiment runs automatically produce a Pareto archive over multiple objectives, preserve best/interesting
candidates, and can be re-evaluated from recorded artifacts alone.

## M5 — Multi-domain synthesis platform

Goal: validate that SeedLab is a general computational synthesis substrate, not only a landscape renderer.

- Additional experimental domains (e.g. abstract fractal/mathematical structures, procedural audio-reactive or
  animation systems, texture/material synthesis) with their own seed sections, synthesis operations, objective
  metrics and backends as needed.
- Domain registry/versioning in the seed format and CLI selection; avoid a universal language or universal physics
  system.
- Cross-domain benchmark/experiment methodology and documentation; comparative case studies showing discovered
  better processes.

Exit: at least one non-landscape domain shares the seed/execution/measurement/optimization infrastructure without
forking the core or duplicating the optimization layer.

## Non-goals / guardrails

- Not an Unreal/Unity/Godot alternative, editor, dashboard or content generator.
- No mandatory CUDA, LLM, cloud service or heavyweight framework.
- No speculative universality before a working use case; no features without measurement and tests.
- Do not optimize blindly: record baseline numbers and trade-offs before and after.
