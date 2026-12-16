#pragma once
#include "music.hpp"
#include "vk.hpp"

#include <array>
#include <string>

inline constexpr int FRAMES_IN_FLIGHT = 2;
inline constexpr int BLOOM_LEVELS = 6;
inline constexpr int PIPELINE_COUNT = 11;

enum Pass { PassSimulate, PassScene, PassVolume, PassSplat, PassPost, PASS_COUNT };
inline constexpr std::array<const char*, PASS_COUNT> PASS_NAMES{"particles", "sdf scene", "volumetrics", "splat", "bloom+tonemap"};

// Mirrors Globals in shaders/common.slang (all vec4: no padding surprises).
struct Globals {
    float camPos[4];
    float camRight[4];
    float camUp[4];
    float camFwd[4];
    float screen[4];
    float audio[4];
    float music[4];
    std::uint32_t counts[4];
};

struct Settings {
    std::uint32_t particles = 1u << 20;
    std::uint32_t volumeSteps = 40;
    std::uint32_t marchSteps = 128;
    float renderScale = 1.0f;
};

class Renderer {
public:
    void init(gpu::Device& device, const Settings& settings, const std::string& shaderDir, VkExtent2D output);
    void destroy();
    void resize(VkExtent2D output);
    bool reloadShaders(); // keeps the old pipelines if anything fails

    // Records simulation and rendering of one frame; the result is left in output().
    void record(VkCommandBuffer cmd, int slot, double time, float dt, std::uint32_t frame);
    [[nodiscard]] const gpu::Image& output() const { return ldr; }

    // GPU time of each pass for the frame previously recorded in this slot (ms).
    bool timings(int slot, std::array<double, PASS_COUNT>& ms) const;

private:
    void createTargets(VkExtent2D output);
    void destroyTargets();
    void writeDescriptors();
    void createPipelines(std::array<VkPipeline, PIPELINE_COUNT>& out) const;

    gpu::Device* dev = nullptr;
    Settings settings;
    std::string shaderDir;

    gpu::Buffer globals, particles, accum;
    gpu::Image noise, flow, start, scene, volume, ldr;
    std::array<gpu::Image, BLOOM_LEVELS> bloom;
    VkSampler clampSampler = VK_NULL_HANDLE;
    VkSampler repeatSampler = VK_NULL_HANDLE;

    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    std::array<VkPipeline, PIPELINE_COUNT> pipelines{};
    VkQueryPool queries = VK_NULL_HANDLE;
    std::array<bool, FRAMES_IN_FLIGHT> queried{};

    bool needsInit = true;      // noise and particles not yet generated
    bool needsLayouts = true;   // fresh images still in UNDEFINED
};
