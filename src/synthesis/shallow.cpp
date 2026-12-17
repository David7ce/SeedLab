#include "synthesis/shallow.hpp"

#include "core/hash.hpp"
#include "core/math.hpp"

#include <algorithm>
#include <cmath>

namespace seedlab::synthesis {

namespace {

constexpr float GRAVITY = 9.81f;

int wrapIndex(int x, int n, bool periodic) {
    if (periodic) {
        x %= n;
        if (x < 0)
            x += n;
        return x;
    }
    return std::clamp(x, 0, n - 1);
}

int cellIndex(int x, int y, int n, bool periodic) {
    return wrapIndex(y, n, periodic) * n + wrapIndex(x, n, periodic);
}

} // namespace

std::uint32_t shallowGridSize(const seed::ShallowWaterParams& params) {
    return std::clamp(params.grid, 16u, 256u);
}

bool shallowIsPeriodic(const seed::ShallowWaterParams& params) { return params.boundary == "periodic"; }

ShallowState shallowInitialState(const seed::Seed& seed) {
    const auto& params = seed.water.shallow;
    const int n = static_cast<int>(shallowGridSize(params));
    const float domain = params.domainSize;
    const float dx = domain / static_cast<float>(n);
    const float half = domain * 0.5f;
    const std::uint32_t modes = 4;
    const float amplitudePerMode = params.initialAmplitude / static_cast<float>(modes);

    struct Mode {
        float kx, kz, phase;
    };
    Mode waveModes[modes]{};
    for (std::uint32_t m = 0; m < modes; ++m) {
        int nx = static_cast<int>(core::hash1(seed.seed + m * 0x9e3779b9u + 401u) * 8.0f) - 4;
        int nz = static_cast<int>(core::hash1(seed.seed + m * 0x85ebca6bu + 503u) * 8.0f) - 4;
        if (nx == 0)
            nx = 1;
        if (nz == 0)
            nz = 1;
        const float phase = core::hash1(seed.seed + m * 0xc2b2ae35u + 607u) * 2.0f * core::PI;
        waveModes[m] = {2.0f * core::PI * static_cast<float>(nx) / domain,
                        2.0f * core::PI * static_cast<float>(nz) / domain, phase};
    }

    ShallowState state;
    state.grid = static_cast<std::uint32_t>(n);
    state.eta.assign(static_cast<std::size_t>(n) * n, 0.0f);
    state.u.assign(static_cast<std::size_t>(n) * n, 0.0f);
    state.v.assign(static_cast<std::size_t>(n) * n, 0.0f);
    if (params.initialAmplitude == 0.0f)
        return state;

    for (int j = 0; j < n; ++j) {
        const float z = (static_cast<float>(j) + 0.5f) * dx - half;
        for (int i = 0; i < n; ++i) {
            const float x = (static_cast<float>(i) + 0.5f) * dx - half;
            float eta = 0.0f;
            for (std::uint32_t m = 0; m < modes; ++m) {
                const Mode& mode = waveModes[m];
                eta += amplitudePerMode * std::cos(mode.kx * x + mode.kz * z + mode.phase);
            }
            state.eta[static_cast<std::size_t>(j) * n + i] = eta;
        }
    }
    return state;
}

void shallowStep(const seed::ShallowWaterParams& params, const ShallowState& in, ShallowState& out) {
    const int n = static_cast<int>(in.grid);
    if (n <= 0)
        return;
    out.grid = in.grid;
    out.eta.resize(in.eta.size());
    out.u.resize(in.u.size());
    out.v.resize(in.v.size());
    const bool periodic = shallowIsPeriodic(params);
    const float dx = params.domainSize / static_cast<float>(n);
    const float dt = params.dt;
    const float depth = params.depth;
    const float drag = 1.0f - params.damping * dt;

    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const int c = cellIndex(i, j, n, periodic);
            const float eta = in.eta[static_cast<std::size_t>(c)];
            const float etaR = in.eta[static_cast<std::size_t>(cellIndex(i + 1, j, n, periodic))];
            const float etaU = in.eta[static_cast<std::size_t>(cellIndex(i, j + 1, n, periodic))];
            float u = drag * in.u[static_cast<std::size_t>(c)] - GRAVITY * dt * (etaR - eta) / dx;
            float v = drag * in.v[static_cast<std::size_t>(c)] - GRAVITY * dt * (etaU - eta) / dx;
            if (!periodic) {
                if (i == n - 1)
                    u = 0.0f;
                if (j == n - 1)
                    v = 0.0f;
            }
            const int idxL = cellIndex(i - 1, j, n, periodic);
            const int idxD = cellIndex(i, j - 1, n, periodic);
            float uLeft = drag * in.u[static_cast<std::size_t>(idxL)] -
                          GRAVITY * dt * (eta - in.eta[static_cast<std::size_t>(idxL)]) / dx;
            float vDown = drag * in.v[static_cast<std::size_t>(idxD)] -
                          GRAVITY * dt * (eta - in.eta[static_cast<std::size_t>(idxD)]) / dx;
            if (!periodic) {
                if (i == 0)
                    uLeft = 0.0f;
                if (j == 0)
                    vDown = 0.0f;
            }
            out.eta[static_cast<std::size_t>(c)] =
                eta - depth * dt * ((u - uLeft) / dx + (v - vDown) / dx);
            out.u[static_cast<std::size_t>(c)] = u;
            out.v[static_cast<std::size_t>(c)] = v;
        }
    }
}

long long shallowTargetSteps(const seed::ShallowWaterParams& params, float time) {
    if (!(params.dt > 0.0f) || time <= 0.0f)
        return 0;
    const double steps = std::floor(static_cast<double>(time) / static_cast<double>(params.dt) + 1e-4);
    return std::max(0LL, static_cast<long long>(steps));
}

std::shared_ptr<const ShallowState> shallowStateAt(const seed::Seed& seed, float time) {
    ShallowState a = shallowInitialState(seed);
    ShallowState b = a;
    const long long steps = shallowTargetSteps(seed.water.shallow, time);
    for (long long step = 0; step < steps; ++step) {
        shallowStep(seed.water.shallow, a, b);
        std::swap(a, b);
    }
    return std::make_shared<ShallowState>(std::move(a));
}

float shallowSampleEta(const seed::Seed& seed, const ShallowState& state, float x, float z) {
    const auto& params = seed.water.shallow;
    const int n = static_cast<int>(state.grid);
    if (n <= 0)
        return 0.0f;
    const float domain = params.domainSize;
    const float half = domain * 0.5f;
    const bool periodic = shallowIsPeriodic(params);
    if (!periodic) {
        if (x < params.centerX - half || x > params.centerX + half || z < params.centerZ - half ||
            z > params.centerZ + half)
            return 0.0f;
    }
    const float invDx = static_cast<float>(n) / domain;
    const float gx = (x - (params.centerX - half)) * invDx - 0.5f;
    const float gz = (z - (params.centerZ - half)) * invDx - 0.5f;
    const float fx0 = std::floor(gx);
    const float fz0 = std::floor(gz);
    const int i0 = static_cast<int>(fx0);
    const int j0 = static_cast<int>(fz0);
    const float fx = gx - fx0;
    const float fz = gz - fz0;
    const int iA = wrapIndex(i0, n, periodic);
    const int iB = wrapIndex(i0 + 1, n, periodic);
    const int jA = wrapIndex(j0, n, periodic);
    const int jB = wrapIndex(j0 + 1, n, periodic);
    const float e00 = state.eta[static_cast<std::size_t>(jA) * n + iA];
    const float e10 = state.eta[static_cast<std::size_t>(jA) * n + iB];
    const float e01 = state.eta[static_cast<std::size_t>(jB) * n + iA];
    const float e11 = state.eta[static_cast<std::size_t>(jB) * n + iB];
    return core::mix(core::mix(e00, e10, fx), core::mix(e01, e11, fx), fz);
}

double shallowMassSum(const ShallowState& state) {
    double sum = 0.0;
    for (float value : state.eta)
        sum += static_cast<double>(value);
    return sum;
}

double shallowEnergy(const ShallowState& state, const seed::ShallowWaterParams& params) {
    const double n = static_cast<double>(state.grid);
    const double dx = static_cast<double>(params.domainSize) / n;
    const double cellArea = dx * dx;
    double energy = 0.0;
    for (std::size_t i = 0; i < state.eta.size(); ++i) {
        const double eta = state.eta[i];
        const double u = state.u[i];
        const double v = state.v[i];
        energy += 0.5 * cellArea * (params.depth * (u * u + v * v) + 9.81 * eta * eta);
    }
    return energy;
}

} // namespace seedlab::synthesis
