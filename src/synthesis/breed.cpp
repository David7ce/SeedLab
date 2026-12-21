#include "synthesis/breed.hpp"

#include "core/json.hpp"
#include "core/rng.hpp"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <set>
#include <string>
#include <utility>

namespace seedlab::synthesis {

namespace {

using seed::GeomCombine;
using seed::GeomKind;
using seed::GeomShape;
using seed::Seed;
using seed::WorldOp;
using seed::WorldOpKind;

constexpr const char* OP_NAMES[] = {"terrain.valley",     "terrain.volcano",  "hydrology.river",
                                    "material.snow",      "material.glacier", "weather.clouds",
                                    "weather.precipitation", "terrain.cave",  "flora.forest",
                                    "material.lava",      "weather.eruption"};
constexpr const char* SHAPE_NAMES[] = {"sphere",       "ellipsoid",  "box",           "prism",       "pyramid",
                                       "polygon",      "torus",      "capsule",       "hyperboloid", "tetrahedron",
                                       "octahedron",   "dodecahedron", "icosahedron"};
constexpr const char* COMBINE_NAMES[] = {"union", "subtract", "intersect"};

std::uint32_t pick(core::Rng& rng, std::size_t count) {
    return rng.range(0, static_cast<std::uint32_t>(count - 1));
}

// A numeric knob: either scaled by one of four factors or shifted by one of +/-step, +/-2*step.
struct Knob {
    const char* name;
    float* value;
    float step; // 0 = multiplicative
    float low;
    float high;
};

std::vector<Knob> opKnobs(WorldOp& op) {
    switch (op.kind) {
    case WorldOpKind::TerrainValley:
    case WorldOpKind::HydrologyRiver: {
        std::vector<Knob> k{{"center_x", &op.centerX, 12.0f, -5000.0f, 5000.0f},
                            {"width", &op.width, 0.0f, 0.5f, 1000.0f},
                            {"depth", &op.depth, 0.0f, 0.0f, 100.0f},
                            {"meander", &op.meander, 6.0f, 0.0f, 500.0f},
                            {"wavelength", &op.wavelength, 0.0f, 1.0f, 5000.0f}};
        if (op.kind == WorldOpKind::HydrologyRiver)
            k.push_back({"wetness", &op.wetness, 0.15f, 0.0f, 1.0f});
        return k;
    }
    case WorldOpKind::TerrainVolcano:
        return {{"center_x", &op.centerX, 15.0f, -5000.0f, 5000.0f},
                {"center_z", &op.centerZ, 15.0f, -5000.0f, 5000.0f},
                {"height", &op.height, 0.0f, 0.0f, 500.0f},
                {"radius", &op.radius, 0.0f, 0.5f, 2000.0f},
                {"crater_radius", &op.craterRadius, 0.0f, 0.0f, 1000.0f},
                {"crater_depth", &op.craterDepth, 0.0f, 0.0f, 300.0f}};
    case WorldOpKind::MaterialSnow:
    case WorldOpKind::MaterialGlacier:
        return {{"min_height", &op.minHeight, 5.0f, -500.0f, 2000.0f},
                {"max_height", &op.maxHeight, 10.0f, -500.0f, 2000.0f},
                {"slope_max", &op.slopeMax, 0.12f, 0.0f, 1.0f},
                {"blend", &op.blend, 0.12f, 0.0f, 1.0f}};
    case WorldOpKind::WeatherClouds:
        return {{"coverage", &op.coverage, 0.12f, 0.0f, 1.0f},
                {"opacity", &op.opacity, 0.12f, 0.0f, 1.0f},
                {"darkness", &op.darkness, 0.15f, 0.0f, 1.0f},
                {"scale", &op.scale, 0.0f, 0.00005f, 0.2f},
                {"height", &op.cloudHeight, 0.0f, 1.0f, 1000.0f}};
    case WorldOpKind::WeatherPrecipitation:
        return {{"intensity", &op.intensity, 0.15f, 0.0f, 1.0f},
                {"rate", &op.rate, 0.0f, 0.0f, 2.0f},
                {"slant", &op.slant, 0.2f, -2.0f, 2.0f},
                {"speed", &op.fallSpeed, 0.0f, 1.0f, 2000.0f}};
    case WorldOpKind::TerrainCave:
        return {{"center_x", &op.centerX, 8.0f, -5000.0f, 5000.0f},
                {"center_y", &op.centerY, 3.0f, -500.0f, 5000.0f},
                {"center_z", &op.centerZ, 8.0f, -5000.0f, 5000.0f},
                {"radius_x", &op.radiusX, 0.0f, 0.5f, 500.0f},
                {"radius_y", &op.radiusY, 0.0f, 0.5f, 500.0f},
                {"radius_z", &op.radiusZ, 0.0f, 0.5f, 500.0f}};
    case WorldOpKind::FloraForest:
        return {{"center_x", &op.centerX, 15.0f, -5000.0f, 5000.0f},
                {"center_z", &op.centerZ, 15.0f, -5000.0f, 5000.0f},
                {"radius", &op.radius, 0.0f, 1.0f, 2000.0f},
                {"density", &op.density, 0.15f, 0.0f, 1.0f},
                {"min_height", &op.minHeight, 3.0f, -500.0f, 2000.0f},
                {"max_height", &op.maxHeight, 6.0f, -500.0f, 2000.0f},
                {"scale", &op.canopyScale, 0.0f, 0.02f, 5.0f}};
    case WorldOpKind::MaterialLava:
        return {{"center_x", &op.centerX, 10.0f, -5000.0f, 5000.0f},
                {"center_z", &op.centerZ, 10.0f, -5000.0f, 5000.0f},
                {"radius", &op.radius, 0.0f, 1.0f, 1000.0f},
                {"inner_radius", &op.innerRadius, 0.0f, 0.0f, 1000.0f},
                {"intensity", &op.intensity, 0.0f, 0.0f, 5.0f}};
    case WorldOpKind::WeatherEruption:
        return {{"center_x", &op.centerX, 10.0f, -5000.0f, 5000.0f},
                {"center_z", &op.centerZ, 10.0f, -5000.0f, 5000.0f},
                {"base_y", &op.centerY, 6.0f, -500.0f, 2000.0f},
                {"radius", &op.radius, 0.0f, 0.5f, 500.0f},
                {"height", &op.height, 0.0f, 1.0f, 1000.0f},
                {"intensity", &op.intensity, 0.15f, 0.0f, 1.0f}};
    }
    return {};
}

std::vector<Knob> shapeKnobs(GeomShape& s) {
    std::vector<Knob> k{{"center.x", &s.center.x, 6.0f, -5000.0f, 5000.0f},
                        {"center.y", &s.center.y, 3.0f, -5000.0f, 5000.0f},
                        {"center.z", &s.center.z, 6.0f, -5000.0f, 5000.0f},
                        {"rotation.x", &s.rotation.x, 20.0f, -360.0f, 360.0f},
                        {"rotation.y", &s.rotation.y, 30.0f, -360.0f, 360.0f}};
    switch (s.kind) {
    case GeomKind::Ellipsoid:
        k.push_back({"radii.x", &s.radii.x, 0.0f, 0.01f, 1000.0f});
        k.push_back({"radii.y", &s.radii.y, 0.0f, 0.01f, 1000.0f});
        k.push_back({"radii.z", &s.radii.z, 0.0f, 0.01f, 1000.0f});
        break;
    case GeomKind::Box:
        k.push_back({"size.x", &s.size.x, 0.0f, 0.01f, 2000.0f});
        k.push_back({"size.y", &s.size.y, 0.0f, 0.01f, 2000.0f});
        k.push_back({"size.z", &s.size.z, 0.0f, 0.01f, 2000.0f});
        break;
    case GeomKind::Prism:
        k.push_back({"radius", &s.radius, 0.0f, 0.01f, 1000.0f});
        k.push_back({"top_radius", &s.topRadius, 0.0f, 0.0f, 1000.0f});
        k.push_back({"height", &s.height, 0.0f, 0.01f, 2000.0f});
        break;
    case GeomKind::Pyramid:
    case GeomKind::Capsule:
        k.push_back({"radius", &s.radius, 0.0f, 0.01f, 500.0f});
        k.push_back({"height", &s.height, 0.0f, 0.02f, 2000.0f});
        break;
    case GeomKind::Hyperboloid:
        k.push_back({"radius", &s.radius, 0.0f, 0.01f, 1000.0f});
        k.push_back({"top_radius", &s.topRadius, 0.0f, 0.01f, 2000.0f});
        k.push_back({"height", &s.height, 0.0f, 0.02f, 2000.0f});
        break;
    case GeomKind::Polygon:
        k.push_back({"radius", &s.radius, 0.0f, 0.01f, 1000.0f});
        k.push_back({"thickness", &s.thickness, 0.0f, 0.01f, 500.0f});
        break;
    case GeomKind::Torus:
        k.push_back({"major_radius", &s.majorRadius, 0.0f, 0.01f, 1000.0f});
        k.push_back({"minor_radius", &s.minorRadius, 0.0f, 0.005f, 1000.0f});
        break;
    default:
        k.push_back({"radius", &s.radius, 0.0f, 0.01f, 1000.0f});
        break;
    }
    return k;
}

bool nudge(const std::vector<Knob>& knobs, const std::string& path, core::Rng& rng, std::string& change) {
    constexpr float FACTORS[] = {0.6f, 0.8f, 1.25f, 1.6f};
    constexpr float STEPS[] = {-2.0f, -1.0f, 1.0f, 2.0f};
    const Knob& k = knobs[pick(rng, knobs.size())];
    const float old = *k.value;
    const std::uint32_t choice = rng.range(0, 3);
    const float next = std::clamp(k.step == 0.0f ? old * FACTORS[choice] : old + STEPS[choice] * k.step, k.low, k.high);
    if (next == old)
        return false;
    *k.value = next;
    change = path + "." + k.name + ": " + core::formatFloat(old) + " -> " + core::formatFloat(next);
    return true;
}

// Every value of an added or removed item, so the record alone states exactly what changed.
std::string listValues(const std::vector<Knob>& knobs) {
    std::string out;
    for (const Knob& k : knobs)
        out += std::string(" ") + k.name + "=" + core::formatFloat(*k.value);
    return out;
}

std::string opValues(WorldOp op) {
    std::string out = listValues(opKnobs(op));
    if (op.kind == WorldOpKind::WeatherPrecipitation)
        out += " kind=" + std::string(op.precipKind == 3u ? "snow" : op.precipKind == 2u ? "hail" : "rain");
    if (op.kind == WorldOpKind::WeatherClouds)
        out += " speed=" + core::formatFloat(op.speed);
    if (op.kind == WorldOpKind::FloraForest)
        out += " blend=" + core::formatFloat(op.blend);
    return out;
}

std::string shapeValues(GeomShape shape) {
    std::string out = listValues(shapeKnobs(shape)) + " combine=" + COMBINE_NAMES[static_cast<std::size_t>(shape.combine)];
    if (shape.kind == GeomKind::Prism || shape.kind == GeomKind::Pyramid || shape.kind == GeomKind::Polygon)
        out += " sides=" + std::to_string(shape.sides);
    return out;
}

// Position near what the camera looks at, so added features have a chance to be in frame.
core::Vec3 anchor(const Seed& s, core::Rng& rng) {
    const float x = s.camera.target.x + (rng.nextFloat() * 2.0f - 1.0f) * 35.0f;
    const float z = s.camera.target.z + (rng.nextFloat() * 2.0f - 1.0f) * 30.0f + 30.0f;
    return {x, s.water.level + 3.0f + rng.nextFloat() * 14.0f, z};
}

WorldOp newOp(const Seed& s, WorldOpKind kind, core::Rng& rng) {
    const core::Vec3 p = anchor(s, rng);
    WorldOp op;
    op.kind = kind;
    op.centerX = p.x;
    op.centerZ = p.z;
    op.centerY = p.y;
    switch (kind) {
    case WorldOpKind::TerrainValley:
    case WorldOpKind::HydrologyRiver:
        op.width = 10.0f + rng.nextFloat() * 14.0f;
        op.depth = 8.0f + rng.nextFloat() * 12.0f;
        op.meander = 6.0f + rng.nextFloat() * 14.0f;
        op.wavelength = 120.0f + rng.nextFloat() * 100.0f;
        op.wetness = 0.7f;
        break;
    case WorldOpKind::TerrainVolcano:
        op.centerZ = p.z - 50.0f;
        op.height = 30.0f + rng.nextFloat() * 30.0f;
        op.radius = 25.0f + rng.nextFloat() * 20.0f;
        op.craterRadius = op.radius * 0.24f;
        op.craterDepth = op.height * 0.24f;
        break;
    case WorldOpKind::MaterialSnow:
    case WorldOpKind::MaterialGlacier:
        op.minHeight = s.water.level + 6.0f + rng.nextFloat() * 16.0f;
        op.maxHeight = 200.0f;
        op.slopeMax = 0.5f;
        op.blend = 0.85f;
        break;
    case WorldOpKind::WeatherClouds:
        op.coverage = 0.45f + rng.nextFloat() * 0.4f;
        op.darkness = rng.nextFloat() * 0.6f;
        op.scale = 0.007f;
        op.cloudHeight = 75.0f;
        break;
    case WorldOpKind::WeatherPrecipitation:
        op.precipKind = 1u + pick(rng, 3);
        op.intensity = 0.4f + rng.nextFloat() * 0.4f;
        op.rate = 0.004f + rng.nextFloat() * 0.006f;
        op.slant = 0.25f;
        op.fallSpeed = op.precipKind == 3u ? 230.0f : 620.0f;
        break;
    case WorldOpKind::TerrainCave:
        op.radiusX = 9.0f + rng.nextFloat() * 10.0f;
        op.radiusY = 6.0f + rng.nextFloat() * 5.0f;
        op.radiusZ = 9.0f + rng.nextFloat() * 8.0f;
        break;
    case WorldOpKind::FloraForest:
        op.radius = 25.0f + rng.nextFloat() * 30.0f;
        op.density = 0.6f + rng.nextFloat() * 0.3f;
        op.minHeight = s.water.level + 0.5f;
        op.maxHeight = s.water.level + 22.0f;
        op.canopyScale = 0.35f + rng.nextFloat() * 0.1f;
        op.blend = 0.85f;
        break;
    case WorldOpKind::MaterialLava:
        op.radius = 8.0f + rng.nextFloat() * 10.0f;
        op.innerRadius = op.radius * 0.35f;
        op.intensity = 1.3f;
        break;
    case WorldOpKind::WeatherEruption:
        op.centerZ = p.z - 40.0f;
        op.radius = 4.0f + rng.nextFloat() * 4.0f;
        op.height = 30.0f + rng.nextFloat() * 30.0f;
        op.intensity = 0.85f;
        break;
    }
    return op;
}

GeomShape newShape(const Seed& s, core::Rng& rng) {
    GeomShape shape;
    shape.kind = static_cast<GeomKind>(pick(rng, std::size(SHAPE_NAMES)));
    shape.center = anchor(s, rng);
    const float r = 2.5f + rng.nextFloat() * 4.0f;
    shape.radius = r;
    shape.radii = {r, r * 0.6f, r};
    shape.size = {r * 1.5f, r * 1.5f, r * 1.5f};
    shape.height = r * 2.5f;
    shape.topRadius = shape.kind == GeomKind::Hyperboloid ? r * 1.5f : r * 0.6f;
    shape.majorRadius = r;
    shape.minorRadius = r * 0.25f;
    shape.thickness = r * 0.3f;
    shape.rotation = {rng.nextFloat() * 40.0f, rng.nextFloat() * 90.0f, 0.0f};
    return shape;
}

// One change to world.operations or world.geometry. False means the draw did not apply and must be retried.
bool mutateWorld(Seed& s, core::Rng& rng, std::string& change) {
    auto& ops = s.world.operations;
    auto& shapes = s.world.geometry;
    const auto opPath = [&](std::size_t i) {
        return "world.operations[" + std::to_string(i) + "](" + OP_NAMES[static_cast<std::size_t>(ops[i].kind)] + ")";
    };
    const auto shapePath = [&](std::size_t i) {
        return "world.geometry[" + std::to_string(i) + "](" + SHAPE_NAMES[static_cast<std::size_t>(shapes[i].kind)] +
               ")";
    };
    switch (pick(rng, 10)) {
    case 0:
    case 1:
    case 2: { // operation parameter
        if (ops.empty())
            return false;
        const std::size_t i = pick(rng, ops.size());
        return nudge(opKnobs(ops[i]), opPath(i), rng, change);
    }
    case 3:
    case 4: { // add operation
        if (ops.size() >= seed::MAX_WORLD_OPS)
            return false;
        const WorldOpKind kind = static_cast<WorldOpKind>(pick(rng, std::size(OP_NAMES)));
        ops.push_back(newOp(s, kind, rng));
        change = opPath(ops.size() - 1) + " added:" + opValues(ops.back());
        return true;
    }
    case 5: { // remove operation
        if (ops.empty())
            return false;
        const std::size_t i = pick(rng, ops.size());
        change = opPath(i) + " removed:" + opValues(ops[i]);
        ops.erase(ops.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
    }
    case 6: { // shape parameter or combine mode
        if (shapes.empty())
            return false;
        const std::size_t i = pick(rng, shapes.size());
        if (i != 0 && rng.range(0, 3) == 0) {
            const auto old = static_cast<std::uint32_t>(shapes[i].combine);
            // Only union <-> subtract: intersect with a distant shape silently erases all geometry.
            const std::uint32_t next = old == 0u ? 1u : 0u;
            shapes[i].combine = static_cast<GeomCombine>(next);
            change = shapePath(i) + ".combine: " + COMBINE_NAMES[old] + " -> " + COMBINE_NAMES[next];
            return true;
        }
        return nudge(shapeKnobs(shapes[i]), shapePath(i), rng, change);
    }
    case 7:
    case 8: { // add shape
        if (shapes.size() >= seed::MAX_GEOMETRY)
            return false;
        shapes.push_back(newShape(s, rng));
        change = shapePath(shapes.size() - 1) + " added:" + shapeValues(shapes.back());
        return true;
    }
    default: { // remove shape
        if (shapes.empty())
            return false;
        const std::size_t i = pick(rng, shapes.size());
        change = shapePath(i) + " removed:" + shapeValues(shapes[i]);
        shapes.erase(shapes.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
    }
    }
}

// The same strict path a seed file takes; the round trip must also preserve every serialized field.
bool strictlyValid(const Seed& s) {
    if (!seed::validateSeed(s).ok())
        return false;
    const seed::LoadResult loaded = seed::loadSeedString(seed::prettyJson(s));
    return loaded.ok() && seed::canonicalJson(*loaded.seed) == seed::canonicalJson(s);
}

bool applyWorldSteps(Seed& s, std::uint32_t steps, core::Rng& rng, std::vector<std::string>& changes) {
    std::uint32_t done = 0;
    for (std::uint32_t attempt = 0; attempt < steps * 64u && done < steps; ++attempt) {
        Seed next = s;
        std::string change;
        if (!mutateWorld(next, rng, change) || !strictlyValid(next))
            continue;
        s = std::move(next);
        changes.push_back(std::move(change));
        ++done;
    }
    return done == steps;
}

// Identity used to reject duplicates and clones: everything except the name and description.
std::string genome(Seed s) {
    s.id = "g";
    s.description.clear();
    return seed::canonicalJson(s);
}

void addChild(std::vector<Candidate>& out, Seed child, std::vector<std::string> changes) {
    char label[32]{};
    std::snprintf(label, sizeof label, "candidate-%02u", static_cast<unsigned>(out.size()));
    std::string mutation;
    for (const std::string& change : changes)
        mutation += (mutation.empty() ? "" : "; ") + change;
    out.push_back(Candidate{std::move(child), label, std::move(mutation), std::move(changes)});
}

struct OpGroup {
    const char* name;
    std::vector<WorldOpKind> kinds;
};

// Operations that only make sense together stay together (river in its valley, lava/plume on its volcano).
const OpGroup OP_GROUPS[] = {
    {"world.relief", {WorldOpKind::TerrainValley, WorldOpKind::HydrologyRiver}},
    {"world.volcanic", {WorldOpKind::TerrainVolcano, WorldOpKind::MaterialLava, WorldOpKind::WeatherEruption}},
    {"world.cave", {WorldOpKind::TerrainCave}},
    {"world.surface", {WorldOpKind::MaterialSnow, WorldOpKind::MaterialGlacier}},
    {"world.flora", {WorldOpKind::FloraForest}},
    {"world.weather", {WorldOpKind::WeatherClouds, WorldOpKind::WeatherPrecipitation}},
};

std::vector<WorldOp> groupOps(const Seed& s, const OpGroup& group) {
    std::vector<WorldOp> out;
    for (const WorldOp& op : s.world.operations)
        if (std::find(group.kinds.begin(), group.kinds.end(), op.kind) != group.kinds.end())
            out.push_back(op);
    return out;
}

Seed cross(const Seed& a, const Seed& b, core::Rng& rng, std::vector<std::string>& changes) {
    Seed child = a; // resolution and execution always come from parent A
    child.id = "child";
    child.description = "Crossover of " + seed::seedId(a).substr(0, 16) + " x " + seed::seedId(b).substr(0, 16);
    const auto fromB = [&](const char* gene) {
        const bool second = rng.range(0, 1) == 1;
        changes.push_back(std::string(gene) + " <- " + (second ? "B" : "A"));
        return second;
    };

    // landform: the noise seed, terrain shape, the camera framed for it and the sea level.
    if (fromB("landform(seed,terrain,camera,water.level)")) {
        child.seed = b.seed;
        child.terrain = b.terrain;
        child.camera = b.camera;
        child.water.level = b.water.level;
    }
    if (fromB("sky(sun,atmosphere,clouds)")) {
        child.sun = b.sun;
        child.atmosphere = b.atmosphere;
        child.clouds = b.clouds;
    }
    if (fromB("ecosystem"))
        child.ecosystem = b.ecosystem;
    // water travels with the fields and objects that drive it (CFL and object rules depend on all of them).
    if (fromB("water(water,fields,objects,animation)")) {
        const float level = child.water.level;
        child.water = b.water;
        child.water.level = level;
        child.fields = b.fields;
        child.objects = b.objects;
        child.animation = b.animation;
    }

    child.world.operations.clear();
    for (const OpGroup& group : OP_GROUPS) {
        const std::vector<WorldOp> fromA = groupOps(a, group);
        const std::vector<WorldOp> other = groupOps(b, group);
        if (fromA.empty() && other.empty())
            continue;
        const std::vector<WorldOp>& chosen = fromB(group.name) ? other : fromA;
        changes.back() += " (" + std::to_string(chosen.size()) + " ops)";
        child.world.operations.insert(child.world.operations.end(), chosen.begin(), chosen.end());
    }

    const std::vector<GeomShape>& ga = a.world.geometry;
    const std::vector<GeomShape>& gb = b.world.geometry;
    if (!ga.empty() || !gb.empty()) {
        // An intersect in the appended list would cut away the first list, so such pairs are not merged.
        Seed swapped = a;
        swapped.world.geometry = gb;
        const bool shared = seed::canonicalJson(swapped) == seed::canonicalJson(a); // merging would only duplicate
        const bool mergeable = !shared && !ga.empty() && !gb.empty() && ga.size() + gb.size() <= seed::MAX_GEOMETRY &&
                               std::none_of(gb.begin(), gb.end(), [](const GeomShape& g) {
                                   return g.combine == GeomCombine::Intersect;
                               });
        const std::uint32_t choice = pick(rng, mergeable ? 3 : 2);
        child.world.geometry = choice == 1 ? gb : ga;
        if (choice == 2)
            child.world.geometry.insert(child.world.geometry.end(), gb.begin(), gb.end());
        changes.push_back(std::string("world.geometry <- ") + (choice == 0 ? "A" : choice == 1 ? "B" : "A+B") + " (" +
                          std::to_string(child.world.geometry.size()) + " shapes)");
    }
    return child;
}

} // namespace

std::vector<Candidate> generateWorldMutations(const Seed& base, std::uint32_t count, std::uint64_t experimentSeed,
                                              std::uint32_t steps, const AcceptSeed& accept) {
    std::vector<Candidate> out;
    if (steps < 1 || steps > MAX_MUTATION_STEPS)
        return out;
    core::Rng rng(experimentSeed);
    std::set<std::string> seen{genome(base)};
    for (std::uint32_t attempt = 0; attempt < count * 32u + 16u && out.size() < count; ++attempt) {
        Seed child = base;
        std::vector<std::string> changes;
        if (!applyWorldSteps(child, steps, rng, changes) || !seen.insert(genome(child)).second)
            continue;
        if (accept && !accept(child))
            continue;
        addChild(out, std::move(child), std::move(changes));
    }
    return out;
}

std::vector<Candidate> generateCrossoverCandidates(const Seed& a, const Seed& b, std::uint32_t count,
                                                   std::uint64_t experimentSeed, std::uint32_t steps,
                                                   const AcceptSeed& accept) {
    std::vector<Candidate> out;
    if (steps > MAX_MUTATION_STEPS)
        return out;
    core::Rng rng(experimentSeed);
    std::set<std::string> seen;
    const std::string parentA = genome(a);
    const std::string parentB = genome(b);
    for (std::uint32_t attempt = 0; attempt < count * 128u + 64u && out.size() < count; ++attempt) {
        std::vector<std::string> changes;
        Seed child = cross(a, b, rng, changes);
        const std::string inherited = genome(child);
        // Require real recombination, not a clone that only differs by later mutations.
        if (inherited == parentA || inherited == parentB || !strictlyValid(child))
            continue;
        if (!applyWorldSteps(child, steps, rng, changes) || !seen.insert(genome(child)).second)
            continue;
        if (accept && !accept(child))
            continue;
        addChild(out, std::move(child), std::move(changes));
    }
    return out;
}

} // namespace seedlab::synthesis
