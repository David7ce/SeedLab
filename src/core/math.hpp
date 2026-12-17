// Small vector helpers shared by the CPU reference, seed loading and the GPU uniform builder.
#pragma once

#include <cmath>
#include <cstdint>

namespace seedlab::core {

inline constexpr float PI = 3.14159265358979323846f;

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

[[nodiscard]] inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
[[nodiscard]] inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
[[nodiscard]] inline Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
[[nodiscard]] inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
[[nodiscard]] inline Vec3 operator*(float s, Vec3 a) { return a * s; }
[[nodiscard]] inline Vec3 operator*(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
[[nodiscard]] inline Vec3 operator/(Vec3 a, float s) { return {a.x / s, a.y / s, a.z / s}; }

[[nodiscard]] inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

[[nodiscard]] inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

[[nodiscard]] inline float length(Vec3 v) { return std::sqrt(dot(v, v)); }

[[nodiscard]] inline Vec3 normalize(Vec3 v) {
    const float len = length(v);
    return len > 1e-20f ? v / len : Vec3{0.0f, 1.0f, 0.0f};
}

[[nodiscard]] inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

[[nodiscard]] inline float clampValue(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

[[nodiscard]] inline float mix(float a, float b, float t) { return a + (b - a) * t; }

[[nodiscard]] inline Vec3 mix(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }

[[nodiscard]] inline float smoothstep(float edge0, float edge1, float x) {
    const float t = clamp01((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

[[nodiscard]] inline float radians(float degrees) { return degrees * (PI / 180.0f); }

} // namespace seedlab::core
