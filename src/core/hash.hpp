// Deterministic hashing: SHA-256 for identifiers and the PCG hash shared with the GPU shader.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace seedlab::core {

// Lower-case hexadecimal SHA-256 of the given bytes.
[[nodiscard]] std::string sha256Hex(std::string_view bytes);

// PCG hash, bit-identical to pcg() in shaders/common.slang.
[[nodiscard]] std::uint32_t pcgHash(std::uint32_t v);

// Uniform float in [0, 1) from a 32-bit value, identical to hash1() in shaders/common.slang.
[[nodiscard]] float hash1(std::uint32_t n);

// Lattice hash for value noise, identical to hash2() in shaders/common.slang.
[[nodiscard]] float hash2(std::int32_t x, std::int32_t z, std::uint32_t seed);

} // namespace seedlab::core
