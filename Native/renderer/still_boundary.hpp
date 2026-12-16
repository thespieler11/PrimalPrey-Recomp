#pragma once
#include "renderer/mesh_boundary.hpp"
#include <array>
#include <iostream>
#include <numeric>
#include <string_view>

namespace pp::detail::still_boundary {

constexpr std::size_t kMaxOutlineVerts = 4096u;
constexpr double kPi = 3.14159265358979323846, kTwoPi = 6.28318530717958647692, kHorizMinNy = 0.70, kVertMaxNy = 0.01;
inline double asD(float v) noexcept { return static_cast<double>(v); }

inline bool containsCI(std::string_view hay, std::string_view ndl) noexcept {
    if (ndl.empty() || hay.size() < ndl.size()) return false;
    for (std::size_t i = 0u; i + ndl.size() <= hay.size(); ++i) {
        std::size_t j = 0u;
        for (; j < ndl.size(); ++j)
            if (((hay[i + j] >= 'A' && hay[i + j] <= 'Z') ? static_cast<char>(hay[i + j] - 'A' + 'a') : hay[i + j]) != ndl[j]) break;
        if (j == ndl.size()) return true;
    }
    return false;
}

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

} // namespace pp::detail::still_boundary

namespace pp {

inline MeshBoundary estimateStillBoundary(const ZoneMap& mesh) {
    try { return extractMeshBoundary(mesh); } catch (const std::exception&) {}
    using namespace detail::mesh_boundary;
    using namespace detail::still_boundary;
    const std::size_t triN = mesh.triangles.size(), texN = mesh.textures.size(), vertN = mesh.vertices.size();
    if (triN == 0u || triN > static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)()))
        throw std::runtime_error("invalid triangle count for still boundary");
    std::vector<std::uint8_t> texKind(texN, 0u), faceKind(triN, 0u); // tex:1=trans,2=water,4=liq; face:1=excl,2=water
    for (std::size_t t = 0u; t < texN; ++t) {
        if (containsCI(mesh.textures[t], "transparent")) texKind[t] |= 1u;
        if (containsCI(mesh.textures[t], "water")) texKind[t] |= 6u;
        if (containsCI(mesh.textures[t], "lava") || containsCI(mesh.textures[t], "liquid")) texKind[t] |= 4u;
    }
    double minX = std::numeric_limits<double>::infinity(), maxX = -minX, minZ = minX, maxZ = -minX;
    std::vector<bool> usedV(vertN, false);
    std::vector<std::size_t> terrainFaces, gVerts, vertToW(vertN, static_cast<std::size_t>(-1));
    terrainFaces.reserve(triN);
    std::size_t exclTransN = 0u, domTris = 0u, keptWater = 0u, exclWater = 0u;
    for (std::size_t f = 0u; f < triN; ++f) {
        const auto& tri = mesh.triangles[f];
        for (unsigned v : tri.vertices) {
            if (v >= vertN) throw std::runtime_error("mesh triangle vertex index out of range");
            const Point& p = mesh.vertices[v].position;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                throw std::runtime_error("mesh contains non-finite vertex position");
            minX = minVal(minX, asD(p.x)); maxX = maxVal(maxX, asD(p.x));
            minZ = minVal(minZ, asD(p.z)); maxZ = maxVal(maxZ, asD(p.z));
        }
        bool anyT = false, allT = !tri.layers.empty(), anyW = false, anyL = false, solid = tri.layers.empty();
        for (unsigned tid : tri.layers) {
            const std::uint8_t k = (tid < texN) ? texKind[tid] : 0u;
            anyT = anyT || ((k & 1u) != 0u); allT = allT && ((k & 1u) != 0u); anyW = anyW || ((k & 2u) != 0u); anyL = anyL || ((k & 4u) != 0u);
            if ((k & 5u) == 0u) solid = true;
        }
        const Point &a = mesh.vertices[tri.vertices[0]].position, &b = mesh.vertices[tri.vertices[1]].position, &c = mesh.vertices[tri.vertices[2]].position;
        const double ux = asD(b.x) - asD(a.x), uy = asD(b.y) - asD(a.y), uz = asD(b.z) - asD(a.z);
        const double vx = asD(c.x) - asD(a.x), vy = asD(c.y) - asD(a.y), vz = asD(c.z) - asD(a.z);
        const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx, nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
        const double absNy = (std::isfinite(nLen) && nLen > 0.0) ? (std::abs(ny) / nLen) : 0.0;
        if (allT || (anyT && !(absNy >= kHorizMinNy))) { faceKind[f] = 1u; ++exclTransN; }
        else if (anyW && !solid) faceKind[f] = 2u;
        else if (!anyT && !anyL && absNy > kVertMaxNy) { terrainFaces.push_back(f); for (unsigned v : tri.vertices) usedV[v] = true; }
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
            cArea[r] += 0.5 * std::abs(detail::boundary_fog::orient2d(asD(a.x), asD(a.y), asD(b.x), asD(b.y), asD(c.x), asD(c.y)));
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

    const BoundaryZonePolygon outline(polygon);
    float pMinX = polygon[0].x, pMaxX = polygon[0].x, pMinZ = polygon[0].y, pMaxZ = polygon[0].y;
    for (const auto& pt : polygon) { pMinX = minVal(pMinX, pt.x); pMaxX = maxVal(pMaxX, pt.x); pMinZ = minVal(pMinZ, pt.y); pMaxZ = maxVal(pMaxZ, pt.y); }
    MeshBoundary result{}; result.visibleFaces.reserve(triN);
    for (std::size_t f = 0u; f < triN; ++f) {
        if (faceKind[f] == 1u) continue;
        if (faceKind[f] == 2u) {
            const auto& tv = mesh.triangles[f].vertices;
            const BoundaryPoint2D c{static_cast<float>((asD(mesh.vertices[tv[0]].position.x) + asD(mesh.vertices[tv[1]].position.x) + asD(mesh.vertices[tv[2]].position.x)) / 3.0),
                                    static_cast<float>((asD(mesh.vertices[tv[0]].position.z) + asD(mesh.vertices[tv[1]].position.z) + asD(mesh.vertices[tv[2]].position.z)) / 3.0)};
            if (c.x >= pMinX && c.x <= pMaxX && c.y >= pMinZ && c.y <= pMaxZ && outline.measureDistance(c).region != BoundaryRegion::Exterior)
                { result.visibleFaces.push_back(static_cast<std::uint32_t>(f)); ++keptWater; }
            else ++exclWater;
        } else result.visibleFaces.push_back(static_cast<std::uint32_t>(f));
    }
    if (result.visibleFaces.empty()) throw std::runtime_error("still boundary fallback left no visible faces");
    std::cerr << "still_boundary_fallback method=" << method << " poly_verts=" << polygon.size() << " terrain_tris=" << terrainFaces.size()
              << " dom_tris=" << domTris << " visible=" << result.visibleFaces.size() << " excl_trans=" << exclTransN
              << " kept_water=" << keptWater << " excl_water=" << exclWater << "\n";
    result.polygon = std::move(polygon); return result;
}
} // namespace pp
