// Deterministic 2D linear shallow-water solver (staggered C-grid, fixed dt, periodic or closed walls),
// extended in seed v6 with unified effective fields (gravity/wind/E/B) and charged falling objects
// that produce zero-mean splash perturbations. CPU reference; shaders mirror the same steps.
#include "synthesis/shallow.hpp"

#include "core/hash.hpp"
#include "core/math.hpp"

#include <algorithm>
#include <cmath>

namespace seedlab::synthesis {

namespace {

constexpr float COULOMB_K = 1.0f; // stylized interaction constant in the unified field model
constexpr float TWO_PI = 2.0f * 3.14159265358979323846f;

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

float sampleGridField(const seed::ShallowWaterParams& params, const ShallowState& state,
                      const std::vector<float>& field, float x, float z) {
    const int n = static_cast<int>(state.grid);
    if (n <= 0 || field.empty())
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
    const float e00 = field[static_cast<std::size_t>(jA) * n + iA];
    const float e10 = field[static_cast<std::size_t>(jA) * n + iB];
    const float e01 = field[static_cast<std::size_t>(jB) * n + iA];
    const float e11 = field[static_cast<std::size_t>(jB) * n + iB];
    return core::mix(core::mix(e00, e10, fx), core::mix(e01, e11, fx), fz);
}

float sampleEtaGrid(const seed::ShallowWaterParams& params, const ShallowState& state, float x, float z) {
    return sampleGridField(params, state, state.eta, x, z);
}

// Non-uniform wind stress: an integer 2D mode over the domain is seamless for periodic boundaries,
// so its divergence generates surface waves while the scheme keeps total mass conserved.
float windModulation(float x, float z, float leftX, float leftZ, float domain) {
    return 0.5f + 0.5f * std::sin(TWO_PI * (2.0f * (x - leftX) / domain + (z - leftZ) / domain));
}

void updateObjects(const seed::Seed& seed, const ShallowState& in, ShallowState& out, float time) {
    out.objects = in.objects;
    const std::size_t count = in.objects.size();
    if (count == 0)
        return;
    const seed::FieldParams& f = seed.fields;
    const seed::ShallowWaterParams& sp = seed.water.shallow;
    const float dt = sp.dt;
    const float gust = 1.0f + f.windGust * std::sin(TWO_PI * time / f.windPeriod);
    const core::Vec3 windEff = f.wind * gust;
    for (std::size_t i = 0; i < count; ++i) {
        const ObjectState& src = in.objects[i];
        ObjectState dst = src;
        dst.splash = 0.0f;
        if (src.active < 0.5f) {
            out.objects[i] = dst;
            continue;
        }
        core::Vec3 accel{0.0f, -f.gravity, 0.0f};
        accel = accel + (windEff - src.velocity) * f.objectDrag;
        const core::Vec3 lorentz = f.electric + core::cross(src.velocity, f.magnetic);
        accel = accel + lorentz * (src.charge / src.mass);
        for (std::size_t j = 0; j < count; ++j) {
            if (j == i || in.objects[j].active < 0.5f)
                continue;
            const core::Vec3 diff = src.position - in.objects[j].position;
            const float soft = src.radius + in.objects[j].radius + 0.5f;
            const float r2 = core::dot(diff, diff) + soft * soft;
            const float inv = 1.0f / (r2 * std::sqrt(r2));
            accel = accel + diff * (COULOMB_K * src.charge * in.objects[j].charge * inv / src.mass);
        }
        const core::Vec3 vNew = src.velocity + accel * dt;
        const core::Vec3 pNew = src.position + vNew * dt;
        const float surface = seed.water.level + sampleEtaGrid(sp, in, pNew.x, pNew.z);
        if (pNew.y - src.radius <= surface) {
            const float speedH = std::sqrt(vNew.x * vNew.x + vNew.z * vNew.z);
            const float impact = std::max(0.0f, -vNew.y) + 0.25f * speedH;
            dst.position = {pNew.x, surface + src.radius, pNew.z};
            dst.velocity = {0.0f, 0.0f, 0.0f};
            dst.active = 0.0f;
            dst.splash = std::clamp(src.mass * impact * 0.12f, 0.0f, 8.0f);
        } else {
            dst.position = pNew;
            dst.velocity = vNew;
            dst.active = 1.0f;
        }
        out.objects[i] = dst;
    }
}

void gridStep(const seed::ShallowWaterParams& params, const ShallowState& in, ShallowState& out, float gravity,
              const seed::FieldParams* fields, float time, float rainRate = 0.0f,
              const seed::ErosionParams* erosion = nullptr) {
    const int n = static_cast<int>(in.grid);
    if (n <= 0)
        return;
    out.grid = in.grid;
    out.eta.resize(in.eta.size());
    out.u.resize(in.u.size());
    out.v.resize(in.v.size());
    out.height.resize(in.eta.size());
    out.sediment.resize(in.eta.size());
    const bool erosionActive = erosion && erosion->enabled && erosion->capacity > 0.0f &&
                               erosion->maxDelta > 0.0f && (erosion->erodeRate > 0.0f || erosion->depositRate > 0.0f);
    const bool periodic = shallowIsPeriodic(params);
    const float dx = params.domainSize / static_cast<float>(n);
    const float dt = params.dt;
    const float depth = params.depth;
    const float drag = 1.0f - params.damping * dt;
    const float leftX = params.centerX - params.domainSize * 0.5f;
    const float leftZ = params.centerZ - params.domainSize * 0.5f;

    float windX = 0.0f, windZ = 0.0f, electricX = 0.0f, electricZ = 0.0f;
    float windCoupling = 0.0f, electricCoupling = 0.0f, gust = 1.0f;
    bool forcing = false;
    if (fields) {
        windCoupling = fields->waterWindCoupling;
        electricCoupling = fields->waterElectricCoupling;
        forcing = windCoupling != 0.0f || electricCoupling != 0.0f;
        if (forcing) {
            gust = 1.0f + fields->windGust * std::sin(TWO_PI * time / fields->windPeriod);
            windX = fields->wind.x * gust;
            windZ = fields->wind.z * gust;
            electricX = fields->electric.x;
            electricZ = fields->electric.z;
        }
    }
    const float domain = params.domainSize;
    const auto applyForcing = [&](float& velocity, float x, float z, bool xFace) {
        if (!forcing)
            return;
        const float coupling = xFace ? windX : windZ;
        const float electric = xFace ? electricX : electricZ;
        const float mod = windModulation(x, z, leftX, leftZ, domain);
        velocity += dt * (windCoupling * (coupling * mod - velocity) + electricCoupling * electric);
    };
    const bool hasSplash = fields != nullptr && !out.objects.empty();

    for (int j = 0; j < n; ++j) {
        const float zCenter = leftZ + (static_cast<float>(j) + 0.5f) * dx;
        for (int i = 0; i < n; ++i) {
            const float xCenter = leftX + (static_cast<float>(i) + 0.5f) * dx;
            const int c = cellIndex(i, j, n, periodic);
            const int idxL = cellIndex(i - 1, j, n, periodic);
            const int idxD = cellIndex(i, j - 1, n, periodic);
            const int idxR = cellIndex(i + 1, j, n, periodic);
            const int idxU = cellIndex(i, j + 1, n, periodic);
            const bool erosionOn = erosionActive && !in.height.empty();
            float hC = 0.0f, hE = 0.0f, hW = 0.0f, hN = 0.0f, hS = 0.0f;
            if (erosionOn) {
                hC = in.height[static_cast<std::size_t>(c)];
                hE = in.height[static_cast<std::size_t>(idxR)];
                hW = in.height[static_cast<std::size_t>(idxL)];
                hN = in.height[static_cast<std::size_t>(idxU)];
                hS = in.height[static_cast<std::size_t>(idxD)];
            }
            const float eta = in.eta[static_cast<std::size_t>(c)];
            const float etaR = in.eta[static_cast<std::size_t>(idxR)];
            const float etaU = in.eta[static_cast<std::size_t>(idxU)];
            float dER = etaR - eta;
            float dEU = etaU - eta;
            if (erosionOn) {
                dER = (etaR + hE) - (eta + hC);
                dEU = (etaU + hN) - (eta + hC);
            }
            float u = drag * in.u[static_cast<std::size_t>(c)] - gravity * dt * dER / dx;
            float v = drag * in.v[static_cast<std::size_t>(c)] - gravity * dt * dEU / dx;
            applyForcing(u, leftX + (static_cast<float>(i) + 1.0f) * dx, zCenter, true);
            applyForcing(v, xCenter, leftZ + (static_cast<float>(j) + 1.0f) * dx, false);
            if (!periodic) {
                if (i == n - 1)
                    u = 0.0f;
                if (j == n - 1)
                    v = 0.0f;
            }
            float dEL = eta - in.eta[static_cast<std::size_t>(idxL)];
            float dED = eta - in.eta[static_cast<std::size_t>(idxD)];
            if (erosionOn) {
                dEL = (eta + hC) - (in.eta[static_cast<std::size_t>(idxL)] + hW);
                dED = (eta + hC) - (in.eta[static_cast<std::size_t>(idxD)] + hS);
            }
            float uLeft = drag * in.u[static_cast<std::size_t>(idxL)] - gravity * dt * dEL / dx;
            float vDown = drag * in.v[static_cast<std::size_t>(idxD)] - gravity * dt * dED / dx;
            applyForcing(uLeft, leftX + static_cast<float>(i) * dx, zCenter, true);
            applyForcing(vDown, xCenter, leftZ + static_cast<float>(j) * dx, false);
            if (!periodic) {
                if (i == 0)
                    uLeft = 0.0f;
                if (j == 0)
                    vDown = 0.0f;
            }
            float etaNew = eta - depth * dt * ((u - uLeft) / dx + (v - vDown) / dx);
            if (rainRate != 0.0f)
                etaNew += rainRate * dt;
            if (hasSplash) {
                const float wx = xCenter;
                const float wz = zCenter;
                for (const ObjectState& object : out.objects) {
                    if (object.splash == 0.0f)
                        continue;
                    const float sigma = std::max(object.radius * 1.5f, 1.5f * dx);
                    const float ddx = wx - object.position.x;
                    const float ddz = wz - object.position.z;
                    const float q = (ddx * ddx + ddz * ddz) / (sigma * sigma);
                    const float profile = std::exp(-q) - 0.5f * std::exp(-0.5f * q);
                    etaNew += object.splash * profile;
                }
            }
            out.eta[static_cast<std::size_t>(c)] = etaNew;
            out.u[static_cast<std::size_t>(c)] = u;
            out.v[static_cast<std::size_t>(c)] = v;
            float hgt = in.height.empty() ? 0.0f : in.height[static_cast<std::size_t>(c)];
            float sed = in.sediment.empty() ? 0.0f : in.sediment[static_cast<std::size_t>(c)];
            if (erosionActive) {
                // Conservative explicit upwind sediment advection using shared face velocities from the input state.
                const float sedE = in.sediment.empty() ? 0.0f : in.sediment[static_cast<std::size_t>(idxR)];
                const float sedW = in.sediment.empty() ? 0.0f : in.sediment[static_cast<std::size_t>(idxL)];
                const float sedN = in.sediment.empty() ? 0.0f : in.sediment[static_cast<std::size_t>(idxU)];
                const float sedS = in.sediment.empty() ? 0.0f : in.sediment[static_cast<std::size_t>(idxD)];
                float uEastFace = in.u[static_cast<std::size_t>(c)];
                if (!periodic && i == n - 1)
                    uEastFace = 0.0f;
                float uWestFace = in.u[static_cast<std::size_t>(idxL)];
                if (!periodic && i == 0)
                    uWestFace = 0.0f;
                float vNorthFace = in.v[static_cast<std::size_t>(c)];
                if (!periodic && j == n - 1)
                    vNorthFace = 0.0f;
                float vSouthFace = in.v[static_cast<std::size_t>(idxD)];
                if (!periodic && j == 0)
                    vSouthFace = 0.0f;
                const float fE = uEastFace * (uEastFace >= 0.0f ? sed : sedE);
                const float fW = uWestFace * (uWestFace >= 0.0f ? sedW : sed);
                const float fN = vNorthFace * (vNorthFace >= 0.0f ? sed : sedN);
                const float fS = vSouthFace * (vSouthFace >= 0.0f ? sedS : sed);
                sed = std::max(sed + (dt / dx) * ((fW - fE) + (fS - fN)), 0.0f);
                const float waterDepth = std::max(depth + etaNew, 0.0f);
                const float speed = std::sqrt(u * u + v * v);
                const float bedSlope =
                    std::sqrt((hE - hW) * (hE - hW) + (hN - hS) * (hN - hS)) / (2.0f * dx);
                const float cap = erosion->capacity * speed * waterDepth * (1.0f + 2.0f * bedSlope);
                if (sed < cap) {
                    float e = (cap - sed) * erosion->erodeRate * dt;
                    e = std::min(e, std::max(0.0f, hgt + erosion->maxDelta));
                    hgt -= e;
                    sed += e;
                } else {
                    float d = (sed - cap) * erosion->depositRate * dt;
                    d = std::min(d, sed);
                    d = std::min(d, std::max(0.0f, erosion->maxDelta - hgt));
                    hgt += d;
                    sed -= d;
                }
            }
            out.height[static_cast<std::size_t>(c)] = hgt;
            out.sediment[static_cast<std::size_t>(c)] = sed;
        }
    }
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
    state.height.assign(static_cast<std::size_t>(n) * n, 0.0f);
    state.sediment.assign(static_cast<std::size_t>(n) * n, 0.0f);
    if (params.initialAmplitude != 0.0f) {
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
    }
    for (const seed::ChargedObjectParams& p : seed.objects) {
        ObjectState object;
        object.position = p.position;
        object.velocity = p.velocity;
        object.radius = p.radius;
        object.mass = p.mass;
        object.charge = p.charge;
        object.active = 1.0f;
        object.splash = 0.0f;
        state.objects.push_back(object);
    }
    return state;
}

void shallowStep(const seed::ShallowWaterParams& params, const ShallowState& in, ShallowState& out, float gravity) {
    out.objects = in.objects;
    gridStep(params, in, out, gravity, nullptr, 0.0f, 0.0f);
}

void simulationStep(const seed::Seed& seed, const ShallowState& in, ShallowState& out, long long stepIndex) {
    const seed::ShallowWaterParams& params = seed.water.shallow;
    const float stepTime = static_cast<float>(stepIndex) * params.dt;
    out.grid = in.grid;
    const bool unified = seed.version >= 6;
    if (unified)
        updateObjects(seed, in, out, stepTime);
    else
        out.objects = in.objects;
    float rainRate = 0.0f;
    if (seed.version >= 8) {
        if (const seed::WorldOp* precip = seed::lastOperation(seed, seed::WorldOpKind::WeatherPrecipitation))
            rainRate = precip->rate;
    }
    const seed::ErosionParams* erosion = seed.version >= 11 ? &seed.water.erosion : nullptr;
    gridStep(params, in, out, unified ? seed.fields.gravity : 9.81f, unified ? &seed.fields : nullptr, stepTime,
             rainRate, erosion);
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
        simulationStep(seed, a, b, step);
        std::swap(a, b);
    }
    return std::make_shared<ShallowState>(std::move(a));
}

float shallowSampleEta(const seed::Seed& seed, const ShallowState& state, float x, float z) {
    return sampleEtaGrid(seed.water.shallow, state, x, z);
}

float shallowSampleHeight(const seed::Seed& seed, const ShallowState& state, float x, float z) {
    const seed::ShallowWaterParams& params = seed.water.shallow;
    const int n = static_cast<int>(state.grid);
    if (n <= 0 || state.height.empty())
        return 0.0f;
    const float domain = params.domainSize;
    const float half = domain * 0.5f;
    const bool periodic = shallowIsPeriodic(params);
    if (!periodic && (x < params.centerX - half || x > params.centerX + half || z < params.centerZ - half ||
                      z > params.centerZ + half))
        return 0.0f;
    const float invDx = static_cast<float>(n) / domain;
    const int i = wrapIndex(static_cast<int>(std::floor((x - (params.centerX - half)) * invDx - 0.5f + 0.5f)),
                            n, periodic);
    const int j = wrapIndex(static_cast<int>(std::floor((z - (params.centerZ - half)) * invDx - 0.5f + 0.5f)),
                            n, periodic);
    return state.height[static_cast<std::size_t>(j) * n + i];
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
