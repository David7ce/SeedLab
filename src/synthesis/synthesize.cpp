#include "synthesis/synthesize.hpp"

#include "cli/sheet.hpp"
#include "core/json.hpp"
#include "graphics/png.hpp"
#include "synthesis/breed.hpp"
#include "synthesis/difference.hpp"
#include "synthesis/explore.hpp"
#include "synthesis/generate.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace seedlab::synthesis {

namespace {

using core::Json;

constexpr std::size_t MAX_GOAL_PROMPT = 16384;
constexpr std::uint32_t MAX_VARIANTS = 8;
constexpr std::uint32_t MAX_ROUNDS = 2;
constexpr int MAX_WARMUP = 10000;
constexpr int MAX_FRAMES = 10000;

struct Measured {
    core::Image image;
    std::string imageHash;
    bool deterministic = false;
    optimization::SummaryStats wallMs;
    optimization::SummaryStats gpuMs;
    bool gpuTimingValid = false;
    runtime::RenderReport report;
};

std::string operatorProposalInstructions() {
    return
        "Propose a structure or combination of ALREADY REGISTERED SeedLab operators only. Do not invent "
        "operator names, fields, algorithms, code, scripts or URLs; use only the registered operators and "
        "palette/water values listed here, with finite conservative numbers inside the strict schema ranges.\n"
        "world.operations are applied in order (max 16): combine and order the registered kinds:\n"
        "- terrain.valley: center_x, width, depth, meander, wavelength\n"
        "- hydrology.river: center_x, width, depth, meander, wavelength, wetness (0..1)\n"
        "- terrain.volcano: center_x, center_z, height, radius, crater_radius, crater_depth\n"
        "- material.snow | material.glacier: min_height, max_height (>= min_height), slope_max (0..1), blend (0..1)\n"
        "- weather.clouds: coverage, opacity, darkness (0..1), scale (0.00005..0.2), speed (0..5), height (1..1000)\n"
        "- weather.precipitation: kind (\"rain\"|\"hail\"|\"snow\"), intensity (0..1), rate (0..2), slant (-2..2), "
        "speed (1..2000)\n"
        "- terrain.cave: center_x, center_y, center_z, radius_x, radius_y, radius_z\n"
        "- flora.forest: center_x, center_z, radius, density (0..1), min_height, max_height (>= min_height), "
        "scale (0.02..5), blend (0..1)\n"
        "- material.lava: center_x, center_z, radius, inner_radius (<= radius), intensity (0..5)\n"
        "- weather.eruption: center_x, center_z, base_y, radius, height, intensity (0..1)\n"
        "world.geometry is combined sequentially (max 12): every shape has op, combine (\"union\", \"subtract\" "
        "or \"intersect\") and center [x, y, z]; the first shape must use combine \"union\"; avoid intersect "
        "when it would erase the other shapes. Registered kinds and fields:\n"
        "- geom.sphere: radius\n"
        "- geom.ellipsoid: radii [x, y, z]\n"
        "- geom.box: size [x, y, z]\n"
        "- geom.prism: sides (3..32), radius, top_radius, height\n"
        "- geom.pyramid: sides (3..32), radius, height\n"
        "- geom.polygon: sides (3..32), radius, thickness\n"
        "- geom.torus: major_radius, minor_radius (<= major_radius)\n"
        "- geom.capsule: radius, height (>= 2*radius)\n"
        "- geom.hyperboloid: radius, top_radius (>= radius), height\n"
        "- geom.tetrahedron | geom.octahedron | geom.dodecahedron | geom.icosahedron: radius\n"
        "Allowed optional v12 shape transforms: rotation [x, y, z], spin [x, y, z], orbit_center [x, y, z], "
        "orbit_radius (0..500), orbit_speed (-720..720), orbit_phase.\n"
        "Use only the registered water models (\"flat\", \"spectral\", \"shallow\") and ecosystem palettes "
        "(\"auto\", \"alpine\", \"tropical\", \"temperate\", \"volcanic\"). Do not add unknown fields, new "
        "operators, generated code or executable instructions.";
}

std::string joinErrors(const std::vector<std::string>& errors) {
    std::string out;
    for (const std::string& error : errors) {
        if (!out.empty())
            out += "; ";
        out += error;
    }
    return out.empty() ? "unknown validation error" : out;
}

bool finitePositive(double value) {
    return std::isfinite(value) && value > 0.0;
}

void writeText(const std::filesystem::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("cannot write '" + path.string() + "'");
    file << text;
    if (!file)
        throw std::runtime_error("failed while writing '" + path.string() + "'");
}

void writeImage(const std::filesystem::path& path, const core::Image& image) {
    if (!graphics::writePng(path.string().c_str(), image.rgba.data(), image.width, image.height))
        throw std::runtime_error("cannot write PNG '" + path.string() + "'");
}

std::string formatNumber(double value, int precision) {
    char buffer[48]{};
    std::snprintf(buffer, sizeof buffer, "%.*f", precision, value);
    return buffer;
}

Measured measureSeed(runtime::Session& session, const seed::Seed& seed, const runtime::RenderOptions& options,
                     int warmup, int frames) {
    for (int i = 0; i < warmup; ++i)
        (void)session.render(seed, options, false);

    std::vector<double> wallSamples;
    std::vector<double> gpuSamples;
    wallSamples.reserve(static_cast<std::size_t>(frames));
    gpuSamples.reserve(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        const runtime::RenderOutcome outcome = session.render(seed, options, false);
        wallSamples.push_back(outcome.report.wallMs);
        if (outcome.report.gpuTimingValid)
            gpuSamples.push_back(outcome.report.gpuMs);
    }

    Measured measured;
    measured.wallMs = optimization::summarize(wallSamples);
    measured.gpuMs = optimization::summarize(gpuSamples);
    measured.gpuTimingValid = !gpuSamples.empty();

    runtime::RenderOutcome first = session.render(seed, options, true);
    runtime::RenderOutcome second = session.render(seed, options, true);
    measured.image = std::move(first.image);
    measured.imageHash = optimization::imageHash(measured.image);
    measured.deterministic = optimization::imageHash(second.image) == measured.imageHash;
    measured.report = first.report;
    return measured;
}

std::string feedbackSummary(const SynthesisResult& result, std::uint32_t completedRound) {
    std::string out = "Structured results from previous round(s) (raw technical evidence only; no semantic quality score):\n";
    bool any = false;
    for (const CandidateRecord& c : result.candidates) {
        if (c.round > completedRound)
            continue;
        any = true;
        out += "- " + c.label + ": ";
        if (c.status != "rendered") {
            out += "status=" + c.status + " error=" + c.error + "\n";
            continue;
        }
        out += "status=rendered seed_id=" + c.seedId + " feasibility=" + c.feasibility;
        out += " wall_ms_mean=" + formatNumber(c.wallMs.mean, 4);
        if (c.gpuTimingValid && c.gpuMs.count > 0)
            out += " gpu_ms_mean=" + formatNumber(c.gpuMs.mean, 4);
        if (c.hasReferenceMetrics) {
            out += " mae=" + formatNumber(c.metrics.meanAbsError, 5) +
                   " ssim=" + formatNumber(c.metrics.ssim, 4) +
                   " edge_mae=" + formatNumber(c.metrics.edgeMeanAbsError, 5);
        }
        std::string failed;
        for (const ConstraintCheck& check : c.constraintChecks) {
            if (check.status == "pass")
                continue;
            if (!failed.empty())
                failed += ",";
            failed += check.name + "=" + check.status;
        }
        if (!failed.empty())
            out += " unmet_constraints=" + failed;
        out += "\n";
    }
    if (!any)
        out += "- no candidates were proposed or rendered\n";
    out += "Use this evidence to propose different or improved seeds that satisfy the same request and constraints. "
           "Return only one complete strict SeedLab seed JSON object.";
    return out;
}

Json differenceJson(const VisibleDifference& difference) {
    Json parents = Json::object();
    for (const auto& [label, value] : difference.parents)
        parents.asObject()[label] = Json(value);
    Json object = Json::object();
    object.asObject()["parents"] = std::move(parents);
    object.asObject()["nearest_label"] = Json(difference.nearestLabel);
    object.asObject()["nearest"] = Json(difference.nearest);
    return object;
}

std::string provenanceText(const CandidateRecord& record, const std::string& roundPrompt,
                           const std::string& baseSeedId) {
    Json root = Json::object();
    auto& object = root.asObject();
    object["schema"] = Json(std::string("seedlab.provenance"));
    object["version"] = Json(1.0);
    object["authoring"] = Json(record.authoring);
    object["prompt"] = Json(roundPrompt);
    object["provider"] = Json(record.provider);
    object["model"] = Json(record.model);
    object["api_model"] = Json(record.apiModel);
    object["seed"] = Json(static_cast<double>(record.seedNumber));
    object["variant"] = Json(static_cast<double>(record.authoringVariant));
    object["attempts"] = Json(static_cast<double>(record.attempts));
    object["repaired"] = Json(record.repaired);
    object["seed_id"] = Json(record.seedId);
    if (record.authoring == "procedural")
        object["motif"] = Json(record.motif);
    if (!record.proposal.empty())
        object["proposer"] = Json(record.proposal);
    if (record.authoring == "mutation") {
        object["mutation"] = Json(record.mutation);
        object["base_seed_id"] = Json(baseSeedId);
        object["parent_seed_id"] = Json(record.parentSeedId);
        object["parent_label"] = Json(record.parentLabel);
    }
    if (record.authoring == "crossover") {
        object["mutation"] = Json(record.mutation);
        object["parent_a_seed_id"] = Json(record.parentSeedId);
        object["parent_b_seed_id"] = Json(record.partnerSeedId);
    }
    if (!record.changes.empty()) {
        Json changes = Json::array();
        for (const std::string& change : record.changes)
            changes.asArray().push_back(Json(change));
        object["changes"] = std::move(changes);
    }
    if (record.difference)
        object["visible_difference"] = differenceJson(*record.difference);
    return core::dumpJson(root, true) + "\n";
}

struct ParentInfo {
    std::string label;
    std::string seedId;
    seed::Seed seed;
};

bool dominates(const CandidateRecord& a, const CandidateRecord& b,
               const std::vector<GoalObjective>& objectives);
bool eligibleForPareto(const CandidateRecord& candidate, const std::vector<GoalObjective>& objectives);

std::vector<ParentInfo> selectMutationParents(const SynthesisResult& result, std::uint32_t completedRound,
                                              const std::vector<GoalObjective>& objectives,
                                              const seed::Seed& baseSeed, const std::string& baseSeedId) {
    std::vector<const CandidateRecord*> roundCandidates;
    std::vector<const CandidateRecord*> feasibleCandidates;
    for (const CandidateRecord& candidate : result.candidates) {
        if (candidate.round != completedRound || candidate.status != "rendered")
            continue;
        roundCandidates.push_back(&candidate);
        if (candidate.feasibility == "feasible")
            feasibleCandidates.push_back(&candidate);
    }
    auto toParents = [](const std::vector<const CandidateRecord*>& source, std::vector<ParentInfo>& out) {
        for (const CandidateRecord* candidate : source) {
            if (candidate->seedId.empty())
                continue;
            ParentInfo parent;
            parent.label = candidate->label;
            parent.seedId = candidate->seedId;
            parent.seed = candidate->seed;
            out.push_back(std::move(parent));
        }
    };

    std::vector<ParentInfo> parents;
    if (!feasibleCandidates.empty()) {
        std::vector<const CandidateRecord*> frontier;
        for (const CandidateRecord* candidate : feasibleCandidates) {
            if (!eligibleForPareto(*candidate, objectives))
                continue;
            bool dominated = false;
            for (const CandidateRecord* other : feasibleCandidates) {
                if (other == candidate || !eligibleForPareto(*other, objectives))
                    continue;
                if (dominates(*other, *candidate, objectives)) {
                    dominated = true;
                    break;
                }
            }
            if (!dominated)
                frontier.push_back(candidate);
        }
        toParents(frontier.empty() ? feasibleCandidates : frontier, parents);
    } else {
        toParents(roundCandidates, parents);
    }
    if (parents.empty()) {
        ParentInfo base;
        base.label = "base";
        base.seedId = baseSeedId;
        base.seed = baseSeed;
        parents.push_back(std::move(base));
    }
    return parents;
}

bool dominates(const CandidateRecord& a, const CandidateRecord& b,
               const std::vector<GoalObjective>& objectives) {
    bool better = false;
    for (GoalObjective objective : objectives) {
        const auto va = candidateObjectiveValue(a, objective);
        const auto vb = candidateObjectiveValue(b, objective);
        if (!va || !vb)
            return false;
        if (objectiveMaximize(objective)) {
            if (*va < *vb)
                return false;
            if (*va > *vb)
                better = true;
        } else {
            if (*va > *vb)
                return false;
            if (*va < *vb)
                better = true;
        }
    }
    return better;
}

bool eligibleForPareto(const CandidateRecord& candidate, const std::vector<GoalObjective>& objectives) {
    if (candidate.status != "rendered" || candidate.feasibility != "feasible")
        return false;
    for (GoalObjective objective : objectives) {
        const auto value = candidateObjectiveValue(candidate, objective);
        if (!value || !std::isfinite(*value))
            return false;
    }
    return true;
}

Json statsJson(const optimization::SummaryStats& s) {
    Json object = Json::object();
    auto& o = object.asObject();
    o["mean"] = Json(s.mean);
    o["median"] = Json(s.median);
    o["p95"] = Json(s.p95);
    o["min"] = Json(s.min);
    o["max"] = Json(s.max);
    o["samples"] = Json(static_cast<double>(s.count));
    return object;
}

Json optionalString(const std::string& value) {
    return value.empty() ? Json() : Json(value);
}

Json optionalNumber(const std::optional<double>& value) {
    return value ? Json(*value) : Json();
}

void validateGoalAndOptions(const GoalSpec& goal, const SynthesisOptions& options, bool hasReference,
                            runtime::Session& session) {
    if (goal.version != GOAL_SPEC_VERSION)
        throw std::invalid_argument("unsupported synthesis goal spec version " + std::to_string(goal.version) +
                                    " (expected " + std::to_string(GOAL_SPEC_VERSION) + ")");
    if (goal.prompt.empty())
        throw std::invalid_argument("synthesis prompt must not be empty");
    if (goal.prompt.size() > MAX_GOAL_PROMPT)
        throw std::invalid_argument("synthesis prompt exceeds " + std::to_string(MAX_GOAL_PROMPT) + " characters");
    if (goal.variants < 1 || goal.variants > MAX_VARIANTS)
        throw std::invalid_argument("synthesis variants must be in [1, " + std::to_string(MAX_VARIANTS) + "]");
    if (goal.rounds < 1 || goal.rounds > MAX_ROUNDS)
        throw std::invalid_argument("synthesis rounds must be in [1, " + std::to_string(MAX_ROUNDS) + "]");
    if (goal.maxAttempts < 1 || goal.maxAttempts > 16)
        throw std::invalid_argument("synthesis maxAttempts must be in [1, 16]");
    if (goal.sheetColumns < 1 || goal.sheetColumns > 16)
        throw std::invalid_argument("synthesis sheetColumns must be in [1, 16]");
    if (goal.constraints.maxWallMs && !finitePositive(*goal.constraints.maxWallMs))
        throw std::invalid_argument("synthesis maxWallMs must be a finite positive number");
    if (goal.constraints.maxGpuMs && !finitePositive(*goal.constraints.maxGpuMs))
        throw std::invalid_argument("synthesis maxGpuMs must be a finite positive number");
    if (options.outputDir.empty())
        throw std::invalid_argument("synthesis output directory must not be empty");
    if (options.warmup < 0 || options.warmup > MAX_WARMUP)
        throw std::invalid_argument("synthesis warmup must be in [0, " + std::to_string(MAX_WARMUP) + "]");
    if (options.frames < 1 || options.frames > MAX_FRAMES)
        throw std::invalid_argument("synthesis frames must be in [1, " + std::to_string(MAX_FRAMES) + "]");
    if (!std::isfinite(options.render.time) || options.render.time < 0.0f)
        throw std::invalid_argument("synthesis render time must be finite and non-negative");
    if (!hasReference) {
        if (!goal.objectives.empty()) {
            for (GoalObjective objective : goal.objectives) {
                if (objective == GoalObjective::MeanAbsError || objective == GoalObjective::Ssim ||
                    objective == GoalObjective::EdgeMeanAbsError) {
                    throw std::invalid_argument("objective '" + std::string(objectiveName(objective)) +
                                                "' requires a reference seed");
                }
            }
        }
    }
    for (GoalObjective objective : goal.objectives) {
        if (objective == GoalObjective::GpuMs &&
            (session.backend() != runtime::Backend::Gpu || !session.timestampSupported())) {
            throw std::invalid_argument("objective 'gpu_ms' requires a GPU backend with Vulkan timestamp support");
        }
    }
    if (goal.proposer != "procedural" && goal.proposer != "mutations" && goal.proposer != "crossover" &&
        goal.proposer != "ai")
        throw std::invalid_argument("unknown synthesis proposer '" + goal.proposer +
                                    "' (expected procedural, mutations, crossover or ai)");
    if (goal.proposer == "ai" && goal.provider.empty())
        throw std::invalid_argument("proposer 'ai' requires a provider (deepseek or claude)");
    if (!parseMutationSpace(goal.mutationSpace))
        throw std::invalid_argument("unknown mutation space '" + goal.mutationSpace +
                                    "' (expected execution, visual, mixed or world)");
    if (goal.proposer == "mutations") {
        if (!goal.provider.empty())
            throw std::invalid_argument("proposer 'mutations' cannot be combined with a provider");
        if (goal.baseSeedPath.empty())
            throw std::invalid_argument("proposer 'mutations' requires a base seed");
    } else if (goal.proposer == "crossover") {
        if (!goal.provider.empty())
            throw std::invalid_argument("proposer 'crossover' cannot be combined with a provider");
        if (goal.baseSeedPath.empty() || goal.partnerSeedPath.empty())
            throw std::invalid_argument("proposer 'crossover' requires a base seed and a partner seed");
        if (goal.mutationSpace != "execution")
            throw std::invalid_argument("mutation space requires proposer 'mutations'");
        if (goal.rounds > 1)
            throw std::invalid_argument("proposer 'crossover' supports a single round");
    } else {
        if (!goal.baseSeedPath.empty())
            throw std::invalid_argument("base seed requires proposer 'mutations' or 'crossover'");
        if (goal.mutationSpace != "execution")
            throw std::invalid_argument("mutation space requires proposer 'mutations'");
    }
    if (goal.proposer != "crossover" && !goal.partnerSeedPath.empty())
        throw std::invalid_argument("partner seed requires proposer 'crossover'");
    if (goal.mutations) {
        const bool crossover = goal.proposer == "crossover";
        if (!crossover && goal.mutationSpace != "world")
            throw std::invalid_argument("mutations per child requires mutation space 'world' or proposer 'crossover'");
        if (*goal.mutations > MAX_MUTATION_STEPS || (!crossover && *goal.mutations == 0))
            throw std::invalid_argument("synthesis mutations per child must be in [" +
                                        std::string(crossover ? "0" : "1") + ", " +
                                        std::to_string(MAX_MUTATION_STEPS) + "]");
    }
    if (goal.minDifference) {
        if (goal.proposer != "crossover" && goal.proposer != "ai" && goal.mutationSpace != "world")
            throw std::invalid_argument(
                "minimum difference requires mutation space 'world', proposer 'crossover' or proposer 'ai'");
        if (!std::isfinite(*goal.minDifference) || *goal.minDifference < 0.0 || *goal.minDifference > 1.0)
            throw std::invalid_argument("synthesis minimum difference must be in [0, 1]");
    }
    if (goal.provider.empty()) {
        if (goal.proposer == "procedural" && !isMotif(goal.motif))
            throw std::invalid_argument("unknown procedural motif '" + goal.motif + "'");
        if (goal.proposer == "procedural" && goal.rounds > 1)
            throw std::invalid_argument("synthesis rounds > 1 requires a provider (feedback loop)");
    } else {
        (void)authoringProvider(goal.provider);
        if (goal.rounds > 1 && session.backend() == runtime::Backend::Cpu) {
            // Still allowed: provider feedback works independently of the render backend.
        }
    }
}

std::vector<GoalObjective> resolveObjectives(const GoalSpec& goal, bool hasReference) {
    std::vector<GoalObjective> objectives = goal.objectives;
    if (objectives.empty()) {
        objectives.push_back(GoalObjective::WallMs);
        if (hasReference)
            objectives.push_back(GoalObjective::MeanAbsError);
    }
    std::set<int> seen;
    for (GoalObjective objective : objectives) {
        const int id = static_cast<int>(objective);
        if (!seen.insert(id).second)
            throw std::invalid_argument("duplicate synthesis objective '" + std::string(objectiveName(objective)) + "'");
    }
    return objectives;
}

} // namespace

std::string_view objectiveName(GoalObjective objective) {
    switch (objective) {
    case GoalObjective::WallMs:
        return "wall_ms";
    case GoalObjective::GpuMs:
        return "gpu_ms";
    case GoalObjective::MeanAbsError:
        return "mae";
    case GoalObjective::Ssim:
        return "ssim";
    case GoalObjective::EdgeMeanAbsError:
        return "edge_mae";
    }
    return "unknown";
}

bool objectiveMaximize(GoalObjective objective) {
    return objective == GoalObjective::Ssim;
}

std::optional<GoalObjective> parseGoalObjective(std::string_view name) {
    for (GoalObjective objective : {GoalObjective::WallMs, GoalObjective::GpuMs, GoalObjective::MeanAbsError,
                                    GoalObjective::Ssim, GoalObjective::EdgeMeanAbsError}) {
        if (objectiveName(objective) == name)
            return objective;
    }
    return std::nullopt;
}

std::optional<double> candidateObjectiveValue(const CandidateRecord& candidate, GoalObjective objective) {
    if (candidate.status != "rendered")
        return std::nullopt;
    switch (objective) {
    case GoalObjective::WallMs:
        if (candidate.wallMs.count == 0)
            return std::nullopt;
        return candidate.wallMs.mean;
    case GoalObjective::GpuMs:
        if (!candidate.gpuTimingValid || candidate.gpuMs.count == 0)
            return std::nullopt;
        return candidate.gpuMs.mean;
    case GoalObjective::MeanAbsError:
        if (!candidate.hasReferenceMetrics)
            return std::nullopt;
        return candidate.metrics.meanAbsError;
    case GoalObjective::Ssim:
        if (!candidate.hasReferenceMetrics)
            return std::nullopt;
        return candidate.metrics.ssim;
    case GoalObjective::EdgeMeanAbsError:
        if (!candidate.hasReferenceMetrics)
            return std::nullopt;
        return candidate.metrics.edgeMeanAbsError;
    }
    return std::nullopt;
}

SynthesisResult runSynthesis(runtime::Session& session, const GoalSpec& goal, const SynthesisOptions& options,
                             const HttpTransport& transport) {
    const bool hasReference = !goal.referenceSeedPath.empty();
    if (!hasReference) {
        validateGoalAndOptions(goal, options, false, session);
    } else {
        validateGoalAndOptions(goal, options, true, session);
    }
    if (!goal.provider.empty() && !transport)
        throw std::invalid_argument("provider synthesis requires an HTTP transport");
    const std::vector<GoalObjective> objectives = resolveObjectives(goal, hasReference);

    const auto loadParent = [](const std::filesystem::path& path, const char* role) {
        const seed::LoadResult loaded = seed::loadSeedFile(path);
        if (!loaded.ok())
            throw std::runtime_error("invalid " + std::string(role) + " seed '" + path.string() + "': " +
                                     joinErrors(loaded.errors));
        const seed::ValidationResult valid = seed::validateSeed(*loaded.seed);
        if (!valid.ok() || loaded.seed->version != seed::VERSION) {
            std::vector<std::string> errors = valid.errors;
            if (loaded.seed->version != seed::VERSION)
                errors.push_back("seed version must be " + std::to_string(seed::VERSION) + " (got " +
                                 std::to_string(loaded.seed->version) + ")");
            throw std::runtime_error("invalid " + std::string(role) + " seed '" + path.string() + "': " +
                                     joinErrors(errors));
        }
        return *loaded.seed;
    };
    const bool crossover = goal.proposer == "crossover";
    const bool aiProposer = goal.proposer == "ai";
    const bool hasBase = goal.proposer == "mutations" || crossover;
    const seed::Seed baseSeed = hasBase ? loadParent(goal.baseSeedPath, "base") : seed::Seed{};
    const seed::Seed partnerSeed = crossover ? loadParent(goal.partnerSeedPath, "partner") : seed::Seed{};
    const std::uint32_t worldSteps = goal.mutations.value_or(1);

    seed::Seed referenceSeed;
    if (hasReference) {
        const seed::LoadResult loaded = seed::loadSeedFile(goal.referenceSeedPath);
        if (!loaded.ok())
            throw std::runtime_error("invalid reference seed '" + goal.referenceSeedPath.string() + "': " +
                                     joinErrors(loaded.errors));
        const seed::ValidationResult valid = seed::validateSeed(*loaded.seed);
        if (!valid.ok() || loaded.seed->version != seed::VERSION) {
            std::vector<std::string> errors = valid.errors;
            if (loaded.seed->version != seed::VERSION)
                errors.push_back("seed version must be " + std::to_string(seed::VERSION) + " (got " +
                                 std::to_string(loaded.seed->version) + ")");
            throw std::runtime_error("invalid reference seed '" + goal.referenceSeedPath.string() + "': " +
                                     joinErrors(errors));
        }
        referenceSeed = *loaded.seed;
    }

    const MutationSpace mutationSpace = *parseMutationSpace(goal.mutationSpace);

    std::error_code directoryEc;
    std::filesystem::create_directories(options.outputDir, directoryEc);
    if (directoryEc)
        throw std::runtime_error("cannot create synthesis output directory '" + options.outputDir.string() +
                                 "': " + directoryEc.message());

    SynthesisResult result;
    result.goal = goal;
    result.objectives = objectives;
    result.outputDir = options.outputDir;
    result.backend = session.backend();
    result.deviceName = session.deviceName();
    result.apiVersion = session.apiVersion();
    result.driverInfo = session.driverInfo();
    result.time = options.render.time;
    result.warmup = options.warmup;
    result.frames = options.frames;

    runtime::RenderOptions fixedOptions = options.render;
    bool resolutionLocked = false;
    if (hasBase) {
        result.baseSeedId = seed::seedId(baseSeed);
        result.baseSeedFile = "base.seed.json";
        writeText(options.outputDir / result.baseSeedFile, seed::prettyJson(baseSeed));
    }
    core::Image referenceImage;
    if (hasReference) {
        writeText(options.outputDir / "reference.seed.json", seed::prettyJson(referenceSeed));
        const runtime::Resolution resolved = runtime::resolveResolution(referenceSeed, fixedOptions);
        fixedOptions.width = resolved.width;
        fixedOptions.height = resolved.height;
        resolutionLocked = true;
        result.width = resolved.width;
        result.height = resolved.height;
        runtime::RenderOutcome referenceOutcome = session.render(referenceSeed, fixedOptions, true);
        referenceImage = std::move(referenceOutcome.image);
        writeImage(options.outputDir / "reference.png", referenceImage);
        result.reference.available = true;
        result.reference.seedId = seed::seedId(referenceSeed);
        result.reference.seedFile = "reference.seed.json";
        result.reference.imageFile = "reference.png";
        result.reference.imageHash = optimization::imageHash(referenceImage);
    }

    // Crossover parents are rendered for the contact sheet; they are evidence, not candidates.
    core::Image baseImage;
    core::Image partnerImage;
    if (crossover) {
        result.partnerSeedId = seed::seedId(partnerSeed);
        result.partnerSeedFile = "partner.seed.json";
        writeText(options.outputDir / result.partnerSeedFile, seed::prettyJson(partnerSeed));
        if (!resolutionLocked) {
            const runtime::Resolution resolved = runtime::resolveResolution(baseSeed, fixedOptions);
            fixedOptions.width = resolved.width;
            fixedOptions.height = resolved.height;
            resolutionLocked = true;
            result.width = resolved.width;
            result.height = resolved.height;
        }
        baseImage = session.render(baseSeed, fixedOptions, true).image;
        partnerImage = session.render(partnerSeed, fixedOptions, true).image;
        writeImage(options.outputDir / "base.png", baseImage);
        writeImage(options.outputDir / "partner.png", partnerImage);
    }

    struct PlannedMutation {
        bool available = false;
        seed::Seed seed;
        std::string mutation;
        std::vector<std::string> changes;
        std::optional<VisibleDifference> difference;
        ParentInfo parent;
    };

    // Probe renders of everything a new child must differ from: the parents, then every accepted child.
    const bool breeding = crossover || (hasBase && mutationSpace == MutationSpace::World);
    const bool gating = breeding || aiProposer;
    std::vector<std::pair<std::string, core::Image>> probes;
    if (breeding) {
        probes.emplace_back(crossover ? "parent-a" : "base", probeImage(baseSeed, result.time));
        if (crossover)
            probes.emplace_back("parent-b", probeImage(partnerSeed, result.time));
    }
    const auto gate = [&](const std::vector<std::string>& parentLabels, const std::string& label,
                          std::optional<VisibleDifference>& out) -> AcceptSeed {
        if (!gating)
            return {};
        return [&, parentLabels, label](const seed::Seed& child) {
            core::Image image = probeImage(child, result.time);
            VisibleDifference difference;
            difference.nearest = 2.0;
            if (probes.empty())
                difference.nearestLabel = "none";
            for (const auto& [name, probe] : probes) {
                const double value = visibleDifference(image, probe);
                if (std::find(parentLabels.begin(), parentLabels.end(), name) != parentLabels.end())
                    difference.parents.emplace_back(name, value);
                if (value < difference.nearest) {
                    difference.nearest = value;
                    difference.nearestLabel = name;
                }
            }
            out = difference;
            if (goal.minDifference && difference.nearest < *goal.minDifference) {
                ++result.rejectedSimilar;
                return false;
            }
            probes.emplace_back(label, std::move(image));
            return true;
        };
    };
    const auto candidateLabel = [](std::size_t index) {
        char buffer[32]{};
        std::snprintf(buffer, sizeof buffer, "candidate-%02u", static_cast<unsigned>(index));
        return std::string(buffer);
    };

    for (std::uint32_t round = 1; round <= goal.rounds; ++round) {
        std::string roundPrompt = goal.prompt;
        SynthesisRoundRecord roundRecord;
        roundRecord.round = round;
        if (round > 1 && !goal.provider.empty()) {
            roundPrompt += "\n\n" + feedbackSummary(result, round - 1);
            roundRecord.feedbackIncluded = true;
        }
        roundRecord.prompt = roundPrompt;

        std::vector<PlannedMutation> planned(goal.variants);
        if (hasBase) {
            if (round == 1) {
                // One slot per accepted child, in order: the gate runs once per draft that could be accepted.
                std::vector<std::optional<VisibleDifference>> differences(goal.variants);
                std::size_t accepted = 0;
                AcceptSeed accept;
                if (breeding) {
                    const std::vector<std::string> parentLabels =
                        crossover ? std::vector<std::string>{"parent-a", "parent-b"} : std::vector<std::string>{"base"};
                    accept = [&, parentLabels](const seed::Seed& child) {
                        if (!gate(parentLabels, candidateLabel(accepted), differences[accepted])(child))
                            return false;
                        ++accepted;
                        return true;
                    };
                }
                const std::vector<Candidate> mutations =
                    crossover ? generateCrossoverCandidates(baseSeed, partnerSeed, goal.variants, goal.seedNumber,
                                                            worldSteps, accept)
                              : generateMutationCandidates(baseSeed, goal.variants, goal.seedNumber, mutationSpace,
                                                           worldSteps, accept);
                roundRecord.parentLabels.push_back("base");
                roundRecord.parentSeedIds.push_back(result.baseSeedId);
                if (crossover) {
                    roundRecord.parentLabels.push_back("partner");
                    roundRecord.parentSeedIds.push_back(result.partnerSeedId);
                }
                for (std::uint32_t slot = 0; slot < goal.variants && slot < mutations.size(); ++slot) {
                    planned[slot].available = true;
                    planned[slot].seed = mutations[slot].seed;
                    planned[slot].mutation = mutations[slot].mutation;
                    planned[slot].changes = mutations[slot].changes;
                    planned[slot].difference = differences[slot];
                    planned[slot].parent = ParentInfo{"base", result.baseSeedId, baseSeed};
                }
            } else {
                const std::vector<ParentInfo> parents =
                    selectMutationParents(result, round - 1, objectives, baseSeed, result.baseSeedId);
                for (const ParentInfo& parent : parents) {
                    roundRecord.parentLabels.push_back(parent.label);
                    roundRecord.parentSeedIds.push_back(parent.seedId);
                }
                for (std::uint32_t slot = 0; slot < goal.variants; ++slot) {
                    const ParentInfo& parent = parents[slot % parents.size()];
                    const std::uint64_t derivedSeed = static_cast<std::uint64_t>(goal.seedNumber) +
                                                      1000003ULL * static_cast<std::uint64_t>(round) +
                                                      7919ULL * static_cast<std::uint64_t>(slot);
                    std::optional<VisibleDifference> difference;
                    const std::vector<Candidate> generated = generateMutationCandidates(
                        parent.seed, 1, derivedSeed, mutationSpace, worldSteps,
                        gate({parent.label}, candidateLabel(result.candidates.size() + slot), difference));
                    if (!generated.empty()) {
                        planned[slot].available = true;
                        planned[slot].seed = generated.front().seed;
                        planned[slot].mutation = generated.front().mutation;
                        planned[slot].changes = generated.front().changes;
                        planned[slot].difference = std::move(difference);
                        planned[slot].parent = parent;
                    }
                }
            }
        }

        for (std::uint32_t slot = 0; slot < goal.variants; ++slot) {
            const std::uint32_t index = static_cast<std::uint32_t>(result.candidates.size());
            const std::uint32_t variant = (round - 1) * goal.variants + slot;
            char labelBuffer[32]{};
            std::snprintf(labelBuffer, sizeof labelBuffer, "candidate-%02u", index);
            char fileBuffer[32]{};
            std::snprintf(fileBuffer, sizeof fileBuffer, "candidate_%02u", index);
            const std::string filePrefix(fileBuffer);

            CandidateRecord record;
            record.label = labelBuffer;
            record.round = round;
            record.variant = variant;
            record.seedNumber = goal.seedNumber;
            record.authoringVariant = variant;

            if (hasBase) {
                const PlannedMutation& plan = planned[slot];
                record.authoring = crossover ? "crossover" : "mutation";
                record.provider = crossover ? "crossover" : "mutations";
                record.model = crossover                                  ? "generateCrossoverCandidates"
                               : mutationSpace == MutationSpace::Execution ? "generateCandidates"
                                                                           : "generateMutationCandidates";
                record.apiModel.clear();
                if (!plan.available) {
                    record.status = "proposal_failed";
                    record.error = crossover    ? "crossover produced fewer unique valid children than requested"
                                   : round == 1 ? "mutation proposer produced fewer unique candidates than requested"
                                              : "guided mutation proposer could not produce a candidate around parent";
                    record.feasibility = "not_evaluated";
                    roundRecord.candidateLabels.push_back(record.label);
                    if (goal.minDifference)
                        record.error += " (minimum visible difference " + formatNumber(*goal.minDifference, 4) + ")";
                    result.candidates.push_back(std::move(record));
                    continue;
                }
                record.mutation = plan.mutation;
                record.changes = plan.changes;
                record.difference = plan.difference;
                if (crossover)
                    record.partnerSeedId = result.partnerSeedId;
                record.seed = plan.seed;
                record.hasSeed = true;
                record.parentSeedId = plan.parent.seedId;
                record.parentLabel = plan.parent.label;
            } else if (goal.provider.empty()) {
                record.authoring = "procedural";
                record.provider = "procedural";
                record.model = "generateSeed";
                record.apiModel.clear();
                record.motif = goal.motif;
                try {
                    record.seed = generateSeed(goal.motif, goal.seedNumber, variant);
                    record.hasSeed = true;
                } catch (const std::exception& error) {
                    record.status = "proposal_failed";
                    record.error = error.what();
                    record.feasibility = "not_evaluated";
                    roundRecord.candidateLabels.push_back(record.label);
                    result.candidates.push_back(std::move(record));
                    continue;
                }
            } else {
                const AuthoringProviderInfo& provider = authoringProvider(goal.provider);
                record.authoring = "llm";
                if (aiProposer)
                    record.proposal = "ai";
                record.provider = std::string(provider.id);
                record.model = std::string(provider.model);
                record.apiModel = std::string(provider.apiModel);
                AuthoringRequest request;
                request.prompt = roundPrompt;
                request.provider = goal.provider;
                request.seedNumber = goal.seedNumber;
                request.variant = variant;
                request.maxAttempts = goal.maxAttempts;
                if (aiProposer)
                    request.proposerInstructions = operatorProposalInstructions();
                try {
                    const AuthoringResult authored = authorSeed(request, transport);
                    record.seed = authored.seed;
                    record.hasSeed = true;
                    record.attempts = authored.provenance.attempts;
                    record.repaired = authored.provenance.repaired;
                    record.provider = authored.provenance.provider;
                    record.model = authored.provenance.model;
                    record.apiModel = authored.provenance.apiModel;
                } catch (const std::exception& error) {
                    record.status = "proposal_failed";
                    record.error = error.what();
                    record.feasibility = "not_evaluated";
                    roundRecord.candidateLabels.push_back(record.label);
                    result.candidates.push_back(std::move(record));
                    continue;
                }
            }

            std::vector<std::string> validationErrors;
            if (record.seed.version != seed::VERSION) {
                validationErrors.push_back("seed version must be " + std::to_string(seed::VERSION) + " (got " +
                                           std::to_string(record.seed.version) + ")");
            }
            const seed::ValidationResult validation = seed::validateSeed(record.seed);
            if (!validation.ok())
                validationErrors.insert(validationErrors.end(), validation.errors.begin(), validation.errors.end());
            if (!validationErrors.empty()) {
                record.status = "validation_failed";
                record.error = joinErrors(validationErrors);
                record.feasibility = "not_evaluated";
                roundRecord.candidateLabels.push_back(record.label);
                result.candidates.push_back(std::move(record));
                continue;
            }

            if (aiProposer) {
                // Provider calls stay bounded: one accepted draft per slot, so a too-similar AI proposal is
                // rejected as proposal_failed instead of redrawn with extra network calls.
                std::optional<VisibleDifference> difference;
                const AcceptSeed accept = gate({}, record.label, difference);
                const bool accepted = !accept || accept(record.seed);
                record.difference = std::move(difference);
                if (!accepted) {
                    record.status = "proposal_failed";
                    record.error = "AI proposal rejected for minimum visible difference";
                    if (record.difference)
                        record.error += " (nearest " + formatNumber(record.difference->nearest, 4) + " < " +
                                        formatNumber(goal.minDifference.value_or(0.0), 4) + ")";
                    record.feasibility = "not_evaluated";
                    roundRecord.candidateLabels.push_back(record.label);
                    result.candidates.push_back(std::move(record));
                    continue;
                }
            }

            record.seedId = seed::seedId(record.seed);
            record.seedFile = filePrefix + ".seed.json";
            record.provenanceFile = filePrefix + ".provenance.json";
            record.imageFile = filePrefix + ".png";
            writeText(options.outputDir / record.seedFile, seed::prettyJson(record.seed));
            writeText(options.outputDir / record.provenanceFile, provenanceText(record, roundPrompt, result.baseSeedId));

            if (!resolutionLocked) {
                const runtime::Resolution resolved = runtime::resolveResolution(record.seed, fixedOptions);
                fixedOptions.width = resolved.width;
                fixedOptions.height = resolved.height;
                resolutionLocked = true;
                result.width = resolved.width;
                result.height = resolved.height;
            }

            Measured measured = measureSeed(session, record.seed, fixedOptions, options.warmup, options.frames);
            record.status = "rendered";
            record.image = std::move(measured.image);
            record.imageHash = measured.imageHash;
            record.deterministic = measured.deterministic;
            record.wallMs = measured.wallMs;
            record.gpuMs = measured.gpuMs;
            record.gpuTimingValid = measured.gpuTimingValid;
            record.report = measured.report;
            record.width = measured.report.width;
            record.height = measured.report.height;
            record.samples = measured.report.samples;
            record.time = measured.report.time;
            writeImage(options.outputDir / record.imageFile, record.image);

            if (hasReference) {
                record.metrics = optimization::compareImages(referenceImage, record.image);
                record.hasReferenceMetrics = true;
            }

            bool failed = false;
            bool unavailable = false;
            if (goal.constraints.maxWallMs) {
                ConstraintCheck check;
                check.name = "max_wall_ms";
                check.limit = *goal.constraints.maxWallMs;
                check.measured = record.wallMs.mean;
                check.status = record.wallMs.mean <= *goal.constraints.maxWallMs ? "pass" : "fail";
                failed = failed || check.status == "fail";
                record.constraintChecks.push_back(check);
            }
            if (goal.constraints.maxGpuMs) {
                ConstraintCheck check;
                check.name = "max_gpu_ms";
                check.limit = *goal.constraints.maxGpuMs;
                if (record.gpuTimingValid && record.gpuMs.count > 0) {
                    check.measured = record.gpuMs.mean;
                    check.status = record.gpuMs.mean <= *goal.constraints.maxGpuMs ? "pass" : "fail";
                    failed = failed || check.status == "fail";
                } else {
                    check.status = "unavailable";
                    unavailable = true;
                }
                record.constraintChecks.push_back(check);
            }
            if (failed) {
                record.feasibility = "infeasible";
                record.feasible = false;
            } else if (unavailable) {
                record.feasibility = "unverified";
                record.feasible = false;
            } else {
                record.feasibility = "feasible";
                record.feasible = true;
            }

            roundRecord.candidateLabels.push_back(record.label);
            result.candidates.push_back(std::move(record));
        }
        result.rounds.push_back(std::move(roundRecord));
    }

    for (std::size_t i = 0; i < result.candidates.size(); ++i) {
        if (!eligibleForPareto(result.candidates[i], objectives)) {
            result.candidates[i].pareto = false;
            continue;
        }
        bool dominated = false;
        for (std::size_t j = 0; j < result.candidates.size(); ++j) {
            if (i == j || !eligibleForPareto(result.candidates[j], objectives))
                continue;
            if (dominates(result.candidates[j], result.candidates[i], objectives)) {
                dominated = true;
                break;
            }
        }
        result.candidates[i].pareto = !dominated;
    }

    std::vector<cli::SheetTile> tiles;
    if (crossover) {
        tiles.push_back(cli::SheetTile{&baseImage, "parent-a | " + result.baseSeedId.substr(0, 8)});
        tiles.push_back(cli::SheetTile{&partnerImage, "parent-b | " + result.partnerSeedId.substr(0, 8)});
    }
    for (const CandidateRecord& candidate : result.candidates) {
        if (candidate.status == "rendered" && !candidate.image.empty()) {
            const std::string label = candidate.label + " | " + candidate.seedId.substr(0, 8);
            tiles.push_back(cli::SheetTile{&candidate.image, label});
        }
    }
    if (!tiles.empty()) {
        const core::Image sheet = cli::composeContactSheet(tiles, goal.sheetColumns);
        if (!sheet.empty()) {
            writeImage(options.outputDir / "sheet.png", sheet);
            result.sheetFile = "sheet.png";
            result.sheetWidth = sheet.width;
            result.sheetHeight = sheet.height;
        }
    }

    writeText(options.outputDir / "synthesis.json", synthesisJson(result));
    return result;
}

std::string synthesisJson(const SynthesisResult& result) {
    Json root = Json::object();
    auto& o = root.asObject();
    o["format"] = Json(std::string("seedlab.synthesis"));
    o["version"] = Json(1.0);

    Json goal = Json::object();
    auto& go = goal.asObject();
    go["spec_version"] = Json(static_cast<double>(result.goal.version));
    go["prompt"] = Json(result.goal.prompt);
    go["provider"] = optionalString(result.goal.provider);
    go["proposer"] = Json(result.goal.proposer);
    const bool crossover = result.goal.proposer == "crossover";
    const bool aiProposer = result.goal.proposer == "ai";
    go["mutation_space"] = Json(crossover ? std::string("world") : result.goal.mutationSpace);
    if (crossover)
        go["partner_seed_file"] = Json(result.goal.partnerSeedPath.string());
    if (crossover || result.goal.mutationSpace == "world")
        go["mutations_per_child"] = Json(static_cast<double>(result.goal.mutations.value_or(1)));
    if (crossover || result.goal.mutationSpace == "world" || aiProposer) {
        go["min_difference"] = optionalNumber(result.goal.minDifference);
        Json probe = Json::object();
        auto& po = probe.asObject();
        po["width"] = Json(static_cast<double>(PROBE_WIDTH));
        po["height"] = Json(static_cast<double>(PROBE_HEIGHT));
        po["samples"] = Json(static_cast<double>(PROBE_SAMPLES));
        po["channel_delta"] = Json(static_cast<double>(PROBE_CHANNEL_DELTA));
        po["backend"] = Json(std::string("cpu"));
        po["rejected_similar"] = Json(static_cast<double>(result.rejectedSimilar));
        o["difference_probe"] = std::move(probe);
    }
    go["motif"] = Json(result.goal.motif);
    go["base_seed_file"] = optionalString(result.goal.baseSeedPath.string());
    go["seed"] = Json(static_cast<double>(result.goal.seedNumber));
    go["variants"] = Json(static_cast<double>(result.goal.variants));
    go["rounds"] = Json(static_cast<double>(result.goal.rounds));
    go["max_attempts"] = Json(static_cast<double>(result.goal.maxAttempts));
    go["sheet_columns"] = Json(static_cast<double>(result.goal.sheetColumns));
    go["reference_seed_file"] = optionalString(result.goal.referenceSeedPath.string());
    Json constraints = Json::object();
    constraints.asObject()["max_wall_ms"] = optionalNumber(result.goal.constraints.maxWallMs);
    constraints.asObject()["max_gpu_ms"] = optionalNumber(result.goal.constraints.maxGpuMs);
    go["constraints"] = std::move(constraints);
    Json objectives = Json::array();
    for (GoalObjective objective : result.objectives)
        objectives.asArray().push_back(Json(std::string(objectiveName(objective))));
    go["objectives"] = std::move(objectives);
    o["goal"] = std::move(goal);

    Json config = Json::object();
    auto& co = config.asObject();
    co["backend"] = Json(std::string(runtime::backendName(result.backend)));
    co["device"] = Json(result.deviceName);
    co["api"] = Json(result.apiVersion);
    co["driver_info"] = Json(result.driverInfo);
    Json resolution = Json::array();
    resolution.asArray().push_back(Json(static_cast<double>(result.width)));
    resolution.asArray().push_back(Json(static_cast<double>(result.height)));
    co["resolution"] = std::move(resolution);
    co["time"] = Json(static_cast<double>(result.time));
    co["warmup"] = Json(static_cast<double>(result.warmup));
    co["frames"] = Json(static_cast<double>(result.frames));
    o["config"] = std::move(config);

    if (!result.baseSeedId.empty()) {
        Json base = Json::object();
        base.asObject()["seed_id"] = Json(result.baseSeedId);
        base.asObject()["seed_file"] = Json(result.baseSeedFile);
        o["base"] = std::move(base);
    } else {
        o["base"] = Json();
    }
    if (!result.partnerSeedId.empty()) {
        Json partner = Json::object();
        partner.asObject()["seed_id"] = Json(result.partnerSeedId);
        partner.asObject()["seed_file"] = Json(result.partnerSeedFile);
        o["partner"] = std::move(partner);
    }

    if (result.reference.available) {
        Json reference = Json::object();
        reference.asObject()["seed_id"] = Json(result.reference.seedId);
        reference.asObject()["seed_file"] = Json(result.reference.seedFile);
        reference.asObject()["image_file"] = Json(result.reference.imageFile);
        reference.asObject()["image_hash"] = Json(result.reference.imageHash);
        o["reference"] = std::move(reference);
    } else {
        o["reference"] = Json();
    }

    Json rounds = Json::array();
    for (const SynthesisRoundRecord& round : result.rounds) {
        Json item = Json::object();
        item.asObject()["round"] = Json(static_cast<double>(round.round));
        item.asObject()["prompt"] = Json(round.prompt);
        item.asObject()["feedback_included"] = Json(round.feedbackIncluded);
        Json parentSeeds = Json::array();
        const std::size_t parentCount = std::min(round.parentLabels.size(), round.parentSeedIds.size());
        for (std::size_t i = 0; i < parentCount; ++i) {
            Json entry = Json::object();
            entry.asObject()["label"] = Json(round.parentLabels[i]);
            entry.asObject()["seed_id"] = Json(round.parentSeedIds[i]);
            parentSeeds.asArray().push_back(std::move(entry));
        }
        item.asObject()["parent_seeds"] = std::move(parentSeeds);
        Json labels = Json::array();
        for (const std::string& label : round.candidateLabels)
            labels.asArray().push_back(Json(label));
        item.asObject()["candidate_labels"] = std::move(labels);
        rounds.asArray().push_back(std::move(item));
    }
    o["rounds"] = std::move(rounds);

    Json candidates = Json::array();
    for (const CandidateRecord& c : result.candidates) {
        Json item = Json::object();
        auto& jo = item.asObject();
        jo["label"] = Json(c.label);
        jo["round"] = Json(static_cast<double>(c.round));
        jo["variant"] = Json(static_cast<double>(c.variant));
        jo["status"] = Json(c.status);
        jo["error"] = optionalString(c.error);
        jo["feasibility"] = Json(c.feasibility);
        jo["feasible"] = Json(c.feasible);
        jo["pareto"] = Json(c.pareto);

        Json authoring = Json::object();
        authoring.asObject()["kind"] = Json(c.authoring);
        if (!c.proposal.empty())
            authoring.asObject()["proposer"] = Json(c.proposal);
        authoring.asObject()["provider"] = Json(c.provider);
        authoring.asObject()["model"] = Json(c.model);
        authoring.asObject()["api_model"] = Json(c.apiModel);
        authoring.asObject()["seed"] = Json(static_cast<double>(c.seedNumber));
        authoring.asObject()["variant"] = Json(static_cast<double>(c.authoringVariant));
        authoring.asObject()["attempts"] = Json(static_cast<double>(c.attempts));
        authoring.asObject()["repaired"] = Json(c.repaired);
        authoring.asObject()["motif"] = optionalString(c.motif);
        authoring.asObject()["mutation"] = optionalString(c.mutation);
        authoring.asObject()["parent_seed_id"] = optionalString(c.parentSeedId);
        authoring.asObject()["parent_label"] = optionalString(c.parentLabel);
        if (!c.partnerSeedId.empty())
            authoring.asObject()["partner_seed_id"] = Json(c.partnerSeedId);
        if (!c.changes.empty()) {
            Json changes = Json::array();
            for (const std::string& change : c.changes)
                changes.asArray().push_back(Json(change));
            authoring.asObject()["changes"] = std::move(changes);
        }
        jo["authoring"] = std::move(authoring);
        if (c.difference)
            jo["visible_difference"] = differenceJson(*c.difference);

        jo["seed_id"] = optionalString(c.seedId);
        jo["seed_file"] = optionalString(c.seedFile);
        jo["provenance_file"] = optionalString(c.provenanceFile);
        jo["image_file"] = optionalString(c.imageFile);
        jo["image_hash"] = optionalString(c.imageHash);

        if (c.status == "rendered") {
            jo["wall_ms"] = statsJson(c.wallMs);
            jo["gpu_ms"] = c.gpuTimingValid && c.gpuMs.count > 0 ? statsJson(c.gpuMs) : Json();
            jo["gpu_timing_valid"] = Json(c.gpuTimingValid);
            jo["deterministic"] = Json(c.deterministic);
            jo["samples"] = Json(static_cast<double>(c.samples));
            Json candidateResolution = Json::array();
            candidateResolution.asArray().push_back(Json(static_cast<double>(c.width)));
            candidateResolution.asArray().push_back(Json(static_cast<double>(c.height)));
            jo["resolution"] = std::move(candidateResolution);
            jo["time"] = Json(static_cast<double>(c.time));
        } else {
            jo["wall_ms"] = Json();
            jo["gpu_ms"] = Json();
            jo["gpu_timing_valid"] = Json(false);
            jo["deterministic"] = Json(false);
            jo["samples"] = Json();
            jo["resolution"] = Json();
            jo["time"] = Json(static_cast<double>(result.time));
        }

        Json checks = Json::array();
        for (const ConstraintCheck& check : c.constraintChecks) {
            Json entry = Json::object();
            entry.asObject()["name"] = Json(check.name);
            entry.asObject()["limit"] = Json(check.limit);
            entry.asObject()["measured"] = optionalNumber(check.measured);
            entry.asObject()["status"] = Json(check.status);
            checks.asArray().push_back(std::move(entry));
        }
        jo["constraint_checks"] = std::move(checks);

        if (c.hasReferenceMetrics) {
            Json metrics = Json::object();
            metrics.asObject()["mean_abs_error"] = Json(c.metrics.meanAbsError);
            metrics.asObject()["rmse"] = Json(c.metrics.rmse);
            metrics.asObject()["psnr_db"] = Json(c.metrics.psnrDb);
            metrics.asObject()["ssim"] = Json(c.metrics.ssim);
            metrics.asObject()["edge_mae"] = Json(c.metrics.edgeMeanAbsError);
            metrics.asObject()["identical"] = Json(c.metrics.identical);
            jo["metrics"] = std::move(metrics);
        } else {
            jo["metrics"] = Json();
        }

        Json objectiveValues = Json::object();
        for (GoalObjective objective : result.objectives) {
            const auto value = candidateObjectiveValue(c, objective);
            objectiveValues.asObject()[std::string(objectiveName(objective))] =
                value && std::isfinite(*value) ? Json(*value) : Json();
        }
        jo["objectives"] = std::move(objectiveValues);
        candidates.asArray().push_back(std::move(item));
    }
    o["candidates"] = std::move(candidates);

    std::uint32_t rendered = 0, proposalFailed = 0, validationFailed = 0;
    std::uint32_t feasible = 0, unverified = 0, infeasible = 0;
    Json paretoLabels = Json::array();
    for (const CandidateRecord& c : result.candidates) {
        if (c.status == "rendered")
            ++rendered;
        else if (c.status == "proposal_failed")
            ++proposalFailed;
        else if (c.status == "validation_failed")
            ++validationFailed;
        if (c.feasibility == "feasible")
            ++feasible;
        else if (c.feasibility == "unverified")
            ++unverified;
        else if (c.feasibility == "infeasible")
            ++infeasible;
        if (c.pareto)
            paretoLabels.asArray().push_back(Json(c.label));
    }
    Json summary = Json::object();
    auto& so = summary.asObject();
    so["candidates_total"] = Json(static_cast<double>(result.candidates.size()));
    so["rendered"] = Json(static_cast<double>(rendered));
    so["proposal_failed"] = Json(static_cast<double>(proposalFailed));
    so["validation_failed"] = Json(static_cast<double>(validationFailed));
    so["feasible"] = Json(static_cast<double>(feasible));
    so["unverified"] = Json(static_cast<double>(unverified));
    so["infeasible"] = Json(static_cast<double>(infeasible));
    so["pareto_labels"] = std::move(paretoLabels);
    so["sheet_file"] = optionalString(result.sheetFile);
    if (!result.sheetFile.empty()) {
        Json sheetResolution = Json::array();
        sheetResolution.asArray().push_back(Json(static_cast<double>(result.sheetWidth)));
        sheetResolution.asArray().push_back(Json(static_cast<double>(result.sheetHeight)));
        so["sheet_resolution"] = std::move(sheetResolution);
    } else {
        so["sheet_resolution"] = Json();
    }
    o["summary"] = std::move(summary);
    return core::dumpJson(root, true) + "\n";
}

} // namespace seedlab::synthesis
