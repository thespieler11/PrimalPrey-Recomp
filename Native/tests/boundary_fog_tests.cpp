#include "core/boundary_fog.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("Boundary fog test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

#define PP_REQUIRE(cond) require((cond), #cond, __LINE__)

void requireNear(float actual, float expected, float tolerance, const char* label, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) || std::abs(actual - expected) > tolerance) {
        throw std::runtime_error("Boundary fog near check failed at line " + std::to_string(line) +
                                 " (" + label + "): actual=" + std::to_string(actual) +
                                 " expected=" + std::to_string(expected) +
                                 " tol=" + std::to_string(tolerance));
    }
}

#define PP_REQUIRE_NEAR(actual, expected, tol) requireNear((actual), (expected), (tol), #actual, __LINE__)

template <typename Fn>
void requireThrowsInvalidArgument(Fn&& fn, const char* label, int line) {
    bool threw = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    if (!threw) {
        throw std::runtime_error("Expected std::invalid_argument at line " + std::to_string(line) +
                                 ": " + label);
    }
}

#define PP_REQUIRE_THROWS(expr) requireThrowsInvalidArgument([&]() { expr; }, #expr, __LINE__)

pp::BoundaryViewFogConfig makeSyntheticViewConfig() {
    pp::BoundaryViewFogConfig cfg{};
    cfg.original = pp::BoundaryFogRange{40.f, 120.f, 160.f};
    cfg.custom = pp::BoundaryFogRange{140.f, 420.f, 640.f};
    cfg.color = {0.55f, 0.62f, 0.58f};
    cfg.blendWidth = 180.f;
    return cfg;
}

pp::BoundaryZonePolygon makeSquarePolygon(float halfExtent = 500.f) {
    return pp::BoundaryZonePolygon({
        {-halfExtent, -halfExtent},
        {halfExtent, -halfExtent},
        {halfExtent, halfExtent},
        {-halfExtent, halfExtent},
    });
}

pp::BoundaryZonePolygon makeUShapePolygon() {
    // Concave U-shape with a deep bay at x in (100, 300), y in (100, 400).
    return pp::BoundaryZonePolygon({
        {0.f, 0.f},
        {400.f, 0.f},
        {400.f, 400.f},
        {300.f, 400.f},
        {300.f, 100.f},
        {100.f, 100.f},
        {100.f, 400.f},
        {0.f, 400.f},
    });
}

pp::BoundaryZonePolygon makeLShapePolygon() {
    // Concave L-shape with reflex corner at (200, 200) and cutout (200, 500] x (200, 500].
    return pp::BoundaryZonePolygon({
        {0.f, 0.f},
        {500.f, 0.f},
        {500.f, 200.f},
        {200.f, 200.f},
        {200.f, 500.f},
        {0.f, 500.f},
    });
}

void testEndpointsIncludingOutward() {
    const pp::BoundaryZonePolygon square = makeSquarePolygon(500.f);
    const pp::BoundaryViewFogConfig cfg = makeSyntheticViewConfig();
    const float wallWidth = 90.f;
    const pp::BoundaryFogPolicy policy(square, cfg, wallWidth);

    // Exact boundary endpoints: edge midpoint, corner vertex, closing edge midpoint.
    const std::array<pp::BoundaryPoint2D, 3> boundaryPoints = {{
        {500.f, 0.f},
        {500.f, 500.f},
        {-500.f, 125.f},
    }};
    for (const pp::BoundaryPoint2D& p : boundaryPoints) {
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(p);
        pp::validateFog(view.fog);
        PP_REQUIRE(view.region == pp::BoundaryRegion::Boundary);
        PP_REQUIRE(view.signedDistance == 0.f);
        PP_REQUIRE(view.boundaryDistance == 0.f);
        PP_REQUIRE(view.blendFactor == 0.f);
        PP_REQUIRE(view.fog.enabled);
        PP_REQUIRE(view.fog.start == cfg.original.fogStart);
        PP_REQUIRE(view.fog.end == cfg.original.fogEnd);
        PP_REQUIRE(view.farClip == cfg.original.farClip);
        PP_REQUIRE(view.fog.color == cfg.color);

        const pp::BoundaryWallSample wall = policy.evaluateWallOpacity(p);
        PP_REQUIRE(wall.region == pp::BoundaryRegion::Boundary);
        PP_REQUIRE(wall.signedDistance == 0.f);
        PP_REQUIRE(wall.boundaryDistance == 0.f);
        PP_REQUIRE(wall.opacity == 1.f);
    }

    // Outward beyond boundary (exterior treated as wall).
    const std::array<pp::BoundaryPoint2D, 4> outwardPoints = {{
        {500.01f, 0.f},
        {750.f, 0.f},
        {900.f, 900.f},
        {-2500.f, -3000.f},
    }};
    for (const pp::BoundaryPoint2D& p : outwardPoints) {
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(p);
        pp::validateFog(view.fog);
        PP_REQUIRE(view.region == pp::BoundaryRegion::Exterior);
        PP_REQUIRE(view.signedDistance < 0.f);
        PP_REQUIRE(view.boundaryDistance == 0.f);
        PP_REQUIRE(view.blendFactor == 0.f);
        PP_REQUIRE(view.fog.enabled);
        PP_REQUIRE(view.fog.start == cfg.original.fogStart);
        PP_REQUIRE(view.fog.end == cfg.original.fogEnd);
        PP_REQUIRE(view.farClip == cfg.original.farClip);

        const pp::BoundaryWallSample wall = policy.evaluateWallOpacity(p);
        PP_REQUIRE(wall.region == pp::BoundaryRegion::Exterior);
        PP_REQUIRE(wall.signedDistance < 0.f);
        PP_REQUIRE(wall.boundaryDistance == 0.f);
        PP_REQUIRE(wall.opacity == 1.f);
    }

    // Exact interior endpoints: at exact blendWidth/wallWidth and deeper inside.
    const std::array<pp::BoundaryPoint2D, 2> interiorViewPoints = {{
        {320.f, 0.f}, // exact distance 180 == blendWidth
        {0.f, 0.f},   // distance 500 > blendWidth
    }};
    for (const pp::BoundaryPoint2D& p : interiorViewPoints) {
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(p);
        pp::validateFog(view.fog);
        PP_REQUIRE(view.region == pp::BoundaryRegion::Interior);
        PP_REQUIRE(view.blendFactor == 1.f);
        PP_REQUIRE(view.fog.enabled);
        PP_REQUIRE(view.fog.start == cfg.custom.fogStart);
        PP_REQUIRE(view.fog.end == cfg.custom.fogEnd);
        PP_REQUIRE(view.farClip == cfg.custom.farClip);
        PP_REQUIRE(view.fog.color == cfg.color);

        const pp::BoundaryWallSample wall = policy.evaluateWallOpacity(p);
        PP_REQUIRE(wall.region == pp::BoundaryRegion::Interior);
        PP_REQUIRE(wall.opacity == 0.f);
    }
    PP_REQUIRE(policy.evaluateWallOpacity({410.f, 0.f}).opacity == 0.f); // exact distance 90 == wallWidth

    // Outward sightline from deep interior across the boundary:
    // Camera uses exact extended custom view, while world points at and outside the boundary
    // remain fully opaque via the mandatory wall opacity even when linear fog is incomplete.
    const pp::BoundaryPoint2D deepCamera{250.f, 0.f}; // distance 250 > blendWidth (180)
    const pp::BoundaryViewFogResult camView = policy.evaluateViewFog(deepCamera);
    PP_REQUIRE(camView.fog.start == cfg.custom.fogStart);
    PP_REQUIRE(camView.fog.end == cfg.custom.fogEnd);
    PP_REQUIRE(camView.farClip == cfg.custom.farClip);

    const pp::BoundaryPoint2D interiorTarget{350.f, 0.f}; // distance 150 > wallWidth, 100 from camera (< custom start)
    PP_REQUIRE(policy.evaluateWallOpacity(interiorTarget).opacity == 0.f);
    PP_REQUIRE(policy.evaluateCombinedFogOpacity(deepCamera, 100.f, interiorTarget) == 0.f);

    const pp::BoundaryPoint2D boundaryTarget{500.f, 0.f}; // 250 from camera: linear fog < 1, wall == 1
    const float boundaryLinear = pp::evaluateLinearFogOpacity(camView.fog, 250.f);
    PP_REQUIRE(boundaryLinear > 0.f && boundaryLinear < 1.f);
    PP_REQUIRE(policy.evaluateCombinedFogOpacity(deepCamera, 250.f, boundaryTarget) == 1.f);

    const pp::BoundaryPoint2D exteriorTarget{540.f, 0.f}; // 290 from camera: linear fog < 1, wall == 1
    PP_REQUIRE(pp::evaluateLinearFogOpacity(camView.fog, 290.f) < 1.f);
    PP_REQUIRE(policy.evaluateCombinedFogOpacity(deepCamera, 290.f, exteriorTarget) == 1.f);

    // Identity policy (custom == original): exact original view everywhere, wall still mandatory.
    pp::BoundaryViewFogConfig identityCfg = cfg;
    identityCfg.custom = identityCfg.original;
    const pp::BoundaryFogPolicy identityPolicy(square, identityCfg, wallWidth);
    const std::array<pp::BoundaryPoint2D, 4> probePoints = {{
        {-600.f, 0.f},
        {-500.f, 0.f},
        {-450.f, 0.f},
        {0.f, 0.f},
    }};
    for (const pp::BoundaryPoint2D& p : probePoints) {
        const pp::BoundaryViewFogResult view = identityPolicy.evaluateViewFog(p);
        PP_REQUIRE(view.fog.start == identityCfg.original.fogStart);
        PP_REQUIRE(view.fog.end == identityCfg.original.fogEnd);
        PP_REQUIRE(view.farClip == identityCfg.original.farClip);
    }
    PP_REQUIRE(identityPolicy.evaluateWallOpacity({-500.f, 0.f}).opacity == 1.f);
    PP_REQUIRE(identityPolicy.evaluateWallOpacity({-600.f, 0.f}).opacity == 1.f);
    PP_REQUIRE(identityPolicy.evaluateWallOpacity({0.f, 0.f}).opacity == 0.f);

    // Mixed custom range (earlier fogStart, extended fogEnd and farClip).
    pp::BoundaryViewFogConfig mixedCfg = cfg;
    mixedCfg.custom = pp::BoundaryFogRange{25.f, 380.f, 520.f};
    const pp::BoundaryViewFogResult mixedBoundary = pp::evaluateBoundaryViewFog(square, mixedCfg, {500.f, 0.f});
    const pp::BoundaryViewFogResult mixedMid = pp::evaluateBoundaryViewFog(square, mixedCfg, {410.f, 0.f});
    const pp::BoundaryViewFogResult mixedInside = pp::evaluateBoundaryViewFog(square, mixedCfg, {0.f, 0.f});
    pp::validateFog(mixedMid.fog);
    PP_REQUIRE(mixedBoundary.fog.start == mixedCfg.original.fogStart);
    PP_REQUIRE(mixedInside.fog.start == mixedCfg.custom.fogStart);
    PP_REQUIRE(mixedMid.fog.start < mixedCfg.original.fogStart && mixedMid.fog.start > mixedCfg.custom.fogStart);
    PP_REQUIRE(mixedMid.fog.end > mixedCfg.original.fogEnd && mixedMid.fog.end < mixedCfg.custom.fogEnd);
    PP_REQUIRE(mixedMid.farClip > mixedCfg.original.farClip && mixedMid.farClip < mixedCfg.custom.farClip);
    PP_REQUIRE(mixedMid.fog.start < mixedMid.fog.end && mixedMid.fog.end <= mixedMid.farClip);
}

void testMonotonicityAndSmoothness() {
    const pp::BoundaryZonePolygon square = makeSquarePolygon(500.f);
    const pp::BoundaryViewFogConfig cfg = makeSyntheticViewConfig();
    const float wallWidth = 100.f;
    const pp::BoundaryFogPolicy policy(square, cfg, wallWidth);

    // Sweep inward from x = -560 (60 outside) to x = -240 (260 inside).
    constexpr int kSteps = 320;
    float prevSigned = -std::numeric_limits<float>::infinity();
    float prevBoundaryDist = -1.f;
    float prevBlend = -1.f;
    float prevStart = -1.f;
    float prevEnd = -1.f;
    float prevFar = -1.f;
    float prevWall = 2.f;

    for (int i = 0; i <= kSteps; ++i) {
        const float x = -560.f + static_cast<float>(i);
        const pp::BoundaryPoint2D p{x, 0.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(p);
        const pp::BoundaryWallSample wall = policy.evaluateWallOpacity(p);
        pp::validateFog(view.fog);

        PP_REQUIRE(view.signedDistance > prevSigned);
        PP_REQUIRE(view.boundaryDistance >= prevBoundaryDist);
        PP_REQUIRE(view.blendFactor >= prevBlend);
        PP_REQUIRE(view.fog.start >= prevStart);
        PP_REQUIRE(view.fog.end >= prevEnd);
        PP_REQUIRE(view.farClip >= prevFar);
        PP_REQUIRE(wall.opacity <= prevWall);
        PP_REQUIRE(view.fog.start >= 0.f && view.fog.end > view.fog.start && view.farClip >= view.fog.end);

        if (x > -500.f && x < -320.f) {
            PP_REQUIRE(view.blendFactor > prevBlend);
            PP_REQUIRE(view.fog.start > prevStart);
            PP_REQUIRE(view.fog.end > prevEnd);
            PP_REQUIRE(view.farClip > prevFar);
        }
        if (x > -500.f && x < -400.f) {
            PP_REQUIRE(wall.opacity < prevWall);
        }

        prevSigned = view.signedDistance;
        prevBoundaryDist = view.boundaryDistance;
        prevBlend = view.blendFactor;
        prevStart = view.fog.start;
        prevEnd = view.fog.end;
        prevFar = view.farClip;
        prevWall = wall.opacity;
    }

    // Reverse sweep outward from interior to exterior: view fog non-increasing, wall non-decreasing.
    prevStart = std::numeric_limits<float>::infinity();
    prevEnd = std::numeric_limits<float>::infinity();
    prevFar = std::numeric_limits<float>::infinity();
    prevWall = -1.f;
    for (int i = 0; i <= kSteps; ++i) {
        const float x = -240.f - static_cast<float>(i);
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog({x, 0.f});
        const pp::BoundaryWallSample wall = policy.evaluateWallOpacity({x, 0.f});
        PP_REQUIRE(view.fog.start <= prevStart);
        PP_REQUIRE(view.fog.end <= prevEnd);
        PP_REQUIRE(view.farClip <= prevFar);
        PP_REQUIRE(wall.opacity >= prevWall);
        prevStart = view.fog.start;
        prevEnd = view.fog.end;
        prevFar = view.farClip;
        prevWall = wall.opacity;
    }

    // Smoothness check: derivative near endpoints is much smaller than at midpoint.
    const float h = 2.f;
    const float deltaAtZero = policy.evaluateViewFog({-500.f + h, 0.f}).blendFactor -
                              policy.evaluateViewFog({-500.f, 0.f}).blendFactor;
    const float deltaAtMid = policy.evaluateViewFog({-410.f + h, 0.f}).blendFactor -
                             policy.evaluateViewFog({-410.f, 0.f}).blendFactor;
    const float deltaAtEnd = policy.evaluateViewFog({-320.f, 0.f}).blendFactor -
                             policy.evaluateViewFog({-320.f - h, 0.f}).blendFactor;
    PP_REQUIRE(deltaAtZero > 0.f && deltaAtEnd > 0.f);
    PP_REQUIRE(deltaAtZero < 0.05f * deltaAtMid);
    PP_REQUIRE(deltaAtEnd < 0.05f * deltaAtMid);

    const float wallDeltaAtZero = policy.evaluateWallOpacity({-500.f, 0.f}).opacity -
                                  policy.evaluateWallOpacity({-500.f + h, 0.f}).opacity;
    const float wallDeltaAtMid = policy.evaluateWallOpacity({-450.f, 0.f}).opacity -
                                 policy.evaluateWallOpacity({-450.f + h, 0.f}).opacity;
    const float wallDeltaAtEnd = policy.evaluateWallOpacity({-400.f - h, 0.f}).opacity -
                                 policy.evaluateWallOpacity({-400.f, 0.f}).opacity;
    PP_REQUIRE(wallDeltaAtZero > 0.f && wallDeltaAtEnd > 0.f);
    PP_REQUIRE(wallDeltaAtZero < 0.05f * wallDeltaAtMid);
    PP_REQUIRE(wallDeltaAtEnd < 0.05f * wallDeltaAtMid);
}

void testInvariance() {
    const pp::BoundaryZonePolygon uShape = makeUShapePolygon();
    const float wallWidth = 60.f;

    const std::vector<pp::BoundaryPoint2D> probePoints = {
        {50.f, 250.f},   // inside left arm
        {50.f, 50.f},    // inside bottom-left
        {200.f, 50.f},   // inside bottom bridge
        {200.f, 250.f},  // exterior inside concave bay
        {350.f, 350.f},  // inside right arm
        {100.f, 100.f},  // reflex vertex on boundary
        {200.f, 100.f},  // bay floor edge midpoint on boundary
        {450.f, 200.f},  // exterior outside right wall
        {0.f, 200.f},    // closing edge midpoint on boundary
        {10.f, 200.f},   // inside wall fade band
        {395.f, 5.f},    // near convex corner
    };

    // 1. Wall opacity independence from custom view settings.
    const std::array<pp::BoundaryViewFogConfig, 4> configs = {{
        pp::BoundaryViewFogConfig{{20.f, 80.f, 100.f}, {20.f, 80.f, 100.f}, {0.3f, 0.4f, 0.5f}, 50.f},
        pp::BoundaryViewFogConfig{{20.f, 80.f, 100.f}, {100.f, 400.f, 500.f}, {0.3f, 0.4f, 0.5f}, 120.f},
        pp::BoundaryViewFogConfig{{20.f, 80.f, 100.f}, {1000.f, 5000.f, 10000.f}, {0.1f, 0.2f, 0.3f}, 300.f},
        pp::BoundaryViewFogConfig{{20.f, 80.f, 100.f}, {50000.f, 200000.f, 500000.f}, {0.9f, 0.9f, 0.9f}, 10.f},
    }};
    for (const pp::BoundaryPoint2D& p : probePoints) {
        const pp::BoundaryWallSample baseline = pp::evaluateBoundaryWallOpacity(uShape, wallWidth, p);
        for (const pp::BoundaryViewFogConfig& cfg : configs) {
            const pp::BoundaryFogPolicy policy(uShape, cfg, wallWidth);
            const pp::BoundaryWallSample sample = policy.evaluateWallOpacity(p);
            PP_REQUIRE(sample.region == baseline.region);
            PP_REQUIRE(sample.signedDistance == baseline.signedDistance);
            PP_REQUIRE(sample.boundaryDistance == baseline.boundaryDistance);
            PP_REQUIRE(sample.opacity == baseline.opacity);
        }
    }

    // 2. Winding order invariance (CW vs CCW) on concave polygon.
    std::vector<pp::BoundaryPoint2D> reversedVerts = uShape.vertices();
    std::reverse(reversedVerts.begin(), reversedVerts.end());
    const pp::BoundaryZonePolygon uShapeCW(reversedVerts);
    PP_REQUIRE(uShape.signedArea() > 0.0);
    PP_REQUIRE(uShapeCW.signedArea() < 0.0);
    PP_REQUIRE(std::abs(uShape.signedArea() + uShapeCW.signedArea()) == 0.0);

    const pp::BoundaryViewFogConfig viewCfg = makeSyntheticViewConfig();
    for (const pp::BoundaryPoint2D& p : probePoints) {
        const pp::BoundaryViewFogResult a = pp::evaluateBoundaryViewFog(uShape, viewCfg, p);
        const pp::BoundaryViewFogResult b = pp::evaluateBoundaryViewFog(uShapeCW, viewCfg, p);
        const pp::BoundaryWallSample wa = pp::evaluateBoundaryWallOpacity(uShape, wallWidth, p);
        const pp::BoundaryWallSample wb = pp::evaluateBoundaryWallOpacity(uShapeCW, wallWidth, p);
        PP_REQUIRE(a.region == b.region);
        PP_REQUIRE(a.signedDistance == b.signedDistance);
        PP_REQUIRE(a.boundaryDistance == b.boundaryDistance);
        PP_REQUIRE(a.blendFactor == b.blendFactor);
        PP_REQUIRE(a.fog.start == b.fog.start);
        PP_REQUIRE(a.fog.end == b.fog.end);
        PP_REQUIRE(a.farClip == b.farClip);
        PP_REQUIRE(wa.opacity == wb.opacity);
    }

    // 3. Cyclic vertex rotation invariance.
    const std::vector<pp::BoundaryPoint2D>& baseVerts = uShape.vertices();
    for (std::size_t shift = 1; shift < baseVerts.size(); ++shift) {
        std::vector<pp::BoundaryPoint2D> rotated(baseVerts.size());
        for (std::size_t i = 0; i < baseVerts.size(); ++i) {
            rotated[i] = baseVerts[(i + shift) % baseVerts.size()];
        }
        const pp::BoundaryZonePolygon polyRot(rotated);
        for (const pp::BoundaryPoint2D& p : probePoints) {
            const pp::BoundaryViewFogResult a = pp::evaluateBoundaryViewFog(uShape, viewCfg, p);
            const pp::BoundaryViewFogResult b = pp::evaluateBoundaryViewFog(polyRot, viewCfg, p);
            PP_REQUIRE(a.region == b.region);
            PP_REQUIRE(a.signedDistance == b.signedDistance);
            PP_REQUIRE(a.fog.start == b.fog.start);
            PP_REQUIRE(a.fog.end == b.fog.end);
            PP_REQUIRE(a.farClip == b.farClip);
            PP_REQUIRE(pp::evaluateBoundaryWallOpacity(uShape, wallWidth, p).opacity ==
                       pp::evaluateBoundaryWallOpacity(polyRot, wallWidth, p).opacity);
        }
    }

    // 4. Exact 90-degree rigid rotation invariance (exact in IEEE-754 float).
    auto rot90 = [](pp::BoundaryPoint2D pt) {
        return pp::BoundaryPoint2D{-pt.y, pt.x};
    };
    std::vector<pp::BoundaryPoint2D> rot90Verts;
    rot90Verts.reserve(baseVerts.size());
    for (const pp::BoundaryPoint2D& v : baseVerts) {
        rot90Verts.push_back(rot90(v));
    }
    const pp::BoundaryZonePolygon uShapeRot90(rot90Verts);
    for (const pp::BoundaryPoint2D& p : probePoints) {
        const pp::BoundaryViewFogResult a = pp::evaluateBoundaryViewFog(uShape, viewCfg, p);
        const pp::BoundaryViewFogResult b = pp::evaluateBoundaryViewFog(uShapeRot90, viewCfg, rot90(p));
        PP_REQUIRE(a.region == b.region);
        PP_REQUIRE(a.signedDistance == b.signedDistance);
        PP_REQUIRE(a.fog.start == b.fog.start);
        PP_REQUIRE(a.fog.end == b.fog.end);
        PP_REQUIRE(a.farClip == b.farClip);
        PP_REQUIRE(pp::evaluateBoundaryWallOpacity(uShape, wallWidth, p).opacity ==
                   pp::evaluateBoundaryWallOpacity(uShapeRot90, wallWidth, rot90(p)).opacity);
    }

    // 5. Exact large-offset rigid translation invariance (exact in IEEE-754 float for integer coords).
    auto translateLarge = [](pp::BoundaryPoint2D pt) {
        return pp::BoundaryPoint2D{pt.x + 100000.f, pt.y - 100000.f};
    };
    std::vector<pp::BoundaryPoint2D> transVerts;
    transVerts.reserve(baseVerts.size());
    for (const pp::BoundaryPoint2D& v : baseVerts) {
        transVerts.push_back(translateLarge(v));
    }
    const pp::BoundaryZonePolygon uShapeTranslated(transVerts);
    for (const pp::BoundaryPoint2D& p : probePoints) {
        const pp::BoundaryViewFogResult a = pp::evaluateBoundaryViewFog(uShape, viewCfg, p);
        const pp::BoundaryViewFogResult b = pp::evaluateBoundaryViewFog(uShapeTranslated, viewCfg, translateLarge(p));
        PP_REQUIRE(a.region == b.region);
        PP_REQUIRE(a.signedDistance == b.signedDistance);
        PP_REQUIRE(a.fog.start == b.fog.start);
        PP_REQUIRE(a.fog.end == b.fog.end);
        PP_REQUIRE(a.farClip == b.farClip);
        PP_REQUIRE(pp::evaluateBoundaryWallOpacity(uShape, wallWidth, p).opacity ==
                   pp::evaluateBoundaryWallOpacity(uShapeTranslated, wallWidth, translateLarge(p)).opacity);
    }

    // 6. General rigid translation + rotation invariance.
    const double angle = 0.6457718232379019; // 37 degrees
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    const double tx = 1234.25;
    const double ty = -2345.5;
    auto xform = [&](pp::BoundaryPoint2D pt) {
        const double rx = c * static_cast<double>(pt.x) - s * static_cast<double>(pt.y) + tx;
        const double ry = s * static_cast<double>(pt.x) + c * static_cast<double>(pt.y) + ty;
        return pp::BoundaryPoint2D{static_cast<float>(rx), static_cast<float>(ry)};
    };
    std::vector<pp::BoundaryPoint2D> xformVerts;
    xformVerts.reserve(baseVerts.size());
    for (const pp::BoundaryPoint2D& v : baseVerts) {
        xformVerts.push_back(xform(v));
    }
    const pp::BoundaryZonePolygon uShapeXform(xformVerts);
    for (const pp::BoundaryPoint2D& p : probePoints) {
        const pp::BoundaryViewFogResult a = pp::evaluateBoundaryViewFog(uShape, viewCfg, p);
        const pp::BoundaryViewFogResult b = pp::evaluateBoundaryViewFog(uShapeXform, viewCfg, xform(p));
        const pp::BoundaryWallSample wa = pp::evaluateBoundaryWallOpacity(uShape, wallWidth, p);
        const pp::BoundaryWallSample wb = pp::evaluateBoundaryWallOpacity(uShapeXform, wallWidth, xform(p));
        PP_REQUIRE_NEAR(b.signedDistance, a.signedDistance, 5e-3f);
        PP_REQUIRE_NEAR(b.boundaryDistance, a.boundaryDistance, 5e-3f);
        PP_REQUIRE_NEAR(b.blendFactor, a.blendFactor, 5e-4f);
        PP_REQUIRE_NEAR(b.fog.start, a.fog.start, 5e-2f);
        PP_REQUIRE_NEAR(b.fog.end, a.fog.end, 5e-2f);
        PP_REQUIRE_NEAR(b.farClip, a.farClip, 5e-2f);
        PP_REQUIRE_NEAR(wb.opacity, wa.opacity, 5e-4f);
    }

    // 7. Collinear seam subdivision invariance.
    const pp::BoundaryZonePolygon subdividedU({
        {0.f, 0.f},
        {200.f, 0.f}, // collinear seam on bottom edge
        {400.f, 0.f},
        {400.f, 200.f}, // collinear seam on right edge
        {400.f, 400.f},
        {300.f, 400.f},
        {300.f, 250.f}, // collinear seam on inner bay wall
        {300.f, 100.f},
        {200.f, 100.f}, // collinear seam on bay floor
        {100.f, 100.f},
        {100.f, 400.f},
        {0.f, 400.f},
        {0.f, 200.f}, // collinear seam on closing edge
    });
    for (const pp::BoundaryPoint2D& p : probePoints) {
        const pp::BoundaryViewFogResult a = pp::evaluateBoundaryViewFog(uShape, viewCfg, p);
        const pp::BoundaryViewFogResult b = pp::evaluateBoundaryViewFog(subdividedU, viewCfg, p);
        PP_REQUIRE(a.region == b.region);
        PP_REQUIRE(a.signedDistance == b.signedDistance);
        PP_REQUIRE(a.fog.start == b.fog.start);
        PP_REQUIRE(a.fog.end == b.fog.end);
        PP_REQUIRE(a.farClip == b.farClip);
        PP_REQUIRE(pp::evaluateBoundaryWallOpacity(uShape, wallWidth, p).opacity ==
                   pp::evaluateBoundaryWallOpacity(subdividedU, wallWidth, p).opacity);
    }
}

void testBadInputs() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // Invalid polygons.
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({}));
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({{0.f, 0.f}}));
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({{0.f, 0.f}, {10.f, 0.f}}));
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({{qnan, 0.f}, {10.f, 0.f}, {0.f, 10.f}}));
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({{0.f, 0.f}, {inf, 0.f}, {0.f, 10.f}}));
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({{0.f, 0.f}, {0.f, -inf}, {10.f, 10.f}}));

    // Duplicate consecutive vertex (zero-length edge).
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({{0.f, 0.f}, {10.f, 0.f}, {10.f, 0.f}, {0.f, 10.f}}));
    // Duplicate non-consecutive vertex (pinched figure-8).
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({
        {0.f, 0.f}, {10.f, 0.f}, {5.f, 5.f}, {10.f, 10.f}, {0.f, 10.f}, {5.f, 5.f},
    }));
    // Self-intersecting hourglass / bowtie.
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({{0.f, 0.f}, {10.f, 10.f}, {10.f, 0.f}, {0.f, 10.f}}));
    // Non-adjacent vertex touching another edge (T-junction).
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({
        {0.f, 0.f}, {10.f, 0.f}, {10.f, 10.f}, {5.f, 0.f}, {0.f, 10.f},
    }));
    // 180-degree collinear fold-back spike.
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({
        {0.f, 0.f}, {10.f, 0.f}, {5.f, 0.f}, {5.f, 10.f}, {0.f, 10.f},
    }));
    // All-collinear zero-area polygon.
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({{0.f, 0.f}, {5.f, 5.f}, {10.f, 10.f}}));

    // Invalid fog ranges, colors, widths, and query points.
    const pp::BoundaryZonePolygon square = makeSquarePolygon(100.f);
    const pp::BoundaryViewFogConfig validCfg = makeSyntheticViewConfig();

    auto badCfg = [&](auto mutate) {
        pp::BoundaryViewFogConfig c = validCfg;
        mutate(c);
        PP_REQUIRE_THROWS(pp::evaluateBoundaryViewFog(square, c, {0.f, 0.f}));
        PP_REQUIRE_THROWS(pp::BoundaryFogPolicy(square, c, 20.f));
    };

    badCfg([&](auto& c) { c.original.fogStart = -1.f; });
    badCfg([&](auto& c) { c.original.fogStart = qnan; });
    badCfg([&](auto& c) { c.original.fogEnd = c.original.fogStart; });
    badCfg([&](auto& c) { c.original.fogEnd = c.original.fogStart - 1.f; });
    badCfg([&](auto& c) { c.original.farClip = c.original.fogEnd - 0.5f; });
    badCfg([&](auto& c) { c.original.farClip = inf; });
    badCfg([&](auto& c) { c.custom.fogStart = -0.01f; });
    badCfg([&](auto& c) { c.custom.fogEnd = c.custom.fogStart; });
    badCfg([&](auto& c) { c.custom.farClip = c.custom.fogEnd - 1.f; });
    badCfg([&](auto& c) { c.custom.fogEnd = qnan; });
    badCfg([&](auto& c) { c.color = {-0.1f, 0.5f, 0.5f}; });
    badCfg([&](auto& c) { c.color = {0.5f, 1.01f, 0.5f}; });
    badCfg([&](auto& c) { c.color = {0.5f, 0.5f, qnan}; });
    badCfg([&](auto& c) { c.blendWidth = 0.f; });
    badCfg([&](auto& c) { c.blendWidth = -10.f; });
    badCfg([&](auto& c) { c.blendWidth = inf; });
    badCfg([&](auto& c) { c.blendWidth = qnan; });

    PP_REQUIRE_THROWS(pp::evaluateBoundaryWallOpacity(square, 0.f, {0.f, 0.f}));
    PP_REQUIRE_THROWS(pp::evaluateBoundaryWallOpacity(square, -5.f, {0.f, 0.f}));
    PP_REQUIRE_THROWS(pp::evaluateBoundaryWallOpacity(square, qnan, {0.f, 0.f}));
    PP_REQUIRE_THROWS(pp::evaluateBoundaryWallOpacity(square, inf, {0.f, 0.f}));
    PP_REQUIRE_THROWS(pp::BoundaryFogPolicy(square, validCfg, 0.f));
    PP_REQUIRE_THROWS(pp::BoundaryFogPolicy(square, validCfg, -1.f));

    PP_REQUIRE_THROWS(square.measureDistance({qnan, 0.f}));
    PP_REQUIRE_THROWS(square.measureDistance({0.f, inf}));
    PP_REQUIRE_THROWS(pp::evaluateBoundaryViewFog(square, validCfg, {-inf, 0.f}));
    PP_REQUIRE_THROWS(pp::evaluateBoundaryWallOpacity(square, 20.f, {0.f, qnan}));

    pp::FogParams badFog{true, 50.f, 50.f, {0.5f, 0.5f, 0.5f}};
    PP_REQUIRE_THROWS(pp::evaluateLinearFogOpacity(badFog, 10.f));
    pp::FogParams okFog{true, 20.f, 80.f, {0.5f, 0.5f, 0.5f}};
    PP_REQUIRE_THROWS(pp::evaluateLinearFogOpacity(okFog, -1.f));
    PP_REQUIRE_THROWS(pp::evaluateLinearFogOpacity(okFog, qnan));
    PP_REQUIRE_THROWS(pp::combineBoundaryFogOpacity(-0.01f, 0.5f));
    PP_REQUIRE_THROWS(pp::combineBoundaryFogOpacity(0.5f, 1.01f));
    PP_REQUIRE_THROWS(pp::combineBoundaryFogOpacity(qnan, 0.5f));
    PP_REQUIRE_THROWS(pp::combineBoundaryFogOpacity(0.5f, inf));
}

void testInteriorAndExterior() {
    // Right triangle (0,0)-(300,0)-(0,400): hypotenuse length 500.
    const pp::BoundaryZonePolygon tri({
        {0.f, 0.f},
        {300.f, 0.f},
        {0.f, 400.f},
    });
    const pp::BoundaryViewFogConfig cfg = makeSyntheticViewConfig();
    const float wallWidth = 50.f;

    // Incenter of 3-4-5 triangle with legs 300, 400 is at (100, 100) with exact radius 100.
    const pp::BoundaryDistanceSample incenter = tri.measureDistance({100.f, 100.f});
    PP_REQUIRE(incenter.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(incenter.signedDistance, 100.f, 1e-4f);
    PP_REQUIRE_NEAR(incenter.boundaryDistance, 100.f, 1e-4f);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(tri, wallWidth, {100.f, 100.f}).opacity == 0.f);

    // Near-boundary interior points (1e-3 inside and 2 units inside bottom edge).
    const pp::BoundaryDistanceSample nearIn = tri.measureDistance({100.f, 1e-3f});
    PP_REQUIRE(nearIn.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(nearIn.signedDistance, 1e-3f, 1e-6f);
    const float nearInWall = pp::evaluateBoundaryWallOpacity(tri, wallWidth, {100.f, 1e-3f}).opacity;
    PP_REQUIRE(nearInWall <= 1.f && nearInWall > 0.9999f);
    const float bandInWall = pp::evaluateBoundaryWallOpacity(tri, wallWidth, {100.f, 2.f}).opacity;
    PP_REQUIRE(bandInWall > 0.f && bandInWall < 1.f);

    // Near-boundary exterior point (1e-3 outside bottom edge).
    const pp::BoundaryDistanceSample nearOut = tri.measureDistance({100.f, -1e-3f});
    PP_REQUIRE(nearOut.region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE_NEAR(nearOut.signedDistance, -1e-3f, 1e-6f);
    PP_REQUIRE(nearOut.boundaryDistance == 0.f);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(tri, wallWidth, {100.f, -1e-3f}).opacity == 1.f);

    // Exterior point strictly inside the triangle's AABB [0,300] x [0,400]: (250, 350).
    // Perpendicular distance to hypotenuse 4x + 3y - 1200 = 0 is |1000 + 1050 - 1200| / 5 = 170.
    const pp::BoundaryDistanceSample aabbExt = tri.measureDistance({250.f, 350.f});
    PP_REQUIRE(aabbExt.region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE_NEAR(aabbExt.signedDistance, -170.f, 1e-4f);
    PP_REQUIRE(aabbExt.boundaryDistance == 0.f);
    const pp::BoundaryViewFogResult extView = pp::evaluateBoundaryViewFog(tri, cfg, {250.f, 350.f});
    PP_REQUIRE(extView.fog.start == cfg.original.fogStart);
    PP_REQUIRE(extView.fog.end == cfg.original.fogEnd);
    PP_REQUIRE(extView.farClip == cfg.original.farClip);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(tri, wallWidth, {250.f, 350.f}).opacity == 1.f);

    // Exterior point whose nearest boundary feature is vertex (0, 0): (-30, -40) -> distance 50.
    const pp::BoundaryDistanceSample cornerExt = tri.measureDistance({-30.f, -40.f});
    PP_REQUIRE(cornerExt.region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE_NEAR(cornerExt.signedDistance, -50.f, 1e-4f);
    PP_REQUIRE(cornerExt.boundaryDistance == 0.f);
}

void testSeams() {
    const pp::BoundaryZonePolygon uShape = makeUShapePolygon();
    const pp::BoundaryViewFogConfig cfg = makeSyntheticViewConfig();
    const float wallWidth = 75.f;

    // 1. Closing edge seam (v[7]=(0,400) -> v[0]=(0,0)).
    PP_REQUIRE(uShape.measureDistance({0.f, 200.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(uShape.measureDistance({10.f, 200.f}).region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(uShape.measureDistance({10.f, 200.f}).signedDistance, 10.f, 1e-5f);
    PP_REQUIRE(uShape.measureDistance({-10.f, 200.f}).region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE_NEAR(uShape.measureDistance({-10.f, 200.f}).signedDistance, -10.f, 1e-5f);

    // 2. Horizontal scanline seams at exact vertex & horizontal-edge y coordinates.
    // At y = 100 (exact bay floor horizontal edge and both reflex vertices (100,100) and (300,100)):
    PP_REQUIRE(uShape.measureDistance({-20.f, 100.f}).region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(uShape.measureDistance({0.f, 100.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(uShape.measureDistance({50.f, 100.f}).region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(uShape.measureDistance({50.f, 100.f}).signedDistance, 50.f, 1e-5f);
    PP_REQUIRE(uShape.measureDistance({100.f, 100.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(uShape.measureDistance({200.f, 100.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(uShape.measureDistance({300.f, 100.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(uShape.measureDistance({350.f, 100.f}).region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(uShape.measureDistance({350.f, 100.f}).signedDistance, 50.f, 1e-5f);
    PP_REQUIRE(uShape.measureDistance({400.f, 100.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(uShape.measureDistance({420.f, 100.f}).region == pp::BoundaryRegion::Exterior);

    // At y = 400 (top mouth horizontal edges (0,400)-(100,400) and (300,400)-(400,400)):
    PP_REQUIRE(uShape.measureDistance({-10.f, 400.f}).region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(uShape.measureDistance({50.f, 400.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(uShape.measureDistance({200.f, 400.f}).region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(uShape.measureDistance({350.f, 400.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(uShape.measureDistance({410.f, 400.f}).region == pp::BoundaryRegion::Exterior);

    // 3. Scanline passing through slanted local-min / local-max / monotonic vertices.
    const pp::BoundaryZonePolygon diamondNotch({
        {0.f, 100.f},   // left vertex at y=100
        {100.f, 0.f},   // bottom vertex
        {200.f, 100.f}, // right vertex at y=100
        {150.f, 150.f},
        {100.f, 100.f}, // concave local-min vertex at y=100
        {50.f, 150.f},
    });
    PP_REQUIRE(diamondNotch.measureDistance({-10.f, 100.f}).region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(diamondNotch.measureDistance({0.f, 100.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(diamondNotch.measureDistance({50.f, 100.f}).region == pp::BoundaryRegion::Interior);
    PP_REQUIRE(diamondNotch.measureDistance({100.f, 100.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(diamondNotch.measureDistance({150.f, 100.f}).region == pp::BoundaryRegion::Interior);
    PP_REQUIRE(diamondNotch.measureDistance({200.f, 100.f}).region == pp::BoundaryRegion::Boundary);
    PP_REQUIRE(diamondNotch.measureDistance({210.f, 100.f}).region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(diamondNotch.measureDistance({100.f, 120.f}).region == pp::BoundaryRegion::Exterior);

    // 4. Continuity across policy transition seams (d=0, d=blendWidth, d=wallWidth)
    // and independence when blendWidth > wallWidth vs blendWidth < wallWidth.
    const pp::BoundaryZonePolygon bigSquare = makeSquarePolygon(500.f);
    const pp::BoundaryFogPolicy bigSquarePolicy(bigSquare, cfg, wallWidth);
    const float eps = 0.05f;
    // Seam at d = 0 (boundary):
    const float blendOut = bigSquarePolicy.evaluateViewFog({-500.f - eps, 0.f}).blendFactor;
    const float blendZero = bigSquarePolicy.evaluateViewFog({-500.f, 0.f}).blendFactor;
    const float blendIn = bigSquarePolicy.evaluateViewFog({-500.f + eps, 0.f}).blendFactor;
    PP_REQUIRE(blendOut == 0.f && blendZero == 0.f);
    PP_REQUIRE(blendIn >= 0.f && blendIn < 1e-4f);
    const float wallOut = bigSquarePolicy.evaluateWallOpacity({-500.f - eps, 0.f}).opacity;
    const float wallZero = bigSquarePolicy.evaluateWallOpacity({-500.f, 0.f}).opacity;
    const float wallIn = bigSquarePolicy.evaluateWallOpacity({-500.f + eps, 0.f}).opacity;
    PP_REQUIRE(wallOut == 1.f && wallZero == 1.f);
    PP_REQUIRE(wallIn <= 1.f && wallIn > 1.f - 1e-4f);

    // Seam at d = blendWidth (180):
    const float blendBelow = bigSquarePolicy.evaluateViewFog({-500.f + cfg.blendWidth - eps, 0.f}).blendFactor;
    const float blendAt = bigSquarePolicy.evaluateViewFog({-500.f + cfg.blendWidth, 0.f}).blendFactor;
    const float blendAbove = bigSquarePolicy.evaluateViewFog({-500.f + cfg.blendWidth + eps, 0.f}).blendFactor;
    PP_REQUIRE(blendAt == 1.f && blendAbove == 1.f);
    PP_REQUIRE_NEAR(blendBelow, 1.f, 1e-4f);

    // Seam at d = wallWidth (75):
    const float wallBelow = bigSquarePolicy.evaluateWallOpacity({-500.f + wallWidth - eps, 0.f}).opacity;
    const float wallAt = bigSquarePolicy.evaluateWallOpacity({-500.f + wallWidth, 0.f}).opacity;
    const float wallAbove = bigSquarePolicy.evaluateWallOpacity({-500.f + wallWidth + eps, 0.f}).opacity;
    PP_REQUIRE(wallAt == 0.f && wallAbove == 0.f);
    PP_REQUIRE_NEAR(wallBelow, 0.f, 1e-4f);

    // Case where wallWidth > blendWidth:
    const pp::BoundaryFogPolicy wideWallPolicy(bigSquare, cfg, 260.f);
    const pp::BoundaryPoint2D midSeam{-500.f + 200.f, 0.f}; // d=200: > blendWidth (180), < wallWidth (260)
    const pp::BoundaryViewFogResult midView = wideWallPolicy.evaluateViewFog(midSeam);
    const pp::BoundaryWallSample midWall = wideWallPolicy.evaluateWallOpacity(midSeam);
    PP_REQUIRE(midView.blendFactor == 1.f);
    PP_REQUIRE(midView.fog.start == cfg.custom.fogStart);
    PP_REQUIRE(midWall.opacity > 0.f && midWall.opacity < 1.f);
}

void testConcavePolygons() {
    const pp::BoundaryViewFogConfig cfg = makeSyntheticViewConfig();
    const float wallWidth = 80.f;

    // 1. L-shape reflex corner distance:
    // Point (170, 160) is inside the L-shape; nearest boundary feature is reflex vertex (200, 200)
    // at exact Euclidean distance hypot(30, 40) = 50 (closer than x=0 at 170 and y=0 at 160).
    const pp::BoundaryZonePolygon lShape = makeLShapePolygon();
    const pp::BoundaryDistanceSample reflexProbe = lShape.measureDistance({170.f, 160.f});
    PP_REQUIRE(reflexProbe.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(reflexProbe.signedDistance, 50.f, 1e-4f);
    PP_REQUIRE_NEAR(reflexProbe.boundaryDistance, 50.f, 1e-4f);

    const pp::BoundaryViewFogResult reflexView = pp::evaluateBoundaryViewFog(lShape, cfg, {170.f, 160.f});
    PP_REQUIRE(reflexView.blendFactor > 0.f && reflexView.blendFactor < 1.f);
    PP_REQUIRE(reflexView.fog.start > cfg.original.fogStart && reflexView.fog.start < cfg.custom.fogStart);
    const pp::BoundaryWallSample reflexWall = pp::evaluateBoundaryWallOpacity(lShape, wallWidth, {170.f, 160.f});
    PP_REQUIRE(reflexWall.opacity > 0.f && reflexWall.opacity < 1.f);

    // Point (300, 300) is inside L-shape AABB [0,500]^2 but outside in the concave cutout.
    const pp::BoundaryDistanceSample cutoutProbe = lShape.measureDistance({300.f, 300.f});
    PP_REQUIRE(cutoutProbe.region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE_NEAR(cutoutProbe.signedDistance, -100.f, 1e-4f);
    PP_REQUIRE(cutoutProbe.boundaryDistance == 0.f);
    const pp::BoundaryViewFogResult cutoutView = pp::evaluateBoundaryViewFog(lShape, cfg, {300.f, 300.f});
    PP_REQUIRE(cutoutView.fog.start == cfg.original.fogStart);
    PP_REQUIRE(cutoutView.fog.end == cfg.original.fogEnd);
    PP_REQUIRE(cutoutView.farClip == cfg.original.farClip);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(lShape, wallWidth, {300.f, 300.f}).opacity == 1.f);

    // 2. U-shape cross-bay horizontal traversal at y = 250 from left arm -> bay -> right arm.
    const pp::BoundaryZonePolygon uShape = makeUShapePolygon();
    const pp::BoundaryFogPolicy uPolicy(uShape, cfg, 40.f);

    // Left arm center (50, 250): distance 50 to both x=0 and x=100 walls -> wallOpacity == 0.
    const pp::BoundaryDistanceSample leftArm = uPolicy.measureDistance({50.f, 250.f});
    PP_REQUIRE(leftArm.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(leftArm.signedDistance, 50.f, 1e-4f);
    PP_REQUIRE(uPolicy.evaluateWallOpacity({50.f, 250.f}).opacity == 0.f);

    // Across the entire bay x in [100, 300] at y = 250: wallOpacity must be exact 1.0, view fog exact original.
    for (int xi = 100; xi <= 300; xi += 10) {
        const pp::BoundaryPoint2D bayPt{static_cast<float>(xi), 250.f};
        const pp::BoundaryViewFogResult v = uPolicy.evaluateViewFog(bayPt);
        const pp::BoundaryWallSample w = uPolicy.evaluateWallOpacity(bayPt);
        PP_REQUIRE(v.region != pp::BoundaryRegion::Interior);
        PP_REQUIRE(v.boundaryDistance == 0.f);
        PP_REQUIRE(v.fog.start == cfg.original.fogStart);
        PP_REQUIRE(v.fog.end == cfg.original.fogEnd);
        PP_REQUIRE(v.farClip == cfg.original.farClip);
        PP_REQUIRE(w.opacity == 1.f);
    }

    // Right arm center (350, 250): symmetric to left arm.
    const pp::BoundaryDistanceSample rightArm = uPolicy.measureDistance({350.f, 250.f});
    PP_REQUIRE(rightArm.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(rightArm.signedDistance, 50.f, 1e-4f);
    PP_REQUIRE(uPolicy.evaluateWallOpacity({350.f, 250.f}).opacity == 0.f);

    // 3. Double-notched concave polygon with slanted bay walls.
    const pp::BoundaryZonePolygon comb({
        {0.f, 0.f},
        {600.f, 0.f},
        {600.f, 300.f},
        {480.f, 300.f},
        {420.f, 150.f},
        {360.f, 300.f},
        {240.f, 300.f},
        {180.f, 150.f},
        {120.f, 300.f},
        {0.f, 300.f},
    });
    // Inside both V-notches: strictly exterior wall.
    PP_REQUIRE(comb.measureDistance({180.f, 220.f}).region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(comb.measureDistance({420.f, 220.f}).region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(comb, 30.f, {180.f, 220.f}).opacity == 1.f);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(comb, 30.f, {420.f, 220.f}).opacity == 1.f);

    // Below reflex tip (180, 150) at (180, 120): exact distance 30 to tip (180, 150).
    const pp::BoundaryDistanceSample belowTip = comb.measureDistance({180.f, 120.f});
    PP_REQUIRE(belowTip.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(belowTip.signedDistance, 30.f, 1e-4f);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(comb, 30.f, {180.f, 120.f}).opacity == 0.f);

    // Middle tooth interior (300, 220) is interior.
    PP_REQUIRE(comb.measureDistance({300.f, 220.f}).region == pp::BoundaryRegion::Interior);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(comb, 30.f, {300.f, 220.f}).opacity == 0.f);
}

void testNumericalRobustnessRegressions() {
    const pp::BoundaryViewFogConfig cfg = makeSyntheticViewConfig();

    // 1. Exact orient2d sign in winding-number classification (prevents sign flip from double
    //    subtraction/multiplication rounding on large-scale slanted edges).
    const float aNeg = -3.f * std::ldexp(1.f, -28);
    const float p25 = std::ldexp(1.f, 25);
    const float p25Minus = p25 - std::ldexp(1.f, 10);
    const pp::BoundaryZonePolygon slantedTri({
        {aNeg, 0.f},
        {p25, p25},
        {0.f, p25},
    });
    const pp::BoundaryZonePolygon slantedTriCW({
        {0.f, p25},
        {p25, p25},
        {aNeg, 0.f},
    });
    const pp::BoundaryPoint2D extNearSlanted{p25Minus, p25Minus};
    const pp::BoundaryDistanceSample extSample = slantedTri.measureDistance(extNearSlanted);
    const pp::BoundaryDistanceSample extSampleCW = slantedTriCW.measureDistance(extNearSlanted);
    const float expectedExtDist = static_cast<float>(
        (3.0 * std::ldexp(1.0, -18)) /
        std::hypot(static_cast<double>(p25) - static_cast<double>(aNeg), static_cast<double>(p25)));
    PP_REQUIRE(extSample.region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(extSample.signedDistance < 0.f);
    PP_REQUIRE(extSample.boundaryDistance == 0.f);
    PP_REQUIRE_NEAR(extSample.signedDistance, -expectedExtDist, 1e-16f);
    PP_REQUIRE(extSampleCW.region == extSample.region);
    PP_REQUIRE(extSampleCW.signedDistance == extSample.signedDistance);
    PP_REQUIRE(extSampleCW.boundaryDistance == extSample.boundaryDistance);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(slantedTri, 50.f, extNearSlanted).opacity == 1.f);
    const pp::BoundaryViewFogResult extView = pp::evaluateBoundaryViewFog(slantedTri, cfg, extNearSlanted);
    PP_REQUIRE(extView.fog.start == cfg.original.fogStart);
    PP_REQUIRE(extView.fog.end == cfg.original.fogEnd);
    PP_REQUIRE(extView.farClip == cfg.original.farClip);

    // 2. Exact orient2d in polygon validation: reject crossing quad, non-adjacent T-junction,
    //    and 180-degree collinear fold-back that naive double cross products misclassify.
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({
        {aNeg, 0.f},
        {p25, p25},
        {p25Minus, p25Minus},
        {0.f, p25},
    }));

    const float t0 = std::ldexp(1.f, -27);
    const float t1 = std::ldexp(1.f, 25);
    const float tMid = std::ldexp(1.f, 24);
    const float tFold = 3.f * std::ldexp(1.f, 23);
    // Vertex (tMid, 5*tMid) lies strictly on exact line y = 5x between V0 and V1 (T-junction).
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({
        {t0, 5.f * t0},
        {t1, 5.f * t1},
        {0.f, 5.f * t1},
        {tMid, 5.f * tMid},
        {0.f, 0.f},
    }));
    // Edge V1->V2 folds 180 degrees straight back along V0->V1 on exact line y = 5x.
    PP_REQUIRE_THROWS(pp::BoundaryZonePolygon({
        {t0, 5.f * t0},
        {t1, 5.f * t1},
        {tFold, 5.f * tFold},
        {std::ldexp(1.f, 26), 0.f},
    }));

    // 3. Valid thin acute triangles and exact signedArea / off-edge classification where naive
    //    double orient2d and shoelace cancel to zero or flip sign.
    const float eps20 = std::ldexp(1.f, -20);
    const float p20 = std::ldexp(1.f, 20);
    const float p20Plus1 = p20 + 1.f;
    const pp::BoundaryZonePolygon thinCW({
        {eps20, 0.f},
        {p20, p20},
        {p20Plus1, p20Plus1},
    });
    const pp::BoundaryZonePolygon thinCCW({
        {eps20, 0.f},
        {p20Plus1, p20Plus1},
        {p20, p20},
    });
    PP_REQUIRE(thinCW.signedArea() < 0.0);
    PP_REQUIRE(thinCCW.signedArea() > 0.0);
    PP_REQUIRE(std::abs(thinCW.signedArea() + thinCCW.signedArea()) == 0.0);
    PP_REQUIRE(std::abs(thinCCW.signedArea() - std::ldexp(1.0, -21)) <= 1e-18);

    const pp::BoundaryZonePolygon thinNeg({
        {aNeg, 0.f},
        {p25, p25},
        {p25Minus, p25Minus},
    });
    PP_REQUIRE(thinNeg.signedArea() < 0.0);
    PP_REQUIRE(std::abs(thinNeg.signedArea() + 3.0 * std::ldexp(1.0, -19)) <= 1e-18);

    // Query (2^20, 2^20) is strictly off edge (2^-20, 0)->(2^20+1, 2^20+1), not Boundary.
    const pp::BoundaryZonePolygon upperSplit({
        {eps20, 0.f},
        {p20Plus1, p20Plus1},
        {0.f, p20Plus1},
    });
    const pp::BoundaryZonePolygon lowerSplit({
        {eps20, 0.f},
        {p20Plus1, 0.f},
        {p20Plus1, p20Plus1},
    });
    const pp::BoundaryDistanceSample offEdgeIn = upperSplit.measureDistance({p20, p20});
    const pp::BoundaryDistanceSample offEdgeOut = lowerSplit.measureDistance({p20, p20});
    PP_REQUIRE(offEdgeIn.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE(offEdgeIn.signedDistance > 0.f);
    PP_REQUIRE(offEdgeIn.boundaryDistance == offEdgeIn.signedDistance);
    PP_REQUIRE(offEdgeOut.region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(offEdgeOut.signedDistance < 0.f);
    PP_REQUIRE(offEdgeOut.boundaryDistance == 0.f);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(lowerSplit, 20.f, {p20, p20}).opacity == 1.f);

    // 4. Cancellation-free point-to-segment distance on long edges, shallow slopes, and near endpoint B.
    const pp::BoundaryZonePolygon longDiag({
        {-1e20f, -1e20f},
        {1e20f, 1e20f},
        {-1e20f, 1e20f},
    });
    const float invSqrt2 = static_cast<float>(1.0 / std::sqrt(2.0));
    const pp::BoundaryDistanceSample diagIn = longDiag.measureDistance({1.f, 2.f});
    const pp::BoundaryDistanceSample diagOut = longDiag.measureDistance({2.f, 1.f});
    const pp::BoundaryDistanceSample diagFine = longDiag.measureDistance({1000.f, 1000.1f});
    const float expectedFine = static_cast<float>((static_cast<double>(1000.1f) - 1000.0) / std::sqrt(2.0));
    PP_REQUIRE(diagIn.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(diagIn.signedDistance, invSqrt2, 1e-6f);
    PP_REQUIRE(diagOut.region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE_NEAR(diagOut.signedDistance, -invSqrt2, 1e-6f);
    PP_REQUIRE(diagFine.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(diagFine.signedDistance, expectedFine, 1e-6f);

    // Shallow offset edge where naive projection (cy = ay + t*aby) collapsed distance to 0.0.
    const pp::BoundaryZonePolygon shallowExt({
        {0.f, 1.f},
        {1e20f, 2.f},
        {0.f, 1e20f},
    });
    const pp::BoundaryZonePolygon shallowInt({
        {0.f, 1.f},
        {1e20f, 2.f},
        {1e20f, -1e20f},
    });
    const float expectedShallow = static_cast<float>(
        static_cast<double>(1e-10f) / static_cast<double>(1e20f));
    const pp::BoundaryDistanceSample shOut = shallowExt.measureDistance({1e-10f, 1.f});
    const pp::BoundaryDistanceSample shIn = shallowInt.measureDistance({1e-10f, 1.f});
    PP_REQUIRE(shOut.region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(shOut.signedDistance < 0.f);
    PP_REQUIRE_NEAR(shOut.signedDistance, -expectedShallow, 1e-35f);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(shallowExt, 10.f, {1e-10f, 1.f}).opacity == 1.f);
    PP_REQUIRE(shIn.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE(shIn.signedDistance > 0.f);
    PP_REQUIRE_NEAR(shIn.signedDistance, expectedShallow, 1e-35f);

    // Long horizontal edge where naive dot >= abLenSq snapped interior projection to endpoint B.
    const pp::BoundaryZonePolygon longHoriz({
        {-1e16f, 0.f},
        {0.f, 0.f},
        {-1e16f, 1e16f},
    });
    const pp::BoundaryDistanceSample horizIn = longHoriz.measureDistance({-1.f, 0.1f});
    const pp::BoundaryDistanceSample horizOut = longHoriz.measureDistance({-1.f, -0.1f});
    PP_REQUIRE(horizIn.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE_NEAR(horizIn.signedDistance, 0.1f, 1e-6f);
    PP_REQUIRE(horizOut.region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE_NEAR(horizOut.signedDistance, -0.1f, 1e-6f);

    // 5. Subnormal distance underflow preserves strict region/sign invariants.
    const float minPosFloat = (std::numeric_limits<float>::denorm_min)();
    const pp::BoundaryZonePolygon subExt({
        {0.f, 0.f},
        {1e20f, 1e-26f},
        {0.f, 1e20f},
    });
    const pp::BoundaryZonePolygon subInt({
        {0.f, 0.f},
        {1e20f, -1e-26f},
        {0.f, 1e20f},
    });
    const pp::BoundaryDistanceSample subOutSample = subExt.measureDistance({1.f, 0.f});
    const pp::BoundaryDistanceSample subInSample = subInt.measureDistance({1.f, 0.f});
    PP_REQUIRE(subOutSample.region == pp::BoundaryRegion::Exterior);
    PP_REQUIRE(subOutSample.signedDistance == -minPosFloat);
    PP_REQUIRE(subOutSample.signedDistance < 0.f);
    PP_REQUIRE(subOutSample.boundaryDistance == 0.f);
    PP_REQUIRE(pp::evaluateBoundaryWallOpacity(subExt, 10.f, {1.f, 0.f}).opacity == 1.f);
    PP_REQUIRE(subInSample.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE(subInSample.signedDistance == minPosFloat);
    PP_REQUIRE(subInSample.signedDistance > 0.f);
    PP_REQUIRE(subInSample.boundaryDistance == subInSample.signedDistance);

    // 6. Fog range inverse-span validation parity with pp::validateFog and extreme range blending.
    const pp::BoundaryZonePolygon square = makeSquarePolygon(500.f);
    PP_REQUIRE_THROWS(pp::validateBoundaryFogRange(pp::BoundaryFogRange{0.f, 1e-40f, 1.f}));
    PP_REQUIRE_THROWS(pp::evaluateLinearFogOpacity(
        pp::FogParams{true, 0.f, 1e-40f, {0.5f, 0.5f, 0.5f}}, 0.5f));
    {
        pp::BoundaryViewFogConfig subOrigCfg = cfg;
        subOrigCfg.original = pp::BoundaryFogRange{0.f, 1e-40f, 1.f};
        PP_REQUIRE_THROWS(pp::evaluateBoundaryViewFog(square, subOrigCfg, {0.f, 0.f}));
        PP_REQUIRE_THROWS(pp::BoundaryFogPolicy(square, subOrigCfg, 20.f));

        pp::BoundaryViewFogConfig subCustomCfg = cfg;
        subCustomCfg.custom = pp::BoundaryFogRange{0.f, 1e-40f, 1.f};
        PP_REQUIRE_THROWS(pp::evaluateBoundaryViewFog(square, subCustomCfg, {0.f, 0.f}));
        PP_REQUIRE_THROWS(pp::BoundaryFogPolicy(square, subCustomCfg, 20.f));
    }

    // Tight valid ranges near the float32 inverse-range limit and near FLT_MAX must always yield
    // fog parameters accepted by pp::validateFog across the entire blend band.
    const float baseTiny = std::ldexp(1.f, -106);
    const pp::BoundaryViewFogConfig tightCfg{
        pp::BoundaryFogRange{0.f, 5.f * std::ldexp(1.f, -130), 1.f},
        pp::BoundaryFogRange{baseTiny, baseTiny + 3.f * std::ldexp(1.f, -129), 1.f},
        {0.4f, 0.5f, 0.6f},
        200.f,
    };
    const float fmax = (std::numeric_limits<float>::max)();
    const float fmaxPrev = std::nextafter(fmax, 0.f);
    const pp::BoundaryViewFogConfig extremeCfg{
        pp::BoundaryFogRange{fmaxPrev, fmax, fmax},
        pp::BoundaryFogRange{10.f, 20.f, 30.f},
        {0.4f, 0.5f, 0.6f},
        200.f,
    };
    for (int i = 0; i <= 200; ++i) {
        const pp::BoundaryPoint2D p{-500.f + static_cast<float>(i), 0.f};
        const pp::BoundaryViewFogResult tightView = pp::evaluateBoundaryViewFog(square, tightCfg, p);
        pp::validateFog(tightView.fog);
        PP_REQUIRE(tightView.fog.start >= 0.f && tightView.fog.end > tightView.fog.start);
        PP_REQUIRE(std::isfinite(tightView.farClip) && tightView.farClip >= tightView.fog.end);

        const pp::BoundaryViewFogResult extremeView = pp::evaluateBoundaryViewFog(square, extremeCfg, p);
        pp::validateFog(extremeView.fog);
        PP_REQUIRE(extremeView.fog.start >= 0.f && extremeView.fog.end > extremeView.fog.start);
        PP_REQUIRE(std::isfinite(extremeView.farClip) && extremeView.farClip >= extremeView.fog.end);
    }

    // 7. Wall opacity precision near d == wallFadeWidth (no premature zero collapse) and exact symmetry.
    const pp::BoundaryZonePolygon unitBandBox({
        {0.f, 0.f},
        {2000.f, 0.f},
        {2000.f, 2000.f},
        {0.f, 2000.f},
    });
    const float bandWidth = 1000.f;
    const float dNearEnd = std::nextafter(bandWidth, 0.f);
    const pp::BoundaryWallSample nearEndWall =
        pp::evaluateBoundaryWallOpacity(unitBandBox, bandWidth, {dNearEnd, 1000.f});
    const double uRem = (static_cast<double>(bandWidth) - static_cast<double>(dNearEnd)) /
                        static_cast<double>(bandWidth);
    const float expectedNearEnd = static_cast<float>(uRem * uRem * uRem * (uRem * (6.0 * uRem - 15.0) + 10.0));
    PP_REQUIRE(nearEndWall.region == pp::BoundaryRegion::Interior);
    PP_REQUIRE(nearEndWall.opacity > 0.f);
    PP_REQUIRE_NEAR(nearEndWall.opacity, expectedNearEnd, 1e-26f);

    pp::BoundaryViewFogConfig symCfg = cfg;
    symCfg.blendWidth = bandWidth;
    const float dNearStart = bandWidth - dNearEnd;
    const pp::BoundaryViewFogResult symView =
        pp::evaluateBoundaryViewFog(unitBandBox, symCfg, {dNearStart, 1000.f});
    PP_REQUIRE(symView.blendFactor == nearEndWall.opacity);

    const float zeroCombined = pp::combineBoundaryFogOpacity(-0.f, -0.f);
    PP_REQUIRE(zeroCombined == 0.f && !std::signbit(zeroCombined));
}

void testBoundaryWallCamera() {
    pp::BoundaryViewFogConfig contactCfg{};
    contactCfg.original = pp::BoundaryFogRange{32.f, 96.f, 128.f};
    contactCfg.custom = pp::BoundaryFogRange{180.f, 460.f, 700.f};
    contactCfg.color = {0.42f, 0.51f, 0.47f};
    contactCfg.blendWidth = 120.f;
    const float wallWidth = 50.f;

    auto verifyPolygonCameras = [&](const std::vector<pp::BoundaryPoint2D>& vertsCCW,
                                    const std::vector<pp::BoundaryWallCamera>& expectedCCW) {
        const std::size_t n = vertsCCW.size();
        PP_REQUIRE(expectedCCW.size() == n);

        std::vector<pp::BoundaryPoint2D> vertsCW(vertsCCW.rbegin(), vertsCCW.rend());
        const pp::BoundaryZonePolygon polyCCW(vertsCCW);
        const pp::BoundaryZonePolygon polyCW(vertsCW);
        PP_REQUIRE(polyCCW.signedArea() > 0.0);
        PP_REQUIRE(polyCW.signedArea() < 0.0);

        const pp::BoundaryFogPolicy policyCCW(polyCCW, contactCfg, wallWidth);
        const pp::BoundaryFogPolicy policyCW(polyCW, contactCfg, wallWidth);

        for (std::size_t i = 0; i < n; ++i) {
            const pp::BoundaryWallCamera camCCW = pp::boundaryWallCamera(vertsCCW, i);
            const std::size_t cwIndex = (i + 1 == n) ? (n - 1) : (n - 2 - i);
            const pp::BoundaryWallCamera camCW = pp::boundaryWallCamera(vertsCW, cwIndex);
            const pp::BoundaryWallCamera& expected = expectedCCW[i];

            PP_REQUIRE(camCCW.eye.x == expected.eye.x);
            PP_REQUIRE(camCCW.eye.y == expected.eye.y);
            PP_REQUIRE_NEAR(camCCW.outward.x, expected.outward.x, 1e-6f);
            PP_REQUIRE_NEAR(camCCW.outward.y, expected.outward.y, 1e-6f);
            PP_REQUIRE_NEAR(std::hypot(camCCW.outward.x, camCCW.outward.y), 1.f, 1e-6f);

            if (expected.eye.x == 0.f) {
                PP_REQUIRE(!std::signbit(camCCW.eye.x));
            }
            if (expected.eye.y == 0.f) {
                PP_REQUIRE(!std::signbit(camCCW.eye.y));
            }
            if (expected.outward.x == 0.f) {
                PP_REQUIRE(camCCW.outward.x == 0.f && !std::signbit(camCCW.outward.x));
            }
            if (expected.outward.y == 0.f) {
                PP_REQUIRE(camCCW.outward.y == 0.f && !std::signbit(camCCW.outward.y));
            }

            // Winding invariance: reversed CW polygon yields identical midpoint and outward normal.
            PP_REQUIRE(camCW.eye.x == camCCW.eye.x && camCW.eye.y == camCCW.eye.y);
            PP_REQUIRE(camCW.outward.x == camCCW.outward.x && camCW.outward.y == camCCW.outward.y);

            // Outward normal is orthogonal to the selected directed edge.
            const pp::BoundaryPoint2D& a = vertsCCW[i];
            const pp::BoundaryPoint2D& b = vertsCCW[(i + 1 == n) ? 0 : (i + 1)];
            const float edgeDot = (b.x - a.x) * camCCW.outward.x + (b.y - a.y) * camCCW.outward.y;
            PP_REQUIRE_NEAR(edgeDot, 0.f, 1e-4f);

            // Exact configured contact fog at eye on both CCW and CW policies.
            const std::array<const pp::BoundaryFogPolicy*, 2> policies = {{&policyCCW, &policyCW}};
            for (const pp::BoundaryFogPolicy* policy : policies) {
                const pp::BoundaryViewFogResult contactView = policy->evaluateViewFog(camCCW.eye);
                pp::validateFog(contactView.fog);
                PP_REQUIRE(contactView.region == pp::BoundaryRegion::Boundary);
                PP_REQUIRE(contactView.signedDistance == 0.f);
                PP_REQUIRE(contactView.boundaryDistance == 0.f);
                PP_REQUIRE(contactView.blendFactor == 0.f);
                PP_REQUIRE(contactView.fog.enabled);
                PP_REQUIRE(contactView.fog.start == contactCfg.original.fogStart);
                PP_REQUIRE(contactView.fog.end == contactCfg.original.fogEnd);
                PP_REQUIRE(contactView.farClip == contactCfg.original.farClip);
                PP_REQUIRE(contactView.fog.color == contactCfg.color);

                const pp::BoundaryWallSample contactWall = policy->evaluateWallOpacity(camCCW.eye);
                PP_REQUIRE(contactWall.region == pp::BoundaryRegion::Boundary);
                PP_REQUIRE(contactWall.signedDistance == 0.f);
                PP_REQUIRE(contactWall.boundaryDistance == 0.f);
                PP_REQUIRE(contactWall.opacity == 1.f);
                PP_REQUIRE(policy->evaluateCombinedFogOpacity(camCCW.eye, 0.f, camCCW.eye) == 1.f);

                // Stepping along outward moves strictly exterior (still exact original fog & full wall);
                // stepping opposite outward moves strictly interior.
                const pp::BoundaryPoint2D outwardStep{
                    camCCW.eye.x + 8.f * camCCW.outward.x,
                    camCCW.eye.y + 8.f * camCCW.outward.y,
                };
                const pp::BoundaryViewFogResult outView = policy->evaluateViewFog(outwardStep);
                PP_REQUIRE(outView.region == pp::BoundaryRegion::Exterior);
                PP_REQUIRE(outView.signedDistance < 0.f);
                PP_REQUIRE(outView.boundaryDistance == 0.f);
                PP_REQUIRE(outView.fog.start == contactCfg.original.fogStart);
                PP_REQUIRE(outView.fog.end == contactCfg.original.fogEnd);
                PP_REQUIRE(outView.farClip == contactCfg.original.farClip);
                PP_REQUIRE(policy->evaluateWallOpacity(outwardStep).opacity == 1.f);

                const pp::BoundaryPoint2D inwardStep{
                    camCCW.eye.x - 8.f * camCCW.outward.x,
                    camCCW.eye.y - 8.f * camCCW.outward.y,
                };
                const pp::BoundaryViewFogResult inView = policy->evaluateViewFog(inwardStep);
                PP_REQUIRE(inView.region == pp::BoundaryRegion::Interior);
                PP_REQUIRE(inView.signedDistance > 0.f);
                PP_REQUIRE(inView.fog.start > contactCfg.original.fogStart);
                PP_REQUIRE(inView.fog.end > contactCfg.original.fogEnd);
                PP_REQUIRE(inView.farClip > contactCfg.original.farClip);
                PP_REQUIRE(policy->evaluateWallOpacity(inwardStep).opacity < 1.f);
            }
        }
    };

    // 1. Original convex pentagon with slanted 3-4-5 edges and axis-aligned closing edge (CCW & CW).
    const std::vector<pp::BoundaryPoint2D> housePentagonCCW = {
        {-40.f, -20.f},
        {40.f, -20.f},
        {70.f, 20.f},
        {10.f, 100.f},
        {-40.f, 100.f},
    };
    const std::vector<pp::BoundaryWallCamera> houseExpectedCCW = {
        {{0.f, -20.f}, {0.f, -1.f}},
        {{55.f, 0.f}, {0.8f, -0.6f}},
        {{40.f, 60.f}, {0.8f, 0.6f}},
        {{-15.f, 100.f}, {0.f, 1.f}},
        {{-40.f, 40.f}, {-1.f, 0.f}}, // closing edge v4 -> v0
    };
    verifyPolygonCameras(housePentagonCCW, houseExpectedCCW);

    // 2. Original concave notched polygon with slanted reflex bay walls and slanted closing edge (CCW & CW).
    const std::vector<pp::BoundaryPoint2D> notchedCourtyardCCW = {
        {0.f, 0.f},
        {240.f, 0.f},
        {240.f, 160.f},
        {180.f, 160.f},
        {120.f, 80.f},
        {60.f, 160.f},
        {-120.f, 160.f},
    };
    const std::vector<pp::BoundaryWallCamera> notchedExpectedCCW = {
        {{120.f, 0.f}, {0.f, -1.f}},
        {{240.f, 80.f}, {1.f, 0.f}},
        {{210.f, 160.f}, {0.f, 1.f}},
        {{150.f, 120.f}, {-0.8f, 0.6f}},  // concave notch right wall pointing into exterior bay
        {{90.f, 120.f}, {0.8f, 0.6f}},    // concave notch left wall pointing into exterior bay
        {{-30.f, 160.f}, {0.f, 1.f}},
        {{-60.f, 80.f}, {-0.8f, -0.6f}},  // slanted closing edge v6 -> v0
    };
    verifyPolygonCameras(notchedCourtyardCCW, notchedExpectedCCW);

    // 3. Invalid inputs: out-of-range indices, too few vertices, degenerate edges, zero area,
    //    self-intersection, and non-finite coordinates.
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    PP_REQUIRE_THROWS(pp::boundaryWallCamera(housePentagonCCW, housePentagonCCW.size()));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera(housePentagonCCW, housePentagonCCW.size() + 7));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera(housePentagonCCW, (std::numeric_limits<std::size_t>::max)()));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera(notchedCourtyardCCW, notchedCourtyardCCW.size()));

    PP_REQUIRE_THROWS(pp::boundaryWallCamera({}, 0));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({{0.f, 0.f}}, 0));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({{0.f, 0.f}, {10.f, 0.f}}, 0));

    // Degenerate selected edge (middle edge and closing wrap edge).
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({
        {0.f, 0.f}, {20.f, 0.f}, {20.f, 0.f}, {0.f, 20.f},
    }, 1));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({
        {0.f, 0.f}, {20.f, 0.f}, {20.f, 20.f}, {0.f, 0.f},
    }, 3));

    // Zero-area collinear and fold-back polygons, plus self-intersecting bowtie.
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({{0.f, 0.f}, {10.f, 5.f}, {20.f, 10.f}}, 0));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({{0.f, 0.f}, {10.f, 5.f}, {20.f, 10.f}}, 2));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({{0.f, 0.f}, {10.f, 0.f}, {20.f, 0.f}, {15.f, 0.f}}, 0));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({{0.f, 0.f}, {20.f, 20.f}, {20.f, 0.f}, {0.f, 20.f}}, 0));

    // Non-finite vertex coordinates on selected edge and unselected vertex.
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({{qnan, 0.f}, {20.f, 0.f}, {0.f, 20.f}}, 0));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({{0.f, 0.f}, {20.f, inf}, {0.f, 20.f}}, 0));
    PP_REQUIRE_THROWS(pp::boundaryWallCamera({{0.f, 0.f}, {20.f, 0.f}, {0.f, -inf}}, 0));
}

void testStockHighFarBelowFogEndAndSmoothTransition() {
    // Stock 1.0.0.1 cretaceous13 day_top fog (15.625..125 raw) with UI HIGH far clip (79.1875 raw),
    // smoothly transitioning over blendWidth = 200 to an extended interior range (farClip > fogEnd).
    const pp::BoundaryZonePolygon square = makeSquarePolygon(500.f);
    const pp::BoundaryFogRange stockHighDay{15.625f, 125.f, 79.1875f};
    const pp::BoundaryFogRange extendedInterior{200.f, 400.f, 600.f};
    const std::array<float, 3> stockDayColor{188.f / 255.f, 246.f / 255.f, 255.f / 255.f};
    const float blendWidth = 200.f;
    const float wallWidth = 40.f;

    // 1. Default constraint remains AtLeastFogEnd and rejects farClip < fogEnd;
    //    AllowStockBelowFogEnd accepts stock HIGH far 79.1875 < fogEnd 125 while still rejecting
    //    invalid farClip <= 0, non-finite values, invalid fog ranges, and invalid enum values.
    {
        const pp::BoundaryViewFogConfig defaultCfg{};
        PP_REQUIRE(defaultCfg.farClipConstraint == pp::BoundaryFarClipConstraint::AtLeastFogEnd);

        PP_REQUIRE_THROWS(pp::validateBoundaryFogRange(stockHighDay));
        PP_REQUIRE_THROWS(pp::validateBoundaryFogRange(
            stockHighDay, "stock high", pp::BoundaryFarClipConstraint::AtLeastFogEnd));
        pp::validateBoundaryFogRange(
            stockHighDay, "stock high", pp::BoundaryFarClipConstraint::AllowStockBelowFogEnd);

        pp::BoundaryViewFogConfig strictCfg{};
        strictCfg.original = stockHighDay;
        strictCfg.custom = extendedInterior;
        strictCfg.color = stockDayColor;
        strictCfg.blendWidth = blendWidth;
        PP_REQUIRE(strictCfg.farClipConstraint == pp::BoundaryFarClipConstraint::AtLeastFogEnd);
        PP_REQUIRE_THROWS(pp::validateBoundaryViewFogConfig(strictCfg));
        PP_REQUIRE_THROWS(pp::evaluateBoundaryViewFog(square, strictCfg, {0.f, 0.f}));
        PP_REQUIRE_THROWS(pp::BoundaryFogPolicy(square, strictCfg, wallWidth));

        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        const auto invalidConstraint = static_cast<pp::BoundaryFarClipConstraint>(2);
        const auto invalidConstraintHigh = static_cast<pp::BoundaryFarClipConstraint>(255);
        PP_REQUIRE_THROWS(pp::validateBoundaryFarClipConstraint(invalidConstraint));
        PP_REQUIRE_THROWS(pp::validateBoundaryFarClipConstraint(invalidConstraintHigh));
        PP_REQUIRE_THROWS(pp::validateBoundaryFogRange(stockHighDay, "bad enum", invalidConstraint));

        pp::BoundaryViewFogConfig badEnumCfg = strictCfg;
        badEnumCfg.farClipConstraint = invalidConstraint;
        PP_REQUIRE_THROWS(pp::validateBoundaryViewFogConfig(badEnumCfg));
        PP_REQUIRE_THROWS(pp::evaluateBoundaryViewFog(square, badEnumCfg, {0.f, 0.f}));
        PP_REQUIRE_THROWS(pp::BoundaryFogPolicy(square, badEnumCfg, wallWidth));

        auto badStockCfg = [&](auto mutate) {
            pp::BoundaryViewFogConfig c = strictCfg;
            c.farClipConstraint = pp::BoundaryFarClipConstraint::AllowStockBelowFogEnd;
            mutate(c);
            PP_REQUIRE_THROWS(pp::validateBoundaryViewFogConfig(c));
            PP_REQUIRE_THROWS(pp::evaluateBoundaryViewFog(square, c, {0.f, 0.f}));
            PP_REQUIRE_THROWS(pp::BoundaryFogPolicy(square, c, wallWidth));
        };
        badStockCfg([&](auto& c) { c.original.farClip = 0.f; });
        badStockCfg([&](auto& c) { c.original.farClip = -0.01f; });
        badStockCfg([&](auto& c) { c.original.farClip = -79.1875f; });
        badStockCfg([&](auto& c) { c.original.farClip = qnan; });
        badStockCfg([&](auto& c) { c.original.farClip = inf; });
        badStockCfg([&](auto& c) { c.original.farClip = -inf; });
        badStockCfg([&](auto& c) { c.custom.farClip = 0.f; });
        badStockCfg([&](auto& c) { c.custom.farClip = -1.f; });
        badStockCfg([&](auto& c) { c.custom.farClip = qnan; });
        badStockCfg([&](auto& c) { c.custom.farClip = inf; });
        badStockCfg([&](auto& c) { c.original.fogStart = -1.f; });
        badStockCfg([&](auto& c) { c.original.fogEnd = c.original.fogStart; });
        badStockCfg([&](auto& c) { c.original = pp::BoundaryFogRange{0.f, 1e-40f, 79.1875f}; });

        // Positive farClip below fogStart is also permitted under AllowStockBelowFogEnd.
        pp::validateBoundaryFogRange(
            pp::BoundaryFogRange{15.625f, 125.f, 5.f},
            "below fogStart",
            pp::BoundaryFarClipConstraint::AllowStockBelowFogEnd);
    }

    pp::BoundaryViewFogConfig stockCfg{};
    stockCfg.original = stockHighDay;
    stockCfg.custom = extendedInterior;
    stockCfg.color = stockDayColor;
    stockCfg.blendWidth = blendWidth;
    stockCfg.farClipConstraint = pp::BoundaryFarClipConstraint::AllowStockBelowFogEnd;
    pp::validateBoundaryViewFogConfig(stockCfg);

    const pp::BoundaryFogPolicy policy(square, stockCfg, wallWidth);
    PP_REQUIRE(policy.viewConfig().farClipConstraint == pp::BoundaryFarClipConstraint::AllowStockBelowFogEnd);

    // 2. Boundary and exterior preserve exact stock HIGH farClip 79.1875 without clamping to fogEnd 125.
    const pp::BoundaryWallCamera wallCam = pp::boundaryWallCamera(square.vertices(), 0u);
    const std::array<pp::BoundaryPoint2D, 5> contactAndExterior = {{
        {-500.f, 0.f},
        {500.f, 500.f},
        wallCam.eye,
        {-540.f, 0.f},
        {600.f, 0.f},
    }};
    for (const pp::BoundaryPoint2D& p : contactAndExterior) {
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(p);
        pp::validateFog(view.fog);
        PP_REQUIRE(view.region != pp::BoundaryRegion::Interior);
        PP_REQUIRE(view.boundaryDistance == 0.f);
        PP_REQUIRE(view.blendFactor == 0.f);
        PP_REQUIRE(view.fog.enabled);
        PP_REQUIRE(view.fog.start == 15.625f);
        PP_REQUIRE(view.fog.end == 125.f);
        PP_REQUIRE(view.farClip == 79.1875f);
        PP_REQUIRE(view.farClip < view.fog.end);
        PP_REQUIRE(view.fog.color == stockDayColor);
        PP_REQUIRE(policy.evaluateWallOpacity(p).opacity == 1.f);
    }

    // At stock HIGH farClip 79.1875, linear view fog is strictly partial (< 1.0) while boundary wall is 1.0.
    const pp::BoundaryViewFogResult boundaryView = policy.evaluateViewFog({-500.f, 0.f});
    const float expectedFogAtFar = static_cast<float>((79.1875 - 15.625) / (125.0 - 15.625));
    const float fogAtFar = pp::evaluateLinearFogOpacity(boundaryView.fog, boundaryView.farClip);
    PP_REQUIRE(fogAtFar > 0.f && fogAtFar < 1.f);
    PP_REQUIRE_NEAR(fogAtFar, expectedFogAtFar, 1e-6f);
    PP_REQUIRE(policy.evaluateCombinedFogOpacity({-500.f, 0.f}, 79.1875f, {-500.f, 0.f}) == 1.f);
    PP_REQUIRE_NEAR(
        policy.evaluateCombinedFogOpacity({-500.f, 0.f}, 79.1875f, {-420.f, 0.f}),
        expectedFogAtFar,
        1e-6f);

    // 3. Deep interior reaches exact extended custom range with farClip > fogEnd.
    const std::array<pp::BoundaryPoint2D, 2> interiorEndpoints = {{
        {-300.f, 0.f}, // exact d == blendWidth (200)
        {0.f, 0.f},    // d == 500 > blendWidth
    }};
    for (const pp::BoundaryPoint2D& p : interiorEndpoints) {
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(p);
        pp::validateFog(view.fog);
        PP_REQUIRE(view.region == pp::BoundaryRegion::Interior);
        PP_REQUIRE(view.blendFactor == 1.f);
        PP_REQUIRE(view.fog.start == 200.f);
        PP_REQUIRE(view.fog.end == 400.f);
        PP_REQUIRE(view.farClip == 600.f);
        PP_REQUIRE(view.farClip > view.fog.end);
        PP_REQUIRE(policy.evaluateWallOpacity(p).opacity == 0.f);
    }

    // 4. Exact analytical probes during transition:
    //    - d = 50 (t = 0.25, S(0.25) = 53/512): farClip still strictly below fogEnd (no upward clamp).
    //    - d = 100 (t = 0.50, S(0.50) = 0.5): farClip smoothly crossed above fogEnd.
    {
        const double w25 = 53.0 / 512.0;
        const pp::BoundaryViewFogResult v25 = policy.evaluateViewFog({-450.f, 0.f});
        pp::validateFog(v25.fog);
        PP_REQUIRE(v25.region == pp::BoundaryRegion::Interior);
        PP_REQUIRE_NEAR(v25.blendFactor, static_cast<float>(w25), 1e-6f);
        PP_REQUIRE_NEAR(v25.fog.start, static_cast<float>(15.625 + w25 * (200.0 - 15.625)), 1e-4f);
        PP_REQUIRE_NEAR(v25.fog.end, static_cast<float>(125.0 + w25 * (400.0 - 125.0)), 1e-4f);
        PP_REQUIRE_NEAR(v25.farClip, static_cast<float>(79.1875 + w25 * (600.0 - 79.1875)), 1e-4f);
        PP_REQUIRE(v25.farClip > 79.1875f && v25.farClip < v25.fog.end);

        const pp::BoundaryViewFogResult v50 = policy.evaluateViewFog({-400.f, 0.f});
        pp::validateFog(v50.fog);
        PP_REQUIRE(v50.blendFactor == 0.5f);
        PP_REQUIRE(v50.fog.start == 107.8125f);
        PP_REQUIRE(v50.fog.end == 262.5f);
        PP_REQUIRE(v50.farClip == 339.59375f);
        PP_REQUIRE(v50.farClip > v50.fog.end);
    }

    // 5. Full inward sweep from exterior (-520) through blend band (-500..-300) into interior (-260):
    //    monotonicity, single smooth farClip/fogEnd crossover, bounded derivative (no clamp jump),
    //    and C2 smoothness near both transition seams.
    float prevBlend = -1.f;
    float prevStart = -1.f;
    float prevEnd = -1.f;
    float prevFar = -1.f;
    bool sawInteriorFarBelowEnd = false;
    bool sawInteriorFarAboveEnd = false;
    bool crossedAboveEnd = false;

    for (int i = 0; i <= 260; ++i) {
        const float x = -520.f + static_cast<float>(i);
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog({x, 0.f});
        pp::validateFog(view.fog);
        PP_REQUIRE(std::isfinite(view.farClip) && view.farClip > 0.f);
        PP_REQUIRE(view.fog.start >= 0.f && view.fog.end > view.fog.start);

        PP_REQUIRE(view.blendFactor >= prevBlend);
        PP_REQUIRE(view.fog.start >= prevStart);
        PP_REQUIRE(view.fog.end >= prevEnd);
        PP_REQUIRE(view.farClip >= prevFar);

        if (i > 0) {
            // Smootherstep max slope for farClip is 1.875 * (600 - 79.1875) / 200 = 4.8826 / unit.
            PP_REQUIRE((view.farClip - prevFar) <= 4.95f);
        }

        if (x > -500.f && x < -300.f) {
            PP_REQUIRE(view.blendFactor > prevBlend);
            PP_REQUIRE(view.fog.start > prevStart);
            PP_REQUIRE(view.fog.end > prevEnd);
            PP_REQUIRE(view.farClip > prevFar);

            if (view.farClip < view.fog.end) {
                PP_REQUIRE(!crossedAboveEnd);
                sawInteriorFarBelowEnd = true;
            } else {
                crossedAboveEnd = true;
                if (view.farClip > view.fog.end) {
                    sawInteriorFarAboveEnd = true;
                }
            }
        }

        prevBlend = view.blendFactor;
        prevStart = view.fog.start;
        prevEnd = view.fog.end;
        prevFar = view.farClip;
    }
    PP_REQUIRE(sawInteriorFarBelowEnd && sawInteriorFarAboveEnd && crossedAboveEnd);

    // Reverse sweep outward returns monotonically to exact stock HIGH {15.625, 125, 79.1875}.
    prevStart = std::numeric_limits<float>::infinity();
    prevEnd = std::numeric_limits<float>::infinity();
    prevFar = std::numeric_limits<float>::infinity();
    for (int i = 0; i <= 260; ++i) {
        const float x = -260.f - static_cast<float>(i);
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog({x, 0.f});
        PP_REQUIRE(view.fog.start <= prevStart);
        PP_REQUIRE(view.fog.end <= prevEnd);
        PP_REQUIRE(view.farClip <= prevFar);
        if (x <= -500.f) {
            PP_REQUIRE(view.fog.start == 15.625f && view.fog.end == 125.f && view.farClip == 79.1875f);
        }
        prevStart = view.fog.start;
        prevEnd = view.fog.end;
        prevFar = view.farClip;
    }

    // C2 endpoint flatness for farClip across the stock-to-extended blend band.
    const float h = 2.f;
    const float farDeltaZero = policy.evaluateViewFog({-500.f + h, 0.f}).farClip -
                               policy.evaluateViewFog({-500.f, 0.f}).farClip;
    const float farDeltaMid = policy.evaluateViewFog({-400.f + h, 0.f}).farClip -
                              policy.evaluateViewFog({-400.f, 0.f}).farClip;
    const float farDeltaEnd = policy.evaluateViewFog({-300.f, 0.f}).farClip -
                              policy.evaluateViewFog({-300.f - h, 0.f}).farClip;
    PP_REQUIRE(farDeltaZero > 0.f && farDeltaEnd > 0.f);
    PP_REQUIRE(farDeltaZero < 0.05f * farDeltaMid);
    PP_REQUIRE(farDeltaEnd < 0.05f * farDeltaMid);

    // 6. Both ranges with farClip < fogEnd remain unclamped across the entire blend band.
    pp::BoundaryViewFogConfig bothBelowCfg = stockCfg;
    bothBelowCfg.custom = pp::BoundaryFogRange{15.625f, 125.f, 100.f};
    const pp::BoundaryFogPolicy bothBelowPolicy(square, bothBelowCfg, wallWidth);
    const pp::BoundaryViewFogResult bothBelowMid = bothBelowPolicy.evaluateViewFog({-400.f, 0.f});
    const pp::BoundaryViewFogResult bothBelowIn = bothBelowPolicy.evaluateViewFog({0.f, 0.f});
    PP_REQUIRE(bothBelowMid.fog.end == 125.f);
    PP_REQUIRE_NEAR(bothBelowMid.farClip, 0.5f * (79.1875f + 100.f), 1e-5f);
    PP_REQUIRE(bothBelowMid.farClip < bothBelowMid.fog.end);
    PP_REQUIRE(bothBelowIn.fog.end == 125.f && bothBelowIn.farClip == 100.f);
}

void testClampBoundaryFogRangeAndSmoothTransition() {
    const pp::BoundaryZonePolygon square = makeSquarePolygon(500.f);
    const std::array<float, 3> stockDayColor{188.f / 255.f, 246.f / 255.f, 255.f / 255.f};
    const std::array<float, 3> stockDay2Color{215.f / 255.f, 179.f / 255.f, 59.f / 255.f};
    const pp::BoundaryFogRange extendedInterior{200.f, 400.f, 600.f};
    const float blendWidth = 200.f;
    const float wallWidth = 40.f;

    // Stock Hunt far-clip values in raw map units (scaled / 16):
    // UI LOW (landpop=8, span=20): 1151/16 = 71.9375
    // UI HIGH (landpop=18, span=22): 1267/16 = 79.1875
    // Intermediate (landpop=100, span=31): 1785/16 = 111.5625
    // Full-byte (landpop=255, span=50): 2879/16 = 179.9375
    // SHOT override (span=200): 11519/16 = 719.9375
    constexpr float kUiLowRaw = 71.9375f;
    constexpr float kUiHighRaw = 79.1875f;
    constexpr float kMidLandpopRaw = 111.5625f;
    constexpr float kFullByteRaw = 179.9375f;
    constexpr float kShotRaw = 719.9375f;

    auto verifyClampedCase = [&](const pp::BoundaryFogRange& input,
                                 const pp::BoundaryFogRange& expected) {
        const pp::BoundaryFogRange clamped = pp::clampBoundaryFogRange(input);
        pp::validateBoundaryFogRange(clamped);
        PP_REQUIRE(clamped.fogStart == expected.fogStart);
        PP_REQUIRE(clamped.fogEnd == expected.fogEnd);
        PP_REQUIRE(clamped.farClip == expected.farClip);
        PP_REQUIRE(clamped.fogEnd <= clamped.farClip);
        if (expected.fogStart == 0.f) {
            PP_REQUIRE(!std::signbit(clamped.fogStart));
        }

        // Idempotence: clamping an already-clamped range returns the exact same values.
        const pp::BoundaryFogRange twice = pp::clampBoundaryFogRange(clamped);
        PP_REQUIRE(twice.fogStart == clamped.fogStart);
        PP_REQUIRE(twice.fogEnd == clamped.fogEnd);
        PP_REQUIRE(twice.farClip == clamped.farClip);

        // Full linear fog density is guaranteed at farClip.
        const pp::FogParams fog{true, clamped.fogStart, clamped.fogEnd, stockDayColor};
        pp::validateFog(fog);
        PP_REQUIRE(pp::evaluateLinearFogOpacity(fog, clamped.fogStart) == 0.f);
        PP_REQUIRE(pp::evaluateLinearFogOpacity(fog, clamped.fogEnd) == 1.f);
        PP_REQUIRE(pp::evaluateLinearFogOpacity(fog, clamped.farClip) == 1.f);
    };

    // 1. Stock day terrain13 (15.625, 125, 79.1875) clamps fogEnd to farClip while preserving
    //    fogStart and farClip, reaching full density at clip (unlike raw unclamped stock).
    {
        const pp::BoundaryFogRange rawDay13High{15.625f, 125.f, kUiHighRaw};
        verifyClampedCase(rawDay13High, pp::BoundaryFogRange{15.625f, kUiHighRaw, kUiHighRaw});

        const pp::BoundaryFogRange clamped = pp::clampBoundaryFogRange(rawDay13High);
        const pp::FogParams clampedFog{true, clamped.fogStart, clamped.fogEnd, stockDayColor};
        const pp::FogParams rawFog{true, rawDay13High.fogStart, rawDay13High.fogEnd, stockDayColor};
        const float midpoint = 47.40625f; // exact 0.5 * (15.625 + 79.1875)
        PP_REQUIRE(pp::evaluateLinearFogOpacity(clampedFog, midpoint) == 0.5f);
        PP_REQUIRE(pp::evaluateLinearFogOpacity(clampedFog, kUiHighRaw) == 1.f);
        PP_REQUIRE(pp::evaluateLinearFogOpacity(rawFog, kUiHighRaw) < 1.f);

        // Scaled-world units (x16) obey the same clamp-vs-preserve behavior.
        verifyClampedCase({250.f, 2000.f, 1267.f}, {250.f, 1267.f, 1267.f});
        verifyClampedCase({250.f, 2000.f, 1151.f}, {250.f, 1151.f, 1151.f});
        verifyClampedCase({250.f, 2000.f, 2879.f}, {250.f, 2000.f, 2879.f});
    }

    // 2. Terrain24 shorter stock ranges (dawn2, day2, dusk2, night2, night slot 04) are all
    //    strictly shorter than every stock Hunt farClip and must be preserved unchanged.
    {
        struct StockTodRange {
            float fogStart;
            float fogEnd;
        };
        const std::array<StockTodRange, 5> terrain24Slots = {{
            {0.f, 46.875f}, // dawn2  (0..750 scaled)
            {0.f, 62.5f},   // day2   (0..1000 scaled)
            {0.f, 62.5f},   // dusk2  (0..1000 scaled)
            {0.f, 15.625f}, // night2 (0..250 scaled)
            {0.f, 62.5f},   // night  (0..1000 scaled, slot 04)
        }};
        const std::array<float, 5> viewClips = {{
            kUiLowRaw, kUiHighRaw, kMidLandpopRaw, kFullByteRaw, kShotRaw,
        }};
        for (const StockTodRange& slot : terrain24Slots) {
            for (float clip : viewClips) {
                const pp::BoundaryFogRange input{slot.fogStart, slot.fogEnd, clip};
                verifyClampedCase(input, input);
            }
        }
    }

    // 3. Other terrain13 TOD slots (dawn, day, dusk, night) and overlap blend across stock view settings.
    {
        // dawn (0..93.75 raw): clamped at UI LOW & HIGH, exact at 93.75, preserved at mid/full-byte/SHOT.
        verifyClampedCase({0.f, 93.75f, kUiLowRaw}, {0.f, kUiLowRaw, kUiLowRaw});
        verifyClampedCase({0.f, 93.75f, kUiHighRaw}, {0.f, kUiHighRaw, kUiHighRaw});
        verifyClampedCase({0.f, 93.75f, 93.75f}, {0.f, 93.75f, 93.75f});
        verifyClampedCase({0.f, 93.75f, kMidLandpopRaw}, {0.f, 93.75f, kMidLandpopRaw});
        verifyClampedCase({0.f, 93.75f, kFullByteRaw}, {0.f, 93.75f, kFullByteRaw});
        verifyClampedCase({0.f, 93.75f, kShotRaw}, {0.f, 93.75f, kShotRaw});

        // day (15.625..125 raw): clamped at UI LOW, UI HIGH, mid; exact at 125; preserved at full-byte/SHOT.
        verifyClampedCase({15.625f, 125.f, kUiLowRaw}, {15.625f, kUiLowRaw, kUiLowRaw});
        verifyClampedCase({15.625f, 125.f, kUiHighRaw}, {15.625f, kUiHighRaw, kUiHighRaw});
        verifyClampedCase({15.625f, 125.f, kMidLandpopRaw}, {15.625f, kMidLandpopRaw, kMidLandpopRaw});
        verifyClampedCase({15.625f, 125.f, 125.f}, {15.625f, 125.f, 125.f});
        verifyClampedCase({15.625f, 125.f, kFullByteRaw}, {15.625f, 125.f, kFullByteRaw});
        verifyClampedCase({15.625f, 125.f, kShotRaw}, {15.625f, 125.f, kShotRaw});

        // dusk (31.25..125 raw): clamped at UI LOW, UI HIGH, mid; preserved at full-byte/SHOT.
        verifyClampedCase({31.25f, 125.f, kUiLowRaw}, {31.25f, kUiLowRaw, kUiLowRaw});
        verifyClampedCase({31.25f, 125.f, kUiHighRaw}, {31.25f, kUiHighRaw, kUiHighRaw});
        verifyClampedCase({31.25f, 125.f, kMidLandpopRaw}, {31.25f, kMidLandpopRaw, kMidLandpopRaw});
        verifyClampedCase({31.25f, 125.f, kFullByteRaw}, {31.25f, 125.f, kFullByteRaw});
        verifyClampedCase({31.25f, 125.f, kShotRaw}, {31.25f, 125.f, kShotRaw});

        // night (0..62.5 raw): always shorter than Hunt clips -> preserved.
        verifyClampedCase({0.f, 62.5f, kUiLowRaw}, {0.f, 62.5f, kUiLowRaw});
        verifyClampedCase({0.f, 62.5f, kUiHighRaw}, {0.f, 62.5f, kUiHighRaw});
        verifyClampedCase({0.f, 62.5f, kFullByteRaw}, {0.f, 62.5f, kFullByteRaw});

        // 06:30:00 Cluster 5 overlap blend on cretaceous13 (blendByte = 21, w = 21/255).
        const double w = 21.0 / 255.0;
        const float overlapStart = static_cast<float>((250.0 + (0.0 - 250.0) * w) / 16.0);
        const float overlapEnd = static_cast<float>((2000.0 + (1500.0 - 2000.0) * w) / 16.0);
        verifyClampedCase({overlapStart, overlapEnd, kUiHighRaw}, {overlapStart, kUiHighRaw, kUiHighRaw});
        verifyClampedCase({overlapStart, overlapEnd, kFullByteRaw}, {overlapStart, overlapEnd, kFullByteRaw});
    }

    // 4. Smooth transition from clamped stock terrain13 day range to custom interior range under
    //    the default AtLeastFogEnd constraint (no AllowStockBelowFogEnd opt-in required).
    {
        pp::BoundaryViewFogConfig cfg{};
        cfg.original = pp::clampBoundaryFogRange(pp::BoundaryFogRange{15.625f, 125.f, kUiHighRaw});
        cfg.custom = extendedInterior;
        cfg.color = stockDayColor;
        cfg.blendWidth = blendWidth;
        PP_REQUIRE(cfg.farClipConstraint == pp::BoundaryFarClipConstraint::AtLeastFogEnd);
        pp::validateBoundaryViewFogConfig(cfg);

        const pp::BoundaryFogPolicy policy(square, cfg, wallWidth);
        PP_REQUIRE(policy.viewConfig().farClipConstraint == pp::BoundaryFarClipConstraint::AtLeastFogEnd);

        // Boundary and exterior lock to exact clamped stock range with full fog density at farClip.
        const pp::BoundaryWallCamera wallCam = pp::boundaryWallCamera(square.vertices(), 0u);
        const std::array<pp::BoundaryPoint2D, 4> contactAndExt = {{
            {-500.f, 0.f},
            wallCam.eye,
            {-540.f, 0.f},
            {600.f, 0.f},
        }};
        for (const pp::BoundaryPoint2D& p : contactAndExt) {
            const pp::BoundaryViewFogResult view = policy.evaluateViewFog(p);
            pp::validateFog(view.fog);
            PP_REQUIRE(view.region != pp::BoundaryRegion::Interior);
            PP_REQUIRE(view.blendFactor == 0.f);
            PP_REQUIRE(view.fog.start == 15.625f);
            PP_REQUIRE(view.fog.end == kUiHighRaw);
            PP_REQUIRE(view.farClip == kUiHighRaw);
            PP_REQUIRE(pp::evaluateLinearFogOpacity(view.fog, view.farClip) == 1.f);
            PP_REQUIRE(policy.evaluateCombinedFogOpacity(p, view.farClip, {-420.f, 0.f}) == 1.f);
            PP_REQUIRE(policy.evaluateWallOpacity(p).opacity == 1.f);
        }

        // Exact analytical probes at t = 0.25 (d = 50) and t = 0.50 (d = 100).
        const double w25 = 53.0 / 512.0;
        const pp::BoundaryViewFogResult v25 = policy.evaluateViewFog({-450.f, 0.f});
        pp::validateFog(v25.fog);
        PP_REQUIRE_NEAR(v25.blendFactor, static_cast<float>(w25), 1e-6f);
        PP_REQUIRE_NEAR(v25.fog.start, static_cast<float>(15.625 + w25 * (200.0 - 15.625)), 1e-4f);
        PP_REQUIRE_NEAR(v25.fog.end, static_cast<float>(79.1875 + w25 * (400.0 - 79.1875)), 1e-4f);
        PP_REQUIRE_NEAR(v25.farClip, static_cast<float>(79.1875 + w25 * (600.0 - 79.1875)), 1e-4f);
        PP_REQUIRE(v25.fog.end < v25.farClip);
        PP_REQUIRE(pp::evaluateLinearFogOpacity(v25.fog, v25.farClip) == 1.f);

        const pp::BoundaryViewFogResult v50 = policy.evaluateViewFog({-400.f, 0.f});
        pp::validateFog(v50.fog);
        PP_REQUIRE(v50.blendFactor == 0.5f);
        PP_REQUIRE(v50.fog.start == 107.8125f);
        PP_REQUIRE(v50.fog.end == 239.59375f);
        PP_REQUIRE(v50.farClip == 339.59375f);
        PP_REQUIRE(v50.fog.end < v50.farClip);
        PP_REQUIRE(pp::evaluateLinearFogOpacity(v50.fog, v50.farClip) == 1.f);

        // Deep interior reaches exact custom range.
        for (const pp::BoundaryPoint2D& p : std::array<pp::BoundaryPoint2D, 2>{{{-300.f, 0.f}, {0.f, 0.f}}}) {
            const pp::BoundaryViewFogResult view = policy.evaluateViewFog(p);
            pp::validateFog(view.fog);
            PP_REQUIRE(view.blendFactor == 1.f);
            PP_REQUIRE(view.fog.start == 200.f && view.fog.end == 400.f && view.farClip == 600.f);
            PP_REQUIRE(pp::evaluateLinearFogOpacity(view.fog, view.farClip) == 1.f);
            PP_REQUIRE(policy.evaluateWallOpacity(p).opacity == 0.f);
        }

        // Full inward sweep: monotonicity, fogEnd <= farClip and full density at farClip everywhere,
        // bounded step slope, and C2 flatness at both transition seams.
        float prevBlend = -1.f;
        float prevStart = -1.f;
        float prevEnd = -1.f;
        float prevFar = -1.f;
        for (int i = 0; i <= 260; ++i) {
            const float x = -520.f + static_cast<float>(i);
            const pp::BoundaryViewFogResult view = policy.evaluateViewFog({x, 0.f});
            pp::validateFog(view.fog);
            PP_REQUIRE(view.fog.start >= 0.f && view.fog.end > view.fog.start && view.fog.end <= view.farClip);
            PP_REQUIRE(pp::evaluateLinearFogOpacity(view.fog, view.farClip) == 1.f);
            PP_REQUIRE(view.blendFactor >= prevBlend);
            PP_REQUIRE(view.fog.start >= prevStart);
            PP_REQUIRE(view.fog.end >= prevEnd);
            PP_REQUIRE(view.farClip >= prevFar);
            if (i > 0) {
                // Max smootherstep slope: fogEnd <= 1.875*(400-79.1875)/200 = 3.008; farClip <= 4.883.
                PP_REQUIRE((view.fog.end - prevEnd) <= 3.05f);
                PP_REQUIRE((view.farClip - prevFar) <= 4.95f);
            }
            if (x > -500.f && x < -300.f) {
                PP_REQUIRE(view.blendFactor > prevBlend);
                PP_REQUIRE(view.fog.start > prevStart);
                PP_REQUIRE(view.fog.end > prevEnd);
                PP_REQUIRE(view.farClip > prevFar);
                PP_REQUIRE(view.fog.end < view.farClip);
            }
            prevBlend = view.blendFactor;
            prevStart = view.fog.start;
            prevEnd = view.fog.end;
            prevFar = view.farClip;
        }

        // Outward reverse sweep returns monotonically to exact clamped stock {15.625, 79.1875, 79.1875}.
        prevStart = std::numeric_limits<float>::infinity();
        prevEnd = std::numeric_limits<float>::infinity();
        prevFar = std::numeric_limits<float>::infinity();
        for (int i = 0; i <= 260; ++i) {
            const float x = -260.f - static_cast<float>(i);
            const pp::BoundaryViewFogResult view = policy.evaluateViewFog({x, 0.f});
            PP_REQUIRE(view.fog.start <= prevStart && view.fog.end <= prevEnd && view.farClip <= prevFar);
            PP_REQUIRE(view.fog.end <= view.farClip);
            if (x <= -500.f) {
                PP_REQUIRE(view.fog.start == 15.625f && view.fog.end == kUiHighRaw && view.farClip == kUiHighRaw);
            }
            prevStart = view.fog.start;
            prevEnd = view.fog.end;
            prevFar = view.farClip;
        }

        const float h = 2.f;
        const float endDeltaZero = policy.evaluateViewFog({-500.f + h, 0.f}).fog.end -
                                   policy.evaluateViewFog({-500.f, 0.f}).fog.end;
        const float endDeltaMid = policy.evaluateViewFog({-400.f + h, 0.f}).fog.end -
                                  policy.evaluateViewFog({-400.f, 0.f}).fog.end;
        const float endDeltaEnd = policy.evaluateViewFog({-300.f, 0.f}).fog.end -
                                  policy.evaluateViewFog({-300.f - h, 0.f}).fog.end;
        PP_REQUIRE(endDeltaZero > 0.f && endDeltaEnd > 0.f);
        PP_REQUIRE(endDeltaZero < 0.05f * endDeltaMid);
        PP_REQUIRE(endDeltaEnd < 0.05f * endDeltaMid);
    }

    // 5. Smooth transition for preserved shorter terrain24 day2 range (0, 62.5, 79.1875) -> custom.
    {
        pp::BoundaryViewFogConfig cfg24{};
        cfg24.original = pp::clampBoundaryFogRange(pp::BoundaryFogRange{0.f, 62.5f, kUiHighRaw});
        cfg24.custom = extendedInterior;
        cfg24.color = stockDay2Color;
        cfg24.blendWidth = blendWidth;
        const pp::BoundaryFogPolicy policy24(square, cfg24, wallWidth);

        const pp::BoundaryViewFogResult atBoundary = policy24.evaluateViewFog({-500.f, 0.f});
        const pp::BoundaryViewFogResult atMid = policy24.evaluateViewFog({-400.f, 0.f});
        const pp::BoundaryViewFogResult atInterior = policy24.evaluateViewFog({0.f, 0.f});
        PP_REQUIRE(atBoundary.fog.start == 0.f && atBoundary.fog.end == 62.5f && atBoundary.farClip == kUiHighRaw);
        PP_REQUIRE(atMid.fog.start == 100.f && atMid.fog.end == 231.25f && atMid.farClip == 339.59375f);
        PP_REQUIRE(atInterior.fog.start == 200.f && atInterior.fog.end == 400.f && atInterior.farClip == 600.f);
        PP_REQUIRE(pp::evaluateLinearFogOpacity(atBoundary.fog, atBoundary.farClip) == 1.f);
        PP_REQUIRE(pp::evaluateLinearFogOpacity(atMid.fog, atMid.farClip) == 1.f);
        PP_REQUIRE(pp::evaluateLinearFogOpacity(atInterior.fog, atInterior.farClip) == 1.f);
    }

    // 6. Invalid inputs rejected cleanly with std::invalid_argument.
    {
        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();

        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{qnan, 125.f, kUiHighRaw})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{15.625f, qnan, kUiHighRaw})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{15.625f, 125.f, qnan})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{inf, 125.f, kUiHighRaw})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{15.625f, inf, kUiHighRaw})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{15.625f, 125.f, inf})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{15.625f, 125.f, -inf})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{-1.f, 125.f, kUiHighRaw})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{50.f, 50.f, kUiHighRaw})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{80.f, 50.f, kUiHighRaw})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{0.f, 1e-40f, kUiHighRaw})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{0.f, 125.f, 0.f})));
        PP_REQUIRE_THROWS(static_cast<void>(pp::clampBoundaryFogRange(pp::BoundaryFogRange{0.f, 125.f, -10.f})));

        // Degenerate farClip <= fogStart must either fail closed with std::invalid_argument or
        // produce a strictly valid AtLeastFogEnd range preserving farClip with full density at clip.
        for (const pp::BoundaryFogRange& tightClip : std::array<pp::BoundaryFogRange, 2>{{
                 {31.25f, 125.f, 31.25f},
                 {31.25f, 125.f, 10.f},
             }}) {
            try {
                const pp::BoundaryFogRange clamped = pp::clampBoundaryFogRange(tightClip);
                pp::validateBoundaryFogRange(clamped);
                PP_REQUIRE(clamped.farClip == tightClip.farClip);
                PP_REQUIRE(clamped.fogEnd == clamped.farClip);
                PP_REQUIRE(clamped.fogStart >= 0.f && clamped.fogStart < clamped.fogEnd);
                const pp::FogParams fog{true, clamped.fogStart, clamped.fogEnd, stockDayColor};
                PP_REQUIRE(pp::evaluateLinearFogOpacity(fog, clamped.farClip) == 1.f);
            } catch (const std::invalid_argument&) {
                // Fail-closed rejection is valid when clamping fogEnd to farClip leaves fogStart >= fogEnd.
            }
        }
    }
}

void testNoonOvershootAndContrastingProfileCustomBlends() {
    const pp::BoundaryZonePolygon square = makeSquarePolygon(500.f);
    const pp::BoundaryWallCamera wallCam = pp::boundaryWallCamera(square.vertices(), 3u);
    const std::array<float, 3> dayColor{188.f / 255.f, 246.f / 255.f, 255.f / 255.f};
    const std::array<float, 3> night2Color{8.f / 255.f, 0.f, 0.f};
    const pp::BoundaryFogRange rawNoon{15.625f, 125.f, 79.1875f};
    const pp::BoundaryFogRange clampedNoon = pp::clampBoundaryFogRange(rawNoon);
    const pp::BoundaryFogRange clampedNight2 = pp::clampBoundaryFogRange({0.f, 15.625f, 71.9375f});
    PP_REQUIRE(clampedNoon.fogStart == 15.625f && clampedNoon.fogEnd == 79.1875f && clampedNoon.farClip == 79.1875f);
    PP_REQUIRE(clampedNight2.fogStart == 0.f && clampedNight2.fogEnd == 15.625f && clampedNight2.farClip == 71.9375f);
    PP_REQUIRE(pp::evaluateLinearFogOpacity(pp::FogParams{true, rawNoon.fogStart, rawNoon.fogEnd, dayColor}, rawNoon.farClip) < 1.f);

    struct Profile { pp::BoundaryFogRange orig; std::array<float, 3> color; pp::BoundaryFarClipConstraint mode; };
    const std::array<Profile, 3> profiles = {{
        {clampedNoon, dayColor, pp::BoundaryFarClipConstraint::AtLeastFogEnd},
        {rawNoon, dayColor, pp::BoundaryFarClipConstraint::AllowStockBelowFogEnd},
        {clampedNight2, night2Color, pp::BoundaryFarClipConstraint::AtLeastFogEnd},
    }};
    const std::array<pp::BoundaryFogRange, 2> customRanges = {{{0.f, 8.f, 12.f}, {200.f, 400.f, 600.f}}};
    constexpr float kBlendWidth = 160.f, kWallWidth = 60.f, kStep = 10.f;
    auto pt = [&](float d) { return pp::BoundaryPoint2D{wallCam.eye.x - d * wallCam.outward.x, wallCam.eye.y - d * wallCam.outward.y}; };
    auto checkStep = [&](float cur, float prev, float orig, float cust, bool inBand) {
        const float maxDelta = 1.875f * std::abs(cust - orig) * (kStep / kBlendWidth) + 1e-4f;
        const float dir = (cust > orig) ? 1.f : ((cust < orig) ? -1.f : 0.f);
        const float delta = (cur - prev) * dir;
        PP_REQUIRE((dir == 0.f) ? (cur == orig) : (delta >= 0.f && (!inBand || delta > 0.f) && delta <= maxDelta));
    };

    for (const Profile& prof : profiles) {
        for (const pp::BoundaryFogRange& custom : customRanges) {
            const pp::BoundaryFogPolicy policy(square, {prof.orig, custom, prof.color, kBlendWidth, prof.mode}, kWallWidth);
            pp::BoundaryViewFogResult prev{};
            float prevWall = 2.f;
            bool crossed = false;
            for (int i = -2; i <= 18; ++i) {
                const float d = static_cast<float>(i) * kStep;
                const pp::BoundaryPoint2D p = (i == 0) ? wallCam.eye : pt(d);
                const pp::BoundaryViewFogResult view = policy.evaluateViewFog(p);
                const pp::BoundaryWallSample wall = policy.evaluateWallOpacity(p);
                pp::validateFog(view.fog);
                PP_REQUIRE(wall.opacity == pp::evaluateBoundaryWallOpacity(square, kWallWidth, p).opacity);
                if (i <= 0) {
                    PP_REQUIRE(view.region == (i == 0 ? pp::BoundaryRegion::Boundary : pp::BoundaryRegion::Exterior));
                    PP_REQUIRE(view.blendFactor == 0.f && wall.opacity == 1.f &&
                               view.fog.start == prof.orig.fogStart && view.fog.end == prof.orig.fogEnd &&
                               view.farClip == prof.orig.farClip && policy.evaluateCombinedFogOpacity(p, 0.f, p) == 1.f);
                } else if (i >= 16) {
                    PP_REQUIRE(view.region == pp::BoundaryRegion::Interior && view.blendFactor == 1.f && wall.opacity == 0.f &&
                               view.fog.start == custom.fogStart && view.fog.end == custom.fogEnd && view.farClip == custom.farClip);
                } else {
                    PP_REQUIRE(view.region == pp::BoundaryRegion::Interior && view.blendFactor > 0.f && view.blendFactor < 1.f);
                    PP_REQUIRE((d >= kWallWidth) ? (wall.opacity == 0.f) : (wall.opacity > 0.f && wall.opacity < 1.f));
                }
                const float fogAtFar = pp::evaluateLinearFogOpacity(view.fog, view.farClip);
                if (prof.mode == pp::BoundaryFarClipConstraint::AtLeastFogEnd) {
                    PP_REQUIRE(view.farClip >= view.fog.end && fogAtFar == 1.f);
                } else {
                    PP_REQUIRE((view.farClip < view.fog.end) ? (!crossed && fogAtFar < 1.f) : (fogAtFar == 1.f));
                    crossed = crossed || (view.farClip >= view.fog.end);
                }
                if (i > -2) {
                    const bool inBand = (i >= 1 && i <= 16);
                    PP_REQUIRE(view.blendFactor >= prev.blendFactor && wall.opacity <= prevWall);
                    checkStep(view.fog.start, prev.fog.start, prof.orig.fogStart, custom.fogStart, inBand);
                    checkStep(view.fog.end, prev.fog.end, prof.orig.fogEnd, custom.fogEnd, inBand);
                    checkStep(view.farClip, prev.farClip, prof.orig.farClip, custom.farClip, inBand);
                }
                prev = view;
                prevWall = wall.opacity;
            }
            PP_REQUIRE(prof.mode == pp::BoundaryFarClipConstraint::AtLeastFogEnd || crossed);
            const auto v0 = policy.evaluateViewFog(wallCam.eye), v0h = policy.evaluateViewFog(pt(2.f));
            const auto vMid = policy.evaluateViewFog(pt(80.f)), vMidH = policy.evaluateViewFog(pt(82.f));
            const auto vEndM = policy.evaluateViewFog(pt(158.f)), vEnd = policy.evaluateViewFog(pt(160.f));
            PP_REQUIRE(vMid.blendFactor == 0.5f);
            PP_REQUIRE_NEAR(vMid.fog.start, 0.5f * (prof.orig.fogStart + custom.fogStart), 1e-4f);
            PP_REQUIRE_NEAR(vMid.fog.end, 0.5f * (prof.orig.fogEnd + custom.fogEnd), 1e-4f);
            PP_REQUIRE_NEAR(vMid.farClip, 0.5f * (prof.orig.farClip + custom.farClip), 1e-4f);
            for (int comp = 0; comp < 3; ++comp) {
                auto pick = [&](const pp::BoundaryViewFogResult& r) { return (comp == 0) ? r.blendFactor : ((comp == 1) ? r.fog.end : r.farClip); };
                const float s = (pick(vEnd) > pick(v0)) ? 1.f : -1.f;
                const float d0 = (pick(v0h) - pick(v0)) * s, dMid = (pick(vMidH) - pick(vMid)) * s, dEnd = (pick(vEnd) - pick(vEndM)) * s;
                PP_REQUIRE(d0 > 0.f && dEnd > 0.f && d0 < 0.05f * dMid && dEnd < 0.05f * dMid);
            }
        }
    }
}

void testBoundaryProjectionFar() {
    const pp::BoundaryZonePolygon square = makeSquarePolygon(500.f);
    const pp::BoundaryWallCamera wallCam = pp::boundaryWallCamera(square.vertices(), 0u);
    constexpr float kStockFar = 79.1875f, kCustomFar = 600.f, kBlendWidth = 200.f;
    auto expectProj = [](float policyFar, float blend) {
        const double pf = pp::boundaryProjectionFar(policyFar, blend);
        const double expected = static_cast<double>(policyFar) * (1.0 + 0.05 * static_cast<double>(blend));
        PP_REQUIRE(std::isfinite(pf) && pf >= static_cast<double>(policyFar) && std::abs(pf - expected) <= 1e-6 * expected);
        return pf;
    };
    for (float farVal : std::array<float, 3>{{71.9375f, kStockFar, kCustomFar}}) {
        PP_REQUIRE(pp::boundaryProjectionFar(farVal, 0.f) == static_cast<double>(farVal));
        PP_REQUIRE(expectProj(farVal, 1.f) > static_cast<double>(farVal));
    }
    double prev = 0.0;
    for (int i = 0; i <= 20; ++i) {
        const double pf = expectProj(kStockFar, static_cast<float>(i) / 20.f);
        if (i > 0) PP_REQUIRE(pf > prev);
        prev = pf;
    }
    const double nearPad = expectProj(kStockFar, 1e-4f) - static_cast<double>(kStockFar);
    PP_REQUIRE(nearPad > 0.0 && nearPad < 1e-3 * static_cast<double>(kStockFar));
    const pp::BoundaryFogPolicy policy(
        square, {pp::clampBoundaryFogRange({15.625f, 125.f, kStockFar}), {200.f, 400.f, kCustomFar}, {0.7f, 0.9f, 1.f}, kBlendWidth}, 40.f);
    const auto wallView = policy.evaluateViewFog(wallCam.eye);
    PP_REQUIRE(wallView.blendFactor == 0.f && pp::boundaryProjectionFar(wallView.farClip, wallView.blendFactor) == static_cast<double>(kStockFar));
    prev = -1.0;
    for (int i = 0; i <= 260; i += 2) {
        const float x = -520.f + static_cast<float>(i);
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog({x, 0.f});
        const double pf = expectProj(view.farClip, view.blendFactor);
        PP_REQUIRE(pf >= prev);
        if (x <= -500.f) PP_REQUIRE(pf == static_cast<double>(kStockFar));
        else if (x >= -300.f) PP_REQUIRE(std::abs(pf - static_cast<double>(kCustomFar) * 1.05) <= 1e-6 * static_cast<double>(kCustomFar));
        else PP_REQUIRE(pf > prev && pf > static_cast<double>(view.farClip));
        prev = pf;
    }
    auto evalProj = [&](float x) { const auto v = policy.evaluateViewFog({x, 0.f}); return pp::boundaryProjectionFar(v.farClip, v.blendFactor); };
    const double d0 = evalProj(-498.f) - evalProj(-500.f), dMid = evalProj(-398.f) - evalProj(-400.f), dEnd = evalProj(-300.f) - evalProj(-302.f);
    PP_REQUIRE(d0 > 0.0 && dEnd > 0.0 && d0 < 0.05 * dMid && dEnd < 0.05 * dMid);
}

} // namespace

int main() {
    try {
        testEndpointsIncludingOutward();
        testMonotonicityAndSmoothness();
        testInvariance();
        testBadInputs();
        testInteriorAndExterior();
        testSeams();
        testConcavePolygons();
        testNumericalRobustnessRegressions();
        testBoundaryWallCamera();
        testStockHighFarBelowFogEndAndSmoothTransition();
        testClampBoundaryFogRangeAndSmoothTransition();
        testNoonOvershootAndContrastingProfileCustomBlends();
        testBoundaryProjectionFar();
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
    return 0;
}
