#include "core/json.hpp"
#include "runtime/session.hpp"
#include "seed/seed.hpp"
#include "synthesis/authoring.hpp"
#include "synthesis/generate.hpp"
#include "synthesis/synthesize.hpp"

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

} // namespace

int main() {
    testObjectiveAndValidation();
    testProceduralOfflineAndDeterminism();
    testReferenceAndPareto();
    testAuthoringFeedbackAndFailures();
    if (failures != 0) {
        std::fprintf(stderr, "%d synthesis engine test(s) failed\n", failures);
        return 1;
    }
    std::cout << "synthesis engine tests passed\n";
    return 0;
}
