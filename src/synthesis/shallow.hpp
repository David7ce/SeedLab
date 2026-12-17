// Deterministic 2D linear shallow-water solver (staggered C-grid, fixed dt, periodic or closed walls).
// This is the CPU reference; shaders/shallow.slang mirrors the same step.
#pragma once

#include "seed/seed.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace seedlab::synthesis {

struct ShallowState {
    std::uint32_t grid = 0;
    std::vector<float> eta; // surface elevation perturbation from water.level (cell centers)
    std::vector<float> u;   // velocity on x-faces (between i and i+1)
    std::vector<float> v;   // velocity on z-faces (between j and j+1)
};

[[nodiscard]] std::uint32_t shallowGridSize(const seed::ShallowWaterParams& params);
[[nodiscard]] bool shallowIsPeriodic(const seed::ShallowWaterParams& params);
[[nodiscard]] ShallowState shallowInitialState(const seed::Seed& seed);
void shallowStep(const seed::ShallowWaterParams& params, const ShallowState& in, ShallowState& out);
[[nodiscard]] long long shallowTargetSteps(const seed::ShallowWaterParams& params, float time);
[[nodiscard]] std::shared_ptr<const ShallowState> shallowStateAt(const seed::Seed& seed, float time);

// Bilinear sample of elevation perturbation at world (x, z); outside closed domains returns 0.
[[nodiscard]] float shallowSampleEta(const seed::Seed& seed, const ShallowState& state, float x, float z);
[[nodiscard]] double shallowMassSum(const ShallowState& state);
[[nodiscard]] double shallowEnergy(const ShallowState& state, const seed::ShallowWaterParams& params);

} // namespace seedlab::synthesis
