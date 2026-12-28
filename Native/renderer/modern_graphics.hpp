#pragma once

// Modern graphics options for the Primal Prey native recomp (HLA graphics pass).
// Defaults reproduce the original look exactly: MSAA off, anisotropic off,
// Original draw distance, shadows off, reflections off.
//
//   Anti-Aliasing (MSAA):      0 = Off, 2, 4, 8
//   Anisotropic Filtering:     0 = Off (original bilinear/point), 4, 8, 16
//   Extended Draw Distance:    0 = Original, 1 = Extended, 2 = Far, 3 = Max
//   Dynamic Shadows:           0 = Off, 1 = Classic (original Generic_Shadow blobs), 2 = Dynamic (shadow map)
//   Reflections (Water & Gun): 0 = Off, 1 = On

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace pp {
namespace modern {

inline int sanitizeMsaa(int v) noexcept {
    if (v >= 8) return 8;
    if (v >= 4) return 4;
    if (v >= 2) return 2;
    return 0;
}

inline int sanitizeAniso(int v) noexcept {
    if (v >= 16) return 16;
    if (v >= 8) return 8;
    if (v >= 4) return 4;
    return 0;
}

inline int sanitizeDrawDistance(int v) noexcept {
    return (v < 0) ? 0 : ((v > 3) ? 3 : v);
}

inline int sanitizeShadows(int v) noexcept {
    return (v < 0) ? 0 : ((v > 2) ? 2 : v);
}

inline int cycleMsaa(int v, int dir) noexcept {
    static constexpr int kVals[4] = {0, 2, 4, 8};
    int idx = 0;
    const int s = sanitizeMsaa(v);
    for (int i = 0; i < 4; ++i) if (kVals[i] == s) idx = i;
    idx = (idx + (dir >= 0 ? 1 : 3)) % 4;
    return kVals[idx];
}

inline int cycleAniso(int v, int dir) noexcept {
    static constexpr int kVals[4] = {0, 4, 8, 16};
    int idx = 0;
    const int s = sanitizeAniso(v);
    for (int i = 0; i < 4; ++i) if (kVals[i] == s) idx = i;
    idx = (idx + (dir >= 0 ? 1 : 3)) % 4;
    return kVals[idx];
}

inline int cycleDrawDistance(int v, int dir) noexcept {
    return (sanitizeDrawDistance(v) + (dir >= 0 ? 1 : 3)) % 4;
}

inline int cycleShadows(int v, int dir) noexcept {
    return (sanitizeShadows(v) + (dir >= 0 ? 1 : 2)) % 3;
}

inline const char* msaaLabel(int v) noexcept {
    switch (sanitizeMsaa(v)) {
        case 2: return "2x";
        case 4: return "4x";
        case 8: return "8x";
        default: return "Off";
    }
}

inline const char* anisoLabel(int v) noexcept {
    switch (sanitizeAniso(v)) {
        case 4: return "4x";
        case 8: return "8x";
        case 16: return "16x";
        default: return "Off";
    }
}

inline const char* drawDistanceLabel(int v) noexcept {
    switch (sanitizeDrawDistance(v)) {
        case 1: return "Extended";
        case 2: return "Far";
        case 3: return "Max";
        default: return "Original";
    }
}

inline const char* shadowsLabel(int v) noexcept {
    switch (sanitizeShadows(v)) {
        case 1: return "Classic";
        case 2: return "Dynamic";
        default: return "Off";
    }
}

// Draw-distance scale applied to fog start/end and far clip together, so the
// original atmospheric fog keeps its proportions at longer sightlines.
inline float drawDistanceScale(int mode) noexcept {
    switch (sanitizeDrawDistance(mode)) {
        case 1: return 1.5f;
        case 2: return 2.25f;
        case 3: return 3.25f;
        default: return 1.0f;
    }
}

// Highest supported sample count <= requested (falls back toward Off).
// supportedMask bit N set => N samples supported (bit 1 always set).
inline int chooseMsaaSamples(int requested, std::uint32_t supportedMask) noexcept {
    int s = sanitizeMsaa(requested);
    while (s >= 2) {
        if ((supportedMask & (1u << s)) != 0u) return s;
        s /= 2;
    }
    return 1;
}

struct ModernGraphicsConfig {
    int msaa = 0;
    int aniso = 0;
    int drawDistance = 0;
    int shadows = 0;
    bool reflections = false;
    // Per-draw surface hints (set by the live loop around specific draws).
    int surfaceKind = 0;      // 0 = normal, 1 = water, 2 = first-person weapon
    bool shadowReceiver = false;
    // Frame data.
    std::array<float, 3> cameraPos{0.f, 0.f, 0.f};
    std::array<float, 3> skyColor{0.45f, 0.62f, 0.82f};
    std::array<float, 3> horizonColor{0.64f, 0.76f, 0.88f};
    std::array<float, 3> sunDirection{0.35f, 0.85f, 0.30f}; // toward the sun
    float timeSeconds = 0.f;
    bool shadowMapValid = false;
    std::array<float, 16> lightViewProj{};
    float shadowTexel = 1.0f / 2048.0f;
    float shadowStrength = 0.55f;
    std::array<float, 3> sceneLightTint{1.0f, 1.0f, 1.0f};

    bool operator==(const ModernGraphicsConfig& o) const noexcept {
        return msaa == o.msaa && aniso == o.aniso && drawDistance == o.drawDistance &&
               shadows == o.shadows && reflections == o.reflections;
    }
};

inline ModernGraphicsConfig& liveModernGraphicsRef() noexcept {
    static ModernGraphicsConfig cfg{};
    return cfg;
}
inline const ModernGraphicsConfig& liveModernGraphics() noexcept { return liveModernGraphicsRef(); }

inline void setLiveModernGraphicsOptions(int msaa, int aniso, int drawDistance, int shadows, bool reflections) noexcept {
    auto& c = liveModernGraphicsRef();
    c.msaa = sanitizeMsaa(msaa);
    c.aniso = sanitizeAniso(aniso);
    c.drawDistance = sanitizeDrawDistance(drawDistance);
    c.shadows = sanitizeShadows(shadows);
    c.reflections = reflections;
}

// GPU constant buffer mirrored in HLSL cbuffer ModernGraphicsConstants : register(b5).
struct alignas(16) ModernGraphicsConstants {
    std::array<float, 16> lightViewProj{};
    std::array<float, 4> params0{};  // x shadow mode (0/1), y shadow strength, z reflections, w time
    std::array<float, 4> cameraPos{};
    std::array<float, 4> skyColor{};
    std::array<float, 4> horizonColor{}; // w = shadow texel size
    std::array<float, 4> sunDir{};       // xyz toward sun, w surface kind
    std::array<float, 4> misc{};         // x receiver flag
};
static_assert(sizeof(ModernGraphicsConstants) == 160u, "ModernGraphicsConstants must be 160 bytes");

// Surface kinds
inline constexpr int kSurfaceNormal = 0;
inline constexpr int kSurfaceWater = 1;
inline constexpr int kSurfaceWeapon = 2;
inline constexpr int kSurfaceQuicksand = 3;
inline constexpr int kSurfaceQuicksandSecondary = 4;
inline constexpr int kSurfaceQuicksand = 3;
inline constexpr int kSurfaceQuicksandSecondary = 4;

} // namespace modern
} // namespace pp
