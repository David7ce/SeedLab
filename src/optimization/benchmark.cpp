#include "optimization/benchmark.hpp"

#include "core/json.hpp"
#include "optimization/energy.hpp"
#include "optimization/metrics.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>

namespace seedlab::optimization {

SummaryStats summarize(std::vector<double> samples) {
    SummaryStats stats;
    if (samples.empty())
        return stats;
    std::ranges::sort(samples);
    stats.count = samples.size();
    double sum = 0.0;
    for (double value : samples)
        sum += value;
    stats.mean = sum / static_cast<double>(samples.size());
    const auto at = [&](double fraction) {
        const auto index = static_cast<std::size_t>(std::floor(fraction * static_cast<double>(samples.size() - 1)));
        return samples[index];
    };
    stats.median = at(0.5);
    stats.p95 = at(0.95);
    stats.min = samples.front();
    stats.max = samples.back();
    return stats;
}

BenchmarkResult runBenchmark(runtime::Session& session, const seed::Seed& seed, const runtime::RenderOptions& options,
                             int warmup, int frames) {
    if (frames < 1)
        throw std::invalid_argument("benchmark frames must be at least 1");
    if (warmup < 0)
        throw std::invalid_argument("benchmark warmup must not be negative");

    const runtime::Resolution resolution = runtime::resolveResolution(seed, options);
    BenchmarkResult result;
    result.seedId = seed::seedId(seed);
    result.backend = session.backend();
    result.width = resolution.width;
    result.height = resolution.height;
    result.warmup = warmup;
    result.frames = frames;
    result.deviceName = session.deviceName();
    result.apiVersion = session.apiVersion();
    result.driverInfo = session.driverInfo();

    for (int i = 0; i < warmup; ++i)
        (void)session.render(seed, options, false);

    std::vector<double> wallSamples;
    std::vector<double> gpuSamples;
    wallSamples.reserve(static_cast<std::size_t>(frames));
    gpuSamples.reserve(static_cast<std::size_t>(frames));
    // Board power is only meaningful when rendering on a real NVIDIA GPU; skip software Vulkan
    // devices (llvmpipe/lavapipe/SwiftShader) because NVML would report idle board power instead.
    const auto isSoftwareDevice = [](const std::string& name) {
        std::string lower;
        lower.reserve(name.size());
        for (const char c : name)
            lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        return lower.find("llvmpipe") != std::string::npos || lower.find("lavapipe") != std::string::npos ||
               lower.find("swiftshader") != std::string::npos || lower.find("software") != std::string::npos;
    };
    GpuPowerSampler powerSampler;
    if (result.backend == runtime::Backend::Gpu && !isSoftwareDevice(result.deviceName))
        (void)powerSampler.start(result.deviceName);
    for (int i = 0; i < frames; ++i) {
        const runtime::RenderOutcome outcome = session.render(seed, options, false);
        wallSamples.push_back(outcome.report.wallMs);
        if (outcome.report.gpuTimingValid)
            gpuSamples.push_back(outcome.report.gpuMs);
    }
    powerSampler.stop();
    const PowerSummary power = powerSampler.summary();

    const runtime::RenderOutcome first = session.render(seed, options, true);
    const runtime::RenderOutcome second = session.render(seed, options, true);
    result.wallMs = summarize(wallSamples);
    result.gpuMs = summarize(gpuSamples);
    result.gpuTimingValid = !gpuSamples.empty();
    result.hostMemoryBytes = first.report.hostMemoryBytes;
    result.samples = first.report.samples;
    result.time = first.report.time;
    result.gpuAllocatedBytes = first.report.gpuAllocatedBytes;
    result.vramUsedMiB = first.report.vramUsedMiB;
    result.imageHash = imageHash(first.image);
    result.deterministic = imageHash(second.image) == result.imageHash;
    const double megapixels = static_cast<double>(resolution.width) * resolution.height / 1.0e6;
    result.mpixPerSec = result.wallMs.mean > 0.0 ? megapixels / (result.wallMs.mean / 1000.0) : 0.0;
    if (power.valid) {
        result.energyMeasured = true;
        result.energySource = power.source;
        result.gpuPowerMeanW = power.meanW;
        result.gpuPowerMinW = power.minW;
        result.gpuPowerMaxW = power.maxW;
        result.energyJoulesTotal = power.joules;
        result.energyJoulesPerFrame = power.joules / static_cast<double>(frames);
        result.powerSamples = power.samples;
    }
    return result;
}

std::string benchmarkJson(const BenchmarkResult& r) {
    using core::Json;
    const auto stats = [](const SummaryStats& s) {
        Json object = Json::object();
        object.asObject()["mean"] = Json(s.mean);
        object.asObject()["median"] = Json(s.median);
        object.asObject()["p95"] = Json(s.p95);
        object.asObject()["min"] = Json(s.min);
        object.asObject()["max"] = Json(s.max);
        object.asObject()["samples"] = Json(static_cast<double>(s.count));
        return object;
    };
    Json root = Json::object();
    auto& o = root.asObject();
    o["seed_id"] = Json(r.seedId);
    o["backend"] = Json(std::string(runtime::backendName(r.backend)));
    o["resolution"] = Json::array();
    o["resolution"].asArray().push_back(Json(static_cast<double>(r.width)));
    o["resolution"].asArray().push_back(Json(static_cast<double>(r.height)));
    o["samples"] = Json(static_cast<double>(r.samples));
    o["time_seconds"] = Json(static_cast<double>(r.time));
    o["warmup"] = Json(static_cast<double>(r.warmup));
    o["frames"] = Json(static_cast<double>(r.frames));
    o["wall_ms"] = stats(r.wallMs);
    o["gpu_ms"] = stats(r.gpuMs);
    o["gpu_timing_valid"] = Json(r.gpuTimingValid);
    o["host_memory_bytes"] = Json(static_cast<double>(r.hostMemoryBytes));
    o["gpu_allocated_bytes"] = Json(static_cast<double>(r.gpuAllocatedBytes));
    o["vram_used_mib"] = Json(r.vramUsedMiB);
    o["device"] = Json(r.deviceName);
    o["api"] = Json(r.apiVersion);
    o["driver_info"] = Json(r.driverInfo);
    o["image_hash"] = Json(r.imageHash);
    o["deterministic"] = Json(r.deterministic);
    o["megapixels_per_second"] = Json(r.mpixPerSec);
    o["energy_measured"] = Json(r.energyMeasured);
    o["energy_source"] = Json(r.energySource);
    o["gpu_power_w"] = Json::object();
    o["gpu_power_w"].asObject()["mean"] = Json(r.gpuPowerMeanW);
    o["gpu_power_w"].asObject()["min"] = Json(r.gpuPowerMinW);
    o["gpu_power_w"].asObject()["max"] = Json(r.gpuPowerMaxW);
    o["gpu_power_w"].asObject()["samples"] = Json(static_cast<double>(r.powerSamples));
    o["energy_joules_total"] = Json(r.energyJoulesTotal);
    o["energy_joules_per_frame"] = Json(r.energyJoulesPerFrame);
    return core::dumpJson(root, true) + "\n";
}

} // namespace seedlab::optimization
