#include "synthesis/landscape.hpp"

#include "core/hash.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <thread>

namespace seedlab::synthesis {

using core::Vec3;

void resolveCaveHit(const seed::Seed& s, const CompiledScene& cs, Vec3 ro, Vec3 rd, int maxSteps, bool& hit,
                    float& tHit, bool& caveWall, Vec3& caveNormal);
Vec3 shadeCaveWall(const seed::Seed& s, const CompiledScene& cs, Vec3 p, Vec3 rd, Vec3 n);

namespace {

constexpr float MAX_RAY_DISTANCE = 900.0f;
constexpr float SUN_SHADOW_DISTANCE = 160.0f;
constexpr float NORMAL_EPSILON = 0.2f;
constexpr int MARCH_REFINE_STEPS = 8;
constexpr float CLOUD_LACUNARITY = 2.07f;
constexpr float CLOUD_GAIN = 0.5f;
constexpr int CLOUD_OCTAVES = 5;

float hash2(int x, int z, std::uint32_t seed) { return core::hash2(x, z, seed); }

// 5-octave unridged fBm used by the cloud layer; mirrored in landscape.slang.
float cloudNoise(float x, float z, std::uint32_t noiseSeed) {
    float sum = 0.0f;
    float amplitudeSum = 0.0f;
    float amplitude = 1.0f;
    for (int i = 0; i < CLOUD_OCTAVES; ++i) {
        sum += amplitude * valueNoise(x, z, noiseSeed + static_cast<std::uint32_t>(i) * 67u);
        amplitudeSum += amplitude;
        x = x * CLOUD_LACUNARITY + 13.1f;
        z = z * CLOUD_LACUNARITY - 7.7f;
        amplitude *= CLOUD_GAIN;
    }
    return sum / amplitudeSum;
}

struct EcosystemPalette {
    Vec3 grass;
    Vec3 rock;
    Vec3 snow;
    Vec3 shore;
    Vec3 deepWater;
    Vec3 reflectionTint;
    float snowLineFactor;
};

// One palette per ecosystem id; the GPU receives the id in Globals.info.w and mirrors this table.
EcosystemPalette ecosystemPalette(int id) {
    switch (id) {
        case 1: // tropical
            return {{0.10f, 0.30f, 0.10f}, {0.30f, 0.24f, 0.18f}, {0.82f, 0.84f, 0.80f}, {0.62f, 0.53f, 0.36f},
                    {0.010f, 0.11f, 0.13f}, {0.35f, 0.75f, 0.85f}, 0.58f};
        case 2: // temperate
            return {{0.16f, 0.24f, 0.11f}, {0.25f, 0.24f, 0.21f}, {0.84f, 0.87f, 0.90f}, {0.42f, 0.39f, 0.31f},
                    {0.012f, 0.06f, 0.07f}, {0.42f, 0.58f, 0.72f}, 0.44f};
        case 3: // volcanic
            return {{0.12f, 0.10f, 0.09f}, {0.17f, 0.15f, 0.15f}, {0.55f, 0.48f, 0.44f}, {0.18f, 0.15f, 0.13f},
                    {0.02f, 0.075f, 0.085f}, {0.50f, 0.48f, 0.52f}, 0.50f};
        default: // alpine
            return {{0.18f, 0.26f, 0.13f}, {0.27f, 0.23f, 0.19f}, {0.86f, 0.89f, 0.93f}, {0.45f, 0.40f, 0.30f},
                    {0.012f, 0.055f, 0.075f}, {0.45f, 0.60f, 0.78f}, 0.36f};
    }
}

int resolveEcosystem(const seed::EcosystemParams& ecosystem, std::uint32_t seedNumber) {
    if (ecosystem.type == "tropical")
        return 1;
    if (ecosystem.type == "temperate")
        return 2;
    if (ecosystem.type == "volcanic")
        return 3;
    if (ecosystem.type == "auto")
        return static_cast<int>(core::pcgHash(seedNumber ^ 0x9e3779b9u) % 4u);
    return 0;
}

constexpr float WORLD_TWO_PI = 2.0f * 3.14159265358979323846f;

// v8 world operation helpers (mirrored in shaders/landscape.slang under SEEDLAB_WORLD).
float worldTerrainOffset(const seed::Seed& s, float x, float z) {
    float offset = 0.0f;
    for (const seed::WorldOp& op : s.world.operations) {
        if (op.kind == seed::WorldOpKind::TerrainValley || op.kind == seed::WorldOpKind::HydrologyRiver) {
            const float pathX = op.centerX + op.meander * std::sin(WORLD_TWO_PI * z / op.wavelength);
            const float d = (x - pathX) / op.width;
            const float d2 = d * d;
            if (d2 < 80.0f)
                offset -= op.depth * std::exp(-d2);
        } else if (op.kind == seed::WorldOpKind::TerrainVolcano) {
            const float dx = x - op.centerX;
            const float dz = z - op.centerZ;
            const float r = std::sqrt(dx * dx + dz * dz);
            const float cone = std::max(0.0f, 1.0f - r / op.radius);
            offset += op.height * cone * cone;
            if (op.craterRadius > 0.0f) {
                const float q = r / op.craterRadius;
                const float q2 = q * q;
                if (q2 < 80.0f)
                    offset -= op.craterDepth * std::exp(-q2);
            }
        }
    }
    return offset;
}

float sceneTerrainHeight(const seed::Seed& s, const CompiledScene& cs, float x, float z) {
    float result;
    if (s.version >= 13 && s.execution.terrainCache && cs.heightCache) {
        float cached = 0.0f;
        if (sampleHeightCache(*cs.heightCache, x, z, cached))
            result = cached;
        else
            result = terrainHeight(s, x, z);
    } else {
        const float base = terrainHeight(s.terrain, s.seed, x, z);
        result = base;
        if (!s.world.operations.empty())
            result += worldTerrainOffset(s, x, z);
    }
    if (s.version >= 11 && s.water.erosion.enabled && cs.shallow && !cs.shallow->height.empty())
        result += shallowSampleHeight(s, *cs.shallow, x, z);
    return result;
}

Vec3 sceneTerrainNormal(const seed::Seed& s, const CompiledScene& cs, float x, float z, float eps) {
    const bool worldShape = !s.world.operations.empty() ||
                            (s.version >= 11 && s.water.erosion.enabled && cs.shallow);
    if (!worldShape)
        return terrainNormal(s.terrain, s.seed, x, z, eps);
    const float hL = sceneTerrainHeight(s, cs, x - eps, z);
    const float hR = sceneTerrainHeight(s, cs, x + eps, z);
    const float hD = sceneTerrainHeight(s, cs, x, z - eps);
    const float hU = sceneTerrainHeight(s, cs, x, z + eps);
    return core::normalize(Vec3{hL - hR, 2.0f * eps, hD - hU});
}

Vec3 applyWorldMaterials(const seed::Seed& s, Vec3 albedo, Vec3 p, Vec3 n) {
    for (const seed::WorldOp& op : s.world.operations) {
        if (op.kind == seed::WorldOpKind::MaterialSnow || op.kind == seed::WorldOpKind::MaterialGlacier) {
            const float span = op.maxHeight - op.minHeight;
            const float fade = std::max(0.5f, std::min(4.0f, span * 0.25f));
            const float altitude = core::smoothstep(op.minHeight, op.minHeight + fade, p.y) *
                                   (1.0f - core::smoothstep(op.maxHeight - fade, op.maxHeight, p.y));
            const float steepness = 1.0f - n.y;
            const float slopeFactor = 1.0f - core::smoothstep(op.slopeMax, op.slopeMax + 0.15f, steepness);
            const float mask = altitude * slopeFactor * op.blend;
            const Vec3 tint = op.kind == seed::WorldOpKind::MaterialSnow ? Vec3{0.88f, 0.91f, 0.95f}
                                                                         : Vec3{0.55f, 0.72f, 0.80f};
            albedo = core::mix(albedo, tint, mask);
        } else if (op.kind == seed::WorldOpKind::HydrologyRiver) {
            const float pathX = op.centerX + op.meander * std::sin(WORLD_TWO_PI * p.z / op.wavelength);
            const float d = (p.x - pathX) / op.width;
            const float d2 = d * d;
            if (d2 < 80.0f) {
                const float wet = std::exp(-d2) * op.wetness;
                albedo = albedo * (1.0f - 0.35f * wet);
            }
        }
    }
    return albedo;
}

float geometryShapeRadius(const seed::GeomShape& shape);

void geometryBounds(const seed::Seed& seed, Vec3& center, float& bound) {
    if (seed.world.geometry.empty()) {
        center = {0.0f, 0.0f, 0.0f};
        bound = 0.0f;
        return;
    }
    Vec3 min{1e30f, 1e30f, 1e30f};
    Vec3 max{-1e30f, -1e30f, -1e30f};
    const auto includePoint = [&](float x, float y, float z, float r) {
        min.x = std::min(min.x, x - r);
        min.y = std::min(min.y, y - r);
        min.z = std::min(min.z, z - r);
        max.x = std::max(max.x, x + r);
        max.y = std::max(max.y, y + r);
        max.z = std::max(max.z, z + r);
    };
    const auto orbitExtent = [&](const seed::GeomShape& shape) {
        if (seed.version >= 12 && shape.orbitRadius > 0.0f) {
            const float r = geometryShapeRadius(shape);
            includePoint(shape.orbitCenter.x, shape.orbitCenter.y, shape.orbitCenter.z, r + shape.orbitRadius);
        } else {
            includePoint(shape.center.x, shape.center.y, shape.center.z, geometryShapeRadius(shape));
        }
    };
    for (const seed::GeomShape& shape : seed.world.geometry)
        orbitExtent(shape);
    center = (min + max) * 0.5f;
    bound = 0.0f;
    for (const seed::GeomShape& shape : seed.world.geometry) {
        const float r = geometryShapeRadius(shape);
        const Vec3 c = (seed.version >= 12 && shape.orbitRadius > 0.0f) ? shape.orbitCenter : shape.center;
        const float extra = (seed.version >= 12 && shape.orbitRadius > 0.0f) ? shape.orbitRadius : 0.0f;
        bound = std::max(bound, core::length(c - center) + r + extra);
    }
}

struct EffectiveClouds {
    bool enabled = false;
    float coverage = 0.55f;
    float opacity = 0.85f;
    float darkness = 0.0f;
    float scale = 0.002f;
    float speed = 0.05f;
    float height = 90.0f;
};

float geometryShapeRadius(const seed::GeomShape& shape) {
    using seed::GeomKind;
    switch (shape.kind) {
        case GeomKind::Sphere:
        case GeomKind::Tetrahedron:
        case GeomKind::Octahedron:
        case GeomKind::Dodecahedron:
        case GeomKind::Icosahedron:
        case GeomKind::Pyramid:
            return shape.kind == GeomKind::Pyramid
                       ? std::sqrt(shape.radius * shape.radius + 0.25f * shape.height * shape.height)
                       : shape.radius;
        case GeomKind::Ellipsoid:
            return std::max(shape.radii.x, std::max(shape.radii.y, shape.radii.z));
        case GeomKind::Box:
            return 0.5f * std::sqrt(shape.size.x * shape.size.x + shape.size.y * shape.size.y +
                                    shape.size.z * shape.size.z);
        case GeomKind::Prism:
        case GeomKind::Hyperboloid: {
            const float r = std::max(shape.radius, shape.topRadius);
            return std::sqrt(r * r + 0.25f * shape.height * shape.height);
        }
        case GeomKind::Polygon: {
            const float r = shape.radius;
            return std::sqrt(r * r + 0.25f * shape.thickness * shape.thickness);
        }
        case GeomKind::Torus:
            return shape.majorRadius + shape.minorRadius;
        case GeomKind::Capsule:
            return 0.5f * shape.height;
    }
    return shape.radius;
}

EffectiveClouds effectiveClouds(const seed::Seed& s) {
    EffectiveClouds c;
    c.enabled = s.clouds.enabled;
    c.coverage = s.clouds.coverage;
    c.opacity = s.clouds.opacity;
    c.scale = s.clouds.scale;
    c.speed = s.clouds.speed;
    c.height = s.clouds.height;
    if (s.version >= 8) {
        if (const seed::WorldOp* op = seed::lastOperation(s, seed::WorldOpKind::WeatherClouds)) {
            c.enabled = true;
            c.coverage = op->coverage;
            c.opacity = op->opacity;
            c.darkness = op->darkness;
            c.scale = op->scale;
            c.speed = op->speed;
            c.height = op->cloudHeight;
        }
    }
    return c;
}

float shallowSurfaceHeight(const seed::Seed& s, const CompiledScene& cs, float x, float z) {
    if (!cs.shallow)
        return s.water.level;
    return s.water.level + shallowSampleEta(s, *cs.shallow, x, z);
}

WaterSample shallowWaterSample(const seed::Seed& s, const CompiledScene& cs, float x, float z) {
    WaterSample sample;
    sample.height = s.water.level;
    if (!cs.shallow)
        return sample;
    sample.height += shallowSampleEta(s, *cs.shallow, x, z);
    const float dx = s.water.shallow.domainSize / static_cast<float>(shallowGridSize(s.water.shallow));
    const float eps = dx * 0.75f;
    const float hL = shallowSampleEta(s, *cs.shallow, x - eps, z);
    const float hR = shallowSampleEta(s, *cs.shallow, x + eps, z);
    const float hD = shallowSampleEta(s, *cs.shallow, x, z - eps);
    const float hU = shallowSampleEta(s, *cs.shallow, x, z + eps);
    sample.gradX = (hR - hL) / (2.0f * eps);
    sample.gradZ = (hU - hD) / (2.0f * eps);
    return sample;
}

float shadowVisibility(const seed::Seed& s, const CompiledScene& cs, Vec3 p, Vec3 sunDir) {
    if (s.execution.shadowSteps == 0)
        return 1.0f;
    if (sunDir.y <= 0.0f)
        return 0.0f;
    const float stepLen = SUN_SHADOW_DISTANCE / static_cast<float>(s.execution.shadowSteps);
    float dist = 0.75f;
    float visibility = 1.0f;
    for (std::uint32_t i = 0; i < s.execution.shadowSteps; ++i) {
        const Vec3 q = p + sunDir * dist;
        if (q.y > cs.maxHeight)
            break;
        const float h = sceneTerrainHeight(s, cs, q.x, q.z);
        const float clearance = q.y - h;
        if (clearance < 0.0f) {
            visibility = 0.0f;
            break;
        }
        visibility = std::min(visibility, core::clamp01(clearance * 8.0f / dist));
        dist += stepLen;
    }
    return visibility;
}

struct ObjectHit {
    float t = 1e30f;
    Vec3 center{};
    float radius = 0.0f;
    float charge = 0.0f;
};

bool intersectObjects(const seed::Seed& s, const CompiledScene& cs, Vec3 ro, Vec3 rd, ObjectHit& hit) {
    if (s.version < 6 || !cs.shallow || cs.shallow->objects.empty())
        return false;
    float best = 1e30f;
    int bestIndex = -1;
    const auto& objects = cs.shallow->objects;
    for (std::size_t k = 0; k < objects.size(); ++k) {
        const ObjectState& object = objects[k];
        const Vec3 oc = ro - object.position;
        const float b = core::dot(oc, rd);
        const float c = core::dot(oc, oc) - object.radius * object.radius;
        const float disc = b * b - c;
        if (disc < 0.0f)
            continue;
        const float sq = std::sqrt(disc);
        float t = -b - sq;
        if (t < 0.01f)
            t = -b + sq;
        if (t > 0.01f && t < best) {
            best = t;
            bestIndex = static_cast<int>(k);
        }
    }
    if (bestIndex < 0)
        return false;
    const ObjectState& object = objects[static_cast<std::size_t>(bestIndex)];
    hit.t = best;
    hit.center = object.position;
    hit.radius = object.radius;
    hit.charge = object.charge;
    return true;
}

Vec3 shadeObject(const seed::Seed& s, const CompiledScene& cs, Vec3 p, Vec3 rd, const ObjectHit& hit) {
    const Vec3 n = (p - hit.center) / hit.radius;
    Vec3 albedo{0.62f, 0.64f, 0.68f};
    if (hit.charge > 0.0f)
        albedo = {1.0f, 0.42f, 0.22f};
    else if (hit.charge < 0.0f)
        albedo = {0.20f, 0.52f, 1.0f};
    const float ndl = std::max(core::dot(n, cs.sunDirection), 0.0f);
    const float visibility = ndl > 0.0f ? shadowVisibility(s, cs, p, cs.sunDirection) : 0.0f;
    const Vec3 ambient = core::mix(s.atmosphere.skyHorizon, s.atmosphere.skyZenith, 0.5f) * s.atmosphere.ambient;
    const Vec3 direct = s.sun.color * (s.sun.intensity * ndl * visibility);
    Vec3 color = albedo * (ambient + direct);
    const float rim = std::pow(1.0f - std::max(core::dot(n, -rd), 0.0f), 3.0f);
    const float chargeGlow = 0.15f + std::min(std::fabs(hit.charge), 4.0f) * 0.05f;
    color = color + albedo * (rim * chargeGlow);
    return color;
}

void applyNextMaterials(const seed::Seed& s, const CompiledScene& cs, Vec3& albedo, Vec3 p, Vec3 n, Vec3& emission) {
    if (s.version < 10)
        return;
    for (const seed::WorldOp& op : s.world.operations) {
        if (op.kind == seed::WorldOpKind::FloraForest) {
            const float dx = p.x - op.centerX;
            const float dz = p.z - op.centerZ;
            const float edgeNoise = valueNoise(p.x * 0.045f + 1.3f, p.z * 0.045f - 4.2f, s.seed + 347u);
            const float effectiveRadius = op.radius * (0.86f + 0.26f * edgeNoise);
            const float dist = std::sqrt(dx * dx + dz * dz);
            if (dist >= effectiveRadius)
                continue;
            const float region = 1.0f - core::smoothstep(0.80f, 1.0f, dist / effectiveRadius);
            const float span = op.maxHeight - op.minHeight;
            const float fade = std::max(0.5f, std::min(4.0f, span * 0.25f));
            const float altitude = core::smoothstep(op.minHeight, op.minHeight + fade, p.y) *
                                   (1.0f - core::smoothstep(op.maxHeight - fade, op.maxHeight, p.y));
            const float n1 = valueNoise(p.x * op.canopyScale, p.z * op.canopyScale, s.seed + 331u);
            const float n2 = valueNoise(p.x * op.canopyScale * 2.1f + 7.3f, p.z * op.canopyScale * 2.1f - 3.1f,
                                        s.seed + 337u);
            const float crown = n1 * 0.65f + n2 * 0.35f;
            const float mask = region * altitude *
                               core::smoothstep(0.34f, 0.62f, crown + (op.density - 0.5f) * 0.5f) * op.blend;
            const float slopeShade = std::clamp(0.55f + 0.45f * n.y, 0.45f, 1.0f);
            const Vec3 canopy = core::mix(Vec3{0.05f, 0.14f, 0.045f}, Vec3{0.14f, 0.30f, 0.09f},
                                          core::smoothstep(0.35f, 0.75f, crown)) * slopeShade;
            albedo = core::mix(albedo, canopy, mask);
        } else if (op.kind == seed::WorldOpKind::MaterialLava) {
            const float dx = p.x - op.centerX;
            const float dz = p.z - op.centerZ;
            const float dist = std::sqrt(dx * dx + dz * dz);
            if (dist >= op.radius * 1.9f)
                continue;
            const float edgeNoise = valueNoise(p.x * 0.11f + 3.1f, p.z * 0.11f - 1.7f, s.seed + 409u);
            const float outer = op.radius * (0.82f + 0.30f * edgeNoise);
            const float inner = op.innerRadius * (0.75f + 0.25f * edgeNoise);
            const float halo = 1.0f - core::smoothstep(outer * 0.95f, outer * 1.85f, dist);
            if (halo > 0.0f) {
                const Vec3 basalt{0.14f, 0.11f, 0.10f};
                albedo = core::mix(albedo, basalt, halo * 0.55f);
            }
            const float mask = dist < outer ? (inner >= outer ? 1.0f : (1.0f - core::smoothstep(inner, outer, dist)))
                                            : 0.0f;
            if (mask <= 0.0f)
                continue;
            const float noise = valueNoise(p.x * 0.18f + cs.time * 0.07f, p.z * 0.18f - cs.time * 0.05f, s.seed + 401u);
            const float heat = mask * op.intensity * core::smoothstep(0.32f, 0.72f, noise);
            const Vec3 crust{0.10f, 0.075f, 0.065f};
            albedo = core::mix(albedo, crust, mask * 0.88f);
            const Vec3 hot = core::mix(Vec3{1.0f, 0.22f, 0.02f}, Vec3{1.0f, 0.68f, 0.16f},
                                       core::smoothstep(0.55f, 0.85f, noise));
            emission = emission + hot * (heat * 2.4f);
        }
    }
}

Vec3 shadeTerrain(const seed::Seed& s, const CompiledScene& cs, Vec3 p) {
    const Vec3 n = sceneTerrainNormal(s, cs, p.x, p.z, NORMAL_EPSILON);
    const float slope = 1.0f - n.y;
    const float variation = valueNoise(p.x * 0.12f, p.z * 0.12f, s.seed + 53u) - 0.5f;
    const float rockMix = core::smoothstep(0.18f, 0.55f, slope + 0.15f * variation);
    const EcosystemPalette palette = ecosystemPalette(cs.ecosystem);
    const float snowLine = palette.snowLineFactor * s.terrain.amplitude;
    const float snowMix = core::smoothstep(snowLine, snowLine + 6.0f, p.y - slope * 10.0f + variation * 2.0f);

    Vec3 albedo = core::mix(palette.grass, palette.rock, rockMix);
    albedo = core::mix(albedo, palette.snow, snowMix);
    if (s.water.enabled) {
        const float shore = 1.0f - core::smoothstep(s.water.level, s.water.level + 2.5f, p.y);
        albedo = core::mix(albedo, palette.shore, 0.6f * shore);
    }
    if (!s.world.operations.empty())
        albedo = applyWorldMaterials(s, albedo, p, n);
    Vec3 emission{0.0f, 0.0f, 0.0f};
    if (s.version >= 10)
        applyNextMaterials(s, cs, albedo, p, n, emission);

    const Vec3 sunDir = cs.sunDirection;
    const float ndl = std::max(core::dot(n, sunDir), 0.0f);
    const float visibility = ndl > 0.0f ? shadowVisibility(s, cs, p, sunDir) : 0.0f;
    const Vec3 ambient = core::mix(s.atmosphere.skyHorizon, s.atmosphere.skyZenith, 0.5f) * s.atmosphere.ambient;
    const Vec3 direct = s.sun.color * (s.sun.intensity * ndl * visibility);
    return albedo * (ambient + direct) + emission;
}

bool intersectTerrain(const seed::Seed& s, const CompiledScene& cs, Vec3 ro, Vec3 rd, int maxSteps, float& tHit);

Vec3 shadeWater(const seed::Seed& s, const CompiledScene& cs, Vec3 p, Vec3 rd) {
    const EcosystemPalette palette = ecosystemPalette(cs.ecosystem);
    Vec3 wn;
    if (s.water.model == "spectral") {
        const WaterSample ws = waterSurface(s, cs, p.x, p.z);
        wn = core::normalize(Vec3{-ws.gradX, 1.0f, -ws.gradZ});
    } else if (s.water.model == "shallow") {
        const WaterSample ws = shallowWaterSample(s, cs, p.x, p.z);
        wn = core::normalize(Vec3{-ws.gradX, 1.0f, -ws.gradZ});
    } else {
        const float rippleScale = 0.35f;
        const float animate = cs.time * s.animation.waterSpeed;
        const float px = p.x + animate * 2.0f;
        const float pz = p.z - animate * 1.1f;
        const float n0 = valueNoise(px * rippleScale, pz * rippleScale, s.seed + 91u);
        const float nx = valueNoise((px + 0.5f) * rippleScale, pz * rippleScale, s.seed + 91u) - n0;
        const float nz = valueNoise(px * rippleScale, (pz + 0.5f) * rippleScale, s.seed + 91u) - n0;
        wn = core::normalize(Vec3{-nx * 2.0f, 1.0f, -nz * 2.0f});
    }

    const float dn = core::dot(rd, wn);
    Vec3 reflDir = rd - wn * (2.0f * dn);
    if (reflDir.y < 0.03f)
        reflDir.y = 0.03f;
    reflDir = core::normalize(reflDir);

    const Vec3 reflected = skyColor(s, cs, reflDir) * palette.reflectionTint;
    const float cosI = std::max(-dn, 0.0f);
    const float fresnel = 0.03f + 0.55f * std::pow(1.0f - cosI, 5.0f);
    const Vec3 ambient = core::mix(s.atmosphere.skyHorizon, s.atmosphere.skyZenith, 0.5f) * s.atmosphere.ambient;
    const Vec3 deep = palette.deepWater * (ambient + s.sun.color * (s.sun.intensity * 0.35f));
    Vec3 color = core::mix(deep, reflected, fresnel);
    const float spec = std::pow(std::max(core::dot(reflDir, cs.sunDirection), 0.0f), 350.0f) * 2.5f * s.sun.intensity;
    color = color + s.sun.color * spec;
    return color;
}

Vec3 shadeWaterOptics(const seed::Seed& s, const CompiledScene& cs, Vec3 p, Vec3 rd) {
    const EcosystemPalette palette = ecosystemPalette(cs.ecosystem);
    Vec3 wn;
    if (s.water.model == "spectral") {
        const WaterSample ws = waterSurface(s, cs, p.x, p.z);
        wn = core::normalize(Vec3{-ws.gradX, 1.0f, -ws.gradZ});
    } else if (s.water.model == "shallow") {
        const WaterSample ws = shallowWaterSample(s, cs, p.x, p.z);
        wn = core::normalize(Vec3{-ws.gradX, 1.0f, -ws.gradZ});
    } else {
        const float rippleScale = 0.35f;
        const float animate = cs.time * s.animation.waterSpeed;
        const float px = p.x + animate * 2.0f;
        const float pz = p.z - animate * 1.1f;
        const float n0 = valueNoise(px * rippleScale, pz * rippleScale, s.seed + 91u);
        const float nx = valueNoise((px + 0.5f) * rippleScale, pz * rippleScale, s.seed + 91u) - n0;
        const float nz = valueNoise(px * rippleScale, (pz + 0.5f) * rippleScale, s.seed + 91u) - n0;
        wn = core::normalize(Vec3{-nx * 2.0f, 1.0f, -nz * 2.0f});
    }

    const float dn = core::dot(rd, wn);
    Vec3 reflDir = rd - wn * (2.0f * dn);
    if (reflDir.y < 0.03f)
        reflDir.y = 0.03f;
    reflDir = core::normalize(reflDir);

    const Vec3 reflected = skyColor(s, cs, reflDir) * palette.reflectionTint;
    const float cosI = std::max(-dn, 0.0f);
    const auto& optics = s.water.optics;
    const Vec3 ambient = core::mix(s.atmosphere.skyHorizon, s.atmosphere.skyZenith, 0.5f) * s.atmosphere.ambient;
    const Vec3 deep = palette.deepWater * (ambient + s.sun.color * (s.sun.intensity * 0.35f));
    Vec3 refracted = deep;
    const float eta = 1.0f / optics.ior;
    const float k = std::max(0.0f, 1.0f - eta * eta * (1.0f - cosI * cosI));
    const Vec3 rt = core::normalize(rd * eta + wn * (eta * cosI - std::sqrt(k)));
    constexpr float UNDERWATER_OFFSET = 0.05f;
    const Vec3 underwaterOrigin = p + rt * UNDERWATER_OFFSET;
    float tSeabed = 0.0f;
    bool seabedHit =
        intersectTerrain(s, cs, underwaterOrigin, rt, static_cast<int>(s.execution.maxSteps), tSeabed);
    bool seabedCaveWall = false;
    Vec3 seabedCaveNormal{0.0f, 1.0f, 0.0f};
    if (seabedHit && s.version >= 10 && !s.world.operations.empty())
        resolveCaveHit(s, cs, underwaterOrigin, rt, static_cast<int>(s.execution.maxSteps), seabedHit, tSeabed,
                       seabedCaveWall, seabedCaveNormal);
    if (seabedHit) {
        const Vec3 q = underwaterOrigin + rt * tSeabed;
        const Vec3 seabed =
            seabedCaveWall ? shadeCaveWall(s, cs, q, rt, seabedCaveNormal) : shadeTerrain(s, cs, q);
        const float dist = UNDERWATER_OFFSET + tSeabed;
        const Vec3 transmittance{std::exp(-optics.absorption.x * dist),
                                 std::exp(-optics.absorption.y * dist),
                                 std::exp(-optics.absorption.z * dist)};
        refracted = Vec3{seabed.x * transmittance.x + deep.x * (1.0f - transmittance.x),
                         seabed.y * transmittance.y + deep.y * (1.0f - transmittance.y),
                         seabed.z * transmittance.z + deep.z * (1.0f - transmittance.z)};
    }
    const float f0 = core::clamp01(optics.fresnel);
    const float fresnel = f0 + (1.0f - f0) * std::pow(1.0f - cosI, 5.0f);
    Vec3 color = core::mix(refracted, reflected, fresnel);
    const float spec = std::pow(std::max(core::dot(reflDir, cs.sunDirection), 0.0f), 350.0f) * 2.5f * s.sun.intensity;
    color = color + s.sun.color * spec;
    return color;
}

Vec3 applyFog(const seed::Seed& s, const CompiledScene& cs, Vec3 color, Vec3 rd, float dist, float height) {
    if (s.atmosphere.fogDensity <= 0.0f)
        return color;
    const float optical = s.atmosphere.fogDensity * dist *
                          std::exp(-s.atmosphere.fogHeightFalloff * std::max(height, 0.0f));
    const float fog = core::clamp01(1.0f - std::exp(-optical));
    const Vec3 fogDir = core::normalize(Vec3{rd.x, 0.03f, rd.z});
    const Vec3 fogColor = skyColor(s, cs, fogDir);
    return core::mix(color, fogColor, fog);
}

bool intersectTerrain(const seed::Seed& s, const CompiledScene& cs, Vec3 ro, Vec3 rd, int maxSteps, float& tHit) {
    const float minH = cs.minHeight;
    const float maxH = cs.maxHeight;
    float tStart = 0.0f;
    float tEnd = 0.0f;
    if (ro.y > maxH) {
        if (rd.y >= -1e-6f)
            return false;
        tStart = (maxH - ro.y) / rd.y;
        tEnd = (minH - ro.y) / rd.y;
    } else if (ro.y < minH) {
        return false;
    } else if (rd.y > 1e-6f) {
        tEnd = (maxH - ro.y) / rd.y;
    } else if (rd.y < -1e-6f) {
        tEnd = (minH - ro.y) / rd.y;
    } else {
        tEnd = MAX_RAY_DISTANCE;
    }
    if (tStart < 0.0f)
        tStart = 0.0f;
    if (tEnd > MAX_RAY_DISTANCE)
        tEnd = MAX_RAY_DISTANCE;
    if (tEnd <= tStart)
        return false;

    const float span = tEnd - tStart;
    const float maxLeap = std::max(span * 0.06f, 1e-4f);
    const Vec3 startPoint = ro + rd * tStart;
    float lowerD = startPoint.y - sceneTerrainHeight(s, cs, startPoint.x, startPoint.z);
    if (lowerD <= 0.0f) {
        tHit = tStart;
        return true;
    }
    float t = tStart;
    // Adaptive stepping: far above the terrain the ray takes large steps and banks unused
    // iterations; near the surface the remaining budget shrinks the step, sharpening silhouettes.
    for (int i = 0; i < maxSteps; ++i) {
        const float remainingSteps = static_cast<float>(maxSteps - i);
        const float required = (tEnd - t) / remainingSteps;
        const float desired = lowerD * 0.6f;
        const float dt = std::max(required, std::min(desired, maxLeap));
        float nextT = t + dt;
        if (nextT > tEnd)
            nextT = tEnd;
        const Vec3 p = ro + rd * nextT;
        const float d = p.y - sceneTerrainHeight(s, cs, p.x, p.z);
        if (d <= 0.0f) {
            float a = t;
            float b = nextT;
            for (int j = 0; j < MARCH_REFINE_STEPS; ++j) {
                const float m = 0.5f * (a + b);
                const Vec3 q = ro + rd * m;
                const float dm = q.y - sceneTerrainHeight(s, cs, q.x, q.z);
                if (dm > 0.0f)
                    a = m;
                else
                    b = m;
            }
            tHit = 0.5f * (a + b);
            return true;
        }
        t = nextT;
        lowerD = d;
        if (t >= tEnd)
            break;
    }
    return false;
}

float acesChannel(float x) {
    return core::clamp01((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

Vec3 toneMapColor(Vec3 linear, float exposure) {
    const Vec3 x = linear * exposure;
    const Vec3 mapped{acesChannel(x.x), acesChannel(x.y), acesChannel(x.z)};
    const float invGamma = 1.0f / 2.2f;
    return {std::pow(mapped.x, invGamma), std::pow(mapped.y, invGamma), std::pow(mapped.z, invGamma)};
}

// R2 low-discrepancy sequence offset by a per-pixel Cranley-Patterson rotation (hash1).
// Samples == 1 keeps the pixel centre so non-AA output is unchanged.
void sampleOffset(std::uint32_t px, std::uint32_t py, std::uint32_t width, std::uint32_t sample,
                  std::uint32_t samples, float& ox, float& oy) {
    if (samples <= 1) {
        ox = 0.5f;
        oy = 0.5f;
        return;
    }
    const std::uint32_t pixel = px + py * width;
    const float jx = core::hash1(pixel * 2u + 1u);
    const float jy = core::hash1(pixel * 2u + 2u);
    float rx = 0.5f + static_cast<float>(sample) * 0.7548776662466927f;
    float ry = 0.5f + static_cast<float>(sample) * 0.5698402909980532f;
    rx -= std::floor(rx);
    ry -= std::floor(ry);
    ox = rx + jx;
    ox -= std::floor(ox);
    oy = ry + jy;
    oy -= std::floor(oy);
}

} // namespace

CompiledScene compileScene(const seed::Seed& s, std::uint32_t width, std::uint32_t height, float time,
                           bool simulateShallow, std::shared_ptr<const HeightCache> heightCache) {
    CompiledScene scene;
    const float az = core::radians(s.sun.azimuthDegrees);
    const float el = core::radians(s.sun.elevationDegrees);
    scene.sunDirection = core::normalize(Vec3{std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az)});
    const Vec3 target = s.camera.target;
    Vec3 camPos = s.camera.position;
    if (s.animation.cameraOrbitDegrees > 0.0f && s.animation.cameraOrbitPeriod > 0.0f) {
        const Vec3 offset = camPos - target;
        const float angle = core::radians(s.animation.cameraOrbitDegrees) *
                            std::sin(2.0f * core::PI * time / s.animation.cameraOrbitPeriod);
        const float ca = std::cos(angle);
        const float sa = std::sin(angle);
        camPos = target + Vec3{offset.x * ca + offset.z * sa, offset.y, -offset.x * sa + offset.z * ca};
    }
    scene.camPosition = camPos;
    scene.camForward = core::normalize(target - camPos);
    const Vec3 worldUp{0.0f, 1.0f, 0.0f};
    Vec3 rightRaw = core::cross(scene.camForward, worldUp);
    if (core::length(rightRaw) < 1e-5f)
        rightRaw = Vec3{1.0f, 0.0f, 0.0f};
    scene.camRight = core::normalize(rightRaw);
    scene.camUp = core::cross(scene.camRight, scene.camForward);
    scene.tanHalfFov = std::tan(0.5f * core::radians(s.camera.fovDegrees));
    scene.aspect = static_cast<float>(width) / static_cast<float>(height);
    scene.minHeight = -0.35f * s.terrain.amplitude - 0.01f;
    scene.maxHeight = 0.65f * s.terrain.amplitude + 0.01f;
    scene.time = time;
    scene.ecosystem = resolveEcosystem(s.ecosystem, s.seed);
    scene.waveTable = buildWaveTable(s);
    if (s.water.model == "shallow" && simulateShallow)
        scene.shallow = shallowStateAt(s, time);
    if (s.version >= 13 && s.execution.terrainCache)
        scene.heightCache = heightCache ? std::move(heightCache) : buildHeightCache(s);
    return scene;
}

SceneUniforms makeUniforms(const seed::Seed& s, const CompiledScene& scene, std::uint32_t width, std::uint32_t height,
                           std::uint32_t samples) {
    SceneUniforms u{};
    const auto store = [](float (&dst)[4], Vec3 v, float w) {
        dst[0] = v.x;
        dst[1] = v.y;
        dst[2] = v.z;
        dst[3] = w;
    };
    store(u.camPos, scene.camPosition, scene.tanHalfFov);
    store(u.camRight, scene.camRight, scene.aspect);
    store(u.camUp, scene.camUp, s.atmosphere.exposure);
    store(u.camFwd, scene.camForward, scene.time);
    store(u.sunDir, scene.sunDirection, s.sun.intensity);
    store(u.sunColor, s.sun.color, s.atmosphere.ambient);
    store(u.skyZenith, s.atmosphere.skyZenith, s.atmosphere.fogDensity);
    store(u.skyHorizon, s.atmosphere.skyHorizon, s.atmosphere.fogHeightFalloff);
    u.terrainA[0] = s.terrain.amplitude;
    u.terrainA[1] = s.terrain.baseFrequency;
    u.terrainA[2] = s.terrain.lacunarity;
    u.terrainA[3] = s.terrain.gain;
    u.terrainB[0] = s.terrain.ridgeMix;
    u.terrainB[1] = s.terrain.warp;
    u.terrainB[2] = s.water.level;
    u.terrainB[3] = s.water.enabled ? 1.0f : 0.0f;
    const EffectiveClouds clouds = effectiveClouds(s);
    u.cloudsA[0] = clouds.enabled ? 1.0f : 0.0f;
    u.cloudsA[1] = clouds.coverage;
    u.cloudsA[2] = clouds.scale;
    u.cloudsA[3] = clouds.speed;
    u.cloudsB[0] = clouds.height;
    u.cloudsB[1] = clouds.opacity;
    u.cloudsB[2] = s.animation.waterSpeed;
    u.cloudsB[3] = static_cast<float>(s.objects.size());
    const int modelId = s.water.model == "shallow" ? 2 : (s.water.model == "spectral" ? 1 : 0);
    u.waterA[0] = static_cast<float>(modelId);
    u.waterA[1] = static_cast<float>(scene.waveTable.count);
    u.waterA[2] = s.water.spectral.amplitude;
    u.waterA[3] = s.water.spectral.wavelengthMin;
    u.waterB[0] = s.water.spectral.wavelengthMax;
    u.waterB[1] = s.water.spectral.windDirectionDegrees;
    u.waterB[2] = s.water.spectral.spreadDegrees;
    u.waterB[3] = s.water.spectral.depth;
    u.shallowA[0] = static_cast<float>(shallowGridSize(s.water.shallow));
    u.shallowA[1] = s.water.shallow.domainSize;
    u.shallowA[2] = s.water.shallow.centerX;
    u.shallowA[3] = s.water.shallow.centerZ;
    u.shallowB[0] = s.water.shallow.depth;
    u.shallowB[1] = s.water.shallow.damping;
    u.shallowB[2] = shallowIsPeriodic(s.water.shallow) ? 0.0f : 1.0f;
    u.shallowB[3] = (s.version >= 11 && s.water.erosion.enabled) ? 1.0f : 0.0f;
    u.misc[0] = static_cast<float>(width);
    u.misc[1] = static_cast<float>(height);
    u.misc[2] = static_cast<float>(s.execution.maxSteps);
    u.misc[3] = static_cast<float>(s.execution.shadowSteps);
    u.info[0] = s.seed;
    u.info[1] = s.terrain.octaves;
    u.info[2] = samples;
    u.info[3] = static_cast<std::uint32_t>(scene.ecosystem);
    const bool optics = s.version >= 7 && s.water.optics.enabled;
    u.opticsA[0] = optics ? 1.0f : 0.0f;
    u.opticsA[1] = s.water.optics.absorption.x;
    u.opticsA[2] = s.water.optics.absorption.y;
    u.opticsA[3] = s.water.optics.absorption.z;
    u.opticsB[0] = s.water.optics.ior;
    u.opticsB[1] = s.water.optics.fresnel;
    u.opticsB[2] = 0.0f;
    u.opticsB[3] = 0.0f;
    const seed::WorldOp* precip =
        s.version >= 8 ? seed::lastOperation(s, seed::WorldOpKind::WeatherPrecipitation) : nullptr;
    u.worldA[0] = static_cast<float>(s.world.operations.size());
    u.worldA[1] = clouds.darkness;
    u.worldA[2] = precip ? static_cast<float>(precip->precipKind) : 0.0f;
    u.worldA[3] = precip ? precip->intensity : 0.0f;
    u.worldB[0] = precip ? precip->rate : 0.0f;
    u.worldB[1] = precip ? precip->slant : 0.0f;
    u.worldB[2] = precip ? precip->fallSpeed : 0.0f;
    u.worldB[3] = 0.0f;
    if (!s.world.geometry.empty()) {
        Vec3 center;
        float bound = 0.0f;
        geometryBounds(s, center, bound);
        u.geomA[0] = static_cast<float>(s.world.geometry.size());
        u.geomA[1] = center.x;
        u.geomA[2] = center.y;
        u.geomA[3] = center.z;
        u.geomB[0] = bound;
        u.geomB[1] = s.version >= 12 ? 1.0f : 0.0f;
    }
    if (scene.heightCache) {
        u.heightCache[0] = scene.heightCache->originX;
        u.heightCache[1] = scene.heightCache->originZ;
        u.heightCache[2] = scene.heightCache->cellSize;
        u.heightCache[3] = 1.0f;
    }
    return u;
}

WaveTable buildWaveTable(const seed::Seed& s) {
    WaveTable table;
    if (s.water.model != "spectral")
        return table;
    const auto& spec = s.water.spectral;
    const std::uint32_t count = std::clamp(spec.waves, 1u, MAX_SPECTRAL_WAVES);
    table.count = count;
    const float wind = core::radians(spec.windDirectionDegrees);
    const float spread = core::radians(spec.spreadDegrees);
    const float wavelengthRatio = spec.wavelengthMax / spec.wavelengthMin;
    const float amplitudePerWave = spec.amplitude / static_cast<float>(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const float a = core::hash1(s.seed + i * 0x9e3779b9u + 101u);
        const float b = core::hash1(s.seed + i * 0x85ebca6bu + 211u);
        const float c = core::hash1(s.seed + i * 0xc2b2ae35u + 307u);
        const float wavelength = spec.wavelengthMin * std::pow(wavelengthRatio, a);
        const float angle = wind + (b - 0.5f) * spread;
        const float dirX = std::sin(angle);
        const float dirZ = std::cos(angle);
        const float k = 2.0f * core::PI / wavelength;
        const float omega = std::sqrt(9.81f * k * std::tanh(k * spec.depth));
        table.waves[i] = {k * dirX, k * dirZ, amplitudePerWave, omega, c * 2.0f * core::PI};
    }
    return table;
}

WaterSample waterSurface(const seed::Seed& s, const CompiledScene& scene, float x, float z) {
    WaterSample sample;
    sample.height = s.water.level;
    const WaveTable& table = scene.waveTable;
    for (std::uint32_t i = 0; i < table.count; ++i) {
        const WaveComponent& w = table.waves[i];
        const float theta = w.kx * x + w.kz * z - w.omega * scene.time + w.phase;
        const float sine = std::sin(theta);
        const float cosine = std::cos(theta);
        sample.height += w.amplitude * cosine;
        sample.gradX -= w.amplitude * w.kx * sine;
        sample.gradZ -= w.amplitude * w.kz * sine;
    }
    return sample;
}

float valueNoise(float x, float z, std::uint32_t noiseSeed) {
    const float fx = std::floor(x);
    const float fz = std::floor(z);
    const int ix = static_cast<int>(fx);
    const int iz = static_cast<int>(fz);
    const float tx = x - fx;
    const float tz = z - fz;
    const float ux = tx * tx * tx * (tx * (tx * 6.0f - 15.0f) + 10.0f);
    const float uz = tz * tz * tz * (tz * (tz * 6.0f - 15.0f) + 10.0f);
    const float a = hash2(ix, iz, noiseSeed);
    const float b = hash2(ix + 1, iz, noiseSeed);
    const float c = hash2(ix, iz + 1, noiseSeed);
    const float d = hash2(ix + 1, iz + 1, noiseSeed);
    return core::mix(core::mix(a, b, ux), core::mix(c, d, ux), uz);
}

float terrainHeight(const seed::TerrainParams& t, std::uint32_t noiseSeed, float x, float z) {
    float u = x * t.baseFrequency;
    float v = z * t.baseFrequency;
    if (t.warp > 0.0f) {
        const float wu = valueNoise(u * 0.5f + 11.3f, v * 0.5f - 7.1f, noiseSeed + 17u) - 0.5f;
        const float wv = valueNoise(u * 0.5f - 5.7f, v * 0.5f + 3.9f, noiseSeed + 29u) - 0.5f;
        u += t.warp * wu * 2.0f;
        v += t.warp * wv * 2.0f;
    }
    float sum = 0.0f;
    float amplitudeSum = 0.0f;
    float amplitude = 1.0f;
    for (std::uint32_t i = 0; i < t.octaves; ++i) {
        float n = valueNoise(u, v, noiseSeed + i * 101u);
        const float ridged = 1.0f - std::fabs(2.0f * n - 1.0f);
        n = core::mix(n, ridged, t.ridgeMix);
        sum += amplitude * n;
        amplitudeSum += amplitude;
        u = u * t.lacunarity + 17.3f;
        v = v * t.lacunarity - 9.1f;
        amplitude *= t.gain;
    }
    return (sum / amplitudeSum - 0.35f) * t.amplitude;
}

Vec3 terrainNormal(const seed::TerrainParams& terrain, std::uint32_t noiseSeed, float x, float z, float eps) {
    const float hL = terrainHeight(terrain, noiseSeed, x - eps, z);
    const float hR = terrainHeight(terrain, noiseSeed, x + eps, z);
    const float hD = terrainHeight(terrain, noiseSeed, x, z - eps);
    const float hU = terrainHeight(terrain, noiseSeed, x, z + eps);
    return core::normalize(Vec3{hL - hR, 2.0f * eps, hD - hU});
}

float terrainHeight(const seed::Seed& s, float x, float z) {
    const float base = terrainHeight(s.terrain, s.seed, x, z);
    return s.world.operations.empty() ? base : base + worldTerrainOffset(s, x, z);
}

bool sampleHeightCache(const HeightCache& cache, float x, float z, float& height) {
    const float N = static_cast<float>(HEIGHT_CACHE_SIZE);
    const float fx = (x - cache.originX) / cache.cellSize;
    const float fz = (z - cache.originZ) / cache.cellSize;
    if (!(fx >= 0.0f && fz >= 0.0f && fx < N - 1.0f && fz < N - 1.0f))
        return false;
    const int ix = static_cast<int>(std::floor(fx));
    const int iz = static_cast<int>(std::floor(fz));
    const float tx = fx - static_cast<float>(ix);
    const float tz = fz - static_cast<float>(iz);
    const std::size_t base = static_cast<std::size_t>(iz) * HEIGHT_CACHE_SIZE + static_cast<std::size_t>(ix);
    const float h00 = cache.heights[base];
    const float h10 = cache.heights[base + 1];
    const float h01 = cache.heights[base + HEIGHT_CACHE_SIZE];
    const float h11 = cache.heights[base + HEIGHT_CACHE_SIZE + 1];
    height = core::mix(core::mix(h00, h10, tx), core::mix(h01, h11, tx), tz);
    return true;
}

std::shared_ptr<const HeightCache> buildHeightCache(const seed::Seed& s) {
    auto cache = std::make_shared<HeightCache>();
    cache->size = HEIGHT_CACHE_SIZE;
    const Vec3& cam = s.camera.position;
    const Vec3& target = s.camera.target;
    const float dx = cam.x - target.x;
    const float dz = cam.z - target.z;
    const float half = std::max(512.0f, std::sqrt(dx * dx + dz * dz) + 256.0f);
    cache->originX = 0.5f * (cam.x + target.x) - half;
    cache->originZ = 0.5f * (cam.z + target.z) - half;
    cache->cellSize = (2.0f * half) / static_cast<float>(HEIGHT_CACHE_SIZE - 1);
    cache->heights.resize(static_cast<std::size_t>(HEIGHT_CACHE_SIZE) * HEIGHT_CACHE_SIZE);
    const bool hasOps = !s.world.operations.empty();
    const auto buildRow = [&](std::uint32_t iz) {
        const float z = cache->originZ + static_cast<float>(iz) * cache->cellSize;
        float* row = cache->heights.data() + static_cast<std::size_t>(iz) * HEIGHT_CACHE_SIZE;
        for (std::uint32_t ix = 0; ix < HEIGHT_CACHE_SIZE; ++ix) {
            const float x = cache->originX + static_cast<float>(ix) * cache->cellSize;
            float h = terrainHeight(s.terrain, s.seed, x, z);
            if (hasOps)
                h += worldTerrainOffset(s, x, z);
            row[ix] = h;
        }
    };
    const unsigned threads = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    if (threads <= 1) {
        for (std::uint32_t iz = 0; iz < HEIGHT_CACHE_SIZE; ++iz)
            buildRow(iz);
    } else {
        std::atomic<std::uint32_t> nextRow{0};
        std::vector<std::thread> workers;
        workers.reserve(threads);
        for (unsigned t = 0; t < threads; ++t) {
            workers.emplace_back([&] {
                for (;;) {
                    const std::uint32_t iz = nextRow.fetch_add(1, std::memory_order_relaxed);
                    if (iz >= HEIGHT_CACHE_SIZE)
                        break;
                    buildRow(iz);
                }
            });
        }
        for (auto& worker : workers)
            worker.join();
    }
    return cache;
}

Vec3 terrainNormal(const seed::Seed& s, float x, float z, float eps) {
    if (s.world.operations.empty())
        return terrainNormal(s.terrain, s.seed, x, z, eps);
    const float hL = terrainHeight(s, x - eps, z);
    const float hR = terrainHeight(s, x + eps, z);
    const float hD = terrainHeight(s, x, z - eps);
    const float hU = terrainHeight(s, x, z + eps);
    return core::normalize(Vec3{hL - hR, 2.0f * eps, hD - hU});
}

Vec3 skyColor(const seed::Seed& s, const CompiledScene& scene, Vec3 direction) {
    const auto& a = s.atmosphere;
    const float up = core::clamp01(direction.y);
    Vec3 sky = core::mix(a.skyHorizon, a.skyZenith, std::pow(up, 0.35f));
    const float sd = std::max(core::dot(direction, scene.sunDirection), 0.0f);
    const Vec3 sun = s.sun.color * s.sun.intensity;
    const EffectiveClouds clouds = effectiveClouds(s);
    if (!clouds.enabled) {
        sky = sky + sun * (std::pow(sd, 16.0f) * 0.14f + std::pow(sd, 180.0f) * 0.38f);
        const float disk = core::smoothstep(0.99955f, 0.99985f, sd);
        sky = sky + sun * (disk * 2.0f);
        if (direction.y < 0.0f) {
            const float below = core::clamp01(-direction.y * 4.0f);
            sky = core::mix(sky, a.skyHorizon * 0.55f, below);
        }
        return sky;
    }

    float cloudAlpha = 0.0f;
    Vec3 cloud{0.0f, 0.0f, 0.0f};
    if (direction.y > 0.03f) {
        const float t = clouds.height / std::max(direction.y, 0.05f);
        const float wx = scene.camPosition.x + direction.x * t;
        const float wz = scene.camPosition.z + direction.z * t;
        const float u = wx * clouds.scale + scene.time * clouds.speed;
        const float v = wz * clouds.scale + scene.time * clouds.speed * 0.6f;
        const float n = cloudNoise(u, v, s.seed + 211u);
        const float threshold = 1.0f - clouds.coverage;
        const float density = core::smoothstep(threshold, threshold + 0.22f, n);
        const float fade = core::smoothstep(0.03f, 0.14f, direction.y);
        cloudAlpha = core::clamp01(density * clouds.opacity * fade);
        const float thickness = core::smoothstep(threshold, threshold + 0.45f, n);
        Vec3 cloudShadow = a.skyHorizon * 0.50f + Vec3{0.035f, 0.045f, 0.065f};
        Vec3 cloudLit =
            s.sun.color * (0.55f * s.sun.intensity) + Vec3{0.35f, 0.37f, 0.42f} * (a.ambient + 0.35f);
        cloudShadow = cloudShadow * (1.0f - 0.5f * clouds.darkness);
        cloudLit = cloudLit * (1.0f - 0.65f * clouds.darkness);
        cloud = core::mix(cloudLit, cloudShadow, thickness * 0.8f) + sun * (std::pow(sd, 8.0f) * 0.22f);
    }
    const float glow = std::pow(sd, 16.0f) * 0.14f + std::pow(sd, 180.0f) * 0.38f;
    sky = sky + sun * (glow * (1.0f - 0.7f * cloudAlpha));
    sky = core::mix(sky, cloud, cloudAlpha);
    const float disk = core::smoothstep(0.99955f, 0.99985f, sd);
    sky = sky + sun * (disk * 2.0f * (1.0f - 0.9f * cloudAlpha));
    if (direction.y < 0.0f) {
        const float below = core::clamp01(-direction.y * 4.0f);
        sky = core::mix(sky, a.skyHorizon * 0.55f, below);
    }
    return sky;
}

// v9 geometry SDFs (mirrored under SEEDLAB_GEOMETRY in shaders/landscape.slang).
const Vec3 TETRA_NORMALS[4] = {{-0.577350269f, -0.577350269f, -0.577350269f},
                               {-0.577350269f, 0.577350269f, 0.577350269f},
                               {0.577350269f, -0.577350269f, 0.577350269f},
                               {0.577350269f, 0.577350269f, -0.577350269f}};
const Vec3 DODECA_NORMALS[12] = {
    {0.0f, -0.525731112f, -0.850650808f}, {-0.525731112f, -0.850650808f, 0.0f},
    {-0.850650808f, 0.0f, -0.525731112f}, {0.0f, -0.525731112f, 0.850650808f},
    {-0.525731112f, 0.850650808f, 0.0f},  {0.850650808f, 0.0f, -0.525731112f},
    {0.0f, 0.525731112f, -0.850650808f},  {0.525731112f, -0.850650808f, 0.0f},
    {-0.850650808f, 0.0f, 0.525731112f},  {0.0f, 0.525731112f, 0.850650808f},
    {0.525731112f, 0.850650808f, 0.0f},   {0.850650808f, 0.0f, 0.525731112f}};
const Vec3 ICOSA_NORMALS[20] = {
    {-0.577350269f, -0.577350269f, -0.577350269f}, {0.0f, -0.934172359f, -0.356822090f},
    {-0.356822090f, 0.0f, -0.934172359f},          {0.356822090f, 0.0f, -0.934172359f},
    {0.577350269f, -0.577350269f, -0.577350269f},  {-0.934172359f, -0.356822090f, 0.0f},
    {0.0f, -0.934172359f, 0.356822090f},           {-0.577350269f, -0.577350269f, 0.577350269f},
    {-0.577350269f, 0.577350269f, -0.577350269f},  {-0.934172359f, 0.356822090f, 0.0f},
    {0.577350269f, -0.577350269f, 0.577350269f},   {-0.356822090f, 0.0f, 0.934172359f},
    {0.356822090f, 0.0f, 0.934172359f},            {0.0f, 0.934172359f, -0.356822090f},
    {-0.577350269f, 0.577350269f, 0.577350269f},   {0.0f, 0.934172359f, 0.356822090f},
    {0.577350269f, 0.577350269f, -0.577350269f},   {0.934172359f, -0.356822090f, 0.0f},
    {0.934172359f, 0.356822090f, 0.0f},            {0.577350269f, 0.577350269f, 0.577350269f}};

float sdSphere(Vec3 p, float r) { return core::length(p) - r; }

float sdEllipsoid(Vec3 p, Vec3 r) {
    const float k0 = core::length(Vec3{p.x / r.x, p.y / r.y, p.z / r.z});
    const float k1 = core::length(Vec3{p.x / (r.x * r.x), p.y / (r.y * r.y), p.z / (r.z * r.z)});
    return k0 * (k0 - 1.0f) / std::max(k1, 1e-6f);
}

float sdBox(Vec3 p, Vec3 size) {
    const Vec3 q{std::fabs(p.x) - size.x * 0.5f, std::fabs(p.y) - size.y * 0.5f,
                 std::fabs(p.z) - size.z * 0.5f};
    const float ox = std::max(q.x, 0.0f);
    const float oy = std::max(q.y, 0.0f);
    const float oz = std::max(q.z, 0.0f);
    return std::sqrt(ox * ox + oy * oy + oz * oz) +
           std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
}

float sdTorus(Vec3 p, float majorRadius, float minorRadius) {
    const float q = std::sqrt(p.x * p.x + p.z * p.z) - majorRadius;
    return std::sqrt(q * q + p.y * p.y) - minorRadius;
}

float sdCapsule(Vec3 p, float radius, float height) {
    const float halfSegment = std::max(0.0f, height * 0.5f - radius);
    const float y = p.y - std::clamp(p.y, -halfSegment, halfSegment);
    return std::sqrt(p.x * p.x + p.z * p.z + y * y) - radius;
}

float sdRegularPolygon2D(float px, float pz, float sides, float radius) {
    const float len = std::sqrt(px * px + pz * pz);
    const float an = core::PI / sides;
    const float apothem = radius * std::cos(an);
    if (len < 1e-6f)
        return -apothem;
    const float seg = WORLD_TWO_PI / sides;
    const float a = std::atan2(pz, px);
    const float wrapped = a - seg * std::floor(a / seg + 0.5f);
    const float qx = len * std::cos(wrapped);
    const float qy = len * std::sin(wrapped);
    const float halfEdge = radius * std::sin(an);
    const float dx = qx - apothem;
    const float dy = std::fabs(qy) - halfEdge;
    const float ox = std::max(dx, 0.0f);
    const float oy = std::max(dy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(dx, dy), 0.0f);
}

float sdPrism(Vec3 p, std::uint32_t sides, float height, float rBottom, float rTop) {
    const float halfH = height * 0.5f;
    const float t = std::clamp((p.y + halfH) / height, 0.0f, 1.0f);
    const float rAt = rBottom + (rTop - rBottom) * t;
    const float d2 = sdRegularPolygon2D(p.x, p.z, static_cast<float>(sides), rAt);
    const float slope = (rTop - rBottom) / height;
    const float cosSlope = 1.0f / std::sqrt(1.0f + slope * slope);
    return std::max(d2 * cosSlope, std::fabs(p.y) - halfH);
}

float sdHyperboloid(Vec3 p, float radius, float topRadius, float height) {
    const float halfH = height * 0.5f;
    const float k = (topRadius * topRadius - radius * radius) / (halfH * halfH);
    const float y = std::clamp(p.y, -halfH, halfH);
    const float rAt = std::sqrt(std::max(0.0f, radius * radius + k * y * y));
    const float radial = std::sqrt(p.x * p.x + p.z * p.z) - rAt;
    const float slope = (k * y) / std::max(rAt, 1e-4f);
    const float dSide = radial / std::sqrt(1.0f + slope * slope);
    return std::max(dSide * 0.7f, std::fabs(p.y) - halfH);
}

float sdHalfspaces(Vec3 p, const Vec3* normals, int count, float dist) {
    float d = -1e30f;
    for (int i = 0; i < count; ++i)
        d = std::max(d, core::dot(p, normals[i]) - dist);
    return d;
}

float geometryShapeSdf(const seed::GeomShape& shape, Vec3 local) {
    using seed::GeomKind;
    switch (shape.kind) {
        case GeomKind::Sphere:
            return sdSphere(local, shape.radius);
        case GeomKind::Ellipsoid:
            return sdEllipsoid(local, shape.radii);
        case GeomKind::Box:
            return sdBox(local, shape.size);
        case GeomKind::Prism:
            return sdPrism(local, shape.sides, shape.height, shape.radius, shape.topRadius);
        case GeomKind::Pyramid:
            return sdPrism(local, shape.sides, shape.height, shape.radius, 0.0f);
        case GeomKind::Polygon:
            return sdPrism(local, shape.sides, shape.thickness, shape.radius, shape.radius);
        case GeomKind::Torus:
            return sdTorus(local, shape.majorRadius, shape.minorRadius);
        case GeomKind::Capsule:
            return sdCapsule(local, shape.radius, shape.height);
        case GeomKind::Hyperboloid:
            return sdHyperboloid(local, shape.radius, shape.topRadius, shape.height);
        case GeomKind::Tetrahedron: {
            const Vec3 q = local / shape.radius;
            return sdHalfspaces(q, TETRA_NORMALS, 4, 1.0f / 3.0f) * shape.radius;
        }
        case GeomKind::Octahedron: {
            const Vec3 q = local / shape.radius;
            return (std::fabs(q.x) + std::fabs(q.y) + std::fabs(q.z) - 1.0f) * (shape.radius / std::sqrt(3.0f));
        }
        case GeomKind::Dodecahedron: {
            const Vec3 q = local / shape.radius;
            return sdHalfspaces(q, DODECA_NORMALS, 12, 0.982246946f) * shape.radius;
        }
        case GeomKind::Icosahedron: {
            const Vec3 q = local / shape.radius;
            return sdHalfspaces(q, ICOSA_NORMALS, 20, 0.794654472f) * shape.radius;
        }
    }
    return sdSphere(local, shape.radius);
}

Vec3 rotateAxisX(Vec3 v, float a) {
    const float c = std::cos(a), sn = std::sin(a);
    return {v.x, c * v.y - sn * v.z, sn * v.y + c * v.z};
}
Vec3 rotateAxisY(Vec3 v, float a) {
    const float c = std::cos(a), sn = std::sin(a);
    return {c * v.x + sn * v.z, v.y, -sn * v.x + c * v.z};
}
Vec3 rotateAxisZ(Vec3 v, float a) {
    const float c = std::cos(a), sn = std::sin(a);
    return {c * v.x - sn * v.y, sn * v.x + c * v.y, v.z};
}
constexpr float GEOM_DEG2RAD = 0.017453292519943295f;

Vec3 geometryShapeCenter(const seed::GeomShape& shape, float time) {
    if (shape.orbitRadius > 0.0f) {
        const float angle = (shape.orbitPhase + shape.orbitSpeed * time) * GEOM_DEG2RAD;
        return {shape.orbitCenter.x + std::cos(angle) * shape.orbitRadius, shape.orbitCenter.y,
                shape.orbitCenter.z + std::sin(angle) * shape.orbitRadius};
    }
    return shape.center;
}

Vec3 geometryInverseRotate(Vec3 v, Vec3 deg) {
    v = rotateAxisZ(v, -deg.z * GEOM_DEG2RAD);
    v = rotateAxisY(v, -deg.y * GEOM_DEG2RAD);
    v = rotateAxisX(v, -deg.x * GEOM_DEG2RAD);
    return v;
}

float geometrySdf(const seed::Seed& s, Vec3 p, float time) {
    float acc = 0.0f;
    bool first = true;
    for (const seed::GeomShape& shape : s.world.geometry) {
        Vec3 local = p - shape.center;
        if (s.version >= 12) {
            local = geometryInverseRotate(p - geometryShapeCenter(shape, time),
                                          shape.rotation + shape.spin * time);
        }
        const float d = geometryShapeSdf(shape, local);
        if (shape.combine == seed::GeomCombine::Union) {
            acc = first ? d : std::min(acc, d);
        } else if (shape.combine == seed::GeomCombine::Subtract) {
            acc = std::max(acc, -d);
        } else {
            acc = std::max(acc, d);
        }
        first = false;
    }
    return acc;
}

bool intersectGeometry(const seed::Seed& s, float time, Vec3 ro, Vec3 rd, float& tHit, Vec3& normal) {
    if (s.version < 9 || s.world.geometry.empty())
        return false;
    Vec3 boundsCenter;
    float boundsRadius = 0.0f;
    geometryBounds(s, boundsCenter, boundsRadius);
    const Vec3 oc = ro - boundsCenter;
    const float b = core::dot(oc, rd);
    const float c = core::dot(oc, oc) - boundsRadius * boundsRadius;
    const float disc = b * b - c;
    if (disc < 0.0f)
        return false;
    const float sq = std::sqrt(disc);
    float t = std::max(-b - sq, 0.0f);
    const float tEnd = -b + sq;
    if (tEnd < t)
        return false;
    bool hit = false;
    constexpr int MAX_STEPS = 80;
    for (int i = 0; i < MAX_STEPS; ++i) {
        const Vec3 p = ro + rd * t;
        const float d = geometrySdf(s, p, time);
        if (d < 0.002f) {
            hit = true;
            break;
        }
        t += std::max(d * 0.75f, 0.004f);
        if (t > tEnd)
            break;
    }
    if (!hit)
        return false;
    const Vec3 p = ro + rd * t;
    const float e = 0.01f;
    const Vec3 grad{geometrySdf(s, p + Vec3{e, 0.0f, 0.0f}, time) - geometrySdf(s, p - Vec3{e, 0.0f, 0.0f}, time),
                    geometrySdf(s, p + Vec3{0.0f, e, 0.0f}, time) - geometrySdf(s, p - Vec3{0.0f, e, 0.0f}, time),
                    geometrySdf(s, p + Vec3{0.0f, 0.0f, e}, time) - geometrySdf(s, p - Vec3{0.0f, 0.0f, e}, time)};
    normal = core::normalize(grad);
    tHit = t;
    return true;
}

Vec3 shadeGeometry(const seed::Seed& s, const CompiledScene& cs, Vec3 p, Vec3 rd, Vec3 n) {
    const Vec3 albedo{0.82f, 0.79f, 0.73f};
    const float ndl = std::max(core::dot(n, cs.sunDirection), 0.0f);
    const float visibility = ndl > 0.0f ? shadowVisibility(s, cs, p, cs.sunDirection) : 0.0f;
    const Vec3 ambient = core::mix(s.atmosphere.skyHorizon, s.atmosphere.skyZenith, 0.5f) * s.atmosphere.ambient;
    const Vec3 direct = s.sun.color * (s.sun.intensity * ndl * visibility);
    Vec3 color = albedo * (ambient + direct);
    const float rim = std::pow(1.0f - std::max(core::dot(n, -rd), 0.0f), 3.0f);
    color = color + albedo * (rim * 0.28f);
    return color;
}

bool caveContains(const seed::Seed& s, Vec3 p) {
    if (s.version < 10)
        return false;
    for (const seed::WorldOp& op : s.world.operations) {
        if (op.kind != seed::WorldOpKind::TerrainCave)
            continue;
        const float dx = (p.x - op.centerX) / op.radiusX;
        const float dy = (p.y - op.centerY) / op.radiusY;
        const float dz = (p.z - op.centerZ) / op.radiusZ;
        if (dx * dx + dy * dy + dz * dz < 1.0f)
            return true;
    }
    return false;
}

bool caveExitAt(const seed::Seed& s, Vec3 ro, Vec3 rd, float tInside, float& tExit, Vec3& caveNormal) {
    float bestT = 0.0f;
    int bestIndex = -1;
    for (std::size_t i = 0; i < s.world.operations.size(); ++i) {
        const seed::WorldOp& op = s.world.operations[i];
        if (op.kind != seed::WorldOpKind::TerrainCave)
            continue;
        const Vec3 pIn = ro + rd * tInside;
        const float qx = (pIn.x - op.centerX) / op.radiusX;
        const float qy = (pIn.y - op.centerY) / op.radiusY;
        const float qz = (pIn.z - op.centerZ) / op.radiusZ;
        if (qx * qx + qy * qy + qz * qz >= 1.0f)
            continue;
        const Vec3 o{(ro.x - op.centerX) / op.radiusX, (ro.y - op.centerY) / op.radiusY,
                     (ro.z - op.centerZ) / op.radiusZ};
        const Vec3 d{rd.x / op.radiusX, rd.y / op.radiusY, rd.z / op.radiusZ};
        const float A = core::dot(d, d);
        const float B = 2.0f * core::dot(o, d);
        const float C = core::dot(o, o) - 1.0f;
        const float disc = B * B - 4.0f * A * C;
        if (disc < 0.0f)
            continue;
        const float tOut = (-B + std::sqrt(disc)) / (2.0f * A);
        if (tOut > bestT) {
            bestT = tOut;
            bestIndex = static_cast<int>(i);
        }
    }
    if (bestIndex < 0)
        return false;
    const seed::WorldOp& op = s.world.operations[static_cast<std::size_t>(bestIndex)];
    const Vec3 pOut = ro + rd * bestT;
    const Vec3 outward{(pOut.x - op.centerX) / (op.radiusX * op.radiusX),
                        (pOut.y - op.centerY) / (op.radiusY * op.radiusY),
                        (pOut.z - op.centerZ) / (op.radiusZ * op.radiusZ)};
    caveNormal = -core::normalize(outward);
    tExit = bestT;
    return true;
}

void resolveCaveHit(const seed::Seed& s, const CompiledScene& cs, Vec3 ro, Vec3 rd, int maxSteps, bool& hit,
                    float& tHit, bool& caveWall, Vec3& caveNormal) {
    caveWall = false;
    caveNormal = {0.0f, 1.0f, 0.0f};
    if (s.version < 10 || s.world.operations.empty())
        return;
    for (int guard = 0; guard < 4; ++guard) {
        if (!hit || !caveContains(s, ro + rd * tHit))
            break;
        float tOut = 0.0f;
        Vec3 nOut{0.0f, 1.0f, 0.0f};
        if (!caveExitAt(s, ro, rd, tHit, tOut, nOut))
            break;
        const Vec3 q = ro + rd * tOut;
        if (q.y <= sceneTerrainHeight(s, cs, q.x, q.z)) {
            tHit = tOut;
            caveWall = true;
            caveNormal = nOut;
            break;
        }
        const float offset = 0.02f;
        const Vec3 resumed = q + rd * offset;
        float t2 = 0.0f;
        if (intersectTerrain(s, cs, resumed, rd, maxSteps, t2)) {
            hit = true;
            tHit = tOut + offset + t2;
        } else {
            hit = false;
            break;
        }
    }
}

Vec3 shadeCaveWall(const seed::Seed& s, const CompiledScene& cs, Vec3 p, Vec3 rd, Vec3 n) {
    const float rock = valueNoise(p.x * 0.22f + p.y * 0.13f, p.z * 0.22f - p.y * 0.11f, s.seed + 601u);
    const Vec3 albedo = core::mix(Vec3{0.15f, 0.13f, 0.12f}, Vec3{0.32f, 0.27f, 0.23f}, rock);
    const Vec3 ambient = core::mix(s.atmosphere.skyHorizon, s.atmosphere.skyZenith, 0.5f) * s.atmosphere.ambient;
    const float ndl = std::max(core::dot(n, cs.sunDirection), 0.0f);
    const Vec3 direct = s.sun.color * (s.sun.intensity * ndl * 0.25f);
    Vec3 color = albedo * (ambient * 0.55f + direct);
    const float rim = std::pow(1.0f - std::max(core::dot(n, -rd), 0.0f), 3.0f);
    color = color + Vec3{0.10f, 0.11f, 0.14f} * (rim * 0.35f);
    return color;
}

Vec3 applyEruptions(const seed::Seed& s, const CompiledScene& cs, Vec3 color, Vec3 ro, Vec3 rd, float sceneDist) {
    if (s.version < 10)
        return color;
    for (const seed::WorldOp& op : s.world.operations) {
        if (op.kind != seed::WorldOpKind::WeatherEruption || op.intensity <= 0.0f)
            continue;
        const float maxRadius = op.radius * 1.25f;
        const float a = rd.x * rd.x + rd.z * rd.z;
        if (a <= 1e-8f)
            continue;
        const float ox = ro.x - op.centerX;
        const float oz = ro.z - op.centerZ;
        const float b = 2.0f * (ox * rd.x + oz * rd.z);
        const float c = ox * ox + oz * oz - maxRadius * maxRadius;
        const float disc = b * b - 4.0f * a * c;
        if (disc < 0.0f)
            continue;
        const float sq = std::sqrt(disc);
        float t0 = (-b - sq) / (2.0f * a);
        float t1 = (-b + sq) / (2.0f * a);
        const float yMin = op.centerY;
        const float yMax = op.centerY + op.height;
        if (std::fabs(rd.y) < 1e-5f) {
            if (ro.y < yMin || ro.y > yMax)
                continue;
        } else {
            const float ty0 = (yMin - ro.y) / rd.y;
            const float ty1 = (yMax - ro.y) / rd.y;
            t0 = std::max(t0, std::min(ty0, ty1));
            t1 = std::min(t1, std::max(ty0, ty1));
        }
        if (t1 <= t0 || t1 <= 0.01f)
            continue;
        const float tEnter = std::max(t0, 0.01f);
        if (tEnter > sceneDist)
            continue;
        const float tEnd = std::min(t1, sceneDist);
        if (tEnd <= tEnter)
            continue;
        const float tMid = 0.5f * (tEnter + tEnd);
        const Vec3 p = ro + rd * tMid;
        const float hFrac = std::clamp((p.y - op.centerY) / std::max(op.height, 0.01f), 0.0f, 1.0f);
        const float spread = op.radius * (0.30f + 0.85f * hFrac);
        const float radial = std::sqrt((p.x - op.centerX) * (p.x - op.centerX) +
                                       (p.z - op.centerZ) * (p.z - op.centerZ)) /
                             std::max(spread, 0.001f);
        const float radialFall = core::clamp01(1.0f - radial * radial);
        const float time = cs.time;
        const float n1 = valueNoise(p.x * 0.18f + time * 0.10f, p.y * 0.22f - time * 0.26f, s.seed + 1301u);
        const float n2 = valueNoise(p.x * 0.37f - time * 0.07f + p.y * 0.11f, p.z * 0.39f + p.y * 0.17f,
                                    s.seed + 1309u);
        const float density = core::smoothstep(0.25f, 0.75f, n1 * 0.55f + n2 * 0.25f + radialFall * 0.55f) *
                              core::smoothstep(0.0f, 0.06f, hFrac);
        const float thickness = core::clamp01((tEnd - tEnter) / (2.0f * op.radius + 0.001f));
        const float alpha = core::clamp01(density * op.intensity * 0.95f * (0.55f + 0.45f * thickness));
        if (alpha <= 0.0f)
            continue;
        const float hotMask = (1.0f - core::smoothstep(0.0f, 0.26f, hFrac)) *
                              (0.45f + 0.55f * core::smoothstep(0.25f, 0.75f, n1));
        const float sparkN = valueNoise(p.x * 1.6f + time * 0.9f + p.y * 0.7f,
                                        p.z * 1.4f - time * 1.5f - p.y * 0.5f, s.seed + 1319u);
        const float spark = core::smoothstep(0.78f, 0.93f, sparkN) *
                            (1.0f - core::smoothstep(0.08f, 0.62f, hFrac)) *
                            core::smoothstep(0.15f, 0.65f, radialFall);
        const Vec3 dark{0.09f, 0.085f, 0.09f};
        const Vec3 hot{1.0f, 0.33f, 0.05f};
        Vec3 smoke = core::mix(dark, hot, core::clamp01(hotMask * 0.75f + spark));
        smoke = applyFog(s, cs, smoke, rd, tMid, p.y);
        color = core::mix(color, smoke, alpha);
        color = color + hot * (hotMask * alpha * 0.30f + spark * alpha * 1.4f);
    }
    return color;
}

Vec3 shadeLinear(const seed::Seed& s, const CompiledScene& scene, float pixelX, float pixelY, std::uint32_t width,
                 std::uint32_t height) {
    const float u = pixelX / static_cast<float>(width);
    const float v = pixelY / static_cast<float>(height);
    const float ndcX = u * 2.0f - 1.0f;
    const float ndcY = 1.0f - v * 2.0f;
    const Vec3 ro = scene.camPosition;
    const Vec3 rd = core::normalize(scene.camForward +
                                    scene.camRight * (ndcX * scene.tanHalfFov * scene.aspect) +
                                    scene.camUp * (ndcY * scene.tanHalfFov));

    float tHit = 0.0f;
    bool hit = intersectTerrain(s, scene, ro, rd, static_cast<int>(s.execution.maxSteps), tHit);
    bool caveWall = false;
    Vec3 caveNormal{0.0f, 1.0f, 0.0f};
    if (s.version >= 10)
        resolveCaveHit(s, scene, ro, rd, static_cast<int>(s.execution.maxSteps), hit, tHit, caveWall, caveNormal);
    float tWater = 1e30f;
    bool waterHit = false;
    if (s.water.enabled && rd.y < -1e-6f) {
        const bool displaced = s.water.model == "spectral" || s.water.model == "shallow";
        float tw = (s.water.level - ro.y) / rd.y;
        if (displaced) {
            // Fixed-point intersection with the displaced surface, damped for grazing rays.
            for (int iteration = 0; iteration < 5; ++iteration) {
                const Vec3 q = ro + rd * tw;
                const float h = s.water.model == "shallow" ? shallowSurfaceHeight(s, scene, q.x, q.z)
                                                            : waterSurface(s, scene, q.x, q.z).height;
                const float next = (h - ro.y) / rd.y;
                tw = 0.5f * tw + 0.5f * next;
                if (!(tw > 0.01f) || tw > MAX_RAY_DISTANCE)
                    break;
            }
        }
        if (tw > 0.0f && tw < MAX_RAY_DISTANCE) {
            tWater = tw;
            waterHit = true;
        }
    }

    ObjectHit objectHit;
    const bool hitObject = intersectObjects(s, scene, ro, rd, objectHit);
    float tGeom = 0.0f;
    Vec3 nGeom{0.0f, 1.0f, 0.0f};
    const bool hitGeom = intersectGeometry(s, scene.time, ro, rd, tGeom, nGeom);

    Vec3 color;
    if (hitGeom && tGeom < tWater && (!hit || tGeom < tHit) && (!hitObject || tGeom < objectHit.t)) {
        const Vec3 p = ro + rd * tGeom;
        color = shadeGeometry(s, scene, p, rd, nGeom);
        color = applyFog(s, scene, color, rd, tGeom, p.y);
    } else if (hitObject && objectHit.t < tWater && (!hit || objectHit.t < tHit)) {
        const Vec3 p = ro + rd * objectHit.t;
        color = shadeObject(s, scene, p, rd, objectHit);
        color = applyFog(s, scene, color, rd, objectHit.t, p.y);
    } else if (waterHit && (!hit || tWater < tHit)) {
        const Vec3 p = ro + rd * tWater;
        if (s.version >= 7 && s.water.optics.enabled)
            color = shadeWaterOptics(s, scene, p, rd);
        else
            color = shadeWater(s, scene, p, rd);
        color = applyFog(s, scene, color, rd, tWater, p.y);
    } else if (hit) {
        const Vec3 p = ro + rd * tHit;
        color = caveWall ? shadeCaveWall(s, scene, p, rd, caveNormal) : shadeTerrain(s, scene, p);
        color = applyFog(s, scene, color, rd, tHit, p.y);
    } else {
        color = skyColor(s, scene, rd);
    }
    if (s.version >= 10) {
        float sceneDist = 1e30f;
        if (hit)
            sceneDist = std::min(sceneDist, tHit);
        if (waterHit)
            sceneDist = std::min(sceneDist, tWater);
        if (hitObject)
            sceneDist = std::min(sceneDist, objectHit.t);
        if (hitGeom)
            sceneDist = std::min(sceneDist, tGeom);
        color = applyEruptions(s, scene, color, ro, rd, sceneDist);
    }
    return color;
}

Vec3 displayColor(const seed::Seed& s, Vec3 linear) { return toneMapColor(linear, s.atmosphere.exposure); }

Vec3 applyPrecipOverlay(const seed::Seed& s, const seed::WorldOp& op, float time, std::uint32_t px,
                        std::uint32_t py, Vec3 color) {
    if (op.intensity <= 0.0f || op.precipKind < 1 || op.precipKind > 3)
        return color;
    const float kind = static_cast<float>(op.precipKind);
    const float cw = kind == 1.0f ? 18.0f : (kind == 2.0f ? 24.0f : 26.0f);
    const float ch = kind == 1.0f ? 64.0f : (kind == 2.0f ? 28.0f : 34.0f);
    const float sx = static_cast<float>(px) - op.slant * static_cast<float>(py);
    const float gx = sx / cw;
    const float gy = static_cast<float>(py) / ch;
    const float fx = std::floor(gx);
    const float fy = std::floor(gy);
    const int cx = static_cast<int>(fx);
    const int cy = static_cast<int>(fy);
    const float hx = core::hash2(cx, cy, s.seed + 701u);
    const float hy = core::hash2(cx, cy, s.seed + 809u);
    const float ha = core::hash2(cx, cy, s.seed + 911u);
    if (ha > op.intensity)
        return color;
    const float lxPx = (gx - fx) * cw;
    const float lyPx = (gy - fy) * ch;
    const float fall = hy + time * op.fallSpeed / ch;
    const float particleY = (fall - std::floor(fall)) * ch;
    const float particleX = (0.15f + 0.7f * hx) * cw;
    const float dx = lxPx - particleX;
    const float dy = lyPx - particleY;
    bool hit = false;
    if (op.precipKind == 1) {
        hit = std::fabs(dx) <= 0.9f && dy <= 0.0f && dy >= -20.0f;
    } else {
        const float r = op.precipKind == 2 ? 1.6f : 1.25f;
        hit = dx * dx + dy * dy <= r * r;
    }
    if (!hit)
        return color;
    const float alpha = op.precipKind == 1 ? 0.55f : (op.precipKind == 2 ? 0.8f : 0.7f);
    const Vec3 tint = op.precipKind == 1 ? Vec3{0.72f, 0.80f, 0.90f} : Vec3{0.93f, 0.95f, 0.98f};
    return core::mix(color, tint, alpha);
}

Vec3 shadeSamplePixel(const seed::Seed& s, const CompiledScene& scene, std::uint32_t px, std::uint32_t py,
                      std::uint32_t width, std::uint32_t height, std::uint32_t samples) {
    const std::uint32_t count = std::max(samples, 1u);
    Vec3 sum{0.0f, 0.0f, 0.0f};
    for (std::uint32_t sample = 0; sample < count; ++sample) {
        float ox = 0.5f, oy = 0.5f;
        sampleOffset(px, py, width, sample, count, ox, oy);
        sum = sum + shadeLinear(s, scene, static_cast<float>(px) + ox, static_cast<float>(py) + oy, width, height);
    }
    Vec3 display = displayColor(s, sum / static_cast<float>(count));
    if (s.version >= 8) {
        if (const seed::WorldOp* op = seed::lastOperation(s, seed::WorldOpKind::WeatherPrecipitation);
            op != nullptr && op->intensity > 0.0f)
            display = applyPrecipOverlay(s, *op, scene.time, px, py, display);
    }
    return display;
}

Vec3 shadePixel(const seed::Seed& s, const CompiledScene& scene, std::uint32_t px, std::uint32_t py,
                std::uint32_t width, std::uint32_t height) {
    return shadeSamplePixel(s, scene, px, py, width, height, 1);
}

} // namespace seedlab::synthesis
