#pragma once
#include <memory>

// Plays music::sampleAt through miniaudio and is the master clock of the show.
class Audio {
public:
    Audio();
    ~Audio();
    bool start(double fromSeconds);  // false if there is no output device
    void setPaused(bool paused);
    [[nodiscard]] double time() const; // position being heard, in seconds

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

bool writeWav(const char* path, double seconds); // offline render, no device needed
