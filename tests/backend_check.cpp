// Cross-backend check: the GPU shader and CPU reference must agree within 8-bit rounding tolerance.
// Returns 77 (CTest SKIP_RETURN_CODE) when no Vulkan device is available.
#include "optimization/metrics.hpp"
#include "runtime/session.hpp"
#include "seed/seed.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <string>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: backend-check <seed.json>\n");
        return 2;
    }
    const seedlab::seed::LoadResult loaded = seedlab::seed::loadSeedFile(argv[1]);
    if (!loaded.ok()) {
        std::fprintf(stderr, "cannot load seed\n");
        return 2;
    }
    const seedlab::seed::Seed& seed = *loaded.seed;
    seedlab::runtime::RenderOptions options;
    options.width = 128;
    options.height = 72;
    options.threads = 1;
    if (argc >= 3)
        options.time = std::strtof(argv[2], nullptr);

    std::unique_ptr<seedlab::runtime::Session> gpu;
    try {
        gpu = std::make_unique<seedlab::runtime::Session>(seedlab::runtime::Backend::Gpu, SEEDLAB_SHADER_DIR);
    } catch (const std::exception& e) {
        const std::string message = e.what();
        if (message.find("missing shader") != std::string::npos) {
            std::fprintf(stderr, "backend-check failed: %s\n", message.c_str());
            return 1;
        }
        std::cout << "SKIP: no Vulkan GPU available: " << message << "\n";
        return 77;
    }

    seedlab::runtime::Session cpu(seedlab::runtime::Backend::Cpu, SEEDLAB_SHADER_DIR);
    const auto cpuOutcome = cpu.render(seed, options, true);
    const auto gpuOutcome = gpu->render(seed, options, true);
    if (cpuOutcome.image.width != gpuOutcome.image.width || cpuOutcome.image.height != gpuOutcome.image.height ||
        cpuOutcome.image.rgba.size() != gpuOutcome.image.rgba.size()) {
        std::fprintf(stderr, "FAIL: backend image dimensions differ\n");
        return 1;
    }

    const auto metrics = seedlab::optimization::compareImages(cpuOutcome.image, gpuOutcome.image);
    const auto again = gpu->render(seed, options, true);
    const bool deterministic = seedlab::optimization::imageHash(again.image) == seedlab::optimization::imageHash(gpuOutcome.image);

    std::printf("backend-check: %ux%u, t=%.2f s, mae %.4f/255, rmse %.4f/255, psnr %.2f dB, identical=%s, gpu deterministic=%s\n",
                cpuOutcome.image.width, cpuOutcome.image.height, options.time, metrics.meanAbsError * 255.0,
                metrics.rmse * 255.0, metrics.psnrDb, metrics.identical ? "yes" : "no",
                deterministic ? "yes" : "no");
    if (gpuOutcome.report.gpuTimingValid)
        std::printf("  gpu pass: %.4f ms (timestamp), wall %.4f ms\n", gpuOutcome.report.gpuMs,
                    gpuOutcome.report.wallMs);
    if (!deterministic) {
        std::fprintf(stderr, "FAIL: GPU render is not deterministic\n");
        return 1;
    }
    const double mae8 = metrics.meanAbsError * 255.0;
    if (mae8 > 3.0 || metrics.psnrDb < 28.0) {
        std::fprintf(stderr, "FAIL: CPU reference and GPU shader diverge (mae %.4f/255, psnr %.2f dB)\n", mae8,
                     metrics.psnrDb);
        return 1;
    }
    return 0;
}
