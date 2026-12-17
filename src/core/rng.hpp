// PCG32: small, deterministic, platform-independent random number generator.
#pragma once

#include <cstdint>

namespace seedlab::core {

class Rng {
public:
    explicit Rng(std::uint64_t seed = 0x853c49e6748fea9bULL, std::uint64_t stream = 0xda3e39cb94b95bdbULL);

    [[nodiscard]] std::uint32_t nextU32();
    [[nodiscard]] std::uint64_t nextU64();
    // Uniform float in [0, 1).
    [[nodiscard]] float nextFloat();
    // Uniform integer in [lo, hi], inclusive.
    [[nodiscard]] std::uint32_t range(std::uint32_t lo, std::uint32_t hi);

private:
    std::uint64_t state_ = 0;
    std::uint64_t inc_ = 1;
};

} // namespace seedlab::core
