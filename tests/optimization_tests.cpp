#include "optimization/metrics.hpp"
#include "seed/seed.hpp"
#include "synthesis/explore.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <set>
#include <stdexcept>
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

core::Image solid(std::uint32_t width, std::uint32_t height, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    core::Image image;
    image.width = width;
    image.height = height;
    image.rgba.resize(static_cast<std::size_t>(width) * height * 4);
    for (std::size_t i = 0; i < image.rgba.size(); i += 4) {
        image.rgba[i + 0] = r;
        image.rgba[i + 1] = g;
        image.rgba[i + 2] = b;
        image.rgba[i + 3] = 255;
    }
    return image;
}

void testMetrics() {
    using namespace seedlab;
    const core::Image a = solid(4, 3, 100, 120, 140);
    const core::Image b = a;
    const auto identical = optimization::compareImages(a, b);
    CHECK(identical.identical);
    CHECK(identical.meanAbsError == 0.0);
    CHECK(identical.rmse == 0.0);
    CHECK(std::isinf(identical.psnrDb));
    CHECK(identical.ssim == 1.0);
    CHECK(identical.edgeMeanAbsError == 0.0);
    CHECK(identical.hash == optimization::imageHash(a));

    core::Image changed = a;
    changed.rgba[0] = 110; // one RGB sample changed by 10
    const auto diff = optimization::compareImages(a, changed);
    CHECK(!diff.identical);
    const double expectedMae = (10.0 / 255.0) / (4.0 * 3.0 * 3.0);
    CHECK(std::fabs(diff.meanAbsError - expectedMae) < 1e-12);
    const double expectedRmse = std::sqrt((10.0 / 255.0) * (10.0 / 255.0) / 36.0);
    CHECK(std::fabs(diff.rmse - expectedRmse) < 1e-12);
    CHECK(std::fabs(diff.psnrDb - 20.0 * std::log10(1.0 / expectedRmse)) < 1e-6);
    CHECK(diff.ssim < 1.0 && diff.ssim > 0.9);
    CHECK(diff.edgeMeanAbsError > 0.0 && diff.edgeMeanAbsError < 1.0);
    CHECK(diff.hash != identical.hash);

    // Structural/edge metrics are deterministic and capture a shifted sharp edge differently from a uniform tint.
    core::Image edgeRef = solid(16, 16, 0, 0, 0);
    for (std::uint32_t y = 0; y < 16; ++y)
        for (std::uint32_t x = 8; x < 16; ++x)
            for (int ch = 0; ch < 3; ++ch)
                edgeRef.rgba[(static_cast<std::size_t>(y) * 16 + x) * 4 + static_cast<std::size_t>(ch)] = 255;
    core::Image edgeShifted = edgeRef;
    for (std::uint32_t y = 0; y < 16; ++y) {
        edgeShifted.rgba[(static_cast<std::size_t>(y) * 16 + 7) * 4] = 255;
        edgeShifted.rgba[(static_cast<std::size_t>(y) * 16 + 7) * 4 + 1] = 255;
        edgeShifted.rgba[(static_cast<std::size_t>(y) * 16 + 7) * 4 + 2] = 255;
    }
    const auto edgeDiff = optimization::compareImages(edgeRef, edgeShifted);
    CHECK(edgeDiff.ssim < 1.0);
    CHECK(edgeDiff.edgeMeanAbsError > 0.0);
    const auto edgeRepeat = optimization::compareImages(edgeRef, edgeShifted);
    CHECK(edgeRepeat.ssim == edgeDiff.ssim);
    CHECK(edgeRepeat.edgeMeanAbsError == edgeDiff.edgeMeanAbsError);
    // A uniform tint keeps SSIM very high and edges unchanged; a shifted edge lowers SSIM and raises edge error.
    const auto tint = optimization::compareImages(a, solid(4, 3, 102, 122, 142));
    CHECK(tint.ssim > diff.ssim);
    CHECK(tint.edgeMeanAbsError == 0.0);
    CHECK(edgeDiff.edgeMeanAbsError > diff.edgeMeanAbsError);

    bool threw = false;
    try {
        (void)optimization::compareImages(a, solid(2, 2, 0, 0, 0));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);

    CHECK(optimization::dominates(2.0, 1.0, 3.0, 1.0));
    CHECK(optimization::dominates(2.0, 1.0, 2.0, 1.5));
    CHECK(!optimization::dominates(2.0, 1.0, 2.0, 1.0));
    CHECK(!optimization::dominates(3.0, 1.0, 2.0, 1.0));
    CHECK(!optimization::dominates(2.0, 1.5, 2.0, 1.0));
}

void testCandidates(const seed::Seed& base) {
    using namespace seedlab;
    const auto first = synthesis::generateCandidates(base, 8, 12345);
    const auto second = synthesis::generateCandidates(base, 8, 12345);
    CHECK(first.size() == 8);
    CHECK(second.size() == first.size());
    std::set<std::string> labels;
    std::set<std::string> mutations;
    bool valid = true;
    bool same = second.size() == first.size();
    for (std::size_t i = 0; i < first.size(); ++i) {
        const auto& c = first[i];
        labels.insert(c.label);
        mutations.insert(c.mutation);
        valid = valid && seed::validateSeed(c.seed).ok();
        valid = valid && c.seed.seed == base.seed;
        valid = valid && c.seed.execution.maxSteps >= 8 && c.seed.execution.maxSteps <= 1024;
        valid = valid && c.seed.execution.shadowSteps <= 128;
        valid = valid && c.seed.terrain.octaves >= 1 && c.seed.terrain.octaves <= 10;
        valid = valid && (c.seed.execution.samples == 1 || c.seed.execution.samples == 2 ||
                          c.seed.execution.samples == 4 || c.seed.execution.samples == 8);
        if (same) {
            same = c.label == second[i].label && c.mutation == second[i].mutation &&
                   seed::seedId(c.seed) == seed::seedId(second[i].seed);
        }
    }
    CHECK(valid);
    CHECK(same);
    CHECK(labels.size() == first.size());
    CHECK(mutations.size() == first.size());

    const auto different = synthesis::generateCandidates(base, 8, 54321);
    bool anyDifference = different.size() != first.size();
    for (std::size_t i = 0; i < std::min(different.size(), first.size()); ++i)
        anyDifference = anyDifference || different[i].mutation != first[i].mutation;
    CHECK(anyDifference);

    const auto small = synthesis::generateCandidates(base, 2, 7);
    CHECK(small.size() == 2);
    CHECK(small[0].mutation != small[1].mutation);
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
    testMetrics();
    testCandidates(*loaded.seed);
    if (failures != 0) {
        std::fprintf(stderr, "%d optimization test(s) failed\n", failures);
        return 1;
    }
    std::cout << "optimization tests passed\n";
    return 0;
}
