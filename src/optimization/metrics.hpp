// Image comparison and multi-objective measurement records.
#pragma once

#include "core/image.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace seedlab::optimization {

struct ImageMetrics {
    double meanAbsError = 0.0; // normalized [0, 1], averaged over RGB channels
    double rmse = 0.0;         // normalized [0, 1]
    double psnrDb = 0.0;       // +infinity when identical
    double ssim = 1.0;         // mean SSIM over RGB channels, [−1, 1] (1 = identical); 8×8 windows stride 4, L=1
    double edgeMeanAbsError = 0.0; // normalized [0, 1] mean absolute gradient-magnitude error over RGB channels
    bool identical = false;    // byte-identical RGBA
    std::string hash;          // SHA-256 of the RGBA bytes
};

[[nodiscard]] std::string imageHash(const core::Image& image);

// Throws std::invalid_argument if the images differ in size.
[[nodiscard]] ImageMetrics compareImages(const core::Image& reference, const core::Image& candidate);

// Pareto dominance on objectives where both values are minimized (e.g. time, error).
[[nodiscard]] bool dominates(double timeA, double errorA, double timeB, double errorB);

} // namespace seedlab::optimization
