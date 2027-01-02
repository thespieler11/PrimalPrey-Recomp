#pragma once

#include "core/boundary_fog.hpp"
#include "core/camera.hpp"
#include "core/ground_walk.hpp"
#include "core/zone.hpp"
#include "input/walk_controller.hpp"
#include "renderer/mesh_boundary.hpp"
#include "renderer/still_boundary.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace pp {

// Original reusable C++17 grounded zone-walk spatial sampler and renderer session API.
//
// Bridges parsed ZoneMap geometry (terrain & water triangles, real boundary polygon,
// surface slopes, and PlayerStart) directly into Native/core/ground_walk.hpp and
// Native/input/walk_controller.hpp in raw ZoneMap units (D3D LH: +X right, +Y up, +Z forward).
//
// Performance & correctness design:
//   - Precomputes terrain/water triangle classification, 2D XZ AABBs, reciprocal XZ
//     determinants, upward unit normals, and slope angles once at zone load.
//   - Indexes triangles into a flat cache-friendly CSR 2D uniform grid (plus a small
//     global list for oversized triangles) for zero-allocation O(1)-cell queries.
//   - Enforces the real zone boundary polygon (extracted via mesh_boundary/still_boundary
//     or supplied directly by the renderer) using an AABB-pruned double fast path with
//     exact Shewchuk BoundaryZonePolygon verification near edges and margins.

inline constexpr std::uint32_t kInvalidZoneFace = 0xFFFFFFFFu;

enum class ZoneWalkBoundaryMode : std::uint8_t {
    Auto = 0,     // Uses explicitBoundaryPolygon if non-empty; else extracts real zone boundary
    Explicit = 1, // Requires non-empty explicitBoundaryPolygon
    None = 2,     // Disables polygon boundary enforcement (uses terrain coverage only)
};

enum class ZoneWalkBoundarySource : std::uint8_t {
    None = 0,
    MeshWallLoop = 1,   // Closed vertical/sloped perimeter wall loop from mesh_boundary.hpp
    TerrainOutline = 2, // Dominant terrain outer edge outline from still_boundary.hpp
    Explicit = 3,       // Caller-supplied BoundaryPoint2D polygon
};

struct ZoneWalkTriangle {
    std::uint32_t faceIndex = 0u;
    std::uint32_t faceCode = 0u;
    bool isWater = false;
    bool isQuicksand = false;
    bool isLava = false;
    double minX = 0.0;
    double maxX = 0.0;
    double minZ = 0.0;
    double maxZ = 0.0;
    double ax = 0.0;
    double ay = 0.0;
    double az = 0.0;
    double abx = 0.0;
    double aby = 0.0;
    double abz = 0.0;
    double acx = 0.0;
    double acy = 0.0;
    double acz = 0.0;
    double invDetXZ = 0.0;
    Point normal{0.0f, 1.0f, 0.0f};
    float slopeRadians = 0.0f;
    Point centroid{};
};

struct ZoneWalkSample {
    GroundSample ground{};
    bool insideBoundary = true;
    BoundaryRegion boundaryRegion = BoundaryRegion::Interior;
    float signedBoundaryDistance = 0.0f;
    bool hasTerrain = false;
    std::uint32_t terrainFace = kInvalidZoneFace;
    std::uint32_t terrainCode = 0u;
    float slopeRadians = 0.0f;
    bool hasWaterFace = false;
    std::uint32_t waterFace = kInvalidZoneFace;
    std::uint32_t waterCode = 0u;
    float waterDepth = 0.0f;
};

struct ZoneWalkSamplerOptions {
    ZoneWalkBoundaryMode boundaryMode = ZoneWalkBoundaryMode::Auto;
    std::vector<BoundaryPoint2D> explicitBoundaryPolygon;
    // PLACEHOLDER: pending PrimalPrey.exe parity (player collision hull standoff radius unverified)
    float boundaryMargin = 0.0f; // Inward standoff from boundary polygon edges (>= 0)
    // PLACEHOLDER: pending PrimalPrey.exe parity (water surface inclusion policy unverified)
    bool includeWater = true;
    std::uint32_t maxGridDimension = 128u;
    std::size_t globalTriangleCellThreshold = 512u;
};

struct ZoneWalkStats {
    std::size_t sourceTriangleCount = 0u;
    std::size_t terrainTriangleCount = 0u;
    std::size_t waterTriangleCount = 0u;
    std::size_t excludedTriangleCount = 0u;
    std::size_t globalTriangleCount = 0u;
    std::size_t gridWidth = 0u;
    std::size_t gridHeight = 0u;
    std::size_t cellLinkCount = 0u;
    std::size_t boundaryVertexCount = 0u;
    ZoneWalkBoundarySource boundarySource = ZoneWalkBoundarySource::None;
    float minX = 0.0f;
    float maxX = 0.0f;
    float minY = 0.0f;
    float maxY = 0.0f;
    float minZ = 0.0f;
    float maxZ = 0.0f;
};

struct ZonePlayerStartInfo {
    bool found = false;
    bool fromActor = false;
    std::size_t actorIndex = 0u;
    float x = 0.0f;
    float z = 0.0f;
    float yawRadians = 0.0f;
    float pitchRadians = 0.0f;
    float storedActorY = 0.0f; // Informational raw Section 5/header Y; never used for groundY
};

struct ZoneWalkOptions {
    ZoneWalkSamplerOptions sampler{};
    pp::input::WalkControllerConfig controller{};
    std::size_t playerStartIndex = 0u;
    bool autoPlaceAtPlayerStart = true;
    bool syncBoundsFromSampler = true;
};

struct ZoneWalkFrame {
    pp::input::WalkStepOutput walk{};
    CameraPose cameraPose{};
    FlyPose flyPose{};
    Point footPosition{};
    Point groundNormal{0.0f, 1.0f, 0.0f};
    float groundSlopeRadians = 0.0f;
    bool hasWater = false;
    float waterY = 0.0f;
    float waterDepth = 0.0f;
    bool swimming = false;
    bool inQuicksand = false;
    bool inLava = false;
    float quicksandHeightScale = 1.0f;
    float quicksandSinkDepth = 0.0f;
    BoundaryRegion boundaryRegion = BoundaryRegion::Interior;
    float signedBoundaryDistance = 0.0f;
    std::uint32_t terrainFace = kInvalidZoneFace;
    bool blockedByBoundary = false;
    GroundRejectReason rejectReason = GroundRejectReason::None;
    // SPlayer::vtable[26] (0x004B6AED, vt=0x005C43A0) collision bitmask, priority kind, and
    // "screens.scr:outofbounds" (5000 ms) warning emitted on terrain boundary contact.
    std::uint32_t collisionFlags = 0u;
    PlayerCollisionKind collisionKind = PlayerCollisionKind::None;
    bool outOfBoundsMessage = false;
    std::uint32_t outOfBoundsMessageDurationMs = 0u;
    const char* outOfBoundsMessageKey = nullptr;
};

namespace detail {
namespace zone_walk {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kDegToRad = kPi / 180.0;
inline constexpr double kMinDetXZ = 1.0e-12;
inline constexpr double kMinNormalLen = 1.0e-12;
inline constexpr double kMinTriangleNormalY = 1.0e-3; // Rejects >~89.94 deg vertical walls
inline constexpr double kBaryEpsilon = 1.0e-7;
inline constexpr double kHeightTieEpsilon = 1.0e-7;
inline constexpr double kExactBoundaryVerifyTol = 1.0e-4;
inline constexpr std::uint32_t kHardMaxGridDim = 256u;
// Data source: Docs/native/PARITY.md (004E8D30..004E8F5B checks code==0x07 and code==0x43;
// 0044DF01 slot-0 filter selects (code & 0x04)==0x04 incl. 0x07 and 0x26, else 0x43)
// and Docs/native/ZON-SPEC.md (archived spawn cells hit face code 7).
inline constexpr unsigned kTerrainFaceCode = 0x07u;
inline constexpr unsigned kWaterFaceCode = 0x43u;
// Exact PrimalPrey.exe SMap::QuerySurfaces table at 0x005ED5FC = [0x04, 0x43, 0x01, 0x08]:
// bit 0x08 marks quicksand surface faces (e.g. 0x5B and 0x6F in cretaceous13/24.zon).
inline constexpr unsigned kQuicksandFaceCodeBit = 0x08u;

template <typename T>
constexpr T minVal(T a, T b) noexcept {
    return (b < a) ? b : a;
}

template <typename T>
constexpr T maxVal(T a, T b) noexcept {
    return (a < b) ? b : a;
}

inline double clampD(double value, double lo, double hi) noexcept {
    if (value < lo) {
        return lo;
    }
    if (value > hi) {
        return hi;
    }
    return value;
}

inline float normalizeZeroF(float value) noexcept {
    return value == 0.0f ? 0.0f : value;
}

inline float safeNarrowF(double value) noexcept {
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    constexpr double kMaxF = static_cast<double>((std::numeric_limits<float>::max)());
    if (value > kMaxF) {
        return (std::numeric_limits<float>::max)();
    }
    if (value < -kMaxF) {
        return -(std::numeric_limits<float>::max)();
    }
    return normalizeZeroF(static_cast<float>(value));
}

inline bool isValidBoundaryMode(ZoneWalkBoundaryMode mode) noexcept {
    return mode == ZoneWalkBoundaryMode::Auto ||
           mode == ZoneWalkBoundaryMode::Explicit ||
           mode == ZoneWalkBoundaryMode::None;
}

// Fast double-precision boundary polygon evaluator backed by exact Shewchuk
// pp::BoundaryZonePolygon near edges, vertices, and inset margins.
class FastBoundaryPolygon {
public:
    struct Edge {
        double ax = 0.0;
        double az = 0.0;
        double bx = 0.0;
        double bz = 0.0;
        double dx = 0.0;
        double dz = 0.0;
        double len = 0.0;
        double invLenSq = 0.0;
        double minX = 0.0;
        double maxX = 0.0;
        double minZ = 0.0;
        double maxZ = 0.0;
    };

    struct Eval {
        bool insidePlayable = true;
        BoundaryRegion region = BoundaryRegion::Interior;
        double signedDistance = 0.0;
    };

    explicit FastBoundaryPolygon(std::vector<BoundaryPoint2D> vertices)
        : exact_(std::move(vertices)) {
        const auto& verts = exact_.vertices();
        const std::size_t n = verts.size();
        edges_.reserve(n);
        minX_ = maxX_ = static_cast<double>(verts[0].x);
        minZ_ = maxZ_ = static_cast<double>(verts[0].y);

        for (std::size_t i = 0u; i < n; ++i) {
            const std::size_t j = (i + 1u == n) ? 0u : (i + 1u);
            const double ax = static_cast<double>(verts[i].x);
            const double az = static_cast<double>(verts[i].y);
            const double bx = static_cast<double>(verts[j].x);
            const double bz = static_cast<double>(verts[j].y);
            const double dx = bx - ax;
            const double dz = bz - az;
            const double lenSq = dx * dx + dz * dz;
            const double len = std::sqrt(lenSq);
            const double eMinX = minVal(ax, bx);
            const double eMaxX = maxVal(ax, bx);
            const double eMinZ = minVal(az, bz);
            const double eMaxZ = maxVal(az, bz);
            minX_ = minVal(minX_, eMinX);
            maxX_ = maxVal(maxX_, eMaxX);
            minZ_ = minVal(minZ_, eMinZ);
            maxZ_ = maxVal(maxZ_, eMaxZ);
            edges_.push_back(Edge{
                ax,
                az,
                bx,
                bz,
                dx,
                dz,
                len,
                (lenSq > 0.0) ? (1.0 / lenSq) : 0.0,
                eMinX,
                eMaxX,
                eMinZ,
                eMaxZ,
            });
        }
    }

    const BoundaryZonePolygon& exactPolygon() const noexcept { return exact_; }
    double minX() const noexcept { return minX_; }
    double maxX() const noexcept { return maxX_; }
    double minZ() const noexcept { return minZ_; }
    double maxZ() const noexcept { return maxZ_; }

    Eval evaluate(float x, float z, double requiredMargin, bool computeExactDistance) const noexcept {
        if (!std::isfinite(x) || !std::isfinite(z)) {
            return Eval{false, BoundaryRegion::Exterior, -std::numeric_limits<double>::infinity()};
        }
        const double px = static_cast<double>(x);
        const double pz = static_cast<double>(z);

        // Conservative outer AABB reject: any point inside the polygon at distance >= margin
        // from all edges must lie inside [minX + margin, maxX - margin] x [minZ + margin, maxZ - margin].
        if (!computeExactDistance) {
            if (px < minX_ + requiredMargin - kExactBoundaryVerifyTol ||
                px > maxX_ - requiredMargin + kExactBoundaryVerifyTol ||
                pz < minZ_ + requiredMargin - kExactBoundaryVerifyTol ||
                pz > maxZ_ - requiredMargin + kExactBoundaryVerifyTol) {
                return Eval{false, BoundaryRegion::Exterior, -1.0};
            }
        }

        const double checkRadius = requiredMargin + kExactBoundaryVerifyTol;
        const double checkRadiusSq = checkRadius * checkRadius;
        const bool checkWinding = (px >= minX_ && px <= maxX_ && pz >= minZ_ && pz <= maxZ_);

        std::int64_t winding = 0;
        double minDistSq = std::numeric_limits<double>::infinity();
        bool nearBoundary = false;

        for (const Edge& e : edges_) {
            if (checkWinding) {
                if (e.az <= pz) {
                    if (e.bz > pz) {
                        const double cross = e.dx * (pz - e.az) - e.dz * (px - e.ax);
                        if (cross > 0.0) {
                            ++winding;
                        }
                        if (std::abs(cross) <= kExactBoundaryVerifyTol * e.len) {
                            nearBoundary = true;
                        }
                    }
                } else {
                    if (e.bz <= pz) {
                        const double cross = e.dx * (pz - e.az) - e.dz * (px - e.ax);
                        if (cross < 0.0) {
                            --winding;
                        }
                        if (std::abs(cross) <= kExactBoundaryVerifyTol * e.len) {
                            nearBoundary = true;
                        }
                    }
                }
            }

            double bdx = 0.0;
            if (px < e.minX) {
                bdx = e.minX - px;
            } else if (px > e.maxX) {
                bdx = px - e.maxX;
            }
            double bdz = 0.0;
            if (pz < e.minZ) {
                bdz = e.minZ - pz;
            } else if (pz > e.maxZ) {
                bdz = pz - e.maxZ;
            }
            const double boxDistSq = bdx * bdx + bdz * bdz;

            if (computeExactDistance) {
                if (boxDistSq >= minDistSq) {
                    continue;
                }
            } else {
                if (boxDistSq > checkRadiusSq) {
                    continue;
                }
            }

            const double rx = px - e.ax;
            const double rz = pz - e.az;
            double t = (rx * e.dx + rz * e.dz) * e.invLenSq;
            if (t < 0.0) {
                t = 0.0;
            } else if (t > 1.0) {
                t = 1.0;
            }
            const double cx = e.ax + t * e.dx;
            const double cz = e.az + t * e.dz;
            const double d2 = (px - cx) * (px - cx) + (pz - cz) * (pz - cz);
            if (d2 < minDistSq) {
                minDistSq = d2;
            }
        }

        const double dist = std::isfinite(minDistSq)
                                ? std::sqrt(minDistSq)
                                : std::numeric_limits<double>::infinity();
        const bool needShewchuk =
            nearBoundary ||
            dist <= kExactBoundaryVerifyTol ||
            (requiredMargin > 0.0 && std::abs(dist - requiredMargin) <= kExactBoundaryVerifyTol);

        if (needShewchuk) {
            const BoundaryDistanceSample ds = exact_.measureDistance(BoundaryPoint2D{x, z});
            const double sd = static_cast<double>(ds.signedDistance);
            const bool insidePlayable = (requiredMargin > 0.0)
                                            ? (ds.region == BoundaryRegion::Interior && sd >= requiredMargin)
                                            : (ds.region != BoundaryRegion::Exterior);
            return Eval{insidePlayable, ds.region, sd};
        }

        const bool inside = checkWinding && (winding != 0);
        const BoundaryRegion region = inside ? BoundaryRegion::Interior : BoundaryRegion::Exterior;
        const double signedDist = inside ? dist : -dist;
        const bool insidePlayable =
            inside && (requiredMargin <= 0.0 || dist >= requiredMargin);
        return Eval{insidePlayable, region, signedDist};
    }

private:
    BoundaryZonePolygon exact_;
    std::vector<Edge> edges_;
    double minX_ = 0.0;
    double maxX_ = 0.0;
    double minZ_ = 0.0;
    double maxZ_ = 0.0;
};

struct SurfaceCandidate {
    bool hasStrict = false;
    double strictY = 0.0;
    std::uint32_t strictTriIndex = 0u;

    bool hasBorder = false;
    double borderMargin = -1.0;
    double borderY = 0.0;
    std::uint32_t borderTriIndex = 0u;

    void consider(std::uint32_t triIndex,
                  const ZoneWalkTriangle& tri,
                  const std::vector<ZoneWalkTriangle>& allTris,
                  bool isStrict,
                  double minBary,
                  double y) noexcept {
        if (isStrict) {
            if (!hasStrict) {
                hasStrict = true;
                strictY = y;
                strictTriIndex = triIndex;
                return;
            }
            if (y > strictY + kHeightTieEpsilon) {
                strictY = y;
                strictTriIndex = triIndex;
                return;
            }
            if (std::abs(y - strictY) <= kHeightTieEpsilon) {
                const ZoneWalkTriangle& cur = allTris[strictTriIndex];
                if (tri.normal.y > cur.normal.y + 1.0e-6f ||
                    (std::abs(tri.normal.y - cur.normal.y) <= 1.0e-6f &&
                     tri.faceIndex < cur.faceIndex)) {
                    strictY = y;
                    strictTriIndex = triIndex;
                }
            }
            return;
        }

        if (hasStrict) {
            return;
        }
        if (!hasBorder) {
            hasBorder = true;
            borderMargin = minBary;
            borderY = y;
            borderTriIndex = triIndex;
            return;
        }
        if (minBary > borderMargin + 1.0e-12) {
            borderMargin = minBary;
            borderY = y;
            borderTriIndex = triIndex;
            return;
        }
        if (std::abs(minBary - borderMargin) <= 1.0e-12) {
            if (y > borderY + kHeightTieEpsilon) {
                borderY = y;
                borderTriIndex = triIndex;
            } else if (std::abs(y - borderY) <= kHeightTieEpsilon &&
                       tri.faceIndex < allTris[borderTriIndex].faceIndex) {
                borderY = y;
                borderTriIndex = triIndex;
            }
        }
    }

    bool valid() const noexcept { return hasStrict || hasBorder; }
    double y() const noexcept { return hasStrict ? strictY : borderY; }
    std::uint32_t triIndex() const noexcept { return hasStrict ? strictTriIndex : borderTriIndex; }
};

inline void testTriangleAt(double qx,
                           double qz,
                           std::uint32_t triIndex,
                           const std::vector<ZoneWalkTriangle>& allTris,
                           SurfaceCandidate& terrainBest,
                           SurfaceCandidate& waterBest,
                           SurfaceCandidate& quicksandBest) noexcept {
    const ZoneWalkTriangle& t = allTris[triIndex];
    if (qx < t.minX || qx > t.maxX || qz < t.minZ || qz > t.maxZ) {
        return;
    }

    const double px = qx - t.ax;
    const double pz = qz - t.az;
    const double u = (px * t.acz - pz * t.acx) * t.invDetXZ;
    const double v = (pz * t.abx - px * t.abz) * t.invDetXZ;
    const double w = 1.0 - u - v;
    const double minBary = minVal(u, minVal(v, w));
    if (!std::isfinite(minBary) || minBary < -kBaryEpsilon) {
        return;
    }

    const bool isStrict = (minBary >= 0.0);
    double y = 0.0;
    if (isStrict) {
        y = t.ay + u * t.aby + v * t.acy;
    } else {
        double uc = clampD(u, 0.0, 1.0);
        double vc = clampD(v, 0.0, 1.0);
        const double uvSum = uc + vc;
        if (uvSum > 1.0) {
            const double invSum = 1.0 / uvSum;
            uc *= invSum;
            vc *= invSum;
        }
        y = t.ay + uc * t.aby + vc * t.acy;
    }
    if (!std::isfinite(y)) {
        return;
    }

    if (t.isWater) {
        waterBest.consider(triIndex, t, allTris, isStrict, minBary, y);
    } else if (t.isQuicksand) {
        quicksandBest.consider(triIndex, t, allTris, isStrict, minBary, y);
    } else {
        terrainBest.consider(triIndex, t, allTris, isStrict, minBary, y);
    }
}

} // namespace zone_walk
} // namespace detail

// Resolves a ZoneMap PlayerStart into raw XZ coordinates and wrapped yaw radians.
// Ignores stored actor Y for ground height (storedActorY is returned for diagnostics only).
// Data source: Native/core/zone.cpp ZoneMap::playerStarts() and Docs/native/ZON-SPEC.md
// ("Spawn and axes" / "PlayerStart construction": 00478EBE substring match, 00478F20 zero Y,
// 00478F3F + 005C2920 = 180/pi for actor.fields[1]; archived maps have fields[1] == 0).
inline ZonePlayerStartInfo resolveZonePlayerStart(const ZoneMap& map,
                                                  std::size_t startIndex = 0u) {
    ZonePlayerStartInfo info{};
    const auto starts = map.playerStarts();
    if (startIndex < starts.size()) {
        const ZoneMap::PlayerStart& ps = starts[startIndex];
        if (!std::isfinite(ps.position.x) || !std::isfinite(ps.position.z) ||
            !std::isfinite(ps.angles.y)) {
            throw std::runtime_error("zone PlayerStart contains non-finite coordinates or yaw");
        }
        info.found = true;
        info.fromActor = true;
        info.actorIndex = ps.actorIndex;
        info.x = detail::zone_walk::normalizeZeroF(ps.position.x);
        info.z = detail::zone_walk::normalizeZeroF(ps.position.z);
        // PLACEHOLDER: pending PrimalPrey.exe parity (yaw sign/zero-axis vs live camera unverified; Docs/native/PARITY.md initial_yaw_verified=0)
        info.yawRadians = wrapFlyYaw(
            static_cast<float>(static_cast<double>(ps.angles.y) * detail::zone_walk::kDegToRad));
        // PLACEHOLDER: pending PrimalPrey.exe parity (spawn pitch assumed level)
        info.pitchRadians = 0.0f;
        if (ps.actorIndex < map.actors.size() &&
            std::isfinite(map.actors[ps.actorIndex].position.y)) {
            info.storedActorY = detail::zone_walk::normalizeZeroF(map.actors[ps.actorIndex].position.y);
        }
        return info;
    }

    if (startIndex == 0u && map.header.scale > 0.0f &&
        map.header.width > 0u && map.header.height > 0u) {
        const Point headerStart = map.header.terrainStart();
        if (std::isfinite(headerStart.x) && std::isfinite(headerStart.z)) {
            info.found = true;
            info.fromActor = false;
            info.x = detail::zone_walk::normalizeZeroF(headerStart.x);
            info.z = detail::zone_walk::normalizeZeroF(headerStart.z);
            // PLACEHOLDER: pending PrimalPrey.exe parity (header fallback orientation assumed zero)
            info.yawRadians = 0.0f;
            info.pitchRadians = 0.0f;
            if (std::isfinite(headerStart.y)) {
                info.storedActorY = detail::zone_walk::normalizeZeroF(headerStart.y);
            }
        }
    }
    return info;
}

// Reusable spatial sampler for parsed ZoneMap terrain/water triangles and boundary polygon.
// Directly callable as `GroundSample sample = sampler(x, z);` for pp::placeGroundWalk,
// pp::stepGroundWalk, pp::input::stepWalk, and pp::input::WalkController.
class ZoneWalkSampler {
public:
    ZoneWalkSampler() noexcept = default;

    static ZoneWalkSampler build(const ZoneMap& map,
                                 const ZoneWalkSamplerOptions& options = ZoneWalkSamplerOptions{}) {
        if (!detail::zone_walk::isValidBoundaryMode(options.boundaryMode)) {
            throw std::invalid_argument("invalid ZoneWalkBoundaryMode");
        }
        if (!std::isfinite(options.boundaryMargin) || options.boundaryMargin < 0.0f) {
            throw std::invalid_argument("ZoneWalkSamplerOptions::boundaryMargin must be finite and >= 0");
        }
        if (options.boundaryMode == ZoneWalkBoundaryMode::Explicit &&
            options.explicitBoundaryPolygon.empty()) {
            throw std::invalid_argument(
                "ZoneWalkBoundaryMode::Explicit requires a non-empty explicitBoundaryPolygon");
        }
        if (map.triangles.size() >
            static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)())) {
            throw std::runtime_error("zone triangle count exceeds uint32_t range");
        }

        ZoneWalkSampler sampler;
        sampler.boundaryMargin_ = static_cast<double>(options.boundaryMargin);
        sampler.stats_.sourceTriangleCount = map.triangles.size();

        // 1. Validate vertex references/finiteness and compute Y extent for boundary extraction.
        double meshMinY = std::numeric_limits<double>::infinity();
        double meshMaxY = -std::numeric_limits<double>::infinity();
        for (const auto& tri : map.triangles) {
            for (unsigned vIdx : tri.vertices) {
                if (vIdx >= map.vertices.size()) {
                    throw std::runtime_error("zone triangle vertex index out of range");
                }
                const Point& p = map.vertices[vIdx].position;
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                    throw std::runtime_error("zone contains non-finite vertex position");
                }
                meshMinY = detail::zone_walk::minVal(meshMinY, static_cast<double>(p.y));
                meshMaxY = detail::zone_walk::maxVal(meshMaxY, static_cast<double>(p.y));
            }
        }

        // 2. Resolve boundary polygon and any confirmed perimeter wall faces to exclude.
        std::vector<bool> excludedWallMask(map.triangles.size(), false);
        if (options.boundaryMode == ZoneWalkBoundaryMode::Explicit ||
            (options.boundaryMode == ZoneWalkBoundaryMode::Auto &&
             !options.explicitBoundaryPolygon.empty())) {
            sampler.boundary_.emplace(options.explicitBoundaryPolygon);
            sampler.boundarySource_ = ZoneWalkBoundarySource::Explicit;
        } else if (options.boundaryMode == ZoneWalkBoundaryMode::Auto) {
            if (map.triangles.empty()) {
                throw std::runtime_error("cannot auto-extract boundary polygon from empty ZoneMap");
            }
            const bool hasVerticalSpan =
                std::isfinite(meshMinY) && std::isfinite(meshMaxY) && (meshMaxY > meshMinY);
            if (hasVerticalSpan) {
                auto outcome = detail::mesh_boundary::tryExtractMeshBoundaryDetailed(map);
                if (outcome.status == detail::mesh_boundary::MeshBoundaryExtractStatus::Extracted) {
                    for (const auto& wf : outcome.detailed.wallFaces) {
                        if (wf.faceIndex < excludedWallMask.size()) {
                            excludedWallMask[wf.faceIndex] = true;
                        }
                    }
                    sampler.boundary_.emplace(std::move(outcome.detailed.boundary.polygon));
                    sampler.boundarySource_ = ZoneWalkBoundarySource::MeshWallLoop;
                } else if (outcome.status ==
                           detail::mesh_boundary::MeshBoundaryExtractStatus::MissingClosedLoop) {
                    for (const auto& wf : outcome.measuredWallFaces) {
                        if (wf.faceIndex < excludedWallMask.size()) {
                            excludedWallMask[wf.faceIndex] = true;
                        }
                    }
                    auto stillEst =
                        detail::still_boundary::estimateStillBoundaryFallbackWithFraming(map);
                    sampler.boundary_.emplace(std::move(stillEst.boundary.polygon));
                    sampler.boundarySource_ = ZoneWalkBoundarySource::TerrainOutline;
                } else {
                    throw std::runtime_error(outcome.errorMessage);
                }
            } else {
                // Completely flat synthetic terrain mesh (ySpan == 0): trace outer terrain outline.
                auto stillEst =
                    detail::still_boundary::estimateStillBoundaryFallbackWithFraming(map);
                sampler.boundary_.emplace(std::move(stillEst.boundary.polygon));
                sampler.boundarySource_ = ZoneWalkBoundarySource::TerrainOutline;
            }
        }

        if (sampler.boundary_.has_value()) {
            sampler.stats_.boundaryVertexCount = sampler.boundary_->exactPolygon().vertices().size();
            sampler.stats_.boundarySource = sampler.boundarySource_;
        }

        // 3. Classify and precompute terrain and water triangles.
        // When Section 23 carries SMAP terrain (0x07) / water (0x43) face codes, honor them
        // authoritatively so classification matches ZoneMap::surfaces (and avoids misclassifying
        // non-0x07 rendered faces such as water-elevation overlays as walkable terrain).
        const detail::mesh_boundary::ZoneMaterialMetadata matMeta =
            detail::mesh_boundary::classifyZoneMaterials(map);
        bool hasSurfaceFaceCodes = false;
        for (const auto& tri : map.triangles) {
            if (tri.code == detail::zone_walk::kTerrainFaceCode ||
                tri.code == detail::zone_walk::kWaterFaceCode) {
                hasSurfaceFaceCodes = true;
                break;
            }
        }
        sampler.triangles_.reserve(map.triangles.size());
        std::vector<std::uint32_t> faceToTriIdx(map.triangles.size(), kInvalidZoneFace);

        double minX = std::numeric_limits<double>::infinity();
        double maxX = -std::numeric_limits<double>::infinity();
        double minY = std::numeric_limits<double>::infinity();
        double maxY = -std::numeric_limits<double>::infinity();
        double minZ = std::numeric_limits<double>::infinity();
        double maxZ = -std::numeric_limits<double>::infinity();

        for (std::size_t f = 0u; f < map.triangles.size(); ++f) {
            if (excludedWallMask[f]) {
                ++sampler.stats_.excludedTriangleCount;
                continue;
            }
            const auto& tri = map.triangles[f];
            const detail::mesh_boundary::FaceMaterialInfo fm =
                detail::mesh_boundary::classifyFaceMaterial(tri, matMeta);

            bool isWater = false;
            bool isQuicksandCode = false;
            if (hasSurfaceFaceCodes) {
                // Exact PrimalPrey.exe 0x005ED5FC surface query table:
                // 0x07 = terrain, 0x43 = water, bit 0x08 (0x5B / 0x6F) = quicksand surface.
                if (tri.code == detail::zone_walk::kTerrainFaceCode) {
                    isWater = false;
                } else if (tri.code == detail::zone_walk::kWaterFaceCode) {
                    isWater = true;
                } else if ((tri.code & detail::zone_walk::kQuicksandFaceCodeBit) != 0u) {
                    isWater = false;
                    isQuicksandCode = true;
                } else {
                    ++sampler.stats_.excludedTriangleCount;
                    continue;
                }
                if (isWater && !options.includeWater) {
                    ++sampler.stats_.excludedTriangleCount;
                    continue;
                }
            } else {
                if (fm.isNonRenderedCode || fm.allTransparentTex) {
                    ++sampler.stats_.excludedTriangleCount;
                    continue;
                }

                isWater = fm.isWaterSurface;
                if (isWater && !options.includeWater) {
                    ++sampler.stats_.excludedTriangleCount;
                    continue;
                }
                if (!isWater && (fm.anyLiquidTex || (fm.anyTransparentTex && !fm.hasSolidTex))) {
                    ++sampler.stats_.excludedTriangleCount;
                    continue;
                }
            }

            const Point& pa = map.vertices[tri.vertices[0]].position;
            const Point& pb = map.vertices[tri.vertices[1]].position;
            const Point& pc = map.vertices[tri.vertices[2]].position;

            const double ax = static_cast<double>(pa.x);
            const double ay = static_cast<double>(pa.y);
            const double az = static_cast<double>(pa.z);
            const double bx = static_cast<double>(pb.x);
            const double by = static_cast<double>(pb.y);
            const double bz = static_cast<double>(pb.z);
            const double cx = static_cast<double>(pc.x);
            const double cy = static_cast<double>(pc.y);
            const double cz = static_cast<double>(pc.z);

            const double abx = bx - ax;
            const double aby = by - ay;
            const double abz = bz - az;
            const double acx = cx - ax;
            const double acy = cy - ay;
            const double acz = cz - az;

            const double detXZ = abx * acz - acx * abz;
            if (!std::isfinite(detXZ) || std::abs(detXZ) <= detail::zone_walk::kMinDetXZ) {
                ++sampler.stats_.excludedTriangleCount;
                continue;
            }

            double nx = aby * acz - abz * acy;
            double ny = abz * acx - abx * acz;
            double nz = abx * acy - aby * acx;
            const double nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (!std::isfinite(nLen) || nLen <= detail::zone_walk::kMinNormalLen) {
                ++sampler.stats_.excludedTriangleCount;
                continue;
            }
            if (ny < 0.0) {
                nx = -nx;
                ny = -ny;
                nz = -nz;
            }
            const double unx = nx / nLen;
            const double uny = ny / nLen;
            const double unz = nz / nLen;
            if (!std::isfinite(uny) || uny <= detail::zone_walk::kMinTriangleNormalY) {
                ++sampler.stats_.excludedTriangleCount;
                continue;
            }

            // Steep transparent overlay faces without solid backing are non-terrain walls
            // when explicit SMAP terrain/water face codes are absent.
            // PLACEHOLDER: pending PrimalPrey.exe parity
            if (!hasSurfaceFaceCodes && !isWater && fm.anyTransparentTex && uny < 0.70) {
                ++sampler.stats_.excludedTriangleCount;
                continue;
            }

            const double tMinX = detail::zone_walk::minVal(ax, detail::zone_walk::minVal(bx, cx));
            const double tMaxX = detail::zone_walk::maxVal(ax, detail::zone_walk::maxVal(bx, cx));
            const double tMinY = detail::zone_walk::minVal(ay, detail::zone_walk::minVal(by, cy));
            const double tMaxY = detail::zone_walk::maxVal(ay, detail::zone_walk::maxVal(by, cy));
            const double tMinZ = detail::zone_walk::minVal(az, detail::zone_walk::minVal(bz, cz));
            const double tMaxZ = detail::zone_walk::maxVal(az, detail::zone_walk::maxVal(bz, cz));
            const double extent = detail::zone_walk::maxVal(tMaxX - tMinX, tMaxZ - tMinZ);
            const double pad = detail::zone_walk::maxVal(1.0e-5 * extent, 1.0e-6);

            ZoneWalkTriangle rec{};
            rec.faceIndex = static_cast<std::uint32_t>(f);
            rec.faceCode = static_cast<std::uint32_t>(tri.code);
            rec.isWater = isWater;
            rec.isQuicksand = !isWater && (isQuicksandCode || fm.anyQuicksandTex);
            rec.isLava = !isWater && fm.anyLavaTex;
            rec.minX = tMinX - pad;
            rec.maxX = tMaxX + pad;
            rec.minZ = tMinZ - pad;
            rec.maxZ = tMaxZ + pad;
            rec.ax = ax;
            rec.ay = ay;
            rec.az = az;
            rec.abx = abx;
            rec.aby = aby;
            rec.abz = abz;
            rec.acx = acx;
            rec.acy = acy;
            rec.acz = acz;
            rec.invDetXZ = 1.0 / detXZ;
            rec.normal = Point{
                detail::zone_walk::normalizeZeroF(static_cast<float>(unx)),
                detail::zone_walk::normalizeZeroF(static_cast<float>(uny)),
                detail::zone_walk::normalizeZeroF(static_cast<float>(unz)),
            };
            rec.slopeRadians = detail::zone_walk::normalizeZeroF(
                static_cast<float>(std::acos(detail::zone_walk::clampD(uny, -1.0, 1.0))));
            rec.centroid = Point{
                detail::zone_walk::safeNarrowF((ax + bx + cx) / 3.0),
                detail::zone_walk::safeNarrowF((ay + by + cy) / 3.0),
                detail::zone_walk::safeNarrowF((az + bz + cz) / 3.0),
            };

            minX = detail::zone_walk::minVal(minX, tMinX);
            maxX = detail::zone_walk::maxVal(maxX, tMaxX);
            minY = detail::zone_walk::minVal(minY, tMinY);
            maxY = detail::zone_walk::maxVal(maxY, tMaxY);
            minZ = detail::zone_walk::minVal(minZ, tMinZ);
            maxZ = detail::zone_walk::maxVal(maxZ, tMaxZ);

            if (isWater) {
                ++sampler.stats_.waterTriangleCount;
            } else {
                ++sampler.stats_.terrainTriangleCount;
            }
            faceToTriIdx[f] = static_cast<std::uint32_t>(sampler.triangles_.size());
            sampler.triangles_.push_back(rec);
        }

        if (sampler.triangles_.empty()) {
            return sampler;
        }

        sampler.stats_.minX = detail::zone_walk::safeNarrowF(minX);
        sampler.stats_.maxX = detail::zone_walk::safeNarrowF(maxX);
        sampler.stats_.minY = detail::zone_walk::safeNarrowF(minY);
        sampler.stats_.maxY = detail::zone_walk::safeNarrowF(maxY);
        sampler.stats_.minZ = detail::zone_walk::safeNarrowF(minZ);
        sampler.stats_.maxZ = detail::zone_walk::safeNarrowF(maxZ);

        // 4. Build adaptive CSR 2D uniform spatial grid (with global list for oversized triangles).
        const double spanX = maxX - minX;
        const double spanZ = maxZ - minZ;
        const double gridPad = detail::zone_walk::maxVal(
            1.0e-5 * detail::zone_walk::maxVal(spanX, spanZ), 1.0e-4);
        sampler.gridMinX_ = minX - gridPad;
        sampler.gridMaxX_ = maxX + gridPad;
        sampler.gridMinZ_ = minZ - gridPad;
        sampler.gridMaxZ_ = maxZ + gridPad;

        const double paddedSpanX = sampler.gridMaxX_ - sampler.gridMinX_;
        const double paddedSpanZ = sampler.gridMaxZ_ - sampler.gridMinZ_;

        const std::uint32_t maxDim = detail::zone_walk::minVal(
            detail::zone_walk::maxVal(options.maxGridDimension, 1u),
            detail::zone_walk::kHardMaxGridDim);
        const double maxCellsD = static_cast<double>(maxDim) * static_cast<double>(maxDim);
        const double targetCells = detail::zone_walk::clampD(
            static_cast<double>(sampler.triangles_.size()) * 0.25, 1.0, maxCellsD);
        const double aspect = (paddedSpanZ > 0.0)
                                  ? detail::zone_walk::clampD(paddedSpanX / paddedSpanZ, 1.0 / 64.0, 64.0)
                                  : 1.0;

        const std::size_t gw = static_cast<std::size_t>(detail::zone_walk::clampD(
            std::round(std::sqrt(targetCells * aspect)), 1.0, static_cast<double>(maxDim)));
        const std::size_t gh = static_cast<std::size_t>(detail::zone_walk::clampD(
            std::round(std::sqrt(targetCells / aspect)), 1.0, static_cast<double>(maxDim)));

        sampler.gridWidth_ = gw;
        sampler.gridHeight_ = gh;
        sampler.invCellSizeX_ = (paddedSpanX > 0.0) ? (static_cast<double>(gw) / paddedSpanX) : 0.0;
        sampler.invCellSizeZ_ = (paddedSpanZ > 0.0) ? (static_cast<double>(gh) / paddedSpanZ) : 0.0;

        const std::size_t cellCount = gw * gh;
        const std::size_t globalThreshold = detail::zone_walk::maxVal<std::size_t>(
            options.globalTriangleCellThreshold, 1u);

        auto cellRangeX = [&](double lo, double hi, std::size_t& out0, std::size_t& out1) noexcept {
            const double gx0 = (lo - sampler.gridMinX_) * sampler.invCellSizeX_;
            const double gx1 = (hi - sampler.gridMinX_) * sampler.invCellSizeX_;
            out0 = static_cast<std::size_t>(
                detail::zone_walk::clampD(std::floor(gx0), 0.0, static_cast<double>(gw - 1u)));
            out1 = static_cast<std::size_t>(
                detail::zone_walk::clampD(std::floor(gx1), 0.0, static_cast<double>(gw - 1u)));
        };
        auto cellRangeZ = [&](double lo, double hi, std::size_t& out0, std::size_t& out1) noexcept {
            const double gz0 = (lo - sampler.gridMinZ_) * sampler.invCellSizeZ_;
            const double gz1 = (hi - sampler.gridMinZ_) * sampler.invCellSizeZ_;
            out0 = static_cast<std::size_t>(
                detail::zone_walk::clampD(std::floor(gz0), 0.0, static_cast<double>(gh - 1u)));
            out1 = static_cast<std::size_t>(
                detail::zone_walk::clampD(std::floor(gz1), 0.0, static_cast<double>(gh - 1u)));
        };

        std::vector<std::uint32_t> cellCounts(cellCount, 0u);
        std::vector<bool> isGlobal(sampler.triangles_.size(), false);
        std::size_t totalLinks = 0u;

        for (std::size_t i = 0u; i < sampler.triangles_.size(); ++i) {
            const ZoneWalkTriangle& t = sampler.triangles_[i];
            std::size_t x0 = 0u, x1 = 0u, z0 = 0u, z1 = 0u;
            cellRangeX(t.minX, t.maxX, x0, x1);
            cellRangeZ(t.minZ, t.maxZ, z0, z1);
            const std::size_t spanCells = (x1 - x0 + 1u) * (z1 - z0 + 1u);
            if (spanCells > globalThreshold) {
                isGlobal[i] = true;
                sampler.globalTriIndices_.push_back(static_cast<std::uint32_t>(i));
                continue;
            }
            for (std::size_t cz = z0; cz <= z1; ++cz) {
                const std::size_t row = cz * gw;
                for (std::size_t cx = x0; cx <= x1; ++cx) {
                    ++cellCounts[row + cx];
                }
            }
            totalLinks += spanCells;
        }

        sampler.cellOffsets_.assign(cellCount + 1u, 0u);
        for (std::size_t c = 0u; c < cellCount; ++c) {
            sampler.cellOffsets_[c + 1u] = sampler.cellOffsets_[c] + cellCounts[c];
        }
        sampler.cellTriIndices_.resize(totalLinks);
        std::vector<std::uint32_t> writePos = sampler.cellOffsets_;

        for (std::size_t i = 0u; i < sampler.triangles_.size(); ++i) {
            if (isGlobal[i]) {
                continue;
            }
            const ZoneWalkTriangle& t = sampler.triangles_[i];
            std::size_t x0 = 0u, x1 = 0u, z0 = 0u, z1 = 0u;
            cellRangeX(t.minX, t.maxX, x0, x1);
            cellRangeZ(t.minZ, t.maxZ, z0, z1);
            for (std::size_t cz = z0; cz <= z1; ++cz) {
                const std::size_t row = cz * gw;
                for (std::size_t cx = x0; cx <= x1; ++cx) {
                    sampler.cellTriIndices_[writePos[row + cx]++] = static_cast<std::uint32_t>(i);
                }
            }
        }

        sampler.stats_.gridWidth = gw;
        sampler.stats_.gridHeight = gh;
        sampler.stats_.cellLinkCount = totalLinks;
        sampler.stats_.globalTriangleCount = sampler.globalTriIndices_.size();

        // 5. Mirror populated Section 18 spatial cells (when present) into a flat CSR index
        //    so in-grid sampling evaluates the exact same cell face set as ZoneMap::surfaces.
        const bool hasSection18Dims =
            map.header.width > 0u &&
            map.header.height > 0u &&
            std::isfinite(map.header.scale) &&
            map.header.scale > 0.0f &&
            map.header.origin.x == 0.0f &&
            map.header.origin.z == 0.0f &&
            static_cast<std::size_t>(map.header.width) <=
                (std::numeric_limits<std::size_t>::max)() / static_cast<std::size_t>(map.header.height) &&
            map.cells.size() ==
                static_cast<std::size_t>(map.header.width) * static_cast<std::size_t>(map.header.height);
        if (hasSection18Dims) {
            bool validSection18 = true;
            std::size_t section18Links = 0u;
            for (const auto& cell : map.cells) {
                for (unsigned faceId : cell) {
                    if (faceId >= map.triangles.size()) {
                        validSection18 = false;
                        break;
                    }
                    if (faceToTriIdx[faceId] != kInvalidZoneFace) {
                        ++section18Links;
                    }
                }
                if (!validSection18) {
                    break;
                }
            }
            if (validSection18 && section18Links > 0u &&
                section18Links <= static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)())) {
                sampler.section18Width_ = static_cast<std::size_t>(map.header.width);
                sampler.section18Height_ = static_cast<std::size_t>(map.header.height);
                sampler.section18Scale_ = static_cast<double>(map.header.scale);
                sampler.section18Offsets_.assign(map.cells.size() + 1u, 0u);
                sampler.section18TriIndices_.reserve(section18Links);
                for (std::size_t c = 0u; c < map.cells.size(); ++c) {
                    for (unsigned faceId : map.cells[c]) {
                        const std::uint32_t triIdx = faceToTriIdx[faceId];
                        if (triIdx != kInvalidZoneFace) {
                            sampler.section18TriIndices_.push_back(triIdx);
                        }
                    }
                    sampler.section18Offsets_[c + 1u] =
                        static_cast<std::uint32_t>(sampler.section18TriIndices_.size());
                }
                sampler.useSection18Grid_ = true;
            }
        }

        return sampler;
    }

    GroundSample operator()(float x, float z) const noexcept {
        return sample(x, z);
    }

    GroundSample sample(float x, float z) const noexcept {
        return queryImpl(x, z, true, false).ground;
    }

    GroundSample sample(float x, float z, bool& outInsideBoundary) const noexcept {
        const ZoneWalkSample res = queryImpl(x, z, true, false);
        outInsideBoundary = res.insideBoundary;
        return res.ground;
    }

    ZoneWalkSample sampleDetailed(float x, float z) const noexcept {
        return queryImpl(x, z, true, true);
    }

    ZoneWalkSample sampleRaw(float x, float z) const noexcept {
        return queryImpl(x, z, false, true);
    }

    bool hasBoundaryPolygon() const noexcept {
        return boundary_.has_value();
    }

    ZoneWalkBoundarySource boundarySource() const noexcept {
        return boundarySource_;
    }

    const BoundaryZonePolygon* boundaryPolygon() const noexcept {
        return boundary_.has_value() ? &boundary_->exactPolygon() : nullptr;
    }

    float boundaryMargin() const noexcept {
        return detail::zone_walk::safeNarrowF(boundaryMargin_);
    }

    bool isInsidePlayableBoundary(float x, float z) const noexcept {
        if (!std::isfinite(x) || !std::isfinite(z)) {
            return false;
        }
        if (!boundary_.has_value()) {
            return true;
        }
        return boundary_->evaluate(x, z, boundaryMargin_, false).insidePlayable;
    }

    BoundaryDistanceSample measureBoundaryDistance(float x, float z) const noexcept {
        if (!std::isfinite(x) || !std::isfinite(z)) {
            return BoundaryDistanceSample{BoundaryRegion::Exterior, 0.0f, 0.0f};
        }
        if (!boundary_.has_value()) {
            return BoundaryDistanceSample{BoundaryRegion::Interior, 0.0f, 0.0f};
        }
        const auto ev = boundary_->evaluate(x, z, boundaryMargin_, true);
        const float sd = detail::zone_walk::safeNarrowF(ev.signedDistance);
        const float bd = (ev.region == BoundaryRegion::Interior) ? sd : 0.0f;
        return BoundaryDistanceSample{ev.region, sd, bd};
    }

    // Returns a conservative GroundWalkBounds AABB matching the boundary polygon and margin.
    // Every point inside the inset polygon is guaranteed to lie inside these bounds.
    GroundWalkBounds recommendedBounds() const noexcept {
        GroundWalkBounds bounds{};
        if (!boundary_.has_value()) {
            return bounds;
        }
        bounds.enabled = true;
        bounds.minX = detail::zone_walk::safeNarrowF(boundary_->minX());
        bounds.maxX = detail::zone_walk::safeNarrowF(boundary_->maxX());
        bounds.minZ = detail::zone_walk::safeNarrowF(boundary_->minZ());
        bounds.maxZ = detail::zone_walk::safeNarrowF(boundary_->maxZ());
        bounds.margin = boundaryMargin();
        return bounds;
    }

    const ZoneWalkStats& stats() const noexcept { return stats_; }
    std::size_t terrainTriangleCount() const noexcept { return stats_.terrainTriangleCount; }
    std::size_t waterTriangleCount() const noexcept { return stats_.waterTriangleCount; }
    const std::vector<ZoneWalkTriangle>& triangles() const noexcept { return triangles_; }

private:
    ZoneWalkSample queryImpl(float x,
                             float z,
                             bool enforceBoundary,
                             bool computeExactBoundary) const noexcept {
        ZoneWalkSample out{};
        if (!std::isfinite(x) || !std::isfinite(z)) {
            out.insideBoundary = false;
            out.boundaryRegion = BoundaryRegion::Exterior;
            return out;
        }

        if (boundary_.has_value()) {
            const auto ev = boundary_->evaluate(x, z, boundaryMargin_, computeExactBoundary);
            out.insideBoundary = ev.insidePlayable;
            out.boundaryRegion = ev.region;
            if (computeExactBoundary) {
                out.signedBoundaryDistance = detail::zone_walk::safeNarrowF(ev.signedDistance);
            }
            if (enforceBoundary && !ev.insidePlayable) {
                out.ground.valid = false;
                return out;
            }
        }

        if (triangles_.empty()) {
            return out;
        }

        const double qx = static_cast<double>(x);
        const double qz = static_cast<double>(z);

        detail::zone_walk::SurfaceCandidate terrainBest{};
        detail::zone_walk::SurfaceCandidate waterBest{};
        detail::zone_walk::SurfaceCandidate quicksandBest{};

        bool queriedSection18 = false;
        if (useSection18Grid_) {
            const double gx = qx / section18Scale_;
            const double gz = qz / section18Scale_;
            if (gx >= 0.0 && gx < static_cast<double>(section18Width_) &&
                gz >= 0.0 && gz < static_cast<double>(section18Height_)) {
                const std::size_t cx = static_cast<std::size_t>(gx);
                const std::size_t cz = static_cast<std::size_t>(gz);
                if (cx < section18Width_ && cz < section18Height_) {
                    const std::size_t cellIdx = cz * section18Width_ + cx;
                    const std::uint32_t begin = section18Offsets_[cellIdx];
                    const std::uint32_t end = section18Offsets_[cellIdx + 1u];
                    for (std::uint32_t k = begin; k < end; ++k) {
                        detail::zone_walk::testTriangleAt(
                            qx, qz, section18TriIndices_[k], triangles_, terrainBest, waterBest, quicksandBest);
                    }
                    queriedSection18 = true;
                }
            }
        }

        if (!queriedSection18) {
            if (gridWidth_ > 0u && gridHeight_ > 0u &&
                qx >= gridMinX_ && qx <= gridMaxX_ &&
                qz >= gridMinZ_ && qz <= gridMaxZ_) {
                const double gx = (qx - gridMinX_) * invCellSizeX_;
                const double gz = (qz - gridMinZ_) * invCellSizeZ_;
                const std::size_t cx = static_cast<std::size_t>(detail::zone_walk::clampD(
                    std::floor(gx), 0.0, static_cast<double>(gridWidth_ - 1u)));
                const std::size_t cz = static_cast<std::size_t>(detail::zone_walk::clampD(
                    std::floor(gz), 0.0, static_cast<double>(gridHeight_ - 1u)));
                const std::size_t cellIdx = cz * gridWidth_ + cx;
                const std::uint32_t begin = cellOffsets_[cellIdx];
                const std::uint32_t end = cellOffsets_[cellIdx + 1u];
                for (std::uint32_t k = begin; k < end; ++k) {
                    detail::zone_walk::testTriangleAt(
                        qx, qz, cellTriIndices_[k], triangles_, terrainBest, waterBest, quicksandBest);
                }
            }

            for (std::uint32_t triIdx : globalTriIndices_) {
                detail::zone_walk::testTriangleAt(qx, qz, triIdx, triangles_, terrainBest, waterBest, quicksandBest);
            }
        }

        if (terrainBest.valid()) {
            const ZoneWalkTriangle& t = triangles_[terrainBest.triIndex()];
            out.hasTerrain = true;
            out.terrainFace = t.faceIndex;
            out.terrainCode = t.faceCode;
            out.slopeRadians = t.slopeRadians;

            out.ground.valid = true;
            out.ground.groundY = detail::zone_walk::safeNarrowF(terrainBest.y());
            out.ground.hasNormal = true;
            out.ground.normal = t.normal;
            out.ground.waterOnly = false;
            out.ground.isQuicksand = t.isQuicksand;
            out.ground.isLava = t.isLava;
        }

        if (quicksandBest.valid()) {
            const ZoneWalkTriangle& q = triangles_[quicksandBest.triIndex()];
            out.ground.hasQuicksand = true;
            out.ground.quicksandY = detail::zone_walk::safeNarrowF(quicksandBest.y());
            // Exact PrimalPrey.exe 0x00405340..0x00405393 & 0x004A538C..0x004A53A7:
            // Player is in quicksand whenever hasQuicksand && (!hasTerrain || terrainY <= quicksandY).
            // Clamp support groundY to quicksandY so the player sinks smoothly into the quicksand
            // via heightScale instead of falling through the bottom onto the pit floor.
            // Match PrimalPrey.exe 0x004A5362..0x004A53A7: sink only when terrain is
            // strictly below the quicksand pool surface; near shallow edges/banks where
            // terrain approaches or rises above quicksandY, clear isQuicksand so the
            // player grows back to full standing height.
            constexpr double kQuicksandEdgeMargin = 0.10;
            if (!out.hasTerrain || terrainBest.y() < quicksandBest.y() - kQuicksandEdgeMargin) {
                out.hasTerrain = true;
                out.terrainFace = q.faceIndex;
                out.terrainCode = q.faceCode;
                out.slopeRadians = q.slopeRadians;
                out.ground.valid = true;
                out.ground.groundY = out.ground.quicksandY;
                out.ground.hasNormal = true;
                out.ground.normal = q.normal;
                out.ground.waterOnly = false;
                out.ground.isQuicksand = true;
                out.ground.isLava = q.isLava;
            } else {
                out.ground.isQuicksand = false;
            }
        }

        if (waterBest.valid()) {
            const ZoneWalkTriangle& w = triangles_[waterBest.triIndex()];
            out.hasWaterFace = true;
            out.waterFace = w.faceIndex;
            out.waterCode = w.faceCode;

            out.ground.hasWater = true;
            out.ground.waterY = detail::zone_walk::safeNarrowF(waterBest.y());

            if (out.hasTerrain) {
                const double depth = waterBest.y() - terrainBest.y();
                out.waterDepth = (depth > 0.0) ? detail::zone_walk::safeNarrowF(depth) : 0.0f;
            } else {
                // Impassable water surface with no underlying walkable terrain bed.
                // PLACEHOLDER: pending PrimalPrey.exe parity (temporary water-only blocking rule)
                out.ground.valid = true;
                out.ground.waterOnly = true;
                out.ground.groundY = out.ground.waterY;
                out.ground.hasNormal = false;
                out.waterDepth = 0.0f;
            }
        }

        return out;
    }

    std::vector<ZoneWalkTriangle> triangles_;
    std::vector<std::uint32_t> cellOffsets_;
    std::vector<std::uint32_t> cellTriIndices_;
    std::vector<std::uint32_t> globalTriIndices_;
    std::vector<std::uint32_t> section18Offsets_;
    std::vector<std::uint32_t> section18TriIndices_;
    std::size_t gridWidth_ = 0u;
    std::size_t gridHeight_ = 0u;
    std::size_t section18Width_ = 0u;
    std::size_t section18Height_ = 0u;
    double section18Scale_ = 0.0;
    bool useSection18Grid_ = false;
    double gridMinX_ = 0.0;
    double gridMaxX_ = 0.0;
    double gridMinZ_ = 0.0;
    double gridMaxZ_ = 0.0;
    double invCellSizeX_ = 0.0;
    double invCellSizeZ_ = 0.0;
    std::optional<detail::zone_walk::FastBoundaryPolygon> boundary_;
    ZoneWalkBoundarySource boundarySource_ = ZoneWalkBoundarySource::None;
    double boundaryMargin_ = 0.0;
    ZoneWalkStats stats_{};
};

// Returns a GroundWalkConfig populated with the sampler's conservative boundary AABB
// unless the caller already explicitly enabled custom bounds.
inline GroundWalkConfig makeZoneGroundWalkConfig(
    const ZoneWalkSampler& sampler,
    const GroundWalkConfig& base = GroundWalkConfig{}) noexcept {
    GroundWalkConfig out = base;
    if (!out.bounds.enabled && sampler.hasBoundaryPolygon()) {
        out.bounds = sampler.recommendedBounds();
    }
    return out;
}

// High-level renderer integration session pairing ZoneWalkSampler, PlayerStart resolution,
// and pp::input::WalkController into a simple create / step / cameraPose loop.
class ZoneWalkSession {
public:
    ZoneWalkSession() noexcept = default;

    ZoneWalkSession(ZoneWalkSampler sampler,
                    ZonePlayerStartInfo playerStart,
                    const ZoneWalkOptions& options = ZoneWalkOptions{})
        : sampler_(std::move(sampler)),
          playerStart_(playerStart) {
        pp::input::WalkControllerConfig cfg = options.controller;
        if (options.syncBoundsFromSampler) {
            cfg.ground = makeZoneGroundWalkConfig(sampler_, cfg.ground);
        }
        controller_.setConfig(cfg);
        controller_.reset();
        if (options.autoPlaceAtPlayerStart) {
            initialPlacementReason_ = placeAtPlayerStart();
        }
    }

    static ZoneWalkSession create(const ZoneMap& map,
                                  const ZoneWalkOptions& options = ZoneWalkOptions{}) {
        ZoneWalkSampler sampler = ZoneWalkSampler::build(map, options.sampler);
        ZonePlayerStartInfo start = resolveZonePlayerStart(map, options.playerStartIndex);
        return ZoneWalkSession(std::move(sampler), start, options);
    }

    GroundRejectReason placeAtPlayerStart() {
        if (!playerStart_.found) {
            controller_.mutableState().grounded = false;
            return GroundRejectReason::InvalidTerrain;
        }
        return placeAt(playerStart_.x,
                       playerStart_.z,
                       playerStart_.yawRadians,
                       playerStart_.pitchRadians);
    }

    GroundRejectReason placeAt(float x,
                               float z,
                               float yawRadians = 0.0f,
                               float pitchRadians = 0.0f) {
        bool firstInvalidWasBoundary = false;
        bool sawInvalid = false;
        auto trackedSampler = [&](float sx, float sz) noexcept -> GroundSample {
            bool insideBoundary = true;
            const GroundSample ground = sampler_.sample(sx, sz, insideBoundary);
            if (!ground.valid && !sawInvalid) {
                sawInvalid = true;
                firstInvalidWasBoundary = !insideBoundary;
            }
            return ground;
        };
        GroundRejectReason reason =
            controller_.place(x, z, yawRadians, pitchRadians, trackedSampler);
        if (reason == GroundRejectReason::InvalidTerrain && firstInvalidWasBoundary) {
            reason = GroundRejectReason::OutOfBounds;
        }
        outOfBoundsMessageRemainingSeconds_ = 0.0f;
        return reason;
    }

    void resetInput() noexcept {
        controller_.resetInput();
        outOfBoundsMessageRemainingSeconds_ = 0.0f;
    }

    void setControllerConfig(const pp::input::WalkControllerConfig& config,
                             bool syncBoundsFromSampler = true) noexcept {
        pp::input::WalkControllerConfig next = config;
        if (syncBoundsFromSampler) {
            next.ground = makeZoneGroundWalkConfig(sampler_, next.ground);
        }
        controller_.setConfig(next);
    }

    ZoneWalkFrame step(const pp::input::WalkRawInput& raw, float dtSeconds) {
        return stepInput(raw, dtSeconds);
    }

    ZoneWalkFrame step(const pp::input::WalkKeyboardInput& keyboard, float dtSeconds) {
        return stepInput(keyboard, dtSeconds);
    }

    ZoneWalkFrame step(const pp::input::WalkControllerInput& controller, float dtSeconds) {
        return stepInput(controller, dtSeconds);
    }

    ZoneWalkFrame step(const pp::input::Sample& sample, float dtSeconds) {
        return stepInput(sample, dtSeconds);
    }

    ZoneWalkFrame step(const pp::input::Frame& frame, float dtSeconds) {
        return stepInput(frame, dtSeconds);
    }

    ZoneWalkFrame step(const pp::input::WalkInput& walkInput, float dtSeconds) {
        return stepInput(walkInput, dtSeconds);
    }

    // Direct GroundWalkInput step (honors controller().config().ground.mouseSensitivity).
    struct HorizontalCylinderObstacle {
        float x = 0.0f;
        float z = 0.0f;
        float radius = 0.0f;
    };

    struct HorizontalWallSegment {
        float x0 = 0.0f;
        float z0 = 0.0f;
        float x1 = 0.0f;
        float z1 = 0.0f;
        float minY = -1.0e6f;
        float maxY = 1.0e6f;
    };

    static constexpr float kDefaultPlayerCollisionRadius = 0.45f;
    static constexpr float kTreeTrunkCameraClearance = 0.24f;

    // Returns true ONLY for real solid tree trunks and solid rock/log obstacles.
    // Bushes, ferns, cycads, sabal palms, horsetails, pinecones, lilies, coral, shells,
    // and all small plants/undergrowth are non-solid (matching original PrimalPrey.exe).
    static bool isSolidTreeOrRockObstacleModel(std::string_view modelName,
                                               std::string_view kind = {}) noexcept {
        if (modelName.empty()) {
            return false;
        }
        std::string lm;
        lm.reserve(modelName.size());
        for (char c : modelName) {
            lm.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
        }
        std::string lk;
        lk.reserve(kind.size());
        for (char c : kind) {
            lk.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
        }
        if (lk == "dinosaur" || lk == "equipment") {
            return false;
        }
        static constexpr const char* kNonSolidFlora[] = {
            "fern", "grass", "reed", "bush", "shrub", "flower", "lily", "lilly",
            "weed", "moss", "vine", "leaf", "plant", "nest", "egg", "mushroom",
            "cattail", "hedge", "water", "clover", "todite", "equisite",
            "cycad", "sabal", "coral", "seaweed", "mollusk", "shell", "cone"
        };
        for (const char* tok : kNonSolidFlora) {
            if (lm.find(tok) != std::string::npos) {
                return false;
            }
        }
        static constexpr const char* kSolidRockOrTree[] = {
            "araucaria", "conifer", "metasequoia",
            "tree", "pine", "redwood", "sequoia", "cypress", "trunk", "stump",
            "oak", "willow", "birch", "fir", "spruce", "fallen_log", "log",
            "rock", "boulder", "stone", "cliff"
        };
        for (const char* tok : kSolidRockOrTree) {
            if (lm.find(tok) != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    static bool isSolidRockObstacleModel(std::string_view modelName) noexcept {
        std::string lm;
        lm.reserve(modelName.size());
        for (char c : modelName) {
            lm.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
        }
        return lm.find("rock") != std::string::npos ||
               lm.find("boulder") != std::string::npos ||
               lm.find("stone") != std::string::npos ||
               lm.find("cliff") != std::string::npos;
    }

    void setStaticObstacles(std::vector<HorizontalCylinderObstacle> obstacles) {
        staticObstacles_ = std::move(obstacles);
    }

    void setStaticWallSegments(std::vector<HorizontalWallSegment> segments) {
        staticWallSegments_ = std::move(segments);
    }

    void clearStaticWallSegments() noexcept {
        staticWallSegments_.clear();
    }

    [[nodiscard]] const std::vector<HorizontalWallSegment>& staticWallSegments() const noexcept {
        return staticWallSegments_;
    }

    void setDynamicObstacles(std::vector<HorizontalCylinderObstacle> obstacles) {
        dynamicObstacles_ = std::move(obstacles);
    }

    void clearObstacles() noexcept {
        staticObstacles_.clear();
        dynamicObstacles_.clear();
    }

    const std::vector<HorizontalCylinderObstacle>& staticObstacles() const noexcept {
        return staticObstacles_;
    }

    const std::vector<HorizontalCylinderObstacle>& dynamicObstacles() const noexcept {
        return dynamicObstacles_;
    }

    ZoneWalkFrame stepGround(const GroundWalkInput& groundInput, float dtSeconds) {
        bool firstInvalidWasBoundary = false;
        bool sawInvalid = false;
        auto trackedSampler = [&](float sx, float sz) noexcept -> GroundSample {
            bool insideBoundary = true;
            const GroundSample ground = sampler_.sample(sx, sz, insideBoundary);
            if (!ground.valid && !sawInvalid) {
                sawInvalid = true;
                firstInvalidWasBoundary = !insideBoundary;
            }
            return ground;
        };

        const double preStepX = static_cast<double>(controller_.state().x);
        const double preStepZ = static_cast<double>(controller_.state().z);
        const float preStepGroundY = controller_.state().groundY;
        const float preStepEyeY = controller_.state().eyeY;
        pp::input::WalkStepOutput walkOut{};
        walkOut.step = stepGroundWalk(
            controller_.mutableState(),
            groundInput,
            dtSeconds,
            trackedSampler,
            controller_.config().ground);
        resolveSolidObstacles(walkOut, preStepX, preStepZ, preStepGroundY, preStepEyeY);
        walkOut.camera = controller_.cameraState();
        ZoneWalkFrame frame = makeFrame(walkOut, firstInvalidWasBoundary);
        applyOutOfBoundsMessage(frame, dtSeconds);
        return frame;
    }

    ZoneWalkFrame currentFrame() const {
        pp::input::WalkStepOutput idle{};
        idle.camera = controller_.cameraState();
        return makeFrame(idle, false);
    }

    CameraPose cameraPose() const { return controller_.cameraPose(); }
    CameraMatrices cameraMatrices(const PerspectiveParams& perspective) const {
        return buildCameraMatrices(controller_.cameraPose(), perspective);
    }
    FlyPose flyPose() const { return controller_.flyPose(); }
    pp::input::WalkCameraState cameraState() const { return controller_.cameraState(); }
    Point eyePosition() const noexcept { return controller_.eyePosition(); }
    Point footPosition() const noexcept { return controller_.footPosition(); }

    bool isGrounded() const noexcept { return controller_.state().grounded; }
    GroundRejectReason initialPlacementReason() const noexcept { return initialPlacementReason_; }
    const ZonePlayerStartInfo& playerStart() const noexcept { return playerStart_; }
    const ZoneWalkSampler& sampler() const noexcept { return sampler_; }
    const pp::input::WalkController& controller() const noexcept { return controller_; }
    pp::input::WalkController& mutableController() noexcept { return controller_; }

private:
    template <typename InputT>
    ZoneWalkFrame stepInput(const InputT& input, float dtSeconds) {
        bool firstInvalidWasBoundary = false;
        bool sawInvalid = false;
        auto trackedSampler = [&](float sx, float sz) noexcept -> GroundSample {
            bool insideBoundary = true;
            const GroundSample ground = sampler_.sample(sx, sz, insideBoundary);
            if (!ground.valid && !sawInvalid) {
                sawInvalid = true;
                firstInvalidWasBoundary = !insideBoundary;
            }
            return ground;
        };
        const double preStepX = static_cast<double>(controller_.state().x);
        const double preStepZ = static_cast<double>(controller_.state().z);
        const float preStepGroundY = controller_.state().groundY;
        const float preStepEyeY = controller_.state().eyeY;
        pp::input::WalkStepOutput walkOut = controller_.step(input, dtSeconds, trackedSampler);
        resolveSolidObstacles(walkOut, preStepX, preStepZ, preStepGroundY, preStepEyeY);
        ZoneWalkFrame frame = makeFrame(walkOut, firstInvalidWasBoundary);
        applyOutOfBoundsMessage(frame, dtSeconds);
        return frame;
    }

    void applyOutOfBoundsMessage(ZoneWalkFrame& frame, float dtSeconds) noexcept {
        if (std::isfinite(dtSeconds) && dtSeconds > 0.0f && outOfBoundsMessageRemainingSeconds_ > 0.0f) {
            outOfBoundsMessageRemainingSeconds_ =
                (std::max)(0.0f, outOfBoundsMessageRemainingSeconds_ - dtSeconds);
        }
        const bool alreadyShowing = outOfBoundsMessageRemainingSeconds_ > 0.0f;
        if (shouldShowOutOfBoundsMessage(frame.collisionFlags, frame.blockedByBoundary, alreadyShowing)) {
            frame.outOfBoundsMessage = true;
            frame.outOfBoundsMessageDurationMs = kPlayerOutOfBoundsMessageDurationMs;
            frame.outOfBoundsMessageKey = kPlayerOutOfBoundsMessageKey;
            outOfBoundsMessageRemainingSeconds_ =
                static_cast<float>(kPlayerOutOfBoundsMessageDurationMs) / 1000.0f;
        }
    }

    ZoneWalkFrame makeFrame(const pp::input::WalkStepOutput& walkOut,
                            bool firstInvalidWasBoundary) const {
        ZoneWalkFrame frame{};
        frame.walk = walkOut;
        frame.cameraPose = controller_.cameraPose();
        frame.flyPose = controller_.flyPose();
        frame.footPosition = controller_.footPosition();

        const ZoneWalkSample underFeet =
            sampler_.sampleDetailed(frame.footPosition.x, frame.footPosition.z);
        if (underFeet.hasTerrain) {
            frame.groundNormal = underFeet.ground.normal;
            frame.groundSlopeRadians = underFeet.slopeRadians;
            frame.terrainFace = underFeet.terrainFace;
        }
        frame.hasWater = underFeet.hasWaterFace;
        frame.waterY = underFeet.ground.waterY;
        frame.waterDepth = underFeet.waterDepth;
        frame.swimming = controller_.state().swimming;
        frame.inQuicksand = controller_.state().inQuicksand;
        frame.inLava = controller_.state().inLava;
        frame.quicksandHeightScale = controller_.state().quicksandHeightScale;
        frame.quicksandSinkDepth = controller_.state().quicksandSinkDepth;
        frame.boundaryRegion = underFeet.boundaryRegion;
        frame.signedBoundaryDistance = underFeet.signedBoundaryDistance;

        frame.blockedByBoundary =
            walkOut.step.blocked &&
            (walkOut.step.rejectReason == GroundRejectReason::OutOfBounds ||
             (walkOut.step.rejectReason == GroundRejectReason::InvalidTerrain &&
              firstInvalidWasBoundary));
        frame.rejectReason = frame.blockedByBoundary
                                 ? GroundRejectReason::OutOfBounds
                                 : walkOut.step.rejectReason;
        frame.collisionFlags = playerCollisionMaskFromGroundReject(frame.rejectReason);
        frame.collisionKind = classifyPlayerCollision(frame.collisionFlags);
        return frame;
    }

    void resolveSolidObstacles(pp::input::WalkStepOutput& walkOut,
                               double fallbackX,
                               double fallbackZ,
                               float fallbackGroundY,
                               float fallbackEyeY) noexcept {
        if (staticObstacles_.empty() && dynamicObstacles_.empty() && staticWallSegments_.empty()) {
            return;
        }
        auto& st = controller_.mutableState();
        if (!std::isfinite(st.x) || !std::isfinite(st.z)) {
            return;
        }
        const double origX = std::isfinite(fallbackX) ? fallbackX : static_cast<double>(st.x);
        const double origZ = std::isfinite(fallbackZ) ? fallbackZ : static_cast<double>(st.z);
        // Resolve against the POST-STEP position (st.x, st.z); origX/origZ is only the fallback
        // if pushing out of an obstacle would leave valid terrain.
        double px = static_cast<double>(st.x);
        double pz = static_cast<double>(st.z);
        bool pushed = false;
        const double playerR = static_cast<double>(kDefaultPlayerCollisionRadius);

        auto pushFromList = [&](const std::vector<HorizontalCylinderObstacle>& list) noexcept {
            for (const auto& obs : list) {
                if (!std::isfinite(obs.x) || !std::isfinite(obs.z) ||
                    !std::isfinite(obs.radius) || obs.radius <= 0.01f) {
                    continue;
                }
                const double minDist = playerR + static_cast<double>(obs.radius);
                const double dx = px - static_cast<double>(obs.x);
                const double dz = pz - static_cast<double>(obs.z);
                const double distSq = dx * dx + dz * dz;
                if (distSq >= minDist * minDist) {
                    continue;
                }
                double nx = 1.0;
                double nz = 0.0;
                if (distSq > 1.0e-10) {
                    const double dist = std::sqrt(distSq);
                    nx = dx / dist;
                    nz = dz / dist;
                } else {
                    const double yaw = static_cast<double>(st.yaw);
                    nx = -std::sin(yaw);
                    nz = -std::cos(yaw);
                }
                px = static_cast<double>(obs.x) + nx * (minDist + 1.0e-3);
                pz = static_cast<double>(obs.z) + nz * (minDist + 1.0e-3);
                pushed = true;
            }
        };

        auto pushFromWalls = [&]() noexcept {
            const float pMinY = st.groundY;
            const float pMaxY = st.groundY + 1.9f;
            for (const auto& seg : staticWallSegments_) {
                if (seg.maxY < pMinY || seg.minY > pMaxY) continue;
                const double ax = static_cast<double>(seg.x0);
                const double az = static_cast<double>(seg.z0);
                const double bx = static_cast<double>(seg.x1);
                const double bz = static_cast<double>(seg.z1);
                const double abx = bx - ax;
                const double abz = bz - az;
                const double abLenSq = abx * abx + abz * abz;
                if (abLenSq < 1.0e-6) continue;
                const double t = std::clamp(((px - ax) * abx + (pz - az) * abz) / abLenSq, 0.0, 1.0);
                const double cx = ax + t * abx;
                const double cz = az + t * abz;
                const double dx = px - cx;
                const double dz = pz - cz;
                const double distSq = dx * dx + dz * dz;
                if (distSq >= playerR * playerR) continue;
                double nx = 0.0, nz = 0.0;
                if (distSq > 1.0e-10) {
                    const double dist = std::sqrt(distSq);
                    nx = dx / dist;
                    nz = dz / dist;
                } else {
                    const double abLen = std::sqrt(abLenSq);
                    nx = -abz / abLen;
                    nz = abx / abLen;
                }
                px = cx + nx * (playerR + 1.0e-3);
                pz = cz + nz * (playerR + 1.0e-3);
                pushed = true;
            }
        };

        for (int iter = 0; iter < 3; ++iter) {
            pushFromList(staticObstacles_);
            pushFromList(dynamicObstacles_);
            pushFromWalls();
        }

        if (!pushed) {
            return;
        }
        const float qsScale = std::clamp(
            std::isfinite(st.quicksandHeightScale) ? st.quicksandHeightScale : 1.0f,
            0.0f,
            1.0f);
        bool insideBoundary = true;
        const GroundSample gs = sampler_.sample(static_cast<float>(px), static_cast<float>(pz), insideBoundary);
        if (gs.valid && insideBoundary && std::isfinite(gs.groundY)) {
            st.x = static_cast<float>(px);
            st.z = static_cast<float>(pz);
            if (!st.swimming) {
                st.groundY = gs.groundY;
                // Match PrimalPrey.exe SPlayer::GetCameraEyePosition:
                // eyeY = groundY + eyeOffset * quicksandHeightScale (do not also subtract quicksandSinkDepth).
                st.eyeY = gs.groundY + st.eyeOffset * qsScale;
            }
            walkOut.camera = controller_.cameraState();
        } else {
            // Keep original grounded position if push-out would leave valid terrain.
            st.x = static_cast<float>(origX);
            st.z = static_cast<float>(origZ);
            if (!st.swimming) {
                if (std::isfinite(fallbackGroundY)) {
                    st.groundY = fallbackGroundY;
                    st.eyeY = std::isfinite(fallbackEyeY)
                                  ? fallbackEyeY
                                  : (fallbackGroundY + st.eyeOffset * qsScale);
                } else {
                    const GroundSample origGs =
                        sampler_.sample(static_cast<float>(origX), static_cast<float>(origZ));
                    if (origGs.valid && std::isfinite(origGs.groundY)) {
                        st.groundY = origGs.groundY;
                        st.eyeY = origGs.groundY + st.eyeOffset * qsScale;
                    }
                }
            }
            walkOut.camera = controller_.cameraState();
        }
    }

    ZoneWalkSampler sampler_{};
    ZonePlayerStartInfo playerStart_{};
    std::vector<HorizontalCylinderObstacle> staticObstacles_{};
    std::vector<HorizontalWallSegment> staticWallSegments_{};
    std::vector<HorizontalCylinderObstacle> dynamicObstacles_{};
    pp::input::WalkController controller_{};
    GroundRejectReason initialPlacementReason_ = GroundRejectReason::None;
    float outOfBoundsMessageRemainingSeconds_ = 0.0f;
};

} // namespace pp
