// Objective anti-aliasing check: low-resolution CPU reference renders at 1/2/4/8 samples are compared
// against a 16-sample reference; error should decrease as samples increase, and repeated renders must match.
#include "optimization/metrics.hpp"
#include "runtime/render.hpp"
#include "seed/seed.hpp"

#include <cmath>
#include <cstdio>
#include <exception>
#include <string>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: aa-check <seed.json>\n");
        return 2;
    }
    const seedlab::seed::LoadResult loaded = seedlab::seed::loadSeedFile(argv[1]);
    if (!loaded.ok()) {
        std::fprintf(stderr, "aa-check: cannot load seed %s\n", argv[1]);
        return 2;
    }
    const seedlab::seed::Seed& seed = *loaded.seed;

    seedlab::runtime::RenderOptions options;
    options.width = 96;
    options.height = 54;
    options.threads = 0;
    options.samples = 16;
    const auto reference = seedlab::runtime::renderCpu(seed, options);

    struct Row {
        std::uint32_t samples;
        seedlab::optimization::ImageMetrics metrics;
        bool deterministic;
    };
    constexpr std::uint32_t counts[] = {1, 2, 4, 8};
    Row rows[4]{};
    bool ok = true;
    std::printf("aa-check: 96x54, reference samples=16 (%s)\n", seedlab::optimization::imageHash(reference.image).substr(0, 16).c_str());
    double previousMae = 1e9;
    double previousSsim = 0.0;
    double previousEdge = 1e9;
    for (std::size_t i = 0; i < 4; ++i) {
        options.samples = counts[i];
        const auto first = seedlab::runtime::renderCpu(seed, options);
        const auto second = seedlab::runtime::renderCpu(seed, options);
        rows[i].samples = counts[i];
        rows[i].metrics = seedlab::optimization::compareImages(reference.image, first.image);
        rows[i].deterministic =
            seedlab::optimization::imageHash(first.image) == seedlab::optimization::imageHash(second.image);
        std::printf("  samples=%2u: mae %.5f/255, rmse %.5f/255, psnr %.2f dB, ssim %.4f, edge_mae %.5f/255, deterministic=%s\n",
                    counts[i], rows[i].metrics.meanAbsError * 255.0, rows[i].metrics.rmse * 255.0,
                    rows[i].metrics.psnrDb, rows[i].metrics.ssim, rows[i].metrics.edgeMeanAbsError * 255.0,
                    rows[i].deterministic ? "yes" : "no");
        ok = ok && rows[i].deterministic;
        if (rows[i].metrics.meanAbsError > previousMae + 1e-9) {
            std::fprintf(stderr, "FAIL: error did not decrease from samples=%u to samples=%u\n", counts[i - 1],
                         counts[i]);
            ok = false;
        }
        if (rows[i].metrics.ssim + 1e-9 < previousSsim) {
            std::fprintf(stderr, "FAIL: SSIM did not increase from samples=%u to samples=%u\n", counts[i - 1],
                         counts[i]);
            ok = false;
        }
        if (rows[i].metrics.edgeMeanAbsError > previousEdge + 1e-9) {
            std::fprintf(stderr, "FAIL: edge error did not decrease from samples=%u to samples=%u\n", counts[i - 1],
                         counts[i]);
            ok = false;
        }
        previousMae = rows[i].metrics.meanAbsError;
        previousSsim = rows[i].metrics.ssim;
        previousEdge = rows[i].metrics.edgeMeanAbsError;
    }
    if (!ok) {
        std::fprintf(stderr, "aa-check failed\n");
        return 1;
    }
    std::printf("aa-check passed\n");
    return 0;
}
