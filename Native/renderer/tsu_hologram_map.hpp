#pragma once

#include "core/camera.hpp"
#include "core/geometry.hpp"
#include "core/scene.hpp"
#include "core/zone_walk.hpp"
#include "renderer/actor_playback.hpp"
#include "renderer/placed_models.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <tuple>
#include <vector>

namespace pp {

// ---------------------------------------------------------------------------
// Issue 4: Spawn Time Portal Ground Clearance
// ---------------------------------------------------------------------------
// Computes the vertical Y lift needed so the portal mesh's lowest vertex sits
// cleanly at least minClearanceMeters above terrainY instead of clipping into
// the ground when placed at player footPosition.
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
enum class TsuPinKind : std::uint8_t {
    Player = 0,
    TimePortal = 1,
    PlacedItem = 2,
    TaggedDino = 3,
};

struct TsuHologramPin {
    float worldX = 0.0f;
    float worldZ = 0.0f;
    TsuPinKind kind = TsuPinKind::TaggedDino;
};

struct TsuHologramTerrainCache {
    static constexpr std::uint32_t kGridRes = 32u;
    static constexpr std::uint32_t kWireLines = 16u;

    bool built = false;
    float minX = -200.0f;
    float maxX = 200.0f;
    float minZ = -200.0f;
    float maxZ = 200.0f;
    float minY = 0.0f;
    float maxY = 50.0f;

    // Normalized heightmap [0..1] at (kGridRes+1) x (kGridRes+1)
    std::vector<float> normHeights;
    std::vector<bool> isWaterCell;

    void build(const ZoneWalkSampler& sampler) {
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

        bool anyY = false;
        float loY = 0.0f;
        float hiY = 0.0f;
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

    // Maps world (x, z) to hologram local coordinates: x,z in [-0.5, +0.5], y in [0, heightScale].
    Point worldToHoloLocal(float wx, float wz, float heightScale = 0.22f) const noexcept {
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
    DrawBatch beamBatch{};        // Additive glowing hologram projection cone from handheld TSU
    DrawBatch compassRingBatch{}; // Dark translucent circular compass bezel + ticks + N/E/S/W
    DrawBatch terrainBatch{};     // 3D tilted heightmap mesh (brown/green land + blue-grey water)
    DrawBatch gridAndPinsBatch{}; // Glowing green wireframe grid + vertical pin stalks + colored pin heads
};

namespace detail {
namespace tsu_holo {

inline Matrix makeHoloViewProjection(float aspectRatio, float playerYawRad) noexcept {
    // Place hologram centered in view, tilted ~36 deg toward the camera so the 3D terrain
    // relief and vertical pin stalks stand out clearly above the handheld TSU at bottom-center.
    const float safeAspect = (std::isfinite(aspectRatio) && aspectRatio > 0.2f) ? aspectRatio : (4.0f / 3.0f);
    PerspectiveParams persp{};
    persp.verticalFovRadians = 42.0f * (3.14159265358979323846f / 180.0f);
    persp.aspectRatio = safeAspect;
    persp.nearPlane = 0.1f;
    persp.farPlane = 20.0f;

    CameraPose cam{};
    cam.eye = Point{0.0f, 1.05f, -1.62f};
    const Point target{0.0f, -0.02f, 0.0f};
    Point dir{target.x - cam.eye.x, target.y - cam.eye.y, target.z - cam.eye.z};
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    cam.lookDirection = Point{dir.x / len, dir.y / len, dir.z / len};
    cam.up = Point{0.0f, 1.0f, 0.0f};
    const CameraMatrices cm = buildCameraMatrices(cam, persp);

    // Rotate hologram around Y by -playerYawRad so the player's facing direction is always UP (+Z).
    const float c = std::cos(-playerYawRad);
    const float s = std::sin(-playerYawRad);
    Matrix rotY = identityMatrix();
    rotY[0][0] = c;  rotY[0][2] = -s;
    rotY[2][0] = s;  rotY[2][2] = c;

    Matrix out{};
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += rotY[i][k] * cm.viewProjection[k][j];
            out[i][j] = sum;
        }
    }
    return out;
}

inline void pushQuad(DrawBatch& b,
                     Point p0, Point p1, Point p2, Point p3,
                     std::array<float, 4> col) {
    const std::uint32_t base = static_cast<std::uint32_t>(b.vertices.size());
    auto f2b = [](float x) -> std::uint8_t {
        return static_cast<std::uint8_t>(std::clamp(std::round(x * 255.0f), 0.0f, 255.0f));
    };
    auto mk = [&](Point p, float u, float v) {
        SceneVertex sv{};
        sv.position = p;
        sv.u = u;
        sv.v = v;
        sv.color = {f2b(col[0]), f2b(col[1]), f2b(col[2])};
        sv.alpha = f2b(col[3]);
        return sv;
    };
    b.vertices.push_back(mk(p0, 0.0f, 0.0f));
    b.vertices.push_back(mk(p1, 1.0f, 0.0f));
    b.vertices.push_back(mk(p2, 1.0f, 1.0f));
    b.vertices.push_back(mk(p3, 0.0f, 1.0f));
    b.indices.push_back(base + 0u);
    b.indices.push_back(base + 1u);
    b.indices.push_back(base + 2u);
    b.indices.push_back(base + 0u);
    b.indices.push_back(base + 2u);
    b.indices.push_back(base + 3u);
}

inline void pushLine3D(DrawBatch& b, Point a, Point c, float halfWidth, std::array<float, 4> col) {
    const float dx = c.x - a.x;
    const float dz = c.z - a.z;
    const float len = std::sqrt(dx * dx + dz * dz);
    float px = halfWidth;
    float pz = 0.0f;
    if (len > 1e-5f) {
        px = -dz / len * halfWidth;
        pz = dx / len * halfWidth;
    }
    pushQuad(b,
             Point{a.x - px, a.y, a.z - pz},
             Point{a.x + px, a.y, a.z + pz},
             Point{c.x + px, c.y, c.z + pz},
             Point{c.x - px, c.y, c.z - pz},
             col);
}

// Draws a crisp vector cardinal letter (N, E, S, W) flat on the compass ring at (cx, y, cz).
inline void pushCompassLetter(DrawBatch& b, char ch, float cx, float y, float cz,
                              float radialAngle, float size, std::array<float, 4> col) {
    const float ca = std::cos(radialAngle);
    const float sa = std::sin(radialAngle);
    auto pt = [&](float lx, float lz) -> Point {
        return Point{
            cx + (lx * ca - lz * sa) * size,
            y,
            cz + (lx * sa + lz * ca) * size,
        };
    };
    const float t = size * 0.14f;
    auto seg = [&](float x0, float z0, float x1, float z1) {
        pushLine3D(b, pt(x0, z0), pt(x1, z1), t, col);
    };
    if (ch == 'N') {
        seg(-0.45f, -0.5f, -0.45f, 0.5f);
        seg(-0.45f, 0.5f, 0.45f, -0.5f);
        seg(0.45f, -0.5f, 0.45f, 0.5f);
    } else if (ch == 'S') {
        seg(0.45f, 0.5f, -0.45f, 0.5f);
        seg(-0.45f, 0.5f, -0.45f, 0.0f);
        seg(-0.45f, 0.0f, 0.45f, 0.0f);
        seg(0.45f, 0.0f, 0.45f, -0.5f);
        seg(0.45f, -0.5f, -0.45f, -0.5f);
    } else if (ch == 'E') {
        seg(-0.45f, -0.5f, -0.45f, 0.5f);
        seg(-0.45f, 0.5f, 0.45f, 0.5f);
        seg(-0.45f, 0.0f, 0.30f, 0.0f);
        seg(-0.45f, -0.5f, 0.45f, -0.5f);
    } else if (ch == 'W') {
        seg(-0.50f, 0.5f, -0.25f, -0.5f);
        seg(-0.25f, -0.5f, 0.0f, 0.15f);
        seg(0.0f, 0.15f, 0.25f, -0.5f);
        seg(0.25f, -0.5f, 0.50f, 0.5f);
    }
}

} // namespace tsu_holo
} // namespace detail

inline TsuHologramDrawBatches buildTsuHologramBatches(
    const TsuHologramTerrainCache& terrain,
    float playerYawRad,
    float aspectRatio,
    const std::vector<TsuHologramPin>& pins) {
    TsuHologramDrawBatches out{};
    const Matrix vp = detail::tsu_holo::makeHoloViewProjection(aspectRatio, playerYawRad);

    auto initBatch = [&](DrawBatch& b, bool alphaBlend) {
        b.source = BatchSourceKind::Model;
        b.texture.bound = true;
        b.texture.id = 0u;
        b.world = identityMatrix();
        b.viewProjection = vp;
        b.fog.enabled = false;
        b.state.cull = CullMode::None;
        b.state.depth = alphaBlend ? DepthMode::ReadOnly : DepthMode::ReadWrite;
        b.state.alpha = alphaBlend ? AlphaMode::AlphaBlend : AlphaMode::Opaque;
        b.state.filter = FilterMode::Linear;
        b.state.vertexColor = VertexColorMode::ModulateRgba;
    };

    // 1. Holographic projection beam fan (world-fixed in camera space, no yaw rotation).
    initBatch(out.beamBatch, true);
    out.beamBatch.viewProjection = detail::tsu_holo::makeHoloViewProjection(aspectRatio, 0.0f);
    out.beamBatch.state.depth = DepthMode::Disabled;
    {
        const Point emitter{0.0f, -0.52f, -0.45f};
        constexpr int kRays = 18;
        for (int i = 0; i < kRays; ++i) {
            const float t0 = -1.0f + 2.0f * (static_cast<float>(i) / static_cast<float>(kRays));
            const float t1 = -1.0f + 2.0f * (static_cast<float>(i + 1) / static_cast<float>(kRays));
            const float a0 = 0.24f * (1.0f - 0.55f * std::fabs(t0));
            const float a1 = 0.24f * (1.0f - 0.55f * std::fabs(t1));
            const std::uint32_t base = static_cast<std::uint32_t>(out.beamBatch.vertices.size());
            SceneVertex v0{}, v1{}, v2{};
            v0.position = emitter;
            v0.color = {217u, 255u, 217u};
            v0.alpha = 122u;
            v1.position = Point{t0 * 0.78f, -0.02f, -0.10f};
            v1.color = {140u, 224u, 153u};
            v1.alpha = static_cast<std::uint8_t>(std::clamp(a0 * 64.0f, 0.0f, 255.0f));
            v2.position = Point{t1 * 0.78f, -0.02f, -0.10f};
            v2.color = {140u, 224u, 153u};
            v2.alpha = static_cast<std::uint8_t>(std::clamp(a1 * 64.0f, 0.0f, 255.0f));
            out.beamBatch.vertices.push_back(v0);
            out.beamBatch.vertices.push_back(v1);
            out.beamBatch.vertices.push_back(v2);
            out.beamBatch.indices.push_back(base);
            out.beamBatch.indices.push_back(base + 1u);
            out.beamBatch.indices.push_back(base + 2u);
        }
    }

    // 2. Circular dark translucent compass ring (radius 0.56 .. 0.82) at y = -0.02.
    initBatch(out.compassRingBatch, true);
    {
        constexpr int kSegs = 48;
        constexpr float rInner = 0.54f;
        constexpr float rOuter = 0.82f;
        constexpr float ringY = -0.02f;
        const float twoPi = 6.28318530718f;
        for (int i = 0; i < kSegs; ++i) {
            const float a0 = twoPi * static_cast<float>(i) / static_cast<float>(kSegs);
            const float a1 = twoPi * static_cast<float>(i + 1) / static_cast<float>(kSegs);
            const Point p0{std::sin(a0) * rInner, ringY, std::cos(a0) * rInner};
            const Point p1{std::sin(a0) * rOuter, ringY, std::cos(a0) * rOuter};
            const Point p2{std::sin(a1) * rOuter, ringY, std::cos(a1) * rOuter};
            const Point p3{std::sin(a1) * rInner, ringY, std::cos(a1) * rInner};
            detail::tsu_holo::pushQuad(out.compassRingBatch, p0, p1, p2, p3, {0.04f, 0.06f, 0.05f, 0.72f});
        }
        // 16 radial tick marks around the compass bezel (skipping cardinal letter spots).
        for (int i = 0; i < 16; ++i) {
            if (i % 4 == 0) continue;
            const float a = twoPi * static_cast<float>(i) / 16.0f;
            const float r0 = (i % 2 == 0) ? 0.62f : 0.68f;
            const float r1 = 0.79f;
            detail::tsu_holo::pushLine3D(
                out.compassRingBatch,
                Point{std::sin(a) * r0, ringY + 0.004f, std::cos(a) * r0},
                Point{std::sin(a) * r1, ringY + 0.004f, std::cos(a) * r1},
                0.009f,
                {0.82f, 0.86f, 0.82f, 0.85f});
        }
        // Cardinal letters: N in bright green (+Z), E (+X), S (-Z), W (-X) in white.
        detail::tsu_holo::pushCompassLetter(out.compassRingBatch, 'N', 0.0f, ringY + 0.006f, 0.68f, 0.0f, 0.11f, {0.18f, 0.96f, 0.22f, 0.98f});
        detail::tsu_holo::pushCompassLetter(out.compassRingBatch, 'E', 0.68f, ringY + 0.006f, 0.0f, -1.5707963f, 0.10f, {0.92f, 0.94f, 0.92f, 0.92f});
        detail::tsu_holo::pushCompassLetter(out.compassRingBatch, 'S', 0.0f, ringY + 0.006f, -0.68f, 3.1415926f, 0.10f, {0.92f, 0.94f, 0.92f, 0.92f});
        detail::tsu_holo::pushCompassLetter(out.compassRingBatch, 'W', -0.68f, ringY + 0.006f, 0.0f, 1.5707963f, 0.10f, {0.92f, 0.94f, 0.92f, 0.92f});
    }

    // 3. 3D Floating Heightmap Terrain Mesh (with earthy land & blue-grey water colors).
    initBatch(out.terrainBatch, true);
    out.terrainBatch.state.depth = DepthMode::ReadWrite;
    {
        const std::uint32_t res = TsuHologramTerrainCache::kGridRes;
        const std::uint32_t stride = res + 1u;
        constexpr float heightScale = 0.22f;
        out.terrainBatch.vertices.reserve(static_cast<std::size_t>(stride) * stride);
        for (std::uint32_t gz = 0u; gz <= res; ++gz) {
            const float tz = static_cast<float>(gz) / static_cast<float>(res);
            for (std::uint32_t gx = 0u; gx <= res; ++gx) {
                const float tx = static_cast<float>(gx) / static_cast<float>(res);
                const std::size_t idx = static_cast<std::size_t>(gz) * stride + gx;
                const float h = (terrain.built && idx < terrain.normHeights.size()) ? terrain.normHeights[idx] : 0.0f;
                const bool water = (terrain.built && idx < terrain.isWaterCell.size()) ? terrain.isWaterCell[idx] : false;
                SceneVertex sv{};
                sv.position = Point{tx - 0.5f, h * heightScale, tz - 0.5f};
                sv.u = tx;
                sv.v = tz;
                if (water) {
                    sv.color = {112u, 148u, 173u};
                    sv.alpha = 224u;
                } else {
                    // Authentic Primal Prey TSU map relief palette: dark olive-brown valleys to warm tan ridges.
                    const auto rb = static_cast<std::uint8_t>(std::clamp((0.22f + 0.34f * h) * 255.0f, 0.0f, 255.0f));
                    const auto gb = static_cast<std::uint8_t>(std::clamp((0.26f + 0.28f * h) * 255.0f, 0.0f, 255.0f));
                    const auto bb = static_cast<std::uint8_t>(std::clamp((0.16f + 0.18f * h) * 255.0f, 0.0f, 255.0f));
                    sv.color = {rb, gb, bb};
                    sv.alpha = 230u;
                }
                out.terrainBatch.vertices.push_back(sv);
            }
        }
        out.terrainBatch.indices.reserve(static_cast<std::size_t>(res) * res * 6u);
        for (std::uint32_t gz = 0u; gz < res; ++gz) {
            for (std::uint32_t gx = 0u; gx < res; ++gx) {
                const std::uint32_t i0 = gz * stride + gx;
                const std::uint32_t i1 = i0 + 1u;
                const std::uint32_t i2 = i0 + stride;
                const std::uint32_t i3 = i2 + 1u;
                out.terrainBatch.indices.push_back(i0);
                out.terrainBatch.indices.push_back(i1);
                out.terrainBatch.indices.push_back(i3);
                out.terrainBatch.indices.push_back(i0);
                out.terrainBatch.indices.push_back(i3);
                out.terrainBatch.indices.push_back(i2);
            }
        }
    }

    // 4. Conforming Glowing Green Grid Overlay + 3D Vertical Pin Stalks & Colored Pin Heads.
    initBatch(out.gridAndPinsBatch, true);
    {
        const std::uint32_t res = TsuHologramTerrainCache::kGridRes;
        const std::uint32_t stride = res + 1u;
        const std::uint32_t step = std::max(1u, res / TsuHologramTerrainCache::kWireLines);
        constexpr float heightScale = 0.22f;
        constexpr float liftY = 0.006f;
        const std::array<float, 4> gridCol{0.18f, 0.82f, 0.22f, 0.68f};

        auto vertAt = [&](std::uint32_t gx, std::uint32_t gz) -> Point {
            const float tx = static_cast<float>(gx) / static_cast<float>(res);
            const float tz = static_cast<float>(gz) / static_cast<float>(res);
            const std::size_t idx = static_cast<std::size_t>(gz) * stride + gx;
            const float h = (terrain.built && idx < terrain.normHeights.size()) ? terrain.normHeights[idx] : 0.0f;
            return Point{tx - 0.5f, h * heightScale + liftY, tz - 0.5f};
        };

        for (std::uint32_t gz = 0u; gz <= res; gz += step) {
            for (std::uint32_t gx = 0u; gx < res; ++gx) {
                detail::tsu_holo::pushLine3D(out.gridAndPinsBatch, vertAt(gx, gz), vertAt(gx + 1u, gz), 0.0032f, gridCol);
            }
        }
        for (std::uint32_t gx = 0u; gx <= res; gx += step) {
            for (std::uint32_t gz = 0u; gz < res; ++gz) {
                detail::tsu_holo::pushLine3D(out.gridAndPinsBatch, vertAt(gx, gz), vertAt(gx, gz + 1u), 0.0032f, gridCol);
            }
        }

        // Vertical green pin stalks + colored pin heads (cross-billboarded 3D diamonds).
        const std::array<float, 4> stalkCol{0.20f, 0.96f, 0.24f, 0.95f};
        for (const TsuHologramPin& pin : pins) {
            const Point base = terrain.worldToHoloLocal(pin.worldX, pin.worldZ, heightScale);
            const float stalkH = (pin.kind == TsuPinKind::Player) ? 0.16f : 0.14f;
            const Point top{base.x, base.y + stalkH, base.z};
            const float sw = 0.0045f;
            // Two crossed vertical quads for the stalk so it's visible from any yaw.
            detail::tsu_holo::pushQuad(out.gridAndPinsBatch,
                Point{base.x - sw, base.y, base.z}, Point{base.x + sw, base.y, base.z},
                Point{top.x + sw, top.y, top.z}, Point{top.x - sw, top.y, top.z}, stalkCol);
            detail::tsu_holo::pushQuad(out.gridAndPinsBatch,
                Point{base.x, base.y, base.z - sw}, Point{base.x, base.y, base.z + sw},
                Point{top.x, top.y, top.z + sw}, Point{top.x, top.y, top.z - sw}, stalkCol);

            std::array<float, 4> headCol{0.96f, 0.14f, 0.14f, 1.0f}; // Red = Tagged Dino
            if (pin.kind == TsuPinKind::Player) {
                headCol = {0.18f, 0.98f, 0.22f, 1.0f}; // Green = Your Position
            } else if (pin.kind == TsuPinKind::TimePortal) {
                headCol = {0.98f, 0.88f, 0.14f, 1.0f}; // Yellow = Time Portal
            } else if (pin.kind == TsuPinKind::PlacedItem) {
                headCol = {0.18f, 0.48f, 1.0f, 1.0f};  // Blue = Placed Item
            }
            const float hr = 0.020f;
            detail::tsu_holo::pushQuad(out.gridAndPinsBatch,
                Point{top.x - hr, top.y - hr, top.z}, Point{top.x + hr, top.y - hr, top.z},
                Point{top.x + hr, top.y + hr, top.z}, Point{top.x - hr, top.y + hr, top.z}, headCol);
            detail::tsu_holo::pushQuad(out.gridAndPinsBatch,
                Point{top.x, top.y - hr, top.z - hr}, Point{top.x, top.y - hr, top.z + hr},
                Point{top.x, top.y + hr, top.z + hr}, Point{top.x, top.y + hr, top.z - hr}, headCol);
        }
    }

    return out;
}

} // namespace pp
