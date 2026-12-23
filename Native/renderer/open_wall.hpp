#pragma once

#include "core/boundary_fog.hpp"
#include "core/camera.hpp"
#include "core/scene.hpp"
#include "core/zone.hpp"
#include "renderer/mesh_boundary.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pp {
namespace detail {
namespace open_wall {

constexpr double kPi = 3.14159265358979323846;
constexpr double kOpenWallTargetCoveragePct = 30.87;

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline double dot3(Vec3d a, Vec3d b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3d sub3(Vec3d a, Vec3d b) noexcept {
    return Vec3d{a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec3d cross3(Vec3d a, Vec3d b) noexcept {
    return Vec3d{
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

inline Vec3d normalize3(Vec3d v, Vec3d fallback) noexcept {
    const double lenSq = dot3(v, v);
    if (!std::isfinite(lenSq) || lenSq <= 1e-24) {
        return fallback;
    }
    const double len = std::sqrt(lenSq);
    if (!std::isfinite(len) || len <= 1e-12) {
        return fallback;
    }
    return Vec3d{v.x / len, v.y / len, v.z / len};
}

// Mirrors PSBoundaryScene::evaluateEffectiveWallFadeWidth (Native/renderer/scene_shaders.hpp).
inline double evaluateShaderEffectiveWallFadeWidth(double wallFadeWidth, double fogDepth) noexcept {
    if (!(wallFadeWidth > 0.0) || !std::isfinite(wallFadeWidth)) {
        return wallFadeWidth;
    }
    const double depth = (fogDepth > 0.0 && std::isfinite(fogDepth)) ? fogDepth : 0.0;
    const double distanceFadeWidth = depth * 0.16;
    const double blendRadius = wallFadeWidth * 0.14;
    const double gap = std::abs(wallFadeWidth - distanceFadeWidth);
    if (!(blendRadius > 0.0) || gap >= blendRadius) {
        return std::max(wallFadeWidth, distanceFadeWidth);
    }
    const double h = (blendRadius - gap) / blendRadius;
    return std::max(wallFadeWidth, distanceFadeWidth) + 0.25 * blendRadius * h * h;
}

// Fast double-precision 2D polygon evaluator for per-ray field scoring, mirroring
// PSBoundaryScene::evaluateBoundaryWallOpacity (exact Shewchuk policy checks are always used
// for camera contact verification).
struct FastPolygon2D {
    struct Edge {
        double ax = 0.0;
        double az = 0.0;
        double bx = 0.0;
        double bz = 0.0;
        double dx = 0.0;
        double dz = 0.0;
        double invLenSq = 0.0;
        double minX = 0.0;
        double maxX = 0.0;
        double minZ = 0.0;
        double maxZ = 0.0;
    };

    std::vector<Edge> edges;
    double minX = 0.0;
    double maxX = 0.0;
    double minZ = 0.0;
    double maxZ = 0.0;
    bool valid = false;

    static FastPolygon2D build(const std::vector<BoundaryPoint2D>& verts) {
        FastPolygon2D poly{};
        const std::size_t n = verts.size();
        if (n < 3u) {
            return poly;
        }
        poly.edges.reserve(n);
        poly.minX = poly.maxX = static_cast<double>(verts[0].x);
        poly.minZ = poly.maxZ = static_cast<double>(verts[0].y);
        for (std::size_t i = 0u; i < n; ++i) {
            const std::size_t j = (i + 1u == n) ? 0u : (i + 1u);
            const double ax = static_cast<double>(verts[i].x);
            const double az = static_cast<double>(verts[i].y);
            const double bx = static_cast<double>(verts[j].x);
            const double bz = static_cast<double>(verts[j].y);
            const double dx = bx - ax;
            const double dz = bz - az;
            const double lenSq = dx * dx + dz * dz;
            const double eMinX = std::min(ax, bx);
            const double eMaxX = std::max(ax, bx);
            const double eMinZ = std::min(az, bz);
            const double eMaxZ = std::max(az, bz);
            poly.minX = std::min(poly.minX, eMinX);
            poly.maxX = std::max(poly.maxX, eMaxX);
            poly.minZ = std::min(poly.minZ, eMinZ);
            poly.maxZ = std::max(poly.maxZ, eMaxZ);
            poly.edges.push_back(Edge{
                ax, az, bx, bz, dx, dz,
                (lenSq > 0.0) ? (1.0 / lenSq) : 0.0,
                eMinX, eMaxX, eMinZ, eMaxZ,
            });
        }
        poly.valid = !poly.edges.empty();
        return poly;
    }

    bool contains(double px, double pz) const noexcept {
        if (!valid || px < minX || px > maxX || pz < minZ || pz > maxZ) {
            return false;
        }
        int winding = 0;
        for (const Edge& e : edges) {
            if (e.az <= pz) {
                if (e.bz > pz) {
                    const double cross = e.dx * (pz - e.az) - e.dz * (px - e.ax);
                    if (cross > 0.0) {
                        ++winding;
                    }
                }
            } else {
                if (e.bz <= pz) {
                    const double cross = e.dx * (pz - e.bz) - e.dz * (px - e.bx);
                    if (cross < 0.0) {
                        --winding;
                    }
                }
            }
        }
        return winding != 0;
    }

    // Returns wall opacity matching PSBoundaryScene::evaluateBoundaryWallOpacity.
    // Sets outInside = true iff point lies strictly inside polygon with positive distance.
    double evaluateWallOpacity(double px,
                               double pz,
                               double wallFadeWidth,
                               double fogDepth,
                               bool& outInside) const noexcept {
        outInside = false;
        if (!valid || px < minX || px > maxX || pz < minZ || pz > maxZ) {
            return 1.0;
        }
        int winding = 0;
        double minDistSq = std::numeric_limits<double>::infinity();
        for (const Edge& e : edges) {
            if (e.az <= pz) {
                if (e.bz > pz) {
                    const double cross = e.dx * (pz - e.az) - e.dz * (px - e.ax);
                    if (cross > 0.0) {
                        ++winding;
                    }
                }
            } else {
                if (e.bz <= pz) {
                    const double cross = e.dx * (pz - e.bz) - e.dz * (px - e.bx);
                    if (cross < 0.0) {
                        --winding;
                    }
                }
            }

            // AABB lower-bound reject before computing segment projection.
            double bdx = 0.0;
            if (px < e.minX) bdx = e.minX - px;
            else if (px > e.maxX) bdx = px - e.maxX;
            double bdz = 0.0;
            if (pz < e.minZ) bdz = e.minZ - pz;
            else if (pz > e.maxZ) bdz = pz - e.maxZ;
            if (bdx * bdx + bdz * bdz >= minDistSq) {
                continue;
            }

            const double apx = px - e.ax;
            const double apz = pz - e.az;
            double t = (apx * e.dx + apz * e.dz) * e.invLenSq;
            if (t < 0.0) t = 0.0;
            else if (t > 1.0) t = 1.0;
            const double qx = e.ax + t * e.dx;
            const double qz = e.az + t * e.dz;
            const double dSq = (px - qx) * (px - qx) + (pz - qz) * (pz - qz);
            if (dSq < minDistSq) {
                minDistSq = dSq;
            }
        }
        if (winding == 0 || !(minDistSq > 0.0) || !std::isfinite(minDistSq)) {
            return 1.0;
        }
        outInside = true;
        const double minDist = std::sqrt(minDistSq);
        const double effFade = evaluateShaderEffectiveWallFadeWidth(wallFadeWidth, fogDepth);
        if (!(effFade > 0.0) || minDist >= effFade) {
            return 0.0;
        }
        if (!std::isfinite(effFade)) {
            return 1.0;
        }
        const double rem = (effFade - minDist) / effFade;
        return pp::detail::boundary_fog::smootherstep01(rem);
    }

    std::optional<double> rayHitDistance(std::size_t skipEdgeIndex,
                                         double ox,
                                         double oz,
                                         double dirX,
                                         double dirZ,
                                         double minT = 1e-9) const noexcept {
        double bestT = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0u; i < edges.size(); ++i) {
            if (i == skipEdgeIndex) {
                continue;
            }
            const Edge& e = edges[i];
            const double wx = e.ax - ox;
            const double wz = e.az - oz;
            const double denom = dirX * e.dz - dirZ * e.dx;
            if (std::abs(denom) > 1e-12) {
                const double t = (wx * e.dz - wz * e.dx) / denom;
                if (!(t > minT && t < bestT)) {
                    continue;
                }
                const double u = (wx * dirZ - wz * dirX) / denom;
                if (std::isfinite(t) && std::isfinite(u) && u >= -1e-9 && u <= 1.0 + 1e-9) {
                    bestT = t;
                }
            } else {
                const double crossWD = wx * dirZ - wz * dirX;
                if (std::abs(crossWD) <= 1e-9) {
                    const double tA = wx * dirX + wz * dirZ;
                    const double tB = (e.bx - ox) * dirX + (e.bz - oz) * dirZ;
                    if (std::isfinite(tA) && tA > minT && tA < bestT) {
                        bestT = tA;
                    }
                    if (std::isfinite(tB) && tB > minT && tB < bestT) {
                        bestT = tB;
                    }
                }
            }
        }
        if (!std::isfinite(bestT)) {
            return std::nullopt;
        }
        return bestT;
    }
};

// Compact 2D XZ uniform grid over rendered visible faces for exact double-sided 3D first-hit
// raycasting and O(1) vertical terrain surface lookup.
struct VisibleTriangleGrid {
    struct Tri {
        Vec3d v0{};
        Vec3d e1{};
        Vec3d e2{};
        double minY = 0.0;
        double maxY = 0.0;
        double bx = 0.0;
        double bz = 0.0;
        double cx = 0.0;
        double cz = 0.0;
        double detXZ = 0.0;
        std::uint32_t faceIndex = 0u;
        bool hasLayers = false;
        bool isFraming = false;
        bool isDry = true;
    };

    struct RayHit {
        bool hit = false;
        double t = 0.0; // equals viewZ (clip.w) when dir · camForward == 1
        Vec3d pos{};
        std::uint32_t faceIndex = 0u;
        bool isDry = true;
    };

    struct SurfaceHit {
        bool hit = false;
        double y = 0.0;
        std::uint32_t faceIndex = 0u;
        bool isDry = true;
    };

    std::vector<Tri> tris;
    std::vector<std::uint32_t> cellOffsets;
    std::vector<std::uint32_t> cellTriIndices;
    double minX = 0.0;
    double maxX = 0.0;
    double minZ = 0.0;
    double maxZ = 0.0;
    double minY = 0.0;
    double maxY = 0.0;
    double cellSizeX = 1.0;
    double cellSizeZ = 1.0;
    std::size_t gridW = 1u;
    std::size_t gridH = 1u;
    bool valid = false;

    static VisibleTriangleGrid build(const ZoneMap& zoneMap,
                                     const std::vector<bool>& visibleFaceMask,
                                     const std::vector<bool>& framingFaceMask) {
        VisibleTriangleGrid grid{};
        const mesh_boundary::ZoneMaterialMetadata matMeta =
            mesh_boundary::classifyZoneMaterials(zoneMap);

        auto faceIsDry = [&](const ZoneMap::Triangle& tri) noexcept -> bool {
            const auto fm = mesh_boundary::classifyFaceMaterial(tri, matMeta);
            if (fm.isWaterSurface || fm.isNonRenderedCode) {
                return false;
            }
            if (!tri.layers.empty() && tri.layers[0] < matMeta.textureFlags.size() &&
                (matMeta.textureFlags[tri.layers[0]] & mesh_boundary::kTexLiquid) != 0u) {
                return false;
            }
            return !(fm.anyLiquidTex && !fm.hasSolidTex);
        };

        double minX = std::numeric_limits<double>::infinity();
        double maxX = -std::numeric_limits<double>::infinity();
        double minZ = std::numeric_limits<double>::infinity();
        double maxZ = -std::numeric_limits<double>::infinity();
        double minY = std::numeric_limits<double>::infinity();
        double maxY = -std::numeric_limits<double>::infinity();

        grid.tris.reserve(zoneMap.triangles.size());
        for (std::size_t f = 0u; f < zoneMap.triangles.size(); ++f) {
            const bool isVis = (f < visibleFaceMask.size() && visibleFaceMask[f]);
            const bool isFrm = (f < framingFaceMask.size() && framingFaceMask[f]);
            if (!isVis && !isFrm) {
                continue;
            }
            const auto& face = zoneMap.triangles[f];
            if (face.vertices[0] >= zoneMap.vertices.size() ||
                face.vertices[1] >= zoneMap.vertices.size() ||
                face.vertices[2] >= zoneMap.vertices.size()) {
                continue;
            }
            const Point& pa = zoneMap.vertices[face.vertices[0]].position;
            const Point& pb = zoneMap.vertices[face.vertices[1]].position;
            const Point& pc = zoneMap.vertices[face.vertices[2]].position;
            if (!std::isfinite(pa.x) || !std::isfinite(pa.y) || !std::isfinite(pa.z) ||
                !std::isfinite(pb.x) || !std::isfinite(pb.y) || !std::isfinite(pb.z) ||
                !std::isfinite(pc.x) || !std::isfinite(pc.y) || !std::isfinite(pc.z)) {
                continue;
            }
            const Vec3d v0{static_cast<double>(pa.x), static_cast<double>(pa.y), static_cast<double>(pa.z)};
            const Vec3d v1{static_cast<double>(pb.x), static_cast<double>(pb.y), static_cast<double>(pb.z)};
            const Vec3d v2{static_cast<double>(pc.x), static_cast<double>(pc.y), static_cast<double>(pc.z)};
            const Vec3d e1 = sub3(v1, v0);
            const Vec3d e2 = sub3(v2, v0);

            const double tMinX = std::min(v0.x, std::min(v1.x, v2.x));
            const double tMaxX = std::max(v0.x, std::max(v1.x, v2.x));
            const double tMinY = std::min(v0.y, std::min(v1.y, v2.y));
            const double tMaxY = std::max(v0.y, std::max(v1.y, v2.y));
            const double tMinZ = std::min(v0.z, std::min(v1.z, v2.z));
            const double tMaxZ = std::max(v0.z, std::max(v1.z, v2.z));

            minX = std::min(minX, tMinX);
            maxX = std::max(maxX, tMaxX);
            minY = std::min(minY, tMinY);
            maxY = std::max(maxY, tMaxY);
            minZ = std::min(minZ, tMinZ);
            maxZ = std::max(maxZ, tMaxZ);

            Tri tri{};
            tri.v0 = v0;
            tri.e1 = e1;
            tri.e2 = e2;
            tri.minY = tMinY;
            tri.maxY = tMaxY;
            tri.bx = e1.x;
            tri.bz = e1.z;
            tri.cx = e2.x;
            tri.cz = e2.z;
            tri.detXZ = e1.x * e2.z - e2.x * e1.z;
            tri.faceIndex = static_cast<std::uint32_t>(f);
            tri.hasLayers = isVis && !face.layers.empty();
            tri.isFraming = isFrm;
            tri.isDry = faceIsDry(face);
            grid.tris.push_back(tri);
        }

        if (grid.tris.empty() || !std::isfinite(minX) || !std::isfinite(maxX) ||
            !std::isfinite(minZ) || !std::isfinite(maxZ)) {
            return grid;
        }

        const double spanX = std::max(1e-3, maxX - minX);
        const double spanZ = std::max(1e-3, maxZ - minZ);
        const double padX = std::max(1e-4, 1e-4 * spanX);
        const double padZ = std::max(1e-4, 1e-4 * spanZ);
        grid.minX = minX - padX;
        grid.maxX = maxX + padX;
        grid.minZ = minZ - padZ;
        grid.maxZ = maxZ + padZ;
        grid.minY = minY;
        grid.maxY = maxY;

        const double fullSpanX = grid.maxX - grid.minX;
        const double fullSpanZ = grid.maxZ - grid.minZ;
        const double aspectXZ = fullSpanX / fullSpanZ;
        const double targetCells = std::max(64.0, std::min(16384.0, static_cast<double>(grid.tris.size()) * 0.35));
        const std::size_t gw = static_cast<std::size_t>(
            std::max(4.0, std::min(128.0, std::round(std::sqrt(targetCells * aspectXZ)))));
        const std::size_t gh = static_cast<std::size_t>(
            std::max(4.0, std::min(128.0, std::round(std::sqrt(targetCells / std::max(1e-3, aspectXZ))))));
        grid.gridW = gw;
        grid.gridH = gh;
        grid.cellSizeX = fullSpanX / static_cast<double>(gw);
        grid.cellSizeZ = fullSpanZ / static_cast<double>(gh);
        const double cellPadX = 1e-5 * grid.cellSizeX;
        const double cellPadZ = 1e-5 * grid.cellSizeZ;

        const std::size_t numCells = gw * gh;
        std::vector<std::uint32_t> counts(numCells, 0u);

        auto cellRange = [&](const Tri& tri,
                             std::size_t& x0, std::size_t& x1,
                             std::size_t& z0, std::size_t& z1) noexcept {
            const double p1x = tri.v0.x + tri.e1.x;
            const double p2x = tri.v0.x + tri.e2.x;
            const double p1z = tri.v0.z + tri.e1.z;
            const double p2z = tri.v0.z + tri.e2.z;
            const double loX = std::min(tri.v0.x, std::min(p1x, p2x)) - cellPadX;
            const double hiX = std::max(tri.v0.x, std::max(p1x, p2x)) + cellPadX;
            const double loZ = std::min(tri.v0.z, std::min(p1z, p2z)) - cellPadZ;
            const double hiZ = std::max(tri.v0.z, std::max(p1z, p2z)) + cellPadZ;
            const long long ix0 = static_cast<long long>(std::floor((loX - grid.minX) / grid.cellSizeX));
            const long long ix1 = static_cast<long long>(std::floor((hiX - grid.minX) / grid.cellSizeX));
            const long long iz0 = static_cast<long long>(std::floor((loZ - grid.minZ) / grid.cellSizeZ));
            const long long iz1 = static_cast<long long>(std::floor((hiZ - grid.minZ) / grid.cellSizeZ));
            x0 = static_cast<std::size_t>(std::max<long long>(0, std::min<long long>(static_cast<long long>(gw) - 1, ix0)));
            x1 = static_cast<std::size_t>(std::max<long long>(0, std::min<long long>(static_cast<long long>(gw) - 1, ix1)));
            z0 = static_cast<std::size_t>(std::max<long long>(0, std::min<long long>(static_cast<long long>(gh) - 1, iz0)));
            z1 = static_cast<std::size_t>(std::max<long long>(0, std::min<long long>(static_cast<long long>(gh) - 1, iz1)));
        };

        for (const Tri& tri : grid.tris) {
            std::size_t x0 = 0u, x1 = 0u, z0 = 0u, z1 = 0u;
            cellRange(tri, x0, x1, z0, z1);
            for (std::size_t cz = z0; cz <= z1; ++cz) {
                const std::size_t rowBase = cz * gw;
                for (std::size_t cx = x0; cx <= x1; ++cx) {
                    ++counts[rowBase + cx];
                }
            }
        }

        grid.cellOffsets.resize(numCells + 1u, 0u);
        std::uint64_t totalEntries = 0u;
        for (std::size_t c = 0u; c < numCells; ++c) {
            grid.cellOffsets[c] = static_cast<std::uint32_t>(totalEntries);
            totalEntries += counts[c];
        }
        grid.cellOffsets[numCells] = static_cast<std::uint32_t>(totalEntries);
        grid.cellTriIndices.resize(static_cast<std::size_t>(totalEntries), 0u);
        std::vector<std::uint32_t> writePos = grid.cellOffsets;

        for (std::size_t ti = 0u; ti < grid.tris.size(); ++ti) {
            std::size_t x0 = 0u, x1 = 0u, z0 = 0u, z1 = 0u;
            cellRange(grid.tris[ti], x0, x1, z0, z1);
            for (std::size_t cz = z0; cz <= z1; ++cz) {
                const std::size_t rowBase = cz * gw;
                for (std::size_t cx = x0; cx <= x1; ++cx) {
                    const std::size_t cid = rowBase + cx;
                    grid.cellTriIndices[writePos[cid]++] = static_cast<std::uint32_t>(ti);
                }
            }
        }

        grid.valid = true;
        return grid;
    }

    SurfaceHit probeSurfaceXZ(double x, double z, bool framingOnly) const noexcept {
        SurfaceHit out{};
        if (!valid || !std::isfinite(x) || !std::isfinite(z) ||
            x < minX || x > maxX || z < minZ || z > maxZ) {
            return out;
        }
        const long long ix = static_cast<long long>(std::floor((x - minX) / cellSizeX));
        const long long iz = static_cast<long long>(std::floor((z - minZ) / cellSizeZ));
        const std::size_t cx = static_cast<std::size_t>(
            std::max<long long>(0, std::min<long long>(static_cast<long long>(gridW) - 1, ix)));
        const std::size_t cz = static_cast<std::size_t>(
            std::max<long long>(0, std::min<long long>(static_cast<long long>(gridH) - 1, iz)));
        const std::size_t cid = cz * gridW + cx;
        const std::uint32_t begin = cellOffsets[cid];
        const std::uint32_t end = cellOffsets[cid + 1u];

        double highestY = -std::numeric_limits<double>::infinity();
        for (std::uint32_t idx = begin; idx < end; ++idx) {
            const Tri& tri = tris[cellTriIndices[idx]];
            if (framingOnly ? !tri.isFraming : !tri.hasLayers) {
                continue;
            }
            if (std::abs(tri.detXZ) < 1e-12) {
                continue;
            }
            const double dx = x - tri.v0.x;
            const double dz = z - tri.v0.z;
            const double u = (dx * tri.cz - dz * tri.cx) / tri.detXZ;
            const double v = (dz * tri.bx - dx * tri.bz) / tri.detXZ;
            if (u < -1e-7 || v < -1e-7 || u + v > 1.0 + 1e-7) {
                continue;
            }
            const double y = tri.v0.y + u * tri.e1.y + v * tri.e2.y;
            if (std::isfinite(y) && (!out.hit || y > highestY)) {
                highestY = y;
                out.hit = true;
                out.y = y;
                out.faceIndex = tri.faceIndex;
                out.isDry = tri.isDry;
            }
        }
        return out;
    }

    // Exact double-sided first-hit raycast over rendered visible triangles (`hasLayers == true`)
    // for t in (tMin, tMax]. Uses 2D XZ DDA with exact early termination when tEnter > bestT.
    RayHit raycastFirstHit(Vec3d origin, Vec3d dir, double tMin, double tMax) const noexcept {
        RayHit best{};
        if (!valid || !(tMax > tMin) || !std::isfinite(tMin) || !std::isfinite(tMax)) {
            return best;
        }

        // Fast Y-slab reject against global terrain Y bounds.
        const double yAtMin = origin.y + tMin * dir.y;
        const double yAtMax = origin.y + tMax * dir.y;
        const double globalRayMinY = std::min(yAtMin, yAtMax);
        const double globalRayMaxY = std::max(yAtMin, yAtMax);
        if (globalRayMaxY < minY - 1e-4 || globalRayMinY > maxY + 1e-4) {
            return best;
        }

        // Intersect ray with grid XZ AABB [minX, maxX] x [minZ, maxZ].
        double tEnterBox = tMin;
        double tExitBox = tMax;
        if (std::abs(dir.x) <= 1e-15) {
            if (origin.x < minX || origin.x > maxX) {
                return best;
            }
        } else {
            const double invDx = 1.0 / dir.x;
            double tx0 = (minX - origin.x) * invDx;
            double tx1 = (maxX - origin.x) * invDx;
            if (tx0 > tx1) std::swap(tx0, tx1);
            tEnterBox = std::max(tEnterBox, tx0);
            tExitBox = std::min(tExitBox, tx1);
            if (tEnterBox > tExitBox) {
                return best;
            }
        }
        if (std::abs(dir.z) <= 1e-15) {
            if (origin.z < minZ || origin.z > maxZ) {
                return best;
            }
        } else {
            const double invDz = 1.0 / dir.z;
            double tz0 = (minZ - origin.z) * invDz;
            double tz1 = (maxZ - origin.z) * invDz;
            if (tz0 > tz1) std::swap(tz0, tz1);
            tEnterBox = std::max(tEnterBox, tz0);
            tExitBox = std::min(tExitBox, tz1);
            if (tEnterBox > tExitBox) {
                return best;
            }
        }

        const double startX = origin.x + tEnterBox * dir.x;
        const double startZ = origin.z + tEnterBox * dir.z;
        int cx = static_cast<int>(std::floor((startX - minX) / cellSizeX));
        int cz = static_cast<int>(std::floor((startZ - minZ) / cellSizeZ));
        const int maxCx = static_cast<int>(gridW) - 1;
        const int maxCz = static_cast<int>(gridH) - 1;
        cx = std::max(0, std::min(maxCx, cx));
        cz = std::max(0, std::min(maxCz, cz));

        int stepX = 0;
        double tMaxX = std::numeric_limits<double>::infinity();
        double tDeltaX = std::numeric_limits<double>::infinity();
        if (std::abs(dir.x) > 1e-15) {
            if (dir.x > 0.0) {
                stepX = 1;
                const double nextBoundX = minX + static_cast<double>(cx + 1) * cellSizeX;
                tMaxX = (nextBoundX - origin.x) / dir.x;
                tDeltaX = cellSizeX / dir.x;
            } else {
                stepX = -1;
                const double nextBoundX = minX + static_cast<double>(cx) * cellSizeX;
                tMaxX = (nextBoundX - origin.x) / dir.x;
                tDeltaX = -cellSizeX / dir.x;
            }
            if (tMaxX < tEnterBox) {
                tMaxX = tEnterBox;
            }
        }

        int stepZ = 0;
        double tMaxZ = std::numeric_limits<double>::infinity();
        double tDeltaZ = std::numeric_limits<double>::infinity();
        if (std::abs(dir.z) > 1e-15) {
            if (dir.z > 0.0) {
                stepZ = 1;
                const double nextBoundZ = minZ + static_cast<double>(cz + 1) * cellSizeZ;
                tMaxZ = (nextBoundZ - origin.z) / dir.z;
                tDeltaZ = cellSizeZ / dir.z;
            } else {
                stepZ = -1;
                const double nextBoundZ = minZ + static_cast<double>(cz) * cellSizeZ;
                tMaxZ = (nextBoundZ - origin.z) / dir.z;
                tDeltaZ = -cellSizeZ / dir.z;
            }
            if (tMaxZ < tEnterBox) {
                tMaxZ = tEnterBox;
            }
        }

        double bestT = tMax;
        double curT = tEnterBox;
        const std::size_t maxSteps = gridW + gridH + 4u;

        for (std::size_t step = 0u; step < maxSteps; ++step) {
            if (curT > bestT || curT > tExitBox) {
                break;
            }

            const std::size_t cid =
                static_cast<std::size_t>(cz) * gridW + static_cast<std::size_t>(cx);
            const std::uint32_t begin = cellOffsets[cid];
            const std::uint32_t end = cellOffsets[cid + 1u];

            const double y0 = origin.y + tMin * dir.y;
            const double y1 = origin.y + bestT * dir.y;
            const double segMinY = std::min(y0, y1) - 1e-4;
            const double segMaxY = std::max(y0, y1) + 1e-4;

            for (std::uint32_t idx = begin; idx < end; ++idx) {
                const Tri& tri = tris[cellTriIndices[idx]];
                if (!tri.hasLayers) {
                    continue;
                }
                if (tri.maxY < segMinY || tri.minY > segMaxY) {
                    continue;
                }
                const Vec3d h = cross3(dir, tri.e2);
                const double det = dot3(tri.e1, h);
                if (std::abs(det) <= 1e-12) {
                    continue;
                }
                const double invDet = 1.0 / det;
                const Vec3d s = sub3(origin, tri.v0);
                const double u = dot3(s, h) * invDet;
                if (u < -1e-7 || u > 1.0 + 1e-7) {
                    continue;
                }
                const Vec3d q = cross3(s, tri.e1);
                const double v = dot3(dir, q) * invDet;
                if (v < -1e-7 || u + v > 1.0 + 1e-7) {
                    continue;
                }
                const double t = dot3(tri.e2, q) * invDet;
                if (std::isfinite(t) && t > tMin && t <= bestT) {
                    if (!best.hit || t < bestT) {
                        bestT = t;
                        best.hit = true;
                        best.t = t;
                        best.pos = Vec3d{
                            origin.x + t * dir.x,
                            origin.y + t * dir.y,
                            origin.z + t * dir.z,
                        };
                        best.faceIndex = tri.faceIndex;
                        best.isDry = tri.isDry;
                    }
                }
            }

            if (tMaxX < tMaxZ) {
                curT = tMaxX;
                tMaxX += tDeltaX;
                cx += stepX;
                if (cx < 0 || cx > maxCx) {
                    break;
                }
            } else {
                curT = tMaxZ;
                tMaxZ += tDeltaZ;
                cz += stepZ;
                if (cz < 0 || cz > maxCz) {
                    break;
                }
            }
        }

        return best;
    }
};

struct WallSegment {
    double ax = 0.0;
    double az = 0.0;
    double bx = 0.0;
    double bz = 0.0;
    double p0x = 0.0;
    double p0y = 0.0;
    double p0z = 0.0;
    double p1x = 0.0;
    double p1y = 0.0;
    double p1z = 0.0;
    double p2x = 0.0;
    double p2y = 0.0;
    double p2z = 0.0;
    double minX = 0.0;
    double maxX = 0.0;
    double minY = 0.0;
    double maxY = 0.0;
    double minZ = 0.0;
    double maxZ = 0.0;
    std::uint32_t faceIndex = 0u;
    double panelPerpExtent = 0.0;
};

struct WallGeometryIndex {
    double weldTol = 1e-12;
    double maxPanelPerpExtent = 0.0;
    std::vector<WallSegment> segments;
    std::vector<double> prefixMaxX;

    static WallGeometryIndex build(
        const ZoneMap& zoneMap,
        const std::vector<mesh_boundary::ReconstructedWallFace>& wallFaces,
        double weldTol) {
        WallGeometryIndex geom{};
        geom.weldTol = (std::isfinite(weldTol) && weldTol > 0.0) ? weldTol : 1e-12;
        geom.segments.reserve(wallFaces.size());
        for (const auto& wf : wallFaces) {
            if (wf.faceIndex >= zoneMap.triangles.size()) {
                continue;
            }
            const auto& tri = zoneMap.triangles[wf.faceIndex];
            if (tri.vertices[0] >= zoneMap.vertices.size() ||
                tri.vertices[1] >= zoneMap.vertices.size() ||
                tri.vertices[2] >= zoneMap.vertices.size()) {
                continue;
            }
            const Point& p0 = zoneMap.vertices[tri.vertices[0]].position;
            const Point& p1 = zoneMap.vertices[tri.vertices[1]].position;
            const Point& p2 = zoneMap.vertices[tri.vertices[2]].position;
            const double p0x = static_cast<double>(p0.x);
            const double p0y = static_cast<double>(p0.y);
            const double p0z = static_cast<double>(p0.z);
            const double p1x = static_cast<double>(p1.x);
            const double p1y = static_cast<double>(p1.y);
            const double p1z = static_cast<double>(p1.z);
            const double p2x = static_cast<double>(p2.x);
            const double p2y = static_cast<double>(p2.y);
            const double p2z = static_cast<double>(p2.z);
            const double perpExtent =
                (std::isfinite(wf.panelPerpExtent) && wf.panelPerpExtent > 0.0)
                    ? wf.panelPerpExtent
                    : 0.0;
            geom.maxPanelPerpExtent = std::max(geom.maxPanelPerpExtent, perpExtent);
            geom.segments.push_back(WallSegment{
                static_cast<double>(wf.rimA.x),
                static_cast<double>(wf.rimA.y),
                static_cast<double>(wf.rimB.x),
                static_cast<double>(wf.rimB.y),
                p0x, p0y, p0z,
                p1x, p1y, p1z,
                p2x, p2y, p2z,
                std::min(p0x, std::min(p1x, p2x)),
                std::max(p0x, std::max(p1x, p2x)),
                std::min(p0y, std::min(p1y, p2y)),
                std::max(p0y, std::max(p1y, p2y)),
                std::min(p0z, std::min(p1z, p2z)),
                std::max(p0z, std::max(p1z, p2z)),
                wf.faceIndex,
                perpExtent,
            });
        }
        std::sort(geom.segments.begin(), geom.segments.end(),
                  [](const WallSegment& lhs, const WallSegment& rhs) noexcept {
                      if (lhs.minX != rhs.minX) return lhs.minX < rhs.minX;
                      if (lhs.minZ != rhs.minZ) return lhs.minZ < rhs.minZ;
                      return lhs.faceIndex < rhs.faceIndex;
                  });
        geom.prefixMaxX.resize(geom.segments.size());
        double runningMaxX = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 0u; i < geom.segments.size(); ++i) {
            runningMaxX = std::max(runningMaxX, geom.segments[i].maxX);
            geom.prefixMaxX[i] = runningMaxX;
        }
        return geom;
    }
};

struct WallBackingDetail {
    bool eyeBackedByWall = false;
    std::size_t wallFaceCount = 0u;
    double wallCoverageRatio = 0.0;
    double sliceSpanLength = 0.0;
    double spanMargin = 0.0;
    double wallMinY = 0.0;
    double wallMaxY = 0.0;
};

// Exact horizontal-plane slice check at y = eyeY along a closed-wall polygon edge, matching
// measureEdgeWallBackingAtEyeHeight in zone_capture.cpp without bridging weldTol-sized gaps.
inline WallBackingDetail measureClosedWallEyeBacking(const std::vector<BoundaryPoint2D>& polygon,
                                                     std::size_t edgeIndex,
                                                     BoundaryPoint2D eye,
                                                     double eyeY,
                                                     double edgeLen,
                                                     const WallGeometryIndex& geom) {
    WallBackingDetail result{};
    const std::size_t n = polygon.size();
    if (geom.segments.empty() || n < 3u || edgeIndex >= n ||
        !(edgeLen > 0.0) || !std::isfinite(edgeLen) || !std::isfinite(eyeY)) {
        return result;
    }

    const BoundaryPoint2D& pA = polygon[edgeIndex];
    const BoundaryPoint2D& pB = polygon[(edgeIndex + 1u == n) ? 0u : (edgeIndex + 1u)];
    const double ax = static_cast<double>(pA.x);
    const double az = static_cast<double>(pA.y);
    const double bx = static_cast<double>(pB.x);
    const double bz = static_cast<double>(pB.y);
    const double ux = (bx - ax) / edgeLen;
    const double uz = (bz - az) / edgeLen;
    const double nx = uz;
    const double nz = -ux;

    const double weldTol = std::max(geom.weldTol, 1e-12);
    const double perpTol = std::min(2.0 * weldTol, 0.25 * edgeLen);
    constexpr double kMaxWallEdgeSinAngle = 0.01;

    const double coordScale = std::max(
        1.0,
        std::max(std::max(std::abs(ax), std::abs(bx)),
                 std::max(std::abs(az), std::abs(bz))));
    const double seamEps =
        std::max(1e-9, 64.0 * coordScale * std::numeric_limits<double>::epsilon());
    const double tEye = (static_cast<double>(eye.x) - ax) * ux + (static_cast<double>(eye.y) - az) * uz;
    if (!(tEye > seamEps && tEye < edgeLen - seamEps)) {
        return result;
    }

    const double queryPad = perpTol + geom.maxPanelPerpExtent;
    const double edgeMinX = std::min(ax, bx) - queryPad;
    const double edgeMaxX = std::max(ax, bx) + queryPad;
    const double edgeMinZ = std::min(az, bz) - queryPad;
    const double edgeMaxZ = std::max(az, bz) + queryPad;

    const auto startIt = std::lower_bound(geom.prefixMaxX.begin(), geom.prefixMaxX.end(), edgeMinX);
    if (startIt == geom.prefixMaxX.end()) {
        return result;
    }

    struct SliceInterval {
        double lo = 0.0;
        double hi = 0.0;
        double minY = 0.0;
        double maxY = 0.0;
    };
    std::vector<SliceInterval> intervals;

    const std::size_t startIdx = static_cast<std::size_t>(startIt - geom.prefixMaxX.begin());
    for (std::size_t i = startIdx; i < geom.segments.size(); ++i) {
        const WallSegment& seg = geom.segments[i];
        if (seg.minX > edgeMaxX) {
            break;
        }
        if (seg.maxX < edgeMinX || seg.maxZ < edgeMinZ || seg.minZ > edgeMaxZ) {
            continue;
        }
        const double yEps = 1e-9 * std::max(1.0, std::max(std::abs(eyeY), seg.maxY - seg.minY));
        if (eyeY < seg.minY - yEps || eyeY > seg.maxY + yEps) {
            continue;
        }

        const double wdx = seg.bx - seg.ax;
        const double wdz = seg.bz - seg.az;
        const double wLen = std::hypot(wdx, wdz);
        if (!std::isfinite(wLen) || !(wLen > weldTol)) {
            continue;
        }
        const double sinAngle = std::abs(ux * (wdz / wLen) - uz * (wdx / wLen));
        if (sinAngle > kMaxWallEdgeSinAngle) {
            continue;
        }

        if (seg.panelPerpExtent > 0.0) {
            double tRimA = (seg.ax - ax) * ux + (seg.az - az) * uz;
            double dRimA = (seg.ax - ax) * nx + (seg.az - az) * nz;
            double tRimB = (seg.bx - ax) * ux + (seg.bz - az) * uz;
            double dRimB = (seg.bx - ax) * nx + (seg.bz - az) * nz;
            if (tRimA > tRimB) {
                std::swap(tRimA, tRimB);
                std::swap(dRimA, dRimB);
            }
            const double rimSpanT = tRimB - tRimA;
            if (!(rimSpanT > seamEps)) {
                continue;
            }
            const double rimOv0 = std::max(0.0, tRimA);
            const double rimOv1 = std::min(edgeLen, tRimB);
            if (!(rimOv1 - rimOv0 > seamEps)) {
                continue;
            }
            const double dRimAt0 = dRimA + ((rimOv0 - tRimA) / rimSpanT) * (dRimB - dRimA);
            const double dRimAt1 = dRimA + ((rimOv1 - tRimA) / rimSpanT) * (dRimB - dRimA);
            if (std::max(std::abs(dRimAt0), std::abs(dRimAt1)) > perpTol) {
                continue;
            }
        }

        const double vx[3] = {seg.p0x, seg.p1x, seg.p2x};
        const double vy[3] = {seg.p0y, seg.p1y, seg.p2y};
        const double vz[3] = {seg.p0z, seg.p1z, seg.p2z};

        bool haveSlice = false;
        double t0 = 0.0, d0 = 0.0, t1 = 0.0, d1 = 0.0;
        auto addSlicePoint = [&](double px, double pz) noexcept {
            const double t = (px - ax) * ux + (pz - az) * uz;
            const double d = (px - ax) * nx + (pz - az) * nz;
            if (!std::isfinite(t) || !std::isfinite(d)) {
                return;
            }
            if (!haveSlice) {
                t0 = t1 = t;
                d0 = d1 = d;
                haveSlice = true;
            } else {
                if (t < t0) {
                    t0 = t;
                    d0 = d;
                }
                if (t > t1) {
                    t1 = t;
                    d1 = d;
                }
            }
        };

        for (int e = 0; e < 3; ++e) {
            const int eNext = (e + 1) % 3;
            const double du = vy[e] - eyeY;
            const double dv = vy[eNext] - eyeY;
            if (std::abs(du) <= yEps && std::abs(dv) <= yEps) {
                addSlicePoint(vx[e], vz[e]);
                addSlicePoint(vx[eNext], vz[eNext]);
            } else if ((du <= yEps && dv >= -yEps) || (du >= -yEps && dv <= yEps)) {
                const double denom = vy[eNext] - vy[e];
                if (std::abs(denom) > 1e-15) {
                    const double alpha = std::max(0.0, std::min(1.0, (eyeY - vy[e]) / denom));
                    addSlicePoint(vx[e] + alpha * (vx[eNext] - vx[e]),
                                  vz[e] + alpha * (vz[eNext] - vz[e]));
                }
            }
        }

        if (!haveSlice) {
            continue;
        }
        const double spanT = t1 - t0;
        if (!(spanT > seamEps)) {
            continue;
        }
        const double ov0 = std::max(0.0, t0);
        const double ov1 = std::min(edgeLen, t1);
        if (!(ov1 - ov0 > seamEps)) {
            continue;
        }
        const double dAtOv0 = d0 + ((ov0 - t0) / spanT) * (d1 - d0);
        const double dAtOv1 = d0 + ((ov1 - t0) / spanT) * (d1 - d0);
        const double slicePerpTol = perpTol + seg.panelPerpExtent;
        if (std::max(std::abs(dAtOv0), std::abs(dAtOv1)) > slicePerpTol) {
            continue;
        }
        intervals.push_back(SliceInterval{ov0, ov1, seg.minY, seg.maxY});
    }

    if (intervals.empty()) {
        return result;
    }

    std::sort(intervals.begin(), intervals.end(),
              [](const SliceInterval& lhs, const SliceInterval& rhs) noexcept {
                  if (lhs.lo != rhs.lo) return lhs.lo < rhs.lo;
                  return lhs.hi < rhs.hi;
              });

    double curStart = intervals[0].lo;
    double curEnd = intervals[0].hi;
    double curMinY = intervals[0].minY;
    double curMaxY = intervals[0].maxY;
    std::size_t curFaces = 1u;

    auto acceptSpan = [&]() noexcept -> bool {
        if (curStart < tEye - seamEps && tEye + seamEps < curEnd) {
            result.eyeBackedByWall = true;
            result.wallFaceCount = curFaces;
            result.sliceSpanLength = curEnd - curStart;
            result.wallCoverageRatio = std::min(1.0, std::max(0.0, result.sliceSpanLength / edgeLen));
            result.spanMargin = std::min(tEye - curStart, curEnd - tEye);
            result.wallMinY = curMinY;
            result.wallMaxY = curMaxY;
            return true;
        }
        return false;
    };

    for (std::size_t i = 1u; i < intervals.size(); ++i) {
        if (intervals[i].lo <= curEnd + seamEps) {
            curEnd = std::max(curEnd, intervals[i].hi);
            curMinY = std::min(curMinY, intervals[i].minY);
            curMaxY = std::max(curMaxY, intervals[i].maxY);
            ++curFaces;
        } else {
            if (acceptSpan()) {
                return result;
            }
            curStart = intervals[i].lo;
            curEnd = intervals[i].hi;
            curMinY = intervals[i].minY;
            curMaxY = intervals[i].maxY;
            curFaces = 1u;
        }
    }
    (void)acceptSpan();
    return result;
}

inline bool trySnapExactPointOnEdge(double ax, double ay,
                                    double bx, double by,
                                    double targetX, double targetY,
                                    BoundaryPoint2D& outPt) noexcept {
    const BoundaryPoint2D direct{
        boundary_fog::normalizeZeroFloat(static_cast<float>(targetX)),
        boundary_fog::normalizeZeroFloat(static_cast<float>(targetY)),
    };
    if (std::isfinite(direct.x) && std::isfinite(direct.y) &&
        boundary_fog::pointOnSegmentExact(
            ax, ay, bx, by, static_cast<double>(direct.x), static_cast<double>(direct.y))) {
        outPt = direct;
        return true;
    }

    float loX = 0.f, hiX = 0.f, loY = 0.f, hiY = 0.f;
    boundary_fog::floatBracket(targetX, loX, hiX);
    boundary_fog::floatBracket(targetY, loY, hiY);
    const float xs[2] = {loX, hiX};
    const float ys[2] = {loY, hiY};

    bool found = false;
    double bestErr = std::numeric_limits<double>::infinity();
    BoundaryPoint2D bestPt{};
    for (int ix = 0; ix < 2; ++ix) {
        if (ix == 1 && xs[1] == xs[0]) continue;
        for (int iy = 0; iy < 2; ++iy) {
            if (iy == 1 && ys[1] == ys[0]) continue;
            const double cx = static_cast<double>(xs[ix]);
            const double cy = static_cast<double>(ys[iy]);
            if (!std::isfinite(cx) || !std::isfinite(cy) ||
                !boundary_fog::pointOnSegmentExact(ax, ay, bx, by, cx, cy)) {
                continue;
            }
            const double err = std::hypot(cx - targetX, cy - targetY);
            if (!found || err < bestErr) {
                found = true;
                bestErr = err;
                bestPt = BoundaryPoint2D{
                    boundary_fog::normalizeZeroFloat(xs[ix]),
                    boundary_fog::normalizeZeroFloat(ys[iy]),
                };
            }
        }
    }
    if (found) {
        outPt = bestPt;
        return true;
    }
    return false;
}

struct OpenWallDepthStats {
    std::size_t totalRays = 0u;
    std::size_t hitRays = 0u;
    std::size_t nonOpaqueHitRays = 0u;
    std::size_t visibleVis10HitRays = 0u;
    std::size_t opaqueFogHitRays = 0u;
    std::size_t beyondStartRays = 0u;
    std::size_t visibleFoggedBeyondStartRays = 0u;
    std::size_t dryBeyondStartRays = 0u;
    std::size_t bandBeforeStartRays = 0u;
    std::size_t bandFogMidRays = 0u;
    std::size_t bandFogFarRays = 0u;
    std::size_t bandNearClipCapRays = 0u;
    double minDepth = 0.0;
    double p10Depth = 0.0;
    double p25Depth = 0.0;
    double p50Depth = 0.0;
    double p75Depth = 0.0;
    double p90Depth = 0.0;
    double p95Depth = 0.0;
    double maxDepth = 0.0;
    double meanDepth = 0.0;
};

struct OpenWallSightlineStats {
    double targetFogEnd = 0.0;
    double preclipMaxQuery = 0.0;
    std::size_t colsTotal = 0u;
    std::size_t colsBeyondFarClip = 0u;
    std::size_t colsReachingFogEnd = 0u;
    std::size_t colsReachingFogEndOuterInside = 0u;
    std::size_t gridRaysBeyondFarClip = 0u;
    std::size_t gridRaysAtOrBeyondFogEnd = 0u;
    double centerPreclipDepth = 0.0;
    double medianPreclipDepth = 0.0;
    double maxPreclipDepth = 0.0;
};

struct OpenWallSeamStats {
    std::size_t nearClipHits = 0u;
    std::size_t bottomEdgeMissCols = 0u;
    std::size_t midColumnHoles = 0u;
    std::size_t playableReentryHits = 0u;
    std::size_t playableWallCrossCols = 0u;
    std::size_t prematureMeshEdgeCols = 0u;
    std::size_t outerCutoffBlankCols = 0u;
    std::size_t farClipHardSeamCols = 0u;
    double maxAdjSilhouetteJump = 0.0;

    std::size_t geomDefectCount() const noexcept {
        return nearClipHits + bottomEdgeMissCols + midColumnHoles +
               playableReentryHits + playableWallCrossCols +
               prematureMeshEdgeCols + outerCutoffBlankCols;
    }

    bool geomSeamFree() const noexcept {
        return geomDefectCount() == 0u;
    }

    bool farClipSeamFree() const noexcept {
        return farClipHardSeamCols == 0u;
    }

    std::size_t totalDefectCount() const noexcept {
        return geomDefectCount() + farClipHardSeamCols;
    }

    bool seamFree() const noexcept {
        return geomSeamFree() && farClipSeamFree();
    }
};

struct OpenWallFieldEval {
    std::size_t gridCols = 0u;
    std::size_t gridRows = 0u;
    double coveragePct = 0.0;
    double nonOpaqueCoveragePct = 0.0;
    double visibleVis10CoveragePct = 0.0;
    double opaqueFogCoveredPct = 0.0;
    double beyondStartPct = 0.0;
    double visibleFoggedBeyondStartPct = 0.0;
    double breadthBeyondStartPct = 0.0;
    double dryBeyondStartPct = 0.0;
    double meanVisBeyondStart = 0.0;
    double farClipStockFogOpacity = 0.0;
    std::size_t farClipClippedCols = 0u;
    double score = 0.0;
    bool meetsCoverageFloor = false;
    bool hasBroadVisibleFogged = false;
    bool hasBroadSightlineToFogEnd = false;
    bool hasAnySightlineToFogEnd = false;
    OpenWallDepthStats depth{};
    OpenWallSightlineStats sightline{};
    OpenWallSeamStats seams{};
};

struct OpenWallSelection {
    std::size_t edgeIndex = 0u;
    std::size_t sampleIndexOnEdge = 0u;
    double edgeT = 0.0;
    double edgeFrac = 0.5;
    double edgeLength = 0.0;
    BoundaryWallCamera wallCamera{};
    double groundY = 0.0;
    double eyeY = 0.0;
    double verifiedInwardProbeX = 0.0;
    double verifiedInwardProbeZ = 0.0;
    bool outwardOpenToInfinity = false;
    double outwardPolygonClearance = 0.0;
    double inwardPolygonDepth = 0.0;
    WallBackingDetail wallBacking{};
    std::size_t totalEdges = 0u;
    std::size_t sectionsSampled = 0u;
    std::size_t contactSamplesTested = 0u;
    std::size_t wallBackedSamples = 0u;
    std::size_t stage2Evaluated = 0u;
    std::size_t stage3Evaluated = 0u;
    std::size_t meshVerticalWallFaces = 0u;
    OpenWallFieldEval fieldEval{};
    std::string limitationsSummary;
};

struct OpenWallInput {
    const ZoneMap& zoneMap;
    const std::vector<BoundaryPoint2D>& polygon;
    const BoundaryFogPolicy& framingPolicy;
    const BoundaryFogPolicy& renderPolicy;
    const BoundaryFogPolicy& outerGroundPolicy;
    bool outerCutoffSeparated = false;
    const std::vector<bool>& visibleFaceMask;
    const std::vector<bool>& framingFaceMask;
    const std::vector<Point>& usedPoints;
    double boundsMinY = 0.0;
    double boundsMaxY = 0.0;
    double inradius = 0.0;
    double aspect = 16.0 / 9.0;
    double fovYDeg = 55.0;
    double pitchDownDeg = 10.0;
    const std::vector<mesh_boundary::ReconstructedWallFace>& reconstructedWallFaces;
    double reconstructedWeldTol = 0.0;
    // Optional reference policies used solely to select the winning open-wall camera so
    // mandatory clamped wall fog, alternate TOD modes (e.g. --fog-view dawn), and
    // --fog-view matched preserve the exact fog2071 noon open-wall camera selection while
    // evaluating final field/seam metrics under renderPolicy.
    const BoundaryFogPolicy* selectionRenderPolicy = nullptr;
    const BoundaryFogPolicy* selectionOuterGroundPolicy = nullptr;
};

inline double quantileFromSorted(const std::vector<double>& sorted, double q) noexcept {
    if (sorted.empty()) {
        return 0.0;
    }
    const double clamped = std::max(0.0, std::min(1.0, q));
    const double pos = clamped * static_cast<double>(sorted.size() - 1u);
    const std::size_t lo = static_cast<std::size_t>(std::floor(pos));
    const std::size_t hi = std::min(sorted.size() - 1u, lo + 1u);
    const double frac = pos - static_cast<double>(lo);
    return sorted[lo] + frac * (sorted[hi] - sorted[lo]);
}

inline bool verifyOutwardStepExact(const BoundaryFogPolicy& policy,
                                   BoundaryPoint2D eye,
                                   double nx,
                                   double nz,
                                   double edgeLen,
                                   double inradius,
                                   const std::optional<double>& outwardHit,
                                   const std::optional<double>& inwardHit,
                                   double& outInProbeX,
                                   double& outInProbeZ) {
    const double eyeX = static_cast<double>(eye.x);
    const double eyeZ = static_cast<double>(eye.y);
    const double coordScale = std::max(1.0, std::max(std::abs(eyeX), std::abs(eyeZ)));
    const double ulpStep = 32.0 * coordScale * static_cast<double>(std::numeric_limits<float>::epsilon());
    const double baseStep = std::min(0.25 * edgeLen, 0.02 * inradius);

    double outStep = baseStep;
    if (outwardHit.has_value() && *outwardHit > 0.0) {
        outStep = std::min(outStep, 0.25 * (*outwardHit));
    }
    outStep = std::max(outStep, ulpStep);

    double inStep = baseStep;
    if (inwardHit.has_value() && *inwardHit > 0.0) {
        inStep = std::min(inStep, 0.25 * (*inwardHit));
    }
    inStep = std::max(inStep, ulpStep);

    const BoundaryPoint2D outPt{
        static_cast<float>(eyeX + outStep * nx),
        static_cast<float>(eyeZ + outStep * nz),
    };
    const BoundaryPoint2D inPt{
        static_cast<float>(eyeX - inStep * nx),
        static_cast<float>(eyeZ - inStep * nz),
    };
    if (!std::isfinite(outPt.x) || !std::isfinite(outPt.y) ||
        !std::isfinite(inPt.x) || !std::isfinite(inPt.y)) {
        return false;
    }

    const BoundaryDistanceSample outSample = policy.measureDistance(outPt);
    const BoundaryDistanceSample inSample = policy.measureDistance(inPt);
    if (outSample.region != BoundaryRegion::Exterior || !(outSample.signedDistance < 0.f) ||
        outSample.boundaryDistance != 0.f) {
        return false;
    }
    if (inSample.region != BoundaryRegion::Interior || !(inSample.signedDistance > 0.f)) {
        return false;
    }
    outInProbeX = static_cast<double>(inPt.x);
    outInProbeZ = static_cast<double>(inPt.y);
    return true;
}

inline bool checkExactClosedWallContact(const BoundaryFogPolicy& policy,
                                        BoundaryPoint2D eye) {
    const auto& cfg = policy.viewConfig();
    const BoundaryDistanceSample dist = policy.measureDistance(eye);
    const BoundaryViewFogResult view = policy.evaluateViewFog(eye);
    const BoundaryWallSample wall = policy.evaluateWallOpacity(eye);
    return dist.region == BoundaryRegion::Boundary &&
           dist.signedDistance == 0.f &&
           dist.boundaryDistance == 0.f &&
           view.region == BoundaryRegion::Boundary &&
           view.signedDistance == 0.f &&
           view.boundaryDistance == 0.f &&
           view.blendFactor == 0.f &&
           view.fog.enabled &&
           view.fog.start == cfg.original.fogStart &&
           view.fog.end == cfg.original.fogEnd &&
           view.farClip == cfg.original.farClip &&
           view.fog.color == cfg.color &&
           wall.region == BoundaryRegion::Boundary &&
           wall.signedDistance == 0.f &&
           wall.boundaryDistance == 0.f &&
           wall.opacity == 1.f;
}

inline void computeOpenWallEyeHeight(const VisibleTriangleGrid& triGrid,
                                     const BoundaryFogPolicy& framingPolicy,
                                     const std::vector<Point>& usedPoints,
                                     double boundsMinY,
                                     double boundsMaxY,
                                     double inradius,
                                     double camX,
                                     double camZ,
                                     double outX,
                                     double outZ,
                                     double inProbeX,
                                     double inProbeZ,
                                     double& outGroundY,
                                     double& outEyeY) {
    VisibleTriangleGrid::SurfaceHit surf = triGrid.probeSurfaceXZ(camX, camZ, true);
    if (!surf.hit) {
        auto tryInteriorProbe = [&](double px, double pz) -> bool {
            const BoundaryPoint2D pt{static_cast<float>(px), static_cast<float>(pz)};
            if (!std::isfinite(pt.x) || !std::isfinite(pt.y)) {
                return false;
            }
            if (framingPolicy.measureDistance(pt).region != BoundaryRegion::Interior) {
                return false;
            }
            const auto probe = triGrid.probeSurfaceXZ(px, pz, true);
            if (probe.hit && std::isfinite(probe.y)) {
                surf = probe;
                return true;
            }
            return false;
        };
        if (!tryInteriorProbe(inProbeX, inProbeZ)) {
            static constexpr std::array<double, 3> kInwardFracs = {0.005, 0.02, 0.05};
            for (double frac : kInwardFracs) {
                const double step = frac * inradius;
                if (tryInteriorProbe(camX - outX * step, camZ - outZ * step)) {
                    break;
                }
            }
        }
    }

    double groundY = boundsMinY;
    if (surf.hit && std::isfinite(surf.y)) {
        groundY = surf.y;
    } else if (!usedPoints.empty()) {
        double bestDistSq = std::numeric_limits<double>::infinity();
        for (const Point& p : usedPoints) {
            const double dx = static_cast<double>(p.x) - camX;
            const double dz = static_cast<double>(p.z) - camZ;
            const double dSq = dx * dx + dz * dz;
            if (dSq < bestDistSq && std::isfinite(static_cast<double>(p.y))) {
                bestDistSq = dSq;
                groundY = static_cast<double>(p.y);
            }
        }
    }

    const double ySpan = std::max(0.0, boundsMaxY - boundsMinY);
    const double wallFadeWidth = static_cast<double>(framingPolicy.wallFadeWidth());
    const double baseEyeOffset =
        std::min(0.14 * wallFadeWidth, std::max(0.08 * wallFadeWidth, 0.07 * ySpan));
    double eyeY = groundY + baseEyeOffset;
    constexpr double kMaxEyeOffsetMult = 1.8;

    const std::array<double, 3> aheadSteps = {
        0.05 * wallFadeWidth,
        0.15 * wallFadeWidth,
        0.30 * wallFadeWidth,
    };
    for (double step : aheadSteps) {
        const auto aheadSurf = triGrid.probeSurfaceXZ(camX + outX * step, camZ + outZ * step, true);
        if (!aheadSurf.hit || !std::isfinite(aheadSurf.y)) {
            continue;
        }
        const double clearanceY = aheadSurf.y + 0.35 * baseEyeOffset;
        if (clearanceY > eyeY) {
            eyeY = std::min(clearanceY, groundY + kMaxEyeOffsetMult * baseEyeOffset);
        }
    }

    outGroundY = groundY;
    outEyeY = eyeY;
}

inline OpenWallFieldEval evaluateOpenWallField(const OpenWallInput& input,
                                               const BoundaryFogPolicy& evalRenderPolicy,
                                               const VisibleTriangleGrid& triGrid,
                                               const FastPolygon2D& playablePolyFast,
                                               const FastPolygon2D& outerPolyFast,
                                               std::size_t edgeIndex,
                                               BoundaryPoint2D eyeXZ,
                                               double eyeY,
                                               double groundY,
                                               double outX,
                                               double outZ,
                                               double edgeLength,
                                               const WallBackingDetail& backing,
                                               const std::optional<double>& outwardHit,
                                               std::size_t gridCols,
                                               std::size_t gridRows) {
    OpenWallFieldEval eval{};
    eval.gridCols = gridCols;
    eval.gridRows = gridRows;

    const auto& cfg = evalRenderPolicy.viewConfig();
    const double fogStart = static_cast<double>(cfg.original.fogStart);
    const double fogEnd = static_cast<double>(cfg.original.fogEnd);
    const double farClip = static_cast<double>(cfg.original.farClip);
    const double renderWallFadeWidth = static_cast<double>(evalRenderPolicy.wallFadeWidth());
    const double preclipMaxQuery = std::max(fogEnd * 1.25, farClip * 1.25);

    FogParams origFog{};
    origFog.enabled = true;
    origFog.start = cfg.original.fogStart;
    origFog.end = cfg.original.fogEnd;
    origFog.color = cfg.color;
    eval.farClipStockFogOpacity =
        static_cast<double>(evaluateLinearFogOpacity(origFog, cfg.original.farClip));

    const double actualEyeOffset = std::max(1e-4, eyeY - groundY);
    const double nearPlane = std::max(
        farClip * 1e-4,
        std::min(farClip * 0.01, std::min(0.20 * actualEyeOffset, 0.005 * input.inradius)));

    const double fovYRad = input.fovYDeg * kPi / 180.0;
    const double safeAspect = (std::isfinite(input.aspect) && input.aspect > 0.1)
        ? input.aspect
        : (16.0 / 9.0);
    const double pitchRad = input.pitchDownDeg * kPi / 180.0;
    const double cosPitch = std::cos(pitchRad);
    const double sinPitch = std::sin(pitchRad);
    const Vec3d lookDir = normalize3(
        Vec3d{outX * cosPitch, -sinPitch, outZ * cosPitch},
        Vec3d{outX, -0.17, outZ});

    CameraPose pose{};
    pose.eye = Point{eyeXZ.x, static_cast<float>(eyeY), eyeXZ.y};
    pose.lookDirection = Point{
        static_cast<float>(lookDir.x),
        static_cast<float>(lookDir.y),
        static_cast<float>(lookDir.z),
    };
    pose.up = Point{0.f, 1.f, 0.f};
    pose.convention = CameraConvention::D3DLeftHandedZeroToOne;

    PerspectiveParams persp{};
    persp.verticalFovRadians = static_cast<float>(fovYRad);
    persp.aspectRatio = static_cast<float>(safeAspect);
    persp.nearPlane = static_cast<float>(nearPlane);
    persp.farPlane = cfg.original.farClip;
    persp.convention = CameraConvention::D3DLeftHandedZeroToOne;

    CameraMatrices mats{};
    try {
        mats = buildCameraMatrices(pose, persp);
    } catch (const std::exception&) {
        return eval;
    }

    const Vec3d eye3{
        static_cast<double>(pose.eye.x),
        static_cast<double>(pose.eye.y),
        static_cast<double>(pose.eye.z),
    };
    const Vec3d camRight{mats.basis.right.x, mats.basis.right.y, mats.basis.right.z};
    const Vec3d camUp{mats.basis.up.x, mats.basis.up.y, mats.basis.up.z};
    const Vec3d camFwd{mats.basis.forward.x, mats.basis.forward.y, mats.basis.forward.z};

    const double tanHalfY = std::tan(0.5 * fovYRad);
    const double tanHalfX = tanHalfY * safeAspect;
    const double midFogThreshold = 0.5 * (fogStart + farClip);
    const double nearClipGuard = nearPlane * 1.05;
    const double farClipSoftEdge = farClip * 0.95;

    std::vector<double> postClipDepths;
    postClipDepths.reserve(gridCols * gridRows);
    std::vector<double> colSilNdcY(gridCols, -1.0);
    std::vector<bool> colHasPostClipHit(gridCols, false);
    std::vector<double> colMaxPreclipDepths;
    colMaxPreclipDepths.reserve(gridCols);

    std::size_t colsWithVisibleFoggedBeyondStart = 0u;
    double visSumBeyondStart = 0.0;
    double depthSumPostClip = 0.0;

    eval.depth.totalRays = gridCols * gridRows;
    eval.sightline.targetFogEnd = fogEnd;
    eval.sightline.preclipMaxQuery = preclipMaxQuery;
    eval.sightline.colsTotal = gridCols;

    auto makeRayDir = [&](double ndcX, double ndcY) noexcept -> Vec3d {
        const double sx = ndcX * tanHalfX;
        const double sy = ndcY * tanHalfY;
        return Vec3d{
            camFwd.x + camRight.x * sx + camUp.x * sy,
            camFwd.y + camRight.y * sx + camUp.y * sy,
            camFwd.z + camRight.z * sx + camUp.z * sy,
        };
    };

    const std::size_t centerColLo = (gridCols > 0u) ? ((gridCols - 1u) / 2u) : 0u;
    const std::size_t centerColHi = (gridCols > 0u) ? (gridCols / 2u) : 0u;
    double centerPreclipMax = 0.0;

    for (std::size_t ic = 0u; ic < gridCols; ++ic) {
        const double ndcX = -1.0 + 2.0 * (static_cast<double>(ic) + 0.5) / static_cast<double>(gridCols);

        // Horizontal ray direction for this column (at camera forward pitch = 0 projection).
        const double colHorizX = camFwd.x + camRight.x * (ndcX * tanHalfX);
        const double colHorizZ = camFwd.z + camRight.z * (ndcX * tanHalfX);
        const double colHorizLen = std::hypot(colHorizX, colHorizZ);
        const double hRayX = (colHorizLen > 1e-12) ? (colHorizX / colHorizLen) : outX;
        const double hRayZ = (colHorizLen > 1e-12) ? (colHorizZ / colHorizLen) : outZ;
        const double colCosOut = hRayX * outX + hRayZ * outZ;

        // Check whether this column's 2D outward ray crosses another edge of the closed playable wall.
        const std::optional<double> wallCross =
            playablePolyFast.rayHitDistance(edgeIndex, eye3.x, eye3.z, hRayX, hRayZ, 1e-6);
        if (wallCross.has_value()) {
            const double crossViewZApprox = (*wallCross) * std::max(0.25, colCosOut * cosPitch);
            if (crossViewZApprox < farClip) {
                ++eval.seams.playableWallCrossCols;
            }
        }

        bool colSawPostClipHit = false;
        bool colHasVisibleFogged = false;
        bool colHasOuterBlankBeforeStart = false;
        std::size_t highestPostHitRow = gridRows;
        std::size_t highestPreHitRow = gridRows;
        double highestPostHitDepth = 0.0;
        double highestPostHitCombinedFog = 0.0;
        Vec3d highestPostHitPos{};
        double colBestPreclipDepth = 0.0;
        bool colReachedFogEnd = false;
        bool colReachedFogEndOuterInside = false;

        // Scan top-to-bottom (row 0 = top of viewport, row gridRows-1 = bottom).
        for (std::size_t ir = 0u; ir < gridRows; ++ir) {
            const double ndcY = 1.0 - 2.0 * (static_cast<double>(ir) + 0.5) / static_cast<double>(gridRows);
            const Vec3d dir = makeRayDir(ndcX, ndcY);

            // Single exact raycast from t=1e-6 up to preclipMaxQuery gives near-clip, post-clip,
            // AND pre-clip first-hit simultaneously!
            const auto hit = triGrid.raycastFirstHit(eye3, dir, 1e-6, preclipMaxQuery);

            if (!hit.hit) {
                if (colSawPostClipHit) {
                    ++eval.seams.midColumnHoles;
                }
                if (ir + 1u == gridRows) {
                    ++eval.seams.bottomEdgeMissCols;
                }
                continue;
            }

            if (hit.t <= nearClipGuard) {
                ++eval.seams.nearClipHits;
                if (ir + 1u == gridRows) {
                    ++eval.seams.bottomEdgeMissCols;
                }
                continue;
            }

            if (hit.t <= farClip) {
                if (!colSawPostClipHit) {
                    colSawPostClipHit = true;
                    highestPostHitRow = ir;
                    highestPostHitDepth = hit.t;
                    highestPostHitPos = hit.pos;
                    colSilNdcY[ic] = ndcY;
                    colHasPostClipHit[ic] = true;
                }
                if (highestPreHitRow == gridRows) {
                    highestPreHitRow = ir;
                }
                colBestPreclipDepth = std::max(colBestPreclipDepth, hit.t);

                ++eval.depth.hitRays;
                postClipDepths.push_back(hit.t);
                depthSumPostClip += hit.t;

                const bool insidePlayable = playablePolyFast.contains(hit.pos.x, hit.pos.z);
                if (insidePlayable) {
                    ++eval.seams.playableReentryHits;
                }

                bool insideOuter = false;
                const double outerWallOp = outerPolyFast.evaluateWallOpacity(
                    hit.pos.x, hit.pos.z, renderWallFadeWidth, hit.t, insideOuter);
                const double distFog =
                    static_cast<double>(evaluateLinearFogOpacity(origFog, static_cast<float>(hit.t)));
                const double combinedFog = std::max(distFog, outerWallOp);
                const double vis = std::max(0.0, 1.0 - combinedFog);

                if (hit.t < fogEnd) {
                    ++eval.depth.nonOpaqueHitRays;
                } else {
                    ++eval.depth.opaqueFogHitRays;
                }
                if (vis >= 0.10) {
                    ++eval.depth.visibleVis10HitRays;
                }

                if (ir == highestPostHitRow) {
                    highestPostHitCombinedFog = combinedFog;
                }

                if (hit.t <= fogStart) {
                    ++eval.depth.bandBeforeStartRays;
                    if (outerWallOp >= 0.95) {
                        colHasOuterBlankBeforeStart = true;
                    }
                } else {
                    ++eval.depth.beyondStartRays;
                    if (hit.t <= midFogThreshold) {
                        ++eval.depth.bandFogMidRays;
                    } else {
                        ++eval.depth.bandFogFarRays;
                    }
                    if (hit.t >= farClipSoftEdge) {
                        ++eval.depth.bandNearClipCapRays;
                    }
                    if (hit.isDry) {
                        ++eval.depth.dryBeyondStartRays;
                    }
                    if (!insidePlayable && vis >= 0.10) {
                        ++eval.depth.visibleFoggedBeyondStartRays;
                        visSumBeyondStart += vis;
                        colHasVisibleFogged = true;
                    }
                }
            } else {
                // Pre-clip first-hit beyond farClip (clipped in rendered output).
                if (colSawPostClipHit) {
                    ++eval.seams.midColumnHoles;
                }
                if (ir + 1u == gridRows) {
                    ++eval.seams.bottomEdgeMissCols;
                }
                if (highestPreHitRow == gridRows) {
                    highestPreHitRow = ir;
                }
                ++eval.sightline.gridRaysBeyondFarClip;
                if (hit.t >= fogEnd - 1e-3) {
                    ++eval.sightline.gridRaysAtOrBeyondFogEnd;
                    colReachedFogEnd = true;
                    if (outerPolyFast.contains(hit.pos.x, hit.pos.z)) {
                        colReachedFogEndOuterInside = true;
                    }
                }
                colBestPreclipDepth = std::max(colBestPreclipDepth, hit.t);
            }
        }

        if (colHasVisibleFogged) {
            ++colsWithVisibleFoggedBeyondStart;
        }
        if (colHasOuterBlankBeforeStart) {
            ++eval.seams.outerCutoffBlankCols;
        }

        // Sub-pixel horizon binary search (5 steps) between highest hitting row and sky row above
        // it to capture exact pre-clip farthest unoccluded ground depth even on flat terrain.
        if (highestPreHitRow < gridRows && highestPreHitRow > 0u) {
            double ndcHit = 1.0 - 2.0 * (static_cast<double>(highestPreHitRow) + 0.5) / static_cast<double>(gridRows);
            double ndcSky = 1.0 - 2.0 * (static_cast<double>(highestPreHitRow - 1u) + 0.5) / static_cast<double>(gridRows);
            for (int b = 0; b < 5; ++b) {
                const double ndcMid = 0.5 * (ndcHit + ndcSky);
                const Vec3d midDir = makeRayDir(ndcX, ndcMid);
                const auto midHit = triGrid.raycastFirstHit(eye3, midDir, nearClipGuard, preclipMaxQuery);
                if (midHit.hit) {
                    ndcHit = ndcMid;
                    if (midHit.t > colBestPreclipDepth) {
                        colBestPreclipDepth = midHit.t;
                    }
                    if (midHit.t <= farClip) {
                        if (midHit.t >= highestPostHitDepth) {
                            highestPostHitDepth = midHit.t;
                            highestPostHitPos = midHit.pos;
                            bool insideOuterMid = false;
                            const double outerOpMid = outerPolyFast.evaluateWallOpacity(
                                midHit.pos.x, midHit.pos.z, renderWallFadeWidth, midHit.t, insideOuterMid);
                            const double distFogMid = static_cast<double>(
                                evaluateLinearFogOpacity(origFog, static_cast<float>(midHit.t)));
                            highestPostHitCombinedFog = std::max(distFogMid, outerOpMid);
                        }
                        colSilNdcY[ic] = std::max(colSilNdcY[ic], ndcMid);
                    }
                    if (midHit.t >= fogEnd - 1e-3) {
                        colReachedFogEnd = true;
                        if (outerPolyFast.contains(midHit.pos.x, midHit.pos.z)) {
                            colReachedFogEndOuterInside = true;
                        }
                    }
                } else {
                    ndcSky = ndcMid;
                }
            }
        }

        // Targeted exact 3D ground sightline test at viewZ = fogEnd (125.0) along this column.
        if (!colReachedFogEnd && colCosOut > 0.15) {
            double rTarget = fogEnd / std::max(0.15, colCosOut * cosPitch);
            for (int it = 0; it < 2; ++it) {
                const double gx = eye3.x + rTarget * hRayX;
                const double gz = eye3.z + rTarget * hRayZ;
                const auto gSurf = triGrid.probeSurfaceXZ(gx, gz, false);
                if (!gSurf.hit) {
                    rTarget = -1.0;
                    break;
                }
                const double vz = (gx - eye3.x) * camFwd.x +
                                  (gSurf.y - eye3.y) * camFwd.y +
                                  (gz - eye3.z) * camFwd.z;
                if (!(vz > 1e-3)) {
                    rTarget = -1.0;
                    break;
                }
                rTarget *= (fogEnd / vz);
            }
            if (rTarget > 0.0 && std::isfinite(rTarget)) {
                const double gx = eye3.x + rTarget * hRayX;
                const double gz = eye3.z + rTarget * hRayZ;
                const auto gSurf = triGrid.probeSurfaceXZ(gx, gz, false);
                if (gSurf.hit && std::isfinite(gSurf.y)) {
                    const ClipPoint clip = transformToClip(
                        Point{static_cast<float>(gx), static_cast<float>(gSurf.y), static_cast<float>(gz)},
                        mats.viewProjection);
                    if (clip.w > 0.f && std::isfinite(clip.x) && std::isfinite(clip.y)) {
                        const double gNdcX = static_cast<double>(clip.x) / static_cast<double>(clip.w);
                        const double gNdcY = static_cast<double>(clip.y) / static_cast<double>(clip.w);
                        if (std::abs(gNdcX) <= 1.0 && std::abs(gNdcY) <= 1.0) {
                            const Vec3d aimDir = makeRayDir(gNdcX, gNdcY);
                            const double sightTol = std::min(1.0, 0.02 * fogEnd);
                            const auto sightHit = triGrid.raycastFirstHit(
                                eye3, aimDir, nearClipGuard, preclipMaxQuery);
                            if (sightHit.hit && sightHit.t >= fogEnd - sightTol &&
                                !playablePolyFast.contains(sightHit.pos.x, sightHit.pos.z)) {
                                colBestPreclipDepth = std::max(colBestPreclipDepth, sightHit.t);
                                colReachedFogEnd = true;
                                if (outerPolyFast.contains(sightHit.pos.x, sightHit.pos.z)) {
                                    colReachedFogEndOuterInside = true;
                                }
                            }
                        }
                    }
                }
            }
        }

        // Detect premature raw mesh-edge cutoff inside farClip (terrain stops before farClip
        // with no ground continuing beyond in XZ and combined fog still < 0.95), and record
        // incomplete-fog hard far-plane clip seams when a column clips at farClip with < 95% fog.
        if (colSawPostClipHit) {
            if (colBestPreclipDepth > farClip) {
                ++eval.farClipClippedCols;
                if (highestPostHitCombinedFog < 0.95 && eval.farClipStockFogOpacity < 0.95) {
                    ++eval.seams.farClipHardSeamCols;
                }
            } else if (highestPostHitDepth < farClipSoftEdge && highestPostHitCombinedFog < 0.95) {
                const double probeStepNear = std::min(2.0, 0.05 * farClip);
                const double probeStepFar = std::min(6.0, 0.15 * farClip);
                const double step2X = highestPostHitPos.x + probeStepNear * hRayX;
                const double step2Z = highestPostHitPos.z + probeStepNear * hRayZ;
                const double step6X = highestPostHitPos.x + probeStepFar * hRayX;
                const double step6Z = highestPostHitPos.z + probeStepFar * hRayZ;
                const bool groundContinues =
                    triGrid.probeSurfaceXZ(step2X, step2Z, false).hit ||
                    triGrid.probeSurfaceXZ(step6X, step6Z, false).hit;
                if (!groundContinues) {
                    ++eval.seams.prematureMeshEdgeCols;
                }
            }
        }

        if (colBestPreclipDepth > farClip) {
            ++eval.sightline.colsBeyondFarClip;
        }
        if (colReachedFogEnd) {
            ++eval.sightline.colsReachingFogEnd;
        }
        if (colReachedFogEndOuterInside) {
            ++eval.sightline.colsReachingFogEndOuterInside;
        }
        if (ic >= centerColLo && ic <= centerColHi) {
            centerPreclipMax = std::max(centerPreclipMax, colBestPreclipDepth);
        }
        eval.sightline.maxPreclipDepth = std::max(eval.sightline.maxPreclipDepth, colBestPreclipDepth);
        colMaxPreclipDepths.push_back(colBestPreclipDepth);
    }

    // Measure max adjacent column silhouette jump to detect harsh vertical cliff/edge steps.
    for (std::size_t ic = 1u; ic < gridCols; ++ic) {
        if (colHasPostClipHit[ic - 1u] && colHasPostClipHit[ic]) {
            eval.seams.maxAdjSilhouetteJump = std::max(
                eval.seams.maxAdjSilhouetteJump,
                std::abs(colSilNdcY[ic] - colSilNdcY[ic - 1u]));
        } else if (colHasPostClipHit[ic - 1u] != colHasPostClipHit[ic]) {
            eval.seams.maxAdjSilhouetteJump = std::max(eval.seams.maxAdjSilhouetteJump, 1.0);
        }
    }

    eval.sightline.centerPreclipDepth = centerPreclipMax;
    if (!colMaxPreclipDepths.empty()) {
        std::sort(colMaxPreclipDepths.begin(), colMaxPreclipDepths.end());
        eval.sightline.medianPreclipDepth = quantileFromSorted(colMaxPreclipDepths, 0.5);
    }

    if (eval.depth.totalRays > 0u) {
        const double invTotal = 1.0 / static_cast<double>(eval.depth.totalRays);
        eval.coveragePct = 100.0 * static_cast<double>(eval.depth.hitRays) * invTotal;
        eval.nonOpaqueCoveragePct =
            100.0 * static_cast<double>(eval.depth.nonOpaqueHitRays) * invTotal;
        eval.visibleVis10CoveragePct =
            100.0 * static_cast<double>(eval.depth.visibleVis10HitRays) * invTotal;
        eval.opaqueFogCoveredPct =
            100.0 * static_cast<double>(eval.depth.opaqueFogHitRays) * invTotal;
        eval.beyondStartPct = 100.0 * static_cast<double>(eval.depth.beyondStartRays) * invTotal;
        eval.visibleFoggedBeyondStartPct =
            100.0 * static_cast<double>(eval.depth.visibleFoggedBeyondStartRays) * invTotal;
    }
    if (gridCols > 0u) {
        eval.breadthBeyondStartPct =
            100.0 * static_cast<double>(colsWithVisibleFoggedBeyondStart) / static_cast<double>(gridCols);
    }
    if (eval.depth.beyondStartRays > 0u) {
        eval.dryBeyondStartPct =
            100.0 * static_cast<double>(eval.depth.dryBeyondStartRays) /
            static_cast<double>(eval.depth.beyondStartRays);
    }
    if (eval.depth.visibleFoggedBeyondStartRays > 0u) {
        eval.meanVisBeyondStart =
            visSumBeyondStart / static_cast<double>(eval.depth.visibleFoggedBeyondStartRays);
    }

    if (!postClipDepths.empty()) {
        std::sort(postClipDepths.begin(), postClipDepths.end());
        eval.depth.minDepth = postClipDepths.front();
        eval.depth.p10Depth = quantileFromSorted(postClipDepths, 0.10);
        eval.depth.p25Depth = quantileFromSorted(postClipDepths, 0.25);
        eval.depth.p50Depth = quantileFromSorted(postClipDepths, 0.50);
        eval.depth.p75Depth = quantileFromSorted(postClipDepths, 0.75);
        eval.depth.p90Depth = quantileFromSorted(postClipDepths, 0.90);
        eval.depth.p95Depth = quantileFromSorted(postClipDepths, 0.95);
        eval.depth.maxDepth = postClipDepths.back();
        eval.depth.meanDepth = depthSumPostClip / static_cast<double>(postClipDepths.size());
    }

    const double sightline125Frac = (gridCols > 0u)
        ? (static_cast<double>(eval.sightline.colsReachingFogEnd) / static_cast<double>(gridCols))
        : 0.0;
    const double bandFogFarFrac = (eval.depth.totalRays > 0u)
        ? (static_cast<double>(eval.depth.bandFogFarRays) / static_cast<double>(eval.depth.totalRays))
        : 0.0;

    eval.meetsCoverageFloor = (eval.coveragePct >= kOpenWallTargetCoveragePct);
    eval.hasBroadVisibleFogged =
        (eval.visibleFoggedBeyondStartPct >= 8.0) && (eval.breadthBeyondStartPct >= 75.0);
    eval.hasBroadSightlineToFogEnd = (sightline125Frac >= 0.25);
    eval.hasAnySightlineToFogEnd = (eval.sightline.colsReachingFogEnd > 0u);

    const double foggedAreaTerm =
        18.0 * std::min(1.0, (eval.visibleFoggedBeyondStartPct / 100.0) / 0.28);
    const double breadthTerm = 10.0 * (eval.breadthBeyondStartPct / 100.0);
    const double sightline125Term =
        10.0 * sightline125Frac +
        4.0 * std::min(1.0, eval.sightline.medianPreclipDepth / std::max(1e-6, fogEnd));
    const double farFogDepthTerm = 6.0 * std::min(1.0, bandFogFarFrac / 0.12);
    const double coverageBalanceTerm = 5.0 * std::min(1.0, eval.coveragePct / 50.0);
    const double horizonSmoothTerm =
        3.0 * std::max(0.0, 1.0 - eval.seams.maxAdjSilhouetteJump / 0.35);
    const double wallMarginTerm =
        2.0 * std::min(1.0, backing.spanMargin / std::max(1.0, 0.05 * edgeLength)) +
        1.0 * backing.wallCoverageRatio;
    const double drySurfaceTerm = 1.5 * (eval.dryBeyondStartPct / 100.0);
    const double outwardOpenTerm = !outwardHit.has_value()
        ? 2.0
        : (2.0 * std::min(1.0, *outwardHit / std::max(1e-6, fogEnd)));

    eval.score = foggedAreaTerm + breadthTerm + sightline125Term + farFogDepthTerm +
                 coverageBalanceTerm + horizonSmoothTerm + wallMarginTerm +
                 drySurfaceTerm + outwardOpenTerm;
    return eval;
}

inline bool openWallFieldBetter(const OpenWallFieldEval& a,
                                const OpenWallFieldEval& b,
                                std::size_t edgeA, std::size_t sampleA,
                                std::size_t edgeB, std::size_t sampleB) noexcept {
    // Sort on structural geometry seams only so far-clip opacity mismatches (e.g. authentic
    // cretaceous13 farClip < fogEnd) never alter camera selection positions/angles.
    const bool seamA = a.seams.geomSeamFree();
    const bool seamB = b.seams.geomSeamFree();
    if (seamA != seamB) {
        return seamA && !seamB;
    }
    if (!seamA && !seamB) {
        const std::size_t defA = a.seams.geomDefectCount();
        const std::size_t defB = b.seams.geomDefectCount();
        if (defA != defB) {
            return defA < defB;
        }
    }
    if (a.meetsCoverageFloor != b.meetsCoverageFloor) {
        return a.meetsCoverageFloor && !b.meetsCoverageFloor;
    }
    if (a.hasBroadVisibleFogged != b.hasBroadVisibleFogged) {
        return a.hasBroadVisibleFogged && !b.hasBroadVisibleFogged;
    }
    if (a.hasBroadSightlineToFogEnd != b.hasBroadSightlineToFogEnd) {
        return a.hasBroadSightlineToFogEnd && !b.hasBroadSightlineToFogEnd;
    }
    if (a.hasAnySightlineToFogEnd != b.hasAnySightlineToFogEnd) {
        return a.hasAnySightlineToFogEnd && !b.hasAnySightlineToFogEnd;
    }
    if (a.score != b.score) {
        return a.score > b.score;
    }
    if (edgeA != edgeB) {
        return edgeA < edgeB;
    }
    return sampleA < sampleB;
}

inline std::string buildOpenWallLimitationsSummary(const OpenWallInput& input,
                                                   const OpenWallFieldEval& eval) {
    const auto& cfg = input.renderPolicy.viewConfig();
    std::ostringstream oss;
    bool first = true;
    auto append = [&](const std::string& item) {
        if (!first) oss << ";";
        first = false;
        oss << item;
    };

    if (cfg.original.farClip < cfg.original.fogEnd) {
        std::ostringstream s;
        s << std::fixed << std::setprecision(4)
          << "authentic_far_clip_" << cfg.original.farClip
          << "_below_fog_end_" << cfg.original.fogEnd
          << "_caps_linear_fog_at_" << std::setprecision(2)
          << (eval.farClipStockFogOpacity * 100.0) << "pct";
        append(s.str());
    }
    if (cfg.original.farClip > cfg.original.fogEnd && eval.depth.opaqueFogHitRays > 0u) {
        append("depth_includes_saturated_fog_beyond_fog_end");
    }
    if (!input.outerCutoffSeparated) {
        append("outer_ground_cutoff_not_separated_from_playable_wall");
    }
    if (!eval.meetsCoverageFloor) {
        std::ostringstream s;
        s << std::fixed << std::setprecision(2)
          << "est_coverage_" << eval.coveragePct << "pct_below_30.87pct_target";
        append(s.str());
    }
    if (!eval.seams.geomSeamFree()) {
        std::ostringstream s;
        s << "residual_geom_seam_defects=" << eval.seams.geomDefectCount();
        append(s.str());
    }
    if (!eval.seams.farClipSeamFree()) {
        std::ostringstream s;
        s << "far_clip_hard_seam_cols=" << eval.seams.farClipHardSeamCols;
        append(s.str());
    }
    if (!eval.hasAnySightlineToFogEnd) {
        std::ostringstream s;
        s << std::fixed << std::setprecision(2)
          << "no_unoccluded_preclip_ground_sightline_to_" << cfg.original.fogEnd
          << "_max_preclip=" << eval.sightline.maxPreclipDepth;
        append(s.str());
    }
    if (first) {
        return "none";
    }
    return oss.str();
}

inline OpenWallSelection selectOpenWallCamera(const OpenWallInput& input) {
    const std::size_t n = input.polygon.size();
    if (n < 3u) {
        throw std::runtime_error("--fog-view open requires a closed boundary polygon with at least 3 vertices");
    }
    if (input.reconstructedWallFaces.empty()) {
        throw std::runtime_error("--fog-view open requires reconstructed closed vertical wall faces");
    }

    const double signedArea = input.renderPolicy.polygon().signedArea();
    if (!std::isfinite(signedArea) || !(std::abs(signedArea) > 0.0)) {
        throw std::runtime_error("--fog-view open requires non-degenerate closed boundary polygon area");
    }

    const VisibleTriangleGrid triGrid =
        VisibleTriangleGrid::build(input.zoneMap, input.visibleFaceMask, input.framingFaceMask);
    if (!triGrid.valid) {
        throw std::runtime_error("--fog-view open found no visible terrain triangles to evaluate");
    }
    const WallGeometryIndex wallGeom =
        WallGeometryIndex::build(input.zoneMap, input.reconstructedWallFaces, input.reconstructedWeldTol);
    if (wallGeom.segments.empty()) {
        throw std::runtime_error("--fog-view open found no valid reconstructed vertical wall segments");
    }

    const BoundaryFogPolicy& selRenderPolicy =
        input.selectionRenderPolicy ? *input.selectionRenderPolicy : input.renderPolicy;
    const BoundaryFogPolicy& selOuterPolicy =
        input.selectionOuterGroundPolicy ? *input.selectionOuterGroundPolicy : input.outerGroundPolicy;
    const bool hasDistinctSelectionPolicy =
        (input.selectionRenderPolicy != nullptr || input.selectionOuterGroundPolicy != nullptr);

    const FastPolygon2D playablePolyFast = FastPolygon2D::build(input.polygon);
    const FastPolygon2D selOuterPolyFast = FastPolygon2D::build(selOuterPolicy.polygon().vertices());

    struct BackedContactSample {
        std::size_t edgeIndex = 0u;
        std::size_t sampleIndex = 0u;
        double edgeT = 0.0;
        double edgeFrac = 0.5;
        double edgeLen = 0.0;
        BoundaryPoint2D eyeXZ{};
        BoundaryPoint2D outwardF{};
        double outX = 0.0;
        double outZ = 1.0;
        double groundY = 0.0;
        double eyeY = 0.0;
        double inProbeX = 0.0;
        double inProbeZ = 0.0;
        std::optional<double> outwardHit;
        std::optional<double> inwardHit;
        WallBackingDetail backing{};
    };

    std::vector<BackedContactSample> backedSamples;
    std::size_t sectionsSampled = 0u;
    std::size_t contactSamplesTested = 0u;

    const double targetSpacing = std::max(4.0, std::min(8.0, 0.03 * std::max(1.0, input.inradius)));
    static constexpr std::array<double, 7> kDyadicFracs = {
        0.5, 0.25, 0.75, 0.125, 0.375, 0.625, 0.875,
    };

    // Stage 1: Sample along every closed wall section and collect exact eye-height-backed contacts.
    for (std::size_t e = 0u; e < n; ++e) {
        const BoundaryPoint2D& pA = input.polygon[e];
        const BoundaryPoint2D& pB = input.polygon[(e + 1u == n) ? 0u : (e + 1u)];
        const double ax = static_cast<double>(pA.x);
        const double az = static_cast<double>(pA.y);
        const double bx = static_cast<double>(pB.x);
        const double bz = static_cast<double>(pB.y);
        const double dx = bx - ax;
        const double dz = bz - az;
        const double edgeLen = std::hypot(dx, dz);
        if (!std::isfinite(edgeLen) || !(edgeLen > 0.0)) {
            continue;
        }
        const double ux = dx / edgeLen;
        const double uz = dz / edgeLen;

        const double outXD = boundary_fog::clampVal(
            (signedArea > 0.0) ? (dz / edgeLen) : (-dz / edgeLen), -1.0, 1.0);
        const double outZD = boundary_fog::clampVal(
            (signedArea > 0.0) ? (-dx / edgeLen) : (dx / edgeLen), -1.0, 1.0);
        const BoundaryPoint2D outwardF{
            boundary_fog::normalizeZeroFloat(static_cast<float>(outXD)),
            boundary_fog::normalizeZeroFloat(static_cast<float>(outZD)),
        };
        const double outFLen = std::hypot(static_cast<double>(outwardF.x), static_cast<double>(outwardF.y));
        if (!std::isfinite(outFLen) || !(outFLen > 0.0)) {
            continue;
        }
        const double outX = static_cast<double>(outwardF.x) / outFLen;
        const double outZ = static_cast<double>(outwardF.y) / outFLen;

        const double coordScale = std::max(
            1.0,
            std::max(std::max(std::abs(ax), std::abs(bx)),
                     std::max(std::abs(az), std::abs(bz))));
        const double seamEps =
            std::max(1e-9, 64.0 * coordScale * std::numeric_limits<double>::epsilon());

        std::vector<double> fracs;
        if (edgeLen <= 3.0) {
            fracs.push_back(0.5);
        } else {
            const std::size_t uniformCount = static_cast<std::size_t>(
                std::max(3.0, std::min(31.0, std::ceil(edgeLen / targetSpacing) - 1.0)));
            fracs.reserve(uniformCount + kDyadicFracs.size());
            for (std::size_t k = 1u; k <= uniformCount; ++k) {
                fracs.push_back(static_cast<double>(k) / static_cast<double>(uniformCount + 1u));
            }
            for (double df : kDyadicFracs) {
                if (edgeLen * df > 1.0 && edgeLen * (1.0 - df) > 1.0) {
                    fracs.push_back(df);
                }
            }
            std::sort(fracs.begin(), fracs.end());
        }

        std::vector<BoundaryPoint2D> edgePoints;
        edgePoints.reserve(fracs.size());
        for (double frac : fracs) {
            BoundaryPoint2D pt{};
            if (!trySnapExactPointOnEdge(ax, az, bx, bz, ax + frac * dx, az + frac * dz, pt)) {
                continue;
            }
            const double tEye = (static_cast<double>(pt.x) - ax) * ux + (static_cast<double>(pt.y) - az) * uz;
            if (!(tEye > seamEps && tEye < edgeLen - seamEps)) {
                continue;
            }
            bool duplicate = false;
            for (const BoundaryPoint2D& prev : edgePoints) {
                if (prev.x == pt.x && prev.y == pt.y) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                edgePoints.push_back(pt);
            }
        }
        if (edgePoints.empty()) {
            continue;
        }
        ++sectionsSampled;

        for (std::size_t si = 0u; si < edgePoints.size(); ++si) {
            const BoundaryPoint2D eyeXZ = edgePoints[si];
            ++contactSamplesTested;
            if (!checkExactClosedWallContact(selRenderPolicy, eyeXZ)) {
                continue;
            }
            const double eyeX = static_cast<double>(eyeXZ.x);
            const double eyeZ = static_cast<double>(eyeXZ.y);
            const double rayMinT = std::max(1e-6, seamEps);
            const std::optional<double> outwardHit =
                playablePolyFast.rayHitDistance(e, eyeX, eyeZ, outX, outZ, rayMinT);
            const std::optional<double> inwardHit =
                playablePolyFast.rayHitDistance(e, eyeX, eyeZ, -outX, -outZ, rayMinT);

            double inProbeX = eyeX;
            double inProbeZ = eyeZ;
            if (!verifyOutwardStepExact(
                    selRenderPolicy, eyeXZ, outX, outZ, edgeLen, input.inradius,
                    outwardHit, inwardHit, inProbeX, inProbeZ)) {
                continue;
            }

            double groundY = 0.0;
            double eyeY = 0.0;
            computeOpenWallEyeHeight(
                triGrid, input.framingPolicy, input.usedPoints,
                input.boundsMinY, input.boundsMaxY, input.inradius,
                eyeX, eyeZ, outX, outZ, inProbeX, inProbeZ, groundY, eyeY);
            if (!std::isfinite(groundY) || !std::isfinite(eyeY) ||
                !std::isfinite(static_cast<float>(eyeY))) {
                continue;
            }

            const double camEyeY = static_cast<double>(static_cast<float>(eyeY));
            const WallBackingDetail backing = measureClosedWallEyeBacking(
                input.polygon, e, eyeXZ, camEyeY, edgeLen, wallGeom);
            if (!backing.eyeBackedByWall) {
                continue;
            }

            const double tEye = (eyeX - ax) * ux + (eyeZ - az) * uz;
            backedSamples.push_back(BackedContactSample{
                e,
                si,
                tEye,
                tEye / edgeLen,
                edgeLen,
                eyeXZ,
                outwardF,
                outX,
                outZ,
                groundY,
                eyeY,
                inProbeX,
                inProbeZ,
                outwardHit,
                inwardHit,
                backing,
            });
        }
    }

    if (backedSamples.empty()) {
        std::ostringstream oss;
        oss << "--fog-view open found no actual measured eye-height wall-backed contact on closed wall "
            << "(edges=" << n
            << ", sections_sampled=" << sectionsSampled
            << ", contact_samples_tested=" << contactSamplesTested
            << ", wall_faces=" << wallGeom.segments.size() << ")";
        throw std::runtime_error(oss.str());
    }

    // Build bounded Stage-2 evaluation list (keep all up to 768; otherwise prioritize open-outward
    // samples and stratify evenly around the entire perimeter).
    constexpr std::size_t kMaxStage2Eval = 768u;
    std::vector<std::size_t> stage2Indices;
    if (backedSamples.size() <= kMaxStage2Eval) {
        stage2Indices.resize(backedSamples.size());
        for (std::size_t i = 0u; i < backedSamples.size(); ++i) {
            stage2Indices[i] = i;
        }
    } else {
        const double fogEnd = static_cast<double>(selRenderPolicy.viewConfig().original.fogEnd);
        std::vector<std::size_t> openPool;
        std::vector<std::size_t> closedPool;
        openPool.reserve(backedSamples.size());
        for (std::size_t i = 0u; i < backedSamples.size(); ++i) {
            if (!backedSamples[i].outwardHit.has_value() || *backedSamples[i].outwardHit >= fogEnd) {
                openPool.push_back(i);
            } else {
                closedPool.push_back(i);
            }
        }
        const auto& primaryPool = !openPool.empty() ? openPool : closedPool;
        if (primaryPool.size() <= kMaxStage2Eval) {
            stage2Indices = primaryPool;
        } else {
            stage2Indices.reserve(kMaxStage2Eval);
            for (std::size_t s = 0u; s < kMaxStage2Eval; ++s) {
                stage2Indices.push_back(primaryPool[(s * primaryPool.size()) / kMaxStage2Eval]);
            }
        }
    }

    // Stage 2: Coarse 3D first-hit field evaluation across all selected wall-backed samples.
    constexpr std::size_t kStage2Cols = 24u;
    constexpr std::size_t kStage2Rows = 14u;
    struct Stage2Result {
        std::size_t sampleIdx = 0u;
        OpenWallFieldEval eval{};
    };
    std::vector<Stage2Result> stage2Results;
    stage2Results.reserve(stage2Indices.size());
    for (std::size_t idx : stage2Indices) {
        const BackedContactSample& s = backedSamples[idx];
        OpenWallFieldEval ev = evaluateOpenWallField(
            input, selRenderPolicy, triGrid, playablePolyFast, selOuterPolyFast,
            s.edgeIndex, s.eyeXZ, s.eyeY, s.groundY, s.outX, s.outZ,
            s.edgeLen, s.backing, s.outwardHit, kStage2Cols, kStage2Rows);
        stage2Results.push_back(Stage2Result{idx, std::move(ev)});
    }

    std::sort(stage2Results.begin(), stage2Results.end(),
              [&](const Stage2Result& lhs, const Stage2Result& rhs) noexcept {
                  const auto& a = backedSamples[lhs.sampleIdx];
                  const auto& b = backedSamples[rhs.sampleIdx];
                  return openWallFieldBetter(
                      lhs.eval, rhs.eval, a.edgeIndex, a.sampleIndex, b.edgeIndex, b.sampleIndex);
              });

    // Stage 3: High-resolution 64x36 first-hit evaluation on top finalists.
    constexpr std::size_t kStage3Cols = 64u;
    constexpr std::size_t kStage3Rows = 36u;
    constexpr std::size_t kMaxStage3Finalists = 16u;
    const std::size_t finalistCount = std::min(kMaxStage3Finalists, stage2Results.size());

    struct Stage3Result {
        std::size_t sampleIdx = 0u;
        OpenWallFieldEval eval{};
    };
    std::vector<Stage3Result> stage3Results;
    stage3Results.reserve(finalistCount);
    for (std::size_t i = 0u; i < finalistCount; ++i) {
        const std::size_t idx = stage2Results[i].sampleIdx;
        const BackedContactSample& s = backedSamples[idx];
        OpenWallFieldEval ev = evaluateOpenWallField(
            input, selRenderPolicy, triGrid, playablePolyFast, selOuterPolyFast,
            s.edgeIndex, s.eyeXZ, s.eyeY, s.groundY, s.outX, s.outZ,
            s.edgeLen, s.backing, s.outwardHit, kStage3Cols, kStage3Rows);
        stage3Results.push_back(Stage3Result{idx, std::move(ev)});
    }

    std::sort(stage3Results.begin(), stage3Results.end(),
              [&](const Stage3Result& lhs, const Stage3Result& rhs) noexcept {
                  const auto& a = backedSamples[lhs.sampleIdx];
                  const auto& b = backedSamples[rhs.sampleIdx];
                  return openWallFieldBetter(
                      lhs.eval, rhs.eval, a.edgeIndex, a.sampleIndex, b.edgeIndex, b.sampleIndex);
              });

    const Stage3Result& winner = stage3Results.front();
    const BackedContactSample& winSample = backedSamples[winner.sampleIdx];

    OpenWallFieldEval finalEval = winner.eval;
    if (hasDistinctSelectionPolicy) {
        const FastPolygon2D activeOuterPolyFast =
            FastPolygon2D::build(input.outerGroundPolicy.polygon().vertices());
        finalEval = evaluateOpenWallField(
            input, input.renderPolicy, triGrid, playablePolyFast, activeOuterPolyFast,
            winSample.edgeIndex, winSample.eyeXZ, winSample.eyeY, winSample.groundY,
            winSample.outX, winSample.outZ, winSample.edgeLen, winSample.backing,
            winSample.outwardHit, kStage3Cols, kStage3Rows);
    }

    OpenWallSelection sel{};
    sel.edgeIndex = winSample.edgeIndex;
    sel.sampleIndexOnEdge = winSample.sampleIndex;
    sel.edgeT = winSample.edgeT;
    sel.edgeFrac = winSample.edgeFrac;
    sel.edgeLength = winSample.edgeLen;
    sel.wallCamera = BoundaryWallCamera{winSample.eyeXZ, winSample.outwardF};
    sel.groundY = winSample.groundY;
    sel.eyeY = winSample.eyeY;
    sel.verifiedInwardProbeX = winSample.inProbeX;
    sel.verifiedInwardProbeZ = winSample.inProbeZ;
    sel.outwardOpenToInfinity = !winSample.outwardHit.has_value();
    sel.outwardPolygonClearance = winSample.outwardHit.has_value()
        ? *winSample.outwardHit
        : std::numeric_limits<double>::infinity();
    sel.inwardPolygonDepth = winSample.inwardHit.has_value() ? *winSample.inwardHit : 0.0;
    sel.wallBacking = winSample.backing;
    sel.totalEdges = n;
    sel.sectionsSampled = sectionsSampled;
    sel.contactSamplesTested = contactSamplesTested;
    sel.wallBackedSamples = backedSamples.size();
    sel.stage2Evaluated = stage2Results.size();
    sel.stage3Evaluated = stage3Results.size();
    sel.meshVerticalWallFaces = wallGeom.segments.size();
    sel.fieldEval = std::move(finalEval);
    sel.limitationsSummary = buildOpenWallLimitationsSummary(input, sel.fieldEval);
    return sel;
}

} // namespace open_wall
} // namespace detail
} // namespace pp
