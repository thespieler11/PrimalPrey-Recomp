#include "core/zone_walk.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;

// Compile-time C++17 API contract checks.
static_assert(std::is_aggregate_v<pp::ZoneWalkTriangle>, "ZoneWalkTriangle must be an aggregate");
static_assert(std::is_aggregate_v<pp::ZoneWalkSample>, "ZoneWalkSample must be an aggregate");
static_assert(std::is_aggregate_v<pp::ZoneWalkSamplerOptions>,
              "ZoneWalkSamplerOptions must be an aggregate");
static_assert(std::is_aggregate_v<pp::ZoneWalkStats>, "ZoneWalkStats must be an aggregate");
static_assert(std::is_aggregate_v<pp::ZonePlayerStartInfo>,
              "ZonePlayerStartInfo must be an aggregate");
static_assert(std::is_aggregate_v<pp::ZoneWalkOptions>, "ZoneWalkOptions must be an aggregate");
static_assert(std::is_aggregate_v<pp::ZoneWalkFrame>, "ZoneWalkFrame must be an aggregate");
static_assert(std::is_invocable_r_v<pp::GroundSample, const pp::ZoneWalkSampler&, float, float>,
              "ZoneWalkSampler must satisfy ground_walk.hpp Sampler contract");

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void requireCheck(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("zone_walk test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("zone_walk near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tol));
    }
}

template <typename Fn>
void requireThrowsCheck(Fn&& fn, const char* expr, int line) {
    bool threw = false;
    try {
        fn();
    } catch (const std::exception&) {
        threw = true;
    }
    if (!threw) {
        throw std::runtime_error("zone_walk expected exception at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

#define ZW_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define ZW_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)
#define ZW_REQUIRE_THROWS(expr) requireThrowsCheck([&]() { (void)(expr); }, #expr, __LINE__)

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

pp::ZoneMap makeBaseZoneMap(float startX = 10.0f,
                            float startZ = 10.0f,
                            float storedY = 99.0f,
                            float startYawRad = 0.0f) {
    Bytes b;
    // Header: SMAP 02 02, 1x1 grid, scale 16.0, zero origin, 14 opaque bytes, 0 tags.
    b.raw("SMAP", 4u);
    b.u16(0x0202u);
    b.u32(1u);
    b.u32(1u);
    b.f32(16.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.zeros(14u);
    b.u32(0u);

    // Section 5: single PlayerStart actor (file order: x, z, y, fields[0..2], 29-byte tail).
    b.u16(5u);
    b.u32(66u);
    b.u32(1u);
    b.str("PlayerStart");
    b.f32(startX);
    b.f32(startZ);
    b.f32(storedY);
    b.f32(0.0f);
    b.f32(startYawRad); // ZoneMap::playerStarts reads fields[1] * toDegrees
    b.f32(0.0f);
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
    b.u32(4u);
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
    b.u32(0u);
    b.u32(0u);

    b.u16(23u);
    b.u32(4u);
    b.u32(0u);

    // Trailer byte.
    b.u8(2u);

    pp::Reader reader(b.data);
    return pp::ZoneMap(reader);
}

unsigned addVertex(pp::ZoneMap& map, pp::Point p) {
    const auto idx = static_cast<unsigned>(map.vertices.size());
    map.vertices.push_back(pp::ZoneMap::Vertex{p, {0.0f, 0.0f, 0.0f}});
    return idx;
}

unsigned addTriangle(pp::ZoneMap& map,
                     unsigned v0,
                     unsigned v1,
                     unsigned v2,
                     unsigned code,
                     std::vector<unsigned> layers) {
    const auto idx = static_cast<unsigned>(map.triangles.size());
    pp::ZoneMap::Triangle tri{};
    tri.code = code;
    tri.vertices = {v0, v1, v2};
    tri.firstLayer = map.layerAttributes.size();
    tri.layers = std::move(layers);
    for (std::size_t i = 0u; i < tri.layers.size(); ++i) {
        map.layerAttributes.push_back(pp::ZoneMap::LayerAttributes{});
    }
    map.triangles.push_back(std::move(tri));
    return idx;
}

void addQuad(pp::ZoneMap& map,
             pp::Point p00,
             pp::Point p10,
             pp::Point p11,
             pp::Point p01,
             unsigned code,
             const std::vector<unsigned>& layers,
             bool flipSecondWinding = false) {
    const unsigned v00 = addVertex(map, p00);
    const unsigned v10 = addVertex(map, p10);
    const unsigned v11 = addVertex(map, p11);
    const unsigned v01 = addVertex(map, p01);
    addTriangle(map, v00, v10, v11, code, layers);
    if (flipSecondWinding) {
        addTriangle(map, v00, v01, v11, code, layers);
    } else {
        addTriangle(map, v00, v11, v01, code, layers);
    }
}

void addVerticalWallQuad(pp::ZoneMap& map,
                         float x0,
                         float z0,
                         float x1,
                         float z1,
                         float yBottom,
                         float yTop,
                         unsigned code,
                         const std::vector<unsigned>& layers) {
    addQuad(map,
            pp::Point{x0, yBottom, z0},
            pp::Point{x1, yBottom, z1},
            pp::Point{x1, yTop, z1},
            pp::Point{x0, yTop, z0},
            code,
            layers);
}

void requireValidCameraPoseAndMatrices(const pp::CameraPose& pose, const pp::FlyPose& fly) {
    ZW_REQUIRE(std::isfinite(pose.eye.x) && std::isfinite(pose.eye.y) && std::isfinite(pose.eye.z));
    ZW_REQUIRE(std::isfinite(pose.lookDirection.x) && std::isfinite(pose.lookDirection.y) &&
               std::isfinite(pose.lookDirection.z));
    ZW_REQUIRE_NEAR(pose.eye.x, fly.x, 1e-6);
    ZW_REQUIRE_NEAR(pose.eye.y, fly.y, 1e-6);
    ZW_REQUIRE_NEAR(pose.eye.z, fly.z, 1e-6);

    pp::PerspectiveParams persp{};
    persp.verticalFovRadians = static_cast<float>(60.0 * kDegToRad);
    persp.aspectRatio = 16.0f / 9.0f;
    persp.nearPlane = 0.1f;
    persp.farPlane = 500.0f;
    persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    const pp::CameraMatrices mats = pp::buildCameraMatrices(pose, persp);
    const pp::Point ahead{
        pose.eye.x + 10.0f * mats.basis.forward.x,
        pose.eye.y + 10.0f * mats.basis.forward.y,
        pose.eye.z + 10.0f * mats.basis.forward.z,
    };
    const pp::ClipPoint clip = pp::transformToClip(ahead, mats.viewProjection);
    ZW_REQUIRE(pp::isInsideClipVolume(clip));
    const pp::Point ndc = pp::perspectiveDivide(clip);
    ZW_REQUIRE_NEAR(ndc.x, 0.0, 1e-4);
    ZW_REQUIRE_NEAR(ndc.y, 0.0, 1e-4);
    ZW_REQUIRE(ndc.z > 0.0f && ndc.z < 1.0f);
}

// ---------------------------------------------------------------------------
// 1. Synthetic Tests: Terrain, Slopes, Water, Winding, PlayerStart & Session
// ---------------------------------------------------------------------------

void testSyntheticTerrainSlopesAndWater() {
    // Zone layout in [0, 80] x [0, 60]:
    //   x in [0, 80], z in [0, 20]:  flat plateau y = 2.0 (PlayerStart at (10, 10), yaw = +45 deg, storedY = 99)
    //   x in [0, 40], z in [20, 40]: gentle 20 deg uphill ramp (+Z) from y = 2.0 to y = 2.0 + 20*tan(20 deg)
    //   x in [40, 80], z in [20, 40]: steep 60 deg uphill cliff (+Z) from y = 2.0 to y = 2.0 + 20*tan(60 deg)
    //   x in [0, 40], z in [40, 60]: gentle downward beach into lakebed (y from top down to -2.0) under waterY = 0.0
    //   x in [40, 80], z in [40, 60]: water-only sheet at y = 1.0 (no underlying terrain)
    // Plus 4 disconnected transparent non-rendered wall strips (code=0x02) that must be excluded.
    const float startYaw = static_cast<float>(45.0 * kDegToRad);
    pp::ZoneMap map = makeBaseZoneMap(10.0f, 10.0f, 99.0f, startYaw);
    map.textures = {
        "GroundTexture-grass--24-0",
        "GroundTexture-water--24-0",
        "GroundTexture-transparent--24-0",
    };

    const float gentleSlope = static_cast<float>(std::tan(20.0 * kDegToRad));
    const float steepSlope = static_cast<float>(std::tan(60.0 * kDegToRad));
    const float gentleTopY = 2.0f + 20.0f * gentleSlope;
    const float steepTopY = 2.0f + 20.0f * steepSlope;

    // Flat plateau (intentionally mixed CW/CCW winding to verify upward normal normalization).
    addQuad(map, {0.0f, 2.0f, 0.0f}, {40.0f, 2.0f, 0.0f}, {40.0f, 2.0f, 20.0f}, {0.0f, 2.0f, 20.0f},
            0x07u, {0u}, true);
    addQuad(map, {40.0f, 2.0f, 0.0f}, {80.0f, 2.0f, 0.0f}, {80.0f, 2.0f, 20.0f}, {40.0f, 2.0f, 20.0f},
            0x07u, {0u}, false);

    // Gentle 20 deg ramp on left half [0, 40] x [20, 40].
    addQuad(map, {0.0f, 2.0f, 20.0f}, {40.0f, 2.0f, 20.0f},
            {40.0f, gentleTopY, 40.0f}, {0.0f, gentleTopY, 40.0f}, 0x07u, {0u}, true);

    // Steep 60 deg cliff on right half [40, 80] x [20, 40].
    addQuad(map, {40.0f, 2.0f, 20.0f}, {80.0f, 2.0f, 20.0f},
            {80.0f, steepTopY, 40.0f}, {40.0f, steepTopY, 40.0f}, 0x07u, {0u}, false);

    // Sloped beach + lakebed on [0, 40] x [40, 60]: descends from y=+2.0 at z=40 to y=-2.0 at z=60
    // (slope ~11.3 deg; crosses waterY=0.0 shoreline at z=50).
    addQuad(map, {0.0f, 2.0f, 40.0f}, {40.0f, 2.0f, 40.0f},
            {40.0f, -2.0f, 60.0f}, {0.0f, -2.0f, 60.0f}, 0x07u, {0u}, false);

    // Water sheet over beach/lakebed [0, 40] x [40, 60] at waterY = 0.0.
    addQuad(map, {0.0f, 0.0f, 40.0f}, {40.0f, 0.0f, 40.0f},
            {40.0f, 0.0f, 60.0f}, {0.0f, 0.0f, 60.0f}, 0x43u, {1u}, false);

    // Water-only deep pool [40, 80] x [40, 60] at waterY = 1.0 (no terrain underneath).
    addQuad(map, {40.0f, 1.0f, 40.0f}, {80.0f, 1.0f, 40.0f},
            {80.0f, 1.0f, 60.0f}, {40.0f, 1.0f, 60.0f}, 0x43u, {1u}, false);

    // Disconnected non-rendered transparent perimeter wall strips (must be ignored by sampler).
    addVerticalWallQuad(map, 5.0f, 0.0f, 25.0f, 0.0f, 0.0f, 20.0f, 0x02u, {2u});
    addVerticalWallQuad(map, 80.0f, 5.0f, 80.0f, 25.0f, 0.0f, 20.0f, 0x02u, {2u});

    pp::ZoneWalkOptions opts{};
    opts.sampler.boundaryMode = pp::ZoneWalkBoundaryMode::Explicit;
    opts.sampler.explicitBoundaryPolygon = {
        {0.0f, 0.0f}, {80.0f, 0.0f}, {80.0f, 60.0f}, {0.0f, 60.0f},
    };
    opts.sampler.boundaryMargin = 0.0f;
    opts.controller.ground.walkSpeed = 5.0f;
    opts.controller.ground.maxSlopeRadians = static_cast<float>(45.0 * kDegToRad);
    opts.controller.ground.maxWaterDepth = 0.0f;

    pp::ZoneWalkSession session = pp::ZoneWalkSession::create(map, opts);
    const pp::ZoneWalkSampler& sampler = session.sampler();

    ZW_REQUIRE(sampler.terrainTriangleCount() == 10u);
    ZW_REQUIRE(sampler.waterTriangleCount() == 4u);
    ZW_REQUIRE(sampler.stats().excludedTriangleCount == 4u);
    ZW_REQUIRE(sampler.hasBoundaryPolygon());
    ZW_REQUIRE(sampler.boundarySource() == pp::ZoneWalkBoundarySource::Explicit);

    // 1. PlayerStart resolution & placement ignores storedActorY (99.0) and snaps to groundY (2.0).
    ZW_REQUIRE(session.isGrounded());
    ZW_REQUIRE(session.initialPlacementReason() == pp::GroundRejectReason::None);
    ZW_REQUIRE(session.playerStart().found && session.playerStart().fromActor);
    ZW_REQUIRE_NEAR(session.playerStart().storedActorY, 99.0, 1e-5);
    ZW_REQUIRE_NEAR(session.footPosition().x, 10.0, 1e-5);
    ZW_REQUIRE_NEAR(session.footPosition().y, 2.0, 1e-5);
    ZW_REQUIRE_NEAR(session.footPosition().z, 10.0, 1e-5);
    ZW_REQUIRE_NEAR(session.eyePosition().y, 2.0 + pp::kDefaultStandEyeHeight, 1e-5);
    ZW_REQUIRE_NEAR(session.controller().yaw(), startYaw, 1e-5);

    const pp::ZoneWalkFrame initialFrame = session.currentFrame();
    requireValidCameraPoseAndMatrices(initialFrame.cameraPose, initialFrame.flyPose);
    ZW_REQUIRE_NEAR(initialFrame.groundNormal.y, 1.0, 1e-5);
    ZW_REQUIRE_NEAR(initialFrame.groundSlopeRadians, 0.0, 1e-5);
    ZW_REQUIRE_NEAR(initialFrame.signedBoundaryDistance, 10.0, 1e-4);

    // 2. Sampling accuracy: gentle ramp, steep cliff, dry beach, wet lakebed, water-only.
    {
        const pp::ZoneWalkSample sGentle = sampler.sampleDetailed(20.0f, 30.0f);
        ZW_REQUIRE(sGentle.ground.valid && sGentle.hasTerrain && !sGentle.hasWaterFace);
        ZW_REQUIRE_NEAR(sGentle.ground.groundY, 2.0 + 10.0 * gentleSlope, 1e-4);
        ZW_REQUIRE_NEAR(sGentle.slopeRadians, 20.0 * kDegToRad, 1e-4);
        ZW_REQUIRE(sGentle.ground.hasNormal && sGentle.ground.normal.y > 0.9f);

        const pp::ZoneWalkSample sSteep = sampler.sampleDetailed(60.0f, 30.0f);
        ZW_REQUIRE(sSteep.ground.valid && sSteep.hasTerrain);
        ZW_REQUIRE_NEAR(sSteep.ground.groundY, 2.0 + 10.0 * steepSlope, 1e-4);
        ZW_REQUIRE_NEAR(sSteep.slopeRadians, 60.0 * kDegToRad, 1e-4);

        // Dry beach at z=45 (y = +1.0, waterY = 0.0 -> waterDepth = 0).
        const pp::ZoneWalkSample sDryBeach = sampler.sampleDetailed(20.0f, 45.0f);
        ZW_REQUIRE(sDryBeach.ground.valid && sDryBeach.hasTerrain && sDryBeach.hasWaterFace);
        ZW_REQUIRE_NEAR(sDryBeach.ground.groundY, 1.0, 1e-4);
        ZW_REQUIRE_NEAR(sDryBeach.ground.waterY, 0.0, 1e-4);
        ZW_REQUIRE_NEAR(sDryBeach.waterDepth, 0.0, 1e-5);

        // Submerged lakebed at z=55 (y = -1.0, waterY = 0.0 -> waterDepth = 1.0).
        const pp::ZoneWalkSample sWetLake = sampler.sampleDetailed(20.0f, 55.0f);
        ZW_REQUIRE(sWetLake.ground.valid && !sWetLake.ground.waterOnly && sWetLake.hasWaterFace);
        ZW_REQUIRE_NEAR(sWetLake.ground.groundY, -1.0, 1e-4);
        ZW_REQUIRE_NEAR(sWetLake.waterDepth, 1.0, 1e-4);

        // Water-only pool at (60, 50) (no terrain under water).
        const pp::ZoneWalkSample sWaterOnly = sampler.sampleDetailed(60.0f, 50.0f);
        ZW_REQUIRE(sWaterOnly.ground.valid && sWaterOnly.ground.waterOnly && sWaterOnly.hasWaterFace);
        ZW_REQUIRE(!sWaterOnly.hasTerrain);
        ZW_REQUIRE_NEAR(sWaterOnly.ground.waterY, 1.0, 1e-4);
    }

    // 3. Direct compatibility with pp::placeGroundWalk / pp::stepGroundWalk and WalkController.
    {
        pp::GroundWalkState directState{};
        directState.x = 20.0f;
        directState.z = 18.0f;
        const pp::GroundWalkConfig directCfg = pp::makeZoneGroundWalkConfig(sampler);
        ZW_REQUIRE(pp::placeGroundWalk(directState, sampler, directCfg) ==
                   pp::GroundRejectReason::None);
        ZW_REQUIRE_NEAR(directState.groundY, 2.0, 1e-5);

        pp::GroundWalkInput fwd{};
        fwd.forward = 1.0f;
        for (int i = 0; i < 20; ++i) {
            const pp::GroundStepResult stepRes =
                pp::stepGroundWalk(directState, fwd, 0.1f, sampler, directCfg);
            ZW_REQUIRE(stepRes.moved && !stepRes.blocked);
        }
        // Moved +10.0 along +Z from z=18 to z=28 (8 units up the 20 deg ramp).
        ZW_REQUIRE_NEAR(directState.z, 28.0, 1e-4);
        ZW_REQUIRE_NEAR(directState.groundY, 2.0 + 8.0 * gentleSlope, 1e-4);
        ZW_REQUIRE_NEAR(directState.eyeY, directState.groundY + directState.eyeOffset, 1e-5);
    }

    // 4. Walk into steep 60 deg cliff -> rejected with SteepSlope.
    {
        ZW_REQUIRE(session.placeAt(60.0f, 18.0f, 0.0f, 0.0f) == pp::GroundRejectReason::None);
        pp::input::WalkKeyboardInput kb{};
        kb.forward = true;
        bool hitSteep = false;
        for (int i = 0; i < 20; ++i) {
            const pp::ZoneWalkFrame frame = session.step(kb, 0.05f);
            requireValidCameraPoseAndMatrices(frame.cameraPose, frame.flyPose);
            if (frame.walk.step.blocked) {
                ZW_REQUIRE(!frame.blockedByBoundary);
                ZW_REQUIRE(frame.rejectReason == pp::GroundRejectReason::SteepSlope);
                hitSteep = true;
                break;
            }
        }
        ZW_REQUIRE(hitSteep);
        ZW_REQUIRE(session.footPosition().z <= 20.0f + 1e-4f);
        ZW_REQUIRE(session.placeAt(60.0f, 30.0f, 0.0f, 0.0f) ==
                   pp::GroundRejectReason::SteepSlope);
    }

    // 5. Walk from dry beach into lake -> blocked at shoreline (z=50) with Water, then wading test.
    {
        ZW_REQUIRE(session.placeAt(20.0f, 44.0f, 0.0f, 0.0f) == pp::GroundRejectReason::None);
        pp::input::WalkControllerInput pad{};
        pad.connected = true;
        pad.leftStick = pp::input::Vec{0.0f, 1.0f};
        bool hitWater = false;
        for (int i = 0; i < 40; ++i) {
            const pp::ZoneWalkFrame frame = session.step(pad, 0.05f);
            if (frame.walk.step.blocked) {
                ZW_REQUIRE(!frame.blockedByBoundary);
                ZW_REQUIRE(frame.rejectReason == pp::GroundRejectReason::Water);
                hitWater = true;
                break;
            }
        }
        ZW_REQUIRE(hitWater);
        ZW_REQUIRE(session.footPosition().z >= 49.5f && session.footPosition().z <= 50.0f + 1e-4f);

        // Allow wading up to depth 0.6 (beach depth = 0.2 * (z - 50), so stops near z = 53.0).
        auto wadeCfg = session.controller().config();
        wadeCfg.ground.maxWaterDepth = 0.6f;
        session.setControllerConfig(wadeCfg);
        bool hitDeepWater = false;
        for (int i = 0; i < 40; ++i) {
            const pp::ZoneWalkFrame frame = session.step(pad, 0.05f);
            if (frame.walk.step.blocked) {
                ZW_REQUIRE(frame.rejectReason == pp::GroundRejectReason::Water);
                hitDeepWater = true;
                break;
            }
        }
        ZW_REQUIRE(hitDeepWater);
        ZW_REQUIRE(session.footPosition().z > 52.0f && session.footPosition().z <= 53.0f + 1e-4f);

        // Water-only pool always rejects with Water even with maxWaterDepth > 0.
        ZW_REQUIRE(session.placeAt(60.0f, 50.0f, 0.0f, 0.0f) == pp::GroundRejectReason::Water);
    }

    // 6. Crouch, sprint, stepGround, and globalTriangleCellThreshold parity.
    {
        ZW_REQUIRE(session.placeAt(10.0f, 10.0f, 0.0f, 0.0f) == pp::GroundRejectReason::None);
        pp::GroundWalkInput sprintIn{};
        sprintIn.forward = 1.0f;
        sprintIn.sprint = true;
        const pp::ZoneWalkFrame sprintFrame = session.stepGround(sprintIn, 0.1f);
        ZW_REQUIRE(sprintFrame.walk.step.moved && !sprintFrame.walk.step.blocked);
        ZW_REQUIRE_NEAR(sprintFrame.walk.step.speedApplied,
                        5.0 * static_cast<double>(pp::kDefaultGroundSprintMultiplier),
                        1e-4);

        pp::input::WalkKeyboardInput crouchIn{};
        crouchIn.forward = true;
        crouchIn.crouch = true;
        const pp::ZoneWalkFrame crouchFrame = session.step(crouchIn, 0.1f);
        ZW_REQUIRE(crouchFrame.walk.step.moved);
        ZW_REQUIRE(session.eyePosition().y < session.footPosition().y + pp::kDefaultStandEyeHeight);

        // Rebuild with globalTriangleCellThreshold = 1 so every triangle goes through global list.
        pp::ZoneWalkSamplerOptions globalOpts = opts.sampler;
        globalOpts.globalTriangleCellThreshold = 1u;
        const pp::ZoneWalkSampler globalSampler = pp::ZoneWalkSampler::build(map, globalOpts);
        ZW_REQUIRE(globalSampler.stats().globalTriangleCount > 0u);
        for (float px : {10.0f, 20.0f, 60.0f}) {
            for (float pz : {10.0f, 30.0f, 45.0f, 55.0f}) {
                const pp::ZoneWalkSample a = sampler.sampleDetailed(px, pz);
                const pp::ZoneWalkSample b = globalSampler.sampleDetailed(px, pz);
                ZW_REQUIRE(a.ground.valid == b.ground.valid);
                ZW_REQUIRE(a.hasTerrain == b.hasTerrain);
                ZW_REQUIRE(a.hasWaterFace == b.hasWaterFace);
                ZW_REQUIRE_NEAR(a.ground.groundY, b.ground.groundY, 1e-6);
                ZW_REQUIRE_NEAR(a.ground.waterY, b.ground.waterY, 1e-6);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// 2. Synthetic Tests: Real Boundary Polygons (Concave, Rotated, Open-Strip, Flat)
// ---------------------------------------------------------------------------

void testSyntheticBoundaryPolygonsAndMargins() {
    // A. L-shaped concave closed vertical wall loop (MeshWallLoop) + margin + diagonal slide.
    //    Polygon: (0,0) -> (100,0) -> (100,50) -> (50,50) -> (50,100) -> (0,100).
    //    Notch [50,100] x [50,100] is INSIDE the AABB [0,100]x[0,100] but OUTSIDE the polygon!
    {
        pp::ZoneMap map = makeBaseZoneMap(25.0f, 25.0f, 10.0f, 0.0f);
        // Cover full AABB [0, 100] x [0, 100] with terrain so only the polygon blocks the notch!
        addQuad(map, {0.0f, 0.0f, 0.0f}, {100.0f, 0.0f, 0.0f},
                {100.0f, 0.0f, 100.0f}, {0.0f, 0.0f, 100.0f}, 0x07u, {});

        const std::array<pp::BoundaryPoint2D, 6> lPoly{{
            {0.0f, 0.0f}, {100.0f, 0.0f}, {100.0f, 50.0f},
            {50.0f, 50.0f}, {50.0f, 100.0f}, {0.0f, 100.0f},
        }};
        for (std::size_t i = 0u; i < lPoly.size(); ++i) {
            const auto& a = lPoly[i];
            const auto& b = lPoly[(i + 1u) % lPoly.size()];
            addVerticalWallQuad(map, a.x, a.y, b.x, b.y, 0.0f, 20.0f, 0x07u, {});
        }

        pp::ZoneWalkOptions opts{};
        opts.sampler.boundaryMode = pp::ZoneWalkBoundaryMode::Auto;
        opts.sampler.boundaryMargin = 2.0f;
        opts.controller.ground.allowAxisSlide = true;
        opts.controller.ground.walkSpeed = 10.0f;

        pp::ZoneWalkSession session = pp::ZoneWalkSession::create(map, opts);
        const pp::ZoneWalkSampler& sampler = session.sampler();
        ZW_REQUIRE(sampler.hasBoundaryPolygon());
        ZW_REQUIRE(sampler.boundarySource() == pp::ZoneWalkBoundarySource::MeshWallLoop);
        ZW_REQUIRE(session.isGrounded());

        // Inside-AABB exterior notch (75, 75) must be rejected as OutOfBounds, NOT valid terrain.
        ZW_REQUIRE(!sampler.isInsidePlayableBoundary(75.0f, 75.0f));
        ZW_REQUIRE(!sampler.sample(75.0f, 75.0f).valid);
        ZW_REQUIRE(session.placeAt(75.0f, 75.0f) == pp::GroundRejectReason::OutOfBounds);

        // Point inside polygon at distance 1.0 from edge (x=50, z=75 -> x=49, z=75) is inside margin 2.0.
        ZW_REQUIRE(!sampler.isInsidePlayableBoundary(49.0f, 75.0f));
        ZW_REQUIRE(session.placeAt(49.0f, 75.0f) == pp::GroundRejectReason::OutOfBounds);
        ZW_REQUIRE(sampler.isInsidePlayableBoundary(47.0f, 75.0f));

        // Walk diagonally (+X, +Z) from (45, 70) toward the concave notch wall x = 50 (margin at x = 48).
        // Must block on X with blockedByBoundary/OutOfBounds and slide along +Z!
        ZW_REQUIRE(session.placeAt(45.0f, 70.0f, 0.0f, 0.0f) == pp::GroundRejectReason::None);
        pp::input::WalkKeyboardInput diag{};
        diag.forward = true;
        diag.right = true;
        bool sawBoundarySlide = false;
        for (int i = 0; i < 30; ++i) {
            const pp::ZoneWalkFrame f = session.step(diag, 0.05f);
            ZW_REQUIRE(sampler.isInsidePlayableBoundary(f.footPosition.x, f.footPosition.z));
            ZW_REQUIRE(f.footPosition.x <= 48.0f + 1e-4f);
            if (f.blockedByBoundary && f.walk.step.slid) {
                ZW_REQUIRE(f.rejectReason == pp::GroundRejectReason::OutOfBounds);
                sawBoundarySlide = true;
            }
        }
        ZW_REQUIRE(sawBoundarySlide);
        ZW_REQUIRE(session.footPosition().z > 75.0f);
    }

    // B. Open wall strips (TerrainOutline fallback, mirroring real outdoor zones) + flat ySpan == 0.
    {
        pp::ZoneMap flatMap = makeBaseZoneMap(50.0f, 50.0f, 5.0f, 0.0f);
        flatMap.textures = {"GroundTexture-grass--24-0"};
        addQuad(flatMap, {0.0f, 0.0f, 0.0f}, {100.0f, 0.0f, 0.0f},
                {100.0f, 0.0f, 100.0f}, {0.0f, 0.0f, 100.0f}, 0x07u, {0u});

        const pp::ZoneWalkSampler flatSampler = pp::ZoneWalkSampler::build(flatMap);
        ZW_REQUIRE(flatSampler.hasBoundaryPolygon());
        ZW_REQUIRE(flatSampler.boundarySource() == pp::ZoneWalkBoundarySource::TerrainOutline);
        ZW_REQUIRE(flatSampler.sample(50.0f, 50.0f).valid);
        ZW_REQUIRE(!flatSampler.sample(105.0f, 50.0f).valid);

        // Open transparent strips with ySpan > 0 -> also resolves via TerrainOutline.
        pp::ZoneMap openMap = makeBaseZoneMap(50.0f, 50.0f, 5.0f, 0.0f);
        openMap.textures = {"GroundTexture-grass--24-0", "GroundTexture-transparent--24-0"};
        addQuad(openMap, {0.0f, 0.0f, 0.0f}, {100.0f, 0.0f, 0.0f},
                {100.0f, 0.0f, 100.0f}, {0.0f, 0.0f, 100.0f}, 0x07u, {0u});
        addVerticalWallQuad(openMap, 10.0f, 0.0f, 40.0f, 0.0f, 0.0f, 20.0f, 0x02u, {1u});
        addVerticalWallQuad(openMap, 100.0f, 10.0f, 100.0f, 40.0f, 0.0f, 20.0f, 0x02u, {1u});

        const pp::ZoneWalkSampler openSampler = pp::ZoneWalkSampler::build(openMap);
        ZW_REQUIRE(openSampler.hasBoundaryPolygon());
        ZW_REQUIRE(openSampler.boundarySource() == pp::ZoneWalkBoundarySource::TerrainOutline);
        ZW_REQUIRE(openSampler.terrainTriangleCount() == 2u);
        ZW_REQUIRE(openSampler.sample(50.0f, 50.0f).valid);
        ZW_REQUIRE(!openSampler.sample(-1.0f, 50.0f).valid);
    }

    // C. Rotated diamond Explicit polygon vs exact BoundaryZonePolygon parity + None mode.
    {
        pp::ZoneMap map = makeBaseZoneMap(0.0f, 0.0f, 0.0f, 0.0f);
        addQuad(map, {-30.0f, 1.0f, -30.0f}, {30.0f, 1.0f, -30.0f},
                {30.0f, 1.0f, 30.0f}, {-30.0f, 1.0f, 30.0f}, 0x07u, {});

        const std::vector<pp::BoundaryPoint2D> diamond{
            {0.0f, -20.0f}, {20.0f, 0.0f}, {0.0f, 20.0f}, {-20.0f, 0.0f},
        };
        const pp::BoundaryZonePolygon refPoly(diamond);

        pp::ZoneWalkSamplerOptions sOpts{};
        sOpts.boundaryMode = pp::ZoneWalkBoundaryMode::Explicit;
        sOpts.explicitBoundaryPolygon = diamond;
        sOpts.boundaryMargin = 1.0f;
        const pp::ZoneWalkSampler sampler = pp::ZoneWalkSampler::build(map, sOpts);

        const std::array<pp::BoundaryPoint2D, 8> probes{{
            {0.0f, 0.0f},
            {10.0f, 10.0f},   // exactly on edge
            {15.0f, 15.0f},   // inside AABB [-20,20]^2, outside diamond
            {9.2f, 9.2f},     // inside diamond, dist ~= 1.131 > margin=1.0 -> playable
            {9.5f, 9.5f},     // inside diamond, dist ~= 0.707 < margin=1.0 -> outside playable margin
            {0.0f, -19.0f},   // dist = 1.0/sqrt(2) < 1.0
            {-25.0f, 0.0f},   // outside AABB
            {-5.0f, 5.0f},    // well inside
        }};
        for (const auto& pt : probes) {
            const pp::BoundaryDistanceSample expected = refPoly.measureDistance(pt);
            const pp::BoundaryDistanceSample actual = sampler.measureBoundaryDistance(pt.x, pt.y);
            ZW_REQUIRE(actual.region == expected.region);
            ZW_REQUIRE_NEAR(actual.signedDistance, expected.signedDistance, 1e-4);
            ZW_REQUIRE_NEAR(actual.boundaryDistance, expected.boundaryDistance, 1e-4);
            const bool expectPlayable =
                (expected.region == pp::BoundaryRegion::Interior && expected.signedDistance >= 1.0f);
            ZW_REQUIRE(sampler.isInsidePlayableBoundary(pt.x, pt.y) == expectPlayable);
            ZW_REQUIRE(sampler.sample(pt.x, pt.y).valid == expectPlayable);
        }

        // None mode ignores polygon and allows walking anywhere on terrain.
        pp::ZoneWalkSamplerOptions noneOpts{};
        noneOpts.boundaryMode = pp::ZoneWalkBoundaryMode::None;
        const pp::ZoneWalkSampler noneSampler = pp::ZoneWalkSampler::build(map, noneOpts);
        ZW_REQUIRE(!noneSampler.hasBoundaryPolygon());
        ZW_REQUIRE(noneSampler.sample(25.0f, 25.0f).valid);
        ZW_REQUIRE(!noneSampler.sample(35.0f, 35.0f).valid);
    }
}

// ---------------------------------------------------------------------------
// 3. Synthetic Tests: Validation, Interior Terrain Hole, Multi-Start & Safety
// ---------------------------------------------------------------------------

void testSyntheticValidationAndEdgeCases() {
    // 1. Interior terrain hole vs boundary polygon rejection distinction.
    {
        pp::ZoneMap map = makeBaseZoneMap(10.0f, 10.0f, 0.0f, 0.0f);
        // Two separated strips leaving a hole in x in [20, 40] inside explicit [0, 60] x [0, 60].
        addQuad(map, {0.0f, 0.0f, 0.0f}, {20.0f, 0.0f, 0.0f},
                {20.0f, 0.0f, 60.0f}, {0.0f, 0.0f, 60.0f}, 0x07u, {});
        addQuad(map, {40.0f, 0.0f, 0.0f}, {60.0f, 0.0f, 0.0f},
                {60.0f, 0.0f, 60.0f}, {40.0f, 0.0f, 60.0f}, 0x07u, {});

        pp::ZoneWalkOptions opts{};
        opts.sampler.boundaryMode = pp::ZoneWalkBoundaryMode::Explicit;
        opts.sampler.explicitBoundaryPolygon = {
            {0.0f, 0.0f}, {60.0f, 0.0f}, {60.0f, 60.0f}, {0.0f, 60.0f},
        };
        pp::ZoneWalkSession session = pp::ZoneWalkSession::create(map, opts);
        ZW_REQUIRE(session.placeAt(18.0f, 30.0f, static_cast<float>(90.0 * kDegToRad), 0.0f) ==
                   pp::GroundRejectReason::None);

        // Walking +X into the interior hole at x=20 must report InvalidTerrain and blockedByBoundary=false.
        pp::input::WalkKeyboardInput fwd{};
        fwd.forward = true;
        bool hitHole = false;
        for (int i = 0; i < 20; ++i) {
            const pp::ZoneWalkFrame f = session.step(fwd, 0.05f);
            if (f.walk.step.blocked) {
                ZW_REQUIRE(!f.blockedByBoundary);
                ZW_REQUIRE(f.rejectReason == pp::GroundRejectReason::InvalidTerrain);
                hitHole = true;
                break;
            }
        }
        ZW_REQUIRE(hitHole);
        ZW_REQUIRE(session.placeAt(30.0f, 30.0f) == pp::GroundRejectReason::InvalidTerrain);
        ZW_REQUIRE(session.placeAt(-5.0f, 30.0f) == pp::GroundRejectReason::OutOfBounds);
    }

    // 2. Option & mesh error validation fails closed.
    {
        pp::ZoneMap emptyMap = makeBaseZoneMap();
        ZW_REQUIRE_THROWS(pp::ZoneWalkSampler::build(emptyMap));

        pp::ZoneWalkSamplerOptions noneOpts{};
        noneOpts.boundaryMode = pp::ZoneWalkBoundaryMode::None;
        const pp::ZoneWalkSampler emptyNone = pp::ZoneWalkSampler::build(emptyMap, noneOpts);
        ZW_REQUIRE(emptyNone.terrainTriangleCount() == 0u);
        ZW_REQUIRE(!emptyNone.sample(0.0f, 0.0f).valid);

        pp::ZoneWalkSamplerOptions badMode{};
        badMode.boundaryMode = static_cast<pp::ZoneWalkBoundaryMode>(99);
        ZW_REQUIRE_THROWS(pp::ZoneWalkSampler::build(emptyMap, badMode));

        pp::ZoneWalkSamplerOptions negMargin{};
        negMargin.boundaryMode = pp::ZoneWalkBoundaryMode::None;
        negMargin.boundaryMargin = -0.1f;
        ZW_REQUIRE_THROWS(pp::ZoneWalkSampler::build(emptyMap, negMargin));

        pp::ZoneWalkSamplerOptions nanMargin{};
        nanMargin.boundaryMode = pp::ZoneWalkBoundaryMode::None;
        nanMargin.boundaryMargin = std::numeric_limits<float>::quiet_NaN();
        ZW_REQUIRE_THROWS(pp::ZoneWalkSampler::build(emptyMap, nanMargin));

        pp::ZoneWalkSamplerOptions emptyExplicit{};
        emptyExplicit.boundaryMode = pp::ZoneWalkBoundaryMode::Explicit;
        ZW_REQUIRE_THROWS(pp::ZoneWalkSampler::build(emptyMap, emptyExplicit));

        // Out-of-range vertex index in triangle.
        pp::ZoneMap badTriMap = makeBaseZoneMap();
        badTriMap.vertices.push_back(pp::ZoneMap::Vertex{{0.0f, 0.0f, 0.0f}, {}});
        pp::ZoneMap::Triangle badTri{};
        badTri.vertices = {0u, 1u, 2u};
        badTriMap.triangles.push_back(badTri);
        ZW_REQUIRE_THROWS(pp::ZoneWalkSampler::build(badTriMap, noneOpts));

        // Non-finite vertex coordinate.
        pp::ZoneMap nanVertMap = makeBaseZoneMap();
        addQuad(nanVertMap, {0.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 0.0f},
                {10.0f, std::numeric_limits<float>::quiet_NaN(), 10.0f}, {0.0f, 0.0f, 10.0f},
                0x07u, {});
        ZW_REQUIRE_THROWS(pp::ZoneWalkSampler::build(nanVertMap, noneOpts));
    }

    // 3. Non-finite query safety, default session safety, and multiple PlayerStarts.
    {
        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();

        pp::ZoneWalkSession defaultSession{};
        ZW_REQUIRE(!defaultSession.isGrounded());
        ZW_REQUIRE(!defaultSession.sampler().sample(qnan, inf).valid);
        ZW_REQUIRE(!defaultSession.sampler().isInsidePlayableBoundary(qnan, 0.0f));
        const pp::ZoneWalkFrame f = defaultSession.step(pp::input::WalkKeyboardInput{}, 0.016f);
        ZW_REQUIRE(f.walk.step.blocked);
        requireValidCameraPoseAndMatrices(f.cameraPose, f.flyPose);

        pp::ZoneMap multiStart = makeBaseZoneMap(5.0f, 5.0f, 1.0f, 0.0f);
        multiStart.actors.push_back(pp::ZoneMap::Actor{
            "PlayerStart_Alt", {15.0f, 20.0f, 15.0f}, 0u, {0.0f, static_cast<float>(kPi * 0.5), 0.0f}});
        const pp::ZonePlayerStartInfo s0 = pp::resolveZonePlayerStart(multiStart, 0u);
        const pp::ZonePlayerStartInfo s1 = pp::resolveZonePlayerStart(multiStart, 1u);
        const pp::ZonePlayerStartInfo s2 = pp::resolveZonePlayerStart(multiStart, 2u);
        ZW_REQUIRE(s0.found && s0.x == 5.0f && s0.z == 5.0f);
        ZW_REQUIRE(s1.found && s1.x == 15.0f && s1.z == 15.0f &&
                   std::abs(static_cast<double>(s1.yawRadians) - kPi * 0.5) < 1e-4);
        ZW_REQUIRE(!s2.found);
    }
}

// ---------------------------------------------------------------------------
// 4. Scratch Outdoor Zone Corpus Verification (cretaceous13.zon / cretaceous24.zon)
// ---------------------------------------------------------------------------

void verifyOutdoorZoneWalk(const pp::fs::path& zonePath) {
    pp::Reader reader(zonePath);
    const pp::ZoneMap map(reader);

    const std::string fileName = zonePath.filename().string();
    const bool isKnownOutdoor =
        (fileName == "cretaceous13.zon" || fileName == "cretaceous24.zon");
    if (isKnownOutdoor) {
        ZW_REQUIRE(map.vertices.size() == 22598u && map.triangles.size() == 43806u);
    } else {
        ZW_REQUIRE(map.vertices.size() >= 3u && map.triangles.size() >= 1u);
    }

    constexpr float kCorpusBoundaryMargin = 0.5f;
    pp::ZoneWalkOptions opts{};
    opts.sampler.boundaryMode = pp::ZoneWalkBoundaryMode::Auto;
    opts.sampler.boundaryMargin = kCorpusBoundaryMargin;
    opts.controller.ground.walkSpeed = 5.0f;
    opts.controller.ground.maxSlopeRadians = pp::kDefaultGroundMaxSlopeRadians;
    opts.controller.ground.maxWaterDepth = 0.0f;
    opts.controller.ground.allowAxisSlide = true;

    pp::ZoneWalkSession session = pp::ZoneWalkSession::create(map, opts);
    const pp::ZoneWalkSampler& sampler = session.sampler();
    const pp::ZoneWalkStats& stats = sampler.stats();

    ZW_REQUIRE(stats.sourceTriangleCount == map.triangles.size());
    ZW_REQUIRE(stats.terrainTriangleCount > 10000u);
    ZW_REQUIRE(stats.waterTriangleCount > 10u);
    ZW_REQUIRE(stats.gridWidth >= 16u && stats.gridHeight >= 16u);
    ZW_REQUIRE(sampler.hasBoundaryPolygon());
    ZW_REQUIRE(sampler.boundaryPolygon() != nullptr);
    ZW_REQUIRE(sampler.boundaryPolygon()->vertices().size() >= 3u);

    // 1. PlayerStart grounding matches ZoneMap::surfaces(spawn.x, spawn.z) and lies inside boundary.
    ZW_REQUIRE(session.isGrounded());
    ZW_REQUIRE(session.initialPlacementReason() == pp::GroundRejectReason::None);
    ZW_REQUIRE(session.playerStart().found && session.playerStart().fromActor &&
               session.playerStart().actorIndex == 0u);

    const pp::Point rawSpawn = map.header.terrainStart();
    const auto spawnCrossings = map.surfaces(static_cast<double>(rawSpawn.x),
                                             static_cast<double>(rawSpawn.z));
    ZW_REQUIRE(spawnCrossings.size() == 1u && spawnCrossings[0].code == 0x07u);
    if (isKnownOutdoor) {
        ZW_REQUIRE(spawnCrossings[0].face == 12808u);
    }

    const pp::ZoneWalkFrame startFrame = session.currentFrame();
    ZW_REQUIRE_NEAR(startFrame.footPosition.x, rawSpawn.x, 1e-5);
    ZW_REQUIRE_NEAR(startFrame.footPosition.z, rawSpawn.z, 1e-5);
    ZW_REQUIRE_NEAR(startFrame.footPosition.y, spawnCrossings[0].y, 1e-4);
    ZW_REQUIRE_NEAR(session.eyePosition().y,
                    spawnCrossings[0].y + static_cast<double>(pp::kDefaultStandEyeHeight),
                    1e-4);
    ZW_REQUIRE(std::abs(static_cast<double>(rawSpawn.y) - spawnCrossings[0].y) > 1.0);
    ZW_REQUIRE(startFrame.terrainFace == spawnCrossings[0].face);
    ZW_REQUIRE(startFrame.boundaryRegion == pp::BoundaryRegion::Interior);
    ZW_REQUIRE(startFrame.signedBoundaryDistance >= kCorpusBoundaryMargin);
    requireValidCameraPoseAndMatrices(startFrame.cameraPose, startFrame.flyPose);

    // 2. Spatial sampler accuracy vs ZoneMap::surfaces across strided terrain & water triangles.
    const auto& indexedTris = sampler.triangles();
    const std::size_t stride = (std::max)(std::size_t{1u}, indexedTris.size() / 300u);
    std::size_t checkedTerrainPts = 0u;
    std::size_t checkedWaterPts = 0u;
    for (std::size_t i = 0u; i < indexedTris.size(); i += stride) {
        const pp::ZoneWalkTriangle& tri = indexedTris[i];
        const float qx = tri.centroid.x;
        const float qz = tri.centroid.z;
        const pp::ZoneWalkSample s = sampler.sampleRaw(qx, qz);
        const auto crossings = map.surfaces(static_cast<double>(qx), static_cast<double>(qz));

        bool refHasTerrain = false;
        double refTerrainY = -std::numeric_limits<double>::infinity();
        bool refHasWater = false;
        double refWaterY = -std::numeric_limits<double>::infinity();
        for (const auto& c : crossings) {
            if (!std::isfinite(c.y)) {
                continue;
            }
            if (c.code == 0x07u) {
                refHasTerrain = true;
                if (c.y > refTerrainY) {
                    refTerrainY = c.y;
                }
            } else if (c.code == 0x43u) {
                refHasWater = true;
                if (c.y > refWaterY) {
                    refWaterY = c.y;
                }
            }
        }

        if (refHasTerrain) {
            ZW_REQUIRE(s.hasTerrain && s.ground.valid);
            ZW_REQUIRE_NEAR(s.ground.groundY, refTerrainY, 1e-3);
            ZW_REQUIRE(s.ground.hasNormal && s.ground.normal.y > 0.0f);
            const double nLen = std::sqrt(
                static_cast<double>(s.ground.normal.x) * static_cast<double>(s.ground.normal.x) +
                static_cast<double>(s.ground.normal.y) * static_cast<double>(s.ground.normal.y) +
                static_cast<double>(s.ground.normal.z) * static_cast<double>(s.ground.normal.z));
            ZW_REQUIRE_NEAR(nLen, 1.0, 1e-4);
            ++checkedTerrainPts;
        }
        if (refHasWater) {
            ZW_REQUIRE(s.hasWaterFace && s.ground.hasWater);
            ZW_REQUIRE_NEAR(s.ground.waterY, refWaterY, 1e-3);
            ++checkedWaterPts;
        }

        // Exact boundary distance parity vs BoundaryZonePolygon.
        const pp::BoundaryDistanceSample exactDs =
            sampler.boundaryPolygon()->measureDistance(pp::BoundaryPoint2D{qx, qz});
        const pp::BoundaryDistanceSample fastDs = sampler.measureBoundaryDistance(qx, qz);
        ZW_REQUIRE(fastDs.region == exactDs.region);
        ZW_REQUIRE_NEAR(fastDs.signedDistance, exactDs.signedDistance, 1e-3);
    }
    ZW_REQUIRE(checkedTerrainPts >= 100u);
    // Ensure water parity is explicitly verified even if striding skipped narrow water bands.
    if (checkedWaterPts == 0u) {
        for (const pp::ZoneWalkTriangle& tri : indexedTris) {
            if (!tri.isWater) {
                continue;
            }
            const pp::ZoneWalkSample s = sampler.sampleRaw(tri.centroid.x, tri.centroid.z);
            const auto crossings = map.surfaces(
                static_cast<double>(tri.centroid.x), static_cast<double>(tri.centroid.z));
            bool refHasWater = false;
            double refWaterY = -std::numeric_limits<double>::infinity();
            for (const auto& c : crossings) {
                if (c.code == 0x43u && std::isfinite(c.y) && c.y > refWaterY) {
                    refHasWater = true;
                    refWaterY = c.y;
                }
            }
            if (refHasWater) {
                ZW_REQUIRE(s.hasWaterFace && s.ground.hasWater);
                ZW_REQUIRE_NEAR(s.ground.waterY, refWaterY, 1e-3);
                ++checkedWaterPts;
                if (checkedWaterPts >= 10u) {
                    break;
                }
            }
        }
    }
    ZW_REQUIRE(checkedWaterPts >= 1u);

    // 3. Multi-step real walking from PlayerStart across multiple terrain triangles,
    //    exercising keyboard, gamepad, sprint, crouch, and look rotation.
    double bestTravel = 0.0;
    std::size_t bestFaceCount = 0u;
    for (int dirIdx = 0; dirIdx < 16; ++dirIdx) {
        const float heading = static_cast<float>(
            -kPi + (2.0 * kPi * static_cast<double>(dirIdx)) / 16.0);
        ZW_REQUIRE(session.placeAt(rawSpawn.x, rawSpawn.z, heading, 0.0f) ==
                   pp::GroundRejectReason::None);
        session.resetInput();

        std::set<std::uint32_t> visitedFaces;
        visitedFaces.insert(session.currentFrame().terrainFace);
        double travel = 0.0;

        for (int tick = 0; tick < 60; ++tick) {
            pp::input::WalkRawInput raw{};
            raw.focused = true;
            if (tick < 30) {
                raw.keyboard.forward = true;
                raw.keyboard.sprint = (tick >= 10 && tick < 20);
                raw.keyboard.crouch = (tick >= 20 && tick < 30);
                raw.keyboard.mouseDelta = pp::input::Vec{(tick % 10 == 0) ? 4.0f : 0.0f,
                                                         (tick % 15 == 0) ? 2.0f : 0.0f};
            } else {
                raw.controller.connected = true;
                raw.controller.leftStick = pp::input::Vec{0.0f, 1.0f};
                raw.controller.sprint = (tick >= 40 && tick < 50);
            }

            const pp::ZoneWalkFrame frame = session.step(raw, 0.05f);
            requireValidCameraPoseAndMatrices(frame.cameraPose, frame.flyPose);
            ZW_REQUIRE(sampler.isInsidePlayableBoundary(frame.footPosition.x, frame.footPosition.z));
            ZW_REQUIRE(frame.signedBoundaryDistance >= kCorpusBoundaryMargin - 1e-4f);

            const pp::ZoneWalkSample verifySample =
                sampler.sampleDetailed(frame.footPosition.x, frame.footPosition.z);
            ZW_REQUIRE(verifySample.ground.valid && verifySample.hasTerrain);
            ZW_REQUIRE_NEAR(frame.footPosition.y, verifySample.ground.groundY, 1e-4);
            ZW_REQUIRE_NEAR(session.eyePosition().y,
                            static_cast<double>(frame.footPosition.y) +
                                static_cast<double>(session.controller().state().eyeOffset),
                            1e-4);

            travel += static_cast<double>(frame.walk.step.horizontalDistance);
            if (frame.terrainFace != pp::kInvalidZoneFace) {
                visitedFaces.insert(frame.terrainFace);
            }
            if (frame.walk.step.blocked) {
                break;
            }
        }
        if (travel > bestTravel) {
            bestTravel = travel;
            bestFaceCount = visitedFaces.size();
        }
    }
    ZW_REQUIRE(bestTravel >= 10.0);
    ZW_REQUIRE(bestFaceCount >= 2u);

    // 4. Real water rejection (direct placement + dry-shore walk into lake).
    bool verifiedDirectWaterReject = false;
    bool verifiedShoreWalkWaterReject = false;
    for (const pp::ZoneWalkTriangle& tri : indexedTris) {
        if (!tri.isWater) {
            continue;
        }
        const pp::ZoneWalkSample wet = sampler.sampleDetailed(tri.centroid.x, tri.centroid.z);
        if (!wet.insideBoundary || !wet.hasWaterFace) {
            continue;
        }
        const bool isDeepWet = wet.ground.waterOnly || (wet.waterDepth > 0.2f);
        if (!isDeepWet) {
            continue;
        }

        if (!verifiedDirectWaterReject) {
            ZW_REQUIRE(session.placeAt(tri.centroid.x, tri.centroid.z, 0.0f, 0.0f) ==
                       pp::GroundRejectReason::Water);
            verifiedDirectWaterReject = true;
        }

        if (!verifiedShoreWalkWaterReject) {
            for (const float radius : {2.0f, 5.0f, 10.0f, 18.0f}) {
                for (int k = 0; k < 8 && !verifiedShoreWalkWaterReject; ++k) {
                    const double ang = (2.0 * kPi * static_cast<double>(k)) / 8.0;
                    const float sx = static_cast<float>(
                        static_cast<double>(tri.centroid.x) + radius * std::cos(ang));
                    const float sz = static_cast<float>(
                        static_cast<double>(tri.centroid.z) + radius * std::sin(ang));
                    const pp::ZoneWalkSample dry = sampler.sampleDetailed(sx, sz);
                    if (!dry.insideBoundary || !dry.hasTerrain || dry.slopeRadians > 0.65f ||
                        (dry.hasWaterFace && dry.waterDepth > 0.0f)) {
                        continue;
                    }
                    const float yawToWater = static_cast<float>(
                        std::atan2(static_cast<double>(tri.centroid.x) - static_cast<double>(sx),
                                   static_cast<double>(tri.centroid.z) - static_cast<double>(sz)));
                    if (session.placeAt(sx, sz, yawToWater, 0.0f) != pp::GroundRejectReason::None) {
                        continue;
                    }
                    pp::input::WalkKeyboardInput fwd{};
                    fwd.forward = true;
                    for (int step = 0; step < 100; ++step) {
                        const pp::ZoneWalkFrame f = session.step(fwd, 0.05f);
                        if (f.walk.step.blocked) {
                            if (f.rejectReason == pp::GroundRejectReason::Water) {
                                verifiedShoreWalkWaterReject = true;
                            }
                            break;
                        }
                    }
                }
            }
        }
        if (verifiedDirectWaterReject && verifiedShoreWalkWaterReject) {
            break;
        }
    }
    ZW_REQUIRE(verifiedDirectWaterReject);
    ZW_REQUIRE(verifiedShoreWalkWaterReject);

    // 5. Real steep-slope rejection (direct placement + uphill walk into steep terrain).
    bool verifiedDirectSteepReject = false;
    bool verifiedUphillSteepReject = false;
    const float minSteepRad = static_cast<float>(50.0 * kDegToRad);
    std::size_t steepCandidatesTried = 0u;
    for (const pp::ZoneWalkTriangle& tri : indexedTris) {
        if (tri.isWater || tri.slopeRadians < minSteepRad) {
            continue;
        }
        const pp::ZoneWalkSample st = sampler.sampleDetailed(tri.centroid.x, tri.centroid.z);
        if (!st.insideBoundary || !st.hasTerrain || st.slopeRadians < minSteepRad ||
            (st.hasWaterFace && st.waterDepth > 0.0f)) {
            continue;
        }
        if (!verifiedDirectSteepReject) {
            ZW_REQUIRE(session.placeAt(tri.centroid.x, tri.centroid.z, 0.0f, 0.0f) ==
                       pp::GroundRejectReason::SteepSlope);
            verifiedDirectSteepReject = true;
        }

        if (!verifiedUphillSteepReject && steepCandidatesTried < 300u) {
            ++steepCandidatesTried;
            const double dhLen = std::hypot(static_cast<double>(tri.normal.x),
                                            static_cast<double>(tri.normal.z));
            if (dhLen > 1e-4) {
                const double dhX = static_cast<double>(tri.normal.x) / dhLen;
                const double dhZ = static_cast<double>(tri.normal.z) / dhLen;
                for (const float dist : {1.5f, 3.0f, 6.0f}) {
                    const float sx = static_cast<float>(
                        static_cast<double>(tri.centroid.x) + dist * dhX);
                    const float sz = static_cast<float>(
                        static_cast<double>(tri.centroid.z) + dist * dhZ);
                    const float yawUphill = static_cast<float>(
                        std::atan2(static_cast<double>(tri.centroid.x) - static_cast<double>(sx),
                                   static_cast<double>(tri.centroid.z) - static_cast<double>(sz)));
                    if (session.placeAt(sx, sz, yawUphill, 0.0f) != pp::GroundRejectReason::None) {
                        continue;
                    }
                    pp::input::WalkKeyboardInput fwd{};
                    fwd.forward = true;
                    for (int step = 0; step < 40; ++step) {
                        const pp::ZoneWalkFrame f = session.step(fwd, 0.05f);
                        if (f.walk.step.blocked) {
                            if (f.rejectReason == pp::GroundRejectReason::SteepSlope) {
                                verifiedUphillSteepReject = true;
                            }
                            break;
                        }
                    }
                    if (verifiedUphillSteepReject) {
                        break;
                    }
                }
            }
        }
        if (verifiedDirectSteepReject && verifiedUphillSteepReject) {
            break;
        }
    }
    ZW_REQUIRE(verifiedDirectSteepReject);
    ZW_REQUIRE(verifiedUphillSteepReject);

    // 6. Real boundary polygon containment: walk outward toward a real boundary edge and
    //    verify the player stops cleanly inside the polygon without ever crossing out.
    bool verifiedBoundaryStop = false;
    const auto& polyVerts = sampler.boundaryPolygon()->vertices();
    const std::size_t edgeCount = polyVerts.size();
    for (std::size_t e = 0u; e < edgeCount && !verifiedBoundaryStop; ++e) {
        const pp::BoundaryPoint2D& a = polyVerts[e];
        const pp::BoundaryPoint2D& b = polyVerts[(e + 1u) % edgeCount];
        const double ex = static_cast<double>(b.x) - static_cast<double>(a.x);
        const double ez = static_cast<double>(b.y) - static_cast<double>(a.y);
        const double eLen = std::hypot(ex, ez);
        if (eLen < 0.25) {
            continue;
        }
        const double mx = 0.5 * (static_cast<double>(a.x) + static_cast<double>(b.x));
        const double mz = 0.5 * (static_cast<double>(a.y) + static_cast<double>(b.y));

        // Determine inward normal by probing slightly to either side of edge midpoint.
        double inX = -ez / eLen;
        double inZ = ex / eLen;
        const pp::BoundaryDistanceSample probePos = sampler.measureBoundaryDistance(
            static_cast<float>(mx + 0.25 * inX), static_cast<float>(mz + 0.25 * inZ));
        if (probePos.region != pp::BoundaryRegion::Interior) {
            inX = -inX;
            inZ = -inZ;
            const pp::BoundaryDistanceSample probeNeg = sampler.measureBoundaryDistance(
                static_cast<float>(mx + 0.25 * inX), static_cast<float>(mz + 0.25 * inZ));
            if (probeNeg.region != pp::BoundaryRegion::Interior) {
                continue;
            }
        }

        const float outwardYaw = static_cast<float>(std::atan2(-inX, -inZ));
        for (const float inset : {2.5f, 5.0f, 8.0f}) {
            const float sx = static_cast<float>(mx + static_cast<double>(inset) * inX);
            const float sz = static_cast<float>(mz + static_cast<double>(inset) * inZ);
            if (session.placeAt(sx, sz, outwardYaw, 0.0f) != pp::GroundRejectReason::None) {
                continue;
            }
            pp::input::WalkKeyboardInput fwd{};
            fwd.forward = true;
            for (int step = 0; step < 60; ++step) {
                const pp::ZoneWalkFrame f = session.step(fwd, 0.05f);
                ZW_REQUIRE(sampler.isInsidePlayableBoundary(f.footPosition.x, f.footPosition.z));
                ZW_REQUIRE(f.signedBoundaryDistance >= kCorpusBoundaryMargin - 1e-4f);
                if (f.walk.step.blocked) {
                    if (f.blockedByBoundary &&
                        f.rejectReason == pp::GroundRejectReason::OutOfBounds) {
                        verifiedBoundaryStop = true;
                    }
                    break;
                }
            }
            if (verifiedBoundaryStop) {
                break;
            }
        }
    }
    ZW_REQUIRE(verifiedBoundaryStop);

    // 7. Renderer integration reuse: passing pre-extracted polygon via Explicit mode
    //    produces exact placement parity with Auto mode.
    {
        pp::ZoneWalkOptions reuseOpts = opts;
        reuseOpts.sampler.boundaryMode = pp::ZoneWalkBoundaryMode::Explicit;
        reuseOpts.sampler.explicitBoundaryPolygon = sampler.boundaryPolygon()->vertices();
        const pp::ZoneWalkSession reused = pp::ZoneWalkSession::create(map, reuseOpts);
        ZW_REQUIRE(reused.sampler().boundarySource() == pp::ZoneWalkBoundarySource::Explicit);
        ZW_REQUIRE(reused.isGrounded());
        ZW_REQUIRE_NEAR(reused.footPosition().x, startFrame.footPosition.x, 1e-6);
        ZW_REQUIRE_NEAR(reused.footPosition().y, startFrame.footPosition.y, 1e-6);
        ZW_REQUIRE_NEAR(reused.footPosition().z, startFrame.footPosition.z, 1e-6);
    }

    std::cout << "zone_walk_corpus " << zonePath.filename().string()
              << " terrain_tris=" << stats.terrainTriangleCount
              << " water_tris=" << stats.waterTriangleCount
              << " grid=" << stats.gridWidth << "x" << stats.gridHeight
              << " boundary_verts=" << stats.boundaryVertexCount
              << " best_walk_dist=" << std::fixed << std::setprecision(2) << bestTravel
              << " visited_faces=" << bestFaceCount << '\n';
}

void testPlayerCollisionFlagsAndOutOfBoundsMessage() {
    // Pure SPlayer::vtable[26] (0x004B6AED, vt=0x005C43A0) helpers.
    ZW_REQUIRE(pp::playerCollisionMaskFromGroundReject(pp::GroundRejectReason::None) == 0u);
    ZW_REQUIRE(pp::playerCollisionMaskFromGroundReject(pp::GroundRejectReason::OutOfBounds) ==
               pp::kPlayerCollideTerrain);
    ZW_REQUIRE(pp::playerCollisionMaskFromGroundReject(pp::GroundRejectReason::InvalidTerrain) ==
               pp::kPlayerCollideTerrain);
    ZW_REQUIRE(pp::playerCollisionMaskFromGroundReject(pp::GroundRejectReason::SteepSlope) ==
               pp::kPlayerCollideTerrain);
    ZW_REQUIRE(pp::playerCollisionMaskFromGroundReject(pp::GroundRejectReason::Water) ==
               pp::kPlayerCollideWater);

    ZW_REQUIRE(pp::shouldTriggerOutOfBoundsMessage(pp::kPlayerCollideTerrain, true, false));
    ZW_REQUIRE(!pp::shouldTriggerOutOfBoundsMessage(pp::kPlayerCollideTerrain, true, true));
    ZW_REQUIRE(!pp::shouldTriggerOutOfBoundsMessage(pp::kPlayerCollideTerrain, false, false));
    ZW_REQUIRE(!pp::shouldTriggerOutOfBoundsMessage(pp::kPlayerCollideWater, true, false));
    ZW_REQUIRE(!pp::shouldTriggerOutOfBoundsMessage(0u, true, false));

    // Integration: walking into a zone boundary emits kPlayerCollideTerrain +
    // "screens.scr:outofbounds" (5000 ms), suppresses re-emission while active,
    // and re-emits after 5.0 seconds elapse.
    pp::ZoneMap map = makeBaseZoneMap(10.0f, 10.0f, 5.0f, 0.0f);
    addQuad(map, {0.0f, 0.0f, 0.0f}, {20.0f, 0.0f, 0.0f},
            {20.0f, 0.0f, 20.0f}, {0.0f, 0.0f, 20.0f}, 0x07u, {});
    pp::ZoneWalkOptions opts{};
    opts.sampler.boundaryMode = pp::ZoneWalkBoundaryMode::Explicit;
    opts.sampler.explicitBoundaryPolygon = {
        {0.0f, 0.0f}, {20.0f, 0.0f}, {20.0f, 20.0f}, {0.0f, 20.0f},
    };
    opts.controller.ground.walkSpeed = 10.0f;
    pp::ZoneWalkSession session = pp::ZoneWalkSession::create(map, opts);
    ZW_REQUIRE(session.isGrounded());
    ZW_REQUIRE(session.placeAt(19.5f, 10.0f, 0.0f, 0.0f) == pp::GroundRejectReason::None);

    pp::GroundWalkInput pushRight{};
    pushRight.right = 1.0f;
    const pp::ZoneWalkFrame hit1 = session.stepGround(pushRight, 0.1f);
    ZW_REQUIRE(hit1.blockedByBoundary);
    ZW_REQUIRE(hit1.rejectReason == pp::GroundRejectReason::OutOfBounds);
    ZW_REQUIRE(hit1.collisionFlags == pp::kPlayerCollideTerrain);
    ZW_REQUIRE(hit1.outOfBoundsMessage);
    ZW_REQUIRE(hit1.outOfBoundsMessageDurationMs == pp::kPlayerOutOfBoundsMessageDurationMs);
    ZW_REQUIRE(hit1.outOfBoundsMessageKey != nullptr &&
               std::string(hit1.outOfBoundsMessageKey) == pp::kPlayerOutOfBoundsMessageKey);

    // Still within 5000 ms cooldown: collision flag stays set, message suppressed.
    const pp::ZoneWalkFrame hit2 = session.stepGround(pushRight, 0.5f);
    ZW_REQUIRE(hit2.blockedByBoundary);
    ZW_REQUIRE(hit2.collisionFlags == pp::kPlayerCollideTerrain);
    ZW_REQUIRE(!hit2.outOfBoundsMessage);
    ZW_REQUIRE(hit2.outOfBoundsMessageKey == nullptr);

    // Advance past remaining cooldown (4.5s + 0.1s) in smaller steps -> re-triggers.
    pp::ZoneWalkFrame afterCooldown{};
    for (int i = 0; i < 46; ++i) {
        afterCooldown = session.stepGround(pushRight, 0.1f);
    }
    ZW_REQUIRE(afterCooldown.blockedByBoundary);
    ZW_REQUIRE(afterCooldown.collisionFlags == pp::kPlayerCollideTerrain);
    ZW_REQUIRE(afterCooldown.outOfBoundsMessage);
    ZW_REQUIRE(afterCooldown.outOfBoundsMessageDurationMs == 5000u);
    ZW_REQUIRE(afterCooldown.outOfBoundsMessageKey != nullptr &&
               std::string(afterCooldown.outOfBoundsMessageKey) == "screens.scr:outofbounds");
}

void testQuicksandObstacleCollisionAndFallbackCamera() {
    // 1. Regression: brushing a solid obstacle while sunk deep in quicksand must keep
    // eyeY = groundY + eyeOffset * quicksandHeightScale (never double-subtracting quicksandSinkDepth
    // below the terrain surface).
    pp::ZoneMap map = makeBaseZoneMap(10.0f, 10.0f, 5.0f, 0.0f);
    addQuad(map, {0.0f, 5.0f, 0.0f}, {20.0f, 5.0f, 0.0f},
            {20.0f, 5.0f, 20.0f}, {0.0f, 5.0f, 20.0f}, 0x07u, {});
    pp::ZoneWalkOptions opts{};
    opts.sampler.boundaryMode = pp::ZoneWalkBoundaryMode::Explicit;
    opts.sampler.explicitBoundaryPolygon = {
        {0.0f, 0.0f}, {20.0f, 0.0f}, {20.0f, 20.0f}, {0.0f, 20.0f},
    };
    opts.controller.ground.walkSpeed = 6.0f;
    opts.controller.ground.enableQuicksand = true;
    pp::ZoneWalkSession session = pp::ZoneWalkSession::create(map, opts);
    ZW_REQUIRE(session.placeAt(10.0f, 10.0f, 0.0f, 0.0f) == pp::GroundRejectReason::None);
    session.setStaticObstacles({pp::ZoneWalkSession::HorizontalCylinderObstacle{10.0f, 11.4f, 0.90f}});

    // Simulate deep quicksand sink (heightScale = 0.2 -> eyeOffset*0.2 above groundY, sinkDepth = eyeOffset*0.8).
    auto& st = session.mutableController().mutableState();
    st.inQuicksand = true;
    st.quicksandHeightScale = 0.2f;
    st.quicksandSinkDepth = st.eyeOffset * 0.8f;

    pp::GroundWalkInput walkFwd{};
    walkFwd.forward = 1.0f;
    const pp::ZoneWalkFrame pushedFrame = session.stepGround(walkFwd, 0.1f);
    const float expectedEyeY = pushedFrame.footPosition.y +
                               session.controller().state().eyeOffset *
                                   session.controller().state().quicksandHeightScale;
    ZW_REQUIRE(pushedFrame.cameraPose.eye.y >= pushedFrame.footPosition.y);
    ZW_REQUIRE(std::fabs(pushedFrame.cameraPose.eye.y - expectedEyeY) < 1e-3f);

    // 2. Regression: when pushing out of an obstacle would leave the valid zone boundary,
    // fallback must restore groundY/eyeY and sync walkOut.camera to the fallback position.
    pp::ZoneWalkSession edgeSession = pp::ZoneWalkSession::create(map, opts);
    ZW_REQUIRE(edgeSession.placeAt(19.2f, 10.0f, 0.0f, 0.0f) == pp::GroundRejectReason::None);
    // Place obstacle just to the left of the player so pushing out pushes past x = 20.0 (outside boundary).
    edgeSession.setStaticObstacles({pp::ZoneWalkSession::HorizontalCylinderObstacle{18.7f, 10.0f, 1.2f}});
    pp::input::WalkInput rawInput{};
    rawInput.right = true;
    const pp::ZoneWalkFrame fbFrame = edgeSession.step(rawInput, 0.05f);
    ZW_REQUIRE(std::fabs(fbFrame.footPosition.x - 19.2f) < 1e-3f);
    ZW_REQUIRE(std::fabs(fbFrame.walk.camera.eye.x - fbFrame.footPosition.x) < 1e-3f);
    ZW_REQUIRE(std::fabs(fbFrame.walk.camera.eye.z - fbFrame.footPosition.z) < 1e-3f);
    ZW_REQUIRE(std::fabs(fbFrame.walk.camera.eye.y - fbFrame.cameraPose.eye.y) < 1e-3f);
}

void runOutdoorZoneCorpus(const pp::fs::path& root, const std::string& onlyFile) {
    if (!onlyFile.empty()) {
        verifyOutdoorZoneWalk(root / onlyFile);
        return;
    }
    const std::array<const char*, 2> outdoorZones{{
        "cretaceous13.zon",
        "cretaceous24.zon",
    }};
    for (const char* name : outdoorZones) {
        verifyOutdoorZoneWalk(root / name);
    }
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            testSyntheticTerrainSlopesAndWater();
            testSyntheticBoundaryPolygonsAndMargins();
            testSyntheticValidationAndEdgeCases();
            testPlayerCollisionFlagsAndOutOfBoundsMessage();
            testQuicksandObstacleCollisionAndFallbackCamera();
            std::cout << "zone_walk_synthetic PASS\n";
            return 0;
        }
        if (argc == 2) {
            const pp::fs::path target(argv[1]);
            if (pp::fs::is_directory(target)) {
                runOutdoorZoneCorpus(target, "");
            } else {
                verifyOutdoorZoneWalk(target);
            }
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--zones") {
            runOutdoorZoneCorpus(pp::fs::path(argv[2]), "");
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--zone") {
            verifyOutdoorZoneWalk(pp::fs::path(argv[2]));
            return 0;
        }
        if (argc == 5 && std::string(argv[1]) == "--zones" && std::string(argv[3]) == "--only") {
            runOutdoorZoneCorpus(pp::fs::path(argv[2]), std::string(argv[4]));
            return 0;
        }
        throw std::runtime_error(
            "usage: PreyZoneWalkTests [--zones <dir> [--only <file.zon>] | --zone <file.zon>]");
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
