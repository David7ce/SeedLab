#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include "audio.hpp"
#include "music.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <vector>

namespace {
constexpr int RATE = 48000;
using Clock = std::chrono::steady_clock;
} // namespace

struct Audio::Impl {
    ma_device device{};
    bool open = false;
    std::atomic<bool> paused{false};
    std::uint64_t cursor = 0; // next frame to synthesise (audio thread only after start)

    // Snapshot for the render thread: where the song was, and when that was measured.
    mutable std::mutex lock;
    double heard = 0.0;
    Clock::time_point at = Clock::now();
    double latency = 0.0;

    static void callback(ma_device* device, void* output, const void*, ma_uint32 frames) {
        auto& self = *static_cast<Impl*>(device->pUserData);
        auto* out = static_cast<float*>(output);
        if (self.paused.load())
            return; // miniaudio pre-fills silence
        for (ma_uint32 i = 0; i < frames; ++i) {
            const auto s = music::sampleAt(static_cast<double>(self.cursor + i) / RATE);
            out[2 * i] = s[0] * 0.8f;
            out[2 * i + 1] = s[1] * 0.8f;
        }
        {
            std::scoped_lock guard(self.lock);
            self.heard = static_cast<double>(self.cursor) / RATE - self.latency;
            self.at = Clock::now();
        }
        self.cursor += frames;
    }
};

Audio::Audio() : impl(std::make_unique<Impl>()) {}

Audio::~Audio() {
    if (impl->open)
        ma_device_uninit(&impl->device);
}

bool Audio::start(double fromSeconds) {
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = 2;
    config.sampleRate = RATE;
    config.periodSizeInMilliseconds = 10;
    config.dataCallback = Impl::callback;
    config.pUserData = impl.get();
    if (ma_device_init(nullptr, &config, &impl->device) != MA_SUCCESS)
        return false;
    impl->open = true;
    impl->latency = static_cast<double>(impl->device.playback.internalPeriodSizeInFrames) *
                    impl->device.playback.internalPeriods / impl->device.playback.internalSampleRate;
    impl->cursor = static_cast<std::uint64_t>(fromSeconds * RATE);
    impl->heard = fromSeconds - impl->latency;
    impl->at = Clock::now();
    return ma_device_start(&impl->device) == MA_SUCCESS;
}

void Audio::setPaused(bool paused) {
    std::scoped_lock guard(impl->lock);
    impl->paused = paused;
    impl->at = Clock::now();
}

double Audio::time() const {
    std::scoped_lock guard(impl->lock);
    double t = impl->heard;
    if (!impl->paused.load())
        t += std::min(0.05, std::chrono::duration<double>(Clock::now() - impl->at).count());
    return std::max(0.0, t);
}

bool writeWav(const char* path, double seconds) {
    const auto frames = static_cast<std::uint32_t>(seconds * RATE);
    std::vector<std::int16_t> pcm(static_cast<std::size_t>(frames) * 2);
    for (std::uint32_t i = 0; i < frames; ++i) {
        const auto s = music::sampleAt(static_cast<double>(i) / RATE);
        pcm[2 * i] = static_cast<std::int16_t>(s[0] * 0.8f * 32767.0f);
        pcm[2 * i + 1] = static_cast<std::int16_t>(s[1] * 0.8f * 32767.0f);
    }
    std::FILE* f = std::fopen(path, "wb");
    if (!f)
        return false;
    const std::uint32_t bytes = frames * 4;
    auto u32 = [f](std::uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [f](std::uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fputs("RIFF", f);
    u32(36 + bytes);
    std::fputs("WAVEfmt ", f);
    u32(16); u16(1); u16(2); u32(RATE); u32(RATE * 4); u16(4); u16(16);
    std::fputs("data", f);
    u32(bytes);
    std::fwrite(pcm.data(), 2, pcm.size(), f);
    return std::fclose(f) == 0;
}
