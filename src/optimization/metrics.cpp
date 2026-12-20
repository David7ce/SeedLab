#include "optimization/metrics.hpp"

#include "core/hash.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace seedlab::optimization {

namespace {

double channelValue(const core::Image& image, std::uint32_t x, std::uint32_t y, int channel) {
    return static_cast<double>(image.rgba[(static_cast<std::size_t>(y) * image.width + x) * 4u +
                                          static_cast<std::size_t>(channel)]) /
           255.0;
}

// SSIM per channel: 8x8 windows with stride 4 (full image for tiny inputs), L=1, K1=0.01, K2=0.03.
double ssimChannel(const core::Image& reference, const core::Image& candidate, int channel) {
    const std::uint32_t w = reference.width;
    const std::uint32_t h = reference.height;
    if (w == 0 || h == 0)
        return 1.0;
    const std::uint32_t winW = std::min<std::uint32_t>(8u, w);
    const std::uint32_t winH = std::min<std::uint32_t>(8u, h);
    const std::uint32_t strideW = w <= 8u ? 1u : 4u;
    const std::uint32_t strideH = h <= 8u ? 1u : 4u;
    std::vector<std::uint32_t> xs;
    std::vector<std::uint32_t> ys;
    for (std::uint32_t x = 0; x + winW <= w; x += strideW) {
        xs.push_back(x);
        if (x + winW == w)
            break;
    }
    if (xs.empty() || xs.back() != w - winW)
        xs.push_back(w - winW);
    for (std::uint32_t y = 0; y + winH <= h; y += strideH) {
        ys.push_back(y);
        if (y + winH == h)
            break;
    }
    if (ys.empty() || ys.back() != h - winH)
        ys.push_back(h - winH);

    constexpr double C1 = 0.01 * 0.01;
    constexpr double C2 = 0.03 * 0.03;
    const double n = static_cast<double>(winW) * static_cast<double>(winH);
    double total = 0.0;
    for (std::uint32_t wy : ys) {
        for (std::uint32_t wx : xs) {
            double sumR = 0.0, sumC = 0.0, sumRR = 0.0, sumCC = 0.0, sumRC = 0.0;
            for (std::uint32_t yy = 0; yy < winH; ++yy) {
                for (std::uint32_t xx = 0; xx < winW; ++xx) {
                    const double r = channelValue(reference, wx + xx, wy + yy, channel);
                    const double c = channelValue(candidate, wx + xx, wy + yy, channel);
                    sumR += r;
                    sumC += c;
                    sumRR += r * r;
                    sumCC += c * c;
                    sumRC += r * c;
                }
            }
            const double muR = sumR / n;
            const double muC = sumC / n;
            const double varR = std::max(0.0, sumRR / n - muR * muR);
            const double varC = std::max(0.0, sumCC / n - muC * muC);
            const double cov = sumRC / n - muR * muC;
            const double numerator = (2.0 * muR * muC + C1) * (2.0 * cov + C2);
            const double denominator = (muR * muR + muC * muC + C1) * (varR + varC + C2);
            total += numerator / denominator;
        }
    }
    return total / static_cast<double>(xs.size() * ys.size());
}

double edgeMagnitude(const core::Image& image, std::uint32_t x, std::uint32_t y, int channel) {
    const std::uint32_t xm = x > 0 ? x - 1 : 0;
    const std::uint32_t xp = x + 1 < image.width ? x + 1 : image.width - 1;
    const std::uint32_t ym = y > 0 ? y - 1 : 0;
    const std::uint32_t yp = y + 1 < image.height ? y + 1 : image.height - 1;
    const double gx = 0.5 * (channelValue(image, xp, y, channel) - channelValue(image, xm, y, channel));
    const double gy = 0.5 * (channelValue(image, x, yp, channel) - channelValue(image, x, ym, channel));
    return std::sqrt(gx * gx + gy * gy);
}

} // namespace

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
        metrics.ssim = 1.0;
        metrics.edgeMeanAbsError = 0.0;
        return metrics;
    }
    if (metrics.identical) {
        metrics.psnrDb = std::numeric_limits<double>::infinity();
        metrics.ssim = 1.0;
        metrics.edgeMeanAbsError = 0.0;
        return metrics;
    }

    double absSum = 0.0;
    double sqSum = 0.0;
    double edgeSum = 0.0;
    double ssimSum = 0.0;
    for (std::size_t i = 0; i < reference.rgba.size(); ++i) {
        if (i % 4 == 3)
            continue; // alpha is always opaque and excluded from fidelity metrics
        const double diff = (static_cast<double>(reference.rgba[i]) - static_cast<double>(candidate.rgba[i])) / 255.0;
        absSum += std::fabs(diff);
        sqSum += diff * diff;
    }
    for (int channel = 0; channel < 3; ++channel) {
        ssimSum += ssimChannel(reference, candidate, channel);
        for (std::uint32_t y = 0; y < reference.height; ++y) {
            for (std::uint32_t x = 0; x < reference.width; ++x) {
                edgeSum += std::fabs(edgeMagnitude(reference, x, y, channel) -
                                     edgeMagnitude(candidate, x, y, channel));
            }
        }
    }
    const double samples = static_cast<double>(pixelCount * 3);
    metrics.meanAbsError = absSum / samples;
    metrics.rmse = std::sqrt(sqSum / samples);
    if (metrics.rmse == 0.0)
        metrics.psnrDb = std::numeric_limits<double>::infinity();
    else
        metrics.psnrDb = 20.0 * std::log10(1.0 / metrics.rmse);
    metrics.ssim = std::clamp(ssimSum / 3.0, -1.0, 1.0);
    metrics.edgeMeanAbsError = edgeSum / samples;
    return metrics;
}

bool dominates(double timeA, double errorA, double timeB, double errorB) {
    return timeA <= timeB && errorA <= errorB && (timeA < timeB || errorA < errorB);
}

} // namespace seedlab::optimization
