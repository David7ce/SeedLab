// Checks the soundtrack contract the renderer relies on: deterministic, bounded and in step.
#include "music.hpp"

#include <cmath>
#include <cstdio>

int main() {
    int failures = 0;
    const auto expect = [&](bool ok, const char* what) {
        if (!ok) {
            std::printf("FAIL: %s\n", what);
            ++failures;
        }
    };

    double peak = 0.0;
    for (int i = 0; i < 48000 * 70; i += 7) { // covers all four sections
        const auto s = music::sampleAt(i / 48000.0);
        expect(std::isfinite(s[0]) && std::isfinite(s[1]), "finite samples");
        peak = std::max({peak, std::abs(static_cast<double>(s[0])), std::abs(static_cast<double>(s[1]))});
        if (failures)
            break;
    }
    expect(peak <= 1.0, "no clipping");
    expect(peak > 0.3, "audible");
    expect(music::sampleAt(12.345) == music::sampleAt(12.345), "deterministic");

    const double drop = music::BAR * music::SECTION_BARS * 2;
    expect(music::sectionAt(drop + 0.01) == music::Section::Drop, "third section is the drop");
    expect(music::stateAt(drop).kick > 0.99f, "kick envelope starts on the beat");
    expect(music::stateAt(drop + music::BEAT * 0.9).kick < 0.1f, "kick envelope decays before the next one");
    expect(music::stateAt(0.5).kick == 0.0f, "no kick in the intro");

    std::printf("%s (peak %.2f)\n", failures ? "music test failed" : "music test passed", peak);
    return failures ? 1 : 0;
}
