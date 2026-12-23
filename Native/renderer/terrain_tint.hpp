#pragma once

#include <array>
#include <cmath>
#include <cstdint>

namespace pp {
namespace detail {

inline float clampTerrainTintUnit(float v) noexcept {
    if (!(v > 0.f)) return 0.f;
    if (v > 1.f) return 1.f;
    return v;
}

inline std::uint8_t terrainTintFloatToByte(float v) noexcept {
    const float clamped = clampTerrainTintUnit(v);
    const long iv = std::lround(clamped * 255.f);
    if (iv < 0L) return 0u;
    if (iv > 255L) return 255u;
    return static_cast<std::uint8_t>(iv);
}

} // namespace detail

// Multiplies normalized terrain lighting RGB (r, g, b) by authored RGBA8 corner color,
// clamping and rounding RGB channels like zone_capture's floatToByte while preserving
// authored alpha unchanged (channel order matches SceneVertex/R8G8B8A8_UNORM: R, G, B, A).
inline std::array<std::uint8_t, 4> applyTerrainTint(
    float r,
    float g,
    float b,
    const std::array<std::uint8_t, 4>& authored) noexcept {
    const float tintR = static_cast<float>(authored[0]) / 255.f;
    const float tintG = static_cast<float>(authored[1]) / 255.f;
    const float tintB = static_cast<float>(authored[2]) / 255.f;
    return {
        detail::terrainTintFloatToByte(r * tintR),
        detail::terrainTintFloatToByte(g * tintG),
        detail::terrainTintFloatToByte(b * tintB),
        authored[3],
    };
}

} // namespace pp
