// The soundtrack as a pure function of time: the audio thread and the renderer evaluate the same
// song, so visuals are in sync by construction and any instant can be re-rendered exactly.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace music {

inline constexpr double BPM = 128.0;
inline constexpr double BEAT = 60.0 / BPM;
inline constexpr double BAR = BEAT * 4.0;
inline constexpr int SECTION_BARS = 8;

enum class Section { Intro, Build, Drop, Break };

struct State {
    float kick, snare, hat, bass; // envelopes 0..1
    float beat;                   // beats since start
    float bar;
    float section;
    float energy;                 // 0..1
};

inline Section sectionAt(double t) {
    int index = static_cast<int>(t / (BAR * SECTION_BARS));
    return static_cast<Section>(index % 4);
}

namespace detail {

inline float noise(std::uint32_t n) {
    n = n * 747796405u + 2891336453u;
    n = ((n >> ((n >> 28u) + 4u)) ^ n) * 277803737u;
    n = (n >> 22u) ^ n;
    return static_cast<float>(n >> 8) / 8388608.0f - 1.0f;
}

inline double midiHz(int midi) { return 440.0 * std::pow(2.0, (midi - 69) / 12.0); }

inline float sine(double phase) { return static_cast<float>(std::sin(2.0 * std::numbers::pi * phase)); }

// Am - F - C - G, one chord per bar.
inline constexpr std::array<std::array<int, 3>, 4> CHORDS{{{57, 60, 64}, {53, 57, 60}, {55, 60, 64}, {55, 59, 62}}};
inline constexpr std::array<int, 4> ROOTS{33, 29, 36, 31};

struct Drums {
    bool kick, snare, hat;
    double sinceKick, sinceSnare, sinceHat;
};

inline Drums drumsAt(double t) {
    const Section s = sectionAt(t);
    Drums d{};
    d.kick = s == Section::Build || s == Section::Drop;
    d.snare = s == Section::Build || s == Section::Drop;
    d.hat = true;
    d.sinceKick = std::fmod(t, BEAT);
    d.sinceSnare = std::fmod(t + BEAT, BEAT * 2.0);
    // Off-beat hats; sixteenths during the drop.
    const double step = s == Section::Drop ? BEAT / 4.0 : BEAT;
    d.sinceHat = s == Section::Drop ? std::fmod(t, step) : std::fmod(t + BEAT / 2.0, step);
    return d;
}

} // namespace detail

inline State stateAt(double t) {
    using namespace detail;
    const Drums d = drumsAt(t);
    const Section s = sectionAt(t);
    State state{};
    state.kick = d.kick ? static_cast<float>(std::exp(-d.sinceKick * 9.0)) : 0.0f;
    state.snare = d.snare ? static_cast<float>(std::exp(-d.sinceSnare * 7.0)) : 0.0f;
    state.hat = d.hat ? static_cast<float>(std::exp(-d.sinceHat * 30.0)) : 0.0f;
    state.bass = s == Section::Intro ? 0.0f
                                     : static_cast<float>(std::exp(-std::fmod(t, BEAT / 2.0) * 6.0));
    state.beat = static_cast<float>(t / BEAT);
    state.bar = static_cast<float>(t / BAR);
    state.section = static_cast<float>(static_cast<int>(s));
    const float into = static_cast<float>(std::fmod(t, BAR * SECTION_BARS) / (BAR * SECTION_BARS));
    state.energy = s == Section::Intro  ? 0.15f + 0.1f * into
                   : s == Section::Build ? 0.3f + 0.5f * into
                   : s == Section::Drop  ? 1.0f
                                         : 0.45f - 0.25f * into;
    return state;
}

// One stereo frame at time t (seconds). Stateless: notes are defined by the time since their onset.
inline std::array<float, 2> sampleAt(double t) {
    using namespace detail;
    const Drums d = drumsAt(t);
    const Section s = sectionAt(t);
    const int bar = static_cast<int>(t / BAR) % 4;
    const auto frame = static_cast<std::uint32_t>(t * 48000.0);
    float mono = 0.0f, left = 0.0f, right = 0.0f;

    if (d.kick) {
        const double k = d.sinceKick;
        const double phase = 48.0 * k + (120.0 / 28.0) * (1.0 - std::exp(-28.0 * k));
        mono += 0.85f * sine(phase) * static_cast<float>(std::exp(-k * 8.0) * std::min(1.0, k * 600.0));
    }
    if (d.snare) {
        const double n = d.sinceSnare;
        mono += static_cast<float>(std::exp(-n * 16.0)) * (0.28f * noise(frame) + 0.2f * sine(185.0 * n));
    }
    if (d.hat) {
        const float hiss = noise(frame * 3u + 1u) - noise(frame * 3u - 2u); // crude high-pass
        mono += hiss * 0.07f * static_cast<float>(std::exp(-d.sinceHat * 55.0));
    }
    // The pumping of side-chain compression, computed instead of measured.
    const float duck = d.kick ? static_cast<float>(1.0 - 0.65 * std::exp(-d.sinceKick * 9.0)) : 1.0f;

    if (s != Section::Intro) {
        const double step = std::fmod(t, BEAT / 2.0);
        const int octave = (static_cast<int>(t / (BEAT / 2.0)) % 2) * 12;
        const double hz = midiHz(ROOTS[static_cast<std::size_t>(bar)] + (s == Section::Drop ? octave : 0));
        const float env = static_cast<float>(std::min(1.0, step * 300.0) * std::exp(-step * 7.0));
        float tone = 0.0f;
        const double brightness = 0.25 + 0.75 * std::exp(-step * 12.0);
        for (int h = 1; h <= 8; ++h)
            tone += sine(hz * h * step) * static_cast<float>(std::pow(brightness, h - 1) / h);
        mono += 0.32f * duck * env * tone;
    }

    // Pad: three detuned voices per note, spread across the stereo field.
    const double inBar = std::fmod(t, BAR);
    const float swell = static_cast<float>(std::min(1.0, inBar * 2.0) * std::min(1.0, (BAR - inBar) * 4.0));
    for (const int note : CHORDS[static_cast<std::size_t>(bar)]) {
        const double hz = midiHz(note);
        for (int h = 1; h <= 3; ++h) {
            const float gain = 0.028f / static_cast<float>(h) * swell * duck;
            left += gain * (sine(hz * h * 0.997 * t) + sine(hz * h * t));
            right += gain * (sine(hz * h * 1.003 * t) + sine(hz * h * t + 0.25));
        }
    }

    // Arpeggio in sixteenths, ping-ponging; it opens up during the build.
    if (s == Section::Drop || s == Section::Build || s == Section::Break) {
        const double length = BEAT / 4.0;
        const int index = static_cast<int>(t / length);
        const double n = std::fmod(t, length);
        const int note = CHORDS[static_cast<std::size_t>(bar)][static_cast<std::size_t>(index % 3)] + 12 * (1 + (index / 3) % 2);
        const float level = s == Section::Drop ? 0.09f
                            : s == Section::Break ? 0.05f
                                                  : 0.09f * static_cast<float>(std::fmod(t, BAR * SECTION_BARS) / (BAR * SECTION_BARS));
        const float v = level * static_cast<float>(std::min(1.0, n * 500.0) * std::exp(-n * 22.0)) *
                        (sine(midiHz(note) * n) + 0.3f * sine(midiHz(note) * 2.0 * n));
        (index % 2 ? left : right) += v;
        (index % 2 ? right : left) += v * 0.35f;
    }

    return {std::tanh(mono + left), std::tanh(mono + right)};
}

} // namespace music
