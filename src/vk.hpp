// The thin Vulkan layer: exactly what a compute-only renderer needs, nothing more.
#pragma once
#include <volk.h>

#include <cstdint>
#include <string>
#include <vector>

struct SDL_Window;

#define VK_CHECK(expr) ::gpu::check((expr), #expr)

namespace gpu {

void check(VkResult result, const char* what);

struct Buffer {
    VkBuffer handle = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;
};

struct Image {
    VkImage handle = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkExtent3D extent{};
};

struct Device {
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice handle = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t family = 0;
    VkPhysicalDeviceProperties properties{};
    bool memoryBudget = false;
    int validationErrors = 0;

    void init(SDL_Window* window, bool validate);
    void destroy();

    [[nodiscard]] std::uint32_t memoryType(std::uint32_t bits, VkMemoryPropertyFlags flags) const;
    [[nodiscard]] Buffer buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags flags) const;
    [[nodiscard]] Image image(VkExtent3D extent, VkFormat format, VkImageUsageFlags usage) const;
    void destroy(Buffer& b) const;
    void destroy(Image& i) const;
    [[nodiscard]] double usedVramMiB() const; // this process, device-local heaps
};

struct Swapchain {
    VkSwapchainKHR handle = VK_NULL_HANDLE;
    VkExtent2D extent{};
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    std::vector<VkImage> images;
    std::vector<VkSemaphore> rendered; // one per image

    static bool surfaceHasArea(const Device& device); // false while minimised
    void create(const Device& device, VkExtent2D wanted, bool vsync);
    void destroy(const Device& device);
};

// Whole-pipeline memory barrier: passes are few and coarse, finer barriers would not be measurable.
void barrier(VkCommandBuffer cmd);
void transition(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to);
VkPipeline computePipeline(const Device& device, VkPipelineLayout layout, const std::string& spvPath, const char* entry);

} // namespace gpu
