// Contact-sheet composition for `seedlab generate --sheet` and gallery previews.
// Header-only, dependency-free: reuses the tiny 3x5 HUD font for tile labels.
#pragma once

#include "cli/hud.hpp"
#include "core/image.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace seedlab::cli {

struct SheetTile {
    const core::Image* image = nullptr;
    std::string label;
};

inline constexpr std::uint32_t SHEET_DEFAULT_GAP = 4;
inline constexpr std::uint32_t SHEET_DEFAULT_COLUMNS = 3;

[[nodiscard]] inline std::string truncateSheetLabel(std::string_view label, std::uint32_t tileWidth) {
    const std::uint32_t padding = 2u * static_cast<std::uint32_t>(HUD_PADDING_X);
    if (tileWidth <= padding + static_cast<std::uint32_t>(HUD_CHAR_ADVANCE))
        return {};
    const std::size_t maxChars = (tileWidth - padding) / static_cast<std::uint32_t>(HUD_CHAR_ADVANCE);
    if (label.size() <= maxChars)
        return std::string(label);
    if (maxChars <= 3)
        return std::string(label.substr(0, maxChars));
    return std::string(label.substr(0, maxChars - 3)) + "...";
}

// Grid of rendered tiles on a dark background. Tiles keep their pixel size; a dark label bar overlays the
// bottom HUD_HEIGHT pixels of each tile. columns is clamped to [1, tiles.size()].
[[nodiscard]] inline core::Image composeContactSheet(const std::vector<SheetTile>& tiles, std::uint32_t columns,
                                                     std::uint32_t gap = SHEET_DEFAULT_GAP) {
    core::Image sheet;
    if (tiles.empty())
        return sheet;
    std::uint32_t tileWidth = 0;
    std::uint32_t tileHeight = 0;
    for (const SheetTile& tile : tiles) {
        if (!tile.image || tile.image->empty())
            continue;
        tileWidth = std::max(tileWidth, tile.image->width);
        tileHeight = std::max(tileHeight, tile.image->height);
    }
    if (tileWidth == 0 || tileHeight == 0)
        return sheet;
    columns = std::clamp(columns, 1u, static_cast<std::uint32_t>(tiles.size()));
    const std::uint32_t count = static_cast<std::uint32_t>(tiles.size());
    const std::uint32_t rows = (count + columns - 1u) / columns;
    sheet.width = columns * tileWidth + (columns - 1u) * gap;
    sheet.height = rows * tileHeight + (rows - 1u) * gap;
    sheet.rgba.assign(static_cast<std::size_t>(sheet.width) * sheet.height * 4u, 0);
    for (std::size_t i = 0; i < sheet.rgba.size(); i += 4) {
        sheet.rgba[i] = 10;
        sheet.rgba[i + 1] = 14;
        sheet.rgba[i + 2] = 20;
        sheet.rgba[i + 3] = 255;
    }
    std::vector<std::uint8_t> labelBar;
    for (std::uint32_t index = 0; index < count; ++index) {
        const SheetTile& tile = tiles[index];
        const std::uint32_t col = index % columns;
        const std::uint32_t row = index / columns;
        const std::uint32_t x0 = col * (tileWidth + gap);
        const std::uint32_t y0 = row * (tileHeight + gap);
        if (tile.image && !tile.image->empty()) {
            const std::uint32_t copyWidth = std::min(tile.image->width, tileWidth);
            const std::uint32_t copyHeight = std::min(tile.image->height, tileHeight);
            for (std::uint32_t y = 0; y < copyHeight; ++y) {
                const std::uint8_t* src = tile.image->rgba.data() +
                                          static_cast<std::size_t>(y) * tile.image->width * 4u;
                std::uint8_t* dst = sheet.rgba.data() +
                                    (static_cast<std::size_t>(y0 + y) * sheet.width + x0) * 4u;
                std::copy_n(src, static_cast<std::size_t>(copyWidth) * 4u, dst);
            }
        }
        if (!tile.label.empty() && tileHeight >= static_cast<std::uint32_t>(HUD_HEIGHT)) {
            const std::string label = truncateSheetLabel(tile.label, tileWidth);
            if (!label.empty()) {
                labelBar.assign(static_cast<std::size_t>(tileWidth) * HUD_HEIGHT * 4u, 0);
                renderHudBar(labelBar.data(), static_cast<int>(tileWidth), HUD_HEIGHT, label, {}, false);
                const std::uint32_t barY = y0 + tileHeight - static_cast<std::uint32_t>(HUD_HEIGHT);
                for (int y = 0; y < HUD_HEIGHT; ++y) {
                    std::uint8_t* dst = sheet.rgba.data() +
                                        (static_cast<std::size_t>(barY + static_cast<std::uint32_t>(y)) * sheet.width +
                                         x0) * 4u;
                    const std::uint8_t* src =
                        labelBar.data() + static_cast<std::size_t>(y) * tileWidth * 4u;
                    std::copy_n(src, static_cast<std::size_t>(tileWidth) * 4u, dst);
                }
            }
        }
    }
    return sheet;
}

} // namespace seedlab::cli
