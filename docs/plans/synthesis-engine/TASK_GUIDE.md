# Guía de tareas — SeedLab Synthesis Engine (D como visión, B como núcleo)

Trabaja sobre el repositorio local `David7ce/SeedLab`. Tu objetivo es implementar el primer paso de un sistema de síntesis computacional asistido por IA, no ampliar indiscriminadamente los efectos gráficos ni reescribir el proyecto.

Lee primero `IMPLEMENTATION_PLAN.md` y `REPOSITORY_BASELINE.md` de esta carpeta. Después sigue las instrucciones de `AGENTS.md` del propio repositorio y lee los documentos que exige. Si hay contradicciones, prevalecen las reglas e invariantes vigentes del repositorio hasta que documentes una decisión explícita.

## A. Antes de editar

1. Ejecuta y revisa `git status --short`, `git branch --show-current`, `git log -5 --oneline` y confirma el HEAD actual. No sobrescribas cambios locales del usuario.
2. Comprueba si el checkout está por delante del commit de referencia D37 `8c663c81345fae4649a770818826cbaa318cb75e`; usa el código y documentación actuales, no la instantánea del paquete, como fuente de verdad.
3. Lee `AGENTS.md`, `README.md`, `docs/ARCHITECTURE.md`, `docs/DECISIONS.md`, `docs/SEED_FORMAT.md`, `docs/BENCHMARKS.md`, `docs/EXPERIMENTS.md`, `docs/ROADMAP.md`, `docs/RESEARCH.md`, `docs/HANDOFF.md`, `CMakeLists.txt` y `.github/workflows/ci.yml`.
4. Inspecciona la implementación real de `src/synthesis/{authoring,generate,explore}.*`, `src/optimization/{experiment,metrics,benchmark}.*`, `src/runtime/*`, `src/graphics/*`, `src/cli/main.cpp`, `tests/*` y la ruta de preview/contact sheets.
5. Repite baseline build/CTest si el entorno lo permite. Distingue tests pasados de tests omitidos por falta de dispositivo Vulkan.
6. Escribe primero una síntesis corta de auditoría y una propuesta de archivos/API. Si detectas que el MVP propuesto duplicaría una capacidad que ya existe en HEAD, reutilízala en vez de añadir otra.

## B. Objetivo de producto

La visión a largo plazo es D: un sistema capaz de producir distintos tipos de resultados computacionales y descubrir cómo obtenerlos eficientemente.

El principio inmediato es B: recibe un objetivo, propone soluciones, las ejecuta, mide resultados y usa esa evidencia para dirigir la siguiente exploración.

La primera aplicación sigue siendo el dominio landscape de SeedLab. La IA debe aprender a combinar y optimizar las capacidades existentes antes de intentar inventar un motor físico o gráfico nuevo.

**No empieces por añadir nubes, agua, vegetación u otros efectos a mano.** Las mejoras del motor que ya están en el roadmap siguen existiendo como un carril independiente; la tarea nueva es que SeedLab empiece a razonar/experimentar sobre cómo usar las capacidades que ya posee.

## C. Arquitectura que debes respetar

- `seed::Seed` v13 es actualmente la representación declarativa y ejecutable del dominio landscape. Reutilízala como IR actual.
- No añadas un `WorldIR` genérico paralelo en este MVP.
- Reutiliza el adaptador offline existente `authorSeed`, `HttpTransport`, validación estricta y provenance de `src/synthesis/authoring.*`.
- Reutiliza `generateSeed`, `generateCandidates`, `runtime::Session`, `compareImages`, las métricas y herramientas de salida actuales.
- Mantén separadas propuesta/autoría, ejecución y evaluación.
- Las llamadas al LLM solo ocurren por invocación explícita de un comando de autoría/síntesis. Render, benchmark, video y preview siguen sin IA en runtime.
- El sistema debe continuar operando sin API key ni conexión a red para las rutas deterministas.

## D. Implementación solicitada: Synthesis Loop v0

Implementa el primer vertical slice de extremo a extremo con tamaño acotado:

1. Un `GoalSpec` pequeño (o equivalente) que exprese prompt y constraints. No debe reemplazar ni alterar `seed::Seed`.
2. Un orquestador en `src/synthesis/` que genere candidatos con el adaptador actual (provider opcional si el código lo permite), valide cada seed, los ejecute con el runtime actual y recoja métricas.
3. Como mínimo, una ronda: prompt → lote de seeds → validate → render/measure → archive/report. Si el diseño queda limpio y los tests son razonables, añade una segunda ronda opcional que use el resumen estructurado de resultados como feedback al LLM. No conviertas una implementación pequeña en un sistema multiagente.
4. Usa constraints explícitos y verificables: por ejemplo límites de wall time/GPU time cuando estén disponibles. Energía solo cuando NVML dé una medición válida.
5. Permite referencia visual explícita (preferiblemente `--reference-seed` renderizada por el runtime) para comparar fidelidad. Si no existe referencia, no inventes una puntuación semántica de calidad visual. En ese caso reporta las métricas técnicas disponibles y deja la evaluación estética al contacto visual/humano.
6. Conserva métricas brutas y calcula Pareto solo sobre objetivos reales y configurados. Evita un score universal.
7. Guarda la ejecución en un directorio dedicado: seeds candidatas, imágenes, provenance de cada candidata, contact sheet si es viable y un `synthesis.json` autocontenido con prompt, provider/model, configuración, seed IDs, hashes, device/backend, métricas, constraints y estado factible/no factible.
8. No guardes el ganador automáticamente en `seeds/`; no sobrescribas seeds ni provenance existentes.
9. Añade un comando `seedlab synthesize` solo si encaja con la estructura CLI actual. No cambies la semántica de `generate` ni `experiment`.
10. Acota máximos de candidatos/rondas/tiempo, valida entradas y produce errores claros. No hacer llamadas paralelas al provider en la primera versión salvo que haya una necesidad demostrada.

### Punto crítico: evaluación

La implementación actual de `experiment` usa una fórmula concreta para explorar optimizaciones relativas a la imagen base (`wall_ms_mean * (1 + 8 * mean_abs_error)`) y una frontera de Pareto de tiempo/MAE. Esa puntuación NO representa calidad semántica del prompt ni calidad visual universal.

No reutilices ni cambies silenciosamente esa fórmula para el nuevo sistema. Conserva el comportamiento anterior y crea una evaluación explícita para la nueva función. No afirmes que la candidata “cumple el prompt” por el mero hecho de generar una seed válida.

## E. Tests y robustez

- Inyecta `HttpTransport` y cubre el flujo con mocks/fakes; CI no debe requerir una API real.
- Testea: prompt/constraints, salida malformada, seed inválida, reparación/error, límites de candidatos, determinismo de las partes no-LLM, provenance, factibilidad, Pareto y persistencia.
- Testea al menos una ruta CPU de baja resolución, sin GPU ni proveedor real.
- Cada seed debe validarse antes de ejecutar.
- Mantén los invariantes CPU/GPU, tests de física, hashes y versiones históricas.
- No rebajes thresholds ni cambies referencias para hacer pasar pruebas.
- No generes código C++/Slang arbitrario todavía. La salida del modelo en el MVP es estrictamente Seed JSON estructurado.

## F. Trabajo pendiente ya existente: no lo pierdas de vista

Mantén como trabajo separado y visible:

1. **64K Intro:** validar en otra GPU/vendor (AMD/Intel).
2. **64K Intro:** evaluar smoke automatizado de ventana/audio. Los GitHub-hosted runners actuales no tienen un dispositivo Vulkan/audio adecuado. Puedes añadir un smoke local/manual; un job CI hardware debe ser opcional y depender de un self-hosted runner etiquetado. Una ventana visible o proceso vivo no demuestra que haya sonido audible. No declarar audio verificado sin evidencia de salida real.
3. **Motor principal:** nubes/atmósfera más ricas (volumen ligero/scattering) y TAA siguen siendo el siguiente trabajo del renderer según `docs/ROADMAP.md`. No lo marques como completado ni lo mezcles en esta entrega de síntesis. Mantén su estado y documenta sus riesgos/dependencias si procede.

El renderer 64K D37 es independiente. No alteres `intro64k/main.cpp`, `shaders/intro64k.slang`, `intro64k/shader_data.inc` ni el límite ≤65.536 bytes salvo que sea imprescindible para una tarea explícita y aislada.

## G. Guardrails

- YAGNI + KISS + DIY.
- Sin LangChain, AutoGen, CrewAI, frameworks de agentes, vector DB, DB server, cloud runtime, daemon o microservicios.
- Sin LLM obligatorio en build, render, runtime, preview o CI.
- No entrenar modelos propios en este MVP.
- No crear abstracciones multi-dominio vacías: generalizar solo tras un segundo caso de uso real.
- No alterar seeds v1–v13 ni hashes legacy.
- No modificar AGENTS.md para eliminar restricciones existentes sin una decisión explícita del propietario.
- No hacer claims de compatibilidad AMD/Intel o GPU/audio CI sin hardware y pruebas reales.

## H. Documentación y cierre

Añade:

- Un documento breve `docs/SYNTHESIS_ENGINE.md` que describa el ciclo y sus límites.
- Un ADR nuevo en `docs/DECISIONS.md` usando el siguiente número disponible (probablemente D38, pero confírmalo).
- Actualizaciones puntuales de `docs/ROADMAP.md` y `docs/HANDOFF.md` sin borrar tareas pendientes previas.

Al terminar, informa:

1. Qué implementaste y qué decidiste no implementar.
2. Lista de archivos creados/modificados.
3. Comandos exactos de build, tests y smoke ejecutados.
4. Tests pasados, omitidos y motivo.
5. Métricas observadas con dispositivo/backend/resolución claramente identificados.
6. Estado de los pendientes AMD/Intel, ventana/audio, nubes/atmósfera y TAA.
7. Próximo paso técnico recomendado, sin presentar la visión D como si ya estuviera conseguida.

Empieza con la auditoría del checkout real. Después implementa el MVP acotado siguiendo estas instrucciones; no te limites a devolver una propuesta teórica.
