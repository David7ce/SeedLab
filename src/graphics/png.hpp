// Minimal PNG writer (uncompressed deflate blocks): no image library needed.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace seedlab::graphics {

inline bool writePng(const char* path, const unsigned char* rgba, std::uint32_t width, std::uint32_t height) {
    std::vector<unsigned char> raw;
    raw.reserve((static_cast<std::size_t>(width) * 3 + 1) * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        raw.push_back(0); // no filter
        for (std::uint32_t x = 0; x < width; ++x) {
            const unsigned char* p = rgba + (static_cast<std::size_t>(y) * width + x) * 4;
            raw.insert(raw.end(), p, p + 3);
        }
    }

    std::vector<unsigned char> z{0x78, 0x01};
    for (std::size_t at = 0; at < raw.size(); at += 65535) {
        const auto len = static_cast<std::uint16_t>(std::min<std::size_t>(65535, raw.size() - at));
        const auto inverse = static_cast<std::uint16_t>(~len);
        z.insert(z.end(), {static_cast<unsigned char>(at + len == raw.size()), static_cast<unsigned char>(len),
                           static_cast<unsigned char>(len >> 8), static_cast<unsigned char>(inverse),
                           static_cast<unsigned char>(inverse >> 8)});
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(at),
                 raw.begin() + static_cast<std::ptrdiff_t>(at + len));
    }
    std::uint32_t a = 1, b = 0;
    for (unsigned char c : raw) {
        a = (a + c) % 65521;
        b = (b + a) % 65521;
    }
    const std::uint32_t adler = (b << 16) | a;
    for (int s = 24; s >= 0; s -= 8)
        z.push_back(static_cast<unsigned char>(adler >> s));

    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t n = 0; n < 256; ++n) {
        std::uint32_t c = n;
        for (int k = 0; k < 8; ++k)
            c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
        table[n] = c;
    }

    std::FILE* f = std::fopen(path, "wb");
    if (!f)
        return false;
    const auto big = [](std::vector<unsigned char>& out, std::uint32_t v) {
        for (int s = 24; s >= 0; s -= 8)
            out.push_back(static_cast<unsigned char>(v >> s));
    };
    const auto chunk = [&](const char* type, const std::vector<unsigned char>& data) {
        std::vector<unsigned char> out;
        big(out, static_cast<std::uint32_t>(data.size()));
        out.insert(out.end(), type, type + 4);
        out.insert(out.end(), data.begin(), data.end());
        std::uint32_t crc = 0xffffffffu;
        for (std::size_t i = 4; i < out.size(); ++i)
            crc = table[(crc ^ out[i]) & 0xff] ^ (crc >> 8);
        big(out, crc ^ 0xffffffffu);
        std::fwrite(out.data(), 1, out.size(), f);
    };
    constexpr unsigned char magic[8]{137, 80, 78, 71, 13, 10, 26, 10};
    std::fwrite(magic, 1, 8, f);
    std::vector<unsigned char> header;
    big(header, width);
    big(header, height);
    header.insert(header.end(), {8, 2, 0, 0, 0});
    chunk("IHDR", header);
    chunk("IDAT", z);
    chunk("IEND", {});
    return std::fclose(f) == 0;
}

} // namespace seedlab::graphics
