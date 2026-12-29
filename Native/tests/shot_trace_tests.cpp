#include "core/shot_trace.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace {

static_assert(std::is_aggregate_v<pp::ShotQuery>, "ShotQuery must be an aggregate");
static_assert(std::is_aggregate_v<pp::WorldOcclusionHit>, "WorldOcclusionHit must be an aggregate");
static_assert(std::is_aggregate_v<pp::ShotActorTarget>, "ShotActorTarget must be an aggregate");
static_assert(std::is_aggregate_v<pp::ShotTraceResult>, "ShotTraceResult must be an aggregate");
static_assert(std::is_aggregate_v<pp::ShotPayload>, "ShotPayload must be an aggregate");
static_assert(std::is_aggregate_v<pp::ActorVitalState>, "ActorVitalState must be an aggregate");
static_assert(std::is_aggregate_v<pp::ShotApplyResult>, "ShotApplyResult must be an aggregate");
static_assert(std::is_aggregate_v<pp::ShotResolution>, "ShotResolution must be an aggregate");

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void requireCheck(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("shot_trace test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("shot_trace near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tol));
    }
}

#define ST_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define ST_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)

void requirePointNear(pp::Point actual, pp::Point expected, double tol) {
    ST_REQUIRE_NEAR(actual.x, expected.x, tol);
    ST_REQUIRE_NEAR(actual.y, expected.y, tol);
    ST_REQUIRE_NEAR(actual.z, expected.z, tol);
}

pp::ShotActorTarget makeBoxTarget(pp::ActorId id,
                                  pp::Point center,
                                  pp::Point halfExtents,
                                  pp::Point velocity = {0.0f, 0.0f, 0.0f},
                                  bool active = true) {
    pp::ShotActorTarget t{};
    t.id = id;
    t.bounds = pp::makeCenterHalfExtentsBounds(center, halfExtents);
    t.velocity = velocity;
    t.active = active;
    return t;
}

void testStaticNearestHitAndTies() {
    // Three targets along +Z in unsorted order plus an inactive closer target.
    const std::vector<pp::ShotActorTarget> targets{
        makeBoxTarget(30u, {0.0f, 1.0f, 30.0f}, {1.0f, 1.0f, 1.0f}),
        makeBoxTarget(10u, {0.0f, 1.0f, 12.0f}, {1.0f, 1.0f, 1.0f}),
        makeBoxTarget(20u, {0.0f, 1.0f, 20.0f}, {1.0f, 1.0f, 1.0f}),
        makeBoxTarget(5u, {0.0f, 1.0f, 5.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, false),
    };

    // Unnormalized direction (0, 0, 5) must normalize cleanly.
    const pp::ShotQuery query =
        pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 5.0f}, 50.0f);
    const pp::ShotTraceResult res = pp::traceShot(query, targets);
    ST_REQUIRE(res.status == pp::ShotTraceStatus::Ok);
    ST_REQUIRE(res.hitKind == pp::ShotHitKind::Actor);
    ST_REQUIRE(res.hitActorId == 10u);
    ST_REQUIRE(res.hitActorIndex == 1u);
    ST_REQUIRE(!res.startedInside);
    ST_REQUIRE(!res.occludedByWorld);
    ST_REQUIRE(res.testedActors == 3u);
    ST_REQUIRE_NEAR(res.distance, 11.0, 1e-5);
    ST_REQUIRE_NEAR(res.fraction, 11.0 / 50.0, 1e-5);
    ST_REQUIRE_NEAR(res.hitTimeSeconds, 0.0, 1e-6);
    requirePointNear(res.hitPoint, {0.0f, 1.0f, 11.0f}, 1e-5);
    requirePointNear(res.hitNormal, {0.0f, 0.0f, -1.0f}, 1e-5);

    // Exact distance tie must deterministically choose lowest ActorId regardless of array order.
    const std::vector<pp::ShotActorTarget> tiedA{
        makeBoxTarget(99u, {0.0f, 0.0f, 10.0f}, {1.0f, 1.0f, 1.0f}),
        makeBoxTarget(7u, {0.0f, 0.0f, 10.0f}, {1.0f, 1.0f, 1.0f}),
        makeBoxTarget(42u, {0.0f, 0.0f, 10.0f}, {1.0f, 1.0f, 1.0f}),
    };
    const std::vector<pp::ShotActorTarget> tiedB{
        makeBoxTarget(42u, {0.0f, 0.0f, 10.0f}, {1.0f, 1.0f, 1.0f}),
        makeBoxTarget(99u, {0.0f, 0.0f, 10.0f}, {1.0f, 1.0f, 1.0f}),
        makeBoxTarget(7u, {0.0f, 0.0f, 10.0f}, {1.0f, 1.0f, 1.0f}),
    };
    const pp::ShotQuery tieQuery =
        pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 25.0f);
    const pp::ShotTraceResult tieResA = pp::traceShot(tieQuery, tiedA);
    const pp::ShotTraceResult tieResB = pp::traceShot(tieQuery, tiedB);
    ST_REQUIRE(tieResA.hitKind == pp::ShotHitKind::Actor && tieResA.hitActorId == 7u);
    ST_REQUIRE(tieResB.hitKind == pp::ShotHitKind::Actor && tieResB.hitActorId == 7u);
    ST_REQUIRE_NEAR(tieResA.distance, 9.0, 1e-5);
    ST_REQUIRE_NEAR(tieResB.distance, 9.0, 1e-5);

    // Ray starting inside an actor reports startedInside = true, distance = 0, normal = -unitDir.
    const std::vector<pp::ShotActorTarget> insideTargets{
        makeBoxTarget(3u, {0.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 2.0f}),
    };
    const pp::ShotTraceResult insideRes =
        pp::traceShot(pp::makeShotQueryFromRay({0.5f, 0.0f, 0.0f}, {3.0f, 4.0f, 0.0f}, 10.0f),
                      insideTargets);
    ST_REQUIRE(insideRes.hitKind == pp::ShotHitKind::Actor);
    ST_REQUIRE(insideRes.hitActorId == 3u);
    ST_REQUIRE(insideRes.startedInside);
    ST_REQUIRE_NEAR(insideRes.distance, 0.0, 1e-6);
    requirePointNear(insideRes.hitPoint, {0.5f, 0.0f, 0.0f}, 1e-6);
    requirePointNear(insideRes.hitNormal, {-0.6f, -0.8f, 0.0f}, 1e-5);

    // Miss when target is behind origin or beyond maxDistance, and segment constructor parity.
    const pp::ShotQuery shortSeg =
        pp::makeShotQueryFromSegment({0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 10.0f});
    const pp::ShotTraceResult missRes = pp::traceShot(shortSeg, targets);
    ST_REQUIRE(missRes.status == pp::ShotTraceStatus::Ok);
    ST_REQUIRE(missRes.hitKind == pp::ShotHitKind::None);
    ST_REQUIRE(missRes.hitActorId == pp::kInvalidActorId);
    ST_REQUIRE_NEAR(missRes.distance, 10.0, 1e-5);
    ST_REQUIRE_NEAR(missRes.fraction, 1.0, 1e-6);
    requirePointNear(missRes.hitPoint, {0.0f, 1.0f, 10.0f}, 1e-5);

    // World bounds helper from local pp::Bounds with scaling.
    const pp::Bounds local{{-1.0f, 0.0f, -2.0f}, {1.0f, 3.0f, 2.0f}};
    const pp::Bounds world = pp::makeWorldBounds({10.0f, 5.0f, 20.0f}, local, 2.0f);
    requirePointNear(world.min, {8.0f, 5.0f, 16.0f}, 1e-6);
    requirePointNear(world.max, {12.0f, 11.0f, 24.0f}, 1e-6);
}

void testSweptMovingActorAabbs() {
    // 1. Moving actor starts completely off the ray (x in [-6, -4]) and moves +X at 20 u/s.
    //    Shot travels +Z from (0, 1, 0) for maxDistance = 20 over dt = 0.5 s (speed = 40 u/s).
    //    Relative displacement D_rel = (-10, 0, 20).
    //    X slab: [0.4, 0.6], Z slab: [0.45, 0.55] -> entry at u = 0.45 on -Z face!
    const pp::ShotActorTarget crosser =
        makeBoxTarget(101u, {-5.0f, 1.0f, 10.0f}, {1.0f, 1.0f, 1.0f}, {20.0f, 0.0f, 0.0f});
    const std::vector<pp::ShotActorTarget> targets{crosser};

    const pp::ShotQuery sweptQuery =
        pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f, 0.5f);
    const pp::ShotTraceResult sweptRes = pp::traceShot(sweptQuery, targets);
    ST_REQUIRE(sweptRes.status == pp::ShotTraceStatus::Ok);
    ST_REQUIRE(sweptRes.hitKind == pp::ShotHitKind::Actor);
    ST_REQUIRE(sweptRes.hitActorId == 101u);
    ST_REQUIRE_NEAR(sweptRes.fraction, 0.45, 1e-5);
    ST_REQUIRE_NEAR(sweptRes.distance, 9.0, 1e-5);
    ST_REQUIRE_NEAR(sweptRes.hitTimeSeconds, 0.225, 1e-5);
    requirePointNear(sweptRes.hitPoint, {0.0f, 1.0f, 9.0f}, 1e-5);
    requirePointNear(sweptRes.hitNormal, {0.0f, 0.0f, -1.0f}, 1e-5);

    // Hit point must lie on/inside the moving AABB evaluated at hitTimeSeconds.
    const pp::Bounds boxAtHit = pp::actorBoundsAtTime(crosser, sweptRes.hitTimeSeconds);
    ST_REQUIRE(boxAtHit.min.x <= sweptRes.hitPoint.x + 1e-5f &&
               sweptRes.hitPoint.x <= boxAtHit.max.x + 1e-5f);
    ST_REQUIRE(boxAtHit.min.y <= sweptRes.hitPoint.y + 1e-5f &&
               sweptRes.hitPoint.y <= boxAtHit.max.y + 1e-5f);
    ST_REQUIRE_NEAR(boxAtHit.min.z, sweptRes.hitPoint.z, 1e-5);

    // Instantaneous hitscan (dt = 0) at t = 0 must miss the crosser.
    const pp::ShotQuery staticQuery =
        pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f, 0.0f);
    ST_REQUIRE(pp::traceShot(staticQuery, targets).hitKind == pp::ShotHitKind::None);

    // 2. Side-face sweep hit: actor's +X face sweeps laterally into the shot at u = 0.4.
    const pp::ShotActorTarget sideSweeper =
        makeBoxTarget(102u, {-5.0f, 1.0f, 10.0f}, {1.0f, 1.0f, 4.0f}, {20.0f, 0.0f, 0.0f});
    const pp::ShotTraceResult sideRes = pp::traceShot(sweptQuery, &sideSweeper, 1u);
    ST_REQUIRE(sideRes.hitKind == pp::ShotHitKind::Actor);
    ST_REQUIRE(sideRes.hitActorId == 102u);
    ST_REQUIRE_NEAR(sideRes.fraction, 0.4, 1e-5);
    ST_REQUIRE_NEAR(sideRes.distance, 8.0, 1e-5);
    ST_REQUIRE_NEAR(sideRes.hitTimeSeconds, 0.2, 1e-5);
    requirePointNear(sideRes.hitPoint, {0.0f, 1.0f, 8.0f}, 1e-5);
    requirePointNear(sideRes.hitNormal, {1.0f, 0.0f, 0.0f}, 1e-5);

    // 3. Dodging actor starts on the ray at z in [14, 16] but moves fast +X out of the path.
    const pp::ShotActorTarget dodger =
        makeBoxTarget(103u, {0.0f, 1.0f, 15.0f}, {1.0f, 1.0f, 1.0f}, {40.0f, 0.0f, 0.0f});
    ST_REQUIRE(pp::traceShot(sweptQuery, &dodger, 1u).hitKind == pp::ShotHitKind::None);
    const pp::ShotTraceResult staticDodgeHit = pp::traceShot(staticQuery, &dodger, 1u);
    ST_REQUIRE(staticDodgeHit.hitKind == pp::ShotHitKind::Actor);
    ST_REQUIRE_NEAR(staticDodgeHit.distance, 14.0, 1e-5);

    // 4. Nearest swept hit among moving actors: a farther actor rushing toward the shooter
    //    intercepts earlier than a closer actor retreating along +Z.
    //    Shot: origin (0,0,0), +Z, maxDist = 20, dt = 1.0 (speed = 20 u/s).
    //    Retreater starts at z in [8, 10], vz = +10 -> dRel.z = 10 -> uEnter = 8/10 = 0.8 (dist 16).
    //    Rusher starts at z in [14, 16], vz = -20 -> dRel.z = 40 -> uEnter = 14/40 = 0.35 (dist 7).
    const std::vector<pp::ShotActorTarget> movers{
        makeBoxTarget(201u, {0.0f, 0.0f, 9.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 10.0f}),
        makeBoxTarget(202u, {0.0f, 0.0f, 15.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, -20.0f}),
    };
    const pp::ShotQuery raceQuery =
        pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f, 1.0f);
    const pp::ShotTraceResult raceRes = pp::traceShot(raceQuery, movers);
    ST_REQUIRE(raceRes.hitKind == pp::ShotHitKind::Actor);
    ST_REQUIRE(raceRes.hitActorId == 202u);
    ST_REQUIRE_NEAR(raceRes.fraction, 0.35, 1e-5);
    ST_REQUIRE_NEAR(raceRes.distance, 7.0, 1e-5);
    ST_REQUIRE_NEAR(raceRes.hitTimeSeconds, 0.35, 1e-5);

    // 5. Zero-length stationary probe (maxDistance == 0) over dt > 0 catches an actor sweeping over origin.
    const pp::ShotActorTarget walkerOverOrigin =
        makeBoxTarget(203u, {-3.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {4.0f, 0.0f, 0.0f});
    const pp::ShotQuery pointProbe =
        pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 0.0f, 1.0f);
    const pp::ShotTraceResult probeRes = pp::traceShot(pointProbe, &walkerOverOrigin, 1u);
    ST_REQUIRE(probeRes.hitKind == pp::ShotHitKind::Actor);
    ST_REQUIRE(probeRes.hitActorId == 203u);
    ST_REQUIRE_NEAR(probeRes.distance, 0.0, 1e-6);
    ST_REQUIRE_NEAR(probeRes.fraction, 0.5, 1e-5);
    ST_REQUIRE_NEAR(probeRes.hitTimeSeconds, 0.5, 1e-5);
    requirePointNear(probeRes.hitNormal, {1.0f, 0.0f, 0.0f}, 1e-5);
}

void testWorldOcclusionAndOwnerExclusion() {
    const std::vector<pp::ShotActorTarget> targets{
        // Owner encloses the camera origin (first-person player capsule AABB).
        makeBoxTarget(1u, {0.0f, 1.0f, 0.0f}, {0.8f, 1.2f, 0.8f}),
        // Target A front face at z = 12.
        makeBoxTarget(2u, {0.0f, 1.0f, 13.0f}, {1.0f, 1.0f, 1.0f}),
        // Target B front face at z = 24.
        makeBoxTarget(3u, {0.0f, 1.0f, 25.0f}, {1.0f, 1.0f, 1.0f}),
    };

    // 1. Owner exclusion lets shot exit owner's AABB and hit Target A.
    pp::ShotQuery q = pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 40.0f, 0.0f, 1u);
    {
        const pp::ShotTraceResult r = pp::traceShot(q, targets);
        ST_REQUIRE(r.hitKind == pp::ShotHitKind::Actor);
        ST_REQUIRE(r.hitActorId == 2u);
        ST_REQUIRE(r.skippedOwnerActors == 1u);
        ST_REQUIRE(r.testedActors == 2u);
        ST_REQUIRE_NEAR(r.distance, 12.0, 1e-5);
    }

    // Without owner exclusion, actor 1 is hit immediately at distance 0 (startedInside).
    {
        pp::ShotQuery noOwner = q;
        noOwner.ownerId = pp::kInvalidActorId;
        const pp::ShotTraceResult r = pp::traceShot(noOwner, targets);
        ST_REQUIRE(r.hitKind == pp::ShotHitKind::Actor);
        ST_REQUIRE(r.hitActorId == 1u);
        ST_REQUIRE(r.startedInside);
        ST_REQUIRE(r.skippedOwnerActors == 0u);
    }

    // ActorId 0 is valid and excluded only when ownerId == 0.
    {
        const pp::ShotActorTarget zeroActor = makeBoxTarget(0u, {0.0f, 0.0f, 5.0f}, {1.0f, 1.0f, 1.0f});
        const pp::ShotQuery qAll = pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f);
        ST_REQUIRE(pp::traceShot(qAll, &zeroActor, 1u).hitActorId == 0u);
        const pp::ShotQuery qExcludeZero =
            pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f, 0.0f, 0u);
        const pp::ShotTraceResult excluded = pp::traceShot(qExcludeZero, &zeroActor, 1u);
        ST_REQUIRE(excluded.hitKind == pp::ShotHitKind::None);
        ST_REQUIRE(excluded.skippedOwnerActors == 1u);
    }

    // 2. World occlusion at z = 12 (flush with Target A's front face) blocks Target A!
    {
        pp::ShotQuery flushWall = q;
        flushWall.hasWorldOcclusion = true;
        flushWall.worldOcclusionDistance = 12.0f;
        flushWall.worldOcclusionNormal = {0.0f, 0.0f, -2.0f}; // must normalize to (0, 0, -1)
        const pp::ShotTraceResult r = pp::traceShot(flushWall, targets);
        ST_REQUIRE(r.hitKind == pp::ShotHitKind::World);
        ST_REQUIRE(r.occludedByWorld);
        ST_REQUIRE(r.hitActorId == pp::kInvalidActorId);
        ST_REQUIRE_NEAR(r.distance, 12.0, 1e-5);
        ST_REQUIRE_NEAR(r.fraction, 12.0 / 40.0, 1e-5);
        requirePointNear(r.hitPoint, {0.0f, 1.0f, 12.0f}, 1e-5);
        requirePointNear(r.hitNormal, {0.0f, 0.0f, -1.0f}, 1e-5);
    }

    // World occlusion at z = 18 lets Target A (z = 12) win, while blocking Target B (z = 24).
    {
        pp::ShotQuery midWall = q;
        midWall.hasWorldOcclusion = true;
        midWall.worldOcclusionDistance = 18.0f;
        const pp::ShotTraceResult r = pp::traceShot(midWall, targets);
        ST_REQUIRE(r.hitKind == pp::ShotHitKind::Actor);
        ST_REQUIRE(r.hitActorId == 2u);
        ST_REQUIRE(!r.occludedByWorld);
        ST_REQUIRE_NEAR(r.distance, 12.0, 1e-5);
    }

    // World occlusion beyond maxDistance does not produce a World hit on miss.
    {
        pp::ShotQuery farWall = pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 10.0f, 0.0f, 1u);
        farWall.hasWorldOcclusion = true;
        farWall.worldOcclusionDistance = 15.0f;
        const pp::ShotTraceResult r = pp::traceShot(farWall, targets);
        ST_REQUIRE(r.hitKind == pp::ShotHitKind::None);
        ST_REQUIRE(!r.occludedByWorld);
        ST_REQUIRE_NEAR(r.distance, 10.0, 1e-5);
    }

    // World occlusion at distance 0 blocks even an actor containing origin.
    {
        pp::ShotQuery zeroWall = pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 10.0f);
        zeroWall.hasWorldOcclusion = true;
        zeroWall.worldOcclusionDistance = 0.0f;
        const pp::ShotTraceResult r = pp::traceShot(zeroWall, targets);
        ST_REQUIRE(r.hitKind == pp::ShotHitKind::World);
        ST_REQUIRE(r.occludedByWorld);
        ST_REQUIRE_NEAR(r.distance, 0.0, 1e-6);
        requirePointNear(r.hitNormal, {0.0f, 0.0f, -1.0f}, 1e-5);
    }

    // 3. World occlusion preserves shot speed during moving-actor sweep!
    //    Crosser hits at u = 0.45 (dist = 9.0, t = 0.225s) along maxDist = 20, dt = 0.5s.
    {
        const pp::ShotActorTarget crosser =
            makeBoxTarget(55u, {-5.0f, 1.0f, 10.0f}, {1.0f, 1.0f, 1.0f}, {20.0f, 0.0f, 0.0f});

        // Wall at dist = 10.0 (uMax = 0.5): crosser still hits at exact u = 0.45, dist = 9.0!
        pp::ShotQuery qBeforeWall =
            pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f, 0.5f);
        qBeforeWall.hasWorldOcclusion = true;
        qBeforeWall.worldOcclusionDistance = 10.0f;
        const pp::ShotTraceResult rHit = pp::traceShot(qBeforeWall, &crosser, 1u);
        ST_REQUIRE(rHit.hitKind == pp::ShotHitKind::Actor);
        ST_REQUIRE_NEAR(rHit.fraction, 0.45, 1e-5);
        ST_REQUIRE_NEAR(rHit.distance, 9.0, 1e-5);
        ST_REQUIRE_NEAR(rHit.hitTimeSeconds, 0.225, 1e-5);

        // Wall at dist = 8.0 (uMax = 0.4): crosser is occluded by world at dist = 8.0, t = 0.2s!
        pp::ShotQuery qBlocked = qBeforeWall;
        qBlocked.worldOcclusionDistance = 8.0f;
        const pp::ShotTraceResult rBlocked = pp::traceShot(qBlocked, &crosser, 1u);
        ST_REQUIRE(rBlocked.hitKind == pp::ShotHitKind::World);
        ST_REQUIRE(rBlocked.occludedByWorld);
        ST_REQUIRE_NEAR(rBlocked.fraction, 0.4, 1e-5);
        ST_REQUIRE_NEAR(rBlocked.distance, 8.0, 1e-5);
        ST_REQUIRE_NEAR(rBlocked.hitTimeSeconds, 0.2, 1e-5);
    }

    // 4. traceShotWithWorld adapter integrates caller world-raycast callable.
    {
        int calls = 0;
        auto occluder = [&](pp::Point origin, pp::Point unitDir, float maxDist) -> pp::WorldOcclusionHit {
            ++calls;
            ST_REQUIRE_NEAR(origin.y, 1.0, 1e-6);
            ST_REQUIRE_NEAR(unitDir.z, 1.0, 1e-6);
            ST_REQUIRE_NEAR(maxDist, 40.0, 1e-6);
            return pp::WorldOcclusionHit{true, 8.5f, {0.0f, 1.0f, 0.0f}};
        };
        const pp::ShotTraceResult r = pp::traceShotWithWorld(q, targets, occluder);
        ST_REQUIRE(calls == 1);
        ST_REQUIRE(r.hitKind == pp::ShotHitKind::World);
        ST_REQUIRE(r.occludedByWorld);
        ST_REQUIRE_NEAR(r.distance, 8.5, 1e-5);
        requirePointNear(r.hitNormal, {0.0f, 1.0f, 0.0f}, 1e-5);
    }
}

void testHealthAndNonlethalSleepStates() {
    // 1. Nonlethal sleep buildup, decay, sleep entry, refresh, and timed wake-up.
    {
        pp::ActorVitalState s{};
        s.maxHealth = 100.0f;
        s.health = 100.0f;
        s.sleepThreshold = 60.0f;
        s.sleepDecayPerSecond = 5.0f;
        s.sleepDurationSeconds = 4.0f;

        const pp::ShotPayload sleepShot{pp::ShotEffectMode::Sleep, 999.0f, 35.0f, false};

        // First sleep shot: builds meter to 35, leaves health completely untouched (ignores healthDamage in Sleep mode).
        const pp::ShotApplyResult r1 = pp::applyShotPayload(s, sleepShot);
        ST_REQUIRE(r1.affected);
        ST_REQUIRE(r1.damageApplied == 0.0f);
        ST_REQUIRE_NEAR(r1.sleepApplied, 35.0, 1e-5);
        ST_REQUIRE(r1.newStatus == pp::ActorVitalStatus::Awake);
        ST_REQUIRE(!r1.transitionedToAsleep);
        ST_REQUIRE_NEAR(s.health, 100.0, 1e-6);
        ST_REQUIRE_NEAR(s.sleepMeter, 35.0, 1e-5);

        // Passive decay while Awake: 2 seconds at 5/s reduces meter from 35 to 25.
        ST_REQUIRE(!pp::stepActorVitalState(s, 2.0f));
        ST_REQUIRE_NEAR(s.sleepMeter, 25.0, 1e-5);
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Awake);

        // Second sleep shot (+35 -> 60 >= 60): transitions to Asleep, health still 100.
        const pp::ShotApplyResult r2 = pp::applyShotPayload(s, sleepShot);
        ST_REQUIRE(r2.affected);
        ST_REQUIRE(r2.previousStatus == pp::ActorVitalStatus::Awake);
        ST_REQUIRE(r2.newStatus == pp::ActorVitalStatus::Asleep);
        ST_REQUIRE(r2.transitionedToAsleep);
        ST_REQUIRE(!r2.transitionedToDefeated);
        ST_REQUIRE_NEAR(s.health, 100.0, 1e-6);
        ST_REQUIRE_NEAR(s.sleepMeter, 60.0, 1e-5);
        ST_REQUIRE_NEAR(s.sleepRemainingSeconds, 4.0, 1e-5);

        // Step 2.5 seconds -> still Asleep with 1.5s remaining.
        ST_REQUIRE(!pp::stepActorVitalState(s, 2.5f));
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Asleep);
        ST_REQUIRE_NEAR(s.sleepRemainingSeconds, 1.5, 1e-5);

        // Another sleep shot refreshes sleep timer back to 4.0s without re-triggering transitionedToAsleep.
        const pp::ShotApplyResult r3 = pp::applyShotPayload(s, sleepShot);
        ST_REQUIRE(r3.affected);
        ST_REQUIRE(!r3.transitionedToAsleep);
        ST_REQUIRE(r3.newStatus == pp::ActorVitalStatus::Asleep);
        ST_REQUIRE_NEAR(s.sleepRemainingSeconds, 4.0, 1e-5);

        // Step 4.0 seconds -> wakes back up to Awake with meter reset to 0.
        ST_REQUIRE(pp::stepActorVitalState(s, 4.0f));
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Awake);
        ST_REQUIRE_NEAR(s.sleepRemainingSeconds, 0.0, 1e-6);
        ST_REQUIRE_NEAR(s.sleepMeter, 0.0, 1e-6);
        ST_REQUIRE_NEAR(s.health, 100.0, 1e-6);
        ST_REQUIRE(!pp::stepActorVitalState(s, 1.0f));
    }

    // 2. Indefinite nonlethal sleep (sleepDurationSeconds == 0) + wakeOnDamage behavior.
    {
        pp::ActorVitalState s{};
        s.maxHealth = 80.0f;
        s.health = 80.0f;
        s.sleepThreshold = 20.0f;
        s.sleepDurationSeconds = 0.0f; // Indefinite sleep

        const pp::ShotApplyResult asleep =
            pp::applyShotPayload(s, {pp::ShotEffectMode::Sleep, 0.0f, 25.0f, false});
        ST_REQUIRE(asleep.transitionedToAsleep);
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Asleep);

        // Does not auto-wake over time.
        ST_REQUIRE(!pp::stepActorVitalState(s, 100.0f));
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Asleep);

        // Non-fatal damage with wakeOnDamage = false keeps actor Asleep.
        const pp::ShotApplyResult dmgKeepSleep =
            pp::applyShotPayload(s, {pp::ShotEffectMode::Damage, 15.0f, 0.0f, false});
        ST_REQUIRE(dmgKeepSleep.affected);
        ST_REQUIRE(!dmgKeepSleep.wokeFromDamage);
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Asleep);
        ST_REQUIRE_NEAR(s.health, 65.0, 1e-5);

        // Non-fatal damage with wakeOnDamage = true wakes actor back to Awake.
        const pp::ShotApplyResult dmgWake =
            pp::applyShotPayload(s, {pp::ShotEffectMode::Damage, 10.0f, 0.0f, true});
        ST_REQUIRE(dmgWake.affected);
        ST_REQUIRE(dmgWake.wokeFromDamage);
        ST_REQUIRE(dmgWake.previousStatus == pp::ActorVitalStatus::Asleep);
        ST_REQUIRE(dmgWake.newStatus == pp::ActorVitalStatus::Awake);
        ST_REQUIRE_NEAR(s.health, 55.0, 1e-5);
        ST_REQUIRE_NEAR(s.sleepMeter, 0.0, 1e-6);

        // Fatal damage transitions to Defeated; subsequent shots are no-ops.
        const pp::ShotApplyResult fatal =
            pp::applyShotPayload(s, {pp::ShotEffectMode::Damage, 100.0f, 0.0f, true});
        ST_REQUIRE(fatal.affected);
        ST_REQUIRE(fatal.transitionedToDefeated);
        ST_REQUIRE(!fatal.wokeFromDamage);
        ST_REQUIRE_NEAR(fatal.damageApplied, 55.0, 1e-5);
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Defeated);
        ST_REQUIRE_NEAR(s.health, 0.0, 1e-6);

        const pp::ShotApplyResult afterDefeat =
            pp::applyShotPayload(s, {pp::ShotEffectMode::Combined, 20.0f, 50.0f, false});
        ST_REQUIRE(!afterDefeat.affected);
        ST_REQUIRE(afterDefeat.damageApplied == 0.0f);
        ST_REQUIRE(afterDefeat.sleepApplied == 0.0f);
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Defeated);
    }

    // 3. Combined mode precedence (Defeated beats Asleep) & immunities.
    {
        pp::ActorVitalState s{};
        s.maxHealth = 50.0f;
        s.health = 50.0f;
        s.sleepThreshold = 30.0f;
        s.sleepDurationSeconds = 5.0f;

        // Non-fatal combined shot both damages and puts actor to sleep.
        const pp::ShotApplyResult r1 =
            pp::applyShotPayload(s, {pp::ShotEffectMode::Combined, 20.0f, 35.0f, true});
        ST_REQUIRE(r1.affected);
        ST_REQUIRE_NEAR(s.health, 30.0, 1e-5);
        ST_REQUIRE(r1.transitionedToAsleep);
        ST_REQUIRE(!r1.transitionedToDefeated);
        ST_REQUIRE(!r1.wokeFromDamage);
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Asleep);

        // Fatal combined shot transitions to Defeated (precedence over sleep).
        pp::ActorVitalState s2{};
        s2.maxHealth = 25.0f;
        s2.health = 25.0f;
        s2.sleepThreshold = 10.0f;
        const pp::ShotApplyResult r2 =
            pp::applyShotPayload(s2, {pp::ShotEffectMode::Combined, 30.0f, 50.0f, false});
        ST_REQUIRE(r2.transitionedToDefeated);
        ST_REQUIRE(!r2.transitionedToAsleep);
        ST_REQUIRE(s2.status == pp::ActorVitalStatus::Defeated);

        // Immunity flags isolate damage vs sleep independently.
        pp::ActorVitalState immune{};
        immune.immuneToDamage = true;
        const pp::ShotApplyResult rImm =
            pp::applyShotPayload(immune, {pp::ShotEffectMode::Combined, 50.0f, 100.0f, false});
        ST_REQUIRE(rImm.affected);
        ST_REQUIRE(rImm.damageApplied == 0.0f);
        ST_REQUIRE_NEAR(immune.health, 100.0, 1e-6);
        ST_REQUIRE(immune.status == pp::ActorVitalStatus::Asleep);

        pp::ActorVitalState awakeOnly{};
        awakeOnly.immuneToSleep = true;
        const pp::ShotApplyResult rNoSleep =
            pp::applyShotPayload(awakeOnly, {pp::ShotEffectMode::Combined, 25.0f, 200.0f, false});
        ST_REQUIRE(rNoSleep.affected);
        ST_REQUIRE(rNoSleep.sleepApplied == 0.0f);
        ST_REQUIRE(awakeOnly.status == pp::ActorVitalStatus::Awake);
        ST_REQUIRE_NEAR(awakeOnly.health, 75.0, 1e-5);
    }
}

void testEndToEndResolutionAndDeterminism() {
    auto runScenario = []() -> std::vector<pp::ShotResolution> {
        std::vector<pp::ShotActorTarget> targets{
            makeBoxTarget(1u, {0.0f, 1.5f, 0.0f}, {0.6f, 1.5f, 0.6f}),                       // Player (owner)
            makeBoxTarget(10u, {-4.0f, 1.5f, 10.0f}, {1.0f, 1.0f, 1.0f}, {16.0f, 0.0f, 0.0f}), // Moving target
            makeBoxTarget(20u, {0.0f, 1.5f, 22.0f}, {1.0f, 1.0f, 1.0f}),                      // Static target behind wall
        };
        std::vector<pp::ActorVitalState> vitals(3u);
        vitals[1].maxHealth = 60.0f;
        vitals[1].health = 60.0f;
        vitals[1].sleepThreshold = 50.0f;
        vitals[1].sleepDurationSeconds = 5.0f;

        std::vector<pp::ShotResolution> log;

        // Shot 1: Nonlethal sleep shot intercepts moving actor 10 mid-sweep before wall at z = 18.
        pp::ShotQuery q1 = pp::makeShotQueryFromRay({0.0f, 1.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f, 0.5f, 1u);
        q1.hasWorldOcclusion = true;
        q1.worldOcclusionDistance = 18.0f;
        log.push_back(pp::resolveShot(q1, {pp::ShotEffectMode::Sleep, 0.0f, 50.0f, false}, targets, vitals));

        // Shot 2: After moving actor 10 has cleared the lane, shot hits world wall at z = 18 instead of actor 20.
        targets[1].bounds = pp::makeCenterHalfExtentsBounds({10.0f, 1.5f, 10.0f}, {1.0f, 1.0f, 1.0f});
        targets[1].velocity = {0.0f, 0.0f, 0.0f};
        log.push_back(pp::resolveShot(q1, {pp::ShotEffectMode::Damage, 40.0f, 0.0f, false}, targets, vitals));

        // Shot 3: Remove occlusion -> hits static actor 20 for 40 damage.
        pp::ShotQuery q3 = q1;
        q3.maxDistance = 30.0f;
        q3.hasWorldOcclusion = false;
        log.push_back(pp::resolveShot(q3, {pp::ShotEffectMode::Damage, 40.0f, 0.0f, false}, targets, vitals));

        ST_REQUIRE(vitals[0].health == 100.0f && vitals[0].status == pp::ActorVitalStatus::Awake);
        ST_REQUIRE(vitals[1].health == 60.0f && vitals[1].status == pp::ActorVitalStatus::Asleep);
        ST_REQUIRE(vitals[2].health == 60.0f && vitals[2].status == pp::ActorVitalStatus::Awake);
        return log;
    };

    const std::vector<pp::ShotResolution> runA = runScenario();
    const std::vector<pp::ShotResolution> runB = runScenario();
    ST_REQUIRE(runA.size() == 3u && runB.size() == 3u);

    ST_REQUIRE(runA[0].trace.hitKind == pp::ShotHitKind::Actor && runA[0].trace.hitActorId == 10u);
    ST_REQUIRE(runA[0].impact.transitionedToAsleep && runA[0].impact.damageApplied == 0.0f);
    ST_REQUIRE(runA[1].trace.hitKind == pp::ShotHitKind::World && runA[1].trace.occludedByWorld);
    ST_REQUIRE(!runA[1].impact.affected);
    ST_REQUIRE(runA[2].trace.hitKind == pp::ShotHitKind::Actor && runA[2].trace.hitActorId == 20u);
    ST_REQUIRE_NEAR(runA[2].impact.damageApplied, 40.0, 1e-5);

    // Exact deterministic repeatability across runs.
    for (std::size_t i = 0u; i < runA.size(); ++i) {
        ST_REQUIRE(runA[i].trace.status == runB[i].trace.status);
        ST_REQUIRE(runA[i].trace.hitKind == runB[i].trace.hitKind);
        ST_REQUIRE(runA[i].trace.hitActorId == runB[i].trace.hitActorId);
        ST_REQUIRE(runA[i].trace.distance == runB[i].trace.distance);
        ST_REQUIRE(runA[i].trace.fraction == runB[i].trace.fraction);
        ST_REQUIRE(runA[i].trace.hitTimeSeconds == runB[i].trace.hitTimeSeconds);
        ST_REQUIRE(runA[i].trace.hitPoint.x == runB[i].trace.hitPoint.x);
        ST_REQUIRE(runA[i].trace.hitPoint.y == runB[i].trace.hitPoint.y);
        ST_REQUIRE(runA[i].trace.hitPoint.z == runB[i].trace.hitPoint.z);
        ST_REQUIRE(runA[i].impact.newStatus == runB[i].impact.newStatus);
        ST_REQUIRE(runA[i].impact.damageApplied == runB[i].impact.damageApplied);
        ST_REQUIRE(runA[i].impact.sleepApplied == runB[i].impact.sleepApplied);
    }
}

void testValidationAndFailClosedSafety() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const pp::ShotActorTarget validTarget = makeBoxTarget(1u, {0.0f, 0.0f, 10.0f}, {1.0f, 1.0f, 1.0f});

    // Invalid rays and parameters fail closed without NaN outputs.
    ST_REQUIRE(pp::traceShot(pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, 10.0f),
                             &validTarget, 1u).status == pp::ShotTraceStatus::InvalidRay);
    ST_REQUIRE(pp::traceShot(pp::makeShotQueryFromRay({qnan, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 10.0f),
                             &validTarget, 1u).status == pp::ShotTraceStatus::InvalidRay);
    ST_REQUIRE(pp::traceShot(pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, inf}, 10.0f),
                             &validTarget, 1u).status == pp::ShotTraceStatus::InvalidRay);
    ST_REQUIRE(pp::traceShot(pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, -1.0f),
                             &validTarget, 1u).status == pp::ShotTraceStatus::InvalidParameters);
    ST_REQUIRE(pp::traceShot(pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 10.0f, -0.1f),
                             &validTarget, 1u).status == pp::ShotTraceStatus::InvalidParameters);

    pp::ShotQuery badOcc = pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 10.0f);
    badOcc.hasWorldOcclusion = true;
    badOcc.worldOcclusionDistance = -0.5f;
    ST_REQUIRE(pp::traceShot(badOcc, &validTarget, 1u).status == pp::ShotTraceStatus::InvalidParameters);

    ST_REQUIRE(pp::traceShot(pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 10.0f),
                             nullptr, 1u).status == pp::ShotTraceStatus::InvalidParameters);

    // Invalid world occluder distance fails closed.
    const pp::ShotTraceResult badWorldCb = pp::traceShotWithWorld(
        pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 10.0f),
        &validTarget,
        1u,
        [&](pp::Point, pp::Point, float) { return pp::WorldOcclusionHit{true, qnan, {}}; });
    ST_REQUIRE(badWorldCb.status == pp::ShotTraceStatus::InvalidParameters);

    // Inverted bounds or NaN velocity are skipped cleanly without preventing valid neighbor hits.
    pp::ShotActorTarget invertedTarget{};
    invertedTarget.id = 2u;
    invertedTarget.bounds = pp::Bounds{{2.0f, 2.0f, 6.0f}, {-2.0f, -2.0f, 4.0f}};
    pp::ShotActorTarget nanVelTarget = makeBoxTarget(3u, {0.0f, 0.0f, 5.0f}, {1.0f, 1.0f, 1.0f}, {qnan, 0.0f, 0.0f});
    const std::vector<pp::ShotActorTarget> mixed{invertedTarget, nanVelTarget, validTarget};
    const pp::ShotTraceResult mixedRes =
        pp::traceShot(pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f), mixed);
    ST_REQUIRE(mixedRes.status == pp::ShotTraceStatus::Ok);
    ST_REQUIRE(mixedRes.hitKind == pp::ShotHitKind::Actor);
    ST_REQUIRE(mixedRes.hitActorId == 1u);
    ST_REQUIRE(mixedRes.skippedInvalidActors == 2u);
    ST_REQUIRE(mixedRes.testedActors == 1u);

    // Mismatched targets / vitalStates vector sizes fail closed.
    std::vector<pp::ActorVitalState> wrongSizeVitals(1u);
    const pp::ShotResolution mismatch = pp::resolveShot(
        pp::makeShotQueryFromRay({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f),
        {pp::ShotEffectMode::Damage, 10.0f, 0.0f, false},
        mixed,
        wrongSizeVitals);
    ST_REQUIRE(mismatch.trace.status == pp::ShotTraceStatus::InvalidParameters);

    // Negative / NaN damage, sleep, dt, and unknown enum modes are safely sanitized.
    pp::ActorVitalState s{};
    const pp::ShotApplyResult negDmg =
        pp::applyShotPayload(s, {pp::ShotEffectMode::Damage, -50.0f, 0.0f, false});
    ST_REQUIRE(!negDmg.affected && s.health == 100.0f);
    const pp::ShotApplyResult nanSleep =
        pp::applyShotPayload(s, {pp::ShotEffectMode::Sleep, 0.0f, qnan, false});
    ST_REQUIRE(!nanSleep.affected && s.sleepMeter == 0.0f);
    const pp::ShotApplyResult badMode =
        pp::applyShotPayload(s, {static_cast<pp::ShotEffectMode>(99), 50.0f, 50.0f, false});
    ST_REQUIRE(!badMode.affected && s.health == 100.0f && s.sleepMeter == 0.0f);
    ST_REQUIRE(!pp::stepActorVitalState(s, -5.0f));
    ST_REQUIRE(!pp::stepActorVitalState(s, qnan));
    ST_REQUIRE(std::isfinite(s.health) && std::isfinite(s.sleepMeter));
}

void testAuthenticTranqAbsorptionOverdoseAndWakeup() {
    // 1. Non-lethal multi-tick overdose continues draining after KO, and wake-up leaves zero stale sedative.
    {
        pp::ActorVitalState s{};
        s.maxHealth = 1000.0f;
        s.health = 1000.0f;
        s.sleepThreshold = 400.0f;
        s.sleepDurationSeconds = 5.0f;
        s.tranqScaleDivisor = 1.0f;
        s.tranqAbsorptionRatePerSec = 76.0f;

        // Queue 500 pts (100 pts over sleepThreshold -> should knock out at 400 and drain full 100 HP while Asleep).
        const pp::ShotApplyResult r =
            pp::applyShotPayload(s, {pp::ShotEffectMode::Sleep, 0.0f, 500.0f, false});
        ST_REQUIRE(r.affected && s.status == pp::ActorVitalStatus::Awake);
        ST_REQUIRE_NEAR(s.sleepPendingDose, 500.0, 1e-4);

        // Step 5.5s at 60Hz -> enters Asleep around 5.26s, with leftover ~82 pts still absorbing.
        for (int i = 0; i < 330; ++i) {
            ST_REQUIRE(!pp::stepActorVitalState(s, 1.0f / 60.0f));
        }
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Asleep);
        ST_REQUIRE(s.sleepPendingDose > 50.0f);
        ST_REQUIRE(s.health < 995.0f && s.health > 900.0f);

        // Step 2.0s more -> full 100 HP overdose completes while Asleep (health ~ 900, sleepPendingDose == 0).
        for (int i = 0; i < 120; ++i) {
            ST_REQUIRE(!pp::stepActorVitalState(s, 1.0f / 60.0f));
        }
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Asleep);
        ST_REQUIRE_NEAR(s.sleepPendingDose, 0.0, 1e-4);
        ST_REQUIRE_NEAR(s.health, 900.0, 0.25);

        // Step until wake-up -> returns true, Awake, and subsequent steps must NOT phantom-re-KO.
        bool woke = false;
        for (int i = 0; i < 300 && !woke; ++i) {
            woke = pp::stepActorVitalState(s, 1.0f / 60.0f);
        }
        ST_REQUIRE(woke);
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Awake);
        ST_REQUIRE_NEAR(s.sleepMeter, 0.0, 1e-6);
        ST_REQUIRE_NEAR(s.sleepPendingDose, 0.0, 1e-6);
        for (int i = 0; i < 120; ++i) {
            ST_REQUIRE(!pp::stepActorVitalState(s, 1.0f / 60.0f));
        }
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Awake);
    }

    // 2. Lethal excess tranq queued while Awake kills the sleeping dino via continued overdose absorption.
    {
        pp::ActorVitalState s{};
        s.maxHealth = 300.0f;
        s.health = 300.0f;
        s.sleepThreshold = 200.0f;
        s.sleepDurationSeconds = 180.0f;
        s.tranqScaleDivisor = 1.0f;
        s.tranqAbsorptionRatePerSec = 76.0f;

        // 600 pts > 200 (sleep) + 300 (HP) -> sleeps at ~2.63s, dies of overdose around ~6.58s.
        (void)pp::applyShotPayload(s, {pp::ShotEffectMode::Sleep, 0.0f, 600.0f, false});
        bool sawAsleep = false;
        for (int i = 0; i < 600; ++i) {
            (void)pp::stepActorVitalState(s, 1.0f / 60.0f);
            if (s.status == pp::ActorVitalStatus::Asleep) sawAsleep = true;
            if (s.status == pp::ActorVitalStatus::Defeated) break;
        }
        ST_REQUIRE(sawAsleep);
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Defeated);
        ST_REQUIRE_NEAR(s.health, 0.0, 1e-6);
        ST_REQUIRE_NEAR(s.sleepPendingDose, 0.0, 1e-6);
        ST_REQUIRE_NEAR(s.sleepMeter, 0.0, 1e-6);
    }

    // 3. Shooting an already-Asleep dino (even with indefinite sleep) queues overdose and kills it.
    {
        pp::ActorVitalState s{};
        s.maxHealth = 150.0f;
        s.health = 150.0f;
        s.sleepThreshold = 100.0f;
        s.sleepDurationSeconds = 0.0f; // Indefinite sleep
        s.tranqScaleDivisor = 1.0f;
        s.tranqAbsorptionRatePerSec = 76.0f;
        s.status = pp::ActorVitalStatus::Asleep;

        const pp::ShotApplyResult extra =
            pp::applyShotPayload(s, {pp::ShotEffectMode::Sleep, 0.0f, 200.0f, false});
        ST_REQUIRE(extra.affected);
        ST_REQUIRE_NEAR(s.sleepPendingDose, 200.0, 1e-4);

        for (int i = 0; i < 240; ++i) {
            ST_REQUIRE(!pp::stepActorVitalState(s, 1.0f / 60.0f));
            if (s.status == pp::ActorVitalStatus::Defeated) break;
        }
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Defeated);
        ST_REQUIRE_NEAR(s.health, 0.0, 1e-6);
        ST_REQUIRE_NEAR(s.sleepPendingDose, 0.0, 1e-6);
    }

    // 4. Short sleep duration wake-up clears any residual unabsorbed dose so waking dino stays Awake.
    {
        pp::ActorVitalState s{};
        s.maxHealth = 1000.0f;
        s.health = 1000.0f;
        s.sleepThreshold = 100.0f;
        s.sleepDurationSeconds = 0.5f;
        s.sleepRemainingSeconds = 0.5f;
        s.tranqAbsorptionRatePerSec = 76.0f;
        s.status = pp::ActorVitalStatus::Asleep;
        s.sleepPendingDose = 500.0f; // More than 0.5 * 76 = 38 pts

        bool woke = false;
        for (int i = 0; i < 40 && !woke; ++i) {
            woke = pp::stepActorVitalState(s, 1.0f / 60.0f);
        }
        ST_REQUIRE(woke);
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Awake);
        ST_REQUIRE_NEAR(s.sleepPendingDose, 0.0, 1e-6);
        ST_REQUIRE(s.health < 970.0f && s.health > 955.0f);

        for (int i = 0; i < 120; ++i) {
            ST_REQUIRE(!pp::stepActorVitalState(s, 1.0f / 60.0f));
        }
        ST_REQUIRE(s.status == pp::ActorVitalStatus::Awake);
    }
}

} // namespace

int main() {
    try {
        testStaticNearestHitAndTies();
        testSweptMovingActorAabbs();
        testWorldOcclusionAndOwnerExclusion();
        testHealthAndNonlethalSleepStates();
        testEndToEndResolutionAndDeterminism();
        testValidationAndFailClosedSafety();
        testAuthenticTranqAbsorptionOverdoseAndWakeup();
        std::cout << "shot_trace_tests: all synthetic checks passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "shot_trace_tests failed: " << ex.what() << "\n";
        return 1;
    }
}
