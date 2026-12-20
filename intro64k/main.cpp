// SeedLab 64K Intro: dependency-free Win32 + dynamic Vulkan runtime.
// No CRT/STL; embeds a raw-deflate compressed SPIR-V shader (intro64k/shader_data.inc).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <vulkan/vulkan.h>
#include <stddef.h>
#include <stdint.h>

#include "shader_data.inc"

extern "C" int _fltused = 0;

extern "C" void* memset(void* dst, int c, size_t n) {
    volatile unsigned char* p = static_cast<volatile unsigned char*>(dst);
    while (n--)
        *p++ = static_cast<unsigned char>(c);
    return dst;
}

extern "C" void* memcpy(void* dst, const void* src, size_t n) {
    volatile unsigned char* d = static_cast<volatile unsigned char*>(dst);
    const volatile unsigned char* s = static_cast<const volatile unsigned char*>(src);
    while (n--)
        *d++ = *s++;
    return dst;
}

// ---------------------------------------------------------------------------------------------------------------
// Tiny raw-deflate decompressor (stored/fixed/dynamic Huffman blocks).
// ---------------------------------------------------------------------------------------------------------------
struct Huff {
    unsigned short count[16];
    unsigned short symbol[288];
};

struct Inflater {
    const unsigned char* in;
    unsigned inSize;
    unsigned inPos;
    unsigned bitBuf;
    int bitCnt;
    unsigned char* out;
    unsigned outCap;
    unsigned outPos;
    bool bad;
};

static unsigned infBits(Inflater& s, int n) {
    while (s.bitCnt < n) {
        if (s.inPos >= s.inSize) {
            s.bad = true;
            return 0;
        }
        s.bitBuf |= static_cast<unsigned>(s.in[s.inPos++]) << s.bitCnt;
        s.bitCnt += 8;
    }
    const unsigned mask = (1u << n) - 1u;
    const unsigned v = s.bitBuf & mask;
    s.bitBuf >>= n;
    s.bitCnt -= n;
    return v;
}

static void infBuild(Huff& h, const unsigned char* lengths, int n) {
    for (int i = 0; i < 16; ++i)
        h.count[i] = 0;
    for (int sym = 0; sym < n; ++sym)
        ++h.count[lengths[sym]];
    unsigned short offs[16];
    unsigned sum = 0;
    for (int len = 1; len < 16; ++len) {
        offs[len] = static_cast<unsigned short>(sum);
        sum += h.count[len];
    }
    for (int sym = 0; sym < n; ++sym) {
        const unsigned char len = lengths[sym];
        if (len)
            h.symbol[offs[len]++] = static_cast<unsigned short>(sym);
    }
}

static bool infDecode(Inflater& s, const Huff& h, unsigned& sym) {
    int code = 0;
    int first = 0;
    int index = 0;
    for (int len = 1; len <= 15; ++len) {
        code |= static_cast<int>(infBits(s, 1));
        const int count = h.count[len];
        if (code - count < first) {
            sym = h.symbol[index + (code - first)];
            return true;
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    s.bad = true;
    return false;
}

static void infFixedTrees(Huff& lit, Huff& dist) {
    unsigned char lengths[288];
    for (int i = 0; i < 144; ++i)
        lengths[i] = 8;
    for (int i = 144; i < 256; ++i)
        lengths[i] = 9;
    for (int i = 256; i < 280; ++i)
        lengths[i] = 7;
    for (int i = 280; i < 288; ++i)
        lengths[i] = 8;
    infBuild(lit, lengths, 288);
    for (int i = 0; i < 32; ++i)
        lengths[i] = 5;
    infBuild(dist, lengths, 32);
}

static void infBlock(Inflater& s, const Huff& lit, const Huff& dist) {
    static const unsigned short LBASE[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11, 13, 15, 17, 19, 23, 27,
                                             31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const unsigned char LEXT[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                           2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const unsigned short DBASE[30] = {1,    2,    3,    4,    5,    7,    9,    13,   17,   25,
                                             33,   49,   65,   97,   129,  193,  257,  385,  513,  769,
                                             1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const unsigned char DEXT[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                           6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        unsigned sym = 0;
        if (!infDecode(s, lit, sym))
            return;
        if (sym < 256) {
            if (s.outPos >= s.outCap) {
                s.bad = true;
                return;
            }
            s.out[s.outPos++] = static_cast<unsigned char>(sym);
        } else if (sym == 256) {
            return;
        } else {
            sym -= 257;
            if (sym >= 29) {
                s.bad = true;
                return;
            }
            unsigned len = LBASE[sym] + infBits(s, LEXT[sym]);
            unsigned dsym = 0;
            if (!infDecode(s, dist, dsym) || dsym >= 30) {
                s.bad = true;
                return;
            }
            const unsigned d = DBASE[dsym] + infBits(s, DEXT[dsym]);
            if (s.bad || d == 0 || d > s.outPos || s.outPos + len > s.outCap) {
                s.bad = true;
                return;
            }
            for (unsigned i = 0; i < len; ++i) {
                s.out[s.outPos] = s.out[s.outPos - d];
                ++s.outPos;
            }
        }
    }
}

static bool infDeflate(const unsigned char* in, unsigned inSize, unsigned char* out, unsigned outCap,
                       unsigned* outLen) {
    Inflater s{in, inSize, 0, 0, 0, out, outCap, 0, false};
    unsigned finalBit = 0;
    do {
        finalBit = infBits(s, 1);
        const unsigned type = infBits(s, 2);
        if (s.bad)
            return false;
        if (type == 0) {
            s.bitBuf = 0;
            s.bitCnt = 0;
            if (s.inPos + 4 > s.inSize)
                return false;
            const unsigned len = s.in[s.inPos] | (static_cast<unsigned>(s.in[s.inPos + 1]) << 8);
            const unsigned nlen = s.in[s.inPos + 2] | (static_cast<unsigned>(s.in[s.inPos + 3]) << 8);
            s.inPos += 4;
            if (((len ^ 0xffffu) != nlen) || s.inPos + len > s.inSize || s.outPos + len > s.outCap)
                return false;
            for (unsigned i = 0; i < len; ++i)
                s.out[s.outPos++] = s.in[s.inPos++];
        } else if (type == 1) {
            Huff lit, dist;
            infFixedTrees(lit, dist);
            infBlock(s, lit, dist);
        } else if (type == 2) {
            const unsigned hlit = infBits(s, 5) + 257;
            const unsigned hdist = infBits(s, 5) + 1;
            const unsigned hclen = infBits(s, 4) + 4;
            static const unsigned char order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                                                    11, 4,  12, 3, 13, 2, 14, 1, 15};
            unsigned char clens[19];
            for (int i = 0; i < 19; ++i)
                clens[i] = 0;
            for (unsigned i = 0; i < hclen; ++i)
                clens[order[i]] = static_cast<unsigned char>(infBits(s, 3));
            Huff code;
            infBuild(code, clens, 19);
            unsigned char lengths[320];
            const unsigned total = hlit + hdist;
            if (total > 320)
                return false;
            unsigned n = 0;
            while (n < total) {
                unsigned sym = 0;
                if (!infDecode(s, code, sym))
                    return false;
                if (sym < 16) {
                    lengths[n++] = static_cast<unsigned char>(sym);
                } else {
                    unsigned rep = 0;
                    unsigned char val = 0;
                    if (sym == 16) {
                        if (n == 0)
                            return false;
                        val = lengths[n - 1];
                        rep = 3 + infBits(s, 2);
                    } else if (sym == 17) {
                        rep = 3 + infBits(s, 3);
                    } else if (sym == 18) {
                        rep = 11 + infBits(s, 7);
                    } else {
                        return false;
                    }
                    if (s.bad || n + rep > total)
                        return false;
                    while (rep--)
                        lengths[n++] = val;
                }
            }
            if (s.bad)
                return false;
            Huff lit, dist;
            infBuild(lit, lengths, static_cast<int>(hlit));
            infBuild(dist, lengths + hlit, static_cast<int>(hdist));
            infBlock(s, lit, dist);
        } else {
            return false;
        }
        if (s.bad)
            return false;
    } while (!finalBit);
    *outLen = s.outPos;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Minimal dynamic Vulkan bindings (only functions used by the intro).
// ---------------------------------------------------------------------------------------------------------------
#define INSTANCE_FUNCS(X)                                                                                          \
    X(vkCreateWin32SurfaceKHR)                                                                                     \
    X(vkEnumeratePhysicalDevices)                                                                                  \
    X(vkGetPhysicalDeviceQueueFamilyProperties)                                                                    \
    X(vkGetPhysicalDeviceSurfaceSupportKHR)                                                                        \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)                                                                   \
    X(vkGetPhysicalDeviceSurfaceFormatsKHR)                                                                        \
    X(vkGetPhysicalDeviceMemoryProperties)                                                                         \
    X(vkCreateDevice)                                                                                              \
    X(vkGetDeviceQueue)                                                                                            \
    X(vkGetDeviceProcAddr)

#define DEVICE_FUNCS(X)                                                                                            \
    X(vkCreateSwapchainKHR)                                                                                        \
    X(vkGetSwapchainImagesKHR)                                                                                     \
    X(vkCreateImage)                                                                                               \
    X(vkGetImageMemoryRequirements)                                                                                \
    X(vkCreateImageView)                                                                                           \
    X(vkCreateBuffer)                                                                                              \
    X(vkGetBufferMemoryRequirements)                                                                               \
    X(vkAllocateMemory)                                                                                            \
    X(vkBindImageMemory)                                                                                           \
    X(vkBindBufferMemory)                                                                                          \
    X(vkMapMemory)                                                                                                 \
    X(vkCreateShaderModule)                                                                                        \
    X(vkCreateDescriptorSetLayout)                                                                                 \
    X(vkCreatePipelineLayout)                                                                                      \
    X(vkCreateComputePipelines)                                                                                    \
    X(vkCreateDescriptorPool)                                                                                      \
    X(vkAllocateDescriptorSets)                                                                                    \
    X(vkUpdateDescriptorSets)                                                                                      \
    X(vkCreateCommandPool)                                                                                         \
    X(vkAllocateCommandBuffers)                                                                                    \
    X(vkResetCommandBuffer)                                                                                        \
    X(vkBeginCommandBuffer)                                                                                        \
    X(vkEndCommandBuffer)                                                                                          \
    X(vkCmdPipelineBarrier)                                                                                        \
    X(vkCmdBlitImage)                                                                                              \
    X(vkCmdBindPipeline)                                                                                           \
    X(vkCmdBindDescriptorSets)                                                                                     \
    X(vkCmdDispatch)                                                                                               \
    X(vkQueueSubmit)                                                                                               \
    X(vkQueueWaitIdle)                                                                                             \
    X(vkCreateSemaphore)                                                                                           \
    X(vkAcquireNextImageKHR)                                                                                       \
    X(vkQueuePresentKHR)

#define DECL_FN(name) static PFN_##name name;
INSTANCE_FUNCS(DECL_FN)
DEVICE_FUNCS(DECL_FN)
#undef DECL_FN

static PFN_vkGetInstanceProcAddr pGetInstanceProcAddr;
static PFN_vkCreateInstance pCreateInstance;

static HWND g_hwnd;
static VkInstance g_instance;
static VkSurfaceKHR g_surface;
static VkPhysicalDevice g_phys;
static VkDevice g_device;
static VkQueue g_queue;
static uint32_t g_queueFamily;
static VkSwapchainKHR g_swapchain;
static VkImage g_swapImages[16];
static uint32_t g_swapCount;
static VkImage g_targetImage;
static VkDeviceMemory g_targetMemory;
static VkImageView g_targetView;
static VkBuffer g_ubo;
static VkDeviceMemory g_uboMemory;
static void* g_uboPtr;
static VkSemaphore g_acquireSemaphore;
static VkCommandBuffer g_cmd;
static VkPipeline g_pipeline;
static VkPipelineLayout g_pipelineLayout;
static VkDescriptorSet g_descriptorSet;
static VkImageLayout g_targetLayout = VK_IMAGE_LAYOUT_UNDEFINED;
alignas(4) static unsigned char g_spirv[131072];

static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags wanted,
                               const VkPhysicalDeviceMemoryProperties& props) {
    for (uint32_t i = 0; i < props.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) && (props.memoryTypes[i].propertyFlags & wanted) == wanted)
            return i;
    for (uint32_t i = 0; i < props.memoryTypeCount; ++i)
        if (typeBits & (1u << i))
            return i;
    return 0xffffffffu;
}

static bool imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                         VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage,
                         VkPipelineStageFlags dstStage) {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = oldLayout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    return true;
}

static bool initVulkan() {
    HMODULE loader = LoadLibraryA("vulkan-1.dll");
    if (!loader)
        return false;
    pGetInstanceProcAddr =
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(loader, "vkGetInstanceProcAddr"));
    pCreateInstance = reinterpret_cast<PFN_vkCreateInstance>(GetProcAddress(loader, "vkCreateInstance"));
    if (!pGetInstanceProcAddr || !pCreateInstance)
        return false;

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "SeedLab 64K";
    app.applicationVersion = 0x40;
    app.apiVersion = VK_API_VERSION_1_1;
    const char* extensions[2] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = extensions;
    if (pCreateInstance(&ici, nullptr, &g_instance) < 0)
        return false;

#define LOAD_INSTANCE(name)                                                                                         \
    name = reinterpret_cast<PFN_##name>(pGetInstanceProcAddr(g_instance, #name));                                  \
    if (!name)                                                                                                     \
        return false;
    INSTANCE_FUNCS(LOAD_INSTANCE)
#undef LOAD_INSTANCE

    VkWin32SurfaceCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    sci.hinstance = GetModuleHandleW(nullptr);
    sci.hwnd = g_hwnd;
    if (vkCreateWin32SurfaceKHR(g_instance, &sci, nullptr, &g_surface) < 0)
        return false;

    uint32_t devCount = 8;
    VkPhysicalDevice devices[8];
    if (vkEnumeratePhysicalDevices(g_instance, &devCount, devices) < 0 || devCount == 0)
        return false;
    if (devCount > 8)
        devCount = 8;
    bool haveDevice = false;
    for (uint32_t di = 0; di < devCount && !haveDevice; ++di) {
        VkPhysicalDevice phys = devices[di];
        uint32_t qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(phys, &qCount, nullptr);
        if (qCount > 16)
            qCount = 16;
        VkQueueFamilyProperties qProps[16];
        if (qCount)
            vkGetPhysicalDeviceQueueFamilyProperties(phys, &qCount, qProps);
        for (uint32_t qi = 0; qi < qCount; ++qi) {
            if ((qProps[qi].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) !=
                (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT))
                continue;
            VkBool32 supported = VK_FALSE;
            if (vkGetPhysicalDeviceSurfaceSupportKHR(phys, qi, g_surface, &supported) < 0 || !supported)
                continue;
            g_phys = phys;
            g_queueFamily = qi;
            haveDevice = true;
            break;
        }
    }
    if (!haveDevice)
        return false;

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = g_queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    const char* deviceExt = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = &deviceExt;
    if (vkCreateDevice(g_phys, &dci, nullptr, &g_device) < 0)
        return false;

    PFN_vkGetDeviceProcAddr getDeviceProc =
        reinterpret_cast<PFN_vkGetDeviceProcAddr>(pGetInstanceProcAddr(g_instance, "vkGetDeviceProcAddr"));
    if (!getDeviceProc)
        return false;
#define LOAD_DEVICE(name)                                                                                          \
    name = reinterpret_cast<PFN_##name>(getDeviceProc(g_device, #name));                                           \
    if (!name)                                                                                                     \
        return false;
    DEVICE_FUNCS(LOAD_DEVICE)
#undef LOAD_DEVICE
    vkGetDeviceQueue(g_device, g_queueFamily, 0, &g_queue);

    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(g_phys, &memProps);

    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_phys, g_surface, &caps) < 0)
        return false;
    uint32_t fmtCount = 32;
    VkSurfaceFormatKHR formats[32];
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(g_phys, g_surface, &fmtCount, formats) < 0 || fmtCount == 0)
        return false;
    if (fmtCount > 32)
        fmtCount = 32;
    VkSurfaceFormatKHR swapFormat = formats[0];
    for (uint32_t i = 0; i < fmtCount; ++i) {
        if (formats[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
            swapFormat = formats[i];
            break;
        }
        if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM)
            swapFormat = formats[i];
    }

    const uint32_t W = 960;
    const uint32_t H = 540;
    VkSwapchainCreateInfoKHR swci{};
    swci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    swci.surface = g_surface;
    swci.minImageCount = caps.minImageCount + 1;
    if (caps.maxImageCount && swci.minImageCount > caps.maxImageCount)
        swci.minImageCount = caps.maxImageCount;
    swci.imageFormat = swapFormat.format;
    swci.imageColorSpace = swapFormat.colorSpace;
    swci.imageExtent.width = W;
    swci.imageExtent.height = H;
    swci.imageArrayLayers = 1;
    swci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    swci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    swci.preTransform = caps.currentTransform;
    swci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                              ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                              : VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
    swci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    swci.clipped = VK_TRUE;
    if (vkCreateSwapchainKHR(g_device, &swci, nullptr, &g_swapchain) < 0)
        return false;
    g_swapCount = 16;
    if (vkGetSwapchainImagesKHR(g_device, g_swapchain, &g_swapCount, g_swapImages) < 0 || g_swapCount == 0 ||
        g_swapCount > 16)
        return false;

    // Compute target image (storage image R8G8B8A8_UNORM) + view.
    VkImageCreateInfo imci{};
    imci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imci.imageType = VK_IMAGE_TYPE_2D;
    imci.format = VK_FORMAT_R8G8B8A8_UNORM;
    imci.extent.width = W;
    imci.extent.height = H;
    imci.extent.depth = 1;
    imci.mipLevels = 1;
    imci.arrayLayers = 1;
    imci.samples = VK_SAMPLE_COUNT_1_BIT;
    imci.tiling = VK_IMAGE_TILING_OPTIMAL;
    imci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    imci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(g_device, &imci, nullptr, &g_targetImage) < 0)
        return false;
    VkMemoryRequirements ireq{};
    vkGetImageMemoryRequirements(g_device, g_targetImage, &ireq);
    VkMemoryAllocateInfo iai{};
    iai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    iai.allocationSize = ireq.size;
    iai.memoryTypeIndex = findMemoryType(ireq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, memProps);
    if (iai.memoryTypeIndex == 0xffffffffu || vkAllocateMemory(g_device, &iai, nullptr, &g_targetMemory) < 0)
        return false;
    if (vkBindImageMemory(g_device, g_targetImage, g_targetMemory, 0) < 0)
        return false;
    VkImageViewCreateInfo ivci{};
    ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = g_targetImage;
    ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    ivci.subresourceRange.levelCount = 1;
    ivci.subresourceRange.layerCount = 1;
    if (vkCreateImageView(g_device, &ivci, nullptr, &g_targetView) < 0)
        return false;

    // Uniform buffer: float4 timeRes.
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = 16;
    bci.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(g_device, &bci, nullptr, &g_ubo) < 0)
        return false;
    VkMemoryRequirements breq{};
    vkGetBufferMemoryRequirements(g_device, g_ubo, &breq);
    VkMemoryAllocateInfo bai{};
    bai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    bai.allocationSize = breq.size;
    bai.memoryTypeIndex = findMemoryType(breq.memoryTypeBits,
                                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                         memProps);
    if (bai.memoryTypeIndex == 0xffffffffu || vkAllocateMemory(g_device, &bai, nullptr, &g_uboMemory) < 0)
        return false;
    if (vkBindBufferMemory(g_device, g_ubo, g_uboMemory, 0) < 0 || vkMapMemory(g_device, g_uboMemory, 0, 16, 0, &g_uboPtr) < 0)
        return false;

    // Decompress the embedded SPIR-V shader.
    unsigned spvSize = 0;
    if (!infDeflate(kIntroShaderPacked, kIntroShaderPackedSize, g_spirv, sizeof(g_spirv), &spvSize) ||
        spvSize != kIntroShaderRawSize || (spvSize & 3u) != 0)
        return false;
    VkShaderModuleCreateInfo smci{};
    smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    smci.codeSize = spvSize;
    smci.pCode = reinterpret_cast<const uint32_t*>(g_spirv);
    VkShaderModule shader;
    if (vkCreateShaderModule(g_device, &smci, nullptr, &shader) < 0)
        return false;

    VkDescriptorSetLayoutBinding bindings[2]{};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo dslci{};
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 2;
    dslci.pBindings = bindings;
    VkDescriptorSetLayout setLayout;
    if (vkCreateDescriptorSetLayout(g_device, &dslci, nullptr, &setLayout) < 0)
        return false;

    VkDescriptorPoolSize poolSizes[2]= {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
                                        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
    VkDescriptorPoolCreateInfo dpci{};
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.maxSets = 1;
    dpci.poolSizeCount = 2;
    dpci.pPoolSizes = poolSizes;
    VkDescriptorPool descPool;
    if (vkCreateDescriptorPool(g_device, &dpci, nullptr, &descPool) < 0)
        return false;
    VkDescriptorSetAllocateInfo dsai{};
    dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = descPool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &setLayout;
    if (vkAllocateDescriptorSets(g_device, &dsai, &g_descriptorSet) < 0)
        return false;
    VkDescriptorBufferInfo dbi{g_ubo, 0, 16};
    VkDescriptorImageInfo dii{VK_NULL_HANDLE, g_targetView, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet writes[2]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = g_descriptorSet;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[0].pBufferInfo = &dbi;
    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = g_descriptorSet;
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[1].pImageInfo = &dii;
    vkUpdateDescriptorSets(g_device, 2, writes, 0, nullptr);

    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &setLayout;
    if (vkCreatePipelineLayout(g_device, &plci, nullptr, &g_pipelineLayout) < 0)
        return false;
    VkPipelineShaderStageCreateInfo stage{};
    stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    stage.module = shader;
    stage.pName = "main";
    VkComputePipelineCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    cpci.stage = stage;
    cpci.layout = g_pipelineLayout;
    if (vkCreateComputePipelines(g_device, VK_NULL_HANDLE, 1, &cpci, nullptr, &g_pipeline) < 0)
        return false;

    VkCommandPoolCreateInfo cpInfo{};
    cpInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpInfo.queueFamilyIndex = g_queueFamily;
    VkCommandPool cmdPool;
    if (vkCreateCommandPool(g_device, &cpInfo, nullptr, &cmdPool) < 0)
        return false;
    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = cmdPool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(g_device, &cbai, &g_cmd) < 0)
        return false;
    VkSemaphoreCreateInfo semci{};
    semci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    if (vkCreateSemaphore(g_device, &semci, nullptr, &g_acquireSemaphore) < 0)
        return false;
    return true;
}

static bool renderFrame(float time) {
    float* u = static_cast<float*>(g_uboPtr);
    u[0] = time;
    u[1] = 960.0f;
    u[2] = 540.0f;
    u[3] = 0.0f;

    uint32_t imageIndex = 0;
    const VkResult acquire = vkAcquireNextImageKHR(g_device, g_swapchain, UINT64_MAX, g_acquireSemaphore,
                                                    VK_NULL_HANDLE, &imageIndex);
    if (acquire < 0)
        return false;
    if (vkResetCommandBuffer(g_cmd, 0) < 0)
        return false;
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(g_cmd, &begin) < 0)
        return false;

    // Acquired swapchain image: undefined/present -> transfer dst.
    imageBarrier(g_cmd, g_swapImages[imageIndex], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                 VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    // Compute target image to GENERAL.
    const VkImageLayout oldTarget = g_targetLayout;
    imageBarrier(g_cmd, g_targetImage, oldTarget, VK_IMAGE_LAYOUT_GENERAL,
                 oldTarget == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_TRANSFER_READ_BIT,
                 VK_ACCESS_SHADER_WRITE_BIT,
                 oldTarget == VK_IMAGE_LAYOUT_UNDEFINED ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
                                                        : VK_PIPELINE_STAGE_TRANSFER_BIT,
                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    vkCmdBindPipeline(g_cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_pipeline);
    vkCmdBindDescriptorSets(g_cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_pipelineLayout, 0, 1, &g_descriptorSet, 0,
                            nullptr);
    vkCmdDispatch(g_cmd, (960 + 7) / 8, (540 + 7) / 8, 1);
    // Shader writes -> blit source.
    imageBarrier(g_cmd, g_targetImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                 VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkImageBlit blit{};
    blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    blit.srcSubresource.layerCount = 1;
    blit.srcOffsets[1].x = 960;
    blit.srcOffsets[1].y = 540;
    blit.srcOffsets[1].z = 1;
    blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    blit.dstSubresource.layerCount = 1;
    blit.dstOffsets[1].x = 960;
    blit.dstOffsets[1].y = 540;
    blit.dstOffsets[1].z = 1;
    vkCmdBlitImage(g_cmd, g_targetImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_swapImages[imageIndex],
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
    imageBarrier(g_cmd, g_swapImages[imageIndex], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                 VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    g_targetLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    if (vkEndCommandBuffer(g_cmd) < 0)
        return false;

    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &g_acquireSemaphore;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &g_cmd;
    if (vkQueueSubmit(g_queue, 1, &submit, VK_NULL_HANDLE) < 0)
        return false;
    vkQueueWaitIdle(g_queue);
    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.swapchainCount = 1;
    present.pSwapchains = &g_swapchain;
    present.pImageIndices = &imageIndex;
    return vkQueuePresentKHR(g_queue, &present) >= 0;
}

static int runIntro() {
    WNDCLASSA wc{};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = "SeedLab64K";
    if (!RegisterClassA(&wc))
        return 1;
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT rect{0, 0, 960, 540};
    AdjustWindowRect(&rect, style, FALSE);
    g_hwnd = CreateWindowExA(0, wc.lpszClassName, "SeedLab 64K", style | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT,
                             rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_hwnd)
        return 1;
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    if (!initVulkan())
        return 2;

    LARGE_INTEGER freq{};
    LARGE_INTEGER start{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    MSG msg{};
    for (;;) {
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT)
                return 0;
            DispatchMessageA(&msg);
        }
        if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)
            return 0;
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const float time = static_cast<float>(static_cast<double>(now.QuadPart - start.QuadPart) /
                                              static_cast<double>(freq.QuadPart));
        if (!renderFrame(time))
            return 3;
        Sleep(1);
    }
}

extern "C" void entry() { ExitProcess(static_cast<UINT>(runIntro())); }
