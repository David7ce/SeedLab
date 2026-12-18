// Deterministic procedural world-motif generator: produces valid v12 seeds from a motif + seed number.
#pragma once

#include "seed/seed.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace seedlab::synthesis {

struct MotifInfo {
    std::string_view name;
    std::string_view description;
};

[[nodiscard]] const std::vector<MotifInfo>& motifs();
[[nodiscard]] bool isMotif(std::string_view name);
// variant 0 is the base sample; variant > 0 explores deterministic parameter variations of the same motif.
[[nodiscard]] seed::Seed generateSeed(std::string_view motif, std::uint32_t seedNumber, std::uint32_t variant = 0);

} // namespace seedlab::synthesis
