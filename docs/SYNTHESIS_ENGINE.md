# Synthesis Engine — Synthesis Loop v0 (D38)

`seedlab synthesize` is the first bounded implementation of the agreed direction (D as long-term vision,
B as engineering principle): an explicit goal produces candidate seeds, executes them, measures raw results,
checks constraints and records evidence that can feed a next proposal round. It does not turn SeedLab into a
game engine, an unconstrained code generator or a mandatory-LLM system.

Task guide and plan live in
[`docs/plans/synthesis-engine/`](plans/synthesis-engine/README.md): `TASK_GUIDE.md` (main guide),
`IMPLEMENTATION_PLAN.md` (phases, MVP scope, acceptance criteria) and `REPOSITORY_BASELINE.md` (D37 audit).

## Boundary and audit

- **No redundant `WorldIR`:** seed format v13 (`seed::Seed`) remains the declarative executable IR for the
  landscape domain. `synthesize` calls `seed::validateSeed`/`seed::seedId` and never mutates `seeds/`.
- **Reused capabilities:** `synthesis::authorSeed` + `HttpTransport` + approved providers and repair/provenance
  (D28/D31), deterministic `generateSeed` motifs (D30), `runtime::Session`, `optimization::compareImages` metrics
  (MAE/RMSE/PSNR/SSIM/edge_mae, D35), `cli::composeContactSheet` (`sheet.hpp`), `graphics::writePng`.
- **Separate from `experiment`:** `experiment` keeps its existing `wall_ms_mean * (1 + 8 * mean_abs_error)` score,
  outputs and tests. `synthesize` has no universal score and does not reuse that formula.
- **Runtime stays AI-free:** prompts/providers are used only when the user explicitly invokes the authoring path
  of `synthesize` (or `generate --prompt`). Render, benchmark, experiment, video and preview never call an LLM.
  Without `--provider`, `synthesize` works offline/deterministically with no API key or network.
- **Implementation location:** `src/synthesis/synthesize.{hpp,cpp}` is compiled into `seedlab_gpu` (like
  `optimization::experiment`) because it uses `runtime::Session`; `seedlab_core` stays Vulkan/SDL-free.

## Command

```text
seedlab synthesize --prompt TEXT [--provider deepseek|claude|opencode] [options]
```

- `--prompt TEXT` (required): textual goal, recorded as data (never executed as code).
- `--provider NAME`: optional approved provider (`deepseek` = DeepSeek V4.1 Flash 1214, `claude` =
  Claude Sonnet 5.6, `opencode` = DeepSeek V4.1 Flash 1214 through the logged-in OpenCode CLI subscription,
  D46). Omit it for deterministic procedural candidates; `deepseek`/`claude` use the existing offline `curl`
  transport and environment key names (`DEEPSEEK_API_KEY`, `ANTHROPIC_API_KEY`); `opencode` needs no API key.
- `--motif NAME`: procedural motif for offline `--proposer procedural` candidates (default `volcanic-coast`; see
  `generate --list-motifs`).
- `--proposer NAME`: `procedural` (default, `generateSeed`) or `mutations` (deterministic bounded mutations over
  a strict v13 parent seed) when offline; `crossover` for two-parent breeding; or `ai` with `--provider
  deepseek|claude|opencode` for registered-operator proposals. `mutations` requires `--base-seed PATH`, cannot be
  combined with `--provider`, and uses `--seed N` as the deterministic mutation seed. The parent seed is
  archived as `base.seed.json`; it is **not** an implicit reference (pass it also as `--reference-seed PATH` if
  MAE/SSIM/edge_mae against the parent are wanted).
- `--proposer ai --provider deepseek|claude|opencode` (D43, D46): optional offline AI proposer for structures/combinations of
  already registered operators. It requires one of the approved providers (D28) and cannot be combined with
  `--base-seed`, `--partner-seed` or a non-default `--mutation-space`. The model receives the normal strict v13
  authoring prompt plus a static catalog of registered `world.operations` kinds, `world.geometry` primitives and
  combine/transform fields, registered water models and ecosystems; it is told to return only strict v13 seed
  JSON using those names, never code/scripts/URLs or unknown fields. Responses still go through `authorSeed`'s
  strict validation/repair and `synthesize`'s validation before rendering. `--proposer procedural --provider ...`
  remains the generic LLM authoring path. Live provider calls are never required in build/tests/CI.
- `--mutation-space NAME`: execution space for `--proposer mutations`: `execution` (default; legacy four
  execution knobs, unchanged D39 behavior via `generateCandidates`), `visual` (one bounded single-knob mutation
  of terrain/sun/atmosphere, plus clouds coverage/opacity when clouds are enabled and water spectral/shallow
  amplitudes when applicable; no-op/clamped-away draws are rejected) or `mixed` (alternates execution and view
  mutation attempts). Visual mutation strings look like `sun.elevation_degrees=18` or `terrain.amplitude=26.4`.
- `--proposer crossover`, `--partner-seed PATH`, `--mutation-space world`, `--mutations N`: phase 2c (D41), see
  "World mutations and crossover" below.
- `--variants N`: candidates per round, `1..8` (default `2`).
- `--rounds N`: proposal rounds, `1..2` (default `1`). For `--provider`, round 2 appends a structured summary of
  round-1 results (status, seed id, feasibility, wall/GPU means, reference metrics, unmet constraints) as LLM
  feedback. For `--proposer mutations` (offline), round 2 is a deterministic **guided** round: it selects parents
  from round-1 candidates using feasibility + local Pareto first (fallback: all feasible round-1 candidates, then
  all rendered round-1 candidates, then the archived base), cycles selected parents across slots and generates a
  derived deterministic mutation around each parent. Both round prompts (and `feedback_included`) are recorded;
  guided mutation rounds keep `feedback_included=false` (no LLM prompt feedback) and record `parent_seeds`.
- `--attempts N`: LLM authoring/repair attempts per candidate, `1..16` (default `3`).
- `--seed N`: base seed number (default `1`).
- `--reference-seed PATH`: optional strict current-version (v13) seed rendered by the runtime; enables fidelity
  metrics against that explicit reference. Legacy v1–v12 seeds are rejected as reference seeds.
- `--max-wall-ms F`, `--max-gpu-ms F`: hard per-candidate constraints on mean wall / GPU pass time.
- `--objectives LIST`: comma list of `wall_ms`, `gpu_ms`, `mae`, `ssim`, `edge_mae`. Default: `wall_ms`
  without a reference, `wall_ms,mae` with a reference. `mae`/`ssim`/`edge_mae` require `--reference-seed`;
  `gpu_ms` requires a GPU backend with Vulkan timestamp support.
- `--warmup N` (default `1`, `0..10000`) and `--frames N` (default `3`, `1..10000`): measurement protocol per
  rendered candidate: warmup renders (no readback), timed renders (readback off; wall + GPU when timestamps are
  valid), then two readback renders for image/hash and determinism.
- `--output DIR` (default `experiments/synthesis`), `--sheet-columns N` (`1..16`, default `3`).
- Common render options: `--backend gpu|cpu` (default `gpu`), `--width/--height/--scale/--threads/--samples/--time`,
  `--shaders DIR`, `--validate`. Resolution: explicit `--width/--height`, else resolved from the reference seed when
  present, else from the first valid candidate; that resolution is then locked for all renders so metrics compare
  equal-sized images. Candidates keep their own `execution.samples` unless `--samples` is passed.

Bounded limits: at most `8 variants × 2 rounds = 16` candidates per run, prompt ≤ 16,384 characters, sequential
provider calls only (no parallel provider requests), no arbitrary C++/Slang/scripts accepted from the model.

## Loop

1. Validate goal/options, provider (if any), transport (if provider), reference seed (if any) and objectives
   before creating the output directory.
2. Render and archive the reference (`reference.seed.json`, `reference.png`) when provided.
3. For each round and each variant slot:
   - **Propose:** procedural `generateSeed(motif, seedNumber, variant)` (offline), deterministic mutations via
     `explore::generateMutationCandidates` (`--proposer mutations`; round 1 from the archived base, round 2 from
     guided parents), or `authorSeed` through the supplied `HttpTransport` (explicit provider; `--proposer ai`
     adds the registered-operator catalog as extra system-prompt constraints). Mutations vary
     execution knobs (`max_steps`, `shadow_steps`, `terrain.octaves`, `execution.samples`) and/or bounded visual
     knobs (terrain/sun/atmosphere, applicable clouds/water amplitude); the exact mutation string and immediate
     parent are stored in provenance and `synthesis.json`. Authoring/proposal failures (malformed replies after
     all repair attempts, transport errors, fewer unique mutations, no guided mutation or an AI proposal below
     `--min-difference`) are recorded per candidate as `proposal_failed`; other candidates continue.
   - **Validate:** every seed is checked with `seed::validateSeed` (strict v13) before it enters the renderer;
     invalid seeds are recorded as `validation_failed` and not rendered.
   - **Render/measure:** `runtime::Session` renders the candidate with locked dimensions; raw wall/GPU stats,
     image hash, determinism, resolution, samples and time are stored.
   - **Fidelity metrics:** only when a reference exists (`mean_abs_error`, `rmse`, `psnr_db`, `ssim`, `edge_mae`,
     `identical`). Without a reference, metrics are `null` and no semantic quality score is invented.
   - **Constraints:** each configured constraint gets a check (`pass`/`fail`/`unavailable`). Overall feasibility:
     `feasible` (all pass, or none configured), `infeasible` (any fail), `unverified` (an unmeasurable constraint,
     e.g. `max_gpu_ms` without valid GPU timestamps). Failed proposals are `not_evaluated`.
4. **Pareto:** only over feasible rendered candidates that have all configured objective values, using raw
   objective directions (minimize wall/GPU/MAE/edge_mae, maximize SSIM). No scalar score; no single "best"
   candidate is promoted or written to `seeds/`.
5. **Archive:** writes candidate seeds, PNGs, provenance, optional reference files, a labeled contact sheet
   (`sheet.png`) when at least one candidate rendered, and `synthesis.json`.

## Archive contents

| File | Contents |
| --- | --- |
| `synthesis.json` | self-contained record: format `seedlab.synthesis` v1, goal (`spec_version`, prompt, provider, motif, seed, variants, rounds, max attempts, sheet columns, constraints, objectives), config (backend/device/api/driver/resolution/time/warmup/frames), `reference` or `null`, `rounds` (prompt, feedback flag, labels), `candidates` array, `summary` (counts, Pareto labels, sheet file/resolution) |
| `candidate_XX.seed.json` | pretty strict v13 candidate seed (only for validated seeds) |
| `candidate_XX.provenance.json` | authorship: `authoring` (`llm` or `procedural`), optional `proposer: "ai"` for D43 proposals, prompt actually used (including round feedback), provider/model/api_model, seed/variant, attempts/repaired, seed id, motif for procedural, `visible_difference` when probed |
| `candidate_XX.png` | candidate render |
| `base.seed.json` | parent strict v13 seed for `--proposer mutations` (not an implicit reference) |
| `reference.seed.json`, `reference.png` | reference seed copy and render when `--reference-seed` is used |
| `sheet.png` | labeled contact sheet of rendered candidates (tiles + HUD labels; `--sheet-columns`) |

`synthesis.json` candidate records contain label/round/variant, `status` (`rendered`/`proposal_failed`/
`validation_failed`), `error` (or `null`), authoring block (`kind` `procedural`/`llm`/`mutation`, optional
`proposer: "ai"`, plus `motif`, `mutation`, `parent_seed_id`, `parent_label`), seed/image/provenance file names
and hashes, raw stats, reference metrics (or `null`), constraint checks, feasibility, objective values and
`pareto`. Top-level `base` is `null` or `{seed_id, seed_file}`; goal records `proposer`, `mutation_space`
(`execution`/`visual`/`mixed`), `min_difference` and `difference_probe` for `world`/`crossover`/`ai`, and
`base_seed_file` when applicable; rounds record `parent_seeds` (`{label, seed_id}`; `base` in round 1, selected
parent pool in guided round 2).
Timings are hardware/load dependent; seed ids, PNGs and structural metrics are the deterministic parts.

## World mutations and crossover (phase 2c, D41)

Both live in `src/synthesis/breed.{hpp,cpp}` (core library, no renderer). Every child must pass `validateSeed`
and a strict `loadSeedString` round trip with an unchanged canonical form before it is proposed; `synthesize`
validates it again before rendering. A draw that fails is discarded and redrawn from the same PCG32 stream.

**`--proposer mutations --mutation-space world`** applies `--mutations N` (1..8, default 1) changes per child, only
inside `world`: nudge one numeric field of an operation or shape, add an operation or shape (placed near the camera
target), remove one, or switch a non-first shape between union and subtract (`intersect` is not generated: with a
distant shape it silently erases all geometry). It works with guided `--rounds 2`. The `execution`, `visual` and
`mixed` spaces are unchanged.

**`--proposer crossover --base-seed A --partner-seed B`** (single round) takes each gene whole from one parent, so
coupled settings stay coherent:

| Gene | Fields |
| --- | --- |
| landform | `seed` (noise), `terrain`, `camera`, `water.level` |
| sky | `sun`, `atmosphere`, `clouds` |
| ecosystem | `ecosystem` |
| water | `water` (except level), `fields`, `objects`, `animation` |
| world.relief / volcanic / cave / surface / flora / weather | the operations of those kinds (river with valley; lava and plume with their volcano) |
| world.geometry | A, B or A followed by B (only if it fits, adds something and B has no `intersect`) |

`resolution` and `execution` always come from A. A child that equals either parent is rejected (identical parents
yield `proposal_failed`), then `--mutations N` world changes (0..8, default 1) are applied.

**Provenance.** `changes` lists every inherited gene (`<- A` / `<- B`) and every mutation in order, with old and
new values, or all values of an added/removed item. Crossover sidecars also carry `parent_a_seed_id` and
`parent_b_seed_id`; `synthesis.json` adds `partner`, `goal.partner_seed_file`, `goal.mutations_per_child` and
`authoring.partner_seed_id`/`changes`. The archive adds `partner.seed.json`, `base.png`, `partner.png`, and the
contact sheet starts with the two parents.

**Demo** (reproducible; seed ids and PNG bytes repeat on the same device/driver, timings and the `wall_ms` Pareto
flag do not):

```powershell
build\seedlab.exe synthesize --prompt "two small worlds as digital DNA" --proposer crossover --base-seed seeds\dna_isle.seed.json --partner-seed seeds\dna_peaks.seed.json --variants 6 --mutations 2 --min-difference default --seed 7 --width 400 --height 225 --time 3 --sheet-columns 4 --output experiments\dna-demo
```

## Visible difference (phase 3, first step, D42)

`src/synthesis/difference.{hpp,cpp}` measures how different a `world` or `crossover` child looks: both seeds are
rendered by the CPU reference at 96x54, 1 sample, at the run's `--time`, and the value is the fraction of pixels
where any RGB channel differs by more than 24/255. It is computed against each immediate parent, and the nearest of
parents and earlier accepted children is kept. `synthesis.json` records `difference_probe` (settings,
`rejected_similar`), `goal.min_difference` and `candidates[].visible_difference`; provenance sidecars carry the same
`visible_difference` object.

`--min-difference F|default` redraws children whose nearest value is below `F`. Without it the value is only
recorded and the children are exactly those of phase 2c. Redrawing filters the same random stream, so the result is
the first accepted children of the ungated sequence; if the attempt budget runs out the slot is `proposal_failed`.
The probe is CPU only, so GPU and CPU runs accept the same children. A value within rounding of the threshold could
differ between compilers.

For `--proposer ai` (D43), `--min-difference` is also allowed (`default` picks 0.003 like `world`): an AI
proposal is probed against earlier accepted children; the first child has no probes (`nearest: 2.0`,
`nearest_label: "none"`). A too-similar proposal is recorded as `proposal_failed` and counted in
`difference_probe.rejected_similar`; it is not redrawn, so provider calls stay bounded to one proposal per slot
(plus repair attempts). Without `--min-difference`, `visible_difference` is recorded only.

### How the defaults were chosen (2026-12-21)

Pairs were rendered both as probes and at 400x225 and judged by eye. This is one judge and a small sample, not a
perceptual study.

- **Changed pixels, not mean error.** MAE ranked a faint whole-frame shift above some clearly visible local
  changes.
- **Delta 24/255.** At 8/255, look-alike crossover pairs scored 0.28-0.44 because a slight water tint moves every
  water pixel; at 24/255 they score about 0.01.
- **`world` 0.003.** 48 single-change world mutations over six bases: the 10 judged obviously different score
  0.0037 or more, identical and indistinguishable ones fall below, and subtle but real changes are on both sides.
- **`crossover` 0.05.** Nearest neighbours among 49 distinct isle x peaks seeds: pairs that read as the same world
  score about 0.035 or less. Checked on another experiment seed, glacier x canyon and archipelago x rings: every
  child of the three sheets could be told apart (lowest accepted value 0.053).

Limits: it compares pixels, not content. Two children with the same landform and different snow can pass, and a
small but striking object (a plume, a removed ring) scores under the crossover default.

## Evaluation policy

- Constraints are explicit and verifiable: mean wall time (always measured) and mean GPU pass time (only when
  every timed render reports valid Vulkan timestamps; otherwise `unavailable` → `unverified`).
- No energy constraint in v0: NVML energy remains available through `seedlab benchmark`; a future synthesis
  iteration may add it only when a valid measurement exists (never as a fabricated pass).
- No automatic semantic quality score: without a reference, raw technical metrics plus the contact sheet are
  recorded for human/visual review; with a reference, MAE/SSIM/edge_mae measure fidelity to that reference only,
  not general quality or prompt adherence.
- Raw metrics remain separate from Pareto eligibility; infeasible/unverified candidates keep their raw records.

## Tests and verified measurements

New test `synthesis-engine-tests` (`tests/synthesis_engine_tests.cpp`, linked to `seedlab_gpu` but running the
CPU `runtime::Session` path without Vulkan or network) covers: objective parsing/directions, goal/option/limit and
provider validation, missing/invalid reference rejection, offline procedural run with archive/contact sheet and no
`best.seed.json`, deterministic re-run (same seed ids, image hashes, seed and PNG bytes), reference fidelity and
deterministic single-objective Pareto dominance, wall constraint fail, GPU constraint `unavailable` →
`unverified`, fake DeepSeek transport with two rounds and feedback prompt provenance, malformed-reply repair
(attempts=2, repaired=true), per-candidate `proposal_failed` while another candidate succeeds, and the D39
mutation proposer (base validation/archive, deterministic mutation strings/seed ids/images, provenance
`authoring=mutation` + `mutation` + `base_seed_id`, reference Pareto vs parent, base not implicit reference),
and D40 mutation spaces + guided round 2 (visual/mixed validity/determinism in `optimization-tests`; parent
selection from feasible/local-Pareto round-1 candidates, parent labels/ids in provenance/JSON, infeasible fallback
and deterministic re-run in `synthesis-engine-tests`), and the D43 AI proposer with a fake transport (provider
requirement/validation, registered-operator catalog in the request body, `authorSeed` repair reuse, provenance
`authoring: llm` + `proposer: ai`, `synthesis.json` goal/probe fields, sibling probe comparison and
`--min-difference` rejection without extra calls).

- `pwsh build.ps1`: **25/25 CTest on Windows** (24 functional/parity/unit tests + Windows-only
  `intro64k-size`; `synthesis-engine-tests` ~3.4 s). On Linux CI `intro64k-size` is omitted, so 24 tests run
  after push (not re-run locally in this environment). Existing `seed-tests`, `optimization-tests`,
  `synthesis-tests`, `backend-cpu-gpu-*` and legacy hashes are unchanged and pass.
- CLI smoke (CPU, `--width 64 --height 36 --samples 1 --warmup 0 --frames 1`, 2 procedural candidates,
  reference = generated v13 `volcanic-coast` seed 3): candidate-00 wall 26.758 ms, MAE 0, SSIM 1, edge 0;
  candidate-01 wall 25.436 ms, MAE 0.05699, SSIM 0.6628, edge 0.02239; both feasible and on the 2-objective
  Pareto frontier; `sheet.png` 132×36; archive has seed/PNG/provenance/reference files.
- CLI smoke (RTX 2060 SUPER, Vulkan GPU backend, 320×180, 1 sample, warmup 1 / frames 3, objectives
  `wall_ms,gpu_ms,mae`, constraints 1000 ms each): candidate-00 wall 1.109 ms / GPU 0.948 ms / MAE 0 / SSIM 1 /
  edge 0; candidate-01 wall 1.793 ms / GPU 1.174 ms / MAE 0.06007 / SSIM 0.6914 / edge 0.01530; both feasible,
  Pareto `candidate-00` (dominates on all three objectives); sheet 644×180.
- CLI mutation smoke (D39; base = reference = generated v13 `volcanic-coast` seed 3 id `3d41cb16…`, `--seed 123`,
  3 variants, CPU 64×36 warmup 0/frames 1, objectives `wall_ms,mae`): mutations `max_steps=96 shadow_steps=16
  octaves=5 samples=2`, `96/6/7/2`, `48/16/6/8`; wall 27.219/27.949/28.454 ms; MAE 0.00346/0.00283/0.00907; SSIM
  0.9847/0.9850/0.9528; Pareto candidate-00 & candidate-01; sheet 200×36. GPU (320×180, warmup 1/frames 3,
  objectives `wall_ms,gpu_ms,mae`, constraints 1000 ms): wall 3.233/2.550/7.711 ms, GPU 2.578/2.170/6.882 ms,
  MAE 0.00344/0.00270/0.00463, SSIM 0.9760/0.9810/0.9720; all feasible; Pareto candidate-01; sheet 968×180.
  Base `base.seed.json` archived; no `seeds/` writes. These are small smoke checks, not benchmarks.
- CLI guided visual/mixed smoke (D40; same base/reference, `--seed 123`, 2 variants, 2 rounds, objectives
  `wall_ms,mae` CPU 64×36 warmup 0/frames 1): round 1 `terrain.base_frequency=0.01569989` (27.389 ms, MAE 0.01642,
  SSIM 0.8648) and `terrain.ridge_mix=0.62` (26.934 ms, MAE 0.00693, SSIM 0.9646, Pareto); round 2 selected parent
  candidate-01 and produced `terrain.warp=0.3` (25.990 ms, MAE 0.01512, Pareto) and `sun.intensity=1.495264`
  (28.161 ms, MAE 0.01494); sheet 132×76. GPU mixed (320×180 warmup 1/frames 3, objectives `wall_ms,gpu_ms,mae`,
  constraints 1000 ms): round 1 execution `max_steps=96 shadow_steps=16 octaves=5 samples=2` (wall 2.568 ms / GPU
  1.959 ms / MAE 0.00344, Pareto) and visual `terrain.base_frequency=0.009419934` (3.193/2.457 ms, MAE 0.02096);
  round 2 selected parent candidate-00 and produced `max_steps=192 shadow_steps=16 octaves=4 samples=2`
  (3.268/2.509 ms, MAE 0.00573) and `max_steps=80 shadow_steps=0 octaves=4 samples=4` (4.170/3.521 ms, MAE 0.00655);
  Pareto candidate-00; sheet 644×364. Small smoke checks, not benchmarks.
- Live API-key provider calls (`deepseek`/`claude`) are not made (no keys in this environment); those LLM paths
  are covered with fake transports, matching the existing authoring tests. The subscription route was exercised
  live on Windows (2026-12-31, OpenCode CLI 2.6.7, D46): one `--proposer ai --provider opencode` candidate at
  64x36 CPU (seed 1, warmup 0/frames 1, `--min-difference default`) returned on attempt 1 (`repaired=false`) a
  strict v13 seed (id `3a4a8465…`) using only registered world operations/geometry (volcano + lava, forest,
  clouds, columnar prism); it rendered feasible in 34.753 ms and was deterministic. This is a route smoke check,
  not a quality study.

## Limits and non-goals (v0)

- No arbitrary code/C++/Slang generation or execution from LLM output; the model output is strictly a Seed JSON
  candidate that must pass strict validation.
- No vision-model judge, no invented prompt-adherence score, no automatic acceptance into `seeds/`.
- Phases 2a-2c cover deterministic execution, visual and world mutations and two-parent crossover. D42 adds the
  visible-difference check and D43 adds an optional AI proposer restricted to combinations of already registered
  operators. There is no mutation/LLM hybrid round, no multi-round crossover, no energy constraint/vision judge,
  no new operators generated by the model and no generated algorithm/Slang kernel variants yet. Base seed is
  never an implicit visual reference.
- Validity is structural, not aesthetic: a valid child can put a feature off-camera, under water or underground,
  so some changes are invisible.
- No new graphics/physics features; 64K Intro and main-renderer cloud/atmosphere/TAA work stay separate.
- Archive writes happen after validation; a global filesystem failure can still leave partial files.

## Next step

Phase 3 (`IMPLEMENTATION_PLAN.md` §4) now has the visible-difference check (D42) and the offline AI proposer for
combinations of already registered operators (D43, `--proposer ai`). Still pending: generated algorithm or Slang
kernel variants with isolated compilation, validation, execution limits, baseline comparison and CPU/GPU parity
(or a declared alternative verification). Model-generated code is never executed in the main process.
