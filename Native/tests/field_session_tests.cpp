#include "core/field_session.hpp"
#include "core/zone_walk.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void requireCheck(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("field_session test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("field_session near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tol));
    }
}

#define FS_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define FS_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)

pp::GroundSample flatGround(float /*x*/, float /*z*/) noexcept {
    pp::GroundSample s{};
    s.valid = true;
    s.groundY = 0.0f;
    s.hasNormal = true;
    s.normal = pp::Point{0.0f, 1.0f, 0.0f};
    return s;
}

pp::Point unitDirectionTo(pp::Point from, pp::Point to) {
    const double dx = static_cast<double>(to.x) - static_cast<double>(from.x);
    const double dy = static_cast<double>(to.y) - static_cast<double>(from.y);
    const double dz = static_cast<double>(to.z) - static_cast<double>(from.z);
    const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
    FS_REQUIRE(len > 1.0e-6);
    return pp::Point{
        static_cast<float>(dx / len),
        static_cast<float>(dy / len),
        static_cast<float>(dz / len),
    };
}

pp::WildlifeSpeciesTuning makePreySpecies(std::uint32_t speciesId = 1u) {
    pp::WildlifeSpeciesTuning s{};
    s.speciesId = speciesId;
    s.halfExtents = pp::Point{0.6f, 0.9f, 0.8f};
    s.eyeHeight = 1.3f;
    s.maxHealth = 100.0f;
    s.sleepThreshold = 100.0f;
    s.sleepDecayPerSecond = 0.0f;
    s.sleepDurationSeconds = 1.0f;
    s.wanderSpeed = 2.0f;
    s.fleeSpeed = 10.0f;
    s.fleeTurnRate = 20.0f;
    s.sightRange = 30.0f;
    s.hearingRange = 20.0f;
    s.canFlee = true;
    s.canCharge = false;
    s.aggression = 0.0f;
    s.provokeOnHit = true;
    return s;
}

pp::WildlifeSpeciesTuning makePredatorSpecies(std::uint32_t speciesId = 2u) {
    pp::WildlifeSpeciesTuning s{};
    s.speciesId = speciesId;
    s.halfExtents = pp::Point{0.8f, 1.1f, 1.1f};
    s.eyeHeight = 1.6f;
    s.maxHealth = 150.0f;
    s.sleepThreshold = 150.0f;
    s.chargeSpeed = 12.0f;
    s.chargeTurnRate = 25.0f;
    s.chargeTriggerRange = 40.0f;
    s.chargeContactRadius = 1.8f;
    s.chargeMaxDurationSeconds = 8.0f;
    s.chargeLeashDistance = 60.0f;
    s.chargeCooldownSeconds = 0.2f;
    s.sightRange = 35.0f;
    s.sightAwarenessRate = 4.0f;
    s.canFlee = false;
    s.canCharge = true;
    s.aggression = 1.0f;
    s.chargeAggressionThreshold = 0.5f;
    s.lowHealthFleeFraction = 0.0f;
    s.provokeOnHit = true;
    return s;
}

pp::FieldWeaponConfig makeRifleConfig(float damage = 60.0f, float sweepDuration = 0.0f) {
    pp::FieldWeaponConfig w{};
    w.fireMode = pp::WeaponFireMode::SemiAuto;
    w.fireIntervalSeconds = 0.2f;
    w.magazineCapacity = 4u;
    w.initialReserveAmmo = 8u;
    w.reloadDurationSeconds = 0.5f;
    w.aimTransitionSeconds = 0.2f;
    w.aimZoomMin = 2.0f;
    w.aimZoomMax = 4.0f;
    w.aimZoomStep = 2.0f;
    w.maxRange = 120.0f;
    w.sweepDurationSeconds = sweepDuration;
    w.payload = pp::makeDamageShotPayload(damage, false);
    return w;
}

pp::FieldWeaponConfig makeTranqConfig(float sleepDose = 100.0f) {
    pp::FieldWeaponConfig w = makeRifleConfig(0.0f, 0.0f);
    w.payload = pp::makeSleepShotPayload(sleepDose);
    return w;
}

// 1. Walk runtime integration, aim/zoom optical math, provocation reaction, swept moving-bounds
//    hit on a fleeing animal, mission success, HuntSummary verification, and post-end freeze.
void testWalkRuntimeAimFireMovingBoundsAndSuccess() {
    pp::FieldSessionConfig cfg{};
    cfg.mission.missionId = "hunt_01";
    cfg.mission.missionName = "Valley Sweep";
    cfg.mission.mapName = "synthetic_valley";
    cfg.mission.missionTimeLimitSeconds = 60.0;
    cfg.mission.autoCompleteOnRequiredMet = true;

    pp::FieldObjectiveSpec req{};
    req.id = "defeat_raptor";
    req.label = "Defeat 1 Utahraptor";
    req.role = pp::ObjectiveRole::Required;
    req.filter.speciesTag = "Utahraptor";
    req.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
    req.targetCount = 1u;
    req.reward = 500;
    cfg.mission.objectives.push_back(req);

    // Swept shot over 0.2s so leading shots intersect moving fleeing actor bounds.
    cfg.weapon = makeRifleConfig(60.0f, 0.2f);
    cfg.weapon.maxRange = 80.0f;
    cfg.maxDtSeconds = 0.1f;

    pp::FieldAnimalSpawn prey{};
    prey.actorId = 200u;
    prey.identity.speciesTag = "Utahraptor";
    prey.identity.sex = pp::TargetSex::Male;
    prey.identity.weight = 320.0f;
    prey.position = pp::Point{0.0f, 0.0f, 20.0f};
    prey.yawRadians = 0.0f;
    prey.rngSeed = 42u;
    prey.species = makePreySpecies(10u);
    prey.species.fleeSpeed = 10.0f;
    prey.species.halfExtents = pp::Point{0.5f, 0.9f, 0.5f};

    pp::FieldSession session(cfg, {prey});
    FS_REQUIRE(session.isValid());
    FS_REQUIRE(session.isActive());

    const auto placed = session.placeAnimals(flatGround);
    FS_REQUIRE(placed.size() == 1u);
    FS_REQUIRE(placed[0] == pp::GroundRejectReason::None);
    FS_REQUIRE(session.animals()[0].agent.grounded);

    // Walk runtime state (matching Native/core/ground_walk.hpp & zone_walk.hpp).
    pp::GroundWalkState walk{};
    walk.x = 0.0f;
    walk.z = 0.0f;
    walk.yaw = 0.0f;
    walk.pitch = 0.0f;
    FS_REQUIRE(pp::placeGroundWalk(walk, flatGround) == pp::GroundRejectReason::None);

    pp::PerspectiveParams basePersp{};
    basePersp.verticalFovRadians = 1.0471976f; // 60 deg
    basePersp.aspectRatio = 16.0f / 9.0f;
    basePersp.nearPlane = 0.1f;
    basePersp.farPlane = 500.0f;

    // Tick 1: walk slightly forward while raising aim and zooming to 4x.
    pp::GroundWalkInput walkIn{};
    walkIn.forward = 0.5f;
    pp::stepGroundWalk(walk, walkIn, 0.1f, flatGround);

    pp::FieldSessionInput in1{};
    in1.player = pp::makeFieldPlayerPose(walk);
    in1.weapon.aimHeld = true;
    in1.weapon.zoomDelta = 1.0f; // 2x -> 4x

    const auto r1 = session.step(in1, 0.1f, flatGround);
    FS_REQUIRE(r1.tickIndex == 1u);
    FS_REQUIRE(r1.missionActive);
    FS_REQUIRE(r1.aiming);
    FS_REQUIRE_NEAR(r1.aimBlend, 0.5, 1e-5);
    FS_REQUIRE_NEAR(r1.effectiveZoom, 2.5, 1e-5);
    FS_REQUIRE_NEAR(r1.lookSensitivityScale, 0.4, 1e-5);
    FS_REQUIRE(session.zoomedPerspective(basePersp).verticalFovRadians < basePersp.verticalFovRadians);

    // Tick 2: finish aim blend (4x) and fire a wounding shot (60 dmg out of 100 HP) directly at prey.
    const pp::Bounds preyBoundsBefore = session.animals()[0].worldBounds;
    const pp::Point preyCenter{
        0.5f * (preyBoundsBefore.min.x + preyBoundsBefore.max.x),
        0.5f * (preyBoundsBefore.min.y + preyBoundsBefore.max.y),
        0.5f * (preyBoundsBefore.min.z + preyBoundsBefore.max.z),
    };
    pp::FieldSessionInput in2{};
    in2.player = pp::makeFieldPlayerPose(walk);
    in2.player.aimDirection = unitDirectionTo(in2.player.eyePosition, preyCenter);
    in2.weapon.aimHeld = true;
    in2.weapon.fireHeld = true;

    const auto r2 = session.step(in2, 0.1f, flatGround);
    FS_REQUIRE(r2.weapon.fired);
    FS_REQUIRE(r2.shotHitAnimal);
    FS_REQUIRE(r2.hitAnimalId == 200u);
    FS_REQUIRE(r2.wildlifeShotImpact.provoked);
    FS_REQUIRE(!r2.wildlifeShotImpact.incapacitated);
    FS_REQUIRE(!r2.objectiveEventSubmitted);
    FS_REQUIRE(r2.animalSteps.size() == 1u);
    FS_REQUIRE(r2.animalSteps[0].hitByShot);
    FS_REQUIRE(r2.animalSteps[0].provokedByShot);
    FS_REQUIRE(r2.animalSteps[0].newBehavior == pp::WildlifeBehaviorState::Flee);
    FS_REQUIRE(session.animals()[0].agent.vitals.health < 50.0f);
    FS_REQUIRE(session.animals()[0].agent.behavior == pp::WildlifeBehaviorState::Flee);

    // Release trigger and step a few ticks so the fleeing animal builds full velocity and moves.
    pp::FieldSessionInput coast{};
    coast.player = pp::makeFieldPlayerPose(walk);
    coast.weapon.aimHeld = true;
    coast.weapon.fireHeld = false;
    for (int i = 0; i < 4; ++i) {
        const auto rc = session.step(coast, 0.1f, flatGround);
        FS_REQUIRE(rc.missionActive);
    }

    const pp::FieldAnimalState& movingPrey = session.animals()[0];
    const double speed = std::hypot(
        static_cast<double>(movingPrey.agent.velocity.x),
        static_cast<double>(movingPrey.agent.velocity.z));
    FS_REQUIRE(speed > 5.0);
    // Bounds must have moved with the fleeing animal.
    FS_REQUIRE(movingPrey.worldBounds.min.z > preyBoundsBefore.max.z);

    // Now test moving actor bounds: place player to the side of the fleeing prey (+X offset)
    // and fire a LEADING swept shot aimed strictly ahead of the prey's static start-of-tick AABB!
    const pp::Point preyPos = movingPrey.agent.position;
    const pp::Point preyVel = movingPrey.agent.velocity;
    const double leadTime = 0.10; // half of weapon sweepDurationSeconds (0.2s) -> u = 0.5
    const pp::Point futureCenter{
        static_cast<float>(static_cast<double>(preyPos.x) + static_cast<double>(preyVel.x) * leadTime),
        preyPos.y + movingPrey.species.halfExtents.y,
        static_cast<float>(static_cast<double>(preyPos.z) + static_cast<double>(preyVel.z) * leadTime),
    };
    // Verify futureCenter is strictly outside the static start-of-tick AABB along Z!
    FS_REQUIRE(futureCenter.z > movingPrey.worldBounds.max.z + 0.2f);

    // Position player at distance 40.0 along +X so u = 40 / maxRange(80) = 0.5 -> hitTime = 0.10s!
    pp::FieldSessionInput leadShot{};
    leadShot.player.present = true;
    leadShot.player.footPosition = pp::Point{futureCenter.x + 40.0f, 0.0f, futureCenter.z};
    leadShot.player.eyePosition = pp::Point{futureCenter.x + 40.0f, futureCenter.y, futureCenter.z};
    leadShot.player.aimDirection = pp::Point{-1.0f, 0.0f, 0.0f};
    leadShot.weapon.aimHeld = true;
    leadShot.weapon.fireHeld = true;

    const auto rKill = session.step(leadShot, 0.1f, flatGround);
    FS_REQUIRE(rKill.weapon.fired);
    FS_REQUIRE(rKill.shotHitAnimal);
    FS_REQUIRE(rKill.hitAnimalId == 200u);
    FS_REQUIRE_NEAR(rKill.weapon.shot.trace.hitTimeSeconds, 0.10, 0.03);
    FS_REQUIRE(rKill.wildlifeShotImpact.incapacitated);
    FS_REQUIRE(rKill.wildlifeShotImpact.vital.transitionedToDefeated);
    FS_REQUIRE(rKill.objectiveEventSubmitted);
    FS_REQUIRE(rKill.objectiveEvent.disposition == pp::TargetEventDisposition::Accepted);
    FS_REQUIRE(rKill.missionStatus == pp::MissionStatus::Succeeded);
    FS_REQUIRE(rKill.missionStatusChanged);
    FS_REQUIRE(!rKill.missionActive);

    const pp::HuntSummary sum = session.summary();
    FS_REQUIRE(sum.status == pp::MissionStatus::Succeeded);
    FS_REQUIRE(sum.failureReason == pp::MissionFailureReason::None);
    FS_REQUIRE(sum.completedRequiredObjectives == 1u);
    FS_REQUIRE(sum.uniqueTargetsTaken == 1u);
    FS_REQUIRE(sum.defeatedCount == 1u);
    FS_REQUIRE(sum.sedatedCount == 0u);
    FS_REQUIRE(sum.earnedReward == 500);
    FS_REQUIRE(sum.speciesTallies.size() == 1u);
    FS_REQUIRE(sum.speciesTallies[0].speciesTag == "Utahraptor");
    FS_REQUIRE_NEAR(sum.heaviestTargetWeight, 320.0, 1e-4);

    // Post-completion tick must freeze simulation cleanly (no ammo burned, no elapsed drift).
    const std::uint32_t ammoAfterWin = session.weaponState().ammoInMagazine;
    const double elapsedAfterWin = session.elapsedSeconds();
    leadShot.weapon.fireHeld = false;
    const auto rFrozen = session.step(leadShot, 0.1f, flatGround);
    FS_REQUIRE(rFrozen.simulationFrozen);
    FS_REQUIRE(!rFrozen.missionActive);
    FS_REQUIRE(rFrozen.missionStatus == pp::MissionStatus::Succeeded);
    FS_REQUIRE(session.weaponState().ammoInMagazine == ammoAfterWin);
    FS_REQUIRE_NEAR(session.elapsedSeconds(), elapsedAfterWin, 1e-9);
}

// 2. Non-lethal sedation, re-sedation after waking with ZERO duplicate credits, and extraction.
void testSedationNoDuplicateCreditsAndManualExtraction() {
    pp::FieldSessionConfig cfg{};
    cfg.mission.missionId = "sedate_01";
    cfg.mission.missionName = "Live Capture";
    cfg.mission.autoCompleteOnRequiredMet = false;
    cfg.mission.deduplicationMode = pp::DeduplicationMode::OncePerActor;

    pp::FieldObjectiveSpec obj{};
    obj.id = "tranq_target";
    obj.role = pp::ObjectiveRole::Required;
    obj.filter.speciesTag = "Styracosaurus";
    obj.outcomeReq = pp::ObjectiveOutcomeReq::SedatedOnly;
    obj.targetCount = 2u; // Need 2 distinct animals; re-sedating the same animal must NOT reach 2!
    obj.reward = 300;
    cfg.mission.objectives.push_back(obj);

    cfg.weapon = makeTranqConfig(100.0f);
    cfg.weapon.fireIntervalSeconds = 0.0f;

    pp::FieldAnimalSpawn a1{};
    a1.actorId = 301u;
    a1.identity.speciesTag = "Styracosaurus";
    a1.position = pp::Point{0.0f, 0.0f, 15.0f};
    a1.species = makePreySpecies(20u);
    a1.species.sleepDurationSeconds = 0.4f;
    a1.species.canFlee = false; // Stay put so follow-up shots are clean

    pp::FieldAnimalSpawn a2 = a1;
    a2.actorId = 302u;
    a2.position = pp::Point{6.0f, 0.0f, 15.0f};

    pp::FieldSession session(cfg, {a1, a2});
    FS_REQUIRE(session.isValid());
    session.placeAnimals(flatGround);

    auto fireAtAnimal = [&](std::size_t idx) -> pp::FieldSessionStepResult {
        // Release trigger first so SemiAuto rising edge fires cleanly.
        pp::FieldSessionInput rel{};
        rel.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
        rel.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
        rel.weapon.fireHeld = false;
        session.step(rel, 0.05f, flatGround);

        const pp::Bounds b = session.animals()[idx].worldBounds;
        const pp::Point center{
            0.5f * (b.min.x + b.max.x),
            0.5f * (b.min.y + b.max.y),
            0.5f * (b.min.z + b.max.z),
        };
        pp::FieldSessionInput fire = rel;
        fire.player.aimDirection = unitDirectionTo(fire.player.eyePosition, center);
        fire.weapon.fireHeld = true;
        return session.step(fire, 0.05f, flatGround);
    };

    // Sedate animal 0 -> credited (1/2).
    const auto r1 = fireAtAnimal(0u);
    FS_REQUIRE(r1.shotHitAnimal && r1.hitAnimalId == 301u);
    FS_REQUIRE(r1.wildlifeShotImpact.vital.transitionedToAsleep);
    FS_REQUIRE(r1.objectiveEventSubmitted);
    FS_REQUIRE(r1.objectiveEvent.disposition == pp::TargetEventDisposition::Accepted);
    FS_REQUIRE(session.animals()[0].agent.behavior == pp::WildlifeBehaviorState::Asleep);
    FS_REQUIRE(session.summary().objectives[0].currentCount == 1u);

    // Shoot animal 0 AGAIN while already Asleep -> refreshes sleep, NO duplicate event or credit.
    const auto rWhileAsleep = fireAtAnimal(0u);
    FS_REQUIRE(rWhileAsleep.shotHitAnimal && rWhileAsleep.hitAnimalId == 301u);
    FS_REQUIRE(!rWhileAsleep.wildlifeShotImpact.vital.transitionedToAsleep);
    FS_REQUIRE(!rWhileAsleep.objectiveEventSubmitted);
    FS_REQUIRE(session.summary().objectives[0].currentCount == 1u);
    FS_REQUIRE(session.summary().uniqueTargetsTaken == 1u);

    // Advance time until animal 0 wakes naturally from sleep.
    bool woke = false;
    pp::FieldSessionInput wait{};
    wait.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
    for (int i = 0; i < 15; ++i) {
        const auto rw = session.step(wait, 0.05f, flatGround);
        if (rw.animalSteps[0].wildlife.wokeFromSleep) {
            woke = true;
            break;
        }
    }
    FS_REQUIRE(woke);
    FS_REQUIRE(session.animals()[0].agent.vitals.status == pp::ActorVitalStatus::Awake);

    // Sedate animal 0 a SECOND time after waking -> DuplicateIgnored, NO duplicate credit!
    const auto rResedate = fireAtAnimal(0u);
    FS_REQUIRE(rResedate.shotHitAnimal && rResedate.hitAnimalId == 301u);
    FS_REQUIRE(rResedate.wildlifeShotImpact.vital.transitionedToAsleep);
    FS_REQUIRE(rResedate.objectiveEventSubmitted);
    FS_REQUIRE(rResedate.objectiveEvent.disposition == pp::TargetEventDisposition::DuplicateIgnored);
    FS_REQUIRE(session.summary().objectives[0].currentCount == 1u);
    FS_REQUIRE(session.summary().uniqueTargetsTaken == 1u);
    FS_REQUIRE(session.summary().duplicateEventsIgnored == 1u);

    // Sedate distinct animal 1 -> completes required objective (2/2), waits for manual extraction.
    const auto r2 = fireAtAnimal(1u);
    FS_REQUIRE(r2.shotHitAnimal && r2.hitAnimalId == 302u);
    FS_REQUIRE(r2.objectiveEvent.disposition == pp::TargetEventDisposition::Accepted);
    FS_REQUIRE(session.isActive()); // autoCompleteOnRequiredMet == false
    FS_REQUIRE(session.summary().objectives[0].currentCount == 2u);
    FS_REQUIRE(session.summary().completedRequiredObjectives == 1u);

    // Extract -> mission succeeds.
    pp::FieldSessionInput ext = wait;
    ext.requestExtract = true;
    const auto rExt = session.step(ext, 0.05f, flatGround);
    FS_REQUIRE(rExt.missionStatus == pp::MissionStatus::Succeeded);
    FS_REQUIRE(rExt.missionStatusChanged);
    const pp::HuntSummary sum = session.summary();
    FS_REQUIRE(sum.uniqueTargetsTaken == 2u);
    FS_REQUIRE(sum.sedatedCount == 2u);
    FS_REQUIRE(sum.defeatedCount == 0u);
    FS_REQUIRE(sum.duplicateEventsIgnored == 1u);
    FS_REQUIRE(sum.earnedReward == 300);
}

// 3. Weapon swap + Sedated->Defeated escalation without double-counting + optional bonus.
void testWeaponSwapEscalationAndOptionalBonus() {
    pp::FieldSessionConfig cfg{};
    cfg.mission.missionId = "mixed_01";
    cfg.mission.autoCompleteOnRequiredMet = false;
    cfg.mission.deduplicationMode = pp::DeduplicationMode::AllowSedatedToDefeatedTransition;

    pp::FieldObjectiveSpec reqSedate{};
    reqSedate.id = "req_sedate";
    reqSedate.role = pp::ObjectiveRole::Required;
    reqSedate.filter.speciesTag = "Iguanodon";
    reqSedate.outcomeReq = pp::ObjectiveOutcomeReq::SedatedOnly;
    reqSedate.targetCount = 1u;
    reqSedate.failOnWrongOutcome = false;
    reqSedate.reward = 400;

    pp::FieldObjectiveSpec optDefeat{};
    optDefeat.id = "opt_defeat";
    optDefeat.role = pp::ObjectiveRole::Optional;
    optDefeat.filter.speciesTag = "Iguanodon";
    optDefeat.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
    optDefeat.targetCount = 1u;
    optDefeat.reward = 150;

    cfg.mission.objectives = {reqSedate, optDefeat};
    cfg.weapon = makeTranqConfig(100.0f);
    cfg.weapon.fireIntervalSeconds = 0.0f;

    pp::FieldAnimalSpawn a1{};
    a1.actorId = 401u;
    a1.identity.speciesTag = "Iguanodon";
    a1.position = pp::Point{0.0f, 0.0f, 14.0f};
    a1.species = makePreySpecies(30u);
    a1.species.sleepDurationSeconds = 0.0f; // Indefinite sleep
    a1.species.canFlee = false;

    pp::FieldAnimalSpawn a2 = a1;
    a2.actorId = 402u;
    a2.position = pp::Point{5.0f, 0.0f, 14.0f};

    pp::FieldSession session(cfg, {a1, a2});
    FS_REQUIRE(session.isValid());
    session.placeAnimals(flatGround);

    // Invalid weapon config must be rejected without mutating current weapon.
    pp::FieldWeaponConfig badW = makeRifleConfig(100.0f);
    badW.maxRange = -5.0f;
    FS_REQUIRE(!session.setWeapon(badW));

    auto shootIndex = [&](std::size_t idx) -> pp::FieldSessionStepResult {
        pp::FieldSessionInput rel{};
        rel.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
        session.step(rel, 0.05f, flatGround);

        const pp::Bounds b = session.animals()[idx].worldBounds;
        const pp::Point c{0.5f * (b.min.x + b.max.x), 0.5f * (b.min.y + b.max.y), 0.5f * (b.min.z + b.max.z)};
        pp::FieldSessionInput fire = rel;
        fire.player.aimDirection = unitDirectionTo(fire.player.eyePosition, c);
        fire.weapon.fireHeld = true;
        return session.step(fire, 0.05f, flatGround);
    };

    // Sedate animal 0 -> Required SedatedOnly credited (1/1).
    const auto rSed = shootIndex(0u);
    FS_REQUIRE(rSed.objectiveEvent.disposition == pp::TargetEventDisposition::Accepted);
    FS_REQUIRE(session.summary().objectives[0].currentCount == 1u);
    FS_REQUIRE(session.summary().objectives[1].currentCount == 0u);

    // Swap to lethal rifle and kill the already-sedated animal 0 -> EscalatedToDefeated!
    FS_REQUIRE(session.setWeapon(makeRifleConfig(120.0f)));
    const auto rEsc = shootIndex(0u);
    FS_REQUIRE(rEsc.objectiveEventSubmitted);
    FS_REQUIRE(rEsc.objectiveEvent.disposition == pp::TargetEventDisposition::EscalatedToDefeated);
    FS_REQUIRE(rEsc.objectiveEvent.revokedObjectiveIndices.size() == 1u);
    FS_REQUIRE(rEsc.objectiveEvent.revokedObjectiveIndices[0] == 0u);
    FS_REQUIRE(session.summary().objectives[0].currentCount == 0u); // Revoked!
    FS_REQUIRE(session.summary().objectives[1].currentCount == 1u); // Optional DefeatedOnly credited!
    FS_REQUIRE(session.summary().uniqueTargetsTaken == 1u);         // No duplicate target count!

    // Swap back to tranq, sedate animal 1, then extract -> full required + optional rewards!
    FS_REQUIRE(session.setWeapon(makeTranqConfig(100.0f)));
    const auto rSed2 = shootIndex(1u);
    FS_REQUIRE(rSed2.objectiveEvent.disposition == pp::TargetEventDisposition::Accepted);
    FS_REQUIRE(session.completeExtraction(false));

    const pp::HuntSummary sum = session.summary();
    FS_REQUIRE(sum.status == pp::MissionStatus::Succeeded);
    FS_REQUIRE(sum.uniqueTargetsTaken == 2u);
    FS_REQUIRE(sum.defeatedCount == 1u);
    FS_REQUIRE(sum.sedatedCount == 1u);
    FS_REQUIRE(sum.earnedReward == 550);
}

// 4. Failed mission scenarios: ProhibitedTarget, WrongOutcome, HunterDowned, TimeExpired,
//    TargetsExhausted, Incomplete Extraction, and Abort.
void testFailedMissionScenarios() {
    // 4a. Prohibited target taken -> MissionFailureReason::ProhibitedTarget.
    {
        pp::FieldSessionConfig cfg{};
        cfg.mission.missionId = "fail_prohibited";
        pp::FieldObjectiveSpec req{};
        req.id = "req_raptor";
        req.role = pp::ObjectiveRole::Required;
        req.filter.speciesTag = "Utahraptor";
        req.targetCount = 1u;
        pp::FieldObjectiveSpec ban{};
        ban.id = "no_gastonia";
        ban.role = pp::ObjectiveRole::Prohibited;
        ban.filter.speciesTag = "Gastonia";
        ban.targetCount = 1u;
        cfg.mission.objectives = {req, ban};
        cfg.weapon = makeRifleConfig(150.0f);

        pp::FieldAnimalSpawn banned{};
        banned.actorId = 501u;
        banned.identity.speciesTag = "Gastonia";
        banned.position = pp::Point{0.0f, 0.0f, 12.0f};
        banned.species = makePreySpecies(40u);

        pp::FieldSession session(cfg, {banned});
        session.placeAnimals(flatGround);
        const pp::Bounds b = session.animals()[0].worldBounds;
        pp::FieldSessionInput in{};
        in.player.eyePosition = pp::Point{0.0f, 1.0f, 0.0f};
        in.player.aimDirection = unitDirectionTo(
            in.player.eyePosition,
            pp::Point{0.5f * (b.min.x + b.max.x), 0.5f * (b.min.y + b.max.y), 0.5f * (b.min.z + b.max.z)});
        in.weapon.fireHeld = true;

        const auto r = session.step(in, 0.05f, flatGround);
        FS_REQUIRE(r.missionStatus == pp::MissionStatus::Failed);
        FS_REQUIRE(r.missionFailureReason == pp::MissionFailureReason::ProhibitedTarget);
        FS_REQUIRE(session.summary().violationCount == 1u);
    }

    // 4b. Wrong outcome (lethal kill on SedatedOnly with failOnWrongOutcome=true).
    {
        pp::FieldSessionConfig cfg{};
        cfg.mission.missionId = "fail_wrong_outcome";
        pp::FieldObjectiveSpec req{};
        req.id = "alive_only";
        req.role = pp::ObjectiveRole::Required;
        req.filter.speciesTag = "Troodon";
        req.outcomeReq = pp::ObjectiveOutcomeReq::SedatedOnly;
        req.failOnWrongOutcome = true;
        req.targetCount = 1u;
        cfg.mission.objectives = {req};
        cfg.weapon = makeRifleConfig(150.0f);

        pp::FieldAnimalSpawn a{};
        a.actorId = 502u;
        a.identity.speciesTag = "Troodon";
        a.position = pp::Point{0.0f, 0.0f, 12.0f};
        a.species = makePreySpecies(41u);

        pp::FieldSession session(cfg, {a});
        session.placeAnimals(flatGround);
        const pp::Bounds b = session.animals()[0].worldBounds;
        pp::FieldSessionInput in{};
        in.player.eyePosition = pp::Point{0.0f, 1.0f, 0.0f};
        in.player.aimDirection = unitDirectionTo(
            in.player.eyePosition,
            pp::Point{0.5f * (b.min.x + b.max.x), 0.5f * (b.min.y + b.max.y), 0.5f * (b.min.z + b.max.z)});
        in.weapon.fireHeld = true;

        const auto r = session.step(in, 0.05f, flatGround);
        FS_REQUIRE(r.missionStatus == pp::MissionStatus::Failed);
        FS_REQUIRE(r.missionFailureReason == pp::MissionFailureReason::WrongOutcome);
    }

    // 4c. Aggressive predator charges and downs hunter -> MissionFailureReason::HunterDowned.
    {
        pp::FieldSessionConfig cfg{};
        cfg.mission.missionId = "fail_hunter_downed";
        pp::FieldObjectiveSpec req{};
        req.id = "survive_and_defeat";
        req.role = pp::ObjectiveRole::Required;
        req.filter.speciesTag = "TRex";
        req.targetCount = 1u;
        cfg.mission.objectives = {req};
        cfg.weapon = makeRifleConfig(10.0f);
        cfg.player.maxHealth = 70.0f;
        cfg.player.chargeContactDamage = 40.0f;
        cfg.player.chargeDamageCooldownSeconds = 0.1f;

        pp::FieldAnimalSpawn pred{};
        pred.actorId = 503u;
        pred.identity.speciesTag = "TRex";
        pred.position = pp::Point{0.0f, 0.0f, 10.0f};
        pred.yawRadians = 3.14159265f; // Facing player at origin
        pred.species = makePredatorSpecies(50u);

        pp::FieldSession session(cfg, {pred});
        session.placeAnimals(flatGround);

        pp::FieldSessionInput stand{};
        stand.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
        stand.player.eyePosition = pp::Point{0.0f, 1.7f, 0.0f};
        stand.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};

        bool sawCharge = false;
        bool sawContact = false;
        bool downed = false;
        for (int tick = 0; tick < 80; ++tick) {
            const auto r = session.step(stand, 0.05f, flatGround);
            if (!r.animalSteps.empty() &&
                r.animalSteps[0].newBehavior == pp::WildlifeBehaviorState::Charge) {
                sawCharge = true;
            }
            if (r.anyChargeContact) {
                sawContact = true;
            }
            if (r.playerDownedThisTick) {
                downed = true;
                FS_REQUIRE(r.missionStatus == pp::MissionStatus::Failed);
                FS_REQUIRE(r.missionFailureReason == pp::MissionFailureReason::HunterDowned);
                break;
            }
        }
        FS_REQUIRE(sawCharge);
        FS_REQUIRE(sawContact);
        FS_REQUIRE(downed);
        FS_REQUIRE(session.player().downed);
        FS_REQUIRE_NEAR(session.player().health, 0.0, 1e-6);
        FS_REQUIRE(session.player().chargeHitsTaken == 2u);
        FS_REQUIRE(session.summary().status == pp::MissionStatus::Failed);
        FS_REQUIRE(session.summary().failureReason == pp::MissionFailureReason::HunterDowned);

        // Frozen on subsequent ticks after failure.
        const auto after = session.step(stand, 0.05f, flatGround);
        FS_REQUIRE(after.simulationFrozen);
    }

    // 4d. Time limit expiration -> MissionFailureReason::TimeExpired.
    {
        pp::FieldSessionConfig cfg{};
        cfg.mission.missionId = "fail_timeout";
        cfg.mission.missionTimeLimitSeconds = 0.25;
        pp::FieldObjectiveSpec req{};
        req.id = "req_1";
        req.role = pp::ObjectiveRole::Required;
        req.targetCount = 1u;
        cfg.mission.objectives = {req};
        cfg.weapon = makeRifleConfig(50.0f);

        pp::FieldSession session(cfg, {});
        pp::FieldSessionInput idle{};
        FS_REQUIRE(session.step(idle, 0.1f, flatGround).missionActive);
        FS_REQUIRE(session.step(idle, 0.1f, flatGround).missionActive);
        const auto rExp = session.step(idle, 0.1f, flatGround);
        FS_REQUIRE(rExp.missionTimeExpired);
        FS_REQUIRE(rExp.missionStatus == pp::MissionStatus::Failed);
        FS_REQUIRE(rExp.missionFailureReason == pp::MissionFailureReason::TimeExpired);
    }

    // 4e. TargetsExhausted (opt-in), incomplete extraction failure, and explicit abort.
    {
        pp::FieldSessionConfig cfg{};
        cfg.mission.missionId = "fail_exhausted";
        cfg.mission.deduplicationMode = pp::DeduplicationMode::OncePerActor;
        cfg.failOnTargetsExhausted = true;
        pp::FieldObjectiveSpec req{};
        req.id = "defeat_one";
        req.role = pp::ObjectiveRole::Required;
        req.filter.speciesTag = "Utahraptor";
        req.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
        req.failOnWrongOutcome = false;
        req.targetCount = 1u;
        cfg.mission.objectives = {req};
        cfg.weapon = makeTranqConfig(100.0f);

        pp::FieldAnimalSpawn sole{};
        sole.actorId = 504u;
        sole.identity.speciesTag = "Utahraptor";
        sole.position = pp::Point{0.0f, 0.0f, 10.0f};
        sole.species = makePreySpecies(42u);

        pp::FieldSession session(cfg, {sole});
        session.placeAnimals(flatGround);
        const pp::Bounds b = session.animals()[0].worldBounds;
        pp::FieldSessionInput in{};
        in.player.eyePosition = pp::Point{0.0f, 1.0f, 0.0f};
        in.player.aimDirection = unitDirectionTo(
            in.player.eyePosition,
            pp::Point{0.5f * (b.min.x + b.max.x), 0.5f * (b.min.y + b.max.y), 0.5f * (b.min.z + b.max.z)});
        in.weapon.fireHeld = true;

        // Under OncePerActor, sedating the sole raptor leaves 0 eligible animals for DefeatedOnly.
        const auto r = session.step(in, 0.05f, flatGround);
        FS_REQUIRE(r.missionStatus == pp::MissionStatus::Failed);
        FS_REQUIRE(r.missionFailureReason == pp::MissionFailureReason::TargetsExhausted);

        // Reset and test incomplete extraction failure.
        session.reset();
        pp::FieldSessionInput ext{};
        ext.requestExtract = true;
        ext.failExtractIfIncomplete = true;
        const auto rExt = session.step(ext, 0.05f, flatGround);
        FS_REQUIRE(rExt.missionStatus == pp::MissionStatus::Failed);
        FS_REQUIRE(rExt.missionFailureReason == pp::MissionFailureReason::Aborted);

        // Reset and test explicit abort.
        session.reset();
        pp::FieldSessionInput ab{};
        ab.requestAbort = true;
        const auto rAb = session.step(ab, 0.05f, flatGround);
        FS_REQUIRE(rAb.missionStatus == pp::MissionStatus::Failed);
        FS_REQUIRE(rAb.missionFailureReason == pp::MissionFailureReason::Aborted);
    }
}

// 5. World occlusion blocks shot while gunshot alerts wildlife; stealth crouch vs sprint noise;
//    invalid ray fail-closed without consuming ammo.
void testOcclusionGunshotImpulseStealthAndWeaponGates() {
    pp::FieldSessionConfig cfg{};
    cfg.mission.missionId = "stealth_01";
    pp::FieldObjectiveSpec req{};
    req.id = "req_1";
    req.role = pp::ObjectiveRole::Required;
    req.targetCount = 1u;
    cfg.mission.objectives = {req};
    cfg.weapon = makeRifleConfig(100.0f);
    cfg.weapon.magazineCapacity = 2u;
    cfg.weapon.initialReserveAmmo = 2u;
    cfg.weapon.reloadDurationSeconds = 0.2f;
    cfg.player.gunshotImpulseNoise = 2.0f; // Audible up to 40 units (hearingRange 20 * 2)

    pp::FieldAnimalSpawn prey{};
    prey.actorId = 601u;
    prey.identity.speciesTag = "Utahraptor";
    prey.position = pp::Point{0.0f, 0.0f, 20.0f};
    prey.yawRadians = 0.0f; // Facing away from player
    prey.species = makePreySpecies(60u);
    prey.species.hearingRange = 20.0f;

    pp::FieldSession session(cfg, {prey});
    session.placeAnimals(flatGround);

    // Invalid zero aimDirection fails closed: no ammo spent, no gunshot impulse emitted.
    pp::FieldSessionInput badRay{};
    badRay.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
    badRay.player.aimDirection = pp::Point{0.0f, 0.0f, 0.0f};
    badRay.weapon.fireHeld = true;
    const auto rBad = session.step(badRay, 0.05f, flatGround);
    FS_REQUIRE(!rBad.weapon.fired);
    FS_REQUIRE(rBad.weapon.blockReason == pp::FieldWeaponBlockReason::InvalidRay);
    FS_REQUIRE(session.weaponState().ammoInMagazine == 2u);
    FS_REQUIRE(!rBad.animalSteps[0].wildlife.heardImpulse);

    // Release trigger.
    badRay.weapon.fireHeld = false;
    session.step(badRay, 0.05f, flatGround);

    // Fire with a world occluder wall at distance 10 (animal is at distance 20).
    // Shot must hit World (animal unharmed), consume 1 round, AND gunshot impulse alerts animal!
    auto wallAt10 = [](pp::Point /*o*/, pp::Point /*d*/, float maxDist) noexcept -> pp::WorldOcclusionHit {
        if (maxDist >= 10.0f) {
            return pp::WorldOcclusionHit{true, 10.0f, pp::Point{0.0f, 0.0f, -1.0f}};
        }
        return pp::WorldOcclusionHit{};
    };
    auto blockedSight = [](pp::Point /*a*/, pp::Point /*b*/) noexcept -> bool { return false; };

    const pp::Bounds b = session.animals()[0].worldBounds;
    pp::FieldSessionInput occFire{};
    occFire.player.eyePosition = pp::Point{0.0f, 1.0f, 0.0f};
    occFire.player.aimDirection = unitDirectionTo(
        occFire.player.eyePosition,
        pp::Point{0.5f * (b.min.x + b.max.x), 0.5f * (b.min.y + b.max.y), 0.5f * (b.min.z + b.max.z)});
    occFire.weapon.fireHeld = true;

    const auto rOcc = session.step(occFire, 0.05f, flatGround, wallAt10, blockedSight);
    FS_REQUIRE(rOcc.weapon.fired);
    FS_REQUIRE(rOcc.weapon.shot.trace.hitKind == pp::ShotHitKind::World);
    FS_REQUIRE(rOcc.weapon.shot.trace.occludedByWorld);
    FS_REQUIRE(!rOcc.shotHitAnimal);
    FS_REQUIRE(session.weaponState().ammoInMagazine == 1u);
    FS_REQUIRE_NEAR(session.animals()[0].agent.vitals.health, 100.0, 1e-5);
    FS_REQUIRE(!rOcc.animalSteps[0].wildlife.sawPlayer);
    FS_REQUIRE(rOcc.animalSteps[0].wildlife.heardImpulse);
    FS_REQUIRE(session.animals()[0].agent.awareness > 0.0f);

    // Verify sprint moving noise exceeds crouch moving noise via derived player velocity.
    session.reset();
    session.placeAnimals(flatGround);
    pp::FieldSessionInput crouchMove{};
    crouchMove.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
    crouchMove.player.eyePosition = pp::Point{0.0f, 1.0f, 0.0f};
    crouchMove.player.stance = pp::GroundStance::Crouching;
    session.step(crouchMove, 0.05f, flatGround, pp::FieldNoWorldOcclusion{}, blockedSight);
    crouchMove.player.footPosition = pp::Point{0.0f, 0.0f, 0.25f};
    crouchMove.player.eyePosition = pp::Point{0.0f, 1.0f, 0.25f};
    session.step(crouchMove, 0.05f, flatGround, pp::FieldNoWorldOcclusion{}, blockedSight);
    const float crouchNoise = session.player().noiseLevel;
    const float crouchVis = session.player().visibility;

    pp::FieldSessionInput sprintMove{};
    sprintMove.player.footPosition = pp::Point{0.0f, 0.0f, 0.85f};
    sprintMove.player.eyePosition = pp::Point{0.0f, 1.7f, 0.85f};
    sprintMove.player.stance = pp::GroundStance::Sprinting;
    session.step(sprintMove, 0.05f, flatGround, pp::FieldNoWorldOcclusion{}, blockedSight);
    FS_REQUIRE(session.player().noiseLevel > crouchNoise);
    FS_REQUIRE(session.player().visibility > crouchVis);
}

// 6. Bit-for-bit determinism across independent runs & reset(), plus fail-closed validation.
void testDeterminismResetAndValidation() {
    pp::FieldSessionConfig cfg{};
    cfg.mission.missionId = "det_01";
    pp::FieldObjectiveSpec req{};
    req.id = "req_1";
    req.role = pp::ObjectiveRole::Required;
    req.filter.speciesTag = "Utahraptor";
    req.targetCount = 1u;
    req.reward = 250;
    cfg.mission.objectives = {req};
    cfg.weapon = makeRifleConfig(50.0f);
    cfg.weapon.fireIntervalSeconds = 0.0f;

    pp::FieldAnimalSpawn a{};
    a.actorId = pp::kInvalidActorId; // Auto-assigned deterministic ActorId
    a.identity.speciesTag = "Utahraptor";
    a.position = pp::Point{2.0f, 0.0f, 16.0f};
    a.rngSeed = 123456789ull;
    a.species = makePreySpecies(70u);

    auto runTrace = [](pp::FieldSession& s) {
        s.placeAnimals(flatGround);
        for (int t = 0; t < 15; ++t) {
            pp::FieldSessionInput in{};
            in.player.footPosition = pp::Point{0.0f, 0.0f, static_cast<float>(t) * 0.2f};
            in.player.eyePosition = pp::Point{0.0f, 1.6f, static_cast<float>(t) * 0.2f};
            const pp::Bounds b = s.animals()[0].worldBounds;
            const pp::Point c{
                0.5f * (b.min.x + b.max.x),
                0.5f * (b.min.y + b.max.y),
                0.5f * (b.min.z + b.max.z),
            };
            in.player.aimDirection = unitDirectionTo(in.player.eyePosition, c);
            in.weapon.aimHeld = (t >= 3);
            in.weapon.fireHeld = (t == 5 || t == 10);
            s.step(in, 0.08f, flatGround);
        }
    };

    pp::FieldSession s1(cfg, {a});
    pp::FieldSession s2(cfg, {a});
    FS_REQUIRE(s1.isValid() && s2.isValid());
    FS_REQUIRE(s1.animals()[0].agent.id == s2.animals()[0].agent.id);
    FS_REQUIRE(s1.animals()[0].agent.id != cfg.player.actorId);

    runTrace(s1);
    runTrace(s2);

    const auto& an1 = s1.animals()[0].agent;
    const auto& an2 = s2.animals()[0].agent;
    FS_REQUIRE(an1.position.x == an2.position.x &&
               an1.position.y == an2.position.y &&
               an1.position.z == an2.position.z);
    FS_REQUIRE(an1.yaw == an2.yaw);
    FS_REQUIRE(an1.awareness == an2.awareness);
    FS_REQUIRE(an1.vitals.health == an2.vitals.health);
    FS_REQUIRE(an1.behavior == an2.behavior);
    FS_REQUIRE(s1.weaponState().ammoInMagazine == s2.weaponState().ammoInMagazine);
    FS_REQUIRE(s1.summary().status == s2.summary().status);
    FS_REQUIRE(s1.summary().earnedReward == s2.summary().earnedReward);

    // Reset s1 and replay -> must match s2 identically!
    s1.reset();
    runTrace(s1);
    FS_REQUIRE(s1.animals()[0].agent.position.x == an2.position.x);
    FS_REQUIRE(s1.animals()[0].agent.position.z == an2.position.z);
    FS_REQUIRE(s1.animals()[0].agent.vitals.health == an2.vitals.health);
    FS_REQUIRE(s1.summary().status == s2.summary().status);

    // Validation & fail-closed checks:
    // 1. Duplicate ActorId & player ActorId collision rejected.
    pp::FieldAnimalSpawn dup1 = a;
    dup1.actorId = 700u;
    pp::FieldAnimalSpawn dup2 = a;
    dup2.actorId = 700u;
    pp::FieldAnimalSpawn playerCol = a;
    playerCol.actorId = cfg.player.actorId;
    pp::FieldSession sDup(cfg, {dup1, dup2, playerCol});
    FS_REQUIRE(!sDup.isValid());
    FS_REQUIRE(sDup.rejectedInitialSpawns() == 2u);
    FS_REQUIRE(sDup.animals().size() == 1u);

    // 2. Invalid mission config fails closed with InvalidMission.
    pp::FieldSessionConfig badMissionCfg = cfg;
    badMissionCfg.mission.objectives.clear();
    pp::FieldSession sBadMission(badMissionCfg, {});
    FS_REQUIRE(!sBadMission.isValid());
    FS_REQUIRE(sBadMission.missionStatus() == pp::MissionStatus::Failed);
    FS_REQUIRE(sBadMission.missionFailureReason() == pp::MissionFailureReason::InvalidMission);

    // 3. NaN dt and NaN player coordinates sanitize cleanly without poisoning state.
    s2.reset();
    s2.placeAnimals(flatGround);
    pp::FieldSessionInput nanIn{};
    nanIn.player.footPosition = pp::Point{
        std::numeric_limits<float>::quiet_NaN(),
        0.0f,
        std::numeric_limits<float>::infinity(),
    };
    nanIn.player.eyePosition = nanIn.player.footPosition;
    const auto rNan = s2.step(nanIn, std::numeric_limits<float>::quiet_NaN(), flatGround);
    FS_REQUIRE(std::isfinite(rNan.clampedDtSeconds) && rNan.clampedDtSeconds == 0.0f);
    FS_REQUIRE(std::isfinite(s2.player().footPosition.x));
    FS_REQUIRE(std::isfinite(s2.player().footPosition.z));
    FS_REQUIRE(std::isfinite(s2.animals()[0].agent.position.x));
}


void testFieldDeployments() {
    pp::FieldSessionConfig cfg{};
    cfg.mission.missionId = "deploy";
    cfg.mission.autoCompleteOnRequiredMet = false;
    pp::FieldObjectiveSpec obj{};
    obj.id = "take";
    obj.targetCount = 1;
    cfg.mission.objectives.push_back(obj);
    pp::FieldAnimalSpawn prey{};
    prey.position = {0,0,10};
    prey.species = makePreySpecies();
    prey.species.sightRange = prey.species.hearingRange = 0;
    prey.species.scentRange = 30;
    cfg.wildlife.windDirection = {0,0,1};
    pp::FieldSession session(cfg, {prey});
    FS_REQUIRE(session.isValid());
    session.placeAnimals(flatGround);
    pp::FieldSessionInput in{};
    in.player.aimDirection = {0,0,1};
    in.player.eyePosition = {0,1,0};
    session.step(in, .01f, flatGround);
    FS_REQUIRE(session.animals()[0].lastStep.scentSignal > 0.f);
    in.player.coverScentActive = true;
    in.baitPressed = in.minePressed = true;
    session.step(in, .01f, flatGround);
    const auto& bait = session.deployments().front();
    FS_REQUIRE(bait.active && bait.position.z >= 3 && bait.position.z <= 7);
    FS_REQUIRE(session.deployments().back().active && session.deployableEquipment().stasisMineCount == 0);
    FS_REQUIRE(session.animals()[0].lastStep.scentSignal == 0.f);
    FS_REQUIRE(session.animals()[0].agent.waypoint.z == bait.position.z);
    for (int i = 0; i < 3; ++i) session.step(in, .01f, flatGround);
    FS_REQUIRE(session.deployableEquipment().dinoBaitCount == 0);
    in.baitPressed = in.minePressed = false;
    for (int i = 0; i < 49; ++i) session.step(in, .1f, flatGround);
    FS_REQUIRE(session.deployments().back().active);
    session.step(in, .1f, flatGround);
    FS_REQUIRE(!session.deployments().back().active);
    FS_REQUIRE(session.animals()[0].agent.vitals.stunRemainingSeconds > 0.f);
    session.reset();
    FS_REQUIRE(!session.deployments().front().active && session.deployableEquipment().stasisMineCount == 1);
}

void testDec22ClaimAndSpawnPortalLoop() {
    pp::FieldSessionConfig cfg{};
    cfg.requireClaimAndExtract = true;
    cfg.inspectRangeMeters = 8.0f;
    cfg.hasSpawnPortalPosition = true;
    cfg.spawnPortalPosition = pp::Point{0.0f, 0.0f, 0.0f};
    cfg.mission.missionId = "dec22_loop";
    cfg.mission.missionName = "Dec22 Portal Loop";
    cfg.mission.autoCompleteOnRequiredMet = true; // adapter default must not bypass the portal
    cfg.mission.deduplicationMode = pp::DeduplicationMode::OncePerActor;

    pp::FieldObjectiveSpec obj{};
    obj.id = "tranq_iguanodon";
    obj.role = pp::ObjectiveRole::Required;
    obj.filter.speciesTag = "Iguanodon";
    obj.outcomeReq = pp::ObjectiveOutcomeReq::SedatedOnly;
    obj.targetCount = 1u;
    obj.reward = 500;
    cfg.mission.objectives.push_back(obj);

    cfg.weapon = makeTranqConfig(100.0f);
    cfg.weapon.fireIntervalSeconds = 0.0f;

    pp::FieldAnimalSpawn a1{};
    a1.actorId = 501u;
    a1.identity.speciesTag = "Iguanodon";
    a1.identity.weight = 4200.0f;
    a1.identity.sex = pp::TargetSex::Female;
    a1.position = pp::Point{0.0f, 0.0f, 20.0f};
    a1.species = makePreySpecies(20u);
    a1.species.sleepDurationSeconds = 30.0f;
    a1.species.canFlee = false;

    pp::FieldSession session(cfg, {a1});
    FS_REQUIRE(session.isValid());
    session.placeAnimals(flatGround);

    // 1. Tranq animal from spawn portal (0,0,0) -> MUST NOT auto-end mission
    const pp::Bounds b = session.animals()[0].worldBounds;
    const pp::Point center{
        0.5f * (b.min.x + b.max.x),
        0.5f * (b.min.y + b.max.y),
        0.5f * (b.min.z + b.max.z),
    };
    pp::FieldSessionInput in{};
    in.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
    in.player.aimDirection = unitDirectionTo(in.player.eyePosition, center);
    in.weapon.fireHeld = true;
    const auto rShot = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rShot.shotHitAnimal && rShot.wildlifeShotImpact.vital.transitionedToAsleep);
    FS_REQUIRE(rShot.missionStatus == pp::MissionStatus::Active);
    FS_REQUIRE(!rShot.extractionReady);

    // 2. Walk up to downed animal -> inspect stats shown, mission STILL Active
    in.weapon.fireHeld = false;
    in.player.footPosition = pp::Point{0.0f, 0.0f, 18.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 18.0f};
    const auto rInspect = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rInspect.inspectingDownedAnimal && rInspect.inspectedWasTranq);
    FS_REQUIRE(rInspect.inspectedSpecies == "Iguanodon");
    FS_REQUIRE(rInspect.inspectedSex == pp::TargetSex::Female && rInspect.inspectedReward == 500);
    FS_REQUIRE(rInspect.inspectedWeightLbs == 4200.0f);
    FS_REQUIRE(rInspect.missionStatus == pp::MissionStatus::Active);

    // 3. Press confirmClaimPressed -> animal claimed & portaled away, extractionReady, mission STILL Active
    in.confirmClaimPressed = true;
    const auto rClaim = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rClaim.animalClaimedThisTick && rClaim.extractionReady);
    FS_REQUIRE(rClaim.missionStatus == pp::MissionStatus::Active);
    FS_REQUIRE(session.animals()[0].portaledAway);
    FS_REQUIRE(!session.buildShotTargets()[0].active);
    FS_REQUIRE(!session.completeExtraction());

    // STimePortal uses strict thresholds, including vertical distance.
    in.confirmClaimPressed = false;
    in.player.footPosition = pp::Point{0.0f, 0.0f, 20.0f};
    FS_REQUIRE(!session.step(in, 0.05f, flatGround).showPortalPrompt);
    in.player.footPosition = pp::Point{0.0f, 0.0f, 4.0f};
    const auto edge = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(edge.showPortalPrompt && !edge.extractedAtSpawnPortal);
    in.player.footPosition = pp::Point{0.0f, 5.0f, 1.0f};
    FS_REQUIRE(!session.step(in, 0.05f, flatGround).extractedAtSpawnPortal);

    // 4. Return to starting spawn portal at (0,0,0) -> mission completes!
    in.player.footPosition = pp::Point{0.0f, 0.0f, 1.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 1.0f};
    const auto rExtract = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rExtract.extractedAtSpawnPortal);
    FS_REQUIRE(rExtract.missionStatus == pp::MissionStatus::Succeeded);
}

void testTranqOverdoseUpdatesClaimOutcomeToDefeated() {
    pp::FieldSessionConfig cfg{};
    cfg.requireClaimAndExtract = true;
    cfg.inspectRangeMeters = 8.0f;
    cfg.hasSpawnPortalPosition = true;
    cfg.spawnPortalPosition = pp::Point{0.0f, 0.0f, 0.0f};
    cfg.mission.missionId = "overdose_claim";
    cfg.mission.missionName = "Tranq Overdose Claim Parity";
    cfg.mission.deduplicationMode = pp::DeduplicationMode::OncePerActor;

    pp::FieldObjectiveSpec obj{};
    obj.id = "tranq_only";
    obj.role = pp::ObjectiveRole::Required;
    obj.filter.speciesTag = "Gastonia";
    obj.outcomeReq = pp::ObjectiveOutcomeReq::SedatedOnly;
    obj.targetCount = 1u;
    obj.reward = 500;
    cfg.mission.objectives.push_back(obj);

    cfg.weapon = makeTranqConfig(300.0f);
    cfg.weapon.fireIntervalSeconds = 0.0f;

    pp::FieldAnimalSpawn a1{};
    a1.actorId = 601u;
    a1.identity.speciesTag = "Gastonia";
    a1.identity.weight = 2000.0f;
    a1.identity.sex = pp::TargetSex::Male;
    a1.position = pp::Point{0.0f, 0.0f, 20.0f};
    a1.species = makePreySpecies(21u);
    a1.species.maxHealth = 200.0f;
    a1.species.sleepThreshold = 150.0f;
    a1.species.sleepDurationSeconds = 180.0f;
    a1.species.tranqAbsorptionRatePerSec = 76.0f;
    a1.species.tranqScaleDivisor = 1.0f;
    a1.species.canFlee = false;

    pp::FieldSession session(cfg, {a1});
    FS_REQUIRE(session.isValid());
    session.placeAnimals(flatGround);

    const pp::Bounds b = session.animals()[0].worldBounds;
    const pp::Point center{
        0.5f * (b.min.x + b.max.x),
        0.5f * (b.min.y + b.max.y),
        0.5f * (b.min.z + b.max.z),
    };
    pp::FieldSessionInput in{};
    in.player.footPosition = pp::Point{0.0f, 0.0f, 18.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 18.0f};
    in.player.aimDirection = unitDirectionTo(in.player.eyePosition, center);

    // Fire 2 darts (600 pts > 150 sleep + 200 HP) -> sleeps first, then dies of overdose.
    in.weapon.fireHeld = true;
    FS_REQUIRE(session.step(in, 0.05f, flatGround).shotHitAnimal);
    in.weapon.fireHeld = false;
    (void)session.step(in, 0.05f, flatGround);
    in.weapon.fireHeld = true;
    FS_REQUIRE(session.step(in, 0.05f, flatGround).shotHitAnimal);
    in.weapon.fireHeld = false;

    bool sawSedatedInspect = false;
    bool sawDefeatedInspect = false;
    for (int i = 0; i < 160; ++i) {
        const auto step = session.step(in, 0.05f, flatGround);
        if (step.inspectingDownedAnimal && step.inspectedWasTranq) {
            sawSedatedInspect = true;
            FS_REQUIRE(step.inspectedReward == 500);
        }
        if (session.animals()[0].agent.vitals.status == pp::ActorVitalStatus::Defeated) {
            FS_REQUIRE(step.inspectingDownedAnimal);
            FS_REQUIRE(!step.inspectedWasTranq);
            FS_REQUIRE(step.inspectedReward == 0);
            sawDefeatedInspect = true;
            break;
        }
    }
    FS_REQUIRE(sawSedatedInspect);
    FS_REQUIRE(sawDefeatedInspect);
    FS_REQUIRE(session.animals()[0].pendingOutcome == pp::TargetOutcome::Defeated);
}

void testPermanentTranqRemainsClaimable() {
    pp::FieldSessionConfig cfg{};
    cfg.permanentTranqSleep = true;
    cfg.requireClaimAndExtract = true;
    cfg.inspectRangeMeters = 8.0f;
    cfg.hasSpawnPortalPosition = true;
    cfg.spawnPortalPosition = pp::Point{0.0f, 0.0f, 0.0f};
    cfg.mission.missionId = "dec22_loop";
    cfg.mission.missionName = "Dec22 Portal Loop";
    cfg.mission.autoCompleteOnRequiredMet = true; // adapter default must not bypass the portal
    cfg.mission.deduplicationMode = pp::DeduplicationMode::OncePerActor;

    pp::FieldObjectiveSpec obj{};
    obj.id = "tranq_iguanodon";
    obj.role = pp::ObjectiveRole::Required;
    obj.filter.speciesTag = "Iguanodon";
    obj.outcomeReq = pp::ObjectiveOutcomeReq::SedatedOnly;
    obj.targetCount = 1u;
    obj.reward = 500;
    cfg.mission.objectives.push_back(obj);

    cfg.weapon = makeTranqConfig(100.0f);
    cfg.weapon.fireIntervalSeconds = 0.0f;

    pp::FieldAnimalSpawn a1{};
    a1.actorId = 501u;
    a1.identity.speciesTag = "Iguanodon";
    a1.identity.weight = 4200.0f;
    a1.identity.sex = pp::TargetSex::Female;
    a1.position = pp::Point{0.0f, 0.0f, 20.0f};
    a1.species = makePreySpecies(20u);
    a1.species.sleepDurationSeconds = 30.0f;
    a1.species.canFlee = false;

    pp::FieldSession session(cfg, {a1});
    FS_REQUIRE(session.isValid());
    session.placeAnimals(flatGround);

    // 1. Tranq animal from spawn portal (0,0,0) -> MUST NOT auto-end mission
    const pp::Bounds b = session.animals()[0].worldBounds;
    const pp::Point center{
        0.5f * (b.min.x + b.max.x),
        0.5f * (b.min.y + b.max.y),
        0.5f * (b.min.z + b.max.z),
    };
    pp::FieldSessionInput in{};
    in.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
    in.player.aimDirection = unitDirectionTo(in.player.eyePosition, center);
    in.weapon.fireHeld = true;
    const auto rShot = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rShot.shotHitAnimal && rShot.wildlifeShotImpact.vital.transitionedToAsleep);
    FS_REQUIRE(rShot.missionStatus == pp::MissionStatus::Active);
    FS_REQUIRE(!rShot.extractionReady);

    // Advance 10 simulated minutes with the hunter standing beside the sleeping dinosaur.
    in.weapon.fireHeld = false;
    in.player.footPosition = pp::Point{0.0f, 0.0f, 18.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 18.0f};
    in.player.hasNoiseOverride = true;
    in.player.noiseOverride = 1.0f;
    for (int i = 0; i < 6000; ++i) {
        (void)session.step(in, 0.1f, flatGround);
        if (session.animals()[0].agent.vitals.status != pp::ActorVitalStatus::Asleep) break;
    }
    FS_REQUIRE(session.isActive());
    FS_REQUIRE(session.elapsedSeconds() >= 599.0);
    auto& animal = session.mutableAnimals()[0];
    FS_REQUIRE(animal.agent.vitals.status == pp::ActorVitalStatus::Asleep);
    (void)pp::applyWildlifeShot(animal.agent, pp::makeDamageShotPayload(10.0f, true), animal.species);
    (void)session.step(in, 0.1f, flatGround);
    FS_REQUIRE(animal.agent.vitals.status == pp::ActorVitalStatus::Asleep);
    FS_REQUIRE(animal.awaitingClaim && !animal.claimed && !animal.portaledAway);
    FS_REQUIRE(animal.pendingOutcome == pp::TargetOutcome::Sedated);

    // 2. Walk up to downed animal -> inspect stats shown, mission STILL Active
    in.weapon.fireHeld = false;
    in.player.footPosition = pp::Point{0.0f, 0.0f, 18.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 18.0f};
    const auto rInspect = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rInspect.inspectingDownedAnimal && rInspect.inspectedWasTranq);
    FS_REQUIRE(rInspect.inspectedSpecies == "Iguanodon");
    FS_REQUIRE(rInspect.inspectedSex == pp::TargetSex::Female && rInspect.inspectedReward == 500);
    FS_REQUIRE(rInspect.inspectedWeightLbs == 4200.0f);
    FS_REQUIRE(rInspect.missionStatus == pp::MissionStatus::Active);

    // 3. Press confirmClaimPressed -> animal claimed & portaled away, extractionReady, mission STILL Active
    in.confirmClaimPressed = true;
    const auto rClaim = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rClaim.animalClaimedThisTick && rClaim.extractionReady);
    FS_REQUIRE(rClaim.missionStatus == pp::MissionStatus::Active);
    FS_REQUIRE(session.animals()[0].portaledAway);
    FS_REQUIRE(!session.buildShotTargets()[0].active);
    FS_REQUIRE(!session.completeExtraction());

    // STimePortal uses strict thresholds, including vertical distance.
    in.confirmClaimPressed = false;
    in.player.footPosition = pp::Point{0.0f, 0.0f, 20.0f};
    FS_REQUIRE(!session.step(in, 0.05f, flatGround).showPortalPrompt);
    in.player.footPosition = pp::Point{0.0f, 0.0f, 4.0f};
    const auto edge = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(edge.showPortalPrompt && !edge.extractedAtSpawnPortal);
    in.player.footPosition = pp::Point{0.0f, 5.0f, 1.0f};
    FS_REQUIRE(!session.step(in, 0.05f, flatGround).extractedAtSpawnPortal);

    // 4. Return to starting spawn portal at (0,0,0) -> mission completes!
    in.player.footPosition = pp::Point{0.0f, 0.0f, 1.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 1.0f};
    const auto rExtract = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rExtract.extractedAtSpawnPortal);
    FS_REQUIRE(rExtract.missionStatus == pp::MissionStatus::Succeeded);
}

void testTimedMissionExpirationTriggersTimeExpiredFailure() {
    pp::FieldSessionConfig cfg{};
    cfg.requireClaimAndExtract = true;
    cfg.mission.missionId = "timed_expiration";
    cfg.mission.missionName = "Timed Expiration";
    cfg.mission.missionTimeLimitSeconds = 2.0;
    pp::FieldObjectiveSpec obj{};
    obj.id = "kill_sty";
    obj.role = pp::ObjectiveRole::Required;
    obj.filter.speciesTag = "Styracosaurus";
    obj.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
    obj.targetCount = 1u;
    obj.reward = 500;
    cfg.mission.objectives.push_back(obj);
    pp::FieldSession session(cfg, {});
    auto flatGround = [](float, float) { return pp::GroundSample{0.0f, true}; };
    pp::FieldSessionInput in{};
    in.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
    pp::FieldSessionStepResult r{};
    for (int i = 0; i < 60; ++i) {
        r = session.step(in, 0.05f, flatGround);
    }
    FS_REQUIRE(r.missionStatus == pp::MissionStatus::Failed);
    FS_REQUIRE(r.missionFailureReason == pp::MissionFailureReason::TimeExpired);
}

void testIncompleteSpawnPortalExitTriggersMissionFailed() {
    pp::FieldSessionConfig cfg{};
    cfg.requireClaimAndExtract = true;
    cfg.hasSpawnPortalPosition = true;
    cfg.spawnPortalPosition = pp::Point{0.0f, 0.0f, 35.0f};
    cfg.mission.missionId = "incomplete_portal_exit";
    cfg.mission.missionName = "Incomplete Portal Exit";
    pp::FieldObjectiveSpec obj{};
    obj.id = "kill_sty";
    obj.role = pp::ObjectiveRole::Required;
    obj.filter.speciesTag = "Styracosaurus";
    obj.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
    obj.targetCount = 1u;
    obj.reward = 500;
    cfg.mission.objectives.push_back(obj);
    pp::FieldSession session(cfg, {});
    auto flatGround = [](float, float) { return pp::GroundSample{0.0f, true}; };
    pp::FieldSessionInput in{};
    in.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
    const auto rSpawn = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rSpawn.missionStatus == pp::MissionStatus::Active);
    FS_REQUIRE(!rSpawn.showPortalPrompt);
    // Walk into the Time Portal (< 4 m) while mission is still incomplete -> Failed / Aborted (losedialog)
    in.player.footPosition = pp::Point{0.0f, 0.0f, 33.5f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 33.5f};
    const auto rExit = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rExit.extractedAtSpawnPortal);
    FS_REQUIRE(rExit.missionStatus == pp::MissionStatus::Failed);
    FS_REQUIRE(rExit.missionFailureReason == pp::MissionFailureReason::Aborted);
}

void testClaimFeedbackDialogsMatchOriginalExe() {
    pp::FieldSessionConfig cfg{};
    cfg.requireClaimAndExtract = true;
    cfg.mission.missionId = "claim_feedback_test";
    cfg.mission.missionName = "Claim Feedback";
    pp::FieldObjectiveSpec obj{};
    obj.id = "kill_sty";
    obj.role = pp::ObjectiveRole::Required;
    obj.filter.speciesTag = "Styracosaurus";
    obj.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
    obj.targetCount = 1u;
    obj.reward = 500;
    cfg.mission.objectives.push_back(obj);

    pp::FieldAnimalSpawn spawn{};
    spawn.identity.speciesTag = "Styracosaurus";
    spawn.species.maxHealth = 100.0f;
    spawn.position = pp::Point{0.0f, 0.0f, 3.0f};
    pp::FieldSession session(cfg, {spawn});
    auto flatGround = [](float, float) { return pp::GroundSample{0.0f, true}; };

    // 1. Far away from any dino -> screens.scr:noitemdialog
    pp::FieldSessionInput in{};
    in.player.footPosition = pp::Point{0.0f, 0.0f, -50.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, -50.0f};
    in.confirmClaimPressed = true;
    const auto rNoItem = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rNoItem.claimFeedback == pp::ClaimFeedbackKind::NoItem);

    // 2. Near alive (non-claimable) dino -> screens.scr:canttakedialog
    in.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
    in.confirmClaimPressed = true;
    const auto rCantTake = session.step(in, 0.05f, flatGround);
    FS_REQUIRE(rCantTake.claimFeedback == pp::ClaimFeedbackKind::CantTake);
}

void testLavaSurfaceDealsImmediateDamageMatchingExe() {
    pp::FieldSessionConfig cfg{};
    cfg.mission.missionId = "lava_hazard_test";
    cfg.mission.missionName = "Lava Hazard";
    pp::FieldObjectiveSpec obj{};
    obj.id = "kill_sty";
    obj.role = pp::ObjectiveRole::Required;
    obj.filter.speciesTag = "Styracosaurus";
    obj.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
    obj.targetCount = 1u;
    obj.reward = 500;
    cfg.mission.objectives.push_back(obj);
    pp::FieldSession session(cfg, {});
    auto flatGround = [](float, float) { return pp::GroundSample{0.0f, true}; };
    pp::FieldSessionInput in{};
    in.player.present = true;
    in.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
    in.player.inLava = true;
    in.player.quicksandHeightScale = 1.0f;
    const float startHp = session.player().health;
    for (int i = 0; i < 20; ++i) {
        session.step(in, 0.05f, flatGround);
    }
    FS_REQUIRE(session.player().health < startHp);
}

void testObjectiveTriggerTimeLimitTriggersTimeExpired() {
    pp::FieldSessionConfig cfg{};
    cfg.requireClaimAndExtract = true;
    cfg.mission.missionId = "Mission42";
    cfg.mission.missionName = "Lambeosaurus Trophy";
    pp::FieldObjectiveSpec obj{};
    obj.id = "trigger1";
    obj.role = pp::ObjectiveRole::Required;
    obj.filter.speciesTag = "Lambeosaurus";
    obj.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
    obj.targetCount = 1u;
    obj.timeLimitSeconds = 1.5; // Missions.sss trigger1 timeLimit path
    obj.reward = 1200;
    cfg.mission.objectives.push_back(obj);
    pp::FieldSession session(cfg, {});
    auto flatGround = [](float, float) { return pp::GroundSample{0.0f, true}; };
    pp::FieldSessionInput in{};
    in.player.present = true;
    in.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
    in.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
    pp::FieldSessionStepResult r{};
    for (int i = 0; i < 40; ++i) {
        r = session.step(in, 0.05f, flatGround);
    }
    FS_REQUIRE(r.missionStatus == pp::MissionStatus::Failed);
    FS_REQUIRE(r.missionFailureReason == pp::MissionFailureReason::TimeExpired);
}


void testEpisode1SpeciesAndWeaponsParity() {
    // Episode 1 species & weapons parity verification against Dinosaurs.sss, Projectiles.sss & PrimalPrey.exe:
    // 1. Tree-only collision filter (trees collide; bushes/ferns/grass/shrubs passable).
    // 2. Fleeing herbivore (Gastonia: HP=325, canFlee=true, canCharge=false) flees on sub-lethal hit.
    // 3. Aggressive herbivore (Styracosaurus: HP=600, canCharge=true) charges on Rifle hit (450 dmg) and dies on 2nd hit.
    // 4. Tranq Rifle (300 tranq/shot) vs TRex (TranqPoints=900, StunDelayTime): 3 darts -> slowdown -> Sedated & stays down permanently (Clint rule).
    FS_REQUIRE(pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("Tree_Oak_01"));
    FS_REQUIRE(pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("PineTree02"));
    FS_REQUIRE(!pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("Bush_Green_01"));
    FS_REQUIRE(!pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("Fern_Tall"));
    FS_REQUIRE(!pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("Grass_Tuft"));
    FS_REQUIRE(!pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("Shrub_03"));

    auto addDummyObj = [](pp::FieldSessionConfig& cfg, const char* species) {
        pp::FieldObjectiveSpec req{};
        req.id = "obj_1";
        req.label = "Hunt";
        req.role = pp::ObjectiveRole::Required;
        req.filter.speciesTag = species;
        req.outcomeReq = pp::ObjectiveOutcomeReq::Any;
        req.targetCount = 1u;
        req.reward = 500;
        cfg.mission.objectives.push_back(req);
    };

    auto makePlayerAtOrigin = []() {
        pp::GroundWalkState walk{};
        walk.x = 0.0f;
        walk.z = 0.0f;
        (void)pp::placeGroundWalk(walk, flatGround);
        return pp::makeFieldPlayerPose(walk);
    };

    // (a) Gastonia flees when shot with sub-lethal hit
    {
        pp::FieldSessionConfig cfg{};
        cfg.mission.missionId = "e1_gastonia";
        addDummyObj(cfg, "Gastonia");
        cfg.weapon = makeRifleConfig(150.0f, 0.0f);
        cfg.weapon.magazineCapacity = 5u;
        cfg.weapon.initialReserveAmmo = 15u;

        pp::FieldAnimalSpawn gast{};
        gast.actorId = 301u;
        gast.identity.speciesTag = "Gastonia";
        gast.position = pp::Point{0.0f, 0.0f, 15.0f};
        gast.species = makePreySpecies(301u);
        gast.species.maxHealth = 325.0f;
        gast.species.sleepThreshold = 250.0f;
        gast.species.canFlee = true;
        gast.species.canCharge = false;

        pp::FieldSession session(cfg, {gast});
        (void)session.placeAnimals(flatGround);

        const auto b = session.animals()[0].worldBounds;
        const pp::Point center{0.5f * (b.min.x + b.max.x), 0.5f * (b.min.y + b.max.y), 0.5f * (b.min.z + b.max.z)};
        pp::FieldSessionInput in{};
        in.player = makePlayerAtOrigin();
        in.player.aimDirection = unitDirectionTo(in.player.eyePosition, center);
        in.weapon.fireHeld = true;
        const auto r1 = session.step(in, 0.05f, flatGround);
        FS_REQUIRE(r1.weapon.fired);
        FS_REQUIRE(r1.shotHitAnimal);
        FS_REQUIRE(session.animals()[0].agent.behavior == pp::WildlifeBehaviorState::Flee);
        FS_REQUIRE(session.animals()[0].agent.vitals.health > 0.0f &&
                   session.animals()[0].agent.vitals.health < 325.0f);
    }

    // (b) Styracosaurus (HP=600, aggressive herbivore) charges on Rifle hit (450 dmg), dies on 2nd Rifle hit
    {
        pp::FieldSessionConfig cfg{};
        cfg.mission.missionId = "e1_styra";
        addDummyObj(cfg, "Styracosaurus");
        cfg.weapon = makeRifleConfig(450.0f, 0.0f);
        cfg.weapon.magazineCapacity = 5u;
        cfg.weapon.initialReserveAmmo = 15u;
        cfg.weapon.fireIntervalSeconds = 0.2f;

        pp::FieldAnimalSpawn styra{};
        styra.actorId = 302u;
        styra.identity.speciesTag = "Styracosaurus";
        styra.position = pp::Point{0.0f, 0.0f, 15.0f};
        styra.species = makePredatorSpecies(302u);
        styra.species.maxHealth = 600.0f;
        styra.species.sleepThreshold = 450.0f;

        pp::FieldSession session(cfg, {styra});
        (void)session.placeAnimals(flatGround);

        const auto aimCenter = [&]() {
            const auto b = session.animals()[0].worldBounds;
            return pp::Point{0.5f * (b.min.x + b.max.x), 0.5f * (b.min.y + b.max.y), 0.5f * (b.min.z + b.max.z)};
        };

        pp::FieldSessionInput in{};
        in.player = makePlayerAtOrigin();
        in.player.aimDirection = unitDirectionTo(in.player.eyePosition, aimCenter());
        in.weapon.fireHeld = true;
        const auto r1 = session.step(in, 0.05f, flatGround);
        FS_REQUIRE(r1.shotHitAnimal);
        FS_REQUIRE(session.animals()[0].agent.vitals.health > 0.0f);
        FS_REQUIRE(session.animals()[0].agent.behavior == pp::WildlifeBehaviorState::Charge);

        in.weapon.fireHeld = false;
        for (int i = 0; i < 6; ++i) (void)session.step(in, 0.05f, flatGround);
        in.player.aimDirection = unitDirectionTo(in.player.eyePosition, aimCenter());
        in.weapon.fireHeld = true;
        const auto r2 = session.step(in, 0.05f, flatGround);
        FS_REQUIRE(r2.shotHitAnimal);
        FS_REQUIRE(session.animals()[0].agent.vitals.status == pp::ActorVitalStatus::Defeated);
    }

    // (c) Tranq Rifle (300 tranq/shot) vs TRex (TranqPoints=900, StunDelayTime): 3 darts -> Sedated & stays down permanently
    {
        pp::FieldSessionConfig cfg{};
        cfg.mission.missionId = "e1_trex_tranq";
        addDummyObj(cfg, "TRex");
        cfg.weapon = makeTranqConfig(300.0f);
        cfg.weapon.magazineCapacity = 5u;
        cfg.weapon.initialReserveAmmo = 15u;
        cfg.weapon.fireIntervalSeconds = 0.2f;

        pp::FieldAnimalSpawn rex{};
        rex.actorId = 303u;
        rex.identity.speciesTag = "TRex";
        rex.position = pp::Point{0.0f, 0.0f, 25.0f};
        rex.species = makePredatorSpecies(303u);
        rex.species.maxHealth = 1200.0f;
        rex.species.sleepThreshold = 900.0f;
        rex.species.sleepDelaySeconds = 1.0f;
        rex.species.sleepDurationSeconds = 0.0f;
        rex.species.sleepDecayPerSecond = 0.0f;

        pp::FieldSession session(cfg, {rex});
        (void)session.placeAnimals(flatGround);

        const auto aimCenter = [&]() {
            const auto b = session.animals()[0].worldBounds;
            return pp::Point{0.5f * (b.min.x + b.max.x), 0.5f * (b.min.y + b.max.y), 0.5f * (b.min.z + b.max.z)};
        };

        pp::FieldSessionInput in{};
        in.player = makePlayerAtOrigin();
        for (int shot = 0; shot < 3; ++shot) {
            in.player.aimDirection = unitDirectionTo(in.player.eyePosition, aimCenter());
            in.weapon.fireHeld = true;
            const auto rs = session.step(in, 0.05f, flatGround);
            FS_REQUIRE(rs.shotHitAnimal);
            in.weapon.fireHeld = false;
            for (int k = 0; k < 5; ++k) (void)session.step(in, 0.05f, flatGround);
        }
        for (int k = 0; k < 40; ++k) (void)session.step(in, 0.1f, flatGround);
        FS_REQUIRE(session.animals()[0].agent.vitals.status == pp::ActorVitalStatus::Asleep);
    }
}

} // namespace

int main() {
    try {
        testWalkRuntimeAimFireMovingBoundsAndSuccess();
        testSedationNoDuplicateCreditsAndManualExtraction();
        testWeaponSwapEscalationAndOptionalBonus();
        testFailedMissionScenarios();
        testOcclusionGunshotImpulseStealthAndWeaponGates();
        testDeterminismResetAndValidation();
        testFieldDeployments();
        testDec22ClaimAndSpawnPortalLoop();
        testTimedMissionExpirationTriggersTimeExpiredFailure();
        testClaimFeedbackDialogsMatchOriginalExe();
        testLavaSurfaceDealsImmediateDamageMatchingExe();
        testObjectiveTriggerTimeLimitTriggersTimeExpired();
        testIncompleteSpawnPortalExitTriggersMissionFailed();
        testTranqOverdoseUpdatesClaimOutcomeToDefeated();
        testPermanentTranqRemainsClaimable();
        testEpisode1SpeciesAndWeaponsParity();
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << "\n";
        return 1;
    }
    std::cout << "field_session_synthetic passed\n";
    return 0;
}
