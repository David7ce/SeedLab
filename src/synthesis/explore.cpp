#include "synthesis/explore.hpp"

#include "core/rng.hpp"

#include <algorithm>
#include <set>
#include <tuple>

namespace seedlab::synthesis {

std::vector<Candidate> generateCandidates(const seed::Seed& base, std::uint32_t count, std::uint64_t experimentSeed) {
    constexpr std::uint32_t MAX_STEPS[] = {48, 64, 80, 96, 112, 128, 160, 192};
    constexpr std::uint32_t SHADOW_STEPS[] = {0, 4, 6, 8, 12, 16};
    constexpr int OCTAVE_DELTA[] = {-1, 0, 0, 1};
    constexpr std::uint32_t SAMPLES[] = {1, 2, 4, 8};

    core::Rng rng(experimentSeed);
    std::vector<Candidate> candidates;
    std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>> seen;
    candidates.reserve(count);

    const std::uint32_t maxAttempts = count * 128u + 64u;
    for (std::uint32_t attempt = 0; attempt < maxAttempts && candidates.size() < count; ++attempt) {
        const std::uint32_t maxSteps = MAX_STEPS[rng.range(0, static_cast<std::uint32_t>(std::size(MAX_STEPS) - 1))];
        const std::uint32_t shadowSteps =
            SHADOW_STEPS[rng.range(0, static_cast<std::uint32_t>(std::size(SHADOW_STEPS) - 1))];
        const int delta = OCTAVE_DELTA[rng.range(0, static_cast<std::uint32_t>(std::size(OCTAVE_DELTA) - 1))];
        const int octaves = std::clamp(static_cast<int>(base.terrain.octaves) + delta, 2, 10);
        const std::uint32_t samples = SAMPLES[rng.range(0, static_cast<std::uint32_t>(std::size(SAMPLES) - 1))];
        const auto key = std::make_tuple(maxSteps, shadowSteps, static_cast<std::uint32_t>(octaves), samples);
        if (!seen.insert(key).second)
            continue;

        Candidate candidate;
        candidate.seed = base;
        candidate.seed.execution.maxSteps = maxSteps;
        candidate.seed.execution.shadowSteps = shadowSteps;
        candidate.seed.terrain.octaves = static_cast<std::uint32_t>(octaves);
        candidate.seed.execution.samples = samples;
        const int index = static_cast<int>(candidates.size());
        candidate.label = "candidate-" + std::string(index < 10 ? "0" : "") + std::to_string(index);
        candidate.mutation = "max_steps=" + std::to_string(maxSteps) + " shadow_steps=" + std::to_string(shadowSteps) +
                             " octaves=" + std::to_string(octaves) + " samples=" + std::to_string(samples);
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

} // namespace seedlab::synthesis
