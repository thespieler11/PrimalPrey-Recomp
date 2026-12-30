#pragma once
#include "renderer/mesh_boundary.hpp"
#include <array>
#include <iostream>
#include <numeric>
#include <string_view>

namespace pp::detail::still_boundary {

constexpr std::size_t kMaxOutlineVerts = 4096u;
constexpr double kPi = 3.14159265358979323846, kTwoPi = 6.28318530717958647692, kHorizMinNy = 0.70, kVertMaxNy = 0.01;
constexpr double kWaterHorizMinNy = 0.95, kMinWaterTriFatness = 0.01;
constexpr double kAdjWaterMinInsideFrac = 0.40, kFallbackWaterMinInsideFrac = 0.55;
inline double asD(float v) noexcept { return static_cast<double>(v); }

inline std::vector<BoundaryPoint2D> convexHullCCW(std::vector<BoundaryPoint2D> pts) {
    std::sort(pts.begin(), pts.end(), mesh_boundary::Point2DLess{});
    pts.erase(std::unique(pts.begin(), pts.end(), [](BoundaryPoint2D a, BoundaryPoint2D b) noexcept { return a.x == b.x && a.y == b.y; }), pts.end());
    if (pts.size() < 3u) return {};
    std::vector<BoundaryPoint2D> h; h.reserve(pts.size() * 2u);
    auto turn = [](BoundaryPoint2D o, BoundaryPoint2D a, BoundaryPoint2D b) noexcept {
        return boundary_fog::orient2dSign(asD(o.x), asD(o.y), asD(a.x), asD(a.y), asD(b.x), asD(b.y));
    };
    for (const auto& p : pts) { while (h.size() >= 2u && turn(h[h.size() - 2u], h.back(), p) <= 0) h.pop_back(); h.push_back(p); }
    for (std::size_t lo = h.size() + 1u, i = pts.size() - 1u; i-- > 0u;) {
        while (h.size() >= lo && turn(h[h.size() - 2u], h.back(), pts[i]) <= 0) h.pop_back(); h.push_back(pts[i]);
    }
    h.pop_back();
    if (h.size() < 3u || h.size() > kMaxOutlineVerts) return {};
    std::rotate(h.begin(), std::min_element(h.begin(), h.end(), mesh_boundary::Point2DLess{}), h.end());
    try { (void)validateBoundaryPolygon(h); } catch (const std::exception&) { return {}; }
    return h;
}

inline std::vector<BoundaryPoint2D> traceOuterPolygon(
    const std::vector<BoundaryPoint2D>& verts,
    const std::vector<std::pair<std::size_t, std::size_t>>& edges, double domArea) {
    constexpr std::size_t kNone = static_cast<std::size_t>(-1);
    const std::size_t vN = verts.size(), eN = edges.size();
    if (vN < 3u || eN < 3u || !(domArea > 0.0)) return {};
    std::vector<std::vector<std::pair<std::size_t, std::size_t>>> adj(vN);
    std::vector<std::size_t> deg(vN, 0u), peel, stack, pos(vN, kNone);
    for (std::size_t e = 0u; e < eN; ++e) {
        adj[edges[e].first].emplace_back(edges[e].second, e); ++deg[edges[e].first];
        adj[edges[e].second].emplace_back(edges[e].first, e); ++deg[edges[e].second];
    }
    std::vector<bool> alive(eN, true), usedHalf(eN * 2u, false);
    for (std::size_t v = 0u; v < vN; ++v) if (deg[v] == 1u) peel.push_back(v);
    while (!peel.empty()) {
        const std::size_t u = peel.back(); peel.pop_back();
        if (deg[u] == 1u) for (const auto& [nb, e] : adj[u]) if (alive[e]) {
            alive[e] = false; --deg[u]; if (--deg[nb] == 1u) peel.push_back(nb); break;
        }
    }
    std::size_t v0 = kNone;
    for (std::size_t v = 0u; v < vN; ++v)
        if (deg[v] >= 2u && (v0 == kNone || mesh_boundary::Point2DLess{}(verts[v], verts[v0]))) v0 = v;
    if (v0 == kNone) return {};
    auto ang = [&](std::size_t a, std::size_t b) noexcept {
        return std::atan2(asD(verts[b].y) - asD(verts[a].y), asD(verts[b].x) - asD(verts[a].x));
    };
    auto pick = [&](std::size_t c, std::size_t p, double back) {
        std::size_t bn = kNone, be = kNone; double bd = std::numeric_limits<double>::infinity();
        for (const auto& [nb, e] : adj[c]) if (alive[e] && nb != p) {
            double d = ang(c, nb) - back; while (d <= 0.0) d += kTwoPi;
            if (d < bd || (d == bd && nb < bn)) { bd = d; bn = nb; be = e; }
        }
        return std::make_pair(bn, be);
    };
    auto [curV, curE] = pick(v0, kNone, kPi);
    if (curV == kNone) return {};
    stack.push_back(v0); pos[v0] = 0u;
    std::vector<BoundaryPoint2D> bestPoly; double bestArea = 0.0;
    for (std::size_t prevV = v0, step = 0u; step <= eN * 2u; ++step) {
        const std::size_t hId = curE * 2u + ((prevV == edges[curE].first) ? 0u : 1u);
        if (usedHalf[hId]) break;
        usedHalf[hId] = true;
        if (pos[curV] != kNone) {
            const std::size_t s = pos[curV];
            if (stack.size() - s >= 3u) {
                std::vector<BoundaryPoint2D> poly; poly.reserve(stack.size() - s);
                for (std::size_t k = s; k < stack.size(); ++k) poly.push_back(verts[stack[k]]);
                mesh_boundary::simplifyForwardCollinear(poly);
                const double a = (poly.size() >= 3u && poly.size() <= kMaxOutlineVerts)
                    ? boundary_fog::exactPolygonSignedArea(poly) : 0.0;
                if (std::isfinite(a) && a > bestArea)
                    try { (void)validateBoundaryPolygon(poly); bestArea = a; bestPoly = std::move(poly); }
                    catch (const std::exception&) {}
            }
            for (std::size_t k = s + 1u; k < stack.size(); ++k) pos[stack[k]] = kNone;
            stack.resize(s + 1u);
        } else { pos[curV] = stack.size(); stack.push_back(curV); }
        const auto [nx, ne] = pick(curV, prevV, ang(curV, prevV));
        if (nx == kNone) break;
        prevV = curV; curV = nx; curE = ne;
    }
    if (bestPoly.empty() || !(bestArea >= 0.65 * domArea)) return {};
    std::rotate(bestPoly.begin(), std::min_element(bestPoly.begin(), bestPoly.end(), mesh_boundary::Point2DLess{}), bestPoly.end());
    return bestPoly;
}

inline double clippedTrianglePolygonArea(
    double ax, double ay, double bx, double by, double cx, double cy,
    const std::vector<BoundaryPoint2D>& poly,
    std::vector<std::pair<double, double>>& cur,
    std::vector<std::pair<double, double>>& next) {
    const std::array<std::pair<double, double>, 3> tri = {
        std::make_pair(0.0, 0.0),
        std::make_pair(bx - ax, by - ay),
        std::make_pair(cx - ax, cy - ay),
    };
    cur.clear();
    cur.reserve(poly.size() + 6u);
    for (const auto& pt : poly) cur.emplace_back(asD(pt.x) - ax, asD(pt.y) - ay);
    next.reserve(cur.size() + 6u);

    for (std::size_t e = 0u; e < 3u; ++e) {
        if (cur.size() < 3u) return 0.0;
        const auto& ea = tri[e];
        const auto& eb = tri[(e + 1u == 3u) ? 0u : (e + 1u)];
        const double ex = eb.first - ea.first, ey = eb.second - ea.second;
        auto side = [&](const std::pair<double, double>& p) noexcept {
            return ex * (p.second - ea.second) - ey * (p.first - ea.first);
        };
        next.clear();
        auto prev = cur.back();
        double prevD = side(prev);
        for (const auto& curr : cur) {
            const double currD = side(curr);
            const bool prevIn = (prevD >= 0.0);
            const bool currIn = (currD >= 0.0);
            if (prevIn != currIn && prevD != 0.0 && currD != 0.0) {
                const double aD = std::abs(prevD), bD = std::abs(currD), denom = aD + bD;
                if (denom > 0.0) {
                    const double ix = (aD <= bD)
                        ? (prev.first + (aD / denom) * (curr.first - prev.first))
                        : (curr.first + (bD / denom) * (prev.first - curr.first));
                    const double iy = (aD <= bD)
                        ? (prev.second + (aD / denom) * (curr.second - prev.second))
                        : (curr.second + (bD / denom) * (prev.second - curr.second));
                    next.emplace_back(ix, iy);
                }
            }
            if (currIn) next.push_back(curr);
            prev = curr;
            prevD = currD;
        }
        cur.swap(next);
    }
    if (cur.size() < 3u) return 0.0;
    double twiceArea = 0.0;
    for (std::size_t i = 0u; i < cur.size(); ++i) {
        const auto& p0 = cur[i];
        const auto& p1 = cur[(i + 1u == cur.size()) ? 0u : (i + 1u)];
        twiceArea += p0.first * p1.second - p1.first * p0.second;
    }
    return std::isfinite(twiceArea) ? (0.5 * std::abs(twiceArea)) : 0.0;
}

inline double measureTrianglePolygonInteriorArea(
    const Point& p0, const Point& p1, const Point& p2,
    const std::vector<BoundaryPoint2D>& poly,
    double pMinX, double pMaxX, double pMinZ, double pMaxZ, double xzSpan,
    double& outTriArea,
    std::vector<std::pair<double, double>>& clipCur,
    std::vector<std::pair<double, double>>& clipNext) {
    outTriArea = 0.0;
    double x0 = asD(p0.x), y0 = asD(p0.z);
    double x1 = asD(p1.x), y1 = asD(p1.z);
    double x2 = asD(p2.x), y2 = asD(p2.z);

    const double tMinX = mesh_boundary::minVal(x0, mesh_boundary::minVal(x1, x2));
    const double tMaxX = mesh_boundary::maxVal(x0, mesh_boundary::maxVal(x1, x2));
    const double tMinZ = mesh_boundary::minVal(y0, mesh_boundary::minVal(y1, y2));
    const double tMaxZ = mesh_boundary::maxVal(y0, mesh_boundary::maxVal(y1, y2));
    if (tMaxX <= pMinX || tMinX >= pMaxX || tMaxZ <= pMinZ || tMinZ >= pMaxZ) return 0.0;

    const int triSign = boundary_fog::orient2dSign(x0, y0, x1, y1, x2, y2);
    if (triSign == 0) return 0.0;
    if (triSign < 0) {
        std::swap(x1, x2);
        std::swap(y1, y2);
    }

    const double triArea = 0.5 * std::abs(boundary_fog::orient2d(x0, y0, x1, y1, x2, y2));
    if (!std::isfinite(triArea) || !(triArea > 0.0)) return 0.0;
    outTriArea = triArea;

    // For a triangle whose centroid is exterior, positive polygon overlap requires at least one
    // polygon edge bbox intersecting the triangle bbox (otherwise the triangle is wholly exterior).
    bool anyEdgeNearTri = false;
    const std::size_t n = poly.size();
    for (std::size_t i = 0u; i < n; ++i) {
        const std::size_t j = (i + 1u == n) ? 0u : (i + 1u);
        const double ax = asD(poly[i].x), ay = asD(poly[i].y);
        const double bx = asD(poly[j].x), by = asD(poly[j].y);
        if (mesh_boundary::maxVal(ax, bx) >= tMinX && mesh_boundary::minVal(ax, bx) <= tMaxX &&
            mesh_boundary::maxVal(ay, by) >= tMinZ && mesh_boundary::minVal(ay, by) <= tMaxZ) {
            anyEdgeNearTri = true;
            break;
        }
    }
    if (!anyEdgeNearTri) return 0.0;

    const double clippedArea = clippedTrianglePolygonArea(x0, y0, x1, y1, x2, y2, poly, clipCur, clipNext);
    const double tDiag = std::hypot(tMaxX - tMinX, tMaxZ - tMinZ);
    const double areaTol = mesh_boundary::maxVal(1e-6 * triArea, 1e-10 * tDiag * mesh_boundary::maxVal(tDiag, xzSpan));
    if (!std::isfinite(clippedArea) || !(clippedArea > areaTol)) return 0.0;
    return mesh_boundary::minVal(clippedArea, triArea);
}

struct WaterFaceInfo {
    std::size_t face = 0u;
    double area = 0.0;
    double maxEdge = 0.0;
    double minY = 0.0;
    double maxY = 0.0;
    double meanY = 0.0;
    double ySpread = 0.0;
    double clippedArea = 0.0;
    double insideFrac = 0.0;
};

inline double maxTriangleExteriorDistance(
    const Point& v0, const Point& v1, const Point& v2,
    const BoundaryZonePolygon& outline) {
    const std::array<BoundaryPoint2D, 4> probes = {
        mesh_boundary::toXZ(v0),
        mesh_boundary::toXZ(v1),
        mesh_boundary::toXZ(v2),
        BoundaryPoint2D{static_cast<float>((asD(v0.x) + asD(v1.x) + asD(v2.x)) / 3.0),
                        static_cast<float>((asD(v0.z) + asD(v1.z) + asD(v2.z)) / 3.0)},
    };
    double maxExtDist = 0.0;
    for (const auto& pt : probes) {
        const BoundaryDistanceSample ds = outline.measureDistance(pt);
        if (ds.region == BoundaryRegion::Exterior) {
            maxExtDist = mesh_boundary::maxVal(maxExtDist, std::abs(asD(ds.signedDistance)));
        }
    }
    return maxExtDist;
}

struct StillBoundaryEstimate {
    MeshBoundary boundary;
    std::vector<std::uint32_t> framingVisibleFaces;
};

struct StillVisibleFaceSummary {
    std::vector<std::uint32_t> visibleFaces;
    std::vector<std::uint32_t> framingVisibleFaces;
    std::size_t exclWall = 0u;
    std::size_t exclTrans = 0u;
    std::size_t keptWater = 0u;
    std::size_t overlapWater = 0u;
    std::size_t exclWater = 0u;
    const char* overlapMode = "adjacent_surface";
};

inline StillVisibleFaceSummary filterStillVisibleFaces(
    const ZoneMap& mesh,
    const std::vector<BoundaryPoint2D>& polygon,
    const std::vector<bool>* confirmedWallMask = nullptr,
    bool keepAllWaterFaces = false) {
    using namespace mesh_boundary;
    const std::size_t triN = mesh.triangles.size(), vertN = mesh.vertices.size();
    if (triN == 0u || triN > static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)()))
        throw std::runtime_error("invalid triangle count for still boundary");
    const ZoneMaterialMetadata matMeta = classifyZoneMaterials(mesh);
    std::vector<std::uint8_t> faceKind(triN, 0u); // face:1=excl_trans/nonrendered,2=water,3=wall
    double minX = std::numeric_limits<double>::infinity(), maxX = -minX, minY = minX, maxY = -minX, minZ = minX, maxZ = -minX;
    double terrainMaxY = -std::numeric_limits<double>::infinity();
    bool hasDryTerrain = false;
    std::vector<double> faceAbsNy(triN, 0.0);
    std::size_t exclWallN = 0u, exclTransN = 0u, keptWater = 0u, overlapWater = 0u, exclWater = 0u;
    for (std::size_t f = 0u; f < triN; ++f) {
        const auto& tri = mesh.triangles[f];
        for (unsigned v : tri.vertices) {
            if (v >= vertN) throw std::runtime_error("mesh triangle vertex index out of range");
            const Point& p = mesh.vertices[v].position;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                throw std::runtime_error("mesh contains non-finite vertex position");
            minX = minVal(minX, asD(p.x)); maxX = maxVal(maxX, asD(p.x));
            minY = minVal(minY, asD(p.y)); maxY = maxVal(maxY, asD(p.y));
            minZ = minVal(minZ, asD(p.z)); maxZ = maxVal(maxZ, asD(p.z));
        }
        if (confirmedWallMask && f < confirmedWallMask->size() && (*confirmedWallMask)[f]) {
            faceKind[f] = 3u;
            ++exclWallN;
            continue;
        }
        const FaceMaterialInfo fm = classifyFaceMaterial(tri, matMeta);
        const Point &a = mesh.vertices[tri.vertices[0]].position, &b = mesh.vertices[tri.vertices[1]].position, &c = mesh.vertices[tri.vertices[2]].position;
        const double ux = asD(b.x) - asD(a.x), uy = asD(b.y) - asD(a.y), uz = asD(b.z) - asD(a.z);
        const double vx = asD(c.x) - asD(a.x), vy = asD(c.y) - asD(a.y), vz = asD(c.z) - asD(a.z);
        const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx, nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
        const double absNy = (std::isfinite(nLen) && nLen > 0.0) ? (std::abs(ny) / nLen) : 0.0;
        faceAbsNy[f] = absNy;
        if (fm.isNonRenderedCode || fm.allTransparentTex || (fm.anyTransparentTex && !(absNy >= kHorizMinNy))) { faceKind[f] = 1u; ++exclTransN; }
        else if (fm.isWaterSurface) faceKind[f] = 2u;
        else if (!fm.anyTransparentTex && !fm.anyLiquidTex && absNy > kVertMaxNy) {
            hasDryTerrain = true;
            terrainMaxY = maxVal(terrainMaxY, maxVal(asD(a.y), maxVal(asD(b.y), asD(c.y))));
        }
    }
    const double xzSpan = std::hypot(maxX - minX, maxZ - minZ);
    if (!std::isfinite(xzSpan) || !(xzSpan > 0.0)) throw std::runtime_error("mesh has degenerate XZ extent for still boundary");
    const double weldTol = maxVal(1e-5 * xzSpan, 32.0 * maxVal(maxVal(std::abs(minX), std::abs(maxX)), maxVal(std::abs(minZ), std::abs(maxZ))) * asD(std::numeric_limits<float>::epsilon()));
    const double weldTolSq = weldTol * weldTol;

    const BoundaryZonePolygon outline(polygon);
    float pMinX = polygon[0].x, pMaxX = polygon[0].x, pMinZ = polygon[0].y, pMaxZ = polygon[0].y;
    for (const auto& pt : polygon) { pMinX = minVal(pMinX, pt.x); pMaxX = maxVal(pMaxX, pt.x); pMinZ = minVal(pMinZ, pt.y); pMaxZ = maxVal(pMaxZ, pt.y); }
    const double pMinXD = asD(pMinX), pMaxXD = asD(pMaxX), pMinZD = asD(pMinZ), pMaxZD = asD(pMaxZ);
    const double polyArea = std::abs(outline.signedArea());
    const double polyDiag = std::hypot(pMaxXD - pMinXD, pMaxZD - pMinZD);
    const double ySpan = maxVal(0.0, maxY - minY);
    const double maxAbsY = maxVal(std::abs(minY), std::abs(maxY));
    const double yFloatTol = 32.0 * maxVal(1.0, maxAbsY) * asD(std::numeric_limits<float>::epsilon());
    const double waterWeldYTol = maxVal(yFloatTol, maxVal(1e-4 * xzSpan, 1e-3 * ySpan));

    std::vector<bool> waterInterior(triN, false), recoverWater(triN, false);
    std::vector<WaterFaceInfo> interiorWater, candWater;
    std::vector<std::pair<double, double>> clipCur, clipNext;
    for (std::size_t f = 0u; f < triN; ++f) {
        if (faceKind[f] != 2u) continue;
        const auto& tv = mesh.triangles[f].vertices;
        const Point& v0 = mesh.vertices[tv[0]].position;
        const Point& v1 = mesh.vertices[tv[1]].position;
        const Point& v2 = mesh.vertices[tv[2]].position;
        const BoundaryPoint2D c{static_cast<float>((asD(v0.x) + asD(v1.x) + asD(v2.x)) / 3.0),
                                static_cast<float>((asD(v0.z) + asD(v1.z) + asD(v2.z)) / 3.0)};
        const bool centroidInsideOrOn =
            c.x >= pMinX && c.x <= pMaxX && c.y >= pMinZ && c.y <= pMaxZ &&
            outline.measureDistance(c).region != BoundaryRegion::Exterior;
        if (centroidInsideOrOn) waterInterior[f] = true;
        if (!(faceAbsNy[f] >= kWaterHorizMinNy)) continue;

        const double x0 = asD(v0.x), y0 = asD(v0.y), z0 = asD(v0.z);
        const double x1 = asD(v1.x), y1 = asD(v1.y), z1 = asD(v1.z);
        const double x2 = asD(v2.x), y2 = asD(v2.y), z2 = asD(v2.z);
        const double e01 = std::hypot(x1 - x0, z1 - z0);
        const double e12 = std::hypot(x2 - x1, z2 - z1);
        const double e20 = std::hypot(x0 - x2, z0 - z2);
        const double maxEdge = maxVal(e01, maxVal(e12, e20));
        if (!std::isfinite(maxEdge) || !(maxEdge > 0.0)) continue;
        const double wMinY = minVal(y0, minVal(y1, y2));
        const double wMaxY = maxVal(y0, maxVal(y1, y2));
        const double wMeanY = (y0 + y1 + y2) / 3.0;
        const double wYSpread = wMaxY - wMinY;

        if (centroidInsideOrOn) {
            const double area = 0.5 * std::abs(boundary_fog::orient2d(x0, z0, x1, z1, x2, z2));
            if (std::isfinite(area) && area > 0.0 && area >= kMinWaterTriFatness * maxEdge * maxEdge) {
                interiorWater.push_back(WaterFaceInfo{f, area, maxEdge, wMinY, wMaxY, wMeanY, wYSpread, area, 1.0});
            }
        } else {
            double triArea = 0.0;
            const double clippedArea = measureTrianglePolygonInteriorArea(
                v0, v1, v2, polygon, pMinXD, pMaxXD, pMinZD, pMaxZD, xzSpan, triArea, clipCur, clipNext);
            if (!(clippedArea > 0.0) || !(triArea > 0.0) || triArea < kMinWaterTriFatness * maxEdge * maxEdge) continue;
            const double insideFrac = minVal(1.0, maxVal(0.0, clippedArea / triArea));
            if (insideFrac < kAdjWaterMinInsideFrac) continue;
            candWater.push_back(WaterFaceInfo{f, triArea, maxEdge, wMinY, wMaxY, wMeanY, wYSpread, clippedArea, insideFrac});
        }
    }

    const char* overlapMode = interiorWater.empty() ? "majority_fallback" : "adjacent_surface";
    if (!candWater.empty()) {
        if (!interiorWater.empty()) {
            // Limit recovered overlapping water to faces sharing a 3D-welded edge with adjacent
            // horizontal interior water on the same elevation plane, rejecting elevated, steep,
            // sliver, and giant occluding sheets.
            constexpr std::size_t kNoVert = static_cast<std::size_t>(-1);
            std::vector<bool> usedWaterV(vertN, false);
            for (const auto& wf : interiorWater)
                for (unsigned v : mesh.triangles[wf.face].vertices) usedWaterV[v] = true;
            for (const auto& wf : candWater)
                for (unsigned v : mesh.triangles[wf.face].vertices) usedWaterV[v] = true;
            std::vector<std::size_t> wVerts;
            for (std::size_t v = 0u; v < vertN; ++v) if (usedWaterV[v]) wVerts.push_back(v);
            std::sort(wVerts.begin(), wVerts.end(), [&](std::size_t a, std::size_t b) noexcept {
                const Point& pa = mesh.vertices[a].position;
                const Point& pb = mesh.vertices[b].position;
                if (pa.x != pb.x) return pa.x < pb.x;
                if (pa.z != pb.z) return pa.z < pb.z;
                if (pa.y != pb.y) return pa.y < pb.y;
                return a < b;
            });
            std::vector<Point> wAnchors;
            std::vector<std::size_t> vertToWaterW(vertN, kNoVert);
            for (std::size_t v : wVerts) {
                const Point& pt = mesh.vertices[v].position;
                std::size_t best = kNoVert;
                double bestD2 = std::numeric_limits<double>::infinity();
                for (std::size_t c = wAnchors.size(); c-- > 0u && asD(pt.x) - asD(wAnchors[c].x) <= weldTol;) {
                    if (std::abs(asD(pt.y) - asD(wAnchors[c].y)) > waterWeldYTol) continue;
                    const double dx = asD(pt.x) - asD(wAnchors[c].x);
                    const double dz = asD(pt.z) - asD(wAnchors[c].z);
                    const double d2 = dx * dx + dz * dz;
                    if (d2 <= weldTolSq && (d2 < bestD2 || (d2 == bestD2 && c < best))) {
                        bestD2 = d2;
                        best = c;
                    }
                }
                if (best == kNoVert) {
                    best = wAnchors.size();
                    wAnchors.push_back(pt);
                }
                vertToWaterW[v] = best;
            }

            using WaterEdgeRef = std::pair<std::pair<std::size_t, std::size_t>, std::size_t>;
            std::vector<WaterEdgeRef> interiorWaterEdges;
            interiorWaterEdges.reserve(interiorWater.size() * 3u);
            for (std::size_t i = 0u; i < interiorWater.size(); ++i) {
                const auto& tv = mesh.triangles[interiorWater[i].face].vertices;
                const std::array<std::size_t, 3> w{vertToWaterW[tv[0]], vertToWaterW[tv[1]], vertToWaterW[tv[2]]};
                if (w[0] == kNoVert || w[1] == kNoVert || w[2] == kNoVert ||
                    w[0] == w[1] || w[1] == w[2] || w[2] == w[0]) continue;
                for (std::size_t k = 0u; k < 3u; ++k) {
                    interiorWaterEdges.emplace_back(canonicalEdge(w[k], w[(k + 1u) % 3u]), i);
                }
            }
            std::sort(interiorWaterEdges.begin(), interiorWaterEdges.end());

            double refWaterArea = 0.0, refWaterEdge = 0.0;
            const bool hasRefWaterScale = (interiorWater.size() >= 8u);
            if (hasRefWaterScale) {
                std::vector<double> areas, edges;
                areas.reserve(interiorWater.size());
                edges.reserve(interiorWater.size());
                for (const auto& wf : interiorWater) {
                    areas.push_back(wf.area);
                    edges.push_back(wf.maxEdge);
                }
                const std::size_t mid = areas.size() / 2u;
                std::nth_element(areas.begin(), areas.begin() + static_cast<std::ptrdiff_t>(mid), areas.end());
                std::nth_element(edges.begin(), edges.begin() + static_cast<std::ptrdiff_t>(mid), edges.end());
                refWaterArea = areas[mid];
                refWaterEdge = edges[mid];
            }

            for (const auto& cand : candWater) {
                const double outsideArea = maxVal(0.0, cand.area - cand.clippedArea);
                if (outsideArea > 0.05 * polyArea) continue;
                if (hasRefWaterScale &&
                    (cand.area > 4.0 * refWaterArea ||
                     cand.maxEdge > 2.5 * refWaterEdge ||
                     outsideArea > 1.5 * refWaterArea)) {
                    continue;
                }
                const auto& tv = mesh.triangles[cand.face].vertices;
                const std::array<std::size_t, 3> cw{vertToWaterW[tv[0]], vertToWaterW[tv[1]], vertToWaterW[tv[2]]};
                if (cw[0] == kNoVert || cw[1] == kNoVert || cw[2] == kNoVert ||
                    cw[0] == cw[1] || cw[1] == cw[2] || cw[2] == cw[0]) continue;

                const Point& v0 = mesh.vertices[tv[0]].position;
                const Point& v1 = mesh.vertices[tv[1]].position;
                const Point& v2 = mesh.vertices[tv[2]].position;
                const double maxExtDist = maxTriangleExteriorDistance(v0, v1, v2, outline);
                if (maxExtDist > 0.12 * polyDiag || (hasRefWaterScale && maxExtDist > 1.25 * refWaterEdge)) continue;

                bool matchedSameSurface = false;
                for (std::size_t k = 0u; k < 3u && !matchedSameSurface; ++k) {
                    const auto edgeKey = canonicalEdge(cw[k], cw[(k + 1u) % 3u]);
                    auto it = std::lower_bound(
                        interiorWaterEdges.begin(), interiorWaterEdges.end(), edgeKey,
                        [](const WaterEdgeRef& ref, const std::pair<std::size_t, std::size_t>& key) noexcept {
                            return ref.first < key;
                        });
                    for (; it != interiorWaterEdges.end() && it->first == edgeKey; ++it) {
                        const WaterFaceInfo& adj = interiorWater[it->second];
                        const double localYTol = maxVal(yFloatTol, minVal(0.005 * ySpan, 0.05 * adj.maxEdge));
                        const double sameSurfaceYTol = maxVal(localYTol, minVal(1.5 * adj.ySpread, 0.01 * ySpan));
                        const bool sameElevation =
                            cand.minY >= adj.minY - sameSurfaceYTol &&
                            cand.maxY <= adj.maxY + sameSurfaceYTol &&
                            std::abs(cand.meanY - adj.meanY) <= sameSurfaceYTol &&
                            cand.ySpread <= maxVal(sameSurfaceYTol, 2.0 * adj.ySpread + yFloatTol);
                        const bool localScaleOk =
                            cand.area <= 2.5 * adj.area &&
                            cand.maxEdge <= 2.0 * adj.maxEdge &&
                            outsideArea <= 1.0 * adj.area &&
                            maxExtDist <= 0.75 * adj.maxEdge;
                        if (sameElevation && localScaleOk) {
                            matchedSameSurface = true;
                            break;
                        }
                    }
                }
                if (matchedSameSurface) recoverWater[cand.face] = true;
            }
        } else {
            // No adjacent interior water surface evidence: use an explicit conservative majority
            // interior clipped-area threshold while rejecting elevated, sliver, and giant sheets.
            const double terrainElevCap = terrainMaxY + maxVal(yFloatTol, 0.005 * ySpan);
            for (const auto& cand : candWater) {
                if (cand.insideFrac < kFallbackWaterMinInsideFrac) continue;
                if (hasDryTerrain && cand.maxY > terrainElevCap) continue;
                const double outsideArea = maxVal(0.0, cand.area - cand.clippedArea);
                if (outsideArea > 0.05 * polyArea) continue;
                const auto& tv = mesh.triangles[cand.face].vertices;
                const double maxExtDist = maxTriangleExteriorDistance(
                    mesh.vertices[tv[0]].position,
                    mesh.vertices[tv[1]].position,
                    mesh.vertices[tv[2]].position,
                    outline);
                if (maxExtDist > 0.12 * polyDiag) continue;
                recoverWater[cand.face] = true;
            }
        }
    }

    StillVisibleFaceSummary summary{};
    summary.exclWall = exclWallN;
    summary.exclTrans = exclTransN;
    summary.overlapMode = overlapMode;
    summary.visibleFaces.reserve(triN);
    summary.framingVisibleFaces.reserve(triN);
    for (std::size_t f = 0u; f < triN; ++f) {
        if (faceKind[f] == 1u || faceKind[f] == 3u) continue;
        if (faceKind[f] == 2u) {
            if (waterInterior[f]) {
                summary.visibleFaces.push_back(static_cast<std::uint32_t>(f));
                summary.framingVisibleFaces.push_back(static_cast<std::uint32_t>(f));
                ++keptWater;
            } else if (recoverWater[f] || keepAllWaterFaces) {
                summary.visibleFaces.push_back(static_cast<std::uint32_t>(f));
                ++keptWater;
                ++overlapWater;
            } else {
                ++exclWater;
            }
        } else {
            summary.visibleFaces.push_back(static_cast<std::uint32_t>(f));
            summary.framingVisibleFaces.push_back(static_cast<std::uint32_t>(f));
        }
    }
    if (summary.visibleFaces.empty()) throw std::runtime_error("still boundary fallback left no visible faces");
    if (summary.framingVisibleFaces.empty()) summary.framingVisibleFaces = summary.visibleFaces;
    summary.keptWater = keptWater;
    summary.overlapWater = overlapWater;
    summary.exclWater = exclWater;
    return summary;
}

inline StillBoundaryEstimate estimateStillBoundaryFallbackWithFraming(const ZoneMap& mesh) {
    using namespace mesh_boundary;
    const std::size_t triN = mesh.triangles.size(), vertN = mesh.vertices.size();
    if (triN == 0u || triN > static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)()))
        throw std::runtime_error("invalid triangle count for still boundary");
    const ZoneMaterialMetadata matMeta = classifyZoneMaterials(mesh);
    double minX = std::numeric_limits<double>::infinity(), maxX = -minX, minY = minX, maxY = -minX, minZ = minX, maxZ = -minX;
    std::vector<bool> usedV(vertN, false);
    std::vector<std::size_t> terrainFaces, gVerts, vertToW(vertN, static_cast<std::size_t>(-1));
    terrainFaces.reserve(triN);
    std::size_t domTris = 0u;
    for (std::size_t f = 0u; f < triN; ++f) {
        const auto& tri = mesh.triangles[f];
        for (unsigned v : tri.vertices) {
            if (v >= vertN) throw std::runtime_error("mesh triangle vertex index out of range");
            const Point& p = mesh.vertices[v].position;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                throw std::runtime_error("mesh contains non-finite vertex position");
            minX = minVal(minX, asD(p.x)); maxX = maxVal(maxX, asD(p.x));
            minY = minVal(minY, asD(p.y)); maxY = maxVal(maxY, asD(p.y));
            minZ = minVal(minZ, asD(p.z)); maxZ = maxVal(maxZ, asD(p.z));
        }
        const FaceMaterialInfo fm = classifyFaceMaterial(tri, matMeta);
        const Point &a = mesh.vertices[tri.vertices[0]].position, &b = mesh.vertices[tri.vertices[1]].position, &c = mesh.vertices[tri.vertices[2]].position;
        const double ux = asD(b.x) - asD(a.x), uy = asD(b.y) - asD(a.y), uz = asD(b.z) - asD(a.z);
        const double vx = asD(c.x) - asD(a.x), vy = asD(c.y) - asD(a.y), vz = asD(c.z) - asD(a.z);
        const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx, nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
        const double absNy = (std::isfinite(nLen) && nLen > 0.0) ? (std::abs(ny) / nLen) : 0.0;
        const bool exclNonRend = fm.isNonRenderedCode || fm.allTransparentTex || (fm.anyTransparentTex && !(absNy >= kHorizMinNy));
        if (!exclNonRend && !fm.isWaterSurface && !fm.anyTransparentTex && !fm.anyLiquidTex && absNy > kVertMaxNy) {
            terrainFaces.push_back(f);
            for (unsigned v : tri.vertices) usedV[v] = true;
        }
    }
    const double xzSpan = std::hypot(maxX - minX, maxZ - minZ);
    if (!std::isfinite(xzSpan) || !(xzSpan > 0.0)) throw std::runtime_error("mesh has degenerate XZ extent for still boundary");

    // X-sweep weld, dominant terrain outer edges, and conservative convex hull backup.
    for (std::size_t v = 0u; v < vertN; ++v) if (usedV[v]) gVerts.push_back(v);
    std::sort(gVerts.begin(), gVerts.end(), [&](std::size_t a, std::size_t b) noexcept {
        const auto pa = toXZ(mesh.vertices[a].position), pb = toXZ(mesh.vertices[b].position);
        return Point2DLess{}(pa, pb) || (pa.x == pb.x && pa.y == pb.y && a < b);
    });
    const double weldTol = maxVal(1e-5 * xzSpan, 32.0 * maxVal(maxVal(std::abs(minX), std::abs(maxX)), maxVal(std::abs(minZ), std::abs(maxZ))) * asD(std::numeric_limits<float>::epsilon()));
    const double weldTolSq = weldTol * weldTol;
    std::vector<BoundaryPoint2D> anchors, polygon;
    for (std::size_t v : gVerts) {
        const BoundaryPoint2D pt = toXZ(mesh.vertices[v].position);
        std::size_t best = static_cast<std::size_t>(-1); double bestD2 = std::numeric_limits<double>::infinity();
        for (std::size_t c = anchors.size(); c-- > 0u && asD(pt.x) - asD(anchors[c].x) <= weldTol;) {
            const double dx = asD(pt.x) - asD(anchors[c].x), dy = asD(pt.y) - asD(anchors[c].y), d2 = dx * dx + dy * dy;
            if (d2 <= weldTolSq && (d2 < bestD2 || (d2 == bestD2 && c < best))) { bestD2 = d2; best = c; }
        }
        if (best == static_cast<std::size_t>(-1)) { best = anchors.size(); anchors.push_back(pt); }
        vertToW[v] = best;
    }
    const char* method = "convex_hull";
    std::vector<std::array<std::size_t, 3>> pTris;
    for (std::size_t f : terrainFaces) {
        const auto& tv = mesh.triangles[f].vertices;
        std::array<std::size_t, 3> w{vertToW[tv[0]], vertToW[tv[1]], vertToW[tv[2]]};
        if (w[0] != w[1] && w[1] != w[2] && w[2] != w[0]) { std::sort(w.begin(), w.end()); pTris.push_back(w); }
    }
    std::sort(pTris.begin(), pTris.end());
    pTris.erase(std::unique(pTris.begin(), pTris.end()), pTris.end());
    if (!pTris.empty()) {
        std::vector<std::pair<std::pair<std::size_t, std::size_t>, std::size_t>> eTris; eTris.reserve(pTris.size() * 3u);
        for (std::size_t t = 0u; t < pTris.size(); ++t)
            for (std::size_t k = 0u; k < 3u; ++k) eTris.emplace_back(canonicalEdge(pTris[t][k], pTris[t][(k + 1u) % 3u]), t);
        std::sort(eTris.begin(), eTris.end());
        std::vector<std::size_t> par(pTris.size()), cTris(pTris.size(), 0u); std::iota(par.begin(), par.end(), 0u);
        auto findR = [&](std::size_t x) { while (par[x] != x) x = par[x] = par[par[x]]; return x; };
        for (std::size_t i = 1u; i < eTris.size(); ++i)
            if (eTris[i].first == eTris[i - 1u].first) par[findR(eTris[i].second)] = findR(eTris[i - 1u].second);
        std::vector<double> cArea(pTris.size(), 0.0); std::size_t domR = findR(0u);
        for (std::size_t t = 0u; t < pTris.size(); ++t) {
            const std::size_t r = findR(t);
            const auto &a = anchors[pTris[t][0]], &b = anchors[pTris[t][1]], &c = anchors[pTris[t][2]];
            cArea[r] += 0.5 * std::abs(boundary_fog::orient2d(asD(a.x), asD(a.y), asD(b.x), asD(b.y), asD(c.x), asD(c.y)));
            if (++cTris[r]; cArea[r] > cArea[domR] || (cArea[r] == cArea[domR] && cTris[r] > cTris[domR])) domR = r;
        }
        domTris = cTris[domR];
        std::vector<std::pair<std::size_t, std::size_t>> outerEdges;
        for (std::size_t i = 0u, j = 0u; i < eTris.size(); i = j) {
            for (j = i + 1u; j < eTris.size() && eTris[j].first == eTris[i].first; ++j) {}
            if (j - i == 1u && findR(eTris[i].second) == domR) outerEdges.push_back(eTris[i].first);
        }
        if (polygon = traceOuterPolygon(anchors, outerEdges, cArea[domR]); !polygon.empty()) method = "outer_edges";
        else { std::vector<BoundaryPoint2D> domPts; for (std::size_t t = 0u; t < pTris.size(); ++t) if (findR(t) == domR) for (std::size_t w : pTris[t]) domPts.push_back(anchors[w]); polygon = convexHullCCW(std::move(domPts)); }
    }
    if (polygon.empty() && anchors.size() >= 3u) polygon = convexHullCCW(anchors);
    if (polygon.empty()) { std::vector<BoundaryPoint2D> allPts; for (const auto& tri : mesh.triangles) for (unsigned v : tri.vertices) allPts.push_back(toXZ(mesh.vertices[v].position)); polygon = convexHullCCW(std::move(allPts)); }
    if (polygon.size() < 3u) throw std::runtime_error("still boundary fallback failed to produce valid outline polygon");

    StillVisibleFaceSummary filtered = filterStillVisibleFaces(mesh, polygon, nullptr);
    StillBoundaryEstimate estimate{};
    estimate.boundary.visibleFaces = std::move(filtered.visibleFaces);
    estimate.framingVisibleFaces = std::move(filtered.framingVisibleFaces);
    std::cerr << "still_boundary_fallback method=" << method << " poly_verts=" << polygon.size() << " terrain_tris=" << terrainFaces.size()
              << " dom_tris=" << domTris << " visible=" << estimate.boundary.visibleFaces.size() << " excl_trans=" << filtered.exclTrans
              << " kept_water=" << filtered.keptWater << " overlap_water=" << filtered.overlapWater << " excl_water=" << filtered.exclWater
              << " overlap_mode=" << filtered.overlapMode << "\n";
    estimate.boundary.polygon = std::move(polygon);
    return estimate;
}

inline StillBoundaryEstimate estimateStillBoundaryWithFraming(const ZoneMap& mesh) {
    auto outcome = mesh_boundary::tryExtractMeshBoundaryDetailed(mesh);
    if (outcome.status == mesh_boundary::MeshBoundaryExtractStatus::Extracted) {
        std::vector<bool> confirmedWallMask(mesh.triangles.size(), true);
        for (std::uint32_t faceIdx : outcome.detailed.boundary.visibleFaces) {
            if (faceIdx < confirmedWallMask.size()) {
                confirmedWallMask[faceIdx] = false;
            }
        }
        for (const auto& wf : outcome.detailed.wallFaces) {
            if (wf.faceIndex < confirmedWallMask.size()) {
                confirmedWallMask[wf.faceIndex] = true;
            }
        }
        StillVisibleFaceSummary filtered =
            filterStillVisibleFaces(mesh, outcome.detailed.boundary.polygon, &confirmedWallMask);
        StillBoundaryEstimate estimate{};
        estimate.boundary.polygon = std::move(outcome.detailed.boundary.polygon);
        estimate.boundary.visibleFaces = std::move(filtered.visibleFaces);
        estimate.framingVisibleFaces = std::move(filtered.framingVisibleFaces);
        return estimate;
    }
    if (outcome.status != mesh_boundary::MeshBoundaryExtractStatus::MissingClosedLoop) {
        throw std::runtime_error(outcome.errorMessage);
    }
    return estimateStillBoundaryFallbackWithFraming(mesh);
}

} // namespace pp::detail::still_boundary

namespace pp {

inline MeshBoundary estimateStillBoundary(const ZoneMap& mesh) {
    return detail::still_boundary::estimateStillBoundaryWithFraming(mesh).boundary;
}

} // namespace pp
