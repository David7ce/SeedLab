# SeedLab — auditoría de referencia

Fecha de consulta: 2026-12-20 (UTC). Repositorio: <https://github.com/David7ce/SeedLab>.

## Commit observado

- Rama por defecto: `main`.
- HEAD observado: `8c663c81345fae4649a770818826cbaa318cb75e`.
- Mensaje: `feat(intro): agua reflectante, pluma, halo y audio procedural (D37)`.
- Commit: <https://github.com/David7ce/SeedLab/commit/8c663c81345fae4649a770818826cbaa318cb75e>.

El agente debe ejecutar `git status`, `git log -5 --oneline` y confirmar el HEAD real: el repositorio puede haber avanzado desde esta instantánea.

## Estado funcional observado

### Síntesis y generación

- `src/synthesis/generate.*`: generador procedural determinista de seeds v13 con seis motivos: `volcanic-coast`, `rings-storm`, `undersea-cave`, `archipelago`, `glacier` y `canyon`.
- `src/synthesis/authoring.*`: adaptadores LLM opcionales de autoría offline. Los providers admitidos en el snapshot son DeepSeek y Claude; se pide un objeto SeedLab estricto, se valida con `loadSeedString`, se reintenta con errores de validación y se escribe provenance.
- `src/synthesis/explore.*`: exploración determinista de candidatos. Actualmente modifica knobs de coste/calidad concretos: `maxSteps`, `shadowSteps`, octavas del terreno y muestras AA. No genera algoritmos nuevos.
- La generación LLM es actualmente prompt → seed. No es un bucle que use resultados de benchmarks para decidir la siguiente generación.

### Ejecución y evaluación

- `src/runtime/`: renderer CPU de referencia y sesiones reutilizables para backend.
- `src/graphics/`: backend Vulkan/Slang.
- `src/optimization/metrics.*`: MAE, RMSE, PSNR, SSIM y `edge_mae`.
- `src/optimization/experiment.*`: genera candidatos, mide baseline/candidatos, guarda imágenes/seeds/JSON y calcula una frontera de Pareto de dos dimensiones (tiempo de pared y MAE respecto a la imagen base).
- La puntuación actual de `experiment` es `wall_ms_mean * (1 + 8 * mean_abs_error)`. Es una heurística específica de esa experimentación, no una métrica semántica general de calidad visual.
- La energía GPU se mide opcionalmente mediante NVML. No debe suponerse disponible en todos los equipos.

### Render, seeds y compatibilidad

- C++23, CMake/Ninja, Slang → SPIR-V, Vulkan, SDL3 únicamente para preview.
- Seed actual v13, validación estricta, serialización canónica, SHA-256 seed ID.
- CPU y GPU mantienen implementaciones matemáticas paralelas y pruebas de paridad.
- Hashes de seeds/versiones anteriores son un invariante explícito.
- CLI actual: `info`, `validate`, `render`, `benchmark`, `experiment`, `generate`, `video`, `preview`/`play`, `version`, `help`.

### 64K Intro D36/D37

- Binario Windows x64 MSVC independiente: `seedlab64k.exe`.
- No usa CRT/STL/SDL/seed runtime; Vulkan se carga dinámicamente y WinMM es opcional/dinámico.
- D37 añadió agua con reflejos/espuma, nubes por capas, pluma volcánica volumétrica, halo neón y audio procedural.
- Tamaño documentado: 36.352 / 65.536 bytes; 29.184 bytes libres.
- El audio consiste en un bucle estéreo sintetizado de 8 s, 44,1 kHz, 16-bit. Si falla el dispositivo de audio, el render debe continuar.
- `intro64k-size` comprueba el límite de tamaño.
- Validación visual/audio documentada en RTX 2060 SUPER; no hay una segunda GPU/vendor confirmada.

## Pendientes explícitos del roadmap

Mantenerlos visibles y separados de la nueva línea de síntesis IA:

1. Validar `seedlab64k.exe` en otra GPU/vendor, idealmente AMD o Intel.
2. Añadir smoke automatizado de ventana/audio solo si existe un runner con Vulkan y dispositivo de audio reales.
3. En el motor principal, siguen pendientes nubes/atmósfera más ricas (volumen ligero/scattering) y TAA.
4. Otros pendientes de física, plataforma y búsqueda multiobjetivo permanecen en `docs/ROADMAP.md`.

## Limitaciones importantes para CI

- El workflow inspeccionado usa Ubuntu 24.04 CPU-only y Windows hosted runner sin dispositivo Vulkan utilizable.
- En runners sin dispositivo Vulkan, los tests `backend-cpu-gpu-*` devuelven 77 y CTest los marca como omitidos.
- La Intro 64K solo se construye/testea en Windows/MSVC.
- Un test con software Vulkan/llvmpipe no demuestra compatibilidad con hardware AMD/Intel.
- Un proceso vivo y una ventana visible no demuestran por sí solos que el audio haya salido físicamente por un dispositivo. No llamar “audio verificado” a una prueba que solo comprueba que la app sigue viva.

## Archivos de referencia inspeccionados

- `AGENTS.md`
- `CMakeLists.txt`
- `.github/workflows/ci.yml`
- `docs/ROADMAP.md`
- `docs/ARCHITECTURE.md`
- `docs/HANDOFF.md`
- `docs/EXPERIMENTS.md`
- `docs/DECISIONS.md` (D37)
- `intro64k/README.md`
- `src/synthesis/{generate,authoring,explore}.*`
- `src/optimization/{experiment,metrics}.*`
- `src/runtime/`, `src/graphics/`, `src/cli/main.cpp`

Esta auditoría es un resumen de la documentación y del código observado en GitHub. No equivale a compilar el checkout local ni a repetir benchmarks/hardware tests.
