// CPU reference backend: executes the same landscape math as the GPU shader, one pixel at a time.
#include "core/hash.hpp"
#include "runtime/render.hpp"
#include "synthesis/landscape.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <thread>
#include <vector>

namespace seedlab::runtime {

std::optional<Backend> parseBackend(std::string_view text) {
    if (text == "cpu")
        return Backend::Cpu;
    if (text == "gpu")
        return Backend::Gpu;
    return std::nullopt;
}

const char* backendName(Backend backend) { return backend == Backend::Cpu ? "cpu" : "gpu"; }

Resolution resolveResolution(const seed::Seed& seed, const RenderOptions& options) {
    const float scale = options.scale > 0.0f ? options.scale : seed.execution.renderScale;
    const auto toPixels = [](double value) {
        return static_cast<std::uint32_t>(std::clamp(std::lround(value), 16L, 16384L));
    };
    const double baseWidth = static_cast<double>(seed.resolution.width) * scale;
    const double baseHeight = static_cast<double>(seed.resolution.height) * scale;
    Resolution resolution;
    if (options.width != 0 && options.height != 0) {
        resolution.width = std::clamp(options.width, 16u, 16384u);
        resolution.height = std::clamp(options.height, 16u, 16384u);
    } else if (options.width != 0) {
        resolution.width = std::clamp(options.width, 16u, 16384u);
        resolution.height = toPixels(static_cast<double>(resolution.width) * baseHeight / baseWidth);
    } else if (options.height != 0) {
        resolution.height = std::clamp(options.height, 16u, 16384u);
        resolution.width = toPixels(static_cast<double>(resolution.height) * baseWidth / baseHeight);
    } else {
        resolution.width = toPixels(baseWidth);
        resolution.height = toPixels(baseHeight);
    }
    return resolution;
}

std::uint32_t resolveSamples(const seed::Seed& seed, const RenderOptions& options) {
    const std::uint32_t wanted = options.samples != 0 ? options.samples : seed.execution.samples;
    return std::clamp(wanted, 1u, 16u);
}

RenderOutcome renderCpu(const seed::Seed& seed, const RenderOptions& options) {
    const auto startTime = std::chrono::steady_clock::now();
    const Resolution resolution = resolveResolution(seed, options);
    const std::uint32_t samples = resolveSamples(seed, options);

    core::Image image;
    image.width = resolution.width;
    image.height = resolution.height;
    image.rgba.assign(static_cast<std::size_t>(resolution.width) * resolution.height * 4, 255);

    const synthesis::CompiledScene scene = synthesis::compileScene(seed, resolution.width, resolution.height, options.time);

    unsigned threads = options.threads;
    if (threads == 0)
        threads = std::max(1u, std::thread::hardware_concurrency());
    threads = std::clamp(threads, 1u, 64u);
    threads = std::min(threads, resolution.height);

    const auto renderRow = [&](std::uint32_t y) {
        std::uint8_t* row = image.rgba.data() + static_cast<std::size_t>(y) * resolution.width * 4;
        for (std::uint32_t x = 0; x < resolution.width; ++x) {
            const core::Vec3 color = synthesis::shadeSamplePixel(seed, scene, x, y, resolution.width, resolution.height, samples);
            const auto toByte = [](float v) {
                return static_cast<std::uint8_t>(std::floor(core::clamp01(v) * 255.0f + 0.5f));
            };
            row[x * 4 + 0] = toByte(color.x);
            row[x * 4 + 1] = toByte(color.y);
            row[x * 4 + 2] = toByte(color.z);
            row[x * 4 + 3] = 255;
        }
    };

    if (threads == 1) {
        for (std::uint32_t y = 0; y < resolution.height; ++y)
            renderRow(y);
    } else {
        std::atomic<std::uint32_t> nextRow{0};
        std::vector<std::thread> workers;
        workers.reserve(threads);
        for (unsigned i = 0; i < threads; ++i) {
            workers.emplace_back([&] {
                for (;;) {
                    const std::uint32_t y = nextRow.fetch_add(1, std::memory_order_relaxed);
                    if (y >= resolution.height)
                        break;
                    renderRow(y);
                }
            });
        }
        for (auto& worker : workers)
            worker.join();
    }

    const auto endTime = std::chrono::steady_clock::now();
    RenderOutcome outcome;
    outcome.image = std::move(image);
    outcome.report.backend = Backend::Cpu;
    outcome.report.width = resolution.width;
    outcome.report.height = resolution.height;
    outcome.report.samples = samples;
    outcome.report.time = options.time;
    outcome.report.wallMs = std::chrono::duration<double, std::milli>(endTime - startTime).count();
    outcome.report.hostMemoryBytes = static_cast<std::uint64_t>(resolution.width) * resolution.height * 4u;
    outcome.report.deviceName = "CPU (" + std::to_string(threads) + (threads == 1 ? " thread)" : " threads)");
    outcome.report.apiVersion = "C++23 reference";
    outcome.report.driverInfo = "software";
    return outcome;
}

} // namespace seedlab::runtime
