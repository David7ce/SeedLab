#include "runtime/session.hpp"

#include "graphics/gpu_renderer.hpp"
#include "graphics/vk.hpp"

#include <chrono>
#include <string>

namespace seedlab::runtime {

struct Session::Impl {
    Backend backend = Backend::Cpu;
    std::string shaderDir;
    std::unique_ptr<graphics::Device> device;
    std::unique_ptr<graphics::GpuRenderer> renderer;
    std::string name;
    std::string api;
    std::string driver;
    bool timestamps = false;
};

Session::Session(Backend backend, std::string shaderDir, bool validate) : impl_(std::make_unique<Impl>()) {
    impl_->backend = backend;
    impl_->shaderDir = std::move(shaderDir);
    if (backend == Backend::Gpu) {
        impl_->device = std::make_unique<graphics::Device>();
        impl_->device->init(nullptr, validate);
        const auto& p = impl_->device->properties;
        impl_->name = p.deviceName;
        impl_->api = "Vulkan " + std::to_string(VK_API_VERSION_MAJOR(p.apiVersion)) + "." +
                     std::to_string(VK_API_VERSION_MINOR(p.apiVersion)) + "." +
                     std::to_string(VK_API_VERSION_PATCH(p.apiVersion));
        impl_->driver = impl_->device->driverInfo;
        impl_->timestamps = impl_->device->timestampSupported;
        try {
            impl_->renderer = std::make_unique<graphics::GpuRenderer>(*impl_->device, impl_->shaderDir);
        } catch (...) {
            impl_->device->destroy();
            throw;
        }
    } else {
        impl_->name = "CPU reference";
        impl_->api = "C++23";
        impl_->driver = "software";
    }
}

Session::~Session() {
    if (!impl_)
        return;
    impl_->renderer.reset();
    if (impl_->device) {
        impl_->device->destroy();
        impl_->device.reset();
    }
}

Session::Session(Session&&) noexcept = default;
Session& Session::operator=(Session&&) noexcept = default;

RenderOutcome Session::render(const seed::Seed& seed, const RenderOptions& options, bool readback) {
    if (impl_->backend == Backend::Cpu)
        return renderCpu(seed, options);

    const Resolution resolution = resolveResolution(seed, options);
    const std::uint32_t samples = resolveSamples(seed, options);
    const auto start = std::chrono::steady_clock::now();
    core::Image image;
    const graphics::GpuRenderStats stats = impl_->renderer->render(seed, resolution.width, resolution.height,
                                                                    options.time, samples,
                                                                    readback ? &image : nullptr);
    const auto end = std::chrono::steady_clock::now();

    RenderOutcome outcome;
    if (readback)
        outcome.image = std::move(image);
    outcome.report.backend = Backend::Gpu;
    outcome.report.width = resolution.width;
    outcome.report.height = resolution.height;
    outcome.report.samples = samples;
    outcome.report.time = options.time;
    outcome.report.wallMs = std::chrono::duration<double, std::milli>(end - start).count();
    outcome.report.gpuMs = stats.gpuMs;
    outcome.report.gpuTimingValid = stats.gpuTimingValid;
    outcome.report.gpuAllocatedBytes = stats.allocatedBytes;
    outcome.report.hostMemoryBytes = static_cast<std::uint64_t>(resolution.width) * resolution.height * 4u;
    outcome.report.vramUsedMiB = stats.vramUsedMiB;
    outcome.report.deviceName = impl_->name;
    outcome.report.apiVersion = impl_->api;
    outcome.report.driverInfo = impl_->driver;
    return outcome;
}

Backend Session::backend() const { return impl_->backend; }
const std::string& Session::deviceName() const { return impl_->name; }
const std::string& Session::apiVersion() const { return impl_->api; }
const std::string& Session::driverInfo() const { return impl_->driver; }
bool Session::timestampSupported() const { return impl_->timestamps; }

RenderOutcome renderGpu(const seed::Seed& seed, const RenderOptions& options, const std::string& shaderDir) {
    Session session(Backend::Gpu, shaderDir);
    return session.render(seed, options);
}

} // namespace seedlab::runtime
