# reality-engine

Read `README.md` and `docs/architecture.md` first.

- Build and test: `pwsh build.ps1`. After any shader or renderer change also run
  `build/reality-engine --validate --screenshot x.png --time 33` (with `VK_LAYER_PATH=tools\VulkanSDK\Bin`),
  look at the image, and compare `--bench 1200 --time 30` with the README table.
- `shaders/common.slang` and `Globals` in `src/renderer.hpp` must stay in step.
- Visuals read the song from `src/music.hpp`; keep it a pure function of time.
- Add a dependency or an abstraction only for something that is used now.
