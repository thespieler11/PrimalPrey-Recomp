#pragma once

#include "core/geometry.hpp"
#include "core/scene.hpp"
#include "core/zone_walk.hpp"
#include <filesystem>
#include "renderer/placed_models.hpp"
#include "renderer/actor_playback.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace pp {

namespace detail {
namespace tsu_holo {

constexpr float kPi = 3.14159265358979323846f;

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

inline Vec3 operator+(Vec3 a, Vec3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }

inline float dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline Vec3 cross(Vec3 a, Vec3 b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline Vec3 normalize(Vec3 v) noexcept {
    const float len = std::sqrt(dot(v, v));
    return (len > 1e-6f) ? Vec3{v.x / len, v.y / len, v.z / len} : Vec3{0.0f, 1.0f, 0.0f};
}

inline Matrix mulMatrix(const Matrix& a, const Matrix& b) noexcept {
    Matrix out{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] +
                        a[r][2] * b[2][c] + a[r][3] * b[3][c];
        }
    }
    return out;
}

inline Matrix makeRotationY(float yawRad) noexcept {
    const float c = std::cos(yawRad);
    const float s = std::sin(yawRad);
    Matrix m = identityMatrix();
    m[0][0] = c;  m[0][2] = -s;
    m[2][0] = s;  m[2][2] = c;
    return m;
}

inline Matrix makeLookAtLH(Vec3 eye, Vec3 target, Vec3 up) noexcept {
    const Vec3 zaxis = normalize(target - eye);
    const Vec3 xaxis = normalize(cross(up, zaxis));
    const Vec3 yaxis = cross(zaxis, xaxis);
    Matrix m = identityMatrix();
    m[0][0] = xaxis.x; m[0][1] = yaxis.x; m[0][2] = zaxis.x; m[0][3] = 0.0f;
    m[1][0] = xaxis.y; m[1][1] = yaxis.y; m[1][2] = zaxis.y; m[1][3] = 0.0f;
    m[2][0] = xaxis.z; m[2][1] = yaxis.z; m[2][2] = zaxis.z; m[2][3] = 0.0f;
    m[3][0] = -dot(xaxis, eye);
    m[3][1] = -dot(yaxis, eye);
    m[3][2] = -dot(zaxis, eye);
    m[3][3] = 1.0f;
    return m;
}

inline Matrix makePerspectiveLH(float fovYRad, float aspect, float zn, float zf) noexcept {
    const float yScale = 1.0f / std::tan(fovYRad * 0.5f);
    const float xScale = yScale / std::max(0.25f, aspect);
    Matrix m{};
    m[0][0] = xScale;
    m[1][1] = yScale;
    m[2][2] = zf / (zf - zn);
    m[2][3] = 1.0f;
    m[3][2] = (-zn * zf) / (zf - zn);
    return m;
}

inline std::uint32_t packRgba(float r, float g, float b, float a) noexcept {
    const auto toByte = [](float v) -> std::uint32_t {
        return static_cast<std::uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
    };
    return (toByte(a) << 24u) | (toByte(b) << 16u) | (toByte(g) << 8u) | toByte(r);
}

inline void pushQuad(DrawBatch& batch,
                     Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3,
                     std::uint32_t c0, std::uint32_t c1, std::uint32_t c2, std::uint32_t c3,
                     float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f) {
    const std::uint32_t base = static_cast<std::uint32_t>(batch.vertices.size());
    auto makeV = [](Vec3 p, float u, float v, std::uint32_t col) {
        SceneVertex sv{};
        sv.position = Point{p.x, p.y, p.z};
        sv.u = u;
        sv.v = v;
        sv.color = {static_cast<std::uint8_t>(col & 0xFFu), static_cast<std::uint8_t>((col >> 8u) & 0xFFu), static_cast<std::uint8_t>((col >> 16u) & 0xFFu)}; sv.alpha = static_cast<std::uint8_t>((col >> 24u) & 0xFFu);
        return sv;
    };
    batch.vertices.push_back(makeV(p0, u0, v0, c0));
    batch.vertices.push_back(makeV(p1, u1, v0, c1));
    batch.vertices.push_back(makeV(p2, u1, v1, c2));
    batch.vertices.push_back(makeV(p3, u0, v1, c3));
    batch.indices.push_back(base + 0u);
    batch.indices.push_back(base + 1u);
    batch.indices.push_back(base + 2u);
    batch.indices.push_back(base + 0u);
    batch.indices.push_back(base + 2u);
    batch.indices.push_back(base + 3u);
}

inline void pushLineRibbon(DrawBatch& batch, Vec3 a, Vec3 b, float halfWidth, std::uint32_t color) {
    const Vec3 d = b - a;
    const float len = std::sqrt(dot(d, d));
    if (len < 1e-5f) return;
    Vec3 up{0.0f, 1.0f, 0.0f};
    if (std::fabs(dot(d * (1.0f / len), up)) > 0.92f) {
        up = Vec3{1.0f, 0.0f, 0.0f};
    }
    const Vec3 side = normalize(cross(d, up)) * halfWidth;
    pushQuad(batch, a - side, a + side, b + side, b - side, color, color, color, color);
}

inline void pushSphere(DrawBatch& batch, Vec3 center, float radius,
                       float cr, float cg, float cb, float ca) {
    constexpr int kRings = 6;
    constexpr int kSegs = 10;
    const Vec3 lightDir = normalize(Vec3{-0.45f, 0.80f, -0.38f});
    const std::uint32_t base = static_cast<std::uint32_t>(batch.vertices.size());

    for (int r = 0; r <= kRings; ++r) {
        const float phi = kPi * static_cast<float>(r) / static_cast<float>(kRings);
        const float sp = std::sin(phi);
        const float cp = std::cos(phi);
        for (int s = 0; s <= kSegs; ++s) {
            const float theta = 2.0f * kPi * static_cast<float>(s) / static_cast<float>(kSegs);
            const Vec3 n{sp * std::cos(theta), cp, sp * std::sin(theta)};
            const float ndl = std::max(0.0f, dot(n, lightDir));
            const float spec = std::pow(ndl, 6.0f) * 0.45f;
            const float shade = 0.58f + 0.42f * ndl;
            const std::uint32_t col = packRgba(
                std::min(1.0f, cr * shade + spec),
                std::min(1.0f, cg * shade + spec),
                std::min(1.0f, cb * shade + spec),
                ca);
            SceneVertex sv{};
            sv.position = Point{center.x + n.x * radius, center.y + n.y * radius, center.z + n.z * radius};
            sv.u = 0.5f;
            sv.v = 0.5f;
            sv.color = {static_cast<std::uint8_t>(col & 0xFFu), static_cast<std::uint8_t>((col >> 8u) & 0xFFu), static_cast<std::uint8_t>((col >> 16u) & 0xFFu)}; sv.alpha = static_cast<std::uint8_t>((col >> 24u) & 0xFFu);
            batch.vertices.push_back(sv);
        }
    }
    const std::uint32_t stride = static_cast<std::uint32_t>(kSegs + 1);
    for (int r = 0; r < kRings; ++r) {
        for (int s = 0; s < kSegs; ++s) {
            const std::uint32_t i0 = base + static_cast<std::uint32_t>(r) * stride + static_cast<std::uint32_t>(s);
            const std::uint32_t i1 = i0 + 1u;
            const std::uint32_t i2 = i0 + stride + 1u;
            const std::uint32_t i3 = i0 + stride;
            batch.indices.push_back(i0);
            batch.indices.push_back(i1);
            batch.indices.push_back(i2);
            batch.indices.push_back(i0);
            batch.indices.push_back(i2);
            batch.indices.push_back(i3);
        }
    }
}

} // namespace tsu_holo
} // namespace detail

enum class TsuPinKind : std::uint8_t {
    Player = 0,
    TimePortal = 1,
    PlacedItem = 2,
    TaggedDino = 3,
};

struct TsuHologramPin {
    float worldX = 0.0f;
    float worldZ = 0.0f;
    TsuPinKind kind = TsuPinKind::Player;
};

struct TsuHologramTerrainCache {
    static constexpr std::uint32_t kGridRes = 44u;
    static constexpr std::uint32_t kWireLines = 16u;

    bool built = false;
    float minX = -512.0f;
    float maxX = 512.0f;
    float minZ = -512.0f;
    float maxZ = 512.0f;
    float minY = 0.0f;
    float maxY = 40.0f;
    std::vector<float> normHeights;      // (kGridRes + 1)^2 in [0, 1]
    std::vector<bool> isWaterCell;       // (kGridRes + 1)^2

    void build(const ZoneWalkSampler& sampler,
               const std::vector<BoundaryPoint2D>* playableBoundary = nullptr) {
        built = false;
        normHeights.clear();
        isWaterCell.clear();
        const auto& st = sampler.stats();
        minX = st.minX;
        maxX = st.maxX;
        minZ = st.minZ;
        maxZ = st.maxZ;
        // Prefer the exact playable zone boundary polygon bounds so the TSU hologram matches
        // the playable hunting map 1:1 instead of shrinking the map with out-of-bounds terrain skirts.
        if (playableBoundary != nullptr && playableBoundary->size() >= 3u) {
            float pMinX = (*playableBoundary)[0].x;
            float pMaxX = pMinX;
            float pMinZ = (*playableBoundary)[0].y;
            float pMaxZ = pMinZ;
            for (const BoundaryPoint2D& pt : *playableBoundary) {
                if (std::isfinite(pt.x) && std::isfinite(pt.y)) {
                    pMinX = std::min(pMinX, pt.x);
                    pMaxX = std::max(pMaxX, pt.x);
                    pMinZ = std::min(pMinZ, pt.y);
                    pMaxZ = std::max(pMaxZ, pt.y);
                }
            }
            if (pMaxX > pMinX + 4.0f && pMaxZ > pMinZ + 4.0f) {
                minX = pMinX;
                maxX = pMaxX;
                minZ = pMinZ;
                maxZ = pMaxZ;
            }
        }
        if (!(maxX > minX + 1.0f)) { minX = -200.0f; maxX = 200.0f; }
        if (!(maxZ > minZ + 1.0f)) { minZ = -200.0f; maxZ = 200.0f; }

        const std::uint32_t stride = kGridRes + 1u;
        const std::size_t count = static_cast<std::size_t>(stride) * stride;
        std::vector<float> rawY(count, 0.0f);
        isWaterCell.assign(count, false);

        float loY = 0.0f;
        float hiY = 0.0f;
        bool anyY = false;
        for (std::uint32_t gz = 0u; gz <= kGridRes; ++gz) {
            const float tz = static_cast<float>(gz) / static_cast<float>(kGridRes);
            const float wz = minZ + tz * (maxZ - minZ);
            for (std::uint32_t gx = 0u; gx <= kGridRes; ++gx) {
                const float tx = static_cast<float>(gx) / static_cast<float>(kGridRes);
                const float wx = minX + tx * (maxX - minX);
                const ZoneWalkSample s = sampler.sampleDetailed(wx, wz);
                const std::size_t idx = static_cast<std::size_t>(gz) * stride + gx;
                float y = 0.0f;
                bool water = false;
                if (s.hasWaterFace && (!s.hasTerrain || s.waterDepth > 0.15f)) {
                    y = s.ground.waterY;
                    water = true;
                } else if (s.hasTerrain) {
                    y = s.ground.groundY;
                }
                rawY[idx] = y;
                isWaterCell[idx] = water;
                if (s.hasTerrain || s.hasWaterFace) {
                    if (!anyY) { loY = hiY = y; anyY = true; }
                    else { loY = std::min(loY, y); hiY = std::max(hiY, y); }
                }
            }
        }
        minY = loY;
        maxY = (hiY > loY + 0.5f) ? hiY : (loY + 1.0f);
        normHeights.resize(count, 0.0f);
        const float invSpan = 1.0f / (maxY - minY);
        for (std::size_t i = 0u; i < count; ++i) {
            normHeights[i] = std::clamp((rawY[i] - minY) * invSpan, 0.0f, 1.0f);
        }
        built = true;
    }

    Point worldToHoloLocal(float wx, float wz, float heightScale = 0.17f) const noexcept {
        const float tx = std::clamp((wx - minX) / std::max(1.0f, maxX - minX), 0.0f, 1.0f);
        const float tz = std::clamp((wz - minZ) / std::max(1.0f, maxZ - minZ), 0.0f, 1.0f);
        float h = 0.0f;
        if (built && !normHeights.empty()) {
            const std::uint32_t stride = kGridRes + 1u;
            const std::uint32_t gx = std::min(kGridRes, static_cast<std::uint32_t>(tx * static_cast<float>(kGridRes) + 0.5f));
            const std::uint32_t gz = std::min(kGridRes, static_cast<std::uint32_t>(tz * static_cast<float>(kGridRes) + 0.5f));
            h = normHeights[static_cast<std::size_t>(gz) * stride + gx];
        }
        return Point{tx - 0.5f, h * heightScale, tz - 0.5f};
    }
};

// Authentic TSU Map load-up & stow animation state machine (OBS map_open1/2 strips):
// Open:  weapon lowers (0.18s) -> TSU device rises from bottom-center (0.38s)
//        -> brief settle (0.08s) -> white projection beam & 3D hologram snap on.
// Close: beam & hologram shut off immediately -> TSU device lowers (0.30s) -> weapon raises.
struct TsuMapAnimState {
    static constexpr float kWeaponStowDurationSec = 0.28f;
    static constexpr float kDeviceRiseDurationSec = 0.32f;
    static constexpr float kDeviceLowerDurationSec = 0.28f;
    static constexpr float kSettleDurationSec = 0.06f;
    static constexpr float kBeamFadeInDurationSec = 0.24f;
    static constexpr float kBeamFadeOutDurationSec = 0.14f;

    float weaponStow01 = 0.0f;
    float deviceRise01 = 0.0f;
    float settleElapsedSec = 0.0f;
    float hologramScale01 = 0.0f;
    bool beamActive = false;

    void reset() noexcept {
        weaponStow01 = 0.0f;
        deviceRise01 = 0.0f;
        settleElapsedSec = 0.0f;
        hologramScale01 = 0.0f;
        beamActive = false;
    }

    void snapTo(bool open) noexcept {
        if (open) {
            weaponStow01 = 1.0f;
            deviceRise01 = 1.0f;
            settleElapsedSec = kSettleDurationSec;
            hologramScale01 = 1.0f;
            beamActive = true;
        } else {
            reset();
        }
    }

    void step(float dtSec, bool targetOpen) noexcept {
        const float dt = (std::isfinite(dtSec) && dtSec > 0.0f) ? dtSec : 0.0f;
        if (targetOpen) {
            weaponStow01 = std::min(1.0f, weaponStow01 + dt / kWeaponStowDurationSec);
            if (weaponStow01 >= 0.65f) {
                deviceRise01 = std::min(1.0f, deviceRise01 + dt / kDeviceRiseDurationSec);
            }
            if (deviceRise01 >= 1.0f) {
                settleElapsedSec = std::min(kSettleDurationSec, settleElapsedSec + dt);
                if (settleElapsedSec >= kSettleDurationSec) {
                    beamActive = true;
                    hologramScale01 = std::min(1.0f, hologramScale01 + dt / kBeamFadeInDurationSec);
                }
            }
        } else {
            settleElapsedSec = 0.0f;
            if (hologramScale01 > 0.0f) {
                hologramScale01 = std::max(0.0f, hologramScale01 - dt / kBeamFadeOutDurationSec);
                beamActive = (hologramScale01 > 0.01f);
            } else {
                beamActive = false;
                deviceRise01 = std::max(0.0f, deviceRise01 - dt / kDeviceLowerDurationSec);
                if (deviceRise01 <= 0.35f) {
                    weaponStow01 = std::max(0.0f, weaponStow01 - dt / kWeaponStowDurationSec);
                }
            }
        }
    }
};

// Opt-in live tuning parameters for the handheld TSU emitter device, projection beam,
// and 3D hologram camera (saved/loaded at <Home>/tsu_tuning.txt via F9 editor).
struct TsuTuningConfig {
    // Handheld TSU device transform (baked from user's F9 tsu_tuning.txt for v1.0.10).
    float devPosX = 0.00f;
    float devPosY = -0.45f;
    float devPosZ = -0.32f;
    float devPitchDeg = -66.0f;
    float devYawDeg = 180.0f;
    float devRollDeg = 0.0f;
    float devScale = 0.64f;

    // Hologram camera framing (baked from user's F9 tsu_tuning.txt for v1.0.10).
    float camEyeX = 0.00f;
    float camEyeY = 1.64f;
    float camEyeZ = -1.66f;
    float camTargetX = 0.00f;
    float camTargetY = -0.02f;
    float camTargetZ = 0.00f;
    float camFovDeg = 45.0f;
    float holoScale = 1.00f;
    float holoLift = 0.055f;

    // Emitter-lens & projection cone alignment (baked from user's F9 tsu_tuning.txt).
    float emitterX = 0.00f;
    float emitterY = -0.55f;
    float emitterZ = -0.33f;
    float beamRimY = -0.05f;
    float beamRimZ = -0.02f;
    float beamRimRadius = 0.76f;
};

inline constexpr int kTsuTuningParamCount = 22;

struct TsuTuningParamMeta {
    const char* key;
    const char* label;
    float step;
    float TsuTuningConfig::* member;
};

inline constexpr std::array<TsuTuningParamMeta, kTsuTuningParamCount> kTsuTuningParams{{
    {"dev_pos_x",       "Dev Pos X",       0.02f, &TsuTuningConfig::devPosX},
    {"dev_pos_y",       "Dev Pos Y",       0.02f, &TsuTuningConfig::devPosY},
    {"dev_pos_z",       "Dev Pos Z",       0.02f, &TsuTuningConfig::devPosZ},
    {"dev_pitch_deg",   "Dev Pitch (deg)", 2.0f,  &TsuTuningConfig::devPitchDeg},
    {"dev_yaw_deg",     "Dev Yaw (deg)",   2.0f,  &TsuTuningConfig::devYawDeg},
    {"dev_roll_deg",    "Dev Roll (deg)",  2.0f,  &TsuTuningConfig::devRollDeg},
    {"dev_scale",       "Dev Scale",       0.02f, &TsuTuningConfig::devScale},
    {"cam_eye_x",       "Cam Eye X",       0.04f, &TsuTuningConfig::camEyeX},
    {"cam_eye_y",       "Cam Eye Y",       0.04f, &TsuTuningConfig::camEyeY},
    {"cam_eye_z",       "Cam Eye Z",       0.04f, &TsuTuningConfig::camEyeZ},
    {"cam_target_x",    "Cam Target X",    0.04f, &TsuTuningConfig::camTargetX},
    {"cam_target_y",    "Cam Target Y",    0.04f, &TsuTuningConfig::camTargetY},
    {"cam_target_z",    "Cam Target Z",    0.04f, &TsuTuningConfig::camTargetZ},
    {"cam_fov_deg",     "Cam FOV (deg)",   1.0f,  &TsuTuningConfig::camFovDeg},
    {"holo_scale",      "Holo Scale",      0.02f, &TsuTuningConfig::holoScale},
    {"holo_lift",       "Holo Lift",       0.02f, &TsuTuningConfig::holoLift},
    {"emitter_x",       "Emitter X",       0.02f, &TsuTuningConfig::emitterX},
    {"emitter_y",       "Emitter Y",       0.02f, &TsuTuningConfig::emitterY},
    {"emitter_z",       "Emitter Z",       0.02f, &TsuTuningConfig::emitterZ},
    {"beam_rim_y",      "Beam Rim Y",      0.02f, &TsuTuningConfig::beamRimY},
    {"beam_rim_z",      "Beam Rim Z",      0.02f, &TsuTuningConfig::beamRimZ},
    {"beam_rim_radius", "Beam Rim Rad",    0.02f, &TsuTuningConfig::beamRimRadius},
}};

inline void adjustTsuTuningParam(TsuTuningConfig& cfg, int paramIndex, float stepMultiplier) noexcept {
    if (paramIndex < 0 || paramIndex >= kTsuTuningParamCount || !std::isfinite(stepMultiplier)) {
        return;
    }
    const auto& meta = kTsuTuningParams[static_cast<std::size_t>(paramIndex)];
    cfg.*(meta.member) += meta.step * stepMultiplier;
    cfg.devScale = std::clamp(cfg.devScale, 0.05f, 3.0f);
    cfg.camFovDeg = std::clamp(cfg.camFovDeg, 15.0f, 110.0f);
    cfg.holoScale = std::clamp(cfg.holoScale, 0.10f, 3.0f);
    cfg.beamRimRadius = std::clamp(cfg.beamRimRadius, 0.05f, 3.0f);
}

inline bool saveTsuTuningConfig(const std::filesystem::path& filePath,
                                const TsuTuningConfig& cfg) {
    std::error_code ec;
    if (filePath.has_parent_path()) {
        std::filesystem::create_directories(filePath.parent_path(), ec);
    }
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    out << "# Primal Prey Recomp - TSU Map Tuning (generated by F9 editor)\n";
    out << std::fixed << std::setprecision(4);
    for (const auto& meta : kTsuTuningParams) {
        out << meta.key << " = " << (cfg.*(meta.member)) << "\n";
    }
    out.flush();
    return out.good();
}

inline bool loadTsuTuningConfig(const std::filesystem::path& filePath,
                                TsuTuningConfig& cfg) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }
    TsuTuningConfig loaded = cfg;
    std::string line;
    bool anyParsed = false;
    while (std::getline(in, line)) {
        const auto commentPos = line.find('#');
        if (commentPos != std::string::npos) {
            line.erase(commentPos);
        }
        const auto eqPos = line.find('=');
        if (eqPos == std::string::npos) {
            continue;
        }
        auto trim = [](std::string s) {
            const auto first = s.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) return std::string{};
            const auto last = s.find_last_not_of(" \t\r\n");
            return s.substr(first, last - first + 1u);
        };
        const std::string key = trim(line.substr(0u, eqPos));
        const std::string valStr = trim(line.substr(eqPos + 1u));
        if (key.empty() || valStr.empty()) {
            continue;
        }
        try {
            const float val = std::stof(valStr);
            if (!std::isfinite(val)) continue;
            for (const auto& meta : kTsuTuningParams) {
                if (key == meta.key) {
                    loaded.*(meta.member) = val;
                    anyParsed = true;
                    break;
                }
            }
        } catch (...) {
            continue;
        }
    }
    if (!anyParsed) {
        return false;
    }
    loaded.devScale = std::clamp(loaded.devScale, 0.05f, 3.0f);
    loaded.camFovDeg = std::clamp(loaded.camFovDeg, 15.0f, 110.0f);
    loaded.holoScale = std::clamp(loaded.holoScale, 0.10f, 3.0f);
    loaded.beamRimRadius = std::clamp(loaded.beamRimRadius, 0.05f, 3.0f);
    cfg = loaded;
    return true;
}

inline std::vector<std::string> buildTsuEditorOverlayLines(const TsuTuningConfig& cfg,
                                                           int selectedParam,
                                                           const std::string& statusMsg,
                                                           int& outHighlightLine) {
    std::vector<std::string> lines;
    lines.reserve(static_cast<std::size_t>(kTsuTuningParamCount) + 4u);
    lines.push_back("TSU MAP EDITOR [F9 Close] [F10 Save] [Bksp Reset]");
    lines.push_back("Up/Dn: Param | Lt/Rt or Wheel: Adjust (Shift=5x Ctrl=0.2x)");
    outHighlightLine = -1;
    for (int i = 0; i < kTsuTuningParamCount; ++i) {
        const auto& meta = kTsuTuningParams[static_cast<std::size_t>(i)];
        std::ostringstream oss;
        oss << (i == selectedParam ? "> " : "  ")
            << std::left << std::setw(16) << meta.label << " = "
            << std::fixed << std::setprecision(3) << (cfg.*(meta.member));
        if (i == selectedParam) {
            outHighlightLine = static_cast<int>(lines.size());
        }
        lines.push_back(oss.str());
    }
    if (!statusMsg.empty()) {
        lines.push_back(statusMsg);
    }
    return lines;
}

struct TsuHologramDrawBatches {
    DrawBatch beamBatch;          // Radiant white-pale-green shimmering projector cone
    DrawBatch compassBatch;       // Semi-transparent dark circular compass ring (N/E/S/W + ticks) wrapping the 3D map
    DrawBatch terrainBatch;       // Shaded 3D heightmap terrain mesh (uses tsu_map.jpg or procedural biome+water)
    DrawBatch gridAndPinsBatch;   // Crisp thin bright-green grid lines + 3D sphere pin stalks (uses pure white texture)
    DrawBatch glowBatch;          // Intentionally empty: Clint 2026-12-23 - hologram edges must end cleanly
                                  // with no glowing border/frame around the terrain mesh.
    static constexpr float kHoloScale = 0.88f;   // Match original Primal Prey TSU hologram footprint & close emitter seating.
    static constexpr float kHoloLift = -0.025f;  // Seat bottom edge of compass ring right above the handheld TSU emitter.
};

inline TsuHologramDrawBatches buildTsuHologramBatches(
    const TsuHologramTerrainCache& terrain,
    float playerYawRad,
    float aspectRatio,
    const std::vector<TsuHologramPin>& pins,
    bool hasMapTexture = false,
    bool hasBeamTexture = false,
    float hologramScale01 = 1.0f,
    bool hasCompassTexture = false,
    float elapsedSeconds = 0.0f,
    const TsuTuningConfig* tuning = nullptr) {
    using namespace detail::tsu_holo;
    TsuHologramDrawBatches out{};
    const float holoAnim = std::clamp(std::isfinite(hologramScale01) ? hologramScale01 : 1.0f, 0.0f, 1.0f);
    if (!terrain.built || holoAnim <= 0.001f) {
        return out;
    }

    const TsuTuningConfig defaultTuning{};
    const TsuTuningConfig& tc = tuning ? *tuning : defaultTuning;
    const Vec3 eye{tc.camEyeX, tc.camEyeY, tc.camEyeZ};
    const Vec3 target{tc.camTargetX, tc.camTargetY, tc.camTargetZ};
    const Matrix view = makeLookAtLH(eye, target, Vec3{0.0f, 1.0f, 0.0f});
    const Matrix proj = makePerspectiveLH(tc.camFovDeg * (kPi / 180.0f), std::max(0.5f, aspectRatio), 0.05f, 20.0f);
    const Matrix vp = mulMatrix(view, proj);
    Matrix worldRot = makeRotationY(-playerYawRad);
    const float easeHolo = holoAnim * holoAnim * (3.0f - 2.0f * holoAnim);
    {
        const float scaleMul = tc.holoScale / TsuHologramDrawBatches::kHoloScale;
        const float liftDelta = tc.holoLift - TsuHologramDrawBatches::kHoloLift;
        const float sxz = scaleMul * (holoAnim < 0.999f ? (0.72f + 0.28f * easeHolo) : 1.0f);
        const float sy = scaleMul * (holoAnim < 0.999f ? (0.20f + 0.80f * easeHolo) : 1.0f);
        for (int r = 0; r < 3; ++r) {
            worldRot[r][0] *= sxz;
            worldRot[r][1] *= sy;
            worldRot[r][2] *= sxz;
        }
        worldRot[3][1] += liftDelta - (holoAnim < 0.999f ? (1.0f - easeHolo) * 0.22f : 0.0f);
    }

    auto initBatch = [&](DrawBatch& b, DepthMode depthMode, bool rotateWithPlayer, AlphaMode alphaMode) {
        b.source = BatchSourceKind::Custom;
        b.texture.bound = true;
        b.texture.id = 0u;
        b.world = rotateWithPlayer ? worldRot : identityMatrix();
        b.viewProjection = vp;
        b.fog.enabled = false;
        b.state.alpha = alphaMode;
        b.state.depth = depthMode;
        b.state.cull = CullMode::None;
        b.state.vertexColor = VertexColorMode::ModulateRgba;
        b.state.addressU = AddressMode::Clamp;
        b.state.addressV = AddressMode::Clamp;
        b.state.filter = FilterMode::Linear;
    };

    // 1. Authentic 3D conical holographic projection beam matching original tsu_hologram.SSM
    //    and models/equipment/tsu_beam.jpg (radial starburst centered at UV (0.5, 0.5) at the
    //    emitter apex, flaring smoothly outward around the cone rim to the compass ring).
    initBatch(out.beamBatch, DepthMode::Disabled, false, AlphaMode::AlphaBlend);
    {
        const float shimT = std::isfinite(elapsedSeconds) ? elapsedSeconds : 0.0f;
        // Subtle slow rotation of the starburst texture around the cone axis (matching original).
        const float uvSpin = shimT * 0.35f;
        const float beamPulse = 0.92f + 0.08f * std::sin(shimT * 4.5f);
        // 3D cone anchored right at the top emitter bezel of the 3D TSU device and flaring up
        // to the underside of the floating compass ring.
        const float apexX = tc.emitterX;
        const float apexY = tc.emitterY;
        const float apexZ = tc.emitterZ;
        const float rimY = tc.beamRimY * easeHolo + apexY * (1.0f - easeHolo);
        const float rimZ = tc.beamRimZ;
        const float rimRadius = tc.beamRimRadius * (0.20f + 0.80f * easeHolo);
        constexpr int kSegs = 32;
        constexpr int kRings = 6;
        auto mkV3 = [](float x, float y, float z, float u, float v, std::uint32_t col) {
            SceneVertex sv{};
            sv.position = Point{x, y, z};
            sv.u = u;
            sv.v = v;
            sv.color = {
                static_cast<std::uint8_t>(col & 0xFFu),
                static_cast<std::uint8_t>((col >> 8u) & 0xFFu),
                static_cast<std::uint8_t>((col >> 16u) & 0xFFu),
            };
            sv.alpha = static_cast<std::uint8_t>((col >> 24u) & 0xFFu);
            return sv;
        };
        auto conePt = [&](float t, float ang, float& ox, float& oy, float& oz, float& ou, float& ov, std::uint32_t& oc) {
            const float r = rimRadius * t;
            ox = apexX * (1.0f - t) + std::cos(ang) * r;
            oy = apexY + (rimY - apexY) * t;
            oz = apexZ + (rimZ - apexZ) * t + std::sin(ang) * r * 0.72f;
            // Radial UV matching tsu_hologram.SSM: apex=(0.5,0.5), rim=circle of radius 0.44 in tsu_beam.jpg.
            const float uvR = 0.44f * t;
            ou = 0.5f + std::cos(ang + uvSpin) * uvR;
            ov = 0.5f + std::sin(ang + uvSpin) * uvR;
            // Soft feathering: bright at emitter lens, smoothly fading out before the compass edge.
            const float fade = (1.0f - t * t) * (1.0f - 0.15f * t);
            const float alpha = hasBeamTexture
                ? std::clamp(0.80f * fade * beamPulse * easeHolo, 0.0f, 1.0f)
                : std::clamp(0.48f * fade * beamPulse * easeHolo, 0.0f, 1.0f);
            oc = packRgba(0.96f, 1.00f, 0.98f, alpha);
        };
        for (int r = 0; r < kRings; ++r) {
            const float t0 = static_cast<float>(r) / static_cast<float>(kRings);
            const float t1 = static_cast<float>(r + 1) / static_cast<float>(kRings);
            for (int i = 0; i < kSegs; ++i) {
                const float a0 = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(kSegs);
                const float a1 = 2.0f * kPi * static_cast<float>(i + 1) / static_cast<float>(kSegs);
                float x0, y0, z0, u0, v0, x1, y1, z1, u1, v1, x2, y2, z2, u2, v2, x3, y3, z3, u3, v3;
                std::uint32_t c0, c1, c2, c3;
                conePt(t0, a0, x0, y0, z0, u0, v0, c0);
                conePt(t0, a1, x1, y1, z1, u1, v1, c1);
                conePt(t1, a1, x2, y2, z2, u2, v2, c2);
                conePt(t1, a0, x3, y3, z3, u3, v3, c3);
                const std::uint32_t base = static_cast<std::uint32_t>(out.beamBatch.vertices.size());
                out.beamBatch.vertices.push_back(mkV3(x0, y0, z0, u0, v0, c0));
                out.beamBatch.vertices.push_back(mkV3(x1, y1, z1, u1, v1, c1));
                out.beamBatch.vertices.push_back(mkV3(x2, y2, z2, u2, v2, c2));
                out.beamBatch.vertices.push_back(mkV3(x3, y3, z3, u3, v3, c3));
                out.beamBatch.indices.push_back(base);
                out.beamBatch.indices.push_back(base + 1u);
                out.beamBatch.indices.push_back(base + 2u);
                out.beamBatch.indices.push_back(base);
                out.beamBatch.indices.push_back(base + 2u);
                out.beamBatch.indices.push_back(base + 3u);
            }
        }
    }

    // 2. Dark semi-transparent circular compass ring wrapping horizontally around the 3D terrain map
    //    (original models/equipment/tsu_compass.jpg: green N, white E/S/W, 22.5 deg radial ticks).
    initBatch(out.compassBatch, DepthMode::ReadOnly, true, AlphaMode::AlphaBlend);
    {
        // Original tsu_map.SSM ratio: compass outer radius (0.568) / terrain half-side (0.393) * 0.5 = 0.722,
        // so terrain corners (0.707) touch/poke just past the dark compass band while N/E/S/W hug the 4 straight sides.
        const float ringOuter = 0.715f;
        const float ringY = -0.004f;
        const std::uint32_t ringCol = packRgba(1.0f, 1.0f, 1.0f, easeHolo);
        if (hasCompassTexture) {
            auto mkCv = [&](float x, float z, float u, float v) {
                SceneVertex sv{};
                sv.position = Point{x, ringY, z};
                sv.u = u;
                sv.v = v;
                sv.color = {static_cast<std::uint8_t>(ringCol & 0xFFu),
                            static_cast<std::uint8_t>((ringCol >> 8u) & 0xFFu),
                            static_cast<std::uint8_t>((ringCol >> 16u) & 0xFFu)};
                sv.alpha = static_cast<std::uint8_t>((ringCol >> 24u) & 0xFFu);
                return sv;
            };
            // tsu_compass.jpg: top (v=0) is green N (+Z), right (u=1) is E (+X), bottom (v=1) is S (-Z), left (u=0) is W (-X).
            out.compassBatch.vertices = {
                mkCv(-ringOuter, -ringOuter, 0.0f, 1.0f),
                mkCv( ringOuter, -ringOuter, 1.0f, 1.0f),
                mkCv( ringOuter,  ringOuter, 1.0f, 0.0f),
                mkCv(-ringOuter,  ringOuter, 0.0f, 0.0f),
            };
            out.compassBatch.indices = {0u, 1u, 2u, 0u, 2u, 3u};
        } else {
            constexpr int kRingSegs = 48;
            const float ringInner = 0.42f;
            const std::uint32_t darkCol = packRgba(0.08f, 0.09f, 0.08f, 0.48f * easeHolo);
            for (int i = 0; i <= kRingSegs; ++i) {
                const float ang = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(kRingSegs);
                const float ca = std::cos(ang), sa = std::sin(ang);
                SceneVertex vi{};
                vi.position = Point{ca * ringInner, ringY, sa * ringInner};
                vi.u = 0.5f; vi.v = 0.5f;
                vi.color = {static_cast<std::uint8_t>(darkCol & 0xFFu), static_cast<std::uint8_t>((darkCol >> 8u) & 0xFFu), static_cast<std::uint8_t>((darkCol >> 16u) & 0xFFu)};
                vi.alpha = static_cast<std::uint8_t>((darkCol >> 24u) & 0xFFu);
                SceneVertex vo = vi;
                vo.position = Point{ca * ringOuter, ringY, sa * ringOuter};
                out.compassBatch.vertices.push_back(vi);
                out.compassBatch.vertices.push_back(vo);
            }
            for (int i = 0; i < kRingSegs; ++i) {
                const std::uint32_t b = static_cast<std::uint32_t>(i * 2);
                out.compassBatch.indices.push_back(b);
                out.compassBatch.indices.push_back(b + 1u);
                out.compassBatch.indices.push_back(b + 3u);
                out.compassBatch.indices.push_back(b);
                out.compassBatch.indices.push_back(b + 3u);
                out.compassBatch.indices.push_back(b + 2u);
            }
        }
    }

    // 3. Real shaded 3D heightmap terrain mesh (textured with tsu_map.jpg or biome/water relief colors).
    initBatch(out.terrainBatch, DepthMode::ReadWrite, true, AlphaMode::AlphaBlend);
    {
        const std::uint32_t res = TsuHologramTerrainCache::kGridRes;
        const std::uint32_t stride = res + 1u;
        const float heightScale = 0.23f;
        const Vec3 lightDir = normalize(Vec3{-0.45f, 0.78f, -0.42f});

        out.terrainBatch.vertices.reserve(static_cast<std::size_t>(stride) * stride);
        for (std::uint32_t gz = 0u; gz <= res; ++gz) {
            const float tz = static_cast<float>(gz) / static_cast<float>(res);
            for (std::uint32_t gx = 0u; gx <= res; ++gx) {
                const float tx = static_cast<float>(gx) / static_cast<float>(res);
                const std::size_t idx = static_cast<std::size_t>(gz) * stride + gx;
                const float h = terrain.normHeights[idx];
                const bool water = terrain.isWaterCell[idx];

                // Compute smooth terrain surface normal from neighbor heights for crisp 3D relief shading.
                const std::uint32_t gxL = (gx > 0u) ? (gx - 1u) : gx;
                const std::uint32_t gxR = (gx < res) ? (gx + 1u) : gx;
                const std::uint32_t gzD = (gz > 0u) ? (gz - 1u) : gz;
                const std::uint32_t gzU = (gz < res) ? (gz + 1u) : gz;
                const float hL = terrain.normHeights[static_cast<std::size_t>(gz) * stride + gxL];
                const float hR = terrain.normHeights[static_cast<std::size_t>(gz) * stride + gxR];
                const float hD = terrain.normHeights[static_cast<std::size_t>(gzD) * stride + gx];
                const float hU = terrain.normHeights[static_cast<std::size_t>(gzU) * stride + gx];
                const float stepW = 1.0f / static_cast<float>(res);
                const Vec3 n = water
                    ? Vec3{0.0f, 1.0f, 0.0f}
                    : normalize(Vec3{(hL - hR) * heightScale, 2.0f * stepW, (hD - hU) * heightScale});
                const float ndl = std::clamp(dot(n, lightDir), 0.0f, 1.0f);
                const float relief = 0.62f + 0.44f * ndl;

                std::uint32_t col = 0xFFFFFFFFu;
                if (hasMapTexture) {
                    // Preserve original tsu_map.jpg earthy terrain + light blue water + green grid,
                    // modulated by subtle 3D relief shading so hills and valleys pop.
                    const float r = std::min(1.0f, relief * (water ? 1.05f : 1.02f));
                    const float g = std::min(1.0f, relief * (water ? 1.06f : 1.03f));
                    const float b = std::min(1.0f, relief * (water ? 1.08f : 1.00f));
                    col = packRgba(r, g, b, water ? 0.88f : 0.94f);
                } else if (water) {
                    // Smooth light blue-grey translucent water plane matching original reference.
                    col = packRgba(0.56f, 0.68f, 0.76f, 0.88f);
                } else {
                    // Earthy brown-olive hills, sandy/tan lowlands, dark olive ridges.
                    const float slope = 1.0f - std::clamp(n.y, 0.0f, 1.0f);
                    float cr = 0.40f + 0.24f * (1.0f - h) + 0.14f * slope;
                    float cg = 0.39f + 0.18f * (1.0f - h) + 0.06f * slope;
                    float cb = 0.25f + 0.12f * (1.0f - h);
                    col = packRgba(cr * relief, cg * relief, cb * relief, 0.94f);
                }

                SceneVertex sv{};
                sv.position = Point{tx - 0.5f, h * heightScale, tz - 0.5f};
                sv.u = tx;
                sv.v = 1.0f - tz;
                sv.color = {static_cast<std::uint8_t>(col & 0xFFu), static_cast<std::uint8_t>((col >> 8u) & 0xFFu), static_cast<std::uint8_t>((col >> 16u) & 0xFFu)}; sv.alpha = static_cast<std::uint8_t>((col >> 24u) & 0xFFu);
                out.terrainBatch.vertices.push_back(sv);
            }
        }
        for (std::uint32_t gz = 0u; gz < res; ++gz) {
            for (std::uint32_t gx = 0u; gx < res; ++gx) {
                const std::uint32_t i0 = gz * stride + gx;
                const std::uint32_t i1 = i0 + 1u;
                const std::uint32_t i2 = i0 + stride + 1u;
                const std::uint32_t i3 = i0 + stride;
                out.terrainBatch.indices.push_back(i0);
                out.terrainBatch.indices.push_back(i1);
                out.terrainBatch.indices.push_back(i2);
                out.terrainBatch.indices.push_back(i0);
                out.terrainBatch.indices.push_back(i2);
                out.terrainBatch.indices.push_back(i3);
            }
        }
    }

    // 4. Crisp thin bright-green grid overlay (when procedural or subtle reinforcement) + 3D sphere pins.
    initBatch(out.gridAndPinsBatch, DepthMode::ReadWrite, true, AlphaMode::AlphaBlend);
    {
        const std::uint32_t res = TsuHologramTerrainCache::kGridRes;
        const std::uint32_t stride = res + 1u;
        const float heightScale = 0.23f;
        const float yLift = 0.004f;
        // If tsu_map.jpg is bound, it already has the authentic green grid baked in;
        // add a crisp subtle bright-green grid edge frame + thin procedural grid only when untextured.
        if (!hasMapTexture) {
            const std::uint32_t step = std::max(1u, res / TsuHologramTerrainCache::kWireLines);
            const std::uint32_t gridCol = packRgba(0.24f, 0.88f, 0.34f, 0.72f);
            const float halfW = 0.0022f;
            for (std::uint32_t gz = 0u; gz <= res; gz += step) {
                const float tz = static_cast<float>(gz) / static_cast<float>(res);
                for (std::uint32_t gx = 0u; gx < res; ++gx) {
                    const float tx0 = static_cast<float>(gx) / static_cast<float>(res);
                    const float tx1 = static_cast<float>(gx + 1u) / static_cast<float>(res);
                    const float h0 = terrain.normHeights[static_cast<std::size_t>(gz) * stride + gx];
                    const float h1 = terrain.normHeights[static_cast<std::size_t>(gz) * stride + gx + 1u];
                    pushLineRibbon(out.gridAndPinsBatch,
                                   Vec3{tx0 - 0.5f, h0 * heightScale + yLift, tz - 0.5f},
                                   Vec3{tx1 - 0.5f, h1 * heightScale + yLift, tz - 0.5f},
                                   halfW, gridCol);
                }
            }
            for (std::uint32_t gx = 0u; gx <= res; gx += step) {
                const float tx = static_cast<float>(gx) / static_cast<float>(res);
                for (std::uint32_t gz = 0u; gz < res; ++gz) {
                    const float tz0 = static_cast<float>(gz) / static_cast<float>(res);
                    const float tz1 = static_cast<float>(gz + 1u) / static_cast<float>(res);
                    const float h0 = terrain.normHeights[static_cast<std::size_t>(gz) * stride + gx];
                    const float h1 = terrain.normHeights[static_cast<std::size_t>(gz + 1u) * stride + gx];
                    pushLineRibbon(out.gridAndPinsBatch,
                                   Vec3{tx - 0.5f, h0 * heightScale + yLift, tz0 - 0.5f},
                                   Vec3{tx - 0.5f, h1 * heightScale + yLift, tz1 - 0.5f},
                                   halfW, gridCol);
                }
            }
        }

        // Authentic glowing pins: thin bright-green vertical stalks + smooth 3D glowing spheres.
        const std::uint32_t stalkCol = packRgba(0.24f, 0.98f, 0.28f, 0.96f);
        for (const TsuHologramPin& pin : pins) {
            const Point basePt = terrain.worldToHoloLocal(pin.worldX, pin.worldZ, heightScale);
            const float stalkH = (pin.kind == TsuPinKind::TimePortal) ? 0.21f : 0.17f;
            const Vec3 pBot{basePt.x, basePt.y + 0.002f, basePt.z};
            const Vec3 pTop{basePt.x, basePt.y + stalkH, basePt.z};
            // Crossed thin vertical ribbons so the stalk stays crisp from every angle.
            const float sw = 0.0030f;
            pushQuad(out.gridAndPinsBatch,
                     Vec3{pBot.x - sw, pBot.y, pBot.z}, Vec3{pBot.x + sw, pBot.y, pBot.z},
                     Vec3{pTop.x + sw, pTop.y, pTop.z}, Vec3{pTop.x - sw, pTop.y, pTop.z},
                     stalkCol, stalkCol, stalkCol, stalkCol);
            pushQuad(out.gridAndPinsBatch,
                     Vec3{pBot.x, pBot.y, pBot.z - sw}, Vec3{pBot.x, pBot.y, pBot.z + sw},
                     Vec3{pTop.x, pTop.y, pTop.z + sw}, Vec3{pTop.x, pTop.y, pTop.z - sw},
                     stalkCol, stalkCol, stalkCol, stalkCol);

            float cr = 0.18f, cg = 0.98f, cb = 0.22f;
            switch (pin.kind) {
                case TsuPinKind::Player:     cr = 0.18f; cg = 0.98f; cb = 0.24f; break;
                case TsuPinKind::TimePortal: cr = 1.00f; cg = 0.88f; cb = 0.12f; break;
                case TsuPinKind::PlacedItem: cr = 0.20f; cg = 0.52f; cb = 1.00f; break;
                case TsuPinKind::TaggedDino: cr = 0.98f; cg = 0.14f; cb = 0.14f; break;
            }
            pushSphere(out.gridAndPinsBatch, Vec3{pTop.x, pTop.y + 0.015f, pTop.z}, 0.019f, cr, cg, cb, 1.0f);
        }
    }

    // 5. No rim glow / border frame: the shaded, gridded terrain mesh ends cleanly at its own
    //    perimeter (Clint 2026-12-23: "doesn't look good on the edges"). glowBatch stays empty.
    initBatch(out.glowBatch, DepthMode::Disabled, true, AlphaMode::AlphaBlend);

    // 6. Placement: scale about the hologram center and lift it so that even at diagonal yaw
    //    angles the lowest rotated corner stays clearly above the handheld TSU emitter lens,
    //    leaving room for the projection fan.
    for (DrawBatch* b : {&out.compassBatch, &out.terrainBatch, &out.gridAndPinsBatch}) {
        for (SceneVertex& v : b->vertices) {
            v.position.x *= TsuHologramDrawBatches::kHoloScale;
            v.position.y = v.position.y * TsuHologramDrawBatches::kHoloScale + TsuHologramDrawBatches::kHoloLift;
            v.position.z *= TsuHologramDrawBatches::kHoloScale;
        }
    }

    return out;
}

// Authentic 3D handheld TSU emitter model cache loaded directly from models/equipment/tsu.SSM
// (group "tsu", 168 triangles, original UVs into full models/equipment/tsu.jpg).
struct TsuDeviceMeshCache {
    bool built = false;
    std::vector<SceneVertex> vertices;
    std::vector<std::uint32_t> indices;
    float minX = 0.0f, maxX = 0.0f;
    float minY = 0.0f, maxY = 0.0f;
    float minZ = 0.0f, maxZ = 0.0f;
};

inline bool buildTsuDeviceMeshCache(const std::filesystem::path& tsuSsmPath,
                                    TsuDeviceMeshCache& out) {
    out = TsuDeviceMeshCache{};
    try {
        if (!std::filesystem::is_regular_file(tsuSsmPath)) {
            return false;
        }
        Reader r(tsuSsmPath);
        Model m(r);
        if (m.frames.empty() || m.faces.empty() || m.groupNames.empty()) {
            return false;
        }
        int tsuGroupIdx = -1;
        for (std::size_t gi = 0u; gi < m.groupNames.size(); ++gi) {
            std::string gn = m.groupNames[gi];
            for (char& ch : gn) {
                if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            }
            if (gn == "tsu") {
                tsuGroupIdx = static_cast<int>(gi);
                break;
            }
        }
        if (tsuGroupIdx < 0) {
            return false;
        }
        const auto& verts = m.frames[0];
        float mnX = 1e9f, mxX = -1e9f, mnY = 1e9f, mxY = -1e9f, mnZ = 1e9f, mxZ = -1e9f;
        for (const auto& tri : m.faces) {
            if (static_cast<int>(tri.group) != tsuGroupIdx) continue;
            for (int c = 0; c < 3; ++c) {
                const std::size_t vi = static_cast<std::size_t>(tri.idx[c]);
                if (vi >= verts.size()) continue;
                const Point& p = verts[vi];
                mnX = std::min(mnX, p.x); mxX = std::max(mxX, p.x);
                mnY = std::min(mnY, p.y); mxY = std::max(mxY, p.y);
                mnZ = std::min(mnZ, p.z); mxZ = std::max(mxZ, p.z);
            }
        }
        if (!(mxX > mnX && mxY > mnY)) {
            return false;
        }
        const float cx = 0.5f * (mnX + mxX);
        const float cy = mxY;
        const float cz = 0.5f * (mnZ + mxZ);
        const float invSpan = 1.0f / std::max(0.001f, mxY - mnY);

        const detail::tsu_holo::Vec3 lightDir = detail::tsu_holo::normalize(detail::tsu_holo::Vec3{-0.28f, 0.72f, -0.63f});
        out.vertices.reserve(m.faces.size() * 3u);
        out.indices.reserve(m.faces.size() * 3u);
        for (const auto& tri : m.faces) {
            if (static_cast<int>(tri.group) != tsuGroupIdx) continue;
            if (tri.idx[0] >= verts.size() || tri.idx[1] >= verts.size() || tri.idx[2] >= verts.size()) {
                continue;
            }
            Point p[3];
            for (int c = 0; c < 3; ++c) {
                const Point& raw = verts[tri.idx[c]];
                // Negate X when mapping RH SSM vertices into LH D3D11 space so the handheld
                // emitter and its LCD text (tsu.jpg) are not horizontally mirrored.
                p[c] = Point{-(raw.x - cx) * invSpan, (raw.y - cy) * invSpan, (raw.z - cz) * invSpan};
            }
            const detail::tsu_holo::Vec3 e1{p[1].x - p[0].x, p[1].y - p[0].y, p[1].z - p[0].z};
            const detail::tsu_holo::Vec3 e2{p[2].x - p[0].x, p[2].y - p[0].y, p[2].z - p[0].z};
            const detail::tsu_holo::Vec3 n = detail::tsu_holo::normalize(detail::tsu_holo::cross(e1, e2));
            const float ndl = std::fabs(detail::tsu_holo::dot(n, lightDir));
            const float shade = std::clamp(0.72f + 0.28f * ndl, 0.0f, 1.0f);
            const std::uint8_t sByte = static_cast<std::uint8_t>(shade * 255.0f);
            const std::uint32_t base = static_cast<std::uint32_t>(out.vertices.size());
            for (int c = 0; c < 3; ++c) {
                SceneVertex sv{};
                sv.position = p[c];
                sv.u = tri.uv[c * 2];
                sv.v = tri.uv[c * 2 + 1];
                sv.color = {sByte, sByte, sByte};
                sv.alpha = 255u;
                out.vertices.push_back(sv);
            }
            out.indices.push_back(base);
            out.indices.push_back(base + 2u);
            out.indices.push_back(base + 1u);
        }
        out.minX = (mnX - cx) * invSpan; out.maxX = (mxX - cx) * invSpan;
        out.minY = (mnY - cy) * invSpan; out.maxY = 0.0f;
        out.minZ = (mnZ - cz) * invSpan; out.maxZ = (mxZ - cz) * invSpan;
        out.built = !out.indices.empty();
        return out.built;
    } catch (...) {
        out = TsuDeviceMeshCache{};
        return false;
    }
}

inline DrawBatch buildTsuDeviceBatch(const TsuDeviceMeshCache& cache,
                                     float aspectRatio,
                                     float deviceRise01,
                                     const TsuTuningConfig* tuning = nullptr) {
    using namespace detail::tsu_holo;
    DrawBatch dev{};
    if (!cache.built || cache.vertices.empty() || cache.indices.empty()) {
        return dev;
    }
    const float rT = std::clamp(std::isfinite(deviceRise01) ? deviceRise01 : 1.0f, 0.0f, 1.0f);
    if (rT <= 0.005f) {
        return dev;
    }
    const float smoothRise = rT * rT * (3.0f - 2.0f * rT);

    const TsuTuningConfig defaultTuning{};
    const TsuTuningConfig& tc = tuning ? *tuning : defaultTuning;
    const Vec3 eye{tc.camEyeX, tc.camEyeY, tc.camEyeZ};
    const Vec3 target{tc.camTargetX, tc.camTargetY, tc.camTargetZ};
    const Matrix view = makeLookAtLH(eye, target, Vec3{0.0f, 1.0f, 0.0f});
    const Matrix proj = makePerspectiveLH(tc.camFovDeg * (kPi / 180.0f), std::max(0.5f, aspectRatio), 0.05f, 20.0f);

    // Build device rotation from Euler angles (yaw Y, pitch X, roll Z) + uniform scale.
    const float deg2Rad = kPi / 180.0f;
    const float yawR = tc.devYawDeg * deg2Rad;
    const float pitchR = tc.devPitchDeg * deg2Rad;
    const float rollR = tc.devRollDeg * deg2Rad;
    Matrix rx = identityMatrix();
    rx[1][1] = std::cos(pitchR); rx[1][2] = std::sin(pitchR);
    rx[2][1] = -std::sin(pitchR); rx[2][2] = std::cos(pitchR);
    Matrix ry = makeRotationY(yawR);
    Matrix rz = identityMatrix();
    rz[0][0] = std::cos(rollR); rz[0][1] = std::sin(rollR);
    rz[1][0] = -std::sin(rollR); rz[1][1] = std::cos(rollR);
    Matrix rot = mulMatrix(mulMatrix(rz, rx), ry);
    Matrix world = identityMatrix();
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            world[r][c] = rot[r][c] * tc.devScale;
        }
    }
    world[3][0] = tc.devPosX;
    world[3][1] = tc.devPosY - (1.0f - smoothRise) * 0.55f;
    world[3][2] = tc.devPosZ;

    dev.source = BatchSourceKind::Custom;
    dev.texture.bound = true;
    dev.texture.id = 0u;
    dev.world = world;
    dev.viewProjection = mulMatrix(view, proj);
    dev.fog.enabled = false;
    dev.state.alpha = AlphaMode::Opaque;
    dev.state.depth = DepthMode::ReadWrite;
    dev.state.cull = CullMode::None;
    dev.state.vertexColor = VertexColorMode::ModulateRgba;
    dev.state.addressU = AddressMode::Clamp;
    dev.state.addressV = AddressMode::Clamp;
    dev.state.filter = FilterMode::Linear;
    dev.vertices = cache.vertices;
    dev.indices = cache.indices;
    return dev;
}

inline float computePortalGroundClearanceOffset(const ActorPlaybackScene& portal,
                                                float minClearanceMeters = 0.25f) noexcept {
    if (portal.actors().empty()) {
        return std::max(1.25f, minClearanceMeters);
    }
    bool anyVert = false;
    float minY = 0.0f;
    float maxY = 0.0f;
    const Matrix* initWorld = portal.actorInitialWorld(0u);
    for (const auto& ab : portal.actors()[0u].batches) {
        for (const SceneVertex& v : ab.pmb.batch.vertices) {
            const Point p = initWorld ? transformPoint(v.position, *initWorld) : v.position;
            if (!std::isfinite(p.y)) continue;
            if (!anyVert) {
                minY = maxY = p.y;
                anyVert = true;
            } else {
                minY = std::min(minY, p.y);
                maxY = std::max(maxY, p.y);
            }
        }
    }
    if (!anyVert) {
        return std::max(1.25f, minClearanceMeters);
    }
    const float lift = -minY + std::max(0.0f, minClearanceMeters);
    // Ensure a sane non-negative lift (never push the portal downward into terrain).
    return (std::isfinite(lift) && lift > 0.0f) ? lift : std::max(0.0f, minClearanceMeters);
}

// ---------------------------------------------------------------------------
// Issue 8: Static Prop Spatial Chunking + Distance Culling
// ---------------------------------------------------------------------------
struct StaticPropChunkBounds {
    float minX = 0.0f;
    float maxX = 0.0f;
    float minZ = 0.0f;
    float maxZ = 0.0f;
    bool valid = false;

    bool intersectsCircle2D(float cx, float cz, float radius) const noexcept {
        if (!valid) return true;
        const float clampedX = std::clamp(cx, minX, maxX);
        const float clampedZ = std::clamp(cz, minZ, maxZ);
        const float dx = cx - clampedX;
        const float dz = cz - clampedZ;
        return (dx * dx + dz * dz) <= (radius * radius);
    }
};

// Merges static PlacedModelScene batches into spatial grid chunks grouped by
// with world transforms baked into vertex positions. Collapses thousands of individual
// tree/flora draw calls into ~40-150 chunks and returns per-batch 2D AABBs for culling.
inline std::vector<StaticPropChunkBounds> mergeStaticPropsIntoSpatialChunks(
    PlacedModelScene& scene,
    float cellSizeMeters = 96.0f) {
    std::vector<StaticPropChunkBounds> boundsOut;
    if (scene.batches.empty() || !std::isfinite(cellSizeMeters) || cellSizeMeters <= 1.0f) {
        boundsOut.resize(scene.batches.size());
        return boundsOut;
    }

    struct ChunkKey {
        int cellX = 0;
        int cellZ = 0;
        std::uint32_t textureId = 0u;
        int pass = 0;
        int cullMode = 0;
        int alphaMode = 0;
        int alphaRefKey = 0;
        int depthMode = 0;
        int vertexColor = 0;
        bool frontCcw = false;
        bool additive = false;
        bool materialFog = true;

        bool operator<(const ChunkKey& o) const noexcept {
            if (cellX != o.cellX) return cellX < o.cellX;
            if (cellZ != o.cellZ) return cellZ < o.cellZ;
            if (textureId != o.textureId) return textureId < o.textureId;
            if (pass != o.pass) return pass < o.pass;
            if (cullMode != o.cullMode) return cullMode < o.cullMode;
            if (alphaMode != o.alphaMode) return alphaMode < o.alphaMode;
            if (alphaRefKey != o.alphaRefKey) return alphaRefKey < o.alphaRefKey;
            if (depthMode != o.depthMode) return depthMode < o.depthMode;
            if (vertexColor != o.vertexColor) return vertexColor < o.vertexColor;
            if (frontCcw != o.frontCcw) return frontCcw < o.frontCcw;
            if (additive != o.additive) return additive < o.additive;
            return materialFog < o.materialFog;
        }
    };

    struct ChunkAccum {
        PlacedModelBatch pmb{};
        StaticPropChunkBounds bounds{};
        bool initialized = false;
    };

    std::map<ChunkKey, ChunkAccum> merged;
    const float invCell = 1.0f / cellSizeMeters;

    for (const PlacedModelBatch& src : scene.batches) {
        if (src.batch.vertices.empty() || src.batch.indices.empty() || !src.batch.texture.bound) continue;

        // Compute world-space centroid to assign spatial cell.
        const Point originWorld = transformPoint(Point{0.0f, 0.0f, 0.0f}, src.batch.world);
        const int cx = static_cast<int>(std::floor(originWorld.x * invCell));
        const int cz = static_cast<int>(std::floor(originWorld.z * invCell));

        ChunkKey key{};
        key.cellX = cx;
        key.cellZ = cz;
        key.textureId = src.batch.texture.id;
        key.pass = static_cast<int>(src.pass);
        key.cullMode = static_cast<int>(src.batch.state.cull);
        key.alphaMode = static_cast<int>(src.batch.state.alpha);
        key.alphaRefKey = static_cast<int>(std::round(src.batch.state.alphaReference * 255.0f));
        key.depthMode = static_cast<int>(src.batch.state.depth);
        key.vertexColor = static_cast<int>(src.batch.state.vertexColor);
        key.frontCcw = src.batch.state.frontCounterClockwise;
        key.additive = src.usesAdditiveBlend;
        key.materialFog = src.materialFogEnabled;

        ChunkAccum& acc = merged[key];
        if (!acc.initialized) {
            acc.pmb.placementIndex = src.placementIndex;
            acc.pmb.pass = src.pass;
            acc.pmb.materialFogEnabled = src.materialFogEnabled;
            acc.pmb.usesAdditiveBlend = src.usesAdditiveBlend;
            acc.pmb.batch.source = src.batch.source;
            acc.pmb.batch.texture = src.batch.texture;
            acc.pmb.batch.state = src.batch.state;
            acc.pmb.batch.fog = src.batch.fog;
            acc.pmb.batch.world = identityMatrix();
            acc.pmb.batch.viewProjection = identityMatrix();
            acc.initialized = true;
        }

        const std::uint32_t baseVert = static_cast<std::uint32_t>(acc.pmb.batch.vertices.size());
        acc.pmb.batch.vertices.reserve(acc.pmb.batch.vertices.size() + src.batch.vertices.size());
        for (SceneVertex v : src.batch.vertices) {
            v.position = transformPoint(v.position, src.batch.world);
            if (!acc.bounds.valid) {
                acc.bounds.minX = acc.bounds.maxX = v.position.x;
                acc.bounds.minZ = acc.bounds.maxZ = v.position.z;
                acc.bounds.valid = true;
            } else {
                acc.bounds.minX = std::min(acc.bounds.minX, v.position.x);
                acc.bounds.maxX = std::max(acc.bounds.maxX, v.position.x);
                acc.bounds.minZ = std::min(acc.bounds.minZ, v.position.z);
                acc.bounds.maxZ = std::max(acc.bounds.maxZ, v.position.z);
            }
            acc.pmb.batch.vertices.push_back(v);
        }
        acc.pmb.batch.indices.reserve(acc.pmb.batch.indices.size() + src.batch.indices.size());
        for (std::uint32_t idx : src.batch.indices) {
            acc.pmb.batch.indices.push_back(baseVert + idx);
        }
    }

    scene.batches.clear();
    scene.batches.reserve(merged.size());
    boundsOut.reserve(merged.size());
    for (auto& kv : merged) {
        scene.batches.push_back(std::move(kv.second.pmb));
        boundsOut.push_back(kv.second.bounds);
    }
    return boundsOut;
}

// ---------------------------------------------------------------------------
// Issue 1: Authentic 3D Hologram TSU Map
// ---------------------------------------------------------------------------

} // namespace pp
