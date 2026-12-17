// Deterministic parameter exploration: generates candidate seeds from a base seed.
#pragma once

#include "seed/seed.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace seedlab::synthesis {

struct Candidate {
    seed::Seed seed;
    std::string label;
    std::string mutation;
};

// Generates up to `count` distinct candidates by varying execution cost/quality knobs
// (march steps, shadow steps, terrain octaves, spatial AA samples). Reproducible for a given experimentSeed.
[[nodiscard]] std::vector<Candidate> generateCandidates(const seed::Seed& base, std::uint32_t count,
                                                        std::uint64_t experimentSeed);

} // namespace seedlab::synthesis
