#include "core/wildlife.hpp"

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

static_assert(std::is_aggregate_v<pp::WildlifeSpeciesTuning>, "WildlifeSpeciesTuning must be aggregate");
static_assert(std::is_aggregate_v<pp::WildlifeMissionTuning>, "WildlifeMissionTuning must be aggregate");
static_assert(std::is_aggregate_v<pp::WildlifePlayerStimulus>, "WildlifePlayerStimulus must be aggregate");
static_assert(std::is_aggregate_v<pp::WildlifeAgent>, "WildlifeAgent must be aggregate");
static_assert(std::is_aggregate_v<pp::WildlifeStepResult>, "WildlifeStepResult must be aggregate");
static_assert(std::is_aggregate_v<pp::WildlifeShotImpact>, "WildlifeShotImpact must be aggregate");
static_assert(std::is_aggregate_v<pp::WildlifeShotResolution>, "WildlifeShotResolution must be aggregate");

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void requireCheck(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("wildlife test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("wildlife near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tol));
    }
}

#define WL_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define WL_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)

pp::GroundSample flatGround(float y = 0.0f) noexcept {
    pp::GroundSample s{};
    s.valid = true;
    s.groundY = y;
    s.hasNormal = true;
    s.normal = pp::Point{0.0f, 1.0f, 0.0f};
    return s;
}

double horizDist(pp::Point a, pp::Point b) noexcept {
    return std::hypot(static_cast<double>(b.x) - static_cast<double>(a.x),
                      static_cast<double>(b.z) - static_cast<double>(a.z));
}

void testDeterministicIdleAndWanderCycle() {
    WL_REQUIRE(std::string(pp::wildlifeBehaviorStateName(pp::WildlifeBehaviorState::Idle)) == "Idle");
    WL_REQUIRE(std::string(pp::wildlifeBehaviorStateName(pp::WildlifeBehaviorState::Wander)) == "Wander");
    WL_REQUIRE(std::string(pp::wildlifeBehaviorStateName(pp::WildlifeBehaviorState::Alert)) == "Alert");
    WL_REQUIRE(std::string(pp::wildlifeBehaviorStateName(pp::WildlifeBehaviorState::Flee)) == "Flee");
    WL_REQUIRE(std::string(pp::wildlifeBehaviorStateName(pp::WildlifeBehaviorState::Charge)) == "Charge");
    WL_REQUIRE(std::string(pp::wildlifeBehaviorStateName(pp::WildlifeBehaviorState::Asleep)) == "Asleep");
    WL_REQUIRE(std::string(pp::wildlifeBehaviorStateName(pp::WildlifeBehaviorState::Defeated)) == "Defeated");

    auto sampler = [](float, float) { return flatGround(2.5f); };

    pp::WildlifeSpeciesTuning species{};
    species.speciesId = 1u;
    species.idleMinSeconds = 0.5f;
    species.idleMaxSeconds = 1.0f;
    species.wanderMinSeconds = 1.5f;
    species.wanderMaxSeconds = 3.0f;
    species.wanderSpeed = 3.0f;
    species.wanderRadius = 10.0f;
    species.waypointArrivalRadius = 0.5f;

    const pp::WildlifeMissionTuning mission{};
    const pp::WildlifePlayerStimulus noPlayer{};

    auto runTrace = [&](std::uint64_t seed) {
        pp::WildlifeAgent a = pp::makeWildlifeAgent(7u, {4.0f, 0.0f, -3.0f}, 0.0f, seed, species, mission);
        WL_REQUIRE(pp::placeWildlifeAgent(a, species, mission, sampler) == pp::GroundRejectReason::None);
        WL_REQUIRE(a.grounded);
        WL_REQUIRE_NEAR(a.position.y, 2.5, 1e-6);
        WL_REQUIRE(a.behavior == pp::WildlifeBehaviorState::Idle);

        bool sawWander = false;
        bool returnedToIdle = false;
        bool sawNonZeroVel = false;

        for (int step = 0; step < 120; ++step) {
            const pp::WildlifeStepResult r =
                pp::stepWildlifeAgent(a, noPlayer, 0.1f, species, mission, sampler);
            WL_REQUIRE_NEAR(a.position.y, 2.5, 1e-6);
            WL_REQUIRE(horizDist(a.waypoint, a.homePosition) <= species.wanderRadius + 1e-4);
            WL_REQUIRE(horizDist(a.position, a.homePosition) <= species.wanderRadius + 0.5);
            if (a.behavior == pp::WildlifeBehaviorState::Wander) {
                sawWander = true;
                if (r.moved) {
                    const double speed = std::hypot(a.velocity.x, a.velocity.z);
                    WL_REQUIRE(speed > 0.0 && speed <= species.wanderSpeed + 1e-3);
                    sawNonZeroVel = true;
                }
            }
            if (sawWander && r.stateChanged && a.behavior == pp::WildlifeBehaviorState::Idle) {
                returnedToIdle = true;
            }
        }
        WL_REQUIRE(sawWander);
        WL_REQUIRE(returnedToIdle);
        WL_REQUIRE(sawNonZeroVel);
        return a;
    };

    const pp::WildlifeAgent runA = runTrace(0x123456789ABCDEF0ull);
    const pp::WildlifeAgent runB = runTrace(0x123456789ABCDEF0ull);
    const pp::WildlifeAgent runOther = runTrace(0xCAFEBABE00000001ull);

    // Exact bit-for-bit determinism across repeated runs with identical seed.
    WL_REQUIRE(runA.position.x == runB.position.x);
    WL_REQUIRE(runA.position.y == runB.position.y);
    WL_REQUIRE(runA.position.z == runB.position.z);
    WL_REQUIRE(runA.velocity.x == runB.velocity.x);
    WL_REQUIRE(runA.velocity.z == runB.velocity.z);
    WL_REQUIRE(runA.yaw == runB.yaw);
    WL_REQUIRE(runA.behavior == runB.behavior);
    WL_REQUIRE(runA.rngState == runB.rngState);

    // Distinct seeds yield distinct deterministic wander paths.
    WL_REQUIRE(runA.position.x != runOther.position.x || runA.position.z != runOther.position.z);
}

void testPerceptionVisibilityNoiseAndAlertCalm() {
    auto sampler = [](float, float) { return flatGround(0.0f); };

    pp::WildlifeSpeciesTuning species{};
    species.speciesId = 2u;
    species.eyeHeight = 1.5f;
    species.idleMinSeconds = 20.0f;
    species.idleMaxSeconds = 20.0f;
    species.sightRange = 20.0f;
    species.sightFovRadians = 2.0943951f; // 120 deg
    species.hearingRange = 15.0f;
    species.sightAwarenessRate = 1.0f;
    species.hearingAwarenessRate = 1.0f;
    species.impulseAwarenessGain = 1.0f;
    species.awarenessDecayPerSecond = 0.5f;
    species.calmThreshold = 0.15f;
    species.alertThreshold = 0.35f;
    species.threatThreshold = 0.95f;
    species.alertMinDurationSeconds = 1.0f;

    const pp::WildlifeMissionTuning mission{};

    // 1. FOV, visibility scaling, and LOS occlusion checks.
    {
        pp::WildlifeAgent a = pp::makeWildlifeAgent(1u, {0.0f, 0.0f, 0.0f}, 0.0f, 42u, species, mission);
        WL_REQUIRE(pp::placeWildlifeAgent(a, species, mission, sampler) == pp::GroundRejectReason::None);

        // Silent player directly behind (-Z) is outside 120-deg FOV.
        pp::WildlifePlayerStimulus behind{};
        behind.present = true;
        behind.position = {0.0f, 1.5f, -5.0f};
        behind.visibility = 1.0f;
        behind.noiseLevel = 0.0f;
        const pp::WildlifeStepResult rBehind =
            pp::stepWildlifeAgent(a, behind, 0.1f, species, mission, sampler);
        WL_REQUIRE(!rBehind.sawPlayer && !rBehind.heardPlayer);
        WL_REQUIRE_NEAR(a.awareness, 0.0, 1e-6);

        // Low-visibility crouched player directly ahead at z=10 (effRange = 20 * 0.4 = 8 < 10) is unseen.
        pp::WildlifePlayerStimulus crouched{};
        crouched.present = true;
        crouched.position = {0.0f, 1.5f, 10.0f};
        crouched.visibility = 0.4f;
        crouched.noiseLevel = 0.0f;
        const pp::WildlifeStepResult rCrouch =
            pp::stepWildlifeAgent(a, crouched, 0.1f, species, mission, sampler);
        WL_REQUIRE(!rCrouch.sawPlayer);
        WL_REQUIRE_NEAR(a.awareness, 0.0, 1e-6);

        // Standing player at z=10 with global LOS blocked is unseen.
        pp::WildlifePlayerStimulus standing = crouched;
        standing.visibility = 1.0f;
        standing.lineOfSightBlocked = true;
        const pp::WildlifeStepResult rBlockedFlag =
            pp::stepWildlifeAgent(a, standing, 0.1f, species, mission, sampler);
        WL_REQUIRE(!rBlockedFlag.sawPlayer);

        // Custom SightChecker callback returning false also blocks vision.
        standing.lineOfSightBlocked = false;
        int sightCalls = 0;
        auto blockedSight = [&](pp::Point eye, pp::Point target) {
            ++sightCalls;
            WL_REQUIRE_NEAR(eye.y, 1.5, 1e-5);
            WL_REQUIRE_NEAR(target.z, 10.0, 1e-5);
            return false;
        };
        const pp::WildlifeStepResult rBlockedCb =
            pp::stepWildlifeAgent(a, standing, 0.1f, species, mission, sampler, blockedSight);
        WL_REQUIRE(sightCalls == 1);
        WL_REQUIRE(!rBlockedCb.sawPlayer);

        // Clear LOS standing player at z=10 -> sightSignal = 0.5, builds awareness into Alert.
        for (int i = 0; i < 8; ++i) {
            const pp::WildlifeStepResult r =
                pp::stepWildlifeAgent(a, standing, 0.1f, species, mission, sampler);
            WL_REQUIRE(r.sawPlayer);
            WL_REQUIRE_NEAR(r.sightSignal, 0.5, 1e-5);
        }
        WL_REQUIRE_NEAR(a.awareness, 0.40, 1e-4);
        WL_REQUIRE(a.behavior == pp::WildlifeBehaviorState::Alert);

        // Remove player -> awareness decays below calmThreshold and after alertMinDurationSeconds returns to Idle.
        const pp::WildlifePlayerStimulus gone{};
        for (int i = 0; i < 12; ++i) {
            pp::stepWildlifeAgent(a, gone, 0.1f, species, mission, sampler);
        }
        WL_REQUIRE(a.awareness < species.calmThreshold);
        WL_REQUIRE(a.behavior == pp::WildlifeBehaviorState::Idle);
    }

    // 2. Continuous player noise behind animal (out of FOV) alerts and turns animal toward sound.
    {
        pp::WildlifeAgent a = pp::makeWildlifeAgent(2u, {0.0f, 0.0f, 0.0f}, 0.0f, 99u, species, mission);
        WL_REQUIRE(pp::placeWildlifeAgent(a, species, mission, sampler) == pp::GroundRejectReason::None);

        pp::WildlifePlayerStimulus noisyBehind{};
        noisyBehind.present = true;
        noisyBehind.position = {5.0f, 1.5f, -5.0f}; // behind-right, dist = sqrt(50) ~ 7.07 < 15
        noisyBehind.visibility = 1.0f;
        noisyBehind.noiseLevel = 1.0f;

        for (int i = 0; i < 10; ++i) {
            const pp::WildlifeStepResult r =
                pp::stepWildlifeAgent(a, noisyBehind, 0.1f, species, mission, sampler);
            WL_REQUIRE(r.heardPlayer);
        }
        WL_REQUIRE(a.behavior == pp::WildlifeBehaviorState::Alert);
        WL_REQUIRE(a.yaw > 1.0f); // turned right/back toward (+5, -5)
    }

    // 3. Transient loud impulse (e.g., gunshot) snaps Idle agent into Alert in a single step.
    {
        pp::WildlifeAgent a = pp::makeWildlifeAgent(3u, {0.0f, 0.0f, 0.0f}, 0.0f, 77u, species, mission);
        WL_REQUIRE(pp::placeWildlifeAgent(a, species, mission, sampler) == pp::GroundRejectReason::None);

        pp::WildlifePlayerStimulus gunshot{};
        gunshot.emittedLoudImpulse = true;
        gunshot.impulsePosition = {0.0f, 1.5f, 12.0f};
        gunshot.impulseNoise = 2.0f; // effRange = 30 -> signal = 0.6 -> awareness = 0.6 >= 0.35

        const pp::WildlifeStepResult r =
            pp::stepWildlifeAgent(a, gunshot, 0.05f, species, mission, sampler);
        WL_REQUIRE(r.heardImpulse);
        WL_REQUIRE_NEAR(r.noiseSignal, 0.6, 1e-5);
        WL_REQUIRE(r.stateChanged);
        WL_REQUIRE(a.behavior == pp::WildlifeBehaviorState::Alert);
        WL_REQUIRE_NEAR(a.awareness, 0.6, 1e-5);
    }
}

void testFleeAndCooldownBehavior() {
    auto sampler = [](float, float) { return flatGround(0.0f); };

    pp::WildlifeSpeciesTuning prey{};
    prey.speciesId = 10u;
    prey.canFlee = true;
    prey.canCharge = false;
    prey.fleeSpeed = 10.0f;
    prey.fleeTurnRate = 20.0f;
    prey.fleeSafeDistance = 20.0f;
    prey.fleeMinDurationSeconds = 1.0f;
    prey.fleeMaxDurationSeconds = 5.0f;
    prey.fleeCooldownSeconds = 2.0f;
    prey.hearingRange = 20.0f;
    prey.impulseAwarenessGain = 1.2f;
    prey.alertThreshold = 0.3f;
    prey.threatThreshold = 0.8f;

    const pp::WildlifeMissionTuning mission{};
    pp::WildlifeAgent a = pp::makeWildlifeAgent(10u, {0.0f, 0.0f, 5.0f}, 0.0f, 123u, prey, mission);
    WL_REQUIRE(pp::placeWildlifeAgent(a, prey, mission, sampler) == pp::GroundRejectReason::None);

    // Gunshot right behind prey at (0, 1.5, 0) spikes awareness to 1.0 -> immediate Flee away along +Z.
    pp::WildlifePlayerStimulus bang{};
    bang.present = true;
    bang.position = {0.0f, 1.5f, 0.0f};
    bang.noiseLevel = 0.0f;
    bang.visibility = 0.0f;
    bang.emittedLoudImpulse = true;
    bang.impulsePosition = {0.0f, 1.5f, 0.0f};
    bang.impulseNoise = 2.0f;

    const pp::WildlifeStepResult r0 = pp::stepWildlifeAgent(a, bang, 0.1f, prey, mission, sampler);
    WL_REQUIRE(r0.newBehavior == pp::WildlifeBehaviorState::Flee);

    // Run until safe distance (>= 20 from origin) and fleeMinDurationSeconds (>= 1.0s) are met.
    pp::WildlifePlayerStimulus quietPlayer{};
    quietPlayer.present = true;
    quietPlayer.position = {0.0f, 1.5f, 0.0f};
    quietPlayer.visibility = 0.0f;
    quietPlayer.noiseLevel = 0.0f;

    bool exitedFlee = false;
    for (int i = 0; i < 30; ++i) {
        const pp::WildlifeStepResult r =
            pp::stepWildlifeAgent(a, quietPlayer, 0.1f, prey, mission, sampler);
        if (r.previousBehavior == pp::WildlifeBehaviorState::Flee &&
            r.newBehavior != pp::WildlifeBehaviorState::Flee) {
            exitedFlee = true;
            break;
        }
    }
    WL_REQUIRE(exitedFlee);
    WL_REQUIRE(a.position.z >= 20.0f - 1e-3f);
    WL_REQUIRE_NEAR(a.fleeCooldownSeconds, prey.fleeCooldownSeconds, 1e-4);

    // During flee cooldown, high awareness holds in Alert rather than thrashing straight back into Flee.
    pp::WildlifePlayerStimulus closePlayer{};
    closePlayer.present = true;
    closePlayer.position = {0.0f, 1.5f, a.position.z + 2.0f};
    closePlayer.visibility = 1.0f;
    closePlayer.noiseLevel = 2.0f;

    a.awareness = 1.0f;
    a.behavior = pp::WildlifeBehaviorState::Alert;
    for (int i = 0; i < 15; ++i) {
        pp::stepWildlifeAgent(a, closePlayer, 0.1f, prey, mission, sampler);
        WL_REQUIRE(a.behavior == pp::WildlifeBehaviorState::Alert);
        WL_REQUIRE(a.fleeCooldownSeconds > 0.0f);
    }

    // Once cooldown finishes, prey enters Flee again.
    for (int i = 0; i < 8; ++i) {
        pp::stepWildlifeAgent(a, closePlayer, 0.1f, prey, mission, sampler);
    }
    WL_REQUIRE(a.fleeCooldownSeconds == 0.0f);
    WL_REQUIRE(a.behavior == pp::WildlifeBehaviorState::Flee);
}

void testChargeContactCooldownAndMissionTuning() {
    auto sampler = [](float, float) { return flatGround(0.0f); };

    pp::WildlifeSpeciesTuning predator{};
    predator.speciesId = 20u;
    predator.canCharge = true;
    predator.canFlee = false;
    predator.aggression = 0.8f;
    predator.chargeAggressionThreshold = 0.5f;
    predator.chargeTriggerRange = 22.0f;
    predator.chargeSpeed = 10.0f;
    predator.chargeTurnRate = 20.0f;
    predator.chargeContactRadius = 1.5f;
    predator.chargeCooldownSeconds = 2.0f;
    predator.sightRange = 30.0f;
    predator.sightAwarenessRate = 3.0f;
    predator.alertThreshold = 0.35f;
    predator.threatThreshold = 0.8f;

    pp::WildlifeMissionTuning mission{};
    mission.speedScale = 1.0f;
    mission.cooldownScale = 1.0f;

    // 1. Predator detects player -> Alert -> Charge -> chargeContact -> Alert cooldown -> second Charge.
    {
        pp::WildlifeAgent a = pp::makeWildlifeAgent(20u, {0.0f, 0.0f, 0.0f}, 0.0f, 555u, predator, mission);
        WL_REQUIRE(pp::placeWildlifeAgent(a, predator, mission, sampler) == pp::GroundRejectReason::None);

        pp::WildlifePlayerStimulus player{};
        player.present = true;
        player.position = {0.0f, 1.5f, 10.0f};
        player.visibility = 1.0f;
        player.noiseLevel = 0.5f;

        bool enteredCharge = false;
        bool madeContact = false;
        for (int i = 0; i < 30; ++i) {
            const pp::WildlifeStepResult r =
                pp::stepWildlifeAgent(a, player, 0.1f, predator, mission, sampler);
            if (a.behavior == pp::WildlifeBehaviorState::Charge) {
                enteredCharge = true;
            }
            if (r.chargeContact) {
                madeContact = true;
                WL_REQUIRE(a.behavior == pp::WildlifeBehaviorState::Alert);
                WL_REQUIRE_NEAR(a.chargeCooldownSeconds, 2.0, 1e-4);
                break;
            }
        }
        WL_REQUIRE(enteredCharge);
        WL_REQUIRE(madeContact);

        // Move player back slightly so second charge travels visibly; verify cooldown holds Alert for 1.9s.
        player.position = {0.0f, 1.5f, a.position.z + 8.0f};
        for (int i = 0; i < 19; ++i) {
            const pp::WildlifeStepResult r =
                pp::stepWildlifeAgent(a, player, 0.1f, predator, mission, sampler);
            WL_REQUIRE(a.behavior == pp::WildlifeBehaviorState::Alert);
            WL_REQUIRE(!r.moved);
            WL_REQUIRE(a.chargeCooldownSeconds > 0.0f);
        }

        // Next step completes cooldown -> predator charges again.
        const pp::WildlifeStepResult rResume =
            pp::stepWildlifeAgent(a, player, 0.1f, predator, mission, sampler);
        WL_REQUIRE(a.chargeCooldownSeconds == 0.0f);
        WL_REQUIRE(rResume.newBehavior == pp::WildlifeBehaviorState::Charge);
    }

    // 2. Mission tuning overrides: allowCharge=false, aggressionScale, cooldownScale, speedScale.
    {
        pp::WildlifeMissionTuning calmMission{};
        calmMission.aggressionScale = 0.25f; // 0.8 * 0.25 = 0.20 < 0.50 -> cannot charge
        pp::WildlifeAgent calmPred =
            pp::makeWildlifeAgent(21u, {0.0f, 0.0f, 0.0f}, 0.0f, 1u, predator, calmMission);
        WL_REQUIRE(pp::placeWildlifeAgent(calmPred, predator, calmMission, sampler) == pp::GroundRejectReason::None);

        pp::WildlifePlayerStimulus player{};
        player.present = true;
        player.position = {0.0f, 1.5f, 8.0f};
        player.visibility = 1.0f;
        for (int i = 0; i < 15; ++i) {
            pp::stepWildlifeAgent(calmPred, player, 0.1f, predator, calmMission, sampler);
            WL_REQUIRE(calmPred.behavior != pp::WildlifeBehaviorState::Charge);
        }
        WL_REQUIRE(calmPred.behavior == pp::WildlifeBehaviorState::Alert);

        // Fast mission with 2x speed and 0.5x cooldown.
        pp::WildlifeMissionTuning fastMission{};
        fastMission.speedScale = 2.0f;
        fastMission.cooldownScale = 0.5f;
        pp::WildlifeAgent fastPred =
            pp::makeWildlifeAgent(22u, {0.0f, 0.0f, 0.0f}, 0.0f, 2u, predator, fastMission);
        WL_REQUIRE(pp::placeWildlifeAgent(fastPred, predator, fastMission, sampler) == pp::GroundRejectReason::None);
        fastPred.awareness = 1.0f;
        fastPred.hasLastStimulus = true;
        fastPred.lastStimulusPosition = {0.0f, 1.5f, 10.0f};
        fastPred.behavior = pp::WildlifeBehaviorState::Charge;

        player.position = {0.0f, 1.5f, 10.0f};
        const pp::WildlifeStepResult rStep =
            pp::stepWildlifeAgent(fastPred, player, 0.1f, predator, fastMission, sampler);
        WL_REQUIRE_NEAR(rStep.horizontalDistance, 2.0, 1e-4); // 10 * 2.0 * 0.1 = 2.0
        WL_REQUIRE_NEAR(fastPred.velocity.z, 20.0, 1e-3);

        // Complete charge to verify 0.5x cooldown -> 1.0s.
        bool hit = false;
        for (int i = 0; i < 10; ++i) {
            if (pp::stepWildlifeAgent(fastPred, player, 0.1f, predator, fastMission, sampler).chargeContact) {
                hit = true;
                break;
            }
        }
        WL_REQUIRE(hit);
        WL_REQUIRE_NEAR(fastPred.chargeCooldownSeconds, 1.0, 1e-4);
    }

    // 3. Territorial species (canCharge + canFlee) switches from Charge to Flee when wounded below threshold.
    {
        pp::WildlifeSpeciesTuning territorial = predator;
        territorial.canFlee = true;
        territorial.lowHealthFleeFraction = 0.30f;

        pp::WildlifeAgent t = pp::makeWildlifeAgent(23u, {0.0f, 0.0f, 0.0f}, 0.0f, 3u, territorial, mission);
        WL_REQUIRE(pp::placeWildlifeAgent(t, territorial, mission, sampler) == pp::GroundRejectReason::None);
        t.awareness = 1.0f;
        t.hasLastStimulus = true;
        t.lastStimulusPosition = {0.0f, 1.5f, 10.0f};
        t.behavior = pp::WildlifeBehaviorState::Charge;

        // Wound from 100 down to 20 HP (0.20 <= 0.30).
        const pp::WildlifeShotImpact wound =
            pp::applyWildlifeShot(t, {pp::ShotEffectMode::Damage, 80.0f, 0.0f, false},
                                  territorial, mission, {0.0f, 1.5f, 10.0f}, true);
        WL_REQUIRE(wound.provoked);
        WL_REQUIRE(!wound.incapacitated);
        WL_REQUIRE(t.behavior == pp::WildlifeBehaviorState::Flee);
    }
}

void testGroundSamplerTerrainSlopeWaterAndBounds() {
    // 1. Sloped terrain height & vertical velocity tracking.
    {
        auto rampSampler = [](float x, float) {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 1.0f + 0.25f * x; // slope atan(0.25) ~ 14 deg, walkable
            s.hasNormal = true;
            s.normal = pp::Point{-0.25f, 1.0f, 0.0f};
            return s;
        };

        pp::WildlifeSpeciesTuning species{};
        species.fleeSpeed = 8.0f;
        species.fleeTurnRate = 50.0f;
        const pp::WildlifeMissionTuning mission{};

        pp::WildlifeAgent a = pp::makeWildlifeAgent(30u, {0.0f, 0.0f, 0.0f}, 1.5707963f, 10u, species, mission);
        WL_REQUIRE(pp::placeWildlifeAgent(a, species, mission, rampSampler) == pp::GroundRejectReason::None);
        WL_REQUIRE_NEAR(a.position.y, 1.0, 1e-6);

        a.behavior = pp::WildlifeBehaviorState::Flee;
        a.awareness = 1.0f;
        a.hasLastStimulus = true;
        a.lastStimulusPosition = {-10.0f, 1.0f, 0.0f}; // flee +X up the ramp

        const pp::WildlifePlayerStimulus none{};
        const pp::WildlifeStepResult r = pp::stepWildlifeAgent(a, none, 0.1f, species, mission, rampSampler);
        WL_REQUIRE(r.moved);
        WL_REQUIRE_NEAR(a.position.x, 0.8, 1e-4);
        WL_REQUIRE_NEAR(a.position.y, 1.2, 1e-4);
        WL_REQUIRE_NEAR(a.velocity.x, 8.0, 1e-3);
        WL_REQUIRE_NEAR(a.velocity.y, 2.0, 1e-3);
    }

    // 2. Water pond obstacle triggers deterministic steering probes instead of entering water.
    {
        auto pondSampler = [](float x, float z) {
            pp::GroundSample s = flatGround(0.0f);
            // Deep water strip ahead at z in [3, 6], x in [-4, 4].
            if (x >= -4.0f && x <= 4.0f && z >= 3.0f && z <= 6.0f) {
                s.hasWater = true;
                s.waterY = 2.0f;
                s.groundY = 0.0f;
            }
            return s;
        };

        pp::WildlifeSpeciesTuning species{};
        species.fleeSpeed = 6.0f;
        species.fleeTurnRate = 20.0f;
        species.maxWaterDepth = 0.25f;
        species.fleeMinDurationSeconds = 5.0f;
        species.fleeMaxDurationSeconds = 10.0f;
        const pp::WildlifeMissionTuning mission{};

        pp::WildlifeAgent a = pp::makeWildlifeAgent(31u, {0.0f, 0.0f, 2.5f}, 0.0f, 11u, species, mission);
        WL_REQUIRE(pp::placeWildlifeAgent(a, species, mission, pondSampler) == pp::GroundRejectReason::None);
        a.behavior = pp::WildlifeBehaviorState::Flee;
        a.awareness = 1.0f;
        a.hasLastStimulus = true;
        a.lastStimulusPosition = {0.0f, 1.0f, -5.0f}; // wants to flee straight +Z into pond

        bool steered = false;
        const pp::WildlifePlayerStimulus none{};
        for (int i = 0; i < 15; ++i) {
            const pp::WildlifeStepResult r =
                pp::stepWildlifeAgent(a, none, 0.1f, species, mission, pondSampler);
            if (r.steeredAroundObstacle) {
                steered = true;
            }
            const pp::GroundSample under = pondSampler(a.position.x, a.position.z);
            WL_REQUIRE(!under.hasWater || (under.waterY - under.groundY) <= species.maxWaterDepth);
        }
        WL_REQUIRE(steered);
    }

    // 3. World bounds and invalid terrain placement fail closed.
    {
        auto sampler = [](float x, float) {
            pp::GroundSample s = flatGround(0.0f);
            if (x > 50.0f) {
                s.valid = false;
            }
            return s;
        };

        pp::WildlifeSpeciesTuning species{};
        species.fleeSpeed = 10.0f;
        species.fleeTurnRate = 20.0f;

        pp::WildlifeMissionTuning bounded{};
        bounded.worldBounds.enabled = true;
        bounded.worldBounds.minX = -5.0f;
        bounded.worldBounds.maxX = 5.0f;
        bounded.worldBounds.minZ = -5.0f;
        bounded.worldBounds.maxZ = 5.0f;
        bounded.worldBounds.margin = 1.0f; // valid box [-4, 4] x [-4, 4]

        pp::WildlifeAgent a = pp::makeWildlifeAgent(32u, {0.0f, 0.0f, 3.5f}, 0.0f, 12u, species, bounded);
        WL_REQUIRE(pp::placeWildlifeAgent(a, species, bounded, sampler) == pp::GroundRejectReason::None);
        a.behavior = pp::WildlifeBehaviorState::Flee;
        a.awareness = 1.0f;
        a.hasLastStimulus = true;
        a.lastStimulusPosition = {0.0f, 1.0f, 0.0f};

        const pp::WildlifePlayerStimulus none{};
        for (int i = 0; i < 20; ++i) {
            pp::stepWildlifeAgent(a, none, 0.1f, species, bounded, sampler);
            WL_REQUIRE(a.position.x >= -4.0f - 1e-5f && a.position.x <= 4.0f + 1e-5f);
            WL_REQUIRE(a.position.z >= -4.0f - 1e-5f && a.position.z <= 4.0f + 1e-5f);
        }

        // Spawning outside bounds / on invalid terrain fails closed.
        pp::WildlifeAgent bad = pp::makeWildlifeAgent(33u, {100.0f, 0.0f, 0.0f}, 0.0f, 13u, species, bounded);
        WL_REQUIRE(pp::placeWildlifeAgent(bad, species, bounded, sampler) == pp::GroundRejectReason::OutOfBounds);
        const pp::WildlifeStepResult rBad =
            pp::stepWildlifeAgent(bad, none, 0.1f, species, bounded, sampler);
        WL_REQUIRE(rBad.blocked);
        WL_REQUIRE(rBad.rejectReason == pp::GroundRejectReason::OutOfBounds);
        WL_REQUIRE(!bad.grounded);
    }
}

void testIncapacitationAndShotTraceIntegration() {
    auto sampler = [](float, float) { return flatGround(0.0f); };

    pp::WildlifeSpeciesTuning species{};
    species.speciesId = 40u;
    species.halfExtents = {1.0f, 1.0f, 1.0f};
    species.maxHealth = 100.0f;
    species.sleepThreshold = 60.0f;
    species.sleepDecayPerSecond = 0.0f;
    species.sleepDurationSeconds = 2.0f;
    species.fleeSpeed = 10.0f;
    species.fleeTurnRate = 100.0f;
    species.canFlee = true;
    species.canCharge = false;
    species.provokeOnHit = true;

    const pp::WildlifeMissionTuning mission{};

    // 1. Swept shot intercepts moving wildlife agent mid-sweep via shot_trace.hpp.
    {
        std::vector<pp::WildlifeAgent> herd{
            pp::makeWildlifeAgent(10u, {-5.0f, 0.0f, 10.0f}, 1.5707963f, 100u, species, mission),
        };
        WL_REQUIRE(pp::placeWildlifeAgent(herd[0], species, mission, sampler) == pp::GroundRejectReason::None);
        herd[0].behavior = pp::WildlifeBehaviorState::Flee;
        herd[0].awareness = 1.0f;
        herd[0].hasLastStimulus = true;
        herd[0].lastStimulusPosition = {-20.0f, 1.0f, 10.0f}; // flee +X at 10 u/s

        const pp::WildlifePlayerStimulus none{};
        const auto stepResults = pp::stepWildlifeAgents(herd, species, none, 0.1f, mission, sampler);
        WL_REQUIRE(stepResults.size() == 1u && stepResults[0].moved);
        WL_REQUIRE_NEAR(herd[0].position.x, -4.0, 1e-4);
        WL_REQUIRE_NEAR(herd[0].velocity.x, 10.0, 1e-3);

        // Static hitscan (dt = 0) along +Z from origin misses because actor is at x in [-5, -3].
        const pp::ShotQuery staticQuery =
            pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f, 0.0f);
        const pp::WildlifeShotResolution staticRes =
            pp::resolveWildlifeShot(staticQuery, {pp::ShotEffectMode::Sleep, 0.0f, 35.0f, false},
                                    herd, species, mission);
        WL_REQUIRE(staticRes.trace.hitKind == pp::ShotHitKind::None);

        // Swept query (dt = 0.8s, speed 25 u/s) intercepts moving actor at u = 0.45, dist = 9.0, t = 0.36s.
        const pp::ShotQuery sweptQuery =
            pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f, 0.8f);
        const pp::WildlifeShotResolution hit1 =
            pp::resolveWildlifeShot(sweptQuery, {pp::ShotEffectMode::Sleep, 0.0f, 35.0f, false},
                                    herd, species, mission);
        WL_REQUIRE(hit1.trace.status == pp::ShotTraceStatus::Ok);
        WL_REQUIRE(hit1.trace.hitKind == pp::ShotHitKind::Actor);
        WL_REQUIRE(hit1.trace.hitActorId == 10u);
        WL_REQUIRE_NEAR(hit1.trace.fraction, 0.45, 1e-4);
        WL_REQUIRE_NEAR(hit1.trace.distance, 9.0, 1e-4);
        WL_REQUIRE_NEAR(hit1.trace.hitTimeSeconds, 0.36, 1e-4);
        WL_REQUIRE(!hit1.impact.incapacitated);
        WL_REQUIRE(hit1.impact.provoked);
        WL_REQUIRE(herd[0].vitals.status == pp::ActorVitalStatus::Awake);
        WL_REQUIRE_NEAR(herd[0].vitals.sleepMeter, 35.0, 1e-4);

        // Second nonlethal sleep shot (+35 -> 70 >= 60) incapacitates into Asleep with zero velocity.
        const pp::WildlifeShotResolution hit2 =
            pp::resolveWildlifeShot(sweptQuery, {pp::ShotEffectMode::Sleep, 0.0f, 35.0f, false},
                                    herd, species, mission);
        WL_REQUIRE(hit2.impact.incapacitated);
        WL_REQUIRE(hit2.impact.vital.transitionedToAsleep);
        WL_REQUIRE(herd[0].behavior == pp::WildlifeBehaviorState::Asleep);
        WL_REQUIRE(pp::isWildlifeIncapacitated(herd[0]));
        WL_REQUIRE_NEAR(herd[0].velocity.x, 0.0, 1e-6);
        WL_REQUIRE_NEAR(herd[0].vitals.health, 100.0, 1e-6);

        // While Asleep, loud visible player standing next to animal produces zero sensing/motion.
        pp::WildlifePlayerStimulus loudNear{};
        loudNear.present = true;
        loudNear.position = {herd[0].position.x, 1.5f, herd[0].position.z + 1.0f};
        loudNear.visibility = 1.0f;
        loudNear.noiseLevel = 3.0f;
        const pp::Point asleepPos = herd[0].position;

        for (int i = 0; i < 15; ++i) {
            const pp::WildlifeStepResult r =
                pp::stepWildlifeAgent(herd[0], loudNear, 0.1f, species, mission, sampler);
            WL_REQUIRE(herd[0].behavior == pp::WildlifeBehaviorState::Asleep);
            WL_REQUIRE(!r.moved && !r.sawPlayer && !r.heardPlayer);
            WL_REQUIRE(herd[0].position.x == asleepPos.x && herd[0].position.z == asleepPos.z);
        }

        // Non-fatal damage with wakeOnDamage=false keeps animal Asleep.
        const pp::WildlifeShotImpact dmgKeep =
            pp::applyWildlifeShot(herd[0], {pp::ShotEffectMode::Damage, 10.0f, 0.0f, false},
                                  species, mission, {0.0f, 1.0f, 0.0f}, true);
        WL_REQUIRE(dmgKeep.incapacitated);
        WL_REQUIRE(herd[0].behavior == pp::WildlifeBehaviorState::Asleep);
        WL_REQUIRE_NEAR(herd[0].vitals.health, 90.0, 1e-5);

        // Step remaining 0.5s -> auto-wakes into Alert!
        bool woke = false;
        for (int i = 0; i < 6; ++i) {
            const pp::WildlifeStepResult r =
                pp::stepWildlifeAgent(herd[0], none, 0.1f, species, mission, sampler);
            if (r.wokeFromSleep) {
                woke = true;
                WL_REQUIRE(herd[0].behavior == pp::WildlifeBehaviorState::Alert);
                break;
            }
        }
        WL_REQUIRE(woke);
        WL_REQUIRE(!pp::isWildlifeIncapacitated(herd[0]));

        // Put back to sleep, then wake immediately via wakeOnDamage=true.
        pp::applyWildlifeShot(herd[0], {pp::ShotEffectMode::Sleep, 0.0f, 80.0f, false}, species, mission);
        WL_REQUIRE(herd[0].behavior == pp::WildlifeBehaviorState::Asleep);
        const pp::WildlifeShotImpact wokeByDmg =
            pp::applyWildlifeShot(herd[0], {pp::ShotEffectMode::Damage, 15.0f, 0.0f, true},
                                  species, mission, {0.0f, 1.0f, 0.0f}, true);
        WL_REQUIRE(wokeByDmg.vital.wokeFromDamage);
        WL_REQUIRE(wokeByDmg.provoked);
        WL_REQUIRE(herd[0].behavior == pp::WildlifeBehaviorState::Flee);
    }

    // 2. Lethal defeat, skipping defeated targets, and world occlusion via resolveWildlifeShotWithWorld.
    {
        std::vector<pp::WildlifeAgent> pair{
            pp::makeWildlifeAgent(101u, {0.0f, 0.0f, 10.0f}, 0.0f, 1u, species, mission),
            pp::makeWildlifeAgent(102u, {0.0f, 0.0f, 20.0f}, 0.0f, 2u, species, mission),
        };
        WL_REQUIRE(pp::placeWildlifeAgent(pair[0], species, mission, sampler) == pp::GroundRejectReason::None);
        WL_REQUIRE(pp::placeWildlifeAgent(pair[1], species, mission, sampler) == pp::GroundRejectReason::None);

        const pp::ShotQuery q =
            pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 40.0f);

        // World wall at z=5 blocks shot before reaching animal 101 at z=9.
        const pp::WildlifeShotResolution occluded = pp::resolveWildlifeShotWithWorld(
            q,
            {pp::ShotEffectMode::Damage, 200.0f, 0.0f, false},
            pair,
            species,
            [](pp::Point, pp::Point, float) { return pp::WorldOcclusionHit{true, 5.0f, {0.0f, 0.0f, -1.0f}}; },
            mission);
        WL_REQUIRE(occluded.trace.hitKind == pp::ShotHitKind::World);
        WL_REQUIRE(!occluded.impact.vital.affected);
        WL_REQUIRE(pair[0].behavior == pp::WildlifeBehaviorState::Idle);

        // Clear shot defeats front animal 101.
        const pp::WildlifeShotResolution defeat =
            pp::resolveWildlifeShot(q, {pp::ShotEffectMode::Damage, 200.0f, 0.0f, false},
                                    pair, species, mission);
        WL_REQUIRE(defeat.trace.hitActorId == 101u);
        WL_REQUIRE(defeat.impact.incapacitated);
        WL_REQUIRE(defeat.impact.vital.transitionedToDefeated);
        WL_REQUIRE(pair[0].behavior == pp::WildlifeBehaviorState::Defeated);

        // Stepping defeated animal is a strict no-op forever.
        pp::WildlifePlayerStimulus loud{};
        loud.present = true;
        loud.position = {0.0f, 1.5f, 11.0f};
        loud.visibility = 1.0f;
        loud.noiseLevel = 5.0f;
        const pp::WildlifeStepResult rDead =
            pp::stepWildlifeAgent(pair[0], loud, 0.1f, species, mission, sampler);
        WL_REQUIRE(!rDead.moved && !rDead.stateChanged);
        WL_REQUIRE(pair[0].behavior == pp::WildlifeBehaviorState::Defeated);

        // Next shot skips defeated front animal (includeDefeated = false) and hits rear animal 102!
        const pp::WildlifeShotResolution hitRear =
            pp::resolveWildlifeShot(q, {pp::ShotEffectMode::Damage, 40.0f, 0.0f, false},
                                    pair, species, mission, false);
        WL_REQUIRE(hitRear.trace.hitKind == pp::ShotHitKind::Actor);
        WL_REQUIRE(hitRear.trace.hitActorId == 102u);
        WL_REQUIRE_NEAR(pair[1].vitals.health, 60.0, 1e-5);
        WL_REQUIRE(pair[1].behavior == pp::WildlifeBehaviorState::Flee);
    }
}

void testValidationAndFailClosedSafety() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    auto sampler = [](float, float) { return flatGround(0.0f); };

    pp::WildlifeSpeciesTuning badSpecies{};
    badSpecies.calmThreshold = 0.9f;   // inverted thresholds must sanitize monotonically
    badSpecies.alertThreshold = 0.5f;
    badSpecies.threatThreshold = 0.2f;
    badSpecies.sightRange = qnan;
    badSpecies.hearingRange = -10.0f;

    pp::WildlifeMissionTuning mission{};
    pp::WildlifeAgent a = pp::makeWildlifeAgent(50u, {qnan, inf, -inf}, qnan, 0u, badSpecies, mission);
    WL_REQUIRE(std::isfinite(a.position.x) && std::isfinite(a.position.y) && std::isfinite(a.position.z));
    WL_REQUIRE(std::isfinite(a.yaw));

    pp::WildlifePlayerStimulus badStim{};
    badStim.present = true;
    badStim.position = {qnan, 0.0f, inf};
    badStim.noiseLevel = qnan;
    badStim.visibility = -5.0f;
    badStim.emittedLoudImpulse = true;
    badStim.impulsePosition = {inf, qnan, 0.0f};
    badStim.impulseNoise = qnan;

    const pp::WildlifeStepResult rNaN =
        pp::stepWildlifeAgent(a, badStim, qnan, badSpecies, mission, sampler);
    WL_REQUIRE(rNaN.clampedDtSeconds == 0.0f);
    WL_REQUIRE(std::isfinite(a.position.x) && std::isfinite(a.position.y) && std::isfinite(a.position.z));
    WL_REQUIRE(std::isfinite(a.awareness) && std::isfinite(a.yaw));

    const pp::WildlifeStepResult rNegDt =
        pp::stepWildlifeAgent(a, badStim, -1.0f, badSpecies, mission, sampler);
    WL_REQUIRE(rNegDt.clampedDtSeconds == 0.0f);

    // Zero healthScale initializes Defeated cleanly.
    pp::WildlifeMissionTuning zeroHpMission{};
    zeroHpMission.healthScale = 0.0f;
    const pp::WildlifeAgent zeroHp =
        pp::makeWildlifeAgent(51u, {0.0f, 0.0f, 0.0f}, 0.0f, 1u, pp::WildlifeSpeciesTuning{}, zeroHpMission);
    WL_REQUIRE(zeroHp.behavior == pp::WildlifeBehaviorState::Defeated);
    WL_REQUIRE(pp::isWildlifeIncapacitated(zeroHp));

    // Invalid pointer / mismatched vector sizes fail closed.
    const pp::ShotQuery validQ =
        pp::makeShotQueryFromRay({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f);
    const pp::WildlifeShotResolution nullRes = pp::resolveWildlifeShot(
        validQ, {pp::ShotEffectMode::Damage, 10.0f, 0.0f, false}, nullptr, 1u, badSpecies, mission);
    WL_REQUIRE(nullRes.trace.status == pp::ShotTraceStatus::InvalidParameters);

    std::vector<pp::WildlifeAgent> twoAgents{a, a};
    std::vector<pp::WildlifeSpeciesTuning> oneSpecies{badSpecies};
    const pp::WildlifeShotResolution mismatchRes = pp::resolveWildlifeShot(
        validQ, {pp::ShotEffectMode::Damage, 10.0f, 0.0f, false}, twoAgents, oneSpecies, mission);
    WL_REQUIRE(mismatchRes.trace.status == pp::ShotTraceStatus::InvalidParameters);
    WL_REQUIRE(pp::stepWildlifeAgents(twoAgents, oneSpecies, badStim, 0.1f, mission, sampler).empty());
}

} // namespace

int main() {
    try {
        testDeterministicIdleAndWanderCycle();
        testPerceptionVisibilityNoiseAndAlertCalm();
        testFleeAndCooldownBehavior();
        testChargeContactCooldownAndMissionTuning();
        testGroundSamplerTerrainSlopeWaterAndBounds();
        testIncapacitationAndShotTraceIntegration();
        testValidationAndFailClosedSafety();
        std::cout << "wildlife_tests: all synthetic checks passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "wildlife_tests failed: " << ex.what() << "\n";
        return 1;
    }
}
