#pragma once

#include "core/boundary_fog.hpp"
#include "core/zone.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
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

struct CandidateWallFace {
    std::uint32_t faceIndex = 0u;
    BoundaryPoint2D rawA{};
    BoundaryPoint2D rawB{};
    std::size_t rawEdgeId = 0u;
    bool validEdge = false;
};

struct WeldCluster {
    BoundaryPoint2D anchor{};
    double sumX = 0.0;
    double sumY = 0.0;
    std::size_t count = 0u;
};

inline std::pair<std::size_t, std::size_t> canonicalEdge(std::size_t u, std::size_t v) noexcept {
    return (u < v) ? std::make_pair(u, v) : std::make_pair(v, u);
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
            const int orient = detail::boundary_fog::orient2dSign(
                static_cast<double>(prev.x), static_cast<double>(prev.y),
                static_cast<double>(curr.x), static_cast<double>(curr.y),
                static_cast<double>(succ.x), static_cast<double>(succ.y));
            if (orient == 0 &&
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
        if (changed) {
            polygon = std::move(next);
        }
    }
}

} // namespace mesh_boundary
} // namespace detail

inline MeshBoundary extractMeshBoundary(const ZoneMap& mesh) {
    using namespace detail::mesh_boundary;

    if (mesh.triangles.empty()) {
        throw std::runtime_error("mesh has no triangles for boundary extraction");
    }
    if (mesh.triangles.size() > static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)())) {
        throw std::runtime_error("mesh triangle count exceeds uint32_t range");
    }

    // 1. Validate referenced triangle vertices and measure spatial bounds.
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
            const double px = static_cast<double>(p.x);
            const double py = static_cast<double>(p.y);
            const double pz = static_cast<double>(p.z);
            minX = minVal(minX, px);
            maxX = maxVal(maxX, px);
            minY = minVal(minY, py);
            maxY = maxVal(maxY, py);
            minZ = minVal(minZ, pz);
            maxZ = maxVal(maxZ, pz);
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
    const double weldTol = maxVal(1e-5 * xzSpan, 32.0 * maxAbsXZ * kFloatEps);
    const double baseHeightTol = maxVal(16.0 * maxAbsY * kFloatEps, maxVal(1e-6 * ySpan, 1e-7));
    constexpr double kMaxVerticalNormalY = 0.01; // ~0.57 deg from upright vertical

    // 2. Collect upright vertical triangles collapsing to horizontal XZ segments.
    std::vector<CandidateWallFace> candidates;
    std::vector<BoundaryPoint2D> uniqueRawPoints;

    for (std::size_t f = 0u; f < mesh.triangles.size(); ++f) {
        const auto& tri = mesh.triangles[f];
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
        const double nLenSq = nx * nx + ny * ny + nz * nz;
        if (!std::isfinite(nLenSq) || !(nLenSq > 0.0)) {
            continue;
        }
        const double nLen = std::sqrt(nLenSq);
        if (!std::isfinite(nLen) || !(nLen > 0.0)) {
            continue;
        }
        if (std::abs(ny) > kMaxVerticalNormalY * nLen) {
            continue;
        }

        const double d01 = std::hypot(static_cast<double>(p1.x) - static_cast<double>(p0.x),
                                      static_cast<double>(p1.z) - static_cast<double>(p0.z));
        const double d12 = std::hypot(static_cast<double>(p2.x) - static_cast<double>(p1.x),
                                      static_cast<double>(p2.z) - static_cast<double>(p1.z));
        const double d20 = std::hypot(static_cast<double>(p0.x) - static_cast<double>(p2.x),
                                      static_cast<double>(p0.z) - static_cast<double>(p2.z));

        double xzLen = d01;
        BoundaryPoint2D segA = toXZ(p0);
        BoundaryPoint2D segB = toXZ(p1);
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
        if (!std::isfinite(xzLen) || !(xzLen > weldTol)) {
            continue;
        }

        const double triMinY = minVal(static_cast<double>(p0.y),
                                      minVal(static_cast<double>(p1.y), static_cast<double>(p2.y)));
        const double triMaxY = maxVal(static_cast<double>(p0.y),
                                      maxVal(static_cast<double>(p1.y), static_cast<double>(p2.y)));
        const double triHeight = triMaxY - triMinY;
        if (!(triHeight > maxVal(baseHeightTol, 1e-6 * xzLen))) {
            continue;
        }

        // Verify the third vertex collapses onto the longest XZ edge.
        const double xzAltitude = std::abs(ny) / xzLen;
        if (xzAltitude > maxVal(weldTol, 1e-3 * xzLen)) {
            continue;
        }

        candidates.push_back(CandidateWallFace{
            static_cast<std::uint32_t>(f),
            segA,
            segB,
            0u,
            false,
        });
        uniqueRawPoints.push_back(segA);
        uniqueRawPoints.push_back(segB);
    }

    if (candidates.empty()) {
        throw std::runtime_error("missing closed vertical perimeter wall loop");
    }

    // 3. Deterministic spatial welding of XZ endpoints.
    std::sort(uniqueRawPoints.begin(), uniqueRawPoints.end(), Point2DLess{});
    uniqueRawPoints.erase(
        std::unique(uniqueRawPoints.begin(), uniqueRawPoints.end(),
                    [](const BoundaryPoint2D& a, const BoundaryPoint2D& b) noexcept {
                        return a.x == b.x && a.y == b.y;
                    }),
        uniqueRawPoints.end());

    const double cellSize = maxVal(weldTol, 1e-12);
    const double weldTolSq = weldTol * weldTol;
    std::map<std::pair<std::int64_t, std::int64_t>, std::vector<std::size_t>> grid;
    std::vector<WeldCluster> clusters;
    clusters.reserve(uniqueRawPoints.size());
    std::vector<std::size_t> rawToCluster(uniqueRawPoints.size(), 0u);

    for (std::size_t i = 0u; i < uniqueRawPoints.size(); ++i) {
        const BoundaryPoint2D pt = uniqueRawPoints[i];
        const double gx = std::floor(static_cast<double>(pt.x) / cellSize);
        const double gy = std::floor(static_cast<double>(pt.y) / cellSize);
        if (!std::isfinite(gx) || !std::isfinite(gy)) {
            throw std::runtime_error("non-finite spatial grid index during boundary welding");
        }
        const auto cx = static_cast<std::int64_t>(gx);
        const auto cy = static_cast<std::int64_t>(gy);

        std::size_t bestCluster = static_cast<std::size_t>(-1);
        double bestDistSq = std::numeric_limits<double>::infinity();
        for (std::int64_t dx = -1; dx <= 1; ++dx) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                const auto it = grid.find(std::make_pair(cx + dx, cy + dy));
                if (it == grid.end()) {
                    continue;
                }
                for (std::size_t cid : it->second) {
                    const BoundaryPoint2D& anchor = clusters[cid].anchor;
                    const double ddx = static_cast<double>(pt.x) - static_cast<double>(anchor.x);
                    const double ddy = static_cast<double>(pt.y) - static_cast<double>(anchor.y);
                    const double distSq = ddx * ddx + ddy * ddy;
                    if (distSq <= weldTolSq &&
                        (distSq < bestDistSq || (distSq == bestDistSq && cid < bestCluster))) {
                        bestDistSq = distSq;
                        bestCluster = cid;
                    }
                }
            }
        }

        if (bestCluster == static_cast<std::size_t>(-1)) {
            bestCluster = clusters.size();
            clusters.push_back(WeldCluster{
                pt,
                static_cast<double>(pt.x),
                static_cast<double>(pt.y),
                1u,
            });
            grid[std::make_pair(cx, cy)].push_back(bestCluster);
        } else {
            clusters[bestCluster].sumX += static_cast<double>(pt.x);
            clusters[bestCluster].sumY += static_cast<double>(pt.y);
            ++clusters[bestCluster].count;
        }
        rawToCluster[i] = bestCluster;
    }

    std::vector<BoundaryPoint2D> weldedVertices(clusters.size());
    for (std::size_t i = 0u; i < clusters.size(); ++i) {
        if (clusters[i].count == 1u) {
            weldedVertices[i] = clusters[i].anchor;
        } else {
            const double invCount = 1.0 / static_cast<double>(clusters[i].count);
            weldedVertices[i] = BoundaryPoint2D{
                canonicalZero(static_cast<float>(clusters[i].sumX * invCount)),
                canonicalZero(static_cast<float>(clusters[i].sumY * invCount)),
            };
        }
    }

    auto findWeldedVertex = [&](BoundaryPoint2D pt) -> std::size_t {
        const auto it = std::lower_bound(uniqueRawPoints.begin(), uniqueRawPoints.end(), pt, Point2DLess{});
        const std::size_t rawIdx = static_cast<std::size_t>(it - uniqueRawPoints.begin());
        return rawToCluster[rawIdx];
    };

    // 4. Deduplicate raw undirected XZ segments across stacked/paired wall triangles.
    std::vector<std::pair<std::size_t, std::size_t>> rawEdges;
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> rawEdgeMap;

    for (auto& cand : candidates) {
        const std::size_t u = findWeldedVertex(cand.rawA);
        const std::size_t v = findWeldedVertex(cand.rawB);
        if (u == v) {
            continue;
        }
        const auto key = canonicalEdge(u, v);
        const auto [it, inserted] = rawEdgeMap.emplace(key, rawEdges.size());
        if (inserted) {
            rawEdges.push_back(key);
        }
        cand.rawEdgeId = it->second;
        cand.validEdge = true;
    }

    if (rawEdges.size() < 3u) {
        throw std::runtime_error("missing closed vertical perimeter wall loop");
    }

    // 5. Split collinear T-junction / overlapping segments at interior welded vertices.
    std::vector<std::size_t> xOrder(weldedVertices.size());
    for (std::size_t i = 0u; i < weldedVertices.size(); ++i) {
        xOrder[i] = i;
    }
    std::sort(xOrder.begin(), xOrder.end(), [&](std::size_t a, std::size_t b) noexcept {
        if (weldedVertices[a].x != weldedVertices[b].x) {
            return weldedVertices[a].x < weldedVertices[b].x;
        }
        if (weldedVertices[a].y != weldedVertices[b].y) {
            return weldedVertices[a].y < weldedVertices[b].y;
        }
        return a < b;
    });

    std::vector<std::pair<std::size_t, std::size_t>> elemEdges;
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> elemEdgeMap;
    std::vector<std::vector<std::size_t>> rawEdgeElemIds(rawEdges.size());

    auto addElemEdge = [&](std::size_t a, std::size_t b) -> std::size_t {
        const auto key = canonicalEdge(a, b);
        const auto [it, inserted] = elemEdgeMap.emplace(key, elemEdges.size());
        if (inserted) {
            elemEdges.push_back(key);
        }
        return it->second;
    };

    for (std::size_t r = 0u; r < rawEdges.size(); ++r) {
        const std::size_t u = rawEdges[r].first;
        const std::size_t v = rawEdges[r].second;
        const double ax = static_cast<double>(weldedVertices[u].x);
        const double ay = static_cast<double>(weldedVertices[u].y);
        const double bx = static_cast<double>(weldedVertices[v].x);
        const double by = static_cast<double>(weldedVertices[v].y);
        const double dx = bx - ax;
        const double dy = by - ay;
        const double len = std::hypot(dx, dy);
        const double lenSq = dx * dx + dy * dy;
        if (!std::isfinite(len) || !(len > 0.0) || !(lenSq > 0.0)) {
            continue;
        }

        const double segMinX = minVal(ax, bx) - weldTol;
        const double segMaxX = maxVal(ax, bx) + weldTol;
        const double segMinY = minVal(ay, by) - weldTol;
        const double segMaxY = maxVal(ay, by) + weldTol;
        const double perpTol = minVal(weldTol, 1e-2 * len);

        std::vector<std::pair<double, std::size_t>> interiorSplits;
        auto it = std::lower_bound(
            xOrder.begin(), xOrder.end(), segMinX,
            [&](std::size_t idx, double boundX) noexcept {
                return static_cast<double>(weldedVertices[idx].x) < boundX;
            });
        for (; it != xOrder.end(); ++it) {
            const std::size_t w = *it;
            const double wx = static_cast<double>(weldedVertices[w].x);
            if (wx > segMaxX) {
                break;
            }
            if (w == u || w == v) {
                continue;
            }
            const double wy = static_cast<double>(weldedVertices[w].y);
            if (wy < segMinY || wy > segMaxY) {
                continue;
            }
            const double ux = wx - ax;
            const double uy = wy - ay;
            const double t = (ux * dx + uy * dy) / lenSq;
            if (!(t > 0.0 && t < 1.0)) {
                continue;
            }
            const double distA = std::hypot(ux, uy);
            const double distB = std::hypot(wx - bx, wy - by);
            if (!(distA > weldTol && distB > weldTol)) {
                continue;
            }
            const double perp = std::abs(ux * dy - uy * dx) / len;
            if (perp <= perpTol) {
                interiorSplits.emplace_back(t, w);
            }
        }

        if (interiorSplits.empty()) {
            rawEdgeElemIds[r].push_back(addElemEdge(u, v));
        } else {
            std::sort(interiorSplits.begin(), interiorSplits.end(),
                      [](const auto& a, const auto& b) noexcept {
                          return (a.first < b.first) ||
                                 (a.first == b.first && a.second < b.second);
                      });
            std::size_t prev = u;
            for (const auto& split : interiorSplits) {
                if (split.second != prev) {
                    rawEdgeElemIds[r].push_back(addElemEdge(prev, split.second));
                    prev = split.second;
                }
            }
            if (prev != v) {
                rawEdgeElemIds[r].push_back(addElemEdge(prev, v));
            }
        }
    }

    if (elemEdges.size() < 3u) {
        throw std::runtime_error("missing closed vertical perimeter wall loop");
    }

    // 6. Compute the 2-core of the vertical-edge graph to isolate closed cycles.
    //    A graph has a unique simple cycle iff its 2-core is non-empty, connected, and 2-regular.
    const std::size_t vertexCount = weldedVertices.size();
    const std::size_t edgeCount = elemEdges.size();
    std::vector<std::vector<std::pair<std::size_t, std::size_t>>> adj(vertexCount);
    std::vector<std::size_t> degree(vertexCount, 0u);
    for (std::size_t e = 0u; e < edgeCount; ++e) {
        const std::size_t u = elemEdges[e].first;
        const std::size_t v = elemEdges[e].second;
        adj[u].emplace_back(v, e);
        adj[v].emplace_back(u, e);
        ++degree[u];
        ++degree[v];
    }

    std::vector<bool> edgeAlive(edgeCount, true);
    std::vector<std::size_t> peelQueue;
    peelQueue.reserve(vertexCount);
    for (std::size_t v = 0u; v < vertexCount; ++v) {
        if (degree[v] == 1u) {
            peelQueue.push_back(v);
        }
    }

    while (!peelQueue.empty()) {
        const std::size_t u = peelQueue.back();
        peelQueue.pop_back();
        if (degree[u] != 1u) {
            continue;
        }
        for (const auto& [nbr, edgeId] : adj[u]) {
            if (!edgeAlive[edgeId]) {
                continue;
            }
            edgeAlive[edgeId] = false;
            --degree[u];
            --degree[nbr];
            if (degree[nbr] == 1u) {
                peelQueue.push_back(nbr);
            }
            break;
        }
    }

    std::size_t aliveVertexCount = 0u;
    std::size_t startVertex = static_cast<std::size_t>(-1);
    for (std::size_t v = 0u; v < vertexCount; ++v) {
        if (degree[v] == 0u) {
            continue;
        }
        if (degree[v] != 2u) {
            throw std::runtime_error("ambiguous branching closed vertical wall loop");
        }
        if (startVertex == static_cast<std::size_t>(-1)) {
            startVertex = v;
        }
        ++aliveVertexCount;
    }

    if (aliveVertexCount < 3u || startVertex == static_cast<std::size_t>(-1)) {
        throw std::runtime_error("missing closed vertical perimeter wall loop");
    }

    // 7. Chain the unique 2-regular cycle into an ordered closed perimeter.
    std::vector<std::size_t> cycleVertices;
    cycleVertices.reserve(aliveVertexCount);
    std::vector<bool> visited(vertexCount, false);
    std::size_t prevVertex = static_cast<std::size_t>(-1);
    std::size_t currVertex = startVertex;

    while (true) {
        if (visited[currVertex]) {
            break;
        }
        visited[currVertex] = true;
        cycleVertices.push_back(currVertex);

        std::size_t nextVertex = static_cast<std::size_t>(-1);
        for (const auto& [nbr, edgeId] : adj[currVertex]) {
            if (!edgeAlive[edgeId] || nbr == prevVertex) {
                continue;
            }
            if (nextVertex == static_cast<std::size_t>(-1) || nbr < nextVertex) {
                nextVertex = nbr;
            }
        }
        if (nextVertex == static_cast<std::size_t>(-1)) {
            throw std::runtime_error("failed to chain closed vertical perimeter wall loop");
        }
        prevVertex = currVertex;
        currVertex = nextVertex;
        if (currVertex == startVertex) {
            break;
        }
    }

    if (cycleVertices.size() != aliveVertexCount) {
        throw std::runtime_error("ambiguous multiple closed vertical wall loops");
    }
    if (currVertex != startVertex || cycleVertices.size() < 3u) {
        throw std::runtime_error("invalid closed vertical perimeter wall loop");
    }

    // 8. Build polygon, drop exact forward-collinear seam vertices, canonicalize, and validate.
    std::vector<BoundaryPoint2D> polygon;
    polygon.reserve(cycleVertices.size());
    for (std::size_t v : cycleVertices) {
        polygon.push_back(weldedVertices[v]);
    }

    simplifyForwardCollinear(polygon);
    if (polygon.size() < 3u) {
        throw std::runtime_error("vertical perimeter wall loop collapsed to fewer than 3 vertices");
    }

    const double signedArea = detail::boundary_fog::exactPolygonSignedArea(polygon);
    if (!std::isfinite(signedArea) || !(std::abs(signedArea) > 0.0)) {
        throw std::runtime_error("vertical perimeter wall polygon has zero or non-finite area");
    }
    if (signedArea < 0.0) {
        std::reverse(polygon.begin(), polygon.end());
    }
    const auto minVertexIt = std::min_element(polygon.begin(), polygon.end(), Point2DLess{});
    std::rotate(polygon.begin(), minVertexIt, polygon.end());

    try {
        (void)validateBoundaryPolygon(polygon);
    } catch (const std::exception& ex) {
        throw std::runtime_error(std::string("invalid mesh boundary polygon: ") + ex.what());
    }

    // 9. Exclude only confirmed wall faces whose elementary XZ segments all lie on the loop.
    std::vector<bool> confirmedWallFace(mesh.triangles.size(), false);
    for (const auto& cand : candidates) {
        if (!cand.validEdge) {
            continue;
        }
        const auto& subEdges = rawEdgeElemIds[cand.rawEdgeId];
        if (subEdges.empty()) {
            continue;
        }
        bool allOnLoop = true;
        for (std::size_t edgeId : subEdges) {
            if (!edgeAlive[edgeId]) {
                allOnLoop = false;
                break;
            }
        }
        if (allOnLoop) {
            confirmedWallFace[cand.faceIndex] = true;
        }
    }

    MeshBoundary result{};
    result.polygon = std::move(polygon);
    result.visibleFaces.reserve(mesh.triangles.size());
    for (std::size_t f = 0u; f < mesh.triangles.size(); ++f) {
        if (!confirmedWallFace[f]) {
            result.visibleFaces.push_back(static_cast<std::uint32_t>(f));
        }
    }
    return result;
}

} // namespace pp
