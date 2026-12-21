#include "synthesis/explore.hpp"

#include "core/json.hpp"
#include "core/rng.hpp"
#include "synthesis/breed.hpp"

#include <algorithm>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace seedlab::synthesis {

namespace {

constexpr std::uint32_t MAX_STEPS[] = {48, 64, 80, 96, 112, 128, 160, 192};
constexpr std::uint32_t SHADOW_STEPS[] = {0, 4, 6, 8, 12, 16};
constexpr int OCTAVE_DELTA[] = {-1, 0, 0, 1};
constexpr std::uint32_t SAMPLES[] = {1, 2, 4, 8};

constexpr float FACTORS[] = {0.75f, 0.9f, 1.1f, 1.25f};
constexpr float SMALL_DELTAS[] = {-0.15f, -0.08f, 0.08f, 0.15f};
constexpr float WARP_DELTAS[] = {-0.2f, -0.1f, 0.1f, 0.2f};
constexpr float SUN_DELTAS[] = {-8.0f, -4.0f, 4.0f, 8.0f};
constexpr float AZIMUTH_DELTAS[] = {-20.0f, -10.0f, 10.0f, 20.0f};
constexpr float HALF_DELTAS[] = {-0.1f, -0.05f, 0.05f, 0.1f};

std::string mutationString(const char* name, float value) {
    return std::string(name) + "=" + core::formatFloat(value);
}

bool applyFactor(float& value, float low, float high, const char* name, core::Rng& rng, std::string& mutation) {
    const float old = value;
    const float next = std::clamp(old * FACTORS[rng.range(0, 3)], low, high);
    if (next == old)
        return false;
    value = next;
    mutation = mutationString(name, next);
    return true;
}

bool applyDelta(float& value, const float* deltas, float low, float high, const char* name, core::Rng& rng,
                std::string& mutation) {
    const float old = value;
    const float next = std::clamp(old + deltas[rng.range(0, 3)], low, high);
    if (next == old)
        return false;
    value = next;
    mutation = mutationString(name, next);
    return true;
}

// Applies one bounded, validated visual/semantic knob mutation. Returns false when clamping made it a no-op.
bool applyVisualMutation(seed::Seed& seed, int knob, core::Rng& rng, std::string& mutation) {
    switch (knob) {
    case 0:
        return applyFactor(seed.terrain.amplitude, 0.1f, 500.0f, "terrain.amplitude", rng, mutation);
    case 1:
        return applyFactor(seed.terrain.baseFrequency, 0.0001f, 1.0f, "terrain.base_frequency", rng, mutation);
    case 2:
        return applyDelta(seed.terrain.ridgeMix, SMALL_DELTAS, 0.0f, 1.0f, "terrain.ridge_mix", rng, mutation);
    case 3:
        return applyDelta(seed.terrain.warp, WARP_DELTAS, 0.0f, 2.0f, "terrain.warp", rng, mutation);
    case 4:
        return applyDelta(seed.sun.elevationDegrees, SUN_DELTAS, -10.0f, 90.0f, "sun.elevation_degrees", rng,
                          mutation);
    case 5: {
        const float old = seed.sun.azimuthDegrees;
        float next = old + AZIMUTH_DELTAS[rng.range(0, 3)];
        if (next < 0.0f)
            next += 360.0f;
        if (next >= 360.0f)
            next -= 360.0f;
        if (next == old)
            return false;
        seed.sun.azimuthDegrees = next;
        mutation = mutationString("sun.azimuth_degrees", next);
        return true;
    }
    case 6:
        return applyFactor(seed.sun.intensity, 0.0f, 20.0f, "sun.intensity", rng, mutation);
    case 7:
        return applyFactor(seed.atmosphere.fogDensity, 0.0f, 0.2f, "atmosphere.fog_density", rng, mutation);
    case 8:
        return applyDelta(seed.atmosphere.fogHeightFalloff, HALF_DELTAS, 0.0f, 1.0f,
                          "atmosphere.fog_height_falloff", rng, mutation);
    case 9:
        return applyDelta(seed.atmosphere.ambient, HALF_DELTAS, 0.0f, 2.0f, "atmosphere.ambient", rng, mutation);
    case 10:
        return applyFactor(seed.atmosphere.exposure, 0.05f, 10.0f, "atmosphere.exposure", rng, mutation);
    case 11:
        return applyDelta(seed.clouds.coverage, SMALL_DELTAS, 0.0f, 1.0f, "clouds.coverage", rng, mutation);
    case 12:
        return applyDelta(seed.clouds.opacity, HALF_DELTAS, 0.0f, 1.0f, "clouds.opacity", rng, mutation);
    case 13:
        return applyFactor(seed.water.spectral.amplitude, 0.0f, 20.0f, "water.spectral.amplitude", rng,
                           mutation);
    case 14:
        return applyFactor(seed.water.shallow.initialAmplitude, 0.0f, 10.0f, "water.shallow.initial_amplitude",
                           rng, mutation);
    default:
        return false;
    }
}

std::vector<int> visualKnobs(const seed::Seed& base) {
    std::vector<int> knobs = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10};
    if (base.clouds.enabled) {
        knobs.push_back(11);
        knobs.push_back(12);
    }
    if (base.water.model == "spectral")
        knobs.push_back(13);
    if (base.version >= 5 && base.water.model == "shallow")
        knobs.push_back(14);
    return knobs;
}

void pushCandidate(std::vector<Candidate>& candidates, seed::Seed seed, std::string mutation) {
    Candidate candidate;
    candidate.seed = std::move(seed);
    const int index = static_cast<int>(candidates.size());
    candidate.label = "candidate-" + std::string(index < 10 ? "0" : "") + std::to_string(index);
    candidate.mutation = std::move(mutation);
    candidates.push_back(std::move(candidate));
}

} // namespace

std::vector<Candidate> generateCandidates(const seed::Seed& base, std::uint32_t count,
                                          std::uint64_t experimentSeed) {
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

        seed::Seed candidateSeed = base;
        candidateSeed.execution.maxSteps = maxSteps;
        candidateSeed.execution.shadowSteps = shadowSteps;
        candidateSeed.terrain.octaves = static_cast<std::uint32_t>(octaves);
        candidateSeed.execution.samples = samples;
        const std::string mutation = "max_steps=" + std::to_string(maxSteps) +
                                     " shadow_steps=" + std::to_string(shadowSteps) +
                                     " octaves=" + std::to_string(octaves) + " samples=" + std::to_string(samples);
        pushCandidate(candidates, std::move(candidateSeed), mutation);
    }
    return candidates;
}

std::string_view mutationSpaceName(MutationSpace space) {
    switch (space) {
    case MutationSpace::Execution:
        return "execution";
    case MutationSpace::Visual:
        return "visual";
    case MutationSpace::Mixed:
        return "mixed";
    case MutationSpace::World:
        return "world";
    }
    return "unknown";
}

std::optional<MutationSpace> parseMutationSpace(std::string_view name) {
    if (name == "execution")
        return MutationSpace::Execution;
    if (name == "visual")
        return MutationSpace::Visual;
    if (name == "mixed")
        return MutationSpace::Mixed;
    if (name == "world")
        return MutationSpace::World;
    return std::nullopt;
}

std::vector<Candidate> generateMutationCandidates(const seed::Seed& base, std::uint32_t count,
                                                  std::uint64_t experimentSeed, MutationSpace space,
                                                  std::uint32_t worldSteps, const AcceptSeed& accept) {
    if (space == MutationSpace::Execution)
        return generateCandidates(base, count, experimentSeed);
    if (space == MutationSpace::World)
        return generateWorldMutations(base, count, experimentSeed, worldSteps, accept);

    core::Rng rng(experimentSeed);
    const std::vector<int> knobs = visualKnobs(base);
    std::vector<Candidate> candidates;
    std::set<std::string> seen;
    candidates.reserve(count);
    const std::uint32_t maxAttempts = count * 128u + 64u;
    for (std::uint32_t attempt = 0; attempt < maxAttempts && candidates.size() < count; ++attempt) {
        const bool visual = space == MutationSpace::Visual || (attempt & 1u) != 0u;
        seed::Seed candidateSeed = base;
        std::string mutation;
        if (visual) {
            const int knob = knobs[rng.range(0, static_cast<std::uint32_t>(knobs.size() - 1))];
            if (!applyVisualMutation(candidateSeed, knob, rng, mutation))
                continue;
        } else {
            // Same sampling pools as the legacy execution proposer.
            const std::uint32_t maxSteps =
                MAX_STEPS[rng.range(0, static_cast<std::uint32_t>(std::size(MAX_STEPS) - 1))];
            const std::uint32_t shadowSteps =
                SHADOW_STEPS[rng.range(0, static_cast<std::uint32_t>(std::size(SHADOW_STEPS) - 1))];
            const int delta = OCTAVE_DELTA[rng.range(0, static_cast<std::uint32_t>(std::size(OCTAVE_DELTA) - 1))];
            const int octaves = std::clamp(static_cast<int>(base.terrain.octaves) + delta, 2, 10);
            const std::uint32_t samples = SAMPLES[rng.range(0, static_cast<std::uint32_t>(std::size(SAMPLES) - 1))];
            candidateSeed.execution.maxSteps = maxSteps;
            candidateSeed.execution.shadowSteps = shadowSteps;
            candidateSeed.terrain.octaves = static_cast<std::uint32_t>(octaves);
            candidateSeed.execution.samples = samples;
            mutation = "max_steps=" + std::to_string(maxSteps) + " shadow_steps=" + std::to_string(shadowSteps) +
                       " octaves=" + std::to_string(octaves) + " samples=" + std::to_string(samples);
        }
        if (!seen.insert(mutation).second)
            continue;
        pushCandidate(candidates, std::move(candidateSeed), std::move(mutation));
    }
    return candidates;
}

} // namespace seedlab::synthesis
