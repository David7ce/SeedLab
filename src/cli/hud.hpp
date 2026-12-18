// Tiny single-line HUD: a 3x5 bitmap font rendered into an RGBA/BGRA bar.
// Header-only, dependency-free; left status text and right-aligned key hints.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace seedlab::cli {

namespace hud_detail {

struct Glyph {
    char ch;
    std::array<std::uint8_t, 5> rows; // 3 bits per row (bit 2 = left pixel)
};

inline constexpr Glyph GLYPHS[] = {
    {'A', {2, 5, 7, 5, 5}},
    {'B', {6, 5, 6, 5, 6}},
    {'C', {3, 4, 4, 4, 3}},
    {'D', {6, 5, 5, 5, 6}},
    {'E', {7, 4, 6, 4, 7}},
    {'F', {7, 4, 6, 4, 4}},
    {'G', {3, 4, 5, 5, 3}},
    {'H', {5, 5, 7, 5, 5}},
    {'I', {7, 2, 2, 2, 7}},
    {'J', {1, 1, 1, 5, 2}},
    {'K', {5, 5, 6, 5, 5}},
    {'L', {4, 4, 4, 4, 7}},
    {'M', {5, 7, 7, 5, 5}},
    {'N', {6, 5, 5, 5, 5}},
    {'O', {2, 5, 5, 5, 2}},
    {'P', {6, 5, 6, 4, 4}},
    {'Q', {2, 5, 5, 7, 3}},
    {'R', {6, 5, 6, 5, 5}},
    {'S', {3, 4, 2, 1, 6}},
    {'T', {7, 2, 2, 2, 2}},
    {'U', {5, 5, 5, 5, 7}},
    {'V', {5, 5, 5, 5, 2}},
    {'W', {5, 5, 7, 7, 5}},
    {'X', {5, 5, 2, 5, 5}},
    {'Y', {5, 5, 2, 2, 2}},
    {'Z', {7, 1, 2, 4, 7}},
    {'0', {7, 5, 5, 5, 7}},
    {'1', {2, 6, 2, 2, 7}},
    {'2', {6, 1, 2, 4, 7}},
    {'3', {6, 1, 2, 1, 6}},
    {'4', {5, 5, 7, 1, 1}},
    {'5', {7, 4, 6, 1, 6}},
    {'6', {3, 4, 6, 5, 2}},
    {'7', {7, 1, 2, 2, 2}},
    {'8', {2, 5, 2, 5, 2}},
    {'9', {2, 5, 3, 1, 6}},
    {' ', {0, 0, 0, 0, 0}},
    {'.', {0, 0, 0, 0, 2}},
    {',', {0, 0, 0, 2, 4}},
    {':', {0, 2, 0, 2, 0}},
    {'/', {1, 1, 2, 4, 4}},
    {'-', {0, 0, 7, 0, 0}},
    {'+', {0, 2, 7, 2, 0}},
    {'=', {0, 7, 0, 7, 0}},
    {'|', {2, 2, 2, 2, 2}},
    {'>', {4, 2, 1, 2, 4}},
    {'<', {1, 2, 4, 2, 1}},
    {'_', {0, 0, 0, 0, 7}},
    {'[', {3, 2, 2, 2, 3}},
    {']', {6, 2, 2, 2, 6}},
    {'(', {1, 2, 2, 2, 1}},
    {')', {4, 2, 2, 2, 4}},
    {'%', {5, 1, 2, 4, 5}},
    {'?', {6, 1, 2, 0, 2}},
    {'!', {2, 2, 2, 0, 2}},
    {'#', {5, 7, 5, 7, 5}},
};

inline const Glyph* findGlyph(char c) {
    if (c >= 'a' && c <= 'z')
        c = static_cast<char>(c - 'a' + 'A');
    for (const Glyph& g : GLYPHS)
        if (g.ch == c)
            return &g;
    return nullptr;
}

inline void putPixel(std::uint8_t* pixels, int width, int height, int x, int y, std::uint8_t r, std::uint8_t g,
                     std::uint8_t b, bool bgra) {
    if (x < 0 || y < 0 || x >= width || y >= height)
        return;
    std::uint8_t* p = pixels + (static_cast<std::size_t>(y) * width + x) * 4;
    p[0] = bgra ? b : r;
    p[1] = g;
    p[2] = bgra ? r : b;
    p[3] = 255;
}

inline void drawText(std::uint8_t* pixels, int width, int height, int x0, int y0, std::string_view text,
                     std::uint8_t r, std::uint8_t g, std::uint8_t b, bool bgra, int minX = 0) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        const Glyph* glyph = findGlyph(text[i]);
        if (!glyph)
            continue;
        const int x = x0 + static_cast<int>(i) * 7;
        for (int row = 0; row < 5; ++row) {
            const std::uint8_t bits = glyph->rows[static_cast<std::size_t>(row)];
            for (int col = 0; col < 3; ++col) {
                if (!(bits & (1u << (2 - col))))
                    continue;
                for (int sy = 0; sy < 2; ++sy)
                    for (int sx = 0; sx < 2; ++sx) {
                        const int px = x + col * 2 + sx;
                        if (px < minX)
                            continue;
                        putPixel(pixels, width, height, px, y0 + row * 2 + sy, r, g, b, bgra);
                    }
            }
        }
    }
}

} // namespace hud_detail

// 3x5 font at 2x scale: glyph 6x10 px, advance 7 px, single-line bar height 20 px.
inline constexpr int HUD_CHAR_ADVANCE = 7;
inline constexpr int HUD_HEIGHT = 20;
inline constexpr int HUD_PADDING_X = 6;

// Renders a single-line dark bar: left text left-aligned, right text right-aligned.
// If the two texts would overlap, the right text is clipped from its left edge.
inline void renderHudBar(std::uint8_t* pixels, int width, int height, std::string_view left, std::string_view right,
                         bool bgra) {
    using namespace hud_detail;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const bool border = (y == height - 1);
            putPixel(pixels, width, height, x, y, border ? 54 : 12, border ? 92 : 18, border ? 120 : 28, bgra);
        }
    }
    const int y0 = (height - 10) / 2;
    drawText(pixels, width, height, HUD_PADDING_X, y0, left, 255, 205, 120, bgra, 0);
    const int leftEnd = HUD_PADDING_X + static_cast<int>(left.size()) * HUD_CHAR_ADVANCE + 10;
    const int rightX = width - HUD_PADDING_X - static_cast<int>(right.size()) * HUD_CHAR_ADVANCE;
    if (rightX >= leftEnd)
        drawText(pixels, width, height, rightX, y0, right, 205, 218, 230, bgra, 0);
    else
        drawText(pixels, width, height, rightX, y0, right, 205, 218, 230, bgra, leftEnd);
}

// Multi-line help panel: dark opaque backing with the status bar on top and left-aligned help lines below.
inline constexpr int HUD_HELP_LINE_HEIGHT = 14;
inline void renderHudPanel(std::uint8_t* pixels, int width, int height, std::string_view left,
                           std::string_view right, const std::string_view* helpLines, int helpLineCount, bool bgra) {
    using namespace hud_detail;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const bool border = (y == height - 1) || (x == width - 1);
            putPixel(pixels, width, height, x, y, border ? 54 : 10, border ? 92 : 16, border ? 120 : 26, bgra);
        }
    }
    const int barY = (HUD_HEIGHT - 10) / 2;
    drawText(pixels, width, height, HUD_PADDING_X, barY, left, 255, 205, 120, bgra, 0);
    const int leftEnd = HUD_PADDING_X + static_cast<int>(left.size()) * HUD_CHAR_ADVANCE + 10;
    const int rightX = width - HUD_PADDING_X - static_cast<int>(right.size()) * HUD_CHAR_ADVANCE;
    if (rightX >= leftEnd)
        drawText(pixels, width, height, rightX, barY, right, 205, 218, 230, bgra, 0);
    else
        drawText(pixels, width, height, rightX, barY, right, 205, 218, 230, bgra, leftEnd);
    int y = HUD_HEIGHT + 8;
    for (int i = 0; i < helpLineCount; ++i) {
        drawText(pixels, width, height, HUD_PADDING_X + 4, y, helpLines[i], 228, 236, 244, bgra, 0);
        y += HUD_HELP_LINE_HEIGHT;
    }
}

} // namespace seedlab::cli
