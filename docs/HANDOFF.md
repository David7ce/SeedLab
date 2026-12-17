# Handoff para Claude Code / futuros agentes

Hola. Este repositorio es **SeedLab v0.1.0**: un sistema experimental de síntesis procedural donde el objeto central
es un **seed** versionado que describe un proceso computacional capaz de producir un resultado visual. Es a la vez
un laboratorio de render y un banco de medición para optimización multi-objetivo futura.

## Antes de tocar nada

Lee, en este orden: `README.md`, `AGENTS.md`, `docs/ARCHITECTURE.md`, `docs/DECISIONS.md`, `docs/SEED_FORMAT.md`,
`docs/BENCHMARKS.md`, `docs/EXPERIMENTS.md` y `docs/ROADMAP.md`.

## Estado actual

- Consulta `git log -1` para el último commit. Hitos recientes: bootstrap v1/v2 con AA, v3 con animación, nubes,
  océano plano, ecosistemas, vídeo y preview en directo; caché de herramientas fuera del repo; **v4 con océano
  espectral (suma de olas + dispersión)** y track de física/matemáticas en el roadmap.
- Stack: C++23, CMake + Ninja, Slang → SPIR-V 1.5, Vulkan 1.3 compute vía volk, SDL3 solo para `preview`; sin
  CUDA ni motor externo. Verificado en Windows 11 con MSVC 19.52 / Visual Studio 2026, CMake 4.4.4, Slang 2026.24.1,
  RTX 2060 SUPER (driver NVIDIA 621.47).
- Render GPU + referencia CPU con la misma matemática (hash PCG, value noise, fBm, ray-march adaptativo, sombras
  solares suaves, cielo/nubes, agua plana reflectante con rizos animados, paletas de ecosistema, AA espacial R2).
- **8/8 tests CTest pasan**:
  - `backend-cpu-gpu-match` (lago v2, 4 muestras): MAE 0.0288/255, RMSE 0.1746/255, PSNR 63.29 dB.
  - `backend-cpu-gpu-coast` (costa v3 con nubes/agua plana/ecosistema auto): MAE 0.0312/255, RMSE 0.1768/255,
    PSNR 63.18 dB.
  - `backend-cpu-gpu-swell` (swell v4 con océano espectral): MAE 0.0316/255, RMSE 0.1779/255, PSNR 63.13 dB.
  - `aa-quality-check`: 96×54 CPU contra referencia de 16 muestras — samples 1/2/4/8 → MAE 3.103/2.306/1.336/0.725
    por 255 y PSNR 30.85/33.80/38.11/42.96 dB (determinista y monótono decreciente).
  - `core-tests`, `seed-tests`, `synthesis-tests`, `optimization-tests`.

### Seeds y artefactos

| Seed | Versión | Descripción | Seed id | Hash imagen |
| --- | --- | --- | --- | --- |
| `seeds/landscape.seed.json` | v2 legacy | Lago alpino estático, 4 AA, sin nubes | `36585f3dbcdc032d4bbe0ed08aa16030755cdc2c726c266543953cde092f94be` | `3f38e4101d723cfed580932285075f536a10f810a44c2c89b0a406e86e9de76c` |
| `seeds/swell.seed.json` | v4 | Costa + **océano espectral** (12 olas direccionales, dispersión profundidad finita, `water.model: spectral`), nubes, animación, `ecosystem: auto`, 2 AA | `fab22c99a9862eae8c7031653a18d93f268e3ee31d941974edcbb2aa4abc5b64` | `ab686d20e84853d9d4ba31556b115f3ec822705e266959d11036bfd4083893cb` |
| `seeds/coast.seed.json` | v3 | Costa: cordillera + océano plano + sol + nubes animadas + cámara con vaivén + `ecosystem: auto` (seed 20 → tropical), 2 AA | `ca42b3af219173d312401e88b90a2115884258586f96d2c9be5f4ab1d35df448` | `ef54fe15fa1ec848222063bb58c5cb89525bdb2b06cdc5742c498f4159797501` |

- Los seeds legacy v1/v2/v3 **deben permanecer bit-idénticos**: `clouds` desactivado + `time=0` + paleta
  alpine + agua `flat` es la ruta legacy.
- CLI: `info`, `validate`, `render`, `benchmark`, `experiment`, `video`, `preview`, `version`, `help`.
- `seedlab video` renderiza frames deterministas `t = start + frame/fps` y los envía por pipe a `ffmpeg` externo
  (libx264 → yuv420p MP4, sin audio). `seedlab preview` abre ventana SDL3+Vulkan y anima seeds v3 en tiempo real
  (Space pausa/continúa, flechas sol, +/- exposición, R reset, S guarda `preview.png`, Esc salir).
- Muestras generadas (ignoradas por git): `landscape.png`, `coast.png`, `coast.mp4` (~2.5 MB, 8 s, 1280×720, 30 fps,
  240 frames), `experiments/run/`.

## Reglas que NO debes romper

1. **`shaders/common.slang` ↔ `synthesis::SceneUniforms`** (16 × 16 = 256 bytes; `static_assert`). Cambio en uno =
   cambio en el otro + `makeUniforms`. `camFwd.w` = tiempo, `cloudsA/cloudsB` = nubes + velocidad del agua plana,
   `waterA/waterB` = modelo de agua + parámetros espectrales, `info.z` = muestras AA, `info.w` = id de ecosistema.
   Binding 2 = `StructuredBuffer<Wave>` de 512 B (16 registros de 32 B) subido desde `CompiledScene::waveTable`.
2. **`src/synthesis/landscape.cpp` ↔ `shaders/landscape.slang`** implementan exactamente lo mismo: hashes/noise/fBm,
   `cloudNoise`, altura/normal del terreno, ray-march adaptativo, sombras, cielo/nubes, agua plana animada, agua
   espectral (`waterSample`/`waterSurface`), paletas (`ecosystemPalette`), niebla, ACES/gamma y offsets AA
   (`sampleOffset`). Si cambias una operación, cámbiala en ambos y mantén los tres backend-check pasando. No
   relajes los umbrales (MAE ≤ 3/255, PSNR ≥ 28 dB). Invariantes del agua espectral: `amplitude=0` ⇒ plano en
   `water.level` con gradiente nulo para todo `t`; altura acotada por `±amplitude`; tabla de olas determinista.
3. **Legacy intacto:** v2/v1 deben seguir cargando con canonical bytes, ids y píxeles originales. Con nubes
   desactivadas, `time=0` y paleta alpine, el render debe ser bit-idéntico al v2 previo.
4. **Seed estricto y versionado:** campos desconocidos = error; canonical JSON + SHA-256 = id; cualquier cambio de
   esquema sube versión y actualiza docs/tests/seeds. Actualmente `VERSION=4`, `LEGACY_VERSION=3`,
   `OLDEST_VERSION=1`. v4 añade `water.model` (`flat`/`spectral`) y `water.spectral`; v1/v2/v3 siguen cargando con
   agua plana legacy y sus hashes canónicos originales.
5. **Determinismo:** nada de reloj ni aleatoriedad de dirección/tiempo no explícita en síntesis; el tiempo entra
   como `time` (`--time`, `t = frame/fps`). Sin estado global mutable. Mismo seed + backend + resolución + samples
   + time + device/driver ⇒ mismos bytes.
6. **Frontera de módulos:** `seedlab_core` no depende de Vulkan/SDL; `seedlab_gpu` posee Vulkan/SDL; CLI y
   optimización hablan con `runtime::Session`.
7. **Dependencias mínimas:** nada de librerías/abstracciones sin caso de uso real. JSON y PNG son propios. `ffmpeg`
   es solo requisito opcional de runtime para vídeo. Documenta decisiones y mediciones antes de afirmar mejoras.

## Comandos

```powershell
pwsh build.ps1                     # configure + build + 8 tests CTest
pwsh build.ps1 -Run                # ... y renderiza landscape.png
pwsh build.ps1 -Clean
build\seedlab.exe render seeds\coast.seed.json --output coast.png
build\seedlab.exe render seeds\swell.seed.json --output swell.png
build\seedlab.exe render seeds\swell.seed.json --time 3.5 --output swell_t3.png
build\seedlab.exe render seeds\landscape.seed.json --samples 1 --output landscape_noaa.png
build\seedlab.exe video seeds\coast.seed.json --output coast.mp4
build\seedlab.exe preview seeds\coast.seed.json
build\seedlab.exe benchmark seeds\coast.seed.json --warmup 5 --frames 30
build\seedlab.exe benchmark seeds\swell.seed.json --warmup 5 --frames 30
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
| Swell v4 spectral ocean, 1280×720, 2 AA, 30 frames | 8.90 ms | 8.74 ms | 11.60 ms | 103.59 MPix/s | 7.9 MiB |
| Coast v3, 1280×720, 2 AA, 30 frames | 8.16 ms | 8.01 ms | 10.76 ms | 112.98 MPix/s | 8.1 MiB |
| Lake v2, 1280×720, 4 AA, 60 frames | 18.87 ms | 18.70 ms | 20.34 ms | 48.84 MPix/s | 9.8 MiB |
| Lake v2, 1280×720, 1 AA, 60 frames | 4.64 ms | 4.50 ms | 5.13 ms | 198.79 MPix/s | 9.8 MiB |
| Lake v2, 1920×1080, 4 AA, 30 frames | 38.89 ms | 38.71 ms | 40.87 ms | 53.32 MPix/s | 14.4 MiB |
| Vídeo coast, 720p, 2 AA, 30 fps, 240 frames | — | — | — | 31.4 ms/frame (7.53 s total) | — |

- App ejecutable: `seedlab.exe` 3,07 MiB (3.222.528 bytes) + shader `landscape.main.spv` 99,9 KiB (102.268 bytes)
  ≈ **3,17 MiB**, sin DLLs propias (SDL3 estática, Vulkan cargado con volk).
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
  fase 1 (océano espectral Fourier, puro `t`) completada en v4; siguiente fase: shallow water 2D con estado y
  paso fijo determinista (equilibrio hidrostático, conservación de masa, CFL/convergencia), luego óptica del agua
  (refracción/absorción) y termodinámica/volumétricos; electromagnetismo diferido.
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
