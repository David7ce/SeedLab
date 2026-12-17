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
    if (failures != 0) {
        std::fprintf(stderr, "%d synthesis test(s) failed\n", failures);
        return 1;
    }
    std::cout << "synthesis tests passed\n";
    return 0;
}
