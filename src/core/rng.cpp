#include "core/rng.hpp"

namespace seedlab::core {

Rng::Rng(std::uint64_t seed, std::uint64_t stream) {
    inc_ = (stream << 1u) | 1u;
    static_cast<void>(nextU32()); // advance only
    state_ += seed;
    static_cast<void>(nextU32()); // advance only
}

std::uint32_t Rng::nextU32() {
    const std::uint64_t old = state_;
    state_ = old * 6364136223846793005ULL + inc_;
    const auto xorshifted = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
    const std::uint32_t rot = static_cast<std::uint32_t>(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
}

std::uint64_t Rng::nextU64() {
    const std::uint64_t lo = nextU32();
    const std::uint64_t hi = nextU32();
    return lo | (hi << 32u);
}

float Rng::nextFloat() { return static_cast<float>(nextU32() >> 8) / 16777216.0f; }

std::uint32_t Rng::range(std::uint32_t lo, std::uint32_t hi) {
    if (hi <= lo)
        return lo;
    return lo + nextU32() % (hi - lo + 1u);
}

} // namespace seedlab::core
