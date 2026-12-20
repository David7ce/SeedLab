// Vulkan compute renderer for the landscape shader. Headless by default; the output image
// can also be used directly by the optional windowed preview.
#pragma once

#include "core/image.hpp"
#include "graphics/vk.hpp"
#include "seed/seed.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace seedlab::synthesis {
struct HeightCache;
}

namespace seedlab::graphics {

struct GpuRenderStats {
    double gpuMs = 0.0;
    bool gpuTimingValid = false;
    double vramUsedMiB = -1.0;
    std::uint64_t allocatedBytes = 0;
};

class GpuRenderer {
public:
    GpuRenderer(Device& device, std::string shaderDir);
    ~GpuRenderer();
    GpuRenderer(const GpuRenderer&) = delete;
    GpuRenderer& operator=(const GpuRenderer&) = delete;

    // Renders one frame into the internal output image. If readback is non-null the pixels
    // are copied back to host memory. Timings are measured with Vulkan timestamps when available.
    // Shallow-water seeds keep deterministic simulation state between calls (advancing to floor(time/dt)).
    GpuRenderStats render(const seed::Seed& seed, std::uint32_t width, std::uint32_t height, float time,
                          std::uint32_t samples, core::Image* readback);

    [[nodiscard]] const Image& output() const { return target_; }
    [[nodiscard]] std::uint64_t allocatedBytes() const { return allocatedBytes_; }
    void destroy();

private:
    void ensureTargets(std::uint32_t width, std::uint32_t height);
    void destroyTargets();
    void ensureSimulationBuffers(std::uint32_t grid);
    void writeSimDescriptors();
    void writeMainStateBinding();
    void uploadSimulationParams(const seed::Seed& seed);

    Device* device_ = nullptr;
    std::string shaderDir_;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
    VkFence fence_ = VK_NULL_HANDLE;
    VkQueryPool queryPool_ = VK_NULL_HANDLE;

    Buffer uniformBuffer_;
    Buffer waveBuffer_;
    Buffer dummyState_;
    Buffer dummyObjects_;
    Buffer worldOpsBuffer_;
    Buffer geomBuffer_;
    Buffer heightDummy_;
    Buffer heightCacheBuffer_;
    Buffer shallowParams_;
    Buffer objectParams_;
    Buffer readbackBuffer_;
    std::shared_ptr<const synthesis::HeightCache> heightCachePtr_;
    std::string heightCacheKey_;
    std::array<Buffer, 2> simState_{};
    std::array<Buffer, 2> objectState_{};
    Image target_;
    std::uint32_t targetWidth_ = 0;
    std::uint32_t targetHeight_ = 0;
    bool layoutKnown_ = false;
    std::uint64_t allocatedBytes_ = 0;

    // Shallow-water simulation resources (created at init, state buffers lazily per grid size).
    VkDescriptorSetLayout simSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout simPipelineLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool simPool_ = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, 2> simSets_{VK_NULL_HANDLE, VK_NULL_HANDLE};
    std::array<VkDescriptorSet, 2> objectSets_{VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkPipeline simPipeline_ = VK_NULL_HANDLE;
    VkPipeline objectPipeline_ = VK_NULL_HANDLE;
    VkPipeline worldPipeline_ = VK_NULL_HANDLE;
    VkPipeline geometryPipeline_ = VK_NULL_HANDLE;
    VkPipeline nextPipeline_ = VK_NULL_HANDLE;
    VkPipeline fastPipeline_ = VK_NULL_HANDLE;
    std::uint32_t simGrid_ = 0;
    std::string simKey_;
    long long simSteps_ = 0;
    int simCurrent_ = 0;
};

} // namespace seedlab::graphics
