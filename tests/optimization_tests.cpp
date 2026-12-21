#include "optimization/metrics.hpp"
#include "seed/seed.hpp"
#include "synthesis/breed.hpp"
#include "synthesis/difference.hpp"
#include "synthesis/explore.hpp"
#include "synthesis/generate.hpp"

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

void testSynthesisMutationSpaces() {
    using namespace seedlab;
    const seed::Seed base = synthesis::generateSeed("volcanic-coast", 11, 0);
    CHECK(seed::validateSeed(base).ok());
    CHECK(synthesis::mutationSpaceName(synthesis::MutationSpace::Execution) == "execution");
    CHECK(synthesis::mutationSpaceName(synthesis::MutationSpace::Visual) == "visual");
    CHECK(synthesis::mutationSpaceName(synthesis::MutationSpace::Mixed) == "mixed");
    CHECK(synthesis::parseMutationSpace("visual") == synthesis::MutationSpace::Visual);
    CHECK(!synthesis::parseMutationSpace("cosmic").has_value());

    const auto execution = synthesis::generateMutationCandidates(base, 5, 777, synthesis::MutationSpace::Execution);
    const auto legacy = synthesis::generateCandidates(base, 5, 777);
    CHECK(execution.size() == legacy.size());
    for (std::size_t i = 0; i < execution.size() && i < legacy.size(); ++i) {
        CHECK(execution[i].label == legacy[i].label);
        CHECK(execution[i].mutation == legacy[i].mutation);
        CHECK(seed::seedId(execution[i].seed) == seed::seedId(legacy[i].seed));
    }

    const auto visual = synthesis::generateMutationCandidates(base, 6, 777, synthesis::MutationSpace::Visual);
    const auto visualAgain = synthesis::generateMutationCandidates(base, 6, 777, synthesis::MutationSpace::Visual);
    CHECK(visual.size() == 6);
    CHECK(visualAgain.size() == visual.size());
    std::set<std::string> visualMutations;
    bool visualValid = true;
    bool visualChanged = true;
    bool visualName = true;
    bool visualRepeat = true;
    const std::string baseId = seed::seedId(base);
    for (std::size_t i = 0; i < visual.size(); ++i) {
        visualMutations.insert(visual[i].mutation);
        visualValid = visualValid && seed::validateSeed(visual[i].seed).ok();
        visualChanged = visualChanged && seed::seedId(visual[i].seed) != baseId;
        visualName = visualName && visual[i].mutation.find('.') != std::string::npos &&
                     visual[i].mutation.find("max_steps=") == std::string::npos;
        if (i < visualAgain.size())
            visualRepeat = visualRepeat && visual[i].mutation == visualAgain[i].mutation &&
                           seed::seedId(visual[i].seed) == seed::seedId(visualAgain[i].seed);
    }
    CHECK(visualMutations.size() == visual.size());
    CHECK(visualValid);
    CHECK(visualChanged);
    CHECK(visualName);
    CHECK(visualRepeat);

    const auto mixed = synthesis::generateMutationCandidates(base, 6, 777, synthesis::MutationSpace::Mixed);
    const auto mixedAgain = synthesis::generateMutationCandidates(base, 6, 777, synthesis::MutationSpace::Mixed);
    CHECK(mixed.size() == 6);
    std::set<std::string> mixedMutations;
    bool mixedValid = true;
    bool mixedExec = false;
    bool mixedVisual = false;
    for (std::size_t i = 0; i < mixed.size(); ++i) {
        mixedMutations.insert(mixed[i].mutation);
        mixedValid = mixedValid && seed::validateSeed(mixed[i].seed).ok();
        mixedExec = mixedExec || mixed[i].mutation.rfind("max_steps=", 0) == 0;
        mixedVisual = mixedVisual || mixed[i].mutation.find('.') != std::string::npos;
        if (i < mixedAgain.size())
            mixedValid = mixedValid && mixed[i].mutation == mixedAgain[i].mutation;
    }
    CHECK(mixedMutations.size() == mixed.size());
    CHECK(mixedValid);
    CHECK(mixedExec);
    CHECK(mixedVisual);
}

bool strictRoundTrip(const seed::Seed& s) {
    const seed::LoadResult loaded = seed::loadSeedString(seed::prettyJson(s));
    return seed::validateSeed(s).ok() && loaded.ok() && seed::seedId(*loaded.seed) == seed::seedId(s);
}

bool sameChildren(const std::vector<synthesis::Candidate>& a, const std::vector<synthesis::Candidate>& b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].changes != b[i].changes || seed::canonicalJson(a[i].seed) != seed::canonicalJson(b[i].seed))
            return false;
    return true;
}

void testWorldMutations() {
    using synthesis::MutationSpace;
    CHECK(synthesis::parseMutationSpace("world") == MutationSpace::World);
    CHECK(synthesis::mutationSpaceName(MutationSpace::World) == "world");

    const seed::Seed base = synthesis::generateSeed("glacier", 5, 0); // ops and geometry
    const std::string baseText = seed::canonicalJson(base);
    bool valid = true, changed = true, exact = true;
    bool opParameter = false, opAdded = false, opRemoved = false, shapeParameter = false, shapeAdded = false,
         shapeRemoved = false;
    for (std::uint64_t experiment = 0; experiment < 40; ++experiment) {
        const auto children = synthesis::generateWorldMutations(base, 3, experiment, 2);
        CHECK(children.size() == 3);
        CHECK(sameChildren(children, synthesis::generateWorldMutations(base, 3, experiment, 2)));
        for (const synthesis::Candidate& child : children) {
            valid = valid && strictRoundTrip(child.seed);
            changed = changed && seed::canonicalJson(child.seed) != baseText;
            exact = exact && child.changes.size() == 2;
            for (const std::string& change : child.changes) {
                const bool op = change.rfind("world.operations[", 0) == 0;
                const bool shape = change.rfind("world.geometry[", 0) == 0;
                exact = exact && (op || shape);
                const bool added = change.find(" added:") != std::string::npos;
                const bool removed = change.find(" removed:") != std::string::npos;
                opAdded = opAdded || (op && added);
                opRemoved = opRemoved || (op && removed);
                opParameter = opParameter || (op && change.find(" -> ") != std::string::npos);
                shapeAdded = shapeAdded || (shape && added);
                shapeRemoved = shapeRemoved || (shape && removed);
                shapeParameter = shapeParameter || (shape && change.find(" -> ") != std::string::npos);
            }
            // Only the world section may differ from the parent.
            seed::Seed restored = child.seed;
            restored.world = base.world;
            exact = exact && seed::canonicalJson(restored) == baseText;
        }
    }
    CHECK(valid);
    CHECK(changed);
    CHECK(exact);
    CHECK(opParameter && opAdded && opRemoved);
    CHECK(shapeParameter && shapeAdded && shapeRemoved);
    CHECK(seed::canonicalJson(base) == baseText);
    CHECK(synthesis::generateWorldMutations(base, 2, 1, 0).empty());
    CHECK(synthesis::generateWorldMutations(base, 2, 1, synthesis::MAX_MUTATION_STEPS + 1).empty());
    CHECK(sameChildren(synthesis::generateMutationCandidates(base, 2, 9, MutationSpace::World),
                       synthesis::generateWorldMutations(base, 2, 9, 1)));
}

void testCrossover() {
    const std::filesystem::path seeds = std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds";
    const auto load = [&](const char* name) {
        const seed::LoadResult loaded = seed::loadSeedFile(seeds / name);
        CHECK(loaded.ok());
        return loaded.ok() ? *loaded.seed : seed::Seed{};
    };
    const seed::Seed isle = load("dna_isle.seed.json");
    const seed::Seed peaks = load("dna_peaks.seed.json");
    CHECK(isle.version == seed::VERSION && peaks.version == seed::VERSION);
    // Objects need shallow water, so a flat-water partner exercises the coupled water gene.
    seed::Seed objects = synthesis::generateSeed("volcanic-coast", 3, 0);
    seed::Seed flat = peaks;
    flat.water.model = "flat";

    const std::pair<seed::Seed, seed::Seed> pairs[] = {{isle, peaks}, {objects, flat}};
    for (const auto& [a, b] : pairs) {
        for (std::uint32_t steps : {0u, 2u}) {
            for (std::uint64_t experiment = 0; experiment < 10; ++experiment) {
                const auto children = synthesis::generateCrossoverCandidates(a, b, 4, experiment, steps);
                CHECK(children.size() == 4);
                CHECK(sameChildren(children,
                                   synthesis::generateCrossoverCandidates(a, b, 4, experiment, steps)));
                for (const synthesis::Candidate& child : children) {
                    CHECK(strictRoundTrip(child.seed));
                    CHECK(seed::seedId(child.seed) != seed::seedId(a));
                    CHECK(seed::seedId(child.seed) != seed::seedId(b));
                    CHECK(child.changes.size() >= 4u + steps);
                    // Coupled genes come whole from one parent.
                    CHECK((child.seed.seed == a.seed && child.seed.water.level == a.water.level) ||
                          (child.seed.seed == b.seed && child.seed.water.level == b.water.level));
                    CHECK(child.seed.objects.empty() || child.seed.water.model == "shallow");
                }
            }
        }
    }
    // Two identical parents have nothing to recombine.
    CHECK(synthesis::generateCrossoverCandidates(isle, isle, 2, 1, 0).empty());
    CHECK(synthesis::generateCrossoverCandidates(isle, peaks, 2, 1, synthesis::MAX_MUTATION_STEPS + 1).empty());
}

void testVisibleDifference() {
    const core::Image black = solid(4, 2, 0, 0, 0);
    CHECK(synthesis::visibleDifference(black, black) == 0.0);
    CHECK(synthesis::visibleDifference(black, solid(4, 2, 255, 255, 255)) == 1.0);
    // A faint tint does not count; one channel past the delta does.
    const auto delta = static_cast<std::uint8_t>(synthesis::PROBE_CHANNEL_DELTA);
    CHECK(synthesis::visibleDifference(black, solid(4, 2, delta, delta, delta)) == 0.0);
    CHECK(synthesis::visibleDifference(black, solid(4, 2, 0, delta + 1, 0)) == 1.0);
    core::Image half = black;
    for (std::size_t i = 0; i < half.rgba.size() / 2; i += 4)
        half.rgba[i] = 200;
    CHECK(synthesis::visibleDifference(black, half) == 0.5);
    bool threw = false;
    try {
        (void)synthesis::visibleDifference(black, solid(2, 2, 0, 0, 0));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);

    const std::filesystem::path seeds = std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds";
    const auto isle = seed::loadSeedFile(seeds / "dna_isle.seed.json");
    const auto peaks = seed::loadSeedFile(seeds / "dna_peaks.seed.json");
    CHECK(isle.ok() && peaks.ok());
    if (!isle.ok() || !peaks.ok())
        return;
    const core::Image probe = synthesis::probeImage(*isle.seed, 3.0f);
    CHECK(probe.width == synthesis::PROBE_WIDTH && probe.height == synthesis::PROBE_HEIGHT);
    CHECK(synthesis::visibleDifference(probe, synthesis::probeImage(*isle.seed, 3.0f)) == 0.0);
    CHECK(synthesis::visibleDifference(probe, synthesis::probeImage(*peaks.seed, 3.0f)) >
          synthesis::DEFAULT_MIN_DIFFERENCE_CROSSOVER);

    // A gate only filters the ungated stream: accepting everything changes nothing, rejecting the first draft
    // shifts the result by one, rejecting all yields nothing.
    const auto open = synthesis::generateCrossoverCandidates(*isle.seed, *peaks.seed, 4, 7, 2);
    CHECK(sameChildren(open, synthesis::generateCrossoverCandidates(*isle.seed, *peaks.seed, 4, 7, 2,
                                                                    [](const seed::Seed&) { return true; })));
    int calls = 0;
    const auto skipped = synthesis::generateCrossoverCandidates(*isle.seed, *peaks.seed, 3, 7, 2,
                                                                [&](const seed::Seed&) { return ++calls > 1; });
    CHECK(skipped.size() == 3 && open.size() == 4);
    for (std::size_t i = 0; i < skipped.size() && i + 1 < open.size(); ++i)
        CHECK(skipped[i].changes == open[i + 1].changes);
    CHECK(synthesis::generateCrossoverCandidates(*isle.seed, *peaks.seed, 2, 7, 1,
                                                 [](const seed::Seed&) { return false; })
              .empty());
    CHECK(synthesis::generateWorldMutations(*isle.seed, 2, 7, 1, [](const seed::Seed&) { return false; }).empty());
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
    testSynthesisMutationSpaces();
    testWorldMutations();
    testCrossover();
    testVisibleDifference();
    if (failures != 0) {
        std::fprintf(stderr, "%d optimization test(s) failed\n", failures);
        return 1;
    }
    std::cout << "optimization tests passed\n";
    return 0;
}
