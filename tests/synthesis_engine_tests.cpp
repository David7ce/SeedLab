#include "core/json.hpp"
#include "runtime/session.hpp"
#include "seed/seed.hpp"
#include "synthesis/difference.hpp"
#include "synthesis/authoring.hpp"
#include "synthesis/explore.hpp"
#include "synthesis/generate.hpp"
#include "synthesis/synthesize.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace seedlab;

namespace {

int failures = 0;

void check(bool condition, const char* what, int line) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
    }
}

#define CHECK(condition) check((condition), #condition, __LINE__)

bool contains(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

struct TempDir {
    std::filesystem::path path;
    ~TempDir() {
        if (!path.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    }
};

TempDir makeTempDir(const char* tag) {
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    for (int attempt = 0; attempt < 128; ++attempt) {
        const std::filesystem::path candidate =
            std::filesystem::temp_directory_path() /
            ("seedlab-synthesis-test-" + std::string(tag) + "-" + std::to_string(ticks) + "-" +
             std::to_string(attempt));
        std::error_code ec;
        if (std::filesystem::create_directory(candidate, ec) && !ec)
            return TempDir{candidate};
    }
    throw std::runtime_error("cannot create test temp directory");
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return text;
}

void writeFile(const std::filesystem::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary);
    file << text;
}

std::optional<core::Json> readJson(const std::filesystem::path& path) {
    const std::string text = readFile(path);
    if (text.empty())
        return std::nullopt;
    const auto parsed = core::parseJson(text);
    if (!parsed.value)
        return std::nullopt;
    return *parsed.value;
}

const core::Json* findPath(const core::Json& root, std::initializer_list<std::string_view> keys) {
    const core::Json* current = &root;
    for (std::string_view key : keys) {
        if (!current->isObject())
            return nullptr;
        current = current->find(key);
        if (!current)
            return nullptr;
    }
    return current;
}

runtime::RenderOptions lowResOptions() {
    runtime::RenderOptions options;
    options.width = 48;
    options.height = 27;
    options.samples = 1;
    options.time = 0.0f;
    return options;
}

synthesis::HttpResponse deepSeekResponse(const std::string& content) {
    core::Json message = core::Json::object();
    message.asObject()["content"] = core::Json(content);
    core::Json choice = core::Json::object();
    choice.asObject()["message"] = std::move(message);
    core::Json choices = core::Json::array();
    choices.asArray().push_back(std::move(choice));
    core::Json body = core::Json::object();
    body.asObject()["choices"] = std::move(choices);
    return synthesis::HttpResponse{200, core::dumpJson(body, false)};
}

template <typename Fn>
void expectThrow(Fn&& fn, const char* needle, const char* what, int line) {
    bool threw = false;
    bool matched = false;
    try {
        fn();
    } catch (const std::exception& error) {
        threw = true;
        matched = contains(error.what(), needle);
        if (!matched)
            std::fprintf(stderr, "  unexpected error text: %s\n", error.what());
    }
    if (!threw || !matched) {
        ++failures;
        std::fprintf(stderr, "FAIL line %d: expected exception containing '%s' (%s)\n", line, needle, what);
    }
}

#define EXPECT_THROW(expr, needle) expectThrow([&]() { (void)(expr); }, (needle), #expr, __LINE__)

void testObjectiveAndValidation() {
    using namespace synthesis;

    CHECK(objectiveName(GoalObjective::WallMs) == "wall_ms");
    CHECK(objectiveName(GoalObjective::GpuMs) == "gpu_ms");
    CHECK(objectiveName(GoalObjective::MeanAbsError) == "mae");
    CHECK(objectiveName(GoalObjective::Ssim) == "ssim");
    CHECK(objectiveName(GoalObjective::EdgeMeanAbsError) == "edge_mae");
    CHECK(parseGoalObjective("wall_ms") == GoalObjective::WallMs);
    CHECK(parseGoalObjective("gpu_ms") == GoalObjective::GpuMs);
    CHECK(parseGoalObjective("mae") == GoalObjective::MeanAbsError);
    CHECK(parseGoalObjective("ssim") == GoalObjective::Ssim);
    CHECK(parseGoalObjective("edge_mae") == GoalObjective::EdgeMeanAbsError);
    CHECK(!parseGoalObjective("semantic_score").has_value());
    CHECK(!objectiveMaximize(GoalObjective::WallMs));
    CHECK(!objectiveMaximize(GoalObjective::GpuMs));
    CHECK(!objectiveMaximize(GoalObjective::MeanAbsError));
    CHECK(objectiveMaximize(GoalObjective::Ssim));
    CHECK(!objectiveMaximize(GoalObjective::EdgeMeanAbsError));

    runtime::Session session(runtime::Backend::Cpu, "", false);
    TempDir temp = makeTempDir("validation");
    const synthesis::HttpTransport dummy = [](const HttpRequest&) { return HttpResponse{200, ""}; };

    GoalSpec goal;
    goal.prompt = "a volcanic coast at dusk";
    goal.variants = 1;
    synthesis::SynthesisOptions options;
    options.outputDir = temp.path / "never-written";
    options.render = lowResOptions();
    options.warmup = 0;
    options.frames = 1;

    {
        GoalSpec bad = goal;
        bad.version = 9;
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "version");
    }
    {
        GoalSpec bad = goal;
        bad.prompt.clear();
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "prompt");
    }
    {
        GoalSpec bad = goal;
        bad.variants = 0;
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "variants");
    }
    {
        GoalSpec bad = goal;
        bad.variants = 9;
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "variants");
    }
    {
        GoalSpec bad = goal;
        bad.rounds = 0;
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "rounds");
    }
    {
        GoalSpec bad = goal;
        bad.rounds = 2;
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "rounds > 1 requires a provider");
    }
    {
        GoalSpec bad = goal;
        bad.provider = "openai";
        EXPECT_THROW(runSynthesis(session, bad, options, dummy), "unknown authoring provider");
    }
    {
        GoalSpec bad = goal;
        bad.provider = "deepseek";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "requires an HTTP transport");
    }
    {
        GoalSpec bad = goal;
        bad.motif = "not-a-motif";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "unknown procedural motif");
    }
    {
        GoalSpec bad = goal;
        bad.maxAttempts = 0;
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "maxAttempts");
    }
    {
        GoalSpec bad = goal;
        bad.sheetColumns = 0;
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "sheetColumns");
    }
    {
        GoalSpec bad = goal;
        bad.constraints.maxWallMs = 0.0;
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "maxWallMs");
    }
    {
        GoalSpec bad = goal;
        bad.constraints.maxGpuMs = std::numeric_limits<double>::infinity();
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "maxGpuMs");
    }
    {
        GoalSpec bad = goal;
        bad.objectives = {GoalObjective::MeanAbsError};
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "requires a reference seed");
    }
    {
        GoalSpec bad = goal;
        bad.objectives = {GoalObjective::Ssim};
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "requires a reference seed");
    }
    {
        GoalSpec bad = goal;
        bad.objectives = {GoalObjective::GpuMs};
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "gpu_ms");
    }
    {
        GoalSpec bad = goal;
        bad.objectives = {GoalObjective::WallMs, GoalObjective::WallMs};
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "duplicate synthesis objective");
    }
    {
        synthesis::SynthesisOptions bad = options;
        bad.outputDir.clear();
        EXPECT_THROW(runSynthesis(session, goal, bad, {}), "output directory");
    }
    {
        synthesis::SynthesisOptions bad = options;
        bad.warmup = -1;
        EXPECT_THROW(runSynthesis(session, goal, bad, {}), "warmup");
    }
    {
        synthesis::SynthesisOptions bad = options;
        bad.frames = 0;
        EXPECT_THROW(runSynthesis(session, goal, bad, {}), "frames");
    }
    {
        GoalSpec bad = goal;
        bad.referenceSeedPath = temp.path / "missing.seed.json";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "invalid reference seed");
    }
    {
        GoalSpec bad = goal;
        bad.proposer = "random";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "proposer");
    }
    {
        GoalSpec bad = goal;
        bad.mutationSpace = "cosmic";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "mutation space");
    }
    {
        GoalSpec bad = goal;
        bad.mutationSpace = "visual";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "mutation space requires proposer 'mutations'");
    }
    {
        GoalSpec bad = goal;
        bad.proposer = "mutations";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "requires a base seed");
    }
    {
        GoalSpec bad = goal;
        bad.baseSeedPath = temp.path / "unused.seed.json";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "base seed requires proposer 'mutations'");
    }
    {
        GoalSpec bad = goal;
        bad.proposer = "mutations";
        bad.baseSeedPath = temp.path / "missing-base.seed.json";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "invalid base seed");
    }
    {
        writeFile(temp.path / "broken-base.seed.json", "{}");
        GoalSpec bad = goal;
        bad.proposer = "mutations";
        bad.baseSeedPath = temp.path / "broken-base.seed.json";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "invalid base seed");
    }
    {
        GoalSpec bad = goal;
        bad.provider = "deepseek";
        bad.proposer = "mutations";
        bad.baseSeedPath = temp.path / "unused.seed.json";
        EXPECT_THROW(runSynthesis(session, bad, options, dummy), "cannot be combined");
    }
    {
        writeFile(temp.path / "broken.seed.json", "{}");
        GoalSpec bad = goal;
        bad.referenceSeedPath = temp.path / "broken.seed.json";
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "invalid reference seed");
    }
    CHECK(!std::filesystem::exists(options.outputDir));
}

void testProceduralOfflineAndDeterminism() {
    using namespace synthesis;
    runtime::Session session(runtime::Backend::Cpu, "", false);
    TempDir root = makeTempDir("procedural");

    GoalSpec goal;
    goal.prompt = "a volcanic coast at dusk";
    goal.motif = "volcanic-coast";
    goal.seedNumber = 3;
    goal.variants = 2;
    goal.rounds = 1;
    goal.sheetColumns = 2;
    synthesis::SynthesisOptions options;
    options.outputDir = root.path / "run1";
    options.render = lowResOptions();
    options.warmup = 0;
    options.frames = 1;

    const SynthesisResult first = runSynthesis(session, goal, options, {});
    CHECK(first.candidates.size() == 2);
    CHECK(first.rounds.size() == 1);
    CHECK(first.objectives.size() == 1 && first.objectives.front() == GoalObjective::WallMs);
    CHECK(!first.reference.available);
    CHECK(first.width == 48 && first.height == 27);
    CHECK(first.sheetFile == "sheet.png");
    CHECK(first.sheetWidth > 0 && first.sheetHeight > 0);
    CHECK(std::filesystem::exists(options.outputDir / "synthesis.json"));
    CHECK(std::filesystem::exists(options.outputDir / "sheet.png"));
    CHECK(!std::filesystem::exists(options.outputDir / "best.seed.json"));
    CHECK(!std::filesystem::exists(options.outputDir / "reference.png"));
    CHECK(first.rounds[0].prompt == goal.prompt);
    CHECK(!first.rounds[0].feedbackIncluded);
    CHECK(first.rounds[0].candidateLabels.size() == 2);

    const seed::Seed expected0 = generateSeed("volcanic-coast", 3, 0);
    const seed::Seed expected1 = generateSeed("volcanic-coast", 3, 1);
    for (std::size_t i = 0; i < first.candidates.size(); ++i) {
        const CandidateRecord& candidate = first.candidates[i];
        CHECK(candidate.label == (i == 0 ? "candidate-00" : "candidate-01"));
        CHECK(candidate.status == "rendered");
        CHECK(candidate.feasibility == "feasible");
        CHECK(candidate.feasible);
        CHECK(candidate.deterministic);
        CHECK(candidate.hasSeed);
        CHECK(!candidate.hasReferenceMetrics);
        CHECK(candidate.hasReferenceMetrics == false);
        CHECK(candidate.seedId == seed::seedId(i == 0 ? expected0 : expected1));
        CHECK(candidate.width == 48 && candidate.height == 27 && candidate.samples == 1);
        CHECK(candidate.wallMs.count == 1);
        CHECK(candidate.imageHash.size() == 64);
        CHECK(candidate.authoring == "procedural");
        CHECK(candidate.provider == "procedural");
        CHECK(candidate.motif == "volcanic-coast");
        CHECK(candidate.attempts == 0);
        CHECK(std::filesystem::exists(options.outputDir / candidate.seedFile));
        CHECK(std::filesystem::exists(options.outputDir / candidate.provenanceFile));
        CHECK(std::filesystem::exists(options.outputDir / candidate.imageFile));
        const auto provenance = readJson(options.outputDir / candidate.provenanceFile);
        CHECK(provenance.has_value());
        if (provenance) {
            const auto* authoring = provenance->find("authoring");
            const auto* prompt = provenance->find("prompt");
            const auto* motif = provenance->find("motif");
            const auto* seedId = provenance->find("seed_id");
            CHECK(authoring && authoring->isString() && authoring->asString() == "procedural");
            CHECK(prompt && prompt->isString() && prompt->asString() == goal.prompt);
            CHECK(motif && motif->isString() && motif->asString() == "volcanic-coast");
            CHECK(seedId && seedId->isString() && seedId->asString() == candidate.seedId);
        }
    }

    const auto report = readJson(options.outputDir / "synthesis.json");
    CHECK(report.has_value());
    if (report) {
        const auto* format = report->find("format");
        const auto* version = report->find("version");
        const auto* reference = report->find("reference");
        const auto* summary = report->find("summary");
        const auto* candidates = report->find("candidates");
        CHECK(format && format->isString() && format->asString() == "seedlab.synthesis");
        CHECK(version && version->isNumber() && version->asNumber() == 1.0);
        CHECK(reference && reference->isNull());
        CHECK(summary && summary->isObject());
        CHECK(candidates && candidates->isArray() && candidates->asArray().size() == 2);
        const auto* rendered = findPath(*report, {"summary", "rendered"});
        const auto* feasible = findPath(*report, {"summary", "feasible"});
        CHECK(rendered && rendered->isNumber() && rendered->asNumber() == 2.0);
        CHECK(feasible && feasible->isNumber() && feasible->asNumber() == 2.0);
        if (candidates && candidates->isArray() && candidates->asArray().size() == 2) {
            const auto& c0 = candidates->asArray()[0];
            const auto* metricField = c0.find("metrics");
            const auto* status = c0.find("status");
            const auto* objectiveField = findPath(c0, {"objectives", "wall_ms"});
            CHECK(metricField && metricField->isNull());
            CHECK(status && status->isString() && status->asString() == "rendered");
            CHECK(objectiveField && objectiveField->isNumber());
        }
    }

    // Deterministic non-LLM parts: same goal/options produces the same seeds and images.
    synthesis::SynthesisOptions options2 = options;
    options2.outputDir = root.path / "run2";
    const SynthesisResult second = runSynthesis(session, goal, options2, {});
    CHECK(second.candidates.size() == first.candidates.size());
    for (std::size_t i = 0; i < first.candidates.size() && i < second.candidates.size(); ++i) {
        CHECK(first.candidates[i].seedId == second.candidates[i].seedId);
        CHECK(first.candidates[i].imageHash == second.candidates[i].imageHash);
        CHECK(readFile(options.outputDir / first.candidates[i].seedFile) ==
              readFile(options2.outputDir / second.candidates[i].seedFile));
        CHECK(readFile(options.outputDir / first.candidates[i].imageFile) ==
              readFile(options2.outputDir / second.candidates[i].imageFile));
    }

    // Huge wall constraint passes; GPU constraint on CPU is factually unverified, never claimed as passed.
    GoalSpec wallGoal = goal;
    wallGoal.variants = 1;
    wallGoal.constraints.maxWallMs = 1.0e9;
    synthesis::SynthesisOptions wallOptions = options;
    wallOptions.outputDir = root.path / "wall-pass";
    const SynthesisResult wallResult = runSynthesis(session, wallGoal, wallOptions, {});
    CHECK(wallResult.candidates.size() == 1);
    if (!wallResult.candidates.empty()) {
        CHECK(wallResult.candidates[0].feasibility == "feasible");
        CHECK(wallResult.candidates[0].feasible);
        CHECK(wallResult.candidates[0].constraintChecks.size() == 1);
        CHECK(wallResult.candidates[0].constraintChecks[0].status == "pass");
    }

    GoalSpec tightGoal = goal;
    tightGoal.variants = 1;
    tightGoal.constraints.maxWallMs = 1.0e-12;
    tightGoal.objectives = {GoalObjective::WallMs};
    synthesis::SynthesisOptions tightOptions = options;
    tightOptions.outputDir = root.path / "wall-fail";
    const SynthesisResult tightResult = runSynthesis(session, tightGoal, tightOptions, {});
    CHECK(tightResult.candidates.size() == 1);
    if (!tightResult.candidates.empty()) {
        const CandidateRecord& c = tightResult.candidates[0];
        CHECK(c.feasibility == "infeasible");
        CHECK(!c.feasible);
        CHECK(!c.pareto);
        CHECK(c.constraintChecks.size() == 1);
        CHECK(c.constraintChecks[0].status == "fail");
        CHECK(c.hasReferenceMetrics == false);
        const auto tightReport = readJson(tightOptions.outputDir / "synthesis.json");
        CHECK(tightReport.has_value());
        if (tightReport) {
            CHECK(findPath(*tightReport, {"summary", "infeasible"}) &&
                  findPath(*tightReport, {"summary", "infeasible"})->asNumber() == 1.0);
        }
    }

    GoalSpec gpuGoal = goal;
    gpuGoal.variants = 1;
    gpuGoal.constraints.maxWallMs = 1.0e9;
    gpuGoal.constraints.maxGpuMs = 1.0;
    synthesis::SynthesisOptions gpuOptions = options;
    gpuOptions.outputDir = root.path / "gpu-unavailable";
    const SynthesisResult gpuResult = runSynthesis(session, gpuGoal, gpuOptions, {});
    CHECK(gpuResult.candidates.size() == 1);
    if (!gpuResult.candidates.empty()) {
        const CandidateRecord& c = gpuResult.candidates[0];
        CHECK(c.feasibility == "unverified");
        CHECK(!c.feasible);
        CHECK(c.constraintChecks.size() == 2);
        if (c.constraintChecks.size() == 2) {
            CHECK(c.constraintChecks[0].status == "pass");
            CHECK(c.constraintChecks[1].status == "unavailable");
            CHECK(!c.constraintChecks[1].measured.has_value());
        }
        const auto gpuReport = readJson(gpuOptions.outputDir / "synthesis.json");
        CHECK(gpuReport.has_value());
        if (gpuReport) {
            const auto* unverified = findPath(*gpuReport, {"summary", "unverified"});
            CHECK(unverified && unverified->isNumber() && unverified->asNumber() == 1.0);
        }
    }
}

void testReferenceAndPareto() {
    using namespace synthesis;
    runtime::Session session(runtime::Backend::Cpu, "", false);
    TempDir root = makeTempDir("reference");
    const seed::Seed referenceSeed = generateSeed("volcanic-coast", 5, 0);
    const std::filesystem::path referencePath = root.path / "reference.input.seed.json";
    writeFile(referencePath, seed::prettyJson(referenceSeed));

    GoalSpec goal;
    goal.prompt = "match this reference coast";
    goal.motif = "volcanic-coast";
    goal.seedNumber = 5;
    goal.variants = 2;
    goal.rounds = 1;
    goal.objectives = {GoalObjective::MeanAbsError};
    goal.referenceSeedPath = referencePath;
    synthesis::SynthesisOptions options;
    options.outputDir = root.path / "out";
    options.render = lowResOptions();
    options.warmup = 0;
    options.frames = 1;

    const SynthesisResult result = runSynthesis(session, goal, options, {});
    CHECK(result.reference.available);
    CHECK(result.reference.seedId == seed::seedId(referenceSeed));
    CHECK(result.reference.seedFile == "reference.seed.json");
    CHECK(result.reference.imageFile == "reference.png");
    CHECK(!result.reference.imageHash.empty());
    CHECK(std::filesystem::exists(options.outputDir / "reference.seed.json"));
    CHECK(std::filesystem::exists(options.outputDir / "reference.png"));
    CHECK(result.candidates.size() == 2);
    if (result.candidates.size() == 2) {
        const CandidateRecord& identical = result.candidates[0];
        const CandidateRecord& different = result.candidates[1];
        CHECK(identical.status == "rendered");
        CHECK(identical.hasReferenceMetrics);
        CHECK(identical.metrics.identical);
        CHECK(identical.metrics.meanAbsError == 0.0);
        CHECK(std::fabs(identical.metrics.ssim - 1.0) < 1e-9);
        CHECK(different.hasReferenceMetrics);
        CHECK(!different.metrics.identical);
        CHECK(different.metrics.meanAbsError > 0.0);
        const auto mae0 = candidateObjectiveValue(identical, GoalObjective::MeanAbsError);
        const auto mae1 = candidateObjectiveValue(different, GoalObjective::MeanAbsError);
        CHECK(mae0 && *mae0 == 0.0);
        CHECK(mae1 && *mae1 > 0.0);
        CHECK(identical.feasibility == "feasible");
        CHECK(identical.pareto);
        CHECK(!different.pareto);
    }
    const auto report = readJson(options.outputDir / "synthesis.json");
    CHECK(report.has_value());
    if (report) {
        const auto* reference = report->find("reference");
        CHECK(reference && reference->isObject());
        CHECK(findPath(*report, {"reference", "seed_id"}) &&
              findPath(*report, {"reference", "seed_id"})->asString() == seed::seedId(referenceSeed));
        CHECK(findPath(*report, {"goal", "objectives"}));
        const auto* candidates = report->find("candidates");
        CHECK(candidates && candidates->isArray() && candidates->asArray().size() == 2);
        if (candidates && candidates->isArray() && candidates->asArray().size() == 2) {
            const auto& c0 = candidates->asArray()[0];
            const auto* metrics = c0.find("metrics");
            CHECK(metrics && metrics->isObject());
            CHECK(findPath(c0, {"metrics", "mean_abs_error"}) &&
                  findPath(c0, {"metrics", "mean_abs_error"})->asNumber() == 0.0);
            CHECK(findPath(c0, {"metrics", "identical"}) &&
                  findPath(c0, {"metrics", "identical"})->isBool() &&
                  findPath(c0, {"metrics", "identical"})->asBool());
            CHECK(findPath(c0, {"objectives", "mae"}) &&
                  findPath(c0, {"objectives", "mae"})->asNumber() == 0.0);
        }
    }
}

void testAuthoringFeedbackAndFailures() {
    using namespace synthesis;
    runtime::Session session(runtime::Backend::Cpu, "", false);
    TempDir root = makeTempDir("authoring");
    const seed::Seed fixture = generateSeed("volcanic-coast", 7, 0);
    const std::string fixtureText = seed::prettyJson(fixture);

    GoalSpec goal;
    goal.prompt = "author a rainy volcanic coast";
    goal.provider = "deepseek";
    goal.seedNumber = 7;
    goal.variants = 2;
    goal.rounds = 2;
    goal.maxAttempts = 2;
    synthesis::SynthesisOptions options;
    options.outputDir = root.path / "feedback";
    options.render = lowResOptions();
    options.warmup = 0;
    options.frames = 1;

    std::vector<HttpRequest> requests;
    const HttpTransport recording = [&](const HttpRequest& request) {
        requests.push_back(request);
        return deepSeekResponse(fixtureText);
    };
    const SynthesisResult result = runSynthesis(session, goal, options, recording);
    CHECK(requests.size() == 4);
    CHECK(result.candidates.size() == 4);
    CHECK(result.rounds.size() == 2);
    if (requests.size() == 4) {
        CHECK(contains(requests[0].body, "authored") || contains(requests[0].body, "rainy volcanic coast"));
        CHECK(!contains(requests[0].body, "Structured results from previous"));
        CHECK(!contains(requests[1].body, "Structured results from previous"));
        CHECK(contains(requests[2].body, "Structured results from previous"));
        CHECK(contains(requests[2].body, "candidate-00"));
        CHECK(contains(requests[3].body, "Structured results from previous"));
    }
    if (result.rounds.size() == 2) {
        CHECK(result.rounds[0].prompt == goal.prompt);
        CHECK(!result.rounds[0].feedbackIncluded);
        CHECK(result.rounds[1].feedbackIncluded);
        CHECK(result.rounds[1].prompt != goal.prompt);
        CHECK(contains(result.rounds[1].prompt, "Structured results from previous"));
        CHECK(result.rounds[0].candidateLabels.size() == 2);
        CHECK(result.rounds[1].candidateLabels.size() == 2);
    }
    for (const CandidateRecord& candidate : result.candidates) {
        CHECK(candidate.status == "rendered");
        CHECK(candidate.authoring == "llm");
        CHECK(candidate.provider == "deepseek");
        CHECK(candidate.model == "DeepSeek V4.1 Flash 1214");
        CHECK(candidate.attempts == 1);
        CHECK(!candidate.repaired);
        CHECK(std::filesystem::exists(options.outputDir / candidate.provenanceFile));
    }
    if (result.candidates.size() == 4) {
        const auto provenance = readJson(options.outputDir / result.candidates[2].provenanceFile);
        CHECK(provenance.has_value());
        if (provenance) {
            const auto* authoring = provenance->find("authoring");
            const auto* prompt = provenance->find("prompt");
            CHECK(authoring && authoring->asString() == "llm");
            CHECK(prompt && prompt->isString() && prompt->asString() == result.rounds[1].prompt);
        }
    }

    // Repair/retry path through the orchestrator: malformed first reply, valid second reply.
    GoalSpec repairGoal = goal;
    repairGoal.variants = 1;
    repairGoal.rounds = 1;
    repairGoal.maxAttempts = 2;
    synthesis::SynthesisOptions repairOptions = options;
    repairOptions.outputDir = root.path / "repair";
    int repairCalls = 0;
    const HttpTransport repairTransport = [&](const HttpRequest&) {
        ++repairCalls;
        return repairCalls == 1 ? deepSeekResponse("not a seed at all") : deepSeekResponse(fixtureText);
    };
    const SynthesisResult repaired = runSynthesis(session, repairGoal, repairOptions, repairTransport);
    CHECK(repairCalls == 2);
    CHECK(repaired.candidates.size() == 1);
    if (!repaired.candidates.empty()) {
        const CandidateRecord& candidate = repaired.candidates[0];
        CHECK(candidate.status == "rendered");
        CHECK(candidate.attempts == 2);
        CHECK(candidate.repaired);
        const auto provenance = readJson(repairOptions.outputDir / candidate.provenanceFile);
        CHECK(provenance.has_value());
        if (provenance) {
            CHECK(findPath(*provenance, {"attempts"}) && findPath(*provenance, {"attempts"})->asNumber() == 2.0);
            CHECK(findPath(*provenance, {"repaired"}) && findPath(*provenance, {"repaired"})->isBool() &&
                  findPath(*provenance, {"repaired"})->asBool());
        }
    }

    // A failed proposal is recorded without blocking other candidates and the archive is still complete.
    GoalSpec failureGoal = goal;
    failureGoal.variants = 2;
    failureGoal.rounds = 1;
    failureGoal.maxAttempts = 1;
    synthesis::SynthesisOptions failureOptions = options;
    failureOptions.outputDir = root.path / "partial-failure";
    int failureCalls = 0;
    const HttpTransport partialTransport = [&](const HttpRequest&) {
        ++failureCalls;
        return failureCalls == 1 ? deepSeekResponse("malformed response") : deepSeekResponse(fixtureText);
    };
    const SynthesisResult partial = runSynthesis(session, failureGoal, failureOptions, partialTransport);
    CHECK(failureCalls == 2);
    CHECK(partial.candidates.size() == 2);
    if (partial.candidates.size() == 2) {
        const CandidateRecord& failed = partial.candidates[0];
        const CandidateRecord& good = partial.candidates[1];
        CHECK(failed.status == "proposal_failed");
        CHECK(contains(failed.error, "failed after 1 attempt"));
        CHECK(failed.feasibility == "not_evaluated");
        CHECK(!failed.feasible);
        CHECK(!failed.pareto);
        CHECK(failed.seedFile.empty());
        CHECK(!std::filesystem::exists(failureOptions.outputDir / "candidate_00.seed.json"));
        CHECK(good.status == "rendered");
        CHECK(good.feasible);
        CHECK(!partial.sheetFile.empty());
    }
    const auto partialReport = readJson(failureOptions.outputDir / "synthesis.json");
    CHECK(partialReport.has_value());
    if (partialReport) {
        CHECK(findPath(*partialReport, {"summary", "proposal_failed"}) &&
              findPath(*partialReport, {"summary", "proposal_failed"})->asNumber() == 1.0);
        CHECK(findPath(*partialReport, {"summary", "rendered"}) &&
              findPath(*partialReport, {"summary", "rendered"})->asNumber() == 1.0);
        const auto* candidates = partialReport->find("candidates");
        if (candidates && candidates->isArray() && !candidates->asArray().empty()) {
            const auto& error = candidates->asArray()[0].find("error");
            CHECK(error && error->isString() && contains(error->asString(), "failed after 1 attempt"));
        }
    }
}

void testMutationProposer() {
    using namespace synthesis;
    runtime::Session session(runtime::Backend::Cpu, "", false);
    TempDir root = makeTempDir("mutations");
    const seed::Seed base = generateSeed("volcanic-coast", 11, 0);
    const std::filesystem::path baseInput = root.path / "base-input.seed.json";
    writeFile(baseInput, seed::prettyJson(base));

    GoalSpec goal;
    goal.prompt = "tune this volcanic coast under explicit objectives";
    goal.proposer = "mutations";
    goal.baseSeedPath = baseInput;
    goal.seedNumber = 123;
    goal.variants = 3;
    goal.rounds = 1;
    goal.objectives = {GoalObjective::MeanAbsError};
    goal.referenceSeedPath = baseInput; // explicit comparison parent; never implicit
    synthesis::SynthesisOptions options;
    options.outputDir = root.path / "run1";
    options.render = lowResOptions();
    options.warmup = 0;
    options.frames = 1;

    const std::vector<Candidate> expected = generateCandidates(base, 3, 123);
    CHECK(expected.size() == 3);

    const SynthesisResult result = runSynthesis(session, goal, options, {});
    CHECK(result.baseSeedId == seed::seedId(base));
    CHECK(result.baseSeedFile == "base.seed.json");
    CHECK(std::filesystem::exists(options.outputDir / "base.seed.json"));
    CHECK(readFile(options.outputDir / "base.seed.json") == seed::prettyJson(base));
    CHECK(result.reference.available);
    CHECK(result.reference.seedId == seed::seedId(base));
    CHECK(result.candidates.size() == 3);
    CHECK(result.rounds.size() == 1);

    double minMae = 1e9;
    for (const CandidateRecord& c : result.candidates) {
        if (c.hasReferenceMetrics)
            minMae = std::min(minMae, c.metrics.meanAbsError);
    }
    for (std::size_t i = 0; i < result.candidates.size() && i < expected.size(); ++i) {
        const CandidateRecord& c = result.candidates[i];
        CHECK(c.status == "rendered");
        CHECK(c.authoring == "mutation");
        CHECK(c.provider == "mutations");
        CHECK(c.model == "generateCandidates");
        CHECK(!c.mutation.empty());
        CHECK(c.mutation == expected[i].mutation);
        CHECK(c.seedId == seed::seedId(expected[i].seed));
        CHECK(c.parentSeedId == seed::seedId(base));
        CHECK(c.parentLabel == "base");
        CHECK(c.hasReferenceMetrics);
        CHECK(c.feasibility == "feasible");
        CHECK(c.feasible);
        CHECK(c.deterministic);
        CHECK(std::filesystem::exists(options.outputDir / c.seedFile));
        CHECK(std::filesystem::exists(options.outputDir / c.provenanceFile));
        CHECK(std::filesystem::exists(options.outputDir / c.imageFile));
        CHECK(c.pareto == (c.metrics.meanAbsError == minMae));
        const auto provenance = readJson(options.outputDir / c.provenanceFile);
        CHECK(provenance.has_value());
        if (provenance) {
            CHECK(findPath(*provenance, {"authoring"}) &&
                  findPath(*provenance, {"authoring"})->asString() == "mutation");
            CHECK(findPath(*provenance, {"mutation"}) &&
                  findPath(*provenance, {"mutation"})->asString() == c.mutation);
            CHECK(findPath(*provenance, {"base_seed_id"}) &&
                  findPath(*provenance, {"base_seed_id"})->asString() == seed::seedId(base));
            CHECK(findPath(*provenance, {"parent_seed_id"}) &&
                  findPath(*provenance, {"parent_seed_id"})->asString() == seed::seedId(base));
            CHECK(findPath(*provenance, {"parent_label"}) &&
                  findPath(*provenance, {"parent_label"})->asString() == "base");
            CHECK(findPath(*provenance, {"seed_id"}) &&
                  findPath(*provenance, {"seed_id"})->asString() == c.seedId);
        }
    }

    const auto report = readJson(options.outputDir / "synthesis.json");
    CHECK(report.has_value());
    if (report) {
        CHECK(findPath(*report, {"goal", "proposer"}) &&
              findPath(*report, {"goal", "proposer"})->asString() == "mutations");
        CHECK(findPath(*report, {"goal", "base_seed_file"}) &&
              findPath(*report, {"goal", "base_seed_file"})->asString() == baseInput.string());
        CHECK(findPath(*report, {"base", "seed_id"}) &&
              findPath(*report, {"base", "seed_id"})->asString() == seed::seedId(base));
        CHECK(findPath(*report, {"base", "seed_file"}) &&
              findPath(*report, {"base", "seed_file"})->asString() == "base.seed.json");
        CHECK(findPath(*report, {"reference", "seed_id"}) &&
              findPath(*report, {"reference", "seed_id"})->asString() == seed::seedId(base));
        const auto* candidates = report->find("candidates");
        if (candidates && candidates->isArray() && !candidates->asArray().empty() && !expected.empty()) {
            const auto& c0 = candidates->asArray()[0];
            CHECK(findPath(c0, {"authoring", "kind"}) &&
                  findPath(c0, {"authoring", "kind"})->asString() == "mutation");
            CHECK(findPath(c0, {"authoring", "mutation"}) &&
                  findPath(c0, {"authoring", "mutation"})->asString() == expected[0].mutation);
        }
    }

    // Same base/goal/seed reproduces mutation strings, seeds and images.
    synthesis::SynthesisOptions options2 = options;
    options2.outputDir = root.path / "run2";
    const SynthesisResult second = runSynthesis(session, goal, options2, {});
    CHECK(second.candidates.size() == result.candidates.size());
    for (std::size_t i = 0; i < result.candidates.size() && i < second.candidates.size(); ++i) {
        CHECK(result.candidates[i].mutation == second.candidates[i].mutation);
        CHECK(result.candidates[i].seedId == second.candidates[i].seedId);
        CHECK(result.candidates[i].imageHash == second.candidates[i].imageHash);
        CHECK(result.candidates[i].seedFile == second.candidates[i].seedFile);
        const auto firstSeed = readFile(options.outputDir / result.candidates[i].seedFile);
        const auto secondSeed = readFile(options2.outputDir / second.candidates[i].seedFile);
        CHECK(firstSeed == secondSeed);
    }

    // The archived base seed is not an implicit reference: without --reference-seed metrics stay null.
    GoalSpec noReference = goal;
    noReference.referenceSeedPath.clear();
    noReference.objectives.clear();
    noReference.variants = 1;
    synthesis::SynthesisOptions noRefOptions = options;
    noRefOptions.outputDir = root.path / "no-reference";
    const SynthesisResult noRef = runSynthesis(session, noReference, noRefOptions, {});
    CHECK(!noRef.reference.available);
    CHECK(noRef.baseSeedId == seed::seedId(base));
    CHECK(noRef.candidates.size() == 1);
    if (!noRef.candidates.empty()) {
        CHECK(noRef.candidates[0].status == "rendered");
        CHECK(noRef.candidates[0].authoring == "mutation");
        CHECK(!noRef.candidates[0].mutation.empty());
        CHECK(!noRef.candidates[0].hasReferenceMetrics);
    }
    const auto noRefReport = readJson(noRefOptions.outputDir / "synthesis.json");
    CHECK(noRefReport.has_value());
    if (noRefReport) {
        CHECK(findPath(*noRefReport, {"reference"}) && findPath(*noRefReport, {"reference"})->isNull());
        CHECK(findPath(*noRefReport, {"base", "seed_id"}) &&
              findPath(*noRefReport, {"base", "seed_id"})->asString() == seed::seedId(base));
    }
}

void testGuidedMutationRounds() {
    using namespace synthesis;
    runtime::Session session(runtime::Backend::Cpu, "", false);
    TempDir root = makeTempDir("guided");
    const seed::Seed base = generateSeed("volcanic-coast", 11, 0);
    const std::filesystem::path baseInput = root.path / "base-input.seed.json";
    writeFile(baseInput, seed::prettyJson(base));

    GoalSpec goal;
    goal.prompt = "search visual mutations around the base coast";
    goal.proposer = "mutations";
    goal.mutationSpace = "visual";
    goal.baseSeedPath = baseInput;
    goal.seedNumber = 321;
    goal.variants = 2;
    goal.rounds = 2;
    goal.objectives = {GoalObjective::MeanAbsError};
    goal.referenceSeedPath = baseInput;
    synthesis::SynthesisOptions options;
    options.outputDir = root.path / "guided";
    options.render = lowResOptions();
    options.warmup = 0;
    options.frames = 1;

    const SynthesisResult result = runSynthesis(session, goal, options, {});
    CHECK(result.candidates.size() == 4);
    CHECK(result.rounds.size() == 2);
    if (result.candidates.size() == 4 && result.rounds.size() == 2) {
        const CandidateRecord& first = result.candidates[0];
        const CandidateRecord& second = result.candidates[1];
        CHECK(first.status == "rendered");
        CHECK(second.status == "rendered");
        CHECK(first.model == "generateMutationCandidates");
        CHECK(second.model == "generateMutationCandidates");
        CHECK(contains(first.mutation, "."));
        CHECK(!contains(first.mutation, "max_steps="));
        CHECK(first.parentSeedId == result.baseSeedId);
        CHECK(first.parentLabel == "base");
        CHECK(result.rounds[0].parentLabels.size() == 1);
        CHECK(!result.rounds[0].parentLabels.empty() && result.rounds[0].parentLabels[0] == "base");
        CHECK(result.rounds[0].parentSeedIds.size() == 1 &&
              !result.rounds[0].parentSeedIds.empty() &&
              result.rounds[0].parentSeedIds[0] == result.baseSeedId);

        double minMae = std::min(first.metrics.meanAbsError, second.metrics.meanAbsError);
        std::vector<std::string> expectedParents;
        std::vector<std::string> expectedParentIds;
        if (first.metrics.meanAbsError == minMae) {
            expectedParents.push_back(first.label);
            expectedParentIds.push_back(first.seedId);
        }
        if (second.metrics.meanAbsError == minMae) {
            expectedParents.push_back(second.label);
            expectedParentIds.push_back(second.seedId);
        }
        CHECK(!expectedParents.empty());
        CHECK(result.rounds[1].parentLabels == expectedParents);
        CHECK(result.rounds[1].parentSeedIds == expectedParentIds);
        CHECK(!expectedParents.empty());
        for (std::size_t slot = 0; slot < 2; ++slot) {
            const CandidateRecord& child = result.candidates[2 + slot];
            const std::size_t parentIndex = slot % expectedParents.size();
            CHECK(child.status == "rendered");
            CHECK(child.round == 2);
            CHECK(child.authoring == "mutation");
            CHECK(child.model == "generateMutationCandidates");
            CHECK(contains(child.mutation, "."));
            CHECK(child.parentLabel == expectedParents[parentIndex]);
            CHECK(child.parentSeedId == expectedParentIds[parentIndex]);
            CHECK(child.seedId != child.parentSeedId);
            CHECK(child.hasReferenceMetrics);
            const auto provenance = readJson(options.outputDir / child.provenanceFile);
            CHECK(provenance.has_value());
            if (provenance) {
                CHECK(findPath(*provenance, {"parent_seed_id"}) &&
                      findPath(*provenance, {"parent_seed_id"})->asString() == child.parentSeedId);
                CHECK(findPath(*provenance, {"parent_label"}) &&
                      findPath(*provenance, {"parent_label"})->asString() == child.parentLabel);
                CHECK(findPath(*provenance, {"base_seed_id"}) &&
                      findPath(*provenance, {"base_seed_id"})->asString() == result.baseSeedId);
            }
        }

        const auto report = readJson(options.outputDir / "synthesis.json");
        CHECK(report.has_value());
        if (report) {
            CHECK(findPath(*report, {"goal", "mutation_space"}) &&
                  findPath(*report, {"goal", "mutation_space"})->asString() == "visual");
            const auto* rounds = report->find("rounds");
            CHECK(rounds && rounds->isArray() && rounds->asArray().size() == 2);
            if (rounds && rounds->isArray() && rounds->asArray().size() == 2) {
                const auto* parents = rounds->asArray()[1].find("parent_seeds");
                CHECK(parents && parents->isArray() && parents->asArray().size() == expectedParents.size());
                if (parents && parents->isArray() && !parents->asArray().empty()) {
                    CHECK(findPath(parents->asArray()[0], {"label"}) &&
                          findPath(parents->asArray()[0], {"label"})->asString() == expectedParents[0]);
                    CHECK(findPath(parents->asArray()[0], {"seed_id"}) &&
                          findPath(parents->asArray()[0], {"seed_id"})->asString() == expectedParentIds[0]);
                }
            }
            const auto* candidates = report->find("candidates");
            if (candidates && candidates->isArray() && candidates->asArray().size() == 4) {
                const auto& child = candidates->asArray()[2];
                CHECK(findPath(child, {"authoring", "parent_label"}) &&
                      findPath(child, {"authoring", "parent_label"})->asString() ==
                          result.candidates[2].parentLabel);
                CHECK(findPath(child, {"authoring", "parent_seed_id"}) &&
                      findPath(child, {"authoring", "parent_seed_id"})->asString() ==
                          result.candidates[2].parentSeedId);
            }
        }
    }

    // Guided rounds are deterministic for the non-LLM parts.
    synthesis::SynthesisOptions options2 = options;
    options2.outputDir = root.path / "guided2";
    const SynthesisResult secondRun = runSynthesis(session, goal, options2, {});
    CHECK(secondRun.candidates.size() == result.candidates.size());
    CHECK(secondRun.rounds.size() == result.rounds.size());
    if (secondRun.rounds.size() == result.rounds.size()) {
        CHECK(secondRun.rounds[1].parentLabels == result.rounds[1].parentLabels);
        CHECK(secondRun.rounds[1].parentSeedIds == result.rounds[1].parentSeedIds);
    }
    for (std::size_t i = 0; i < result.candidates.size() && i < secondRun.candidates.size(); ++i) {
        CHECK(result.candidates[i].mutation == secondRun.candidates[i].mutation);
        CHECK(result.candidates[i].seedId == secondRun.candidates[i].seedId);
        CHECK(result.candidates[i].parentSeedId == secondRun.candidates[i].parentSeedId);
        CHECK(result.candidates[i].parentLabel == secondRun.candidates[i].parentLabel);
        CHECK(result.candidates[i].imageHash == secondRun.candidates[i].imageHash);
    }

    // With no feasible candidate in round 1, guided parents fall back to rendered candidates in order.
    GoalSpec fallback = goal;
    fallback.objectives = {GoalObjective::WallMs};
    fallback.constraints.maxWallMs = 1.0e-12;
    synthesis::SynthesisOptions fallbackOptions = options;
    fallbackOptions.outputDir = root.path / "fallback";
    const SynthesisResult fallbackResult = runSynthesis(session, fallback, fallbackOptions, {});
    CHECK(fallbackResult.candidates.size() == 4);
    CHECK(fallbackResult.rounds.size() == 2);
    if (fallbackResult.candidates.size() == 4 && fallbackResult.rounds.size() == 2) {
        CHECK(fallbackResult.rounds[1].parentLabels.size() == 2);
        if (fallbackResult.rounds[1].parentLabels.size() == 2) {
            CHECK(fallbackResult.rounds[1].parentLabels[0] == "candidate-00");
            CHECK(fallbackResult.rounds[1].parentLabels[1] == "candidate-01");
            CHECK(fallbackResult.rounds[1].parentSeedIds[0] == fallbackResult.candidates[0].seedId);
            CHECK(fallbackResult.rounds[1].parentSeedIds[1] == fallbackResult.candidates[1].seedId);
        }
        CHECK(fallbackResult.candidates[2].parentLabel == "candidate-00");
        CHECK(fallbackResult.candidates[3].parentLabel == "candidate-01");
        CHECK(fallbackResult.candidates[0].feasibility == "infeasible");
        CHECK(fallbackResult.candidates[2].feasibility == "infeasible");
    }
}

void testCrossoverAndWorldLoop() {
    using namespace synthesis;
    runtime::Session session(runtime::Backend::Cpu, "", false);
    TempDir root = makeTempDir("crossover");
    const std::filesystem::path seeds = std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds";

    GoalSpec goal;
    goal.prompt = "breed two small worlds";
    goal.proposer = "crossover";
    goal.baseSeedPath = seeds / "dna_isle.seed.json";
    goal.partnerSeedPath = seeds / "dna_peaks.seed.json";
    goal.mutations = 2;
    goal.seedNumber = 7;
    goal.variants = 2;
    synthesis::SynthesisOptions options;
    options.outputDir = root.path / "run1";
    options.render = lowResOptions();
    options.warmup = 0;
    options.frames = 1;

    GoalSpec bad = goal;
    bad.partnerSeedPath.clear();
    EXPECT_THROW(runSynthesis(session, bad, options, {}), "partner seed");
    bad = goal;
    bad.rounds = 2;
    EXPECT_THROW(runSynthesis(session, bad, options, {}), "single round");
    bad = goal;
    bad.mutations = 9;
    EXPECT_THROW(runSynthesis(session, bad, options, {}), "mutations per child");
    bad = goal;
    bad.provider = "deepseek";
    EXPECT_THROW(runSynthesis(session, bad, options, [](const HttpRequest&) { return HttpResponse{}; }),
                 "cannot be combined");
    bad = goal;
    bad.proposer = "mutations";
    bad.mutations.reset();
    EXPECT_THROW(runSynthesis(session, bad, options, {}), "partner seed requires");
    bad.partnerSeedPath.clear();
    bad.mutations = 2;
    EXPECT_THROW(runSynthesis(session, bad, options, {}), "mutation space 'world'");
    bad.mutationSpace = "world";
    bad.mutations = 0;
    EXPECT_THROW(runSynthesis(session, bad, options, {}), "mutations per child");
    CHECK(!std::filesystem::exists(options.outputDir));

    const SynthesisResult result = runSynthesis(session, goal, options, {});
    CHECK(result.candidates.size() == 2);
    for (const char* file : {"base.seed.json", "partner.seed.json", "base.png", "partner.png", "sheet.png"})
        CHECK(std::filesystem::exists(options.outputDir / file));
    CHECK(!result.partnerSeedId.empty() && result.partnerSeedId != result.baseSeedId);
    // Two parent tiles plus two children in three columns.
    CHECK(result.sheetWidth == 48 * 3 + 8 && result.sheetHeight == 27 * 2 + 4);
    synthesis::SynthesisOptions again = options;
    again.outputDir = root.path / "run2";
    const SynthesisResult repeat = runSynthesis(session, goal, again, {});
    CHECK(readFile(options.outputDir / "sheet.png") == readFile(again.outputDir / "sheet.png"));
    for (std::size_t i = 0; i < result.candidates.size() && i < repeat.candidates.size(); ++i) {
        const CandidateRecord& c = result.candidates[i];
        CHECK(c.status == "rendered");
        CHECK(c.authoring == "crossover");
        CHECK(c.parentSeedId == result.baseSeedId && c.partnerSeedId == result.partnerSeedId);
        CHECK(!c.changes.empty());
        CHECK(c.seedId == repeat.candidates[i].seedId && c.imageHash == repeat.candidates[i].imageHash);
        const auto provenance = readJson(options.outputDir / c.provenanceFile);
        CHECK(provenance.has_value());
        if (!provenance)
            continue;
        const core::Json* a = findPath(*provenance, {"parent_a_seed_id"});
        const core::Json* b = findPath(*provenance, {"parent_b_seed_id"});
        const core::Json* changes = findPath(*provenance, {"changes"});
        CHECK(a && a->asString() == result.baseSeedId);
        CHECK(b && b->asString() == result.partnerSeedId);
        CHECK(changes && changes->isArray() && changes->asArray().size() == c.changes.size());
    }

    GoalSpec world;
    world.prompt = "mutate one world";
    world.proposer = "mutations";
    world.mutationSpace = "world";
    world.baseSeedPath = seeds / "dna_peaks.seed.json";
    world.variants = 2;
    world.rounds = 2;
    world.objectives = {GoalObjective::MeanAbsError};
    world.referenceSeedPath = world.baseSeedPath;
    synthesis::SynthesisOptions worldOptions = options;
    worldOptions.outputDir = root.path / "world";
    const SynthesisResult mutated = runSynthesis(session, world, worldOptions, {});
    CHECK(mutated.candidates.size() == 4);
    for (const CandidateRecord& c : mutated.candidates) {
        CHECK(c.status == "rendered");
        CHECK(c.authoring == "mutation" && c.changes.size() == 1 && c.partnerSeedId.empty());
    }
}

void testMinimumDifference() {
    using namespace synthesis;
    runtime::Session session(runtime::Backend::Cpu, "", false);
    TempDir root = makeTempDir("difference");
    const std::filesystem::path seeds = std::filesystem::path(SEEDLAB_SOURCE_DIR) / "seeds";

    GoalSpec goal;
    goal.prompt = "children that look different";
    goal.proposer = "crossover";
    goal.baseSeedPath = seeds / "dna_isle.seed.json";
    goal.partnerSeedPath = seeds / "dna_peaks.seed.json";
    goal.mutations = 2;
    goal.seedNumber = 7;
    goal.variants = 4;
    goal.minDifference = DEFAULT_MIN_DIFFERENCE_CROSSOVER;
    synthesis::SynthesisOptions options;
    options.outputDir = root.path / "gated";
    options.render = lowResOptions();
    options.render.time = 3.0f;
    options.warmup = 0;
    options.frames = 1;

    GoalSpec bad = goal;
    bad.minDifference = 1.5;
    EXPECT_THROW(runSynthesis(session, bad, options, {}), "must be in [0, 1]");
    bad = goal;
    bad.proposer = "mutations";
    bad.partnerSeedPath.clear();
    bad.mutations.reset();
    EXPECT_THROW(runSynthesis(session, bad, options, {}), "minimum difference requires");

    const SynthesisResult result = runSynthesis(session, goal, options, {});
    CHECK(result.candidates.size() == 4);
    for (const CandidateRecord& c : result.candidates) {
        CHECK(c.status == "rendered");
        CHECK(c.difference.has_value());
        if (!c.difference)
            continue;
        CHECK(c.difference->parents.size() == 2);
        CHECK(c.difference->nearest >= *goal.minDifference);
        for (const auto& [label, value] : c.difference->parents)
            CHECK(value >= c.difference->nearest);
        const auto provenance = readJson(options.outputDir / c.provenanceFile);
        const core::Json* nearest =
            provenance ? findPath(*provenance, {"visible_difference", "nearest"}) : nullptr;
        CHECK(nearest != nullptr);
    }
    const auto record = readJson(options.outputDir / "synthesis.json");
    CHECK(record && findPath(*record, {"goal", "min_difference"}));
    CHECK(record && findPath(*record, {"difference_probe", "rejected_similar"}));

    // Nothing can differ by the whole frame from everything: proposals fail and say why.
    GoalSpec impossible = goal;
    impossible.variants = 1;
    impossible.mutations = 0;
    impossible.partnerSeedPath = seeds / "dna_isle.seed.json";
    synthesis::SynthesisOptions impossibleOptions = options;
    impossibleOptions.outputDir = root.path / "impossible";
    const SynthesisResult none = runSynthesis(session, impossible, impossibleOptions, {});
    CHECK(none.candidates.size() == 1);
    CHECK(!none.candidates.empty() && none.candidates[0].status == "proposal_failed" &&
          contains(none.candidates[0].error, "minimum visible difference"));

    GoalSpec world = goal;
    world.proposer = "mutations";
    world.mutationSpace = "world";
    world.partnerSeedPath.clear();
    world.mutations = 1;
    world.variants = 2;
    world.rounds = 2;
    world.minDifference = DEFAULT_MIN_DIFFERENCE_WORLD;
    synthesis::SynthesisOptions worldOptions = options;
    worldOptions.outputDir = root.path / "world";
    const SynthesisResult mutated = runSynthesis(session, world, worldOptions, {});
    CHECK(mutated.candidates.size() == 4);
    for (const CandidateRecord& c : mutated.candidates) {
        CHECK(c.status == "rendered" && c.difference.has_value());
        if (c.difference) {
            CHECK(c.difference->nearest >= DEFAULT_MIN_DIFFERENCE_WORLD);
            CHECK(c.difference->parents.size() == 1 && c.difference->parents[0].first == c.parentLabel);
        }
    }
}

void testAiOperatorProposer() {
    using namespace synthesis;
    runtime::Session session(runtime::Backend::Cpu, "", false);
    TempDir root = makeTempDir("ai");
    const seed::Seed fixture = generateSeed("volcanic-coast", 7, 0);
    const std::string fixtureText = seed::prettyJson(fixture);

    GoalSpec goal;
    goal.prompt = "combine a river valley, a cave and some geometry";
    goal.proposer = "ai";
    goal.provider = "deepseek";
    goal.seedNumber = 7;
    goal.variants = 1;
    goal.rounds = 1;
    goal.maxAttempts = 2;
    synthesis::SynthesisOptions options;
    options.outputDir = root.path / "run";
    options.render = lowResOptions();
    options.warmup = 0;
    options.frames = 1;

    {
        GoalSpec bad = goal;
        bad.provider.clear();
        EXPECT_THROW(runSynthesis(session, bad, options, {}), "requires a provider");
    }
    {
        GoalSpec bad = goal;
        bad.provider = "openai";
        const HttpTransport dummy = [](const HttpRequest&) { return HttpResponse{200, ""}; };
        EXPECT_THROW(runSynthesis(session, bad, options, dummy), "unknown authoring provider");
    }
    {
        GoalSpec bad = goal;
        bad.baseSeedPath = root.path / "unused.seed.json";
        EXPECT_THROW(runSynthesis(session, bad, options, [](const HttpRequest&) { return HttpResponse{}; }),
                     "base seed requires");
    }
    {
        GoalSpec bad = goal;
        bad.mutationSpace = "world";
        EXPECT_THROW(runSynthesis(session, bad, options, [](const HttpRequest&) { return HttpResponse{}; }),
                     "mutation space requires proposer 'mutations'");
    }
    {
        GoalSpec bad = goal;
        bad.minDifference = 1.5;
        EXPECT_THROW(runSynthesis(session, bad, options, [](const HttpRequest&) { return HttpResponse{}; }),
                     "must be in [0, 1]");
    }
    CHECK(!std::filesystem::exists(options.outputDir));

    // Reuses authorSeed repair: malformed first reply, valid strict v13 seed second; prompt carries the
    // registered-operator catalog, provenance/synthesis.json identify proposer ai, and min-difference is recorded.
    std::vector<HttpRequest> requests;
    const HttpTransport repairTransport = [&](const HttpRequest& request) {
        requests.push_back(request);
        return requests.size() == 1 ? deepSeekResponse("not a seed") : deepSeekResponse(fixtureText);
    };
    const SynthesisResult result = runSynthesis(session, goal, options, repairTransport);
    CHECK(requests.size() == 2);
    CHECK(result.candidates.size() == 1);
    if (!requests.empty()) {
        CHECK(contains(requests[0].body, "ALREADY REGISTERED"));
        CHECK(contains(requests[0].body, "terrain.valley"));
        CHECK(contains(requests[0].body, "weather.eruption"));
        CHECK(contains(requests[0].body, "geom.icosahedron"));
        CHECK(contains(requests[0].body, "registered water models"));
    }
    if (result.candidates.size() == 1) {
        const CandidateRecord& candidate = result.candidates[0];
        CHECK(candidate.status == "rendered");
        CHECK(candidate.authoring == "llm");
        CHECK(candidate.proposal == "ai");
        CHECK(candidate.provider == "deepseek");
        CHECK(candidate.model == "DeepSeek V4.1 Flash 1214");
        CHECK(candidate.attempts == 2);
        CHECK(candidate.repaired);
        CHECK(candidate.seedId == seed::seedId(fixture));
        CHECK(candidate.difference.has_value());
        if (candidate.difference) {
            CHECK(candidate.difference->parents.empty());
            CHECK(candidate.difference->nearest == 2.0);
            CHECK(candidate.difference->nearestLabel == "none");
        }
        const auto provenance = readJson(options.outputDir / candidate.provenanceFile);
        CHECK(provenance.has_value());
        if (provenance) {
            CHECK(findPath(*provenance, {"authoring"}) &&
                  findPath(*provenance, {"authoring"})->asString() == "llm");
            CHECK(findPath(*provenance, {"proposer"}) &&
                  findPath(*provenance, {"proposer"})->asString() == "ai");
            CHECK(findPath(*provenance, {"provider"}) &&
                  findPath(*provenance, {"provider"})->asString() == "deepseek");
            CHECK(findPath(*provenance, {"seed_id"}) &&
                  findPath(*provenance, {"seed_id"})->asString() == candidate.seedId);
            CHECK(findPath(*provenance, {"visible_difference", "nearest"}));
        }
    }
    const auto report = readJson(options.outputDir / "synthesis.json");
    CHECK(report.has_value());
    if (report) {
        CHECK(findPath(*report, {"goal", "proposer"}) &&
              findPath(*report, {"goal", "proposer"})->asString() == "ai");
        CHECK(findPath(*report, {"goal", "provider"}) &&
              findPath(*report, {"goal", "provider"})->asString() == "deepseek");
        const auto* candidates = report->find("candidates");
        if (candidates && candidates->isArray() && !candidates->asArray().empty()) {
            CHECK(findPath(candidates->asArray()[0], {"authoring", "kind"}) &&
                  findPath(candidates->asArray()[0], {"authoring", "kind"})->asString() == "llm");
            CHECK(findPath(candidates->asArray()[0], {"authoring", "proposer"}) &&
                  findPath(candidates->asArray()[0], {"authoring", "proposer"})->asString() == "ai");
            CHECK(findPath(candidates->asArray()[0], {"visible_difference", "nearest"}));
        }
    }

    // Siblings are compared to earlier accepted children; without --min-difference duplicates still render.
    GoalSpec siblings = goal;
    siblings.variants = 2;
    siblings.maxAttempts = 1;
    synthesis::SynthesisOptions siblingOptions = options;
    siblingOptions.outputDir = root.path / "siblings";
    const HttpTransport siblingTransport = [&](const HttpRequest&) { return deepSeekResponse(fixtureText); };
    const SynthesisResult siblingResult = runSynthesis(session, siblings, siblingOptions, siblingTransport);
    CHECK(siblingResult.candidates.size() == 2);
    CHECK(siblingResult.rejectedSimilar == 0);
    if (siblingResult.candidates.size() == 2) {
        CHECK(siblingResult.candidates[0].status == "rendered");
        CHECK(siblingResult.candidates[1].status == "rendered");
        const CandidateRecord& second = siblingResult.candidates[1];
        CHECK(second.difference.has_value());
        if (second.difference) {
            CHECK(second.difference->nearest == 0.0);
            CHECK(second.difference->nearestLabel == "candidate-00");
        }
    }

    // With --min-difference, a too-similar AI proposal is rejected (no extra provider calls) and recorded.
    GoalSpec gated = goal;
    gated.variants = 2;
    gated.maxAttempts = 1;
    gated.minDifference = 0.05;
    synthesis::SynthesisOptions gatedOptions = options;
    gatedOptions.outputDir = root.path / "gated";
    int gatedCalls = 0;
    const HttpTransport gatedTransport = [&](const HttpRequest&) {
        ++gatedCalls;
        return deepSeekResponse(fixtureText);
    };
    const SynthesisResult gatedResult = runSynthesis(session, gated, gatedOptions, gatedTransport);
    CHECK(gatedCalls == 2);
    CHECK(gatedResult.candidates.size() == 2);
    CHECK(gatedResult.rejectedSimilar == 1);
    if (gatedResult.candidates.size() == 2) {
        const CandidateRecord& rejected = gatedResult.candidates[1];
        CHECK(rejected.status == "proposal_failed");
        CHECK(contains(rejected.error, "minimum visible difference"));
        CHECK(rejected.feasibility == "not_evaluated");
        CHECK(rejected.difference.has_value());
        if (rejected.difference) {
            CHECK(rejected.difference->nearest == 0.0);
            CHECK(rejected.difference->nearestLabel == "candidate-00");
        }
        CHECK(!std::filesystem::exists(gatedOptions.outputDir / "candidate_01.seed.json"));
        CHECK(!std::filesystem::exists(gatedOptions.outputDir / "candidate_01.provenance.json"));
    }
    const auto gatedReport = readJson(gatedOptions.outputDir / "synthesis.json");
    CHECK(gatedReport.has_value());
    if (gatedReport) {
        CHECK(findPath(*gatedReport, {"goal", "min_difference"}));
        CHECK(findPath(*gatedReport, {"difference_probe", "rejected_similar"}) &&
              findPath(*gatedReport, {"difference_probe", "rejected_similar"})->asNumber() == 1.0);
        CHECK(findPath(*gatedReport, {"summary", "rendered"}) &&
              findPath(*gatedReport, {"summary", "rendered"})->asNumber() == 1.0);
        CHECK(findPath(*gatedReport, {"summary", "proposal_failed"}) &&
              findPath(*gatedReport, {"summary", "proposal_failed"})->asNumber() == 1.0);
    }
}

} // namespace

int main() {
    testObjectiveAndValidation();
    testProceduralOfflineAndDeterminism();
    testReferenceAndPareto();
    testAuthoringFeedbackAndFailures();
    testMutationProposer();
    testGuidedMutationRounds();
    testCrossoverAndWorldLoop();
    testMinimumDifference();
    testAiOperatorProposer();
    if (failures != 0) {
        std::fprintf(stderr, "%d synthesis engine test(s) failed\n", failures);
        return 1;
    }
    std::cout << "synthesis engine tests passed\n";
    return 0;
}
