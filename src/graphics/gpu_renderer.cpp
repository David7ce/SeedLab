#include "graphics/gpu_renderer.hpp"

#include "synthesis/landscape.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace seedlab::graphics {

GpuRenderer::GpuRenderer(Device& device, std::string shaderDir) : device_(&device), shaderDir_(std::move(shaderDir)) {
    uniformBuffer_ = device_->buffer(256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    waveBuffer_ = device_->buffer(512, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    const std::array<VkDescriptorSetLayoutBinding, 3> bindings{{
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    }};
    VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount = static_cast<std::uint32_t>(bindings.size());
    setInfo.pBindings = bindings.data();
    VK_CHECK(vkCreateDescriptorSetLayout(device_->handle, &setInfo, nullptr, &setLayout_));

    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &setLayout_;
    VK_CHECK(vkCreatePipelineLayout(device_->handle, &layoutInfo, nullptr, &pipelineLayout_));

    const std::array<VkDescriptorPoolSize, 3> sizes{{
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
    }};
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
    poolInfo.pPoolSizes = sizes.data();
    VK_CHECK(vkCreateDescriptorPool(device_->handle, &poolInfo, nullptr, &descriptorPool_));

    VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocate.descriptorPool = descriptorPool_;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &setLayout_;
    VK_CHECK(vkAllocateDescriptorSets(device_->handle, &allocate, &descriptorSet_));

    const VkDescriptorBufferInfo bufferInfo{uniformBuffer_.handle, 0, sizeof(synthesis::SceneUniforms)};
    VkWriteDescriptorSet uniformWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    uniformWrite.dstSet = descriptorSet_;
    uniformWrite.dstBinding = 0;
    uniformWrite.descriptorCount = 1;
    uniformWrite.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    uniformWrite.pBufferInfo = &bufferInfo;
    const VkDescriptorBufferInfo waveBufferInfo{waveBuffer_.handle, 0, 512};
    VkWriteDescriptorSet waveWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    waveWrite.dstSet = descriptorSet_;
    waveWrite.dstBinding = 2;
    waveWrite.descriptorCount = 1;
    waveWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    waveWrite.pBufferInfo = &waveBufferInfo;
    const std::array<VkWriteDescriptorSet, 2> writes{uniformWrite, waveWrite};
    vkUpdateDescriptorSets(device_->handle, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

    VkCommandPoolCreateInfo commandPoolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    commandPoolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    commandPoolInfo.queueFamilyIndex = device_->family;
    VK_CHECK(vkCreateCommandPool(device_->handle, &commandPoolInfo, nullptr, &commandPool_));
    VkCommandBufferAllocateInfo commandAllocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    commandAllocate.commandPool = commandPool_;
    commandAllocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commandAllocate.commandBufferCount = 1;
    VK_CHECK(vkAllocateCommandBuffers(device_->handle, &commandAllocate, &commandBuffer_));
    VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_CHECK(vkCreateFence(device_->handle, &fenceInfo, nullptr, &fence_));

    if (device_->timestampSupported) {
        VkQueryPoolCreateInfo queryInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
        queryInfo.queryCount = 2;
        VK_CHECK(vkCreateQueryPool(device_->handle, &queryInfo, nullptr, &queryPool_));
    }

    try {
        pipeline_ = computePipeline(*device_, pipelineLayout_, shaderDir_ + "/landscape.main.spv", "main");
    } catch (...) {
        destroy();
        throw;
    }
}

GpuRenderer::~GpuRenderer() { destroy(); }

void GpuRenderer::destroyTargets() {
    if (!device_ || !device_->handle)
        return;
    device_->destroy(target_);
    device_->destroy(readbackBuffer_);
    targetWidth_ = 0;
    targetHeight_ = 0;
    layoutKnown_ = false;
    allocatedBytes_ = 0;
}

void GpuRenderer::ensureTargets(std::uint32_t width, std::uint32_t height) {
    if (targetWidth_ == width && targetHeight_ == height && target_.handle != VK_NULL_HANDLE)
        return;
    vkDeviceWaitIdle(device_->handle);
    destroyTargets();
    target_ = device_->image({width, height, 1}, VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    readbackBuffer_ = device_->buffer(static_cast<VkDeviceSize>(width) * height * 4,
                                      VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    targetWidth_ = width;
    targetHeight_ = height;
    layoutKnown_ = false;
    allocatedBytes_ = static_cast<std::uint64_t>(width) * height * 4 * 2 + 256;

    const VkDescriptorImageInfo imageInfo{VK_NULL_HANDLE, target_.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet imageWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    imageWrite.dstSet = descriptorSet_;
    imageWrite.dstBinding = 1;
    imageWrite.descriptorCount = 1;
    imageWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    imageWrite.pImageInfo = &imageInfo;
    vkUpdateDescriptorSets(device_->handle, 1, &imageWrite, 0, nullptr);
}

GpuRenderStats GpuRenderer::render(const seed::Seed& seed, std::uint32_t width, std::uint32_t height, float time,
                                   std::uint32_t samples, core::Image* readback) {
    ensureTargets(width, height);

    const synthesis::CompiledScene scene = synthesis::compileScene(seed, width, height, time);
    const synthesis::SceneUniforms uniforms = synthesis::makeUniforms(seed, scene, width, height, samples);
    std::memcpy(uniformBuffer_.mapped, &uniforms, sizeof uniforms);

    // Spectral ocean wave table (16 x 32-byte records), mirrored by StructuredBuffer<Wave> in Slang.
    struct GpuWave {
        float kx, kz, amplitude, omega, phase, pad0, pad1, pad2;
    };
    struct GpuWaveTable {
        GpuWave waves[synthesis::MAX_SPECTRAL_WAVES];
    };
    static_assert(sizeof(GpuWaveTable) == 512);
    GpuWaveTable waveGpu{};
    const std::uint32_t waveCount = std::min(scene.waveTable.count, synthesis::MAX_SPECTRAL_WAVES);
    for (std::uint32_t i = 0; i < waveCount; ++i) {
        const auto& w = scene.waveTable.waves[i];
        waveGpu.waves[i] = {w.kx, w.kz, w.amplitude, w.omega, w.phase, 0.0f, 0.0f, 0.0f};
    }
    std::memcpy(waveBuffer_.mapped, &waveGpu, sizeof waveGpu);

    VK_CHECK(vkResetCommandPool(device_->handle, commandPool_, 0));
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(commandBuffer_, &beginInfo));

    const bool timing = queryPool_ != VK_NULL_HANDLE;
    if (timing)
        vkCmdResetQueryPool(commandBuffer_, queryPool_, 0, 2);
    if (!layoutKnown_) {
        transition(commandBuffer_, target_.handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        layoutKnown_ = true;
    }
    if (timing)
        vkCmdWriteTimestamp2(commandBuffer_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queryPool_, 0);

    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 1, &descriptorSet_, 0,
                            nullptr);
    const std::uint32_t groupsX = (width + 7u) / 8u;
    const std::uint32_t groupsY = (height + 7u) / 8u;
    vkCmdDispatch(commandBuffer_, groupsX, groupsY, 1);

    if (timing)
        vkCmdWriteTimestamp2(commandBuffer_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queryPool_, 1);

    if (readback) {
        barrier(commandBuffer_);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {width, height, 1};
        vkCmdCopyImageToBuffer(commandBuffer_, target_.handle, VK_IMAGE_LAYOUT_GENERAL, readbackBuffer_.handle, 1,
                               &copy);
    }
    VK_CHECK(vkEndCommandBuffer(commandBuffer_));

    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commandBuffer_;
    VK_CHECK(vkQueueSubmit(device_->queue, 1, &submit, fence_));
    VK_CHECK(vkWaitForFences(device_->handle, 1, &fence_, VK_TRUE, UINT64_MAX));
    VK_CHECK(vkResetFences(device_->handle, 1, &fence_));

    GpuRenderStats stats;
    stats.gpuTimingValid = false;
    if (timing) {
        std::array<std::uint64_t, 2> stamps{};
        const VkResult result = vkGetQueryPoolResults(device_->handle, queryPool_, 0, 2, sizeof stamps, stamps.data(),
                                                      sizeof(std::uint64_t),
                                                      VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
        if (result == VK_SUCCESS) {
            stats.gpuMs = static_cast<double>(stamps[1] - stamps[0]) *
                          static_cast<double>(device_->properties.limits.timestampPeriod) * 1e-6;
            stats.gpuTimingValid = true;
        }
    }
    stats.vramUsedMiB = device_->usedVramMiB();
    stats.allocatedBytes = allocatedBytes_;

    if (readback) {
        readback->width = width;
        readback->height = height;
        readback->rgba.resize(static_cast<std::size_t>(width) * height * 4);
        std::memcpy(readback->rgba.data(), readbackBuffer_.mapped, readback->rgba.size());
    }
    return stats;
}

void GpuRenderer::destroy() {
    if (!device_ || !device_->handle)
        return;
    vkDeviceWaitIdle(device_->handle);
    destroyTargets();
    device_->destroy(uniformBuffer_);
    device_->destroy(waveBuffer_);
    if (pipeline_)
        vkDestroyPipeline(device_->handle, pipeline_, nullptr);
    if (queryPool_)
        vkDestroyQueryPool(device_->handle, queryPool_, nullptr);
    if (fence_)
        vkDestroyFence(device_->handle, fence_, nullptr);
    if (commandPool_)
        vkDestroyCommandPool(device_->handle, commandPool_, nullptr);
    if (descriptorPool_)
        vkDestroyDescriptorPool(device_->handle, descriptorPool_, nullptr);
    if (pipelineLayout_)
        vkDestroyPipelineLayout(device_->handle, pipelineLayout_, nullptr);
    if (setLayout_)
        vkDestroyDescriptorSetLayout(device_->handle, setLayout_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
    queryPool_ = VK_NULL_HANDLE;
    fence_ = VK_NULL_HANDLE;
    commandPool_ = VK_NULL_HANDLE;
    descriptorPool_ = VK_NULL_HANDLE;
    pipelineLayout_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    device_ = nullptr;
}

} // namespace seedlab::graphics
