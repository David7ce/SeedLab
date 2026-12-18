#include "synthesis/generate.hpp"

#include "core/rng.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace seedlab::synthesis {

namespace {

constexpr float PI = 3.14159265358979323846f;

seed::Seed baseSeed(std::string id, std::string description, std::uint32_t seedNumber, core::Rng& rng) {
    seed::Seed s;
    s.version = seed::VERSION;
    s.id = std::move(id);
    s.description = std::move(description);
    s.seed = seedNumber;
    s.camera.position = {60.0f, 20.5f, 100.0f};
    s.camera.target = {60.0f, 14.5f, -60.0f};
    s.camera.fovDegrees = 60.0f;
    s.sun.azimuthDegrees = 200.0f + rng.range(0, 20) - 10.0f;
    s.sun.elevationDegrees = 14.0f + rng.nextFloat() * 10.0f;
    s.sun.intensity = 1.15f + rng.nextFloat() * 0.25f;
    s.sun.color = {1.0f, 0.72f + rng.nextFloat() * 0.08f, 0.42f + rng.nextFloat() * 0.1f};
    s.terrain.octaves = 6;
    s.terrain.amplitude = 48.0f + rng.nextFloat() * 12.0f;
    s.terrain.baseFrequency = 0.0115f + rng.nextFloat() * 0.002f;
    s.terrain.lacunarity = 2.03f;
    s.terrain.gain = 0.5f;
    s.terrain.ridgeMix = 0.7f;
    s.terrain.warp = 0.4f;
    s.atmosphere.fogDensity = 0.003f;
    s.atmosphere.fogHeightFalloff = 0.04f;
    s.atmosphere.ambient = 0.22f;
    s.atmosphere.exposure = 1.05f;
    s.atmosphere.skyZenith = {0.03f, 0.12f, 0.48f};
    s.atmosphere.skyHorizon = {0.5f, 0.62f, 0.76f};
    s.water.enabled = true;
    s.water.level = 15.5f;
    s.water.model = "shallow";
    s.water.shallow = {128, 320.0f, 50.0f, 0.0f, 0.0333333f, 8.0f, 0.9f, 0.08f, "periodic"};
    s.water.optics.enabled = true;
    s.water.optics.absorption = {0.55f, 0.16f, 0.07f};
    s.water.optics.ior = 1.333f;
    s.water.optics.fresnel = 0.02f;
    s.water.erosion.enabled = true;
    s.water.erosion.capacity = 0.07f + rng.nextFloat() * 0.04f;
    s.water.erosion.erodeRate = 1.2f + rng.nextFloat() * 0.6f;
    s.water.erosion.depositRate = 0.5f + rng.nextFloat() * 0.3f;
    s.water.erosion.maxDelta = 2.5f + rng.nextFloat() * 1.0f;
    s.animation.durationSeconds = 10.0f;
    s.animation.fps = 30;
    s.animation.cameraOrbitDegrees = 10.0f;
    s.animation.cameraOrbitPeriod = 24.0f;
    s.animation.waterSpeed = 0.35f;
    s.clouds.enabled = true;
    s.clouds.coverage = 0.7f + rng.nextFloat() * 0.15f;
    s.clouds.scale = 0.008f;
    s.clouds.speed = 0.12f;
    s.clouds.height = 78.0f;
    s.clouds.opacity = 0.93f;
    s.ecosystem.type = "auto";
    s.fields.gravity = 9.81f;
    s.fields.wind = {3.2f + rng.nextFloat(), 0.0f, -2.0f};
    s.fields.windGust = 0.65f;
    s.fields.windPeriod = 8.0f;
    s.fields.electric = {0.4f, 0.0f, 0.0f};
    s.fields.magnetic = {0.0f, 0.0f, 0.35f};
    s.fields.objectDrag = 0.15f;
    return s;
}

seed::WorldOp valleyOp(float centerX, float width, float depth, float meander) {
    seed::WorldOp op;
    op.kind = seed::WorldOpKind::TerrainValley;
    op.centerX = centerX;
    op.width = width;
    op.depth = depth;
    op.meander = meander;
    op.wavelength = 180.0f;
    return op;
}

seed::WorldOp riverOp(float centerX, float width, float depth, float meander) {
    seed::WorldOp op;
    op.kind = seed::WorldOpKind::HydrologyRiver;
    op.centerX = centerX;
    op.width = width;
    op.depth = depth;
    op.meander = meander;
    op.wavelength = 180.0f;
    op.wetness = 0.7f;
    return op;
}

seed::WorldOp volcanoOp(float centerX, float centerZ, float height, float radius, float craterRadius) {
    seed::WorldOp op;
    op.kind = seed::WorldOpKind::TerrainVolcano;
    op.centerX = centerX;
    op.centerZ = centerZ;
    op.height = height;
    op.radius = radius;
    op.craterRadius = craterRadius;
    op.craterDepth = height * 0.24f;
    return op;
}

seed::WorldOp snowOp(float minHeight, float maxHeight) {
    seed::WorldOp op;
    op.kind = seed::WorldOpKind::MaterialSnow;
    op.minHeight = minHeight;
    op.maxHeight = maxHeight;
    op.slopeMax = 0.55f;
    op.blend = 0.85f;
    return op;
}

seed::WorldOp glacierOp(float minHeight, float maxHeight) {
    seed::WorldOp op;
    op.kind = seed::WorldOpKind::MaterialGlacier;
    op.minHeight = minHeight;
    op.maxHeight = maxHeight;
    op.slopeMax = 0.28f;
    op.blend = 0.7f;
    return op;
}

seed::WorldOp cloudsOp(core::Rng& rng) {
    seed::WorldOp op;
    op.kind = seed::WorldOpKind::WeatherClouds;
    op.coverage = 0.78f + rng.nextFloat() * 0.1f;
    op.opacity = 0.93f;
    op.darkness = 0.4f + rng.nextFloat() * 0.25f;
    op.scale = 0.007f;
    op.speed = 0.16f;
    op.cloudHeight = 72.0f;
    return op;
}

seed::WorldOp rainOp(core::Rng& rng, bool hail = false) {
    seed::WorldOp op;
    op.kind = seed::WorldOpKind::WeatherPrecipitation;
    op.precipKind = hail ? 2u : 1u;
    op.intensity = 0.55f + rng.nextFloat() * 0.25f;
    op.rate = 0.006f + rng.nextFloat() * 0.008f;
    op.slant = 0.25f + rng.nextFloat() * 0.2f;
    op.fallSpeed = 650.0f;
    return op;
}

seed::WorldOp lavaOp(float centerX, float centerZ, float radius) {
    seed::WorldOp op;
    op.kind = seed::WorldOpKind::MaterialLava;
    op.centerX = centerX;
    op.centerZ = centerZ;
    op.radius = radius;
    op.innerRadius = radius * 0.36f;
    op.intensity = 1.4f;
    return op;
}

seed::WorldOp eruptionOp(float centerX, float centerZ, float baseY, float radius, float height) {
    seed::WorldOp op;
    op.kind = seed::WorldOpKind::WeatherEruption;
    op.centerX = centerX;
    op.centerZ = centerZ;
    op.centerY = baseY;
    op.radius = radius;
    op.height = height;
    op.intensity = 0.85f;
    return op;
}

seed::GeomShape ringShape(float centerX, float y, float centerZ, std::uint32_t index, core::Rng& rng) {
    seed::GeomShape shape;
    shape.kind = seed::GeomKind::Torus;
    shape.combine = seed::GeomCombine::Union;
    shape.center = {centerX, y, centerZ};
    shape.majorRadius = 1.7f + rng.nextFloat() * 0.9f;
    shape.minorRadius = 0.32f + rng.nextFloat() * 0.18f;
    shape.rotation = {50.0f + rng.nextFloat() * 30.0f, rng.nextFloat() * 40.0f - 20.0f, rng.nextFloat() * 30.0f};
    shape.spin = {rng.nextFloat() * 100.0f - 50.0f, rng.nextFloat() * 100.0f - 50.0f, rng.nextFloat() * 40.0f - 20.0f};
    shape.orbitCenter = {centerX, 34.0f + rng.nextFloat() * 6.0f, centerZ};
    shape.orbitRadius = 9.0f + static_cast<float>(index) * 3.0f + rng.nextFloat() * 3.0f;
    shape.orbitSpeed = (rng.range(0, 1) == 0 ? 1.0f : -1.0f) * (22.0f + rng.nextFloat() * 55.0f);
    shape.orbitPhase = static_cast<float>(index) * 57.0f + rng.nextFloat() * 20.0f;
    return shape;
}

void addObjects(seed::Seed& s, core::Rng& rng) {
    s.objects.clear();
    for (int i = 0; i < 3; ++i) {
        seed::ChargedObjectParams o;
        o.position = {44.0f + rng.nextFloat() * 36.0f, 36.0f + rng.nextFloat() * 14.0f, -2.0f + rng.nextFloat() * 24.0f};
        o.velocity = {rng.nextFloat() * 2.0f - 1.0f, 0.0f, 0.0f};
        o.radius = 1.3f + rng.nextFloat() * 0.7f;
        o.mass = 0.8f + rng.nextFloat() * 0.8f;
        o.charge = (i % 2 == 0 ? 1.0f : -1.0f) * (1.0f + rng.nextFloat());
        s.objects.push_back(o);
    }
}

seed::Seed volcanicBase(const std::string& id, const std::string& desc, std::uint32_t seedNumber,
                        std::uint32_t variant, core::Rng& rng, float& vx, float& vz) {
    seed::Seed s = baseSeed(id, desc, seedNumber, rng);
    s.fields.waterWindCoupling = 0.06f;
    s.fields.waterElectricCoupling = 0.02f;
    s.execution.maxSteps = 128;
    s.execution.shadowSteps = 12;
    s.execution.samples = 2;
    vx = 100.0f + rng.nextFloat() * 20.0f;
    vz = -40.0f + rng.nextFloat() * 12.0f;
    const float vh = 48.0f + rng.nextFloat() * 16.0f;
    const float vr = 32.0f + rng.nextFloat() * 10.0f;
    const float riverX = 30.0f + rng.nextFloat() * 10.0f;
    s.world.operations.push_back(valleyOp(riverX, 22.0f, 14.0f, 14.0f));
    s.world.operations.push_back(riverOp(riverX, 11.0f, 10.0f, 14.0f));
    s.world.operations.push_back(volcanoOp(vx, vz, vh, vr, vr * 0.26f));
    s.world.operations.push_back(snowOp(vh * 0.62f, 140.0f));
    s.world.operations.push_back(glacierOp(22.0f, 48.0f));
    s.world.operations.push_back(cloudsOp(rng));
    s.world.operations.push_back(rainOp(rng, variant % 5 == 4));
    s.world.operations.push_back(lavaOp(vx, vz, vr * 0.36f));
    s.world.operations.push_back(eruptionOp(vx, vz, vh * 0.55f, vr * 0.16f, vh * 0.9f));
    addObjects(s, rng);
    return s;
}

} // namespace

const std::vector<MotifInfo>& motifs() {
    static const std::vector<MotifInfo> list{
        {"volcanic-coast", "Coastal volcano, lava and eruption, carved river, snow/glacier, dark clouds and rain."},
        {"rings-storm", "Volcanic coast with animated rings orbiting and spinning through heavy rain."},
        {"undersea-cave", "Shallow coast with rain, water optics and an ellipsoidal cave carved under the sea floor."},
    };
    return list;
}

bool isMotif(std::string_view name) {
    for (const MotifInfo& m : motifs())
        if (m.name == name)
            return true;
    return false;
}

seed::Seed generateSeed(std::string_view motif, std::uint32_t seedNumber, std::uint32_t variant) {
    if (!isMotif(motif))
        throw std::invalid_argument("unknown motif '" + std::string(motif) + "' (see --list-motifs)");
    core::Rng rng(static_cast<std::uint64_t>(seedNumber) * 0x9e3779b97f4a7c15ULL + 0xC0FFEEULL +
                      static_cast<std::uint64_t>(variant) * 0x85ebca6bULL,
                  0xda3e39cb94b95bdbULL);
    const std::string id = std::string(motif) + "-" + std::to_string(seedNumber) + "-v" + std::to_string(variant);
    std::string desc = "Procedural motif '" + std::string(motif) + "' seed " + std::to_string(seedNumber) +
                       " variant " + std::to_string(variant);

    if (motif == "volcanic-coast") {
        float vx = 0.0f, vz = 0.0f;
        seed::Seed s = volcanicBase(id, desc, seedNumber, variant, rng, vx, vz);
        return s;
    }
    if (motif == "rings-storm") {
        float vx = 0.0f, vz = 0.0f;
        seed::Seed s = volcanicBase(id, desc, seedNumber, variant, rng, vx, vz);
        // Replace precipitation with heavier rain (motif weather).
        s.world.operations.erase(
            std::remove_if(s.world.operations.begin(), s.world.operations.end(),
                           [](const seed::WorldOp& op) {
                               return op.kind == seed::WorldOpKind::WeatherPrecipitation;
                           }),
            s.world.operations.end());
        for (int k = 0; k < 2; ++k) {
            seed::WorldOp rain = rainOp(rng);
            rain.intensity = 0.85f;
            rain.rate = 0.012f;
            s.world.operations.push_back(rain);
        }
        const std::uint32_t ringCount = 4u + rng.range(0, 4);
        for (std::uint32_t i = 0; i < ringCount && s.world.geometry.size() < seed::MAX_GEOMETRY; ++i)
            s.world.geometry.push_back(ringShape(vx, 34.0f, vz, i, rng));
        s.clouds.coverage = 0.85f;
        s.clouds.opacity = 0.96f;
        return s;
    }
    // undersea-cave
    {
        seed::Seed s = baseSeed(id, desc, seedNumber, rng);
        s.water.erosion.enabled = true;
        s.fields.waterWindCoupling = 0.05f;
        s.fields.waterElectricCoupling = 0.015f;
        s.execution.maxSteps = 128;
        s.execution.shadowSteps = 10;
        s.execution.samples = 2;
        s.terrain.amplitude = 34.0f + rng.nextFloat() * 8.0f;
        s.world.operations.push_back(valleyOp(32.0f, 24.0f, 12.0f, 12.0f));
        s.world.operations.push_back(riverOp(32.0f, 12.0f, 8.0f, 12.0f));
        seed::WorldOp cave;
        cave.kind = seed::WorldOpKind::TerrainCave;
        cave.centerX = 58.0f + rng.nextFloat() * 16.0f;
        cave.centerY = 5.0f + rng.nextFloat() * 4.0f;
        cave.centerZ = 30.0f + rng.nextFloat() * 14.0f;
        cave.radiusX = 11.0f + rng.nextFloat() * 4.0f;
        cave.radiusY = 5.5f + rng.nextFloat() * 2.0f;
        cave.radiusZ = 11.0f + rng.nextFloat() * 4.0f;
        s.world.operations.push_back(cave);
        s.world.operations.push_back(cloudsOp(rng));
        s.world.operations.push_back(rainOp(rng));
        addObjects(s, rng);
        return s;
    }
}

} // namespace seedlab::synthesis
