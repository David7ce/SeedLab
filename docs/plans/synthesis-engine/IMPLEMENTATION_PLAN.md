# SeedLab Synthesis Engine — plan de implementación

## 1. Dirección

**Visión a largo plazo (D):** un sistema generativo que pueda producir distintas clases de resultados computacionales y encontrar representaciones/algoritmos eficientes para conseguirlos.

**Principio de ingeniería (B):** el sistema recibe un objetivo, formula soluciones candidatas, las ejecuta, mide sus resultados y utiliza esa evidencia para decidir qué explorar después.

No se debe construir D de golpe. El primer dominio sigue siendo el mundo procedural de SeedLab. La IA será una parte opcional de autoría y búsqueda, no una dependencia del runtime.

## 2. Qué significa “inferir” en esta fase

Hoy una persona decide implementar una nueva característica, por ejemplo nubes, agua o vegetación, y después programa esa característica.

La dirección nueva cambia el flujo: dado un objetivo, SeedLab intenta seleccionar y combinar las capacidades existentes, modificar parámetros, generar variantes y evaluar los resultados. Solo cuando la evidencia muestre un límite real de las capacidades actuales se investiga un algoritmo u operador nuevo.

Esto **no** implica que la IA deba inventar por sí sola toda la física ni escribir código arbitrario desde el primer día.

## 3. Arquitectura incremental

```text
GoalSpec (petición + restricciones explícitas)
          |
          v
Candidate Proposers
  - LLM authoring existente (opcional)
  - mutaciones deterministas existentes
  - más adelante: nuevos algoritmos/operadores
          |
          v
Seed v13 (representación ejecutable del dominio actual)
          |
          v
Validator -> Runtime Session -> CPU/GPU renderer
          |
          v
Evaluator
  - cumplimiento de restricciones duras
  - tiempo CPU/wall/GPU cuando esté disponible
  - energía NVML cuando esté disponible
  - métricas perceptuales frente a referencia explícita, si existe
  - determinismo, validez, errores
          |
          v
Pareto/frontier + feedback estructurado
          |
          v
Synthesis Archive (JSON + seeds + renders + provenance)
          |
          +------> siguiente ronda de propuestas
```

### Regla de representación

No crear todavía un `WorldIR` genérico paralelo a `seed::Seed`. La seed v13 ya es el IR declarativo del dominio landscape y tiene parser, validación, canonicalización, hash, renderer CPU/GPU y compatibilidad histórica.

Crear un `GoalSpec` pequeño y versionado separado de la seed solo para expresar:

- texto de intención;
- provider/model opcional;
- número máximo de candidatos/rondas;
- resolución, backend y opciones de render;
- límites duros como `max_wall_ms` o `max_gpu_ms` cuando se midan;
- referencia visual opcional (preferentemente otra seed renderizada por el runtime actual);
- objetivos a minimizar/maximizar explícitos.

No convertir `GoalSpec` en un lenguaje universal ni introducir un DSL genérico.

## 4. Fases

### Fase 0 — Auditoría y baseline

- Leer `AGENTS.md` y los documentos que este exige.
- Comprobar branch, HEAD, estado del working tree y cambios locales.
- Identificar las APIs reales de `authoring`, `generate`, `explore`, `runExperiment`, `Session`, métricas, contact sheets y CLI.
- Repetir build y CTest antes de cambiar código cuando el entorno lo permita.
- Registrar qué pruebas de GPU están ejecutándose y cuáles se omiten.

**Salida:** breve nota de auditoría y un ADR nuevo (D38 o siguiente número libre) que documente el alcance de la primera etapa. No asumir que esta instantánea coincide con el checkout actual.

### Fase 1 — Synthesis Loop v0 (primer MVP)

Objetivo: unir las capacidades existentes en un ciclo verificable de generación → ejecución → evaluación → feedback.

1. Añadir una API orquestadora pequeña en `src/synthesis/` (nombre sugerido `synthesize.*`; adaptarlo a las convenciones del proyecto).
2. Aceptar un objetivo textual, constraints explícitos, provider opcional y límites de coste/candidatos/rondas.
3. Reutilizar `authorSeed` y su `HttpTransport`; no duplicar adaptadores, gestión de credenciales, parsing ni provenance.
4. Reutilizar `seed::loadSeedString`/validación estricta. Solo se aceptan seeds válidas de la versión actual.
5. Generar un primer lote de candidatos; renderizarlos con `runtime::Session` y medirlos con las herramientas existentes.
6. Construir un resumen estructurado de resultados y, si hay una segunda ronda, incluir ese feedback en el siguiente prompt para pedir propuestas mejores bajo las mismas restricciones.
7. Conservar datos brutos y provenance: prompt, provider/model, parámetros, seed IDs, hashes de imagen, backend/device, resolución, tiempos, energía si disponible, métricas y estado de las restricciones.
8. Crear una salida reproducible: `synthesis.json`, `candidate_*.seed.json`, `candidate_*.png`, `*.provenance.json` y/o contact sheet reutilizando `sheet.hpp`.
9. Mostrar la frontera de Pareto usando solo objetivos realmente medidos. No forzar una puntuación escalar universal.
10. Nunca guardar automáticamente el “ganador” dentro de `seeds/` ni sobrescribir seeds existentes. La aceptación final queda al usuario.

La primera entrega puede limitar el máximo de rondas a 1–2. Mantener el número de llamadas al LLM visible y acotado. Si la implementación de feedback multi-ronda añade demasiada complejidad, completar primero una sola ronda con persistencia de resultados y dejar la segunda ronda detrás de una opción explícita.

### Fase 2 — Búsqueda guiada y optimización multiobjetivo

- Ampliar gradualmente el espacio de mutaciones a parámetros existentes y combinaciones de operadores válidas.
- Mejorar `explore` para que la selección dependa de constraints y objetivos declarados, no de un score fijo.
- Mantener la búsqueda determinista cuando el seed de experimento esté fijado.
- Calcular la frontera de Pareto para el conjunto real de objetivos (por ejemplo tiempo y error frente a referencia; energía solo si hay medición válida).
- Mantener la fórmula actual de `experiment` sin cambios incompatibles; cualquier cambio semántico debe tener decisión, tests y migración explícitos.

### Fase 3 — Descubrimiento de operadores/algoritmos

- Permitir que la IA proponga estructuras y combinaciones de operadores ya registrados.
- Solo después, permitir variantes de algoritmos o kernels Slang generados.
- Cada candidato generado debe compilar, pasar validaciones, ejecutarse con límites y compararse con una baseline.
- Mantener CPU reference/paridad cuando aplique. Si no existe referencia CPU para un operador nuevo, declararlo explícitamente y proponer cómo verificarlo.
- No ejecutar código libre generado por el LLM dentro del proceso principal.

### Fase 4 — Generalización (visión D)

- Separar conceptos comunes únicamente cuando haya al menos un segundo dominio real que lo justifique.
- No diseñar hoy abstracciones vacías para física, audio, señales u otros dominios que todavía no participan en el caso de uso.

## 5. Evaluación: regla crítica

La puntuación actual de `experiment`:

`wall_ms_mean * (1 + 8 * mean_abs_error)`

mide un compromiso particular entre tiempo y diferencia respecto a una imagen base. No mide si un paisaje se parece al prompt, si una simulación es físicamente correcta o si una composición es artísticamente mejor.

Para el nuevo flujo:

- Las restricciones duras se expresan explícitamente (por ejemplo `wall_ms <= X`).
- Las métricas se conservan por separado y sin ocultarlas detrás de un score único.
- SSIM/MAE/edge_mae solo expresan fidelidad estructural respecto a una referencia renderizada explícita; no son una medida universal de calidad.
- Sin una referencia visual, no inventar una métrica numérica de “calidad semántica”. Usar revisión humana/contact sheet en la primera versión.
- La evaluación con un modelo de visión puede ser una fase futura, separada y etiquetada como heurística; no sustituye pruebas físicas ni métricas deterministas.
- No declarar una solución “óptima” sin definir el conjunto de objetivos, constraints y población explorada. Como máximo: “mejor candidata observada bajo estos límites”.

## 6. IA, determinismo y seguridad

- La llamada al LLM solo ocurre cuando el usuario invoca explícitamente el comando de síntesis/autoría.
- Render, benchmark, preview y reproducción siguen siendo deterministas y no llaman a proveedores.
- Reutilizar las claves de entorno existentes (`DEEPSEEK_API_KEY`, `ANTHROPIC_API_KEY`) y el transporte actual; nunca pasar claves por argv ni escribirlas en logs/provenance.
- Persistir proveedor, modelo, prompt, intentos, seed IDs y respuesta normalizada suficiente para auditar el origen; no persistir secretos.
- Tratar la salida del modelo como entrada no confiable: JSON estricto, límites de tamaño, validación de seed, límites de candidatos, timeout y errores claros.
- Para la primera versión, la IA solo puede devolver seeds/planes estructurados. Nada de C++, Slang, scripts ni ejecución arbitraria.
- Usar `HttpTransport` inyectable y tests con transport falso: CI no debe necesitar API keys ni conexiones reales.

## 7. CLI sugerida

Evaluar un comando separado `seedlab synthesize` para no sobrecargar `generate` ni cambiar la semántica de `experiment`.

Forma conceptual (adaptar a los patrones de `main.cpp`):

```text
seedlab synthesize --prompt "..." --provider deepseek|claude \
  --variants 4 --rounds 1 --seed 123 --backend gpu \
  --max-wall-ms 16 --output experiments/synthesis-run
```

- El provider debe ser opcional si se permiten candidatos puramente procedurales.
- `--rounds` y `--variants` deben tener máximos conservadores y documentados.
- Si se requiere referencia para optimizar fidelidad, expresarla como `--reference-seed PATH`.
- El sistema debe informar claramente de cualquier objetivo no medible en el entorno (por ejemplo energía sin NVML o GPU timing inválido).
- El comando debe guardar artefactos, no auto-instalar la seed ganadora.

No implementar exactamente esta sintaxis si las convenciones actuales aconsejan otra; mantener el significado y YAGNI.

## 8. Carril separado: trabajo pendiente del motor y D37

No borrar ni sustituir estas tareas por el trabajo de IA:

### 64K Intro / plataforma

- Validar la intro en otra GPU/vendor (AMD/Intel) cuando exista hardware real disponible.
- Investigar smoke automatizado de ventana/audio. Los hosted runners actuales no proporcionan un dispositivo Vulkan/audio apropiado. Es aceptable añadir primero un script smoke local/manual y dejar CI hardware detrás de un runner self-hosted etiquetado y opcional.
- Una prueba de ventana/proceso no equivale a verificar salida de audio. No afirmar reproducción física sin una comprobación apropiada (dispositivo de salida/loopback o instrumentación fiable).
- No confundir llvmpipe con validación AMD/Intel.

### Motor principal

- Mantener nubes/atmósfera más ricas (volumen ligero/scattering) y TAA como trabajo P1 separado.
- No implementarlos en este primer cambio de síntesis, ni marcarlos como completados. Documentar dependencias y riesgos si la nueva arquitectura afecta al renderer temporal.
- Cuando se aborden, medir el coste y mantener las rutas legacy/hashes cuando aplique. TAA requiere estudiar historial temporal, movimiento/cámara, reset de acumulación y validez de comparación CPU/GPU; no es un simple cambio cosmético.

## 9. No hacer

- No reescribir `seed::Seed` ni romper seeds v1–v13.
- No crear un `WorldIR` redundante en paralelo a Seed v13.
- No convertir SeedLab en un motor de juego/editor 3D/dashboard.
- No añadir LangChain, AutoGen, CrewAI, bases vectoriales, bases de datos, servicios cloud, microservicios ni daemon de agentes.
- No añadir dependencias pesadas si se puede resolver con C++23 y utilidades propias existentes.
- No hacer mandatory el LLM en build/runtime/CI.
- No generar ni ejecutar libremente código del modelo.
- No optimizar basándose en una sola métrica oculta.
- No modificar el binario/shader 64K por accidente desde los cambios del motor principal.
- No cambiar thresholds, hashes de referencia ni tests para ocultar regresiones.

## 10. Criterios de aceptación del MVP

- Existe una API de síntesis testeable sin red y sin API key.
- Puede producir al menos un lote de seeds válidas desde un prompt usando el adaptador actual (con transporte simulado en tests).
- Cada candidata se valida antes de entrar al renderer.
- El flujo puede renderizar y medir candidatos usando `Session` y las métricas existentes.
- Produce un informe JSON autocontenido, imágenes y contact sheet/ranking si es viable.
- Registra constraints y distingue factualmente candidatas factibles/no factibles.
- No inventa métrica semántica de calidad cuando no hay referencia/evaluador.
- Si usa varias rondas, el feedback de la ronda anterior está registrado y modifica el prompt de la siguiente.
- No modifica automáticamente `seeds/`.
- Las pruebas existentes y los hashes legacy siguen intactos.
- El modo offline/procedural sigue funcionando si no hay provider configurado.
- Build, CTest, documentación y roadmap quedan actualizados con hechos comprobados.

## 11. Entregables

1. Informe inicial de auditoría y cualquier incompatibilidad observada con este plan.
2. ADR nuevo en `docs/DECISIONS.md` (siguiente número libre).
3. Documento técnico breve `docs/SYNTHESIS_ENGINE.md`.
4. MVP implementado en una rama/cambios acotados, incluyendo tests.
5. Actualización de `docs/ROADMAP.md` y `docs/HANDOFF.md` sin borrar pendientes anteriores.
6. Resumen final: archivos tocados, comandos ejecutados, tests pasados/omitidos, limitaciones, métricas y trabajo que queda pendiente.
