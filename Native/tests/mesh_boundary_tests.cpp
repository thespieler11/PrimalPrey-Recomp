#include "renderer/mesh_boundary.hpp"
#include "renderer/still_boundary.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using pp::BoundaryPoint2D;
using pp::BoundaryRegion;
using pp::BoundaryZonePolygon;
using pp::MeshBoundary;
using pp::Point;
using pp::Reader;
using pp::ZoneMap;
using pp::detail::mesh_boundary::BoundaryExtractionMethod;
using pp::detail::mesh_boundary::MeshBoundaryDetailed;

void requireCond(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("Mesh boundary test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

#define MB_REQUIRE(cond) requireCond((cond), #cond, __LINE__)

void requireNear(double actual, double expected, double tol, const char* label, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) || std::abs(actual - expected) > tol) {
        throw std::runtime_error("Mesh boundary near check failed at line " + std::to_string(line) +
                                 " (" + label + "): actual=" + std::to_string(actual) +
                                 " expected=" + std::to_string(expected) +
                                 " tol=" + std::to_string(tol));
    }
}

#define MB_REQUIRE_NEAR(actual, expected, tol) \
    requireNear((actual), (expected), (tol), #actual, __LINE__)

template <typename Fn>
std::string requireThrowsRuntimeError(Fn&& fn, const char* label, int line) {
    try {
        fn();
    } catch (const std::runtime_error& ex) {
        return std::string(ex.what());
    }
    throw std::runtime_error("Expected std::runtime_error at line " + std::to_string(line) +
                             ": " + label);
}

#define MB_REQUIRE_THROWS(expr) requireThrowsRuntimeError([&]() { (void)(expr); }, #expr, __LINE__)

bool contains(std::string_view hay, std::string_view ndl) noexcept {
    return hay.find(ndl) != std::string_view::npos;
}

bool startsWith(std::string_view hay, std::string_view prefix) noexcept {
    return hay.size() >= prefix.size() && hay.substr(0u, prefix.size()) == prefix;
}

struct Bytes {
    std::vector<char> data;

    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v & 0xFFFFu));
        u16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
    }
    void f32(float v) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &v, sizeof bits);
        u32(bits);
    }
    void raw(const char* p, std::size_t n) { data.insert(data.end(), p, p + n); }
    void zeros(std::size_t n) { data.insert(data.end(), n, '\0'); }
    void str(std::string_view s) {
        u16(static_cast<std::uint16_t>(s.size()));
        raw(s.data(), s.size());
    }
};

ZoneMap makeEmptyZoneMap() {
    Bytes b;
    // Header: SMAP 02 02, 1x1 grid, scale 16.0, zero origin, 14 opaque bytes, 0 tags.
    b.raw("SMAP", 4u);
    b.u16(0x0202u);
    b.u32(1u);
    b.u32(1u);
    b.f32(16.f);
    b.f32(0.f);
    b.f32(0.f);
    b.f32(0.f);
    b.zeros(14u);
    b.u32(0u);

    // Section 5: single PlayerStart actor (declared excludes u32 count).
    b.u16(5u);
    b.u32(66u);
    b.u32(1u);
    b.str("PlayerStart");
    b.f32(1.f);
    b.f32(1.f);
    b.f32(5.f);
    b.f32(0.f);
    b.f32(0.f);
    b.f32(0.f);
    b.zeros(29u);

    // Sections 7, 10, 12, 13, 15, 16, 18, 20, 21, 22, 23 (empty).
    b.u16(7u);
    b.u32(4u);
    b.u32(0u);

    b.u16(10u);
    b.u32(4u);
    b.u32(0u);

    b.u16(12u);
    b.u32(8u);
    b.u32(0u);
    b.u32(0u);

    b.u16(13u);
    b.u32(4u);
    b.u32(0u);

    b.u16(15u);
    b.u32(4u); // declared exceeds 2-byte empty payload by 2
    b.u16(0u);

    b.u16(16u);
    b.u32(4u);
    b.u32(0u);

    b.u16(18u);
    b.u32(6u);
    b.u32(1u);
    b.u16(0u);

    b.u16(20u);
    b.u32(1u);
    b.u8(0u);

    b.u16(21u);
    b.u32(1u);
    b.u8(0u);

    b.u16(22u);
    b.u32(0u); // declares 0, consumes u32(0)
    b.u32(0u);

    b.u16(23u);
    b.u32(4u);
    b.u32(0u);

    b.u8(2u); // trailer

    Reader reader(std::move(b.data));
    return ZoneMap(reader);
}

unsigned addVertex(ZoneMap& mesh, Point p) {
    const unsigned idx = static_cast<unsigned>(mesh.vertices.size());
    mesh.vertices.push_back(ZoneMap::Vertex{p, {0.f, 0.f, 0.f}});
    return idx;
}

std::uint32_t addTri(ZoneMap& mesh,
                     unsigned v0,
                     unsigned v1,
                     unsigned v2,
                     unsigned code,
                     const std::vector<unsigned>& layers) {
    ZoneMap::Triangle tri{};
    tri.code = code;
    tri.vertices = {v0, v1, v2};
    tri.layers = layers;
    const std::uint32_t idx = static_cast<std::uint32_t>(mesh.triangles.size());
    mesh.triangles.push_back(std::move(tri));
    return idx;
}

void addQuadByVerts(ZoneMap& mesh,
                    unsigned v0,
                    unsigned v1,
                    unsigned v2,
                    unsigned v3,
                    unsigned code,
                    const std::vector<unsigned>& layers,
                    std::vector<std::uint32_t>* outFaces = nullptr) {
    const std::uint32_t f0 = addTri(mesh, v0, v1, v2, code, layers);
    const std::uint32_t f1 = addTri(mesh, v0, v2, v3, code, layers);
    if (outFaces) {
        outFaces->push_back(f0);
        outFaces->push_back(f1);
    }
}

void addTerrainRect(ZoneMap& mesh,
                    float xMin,
                    float xMax,
                    float zMin,
                    float zMax,
                    float y,
                    unsigned code,
                    const std::vector<unsigned>& layers,
                    std::vector<std::uint32_t>* outFaces = nullptr) {
    const unsigned v0 = addVertex(mesh, {xMin, y, zMin});
    const unsigned v1 = addVertex(mesh, {xMax, y, zMin});
    const unsigned v2 = addVertex(mesh, {xMax, y, zMax});
    const unsigned v3 = addVertex(mesh, {xMin, y, zMax});
    addQuadByVerts(mesh, v0, v1, v2, v3, code, layers, outFaces);
}

void addStripQuad(ZoneMap& mesh,
                  float x0,
                  float z0,
                  float x1,
                  float z1,
                  float yBot,
                  float yTop,
                  float tiltX,
                  float tiltZ,
                  unsigned code,
                  const std::vector<unsigned>& layers,
                  std::vector<std::uint32_t>* outFaces = nullptr) {
    const unsigned vb0 = addVertex(mesh, {x0, yBot, z0});
    const unsigned vb1 = addVertex(mesh, {x1, yBot, z1});
    const unsigned vt1 = addVertex(mesh, {x1 + tiltX, yTop, z1 + tiltZ});
    const unsigned vt0 = addVertex(mesh, {x0 + tiltX, yTop, z0 + tiltZ});
    addQuadByVerts(mesh, vb0, vb1, vt1, vt0, code, layers, outFaces);
}

struct CylinderVerts {
    std::array<unsigned, 4> bot{};
    std::array<unsigned, 4> top{};
};

CylinderVerts addSlopedCylinder(ZoneMap& mesh,
                                float xMin,
                                float xMax,
                                float zMin,
                                float zMax,
                                float yBot,
                                float yTop,
                                float inset,
                                unsigned code,
                                const std::vector<unsigned>& layers,
                                std::vector<std::uint32_t>* outFaces = nullptr) {
    CylinderVerts cv{};
    cv.bot[0] = addVertex(mesh, {xMin, yBot, zMin});
    cv.bot[1] = addVertex(mesh, {xMax, yBot, zMin});
    cv.bot[2] = addVertex(mesh, {xMax, yBot, zMax});
    cv.bot[3] = addVertex(mesh, {xMin, yBot, zMax});
    cv.top[0] = addVertex(mesh, {xMin + inset, yTop, zMin + inset});
    cv.top[1] = addVertex(mesh, {xMax - inset, yTop, zMin + inset});
    cv.top[2] = addVertex(mesh, {xMax - inset, yTop, zMax - inset});
    cv.top[3] = addVertex(mesh, {xMin + inset, yTop, zMax - inset});
    for (std::size_t i = 0u; i < 4u; ++i) {
        const std::size_t next = (i + 1u) % 4u;
        addQuadByVerts(mesh, cv.bot[i], cv.bot[next], cv.top[next], cv.top[i], code, layers,
                       outFaces);
    }
    return cv;
}

void addSlopedFourStripSquare(ZoneMap& mesh,
                              float xMin,
                              float xMax,
                              float zMin,
                              float zMax,
                              float yBotA,
                              float yBotB,
                              float height,
                              float tilt,
                              unsigned code,
                              const std::vector<unsigned>& layers,
                              std::vector<std::uint32_t>* outFaces = nullptr) {
    // Alternating Y offsets keep the 4 strips as 4 distinct 3D topological disks while their
    // post Y intervals overlap for 2D Y-guarded XZ welding in Certificate B.
    addStripQuad(mesh, xMin, zMin, xMax, zMin, yBotA, yBotA + height, 0.f, tilt, code, layers,
                 outFaces);
    addStripQuad(mesh, xMax, zMin, xMax, zMax, yBotB, yBotB + height, -tilt, 0.f, code, layers,
                 outFaces);
    addStripQuad(mesh, xMax, zMax, xMin, zMax, yBotA, yBotA + height, 0.f, -tilt, code, layers,
                 outFaces);
    addStripQuad(mesh, xMin, zMax, xMin, zMin, yBotB, yBotB + height, tilt, 0.f, code, layers,
                 outFaces);
}

void requirePolygonEquals(const std::vector<BoundaryPoint2D>& actual,
                          const std::vector<BoundaryPoint2D>& expected,
                          double tol) {
    MB_REQUIRE(actual.size() == expected.size());
    for (std::size_t i = 0u; i < expected.size(); ++i) {
        MB_REQUIRE_NEAR(static_cast<double>(actual[i].x), static_cast<double>(expected[i].x), tol);
        MB_REQUIRE_NEAR(static_cast<double>(actual[i].y), static_cast<double>(expected[i].y), tol);
    }
}

void requireBoundariesEqual(const MeshBoundary& a, const MeshBoundary& b) {
    MB_REQUIRE(a.polygon.size() == b.polygon.size());
    for (std::size_t i = 0u; i < a.polygon.size(); ++i) {
        MB_REQUIRE(a.polygon[i].x == b.polygon[i].x && a.polygon[i].y == b.polygon[i].y);
    }
    MB_REQUIRE(a.visibleFaces == b.visibleFaces);
}

void testBadAndDegenerateInputs() {
    // 1. Empty mesh.
    {
        const ZoneMap empty = makeEmptyZoneMap();
        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(empty));
        MB_REQUIRE(contains(err, "no triangles"));
        (void)MB_REQUIRE_THROWS(pp::extractMeshBoundary(empty));
    }

    // 2. Out-of-range vertex index.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        (void)addVertex(mesh, {0.f, 0.f, 0.f});
        (void)addVertex(mesh, {10.f, 0.f, 0.f});
        (void)addTri(mesh, 0u, 1u, 2u, 7u, {});
        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(mesh));
        MB_REQUIRE(contains(err, "out of range"));
    }

    // 3. Non-finite vertex positions (NaN and +inf).
    {
        ZoneMap mesh = makeEmptyZoneMap();
        const unsigned v0 = addVertex(mesh, {std::numeric_limits<float>::quiet_NaN(), 0.f, 0.f});
        const unsigned v1 = addVertex(mesh, {10.f, 0.f, 0.f});
        const unsigned v2 = addVertex(mesh, {0.f, 10.f, 10.f});
        (void)addTri(mesh, v0, v1, v2, 7u, {});
        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(mesh));
        MB_REQUIRE(contains(err, "non-finite"));
    }
    {
        ZoneMap mesh = makeEmptyZoneMap();
        const unsigned v0 = addVertex(mesh, {0.f, std::numeric_limits<float>::infinity(), 0.f});
        const unsigned v1 = addVertex(mesh, {10.f, 0.f, 0.f});
        const unsigned v2 = addVertex(mesh, {0.f, 0.f, 10.f});
        (void)addTri(mesh, v0, v1, v2, 7u, {});
        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(mesh));
        MB_REQUIRE(contains(err, "non-finite"));
    }

    // 4. Degenerate spatial extent: zero ySpan (flat horizontal mesh) and zero xzSpan.
    {
        ZoneMap flat = makeEmptyZoneMap();
        addTerrainRect(flat, 0.f, 100.f, 0.f, 100.f, 5.f, 7u, {});
        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(flat));
        MB_REQUIRE(contains(err, "degenerate spatial extent"));
    }
    {
        ZoneMap lineXZ = makeEmptyZoneMap();
        const unsigned v0 = addVertex(lineXZ, {5.f, 0.f, 5.f});
        const unsigned v1 = addVertex(lineXZ, {5.f, 10.f, 5.f});
        const unsigned v2 = addVertex(lineXZ, {5.f, 20.f, 5.f});
        (void)addTri(lineXZ, v0, v1, v2, 7u, {});
        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(lineXZ));
        MB_REQUIRE(contains(err, "degenerate spatial extent"));
    }

    // 5. Sloped non-wall terrain only (non-zero Y extent, no upright walls, no wall metadata).
    {
        ZoneMap hills = makeEmptyZoneMap();
        hills.textures = {"GroundTexture-grass--24-0"};
        const unsigned v0 = addVertex(hills, {0.f, 0.f, 0.f});
        const unsigned v1 = addVertex(hills, {100.f, 0.f, 0.f});
        const unsigned v2 = addVertex(hills, {100.f, 5.f, 100.f});
        const unsigned v3 = addVertex(hills, {0.f, 0.f, 100.f});
        addQuadByVerts(hills, v0, v1, v2, v3, 7u, {0u});
        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(hills));
        MB_REQUIRE(startsWith(err, "missing closed vertical perimeter wall loop"));
        MB_REQUIRE(contains(err, "pass1_upright=0"));
        MB_REQUIRE(contains(err, "reason=no_metadata_wall_faces"));
    }
}

void testPass1UprightVerticalLoop() {
    // 1. Square terrain + upright perimeter walls with collinear south split, slightly-tilted
    //    Pass-1 gable wall on the east edge, and an interior degree-1 upright spur that must peel.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0"};
        std::vector<std::uint32_t> terrainFaces, wallFacesExpected, spurFaces;
        addTerrainRect(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 7u, {0u}, &terrainFaces);

        // Split south wall: (0,0)-(50,0) and (50,0)-(100,0).
        addStripQuad(mesh, 0.f, 0.f, 50.f, 0.f, 0.f, 20.f, 0.f, 0.f, 7u, {0u}, &wallFacesExpected);
        addStripQuad(mesh, 50.f, 0.f, 100.f, 0.f, 0.f, 20.f, 0.f, 0.f, 7u, {0u},
                     &wallFacesExpected);
        // Slightly-tilted east gable wall accepted by Pass 1 (|ny|/|n| ~= 0.0025 <= 0.01,
        // |ny|/xzLen = 0.05 <= 1e-3 * 100).
        const unsigned e0 = addVertex(mesh, {100.f, 0.f, 0.f});
        const unsigned e1 = addVertex(mesh, {100.f, 0.f, 100.f});
        const unsigned eTop = addVertex(mesh, {99.95f, 20.f, 50.f});
        wallFacesExpected.push_back(addTri(mesh, e0, e1, eTop, 7u, {0u}));
        // North & west upright walls.
        addStripQuad(mesh, 100.f, 100.f, 0.f, 100.f, 0.f, 20.f, 0.f, 0.f, 7u, {0u},
                     &wallFacesExpected);
        addStripQuad(mesh, 0.f, 100.f, 0.f, 0.f, 0.f, 20.f, 0.f, 0.f, 7u, {0u},
                     &wallFacesExpected);
        // Interior degree-1 upright spur from (50,0) to (50,25): peeled from 2-core, stays visible.
        addStripQuad(mesh, 50.f, 0.f, 50.f, 25.f, 0.f, 20.f, 0.f, 0.f, 7u, {0u}, &spurFaces);

        const MeshBoundaryDetailed detailed = pp::extractMeshBoundaryDetailed(mesh);
        const MeshBoundary simple = pp::extractMeshBoundary(mesh);
        requireBoundariesEqual(detailed.boundary, simple);

        MB_REQUIRE(detailed.method == BoundaryExtractionMethod::UprightVerticalLoop);
        MB_REQUIRE(std::string_view(pp::detail::mesh_boundary::boundaryExtractionMethodLabel(
                       detailed.method)) == "upright_vertical_loop");
        MB_REQUIRE(detailed.weldTol > 0.0);
        MB_REQUIRE(detailed.wallComponentCount == 1u);
        MB_REQUIRE(detailed.candidateWallFaces == wallFacesExpected.size() + spurFaces.size());
        MB_REQUIRE(detailed.wallFaces.size() == wallFacesExpected.size());

        const std::vector<BoundaryPoint2D> expectedPoly = {
            {0.f, 0.f}, {100.f, 0.f}, {100.f, 100.f}, {0.f, 100.f},
        };
        requirePolygonEquals(detailed.boundary.polygon, expectedPoly, 1e-6);

        std::vector<std::uint32_t> expectedVisible = terrainFaces;
        expectedVisible.insert(expectedVisible.end(), spurFaces.begin(), spurFaces.end());
        std::sort(expectedVisible.begin(), expectedVisible.end());
        MB_REQUIRE(detailed.boundary.visibleFaces == expectedVisible);

        const BoundaryZonePolygon poly(detailed.boundary.polygon);
        MB_REQUIRE(poly.measureDistance({50.f, 50.f}).region == BoundaryRegion::Interior);
        MB_REQUIRE(poly.measureDistance({150.f, 50.f}).region == BoundaryRegion::Exterior);

        // Public upright helper collects both perimeter and spur upright candidates.
        double helperWeldTol = 0.0;
        const auto uprightFaces =
            pp::detail::mesh_boundary::collectUprightWallFaces(mesh, helperWeldTol);
        MB_REQUIRE(helperWeldTol == detailed.weldTol);
        MB_REQUIRE(uprightFaces.size() == detailed.candidateWallFaces);
    }

    // 2. Concave L-shape upright loop with corner jitter strictly within weldTol.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        addTerrainRect(mesh, 0.f, 40.f, 0.f, 100.f, 0.f, 7u, {});
        addTerrainRect(mesh, 40.f, 100.f, 0.f, 40.f, 0.f, 7u, {});

        // weldTol ~= 1.414e-3 on 100x100 extent; jitter (100.0004, -0.0003) has dist 5e-4 < weldTol.
        addStripQuad(mesh, 0.f, 0.f, 100.f, 0.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 100.0004f, -0.0003f, 100.f, 40.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 100.f, 40.f, 40.f, 40.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 40.f, 40.f, 40.f, 100.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 40.f, 100.f, 0.f, 100.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 0.f, 100.f, 0.f, 0.f, 0.f, 20.f, 0.f, 0.f, 7u, {});

        const MeshBoundaryDetailed detailed = pp::extractMeshBoundaryDetailed(mesh);
        MB_REQUIRE(detailed.method == BoundaryExtractionMethod::UprightVerticalLoop);
        const std::vector<BoundaryPoint2D> expectedL = {
            {0.f, 0.f}, {100.f, 0.f}, {100.f, 40.f}, {40.f, 40.f}, {40.f, 100.f}, {0.f, 100.f},
        };
        requirePolygonEquals(detailed.boundary.polygon, expectedL, 1e-3);

        const BoundaryZonePolygon poly(detailed.boundary.polygon);
        MB_REQUIRE(poly.measureDistance({20.f, 20.f}).region == BoundaryRegion::Interior);
        MB_REQUIRE(poly.measureDistance({70.f, 70.f}).region == BoundaryRegion::Exterior);
    }
}

void testOpenStripsRejectedNoFabrication() {
    // 1. Four disconnected manifold disk open wall strips with real transparent non-rendered
    //    metadata (mirrors cretaceous13/24 evidence in camera2059.md): must reject cleanly
    //    without fabricating a closed loop or bridging gaps.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        std::vector<std::uint32_t> terrainFaces;
        addTerrainRect(mesh, 0.f, 200.f, 0.f, 200.f, 0.f, 7u, {0u}, &terrainFaces);

        // Strip 0 (south, upright, 1 quad = 2 tris).
        addStripQuad(mesh, 20.f, 0.f, 80.f, 0.f, 0.f, 20.f, 0.f, 0.f, 2u, {1u});
        // Strip 1 (east, sloped, 1 quad = 2 tris).
        addStripQuad(mesh, 200.f, 20.f, 200.f, 80.f, 0.f, 20.f, -5.f, 0.f, 2u, {1u});
        // Strip 2 (north, upright, 2 connected quads sharing vertical post at x=150 = 4 tris).
        {
            const unsigned b0 = addVertex(mesh, {120.f, 0.f, 200.f});
            const unsigned b1 = addVertex(mesh, {150.f, 0.f, 200.f});
            const unsigned b2 = addVertex(mesh, {180.f, 0.f, 200.f});
            const unsigned t0 = addVertex(mesh, {120.f, 20.f, 200.f});
            const unsigned t1 = addVertex(mesh, {150.f, 20.f, 200.f});
            const unsigned t2 = addVertex(mesh, {180.f, 20.f, 200.f});
            addQuadByVerts(mesh, b0, b1, t1, t0, 2u, {1u});
            addQuadByVerts(mesh, b1, b2, t2, t1, 2u, {1u});
        }
        // Strip 3 (west, sloped, 1 quad = 2 tris).
        addStripQuad(mesh, 0.f, 180.f, 0.f, 120.f, 0.f, 20.f, 5.f, 0.f, 2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(mesh));
        MB_REQUIRE(startsWith(err, "missing closed vertical perimeter wall loop"));
        MB_REQUIRE(contains(err, "reason=open_chains_no_cycle"));
        MB_REQUIRE(contains(err, "pass1_upright=6"));
        MB_REQUIRE(contains(err, "pass1_reason=open_chains_no_cycle"));
        MB_REQUIRE(contains(err, "meta_src=transparent_nonrendered"));
        MB_REQUIRE(contains(err, "has_face_codes=1"));
        MB_REQUIRE(contains(err, "cand_faces=10"));
        MB_REQUIRE(contains(err, "cand_upright=6"));
        MB_REQUIRE(contains(err, "cand_sloped=4"));
        MB_REQUIRE(contains(err, "cand_codes=2:10"));
        MB_REQUIRE(contains(err, "cand_slots=1:10"));
        MB_REQUIRE(contains(err, "comps=4"));
        MB_REQUIRE(contains(err, "cyl=0"));
        MB_REQUIRE(contains(err, "disks=4"));
        MB_REQUIRE(contains(err, "nonmanifold_edges=0"));
        MB_REQUIRE(contains(err, "strips_valid=4"));
        MB_REQUIRE(contains(err, "strips_rejected=0"));
        MB_REQUIRE(contains(err, "rim_edges=5"));
        MB_REQUIRE(contains(err, "deg1=8"));
        MB_REQUIRE(contains(err, "deg2=1"));
        MB_REQUIRE(contains(err, "deg3p=0"));
        MB_REQUIRE(contains(err, "core_verts=0"));
        MB_REQUIRE(contains(err, "rim_reason=open_chains_no_cycle"));
        MB_REQUIRE(contains(err, "open_min_gap="));
        MB_REQUIRE(contains(err, "open_max_gap="));

        (void)MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));

        // Still-image fallback still produces the terrain outline and excludes transparent strips.
        const MeshBoundary fallback = pp::estimateStillBoundary(mesh);
        const std::vector<BoundaryPoint2D> expectedTerrainPoly = {
            {0.f, 0.f}, {200.f, 0.f}, {200.f, 200.f}, {0.f, 200.f},
        };
        requirePolygonEquals(fallback.polygon, expectedTerrainPoly, 1e-5);
        MB_REQUIRE(fallback.visibleFaces == terrainFaces);
    }

    // 2. Nearly-closed perimeter with a real gap (> weldTol) must NOT be bridged (Pass 1 & Pass 2).
    {
        ZoneMap gappedPass1 = makeEmptyZoneMap();
        addTerrainRect(gappedPass1, 0.f, 100.f, 0.f, 100.f, 0.f, 7u, {});
        addStripQuad(gappedPass1, 0.f, 0.f, 100.f, 0.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(gappedPass1, 100.f, 0.f, 100.f, 100.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(gappedPass1, 100.f, 100.f, 0.f, 100.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        // West wall stops 0.5 units short of (0, 0) (weldTol ~= 0.001414).
        addStripQuad(gappedPass1, 0.f, 100.f, 0.f, 0.5f, 0.f, 20.f, 0.f, 0.f, 7u, {});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(gappedPass1));
        MB_REQUIRE(startsWith(err, "missing closed vertical perimeter wall loop"));
        MB_REQUIRE(contains(err, "pass1_reason=open_chains_no_cycle"));
    }
    {
        ZoneMap gappedPass2 = makeEmptyZoneMap();
        gappedPass2.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(gappedPass2, 0.f, 100.f, 0.f, 100.f, 0.f, 7u, {0u});
        addStripQuad(gappedPass2, 0.f, 0.f, 100.f, 0.f, 0.f, 20.f, 0.f, 5.f, 2u, {1u});
        addStripQuad(gappedPass2, 100.f, 0.f, 100.f, 100.f, 1.f, 21.f, -5.f, 0.f, 2u, {1u});
        addStripQuad(gappedPass2, 100.f, 100.f, 0.f, 100.f, 0.f, 20.f, 0.f, -5.f, 2u, {1u});
        // West sloped strip stops 0.5 units short of (0, 0).
        addStripQuad(gappedPass2, 0.f, 100.f, 0.f, 0.5f, 1.f, 21.f, 5.f, 0.f, 2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(gappedPass2));
        MB_REQUIRE(startsWith(err, "missing closed vertical perimeter wall loop"));
        MB_REQUIRE(contains(err, "reason=open_chains_no_cycle"));
        MB_REQUIRE(contains(err, "disks=4"));
        MB_REQUIRE(contains(err, "strips_valid=4"));
        MB_REQUIRE(contains(err, "rim_reason=open_chains_no_cycle"));
    }

    // 3. Y-overlap guard prevents false closure across vertically disjoint strips at matching XZ.
    {
        ZoneMap yDisjoint = makeEmptyZoneMap();
        yDisjoint.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(yDisjoint, 0.f, 100.f, 0.f, 100.f, 0.f, 7u, {0u});
        addStripQuad(yDisjoint, 0.f, 0.f, 100.f, 0.f, 0.f, 10.f, 0.f, 5.f, 2u, {1u});
        addStripQuad(yDisjoint, 100.f, 0.f, 100.f, 100.f, 1.f, 11.f, -5.f, 0.f, 2u, {1u});
        addStripQuad(yDisjoint, 100.f, 100.f, 0.f, 100.f, 2.f, 12.f, 0.f, -5.f, 2u, {1u});
        // West strip matches XZ corners exactly, but sits at y in [30, 40] (disjoint from [0, 12]).
        addStripQuad(yDisjoint, 0.f, 100.f, 0.f, 0.f, 30.f, 40.f, 5.f, 0.f, 2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(yDisjoint));
        MB_REQUIRE(startsWith(err, "missing closed vertical perimeter wall loop"));
        MB_REQUIRE(contains(err, "reason=open_chains_no_cycle"));
        MB_REQUIRE(contains(err, "disks=4"));
        MB_REQUIRE(contains(err, "strips_valid=4"));
        MB_REQUIRE(contains(err, "deg1=4"));
        MB_REQUIRE(contains(err, "core_verts=0"));
    }
}

void testClosedMetadataGeometry() {
    const std::vector<BoundaryPoint2D> expectedSquare = {
        {0.f, 0.f}, {100.f, 0.f}, {100.f, 100.f}, {0.f, 100.f},
    };

    // 1. Certificate A (WallMeshCylinder): sloped transparent non-rendered 3D wall cylinder with
    //    double-sided duplicate wall faces and an unrelated rendered transparent steep face.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        std::vector<std::uint32_t> terrainFaces, cylFaces;
        addTerrainRect(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 7u, {0u}, &terrainFaces);

        const CylinderVerts cv = addSlopedCylinder(
            mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 25.f, 10.f, 2u, {1u}, &cylFaces);
        // Double-sided reverse-wound duplicate of south panel's first triangle (deduplicated in 3D,
        // yet both face indices must be confirmed and removed from visibleFaces).
        cylFaces.push_back(addTri(mesh, cv.bot[0], cv.top[1], cv.bot[1], 2u, {1u}));
        // Rendered transparent steep face (code=7) must be ignored when non-rendered transparent
        // faces exist (meta_src=transparent_nonrendered).
        const unsigned rFin = addVertex(mesh, {40.f, 0.f, 30.f});
        const std::uint32_t renderedTransFace = addTri(mesh, cv.bot[0], cv.top[0], rFin, 7u, {1u});

        const MeshBoundaryDetailed detailed = pp::extractMeshBoundaryDetailed(mesh);
        const MeshBoundary simple = pp::extractMeshBoundary(mesh);
        requireBoundariesEqual(detailed.boundary, simple);

        MB_REQUIRE(detailed.method == BoundaryExtractionMethod::WallMeshCylinder);
        MB_REQUIRE(std::string_view(pp::detail::mesh_boundary::boundaryExtractionMethodLabel(
                       detailed.method)) == "wall_mesh_cylinder");
        MB_REQUIRE(detailed.candidateWallFaces == cylFaces.size());
        MB_REQUIRE(detailed.wallComponentCount == 1u);
        MB_REQUIRE(detailed.wallFaces.size() == cylFaces.size());
        for (const auto& wf : detailed.wallFaces) {
            MB_REQUIRE_NEAR(wf.panelPerpExtent, 10.0, 1e-4);
        }
        requirePolygonEquals(detailed.boundary.polygon, expectedSquare, 1e-5);

        std::vector<std::uint32_t> expectedVisible = terrainFaces;
        expectedVisible.push_back(renderedTransFace);
        std::sort(expectedVisible.begin(), expectedVisible.end());
        MB_REQUIRE(detailed.boundary.visibleFaces == expectedVisible);

        // estimateStillBoundary uses the exact reconstructed polygon and filters transparent faces.
        const MeshBoundary still = pp::estimateStillBoundary(mesh);
        requirePolygonEquals(still.polygon, expectedSquare, 1e-5);
        MB_REQUIRE(still.visibleFaces == terrainFaces);
    }

    // 2. Certificate B (WallMeshPanelLoop): multi-strip sloped wall panels with overlapping Y
    //    ranges, collinear subdivision on south edge, and an interior degree-1 spur strip.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        std::vector<std::uint32_t> terrainFaces, perimFaces, spurFaces;
        addTerrainRect(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 7u, {0u}, &terrainFaces);

        // 5 perimeter sloped strips (south split at x=50) with staggered overlapping Y intervals.
        addStripQuad(mesh, 0.f, 0.f, 50.f, 0.f, 0.f, 20.f, 0.f, 5.f, 2u, {1u}, &perimFaces);
        addStripQuad(mesh, 50.f, 0.f, 100.f, 0.f, 1.f, 21.f, 0.f, 5.f, 2u, {1u}, &perimFaces);
        addStripQuad(mesh, 100.f, 0.f, 100.f, 100.f, 2.f, 22.f, -5.f, 0.f, 2u, {1u}, &perimFaces);
        addStripQuad(mesh, 100.f, 100.f, 0.f, 100.f, 1.f, 21.f, 0.f, -5.f, 2u, {1u}, &perimFaces);
        addStripQuad(mesh, 0.f, 100.f, 0.f, 0.f, 2.f, 22.f, 5.f, 0.f, 2u, {1u}, &perimFaces);
        // Interior degree-1 sloped spur strip attached at (50, 0): must peel and remain visible.
        addStripQuad(mesh, 50.f, 0.f, 50.f, 30.f, 1.5f, 21.5f, 5.f, 0.f, 2u, {1u}, &spurFaces);

        const MeshBoundaryDetailed detailed = pp::extractMeshBoundaryDetailed(mesh);
        const MeshBoundary simple = pp::extractMeshBoundary(mesh);
        requireBoundariesEqual(detailed.boundary, simple);

        MB_REQUIRE(detailed.method == BoundaryExtractionMethod::WallMeshPanelLoop);
        MB_REQUIRE(std::string_view(pp::detail::mesh_boundary::boundaryExtractionMethodLabel(
                       detailed.method)) == "wall_mesh_panel_loop");
        MB_REQUIRE(detailed.candidateWallFaces == perimFaces.size() + spurFaces.size());
        MB_REQUIRE(detailed.wallComponentCount == 6u);
        MB_REQUIRE(detailed.wallFaces.size() == perimFaces.size());
        for (const auto& wf : detailed.wallFaces) {
            MB_REQUIRE_NEAR(wf.panelPerpExtent, 5.0, 1e-4);
        }
        requirePolygonEquals(detailed.boundary.polygon, expectedSquare, 1e-5);

        std::vector<std::uint32_t> expectedVisible = terrainFaces;
        expectedVisible.insert(expectedVisible.end(), spurFaces.begin(), spurFaces.end());
        std::sort(expectedVisible.begin(), expectedVisible.end());
        MB_REQUIRE(detailed.boundary.visibleFaces == expectedVisible);
    }

    // 3. Metadata source variant: transparent_slots (no Section 23 face codes, all code=0).
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        std::vector<std::uint32_t> terrainFaces;
        addTerrainRect(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 0u, {0u}, &terrainFaces);
        (void)addSlopedCylinder(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 25.f, 10.f, 0u, {1u});

        const MeshBoundaryDetailed detailed = pp::extractMeshBoundaryDetailed(mesh);
        MB_REQUIRE(detailed.method == BoundaryExtractionMethod::WallMeshCylinder);
        requirePolygonEquals(detailed.boundary.polygon, expectedSquare, 1e-5);
        MB_REQUIRE(detailed.boundary.visibleFaces == terrainFaces);
    }

    // 4. Metadata source variant: non_rendered_code (no transparent textures, code=2 vs code=7).
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-rock--24-0"};
        std::vector<std::uint32_t> terrainFaces;
        addTerrainRect(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 7u, {0u}, &terrainFaces);
        (void)addSlopedCylinder(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 25.f, 10.f, 2u, {0u});

        const MeshBoundaryDetailed detailed = pp::extractMeshBoundaryDetailed(mesh);
        MB_REQUIRE(detailed.method == BoundaryExtractionMethod::WallMeshCylinder);
        requirePolygonEquals(detailed.boundary.polygon, expectedSquare, 1e-5);
        MB_REQUIRE(detailed.boundary.visibleFaces == terrainFaces);
    }
}

void testAmbiguousAndNonManifoldCases() {
    // 1. Pass 1 ambiguous: branching 2-core (upright perimeter + interior divider wall forming
    //    a theta-graph via collinear T-junction splitting).
    {
        ZoneMap mesh = makeEmptyZoneMap();
        addTerrainRect(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 7u, {});
        addStripQuad(mesh, 0.f, 0.f, 100.f, 0.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 100.f, 0.f, 100.f, 100.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 100.f, 100.f, 0.f, 100.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 0.f, 100.f, 0.f, 0.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        // Divider spans (50, 0) -> (50, 100), splitting south & north edges into degree-3 nodes.
        addStripQuad(mesh, 50.f, 0.f, 50.f, 100.f, 0.f, 20.f, 0.f, 0.f, 7u, {});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(mesh));
        MB_REQUIRE(contains(err, "ambiguous branching"));
        MB_REQUIRE(!startsWith(err, "missing closed vertical perimeter wall loop"));
        (void)MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
    }

    // 2. Pass 1 ambiguous: multiple disjoint closed upright vertical wall cycles.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        addTerrainRect(mesh, 0.f, 200.f, 0.f, 200.f, 0.f, 7u, {});
        addStripQuad(mesh, 0.f, 0.f, 200.f, 0.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 200.f, 0.f, 200.f, 200.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 200.f, 200.f, 0.f, 200.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 0.f, 200.f, 0.f, 0.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        // Inner disjoint closed loop.
        addStripQuad(mesh, 50.f, 50.f, 150.f, 50.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 150.f, 50.f, 150.f, 150.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 150.f, 150.f, 50.f, 150.f, 0.f, 20.f, 0.f, 0.f, 7u, {});
        addStripQuad(mesh, 50.f, 150.f, 50.f, 50.f, 0.f, 20.f, 0.f, 0.f, 7u, {});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(mesh));
        MB_REQUIRE(contains(err, "ambiguous multiple"));
        MB_REQUIRE(!startsWith(err, "missing closed vertical perimeter wall loop"));
        (void)MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
    }

    // Pass 2 ambiguous / non-manifold cases from camera2059.md: verify rejection and exact
    // diagnostic reason tokens without asserting the current wrapper prefix.

    // 3. Pass 2 non-manifold 3D wall mesh (3 unique sloped triangles sharing a 3D post edge).
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 7u, {0u});
        const CylinderVerts cv =
            addSlopedCylinder(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 25.f, 10.f, 2u, {1u});
        // Add a 3rd sloped non-rendered transparent triangle on shared corner post (bot[0], top[0]).
        const unsigned finV = addVertex(mesh, {40.f, 0.f, 30.f});
        (void)addTri(mesh, cv.bot[0], cv.top[0], finV, 2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(mesh));
        MB_REQUIRE(contains(err, "reason=non_manifold_wall_mesh"));
        MB_REQUIRE(contains(err, "nonmanifold_edges=1"));
        (void)MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
    }

    // 4. Pass 2 multiple disjoint closed 3D wall cylinders.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(mesh, 0.f, 300.f, 0.f, 100.f, 0.f, 7u, {0u});
        (void)addSlopedCylinder(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 25.f, 10.f, 2u, {1u});
        (void)addSlopedCylinder(mesh, 200.f, 300.f, 0.f, 100.f, 0.f, 25.f, 10.f, 2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(mesh));
        MB_REQUIRE(contains(err, "reason=multiple_wall_cylinders"));
        MB_REQUIRE(contains(err, "cyl=2"));
        MB_REQUIRE(contains(err, "nonmanifold_edges=0"));
        (void)MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
    }

    // 5. Pass 2 branching 2-core across manifold sloped panel strips (divider creates deg-3 nodes).
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 7u, {0u});
        addStripQuad(mesh, 0.f, 0.f, 50.f, 0.f, 0.f, 20.f, 0.f, 5.f, 2u, {1u});
        addStripQuad(mesh, 50.f, 0.f, 100.f, 0.f, 1.f, 21.f, 0.f, 5.f, 2u, {1u});
        addStripQuad(mesh, 100.f, 0.f, 100.f, 100.f, 2.f, 22.f, -5.f, 0.f, 2u, {1u});
        addStripQuad(mesh, 100.f, 100.f, 0.f, 100.f, 1.f, 21.f, 0.f, -5.f, 2u, {1u});
        addStripQuad(mesh, 0.f, 100.f, 0.f, 0.f, 2.f, 22.f, 5.f, 0.f, 2u, {1u});
        // Sloped divider strip from (50, 0) to (50, 100) splits north rim at (50, 100).
        addStripQuad(mesh, 50.f, 0.f, 50.f, 100.f, 1.5f, 21.5f, 5.f, 0.f, 2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(mesh));
        MB_REQUIRE(contains(err, "reason=branching_2core"));
        MB_REQUIRE(contains(err, "rim_reason=branching_2core"));
        MB_REQUIRE(contains(err, "deg3p=2"));
        MB_REQUIRE(contains(err, "nonmanifold_edges=0"));
        (void)MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
    }

    // 6. Pass 2 multiple disjoint closed panel-strip cycles.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(mesh, 0.f, 300.f, 0.f, 100.f, 0.f, 7u, {0u});
        addSlopedFourStripSquare(mesh, 0.f, 100.f, 0.f, 100.f, 0.f, 1.f, 20.f, 5.f, 2u, {1u});
        addSlopedFourStripSquare(mesh, 200.f, 300.f, 0.f, 100.f, 0.f, 1.f, 20.f, 5.f, 2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundaryDetailed(mesh));
        MB_REQUIRE(contains(err, "reason=multiple_cycles"));
        MB_REQUIRE(contains(err, "rim_reason=multiple_cycles"));
        MB_REQUIRE(contains(err, "disks=8"));
        MB_REQUIRE(contains(err, "strips_valid=8"));
        MB_REQUIRE(contains(err, "nonmanifold_edges=0"));
        (void)MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
    }
}

void addStripPolyline(ZoneMap& mesh,
                      const std::vector<BoundaryPoint2D>& botRimXZ,
                      float yBot,
                      float yTop,
                      float tiltX,
                      float tiltZ,
                      unsigned code,
                      const std::vector<unsigned>& layers,
                      std::vector<std::uint32_t>* outFaces = nullptr) {
    MB_REQUIRE(botRimXZ.size() >= 2u);
    std::vector<unsigned> botVerts;
    std::vector<unsigned> topVerts;
    botVerts.reserve(botRimXZ.size());
    topVerts.reserve(botRimXZ.size());
    for (const BoundaryPoint2D& pt : botRimXZ) {
        botVerts.push_back(addVertex(mesh, {pt.x, yBot, pt.y}));
        topVerts.push_back(addVertex(mesh, {pt.x + tiltX, yTop, pt.y + tiltZ}));
    }
    for (std::size_t i = 0u; i + 1u < botRimXZ.size(); ++i) {
        addQuadByVerts(mesh, botVerts[i], botVerts[i + 1u], topVerts[i + 1u], topVerts[i], code,
                       layers, outFaces);
    }
}

void testCrossingTiltedStripsPublicApi() {
    // 1. Positive: four single-quad tilted strips arranged in a '#' layout with proper
    //    mid-segment XZ crossings at all 4 corners and staggered overlapping Y intervals.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        std::vector<std::uint32_t> terrainFaces;
        addTerrainRect(mesh, 0.f, 140.f, 0.f, 140.f, 0.f, 7u, {0u}, &terrainFaces);

        // South, East, North, West strips overhang past all 4 corners (20,20)-(120,120).
        addStripQuad(mesh, 0.f, 20.f, 140.f, 20.f, 10.f, 30.f, 0.f, 5.f, 2u, {1u});
        addStripQuad(mesh, 120.f, 0.f, 120.f, 140.f, 14.f, 34.f, -5.f, 0.f, 2u, {1u});
        addStripQuad(mesh, 140.f, 120.f, 0.f, 120.f, 12.f, 32.f, 0.f, -5.f, 2u, {1u});
        addStripQuad(mesh, 20.f, 140.f, 20.f, 0.f, 18.f, 38.f, 5.f, 0.f, 2u, {1u});

        const MeshBoundary boundary = pp::extractMeshBoundary(mesh);
        const std::vector<BoundaryPoint2D> expectedPoly = {
            {20.f, 20.f}, {120.f, 20.f}, {120.f, 120.f}, {20.f, 120.f},
        };
        requirePolygonEquals(boundary.polygon, expectedPoly, 1e-5);
        MB_REQUIRE(boundary.visibleFaces == terrainFaces);

        const BoundaryZonePolygon poly(boundary.polygon);
        MB_REQUIRE(poly.measureDistance({70.f, 70.f}).region == BoundaryRegion::Interior);
        MB_REQUIRE(poly.measureDistance({10.f, 70.f}).region == BoundaryRegion::Exterior);
        MB_REQUIRE(poly.measureDistance({130.f, 70.f}).region == BoundaryRegion::Exterior);
        MB_REQUIRE(poly.measureDistance({70.f, 10.f}).region == BoundaryRegion::Exterior);
        MB_REQUIRE(poly.measureDistance({70.f, 130.f}).region == BoundaryRegion::Exterior);
    }

    // 2. Positive: multi-segment oblique '#' enclosure mirroring S0-S3 in closure2061.md,
    //    including a bent south strip, outward-tilted oblique east strip, collinear interior
    //    west vertex, and a 2-segment north-west overhang spur tail.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        std::vector<std::uint32_t> terrainFaces;
        addTerrainRect(mesh, 0.f, 200.f, 0.f, 200.f, 0.f, 7u, {0u}, &terrainFaces);

        // S0 (South, 2 quads): crosses S2 at (28, 36) and S1 at (172, 36).
        addStripPolyline(mesh, {{10.f, 39.f}, {100.f, 24.f}, {190.f, 39.f}}, 10.f, 30.f, 0.f, 5.f,
                         2u, {1u});
        // S1 (East, 1 oblique quad, outward tilt): crosses S0 at (172, 36) and S3 at (160, 156).
        addStripPolyline(mesh, {{174.f, 16.f}, {158.f, 176.f}}, 14.f, 34.f, 5.f, 0.f, 2u, {1u});
        // S2 (West, 2 collinear quads along X=28): crosses S0 at (28, 36) and S3 at (28, 162).
        addStripPolyline(mesh, {{28.f, 10.f}, {28.f, 100.f}, {28.f, 190.f}}, 18.f, 38.f, 5.f, 0.f,
                         2u, {1u});
        // S3 (North, 2 quads with 2-segment west overhang tail): crosses S2 at (28, 162) and S1 at
        // (160, 156).
        addStripPolyline(mesh, {{0.f, 158.f}, {6.f, 163.f}, {182.f, 155.f}}, 12.f, 32.f, 0.f, -5.f,
                         2u, {1u});

        const MeshBoundary boundary = pp::extractMeshBoundary(mesh);
        const std::vector<BoundaryPoint2D> expectedPoly = {
            {28.f, 36.f}, {100.f, 24.f}, {172.f, 36.f}, {160.f, 156.f}, {28.f, 162.f},
        };
        requirePolygonEquals(boundary.polygon, expectedPoly, 1e-5);
        MB_REQUIRE(boundary.visibleFaces == terrainFaces);

        const BoundaryZonePolygon poly(boundary.polygon);
        MB_REQUIRE(poly.measureDistance({100.f, 100.f}).region == BoundaryRegion::Interior);
        // Exterior terrain skirt and peeled overhang spur tips must lie outside the enclosure.
        MB_REQUIRE(poly.measureDistance({10.f, 39.f}).region == BoundaryRegion::Exterior);
        MB_REQUIRE(poly.measureDistance({0.f, 158.f}).region == BoundaryRegion::Exterior);
        MB_REQUIRE(poly.measureDistance({28.f, 10.f}).region == BoundaryRegion::Exterior);
        MB_REQUIRE(poly.measureDistance({174.f, 16.f}).region == BoundaryRegion::Exterior);
        MB_REQUIRE(poly.measureDistance({10.f, 100.f}).region == BoundaryRegion::Exterior);
        MB_REQUIRE(poly.measureDistance({185.f, 100.f}).region == BoundaryRegion::Exterior);
    }

    // 3. Negative: identical '#' XZ layout as case 2, but West strip S2 sits in a disjoint Y
    //    range [300, 320] (non-overlapping with S0 [10, 30] and S3 [12, 32]); must reject.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(mesh, 0.f, 200.f, 0.f, 200.f, 0.f, 7u, {0u});

        addStripPolyline(mesh, {{10.f, 39.f}, {100.f, 24.f}, {190.f, 39.f}}, 10.f, 30.f, 0.f, 5.f,
                         2u, {1u});
        addStripPolyline(mesh, {{174.f, 16.f}, {158.f, 176.f}}, 14.f, 34.f, 5.f, 0.f, 2u, {1u});
        addStripPolyline(mesh, {{28.f, 10.f}, {28.f, 100.f}, {28.f, 190.f}}, 300.f, 320.f, 5.f,
                         0.f, 2u, {1u});
        addStripPolyline(mesh, {{0.f, 158.f}, {6.f, 163.f}, {182.f, 155.f}}, 12.f, 32.f, 0.f, -5.f,
                         2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
        MB_REQUIRE(!err.empty());
    }

    // 4. Negative: alternating Y-disjoint crossing strips (South/North in [10, 25], East/West in
    //    [30, 45]; 5-unit vertical gap at all 4 XZ crossings); must reject.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(mesh, 0.f, 140.f, 0.f, 140.f, 0.f, 7u, {0u});

        addStripQuad(mesh, 0.f, 20.f, 140.f, 20.f, 10.f, 25.f, 0.f, 3.5f, 2u, {1u});
        addStripQuad(mesh, 120.f, 0.f, 120.f, 140.f, 30.f, 45.f, -3.5f, 0.f, 2u, {1u});
        addStripQuad(mesh, 140.f, 120.f, 0.f, 120.f, 10.f, 25.f, 0.f, -3.5f, 2u, {1u});
        addStripQuad(mesh, 20.f, 140.f, 20.f, 0.f, 30.f, 45.f, 3.5f, 0.f, 2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
        MB_REQUIRE(!err.empty());
    }

    // 5. Negative: 3 corners properly cross with overlapping Y, but West strip S2 stops short at
    //    Z=150 leaving a real open gap at NW on both bottom and top rims; must not bridge gap.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(mesh, 0.f, 200.f, 0.f, 200.f, 0.f, 7u, {0u});

        addStripPolyline(mesh, {{10.f, 39.f}, {100.f, 24.f}, {190.f, 39.f}}, 10.f, 30.f, 0.f, 5.f,
                         2u, {1u});
        addStripPolyline(mesh, {{174.f, 16.f}, {158.f, 176.f}}, 14.f, 34.f, 5.f, 0.f, 2u, {1u});
        addStripPolyline(mesh, {{28.f, 10.f}, {28.f, 100.f}, {28.f, 150.f}}, 18.f, 38.f, 5.f, 0.f,
                         2u, {1u});
        addStripPolyline(mesh, {{0.f, 158.f}, {6.f, 163.f}, {182.f, 155.f}}, 12.f, 32.f, 0.f, -5.f,
                         2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
        MB_REQUIRE(!err.empty());
    }

    // 6. Negative: four tilted strips with overlapping Y but open corner gaps at all 4 corners
    //    (non-crossing on both bottom and top rims); must reject without fabricating connectors.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(mesh, 0.f, 140.f, 0.f, 140.f, 0.f, 7u, {0u});

        addStripQuad(mesh, 35.f, 20.f, 105.f, 20.f, 10.f, 30.f, 0.f, 5.f, 2u, {1u});
        addStripQuad(mesh, 120.f, 35.f, 120.f, 105.f, 14.f, 34.f, -5.f, 0.f, 2u, {1u});
        addStripQuad(mesh, 105.f, 120.f, 35.f, 120.f, 12.f, 32.f, 0.f, -5.f, 2u, {1u});
        addStripQuad(mesh, 20.f, 105.f, 20.f, 35.f, 18.f, 38.f, 5.f, 0.f, 2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
        MB_REQUIRE(!err.empty());
    }

    // 7. Negative (ambiguous): closed '#' crossing enclosure plus a 5th tilted divider strip
    //    crossing South and North walls internally with overlapping Y; must reject.
    {
        ZoneMap mesh = makeEmptyZoneMap();
        mesh.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addTerrainRect(mesh, 0.f, 140.f, 0.f, 140.f, 0.f, 7u, {0u});

        addStripQuad(mesh, 0.f, 20.f, 140.f, 20.f, 10.f, 30.f, 0.f, 5.f, 2u, {1u});
        addStripQuad(mesh, 120.f, 0.f, 120.f, 140.f, 14.f, 34.f, -5.f, 0.f, 2u, {1u});
        addStripQuad(mesh, 140.f, 120.f, 0.f, 120.f, 12.f, 32.f, 0.f, -5.f, 2u, {1u});
        addStripQuad(mesh, 20.f, 140.f, 20.f, 0.f, 18.f, 38.f, 5.f, 0.f, 2u, {1u});
        // Interior divider crossing South at (70, 20) and North at (70, 120).
        addStripQuad(mesh, 70.f, 0.f, 70.f, 140.f, 15.f, 35.f, 5.f, 0.f, 2u, {1u});

        const std::string err = MB_REQUIRE_THROWS(pp::extractMeshBoundary(mesh));
        MB_REQUIRE(!err.empty());
    }
}

} // namespace

int main() {
    try {
        testBadAndDegenerateInputs();
        testPass1UprightVerticalLoop();
        testOpenStripsRejectedNoFabrication();
        testClosedMetadataGeometry();
        testAmbiguousAndNonManifoldCases();
        testCrossingTiltedStripsPublicApi();
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
    return 0;
}
