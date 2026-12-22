// Synthesis Loop v0 (D38): explicit goal -> candidate seeds -> validate -> render/measure -> evidence.
// LLM authoring is optional and offline; deterministic execution never calls a provider.
#pragma once

#include "core/image.hpp"
#include "optimization/benchmark.hpp"
#include "optimization/metrics.hpp"
#include "runtime/session.hpp"
#include "seed/seed.hpp"
#include "synthesis/authoring.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace seedlab::synthesis {

enum class GoalObjective {
    WallMs,          // mean wall ms per render (minimize)
    GpuMs,           // mean Vulkan timestamp ms per render (minimize; requires GPU timestamps)
    MeanAbsError,    // MAE vs explicit reference image (minimize; requires --reference-seed)
    Ssim,            // SSIM vs explicit reference image (maximize; requires --reference-seed)
    EdgeMeanAbsError // gradient-magnitude MAE vs reference (minimize; requires --reference-seed)
};

[[nodiscard]] std::string_view objectiveName(GoalObjective objective);
[[nodiscard]] bool objectiveMaximize(GoalObjective objective);
[[nodiscard]] std::optional<GoalObjective> parseGoalObjective(std::string_view name);

struct GoalConstraints {
    std::optional<double> maxWallMs;
    std::optional<double> maxGpuMs; // unavailable without valid GPU timestamps -> unverified, not passed
};

inline constexpr std::uint32_t GOAL_SPEC_VERSION = 1;

struct GoalSpec {
    std::uint32_t version = GOAL_SPEC_VERSION;
    std::string prompt;
    std::string provider;               // empty = no LLM; deterministic procedural/mutation candidates
    std::string proposer = "procedural"; // procedural | mutations | crossover | ai (operator-aware LLM)
    std::string motif = "volcanic-coast"; // procedural motif when proposer is procedural and provider is empty
    std::string mutationSpace = "execution"; // execution | visual | mixed | world for proposer mutations
    std::filesystem::path baseSeedPath; // parent v13 seed for mutations/crossover (archived, not auto-reference)
    std::filesystem::path partnerSeedPath; // second parent v13 seed required by proposer crossover
    std::optional<std::uint32_t> mutations; // world changes per child: world space 1..8, crossover 0..8; default 1
    std::uint32_t seedNumber = 1;
    std::uint32_t variants = 2;         // candidates per round, 1..8
    std::uint32_t rounds = 1;           // 1..2; rounds > 1 require a provider for feedback
    std::uint32_t maxAttempts = 3;      // LLM authoring/repair attempts, 1..16
    // Minimum visible difference (difference.hpp) of a crossover/world child to its parents and earlier children;
    // weaker children are redrawn. Unset = measure and record only.
    std::optional<double> minDifference;
    GoalConstraints constraints;
    std::vector<GoalObjective> objectives; // empty = wall_ms (+ mae when a reference seed is given)
    std::filesystem::path referenceSeedPath; // optional explicit visual reference rendered by the runtime
    std::uint32_t sheetColumns = 3;     // 1..16
};

struct SynthesisOptions {
    runtime::RenderOptions render;
    int warmup = 1;
    int frames = 3;
    std::filesystem::path outputDir = "experiments/synthesis";
};

struct ConstraintCheck {
    std::string name;          // max_wall_ms | max_gpu_ms
    double limit = 0.0;
    std::optional<double> measured;
    std::string status;        // pass | fail | unavailable
};

struct VisibleDifference {
    std::vector<std::pair<std::string, double>> parents; // label, value
    std::string nearestLabel;                            // closest parent or earlier child
    double nearest = 0.0;
};

struct CandidateRecord {
    std::string label;
    std::uint32_t round = 1;
    std::uint32_t variant = 0;
    std::string status;        // rendered | proposal_failed | validation_failed
    std::string error;

    // Authoring/provenance (LLM provider or deterministic procedural generator).
    std::string authoring;     // llm | procedural | mutation | crossover
    std::string proposal;      // empty, or "ai" for the registered-operator AI proposer
    std::string provider;
    std::string model;
    std::string apiModel;
    std::uint32_t seedNumber = 1;
    std::uint32_t authoringVariant = 0;
    std::uint32_t attempts = 0;
    bool repaired = false;
    std::string motif;
    std::string mutation;      // mutation description (execution or visual) for mutations proposer
    std::string parentSeedId;  // immediate parent (base in round 1; selected candidate in guided round 2)
    std::string parentLabel;   // candidate label of the immediate parent when it comes from a previous round
    std::string partnerSeedId; // second parent (crossover only)
    std::vector<std::string> changes; // exact change list (world mutations and crossover only)
    std::optional<VisibleDifference> difference; // crossover and world mutations only

    seed::Seed seed;
    bool hasSeed = false;
    std::string seedId;
    std::string seedFile;
    std::string provenanceFile;
    std::string imageFile;
    std::string imageHash;

    optimization::SummaryStats wallMs;
    optimization::SummaryStats gpuMs;
    bool gpuTimingValid = false;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t samples = 0;
    float time = 0.0f;
    bool deterministic = false;

    bool hasReferenceMetrics = false;
    optimization::ImageMetrics metrics;

    std::string feasibility;   // feasible | infeasible | unverified | not_evaluated
    bool feasible = false;
    std::vector<ConstraintCheck> constraintChecks;
    bool pareto = false;

    runtime::RenderReport report;
    core::Image image; // kept for the contact sheet; not serialized into synthesis.json
};

struct SynthesisReference {
    bool available = false;
    std::string seedId;
    std::string seedFile;
    std::string imageFile;
    std::string imageHash;
};

struct SynthesisRoundRecord {
    std::uint32_t round = 1;
    std::string prompt;
    bool feedbackIncluded = false;
    std::vector<std::string> parentLabels;
    std::vector<std::string> parentSeedIds;
    std::vector<std::string> candidateLabels;
};

struct SynthesisResult {
    GoalSpec goal;
    std::vector<GoalObjective> objectives;
    std::filesystem::path outputDir;
    runtime::Backend backend = runtime::Backend::Cpu;
    std::string deviceName;
    std::string apiVersion;
    std::string driverInfo;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    float time = 0.0f;
    int warmup = 0;
    int frames = 0;
    SynthesisReference reference;
    std::string baseSeedId;    // archived parent seed for proposer mutations (not an implicit reference)
    std::string baseSeedFile;
    std::string partnerSeedId; // second parent for proposer crossover
    std::string partnerSeedFile;
    std::uint32_t rejectedSimilar = 0; // drafts redrawn for being below goal.minDifference
    std::vector<SynthesisRoundRecord> rounds;
    std::vector<CandidateRecord> candidates;
    std::string sheetFile;
    std::uint32_t sheetWidth = 0;
    std::uint32_t sheetHeight = 0;
};

// Runs the bounded loop: propose (LLM or procedural) -> validate -> render/measure -> constraints/Pareto
// -> archive (candidate seeds/PNGs/provenance, optional reference, contact sheet, synthesis.json).
// The output directory is created; seeds/ is never modified. transport is required only when goal.provider is set.
[[nodiscard]] SynthesisResult runSynthesis(runtime::Session& session, const GoalSpec& goal,
                                           const SynthesisOptions& options, const HttpTransport& transport = {});
[[nodiscard]] std::string synthesisJson(const SynthesisResult& result);
[[nodiscard]] std::optional<double> candidateObjectiveValue(const CandidateRecord& candidate,
                                                            GoalObjective objective);

} // namespace seedlab::synthesis
