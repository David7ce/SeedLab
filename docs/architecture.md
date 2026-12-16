# Architecture

## Frame

All passes are compute, on one queue, with one descriptor set and one 128-byte uniform block.

| Pass | Shader | What it does |
| --- | --- | --- |
| once | `noise.bake`, `noise.flow` | 64³ value noise and its curl |
| once | `particles.init` | fills the particle buffer; nothing is uploaded from the CPU |
| particles | `particles.simulate` | flow, swirl, kick impulse, respawn |
| sdf scene | `scene.cone`, `scene.main` | 1/8 resolution cone march, then per-pixel sphere tracing and shading |
| volumetrics | `volume.main` | half resolution fog with light shafts from the core |
| splat | `particles.splat` | points added atomically into a fixed-point buffer, depth-tested against the scene |
| bloom+tonemap | `post.*` | composite, 6-level bloom pyramid, ACES |

The result is blitted to the swapchain. Barriers are full memory barriers between passes: there are about twenty per
frame and finer ones would not be measurable.

`src/music.hpp` is the timeline: a pure function of time. The audio thread samples it and the renderer reads the same
envelopes at the position being heard, so there is no beat detection and any instant can be reproduced.

## Decisions

- **Compute only, no graphics pipeline.** One-pixel particles splat faster and order-independently with atomics, and
  the rest is full-screen work. Meshes would need a raster pass.
- **No CUDA.** Nothing here needs what Vulkan compute cannot do, and it would add interop, a second shader path and a
  vendor lock. Revisit only if a benchmark shows a concrete gain.
- **No matrices, no engine layer.** The camera is four vectors; `vk.cpp` holds only what the renderer uses.
- **volk, no link-time Vulkan library**: building needs headers and `slangc`, not the Vulkan SDK.
- **Full internal resolution, no TAA.** There is headroom; fog grain is dithered per frame instead.
- **The CPU synthesises audio.** It is one stereo stream; a GPU round trip would add latency for nothing.

## Optimisation record (1080p, same instant)

| Change | Pass | Before → after (ms) |
| --- | --- | --- |
| Curl baked into a 3D texture instead of 12 noise samples per particle | particles | 0.75 → 0.21 |
| Cone march prepass | sdf scene | 2.59 → 1.36 |
| Skip atomics whose contribution rounds to zero | splat | 1.59 → 1.25 |
| **Total** | | **5.74 → 3.63** |

## Next steps

- Splat is the pass that grows with particle count (4.0 ms at 4 M): tile binning or subgroup-packed atomics.
- Scene and volume grow with resolution (7 ms of 10.4 at 4K): `--scale` with temporal upsampling.
- A second scene and a transition, to separate "engine" from "this demo" (`scene.slang`, `camera()`).
- Build and run on Linux.
