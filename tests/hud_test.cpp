#include "cli/hud.hpp"
#include "cli/sheet.hpp"
#include "graphics/png.hpp"

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* what, int line) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
    }
}

#define CHECK(condition) check((condition), #condition, __LINE__)

} // namespace

int main(int argc, char** argv) {
    using namespace seedlab::cli;
    constexpr int width = 1280;
    constexpr int height = HUD_HEIGHT;
    const std::string_view left = "SEEDLAB | COAST-SHALLOW | T 1.2S | 60 FPS | 1X | PLAY";
    const std::string_view right =
        "SPACE PAUSE | ARROWS SUN | +/- EXP | [ ] SPEED | F FULL | R RESET | S PNG | H HUD | ESC QUIT";

    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width) * height * 4, 0);
    std::vector<std::uint8_t> bgra(rgba.size(), 0);
    renderHudBar(rgba.data(), width, height, left, right, false);
    renderHudBar(bgra.data(), width, height, left, right, true);

    std::size_t textPixels = 0;
    std::size_t channelDiff = 0;
    bool leftHasText = false;
    bool rightHasText = false;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * width + x) * 4;
            const bool bright = rgba[i] > 100 || rgba[i + 1] > 100 || rgba[i + 2] > 100;
            if (bright) {
                ++textPixels;
                if (x < width / 2)
                    leftHasText = true;
                if (x > width / 2)
                    rightHasText = true;
            }
            if (rgba[i] != bgra[i] || rgba[i + 2] != bgra[i + 2])
                ++channelDiff;
        }
    }
    CHECK(textPixels > 500);
    CHECK(channelDiff > 500);
    CHECK(leftHasText);
    CHECK(rightHasText);

    // Right text is right-aligned: last column of the bar stays padding-empty, glyphs appear near the right edge.
    bool rightEdgeNear = false;
    for (int y = 0; y < height; ++y) {
        for (int x = width - 12; x < width - HUD_PADDING_X; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * width + x) * 4;
            if (rgba[i] > 100 || rgba[i + 1] > 100 || rgba[i + 2] > 100)
                rightEdgeNear = true;
        }
    }
    CHECK(rightEdgeNear);

    // Narrow/clipping case must not write out of bounds.
    std::vector<std::uint8_t> small(40 * HUD_HEIGHT * 4, 0);
    renderHudBar(small.data(), 40, HUD_HEIGHT, left, right, false);
    CHECK(small[0] != 0 || small[1] != 0 || small[2] != 0);

    // Contact-sheet composition: grid layout, gap background, tile copy, label bars and label truncation.
    {
        using namespace seedlab;
        const auto solid = [](std::uint32_t w, std::uint32_t h, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
            core::Image image;
            image.width = w;
            image.height = h;
            image.rgba.resize(static_cast<std::size_t>(w) * h * 4);
            for (std::size_t i = 0; i < image.rgba.size(); i += 4) {
                image.rgba[i] = r;
                image.rgba[i + 1] = g;
                image.rgba[i + 2] = b;
                image.rgba[i + 3] = 255;
            }
            return image;
        };
        const core::Image red = solid(80, 24, 240, 20, 10);
        const core::Image green = solid(80, 24, 10, 200, 30);
        const core::Image blue = solid(80, 24, 10, 20, 230);
        const std::vector<SheetTile> tiles{{&red, "archipelago 7 v0 | 1234abcd"},
                                           {&green, "glacier 7 v0 | 5678ef01"},
                                           {&blue, ""}};
        const core::Image sheet = composeContactSheet(tiles, 2, 2);
        CHECK(sheet.width == 2 * 80 + 2);
        CHECK(sheet.height == 2 * 24 + 2);
        const auto pixel = [&](const core::Image& image, std::uint32_t x, std::uint32_t y) {
            return image.rgba.data() + (static_cast<std::size_t>(y) * image.width + x) * 4;
        };
        // Top rows stay image pixels.
        CHECK(pixel(sheet, 5, 1)[0] == 240 && pixel(sheet, 5, 1)[1] == 20);
        CHECK(pixel(sheet, 82 + 5, 1)[1] == 200);
        CHECK(pixel(sheet, 5, 24 + 2 + 1)[2] == 230);
        // Gap + lower-right unused area are dark background.
        CHECK(pixel(sheet, 80, 3)[0] == 10 && pixel(sheet, 80, 3)[1] == 14 && pixel(sheet, 80, 3)[2] == 20);
        CHECK(pixel(sheet, 82 + 10, 24 + 2 + 10)[0] == 10 && pixel(sheet, 82 + 10, 24 + 2 + 10)[2] == 20);
        CHECK(pixel(sheet, 5, 24 + 2 + 10)[2] == 230); // tile 3 has no label; pixel data preserved
        // Labeled tiles have bright glyph pixels in their bottom bar.
        std::size_t labelBright = 0;
        for (std::uint32_t y = 24 - HUD_HEIGHT; y < 24; ++y) {
            for (std::uint32_t x = 0; x < 80; ++x) {
                const std::uint8_t* p = pixel(sheet, x, y);
                if (p[0] > 100 || p[1] > 100 || p[2] > 100)
                    ++labelBright;
            }
        }
        CHECK(labelBright > 20);
        CHECK(composeContactSheet(std::vector<SheetTile>{}, 3).empty());
        const core::Image singleColumn = composeContactSheet(tiles, 0, 2);
        CHECK(singleColumn.width == 80);
        CHECK(singleColumn.height == 3 * 24 + 2 * 2);
        const core::Image threeColumns = composeContactSheet(tiles, 9, 2);
        CHECK(threeColumns.width == 3 * 80 + 2 * 2);
        CHECK(threeColumns.height == 24);
        CHECK(truncateSheetLabel("short", 320) == "short");
        const std::string longLabel(70, 'X');
        const std::string truncated = truncateSheetLabel(longLabel, 320);
        CHECK(truncated.size() == 44);
        CHECK(truncated.ends_with("..."));
        CHECK(truncateSheetLabel("anything", 10).empty());
    }

    if (argc >= 2) {
        std::vector<std::uint8_t> preview(rgba.size(), 255);
        for (std::size_t i = 0; i < rgba.size(); i += 4) {
            preview[i] = rgba[i];
            preview[i + 1] = rgba[i + 1];
            preview[i + 2] = rgba[i + 2];
        }
        seedlab::graphics::writePng(argv[1], preview.data(), width, height);
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d hud test(s) failed\n", failures);
        return 1;
    }
    std::cout << "hud tests passed\n";
    return 0;
}
