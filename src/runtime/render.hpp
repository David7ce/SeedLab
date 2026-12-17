// Runtime boundary: CPU and GPU execution backends share one request/result shape.
#pragma once

#include "core/image.hpp"
#include "seed/seed.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace seedlab::runtime {

enum class Backend { Cpu, Gpu };

[[nodiscard]] std::optional<Backend> parseBackend(std::string_view text);
[[nodiscard]] const char* backendName(Backend backend);

struct RenderOptions {
    std::uint32_t width = 0;  // 0 = derive from seed resolution and scale
    std::uint32_t height = 0; // 0 = derive from seed resolution and scale
    float scale = 0.0f;       // <= 0 = use seed execution.render_scale
    unsigned threads = 0;     // CPU backend: 0 = hardware concurrency
    std::uint32_t samples = 0; // 0 = use seed execution.samples (1..16)
    float time = 0.0f;        // simulation time in seconds (static render at t=0)
};

struct Resolution {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

[[nodiscard]] Resolution resolveResolution(const seed::Seed& seed, const RenderOptions& options);
[[nodiscard]] std::uint32_t resolveSamples(const seed::Seed& seed, const RenderOptions& options);

struct RenderReport {
    Backend backend = Backend::Cpu;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t samples = 1;
    float time = 0.0f;
    double wallMs = 0.0;
    double gpuMs = 0.0;
    bool gpuTimingValid = false;
    std::uint64_t hostMemoryBytes = 0;
    std::uint64_t gpuAllocatedBytes = 0;
    double vramUsedMiB = -1.0;
    std::string deviceName;
    std::string apiVersion;
    std::string driverInfo;
};

struct RenderOutcome {
    core::Image image;
    RenderReport report;
};

// Executed by the CPU reference backend in the core library.
[[nodiscard]] RenderOutcome renderCpu(const seed::Seed& seed, const RenderOptions& options);

// Executed by the Vulkan compute backend; implemented in the GPU library.
[[nodiscard]] RenderOutcome renderGpu(const seed::Seed& seed, const RenderOptions& options,
                                      const std::string& shaderDir);

} // namespace seedlab::runtime
