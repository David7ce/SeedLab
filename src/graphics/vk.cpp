#define VOLK_IMPLEMENTATION
#include "graphics/vk.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace seedlab::graphics {

void check(VkResult result, const char* what) {
    if (result < 0)
        throw std::runtime_error(std::string(what) + " failed with VkResult " + std::to_string(result));
}

namespace {

VKAPI_ATTR VkBool32 VKAPI_CALL onMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT,
                                         const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    std::fprintf(stderr, "[vulkan] %s\n", data->pMessage);
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
        ++static_cast<Device*>(user)->validationErrors;
    return VK_FALSE;
}

bool has(const std::vector<VkExtensionProperties>& list, const char* name) {
    return std::ranges::any_of(list, [&](const auto& e) { return std::strcmp(e.extensionName, name) == 0; });
}

} // namespace

void Device::init(SDL_Window* window, bool validate) {
    VK_CHECK(volkInitialize());

    std::vector<const char*> extensions;
    std::vector<const char*> layers;
    if (window) {
        Uint32 count = 0;
        const char* const* wsi = SDL_Vulkan_GetInstanceExtensions(&count);
        if (!wsi)
            throw std::runtime_error(SDL_GetError());
        extensions.assign(wsi, wsi + count);
    }
    if (validate) {
        std::uint32_t n = 0;
        vkEnumerateInstanceLayerProperties(&n, nullptr);
        std::vector<VkLayerProperties> available(n);
        vkEnumerateInstanceLayerProperties(&n, available.data());
        if (!std::ranges::any_of(available, [](const auto& l) {
                return std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0;
            }))
            throw std::runtime_error("validation requested but the layer is missing: run scripts/bootstrap.ps1 -Validation");
        layers.push_back("VK_LAYER_KHRONOS_validation");
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "SeedLab";
    app.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    app.apiVersion = VK_API_VERSION_1_3;

    VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug.pfnUserCallback = onMessage;
    debug.pUserData = this;

    VkValidationFeatureEnableEXT sync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
    features.enabledValidationFeatureCount = 1;
    features.pEnabledValidationFeatures = &sync;
    features.pNext = &debug;

    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pNext = validate ? &features : nullptr;
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    info.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    info.ppEnabledLayerNames = layers.data();
    VK_CHECK(vkCreateInstance(&info, nullptr, &instance));
    volkLoadInstance(instance);
    if (validate)
        VK_CHECK(vkCreateDebugUtilsMessengerEXT(instance, &debug, nullptr, &messenger));
    if (window && !SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface))
        throw std::runtime_error(SDL_GetError());

    // Pick a discrete GPU with a queue that fits headless compute or windowed present.
    std::uint32_t n = 0;
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &n, nullptr));
    if (n == 0)
        throw std::runtime_error("no Vulkan physical device found");
    std::vector<VkPhysicalDevice> devices(n);
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &n, devices.data()));
    int bestScore = -1;
    for (VkPhysicalDevice candidate : devices) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(candidate, &p);
        if (p.apiVersion < VK_API_VERSION_1_3)
            continue;
        std::uint32_t families = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, nullptr);
        std::vector<VkQueueFamilyProperties> list(families);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, list.data());
        for (std::uint32_t i = 0; i < families; ++i) {
            constexpr VkQueueFlags needed = VK_QUEUE_COMPUTE_BIT;
            if ((list[i].queueFlags & needed) != needed)
                continue;
            if (window) {
                VkBool32 present = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &present);
                constexpr VkQueueFlags presentNeeded = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
                if (!present || (list[i].queueFlags & presentNeeded) != presentNeeded)
                    continue;
            }
            int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3
                        : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                                                                                 : 1;
            if (score > bestScore) {
                bestScore = score;
                physical = candidate;
                family = i;
                properties = p;
                timestampSupported = properties.limits.timestampPeriod > 0.0f && list[i].timestampValidBits > 0;
            }
            break;
        }
    }
    if (bestScore < 0)
        throw std::runtime_error(window ? "no Vulkan 1.3 GPU that can present to this window"
                                        : "no Vulkan 1.3 compute GPU found");

    VkPhysicalDeviceDriverProperties driverProps{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driverProps};
    vkGetPhysicalDeviceProperties2(physical, &props2);
    properties = props2.properties;
    driverName = driverProps.driverName;
    driverInfo = driverProps.driverInfo;

    vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> available(n);
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, available.data());
    std::vector<const char*> wanted;
    if (window)
        wanted.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    memoryBudget = has(available, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (memoryBudget)
        wanted.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

    VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    vkGetPhysicalDeviceFeatures2(physical, &supported);
    if (!supported.features.shaderStorageImageWriteWithoutFormat)
        throw std::runtime_error("GPU lacks shaderStorageImageWriteWithoutFormat");

    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    v13.synchronization2 = VK_TRUE;
    VkPhysicalDeviceFeatures2 enabled{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v13};
    enabled.features.shaderStorageImageWriteWithoutFormat = VK_TRUE;
    enabled.features.shaderStorageImageReadWithoutFormat = supported.features.shaderStorageImageReadWithoutFormat;
    enabled.features.shaderStorageImageArrayDynamicIndexing =
        supported.features.shaderStorageImageArrayDynamicIndexing;
    enabled.features.shaderSampledImageArrayDynamicIndexing =
        supported.features.shaderSampledImageArrayDynamicIndexing;

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queueInfo.queueFamilyIndex = family;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &enabled};
    deviceInfo.queueCreateInfoCount = 1;
    deviceInfo.pQueueCreateInfos = &queueInfo;
    deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(wanted.size());
    deviceInfo.ppEnabledExtensionNames = wanted.data();
    VK_CHECK(vkCreateDevice(physical, &deviceInfo, nullptr, &handle));
    volkLoadDevice(handle);
    vkGetDeviceQueue(handle, family, 0, &queue);
}

void Device::destroy() {
    if (handle)
        vkDestroyDevice(handle, nullptr);
    if (surface)
        vkDestroySurfaceKHR(instance, surface, nullptr);
    if (messenger)
        vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
    if (instance)
        vkDestroyInstance(instance, nullptr);
    handle = VK_NULL_HANDLE;
    surface = VK_NULL_HANDLE;
    messenger = VK_NULL_HANDLE;
    instance = VK_NULL_HANDLE;
}

std::uint32_t Device::memoryType(std::uint32_t bits, VkMemoryPropertyFlags flags) const {
    VkPhysicalDeviceMemoryProperties memory;
    vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & flags) == flags)
            return i;
    throw std::runtime_error("no suitable Vulkan memory type");
}

Buffer Device::buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags flags) const {
    Buffer b;
    b.size = size;
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    VK_CHECK(vkCreateBuffer(handle, &info, nullptr, &b.handle));
    VkMemoryRequirements need;
    vkGetBufferMemoryRequirements(handle, b.handle, &need);
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = need.size;
    alloc.memoryTypeIndex = memoryType(need.memoryTypeBits, flags);
    VK_CHECK(vkAllocateMemory(handle, &alloc, nullptr, &b.memory));
    VK_CHECK(vkBindBufferMemory(handle, b.handle, b.memory, 0));
    if (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)
        VK_CHECK(vkMapMemory(handle, b.memory, 0, VK_WHOLE_SIZE, 0, &b.mapped));
    return b;
}

Image Device::image(VkExtent3D extent, VkFormat format, VkImageUsageFlags usage) const {
    Image image;
    image.extent = extent;
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = extent.depth > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = extent;
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.usage = usage;
    VK_CHECK(vkCreateImage(handle, &info, nullptr, &image.handle));
    VkMemoryRequirements need;
    vkGetImageMemoryRequirements(handle, image.handle, &need);
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = need.size;
    alloc.memoryTypeIndex = memoryType(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(handle, &alloc, nullptr, &image.memory));
    VK_CHECK(vkBindImageMemory(handle, image.handle, image.memory, 0));
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image.handle;
    view.viewType = extent.depth > 1 ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VK_CHECK(vkCreateImageView(handle, &view, nullptr, &image.view));
    return image;
}

void Device::destroy(Buffer& b) const {
    if (b.mapped)
        vkUnmapMemory(handle, b.memory);
    if (b.handle)
        vkDestroyBuffer(handle, b.handle, nullptr);
    if (b.memory)
        vkFreeMemory(handle, b.memory, nullptr);
    b = {};
}

void Device::destroy(Image& i) const {
    if (i.view)
        vkDestroyImageView(handle, i.view, nullptr);
    if (i.handle)
        vkDestroyImage(handle, i.handle, nullptr);
    if (i.memory)
        vkFreeMemory(handle, i.memory, nullptr);
    i = {};
}

double Device::usedVramMiB() const {
    if (!memoryBudget)
        return -1.0;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 memory{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &budget};
    vkGetPhysicalDeviceMemoryProperties2(physical, &memory);
    double used = 0.0;
    for (std::uint32_t i = 0; i < memory.memoryProperties.memoryHeapCount; ++i)
        if (memory.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            used += static_cast<double>(budget.heapUsage[i]) / (1024.0 * 1024.0);
    return used;
}

bool Swapchain::surfaceHasArea(const Device& device) {
    VkSurfaceCapabilitiesKHR caps;
    VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.physical, device.surface, &caps));
    return caps.currentExtent.width != 0 && caps.currentExtent.height != 0;
}

void Swapchain::create(const Device& device, VkExtent2D wanted, bool vsync) {
    VkSurfaceCapabilitiesKHR caps;
    VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.physical, device.surface, &caps));
    extent = caps.currentExtent.width != UINT32_MAX
                 ? caps.currentExtent
                 : VkExtent2D{std::clamp(wanted.width, caps.minImageExtent.width, caps.maxImageExtent.width),
                              std::clamp(wanted.height, caps.minImageExtent.height, caps.maxImageExtent.height)};

    std::uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(device.physical, device.surface, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(device.physical, device.surface, &n, formats.data());
    VkSurfaceFormatKHR chosen = formats.front();
    for (const auto& f : formats) // the shader already writes gamma-encoded values: avoid sRGB formats
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) {
            chosen = f;
            break;
        }
    format = chosen.format;

    mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync) {
        vkGetPhysicalDeviceSurfacePresentModesKHR(device.physical, device.surface, &n, nullptr);
        std::vector<VkPresentModeKHR> modes(n);
        vkGetPhysicalDeviceSurfacePresentModesKHR(device.physical, device.surface, &n, modes.data());
        for (VkPresentModeKHR m : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR})
            if (std::ranges::find(modes, m) != modes.end()) {
                mode = m;
                break;
            }
    }

    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        throw std::runtime_error("swapchain images cannot be blit targets");

    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = device.surface;
    info.minImageCount = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount)
        info.minImageCount = std::min(info.minImageCount, caps.maxImageCount);
    info.imageFormat = chosen.format;
    info.imageColorSpace = chosen.colorSpace;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = mode;
    info.clipped = VK_TRUE;
    VK_CHECK(vkCreateSwapchainKHR(device.handle, &info, nullptr, &handle));
    vkGetSwapchainImagesKHR(device.handle, handle, &n, nullptr);
    images.resize(n);
    vkGetSwapchainImagesKHR(device.handle, handle, &n, images.data());
    rendered.resize(n);
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto& s : rendered)
        VK_CHECK(vkCreateSemaphore(device.handle, &semaphore, nullptr, &s));
}

void Swapchain::destroy(const Device& device) {
    for (VkSemaphore s : rendered)
        vkDestroySemaphore(device.handle, s, nullptr);
    rendered.clear();
    images.clear();
    if (handle)
        vkDestroySwapchainKHR(device.handle, handle, nullptr);
    handle = VK_NULL_HANDLE;
}

void barrier(VkCommandBuffer cmd) {
    VkMemoryBarrier2 memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    memory.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    memory.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    memory.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    memory.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    info.memoryBarrierCount = 1;
    info.pMemoryBarriers = &memory;
    vkCmdPipelineBarrier2(cmd, &info);
}

void transition(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    info.imageMemoryBarrierCount = 1;
    info.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &info);
}

VkPipeline computePipeline(const Device& device, VkPipelineLayout layout, const std::string& spvPath, const char* entry) {
    std::ifstream file(spvPath, std::ios::binary | std::ios::ate);
    if (!file)
        throw std::runtime_error("missing shader " + spvPath + " (run the build target 'shaders')");
    std::vector<std::uint32_t> code(static_cast<std::size_t>(file.tellg()) / 4);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(code.data()), static_cast<std::streamsize>(code.size() * 4));

    VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    moduleInfo.codeSize = code.size() * 4;
    moduleInfo.pCode = code.data();
    VkShaderModule module = VK_NULL_HANDLE;
    VK_CHECK(vkCreateShaderModule(device.handle, &moduleInfo, nullptr, &module));
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = module;
    info.stage.pName = entry;
    info.layout = layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    const VkResult result = vkCreateComputePipelines(device.handle, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
    vkDestroyShaderModule(device.handle, module, nullptr);
    check(result, spvPath.c_str());
    return pipeline;
}

} // namespace seedlab::graphics
