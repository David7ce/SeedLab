#include "cli/hud.hpp"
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
