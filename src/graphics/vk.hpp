// Thin Vulkan layer: headless compute device plus optional SDL window/swapchain for preview.
#pragma once
#include <volk.h>

#include <cstdint>
#include <string>
#include <vector>

struct SDL_Window;

#define VK_CHECK(expr) ::seedlab::graphics::check((expr), #expr)

namespace seedlab::graphics {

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
    std::string driverName;
    std::string driverInfo;
    bool memoryBudget = false;
    bool timestampSupported = false;
    int validationErrors = 0;

    // window may be null: creates a headless compute device with no WSI extensions.
    void init(SDL_Window* window, bool validate);
    void destroy();

    [[nodiscard]] std::uint32_t memoryType(std::uint32_t bits, VkMemoryPropertyFlags flags) const;
    [[nodiscard]] Buffer buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags flags) const;
    [[nodiscard]] Image image(VkExtent3D extent, VkFormat format, VkImageUsageFlags usage) const;
    void destroy(Buffer& b) const;
    void destroy(Image& i) const;
    // Device-local memory currently reported as used by this process (MiB), or -1 if unavailable.
    [[nodiscard]] double usedVramMiB() const;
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

void barrier(VkCommandBuffer cmd);
void transition(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to);
VkPipeline computePipeline(const Device& device, VkPipelineLayout layout, const std::string& spvPath,
                           const char* entry);

} // namespace seedlab::graphics
