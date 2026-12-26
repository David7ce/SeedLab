#include "core/json.hpp"
#include "seed/seed.hpp"
#include "synthesis/authoring.hpp"
#include "synthesis/generate.hpp"

#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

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

bool contains(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }

bool replaceOnce(std::string& text, const std::string& from, const std::string& to) {
    const std::size_t pos = text.find(from);
    if (pos == std::string::npos)
        return false;
    text.replace(pos, from.size(), to);
    return true;
}

bool isHex64(const std::string& text) {
    if (text.size() != 64)
        return false;
    for (char c : text)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    return true;
}

void expectInvalid(const std::string& label, const std::string& json, const std::string& needle) {
    const seed::LoadResult loaded = seed::loadSeedString(json);
    if (loaded.ok()) {
        ++failures;
        std::fprintf(stderr, "FAIL invalid case accepted: %s\n", label.c_str());
        return;
    }
    bool found = false;
    for (const auto& error : loaded.errors)
        found = found || contains(error, needle);
    if (!found) {
        ++failures;
        std::fprintf(stderr, "FAIL invalid case %s missing error '%s'; got:", label.c_str(), needle.c_str());
        for (const auto& error : loaded.errors)
            std::fprintf(stderr, " [%s]", error.c_str());
        std::fprintf(stderr, "\n");
    }
}

} // namespace

int main() {
    const std::filesystem::path samplePath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "landscape.seed.json";
    const seed::LoadResult sample = seed::loadSeedFile(samplePath);
    CHECK(sample.ok());
    if (!sample.ok()) {
        for (const auto& error : sample.errors)
            std::fprintf(stderr, "sample error: %s\n", error.c_str());
        std::fprintf(stderr, "seed tests failed to load sample\n");
        return 1;
    }
    const seed::Seed& base = *sample.seed;
    const std::string id = seed::seedId(base);
    CHECK(isHex64(id));
    CHECK(base.format == "seedlab.seed");
    CHECK(seed::VERSION == 13);
    CHECK(seed::LEGACY_VERSION == 12);
    CHECK(base.version == 2); // checked-in landscape seed remains a valid legacy v2 seed
    CHECK(base.execution.samples == 4);
    CHECK(base.domain == "landscape");
    CHECK(seed::canonicalJson(base).size() > 200);
    CHECK(seed::canonicalJson(base).find("clouds") == std::string::npos);
    CHECK(seed::canonicalJson(base).find("animation") == std::string::npos);
    CHECK(seed::canonicalJson(base).find("ecosystem") == std::string::npos);

    // Canonical and pretty serialization round-trip to the same seed id.
    const seed::LoadResult fromCanonical = seed::loadSeedString(seed::canonicalJson(base));
    CHECK(fromCanonical.ok());
    if (fromCanonical.ok())
        CHECK(seed::seedId(*fromCanonical.seed) == id);
    const seed::LoadResult fromPretty = seed::loadSeedString(seed::prettyJson(base));
    CHECK(fromPretty.ok());
    if (fromPretty.ok())
        CHECK(seed::seedId(*fromPretty.seed) == id);

    // Changing seed parameters changes the identifier.
    seed::Seed changed = base;
    changed.seed = base.seed + 1;
    CHECK(seed::seedId(changed) != id);
    seed::Seed changedTerrain = base;
    changedTerrain.terrain.amplitude = 31.0f;
    CHECK(seed::seedId(changedTerrain) != id);
    CHECK(seed::seedId(base) == id); // deterministic

    // Loading a missing file fails with an error.
    const seed::LoadResult missing = seed::loadSeedFile(samplePath.string() + ".missing");
    CHECK(!missing.ok());
    CHECK(!missing.errors.empty());

    const std::string canonical = seed::canonicalJson(base);
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"version\":2", "\"version\":14"));
        expectInvalid("version", text, "version");
    }
    {
        // A legacy v2 seed may not use the v3 sections.
        std::string text = canonical;
        text.insert(text.size() - 1, ",\"clouds\":{\"enabled\":true}");
        expectInvalid("v2-new-section", text, "unknown field");
    }
    {
        // Version 1 seeds remain loadable: no samples field, single sample per pixel, canonical v1 output.
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"version\":2", "\"version\":1"));
        CHECK(replaceOnce(text, ",\"samples\":4", ""));
        const seed::LoadResult legacy = seed::loadSeedString(text);
        CHECK(legacy.ok());
        if (legacy.ok()) {
            CHECK(legacy.seed->version == 1);
            CHECK(legacy.seed->execution.samples == 1);
            CHECK(seed::canonicalJson(*legacy.seed) == text);
            CHECK(seed::canonicalJson(*legacy.seed).find("samples") == std::string::npos);
            CHECK(seed::loadSeedString(seed::canonicalJson(*legacy.seed)).ok());
            CHECK(seed::seedId(*legacy.seed) != id);
        }
        std::string bad = canonical;
        CHECK(replaceOnce(bad, "\"version\":2", "\"version\":1"));
        expectInvalid("v1-samples", bad, "unknown field");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"samples\":4", "\"samples\":0"));
        expectInvalid("samples-low", text, "samples");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"samples\":4", "\"samples\":99"));
        expectInvalid("samples-high", text, "samples");
    }
    {
        std::string text = canonical;
        text.insert(text.size() - 1, ",\"extra\":1");
        expectInvalid("unknown-field", text, "unknown field");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"backend\":\"gpu\"", "\"backend\":\"metal\""));
        expectInvalid("backend", text, "backend");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"octaves\":6", "\"octaves\":99"));
        expectInvalid("octaves-range", text, "octaves");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"amplitude\":40", "\"amplitude\":0"));
        expectInvalid("amplitude-range", text, "amplitude");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"format\":\"seedlab.seed\",", ""));
        expectInvalid("missing-format", text, "format");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"domain\":\"landscape\"", "\"domain\":\"ocean\""));
        expectInvalid("domain", text, "domain");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"fov_degrees\":58", "\"fov_degrees\":5"));
        expectInvalid("fov-range", text, "fov_degrees");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"position\":[0,26,62]", "\"position\":[0,8,-60]"));
        expectInvalid("camera-degenerate", text, "camera");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"fog_density\":0.004", "\"fog_density\":4"));
        expectInvalid("fog-range", text, "fog_density");
    }
    {
        std::string text = canonical;
        CHECK(replaceOnce(text, "\"elevation_degrees\":15", "\"elevation_degrees\":120"));
        expectInvalid("sun-elevation", text, "elevation_degrees");
    }
    expectInvalid("malformed", "{", "JSON parse error");
    expectInvalid("not-object", "[]", "object");
    expectInvalid("duplicate-key", "{\"a\":1,\"a\":2}", "duplicate key");

    // Version 3: coast seed with animation, clouds and ecosystem.
    const std::filesystem::path coastPath = std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "coast.seed.json";
    const seed::LoadResult coast = seed::loadSeedFile(coastPath);
    CHECK(coast.ok());
    if (coast.ok()) {
        const seed::Seed& c = *coast.seed;
        CHECK(c.version == 3);
        CHECK(c.clouds.enabled);
        CHECK(c.ecosystem.type == "auto");
        CHECK(c.animation.cameraOrbitDegrees > 0.0f);
        CHECK(c.animation.waterSpeed > 0.0f);
        CHECK(c.water.model == "flat");
        const std::string coastId = seed::seedId(c);
        CHECK(isHex64(coastId));
        const std::string coastCanonical = seed::canonicalJson(c);
        CHECK(coastCanonical.find("\"animation\":{") != std::string::npos);
        CHECK(coastCanonical.find("\"clouds\":{") != std::string::npos);
        CHECK(coastCanonical.find("\"ecosystem\":{\"type\":\"auto\"}") != std::string::npos);
        CHECK(coastCanonical.find("\"model\"") == std::string::npos);
        CHECK(coastCanonical.find("\"spectral\"") == std::string::npos);
        const seed::LoadResult trip = seed::loadSeedString(coastCanonical);
        CHECK(trip.ok());
        if (trip.ok())
            CHECK(seed::seedId(*trip.seed) == coastId);
        const seed::LoadResult tripPretty = seed::loadSeedString(seed::prettyJson(c));
        CHECK(tripPretty.ok());
        if (tripPretty.ok())
            CHECK(seed::seedId(*tripPretty.seed) == coastId);

        {
            std::string text = coastCanonical;
            CHECK(replaceOnce(text, "\"coverage\":0.58", "\"coverage\":2"));
            expectInvalid("cloud-coverage", text, "coverage");
        }
        {
            std::string text = coastCanonical;
            CHECK(replaceOnce(text, "\"fps\":30", "\"fps\":0"));
            expectInvalid("animation-fps", text, "fps");
        }
        {
            std::string text = coastCanonical;
            CHECK(replaceOnce(text, "\"type\":\"auto\"", "\"type\":\"lava\""));
            expectInvalid("ecosystem-type", text, "ecosystem.type");
        }
        {
            std::string text = coastCanonical;
            CHECK(replaceOnce(text, "\"height\":80", "\"height\":0"));
            expectInvalid("cloud-height", text, "height");
        }
        {
            std::string text = coastCanonical;
            CHECK(replaceOnce(text, "\"version\":3", "\"version\":14"));
            expectInvalid("coast-version", text, "version");
        }
    }

    // Version 4: spectral ocean (swell) seed.
    const std::filesystem::path swellPath = std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "swell.seed.json";
    const seed::LoadResult swell = seed::loadSeedFile(swellPath);
    CHECK(swell.ok());
    if (swell.ok()) {
        const seed::Seed& w = *swell.seed;
        CHECK(w.version == 4);
        CHECK(w.water.model == "spectral");
        CHECK(w.water.spectral.waves == 12);
        CHECK(w.water.spectral.depth > 0.0f);
        const std::string swellId = seed::seedId(w);
        CHECK(isHex64(swellId));
        const std::string swellCanonical = seed::canonicalJson(w);
        CHECK(swellCanonical.find("\"model\":\"spectral\"") != std::string::npos);
        CHECK(swellCanonical.find("\"spectral\":{") != std::string::npos);
        const seed::LoadResult trip = seed::loadSeedString(swellCanonical);
        CHECK(trip.ok());
        if (trip.ok())
            CHECK(seed::seedId(*trip.seed) == swellId);
        const seed::LoadResult tripPretty = seed::loadSeedString(seed::prettyJson(w));
        CHECK(tripPretty.ok());
        if (tripPretty.ok())
            CHECK(seed::seedId(*tripPretty.seed) == swellId);

        {
            std::string text = swellCanonical;
            CHECK(replaceOnce(text, "\"waves\":12", "\"waves\":0"));
            expectInvalid("spectral-waves-low", text, "waves");
        }
        {
            std::string text = swellCanonical;
            CHECK(replaceOnce(text, "\"waves\":12", "\"waves\":99"));
            expectInvalid("spectral-waves-high", text, "waves");
        }
        {
            std::string text = swellCanonical;
            CHECK(replaceOnce(text, "\"amplitude\":1.8", "\"amplitude\":-1"));
            expectInvalid("spectral-amplitude", text, "amplitude");
        }
        {
            std::string text = swellCanonical;
            CHECK(replaceOnce(text, "\"wavelength_min\":10", "\"wavelength_min\":120"));
            expectInvalid("spectral-wavelength-order", text, "wavelength_max");
        }
        {
            std::string text = swellCanonical;
            CHECK(replaceOnce(text, "\"model\":\"spectral\"", "\"model\":\"waves\""));
            expectInvalid("water-model", text, "water.model");
        }
        {
            // v3 seeds may not use the v4 water model fields.
            std::string text = swellCanonical;
            CHECK(replaceOnce(text, "\"version\":4", "\"version\":3"));
            expectInvalid("v3-water-model", text, "unknown field");
        }
        {
            std::string text = swellCanonical;
            CHECK(replaceOnce(text, "\"version\":4", "\"version\":14"));
            expectInvalid("swell-version", text, "version");
        }
    }

    // Version 5: shallow-water solver seed.
    const std::filesystem::path shallowPath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "shallow.seed.json";
    const seed::LoadResult shallow = seed::loadSeedFile(shallowPath);
    CHECK(shallow.ok());
    if (shallow.ok()) {
        const seed::Seed& w = *shallow.seed;
        CHECK(w.version == 5);
        CHECK(w.water.model == "shallow");
        CHECK(w.water.shallow.grid == 128);
        CHECK(w.water.shallow.boundary == "periodic");
        const std::string shallowId = seed::seedId(w);
        CHECK(isHex64(shallowId));
        const std::string shallowCanonical = seed::canonicalJson(w);
        CHECK(shallowCanonical.find("\"model\":\"shallow\"") != std::string::npos);
        CHECK(shallowCanonical.find("\"shallow\":{") != std::string::npos);
        const seed::LoadResult trip = seed::loadSeedString(shallowCanonical);
        CHECK(trip.ok());
        if (trip.ok())
            CHECK(seed::seedId(*trip.seed) == shallowId);
        const seed::LoadResult tripPretty = seed::loadSeedString(seed::prettyJson(w));
        CHECK(tripPretty.ok());
        if (tripPretty.ok())
            CHECK(seed::seedId(*tripPretty.seed) == shallowId);

        {
            std::string text = shallowCanonical;
            CHECK(replaceOnce(text, "\"grid\":128", "\"grid\":0"));
            expectInvalid("shallow-grid", text, "grid");
        }
        {
            std::string text = shallowCanonical;
            CHECK(replaceOnce(text, "\"domain_size\":320", "\"domain_size\":20"));
            expectInvalid("shallow-cfl", text, "CFL");
        }
        {
            std::string text = shallowCanonical;
            CHECK(replaceOnce(text, "\"boundary\":\"periodic\"", "\"boundary\":\"open\""));
            expectInvalid("shallow-boundary", text, "boundary");
        }
        {
            std::string text = shallowCanonical;
            CHECK(replaceOnce(text, "\"initial_amplitude\":0.9", "\"initial_amplitude\":-1"));
            expectInvalid("shallow-amplitude", text, "initial_amplitude");
        }
        {
            // v4 seeds must not contain the v5 shallow block (unknown field for v4).
            std::string text = shallowCanonical;
            CHECK(replaceOnce(text, "\"version\":5", "\"version\":4"));
            expectInvalid("v4-shallow", text, "unknown field");
        }
    }

    // Version 6: unified effective fields and charged objects.
    const std::filesystem::path currentsPath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "currents.seed.json";
    const seed::LoadResult currents = seed::loadSeedFile(currentsPath);
    CHECK(currents.ok());
    if (currents.ok()) {
        const seed::Seed& w = *currents.seed;
        CHECK(w.version == 6);
        CHECK(w.water.model == "shallow");
        CHECK(w.objects.size() == 3);
        CHECK(w.fields.wind.x != 0.0f);
        const std::string currentsId = seed::seedId(w);
        CHECK(isHex64(currentsId));
        const std::string currentsCanonical = seed::canonicalJson(w);
        CHECK(currentsCanonical.find("\"fields\":{") != std::string::npos);
        CHECK(currentsCanonical.find("\"objects\":[") != std::string::npos);
        const seed::LoadResult trip = seed::loadSeedString(currentsCanonical);
        CHECK(trip.ok());
        if (trip.ok())
            CHECK(seed::seedId(*trip.seed) == currentsId);
        const seed::LoadResult tripPretty = seed::loadSeedString(seed::prettyJson(w));
        CHECK(tripPretty.ok());
        if (tripPretty.ok())
            CHECK(seed::seedId(*tripPretty.seed) == currentsId);

        {
            // Legacy v5 seeds do not serialize v6 sections and still hash to their old ids.
            const seed::LoadResult legacy = seed::loadSeedFile(
                std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "shallow.seed.json");
            CHECK(legacy.ok());
            if (legacy.ok()) {
                const std::string legacyCanonical = seed::canonicalJson(*legacy.seed);
                CHECK(legacyCanonical.find("\"fields\"") == std::string::npos);
                CHECK(legacyCanonical.find("\"objects\"") == std::string::npos);
                CHECK(seed::seedId(*legacy.seed) ==
                      "31135dc5ef58cab617ef1857d18181747282862effd489d6987123504ff047ff");
            }
        }
        {
            std::string text = currentsCanonical;
            CHECK(replaceOnce(text, "\"gravity\":9.81", "\"gravity\":-1"));
            expectInvalid("fields-gravity", text, "fields.gravity");
        }
        {
            std::string text = currentsCanonical;
            CHECK(replaceOnce(text, "\"water_wind_coupling\":0.06", "\"water_wind_coupling\":9"));
            expectInvalid("fields-wind-coupling", text, "water_wind_coupling");
        }
        {
            std::string text = currentsCanonical;
            CHECK(replaceOnce(text, "\"radius\":1.8", "\"radius\":0"));
            expectInvalid("object-radius", text, "radius");
        }
        {
            // v5 seeds must reject the v6 blocks.
            std::string text = currentsCanonical;
            CHECK(replaceOnce(text, "\"version\":6", "\"version\":5"));
            expectInvalid("v5-fields", text, "unknown field");
        }
        {
            seed::Seed noShallow = w;
            noShallow.water.model = "flat";
            const auto validation = seed::validateSeed(noShallow);
            CHECK(!validation.ok());
        }
    }

    // Version 7: opt-in water optics (Beer-Lambert absorption, Snell refraction, Schlick Fresnel).
    const std::filesystem::path opticsPath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "optics.seed.json";
    const seed::LoadResult optics = seed::loadSeedFile(opticsPath);
    CHECK(optics.ok());
    if (optics.ok()) {
        const seed::Seed& w = *optics.seed;
        CHECK(w.version == 7);
        CHECK(w.water.optics.enabled);
        CHECK(w.water.optics.absorption.x > 0.0f);
        CHECK(w.water.optics.ior > 1.0f);
        CHECK(w.objects.size() == 3);
        const std::string opticsId = seed::seedId(w);
        CHECK(isHex64(opticsId));
        const std::string opticsCanonical = seed::canonicalJson(w);
        CHECK(opticsCanonical.find("\"optics\":{") != std::string::npos);
        const seed::LoadResult trip = seed::loadSeedString(opticsCanonical);
        CHECK(trip.ok());
        if (trip.ok())
            CHECK(seed::seedId(*trip.seed) == opticsId);
        const seed::LoadResult tripPretty = seed::loadSeedString(seed::prettyJson(w));
        CHECK(tripPretty.ok());
        if (tripPretty.ok())
            CHECK(seed::seedId(*tripPretty.seed) == opticsId);

        {
            // Legacy v6 seeds omit the v7 optics block and keep their id.
            if (currents.ok()) {
                const std::string currentsCanonical = seed::canonicalJson(*currents.seed);
                CHECK(currentsCanonical.find("\"optics\"") == std::string::npos);
                CHECK(seed::seedId(*currents.seed) ==
                      "b3010ef453e2c4ad8d9ea6204ead0160068b7d3c2c675060daa41974fb32e075");
            }
        }
        {
            std::string text = opticsCanonical;
            CHECK(replaceOnce(text, "\"absorption\":[0.55,0.16,0.07]", "\"absorption\":[-1,0.05,0.03]"));
            expectInvalid("optics-absorption", text, "water.optics.absorption");
        }
        {
            std::string text = opticsCanonical;
            CHECK(replaceOnce(text, "\"ior\":1.333", "\"ior\":0.5"));
            expectInvalid("optics-ior", text, "water.optics.ior");
        }
        {
            std::string text = opticsCanonical;
            CHECK(replaceOnce(text, "\"fresnel\":0.02", "\"fresnel\":1.5"));
            expectInvalid("optics-fresnel", text, "water.optics.fresnel");
        }
        {
            std::string text = opticsCanonical;
            CHECK(replaceOnce(text, ",\"optics\":{\"enabled\":true,\"absorption\":[0.55,0.16,0.07],\"ior\":1.333,\"fresnel\":0.02}", ""));
            expectInvalid("optics-missing", text, "optics");
        }
        {
            // v6 seeds must reject the v7 optics block as an unknown field.
            std::string text = opticsCanonical;
            CHECK(replaceOnce(text, "\"version\":7", "\"version\":6"));
            expectInvalid("v6-optics", text, "unknown field");
        }
        {
            std::string text = opticsCanonical;
            CHECK(replaceOnce(text, "\"version\":7", "\"version\":14"));
            expectInvalid("v10-unsupported", text, "version");
        }
    }

    // Version 8: declarative world operations (terrain/hydrology/materials/weather).
    const std::filesystem::path worldPath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "world.seed.json";
    const seed::LoadResult world = seed::loadSeedFile(worldPath);
    CHECK(world.ok());
    if (world.ok()) {
        const seed::Seed& w = *world.seed;
        CHECK(w.version == 8);
        CHECK(w.world.operations.size() == 7);
        CHECK(w.objects.size() == 3);
        CHECK(w.water.optics.enabled);
        const std::string worldId = seed::seedId(w);
        CHECK(isHex64(worldId));
        const std::string worldCanonical = seed::canonicalJson(w);
        CHECK(worldCanonical.find("\"world\":{\"operations\":[") != std::string::npos);
        const seed::LoadResult trip = seed::loadSeedString(worldCanonical);
        CHECK(trip.ok());
        if (trip.ok())
            CHECK(seed::seedId(*trip.seed) == worldId);
        const seed::LoadResult tripPretty = seed::loadSeedString(seed::prettyJson(w));
        CHECK(tripPretty.ok());
        if (tripPretty.ok())
            CHECK(seed::seedId(*tripPretty.seed) == worldId);

        {
            // Legacy v7 optics seed omits world and keeps its id.
            if (optics.ok()) {
                const std::string opticsCanonical = seed::canonicalJson(*optics.seed);
                CHECK(opticsCanonical.find("\"world\"") == std::string::npos);
                CHECK(seed::seedId(*optics.seed) ==
                      "04f152fa467d36dbfcee46db4f2452c816008677c1a0dd0ff4fed5895f44b654");
            }
        }
        {
            std::string text = worldCanonical;
            CHECK(replaceOnce(text, "\"op\":\"terrain.valley\"", "\"op\":\"terrain.magic\""));
            expectInvalid("world-unknown-op", text, "unknown world operation");
        }
        {
            std::string text = worldCanonical;
            CHECK(replaceOnce(text, "\"width\":24", "\"width\":0"));
            expectInvalid("world-valley-width", text, "width");
        }
        {
            std::string text = worldCanonical;
            CHECK(replaceOnce(text, "\"kind\":\"rain\"", "\"kind\":\"lava\""));
            expectInvalid("world-precip-kind", text, "kind");
        }
        {
            std::string text = worldCanonical;
            CHECK(replaceOnce(text, "\"min_height\":34,\"max_height\":140", "\"min_height\":140,\"max_height\":34"));
            expectInvalid("world-snow-band", text, "max_height");
        }
        {
            // v7 seeds must reject the v8 world block as an unknown field.
            std::string text = worldCanonical;
            CHECK(replaceOnce(text, "\"version\":8", "\"version\":7"));
            expectInvalid("v7-world", text, "unknown field");
        }
        {
            std::string text = worldCanonical;
            CHECK(replaceOnce(text, "\"version\":8", "\"version\":14"));
            expectInvalid("world-v10", text, "version");
        }
    }

    // Version 9: SDF/CSG geometry primitives.
    const std::filesystem::path geometryPath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "geometry.seed.json";
    const seed::LoadResult geometryLoaded = seed::loadSeedFile(geometryPath);
    CHECK(geometryLoaded.ok());
    if (geometryLoaded.ok()) {
        const seed::Seed& w = *geometryLoaded.seed;
        CHECK(w.version == 9);
        CHECK(w.world.geometry.size() == 10);
        CHECK(w.world.operations.size() == 6);
        CHECK(w.world.geometry[2].combine == seed::GeomCombine::Subtract);
        const std::string geometryId = seed::seedId(w);
        CHECK(isHex64(geometryId));
        const std::string geometryCanonical = seed::canonicalJson(w);
        CHECK(geometryCanonical.find("\"geometry\":[") != std::string::npos);
        const seed::LoadResult trip = seed::loadSeedString(geometryCanonical);
        CHECK(trip.ok());
        if (trip.ok())
            CHECK(seed::seedId(*trip.seed) == geometryId);
        const seed::LoadResult tripPretty = seed::loadSeedString(seed::prettyJson(w));
        CHECK(tripPretty.ok());
        if (tripPretty.ok())
            CHECK(seed::seedId(*tripPretty.seed) == geometryId);

        {
            // Legacy v8 world seed omits geometry and keeps its id.
            if (world.ok()) {
                const std::string worldCanonical = seed::canonicalJson(*world.seed);
                CHECK(worldCanonical.find("\"geometry\"") == std::string::npos);
                CHECK(seed::seedId(*world.seed) ==
                      "fa89c49ed5e94e7047f54bc9bd60c6702c1cb66fe34777e32e410c09f0cabd68");
            }
        }
        {
            std::string text = geometryCanonical;
            CHECK(replaceOnce(text, "\"op\":\"geom.torus\"", "\"op\":\"geom.magic\""));
            expectInvalid("geometry-unknown-op", text, "unknown geometry operation");
        }
        {
            std::string text = geometryCanonical;
            CHECK(replaceOnce(text, "\"sides\":6", "\"sides\":2"));
            expectInvalid("geometry-sides", text, "sides");
        }
        {
            std::string text = geometryCanonical;
            CHECK(replaceOnce(text, "\"minor_radius\":0.9", "\"minor_radius\":5"));
            expectInvalid("geometry-torus", text, "minor_radius");
        }
        {
            std::string text = geometryCanonical;
            CHECK(replaceOnce(text, "\"op\":\"geom.sphere\",\"combine\":\"union\",\"center\":[24,27,50]",
                              "\"op\":\"geom.sphere\",\"combine\":\"subtract\",\"center\":[24,27,50]"));
            expectInvalid("geometry-first-subtract", text, "combine must be 'union'");
        }
        {
            // v8 seeds must reject the v9 geometry array as an unknown field.
            std::string text = geometryCanonical;
            CHECK(replaceOnce(text, "\"version\":9", "\"version\":8"));
            expectInvalid("v8-geometry", text, "unknown field");
        }
        {
            std::string text = geometryCanonical;
            CHECK(replaceOnce(text, "\"version\":9", "\"version\":14"));
            expectInvalid("geometry-v10", text, "version");
        }
    }

    // Version 10: slice 3 world ops (cave, forest canopy, lava, eruption).
    const std::filesystem::path volcanoPath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "volcano.seed.json";
    const seed::LoadResult volcano = seed::loadSeedFile(volcanoPath);
    CHECK(volcano.ok());
    if (volcano.ok()) {
        const seed::Seed& w = *volcano.seed;
        CHECK(w.version == 10);
        CHECK(w.version == 10);
        CHECK(w.world.operations.size() == 10);
        CHECK(w.world.geometry.empty());
        const std::string volcanoId = seed::seedId(w);
        CHECK(isHex64(volcanoId));
        const std::string volcanoCanonical = seed::canonicalJson(w);
        CHECK(volcanoCanonical.find("\"op\":\"terrain.cave\"") != std::string::npos);
        CHECK(volcanoCanonical.find("\"op\":\"flora.forest\"") != std::string::npos);
        CHECK(volcanoCanonical.find("\"op\":\"material.lava\"") != std::string::npos);
        CHECK(volcanoCanonical.find("\"op\":\"weather.eruption\"") != std::string::npos);
        const seed::LoadResult trip = seed::loadSeedString(volcanoCanonical);
        CHECK(trip.ok());
        if (trip.ok())
            CHECK(seed::seedId(*trip.seed) == volcanoId);
        const seed::LoadResult tripPretty = seed::loadSeedString(seed::prettyJson(w));
        CHECK(tripPretty.ok());
        if (tripPretty.ok())
            CHECK(seed::seedId(*tripPretty.seed) == volcanoId);

        {
            // Legacy v9 geometry seed keeps its id and has no v10 ops.
            if (geometryLoaded.ok()) {
                CHECK(seed::seedId(*geometryLoaded.seed) ==
                      "aaef2919d38362dd026176cf9a558647e914539e2bbe60cdeeff95baf927e735");
            }
        }
        {
            std::string text = volcanoCanonical;
            CHECK(replaceOnce(text, "\"radius_x\":9", "\"radius_x\":0"));
            expectInvalid("cave-radius", text, "radius_x");
        }
        {
            std::string text = volcanoCanonical;
            CHECK(replaceOnce(text, "\"min_height\":17,\"max_height\":34", "\"min_height\":34,\"max_height\":17"));
            expectInvalid("forest-band", text, "max_height");
        }
        {
            std::string text = volcanoCanonical;
            CHECK(replaceOnce(text, "\"radius\":14,\"inner_radius\":5", "\"radius\":14,\"inner_radius\":20"));
            expectInvalid("lava-inner", text, "inner_radius");
        }
        {
            std::string text = volcanoCanonical;
            CHECK(replaceOnce(text, "\"height\":52,\"intensity\":0.85", "\"height\":52,\"intensity\":1.85"));
            expectInvalid("eruption-intensity", text, "intensity");
        }
        {
            // v9 seeds must reject v10 operation names.
            std::string text = volcanoCanonical;
            CHECK(replaceOnce(text, "\"version\":10", "\"version\":9"));
            expectInvalid("v9-v10-ops", text, "unknown world operation");
        }
        {
            std::string text = volcanoCanonical;
            CHECK(replaceOnce(text, "\"version\":10", "\"version\":14"));
            expectInvalid("volcano-v11", text, "version");
        }
    }

    // Version 11: shallow-water-driven hydraulic erosion/deposition.
    const std::filesystem::path erosionPath =
        std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "erosion.seed.json";
    const seed::LoadResult erosion = seed::loadSeedFile(erosionPath);
    CHECK(erosion.ok());
    if (erosion.ok()) {
        const seed::Seed& w = *erosion.seed;
        CHECK(w.version == 11);
        CHECK(w.version == 11);
        CHECK(w.water.model == "shallow");
        CHECK(w.water.erosion.enabled);
        const std::string erosionId = seed::seedId(w);
        CHECK(isHex64(erosionId));
        const std::string erosionCanonical = seed::canonicalJson(w);
        CHECK(erosionCanonical.find("\"erosion\":{\"enabled\":true") != std::string::npos);
        CHECK(erosionCanonical.find("\"capacity\":") != std::string::npos);
        const seed::LoadResult trip = seed::loadSeedString(erosionCanonical);
        CHECK(trip.ok());
        if (trip.ok())
            CHECK(seed::seedId(*trip.seed) == erosionId);
        {
            std::string text = erosionCanonical;
            CHECK(replaceOnce(text, "\"version\":11", "\"version\":10"));
            expectInvalid("v10-erosion", text, "unknown field");
        }
        {
            std::string text = erosionCanonical;
            CHECK(replaceOnce(text, "\"capacity\":0.08", "\"capacity\":-1"));
            expectInvalid("erosion-capacity", text, "capacity");
        }
        {
            std::string text = erosionCanonical;
            CHECK(replaceOnce(text, "\"max_delta\":3", "\"max_delta\":25"));
            expectInvalid("erosion-max-delta", text, "max_delta");
        }
        {
            std::string text = erosionCanonical;
            CHECK(replaceOnce(text, "\"model\":\"shallow\"", "\"model\":\"flat\""));
            expectInvalid("erosion-nonshallow", text, "requires water.model");
        }
        {
            // v10 volcano seed (no water.erosion) canonical form must not gain the v11 section.
            if (volcano.ok())
                CHECK(seed::canonicalJson(*volcano.seed).find("erosion") == std::string::npos);
        }
    }

    // Version 12: animated geometry transforms (rings in rain).
    const seed::LoadResult rings =
        seed::loadSeedFile(std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds" / "rings_rain.seed.json");
    CHECK(rings.ok());
    if (rings.ok()) {
        const seed::Seed& w = *rings.seed;
        CHECK(w.version == 12);
        CHECK(w.world.geometry.size() == 6);
        if (!w.world.geometry.empty()) {
            CHECK(w.world.geometry[0].kind == seed::GeomKind::Torus);
            CHECK(w.world.geometry[0].orbitRadius == 10.0f);
            CHECK(w.world.geometry[0].orbitSpeed == 55.0f);
            CHECK(w.world.geometry[0].spin.x == 40.0f);
        }
        const std::string ringsCanonical = seed::canonicalJson(w);
        CHECK(ringsCanonical.find("\"orbit_radius\":") != std::string::npos);
        const seed::LoadResult trip = seed::loadSeedString(ringsCanonical);
        CHECK(trip.ok());
        if (trip.ok())
            CHECK(seed::seedId(*trip.seed) == seed::seedId(w));
        {
            std::string text = ringsCanonical;
            CHECK(replaceOnce(text, "\"version\":12", "\"version\":11"));
            expectInvalid("v11-geom-transform", text, "unknown field");
        }
    }

    // Version 12 gallery seeds remain loadable unchanged (terrain cache defaults off, no field emitted).
    // Version 13 adds execution.terrain_cache (required) for the cached-terrain fast path.
    {
        const std::filesystem::path seedsDir = std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds";
        const seed::LoadResult legacyGallery = seed::loadSeedFile(seedsDir / "archipelago.seed.json");
        CHECK(legacyGallery.ok());
        if (legacyGallery.ok()) {
            CHECK(legacyGallery.seed->version == 12);
            CHECK(!legacyGallery.seed->execution.terrainCache);
            const std::string legacyCanonical = seed::canonicalJson(*legacyGallery.seed);
            CHECK(legacyCanonical.find("terrain_cache") == std::string::npos);
            std::string withCache = legacyCanonical;
            CHECK(replaceOnce(withCache, "\"version\":12", "\"version\":13"));
            CHECK(replaceOnce(withCache, "\"render_scale\":1", "\"render_scale\":1,\"terrain_cache\":true"));
            const seed::LoadResult badV12 = seed::loadSeedString(
                [&] { std::string s = legacyCanonical; replaceOnce(s, "\"version\":12", "\"version\":12"); return s; }());
            CHECK(badV12.ok());
            std::string v12WithField = legacyCanonical;
            replaceOnce(v12WithField, "\"render_scale\":1", "\"render_scale\":1,\"terrain_cache\":true");
            expectInvalid("v12-terrain-cache", v12WithField, "unknown field");
            std::string v13Missing = legacyCanonical;
            replaceOnce(v13Missing, "\"version\":12", "\"version\":13");
            expectInvalid("v13-missing-cache", v13Missing, "terrain_cache");
            const seed::LoadResult v13Load = seed::loadSeedString(withCache);
            CHECK(v13Load.ok());
            if (v13Load.ok()) {
                CHECK(v13Load.seed->execution.terrainCache);
                const std::string v13Canonical = seed::canonicalJson(*v13Load.seed);
                CHECK(v13Canonical.find("\"terrain_cache\":true") != std::string::npos);
                const seed::LoadResult v13Round = seed::loadSeedString(v13Canonical);
                CHECK(v13Round.ok());
                if (v13Round.ok())
                    CHECK(seed::seedId(*v13Round.seed) == seed::seedId(*v13Load.seed));
                std::string v13False = v13Canonical;
                CHECK(replaceOnce(v13False, "\"terrain_cache\":true", "\"terrain_cache\":false"));
                const seed::LoadResult falseLoad = seed::loadSeedString(v13False);
                CHECK(falseLoad.ok());
                if (falseLoad.ok())
                    CHECK(!falseLoad.seed->execution.terrainCache);
            }
        }
        const char* const cachedFiles[] = {"archipelago_cached.seed.json", "glacier_cached.seed.json"};
        for (const char* name : cachedFiles) {
            const seed::LoadResult loaded = seed::loadSeedFile(seedsDir / name);
            CHECK(loaded.ok());
            if (!loaded.ok())
                continue;
            CHECK(loaded.seed->version == seed::VERSION);
            CHECK(loaded.seed->execution.terrainCache);
            const seed::LoadResult round = seed::loadSeedString(seed::canonicalJson(*loaded.seed));
            CHECK(round.ok());
            if (round.ok())
                CHECK(seed::seedId(*round.seed) == seed::seedId(*loaded.seed));
        }
    }

    // Dedicated gallery seeds for the new motifs: strict v12, canonical round-trip and motif features.
    {
        const std::filesystem::path seedsDir = std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds";
        const char* const galleryFiles[] = {"undersea_cave.seed.json", "archipelago.seed.json",
                                            "glacier.seed.json", "canyon.seed.json"};
        for (const char* name : galleryFiles) {
            const seed::LoadResult loaded = seed::loadSeedFile(seedsDir / name);
            CHECK(loaded.ok());
            if (!loaded.ok())
                continue;
            const seed::Seed& g = *loaded.seed;
            CHECK(g.version == 12);
            const seed::LoadResult round = seed::loadSeedString(seed::canonicalJson(g));
            CHECK(round.ok());
            if (round.ok())
                CHECK(seed::seedId(*round.seed) == seed::seedId(g));
            if (std::string(name) == "undersea_cave.seed.json") {
                CHECK(seed::lastOperation(g, seed::WorldOpKind::TerrainCave) != nullptr);
                CHECK(g.water.optics.enabled);
            } else if (std::string(name) == "archipelago.seed.json") {
                int volcanoes = 0, forests = 0;
                for (const auto& op : g.world.operations) {
                    volcanoes += op.kind == seed::WorldOpKind::TerrainVolcano ? 1 : 0;
                    forests += op.kind == seed::WorldOpKind::FloraForest ? 1 : 0;
                }
                CHECK(volcanoes >= 4);
                CHECK(forests >= 3);
                CHECK(g.ecosystem.type == "tropical");
            } else if (std::string(name) == "glacier.seed.json") {
                CHECK(seed::lastOperation(g, seed::WorldOpKind::MaterialSnow) != nullptr);
                CHECK(seed::lastOperation(g, seed::WorldOpKind::MaterialGlacier) != nullptr);
                const seed::WorldOp* precip = seed::lastOperation(g, seed::WorldOpKind::WeatherPrecipitation);
                CHECK(precip && precip->precipKind == 3);
                CHECK(g.world.geometry.size() >= 3);
            } else if (std::string(name) == "canyon.seed.json") {
                int valleys = 0, rivers = 0;
                for (const auto& op : g.world.operations) {
                    valleys += op.kind == seed::WorldOpKind::TerrainValley ? 1 : 0;
                    rivers += op.kind == seed::WorldOpKind::HydrologyRiver ? 1 : 0;
                }
                CHECK(valleys >= 2);
                CHECK(rivers >= 2);
                CHECK(g.ecosystem.type == "volcanic");
                CHECK(g.water.level < 5.0f);
            }
        }
    }

    // Procedural motif generator: every motif yields valid deterministic v12 seeds, variants differ.
    for (const auto& motif : synthesis::motifs()) {
        const seed::Seed a = synthesis::generateSeed(motif.name, 7, 0);
        const seed::Seed b = synthesis::generateSeed(motif.name, 7, 0);
        const seed::Seed c = synthesis::generateSeed(motif.name, 7, 1);
        CHECK(seed::validateSeed(a).ok());
        CHECK(a.version == seed::VERSION);
        CHECK(a.execution.terrainCache);
        CHECK(seed::seedId(a) == seed::seedId(b));
        CHECK(seed::seedId(a) != seed::seedId(c));
        const seed::LoadResult round = seed::loadSeedString(seed::canonicalJson(a));
        CHECK(round.ok());
        if (round.ok())
            CHECK(seed::seedId(*round.seed) == seed::seedId(a));
    }

    // Optional LLM authoring adapters (D28): approved providers only, request/response shaping, extraction,
    // validation/reply-repair loop and provenance record.
    {
        const auto& providers = synthesis::authoringProviders();
        CHECK(providers.size() == 3);
        CHECK(providers[2].id == "opencode");
        CHECK(providers[0].id == "deepseek");
        CHECK(providers[0].model == "DeepSeek V4.1 Flash 1214");
        CHECK(providers[1].id == "claude");
        CHECK(providers[1].model == "Claude Sonnet 5.6");
        bool unknownProvider = false;
        try {
            (void)synthesis::authoringProvider("openai");
        } catch (const std::invalid_argument&) {
            unknownProvider = true;
        }
        CHECK(unknownProvider);

        const std::vector<synthesis::ChatMessage> chat{{"system", "system prompt"}, {"user", "make a fjord"}};
        const synthesis::HttpRequest opencodeReq = synthesis::buildAuthoringRequest("opencode", chat);
        CHECK(opencodeReq.url == "opencode:run");
        CHECK(opencodeReq.apiKeyEnv.empty());
        CHECK(synthesis::parseAuthoringResponse("opencode", "{\"a\":1}\n") == "{\"a\":1}\n");
        const synthesis::HttpRequest deepseekReq = synthesis::buildAuthoringRequest("deepseek", chat);
        CHECK(deepseekReq.url == "https://api.deepseek.com/chat/completions");
        CHECK(deepseekReq.apiKeyEnv == "DEEPSEEK_API_KEY");
        CHECK(deepseekReq.authHeader == "Authorization");
        CHECK(deepseekReq.authScheme == "Bearer ");
        CHECK(!contains(deepseekReq.body, "Bearer"));
        const auto deepseekBody = core::parseJson(deepseekReq.body);
        CHECK(deepseekBody.value.has_value());
        if (deepseekBody.value) {
            const core::Json* model = deepseekBody.value->find("model");
            const core::Json* messages = deepseekBody.value->find("messages");
            CHECK(model && model->isString() && model->asString() == "deepseek-flash");
            CHECK(messages && messages->isArray() && messages->asArray().size() == 2);
            if (messages && messages->isArray() && messages->asArray().size() == 2) {
                const core::Json* content = messages->asArray()[1].find("content");
                CHECK(content && content->isString() && content->asString() == "make a fjord");
            }
        }

        const synthesis::HttpRequest claudeReq = synthesis::buildAuthoringRequest("claude", chat);
        CHECK(claudeReq.url == "https://api.anthropic.com/v1/messages");
        CHECK(claudeReq.apiKeyEnv == "ANTHROPIC_API_KEY");
        CHECK(claudeReq.authHeader == "x-api-key");
        CHECK(claudeReq.authScheme.empty());
        bool hasAnthropicVersion = false;
        for (const auto& [name, value] : claudeReq.headers)
            hasAnthropicVersion = hasAnthropicVersion || (name == "anthropic-version" && value == "2023-06-01");
        CHECK(hasAnthropicVersion);
        const auto claudeBody = core::parseJson(claudeReq.body);
        CHECK(claudeBody.value.has_value());
        if (claudeBody.value) {
            const core::Json* model = claudeBody.value->find("model");
            const core::Json* system = claudeBody.value->find("system");
            const core::Json* messages = claudeBody.value->find("messages");
            CHECK(model && model->isString() && model->asString() == "claude-sonnet-5-6");
            CHECK(claudeBody.value->find("temperature") == nullptr);
            CHECK(claudeBody.value->find("output_config") != nullptr);
            CHECK(system && system->isString() && system->asString() == "system prompt");
            CHECK(messages && messages->isArray() && messages->asArray().size() == 1);
        }

        CHECK(synthesis::parseAuthoringResponse(
                  "deepseek", R"({"choices":[{"message":{"role":"assistant","content":"{\"a\":1}"}}]})") ==
              R"({"a":1})");
        CHECK(synthesis::parseAuthoringResponse(
                  "claude", R"({"content":[{"type":"text","text":"{\"b\":2}"}]})") == R"({"b":2})");
        bool badResponseThrew = false;
        try {
            (void)synthesis::parseAuthoringResponse("deepseek", R"({"error":{"message":"bad key"}})");
        } catch (const std::runtime_error&) {
            badResponseThrew = true;
        }
        CHECK(badResponseThrew);

        CHECK(synthesis::extractJsonObject("```json\n{\"a\":{\"b\":1}}\n```") == "{\"a\":{\"b\":1}}");
        CHECK(synthesis::extractJsonObject("no json here").empty());
        CHECK(synthesis::extractJsonObject("preface {\"s\":\"}\"} trailing") == "{\"s\":\"}\"}");

        const seed::Seed authoredBase = synthesis::generateSeed("undersea-cave", 3, 0);
        const std::string authoredCanonical = seed::canonicalJson(authoredBase);
        const std::string wrapped = "{\"seed\":" + authoredCanonical + ",\"provenance\":{\"provider\":\"x\"}}";
        const std::string normalized = synthesis::normalizeSeedCandidate(wrapped);
        const seed::LoadResult normalizedLoad = seed::loadSeedString(normalized);
        CHECK(normalizedLoad.ok());
        if (normalizedLoad.ok())
            CHECK(seed::seedId(*normalizedLoad.seed) == seed::seedId(authoredBase));

        std::vector<synthesis::HttpRequest> seen;
        const std::string validText = seed::prettyJson(authoredBase);
        auto fakeResponse = [](const std::string& content) {
            core::Json choice = core::Json::object();
            core::Json message = core::Json::object();
            message.asObject()["content"] = core::Json(content);
            choice.asObject()["message"] = std::move(message);
            core::Json choices = core::Json::array();
            choices.asArray().push_back(std::move(choice));
            core::Json body = core::Json::object();
            body.asObject()["choices"] = std::move(choices);
            return synthesis::HttpResponse{200, core::dumpJson(body, false)};
        };
        const synthesis::HttpTransport fakeTransport = [&](const synthesis::HttpRequest& request) {
            seen.push_back(request);
            if (seen.size() == 1)
                return fakeResponse("sorry, this is not valid JSON");
            if (seen.size() == 2)
                return fakeResponse("```json\n" + validText + "\n```");
            return fakeResponse(validText);
        };
        synthesis::AuthoringRequest authoringRequest;
        authoringRequest.prompt = "an underwater cave with rain";
        authoringRequest.provider = "deepseek";
        authoringRequest.seedNumber = 3;
        authoringRequest.variant = 0;
        authoringRequest.maxAttempts = 3;
        const synthesis::AuthoringResult result = synthesis::authorSeed(authoringRequest, fakeTransport);
        CHECK(result.provenance.attempts == 2);
        CHECK(result.provenance.repaired);
        CHECK(result.provenance.provider == "deepseek");
        CHECK(result.provenance.model == "DeepSeek V4.1 Flash 1214");
        CHECK(result.provenance.apiModel == "deepseek-flash");
        CHECK(result.provenance.prompt == authoringRequest.prompt);
        CHECK(seed::seedId(result.seed) == seed::seedId(authoredBase));
        CHECK(seen.size() == 2);
        if (seen.size() == 2) {
            CHECK(contains(seen[1].body, "Validation errors"));
            CHECK(contains(seen[1].body, "corrected complete JSON"));
        }

        const std::string provenanceText = synthesis::provenanceJson(result.provenance);
        const auto provenanceParsed = core::parseJson(provenanceText);
        CHECK(provenanceParsed.value.has_value());
        if (provenanceParsed.value) {
            const core::Json* schema = provenanceParsed.value->find("schema");
            const core::Json* provider = provenanceParsed.value->find("provider");
            const core::Json* model = provenanceParsed.value->find("model");
            const core::Json* prompt = provenanceParsed.value->find("prompt");
            const core::Json* seedIdField = provenanceParsed.value->find("seed_id");
            CHECK(schema && schema->isString() && schema->asString() == "seedlab.provenance");
            CHECK(provider && provider->isString() && provider->asString() == "deepseek");
            CHECK(model && model->isString() && model->asString() == "DeepSeek V4.1 Flash 1214");
            CHECK(prompt && prompt->isString() && prompt->asString() == authoringRequest.prompt);
            CHECK(seedIdField && seedIdField->isString() && seedIdField->asString() == seed::seedId(authoredBase));
        }

        // A legacy v11 seed from the model is rejected (generated seeds are v12) and can be repaired.
        seed::Seed legacy = authoredBase;
        legacy.version = 11;
        const std::string legacyText = seed::prettyJson(legacy);
        int legacyCalls = 0;
        const synthesis::HttpTransport legacyThenFixed = [&](const synthesis::HttpRequest&) {
            ++legacyCalls;
            return fakeResponse(legacyCalls == 1 ? legacyText : validText);
        };
        const synthesis::AuthoringResult repairedVersion = synthesis::authorSeed(authoringRequest, legacyThenFixed);
        CHECK(repairedVersion.provenance.attempts == 2);
        CHECK(seed::seedId(repairedVersion.seed) == seed::seedId(authoredBase));

        int badCalls = 0;
        const synthesis::HttpTransport alwaysInvalid = [&](const synthesis::HttpRequest&) {
            ++badCalls;
            return fakeResponse("{}");
        };
        bool exhausted = false;
        try {
            (void)synthesis::authorSeed(authoringRequest, alwaysInvalid);
        } catch (const std::runtime_error& error) {
            exhausted = contains(error.what(), "failed after 3 attempt(s)");
        }
        CHECK(exhausted);
        CHECK(badCalls == 3);

        synthesis::HttpRequest missingKeyRequest = synthesis::buildAuthoringRequest("deepseek", chat);
        missingKeyRequest.apiKeyEnv = "SEEDLAB_TEST_MISSING_API_KEY";
        bool missingKeyThrew = false;
        try {
            (void)synthesis::curlTransport(missingKeyRequest);
        } catch (const std::runtime_error& error) {
            missingKeyThrew = contains(error.what(), "SEEDLAB_TEST_MISSING_API_KEY");
        }
        CHECK(missingKeyThrew);
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d seed test(s) failed\n", failures);
        return 1;
    }
    std::cout << "seed tests passed (seed id " << id.substr(0, 16) << "...)\n";
    return 0;
}
