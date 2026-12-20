#include "graphics/gpu_renderer.hpp"

#include "synthesis/landscape.hpp"
#include "synthesis/shallow.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace seedlab::graphics {

namespace {

struct ShallowGpuParams {
    float a[4]; // grid, dx, dt, depth
    float b[4]; // gravity, damping, boundary (0 periodic / 1 closed), reserved
    float c[4]; // wind x, wind z, wind gust, wind period
    float d[4]; // electric x, electric z, water wind coupling, water electric coupling
    float e[4]; // center x, center z, object count, rain rate
    float f[4]; // v11 erosion: capacity, erodeRate, depositRate, maxDelta
};
static_assert(sizeof(ShallowGpuParams) == 96);

struct ObjectGpuParams {
    float p0[4]; // dt, gravity, water level, object count
    float p1[4]; // wind x, wind y, wind z, wind gust
    float p2[4]; // wind period, electric xyz
    float p3[4]; // magnetic xyz, object drag
    float p4[4]; // shallow grid, domain size, center x, center z
    float p5[4]; // boundary (0 periodic / 1 closed), reserved...
};
static_assert(sizeof(ObjectGpuParams) == 96);

struct GpuObject {
    float a[4]; // position xyz, radius
    float b[4]; // velocity xyz, charge
    float c[4]; // mass, active, splash, reserved
};
static_assert(sizeof(GpuObject) == 48);
constexpr VkDeviceSize OBJECT_BUFFER_BYTES = seed::MAX_OBJECTS * sizeof(GpuObject);

struct GpuWorldOp {
    float a[4];
    float b[4];
    float c[4];
};
static_assert(sizeof(GpuWorldOp) == 48);
constexpr VkDeviceSize WORLD_OPS_BYTES = seed::MAX_WORLD_OPS * sizeof(GpuWorldOp);

struct GpuGeomShape {
    float a[4];
    float b[4];
    float c[4];
    float d[4]; // rotation xyz (deg), orbit radius
    float e[4]; // spin xyz (deg/s), orbit speed (deg/s)
    float f[4]; // orbit center xyz, orbit phase (deg)
};
static_assert(sizeof(GpuGeomShape) == 96);
constexpr VkDeviceSize GEOM_BYTES = seed::MAX_GEOMETRY * sizeof(GpuGeomShape);

} // namespace

GpuRenderer::GpuRenderer(Device& device, std::string shaderDir) : device_(&device), shaderDir_(std::move(shaderDir)) {
    uniformBuffer_ = device_->buffer(512, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    waveBuffer_ = device_->buffer(512, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    dummyState_ = device_->buffer(32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    dummyObjects_ = device_->buffer(OBJECT_BUFFER_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    worldOpsBuffer_ = device_->buffer(WORLD_OPS_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    geomBuffer_ = device_->buffer(GEOM_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    heightDummy_ = device_->buffer(16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    shallowParams_ = device_->buffer(96, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    objectParams_ = device_->buffer(96, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    for (Buffer& objects : objectState_)
        objects = device_->buffer(OBJECT_BUFFER_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    std::memset(dummyState_.mapped, 0, 32);
    std::memset(dummyObjects_.mapped, 0, OBJECT_BUFFER_BYTES);
    std::memset(worldOpsBuffer_.mapped, 0, WORLD_OPS_BYTES);
    std::memset(geomBuffer_.mapped, 0, GEOM_BYTES);
    std::memset(heightDummy_.mapped, 0, 16);
    for (Buffer& objects : objectState_)
        std::memset(objects.mapped, 0, OBJECT_BUFFER_BYTES);

    const std::array<VkDescriptorSetLayoutBinding, 8> bindings{{
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {7, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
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
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 6},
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
    const VkDescriptorBufferInfo dummyInfo{dummyState_.handle, 0, 32};
    VkWriteDescriptorSet stateWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    stateWrite.dstSet = descriptorSet_;
    stateWrite.dstBinding = 3;
    stateWrite.descriptorCount = 1;
    stateWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    stateWrite.pBufferInfo = &dummyInfo;
    const VkDescriptorBufferInfo dummyObjectsInfo{dummyObjects_.handle, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet objectsWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    objectsWrite.dstSet = descriptorSet_;
    objectsWrite.dstBinding = 4;
    objectsWrite.descriptorCount = 1;
    objectsWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    objectsWrite.pBufferInfo = &dummyObjectsInfo;
    const VkDescriptorBufferInfo worldOpsInfo{worldOpsBuffer_.handle, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet worldOpsWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    worldOpsWrite.dstSet = descriptorSet_;
    worldOpsWrite.dstBinding = 5;
    worldOpsWrite.descriptorCount = 1;
    worldOpsWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    worldOpsWrite.pBufferInfo = &worldOpsInfo;
    const VkDescriptorBufferInfo geomInfo{geomBuffer_.handle, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet geomWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    geomWrite.dstSet = descriptorSet_;
    geomWrite.dstBinding = 6;
    geomWrite.descriptorCount = 1;
    geomWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    geomWrite.pBufferInfo = &geomInfo;
    const VkDescriptorBufferInfo heightInfo{heightDummy_.handle, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet heightWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    heightWrite.dstSet = descriptorSet_;
    heightWrite.dstBinding = 7;
    heightWrite.descriptorCount = 1;
    heightWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    heightWrite.pBufferInfo = &heightInfo;
    const std::array<VkWriteDescriptorSet, 7> writes{uniformWrite, waveWrite,    stateWrite,  objectsWrite,
                                                      worldOpsWrite, geomWrite, heightWrite};
    vkUpdateDescriptorSets(device_->handle, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

    // Simulation descriptor set layout shared by both compute passes:
    // 0 = params UBO, 1 = input, 2 = output, 3 = companion read buffer.
    const std::array<VkDescriptorSetLayoutBinding, 4> simBindings{{
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    }};
    VkDescriptorSetLayoutCreateInfo simSetInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    simSetInfo.bindingCount = static_cast<std::uint32_t>(simBindings.size());
    simSetInfo.pBindings = simBindings.data();
    VK_CHECK(vkCreateDescriptorSetLayout(device_->handle, &simSetInfo, nullptr, &simSetLayout_));

    const VkPushConstantRange timeRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(float)};
    VkPipelineLayoutCreateInfo simLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    simLayoutInfo.setLayoutCount = 1;
    simLayoutInfo.pSetLayouts = &simSetLayout_;
    simLayoutInfo.pushConstantRangeCount = 1;
    simLayoutInfo.pPushConstantRanges = &timeRange;
    VK_CHECK(vkCreatePipelineLayout(device_->handle, &simLayoutInfo, nullptr, &simPipelineLayout_));

    const std::array<VkDescriptorPoolSize, 2> simSizes{{
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 12},
    }};
    VkDescriptorPoolCreateInfo simPoolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    simPoolInfo.maxSets = 4;
    simPoolInfo.poolSizeCount = static_cast<std::uint32_t>(simSizes.size());
    simPoolInfo.pPoolSizes = simSizes.data();
    VK_CHECK(vkCreateDescriptorPool(device_->handle, &simPoolInfo, nullptr, &simPool_));

    const std::array<VkDescriptorSetLayout, 4> simLayouts{simSetLayout_, simSetLayout_, simSetLayout_,
                                                          simSetLayout_};
    std::array<VkDescriptorSet, 4> simAllocated{};
    VkDescriptorSetAllocateInfo simAllocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    simAllocate.descriptorPool = simPool_;
    simAllocate.descriptorSetCount = 4;
    simAllocate.pSetLayouts = simLayouts.data();
    VK_CHECK(vkAllocateDescriptorSets(device_->handle, &simAllocate, simAllocated.data()));
    simSets_ = {simAllocated[0], simAllocated[1]};
    objectSets_ = {simAllocated[2], simAllocated[3]};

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
        worldPipeline_ =
            computePipeline(*device_, pipelineLayout_, shaderDir_ + "/landscape_world.main.spv", "main");
        geometryPipeline_ =
            computePipeline(*device_, pipelineLayout_, shaderDir_ + "/landscape_geo.main.spv", "main");
        nextPipeline_ = computePipeline(*device_, pipelineLayout_, shaderDir_ + "/landscape_next.main.spv", "main");
        fastPipeline_ = computePipeline(*device_, pipelineLayout_, shaderDir_ + "/landscape_fast.main.spv", "main");
        simPipeline_ = computePipeline(*device_, simPipelineLayout_, shaderDir_ + "/shallow.simulate.spv", "simulate");
        objectPipeline_ =
            computePipeline(*device_, simPipelineLayout_, shaderDir_ + "/objects.simulate.spv", "simulate");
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
    allocatedBytes_ = static_cast<std::uint64_t>(width) * height * 4 * 2 + 512;

    const VkDescriptorImageInfo imageInfo{VK_NULL_HANDLE, target_.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet imageWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    imageWrite.dstSet = descriptorSet_;
    imageWrite.dstBinding = 1;
    imageWrite.descriptorCount = 1;
    imageWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    imageWrite.pImageInfo = &imageInfo;
    vkUpdateDescriptorSets(device_->handle, 1, &imageWrite, 0, nullptr);
}

void GpuRenderer::ensureSimulationBuffers(std::uint32_t grid) {
    if (simGrid_ == grid && simState_[0].handle != VK_NULL_HANDLE)
        return;
    vkDeviceWaitIdle(device_->handle);
    for (Buffer& state : simState_)
        device_->destroy(state);
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(grid) * grid * 32;
    for (Buffer& state : simState_)
        state = device_->buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    simGrid_ = grid;
    simKey_.clear();
    writeSimDescriptors();
}

void GpuRenderer::writeSimDescriptors() {
    if (!simState_[0].handle || !simState_[1].handle)
        return;
    const auto writeBuffer = [&](VkDescriptorSet set, std::uint32_t binding, VkDescriptorType type,
                                 const VkDescriptorBufferInfo* info) {
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set;
        write.dstBinding = binding;
        write.descriptorCount = 1;
        write.descriptorType = type;
        write.pBufferInfo = info;
        vkUpdateDescriptorSets(device_->handle, 1, &write, 0, nullptr);
    };
    const VkDescriptorBufferInfo paramInfo{shallowParams_.handle, 0, sizeof(ShallowGpuParams)};
    const VkDescriptorBufferInfo objectParamInfo{objectParams_.handle, 0, sizeof(ObjectGpuParams)};
    for (int i = 0; i < 2; ++i) {
        const VkDescriptorBufferInfo stateIn{simState_[i].handle, 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo stateOut{simState_[1 - i].handle, 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo objectIn{objectState_[i].handle, 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo objectOut{objectState_[1 - i].handle, 0, VK_WHOLE_SIZE};
        // Shallow pass: params, state in, state out, new objects (splash source).
        writeBuffer(simSets_[i], 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &paramInfo);
        writeBuffer(simSets_[i], 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &stateIn);
        writeBuffer(simSets_[i], 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &stateOut);
        writeBuffer(simSets_[i], 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &objectOut);
        // Object pass: params, objects in, objects out, current shallow state (height sampling).
        writeBuffer(objectSets_[i], 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &objectParamInfo);
        writeBuffer(objectSets_[i], 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &objectIn);
        writeBuffer(objectSets_[i], 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &objectOut);
        writeBuffer(objectSets_[i], 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &stateIn);
    }
}

void GpuRenderer::writeMainStateBinding() {
    const Buffer& state = simState_[static_cast<std::size_t>(simCurrent_ & 1)];
    const Buffer& objects = objectState_[static_cast<std::size_t>(simCurrent_ & 1)];
    if (!state.handle)
        return;
    const auto writeBuffer = [&](std::uint32_t binding, const Buffer& buffer) {
        const VkDescriptorBufferInfo info{buffer.handle, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = descriptorSet_;
        write.dstBinding = binding;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &info;
        vkUpdateDescriptorSets(device_->handle, 1, &write, 0, nullptr);
    };
    writeBuffer(3, state);
    writeBuffer(4, objects);
}

void GpuRenderer::uploadSimulationParams(const seed::Seed& seed) {
    const seed::ShallowWaterParams& sp = seed.water.shallow;
    const seed::FieldParams& f = seed.fields;
    const std::uint32_t grid = synthesis::shallowGridSize(sp);
    const float dx = sp.domainSize / static_cast<float>(grid);
    const float boundary = synthesis::shallowIsPeriodic(sp) ? 0.0f : 1.0f;
    const float objectCount = static_cast<float>(seed.objects.size());

    ShallowGpuParams shallow{};
    shallow.a[0] = static_cast<float>(grid);
    shallow.a[1] = dx;
    shallow.a[2] = sp.dt;
    shallow.a[3] = sp.depth;
    shallow.b[0] = f.gravity;
    shallow.b[1] = sp.damping;
    shallow.b[2] = boundary;
    shallow.b[3] = 0.0f;
    shallow.c[0] = f.wind.x;
    shallow.c[1] = f.wind.z;
    shallow.c[2] = f.windGust;
    shallow.c[3] = f.windPeriod;
    shallow.d[0] = f.electric.x;
    shallow.d[1] = f.electric.z;
    shallow.d[2] = f.waterWindCoupling;
    shallow.d[3] = f.waterElectricCoupling;
    shallow.e[0] = sp.centerX;
    shallow.e[1] = sp.centerZ;
    shallow.e[2] = objectCount;
    float rainRate = 0.0f;
    if (seed.version >= 8) {
        if (const seed::WorldOp* precip = seed::lastOperation(seed, seed::WorldOpKind::WeatherPrecipitation))
            rainRate = precip->rate;
    }
    shallow.e[3] = rainRate;
    if (seed.version >= 11 && seed.water.erosion.enabled) {
        shallow.f[0] = seed.water.erosion.capacity;
        shallow.f[1] = seed.water.erosion.erodeRate;
        shallow.f[2] = seed.water.erosion.depositRate;
        shallow.f[3] = seed.water.erosion.maxDelta;
    }
    std::memcpy(shallowParams_.mapped, &shallow, sizeof shallow);

    ObjectGpuParams objects{};
    objects.p0[0] = sp.dt;
    objects.p0[1] = f.gravity;
    objects.p0[2] = seed.water.level;
    objects.p0[3] = objectCount;
    objects.p1[0] = f.wind.x;
    objects.p1[1] = f.wind.y;
    objects.p1[2] = f.wind.z;
    objects.p1[3] = f.windGust;
    objects.p2[0] = f.windPeriod;
    objects.p2[1] = f.electric.x;
    objects.p2[2] = f.electric.y;
    objects.p2[3] = f.electric.z;
    objects.p3[0] = f.magnetic.x;
    objects.p3[1] = f.magnetic.y;
    objects.p3[2] = f.magnetic.z;
    objects.p3[3] = f.objectDrag;
    objects.p4[0] = static_cast<float>(grid);
    objects.p4[1] = sp.domainSize;
    objects.p4[2] = sp.centerX;
    objects.p4[3] = sp.centerZ;
    objects.p5[0] = boundary;
    std::memcpy(objectParams_.mapped, &objects, sizeof objects);
}

GpuRenderStats GpuRenderer::render(const seed::Seed& seed, std::uint32_t width, std::uint32_t height, float time,
                                   std::uint32_t samples, core::Image* readback) {
    ensureTargets(width, height);

    // v13 fast path: build the static terrain grid once per seed (host-visible storage buffer, binding 7).
    std::shared_ptr<const synthesis::HeightCache> heightCache;
    if (seed.version >= 13 && seed.execution.terrainCache) {
        const std::string key = seed::canonicalJson(seed);
        if (key != heightCacheKey_ || !heightCacheBuffer_.handle || !heightCachePtr_) {
            auto built = synthesis::buildHeightCache(seed);
            if (!heightCacheBuffer_.handle) {
                const VkDeviceSize bytes = static_cast<VkDeviceSize>(built->heights.size()) * sizeof(float);
                heightCacheBuffer_ = device_->buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                         VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
                const VkDescriptorBufferInfo cacheInfo{heightCacheBuffer_.handle, 0, VK_WHOLE_SIZE};
                VkWriteDescriptorSet cacheWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                cacheWrite.dstSet = descriptorSet_;
                cacheWrite.dstBinding = 7;
                cacheWrite.descriptorCount = 1;
                cacheWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                cacheWrite.pBufferInfo = &cacheInfo;
                vkUpdateDescriptorSets(device_->handle, 1, &cacheWrite, 0, nullptr);
            }
            std::memcpy(heightCacheBuffer_.mapped, built->heights.data(), built->heights.size() * sizeof(float));
            heightCachePtr_ = std::move(built);
            heightCacheKey_ = key;
        }
        heightCache = heightCachePtr_;
    }

    // The GPU advances shallow-water state itself; never run the CPU solver on the GPU path.
    const synthesis::CompiledScene scene = synthesis::compileScene(seed, width, height, time, false, heightCache);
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

    // v8 world operations (16 x 48-byte records): flat parameter packs interpreted by op type in a.x.
    std::array<GpuWorldOp, seed::MAX_WORLD_OPS> worldGpu{};
    const std::size_t worldCount = std::min<std::size_t>(seed.world.operations.size(), seed::MAX_WORLD_OPS);
    for (std::size_t i = 0; i < worldCount; ++i) {
        const seed::WorldOp& op = seed.world.operations[i];
        GpuWorldOp& dst = worldGpu[i];
        switch (op.kind) {
            case seed::WorldOpKind::TerrainValley:
                dst.a[0] = 0.0f;
                dst.a[1] = op.centerX;
                dst.a[2] = op.width;
                dst.a[3] = op.depth;
                dst.b[0] = op.meander;
                dst.b[1] = op.wavelength;
                break;
            case seed::WorldOpKind::TerrainVolcano:
                dst.a[0] = 1.0f;
                dst.a[1] = op.centerX;
                dst.a[2] = op.centerZ;
                dst.a[3] = op.height;
                dst.b[0] = op.radius;
                dst.b[1] = op.craterRadius;
                dst.b[2] = op.craterDepth;
                break;
            case seed::WorldOpKind::HydrologyRiver:
                dst.a[0] = 2.0f;
                dst.a[1] = op.centerX;
                dst.a[2] = op.width;
                dst.a[3] = op.depth;
                dst.b[0] = op.meander;
                dst.b[1] = op.wavelength;
                dst.b[2] = op.wetness;
                break;
            case seed::WorldOpKind::MaterialSnow:
            case seed::WorldOpKind::MaterialGlacier:
                dst.a[0] = op.kind == seed::WorldOpKind::MaterialSnow ? 3.0f : 4.0f;
                dst.a[1] = op.minHeight;
                dst.a[2] = op.maxHeight;
                dst.a[3] = op.slopeMax;
                dst.b[0] = op.blend;
                break;
            case seed::WorldOpKind::WeatherClouds:
                dst.a[0] = 5.0f;
                dst.a[1] = op.coverage;
                dst.a[2] = op.opacity;
                dst.a[3] = op.darkness;
                dst.b[0] = op.scale;
                dst.b[1] = op.speed;
                dst.b[2] = op.cloudHeight;
                break;
            case seed::WorldOpKind::WeatherPrecipitation:
                dst.a[0] = 6.0f;
                dst.a[1] = static_cast<float>(op.precipKind);
                dst.a[2] = op.intensity;
                dst.a[3] = op.rate;
                dst.b[0] = op.slant;
                dst.b[1] = op.fallSpeed;
                break;
            case seed::WorldOpKind::TerrainCave:
                dst.a[0] = 7.0f;
                dst.a[1] = op.centerX;
                dst.a[2] = op.centerY;
                dst.a[3] = op.centerZ;
                dst.b[0] = op.radiusX;
                dst.b[1] = op.radiusY;
                dst.b[2] = op.radiusZ;
                break;
            case seed::WorldOpKind::FloraForest:
                dst.a[0] = 8.0f;
                dst.a[1] = op.centerX;
                dst.a[2] = op.centerZ;
                dst.a[3] = op.radius;
                dst.b[0] = op.density;
                dst.b[1] = op.minHeight;
                dst.b[2] = op.maxHeight;
                dst.b[3] = op.canopyScale;
                dst.c[0] = op.blend;
                break;
            case seed::WorldOpKind::MaterialLava:
                dst.a[0] = 9.0f;
                dst.a[1] = op.centerX;
                dst.a[2] = op.centerZ;
                dst.a[3] = op.radius;
                dst.b[0] = op.innerRadius;
                dst.b[1] = op.intensity;
                break;
            case seed::WorldOpKind::WeatherEruption:
                dst.a[0] = 10.0f;
                dst.a[1] = op.centerX;
                dst.a[2] = op.centerZ;
                dst.a[3] = op.centerY;
                dst.b[0] = op.radius;
                dst.b[1] = op.height;
                dst.b[2] = op.intensity;
                break;
        }
    }
    std::memcpy(worldOpsBuffer_.mapped, worldGpu.data(), WORLD_OPS_BYTES);

    std::array<GpuGeomShape, seed::MAX_GEOMETRY> geomGpu{};
    const std::size_t geomCount = std::min<std::size_t>(seed.world.geometry.size(), seed::MAX_GEOMETRY);
    for (std::size_t i = 0; i < geomCount; ++i) {
        const seed::GeomShape& shape = seed.world.geometry[i];
        GpuGeomShape& dst = geomGpu[i];
        dst.a[0] = static_cast<float>(static_cast<std::uint32_t>(shape.kind));
        dst.a[1] = static_cast<float>(static_cast<std::uint32_t>(shape.combine));
        dst.a[2] = static_cast<float>(shape.sides);
        dst.b[0] = shape.center.x;
        dst.b[1] = shape.center.y;
        dst.b[2] = shape.center.z;
        dst.b[3] = shape.radius;
        dst.c[0] = shape.radii.x;
        dst.c[1] = shape.radii.y;
        dst.c[2] = shape.radii.z;
        if (shape.kind == seed::GeomKind::Box) {
            dst.c[0] = shape.size.x;
            dst.c[1] = shape.size.y;
            dst.c[2] = shape.size.z;
        } else if (shape.kind == seed::GeomKind::Prism) {
            dst.b[3] = shape.radius;
            dst.c[0] = shape.topRadius;
            dst.c[1] = shape.height;
        } else if (shape.kind == seed::GeomKind::Pyramid) {
            dst.b[3] = shape.radius;
            dst.c[0] = 0.0f;
            dst.c[1] = shape.height;
        } else if (shape.kind == seed::GeomKind::Polygon) {
            dst.b[3] = shape.radius;
            dst.c[0] = shape.radius;
            dst.c[1] = shape.thickness;
        } else if (shape.kind == seed::GeomKind::Torus) {
            dst.b[3] = shape.majorRadius;
            dst.c[0] = shape.minorRadius;
        } else if (shape.kind == seed::GeomKind::Capsule) {
            dst.b[3] = shape.radius;
            dst.c[0] = shape.height;
        } else if (shape.kind == seed::GeomKind::Hyperboloid) {
            dst.b[3] = shape.radius;
            dst.c[0] = shape.topRadius;
            dst.c[1] = shape.height;
        } else if (shape.kind == seed::GeomKind::Ellipsoid) {
            dst.c[0] = shape.radii.x;
            dst.c[1] = shape.radii.y;
            dst.c[2] = shape.radii.z;
        }
        if (seed.version >= 12) {
            dst.d[0] = shape.rotation.x;
            dst.d[1] = shape.rotation.y;
            dst.d[2] = shape.rotation.z;
            dst.d[3] = shape.orbitRadius;
            dst.e[0] = shape.spin.x;
            dst.e[1] = shape.spin.y;
            dst.e[2] = shape.spin.z;
            dst.e[3] = shape.orbitSpeed;
            dst.f[0] = shape.orbitCenter.x;
            dst.f[1] = shape.orbitCenter.y;
            dst.f[2] = shape.orbitCenter.z;
            dst.f[3] = shape.orbitPhase;
        }
    }
    std::memcpy(geomBuffer_.mapped, geomGpu.data(), GEOM_BYTES);

    const bool shallowActive = seed.water.model == "shallow";
    long long stepsToRun = 0;
    int simStartIndex = 0;
    std::uint32_t simGrid = 0;
    if (shallowActive) {
        const seed::ShallowWaterParams& sp = seed.water.shallow;
        simGrid = synthesis::shallowGridSize(sp);
        ensureSimulationBuffers(simGrid);
        const std::string key = seed::canonicalJson(seed);
        const long long target = synthesis::shallowTargetSteps(sp, time);
        if (key != simKey_ || target < simSteps_) {
            const synthesis::ShallowState initial = synthesis::shallowInitialState(seed);
            std::vector<float> cells(static_cast<std::size_t>(simGrid) * simGrid * 8, 0.0f);
            for (std::size_t k = 0; k < initial.eta.size(); ++k) {
                cells[k * 8 + 0] = initial.eta[k];
                cells[k * 8 + 1] = initial.u[k];
                cells[k * 8 + 2] = initial.v[k];
                cells[k * 8 + 3] = 0.0f;
                cells[k * 8 + 4] = initial.height[k];
                cells[k * 8 + 5] = initial.sediment[k];
                cells[k * 8 + 6] = 0.0f;
                cells[k * 8 + 7] = 0.0f;
            }
            std::memcpy(simState_[0].mapped, cells.data(), cells.size() * sizeof(float));
            std::vector<GpuObject> objects(seed::MAX_OBJECTS);
            for (std::size_t k = 0; k < initial.objects.size() && k < seed::MAX_OBJECTS; ++k) {
                const synthesis::ObjectState& o = initial.objects[k];
                objects[k] = {{o.position.x, o.position.y, o.position.z, o.radius},
                              {o.velocity.x, o.velocity.y, o.velocity.z, o.charge},
                              {o.mass, o.active, o.splash, 0.0f}};
            }
            std::memcpy(objectState_[0].mapped, objects.data(), OBJECT_BUFFER_BYTES);
            std::memset(objectState_[1].mapped, 0, OBJECT_BUFFER_BYTES);
            uploadSimulationParams(seed);
            simCurrent_ = 0;
            simSteps_ = 0;
            simKey_ = key;
        }
        stepsToRun = target - simSteps_;
        simStartIndex = simCurrent_;
        simCurrent_ = (simStartIndex + static_cast<int>(stepsToRun & 1LL)) & 1;
        writeMainStateBinding();
    }
    const int simFinalIndex = simCurrent_;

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

    if (stepsToRun > 0) {
        const seed::ShallowWaterParams& sp = seed.water.shallow;
        const bool hasObjects = !seed.objects.empty();
        int current = simStartIndex;
        const std::uint32_t simGroups = (simGrid + 7u) / 8u;
        for (long long step = 0; step < stepsToRun; ++step) {
            const float stepTime = static_cast<float>(simSteps_ + step) * sp.dt;
            if (hasObjects) {
                const VkDescriptorSet objectSet = objectSets_[static_cast<std::size_t>(current)];
                vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, objectPipeline_);
                vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, simPipelineLayout_, 0, 1,
                                        &objectSet, 0, nullptr);
                vkCmdPushConstants(commandBuffer_, simPipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                                   sizeof(float), &stepTime);
                vkCmdDispatch(commandBuffer_, 1, 1, 1);
                barrier(commandBuffer_);
            }
            const VkDescriptorSet simSet = simSets_[static_cast<std::size_t>(current)];
            vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, simPipeline_);
            vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, simPipelineLayout_, 0, 1,
                                    &simSet, 0, nullptr);
            vkCmdPushConstants(commandBuffer_, simPipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(float),
                               &stepTime);
            vkCmdDispatch(commandBuffer_, simGroups, simGroups, 1);
            barrier(commandBuffer_);
            current = 1 - current;
        }
        simSteps_ += stepsToRun;
    }
    if (shallowActive)
        barrier(commandBuffer_);

    VkPipeline mainPipeline = pipeline_;
    if (seed.version >= 13 && seed.execution.terrainCache)
        mainPipeline = fastPipeline_;
    else if (seed.version >= 10)
        mainPipeline = nextPipeline_;
    else if (seed.version >= 9)
        mainPipeline = geometryPipeline_;
    else if (seed.version >= 8)
        mainPipeline = worldPipeline_;
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, mainPipeline);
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
    simCurrent_ = simFinalIndex;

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
    if (heightCacheBuffer_.handle)
        stats.allocatedBytes += static_cast<std::uint64_t>(synthesis::HEIGHT_CACHE_SIZE) *
                                synthesis::HEIGHT_CACHE_SIZE * sizeof(float);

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
    for (Buffer& state : simState_)
        device_->destroy(state);
    for (Buffer& objects : objectState_)
        device_->destroy(objects);
    device_->destroy(uniformBuffer_);
    device_->destroy(waveBuffer_);
    device_->destroy(dummyState_);
    device_->destroy(dummyObjects_);
    device_->destroy(worldOpsBuffer_);
    device_->destroy(geomBuffer_);
    device_->destroy(heightDummy_);
    device_->destroy(heightCacheBuffer_);
    device_->destroy(shallowParams_);
    device_->destroy(objectParams_);
    if (pipeline_)
        vkDestroyPipeline(device_->handle, pipeline_, nullptr);
    if (simPipeline_)
        vkDestroyPipeline(device_->handle, simPipeline_, nullptr);
    if (objectPipeline_)
        vkDestroyPipeline(device_->handle, objectPipeline_, nullptr);
    if (worldPipeline_)
        vkDestroyPipeline(device_->handle, worldPipeline_, nullptr);
    if (geometryPipeline_)
        vkDestroyPipeline(device_->handle, geometryPipeline_, nullptr);
    if (nextPipeline_)
        vkDestroyPipeline(device_->handle, nextPipeline_, nullptr);
    if (fastPipeline_)
        vkDestroyPipeline(device_->handle, fastPipeline_, nullptr);
    if (queryPool_)
        vkDestroyQueryPool(device_->handle, queryPool_, nullptr);
    if (fence_)
        vkDestroyFence(device_->handle, fence_, nullptr);
    if (commandPool_)
        vkDestroyCommandPool(device_->handle, commandPool_, nullptr);
    if (simPool_)
        vkDestroyDescriptorPool(device_->handle, simPool_, nullptr);
    if (simPipelineLayout_)
        vkDestroyPipelineLayout(device_->handle, simPipelineLayout_, nullptr);
    if (simSetLayout_)
        vkDestroyDescriptorSetLayout(device_->handle, simSetLayout_, nullptr);
    if (descriptorPool_)
        vkDestroyDescriptorPool(device_->handle, descriptorPool_, nullptr);
    if (pipelineLayout_)
        vkDestroyPipelineLayout(device_->handle, pipelineLayout_, nullptr);
    if (setLayout_)
        vkDestroyDescriptorSetLayout(device_->handle, setLayout_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
    simPipeline_ = VK_NULL_HANDLE;
    objectPipeline_ = VK_NULL_HANDLE;
    worldPipeline_ = VK_NULL_HANDLE;
    geometryPipeline_ = VK_NULL_HANDLE;
    nextPipeline_ = VK_NULL_HANDLE;
    fastPipeline_ = VK_NULL_HANDLE;
    heightCachePtr_.reset();
    heightCacheKey_.clear();
    queryPool_ = VK_NULL_HANDLE;
    fence_ = VK_NULL_HANDLE;
    commandPool_ = VK_NULL_HANDLE;
    simPool_ = VK_NULL_HANDLE;
    simPipelineLayout_ = VK_NULL_HANDLE;
    simSetLayout_ = VK_NULL_HANDLE;
    descriptorPool_ = VK_NULL_HANDLE;
    pipelineLayout_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    simSets_ = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    objectSets_ = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    simGrid_ = 0;
    simKey_.clear();
    simSteps_ = 0;
    simCurrent_ = 0;
    device_ = nullptr;
}

} // namespace seedlab::graphics
