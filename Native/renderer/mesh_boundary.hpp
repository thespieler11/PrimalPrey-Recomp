#pragma once

#include "core/boundary_fog.hpp"
#include "core/zone.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp {

struct MeshBoundary {
    std::vector<BoundaryPoint2D> polygon;
    std::vector<std::uint32_t> visibleFaces;
};

namespace detail {
namespace mesh_boundary {

template <typename T>
constexpr T minVal(T a, T b) noexcept {
    return (b < a) ? b : a;
}

template <typename T>
constexpr T maxVal(T a, T b) noexcept {
    return (a < b) ? b : a;
}

inline float canonicalZero(float v) noexcept {
    return (v == 0.f) ? 0.f : v;
}

inline BoundaryPoint2D toXZ(const Point& p) noexcept {
    return BoundaryPoint2D{canonicalZero(p.x), canonicalZero(p.z)};
}

struct Point2DLess {
    bool operator()(const BoundaryPoint2D& a, const BoundaryPoint2D& b) const noexcept {
        return (a.x < b.x) || (a.x == b.x && a.y < b.y);
    }
};

inline std::pair<std::size_t, std::size_t> canonicalEdge(std::size_t u, std::size_t v) noexcept {
    return (u < v) ? std::make_pair(u, v) : std::make_pair(v, u);
}

inline char asciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

inline bool containsAsciiCaseInsensitive(std::string_view hay, std::string_view ndl) noexcept {
    if (ndl.empty() || hay.size() < ndl.size()) return false;
    for (std::size_t i = 0u; i + ndl.size() <= hay.size(); ++i) {
        std::size_t j = 0u;
        for (; j < ndl.size(); ++j) {
            if (asciiLower(hay[i + j]) != asciiLower(ndl[j])) break;
        }
        if (j == ndl.size()) return true;
    }
    return false;
}

inline bool startsWithAsciiCaseInsensitive(std::string_view hay, std::string_view prefix) noexcept {
    if (hay.size() < prefix.size()) return false;
    for (std::size_t i = 0u; i < prefix.size(); ++i) {
        if (asciiLower(hay[i]) != asciiLower(prefix[i])) return false;
    }
    return true;
}

// Extract the material token from Section 15 names such as "GroundTexture-transparent--24-0"
// or "GroundTexture-water--24-0", falling back to the full string for synthetic labels.
inline std::string_view extractGroundMaterialToken(std::string_view rawName) noexcept {
    constexpr std::string_view kPrefix = "groundtexture-";
    std::string_view token = rawName;
    if (startsWithAsciiCaseInsensitive(token, kPrefix)) {
        token.remove_prefix(kPrefix.size());
        const std::size_t doubleDash = token.find("--");
        if (doubleDash != std::string_view::npos) {
            token = token.substr(0u, doubleDash);
        } else {
            const std::size_t dash24 = token.rfind("-24-");
            if (dash24 != std::string_view::npos) token = token.substr(0u, dash24);
        }
    }
    return token;
}

enum TextureMaterialBits : std::uint8_t {
    kTexTransparent = 1u,
    kTexWater = 2u,
    kTexLiquid = 4u,
    kTexQuicksand = 8u,
    kTexLava = 16u,
};

struct ZoneMaterialMetadata {
    std::vector<std::uint8_t> textureFlags;
    // True when Section 23 triangles carry the SMAP mode-2 render-eligibility bit (code & 1)
    // verified at 004FB008/004FB7EA (terrain code=7, water code=0x43 vs non-rendered 2/0x26).
    bool hasFaceCodeMetadata = false;
    bool hasTransparentTexture = false;
};

struct FaceMaterialInfo {
    bool allTransparentTex = false;
    bool anyTransparentTex = false;
    bool anyWaterTex = false;
    bool anyLiquidTex = false;
    bool anyQuicksandTex = false;
    bool anyLavaTex = false;
    bool hasSolidTex = false;
    bool isNonRenderedCode = false;
    bool isWaterCode = false;
    bool isWaterSurface = false;
};

inline ZoneMaterialMetadata classifyZoneMaterials(const ZoneMap& mesh) {
    ZoneMaterialMetadata meta{};
    meta.textureFlags.assign(mesh.textures.size(), 0u);
    for (std::size_t t = 0u; t < mesh.textures.size(); ++t) {
        const std::string_view token = extractGroundMaterialToken(mesh.textures[t]);
        std::uint8_t flags = 0u;
        if (containsAsciiCaseInsensitive(token, "transparent")) {
            flags |= kTexTransparent;
            meta.hasTransparentTexture = true;
        }
        if (containsAsciiCaseInsensitive(token, "water")) {
            flags |= static_cast<std::uint8_t>(kTexWater | kTexLiquid);
        }
        if (containsAsciiCaseInsensitive(token, "quicksand")) {
            flags |= kTexQuicksand;
        }
        if (containsAsciiCaseInsensitive(token, "lava")) {
            flags |= kTexLava;
        }
        if (containsAsciiCaseInsensitive(token, "lava") ||
            containsAsciiCaseInsensitive(token, "liquid")) {
            flags |= kTexLiquid;
        }
        meta.textureFlags[t] = flags;
    }
    for (const auto& tri : mesh.triangles) {
        if ((tri.code & 1u) != 0u) {
            meta.hasFaceCodeMetadata = true;
            break;
        }
    }
    return meta;
}

inline FaceMaterialInfo classifyFaceMaterial(const ZoneMap::Triangle& tri,
                                             const ZoneMaterialMetadata& meta) noexcept {
    FaceMaterialInfo info{};
    info.allTransparentTex = !tri.layers.empty();
    info.hasSolidTex = tri.layers.empty();
    for (unsigned tid : tri.layers) {
        const std::uint8_t f = (tid < meta.textureFlags.size()) ? meta.textureFlags[tid] : 0u;
        const bool isT = (f & kTexTransparent) != 0u;
        const bool isW = (f & kTexWater) != 0u;
        const bool isL = (f & kTexLiquid) != 0u;
        const bool isQ = (f & kTexQuicksand) != 0u;
        const bool isLava = (f & kTexLava) != 0u;
        info.anyTransparentTex = info.anyTransparentTex || isT;
        info.allTransparentTex = info.allTransparentTex && isT;
        info.anyWaterTex = info.anyWaterTex || isW;
        info.anyLiquidTex = info.anyLiquidTex || isL;
        info.anyQuicksandTex = info.anyQuicksandTex || isQ;
        info.anyLavaTex = info.anyLavaTex || isLava;
        if (!isT && !isL) info.hasSolidTex = true;
    }
    info.isNonRenderedCode = meta.hasFaceCodeMetadata && ((tri.code & 1u) == 0u);
    // Verified across real zones (HUNT_SUBSETS.md): code 0x43 (67) marks water faces.
    info.isWaterCode = meta.hasFaceCodeMetadata && (tri.code == 0x43u);
    info.isWaterSurface = info.isWaterCode || (info.anyWaterTex && !info.hasSolidTex);
    return info;
}

enum class BoundaryExtractionMethod : std::uint8_t {
    UprightVerticalLoop = 0,
    WallMeshCylinder = 1,
    WallMeshPanelLoop = 2,
};

inline const char* boundaryExtractionMethodLabel(BoundaryExtractionMethod method) noexcept {
    switch (method) {
        case BoundaryExtractionMethod::UprightVerticalLoop: return "upright_vertical_loop";
        case BoundaryExtractionMethod::WallMeshCylinder: return "wall_mesh_cylinder";
        case BoundaryExtractionMethod::WallMeshPanelLoop: return "wall_mesh_panel_loop";
    }
    return "upright_vertical_loop";
}

struct ReconstructedWallFace {
    std::uint32_t faceIndex = 0u;
    BoundaryPoint2D rimA{};
    BoundaryPoint2D rimB{};
    double panelPerpExtent = 0.0;
};

struct MeasuredOpenStrip {
    std::size_t componentIndex = 0u;
    std::vector<BoundaryPoint2D> bottomRimXZ;
    std::vector<BoundaryPoint2D> topRimXZ;
    std::vector<ReconstructedWallFace> wallFaces;
};

struct MeshBoundaryDetailed {
    MeshBoundary boundary;
    BoundaryExtractionMethod method = BoundaryExtractionMethod::UprightVerticalLoop;
    std::vector<ReconstructedWallFace> wallFaces;
    double weldTol = 0.0;
    std::size_t candidateWallFaces = 0u;
    std::size_t wallComponentCount = 0u;
};

struct MeshBoundsInfo {
    double minX = 0.0, maxX = 0.0;
    double minY = 0.0, maxY = 0.0;
    double minZ = 0.0, maxZ = 0.0;
    double xzSpan = 0.0, ySpan = 0.0;
    double maxAbsXZ = 0.0, maxAbsY = 0.0;
    double weldTol = 0.0, baseHeightTol = 0.0;
};

inline MeshBoundsInfo computeMeshBounds(const ZoneMap& mesh) {
    if (mesh.triangles.empty()) {
        throw std::runtime_error("mesh has no triangles for boundary extraction");
    }
    if (mesh.triangles.size() > static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)())) {
        throw std::runtime_error("mesh triangle count exceeds uint32_t range");
    }

    double minX = std::numeric_limits<double>::infinity();
    double maxX = -std::numeric_limits<double>::infinity();
    double minY = std::numeric_limits<double>::infinity();
    double maxY = -std::numeric_limits<double>::infinity();
    double minZ = std::numeric_limits<double>::infinity();
    double maxZ = -std::numeric_limits<double>::infinity();

    for (const auto& tri : mesh.triangles) {
        for (unsigned vIdx : tri.vertices) {
            if (vIdx >= mesh.vertices.size()) {
                throw std::runtime_error("mesh triangle vertex index out of range");
            }
            const Point& p = mesh.vertices[vIdx].position;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                throw std::runtime_error("mesh contains non-finite vertex position");
            }
            minX = minVal(minX, static_cast<double>(p.x));
            maxX = maxVal(maxX, static_cast<double>(p.x));
            minY = minVal(minY, static_cast<double>(p.y));
            maxY = maxVal(maxY, static_cast<double>(p.y));
            minZ = minVal(minZ, static_cast<double>(p.z));
            maxZ = maxVal(maxZ, static_cast<double>(p.z));
        }
    }

    const double xzSpan = std::hypot(maxX - minX, maxZ - minZ);
    const double ySpan = maxY - minY;
    if (!std::isfinite(xzSpan) || !(xzSpan > 0.0) || !std::isfinite(ySpan) || !(ySpan > 0.0)) {
        throw std::runtime_error("mesh has degenerate spatial extent for boundary extraction");
    }

    const double maxAbsXZ = maxVal(maxVal(std::abs(minX), std::abs(maxX)),
                                   maxVal(std::abs(minZ), std::abs(maxZ)));
    const double maxAbsY = maxVal(std::abs(minY), std::abs(maxY));
    constexpr double kFloatEps = static_cast<double>(std::numeric_limits<float>::epsilon());

    MeshBoundsInfo out{};
    out.minX = minX;
    out.maxX = maxX;
    out.minY = minY;
    out.maxY = maxY;
    out.minZ = minZ;
    out.maxZ = maxZ;
    out.xzSpan = xzSpan;
    out.ySpan = ySpan;
    out.maxAbsXZ = maxAbsXZ;
    out.maxAbsY = maxAbsY;
    out.weldTol = maxVal(1e-5 * xzSpan, 32.0 * maxAbsXZ * kFloatEps);
    out.baseHeightTol = maxVal(16.0 * maxAbsY * kFloatEps, maxVal(1e-6 * ySpan, 1e-7));
    return out;
}

struct TriangleWallGeom {
    double absNy = 0.0;
    double absNyRatio = 1.0;
    double xzLen = 0.0;
    double yHeight = 0.0;
    BoundaryPoint2D longestA{};
    BoundaryPoint2D longestB{};
};

inline bool computeTriangleWallGeom(const ZoneMap& mesh,
                                    const ZoneMap::Triangle& tri,
                                    const MeshBoundsInfo& b,
                                    TriangleWallGeom& out) noexcept {
    const Point& p0 = mesh.vertices[tri.vertices[0]].position;
    const Point& p1 = mesh.vertices[tri.vertices[1]].position;
    const Point& p2 = mesh.vertices[tri.vertices[2]].position;

    const double e1x = static_cast<double>(p1.x) - static_cast<double>(p0.x);
    const double e1y = static_cast<double>(p1.y) - static_cast<double>(p0.y);
    const double e1z = static_cast<double>(p1.z) - static_cast<double>(p0.z);
    const double e2x = static_cast<double>(p2.x) - static_cast<double>(p0.x);
    const double e2y = static_cast<double>(p2.y) - static_cast<double>(p0.y);
    const double e2z = static_cast<double>(p2.z) - static_cast<double>(p0.z);

    const double nx = e1y * e2z - e1z * e2y;
    const double ny = e1z * e2x - e1x * e2z;
    const double nz = e1x * e2y - e1y * e2x;
    const double nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (!std::isfinite(nLen) || !(nLen > 0.0)) return false;

    const double d01 = std::hypot(static_cast<double>(p1.x) - static_cast<double>(p0.x),
                                  static_cast<double>(p1.z) - static_cast<double>(p0.z));
    const double d12 = std::hypot(static_cast<double>(p2.x) - static_cast<double>(p1.x),
                                  static_cast<double>(p2.z) - static_cast<double>(p1.z));
    const double d20 = std::hypot(static_cast<double>(p0.x) - static_cast<double>(p2.x),
                                  static_cast<double>(p0.z) - static_cast<double>(p2.z));

    double xzLen = d01;
    BoundaryPoint2D segA = toXZ(p0), segB = toXZ(p1);
    if (d12 > xzLen) {
        xzLen = d12;
        segA = toXZ(p1);
        segB = toXZ(p2);
    }
    if (d20 > xzLen) {
        xzLen = d20;
        segA = toXZ(p2);
        segB = toXZ(p0);
    }
    if (!std::isfinite(xzLen) || !(xzLen > b.weldTol)) return false;

    const double triMinY = minVal(static_cast<double>(p0.y),
                                  minVal(static_cast<double>(p1.y), static_cast<double>(p2.y)));
    const double triMaxY = maxVal(static_cast<double>(p0.y),
                                  maxVal(static_cast<double>(p1.y), static_cast<double>(p2.y)));
    const double yHeight = triMaxY - triMinY;
    if (!(yHeight > maxVal(b.baseHeightTol, 1e-6 * xzLen))) return false;

    out = TriangleWallGeom{std::abs(ny), std::abs(ny) / nLen, xzLen, yHeight, segA, segB};
    return true;
}

inline double pointToLinePerpDistanceXZ(const Point& p,
                                        const BoundaryPoint2D& a,
                                        const BoundaryPoint2D& b) noexcept {
    const double ax = static_cast<double>(a.x), az = static_cast<double>(a.y);
    const double dx = static_cast<double>(b.x) - ax, dz = static_cast<double>(b.y) - az;
    const double len = std::hypot(dx, dz);
    if (!std::isfinite(len) || !(len > 0.0)) {
        return std::hypot(static_cast<double>(p.x) - ax, static_cast<double>(p.z) - az);
    }
    return std::abs((static_cast<double>(p.x) - ax) * dz - (static_cast<double>(p.z) - az) * dx) / len;
}

inline double triangleMaxDistToSegmentXZ(const Point& p0, const Point& p1, const Point& p2,
                                         const BoundaryPoint2D& a, const BoundaryPoint2D& b) noexcept {
    const double ax = static_cast<double>(a.x), az = static_cast<double>(a.y);
    const double bx = static_cast<double>(b.x), bz = static_cast<double>(b.y);
    return maxVal(
        detail::boundary_fog::pointToSegmentDistance(static_cast<double>(p0.x), static_cast<double>(p0.z), ax, az, bx, bz),
        maxVal(
            detail::boundary_fog::pointToSegmentDistance(static_cast<double>(p1.x), static_cast<double>(p1.z), ax, az, bx, bz),
            detail::boundary_fog::pointToSegmentDistance(static_cast<double>(p2.x), static_cast<double>(p2.z), ax, az, bx, bz)));
}

inline double triangleMaxPerpToLineXZ(const Point& p0, const Point& p1, const Point& p2,
                                      const BoundaryPoint2D& a, const BoundaryPoint2D& b) noexcept {
    return maxVal(pointToLinePerpDistanceXZ(p0, a, b),
                  maxVal(pointToLinePerpDistanceXZ(p1, a, b),
                         pointToLinePerpDistanceXZ(p2, a, b)));
}

inline double segmentToSegmentDistSq3D(const Point& p0, const Point& p1,
                                       const Point& q0, const Point& q1) noexcept {
    const double d1x = static_cast<double>(p1.x) - static_cast<double>(p0.x);
    const double d1y = static_cast<double>(p1.y) - static_cast<double>(p0.y);
    const double d1z = static_cast<double>(p1.z) - static_cast<double>(p0.z);
    const double d2x = static_cast<double>(q1.x) - static_cast<double>(q0.x);
    const double d2y = static_cast<double>(q1.y) - static_cast<double>(q0.y);
    const double d2z = static_cast<double>(q1.z) - static_cast<double>(q0.z);
    const double rx = static_cast<double>(p0.x) - static_cast<double>(q0.x);
    const double ry = static_cast<double>(p0.y) - static_cast<double>(q0.y);
    const double rz = static_cast<double>(p0.z) - static_cast<double>(q0.z);

    const double a = d1x * d1x + d1y * d1y + d1z * d1z;
    const double e = d2x * d2x + d2y * d2y + d2z * d2z;
    const double f = d2x * rx + d2y * ry + d2z * rz;

    double s = 0.0;
    double t = 0.0;
    if (!(a > 0.0) && !(e > 0.0)) {
        return rx * rx + ry * ry + rz * rz;
    }
    if (!(a > 0.0)) {
        t = maxVal(0.0, minVal(1.0, f / e));
    } else {
        const double c = d1x * rx + d1y * ry + d1z * rz;
        if (!(e > 0.0)) {
            s = maxVal(0.0, minVal(1.0, -c / a));
        } else {
            const double bDot = d1x * d2x + d1y * d2y + d1z * d2z;
            const double denom = a * e - bDot * bDot;
            if (denom > 0.0) {
                s = maxVal(0.0, minVal(1.0, (bDot * f - c * e) / denom));
            }
            t = (bDot * s + f) / e;
            if (t < 0.0) {
                t = 0.0;
                s = maxVal(0.0, minVal(1.0, -c / a));
            } else if (t > 1.0) {
                t = 1.0;
                s = maxVal(0.0, minVal(1.0, (bDot - c) / a));
            }
        }
    }

    const double dx = rx + s * d1x - t * d2x;
    const double dy = ry + s * d1y - t * d2y;
    const double dz = rz + s * d1z - t * d2z;
    return dx * dx + dy * dy + dz * dz;
}

inline bool pointNearTrianglePlaneInterior3D(double px, double py, double pz,
                                             const Point& t0, const Point& t1, const Point& t2,
                                             double unx, double uny, double unz,
                                             double tol) noexcept {
    const double minX = minVal(static_cast<double>(t0.x),
                               minVal(static_cast<double>(t1.x), static_cast<double>(t2.x))) - tol;
    const double maxX = maxVal(static_cast<double>(t0.x),
                               maxVal(static_cast<double>(t1.x), static_cast<double>(t2.x))) + tol;
    const double minY = minVal(static_cast<double>(t0.y),
                               minVal(static_cast<double>(t1.y), static_cast<double>(t2.y))) - tol;
    const double maxY = maxVal(static_cast<double>(t0.y),
                               maxVal(static_cast<double>(t1.y), static_cast<double>(t2.y))) + tol;
    const double minZ = minVal(static_cast<double>(t0.z),
                               minVal(static_cast<double>(t1.z), static_cast<double>(t2.z))) - tol;
    const double maxZ = maxVal(static_cast<double>(t0.z),
                               maxVal(static_cast<double>(t1.z), static_cast<double>(t2.z))) + tol;
    if (px < minX || px > maxX || py < minY || py > maxY || pz < minZ || pz > maxZ) {
        return false;
    }

    const Point verts[3] = {t0, t1, t2};
    for (std::size_t k = 0u; k < 3u; ++k) {
        const Point& va = verts[k];
        const Point& vb = verts[(k + 1u == 3u) ? 0u : (k + 1u)];
        const double ex = static_cast<double>(vb.x) - static_cast<double>(va.x);
        const double ey = static_cast<double>(vb.y) - static_cast<double>(va.y);
        const double ez = static_cast<double>(vb.z) - static_cast<double>(va.z);
        const double eLen = std::sqrt(ex * ex + ey * ey + ez * ez);
        if (!std::isfinite(eLen) || !(eLen > 0.0)) return false;
        const double ix = uny * ez - unz * ey;
        const double iy = unz * ex - unx * ez;
        const double iz = unx * ey - uny * ex;
        const double signedInward =
            (px - static_cast<double>(va.x)) * ix +
            (py - static_cast<double>(va.y)) * iy +
            (pz - static_cast<double>(va.z)) * iz;
        if (signedInward < -tol * eLen) return false;
    }
    return true;
}

inline bool segmentIntersectsTriangle3D(const Point& s0, const Point& s1,
                                        const Point& t0, const Point& t1, const Point& t2,
                                        double tol) noexcept {
    const double e1x = static_cast<double>(t1.x) - static_cast<double>(t0.x);
    const double e1y = static_cast<double>(t1.y) - static_cast<double>(t0.y);
    const double e1z = static_cast<double>(t1.z) - static_cast<double>(t0.z);
    const double e2x = static_cast<double>(t2.x) - static_cast<double>(t0.x);
    const double e2y = static_cast<double>(t2.y) - static_cast<double>(t0.y);
    const double e2z = static_cast<double>(t2.z) - static_cast<double>(t0.z);

    const double nx = e1y * e2z - e1z * e2y;
    const double ny = e1z * e2x - e1x * e2z;
    const double nz = e1x * e2y - e1y * e2x;
    const double nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (!std::isfinite(nLen) || !(nLen > 0.0)) return false;

    const double unx = nx / nLen;
    const double uny = ny / nLen;
    const double unz = nz / nLen;

    const double s0x = static_cast<double>(s0.x), s0y = static_cast<double>(s0.y), s0z = static_cast<double>(s0.z);
    const double s1x = static_cast<double>(s1.x), s1y = static_cast<double>(s1.y), s1z = static_cast<double>(s1.z);
    const double d0 = (s0x - static_cast<double>(t0.x)) * unx +
                      (s0y - static_cast<double>(t0.y)) * uny +
                      (s0z - static_cast<double>(t0.z)) * unz;
    const double d1 = (s1x - static_cast<double>(t0.x)) * unx +
                      (s1y - static_cast<double>(t0.y)) * uny +
                      (s1z - static_cast<double>(t0.z)) * unz;

    if ((d0 > tol && d1 > tol) || (d0 < -tol && d1 < -tol)) return false;
    if (std::abs(d0) <= tol &&
        pointNearTrianglePlaneInterior3D(s0x, s0y, s0z, t0, t1, t2, unx, uny, unz, tol)) {
        return true;
    }
    if (std::abs(d1) <= tol &&
        pointNearTrianglePlaneInterior3D(s1x, s1y, s1z, t0, t1, t2, unx, uny, unz, tol)) {
        return true;
    }
    if ((d0 < 0.0 && d1 > 0.0) || (d0 > 0.0 && d1 < 0.0)) {
        const double a0 = std::abs(d0);
        const double a1 = std::abs(d1);
        const double den = a0 + a1;
        if (std::isfinite(den) && den > 0.0) {
            const double px = (a0 <= a1) ? (s0x + (a0 / den) * (s1x - s0x)) : (s1x + (a1 / den) * (s0x - s1x));
            const double py = (a0 <= a1) ? (s0y + (a0 / den) * (s1y - s0y)) : (s1y + (a1 / den) * (s0y - s1y));
            const double pz = (a0 <= a1) ? (s0z + (a0 / den) * (s1z - s0z)) : (s1z + (a1 / den) * (s0z - s1z));
            if (pointNearTrianglePlaneInterior3D(px, py, pz, t0, t1, t2, unx, uny, unz, tol)) {
                return true;
            }
        }
    }
    return false;
}

inline bool trianglesIntersect3D(const Point& a0, const Point& a1, const Point& a2,
                                 const Point& b0, const Point& b1, const Point& b2,
                                 double tol) noexcept {
    const double aMinX = minVal(static_cast<double>(a0.x), minVal(static_cast<double>(a1.x), static_cast<double>(a2.x)));
    const double aMaxX = maxVal(static_cast<double>(a0.x), maxVal(static_cast<double>(a1.x), static_cast<double>(a2.x)));
    const double bMinX = minVal(static_cast<double>(b0.x), minVal(static_cast<double>(b1.x), static_cast<double>(b2.x)));
    const double bMaxX = maxVal(static_cast<double>(b0.x), maxVal(static_cast<double>(b1.x), static_cast<double>(b2.x)));
    if (aMaxX + tol < bMinX || bMaxX + tol < aMinX) return false;

    const double aMinY = minVal(static_cast<double>(a0.y), minVal(static_cast<double>(a1.y), static_cast<double>(a2.y)));
    const double aMaxY = maxVal(static_cast<double>(a0.y), maxVal(static_cast<double>(a1.y), static_cast<double>(a2.y)));
    const double bMinY = minVal(static_cast<double>(b0.y), minVal(static_cast<double>(b1.y), static_cast<double>(b2.y)));
    const double bMaxY = maxVal(static_cast<double>(b0.y), maxVal(static_cast<double>(b1.y), static_cast<double>(b2.y)));
    if (aMaxY + tol < bMinY || bMaxY + tol < aMinY) return false;

    const double aMinZ = minVal(static_cast<double>(a0.z), minVal(static_cast<double>(a1.z), static_cast<double>(a2.z)));
    const double aMaxZ = maxVal(static_cast<double>(a0.z), maxVal(static_cast<double>(a1.z), static_cast<double>(a2.z)));
    const double bMinZ = minVal(static_cast<double>(b0.z), minVal(static_cast<double>(b1.z), static_cast<double>(b2.z)));
    const double bMaxZ = maxVal(static_cast<double>(b0.z), maxVal(static_cast<double>(b1.z), static_cast<double>(b2.z)));
    if (aMaxZ + tol < bMinZ || bMaxZ + tol < aMinZ) return false;

    const Point aVerts[3] = {a0, a1, a2};
    const Point bVerts[3] = {b0, b1, b2};
    for (std::size_t k = 0u; k < 3u; ++k) {
        const std::size_t kn = (k + 1u == 3u) ? 0u : (k + 1u);
        if (segmentIntersectsTriangle3D(aVerts[k], aVerts[kn], b0, b1, b2, tol)) return true;
        if (segmentIntersectsTriangle3D(bVerts[k], bVerts[kn], a0, a1, a2, tol)) return true;
    }
    const double tolSq = tol * tol;
    for (std::size_t ka = 0u; ka < 3u; ++ka) {
        const std::size_t kan = (ka + 1u == 3u) ? 0u : (ka + 1u);
        for (std::size_t kb = 0u; kb < 3u; ++kb) {
            const std::size_t kbn = (kb + 1u == 3u) ? 0u : (kb + 1u);
            if (segmentToSegmentDistSq3D(aVerts[ka], aVerts[kan], bVerts[kb], bVerts[kbn]) <= tolSq) {
                return true;
            }
        }
    }
    return false;
}

inline ReconstructedWallFace makeReconstructedWallFace(const ZoneMap& mesh,
                                                       std::uint32_t faceIndex,
                                                       BoundaryPoint2D rimA,
                                                       BoundaryPoint2D rimB) noexcept {
    const auto& tv = mesh.triangles[faceIndex].vertices;
    const Point& p0 = mesh.vertices[tv[0]].position;
    const Point& p1 = mesh.vertices[tv[1]].position;
    const Point& p2 = mesh.vertices[tv[2]].position;
    return ReconstructedWallFace{
        faceIndex, rimA, rimB, triangleMaxPerpToLineXZ(p0, p1, p2, rimA, rimB)};
}

inline void simplifyForwardCollinear(std::vector<BoundaryPoint2D>& polygon) {
    bool changed = true;
    while (changed && polygon.size() >= 3u) {
        changed = false;
        const std::size_t n = polygon.size();
        std::vector<BoundaryPoint2D> next;
        next.reserve(n);
        for (std::size_t i = 0u; i < n; ++i) {
            const BoundaryPoint2D& prev = polygon[(i + n - 1u) % n];
            const BoundaryPoint2D& curr = polygon[i];
            const BoundaryPoint2D& succ = polygon[(i + 1u) % n];
            if (detail::boundary_fog::orient2dSign(
                    static_cast<double>(prev.x), static_cast<double>(prev.y),
                    static_cast<double>(curr.x), static_cast<double>(curr.y),
                    static_cast<double>(succ.x), static_cast<double>(succ.y)) == 0 &&
                detail::boundary_fog::dot2dSign(
                    static_cast<double>(prev.x), static_cast<double>(prev.y),
                    static_cast<double>(curr.x), static_cast<double>(curr.y),
                    static_cast<double>(curr.x), static_cast<double>(curr.y),
                    static_cast<double>(succ.x), static_cast<double>(succ.y)) > 0) {
                changed = true;
                continue;
            }
            next.push_back(curr);
        }
        if (changed) polygon = std::move(next);
    }
}

inline bool canonicalizeAndValidatePolygon(std::vector<BoundaryPoint2D>& polygon,
                                           std::string& outError) {
    simplifyForwardCollinear(polygon);
    if (polygon.size() < 3u || polygon.size() > 4096u) {
        outError = "vertical perimeter wall loop collapsed to invalid vertex count";
        return false;
    }
    const double signedArea = detail::boundary_fog::exactPolygonSignedArea(polygon);
    if (!std::isfinite(signedArea) || !(std::abs(signedArea) > 0.0)) {
        outError = "vertical perimeter wall polygon has zero or non-finite area";
        return false;
    }
    if (signedArea < 0.0) std::reverse(polygon.begin(), polygon.end());
    std::rotate(polygon.begin(), std::min_element(polygon.begin(), polygon.end(), Point2DLess{}),
                polygon.end());
    try {
        (void)validateBoundaryPolygon(polygon);
    } catch (const std::exception& ex) {
        outError = std::string("invalid mesh boundary polygon: ") + ex.what();
        return false;
    }
    return true;
}

inline bool tryBuildValidatedPolygonFrom3DCycle(const std::vector<std::size_t>& cycle3D,
                                                const std::vector<Point>& pos3D,
                                                double weldTol,
                                                std::vector<BoundaryPoint2D>& outPolygon,
                                                std::string& outError) {
    outPolygon.clear();
    outError.clear();
    if (cycle3D.size() < 3u) {
        outError = "3D rim cycle has fewer than 3 vertices";
        return false;
    }
    const double weldTolSq = weldTol * weldTol;
    std::vector<BoundaryPoint2D> poly;
    poly.reserve(cycle3D.size());
    for (std::size_t vid : cycle3D) {
        const BoundaryPoint2D pt = toXZ(pos3D[vid]);
        if (!poly.empty()) {
            const double dx = static_cast<double>(pt.x) - static_cast<double>(poly.back().x);
            const double dy = static_cast<double>(pt.y) - static_cast<double>(poly.back().y);
            if (dx * dx + dy * dy <= weldTolSq) continue;
        }
        poly.push_back(pt);
    }
    while (poly.size() >= 2u) {
        const double dx = static_cast<double>(poly.back().x) - static_cast<double>(poly.front().x);
        const double dy = static_cast<double>(poly.back().y) - static_cast<double>(poly.front().y);
        if (dx * dx + dy * dy <= weldTolSq) poly.pop_back();
        else break;
    }
    if (poly.size() < 3u || !canonicalizeAndValidatePolygon(poly, outError)) {
        if (outError.empty()) outError = "3D rim cycle collapsed below 3 distinct XZ vertices";
        return false;
    }
    outPolygon = std::move(poly);
    return true;
}

struct WeldInput {
    Point pos{};       // 3D: (x, y, z); 2D XZ: (x, 0, z)
    double yMin = 0.0; // used only when useYGuard is true
    double yMax = 0.0;
};

// Unified deterministic X-sweep welder for both 3D vertices and (optionally Y-guarded) 2D XZ vertices.
inline bool weldPoints(const std::vector<WeldInput>& pts,
                       double tol,
                       bool useYGuard,
                       double yTol,
                       std::vector<Point>& outWelded,
                       std::vector<std::size_t>& outMap) {
    outWelded.clear();
    outMap.assign(pts.size(), 0u);
    std::vector<std::size_t> order(pts.size());
    for (std::size_t i = 0u; i < pts.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) noexcept {
        const Point& pa = pts[a].pos;
        const Point& pb = pts[b].pos;
        if (pa.x != pb.x) return pa.x < pb.x;
        if (pa.y != pb.y) return pa.y < pb.y;
        if (pa.z != pb.z) return pa.z < pb.z;
        if (pts[a].yMin != pts[b].yMin) return pts[a].yMin < pts[b].yMin;
        if (pts[a].yMax != pts[b].yMax) return pts[a].yMax < pts[b].yMax;
        return a < b;
    });

    struct Cluster {
        Point anchor{};
        double sx = 0.0, sy = 0.0, sz = 0.0, yMin = 0.0, yMax = 0.0;
        std::size_t count = 0u;
    };
    const double tolSq = tol * tol;
    std::vector<Cluster> clusters;
    clusters.reserve(pts.size());
    std::size_t activeStart = 0u;

    for (std::size_t idx : order) {
        const WeldInput& sl = pts[idx];
        while (activeStart < clusters.size() &&
               static_cast<double>(sl.pos.x) - static_cast<double>(clusters[activeStart].anchor.x) > tol) {
            ++activeStart;
        }
        std::size_t bestC = static_cast<std::size_t>(-1);
        double bestD2 = std::numeric_limits<double>::infinity();
        for (std::size_t cid = activeStart; cid < clusters.size(); ++cid) {
            const Cluster& cl = clusters[cid];
            if (useYGuard && maxVal(sl.yMin, cl.yMin) > minVal(sl.yMax, cl.yMax) + yTol) continue;
            const double dx = static_cast<double>(sl.pos.x) - static_cast<double>(cl.anchor.x);
            const double dy = static_cast<double>(sl.pos.y) - static_cast<double>(cl.anchor.y);
            const double dz = static_cast<double>(sl.pos.z) - static_cast<double>(cl.anchor.z);
            const double d2 = dx * dx + dy * dy + dz * dz;
            if (d2 <= tolSq && (d2 < bestD2 || (d2 == bestD2 && cid < bestC))) {
                bestD2 = d2;
                bestC = cid;
            }
        }
        if (bestC == static_cast<std::size_t>(-1)) {
            bestC = clusters.size();
            clusters.push_back(Cluster{
                Point{canonicalZero(sl.pos.x), canonicalZero(sl.pos.y), canonicalZero(sl.pos.z)},
                static_cast<double>(sl.pos.x), static_cast<double>(sl.pos.y),
                static_cast<double>(sl.pos.z), sl.yMin, sl.yMax, 1u,
            });
        } else {
            clusters[bestC].sx += static_cast<double>(sl.pos.x);
            clusters[bestC].sy += static_cast<double>(sl.pos.y);
            clusters[bestC].sz += static_cast<double>(sl.pos.z);
            clusters[bestC].yMin = minVal(clusters[bestC].yMin, sl.yMin);
            clusters[bestC].yMax = maxVal(clusters[bestC].yMax, sl.yMax);
            ++clusters[bestC].count;
        }
        outMap[idx] = bestC;
    }

    outWelded.resize(clusters.size());
    for (std::size_t i = 0u; i < clusters.size(); ++i) {
        if (clusters[i].count == 1u) {
            outWelded[i] = clusters[i].anchor;
        } else {
            const double inv = 1.0 / static_cast<double>(clusters[i].count);
            outWelded[i] = Point{
                canonicalZero(static_cast<float>(clusters[i].sx * inv)),
                canonicalZero(static_cast<float>(clusters[i].sy * inv)),
                canonicalZero(static_cast<float>(clusters[i].sz * inv)),
            };
        }
        if (!std::isfinite(outWelded[i].x) || !std::isfinite(outWelded[i].y) ||
            !std::isfinite(outWelded[i].z)) {
            return false;
        }
    }
    return true;
}

// Shared collinear T-junction splitter in 3D (also used for 2D by embedding z = 0).
inline void splitCollinearEdges3D(const std::vector<Point>& pos,
                                  const std::vector<std::pair<std::size_t, std::size_t>>& rawEdges,
                                  double tol,
                                  std::vector<std::pair<std::size_t, std::size_t>>& outElemEdges,
                                  std::vector<std::vector<std::size_t>>& outRawToElem) {
    outElemEdges.clear();
    outRawToElem.assign(rawEdges.size(), {});

    std::vector<std::size_t> xOrder(pos.size());
    for (std::size_t i = 0u; i < pos.size(); ++i) xOrder[i] = i;
    std::sort(xOrder.begin(), xOrder.end(), [&](std::size_t a, std::size_t b) noexcept {
        if (pos[a].x != pos[b].x) return pos[a].x < pos[b].x;
        if (pos[a].y != pos[b].y) return pos[a].y < pos[b].y;
        if (pos[a].z != pos[b].z) return pos[a].z < pos[b].z;
        return a < b;
    });

    std::map<std::pair<std::size_t, std::size_t>, std::size_t> elemMap;
    auto addElem = [&](std::size_t a, std::size_t b) -> std::size_t {
        const auto key = canonicalEdge(a, b);
        const auto [it, ins] = elemMap.emplace(key, outElemEdges.size());
        if (ins) outElemEdges.push_back(key);
        return it->second;
    };

    for (std::size_t r = 0u; r < rawEdges.size(); ++r) {
        const std::size_t u = rawEdges[r].first, v = rawEdges[r].second;
        const double ax = static_cast<double>(pos[u].x), ay = static_cast<double>(pos[u].y), az = static_cast<double>(pos[u].z);
        const double bx = static_cast<double>(pos[v].x), by = static_cast<double>(pos[v].y), bz = static_cast<double>(pos[v].z);
        const double dx = bx - ax, dy = by - ay, dz = bz - az;
        const double lenSq = dx * dx + dy * dy + dz * dz;
        const double len = std::sqrt(lenSq);
        if (!std::isfinite(len) || !(len > 0.0) || !(lenSq > 0.0)) continue;

        const double minX = minVal(ax, bx) - tol, maxX = maxVal(ax, bx) + tol;
        const double minY = minVal(ay, by) - tol, maxY = maxVal(ay, by) + tol;
        const double minZ = minVal(az, bz) - tol, maxZ = maxVal(az, bz) + tol;
        const double perpTol = minVal(tol, 1e-2 * len);

        std::vector<std::pair<double, std::size_t>> splits;
        auto it = std::lower_bound(xOrder.begin(), xOrder.end(), minX,
                                   [&](std::size_t idx, double boundX) noexcept {
                                       return static_cast<double>(pos[idx].x) < boundX;
                                   });
        for (; it != xOrder.end(); ++it) {
            const std::size_t w = *it;
            const double wx = static_cast<double>(pos[w].x);
            if (wx > maxX) break;
            if (w == u || w == v) continue;
            const double wy = static_cast<double>(pos[w].y), wz = static_cast<double>(pos[w].z);
            if (wy < minY || wy > maxY || wz < minZ || wz > maxZ) continue;
            const double ux = wx - ax, uy = wy - ay, uz = wz - az;
            const double t = (ux * dx + uy * dy + uz * dz) / lenSq;
            if (!(t > 0.0 && t < 1.0)) continue;
            const double vx = wx - bx, vy = wy - by, vz = wz - bz;
            if (!(std::sqrt(ux * ux + uy * uy + uz * uz) > tol &&
                  std::sqrt(vx * vx + vy * vy + vz * vz) > tol)) {
                continue;
            }
            const double cx = uy * dz - uz * dy, cy = uz * dx - ux * dz, cz = ux * dy - uy * dx;
            if (std::sqrt(cx * cx + cy * cy + cz * cz) / len <= perpTol) splits.emplace_back(t, w);
        }
        if (splits.empty()) {
            outRawToElem[r].push_back(addElem(u, v));
        } else {
            std::sort(splits.begin(), splits.end(), [](const auto& a, const auto& b) noexcept {
                return (a.first < b.first) || (a.first == b.first && a.second < b.second);
            });
            std::size_t prev = u;
            for (const auto& sp : splits) {
                if (sp.second != prev) {
                    outRawToElem[r].push_back(addElem(prev, sp.second));
                    prev = sp.second;
                }
            }
            if (prev != v) outRawToElem[r].push_back(addElem(prev, v));
        }
    }
}

struct CycleGraphStats {
    std::size_t rawEdges = 0u, elemEdges = 0u;
    std::size_t deg1 = 0u, deg2 = 0u, deg3Plus = 0u, coreVerts = 0u;
    bool hasOpenGap = false;
    double openMinGap = 0.0, openMaxGap = 0.0;
    const char* reasonCode = "none";
};

inline bool extractSingle2CoreCycle(
    const std::vector<BoundaryPoint2D>& weldedVertices,
    const std::vector<std::pair<std::size_t, std::size_t>>& rawEdges,
    double weldTol,
    std::vector<std::pair<std::size_t, std::size_t>>& outElemEdges,
    std::vector<std::vector<std::size_t>>& outRawEdgeElemIds,
    std::vector<bool>& outEdgeAlive,
    std::vector<BoundaryPoint2D>& outPolygon,
    std::string& outFailureReason,
    bool& outAmbiguous,
    CycleGraphStats* outStats = nullptr) {
    outElemEdges.clear();
    outRawEdgeElemIds.assign(rawEdges.size(), {});
    outEdgeAlive.clear();
    outPolygon.clear();
    outFailureReason.clear();
    outAmbiguous = false;

    CycleGraphStats stats{};
    stats.rawEdges = rawEdges.size();
    auto fail = [&](const char* code, const char* msg, bool ambig = false) {
        stats.reasonCode = code;
        if (outStats) *outStats = stats;
        outAmbiguous = ambig;
        if (msg) outFailureReason = msg;
        return false;
    };

    if (rawEdges.size() < 3u) return fail("too_few_edges", "missing closed vertical perimeter wall loop");

    std::vector<Point> pts2DAs3D(weldedVertices.size());
    for (std::size_t i = 0u; i < weldedVertices.size(); ++i) {
        pts2DAs3D[i] = Point{weldedVertices[i].x, weldedVertices[i].y, 0.f};
    }
    splitCollinearEdges3D(pts2DAs3D, rawEdges, weldTol, outElemEdges, outRawEdgeElemIds);
    stats.elemEdges = outElemEdges.size();
    if (outElemEdges.size() < 3u) return fail("too_few_elem_edges", "missing closed vertical perimeter wall loop");

    const std::size_t vertexCount = weldedVertices.size();
    const std::size_t edgeCount = outElemEdges.size();
    std::vector<std::vector<std::pair<std::size_t, std::size_t>>> adj(vertexCount);
    std::vector<std::size_t> degree(vertexCount, 0u);
    for (std::size_t e = 0u; e < edgeCount; ++e) {
        const std::size_t u = outElemEdges[e].first, v = outElemEdges[e].second;
        adj[u].emplace_back(v, e);
        adj[v].emplace_back(u, e);
        ++degree[u];
        ++degree[v];
    }

    std::vector<std::size_t> openEnds;
    for (std::size_t v = 0u; v < vertexCount; ++v) {
        if (degree[v] == 1u) {
            ++stats.deg1;
            openEnds.push_back(v);
        } else if (degree[v] == 2u) {
            ++stats.deg2;
        } else if (degree[v] >= 3u) {
            ++stats.deg3Plus;
        }
    }
    if (openEnds.size() >= 2u) {
        double minGap = std::numeric_limits<double>::infinity(), maxGap = 0.0;
        for (std::size_t i = 0u; i < openEnds.size(); ++i) {
            const std::size_t u = openEnds[i], directNbr = adj[u][0].first;
            for (std::size_t j = i + 1u; j < openEnds.size(); ++j) {
                const std::size_t v = openEnds[j];
                if (v == directNbr) continue;
                const double d = std::hypot(
                    static_cast<double>(weldedVertices[v].x) - static_cast<double>(weldedVertices[u].x),
                    static_cast<double>(weldedVertices[v].y) - static_cast<double>(weldedVertices[u].y));
                if (std::isfinite(d)) {
                    minGap = minVal(minGap, d);
                    maxGap = maxVal(maxGap, d);
                }
            }
        }
        if (std::isfinite(minGap)) {
            stats.hasOpenGap = true;
            stats.openMinGap = minGap;
            stats.openMaxGap = maxGap;
        }
    }

    // Peel degree-1 spurs to isolate the proven 2-core.
    outEdgeAlive.assign(edgeCount, true);
    std::vector<std::size_t> peelQueue = openEnds;
    while (!peelQueue.empty()) {
        const std::size_t u = peelQueue.back();
        peelQueue.pop_back();
        if (degree[u] != 1u) continue;
        for (const auto& [nbr, edgeId] : adj[u]) {
            if (!outEdgeAlive[edgeId]) continue;
            outEdgeAlive[edgeId] = false;
            --degree[u];
            --degree[nbr];
            if (degree[nbr] == 1u) peelQueue.push_back(nbr);
            break;
        }
    }

    std::size_t aliveVertexCount = 0u, startVertex = static_cast<std::size_t>(-1);
    bool hasBranchInCore = false;
    for (std::size_t v = 0u; v < vertexCount; ++v) {
        if (degree[v] == 0u) continue;
        ++aliveVertexCount;
        if (degree[v] != 2u) hasBranchInCore = true;
        else if (startVertex == static_cast<std::size_t>(-1)) startVertex = v;
    }
    stats.coreVerts = aliveVertexCount;

    if (hasBranchInCore) return fail("branching_2core", "ambiguous branching closed vertical wall loop", true);
    if (aliveVertexCount < 3u || startVertex == static_cast<std::size_t>(-1)) {
        return fail("open_chains_no_cycle", "missing closed vertical perimeter wall loop");
    }

    std::vector<std::size_t> cycleVertices;
    cycleVertices.reserve(aliveVertexCount);
    std::vector<bool> visited(vertexCount, false);
    std::size_t prevVertex = static_cast<std::size_t>(-1), currVertex = startVertex;
    while (!visited[currVertex]) {
        visited[currVertex] = true;
        cycleVertices.push_back(currVertex);
        std::size_t nextVertex = static_cast<std::size_t>(-1);
        for (const auto& [nbr, edgeId] : adj[currVertex]) {
            if (!outEdgeAlive[edgeId] || nbr == prevVertex) continue;
            if (nextVertex == static_cast<std::size_t>(-1) || nbr < nextVertex) nextVertex = nbr;
        }
        if (nextVertex == static_cast<std::size_t>(-1)) {
            return fail("cycle_chain_broken", "failed to chain closed vertical perimeter wall loop");
        }
        prevVertex = currVertex;
        currVertex = nextVertex;
        if (currVertex == startVertex) break;
    }

    if (cycleVertices.size() != aliveVertexCount) {
        return fail("multiple_cycles", "ambiguous multiple closed vertical wall loops", true);
    }
    if (currVertex != startVertex || cycleVertices.size() < 3u) {
        return fail("invalid_cycle", "invalid closed vertical perimeter wall loop");
    }

    std::vector<BoundaryPoint2D> polygon;
    polygon.reserve(cycleVertices.size());
    for (std::size_t v : cycleVertices) polygon.push_back(weldedVertices[v]);
    if (!canonicalizeAndValidatePolygon(polygon, outFailureReason)) {
        return fail("invalid_polygon", nullptr);
    }

    outPolygon = std::move(polygon);
    stats.reasonCode = "ok";
    if (outStats) *outStats = stats;
    return true;
}

inline MeshBoundaryDetailed finalizeBoundaryResult(const ZoneMap& mesh,
                                                   BoundaryExtractionMethod method,
                                                   double weldTol,
                                                   std::size_t candidateWallFaces,
                                                   std::size_t wallComponentCount,
                                                   std::vector<BoundaryPoint2D> polygon,
                                                   std::vector<ReconstructedWallFace> wallFaces,
                                                   const std::vector<bool>& confirmedWallFace) {
    MeshBoundaryDetailed out{};
    out.method = method;
    out.weldTol = weldTol;
    out.candidateWallFaces = candidateWallFaces;
    out.wallComponentCount = wallComponentCount;
    out.boundary.polygon = std::move(polygon);
    out.boundary.visibleFaces.reserve(mesh.triangles.size());
    for (std::size_t f = 0u; f < mesh.triangles.size(); ++f) {
        if (!confirmedWallFace[f]) out.boundary.visibleFaces.push_back(static_cast<std::uint32_t>(f));
    }
    out.wallFaces = std::move(wallFaces);
    return out;
}

struct CandidateWallFace {
    std::uint32_t faceIndex = 0u;
    BoundaryPoint2D rawA{}, rawB{};
    std::size_t rawEdgeId = 0u;
    bool validEdge = false;
};

// Shared upright vertical wall triangle detector (Pass 1 & zone_capture.cpp fallback checks).
inline std::vector<CandidateWallFace> collectUprightWallCandidates(const ZoneMap& mesh,
                                                                   const MeshBoundsInfo& b) {
    constexpr double kMaxVerticalNormalY = 0.01;
    std::vector<CandidateWallFace> candidates;
    for (std::size_t f = 0u; f < mesh.triangles.size(); ++f) {
        TriangleWallGeom g{};
        if (!computeTriangleWallGeom(mesh, mesh.triangles[f], b, g)) continue;
        if (g.absNyRatio > kMaxVerticalNormalY) continue;
        if (g.absNy / g.xzLen > maxVal(b.weldTol, 1e-3 * g.xzLen)) continue;
        candidates.push_back(CandidateWallFace{
            static_cast<std::uint32_t>(f), g.longestA, g.longestB, 0u, false});
    }
    return candidates;
}

inline std::vector<ReconstructedWallFace> collectUprightWallFaces(const ZoneMap& mesh,
                                                                  double& outWeldTol) {
    outWeldTol = 0.0;
    if (mesh.triangles.empty() || mesh.vertices.empty()) return {};
    MeshBoundsInfo b{};
    try {
        b = computeMeshBounds(mesh);
    } catch (const std::exception&) {
        return {};
    }
    outWeldTol = b.weldTol;
    const auto candidates = collectUprightWallCandidates(mesh, b);
    std::vector<ReconstructedWallFace> faces;
    faces.reserve(candidates.size());
    for (const auto& c : candidates) {
        faces.push_back(makeReconstructedWallFace(mesh, c.faceIndex, c.rawA, c.rawB));
    }
    return faces;
}

enum class WallRejectionClass : std::uint8_t {
    MissingClosedLoop = 0,
    Ambiguous = 1,
    NonManifold = 2,
};

struct WallRejectionDiagnostics {
    WallRejectionClass rejectionClass = WallRejectionClass::MissingClosedLoop;
    const char* reason = "no_closed_wall_loop";
    std::size_t pass1UprightFaces = 0u;
    const char* pass1Reason = "none";
    const char* metaSource = "none";
    bool hasFaceCodes = false;
    std::size_t candFaces = 0u, candUpright = 0u, candSloped = 0u;
    std::size_t renderedTransSteep = 0u, otherNonRenderedSteep = 0u;
    std::map<unsigned, std::size_t> candCodes, candSlots;
    std::size_t uniqueTris = 0u, compCount = 0u, cylCount = 0u, diskCount = 0u, otherCompCount = 0u;
    std::size_t nonManifoldEdges = 0u, stripsValid = 0u, stripsRejected = 0u;
    CycleGraphStats botStats{};
    CycleGraphStats topStats{};
    bool hasTopStats = false;
    double weldTol = 0.0;

    std::string format() const {
        auto fmtMap = [](const std::map<unsigned, std::size_t>& m) -> std::string {
            if (m.empty()) return "none";
            std::ostringstream s;
            bool first = true;
            for (const auto& [k, v] : m) {
                if (!first) s << ',';
                first = false;
                s << k << ':' << v;
            }
            return s.str();
        };
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(4)
            << "reason=" << reason
            << " pass1_upright=" << pass1UprightFaces
            << " pass1_reason=" << pass1Reason
            << " meta_src=" << metaSource
            << " has_face_codes=" << (hasFaceCodes ? 1 : 0)
            << " cand_faces=" << candFaces
            << " cand_upright=" << candUpright
            << " cand_sloped=" << candSloped
            << " cand_codes=" << fmtMap(candCodes)
            << " cand_slots=" << fmtMap(candSlots)
            << " rendered_trans_steep=" << renderedTransSteep
            << " other_nonrendered_steep=" << otherNonRenderedSteep
            << " unique_tris=" << uniqueTris
            << " comps=" << compCount
            << " cyl=" << cylCount
            << " disks=" << diskCount
            << " other_comps=" << otherCompCount
            << " nonmanifold_edges=" << nonManifoldEdges
            << " strips_valid=" << stripsValid
            << " strips_rejected=" << stripsRejected;
        if (botStats.rawEdges > 0u || botStats.elemEdges > 0u) {
            oss << " rim_edges=" << botStats.elemEdges
                << " deg1=" << botStats.deg1
                << " deg2=" << botStats.deg2
                << " deg3p=" << botStats.deg3Plus
                << " core_verts=" << botStats.coreVerts
                << " rim_reason=" << botStats.reasonCode;
            if (botStats.hasOpenGap) {
                oss << " open_min_gap=" << botStats.openMinGap
                    << " open_max_gap=" << botStats.openMaxGap;
            }
        }
        if (hasTopStats && (topStats.rawEdges > 0u || topStats.elemEdges > 0u) &&
            (rejectionClass == WallRejectionClass::Ambiguous ||
             std::string_view(topStats.reasonCode) != std::string_view(botStats.reasonCode))) {
            oss << " top_rim_edges=" << topStats.elemEdges
                << " top_deg1=" << topStats.deg1
                << " top_deg2=" << topStats.deg2
                << " top_deg3p=" << topStats.deg3Plus
                << " top_core_verts=" << topStats.coreVerts
                << " top_rim_reason=" << topStats.reasonCode;
            if (topStats.hasOpenGap) {
                oss << " top_open_min_gap=" << topStats.openMinGap
                    << " top_open_max_gap=" << topStats.openMaxGap;
            }
        }
        oss << " weld_tol=" << weldTol;
        return oss.str();
    }
};

// Pass 2: Proven-closure extraction from real zone wall metadata (Section 15 transparent slots
// and Section 23 non-rendered face codes). Never fabricates edges or bridges gaps beyond weldTol.
inline bool tryExtractMetadataWallLoop(const ZoneMap& mesh,
                                       const MeshBoundsInfo& b,
                                       MeshBoundaryDetailed& outResult,
                                       WallRejectionDiagnostics& diag,
                                       std::vector<MeasuredOpenStrip>* outMeasuredOpenStrips = nullptr) {
    if (outMeasuredOpenStrips) outMeasuredOpenStrips->clear();
    const ZoneMaterialMetadata matMeta = classifyZoneMaterials(mesh);
    diag.hasFaceCodes = matMeta.hasFaceCodeMetadata;
    diag.weldTol = b.weldTol;

    constexpr double kMaxWallNormalY = 0.70;
    constexpr double kUprightNormalY = 0.01;
    constexpr double kMinStripPostVert = 0.70;
    constexpr double kMinQuadPostVert = 0.50;

    std::vector<std::uint32_t> transNonRendered, transAny, nonRenderedSteep;
    std::vector<bool> faceIsUpright(mesh.triangles.size(), false);
    for (std::size_t f = 0u; f < mesh.triangles.size(); ++f) {
        const auto& tri = mesh.triangles[f];
        const FaceMaterialInfo fm = classifyFaceMaterial(tri, matMeta);
        if (!fm.allTransparentTex && !fm.isNonRenderedCode) continue;
        TriangleWallGeom g{};
        if (!computeTriangleWallGeom(mesh, tri, b, g) || g.absNyRatio >= kMaxWallNormalY) continue;

        faceIsUpright[f] = (g.absNyRatio <= kUprightNormalY);
        const auto fIdx = static_cast<std::uint32_t>(f);
        if (fm.allTransparentTex) {
            transAny.push_back(fIdx);
            if (fm.isNonRenderedCode) transNonRendered.push_back(fIdx);
            else if (matMeta.hasFaceCodeMetadata) ++diag.renderedTransSteep;
        } else if (fm.isNonRenderedCode) {
            ++diag.otherNonRenderedSteep;
            nonRenderedSteep.push_back(fIdx);
        }
    }

    std::vector<std::uint32_t> candFaceIndices;
    if (matMeta.hasTransparentTexture) {
        if (matMeta.hasFaceCodeMetadata && !transNonRendered.empty()) {
            diag.metaSource = "transparent_nonrendered";
            candFaceIndices = std::move(transNonRendered);
        } else if (!transAny.empty()) {
            diag.metaSource = "transparent_slots";
            candFaceIndices = std::move(transAny);
        }
    } else if (matMeta.hasFaceCodeMetadata && !nonRenderedSteep.empty()) {
        diag.metaSource = "non_rendered_code";
        candFaceIndices = std::move(nonRenderedSteep);
    }

    diag.candFaces = candFaceIndices.size();
    std::vector<std::size_t> origToLocal(mesh.vertices.size(), static_cast<std::size_t>(-1));
    std::vector<WeldInput> localPts3D;
    for (std::uint32_t f : candFaceIndices) {
        if (faceIsUpright[f]) ++diag.candUpright;
        else ++diag.candSloped;
        const auto& tri = mesh.triangles[f];
        ++diag.candCodes[tri.code];
        if (!tri.layers.empty()) ++diag.candSlots[tri.layers[0]];
        for (unsigned vIdx : tri.vertices) {
            if (origToLocal[vIdx] == static_cast<std::size_t>(-1)) {
                origToLocal[vIdx] = localPts3D.size();
                localPts3D.push_back(WeldInput{mesh.vertices[vIdx].position, 0.0, 0.0});
            }
        }
    }
    if (candFaceIndices.empty()) {
        diag.reason = "no_metadata_wall_faces";
        return false;
    }
    if (candFaceIndices.size() < 3u) {
        diag.reason = "too_few_wall_faces";
        return false;
    }

    // 1. Weld 3D wall vertices strictly within weldTol3D.
    constexpr double kFloatEps = static_cast<double>(std::numeric_limits<float>::epsilon());
    const double weldTol3D = maxVal(1e-5 * std::hypot(b.xzSpan, b.ySpan),
                                    32.0 * maxVal(b.maxAbsXZ, b.maxAbsY) * kFloatEps);
    std::vector<Point> pos3D;
    std::vector<std::size_t> localToWeld3D;
    if (!weldPoints(localPts3D, weldTol3D, false, 0.0, pos3D, localToWeld3D)) {
        diag.reason = "non_finite_3d_vertex";
        return false;
    }

    // 2. Deduplicate 3D triangles (merges double-sided faces while preserving all face indices).
    struct UniqueTri3D {
        std::array<std::size_t, 3> v{};
        std::vector<std::uint32_t> faceIndices;
        std::vector<std::size_t> elemEdgeIds;
    };
    std::vector<UniqueTri3D> uniqueTris;
    std::map<std::array<std::size_t, 3>, std::size_t> triMap;
    for (std::uint32_t fIdx : candFaceIndices) {
        const auto& tv = mesh.triangles[fIdx].vertices;
        const std::size_t w0 = localToWeld3D[origToLocal[tv[0]]];
        const std::size_t w1 = localToWeld3D[origToLocal[tv[1]]];
        const std::size_t w2 = localToWeld3D[origToLocal[tv[2]]];
        if (w0 == w1 || w1 == w2 || w2 == w0) continue;
        std::array<std::size_t, 3> key{w0, w1, w2};
        std::sort(key.begin(), key.end());
        const auto [it, ins] = triMap.emplace(key, uniqueTris.size());
        if (ins) uniqueTris.push_back(UniqueTri3D{key, std::vector<std::uint32_t>{fIdx}, {}});
        else uniqueTris[it->second].faceIndices.push_back(fIdx);
    }
    diag.uniqueTris = uniqueTris.size();
    if (uniqueTris.size() < 3u) {
        diag.reason = "too_few_unique_3d_tris";
        return false;
    }

    // 3. Build 3D elementary edges with collinear T-junction splits & partition components.
    std::vector<std::pair<std::size_t, std::size_t>> rawEdges3D, elemEdges3D;
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> rawEdgeMap3D;
    std::vector<std::array<std::size_t, 3>> triRawEdgeIds(uniqueTris.size());
    for (std::size_t t = 0u; t < uniqueTris.size(); ++t) {
        for (std::size_t k = 0u; k < 3u; ++k) {
            const auto key = canonicalEdge(uniqueTris[t].v[k], uniqueTris[t].v[(k + 1u) % 3u]);
            const auto [it, ins] = rawEdgeMap3D.emplace(key, rawEdges3D.size());
            if (ins) rawEdges3D.push_back(key);
            triRawEdgeIds[t][k] = it->second;
        }
    }
    std::vector<std::vector<std::size_t>> rawToElem3D;
    splitCollinearEdges3D(pos3D, rawEdges3D, weldTol3D, elemEdges3D, rawToElem3D);

    std::vector<std::vector<std::size_t>> edgeToTris3D(elemEdges3D.size());
    for (std::size_t t = 0u; t < uniqueTris.size(); ++t) {
        auto& dst = uniqueTris[t].elemEdgeIds;
        for (std::size_t k = 0u; k < 3u; ++k) {
            for (std::size_t eid : rawToElem3D[triRawEdgeIds[t][k]]) dst.push_back(eid);
        }
        std::sort(dst.begin(), dst.end());
        dst.erase(std::unique(dst.begin(), dst.end()), dst.end());
        for (std::size_t eid : dst) edgeToTris3D[eid].push_back(t);
    }

    std::vector<bool> triVisited(uniqueTris.size(), false);
    std::vector<std::vector<std::size_t>> components;
    for (std::size_t t = 0u; t < uniqueTris.size(); ++t) {
        if (triVisited[t]) continue;
        std::vector<std::size_t> comp, q{t};
        triVisited[t] = true;
        for (std::size_t h = 0u; h < q.size(); ++h) {
            comp.push_back(q[h]);
            for (std::size_t eid : uniqueTris[q[h]].elemEdgeIds) {
                for (std::size_t nb : edgeToTris3D[eid]) {
                    if (!triVisited[nb]) {
                        triVisited[nb] = true;
                        q.push_back(nb);
                    }
                }
            }
        }
        std::sort(comp.begin(), comp.end());
        components.push_back(std::move(comp));
    }
    diag.compCount = components.size();

    auto traceBoundaryCycles = [&](const std::vector<std::size_t>& comp,
                                   std::vector<std::vector<std::size_t>>& outCycles,
                                   std::size_t& outV,
                                   std::size_t& outE,
                                   std::map<std::size_t, std::size_t>& outEdgeInc,
                                   std::size_t& outNonManifoldEdges) -> bool {
        outCycles.clear();
        outEdgeInc.clear();
        outV = outE = outNonManifoldEdges = 0u;
        std::vector<std::size_t> compVerts;
        for (std::size_t t : comp) {
            for (std::size_t eid : uniqueTris[t].elemEdgeIds) {
                ++outEdgeInc[eid];
                compVerts.push_back(elemEdges3D[eid].first);
                compVerts.push_back(elemEdges3D[eid].second);
            }
        }
        std::sort(compVerts.begin(), compVerts.end());
        compVerts.erase(std::unique(compVerts.begin(), compVerts.end()), compVerts.end());
        outV = compVerts.size();
        outE = outEdgeInc.size();

        std::map<std::size_t, std::vector<std::pair<std::size_t, std::size_t>>> bAdj;
        std::size_t bEdgeCount = 0u;
        for (const auto& [eid, inc] : outEdgeInc) {
            if (inc > 2u) ++outNonManifoldEdges;
            else if (inc == 1u) {
                bAdj[elemEdges3D[eid].first].emplace_back(elemEdges3D[eid].second, eid);
                bAdj[elemEdges3D[eid].second].emplace_back(elemEdges3D[eid].first, eid);
                ++bEdgeCount;
            }
        }
        if (outNonManifoldEdges > 0u || bEdgeCount < 3u) return false;
        for (const auto& [v, nbrs] : bAdj) {
            if (nbrs.size() != 2u) return false;
        }

        std::map<std::size_t, bool> edgeUsed;
        std::size_t traced = 0u;
        for (const auto& [vStart, nbrsStart] : bAdj) {
            if (edgeUsed[nbrsStart[0].second]) continue;
            std::vector<std::size_t> cyc;
            std::size_t curr = vStart, prevEdge = static_cast<std::size_t>(-1), cycEdgeCnt = 0u;
            while (true) {
                cyc.push_back(curr);
                std::size_t nextV = static_cast<std::size_t>(-1), nextE = static_cast<std::size_t>(-1);
                for (const auto& [nb, eid] : bAdj[curr]) {
                    if (eid == prevEdge || edgeUsed[eid]) continue;
                    if (nextV == static_cast<std::size_t>(-1) || nb < nextV) {
                        nextV = nb;
                        nextE = eid;
                    }
                }
                if (nextV == static_cast<std::size_t>(-1)) break;
                edgeUsed[nextE] = true;
                ++cycEdgeCnt;
                prevEdge = nextE;
                curr = nextV;
                if (curr == vStart) break;
            }
            if (curr != vStart || cyc.size() < 3u || cycEdgeCnt != cyc.size()) return false;
            traced += cycEdgeCnt;
            outCycles.push_back(std::move(cyc));
        }
        return traced == bEdgeCount;
    };

    auto buildWallFaces = [&](const std::vector<std::size_t>& triIds,
                              const std::vector<std::pair<BoundaryPoint2D, BoundaryPoint2D>>& rimSegsXZ,
                              const std::map<std::pair<std::size_t, std::size_t>, std::size_t>& rimKeyToSeg,
                              const std::vector<std::pair<BoundaryPoint2D, BoundaryPoint2D>>& fallbackRimSegsXZ,
                              std::vector<ReconstructedWallFace>& outWallFaces,
                              std::vector<bool>* outConfirmedMask) {
        auto pickClosestSeg = [&](const Point& p0, const Point& p1, const Point& p2,
                                  const std::vector<std::pair<BoundaryPoint2D, BoundaryPoint2D>>& segs,
                                  BoundaryPoint2D& outA, BoundaryPoint2D& outB) -> bool {
            double bestDist = std::numeric_limits<double>::infinity();
            std::size_t bestSeg = static_cast<std::size_t>(-1);
            for (std::size_t s = 0u; s < segs.size(); ++s) {
                const double d = triangleMaxDistToSegmentXZ(p0, p1, p2, segs[s].first, segs[s].second);
                if (d < bestDist) {
                    bestDist = d;
                    bestSeg = s;
                }
            }
            if (bestSeg == static_cast<std::size_t>(-1)) return false;
            outA = segs[bestSeg].first;
            outB = segs[bestSeg].second;
            return true;
        };

        for (std::size_t t : triIds) {
            const auto& ut = uniqueTris[t];
            std::size_t matchedSeg = static_cast<std::size_t>(-1);
            for (std::size_t eid : ut.elemEdgeIds) {
                const auto it = rimKeyToSeg.find(elemEdges3D[eid]);
                if (it != rimKeyToSeg.end()) {
                    matchedSeg = it->second;
                    break;
                }
            }
            for (std::uint32_t faceIdx : ut.faceIndices) {
                const auto& tv = mesh.triangles[faceIdx].vertices;
                const Point& p0 = mesh.vertices[tv[0]].position;
                const Point& p1 = mesh.vertices[tv[1]].position;
                const Point& p2 = mesh.vertices[tv[2]].position;
                if (outConfirmedMask) {
                    (*outConfirmedMask)[faceIdx] = true;
                }
                BoundaryPoint2D rimA{};
                BoundaryPoint2D rimB{};
                bool haveRim = false;
                if (matchedSeg != static_cast<std::size_t>(-1) && matchedSeg < rimSegsXZ.size()) {
                    rimA = rimSegsXZ[matchedSeg].first;
                    rimB = rimSegsXZ[matchedSeg].second;
                    haveRim = true;
                } else if (!rimSegsXZ.empty()) {
                    haveRim = pickClosestSeg(p0, p1, p2, rimSegsXZ, rimA, rimB);
                } else if (!fallbackRimSegsXZ.empty()) {
                    haveRim = pickClosestSeg(p0, p1, p2, fallbackRimSegsXZ, rimA, rimB);
                }
                if (!haveRim) {
                    TriangleWallGeom g{};
                    if (computeTriangleWallGeom(mesh, mesh.triangles[faceIdx], b, g)) {
                        rimA = g.longestA;
                        rimB = g.longestB;
                    } else {
                        rimA = toXZ(p0);
                        rimB = toXZ(p1);
                    }
                }
                outWallFaces.push_back(ReconstructedWallFace{
                    faceIdx, rimA, rimB, triangleMaxPerpToLineXZ(p0, p1, p2, rimA, rimB)});
            }
        }
    };

    // 4. Classify components into proven 3D cylinders (Certificate A) or wall strips (Certificate B).
    struct CylinderCandidate {
        std::size_t compIndex = 0u;
        std::vector<BoundaryPoint2D> polygon;
        std::vector<std::size_t> chosenRimVerts;
    };
    struct OpenWallStrip {
        std::size_t compIndex = 0u;
        std::vector<std::size_t> botChain, topChain;
        std::array<double, 2> postMinY{}, postMaxY{};
    };

    std::vector<CylinderCandidate> cylinderCandidates;
    std::vector<OpenWallStrip> strips;
    bool cylinderRimInvalid = false;
    const double minRimSepY = maxVal(b.baseHeightTol, 1e-3 * b.xzSpan);

    auto meanYOf = [&](const std::vector<std::size_t>& verts) noexcept {
        double s = 0.0;
        for (std::size_t v : verts) s += static_cast<double>(pos3D[v].y);
        return s / static_cast<double>(verts.size());
    };

    for (std::size_t cIdx = 0u; cIdx < components.size(); ++cIdx) {
        const auto& comp = components[cIdx];
        std::vector<std::vector<std::size_t>> cycles;
        std::size_t compV = 0u, compE = 0u, nmEdges = 0u;
        std::map<std::size_t, std::size_t> edgeInc;
        const bool manifoldOk = traceBoundaryCycles(comp, cycles, compV, compE, edgeInc, nmEdges);
        diag.nonManifoldEdges += nmEdges;
        if (!manifoldOk) {
            ++diag.otherCompCount;
            continue;
        }

        // Certificate A: Exact closed 3D cylinder (B == 2, V - E + F == 0).
        if (cycles.size() == 2u && comp.size() >= 6u && compV + comp.size() == compE) {
            ++diag.cylCount;
            const double m0 = meanYOf(cycles[0]), m1 = meanYOf(cycles[1]);
            const std::size_t botIdx = (m0 <= m1) ? 0u : 1u, topIdx = 1u - botIdx;
            if (!std::isfinite(std::abs(m1 - m0)) || !(std::abs(m1 - m0) > minRimSepY)) {
                cylinderRimInvalid = true;
                continue;
            }
            std::vector<std::uint8_t> rimTag(pos3D.size(), 0u);
            for (std::size_t v : cycles[botIdx]) rimTag[v] = 1u;
            for (std::size_t v : cycles[topIdx]) rimTag[v] = 2u;
            std::vector<double> maxTopY(pos3D.size(), -std::numeric_limits<double>::infinity());
            std::vector<double> minBotY(pos3D.size(), std::numeric_limits<double>::infinity());
            std::vector<bool> hasCross(pos3D.size(), false);
            std::size_t crossN = 0u;
            double sumDy = 0.0;
            for (const auto& [eid, inc] : edgeInc) {
                (void)inc;
                const std::size_t u = elemEdges3D[eid].first, v = elemEdges3D[eid].second;
                if ((rimTag[u] == 1u && rimTag[v] == 2u) || (rimTag[u] == 2u && rimTag[v] == 1u)) {
                    const std::size_t bV = (rimTag[u] == 1u) ? u : v;
                    const std::size_t tV = (rimTag[u] == 2u) ? u : v;
                    hasCross[bV] = hasCross[tV] = true;
                    maxTopY[bV] = maxVal(maxTopY[bV], static_cast<double>(pos3D[tV].y));
                    minBotY[tV] = minVal(minBotY[tV], static_cast<double>(pos3D[bV].y));
                    sumDy += static_cast<double>(pos3D[tV].y) - static_cast<double>(pos3D[bV].y);
                    ++crossN;
                }
            }
            bool crossOk = (crossN == 0u) || (sumDy / static_cast<double>(crossN) > b.baseHeightTol);
            for (std::size_t v : cycles[botIdx]) {
                if (crossOk && hasCross[v] && !(maxTopY[v] > static_cast<double>(pos3D[v].y) + b.baseHeightTol)) {
                    crossOk = false;
                }
            }
            for (std::size_t v : cycles[topIdx]) {
                if (crossOk && hasCross[v] && !(minBotY[v] < static_cast<double>(pos3D[v].y) - b.baseHeightTol)) {
                    crossOk = false;
                }
            }
            if (!crossOk) {
                cylinderRimInvalid = true;
                continue;
            }
            std::vector<BoundaryPoint2D> poly;
            std::string polyErr;
            std::size_t chosenRim = botIdx;
            if (!tryBuildValidatedPolygonFrom3DCycle(cycles[botIdx], pos3D, b.weldTol, poly, polyErr)) {
                if (!tryBuildValidatedPolygonFrom3DCycle(cycles[topIdx], pos3D, b.weldTol, poly, polyErr)) {
                    cylinderRimInvalid = true;
                    continue;
                }
                chosenRim = topIdx;
            }
            cylinderCandidates.push_back(CylinderCandidate{cIdx, std::move(poly), cycles[chosenRim]});
            continue;
        }

        // Certificate B candidate: Exact topological disk (B == 1, V - E + F == 1).
        if (cycles.size() != 1u || compV + comp.size() != compE + 1u) {
            ++diag.otherCompCount;
            continue;
        }
        ++diag.diskCount;

        const auto& cyc = cycles[0];
        const std::size_t m = cyc.size();
        struct BEdge { double dxz = 0.0, dy = 0.0, vert = 0.0; };
        std::vector<BEdge> bInfo(m);
        for (std::size_t i = 0u; i < m; ++i) {
            const Point& pa = pos3D[cyc[i]], pb = pos3D[cyc[(i + 1u) % m]];
            const double dxz = std::hypot(static_cast<double>(pb.x) - static_cast<double>(pa.x),
                                          static_cast<double>(pb.z) - static_cast<double>(pa.z));
            const double dy = std::abs(static_cast<double>(pb.y) - static_cast<double>(pa.y));
            const double len3 = std::hypot(dxz, dy);
            bInfo[i] = BEdge{dxz, dy, (len3 > 0.0) ? (dy / len3) : 0.0};
        }

        // Single triangular wall panel (1 steep post + 2 rim edges).
        if (m == 3u && comp.size() == 1u) {
            std::size_t postIdx = static_cast<std::size_t>(-1), postCount = 0u;
            for (std::size_t i = 0u; i < 3u; ++i) {
                if (bInfo[i].vert >= kMinStripPostVert && bInfo[i].dy > b.baseHeightTol && bInfo[i].dy > bInfo[i].dxz) {
                    postIdx = i;
                    ++postCount;
                }
            }
            if (postCount == 1u &&
                bInfo[(postIdx + 1u) % 3u].dxz > b.weldTol &&
                bInfo[(postIdx + 2u) % 3u].dxz > b.weldTol) {
                const std::size_t vA = cyc[postIdx], vB = cyc[(postIdx + 1u) % 3u], vFar = cyc[(postIdx + 2u) % 3u];
                const std::size_t vBot = (pos3D[vA].y <= pos3D[vB].y) ? vA : vB;
                const std::size_t vTop = (vBot == vA) ? vB : vA;
                strips.push_back(OpenWallStrip{
                    cIdx,
                    std::vector<std::size_t>{vBot, vFar},
                    std::vector<std::size_t>{vTop, vFar},
                    std::array<double, 2>{static_cast<double>(pos3D[vBot].y), static_cast<double>(pos3D[vFar].y)},
                    std::array<double, 2>{static_cast<double>(pos3D[vTop].y), static_cast<double>(pos3D[vFar].y)},
                });
                ++diag.stripsValid;
                continue;
            }
            ++diag.stripsRejected;
            continue;
        }
        if (m < 4u) {
            ++diag.stripsRejected;
            continue;
        }

        // Unified post-run detection for wall quads and multi-triangle strips.
        std::vector<bool> isPostEdge(m, false);
        auto tryFindTwoPostRuns = [&](double minVert, bool requireMargin) -> bool {
            isPostEdge.assign(m, false);
            double minPostV = 1.0, maxRimV = 0.0;
            std::size_t postCnt = 0u, rimCnt = 0u;
            for (std::size_t i = 0u; i < m; ++i) {
                const bool ok = (bInfo[i].vert >= minVert) && (bInfo[i].dy > b.baseHeightTol) &&
                                (requireMargin || bInfo[i].dy > bInfo[i].dxz);
                if (ok) {
                    isPostEdge[i] = true;
                    minPostV = minVal(minPostV, bInfo[i].vert);
                    ++postCnt;
                } else {
                    if (requireMargin && !(bInfo[i].dxz > b.weldTol)) return false;
                    maxRimV = maxVal(maxRimV, bInfo[i].vert);
                    ++rimCnt;
                }
            }
            if (postCnt < 2u || rimCnt < 2u) return false;
            if (requireMargin && !(minPostV > maxRimV + 0.10)) return false;
            std::size_t runStarts = 0u;
            for (std::size_t i = 0u; i < m; ++i) {
                if (isPostEdge[i] && !isPostEdge[(i + m - 1u) % m]) ++runStarts;
            }
            return runStarts == 2u;
        };

        bool postsValid = tryFindTwoPostRuns(kMinStripPostVert, false) ||
                          tryFindTwoPostRuns(kMinQuadPostVert, true);
        if (!postsValid && m == 4u && comp.size() == 2u) {
            auto pairOk = [&](std::size_t p0, std::size_t p1, std::size_t r0, std::size_t r1) noexcept {
                const double minP = minVal(bInfo[p0].vert, bInfo[p1].vert);
                const double maxR = maxVal(bInfo[r0].vert, bInfo[r1].vert);
                return minP >= kMinQuadPostVert && minP > maxR + 0.10 &&
                       bInfo[p0].dy > b.baseHeightTol && bInfo[p1].dy > b.baseHeightTol &&
                       bInfo[r0].dxz > b.weldTol && bInfo[r1].dxz > b.weldTol;
            };
            const bool ok02 = pairOk(0u, 2u, 1u, 3u), ok13 = pairOk(1u, 3u, 0u, 2u);
            if (ok02 != ok13) {
                isPostEdge.assign(4u, false);
                if (ok02) isPostEdge[0] = isPostEdge[2] = true;
                else isPostEdge[1] = isPostEdge[3] = true;
                postsValid = true;
            }
        }
        if (!postsValid) {
            ++diag.stripsRejected;
            continue;
        }

        std::vector<std::size_t> postStarts;
        for (std::size_t i = 0u; i < m; ++i) {
            if (isPostEdge[i] && !isPostEdge[(i + m - 1u) % m]) postStarts.push_back(i);
        }
        if (postStarts.size() != 2u) {
            ++diag.stripsRejected;
            continue;
        }

        std::array<std::vector<std::size_t>, 2> rimChains;
        std::array<double, 2> pMinY{std::numeric_limits<double>::infinity(),
                                    std::numeric_limits<double>::infinity()};
        std::array<double, 2> pMaxY{-std::numeric_limits<double>::infinity(),
                                    -std::numeric_limits<double>::infinity()};
        bool splitOk = true;
        for (std::size_t k = 0u; k < 2u; ++k) {
            std::size_t idx = postStarts[k], steps = 0u;
            while (steps < m && isPostEdge[idx]) {
                const double yA = static_cast<double>(pos3D[cyc[idx]].y);
                const double yB = static_cast<double>(pos3D[cyc[(idx + 1u) % m]].y);
                pMinY[k] = minVal(pMinY[k], minVal(yA, yB));
                pMaxY[k] = maxVal(pMaxY[k], maxVal(yA, yB));
                idx = (idx + 1u) % m;
                ++steps;
            }
            rimChains[k].push_back(cyc[idx]);
            while (steps < m && !isPostEdge[idx]) {
                idx = (idx + 1u) % m;
                rimChains[k].push_back(cyc[idx]);
                ++steps;
            }
            if (rimChains[k].size() < 2u) {
                splitOk = false;
                break;
            }
        }
        if (!splitOk) {
            ++diag.stripsRejected;
            continue;
        }
        std::reverse(rimChains[1].begin(), rimChains[1].end());
        const double mY0 = meanYOf(rimChains[0]), mY1 = meanYOf(rimChains[1]);
        if (!(std::abs(mY1 - mY0) > b.baseHeightTol)) {
            ++diag.stripsRejected;
            continue;
        }

        strips.push_back(OpenWallStrip{
            cIdx,
            (mY0 <= mY1) ? std::move(rimChains[0]) : std::move(rimChains[1]),
            (mY0 <= mY1) ? std::move(rimChains[1]) : std::move(rimChains[0]),
            pMinY, pMaxY,
        });
        ++diag.stripsValid;
    }

    if (diag.nonManifoldEdges > 0u) {
        diag.rejectionClass = WallRejectionClass::NonManifold;
        diag.reason = "non_manifold_wall_mesh";
        return false;
    }
    if (cylinderCandidates.size() > 1u) {
        diag.rejectionClass = WallRejectionClass::Ambiguous;
        diag.reason = "multiple_wall_cylinders";
        return false;
    }

    auto buildPolygonRimSegs = [](const std::vector<BoundaryPoint2D>& poly) {
        std::vector<std::pair<BoundaryPoint2D, BoundaryPoint2D>> segs;
        segs.reserve(poly.size());
        for (std::size_t i = 0u; i < poly.size(); ++i) {
            const BoundaryPoint2D pA = poly[i];
            const BoundaryPoint2D pB = poly[(i + 1u == poly.size()) ? 0u : (i + 1u)];
            const double len = std::hypot(static_cast<double>(pB.x) - static_cast<double>(pA.x),
                                          static_cast<double>(pB.y) - static_cast<double>(pA.y));
            if (std::isfinite(len) && len > 0.0) {
                segs.emplace_back(pA, pB);
            }
        }
        return segs;
    };

    // Commit Certificate A if a unique proven 3D wall cylinder was found.
    if (cylinderCandidates.size() == 1u) {
        const auto& win = cylinderCandidates[0];
        const auto& comp = components[win.compIndex];
        std::vector<std::pair<BoundaryPoint2D, BoundaryPoint2D>> rimSegsXZ;
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> rimKeyToSeg;
        for (std::size_t i = 0u; i < win.chosenRimVerts.size(); ++i) {
            const std::size_t u = win.chosenRimVerts[i];
            const std::size_t v = win.chosenRimVerts[(i + 1u) % win.chosenRimVerts.size()];
            const BoundaryPoint2D pA = toXZ(pos3D[u]), pB = toXZ(pos3D[v]);
            const double len = std::hypot(static_cast<double>(pB.x) - static_cast<double>(pA.x),
                                          static_cast<double>(pB.y) - static_cast<double>(pA.y));
            if (!std::isfinite(len) || !(len > b.weldTol)) continue;
            rimKeyToSeg.emplace(canonicalEdge(u, v), rimSegsXZ.size());
            rimSegsXZ.emplace_back(pA, pB);
        }
        const auto polyRimSegs = buildPolygonRimSegs(win.polygon);
        std::vector<bool> confirmedWallFace(mesh.triangles.size(), false);
        std::vector<ReconstructedWallFace> wallFaces;
        wallFaces.reserve(comp.size() * 2u);
        buildWallFaces(comp, rimSegsXZ, rimKeyToSeg, polyRimSegs, wallFaces, &confirmedWallFace);
        if (wallFaces.empty()) {
            diag.reason = "cylinder_zero_confirmed_wall_faces";
            return false;
        }
        outResult = finalizeBoundaryResult(
            mesh, BoundaryExtractionMethod::WallMeshCylinder, b.weldTol,
            candFaceIndices.size(), components.size(), win.polygon,
            std::move(wallFaces), confirmedWallFace);
        return true;
    }

    if (strips.empty()) {
        diag.reason = cylinderRimInvalid ? "cylinder_rim_invalid_polygon" : "no_valid_wall_strips";
        return false;
    }

    // 5. Commit Certificate B: Y-overlap-guarded XZ welding at weldTol + (on bottom rim only)
    //    Y-overlap- and 3D-surface-guarded proper 2D crossing splits + proven single 2-core cycle.
    auto tryChainStrips = [&](bool useTopRim,
                              bool allowProperCrossings,
                              MeshBoundaryDetailed& outRes,
                              CycleGraphStats& outStats,
                              bool& outAmbiguous) -> bool {
        outAmbiguous = false;
        struct StripEdgeRec {
            std::size_t stripIdx = 0u, chainEdgeIdx = 0u, slotA = 0u, slotB = 0u, v3A = 0u, v3B = 0u;
            std::size_t clusterA = 0u, clusterB = 0u;
            bool validEdge = false;
            std::vector<std::size_t> splitRawEdgeIds;
        };

        std::vector<WeldInput> slots;
        std::vector<StripEdgeRec> stripEdges;
        for (std::size_t s = 0u; s < strips.size(); ++s) {
            const auto& ch = useTopRim ? strips[s].topChain : strips[s].botChain;
            const auto& oppCh = useTopRim ? strips[s].botChain : strips[s].topChain;
            if (ch.size() < 2u) continue;

            std::vector<std::vector<std::size_t>> adjOpp(ch.size());
            if (ch.size() > 2u && !oppCh.empty()) {
                std::map<std::size_t, std::size_t> chIndexByV;
                for (std::size_t i = 1u; i + 1u < ch.size(); ++i) chIndexByV.emplace(ch[i], i);
                std::map<std::size_t, std::size_t> oppIndexByV;
                for (std::size_t j = 0u; j < oppCh.size(); ++j) oppIndexByV.emplace(oppCh[j], j);
                for (std::size_t t : components[strips[s].compIndex]) {
                    std::size_t chHits[3], oppHits[3];
                    std::size_t chN = 0u, oppN = 0u;
                    for (std::size_t v : uniqueTris[t].v) {
                        if (const auto it = chIndexByV.find(v); it != chIndexByV.end()) {
                            chHits[chN++] = it->second;
                        }
                        if (const auto it = oppIndexByV.find(v); it != oppIndexByV.end()) {
                            oppHits[oppN++] = it->second;
                        }
                    }
                    for (std::size_t a = 0u; a < chN; ++a) {
                        for (std::size_t k = 0u; k < oppN; ++k) {
                            adjOpp[chHits[a]].push_back(oppHits[k]);
                        }
                    }
                }
                for (std::size_t i = 1u; i + 1u < ch.size(); ++i) {
                    auto& ojs = adjOpp[i];
                    std::sort(ojs.begin(), ojs.end());
                    ojs.erase(std::unique(ojs.begin(), ojs.end()), ojs.end());
                }
            }

            const std::size_t baseSlot = slots.size();
            for (std::size_t i = 0u; i < ch.size(); ++i) {
                const Point& p = pos3D[ch[i]];
                double yLo = static_cast<double>(p.y), yHi = static_cast<double>(p.y);
                if (i == 0u) {
                    yLo = strips[s].postMinY[0];
                    yHi = strips[s].postMaxY[0];
                } else if (i + 1u == ch.size()) {
                    yLo = strips[s].postMinY[1];
                    yHi = strips[s].postMaxY[1];
                } else if (!oppCh.empty()) {
                    const auto& ojs = adjOpp[i];
                    bool haveOppY = false;
                    double oppY = static_cast<double>(p.y);
                    if (ch.size() == oppCh.size() &&
                        std::binary_search(ojs.begin(), ojs.end(), i)) {
                        oppY = static_cast<double>(pos3D[oppCh[i]].y);
                        haveOppY = true;
                    } else if (!ojs.empty()) {
                        const double px = static_cast<double>(p.x);
                        const double pz = static_cast<double>(p.z);
                        double bestD2 = std::numeric_limits<double>::infinity();
                        for (std::size_t oj : ojs) {
                            const Point& op = pos3D[oppCh[oj]];
                            const double dx = static_cast<double>(op.x) - px;
                            const double dz = static_cast<double>(op.z) - pz;
                            const double d2 = dx * dx + dz * dz;
                            if (d2 < bestD2) {
                                bestD2 = d2;
                                oppY = static_cast<double>(op.y);
                                haveOppY = true;
                            }
                        }
                        for (std::size_t k = 0u; k + 1u < ojs.size(); ++k) {
                            if (ojs[k + 1u] != ojs[k] + 1u) continue;
                            const Point& oa = pos3D[oppCh[ojs[k]]];
                            const Point& ob = pos3D[oppCh[ojs[k + 1u]]];
                            const double ax = static_cast<double>(oa.x), az = static_cast<double>(oa.z);
                            const double dx = static_cast<double>(ob.x) - ax, dz = static_cast<double>(ob.z) - az;
                            const double len2 = dx * dx + dz * dz;
                            if (!(len2 > 0.0) || !std::isfinite(len2)) continue;
                            double alpha = ((px - ax) * dx + (pz - az) * dz) / len2;
                            alpha = maxVal(0.0, minVal(1.0, alpha));
                            const double qx = ax + alpha * dx, qz = az + alpha * dz;
                            const double d2 = (px - qx) * (px - qx) + (pz - qz) * (pz - qz);
                            if (d2 < bestD2) {
                                bestD2 = d2;
                                oppY = static_cast<double>(oa.y) +
                                       alpha * (static_cast<double>(ob.y) - static_cast<double>(oa.y));
                                haveOppY = true;
                            }
                        }
                    }
                    if (haveOppY && std::isfinite(oppY)) {
                        yLo = minVal(static_cast<double>(p.y), oppY);
                        yHi = maxVal(static_cast<double>(p.y), oppY);
                    }
                }
                slots.push_back(WeldInput{Point{p.x, 0.f, p.z}, yLo, yHi});
            }
            for (std::size_t i = 0u; i + 1u < ch.size(); ++i) {
                stripEdges.push_back(StripEdgeRec{
                    s, i, baseSlot + i, baseSlot + i + 1u, ch[i], ch[i + 1u], 0u, 0u, false, {}});
            }
        }
        if (stripEdges.size() < 3u) {
            outStats.rawEdges = stripEdges.size();
            outStats.reasonCode = "too_few_rim_edges";
            return false;
        }

        std::vector<Point> weldedPts;
        std::vector<std::size_t> slotToCluster;
        if (!weldPoints(slots, b.weldTol, true, b.baseHeightTol, weldedPts, slotToCluster)) {
            outStats.reasonCode = "non_finite_2d_vertex";
            return false;
        }
        std::vector<BoundaryPoint2D> welded2D(weldedPts.size());
        for (std::size_t i = 0u; i < weldedPts.size(); ++i) welded2D[i] = toXZ(weldedPts[i]);

        for (auto& se : stripEdges) {
            se.clusterA = slotToCluster[se.slotA];
            se.clusterB = slotToCluster[se.slotB];
            se.validEdge = (se.clusterA != se.clusterB);
        }

        // Split strict proper 2D segment-segment crossings between distinct strips whose
        // interpolated 3D vertical intervals overlap AND whose local 3D strip triangles actually
        // intersect (resolves overlapping-corner wall strips on bottom rim without bridging gaps
        // or allowing tilt-induced top-rim false closures).
        struct ProperCrossingCand {
            std::size_t edgeA = 0u;
            std::size_t edgeB = 0u;
            double tA = 0.0;
            double tB = 0.0;
            BoundaryPoint2D pt{};
            double overlapLo = 0.0;
            double overlapHi = 0.0;
        };
        std::vector<std::vector<std::pair<double, std::size_t>>> edgeSplits(stripEdges.size());
        std::vector<ProperCrossingCand> newCrossings;

        if (allowProperCrossings) {
            std::vector<std::vector<std::size_t>> stripEdgeLocalTris(stripEdges.size());
            for (std::size_t idx = 0u; idx < stripEdges.size(); ++idx) {
                const auto& se = stripEdges[idx];
                if (!se.validEdge) continue;
                const auto& compTris = components[strips[se.stripIdx].compIndex];
                const auto& priCh = useTopRim ? strips[se.stripIdx].topChain : strips[se.stripIdx].botChain;
                const auto& oppCh = useTopRim ? strips[se.stripIdx].botChain : strips[se.stripIdx].topChain;
                const bool hasPairedOpp = (priCh.size() == oppCh.size() &&
                                           se.chainEdgeIdx + 1u < oppCh.size());
                const std::size_t oppA = hasPairedOpp ? oppCh[se.chainEdgeIdx] : static_cast<std::size_t>(-1);
                const std::size_t oppB = hasPairedOpp ? oppCh[se.chainEdgeIdx + 1u] : static_cast<std::size_t>(-1);
                auto& dst = stripEdgeLocalTris[idx];
                for (std::size_t t : compTris) {
                    const auto& tv = uniqueTris[t].v;
                    const bool hit =
                        tv[0] == se.v3A || tv[1] == se.v3A || tv[2] == se.v3A ||
                        tv[0] == se.v3B || tv[1] == se.v3B || tv[2] == se.v3B ||
                        (hasPairedOpp && (tv[0] == oppA || tv[1] == oppA || tv[2] == oppA ||
                                          tv[0] == oppB || tv[1] == oppB || tv[2] == oppB));
                    if (hit) dst.push_back(t);
                }
                if (dst.empty()) dst = compTris;
            }
            const double crossTol3D = maxVal(weldTol3D, b.baseHeightTol);

            for (std::size_t i = 0u; i < stripEdges.size(); ++i) {
                const auto& eA = stripEdges[i];
                if (!eA.validEdge) continue;
                const double ax = static_cast<double>(welded2D[eA.clusterA].x);
                const double ay = static_cast<double>(welded2D[eA.clusterA].y);
                const double bx = static_cast<double>(welded2D[eA.clusterB].x);
                const double by = static_cast<double>(welded2D[eA.clusterB].y);
                const double minXA = minVal(ax, bx), maxXA = maxVal(ax, bx);
                const double minYA = minVal(ay, by), maxYA = maxVal(ay, by);
                const double aYLo0 = slots[eA.slotA].yMin, aYHi0 = slots[eA.slotA].yMax;
                const double aYLo1 = slots[eA.slotB].yMin, aYHi1 = slots[eA.slotB].yMax;

                for (std::size_t j = i + 1u; j < stripEdges.size(); ++j) {
                    const auto& eB = stripEdges[j];
                    if (!eB.validEdge) continue;
                    if (eA.stripIdx == eB.stripIdx) continue;
                    if (eA.clusterA == eB.clusterA || eA.clusterA == eB.clusterB ||
                        eA.clusterB == eB.clusterA || eA.clusterB == eB.clusterB) {
                        continue;
                    }
                    const double cx = static_cast<double>(welded2D[eB.clusterA].x);
                    const double cy = static_cast<double>(welded2D[eB.clusterA].y);
                    const double dx = static_cast<double>(welded2D[eB.clusterB].x);
                    const double dy = static_cast<double>(welded2D[eB.clusterB].y);
                    if (maxXA < minVal(cx, dx) || maxVal(cx, dx) < minXA ||
                        maxYA < minVal(cy, dy) || maxVal(cy, dy) < minYA) {
                        continue;
                    }

                    const int s1 = detail::boundary_fog::orient2dSign(ax, ay, bx, by, cx, cy);
                    const int s2 = detail::boundary_fog::orient2dSign(ax, ay, bx, by, dx, dy);
                    const bool straddleAB = (s1 > 0 && s2 < 0) || (s1 < 0 && s2 > 0);
                    if (!straddleAB) continue;
                    const int s3 = detail::boundary_fog::orient2dSign(cx, cy, dx, dy, ax, ay);
                    const int s4 = detail::boundary_fog::orient2dSign(cx, cy, dx, dy, bx, by);
                    const bool straddleCD = (s3 > 0 && s4 < 0) || (s3 < 0 && s4 > 0);
                    if (!straddleCD) continue;

                    const double oA = std::abs(detail::boundary_fog::orient2d(cx, cy, dx, dy, ax, ay));
                    const double oB = std::abs(detail::boundary_fog::orient2d(cx, cy, dx, dy, bx, by));
                    const double oC = std::abs(detail::boundary_fog::orient2d(ax, ay, bx, by, cx, cy));
                    const double oD = std::abs(detail::boundary_fog::orient2d(ax, ay, bx, by, dx, dy));
                    const double denA = oA + oB;
                    const double denB = oC + oD;
                    if (!std::isfinite(denA) || !(denA > 0.0) || !std::isfinite(denB) || !(denB > 0.0)) {
                        continue;
                    }
                    const double tA = oA / denA;
                    const double tB = oC / denB;
                    if (!std::isfinite(tA) || !(tA > 0.0 && tA < 1.0) ||
                        !std::isfinite(tB) || !(tB > 0.0 && tB < 1.0)) {
                        continue;
                    }

                    const double bYLo0 = slots[eB.slotA].yMin, bYHi0 = slots[eB.slotA].yMax;
                    const double bYLo1 = slots[eB.slotB].yMin, bYHi1 = slots[eB.slotB].yMax;
                    const double yLoA = aYLo0 + tA * (aYLo1 - aYLo0);
                    const double yHiA = aYHi0 + tA * (aYHi1 - aYHi0);
                    const double yLoB = bYLo0 + tB * (bYLo1 - bYLo0);
                    const double yHiB = bYHi0 + tB * (bYHi1 - bYHi0);
                    const double loA = minVal(yLoA, yHiA), hiA = maxVal(yLoA, yHiA);
                    const double loB = minVal(yLoB, yHiB), hiB = maxVal(yLoB, yHiB);
                    const double overlapLo = maxVal(loA, loB);
                    const double overlapHi = minVal(hiA, hiB);
                    if (!std::isfinite(overlapLo) || !std::isfinite(overlapHi) ||
                        overlapLo > overlapHi + b.baseHeightTol) {
                        continue;
                    }

                    bool has3DHit = false;
                    for (std::size_t tIdxA : stripEdgeLocalTris[i]) {
                        const auto& ta = uniqueTris[tIdxA].v;
                        const Point& pa0 = pos3D[ta[0]];
                        const Point& pa1 = pos3D[ta[1]];
                        const Point& pa2 = pos3D[ta[2]];
                        for (std::size_t tIdxB : stripEdgeLocalTris[j]) {
                            const auto& tb = uniqueTris[tIdxB].v;
                            if (trianglesIntersect3D(pa0, pa1, pa2,
                                                     pos3D[tb[0]], pos3D[tb[1]], pos3D[tb[2]],
                                                     crossTol3D)) {
                                has3DHit = true;
                                break;
                            }
                        }
                        if (has3DHit) break;
                    }
                    if (!has3DHit) continue;

                    const double ixA = (oA <= oB) ? (ax + tA * (bx - ax)) : (bx + (oB / denA) * (ax - bx));
                    const double iyA = (oA <= oB) ? (ay + tA * (by - ay)) : (by + (oB / denA) * (ay - by));
                    const double ixB = (oC <= oD) ? (cx + tB * (dx - cx)) : (dx + (oD / denB) * (cx - dx));
                    const double iyB = (oC <= oD) ? (cy + tB * (dy - cy)) : (dy + (oD / denB) * (cy - dy));
                    double ix = 0.5 * (ixA + ixB);
                    double iy = 0.5 * (iyA + iyB);
                    if (ax == bx) ix = ax;
                    else if (cx == dx) ix = cx;
                    if (ay == by) iy = ay;
                    else if (cy == dy) iy = cy;

                    const BoundaryPoint2D pCross{
                        canonicalZero(static_cast<float>(ix)),
                        canonicalZero(static_cast<float>(iy)),
                    };
                    if (!std::isfinite(pCross.x) || !std::isfinite(pCross.y)) continue;

                    const double px = static_cast<double>(pCross.x);
                    const double py = static_cast<double>(pCross.y);
                    const bool nearA0 = (std::hypot(px - ax, py - ay) <= b.weldTol);
                    const bool nearA1 = (std::hypot(px - bx, py - by) <= b.weldTol);
                    const bool nearB0 = (std::hypot(px - cx, py - cy) <= b.weldTol);
                    const bool nearB1 = (std::hypot(px - dx, py - dy) <= b.weldTol);
                    if (!nearA0 && !nearA1 && !nearB0 && !nearB1) {
                        newCrossings.push_back(ProperCrossingCand{
                            i, j, tA, tB, pCross, overlapLo, overlapHi});
                    } else if ((nearA0 != nearA1) && !nearB0 && !nearB1) {
                        edgeSplits[j].emplace_back(tB, nearA0 ? eA.clusterA : eA.clusterB);
                    } else if ((nearB0 != nearB1) && !nearA0 && !nearA1) {
                        edgeSplits[i].emplace_back(tA, nearB0 ? eB.clusterA : eB.clusterB);
                    }
                }
            }

            if (!newCrossings.empty()) {
                std::vector<WeldInput> crossInputs;
                crossInputs.reserve(newCrossings.size());
                for (const auto& cc : newCrossings) {
                    crossInputs.push_back(WeldInput{Point{cc.pt.x, 0.f, cc.pt.y}, cc.overlapLo, cc.overlapHi});
                }
                std::vector<Point> weldedCrossPts;
                std::vector<std::size_t> crossMap;
                if (!weldPoints(crossInputs, b.weldTol, true, b.baseHeightTol, weldedCrossPts, crossMap)) {
                    outStats.reasonCode = "non_finite_crossing_vertex";
                    return false;
                }
                const std::size_t baseCrossVid = welded2D.size();
                welded2D.reserve(baseCrossVid + weldedCrossPts.size());
                for (const Point& cp : weldedCrossPts) {
                    welded2D.push_back(toXZ(cp));
                }
                for (std::size_t k = 0u; k < newCrossings.size(); ++k) {
                    const std::size_t crossVid = baseCrossVid + crossMap[k];
                    edgeSplits[newCrossings[k].edgeA].emplace_back(newCrossings[k].tA, crossVid);
                    edgeSplits[newCrossings[k].edgeB].emplace_back(newCrossings[k].tB, crossVid);
                }
            }
        }

        std::vector<std::pair<std::size_t, std::size_t>> rawEdges2D;
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> rawEdgeMap2D;
        auto addRawEdge2D = [&](std::size_t aVert, std::size_t bVert) -> std::size_t {
            const auto key = canonicalEdge(aVert, bVert);
            const auto [it, ins] = rawEdgeMap2D.emplace(key, rawEdges2D.size());
            if (ins) rawEdges2D.push_back(key);
            return it->second;
        };
        for (std::size_t idx = 0u; idx < stripEdges.size(); ++idx) {
            auto& se = stripEdges[idx];
            if (!se.validEdge) continue;
            auto& sp = edgeSplits[idx];
            if (sp.empty()) {
                se.splitRawEdgeIds.push_back(addRawEdge2D(se.clusterA, se.clusterB));
            } else {
                std::sort(sp.begin(), sp.end(), [](const auto& lhs, const auto& rhs) noexcept {
                    return (lhs.first < rhs.first) || (lhs.first == rhs.first && lhs.second < rhs.second);
                });
                std::size_t prev = se.clusterA;
                for (const auto& [tVal, vid] : sp) {
                    (void)tVal;
                    if (vid != prev && vid != se.clusterB) {
                        se.splitRawEdgeIds.push_back(addRawEdge2D(prev, vid));
                        prev = vid;
                    }
                }
                if (prev != se.clusterB) {
                    se.splitRawEdgeIds.push_back(addRawEdge2D(prev, se.clusterB));
                }
            }
        }

        std::vector<std::pair<std::size_t, std::size_t>> elemEdges2D;
        std::vector<std::vector<std::size_t>> rawToElem2D;
        std::vector<bool> edgeAlive2D;
        std::vector<BoundaryPoint2D> polygon;
        std::string cycleErr;
        if (!extractSingle2CoreCycle(welded2D, rawEdges2D, b.weldTol, elemEdges2D, rawToElem2D,
                                     edgeAlive2D, polygon, cycleErr, outAmbiguous, &outStats)) {
            return false;
        }

        // Confirm every strip that contributes at least one alive rim sub-edge to the 2-core loop.
        // Overhanging spur faces of participating strips are still excluded from visibleFaces,
        // while active loop faces attach to their surviving clipped rim sub-segments.
        std::vector<bool> stripHasAliveEdge(strips.size(), false);
        std::vector<std::vector<std::pair<BoundaryPoint2D, BoundaryPoint2D>>> stripRimSegs(strips.size());
        std::vector<std::vector<std::pair<BoundaryPoint2D, BoundaryPoint2D>>> stripDeadRimSegs(strips.size());
        std::vector<std::vector<std::pair<BoundaryPoint2D, BoundaryPoint2D>>> stripFallbackRimSegs(strips.size());
        std::vector<std::map<std::pair<std::size_t, std::size_t>, std::size_t>> stripRimKeys(strips.size());
        std::vector<std::map<std::pair<std::size_t, std::size_t>, std::size_t>> stripDeadRimKeys(strips.size());

        for (const auto& se : stripEdges) {
            if (!se.validEdge) continue;
            const auto& priCh = useTopRim ? strips[se.stripIdx].topChain : strips[se.stripIdx].botChain;
            const auto& oppCh = useTopRim ? strips[se.stripIdx].botChain : strips[se.stripIdx].topChain;
            const bool hasPairedOpp = (priCh.size() == oppCh.size() &&
                                       se.chainEdgeIdx + 1u < oppCh.size());

            const BoundaryPoint2D wA = welded2D[se.clusterA];
            const BoundaryPoint2D wB = welded2D[se.clusterB];
            const double dirX = static_cast<double>(wB.x) - static_cast<double>(wA.x);
            const double dirY = static_cast<double>(wB.y) - static_cast<double>(wA.y);

            bool hasAlive = false;
            bool hasDead = false;
            double minProj = std::numeric_limits<double>::infinity();
            double maxProj = -std::numeric_limits<double>::infinity();
            BoundaryPoint2D aliveA = wA, aliveB = wB;

            for (std::size_t rawEid : se.splitRawEdgeIds) {
                for (std::size_t eid : rawToElem2D[rawEid]) {
                    if (edgeAlive2D[eid]) {
                        hasAlive = true;
                        const std::size_t verts[2] = {elemEdges2D[eid].first, elemEdges2D[eid].second};
                        for (std::size_t vid : verts) {
                            const BoundaryPoint2D pt = welded2D[vid];
                            const double proj =
                                (static_cast<double>(pt.x) - static_cast<double>(wA.x)) * dirX +
                                (static_cast<double>(pt.y) - static_cast<double>(wA.y)) * dirY;
                            if (proj < minProj) {
                                minProj = proj;
                                aliveA = pt;
                            }
                            if (proj > maxProj) {
                                maxProj = proj;
                                aliveB = pt;
                            }
                        }
                    } else {
                        hasDead = true;
                    }
                }
            }

            if (!hasAlive) {
                const BoundaryPoint2D rawA = toXZ(pos3D[se.v3A]);
                const BoundaryPoint2D rawB = toXZ(pos3D[se.v3B]);
                const std::size_t deadIdx = stripDeadRimSegs[se.stripIdx].size();
                stripDeadRimSegs[se.stripIdx].emplace_back(rawA, rawB);
                stripDeadRimKeys[se.stripIdx].emplace(canonicalEdge(se.v3A, se.v3B), deadIdx);
                if (hasPairedOpp) {
                    stripDeadRimKeys[se.stripIdx].emplace(
                        canonicalEdge(oppCh[se.chainEdgeIdx], oppCh[se.chainEdgeIdx + 1u]), deadIdx);
                }
                continue;
            }

            stripHasAliveEdge[se.stripIdx] = true;
            const BoundaryPoint2D segA = hasDead ? aliveA : wA;
            const BoundaryPoint2D segB = hasDead ? aliveB : wB;
            const double segLen = std::hypot(static_cast<double>(segB.x) - static_cast<double>(segA.x),
                                             static_cast<double>(segB.y) - static_cast<double>(segA.y));
            const BoundaryPoint2D rawA = toXZ(pos3D[se.v3A]);
            const BoundaryPoint2D rawB = toXZ(pos3D[se.v3B]);
            const double rawLen = std::hypot(static_cast<double>(rawB.x) - static_cast<double>(rawA.x),
                                             static_cast<double>(rawB.y) - static_cast<double>(rawA.y));
            auto registerAliveSeg = [&](BoundaryPoint2D aPt, BoundaryPoint2D bPt) {
                const std::size_t segIdx = stripRimSegs[se.stripIdx].size();
                stripRimKeys[se.stripIdx].emplace(canonicalEdge(se.v3A, se.v3B), segIdx);
                if (hasPairedOpp) {
                    stripRimKeys[se.stripIdx].emplace(
                        canonicalEdge(oppCh[se.chainEdgeIdx], oppCh[se.chainEdgeIdx + 1u]), segIdx);
                }
                stripRimSegs[se.stripIdx].emplace_back(aPt, bPt);
            };
            if (std::isfinite(segLen) && segLen > b.weldTol) {
                registerAliveSeg(segA, segB);
            } else if (std::isfinite(rawLen) && rawLen > b.weldTol) {
                registerAliveSeg(rawA, rawB);
            } else if (std::isfinite(segLen) && segLen > 0.0) {
                stripFallbackRimSegs[se.stripIdx].emplace_back(segA, segB);
            } else if (std::isfinite(rawLen) && rawLen > 0.0) {
                stripFallbackRimSegs[se.stripIdx].emplace_back(rawA, rawB);
            }
        }

        const auto polyRimSegs = buildPolygonRimSegs(polygon);
        std::vector<bool> confirmedWallFace(mesh.triangles.size(), false);
        std::vector<ReconstructedWallFace> wallFaces;
        for (std::size_t s = 0u; s < strips.size(); ++s) {
            if (!stripHasAliveEdge[s]) continue;
            const auto& compTris = components[strips[s].compIndex];
            for (std::size_t t : compTris) {
                for (std::uint32_t faceIdx : uniqueTris[t].faceIndices) {
                    confirmedWallFace[faceIdx] = true;
                }
            }
            const auto& fallbackSegs = !polyRimSegs.empty() ? polyRimSegs : stripFallbackRimSegs[s];
            if (stripDeadRimKeys[s].empty()) {
                buildWallFaces(compTris, stripRimSegs[s], stripRimKeys[s],
                               fallbackSegs, wallFaces, &confirmedWallFace);
            } else {
                std::vector<std::size_t> activeTris;
                activeTris.reserve(compTris.size());
                for (std::size_t t : compTris) {
                    bool touchesAlive = false;
                    bool touchesDead = false;
                    for (std::size_t eid : uniqueTris[t].elemEdgeIds) {
                        if (stripRimKeys[s].find(elemEdges3D[eid]) != stripRimKeys[s].end()) {
                            touchesAlive = true;
                            break;
                        }
                        if (stripDeadRimKeys[s].find(elemEdges3D[eid]) != stripDeadRimKeys[s].end()) {
                            touchesDead = true;
                        }
                    }
                    if (touchesAlive) {
                        activeTris.push_back(t);
                    } else if (!touchesDead) {
                        const Point& p0 = pos3D[uniqueTris[t].v[0]];
                        const Point& p1 = pos3D[uniqueTris[t].v[1]];
                        const Point& p2 = pos3D[uniqueTris[t].v[2]];
                        double minAliveD = std::numeric_limits<double>::infinity();
                        for (const auto& seg : stripRimSegs[s]) {
                            minAliveD = minVal(minAliveD,
                                               triangleMaxDistToSegmentXZ(p0, p1, p2, seg.first, seg.second));
                        }
                        double minDeadD = std::numeric_limits<double>::infinity();
                        for (const auto& seg : stripDeadRimSegs[s]) {
                            minDeadD = minVal(minDeadD,
                                              triangleMaxDistToSegmentXZ(p0, p1, p2, seg.first, seg.second));
                        }
                        if (minAliveD <= minDeadD) {
                            activeTris.push_back(t);
                        }
                    }
                }
                buildWallFaces(activeTris, stripRimSegs[s], stripRimKeys[s],
                               fallbackSegs, wallFaces, &confirmedWallFace);
            }
        }
        if (wallFaces.empty()) {
            outStats.reasonCode = "zero_confirmed_wall_faces";
            return false;
        }

        outRes = finalizeBoundaryResult(
            mesh, BoundaryExtractionMethod::WallMeshPanelLoop, b.weldTol,
            candFaceIndices.size(), strips.size(), std::move(polygon),
            std::move(wallFaces), confirmedWallFace);
        return true;
    };

    bool botAmbiguous = false;
    if (tryChainStrips(false, true, outResult, diag.botStats, botAmbiguous)) return true;
    if (botAmbiguous) {
        diag.rejectionClass = WallRejectionClass::Ambiguous;
        diag.reason = diag.botStats.reasonCode;
        return false;
    }
    bool topAmbiguous = false;
    diag.hasTopStats = true;
    // Top-rim fallback permits welded/T-junction loops only; disallow proper crossing splits
    // here so inward-tilted walls cannot falsely close over an open bottom-rim gap.
    if (tryChainStrips(true, false, outResult, diag.topStats, topAmbiguous)) return true;
    if (topAmbiguous) {
        diag.rejectionClass = WallRejectionClass::Ambiguous;
        diag.reason = diag.topStats.reasonCode;
        return false;
    }

    // Retain all validated open wall strips for honest diagnostic inspection without bridging gaps.
    if (outMeasuredOpenStrips) {
        outMeasuredOpenStrips->reserve(strips.size());
        for (std::size_t s = 0u; s < strips.size(); ++s) {
            MeasuredOpenStrip mos{};
            mos.componentIndex = strips[s].compIndex;
            mos.bottomRimXZ.reserve(strips[s].botChain.size());
            for (std::size_t v : strips[s].botChain) mos.bottomRimXZ.push_back(toXZ(pos3D[v]));
            mos.topRimXZ.reserve(strips[s].topChain.size());
            for (std::size_t v : strips[s].topChain) mos.topRimXZ.push_back(toXZ(pos3D[v]));

            std::vector<std::pair<BoundaryPoint2D, BoundaryPoint2D>> rimSegsXZ, fallbackRimSegsXZ;
            std::map<std::pair<std::size_t, std::size_t>, std::size_t> rimKeyToSeg;
            auto collectChainRims = [&](const std::vector<std::size_t>& chain, bool primary) {
                for (std::size_t i = 0u; i + 1u < chain.size(); ++i) {
                    const std::size_t u = chain[i], v = chain[i + 1u];
                    const BoundaryPoint2D pA = toXZ(pos3D[u]), pB = toXZ(pos3D[v]);
                    const double len = std::hypot(static_cast<double>(pB.x) - static_cast<double>(pA.x),
                                                  static_cast<double>(pB.y) - static_cast<double>(pA.y));
                    if (!std::isfinite(len) || !(len > 0.0)) continue;
                    if (len > b.weldTol && primary) {
                        rimKeyToSeg.emplace(canonicalEdge(u, v), rimSegsXZ.size());
                        rimSegsXZ.emplace_back(pA, pB);
                    } else {
                        fallbackRimSegsXZ.emplace_back(pA, pB);
                    }
                }
            };
            collectChainRims(strips[s].botChain, true);
            collectChainRims(strips[s].topChain, rimSegsXZ.empty());
            buildWallFaces(components[strips[s].compIndex], rimSegsXZ, rimKeyToSeg,
                           fallbackRimSegsXZ, mos.wallFaces, nullptr);
            if (!mos.wallFaces.empty()) {
                outMeasuredOpenStrips->push_back(std::move(mos));
            }
        }
    }

    diag.reason = diag.botStats.reasonCode;
    return false;
}

enum class MeshBoundaryExtractStatus : std::uint8_t {
    Extracted = 0,
    MissingClosedLoop = 1,
    Ambiguous = 2,
    NonManifold = 3,
};

struct MeshBoundaryExtractOutcome {
    MeshBoundaryExtractStatus status = MeshBoundaryExtractStatus::MissingClosedLoop;
    MeshBoundaryDetailed detailed{};
    std::vector<MeasuredOpenStrip> measuredOpenStrips;
    std::vector<ReconstructedWallFace> measuredWallFaces;
    double weldTol = 0.0;
    WallRejectionDiagnostics diagnostics{};
    std::string errorMessage;
};

inline MeshBoundaryExtractOutcome tryExtractMeshBoundaryDetailed(const ZoneMap& mesh) {
    MeshBoundaryExtractOutcome outcome{};
    const MeshBoundsInfo b = computeMeshBounds(mesh);
    outcome.weldTol = b.weldTol;

    // Pass 1: Geometry-only upright vertical triangles collapsing to horizontal XZ segments.
    std::vector<CandidateWallFace> candidates = collectUprightWallCandidates(mesh, b);
    std::string pass1Error = "missing closed vertical perimeter wall loop";
    bool pass1Ambiguous = false;
    CycleGraphStats pass1Stats{};
    pass1Stats.reasonCode = candidates.empty() ? "no_upright_faces" : "too_few_edges";

    if (!candidates.empty()) {
        std::vector<BoundaryPoint2D> uniqueRawPoints;
        uniqueRawPoints.reserve(candidates.size() * 2u);
        for (const auto& c : candidates) {
            uniqueRawPoints.push_back(c.rawA);
            uniqueRawPoints.push_back(c.rawB);
        }
        std::sort(uniqueRawPoints.begin(), uniqueRawPoints.end(), Point2DLess{});
        uniqueRawPoints.erase(
            std::unique(uniqueRawPoints.begin(), uniqueRawPoints.end(),
                        [](const BoundaryPoint2D& a, const BoundaryPoint2D& bPt) noexcept {
                            return a.x == bPt.x && a.y == bPt.y;
                        }),
            uniqueRawPoints.end());

        std::vector<WeldInput> rawPts;
        rawPts.reserve(uniqueRawPoints.size());
        for (const auto& pt : uniqueRawPoints) rawPts.push_back(WeldInput{Point{pt.x, 0.f, pt.y}, 0.0, 0.0});

        std::vector<Point> weldedPts;
        std::vector<std::size_t> rawToCluster;
        if (!weldPoints(rawPts, b.weldTol, false, 0.0, weldedPts, rawToCluster)) {
            throw std::runtime_error("non-finite welded vertex during boundary extraction");
        }
        std::vector<BoundaryPoint2D> weldedVertices(weldedPts.size());
        for (std::size_t i = 0u; i < weldedPts.size(); ++i) weldedVertices[i] = toXZ(weldedPts[i]);

        auto findWelded = [&](BoundaryPoint2D pt) -> std::size_t {
            const auto it = std::lower_bound(uniqueRawPoints.begin(), uniqueRawPoints.end(), pt, Point2DLess{});
            return rawToCluster[static_cast<std::size_t>(it - uniqueRawPoints.begin())];
        };

        std::vector<std::pair<std::size_t, std::size_t>> rawEdges;
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> rawEdgeMap;
        for (auto& cand : candidates) {
            const std::size_t u = findWelded(cand.rawA), v = findWelded(cand.rawB);
            if (u == v) continue;
            const auto key = canonicalEdge(u, v);
            const auto [it, ins] = rawEdgeMap.emplace(key, rawEdges.size());
            if (ins) rawEdges.push_back(key);
            cand.rawEdgeId = it->second;
            cand.validEdge = true;
        }

        std::vector<std::pair<std::size_t, std::size_t>> elemEdges;
        std::vector<std::vector<std::size_t>> rawEdgeElemIds;
        std::vector<bool> edgeAlive;
        std::vector<BoundaryPoint2D> polygon;
        if (extractSingle2CoreCycle(weldedVertices, rawEdges, b.weldTol, elemEdges, rawEdgeElemIds,
                                    edgeAlive, polygon, pass1Error, pass1Ambiguous, &pass1Stats)) {
            std::vector<bool> confirmedWallFace(mesh.triangles.size(), false);
            std::vector<ReconstructedWallFace> wallFaces;
            wallFaces.reserve(candidates.size());
            for (const auto& cand : candidates) {
                if (!cand.validEdge) continue;
                const auto& subs = rawEdgeElemIds[cand.rawEdgeId];
                if (subs.empty()) continue;
                bool allOnLoop = true;
                for (std::size_t eid : subs) {
                    if (!edgeAlive[eid]) {
                        allOnLoop = false;
                        break;
                    }
                }
                if (allOnLoop) {
                    confirmedWallFace[cand.faceIndex] = true;
                    wallFaces.push_back(makeReconstructedWallFace(mesh, cand.faceIndex, cand.rawA, cand.rawB));
                }
            }
            outcome.status = MeshBoundaryExtractStatus::Extracted;
            outcome.detailed = finalizeBoundaryResult(
                mesh, BoundaryExtractionMethod::UprightVerticalLoop, b.weldTol,
                candidates.size(), 1u, std::move(polygon),
                std::move(wallFaces), confirmedWallFace);
            return outcome;
        }
    }

    if (pass1Ambiguous) {
        outcome.status = MeshBoundaryExtractStatus::Ambiguous;
        outcome.errorMessage = std::move(pass1Error);
        return outcome;
    }

    // Pass 2: Real-metadata wall extraction with proven 3D/XZ closure and exact rejection diagnostics.
    outcome.diagnostics.pass1UprightFaces = candidates.size();
    outcome.diagnostics.pass1Reason = pass1Stats.reasonCode;
    if (tryExtractMetadataWallLoop(mesh, b, outcome.detailed, outcome.diagnostics, &outcome.measuredOpenStrips)) {
        outcome.status = MeshBoundaryExtractStatus::Extracted;
        outcome.measuredOpenStrips.clear();
        return outcome;
    }

    if (outcome.diagnostics.rejectionClass == WallRejectionClass::NonManifold) {
        outcome.status = MeshBoundaryExtractStatus::NonManifold;
        outcome.measuredOpenStrips.clear();
        outcome.errorMessage =
            "non-manifold vertical perimeter wall mesh [" + outcome.diagnostics.format() + "]";
        return outcome;
    }
    if (outcome.diagnostics.rejectionClass == WallRejectionClass::Ambiguous) {
        outcome.status = MeshBoundaryExtractStatus::Ambiguous;
        outcome.measuredOpenStrips.clear();
        outcome.errorMessage =
            "ambiguous vertical perimeter wall loop [" + outcome.diagnostics.format() + "]";
        return outcome;
    }

    outcome.status = MeshBoundaryExtractStatus::MissingClosedLoop;
    std::size_t totalStripFaces = 0u;
    for (const auto& strip : outcome.measuredOpenStrips) totalStripFaces += strip.wallFaces.size();
    outcome.measuredWallFaces.reserve(totalStripFaces);
    for (const auto& strip : outcome.measuredOpenStrips) {
        outcome.measuredWallFaces.insert(
            outcome.measuredWallFaces.end(), strip.wallFaces.begin(), strip.wallFaces.end());
    }
    outcome.errorMessage =
        "missing closed vertical perimeter wall loop [" + outcome.diagnostics.format() + "]";
    return outcome;
}

} // namespace mesh_boundary
} // namespace detail

inline detail::mesh_boundary::MeshBoundaryDetailed extractMeshBoundaryDetailed(const ZoneMap& mesh) {
    auto outcome = detail::mesh_boundary::tryExtractMeshBoundaryDetailed(mesh);
    if (outcome.status == detail::mesh_boundary::MeshBoundaryExtractStatus::Extracted) {
        return std::move(outcome.detailed);
    }
    throw std::runtime_error(outcome.errorMessage);
}

inline MeshBoundary extractMeshBoundary(const ZoneMap& mesh) {
    return extractMeshBoundaryDetailed(mesh).boundary;
}

} // namespace pp
