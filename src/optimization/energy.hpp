// Optional GPU board-power sampling through NVML (loaded dynamically, no build dependency).
#pragma once

#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace seedlab::optimization {

struct PowerSummary {
    bool valid = false;
    std::string source;
    double meanW = 0.0;
    double minW = 0.0;
    double maxW = 0.0;
    double joules = 0.0;
    double seconds = 0.0;
    std::size_t samples = 0;
};

// Polls nvmlDeviceGetPowerUsage on a background thread while running. When NVML or a matching
// device is unavailable, start() returns false and the sampler is inert. Board power includes
// idle/desktop draw, so compare runs with the same machine state and report it as an estimate.
class GpuPowerSampler {
public:
    GpuPowerSampler();
    ~GpuPowerSampler();
    GpuPowerSampler(const GpuPowerSampler&) = delete;
    GpuPowerSampler& operator=(const GpuPowerSampler&) = delete;

    [[nodiscard]] bool start(const std::string& deviceName);
    void stop();
    [[nodiscard]] PowerSummary summary() const;
    [[nodiscard]] bool active() const noexcept { return running_.load(std::memory_order_acquire); }

private:
    struct Sample {
        double seconds = 0.0;
        double watts = 0.0;
    };

    void pollLoop();
    void appendSample(double seconds, double watts);
    [[nodiscard]] double readWatts() const;

    struct Nvml;
    std::unique_ptr<Nvml> nvml_;
    void* device_ = nullptr;
    mutable std::mutex mutex_;
    std::vector<Sample> samples_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    double startSeconds_ = 0.0;
    double endSeconds_ = 0.0;
    bool started_ = false;
};

} // namespace seedlab::optimization
