#include "synthesis/difference.hpp"

#include "runtime/render.hpp"

#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace seedlab::synthesis {

core::Image probeImage(const seed::Seed& seed, float time) {
    runtime::RenderOptions options;
    options.width = PROBE_WIDTH;
    options.height = PROBE_HEIGHT;
    options.samples = PROBE_SAMPLES;
    options.time = time;
    return std::move(runtime::renderCpu(seed, options).image);
}

double visibleDifference(const core::Image& a, const core::Image& b) {
    if (a.width != b.width || a.height != b.height || a.rgba.size() != b.rgba.size() || a.rgba.empty())
        throw std::invalid_argument("visible difference needs two non-empty images of equal size");
    std::size_t changed = 0;
    for (std::size_t i = 0; i < a.rgba.size(); i += 4) {
        for (std::size_t c = 0; c < 3; ++c) {
            if (std::abs(static_cast<int>(a.rgba[i + c]) - static_cast<int>(b.rgba[i + c])) > PROBE_CHANNEL_DELTA) {
                ++changed;
                break;
            }
        }
    }
    return static_cast<double>(changed) / static_cast<double>(a.rgba.size() / 4);
}

} // namespace seedlab::synthesis
