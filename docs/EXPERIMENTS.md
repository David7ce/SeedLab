# Experimental Methodology

The experiment runner is the first automated loop around SeedLab's execution and measurement layers. It is
deliberately simple and deterministic: no LLM, no network, no background service. The point is to establish an
auditable workflow — generate candidates, execute, compare outputs, measure, mark trade-offs, preserve the best
candidate — that future structural synthesis and optimization can build on.

> **Separate loop (D38–D40):** `seedlab synthesize` is the bounded goal -> candidates -> validate -> render/measure ->
> archive loop documented in [`SYNTHESIS_ENGINE.md`](SYNTHESIS_ENGINE.md). It does not reuse the heuristic score below
> and does not change `experiment` semantics, outputs or tests. Reference fidelity metrics and explicit objectives
> replace the scalar score for that new flow. `experiment` still calls the legacy `generateCandidates` execution
> space unchanged; synthesis adds `generateMutationCandidates` (visual/mixed spaces + guided round 2) separately.

## Command

```powershell
build\seedlab.exe experiment seeds\landscape.seed.json --output experiments\run ^
  --candidates 6 --seed 1 --warmup 2 --frames 5
```

Options: `--backend gpu|cpu`, `--width/--height`, `--scale`, `--threads`, `--shaders`, `--validate` (common);
`--output DIR` (default `experiments/run`), `--candidates N` (default 6), `--seed N` (experiment seed, default 1),
`--warmup N` (default 1), `--frames N` (default 3). Invalid values/seed fail with an error; nothing is written
before validation and candidate generation succeed.

## Candidate generation (`synthesis::generateCandidates`)

Deterministic PCG32 (`core::Rng` seeded with `experimentSeed`) samples triples from fixed pools:

- `max_steps` ∈ {48, 64, 80, 96, 112, 128, 160, 192}
- `shadow_steps` ∈ {0, 4, 6, 8, 12, 16}
- `octaves` delta ∈ {-1, 0, 0, +1} applied to base octaves and clamped to [2, 10]
- `samples` ∈ {1, 2, 4, 8} (spatial AA sample count; trades fidelity for time)

Each accepted quadruple produces a copy of the base seed with those fields changed and a human-readable mutation
string (`max_steps=… shadow_steps=… octaves=… samples=…`); duplicates (same quadruple) are rejected; generation
stops at `count` or after `count·128 + 64` attempts. (Before M1's AA work the pool covered three knobs and kept
the base seed's sample count; the candidate set and experiment results below use the four-knob pool.)
The base seed's backend field is set to the session backend for the baseline/candidate seeds so preserved seeds
describe the executed process. Candidate generation varies `execution.samples` as well, so candidate seeds record
their own AA sample count. Candidates are labeled `candidate-00`, `candidate-01`, … in generation order. The
same base + experiment seed + count always produces the same candidates (covered by `optimization-tests`).

Candidate generation currently explores execution cost/quality controls only. Visual parameter synthesis and
structural candidate generation are roadmap items (M2–M4); this keeps M0's loop honest about what it varies.

## Measurement procedure per seed/candidate

`measureSeed` (same logic as benchmark):

1. Run `warmup` untimed renders with `readback=false`.
2. Run `frames` timed renders with `readback=false`; collect wall ms and (if valid) GPU timestamp ms per render.
3. Run two readback renders outside timing; hash each image (`SHA-256` of RGBA bytes); `deterministic` is the
   equality of the two hashes.
4. Compute summary statistics (mean, median, p95, min, max, sample count) for wall and GPU times.

The baseline is measured the same way with the effective base seed (backend set to the running backend). Candidate
images are compared to the baseline image.

## Metrics

For images `R`, `C` of identical dimensions, over RGB samples only (alpha excluded; it is always 255):

- **mean_abs_error (MAE)** = `(1 / (3·W·H)) · Σ |R_i − C_i| / 255` — normalized to [0, 1] (multiply by 255 for
  8-bit units). This is the value stored in `metrics.mean_abs_error`.
- **RMSE** = `sqrt((1 / (3·W·H)) · Σ ((R_i − C_i)/255)²)`.
- **PSNR** = `20·log10(1 / RMSE)` dB; stored as `null` in JSON (and printed as `inf`) when RMSE is 0.
- **SSIM** (`ssim`, D35): mean structural similarity over RGB channels with 8×8 windows stride 4 (one full-image
  window when width/height ≤ 8), L=1, K1=0.01 (C1=0.0001), K2=0.03 (C2=0.0009), population variance/covariance;
  1 for identical images. Printed in the experiment table and stored per candidate.
- **edge_mae** (`edgeMeanAbsError`, D35): normalized mean absolute error of central-difference gradient magnitudes
  `sqrt(gx²+gy²)` per RGB channel, averaged over W×H×3; 0 for identical images; captures silhouette/edge loss that
  MAE hides.
- **identical** = byte equality of the RGBA buffers.
- **image_hash** = lowercase SHA-256 of RGBA bytes. (The hash in JSON is the candidate's hash; the baseline hash
  is recorded in the baseline section.)

Dimension mismatches are rejected with an error (`compareImages` throws); in normal runs all candidates share the
resolved base resolution.

Other objectives tracked now: wall time, GPU pass time (when available), host framebuffer bytes, GPU target
allocation estimate, process VRAM (`VK_EXT_memory_budget`), determinism, seed/output hashes, plus MAE/RMSE/PSNR and
perceptual SSIM/edge_mae (D35). Energy is explicitly unavailable in experiment records (benchmark measures it).
Seed size, code size, portability and temporal stability metrics are not yet measured (roadmap).

## Score and selection

The CLI must preserve one best candidate, so the first runner defines an explicit, documented scalar:

```
score = wall_ms_mean · (1 + 8 · mean_abs_error)
```

Lower is better; `wall_ms_mean` is the GPU or CPU backend's measured wall mean for that candidate and
`mean_abs_error` is normalized MAE against the baseline image. The factor 8 was chosen so a ~1/255 average 8-bit
difference costs a small penalty while a ~4–5/255 difference roughly doubles effective cost; it is a heuristic, not
a universal utility. Ties break on lower wall mean.

The raw metrics are never replaced by the score. Every candidate's wall/GPU stats, MAE/RMSE/PSNR/SSIM/edge_mae,
hashes and determinism are written to `experiment.json`, and the Pareto frontier is marked separately. The CLI
table includes `ssim` and `edge_mae` columns after `psnr_db`; the score and Pareto frontier still use MAE/time for
continuity (`ssim`/`edge_mae` are preserved for perceptual re-evaluation, e.g. cached terrain or future TAA/cloud
experiments). Metrics are CPU-only and cost ~70–80 ms per 1280×720 image pair single-threaded (D35).

## Pareto frontier

A candidate `j` dominates `i` if both objectives are no worse and at least one is strictly better:

```
wall_mean_j <= wall_mean_i  and  mae_j <= mae_i  and (wall_mean_j < wall_mean_i or mae_j < mae_i)
```

Non-dominated candidates get `pareto: true`. This exposes trade-offs the scalar score might hide (e.g. a candidate
with slightly worse fidelity but much better speed). The frontier is computed over the generated candidates only,
not the baseline (the baseline has MAE = 0 by definition; include it mentally as the zero-error endpoint).

## Outputs

`--output DIR` (default `experiments/run`) is created if needed:

| File | Contents |
| --- | --- |
| `baseline.seed.json` | pretty canonical seed used as baseline (effective backend) |
| `baseline.png` | baseline image |
| `candidate_XX.seed.json` | candidate seed after mutation (preserved in full) |
| `candidate_XX.png` | candidate rendered image |
| `best.seed.json` | seed of the lowest-score candidate |
| `best.png` | image of the best candidate |
| `experiment.json` | self-describing record: format `seedlab.experiment`, version 1, base seed id, experiment seed, backend, resolution, AA samples, warmup/frames, score formula, best index/label/filenames, baseline record (seed/image hashes, wall/gpu stats, device/api/driver), candidates array (label, mutation, seed id/file, image file/hash, deterministic, score, pareto, samples, metrics incl. `mean_abs_error`/`rmse`/`psnr_db`/`ssim`/`edge_mae`/`identical`, wall/gpu stats) |

Write errors throw; partial output is possible only if the filesystem fails mid-run.

## Example run (RTX 2060 SUPER, 1280×720, 4 AA samples baseline, 2026-12-17)

Command used: `build\seedlab.exe experiment seeds\landscape.seed.json --output experiments\run --candidates 6 --seed 1 --warmup 2 --frames 5`.

Baseline: wall 23.363 ms mean, GPU 22.139 ms mean, image `3f38e4101d723cfe…`, samples 4.

| Label | Mutation | Wall mean ms | GPU mean ms | MAE | PSNR dB | Score | Pareto | Det |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| candidate-00 | max_steps=96 shadow_steps=16 octaves=6 samples=2 | 6.300 | 6.177 | 0.00425 | 34.10 | 6.515 | yes | yes |
| candidate-01 | max_steps=64 shadow_steps=4 octaves=6 samples=4 | 11.256 | 11.097 | 0.00499 | 31.96 | 11.706 | no | yes |
| candidate-02 | max_steps=80 shadow_steps=0 octaves=6 samples=1 | 2.746 | 2.639 | 0.00727 | 31.20 | 2.906 | yes | yes |
| candidate-03 | max_steps=96 shadow_steps=0 octaves=6 samples=8 | 24.268 | 24.112 | 0.00634 | 32.34 | 25.499 | no | yes |
| candidate-04 | max_steps=112 shadow_steps=16 octaves=6 samples=4 | 13.931 | 13.824 | 0.00321 | 35.13 | 14.288 | yes | yes |
| candidate-05 | max_steps=48 shadow_steps=16 octaves=5 samples=4 | 9.701 | 9.580 | 0.01614 | 27.26 | 10.953 | no | yes |

Best by score: `candidate-02` (single-sample, no shadow marching, `max_steps=80`, wall 2.75 ms; MAE 0.00727
≈ 1.85/255, PSNR 31.20 dB). Pareto frontier: 3 of 6 (candidates 00, 02, 04). Candidate-04 is dominated by none
(highest fidelity among the frontier, 35.13 dB at 13.93 ms); candidate-02 is the fastest low-cost option but loses
AA and shadows; candidate-00 is the middle trade-off. Candidates 01, 03 and 05 are dominated:
candidate-00 (6.30 ms, 0.00425) beats candidate-01 (11.26 ms, 0.00499) and candidate-05 (9.70 ms, 0.01614);
candidate-04 beats candidate-03 (13.93 ms vs 24.27 ms, lower error). Full precision numbers are in
`experiments/run/experiment.json`. Baseline wall time varies a few percent between runs (22.5 ms in the preceding
run); raw timings should be compared within the same run. The earlier M0 single-sample experiment (3 knobs) is
superseded; its best was `candidate-04` (no shadows) under that candidate set.

## Reproducibility and caveats

- Candidate set, metrics and selection are deterministic for a fixed base seed, experiment seed and frame counts.
  Timing samples are inherently hardware/load dependent; small frame counts have noise — use `--frames` ≥ 20 for
  performance decisions and remember `experiment` measures only `--frames` timed renders (unlike `benchmark`'s
  defaults).
- The experiment compares candidates to the baseline of the same seed. Octave mutations deliberately change the
  landscape look; that difference is measured as fidelity error relative to the baseline, so higher MAE is expected
  for those candidates. They are exploratory alternatives, not identical-result optimizations. Changing
  `max_steps` affects silhouette/detail accuracy; `shadow_steps=0` removes shadow marching (visible in `best.png`).
- For cross-backend equivalence use `backend-check`/`backend-cpu-gpu-match`, not image hash equality: CPU/GPU float
  rounding gives tiny one-LSB differences (MAE ~0.03/255 at 128×72).
- If a candidate has `shadow_steps=0`, it skips solar shadow marching; that can be faster but loses terrain
  self-shadowing — inspect the preserved candidate PNG before promoting it.
- The scalar score is a convenience for selecting `best.*`; downstream analysis should use the raw metrics and
  Pareto flags. Because the score weighs average pixel error against wall time, it can pick a lower-sample/faster
  candidate (here `samples=1`, no shadows); inspect `best.png`/`candidate_XX.png` when perceptual quality matters.
  Automatic acceptance gates/constraints are roadmap items (M4).

## Next experimental steps

1. Allow objective definitions/constraints per experiment (e.g. minimum PSNR, memory ceiling, determinism
   requirement) instead of one built-in score.
2. Generate visual-parameter candidates (amplitude, frequency, sun, atmosphere, water level) with a target result
   produced by a reference seed, and measure fidelity/search progress across iterations. Consider perceptual
   metrics and stability against a high sample count rather than only baseline MAE.
3. Add structural/operation-graph candidates and implementation variants with correctness gates (M3/M4).
4. Add multi-objective archive/selection policies reading `experiment.json` only, so search can be rerun without
   re-rendering all candidates.
5. Add best-effort energy measurement where a platform counter exists, leaving `energy_measured: false` otherwise.
