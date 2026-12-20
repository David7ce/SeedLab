// Procedural landscape: the CPU reference implementation of every mathematical operation
// also performed by shaders/landscape.slang.
#pragma once

#include "core/math.hpp"
#include "seed/seed.hpp"
#include "synthesis/shallow.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace seedlab::synthesis {

inline constexpr std::uint32_t MAX_SPECTRAL_WAVES = 16;
inline constexpr std::uint32_t HEIGHT_CACHE_SIZE = 1024; // v13 fast terrain grid (1024 x 1024 floats)

// One directional wave component in the spectral ocean table.
struct WaveComponent {
    float kx = 0.0f;        // k * direction.x
    float kz = 0.0f;        // k * direction.z
    float amplitude = 0.0f; // per-wave displacement amplitude
    float omega = 0.0f;     // angular frequency from finite-depth dispersion
    float phase = 0.0f;     // phase offset (radians)
};

struct WaveTable {
    std::uint32_t count = 0;
    WaveComponent waves[MAX_SPECTRAL_WAVES]{};
};

struct WaterSample {
    float height = 0.0f;
    float gradX = 0.0f;
    float gradZ = 0.0f;
};

// v13 fast path: static terrain+world-op heights (without erosion delta) sampled bilinearly in world
// coordinates. Shared by CPU reference and GPU storage buffer (binding 7).
struct HeightCache {
    std::uint32_t size = HEIGHT_CACHE_SIZE;
    float originX = 0.0f;
    float originZ = 0.0f;
    float cellSize = 1.0f;
    std::vector<float> heights;
};

// Values derived once from a seed and shared by the CPU backend and the GPU uniform buffer.
struct CompiledScene {
    core::Vec3 sunDirection{};
    core::Vec3 camPosition{};
    core::Vec3 camRight{};
    core::Vec3 camUp{};
    core::Vec3 camForward{};
    float tanHalfFov = 0.5f;
    float aspect = 1.0f;
    float minHeight = -10.0f;
    float maxHeight = 20.0f;
    float time = 0.0f;
    int ecosystem = 0; // resolved palette id: 0 alpine, 1 tropical, 2 temperate, 3 volcanic
    WaveTable waveTable;
    std::shared_ptr<const ShallowState> shallow; // CPU reference state (null when not simulated / shallow)
    std::shared_ptr<const HeightCache> heightCache; // v13 fast terrain cache (null for legacy/non-cache)
};

// Mirror of Globals in shaders/common.slang (24 legacy vectors = 384 bytes, plus the v13 heightCache
// vector compiled into the cache shader only = 400 bytes total).
struct SceneUniforms {
    float camPos[4];
    float camRight[4];
    float camUp[4];
    float camFwd[4];
    float sunDir[4];
    float sunColor[4];
    float skyZenith[4];
    float skyHorizon[4];
    float terrainA[4];
    float terrainB[4];
    float cloudsA[4]; // enabled (0/1), coverage, scale, speed
    float cloudsB[4]; // height, opacity, water speed, object count (v6)
    float waterA[4];  // model id (0 flat, 1 spectral, 2 shallow), wave count/grid, amplitude/domain, wavelength min/x
    float waterB[4];  // wavelength max/centerX, wind deg/centerZ, spread deg/boundary, depth
    float shallowA[4]; // grid, domain_size, center_x, center_z
    float shallowB[4]; // depth, damping, boundary (0 periodic, 1 closed), reserved
    float misc[4];
    std::uint32_t info[4];
    float opticsA[4]; // v7 optics enabled (0/1), absorption.r, absorption.g, absorption.b
    float opticsB[4]; // v7 ior, fresnel F0, reserved, reserved
    float worldA[4]; // v8 op count, cloud darkness, precipitation kind (0 none/1 rain/2 hail/3 snow), intensity
    float worldB[4]; // v8 precipitation rate (shallow source), slant, fall speed (px/s), reserved
    float geomA[4]; // v9 geometry count, bounds center xyz
    float geomB[4]; // v9 bounds radius, reserved xyz
    float heightCache[4]; // v13 fast cache: originX, originZ, cellSize, enabled (0/1)
};
static_assert(sizeof(SceneUniforms) == 400, "SceneUniforms must stay in step with shaders/common.slang");

[[nodiscard]] CompiledScene compileScene(const seed::Seed& seed, std::uint32_t width, std::uint32_t height,
                                         float time = 0.0f, bool simulateShallow = true,
                                         std::shared_ptr<const HeightCache> heightCache = nullptr);
[[nodiscard]] SceneUniforms makeUniforms(const seed::Seed& seed, const CompiledScene& scene, std::uint32_t width,
                                         std::uint32_t height, std::uint32_t samples);
// Builds the v13 static terrain+world-op grid (no erosion delta) covering the camera/target domain.
[[nodiscard]] std::shared_ptr<const HeightCache> buildHeightCache(const seed::Seed& seed);
// Bilinear sample; returns false outside the grid (caller falls back to analytic terrain).
[[nodiscard]] bool sampleHeightCache(const HeightCache& cache, float x, float z, float& height);

// Core mathematical operations. Bit-compatible with the Slang implementations.
[[nodiscard]] float valueNoise(float x, float z, std::uint32_t noiseSeed);
[[nodiscard]] float terrainHeight(const seed::TerrainParams& terrain, std::uint32_t noiseSeed, float x, float z);
// Includes v8 world terrain operations (valley/river carve, volcano); equals the base height for legacy seeds.
[[nodiscard]] float terrainHeight(const seed::Seed& seed, float x, float z);
[[nodiscard]] core::Vec3 terrainNormal(const seed::TerrainParams& terrain, std::uint32_t noiseSeed, float x, float z,
                                       float eps);
[[nodiscard]] core::Vec3 terrainNormal(const seed::Seed& seed, float x, float z, float eps);
[[nodiscard]] core::Vec3 skyColor(const seed::Seed& seed, const CompiledScene& scene, core::Vec3 direction);

[[nodiscard]] WaveTable buildWaveTable(const seed::Seed& seed);
// Analytic spectral water surface at (x, z) and its gradient, using scene.time.
[[nodiscard]] WaterSample waterSurface(const seed::Seed& seed, const CompiledScene& scene, float x, float z);

// Shading at continuous pixel coordinates (pixel edges at integer values), before tone mapping.
[[nodiscard]] core::Vec3 shadeLinear(const seed::Seed& seed, const CompiledScene& scene, float pixelX, float pixelY,
                                     std::uint32_t width, std::uint32_t height);
// Exposure, ACES tone mapping and gamma; returns gamma-encoded display RGB in [0, 1].
[[nodiscard]] core::Vec3 displayColor(const seed::Seed& seed, core::Vec3 linear);

// Deterministic spatial anti-aliasing: averages `samples` R2-jittered linear samples and tone maps once.
[[nodiscard]] core::Vec3 shadeSamplePixel(const seed::Seed& seed, const CompiledScene& scene, std::uint32_t px,
                                          std::uint32_t py, std::uint32_t width, std::uint32_t height,
                                          std::uint32_t samples);

// Single center sample through the full pipeline (display-encoded RGB in [0, 1]).
[[nodiscard]] core::Vec3 shadePixel(const seed::Seed& seed, const CompiledScene& scene, std::uint32_t px,
                                    std::uint32_t py, std::uint32_t width, std::uint32_t height);

} // namespace seedlab::synthesis
