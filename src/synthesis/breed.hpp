// Synthesis Engine phase 2c: deterministic mutation of world operations/geometry and crossover of two seeds.
// Every returned child survives a strict loader round trip; every change is listed in Candidate::changes.
#pragma once

#include "synthesis/explore.hpp"

#include <cstdint>
#include <vector>

namespace seedlab::synthesis {

inline constexpr std::uint32_t MAX_MUTATION_STEPS = 8;

// Up to `count` distinct children of `base`, each with `steps` (1..MAX_MUTATION_STEPS) world changes: one
// parameter of a world operation or geometry shape, or adding/duplicating/removing one of them.
[[nodiscard]] std::vector<Candidate> generateWorldMutations(const seed::Seed& base, std::uint32_t count,
                                                            std::uint64_t experimentSeed, std::uint32_t steps,
                                                            const AcceptSeed& accept = {});

// Up to `count` distinct children of two seeds. Coupled settings travel together (see docs/SYNTHESIS_ENGINE.md),
// so a child never equals a parent; `steps` (0..MAX_MUTATION_STEPS) world changes are applied afterwards.
[[nodiscard]] std::vector<Candidate> generateCrossoverCandidates(const seed::Seed& a, const seed::Seed& b,
                                                                 std::uint32_t count, std::uint64_t experimentSeed,
                                                                 std::uint32_t steps, const AcceptSeed& accept = {});

} // namespace seedlab::synthesis
