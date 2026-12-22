# Handoff para Claude Code / futuros agentes

Hola. Este repositorio es **SeedLab v0.1.0**: un sistema experimental de síntesis procedural donde el objeto central
es un **seed** versionado que describe un proceso computacional capaz de producir un resultado visual. Es a la vez
un laboratorio de render y un banco de medición para optimización multi-objetivo futura.

## Antes de tocar nada

**Guía de tareas activa:** [`docs/plans/synthesis-engine/TASK_GUIDE.md`](plans/synthesis-engine/TASK_GUIDE.md)
con `IMPLEMENTATION_PLAN.md` y `REPOSITORY_BASELINE.md` en la misma carpeta. El estado real del checkout manda; el
trabajo de renderer (nubes/TAA) y 64K sigue como carril separado.

Lee, en este orden: `README.md`, `AGENTS.md`, `docs/ARCHITECTURE.md`, `docs/DECISIONS.md`, `docs/SEED_FORMAT.md`,
`docs/BENCHMARKS.md`, `docs/EXPERIMENTS.md`, `docs/ROADMAP.md` y `docs/RESEARCH.md` (referencias open-source y
licencias; revisar antes de adoptar algoritmos externos).

- **CFL de agua poco profunda (2026-12-22, D44)**: auditado y descartado el recorte automático de `dt`: ningún
  espacio de mutación ni el cruce cambian profundidad, gravedad, dominio o grid, y la autoría con IA ya se repara
  con el error de CFL de `validateSeed`. Sin cambios de código; reabrir solo si se añade una mutación de esos campos.
- **Synthesis Engine Fase 3, primer paso IA (2026-12-22, D43)**: `--proposer ai` requiere `--provider`
  aprobado (DeepSeek V4.1 Flash 1214 o Claude Sonnet 5.5) y reutiliza `authorSeed` + `HttpTransport`, reparación
  v13 estricta, sidecar de provenance (`authoring: llm`, `proposer: ai`) y salida `synthesis.json`/Pareto. El
  prompt de sistema añade un catálogo estático de operadores YA REGISTRADOS (`world.operations`: 11 kinds;
  `world.geometry`: 13 primitivas, combine union/subtract/intersect y transformaciones v12; modelos de agua y
  ecosistemas) y prohíbe nombres/campos desconocidos, código o scripts. `--min-difference` aplica también a `ai`
  contra hijos aceptados anteriores (sin redibujar: propuesta demasiado parecida = `proposal_failed`, llamadas al
  provider acotadas). `--proposer procedural --provider ...` sigue siendo la ruta LLM genérica; no hay cambios de
  seed v13, shaders, runtime ni llamadas IA en render/benchmark/preview. Tests `synthesis-engine-tests` con
  transporte falso (sin red/claves); 25/25 CTest Windows, 21 tests GPU ejecutados y en verde. Pendiente de Fase 3:
  variantes de algoritmos/kernels generados con compilación y validación aisladas (no ejecutar código libre en el
  proceso principal).
- **Synthesis Engine Fase 3, primer paso (2026-12-21, D42)**: `src/synthesis/difference.{hpp,cpp}` mide la
  diferencia visible (fracción de píxeles que cambian >24/255 en render CPU 96×54) contra padres e hijos previos;
  `--min-difference F|default` redibuja los parecidos (crossover 0.05, world 0.003, umbrales juzgados a ojo; ver
  `docs/SYNTHESIS_ENGINE.md`). Sin la opción los hijos son los de 2c. `--proposer ai` (D43) añade propuestas de
  combinaciones de operadores ya registrados vía provider aprobado y transporte falso en tests. Queda de Fase 3:
  variantes de algoritmos/kernels con compilación y validación aisladas (no empezado).
- **Synthesis Engine Fase 2c (2026-12-21, D41)**: `src/synthesis/breed.{hpp,cpp}` añade `--mutation-space world`
  (cambios en `world.operations`/geometría) y `--proposer crossover --base-seed A --partner-seed B` con
  `--mutations N`; hijos validados con carga estricta, provenance con padres y `changes` exactos, hoja de contactos
  con los dos padres. Seeds nuevas `seeds/dna_isle.seed.json` y `seeds/dna_peaks.seed.json`; comando demo en
  `docs/SYNTHESIS_ENGINE.md`. 25/25 CTest Windows, hashes previos idénticos, 56 hijos con paridad CPU/GPU. CI Linux
  pendiente. Límites: validez estructural (algún cambio puede no verse), crossover de una sola ronda, Fase 3 sin
  empezar. Si `build/` falla por caché de la ruta antigua `reality-engine`, usar `pwsh build.ps1 -Clean`.
- **Synthesis Loop v0.5 / Fase 2b (2026-12-20, D40)**: `explore` añade `MutationSpace` (`execution|visual|mixed`)
  y `generateMutationCandidates`; legacy `generateCandidates` sigue intacto para `experiment`/D39 `execution`.
  `visual` muta un solo knob acotado (terreno: amplitud/base_frequency/ridge_mix/warp; sol: elevación/azimut/
  intensidad; atmósfera: fog_density/fog_height_falloff/ambient/exposure; nubes coverage/opacity si están activas;
  amplitud spectral/shallow si aplica), clamp a rangos válidos, descarta no-ops y deduplica; `mixed` alterna
  intentos ejecución/visual. CLI `--mutation-space`; `GoalSpec.mutationSpace`. `--rounds 2` ahora permitido con
  mutations sin provider: round 2 elige padres deterministas de round 1 por factibilidad/Pareto local (fallbacks:
  factibles, renderizadas, base), cicla padres por slot y deriva seeds de mutación; `rounds[].parent_seeds`,
  `authoring.parent_seed_id/parent_label` y provenance registran la ascendencia; `base_seed_id` sigue siendo la base
  original; sin feedback LLM (`feedback_included=false`). Evaluación/Pareto/archivo/`seeds/`/`experiment` intactos.
  Tests ampliados en `optimization-tests` y `synthesis-engine-tests` (~3,38 s); **25/25 CTest Windows**; CI Linux
  D39 quedó verde 24/24 (nuevo pendiente). Smokes: CPU 64×36 visual 2×2 rondas (round 1 base_frequency=0.01569989
  MAR 0.01642 / ridge_mix=0.62 MAE 0.00693 Pareto; round 2 padre candidate-01: warp=0.3 MAE 0.01512 Pareto,
  sun.intensity=1.495264 MAE 0.01494; sheet 132×76) y GPU RTX 2060 SUPER 320×180 mixed 2×2 rondas (round 1
  ejecución `96/16/5/2` wall/GPU 2.568/1.959 ms MAE 0.00344 Pareto + visual base_frequency=0.009419934 MAE
  0.02096; round 2 padre candidate-00: `192/16/4/2` 3.268/2.509 ms MAE 0.00573 y `80/0/4/4` 4.170/3.521 ms MAE
  0.00655; Pareto candidate-00; sheet 644×364). Sin LLM real; límites: mutación visual de un knob, sin parámetros
  de ops/geometría (Fase 2c), sin energía/juez de visión.
- **Synthesis Loop v0.5 / Fase 2a (2026-12-20, D39)**: `synthesize` añade proposer offline determinista de
  mutaciones (`--proposer mutations --base-seed PATH`, usando `explore::generateCandidates` con 4 knobs de
  ejecución; `--seed N` fija la secuencia). `GoalSpec` gana `proposer`/`baseSeedPath`; la seed base debe ser v13
  estricta, se valida antes de crear salida, se archiva como `base.seed.json` y **no** es referencia visual
  implícita (pasar también `--reference-seed`). Se rechaza combinar mutations con provider o rounds>1. Provenance
  y `synthesis.json` registran `authoring=mutation`, provider `mutations`, model `generateCandidates`, la mutación
  exacta y `base_seed_id`; top-level `goal.proposer`, `goal.base_seed_file` y `base {seed_id, seed_file}`. La
  evaluación/constraints/Pareto siguen siendo D38; sin cambios en renderer, seeds, `experiment` ni fórmula.
  `synthesis-engine-tests` ampliado (validación de proposer/base, archivo base, determinismo de mutaciones/seed
  ids/imágenes, Pareto de un objetivo vs referencia, base no-referencia): **25/25 CTest Windows** (~2,27 s); CI
  Linux de D38 quedó verde 24/24; nuevo CI pendiente. Smokes: CPU 64×36 base/ref generada `volcanic-coast` seed 3
  (`3d41cb16…`), `--seed 123`, 3 variantes: mutaciones `96/16/5/2`, `96/6/7/2`, `48/16/6/8`, wall
  27.219/27.949/28.454 ms, MAE 0.00346/0.00283/0.00907, SSIM 0.9847/0.9850/0.9528, Pareto candidate-00/01;
  GPU RTX 2060 SUPER 320×180: wall/GPU 3.233/2.578, 2.550/2.170, 7.711/6.882 ms; MAE 0.00344/0.00270/0.00463;
  SSIM 0.9760/0.9810/0.9720; Pareto candidate-01; sheet 200×36 / 968×180. Sin LLM real; límites: solo 4 knobs de
  ejecución, sin selección guiada/parámetros visuales (Fase 2b) ni Fase 3; sin energía/juez de visión.
- **Synthesis Loop v0 (2026-12-20, D38)**: guía de tareas en `docs/plans/synthesis-engine/` (`TASK_GUIDE.md`,
  `IMPLEMENTATION_PLAN.md`, `REPOSITORY_BASELINE.md`, `README.md`); nueva API `GoalSpec` v1 + `runSynthesis`
  (`src/synthesis/synthesize.{hpp,cpp}`, en `seedlab_gpu` porque usa `Session`) y CLI `seedlab synthesize`.
  Proposer offline determinista (`generateSeed`, sin clave/red) u opcional LLM (`authorSeed`+`HttpTransport`
  inyectable; CLI `curlTransport`); máximo 8 variantes × 2 rondas = 16 candidatos, prompt ≤16.384 chars, llamadas
  secuenciales; cada seed pasa `validateSeed` v13 antes del renderer. Medición estilo `experiment` (wall/GPU
  válidos, 2 renders de determinismo); referencia opcional `--reference-seed` v13 renderizada y archivada para
  MAE/SSIM/edge_mae; sin referencia no inventa métrica semántica. Constraints `max_wall_ms`/`max_gpu_ms` →
  `feasible`/`infeasible`/`unverified` (GPU ausente = `unavailable`, nunca `pass`); objetivos `wall_ms/gpu_ms/mae/
  ssim/edge_mae` con Pareto solo sobre factibles con valores completos; sin score universal ni ganador automático.
  Ronda 2 opcional (requiere provider) añade resumen estructurado al prompt y lo registra; archivo autocontenido
  `candidate_*.seed.json/.png/.provenance.json`, `reference.*`, `sheet.png`, `synthesis.json` (`seedlab.synthesis`
  v1), nunca escribe `seeds/`. `synthesis-engine-tests` cubre validación, offline+determinismo, referencia/Pareto,
  constraints/unverified, feedback 2 rondas, reparación y fallo de propuesta con transporte falso en CPU; 25/25
  CTest Windows; smoke CPU 64×36 (MAE 0 / 0.05699, sheet 132×36) y GPU RTX 2060 SUPER 320×180 (candidate-00
  1.109 ms wall / 0.948 ms GPU / MAE 0 / SSIM 1 / edge 0; candidate-01 1.793 ms / 1.174 ms / MAE 0.06007 /
  SSIM 0.6914 / edge 0.01530; Pareto candidate-00; sheet 644×180). Sin llamadas LLM reales (sin claves); límites:
  sin energía en constraints, sin juez de visión, máximo 16 candidatos, fases 2–3 pendientes. Docs:
  `docs/SYNTHESIS_ENGINE.md`, D38, `docs/EXPERIMENTS.md` separado de `experiment` (fórmula intacta).
- **64K Intro polish (2026-12-20, D37)**: `shaders/intro64k.slang` añade agua con reflejos de terreno/espuma,
  nubes por capas, lava contenida, pluma volcánica volumétrica, halo neón aditivo y dither; `[noinline]` en
  helpers pesados reduce SPIR-V crudo 142 KB→65,144 / empaquetado 20,696; `intro64k/main.cpp` añade audio
  procedural con `winmm.dll` dinámico (bucle estéreo 8 s 44.1 kHz 16-bit 120 BPM Am-F-C-G: pad, bajo, arp,
  bombo/caja/hat y eco; síntesis 32 ms al arrancar, dos buffers de 4 s reencolados; fallo de audio no fatal).
  **Binario 36,352 / 65,536 bytes** (55.5%; 29,184 libres; -3,584 B / -9.0% vs D36): 20,696 SPIR-V empaquetado +
  15,656 runtime/PE/audio; render 2.70 ms submit→idle (300 frames, 960×540, `IMMEDIATE` temporal, RTX 2060
  SUPER); smoke visual 3 s/10 s con capturas distintas y audio verificado con instrumentación temporal
  (`waveOutOpen=0`, posición 146,321 muestras; 12 s cruza el bucle); CTest 24/24 Windows (23/23 Linux); límites:
  sin otra GPU/vendor, sin mute/volumen/selección de dispositivo, escena fija.
- **64K Intro (2026-12-20, D36)**: decisión de dueño por **64K Intro** (no PC Demo). Nuevo target independiente
  `seedlab64k` (`intro64k/main.cpp`, `shaders/intro64k.slang`, `intro64k/shader_data.inc` generado por
  `scripts/pack-intro64k.py`), solo Windows x64 MSVC, sin CRT/SDL/seed, ventana Win32 960×540, Vulkan dinámico
  (`vulkan-1.dll`), UBO 16 B, shader compute compacto con deflate crudo embebido e inflate propio. Escena fija
  animada: isla volcánica fBm, mar ray-march con sombras, agua/cielo/nubes, cráter con lava y 3 anillos neón
  orbitando; cámara orbitando. **Tamaño 39,936 / 65,536 bytes** (60.9%; 26,683 SPIR-V empaquetado + 13,253
  runtime/PE; SPIR-V crudo 90,380), sin packer externo. CTest `intro64k-size`; 24/24 en Windows (23/23 Linux,
  target omitido); smoke visual con ventana `SeedLab 64K` y captura OK; `scripts/package.ps1` incluye el exe y
  `SeedLab-64K.cmd`; `intro64k/README.md` documenta regeneración y límites.
- **Métricas perceptuales (2026-12-20)**: `ImageMetrics` añade `ssim` (SSIM media RGB, ventanas 8×8 stride 4,
  C1/C2 0.0001/0.0009, 1 exacto en idénticas) y `edgeMeanAbsError` (error medio de magnitud de gradiente central
  por canal RGB, 0 en idénticas). `experiment.json`/tabla CLI añaden `ssim` y `edge_mae`; `aa-quality-check` los
  imprime y exige monotonía (SSIM 0.9466/0.9682/0.9884/0.9960, edge 2.63999/1.87700/1.12259/0.62382 /255 para
  1/2/4/8 muestras); tests en `optimization-tests`; coste CPU ~70–80 ms por par 1280×720 (experimento de 8
  candidatos +~0.5–0.7 s); score/frontera siguen con MAE/tiempo; 23/23 CTest; sin cambios de shader/runtime.
- **Caché de terreno y motivos nuevos (2026-12-20)**: seed v13 añade `execution.terrain_cache` obligatorio
  (booleano; v1-v12 cargan sin campo/false y conservan bytes/ids/píxeles). `true` usa rejilla 1024² estática
  (terreno+world ops, sin delta de erosión) en binding 7, 4 MiB host-visible perezosa reutilizada por
  `canonicalJson(seed)`, muestra bilineal CPU/GPU con fallback analítico, y `landscape_fast.main.spv`
  (`WORLD+GEOMETRY+NEXT+HEIGHT_CACHE`); `SceneUniforms` 400 B (legacy 384 B). Seeds nuevas
  `seeds/archipelago_cached.seed.json` (`428bf8db…`) y `seeds/glacier_cached.seed.json` (`675eb60d…`); generador
  emite v13 cache true. A/B 3 runs alternas: archipelago 35.95→9.99 ms (-72%), 5.126→1.182 J/frame (-77%);
  glacier 35.52→9.77 ms, 4.710→1.147 J/frame; cache ~24 ms una vez; fidelidad MAE 2.10/1.01/255; paridad
  `backend-cpu-gpu-archipelago-cached` 0.0334/255 62.89 dB y `glacier-cached` 0.0306/255 63.27 dB; 23/23 CTest;
  15 hashes v1-v12 recheckeados intactos. Perfilado: óptica off -59%, 1 AA -55%, octaves 3 -29%, max_steps 64
  -30%, sombras off -12%, nubes off -8%. Rechazado `next` sin geometría (sin mejora, 1-8 píxeles distintos).
- **Contact sheet y selector de seeds (2026-12-19)**: `seedlab generate --sheet FILE.png` renderiza las variantes
  generadas (procedurales o LLM) en una rejilla PNG (`src/cli/sheet.hpp`, tiles 320x180, 4 px de separación, barra
  de etiqueta con la fuente HUD, default 3 columnas, `--sheet-columns 1..16`, `--time` default 3.0 s, `--backend
  gpu|cpu`, `--shaders`, `--validate`; con `--sheet` y sin `--output` los seeds van a `generated/`). `seedlab
  preview`/`play` acepta uno o varios ficheros y/o directorios de `*.seed.json` (orden alfabético), arranca en el
  primero y `PGUP/PGDN` o `B/N` cambian de seed (reinicia tiempo/play; `R` resetea la seed cargada actual; HUD/título
  muestran `i/N fichero` y la ayuda F1/? se actualiza). `hud-tests` cubre rejilla/huecos/copiado/etiquetas/truncado
  y clamping de columnas; 21/21 CTest; smoke: sheet GPU 6 tiles 968x364 en 688.5 ms, CPU 1 tile 223.0 ms, preview
  con 3 seeds y con `seeds/` (15 cargadas). Sin cambios de seed format, shaders ni runtime.
- **Galería y motivos nuevos (2026-12-19)**: `seedlab generate` añade `archipelago`, `glacier`, `canyon` y
  reelabora `undersea-cave` (cueva más baja/grande visible bajo óptica clara); seeds de galería dedicadas
  `seeds/undersea_cave.seed.json` (`45d4cfdd…`), `seeds/archipelago.seed.json` (`c6d7e96e…`),
  `seeds/glacier.seed.json` (`229e5e39…`), `seeds/canyon.seed.json` (`57d56cda…`), v12 estrictas con hashes t=3 en
  README/BENCHMARKS; `package.ps1` las renderiza a t=3; tests `backend-cpu-gpu-undersea-cave/archipelago/glacier/
  canyon` (MAE 0.0305–0.0337/255, PSNR 62.86–63.29 dB), `seed-tests` sobre 6 motivos y features de galería;
  21/21 CTest; benchmarks 26.6–35.7 ms / 3.50–4.72 J/frame; hashes legacy v1–v12 intactos.
- **Adaptadores LLM opcionales (2026-12-19)**: `seedlab generate --list-providers` y `--prompt TEXT --provider
  deepseek|claude [--seed N] [--variants K] [--attempts N] [--output PATH]` (D31). `src/synthesis/authoring.*`
  solo permite DeepSeek V4.1 Flash 1214 y Claude Sonnet 5.5; pide un seed JSON v12 estricto, extrae/desenvuelve el
  objeto, valida con `loadSeedString` y reintenta con los errores de validación como feedback (default 3 intentos,
  1..16); sin fallback silencioso. Transporte inyectable en tests; CLI usa `curl` externo opcional con la clave en
  variable de entorno (`DEEPSEEK_API_KEY`/`ANTHROPIC_API_KEY`) pasada por config temporal (no argv/logs), `--motif`
  y `--prompt` excluyentes. Escribe sidecar determinista `<seed>.provenance.json` (`seedlab.provenance` v1: prompt,
  provider, model, api_model, seed, variant, attempts, repaired, seed_id). Seed format/hashes v1-v12 intactos;
  `seed-tests` cubre proveedores, requests, parsing, reparación, provenance y clave ausente; 17/17 CTest. Smoke
  offline con `curl` falso OK; sin llamada real a proveedor (sin clave). Runtime sin LLM ni cambios.
- **Generador de motivos (2026-12-18)**: `seedlab generate --list-motifs` (volcanic-coast, rings-storm,
  undersea-cave), `--motif`, `--seed`, `--variants K`, `--output`; determinista (mismo seed/variante = mismo id),
  seeds v12 validados, variantes distintas; tests en seed-tests; paridad de `undersea-cave` generado 0.0326/255
  63.01 dB. Adaptadores LLM implementados en D31.
- **Geometria animada v12 (2026-12-18)**: transformaciones por forma (`rotation`, `spin`, `orbit_center`,
  `orbit_radius`, `orbit_speed`, `orbit_phase`), `GeomShape` GPU a 96 B, bounds con orbita, `geometrySdf` CPU/GPU
  espejo; seed `seeds/rings_rain.seed.json` (6 toros orbitando/spin en lluvia, id `00973b92...`, hash t=2
  `8c22a382...`), test `backend-cpu-gpu-rings` (MAE 0.0297, PSNR 63.40 dB), benchmark ~28.8 ms / 3.90 J/frame.
  17/17 CTest; hashes v1-v11 intactos. Cueva submarina bajo optica sigue pendiente.
- **Erosion v11 (2026-12-18)**: seed v11 añade `water.erosion` (obligatorio v11, sólo shallow) y campos
  `height/sediment` en `SimCell` (32 B/celda) con advección upwind de sedimento, erosión/deposición por
  `capacity*speed*depth*(1+2*slope)`, conservación `height+sediment`, `|height|<=max_delta`, acoplamiento
  bidireccional con superficie efectiva `eta+height` en el momento y muestreo nearest-cell del delta en render.
  Seed `seeds/erosion.seed.json` con `max_steps=128` (A/B: -17% tiempo, -15% J/frame, MAE visual 0.29/255 vs 256):
  id `f5b31af41ca185d2f32990429d4afff033fc1c3f9ec179d508a35fe0b0aa4ed0`, hash t=3
  `5ecfb002f26935a161c222ca180a24bee40242321ef979ee2f906f53826a1ab8`; test `backend-cpu-gpu-erosion`
  (MAE 0.0327, PSNR 62.97 dB); 16/16 CTest; hashes legacy/v10 recheckeados intactos.
- **CI/portabilidad (2026-12-18)**: `.github/workflows/ci.yml` (Windows `build.ps1` + Ubuntu 24.04 con
  `scripts/bootstrap.sh`) y build Linux/WSL2 verificado en Ubuntu 26.04 con GCC 15, CMake+Ninja y 15/15 tests
  pasando (Vulkan software `llvmpipe`; los tests GPU también corren ahí). En runners sin GPU los
  `backend-cpu-gpu-*` devuelven 77 y CTest los marca skipped. Pase de optimización bit-exacta (D26): reutilización
  de base hash en `valueNoise`, sombras sólo con `ndl>0`, corte `exp()` con `d²>=80` en ops de mundo; ~1–4% menos
  tiempo y ~0–2% menos J/frame con hashes idénticos (unroll de 6 octavas probado y revertido por register spills).
  `benchmark` mide energía GPU opcional vía NVML
  (D25): `volcano` v10 ~149 W / 4.42 J/frame; `landscape` 4AA ~157 W / 2.99 J/frame (RTX 2060 SUPER, incluye
  consumo en reposo de la placa; se omite en dispositivos Vulkan software).

## Estado actual

- Consulta `git log -1` para el último commit. Hitos recientes: bootstrap v1/v2 con AA, v3 con animación, nubes,
  océano plano, ecosistemas, vídeo y preview en directo; caché de herramientas fuera del repo; **v4 con océano
  espectral (suma de olas + dispersión)** y track de física/matemáticas en el roadmap.
- Stack: C++23, CMake + Ninja, Slang → SPIR-V 1.5, Vulkan 1.3 compute vía volk, SDL3 solo para `preview`; sin
  CUDA ni motor externo. Verificado en Windows 11 con MSVC 19.52 / Visual Studio 2026, CMake 4.4.4, Slang 2026.24.1,
  RTX 2060 SUPER (driver NVIDIA 621.47).
- Render GPU + referencia CPU con la misma matemática (hash PCG, value noise, fBm, ray-march adaptativo, sombras
  solares suaves, cielo/nubes, agua plana con rizos, agua espectral v4, shallow water 2D v5 con estado/paso fijo,
  campos efectivos unificados + objetos cargados con Lorentz/Coulomb/splash v6, óptica del agua v7 con
  refracción/Beer-Lambert/Fresnel, operaciones de mundo v8 con terreno/hidrología/materiales/clima, geometría
  SDF/CSG v9 con 13 formas y combinaciones, slice 3 v10 con cueva 3D local, copa de bosque, lava emisiva y
  erupción, paletas de ecosistema, AA espacial R2).
- **25/25 tests CTest pasan (Windows; 24/24 en Linux CI sin el target 64K):**
  - `backend-cpu-gpu-match` (lago v2, 4 muestras): MAE 0.0288/255, RMSE 0.1746/255, PSNR 63.29 dB.
  - `backend-cpu-gpu-coast` (costa v3 con nubes/agua plana/ecosistema auto): MAE 0.0312/255, RMSE 0.1768/255,
    PSNR 63.18 dB.
  - `backend-cpu-gpu-swell` (swell v4 con océano espectral): MAE 0.0316/255, RMSE 0.1779/255, PSNR 63.13 dB.
  - `backend-cpu-gpu-shallow` (shallow v5 a t=1 s, 30 pasos): MAE 0.0290/255, RMSE 0.1704/255, PSNR 63.50 dB.
  - `backend-cpu-gpu-currents` (currents v6 a t=3 s, 90 pasos con objetos/splash/render): MAE 0.0302/255,
    RMSE 0.1739/255, PSNR 63.33 dB.
  - `backend-cpu-gpu-optics` (optics v7 a t=3 s, 90 pasos con óptica del agua): MAE 0.0316/255, RMSE 0.1778/255,
    PSNR 63.13 dB.
  - `backend-cpu-gpu-world` (world v8 a t=3 s, 90 pasos con terreno/materiales/nubes/lluvia/óptica):
    MAE 0.0322/255, RMSE 0.1803/255, PSNR 63.01 dB.
  - `backend-cpu-gpu-geometry` (geometry v9 a t=3 s, 90 pasos con 10 formas SDF/CSG): MAE 0.0323/255,
    RMSE 0.1798/255, PSNR 63.03 dB.
  - `backend-cpu-gpu-volcano` (volcano v10 a t=3 s, 90 pasos con cueva/bosque/lava/erupción): MAE 0.0317/255,
    RMSE 0.1781/255, PSNR 63.12 dB.
  - `aa-quality-check`: 96×54 CPU contra referencia de 16 muestras — samples 1/2/4/8 → MAE 3.103/2.306/1.336/0.725
    por 255 y PSNR 30.85/33.80/38.11/42.96 dB (determinista y monótono decreciente).
  - `core-tests`, `seed-tests`, `synthesis-tests`, `optimization-tests`, `hud-tests`, `synthesis-engine-tests`.

### Seeds y artefactos

| Seed | Versión | Descripción | Seed id | Hash imagen |
| --- | --- | --- | --- | --- |
| `seeds/landscape.seed.json` | v2 legacy | Lago alpino estático, 4 AA, sin nubes | `36585f3dbcdc032d4bbe0ed08aa16030755cdc2c726c266543953cde092f94be` | `3f38e4101d723cfed580932285075f536a10f810a44c2c89b0a406e86e9de76c` |
| `seeds/shallow.seed.json` | v5 | Costa + **océano shallow water 2D** (C-grid 128×128, dominio 320, dt=1/30, profundidad 8, amplitud inicial 0.9, damping 0.08, frontera periódica), nubes, animación, `ecosystem: auto` (seed 20 → tropical), 2 AA | `31135dc5ef58cab617ef1857d18181747282862effd489d6987123504ff047ff` | `f08600f5abb0478adae02e5b23ec9a4e3625f7e69523cb270650aef2a957685a` |
| `seeds/currents.seed.json` | v6 | Costa + shallow water + **campos efectivos unificados** (gravedad 9.81, viento `[3.5,0,-2]` con rachas 0.65/8 s, E `[0.4,0,0]`, B `[0,0,0.35]`, acoplamientos agua 0.06/0.02) + **3 objetos cargados** que caen, se desvían por Lorentz/Coulomb y salpican; 2 AA | `b3010ef453e2c4ad8d9ea6204ead0160068b7d3c2c675060daa41974fb32e075` | `902f9514fc7c39774e92aee94c07406e51ba258ae9804c6983d7507f58427864` (t=3 s) |
| `seeds/optics.seed.json` | v7 | Igual que currents + **óptica del agua** (`water.optics`: enabled, absorción `[0.55,0.16,0.07]`, ior 1.333, fresnel 0.02): fondo marino refractado Snell y atenuado Beer-Lambert, Fresnel Schlick; 2 AA | `04f152fa467d36dbfcee46db4f2452c816008677c1a0dd0ff4fed5895f44b654` | `ce7a3a311f3e3ba507b02006b238301c1fd8e7bbfefe76604a86d9b3b4a31c6e` (t=3 s) |
| `seeds/world.seed.json` | v8 | optics + **world.operations**: valle/río tallado con humedad, volcán con cráter, nieve/glaciar, nubes densas/oscuras, lluvia (overlay + fuente shallow); 2 AA | `fa89c49ed5e94e7047f54bc9bd60c6702c1cb66fe34777e32e410c09f0cabd68` | `4666b056da49292a93d8c5a1d346d9125d06dedf039fd15d2bfb31235b02275f` (t=3 s) |
| `seeds/geometry.seed.json` | v9 | World + **world.geometry**: 10 formas SDF/CSG (esfera, caja menos esfera, prisma hexagonal, pirámide pentagonal, placa pentagonal, elipsoide, hiperboloide, toro, icosaedro); 2 AA | `aaef2919d38362dd026176cf9a558647e914539e2bbe60cdeeff95baf927e735` | `c60fd09660e01d76ed3f0a43db923ddef900014b154f61a9f85698bc4fd42f3e` (t=3 s) |
| `seeds/volcano.seed.json` | v10 | Volcán costa + **slice 3**: cueva elipsoidal (`terrain.cave`), bosque copa (`flora.forest`), lava emisiva (`material.lava`), penacho erupción (`weather.eruption`) + world ops; 2 AA | `984cab1ebf1bb0efcd1c1a0c897ad87177b22d111cb10bf06c0d0ee8a575236d` | `0bf66a145fc2ea31afab542bb27cb29493d4e54f13b6bb2b65904f271a054908` (t=3 s) |
| `seeds/swell.seed.json` | v4 | Costa + **océano espectral** (12 olas direccionales, dispersión profundidad finita, `water.model: spectral`), nubes, animación, `ecosystem: auto`, 2 AA | `fab22c99a9862eae8c7031653a18d93f268e3ee31d941974edcbb2aa4abc5b64` | `ab686d20e84853d9d4ba31556b115f3ec822705e266959d11036bfd4083893cb` |
| `seeds/coast.seed.json` | v3 | Costa: cordillera + océano plano + sol + nubes animadas + cámara con vaivén + `ecosystem: auto` (seed 20 → tropical), 2 AA | `ca42b3af219173d312401e88b90a2115884258586f96d2c9be5f4ab1d35df448` | `ef54fe15fa1ec848222063bb58c5cb89525bdb2b06cdc5742c498f4159797501` |

- Los seeds legacy v1–v9 **deben permanecer bit-idénticos**: `clouds` desactivado + `time=0` + paleta
  alpine + agua `flat`/`spectral`/shallow v5 es la ruta legacy (v6 usa `simulationStep` sólo para `version >= 6`;
  v7 usa `shadeWaterOptics` sólo con `optics.enabled` y `version >= 7`; v8 usa `landscape_world.main.spv` para
  `version >= 8`; v9 usa `landscape_geo.main.spv` para `version >= 9`; v10 usa `landscape_next.main.spv` para
  `version >= 10`). Hashes verificados tras v10: landscape `3f38e410…`, coast `ef54fe15…`, swell
  `ab686d20…`, shallow `f08600f5…`, currents `902f9514…`, optics `ce7a3a31…`, world `4666b056…`, geometry
  `c60fd096…`.
- CLI: `info`, `validate`, `render`, `benchmark`, `experiment`, `generate`, `synthesize`, `video`, `preview`, `version`, `help`.
- `seedlab video` renderiza frames deterministas `t = start + frame/fps` y los envía por pipe a `ffmpeg` externo
  (libx264 → yuv420p MP4, sin audio). `seedlab preview` abre ventana SDL3+Vulkan y anima seeds v3+/v5/v6 en tiempo
  real
  (Space pausa/continúa, flechas sol, +/- exposición, [ ] velocidad 0.25×–4×, F pantalla completa, R reset,
  S guarda `preview.png`, H/Tab muestra/oculta HUD, Esc salir). HUD integrado en inglés de una sola línea y 20 px
  (fuente bitmap 3×5 a 2×, sin dependencias): estado a la izquierda (seed/tiempo/FPS/velocidad/play-pausa) y teclas
  alineadas a la derecha; sin eco de última tecla. Alias: `seedlab play <seed.json>`; opciones `--no-hud`,
  `--fullscreen`, `--no-vsync`.
- Muestras generadas (ignoradas por git): `landscape.png`, `coast.png`, `swell.png`, `shallow.png`,
  `currents.png`, `optics.png`, `world.png`, `geometry.png`, `volcano.png`, `coast.mp4`, `swell.mp4`,
  `shallow.mp4`, `currents.mp4`, `experiments/run/`.
- Seeds vigentes: `landscape.seed.json` (v2 legacy), `coast.seed.json` (v3 plana), `swell.seed.json` (v4
  espectral), `shallow.seed.json` (v5 shallow-water), `currents.seed.json` (v6 campos efectivos + objetos),
  `optics.seed.json` (v7 óptica del agua), `world.seed.json` (v8 operaciones de mundo), `geometry.seed.json`
  (v9 geometría SDF/CSG), `volcano.seed.json` (v10 slice 3: cueva/bosque/lava/erupción).
  Synthesis Fase 3: `--proposer ai` (D43) propone combinaciones de operadores registrados con provider aprobado
  offline; sin API key real en tests/CI; pendientes algoritmo/kernel generado con compilación aislada.

## Reglas que NO debes romper

1. **`shaders/common.slang` ↔ `synthesis::SceneUniforms`** (24 x 16 = 384 bytes; `static_assert`). Cambio en uno =
   cambio en el otro + `makeUniforms`. `camFwd.w` = tiempo, `cloudsA/cloudsB` = nubes + velocidad del agua plana +
   `cloudsB.w` = nº de objetos v6 (0 en legacy), `waterA/waterB` = modelo de agua + parámetros espectrales,
   `shallowA/shallowB` = grid/dominio/centro/profundidad/damping/frontera, `info.z` = muestras AA, `info.w` = id de
   ecosistema, `opticsA` = enabled v7 + absorción RGB, `opticsB` = ior + fresnel F0, `worldA` = nº ops v8 +
   oscuridad nubes + kind/intensidad precipitación, `worldB` = rate/slant/fallSpeed precipitación, `geomA` = nº
   formas v9 + centro de bounds, `geomB` = radio de bounds. Binding 2 =
   `StructuredBuffer<Wave>` de 512 B (16 registros de 32 B) subido desde `CompiledScene::waveTable`; binding 3 =
   `StructuredBuffer<SimCell>` (estado shallow, 16 B/celda; dummy zero para modelos no-shallow; buffer ping-pong
   actual para shallow); binding 4 = `StructuredBuffer<SimObject>` (hasta 8 objetos v6 de 48 B:
   `position+radius`, `velocity+charge`, `mass+active+splash+reserved`; dummy zero en legacy, ping-pong actual en v6);
   binding 5 = `StructuredBuffer<WorldOp>` (16 × 48 B, variantes `SEEDLAB_WORLD`, incluye kinds 7..10 v10);
   binding 6 = `StructuredBuffer<GeomShape>` (12 × 64 B, variante `SEEDLAB_GEOMETRY`).
2. **`src/synthesis/landscape.cpp` ↔ `shaders/landscape.slang`** implementan exactamente lo mismo: hashes/noise/fBm,
   `cloudNoise`, altura/normal del terreno, ray-march adaptativo, sombras, cielo/nubes, agua plana animada, agua
   espectral (`waterSample`/`waterSurface`), agua somera (`shallowWaterSample`/`shallowEtaAt`), intersección/sombreado
   de esferas (`intersectObjects`/`shadeObject`), paletas (`ecosystemPalette`), niebla, ACES/gamma y offsets AA
   (`sampleOffset`). Óptica v7: `shadeWaterOptics` en `landscape.cpp` ↔ `landscape.slang` (refracción Snell,
   segundo ray-march del fondo, Beer-Lambert `exp(-absorción·dist)`, Fresnel Schlick); **mantener
   `shadeWater` legacy como función separada e intacta** (compartir cuerpo cambia el codegen GPU y rompe hashes
   legacy). `src/synthesis/shallow.cpp` (`shallowStep`, `simulationStep`, `updateObjects`, `gridStep`) ↔
   `shaders/shallow.slang` + `shaders/objects.slang` (`simulate`; campos: viento espacial + E + gravedad, Lorentz
   `E + v×B`, Coulomb suavizado, splash de media cero de un paso). v8: `worldTerrainOffset`/`sceneTerrainHeight`/
   `sceneTerrainNormal`/`applyWorldMaterials`/`effectiveClouds`/`applyPrecipOverlay` CPU ↔ `worldTerrainOffset`/
   `applyWorldMaterials`/oscuridad de nubes/`applyWeatherOverlay` shader bajo `SEEDLAB_WORLD`; lluvia→shallow vía
   `gridStep(..., rainRate)` ↔ `P.e.w`. v9: `geometryShapeRadius`/`geometryBounds`/`sd*`/`geometryShapeSdf`/
   `geometrySdf`/`intersectGeometry`/`shadeGeometry` CPU ↔ mismas funciones shader bajo `SEEDLAB_GEOMETRY`
   (13 formas SDF, CSG secuencial, 80 pasos sphere tracing, normales por diferencias centrales, albedo
   0.82/0.79/0.73 + rim 0.28). v10: `applyNextMaterials`/`caveContains`/`caveExitAt`/`resolveCaveHit`/
   `shadeCaveWall`/`applyEruptions` CPU ↔ shader bajo `SEEDLAB_NEXT` (bosque copa, lava emisiva, cueva
   elipsoidal que elimina terreno y muestra pared, penacho cilíndrico volumétrico con glow y brasas). `landscape.slang` se compila
   cuatro veces: `landscape.main.spv` legacy, `landscape_world.main.spv` (`-DSEEDLAB_WORLD=1`),
   `landscape_geo.main.spv` (`-DSEEDLAB_GEOMETRY=1`) y `landscape_next.main.spv` (`-DSEEDLAB_NEXT=1`);
   `GpuRenderer` elige por versión (>=10 next, >=9 geo, >=8 world, resto legacy). Si cambias una operación,
   cámbiala en ambos y mantén los ocho backend-check pasando.
   No relajes los umbrales (MAE ≤ 3/255, PSNR ≥ 28 dB). Invariantes:
   espectral `amplitude=0` ⇒ plano; shallow `initial_amplitude=0` ⇒ plano y quieto siempre sin forzamiento; masa
   `Σeta` conservada en periódico/cerrado incluso con viento/E/splash (divergencia nula / media cero en el esquema);
   CFL ≤ 0.7 validado con `fields.gravity` en v6+ (9.81 fijo en v5); energía finita con damping; objetos caen por
   gravedad, impacto los detiene y splash dura un paso; Lorentz sólo afecta a cargas; modelo v6 es estilizado
   (gravedad/viento como campos efectivos, no EM real); v7 optics deshabilitado == v6 bit-idéntico, habilitado
   cambia la imagen y absorción/ior/fresnel afectan al resultado; v8 world ops: valle/río bajan altura en la
   trayectoria, volcán sube cono menos cráter, lejos no afecta, materiales/nubes/overlay cambian la imagen, `rate`
   de precipitación añade masa uniforme a shallow (`ΔΣη ≈ rate·t·celdas`), todo determinista y con paridad CPU/GPU;
   v9 geometry: las 13 formas renderizan distinto del fondo y son deterministas, CSG subtract cambia la caja,
   bounds válidos, geometría compite por profundidad con terreno/agua/objetos; v10 slice 3: cueva elimina terreno
   en su zona y muestra pared, bosque/lava/erupción cambian la imagen individualmente, todo determinista y con
   paridad CPU/GPU.
3. **Legacy intacto:** v1–v9 deben seguir cargando con canonical bytes, ids y píxeles originales. Con nubes
   desactivadas, `time=0`, paleta alpine y agua `flat`/`spectral`/shallow v5 correspondiente, el render debe ser
   bit-idéntico (hashes verificados tras v10: landscape/coast/swell/shallow/currents/optics/world/geometry sin cambios).
4. **Seed estricto y versionado:** campos desconocidos = error; canonical JSON + SHA-256 = id; cualquier cambio de
   esquema sube versión y actualiza docs/tests/seeds. Actualmente `VERSION=10`, `LEGACY_VERSION=9`,
   `OLDEST_VERSION=1`. v4 añadió `water.model` (`flat`/`spectral`) y `water.spectral`; v5 añade
   `water.model: "shallow"` y `water.shallow` (grid, domain_size, center_x/z, dt, depth, initial_amplitude,
   damping, boundary periodic/closed); v6 añade `fields` (gravity, wind, wind_gust, wind_period, electric,
   magnetic, object_drag, water_wind_coupling, water_electric_coupling) y `objects` (hasta 8 esferas con
   position/velocity/radius/mass/charge; requieren shallow water); v7 añade `water.optics` obligatorio
   (enabled, absorption RGB 0..10, ior 1..2.5, fresnel 0..1; prohibido en v1–v6); v8 añade `world` obligatorio con
   `operations` (≤16 ops registradas: terrain.valley, hydrology.river, terrain.volcano, material.snow,
   material.glacier, weather.clouds, weather.precipitation; prohibido en v1–v7); v9 añade `world.geometry`
   (≤12 formas: geom.sphere/ellipsoid/box/prism/pyramid/polygon/torus/capsule/hyperboloid/tetrahedron/
   octahedron/dodecahedron/icosahedron con combine union/subtract/intersect y campos por tipo; primera forma
   union; prohibido en v1–v8); v10 añade ops 7..10 en `world.operations` (terrain.cave, flora.forest,
   material.lava, weather.eruption, campos estrictos; prohibidas en v1–v9). v1–v9 conservan defaults/vacío y
   hashes canónicos.
5. **Determinismo:** nada de reloj ni aleatoriedad de dirección/tiempo no explícita en síntesis; el tiempo entra
   como `time` (`--time`, `t = frame/fps`). Sin estado global mutable. Mismo seed + backend + resolución + samples
   + time + device/driver ⇒ mismos bytes.
6. **Frontera de módulos:** `seedlab_core` no depende de Vulkan/SDL; `seedlab_gpu` posee Vulkan/SDL; CLI y
   optimización hablan con `runtime::Session`.
7. **Dependencias mínimas:** nada de librerías/abstracciones sin caso de uso real. JSON y PNG son propios. `ffmpeg`
   es solo requisito opcional de runtime para vídeo. Documenta decisiones y mediciones antes de afirmar mejoras.

## Comandos

```powershell
pwsh build.ps1                     # configure + build + 15 tests CTest
pwsh build.ps1 -Run                # ... y renderiza landscape.png
pwsh build.ps1 -Clean
build\seedlab.exe render seeds\coast.seed.json --output coast.png
build\seedlab.exe render seeds\swell.seed.json --output swell.png
build\seedlab.exe render seeds\shallow.seed.json --output shallow.png
build\seedlab.exe render seeds\shallow.seed.json --time 2 --output shallow_t2.png
build\seedlab.exe render seeds\currents.seed.json --time 3 --output currents.png
build\seedlab.exe render seeds\optics.seed.json --time 3 --output optics.png
build\seedlab.exe render seeds\world.seed.json --time 3 --output world.png
build\seedlab.exe render seeds\geometry.seed.json --time 3 --output geometry.png
build\seedlab.exe render seeds\volcano.seed.json --time 3 --output volcano.png
build\seedlab.exe render seeds\swell.seed.json --time 3.5 --output swell_t3.png
build\seedlab.exe render seeds\landscape.seed.json --samples 1 --output landscape_noaa.png
build\seedlab.exe video seeds\coast.seed.json --output coast.mp4
build\seedlab.exe video seeds\shallow.seed.json --output shallow.mp4 --seconds 4 --fps 30
build\seedlab.exe video seeds\currents.seed.json --output currents.mp4 --seconds 4 --fps 30
build\seedlab.exe preview seeds\coast.seed.json
build\seedlab.exe play seeds\shallow.seed.json
build\seedlab.exe play seeds\currents.seed.json
build\seedlab.exe preview seeds\shallow.seed.json --samples 1 --no-hud
build\seedlab.exe benchmark seeds\coast.seed.json --warmup 5 --frames 30
build\seedlab.exe benchmark seeds\swell.seed.json --warmup 5 --frames 30
build\seedlab.exe benchmark seeds\shallow.seed.json --warmup 5 --frames 30
build\seedlab.exe benchmark seeds\currents.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\optics.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\world.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\geometry.seed.json --warmup 10 --frames 30
build\seedlab.exe benchmark seeds\volcano.seed.json --warmup 10 --frames 30
ctest --test-dir build -R "backend-cpu-gpu|aa-quality" -V
```

No uses `cmake --build build` directo desde PowerShell sin el entorno de Visual Studio (no encuentra headers STL);
usa `pwsh build.ps1` o entra en `Enter-VsDevShell`.

Validación Vulkan opcional (capas en la caché de herramientas):

```powershell
# Caché: %LOCALAPPDATA%\SeedLab\cache (override: SEEDLAB_CACHE_DIR; Linux ~/.cache/seedlab)
$cache = if ($env:SEEDLAB_CACHE_DIR) { $env:SEEDLAB_CACHE_DIR } else { Join-Path $env:LOCALAPPDATA 'SeedLab\cache' }
$env:VK_LAYER_PATH = Join-Path $cache 'VulkanSDK\Bin'
build\seedlab.exe render seeds\coast.seed.json --validate --output build\validate.png
Remove-Item Env:\VK_LAYER_PATH
```

`scripts/bootstrap.ps1` descarga Slang (y opcionalmente `-Validation` el SDK con capas) en esa caché; `-Force`
fuerza re-descarga y un `tools/` legacy se migra automáticamente. CMake guarda SDL3/Vulkan-Headers/volk en
`<cache>/fetchcontent`, así `build.ps1 -Clean` no los vuelve a descargar.

## Rendimiento medido (RTX 2060 SUPER, Windows 11)

| Escena / configuración | Wall mean | GPU mean | GPU p95 | Throughput | VRAM proceso |
| --- | ---: | ---: | ---: | ---: | ---: |
| Volcano v10, 1280×720, 2 AA, t=0, 30 frames | 29.40 ms | 29.17 ms | 30.12 ms | 31.36 MPix/s | 13.4 MiB |
| Geometry v9, 1280×720, 2 AA, t=0, 30 frames | 32.96 ms | 32.69 ms | 34.34 ms | 27.96 MPix/s | 10.8 MiB |
| World v8, 1280×720, 2 AA, t=0, 30 frames | 26.25 ms | 26.02 ms | 26.86 ms | 35.11 MPix/s | 10.3 MiB |
| Optics v7, 1280×720, 2 AA, t=0, 30 frames | 19.29 ms | 18.88 ms | 21.64 ms | 47.77 MPix/s | 11.7 MiB |
| Currents v6, 1280×720, 2 AA, t=0, 30 frames | 9.71 ms | 9.49 ms | 11.93 ms | 94.88 MPix/s | 9.8 MiB |
| Shallow v5, 1280x720, 2 AA, t=0, 30 frames | 9.74 ms | 9.37 ms | 10.79 ms | 94.66 MPix/s | 7.9 MiB |
| Swell v4 spectral ocean, 1280×720, 2 AA, 30 frames | 8.90 ms | 8.74 ms | 11.60 ms | 103.59 MPix/s | 7.9 MiB |
| Coast v3, 1280×720, 2 AA, 30 frames | 8.16 ms | 8.01 ms | 10.76 ms | 112.98 MPix/s | 8.1 MiB |
| Lake v2, 1280×720, 4 AA, 60 frames | 18.87 ms | 18.70 ms | 20.34 ms | 48.84 MPix/s | 9.8 MiB |
| Lake v2, 1280×720, 1 AA, 60 frames | 4.64 ms | 4.50 ms | 5.13 ms | 198.79 MPix/s | 9.8 MiB |
| Lake v2, 1920×1080, 4 AA, 30 frames | 38.89 ms | 38.71 ms | 40.87 ms | 53.32 MPix/s | 14.4 MiB |
| Vídeo coast, 720p, 2 AA, 30 fps, 240 frames | - | - | - | 31.4 ms/frame (7.53 s total) | - |
| Vídeo shallow, 720p, 2 AA, 30 fps, 120 frames | - | - | - | 34.0 ms/frame (4.08 s total) | - |
| Vídeo currents, 720p, 2 AA, 30 fps, 120 frames | - | - | - | 29.9 ms/frame (3.58 s total) | - |

- App ejecutable: `seedlab.exe` 3,20 MiB (3.353.600 bytes; +30.208 B por v10 sobre build v9) + shaders
  `landscape.main.spv` + `landscape_world.main.spv` + `landscape_geo.main.spv` + `landscape_next.main.spv` +
  `shallow.simulate.spv` + `objects.simulate.spv` 1259,0 KiB (1.289.260 bytes) ≈ **4,43 MiB**, sin DLLs propias
  (SDL3 estática, Vulkan con volk). Cuatro variantes del shader principal para conservar hashes GPU.
- Caché de herramientas: `%LOCALAPPDATA%\SeedLab\cache` — `slang` ~170 MiB, `VulkanSDK` ~1,2 GiB (solo si se
  usa `-Validation`) y `fetchcontent` ~136 MiB. Son herramientas de compilación/validación, no parte de la app y
  no viven en la carpeta sincronizada; `tools/` ya no existe en el repo (se migró a la caché).
- Detalle completo y metodología en `docs/BENCHMARKS.md`.

## Qué falta / prioridades

La visión es **descubrir mejores procesos**, no solo renderizar paisajes. Hoy hay un renderizador procedural
parametrizado y un lazo de experimentos que solo varía 4 knobs de ejecución (`max_steps`, `shadow_steps`,
`octaves`, `samples`). Hoja de ruta en `docs/ROADMAP.md` (incluye el track de física y matemáticas):

- **M1 pendiente:** TAA/motion blur; métricas perceptuales/estructurales más allá de MAE/PSNR; verificar Linux;
  probar AMD/Intel; SIMD CPU; energía best-effort; pulir artefactos (crest skipping en ángulos rasantes, banding de
  sombras) solo si se miden.
- **M2:** más operaciones procedurales con paridad CPU/GPU (terrazas, estratos, nubes más ricas, etc.), composición
  de operaciones en el seed, experimentos con parámetros visuales/ecosistemas, métricas de calidad. **Física:**
  fase 1 (océano espectral Fourier, v4), fase 2 (shallow water 2D lineal determinista con estado/replay, masa y
  equilibrio, v5), fase 2c (campos efectivos unificados gravedad/viento/E/B + objetos cargados con
  Lorentz/Coulomb/splash y render de esferas, v6), base de fase 3 (óptica del agua v7: refracción Snell del
  fondo, Beer-Lambert, Fresnel Schlick, seed opt-in), fase 4 slice 1 (v8 operaciones de mundo: valle/río, volcán,
  nieve/glaciar, nubes densas/oscuras, lluvia/granizo/nieve + fuente shallow) y slice 2 (v9 geometría SDF/CSG:
  13 formas, combine secuencial, 10 formas en seed, PSNR 63.03 dB) y slice 3 núcleo (v10 cueva 3D local, bosque
  copa, lava emisiva y erupción, 10 ops en seed, PSNR 63.12 dB) completadas; siguiente: slice 3b (cuevas
  multi-cavidad/volúmenes, instancias de árboles, flujo de lava/partículas de erupción/fuego, fases
  agua-nieve-hielo, lluvia con impactos, ríos por flujo), rotaciones/transformaciones y CSG árbol, sombras
  proyectadas de geometría; también caústicas/scattering o shallow no lineal/wet-dry.
- **M3:** seed como programa/grafo de operaciones versionado, encoding binario compacto y objetivo de tamaño de
  seed/ejecutable, implementaciones alternativas validadas por equivalencia.
- **M4:** optimización multi-objetivo real: restricciones/puertas de corrección explícitas, transformaciones de
  candidatos más ricas, búsqueda y archivo Pareto completo; sin LLM obligatorio (agentes externos opcionales en el
  borde).
- **M5:** validar SeedLab en otro dominio no-paisaje (fractales, audio, texturas, etc.).

### Valoración honesta

La base es buena: pequeña, modular, determinista, medida y testeada. El riesgo es quedarse añadiendo features al
renderizador (más nubes, más paletas) y no dar el salto a **seed-como-proceso + optimización estructural**. Lo que
priorizaría: (1) métricas de calidad/objetivos configurables; (2) experimentos que exploren parámetros visuales y
ecosistemas; (3) portabilidad Linux/otra GPU; y después (4) el grafo de operaciones / seed compacto. No rompas los
seeds legacy ni la paridad CPU/GPU; actualiza siempre `docs/` cuando cambien arquitectura, formato, mediciones o
decisiones. La fuente de verdad son el código, los tests, `AGENTS.md` y `docs/`.
