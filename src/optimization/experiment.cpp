#include "optimization/experiment.hpp"

#include "core/json.hpp"
#include "graphics/png.hpp"
#include "synthesis/explore.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace seedlab::optimization {

namespace {

struct Measured {
    core::Image image;
    std::string imageHash;
    bool deterministic = false;
    SummaryStats wallMs;
    SummaryStats gpuMs;
    bool gpuTimingValid = false;
    runtime::RenderReport report;
};

Measured measureSeed(runtime::Session& session, const seed::Seed& seed, const runtime::RenderOptions& options,
                     int warmup, int frames) {
    Measured measured;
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
    measured.wallMs = summarize(wallSamples);
    measured.gpuMs = summarize(gpuSamples);
    measured.gpuTimingValid = !gpuSamples.empty();

    runtime::RenderOutcome first = session.render(seed, options, true);
    runtime::RenderOutcome second = session.render(seed, options, true);
    measured.image = std::move(first.image);
    measured.imageHash = imageHash(measured.image);
    measured.deterministic = imageHash(second.image) == measured.imageHash;
    measured.report = first.report;
    return measured;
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

core::Json statsJson(const SummaryStats& s) {
    core::Json object = core::Json::object();
    object.asObject()["mean"] = core::Json(s.mean);
    object.asObject()["median"] = core::Json(s.median);
    object.asObject()["p95"] = core::Json(s.p95);
    object.asObject()["min"] = core::Json(s.min);
    object.asObject()["max"] = core::Json(s.max);
    object.asObject()["samples"] = core::Json(static_cast<double>(s.count));
    return object;
}

} // namespace

ExperimentResult runExperiment(runtime::Session& session, const seed::Seed& base, const runtime::RenderOptions& options,
                               std::uint32_t candidateCount, std::uint64_t experimentSeed, int warmup, int frames,
                               const std::filesystem::path& outputDir) {
    if (candidateCount == 0)
        throw std::invalid_argument("experiment needs at least one candidate");
    if (frames < 1)
        throw std::invalid_argument("experiment frames must be at least 1");
    if (warmup < 0)
        throw std::invalid_argument("experiment warmup must not be negative");

    ExperimentResult result;
    result.outputDir = outputDir;
    result.baseSeed = base;
    result.baseSeed.execution.backend = runtime::backendName(session.backend());
    result.baseSeedId = seed::seedId(result.baseSeed);
    result.experimentSeed = experimentSeed;
    result.requestedCandidates = candidateCount;
    result.warmup = warmup;
    result.frames = frames;

    const runtime::Resolution resolution = runtime::resolveResolution(result.baseSeed, options);
    result.width = resolution.width;
    result.height = resolution.height;

    const std::vector<synthesis::Candidate> candidates =
        synthesis::generateCandidates(result.baseSeed, candidateCount, experimentSeed);
    if (candidates.empty())
        throw std::runtime_error("candidate generation produced no candidates");

    std::filesystem::create_directories(outputDir);
    const std::filesystem::path baseSeedPath = outputDir / "baseline.seed.json";
    const std::filesystem::path basePngPath = outputDir / "baseline.png";
    writeText(baseSeedPath, seed::prettyJson(result.baseSeed));

    const Measured baseline = measureSeed(session, result.baseSeed, options, warmup, frames);
    result.baseImageHash = baseline.imageHash;
    result.samples = baseline.report.samples;
    result.baseWallMs = baseline.wallMs;
    result.baseGpuMs = baseline.gpuMs;
    result.baseGpuTimingValid = baseline.gpuTimingValid;
    result.baselineReport = baseline.report;
    writeImage(basePngPath, baseline.image);

    result.candidates.reserve(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const synthesis::Candidate& candidate = candidates[i];
        const Measured measured = measureSeed(session, candidate.seed, options, warmup, frames);

        CandidateResult record;
        record.label = candidate.label;
        record.mutation = candidate.mutation;
        record.seed = candidate.seed;
        record.seedId = seed::seedId(candidate.seed);
        record.imageHash = measured.imageHash;
        record.deterministic = measured.deterministic;
        record.metrics = compareImages(baseline.image, measured.image);
        record.wallMs = measured.wallMs;
        record.gpuMs = measured.gpuMs;
        record.gpuTimingValid = measured.gpuTimingValid;
        record.score = measured.wallMs.mean * (1.0 + 8.0 * record.metrics.meanAbsError);
        record.report = measured.report;
        record.image = measured.image;

        const std::string prefix = "candidate_" + std::string(i < 10 ? "0" : "") + std::to_string(i);
        writeText(outputDir / (prefix + ".seed.json"), seed::prettyJson(record.seed));
        writeImage(outputDir / (prefix + ".png"), record.image);
        result.candidates.push_back(std::move(record));
    }

    // Pareto frontier on (wall time, mean absolute error), both minimized.
    for (std::size_t i = 0; i < result.candidates.size(); ++i) {
        bool dominated = false;
        for (std::size_t j = 0; j < result.candidates.size(); ++j) {
            if (i == j)
                continue;
            if (dominates(result.candidates[j].wallMs.mean, result.candidates[j].metrics.meanAbsError,
                          result.candidates[i].wallMs.mean, result.candidates[i].metrics.meanAbsError)) {
                dominated = true;
                break;
            }
        }
        result.candidates[i].pareto = !dominated;
    }

    result.bestIndex = 0;
    for (std::size_t i = 1; i < result.candidates.size(); ++i) {
        const CandidateResult& best = result.candidates[static_cast<std::size_t>(result.bestIndex)];
        const CandidateResult& current = result.candidates[i];
        if (current.score < best.score ||
            (current.score == best.score && current.wallMs.mean < best.wallMs.mean))
            result.bestIndex = static_cast<int>(i);
    }

    const CandidateResult& best = result.candidates[static_cast<std::size_t>(result.bestIndex)];
    writeText(outputDir / "best.seed.json", seed::prettyJson(best.seed));
    writeImage(outputDir / "best.png", best.image);
    writeText(outputDir / "experiment.json", experimentJson(result));
    return result;
}

std::string experimentJson(const ExperimentResult& result) {
    using core::Json;

    Json root = Json::object();
    auto& o = root.asObject();
    o["format"] = Json(std::string("seedlab.experiment"));
    o["version"] = Json(1.0);
    o["base_seed_id"] = Json(result.baseSeedId);
    o["experiment_seed"] = Json(static_cast<double>(result.experimentSeed));
    o["candidates_requested"] = Json(static_cast<double>(result.requestedCandidates));
    o["candidates_generated"] = Json(static_cast<double>(result.candidates.size()));
    o["backend"] = Json(std::string(runtime::backendName(result.baselineReport.backend)));
    o["resolution"] = Json::array();
    o["resolution"].asArray().push_back(Json(static_cast<double>(result.width)));
    o["resolution"].asArray().push_back(Json(static_cast<double>(result.height)));
    o["samples"] = Json(static_cast<double>(result.samples));
    o["warmup"] = Json(static_cast<double>(result.warmup));
    o["frames"] = Json(static_cast<double>(result.frames));
    o["score_formula"] = Json(result.scoreFormula);
    o["best_index"] = Json(static_cast<double>(result.bestIndex));
    o["best_label"] = Json(result.candidates.empty() ? std::string() : result.candidates[static_cast<std::size_t>(result.bestIndex)].label);
    o["best_seed_file"] = Json(std::string("best.seed.json"));
    o["best_image_file"] = Json(std::string("best.png"));

    Json baseline = Json::object();
    baseline.asObject()["seed_id"] = Json(result.baseSeedId);
    baseline.asObject()["seed_file"] = Json(std::string("baseline.seed.json"));
    baseline.asObject()["image_file"] = Json(std::string("baseline.png"));
    baseline.asObject()["image_hash"] = Json(result.baseImageHash);
    baseline.asObject()["wall_ms"] = statsJson(result.baseWallMs);
    baseline.asObject()["gpu_ms"] = statsJson(result.baseGpuMs);
    baseline.asObject()["gpu_timing_valid"] = Json(result.baseGpuTimingValid);
    baseline.asObject()["device"] = Json(result.baselineReport.deviceName);
    baseline.asObject()["api"] = Json(result.baselineReport.apiVersion);
    baseline.asObject()["driver_info"] = Json(result.baselineReport.driverInfo);
    o["baseline"] = std::move(baseline);

    Json candidates = Json::array();
    for (std::size_t i = 0; i < result.candidates.size(); ++i) {
        const CandidateResult& c = result.candidates[i];
        const std::string prefix = "candidate_" + std::string(i < 10 ? "0" : "") + std::to_string(i);
        Json item = Json::object();
        auto& co = item.asObject();
        co["label"] = Json(c.label);
        co["mutation"] = Json(c.mutation);
        co["seed_id"] = Json(c.seedId);
        co["seed_file"] = Json(prefix + ".seed.json");
        co["image_file"] = Json(prefix + ".png");
        co["image_hash"] = Json(c.imageHash);
        co["deterministic"] = Json(c.deterministic);
        co["score"] = Json(c.score);
        co["pareto"] = Json(c.pareto);
        co["samples"] = Json(static_cast<double>(c.report.samples));
        Json metrics = Json::object();
        metrics.asObject()["mean_abs_error"] = Json(c.metrics.meanAbsError);
        metrics.asObject()["rmse"] = Json(c.metrics.rmse);
        metrics.asObject()["psnr_db"] = Json(c.metrics.psnrDb); // formats as null when infinite
        metrics.asObject()["ssim"] = Json(c.metrics.ssim);
        metrics.asObject()["edge_mae"] = Json(c.metrics.edgeMeanAbsError);
        metrics.asObject()["identical"] = Json(c.metrics.identical);
        co["metrics"] = std::move(metrics);
        co["wall_ms"] = statsJson(c.wallMs);
        co["gpu_ms"] = statsJson(c.gpuMs);
        co["gpu_timing_valid"] = Json(c.gpuTimingValid);
        candidates.asArray().push_back(std::move(item));
    }
    o["candidates"] = std::move(candidates);
    return core::dumpJson(root, true) + "\n";
}

} // namespace seedlab::optimization
