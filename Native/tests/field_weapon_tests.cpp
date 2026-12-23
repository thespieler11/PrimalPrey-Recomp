#include "core/field_weapon.hpp"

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

static_assert(std::is_aggregate_v<pp::FieldWeaponConfig>, "FieldWeaponConfig must be an aggregate");
static_assert(std::is_aggregate_v<pp::FieldWeaponState>, "FieldWeaponState must be an aggregate");
static_assert(std::is_aggregate_v<pp::FieldWeaponInput>, "FieldWeaponInput must be an aggregate");
static_assert(std::is_aggregate_v<pp::FieldWeaponRay>, "FieldWeaponRay must be an aggregate");
static_assert(std::is_aggregate_v<pp::FieldWeaponStepResult>,
              "FieldWeaponStepResult must be an aggregate");

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void requireCheck(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("field_weapon test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("field_weapon near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tol));
    }
}

#define FW_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define FW_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)

void requirePointNear(pp::Point actual, pp::Point expected, double tol) {
    FW_REQUIRE_NEAR(actual.x, expected.x, tol);
    FW_REQUIRE_NEAR(actual.y, expected.y, tol);
    FW_REQUIRE_NEAR(actual.z, expected.z, tol);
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

void testAimZoomAndFov() {
    // 1. Hold-to-aim smooth blend, variable zoom clamping, optical FOV & look sensitivity math.
    {
        pp::FieldWeaponConfig cfg{};
        cfg.aimTransitionSeconds = 0.25f;
        cfg.aimZoomMin = 2.0f;
        cfg.aimZoomMax = 6.0f;
        cfg.aimZoomStep = 2.0f;
        cfg.toggleAim = false;

        pp::FieldWeaponState st = pp::makeFieldWeaponState(cfg);
        FW_REQUIRE(!st.aiming);
        FW_REQUIRE_NEAR(st.aimBlend, 0.0, 1e-6);
        FW_REQUIRE_NEAR(st.aimZoomTarget, 2.0, 1e-6);
        FW_REQUIRE_NEAR(st.effectiveZoom, 1.0, 1e-6);

        // Zoom delta while NOT aiming must be ignored.
        pp::FieldWeaponInput hipZoom{};
        hipZoom.zoomDelta = 2.0f;
        const auto rHip = pp::stepFieldWeaponState(st, cfg, hipZoom, 0.125f);
        FW_REQUIRE(!rHip.aiming);
        FW_REQUIRE_NEAR(st.aimZoomTarget, 2.0, 1e-6);
        FW_REQUIRE_NEAR(rHip.effectiveZoom, 1.0, 1e-6);

        // Hold aim for half transition (0.125 / 0.25 = 0.5) and step zoom +1 notch (2x -> 4x).
        pp::FieldWeaponInput aimIn{};
        aimIn.aimHeld = true;
        aimIn.zoomDelta = 1.0f;
        const auto rHalf = pp::stepFieldWeaponState(st, cfg, aimIn, 0.125f);
        FW_REQUIRE(rHalf.aimPressed && !rHalf.aimReleased);
        FW_REQUIRE(rHalf.aiming);
        FW_REQUIRE_NEAR(rHalf.aimBlend, 0.5, 1e-6);
        FW_REQUIRE_NEAR(st.aimZoomTarget, 4.0, 1e-6);
        FW_REQUIRE_NEAR(rHalf.effectiveZoom, 2.5, 1e-6); // 1 + (4 - 1) * 0.5

        // Step zoom past max -> clamps to 6x; finish blend to 1.0.
        aimIn.zoomDelta = 5.0f;
        const auto rFull = pp::stepFieldWeaponState(st, cfg, aimIn, 0.25f);
        FW_REQUIRE(!rFull.aimPressed);
        FW_REQUIRE(rFull.aiming);
        FW_REQUIRE_NEAR(rFull.aimBlend, 1.0, 1e-6);
        FW_REQUIRE_NEAR(st.aimZoomTarget, 6.0, 1e-6);
        FW_REQUIRE_NEAR(rFull.effectiveZoom, 6.0, 1e-6);

        // Zoom down below min -> clamps to 2x.
        aimIn.zoomDelta = -10.0f;
        const auto rMinZoom = pp::stepFieldWeaponState(st, cfg, aimIn, 0.0f);
        FW_REQUIRE_NEAR(st.aimZoomTarget, 2.0, 1e-6);
        FW_REQUIRE_NEAR(rMinZoom.effectiveZoom, 2.0, 1e-6);

        // Optical FOV check: 90 deg (pi/2) at 2x zoom => 2 * atan(tan(pi/4) / 2) = 2 * atan(0.5).
        constexpr float kHalfPi = 1.57079632679f;
        const float fov1x = pp::computeZoomedVerticalFovRadians(kHalfPi, 1.0f);
        const float fov2x = pp::computeZoomedVerticalFovRadians(kHalfPi, rMinZoom.effectiveZoom);
        FW_REQUIRE_NEAR(fov1x, kHalfPi, 1e-6);
        FW_REQUIRE_NEAR(fov2x, 2.0 * std::atan(0.5), 1e-5);
        FW_REQUIRE_NEAR(pp::computeAimLookSensitivityScale(1.0f), 1.0, 1e-6);
        FW_REQUIRE_NEAR(pp::computeAimLookSensitivityScale(2.0f), 0.5, 1e-6);
        FW_REQUIRE(pp::computeZoomedVerticalFovRadians(0.0f, 2.0f) == 0.0f);
        FW_REQUIRE(pp::computeZoomedVerticalFovRadians(3.5f, 2.0f) == 0.0f);

        // Release aim -> blends back down.
        pp::FieldWeaponInput releaseAim{};
        const auto rOutHalf = pp::stepFieldWeaponState(st, cfg, releaseAim, 0.125f);
        FW_REQUIRE(!rOutHalf.aimPressed && rOutHalf.aimReleased);
        FW_REQUIRE(!rOutHalf.aiming);
        FW_REQUIRE_NEAR(rOutHalf.aimBlend, 0.5, 1e-6);
        FW_REQUIRE_NEAR(rOutHalf.effectiveZoom, 1.5, 1e-6);
        const auto rOutDone = pp::stepFieldWeaponState(st, cfg, releaseAim, 0.125f);
        FW_REQUIRE_NEAR(rOutDone.aimBlend, 0.0, 1e-6);
        FW_REQUIRE_NEAR(rOutDone.effectiveZoom, 1.0, 1e-6);
    }

    // 2. Toggle-aim, instant transition, reload aim suppression, and focus-loss reset.
    {
        pp::FieldWeaponConfig cfg{};
        cfg.aimTransitionSeconds = 0.0f;
        cfg.aimZoomMin = 3.0f;
        cfg.aimZoomMax = 3.0f;
        cfg.toggleAim = true;
        cfg.allowAimWhileReloading = false;
        cfg.reloadDurationSeconds = 1.0f;
        cfg.magazineCapacity = 4u;

        pp::FieldWeaponState st = pp::makeFieldWeaponState(cfg);
        st.ammoInMagazine = 2u;

        pp::FieldWeaponInput aimPress{};
        aimPress.aimHeld = true;
        const auto rOn = pp::stepFieldWeaponState(st, cfg, aimPress, 0.0f);
        FW_REQUIRE(rOn.aimPressed && rOn.aiming);
        FW_REQUIRE_NEAR(rOn.aimBlend, 1.0, 1e-6);
        FW_REQUIRE_NEAR(rOn.effectiveZoom, 3.0, 1e-6);

        // Holding aim button in toggle mode keeps aim latched (does not re-toggle).
        const auto rHeld = pp::stepFieldWeaponState(st, cfg, aimPress, 0.0f);
        FW_REQUIRE(!rHeld.aimPressed && rHeld.aiming);

        // Starting a reload suppresses aim and clears toggle latch.
        pp::FieldWeaponInput reloadPress{};
        reloadPress.reloadHeld = true;
        const auto rRel = pp::stepFieldWeaponState(st, cfg, reloadPress, 0.0f);
        FW_REQUIRE(rRel.reloadStarted && !rRel.aiming);
        FW_REQUIRE(!st.aimLatched);
        FW_REQUIRE_NEAR(rRel.aimBlend, 0.0, 1e-6);
        FW_REQUIRE_NEAR(rRel.effectiveZoom, 1.0, 1e-6);

        // Trying to toggle aim while reloading is suppressed.
        const auto rTryAim = pp::stepFieldWeaponState(st, cfg, aimPress, 0.5f);
        FW_REQUIRE(!rTryAim.aiming && !st.aimLatched);

        // Complete reload -> stays un-aimed because latch was cleared.
        const auto rDone = pp::stepFieldWeaponState(st, cfg, pp::FieldWeaponInput{}, 0.5f);
        FW_REQUIRE(rDone.reloadCompleted && !rDone.aiming);

        // Toggle back on, then lose focus -> clears latch and drops aim.
        FW_REQUIRE(pp::stepFieldWeaponState(st, cfg, aimPress, 0.0f).aiming);
        pp::FieldWeaponInput unfocused{};
        unfocused.focused = false;
        unfocused.aimHeld = true;
        const auto rBlur = pp::stepFieldWeaponState(st, cfg, unfocused, 0.0f);
        FW_REQUIRE(!rBlur.aiming && !st.aimLatched);
        FW_REQUIRE_NEAR(rBlur.effectiveZoom, 1.0, 1e-6);

        // allowAimWhileReloading = true permits aiming during reload.
        cfg.allowAimWhileReloading = true;
        st.ammoInMagazine = 1u;
        pp::FieldWeaponInput both{};
        both.aimHeld = true;
        both.reloadHeld = true;
        const auto rAllow = pp::stepFieldWeaponState(st, cfg, both, 0.0f);
        FW_REQUIRE(rAllow.reloadStarted && rAllow.aiming);
        FW_REQUIRE_NEAR(rAllow.effectiveZoom, 3.0, 1e-6);
    }
}

void testFireEdgesAndCooldown() {
    // 1. SemiAuto rising/falling trigger edges, trigger release requirement, and cooldown gate.
    {
        pp::FieldWeaponConfig cfg{};
        cfg.fireMode = pp::WeaponFireMode::SemiAuto;
        cfg.fireIntervalSeconds = 0.5f;
        cfg.magazineCapacity = 2u;
        cfg.initialReserveAmmo = 0u;

        pp::FieldWeaponState st = pp::makeFieldWeaponState(cfg);
        pp::FieldWeaponInput fireDown{};
        fireDown.fireHeld = true;
        pp::FieldWeaponInput fireUp{};

        // Tick 1: rising edge fires shot 1.
        const auto r1 = pp::stepFieldWeaponState(st, cfg, fireDown, 0.0f);
        FW_REQUIRE(r1.firePressed && !r1.fireReleased);
        FW_REQUIRE(r1.fired && r1.blockReason == pp::FieldWeaponBlockReason::None);
        FW_REQUIRE(st.ammoInMagazine == 1u && st.shotsFired == 1u);
        FW_REQUIRE_NEAR(st.cooldownRemainingSeconds, 0.5, 1e-6);

        // Tick 2: held past cooldown expiry must NOT refire in SemiAuto.
        const auto r2 = pp::stepFieldWeaponState(st, cfg, fireDown, 0.75f);
        FW_REQUIRE(!r2.firePressed && !r2.fired);
        FW_REQUIRE(r2.blockReason == pp::FieldWeaponBlockReason::WaitingForTriggerRelease);
        FW_REQUIRE_NEAR(st.cooldownRemainingSeconds, 0.0, 1e-6);
        FW_REQUIRE(st.ammoInMagazine == 1u);

        // Tick 3: release reports fireReleased.
        const auto r3 = pp::stepFieldWeaponState(st, cfg, fireUp, 0.0f);
        FW_REQUIRE(!r3.firePressed && r3.fireReleased && !r3.fired);
        FW_REQUIRE(r3.blockReason == pp::FieldWeaponBlockReason::NoFireInput);

        // Tick 4: fresh rising edge fires shot 2 (emptying magazine).
        const auto r4 = pp::stepFieldWeaponState(st, cfg, fireDown, 0.0f);
        FW_REQUIRE(r4.firePressed && r4.fired);
        FW_REQUIRE(st.ammoInMagazine == 0u && st.shotsFired == 2u);

        // Tick 5: release & quickly re-press while cooldown still active -> blocked by Cooldown.
        (void)pp::stepFieldWeaponState(st, cfg, fireUp, 0.125f);
        const auto r5 = pp::stepFieldWeaponState(st, cfg, fireDown, 0.125f);
        FW_REQUIRE(r5.firePressed && !r5.fired && !r5.dryFired);
        FW_REQUIRE(r5.blockReason == pp::FieldWeaponBlockReason::Cooldown);
        FW_REQUIRE_NEAR(st.cooldownRemainingSeconds, 0.25, 1e-6);

        // Tick 6: release, wait out cooldown, press on empty -> dryFired on rising edge only.
        (void)pp::stepFieldWeaponState(st, cfg, fireUp, 0.25f);
        const auto rDry1 = pp::stepFieldWeaponState(st, cfg, fireDown, 0.0f);
        FW_REQUIRE(rDry1.firePressed && !rDry1.fired && rDry1.dryFired);
        FW_REQUIRE(rDry1.blockReason == pp::FieldWeaponBlockReason::Empty);

        // Holding trigger on empty does NOT repeat dryFired.
        const auto rDryHold = pp::stepFieldWeaponState(st, cfg, fireDown, 0.25f);
        FW_REQUIRE(!rDryHold.firePressed && !rDryHold.dryFired);
        FW_REQUIRE(rDryHold.blockReason == pp::FieldWeaponBlockReason::WaitingForTriggerRelease);
    }

    // 2. FullAuto automatic cadence while held, dry-fire edge only once, and zero-interval burst.
    {
        pp::FieldWeaponConfig cfg{};
        cfg.fireMode = pp::WeaponFireMode::FullAuto;
        cfg.fireIntervalSeconds = 0.25f;
        cfg.magazineCapacity = 2u;
        cfg.initialReserveAmmo = 0u;

        pp::FieldWeaponState st = pp::makeFieldWeaponState(cfg);
        pp::FieldWeaponInput fireDown{};
        fireDown.fireHeld = true;

        const auto r1 = pp::stepFieldWeaponState(st, cfg, fireDown, 0.0f);
        FW_REQUIRE(r1.fired && st.ammoInMagazine == 1u);

        const auto rMid = pp::stepFieldWeaponState(st, cfg, fireDown, 0.125f);
        FW_REQUIRE(!rMid.fired && rMid.blockReason == pp::FieldWeaponBlockReason::Cooldown);

        // Cooldown expires while still held -> automatically fires round 2.
        const auto r2 = pp::stepFieldWeaponState(st, cfg, fireDown, 0.125f);
        FW_REQUIRE(!r2.firePressed && r2.fired && st.ammoInMagazine == 0u);

        // Holding after empty -> Empty block, no dry-fire click because not a rising edge.
        const auto rEmptyHeld = pp::stepFieldWeaponState(st, cfg, fireDown, 0.25f);
        FW_REQUIRE(!rEmptyHeld.fired && !rEmptyHeld.dryFired);
        FW_REQUIRE(rEmptyHeld.blockReason == pp::FieldWeaponBlockReason::Empty);

        // Release + fresh press on empty -> single dry-fire click.
        (void)pp::stepFieldWeaponState(st, cfg, pp::FieldWeaponInput{}, 0.0f);
        const auto rDryClick = pp::stepFieldWeaponState(st, cfg, fireDown, 0.0f);
        FW_REQUIRE(rDryClick.dryFired && rDryClick.blockReason == pp::FieldWeaponBlockReason::Empty);

        // Zero cooldown interval fires once per tick while held.
        cfg.fireIntervalSeconds = 0.0f;
        cfg.magazineCapacity = 3u;
        st = pp::makeFieldWeaponState(cfg);
        FW_REQUIRE(pp::stepFieldWeaponState(st, cfg, fireDown, 0.0f).fired);
        FW_REQUIRE(pp::stepFieldWeaponState(st, cfg, fireDown, 0.0f).fired);
        FW_REQUIRE(st.ammoInMagazine == 1u && st.shotsFired == 2u);
    }
}

void testAmmoAndReload() {
    // 1. Timed partial reload, progress reporting, short reserve, and reload cancellation.
    {
        pp::FieldWeaponConfig cfg{};
        cfg.magazineCapacity = 5u;
        cfg.initialReserveAmmo = 4u;
        cfg.reloadDurationSeconds = 1.0f;

        pp::FieldWeaponState st = pp::makeFieldWeaponState(cfg);
        pp::FieldWeaponInput reloadBtn{};
        reloadBtn.reloadHeld = true;

        // Full magazine ignores reload request.
        FW_REQUIRE(!pp::canStartFieldWeaponReload(st, cfg));
        const auto rFull = pp::stepFieldWeaponState(st, cfg, reloadBtn, 0.0f);
        FW_REQUIRE(!rFull.reloadStarted && !st.reloading);

        // Fire 2 rounds -> 3 in mag, 4 in reserve.
        st.ammoInMagazine = 3u;
        (void)pp::stepFieldWeaponState(st, cfg, pp::FieldWeaponInput{}, 0.0f); // release reload key

        // Start partial reload (needs 2 rounds).
        FW_REQUIRE(pp::canStartFieldWeaponReload(st, cfg));
        const auto rStart = pp::stepFieldWeaponState(st, cfg, reloadBtn, 0.0f);
        FW_REQUIRE(rStart.reloadPressed && rStart.reloadStarted && !rStart.reloadCompleted);
        FW_REQUIRE(st.reloading);
        FW_REQUIRE_NEAR(pp::fieldWeaponReloadProgress(st, cfg), 0.0, 1e-6);

        // Halfway through reload: firing is blocked and progress is 0.5.
        pp::FieldWeaponInput tryFire{};
        tryFire.fireHeld = true;
        const auto rMid = pp::stepFieldWeaponState(st, cfg, tryFire, 0.5f);
        FW_REQUIRE(!rMid.fired && rMid.blockReason == pp::FieldWeaponBlockReason::Reloading);
        FW_REQUIRE_NEAR(pp::fieldWeaponReloadProgress(st, cfg), 0.5, 1e-6);

        // Complete reload: loads 2 rounds (mag 3 -> 5, reserve 4 -> 2).
        const auto rEnd = pp::stepFieldWeaponState(st, cfg, pp::FieldWeaponInput{}, 0.5f);
        FW_REQUIRE(rEnd.reloadCompleted && rEnd.ammoLoaded == 2u);
        FW_REQUIRE(!st.reloading && st.ammoInMagazine == 5u && st.reserveAmmo == 2u);
        FW_REQUIRE_NEAR(pp::fieldWeaponReloadProgress(st, cfg), 0.0, 1e-6);

        // Short reserve reload (mag 1, reserve 2 -> loads 2, mag 3, reserve 0).
        st.ammoInMagazine = 1u;
        FW_REQUIRE(pp::stepFieldWeaponState(st, cfg, reloadBtn, 0.0f).reloadStarted);
        const auto rShort = pp::stepFieldWeaponState(st, cfg, pp::FieldWeaponInput{}, 1.0f);
        FW_REQUIRE(rShort.reloadCompleted && rShort.ammoLoaded == 2u);
        FW_REQUIRE(st.ammoInMagazine == 3u && st.reserveAmmo == 0u);

        // Empty reserve cannot start reload.
        FW_REQUIRE(!pp::canStartFieldWeaponReload(st, cfg));
        FW_REQUIRE(!pp::stepFieldWeaponState(st, cfg, reloadBtn, 0.0f).reloadStarted);

        // Cancel in-progress reload preserves ammo counts.
        st.reserveAmmo = 5u;
        (void)pp::stepFieldWeaponState(st, cfg, pp::FieldWeaponInput{}, 0.0f);
        FW_REQUIRE(pp::stepFieldWeaponState(st, cfg, reloadBtn, 0.0f).reloadStarted);
        FW_REQUIRE(pp::cancelFieldWeaponReload(st));
        FW_REQUIRE(!pp::cancelFieldWeaponReload(st));
        FW_REQUIRE(!st.reloading && st.ammoInMagazine == 3u && st.reserveAmmo == 5u);
    }

    // 2. Instant reload, infinite reserve, and autoReloadOnEmpty.
    {
        pp::FieldWeaponConfig cfg{};
        cfg.magazineCapacity = 3u;
        cfg.initialReserveAmmo = 0u;
        cfg.infiniteReserve = true;
        cfg.reloadDurationSeconds = 0.0f;
        cfg.autoReloadOnEmpty = true;

        pp::FieldWeaponState st = pp::makeFieldWeaponState(cfg);
        st.ammoInMagazine = 0u;

        // Pressing fire when empty dry-fires and auto-reloads instantly from infinite reserve.
        pp::FieldWeaponInput fire{};
        fire.fireHeld = true;
        const auto r1 = pp::stepFieldWeaponState(st, cfg, fire, 0.0f);
        FW_REQUIRE(!r1.fired && r1.dryFired);
        FW_REQUIRE(r1.blockReason == pp::FieldWeaponBlockReason::Empty);
        FW_REQUIRE(r1.reloadStarted && r1.reloadCompleted && r1.ammoLoaded == 3u);
        FW_REQUIRE(!st.reloading && st.ammoInMagazine == 3u && st.reserveAmmo == 0u);

        // Release and press fire -> now fires cleanly.
        (void)pp::stepFieldWeaponState(st, cfg, pp::FieldWeaponInput{}, 0.0f);
        const auto r2 = pp::stepFieldWeaponState(st, cfg, fire, 0.0f);
        FW_REQUIRE(r2.fired && st.ammoInMagazine == 2u);
    }
}

void testMovingTargetsWorldOcclusionAndPayloads() {
    auto runScenario = []() {
        struct ScenarioLog {
            std::vector<pp::FieldWeaponStepResult> steps;
            pp::FieldWeaponState finalWeapon{};
            std::vector<pp::ActorVitalState> finalVitals;
        };
        ScenarioLog log{};

        // 1. Nonlethal sleep rifle with swept moving-target resolution (maxRange=20, dt=0.5 => 40 u/s).
        pp::FieldWeaponConfig sleepCfg{};
        sleepCfg.fireMode = pp::WeaponFireMode::SemiAuto;
        sleepCfg.fireIntervalSeconds = 0.5f;
        sleepCfg.magazineCapacity = 2u;
        sleepCfg.initialReserveAmmo = 4u;
        sleepCfg.reloadDurationSeconds = 1.0f;
        sleepCfg.maxRange = 20.0f;
        sleepCfg.sweepDurationSeconds = 0.5f;
        sleepCfg.payload = pp::makeSleepShotPayload(35.0f);

        pp::FieldWeaponState weapon = pp::makeFieldWeaponState(sleepCfg);

        std::vector<pp::ShotActorTarget> targets{
            makeBoxTarget(1u, {0.0f, 1.5f, 0.0f}, {0.6f, 1.5f, 0.6f}),                       // Owner
            makeBoxTarget(10u, {-5.0f, 1.5f, 10.0f}, {1.0f, 1.0f, 1.0f}, {20.0f, 0.0f, 0.0f}), // Crosser
            makeBoxTarget(20u, {0.0f, 1.5f, 16.0f}, {1.0f, 1.0f, 1.0f}),                      // Behind wall
        };
        std::vector<pp::ActorVitalState> vitals(3u);
        vitals[1].maxHealth = 100.0f;
        vitals[1].health = 100.0f;
        vitals[1].sleepThreshold = 60.0f;
        vitals[1].sleepDecayPerSecond = 10.0f;
        vitals[1].sleepDurationSeconds = 3.0f;
        vitals[2].maxHealth = 40.0f;
        vitals[2].health = 40.0f;

        pp::FieldWeaponRay ray{};
        ray.origin = {0.0f, 1.5f, 0.0f};
        ray.direction = {0.0f, 0.0f, 1.0f};
        ray.ownerId = 1u;

        int worldCalls = 0;
        float wallDistance = 12.0f;
        auto worldOccluder = [&](pp::Point, pp::Point, float) -> pp::WorldOcclusionHit {
            ++worldCalls;
            return pp::WorldOcclusionHit{true, wallDistance, {0.0f, 0.0f, -1.0f}};
        };

        // Idle tick: worldOccluder MUST NOT be called when weapon does not fire.
        log.steps.push_back(pp::stepFieldWeaponWithWorld(
            weapon, sleepCfg, pp::FieldWeaponInput{}, 0.25f, ray, targets, vitals, worldOccluder));
        FW_REQUIRE(worldCalls == 0);
        FW_REQUIRE(!log.steps.back().fired && !log.steps.back().shotResolved);

        // Shot 1: Swept sleep dart intercepts moving actor 10 at u=0.45, dist=9.0, t=0.225s (before wall at 12).
        pp::FieldWeaponInput fireAim{};
        fireAim.fireHeld = true;
        fireAim.aimHeld = true;
        log.steps.push_back(pp::stepFieldWeaponWithWorld(
            weapon, sleepCfg, fireAim, 0.0f, ray, targets, vitals, worldOccluder));
        const auto& s1 = log.steps.back();
        FW_REQUIRE(worldCalls == 1);
        FW_REQUIRE(s1.fired && s1.shotResolved);
        FW_REQUIRE(s1.shot.trace.hitKind == pp::ShotHitKind::Actor);
        FW_REQUIRE(s1.shot.trace.hitActorId == 10u);
        FW_REQUIRE(s1.shot.trace.skippedOwnerActors == 1u);
        FW_REQUIRE_NEAR(s1.shot.trace.fraction, 0.45, 1e-5);
        FW_REQUIRE_NEAR(s1.shot.trace.distance, 9.0, 1e-5);
        FW_REQUIRE_NEAR(s1.shot.trace.hitTimeSeconds, 0.225, 1e-5);
        requirePointNear(s1.shot.trace.hitPoint, {0.0f, 1.5f, 9.0f}, 1e-5);
        requirePointNear(s1.shot.trace.hitNormal, {0.0f, 0.0f, -1.0f}, 1e-5);
        FW_REQUIRE(s1.shot.impact.affected && s1.shot.impact.damageApplied == 0.0f);
        FW_REQUIRE_NEAR(s1.shot.impact.sleepApplied, 35.0, 1e-5);
        FW_REQUIRE_NEAR(vitals[1].health, 100.0, 1e-6);
        FW_REQUIRE_NEAR(vitals[1].sleepMeter, 35.0, 1e-5);
        FW_REQUIRE(vitals[1].status == pp::ActorVitalStatus::Awake);

        // Wait 0.5s with trigger released -> sleep decays from 35 to 30, cooldown finishes.
        FW_REQUIRE(!pp::stepActorVitalState(vitals[1], 0.5f));
        FW_REQUIRE_NEAR(vitals[1].sleepMeter, 30.0, 1e-5);
        log.steps.push_back(pp::stepFieldWeaponWithWorld(
            weapon, sleepCfg, pp::FieldWeaponInput{}, 0.5f, ray, targets, vitals, worldOccluder));
        FW_REQUIRE(worldCalls == 1);

        // Shot 2: Second sleep dart (+35 -> 65 >= 60) puts actor 10 to sleep with health untouched!
        log.steps.push_back(pp::stepFieldWeaponWithWorld(
            weapon, sleepCfg, fireAim, 0.0f, ray, targets, vitals, worldOccluder));
        const auto& s2 = log.steps.back();
        FW_REQUIRE(worldCalls == 2);
        FW_REQUIRE(s2.fired && s2.shot.trace.hitActorId == 10u);
        FW_REQUIRE(s2.shot.impact.transitionedToAsleep);
        FW_REQUIRE(vitals[1].status == pp::ActorVitalStatus::Asleep);
        FW_REQUIRE_NEAR(vitals[1].health, 100.0, 1e-6);
        FW_REQUIRE_NEAR(vitals[1].sleepRemainingSeconds, 3.0, 1e-5);
        FW_REQUIRE(weapon.ammoInMagazine == 0u);

        // Reload 2 rounds while actor 10 sleeps (1.0s reload -> sleepRemaining drops 3.0 -> 2.0).
        pp::FieldWeaponInput reloadInput{};
        reloadInput.reloadHeld = true;
        log.steps.push_back(pp::stepFieldWeaponWithWorld(
            weapon, sleepCfg, reloadInput, 0.0f, ray, targets, vitals, worldOccluder));
        FW_REQUIRE(log.steps.back().reloadStarted);
        log.steps.push_back(pp::stepFieldWeaponWithWorld(
            weapon, sleepCfg, pp::FieldWeaponInput{}, 1.0f, ray, targets, vitals, worldOccluder));
        FW_REQUIRE(log.steps.back().reloadCompleted && weapon.ammoInMagazine == 2u);
        FW_REQUIRE(!pp::stepActorVitalState(vitals[1], 1.0f));
        FW_REQUIRE_NEAR(vitals[1].sleepRemainingSeconds, 2.0, 1e-5);

        // Move actor 10 off the lane; shoot with damage payload while wall at z=12 blocks actor 20 (z=16).
        targets[1].bounds = pp::makeCenterHalfExtentsBounds({15.0f, 1.5f, 10.0f}, {1.0f, 1.0f, 1.0f});
        targets[1].velocity = {0.0f, 0.0f, 0.0f};
        pp::FieldWeaponConfig dmgCfg = sleepCfg;
        dmgCfg.sweepDurationSeconds = 0.0f;
        dmgCfg.payload = pp::makeDamageShotPayload(40.0f, false);

        log.steps.push_back(pp::stepFieldWeaponWithWorld(
            weapon, dmgCfg, fireAim, 0.0f, ray, targets, vitals, worldOccluder));
        const auto& sWall = log.steps.back();
        FW_REQUIRE(worldCalls == 3);
        FW_REQUIRE(sWall.fired && sWall.shotResolved);
        FW_REQUIRE(sWall.shot.trace.hitKind == pp::ShotHitKind::World);
        FW_REQUIRE(sWall.shot.trace.occludedByWorld);
        FW_REQUIRE_NEAR(sWall.shot.trace.distance, 12.0, 1e-5);
        FW_REQUIRE(!sWall.shot.impact.affected);
        FW_REQUIRE_NEAR(vitals[2].health, 40.0, 1e-6); // Protected by wall!
        FW_REQUIRE(weapon.ammoInMagazine == 1u);

        // Release trigger, clear cooldown, fire via precomputed ray occlusion beyond actor 20 (z=19) -> defeats actor 20.
        (void)pp::stepFieldWeapon(weapon, dmgCfg, pp::FieldWeaponInput{}, 0.5f, ray, targets, vitals);
        pp::FieldWeaponRay clearRay = ray;
        clearRay.hasWorldOcclusion = true;
        clearRay.worldOcclusionDistance = 19.0f;
        log.steps.push_back(pp::stepFieldWeapon(
            weapon, dmgCfg, fireAim, 0.0f, clearRay, targets, vitals));
        const auto& sKill = log.steps.back();
        FW_REQUIRE(sKill.fired && sKill.shotResolved);
        FW_REQUIRE(sKill.shot.trace.hitKind == pp::ShotHitKind::Actor);
        FW_REQUIRE(sKill.shot.trace.hitActorId == 20u);
        FW_REQUIRE(sKill.shot.impact.transitionedToDefeated);
        FW_REQUIRE(vitals[2].status == pp::ActorVitalStatus::Defeated);
        FW_REQUIRE_NEAR(vitals[2].health, 0.0, 1e-6);

        // Auto-wake actor 10 after remaining 2.0s.
        FW_REQUIRE(pp::stepActorVitalState(vitals[1], 2.0f));
        FW_REQUIRE(vitals[1].status == pp::ActorVitalStatus::Awake);
        FW_REQUIRE_NEAR(vitals[1].sleepMeter, 0.0, 1e-6);

        // Combined payload check: Defeated takes precedence over sleep; non-fatal combined applies both.
        pp::FieldWeaponConfig comboCfg = dmgCfg;
        comboCfg.payload = pp::makeCombinedShotPayload(20.0f, 60.0f, true);
        weapon = pp::makeFieldWeaponState(comboCfg);
        targets[1].bounds = pp::makeCenterHalfExtentsBounds({0.0f, 1.5f, 10.0f}, {1.0f, 1.0f, 1.0f});
        const auto sCombo = pp::stepFieldWeapon(weapon, comboCfg, fireAim, 0.0f, clearRay, targets, vitals);
        FW_REQUIRE(sCombo.fired && sCombo.shot.trace.hitActorId == 10u);
        FW_REQUIRE(sCombo.shot.impact.transitionedToAsleep && !sCombo.shot.impact.transitionedToDefeated);
        FW_REQUIRE_NEAR(vitals[1].health, 80.0, 1e-5);
        FW_REQUIRE(vitals[1].status == pp::ActorVitalStatus::Asleep);
        log.steps.push_back(sCombo);

        log.finalWeapon = weapon;
        log.finalVitals = vitals;
        return log;
    };

    const auto runA = runScenario();
    const auto runB = runScenario();
    FW_REQUIRE(runA.steps.size() == runB.steps.size());
    FW_REQUIRE(runA.finalWeapon.ammoInMagazine == runB.finalWeapon.ammoInMagazine);
    FW_REQUIRE(runA.finalWeapon.shotsFired == runB.finalWeapon.shotsFired);
    for (std::size_t i = 0u; i < runA.steps.size(); ++i) {
        FW_REQUIRE(runA.steps[i].fired == runB.steps[i].fired);
        FW_REQUIRE(runA.steps[i].shot.trace.hitKind == runB.steps[i].shot.trace.hitKind);
        FW_REQUIRE(runA.steps[i].shot.trace.hitActorId == runB.steps[i].shot.trace.hitActorId);
        FW_REQUIRE(runA.steps[i].shot.trace.distance == runB.steps[i].shot.trace.distance);
        FW_REQUIRE(runA.steps[i].shot.trace.hitTimeSeconds == runB.steps[i].shot.trace.hitTimeSeconds);
        FW_REQUIRE(runA.steps[i].shot.impact.damageApplied == runB.steps[i].shot.impact.damageApplied);
        FW_REQUIRE(runA.steps[i].shot.impact.sleepApplied == runB.steps[i].shot.impact.sleepApplied);
        FW_REQUIRE(runA.steps[i].shot.impact.newStatus == runB.steps[i].shot.impact.newStatus);
    }
}

void testValidationAndFailClosed() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    pp::FieldWeaponConfig validCfg{};
    pp::FieldWeaponState st = pp::makeFieldWeaponState(validCfg);
    std::vector<pp::ShotActorTarget> targets{
        makeBoxTarget(7u, {0.0f, 0.0f, 10.0f}, {1.0f, 1.0f, 1.0f}),
    };
    std::vector<pp::ActorVitalState> vitals(1u);
    pp::FieldWeaponInput fire{};
    fire.fireHeld = true;
    pp::FieldWeaponRay validRay{};

    // 1. Invalid configs fail closed without mutating ammo, cooldown, or actor vitals.
    {
        auto checkBadCfg = [&](pp::FieldWeaponConfig bad) {
            FW_REQUIRE(!pp::isValidFieldWeaponConfig(bad));
            pp::FieldWeaponState localSt = pp::makeFieldWeaponState(validCfg);
            std::vector<pp::ActorVitalState> localVitals = vitals;
            const auto r = pp::stepFieldWeapon(localSt, bad, fire, 0.1f, validRay, targets, localVitals);
            FW_REQUIRE(!r.fired && !r.shotResolved);
            FW_REQUIRE(r.blockReason == pp::FieldWeaponBlockReason::InvalidParameters);
            FW_REQUIRE(r.shot.trace.status == pp::ShotTraceStatus::InvalidParameters);
            FW_REQUIRE(localSt.ammoInMagazine == validCfg.magazineCapacity);
            FW_REQUIRE(localSt.shotsFired == 0u);
            FW_REQUIRE_NEAR(localVitals[0].health, 100.0, 1e-6);
        };

        pp::FieldWeaponConfig c1 = validCfg;
        c1.fireIntervalSeconds = -0.1f;
        checkBadCfg(c1);

        pp::FieldWeaponConfig c2 = validCfg;
        c2.aimZoomMin = 0.5f;
        checkBadCfg(c2);

        pp::FieldWeaponConfig c3 = validCfg;
        c3.aimZoomMin = 3.0f;
        c3.aimZoomMax = 2.0f;
        checkBadCfg(c3);

        pp::FieldWeaponConfig c4 = validCfg;
        c4.maxRange = qnan;
        checkBadCfg(c4);

        pp::FieldWeaponConfig c5 = validCfg;
        c5.fireMode = static_cast<pp::WeaponFireMode>(99);
        checkBadCfg(c5);

        pp::FieldWeaponConfig c6 = validCfg;
        c6.payload.mode = static_cast<pp::ShotEffectMode>(99);
        checkBadCfg(c6);
    }

    // 2. Invalid ray fails closed without consuming ammo or starting cooldown.
    {
        pp::FieldWeaponRay zeroDirRay{};
        zeroDirRay.direction = {0.0f, 0.0f, 0.0f};
        const auto rZero = pp::stepFieldWeapon(st, validCfg, fire, 0.0f, zeroDirRay, targets, vitals);
        FW_REQUIRE(!rZero.fired && !rZero.shotResolved);
        FW_REQUIRE(rZero.blockReason == pp::FieldWeaponBlockReason::InvalidRay);
        FW_REQUIRE(rZero.shot.trace.status == pp::ShotTraceStatus::InvalidRay);
        FW_REQUIRE(st.ammoInMagazine == validCfg.magazineCapacity);
        FW_REQUIRE_NEAR(st.cooldownRemainingSeconds, 0.0, 1e-6);
        FW_REQUIRE(st.shotsFired == 0u);

        pp::resetFieldWeaponInputEdges(st);
        pp::FieldWeaponRay nanOriginRay{};
        nanOriginRay.origin = {qnan, 0.0f, 0.0f};
        const auto rNan = pp::stepFieldWeapon(st, validCfg, fire, 0.0f, nanOriginRay, targets, vitals);
        FW_REQUIRE(!rNan.fired && rNan.blockReason == pp::FieldWeaponBlockReason::InvalidRay);
        FW_REQUIRE(st.ammoInMagazine == validCfg.magazineCapacity);
    }

    // 3. Invalid world occluder return fails closed without consuming ammo or starting cooldown.
    {
        pp::resetFieldWeaponInputEdges(st);
        const auto rBadWorld = pp::stepFieldWeaponWithWorld(
            st,
            validCfg,
            fire,
            0.0f,
            validRay,
            targets,
            vitals,
            [&](pp::Point, pp::Point, float) { return pp::WorldOcclusionHit{true, qnan, {}}; });
        FW_REQUIRE(!rBadWorld.fired && !rBadWorld.shotResolved);
        FW_REQUIRE(rBadWorld.blockReason == pp::FieldWeaponBlockReason::InvalidParameters);
        FW_REQUIRE(rBadWorld.shot.trace.status == pp::ShotTraceStatus::InvalidParameters);
        FW_REQUIRE(st.ammoInMagazine == validCfg.magazineCapacity);
        FW_REQUIRE_NEAR(st.cooldownRemainingSeconds, 0.0, 1e-6);
    }

    // 4. Mismatched targets/vitalStates sizes and null pointers fail closed.
    {
        std::vector<pp::ActorVitalState> wrongVitals(2u);
        const auto rMismatch = pp::stepFieldWeapon(st, validCfg, fire, 0.0f, validRay, targets, wrongVitals);
        FW_REQUIRE(!rMismatch.fired && rMismatch.blockReason == pp::FieldWeaponBlockReason::InvalidParameters);
        FW_REQUIRE(rMismatch.shot.trace.status == pp::ShotTraceStatus::InvalidParameters);

        const auto rNull = pp::stepFieldWeapon(st, validCfg, fire, 0.0f, validRay, nullptr, vitals.data(), 1u);
        FW_REQUIRE(!rNull.fired && rNull.blockReason == pp::FieldWeaponBlockReason::InvalidParameters);
    }

    // 5. Negative / NaN dt, NaN zoomDelta, and corrupted state values sanitize cleanly.
    {
        pp::FieldWeaponState dirty{};
        dirty.ammoInMagazine = 999u;
        dirty.cooldownRemainingSeconds = qnan;
        dirty.reloading = false;
        dirty.reloadRemainingSeconds = 5.0f;
        dirty.aimBlend = inf;
        dirty.aimZoomTarget = qnan;

        pp::FieldWeaponInput noisy{};
        noisy.aimHeld = true;
        noisy.zoomDelta = qnan;

        const auto rSan = pp::stepFieldWeaponState(dirty, validCfg, noisy, -2.0f);
        FW_REQUIRE(dirty.ammoInMagazine == validCfg.magazineCapacity);
        FW_REQUIRE(std::isfinite(dirty.cooldownRemainingSeconds) && dirty.cooldownRemainingSeconds == 0.0f);
        FW_REQUIRE(std::isfinite(dirty.reloadRemainingSeconds) && dirty.reloadRemainingSeconds == 0.0f);
        FW_REQUIRE(std::isfinite(dirty.aimBlend) && dirty.aimBlend >= 0.0f && dirty.aimBlend <= 1.0f);
        FW_REQUIRE(std::isfinite(dirty.aimZoomTarget) && dirty.aimZoomTarget >= 1.0f);
        FW_REQUIRE(std::isfinite(rSan.effectiveZoom) && rSan.effectiveZoom >= 1.0f);

        (void)pp::stepFieldWeaponState(dirty, validCfg, noisy, qnan);
        FW_REQUIRE(std::isfinite(dirty.aimBlend) && std::isfinite(dirty.effectiveZoom));
    }
}

void testProjectileSpecBinding() {
    constexpr const char* kSss = R"sss(
object Projectile
{
    set SpreadAngle 0.0
    set SpreadShots 1
    set Velocity 1000
    set Deceleration 1000
    set Drift 0.05
    set DropAcceleration 20
    set DmgNonKZMin 0.05
    set DmgNonKZMax 0.50
    set DmgKZMin 0.50
    set DmgKZMax 300.00
    set DmgHeadMin 1.50
    set DmgHeadMax 2.00
    set DmgType 1
    set LifeSpan 15.0
    set EnergyOfVelocity 0.5
    set ActorSpan 0.0001
}
object TrankProj:Projectile
{
    set Velocity 250
    set Deceleration 5
    set DropAcceleration 40
    set DmgHeadMin 175
    set DmgHeadMax 275
    set DmgType 2
    set ActorSpan 600
}
object TrankRifleProj:Projectile
{
    set Velocity 900
    set Deceleration 5
    set DropAcceleration 40
    set DmgHeadMin 250
    set DmgHeadMax 350
    set DmgType 2
    set ActorSpan 600
}
object RifleProj:Projectile
{
    set Velocity 900
    set Deceleration 5
    set DropAcceleration 40
    set DmgHeadMin 400
    set DmgHeadMax 500
    set DmgType 1
}
object RailProj:Projectile
{
    set IsRailgun 1
    set Velocity 2000
    set Deceleration 5
    set EnergyOfVelocity 2
    set DropAcceleration 40
    set DmgHeadMin 1000
    set DmgHeadMax 2000
    set DmgType 1
}
object ShotgunProj:Projectile
{
    set Velocity 1500
    set Deceleration 5
    set Drift 0.1
    set DropAcceleration 40
    set SpreadAngle 3.0
    set SpreadShots 5
    set DmgHeadMin 60
    set DmgHeadMax 80
    set DmgType 1
}
object FoamProj:Projectile
{
    set DmgHeadMin 2
    set DmgHeadMax 3
    set DmgType 4
}
object StasisProj:Projectile
{
    set DmgHeadMin 2
    set DmgHeadMax 3
    set DmgType 3
}
object ShrinkProj:Projectile
{
    set DmgHeadMin 5
    set DmgHeadMax 15
    set DmgType 5
}
object ElectroProj:Projectile
{
    set Velocity 500
    set Deceleration 5
    set EnergyOfVelocity 2
    set Drift 0.1
    set DropAcceleration 40
    set DmgHeadMin 100
    set DmgHeadMax 200
    set DmgType 2
}
object SonicProj:Projectile
{
    set Velocity 50
    set Deceleration 0
    set EnergyOfVelocity 2
    set Drift 0.0
    set DropAcceleration 0
    set LifeSpan 1.0
    set Floating 1
    set SpreadAngle 2.0
    set SpreadShots 5
    set CanCollide 1
    set DmgHeadMin 50
    set DmgHeadMax 70
    set DmgType 2
}
object SonicVisible:Projectile
{
    set IsSonic 1
    set Velocity 50
    set Deceleration 0
    set EnergyOfVelocity 2
    set Drift 0.0
    set DropAcceleration 0
    set LifeSpan 1.0
    set Floating 1
    set CanCollide 0
    set DmgHeadMin 250
    set DmgHeadMax 350
    set DmgType 2
}
)sss";

    const pp::ProjectileScript script = pp::parseProjectileScript(kSss);
    const auto* trank = script.findById("TrankProj");
    const auto* trankRifle = script.findById("TrankRifleProj");
    const auto* rifle = script.findById("RifleProj");
    const auto* rail = script.findById("RailProj");
    const auto* shotgun = script.findById("ShotgunProj");
    const auto* foam = script.findById("FoamProj");
    const auto* stasis = script.findById("StasisProj");
    const auto* shrink = script.findById("ShrinkProj");
    const auto* electro = script.findById("ElectroProj");
    const auto* sonic = script.findById("SonicProj");
    const auto* sonicVis = script.findById("SonicVisible");
    FW_REQUIRE(trank && trankRifle && rifle && rail && shotgun && foam && stasis && shrink &&
               electro && sonic && sonicVis);

    // 1. TrankProj midpoint + bounds + maxRange preserved (ActorSpan 600 must NOT overwrite maxRange).
    {
        pp::FieldWeaponConfig cfg{};
        const float origMaxRange = cfg.maxRange;
        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *trank, 0.5f));
        FW_REQUIRE(pp::isValidFieldWeaponConfig(cfg));
        FW_REQUIRE(cfg.payload.mode == pp::ShotEffectMode::Sleep);
        FW_REQUIRE_NEAR(cfg.payload.sleepDose, 225.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.payload.healthDamage, 0.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileVelocity, 250.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileDeceleration, 5.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileDropAcceleration, 40.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.maxRange, origMaxRange, 1e-6);
        FW_REQUIRE(cfg.spreadShots == 1u);
    }

    // 2. TrankRifleProj roll clamping (min / max / out-of-range).
    {
        pp::FieldWeaponConfig cfg{};
        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *trankRifle, -5.0f));
        FW_REQUIRE(cfg.payload.mode == pp::ShotEffectMode::Sleep);
        FW_REQUIRE_NEAR(cfg.payload.sleepDose, 250.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileVelocity, 900.0, 1e-6);

        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *trankRifle, 9.0f));
        FW_REQUIRE_NEAR(cfg.payload.sleepDose, 350.0, 1e-6);
    }

    // 3. RifleProj and RailProj Wound payloads.
    {
        pp::FieldWeaponConfig cfg{};
        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *rifle, 0.5f));
        FW_REQUIRE(cfg.payload.mode == pp::ShotEffectMode::Damage);
        FW_REQUIRE_NEAR(cfg.payload.healthDamage, 450.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileVelocity, 900.0, 1e-6);

        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *rail, 1.0f));
        FW_REQUIRE(cfg.payload.mode == pp::ShotEffectMode::Damage);
        FW_REQUIRE_NEAR(cfg.payload.healthDamage, 2000.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileVelocity, 2000.0, 1e-6);
        FW_REQUIRE(cfg.projectileIsRailgun);
        FW_REQUIRE(!cfg.projectileIsSonic);
        FW_REQUIRE(!cfg.projectileFloating);
        FW_REQUIRE(cfg.projectileCanCollide);
        FW_REQUIRE_NEAR(cfg.projectileLifeSpan, 15.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileEnergyOfVelocity, 2.0, 1e-6);
    }

    // 3b. ElectroProj, SonicProj, and SonicVisible gunKind + simulation flags.
    {
        pp::FieldWeaponConfig cfg{};
        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *electro, 0.5f));
        FW_REQUIRE(pp::isValidFieldWeaponConfig(cfg));
        FW_REQUIRE(cfg.gunKind == 5u); // WildlifeGunKind::ElectronRod
        FW_REQUIRE(cfg.payload.mode == pp::ShotEffectMode::Sleep);
        FW_REQUIRE_NEAR(cfg.payload.sleepDose, 150.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileVelocity, 500.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileEnergyOfVelocity, 2.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileLifeSpan, 15.0, 1e-6);

        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *sonic, 0.5f));
        FW_REQUIRE(pp::isValidFieldWeaponConfig(cfg));
        FW_REQUIRE(cfg.gunKind == 4u); // WildlifeGunKind::SonicGun
        FW_REQUIRE_NEAR(cfg.projectileLifeSpan, 1.0, 1e-6);
        FW_REQUIRE(cfg.projectileFloating);
        FW_REQUIRE(cfg.projectileCanCollide);
        FW_REQUIRE(!cfg.projectileIsSonic);
        FW_REQUIRE(cfg.spreadShots == 5u);
        FW_REQUIRE_NEAR(cfg.spreadAngleDeg, 2.0, 1e-6);

        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *sonicVis, 0.5f));
        FW_REQUIRE(pp::isValidFieldWeaponConfig(cfg));
        FW_REQUIRE(cfg.gunKind == 4u); // WildlifeGunKind::SonicGun
        FW_REQUIRE(cfg.projectileIsSonic);
        FW_REQUIRE(cfg.projectileFloating);
        FW_REQUIRE(!cfg.projectileCanCollide);
        FW_REQUIRE_NEAR(cfg.projectileLifeSpan, 1.0, 1e-6);

        // Negative projectileLifeSpan or energyOfVelocity fails validation.
        cfg.projectileLifeSpan = -1.0f;
        FW_REQUIRE(!pp::isValidFieldWeaponConfig(cfg));
        cfg.projectileLifeSpan = 1.0f;
        cfg.projectileEnergyOfVelocity = -0.5f;
        FW_REQUIRE(!pp::isValidFieldWeaponConfig(cfg));
    }

    // 4. ShotgunProj spread metadata preserved.
    {
        pp::FieldWeaponConfig cfg{};
        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *shotgun, 0.0f));
        FW_REQUIRE(pp::isValidFieldWeaponConfig(cfg));
        FW_REQUIRE(cfg.payload.mode == pp::ShotEffectMode::Damage);
        FW_REQUIRE_NEAR(cfg.payload.healthDamage, 60.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.spreadAngleDeg, 3.0, 1e-6);
        FW_REQUIRE(cfg.spreadShots == 5u);
        FW_REQUIRE_NEAR(cfg.projectileVelocity, 1500.0, 1e-6);
        FW_REQUIRE_NEAR(cfg.projectileDrift, 0.1, 1e-6);
    }

    // 5. Status DmgTypes (Foam, Stasis, Shrink) bind to dedicated ShotEffectModes and doses.
    {
        pp::FieldWeaponConfig cfg{};
        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *foam, 0.5f));
        FW_REQUIRE(pp::isValidFieldWeaponConfig(cfg));
        FW_REQUIRE(cfg.payload.mode == pp::ShotEffectMode::Foam);
        FW_REQUIRE_NEAR(cfg.payload.foamDose, 2.5, 1e-6);

        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *stasis, 0.5f));
        FW_REQUIRE(pp::isValidFieldWeaponConfig(cfg));
        FW_REQUIRE(cfg.payload.mode == pp::ShotEffectMode::Stun);
        FW_REQUIRE_NEAR(cfg.payload.stunDose, 2.5, 1e-6);

        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *shrink, 0.5f));
        FW_REQUIRE(pp::isValidFieldWeaponConfig(cfg));
        FW_REQUIRE(cfg.payload.mode == pp::ShotEffectMode::Shrink);
        FW_REQUIRE_NEAR(cfg.payload.shrinkDose, 10.0, 1e-6);

        // Stun, Foam (against FoamPoints), and Shrink vital state transitions.
        pp::ActorVitalState defaultVs{};
        FW_REQUIRE_NEAR(defaultVs.stunDurationSeconds, 1.0, 1e-6); // 0x00448CEA default StunDelayTime = 1000ms

        pp::ActorVitalState vs{};
        vs.maxHealth = 1000.0f;
        vs.health = 1000.0f;
        vs.foamThreshold = 5.0f;   // Dinosaurs.sss base FoamPoints min
        vs.shrinkPct = 50.0f;      // Dinosaurs.sss Styracosaurus/Iguanodon/Utahraptor ShrinkPct min
        vs.stunDurationSeconds = 4.0f;

        const auto rStun = pp::applyShotPayload(vs, pp::makeStunShotPayload(2.5f));
        FW_REQUIRE(rStun.affected && rStun.transitionedToStunned && pp::isActorImmobilized(vs));
        FW_REQUIRE_NEAR(vs.stunRemainingSeconds, 4.0, 1e-6);
        // 0x0044BDA7..0x0044BDE0: while stun timer is active, a second Stasis hit does not re-arm/extend it.
        pp::stepActorVitalState(vs, 1.5f);
        FW_REQUIRE_NEAR(vs.stunRemainingSeconds, 2.5, 1e-6);
        const auto rStun2 = pp::applyShotPayload(vs, pp::makeStunShotPayload(2.5f));
        FW_REQUIRE(rStun2.affected && !rStun2.transitionedToStunned);
        FW_REQUIRE_NEAR(vs.stunRemainingSeconds, 2.5, 1e-6);
        pp::stepActorVitalState(vs, 2.5f);
        FW_REQUIRE_NEAR(vs.stunRemainingSeconds, 0.0, 1e-6);
        FW_REQUIRE(!pp::isActorImmobilized(vs));

        const auto rFoam1 = pp::applyShotPayload(vs, pp::makeFoamShotPayload(2.5f));
        FW_REQUIRE(rFoam1.affected && !rFoam1.transitionedToFoamed && !vs.foamed);
        const auto rFoam2 = pp::applyShotPayload(vs, pp::makeFoamShotPayload(2.5f));
        FW_REQUIRE(rFoam2.affected && rFoam2.transitionedToFoamed && vs.foamed && pp::isActorImmobilized(vs));

        const auto rShrink = pp::applyShotPayload(vs, pp::makeShrinkShotPayload(10.0f));
        FW_REQUIRE(rShrink.affected);
        FW_REQUIRE_NEAR(rShrink.shrinkApplied, 0.05, 1e-5); // (10 * 50) / 10000 (0x0044BF6A..0x0044BFDC)
        FW_REQUIRE_NEAR(vs.shrinkScale, 0.95, 1e-5);
        FW_REQUIRE(vs.shrinkScale < 1.0f && vs.shrinkScale >= pp::kDinosaurShrinkMinScale);
    }

    // 6. Firing a TrankProj-configured weapon sedates an actor using real TranqPoints threshold.
    {
        pp::FieldWeaponConfig cfg{};
        FW_REQUIRE(pp::applyProjectileSpecToWeaponConfig(cfg, *trank, 0.5f)); // 225 sleep dose
        pp::FieldWeaponState st = pp::makeFieldWeaponState(cfg);
        std::vector<pp::ShotActorTarget> targets{makeBoxTarget(10u, {0.0f, 1.0f, 10.0f}, {1.0f, 1.0f, 1.0f})};
        std::vector<pp::ActorVitalState> vitals(1u);
        vitals[0].maxHealth = 1000.0f;
        vitals[0].health = 1000.0f;
        vitals[0].sleepThreshold = 300.0f; // Utahraptor-like TranqPoints midpoint

        pp::FieldWeaponRay ray{};
        ray.origin = {0.0f, 1.0f, 0.0f};
        ray.direction = {0.0f, 0.0f, 1.0f};
        pp::FieldWeaponInput fire{};
        fire.fireHeld = true;

        const auto r1 = pp::stepFieldWeapon(st, cfg, fire, 0.0f, ray, targets, vitals);
        FW_REQUIRE(r1.fired && r1.shot.impact.affected);
        FW_REQUIRE(vitals[0].status == pp::ActorVitalStatus::Awake);
        FW_REQUIRE_NEAR(vitals[0].sleepMeter, 225.0, 1e-6);

        fire.fireHeld = false;
        (void)pp::stepFieldWeapon(st, cfg, fire, 0.6f, ray, targets, vitals);
        fire.fireHeld = true;
        const auto r2 = pp::stepFieldWeapon(st, cfg, fire, 0.0f, ray, targets, vitals);
        FW_REQUIRE(r2.fired && r2.shot.impact.transitionedToAsleep);
        FW_REQUIRE(vitals[0].status == pp::ActorVitalStatus::Asleep);
    }

    // 7. Invalid negative ballistics fail isValidFieldWeaponConfig.
    {
        pp::FieldWeaponConfig bad{};
        bad.spreadShots = 0u;
        FW_REQUIRE(!pp::isValidFieldWeaponConfig(bad));
        bad = pp::FieldWeaponConfig{};
        bad.projectileVelocity = -1.0f;
        FW_REQUIRE(!pp::isValidFieldWeaponConfig(bad));
    }
}

void testSpreadAndBallistics() {
    constexpr double kPi = 3.14159265358979323846;

    // 1. Spread direction generation: 1 ray, 5 rays ShotgunProj (3 deg), 5 rays SonicProj (2 deg).
    {
        const auto single = pp::buildFieldWeaponSpreadDirections({0.0f, 0.0f, 1.0f}, 3.0f, 1u);
        FW_REQUIRE(single.size() == 1u);
        FW_REQUIRE_NEAR(single[0].z, 1.0, 1e-6);

        const auto shotgun = pp::buildFieldWeaponSpreadDirections({0.0f, 0.0f, 1.0f}, 3.0f, 5u);
        FW_REQUIRE(shotgun.size() == 5u);
        FW_REQUIRE_NEAR(shotgun[0].x, 0.0, 1e-6);
        FW_REQUIRE_NEAR(shotgun[0].y, 0.0, 1e-6);
        FW_REQUIRE_NEAR(shotgun[0].z, 1.0, 1e-6);
        const double expectedCosHalf = std::cos((3.0 * 0.5) * (kPi / 180.0));
        for (std::size_t i = 1u; i < shotgun.size(); ++i) {
            const double len = std::sqrt(
                static_cast<double>(shotgun[i].x) * shotgun[i].x +
                static_cast<double>(shotgun[i].y) * shotgun[i].y +
                static_cast<double>(shotgun[i].z) * shotgun[i].z);
            FW_REQUIRE_NEAR(len, 1.0, 1e-5);
            FW_REQUIRE_NEAR(shotgun[i].z, expectedCosHalf, 1e-5);
        }

        const auto invalid = pp::buildFieldWeaponSpreadDirections({0.0f, 0.0f, 0.0f}, 3.0f, 5u);
        FW_REQUIRE(invalid.empty());
    }

    // 2. Multi-pellet ShotgunProj pull hits 2 side-by-side targets & consumes 1 ammo.
    {
        pp::FieldWeaponConfig cfg{};
        cfg.spreadAngleDeg = 10.0f; // Wide enough for clear geometric separation at z=20m
        cfg.spreadShots = 5u;
        cfg.payload = pp::makeDamageShotPayload(60.0f, false);
        pp::FieldWeaponState st = pp::makeFieldWeaponState(cfg);

        // Half-angle = 5 deg -> at z=20m, ring offset = 20 * tan(5 deg) ~= 1.75m
        std::vector<pp::ShotActorTarget> targets{
            makeBoxTarget(1u, { 1.75f, 1.0f, 20.0f}, {0.4f, 0.4f, 0.4f}),
            makeBoxTarget(2u, {-1.75f, 1.0f, 20.0f}, {0.4f, 0.4f, 0.4f}),
        };
        std::vector<pp::ActorVitalState> vitals(2u);
        vitals[0].maxHealth = vitals[0].health = 200.0f;
        vitals[1].maxHealth = vitals[1].health = 200.0f;

        pp::FieldWeaponRay ray{};
        ray.origin = {0.0f, 1.0f, 0.0f};
        ray.direction = {0.0f, 0.0f, 1.0f};
        pp::FieldWeaponInput fire{};
        fire.fireHeld = true;

        const auto r = pp::stepFieldWeapon(st, cfg, fire, 0.0f, ray, targets, vitals);
        FW_REQUIRE(r.fired && r.shotResolved);
        FW_REQUIRE(st.ammoInMagazine == cfg.magazineCapacity - 1u);
        FW_REQUIRE(r.pelletShots.size() == 5u);
        FW_REQUIRE_NEAR(vitals[0].health, 140.0, 1e-5);
        FW_REQUIRE_NEAR(vitals[1].health, 140.0, 1e-5);
        FW_REQUIRE(r.shot.trace.hitKind == pp::ShotHitKind::Actor);
    }

    // 3. Ballistic drop & deceleration: TrankProj (v=250, decel=5, drop=40) drops ~3.2m at 100m.
    {
        pp::BallisticParams b{};
        b.velocity = 250.0f;
        b.deceleration = 5.0f;
        b.dropAcceleration = 40.0f;
        FW_REQUIRE(pp::isActiveBallistic(b));

        const double t100 = pp::ballisticFlightTimeForDistance(b, 100.0);
        FW_REQUIRE(t100 > 0.40 && t100 < 0.41); // Slightly slower than 0.40s due to decel=5
        const pp::Point p100 = pp::sampleBallisticPosition(
            {0.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, b, static_cast<float>(t100));
        FW_REQUIRE_NEAR(p100.z, 100.0, 1e-3);
        FW_REQUIRE(p100.y < 1.8f && p100.y > 1.6f); // 5.0 - 0.5*40*t^2 ~= 1.74m

        // Target sits directly at drop position (y=1.74m); straight ray at y=5.0m would miss.
        std::vector<pp::ShotActorTarget> targets{
            makeBoxTarget(77u, {0.0f, 1.75f, 100.0f}, {0.6f, 0.6f, 0.6f}),
        };
        const pp::ShotQuery q = pp::makeShotQueryFromRay({0.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 120.0f);
        const auto noWorld = [](pp::Point, pp::Point, float) noexcept { return pp::WorldOcclusionHit{}; };
        const pp::ShotTraceResult hit = pp::traceBallisticShotWithWorld(q, b, targets.data(), targets.size(), noWorld);
        FW_REQUIRE(hit.status == pp::ShotTraceStatus::Ok);
        FW_REQUIRE(hit.hitKind == pp::ShotHitKind::Actor);
        FW_REQUIRE(hit.hitActorId == 77u);
        FW_REQUIRE(hit.hitTimeSeconds > 0.39f && hit.hitTimeSeconds < 0.42f);

        // Straight-line hitscan (inactive ballistic) misses the dropped target.
        const pp::BallisticParams inactive{};
        FW_REQUIRE(!pp::isActiveBallistic(inactive));
        const pp::ShotTraceResult miss = pp::traceBallisticShotWithWorld(q, inactive, targets.data(), targets.size(), noWorld);
        FW_REQUIRE(miss.hitKind == pp::ShotHitKind::None);
    }

    // 4. Deceleration clamps reach (v=100, decel=10 -> max reach = 500m, stops at t=10s).
    {
        pp::BallisticParams stop{};
        stop.velocity = 100.0f;
        stop.deceleration = 10.0f;
        const double tStop = pp::ballisticFlightTimeForDistance(stop, 1000.0);
        FW_REQUIRE_NEAR(tStop, 10.0, 1e-6);
        const pp::Point pFar = pp::sampleBallisticPosition({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, stop, 20.0f);
        FW_REQUIRE_NEAR(pFar.z, 500.0, 1e-3);
    }
}

} // namespace

int main() {
    try {
        testAimZoomAndFov();
        testFireEdgesAndCooldown();
        testAmmoAndReload();
        testMovingTargetsWorldOcclusionAndPayloads();
        testValidationAndFailClosed();
        testProjectileSpecBinding();
        testSpreadAndBallistics();
        std::cout << "field_weapon_tests: all synthetic checks passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "field_weapon_tests failed: " << ex.what() << "\n";
        return 1;
    }
}
