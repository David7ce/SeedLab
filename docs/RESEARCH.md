# Prior-art research (2026-12-17)

Goal: before adding more procedural physics/rendering features, check what open-source work already solves the same
problems, so SeedLab borrows proven algorithms without pulling in heavy dependencies or incompatible licenses.

Method: GitHub metadata/READMEs via `gh` CLI (`gh repo view`, `gh api search/repositories`) and web search
(`websearch`/`webfetch`) on 2026-12-17. Star counts and license metadata below are a snapshot; re-check before reuse.
`licenseInfo = none` means GitHub did not detect a license file; README claims are noted separately and must be
verified before copying code.

## Findings

| Project | Stack / stars | License (as reported) | Relevant ideas | Recommendation for SeedLab |
| --- | --- | --- | --- | --- |
| [weigert/SimpleHydrology](https://github.com/weigert/SimpleHydrology) | C++ (OpenGL demo, core `water.h`), ~763★ | GitHub metadata: none; README states MIT | Particle water transport, **stream map + pool map**, `descend` + `flood` algorithms, pools with drainage, meandering rivers, trees reducing erosion. Blog: <https://nickmcd.me/2020/04/15/procedural-hydrology/> | Strong reference for river/lake/pool hydrology. Clean-room port of the particle/flood or a grid adaptation; verify LICENSE file and preserve attribution if any code is copied. |
| [weigert/SoilMachine](https://github.com/weigert/SoilMachine) | C++ (TinyEngine), ~328★ | GitHub metadata: none; README states MIT | Layered terrain structure (surface/subsurface soil types), modular erosion chains, hydraulic + wind particles, sediment transport | Reference for multi-layer materials and modular erosion chains; heavier than SeedLab needs now. |
| [weigert/SimpleErosion](https://github.com/weigert/SimpleErosion) | C++, ~135★ | GitHub metadata: none | Simple particle-based hydraulic erosion on a square grid | Reference only; do not copy without explicit license. |
| [bshishov/UnityTerrainErosionGPU](https://github.com/bshishov/UnityTerrainErosionGPU) | C#/Unity compute shaders, ~156★ | MIT | Pipe-model shallow water flow (flux per direction, velocity, volume conservation), empirical sediment capacity + deposition, thermal erosion (talus) | Best algorithmic reference for a **GPU erosion pass** on SeedLab's existing shallow grid. Clean-room port of equations to Slang + CPU reference; no Unity code vendored. |
| [James-Blackburn/FractalErode](https://github.com/James-Blackburn/FractalErode) | C/OpenGL compute, ~2★ | GitHub metadata: none | Realtime hydraulic + thermal erosion over 3D fractal terrain | Low-priority reference only. |
| [ger0/hydro-gen](https://github.com/ger0/hydro-gen) | C++23/GLSL, ~3★ | MIT | Recent GPU hydraulic erosion project with CMake presets | Small secondary reference for GPU erosion structure. |
| [GeometryCollective/sdf-dataset](https://github.com/GeometryCollective/sdf-dataset) | C++ + GLM, ~19★ | Infrastructure MIT; per-file mixed (IQ MIT; some Shadertoy CC BY-NC-SA 3.0) | Closed-form conservative SDF catalogue: sphere, cube, torus, capsules, **triangle, hexprism, pyramid, dodecahedron, icosahedron, octahedron, tetrahedron** etc. | Reference/verification catalogue for primitives and conservative bounds. **Do not copy CC BY-NC-SA files**; check per-file headers. |
| [marklundin/glsl-sdf-primitives](https://github.com/marklundin/glsl-sdf-primitives) | GLSL, ~207★ | MIT | Compact primitives (sphere, box, torus, capped cone/cylinder, capsule, hex prism, tri prism, triangle/quad), derived from IQ | Good MIT reference for exact primitive formulas/attribution; SeedLab already implements comparable SDFs. |
| [jcowles/hg_sdf](https://github.com/jcowles/hg_sdf) (Mercury hg_sdf port) | GLSL/WebGL, ~42★ | GitHub metadata: none | CSG, domain repetition, folding, reflection, displacement utilities | Reference for transform/CSG-tree operators; do not copy without verifying Mercury's license terms. |
| [libfive/libfive](https://github.com/libfive/libfive) | C++ “infrastructure for solid modeling”, ~1.7k★ | GitHub metadata: none | Mature SDF solid modeling, CSG trees, interval arithmetic, meshing | Too large/heavy to embed; conceptual reference for future CSG trees/transforms only. |
| [Kim2091/numos-sky](https://github.com/Kim2091/numos-sky) | C++17 + **Slang compute + Vulkan 1.3**, ~10★ | Apache-2.0 (NOTICE obligations) | Physically based sky (Hillaire), volumetric clouds (Nubis/Nubis Cubed density + empty-space skipping + multiple-scattering approximation), multi-layer clouds, fog/aerial perspective, weather presets/blending, lightning, seed string | Best modern **Slang/Vulkan** reference for future sky/cloud/weather quality. Too big to embed in SeedLab's tiny exe without size/NOTICE trade-off; adopt ideas clean-room in a small Slang module. |
| [fede-vaccaro/TerrainEngine-OpenGL](https://github.com/fede-vaccaro/TerrainEngine-OpenGL) | C++/OpenGL 4, ~935★ | MIT | Small procedural scene: terrain with distance-adaptive LOD, water surface simulation, volumetric clouds (OpenGL/GLFW/ImGui) | Reference for scene-level composition/LOD/clouds; not embeddable (GL/ImGui/framework). |
| [RobertBeckebans/OpenGL-VolumetricClouds](https://github.com/RobertBeckebans/OpenGL-VolumetricClouds) | C++/OpenGL, ~16★ | MIT | Similar procedural scene + volumetric clouds demo | Secondary MIT reference for cloud raymarching. |
| [deiss/fftocean](https://github.com/deiss/fftocean), [iamyoukou/fftWater](https://github.com/iamyoukou/fftWater) | C++/OpenGL, ~133★ / ~124★ | Not checked | Tessendorf FFT ocean (Phillips spectrum, IFFT, foam/whitecaps) | Only relevant if SeedLab outgrows its sum-of-waves spectral ocean; FFT adds grid/FFT complexity and cost. |
| [SamG-Coder/ProcThreeTree](https://github.com/SamG-Coder/ProcThreeTree), [BarthPaleologue/AssetScattering](https://github.com/BarthPaleologue/AssetScattering), [OGRECave/ogre-pagedgeometry](https://github.com/ogrecave/pagedgeometry) | JS/TS/C++, small–medium | Not checked | Procedural tree generation, impostor methods, instanced scattering/LOD, paged vegetation | Concept references for a future `flora.forest` instancing/impostor upgrade; SeedLab's raymarched pipeline would need a small shader-based instancing/impostor approach, not these frameworks. |
| Snow/glacier models: MinSIA (2026), OGGM, Huginn.jl | Python/Julia, academic | Mixed/unverified (MinSIA paper mentions GPL code) | Shallow Ice Approximation (SIA), mass balance, glacier flow | No lightweight C++/GPU drop-in found. Implement a small deterministic SIA/mass-balance toy on SeedLab's grid if needed; concept references only, avoid GPL code. |

## What to adopt, in order

1. **Hydrology + erosion on existing grid (highest value).**
   `UnityTerrainErosionGPU` gives a compact, GPU-friendly pipe-model shallow water + hydraulic capacity/deposition +
   thermal talus algorithm; `SimpleHydrology` gives stream/pool maps and flooding/drainage behavior. A clean-room
   SeedLab pass could extend the current shallow grid with water depth/flux + sediment fields, fixed `dt`, periodic/
   closed boundaries, CPU reference + Slang compute, mass/positivity invariants and a measured benchmark. This
   directly addresses the critique that rain/rivers currently do not couple to terrain.
2. **Geometry transforms + CSG tree.**
   Our SDF pack is already close to the IQ/hg_sdf primitive catalogue. Next useful step is per-shape rotation/scale
   plus nested CSG/group trees, using `sdf-dataset`/`glsl-sdf-primitives` (MIT/per-file) as formula checks. Keep
   conservative SDF bounds and add differential tests against analytic distances.
3. **Sky/cloud/weather quality (Slang/Vulkan).**
   Borrow NUMOS's architectural ideas (optical depth/transmittance, multi-scattering approximation, cloud shadows,
   weather presets) in a small SeedLab shader pass; do not embed NUMOS unless the size/NOTICE trade-off is accepted.
   Short-term, lighter improvements are plausible: multi-layer cloud density, cloud shadows on terrain/water, and a
   weather state that blends cloud coverage/darkness/precipitation/eruption ash.
4. **Snow/glacier phase model.**
   Build a tiny grid SIA/mass-balance toy (accumulation above snow line, melt near warm regions/lava, slow downhill
   diffusion) with deterministic invariants; cite MinSIA/OGGM conceptually, copy no GPL code.
5. **Trees/fire/lava details.**
   No strong small C++/GPU reference found; stay procedural and deterministic (instanced SDF/impostor silhouettes,
   flow-map/lava cracks, particle/ember overlays), measured for cost.

## License/attribution policy proposal

- **Preferred for any copied/ported code:** MIT/BSD/Apache-2.0 with attribution + NOTICE where required.
- **Do not copy** GPL or CC BY-NC-SA snippets; read papers/articles and reimplement clean-room.
- For repos with `licenseInfo = none` but README claiming MIT (SimpleHydrology, SoilMachine), verify the LICENSE file
  before using code; otherwise use as algorithm reading only.
- Keep SeedLab's no-new-dependency rule: prefer in-repo small clean-room implementations over vendoring libraries.

## Open decisions for the maintainer

1. License policy: is permissive code porting with attribution acceptable, or clean-room-only from papers/blogs?
2. Next feature priority: (a) hydrology/erosion grid pass, (b) geometry transforms + CSG tree, (c) sky/volumetric
   clouds inspired by NUMOS, (d) snow/glacier SIA toy, (e) tree impostors/instancing.
3. Footprint budget: current app ≈4.43 MiB (`seedlab.exe` 3.20 MiB + shaders 1.26 MiB). Keep shaders/exe below a hard
   ceiling (e.g., 5 MiB / 8 MiB) or allow growth for sky/weather quality?
4. Reference targets: preferred visual style/seed examples, target platforms/GPUs (Linux/AMD/Intel tests available?).
