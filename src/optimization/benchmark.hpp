// Benchmarking: repeated execution of one seed through a runtime session.
#pragma once

#include "runtime/session.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace seedlab::optimization {

struct SummaryStats {
    double mean = 0.0;
    double median = 0.0;
    double p95 = 0.0;
    double min = 0.0;
    double max = 0.0;
    std::size_t count = 0;
};

[[nodiscard]] SummaryStats summarize(std::vector<double> samples);

struct BenchmarkResult {
    std::string seedId;
    runtime::Backend backend = runtime::Backend::Cpu;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t samples = 1;
    float time = 0.0f;
    int warmup = 0;
    int frames = 0;
    SummaryStats wallMs;
    SummaryStats gpuMs;
    bool gpuTimingValid = false;
    std::uint64_t hostMemoryBytes = 0;
    std::uint64_t gpuAllocatedBytes = 0;
    double vramUsedMiB = -1.0;
    std::string deviceName;
    std::string apiVersion;
    std::string driverInfo;
    std::string imageHash;
    bool deterministic = false;
    double mpixPerSec = 0.0;
    bool energyMeasured = false; // optional NVML board-power estimate during the timed loop
    std::string energySource;
    double gpuPowerMeanW = 0.0;
    double gpuPowerMinW = 0.0;
    double gpuPowerMaxW = 0.0;
    double energyJoulesTotal = 0.0;
    double energyJoulesPerFrame = 0.0;
    std::size_t powerSamples = 0;
};

[[nodiscard]] BenchmarkResult runBenchmark(runtime::Session& session, const seed::Seed& seed,
                                           const runtime::RenderOptions& options, int warmup, int frames);
[[nodiscard]] std::string benchmarkJson(const BenchmarkResult& result);

} // namespace seedlab::optimization
