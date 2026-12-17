#include "cli/hud.hpp"
#include "graphics/png.hpp"

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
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
    CHECK(hudHeightForLines(4) == 96);
    CHECK(hudHeightForLines(3) == 74);
    CHECK(hudWidthForLines({"ABC"}, 500) == 3 * HUD_CHAR_ADVANCE + HUD_PADDING * 2);
    CHECK(hudWidthForLines({"A VERY LONG LINE THAT EXCEEDS THE WIDTH"}, 100) == 100);

    const std::vector<std::string> lines{
        "SEEDLAB PREVIEW | COAST-SHALLOW | T 1.2S | 60 FPS | PLAY",
        "ESPACIO PAUSA/PLAY | FLECHAS SOL | +/- EXPOSICION | R RESET",
        "S GUARDAR PNG | H AYUDA | ESC SALIR",
        "ULTIMA TECLA: ESPACIO -> PAUSA",
    };
    const int width = 1020;
    const int height = hudHeightForLines(lines.size());
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width) * height * 4, 0);
    std::vector<std::uint8_t> bgra(rgba.size(), 0);
    renderHud(rgba.data(), width, height, lines, false);
    renderHud(bgra.data(), width, height, lines, true);

    std::size_t textPixels = 0;
    std::size_t channelDiff = 0;
    for (std::size_t i = 0; i < rgba.size(); i += 4) {
        if (rgba[i] > 100 || rgba[i + 1] > 100 || rgba[i + 2] > 100)
            ++textPixels;
        if (rgba[i] != bgra[i] || rgba[i + 2] != bgra[i + 2])
            ++channelDiff;
    }
    CHECK(textPixels > 500); // text actually rendered
    CHECK(channelDiff > 500); // RGBA vs BGRA swap honored

    // Clipping: a tiny buffer must not write out of bounds.
    std::vector<std::uint8_t> small(8 * 8 * 4, 0);
    renderHud(small.data(), 8, 8, lines, false);
    CHECK(small[0] != 0 || small[1] != 0 || small[2] != 0);

    if (argc >= 2) {
        // Manual inspection helper: hud-tests out.png
        std::vector<std::uint8_t> preview(rgba.size(), 255);
        for (std::size_t i = 0; i < rgba.size(); i += 4) {
            preview[i] = rgba[i];
            preview[i + 1] = rgba[i + 1];
            preview[i + 2] = rgba[i + 2];
        }
        seedlab::graphics::writePng(argv[1], preview.data(), static_cast<std::uint32_t>(width),
                                    static_cast<std::uint32_t>(height));
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d hud test(s) failed\n", failures);
        return 1;
    }
    std::cout << "hud tests passed\n";
    return 0;
}
