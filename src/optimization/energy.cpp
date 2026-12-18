#include "optimization/energy.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace seedlab::optimization {

namespace {

using nvmlReturn_t = int;
using nvmlDevice_t = void*;
constexpr int NvmlSuccess = 0;

double nowSeconds() {
    using Clock = std::chrono::steady_clock;
    static const Clock::time_point origin = Clock::now();
    return std::chrono::duration<double>(Clock::now() - origin).count();
}

void* loadLibrary(const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(LoadLibraryA(name));
#else
    return dlopen(name, RTLD_LAZY | RTLD_LOCAL);
#endif
}

void* loadSymbol(void* library, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(library), name));
#else
    return dlsym(library, name);
#endif
}

void unloadLibrary(void* library) {
    if (!library)
        return;
#ifdef _WIN32
    FreeLibrary(reinterpret_cast<HMODULE>(library));
#else
    dlclose(library);
#endif
}

template <typename Fn>
Fn symbolAs(void* library, const char* name) {
    return reinterpret_cast<Fn>(reinterpret_cast<void (*)()>(loadSymbol(library, name)));
}

std::string lowerAscii(std::string text) {
    for (char& c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

} // namespace

struct GpuPowerSampler::Nvml {
    using InitFn = nvmlReturn_t (*)();
    using ShutdownFn = nvmlReturn_t (*)();
    using CountFn = nvmlReturn_t (*)(unsigned int*);
    using HandleFn = nvmlReturn_t (*)(unsigned int, nvmlDevice_t*);
    using PowerFn = nvmlReturn_t (*)(nvmlDevice_t, unsigned int*);
    using NameFn = nvmlReturn_t (*)(nvmlDevice_t, char*, unsigned int);

    void* library = nullptr;
    InitFn init = nullptr;
    ShutdownFn shutdown = nullptr;
    CountFn deviceCount = nullptr;
    HandleFn deviceHandle = nullptr;
    PowerFn powerUsage = nullptr;
    NameFn deviceName = nullptr;
    bool initialized = false;

    ~Nvml() {
        if (initialized && shutdown)
            (void)shutdown();
        if (library)
            unloadLibrary(library);
    }

    bool open() {
#ifdef _WIN32
        library = loadLibrary("nvml.dll");
#else
        library = loadLibrary("libnvidia-ml.so.1");
#endif
        if (!library)
            return false;
        init = symbolAs<InitFn>(library, "nvmlInit_v2");
        shutdown = symbolAs<ShutdownFn>(library, "nvmlShutdown");
        deviceCount = symbolAs<CountFn>(library, "nvmlDeviceGetCount_v2");
        deviceHandle = symbolAs<HandleFn>(library, "nvmlDeviceGetHandleByIndex_v2");
        powerUsage = symbolAs<PowerFn>(library, "nvmlDeviceGetPowerUsage");
        deviceName = symbolAs<NameFn>(library, "nvmlDeviceGetName");
        if (!init || !shutdown || !deviceCount || !deviceHandle || !powerUsage)
            return false;
        if (init() != NvmlSuccess)
            return false;
        initialized = true;
        return true;
    }
};

GpuPowerSampler::GpuPowerSampler() = default;

GpuPowerSampler::~GpuPowerSampler() {
    stop();
}

bool GpuPowerSampler::start(const std::string& deviceName) {
    if (running_.load(std::memory_order_acquire))
        return true;
    stop();
    samples_.clear();
    started_ = false;
    endSeconds_ = 0.0;
    device_ = nullptr;

    nvml_ = std::make_unique<Nvml>();
    if (!nvml_->open()) {
        nvml_.reset();
        return false;
    }

    unsigned int count = 0;
    if (nvml_->deviceCount(&count) != NvmlSuccess || count == 0) {
        nvml_.reset();
        return false;
    }
    const std::string wanted = lowerAscii(deviceName);
    for (unsigned int index = 0; index < count; ++index) {
        nvmlDevice_t handle = nullptr;
        if (nvml_->deviceHandle(index, &handle) != NvmlSuccess || !handle)
            continue;
        bool matches = device_ == nullptr;
        if (nvml_->deviceName && !wanted.empty()) {
            char name[96] = {};
            if (nvml_->deviceName(handle, name, sizeof(name)) == NvmlSuccess) {
                const std::string actual = lowerAscii(name);
                if (actual == wanted || actual.find(wanted) != std::string::npos ||
                    wanted.find(actual) != std::string::npos)
                    matches = true;
            }
        }
        if (matches) {
            device_ = handle;
            if (!wanted.empty())
                break;
        }
    }
    if (!device_) {
        nvml_.reset();
        return false;
    }
    if (readWatts() <= 0.0) {
        nvml_.reset();
        device_ = nullptr;
        return false;
    }

    startSeconds_ = nowSeconds();
    endSeconds_ = startSeconds_;
    started_ = true;
    running_.store(true, std::memory_order_release);
    thread_ = std::thread([this]() { pollLoop(); });
    return true;
}

void GpuPowerSampler::stop() {
    if (!started_)
        return;
    endSeconds_ = nowSeconds();
    running_.store(false, std::memory_order_release);
    if (thread_.joinable())
        thread_.join();
    const double watts = readWatts();
    if (watts > 0.0)
        appendSample(endSeconds_, watts);
    if (nvml_) {
        nvml_.reset();
        device_ = nullptr;
    }
    started_ = false;
}

void GpuPowerSampler::appendSample(double seconds, double watts) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!samples_.empty() && seconds <= samples_.back().seconds) {
        samples_.back().watts = watts;
        return;
    }
    samples_.push_back(Sample{seconds, watts});
}

double GpuPowerSampler::readWatts() const {
    if (!nvml_ || !nvml_->powerUsage || !device_)
        return 0.0;
    unsigned int milliwatts = 0;
    if (nvml_->powerUsage(device_, &milliwatts) != NvmlSuccess)
        return 0.0;
    return static_cast<double>(milliwatts) / 1000.0;
}

void GpuPowerSampler::pollLoop() {
    while (running_.load(std::memory_order_acquire)) {
        const double watts = readWatts();
        const double seconds = nowSeconds();
        if (watts > 0.0)
            appendSample(seconds, watts);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(20);
        while (running_.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

PowerSummary GpuPowerSampler::summary() const {
    PowerSummary summary;
    if (endSeconds_ <= startSeconds_)
        return summary;
    std::vector<Sample> inside;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        inside.reserve(samples_.size());
        for (const Sample& sample : samples_) {
            if (sample.seconds >= startSeconds_ && sample.seconds <= endSeconds_)
                inside.push_back(sample);
        }
    }
    if (inside.empty())
        return summary;
    std::ranges::sort(inside, [](const Sample& a, const Sample& b) { return a.seconds < b.seconds; });

    // Pad the window edges with the nearest sample so the integral covers [start, end] exactly.
    if (inside.front().seconds > startSeconds_)
        inside.insert(inside.begin(), Sample{startSeconds_, inside.front().watts});
    if (inside.back().seconds < endSeconds_)
        inside.push_back(Sample{endSeconds_, inside.back().watts});

    double joules = 0.0;
    double minW = inside.front().watts;
    double maxW = inside.front().watts;
    for (std::size_t i = 1; i < inside.size(); ++i) {
        const double dt = inside[i].seconds - inside[i - 1].seconds;
        joules += 0.5 * (inside[i].watts + inside[i - 1].watts) * dt;
        minW = std::min(minW, inside[i].watts);
        maxW = std::max(maxW, inside[i].watts);
    }
    summary.seconds = endSeconds_ - startSeconds_;
    summary.joules = joules;
    summary.meanW = summary.seconds > 0.0 ? joules / summary.seconds : 0.0;
    summary.minW = minW;
    summary.maxW = maxW;
    summary.samples = inside.size();
    summary.source = "nvml";
    summary.valid = summary.seconds > 0.0 && summary.meanW > 0.0;
    return summary;
}

} // namespace seedlab::optimization
