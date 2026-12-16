#include "audio.hpp"
#include "png.hpp"
#include "renderer.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr const char* HELP = R"(reality-engine [options]
  --width N --height N   window size (default 1920 1080)
  --fullscreen
  --particles N          particle count (default 1048576)
  --volume-steps N       fog samples per ray (default 40)
  --scale F              internal render scale, 0.25..1 (default 1)
  --time S               start at second S of the song
  --no-audio             silent: the clock is the system timer
  --no-vsync
  --frames N             quit after N frames
  --bench N              N frames without vsync or audio, then print GPU/CPU/VRAM statistics
  --screenshot FILE.png  render --time S (after 3 s of simulation warm-up) and save it
  --wav FILE.wav         write 60 s of the soundtrack and exit
  --validate             Vulkan validation layers, including synchronisation checks
Keys: space pause, left/right seek 8 bars (needs --no-audio), r reload shaders, f fullscreen, esc quit)";

struct Options {
    int width = 1920, height = 1080;
    bool fullscreen = false, audio = true, vsync = true, validate = false;
    long frames = 0, bench = 0;
    double start = 0.0;
    std::string screenshot, wav;
    Settings settings;
};

Options parse(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto value = [&]() -> const char* {
            if (i + 1 >= argc)
                throw std::runtime_error(a + " needs a value");
            return argv[++i];
        };
        if (a == "--width") o.width = std::max(64, std::atoi(value()));
        else if (a == "--height") o.height = std::max(64, std::atoi(value()));
        else if (a == "--fullscreen") o.fullscreen = true;
        else if (a == "--particles") o.settings.particles = static_cast<std::uint32_t>(std::clamp(std::atol(value()), 256L, 4L << 20));
        else if (a == "--volume-steps") o.settings.volumeSteps = static_cast<std::uint32_t>(std::clamp(std::atoi(value()), 1, 256));
        else if (a == "--scale") o.settings.renderScale = std::clamp(static_cast<float>(std::atof(value())), 0.25f, 1.0f);
        else if (a == "--time") o.start = std::max(0.0, std::atof(value()));
        else if (a == "--no-audio") o.audio = false;
        else if (a == "--no-vsync") o.vsync = false;
        else if (a == "--frames") o.frames = std::atol(value());
        else if (a == "--bench") { o.bench = std::atol(value()); o.audio = o.vsync = false; }
        else if (a == "--screenshot") { o.screenshot = value(); o.audio = o.vsync = false; }
        else if (a == "--wav") o.wav = value();
        else if (a == "--validate") o.validate = true;
        else if (a == "--help" || a == "-h") { std::puts(HELP); std::exit(0); }
        else throw std::runtime_error("unknown option " + a + " (see --help)");
    }
    return o;
}

struct Frame {
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence done;
    VkSemaphore acquired;
};

struct Stats {
    std::vector<double> gpu, cpu;
    std::array<double, PASS_COUNT> passes{};
};

double percentile(std::vector<double> v, double p) {
    if (v.empty())
        return 0.0;
    std::ranges::sort(v);
    return v[static_cast<std::size_t>(p * static_cast<double>(v.size() - 1))];
}

double mean(const std::vector<double>& v) {
    double sum = 0.0;
    for (double x : v)
        sum += x;
    return v.empty() ? 0.0 : sum / static_cast<double>(v.size());
}

int run(const Options& options) {
    if (!SDL_Init(SDL_INIT_VIDEO))
        throw std::runtime_error(SDL_GetError());
    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (options.fullscreen)
        flags |= SDL_WINDOW_FULLSCREEN;
    SDL_Window* window = SDL_CreateWindow("reality-engine", options.width, options.height, flags);
    if (!window)
        throw std::runtime_error(SDL_GetError());

    gpu::Device device;
    device.init(window, options.validate);
    std::printf("GPU: %s (Vulkan %u.%u.%u)\n", device.properties.deviceName, VK_API_VERSION_MAJOR(device.properties.apiVersion),
                VK_API_VERSION_MINOR(device.properties.apiVersion), VK_API_VERSION_PATCH(device.properties.apiVersion));

    const auto windowPixels = [&] {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window, &w, &h);
        return VkExtent2D{static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)};
    };
    gpu::Swapchain swapchain;
    swapchain.create(device, windowPixels(), options.vsync);

    Renderer renderer;
    renderer.init(device, options.settings, std::string(SDL_GetBasePath()) + "shaders", swapchain.extent);

    std::array<Frame, FRAMES_IN_FLIGHT> frames{};
    for (Frame& f : frames) {
        VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool.queueFamilyIndex = device.family;
        VK_CHECK(vkCreateCommandPool(device.handle, &pool, nullptr, &f.pool));
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool = f.pool;
        alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(device.handle, &alloc, &f.cmd));
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
        VK_CHECK(vkCreateFence(device.handle, &fence, nullptr, &f.done));
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(device.handle, &semaphore, nullptr, &f.acquired));
    }

    // Screenshots simulate 3 seconds at a fixed step so particles have settled.
    const bool shot = !options.screenshot.empty();
    constexpr double STEP = 1.0 / 60.0;
    constexpr long WARMUP = 180;
    const long limit = shot ? WARMUP + 1 : options.bench ? options.bench : options.frames;
    gpu::Buffer readback;

    Audio audio;
    bool audioRunning = options.audio && audio.start(options.start);
    if (options.audio && !audioRunning)
        std::fputs("no audio device: running silent\n", stderr);

    Stats stats;
    double clock = shot ? std::max(0.0, options.start - WARMUP * STEP) : options.start;
    double previousTime = clock;
    Uint64 previousTick = SDL_GetPerformanceCounter();
    Uint64 titleTick = previousTick;
    bool running = true, paused = false, resized = false, fullscreen = options.fullscreen;
    long count = 0;

    while (running) {
        for (SDL_Event e; SDL_PollEvent(&e);) {
            if (e.type == SDL_EVENT_QUIT)
                running = false;
            else if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
                resized = !shot && !options.bench;
            else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                if (e.key.key == SDLK_ESCAPE) running = false;
                if (e.key.key == SDLK_SPACE) { paused = !paused; if (audioRunning) audio.setPaused(paused); }
                if (e.key.key == SDLK_F) SDL_SetWindowFullscreen(window, fullscreen = !fullscreen);
                if (e.key.key == SDLK_R && renderer.reloadShaders()) std::puts("shaders reloaded");
                if (!audioRunning && e.key.key == SDLK_RIGHT) clock += music::BAR * music::SECTION_BARS;
                if (!audioRunning && e.key.key == SDLK_LEFT) clock = std::max(0.0, clock - music::BAR * music::SECTION_BARS);
            }
        }
        if (!running)
            break;
        // Minimised windows have a 0x0 surface, sometimes before SDL reports them as minimised.
        if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) || !gpu::Swapchain::surfaceHasArea(device)) {
            SDL_Delay(50);
            previousTick = SDL_GetPerformanceCounter();
            continue;
        }
        if (resized) {
            vkDeviceWaitIdle(device.handle);
            swapchain.destroy(device);
            swapchain.create(device, windowPixels(), options.vsync);
            renderer.resize(swapchain.extent);
            resized = false;
        }

        const int slot = static_cast<int>(count % FRAMES_IN_FLIGHT);
        Frame& f = frames[slot];
        VK_CHECK(vkWaitForFences(device.handle, 1, &f.done, VK_TRUE, UINT64_MAX));
        std::array<double, PASS_COUNT> ms{};
        if (renderer.timings(slot, ms) && count > 10) {
            double total = 0.0;
            for (int i = 0; i < PASS_COUNT; ++i) {
                stats.passes[i] += ms[i];
                total += ms[i];
            }
            stats.gpu.push_back(total);
        }

        std::uint32_t image = 0;
        const VkResult acquired = vkAcquireNextImageKHR(device.handle, swapchain.handle, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &image);
        if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
            resized = true;
            continue;
        }
        gpu::check(acquired, "vkAcquireNextImageKHR");

        const Uint64 tick = SDL_GetPerformanceCounter();
        const double wall = static_cast<double>(tick - previousTick) / static_cast<double>(SDL_GetPerformanceFrequency());
        previousTick = tick;
        if (shot || options.bench)
            clock += count ? STEP : 0.0; // deterministic
        else if (audioRunning)
            clock = audio.time();
        else if (!paused)
            clock += wall;
        const float dt = paused ? 0.0f : static_cast<float>(std::clamp(clock - previousTime, 0.0, 0.05));
        previousTime = clock;

        const Uint64 cpuStart = SDL_GetPerformanceCounter();
        VK_CHECK(vkResetFences(device.handle, 1, &f.done));
        VK_CHECK(vkResetCommandPool(device.handle, f.pool, 0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK_CHECK(vkBeginCommandBuffer(f.cmd, &begin));
        renderer.record(f.cmd, slot, clock, dt, static_cast<std::uint32_t>(count));

        // Blit the finished image to the swapchain (handles format and size differences).
        const gpu::Image& out = renderer.output();
        gpu::barrier(f.cmd);
        gpu::transition(f.cmd, swapchain.images[image], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageBlit region{};
        region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.srcOffsets[1] = {static_cast<int>(out.extent.width), static_cast<int>(out.extent.height), 1};
        region.dstOffsets[1] = {static_cast<int>(swapchain.extent.width), static_cast<int>(swapchain.extent.height), 1};
        vkCmdBlitImage(f.cmd, out.handle, VK_IMAGE_LAYOUT_GENERAL, swapchain.images[image],
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
        gpu::transition(f.cmd, swapchain.images[image], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);

        if (shot && count + 1 == limit) {
            readback = device.buffer(VkDeviceSize{out.extent.width} * out.extent.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            VkBufferImageCopy copy{};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = out.extent;
            vkCmdCopyImageToBuffer(f.cmd, out.handle, VK_IMAGE_LAYOUT_GENERAL, readback.handle, 1, &copy);
            gpu::barrier(f.cmd);
        }
        VK_CHECK(vkEndCommandBuffer(f.cmd));

        VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        wait.semaphore = f.acquired;
        wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkSemaphoreSubmitInfo signal = wait;
        signal.semaphore = swapchain.rendered[image];
        VkCommandBufferSubmitInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        commands.commandBuffer = f.cmd;
        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.waitSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &commands;
        submit.signalSemaphoreInfoCount = 1;
        submit.pSignalSemaphoreInfos = &signal;
        VK_CHECK(vkQueueSubmit2(device.queue, 1, &submit, f.done));
        if (count > 10)
            stats.cpu.push_back(static_cast<double>(SDL_GetPerformanceCounter() - cpuStart) * 1000.0 /
                                static_cast<double>(SDL_GetPerformanceFrequency()));

        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &swapchain.rendered[image];
        present.swapchainCount = 1;
        present.pSwapchains = &swapchain.handle;
        present.pImageIndices = &image;
        const VkResult presented = vkQueuePresentKHR(device.queue, &present);
        if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR)
            resized = !shot && !options.bench;
        else
            gpu::check(presented, "vkQueuePresentKHR");

        ++count;
        if (tick - titleTick > SDL_GetPerformanceFrequency() / 2 && !stats.gpu.empty()) {
            char title[128];
            std::snprintf(title, sizeof title, "reality-engine | gpu %.2f ms | frame %.2f ms | VRAM %.0f MiB",
                          stats.gpu.back(), wall * 1000.0, device.usedVramMiB());
            SDL_SetWindowTitle(window, title);
            titleTick = tick;
        }
        if (limit && count >= limit)
            running = false;
    }

    VK_CHECK(vkDeviceWaitIdle(device.handle));

    int status = 0;
    if (shot && readback.mapped) {
        const VkExtent3D e = renderer.output().extent;
        if (writePng(options.screenshot.c_str(), static_cast<const unsigned char*>(readback.mapped), e.width, e.height))
            std::printf("screenshot: %s (%ux%u, t=%.2f s)\n", options.screenshot.c_str(), e.width, e.height, previousTime);
        else
            status = 1;
        device.destroy(readback);
    }
    if (!stats.gpu.empty()) {
        const double n = static_cast<double>(stats.gpu.size());
        std::printf("song time %.2f s (audio clock: %s)\n", previousTime, audioRunning ? "yes" : "no");
        std::printf("frames: %ld, render %ux%u, %u particles\n", count, renderer.output().extent.width,
                    renderer.output().extent.height, options.settings.particles);
        std::printf("GPU ms: mean %.2f, p95 %.2f, max %.2f\n", mean(stats.gpu), percentile(stats.gpu, 0.95), percentile(stats.gpu, 1.0));
        for (int i = 0; i < PASS_COUNT; ++i)
            std::printf("  %-14s %.2f\n", PASS_NAMES[i], stats.passes[i] / n);
        std::printf("CPU ms (record+submit): mean %.3f, p95 %.3f\n", mean(stats.cpu), percentile(stats.cpu, 0.95));
        std::printf("VRAM used by the process: %.0f MiB\n", device.usedVramMiB());
    }
    if (options.validate) {
        std::printf("validation errors: %d\n", device.validationErrors);
        if (device.validationErrors)
            status = 2;
    }

    for (Frame& f : frames) {
        vkDestroySemaphore(device.handle, f.acquired, nullptr);
        vkDestroyFence(device.handle, f.done, nullptr);
        vkDestroyCommandPool(device.handle, f.pool, nullptr);
    }
    renderer.destroy();
    swapchain.destroy(device);
    device.destroy();
    SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const Options options = parse(argc, argv);
        if (!options.wav.empty())
            return writeWav(options.wav.c_str(), 60.0) ? 0 : 1;
        return run(options);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
