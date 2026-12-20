# SeedLab — guía de tareas: Synthesis Engine

Esta guía convierte la dirección acordada (D como visión, B como principio de ingeniería) en un plan de trabajo incremental sobre el repositorio existente. Vive en `docs/plans/synthesis-engine/` y el estado real del checkout manda sobre la instantánea de referencia.

## Contenido

- `TASK_GUIDE.md`: guía principal de la tarea. Úsala como contexto de trabajo y referencia de alcance.
- `IMPLEMENTATION_PLAN.md`: arquitectura propuesta, fases, alcance del MVP y criterios de aceptación.
- `REPOSITORY_BASELINE.md`: auditoría resumida del estado observado de `David7ce/SeedLab` en D37.

## Cómo utilizarlo

1. Trabaja sobre el repositorio local `David7ce/SeedLab`.
2. Comprueba `git status`, la rama y el HEAD reales antes de tocar nada; respeta cambios locales existentes.
3. Usa `TASK_GUIDE.md` como guía principal y consulta `IMPLEMENTATION_PLAN.md` y `REPOSITORY_BASELINE.md` como contexto.
4. Mantén el alcance acotado del MVP y actualiza la documentación/roadmap con hechos comprobados.

La guía no contiene código copiado del repositorio ni modifica GitHub. Las referencias a archivos y commits son una instantánea de auditoría; el agente debe comprobar el estado real de su checkout antes de actuar.

## Prioridad de la primera entrega

Construir un primer ciclo de síntesis asistida por IA, reutilizando seeds v13, adaptadores LLM, renderer, experimentación y métricas existentes. No intentar todavía generación arbitraria de C++/Slang ni un sistema multi-dominio.
