// Cheap deterministic measure of how different two seeds look: a low-resolution CPU reference render of each and
// the fraction of pixels that changed clearly. Backend independent, so it can gate proposals.
#pragma once

#include "core/image.hpp"
#include "seed/seed.hpp"

#include <cstdint>

namespace seedlab::synthesis {

inline constexpr std::uint32_t PROBE_WIDTH = 96;
inline constexpr std::uint32_t PROBE_HEIGHT = 54;
inline constexpr std::uint32_t PROBE_SAMPLES = 1;
// A pixel counts as changed when any RGB channel differs by more than this (of 255). Lower values count faint
// whole-frame tints that look identical.
inline constexpr int PROBE_CHANNEL_DELTA = 24;
// Measured thresholds, see docs/SYNTHESIS_ENGINE.md.
inline constexpr double DEFAULT_MIN_DIFFERENCE_WORLD = 0.003;    // something visibly changed
inline constexpr double DEFAULT_MIN_DIFFERENCE_CROSSOVER = 0.05; // looks like a different world

[[nodiscard]] core::Image probeImage(const seed::Seed& seed, float time);

// Fraction of changed pixels in [0, 1]. Throws std::invalid_argument if the images differ in size or are empty.
[[nodiscard]] double visibleDifference(const core::Image& a, const core::Image& b);

} // namespace seedlab::synthesis
