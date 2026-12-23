#pragma once

#include "core/scene.hpp"
#include "core/zone_walk.hpp"
#include "renderer/placed_models.hpp"
#include "renderer/actor_playback.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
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

    void build(const ZoneWalkSampler& sampler) {
        built = false;
        normHeights.clear();
        isWaterCell.clear();
        const auto& st = sampler.stats();
        minX = st.minX;
        maxX = st.maxX;
        minZ = st.minZ;
        maxZ = st.maxZ;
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

struct TsuHologramDrawBatches {
    DrawBatch beamBatch;          // Radiant white-pale-green projector cone (uses tsu_beam.jpg / additive)
    // (Compass ring intentionally omitted: Clint 2026-12-23 - "No compass around the map,
    //  just the hologram map that spins live according to the players direction".)
    DrawBatch terrainBatch;       // Shaded 3D heightmap terrain mesh (uses tsu_map.jpg or procedural biome+water)
    DrawBatch gridAndPinsBatch;   // Crisp thin bright-green grid lines + 3D sphere pin stalks (uses pure white texture)
    DrawBatch glowBatch;          // Subtle translucent holographic rim glow around the terrain slab edges
};

inline TsuHologramDrawBatches buildTsuHologramBatches(
    const TsuHologramTerrainCache& terrain,
    float playerYawRad,
    float aspectRatio,
    const std::vector<TsuHologramPin>& pins,
    bool hasMapTexture = false,
    bool hasBeamTexture = false) {
    using namespace detail::tsu_holo;
    TsuHologramDrawBatches out{};
    if (!terrain.built) {
        return out;
    }

    // TSU hologram camera framing (~34 deg pitch): the floating square 3D terrain hologram hovers
    // above the bottom-center handheld TSU device held in the player's hand, with no compass ring.
    const Vec3 eye{0.0f, 1.08f, -1.48f};
    const Vec3 target{0.0f, -0.10f, 0.02f};
    const Matrix view = makeLookAtLH(eye, target, Vec3{0.0f, 1.0f, 0.0f});
    const Matrix proj = makePerspectiveLH(44.0f * (kPi / 180.0f), std::max(0.5f, aspectRatio), 0.05f, 20.0f);
    const Matrix vp = mulMatrix(view, proj);
    const Matrix worldRot = makeRotationY(-playerYawRad);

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

    // 1. Holographic projection cone fanning upward from the top emitter lens of the handheld TSU
    //    device (drawn as a bottom-center screen quad in main.cpp, sitting just above the bottom HUD
    //    bar) to the four bottom corners / edges of the floating 3D terrain hologram.
    initBatch(out.beamBatch, DepthMode::Disabled, false, AlphaMode::AlphaBlend);
    {
        (void)hasBeamTexture;
        // Emitter apex: projects to the red emitter lens at the top of the handheld TSU sprite
        // (screen NDC y ~= -0.55 at 16:9).
        const Vec3 emitter{0.0f, -0.045f, -0.56f};
        const float slabY = -0.012f;
        const float half = 0.50f;
        // Rotate the slab corners with the terrain so the cone always lands on the hologram's
        // bottom corners as the map spins with the player's facing direction.
        const float cy = std::cos(-playerYawRad);
        const float sy = std::sin(-playerYawRad);
        auto rotY = [&](Vec3 p) { return Vec3{p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy}; };
        const Vec3 corners[4] = {
            rotY(Vec3{-half, slabY, -half}),  // front-left
            rotY(Vec3{ half, slabY, -half}),  // front-right
            rotY(Vec3{ half, slabY,  half}),  // back-right
            rotY(Vec3{-half, slabY,  half}),  // back-left
        };
        auto mkV = [](Vec3 p, std::uint32_t col) {
            SceneVertex sv{};
            sv.position = Point{p.x, p.y, p.z};
            sv.u = 0.5f; sv.v = 0.5f;
            sv.color = {static_cast<std::uint8_t>(col & 0xFFu), static_cast<std::uint8_t>((col >> 8u) & 0xFFu), static_cast<std::uint8_t>((col >> 16u) & 0xFFu)}; sv.alpha = static_cast<std::uint8_t>((col >> 24u) & 0xFFu);
            return sv;
        };
        auto pushTri = [&](Vec3 a, std::uint32_t ca, Vec3 b, std::uint32_t cb, Vec3 c, std::uint32_t cc) {
            const std::uint32_t base = static_cast<std::uint32_t>(out.beamBatch.vertices.size());
            out.beamBatch.vertices.push_back(mkV(a, ca));
            out.beamBatch.vertices.push_back(mkV(b, cb));
            out.beamBatch.vertices.push_back(mkV(c, cc));
            out.beamBatch.indices.push_back(base);
            out.beamBatch.indices.push_back(base + 1u);
            out.beamBatch.indices.push_back(base + 2u);
        };
        const std::uint32_t cApexSoft = packRgba(0.86f, 1.00f, 0.92f, 0.20f);
        const std::uint32_t cTopSoft = packRgba(0.62f, 0.98f, 0.74f, 0.05f);
        const std::uint32_t cApexRay = packRgba(0.92f, 1.00f, 0.95f, 0.62f);
        const std::uint32_t cTopRay = packRgba(0.70f, 1.00f, 0.80f, 0.16f);
        // Four translucent cone faces from the emitter to each bottom edge of the hologram slab.
        for (int e = 0; e < 4; ++e) {
            const Vec3 a = corners[e];
            const Vec3 b = corners[(e + 1) % 4];
            constexpr int kSeg = 10;
            for (int i = 0; i < kSeg; ++i) {
                const float t0 = static_cast<float>(i) / static_cast<float>(kSeg);
                const float t1 = static_cast<float>(i + 1) / static_cast<float>(kSeg);
                const Vec3 p0 = a + (b - a) * t0;
                const Vec3 p1 = a + (b - a) * t1;
                // Slightly brighter toward the middle of each edge, faint light-ray striping.
                const float mid0 = 1.0f - std::fabs(t0 * 2.0f - 1.0f);
                const float stripe = (i % 2 == 0) ? 1.0f : 0.55f;
                const float w = (0.55f + 0.45f * mid0) * stripe;
                const std::uint32_t ca = packRgba(0.86f, 1.00f, 0.92f, 0.22f * w + 0.04f);
                const std::uint32_t ct = packRgba(0.62f, 0.98f, 0.74f, 0.06f * w + 0.02f);
                (void)cApexSoft; (void)cTopSoft;
                pushTri(emitter, ca, p0, ct, p1, ct);
            }
        }
        // Crisp bright projection rays from the emitter lens to the four bottom corners.
        for (int e = 0; e < 4; ++e) {
            const Vec3 c = corners[e];
            Vec3 d = c - emitter;
            // Perpendicular in the plane roughly facing the camera: use horizontal side vector.
            Vec3 side{-d.z, 0.0f, d.x};
            side = normalize(side);
            const float wApex = 0.004f;
            const float wTop = 0.016f;
            const Vec3 a0 = emitter - side * wApex;
            const Vec3 a1 = emitter + side * wApex;
            const Vec3 b0 = c - side * wTop;
            const Vec3 b1 = c + side * wTop;
            pushTri(a0, cApexRay, b0, cTopRay, b1, cTopRay);
            pushTri(a0, cApexRay, b1, cTopRay, a1, cApexRay);
        }
        // Bright glow at the emitter lens itself.
        {
            constexpr int kGlow = 14;
            const float gr = 0.035f;
            const std::uint32_t cCore = packRgba(1.0f, 1.0f, 0.96f, 0.85f);
            const std::uint32_t cEdge = packRgba(0.70f, 1.00f, 0.80f, 0.0f);
            for (int i = 0; i < kGlow; ++i) {
                const float a0 = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(kGlow);
                const float a1 = 2.0f * kPi * static_cast<float>(i + 1) / static_cast<float>(kGlow);
                // Billboard facing camera: offset in x and in the view-up direction approximated by y.
                const Vec3 g0{emitter.x + std::cos(a0) * gr, emitter.y + std::sin(a0) * gr * 0.8f, emitter.z};
                const Vec3 g1{emitter.x + std::cos(a1) * gr, emitter.y + std::sin(a1) * gr * 0.8f, emitter.z};
                pushTri(emitter, cCore, g0, cEdge, g1, cEdge);
            }
        }
    }

    // 3. Real shaded 3D heightmap terrain mesh (textured with tsu_map.jpg or biome/water relief colors).
    initBatch(out.terrainBatch, DepthMode::ReadWrite, true, AlphaMode::AlphaBlend);
    {
        const std::uint32_t res = TsuHologramTerrainCache::kGridRes;
        const std::uint32_t stride = res + 1u;
        const float heightScale = 0.17f;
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
                    col = packRgba(r, g, b, water ? 0.80f : 0.86f);
                } else if (water) {
                    // Smooth light blue-grey translucent water plane matching original reference.
                    col = packRgba(0.56f, 0.68f, 0.76f, 0.80f);
                } else {
                    // Earthy brown-olive hills, sandy/tan lowlands, dark olive ridges.
                    const float slope = 1.0f - std::clamp(n.y, 0.0f, 1.0f);
                    float cr = 0.40f + 0.24f * (1.0f - h) + 0.14f * slope;
                    float cg = 0.39f + 0.18f * (1.0f - h) + 0.06f * slope;
                    float cb = 0.25f + 0.12f * (1.0f - h);
                    col = packRgba(cr * relief, cg * relief, cb * relief, 0.86f);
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
        const float heightScale = 0.17f;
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

    // 5. Subtle translucent holographic rim glow: soft pale-green edge halo around the terrain slab
    //    perimeter plus thin side walls dropping slightly below the surface, giving the floating
    //    hologram a projected-light edge feel while keeping the relief shading crisp.
    initBatch(out.glowBatch, DepthMode::Disabled, true, AlphaMode::AlphaBlend);
    {
        const std::uint32_t res = TsuHologramTerrainCache::kGridRes;
        const std::uint32_t stride = res + 1u;
        const float heightScale = 0.17f;
        const std::uint32_t cEdge = packRgba(0.55f, 1.00f, 0.68f, 0.55f);
        const std::uint32_t cHalo = packRgba(0.45f, 1.00f, 0.62f, 0.0f);
        const std::uint32_t cWallTop = packRgba(0.50f, 1.00f, 0.66f, 0.30f);
        const std::uint32_t cWallBot = packRgba(0.40f, 0.95f, 0.60f, 0.0f);
        auto edgePt = [&](int side, std::uint32_t k) {
            std::uint32_t gx = 0u, gz = 0u;
            switch (side) {
                case 0: gx = k; gz = 0u; break;        // front (z min)
                case 1: gx = res; gz = k; break;       // right (x max)
                case 2: gx = res - k; gz = res; break; // back (z max)
                default: gx = 0u; gz = res - k; break; // left (x min)
            }
            const float tx = static_cast<float>(gx) / static_cast<float>(res);
            const float tz = static_cast<float>(gz) / static_cast<float>(res);
            const float h = terrain.normHeights[static_cast<std::size_t>(gz) * stride + gx];
            return Vec3{tx - 0.5f, h * heightScale, tz - 0.5f};
        };
        const Vec3 outward[4] = {Vec3{0.0f, 0.0f, -1.0f}, Vec3{1.0f, 0.0f, 0.0f},
                                 Vec3{0.0f, 0.0f, 1.0f}, Vec3{-1.0f, 0.0f, 0.0f}};
        const float haloW = 0.035f;
        const float wallD = 0.045f;
        for (int side = 0; side < 4; ++side) {
            for (std::uint32_t k = 0u; k < res; ++k) {
                const Vec3 p0 = edgePt(side, k);
                const Vec3 p1 = edgePt(side, k + 1u);
                const Vec3 o = outward[side] * haloW;
                // Outer halo fading to transparent.
                pushQuad(out.glowBatch, p0, p1, p1 + o, p0 + o, cEdge, cEdge, cHalo, cHalo);
                // Side wall fading downward.
                const Vec3 dn{0.0f, -wallD, 0.0f};
                pushQuad(out.glowBatch, p0 + dn, p1 + dn, p1, p0, cWallBot, cWallBot, cWallTop, cWallTop);
            }
        }
    }

    return out;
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
