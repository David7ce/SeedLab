// Deterministic parameter exploration: generates candidate seeds from a base seed.
#pragma once

#include "seed/seed.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace seedlab::synthesis {

struct Candidate {
    seed::Seed seed;
    std::string label;
    std::string mutation;
    std::vector<std::string> changes; // exact change list (world mutations and crossover only)
};

// Optional gate for proposed children, called once per valid unique draft. Rejected drafts are redrawn from the
// same stream, so the result is the first `count` accepted drafts of the ungated sequence.
using AcceptSeed = std::function<bool(const seed::Seed&)>;

// Generates up to `count` distinct candidates by varying execution cost/quality knobs
// (march steps, shadow steps, terrain octaves, spatial AA samples). Reproducible for a given experimentSeed.
// This is also the legacy execution space used by `experiment`; it stays unchanged.
[[nodiscard]] std::vector<Candidate> generateCandidates(const seed::Seed& base, std::uint32_t count,
                                                        std::uint64_t experimentSeed);

enum class MutationSpace {
    Execution, // legacy 4 execution knobs (generateCandidates)
    Visual,    // single-knob mutations of terrain/sun/atmosphere (+ clouds/water knobs when applicable)
    Mixed,     // alternating execution and visual mutation attempts
    World,     // world operations and geometry (phase 2c, breed.hpp)
};

[[nodiscard]] std::string_view mutationSpaceName(MutationSpace space);
[[nodiscard]] std::optional<MutationSpace> parseMutationSpace(std::string_view name);

// Synthesis-phase mutation generator. Execution delegates to generateCandidates so D39 behavior is unchanged;
// World applies `worldSteps` changes per candidate (generateWorldMutations). Visual/Mixed sample bounded, deterministic mutations (no-op/clamped-away draws are rejected) with
// human-readable mutation strings such as `sun.elevation_degrees=28`.
[[nodiscard]] std::vector<Candidate> generateMutationCandidates(const seed::Seed& base, std::uint32_t count,
                                                                std::uint64_t experimentSeed, MutationSpace space,
                                                                std::uint32_t worldSteps = 1,
                                                                const AcceptSeed& accept = {}); // World only

} // namespace seedlab::synthesis
