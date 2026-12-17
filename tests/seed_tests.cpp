#include "seed/seed.hpp"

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
    CHECK(base.version == seed::VERSION);
    CHECK(base.version == 2);
    CHECK(base.execution.samples == 4);
    CHECK(base.domain == "landscape");
    CHECK(seed::canonicalJson(base).size() > 200);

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
        CHECK(replaceOnce(text, "\"version\":2", "\"version\":3"));
        expectInvalid("version", text, "version");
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

    if (failures != 0) {
        std::fprintf(stderr, "%d seed test(s) failed\n", failures);
        return 1;
    }
    std::cout << "seed tests passed (seed id " << id.substr(0, 16) << "...)\n";
    return 0;
}
