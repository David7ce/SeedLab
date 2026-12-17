// CPU-side RGBA8 image container shared by backends, metrics and the PNG writer.
#pragma once

#include <cstdint>
#include <vector>

namespace seedlab::core {

struct Image {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;

    [[nodiscard]] bool empty() const { return width == 0 || height == 0 || rgba.empty(); }
};

} // namespace seedlab::core
