#include "runtime/render.hpp"
#include "synthesis/landscape.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>

using namespace seedlab;

namespace {

int failures = 0;

void check(bool condition, const char* what, int line) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
    }
}

#define CHECK(condition) check((condition), #condition, __LINE__)

bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

void testNoise() {
    using namespace seedlab;
    bool inRange = true;
    for (int i = -20; i <= 20; ++i)
        for (int j = -20; j <= 20; ++j) {
            const float value = synthesis::valueNoise(i * 0.37f, j * 0.41f, 1337);
            inRange = inRange && value >= 0.0f && value <= 1.0f;
        }
    CHECK(inRange);
    CHECK(synthesis::valueNoise(1.25f, -2.5f, 1337) == synthesis::valueNoise(1.25f, -2.5f, 1337));
    CHECK(synthesis::valueNoise(1.25f, -2.5f, 1337) != synthesis::valueNoise(1.25f, -2.5f, 1338));
}

void testTerrain() {
    using namespace seedlab;
    seed::TerrainParams terrain;
    const float low = -0.35f * terrain.amplitude;
    const float high = 0.65f * terrain.amplitude;
    bool inRange = true;
    bool varies = false;
    float minValue = 1e9f;
    float maxValue = -1e9f;
    for (int i = 0; i < 40; ++i)
        for (int j = 0; j < 40; ++j) {
            const float x = (i - 20) * 3.1f;
            const float z = (j -20) * 2.7f;
            const float h = synthesis::terrainHeight(terrain, 1337, x, z);
            inRange = inRange && h >= low - 1e-3f && h <= high + 1e-3f;
            minValue = std::min(minValue, h);
            maxValue = std::max(maxValue, h);
        }
    varies = maxValue - minValue > 1.0f;
    CHECK(inRange);
    CHECK(varies);
    CHECK(synthesis::terrainHeight(terrain, 1337, 3.5f, -8.25f) == synthesis::terrainHeight(terrain, 1337, 3.5f, -8.25f));
    CHECK(synthesis::terrainHeight(terrain, 1337, 3.5f, -8.25f) != synthesis::terrainHeight(terrain, 1338, 3.5f, -8.25f));
    const core::Vec3 n = synthesis::terrainNormal(terrain, 1337, 10.0f, 5.0f, 0.2f);
    CHECK(std::fabs(core::length(n) - 1.0f) < 1e-4f);
    CHECK(n.y > 0.0f);
}

void testSceneCompile(const seed::Seed& sample) {
    using namespace seedlab;
    const auto scene = synthesis::compileScene(sample, 1280, 720);
    CHECK(std::fabs(core::length(scene.sunDirection) - 1.0f) < 1e-4f);
    CHECK(near(scene.sunDirection.y, std::sin(core::radians(sample.sun.elevationDegrees)), 1e-3f));
    CHECK(near(core::length(scene.camForward), 1.0f, 1e-4f));
    CHECK(near(core::length(scene.camRight), 1.0f, 1e-4f));
    CHECK(near(core::length(scene.camUp), 1.0f, 1e-4f));
    CHECK(near(core::dot(scene.camForward, scene.camRight), 0.0f, 1e-4f));
    CHECK(near(core::dot(scene.camForward, scene.camUp), 0.0f, 1e-4f));
    CHECK(near(core::dot(scene.camRight, scene.camUp), 0.0f, 1e-4f));
    CHECK(near(scene.tanHalfFov, std::tan(0.5f * core::radians(sample.camera.fovDegrees)), 1e-4f));
    CHECK(near(scene.aspect, 1280.0f / 720.0f, 1e-5f));
    CHECK(scene.minHeight < 0.0f && scene.maxHeight > 0.0f);

    const auto u = synthesis::makeUniforms(sample, scene, 1280, 720, 4);
    CHECK(u.info[0] == sample.seed);
    CHECK(u.info[1] == sample.terrain.octaves);
    CHECK(u.info[2] == 4);
    CHECK(u.info[3] == 0); // alpine palette for legacy v2
    CHECK(u.camFwd[3] == 0.0f);
    CHECK(u.cloudsA[0] == 0.0f); // clouds disabled by default for legacy v2
    CHECK(u.waterA[0] == 0.0f); // flat legacy water model
    CHECK(near(u.misc[0], 1280.0f) && near(u.misc[1], 720.0f));
    CHECK(near(u.misc[2], static_cast<float>(sample.execution.maxSteps)));
    CHECK(near(u.misc[3], static_cast<float>(sample.execution.shadowSteps)));
    CHECK(near(u.camPos[3], scene.tanHalfFov));
    CHECK(near(u.camRight[3], scene.aspect));
    CHECK(near(u.terrainB[3], sample.water.enabled ? 1.0f : 0.0f));
}

void testPixelAndCpu(const seed::Seed& sample) {
    using namespace seedlab;
    const auto scene = synthesis::compileScene(sample, 128, 72);
    bool pixelsValid = true;
    for (int i = 0; i < 200; ++i) {
        const core::Vec3 c = synthesis::shadePixel(sample, scene, static_cast<std::uint32_t>(i % 128),
                                                   static_cast<std::uint32_t>((i * 7) % 72), 128, 72);
        for (float v : {c.x, c.y, c.z})
            pixelsValid = pixelsValid && std::isfinite(v) && v >= 0.0f && v <= 1.0f;
    }
    CHECK(pixelsValid);
    CHECK(synthesis::shadePixel(sample, scene, 64, 30, 128, 72).x ==
          synthesis::shadePixel(sample, scene, 64, 30, 128, 72).x);
    const core::Vec3 top = synthesis::shadePixel(sample, scene, 64, 2, 128, 72);
    const core::Vec3 bottom = synthesis::shadePixel(sample, scene, 64, 69, 128, 72);
    CHECK(top.x != bottom.x || top.y != bottom.y || top.z != bottom.z);

    runtime::RenderOptions options;
    options.width = 64;
    options.height = 36;
    options.threads = 1;
    const runtime::RenderOutcome single = runtime::renderCpu(sample, options);
    CHECK(single.image.width == 64 && single.image.height == 36);
    CHECK(single.image.rgba.size() == 64u * 36u * 4u);
    CHECK(!single.image.empty());
    CHECK(single.report.wallMs >= 0.0);

    bool hasVariation = false;
    const auto& rgba = single.image.rgba;
    for (std::size_t i = 4; i < rgba.size(); i += 4)
        hasVariation = hasVariation || rgba[i] != rgba[0] || rgba[i + 1] != rgba[1] || rgba[i + 2] != rgba[2];
    CHECK(hasVariation);

    const runtime::RenderOutcome again = runtime::renderCpu(sample, options);
    CHECK(again.image.rgba == single.image.rgba);
    options.threads = 4;
    const runtime::RenderOutcome parallel = runtime::renderCpu(sample, options);
    CHECK(parallel.image.rgba == single.image.rgba);

    // Spatial AA: explicit sample count overrides the seed; 1 vs 4 samples are both deterministic and differ.
    runtime::RenderOptions oneSample;
    oneSample.width = 32;
    oneSample.height = 18;
    oneSample.threads = 1;
    oneSample.samples = 1;
    runtime::RenderOptions fourSamples = oneSample;
    fourSamples.samples = 4;
    const runtime::RenderOutcome aa1 = runtime::renderCpu(sample, oneSample);
    const runtime::RenderOutcome aa4 = runtime::renderCpu(sample, fourSamples);
    CHECK(aa1.report.samples == 1 && aa4.report.samples == 4);
    CHECK(aa1.image.rgba != aa4.image.rgba);
    CHECK(runtime::renderCpu(sample, fourSamples).image.rgba == aa4.image.rgba);
    CHECK(runtime::resolveSamples(sample, {}) == sample.execution.samples);
    CHECK(runtime::resolveSamples(sample, fourSamples) == 4);

    // Resolution helper.
    const auto base = runtime::resolveResolution(sample, {});
    CHECK(base.width == sample.resolution.width && base.height == sample.resolution.height);
    runtime::RenderOptions scaled;
    scaled.scale = 0.5f;
    const auto half = runtime::resolveResolution(sample, scaled);
    CHECK(half.width == sample.resolution.width / 2 && half.height == sample.resolution.height / 2);
    CHECK(*runtime::parseBackend("cpu") == runtime::Backend::Cpu);
    CHECK(*runtime::parseBackend("gpu") == runtime::Backend::Gpu);
    CHECK(!runtime::parseBackend("metal").has_value());
    CHECK(std::string(runtime::backendName(runtime::Backend::Gpu)) == "gpu");
}

void testCoastDynamics() {
    using namespace seedlab;
    const std::filesystem::path coastPath = std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "coast.seed.json";
    const seed::LoadResult loaded = seed::loadSeedFile(coastPath);
    CHECK(loaded.ok());
    if (!loaded.ok())
        return;
    const seed::Seed& coast = *loaded.seed;
    const auto scene0 = synthesis::compileScene(coast, 1280, 720, 0.0f);
    const auto sceneT = synthesis::compileScene(coast, 1280, 720, 6.0f);
    CHECK(scene0.ecosystem == 1); // seed 20 + auto resolves to tropical
    CHECK(scene0.time == 0.0f && sceneT.time == 6.0f);
    // Camera orbit moves the eye around the target but keeps the target fixed.
    CHECK(core::length(scene0.camPosition - coast.camera.position) < 1e-4f);
    CHECK(core::length(sceneT.camPosition - coast.camera.position) > 0.1f);
    const auto u = synthesis::makeUniforms(coast, sceneT, 1280, 720, 2);
    CHECK(near(u.camFwd[3], 6.0f));
    CHECK(u.info[3] == 1);
    CHECK(u.cloudsA[0] == 1.0f);
    CHECK(near(u.cloudsA[1], coast.clouds.coverage));
    CHECK(near(u.cloudsB[2], coast.animation.waterSpeed));

    // Clouds alter sky pixels; time changes the scene deterministically.
    const core::Vec3 probe = core::normalize(core::Vec3{0.1f, 0.5f, -1.0f});
    seed::Seed fullClouds = coast;
    fullClouds.clouds.coverage = 1.0f;
    fullClouds.clouds.opacity = 1.0f;
    const auto sceneFull0 = synthesis::compileScene(fullClouds, 1280, 720, 0.0f);
    const auto sceneFullT = synthesis::compileScene(fullClouds, 1280, 720, 6.0f);
    const core::Vec3 cloudSky = synthesis::skyColor(fullClouds, sceneFull0, probe);
    seed::Seed noClouds = fullClouds;
    noClouds.clouds.enabled = false;
    const auto sceneNoClouds = synthesis::compileScene(noClouds, 1280, 720, 0.0f);
    const core::Vec3 clearSky = synthesis::skyColor(noClouds, sceneNoClouds, probe);
    CHECK(cloudSky.x != clearSky.x || cloudSky.y != clearSky.y || cloudSky.z != clearSky.z);
    CHECK(synthesis::skyColor(fullClouds, sceneFull0, probe).x == cloudSky.x);
    const core::Vec3 skyT = synthesis::skyColor(fullClouds, sceneFullT, probe);
    CHECK(skyT.x != cloudSky.x || skyT.y != cloudSky.y || skyT.z != cloudSky.z);

    runtime::RenderOptions options;
    options.width = 32;
    options.height = 18;
    options.threads = 1;
    options.samples = 1;
    options.time = 0.0f;
    const auto a0 = runtime::renderCpu(coast, options);
    const auto a0b = runtime::renderCpu(coast, options);
    CHECK(a0.image.rgba == a0b.image.rgba);
    options.time = 2.0f;
    const auto a2 = runtime::renderCpu(coast, options);
    CHECK(a0.image.rgba != a2.image.rgba);
    CHECK(a0.report.time == 0.0f && a2.report.time == 2.0f);
}

void testSpectralWater() {
    using namespace seedlab;
    const std::filesystem::path swellPath = std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "swell.seed.json";
    const seed::LoadResult loaded = seed::loadSeedFile(swellPath);
    CHECK(loaded.ok());
    if (!loaded.ok())
        return;
    const seed::Seed& swell = *loaded.seed;
    const auto scene = synthesis::compileScene(swell, 1280, 720, 0.0f);
    CHECK(scene.waveTable.count == 12);
    const auto sceneT = synthesis::compileScene(swell, 1280, 720, 2.0f);
    CHECK(sceneT.waveTable.count == 12);

    // Determinism and bounded displacement: sum of component amplitudes <= configured amplitude.
    const auto a = synthesis::waterSurface(swell, scene, 12.5f, -4.25f);
    const auto b = synthesis::waterSurface(swell, scene, 12.5f, -4.25f);
    CHECK(a.height == b.height && a.gradX == b.gradX && a.gradZ == b.gradZ);
    CHECK(a.height >= swell.water.level - swell.water.spectral.amplitude - 1e-4f);
    CHECK(a.height <= swell.water.level + swell.water.spectral.amplitude + 1e-4f);
    bool finite = true;
    for (int i = 0; i < 64; ++i) {
        const auto s = synthesis::waterSurface(swell, scene, static_cast<float>(i) * 3.1f - 40.0f,
                                               static_cast<float>(i) * -2.3f + 15.0f);
        finite = finite && std::isfinite(s.height) && std::isfinite(s.gradX) && std::isfinite(s.gradZ);
        finite = finite && std::fabs(s.height - swell.water.level) <= swell.water.spectral.amplitude + 1e-3f;
    }
    CHECK(finite);
    const auto moved = synthesis::waterSurface(swell, sceneT, 12.5f, -4.25f);
    CHECK(moved.height != a.height); // waves evolve with time

    // Equilibrium invariant: zero amplitude => flat surface at water.level and zero gradient for all t.
    seed::Seed calm = swell;
    calm.water.spectral.amplitude = 0.0f;
    const auto calmScene0 = synthesis::compileScene(calm, 320, 180, 0.0f);
    const auto calmSceneT = synthesis::compileScene(calm, 320, 180, 7.5f);
    bool flat = true;
    for (int i = 0; i < 25; ++i) {
        const auto c0 = synthesis::waterSurface(calm, calmScene0, static_cast<float>(i) * 7.0f, static_cast<float>(i) * -3.0f);
        const auto ct = synthesis::waterSurface(calm, calmSceneT, static_cast<float>(i) * 7.0f, static_cast<float>(i) * -3.0f);
        flat = flat && c0.height == calm.water.level && ct.height == calm.water.level;
        flat = flat && c0.gradX == 0.0f && c0.gradZ == 0.0f && ct.gradX == 0.0f && ct.gradZ == 0.0f;
    }
    CHECK(flat);

    const auto u = synthesis::makeUniforms(swell, scene, 1280, 720, 2);
    CHECK(u.waterA[0] == 1.0f); // spectral model id
    CHECK(u.waterA[1] == 12.0f); // wave count
    CHECK(near(u.waterA[2], swell.water.spectral.amplitude));
    CHECK(near(u.waterB[3], swell.water.spectral.depth));

    // CPU render is deterministic and changes with time.
    runtime::RenderOptions options;
    options.width = 32;
    options.height = 18;
    options.threads = 1;
    options.samples = 1;
    options.time = 0.0f;
    const auto r0 = runtime::renderCpu(swell, options);
    CHECK(r0.image.rgba == runtime::renderCpu(swell, options).image.rgba);
    options.time = 2.0f;
    CHECK(r0.image.rgba != runtime::renderCpu(swell, options).image.rgba);
}

void testShallowWater() {
    using namespace seedlab;
    const std::filesystem::path shallowPath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "shallow.seed.json";
    const seed::LoadResult loaded = seed::loadSeedFile(shallowPath);
    CHECK(loaded.ok());
    if (!loaded.ok())
        return;
    const seed::Seed& shallow = *loaded.seed;
    const auto scene0 = synthesis::compileScene(shallow, 64, 36, 0.0f);
    CHECK(scene0.shallow != nullptr);
    CHECK(scene0.shallow != nullptr && scene0.shallow->grid == 128);
    const auto u = synthesis::makeUniforms(shallow, scene0, 64, 36, 2);
    CHECK(u.waterA[0] == 2.0f); // shallow model id
    CHECK(u.shallowA[0] == 128.0f);
    CHECK(u.shallowA[1] == 320.0f);
    CHECK(u.shallowA[2] == 50.0f);
    CHECK(u.shallowB[2] == 0.0f); // periodic

    // Initial state: deterministic, bounded by initial_amplitude, zero velocity.
    const synthesis::ShallowState initial = synthesis::shallowInitialState(shallow);
    CHECK(initial.grid == 128);
    bool bounded = true;
    bool zeroVelocity = true;
    for (std::size_t i = 0; i < initial.eta.size(); ++i) {
        bounded = bounded && std::fabs(initial.eta[i]) <= shallow.water.shallow.initialAmplitude + 1e-4f;
        zeroVelocity = zeroVelocity && initial.u[i] == 0.0f && initial.v[i] == 0.0f;
    }
    CHECK(bounded);
    CHECK(zeroVelocity);

    // Hydrostatic equilibrium invariant: no perturbation and no velocity => flat forever.
    seed::Seed calm = shallow;
    calm.water.shallow.initialAmplitude = 0.0f;
    synthesis::ShallowState q = synthesis::shallowInitialState(calm);
    synthesis::ShallowState q2 = q;
    for (int step = 0; step < 60; ++step) {
        synthesis::shallowStep(calm.water.shallow, q, q2);
        std::swap(q, q2);
    }
    bool flat = true;
    for (std::size_t i = 0; i < q.eta.size(); ++i)
        flat = flat && q.eta[i] == 0.0f && q.u[i] == 0.0f && q.v[i] == 0.0f;
    CHECK(flat);
    const auto calmState = synthesis::shallowStateAt(calm, 2.0f);
    bool calmFlat = true;
    for (float e : calmState->eta)
        calmFlat = calmFlat && e == 0.0f;
    CHECK(calmFlat);

    // Mass conservation and stability for periodic and closed boundaries.
    auto evolve = [&](const seed::Seed& s) {
        synthesis::ShallowState a = synthesis::shallowInitialState(s);
        synthesis::ShallowState b = a;
        const double mass0 = synthesis::shallowMassSum(a);
        const double scale = static_cast<double>(a.eta.size()) * s.water.shallow.initialAmplitude;
        for (int step = 0; step < 80; ++step) {
            synthesis::shallowStep(s.water.shallow, a, b);
            std::swap(a, b);
        }
        const double mass1 = synthesis::shallowMassSum(a);
        bool finite = true;
        bool inBounds = true;
        for (std::size_t i = 0; i < a.eta.size(); ++i) {
            finite = finite && std::isfinite(a.eta[i]) && std::isfinite(a.u[i]) && std::isfinite(a.v[i]);
            inBounds = inBounds && std::fabs(a.eta[i]) <= s.water.shallow.initialAmplitude * 2.5f;
        }
        CHECK(finite);
        CHECK(inBounds);
        CHECK(std::isfinite(synthesis::shallowEnergy(a, s.water.shallow)));
        CHECK(std::fabs(mass1 - mass0) <= 1e-4 * std::max(1.0, scale));
        return a;
    };
    const auto periodicEnd = evolve(shallow);
    seed::Seed closed = shallow;
    closed.water.shallow.boundary = "closed";
    const auto closedEnd = evolve(closed);
    CHECK(periodicEnd.eta != closedEnd.eta);

    // Closed boundary: outside the finite domain the water is flat at water.level.
    CHECK(synthesis::shallowSampleEta(closed, closedEnd, closed.water.shallow.centerX + 1000.0f, 0.0f) == 0.0f);

    // CPU render is deterministic and evolves with time.
    runtime::RenderOptions options;
    options.width = 32;
    options.height = 18;
    options.threads = 1;
    options.samples = 1;
    options.time = 0.0f;
    const auto r0 = runtime::renderCpu(shallow, options);
    CHECK(r0.image.rgba == runtime::renderCpu(shallow, options).image.rgba);
    options.time = 1.0f;
    const auto r1 = runtime::renderCpu(shallow, options);
    CHECK(r0.image.rgba != r1.image.rgba);
}

void testUnifiedFields() {
    using namespace seedlab;
    const std::filesystem::path path =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "currents.seed.json";
    const seed::LoadResult loaded = seed::loadSeedFile(path);
    CHECK(loaded.ok());
    if (!loaded.ok())
        return;
    const seed::Seed& currents = *loaded.seed;
    CHECK(currents.objects.size() == 3);

    // Legacy v5 seed: simulationStep must equal the water-only solver (no v6 forcing/objects).
    const seed::LoadResult legacyLoaded = seed::loadSeedFile(
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "shallow.seed.json");
    CHECK(legacyLoaded.ok());
    if (legacyLoaded.ok()) {
        const seed::Seed& legacy = *legacyLoaded.seed;
        const synthesis::ShallowState initial = synthesis::shallowInitialState(legacy);
        synthesis::ShallowState sa = initial;
        synthesis::ShallowState sb = initial;
        synthesis::ShallowState ua = initial;
        synthesis::ShallowState ub = initial;
        for (int step = 0; step < 5; ++step) {
            synthesis::shallowStep(legacy.water.shallow, sa, sb);
            std::swap(sa, sb);
            synthesis::simulationStep(legacy, ua, ub, step);
            std::swap(ua, ub);
        }
        CHECK(sa.eta == ua.eta);
        CHECK(sa.u == ua.u);
        CHECK(sa.v == ua.v);
        CHECK(sa.objects.size() == ua.objects.size());
    }

    // Deterministic objects fall under gravity and create a splash exactly on impact.
    seed::Seed drop = currents;
    drop.water.shallow.initialAmplitude = 0.0f;
    drop.fields.wind = {0.0f, 0.0f, 0.0f};
    drop.fields.electric = {0.0f, 0.0f, 0.0f};
    drop.fields.magnetic = {0.0f, 0.0f, 0.0f};
    drop.objects.clear();
    seed::ChargedObjectParams ball;
    ball.position = {drop.water.shallow.centerX, drop.water.level + 8.0f, drop.water.shallow.centerZ};
    ball.velocity = {0.0f, 0.0f, 0.0f};
    ball.radius = 1.0f;
    ball.mass = 1.0f;
    ball.charge = 0.0f;
    drop.objects.push_back(ball);

    synthesis::ShallowState a = synthesis::shallowInitialState(drop);
    synthesis::ShallowState b = a;
    const double mass0 = synthesis::shallowMassSum(a);
    bool sawImpact = false;
    bool splashNextStepCleared = true;
    bool dropped = false;
    float maxSplash = 0.0f;
    for (int step = 0; step < 120; ++step) {
        synthesis::simulationStep(drop, a, b, step);
        std::swap(a, b);
        const auto& o = a.objects[0];
        if (o.position.y < ball.position.y)
            dropped = true;
        maxSplash = std::max(maxSplash, o.splash);
        if (o.active < 0.5f) {
            if (!sawImpact) {
                sawImpact = true;
                CHECK(o.splash > 0.0f);
            } else if (o.splash != 0.0f) {
                splashNextStepCleared = false;
            }
        }
    }
    CHECK(dropped);
    CHECK(sawImpact);
    CHECK(splashNextStepCleared);
    CHECK(maxSplash > 0.0f);
    CHECK(std::fabs(a.objects[0].position.y - (drop.water.level + ball.radius)) < 1e-3f);
    const double mass1 = synthesis::shallowMassSum(a);
    const double scale = static_cast<double>(a.eta.size()) * 0.5;
    CHECK(std::fabs(mass1 - mass0) <= 1e-3 * std::max(1.0, scale));
    bool finite = true;
    for (float e : a.eta)
        finite = finite && std::isfinite(e);
    CHECK(finite);

    // Zero gravity and zero fields leave a motionless object fixed in place.
    seed::Seed freefall = drop;
    freefall.fields.gravity = 0.0f;
    freefall.objects[0].position.y = drop.water.level + 40.0f;
    synthesis::ShallowState p = synthesis::shallowInitialState(freefall);
    synthesis::ShallowState q = p;
    for (int step = 0; step < 10; ++step) {
        synthesis::simulationStep(freefall, p, q, step);
        std::swap(p, q);
    }
    CHECK(p.objects[0].position.x == freefall.objects[0].position.x);
    CHECK(p.objects[0].position.y == freefall.objects[0].position.y);
    CHECK(p.objects[0].position.z == freefall.objects[0].position.z);

    // Electric and magnetic fields deflect charged objects; uncharged objects ignore them.
    seed::Seed em = drop;
    em.objects.clear();
    em.fields.gravity = 0.0f;
    em.fields.objectDrag = 0.0f;
    em.fields.electric = {2.0f, 0.0f, 0.0f};
    em.fields.magnetic = {0.0f, 0.0f, 1.0f};
    seed::ChargedObjectParams charged = ball;
    charged.position = {em.water.shallow.centerX, em.water.level + 40.0f, em.water.shallow.centerZ};
    charged.velocity = {0.0f, -5.0f, 0.0f};
    charged.charge = 2.0f;
    seed::ChargedObjectParams neutral = charged;
    neutral.charge = 0.0f;
    neutral.position.x += 50.0f;
    em.objects.push_back(charged);
    em.objects.push_back(neutral);
    synthesis::ShallowState e0 = synthesis::shallowInitialState(em);
    synthesis::ShallowState e1 = e0;
    for (int step = 0; step < 20; ++step) {
        synthesis::simulationStep(em, e0, e1, step);
        std::swap(e0, e1);
    }
    CHECK(e0.objects[0].position.x != charged.position.x); // Lorentz force (v x B and E)
    CHECK(e0.objects[0].position.z == charged.position.z);
    CHECK(e0.objects[1].position.x == neutral.position.x); // neutral object unaffected
    CHECK(e0.objects[1].position.z == neutral.position.z);
    const float expectedY = neutral.position.y + neutral.velocity.y * 20.0f * em.water.shallow.dt;
    CHECK(std::fabs(e0.objects[1].position.y - expectedY) < 1e-3f);

    // Wind coupling drives waves (different from still water) and conserves total mass.
    seed::Seed wind = currents;
    wind.objects.clear();
    wind.water.shallow.initialAmplitude = 0.0f;
    wind.fields.waterWindCoupling = 0.0f;
    const auto stillState = synthesis::shallowStateAt(wind, 2.0f);
    wind.fields.waterWindCoupling = 0.06f;
    const auto windState = synthesis::shallowStateAt(wind, 2.0f);
    bool differs = false;
    bool windFinite = true;
    for (std::size_t i = 0; i < windState->eta.size(); ++i) {
        windFinite = windFinite && std::isfinite(windState->eta[i]) && std::isfinite(windState->u[i]);
        differs = differs || windState->eta[i] != stillState->eta[i];
    }
    CHECK(differs);
    CHECK(windFinite);
    CHECK(std::fabs(synthesis::shallowMassSum(*windState)) < 1e-3);
    // Flat + still water is an exact equilibrium when no wind/electric coupling is active.
    bool stillFlat = true;
    for (float e : stillState->eta)
        stillFlat = stillFlat && e == 0.0f;
    CHECK(stillFlat);

    // CPU render determinism and evolution with objects/waves.
    runtime::RenderOptions options;
    options.width = 32;
    options.height = 18;
    options.threads = 1;
    options.samples = 1;
    options.time = 3.0f;
    const auto r0 = runtime::renderCpu(currents, options);
    CHECK(r0.image.rgba == runtime::renderCpu(currents, options).image.rgba);
    options.time = 0.0f;
    CHECK(r0.image.rgba != runtime::renderCpu(currents, options).image.rgba);
}

void testWaterOptics() {
    using namespace seedlab;
    const seed::LoadResult opticsLoaded =
        seed::loadSeedFile(std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "optics.seed.json");
    const seed::LoadResult currentsLoaded =
        seed::loadSeedFile(std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "currents.seed.json");
    CHECK(opticsLoaded.ok());
    CHECK(currentsLoaded.ok());
    if (!opticsLoaded.ok() || !currentsLoaded.ok())
        return;
    const seed::Seed& optics = *opticsLoaded.seed;
    const seed::Seed& legacy = *currentsLoaded.seed;
    CHECK(optics.version == 7);
    CHECK(optics.water.optics.enabled);

    // Uniform packing: 320-byte layout with optics tail.
    const auto scene = synthesis::compileScene(optics, 32, 18, 0.0f);
    const auto u = synthesis::makeUniforms(optics, scene, 32, 18, 1);
    CHECK(u.opticsA[0] == 1.0f);
    CHECK(u.opticsA[1] == optics.water.optics.absorption.x);
    CHECK(u.opticsB[0] == optics.water.optics.ior);
    CHECK(u.opticsB[1] == optics.water.optics.fresnel);

    runtime::RenderOptions options;
    options.width = 32;
    options.height = 18;
    options.threads = 1;
    options.samples = 1;
    options.time = 3.0f;

    // Disabling optics in v7 reproduces the legacy v6 path bit-identically.
    seed::Seed disabled = optics;
    disabled.water.optics.enabled = false;
    const auto disabledImage = runtime::renderCpu(disabled, options);
    const auto legacyImage = runtime::renderCpu(legacy, options);
    CHECK(disabledImage.image.rgba == legacyImage.image.rgba);

    // Enabling optics changes the rendered water (seabed transmission and Fresnel).
    const auto opticsImage = runtime::renderCpu(optics, options);
    CHECK(opticsImage.image.rgba != disabledImage.image.rgba);
    CHECK(opticsImage.image.rgba == runtime::renderCpu(optics, options).image.rgba);

    // Parameters actually affect the image.
    seed::Seed variant = optics;
    variant.water.optics.absorption = {0.6f, 0.25f, 0.15f};
    CHECK(runtime::renderCpu(variant, options).image.rgba != opticsImage.image.rgba);
    variant = optics;
    variant.water.optics.ior = 1.0f;
    CHECK(runtime::renderCpu(variant, options).image.rgba != opticsImage.image.rgba);
    variant = optics;
    variant.water.optics.fresnel = 0.25f;
    CHECK(runtime::renderCpu(variant, options).image.rgba != opticsImage.image.rgba);
}

void testWorldOps() {
    using namespace seedlab;
    const seed::LoadResult loaded =
        seed::loadSeedFile(std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "world.seed.json");
    CHECK(loaded.ok());
    if (!loaded.ok())
        return;
    const seed::Seed& world = *loaded.seed;
    CHECK(world.version == 8);
    CHECK(world.world.operations.size() == 7);

    // Uniform world tail: op count, darkness, precipitation kind/intensity/rate/slant/speed.
    const auto scene = synthesis::compileScene(world, 64, 36, 0.0f);
    const auto uniforms = synthesis::makeUniforms(world, scene, 64, 36, 1);
    CHECK(uniforms.worldA[0] == static_cast<float>(world.world.operations.size()));
    CHECK(uniforms.worldA[1] == 0.65f);
    CHECK(uniforms.worldA[2] == 1.0f); // rain
    CHECK(uniforms.worldA[3] == 0.65f);
    CHECK(uniforms.worldB[0] == 0.01f);
    CHECK(uniforms.worldB[1] == 0.35f);
    CHECK(uniforms.worldB[2] == 650.0f);

    // Terrain operations: valley/river carve along the meandering path; volcano raises a cone with a crater.
    const float riverZ = 20.0f;
    const float riverX = 35.0f + 14.0f * std::sin(6.2831853f * riverZ / 180.0f);
    const float baseRiver = synthesis::terrainHeight(world.terrain, world.seed, riverX, riverZ);
    const float carvedRiver = synthesis::terrainHeight(world, riverX, riverZ);
    CHECK(carvedRiver < baseRiver - 5.0f);
    // Two operations carve the same path (valley 15 + river 11), so the drop at the path is large.
    CHECK(baseRiver - carvedRiver > 10.0f);
    const float baseVolcano = synthesis::terrainHeight(world.terrain, world.seed, 112.0f, -35.0f);
    const float raisedVolcano = synthesis::terrainHeight(world, 112.0f, -35.0f);
    CHECK(raisedVolcano > baseVolcano + 30.0f);
    const float baseFar = synthesis::terrainHeight(world.terrain, world.seed, -220.0f, 220.0f);
    const float opsFar = synthesis::terrainHeight(world, -220.0f, 220.0f);
    CHECK(std::fabs(opsFar - baseFar) < 1e-3f);

    // CPU render is deterministic and world operations change the image.
    runtime::RenderOptions options;
    options.width = 64;
    options.height = 36;
    options.threads = 1;
    options.samples = 1;
    options.time = 0.6f;
    const auto withOps = runtime::renderCpu(world, options);
    CHECK(withOps.image.rgba == runtime::renderCpu(world, options).image.rgba);
    seed::Seed bare = world;
    bare.world.operations.clear();
    CHECK(runtime::renderCpu(bare, options).image.rgba != withOps.image.rgba);

    // Weather overlay: rain vs no rain differs; snow/hail also render.
    seed::Seed noRain = world;
    noRain.world.operations.back().intensity = 0.0f;
    CHECK(runtime::renderCpu(noRain, options).image.rgba != withOps.image.rgba);
    seed::Seed hail = world;
    hail.world.operations.back().precipKind = 2;
    CHECK(runtime::renderCpu(hail, options).image.rgba != withOps.image.rgba);
    seed::Seed snow = world;
    snow.world.operations.back().precipKind = 3;
    CHECK(runtime::renderCpu(snow, options).image.rgba != withOps.image.rgba);

    // Materials/clouds operations affect the image independently.
    {
        seed::Seed v = bare;
        seed::WorldOp snowOp = world.world.operations[3];
        snowOp.minHeight = 0.0f;
        snowOp.maxHeight = 500.0f;
        snowOp.slopeMax = 1.0f;
        snowOp.blend = 1.0f;
        v.world.operations.push_back(snowOp);
        CHECK(runtime::renderCpu(v, options).image.rgba != runtime::renderCpu(bare, options).image.rgba);
    }
    {
        seed::Seed v = bare;
        seed::WorldOp cloudsOp = world.world.operations[5];
        // weather.clouds needs the clouds renderer enabled in the shader; bare still has clouds.enabled=true.
        v.world.operations.push_back(cloudsOp);
        CHECK(runtime::renderCpu(v, options).image.rgba != runtime::renderCpu(bare, options).image.rgba);
    }

    // Rain source couples into shallow water: periodic mass increases by rate * time * cells.
    seed::Seed rainy = bare;
    rainy.objects.clear();
    rainy.water.shallow.initialAmplitude = 0.0f;
    seed::WorldOp rain;
    rain.kind = seed::WorldOpKind::WeatherPrecipitation;
    rain.precipKind = 1;
    rain.intensity = 0.0f;
    rain.rate = 0.05f;
    rain.slant = 0.0f;
    rain.fallSpeed = 600.0f;
    rainy.world.operations.push_back(rain);
    const auto dryState = synthesis::shallowInitialState(rainy);
    const auto rainyState = synthesis::shallowStateAt(rainy, 1.0f);
    const double mass0 = synthesis::shallowMassSum(dryState);
    const double mass1 = synthesis::shallowMassSum(*rainyState);
    const auto steps = static_cast<double>(synthesis::shallowTargetSteps(rainy.water.shallow, 1.0f));
    const double expected = rain.rate * rainy.water.shallow.dt * steps *
                            static_cast<double>(dryState.grid) * static_cast<double>(dryState.grid);
    CHECK(mass1 > mass0 + expected * 0.95);
    CHECK(mass1 < mass0 + expected * 1.05);
    bool finite = true;
    for (float e : rainyState->eta)
        finite = finite && std::isfinite(e);
    CHECK(finite);
}

void testGeometry() {
    using namespace seedlab;
    const seed::LoadResult loaded =
        seed::loadSeedFile(std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "geometry.seed.json");
    CHECK(loaded.ok());
    if (!loaded.ok())
        return;
    const seed::Seed& geometry = *loaded.seed;
    CHECK(geometry.version == 9);
    CHECK(geometry.world.geometry.size() == 10);
    const auto scene = synthesis::compileScene(geometry, 64, 36, 0.0f);
    const auto uniforms = synthesis::makeUniforms(geometry, scene, 64, 36, 1);
    CHECK(uniforms.geomA[0] == static_cast<float>(geometry.world.geometry.size()));
    CHECK(uniforms.geomB[0] > 0.0f);

    runtime::RenderOptions options;
    options.width = 64;
    options.height = 36;
    options.threads = 1;
    options.samples = 1;
    options.time = 0.0f;
    const auto full = runtime::renderCpu(geometry, options);
    CHECK(full.image.rgba == runtime::renderCpu(geometry, options).image.rgba);
    seed::Seed bareSeed = geometry;
    bareSeed.world.geometry.clear();
    CHECK(runtime::renderCpu(bareSeed, options).image.rgba != full.image.rgba);

    // Each primitive kind renders visibly different from the bare scene and is deterministic.
    seed::Seed base = bareSeed;
    base.world.operations.clear();
    base.objects.clear();
    base.clouds.enabled = false;
    base.water.optics.enabled = false;
    base.water.shallow.initialAmplitude = 0.0f;
    const auto bare = runtime::renderCpu(base, options);

    auto makeShape = [](seed::GeomKind kind) {
        seed::GeomShape shape;
        shape.kind = kind;
        shape.combine = seed::GeomCombine::Union;
        shape.center = {60.0f, 23.0f, 65.0f};
        shape.radius = 10.0f;
        shape.radii = {10.0f, 6.0f, 8.0f};
        shape.size = {18.0f, 18.0f, 18.0f};
        shape.sides = 6;
        shape.height = 14.0f;
        shape.topRadius = 10.0f;
        shape.majorRadius = 7.0f;
        shape.minorRadius = 2.5f;
        shape.thickness = 5.0f;
        return shape;
    };
    const seed::GeomKind kinds[] = {
        seed::GeomKind::Sphere,      seed::GeomKind::Ellipsoid, seed::GeomKind::Box,
        seed::GeomKind::Prism,       seed::GeomKind::Pyramid,   seed::GeomKind::Polygon,
        seed::GeomKind::Torus,       seed::GeomKind::Capsule,   seed::GeomKind::Hyperboloid,
        seed::GeomKind::Tetrahedron, seed::GeomKind::Octahedron, seed::GeomKind::Dodecahedron,
        seed::GeomKind::Icosahedron};
    for (seed::GeomKind kind : kinds) {
        seed::Seed variant = base;
        seed::GeomShape shape = makeShape(kind);
        if (kind == seed::GeomKind::Pyramid)
            shape.topRadius = 0.0f;
        if (kind == seed::GeomKind::Capsule)
            shape.height = 16.0f;
        if (kind == seed::GeomKind::Hyperboloid) {
            shape.radius = 4.0f;
            shape.topRadius = 8.0f;
        }
        variant.world.geometry.push_back(shape);
        const auto img = runtime::renderCpu(variant, options);
        CHECK(img.image.rgba != bare.image.rgba);
        CHECK(img.image.rgba == runtime::renderCpu(variant, options).image.rgba);
    }

    // CSG: subtracting a sphere from the box changes the rendered result vs the box alone.
    seed::Seed boxOnly = base;
    seed::GeomShape box = makeShape(seed::GeomKind::Box);
    boxOnly.world.geometry.push_back(box);
    const auto boxImage = runtime::renderCpu(boxOnly, options);
    seed::Seed csg = boxOnly;
    seed::GeomShape cut = makeShape(seed::GeomKind::Sphere);
    cut.combine = seed::GeomCombine::Subtract;
    cut.center = {67.0f, 27.0f, 72.0f};
    cut.radius = 9.0f;
    csg.world.geometry.push_back(cut);
    CHECK(runtime::renderCpu(csg, options).image.rgba != boxImage.image.rgba);
}

void testNextSlice3() {
    using namespace seedlab;
    const seed::LoadResult loaded =
        seed::loadSeedFile(std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "volcano.seed.json");
    CHECK(loaded.ok());
    if (!loaded.ok())
        return;
    const seed::Seed& volcano = *loaded.seed;
    CHECK(volcano.version == 10);
    CHECK(volcano.world.operations.size() == 10);
    const auto scene = synthesis::compileScene(volcano, 64, 36, 0.0f);
    const auto uniforms = synthesis::makeUniforms(volcano, scene, 64, 36, 1);
    CHECK(uniforms.worldA[0] == static_cast<float>(volcano.world.operations.size()));

    // Base: v10 seed with only v8 ops (no cave/forest/lava/eruption), no objects/optics/clouds.
    seed::Seed base = volcano;
    base.world.operations.erase(
        std::remove_if(base.world.operations.begin(), base.world.operations.end(),
                       [](const seed::WorldOp& op) { return static_cast<std::uint32_t>(op.kind) >= 7u; }),
        base.world.operations.end());
    base.world.geometry.clear();
    base.objects.clear();
    base.water.optics.enabled = false;
    base.water.shallow.initialAmplitude = 0.0f;
    base.clouds.enabled = false;

    runtime::RenderOptions options;
    options.width = 96;
    options.height = 54;
    options.threads = 1;
    options.samples = 1;
    options.time = 0.0f;
    const auto bare = runtime::renderCpu(base, options);

    // Full seed render is deterministic and differs from base.
    const auto full = runtime::renderCpu(volcano, options);
    CHECK(full.image.rgba == runtime::renderCpu(volcano, options).image.rgba);
    CHECK(full.image.rgba != bare.image.rgba);

    // Cave: ellipsoid cavity centered on the volcano surface removes terrain and shows cave wall.
    {
        seed::Seed v = base;
        seed::WorldOp op;
        op.kind = seed::WorldOpKind::TerrainCave;
        op.centerX = 112.0f;
        op.centerZ = -35.0f;
        op.centerY = synthesis::terrainHeight(base, 112.0f, -35.0f) - 6.0f;
        op.radiusX = 25.0f;
        op.radiusY = 22.0f;
        op.radiusZ = 25.0f;
        v.world.operations.push_back(op);
        CHECK(runtime::renderCpu(v, options).image.rgba != bare.image.rgba);
    }
    // Forest canopy material.
    {
        seed::Seed v = base;
        seed::WorldOp op;
        op.kind = seed::WorldOpKind::FloraForest;
        op.centerX = 112.0f;
        op.centerZ = -35.0f;
        op.radius = 60.0f;
        op.density = 0.7f;
        op.minHeight = 17.0f;
        op.maxHeight = 100.0f;
        op.canopyScale = 0.5f;
        op.blend = 0.9f;
        v.world.operations.push_back(op);
        CHECK(runtime::renderCpu(v, options).image.rgba != bare.image.rgba);
    }
    // Emissive lava pool.
    {
        seed::Seed v = base;
        seed::WorldOp op;
        op.kind = seed::WorldOpKind::MaterialLava;
        op.centerX = 112.0f;
        op.centerZ = -35.0f;
        op.radius = 25.0f;
        op.innerRadius = 10.0f;
        op.intensity = 2.0f;
        v.world.operations.push_back(op);
        CHECK(runtime::renderCpu(v, options).image.rgba != bare.image.rgba);
    }
    // Eruption plume.
    {
        seed::Seed v = base;
        seed::WorldOp op;
        op.kind = seed::WorldOpKind::WeatherEruption;
        op.centerX = 60.0f;
        op.centerZ = -20.0f;
        op.centerY = 24.0f;
        op.radius = 8.0f;
        op.height = 55.0f;
        op.intensity = 0.9f;
        v.world.operations.push_back(op);
        CHECK(runtime::renderCpu(v, options).image.rgba != bare.image.rgba);
    }
}

void testErosion() {
    using namespace seedlab;
    const seed::LoadResult loaded =
        seed::loadSeedFile(std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "erosion.seed.json");
    CHECK(loaded.ok());
    if (!loaded.ok())
        return;
    const seed::Seed& erosionSeed = *loaded.seed;
    CHECK(erosionSeed.version == 11);
    CHECK(erosionSeed.water.erosion.enabled);
    const auto scene = synthesis::compileScene(erosionSeed, 64, 36, 0.0f, false);
    const auto uniforms = synthesis::makeUniforms(erosionSeed, scene, 64, 36, 1);
    CHECK(uniforms.shallowB[3] == 1.0f);

    // Initial state has zero height/sediment and the solver creates both, bounded by max_delta.
    synthesis::ShallowState a = synthesis::shallowInitialState(erosionSeed);
    synthesis::ShallowState b = a;
    CHECK(a.height.size() == a.eta.size());
    bool initialZero = true;
    for (float h : a.height)
        initialZero = initialZero && h == 0.0f;
    for (float s : a.sediment)
        initialZero = initialZero && s == 0.0f;
    CHECK(initialZero);
    for (int step = 0; step < 90; ++step) {
        synthesis::simulationStep(erosionSeed, a, b, step);
        std::swap(a, b);
    }
    double total = 0.0, totalAbsHeight = 0.0, totalSediment = 0.0;
    bool bounded = true;
    bool nonNegativeSediment = true;
    for (std::size_t i = 0; i < a.height.size(); ++i) {
        bounded = bounded && std::fabs(a.height[i]) <= erosionSeed.water.erosion.maxDelta + 1e-3f;
        nonNegativeSediment = nonNegativeSediment && a.sediment[i] >= -1e-5f;
        total += static_cast<double>(a.height[i]) + static_cast<double>(a.sediment[i]);
        totalAbsHeight += std::fabs(static_cast<double>(a.height[i]));
        totalSediment += static_cast<double>(a.sediment[i]);
    }
    CHECK(totalAbsHeight > 1.0);
    CHECK(totalSediment > 1.0);
    CHECK(bounded);
    CHECK(nonNegativeSediment);
    CHECK(std::fabs(total) < std::max(1.0, 1e-3 * totalSediment)); // height + sediment conserved
    CHECK(synthesis::shallowSampleHeight(erosionSeed, a, erosionSeed.water.shallow.centerX,
                                         erosionSeed.water.shallow.centerZ) != 0.0f);

    // Flat, still water with no forcing/objects stays at zero erosion forever.
    seed::Seed still = erosionSeed;
    still.water.shallow.initialAmplitude = 0.0f;
    still.fields.waterWindCoupling = 0.0f;
    still.fields.waterElectricCoupling = 0.0f;
    still.objects.clear();
    synthesis::ShallowState sa = synthesis::shallowInitialState(still);
    synthesis::ShallowState sb = sa;
    for (int step = 0; step < 60; ++step) {
        synthesis::simulationStep(still, sa, sb, step);
        std::swap(sa, sb);
    }
    bool stillZero = true;
    for (std::size_t i = 0; i < sa.height.size(); ++i)
        stillZero = stillZero && sa.height[i] == 0.0f && sa.sediment[i] == 0.0f;
    CHECK(stillZero);

    // Disabled v11 erosion matches v10 behavior (no height/sediment) and differs from enabled render.
    seed::Seed disabled = erosionSeed;
    disabled.water.erosion.enabled = false;
    const auto disabledScene = synthesis::compileScene(disabled, 64, 36, 0.0f, false);
    CHECK(synthesis::makeUniforms(disabled, disabledScene, 64, 36, 1).shallowB[3] == 0.0f);
    synthesis::ShallowState da = synthesis::shallowInitialState(disabled);
    synthesis::ShallowState db = da;
    for (int step = 0; step < 20; ++step) {
        synthesis::simulationStep(disabled, da, db, step);
        std::swap(da, db);
    }
    bool disabledZero = true;
    for (std::size_t i = 0; i < da.height.size(); ++i)
        disabledZero = disabledZero && da.height[i] == 0.0f && da.sediment[i] == 0.0f;
    CHECK(disabledZero);

    runtime::RenderOptions options;
    options.width = 64;
    options.height = 36;
    options.threads = 1;
    options.samples = 1;
    options.time = 2.0f;
    const auto enabledImage = runtime::renderCpu(erosionSeed, options);
    const auto disabledImage = runtime::renderCpu(disabled, options);
    CHECK(enabledImage.image.rgba != disabledImage.image.rgba);
    CHECK(enabledImage.image.rgba == runtime::renderCpu(erosionSeed, options).image.rgba);
}

void testHeightCache() {
    const std::filesystem::path cachedPath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "archipelago_cached.seed.json";
    const seed::LoadResult loaded = seed::loadSeedFile(cachedPath);
    CHECK(loaded.ok());
    if (!loaded.ok())
        return;
    const seed::Seed& fast = *loaded.seed;
    CHECK(fast.version >= 13);
    CHECK(fast.execution.terrainCache);

    const auto cache = synthesis::buildHeightCache(fast);
    CHECK(cache != nullptr);
    if (!cache)
        return;
    CHECK(cache->size == synthesis::HEIGHT_CACHE_SIZE);
    CHECK(cache->heights.size() == static_cast<std::size_t>(synthesis::HEIGHT_CACHE_SIZE) *
                                       synthesis::HEIGHT_CACHE_SIZE);
    CHECK(cache->cellSize > 0.0f);
    CHECK(cache->cellSize == (2.0f * 512.0f) / static_cast<float>(synthesis::HEIGHT_CACHE_SIZE - 1));

    float node = 0.0f;
    CHECK(synthesis::sampleHeightCache(*cache, cache->originX, cache->originZ, node));
    const float analyticAtNode = synthesis::terrainHeight(fast, cache->originX, cache->originZ);
    CHECK(near(node, analyticAtNode, 1e-4f));
    CHECK(cache->heights[0] == node);

    const float midX = cache->originX + 12.37f * cache->cellSize;
    const float midZ = cache->originZ + 5.61f * cache->cellSize;
    float sampled = 0.0f;
    CHECK(synthesis::sampleHeightCache(*cache, midX, midZ, sampled));
    CHECK(std::isfinite(sampled));

    float outside = 123.0f;
    CHECK(!synthesis::sampleHeightCache(*cache, cache->originX - 0.5f, cache->originZ, outside));
    CHECK(outside == 123.0f);
    CHECK(!synthesis::sampleHeightCache(*cache, cache->originX + 1024.0f * cache->cellSize, cache->originZ,
                                        outside));

    const synthesis::CompiledScene cachedScene = synthesis::compileScene(fast, 32, 18, 0.0f, false, cache);
    CHECK(cachedScene.heightCache == cache);
    const synthesis::SceneUniforms cachedU = synthesis::makeUniforms(fast, cachedScene, 32, 18, 1);
    CHECK(cachedU.heightCache[0] == cache->originX);
    CHECK(cachedU.heightCache[1] == cache->originZ);
    CHECK(cachedU.heightCache[2] == cache->cellSize);
    CHECK(cachedU.heightCache[3] == 1.0f);

    seed::Seed analytic = fast;
    analytic.execution.terrainCache = false;
    const synthesis::CompiledScene analyticScene = synthesis::compileScene(analytic, 32, 18, 0.0f, false);
    CHECK(analyticScene.heightCache == nullptr);
    const synthesis::SceneUniforms analyticU = synthesis::makeUniforms(analytic, analyticScene, 32, 18, 1);
    CHECK(analyticU.heightCache[3] == 0.0f);

    const std::filesystem::path legacyPath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "archipelago.seed.json";
    const seed::LoadResult legacy = seed::loadSeedFile(legacyPath);
    CHECK(legacy.ok());
    if (legacy.ok()) {
        const synthesis::CompiledScene legacyScene = synthesis::compileScene(*legacy.seed, 32, 18, 0.0f, false);
        CHECK(legacyScene.heightCache == nullptr);
        const synthesis::SceneUniforms legacyU = synthesis::makeUniforms(*legacy.seed, legacyScene, 32, 18, 1);
        CHECK(legacyU.heightCache[3] == 0.0f);
    }
}

} // namespace

int main() {
    const std::filesystem::path samplePath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "landscape.seed.json";
    const seed::LoadResult loaded = seed::loadSeedFile(samplePath);
    if (!loaded.ok()) {
        std::fprintf(stderr, "cannot load sample seed\n");
        return 1;
    }
    const seed::Seed& seed = *loaded.seed;
    testNoise();
    testTerrain();
    testSceneCompile(seed);
    testPixelAndCpu(seed);
    testCoastDynamics();
    testSpectralWater();
    testShallowWater();
    testUnifiedFields();
    testWaterOptics();
    testWorldOps();
    testGeometry();
    testNextSlice3();
    testErosion();
    testHeightCache();
    if (failures != 0) {
        std::fprintf(stderr, "%d synthesis test(s) failed\n", failures);
        return 1;
    }
    std::cout << "synthesis tests passed\n";
    return 0;
}
