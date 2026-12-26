#include "cli/hud.hpp"
#include "cli/sheet.hpp"
#include "core/hash.hpp"
#include "core/json.hpp"
#include "core/math.hpp"
#include "graphics/gpu_renderer.hpp"
#include "graphics/png.hpp"
#include "graphics/vk.hpp"
#include "optimization/benchmark.hpp"
#include "optimization/experiment.hpp"
#include "runtime/session.hpp"
#include "seed/seed.hpp"
#include "synthesis/authoring.hpp"
#include "synthesis/generate.hpp"
#include "synthesis/landscape.hpp"
#include "synthesis/difference.hpp"
#include "synthesis/synthesize.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace seedlab;

constexpr const char* USAGE = R"(SeedLab — computational synthesis laboratory

Usage:
  seedlab info
  seedlab validate <seed.json> [--canonical]
  seedlab render <seed.json> --output <image.png> [options]
  seedlab benchmark <seed.json> [options]
  seedlab experiment <seed.json> [options]
  seedlab generate --motif NAME --seed N [--variants K] [--output PATH]
  seedlab generate --prompt TEXT --provider deepseek|claude|opencode [--seed N] [--variants K] [--attempts N] [--output PATH]
  seedlab synthesize --prompt TEXT [--provider deepseek|claude|opencode] [options]
  seedlab video <seed.json> [options]
  seedlab preview|play <seed.json> [options]
  seedlab version
  seedlab help

Common options:
  --backend gpu|cpu     execution backend (default: seed execution.backend)
  --width N --height N  override output resolution
  --scale F             render scale relative to seed resolution (0.25..2)
  --threads N           CPU backend worker threads (default: hardware concurrency)
  --samples N           spatial AA samples per pixel, 1..16 (default: seed execution.samples)
  --time S              simulation time in seconds for render/benchmark (default 0)
  --shaders DIR         directory containing compiled .spv shaders
  --validate            enable Vulkan validation layers (needs tools/VulkanSDK)
  --json FILE           write a JSON report (benchmark)

Render options:
  --output FILE.png     required PNG output path

Benchmark options:
  --warmup N            warmup renders (default 3)
  --frames N            measured renders (default 20)

Experiment options:
  --output DIR          experiment directory (default experiments/run)
  --candidates N        number of generated candidates (default 6)
  --seed N              deterministic experiment seed (default 1)
  --warmup N            warmup renders per candidate (default 1)
  --frames N            measured renders per candidate (default 3)

Generate options (deterministic procedural motifs -> strict v13 seeds):
  --list-motifs         list available motifs and exit
  --list-providers      list approved optional LLM authoring providers and exit
  --motif NAME          motif to generate (default volcanic-coast)
  --prompt TEXT         author a seed from TEXT with an optional LLM adapter (offline authoring only)
  --provider NAME       deepseek (DeepSeek V4.1 Flash 1214), claude (Claude Sonnet 5.6) or
                        opencode (DeepSeek through the OpenCode CLI and its subscription)
  --seed N              base seed number (default 1)
  --variants K          number of similar-but-different variants (default 1)
  --attempts N          max LLM authoring/repair attempts, 1..16 (default 3)
  --output PATH         output .json (single) or directory (variants); default generated/ with --sheet
  --sheet FILE.png      render a contact sheet of the generated variants (with labels)
  --sheet-columns N     contact-sheet columns, 1..16 (default 3)
  --time S              simulation time for contact-sheet tiles in seconds (default 3)
  --backend gpu|cpu     contact-sheet render backend (default gpu)
  --shaders DIR         shaders directory for contact-sheet rendering
  --validate            enable Vulkan validation layers for contact-sheet rendering

Synthesize options (bounded loop: goal -> candidates -> validate -> render/measure -> archive; never writes seeds/):
  --prompt TEXT         goal intent (required; recorded as data, never executed as code)
  --provider NAME       optional offline LLM provider (deepseek|claude|opencode); omit for deterministic candidates
  --proposer NAME       proposer: procedural (default), mutations, crossover, or with --provider:
                        ai (proposes combinations of already registered operators via an approved LLM)
  --motif NAME          procedural motif for --proposer procedural (default volcanic-coast)
  --base-seed PATH      strict v13 parent seed for mutations/crossover (archived as base.seed.json; not auto-reference)
  --partner-seed PATH   second strict v13 parent for --proposer crossover (archived as partner.seed.json)
  --mutation-space NAME mutation space for --proposer mutations: execution (default), visual, mixed or world (guided rounds allowed)
  --mutations N         world changes per child: --mutation-space world 1..8, crossover 0..8 (default 1)
  --min-difference F    redraw world/crossover children (or reject an ai proposal) whose changed-pixel fraction
                        to parents/earlier children is below F (0..1, or 'default': crossover 0.05, else 0.003);
                        unset only records it
  --variants N          candidates per round, 1..8 (default 2)
  --rounds N            proposal rounds, 1..2 (default 1; >1 requires --provider and feeds results forward)
  --attempts N          LLM authoring/repair attempts per candidate, 1..16 (default 3)
  --seed N              base seed number (default 1)
  --reference-seed PATH optional explicit reference seed rendered by the runtime for fidelity metrics
  --max-wall-ms F       hard constraint on mean wall time per render (ms)
  --max-gpu-ms F        hard constraint on mean GPU pass time (ms; unverified without valid GPU timestamps)
  --objectives LIST     comma list: wall_ms, gpu_ms, mae, ssim, edge_mae (default wall_ms, plus mae with reference)
  --warmup N            warmup renders per candidate (default 1)
  --frames N            timed renders per candidate (default 3)
  --output DIR          synthesis archive directory (default experiments/synthesis)
  --sheet-columns N     contact-sheet columns, 1..16 (default 3)
  plus common render options (--backend, --width/--height/--scale/--threads/--samples/--time, --shaders, --validate)

Video options (requires ffmpeg with libx264 on PATH or --ffmpeg):
  --output FILE.mp4     video output path (default seedlab.mp4)
  --seconds F           duration in seconds (default seed animation.duration_seconds)
  --fps N               frames per second, 1..120 (default seed animation.fps)
  --start S             start time in seconds (default 0)
  --ffmpeg PATH         ffmpeg executable to use (default: ffmpeg)

Preview options:
  --no-hud              start with the on-screen controls/status panel hidden
  --fullscreen          start in fullscreen
  --no-vsync            disable vsync (uncapped preview, higher FPS)
  --samples N           override AA samples (e.g. 1 for fastest live preview)

Preview keys (shown in the built-in HUD; F1 or ? toggles help overlay):
  Space pause/play, Left/Right sun azimuth, Up/Down sun elevation, +/- exposure,
  [ / ] playback speed, , / . scrub time (pauses), mouse drag orbit, wheel zoom,
  E erosion on/off (v11 shallow seeds), F fullscreen, R reset, S save preview.png,
  H/Tab toggle HUD, F1/? help, Esc quit
)";

[[nodiscard]] std::string compilerString() {
#if defined(_MSC_VER)
    return "MSVC " + std::to_string(_MSC_VER);
#elif defined(__clang__)
    return "Clang " + std::string(__clang_version__);
#elif defined(__GNUC__)
    return "GCC " + std::to_string(__GNUC__) + "." + std::to_string(__GNUC_MINOR__);
#else
    return "unknown compiler";
#endif
}

[[nodiscard]] std::uint32_t parseU32(const std::string& text, const std::string& name) {
    std::uint32_t value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
        throw std::runtime_error(name + " expects a non-negative integer (got '" + text + "')");
    return value;
}

[[nodiscard]] std::uint64_t parseU64(const std::string& text, const std::string& name) {
    std::uint64_t value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
        throw std::runtime_error(name + " expects a non-negative integer (got '" + text + "')");
    return value;
}

[[nodiscard]] float parseFloat(const std::string& text, const std::string& name) {
    float value = 0.0f;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || !std::isfinite(value))
        throw std::runtime_error(name + " expects a number (got '" + text + "')");
    return value;
}

[[nodiscard]] std::filesystem::path executableDir(const char* argv0) {
    std::error_code ec;
    std::filesystem::path path = std::filesystem::absolute(argv0, ec);
    if (ec)
        path = argv0;
    path = path.lexically_normal();
    return path.parent_path();
}

[[nodiscard]] std::string resolveShaderDir(const char* argv0, const std::string& overrideDir) {
    std::vector<std::filesystem::path> candidates;
    if (!overrideDir.empty())
        candidates.emplace_back(overrideDir);
    if (const char* env = std::getenv("SEEDLAB_SHADERS"); env && *env)
        candidates.emplace_back(env);
    candidates.push_back(executableDir(argv0) / "shaders");
    candidates.push_back(std::filesystem::current_path() / "shaders");
    for (const auto& candidate : candidates)
        if (std::filesystem::exists(candidate / "landscape.main.spv"))
            return candidate.string();
    return (executableDir(argv0) / "shaders").string();
}

[[nodiscard]] std::string formatMetric(double value, int precision = 3) {
    if (std::isinf(value))
        return "inf";
    if (std::isnan(value))
        return "n/a";
    char buffer[64]{};
    std::snprintf(buffer, sizeof buffer, "%.*f", precision, value);
    return buffer;
}

void printSeedErrors(const std::vector<std::string>& errors) {
    for (const auto& error : errors)
        std::fprintf(stderr, "  error: %s\n", error.c_str());
}

[[nodiscard]] seed::Seed loadSeedOrThrow(const std::string& path) {
    const seed::LoadResult loaded = seed::loadSeedFile(path);
    if (!loaded.ok()) {
        std::fprintf(stderr, "seed validation failed for %s:\n", path.c_str());
        printSeedErrors(loaded.errors);
        throw std::runtime_error("invalid seed");
    }
    return *loaded.seed;
}

[[nodiscard]] runtime::Backend selectBackend(const seed::Seed& seed, const std::string& overrideBackend) {
    const std::string name = seed::backendOrDefault(seed, overrideBackend);
    const auto backend = runtime::parseBackend(name);
    if (!backend)
        throw std::runtime_error("unknown backend '" + name + "' (expected gpu or cpu)");
    return *backend;
}

struct CommonOptions {
    std::string backend;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    float scale = 0.0f;
    unsigned threads = 0;
    std::uint32_t samples = 0;
    float time = 0.0f;
    std::string shaders;
    bool validate = false;
};

void applyCommonOption(const std::string& arg, int& i, int argc, char** argv, CommonOptions& options, bool& handled,
                       const std::string& value = {}) {
    handled = true;
    if (arg == "--backend") options.backend = value;
    else if (arg == "--width") options.width = parseU32(value, "--width");
    else if (arg == "--height") options.height = parseU32(value, "--height");
    else if (arg == "--scale") {
        options.scale = parseFloat(value, "--scale");
        if (options.scale < 0.25f || options.scale > 2.0f)
            throw std::runtime_error("--scale must be in [0.25, 2]");
    } else if (arg == "--threads") options.threads = parseU32(value, "--threads");
    else if (arg == "--samples") {
        options.samples = parseU32(value, "--samples");
        if (options.samples < 1 || options.samples > 16)
            throw std::runtime_error("--samples must be in [1, 16]");
    } else if (arg == "--time") {
        options.time = parseFloat(value, "--time");
        if (options.time < 0.0f || options.time > 1000000.0f)
            throw std::runtime_error("--time must be in [0, 1000000]");
    } else if (arg == "--shaders") options.shaders = value;
    else if (arg == "--validate") options.validate = true;
    else handled = false;
    (void)i;
    (void)argc;
    (void)argv;
}

[[nodiscard]] bool needsValue(const std::string& arg) {
    return arg == "--backend" || arg == "--width" || arg == "--height" || arg == "--scale" || arg == "--threads" ||
           arg == "--samples" || arg == "--time" || arg == "--shaders";
}

// ---------------------------------------------------------------------------------------------------------------
// info
// ---------------------------------------------------------------------------------------------------------------
int cmdInfo() {
    std::cout << "SeedLab " << SEEDLAB_VERSION << "\n";
    std::cout << "  purpose: discover, execute, measure and optimize computational seeds\n";
    std::cout << "  seed format: " << seed::FORMAT << " v" << seed::VERSION << " (domains: " << seed::DOMAIN_LANDSCAPE << ")\n";
    std::cout << "  compiler: " << compilerString() << " (C++23)\n";
    std::cout << "  cpu: " << std::max(1u, std::thread::hardware_concurrency()) << " hardware threads\n";
    std::cout << "  backends: cpu (reference), gpu (Vulkan 1.3 compute + Slang SPIR-V)\n";
    std::cout << "  energy measurement: not available (no counter exposed through Vulkan)\n";

    try {
        graphics::Device device;
        device.init(nullptr, false);
        const auto& p = device.properties;
        std::cout << "  gpu: " << p.deviceName << "\n";
        std::cout << "    api: Vulkan " << VK_API_VERSION_MAJOR(p.apiVersion) << "." << VK_API_VERSION_MINOR(p.apiVersion)
                  << "." << VK_API_VERSION_PATCH(p.apiVersion) << "\n";
        std::cout << "    driver: " << device.driverName << " " << device.driverInfo << "\n";
        std::cout << "    device type: "
                  << (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? "discrete"
                      : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? "integrated"
                                                                                : "other")
                  << "\n";
        std::cout << "    memory budget extension: " << (device.memoryBudget ? "yes" : "no") << "\n";
        std::cout << "    timestamps: " << (device.timestampSupported ? "yes" : "no") << "\n";
        device.destroy();
    } catch (const std::exception& e) {
        std::cout << "  gpu: unavailable (" << e.what() << ")\n";
    }
    std::cout << "  usage: seedlab help\n";
    return 0;
}

int cmdVersion() {
    std::cout << "SeedLab " << SEEDLAB_VERSION << " (seed format " << seed::FORMAT << " v" << seed::VERSION << ")\n";
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// validate
// ---------------------------------------------------------------------------------------------------------------
int cmdValidate(int argc, char** argv) {
    bool canonical = false;
    std::vector<std::string> positional;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--canonical") canonical = true;
        else if (arg == "--help" || arg == "-h") { std::cout << "Usage: seedlab validate <seed.json> [--canonical]\n"; return 0; }
        else if (!arg.empty() && arg[0] == '-') throw std::runtime_error("unknown option " + arg);
        else positional.push_back(arg);
    }
    if (positional.size() != 1)
        throw std::runtime_error("validate expects exactly one seed file");
    const seed::LoadResult loaded = seed::loadSeedFile(positional[0]);
    if (!loaded.ok()) {
        std::fprintf(stderr, "invalid seed %s:\n", positional[0].c_str());
        printSeedErrors(loaded.errors);
        return 1;
    }
    const seed::Seed& s = *loaded.seed;
    if (canonical) {
        std::cout << seed::canonicalJson(s) << "\n";
        return 0;
    }
    std::cout << "valid seed\n";
    std::cout << "  file: " << positional[0] << "\n";
    std::cout << "  seed id: " << seed::seedId(s) << "\n";
    std::cout << "  name: " << s.id << "\n";
    std::cout << "  domain: " << s.domain << " (format " << s.format << " v" << s.version << ")\n";
    std::cout << "  default backend: " << s.execution.backend << "\n";
    std::cout << "  resolution: " << s.resolution.width << "x" << s.resolution.height << " (scale "
              << s.execution.renderScale << ")\n";
    std::cout << "  canonical bytes: " << seed::canonicalJson(s).size() << "\n";
    std::cout << "  description: " << s.description << "\n";
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// render
// ---------------------------------------------------------------------------------------------------------------
int cmdRender(int argc, char** argv, const char* argv0) {
    CommonOptions common;
    std::string output;
    std::vector<std::string> positional;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") { std::cout << USAGE; return 0; }
        if (arg == "--output" || arg == "-o") {
            if (i + 1 >= argc) throw std::runtime_error(arg + " needs a value");
            output = argv[++i];
            continue;
        }
        if (needsValue(arg)) {
            if (i + 1 >= argc) throw std::runtime_error(arg + " needs a value");
            const std::string value = argv[++i];
            bool handled = false;
            applyCommonOption(arg, i, argc, argv, common, handled, value);
            continue;
        }
        bool handled = false;
        applyCommonOption(arg, i, argc, argv, common, handled);
        if (handled) continue;
        if (!arg.empty() && arg[0] == '-') throw std::runtime_error("unknown option " + arg);
        positional.push_back(arg);
    }
    if (positional.size() != 1)
        throw std::runtime_error("render expects exactly one seed file");
    if (output.empty())
        throw std::runtime_error("render requires --output <file.png>");

    const seed::Seed seed = loadSeedOrThrow(positional[0]);
    const runtime::Backend backend = selectBackend(seed, common.backend);
    const std::string shaderDir = resolveShaderDir(argv0, common.shaders);
    runtime::RenderOptions options;
    options.width = common.width;
    options.height = common.height;
    options.scale = common.scale;
    options.threads = common.threads;
    options.samples = common.samples;
    options.time = common.time;

    runtime::Session session(backend, shaderDir, common.validate);
    const runtime::RenderOutcome outcome = session.render(seed, options, true);
    if (!graphics::writePng(output.c_str(), outcome.image.rgba.data(), outcome.image.width, outcome.image.height))
        throw std::runtime_error("cannot write PNG '" + output + "'");

    const runtime::RenderReport& r = outcome.report;
    const std::string id = seed::seedId(seed);
    const std::string hash = optimization::imageHash(outcome.image);
    std::cout << "seedlab render\n";
    std::cout << "  seed: " << positional[0] << "\n";
    std::cout << "  seed id: " << id << "\n";
    std::cout << "  backend: " << runtime::backendName(r.backend) << " (" << r.deviceName << ")\n";
    std::cout << "  api: " << r.apiVersion << "\n";
    std::cout << "  driver: " << r.driverInfo << "\n";
    std::cout << "  resolution: " << r.width << "x" << r.height << " | samples: " << r.samples
              << " (spatial AA) | time: " << formatMetric(r.time, 2) << " s\n";
    std::cout << "  wall time: " << formatMetric(r.wallMs) << " ms\n";
    if (r.gpuTimingValid)
        std::cout << "  gpu pass time: " << formatMetric(r.gpuMs) << " ms (Vulkan timestamp)\n";
    std::cout << "  host memory: " << formatMetric(static_cast<double>(r.hostMemoryBytes) / (1024.0 * 1024.0), 2)
              << " MiB (framebuffer)\n";
    if (r.backend == runtime::Backend::Gpu) {
        std::cout << "  gpu allocated: " << formatMetric(static_cast<double>(r.gpuAllocatedBytes) / (1024.0 * 1024.0), 2)
                  << " MiB (targets + readback + uniforms)\n";
        std::cout << "  vram used (process): "
                  << (r.vramUsedMiB >= 0.0 ? formatMetric(r.vramUsedMiB, 1) + " MiB" : std::string("unavailable"))
                  << "\n";
    }
    std::cout << "  image hash: " << hash << "\n";
    std::cout << "  output: " << output << " (" << outcome.image.width << "x" << outcome.image.height << " PNG)\n";
    std::cout << "  reproducibility: seed id + backend + resolution + image hash identify this result\n";
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// benchmark
// ---------------------------------------------------------------------------------------------------------------
int cmdBenchmark(int argc, char** argv, const char* argv0) {
    CommonOptions common;
    std::string jsonPath;
    int warmup = 3;
    int frames = 20;
    std::vector<std::string> positional;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") { std::cout << USAGE; return 0; }
        if (arg == "--json") {
            if (i + 1 >= argc) throw std::runtime_error(arg + " needs a value");
            jsonPath = argv[++i];
            continue;
        }
        if (arg == "--warmup") {
            if (i + 1 >= argc) throw std::runtime_error(arg + " needs a value");
            warmup = static_cast<int>(parseU32(argv[++i], arg));
            continue;
        }
        if (arg == "--frames") {
            if (i + 1 >= argc) throw std::runtime_error(arg + " needs a value");
            frames = static_cast<int>(parseU32(argv[++i], arg));
            if (frames < 1) throw std::runtime_error("--frames must be at least 1");
            continue;
        }
        if (needsValue(arg)) {
            if (i + 1 >= argc) throw std::runtime_error(arg + " needs a value");
            const std::string value = argv[++i];
            bool handled = false;
            applyCommonOption(arg, i, argc, argv, common, handled, value);
            continue;
        }
        bool handled = false;
        applyCommonOption(arg, i, argc, argv, common, handled);
        if (handled) continue;
        if (!arg.empty() && arg[0] == '-') throw std::runtime_error("unknown option " + arg);
        positional.push_back(arg);
    }
    if (positional.size() != 1)
        throw std::runtime_error("benchmark expects exactly one seed file");

    const seed::Seed seed = loadSeedOrThrow(positional[0]);
    const runtime::Backend backend = selectBackend(seed, common.backend);
    const std::string shaderDir = resolveShaderDir(argv0, common.shaders);
    runtime::RenderOptions options;
    options.width = common.width;
    options.height = common.height;
    options.scale = common.scale;
    options.threads = common.threads;
    options.samples = common.samples;
    options.time = common.time;

    runtime::Session session(backend, shaderDir, common.validate);
    const optimization::BenchmarkResult r =
        optimization::runBenchmark(session, seed, options, warmup, frames);

    std::cout << "seedlab benchmark\n";
    std::cout << "  seed: " << positional[0] << "\n";
    std::cout << "  seed id: " << r.seedId << "\n";
    std::cout << "  backend: " << runtime::backendName(r.backend) << " (" << r.deviceName << ")\n";
    std::cout << "  api: " << r.apiVersion << " | driver: " << r.driverInfo << "\n";
    std::cout << "  resolution: " << r.width << "x" << r.height << " | samples: " << r.samples
              << " | time: " << formatMetric(r.time, 2) << " s | warmup: " << r.warmup
              << " | frames: " << r.frames << "\n";
    std::cout << "  wall ms: mean " << formatMetric(r.wallMs.mean) << ", median " << formatMetric(r.wallMs.median)
              << ", p95 " << formatMetric(r.wallMs.p95) << ", min " << formatMetric(r.wallMs.min) << ", max "
              << formatMetric(r.wallMs.max) << "\n";
    if (r.gpuTimingValid)
        std::cout << "  gpu ms:  mean " << formatMetric(r.gpuMs.mean) << ", median " << formatMetric(r.gpuMs.median)
                  << ", p95 " << formatMetric(r.gpuMs.p95) << ", min " << formatMetric(r.gpuMs.min) << ", max "
                  << formatMetric(r.gpuMs.max) << " (Vulkan timestamp)\n";
    else
        std::cout << "  gpu ms:  unavailable\n";
    std::cout << "  throughput: " << formatMetric(r.mpixPerSec, 2) << " MPix/s ("
              << formatMetric(r.wallMs.mean > 0.0 ? 1000.0 / r.wallMs.mean : 0.0, 1) << " fps from mean wall time)\n";
    std::cout << "  host memory: " << formatMetric(static_cast<double>(r.hostMemoryBytes) / (1024.0 * 1024.0), 2)
              << " MiB (framebuffer readback)\n";
    if (r.backend == runtime::Backend::Gpu) {
        std::cout << "  gpu allocated: " << formatMetric(static_cast<double>(r.gpuAllocatedBytes) / (1024.0 * 1024.0), 2)
                  << " MiB (targets + readback + uniforms)\n";
        std::cout << "  vram used (process): "
                  << (r.vramUsedMiB >= 0.0 ? formatMetric(r.vramUsedMiB, 1) + " MiB" : std::string("unavailable"))
                  << "\n";
    }
    if (r.energyMeasured) {
        std::cout << "  energy: " << formatMetric(r.gpuPowerMeanW, 1) << " W mean GPU board power ("
                  << formatMetric(r.gpuPowerMinW, 1) << "-" << formatMetric(r.gpuPowerMaxW, 1) << " W, "
                  << r.powerSamples << " NVML samples), " << formatMetric(r.energyJoulesPerFrame, 3)
                  << " J/frame, " << formatMetric(r.energyJoulesTotal, 2) << " J over timed loop"
                  << " (includes GPU idle/desktop draw)\n";
    } else {
        std::cout << "  energy: not measured (NVML/sensor unavailable or software Vulkan device)\n";
    }
    std::cout << "  image hash: " << r.imageHash << "\n";
    std::cout << "  deterministic: " << (r.deterministic ? "yes" : "NO") << "\n";

    if (!jsonPath.empty()) {
        std::ofstream file(jsonPath, std::ios::binary);
        if (!file)
            throw std::runtime_error("cannot write '" + jsonPath + "'");
        file << optimization::benchmarkJson(r);
        std::cout << "  json: " << jsonPath << "\n";
    }
    return r.deterministic ? 0 : 2;
}

// ---------------------------------------------------------------------------------------------------------------
// experiment
// ---------------------------------------------------------------------------------------------------------------
int cmdExperiment(int argc, char** argv, const char* argv0) {
    CommonOptions common;
    std::string outputDir = "experiments/run";
    std::uint32_t candidates = 6;
    std::uint64_t experimentSeed = 1;
    int warmup = 1;
    int frames = 3;
    std::vector<std::string> positional;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") { std::cout << USAGE; return 0; }
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error(arg + " needs a value");
            return argv[++i];
        };
        if (arg == "--output" || arg == "-o") { outputDir = value(); continue; }
        if (arg == "--candidates") { candidates = parseU32(value(), arg); continue; }
        if (arg == "--seed") { experimentSeed = parseU64(value(), arg); continue; }
        if (arg == "--warmup") { warmup = static_cast<int>(parseU32(value(), arg)); continue; }
        if (arg == "--frames") {
            frames = static_cast<int>(parseU32(value(), arg));
            if (frames < 1) throw std::runtime_error("--frames must be at least 1");
            continue;
        }
        if (needsValue(arg)) {
            const std::string v = value();
            bool handled = false;
            applyCommonOption(arg, i, argc, argv, common, handled, v);
            continue;
        }
        bool handled = false;
        applyCommonOption(arg, i, argc, argv, common, handled);
        if (handled) continue;
        if (!arg.empty() && arg[0] == '-') throw std::runtime_error("unknown option " + arg);
        positional.push_back(arg);
    }
    if (positional.size() != 1)
        throw std::runtime_error("experiment expects exactly one seed file");
    if (candidates == 0)
        throw std::runtime_error("--candidates must be at least 1");

    const seed::Seed seed = loadSeedOrThrow(positional[0]);
    const runtime::Backend backend = selectBackend(seed, common.backend);
    const std::string shaderDir = resolveShaderDir(argv0, common.shaders);
    runtime::RenderOptions options;
    options.width = common.width;
    options.height = common.height;
    options.scale = common.scale;
    options.threads = common.threads;
    options.samples = common.samples;
    options.time = common.time;

    runtime::Session session(backend, shaderDir, common.validate);
    const optimization::ExperimentResult r =
        optimization::runExperiment(session, seed, options, candidates, experimentSeed, warmup, frames, outputDir);

    std::cout << "seedlab experiment\n";
    std::cout << "  seed: " << positional[0] << " (id " << r.baseSeedId << ")\n";
    std::cout << "  backend: " << runtime::backendName(r.baselineReport.backend) << " ("
              << r.baselineReport.deviceName << ")\n";
    std::cout << "  resolution: " << r.width << "x" << r.height << " | samples: " << r.samples
              << " | experiment seed: " << r.experimentSeed << " | candidates: " << r.candidates.size() << "/"
              << r.requestedCandidates << "\n";
    std::cout << "  score: " << r.scoreFormula << " (lower is better; raw metrics preserved)\n";
    std::cout << "  baseline: wall " << formatMetric(r.baseWallMs.mean) << " ms";
    if (r.baseGpuTimingValid)
        std::cout << ", gpu " << formatMetric(r.baseGpuMs.mean) << " ms";
    std::cout << ", image " << r.baseImageHash.substr(0, 16) << "...\n\n";

    std::printf("  %-14s %-42s %10s %10s %10s %9s %7s %9s %10s %6s %5s\n", "label", "mutation", "wall_ms", "gpu_ms",
                "mae", "psnr_db", "ssim", "edge_mae", "score", "pareto", "det");
    for (const auto& c : r.candidates) {
        const std::string wall = formatMetric(c.wallMs.mean);
        const std::string gpu = c.gpuTimingValid ? formatMetric(c.gpuMs.mean) : "-";
        const std::string psnr = formatMetric(c.metrics.psnrDb, 2);
        std::printf("  %-14s %-42s %10s %10s %10s %9s %7s %9s %10s %6s %5s\n", c.label.c_str(), c.mutation.c_str(),
                    wall.c_str(), gpu.c_str(), formatMetric(c.metrics.meanAbsError, 5).c_str(), psnr.c_str(),
                    formatMetric(c.metrics.ssim, 4).c_str(), formatMetric(c.metrics.edgeMeanAbsError, 5).c_str(),
                    formatMetric(c.score).c_str(), c.pareto ? "yes" : "no", c.deterministic ? "yes" : "NO");
    }

    const auto& best = r.candidates[static_cast<std::size_t>(r.bestIndex)];
    const auto frontier = std::count_if(r.candidates.begin(), r.candidates.end(),
                                        [](const auto& c) { return c.pareto; });
    std::cout << "\n  best: " << best.label << " (" << best.mutation << ")\n";
    std::cout << "  pareto frontier: " << frontier << " of " << r.candidates.size() << " candidates\n";
    std::cout << "  preserved: " << (r.outputDir / "best.seed.json").string() << " and "
              << (r.outputDir / "best.png").string() << "\n";
    std::cout << "  record: " << (r.outputDir / "experiment.json").string() << "\n";
    return 0;
}


// ---------------------------------------------------------------------------------------------------------------
// video (renders a deterministic frame sequence and pipes raw RGBA frames to ffmpeg)
// ---------------------------------------------------------------------------------------------------------------
[[nodiscard]] std::string quoteShell(const std::string& text) {
    if (text.find_first_of(" \t&()^") == std::string::npos)
        return text;
    std::string out = "\"";
    for (char c : text) {
        if (c == '"')
            out += "\\\"";
        else
            out += c;
    }
    out += "\"";
    return out;
}

int cmdVideo(int argc, char** argv, const char* argv0) {
    CommonOptions common;
    std::string output = "seedlab.mp4";
    std::string ffmpeg = "ffmpeg";
    float secondsOverride = 0.0f;
    std::uint32_t fpsOverride = 0;
    float start = 0.0f;
    std::vector<std::string> positional;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") { std::cout << USAGE; return 0; }
        if (arg == "--output" || arg == "-o" || arg == "--ffmpeg" || arg == "--seconds" || arg == "--fps" ||
            arg == "--start") {
            if (i + 1 >= argc) throw std::runtime_error(arg + " needs a value");
            const std::string value = argv[++i];
            if (arg == "--output" || arg == "-o") output = value;
            else if (arg == "--ffmpeg") ffmpeg = value;
            else if (arg == "--seconds") {
                secondsOverride = parseFloat(value, "--seconds");
                if (secondsOverride <= 0.0f || secondsOverride > 600.0f)
                    throw std::runtime_error("--seconds must be in (0, 600]");
            } else if (arg == "--fps") {
                fpsOverride = parseU32(value, "--fps");
                if (fpsOverride < 1 || fpsOverride > 120) throw std::runtime_error("--fps must be in [1, 120]");
            } else {
                start = parseFloat(value, "--start");
                if (start < 0.0f) throw std::runtime_error("--start must be >= 0");
            }
            continue;
        }
        if (needsValue(arg)) {
            if (i + 1 >= argc) throw std::runtime_error(arg + " needs a value");
            const std::string value = argv[++i];
            bool handled = false;
            applyCommonOption(arg, i, argc, argv, common, handled, value);
            if (!handled) throw std::runtime_error("unknown option " + arg);
            continue;
        }
        bool handled = false;
        applyCommonOption(arg, i, argc, argv, common, handled);
        if (handled) continue;
        if (!arg.empty() && arg[0] == '-') throw std::runtime_error("unknown option " + arg);
        positional.push_back(arg);
    }
    if (positional.size() != 1)
        throw std::runtime_error("video expects exactly one seed file");

    const seed::Seed seed = loadSeedOrThrow(positional[0]);
    const runtime::Backend backend = selectBackend(seed, common.backend);
    const std::string shaderDir = resolveShaderDir(argv0, common.shaders);
    const float seconds = secondsOverride > 0.0f ? secondsOverride : seed.animation.durationSeconds;
    const std::uint32_t fps = fpsOverride != 0 ? fpsOverride : seed.animation.fps;
    if (seconds <= 0.0f || fps == 0)
        throw std::runtime_error("video has an invalid duration or fps");

    runtime::RenderOptions options;
    options.width = common.width;
    options.height = common.height;
    options.scale = common.scale;
    options.threads = common.threads;
    options.samples = common.samples;
    const runtime::Resolution resolved = runtime::resolveResolution(seed, options);
    // H.264 yuv420p requires even dimensions.
    const std::uint32_t width = std::max(16u, resolved.width & ~1u);
    const std::uint32_t height = std::max(16u, resolved.height & ~1u);
    options.width = width;
    options.height = height;
    const long long totalFrames = std::max(1LL, static_cast<long long>(std::llround(static_cast<double>(seconds) * fps)));

    std::string program = quoteShell(ffmpeg);
#ifdef _WIN32
    if (ffmpeg.find_first_of(" \t") != std::string::npos)
        program = "call " + program; // cmd /c strips outer quotes if the command starts with a quoted path
#endif
    const std::string command = program + " -hide_banner -loglevel error -y -f rawvideo -pixel_format rgba" +
                                " -video_size " + std::to_string(width) + "x" + std::to_string(height) + " -framerate " +
                                std::to_string(fps) + " -i - -c:v libx264 -preset veryfast -crf 18 -pix_fmt yuv420p" +
                                " -movflags +faststart -an " + quoteShell(output);
#ifdef _WIN32
    std::FILE* pipe = _popen(command.c_str(), "wb");
#else
    std::FILE* pipe = popen(command.c_str(), "w");
#endif
    if (!pipe)
        throw std::runtime_error("cannot launch ffmpeg ('" + ffmpeg + "'); install ffmpeg or pass --ffmpeg PATH");

    runtime::Session session(backend, shaderDir, common.validate);
    std::cout << "seedlab video\n  seed: " << positional[0] << "\n  seed id: " << seed::seedId(seed) << "\n"
              << "  backend: " << runtime::backendName(backend) << " (" << session.deviceName() << ")\n"
              << "  resolution: " << width << "x" << height << " | samples: " << runtime::resolveSamples(seed, options)
              << " | fps: " << fps << " | frames: " << totalFrames << " | duration: " << formatMetric(seconds, 2)
              << " s\n";

    const auto started = std::chrono::steady_clock::now();
    bool writeOk = true;
    const long long progressStep = std::max(1LL, totalFrames / 10);
    for (long long frame = 0; frame < totalFrames && writeOk; ++frame) {
        options.time = start + static_cast<float>(frame) / static_cast<float>(fps);
        const runtime::RenderOutcome outcome = session.render(seed, options, true);
        if (outcome.image.width != width || outcome.image.height != height) {
            writeOk = false;
            break;
        }
        if (std::fwrite(outcome.image.rgba.data(), 1, outcome.image.rgba.size(), pipe) != outcome.image.rgba.size()) {
            writeOk = false;
            break;
        }
        if ((frame + 1) % progressStep == 0 || frame + 1 == totalFrames)
            std::cout << "  frame " << (frame + 1) << "/" << totalFrames << " (t=" << formatMetric(options.time, 2)
                      << " s)\n";
    }
#ifdef _WIN32
    const int closeResult = _pclose(pipe);
#else
    const int closeResult = pclose(pipe);
#endif
    if (!writeOk)
        throw std::runtime_error("failed while writing frames to ffmpeg (check --output path and ffmpeg)");
    if (closeResult != 0)
        throw std::runtime_error("ffmpeg exited with code " + std::to_string(closeResult) + " (use --ffmpeg PATH)");
    const auto finished = std::chrono::steady_clock::now();
    const double elapsedMs = std::chrono::duration<double, std::milli>(finished - started).count();
    std::cout << "  elapsed: " << formatMetric(elapsedMs / 1000.0, 2) << " s | average frame: "
              << formatMetric(elapsedMs / static_cast<double>(totalFrames), 2) << " ms\n"
              << "  output: " << output << "\n";
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// preview (optional windowed frontend; CLI remains primary)
// ---------------------------------------------------------------------------------------------------------------
struct PreviewContext {
    SDL_Window* window = nullptr;
    graphics::Device device;
    graphics::Swapchain swapchain;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    graphics::Buffer hudBuffer;
    int hudWidth = 0;
    int hudHeight = 0;

    void cleanup() {
        if (device.handle)
            vkDeviceWaitIdle(device.handle);
        swapchain.destroy(device);
        if (fence) vkDestroyFence(device.handle, fence, nullptr);
        if (acquired) vkDestroySemaphore(device.handle, acquired, nullptr);
        if (commandPool) vkDestroyCommandPool(device.handle, commandPool, nullptr);
        if (hudBuffer.handle)
            device.destroy(hudBuffer);
        device.destroy();
        if (window) SDL_DestroyWindow(window);
    }
};

int cmdPreview(int argc, char** argv, const char* argv0) {
    CommonOptions common;
    bool hudEnabled = true;
    bool previewFullscreen = false;
    bool previewVsync = true;
    std::uint32_t windowWidth = 0;
    std::uint32_t windowHeight = 0;
    std::vector<std::string> positional;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") { std::cout << USAGE; return 0; }
        if (arg == "--no-hud") { hudEnabled = false; continue; }
        if (arg == "--fullscreen") { previewFullscreen = true; continue; }
        if (arg == "--no-vsync") { previewVsync = false; continue; }
        if (needsValue(arg)) {
            if (i + 1 >= argc) throw std::runtime_error(arg + " needs a value");
            const std::string value = argv[++i];
            bool handled = false;
            applyCommonOption(arg, i, argc, argv, common, handled, value);
            continue;
        }
        bool handled = false;
        applyCommonOption(arg, i, argc, argv, common, handled);
        if (handled) continue;
        if (!arg.empty() && arg[0] == '-') throw std::runtime_error("unknown option " + arg);
        positional.push_back(arg);
    }
    if (positional.empty())
        throw std::runtime_error("preview expects one or more seed files or a directory of *.seed.json files");
    windowWidth = common.width;
    windowHeight = common.height;

    std::vector<std::filesystem::path> seedPaths;
    for (const std::string& entry : positional) {
        std::error_code ec;
        if (std::filesystem::is_directory(entry, ec)) {
            std::vector<std::filesystem::path> found;
            for (const auto& item : std::filesystem::directory_iterator(entry, ec)) {
                if (item.is_regular_file(ec) && item.path().filename().string().ends_with(".seed.json"))
                    found.push_back(item.path());
            }
            std::sort(found.begin(), found.end());
            if (found.empty())
                throw std::runtime_error("no *.seed.json files in directory '" + entry + "'");
            seedPaths.insert(seedPaths.end(), found.begin(), found.end());
        } else {
            seedPaths.emplace_back(entry);
        }
    }
    std::vector<seed::Seed> gallery;
    std::vector<std::string> seedNames;
    gallery.reserve(seedPaths.size());
    seedNames.reserve(seedPaths.size());
    for (const auto& seedPath : seedPaths) {
        gallery.push_back(loadSeedOrThrow(seedPath.string()));
        seedNames.push_back(seedPath.filename().string());
    }
    const std::string shaderDir = resolveShaderDir(argv0, common.shaders);
    std::size_t selectedSeed = 0;
    seed::Seed current = gallery[0];

    if (!SDL_Init(SDL_INIT_VIDEO))
        throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());

    PreviewContext ctx;
    const seed::Seed& firstSeed = gallery[0];
    const std::uint32_t w = windowWidth != 0 ? windowWidth : std::min<std::uint32_t>(firstSeed.resolution.width, 1600);
    const std::uint32_t h = windowHeight != 0 ? windowHeight : (windowWidth != 0
        ? static_cast<std::uint32_t>(std::max(16.0, static_cast<double>(windowWidth) * firstSeed.resolution.height /
                                                        firstSeed.resolution.width))
        : std::min<std::uint32_t>(firstSeed.resolution.height, 900));
    ctx.window = SDL_CreateWindow("SeedLab preview", static_cast<int>(w), static_cast<int>(h),
                                  SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!ctx.window) {
        SDL_Quit();
        throw std::runtime_error(std::string("SDL_CreateWindow: ") + SDL_GetError());
    }

    try {
        ctx.device.init(ctx.window, common.validate);
        graphics::GpuRenderer renderer(ctx.device, shaderDir);

        const auto pixelSize = [&]() {
            int pw = 0, ph = 0;
            SDL_GetWindowSizeInPixels(ctx.window, &pw, &ph);
            return VkExtent2D{static_cast<std::uint32_t>(std::max(pw, 0)), static_cast<std::uint32_t>(std::max(ph, 0))};
        };
        if (previewFullscreen)
            SDL_SetWindowFullscreen(ctx.window, true);
        VkExtent2D extent = pixelSize();
        if (extent.width == 0 || extent.height == 0)
            extent = {w, h};
        ctx.swapchain.create(ctx.device, extent, previewVsync);

        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = ctx.device.family;
        VK_CHECK(vkCreateCommandPool(ctx.device.handle, &poolInfo, nullptr, &ctx.commandPool));
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = ctx.commandPool;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(ctx.device.handle, &allocate, &ctx.commandBuffer));
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_CHECK(vkCreateFence(ctx.device.handle, &fenceInfo, nullptr, &ctx.fence));
        VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(ctx.device.handle, &semaphoreInfo, nullptr, &ctx.acquired));

        runtime::RenderOptions startupOptions;
        startupOptions.samples = common.samples;
        const auto erosionSupported = [](const seed::Seed& seed) {
            return seed.version >= 11 && seed.water.model == "shallow";
        };
        std::cout << "SeedLab preview\n"
                  << "  seed: " << seedNames[0] << " (id " << seed::seedId(gallery[0]).substr(0, 16) << "...)\n"
                  << "  seeds: " << gallery.size() << " loaded"
                  << (gallery.size() > 1 ? " (PGUP/PGDN or B/N switches)\n" : " (single)\n")
                  << "  gpu: " << ctx.device.properties.deviceName << "\n"
                  << "  window: " << ctx.swapchain.extent.width << "x" << ctx.swapchain.extent.height
                  << " | samples: " << runtime::resolveSamples(firstSeed, startupOptions)
                  << " | HUD: " << (hudEnabled ? "on (H toggles)" : "off (H toggles)")
                  << " | vsync: " << (previewVsync ? "on" : "off") << "\n"
                  << "  keys: SPACE pause | ARROWS sun | +/- exp | [ ] speed | , . time | PGUP/PGDN seed | DRAG orbit |"
                  << " WHEEL zoom |"
                  << (erosionSupported(firstSeed) ? " E erosion |" : "")
                  << " F fullscreen | R reset | S PNG | H HUD | F1/? help | ESC quit\n"
                  << std::flush;

        bool running = true;
        bool dirty = true;
        bool paused = false;
        bool showHud = hudEnabled;
        bool showHelp = false;
        bool dragging = false;
        constexpr std::array<float, 5> SPEEDS{0.25f, 0.5f, 1.0f, 2.0f, 4.0f};
        int speedIndex = 2;
        bool fullscreen = previewFullscreen;
        float previewTime = 0.0f;
        float smoothedFps = 0.0f;
        Uint64 lastTick = SDL_GetPerformanceCounter();
        bool firstFrame = true;
        while (running) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_EVENT_QUIT) {
                    running = false;
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
                    dragging = true;
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT) {
                    dragging = false;
                } else if (event.type == SDL_EVENT_MOUSE_MOTION && dragging) {
                    const core::Vec3 off = current.camera.position - current.camera.target;
                    const float r = core::length(off);
                    if (r > 1e-4f) {
                        float yaw = std::atan2(off.x, off.z);
                        float pitch = std::asin(std::clamp(off.y / r, -1.0f, 1.0f));
                        yaw -= static_cast<float>(event.motion.xrel) * 0.005f;
                        pitch = std::clamp(pitch + static_cast<float>(event.motion.yrel) * 0.005f, -1.45f, 1.45f);
                        current.camera.position = current.camera.target + core::Vec3{
                            r * std::cos(pitch) * std::sin(yaw), r * std::sin(pitch), r * std::cos(pitch) * std::cos(yaw)};
                        dirty = true;
                    }
                } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
                    const core::Vec3 off = current.camera.position - current.camera.target;
                    const float r = core::length(off);
                    if (r > 1e-4f) {
                        const float newR = std::clamp(r * std::pow(0.88f, static_cast<float>(event.wheel.y)), 3.0f, 2000.0f);
                        current.camera.position = current.camera.target + off * (newR / r);
                        dirty = true;
                    }
                } else if (event.type == SDL_EVENT_KEY_DOWN) {
                    switch (event.key.key) {
                        case SDLK_ESCAPE: running = false; break;
                        case SDLK_LEFT: current.sun.azimuthDegrees -= 5.0f; dirty = true; break;
                        case SDLK_RIGHT: current.sun.azimuthDegrees += 5.0f; dirty = true; break;
                        case SDLK_UP:
                            current.sun.elevationDegrees = std::min(90.0f, current.sun.elevationDegrees + 3.0f);
                            dirty = true;
                            break;
                        case SDLK_DOWN:
                            current.sun.elevationDegrees = std::max(-10.0f, current.sun.elevationDegrees - 3.0f);
                            dirty = true;
                            break;
                        case SDLK_EQUALS: case SDLK_KP_PLUS:
                            current.atmosphere.exposure = std::min(10.0f, current.atmosphere.exposure * 1.08f);
                            dirty = true;
                            break;
                        case SDLK_MINUS: case SDLK_KP_MINUS:
                            current.atmosphere.exposure = std::max(0.05f, current.atmosphere.exposure / 1.08f);
                            dirty = true;
                            break;
                        case SDLK_LEFTBRACKET: speedIndex = std::max(0, speedIndex - 1); dirty = true; break;
                        case SDLK_RIGHTBRACKET: speedIndex = std::min(4, speedIndex + 1); dirty = true; break;
                        case SDLK_E:
                            if (erosionSupported(current)) {
                                current.water.erosion.enabled = !current.water.erosion.enabled;
                                dirty = true;
                            }
                            break;
                        case SDLK_PAGEUP: case SDLK_PAGEDOWN: case SDLK_B: case SDLK_N: {
                            if (gallery.size() > 1) {
                                const bool forward = event.key.key == SDLK_PAGEDOWN || event.key.key == SDLK_N;
                                if (forward)
                                    selectedSeed = (selectedSeed + 1) % gallery.size();
                                else
                                    selectedSeed = (selectedSeed + gallery.size() - 1) % gallery.size();
                                current = gallery[selectedSeed];
                                previewTime = 0.0f;
                                paused = false;
                                dirty = true;
                            }
                            break;
                        }
                        case SDLK_F1: case SDLK_SLASH:
                            showHelp = !showHelp;
                            showHud = showHelp ? true : showHud;
                            dirty = true;
                            break;
                        case SDLK_COMMA: case SDLK_PERIOD: {
                            paused = true;
                            const float step = event.key.key == SDLK_COMMA ? -0.5f : 0.5f;
                            previewTime += step;
                            if (previewTime < 0.0f)
                                previewTime = current.animation.durationSeconds > 0.0f
                                    ? std::max(0.0f, current.animation.durationSeconds + previewTime) : 0.0f;
                            if (current.animation.durationSeconds > 0.0f &&
                                previewTime >= current.animation.durationSeconds)
                                previewTime = std::fmod(previewTime, current.animation.durationSeconds);
                            dirty = true;
                            break;
                        }
                        case SDLK_F:
                            fullscreen = !fullscreen;
                            SDL_SetWindowFullscreen(ctx.window, fullscreen);
                            dirty = true;
                            break;
                        case SDLK_SPACE: paused = !paused; dirty = true; break;
                        case SDLK_R:
                            current = gallery[selectedSeed];
                            previewTime = 0.0f;
                            paused = false;
                            dirty = true;
                            break;
                        case SDLK_H: case SDLK_TAB:
                            showHud = !showHud;
                            dirty = true;
                            break;
                        case SDLK_S: {
                            core::Image shot;
                            runtime::RenderOptions previewOptions;
                            previewOptions.samples = common.samples;
                            renderer.render(current, ctx.swapchain.extent.width, ctx.swapchain.extent.height,
                                            previewTime, runtime::resolveSamples(current, previewOptions), &shot);
                            if (graphics::writePng("preview.png", shot.rgba.data(), shot.width, shot.height))
                                std::cout << "saved preview.png\n" << std::flush;
                            else
                                std::cout << "error: could not write preview.png\n" << std::flush;
                            dirty = true;
                            break;
                        }
                        default: break;
                    }
                }
            }
            if (!running)
                break;
            if ((SDL_GetWindowFlags(ctx.window) & SDL_WINDOW_MINIMIZED) || !graphics::Swapchain::surfaceHasArea(ctx.device)) {
                SDL_Delay(16);
                continue;
            }
            const VkExtent2D wanted = pixelSize();
            if (wanted.width != ctx.swapchain.extent.width || wanted.height != ctx.swapchain.extent.height) {
                vkDeviceWaitIdle(ctx.device.handle);
                ctx.swapchain.destroy(ctx.device);
                ctx.swapchain.create(ctx.device, wanted, previewVsync);
                dirty = true;
            }
            const Uint64 nowTick = SDL_GetPerformanceCounter();
            const float dt = firstFrame ? 0.0f
                : std::clamp(static_cast<float>(static_cast<double>(nowTick - lastTick) /
                                                static_cast<double>(SDL_GetPerformanceFrequency())), 0.0f, 0.1f);
            lastTick = nowTick;
            firstFrame = false;
            if (dt > 0.0f) {
                const float fps = 1.0f / dt;
                smoothedFps = smoothedFps <= 0.0f ? fps : smoothedFps * 0.9f + fps * 0.1f;
            }
            const bool animated = current.clouds.enabled || current.animation.cameraOrbitDegrees > 0.0f ||
                                  current.animation.waterSpeed > 0.0f || current.water.model == "shallow" ||
                                  (current.water.model == "spectral" && current.water.spectral.amplitude > 0.0f);
            if (animated && !paused) {
                previewTime += dt * SPEEDS[static_cast<std::size_t>(speedIndex)];
                if (current.animation.durationSeconds > 0.0f) {
                    const float duration = current.animation.durationSeconds;
                    previewTime = std::fmod(previewTime, duration);
                    if (previewTime < 0.0f)
                        previewTime += duration;
                }
                dirty = true;
            }
            if (dirty) {
                runtime::RenderOptions previewOptions;
                previewOptions.samples = common.samples;
                renderer.render(current, ctx.swapchain.extent.width, ctx.swapchain.extent.height, previewTime,
                                runtime::resolveSamples(current, previewOptions), nullptr);
                const char* erosionTag =
                    erosionSupported(current) ? (current.water.erosion.enabled ? " | EROSION ON" : " | EROSION OFF") : "";
                char title[240]{};
                std::snprintf(title, sizeof title, "SeedLab preview - %zu/%zu %s - t=%.1f s%s%s", selectedSeed + 1,
                              gallery.size(), seedNames[selectedSeed].c_str(), previewTime,
                              paused ? " [paused]" : (animated ? "" : " [static]"), erosionTag);
                SDL_SetWindowTitle(ctx.window, title);

                if (showHud || showHelp) {
                    const int hudWidth = static_cast<int>(ctx.swapchain.extent.width);
                    static constexpr std::array<std::string_view, 8> HELP_LINES{{
                        "SPACE PAUSE/PLAY   R RESET TO T=0   H/TAB HUD   ESC QUIT",
                        "PGUP/PGDN OR B/N PREV/NEXT SEED   DRAG LEFT MOUSE ORBIT",
                        "WHEEL ZOOM   [ ] PLAYBACK SPEED   , / . STEP TIME -/+0.5S",
                        "LEFT/RIGHT SUN AZIMUTH   UP/DOWN SUN ELEVATION",
                        "+/- EXPOSURE   F FULLSCREEN   E EROSION ON/OFF (V11 SHALLOW)",
                        "S SAVE PREVIEW.PNG   F1 OR ? TOGGLE THIS HELP",
                        "EDIT A SEED JSON IN SEEDS/ (STRICT V13) AND RELAUNCH",
                        "PREVIEW ACCEPTS MULTIPLE SEED FILES OR A SEEDS/ DIRECTORY",
                    }};
                    const int hudHeight = showHelp
                        ? cli::HUD_HEIGHT + 8 + static_cast<int>(HELP_LINES.size()) * cli::HUD_HELP_LINE_HEIGHT + 6
                        : cli::HUD_HEIGHT;
                    if (hudWidth >= 32 && ctx.swapchain.extent.height >= 16) {
                        if (hudWidth != ctx.hudWidth || hudHeight != ctx.hudHeight || !ctx.hudBuffer.handle) {
                            vkDeviceWaitIdle(ctx.device.handle);
                            if (ctx.hudBuffer.handle)
                                ctx.device.destroy(ctx.hudBuffer);
                            ctx.hudBuffer = ctx.device.buffer(static_cast<VkDeviceSize>(hudWidth) * hudHeight * 4,
                                                              VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
                            ctx.hudWidth = hudWidth;
                            ctx.hudHeight = hudHeight;
                        }
                        char left[256]{};
                        const float speed = SPEEDS[static_cast<std::size_t>(speedIndex)];
                        std::snprintf(left, sizeof left, "SEEDLAB | %zu/%zu %s | T %.1fS | %.0f FPS | %gX | %s%s",
                                      selectedSeed + 1, gallery.size(), seedNames[selectedSeed].c_str(), previewTime,
                                      smoothedFps, speed, paused ? "PAUSE" : "PLAY",
                                      erosionSupported(current) ? (current.water.erosion.enabled ? " | EROSION ON"
                                                                                                : " | EROSION OFF")
                                                                 : "");
                        const std::string right =
                            std::string("SPACE PAUSE | ARROWS SUN | +/- EXP | [ ] SPEED | , . TIME | PGUP/DN SEED | DRAG ORBIT | WHEEL ZOOM | F FULL | R RESET | S PNG | H HUD | F1/? HELP | ESC QUIT") +
                            (erosionSupported(current) ? " | E EROSION" : "");
                        const bool bgra = ctx.swapchain.format == VK_FORMAT_B8G8R8A8_UNORM;
                        if (showHelp)
                            cli::renderHudPanel(static_cast<std::uint8_t*>(ctx.hudBuffer.mapped), ctx.hudWidth,
                                                ctx.hudHeight, left, right, HELP_LINES.data(),
                                                static_cast<int>(HELP_LINES.size()), bgra);
                        else
                            cli::renderHudBar(static_cast<std::uint8_t*>(ctx.hudBuffer.mapped), ctx.hudWidth,
                                              ctx.hudHeight, left, right, bgra);
                    }
                }
                dirty = false;
            }

            std::uint32_t imageIndex = 0;
            const VkResult acquire = vkAcquireNextImageKHR(ctx.device.handle, ctx.swapchain.handle, UINT64_MAX,
                                                           ctx.acquired, VK_NULL_HANDLE, &imageIndex);
            if (acquire == VK_ERROR_OUT_OF_DATE_KHR || acquire == VK_SUBOPTIMAL_KHR) {
                vkDeviceWaitIdle(ctx.device.handle);
                ctx.swapchain.destroy(ctx.device);
                ctx.swapchain.create(ctx.device, pixelSize(), previewVsync);
                dirty = true;
                continue;
            }
            VK_CHECK(acquire);

            VK_CHECK(vkResetCommandPool(ctx.device.handle, ctx.commandPool, 0));
            VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            VK_CHECK(vkBeginCommandBuffer(ctx.commandBuffer, &beginInfo));
            graphics::transition(ctx.commandBuffer, ctx.swapchain.images[imageIndex], VK_IMAGE_LAYOUT_UNDEFINED,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageBlit region{};
            region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.srcOffsets[1] = {static_cast<std::int32_t>(renderer.output().extent.width),
                                    static_cast<std::int32_t>(renderer.output().extent.height), 1};
            region.dstOffsets[1] = {static_cast<std::int32_t>(ctx.swapchain.extent.width),
                                    static_cast<std::int32_t>(ctx.swapchain.extent.height), 1};
            vkCmdBlitImage(ctx.commandBuffer, renderer.output().handle, VK_IMAGE_LAYOUT_GENERAL,
                           ctx.swapchain.images[imageIndex], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region,
                           VK_FILTER_LINEAR);
            if (showHud && ctx.hudBuffer.handle && ctx.hudWidth > 0 && ctx.hudHeight > 0) {
                graphics::barrier(ctx.commandBuffer);
                VkBufferImageCopy hudCopy{};
                hudCopy.bufferOffset = 0;
                hudCopy.bufferRowLength = static_cast<std::uint32_t>(ctx.hudWidth);
                hudCopy.bufferImageHeight = static_cast<std::uint32_t>(ctx.hudHeight);
                hudCopy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                hudCopy.imageOffset = {0, 0, 0};
                hudCopy.imageExtent = {
                    static_cast<std::uint32_t>(std::min(ctx.hudWidth, static_cast<int>(ctx.swapchain.extent.width))),
                    static_cast<std::uint32_t>(std::min(ctx.hudHeight, static_cast<int>(ctx.swapchain.extent.height))),
                    1};
                vkCmdCopyBufferToImage(ctx.commandBuffer, ctx.hudBuffer.handle, ctx.swapchain.images[imageIndex],
                                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &hudCopy);
            }
            graphics::transition(ctx.commandBuffer, ctx.swapchain.images[imageIndex],
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            VK_CHECK(vkEndCommandBuffer(ctx.commandBuffer));

            VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            submit.waitSemaphoreCount = 1;
            submit.pWaitSemaphores = &ctx.acquired;
            submit.pWaitDstStageMask = &waitStage;
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &ctx.commandBuffer;
            submit.signalSemaphoreCount = 1;
            submit.pSignalSemaphores = &ctx.swapchain.rendered[imageIndex];
            VK_CHECK(vkQueueSubmit(ctx.device.queue, 1, &submit, ctx.fence));
            VK_CHECK(vkWaitForFences(ctx.device.handle, 1, &ctx.fence, VK_TRUE, UINT64_MAX));
            VK_CHECK(vkResetFences(ctx.device.handle, 1, &ctx.fence));

            VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
            present.waitSemaphoreCount = 1;
            present.pWaitSemaphores = &ctx.swapchain.rendered[imageIndex];
            present.swapchainCount = 1;
            present.pSwapchains = &ctx.swapchain.handle;
            present.pImageIndices = &imageIndex;
            const VkResult presented = vkQueuePresentKHR(ctx.device.queue, &present);
            if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
                vkDeviceWaitIdle(ctx.device.handle);
                ctx.swapchain.destroy(ctx.device);
                ctx.swapchain.create(ctx.device, pixelSize(), previewVsync);
                dirty = true;
            } else {
                VK_CHECK(presented);
            }
        }
    } catch (...) {
        ctx.cleanup();
        SDL_Quit();
        throw;
    }
    ctx.cleanup();
    SDL_Quit();
    return 0;
}

core::Image renderSeedContactSheet(const std::vector<seed::Seed>& seeds, const std::vector<std::string>& labels,
                                   runtime::Backend backend, const std::string& shaderDir, bool validate, float time,
                                   std::uint32_t columns) {
    constexpr std::uint32_t TILE_WIDTH = 320;
    constexpr std::uint32_t TILE_HEIGHT = 180;
    runtime::Session session(backend, shaderDir, validate);
    std::vector<core::Image> images;
    images.reserve(seeds.size());
    for (const seed::Seed& seed : seeds) {
        runtime::RenderOptions options;
        options.width = TILE_WIDTH;
        options.height = TILE_HEIGHT;
        options.time = time;
        runtime::RenderOutcome outcome = session.render(seed, options, true);
        images.push_back(std::move(outcome.image));
    }
    std::vector<cli::SheetTile> tiles;
    tiles.reserve(images.size());
    for (std::size_t i = 0; i < images.size(); ++i)
        tiles.push_back(cli::SheetTile{&images[i], i < labels.size() ? labels[i] : std::string()});
    return cli::composeContactSheet(tiles, columns);
}

} // namespace

std::filesystem::path provenancePathFor(const std::filesystem::path& seedFile) {
    std::string name = seedFile.filename().string();
    if (name.ends_with(".seed.json"))
        name = name.substr(0, name.size() - std::string_view(".seed.json").size()) + ".provenance.json";
    else if (name.ends_with(".json"))
        name = name.substr(0, name.size() - std::string_view(".json").size()) + ".provenance.json";
    else
        name += ".provenance.json";
    return seedFile.parent_path() / name;
}

int cmdGenerate(int argc, char** argv, const char* argv0) {
    std::string motif = "volcanic-coast";
    bool motifSpecified = false;
    bool promptSpecified = false;
    bool attemptsSpecified = false;
    std::string prompt;
    std::string provider;
    std::uint32_t attempts = 3;
    std::string output = "seed.json";
    bool outputSpecified = false;
    std::uint32_t seedNumber = 1;
    std::uint32_t variants = 1;
    std::string sheetPath;
    bool sheetSpecified = false;
    std::uint32_t sheetColumns = cli::SHEET_DEFAULT_COLUMNS;
    bool sheetColumnsSpecified = false;
    float sheetTime = 3.0f;
    bool sheetTimeSpecified = false;
    std::string backendName;
    bool backendSpecified = false;
    std::string shadersOverride;
    bool shadersSpecified = false;
    bool validate = false;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            std::cout << USAGE;
            return 0;
        }
        if (arg == "--list-motifs") {
            for (const auto& m : synthesis::motifs())
                std::cout << "  " << m.name << " - " << m.description << "\n";
            return 0;
        }
        if (arg == "--list-providers") {
            for (const auto& p : synthesis::authoringProviders())
                std::cout << "  " << p.id << " - " << p.model << " [model " << p.apiModel << "; env "
                          << p.apiKeyEnv << "]\n";
            return 0;
        }
        if (arg == "--validate") {
            validate = true;
            continue;
        }
        auto value = [&]() -> std::string {
            if (i + 1 >= argc)
                throw std::runtime_error(arg + " needs a value");
            return argv[++i];
        };
        if (arg == "--motif") {
            motif = value();
            motifSpecified = true;
        } else if (arg == "--prompt") {
            prompt = value();
            promptSpecified = true;
        } else if (arg == "--provider") provider = value();
        else if (arg == "--output") {
            output = value();
            outputSpecified = true;
        } else if (arg == "--sheet") {
            sheetPath = value();
            sheetSpecified = true;
        } else if (arg == "--sheet-columns") {
            sheetColumns = static_cast<std::uint32_t>(parseU32(value(), arg));
            sheetColumnsSpecified = true;
            if (sheetColumns < 1 || sheetColumns > 16)
                throw std::runtime_error("--sheet-columns must be in [1, 16]");
        } else if (arg == "--time") {
            sheetTime = parseFloat(value(), "--time");
            sheetTimeSpecified = true;
            if (sheetTime < 0.0f || sheetTime > 1000000.0f)
                throw std::runtime_error("--time must be in [0, 1000000]");
        } else if (arg == "--backend") {
            backendName = value();
            backendSpecified = true;
        } else if (arg == "--shaders") {
            shadersOverride = value();
            shadersSpecified = true;
        } else if (arg == "--seed") seedNumber = static_cast<std::uint32_t>(parseU32(value(), arg));
        else if (arg == "--variants") variants = static_cast<std::uint32_t>(parseU32(value(), arg));
        else if (arg == "--attempts") {
            attempts = static_cast<std::uint32_t>(parseU32(value(), arg));
            attemptsSpecified = true;
            if (attempts < 1 || attempts > 16)
                throw std::runtime_error("--attempts must be in [1, 16]");
        } else throw std::runtime_error("unknown option " + arg);
    }
    if (variants < 1 || variants > 64)
        throw std::runtime_error("--variants must be in [1, 64]");
    if (promptSpecified && prompt.empty())
        throw std::runtime_error("--prompt must not be empty");
    if (promptSpecified && motifSpecified)
        throw std::runtime_error("use --motif for procedural generation or --prompt for LLM authoring, not both");
    if (sheetSpecified && sheetPath.empty())
        throw std::runtime_error("--sheet must not be empty");
    if (!sheetSpecified && sheetColumnsSpecified)
        throw std::runtime_error("--sheet-columns requires --sheet");
    if (!sheetSpecified && sheetTimeSpecified)
        throw std::runtime_error("--time requires --sheet");
    if (!sheetSpecified && (backendSpecified || shadersSpecified || validate))
        throw std::runtime_error("--backend/--shaders/--validate require --sheet");
    if (sheetSpecified && !outputSpecified)
        output = "generated";

    std::vector<seed::Seed> generatedSeeds;
    std::vector<std::string> generatedLabels;
    generatedSeeds.reserve(variants);
    generatedLabels.reserve(variants);

    const auto writeSheetIfRequested = [&]() {
        if (!sheetSpecified)
            return;
        runtime::Backend backend = runtime::Backend::Gpu;
        if (!backendName.empty()) {
            const auto parsed = runtime::parseBackend(backendName);
            if (!parsed)
                throw std::runtime_error("unknown backend '" + backendName + "' (expected gpu or cpu)");
            backend = *parsed;
        }
        const std::string shaderDir = resolveShaderDir(argv0, shadersOverride);
        const auto started = std::chrono::steady_clock::now();
        const core::Image sheet =
            renderSeedContactSheet(generatedSeeds, generatedLabels, backend, shaderDir, validate, sheetTime, sheetColumns);
        if (sheet.empty())
            throw std::runtime_error("contact sheet has no tiles");
        const std::filesystem::path sheetFile(sheetPath);
        std::error_code ec;
        if (sheetFile.has_parent_path())
            std::filesystem::create_directories(sheetFile.parent_path(), ec);
        if (!graphics::writePng(sheetFile.string().c_str(), sheet.rgba.data(), sheet.width, sheet.height))
            throw std::runtime_error("cannot write contact sheet '" + sheetPath + "'");
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        std::cout << "  sheet: " << sheetPath << "  " << sheet.width << "x" << sheet.height << "  "
                  << generatedSeeds.size() << " tiles  "
                  << std::min<std::uint32_t>(sheetColumns, static_cast<std::uint32_t>(generatedSeeds.size()))
                  << " columns  " << formatMetric(ms, 1) << " ms  backend=" << runtime::backendName(backend)
                  << "  t=" << formatMetric(sheetTime, 2) << " s\n";
    };

    if (!promptSpecified) {
        if (!provider.empty())
            throw std::runtime_error("--provider requires --prompt");
        if (attemptsSpecified)
            throw std::runtime_error("--attempts requires --prompt");
        if (!synthesis::isMotif(motif))
            throw std::runtime_error("unknown motif '" + motif + "' (use --list-motifs)");
        const bool singleFile = variants == 1 && output.size() >= 5 && output.substr(output.size() - 5) == ".json";
        std::filesystem::path outBase(output);
        if (!singleFile)
            std::filesystem::create_directories(outBase);
        for (std::uint32_t v = 0; v < variants; ++v) {
            seed::Seed s = synthesis::generateSeed(motif, seedNumber, v);
            const seed::ValidationResult valid = seed::validateSeed(s);
            if (!valid.ok()) {
                std::string msg = "generated seed failed validation:";
                for (const auto& e : valid.errors) msg += " [" + e + "]";
                throw std::runtime_error(msg);
            }
            std::filesystem::path file = singleFile
                ? outBase
                : outBase / (motif + "-" + std::to_string(seedNumber) + "-v" + std::to_string(v) + ".seed.json");
            std::ofstream f(file, std::ios::binary);
            if (!f) throw std::runtime_error("cannot write '" + file.string() + "'");
            f << seed::prettyJson(s);
            f.close();
            const seed::LoadResult check = seed::loadSeedFile(file);
            if (!check.ok()) throw std::runtime_error("written seed failed round-trip: " + file.string());
            const std::string seedId = seed::seedId(s);
            std::cout << "  " << file.string() << "  id=" << seedId << "\n";
            generatedSeeds.push_back(std::move(s));
            generatedLabels.push_back(motif + " " + std::to_string(seedNumber) + " v" + std::to_string(v) + " | " +
                                      seedId.substr(0, 8));
        }
        writeSheetIfRequested();
        return 0;
    }

    if (provider.empty())
        throw std::runtime_error("--prompt requires --provider (use --list-providers)");
    (void)synthesis::authoringProvider(provider);
    const bool singleFile = variants == 1 && output.size() >= 5 && output.substr(output.size() - 5) == ".json";
    std::filesystem::path outBase(output);
    if (!singleFile)
        std::filesystem::create_directories(outBase);
    for (std::uint32_t v = 0; v < variants; ++v) {
        synthesis::AuthoringRequest request;
        request.prompt = prompt;
        request.provider = provider;
        request.seedNumber = seedNumber;
        request.variant = v;
        request.maxAttempts = attempts;
        const synthesis::AuthoringResult result = synthesis::authorSeed(request, synthesis::curlTransport);
        const seed::ValidationResult valid = seed::validateSeed(result.seed);
        if (!valid.ok()) {
            std::string msg = "authored seed failed validation:";
            for (const auto& e : valid.errors) msg += " [" + e + "]";
            throw std::runtime_error(msg);
        }
        std::filesystem::path file = singleFile
            ? outBase
            : outBase / (provider + "-" + std::to_string(seedNumber) + "-v" + std::to_string(v) + ".seed.json");
        {
            std::ofstream f(file, std::ios::binary);
            if (!f) throw std::runtime_error("cannot write '" + file.string() + "'");
            f << seed::prettyJson(result.seed);
            f.close();
        }
        const seed::LoadResult check = seed::loadSeedFile(file);
        if (!check.ok()) throw std::runtime_error("written seed failed round-trip: " + file.string());
        const std::filesystem::path provenanceFile = provenancePathFor(file);
        {
            std::ofstream f(provenanceFile, std::ios::binary);
            if (!f) throw std::runtime_error("cannot write '" + provenanceFile.string() + "'");
            f << synthesis::provenanceJson(result.provenance);
            f.close();
        }
        std::cout << "  " << file.string() << "  id=" << seed::seedId(result.seed)
                  << "  provider=" << result.provenance.provider << "  model=" << result.provenance.model
                  << "  attempts=" << result.provenance.attempts
                  << (result.provenance.repaired ? " (repaired)" : "") << "\n";
        std::cout << "    provenance: " << provenanceFile.string() << "\n";
        generatedSeeds.push_back(result.seed);
        generatedLabels.push_back(provider + " " + std::to_string(seedNumber) + " v" + std::to_string(v) + " | " +
                                  seed::seedId(result.seed).substr(0, 8));
    }
    writeSheetIfRequested();
    return 0;
}

struct SynthesisObjectiveParse {
    bool ok = false;
    std::vector<synthesis::GoalObjective> objectives;
    std::string error;
};

std::string trimText(std::string text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' || text.front() == '\n'))
        text.erase(text.begin());
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n'))
        text.pop_back();
    return text;
}

std::vector<synthesis::GoalObjective> parseSynthesisObjectives(std::string_view text) {
    std::vector<synthesis::GoalObjective> objectives;
    std::string token;
    auto flush = [&]() {
        const std::string trimmed = trimText(token);
        if (trimmed.empty())
            throw std::runtime_error("--objectives contains an empty objective");
        const auto objective = synthesis::parseGoalObjective(trimmed);
        if (!objective)
            throw std::runtime_error("unknown objective '" + trimmed +
                                     "' (expected wall_ms, gpu_ms, mae, ssim, edge_mae)");
        objectives.push_back(*objective);
        token.clear();
    };
    for (char c : text) {
        if (c == ',')
            flush();
        else
            token += c;
    }
    if (!token.empty() || !text.empty())
        flush();
    if (objectives.empty())
        throw std::runtime_error("--objectives must list at least one objective");
    return objectives;
}

int cmdSynthesize(int argc, char** argv, const char* argv0) {
    CommonOptions common;
    synthesis::GoalSpec goal;
    synthesis::SynthesisOptions options;
    bool promptSpecified = false;
    bool providerSpecified = false;
    bool baseSeedSpecified = false;
    bool referenceSpecified = false;
    bool objectivesSpecified = false;
    bool defaultMinDifference = false;
    std::string referencePath;
    std::string baseSeedPath;
    std::string objectivesText;
    std::vector<std::string> positional;

    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            std::cout << USAGE;
            return 0;
        }
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc)
                throw std::runtime_error(arg + " needs a value");
            return argv[++i];
        };
        if (arg == "--prompt") {
            goal.prompt = value();
            promptSpecified = true;
            continue;
        }
        if (arg == "--provider") {
            goal.provider = value();
            providerSpecified = true;
            continue;
        }
        if (arg == "--proposer") {
            goal.proposer = value();
            continue;
        }
        if (arg == "--partner-seed") {
            goal.partnerSeedPath = value();
            if (goal.partnerSeedPath.empty())
                throw std::runtime_error("--partner-seed must not be empty");
            continue;
        }
        if (arg == "--min-difference") {
            const std::string text = value();
            if (text == "default")
                defaultMinDifference = true;
            else
                goal.minDifference = static_cast<double>(parseFloat(text, arg));
            continue;
        }
        if (arg == "--mutations") {
            goal.mutations = parseU32(value(), arg);
            continue;
        }
        if (arg == "--base-seed") {
            baseSeedPath = value();
            baseSeedSpecified = true;
            continue;
        }
        if (arg == "--mutation-space") {
            goal.mutationSpace = value();
            continue;
        }
        if (arg == "--motif") {
            goal.motif = value();
            continue;
        }
        if (arg == "--variants") {
            goal.variants = parseU32(value(), arg);
            continue;
        }
        if (arg == "--rounds") {
            goal.rounds = parseU32(value(), arg);
            continue;
        }
        if (arg == "--attempts") {
            goal.maxAttempts = parseU32(value(), arg);
            continue;
        }
        if (arg == "--seed") {
            goal.seedNumber = parseU32(value(), arg);
            continue;
        }
        if (arg == "--reference-seed") {
            referencePath = value();
            referenceSpecified = true;
            continue;
        }
        if (arg == "--max-wall-ms") {
            goal.constraints.maxWallMs = static_cast<double>(parseFloat(value(), arg));
            continue;
        }
        if (arg == "--max-gpu-ms") {
            goal.constraints.maxGpuMs = static_cast<double>(parseFloat(value(), arg));
            continue;
        }
        if (arg == "--objectives") {
            objectivesText = value();
            objectivesSpecified = true;
            continue;
        }
        if (arg == "--warmup") {
            const std::uint32_t v = parseU32(value(), arg);
            if (v > 10000)
                throw std::runtime_error("--warmup must be in [0, 10000]");
            options.warmup = static_cast<int>(v);
            continue;
        }
        if (arg == "--frames") {
            const std::uint32_t v = parseU32(value(), arg);
            if (v < 1 || v > 10000)
                throw std::runtime_error("--frames must be in [1, 10000]");
            options.frames = static_cast<int>(v);
            continue;
        }
        if (arg == "--output") {
            options.outputDir = value();
            continue;
        }
        if (arg == "--sheet-columns") {
            goal.sheetColumns = parseU32(value(), arg);
            continue;
        }
        if (needsValue(arg)) {
            const std::string v = value();
            bool handled = false;
            applyCommonOption(arg, i, argc, argv, common, handled, v);
            if (!handled)
                throw std::runtime_error("unknown option " + arg);
            continue;
        }
        bool handled = false;
        applyCommonOption(arg, i, argc, argv, common, handled);
        if (handled)
            continue;
        if (!arg.empty() && arg[0] == '-')
            throw std::runtime_error("unknown option " + arg);
        positional.push_back(arg);
    }

    if (!positional.empty())
        throw std::runtime_error("synthesize does not accept positional arguments (use --prompt)");
    if (!promptSpecified || goal.prompt.empty())
        throw std::runtime_error("synthesize requires --prompt TEXT");
    if (providerSpecified && goal.provider.empty())
        throw std::runtime_error("--provider must not be empty (omit it for procedural candidates)");
    if (referenceSpecified) {
        if (referencePath.empty())
            throw std::runtime_error("--reference-seed must not be empty");
        goal.referenceSeedPath = referencePath;
    }
    if (baseSeedSpecified) {
        if (baseSeedPath.empty())
            throw std::runtime_error("--base-seed must not be empty");
        goal.baseSeedPath = baseSeedPath;
    }
    if (defaultMinDifference)
        goal.minDifference = goal.proposer == "crossover" ? synthesis::DEFAULT_MIN_DIFFERENCE_CROSSOVER
                                                          : synthesis::DEFAULT_MIN_DIFFERENCE_WORLD;
    if (objectivesSpecified)
        goal.objectives = parseSynthesisObjectives(objectivesText);

    runtime::Backend backend = runtime::Backend::Gpu;
    if (!common.backend.empty()) {
        const auto parsed = runtime::parseBackend(common.backend);
        if (!parsed)
            throw std::runtime_error("unknown backend '" + common.backend + "' (expected gpu or cpu)");
        backend = *parsed;
    }
    const std::string shaderDir = resolveShaderDir(argv0, common.shaders);
    runtime::Session session(backend, shaderDir, common.validate);
    options.render.width = common.width;
    options.render.height = common.height;
    options.render.scale = common.scale;
    options.render.threads = common.threads;
    options.render.samples = common.samples;
    options.render.time = common.time;

    synthesis::HttpTransport transport;
    if (!goal.provider.empty())
        transport = synthesis::curlTransport;
    const synthesis::SynthesisResult result = synthesis::runSynthesis(session, goal, options, transport);

    std::cout << "seedlab synthesize\n";
    std::cout << "  goal: " << result.goal.prompt << "\n";
    std::cout << "  authoring: ";
    if (!result.goal.provider.empty()) {
        std::cout << result.goal.provider;
        if (result.goal.proposer == "ai")
            std::cout << " (proposer ai: registered-operator combinations)";
        std::cout << "\n";
    } else if (result.goal.proposer == "mutations")
        std::cout << "mutations space=" << result.goal.mutationSpace << " base=" << result.baseSeedId.substr(0, 16)
                  << "...\n";
    else if (result.goal.proposer == "crossover")
        std::cout << "crossover a=" << result.baseSeedId.substr(0, 16) << "... b=" << result.partnerSeedId.substr(0, 16)
                  << "... mutations/child=" << result.goal.mutations.value_or(1) << "\n";
    else
        std::cout << "procedural motif=" << result.goal.motif << "\n";
    std::cout << "  backend: " << runtime::backendName(result.backend) << " (" << result.deviceName << ")\n";
    std::cout << "  resolution: " << result.width << "x" << result.height << " | time: "
              << formatMetric(result.time, 2) << " s | warmup: " << result.warmup << " | frames: " << result.frames
              << "\n";
    std::cout << "  reference: "
              << (result.reference.available ? result.reference.seedId.substr(0, 16) + "..." :
                                               "none (technical metrics only; visual review required)")
              << "\n";
    if (!result.baseSeedId.empty())
        std::cout << "  base seed: " << result.baseSeedId.substr(0, 16) << "... (archived, not implicit reference)\n";
    std::cout << "  objectives: ";
    for (std::size_t i = 0; i < result.objectives.size(); ++i) {
        if (i != 0)
            std::cout << ", ";
        std::cout << synthesis::objectiveName(result.objectives[i])
                  << (synthesis::objectiveMaximize(result.objectives[i]) ? " (max)" : " (min)");
    }
    std::cout << "\n  constraints: ";
    bool wroteConstraint = false;
    if (result.goal.constraints.maxWallMs) {
        std::cout << "max_wall_ms=" << formatMetric(*result.goal.constraints.maxWallMs);
        wroteConstraint = true;
    }
    if (result.goal.constraints.maxGpuMs) {
        if (wroteConstraint)
            std::cout << ", ";
        std::cout << "max_gpu_ms=" << formatMetric(*result.goal.constraints.maxGpuMs);
        wroteConstraint = true;
    }
    if (!wroteConstraint)
        std::cout << "none";
    std::cout << "\n  rounds: " << result.rounds.size() << " | variants/round: " << result.goal.variants
              << " | candidates: " << result.candidates.size() << "\n\n";

    std::printf("  %-12s %-5s %-16s %-11s %10s %10s %10s %8s %10s %6s  %s\n", "label", "round", "status",
                "feasibility", "wall_ms", "gpu_ms", "mae", "ssim", "edge_mae", "pareto", "seed");
    std::size_t rendered = 0, feasible = 0, unverified = 0, infeasible = 0;
    std::vector<std::string> paretoLabels;
    for (const synthesis::CandidateRecord& c : result.candidates) {
        if (c.status == "rendered")
            ++rendered;
        if (c.feasibility == "feasible")
            ++feasible;
        else if (c.feasibility == "unverified")
            ++unverified;
        else if (c.feasibility == "infeasible")
            ++infeasible;
        if (c.pareto)
            paretoLabels.push_back(c.label);
        if (c.status != "rendered") {
            std::printf("  %-12s %-5u %-16s %-11s %10s %10s %10s %8s %10s %6s  %s\n", c.label.c_str(), c.round,
                        c.status.c_str(), c.feasibility.c_str(), "-", "-", "-", "-", "-", "-", "-");
            std::cout << "      error: " << c.error << "\n";
            continue;
        }
        const std::string wall = formatMetric(c.wallMs.mean);
        const std::string gpu = c.gpuTimingValid ? formatMetric(c.gpuMs.mean) : "-";
        const std::string mae = c.hasReferenceMetrics ? formatMetric(c.metrics.meanAbsError, 5) : "-";
        const std::string ssim = c.hasReferenceMetrics ? formatMetric(c.metrics.ssim, 4) : "-";
        const std::string edge = c.hasReferenceMetrics ? formatMetric(c.metrics.edgeMeanAbsError, 5) : "-";
        const std::string seedShort = c.seedId.substr(0, 8);
        std::printf("  %-12s %-5u %-16s %-11s %10s %10s %10s %8s %10s %6s  %s\n", c.label.c_str(), c.round,
                    c.status.c_str(), c.feasibility.c_str(), wall.c_str(), gpu.c_str(), mae.c_str(), ssim.c_str(),
                    edge.c_str(), c.pareto ? "yes" : "no", seedShort.c_str());
        if (c.difference)
            std::printf("      visible difference: %.4f (nearest %s)\n", c.difference->nearest,
                        c.difference->nearestLabel.c_str());
        if (!c.changes.empty()) {
            for (const std::string& change : c.changes)
                std::cout << "      change: " << change << "\n";
        } else if (!c.mutation.empty()) {
            std::cout << "      mutation: " << c.mutation;
            if (!c.parentLabel.empty() && c.parentLabel != "base")
                std::cout << "  [parent=" << c.parentLabel << "]";
            std::cout << "\n";
        }
    }
    if (result.goal.minDifference)
        std::cout << "\n  redrawn as too similar (< " << formatMetric(*result.goal.minDifference, 4)
                  << "): " << result.rejectedSimilar;
    std::cout << "\n  summary: rendered " << rendered << "/" << result.candidates.size() << " | feasible " << feasible
              << " | unverified " << unverified << " | infeasible " << infeasible << "\n";
    std::cout << "  pareto: ";
    if (paretoLabels.empty()) {
        std::cout << "none\n";
    } else {
        for (std::size_t i = 0; i < paretoLabels.size(); ++i) {
            if (i != 0)
                std::cout << ", ";
            std::cout << paretoLabels[i];
        }
        std::cout << "\n";
    }
    if (!result.sheetFile.empty())
        std::cout << "  sheet: " << (result.outputDir / result.sheetFile).string() << "  " << result.sheetWidth << "x"
                  << result.sheetHeight << "\n";
    std::cout << "  archive: " << (result.outputDir / "synthesis.json").string() << "\n";
    if (rendered == 0) {
        std::cerr << "error: no candidate was rendered (archive written for inspection)\n";
        return 1;
    }
    return 0;
}

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            std::cout << USAGE;
            return 0;
        }
        const std::string command = argv[1];
        if (command == "help" || command == "--help" || command == "-h") {
            std::cout << USAGE;
            return 0;
        }
        if (command == "version" || command == "--version") return cmdVersion();
        if (command == "info") return cmdInfo();
        if (command == "validate") return cmdValidate(argc, argv);
        if (command == "render") return cmdRender(argc, argv, argv[0]);
        if (command == "benchmark") return cmdBenchmark(argc, argv, argv[0]);
        if (command == "experiment") return cmdExperiment(argc, argv, argv[0]);
        if (command == "generate") return cmdGenerate(argc, argv, argv[0]);
        if (command == "synthesize") return cmdSynthesize(argc, argv, argv[0]);
        if (command == "video") return cmdVideo(argc, argv, argv[0]);
        if (command == "preview" || command == "play") return cmdPreview(argc, argv, argv[0]);
        std::fprintf(stderr, "unknown command '%s' (see 'seedlab help')\n", command.c_str());
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
