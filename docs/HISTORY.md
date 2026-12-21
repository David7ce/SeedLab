# SeedLab: historial y alcance

> Snapshot del 21 dic 2026. Las tareas abiertas viven en el roadmap central; lo de abajo no se actualiza como lista de tareas.

Actualizado: 2026-12-20. Estado público: <https://github.com/David7ce/SeedLab> — release `v0.1.2`.
Cada slice debe entrar con seed versionada, CPU de referencia + GPU Slang con paridad, tests de invariantes,
benchmark de tiempo y energía, docs actualizadas y hashes legacy intactos.

## Objetivo

Fábrica portable y determinista de **mundos procedurales vivos**: muchas semillas/motivos (costa erosionada,
volcán con lava, cueva submarina, anillos volando bajo lluvia…), preview usable para no expertos, energía medida
y mentalidad demoscene (eficiencia + espectáculo), sin LLM obligatorio en runtime.

## Completado

### Núcleo y formato
- [x] `seedlab.seed` versionado v1–v13, validación estricta, JSON canónico, SHA-256 seed id; v1–v12 siguen
      cargando y conservan hashes verificados.
- [x] Núcleo determinista (PCG hash/noise, PCG32 RNG) compartido CPU/Slang; sin dependencias pesadas.
- [x] CLI: `info`, `validate`, `render`, `benchmark`, `experiment`, `generate`, `synthesize`, `video`, `preview`/`play`.
- [x] CI GitHub Actions Windows + Ubuntu (verde); build Linux/WSL2 verificado.
- [x] Medición opcional de energía GPU vía NVML (W medios, J/frame, J total; sin dependencia de build).
- [x] Release portable Windows x64 (`scripts/package.ps1`): exe+shaders, seeds, docs, galería, vídeo demo, `.cmd`;
      releases públicos v0.1.0/v0.1.1/v0.1.2.

### Render y dominio
- [x] v1–v3: terreno fBm con warping/ridged, ray-march adaptativo, sombras, cielo/nubes, paletas, AA espacial R2
      1–16 muestras, animación temporal, vídeo ffmpeg y preview.
- [x] v4: océano espectral por suma de olas (dispersión profundidad finita).
- [x] v5: shallow water 2D lineal C-grid (periódico/cerrado, CFL≤0.7, conservación de masa, equilibrio plano).
- [x] v6: campos efectivos unificados (gravedad/viento/E/B) + hasta 8 objetos cargados (Lorentz/Coulomb/splash).
- [x] v7: óptica del agua (Snell, Beer-Lambert, Fresnel Schlick, segundo march del fondo).
- [x] v8: `world.operations` (valle/río, volcán/cráter, nieve/glaciar, nubes/oscuridad, precipitación overlay+fuente).
- [x] v9: `world.geometry` SDF/CSG (13 primitivas, union/subtract/intersect) + normales/rim/sombra.
- [x] v10: slice 3 (cueva elipsoidal, bosque/copa, lava emisiva, erupción volumétrica).
- [x] v11: erosión/hidrología shallow (`height`/`sediment` en `SimCell` 32 B): advección upwind conservativa de
      sedimento, capacidad con pendiente de lecho, feedback de superficie efectiva `eta+height` en el momento,
      render nearest-cell del delta; semilla `erosion`.
- [x] v12: transformaciones animadas de geometría (`rotation`, `spin`, `orbit_center/radius/speed/phase`,
      `GeomShape` 96 B); seed `rings_rain` con 6 toros orbitando/girando en lluvia; cueva submarina resuelta en el
      seabed march de la óptica (CPU+GPU).
- [x] v13: `execution.terrain_cache` (rejilla estática 1024² en binding 7, caché host perezosa de 4 MiB, muestra
      bilineal CPU/GPU con fallback analítico fuera de rejilla, `landscape_fast.main.spv`); seeds de galería
      `archipelago_cached`/`glacier_cached`; v1–v12 intactos.
- [x] Generador procedural `seedlab generate` (6 motivos: `volcanic-coast`, `rings-storm`, `undersea-cave`,
      `archipelago`, `glacier`, `canyon`; `--seed`, `--variants`, `--output`, `--list-motifs`); determinista, seeds
      v13 validados, variantes similares distintas.
- [x] Galería dedicada y motivos nuevos (D32): motivos `archipelago`, `glacier`, `canyon` y `undersea-cave`
      reelaborado; seeds `undersea_cave.seed.json`, `archipelago.seed.json`, `glacier.seed.json`,
      `canyon.seed.json` (v12 estrictos, paridad CPU/GPU y benchmark); 15 seeds en `seeds/`.
- [x] Contact sheet `generate --sheet` (PNG con etiquetas HUD, `--sheet-columns`, `--time`, `--backend`, shaders)
      y selector de seeds en preview (varios ficheros o directorio `*.seed.json`, `PGUP/PGDN` o `B/N`, D33).
- [x] Optimización estructural medida (D34): perfilado de fBm/ray-march/sombras/óptica y seed v13
      `execution.terrain_cache` (rejilla 1024² en binding 7, muestra bilineal CPU/GPU, variante
      `landscape_fast.main.spv`); seeds galería `archipelago_cached`/`glacier_cached`; A/B -72% tiempo y -76%
      energía (35.95→9.99 ms, 5.126→1.182 J/frame en archipelago), fidelidad MAE 1.0–2.1/255, paridad 0.0306–0.0334;
      hashes v1–v12 intactos.
- [x] Adaptadores LLM opcionales de autoría (`generate --prompt --provider deepseek|claude`, D31): solo DeepSeek
      V4.1 Flash 1214 y Claude Sonnet 5.5, request/response de proveedor, extracción y reparación con errores de
      validación hasta `--attempts`, `curl` externo opcional con clave por entorno (nunca en argv/logs),
      provenance `<seed>.provenance.json` determinista; nunca en runtime.
- [x] Preview UX: ayuda multilínea `F1`/`?`, órbita con ratón, zoom rueda, scrub temporal `,`/`.`, velocidad,
      fullscreen, toggle `E` de erosión en el mismo instante, HUD, captura PNG y `.cmd` de lanzamiento.

### Medición y calidad
- [x] 25/25 CTest en Windows (24/24 en Linux CI; `intro64k-size` solo Windows): core, seeds, síntesis, optimización,
      AA, `synthesis-engine-tests` y paridad CPU/GPU match/coast/swell/shallow/currents/optics/world/geometry/volcano/
      erosion/rings/undersea-cave/archipelago/glacier/canyon/archipelago-cached/glacier-cached (MAE ~0.03/255,
      PSNR ~63 dB; no se rebajan umbrales) + tamaño 64K.
- [x] Hashes legacy v1–v12 recheckeados tras cada slice (15 seeds existentes verificadas intactas tras v13);
      v12 `rings_rain` id `00973b92…`, t=2 hash `8c22a382…`.
- [x] Benchmarks de tiempo/memoria/energía y decisiones D1–D38 en `docs/DECISIONS.md`/`docs/BENCHMARKS.md`.
- [x] Métricas perceptuales/estructurales (D35): `ssim` (ventanas 8×8, RGB) y `edge_mae` (gradiente central) en
      `ImageMetrics`, `experiment.json` y columnas CLI; `aa-quality-check` verifica monotonía SSIM/edge con las
      muestras (SSIM 0.9466→0.9960, edge 2.64→0.62 /255); ~70–80 ms CPU por par 1280×720; sin cambio de runtime.
- [x] Política LLM D28: autoría offline (prompt→seed) separada de ejecución determinista; aprobados por ahora
      **DeepSeek V4.1 Flash 1214** y **Claude Sonnet 5.5**.

### Histórico M0/M1
- [x] Bootstrap M0 (seed v1, render CPU/GPU, benchmark, experiment, docs, tests).
- [x] Validación Vulkan, preview, AA determinista y métrica `aa-quality-check`, WSL2/Linux y CI.

## Siguiente (orden recomendado)

### P1 - Síntesis IA / Synthesis Engine (guía activa)
- Guía de tareas: `docs/plans/synthesis-engine/TASK_GUIDE.md` (+ `IMPLEMENTATION_PLAN.md`,
  `REPOSITORY_BASELINE.md`). Carril separado del renderer: no mezclar con nubes/TAA ni tocar 64K.
- [x] Fase 0: auditoría del checkout real y D38 con el alcance del MVP; capacidades reutilizadas
      (`authorSeed`/`generateSeed`/`Session`/métricas/contact sheet), sin `WorldIR` nuevo.
- [x] Fase 1: Synthesis Loop v0 (D38) en `src/synthesis/synthesize.{hpp,cpp}` + `seedlab synthesize`: `GoalSpec` v1,
      proveedor opcional (offline procedural sin clave; LLM solo por invocación explícita), límites 8×2=16
      candidatos, validación v13 antes de renderizar, constraints wall/GPU (`pass`/`fail`/`unavailable` →
      `feasible`/`infeasible`/`unverified`), objetivos explícitos y Pareto sin score universal, referencia v13
      opcional renderizada, feedback de 2ª ronda registrado, archivo autocontenido (`candidate_*.seed.json/.png/
      .provenance.json`, `reference.*`, `sheet.png`, `synthesis.json`) sin tocar `seeds/`; `synthesis-engine-tests`
      (CPU, transporte falso); `docs/SYNTHESIS_ENGINE.md`; 25/25 CTest Windows, smoke CPU y GPU (RTX 2060 SUPER).
- [x] Fase 2a (D39): proposer offline determinista de mutaciones (`--proposer mutations --base-seed`) usando
      `explore::generateCandidates` (4 knobs de ejecución), base v13 archivada `base.seed.json` (no referencia
      implícita), provenance/mutación y evaluación con constraints/objetivos/Pareto de D38 sin tocar `experiment`;
      tests ampliados y smoke CPU 64×36 (Pareto candidate-00/01) y GPU RTX 2060 SUPER 320×180 (Pareto candidate-01).
- [x] Fase 2b (D40): espacios de mutación `execution|visual|mixed` (`explore::generateMutationCandidates`; legacy
      `generateCandidates` intacto), 2ª ronda guiada determinista por factibilidad/Pareto local con fallbacks
      registrados (`parent_seeds`, `parent_seed_id`/`parent_label` en provenance/JSON); tests ampliados
      `optimization-tests` y `synthesis-engine-tests`; smokes CPU visual y GPU mixed (25/25 CTest Windows).
- [x] Fase 2c (D41): espacio de mutación `world` (parámetros y alta/baja de `world.operations`/geometría) y
      proposer `crossover` de dos seeds por grupos de genes acoplados (`src/synthesis/breed.{hpp,cpp}`); cada hijo
      pasa la carga estricta antes de renderizar; provenance con padres y lista exacta de cambios; demo
      `seeds/dna_isle` × `seeds/dna_peaks`; 25/25 CTest Windows, hashes previos idénticos, 56 hijos con paridad
      CPU/GPU.
- [x] Fase 3, primer paso (D42): medida determinista de diferencia visible entre hijo y padres/hermanos y
      `--min-difference` opcional.
- [ ] Fase 3: operadores/algoritmos propuestos por IA con compilación/validación aislada y baseline (solo tras
      evidencia de límite real; nunca ejecutar código libre del modelo en el proceso principal).

### P1 — Demoscene / energía
- [ ] Nubes/atmósfera más ricas (volumen ligero / scattering) y TAA.
- [x] Techo demoscene decidido por el dueño: **64K Intro** (D36). Build `seedlab64k.exe` independiente
      (Windows x64 MSVC, sin CRT/SDL/seed, Vulkan dinámico, shader compacto `intro64k.slang` deflate embebido):
      **39,936 / 65,536 bytes** (26,683 SPIR-V empaquetado + 13,253 runtime/PE), ventana 960×540 animada (isla
      volcánica fBm, agua, nubes, lava y 3 anillos orbitando); `intro64k-size` CTest; 24/24 en Windows
      (23/23 Linux), smoke visual OK.
- [x] Pulir 64K Intro (D37): agua con reflejos de terreno/espuma, nubes por capas, lava más contenida, pluma
      volcánica volumétrica, halo neón y audio procedural (winmm dinámico, bucle estéreo 8 s 120 BPM Am-F-C-G
      sintetizado en 32 ms, sin fichero); `[noinline]` reduce el shader a 65,144 crudo / 20,696 empaquetado y el
      binario a **36,352 / 65,536 bytes** (55.5%; 29,184 libres; -9.0% vs D36); 24/24 Windows (23/23 Linux), render
      2.70 ms submit→idle sin vsync, smoke visual a 3 s/10 s y audio 12 s OK.
- [ ] Probar 64K Intro en otra GPU/vendor (AMD/Intel) y añadir smoke automatizado si el CI tiene Vulkan/audio.

### P2 — Física e interacción
- [ ] Flujo de lava/canales simples; erupción con partículas/ceniza.
- [ ] Shallow no lineal / wet-dry shoreline / topografía de fondo; talus térmico; mapas de acumulación río/lago.
- [ ] Cuevas multi-cavidad/túneles, árboles instanciados/impostores, sombras proyectadas de geometría.
- [ ] Escala uniforme y transformaciones jerárquicas para geometría animada.

### P3 — Plataforma
- [ ] Releases Linux/portables y verificación AMD/Intel; SIMD CPU opcional.
- [ ] Métricas objetivas multi-punto, búsqueda/optimización multiobjetivo y seed ejecutable/compacto.
- [ ] Multi-dominio (solo con caso de uso real).

## Non-goals / guardrails
- No es un motor de juego genérico, editor 3D, dashboard ni generador de contenido con LLM obligatorio.
- Sin dependencias pesadas ni servicios cloud en runtime; CLI primero, preview ligero.
- No features sin medición, tests, paridad CPU/GPU y docs; no hashes legacy rotos; no umbrales rebajados.
- No optimizar a ciegas: registrar baseline, cambio medido y trade-offs (tiempo, energía, memoria, fidelidad).
