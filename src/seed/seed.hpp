// Versioned seed representation: loading, validation, serialization and identification.
#pragma once

#include "core/math.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace seedlab::seed {

inline constexpr std::string_view FORMAT = "seedlab.seed";
inline constexpr int VERSION = 2;
inline constexpr int LEGACY_VERSION = 1;
inline constexpr std::string_view DOMAIN_LANDSCAPE = "landscape";

struct ResolutionParams {
    std::uint32_t width = 1280;
    std::uint32_t height = 720;
};

struct CameraParams {
    core::Vec3 position{0.0f, 22.0f, 60.0f};
    core::Vec3 target{0.0f, 4.0f, 0.0f};
    float fovDegrees = 58.0f;
};

struct SunParams {
    float azimuthDegrees = 205.0f;
    float elevationDegrees = 24.0f;
    float intensity = 1.0f;
    core::Vec3 color{1.0f, 0.86f, 0.68f};
};

struct TerrainParams {
    std::uint32_t octaves = 6;
    float amplitude = 28.0f;
    float baseFrequency = 0.018f;
    float lacunarity = 2.03f;
    float gain = 0.5f;
    float ridgeMix = 0.55f;
    float warp = 0.35f;
};

struct AtmosphereParams {
    float fogDensity = 0.012f;
    float fogHeightFalloff = 0.08f;
    float ambient = 0.22f;
    float exposure = 1.05f;
    core::Vec3 skyZenith{0.12f, 0.30f, 0.62f};
    core::Vec3 skyHorizon{0.72f, 0.80f, 0.90f};
};

struct WaterParams {
    bool enabled = true;
    float level = 0.0f;
};

struct ExecutionParams {
    std::string backend = "gpu";
    std::uint32_t maxSteps = 256;
    std::uint32_t shadowSteps = 12;
    float renderScale = 1.0f;
    std::uint32_t samples = 4; // deterministic spatial AA samples per pixel (v2+; v1 seeds load as 1)
};

struct Seed {
    std::string format{FORMAT};
    int version = VERSION;
    std::string id = "landscape";
    std::string description;
    std::string domain{DOMAIN_LANDSCAPE};
    std::uint32_t seed = 1337;
    ResolutionParams resolution;
    CameraParams camera;
    SunParams sun;
    TerrainParams terrain;
    AtmosphereParams atmosphere;
    WaterParams water;
    ExecutionParams execution;
};

struct LoadResult {
    std::optional<Seed> seed;
    std::vector<std::string> errors;

    [[nodiscard]] bool ok() const { return seed.has_value() && errors.empty(); }
};

struct ValidationResult {
    std::vector<std::string> errors;

    [[nodiscard]] bool ok() const { return errors.empty(); }
};

[[nodiscard]] LoadResult loadSeedFile(const std::filesystem::path& path);
[[nodiscard]] LoadResult loadSeedString(std::string_view text);
[[nodiscard]] ValidationResult validateSeed(const Seed& seed);

// Canonical, versioned JSON: fixed field order and round-trip float formatting.
// The seed identifier is the SHA-256 of this canonical text.
[[nodiscard]] std::string canonicalJson(const Seed& seed);
[[nodiscard]] std::string prettyJson(const Seed& seed);
[[nodiscard]] std::string seedId(const Seed& seed);

[[nodiscard]] std::string backendOrDefault(const Seed& seed, std::string_view overrideBackend);

} // namespace seedlab::seed
