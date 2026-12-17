// Experiment runner: generate candidates, measure them, compare to the baseline,
// preserve the best candidate seed and write a self-describing record.
#pragma once

#include "core/image.hpp"
#include "optimization/benchmark.hpp"
#include "optimization/metrics.hpp"
#include "runtime/session.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace seedlab::optimization {

struct CandidateResult {
    std::string label;
    std::string mutation;
    seed::Seed seed;
    std::string seedId;
    std::string imageHash;
    bool deterministic = false;
    ImageMetrics metrics;
    SummaryStats wallMs;
    SummaryStats gpuMs;
    bool gpuTimingValid = false;
    double score = 0.0;
    bool pareto = false;
    runtime::RenderReport report;
    core::Image image; // kept for writing best.png; not serialized into experiment.json
};

struct ExperimentResult {
    std::filesystem::path outputDir;
    std::string scoreFormula = "wall_ms_mean * (1 + 8 * mean_abs_error)";
    seed::Seed baseSeed;
    std::string baseSeedId;
    std::string baseImageHash;
    SummaryStats baseWallMs;
    SummaryStats baseGpuMs;
    bool baseGpuTimingValid = false;
    runtime::RenderReport baselineReport;
    std::uint64_t experimentSeed = 1;
    std::uint32_t requestedCandidates = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t samples = 1;
    int warmup = 0;
    int frames = 0;
    std::vector<CandidateResult> candidates;
    int bestIndex = -1;
};

[[nodiscard]] ExperimentResult runExperiment(runtime::Session& session, const seed::Seed& base,
                                             const runtime::RenderOptions& options, std::uint32_t candidateCount,
                                             std::uint64_t experimentSeed, int warmup, int frames,
                                             const std::filesystem::path& outputDir);
[[nodiscard]] std::string experimentJson(const ExperimentResult& result);

} // namespace seedlab::optimization
