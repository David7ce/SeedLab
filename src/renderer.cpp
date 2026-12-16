#include "renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <vector>

namespace {

enum Pipeline { Bake, Flow, Init, Simulate, Splat, Cone, Scene, Volume, Down, Up, Composite };
static_assert(Composite + 1 == PIPELINE_COUNT);

struct Shader { const char* file; const char* entry; };
constexpr std::array<Shader, PIPELINE_COUNT> SHADERS{{
    {"noise.bake", "bake"},
    {"noise.flow", "flow"},
    {"particles.init", "init"},
    {"particles.simulate", "simulate"},
    {"particles.splat", "splat"},
    {"scene.cone", "cone"},
    {"scene.main", "main"},
    {"volume.main", "main"},
    {"post.down", "down"},
    {"post.up", "up"},
    {"post.composite", "composite"},
}};

constexpr std::uint32_t NOISE_SIZE = 64;

std::uint32_t groups(std::uint32_t items, std::uint32_t size) { return (items + size - 1) / size; }

struct Vec3 {
    float x, y, z;
    Vec3 operator-(Vec3 o) const { return {x - o.x, y - o.y, z - o.z}; }
};
Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 normalize(Vec3 v) {
    const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return {v.x / l, v.y / l, v.z / l};
}

void store(float (&out)[4], Vec3 v, float w) {
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
    out[3] = w;
}

// The demo's camera: an orbit whose radius and height depend on the section of the song.
void camera(double time, const music::State& m, Globals& g) {
    const float t = static_cast<float>(time);
    const int section = static_cast<int>(m.section);
    constexpr std::array<float, 4> radius{11.5f, 9.0f, 7.6f, 13.0f};
    constexpr std::array<float, 4> height{0.6f, 1.8f, -0.6f, 4.2f};
    // Glide between shots during the first bar of each section.
    const float into = std::fmod(static_cast<float>(time / music::BAR), static_cast<float>(music::SECTION_BARS));
    const float blend = std::clamp(into, 0.0f, 1.0f);
    const float s = blend * blend * (3.0f - 2.0f * blend);
    const int previous = time < music::BAR * music::SECTION_BARS ? section : (section + 3) % 4;
    const float r = radius[previous] + (radius[section] - radius[previous]) * s - 0.25f * m.kick;
    const float h = height[previous] + (height[section] - height[previous]) * s;
    const float a = t * 0.12f + 0.35f * std::sin(t * 0.07f);
    const Vec3 eye{r * std::sin(a), h + 0.4f * std::sin(t * 0.19f), r * std::cos(a)};
    const Vec3 forward = normalize(Vec3{0, 0, 0} - eye);
    const float roll = 0.06f * std::sin(t * 0.11f);
    const Vec3 right = normalize(cross(forward, {std::sin(roll), std::cos(roll), 0}));
    const Vec3 up = cross(right, forward);
    store(g.camPos, eye, std::tan(0.5f * (section == 2 ? 1.05f : 0.9f)));
    store(g.camRight, right, g.screen[0] / g.screen[1]);
    store(g.camUp, up, t);
    store(g.camFwd, forward, g.camFwd[3]);
}

} // namespace

void Renderer::init(gpu::Device& device, const Settings& s, const std::string& shaders, VkExtent2D output) {
    dev = &device;
    settings = s;
    shaderDir = shaders;

    // Everything the frame touches is device-local; the CPU only sends 128 bytes of uniforms.
    constexpr VkMemoryPropertyFlags local = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    globals = dev->buffer(sizeof(Globals), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, local);
    particles = dev->buffer(VkDeviceSize{settings.particles} * 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, local);
    noise = dev->image({NOISE_SIZE, NOISE_SIZE, NOISE_SIZE}, VK_FORMAT_R16_UNORM,
                       VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    flow = dev->image({NOISE_SIZE, NOISE_SIZE, NOISE_SIZE}, VK_FORMAT_R16G16B16A16_SFLOAT,
                      VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);

    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(dev->handle, &sampler, nullptr, &clampSampler));
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VK_CHECK(vkCreateSampler(dev->handle, &sampler, nullptr, &repeatSampler));

    // One set for every pass.
    const std::array<std::pair<VkDescriptorType, std::uint32_t>, 15> bindings{{
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, BLOOM_LEVELS},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, BLOOM_LEVELS},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1},
    }};
    std::array<VkDescriptorSetLayoutBinding, 15> layoutBindings{};
    std::vector<VkDescriptorPoolSize> sizes;
    for (std::uint32_t i = 0; i < bindings.size(); ++i) {
        layoutBindings[i] = {i, bindings[i].first, bindings[i].second, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        sizes.push_back({bindings[i].first, bindings[i].second});
    }
    VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount = static_cast<std::uint32_t>(layoutBindings.size());
    setInfo.pBindings = layoutBindings.data();
    VK_CHECK(vkCreateDescriptorSetLayout(dev->handle, &setInfo, nullptr, &setLayout));

    VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, 4};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &setLayout;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &push;
    VK_CHECK(vkCreatePipelineLayout(dev->handle, &layoutInfo, nullptr, &layout));

    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
    poolInfo.pPoolSizes = sizes.data();
    VK_CHECK(vkCreateDescriptorPool(dev->handle, &poolInfo, nullptr, &pool));
    VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocate.descriptorPool = pool;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &setLayout;
    VK_CHECK(vkAllocateDescriptorSets(dev->handle, &allocate, &set));

    VkQueryPoolCreateInfo queryInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    queryInfo.queryCount = FRAMES_IN_FLIGHT * (PASS_COUNT + 1);
    VK_CHECK(vkCreateQueryPool(dev->handle, &queryInfo, nullptr, &queries));

    createPipelines(pipelines);
    createTargets(output);
}

void Renderer::createPipelines(std::array<VkPipeline, PIPELINE_COUNT>& out) const {
    for (int i = 0; i < PIPELINE_COUNT; ++i)
        out[i] = gpu::computePipeline(*dev, layout, shaderDir + "/" + SHADERS[i].file + ".spv", SHADERS[i].entry);
}

bool Renderer::reloadShaders() {
    std::array<VkPipeline, PIPELINE_COUNT> fresh{};
    try {
        createPipelines(fresh);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "reload failed: %s\n", e.what());
        for (VkPipeline p : fresh)
            vkDestroyPipeline(dev->handle, p, nullptr);
        return false;
    }
    vkDeviceWaitIdle(dev->handle);
    for (VkPipeline p : pipelines)
        vkDestroyPipeline(dev->handle, p, nullptr);
    pipelines = fresh;
    return true;
}

void Renderer::createTargets(VkExtent2D output) {
    const auto scaled = [&](std::uint32_t v) {
        return std::max(64u, static_cast<std::uint32_t>(static_cast<float>(v) * settings.renderScale));
    };
    const VkExtent3D full{scaled(output.width), scaled(output.height), 1};
    constexpr VkImageUsageFlags target = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    scene = dev->image(full, VK_FORMAT_R16G16B16A16_SFLOAT, target);
    start = dev->image({(full.width + 7) / 8, (full.height + 7) / 8, 1}, VK_FORMAT_R32_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT);
    volume = dev->image({full.width / 2, full.height / 2, 1}, VK_FORMAT_R16G16B16A16_SFLOAT, target);
    ldr = dev->image(full, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    for (int i = 0; i < BLOOM_LEVELS; ++i)
        bloom[i] = dev->image({std::max(1u, full.width >> (i + 1)), std::max(1u, full.height >> (i + 1)), 1},
                              VK_FORMAT_R16G16B16A16_SFLOAT, target);
    accum = dev->buffer(VkDeviceSize{full.width} * full.height * 12,
                        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    needsLayouts = true;
    writeDescriptors();
}

void Renderer::destroyTargets() {
    dev->destroy(start);
    dev->destroy(scene);
    dev->destroy(volume);
    dev->destroy(ldr);
    for (auto& level : bloom)
        dev->destroy(level);
    dev->destroy(accum);
}

void Renderer::resize(VkExtent2D output) {
    vkDeviceWaitIdle(dev->handle);
    destroyTargets();
    createTargets(output);
}

void Renderer::writeDescriptors() {
    std::array<VkDescriptorBufferInfo, 3> buffers{{
        {globals.handle, 0, VK_WHOLE_SIZE}, {particles.handle, 0, VK_WHOLE_SIZE}, {accum.handle, 0, VK_WHOLE_SIZE}}};
    const auto storage = [](const gpu::Image& i) { return VkDescriptorImageInfo{VK_NULL_HANDLE, i.view, VK_IMAGE_LAYOUT_GENERAL}; };
    const auto sampled = [](const gpu::Image& i, VkSampler s) { return VkDescriptorImageInfo{s, i.view, VK_IMAGE_LAYOUT_GENERAL}; };
    std::array<VkDescriptorImageInfo, BLOOM_LEVELS> bloomStore{}, bloomRead{};
    for (int i = 0; i < BLOOM_LEVELS; ++i) {
        bloomStore[i] = storage(bloom[i]);
        bloomRead[i] = sampled(bloom[i], clampSampler);
    }
    const std::array<VkDescriptorImageInfo, 10> singles{
        storage(scene), storage(volume), storage(noise), sampled(noise, repeatSampler),
        storage(ldr), sampled(volume, clampSampler), sampled(scene, clampSampler),
        storage(start), storage(flow), sampled(flow, repeatSampler)};

    std::vector<VkWriteDescriptorSet> writes;
    const auto add = [&](std::uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo* images,
                         const VkDescriptorBufferInfo* buffer, std::uint32_t count = 1) {
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set;
        w.dstBinding = binding;
        w.descriptorCount = count;
        w.descriptorType = type;
        w.pImageInfo = images;
        w.pBufferInfo = buffer;
        writes.push_back(w);
    };
    add(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &buffers[0]);
    add(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffers[1]);
    add(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffers[2]);
    add(3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &singles[0], nullptr);
    add(4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &singles[1], nullptr);
    add(5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &singles[2], nullptr);
    add(6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &singles[3], nullptr);
    add(7, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, bloomStore.data(), nullptr, BLOOM_LEVELS);
    add(8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, bloomRead.data(), nullptr, BLOOM_LEVELS);
    add(9, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &singles[4], nullptr);
    add(10, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &singles[5], nullptr);
    add(11, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &singles[6], nullptr);
    add(12, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &singles[7], nullptr);
    add(13, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &singles[8], nullptr);
    add(14, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &singles[9], nullptr);
    vkUpdateDescriptorSets(dev->handle, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

void Renderer::record(VkCommandBuffer cmd, int slot, double time, float dt, std::uint32_t frame) {
    const std::uint32_t width = ldr.extent.width, height = ldr.extent.height;
    const std::uint32_t firstQuery = static_cast<std::uint32_t>(slot) * (PASS_COUNT + 1);

    if (needsLayouts) {
        for (const gpu::Image* i : {&start, &scene, &volume, &ldr})
            gpu::transition(cmd, i->handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        for (const auto& i : bloom)
            gpu::transition(cmd, i.handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        if (needsInit)
            for (const gpu::Image* i : {&noise, &flow})
                gpu::transition(cmd, i->handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        needsLayouts = false;
    }

    Globals g{};
    const music::State m = music::stateAt(time);
    g.screen[0] = static_cast<float>(width);
    g.screen[1] = static_cast<float>(height);
    g.screen[2] = static_cast<float>(volume.extent.width);
    g.screen[3] = static_cast<float>(volume.extent.height);
    g.camFwd[3] = dt;
    camera(time, m, g);
    const float audio[4]{m.kick, m.snare, m.hat, m.bass};
    const float song[4]{m.beat, m.bar, m.section, m.energy};
    std::copy_n(audio, 4, g.audio);
    std::copy_n(song, 4, g.music);
    g.counts[0] = settings.particles;
    g.counts[1] = frame;
    g.counts[2] = settings.volumeSteps;
    g.counts[3] = settings.marchSteps;

    gpu::barrier(cmd); // the previous frame has finished with the shared resources
    vkCmdUpdateBuffer(cmd, globals.handle, 0, sizeof g, &g);
    vkCmdFillBuffer(cmd, accum.handle, 0, VK_WHOLE_SIZE, 0);
    gpu::barrier(cmd);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);

    const auto run = [&](Pipeline p, std::uint32_t x, std::uint32_t y = 1, std::uint32_t z = 1, std::uint32_t level = 0) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines[p]);
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &level);
        vkCmdDispatch(cmd, x, y, z);
        gpu::barrier(cmd);
    };

    if (needsInit) {
        run(Bake, NOISE_SIZE / 4, NOISE_SIZE / 4, NOISE_SIZE / 4);
        run(Flow, NOISE_SIZE / 4, NOISE_SIZE / 4, NOISE_SIZE / 4);
        run(Init, groups(settings.particles, 256));
        needsInit = false;
    }

    vkCmdResetQueryPool(cmd, queries, firstQuery, PASS_COUNT + 1);
    const auto stamp = [&](int index) {
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries, firstQuery + static_cast<std::uint32_t>(index));
    };
    stamp(0);
    run(Simulate, groups(settings.particles, 256));
    stamp(1);
    run(Cone, groups(start.extent.width, 8), groups(start.extent.height, 8));
    run(Scene, groups(width, 8), groups(height, 8));
    stamp(2);
    run(Volume, groups(volume.extent.width, 8), groups(volume.extent.height, 8));
    stamp(3);
    run(Splat, groups(settings.particles, 256));
    stamp(4);
    for (std::uint32_t i = 0; i < BLOOM_LEVELS; ++i)
        run(Down, groups(bloom[i].extent.width, 8), groups(bloom[i].extent.height, 8), 1, i);
    for (int i = BLOOM_LEVELS - 2; i >= 0; --i)
        run(Up, groups(bloom[i].extent.width, 8), groups(bloom[i].extent.height, 8), 1, static_cast<std::uint32_t>(i));
    run(Composite, groups(width, 8), groups(height, 8));
    stamp(5);
    queried[slot] = true;
}

bool Renderer::timings(int slot, std::array<double, PASS_COUNT>& ms) const {
    if (!queried[slot])
        return false;
    std::array<std::uint64_t, PASS_COUNT + 1> t{};
    if (vkGetQueryPoolResults(dev->handle, queries, static_cast<std::uint32_t>(slot) * (PASS_COUNT + 1), PASS_COUNT + 1,
                              sizeof t, t.data(), sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
        return false;
    for (int i = 0; i < PASS_COUNT; ++i)
        ms[i] = static_cast<double>(t[i + 1] - t[i]) * dev->properties.limits.timestampPeriod * 1e-6;
    return true;
}

void Renderer::destroy() {
    if (!dev || !dev->handle)
        return;
    destroyTargets();
    dev->destroy(noise);
    dev->destroy(flow);
    dev->destroy(particles);
    dev->destroy(globals);
    for (VkPipeline p : pipelines)
        vkDestroyPipeline(dev->handle, p, nullptr);
    vkDestroyQueryPool(dev->handle, queries, nullptr);
    vkDestroyDescriptorPool(dev->handle, pool, nullptr);
    vkDestroyPipelineLayout(dev->handle, layout, nullptr);
    vkDestroyDescriptorSetLayout(dev->handle, setLayout, nullptr);
    vkDestroySampler(dev->handle, clampSampler, nullptr);
    vkDestroySampler(dev->handle, repeatSampler, nullptr);
    dev = nullptr;
}
