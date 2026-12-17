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
inline constexpr std::uint32_t MAX_OBJECTS = 8;
inline constexpr int VERSION = 7;
inline constexpr int LEGACY_VERSION = 6;
inline constexpr int OLDEST_VERSION = 1;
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

// v4: deterministic spectral (sum-of-waves) ocean surface.
// Deep/finite-depth dispersion: omega = sqrt(g * k * tanh(k * depth)).
struct SpectralWaterParams {
    std::uint32_t waves = 8;          // 1..16 directional wave components
    float amplitude = 1.5f;           // maximum total surface displacement (world units)
    float wavelengthMin = 12.0f;      // shortest wavelength (world units)
    float wavelengthMax = 90.0f;      // longest wavelength (>= wavelengthMin)
    float windDirectionDegrees = 200.0f; // mean travel direction (0 = +Z, 90 = +X)
    float spreadDegrees = 35.0f;      // angular spread around wind direction
    float depth = 30.0f;              // water depth for finite-depth dispersion
};

// v5: deterministic 2D shallow-water solver (staggered C-grid, fixed dt, periodic/closed walls).
struct ShallowWaterParams {
    std::uint32_t grid = 128;       // cells per side (16..256)
    float domainSize = 320.0f;      // world units covered by the square domain
    float centerX = 50.0f;          // world center of the domain
    float centerZ = 0.0f;
    float dt = 0.0333333f;          // fixed simulation step in seconds (CFL validated)
    float depth = 8.0f;             // mean depth H0 for wave speed c = sqrt(g*H0)
    float initialAmplitude = 0.8f;  // initial elevation perturbation bound (0 = flat equilibrium)
    float damping = 0.08f;          // linear velocity damping (1/s)
    std::string boundary = "periodic"; // "periodic" | "closed"
};

// v6: unified stylized field model + charged objects interacting with shallow water.
// Gravity and wind are treated as effective fields of the same interaction model; electric
// and magnetic fields enter via Lorentz force on charged objects and optional water coupling.
struct FieldParams {
    float gravity = 9.81f;
    core::Vec3 wind{0.0f, 0.0f, 0.0f};
    float windGust = 0.0f;   // relative sinusoidal gust amplitude 0..1
    float windPeriod = 8.0f; // seconds
    core::Vec3 electric{0.0f, 0.0f, 0.0f};
    core::Vec3 magnetic{0.0f, 0.0f, 0.0f};
    float objectDrag = 0.2f;             // drag of objects toward the wind field (1/s)
    float waterWindCoupling = 0.0f;      // shallow-water velocity forcing by wind (1/s)
    float waterElectricCoupling = 0.0f;  // shallow-water horizontal forcing by E (m/s^2 per unit E)
};

struct ChargedObjectParams {
    core::Vec3 position{0.0f, 40.0f, 0.0f};
    core::Vec3 velocity{0.0f, 0.0f, 0.0f};
    float radius = 1.0f;
    float mass = 1.0f;
    float charge = 1.0f;
};

// v7: optional physically motivated water optics (Beer-Lambert depth absorption, Snell refraction of
// the seabed view, Schlick Fresnel and depth-tinted water colour). Legacy v1-v6 seeds keep the old path.
struct WaterOpticsParams {
    bool enabled = false;
    core::Vec3 absorption{0.12f, 0.05f, 0.03f}; // per-channel extinction per world unit (1/m)
    float ior = 1.333f;                         // index of refraction (1 = no bending)
    float fresnel = 0.02f;                      // F0 reflectance at normal incidence
};

struct WaterParams {
    bool enabled = true;
    float level = 0.0f;
    std::string model = "flat"; // "flat" | "spectral" (v4+) | "shallow" (v5+)
    SpectralWaterParams spectral;
    ShallowWaterParams shallow;
    WaterOpticsParams optics;
};

// v3: temporal evolution and camera drift (used by video/preview; static renders use time 0).
struct AnimationParams {
    float durationSeconds = 8.0f;
    std::uint32_t fps = 30;
    float cameraOrbitDegrees = 0.0f; // sway amplitude around target; 0 = static camera
    float cameraOrbitPeriod = 16.0f; // seconds for one full sway cycle
    float waterSpeed = 0.0f;         // ripple advection speed; 0 = static water
};

// v3: procedural cloud layer (sky only; no volumetric simulation).
struct CloudsParams {
    bool enabled = false;
    float coverage = 0.55f; // 0..1: fraction of sky covered
    float scale = 0.002f;   // noise cells per world unit on the cloud plane
    float speed = 0.05f;    // pattern advection in noise cells per second
    float height = 90.0f;   // cloud plane height above y=0
    float opacity = 0.85f;  // 0..1
};

// v3: palette preset; "auto" deterministically picks one from the seed number.
struct EcosystemParams {
    std::string type = "alpine"; // auto | alpine | tropical | temperate | volcanic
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
    AnimationParams animation;
    CloudsParams clouds;
    EcosystemParams ecosystem;
    FieldParams fields;
    std::vector<ChargedObjectParams> objects;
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
