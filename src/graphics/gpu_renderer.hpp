// Vulkan compute renderer for the landscape shader. Headless by default; the output image
// can also be used directly by the optional windowed preview.
#pragma once

#include "core/image.hpp"
#include "graphics/vk.hpp"
#include "seed/seed.hpp"

#include <cstdint>
#include <string>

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
    GpuRenderStats render(const seed::Seed& seed, std::uint32_t width, std::uint32_t height, float time,
                          std::uint32_t samples, core::Image* readback);

    [[nodiscard]] const Image& output() const { return target_; }
    [[nodiscard]] std::uint64_t allocatedBytes() const { return allocatedBytes_; }
    void destroy();

private:
    void ensureTargets(std::uint32_t width, std::uint32_t height);
    void destroyTargets();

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
    Buffer readbackBuffer_;
    Image target_;
    std::uint32_t targetWidth_ = 0;
    std::uint32_t targetHeight_ = 0;
    bool layoutKnown_ = false;
    std::uint64_t allocatedBytes_ = 0;
};

} // namespace seedlab::graphics
