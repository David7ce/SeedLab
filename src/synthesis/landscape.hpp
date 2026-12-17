// Procedural landscape: the CPU reference implementation of every mathematical operation
// also performed by shaders/landscape.slang.
#pragma once

#include "core/math.hpp"
#include "seed/seed.hpp"

#include <cstdint>

namespace seedlab::synthesis {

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
};

// Mirror of Globals in shaders/common.slang (12 x vec4, 192 bytes).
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
    float cloudsB[4]; // height, opacity, water speed, reserved
    float misc[4];
    std::uint32_t info[4];
};
static_assert(sizeof(SceneUniforms) == 224, "SceneUniforms must stay in step with shaders/common.slang");

[[nodiscard]] CompiledScene compileScene(const seed::Seed& seed, std::uint32_t width, std::uint32_t height,
                                         float time = 0.0f);
[[nodiscard]] SceneUniforms makeUniforms(const seed::Seed& seed, const CompiledScene& scene, std::uint32_t width,
                                         std::uint32_t height, std::uint32_t samples);

// Core mathematical operations. Bit-compatible with the Slang implementations.
[[nodiscard]] float valueNoise(float x, float z, std::uint32_t noiseSeed);
[[nodiscard]] float terrainHeight(const seed::TerrainParams& terrain, std::uint32_t noiseSeed, float x, float z);
[[nodiscard]] core::Vec3 terrainNormal(const seed::TerrainParams& terrain, std::uint32_t noiseSeed, float x, float z,
                                       float eps);
[[nodiscard]] core::Vec3 skyColor(const seed::Seed& seed, const CompiledScene& scene, core::Vec3 direction);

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
