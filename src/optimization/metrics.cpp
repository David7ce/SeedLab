#include "optimization/metrics.hpp"

#include "core/hash.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace seedlab::optimization {

std::string imageHash(const core::Image& image) {
    return core::sha256Hex(std::string_view(reinterpret_cast<const char*>(image.rgba.data()), image.rgba.size()));
}

ImageMetrics compareImages(const core::Image& reference, const core::Image& candidate) {
    if (reference.width != candidate.width || reference.height != candidate.height ||
        reference.rgba.size() != candidate.rgba.size())
        throw std::invalid_argument("cannot compare images of different dimensions");

    ImageMetrics metrics;
    metrics.hash = imageHash(candidate);
    metrics.identical = (reference.rgba == candidate.rgba);
    const std::size_t pixelCount = static_cast<std::size_t>(reference.width) * reference.height;
    if (pixelCount == 0 || reference.rgba.empty()) {
        metrics.psnrDb = std::numeric_limits<double>::infinity();
        return metrics;
    }

    double absSum = 0.0;
    double sqSum = 0.0;
    for (std::size_t i = 0; i < reference.rgba.size(); ++i) {
        if (i % 4 == 3)
            continue; // alpha is always opaque and excluded from fidelity metrics
        const double diff = (static_cast<double>(reference.rgba[i]) - static_cast<double>(candidate.rgba[i])) / 255.0;
        absSum += std::fabs(diff);
        sqSum += diff * diff;
    }
    const double samples = static_cast<double>(pixelCount * 3);
    metrics.meanAbsError = absSum / samples;
    metrics.rmse = std::sqrt(sqSum / samples);
    if (metrics.rmse == 0.0)
        metrics.psnrDb = std::numeric_limits<double>::infinity();
    else
        metrics.psnrDb = 20.0 * std::log10(1.0 / metrics.rmse);
    return metrics;
}

bool dominates(double timeA, double errorA, double timeB, double errorB) {
    return timeA <= timeB && errorA <= errorB && (timeA < timeB || errorA < errorB);
}

} // namespace seedlab::optimization
