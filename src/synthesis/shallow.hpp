// Deterministic 2D linear shallow-water solver (staggered C-grid, fixed dt, periodic or closed walls),
// extended in seed v6 with unified effective fields (gravity/wind/E/B) and charged falling objects
// that produce zero-mean splash perturbations. CPU reference; shaders mirror the same steps.
#pragma once

#include "core/math.hpp"
#include "seed/seed.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace seedlab::synthesis {

struct ObjectState {
    core::Vec3 position{};
    core::Vec3 velocity{};
    float radius = 1.0f;
    float mass = 1.0f;
    float charge = 1.0f;
    float active = 0.0f; // 1 while falling, 0 after impact
    float splash = 0.0f; // nonzero for exactly one step at impact (zero-mean kernel amplitude)
};

struct ShallowState {
    std::uint32_t grid = 0;
    std::vector<float> eta; // surface elevation perturbation from water.level (cell centers)
    std::vector<float> u;   // velocity on x-faces (between i and i+1)
    std::vector<float> v;   // velocity on z-faces (between j and j+1)
    std::vector<float> height;   // v11 erosion terrain height delta (world units, cell centers)
    std::vector<float> sediment; // v11 suspended sediment equivalent height (world units, cell centers)
    std::vector<ObjectState> objects;
};

[[nodiscard]] std::uint32_t shallowGridSize(const seed::ShallowWaterParams& params);
[[nodiscard]] bool shallowIsPeriodic(const seed::ShallowWaterParams& params);
[[nodiscard]] ShallowState shallowInitialState(const seed::Seed& seed);
// Water-only step (no v6 forcing/objects); default gravity preserves legacy 9.81 behavior.
void shallowStep(const seed::ShallowWaterParams& params, const ShallowState& in, ShallowState& out,
                 float gravity = 9.81f);
// Full v6 step: objects first (fields + pairwise Coulomb + water impact), then water with field forcing + splash.
void simulationStep(const seed::Seed& seed, const ShallowState& in, ShallowState& out, long long stepIndex);
[[nodiscard]] long long shallowTargetSteps(const seed::ShallowWaterParams& params, float time);
[[nodiscard]] std::shared_ptr<const ShallowState> shallowStateAt(const seed::Seed& seed, float time);

// Bilinear sample of elevation perturbation at world (x, z); outside closed domains returns 0.
[[nodiscard]] float shallowSampleEta(const seed::Seed& seed, const ShallowState& state, float x, float z);
// Bilinear sample of the v11 erosion height delta at world (x, z); outside closed domains returns 0.
[[nodiscard]] float shallowSampleHeight(const seed::Seed& seed, const ShallowState& state, float x, float z);
[[nodiscard]] double shallowMassSum(const ShallowState& state);
[[nodiscard]] double shallowEnergy(const ShallowState& state, const seed::ShallowWaterParams& params);

} // namespace seedlab::synthesis
