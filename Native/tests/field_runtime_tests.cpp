#include "renderer/field_runtime.hpp"

#ifndef PP_FIELD_BRIDGE_CPU_ONLY
#define PP_FIELD_BRIDGE_CPU_ONLY 1
#endif
#include "renderer/field_bridge.hpp"
#include "renderer/xaudio2_backend.hpp"

#include "animated_triangle.hpp"
#include "renderer/actor_damage.hpp"
#include "assets.hpp"
#include "core/audio_router.hpp"
#include "core/catalog.hpp"
#include "core/equipment.hpp"
#include "core/hunt.hpp"
#include "core/playback.hpp"
#include "core/saves.hpp"
#include "core/sound_refs.hpp"
#include "core/sss.hpp"
#include "core/weather.hpp"
#include "core/zone.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

static_assert(std::is_invocable_r_v<pp::WorldOcclusionHit,
                                    const pp::ZoneTerrainRayOccluder&,
                                    pp::Point,
                                    pp::Point,
                                    float>,
              "ZoneTerrainRayOccluder must satisfy WorldOccluder contract");
static_assert(std::is_invocable_r_v<bool,
                                    const pp::ZoneTerrainSightChecker&,
                                    pp::Point,
                                    pp::Point>,
              "ZoneTerrainSightChecker must satisfy SightChecker contract");

namespace {

namespace fs = std::filesystem;
constexpr double kPi = 3.14159265358979323846;

void requireCheck(bool ok, const char* expr, int line) {
    if (!ok) {
        throw std::runtime_error("field_runtime test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) || std::abs(actual - expected) > tol) {
        std::ostringstream oss;
        oss << std::setprecision(10) << "field_runtime near check failed at line " << line
            << " (" << expr << "): actual=" << actual << " expected=" << expected
            << " diff=" << std::abs(actual - expected) << " tol=" << tol;
        throw std::runtime_error(oss.str());
    }
}

#define FR_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define FR_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)

std::uint32_t floatBits(float v) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

std::string readTextFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("failed to open text file: " + path.string());
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c));
    }
    return out;
}

bool isFinitePoint(pp::Point p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

bool isFiniteMatrix(const pp::Matrix& m) noexcept {
    for (std::size_t r = 0u; r < 4u; ++r)
        for (std::size_t c = 0u; c < 4u; ++c)
            if (!std::isfinite(m[r][c])) return false;
    return true;
}

bool isValidBounds(const pp::Bounds& b) noexcept {
    return isFinitePoint(b.min) && isFinitePoint(b.max) &&
           b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z;
}

pp::Point boundsCenter(const pp::Bounds& b) noexcept {
    return pp::Point{
        static_cast<float>(0.5 * (static_cast<double>(b.min.x) + static_cast<double>(b.max.x))),
        static_cast<float>(0.5 * (static_cast<double>(b.min.y) + static_cast<double>(b.max.y))),
        static_cast<float>(0.5 * (static_cast<double>(b.min.z) + static_cast<double>(b.max.z))),
    };
}

pp::Point transformPointRow(pp::Point p, const pp::Matrix& m) noexcept {
    const double x = static_cast<double>(p.x);
    const double y = static_cast<double>(p.y);
    const double z = static_cast<double>(p.z);
    return pp::Point{
        static_cast<float>(x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0]),
        static_cast<float>(x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1]),
        static_cast<float>(x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2]),
    };
}

double horizDistance(pp::Point a, pp::Point b) noexcept {
    return std::hypot(static_cast<double>(b.x) - static_cast<double>(a.x),
                      static_cast<double>(b.z) - static_cast<double>(a.z));
}

void verifyActorSyncInvariants(const pp::FieldRuntime& runtime) {
    const pp::FieldMissionSnapshot& snap = runtime.missionSnapshot();
    const auto& actors = runtime.actors();
    FR_REQUIRE(snap.totalActors == actors.size());
    FR_REQUIRE(snap.awakeActors + snap.asleepActors + snap.defeatedActors == snap.totalActors);

    std::size_t awake = 0u, asleep = 0u, defeated = 0u;
    for (std::size_t i = 0u; i < actors.size(); ++i) {
        const pp::FieldActorSyncState& a = actors[i];
        FR_REQUIRE(a.actorId != pp::kInvalidActorId && a.simIndex == i);
        FR_REQUIRE(isFinitePoint(a.position) && isFinitePoint(a.velocity));
        FR_REQUIRE(std::isfinite(a.yawRadians) && std::isfinite(a.pitchRadians) && std::isfinite(a.rollRadians));
        FR_REQUIRE(isValidBounds(a.worldBounds) && isFiniteMatrix(a.worldDeltaMatrix));

        const pp::Point movedPivot = transformPointRow(a.initialPosition, a.worldDeltaMatrix);
        FR_REQUIRE_NEAR(movedPivot.x, a.position.x, 1e-2);
        FR_REQUIRE_NEAR(movedPivot.y, a.position.y, 1e-2);
        FR_REQUIRE_NEAR(movedPivot.z, a.position.z, 1e-2);

        if (a.defeated) { ++defeated; FR_REQUIRE(a.incapacitated && a.freezeAnimation); }
        else if (a.asleep) { ++asleep; FR_REQUIRE(a.incapacitated && a.freezeAnimation); }
        else { ++awake; FR_REQUIRE(!a.incapacitated && !a.freezeAnimation); }
    }
    FR_REQUIRE(awake == snap.awakeActors && asleep == snap.asleepActors && defeated == snap.defeatedActors);
}

// ---------------------------------------------------------------------------
// Clear-LOS Firing Vantage & Objective Target Selection
// ---------------------------------------------------------------------------

struct FiringVantage {
    bool valid = false;
    bool useWalkPlacement = false;
    float x = 0.0f;
    float z = 0.0f;
    float yaw = 0.0f;
    float pitch = 0.0f;
    pp::FieldWeaponRay rayOverride{};
};

FiringVantage findClearFiringVantage(const pp::WalkRuntime& walkRuntime,
                                     const pp::FieldRuntime& runtime,
                                     pp::ActorId targetActorId,
                                     bool allowRayOverrideFallback = true) {
    const pp::FieldActorSyncState* actor = runtime.findActorById(targetActorId);
    if (actor == nullptr || actor->incapacitated) return {};

    const pp::Point center = boundsCenter(actor->worldBounds);
    const pp::ZoneWalkSampler& sampler = walkRuntime.sampler();
    const float eyeOffset = walkRuntime.session().controller().state().eyeOffset;
    const float maxPitch =
        (std::min)(walkRuntime.session().controller().config().ground.maxPitchRadians - 0.05f, 1.30f);
    const float weaponRange = runtime.session().weaponConfig().maxRange;
    const pp::ActorId ownerId = runtime.session().player().id;
    const auto targets = runtime.session().buildShotTargets();
    const pp::ZoneTerrainRayOccluder occ{
        runtime.config().enableTerrainShotOcclusion ? &sampler : nullptr,
        runtime.config().terrainOcclusionStep,
        runtime.config().terrainOcclusionMaxSteps,
    };

    auto hitsTarget = [&](pp::Point origin, pp::Point dir) -> bool {
        const pp::ShotTraceResult tr = pp::traceShotWithWorld(
            pp::makeShotQueryFromRay(origin, dir, weaponRange, 0.0f, ownerId), targets, occ);
        return tr.status == pp::ShotTraceStatus::Ok &&
               tr.hitKind == pp::ShotHitKind::Actor &&
               tr.hitActorId == targetActorId;
    };

    auto tryWalkSpot = [&](float sx, float sz, FiringVantage& out) -> bool {
        const pp::ZoneWalkSample s = sampler.sampleDetailed(sx, sz);
        if (!s.insideBoundary || !s.hasTerrain || !s.ground.valid || s.ground.waterOnly ||
            (s.hasWaterFace && s.waterDepth > 0.0f) || s.slopeRadians > 0.72f) {
            return false;
        }
        const pp::Point eye{sx, s.ground.groundY + eyeOffset, sz};
        const double dx = static_cast<double>(center.x) - static_cast<double>(eye.x);
        const double dy = static_cast<double>(center.y) - static_cast<double>(eye.y);
        const double dz = static_cast<double>(center.z) - static_cast<double>(eye.z);
        const double horiz = std::hypot(dx, dz);
        const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(dist) || dist < 1.5 || dist >= static_cast<double>(weaponRange) * 0.90 || horiz < 0.5) {
            return false;
        }
        const float yaw = pp::wrapFlyYaw(static_cast<float>(std::atan2(dx, dz)));
        const float pitch = static_cast<float>(std::atan2(dy, horiz));
        if (!std::isfinite(pitch) || std::abs(pitch) > maxPitch) return false;
        const double cp = std::cos(static_cast<double>(pitch));
        const pp::Point fwd{
            static_cast<float>(cp * std::sin(static_cast<double>(yaw))),
            static_cast<float>(std::sin(static_cast<double>(pitch))),
            static_cast<float>(cp * std::cos(static_cast<double>(yaw))),
        };
        if (!hitsTarget(eye, fwd)) return false;
        out = FiringVantage{true, true, sx, sz, yaw, pitch, {}};
        return true;
    };

    FiringVantage vantage{};
    const pp::Point curFoot = walkRuntime.currentFrame().footPosition;
    if (tryWalkSpot(curFoot.x, curFoot.z, vantage)) return vantage;

    constexpr std::array<float, 7> kRadii{{12.0f, 16.0f, 20.0f, 9.0f, 26.0f, 34.0f, 6.0f}};
    for (float r : kRadii) {
        for (int k = 0; k < 16; ++k) {
            const double ang = (2.0 * kPi * static_cast<double>(k)) / 16.0;
            const float sx = static_cast<float>(static_cast<double>(center.x) + static_cast<double>(r) * std::sin(ang));
            const float sz = static_cast<float>(static_cast<double>(center.z) + static_cast<double>(r) * std::cos(ang));
            if (tryWalkSpot(sx, sz, vantage)) return vantage;
        }
    }

    if (allowRayOverrideFallback) {
        for (int k = 0; k < 8; ++k) {
            const double ang = (2.0 * kPi * static_cast<double>(k)) / 8.0;
            const pp::Point origin{
                static_cast<float>(static_cast<double>(center.x) + 6.0 * std::sin(ang)),
                center.y + 0.5f,
                static_cast<float>(static_cast<double>(center.z) + 6.0 * std::cos(ang)),
            };
            const double dx = static_cast<double>(center.x) - static_cast<double>(origin.x);
            const double dy = static_cast<double>(center.y) - static_cast<double>(origin.y);
            const double dz = static_cast<double>(center.z) - static_cast<double>(origin.z);
            const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (!(len > 0.5)) continue;
            const pp::Point dir{static_cast<float>(dx / len), static_cast<float>(dy / len), static_cast<float>(dz / len)};
            if (hitsTarget(origin, dir)) {
                vantage.valid = true;
                vantage.useWalkPlacement = false;
                vantage.rayOverride = pp::FieldWeaponRay{origin, dir, ownerId};
                return vantage;
            }
        }
    }
    return {};
}

struct SelectedTarget {
    pp::ActorId actorId = pp::kInvalidActorId;
    std::optional<std::size_t> matchedObjectiveIndex;
    pp::ObjectiveOutcomeReq outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
    FiringVantage vantage{};
};

SelectedTarget selectMissionTarget(const pp::WalkRuntime& walkRuntime,
                                   const pp::FieldRuntime& runtime) {
    const pp::FieldMissionConfig& cfg = runtime.session().missionTracker().config();
    const pp::HuntSummary sum = runtime.summary();
    const auto& simAnimals = runtime.session().animals();
    const auto& actors = runtime.actors();

    auto matchingObj = [&](std::size_t idx) -> std::optional<std::size_t> {
        if (idx >= simAnimals.size()) return std::nullopt;
        for (std::size_t oi = 0u; oi < cfg.objectives.size(); ++oi) {
            if (cfg.objectives[oi].role != pp::ObjectiveRole::Required) continue;
            if (oi < sum.objectives.size() && sum.objectives[oi].status != pp::ObjectiveStatus::InProgress) continue;
            if (pp::matchesTargetFilter(cfg.objectives[oi].filter, simAnimals[idx].identity, cfg.normalizeSpeciesAliases)) {
                return oi;
            }
        }
        return std::nullopt;
    };

    for (int pass = 0; pass < 3; ++pass) {
        for (std::size_t i = 0u; i < actors.size(); ++i) {
            if (actors[i].incapacitated) continue;
            if ((pass == 0 || pass == 2) && !actors[i].grounded) continue;
            const auto objIdx = (pass < 2) ? matchingObj(i) : std::nullopt;
            if (pass < 2 && !objIdx.has_value()) continue;
            const FiringVantage v = findClearFiringVantage(walkRuntime, runtime, actors[i].actorId, pass != 0);
            if (v.valid) {
                const auto req = objIdx.has_value() ? cfg.objectives[*objIdx].outcomeReq
                                                    : pp::ObjectiveOutcomeReq::DefeatedOnly;
                return SelectedTarget{actors[i].actorId, objIdx, req, v};
            }
        }
    }
    return {};
}

// ---------------------------------------------------------------------------
// Shared Mission Integration Verification (Synthetic & Outdoor Corpus)
// ---------------------------------------------------------------------------

struct MissionVerificationSummary {
    bool objectiveCredited = false;
    bool usedWalkVantage = false;
    std::size_t actorsTotal = 0u;
    std::size_t actorsGrounded = 0u;
    std::size_t movedActors = 0u;
    double maxActorDisplacement = 0.0;
    pp::MissionStatus finalStatus = pp::MissionStatus::Active;
};

pp::FieldRuntimeConfig makeTestRuntimeConfig() {
    pp::FieldRuntimeConfig cfg{};
    cfg.missionAdapter.timeLimitUnitSeconds = 60.0;
    cfg.autoSelectWeaponPayloadFromMission = true;
    cfg.session.weapon.fireMode = pp::WeaponFireMode::SemiAuto;
    cfg.session.weapon.fireIntervalSeconds = 0.2f;
    cfg.session.weapon.magazineCapacity = 4u;
    cfg.session.weapon.initialReserveAmmo = 8u;
    cfg.session.weapon.reloadDurationSeconds = 0.3f;
    cfg.session.weapon.aimTransitionSeconds = 0.15f;
    cfg.session.weapon.aimZoomMin = 2.0f;
    cfg.session.weapon.aimZoomMax = 4.0f;
    cfg.session.weapon.aimZoomStep = 1.0f;
    cfg.session.weapon.maxRange = 160.0f;
    return cfg;
}

MissionVerificationSummary verifyFieldRuntimeMission(
    pp::WalkRuntime& walkRuntime,
    const pp::HuntSpawnResult& hunt,
    const pp::MissionSpec& missionSpec,
    const pp::DinosaurScript& dinos,
    const std::string& label,
    bool requireObjectiveCredit) {
    FR_REQUIRE(walkRuntime.mutableSession().placeAtPlayerStart() == pp::GroundRejectReason::None);
    walkRuntime.resetInput();

    pp::FieldRuntimeConfig rtCfg = makeTestRuntimeConfig();
    // Provoked species with Dinosaurs.sss Strike/DiveStrike reactions (e.g. Quetzalcoatlus,
    // Missions.sss L454 "they will attack if provoked") can charge and down a motionless hunter
    // during the 5-10s StunDelayTime countdown. Disable contact damage here so this lifecycle
    // test verifies shot/reload/delayed-knockout/objective credit instead of hunter survival.
    rtCfg.session.player.chargeContactDamage = 0.0f;
    pp::FieldRuntime runtime =
        pp::FieldRuntime::create(walkRuntime, &hunt, &missionSpec, &dinos, rtCfg);
    FR_REQUIRE(runtime.hasSession() && runtime.isValid() && runtime.isActive());
    FR_REQUIRE(runtime.stats().actorsConverted == runtime.actors().size() && runtime.stats().actorsConverted > 0u);
    FR_REQUIRE(runtime.stats().actorsGrounded > 0u);
    FR_REQUIRE(runtime.missionSnapshot().requiredObjectives > 0u);
    verifyActorSyncInvariants(runtime);

    // 1. Aim & zoom state changes (hip vs zoomed look sensitivity and optical FOV shrink).
    {
        const float startYaw = walkRuntime.currentFrame().flyPose.yaw;
        pp::FieldTickInput hipTurn{};
        hipTurn.walk.lookYawDeltaRad = 0.20f;
        const pp::FieldTickResult tHip = runtime.step(walkRuntime, hipTurn, 0.05f);
        const double hipDelta = std::abs(static_cast<double>(pp::wrapFlyYaw(tHip.walk.flyPose.yaw - startYaw)));
        FR_REQUIRE(!tHip.sim.aiming && hipDelta > 0.19);
        FR_REQUIRE_NEAR(tHip.sim.effectiveZoom, 1.0, 1e-5);

        pp::FieldTickResult tAim{};
        for (int i = 0; i < 4; ++i) {
            pp::FieldTickInput aimIn{};
            aimIn.weapon.aimHeld = true;
            aimIn.weapon.zoomDelta = (i == 0) ? 1.0f : 0.0f; // 2x -> 3x
            tAim = runtime.step(walkRuntime, aimIn, 0.05f);
        }
        FR_REQUIRE(tAim.sim.aiming);
        FR_REQUIRE_NEAR(tAim.sim.aimBlend, 1.0, 1e-5);
        FR_REQUIRE_NEAR(tAim.sim.effectiveZoom, 3.0, 1e-4);
        FR_REQUIRE_NEAR(runtime.lookSensitivityScale(), 1.0 / 3.0, 1e-4);
        FR_REQUIRE(runtime.zoomedVerticalFovDegrees(60.0) < 25.0);

        const float aimedYaw = walkRuntime.currentFrame().flyPose.yaw;
        pp::FieldTickInput zoomTurn{};
        zoomTurn.walk.lookYawDeltaRad = 0.20f;
        zoomTurn.weapon.aimHeld = true;
        const pp::FieldTickResult tZoom = runtime.step(walkRuntime, zoomTurn, 0.05f);
        const double zoomDelta = std::abs(static_cast<double>(pp::wrapFlyYaw(tZoom.walk.flyPose.yaw - aimedYaw)));
        FR_REQUIRE(zoomDelta > 0.01 && zoomDelta < hipDelta * 0.5);

        pp::FieldTickResult tRelease{};
        for (int i = 0; i < 4; ++i) tRelease = runtime.step(walkRuntime, pp::FieldTickInput{}, 0.05f);
        FR_REQUIRE(!tRelease.sim.aiming);
        FR_REQUIRE_NEAR(tRelease.sim.aimBlend, 0.0, 1e-5);
        FR_REQUIRE_NEAR(tRelease.sim.effectiveZoom, 1.0, 1e-5);
    }

    // 2. AI ticks & grounded actor movement across zone terrain.
    const std::size_t actorCount = runtime.actors().size();
    std::vector<pp::Point> startPos(actorCount);
    std::vector<pp::WildlifeBehaviorState> startBeh(actorCount);
    std::vector<bool> sawBehChange(actorCount, false);
    std::vector<double> maxDisp(actorCount, 0.0);
    for (std::size_t i = 0u; i < actorCount; ++i) {
        startPos[i] = runtime.actors()[i].position;
        startBeh[i] = runtime.actors()[i].behavior;
    }

    const std::uint64_t ticksBeforeAi = runtime.stats().ticksExecuted;
    const double elapsedBeforeAi = runtime.stats().elapsedSeconds;
    std::size_t movedActors = 0u, changedActors = 0u;
    double bestDisp = 0.0;

    for (int tick = 0; tick < 80; ++tick) {
        const pp::FieldTickResult stepRes = runtime.step(walkRuntime, pp::FieldTickInput{}, 0.1f);
        FR_REQUIRE(!stepRes.sim.simulationFrozen && stepRes.sim.animalSteps.size() == actorCount);

        movedActors = 0u;
        changedActors = 0u;
        for (std::size_t i = 0u; i < actorCount; ++i) {
            const pp::FieldActorSyncState& a = runtime.actors()[i];
            if (!a.grounded) continue;
            if (a.behaviorChangedThisTick || a.behavior != startBeh[i]) sawBehChange[i] = true;
            const double d = horizDistance(startPos[i], a.position);
            if (d > maxDisp[i]) maxDisp[i] = d;
            if (d > bestDisp) bestDisp = d;
            if (sawBehChange[i]) ++changedActors;
            if (maxDisp[i] >= 0.1) ++movedActors;
        }
        if (tick >= 44 && movedActors > 0u && changedActors > 0u) break;
    }

    FR_REQUIRE(runtime.stats().ticksExecuted > ticksBeforeAi);
    FR_REQUIRE(runtime.stats().elapsedSeconds > elapsedBeforeAi + 4.0);
    FR_REQUIRE(changedActors >= 1u && movedActors >= 1u && bestDisp >= 0.1);
    verifyActorSyncInvariants(runtime);

    // 3. Shot state changes, SemiAuto hold block, reload, incapacitation, & objective update.
    const SelectedTarget sel = selectMissionTarget(walkRuntime, runtime);
    FR_REQUIRE(sel.actorId != pp::kInvalidActorId && sel.vantage.valid);
    if (requireObjectiveCredit) FR_REQUIRE(sel.matchedObjectiveIndex.has_value());

    const bool useSleep = (sel.outcomeReq == pp::ObjectiveOutcomeReq::SedatedOnly);
    const pp::FieldActorSyncState* t0 = runtime.findActorById(sel.actorId);
    FR_REQUIRE(t0 != nullptr && !t0->incapacitated);
    const float pool = useSleep ? t0->sleepThreshold : t0->health;
    FR_REQUIRE(std::isfinite(pool) && pool > 0.0f);

    pp::FieldWeaponConfig woundCfg = runtime.session().weaponConfig();
    woundCfg.payload = useSleep ? pp::makeSleepShotPayload(pool * 0.45f)
                                : pp::makeDamageShotPayload(pool * 0.45f, false);
    FR_REQUIRE(runtime.setWeapon(woundCfg, false));

    auto applyVantage = [&](const FiringVantage& v, pp::FieldTickInput& in) {
        if (v.useWalkPlacement) {
            FR_REQUIRE(walkRuntime.mutableSession().placeAt(v.x, v.z, v.yaw, v.pitch) ==
                       pp::GroundRejectReason::None);
            walkRuntime.resetInput();
            in.hasRayOverride = false;
        } else {
            in.hasRayOverride = true;
            in.rayOverride = v.rayOverride;
        }
    };

    const std::uint32_t ammoBefore = runtime.session().weaponState().ammoInMagazine;
    const std::uint64_t shotsBefore = runtime.stats().shotsFired;
    const std::uint64_t hitsBefore = runtime.stats().shotsHitActor;
    const float hpBefore = t0->health;
    const float sleepBefore = t0->sleepMeter;

    pp::FieldTickInput shot1In{};
    shot1In.weapon.aimHeld = true;
    shot1In.weapon.fireHeld = true;
    applyVantage(sel.vantage, shot1In);

    const pp::FieldTickResult rShot1 = runtime.step(walkRuntime, shot1In, 0.05f);
    FR_REQUIRE(rShot1.sim.weapon.fired && rShot1.ammoInMagazine + 1u == ammoBefore);
    FR_REQUIRE(runtime.stats().shotsFired == shotsBefore + 1u && runtime.stats().shotsHitActor == hitsBefore + 1u);
    FR_REQUIRE(rShot1.sim.shotHitAnimal && rShot1.sim.hitAnimalId == sel.actorId);

    const pp::FieldActorSyncState* t1 = runtime.findActorById(sel.actorId);
    FR_REQUIRE(t1 != nullptr && t1->timesHit == 1u && t1->hitThisTick && t1->provokedThisTick && !t1->incapacitated);
    FR_REQUIRE(useSleep ? (t1->sleepMeter > sleepBefore) : (t1->health < hpBefore));

    // Held trigger under SemiAuto must block until release.
    pp::FieldTickInput holdIn{};
    holdIn.weapon.aimHeld = true;
    holdIn.weapon.fireHeld = true;
    const pp::FieldTickResult rHold = runtime.step(walkRuntime, holdIn, 0.05f);
    FR_REQUIRE(!rHold.sim.weapon.fired &&
               rHold.sim.weapon.blockReason == pp::FieldWeaponBlockReason::WaitingForTriggerRelease);

    // Reload cycle (0.3s) also clears 0.2s shot cooldown.
    pp::FieldTickInput reloadIn{};
    reloadIn.weapon.reloadHeld = true;
    const pp::FieldTickResult rReload0 = runtime.step(walkRuntime, reloadIn, 0.05f);
    FR_REQUIRE(rReload0.sim.weapon.reloadStarted && rReload0.reloading);

    pp::FieldTickResult rReloadEnd{};
    bool reloadDone = false;
    for (int i = 0; i < 4; ++i) {
        rReloadEnd = runtime.step(walkRuntime, pp::FieldTickInput{}, 0.1f);
        if (rReloadEnd.sim.weapon.reloadCompleted) reloadDone = true;
    }
    FR_REQUIRE(reloadDone && !rReloadEnd.reloading && rReloadEnd.ammoInMagazine == woundCfg.magazineCapacity);
    FR_REQUIRE(runtime.stats().reloadsCompleted >= 1u);

    // Finishing shot after re-acquiring updated target bounds.
    const pp::FieldActorSyncState* tPre2 = runtime.findActorById(sel.actorId);
    FR_REQUIRE(tPre2 != nullptr && !tPre2->incapacitated);
    const FiringVantage vantage2 = findClearFiringVantage(walkRuntime, runtime, sel.actorId, true);
    FR_REQUIRE(vantage2.valid);

    pp::FieldWeaponConfig finishCfg = runtime.session().weaponConfig();
    const float finishDose = (std::max)(tPre2->maxHealth, tPre2->sleepThreshold) + 10.0f;
    finishCfg.payload = useSleep ? pp::makeSleepShotPayload(finishDose)
                                 : pp::makeDamageShotPayload(finishDose, false);
    FR_REQUIRE(runtime.setWeapon(finishCfg, false));

    const std::size_t creditedBefore = runtime.summary().objectiveCreditedCount;
    const std::size_t takenBefore = runtime.missionSnapshot().uniqueTargetsTaken;

    pp::FieldTickInput shot2In{};
    shot2In.weapon.aimHeld = true;
    shot2In.weapon.fireHeld = true;
    applyVantage(vantage2, shot2In);

    pp::FieldTickResult rShot2 = runtime.step(walkRuntime, shot2In, 0.05f);
    FR_REQUIRE(rShot2.sim.weapon.fired && rShot2.sim.shotHitAnimal && rShot2.sim.hitAnimalId == sel.actorId);

    const pp::FieldActorSyncState* t2 = runtime.findActorById(sel.actorId);
    FR_REQUIRE(t2 != nullptr && t2->timesHit == 2u);
    if (useSleep && t2->sleepPendingSeconds > 0.0f) {
        FR_REQUIRE(!t2->incapacitated && !rShot2.sim.objectiveEventSubmitted);
        const float maxWait = t2->sleepPendingSeconds + 1.0f;
        float waited = 0.0f;
        while (waited < maxWait && !rShot2.sim.objectiveEventSubmitted) {
            rShot2 = runtime.step(walkRuntime, pp::FieldTickInput{}, 0.1f);
            waited += 0.1f;
        }
        t2 = runtime.findActorById(sel.actorId);
        FR_REQUIRE(t2 != nullptr);
    }

    FR_REQUIRE(rShot2.sim.objectiveEventSubmitted &&
               rShot2.sim.objectiveEvent.disposition == pp::TargetEventDisposition::Accepted);
    FR_REQUIRE(rShot2.mission.uniqueTargetsTaken == takenBefore + 1u);
    FR_REQUIRE(t2->incapacitated && t2->freezeAnimation &&
               std::abs(t2->rollRadians) > 0.1f);
    if (useSleep) {
        FR_REQUIRE(t2->asleep && runtime.stats().actorsSedated >= 1u && rShot2.mission.asleepActors >= 1u);
    } else {
        FR_REQUIRE(t2->defeated && runtime.stats().actorsDefeated >= 1u && rShot2.mission.defeatedActors >= 1u);
    }
    verifyActorSyncInvariants(runtime);

    bool credited = false;
    if (sel.matchedObjectiveIndex.has_value()) {
        const std::size_t objIdx = *sel.matchedObjectiveIndex;
        FR_REQUIRE(!rShot2.sim.objectiveEvent.creditedObjectiveIndices.empty());
        const pp::HuntSummary sum = runtime.summary();
        FR_REQUIRE(sum.objectiveCreditedCount == creditedBefore + 1u);
        FR_REQUIRE(objIdx < sum.objectives.size() && sum.objectives[objIdx].currentCount >= 1u);
        credited = true;

        if (runtime.missionStatus() == pp::MissionStatus::Succeeded) {
            FR_REQUIRE(rShot2.mission.completedRequiredObjectives == rShot2.mission.requiredObjectives);
            const std::uint64_t ticksAtEnd = runtime.stats().ticksExecuted;
            const pp::FieldTickResult rFrozen = runtime.step(walkRuntime, pp::FieldTickInput{}, 0.05f);
            FR_REQUIRE(rFrozen.sim.simulationFrozen && runtime.stats().ticksExecuted == ticksAtEnd);
        }
    }

    std::ostringstream logOss;
    pp::logFieldStart(logOss, runtime);
    pp::logFieldStats(logOss, runtime, label.c_str());
    FR_REQUIRE(logOss.str().find("field_start") != std::string::npos &&
               logOss.str().find("field_stats") != std::string::npos);

    MissionVerificationSummary out{
        credited,
        sel.vantage.useWalkPlacement,
        runtime.stats().actorsConverted,
        runtime.stats().actorsGrounded,
        movedActors,
        bestDisp,
        runtime.missionStatus(),
    };
    std::cout << "field_runtime_mission label=" << label
              << " map=" << hunt.mapName
              << " grounded=" << out.actorsGrounded << "/" << out.actorsTotal
              << " moved=" << out.movedActors
              << " max_disp=" << std::fixed << std::setprecision(2) << out.maxActorDisplacement
              << " shots=" << runtime.stats().shotsFired
              << " hits=" << runtime.stats().shotsHitActor
              << " outcome=" << (useSleep ? "sedated" : "defeated")
              << " walk_vantage=" << (out.usedWalkVantage ? 1 : 0)
              << " credited=" << (out.objectiveCredited ? 1 : 0)
              << " status=" << pp::fieldMissionStatusLabel(out.finalStatus) << '\n';
    return out;
}

// ---------------------------------------------------------------------------
// Synthetic Zone + SSS Suite (field_runtime_synthetic)
// ---------------------------------------------------------------------------

struct ByteBuilder {
    std::vector<char> data;
    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) { u8(static_cast<std::uint8_t>(v & 0xFFu)); u8(static_cast<std::uint8_t>(v >> 8u)); }
    void u32(std::uint32_t v) { u16(static_cast<std::uint16_t>(v & 0xFFFFu)); u16(static_cast<std::uint16_t>(v >> 16u)); }
    void f32(float v) { u32(floatBits(v)); }
    void raw(const std::vector<char>& v) { data.insert(data.end(), v.begin(), v.end()); }
    void ascii(std::string_view s) { data.insert(data.end(), s.begin(), s.end()); }
    void fill(std::size_t n) { data.insert(data.end(), n, '\0'); }
    void str(std::string_view s) { u16(static_cast<std::uint16_t>(s.size())); ascii(s); }
    void section(std::uint16_t type, std::uint32_t declared, const std::vector<char>& payload) {
        u16(type); u32(declared); raw(payload);
    }
};

pp::ZoneMap buildSyntheticOutdoorZone() {
    constexpr std::uint32_t kGrid = 64u;
    constexpr float kScale = 16.0f;
    constexpr float kMax = static_cast<float>(kGrid) * kScale;

    struct RegionDef {
        const char* name;
        const char* species;
        std::array<pp::ZoneMap::RegionPoint, 4> poly;
    };
    const std::array<RegionDef, 2> regions{{
        {"Territory_Gastonia", "Gastonia", {{{280.0f, 380.0f}, {360.0f, 380.0f}, {360.0f, 460.0f}, {280.0f, 460.0f}}}},
        {"Territory_Utahraptor", "Utahraptor", {{{400.0f, 420.0f}, {480.0f, 420.0f}, {480.0f, 500.0f}, {400.0f, 500.0f}}}},
    }};

    ByteBuilder b, zero4, zero2, s5, s10, s12, s16, s18, s23;
    zero4.u32(0u);
    zero2.u16(0u);

    b.ascii("SMAP"); b.u8(2u); b.u8(2u);
    b.u32(kGrid); b.u32(kGrid); b.f32(kScale);
    b.f32(0.0f); b.f32(0.0f); b.f32(0.0f); b.fill(14u); b.u32(0u);

    s5.u32(1u); s5.str("PlayerStart");
    s5.f32(300.0f); s5.f32(350.0f); s5.f32(25.0f);
    s5.f32(0.0f); s5.f32(0.0f); s5.f32(0.0f); s5.fill(29u);
    b.section(5u, static_cast<std::uint32_t>(s5.data.size() - 4u), s5.data);
    b.section(7u, 4u, zero4.data);

    s10.u32(static_cast<std::uint32_t>(regions.size()));
    for (const auto& reg : regions) {
        s10.str(reg.name);
        s10.u16(2u);
        for (const auto& [k, v] : std::array<std::pair<std::string_view, std::string_view>, 2>{
                 {{"type", "Territory"}, {"species", reg.species}}}) {
            s10.u16(static_cast<std::uint16_t>(k.size()));
            s10.u16(static_cast<std::uint16_t>(v.size()));
            s10.ascii(k); s10.ascii(v);
        }
        s10.u32(1u); s10.u32(0u); s10.u16(4u);
        for (const auto& pt : reg.poly) { s10.f32(pt.x); s10.f32(pt.z); }
    }
    b.section(10u, static_cast<std::uint32_t>(s10.data.size()), s10.data);

    s12.u32(0u); s12.u32(0u);
    b.section(12u, static_cast<std::uint32_t>(s12.data.size()), s12.data);
    b.section(13u, 4u, zero4.data);
    b.section(15u, 4u, zero2.data);

    s16.u32(4u);
    for (const pp::Point& pt : std::array<pp::Point, 4>{{
             {0.0f, 2.0f, 0.0f}, {kMax, 2.0f + 0.01f * kMax, 0.0f},
             {kMax, 2.0f + 0.01f * kMax, kMax}, {0.0f, 2.0f, kMax}}}) {
        s16.f32(pt.x); s16.f32(pt.y); s16.f32(pt.z); s16.fill(12u);
    }
    b.section(16u, static_cast<std::uint32_t>(s16.data.size()), s16.data);

    s18.u32(kGrid * kGrid);
    for (std::uint32_t c = 0u; c < kGrid * kGrid; ++c) { s18.u16(2u); s18.u32(0u); s18.u32(1u); }
    b.section(18u, static_cast<std::uint32_t>(s18.data.size()), s18.data);

    const std::vector<char> emptySingle{0};
    b.section(20u, 1u, emptySingle);
    b.section(21u, 1u, emptySingle);
    b.section(22u, 0u, zero4.data);

    s23.u32(2u);
    for (const auto& tri : std::array<std::array<std::uint32_t, 3>, 2>{{{0u, 1u, 3u}, {1u, 2u, 3u}}}) {
        s23.u8(0u); s23.u8(0x07u); s23.u32(3u);
        for (std::uint32_t v : tri) { s23.u32(v); s23.u8(255u); s23.u8(255u); s23.u8(255u); }
        s23.u8(0u);
    }
    b.section(23u, static_cast<std::uint32_t>(s23.data.size()), s23.data);
    b.u8(2u);

    pp::Reader reader(b.data);
    return pp::ZoneMap(reader);
}

void runSyntheticTests() {
    const pp::ZoneMap map = buildSyntheticOutdoorZone();
    const pp::MissionScript missions = pp::parseMissionScript(R"(OBJECT Mission
{
    set name "Synthetic Hunt"
    set mapname "synthetic_outdoor.zon"
    set timeofday 12:00
    set random no
}
OBJECT MissionSynthLethal:Mission
{
    set name "Synthetic Lethal"
    set trigger1 "Gastonia 400 dontCare 0 1 2 0 0 0 0 1 0"
}
OBJECT MissionSynthTranq:Mission
{
    set name "Synthetic Nonlethal"
    set trigger1 "Gastonia 500 dontCare 1 1 2 0 0 0 0 2 0"
}
)");
    const pp::DinosaurScript dinos = pp::parseDinosaurScript(R"(OBJECT Dinosaur
{
    set Carnivore no
    set HerdSize 2:3
    set FlightHeight 0
    set HerdRadius 24
    set Size 95:105:100:110:95:105:100:110
    set Weight 400:500:450:550:400:500:450:550
    set HitPoints 80:100:90:110:80:100:90:110
    set Animstand "stand"
}
OBJECT Gastonia:Dinosaur
{
    set Carnivore no
}
OBJECT Utahraptor:Dinosaur
{
    set Carnivore yes
}
)");

    pp::WalkRuntimeConfig walkCfg{};
    walkCfg.session.sampler.boundaryMode = pp::ZoneWalkBoundaryMode::Explicit;
    walkCfg.session.sampler.explicitBoundaryPolygon = {
        {0.0f, 0.0f}, {1024.0f, 0.0f}, {1024.0f, 1024.0f}, {0.0f, 1024.0f},
    };
    pp::WalkRuntime walkRuntime = pp::WalkRuntime::create(map, walkCfg);

    const pp::MissionSpec* lethalSpec = missions.findMission("MissionSynthLethal");
    const pp::MissionSpec* tranqSpec = missions.findMission("MissionSynthTranq");
    FR_REQUIRE(lethalSpec != nullptr && tranqSpec != nullptr);

    const pp::HuntSpawnResult lethalHunt =
        pp::spawnHuntDinosaurs(missions, dinos, map, "MissionSynthLethal", 0x13572468u);
    const auto lethalSum = verifyFieldRuntimeMission(
        walkRuntime, lethalHunt, *lethalSpec, dinos, "synthetic_lethal", true);
    FR_REQUIRE(lethalSum.objectiveCredited && lethalSum.usedWalkVantage &&
               lethalSum.finalStatus == pp::MissionStatus::Succeeded);

    // v1.0.8: dinosaurs tranquilized in a hunt never wake up during that mission.
    {
        pp::FieldRuntimeConfig cfg = makeTestRuntimeConfig();
        auto runtime = pp::FieldRuntime::create(walkRuntime, &lethalHunt, lethalSpec, &dinos, cfg);
        FR_REQUIRE(!runtime.session().animals().empty());
        const auto& initial = runtime.session().animals()[0];
        FR_REQUIRE(initial.agent.vitals.permanentSleep);
        FR_REQUIRE(initial.agent.vitals.sleepDurationSeconds == 0.0f);

        pp::WildlifeAgent agent = initial.agent;
        const pp::WildlifeSpeciesTuning species = initial.species;
        pp::WildlifeMissionTuning mission{};
        mission.maxDtSeconds = 1.0f;
        const auto ground = [](float, float) {
            pp::GroundSample g{};
            g.valid = true;
            return g;
        };
        pp::WildlifePlayerStimulus stim{};
        stim.present = true;
        stim.noiseLevel = 1.0f;
        stim.emittedLoudImpulse = true;
        stim.impulseNoise = 1.0f;

        (void)pp::applyWildlifeShot(agent, pp::makeSleepShotPayload(agent.vitals.sleepThreshold *
                                    agent.vitals.tranqScaleDivisor + 0.01f), species, mission);
        for (int i = 0; i < 120 && agent.vitals.status == pp::ActorVitalStatus::Awake; ++i) {
            (void)pp::stepWildlifeAgent(agent, stim, 1.0f, species, mission, ground);
        }
        FR_REQUIRE(agent.vitals.status == pp::ActorVitalStatus::Asleep);

        bool stayedAsleep = true;
        for (int i = 0; i < 3600; ++i) {
            stim.position = agent.position;
            stim.impulsePosition = agent.position;
            const auto result = pp::stepWildlifeAgent(agent, stim, 1.0f, species, mission, ground);
            if (result.wokeFromSleep || agent.vitals.status != pp::ActorVitalStatus::Asleep ||
                agent.behavior != pp::WildlifeBehaviorState::Asleep) {
                stayedAsleep = false;
                break;
            }
        }
        FR_REQUIRE(stayedAsleep);

        const float healthBefore = agent.vitals.health;
        const auto hurt = pp::applyWildlifeShot(
            agent, pp::makeDamageShotPayload(healthBefore * 0.1f, true), species, mission);
        FR_REQUIRE(hurt.vital.damageApplied > 0.0f && agent.vitals.health < healthBefore);
        FR_REQUIRE(!hurt.vital.wokeFromDamage);
        FR_REQUIRE(agent.vitals.status == pp::ActorVitalStatus::Asleep);
        FR_REQUIRE(agent.behavior == pp::WildlifeBehaviorState::Asleep);

        (void)pp::stepWildlifeAgent(agent, stim, 1.0f, species, mission, ground);
        FR_REQUIRE(agent.vitals.status == pp::ActorVitalStatus::Asleep);

        // Stasis and foam fallback damage must not wake a tranquilized dinosaur either.
        for (const auto mode : {pp::ShotEffectMode::Stun, pp::ShotEffectMode::Foam}) {
            pp::ActorVitalState v = agent.vitals;
            v.allowStasisAndFoam = false;
            pp::ShotPayload shot{};
            shot.mode = mode;
            shot.healthDamage = v.health * 0.1f;
            shot.wakeOnDamage = true;
            const auto result = pp::applyShotPayload(v, shot);
            FR_REQUIRE(!result.wokeFromDamage && v.status == pp::ActorVitalStatus::Asleep);
        }
        {
            pp::ActorVitalState v = agent.vitals;
            const auto result = pp::applyShotPayload(
                v, pp::makeCombinedShotPayload(v.health * 0.1f, 1.0f, true));
            FR_REQUIRE(!result.wokeFromDamage && v.status == pp::ActorVitalStatus::Asleep);
            // Even a stale positive timer must not wake a permanent sleeper.
            v.sleepDurationSeconds = 120.0f;
            v.sleepRemainingSeconds = 1.0f;
            FR_REQUIRE(!pp::stepActorVitalState(v, 86400.0f));
            FR_REQUIRE(v.status == pp::ActorVitalStatus::Asleep);
        }

        // The existing overdose rule still allows extra darts to kill a sleeping dinosaur.
        pp::WildlifeAgent overdosed = agent;
        (void)pp::applyWildlifeShot(
            overdosed,
            pp::makeSleepShotPayload((overdosed.vitals.health + 10.0f) *
                                     overdosed.vitals.tranqScaleDivisor),
            species, mission);
        (void)pp::stepWildlifeAgent(overdosed, stim, 1.0f, species, mission, ground);
        FR_REQUIRE(overdosed.vitals.status == pp::ActorVitalStatus::Asleep);
        FR_REQUIRE(overdosed.vitals.health < agent.vitals.health);
        for (int i = 0; i < 1000 && overdosed.vitals.status == pp::ActorVitalStatus::Asleep; ++i) {
            (void)pp::stepWildlifeAgent(overdosed, stim, 1.0f, species, mission, ground);
        }
        FR_REQUIRE(overdosed.vitals.status == pp::ActorVitalStatus::Defeated);

        const auto killed = pp::applyWildlifeShot(
            agent, pp::makeDamageShotPayload(agent.vitals.health + 1000.0f, true), species, mission);
        FR_REQUIRE(killed.vital.transitionedToDefeated);
        FR_REQUIRE(agent.vitals.status == pp::ActorVitalStatus::Defeated);

        runtime.reset();
        FR_REQUIRE(!runtime.session().animals().empty());
        for (const auto& a : runtime.session().animals()) {
            FR_REQUIRE(a.agent.vitals.status == pp::ActorVitalStatus::Awake);
            FR_REQUIRE(a.agent.vitals.permanentSleep);
        }
    }

    // Verify Dinosaurs.sss TranqPoints populates sleepThreshold separately from HitPoints,
    // and falls back to maxHealth when TranqPoints is absent.
    {
        const pp::DinosaurScript tranqScript = pp::parseDinosaurScript(R"(OBJECT Dinosaur
{
    set HitPoints 1000:2000:1000:2000:1000:2000:1000:2000
}
OBJECT Troodon:Dinosaur
{
    set Carnivore true
    set HitPoints 60:80:75:100:60:80:75:100
    set TranqPoints 200:300:250:350:200:300:250:350
}
OBJECT TRex:Dinosaur
{
    set Carnivore true
    set HitPoints 1500:2000:1700:2200:1500:2000:1700:2200
    set TranqPoints 800:900:900:1000:800:900:900:1000
}
OBJECT NoTranq:Dinosaur
{
    set Carnivore false
    set HitPoints 400:600:400:600:400:600:400:600
}
)");
        const pp::DinosaurSpec* tro = tranqScript.findSpecies(pp::DinosaurSpecies::Troodon);
        const pp::DinosaurSpec* rex = tranqScript.findSpecies(pp::DinosaurSpecies::TRex);
        const pp::DinosaurSpec* fallback = tranqScript.findByName("NoTranq");
        FR_REQUIRE(tro != nullptr && tro->tranqPoints.valid);
        FR_REQUIRE(rex != nullptr && rex->tranqPoints.valid);
        FR_REQUIRE(fallback != nullptr && !fallback->tranqPoints.valid);

        pp::HuntDinosaurSpawn s{};
        s.species = pp::DinosaurSpecies::Troodon;
        s.sex = pp::DinosaurSex::Female;
        s.randFactor = 0.0f;
        const pp::WildlifeSpeciesTuning tTro = pp::makeDefaultSpeciesTuning(s, tro, nullptr, 12);
        FR_REQUIRE_NEAR(tTro.maxHealth, 60.0, 1e-4);
        FR_REQUIRE_NEAR(tTro.sleepThreshold, 200.0, 1e-4);

        s.species = pp::DinosaurSpecies::TRex;
        s.sex = pp::DinosaurSex::Male;
        s.randFactor = 1.0f;
        const pp::WildlifeSpeciesTuning tRex = pp::makeDefaultSpeciesTuning(s, rex, nullptr, 12);
        FR_REQUIRE_NEAR(tRex.maxHealth, 2200.0, 1e-4);
        FR_REQUIRE_NEAR(tRex.sleepThreshold, 1000.0, 1e-4);

        const pp::WildlifeSpeciesTuning tFb = pp::makeDefaultSpeciesTuning(s, fallback, nullptr, 12);
        FR_REQUIRE_NEAR(tFb.maxHealth, 600.0, 1e-4);
        FR_REQUIRE_NEAR(tFb.sleepThreshold, 600.0, 1e-4);
    }

    // Verify Dinosaurs.sss movement, turn rates, DamageRange, StunDelayTime, AttackDamage,
    // and perception ranges parse with inheritance and populate WildlifeSpeciesTuning.
    {
        const pp::DinosaurScript moveScript = pp::parseDinosaurScript(R"(OBJECT Dinosaur
{
    set WalkSpeed 1.5
    set RunSpeed 3.5
    set WalkTurnRate 90
    set RunTurnRate 90
    set AttackTurnRate 90
    set DamageRange 3.0
    set StunDelayTime "05000:10000:05000:10000:05000:10000:05000:10000"
    set MinBloodDropRate "00200:00400:00200:00400:00200:00400:00200:00400"
    set MaxBloodDropRate "00600:01000:00600:01000:00600:01000:00600:01000"
    set MinBloodDropTime "06000:07000:06000:07000:06000:07000:06000:07000"
    set MaxBloodDropTime "10000:12000:10000:12000:10000:12000:10000:12000"
    set BloodSize "00040:00080:00040:00080:00040:00080:00040:00080"
    set FootPrintScale "00150:00150:00150:00150:00150:00150:00150:00150"
    set AttackDamage "00200:00300:00300:00400:00500:00750:00600:00800"
    set MinHearingRange "00070:00080:00070:00080:00050:00060:00050:00060"
    set MaxHearingRange "00080:00090:00080:00090:00080:00090:00080:00090"
    set MinSightRange "00070:00080:00070:00080:00050:00060:00050:00060"
    set MaxSightRange "00080:00090:00080:00090:00080:00090:00080:00090"
    set MinScentRange "00430:00450:00430:00450:00430:00450:00430:00450"
    set MaxScentRange "00440:00460:00440:00460:00440:00460:00440:00460"
}
OBJECT Utahraptor:Dinosaur
{
    set Carnivore true
    set WalkSpeed 1.0
    set RunSpeed 17.0
    set AttackTurnRate 0
}
OBJECT TRex:Dinosaur
{
    set Carnivore true
    set WalkSpeed 3.0
    set RunSpeed 16.0
    set WalkTurnRate 80
    set RunTurnRate 90
    set AttackTurnRate 40
    set DamageRange 4.5
    set MaxHearingRange "00090:00100:00090:00100:00090:00100:00090:00100"
    set MaxSightRange "00090:00100:00090:00100:00090:00100:00090:00100"
}
)");
        constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
        const pp::DinosaurSpec* uta = moveScript.findSpecies(pp::DinosaurSpecies::Utahraptor);
        const pp::DinosaurSpec* rex = moveScript.findSpecies(pp::DinosaurSpecies::TRex);
        FR_REQUIRE(uta != nullptr && rex != nullptr);
        FR_REQUIRE(uta->hasWalkSpeed && uta->hasRunSpeed && uta->hasWalkTurnRate &&
                   uta->hasRunTurnRate && uta->hasAttackTurnRate && uta->hasDamageRange);
        FR_REQUIRE(uta->stunDelayTimeMs.valid && uta->attackDamage.valid &&
                   uta->minBloodDropRateMs.valid && uta->maxBloodDropRateMs.valid &&
                   uta->minBloodDropTimeMs.valid && uta->maxBloodDropTimeMs.valid &&
                   uta->bloodSize.valid && uta->footPrintScale.valid &&
                   uta->minHearingRange.valid && uta->maxHearingRange.valid &&
                   uta->minSightRange.valid && uta->maxSightRange.valid &&
                   uta->minScentRange.valid && uta->maxScentRange.valid);
        FR_REQUIRE_NEAR(uta->minBloodDropRateMs.slots[0], 200.0, 1e-4);
        FR_REQUIRE_NEAR(uta->maxBloodDropRateMs.slots[1], 1000.0, 1e-4);
        FR_REQUIRE_NEAR(uta->minBloodDropTimeMs.slots[0], 6000.0, 1e-4);
        FR_REQUIRE_NEAR(uta->maxBloodDropTimeMs.slots[1], 12000.0, 1e-4);
        FR_REQUIRE_NEAR(uta->bloodSize.slots[0], 40.0, 1e-4);
        FR_REQUIRE_NEAR(uta->bloodSize.slots[1], 80.0, 1e-4);
        FR_REQUIRE_NEAR(uta->footPrintScale.slots[0], 150.0, 1e-4);
        FR_REQUIRE_NEAR(uta->attackTurnRateDeg, 0.0, 1e-6);

        pp::HuntDinosaurSpawn s{};
        s.species = pp::DinosaurSpecies::Utahraptor;
        s.sex = pp::DinosaurSex::Female;
        s.randFactor = 0.0f;
        const pp::WildlifeSpeciesTuning tUta = pp::makeDefaultSpeciesTuning(s, uta, nullptr, 12);
        FR_REQUIRE_NEAR(tUta.wanderSpeed, 1.0, 1e-4);
        FR_REQUIRE_NEAR(tUta.fleeSpeed, 17.0, 1e-4);
        FR_REQUIRE_NEAR(tUta.chargeSpeed, 17.0, 1e-4);
        FR_REQUIRE_NEAR(tUta.wanderTurnRate, 90.0 * kDegToRad, 1e-4);
        FR_REQUIRE_NEAR(tUta.fleeTurnRate, 90.0 * kDegToRad, 1e-4);
        FR_REQUIRE_NEAR(tUta.chargeTurnRate, 90.0 * kDegToRad, 1e-4);
        // Blood-drop & footprint ranges transferred into WildlifeSpeciesTuning.
        FR_REQUIRE(tUta.minBloodDropRateMs == 200);
        FR_REQUIRE(tUta.maxBloodDropRateMs == 600);
        FR_REQUIRE(tUta.minBloodDropTimeMs == 6000);
        FR_REQUIRE(tUta.maxBloodDropTimeMs == 10000);
        FR_REQUIRE_NEAR(tUta.bloodSize, 40.0, 1e-4);
        FR_REQUIRE_NEAR(tUta.footPrintScale, 150.0, 1e-4);
        FR_REQUIRE_NEAR(tUta.chargeContactRadius, 3.0, 1e-4);
        FR_REQUIRE_NEAR(tUta.sightRange, 80.0, 1e-4);
        FR_REQUIRE_NEAR(tUta.hearingRange, 80.0, 1e-4);
        FR_REQUIRE_NEAR(tUta.sleepDelaySeconds, 5.0, 1e-4);
        FR_REQUIRE_NEAR(tUta.attackDamage, 200.0, 1e-4);

        s.species = pp::DinosaurSpecies::TRex;
        s.sex = pp::DinosaurSex::Male;
        s.randFactor = 1.0f;
        const pp::WildlifeSpeciesTuning tRex = pp::makeDefaultSpeciesTuning(s, rex, nullptr, 12);
        FR_REQUIRE_NEAR(tRex.wanderSpeed, 3.0, 1e-4);
        FR_REQUIRE_NEAR(tRex.fleeSpeed, 16.0, 1e-4);
        FR_REQUIRE_NEAR(tRex.chargeSpeed, 16.0, 1e-4);
        FR_REQUIRE_NEAR(tRex.wanderTurnRate, 80.0 * kDegToRad, 1e-4);
        FR_REQUIRE_NEAR(tRex.fleeTurnRate, 90.0 * kDegToRad, 1e-4);
        FR_REQUIRE_NEAR(tRex.chargeTurnRate, 90.0 * kDegToRad, 1e-4);
        FR_REQUIRE_NEAR(tRex.chargeContactRadius, 4.5, 1e-4);
        FR_REQUIRE_NEAR(tRex.sightRange, 100.0, 1e-4);
        FR_REQUIRE_NEAR(tRex.hearingRange, 100.0, 1e-4);
        FR_REQUIRE_NEAR(tRex.sleepDelaySeconds, 10.0, 1e-4);
        FR_REQUIRE_NEAR(tRex.attackDamage, 400.0, 1e-4);
    }

    // Delayed tranquilizer knockout (StunDelayTime) and species AttackDamage charge contact tests.
    {
        pp::ActorVitalState v{};
        v.maxHealth = 1000.0f;
        v.health = 1000.0f;
        v.sleepThreshold = 200.0f;
        v.sleepDecayPerSecond = 50.0f;
        v.sleepDurationSeconds = 12.0f;
        v.sleepDelaySeconds = 2.0f;
        const pp::ShotApplyResult hit1 = pp::applyShotPayload(v, pp::makeSleepShotPayload(250.0f));
        FR_REQUIRE(hit1.affected && !hit1.transitionedToAsleep);
        FR_REQUIRE(v.status == pp::ActorVitalStatus::Awake);
        FR_REQUIRE_NEAR(v.sleepMeter, 200.0, 1e-4);
        FR_REQUIRE_NEAR(v.sleepPendingSeconds, 2.0, 1e-4);

        FR_REQUIRE(!pp::stepActorVitalState(v, 0.75f));
        FR_REQUIRE(v.status == pp::ActorVitalStatus::Awake);
        FR_REQUIRE_NEAR(v.sleepMeter, 200.0, 1e-4); // no decay while pending
        FR_REQUIRE_NEAR(v.sleepPendingSeconds, 1.25, 1e-4);

        // Follow-up dart must not reset pending countdown.
        const pp::ShotApplyResult hit2 = pp::applyShotPayload(v, pp::makeSleepShotPayload(50.0f));
        FR_REQUIRE(hit2.affected && !hit2.transitionedToAsleep);
        FR_REQUIRE_NEAR(v.sleepPendingSeconds, 1.25, 1e-4);

        FR_REQUIRE(!pp::stepActorVitalState(v, 1.25f));
        FR_REQUIRE(v.status == pp::ActorVitalStatus::Asleep);
        FR_REQUIRE_NEAR(v.sleepPendingSeconds, 0.0, 1e-6);
        FR_REQUIRE_NEAR(v.sleepRemainingSeconds, 12.0, 1e-4);

        // FieldSession charge contact: fallback vs opt-in useSpeciesAttackDamage.
        auto flatGround = [](float, float) -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = pp::Point{0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::WildlifeSpeciesTuning charger{};
        charger.speciesId = 1u;
        charger.canCharge = true;
        charger.aggression = 1.0f;
        charger.chargeAggressionThreshold = 0.5f;
        charger.chargeTriggerRange = 20.0f;
        charger.chargeContactRadius = 3.0f;
        charger.chargeSpeed = 10.0f;
        charger.sightRange = 30.0f;
        charger.attackDamage = 250.0f;
        pp::FieldAnimalSpawn spawn{};
        spawn.actorId = 50u;
        spawn.position = pp::Point{0.0f, 0.0f, 1.5f};
        spawn.yawRadians = 3.14159265f;
        spawn.species = charger;

        pp::FieldSessionConfig sCfgFallback{};
        sCfgFallback.player.maxHealth = 1000.0f;
        sCfgFallback.player.chargeContactDamage = 35.0f;
        sCfgFallback.player.useSpeciesAttackDamage = false;
        sCfgFallback.mission.missionId = "dmg_fallback";
        sCfgFallback.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec dmgObj{};
        dmgObj.id = "survive";
        dmgObj.role = pp::ObjectiveRole::Required;
        dmgObj.targetCount = 1u;
        sCfgFallback.mission.objectives = {dmgObj};
        pp::FieldSession sessFb(sCfgFallback, {spawn});
        sessFb.placeAnimals(flatGround);
        if (auto* a = sessFb.findMutableAnimal(50u)) {
            pp::applyWildlifeShot(a->agent, pp::makeDamageShotPayload(1.0f), a->species,
                                  sCfgFallback.wildlife, pp::Point{0.0f, 1.6f, 0.0f}, true);
        }
        pp::FieldSessionInput cIn{};
        cIn.player.present = true;
        cIn.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
        cIn.player.eyePosition = pp::Point{0.0f, 1.6f, 0.0f};
        cIn.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
        float fbDmg = 0.0f;
        for (int i = 0; i < 40 && fbDmg == 0.0f; ++i) {
            const auto r = sessFb.step(cIn, 0.05f, flatGround);
            fbDmg = r.playerDamageTaken;
        }
        FR_REQUIRE_NEAR(fbDmg, 35.0, 1e-4);

        pp::FieldSessionConfig sCfgReal = sCfgFallback;
        sCfgReal.player.maxHealth = pp::kPlayerDefaultMaxHealthRaw;
        sCfgReal.player.useSpeciesAttackDamage = true;
        sCfgReal.player.useExeDamageScale = true;
        pp::FieldSession sessReal(sCfgReal, {spawn});
        sessReal.placeAnimals(flatGround);
        if (auto* a = sessReal.findMutableAnimal(50u)) {
            pp::applyWildlifeShot(a->agent, pp::makeDamageShotPayload(1.0f), a->species,
                                  sCfgReal.wildlife, pp::Point{0.0f, 1.6f, 0.0f}, true);
        }
        float realDmg = 0.0f;
        for (int i = 0; i < 40 && realDmg == 0.0f; ++i) {
            const auto r = sessReal.step(cIn, 0.05f, flatGround);
            realDmg = r.playerDamageTaken;
        }
        FR_REQUIRE_NEAR(realDmg, 250.0, 1e-4);
    }

    const pp::HuntSpawnResult tranqHunt =
        pp::spawnHuntDinosaurs(missions, dinos, map, "MissionSynthTranq", 0x24681357u);
    const auto tranqSum = verifyFieldRuntimeMission(
        walkRuntime, tranqHunt, *tranqSpec, dinos, "synthetic_nonlethal", true);
    FR_REQUIRE(tranqSum.objectiveCredited && tranqSum.usedWalkVantage &&
               tranqSum.finalStatus == pp::MissionStatus::Succeeded);

    // Determinism, reset, and FieldInputBridge trigger hysteresis / focus-loss gating.
    pp::WalkRuntime wA = pp::WalkRuntime::create(map, walkCfg);
    pp::WalkRuntime wB = pp::WalkRuntime::create(map, walkCfg);
    const pp::FieldRuntimeConfig cfg = makeTestRuntimeConfig();
    pp::FieldRuntime rtA = pp::FieldRuntime::create(wA, &lethalHunt, lethalSpec, &dinos, cfg);
    pp::FieldRuntime rtB = pp::FieldRuntime::create(wB, &lethalHunt, lethalSpec, &dinos, cfg);

    pp::FieldInputBridge bridge{};
    pp::input::Pad pad{};
    pad.connected = true;
    pad.lt = 0.8f;
    pad.buttons.set(pp::input::index(pp::input::Control::RB), true);
    const pp::FieldWeaponInput pad1 = bridge.updateWeapon({}, pad, true);
    FR_REQUIRE(pad1.aimHeld && !pad1.fireHeld);
    FR_REQUIRE_NEAR(pad1.zoomDelta, 1.0, 1e-6);
    pad.lt = 0.45f;
    const pp::FieldWeaponInput pad2 = bridge.updateWeapon({}, pad, true);
    FR_REQUIRE(pad2.aimHeld);
    FR_REQUIRE_NEAR(pad2.zoomDelta, 0.0, 1e-6);
    const pp::FieldWeaponInput unfocused = bridge.updateWeapon({}, pad, false);
    FR_REQUIRE(!unfocused.focused && !unfocused.aimHeld);

    // Focus-loss regression: FieldBridge::translateWalkActionInput must clear weapon.focused
    // and edge memory, and FieldRuntime::step must ignore stale moving/aiming inputs across
    // repeated unfocused ticks.
    {
        pp::FieldBridge actionBridge{};
        pp::input::WalkInput activeWalk{};
        activeWalk.forward = 1.0f;
        activeWalk.lookYawDeltaRad = 0.15f;
        activeWalk.sprint = true;
        pp::WalkActionInput activeActions{};
        activeActions.fireHeld = true;
        activeActions.aimHeld = true;
        activeActions.reloadHeld = true;
        activeActions.payloadSwitchDelta = 1;
        activeActions.mouseWheelNotches = 1;
        pp::input::Pad activePad{};
        activePad.connected = true;
        activePad.lt = 0.8f;
        activePad.rt = 0.8f;
        activePad.buttons.set(pp::input::index(pp::input::Control::RB), true);

        const pp::FieldActionBridgeOutput focusedOut =
            actionBridge.translateWalkActionInput(activeWalk, activeActions, activePad, true);
        FR_REQUIRE(focusedOut.tickInput.focused && focusedOut.tickInput.weapon.focused);
        FR_REQUIRE(focusedOut.tickInput.weapon.aimHeld && focusedOut.tickInput.weapon.fireHeld);
        FR_REQUIRE_NEAR(focusedOut.zoomDelta, 2.0, 1e-6);

        for (int i = 0; i < 3; ++i) {
            const pp::FieldActionBridgeOutput lostOut =
                actionBridge.translateWalkActionInput(activeWalk, activeActions, activePad, false);
            FR_REQUIRE(!lostOut.tickInput.focused && !lostOut.tickInput.weapon.focused);
            FR_REQUIRE(lostOut.tickInput.walk.forward == 0.0f &&
                       lostOut.tickInput.walk.right == 0.0f &&
                       lostOut.tickInput.walk.lookYawDeltaRad == 0.0f &&
                       lostOut.tickInput.walk.lookPitchDeltaRad == 0.0f &&
                       !lostOut.tickInput.walk.sprint && !lostOut.tickInput.walk.crouch);
            FR_REQUIRE(!lostOut.tickInput.weapon.fireHeld &&
                       !lostOut.tickInput.weapon.aimHeld &&
                       !lostOut.tickInput.weapon.reloadHeld);
            FR_REQUIRE_NEAR(lostOut.tickInput.weapon.zoomDelta, 0.0, 1e-6);
            FR_REQUIRE_NEAR(lostOut.zoomDelta, 0.0, 1e-6);
            FR_REQUIRE(lostOut.payloadSwitchDelta == 0);
        }

        // Regaining focus with RB still held emits a fresh rising zoom edge.
        pp::WalkActionInput quietActions{};
        quietActions.aimHeld = true;
        const pp::FieldActionBridgeOutput refocusOut =
            actionBridge.translateWalkActionInput({}, quietActions, activePad, true);
        FR_REQUIRE(refocusOut.tickInput.focused && refocusOut.tickInput.weapon.focused);
        FR_REQUIRE_NEAR(refocusOut.zoomDelta, 1.0, 1e-6);

        pp::WalkRuntime flWalk = pp::WalkRuntime::create(map, walkCfg);
        pp::FieldRuntime flRt = pp::FieldRuntime::create(flWalk, &lethalHunt, lethalSpec, &dinos, cfg);
        pp::FieldInputBridge flBridge{};
        pp::FieldTickResult activeTick{};
        for (int i = 0; i < 4; ++i) {
            pp::FieldTickInput in = flBridge.update(activeWalk, activePad, true);
            in.weapon.zoomDelta = (i == 0) ? 1.0f : 0.0f;
            activeTick = flRt.step(flWalk, in, 0.05f);
        }
        FR_REQUIRE(activeTick.sim.aiming && activeTick.sim.effectiveZoom > 1.5f);

        const pp::Point frozenFoot = activeTick.walk.footPosition;
        const float frozenYaw = activeTick.walk.flyPose.yaw;
        const float frozenPitch = activeTick.walk.flyPose.pitch;
        const std::uint64_t shotsBeforeLoss = flRt.stats().shotsFired;

        // Pass stale non-zero walk & weapon (with weapon.focused = true) while tick focused = false.
        pp::FieldTickInput staleUnfocused{};
        staleUnfocused.focused = false;
        staleUnfocused.walk = activeWalk;
        staleUnfocused.weapon.focused = true;
        staleUnfocused.weapon.aimHeld = true;
        staleUnfocused.weapon.fireHeld = true;
        staleUnfocused.weapon.reloadHeld = true;
        staleUnfocused.weapon.zoomDelta = 1.0f;

        pp::FieldTickResult lossTick{};
        for (int i = 0; i < 5; ++i) {
            lossTick = flRt.step(flWalk, staleUnfocused, 0.05f);
            FR_REQUIRE(!lossTick.sim.aiming);
            FR_REQUIRE(flRt.stats().shotsFired == shotsBeforeLoss);
            FR_REQUIRE(!lossTick.reloading);
            FR_REQUIRE_NEAR(lossTick.walk.footPosition.x, frozenFoot.x, 1e-6);
            FR_REQUIRE_NEAR(lossTick.walk.footPosition.z, frozenFoot.z, 1e-6);
            FR_REQUIRE_NEAR(lossTick.walk.flyPose.yaw, frozenYaw, 1e-6);
            FR_REQUIRE_NEAR(lossTick.walk.flyPose.pitch, frozenPitch, 1e-6);
        }
        FR_REQUIRE_NEAR(lossTick.sim.aimBlend, 0.0, 1e-5);
        FR_REQUIRE_NEAR(lossTick.sim.effectiveZoom, 1.0, 1e-5);

        // Refocus via bridge with trigger in hysteresis dead-band: must not re-latch aim or fire.
        const pp::FieldTickInput bridgeLoss = flBridge.update(activeWalk, activePad, false);
        FR_REQUIRE(!bridgeLoss.focused && !bridgeLoss.weapon.focused);
        pp::input::Pad midPad{};
        midPad.connected = true;
        midPad.lt = 0.45f;
        midPad.rt = 0.45f;
        const pp::FieldTickInput midRefocus = flBridge.update({}, midPad, true);
        FR_REQUIRE(midRefocus.focused && midRefocus.weapon.focused);
        FR_REQUIRE(!midRefocus.weapon.aimHeld && !midRefocus.weapon.fireHeld);
    }

    for (int i = 0; i < 40; ++i) {
        pp::FieldTickInput stepIn{};
        stepIn.walk.forward = (i < 10) ? 1.0f : 0.0f;
        stepIn.weapon.aimHeld = (i >= 5 && i < 15);
        (void)rtA.step(wA, stepIn, 0.1f);
        (void)rtB.step(wB, stepIn, 0.1f);
    }
    FR_REQUIRE(rtA.actors().size() == rtB.actors().size());
    for (std::size_t i = 0u; i < rtA.actors().size(); ++i) {
        FR_REQUIRE(floatBits(rtA.actors()[i].position.x) == floatBits(rtB.actors()[i].position.x) &&
                   floatBits(rtA.actors()[i].position.y) == floatBits(rtB.actors()[i].position.y) &&
                   floatBits(rtA.actors()[i].position.z) == floatBits(rtB.actors()[i].position.z) &&
                   floatBits(rtA.actors()[i].yawRadians) == floatBits(rtB.actors()[i].yawRadians));
    }
    const pp::ZoneWalkFrame resetFrame = wA.currentFrame();
    rtA.reset(&wA.sampler(), &resetFrame);
    FR_REQUIRE(rtA.stats().ticksExecuted == 0u && rtA.isActive());

    // Synthetic aim press/hold/release through zoomedVerticalFovDegrees and projection math.
    {
        pp::WalkRuntime aimWalk = pp::WalkRuntime::create(map, walkCfg);
        pp::FieldRuntime aimRt = pp::FieldRuntime::create(aimWalk, &lethalHunt, lethalSpec, &dinos, cfg);
        FR_REQUIRE(aimRt.hasSession() && aimRt.isActive());

        const double baseFovDeg = 60.0;
        const double baseFovRad = baseFovDeg * (kPi / 180.0);
        const float aspect = 16.0f / 9.0f;
        const float nearZ = 1.0f;
        const float farZ = 1000.0f;

        auto makePerspFromDeg = [&](double fovDeg) -> pp::PerspectiveParams {
            pp::PerspectiveParams p{};
            p.verticalFovRadians = static_cast<float>(fovDeg * (kPi / 180.0));
            p.aspectRatio = aspect;
            p.nearPlane = nearZ;
            p.farPlane = farZ;
            p.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
            return p;
        };

        const double initialFovDeg = aimRt.zoomedVerticalFovDegrees(baseFovDeg);
        FR_REQUIRE_NEAR(initialFovDeg, baseFovDeg, 1e-4);
        const pp::PerspectiveParams basePersp = makePerspFromDeg(initialFovDeg);
        const pp::Matrix baseProj = pp::makePerspectiveMatrix(basePersp);

        const float probeZ = 10.0f;
        const double baseTanHalfFov = std::tan(0.5 * baseFovRad);
        const pp::Point probePoint{
            static_cast<float>(0.3 * static_cast<double>(probeZ) * baseTanHalfFov * static_cast<double>(aspect)),
            static_cast<float>(0.3 * static_cast<double>(probeZ) * baseTanHalfFov),
            probeZ,
        };
        const pp::ClipPoint baseClip = pp::transformToClip(probePoint, baseProj);
        FR_REQUIRE(pp::isInsideClipVolume(baseClip));
        const pp::Point baseNdc = pp::perspectiveDivide(baseClip);

        const float dt = 0.05f;
        const double transitionSec = std::max(0.0, static_cast<double>(aimRt.session().weaponConfig().aimTransitionSeconds));
        const int transitionSteps = std::max(1, static_cast<int>(std::ceil(transitionSec / static_cast<double>(dt))) + 2);

        pp::FieldInputBridge aimBridge{};
        pp::input::Pad aimPad{};
        aimPad.connected = true;

        // Press.
        aimPad.lt = 1.0f;
        const pp::FieldTickInput pressIn = aimBridge.update({}, aimPad, true);
        FR_REQUIRE(pressIn.weapon.aimHeld);
        pp::FieldTickResult aimRes = aimRt.step(aimWalk, pressIn, dt);

        // Hold until transition completes.
        for (int i = 0; i < transitionSteps; ++i) {
            const pp::FieldTickInput holdIn = aimBridge.update({}, aimPad, true);
            FR_REQUIRE(holdIn.weapon.aimHeld);
            aimRes = aimRt.step(aimWalk, holdIn, dt);
        }
        FR_REQUIRE(aimRes.sim.aiming);
        FR_REQUIRE(aimRt.effectiveZoom() > 1.0f);

        const double aimedFovDeg = aimRt.zoomedVerticalFovDegrees(baseFovDeg);
        FR_REQUIRE(std::isfinite(aimedFovDeg) && aimedFovDeg > 0.0 && aimedFovDeg < baseFovDeg);
        const pp::PerspectiveParams zoomedFromSession = aimRt.zoomedPerspective(basePersp);
        FR_REQUIRE_NEAR(static_cast<double>(zoomedFromSession.verticalFovRadians),
                        aimedFovDeg * (kPi / 180.0), 1e-5);

        const pp::PerspectiveParams aimedPersp = makePerspFromDeg(aimedFovDeg);
        const pp::Matrix aimedProj = pp::makePerspectiveMatrix(aimedPersp);
        FR_REQUIRE(aimedProj[0][0] > baseProj[0][0]);
        FR_REQUIRE(aimedProj[1][1] > baseProj[1][1]);

        const pp::ClipPoint aimedClip = pp::transformToClip(probePoint, aimedProj);
        FR_REQUIRE(aimedClip.w > 0.0f);
        const pp::Point aimedNdc = pp::perspectiveDivide(aimedClip);
        FR_REQUIRE(aimedNdc.x > baseNdc.x);
        FR_REQUIRE(aimedNdc.y > baseNdc.y);

        const double aimedTanHalfFov = std::tan(0.5 * static_cast<double>(aimedPersp.verticalFovRadians));
        const double expectedScale = baseTanHalfFov / aimedTanHalfFov;
        FR_REQUIRE_NEAR(static_cast<double>(aimedNdc.x) / static_cast<double>(baseNdc.x), expectedScale, 1e-4);
        FR_REQUIRE_NEAR(static_cast<double>(aimedNdc.y) / static_cast<double>(baseNdc.y), expectedScale, 1e-4);

        // A point strictly between zoomed and baseline vertical frustum extents is visible at hip and clipped under zoom.
        const double midYRatio = 0.5 * (1.0 + aimedTanHalfFov / baseTanHalfFov);
        const pp::Point edgePoint{
            0.0f,
            static_cast<float>(midYRatio * static_cast<double>(probeZ) * baseTanHalfFov),
            probeZ,
        };
        FR_REQUIRE(pp::isInsideClipVolume(pp::transformToClip(edgePoint, baseProj)));
        FR_REQUIRE(!pp::isInsideClipVolume(pp::transformToClip(edgePoint, aimedProj)));

        // Release and wait for restoration.
        aimPad.lt = 0.0f;
        pp::FieldTickResult releaseRes{};
        for (int i = 0; i < transitionSteps; ++i) {
            const pp::FieldTickInput releaseIn = aimBridge.update({}, aimPad, true);
            FR_REQUIRE(!releaseIn.weapon.aimHeld);
            releaseRes = aimRt.step(aimWalk, releaseIn, dt);
        }
        FR_REQUIRE(!releaseRes.sim.aiming);
        FR_REQUIRE_NEAR(static_cast<double>(aimRt.effectiveZoom()), 1.0, 1e-5);

        const double restoredFovDeg = aimRt.zoomedVerticalFovDegrees(baseFovDeg);
        FR_REQUIRE_NEAR(restoredFovDeg, baseFovDeg, 1e-4);
        const pp::PerspectiveParams restoredPersp = makePerspFromDeg(restoredFovDeg);
        const pp::Matrix restoredProj = pp::makePerspectiveMatrix(restoredPersp);
        FR_REQUIRE_NEAR(static_cast<double>(restoredProj[0][0]), static_cast<double>(baseProj[0][0]), 1e-4);
        FR_REQUIRE_NEAR(static_cast<double>(restoredProj[1][1]), static_cast<double>(baseProj[1][1]), 1e-4);

        const pp::ClipPoint restoredClip = pp::transformToClip(probePoint, restoredProj);
        FR_REQUIRE(pp::isInsideClipVolume(restoredClip));
        const pp::Point restoredNdc = pp::perspectiveDivide(restoredClip);
        FR_REQUIRE_NEAR(static_cast<double>(restoredNdc.x), static_cast<double>(baseNdc.x), 1e-4);
        FR_REQUIRE_NEAR(static_cast<double>(restoredNdc.y), static_cast<double>(baseNdc.y), 1e-4);
        FR_REQUIRE(pp::isInsideClipVolume(pp::transformToClip(edgePoint, restoredProj)));
    }

    // Regression: FieldBridge aim/zoom vs payload arbitration, saturating wheel deltas,
    // FieldRuntime::buildFrameView aim-camera sync across focus loss, and WalkRuntime
    // deterministic elapsedSeconds matching clamped step dt.
    {
        pp::FieldBridge arbBridge{};
        pp::WalkActionConfig defaultActCfg{};
        pp::input::Pad rbPad{};
        rbPad.connected = true;
        rbPad.buttons.set(pp::input::index(pp::input::Control::RB), true);

        // Aim held: wheel +1 and RB rising edge route to zoom without switching payload.
        pp::WalkActionInput aimedActions{};
        aimedActions.aimHeld = true;
        aimedActions.mouseWheelNotches = 1;
        aimedActions.payloadSwitchDelta = 2; // WalkDevice sum of wheel (+1) and RB (+1)
        const pp::FieldActionBridgeOutput aimedOut =
            arbBridge.translateWalkActionInput({}, aimedActions, rbPad, true, defaultActCfg);
        FR_REQUIRE_NEAR(aimedOut.zoomDelta, 2.0, 1e-6);
        FR_REQUIRE(aimedOut.payloadSwitchDelta == 0);

        // Extreme signed int wheel notches saturate instead of overflowing.
        pp::WalkActionInput extremeActions{};
        extremeActions.aimHeld = true;
        extremeActions.mouseWheelNotches = (std::numeric_limits<std::int32_t>::min)();
        extremeActions.payloadSwitchDelta = (std::numeric_limits<std::int32_t>::min)();
        const pp::FieldActionBridgeOutput extremeOut =
            arbBridge.translateWalkActionInput({}, extremeActions, {}, true, defaultActCfg);
        FR_REQUIRE(extremeOut.payloadSwitchDelta == 0);
        FR_REQUIRE_NEAR(extremeOut.zoomDelta,
                        static_cast<double>((std::numeric_limits<std::int32_t>::min)()), 1.0);

        // Un-aimed: wheel/RB stay payload switches with zero zoomDelta.
        pp::WalkActionInput hipActions{};
        hipActions.aimHeld = false;
        hipActions.mouseWheelNotches = 1;
        hipActions.payloadSwitchDelta = 2;
        const pp::FieldActionBridgeOutput hipOut =
            arbBridge.translateWalkActionInput({}, hipActions, rbPad, true, defaultActCfg);
        FR_REQUIRE_NEAR(hipOut.zoomDelta, 0.0, 1e-6);
        FR_REQUIRE(hipOut.payloadSwitchDelta == 2);

        // Aim-camera sync via FieldRuntime::buildFrameView across hip, zoomed aim, and focus loss.
        pp::WalkRuntime syncWalk = pp::WalkRuntime::create(map, walkCfg);
        pp::FieldRuntime syncRt = pp::FieldRuntime::create(syncWalk, &lethalHunt, lethalSpec, &dinos, cfg);
        pp::BoundaryViewFogConfig fogCfg{};
        fogCfg.original = pp::BoundaryFogRange{50.0f, 120.0f, 150.0f};
        fogCfg.custom = pp::BoundaryFogRange{80.0f, 200.0f, 240.0f};
        fogCfg.color = {0.5f, 0.5f, 0.5f};
        fogCfg.blendWidth = 10.0f;
        const pp::BoundaryFogPolicy fogPolicy(
            pp::BoundaryZonePolygon({{0.0f, 0.0f}, {1024.0f, 0.0f}, {1024.0f, 1024.0f}, {0.0f, 1024.0f}}),
            fogCfg,
            10.0f);

        const double baseFovDeg = 60.0;
        const pp::WalkFrameView baseView =
            syncRt.buildFrameView(syncWalk.currentFrame(), fogPolicy, 1280u, 720u, baseFovDeg, 512.0);
        FR_REQUIRE_NEAR(static_cast<double>(baseView.perspective.verticalFovRadians),
                        baseFovDeg * (kPi / 180.0), 1e-5);

        pp::FieldTickResult zoomedTick{};
        for (int i = 0; i < 4; ++i) {
            pp::FieldTickInput aimIn{};
            aimIn.weapon.aimHeld = true;
            aimIn.weapon.zoomDelta = (i == 0) ? 1.0f : 0.0f;
            zoomedTick = syncRt.step(syncWalk, aimIn, 0.05f);
        }
        const pp::WalkFrameView zoomedView =
            syncRt.buildFrameView(zoomedTick.walk, fogPolicy, 1280u, 720u, baseFovDeg, 512.0);
        const double expectedZoomFovRad =
            syncRt.zoomedVerticalFovDegrees(baseFovDeg) * (kPi / 180.0);
        FR_REQUIRE_NEAR(static_cast<double>(zoomedView.perspective.verticalFovRadians),
                        expectedZoomFovRad, 1e-5);
        FR_REQUIRE(zoomedView.matrices.projection[1][1] > baseView.matrices.projection[1][1]);
        const double expectedHorizonZoom =
            0.5 + 0.5 * std::tan(static_cast<double>(zoomedTick.walk.flyPose.pitch)) /
                      std::tan(0.5 * static_cast<double>(zoomedView.perspective.verticalFovRadians));
        FR_REQUIRE_NEAR(zoomedView.horizonY, expectedHorizonZoom, 1e-5);

        const pp::Point preLossEye = zoomedTick.walk.cameraPose.eye;
        pp::FieldTickInput staleLoss{};
        staleLoss.focused = false;
        staleLoss.walk.forward = 1.0f;
        staleLoss.walk.lookYawDeltaRad = 0.25f;
        staleLoss.weapon.focused = true;
        staleLoss.weapon.aimHeld = true;
        staleLoss.weapon.zoomDelta = 1.0f;
        pp::FieldTickResult afterLoss{};
        for (int i = 0; i < 5; ++i) {
            afterLoss = syncRt.step(syncWalk, staleLoss, 0.05f);
        }
        const pp::WalkFrameView lossView =
            syncRt.buildFrameView(afterLoss.walk, fogPolicy, 1280u, 720u, baseFovDeg, 512.0);
        FR_REQUIRE_NEAR(static_cast<double>(lossView.perspective.verticalFovRadians),
                        static_cast<double>(baseView.perspective.verticalFovRadians), 1e-5);
        FR_REQUIRE_NEAR(static_cast<double>(lossView.matrices.projection[1][1]),
                        static_cast<double>(baseView.matrices.projection[1][1]), 1e-4);
        FR_REQUIRE_NEAR(lossView.cameraPose.eye.x, preLossEye.x, 1e-6);
        FR_REQUIRE_NEAR(lossView.cameraPose.eye.z, preLossEye.z, 1e-6);

        // WalkRuntime deterministic elapsedSeconds must reflect clamped step dt.
        pp::WalkRuntimeConfig slowCfg = walkCfg;
        slowCfg.deterministicHz = 2.0; // fixedDt = 0.5s > default GroundWalkConfig::maxStepDtSeconds
        pp::WalkRuntime slowWalk = pp::WalkRuntime::create(map, slowCfg);
        const pp::ZoneWalkFrame slowFrame = slowWalk.runDeterministicForward(0.5);
        FR_REQUIRE(slowWalk.stats().stepsExecuted == 1u);
        FR_REQUIRE_NEAR(slowWalk.stats().elapsedSeconds,
                        static_cast<double>(slowFrame.walk.step.clampedDtSeconds), 1e-6);

        // Regression: FieldBridge::recordTickEffects must distinguish wall (requested) dt from
        // simulated (clamped, unfrozen) dt across stepLive, runDeterministicForward, and frozen
        // mission-end ticks.
        {
            pp::WalkRuntime capWalk = pp::WalkRuntime::create(map, slowCfg);
            const pp::ActorPlaybackScene emptyPlayback{};
            pp::FieldBridgeConfig capBridgeCfg{};
            capBridgeCfg.runtime = cfg;
            capBridgeCfg.runtime.session.maxDtSeconds = 0.08f;
            capBridgeCfg.enableReticle = false;

            pp::FieldBridge capBridge = pp::FieldBridge::create(
                capWalk, emptyPlayback, lethalHunt, lethalSpec, &dinos, capBridgeCfg);

            // 1) stepLive with oversized wall dt (0.5s > session cap 0.08s).
            const pp::FieldTickResult liveCapTick =
                capBridge.stepLive(capWalk, {}, {}, {}, true, 0.5f);
            FR_REQUIRE(!liveCapTick.sim.simulationFrozen);
            FR_REQUIRE_NEAR(static_cast<double>(liveCapTick.sim.clampedDtSeconds), 0.08, 1e-6);
            FR_REQUIRE_NEAR(capBridge.stats().wallElapsedSeconds, 0.5, 1e-6);
            FR_REQUIRE_NEAR(capBridge.stats().simulatedElapsedSeconds, 0.08, 1e-6);
            FR_REQUIRE_NEAR(capBridge.runtime().stats().elapsedSeconds, 0.08, 1e-6);
            FR_REQUIRE_NEAR(capWalk.stats().elapsedSeconds,
                            static_cast<double>(liveCapTick.walk.walk.step.clampedDtSeconds), 1e-6);

            // 2) runDeterministicForward with deterministicHz=2.0 (fixedDt=0.5s > cap 0.08s).
            const pp::FieldTickResult detCapTick = capBridge.runDeterministicForward(capWalk, 0.5);
            FR_REQUIRE(!detCapTick.sim.simulationFrozen);
            FR_REQUIRE_NEAR(static_cast<double>(detCapTick.sim.clampedDtSeconds), 0.08, 1e-6);
            FR_REQUIRE_NEAR(capBridge.stats().wallElapsedSeconds, 1.0, 1e-6);
            FR_REQUIRE_NEAR(capBridge.stats().simulatedElapsedSeconds, 0.16, 1e-6);
            FR_REQUIRE_NEAR(capBridge.runtime().stats().elapsedSeconds, 0.16, 1e-6);
            FR_REQUIRE_NEAR(capWalk.stats().elapsedSeconds,
                            static_cast<double>(liveCapTick.walk.walk.step.clampedDtSeconds) +
                                static_cast<double>(detCapTick.walk.walk.step.clampedDtSeconds),
                            1e-6);

            // 3) After mission ends and simulation freezes, wall time advances while simulated time stays flat.
            pp::FieldRuntime& mutableRt = const_cast<pp::FieldRuntime&>(capBridge.runtime());
            FR_REQUIRE(mutableRt.abortMission("synthetic cap-dt freeze"));

            const double simBeforeFreeze = capBridge.stats().simulatedElapsedSeconds;
            const double wallBeforeFreeze = capBridge.stats().wallElapsedSeconds;
            const pp::FieldTickResult frozenTick =
                capBridge.stepLive(capWalk, {}, {}, {}, true, 0.25f);
            FR_REQUIRE(frozenTick.sim.simulationFrozen);
            FR_REQUIRE_NEAR(capBridge.stats().wallElapsedSeconds, wallBeforeFreeze + 0.25, 1e-6);
            FR_REQUIRE_NEAR(capBridge.stats().simulatedElapsedSeconds, simBeforeFreeze, 1e-6);
            FR_REQUIRE_NEAR(capBridge.runtime().stats().elapsedSeconds, simBeforeFreeze, 1e-6);

            std::ostringstream bridgeLog;
            capBridge.logSummary(bridgeLog, "cap_dt_test");
            FR_REQUIRE(bridgeLog.str().find("wall_elapsed_seconds=") != std::string::npos);
            FR_REQUIRE(bridgeLog.str().find("sim_elapsed_seconds=") != std::string::npos);
        }

        // Synthetic FieldBridge projectile binding (Projectiles.sss -> FieldBridgeConfig -> setPayloadMode / setProjectile).
        {
            constexpr const char* kProjSss = R"sss(
object Projectile
{
    set SpreadAngle 0.0
    set SpreadShots 1
    set Velocity 1000
    set Deceleration 5
    set Drift 0.05
    set DropAcceleration 40
    set DmgType 1
}
object RifleProj:Projectile
{
    set Velocity 900
    set DmgHeadMin 400
    set DmgHeadMax 500
    set DmgType 1
}
object RailProj:Projectile
{
    set IsRailgun 1
    set Velocity 2000
    set DmgHeadMin 1000
    set DmgHeadMax 2000
    set DmgType 1
}
object ShotgunProj:Projectile
{
    set Velocity 1500
    set SpreadAngle 3.0
    set SpreadShots 5
    set DmgHeadMin 60
    set DmgHeadMax 80
    set DmgType 1
}
object TrankProj:Projectile
{
    set Velocity 250
    set DmgHeadMin 175
    set DmgHeadMax 275
    set DmgType 2
}
object TrankRifleProj:Projectile
{
    set Velocity 900
    set DmgHeadMin 250
    set DmgHeadMax 350
    set DmgType 2
}
object FoamProj:Projectile
{
    set DmgHeadMin 2
    set DmgHeadMax 3
    set DmgType 4
}
)sss";

            const pp::ProjectileScript projScript = pp::parseProjectileScript(kProjSss);
            pp::FieldBridgeConfig bCfg{};
            bCfg.enableReticle = false;
            FR_REQUIRE(pp::applyProjectileScriptToBridgeConfig(bCfg, projScript, "RifleProj", "TrankProj"));
            FR_REQUIRE(bCfg.damageProjectile.has_value() && bCfg.sleepProjectile.has_value());

            pp::WalkRuntime projWalk = pp::WalkRuntime::create(map, walkCfg);
            const pp::ActorPlaybackScene emptyPlayback{};
            const pp::HuntSpawnResult emptyHunt{};
            pp::FieldBridge bridge = pp::FieldBridge::create(
                projWalk, emptyPlayback, emptyHunt, nullptr, nullptr, bCfg);

            const auto& initCfg = bridge.runtime().session().weaponConfig();
            FR_REQUIRE(bridge.payloadMode() == pp::FieldWeaponPayloadMode::Damage);
            FR_REQUIRE(initCfg.payload.mode == pp::ShotEffectMode::Damage);
            FR_REQUIRE_NEAR(initCfg.payload.healthDamage, 450.0, 1e-6);
            FR_REQUIRE_NEAR(initCfg.projectileVelocity, 900.0, 1e-6);

            // Switching to Sleep binds TrankProj (225 sleep dose, 250 m/s) instead of shell 50.0f.
            FR_REQUIRE(bridge.setPayloadMode(pp::FieldWeaponPayloadMode::Sleep));
            const auto& sleepCfg = bridge.runtime().session().weaponConfig();
            FR_REQUIRE(bridge.payloadMode() == pp::FieldWeaponPayloadMode::Sleep);
            FR_REQUIRE_NEAR(sleepCfg.payload.sleepDose, 225.0, 1e-6);
            FR_REQUIRE_NEAR(sleepCfg.projectileVelocity, 250.0, 1e-6);

            // Explicit setProjectile switches to TrankRifleProj, RailProj, and ShotgunProj; rejects FoamProj.
            FR_REQUIRE(bridge.setProjectile(*projScript.findById("TrankRifleProj"), 0.5f));
            FR_REQUIRE(bridge.payloadMode() == pp::FieldWeaponPayloadMode::Sleep);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().payload.sleepDose, 300.0, 1e-6);
            FR_REQUIRE(bridge.runtime().session().weaponConfig().equipmentMode == 1);
            FR_REQUIRE(bridge.runtime().session().weaponConfig().magazineCapacity == 3u);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().fireIntervalSeconds, 2.0, 1e-6);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().reloadDurationSeconds, 3.0, 1e-6);

            FR_REQUIRE(bridge.setProjectile(*projScript.findById("RailProj"), 0.5f));
            FR_REQUIRE(bridge.payloadMode() == pp::FieldWeaponPayloadMode::Damage);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().payload.healthDamage, 1500.0, 1e-6);
            FR_REQUIRE(bridge.runtime().session().weaponConfig().equipmentMode == 0);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().chargeCost, 1.0, 1e-6);

            FR_REQUIRE(bridge.setProjectile(*projScript.findById("ShotgunProj"), 0.5f));
            FR_REQUIRE(bridge.runtime().session().weaponConfig().spreadShots == 5u);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().spreadAngleDeg, 3.0, 1e-6);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().payload.healthDamage, 70.0, 1e-6);
            FR_REQUIRE(bridge.runtime().session().weaponConfig().equipmentMode == 1);
            FR_REQUIRE(bridge.runtime().session().weaponConfig().magazineCapacity == 7u);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().fireIntervalSeconds, 0.75, 1e-6);
            // v1.0.9: 7 shells x 0.45s/shell + 0.25s pump cockDelay = 3.40s full shotgun reload.
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().reloadDurationSeconds, 3.40, 1e-5);

            FR_REQUIRE(bridge.setProjectile(*projScript.findById("FoamProj"), 0.5f));
            FR_REQUIRE(bridge.runtime().session().weaponConfig().payload.mode == pp::ShotEffectMode::Foam);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().payload.foamDose, 2.5, 1e-6);
            FR_REQUIRE(bridge.runtime().session().weaponConfig().magazineCapacity == 10u);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().reloadDurationSeconds, 4.5, 1e-6);

            // Direct applyOriginalWeaponSpec by class name, projectile name, and unknown key.
            FR_REQUIRE(bridge.applyOriginalWeaponSpec("SDWRifle", true));
            FR_REQUIRE(bridge.runtime().session().weaponConfig().magazineCapacity == 5u);
            FR_REQUIRE(bridge.runtime().session().weaponState().ammoInMagazine == 5u);
            FR_REQUIRE(bridge.applyOriginalWeaponSpec("ShrinkProj", true));
            FR_REQUIRE(bridge.runtime().session().weaponConfig().equipmentMode == 0);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponConfig().chargeCost, 0.2, 1e-6);
            FR_REQUIRE_NEAR(bridge.runtime().session().weaponState().chargeValue, 1.0, 1e-6);
            FR_REQUIRE(!bridge.applyOriginalWeaponSpec("NoSuchWeapon", true));
        }
    }

    {
        pp::AnimatedActorState actor;
        auto& mesh = actor.batches.emplace_back().pmb.batch;
        mesh.texture.bound = true;
        mesh.texture.id = 7;
        mesh.vertices = {{{0,0,1},0,0}, {{1,0,1},1,0}, {{0,1,1},0,1}};
        mesh.indices = {0,1,2};
        pp::ActorDamageMap map;
        map[7].push_back({5.f, {{0,0}, {0.3f,0}, {0.3f,0.3f}, {0,0.3f}}});
        FR_REQUIRE(pp::actorHitScale(map, actor, {0.2f,0.2f,0}, {0,0,1}) == 5.f);
        FR_REQUIRE(pp::actorHitScale(map, actor, {0.6f,0.2f,0}, {0,0,1}) == 1.f);
    }
    // Regression: ActorPlaybackScene public path on an original synthetic 1-triangle clip at
    // 0, 0.5, and 1.0 seconds (CPU fake submitter, no GPU). Verifies transformed vertex motion
    // matches expected interpolation and repeated evaluations at the same timestamp are stable.
    {
        pp::ActorPlaybackScene playback = pp_test::makeAnimatedTriangle();
        FR_REQUIRE(playback.actorCount() == 1u && playback.animatedActorCount() == 1u);
        FR_REQUIRE(playback.uniqueModelsCached() == 1u && playback.diskReadsAtBuild() == 1u);
        FR_REQUIRE(playback.actors()[0].clip.resolvedName == "stand");

        auto sampleTransformed = [&](double t) -> std::array<pp::Point, 3> {
            playback.evaluateAtTime(t);
            playback.updateFrame(pp::identityMatrix(), pp::Point{0.0f, 0.0f, 0.0f});
            std::size_t submitted = 0u;
            std::array<pp::Point, 3> out{};
            playback.forEachVisibleBatchWhile(
                pp::ModelPassFilter::OpaqueOnly,
                [&](const pp::PlacedModelBatch& b) -> bool {
                    FR_REQUIRE(b.batch.vertices.size() == 3u);
                    for (std::size_t i = 0u; i < 3u; ++i) {
                        out[i] = pp::transformPoint(b.batch.vertices[i].position, b.batch.world);
                    }
                    ++submitted;
                    return true;
                });
            FR_REQUIRE(submitted == 1u);
            return out;
        };

        auto requirePtsNear = [&](const std::array<pp::Point, 3>& actual,
                                  const std::array<pp::Point, 3>& expected) {
            for (std::size_t i = 0u; i < 3u; ++i) {
                FR_REQUIRE_NEAR(actual[i].x, expected[i].x, 1e-5);
                FR_REQUIRE_NEAR(actual[i].y, expected[i].y, 1e-5);
                FR_REQUIRE_NEAR(actual[i].z, expected[i].z, 1e-5);
            }
        };

        auto requirePtsExact = [&](const std::array<pp::Point, 3>& a,
                                   const std::array<pp::Point, 3>& b) {
            for (std::size_t i = 0u; i < 3u; ++i) {
                FR_REQUIRE(floatBits(a[i].x) == floatBits(b[i].x));
                FR_REQUIRE(floatBits(a[i].y) == floatBits(b[i].y));
                FR_REQUIRE(floatBits(a[i].z) == floatBits(b[i].z));
            }
        };

        const std::array<pp::Point, 3> expected0{{
            {0.1f, 0.0f, 0.5f}, {0.3f, 0.0f, 0.5f}, {0.1f, 0.2f, 0.5f},
        }};
        const std::array<pp::Point, 3> expected05{{
            {0.1f, 0.1f, 0.5f}, {0.3f, 0.1f, 0.5f}, {0.1f, 0.4f, 0.5f},
        }};
        const std::array<pp::Point, 3> expected1{{
            {0.1f, 0.2f, 0.5f}, {0.3f, 0.2f, 0.5f}, {0.1f, 0.6f, 0.5f},
        }};

        const auto v0a = sampleTransformed(0.0);
        const auto v0b = sampleTransformed(0.0);
        requirePtsNear(v0a, expected0);
        requirePtsExact(v0a, v0b);

        const auto v05a = sampleTransformed(0.5);
        const auto v05b = sampleTransformed(0.5);
        requirePtsNear(v05a, expected05);
        requirePtsExact(v05a, v05b);

        const auto v1a = sampleTransformed(1.0);
        const auto v1b = sampleTransformed(1.0);
        requirePtsNear(v1a, expected1);
        requirePtsExact(v1a, v1b);

        FR_REQUIRE(v0a[2].y < v05a[2].y && v05a[2].y < v1a[2].y);

        // applyActorBatchTransform must recompute worldBounds immediately so unchanged-pose
        // frames (advance(0.0)) keep valid bounds instead of leaving hasWorldBounds == false.
        {
            const pp::Matrix* initW = playback.actorInitialWorld(0u);
            FR_REQUIRE(initW != nullptr);
            pp::Matrix shifted = *initW;
            shifted[3][0] += 10.0f;
            shifted[3][1] += 2.5f;
            shifted[3][2] -= 4.0f;
            const pp::Point newOrigin{shifted[3][0], shifted[3][1], shifted[3][2]};
            playback.applyActorBatchTransform(0u, shifted, newOrigin);
            playback.advance(0.0);
            FR_REQUIRE(playback.actors()[0].batches[0].hasWorldBounds);
            const pp::Bounds& wb = playback.actors()[0].batches[0].worldBounds;
            FR_REQUIRE_NEAR(wb.min.x, 10.1f, 1e-4);
            FR_REQUIRE_NEAR(wb.min.y, 2.7f, 1e-4);
            FR_REQUIRE_NEAR(wb.min.z, -3.5f, 1e-4);
            playback.applyActorBatchTransform(0u, *initW, pp::Point{(*initW)[3][0], (*initW)[3][1], (*initW)[3][2]});
        }
        // Repeating t=0.0 after advancing to 1.0 must reproduce exact t=0.0 vertices.
        requirePtsExact(sampleTransformed(0.0), v0a);
    }

    // Multi-pellet spread hits in FieldSession: one trigger pull damages two adjacent animals.
    {
        pp::FieldSessionConfig sCfg{};
        sCfg.weapon.spreadAngleDeg = 10.0f;
        sCfg.weapon.spreadShots = 5u;
        sCfg.weapon.payload = pp::makeDamageShotPayload(60.0f, false);
        sCfg.weapon.maxRange = 80.0f;
        pp::FieldObjectiveSpec req{};
        req.id = "spread_test";
        req.role = pp::ObjectiveRole::Required;
        req.filter.speciesTag = "Utahraptor";
        req.outcomeReq = pp::ObjectiveOutcomeReq::Any;
        req.targetCount = 2u;
        sCfg.mission.objectives.push_back(req);

        pp::FieldAnimalSpawn a1{};
        a1.actorId = 201u;
        a1.position = {1.75f, 0.0f, 20.0f};
        a1.identity.speciesTag = "Utahraptor";
        a1.species.maxHealth = 200.0f;
        a1.species.halfExtents = {0.4f, 1.0f, 0.4f};
        pp::FieldAnimalSpawn a2{};
        a2.actorId = 202u;
        a2.position = {-1.75f, 0.0f, 20.0f};
        a2.identity.speciesTag = "Utahraptor";
        a2.species.maxHealth = 200.0f;
        a2.species.halfExtents = {0.4f, 1.0f, 0.4f};

        pp::FieldSession sess(sCfg, {a1, a2});
        FR_REQUIRE(sess.isValid());
        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::FieldSessionInput inp{};
        inp.player.present = true;
        inp.player.footPosition = {0.0f, 0.0f, 0.0f};
        inp.player.eyePosition = {0.0f, 1.0f, 0.0f};
        inp.player.aimDirection = {0.0f, 0.0f, 1.0f};
        inp.weapon.focused = true;
        inp.weapon.fireHeld = true;

        const auto stepRes = sess.step(inp, 0.0f, flatGround);
        FR_REQUIRE(stepRes.weapon.fired && stepRes.weapon.pelletShots.size() == 5u);
        FR_REQUIRE(stepRes.shotHitAnimal);
        const auto* hit1 = sess.findAnimal(201u);
        const auto* hit2 = sess.findAnimal(202u);
        FR_REQUIRE(hit1 != nullptr && hit2 != nullptr);
        FR_REQUIRE(hit1->timesHit >= 1u && hit2->timesHit >= 1u);
        FR_REQUIRE_NEAR(hit1->agent.vitals.health, 140.0, 1e-5);
        FR_REQUIRE_NEAR(hit2->agent.vitals.health, 140.0, 1e-5);
    }

    // 14. Dinosaurs.sss MaxScentRange wiring and downwind/upwind/calm/crosswind scent perception.
    {
        pp::HuntDinosaurSpawn sp{};
        sp.species = pp::DinosaurSpecies::Utahraptor;
        sp.sex = pp::DinosaurSex::Male;
        sp.randFactor = 0.5f;
        pp::DinosaurSpec spec{};
        spec.maxScentRange = pp::parseDinosaurStatRange("00440:00460:00440:00460:00440:00460:00440:00460");
        const pp::WildlifeSpeciesTuning tuned = pp::makeDefaultSpeciesTuning(sp, &spec, nullptr, 12);
        FR_REQUIRE_NEAR(tuned.scentRange, 450.0, 1e-4);

        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };

        pp::WildlifeSpeciesTuning st{};
        st.sightRange = 10.0f;
        st.hearingRange = 10.0f;
        st.scentRange = 450.0f;
        st.scentAwarenessRate = 0.45f;

        pp::WildlifePlayerStimulus stim{};
        stim.present = true;
        stim.position = {0.0f, 1.0f, 0.0f};
        stim.scentLevel = 1.0f;
        stim.lineOfSightBlocked = true;

        pp::WildlifeMissionTuning windMission{};
        windMission.windDirection = {0.0f, 0.0f, 1.0f}; // Blowing toward +Z
        windMission.windStrength = 1.0f;
        windMission.scentRangeScale = 1.0f;

        // Downwind at z=+90m -> detected (signal = 1 - 90/450 = 0.8 -> awareness gain > 0).
        auto downwind = pp::makeWildlifeAgent(301u, {0.0f, 0.0f, 90.0f}, 0.0f, 1u, st, windMission);
        const auto dwRes = pp::stepWildlifeAgent(downwind, stim, 0.1f, st, windMission, flatGround);
        FR_REQUIRE(dwRes.smelledPlayer);
        FR_REQUIRE(!dwRes.sawPlayer && !dwRes.heardPlayer);
        FR_REQUIRE_NEAR(dwRes.scentSignal, 0.8, 1e-3);
        FR_REQUIRE(downwind.awareness > 0.0f);
        FR_REQUIRE(downwind.hasLastStimulus);

        // Upwind at z=-90m -> not detected.
        auto upwind = pp::makeWildlifeAgent(302u, {0.0f, 0.0f, -90.0f}, 0.0f, 2u, st, windMission);
        const auto uwRes = pp::stepWildlifeAgent(upwind, stim, 0.1f, st, windMission, flatGround);
        FR_REQUIRE(!uwRes.smelledPlayer);
        FR_REQUIRE_NEAR(uwRes.scentSignal, 0.0, 1e-6);

        // Crosswind at x=+90m, z=0 -> not detected.
        auto crosswind = pp::makeWildlifeAgent(303u, {90.0f, 0.0f, 0.0f}, 0.0f, 3u, st, windMission);
        const auto cwRes = pp::stepWildlifeAgent(crosswind, stim, 0.1f, st, windMission, flatGround);
        FR_REQUIRE(!cwRes.smelledPlayer);
        FR_REQUIRE_NEAR(cwRes.scentSignal, 0.0, 1e-6);

        // Out of downwind range at z=+460m -> not detected.
        auto farDownwind = pp::makeWildlifeAgent(304u, {0.0f, 0.0f, 460.0f}, 0.0f, 4u, st, windMission);
        const auto farRes = pp::stepWildlifeAgent(farDownwind, stim, 0.1f, st, windMission, flatGround);
        FR_REQUIRE(!farRes.smelledPlayer);
        FR_REQUIRE_NEAR(farRes.scentSignal, 0.0, 1e-6);

        // Calm wind -> not detected even at z=+90m.
        pp::WildlifeMissionTuning calmMission = windMission;
        calmMission.windDirection = {0.0f, 0.0f, 0.0f};
        auto calmAgent = pp::makeWildlifeAgent(305u, {0.0f, 0.0f, 90.0f}, 0.0f, 5u, st, calmMission);
        const auto calmRes = pp::stepWildlifeAgent(calmAgent, stim, 0.1f, st, calmMission, flatGround);
        FR_REQUIRE(!calmRes.smelledPlayer);
        FR_REQUIRE_NEAR(calmRes.scentSignal, 0.0, 1e-6);

        // Scaled scentLevel (0.5 -> eff range 225m): z=+250m misses, z=+90m hits with signal 0.6.
        pp::WildlifePlayerStimulus halfScent = stim;
        halfScent.scentLevel = 0.5f;
        auto halfNear = pp::makeWildlifeAgent(306u, {0.0f, 0.0f, 90.0f}, 0.0f, 6u, st, windMission);
        const auto hnRes = pp::stepWildlifeAgent(halfNear, halfScent, 0.1f, st, windMission, flatGround);
        FR_REQUIRE(hnRes.smelledPlayer);
        FR_REQUIRE_NEAR(hnRes.scentSignal, 1.0 - (90.0 / 225.0), 1e-3);
        auto halfFar = pp::makeWildlifeAgent(307u, {0.0f, 0.0f, 250.0f}, 0.0f, 7u, st, windMission);
        const auto hfRes = pp::stepWildlifeAgent(halfFar, halfScent, 0.1f, st, windMission, flatGround);
        FR_REQUIRE(!hfRes.smelledPlayer);
    }

    // 15. Dinosaurs.sss FoamPoints, ShrinkPct & emotion reaction parsing + immobilization in wildlife.
    {
        const std::string dinoText = R"(
object Dinosaur {
    set FoamPoints "00005:00006:00005:00006:00005:00006:00005:00006"
    set ShrinkPct  "00090:00110:00090:00110:00090:00110:00090:00110"
}
object TRex:Dinosaur {
    set Carnivore true
    set FoamPoints "00007:00008:00007:00008:00007:00008:00007:00008"
    set AngerReaction "Strike"
    set HungerReaction "Sprint"
}
object Triceratops:Dinosaur {
    set AngerReaction "Stampede:Scatter:Strike"
    set WaryReaction "Defend"
    set HungerReaction "Graze"
}
)";
        const pp::DinosaurScript parsed = pp::parseDinosaurScript(dinoText);
        const pp::DinosaurSpec* trex = parsed.findByName("TRex");
        const pp::DinosaurSpec* trike = parsed.findByName("Triceratops");
        FR_REQUIRE(trex != nullptr && trike != nullptr);
        FR_REQUIRE(trex->foamPoints.valid && trex->shrinkPct.valid);
        FR_REQUIRE_NEAR(trex->foamPoints.interpolate(12.0f, pp::DinosaurSex::Male, 0.5f), 7.5, 1e-5);
        FR_REQUIRE_NEAR(trex->shrinkPct.interpolate(12.0f, pp::DinosaurSex::Male, 0.5f), 100.0, 1e-5);
        FR_REQUIRE(trex->angerReactions.size() == 1u && trex->angerReactions[0] == "Strike");
        FR_REQUIRE(trex->hungerReactions.size() == 1u && trex->hungerReactions[0] == "Sprint");
        FR_REQUIRE(trike->angerReactions.size() == 3u && trike->angerReactions[0] == "Stampede" &&
                   trike->angerReactions[1] == "Scatter" && trike->angerReactions[2] == "Strike");
        FR_REQUIRE(trike->waryReactions.size() == 1u && trike->waryReactions[0] == "Defend");
        FR_REQUIRE(trike->hungerReactions.size() == 1u && trike->hungerReactions[0] == "Graze");

        pp::HuntDinosaurSpawn sp{};
        sp.species = pp::DinosaurSpecies::TRex;
        sp.sex = pp::DinosaurSex::Male;
        sp.randFactor = 0.5f;
        const pp::WildlifeSpeciesTuning wt = pp::makeDefaultSpeciesTuning(sp, trex, nullptr, 12);
        FR_REQUIRE_NEAR(wt.foamThreshold, 7.5, 1e-5);
        FR_REQUIRE_NEAR(wt.shrinkPct, 100.0, 1e-5);

        pp::WildlifeMissionTuning mt{};
        pp::WildlifeAgent agent = pp::makeWildlifeAgent(1u, pp::Point{0.0f, 0.0f, 0.0f}, 0.0f, 42u, wt, mt);
        FR_REQUIRE_NEAR(agent.vitals.foamThreshold, 7.5, 1e-5);
        FR_REQUIRE_NEAR(agent.vitals.shrinkPct, 100.0, 1e-5);
        const auto foamRes = pp::applyShotPayload(agent.vitals, pp::makeFoamShotPayload(8.0f));
        FR_REQUIRE(foamRes.transitionedToFoamed && agent.vitals.foamed);
        const auto flatGround = [](float, float) noexcept {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::WildlifePlayerStimulus stim{};
        stim.present = true;
        stim.position = pp::Point{0.0f, 0.0f, 5.0f};
        pp::stepWildlifeAgent(agent, stim, 0.25f, wt, mt, flatGround);
        FR_REQUIRE_NEAR(agent.velocity.x, 0.0, 1e-6);
        FR_REQUIRE_NEAR(agent.velocity.z, 0.0, 1e-6);
    }

    // 16. Dinosaurs.sss emotion reaction wiring (defensive herbivores charge) & shrinkScale hitbox/matrix scaling.
    {
        const std::string dinoText = R"(
object Dinosaur {
    set FoamPoints "00005:00006:00005:00006:00005:00006:00005:00006"
    set ShrinkPct  "00100:00100:00100:00100:00100:00100:00100:00100"
}
object Herbivore:Dinosaur {
    set HungerReaction "Graze"
}
object Gastonia:Herbivore {
}
object Triceratops:Herbivore {
    set AngerReaction "Stampede:Scatter:Strike"
    set WaryReaction "Defend"
}
object TRex:Dinosaur {
    set Carnivore true
    set AngerReaction "Strike"
    set HungerReaction "Sprint"
}
)";
        const pp::DinosaurScript parsed = pp::parseDinosaurScript(dinoText);
        const pp::DinosaurSpec* gastonia = parsed.findByName("Gastonia");
        const pp::DinosaurSpec* trike = parsed.findByName("Triceratops");
        const pp::DinosaurSpec* trex = parsed.findByName("TRex");
        FR_REQUIRE(gastonia != nullptr && trike != nullptr && trex != nullptr);

        pp::FieldSpeciesTuningPolicy policy{};
        pp::HuntDinosaurSpawn spTrike{};
        spTrike.species = pp::DinosaurSpecies::Triceratops;
        const pp::WildlifeSpeciesTuning wtTrike = pp::makeDefaultSpeciesTuning(spTrike, trike, nullptr, 12, policy);
        FR_REQUIRE(wtTrike.hasReactionProfile);
        FR_REQUIRE(wtTrike.canCharge && wtTrike.canDefend && wtTrike.canStampede && wtTrike.canScatter &&
                   wtTrike.prefersChargeOnAnger && wtTrike.canFlee);
        FR_REQUIRE_NEAR(wtTrike.aggression, policy.predatorAggression, 1e-6);

        pp::HuntDinosaurSpawn spGast{};
        spGast.species = pp::DinosaurSpecies::Gastonia;
        const pp::WildlifeSpeciesTuning wtGast = pp::makeDefaultSpeciesTuning(spGast, gastonia, nullptr, 12, policy);
        FR_REQUIRE(wtGast.hasReactionProfile);
        FR_REQUIRE(!wtGast.canCharge && !wtGast.canDefend && !wtGast.prefersChargeOnAnger && wtGast.canFlee);
        FR_REQUIRE_NEAR(wtGast.aggression, policy.preyAggression, 1e-6);

        pp::HuntDinosaurSpawn spTrex{};
        spTrex.species = pp::DinosaurSpecies::TRex;
        const pp::WildlifeSpeciesTuning wtTrex = pp::makeDefaultSpeciesTuning(spTrex, trex, nullptr, 12, policy);
        FR_REQUIRE(wtTrex.hasReactionProfile && wtTrex.canCharge && wtTrex.prefersChargeOnAnger && !wtTrex.canDefend);

        // Shrink scales hitbox symmetrically with bottom anchored at agent.position.y.
        pp::WildlifeSpeciesTuning wtShrink = wtTrex;
        wtShrink.halfExtents = pp::Point{2.0f, 3.0f, 4.0f};
        wtShrink.shrinkPct = 100.0f;
        pp::WildlifeAgent sAgent = pp::makeWildlifeAgent(2u, pp::Point{10.0f, 5.0f, 20.0f}, 0.0f, 7u, wtShrink);
        const pp::Bounds fullBox = pp::wildlifeWorldBounds(sAgent, wtShrink);
        FR_REQUIRE_NEAR(fullBox.min.y, 5.0, 1e-5);
        FR_REQUIRE_NEAR(fullBox.max.y, 11.0, 1e-5);

        const auto shrinkRes = pp::applyShotPayload(sAgent.vitals, pp::makeShrinkShotPayload(100.0f));
        FR_REQUIRE(shrinkRes.affected);
        FR_REQUIRE_NEAR(sAgent.vitals.shrinkScale, 0.1, 1e-5);
        const pp::Bounds shrunkBox = pp::wildlifeWorldBounds(sAgent, wtShrink);
        FR_REQUIRE_NEAR(shrunkBox.min.y, 5.0, 1e-5); // feet stay grounded
        FR_REQUIRE_NEAR(shrunkBox.max.y, 5.6, 1e-5); // 5.0 + 2 * (3.0 * 0.1)
        FR_REQUIRE_NEAR(shrunkBox.max.x - shrunkBox.min.x, 0.4, 1e-5); // 2 * (2.0 * 0.1)
        FR_REQUIRE_NEAR(shrunkBox.max.z - shrunkBox.min.z, 0.8, 1e-5); // 2 * (4.0 * 0.1)

        // computeFieldActorWorldMatrix scales basis by shrinkScale while keeping pivot anchored.
        pp::FieldActorSyncState sync{};
        sync.initialPosition = pp::Point{10.0f, 5.0f, 20.0f};
        sync.position = pp::Point{10.0f, 5.0f, 20.0f};
        sync.shrinkScale = 0.25f;
        pp::Matrix initW = pp::identityMatrix();
        initW[3][0] = 10.0f;
        initW[3][1] = 5.0f;
        initW[3][2] = 20.0f;
        const pp::Matrix shrunkW = pp::computeFieldActorWorldMatrix(initW, sync, 1.0f);
        FR_REQUIRE_NEAR(shrunkW[0][0], 0.25, 1e-5);
        FR_REQUIRE_NEAR(shrunkW[1][1], 0.25, 1e-5);
        FR_REQUIRE_NEAR(shrunkW[2][2], 0.25, 1e-5);
        FR_REQUIRE_NEAR(shrunkW[3][0], 10.0, 1e-5);
        FR_REQUIRE_NEAR(shrunkW[3][1], 5.0, 1e-5);
        FR_REQUIRE_NEAR(shrunkW[3][2], 20.0, 1e-5);
    }

    // 17. Dinosaurs.sss FearPain / AngerPain / HerdRadius & herd-wide Stampede / Scatter / Surround coordination.
    {
        const std::string dinoText = R"(
object Dinosaur {
    set HerdRadius "00030:00040:00030:00040:00030:00040:00030:00040"
    set FearPain   "00000:00000:00000:00000:00000:00000:00000:00000"
    set AngerPain  "00000:00000:00000:00000:00000:00000:00000:00000"
}
object Troodon:Dinosaur {
    set Carnivore true
    set AngerPain      "01000:02000:01000:02000:01000:02000:01000:02000"
    set AngerReaction  "Strike"
    set HungerReaction "Surround:SoloStrike"
}
object Triceratops:Dinosaur {
    set AngerPain      "01000:02000:01000:02000:01000:02000:01000:02000"
    set AngerReaction  "Stampede:Scatter:Strike"
    set WaryReaction   "Defend"
}
object Gastonia:Dinosaur {
    set FearPain       "01500:02000:01500:02000:01500:02000:01500:02000"
    set AngerReaction  "Scatter"
}
)";
        const pp::DinosaurScript parsed = pp::parseDinosaurScript(dinoText);
        const pp::DinosaurSpec* trooSpec = parsed.findByName("Troodon");
        const pp::DinosaurSpec* trikeSpec = parsed.findByName("Triceratops");
        const pp::DinosaurSpec* gasSpec = parsed.findByName("Gastonia");
        FR_REQUIRE(trooSpec != nullptr && trikeSpec != nullptr && gasSpec != nullptr);
        FR_REQUIRE(trooSpec->herdRadiusRange.valid && trooSpec->angerPain.valid && trooSpec->fearPain.valid);

        pp::HuntDinosaurSpawn spTroo{};
        spTroo.species = pp::DinosaurSpecies::Troodon;
        spTroo.sex = pp::DinosaurSex::Female;
        spTroo.randFactor = 0.0f;
        const pp::WildlifeSpeciesTuning wtTroo = pp::makeDefaultSpeciesTuning(spTroo, trooSpec, nullptr, 12);
        FR_REQUIRE_NEAR(wtTroo.herdRadius, 30.0, 1e-4);
        FR_REQUIRE_NEAR(wtTroo.angerPain, 1000.0, 1e-4);
        FR_REQUIRE_NEAR(wtTroo.fearPain, 0.0, 1e-4);
        FR_REQUIRE(wtTroo.canSurround && wtTroo.canCharge);

        pp::HuntDinosaurSpawn spGas{};
        spGas.species = pp::DinosaurSpecies::Gastonia;
        spGas.sex = pp::DinosaurSex::Female;
        spGas.randFactor = 0.0f;
        const pp::WildlifeSpeciesTuning wtGas = pp::makeDefaultSpeciesTuning(spGas, gasSpec, nullptr, 12);
        FR_REQUIRE_NEAR(wtGas.fearPain, 1500.0, 1e-4);
        FR_REQUIRE_NEAR(wtGas.angerPain, 0.0, 1e-4);
        FR_REQUIRE(wtGas.canScatter);

        // Pain bias: FearPain > AngerPain makes even a charge-capable agent flee when shot.
        pp::WildlifeSpeciesTuning wtCautious = wtTroo;
        wtCautious.fearPain = 1500.0f;
        wtCautious.angerPain = 0.0f;
        wtCautious.canFlee = true;
        wtCautious.canCharge = true;
        wtCautious.aggression = 1.0f;
        pp::WildlifeMissionTuning mt{};
        pp::WildlifeAgent cautious = pp::makeWildlifeAgent(1u, pp::Point{0.0f, 0.0f, 10.0f}, 0.0f, 1u, wtCautious, mt);
        const auto cautHit = pp::applyWildlifeShot(
            cautious, pp::makeDamageShotPayload(10.0f), wtCautious, mt, pp::Point{0.0f, 1.0f, 0.0f}, true);
        FR_REQUIRE(cautHit.provoked && cautious.behavior == pp::WildlifeBehaviorState::Flee);

        // Herd Surround propagation & FieldSession integration.
        pp::FieldSessionConfig sCfg{};
        sCfg.weapon.payload = pp::makeDamageShotPayload(10.0f, false);
        sCfg.weapon.maxRange = 80.0f;
        pp::FieldObjectiveSpec obj{};
        obj.id = "pack_test";
        obj.role = pp::ObjectiveRole::Required;
        obj.filter.speciesTag = "Troodon";
        obj.targetCount = 3u;
        sCfg.mission.objectives.push_back(obj);

        auto makeSpawn = [&](pp::ActorId id, pp::Point pos) {
            pp::FieldAnimalSpawn fs{};
            fs.actorId = id;
            fs.position = pos;
            fs.identity.speciesTag = "Troodon";
            fs.species = wtTroo;
            fs.species.chargeTriggerRange = 40.0f;
            fs.species.halfExtents = pp::Point{1.0f, 1.5f, 1.0f};
            return fs;
        };
        // Actor 301 is directly ahead; 302 is within herdRadius (30m); 303 is outside (50m).
        pp::FieldSession sess(sCfg, {
            makeSpawn(301u, pp::Point{0.0f, 0.0f, 20.0f}),
            makeSpawn(302u, pp::Point{10.0f, 0.0f, 20.0f}),
            makeSpawn(303u, pp::Point{50.0f, 0.0f, 20.0f}),
        });
        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::FieldSessionInput sIn{};
        sIn.player.present = true;
        sIn.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
        sIn.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
        sIn.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
        sIn.weapon.focused = true;
        sIn.weapon.fireHeld = true;
        const auto sRes = sess.step(sIn, 0.05f, flatGround);
        FR_REQUIRE(sRes.shotHitAnimal && sRes.hitAnimalId == 301u);
        const auto* a1 = sess.findAnimal(301u);
        const auto* a2 = sess.findAnimal(302u);
        const auto* a3 = sess.findAnimal(303u);
        FR_REQUIRE(a1 != nullptr && a2 != nullptr && a3 != nullptr);
        FR_REQUIRE(a1->agent.behavior == pp::WildlifeBehaviorState::Charge);
        FR_REQUIRE(a2->agent.behavior == pp::WildlifeBehaviorState::Charge);
        FR_REQUIRE(a3->agent.behavior != pp::WildlifeBehaviorState::Charge);
        // Two-member Surround assigns 0 and pi flank offsets.
        FR_REQUIRE_NEAR(std::abs(a2->agent.surroundAngleOffsetRadians), 3.14159265, 1e-4);

        // Herd Scatter propagation: shooting one Gastonia scatters nearby herd mate into Flee.
        pp::WildlifeSpeciesTuning wtScat = wtGas;
        wtScat.canFlee = true;
        wtScat.canCharge = false;
        std::vector<pp::WildlifeAgent> herd{
            pp::makeWildlifeAgent(10u, pp::Point{0.0f, 0.0f, 10.0f}, 0.0f, 1u, wtScat, mt),
            pp::makeWildlifeAgent(11u, pp::Point{12.0f, 0.0f, 10.0f}, 0.0f, 2u, wtScat, mt),
            pp::makeWildlifeAgent(12u, pp::Point{45.0f, 0.0f, 10.0f}, 0.0f, 3u, wtScat, mt),
        };
        const std::size_t notified = pp::propagateWildlifeHerdReaction(
            0u, herd.size(), pp::Point{0.0f, 1.0f, 0.0f}, true, mt,
            [&](std::size_t idx) -> pp::WildlifeAgent& { return herd[idx]; },
            [&](std::size_t) -> const pp::WildlifeSpeciesTuning& { return wtScat; });
        FR_REQUIRE(notified == 1u);
        FR_REQUIRE(herd[1].behavior == pp::WildlifeBehaviorState::Flee);
        FR_REQUIRE(herd[2].behavior != pp::WildlifeBehaviorState::Flee);
    }

    // 18. Equip.sss typed loader, CoverScent stimulus helper, and Dinosaurs.sss DeathDropSoundDelay / TreeColDistance / weapon emotion modifiers.
    {
        const std::string equipText = R"(
object CallBox {
    set Name "Call Box"
    set Price 2500
    set Range 100
    set Stun 100
    set Ammo 100
    set BaseEpisode 1
    set SubEpisode 1
    set SSMSource "ModelFiles"
    set SSMClass "Equipment"
    set SSMName "Callbox"
    set SSMScale 1.15
}
object Binoculars {
    set Name "Binoculars"
    set Price 300
    set Range 100
    set Stun 100
    set Ammo 100
    set BaseEpisode 1
    set SubEpisode 1
    set SSMName "Binoculars"
    set SSMScale 3.0
}
object WeaponScope {
    set Name "Weapon Scope"
    set Price 4000
    set BaseEpisode 2
    set SubEpisode 1
    set SSMName "Scope"
    set SSMScale 2.5
}
object CoverScent {
    set Name "Cover Scent"
    set Price 2500
    set BaseEpisode 5
    set SubEpisode 1
    set SSMName "CoverScent"
    set SSMScale 1.8
}
object MappingDevice {
    set Name "Mapping Device"
    set Price 0
    set BaseEpisode 4
    set SubEpisode 1
    set SSMName "TSU"
    set SSMScale 1.0
}
)";
        const pp::EquipmentScript eq = pp::parseEquipmentScript(equipText);
        FR_REQUIRE(eq.items.size() == 5u);
        const pp::EquipmentSpec* cover = eq.findByKind(pp::EquipmentKind::CoverScent);
        const pp::EquipmentSpec* scope = eq.findByKind(pp::EquipmentKind::WeaponScope);
        const pp::EquipmentSpec* binocs = eq.findById("Binoculars");
        const pp::EquipmentSpec* mapDev = eq.findByKind(pp::EquipmentKind::MappingDevice);
        const pp::EquipmentSpec* callBox = eq.findByKind(pp::EquipmentKind::CallBox);
        FR_REQUIRE(cover != nullptr && cover->reducesPlayerScent && !cover->isOptics && cover->ui.baseEpisode == 5);
        FR_REQUIRE(scope != nullptr && scope->isOptics && scope->attachesToWeapon && scope->ui.price == 4000);
        FR_REQUIRE(binocs != nullptr && binocs->isOptics && !binocs->attachesToWeapon && binocs->ui.uiRangeBar == 100);
        FR_REQUIRE(mapDev != nullptr && mapDev->showsOverheadMap && mapDev->ui.price == 0);
        FR_REQUIRE(callBox != nullptr && callBox->emitsDinoCall);
        FR_REQUIRE_NEAR(callBox->ui.ssmScale, 1.15, 1e-6);

        pp::WildlifePlayerStimulus stim{};
        stim.scentLevel = 1.0f;
        pp::applyCoverScentToStimulus(stim, false);
        FR_REQUIRE_NEAR(stim.scentLevel, 1.0, 1e-6);
        pp::applyCoverScentToStimulus(stim, cover->reducesPlayerScent);
        FR_REQUIRE_NEAR(stim.scentLevel, pp::kOriginalCoverScentMultiplier, 1e-6);
        FR_REQUIRE_NEAR(stim.scentLevel, 0.0, 1e-6);

        // Weather script (weather.sss) typed loader & inheritance check.
        const std::string weatherText = R"(
object Weather {
    set Thunder00 "0.0:1.0:[Weather:thunder01]"
    set Lightning00 "Model_Misc:Other:Lightning1"
    set Element00 "WeatherElementRain"
}
object WeatherElement {
    set MinElements 0
    set MaxElements 0
    set BoxSize 32
    set LoopMinVolume -10000
    set IsSprite 1
    set LineHead "0,0,0"
    set LineTailTint 255
}
object WeatherElementRain:WeatherElement {
    set MapTagName "MapAllowRain"
    set MinElements 80
    set MaxElements 240
    set BoxSize 4
    set FallRate 9.0
    set LoopSound "Ambient:rain"
    set LoopMinVolume -2000
    set HasThunder 1
    set IsWet 1
    set VoiceClass "rain"
    set LineHead "120,120,150"
    set LineTail "120,120,120"
    set LineTailTint 90
    set IsSprite 0
    set IntensityRange 32
}
object WeatherElementSnow:WeatherElement {
    set MapTagName "MapAllowSnow"
    set MinElements 120
    set MaxElements 350
    set FallRate 0.7
    set TextureScale 0.08
    set IsSprite 1
}
)";
        const pp::WeatherScript ws = pp::parseWeatherScript(weatherText);
        FR_REQUIRE(ws.diagnostics.empty());
        FR_REQUIRE(ws.hasWeatherObject);
        FR_REQUIRE(ws.weather.thunderCues.size() == 1u);
        FR_REQUIRE_NEAR(ws.weather.thunderCues[0].minPrecipitation, 0.0, 1e-6);
        FR_REQUIRE_NEAR(ws.weather.thunderCues[0].maxPrecipitation, 1.0, 1e-6);
        FR_REQUIRE(ws.weather.thunderCues[0].soundRef == "[Weather:thunder01]");
        FR_REQUIRE(ws.weather.lightningModels.size() == 1u);
        FR_REQUIRE(ws.weather.elementNames.size() == 1u);
        const pp::WeatherElementSpec* rain = ws.findElementByMapTag("MapAllowRain");
        FR_REQUIRE(rain != nullptr && rain->minElements == 80 && rain->maxElements == 240);
        FR_REQUIRE_NEAR(rain->fallRate, 9.0, 1e-5);
        FR_REQUIRE(rain->hasThunder && rain->isWet && !rain->isSprite);
        FR_REQUIRE(rain->loopMinVolume == -2000 && rain->intensityRange == 32);
        FR_REQUIRE(rain->lineHead.r == 120u && rain->lineHead.g == 120u && rain->lineHead.b == 150u);
        FR_REQUIRE(rain->lineTailTint == 90u);
        const pp::WeatherElementSpec* snow = ws.findElementByMapTag("MapAllowSnow");
        FR_REQUIRE(snow != nullptr && snow->isSprite && !snow->hasThunder && !snow->isWet);
        FR_REQUIRE(snow->loopMinVolume == -10000); // inherited from WeatherElement
        FR_REQUIRE_NEAR(snow->textureScale, 0.08, 1e-5);

        const std::string dinoText = R"(
object Dinosaur {
    set DeathDropSoundDelay 0.5
    set TreeColDistance 6.0
    set FearAnyGun   "00000:00000:00000:00000:00000:00000:00000:00000"
    set FearShotgun  "00000:00000:00000:00000:00000:00000:00000:00000"
    set AngerRailGun "00000:00000:00000:00000:00000:00000:00000:00000"
}
object Gastonia:Dinosaur {
    set DeathDropSoundDelay 0.25
    set FearAnyGun   "01500:02000:01500:02000:01500:02000:01500:02000"
    set FearSonicGun "01500:02000:01500:02000:01500:02000:01500:02000"
}
object Styracosaurus:Dinosaur {
    set FearShotgun      "00000:00000:00000:00000:00300:00600:00300:00600"
    set AngerElectronRod "01300:01500:01300:01500:01300:01500:01300:01500"
}
object TRex:Dinosaur {
    set DeathDropSoundDelay 2.95
    set TreeColDistance 14.0
    set AngerRailGun "01500:02000:01500:02000:01500:02000:01500:02000"
}
)";
        const pp::DinosaurScript ds = pp::parseDinosaurScript(dinoText);
        const pp::DinosaurSpec* gas = ds.findByName("Gastonia");
        const pp::DinosaurSpec* sty = ds.findByName("Styracosaurus");
        const pp::DinosaurSpec* trex = ds.findByName("TRex");
        FR_REQUIRE(gas != nullptr && sty != nullptr && trex != nullptr);
        FR_REQUIRE(gas->hasDeathDropSoundDelay && gas->hasTreeColDistance);
        FR_REQUIRE_NEAR(gas->deathDropSoundDelay, 0.25, 1e-5);
        FR_REQUIRE_NEAR(gas->treeColDistance, 6.0, 1e-5); // inherited from Dinosaur base
        FR_REQUIRE(gas->fearAnyGun.valid && gas->fearSonicGun.valid);
        FR_REQUIRE_NEAR(gas->fearAnyGun.interpolate(12, pp::DinosaurSex::Female, 0.0f), 1500.0, 1e-4);
        FR_REQUIRE_NEAR(sty->fearShotgun.interpolate(12, pp::DinosaurSex::Female, 0.0f), 0.0, 1e-4);
        FR_REQUIRE_NEAR(sty->fearShotgun.interpolate(20, pp::DinosaurSex::Female, 1.0f), 600.0, 1e-4);
        FR_REQUIRE_NEAR(sty->angerElectronRod.interpolate(12, pp::DinosaurSex::Male, 0.0f), 1300.0, 1e-4);
        FR_REQUIRE_NEAR(trex->deathDropSoundDelay, 2.95, 1e-5);
        FR_REQUIRE_NEAR(trex->treeColDistance, 14.0, 1e-5);
        FR_REQUIRE_NEAR(trex->angerRailGun.interpolate(12, pp::DinosaurSex::Male, 1.0f), 2000.0, 1e-4);

        pp::HuntDinosaurSpawn spTrex{};
        spTrex.species = pp::DinosaurSpecies::TRex;
        spTrex.randFactor = 0.5f;
        const pp::WildlifeSpeciesTuning wtTrex = pp::makeDefaultSpeciesTuning(spTrex, trex, nullptr, 12);
        FR_REQUIRE_NEAR(wtTrex.deathDropSoundDelay, 2.95, 1e-5);
        FR_REQUIRE_NEAR(wtTrex.treeColDistance, 14.0, 1e-5);
        const auto trexRailMods = pp::resolveWildlifeWeaponEmotion(wtTrex, pp::WildlifeGunKind::RailGun);
        FR_REQUIRE_NEAR(trexRailMods.anger, 1750.0, 1e-4);
        FR_REQUIRE_NEAR(trexRailMods.fear, 0.0, 1e-4);

        pp::HuntDinosaurSpawn spGas{};
        spGas.species = pp::DinosaurSpecies::Gastonia;
        spGas.randFactor = 0.5f;
        const pp::WildlifeSpeciesTuning wtGas = pp::makeDefaultSpeciesTuning(spGas, gas, nullptr, 12);
        const auto gasSonicMods = pp::resolveWildlifeWeaponEmotion(wtGas, pp::WildlifeGunKind::SonicGun);
        FR_REQUIRE_NEAR(gasSonicMods.fear, 1750.0, 1e-4); // max(AnyGun=1750, SonicGun=1750)

        pp::HuntDinosaurSpawn spSty{};
        spSty.species = pp::DinosaurSpecies::Styracosaurus;
        spSty.randFactor = 1.0f;
        const pp::WildlifeSpeciesTuning wtStyDay = pp::makeDefaultSpeciesTuning(spSty, sty, nullptr, 12);
        const pp::WildlifeSpeciesTuning wtStyNight = pp::makeDefaultSpeciesTuning(spSty, sty, nullptr, 20);
        FR_REQUIRE_NEAR(pp::resolveWildlifeWeaponEmotion(wtStyDay, pp::WildlifeGunKind::Shotgun).fear, 0.0, 1e-4);
        FR_REQUIRE_NEAR(pp::resolveWildlifeWeaponEmotion(wtStyNight, pp::WildlifeGunKind::Shotgun).fear, 600.0, 1e-4);
        FR_REQUIRE_NEAR(pp::resolveWildlifeWeaponEmotion(wtStyNight, pp::WildlifeGunKind::ElectronRod).anger, 1500.0, 1e-4);

        // Verify fieldGunKindFromProjectileId mapping.
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("TrankProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::TranqPistol));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("ShotgunProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::Shotgun));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("SonicProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::SonicGun));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("SonicVisible") == static_cast<std::uint8_t>(pp::WildlifeGunKind::SonicGun));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("ElectroProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::ElectronRod));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("ElectronProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::ElectronRod));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("TrankRifleProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::TranqRifle));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("ShrinkProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::ShrinkRay));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("FoamProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::FoamGun));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("RifleProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::Rifle));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("StasisProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::StasisGun));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("RailProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::RailGun));
        FR_REQUIRE(pp::fieldGunKindFromProjectileId("UnknownProj") == static_cast<std::uint8_t>(pp::WildlifeGunKind::AnyGun));

        // Verify FieldSession gunshot impulse routes weapon gunKind into wildlife emotion bias.
        // Styracosaurus at night with Shotgun (FearShotgun = 600 > 0) should flee even though canCharge = true.
        {
            pp::WildlifeSpeciesTuning styNight = wtStyNight;
            styNight.canCharge = true;
            styNight.canFlee = true;
            styNight.aggression = 0.75f;
            styNight.hearingRange = 50.0f;
            styNight.impulseAwarenessGain = 1.0f;
            styNight.threatThreshold = 0.5f;
            styNight.chargeTriggerRange = 40.0f;

            pp::FieldSessionConfig sCfg{};
            pp::FieldObjectiveSpec obj{};
            obj.id = "obj_test";
            obj.label = "Test";
            obj.role = pp::ObjectiveRole::Required;
            obj.outcomeReq = pp::ObjectiveOutcomeReq::Any;
            obj.targetCount = 1u;
            obj.reward = 100;
            sCfg.mission.objectives.push_back(std::move(obj));
            sCfg.weapon.payload = pp::makeDamageShotPayload(25.0f);
            sCfg.weapon.gunKind = static_cast<std::uint8_t>(pp::WildlifeGunKind::Shotgun);
            sCfg.weapon.fireIntervalSeconds = 0.1f;
            sCfg.weapon.magazineCapacity = 5u;
            sCfg.player.gunshotAlertsWildlife = true;
            sCfg.player.gunshotImpulseNoise = 2.0f;

            pp::FieldAnimalSpawn sp{};
            sp.actorId = 700u;
            sp.position = pp::Point{0.0f, 0.0f, 20.0f};
            sp.species = styNight;
            pp::FieldSession sess(sCfg, {sp});

            pp::FieldSessionInput in{};
            in.player.present = true;
            in.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
            in.player.eyePosition = pp::Point{0.0f, 1.6f, 0.0f};
            in.player.aimDirection = pp::Point{1.0f, 0.0f, 0.0f}; // fire away from animal to test impulse only
            in.weapon.focused = true;
            in.weapon.fireHeld = true;

            const auto flatGround = [](float, float) {
                pp::GroundSample g{};
                g.valid = true;
                g.groundY = 0.0f;
                g.hasNormal = true;
                g.normal = pp::Point{0.0f, 1.0f, 0.0f};
                return g;
            };
            const auto stepRes = sess.step(in, 0.05f, flatGround);
            FR_REQUIRE(stepRes.weapon.fired && !stepRes.shotHitAnimal);
            FR_REQUIRE(stepRes.animalSteps.size() == 1u);
            FR_REQUIRE(stepRes.animalSteps[0].wildlife.heardImpulse);
            FR_REQUIRE(stepRes.animalSteps[0].newBehavior == pp::WildlifeBehaviorState::Flee);

            // Switch to ElectronRod (AngerElectronRod = 1500 > 0) on a fresh session -> Charge.
            sCfg.weapon.gunKind = static_cast<std::uint8_t>(pp::WildlifeGunKind::ElectronRod);
            pp::FieldSession sessAnger(sCfg, {sp});
            const auto stepAnger = sessAnger.step(in, 0.05f, flatGround);
            FR_REQUIRE(stepAnger.weapon.fired && !stepAnger.shotHitAnimal);
            FR_REQUIRE(stepAnger.animalSteps.size() == 1u);
            FR_REQUIRE(stepAnger.animalSteps[0].wildlife.heardImpulse);
            FR_REQUIRE(stepAnger.animalSteps[0].newBehavior == pp::WildlifeBehaviorState::Charge);
        }
    }

    // 19. PrimalPrey.exe SPlayer damage scaling (vtable[27]), hurt states (vtable[37]),
    //     SWeather wind unit conversion (vtable[1]), and FieldSession CoverScent hook.
    {
        // SPlayer::vtable[27] (0x004B5FE6): rawDamage / 2000.0f (and / 2.0f for dmgType == 3).
        FR_REQUIRE_NEAR(pp::scalePlayerDamageFromExe(400.0f, 0u, 1.0f), 0.20, 1e-6);
        FR_REQUIRE_NEAR(pp::scalePlayerDamageFromExe(200.0f, 0u, 1.0f), 0.10, 1e-6);
        FR_REQUIRE_NEAR(pp::scalePlayerDamageFromExe(400.0f, 3u, 1.0f), 0.10, 1e-6);
        FR_REQUIRE_NEAR(pp::scalePlayerDamageFromExe(400.0f, 0u, 2000.0f), 400.0, 1e-4);
        FR_REQUIRE_NEAR(pp::scalePlayerDamageFromExe(400.0f, 0u, 100.0f), 20.0, 1e-5);
        FR_REQUIRE_NEAR(pp::scalePlayerDamageFromExe(-10.0f, 0u, 1.0f), 0.0, 1e-6);

        // SPlayer::vtable[37] (0x004B669C): >0.5 -> 4, >0.25 -> 5, <=0.25 -> 6.
        FR_REQUIRE(pp::playerHurtStateFromHealth(1.0f, 1.0f) == 4u);
        FR_REQUIRE(pp::playerHurtStateFromHealth(0.51f, 1.0f) == 4u);
        FR_REQUIRE(pp::playerHurtStateFromHealth(0.50f, 1.0f) == 5u);
        FR_REQUIRE(pp::playerHurtStateFromHealth(0.26f, 1.0f) == 5u);
        FR_REQUIRE(pp::playerHurtStateFromHealth(0.25f, 1.0f) == 6u);
        FR_REQUIRE(pp::playerHurtStateFromHealth(0.0f, 1.0f) == 6u);

        // SWeather::vtable[1] (vt=0x005C4910): 1609.344 m/mi, 3600 s/hr.
        const double tenMphInMps = pp::windMphToMps(10.0);
        FR_REQUIRE_NEAR(tenMphInMps, 4.4704, 1e-6);
        FR_REQUIRE_NEAR(pp::windMpsToMph(tenMphInMps), 10.0, 1e-6);
        FR_REQUIRE_NEAR(pp::windMphToMps(0.0), 0.0, 1e-6);
        FR_REQUIRE_NEAR(pp::windMphToMps(-5.0), 0.0, 1e-6);

        pp::WildlifeMissionTuning windCfg{};
        pp::setWildlifeWindFromMphAndDeg(windCfg, 10.0, 90.0);
        FR_REQUIRE_NEAR(windCfg.windStrength, 4.4704, 1e-5);
        FR_REQUIRE_NEAR(windCfg.windDirection.x, 1.0, 1e-5);
        FR_REQUIRE_NEAR(windCfg.windDirection.z, 0.0, 1e-5);
        pp::setWildlifeWindFromMphAndDeg(windCfg, 0.0, 90.0);
        FR_REQUIRE_NEAR(windCfg.windStrength, 0.0, 1e-6);
        FR_REQUIRE_NEAR(windCfg.windDirection.x, 0.0, 1e-6);
        FR_REQUIRE_NEAR(windCfg.windDirection.z, 0.0, 1e-6);

        const auto flatGround = [](float, float) {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = pp::Point{0.0f, 1.0f, 0.0f};
            return g;
        };

        // FieldSession charge contact with useExeDamageScale = true (normalized maxHealth = 1.0).
        // AttackDamage = 600 -> 600/2000 = 0.30 per hit:
        //   hit 1: 1.0 -> 0.70 (hurtState 4)
        //   hit 2: 0.70 -> 0.40 (hurtState 5)
        //   hit 3: 0.40 -> 0.10 (hurtState 6)
        {
            pp::WildlifeSpeciesTuning charger{};
            charger.speciesId = 1u;
            charger.canCharge = true;
            charger.aggression = 1.0f;
            charger.chargeAggressionThreshold = 0.5f;
            charger.chargeTriggerRange = 20.0f;
            charger.chargeContactRadius = 3.0f;
            charger.chargeCooldownSeconds = 0.0f;
            charger.chargeSpeed = 10.0f;
            charger.sightRange = 30.0f;
            charger.attackDamage = 600.0f;

            pp::FieldAnimalSpawn sp{};
            sp.actorId = 801u;
            sp.position = pp::Point{0.0f, 0.0f, 1.5f};
            sp.yawRadians = 3.14159265f;
            sp.species = charger;

            pp::FieldSessionConfig sCfg{};
            sCfg.player.maxHealth = 1.0f;
            sCfg.player.useSpeciesAttackDamage = true;
            sCfg.player.useExeDamageScale = true;
            sCfg.player.chargeDamageCooldownSeconds = 0.0f;
            sCfg.mission.missionId = "exe_dmg_scale";
            sCfg.mission.autoCompleteOnRequiredMet = false;
            pp::FieldObjectiveSpec obj{};
            obj.id = "survive";
            obj.role = pp::ObjectiveRole::Required;
            obj.targetCount = 1u;
            sCfg.mission.objectives = {obj};

            pp::FieldSession sess(sCfg, {sp});
            sess.placeAnimals(flatGround);
            if (auto* a = sess.findMutableAnimal(801u)) {
                pp::applyWildlifeShot(a->agent, pp::makeDamageShotPayload(1.0f), a->species,
                                      sCfg.wildlife, pp::Point{0.0f, 1.6f, 0.0f}, true);
            }
            pp::FieldSessionInput cIn{};
            cIn.player.present = true;
            cIn.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
            cIn.player.eyePosition = pp::Point{0.0f, 1.6f, 0.0f};
            cIn.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};

            int hits = 0;
            for (int i = 0; i < 40 && hits < 3; ++i) {
                const auto r = sess.step(cIn, 0.05f, flatGround);
                if (r.playerDamageTaken > 0.0f) {
                    FR_REQUIRE_NEAR(r.playerDamageTaken, 0.30, 1e-5);
                    ++hits;
                    if (hits == 1) FR_REQUIRE(r.playerHurtState == 4u);
                    if (hits == 2) FR_REQUIRE(r.playerHurtState == 5u);
                    if (hits == 3) FR_REQUIRE(r.playerHurtState == 6u);
                }
            }
            FR_REQUIRE(hits == 3);
            FR_REQUIRE_NEAR(sess.player().health, 0.10, 1e-5);
            FR_REQUIRE(sess.player().hurtState == 6u);
        }

        // FieldSession CoverScent hook reduces downwind scentSignal and updates player().coverScentActive.
        {
            pp::WildlifeSpeciesTuning smeller{};
            smeller.speciesId = 2u;
            smeller.sightRange = 0.0f;
            smeller.hearingRange = 0.0f;
            smeller.scentRange = 40.0f;
            smeller.scentAwarenessRate = 1.0f;
            smeller.awarenessDecayPerSecond = 0.0f;

            pp::FieldAnimalSpawn sp{};
            sp.actorId = 802u;
            sp.position = pp::Point{0.0f, 0.0f, 15.0f}; // Downwind of player at origin
            sp.species = smeller;

            pp::FieldSessionConfig sCfg{};
            sCfg.wildlife.windDirection = pp::Point{0.0f, 0.0f, 1.0f};
            sCfg.wildlife.windStrength = 1.0f;
            sCfg.player.coverScentMultiplier = 0.5f;
            pp::FieldObjectiveSpec obj{};
            obj.id = "track";
            obj.role = pp::ObjectiveRole::Required;
            obj.targetCount = 1u;
            sCfg.mission.objectives = {obj};

            pp::FieldSessionInput inPlain{};
            inPlain.player.present = true;
            inPlain.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
            inPlain.player.eyePosition = pp::Point{0.0f, 1.6f, 0.0f};
            inPlain.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
            inPlain.player.coverScentActive = false;

            pp::FieldSessionInput inCover = inPlain;
            inCover.player.coverScentActive = true;

            pp::FieldSession sessPlain(sCfg, {sp});
            pp::FieldSession sessCover(sCfg, {sp});
            const auto rPlain = sessPlain.step(inPlain, 0.1f, flatGround);
            const auto rCover = sessCover.step(inCover, 0.1f, flatGround);
            FR_REQUIRE(!sessPlain.player().coverScentActive);
            FR_REQUIRE(sessCover.player().coverScentActive);
            FR_REQUIRE(rPlain.animalSteps[0].wildlife.smelledPlayer);
            FR_REQUIRE(rCover.animalSteps[0].wildlife.smelledPlayer);
            FR_REQUIRE(rCover.animalSteps[0].wildlife.scentSignal <
                       rPlain.animalSteps[0].wildlife.scentSignal);
            // Expected: 1 - dist/20 (cover) vs 1 - dist/40 (plain) at z=15m.
            FR_REQUIRE_NEAR(rPlain.animalSteps[0].wildlife.scentSignal, 1.0 - (15.0 / 40.0), 1e-3);
            FR_REQUIRE_NEAR(rCover.animalSteps[0].wildlife.scentSignal, 1.0 - (15.0 / 20.0), 1e-3);
        }
    }

    // 20. FieldRuntime wind (SWeather mph->m/s + heading) and MissionSpec time-of-day override wiring.
    {
        pp::FieldRuntimeConfig rtCfg{};
        pp::configureFieldRuntimeWindFromMphAndDeg(rtCfg, 10.0, 90.0);
        FR_REQUIRE(rtCfg.windMph.has_value());
        FR_REQUIRE_NEAR(*rtCfg.windMph, 10.0, 1e-6);
        FR_REQUIRE_NEAR(rtCfg.session.wildlife.windStrength, 4.4704, 1e-5);
        FR_REQUIRE_NEAR(rtCfg.session.wildlife.windDirection.x, 1.0, 1e-5);
        FR_REQUIRE_NEAR(rtCfg.session.wildlife.windDirection.z, 0.0, 1e-5);

        pp::MissionSpec nightMission{};
        nightMission.objectName = "NightWindTest";
        nightMission.timeOfDayHour = 20; // hunt.hpp interpolate(): isNight = (hour > 18)

        pp::FieldRuntimeConfig createCfg{};
        createCfg.windMph = 15.0;
        createCfg.windDirectionDeg = 0.0;
        createCfg.session.mission.missionId = "night_wind";
        pp::FieldObjectiveSpec obj{};
        obj.id = "track";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        createCfg.session.mission.objectives = {obj};
        createCfg.missionOverride = createCfg.session.mission;

        pp::FieldRuntime rt = pp::FieldRuntime::create(walkRuntime, nullptr, &nightMission, nullptr, createCfg);
        FR_REQUIRE_NEAR(rt.session().config().wildlife.windStrength, pp::windMphToMps(15.0), 1e-5);
        FR_REQUIRE_NEAR(rt.session().config().wildlife.windDirection.z, 1.0, 1e-5);
        rt.setWindFromMphAndDeg(5.0, 180.0);
        FR_REQUIRE_NEAR(rt.session().config().wildlife.windStrength, pp::windMphToMps(5.0), 1e-5);
        FR_REQUIRE_NEAR(rt.session().config().wildlife.windDirection.z, -1.0, 1e-5);

        // Verify MissionSpec time-of-day propagates into makeDefaultSpeciesTuning when huntResult is null.
        const pp::DinosaurScript todDinos = pp::parseDinosaurScript(R"(OBJECT Dinosaur
{
    set Carnivore yes
    set HitPoints 100:100:100:100:250:250:250:250
}
OBJECT TestDino:Dinosaur
{
}
)");

        pp::HuntDinosaurSpawn hSpawn{};
        hSpawn.species = pp::DinosaurSpecies::TRex;
        hSpawn.speciesName = "TestDino";
        hSpawn.sex = pp::DinosaurSex::Female;
        hSpawn.randFactor = 0.5f;
        pp::FieldLoadedActor loaded{};
        loaded.spawn = hSpawn;
        std::vector<pp::FieldLoadedActor> actors{loaded};

        pp::FieldRuntime rtNight = pp::FieldRuntime::create(
            walkRuntime, nullptr, &nightMission, &todDinos, createCfg, &actors);
        FR_REQUIRE(rtNight.session().animals().size() == 1u);
        FR_REQUIRE_NEAR(rtNight.session().animals()[0].species.maxHealth, 250.0, 1e-4);

        createCfg.timeOfDayHourOverride = 12;
        pp::FieldRuntime rtDay = pp::FieldRuntime::create(
            walkRuntime, nullptr, &nightMission, &todDinos, createCfg, &actors);
        FR_REQUIRE(rtDay.session().animals().size() == 1u);
        FR_REQUIRE_NEAR(rtDay.session().animals()[0].species.maxHealth, 100.0, 1e-4);
    }

    // 21. SDinosaur::vtable[27] (0x0044B8E8) DamageScale multiplier and material id defaults.
    {
        FR_REQUIRE_NEAR(pp::kDefaultDamageScale, 1.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kDefaultDinosaurFallbackDamage, 400.0, 1e-6);
        FR_REQUIRE(pp::kInvalidHitMaterialId == -1);
        FR_REQUIRE(pp::kDinosaurDamageTypeNoCrit == 6u);

        pp::ShotTraceResult defaultTrace{};
        FR_REQUIRE(defaultTrace.hitMaterialId == -1);

        FR_REQUIRE_NEAR(pp::scaleShotDamageByZone(100.0f), 100.0, 1e-5);
        FR_REQUIRE_NEAR(pp::scaleShotDamageByZone(100.0f, 2.5f), 250.0, 1e-5);
        FR_REQUIRE_NEAR(pp::scaleShotDamageByZone(100.0f, 0.0f), 0.0, 1e-5);
        FR_REQUIRE_NEAR(pp::scaleShotDamageByZone(100.0f, -1.0f), 0.0, 1e-5);
        FR_REQUIRE_NEAR(pp::scaleShotDamageByZone(100.0f, std::numeric_limits<float>::quiet_NaN()), 100.0, 1e-5);
        FR_REQUIRE_NEAR(pp::scaleShotDamageByZone(-20.0f, 2.0f), 0.0, 1e-5);

        // applyShotPayload applies damageScale to healthDamage without altering sleepDose.
        pp::ActorVitalState v{};
        v.maxHealth = 500.0f;
        v.health = 500.0f;
        v.sleepThreshold = 100.0f;
        pp::ShotPayload p{};
        p.mode = pp::ShotEffectMode::Combined;
        p.healthDamage = 40.0f;
        p.damageScale = 1.5f;
        p.sleepDose = 25.0f;
        const pp::ShotApplyResult applyRes = pp::applyShotPayload(v, p);
        FR_REQUIRE(applyRes.affected);
        FR_REQUIRE_NEAR(applyRes.damageApplied, 60.0, 1e-5);
        FR_REQUIRE_NEAR(v.health, 440.0, 1e-5);
        FR_REQUIRE_NEAR(applyRes.sleepApplied, 25.0, 1e-5);
        FR_REQUIRE_NEAR(v.sleepMeter, 25.0, 1e-5);

        // applyWildlifeShot combines payload.damageScale and species.defaultDamageScale.
        pp::WildlifeSpeciesTuning sp{};
        sp.maxHealth = 500.0f;
        sp.defaultDamageScale = 2.0f;
        pp::WildlifeAgent ag = pp::makeWildlifeAgent(401u, {0.0f, 0.0f, 10.0f}, 0.0f, 1u, sp);
        pp::ShotPayload wp{};
        wp.mode = pp::ShotEffectMode::Damage;
        wp.healthDamage = 30.0f;
        wp.damageScale = 1.25f; // 30 * 1.25 * 2.0 = 75
        const pp::WildlifeShotImpact wi = pp::applyWildlifeShot(ag, wp, sp);
        FR_REQUIRE_NEAR(wi.vital.damageApplied, 75.0, 1e-5);
        FR_REQUIRE_NEAR(ag.vitals.health, 425.0, 1e-5);

        // FieldSession::step applies weapon damageScale * species.defaultDamageScale end-to-end.
        pp::FieldSessionConfig sCfg{};
        sCfg.weapon.maxRange = 100.0f;
        sCfg.weapon.fireIntervalSeconds = 0.1f;
        sCfg.weapon.magazineCapacity = 5u;
        sCfg.weapon.infiniteReserve = true;
        sCfg.weapon.payload.mode = pp::ShotEffectMode::Damage;
        sCfg.weapon.payload.healthDamage = 50.0f;
        sCfg.weapon.payload.damageScale = 1.5f;
        sCfg.mission.missionId = "damage_scale_test";
        pp::FieldObjectiveSpec obj{};
        obj.id = "defeat";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        sCfg.mission.objectives = {obj};
        pp::FieldAnimalSpawn asp{};
        asp.actorId = 402u;
        asp.position = {0.0f, 0.0f, 15.0f};
        asp.species = sp; // maxHealth = 500, defaultDamageScale = 2.0 -> 50 * 1.5 * 2.0 = 150 dmg
        asp.species.halfExtents = {1.5f, 1.5f, 1.5f};
        pp::FieldSession sess(sCfg, {asp});
        FR_REQUIRE(sess.isValid());
        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::FieldSessionInput inp{};
        inp.player.present = true;
        inp.player.footPosition = {0.0f, 0.0f, 0.0f};
        inp.player.eyePosition = {0.0f, 1.5f, 0.0f};
        inp.player.aimDirection = {0.0f, 0.0f, 1.0f};
        inp.weapon.focused = true;
        inp.weapon.fireHeld = true;
        const auto sr = sess.step(inp, 0.0f, flatGround);
        FR_REQUIRE(sr.shotHitAnimal);
        const auto* hitA = sess.findAnimal(402u);
        FR_REQUIRE(hitA != nullptr);
        FR_REQUIRE_NEAR(hitA->agent.vitals.health, 350.0, 1e-5);
    }

    // 22. Default FieldPlayerConfig uses PrimalPrey.exe SPlayer::vtable[27] raw health units (2000.0f).
    {
        const pp::FieldPlayerConfig defCfg{};
        FR_REQUIRE_NEAR(defCfg.maxHealth, pp::kPlayerDefaultMaxHealthRaw, 1e-4);
        FR_REQUIRE(defCfg.useSpeciesAttackDamage);
        FR_REQUIRE(defCfg.useExeDamageScale);

        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::WildlifeSpeciesTuning charger{};
        charger.speciesId = 1u;
        charger.canCharge = true;
        charger.aggression = 1.0f;
        charger.chargeAggressionThreshold = 0.5f;
        charger.chargeTriggerRange = 20.0f;
        charger.chargeContactRadius = 3.0f;
        charger.chargeSpeed = 10.0f;
        charger.sightRange = 30.0f;
        charger.attackDamage = 600.0f;
        pp::FieldAnimalSpawn spawn{};
        spawn.actorId = 410u;
        spawn.position = {0.0f, 0.0f, 1.5f};
        spawn.yawRadians = 3.14159265f;
        spawn.species = charger;

        pp::FieldSessionConfig sCfg{};
        sCfg.player.chargeDamageCooldownSeconds = 0.0f;
        sCfg.mission.missionId = "default_exe_hp_test";
        sCfg.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec obj{};
        obj.id = "survive";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        sCfg.mission.objectives = {obj};
        pp::FieldSession sess(sCfg, {spawn});
        sess.placeAnimals(flatGround);
        FR_REQUIRE_NEAR(sess.player().maxHealth, 2000.0, 1e-4);
        FR_REQUIRE_NEAR(sess.player().health, 2000.0, 1e-4);
        if (auto* a = sess.findMutableAnimal(410u)) {
            pp::applyWildlifeShot(a->agent, pp::makeDamageShotPayload(1.0f), a->species,
                                  sCfg.wildlife, {0.0f, 1.6f, 0.0f}, true);
        }
        pp::FieldSessionInput cIn{};
        cIn.player.present = true;
        cIn.player.footPosition = {0.0f, 0.0f, 0.0f};
        cIn.player.eyePosition = {0.0f, 1.6f, 0.0f};
        cIn.player.aimDirection = {0.0f, 0.0f, 1.0f};
        float dealt = 0.0f;
        for (int i = 0; i < 40 && dealt == 0.0f; ++i) {
            dealt = sess.step(cIn, 0.05f, flatGround).playerDamageTaken;
        }
        FR_REQUIRE_NEAR(dealt, 600.0, 1e-4);
        FR_REQUIRE_NEAR(sess.player().health, 1400.0, 1e-4);
        FR_REQUIRE(sess.player().hurtState == 4u);
    }

    // 23. SDinosaur::vtable[37] speed/shrink scaling, vtable[45] turn clamp, and vtable[27] branch gate.
    {
        FR_REQUIRE(pp::kDinosaurStateWalk == 2u);
        FR_REQUIRE(pp::kDinosaurStateRun == 4u);
        FR_REQUIRE(pp::kDinosaurStateFlee == 6u);
        FR_REQUIRE_NEAR(pp::kDinosaurMinActiveMoveScale, 0.1f, 1e-6);
        FR_REQUIRE_NEAR(pp::kDinosaurMaxTurnStepDeg, 5.0f, 1e-6);
        FR_REQUIRE_NEAR(pp::kDinosaurMinBranchDamage, 1.0f, 1e-6);

        FR_REQUIRE(pp::shouldApplyDinosaurArmorBranch(true, 1.5f, 0u));
        FR_REQUIRE(!pp::shouldApplyDinosaurArmorBranch(false, 1.5f, 0u));
        FR_REQUIRE(!pp::shouldApplyDinosaurArmorBranch(true, 1.0f, 0u));
        FR_REQUIRE(!pp::shouldApplyDinosaurArmorBranch(true, 50.0f, pp::kDinosaurDamageTypeNoCrit));

        pp::WildlifeSpeciesTuning sp{};
        sp.wanderSpeed = 3.0f;
        sp.fleeSpeed = 9.0f;
        sp.chargeSpeed = 10.0f;
        sp.wanderTurnRate = 100.0f;
        FR_REQUIRE_NEAR(pp::resolveDinosaurExeSpeed(sp, pp::kDinosaurStateWalk, 1.0f), 3.0f, 1e-5);
        FR_REQUIRE_NEAR(pp::resolveDinosaurExeSpeed(sp, pp::kDinosaurStateWalk, 0.5f), 1.5f, 1e-5);
        FR_REQUIRE_NEAR(pp::resolveDinosaurExeSpeed(sp, pp::kDinosaurStateRun, 1.0f), 10.0f, 1e-5);
        FR_REQUIRE_NEAR(pp::resolveDinosaurExeSpeed(sp, pp::kDinosaurStateFlee, 0.5f), 5.0f, 1e-5);
        FR_REQUIRE_NEAR(pp::resolveDinosaurExeSpeed(sp, 0u, 1.0f, 0.0f, false), 0.0f, 1e-5);
        FR_REQUIRE_NEAR(pp::resolveDinosaurExeSpeed(sp, 0u, 1.0f, 0.2f, false), 3.0f, 1e-5);
        FR_REQUIRE_NEAR(pp::resolveDinosaurExeSpeed(sp, 0u, 1.0f, 0.2f, true), 0.0f, 1e-5);
        FR_REQUIRE_NEAR(pp::resolveDinosaurExeSpeed(sp, 0xbu, 1.0f, 0.5f, false), 0.0f, 1e-5);

        FR_REQUIRE_NEAR(pp::clampDinosaurTurnStepDeg(10.0f, 20.0f), 15.0f, 1e-5);
        FR_REQUIRE_NEAR(pp::clampDinosaurTurnStepDeg(10.0f, 0.0f), 5.0f, 1e-5);
        FR_REQUIRE_NEAR(pp::clampDinosaurTurnStepDeg(10.0f, 12.0f), 10.0f, 1e-5);

        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::WildlifeAgent normalA{};
        normalA.id = 501u;
        normalA.position = {0.0f, 0.0f, 0.0f};
        normalA.behavior = pp::WildlifeBehaviorState::Wander;
        normalA.waypoint = {0.0f, 0.0f, 20.0f};
        normalA.stateDurationSeconds = 5.0f;
        normalA.vitals.shrinkScale = 1.0f;
        pp::WildlifeAgent shrunkA = normalA;
        shrunkA.id = 502u;
        shrunkA.vitals.shrinkScale = 0.5f;

        pp::WildlifeMissionTuning mt{};
        pp::WildlifePlayerStimulus stim{};
        const auto rNorm = pp::stepWildlifeAgent(normalA, stim, 0.5f, sp, mt, flatGround);
        const auto rShrunk = pp::stepWildlifeAgent(shrunkA, stim, 0.5f, sp, mt, flatGround);
        FR_REQUIRE(rNorm.moved && rShrunk.moved);
        FR_REQUIRE_NEAR(rShrunk.horizontalDistance, rNorm.horizontalDistance * 0.5f, 1e-4);
    }

    // 24. SPlayer::vtable[35..40] state helpers + fatal charge transition, and
    //     SDinosaur::vtable[34] species IDs, vtable[38] max speed, vtable[42] call timer.
    {
        FR_REQUIRE(pp::playerDeathStateFromKillType(0) == pp::kPlayerStateDeathDefault);
        FR_REQUIRE(pp::playerDeathStateFromKillType(1) == pp::kPlayerStateDeathAnim1);
        FR_REQUIRE(pp::playerDeathStateFromKillType(2) == pp::kPlayerStateDeathAnim2);
        FR_REQUIRE(pp::playerStateIsDead(pp::kPlayerStateDeathDefault));
        FR_REQUIRE(pp::playerStateIsDead(pp::kPlayerStateDeathAnim1));
        FR_REQUIRE(pp::playerStateIsDead(pp::kPlayerStateDeathAnim2));
        FR_REQUIRE(!pp::playerStateIsDead(pp::kPlayerStateHurtHeavy));
        FR_REQUIRE(pp::playerStateIsHurt(pp::kPlayerStateHurtLight));
        FR_REQUIRE(pp::playerStateIsHurt(pp::kPlayerStateHurtMedium));
        FR_REQUIRE(pp::playerStateIsHurt(pp::kPlayerStateHurtHeavy));
        FR_REQUIRE(!pp::playerStateIsHurt(pp::kPlayerStateDeathDefault));

        FR_REQUIRE(pp::kDinosaurExeIdGastonia == 2u);
        FR_REQUIRE(pp::kDinosaurExeIdUtahraptor == 3u);
        FR_REQUIRE(pp::kDinosaurExeIdStyracosaurus == 4u);
        FR_REQUIRE(pp::kDinosaurExeIdIguanodon == 5u);

        pp::WildlifeSpeciesTuning sp{};
        sp.chargeSpeed = 12.0f;
        FR_REQUIRE_NEAR(pp::resolveDinosaurMaxSpeed(sp, 0.5f), 6.0f, 1e-6);
        FR_REQUIRE_NEAR(pp::resolveDinosaurMaxSpeed(sp, 0.0f), 0.0f, 1e-6);

        pp::DinosaurCallTimerState call{};
        call.active = true;
        call.nextCallMs = 500;
        call.remainingMs = 1000;
        call.baseCallScale = 2.0f;
        call.minIntervalMs = 200;
        call.maxIntervalMs = 1200;
        const auto c1 = pp::stepDinosaurCallTimer(call, 0.25f, 1.5f, 0.5, 0.5);
        FR_REQUIRE(!c1.emittedCall && !c1.deactivated);
        FR_REQUIRE(call.nextCallMs == 250 && call.remainingMs == 750);
        const auto c2 = pp::stepDinosaurCallTimer(call, 0.25f, 1.5f, 0.5, 0.5);
        FR_REQUIRE(c2.emittedCall && !c2.deactivated);
        FR_REQUIRE_NEAR(c2.callScale, 3.0f, 1e-5); // 1.5 * 2.0 * 1.0
        FR_REQUIRE(call.nextCallMs == 700);
        const auto c3 = pp::stepDinosaurCallTimer(call, 0.5f, 1.5f, 0.0, 0.0);
        FR_REQUIRE(!c3.emittedCall && c3.deactivated && !call.active);

        // Fatal charge in FieldSession sets player hurtState to kPlayerStateDeathDefault (7).
        auto flatGround = [](float, float) -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::WildlifeSpeciesTuning chargerSp{};
        chargerSp.speciesId = 1u;
        chargerSp.attackDamage = 2500.0f; // > 2000 raw -> lethal
        chargerSp.canCharge = true;
        chargerSp.canFlee = false;
        chargerSp.aggression = 1.0f;
        chargerSp.chargeContactRadius = 3.0f;
        chargerSp.chargeTriggerRange = 20.0f;
        chargerSp.sightRange = 30.0f;
        pp::FieldAnimalSpawn spawn{};
        spawn.actorId = 601u;
        spawn.position = {0.0f, 0.0f, 1.5f};
        spawn.yawRadians = 3.14159265f;
        spawn.species = chargerSp;

        pp::FieldSessionConfig sCfg{};
        sCfg.player.maxHealth = 500.0f;
        sCfg.player.chargeDamageCooldownSeconds = 0.0f;
        sCfg.mission.missionId = "fatal_charge_death_state";
        sCfg.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec obj{};
        obj.id = "survive";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        sCfg.mission.objectives = {obj};
        pp::FieldSession session(sCfg, {spawn});
        session.placeAnimals(flatGround);
        if (auto* a = session.findMutableAnimal(601u)) {
            pp::applyWildlifeShot(a->agent, pp::makeDamageShotPayload(1.0f), a->species,
                                  sCfg.wildlife, {0.0f, 1.6f, 0.0f}, true);
        }
        pp::FieldSessionInput fin{};
        fin.player.present = true;
        fin.player.footPosition = {0.0f, 0.0f, 0.0f};
        fin.player.eyePosition = {0.0f, 1.6f, 0.0f};
        fin.player.aimDirection = {0.0f, 0.0f, 1.0f};
        pp::FieldSessionStepResult res{};
        for (int i = 0; i < 40 && !res.playerDownedThisTick; ++i) {
            res = session.step(fin, 0.05f, flatGround);
        }
        FR_REQUIRE(res.playerDownedThisTick);
        FR_REQUIRE(res.playerHurtState == pp::kPlayerStateDeathDefault);
        FR_REQUIRE(pp::playerStateIsDead(session.player().hurtState));
    }

    // 25. PrimalPrey.exe weapon state/scope/beam/audio constants (SDWRail/SDWRifle/SDWShrink/SDWTranqR)
    //     and SDinosaur::vtable[42] call timer wired into stepWildlifeAgent.
    {
        FR_REQUIRE(std::string(pp::kWeaponSoundGroup) == "Weapon");
        FR_REQUIRE(std::string(pp::kRailgunLoopSoundName) == "ws-railgun-loop");
        FR_REQUIRE(pp::kWeaponStateActive == 2);
        FR_REQUIRE(pp::kWeaponStateZoomBlocked3 == 3);
        FR_REQUIRE(pp::kWeaponStateZoomBlocked4 == 4);
        FR_REQUIRE(std::fabs(pp::kTranqRifleDataOffset3C - (-4.0f)) < 1e-6f);

        FR_REQUIRE(pp::canWeaponKeepZoom(0));
        FR_REQUIRE(pp::canWeaponKeepZoom(pp::kWeaponStateActive));
        FR_REQUIRE(!pp::canWeaponKeepZoom(pp::kWeaponStateZoomBlocked3));
        FR_REQUIRE(!pp::canWeaponKeepZoom(pp::kWeaponStateZoomBlocked4));

        FR_REQUIRE(pp::shouldShowShrinkBeam(pp::kWeaponStateActive, 1u));
        FR_REQUIRE(!pp::shouldShowShrinkBeam(pp::kWeaponStateActive, 0u));
        FR_REQUIRE(!pp::shouldShowShrinkBeam(1, 1u));

        auto flatGround = [](float, float) -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::WildlifeSpeciesTuning sp{};
        sp.idleMinSeconds = 10.0f;
        sp.idleMaxSeconds = 10.0f;
        sp.wanderMinSeconds = 10.0f;
        sp.wanderMaxSeconds = 10.0f;
        pp::WildlifeMissionTuning mt{};
        pp::WildlifeAgent agent = pp::makeWildlifeAgent(55u, {0.0f, 0.0f, 0.0f}, 0.0f, 0x12345u, sp, mt);
        FR_REQUIRE(pp::placeWildlifeAgent(agent, sp, mt, flatGround) == pp::GroundRejectReason::None);
        agent.callTimer.active = true;
        agent.callTimer.nextCallMs = 150;
        agent.callTimer.remainingMs = 250;
        agent.callTimer.baseCallScale = 1.0f;
        agent.callTimer.minIntervalMs = 500;
        agent.callTimer.maxIntervalMs = 700;
        agent.vitals.shrinkScale = 0.5f;

        pp::WildlifePlayerStimulus stim{};
        stim.present = false;
        const auto s1 = pp::stepWildlifeAgent(agent, stim, 0.1f, sp, mt, flatGround);
        FR_REQUIRE(!s1.emittedCall);
        FR_REQUIRE(!s1.callDeactivated);

        const auto s2 = pp::stepWildlifeAgent(agent, stim, 0.1f, sp, mt, flatGround);
        FR_REQUIRE(s2.emittedCall);
        FR_REQUIRE(s2.callScale >= 0.4f - 1e-4f && s2.callScale <= 0.6f + 1e-4f);
        FR_REQUIRE(agent.callTimer.nextCallMs >= 500 && agent.callTimer.nextCallMs <= 700);

        const auto s3 = pp::stepWildlifeAgent(agent, stim, 0.1f, sp, mt, flatGround);
        FR_REQUIRE(s3.callDeactivated);
        FR_REQUIRE(!agent.callTimer.active);

        // Asleep agents must not tick callTimer.
        agent.callTimer.active = true;
        agent.callTimer.nextCallMs = 50;
        agent.callTimer.remainingMs = 50;
        agent.vitals.status = pp::ActorVitalStatus::Asleep;
        agent.vitals.sleepThreshold = 100.0f;
        agent.vitals.sleepMeter = 100.0f;
        agent.vitals.sleepRemainingSeconds = 10.0f;
        const auto sAsleep = pp::stepWildlifeAgent(agent, stim, 0.1f, sp, mt, flatGround);
        FR_REQUIRE(!sAsleep.emittedCall);
        FR_REQUIRE(!sAsleep.callDeactivated);
        FR_REQUIRE(agent.callTimer.active);
    }

    // 26. Wire canWeaponKeepZoom into stepFieldWeaponState, SPlayer::vtable[26] collision flags,
    //     and FieldSession audioCues emission for SDinosaur::vtable[42] calls.
    {
        // canWeaponKeepZoom wired into FieldWeaponState::exeWeaponState
        pp::FieldWeaponConfig wCfg{};
        wCfg.toggleAim = true;
        wCfg.aimTransitionSeconds = 0.0f;
        pp::FieldWeaponState wState = pp::makeFieldWeaponState(wCfg);
        pp::FieldWeaponInput aimIn{};
        aimIn.focused = true;
        aimIn.aimHeld = true;
        const auto rActive = pp::stepFieldWeaponState(wState, wCfg, aimIn, 0.05f);
        FR_REQUIRE(rActive.aiming);
        FR_REQUIRE(wState.aimLatched);
        FR_REQUIRE_NEAR(rActive.effectiveZoom, 2.0, 1e-5);

        // State 3 clears aiming & latch even when aimHeld remains true.
        wState.exeWeaponState = pp::kWeaponStateZoomBlocked3;
        const auto rBlk3 = pp::stepFieldWeaponState(wState, wCfg, aimIn, 0.05f);
        FR_REQUIRE(!rBlk3.aiming);
        FR_REQUIRE(!wState.aimLatched);
        FR_REQUIRE_NEAR(rBlk3.effectiveZoom, 1.0, 1e-5);

        // State 4 also blocks zoom.
        wState.exeWeaponState = pp::kWeaponStateZoomBlocked4;
        aimIn.aimHeld = false;
        (void)pp::stepFieldWeaponState(wState, wCfg, aimIn, 0.05f);
        aimIn.aimHeld = true;
        const auto rBlk4 = pp::stepFieldWeaponState(wState, wCfg, aimIn, 0.05f);
        FR_REQUIRE(!rBlk4.aiming);
        FR_REQUIRE(!wState.aimLatched);

        // Restoring active state allows aiming again.
        wState.exeWeaponState = pp::kWeaponStateActive;
        aimIn.aimHeld = false;
        (void)pp::stepFieldWeaponState(wState, wCfg, aimIn, 0.05f);
        aimIn.aimHeld = true;
        const auto rRestore = pp::stepFieldWeaponState(wState, wCfg, aimIn, 0.05f);
        FR_REQUIRE(rRestore.aiming);
        FR_REQUIRE(wState.aimLatched);

        // SPlayer::vtable[26] (0x004B6AED) collision flag constants
        FR_REQUIRE(pp::kPlayerCollideTree == 0x01u);
        FR_REQUIRE(pp::kPlayerCollideTreePixel == 0x02u);
        FR_REQUIRE(pp::kPlayerCollideStaticActor == 0x10u);
        FR_REQUIRE(pp::kPlayerCollideActor == 0x20u);
        FR_REQUIRE(pp::kPlayerCollideTerrain == 0x100u);
        FR_REQUIRE(pp::kPlayerCollideWater == 0x400u);
        FR_REQUIRE(pp::kPlayerOutOfBoundsMessageDurationMs == 5000u);
        FR_REQUIRE(std::string(pp::kPlayerOutOfBoundsMessageKey) == "screens.scr:outofbounds");

        // FieldSession::step emits audioCues when a dinosaur's callTimer fires.
        auto flatGround = [](float, float) -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::FieldSessionConfig sCfg{};
        pp::FieldObjectiveSpec obj{};
        obj.id = "call_test";
        obj.targetCount = 1u;
        sCfg.mission.objectives.push_back(obj);
        pp::FieldAnimalSpawn spawn{};
        spawn.actorId = 77u;
        spawn.position = {10.0f, 0.0f, 20.0f};
        spawn.species.idleMinSeconds = 10.0f;
        spawn.species.idleMaxSeconds = 10.0f;
        spawn.species.wanderMinSeconds = 10.0f;
        spawn.species.wanderMaxSeconds = 10.0f;
        spawn.callTimer.active = true;
        spawn.callTimer.nextCallMs = 150;
        spawn.callTimer.remainingMs = 500;
        spawn.callTimer.baseCallScale = 1.0f;
        spawn.callTimer.minIntervalMs = 500;
        spawn.callTimer.maxIntervalMs = 700;

        pp::FieldSession session(sCfg, {spawn});
        FR_REQUIRE(session.isValid());
        session.placeAnimals(flatGround);
        pp::FieldSessionInput sIn{};
        sIn.player.present = false;
        const auto st1 = session.step(sIn, 0.1f, flatGround);
        FR_REQUIRE(st1.audioCues.empty());
        const auto st2 = session.step(sIn, 0.1f, flatGround);
        FR_REQUIRE(st2.audioCues.size() == 1u);
        FR_REQUIRE(st2.audioCues[0].actorId == 77u);
        FR_REQUIRE(st2.audioCues[0].animalIndex == 0u);
        FR_REQUIRE(st2.audioCues[0].pitchScale >= 0.8f - 1e-4f &&
                   st2.audioCues[0].pitchScale <= 1.2f + 1e-4f);
    }

    // 27. SDECrosshair vtable[2]/[14], SDWStasis vtable[1], SDinosaur vtable[36] stat keys,
    //     and SPlayer::vtable[27] type-3 effect timer field on FieldPlayerState.
    {
        FR_REQUIRE(pp::kStasisDataOffset88Flag == 1u);
        FR_REQUIRE(pp::kCrosshairDefaultRange == -1.0f);
        FR_REQUIRE(pp::kCrosshairRangeUpdateIntervalMs == 250u);
        FR_REQUIRE(pp::kCrosshairRangeRayDistance == 1024.0f);
        FR_REQUIRE(pp::shouldShowWeaponViewmodel(false, false));
        FR_REQUIRE(!pp::shouldShowWeaponViewmodel(true, false));
        FR_REQUIRE(!pp::shouldShowWeaponViewmodel(false, true));
        FR_REQUIRE(!pp::shouldShowWeaponViewmodel(true, true));

        FR_REQUIRE(std::string(pp::kDinosaurStatKeyAge) == "Age");
        FR_REQUIRE(std::string(pp::kDinosaurStatKeyHitPoints) == "HitPoints");
        FR_REQUIRE(std::string(pp::kDinosaurStatKeyTranqPoints) == "TranqPoints");
        FR_REQUIRE(std::string(pp::kDinosaurStatKeyShrinkPct) == "ShrinkPct");
        FR_REQUIRE(std::string(pp::kDinosaurStatKeyStunDelayTime) == "StunDelayTime");
        FR_REQUIRE(std::string(pp::kDinosaurStatKeyFoamPoints) == "FoamPoints");

        pp::FieldPlayerState ps{};
        FR_REQUIRE(ps.type3EffectTimerRemainingSeconds == 0.0f);
        FR_REQUIRE(pp::kPlayerType3EffectTimerSeconds == 30.0f);
        FR_REQUIRE(pp::scalePlayerDamageFromExe(400.0f, 3u, 2000.0f) == 200.0f);
    }

    // 28. SDWShrink vtable[1], SDEDinoBait vtable[13], SDEStasisMine vtable[13],
    //     and SDinosaur vtable[35]/[44] anim transition gate.
    {
        FR_REQUIRE(std::string(pp::kShrinkArcModelSection) == "ModelFiles");
        FR_REQUIRE(std::string(pp::kShrinkArcModelGroup) == "Weapons");
        FR_REQUIRE(std::string(pp::kShrinkArcModelName) == "shrink_arc");
        FR_REQUIRE(pp::kShrinkDataOffset64Init == 2u);
        FR_REQUIRE(pp::kDinoBaitMaxCount == 3u);
        FR_REQUIRE(pp::kDinoBaitThrowDistance == 5.0f);
        FR_REQUIRE(std::string(pp::kStasisMineEmptyMessageKey) == "screens.scr:itemuseddialog");
        FR_REQUIRE(pp::kStasisMineEmptyMessageDurationMs == 5000u);
        FR_REQUIRE(pp::shouldShowItemUsedDialog(0));
        FR_REQUIRE(!pp::shouldShowItemUsedDialog(1));

        FR_REQUIRE(pp::kDinosaurBrainStatSlotCount == 3u);
        FR_REQUIRE(pp::kDinosaurAnimFlagInterruptible == 0x8u);
        FR_REQUIRE(pp::kDinosaurAnimIndexUnresolved == -1);
        FR_REQUIRE(pp::kDinosaurAnimIndexMissing == -2);
        FR_REQUIRE(!pp::canTransitionDinosaurAnim(1, 1, false, false, false, 0x8u));
        FR_REQUIRE(!pp::canTransitionDinosaurAnim(1, 2, true, false, false, 0x8u));
        FR_REQUIRE(pp::canTransitionDinosaurAnim(1, 2, false, false, false, 0u));
        FR_REQUIRE(pp::canTransitionDinosaurAnim(1, 2, false, true, true, 0u));
        FR_REQUIRE(!pp::canTransitionDinosaurAnim(1, 2, false, true, false, 0u));
        FR_REQUIRE(pp::canTransitionDinosaurAnim(1, 2, false, true, false, pp::kDinosaurAnimFlagInterruptible));
    }

    // 29. SDECrosshair vtable[1]/[13], SDWRifle vtable[1], SDinosaur vtable[43],
    //     and runtime wiring of FieldCrosshairState + canTransitionDinosaurAnim.
    {
        FR_REQUIRE(std::string(pp::kCrosshairModelSection) == "ModelFiles");
        FR_REQUIRE(std::string(pp::kCrosshairModelGroup) == "Weapons");
        FR_REQUIRE(std::string(pp::kCrosshairModelName) == "Crosshair");
        FR_REQUIRE(pp::kCrosshairModelScale == 16.0f);
        FR_REQUIRE(std::string(pp::kCrosshairDefaultAnimName) == "Normal");
        FR_REQUIRE(pp::kCrosshairInitialAlphaOrScale == 1.0f);
        FR_REQUIRE(std::string(pp::kRifleScopeModelName) == "Scope");
        FR_REQUIRE(pp::isCrosshairVisible(1u));
        FR_REQUIRE(!pp::isCrosshairVisible(0u));
        FR_REQUIRE(!pp::isCrosshairVisible(2u));

        pp::FieldCrosshairState ch{};
        FR_REQUIRE(ch.rangeMeters == pp::kCrosshairDefaultRange);
        FR_REQUIRE(ch.showWeaponViewmodel());
        FR_REQUIRE(ch.visible());
        ch.binocActive = true;
        FR_REQUIRE(!ch.showWeaponViewmodel());
        ch.binocActive = false;
        ch.scopeActive = true;
        FR_REQUIRE(!ch.showWeaponViewmodel());
        ch.scopeActive = false;
        FR_REQUIRE(pp::shouldUpdateCrosshairRange(ch, 0.0f));
        FR_REQUIRE(!pp::shouldUpdateCrosshairRange(ch, 0.10f));
        FR_REQUIRE(!pp::shouldUpdateCrosshairRange(ch, 0.10f));
        FR_REQUIRE(pp::shouldUpdateCrosshairRange(ch, 0.06f));

        FR_REQUIRE(std::string(pp::kDinosaurAnimKeyFormat) == "Anim%s");
        FR_REQUIRE(pp::kDinosaurAnimEventFrameReset == -1);
        FR_REQUIRE(!pp::shouldResetDinosaurAnimEventFrame(2, 2, 5, 5));
        FR_REQUIRE(pp::shouldResetDinosaurAnimEventFrame(3, 2, 5, 5));
        FR_REQUIRE(pp::shouldResetDinosaurAnimEventFrame(2, 2, 4, 5));

        pp::WildlifeAgent animAgent{};
        animAgent.animStateId = 0;
        animAgent.animBlocked = true;
        pp::detail::wildlife::enterState(animAgent, pp::WildlifeBehaviorState::Alert, 1.0);
        FR_REQUIRE(animAgent.behavior == pp::WildlifeBehaviorState::Alert);
        FR_REQUIRE(animAgent.animStateId == 0);
        animAgent.animBlocked = false;
        pp::detail::wildlife::enterState(animAgent, pp::WildlifeBehaviorState::Wander, 1.0);
        FR_REQUIRE(animAgent.animStateId == static_cast<std::int32_t>(pp::WildlifeBehaviorState::Wander));

        pp::FieldSessionConfig sCfg{};
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj1";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        sCfg.mission.objectives.push_back(obj);
        pp::FieldSession sess(sCfg);
        FR_REQUIRE(sess.isActive());
        auto chFlatGround = [](float, float) noexcept {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            return s;
        };
        FR_REQUIRE(sess.crosshairState().showWeaponViewmodel());
        sess.setCrosshairAttachments(true, false);
        const pp::FieldSessionStepResult stepHidden =
            sess.step(pp::FieldSessionInput{}, 0.016f, chFlatGround);
        FR_REQUIRE(!stepHidden.showWeaponViewmodel);
        FR_REQUIRE(stepHidden.crosshairRangeMeters == pp::kCrosshairDefaultRange);
        FR_REQUIRE(stepHidden.crosshairRangeUpdateDue);
        sess.setCrosshairAttachments(false, false);
        const pp::FieldSessionStepResult stepShown =
            sess.step(pp::FieldSessionInput{}, 0.016f, chFlatGround);
        FR_REQUIRE(stepShown.showWeaponViewmodel);
        FR_REQUIRE(!stepShown.crosshairRangeUpdateDue);
    }

    // 30. SDWTranqR vtable[1] scope constants, playback AnimEventTracker (SDinosaur[43]),
    //     and FieldSession crosshair rangefinder raycast (SDECrosshair[14]).
    {
        FR_REQUIRE(std::strcmp(pp::kTranqRifleScopeModelSection, "ModelFiles") == 0);
        FR_REQUIRE(std::strcmp(pp::kTranqRifleScopeModelGroup, "Equipment") == 0);
        FR_REQUIRE(std::strcmp(pp::kTranqRifleScopeModelName, "Scope") == 0);

        // AnimEventTracker matching SDinosaur::vtable[43] (0x0044F1B2).
        pp::AnimEventTracker tracker{};
        FR_REQUIRE(tracker.lastProcessedFrame == pp::kAnimEventFrameReset);
        FR_REQUIRE(pp::stepAnimEventFrame(tracker, 0, 2)); // anim index changed -> reset
        FR_REQUIRE(tracker.lastAnimIndex == 0);
        FR_REQUIRE(tracker.lastProcessedFrame == pp::kAnimEventFrameReset);
        FR_REQUIRE(!pp::stepAnimEventFrame(tracker, 0, 2)); // advances normally
        FR_REQUIRE(tracker.lastProcessedFrame == 2);
        FR_REQUIRE(!pp::stepAnimEventFrame(tracker, 0, 5));
        FR_REQUIRE(tracker.lastProcessedFrame == 5);
        FR_REQUIRE(pp::stepAnimEventFrame(tracker, 0, 1)); // backward wrap/rewind -> reset
        FR_REQUIRE(tracker.lastProcessedFrame == pp::kAnimEventFrameReset);
        FR_REQUIRE(pp::stepAnimEventFrame(tracker, 1, 1)); // clip change -> reset
        FR_REQUIRE(tracker.lastAnimIndex == 1);
        FR_REQUIRE(tracker.lastProcessedFrame == pp::kAnimEventFrameReset);

        // FieldSession rangefinder raycast against actor & world occluder on 250 ms cadence.
        pp::FieldSessionConfig rfCfg{};
        pp::FieldObjectiveSpec rfObj{};
        rfObj.id = "rf_obj";
        rfObj.role = pp::ObjectiveRole::Required;
        rfObj.targetCount = 1u;
        rfCfg.mission.objectives.push_back(rfObj);
        pp::FieldSession rfSess(rfCfg);
        FR_REQUIRE(rfSess.isActive());
        pp::FieldAnimalSpawn targetSpawn{};
        targetSpawn.position = pp::Point{0.0f, 0.0f, 20.0f};
        targetSpawn.species.halfExtents = pp::Point{2.0f, 2.0f, 2.0f};
        FR_REQUIRE(rfSess.addAnimal(targetSpawn));
        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            return s;
        };
        auto noWorld = [](pp::Point, pp::Point, float) noexcept -> pp::WorldOcclusionHit {
            return pp::WorldOcclusionHit{};
        };

        pp::FieldSessionInput rfIn{};
        rfIn.player.eyePosition = pp::Point{0.0f, 1.0f, 0.0f};
        rfIn.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
        const pp::FieldSessionStepResult hitStep =
            rfSess.step(rfIn, 0.016f, flatGround, noWorld);
        FR_REQUIRE(hitStep.crosshairRangeUpdateDue);
        FR_REQUIRE(hitStep.crosshairRangeMeters > 17.5f && hitStep.crosshairRangeMeters < 18.5f);

        // Within 250 ms cooldown: ray direction changes to miss, range stays cached.
        rfIn.player.aimDirection = pp::Point{0.0f, 1.0f, 0.0f};
        const pp::FieldSessionStepResult cachedStep =
            rfSess.step(rfIn, 0.050f, flatGround, noWorld);
        FR_REQUIRE(!cachedStep.crosshairRangeUpdateDue);
        FR_REQUIRE(cachedStep.crosshairRangeMeters == hitStep.crosshairRangeMeters);

        // After cooldown expires (stepped within FieldSession maxDt): miss resets range to -1.0f.
        pp::FieldSessionStepResult missStep{};
        for (int i = 0; i < 4; ++i) {
            missStep = rfSess.step(rfIn, 0.060f, flatGround, noWorld);
            if (missStep.crosshairRangeUpdateDue) break;
        }
        FR_REQUIRE(missStep.crosshairRangeUpdateDue);
        FR_REQUIRE(missStep.crosshairRangeMeters == pp::kCrosshairDefaultRange);

        // World occluder hit beyond weapon maxRange but within kCrosshairRangeRayDistance (1024.0f).
        auto farWall = [](pp::Point, pp::Point, float maxDist) noexcept -> pp::WorldOcclusionHit {
            pp::WorldOcclusionHit h{};
            if (maxDist >= 300.0f) {
                h.hit = true;
                h.distance = 300.0f;
                h.normal = pp::Point{0.0f, 0.0f, -1.0f};
            }
            return h;
        };
        pp::FieldSessionStepResult wallStep{};
        for (int i = 0; i < 6; ++i) {
            wallStep = rfSess.step(rfIn, 0.060f, flatGround, farWall);
            if (wallStep.crosshairRangeUpdateDue) break;
        }
        FR_REQUIRE(wallStep.crosshairRangeUpdateDue);
        FR_REQUIRE(std::fabs(wallStep.crosshairRangeMeters - 300.0f) < 1e-3f);
    }

    // 31. SDWShrink vtable[4] beam gate, SDWRail vtable[1]/[17]/[18] loop audio cue transitions,
    //     and SDinosaurBrain vtable[1] subinterest selection.
    {
        // SDWShrink::vtable[4] (0x00465A8D): beam visible iff ShrinkRay, state==2, flags&1.
        FR_REQUIRE(pp::kWeaponGunKindShrinkRay ==
                   static_cast<std::uint8_t>(pp::WildlifeGunKind::ShrinkRay));
        FR_REQUIRE(pp::kWeaponGunKindRailGun ==
                   static_cast<std::uint8_t>(pp::WildlifeGunKind::RailGun));
        FR_REQUIRE(pp::weaponLoopSoundName(pp::kWeaponGunKindRailGun) != nullptr);
        FR_REQUIRE(std::strcmp(pp::weaponLoopSoundName(pp::kWeaponGunKindRailGun),
                               "ws-railgun-loop") == 0);
        FR_REQUIRE(pp::weaponLoopSoundName(pp::kWeaponGunKindShrinkRay) != nullptr);
        FR_REQUIRE(std::strcmp(pp::weaponLoopSoundName(pp::kWeaponGunKindShrinkRay),
                               "ws-shrinkray-hum-loop") == 0);
        FR_REQUIRE(pp::weaponLoopSoundName(0u) == nullptr);

        pp::FieldWeaponConfig shrinkCfg{};
        shrinkCfg.gunKind = pp::kWeaponGunKindShrinkRay;
        pp::FieldWeaponState shrinkState = pp::makeFieldWeaponState(shrinkCfg);
        pp::FieldWeaponInput idleIn{};
        shrinkState.exeWeaponState = pp::kWeaponStateActive;
        shrinkState.exeWeaponFlags = 0u;
        FR_REQUIRE(!pp::stepFieldWeaponState(shrinkState, shrinkCfg, idleIn, 0.016f).showShrinkBeam);
        shrinkState.exeWeaponFlags = 1u;
        FR_REQUIRE(pp::stepFieldWeaponState(shrinkState, shrinkCfg, idleIn, 0.016f).showShrinkBeam);
        shrinkState.exeWeaponState = pp::kWeaponStateZoomBlocked3;
        FR_REQUIRE(!pp::stepFieldWeaponState(shrinkState, shrinkCfg, idleIn, 0.016f).showShrinkBeam);

        // SDWRail::vtable[17]/[18] (0x00464086 / 0x004640C8): start/stop "ws-railgun-loop" cue.
        pp::FieldSessionConfig railCfg{};
        railCfg.weapon.gunKind = pp::kWeaponGunKindRailGun;
        pp::FieldObjectiveSpec railObj{};
        railObj.id = "rail_obj";
        railObj.role = pp::ObjectiveRole::Required;
        railObj.targetCount = 1u;
        railCfg.mission.objectives.push_back(railObj);
        pp::FieldSession railSess(railCfg);
        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            return s;
        };
        pp::FieldSessionInput railIn{};
        railIn.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
        railIn.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};

        railSess.setWeaponExeState(pp::kWeaponStateActive, 1u);
        const auto startStep = railSess.step(railIn, 0.016f, flatGround);
        FR_REQUIRE(startStep.weaponLoopSoundActive);
        FR_REQUIRE(startStep.weaponLoopSoundName != nullptr &&
                   std::strcmp(startStep.weaponLoopSoundName, "ws-railgun-loop") == 0);
        FR_REQUIRE(startStep.audioCues.size() == 1u);
        FR_REQUIRE(startStep.audioCues[0].looping);
        FR_REQUIRE(!startStep.audioCues[0].stopLoop);
        FR_REQUIRE(startStep.audioCues[0].soundGroup != nullptr &&
                   std::strcmp(startStep.audioCues[0].soundGroup, "Weapon") == 0);
        FR_REQUIRE(startStep.audioCues[0].soundName != nullptr &&
                   std::strcmp(startStep.audioCues[0].soundName, "ws-railgun-loop") == 0);

        // Steady state: no duplicate start cue.
        const auto steadyStep = railSess.step(railIn, 0.016f, flatGround);
        FR_REQUIRE(steadyStep.weaponLoopSoundActive);
        FR_REQUIRE(steadyStep.audioCues.empty());

        // Deactivate flag -> emits stopLoop cue.
        railSess.setWeaponExeState(pp::kWeaponStateActive, 0u);
        const auto stopStep = railSess.step(railIn, 0.016f, flatGround);
        FR_REQUIRE(!stopStep.weaponLoopSoundActive);
        FR_REQUIRE(stopStep.audioCues.size() == 1u);
        FR_REQUIRE(!stopStep.audioCues[0].looping);
        FR_REQUIRE(stopStep.audioCues[0].stopLoop);
        FR_REQUIRE(stopStep.audioCues[0].soundName != nullptr &&
                   std::strcmp(stopStep.audioCues[0].soundName, "ws-railgun-loop") == 0);

        // SDinosaurBrain::vtable[1] (0x0045BC2F) subinterest slot selection.
        FR_REQUIRE(std::strcmp(pp::kBrainSubInterestUnknown, "????") == 0);
        FR_REQUIRE(pp::selectDinosaurBrainSubInterestSlot(pp::kBrainInterestSub1, 11, 22) == 11);
        FR_REQUIRE(pp::selectDinosaurBrainSubInterestSlot(pp::kBrainInterestSub2, 11, 22) == 22);
        FR_REQUIRE(pp::selectDinosaurBrainSubInterestSlot(0u, 11, 22) == -1);
    }

    // 32. SDWShrink vtable[17]/[18] loop audio cue transitions and
    //     SDinosaur vtable[37]/[38]/[45] movement speed & terrain pitch helpers.
    {
        pp::FieldSessionConfig shrinkSessCfg{};
        shrinkSessCfg.weapon.gunKind = pp::kWeaponGunKindShrinkRay;
        pp::FieldObjectiveSpec shrinkObj{};
        shrinkObj.id = "shrink_obj";
        shrinkObj.role = pp::ObjectiveRole::Required;
        shrinkObj.targetCount = 1u;
        shrinkSessCfg.mission.objectives.push_back(shrinkObj);
        pp::FieldSession shrinkSess(shrinkSessCfg);
        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            return s;
        };
        pp::FieldSessionInput shrinkIn{};
        shrinkIn.player.eyePosition = pp::Point{0.0f, 1.5f, 0.0f};
        shrinkIn.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};

        shrinkSess.setWeaponExeState(pp::kWeaponStateActive, 1u);
        const auto startStep = shrinkSess.step(shrinkIn, 0.016f, flatGround);
        FR_REQUIRE(startStep.showShrinkBeam);
        FR_REQUIRE(startStep.weaponLoopSoundActive);
        FR_REQUIRE(startStep.weaponLoopSoundName != nullptr &&
                   std::strcmp(startStep.weaponLoopSoundName, "ws-shrinkray-hum-loop") == 0);
        FR_REQUIRE(startStep.audioCues.size() == 1u);
        FR_REQUIRE(startStep.audioCues[0].looping);
        FR_REQUIRE(!startStep.audioCues[0].stopLoop);
        FR_REQUIRE(std::strcmp(startStep.audioCues[0].soundName, "ws-shrinkray-hum-loop") == 0);

        shrinkSess.setWeaponExeState(pp::kWeaponStateActive, 0u);
        const auto stopStep = shrinkSess.step(shrinkIn, 0.016f, flatGround);
        FR_REQUIRE(!stopStep.showShrinkBeam);
        FR_REQUIRE(!stopStep.weaponLoopSoundActive);
        FR_REQUIRE(stopStep.audioCues.size() == 1u);
        FR_REQUIRE(stopStep.audioCues[0].stopLoop);
        FR_REQUIRE(std::strcmp(stopStep.audioCues[0].soundName, "ws-shrinkray-hum-loop") == 0);

        // SDinosaur::vtable[38] (0x0044DB44) & vtable[37] (0x0044D838).
        FR_REQUIRE(pp::computeDinosaurRunSpeed(false, 12.0f, 1.0f, 1.0f) == 0.0f);
        FR_REQUIRE(std::fabs(pp::computeDinosaurRunSpeed(true, 10.0f, 1.5f, 0.5f) - 7.5f) < 1e-5f);
        FR_REQUIRE(pp::computeDinosaurMoveSpeedBase(true, pp::kDinosaurMoveStateWalk, 4.0f, 10.0f, 1.0f, false) == 4.0f);
        FR_REQUIRE(pp::computeDinosaurMoveSpeedBase(true, pp::kDinosaurMoveStateRun4, 4.0f, 10.0f, 1.0f, false) == 10.0f);
        FR_REQUIRE(pp::computeDinosaurMoveSpeedBase(true, pp::kDinosaurMoveStateRun6, 4.0f, 10.0f, 1.0f, false) == 10.0f);
        FR_REQUIRE(pp::computeDinosaurMoveSpeedBase(true, 0, 4.0f, 10.0f, 0.5f, false) == 4.0f);
        FR_REQUIRE(pp::computeDinosaurMoveSpeedBase(true, 0, 4.0f, 10.0f, 0.05f, false) == 0.0f);
        FR_REQUIRE(pp::computeDinosaurMoveSpeedBase(true, pp::kDinosaurMoveStateBlocked11, 4.0f, 10.0f, 1.0f, false) == 0.0f);
        FR_REQUIRE(pp::computeDinosaurMoveSpeedBase(true, pp::kDinosaurMoveStateBlocked12, 4.0f, 10.0f, 1.0f, false) == 0.0f);
        FR_REQUIRE(pp::computeDinosaurMoveSpeedBase(true, 0, 4.0f, 10.0f, 1.0f, true) == 0.0f);

        // SDinosaur::vtable[45] (0x0044F73A) terrain pitch slew.
        FR_REQUIRE(pp::stepDinosaurTerrainPitch(0.0f, true, false, 10.0f, 2.0f) == 5.0f);
        FR_REQUIRE(pp::stepDinosaurTerrainPitch(20.0f, true, false, 10.0f, 5.0f) == 15.0f);
        FR_REQUIRE(pp::stepDinosaurTerrainPitch(12.0f, true, false, 10.0f, 5.0f) == 12.0f);
        FR_REQUIRE(pp::stepDinosaurTerrainPitch(12.0f, false, false, 10.0f, 5.0f) == 0.0f);
        FR_REQUIRE(pp::stepDinosaurTerrainPitch(12.0f, true, true, 10.0f, 5.0f) == 12.0f);
    }

    // 33. Wired SDinosaur vtable[37]/[38] speed helpers and vtable[45] terrain pitch slew in stepWildlifeAgent.
    {
        pp::WildlifeSpeciesTuning sp{};
        sp.wanderSpeed = 3.5f;
        sp.fleeSpeed = 8.0f;
        sp.chargeSpeed = 10.5f;
        sp.halfExtents = pp::Point{0.6f, 0.9f, 1.0f};
        sp.maxSlopeRadians = 1.0f;

        FR_REQUIRE(std::fabs(pp::resolveDinosaurMaxSpeed(sp, 1.5f) - 15.75f) < 1e-4f);
        FR_REQUIRE(pp::resolveDinosaurMaxSpeed(sp, 0.0f) == 0.0f);
        FR_REQUIRE(std::fabs(pp::resolveDinosaurExeSpeed(sp, pp::kDinosaurStateWalk, 2.0f, 0.0f, false) - 7.0f) < 1e-4f);
        FR_REQUIRE(std::fabs(pp::resolveDinosaurExeSpeed(sp, pp::kDinosaurStateRun, 1.0f, 0.0f, false) - 10.5f) < 1e-4f);
        FR_REQUIRE(std::fabs(pp::resolveDinosaurExeSpeed(sp, pp::kDinosaurStateFlee, 1.0f, 0.0f, false) - 10.5f) < 1e-4f);
        FR_REQUIRE(std::fabs(pp::resolveDinosaurExeSpeed(sp, 0u, 1.0f, 0.5f, false) - 3.5f) < 1e-4f);
        FR_REQUIRE(pp::resolveDinosaurExeSpeed(sp, 0u, 1.0f, 0.05f, false) == 0.0f);
        FR_REQUIRE(pp::resolveDinosaurExeSpeed(sp, static_cast<std::uint32_t>(pp::kDinosaurMoveStateBlocked11), 1.0f, 1.0f, false) == 0.0f);
        FR_REQUIRE(pp::resolveDinosaurExeSpeed(sp, 0u, 1.0f, 1.0f, true) == 0.0f);

        auto slopedGround = [](float, float z) noexcept -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = z * 0.25f; // ~14.04 deg upward slope along +Z
            return s;
        };
        pp::WildlifeMissionTuning mission{};
        mission.maxDtSeconds = 0.1f;
        pp::WildlifePlayerStimulus noPlayer{};

        pp::WildlifeAgent ag{};
        ag.position = pp::Point{0.0f, 0.0f, 0.0f};
        ag.yaw = 0.0f; // facing +Z
        ag.grounded = true;
        ag.behavior = pp::WildlifeBehaviorState::Wander;
        ag.waypoint = pp::Point{0.0f, 10.0f, 40.0f};
        ag.stateDurationSeconds = 5.0f;

        const auto w1 = pp::stepWildlifeAgent(ag, noPlayer, 0.05f, sp, mission, slopedGround);
        // target = (0 - 14.04) * 2 = -28.08 -> slew from 0 by -5.0 deg
        FR_REQUIRE(std::fabs(ag.pitchDeg - (-5.0f)) < 1e-4f);
        FR_REQUIRE(std::fabs(w1.terrainPitchDeg - (-5.0f)) < 1e-4f);

        // Incapacitated agent smoothly conforms to terrain slope pitch so downed dinos never float on hills.
        ag.behavior = pp::WildlifeBehaviorState::Asleep;
        ag.vitals.status = pp::ActorVitalStatus::Asleep;
        ag.vitals.sleepRemainingSeconds = 10.0f;
        const auto wSleep = pp::stepWildlifeAgent(ag, noPlayer, 0.05f, sp, mission, slopedGround);
        FR_REQUIRE(std::isfinite(ag.pitchDeg) && ag.pitchDeg > -5.0f);
        FR_REQUIRE(std::fabs(wSleep.terrainPitchDeg - ag.pitchDeg) < 1e-4f);

        // Idle active agent snaps pitch back to 0.0f.
        ag.behavior = pp::WildlifeBehaviorState::Idle;
        ag.vitals.status = pp::ActorVitalStatus::Awake;
        ag.vitals.sleepRemainingSeconds = 0.0f;
        ag.stateDurationSeconds = 10.0f;
        const auto wIdle = pp::stepWildlifeAgent(ag, noPlayer, 0.05f, sp, mission, slopedGround);
        FR_REQUIRE(ag.pitchDeg == 0.0f);
        FR_REQUIRE(wIdle.terrainPitchDeg == 0.0f);
    }

    // 34. Wired SPlayer vtable[37]/[40] hurt screen flash & hurt/death audio cue slots.
    {
        FR_REQUIRE(std::string_view(pp::kPlayerSoundGroup) == "PlayerSounds");
        FR_REQUIRE(std::string_view(pp::kPlayerPainSoundNames[0]) == "player-pain01");
        FR_REQUIRE(std::string_view(pp::kPlayerPainSoundNames[1]) == "player-pain02");
        FR_REQUIRE(std::string_view(pp::kPlayerPainSoundNames[2]) == "player-pain03");
        FR_REQUIRE(pp::selectPlayerHurtSoundSlot(0u) == 11u);
        FR_REQUIRE(pp::selectPlayerHurtSoundSlot(1u) == 12u);
        FR_REQUIRE(pp::selectPlayerHurtSoundSlot(2u) == 13u);
        FR_REQUIRE(pp::selectPlayerHurtSoundSlot(3u) == 11u);

        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            return s;
        };

        pp::FieldSessionConfig cfg{};
        cfg.player.maxHealth = 100.0f;
        cfg.player.chargeContactDamage = 60.0f;
        cfg.player.useSpeciesAttackDamage = false;
        cfg.player.chargeDamageCooldownSeconds = 0.0f;
        cfg.mission.missionId = "hurt_flash_slots";
        cfg.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec obj{};
        obj.id = "survive";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        cfg.mission.objectives = {obj};

        pp::FieldAnimalSpawn spawn{};
        spawn.actorId = 42u;
        spawn.position = pp::Point{0.0f, 0.0f, 1.5f};
        spawn.yawRadians = 3.14159265f;
        spawn.species.maxHealth = 200.0f;
        spawn.species.canCharge = true;
        spawn.species.canFlee = false;
        spawn.species.aggression = 1.0f;
        spawn.species.chargeSpeed = 10.0f;
        spawn.species.chargeContactRadius = 3.0f;
        spawn.species.chargeCooldownSeconds = 0.0f;
        spawn.species.chargeTriggerRange = 20.0f;
        spawn.species.sightRange = 30.0f;
        spawn.species.halfExtents = pp::Point{1.0f, 1.0f, 1.0f};

        pp::FieldSession session(cfg, {spawn});
        session.placeAnimals(flatGround);
        if (auto* a = session.findMutableAnimal(42u)) {
            pp::applyWildlifeShot(a->agent, pp::makeDamageShotPayload(1.0f), a->species,
                                  cfg.wildlife, pp::Point{0.0f, 1.6f, 0.0f}, true);
        }

        pp::FieldSessionInput input{};
        input.player.present = true;
        input.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
        input.player.eyePosition = pp::Point{0.0f, 1.6f, 0.0f};
        input.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
        input.weapon.fireHeld = false;

        // Fresh player starts unhurt (hurtState == 0), so the first charge hit emits hurtFlash
        // and PlayerSounds slot 11 (SPlayer::vtable[37], 0x004B6738..0x004B67DA).
        FR_REQUIRE(session.player().hurtState == pp::kPlayerStateUnhurt);
        FR_REQUIRE(!pp::playerStateIsHurt(session.player().hurtState));

        // First hit (100 -> 40): hurtState transitions 0 -> 5; emits hurtFlash + hurt slot 11.
        pp::FieldSessionStepResult step1{};
        for (int i = 0; i < 40 && !step1.anyChargeContact; ++i) {
            step1 = session.step(input, 0.05f, flatGround);
        }
        FR_REQUIRE(step1.anyChargeContact);
        FR_REQUIRE(std::fabs(step1.playerHealth - 40.0f) < 1e-4f);
        FR_REQUIRE(step1.playerHurtState == pp::kPlayerStateHurtMedium);
        FR_REQUIRE(step1.hurtFlash.active);
        FR_REQUIRE(std::fabs(step1.hurtFlash.durationOrScale - pp::kPlayerHurtFlashArg0) < 1e-6f);
        FR_REQUIRE(std::fabs(step1.hurtFlash.r - pp::kPlayerHurtFlashR) < 1e-6f);
        FR_REQUIRE(std::fabs(step1.hurtFlash.g - pp::kPlayerHurtFlashG) < 1e-6f);
        FR_REQUIRE(std::fabs(step1.hurtFlash.b - pp::kPlayerHurtFlashB) < 1e-6f);
        FR_REQUIRE(std::fabs(step1.hurtFlash.alpha - pp::kPlayerHurtFlashAlpha) < 1e-6f);
        bool sawHurtCue = false;
        for (const auto& cue : step1.audioCues) {
            if (cue.actorId == session.player().id &&
                cue.soundSlot == pp::kPlayerHurtSoundSlotMin &&
                cue.soundGroup != nullptr &&
                std::string_view(cue.soundGroup) == "PlayerSounds") {
                sawHurtCue = true;
            }
        }
        FR_REQUIRE(sawHurtCue);

        // Second hit (40 -> 0) is lethal: emits death sound slot 9 (kPlayerDeathSoundSlotSecondary).
        pp::FieldSessionStepResult step2{};
        for (int i = 0; i < 40 && !step2.playerDownedThisTick; ++i) {
            step2 = session.step(input, 0.05f, flatGround);
        }
        FR_REQUIRE(step2.playerDownedThisTick);
        FR_REQUIRE(step2.playerHurtState == pp::kPlayerStateDeathDefault);
        bool sawDeathCue = false;
        for (const auto& cue : step2.audioCues) {
            if (cue.actorId == session.player().id &&
                cue.soundSlot == pp::kPlayerDeathSoundSlotSecondary &&
                cue.soundGroup != nullptr &&
                std::string_view(cue.soundGroup) == "PlayerSounds") {
                sawDeathCue = true;
            }
        }
        FR_REQUIRE(sawDeathCue);
    }

    // 35. SPlayer::vtable[40] (0x004B622B..0x004B62D3) death sound slot dispatch for
    // killAnimType == 1 (state 8 -> slots {10, 9}) and SDinosaur::vtable[42] (0x0044F08A)
    // periodic pulse/jitter timer.
    {
        std::uint32_t slots[2]{};
        FR_REQUIRE(pp::selectPlayerDeathSoundSlots(pp::kPlayerStateDeathDefault, slots) == 1u);
        FR_REQUIRE(slots[0] == pp::kPlayerDeathSoundSlotSecondary);
        FR_REQUIRE(pp::selectPlayerDeathSoundSlots(pp::kPlayerStateDeathAnim2, slots) == 1u);
        FR_REQUIRE(slots[0] == pp::kPlayerDeathSoundSlotSecondary);
        FR_REQUIRE(pp::selectPlayerDeathSoundSlots(pp::kPlayerStateDeathAnim1, slots) == 2u);
        FR_REQUIRE(slots[0] == pp::kPlayerDeathSoundSlotPrimary);
        FR_REQUIRE(slots[1] == pp::kPlayerDeathSoundSlotSecondary);

        auto flatGround = [](float, float) {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            return s;
        };

        pp::FieldSessionConfig cfg{};
        cfg.player.maxHealth = 50.0f;
        cfg.player.chargeContactDamage = 60.0f;
        cfg.player.useSpeciesAttackDamage = false;
        cfg.player.chargeDamageCooldownSeconds = 0.0f;
        cfg.mission.missionId = "death_slots";
        cfg.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec obj{};
        obj.id = "survive";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        cfg.mission.objectives = {obj};

        pp::FieldAnimalSpawn spawn{};
        spawn.actorId = 9001u;
        spawn.position = pp::Point{0.0f, 0.0f, 1.5f};
        spawn.yawRadians = 3.14159265f;
        spawn.species.maxHealth = 200.0f;
        spawn.species.canCharge = true;
        spawn.species.canFlee = false;
        spawn.species.aggression = 1.0f;
        spawn.species.chargeSpeed = 10.0f;
        spawn.species.chargeContactRadius = 3.0f;
        spawn.species.chargeCooldownSeconds = 0.0f;
        spawn.species.chargeTriggerRange = 20.0f;
        spawn.species.sightRange = 30.0f;
        spawn.species.killAnimType = 1;
        spawn.species.halfExtents = pp::Point{1.0f, 1.0f, 1.0f};

        pp::FieldSession session(cfg, {spawn});
        session.placeAnimals(flatGround);
        if (auto* a = session.findMutableAnimal(9001u)) {
            pp::applyWildlifeShot(a->agent, pp::makeDamageShotPayload(1.0f), a->species,
                                  cfg.wildlife, pp::Point{0.0f, 1.6f, 0.0f}, true);
        }

        pp::FieldSessionInput input{};
        input.player.present = true;
        input.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
        input.player.eyePosition = pp::Point{0.0f, 1.6f, 0.0f};
        input.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};

        pp::FieldSessionStepResult step{};
        for (int i = 0; i < 40 && !step.playerDownedThisTick; ++i) {
            step = session.step(input, 0.05f, flatGround);
        }
        FR_REQUIRE(step.playerDownedThisTick);
        FR_REQUIRE(step.playerHurtState == pp::kPlayerStateDeathAnim1);
        std::vector<std::uint32_t> deathSlots;
        for (const auto& cue : step.audioCues) {
            if (cue.actorId == session.player().id &&
                cue.soundGroup != nullptr &&
                std::string_view(cue.soundGroup) == "PlayerSounds") {
                deathSlots.push_back(cue.soundSlot);
            }
        }
        FR_REQUIRE(deathSlots.size() == 2u);
        FR_REQUIRE(deathSlots[0] == pp::kPlayerDeathSoundSlotPrimary);
        FR_REQUIRE(deathSlots[1] == pp::kPlayerDeathSoundSlotSecondary);

        pp::DinosaurCallTimerState call{};
        call.active = false;
        call.nextCallMs = 50;
        call.remainingMs = 100;
        call.baseCallScale = 2.0f;
        call.minIntervalMs = 200;
        call.maxIntervalMs = 600;
        const auto inactiveOut = pp::stepDinosaurCallTimer(call, 0.1f, 3.0f, 0.0, 0.5);
        FR_REQUIRE(!inactiveOut.emittedCall);
        FR_REQUIRE(call.nextCallMs == 50);

        call.active = true;
        const auto waitOut = pp::stepDinosaurCallTimer(call, 0.02f, 3.0f, 0.0, 0.5);
        FR_REQUIRE(!waitOut.emittedCall);
        FR_REQUIRE(call.nextCallMs == 30);
        FR_REQUIRE(call.remainingMs == 80);

        // Triggers on nextCallMs <= 0 with rand01Pitch = 1.0 -> 3.0 * 2.0 * 1.2 = 7.2,
        // and resets nextCallMs to 200 + int(0.5 * 400) = 400 ms.
        const auto trigOut = pp::stepDinosaurCallTimer(call, 0.05f, 3.0f, 1.0, 0.5);
        FR_REQUIRE(trigOut.emittedCall);
        FR_REQUIRE(std::fabs(trigOut.callScale - 7.2f) < 1e-5f);
        FR_REQUIRE(call.nextCallMs == 400);
        FR_REQUIRE(call.active);

        // Duration expires (30 - 50 <= 0) -> deactivates.
        const auto endOut = pp::stepDinosaurCallTimer(call, 0.05f, 3.0f, 0.0, 0.5);
        FR_REQUIRE(!endOut.emittedCall);
        FR_REQUIRE(endOut.deactivated);
        FR_REQUIRE(!call.active);
    }

    // 36. SPlayer::vtable[26] (0x004B6AED) collision classification priority &
    // out-of-bounds message gate, plus SDWStasis::vtable[1] (0x004663D6) owner flag gate.
    {
        FR_REQUIRE(pp::classifyPlayerCollision(0u) == pp::PlayerCollisionKind::None);
        FR_REQUIRE(pp::classifyPlayerCollision(pp::kPlayerCollideStaticActor |
                                               pp::kPlayerCollideTree |
                                               pp::kPlayerCollideWater) ==
                   pp::PlayerCollisionKind::StaticActor);
        FR_REQUIRE(pp::classifyPlayerCollision(pp::kPlayerCollideTreePixel |
                                               pp::kPlayerCollideTree) ==
                   pp::PlayerCollisionKind::TreePixel);
        FR_REQUIRE(pp::classifyPlayerCollision(pp::kPlayerCollideTree |
                                               pp::kPlayerCollideTerrain) ==
                   pp::PlayerCollisionKind::Tree);
        FR_REQUIRE(pp::classifyPlayerCollision(pp::kPlayerCollideTerrain |
                                               pp::kPlayerCollideWater) ==
                   pp::PlayerCollisionKind::Terrain);
        FR_REQUIRE(pp::classifyPlayerCollision(pp::kPlayerCollideWater |
                                               pp::kPlayerCollideActor) ==
                   pp::PlayerCollisionKind::Water);
        FR_REQUIRE(pp::classifyPlayerCollision(pp::kPlayerCollideActor) ==
                   pp::PlayerCollisionKind::OtherActor);

        FR_REQUIRE(pp::shouldShowOutOfBoundsMessage(pp::kPlayerCollideTerrain, true, false));
        FR_REQUIRE(!pp::shouldShowOutOfBoundsMessage(pp::kPlayerCollideTerrain, false, false));
        FR_REQUIRE(!pp::shouldShowOutOfBoundsMessage(pp::kPlayerCollideTerrain, true, true));
        FR_REQUIRE(!pp::shouldShowOutOfBoundsMessage(pp::kPlayerCollideTree, true, false));
        FR_REQUIRE(!pp::shouldShowOutOfBoundsMessage(
            pp::kPlayerCollideStaticActor | pp::kPlayerCollideTerrain, true, false));
        FR_REQUIRE(!pp::shouldTriggerOutOfBoundsMessage(
            pp::kPlayerCollideStaticActor | pp::kPlayerCollideTerrain, true, false));
        FR_REQUIRE(pp::shouldTriggerOutOfBoundsMessage(pp::kPlayerCollideTerrain, true, false));
        FR_REQUIRE(std::string_view(pp::kPlayerOutOfBoundsMessageKey) == "screens.scr:outofbounds");
        FR_REQUIRE(pp::kPlayerOutOfBoundsMessageDurationMs == 5000u);

        FR_REQUIRE(!pp::shouldEnableStasisOwnerFlag(false));
        FR_REQUIRE(pp::shouldEnableStasisOwnerFlag(true));
    }

    // 37. FieldBridge collision kind labels and hurtFlash/OOB stats defaults.
    {
        FR_REQUIRE(std::string_view(pp::playerCollisionKindLabel(pp::PlayerCollisionKind::None)) == "none");
        FR_REQUIRE(std::string_view(pp::playerCollisionKindLabel(pp::PlayerCollisionKind::StaticActor)) == "static_actor");
        FR_REQUIRE(std::string_view(pp::playerCollisionKindLabel(pp::PlayerCollisionKind::TreePixel)) == "tree_pixel");
        FR_REQUIRE(std::string_view(pp::playerCollisionKindLabel(pp::PlayerCollisionKind::Tree)) == "tree");
        FR_REQUIRE(std::string_view(pp::playerCollisionKindLabel(pp::PlayerCollisionKind::Terrain)) == "terrain");
        FR_REQUIRE(std::string_view(pp::playerCollisionKindLabel(pp::PlayerCollisionKind::Water)) == "water");
        FR_REQUIRE(std::string_view(pp::playerCollisionKindLabel(pp::PlayerCollisionKind::OtherActor)) == "other_actor");

        pp::FieldBridgeStats stats{};
        FR_REQUIRE(stats.hurtFlashTriggers == 0u);
        FR_REQUIRE(stats.hurtFlashDrawCalls == 0u);
        FR_REQUIRE(stats.outOfBoundsMessageEvents == 0u);
        FR_REQUIRE(stats.outOfBoundsBannerDrawCalls == 0u);
        FR_REQUIRE(stats.hudStatusDrawCalls == 0u);
        FR_REQUIRE(stats.lastCollisionKind == pp::PlayerCollisionKind::None);
        FR_REQUIRE(!stats.outOfBoundsMessageActive);
        FR_REQUIRE(stats.outOfBoundsMessageDurationMs == 0u);
        FR_REQUIRE(stats.outOfBoundsMessageKey == nullptr);
        FR_REQUIRE(stats.audioCuesDispatched == 0u);
        FR_REQUIRE(stats.audioWavDurationHits == 0u);
        FR_REQUIRE(stats.audioWavFilesRegistered == 0u);
        FR_REQUIRE(stats.audioLoopsStarted == 0u);
        FR_REQUIRE(stats.audioLoopsStopped == 0u);
        FR_REQUIRE(stats.audioActiveVoices == 0u);
        FR_REQUIRE(stats.audioActiveLoops == 0u);
        FR_REQUIRE(!stats.playerHurtVoiceActive);
    }

    // 38. AudioCueRouter voice tracking, SoundIndex stem resolution, weapon loop lifecycle,
    // and SPlayer::vtable[36] (0x004B68D0) voice->isPlaying() (0x518750) gate in FieldSession.
    {
        pp::SoundIndex soundIndex({"RailLoop.wav", "DinoCall.wav"});
        pp::AudioCueRouter router{};
        router.setDefaultOneShotDurationSeconds(0.5f);

        // Player hurt one-shot voice (slot 11): active while playing, retires after duration.
        pp::FieldAudioCueEvent hurtCue{};
        hurtCue.actorId = 1u;
        hurtCue.soundGroup = pp::kPlayerSoundGroup;
        hurtCue.soundSlot = pp::kPlayerHurtSlotFirst;
        const auto hurtRec = router.submitCue(hurtCue, &soundIndex);
        FR_REQUIRE(hurtRec.voiceId != 0u);
        FR_REQUIRE(router.hasActiveVoice(hurtRec.voiceId));
        FR_REQUIRE(router.isPlayerHurtVoicePlaying());
        FR_REQUIRE(router.isPlayerHurtAndPlaying(pp::kPlayerStateHurtMedium));
        FR_REQUIRE(!router.isPlayerHurtAndPlaying(pp::kPlayerStateUnhurt));
        FR_REQUIRE(!router.isPlayerHurtAndPlaying(pp::kPlayerStateDeathDefault));

        router.advance(0.6);
        FR_REQUIRE(!router.hasActiveVoice(hurtRec.voiceId));
        FR_REQUIRE(!router.isPlayerHurtVoicePlaying());
        FR_REQUIRE(!router.isPlayerHurtAndPlaying(pp::kPlayerStateHurtMedium));
        FR_REQUIRE(router.stats().playerHurtCues == 1u);
        FR_REQUIRE(router.stats().voicesRetired == 1u);

        // Player death cues (slots 10 & 9) and dinosaur call cue.
        pp::FieldAudioCueEvent deathCue{};
        deathCue.actorId = 1u;
        deathCue.soundGroup = pp::kPlayerSoundGroup;
        deathCue.soundSlot = pp::kPlayerDeathSoundSlotPrimary;
        router.submitCue(deathCue, &soundIndex);
        deathCue.soundSlot = pp::kPlayerDeathSoundSlotSecondary;
        router.submitCue(deathCue, &soundIndex);
        FR_REQUIRE(router.stats().playerDeathCues == 2u);

        pp::FieldAudioCueEvent callCue{};
        callCue.actorId = 42u;
        callCue.pitchScale = 1.2f;
        router.submitCue(callCue, &soundIndex);
        FR_REQUIRE(router.stats().dinosaurCallCues == 1u);

        // Weapon loop start -> refresh (dedupe) -> stopLoop with SoundIndex resolution.
        pp::FieldAudioCueEvent loopStart{};
        loopStart.actorId = 1u;
        loopStart.soundGroup = pp::kWeaponSoundGroup;
        loopStart.soundName = "RailLoop";
        loopStart.looping = true;
        const auto loopRec1 = router.submitCue(loopStart, &soundIndex);
        const auto loopRec2 = router.submitCue(loopStart, &soundIndex);
        FR_REQUIRE(loopRec1.voiceId == loopRec2.voiceId);
        FR_REQUIRE(loopRec1.resolvedWavIndices.size() == 1u);
        FR_REQUIRE(router.hasActiveLoop(1u, pp::kWeaponSoundGroup, "RailLoop"));
        FR_REQUIRE(router.stats().loopsStarted == 1u);
        FR_REQUIRE(router.stats().activeLoopCount == 1u);
        FR_REQUIRE(router.stats().wavResolutions >= 1u);

        pp::FieldAudioCueEvent loopStop = loopStart;
        loopStop.looping = false;
        loopStop.stopLoop = true;
        const auto stopRec = router.submitCue(loopStop, &soundIndex);
        FR_REQUIRE(stopRec.stoppedLoop);
        FR_REQUIRE(!router.hasActiveLoop(1u, pp::kWeaponSoundGroup, "RailLoop"));
        FR_REQUIRE(router.stats().loopsStopped == 1u);
        FR_REQUIRE(router.stats().activeLoopCount == 0u);

        // FieldSession external hurt-voice gate matching SPlayer::vtable[36] (0x004B68D0).
        pp::FieldSessionConfig cfg{};
        cfg.player.maxHealth = 100.0f;
        cfg.player.useSpeciesAttackDamage = true;
        cfg.player.useExeDamageScale = false;
        cfg.player.chargeDamageCooldownSeconds = 0.0f;
        cfg.mission.missionId = "hurt_voice_gate";
        cfg.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec obj{};
        obj.id = "survive";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        cfg.mission.objectives = {obj};

        pp::FieldAnimalSpawn spawn{};
        spawn.actorId = 9101u;
        spawn.position = pp::Point{0.0f, 0.0f, 1.5f};
        spawn.yawRadians = 3.14159265f;
        spawn.species.maxHealth = 100.0f;
        spawn.species.attackDamage = 25.0f;
        spawn.species.canCharge = true;
        spawn.species.canFlee = false;
        spawn.species.aggression = 1.0f;
        spawn.species.chargeSpeed = 10.0f;
        spawn.species.chargeContactRadius = 3.0f;
        spawn.species.chargeCooldownSeconds = 0.0f;
        spawn.species.chargeTriggerRange = 20.0f;
        spawn.species.sightRange = 30.0f;
        spawn.species.halfExtents = pp::Point{1.0f, 1.0f, 1.0f};

        pp::FieldSession session(cfg, {spawn});
        auto flatGround = [](float, float) {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            return s;
        };
        session.placeAnimals(flatGround);
        if (auto* a = session.findMutableAnimal(9101u)) {
            pp::applyWildlifeShot(a->agent, pp::makeDamageShotPayload(1.0f), a->species,
                                  cfg.wildlife, pp::Point{0.0f, 1.6f, 0.0f}, true);
        }

        pp::FieldSessionInput input{};
        input.player.present = true;
        input.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
        input.player.eyePosition = pp::Point{0.0f, 1.6f, 0.0f};
        input.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};

        // First hit (100 -> 75): unhurt -> hurtFlash emitted.
        session.setPlayerHurtVoicePlaying(false, true);
        pp::FieldSessionStepResult s1{};
        for (int i = 0; i < 40 && !s1.anyChargeContact; ++i) {
            s1 = session.step(input, 0.05f, flatGround);
        }
        FR_REQUIRE(s1.anyChargeContact);
        FR_REQUIRE(s1.hurtFlash.active);

        // Second hit (75 -> 50) while voice IS playing: vtable[36] returns true -> suppresses flash.
        session.setPlayerHurtVoicePlaying(true, true);
        pp::FieldSessionStepResult s2{};
        for (int i = 0; i < 40 && !s2.anyChargeContact; ++i) {
            s2 = session.step(input, 0.05f, flatGround);
        }
        FR_REQUIRE(s2.anyChargeContact);
        FR_REQUIRE(!s2.hurtFlash.active);

        // Third hit (50 -> 25) after voice STOPS: vtable[36] returns false -> re-emits flash!
        session.setPlayerHurtVoicePlaying(false, true);
        pp::FieldSessionStepResult s3{};
        for (int i = 0; i < 40 && !s3.anyChargeContact; ++i) {
            s3 = session.step(input, 0.05f, flatGround);
        }
        FR_REQUIRE(s3.anyChargeContact);
        FR_REQUIRE(s3.hurtFlash.active);

        // WAV duration registry: real waveDurationSeconds (sampleFrames / sampleRate) overrides placeholder.
        auto makePcm16MonoWav = [](std::uint32_t sampleRate, std::uint32_t frames) {
            const std::uint32_t dataSize = frames * 2u;
            const std::uint32_t riffSize = 36u + dataSize;
            std::vector<char> buf(44u + dataSize, '\0');
            auto put4 = [&](std::size_t off, const char* s) { std::memcpy(buf.data() + off, s, 4u); };
            auto putU32 = [&](std::size_t off, std::uint32_t v) { std::memcpy(buf.data() + off, &v, 4u); };
            auto putU16 = [&](std::size_t off, std::uint16_t v) { std::memcpy(buf.data() + off, &v, 2u); };
            put4(0u, "RIFF");
            putU32(4u, riffSize);
            put4(8u, "WAVE");
            put4(12u, "fmt ");
            putU32(16u, 16u);
            putU16(20u, 1u); // PCM
            putU16(22u, 1u); // mono
            putU32(24u, sampleRate);
            putU32(28u, sampleRate * 2u);
            putU16(32u, 2u); // blockAlign
            putU16(34u, 16u); // bitsPerSample
            put4(36u, "data");
            putU32(40u, dataSize);
            return buf;
        };

        pp::AudioCueRouter durRouter;
        FR_REQUIRE(!durRouter.setWavStemDuration("pain_01", 0.0f));
        FR_REQUIRE(!durRouter.setWavStemDuration("pain_01", -1.0f));
        FR_REQUIRE(durRouter.registeredWavDurationCount() == 0u);

        pp::Reader wavReader(makePcm16MonoWav(22050u, 11025u));
        const pp::Wave sampleWave(wavReader);
        FR_REQUIRE(std::fabs(pp::waveDurationSeconds(sampleWave) - 0.5f) < 1e-5f);
        FR_REQUIRE(durRouter.registerWaveDuration("Pain_01.WAV", sampleWave));
        FR_REQUIRE(durRouter.registeredWavDurationCount() == 1u);

        pp::SoundIndex durIndex({"pain_01.wav"});
        pp::FieldAudioCueEvent namedHurt{};
        namedHurt.actorId = 1u;
        namedHurt.soundGroup = pp::kPlayerSoundGroup;
        namedHurt.soundName = "pain_01";
        namedHurt.soundSlot = 11u;
        const auto rec = durRouter.submitCue(namedHurt, &durIndex);
        FR_REQUIRE(rec.voiceId != 0u);
        FR_REQUIRE(durRouter.stats().wavDurationHits == 1u);
        FR_REQUIRE(durRouter.isPlayerHurtVoicePlaying());
        durRouter.advance(0.45);
        FR_REQUIRE(durRouter.isPlayerHurtVoicePlaying());
        durRouter.advance(0.10);
        FR_REQUIRE(!durRouter.isPlayerHurtVoicePlaying());
        FR_REQUIRE(durRouter.stats().activeVoiceCount == 0u);
        durRouter.clearWavDurations();
        FR_REQUIRE(durRouter.registeredWavDurationCount() == 0u);

        // Startup directory scanner + sibling audio dir resolver + IAudioPlaybackBackend hooks.
        const auto resolvedAudio = pp::resolveSiblingAudioDir(
            std::filesystem::path("corpus") / "catalog" / "Dino.cat");
        FR_REQUIRE(resolvedAudio == std::filesystem::path("corpus") / "audio");

        std::error_code tmpEc;
        const std::filesystem::path tmpAudioDir =
            std::filesystem::temp_directory_path(tmpEc) / "pp_audio_scan_test";
        FR_REQUIRE(!tmpEc);
        std::filesystem::remove_all(tmpAudioDir, tmpEc);
        std::filesystem::create_directories(tmpAudioDir, tmpEc);
        FR_REQUIRE(!tmpEc);
        auto writeBytes = [&](const std::filesystem::path& p, const std::vector<char>& bytes) {
            std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
            FR_REQUIRE(ofs.is_open());
            ofs.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            FR_REQUIRE(ofs.good());
        };
        writeBytes(tmpAudioDir / "step_a.wav", makePcm16MonoWav(22050u, 5512u));  // ~0.25s
        writeBytes(tmpAudioDir / "ROAR_B.WAV", makePcm16MonoWav(22050u, 11025u)); // 0.50s
        writeBytes(tmpAudioDir / "corrupt.wav", {'B', 'A', 'D', '!'});

        struct MockAudioBackend final : pp::IAudioPlaybackBackend {
            std::uint64_t started = 0u;
            std::uint64_t stopped = 0u;
            double advancedSeconds = 0.0;
            bool reportPlaying = true;
            void onVoiceStarted(const pp::AudioVoiceHandle&) override { ++started; }
            void onVoiceStopped(std::uint64_t) override { ++stopped; }
            void onAdvance(double dt) override { advancedSeconds += dt; }
            bool isVoicePlaying(std::uint64_t) const noexcept override { return reportPlaying; }
        } mockBackend;

        pp::AudioCueRouter scanRouter;
        scanRouter.setPlaybackBackend(&mockBackend);
        const pp::WavDurationScanResult scanRes =
            pp::scanWavDurationsFromDirectory(tmpAudioDir, scanRouter);
        std::filesystem::remove_all(tmpAudioDir, tmpEc);

        FR_REQUIRE(scanRes.filesScanned == 3u);
        FR_REQUIRE(scanRes.durationsRegistered == 2u);
        FR_REQUIRE(scanRes.filesSkipped == 1u);
        FR_REQUIRE(scanRes.wavBasenames.size() == 2u);
        FR_REQUIRE(scanRes.wavBasenames[0] == "ROAR_B.WAV");
        FR_REQUIRE(scanRes.wavBasenames[1] == "step_a.wav");
        FR_REQUIRE(scanRes.totalDurationSeconds > 0.70 && scanRes.totalDurationSeconds < 0.80);

        pp::SoundIndex scanIndex(scanRes.wavBasenames);
        pp::FieldAudioCueEvent scanHurt{};
        scanHurt.actorId = 7u;
        scanHurt.soundGroup = pp::kPlayerSoundGroup;
        scanHurt.soundName = "roar_b";
        scanHurt.soundSlot = 11u;
        scanRouter.submitCue(scanHurt, &scanIndex);
        FR_REQUIRE(scanRouter.stats().wavDurationHits == 1u);
        FR_REQUIRE(mockBackend.started == 1u);
        FR_REQUIRE(scanRouter.isPlayerHurtVoicePlaying());

        mockBackend.reportPlaying = false;
        FR_REQUIRE(!scanRouter.isPlayerHurtVoicePlaying());
        mockBackend.reportPlaying = true;
        FR_REQUIRE(scanRouter.isPlayerHurtVoicePlaying());

        scanRouter.advance(0.55);
        FR_REQUIRE(mockBackend.stopped == 1u);
        FR_REQUIRE(std::fabs(mockBackend.advancedSeconds - 0.55) < 1e-6);
        FR_REQUIRE(!scanRouter.isPlayerHurtVoicePlaying());
    }

    // 39. XAudio2PlaybackBackend pure helpers & safe uninitialized/headless lifecycle.
    {
        pp::DecodedWave validPcm{};
        validPcm.sampleRate = 22050u;
        validPcm.channels = 1u;
        validPcm.samples = {0, 1000, -1000, 0};
        FR_REQUIRE(pp::isValidDecodedWaveForPlayback(validPcm));

        pp::DecodedWave badRate = validPcm;
        badRate.sampleRate = 0u;
        FR_REQUIRE(!pp::isValidDecodedWaveForPlayback(badRate));

        pp::DecodedWave badCh = validPcm;
        badCh.channels = 0u;
        FR_REQUIRE(!pp::isValidDecodedWaveForPlayback(badCh));

        pp::DecodedWave emptyPcm = validPcm;
        emptyPcm.samples.clear();
        FR_REQUIRE(!pp::isValidDecodedWaveForPlayback(emptyPcm));

        FR_REQUIRE(std::fabs(pp::clampXAudio2FrequencyRatio(1.25f) - 1.25f) < 1e-6f);
        FR_REQUIRE(std::fabs(pp::clampXAudio2FrequencyRatio(0.05f) - 0.25f) < 1e-6f);
        FR_REQUIRE(std::fabs(pp::clampXAudio2FrequencyRatio(9.0f) - 4.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(pp::clampXAudio2FrequencyRatio(0.0f) - 1.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(pp::clampXAudio2FrequencyRatio(-2.0f) - 1.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(pp::clampXAudio2FrequencyRatio(std::numeric_limits<float>::quiet_NaN()) - 1.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(pp::clampXAudio2FrequencyRatio(std::numeric_limits<float>::infinity()) - 1.0f) < 1e-6f);

        std::error_code tmpEc;
        const std::filesystem::path tmpBackendDir =
            std::filesystem::temp_directory_path(tmpEc) / "pp_xaudio2_path_test";
        FR_REQUIRE(!tmpEc);
        std::filesystem::remove_all(tmpBackendDir, tmpEc);
        std::filesystem::create_directories(tmpBackendDir, tmpEc);
        FR_REQUIRE(!tmpEc);
        {
            std::ofstream ofs(tmpBackendDir / "Pain_01.wav", std::ios::binary | std::ios::trunc);
            FR_REQUIRE(ofs.is_open());
            ofs.write("RIFF", 4);
        }

        pp::SoundIndex idx({"Pain_01.wav"});
        pp::AudioVoiceHandle vh{};
        vh.id = 1u;
        vh.soundName = "pain_01";
        vh.resolvedWavIndices = idx.lookupWavStem("pain_01");
        const auto resolvedPath = pp::resolveAudioCueWavPath(tmpBackendDir, vh, &idx);
        FR_REQUIRE(!resolvedPath.empty());
        FR_REQUIRE(resolvedPath.filename() == "Pain_01.wav");

        pp::AudioVoiceHandle vhStem{};
        vhStem.id = 2u;
        vhStem.soundName = "Pain_01";
        FR_REQUIRE(pp::resolveAudioCueWavPath(tmpBackendDir, vhStem, nullptr).filename() == "Pain_01.wav");

        pp::AudioVoiceHandle vhMissing{};
        vhMissing.id = 3u;
        vhMissing.soundName = "does_not_exist";
        FR_REQUIRE(pp::resolveAudioCueWavPath(tmpBackendDir, vhMissing, &idx).empty());
        std::filesystem::remove_all(tmpBackendDir, tmpEc);

        pp::XAudio2PlaybackBackend backend;
        FR_REQUIRE(!backend.isInitialized());
        FR_REQUIRE(!backend.cacheDecodedWave("pain_01", badRate));
        FR_REQUIRE(backend.cacheDecodedWave("Pain_01.WAV", validPcm));
        FR_REQUIRE(backend.stats().cachedWavCount == 1u);
        backend.onVoiceStarted(vh);
        backend.onAdvance(0.1);
        FR_REQUIRE(!backend.isVoicePlaying(vh.id));
        backend.onVoiceStopped(vh.id);
        backend.shutdown();
        FR_REQUIRE(!backend.isInitialized());
        FR_REQUIRE(backend.stats().cachedWavCount == 0u);
    }

    // 40. 3D audio spatialization/attenuation, listener updates, and looping voice forwarding.
    {
        FR_REQUIRE(!pp::isVoiceSpatialized(pp::kPlayerSoundGroup));
        FR_REQUIRE(!pp::isVoiceSpatialized(pp::kWeaponSoundGroup));
        FR_REQUIRE(pp::isVoiceSpatialized(nullptr));
        FR_REQUIRE(pp::isVoiceSpatialized("Dinosaur"));

        const pp::AudioListenerState listener =
            pp::AudioListenerState::fromYaw(pp::Point{0.0f, 0.0f, 0.0f}, 0.0f);
        pp::AudioSpatialParams sp{};
        sp.minDistance = 10.0f;
        sp.maxDistance = 100.0f;
        sp.rolloffFactor = 1.0f;

        // Non-spatialized player/weapon cues bypass attenuation and panning.
        const pp::AudioSpatialGain nonSpatial = pp::computeAudioSpatialGain(
            pp::Point{500.0f, 0.0f, 0.0f}, listener, sp, false);
        FR_REQUIRE(std::fabs(nonSpatial.gain - 1.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(nonSpatial.pan) < 1e-6f);

        // Inside minDistance: full gain, pure right pan.
        const pp::AudioSpatialGain nearRight = pp::computeAudioSpatialGain(
            pp::Point{8.0f, 0.0f, 0.0f}, listener, sp, true);
        FR_REQUIRE(std::fabs(nearRight.gain - 1.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(nearRight.pan - 1.0f) < 1e-5f);
        FR_REQUIRE(std::fabs(nearRight.distance - 8.0f) < 1e-5f);

        // Pure left at dist = 20: gain = 10 / (10 + 1 * 10) = 0.5, pan = -1.0.
        const pp::AudioSpatialGain midLeft = pp::computeAudioSpatialGain(
            pp::Point{-20.0f, 0.0f, 0.0f}, listener, sp, true);
        FR_REQUIRE(std::fabs(midLeft.gain - 0.5f) < 1e-5f);
        FR_REQUIRE(std::fabs(midLeft.pan + 1.0f) < 1e-5f);

        // Straight ahead at dist = 50: pan = 0.0, gain = 10 / 50 = 0.2.
        const pp::AudioSpatialGain ahead = pp::computeAudioSpatialGain(
            pp::Point{0.0f, 0.0f, 50.0f}, listener, sp, true);
        FR_REQUIRE(std::fabs(ahead.gain - 0.2f) < 1e-5f);
        FR_REQUIRE(std::fabs(ahead.pan) < 1e-5f);

        // Beyond maxDistance: gain = 0.0.
        const pp::AudioSpatialGain farAway = pp::computeAudioSpatialGain(
            pp::Point{0.0f, 0.0f, 150.0f}, listener, sp, true);
        FR_REQUIRE(std::fabs(farAway.gain) < 1e-6f);

        // Rotated listener (+90 deg yaw): forward = +X, right = -Z.
        // Source at +Z is full left (-1).
        const pp::AudioListenerState rotated =
            pp::AudioListenerState::fromYaw(pp::Point{0.0f, 0.0f, 0.0f}, 1.5707963267948966f);
        const pp::AudioSpatialGain rotCheck = pp::computeAudioSpatialGain(
            pp::Point{0.0f, 0.0f, 10.0f}, rotated, sp, true);
        FR_REQUIRE(std::fabs(rotCheck.pan + 1.0f) < 1e-4f);

        // Router forwards listener updates and looping voice updates to backend.
        struct SpatialMockBackend final : pp::IAudioPlaybackBackend {
            int listenerUpdates = 0;
            int voiceUpdates = 0;
            pp::Point lastListenerPos{0.0f, 0.0f, 0.0f};
            pp::Point lastVoicePos{0.0f, 0.0f, 0.0f};
            float lastPitch = 0.0f;
            void onVoiceStarted(const pp::AudioVoiceHandle&) override {}
            void onVoiceStopped(std::uint64_t) override {}
            void onAdvance(double) override {}
            bool isVoicePlaying(std::uint64_t) const noexcept override { return true; }
            void onVoiceUpdated(const pp::AudioVoiceHandle& v) override {
                ++voiceUpdates;
                lastVoicePos = v.position;
                lastPitch = v.pitchScale;
            }
            void onListenerUpdated(const pp::AudioListenerState& l) override {
                ++listenerUpdates;
                lastListenerPos = l.position;
            }
        } spatialMock;

        pp::AudioCueRouter router;
        router.setPlaybackBackend(&spatialMock);
        router.setListenerState(
            pp::AudioListenerState::fromYaw(pp::Point{3.0f, 4.0f, 5.0f}, 0.25f));
        FR_REQUIRE(spatialMock.listenerUpdates == 1);
        FR_REQUIRE(std::fabs(spatialMock.lastListenerPos.x - 3.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(router.listenerState().position.z - 5.0f) < 1e-6f);

        pp::FieldAudioCueEvent loopCue{};
        loopCue.actorId = 42u;
        loopCue.soundName = "ambient_wind";
        loopCue.looping = true;
        loopCue.position = pp::Point{10.0f, 0.0f, 0.0f};
        loopCue.pitchScale = 1.0f;
        router.submitCue(loopCue);
        FR_REQUIRE(spatialMock.voiceUpdates == 0);

        loopCue.position = pp::Point{25.0f, 0.0f, 5.0f};
        loopCue.pitchScale = 1.15f;
        router.submitCue(loopCue);
        FR_REQUIRE(spatialMock.voiceUpdates == 1);
        FR_REQUIRE(std::fabs(spatialMock.lastVoicePos.x - 25.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(spatialMock.lastPitch - 1.15f) < 1e-6f);

        // XAudio2PlaybackBackend safely accepts spatial params/listener when uninitialized.
        pp::XAudio2PlaybackBackend xaudioSpatial;
        xaudioSpatial.setSpatialParams(sp);
        FR_REQUIRE(std::fabs(xaudioSpatial.spatialParams().minDistance - 10.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(xaudioSpatial.spatialParams().maxDistance - 100.0f) < 1e-6f);
        xaudioSpatial.onListenerUpdated(rotated);
        FR_REQUIRE(std::fabs(xaudioSpatial.listenerState().right.z + 1.0f) < 1e-4f);
        FR_REQUIRE(xaudioSpatial.stats().spatialUpdates == 0u);
    }

    // 41. HUD status line formatting (cl_ammostring / cl_showwind / game_wind_* shell).
    {
        pp::FieldWeaponConfig wc{};
        pp::FieldWeaponState ws{};
        ws.ammoInMagazine = 4u;
        ws.reserveAmmo = 18u;
        ws.reloading = false;
        ws.effectiveZoom = 1.0f;

        const pp::FieldHudStatusLines calmDamage = pp::formatFieldHudStatusLines(
            pp::FieldWeaponPayloadMode::Damage, wc, ws, pp::Point{0.0f, 0.0f, 0.0f}, 1.0f);
        FR_REQUIRE(calmDamage.weaponAmmoLine == "DAMAGE 4/18");
        FR_REQUIRE(calmDamage.windLine == "WIND CALM");

        wc.infiniteReserve = true;
        ws.reloading = true;
        ws.effectiveZoom = 2.5f;
        const pp::FieldHudStatusLines sleepReload = pp::formatFieldHudStatusLines(
            pp::FieldWeaponPayloadMode::Sleep, wc, ws, pp::Point{1.0f, 0.0f, 1.0f}, 2.0f);
        FR_REQUIRE(sleepReload.weaponAmmoLine == "SLEEP RLD 4/INF 2.5X");
        FR_REQUIRE(sleepReload.windLine == "WIND NE 045 2.8 MPS");

        FR_REQUIRE(std::string(pp::fieldCompassCardinal8(0.0)) == "N");
        FR_REQUIRE(std::string(pp::fieldCompassCardinal8(359.0)) == "N");
        FR_REQUIRE(std::string(pp::fieldCompassCardinal8(90.0)) == "E");
        FR_REQUIRE(std::string(pp::fieldCompassCardinal8(180.0)) == "S");
        FR_REQUIRE(std::string(pp::fieldCompassCardinal8(270.0)) == "W");
        FR_REQUIRE(std::string(pp::fieldCompassCardinal8(315.0)) == "NW");

        const pp::FieldHudStatusLines westWind = pp::formatFieldHudStatusLines(
            pp::FieldWeaponPayloadMode::Damage,
            pp::FieldWeaponConfig{},
            pp::FieldWeaponState{},
            pp::Point{-1.0f, 0.0f, 0.0f},
            1.5f);
        FR_REQUIRE(westWind.windLine == "WIND W 270 1.5 MPS");

        const pp::FieldHudStatusLines zeroStrength = pp::formatFieldHudStatusLines(
            pp::FieldWeaponPayloadMode::Damage,
            pp::FieldWeaponConfig{},
            pp::FieldWeaponState{},
            pp::Point{0.0f, 0.0f, 1.0f},
            0.0f);
        FR_REQUIRE(zeroStrength.windLine == "WIND CALM");
    }

    // 42. SRailTrail::vtable[24] (0x00464520, vt=0x005C21C8) 100 ms / 11-frame trail progression.
    {
        FR_REQUIRE(pp::kRailTrailFrameDurationMs == 100u);
        FR_REQUIRE(pp::kRailTrailFrameCount == 11u);
        FR_REQUIRE_NEAR(pp::kRailTrailLifetimeSeconds, 1.1f, 1e-6f);
        FR_REQUIRE(std::string(pp::kRailTrailTexturePrefix) == "rail_trail");
        FR_REQUIRE(std::string(pp::kRailTrailActorName) == "RailTrailTempActor");

        FR_REQUIRE(pp::railTrailFrameForElapsedMs(0u) == 0);
        FR_REQUIRE(pp::railTrailFrameForElapsedMs(99u) == 0);
        FR_REQUIRE(pp::railTrailFrameForElapsedMs(100u) == 1);
        FR_REQUIRE(pp::railTrailFrameForElapsedMs(1099u) == 10);
        FR_REQUIRE(pp::railTrailFrameForElapsedMs(1100u) == -1);
        FR_REQUIRE(pp::railTrailFrameForElapsedMs(5000u) == -1);

        FR_REQUIRE(std::string(pp::railTrailFrameTextureName(0)) == "RailTrail-rail_trail0000--24-0");
        FR_REQUIRE(std::string(pp::railTrailFrameTextureName(10)) == "RailTrail-rail_trail0010--24-0");
        FR_REQUIRE(pp::railTrailFrameTextureName(-1) == nullptr);
        FR_REQUIRE(pp::railTrailFrameTextureName(11) == nullptr);

        pp::FieldRailTrailState trail{};
        FR_REQUIRE(trail.currentFrame == 0);
        FR_REQUIRE(!trail.expired);
        FR_REQUIRE(std::string(trail.currentTextureName()) == "RailTrail-rail_trail0000--24-0");

        const auto step0 = trail.advanceMs(50u);
        FR_REQUIRE(!step0.frameChanged);
        FR_REQUIRE(!step0.expired);
        FR_REQUIRE(step0.currentFrame == 0);

        const auto stepNaN = trail.advanceSeconds(std::numeric_limits<float>::quiet_NaN());
        FR_REQUIRE(!stepNaN.frameChanged);
        FR_REQUIRE(!stepNaN.expired);
        FR_REQUIRE(stepNaN.currentFrame == 0);

        const auto step1 = trail.advanceMs(50u);
        FR_REQUIRE(step1.frameChanged);
        FR_REQUIRE(!step1.expired);
        FR_REQUIRE(step1.currentFrame == 1);
        FR_REQUIRE(std::string(step1.textureName) == "RailTrail-rail_trail0001--24-0");

        const auto step10 = trail.advanceSeconds(0.9f);
        FR_REQUIRE(step10.frameChanged);
        FR_REQUIRE(!step10.expired);
        FR_REQUIRE(step10.currentFrame == 10);
        FR_REQUIRE(std::string(step10.textureName) == "RailTrail-rail_trail0010--24-0");

        const auto stepExpire = trail.advanceMs(100u);
        FR_REQUIRE(stepExpire.frameChanged);
        FR_REQUIRE(stepExpire.expired);
        FR_REQUIRE(stepExpire.currentFrame == -1);
        FR_REQUIRE(stepExpire.textureName == nullptr);
        FR_REQUIRE(trail.currentTextureName() == nullptr);

        const auto stepAfter = trail.advanceMs(500u);
        FR_REQUIRE(!stepAfter.frameChanged);
        FR_REQUIRE(stepAfter.expired);
        FR_REQUIRE(stepAfter.currentFrame == -1);
        FR_REQUIRE(stepAfter.textureName == nullptr);
    }

    // 43. FieldSession SRailTrail lifecycle wiring (miss, actor hit, 100 ms frames, 1100 ms expiry, reset)
    {
        pp::FieldSessionConfig scfg{};
        scfg.mission.missionId = "rail_trail_test";
        scfg.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec trailObj{};
        trailObj.id = "rail_target";
        trailObj.role = pp::ObjectiveRole::Required;
        trailObj.filter.speciesTag = "Utahraptor";
        trailObj.targetCount = 1u;
        scfg.mission.objectives.push_back(trailObj);
        scfg.weapon.gunKind = pp::kWeaponGunKindShrinkRay;
        scfg.weapon.maxRange = 80.0f;
        scfg.weapon.fireIntervalSeconds = 0.05f;
        scfg.weapon.magazineCapacity = 5u;
        scfg.weapon.initialReserveAmmo = 10u;

        pp::FieldSession session(scfg);
        pp::FieldAnimalSpawn targetSpawn{};
        targetSpawn.actorId = 42u;
        targetSpawn.position = {0.0f, 0.0f, 20.0f};
        targetSpawn.species.halfExtents = {2.0f, 2.0f, 2.0f};
        targetSpawn.species.maxHealth = 200.0f;
        targetSpawn.identity.species = pp::DinosaurSpecies::Utahraptor;
        targetSpawn.identity.speciesTag = "Utahraptor";
        FR_REQUIRE(session.addAnimal(targetSpawn) == 42u);

        auto flatGround = [](float, float) {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            s.hasNormal = true;
            s.normal = {0.0f, 1.0f, 0.0f};
            return s;
        };

        pp::FieldSessionInput inp{};
        inp.player.present = true;
        inp.player.footPosition = {0.0f, 0.0f, 0.0f};
        inp.player.eyePosition = {0.0f, 1.5f, 0.0f};
        inp.player.aimDirection = {0.0f, 0.0f, 1.0f};
        inp.weapon.fireHeld = true;

        // Non-railgun shot does NOT spawn a rail trail.
        const auto nonRail = session.step(inp, 0.1f, flatGround);
        FR_REQUIRE(nonRail.weapon.fired);
        FR_REQUIRE(!nonRail.railTrailSpawned);
        FR_REQUIRE(nonRail.activeRailTrailCount == 0u);
        FR_REQUIRE(session.activeRailTrails().empty());

        // Switch to RailGun and release trigger.
        pp::FieldWeaponConfig railCfg = scfg.weapon;
        railCfg.gunKind = pp::kWeaponGunKindRailGun;
        railCfg.maxRange = 80.0f;
        railCfg.payload.healthDamage = 20.0f;
        FR_REQUIRE(session.setWeapon(railCfg, true));
        inp.weapon.fireHeld = false;
        (void)session.step(inp, 0.1f, flatGround);

        // Miss shot spawns a rail trail terminating at maxRange (80m along +Z).
        inp.player.aimDirection = {1.0f, 0.0f, 0.0f};
        inp.weapon.fireHeld = true;
        const auto missStep = session.step(inp, 0.1f, flatGround);
        FR_REQUIRE(missStep.weapon.fired);
        FR_REQUIRE(missStep.railTrailSpawned);
        FR_REQUIRE(missStep.activeRailTrailCount == 1u);
        FR_REQUIRE(session.activeRailTrails().size() == 1u);
        const auto& missTrail = session.activeRailTrails()[0];
        FR_REQUIRE(missTrail.id == 1u);
        FR_REQUIRE(missTrail.state.currentFrame == 0);
        FR_REQUIRE_NEAR(missTrail.origin.x, 0.0f, 1e-4f);
        FR_REQUIRE_NEAR(missTrail.origin.y, 1.5f, 1e-4f);
        FR_REQUIRE_NEAR(missTrail.origin.z, 0.0f, 1e-4f);
        FR_REQUIRE_NEAR(missTrail.endPoint.x, 80.0f, 1e-3f);
        FR_REQUIRE_NEAR(missTrail.endPoint.y, 1.5f, 1e-3f);
        FR_REQUIRE_NEAR(missTrail.endPoint.z, 0.0f, 1e-3f);

        // Release trigger and advance 100 ms -> frame 1.
        inp.weapon.fireHeld = false;
        const auto adv1 = session.step(inp, 0.1f, flatGround);
        FR_REQUIRE(adv1.activeRailTrailCount == 1u);
        FR_REQUIRE(session.activeRailTrails()[0].state.currentFrame == 1);
        FR_REQUIRE(std::string(session.activeRailTrails()[0].state.currentTextureName()) ==
                   "RailTrail-rail_trail0001--24-0");

        // Hit shot toward animal at Z=20 spawns a second trail terminating at hitPoint (< 20m).
        inp.player.aimDirection = {0.0f, 0.0f, 1.0f};
        inp.weapon.fireHeld = true;
        const auto hitStep = session.step(inp, 0.1f, flatGround);
        FR_REQUIRE(hitStep.weapon.fired);
        FR_REQUIRE(hitStep.shotHitAnimal);
        FR_REQUIRE(hitStep.railTrailSpawned);
        FR_REQUIRE(hitStep.activeRailTrailCount == 2u);
        FR_REQUIRE(session.activeRailTrails()[0].id == 1u);
        FR_REQUIRE(session.activeRailTrails()[0].state.currentFrame == 2);
        FR_REQUIRE(session.activeRailTrails()[1].id == 2u);
        FR_REQUIRE(session.activeRailTrails()[1].state.currentFrame == 0);
        FR_REQUIRE_NEAR(session.activeRailTrails()[1].endPoint.z,
                        hitStep.weapon.shot.trace.hitPoint.z,
                        1e-3f);
        FR_REQUIRE(session.activeRailTrails()[1].endPoint.z < railCfg.maxRange);

        // Advance 9 ticks * 100 ms (respecting maxDtSeconds = 0.1f):
        // trail 1 reaches 1100 ms (expired & pruned); trail 2 reaches 900 ms (frame 9).
        inp.weapon.fireHeld = false;
        pp::FieldSessionStepResult pruneStep{};
        for (int tick = 0; tick < 9; ++tick) {
            pruneStep = session.step(inp, 0.1f, flatGround);
        }
        FR_REQUIRE(pruneStep.activeRailTrailCount == 1u);
        FR_REQUIRE(session.activeRailTrails().size() == 1u);
        FR_REQUIRE(session.activeRailTrails()[0].id == 2u);
        FR_REQUIRE(session.activeRailTrails()[0].state.currentFrame == 9);

        // reset() clears active rail trails and resets ID counter.
        session.reset();
        FR_REQUIRE(session.activeRailTrails().empty());
        FR_REQUIRE(session.setWeapon(railCfg, true));
        inp.weapon.fireHeld = true;
        const auto postReset = session.step(inp, 0.1f, flatGround);
        FR_REQUIRE(postReset.railTrailSpawned);
        FR_REQUIRE(session.activeRailTrails().size() == 1u);
        FR_REQUIRE(session.activeRailTrails()[0].id == 1u);
    }

    // 44. SDinosaur::vtable[27] (0x0044BA54..0x0044BF50) damage/VFX/foam rules & SPlayer anim table (0x004B08D8..0x004B0A54)
    {
        FR_REQUIRE_NEAR(pp::kDinosaurHitVfxSmallScaleThreshold, 0.5, 1e-6);
        FR_REQUIRE_NEAR(pp::kDinosaurHitVfxScaleBase, 2.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kDinosaurHitVfxSizeSlope, 0.15, 1e-6);
        FR_REQUIRE_NEAR(pp::kDinosaurHitVfxSizeOffset, 0.85, 1e-6);
        FR_REQUIRE(pp::kDinosaurHitVfxCooldownMs == 200u);
        FR_REQUIRE_NEAR(pp::kDinosaurMinKnockbackDamage, 1.0, 1e-6);

        const pp::DinosaurHitVfxScale normalVfx = pp::computeDinosaurHitVfxScale(1.0f);
        FR_REQUIRE_NEAR(normalVfx.scaleA, 1.0, 1e-6);
        FR_REQUIRE_NEAR(normalVfx.scaleB, 1.0, 1e-6);
        const pp::DinosaurHitVfxScale halfVfx = pp::computeDinosaurHitVfxScale(0.5f);
        FR_REQUIRE_NEAR(halfVfx.scaleA, 1.0, 1e-6);
        FR_REQUIRE_NEAR(halfVfx.scaleB, 1.0, 1e-6);
        const pp::DinosaurHitVfxScale smallVfx = pp::computeDinosaurHitVfxScale(0.2f);
        FR_REQUIRE_NEAR(smallVfx.scaleA, 1.8, 1e-5);
        FR_REQUIRE_NEAR(smallVfx.scaleB, 0.88, 1e-5);

        FR_REQUIRE(pp::resolveDinosaurEffectiveDamageType(0.0f, pp::kDinosaurDamageTypeStasis) == pp::kDinosaurDamageTypeLethal);
        FR_REQUIRE(pp::resolveDinosaurEffectiveDamageType(-1.0f, pp::kDinosaurDamageTypeFoam) == pp::kDinosaurDamageTypeLethal);
        FR_REQUIRE(pp::resolveDinosaurEffectiveDamageType(0.0f, pp::kDinosaurDamageTypeTranq) == pp::kDinosaurDamageTypeTranq);
        FR_REQUIRE(pp::resolveDinosaurEffectiveDamageType(1.0f, pp::kDinosaurDamageTypeStasis) == pp::kDinosaurDamageTypeStasis);
        FR_REQUIRE(pp::resolveDinosaurEffectiveDamageType(1.0f, pp::kDinosaurDamageTypeFoam) == pp::kDinosaurDamageTypeFoam);

        FR_REQUIRE_NEAR(pp::scaleDinosaurDamageByActorScale(100.0f, 2.0f), 50.0, 1e-5);
        FR_REQUIRE_NEAR(pp::scaleDinosaurDamageByActorScale(100.0f, 0.5f), 200.0, 1e-5);
        FR_REQUIRE_NEAR(pp::scaleDinosaurDamageByActorScale(100.0f, 0.0f), 0.0, 1e-6);
        FR_REQUIRE_NEAR(pp::scaleDinosaurDamageByActorScale(100.0f, std::numeric_limits<float>::quiet_NaN()), 0.0, 1e-6);

        FR_REQUIRE_NEAR(pp::normalizeDinosaurRemainingRatio(75.0f, 100.0f), 0.75, 1e-5);
        FR_REQUIRE_NEAR(pp::normalizeDinosaurRemainingRatio(0.9f, 100.0f), 0.0, 1e-6);
        FR_REQUIRE_NEAR(pp::normalizeDinosaurRemainingRatio(50.0f, 0.0f), 0.0, 1e-6);

        const pp::DinosaurFoamHitResult f1 = pp::stepDinosaurFoamHitCount(3);
        FR_REQUIRE(f1.remainingHits == 2 && !f1.completed);
        const pp::DinosaurFoamHitResult f2 = pp::stepDinosaurFoamHitCount(1);
        FR_REQUIRE(f2.remainingHits == 0 && f2.completed);
        const pp::DinosaurFoamHitResult f3 = pp::stepDinosaurFoamHitCount(0);
        FR_REQUIRE(f3.remainingHits == 0 && f3.completed);

        FR_REQUIRE(pp::kPlayerAnimTableCount == 10u);
        FR_REQUIRE(std::string_view(pp::kPlayerAnimTable[0].name) == "xxx" && pp::kPlayerAnimTable[0].looping);
        FR_REQUIRE(std::string_view(pp::kPlayerAnimTable[1].name) == "stand" && pp::kPlayerAnimTable[1].looping);
        FR_REQUIRE(std::string_view(pp::kPlayerAnimTable[2].name) == "walk" && pp::kPlayerAnimTable[2].looping);
        FR_REQUIRE(std::string_view(pp::kPlayerAnimTable[3].name) == "run" && pp::kPlayerAnimTable[3].looping);
        FR_REQUIRE(std::string_view(pp::kPlayerAnimTable[4].name) == "pain1" && !pp::kPlayerAnimTable[4].looping);
        FR_REQUIRE(std::string_view(pp::kPlayerAnimTable[5].name) == "pain2" && !pp::kPlayerAnimTable[5].looping);
        FR_REQUIRE(std::string_view(pp::kPlayerAnimTable[6].name) == "pain3" && !pp::kPlayerAnimTable[6].looping);
        FR_REQUIRE(std::string_view(pp::kPlayerAnimTable[7].name) == "death" && !pp::kPlayerAnimTable[7].looping);
        FR_REQUIRE(std::string_view(pp::kPlayerAnimTable[8].name) == "death2" && !pp::kPlayerAnimTable[8].looping);
        FR_REQUIRE(std::string_view(pp::kPlayerAnimTable[9].name) == "death3" && !pp::kPlayerAnimTable[9].looping);
    }

    // 45. SClientPhysics (0x0042AF90..0x0042B441) constants/helpers & wired SDinosaur::vtable[27] WildlifeShotImpact fields
    {
        FR_REQUIRE_NEAR(pp::kClientPhysicsTurnRateScale, 40.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kClientPhysicsTiltScaleAlt, 0.3, 1e-6);
        FR_REQUIRE_NEAR(pp::kClientPhysicsTiltScaleDefault, 0.5, 1e-6);
        FR_REQUIRE_NEAR(pp::kClientPhysicsTurnDeadzone, 0.05, 1e-6);
        FR_REQUIRE_NEAR(pp::kClientPhysicsTurnStepEpsilon, 0.0001, 1e-9);
        FR_REQUIRE_NEAR(pp::kClientPhysicsSnapTurnDegPerSec, 180.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kClientPhysicsPitchSlopeRefDeg, 90.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kClientPhysicsSpeedBase, 100.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kClientPhysicsSpeedMinRange, 50.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kClientPhysicsSpeedMaxRange, 70.0, 1e-6);

        FR_REQUIRE(!pp::shouldApplyClientPhysicsTurnStep(0.0f));
        FR_REQUIRE(!pp::shouldApplyClientPhysicsTurnStep(0.00009f));
        FR_REQUIRE(!pp::shouldApplyClientPhysicsTurnStep(-0.00009f));
        FR_REQUIRE(pp::shouldApplyClientPhysicsTurnStep(0.00011f));
        FR_REQUIRE(pp::shouldApplyClientPhysicsTurnStep(-0.00011f));
        FR_REQUIRE(!pp::shouldApplyClientPhysicsTurnStep(std::numeric_limits<float>::quiet_NaN()));

        // Proximity clamp 0x0042B29F..0x0042B3CC: active below 70.0f, blends linearly 50..70, floored at minFloor*|v|.
        FR_REQUIRE_NEAR(pp::computeClientPhysicsProximityClamp(10.0f, 70.0f, 0.2f, true), 10.0, 1e-6);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsProximityClamp(10.0f, 60.0f, 0.2f, true), 5.0, 1e-6);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsProximityClamp(-10.0f, 60.0f, 0.2f, true), -5.0, 1e-6);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsProximityClamp(10.0f, 52.0f, 0.2f, true), 2.0, 1e-6);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsProximityClamp(10.0f, 40.0f, 0.2f, true), 2.0, 1e-6);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsProximityClamp(10.0f, 40.0f, 0.2f, false), 10.0, 1e-6);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsProximityClamp(std::numeric_limits<float>::quiet_NaN(), 60.0f, 0.2f, true), 0.0, 1e-6);

        FR_REQUIRE_NEAR(pp::computeClientPhysicsSnapTurnStepDeg(0.049f, 0.1f), 0.0, 1e-6);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsSnapTurnStepDeg(-0.049f, 0.1f), 0.0, 1e-6);
        // Binary32 0.05f widens to 0.050000000745 > double 0.05 (matches x87 fstp qword at 0x0042AFD6).
        FR_REQUIRE_NEAR(pp::computeClientPhysicsSnapTurnStepDeg(0.05f, 0.1f), 18.0, 1e-5);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsSnapTurnStepDeg(0.2f, 0.1f), 18.0, 1e-5);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsSnapTurnStepDeg(-0.2f, 0.1f), -18.0, 1e-5);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsSnapTurnStepDeg(std::numeric_limits<float>::quiet_NaN(), 0.1f), 0.0, 1e-6);

        FR_REQUIRE_NEAR(pp::computeClientPhysicsPitchTiltDeg(20.0f, 90.0f, false), 20.0, 1e-5);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsPitchTiltDeg(20.0f, 0.0f, false), 10.0, 1e-5);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsPitchTiltDeg(20.0f, 0.0f, true), 14.0, 1e-5);

        // At distance=10, tan(45 deg)=1 -> radius=10, circumference=20*pi -> full circle=360 deg.
        const float fullCirc = static_cast<float>(2.0 * 3.14159265358979323846 * 10.0);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsArcDegrees(10.0f, fullCirc), 360.0, 1e-3);
        FR_REQUIRE_NEAR(pp::computeClientPhysicsArcDegrees(0.0f, 10.0f), 0.0, 1e-6);

        // SClientPhysics walk/run move base (0x0042AEBD..0x0042AEC5) and SPlayer stealth/scent profile (0x004B6C81..0x004B6D7D).
        FR_REQUIRE_NEAR(pp::kClientPhysicsMoveBaseWalk, 5.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kClientPhysicsMoveBaseRun, 10.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalPlayerStealthIdle, 0.2, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalPlayerStealthWalk, 0.5, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalPlayerStealthRun, 0.9, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalPlayerCrouchVisibilityMultiplier, 0.5, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalPlayerBaseScent, 0.1, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalCoverScentMultiplier, 0.0, 1e-6);

        // Verified SPlayer stealth defaults in FieldPlayerConfig.
        {
            pp::FieldPlayerConfig scfg{};
            FR_REQUIRE_NEAR(scfg.standVisibility, 0.5, 1e-6);
            FR_REQUIRE_NEAR(scfg.crouchVisibility, 0.25, 1e-6);
            FR_REQUIRE_NEAR(scfg.sprintVisibility, 0.9, 1e-6);
            FR_REQUIRE_NEAR(scfg.idleNoise, 0.2, 1e-6);
            FR_REQUIRE_NEAR(scfg.crouchMoveNoise, 0.5, 1e-6);
            FR_REQUIRE_NEAR(scfg.walkMoveNoise, 0.5, 1e-6);
            FR_REQUIRE_NEAR(scfg.sprintMoveNoise, 0.9, 1e-6);
        }

        // Verified actor physics flags & vertical ground/water clip helper (0x004050B8, 0x00408F10, 0x00410D60, 0x00410F00).
        FR_REQUIRE(pp::kOriginalActorFlagSlopeEffect == 0x10u);
        FR_REQUIRE(pp::kOriginalActorFlagClipToGround == 0x20u);
        FR_REQUIRE(pp::kOriginalActorFlagClipToWater == 0x40u);
        FR_REQUIRE(pp::kOriginalActorFlagPitchToSlope == 0x200u);
        FR_REQUIRE_NEAR(pp::kOriginalSlopeEffectVelThreshold, 0.001, 1e-9);
        FR_REQUIRE_NEAR(pp::kOriginalSlopeEffectLookAheadScale, 0.1, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalPitchToSlopeHalfPi, 1.5707964, 1e-6);
        FR_REQUIRE_NEAR(pp::resolveOriginalActorClipY(5.0f, true, 1.0f, true, 3.0f, false, true), 3.0, 1e-6);
        FR_REQUIRE_NEAR(pp::resolveOriginalActorClipY(5.0f, true, 1.0f, true, 3.0f, true, true), 3.0, 1e-6);
        FR_REQUIRE_NEAR(pp::resolveOriginalActorClipY(5.0f, true, 1.0f, true, 3.0f, false, false), 1.0, 1e-6);
        FR_REQUIRE_NEAR(pp::resolveOriginalActorClipY(5.0f, false, 1.0f, true, 3.0f, false, false), 3.0, 1e-6);
        FR_REQUIRE_NEAR(pp::resolveOriginalActorClipY(5.0f, true, 1.0f, false, 3.0f, true, false), 5.0, 1e-6);

        // SPlayer / SZoneActor eye-level constants & crouch interpolation (0x00427205..0x0042733A, 0x004AEE27, 0x004B20A3..0x004B30FB).
        FR_REQUIRE_NEAR(pp::kOriginalPlayerInitEyeLevel, 2.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalPlayerCrouchExitEyeLevel, 1.9, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalPlayerCrouchEventEyeLevel, 0.5, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalPlayerCrouchEyeRatio, 0.61, 1e-6);
        FR_REQUIRE_NEAR(pp::kOriginalPlayerEyeTransitionSpeed, 2.5, 1e-6);
        FR_REQUIRE_NEAR(pp::kDefaultStandEyeHeight, 2.0, 1e-6);
        FR_REQUIRE_NEAR(pp::kDefaultCrouchEyeHeight, 1.22, 1e-6);
        FR_REQUIRE_NEAR(pp::kDefaultEyeHeightTransitionSpeed, 2.5, 1e-6);
        FR_REQUIRE_NEAR(pp::stepOriginalPlayerEyeLevel(2.0f, 2.0f, true, 0.1f), 1.75, 1e-5);
        FR_REQUIRE_NEAR(pp::stepOriginalPlayerEyeLevel(2.0f, 2.0f, true, 1.0f), 1.22, 1e-5);
        FR_REQUIRE_NEAR(pp::stepOriginalPlayerEyeLevel(1.22f, 2.0f, false, 0.1f), 1.47, 1e-5);
        FR_REQUIRE_NEAR(pp::stepOriginalPlayerEyeLevel(1.22f, 2.0f, false, 1.0f), 2.0, 1e-5);
        FR_REQUIRE_NEAR(pp::stepOriginalPlayerEyeLevel(1.5f, 2.0f, true, -0.1f), 1.5, 1e-5);

        // Default FieldSession CoverScent multiplier (0.0f) fully suppresses downwind scent detection.
        {
            pp::WildlifeSpeciesTuning smellerDef{};
            smellerDef.speciesId = 3u;
            smellerDef.sightRange = 0.0f;
            smellerDef.hearingRange = 0.0f;
            smellerDef.scentRange = 40.0f;
            smellerDef.scentAwarenessRate = 1.0f;
            smellerDef.awarenessDecayPerSecond = 0.0f;

            pp::FieldAnimalSpawn spDef{};
            spDef.actorId = 803u;
            spDef.position = pp::Point{0.0f, 0.0f, 15.0f};
            spDef.species = smellerDef;

            pp::FieldSessionConfig defCfg{};
            defCfg.wildlife.windDirection = pp::Point{0.0f, 0.0f, 1.0f};
            defCfg.wildlife.windStrength = 1.0f;
            pp::FieldObjectiveSpec defObj{};
            defObj.id = "track_def";
            defObj.role = pp::ObjectiveRole::Required;
            defObj.targetCount = 1u;
            defCfg.mission.objectives = {defObj};
            FR_REQUIRE_NEAR(defCfg.player.coverScentMultiplier, 0.0, 1e-6);

            pp::FieldSessionInput defIn{};
            defIn.player.present = true;
            defIn.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
            defIn.player.eyePosition = pp::Point{0.0f, 1.6f, 0.0f};
            defIn.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
            defIn.player.coverScentActive = true;

            pp::FieldSession sessDef(defCfg, {spDef});
            const auto flatDef = [](float, float) noexcept -> pp::GroundSample {
                pp::GroundSample g{};
                g.valid = true;
                g.groundY = 0.0f;
                return g;
            };
            const auto rDef = sessDef.step(defIn, 0.1f, flatDef);
            FR_REQUIRE(!rDef.animalSteps.empty());
            FR_REQUIRE(!rDef.animalSteps[0].wildlife.smelledPlayer);
            FR_REQUIRE_NEAR(rDef.animalSteps[0].wildlife.scentSignal, 0.0, 1e-6);
        }

        // Verify applyWildlifeShot populates SDinosaur::vtable[27] derived outputs.
        pp::WildlifeAgent agent{};
        agent.vitals.maxHealth = 100.0f;
        agent.vitals.health = 100.0f;
        agent.vitals.sleepThreshold = 100.0f;
        agent.vitals.sleepMeter = 0.0f;
        agent.vitals.shrinkScale = 0.25f;
        pp::WildlifeSpeciesTuning species{};
        species.defaultDamageScale = 1.0f;
        pp::ShotPayload dmgPayload{};
        dmgPayload.mode = pp::ShotEffectMode::Damage;
        dmgPayload.healthDamage = 25.0f;
        const pp::WildlifeShotImpact dmgImpact = pp::applyWildlifeShot(agent, dmgPayload, species);
        FR_REQUIRE_NEAR(dmgImpact.hitVfxScale.scaleA, 1.75, 1e-5);
        FR_REQUIRE_NEAR(dmgImpact.hitVfxScale.scaleB, 0.8875, 1e-5);
        FR_REQUIRE_NEAR(dmgImpact.remainingHealthRatio, 0.75, 1e-5);
        FR_REQUIRE_NEAR(dmgImpact.remainingTranqRatio, 1.0, 1e-5);
        FR_REQUIRE(dmgImpact.triggersKnockback);

        // Tiny sub-1.0 damage does not trigger knockback (0x0044BD37).
        pp::ShotPayload tinyPayload{};
        tinyPayload.mode = pp::ShotEffectMode::Damage;
        tinyPayload.healthDamage = 0.5f;
        const pp::WildlifeShotImpact tinyImpact = pp::applyWildlifeShot(agent, tinyPayload, species);
        FR_REQUIRE(!tinyImpact.triggersKnockback);
    }

    // 46. SDinosaur::vtable[27] discrete foam hit counter & Stasis/Foam -> Lethal fallback in applyShotPayload
    {
        // Discrete foam hit counting ([+0x390], 0x0044BDF6..0x0044BE76).
        pp::ActorVitalState foamActor{};
        foamActor.useDiscreteFoamHits = true;
        foamActor.foamHitsRemaining = 3;
        pp::ShotPayload foamShot{};
        foamShot.mode = pp::ShotEffectMode::Foam;
        foamShot.foamDose = 1.0f;

        const auto h1 = pp::applyShotPayload(foamActor, foamShot);
        FR_REQUIRE(h1.affected && !h1.convertedToLethalFallback);
        FR_REQUIRE(h1.effectiveDamageType == pp::kDinosaurDamageTypeFoam);
        FR_REQUIRE(h1.foamHitsRemaining == 2 && foamActor.foamHitsRemaining == 2);
        FR_REQUIRE(!foamActor.foamed && !h1.transitionedToFoamed);

        const auto h2 = pp::applyShotPayload(foamActor, foamShot);
        FR_REQUIRE(h2.foamHitsRemaining == 1 && !foamActor.foamed);

        const auto h3 = pp::applyShotPayload(foamActor, foamShot);
        FR_REQUIRE(h3.foamHitsRemaining == 0 && foamActor.foamed && h3.transitionedToFoamed);

        // [+0x1dc] <= 0.0f fallback: Stasis(3) & Foam(4) convert to Lethal(1) (0x0044BBA2..0x0044BBD0).
        pp::ActorVitalState fallbackActor{};
        fallbackActor.allowStasisAndFoam = false;
        fallbackActor.maxHealth = 100.0f;
        fallbackActor.health = 100.0f;
        fallbackActor.shrinkScale = 0.5f; // divides lethal damage by 0.5 -> x2

        pp::ShotPayload stasisFallback{};
        stasisFallback.mode = pp::ShotEffectMode::Stun;
        stasisFallback.healthDamage = 20.0f;
        stasisFallback.stunDose = 10.0f;
        const auto sRes = pp::applyShotPayload(fallbackActor, stasisFallback);
        FR_REQUIRE(sRes.convertedToLethalFallback);
        FR_REQUIRE(sRes.effectiveDamageType == pp::kDinosaurDamageTypeLethal);
        FR_REQUIRE_NEAR(sRes.damageApplied, 40.0, 1e-5);
        FR_REQUIRE_NEAR(fallbackActor.health, 60.0, 1e-5);
        FR_REQUIRE_NEAR(fallbackActor.stunMeter, 0.0, 1e-6);

        pp::ShotPayload foamFallback{};
        foamFallback.mode = pp::ShotEffectMode::Foam;
        foamFallback.healthDamage = 15.0f;
        foamFallback.foamDose = 1.0f;
        const auto fRes = pp::applyShotPayload(fallbackActor, foamFallback);
        FR_REQUIRE(fRes.convertedToLethalFallback);
        FR_REQUIRE(fRes.effectiveDamageType == pp::kDinosaurDamageTypeLethal);
        FR_REQUIRE_NEAR(fRes.damageApplied, 30.0, 1e-5);
        FR_REQUIRE_NEAR(fallbackActor.health, 30.0, 1e-5);
        FR_REQUIRE(!fallbackActor.foamed);
    }

    // 47. Shared equipment/weapon vtable[6] (0x0045F194) & vtable[4] (0x0045FF5E..0x00460115)
    {
        // Discrete count mode ([+0x174] == 1): clamps negative to 0.
        FR_REQUIRE(pp::getEquipmentDisplayCount(pp::kEquipmentModeDiscrete, 7, 9.9f) == 7);
        FR_REQUIRE(pp::getEquipmentDisplayCount(pp::kEquipmentModeDiscrete, 0, 9.9f) == 0);
        FR_REQUIRE(pp::getEquipmentDisplayCount(pp::kEquipmentModeDiscrete, -3, 9.9f) == 0);

        // Per-class equipment vtable[5/6/10/14] overrides:
        //   SDEStasisMine::vtable[6] (0x0044317F), SDECrosshair/SDEMap::vtable[6] (0x0043F7E0),
        //   vtable[5] (0x0043F7C0/0x00441EE3/0x0044319A),
        //   vtable[10] (0x0043F800/0x00441F20/0x00443DD0), vtable[14] (0x00462A62).
        FR_REQUIRE(pp::getStasisMineDisplayCount(3) == 3);
        FR_REQUIRE(pp::getStasisMineDisplayCount(0) == 0);
        FR_REQUIRE(pp::kCrosshairOrMapDisplayCount == 10);
        FR_REQUIRE(pp::kEquipmentVtable5Flag == 1);
        FR_REQUIRE(pp::kEquipmentVtable10Flag == 1);
        FR_REQUIRE(pp::kEquipmentVtable14Flag == 1);

        // Charge/float mode ([+0x174] != 1): trunc(charge * 10.0f) (.rdata 0x005C0FBC).
        FR_REQUIRE_NEAR(pp::kEquipmentChargeDisplayScale, 10.0, 1e-6);
        FR_REQUIRE(pp::getEquipmentDisplayCount(0, 99, 1.29f) == 12);
        FR_REQUIRE(pp::getEquipmentDisplayCount(2, 99, 0.0f) == 0);
        FR_REQUIRE(pp::getEquipmentDisplayCount(0, 99, std::numeric_limits<float>::quiet_NaN()) == 0);

        // 5-channel equipment timers ([+0x144..0x154] vs durations [+0x158..0x168]).
        float elapsed[pp::kEquipmentTimerChannelCount] = {0.0f, 1.0f, 1.5f, 2.0f, 5.0f};
        const float durations[pp::kEquipmentTimerChannelCount] = {1.0f, 1.0f, 1.0f, 2.5f, 4.0f};
        const std::uint32_t mask = pp::stepEquipmentTimers(elapsed, durations, 0.5f);
        // Active channels: 0 (0.0 <= 1.0), 1 (1.0 <= 1.0), 3 (2.0 <= 2.5) -> bitmask 0b01011 = 11.
        FR_REQUIRE(mask == ((1u << 0) | (1u << 1) | (1u << 3)));
        FR_REQUIRE_NEAR(elapsed[0], 0.5, 1e-6);
        FR_REQUIRE_NEAR(elapsed[1], 1.5, 1e-6);
        FR_REQUIRE(elapsed[2] == std::numeric_limits<float>::max());
        FR_REQUIRE_NEAR(elapsed[3], 2.5, 1e-6);
        FR_REQUIRE(elapsed[4] == std::numeric_limits<float>::max());
    }

    // 48. Shared equipment/weapon vtable[2]/vtable[13]/vtable[19], scoped zoom, & SDWShrink arc
    {
        // vtable[2] "maxammo?", "solidbar?", "numclips?", "cliptype?" (0x00461156..0x004612EE)
        FR_REQUIRE(pp::getEquipmentMaxAmmoDisplay(pp::kEquipmentModeDiscrete, 6) == 6);
        FR_REQUIRE(pp::getEquipmentMaxAmmoDisplay(0, 6) == pp::kEquipmentChargeBarMaxAmmo);
        FR_REQUIRE(pp::kEquipmentChargeBarMaxAmmo == 10);
        {
            pp::BaseEquipmentState eqDiscrete{};
            eqDiscrete.maxAmmo = 6;
            eqDiscrete.solidBar = pp::kEquipmentModeDiscrete;
            eqDiscrete.numClips = 4;
            eqDiscrete.clipType = 2;

            const auto qMaxD = pp::queryBaseEquipmentCommand(eqDiscrete, "maxammo?");
            FR_REQUIRE(qMaxD.handled && qMaxD.value == 6);
            const auto qSolidD = pp::queryBaseEquipmentCommand(eqDiscrete, "solidbar?");
            FR_REQUIRE(qSolidD.handled && qSolidD.value == pp::kEquipmentModeDiscrete);
            const auto qClips = pp::queryBaseEquipmentCommand(eqDiscrete, "numclips?");
            FR_REQUIRE(qClips.handled && qClips.value == 4);
            const auto qClipType = pp::queryBaseEquipmentCommand(eqDiscrete, "cliptype?");
            FR_REQUIRE(qClipType.handled && qClipType.value == 2);
            const auto qUnknown = pp::queryBaseEquipmentCommand(eqDiscrete, "unknown?");
            FR_REQUIRE(!qUnknown.handled && qUnknown.value == 0);

            pp::BaseEquipmentState eqCharge = eqDiscrete;
            eqCharge.solidBar = 0;
            const auto qMaxC = pp::queryBaseEquipmentCommand(eqCharge, "maxammo?");
            FR_REQUIRE(qMaxC.handled && qMaxC.value == pp::kEquipmentChargeBarMaxAmmo);
            const auto qSolidC = pp::queryBaseEquipmentCommand(eqCharge, "solidbar?");
            FR_REQUIRE(qSolidC.handled && qSolidC.value == 0);
        }

        // vtable[13] primary fire gate (0x00461E14..0x00461EF3)
        FR_REQUIRE(pp::canEquipmentFirePrimary(pp::kEquipmentModeDiscrete, 0.5f, 0.5f, 1, 0.0f, 1.0f));
        FR_REQUIRE(!pp::canEquipmentFirePrimary(pp::kEquipmentModeDiscrete, 0.4f, 0.5f, 1, 0.0f, 1.0f));
        FR_REQUIRE(!pp::canEquipmentFirePrimary(pp::kEquipmentModeDiscrete, 1.0f, 0.5f, 0, 0.0f, 1.0f));
        FR_REQUIRE(pp::canEquipmentFirePrimary(0, 0.5f, 0.5f, 0, 0.25f, 0.25f));
        FR_REQUIRE(!pp::canEquipmentFirePrimary(0, 0.5f, 0.5f, 5, 0.24f, 0.25f));
        FR_REQUIRE(!pp::canEquipmentFirePrimary(0, std::numeric_limits<float>::quiet_NaN(), 0.5f, 5, 1.0f, 0.25f));
        FR_REQUIRE(!pp::canEquipmentFirePrimary(0, 1.0f, 0.5f, 5, std::numeric_limits<float>::quiet_NaN(), 0.25f));

        // vtable[19] release/reload check (0x00462A79..0x00462AC9)
        std::uint32_t flags = pp::kEquipmentFlagPrimaryActive | pp::kEquipmentFlagSecondaryMask;
        float timer160 = 1.25f;
        FR_REQUIRE(pp::releaseEquipmentReloadCheck(flags, 6, 6, timer160));
        FR_REQUIRE(flags == pp::kEquipmentFlagPrimaryActive);
        FR_REQUIRE_NEAR(timer160, 1.25, 1e-6);

        flags = pp::kEquipmentFlagSecondaryMask;
        FR_REQUIRE(!pp::releaseEquipmentReloadCheck(flags, 5, 6, timer160));
        FR_REQUIRE(flags == 0u);
        FR_REQUIRE_NEAR(timer160, 0.0, 1e-6);

        // Scoped weapon auto-unzoom (SDWRail/SDWRifle/SDWTranqR vtable[2])
        bool zoomed = true;
        FR_REQUIRE(!pp::updateScopedWeaponZoomState(pp::kEquipmentStateActive, zoomed));
        FR_REQUIRE(zoomed);
        FR_REQUIRE(pp::updateScopedWeaponZoomState(pp::kEquipmentStateAutoUnzoomA, zoomed));
        FR_REQUIRE(!zoomed);
        zoomed = true;
        FR_REQUIRE(pp::updateScopedWeaponZoomState(pp::kEquipmentStateAutoUnzoomB, zoomed));
        FR_REQUIRE(!zoomed);

        // SDWShrink::vtable[4] shrink_arc visibility (0x00465AA7..0x00465AFA)
        FR_REQUIRE(pp::isShrinkArcVisible(pp::kEquipmentStateActive, pp::kEquipmentFlagPrimaryActive));
        FR_REQUIRE(!pp::isShrinkArcVisible(pp::kEquipmentStateActive, 0u));
        FR_REQUIRE(!pp::isShrinkArcVisible(pp::kEquipmentStateAutoUnzoomA, pp::kEquipmentFlagPrimaryActive));
    }

    // 49. Wired equipment vtable[2]/[4]/[6]/[13]/[19] & scoped zoom integration in FieldWeapon/Session/HUD.
    {
        pp::FieldWeaponConfig wc{};
        wc.equipmentMode = 0; // charge/bar mode
        wc.chargeCost = 0.25f;
        wc.fireIntervalSeconds = 0.5f;
        wc.aimTransitionSeconds = 0.0f;
        wc.toggleAim = true;
        FR_REQUIRE(pp::isValidFieldWeaponConfig(wc));

        pp::FieldWeaponConfig badWc = wc;
        badWc.chargeCost = -0.1f;
        FR_REQUIRE(!pp::isValidFieldWeaponConfig(badWc));
        badWc.chargeCost = std::numeric_limits<float>::quiet_NaN();
        FR_REQUIRE(!pp::isValidFieldWeaponConfig(badWc));

        pp::FieldWeaponState ws = pp::makeFieldWeaponState(wc);
        ws.chargeValue = 0.75f;
        ws.exeWeaponFlags = pp::kEquipmentFlagPrimaryActive | pp::kEquipmentFlagSecondaryMask;
        ws.reloadCheckTimer160 = 1.5f;
        ws.useEquipmentTimers = true;
        ws.equipmentTimerDurations[0] = 0.2f;
        ws.equipmentTimers[1] = 0.5f;
        ws.equipmentTimerDurations[1] = 0.1f;

        pp::FieldWeaponInput in{};
        in.fireHeld = true;
        in.aimHeld = true;
        const auto r1 = pp::stepFieldWeaponState(ws, wc, in, 0.05f);
        FR_REQUIRE(r1.fired);
        FR_REQUIRE_NEAR(ws.chargeValue, 0.50, 1e-6);
        FR_REQUIRE(r1.displayCount == 5);
        FR_REQUIRE(r1.maxAmmoDisplay == 10);
        FR_REQUIRE(r1.aiming);
        FR_REQUIRE(!r1.autoUnzoomed);
        FR_REQUIRE((r1.equipmentTimerActiveMask & 1u) != 0u);
        FR_REQUIRE((r1.equipmentTimerActiveMask & 2u) == 0u);
        FR_REQUIRE(ws.equipmentTimers[1] == std::numeric_limits<float>::max());

        // HUD status line formats charge/bar mode via vtable[6]/vtable[2] (with active 2.0X zoom).
        const auto hud = pp::formatFieldHudStatusLines(
            pp::FieldWeaponPayloadMode::Damage, wc, ws, pp::Point{0.0f, 0.0f, 0.0f}, 0.0f);
        FR_REQUIRE(hud.weaponAmmoLine == "DAMAGE 5/10 2.0X");
        ws.reloading = true;
        const auto hudRld = pp::formatFieldHudStatusLines(
            pp::FieldWeaponPayloadMode::Sleep, wc, ws, pp::Point{0.0f, 0.0f, 0.0f}, 0.0f);
        FR_REQUIRE(hudRld.weaponAmmoLine == "SLEEP RLD 5/10 2.0X");
        ws.reloading = false;

        // Release fire while ammoInMagazine == magazineCapacity -> keeps timer160, clears bit 1.
        in.fireHeld = false;
        in.aimHeld = false;
        const auto r2 = pp::stepFieldWeaponState(ws, wc, in, 0.1f);
        FR_REQUIRE(r2.fireReleased);
        FR_REQUIRE(r2.reloadCheckFullOnRelease);
        FR_REQUIRE((ws.exeWeaponFlags & pp::kEquipmentFlagSecondaryMask) == 0u);
        FR_REQUIRE_NEAR(ws.reloadCheckTimer160, 1.5, 1e-6);

        // Release fire when ammoInMagazine < magazineCapacity -> clears timer160.
        ws.ammoInMagazine = wc.magazineCapacity - 1u;
        ws.exeWeaponFlags |= pp::kEquipmentFlagSecondaryMask;
        in.fireHeld = true;
        (void)pp::stepFieldWeaponState(ws, wc, in, 0.5f);
        in.fireHeld = false;
        const auto r3 = pp::stepFieldWeaponState(ws, wc, in, 0.1f);
        FR_REQUIRE(r3.fireReleased);
        FR_REQUIRE(!r3.reloadCheckFullOnRelease);
        FR_REQUIRE((ws.exeWeaponFlags & pp::kEquipmentFlagSecondaryMask) == 0u);
        FR_REQUIRE_NEAR(ws.reloadCheckTimer160, 0.0, 1e-6);

        // Auto-unzoom when exeWeaponState enters 3 or 4.
        ws.exeWeaponState = pp::kEquipmentStateAutoUnzoomA;
        in.aimHeld = true;
        const auto r4 = pp::stepFieldWeaponState(ws, wc, in, 0.05f);
        FR_REQUIRE(r4.autoUnzoomed);
        FR_REQUIRE(!r4.aiming);
        FR_REQUIRE(!ws.aimLatched);

        // Insufficient charge blocks fire as Empty.
        ws.exeWeaponState = pp::kEquipmentStateActive;
        ws.chargeValue = 0.10f;
        ws.cooldownRemainingSeconds = 0.0f;
        in.fireHeld = true;
        const auto r5 = pp::stepFieldWeaponState(ws, wc, in, 0.05f);
        FR_REQUIRE(!r5.fired);
        FR_REQUIRE(r5.blockReason == pp::FieldWeaponBlockReason::Empty);
        FR_REQUIRE(r5.displayCount == 1);
        FR_REQUIRE(r5.maxAmmoDisplay == 10);

        // FieldSession exposes weaponDisplayCount() / weaponMaxAmmoDisplay().
        pp::FieldSession session(pp::FieldSessionConfig{});
        FR_REQUIRE(session.setWeapon(wc, ws));
        FR_REQUIRE(session.weaponDisplayCount() == 1);
        FR_REQUIRE(session.weaponMaxAmmoDisplay() == 10);
    }

    // 50. Scoped weapon vtable[2] command dispatch, SDWTranqR offset, and Reclaimer vtable[2]/[4].
    {
        FR_REQUIRE_NEAR(pp::kTranqRifleInitOffset3C, -4.0, 1e-6);

        pp::ScopedWeaponState sw{};
        sw.zoomFov = 25;
        sw.zoomed = 1;
        sw.actorState = pp::kEquipmentStateAutoUnzoomA;

        // "zoomfov" and "zoomed" return raw fields before auto-unzoom runs.
        const auto qFov = pp::queryScopedWeaponCommand(sw, "zoomfov");
        FR_REQUIRE(qFov.handled && !qFov.autoUnzoomed && qFov.value == 25);
        FR_REQUIRE(sw.zoomed == 1);

        const auto qZoomed = pp::queryScopedWeaponCommand(sw, "zoomed");
        FR_REQUIRE(qZoomed.handled && !qZoomed.autoUnzoomed && qZoomed.value == 1);
        FR_REQUIRE(sw.zoomed == 1);

        // "usescope" triggers auto-unzoom for state 3 and returns 0 before "loadscope".
        const auto qUseBeforeLoad = pp::queryScopedWeaponCommand(sw, "usescope");
        FR_REQUIRE(qUseBeforeLoad.handled && qUseBeforeLoad.autoUnzoomed && qUseBeforeLoad.value == 0);
        FR_REQUIRE(sw.zoomed == 0);

        // "loadscope" sets scopeLoaded = 1 and returns 1.
        sw.actorState = pp::kEquipmentStateActive;
        sw.zoomed = 1;
        const auto qLoad = pp::queryScopedWeaponCommand(sw, "loadscope");
        FR_REQUIRE(qLoad.handled && !qLoad.autoUnzoomed && qLoad.value == 1);
        FR_REQUIRE(sw.scopeLoaded == 1);
        FR_REQUIRE(sw.zoomed == 1);

        const auto qUseAfterLoad = pp::queryScopedWeaponCommand(sw, "usescope");
        FR_REQUIRE(qUseAfterLoad.handled && !qUseAfterLoad.autoUnzoomed &&
                   qUseAfterLoad.fellThroughToBase && qUseAfterLoad.value == 0);
        FR_REQUIRE(sw.zoomed == 0);
        const auto qUseToggleOn = pp::queryScopedWeaponCommand(sw, "usescope");
        FR_REQUIRE(qUseToggleOn.handled && !qUseToggleOn.autoUnzoomed &&
                   qUseToggleOn.fellThroughToBase && qUseToggleOn.value == 1);
        FR_REQUIRE(sw.zoomed == 1);

        // Unknown command still runs auto-unzoom for state 4.
        sw.actorState = pp::kEquipmentStateAutoUnzoomB;
        const auto qOther = pp::queryScopedWeaponCommand(sw, "other");
        FR_REQUIRE(!qOther.handled && qOther.autoUnzoomed && !qOther.invokeRailUse);
        FR_REQUIRE(sw.zoomed == 0);

        // SDWRail::vtable[2] "use" branch (0x00463EEE..0x00463F1B) flags invokeRailUse
        // and falls through to auto-unzoom.
        sw.actorState = pp::kEquipmentStateAutoUnzoomA;
        sw.zoomed = 1;
        const auto qRailUse = pp::queryScopedWeaponCommand(sw, "use", true);
        FR_REQUIRE(!qRailUse.handled && qRailUse.invokeRailUse && qRailUse.autoUnzoomed);
        FR_REQUIRE(sw.zoomed == 0);

        sw.actorState = pp::kEquipmentStateActive;
        sw.zoomed = 1;
        const auto qRifleUse = pp::queryScopedWeaponCommand(sw, "use", false);
        FR_REQUIRE(!qRifleUse.handled && !qRifleUse.invokeRailUse && !qRifleUse.autoUnzoomed);
        FR_REQUIRE(sw.zoomed == 1);

        // SDWRail::canFire() (0x0046410B): mode==1 checks [0x144]>=[0x13c] only;
        // mode!=1 also checks [0x138]>=[0x12c].
        pp::RailFireGateState railGate{};
        railGate.fireMode = 1;
        railGate.cooldownElapsed = 0.49f;
        railGate.fireInterval = 0.50f;
        railGate.secondaryValue = 0.0f;
        railGate.secondaryThreshold = 10.0f;
        FR_REQUIRE(!pp::canFireRailgun(railGate));
        railGate.cooldownElapsed = 0.50f;
        FR_REQUIRE(pp::canFireRailgun(railGate));
        railGate.fireMode = 0;
        FR_REQUIRE(!pp::canFireRailgun(railGate));
        railGate.secondaryValue = 9.9f;
        FR_REQUIRE(!pp::canFireRailgun(railGate));
        railGate.secondaryValue = 10.0f;
        FR_REQUIRE(pp::canFireRailgun(railGate));

        // OriginalWeaponSpec table recovered from SDW* ctors (0x00462B70..0x004666B0).
        FR_REQUIRE(pp::kOriginalWeaponSpecs.size() == 10u);
        const pp::OriginalWeaponSpec* railSpec = pp::findOriginalWeaponSpec("SDWRail");
        FR_REQUIRE(railSpec != nullptr && railSpec->ctorVa == 0x00463B34u &&
                   railSpec->fireMode174 == 0 && railSpec->energyCap128 == 12.0f &&
                   railSpec->minEnergy12c == 1.0f && railSpec->zoomFov19c == 20 &&
                   railSpec->valueA0 == 25000);
        const pp::OriginalWeaponSpec* rifleSpec = pp::findOriginalWeaponSpec("Highpowerrifle");
        FR_REQUIRE(rifleSpec != nullptr && rifleSpec->vtableVa == 0x005C22A8u &&
                   rifleSpec->fireMode174 == 1 && rifleSpec->magSize170 == 5 &&
                   rifleSpec->fireInterval13c == 0.75f && rifleSpec->reloadDuration140 == 0.6f &&
                   rifleSpec->cockDelay108 == 0.25f && rifleSpec->zoomFov19c == 5 &&
                   rifleSpec->valueA0 == 12000);
        const pp::OriginalWeaponSpec* tranqRSpec = pp::findOriginalWeaponSpec("TrankRifle");
        FR_REQUIRE(tranqRSpec != nullptr && tranqRSpec->magSize170 == 3 &&
                   tranqRSpec->fireInterval13c == 2.0f && tranqRSpec->reloadDuration140 == 3.0f &&
                   tranqRSpec->zoomFov19c == 30 && tranqRSpec->valueA0 == 5000);
        FR_REQUIRE(pp::findOriginalWeaponSpec("shotgun_nonexistent") == nullptr);
        const pp::OriginalWeaponSpec* byProj = pp::findOriginalWeaponSpecByProjectile("railproj");
        FR_REQUIRE(byProj != nullptr && byProj == railSpec);
        FR_REQUIRE(pp::findOriginalWeaponSpecByProjectile("unknownproj") == nullptr);

        pp::FieldWeaponConfig slot{};
        for (const auto& spec : pp::kOriginalWeaponSpecs) {
            pp::applyOriginalWeaponSpecToWeaponConfig(slot, spec);
            auto ammo = pp::makeFieldWeaponState(slot);
            pp::FieldWeaponInput trigger{};
            trigger.fireHeld = true;
            if (spec.fireMode174 == 0) {
                FR_REQUIRE(ammo.ammoInMagazine == 0 && ammo.reserveAmmo == 0);
                FR_REQUIRE(!pp::canStartFieldWeaponReload(ammo, slot));
                FR_REQUIRE(pp::stepFieldWeaponState(ammo, slot, trigger, 0.f).fired);
                FR_REQUIRE_NEAR(ammo.chargeValue, 1.f - spec.minEnergy12c, 1e-6);
                if (spec.energyDrain130 > 0.f) {
                    FR_REQUIRE(pp::stepFieldWeaponState(ammo, slot, trigger, 0.2f).fired);
                    FR_REQUIRE_NEAR(ammo.chargeValue, 1.f - spec.minEnergy12c - .2f*spec.energyDrain130, 1e-6);
                }
                ammo.chargeValue = 0.f;
                pp::stepFieldWeaponState(ammo, slot, {}, spec.energyCap128 * .5f);
                FR_REQUIRE_NEAR(ammo.chargeValue, .5f, 1e-6);
                pp::stepFieldWeaponState(ammo, slot, {}, spec.energyCap128);
                FR_REQUIRE(ammo.chargeValue == 1.f);
            } else if (&spec == pp::findOriginalWeaponSpec("SDWFoam")) {
                for (int i = 0; i < 10; ++i) {
                    FR_REQUIRE(pp::stepFieldWeaponState(ammo, slot, trigger, 0.f).fired);
                    pp::stepFieldWeaponState(ammo, slot, {}, .7f);
                }
                FR_REQUIRE(!pp::stepFieldWeaponState(ammo, slot, trigger, 0.f).fired);
                FR_REQUIRE(ammo.reserveAmmo == 0 && !pp::canStartFieldWeaponReload(ammo, slot));
            }
        }

        // Reclaimer::vtable[2]: increments count, clears first matching slot, returns true.
        std::int32_t multiCount = 2;
        std::array<std::uintptr_t, pp::kReclaimerMultiSlotCount> slots = {0x100u, 0x200u, 0x200u};
        FR_REQUIRE(pp::reclaimMultiSlotEquipment(multiCount, slots, 0x200u));
        FR_REQUIRE(multiCount == 3);
        FR_REQUIRE(slots[0] == 0x100u && slots[1] == 0u && slots[2] == 0x200u);

        // Unmatched instance still increments count and leaves slots intact.
        FR_REQUIRE(pp::reclaimMultiSlotEquipment(multiCount, slots, 0x999u));
        FR_REQUIRE(multiCount == 4);
        FR_REQUIRE(slots[0] == 0x100u && slots[1] == 0u && slots[2] == 0x200u);

        // Reclaimer::vtable[4]: increments count, clears single active slot, returns true.
        std::int32_t singleCount = 0;
        std::uintptr_t singleSlot = 0x300u;
        FR_REQUIRE(pp::reclaimSingleSlotEquipment(singleCount, singleSlot));
        FR_REQUIRE(singleCount == 1);
        FR_REQUIRE(singleSlot == 0u);
    }

    // 51. SDEDinoBait/SDEStasisMine deploy+reclaim, SDWShrink release, and SDECrosshair bar frames.
    {
        // SDEDinoBait::vtable[13] (0x00441A17): actor size 0x1f8, slot index = 3 - count.
        FR_REQUIRE(pp::kDinoBaitActorStructSize == 0x1f8u);
        FR_REQUIRE(std::string(pp::kDinoBaitClassTag) == "SDEDinoBait");
        FR_REQUIRE(pp::dinoBaitSlotIndexForRemainingCount(3) == 0);
        FR_REQUIRE(pp::dinoBaitSlotIndexForRemainingCount(2) == 1);
        FR_REQUIRE(pp::dinoBaitSlotIndexForRemainingCount(1) == 2);
        FR_REQUIRE(pp::dinoBaitSlotIndexForRemainingCount(0) == -1);
        FR_REQUIRE(pp::dinoBaitSlotIndexForRemainingCount(4) == -1);

        std::int32_t baitCount = 3;
        std::array<std::uintptr_t, pp::kReclaimerMultiSlotCount> baitSlots{0u, 0u, 0u};
        const auto d0 = pp::deployDinoBaitSlot(baitCount, baitSlots, 0x101u);
        FR_REQUIRE(d0.deployed && d0.slotIndex == 0 && baitCount == 2 && baitSlots[0] == 0x101u);
        const auto d1 = pp::deployDinoBaitSlot(baitCount, baitSlots, 0x102u);
        FR_REQUIRE(d1.deployed && d1.slotIndex == 1 && baitCount == 1 && baitSlots[1] == 0x102u);
        const auto d2 = pp::deployDinoBaitSlot(baitCount, baitSlots, 0x103u);
        FR_REQUIRE(d2.deployed && d2.slotIndex == 2 && baitCount == 0 && baitSlots[2] == 0x103u);
        const auto dEmpty = pp::deployDinoBaitSlot(baitCount, baitSlots, 0x104u);
        FR_REQUIRE(!dEmpty.deployed && dEmpty.slotIndex == -1 && baitCount == 0);
        // Round-trip reclaim with Reclaimer::vtable[2] (0x004B75A0).
        FR_REQUIRE(pp::reclaimMultiSlotEquipment(baitCount, baitSlots, 0x102u));
        FR_REQUIRE(baitCount == 1 && baitSlots[0] == 0x101u && baitSlots[1] == 0u &&
                   baitSlots[2] == 0x103u);

        // SDEStasisMine::vtable[13] (0x00442CC4): actor size 0x200, empty triggers dialog.
        FR_REQUIRE(pp::kStasisMineActorStructSize == 0x200u);
        std::int32_t mineCount = 1;
        std::uintptr_t mineSlot = 0u;
        const auto m0 = pp::deployStasisMineSlot(mineCount, mineSlot, 0x201u);
        FR_REQUIRE(m0.deployed && !m0.showItemUsedDialog && mineCount == 0 && mineSlot == 0x201u);
        const auto mEmpty = pp::deployStasisMineSlot(mineCount, mineSlot, 0x202u);
        FR_REQUIRE(!mEmpty.deployed && mEmpty.showItemUsedDialog &&
                   std::string(mEmpty.messageKey) == pp::kStasisMineEmptyMessageKey &&
                   mEmpty.messageDurationMs == 5000u && mineSlot == 0x201u);
        // Round-trip reclaim with Reclaimer::vtable[4] (0x004B7670).
        FR_REQUIRE(pp::reclaimSingleSlotEquipment(mineCount, mineSlot));
        FR_REQUIRE(mineCount == 1 && mineSlot == 0u);

        // SDWShrink::vtable[15]/[16] (0x00465B1F / 0x00465E87).
        FR_REQUIRE(pp::kShrinkProjectileStructSize == 0x1f0u);
        FR_REQUIRE(std::string(pp::kShrinkProjectileModelSection) == "ModelFiles");
        const auto relIdle = pp::planShrinkWeaponRelease(false);
        FR_REQUIRE(relIdle.stopSoundF8 && !relIdle.stopAnim && relIdle.callBaseRelease);
        const auto relPlay = pp::planShrinkWeaponRelease(true);
        FR_REQUIRE(relPlay.stopSoundF8 && relPlay.stopAnim && relPlay.callBaseRelease);

        // SDECrosshair::vtable[4] (0x0044010A..0x0044021F): frame index priority & alt style +3.
        FR_REQUIRE(std::string(pp::kCrosshairBarRight10Key) == "bar_right_10");
        FR_REQUIRE(std::string(pp::kCrosshairBarRight20Key) == "bar_right_20");
        const auto barDef = pp::selectCrosshairBarFrames(0, 0, 1);
        FR_REQUIRE(barDef.frameA == 0 && barDef.frameB == 1 && barDef.frameC == 2 &&
                   barDef.selectedFrame == 1);
        const auto barLow = pp::selectCrosshairBarFrames(0, 0, 0);
        FR_REQUIRE(barLow.selectedFrame == 2);
        const auto barPriorityA = pp::selectCrosshairBarFrames(0, 1, 0);
        FR_REQUIRE(barPriorityA.selectedFrame == 0);
        const auto barAlt = pp::selectCrosshairBarFrames(1, 0, 0);
        FR_REQUIRE(barAlt.frameA == 3 && barAlt.frameB == 4 && barAlt.frameC == 5 &&
                   barAlt.selectedFrame == 5);
        const auto barAltA = pp::selectCrosshairBarFrames(1, 2, 1);
        FR_REQUIRE(barAltA.selectedFrame == 3);
    }

    // 52) FieldSession deployable equipment inventory, crosshair bar frame inputs,
    //     and MapBehaviors::TrophyRoomMapBehavior (vt=0x005C2994) rules.
    {
        pp::FieldSession session(pp::FieldSessionConfig{});
        FR_REQUIRE(session.deployableEquipment().dinoBaitCount == 3);
        FR_REQUIRE(session.deployableEquipment().stasisMineCount == 1);

        const auto bait0 = session.deployDinoBait(0x1001u);
        FR_REQUIRE(bait0.deployed && bait0.slotIndex == 0);
        FR_REQUIRE(session.deployableEquipment().dinoBaitCount == 2);
        FR_REQUIRE(session.deployableEquipment().dinoBaitSlots[0] == 0x1001u);

        const auto bait1 = session.deployDinoBait(0x1002u);
        FR_REQUIRE(bait1.deployed && bait1.slotIndex == 1);
        FR_REQUIRE(session.deployableEquipment().dinoBaitCount == 1);
        FR_REQUIRE(session.reclaimDinoBait(0x1001u));
        FR_REQUIRE(session.deployableEquipment().dinoBaitCount == 2);
        FR_REQUIRE(session.deployableEquipment().dinoBaitSlots[0] == 0u);
        FR_REQUIRE(session.deployableEquipment().dinoBaitSlots[1] == 0x1002u);

        const auto mine0 = session.deployStasisMine(0x2001u);
        FR_REQUIRE(mine0.deployed && !mine0.showItemUsedDialog);
        FR_REQUIRE(session.deployableEquipment().stasisMineCount == 0);
        FR_REQUIRE(session.deployableEquipment().stasisMineSlot == 0x2001u);

        const auto mineEmpty = session.deployStasisMine(0x2002u);
        FR_REQUIRE(!mineEmpty.deployed && mineEmpty.showItemUsedDialog);
        FR_REQUIRE(std::string(mineEmpty.messageKey) == "screens.scr:itemuseddialog");
        FR_REQUIRE(mineEmpty.messageDurationMs == 5000u);

        FR_REQUIRE(session.reclaimStasisMine());
        FR_REQUIRE(session.deployableEquipment().stasisMineCount == 1);
        FR_REQUIRE(session.deployableEquipment().stasisMineSlot == 0u);

        session.setCrosshairBarInputs(1, 0, 0);
        const auto sessionBar = session.crosshairBarFrames();
        FR_REQUIRE(sessionBar.frameA == 3 && sessionBar.frameB == 4 &&
                   sessionBar.frameC == 5 && sessionBar.selectedFrame == 5);

        session.reset();
        FR_REQUIRE(session.deployableEquipment().dinoBaitCount == 3);
        FR_REQUIRE(session.deployableEquipment().stasisMineCount == 1);
        FR_REQUIRE(session.deployableEquipment().stasisMineSlot == 0u);
        FR_REQUIRE(session.crosshairBarFrames().selectedFrame == 2);

        // TrophyRoomMapBehavior (0x0047998B..0x0047CA80)
        FR_REQUIRE(pp::normalizeTrophyRoomHour(3) == 6);
        FR_REQUIRE(pp::normalizeTrophyRoomHour(4) == 4);
        FR_REQUIRE(pp::normalizeTrophyRoomHour(12) == 12);
        FR_REQUIRE(pp::normalizeTrophyRoomHour(20) == 20);
        FR_REQUIRE(pp::normalizeTrophyRoomHour(21) == 6);
        FR_REQUIRE(std::string(pp::kTrophyRoomLoaderScreen) == "loader:load_trophy");
        FR_REQUIRE(std::string(pp::kTrophyRoomSessionEndCommand) == "session end 1");
        FR_REQUIRE(std::string(pp::kTrophyRoomPrizeDialogCommand) == "gameinfo screens.scr:prizedialog");
        FR_REQUIRE(std::string(pp::kTrophyRoomLastHunterKey) == "last_hunter");
        FR_REQUIRE(pp::kTrophyRoomSpawnRadius == 10.0f);
        FR_REQUIRE(!pp::trophyRoomAllowsDefaultFlag());

        std::int32_t out4 = 99;
        std::int32_t out70 = 7;
        std::int32_t out74 = 8;
        pp::applyTrophyRoomInitParams(0, out4, out70, out74);
        FR_REQUIRE(out4 == 99 && out70 == 0 && out74 == 0);
        out70 = 5;
        out74 = 6;
        pp::applyTrophyRoomInitParams(3, out4, out70, out74);
        FR_REQUIRE(out4 == 3 && out70 == 0 && out74 == 0);
    }

    // 53. SDinosaur::vtable[24]/[34] tick gate & brain size, SPlayer::vtable[8]/[12] dispatch & angles.
    {
        FR_REQUIRE(pp::kDinosaurBrainStructSize == 0x5d8u);
        FR_REQUIRE_NEAR(pp::kDinosaurUpdateIntervalSeconds, 0.1f, 1e-6f);

        pp::DinosaurTickGateState dinoGate{};
        dinoGate.accumulatorSeconds = 0.08f;
        dinoGate.statusExpireTickMs = 1000u;
        dinoGate.aiActive = true;
        dinoGate.activeFlag = true;

        const auto skipTick = pp::stepDinosaurTickGate(dinoGate, 0.05f, 1200u);
        FR_REQUIRE(!skipTick.shouldTick && !skipTick.expireStatus && !skipTick.tickBrain && !skipTick.callSubUpdates);
        FR_REQUIRE_NEAR(dinoGate.accumulatorSeconds, 0.03f, 1e-6f);

        const auto fireTick = pp::stepDinosaurTickGate(dinoGate, 0.05f, 1200u);
        FR_REQUIRE(fireTick.shouldTick && fireTick.expireStatus && fireTick.tickBrain && fireTick.callSubUpdates);
        FR_REQUIRE_NEAR(dinoGate.accumulatorSeconds, 0.1f, 1e-6f);

        // Status not expired yet and AI inactive.
        dinoGate.accumulatorSeconds = 0.0f;
        dinoGate.aiActive = false;
        const auto noExpireTick = pp::stepDinosaurTickGate(dinoGate, 0.0f, 900u);
        FR_REQUIRE(noExpireTick.shouldTick && !noExpireTick.expireStatus && !noExpireTick.tickBrain && noExpireTick.callSubUpdates);

        // Blocked states 11 (0xb) and 12 (0xc) skip tick.
        dinoGate.accumulatorSeconds = 0.0f;
        dinoGate.stateCode = pp::kDinosaurMoveStateBlocked11;
        FR_REQUIRE(!pp::stepDinosaurTickGate(dinoGate, 0.0f, 2000u).shouldTick);
        dinoGate.accumulatorSeconds = 0.0f;
        dinoGate.stateCode = pp::kDinosaurMoveStateBlocked12;
        FR_REQUIRE(!pp::stepDinosaurTickGate(dinoGate, 0.0f, 2000u).shouldTick);

        // Inactive flag skips tick.
        dinoGate.accumulatorSeconds = 0.0f;
        dinoGate.stateCode = 0u;
        dinoGate.activeFlag = false;
        FR_REQUIRE(!pp::stepDinosaurTickGate(dinoGate, 0.0f, 2000u).shouldTick);

        // SPlayer::vtable[8] message dispatch gate.
        FR_REQUIRE(pp::classifyPlayerMessageDispatch(pp::kPlayerStateDeathDefault, 1u, true, true) ==
                   pp::PlayerMsgDispatch::RejectedDead);
        FR_REQUIRE(pp::classifyPlayerMessageDispatch(pp::kPlayerStateUnhurt, 1u, true, false) ==
                   pp::PlayerMsgDispatch::HandledType1);
        FR_REQUIRE(pp::classifyPlayerMessageDispatch(pp::kPlayerStateUnhurt, 1u, false, false) ==
                   pp::PlayerMsgDispatch::ForwardToBase);
        FR_REQUIRE(pp::classifyPlayerMessageDispatch(pp::kPlayerStateUnhurt, 3u, false, true) ==
                   pp::PlayerMsgDispatch::HandledType3);
        FR_REQUIRE(pp::classifyPlayerMessageDispatch(pp::kPlayerStateUnhurt, 2u, true, true) ==
                   pp::PlayerMsgDispatch::ForwardToBase);

        // SPlayer::vtable[12] rad->deg angle accumulation.
        const pp::Point angles = pp::accumulatePlayerAnglesDeg(
            pp::Point{10.0f, -5.0f, 0.0f}, 0.0f, 1.57079637f, -3.14159274f);
        FR_REQUIRE_NEAR(angles.x, 10.0f, 1e-4f);
        FR_REQUIRE_NEAR(angles.y, 85.0f, 1e-3f);
        FR_REQUIRE_NEAR(angles.z, -180.0f, 1e-3f);
    }

    // 54. Opt-in 10 Hz dinosaur tick gate wiring, SDinosaur::vtable[8]/[40]/[41],
    //     SPlayer::vtable[11] eye position, and SPlayer::vtable[24] state reset gate.
    {
        // SDinosaur::vtable[40]/[41] offsets.
        FR_REQUIRE(pp::kDinosaurFieldOffset380 == 0x380u);
        FR_REQUIRE(pp::kDinosaurFieldOffset384 == 0x384u);

        // SDinosaur::vtable[8] command dispatch.
        FR_REQUIRE(pp::classifyDinosaurCommand("kill") == pp::DinosaurCommandKind::Kill);
        FR_REQUIRE(pp::classifyDinosaurCommand("KILL") == pp::DinosaurCommandKind::Kill);
        FR_REQUIRE(pp::classifyDinosaurCommand("brandnewfunk") == pp::DinosaurCommandKind::ReloadSpecies);
        FR_REQUIRE(pp::classifyDinosaurCommand("other") == pp::DinosaurCommandKind::Unknown);
        FR_REQUIRE(pp::classifyDinosaurCommand(nullptr) == pp::DinosaurCommandKind::Unknown);

        // Opt-in SDinosaur::vtable[24] tick gate wired into stepWildlifeAgent.
        pp::WildlifeSpeciesTuning species{};
        species.wanderSpeed = 5.0f;
        species.fleeSpeed = 10.0f;
        species.sightRange = 30.0f;
        species.hearingRange = 20.0f;
        pp::WildlifeMissionTuning mission{};
        mission.enableDinosaurTickGate = true;
        mission.nowTickMs = 1500u;
        pp::WildlifeAgent agent{};
        agent.id = 42u;
        agent.behavior = pp::WildlifeBehaviorState::Wander;
        agent.tickGate.accumulatorSeconds = 0.08f;
        agent.tickGate.statusExpireTickMs = 1000u;
        pp::WildlifePlayerStimulus stim{};
        stim.present = false;
        const auto flatSampler = [](float, float) {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            s.normal = pp::Point{0.0f, 1.0f, 0.0f};
            return s;
        };
        const auto gated = pp::stepWildlifeAgent(agent, stim, 0.04f, species, mission, flatSampler);
        FR_REQUIRE(gated.tickGated);
        FR_REQUIRE(!gated.tickGate.shouldTick);
        const auto ungated = pp::stepWildlifeAgent(agent, stim, 0.05f, species, mission, flatSampler);
        FR_REQUIRE(!ungated.tickGated);
        FR_REQUIRE(ungated.tickGate.shouldTick);
        FR_REQUIRE(ungated.tickGate.expireStatus);

        // FieldSession accessor toggle.
        pp::FieldSessionConfig sCfg{};
        pp::FieldSession session(sCfg);
        FR_REQUIRE(!session.dinosaurTickGateEnabled());
        session.setDinosaurTickGateEnabled(true);
        FR_REQUIRE(session.dinosaurTickGateEnabled());

        // SPlayer::vtable[11] eye position.
        const pp::Point eye = pp::computePlayerEyePosition(
            pp::Point{1.0f, 2.0f, 3.0f},
            pp::Point{0.5f, 0.25f, -0.5f},
            1.6f, 1.25f);
        FR_REQUIRE_NEAR(eye.x, 1.5f, 1e-5f);
        FR_REQUIRE_NEAR(eye.y, 4.25f, 1e-5f);
        FR_REQUIRE_NEAR(eye.z, 2.5f, 1e-5f);

        // SPlayer::vtable[24] alive & unhurt reset gate.
        FR_REQUIRE(pp::shouldResetPlayerToAction1(pp::kPlayerStateUnhurt));
        FR_REQUIRE(pp::shouldResetPlayerToAction1(pp::kPlayerStateAction1));
        FR_REQUIRE(!pp::shouldResetPlayerToAction1(pp::kPlayerStateHurtLight));
        FR_REQUIRE(!pp::shouldResetPlayerToAction1(pp::kPlayerStateDeathDefault));
    }

    // 55. SDinosaur::vtable[43]/[44]/[47] and SClaimPortal::vtable[24].
    {
        // SDinosaur::vtable[43] anim event watcher reset on sequence change or rewind.
        FR_REQUIRE(std::string_view(pp::kDinosaurAnimKeyFormat) == "Anim%s");
        FR_REQUIRE(pp::kDinosaurAnimEventFrameReset == -1);
        FR_REQUIRE(!pp::shouldResetDinosaurAnimEventFrame(2, 2, 12, 10));
        FR_REQUIRE(pp::shouldResetDinosaurAnimEventFrame(2, 2, 3, 10)); // loop/rewind
        FR_REQUIRE(pp::shouldResetDinosaurAnimEventFrame(4, 2, 5, 5));  // sequence change

        // SDinosaur::vtable[44] anim state transition gate & record constants.
        FR_REQUIRE(pp::kDinosaurAnimStateRecordSize == 0xcu);
        FR_REQUIRE(pp::kDinosaurAnimFlagInterruptible == 0x8u);
        FR_REQUIRE(pp::kDinosaurAnimIndexUnresolved == -1);
        FR_REQUIRE(pp::kDinosaurAnimIndexMissing == -2);
        FR_REQUIRE(!pp::canTransitionDinosaurAnim(1, 1, false, false, true, 0u));
        FR_REQUIRE(!pp::canTransitionDinosaurAnim(1, 2, true, false, true, 0x8u));
        FR_REQUIRE(!pp::canTransitionDinosaurAnim(1, 2, false, true, false, 0u));
        FR_REQUIRE(pp::canTransitionDinosaurAnim(1, 2, false, true, false, 0x8u));
        FR_REQUIRE(pp::canTransitionDinosaurAnim(1, 2, false, true, true, 0u));
        FR_REQUIRE(pp::canTransitionDinosaurAnim(1, 2, false, false, false, 0u));

        // SDinosaur::vtable[47] 3x3 zone grid neighborhood scan.
        FR_REQUIRE(pp::kDinosaurNeighborCellRadius == 1);
        FR_REQUIRE(pp::kDinosaurNeighborCellGridSide == 3);
        FR_REQUIRE(pp::kDinosaurNeighborCellCount == 9);

        // SClaimPortal::vtable[24] two-phase claim/despawn state machine.
        FR_REQUIRE_NEAR(pp::kClaimPortalAnimRate, 1.0f, 1e-6f);
        FR_REQUIRE(pp::kClaimPortalAnimFlags == 0x10u);
        std::int32_t portalPhase = 0;
        FR_REQUIRE(pp::stepClaimPortal(true, portalPhase) == pp::ClaimPortalAction::Wait);
        FR_REQUIRE(portalPhase == 0);
        FR_REQUIRE(pp::stepClaimPortal(false, portalPhase) == pp::ClaimPortalAction::StartAnim);
        FR_REQUIRE(portalPhase == 1);
        FR_REQUIRE(pp::stepClaimPortal(true, portalPhase) == pp::ClaimPortalAction::Wait);
        FR_REQUIRE(portalPhase == 1);
        FR_REQUIRE(pp::stepClaimPortal(false, portalPhase) == pp::ClaimPortalAction::ClaimAndRemoveTarget);
        FR_REQUIRE(portalPhase == 1);
    }

    // 56. SDEDinoBait::vtable[13] scatter constants, SDinosaur::vtable[34] tail,
    //     sound distance cull thresholds (0x004C4AA9/0x004C59C0), and SGameConfig key table.
    {
        FR_REQUIRE_NEAR(pp::kDinoBaitScatterRange, 2.0f, 1e-6f);
        FR_REQUIRE_NEAR(pp::kDinoBaitGroundProbeY, 1000.0f, 1e-6f);
        FR_REQUIRE_NEAR(pp::kDinoBaitYawMaxDeg, 360.0f, 1e-6f);
        FR_REQUIRE_NEAR(pp::kDinoBaitScale, 1.0f, 1e-6f);

        FR_REQUIRE_NEAR(pp::kDinosaurInitScaleBias, 0.5f, 1e-6f);
        FR_REQUIRE(std::string_view(pp::kDinosaurAnimFallbackKey) == "Animxxx");

        FR_REQUIRE_NEAR(pp::kSoundDistanceFallback, 10000.0f, 1e-6f);
        FR_REQUIRE_NEAR(pp::kSoundCullDistance, 400.0f, 1e-6f);
        FR_REQUIRE(!pp::shouldCullSoundByDistance(400.0f));
        FR_REQUIRE(pp::shouldCullSoundByDistance(400.01f));
        FR_REQUIRE(pp::shouldCullSoundByDistance(pp::kSoundDistanceFallback));

        FR_REQUIRE(pp::kGameConfigKeys.size() == 11u);
        FR_REQUIRE(pp::kGameConfigKeys.front() == "sys_data");
        FR_REQUIRE(pp::kGameConfigKeys.back() == "game_mouse_sensitivity");
    }

    // 57. AudioCueRouter opt-in distance cull (0x004C59C0 / 0x004C5A0C),
    //     PlayerSounds .data table (0x005FAC64..0x005FAE1C), and complete
    //     SDinosaur::vtable[34] species ID dispatch (0x0044932F..0x004494AC).
    {
        pp::AudioCueRouter cullRouter;
        cullRouter.setListenerState(pp::AudioListenerState::fromYaw({0.0f, 0.0f, 0.0f}, 0.0f));
        FR_REQUIRE(!cullRouter.distanceCullEnabled());

        pp::FieldAudioCueEvent farDino{};
        farDino.actorId = 42u;
        farDino.position = {450.0f, 0.0f, 0.0f};
        farDino.soundName = "trex-roar";

        // Disabled by default: voice starts normally.
        const auto unculledRec = cullRouter.submitCue(farDino);
        FR_REQUIRE(!unculledRec.culledByDistance);
        FR_REQUIRE(unculledRec.voiceId != 0u);
        FR_REQUIRE(cullRouter.stats().cuesCulledByDistance == 0u);

        // Enabled: spatialized cue beyond 400.0f is culled, at 400.0f passes.
        cullRouter.setDistanceCullEnabled(true);
        FR_REQUIRE(cullRouter.distanceCullEnabled());
        const auto culledRec = cullRouter.submitCue(farDino);
        FR_REQUIRE(culledRec.culledByDistance);
        FR_REQUIRE(culledRec.voiceId == 0u);
        FR_REQUIRE(cullRouter.stats().cuesCulledByDistance == 1u);

        pp::FieldAudioCueEvent edgeDino = farDino;
        edgeDino.position = {400.0f, 0.0f, 0.0f};
        const auto edgeRec = cullRouter.submitCue(edgeDino);
        FR_REQUIRE(!edgeRec.culledByDistance);
        FR_REQUIRE(edgeRec.voiceId != 0u);

        // Non-spatialized player/weapon cues are never culled by distance.
        pp::FieldAudioCueEvent farPlayer = farDino;
        farPlayer.soundGroup = pp::kPlayerSoundGroup;
        farPlayer.soundSlot = 11u;
        const auto playerRec = cullRouter.submitCue(farPlayer);
        FR_REQUIRE(!playerRec.culledByDistance);
        FR_REQUIRE(playerRec.voiceId != 0u);

        pp::FieldAudioCueEvent farWeapon = farDino;
        farWeapon.soundGroup = pp::kWeaponSoundGroup;
        farWeapon.soundName = pp::kRailgunLoopSoundName;
        const auto weaponRec = cullRouter.submitCue(farWeapon);
        FR_REQUIRE(!weaponRec.culledByDistance);
        FR_REQUIRE(weaponRec.voiceId != 0u);

        FR_REQUIRE(pp::kPlayerSoundNames.size() == 14u);
        FR_REQUIRE(pp::kPlayerSoundNames.front() == "footstep01");
        FR_REQUIRE(pp::kPlayerSoundNames.back() == "player-pain03");

        FR_REQUIRE(pp::resolveDinosaurExeSpeciesId("Gastonia_f") == pp::kDinosaurExeIdGastonia);
        FR_REQUIRE(pp::resolveDinosaurExeSpeciesId("Utahraptor") == pp::kDinosaurExeIdUtahraptor);
        FR_REQUIRE(pp::resolveDinosaurExeSpeciesId("Styracosaurus") == pp::kDinosaurExeIdStyracosaurus);
        FR_REQUIRE(pp::resolveDinosaurExeSpeciesId("Iguanodon") == pp::kDinosaurExeIdIguanodon);
        FR_REQUIRE(pp::resolveDinosaurExeSpeciesId("Troodon") == pp::kDinosaurExeIdTroodon);
        FR_REQUIRE(pp::resolveDinosaurExeSpeciesId("Triceratops") == pp::kDinosaurExeIdTriceratops);
        FR_REQUIRE(pp::resolveDinosaurExeSpeciesId("Quetzalcoatlus") == pp::kDinosaurExeIdQuetzalcoatlus);
        FR_REQUIRE(pp::resolveDinosaurExeSpeciesId("Lambeosaurus") == pp::kDinosaurExeIdLambeosaurus);
        FR_REQUIRE(pp::resolveDinosaurExeSpeciesId("TRex_alpha") == pp::kDinosaurExeIdTRex);
        FR_REQUIRE(pp::resolveDinosaurExeSpeciesId("UnknownCreature") == pp::kDinosaurExeIdFallback);
    }

    // 58. SDWShrink::vtable[16] (0x00465E87), SDEStasisMine::vtable[13] (0x00442CFE..0x00442E3E),
    //     SPlayer::vtable[27]/[37]/[38]/[39] (0x004B5FE6, 0x004B669C, 0x004B67EE, 0x004B6836).
    {
        FR_REQUIRE(pp::shouldStopShrinkRayAnimOnDeactivate(1));
        FR_REQUIRE(!pp::shouldStopShrinkRayAnimOnDeactivate(0));
        FR_REQUIRE(!pp::shouldStopShrinkRayAnimOnDeactivate(2));

        std::uint32_t mineCount = 1u;
        const auto deployed = pp::deployStasisMineExe(mineCount);
        FR_REQUIRE(deployed.deployed);
        FR_REQUIRE(mineCount == 0u);
        FR_REQUIRE(deployed.initialMineState == pp::kStasisMineInitialState);
        FR_REQUIRE(std::fabs(deployed.throwDistance - 5.0f) < 1e-6f);
        FR_REQUIRE(deployed.emptyMessageKey == nullptr);

        const auto emptyDeploy = pp::deployStasisMineExe(mineCount);
        FR_REQUIRE(!emptyDeploy.deployed);
        FR_REQUIRE(mineCount == 0u);
        FR_REQUIRE(std::string_view(emptyDeploy.emptyMessageKey) == pp::kStasisMineEmptyMessageKey);
        FR_REQUIRE(emptyDeploy.emptyMessageDurationMs == pp::kStasisMineEmptyMessageDurationMs);

        // SPlayer::vtable[27]: invulnMode early-out, normal damage, type 3 halving + 30s timer, lethal trigger.
        const auto godDmg = pp::evaluatePlayerDamageFromExe(
            1.0f, 1.0f, pp::kPlayerStateUnhurt, 800.0f, 0u, true);
        FR_REQUIRE(!godDmg.applied);
        FR_REQUIRE(std::fabs(godDmg.newHealth - 1.0f) < 1e-6f);
        FR_REQUIRE(!godDmg.shouldTriggerDeath);

        const auto type3Dmg = pp::evaluatePlayerDamageFromExe(
            1.0f, 1.0f, pp::kPlayerStateUnhurt, 800.0f, 3u, false);
        FR_REQUIRE(type3Dmg.applied);
        FR_REQUIRE(std::fabs(type3Dmg.scaledDamage - 0.2f) < 1e-6f);
        FR_REQUIRE(std::fabs(type3Dmg.newHealth - 0.8f) < 1e-6f);
        FR_REQUIRE(type3Dmg.setType3EffectTimer);
        FR_REQUIRE(std::fabs(type3Dmg.type3EffectTimerSeconds - 30.0f) < 1e-6f);
        FR_REQUIRE(!type3Dmg.shouldTriggerDeath);

        const auto lethalDmg = pp::evaluatePlayerDamageFromExe(
            0.25f, 1.0f, pp::kPlayerStateUnhurt, 800.0f, 0u, false);
        FR_REQUIRE(lethalDmg.applied);
        FR_REQUIRE(lethalDmg.newHealth <= 0.0f);
        FR_REQUIRE(lethalDmg.shouldTriggerDeath);

        const auto alreadyDeadDmg = pp::evaluatePlayerDamageFromExe(
            0.0f, 1.0f, pp::kPlayerStateDeathDefault, 800.0f, 0u, false);
        FR_REQUIRE(!alreadyDeadDmg.shouldTriggerDeath);

        // SPlayer::vtable[37]: dead early-out, state 4/5/6, flash + pain slot suppressed while playing.
        const auto deadHurt = pp::evaluatePlayerHurtReactionFromExe(
            pp::kPlayerStateDeathAnim1, 0.0f, 1.0f, false, 0u);
        FR_REQUIRE(!deadHurt.applied);
        FR_REQUIRE(deadHurt.nextState == pp::kPlayerStateDeathAnim1);
        FR_REQUIRE(!deadHurt.emitFlash);

        const auto lightHurt = pp::evaluatePlayerHurtReactionFromExe(
            pp::kPlayerStateUnhurt, 0.75f, 1.0f, false, 2u);
        FR_REQUIRE(lightHurt.applied);
        FR_REQUIRE(lightHurt.nextState == pp::kPlayerStateHurtLight);
        FR_REQUIRE(lightHurt.emitFlash);
        FR_REQUIRE(std::fabs(lightHurt.flash.durationOrScale - 1.125f) < 1e-6f);
        FR_REQUIRE(std::fabs(lightHurt.flash.r - 1.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(lightHurt.flash.alpha - 0.8f) < 1e-6f);
        FR_REQUIRE(lightHurt.painSoundSlot == 13u);

        const auto suppressedHurt = pp::evaluatePlayerHurtReactionFromExe(
            pp::kPlayerStateHurtLight, 0.40f, 1.0f, true, 1u);
        FR_REQUIRE(suppressedHurt.applied);
        FR_REQUIRE(suppressedHurt.nextState == pp::kPlayerStateHurtMedium);
        FR_REQUIRE(!suppressedHurt.emitFlash);

        // SPlayer::vtable[38]/[39]: action 1/2 transition only when alive.
        FR_REQUIRE(pp::resolvePlayerActionStateOnEvent(pp::kPlayerStateUnhurt, false) == pp::kPlayerStateAction1);
        FR_REQUIRE(pp::resolvePlayerActionStateOnEvent(pp::kPlayerStateUnhurt, true) == pp::kPlayerStateAction2);
        FR_REQUIRE(pp::resolvePlayerActionStateOnEvent(pp::kPlayerStateDeathDefault, true) == pp::kPlayerStateDeathDefault);
    }

    // 59. PlayerSounds exact slot-to-name table (0x004B0B75..0x004B153C, .data 0x005FAC64..0x005FAE1C)
    //     and SDEDinoBait::vtable[13] tail constants (0x00441C9D..0x00441D68).
    {
        FR_REQUIRE(pp::kPlayerSoundNames.size() == 14u);
        FR_REQUIRE(pp::resolvePlayerSoundName(0u) == "footstep01");
        FR_REQUIRE(pp::resolvePlayerSoundName(1u) == "footstep02");
        FR_REQUIRE(pp::resolvePlayerSoundName(2u) == "footstep-water01");
        FR_REQUIRE(pp::resolvePlayerSoundName(3u) == "footstep-water02");
        FR_REQUIRE(pp::resolvePlayerSoundName(4u) == "footstep-mud01");
        FR_REQUIRE(pp::resolvePlayerSoundName(5u) == "footstep-mud02");
        FR_REQUIRE(pp::resolvePlayerSoundName(6u) == "footstep-stone01");
        FR_REQUIRE(pp::resolvePlayerSoundName(7u) == "footstep-stone02");
        FR_REQUIRE(pp::resolvePlayerSoundName(8u) == "player-in-quicksand");
        FR_REQUIRE(pp::resolvePlayerSoundName(9u) == "player-death");
        FR_REQUIRE(pp::resolvePlayerSoundName(10u) == "bone crunch");
        FR_REQUIRE(pp::resolvePlayerSoundName(11u) == "player-pain01");
        FR_REQUIRE(pp::resolvePlayerSoundName(12u) == "player-pain02");
        FR_REQUIRE(pp::resolvePlayerSoundName(13u) == "player-pain03");
        FR_REQUIRE(pp::resolvePlayerSoundName(14u).empty());

        // Cross-check SPlayer::vtable[37] hurt pain slots {11, 12, 13} map to player-pain01..03.
        FR_REQUIRE(pp::resolvePlayerSoundName(pp::selectPlayerHurtSoundSlot(0u)) == "player-pain01");
        FR_REQUIRE(pp::resolvePlayerSoundName(pp::selectPlayerHurtSoundSlot(1u)) == "player-pain02");
        FR_REQUIRE(pp::resolvePlayerSoundName(pp::selectPlayerHurtSoundSlot(2u)) == "player-pain03");

        FR_REQUIRE(pp::kDinoBaitSpawnMode == 2u);
        FR_REQUIRE(std::string_view(pp::kDinoBaitModelSection) == "ModelFiles");
        FR_REQUIRE(std::string_view(pp::kDinoBaitModelGroup) == "Equipment");
        FR_REQUIRE(std::string_view(pp::kDinoBaitModelName) == "Bait");
    }

    // 60. AudioCueRouter PlayerSounds slot-to-name resolution, WAV duration hit from slot,
    //     distSq==0 distance-cull regression, and FieldSession death/hurt cue soundName population.
    {
        pp::FieldAudioCueEvent playerSlotCue{};
        playerSlotCue.actorId = 1u;
        playerSlotCue.soundGroup = pp::kPlayerSoundGroup;
        playerSlotCue.soundSlot = pp::kPlayerDeathSoundSlotSecondary; // 9 -> "player-death"
        FR_REQUIRE(std::string_view(pp::resolveCueSoundName(playerSlotCue)) == "player-death");

        playerSlotCue.soundSlot = pp::kPlayerDeathSoundSlotPrimary; // 10 -> "bone crunch"
        FR_REQUIRE(std::string_view(pp::resolveCueSoundName(playerSlotCue)) == "bone crunch");

        playerSlotCue.soundSlot = 11u;
        FR_REQUIRE(std::string_view(pp::resolveCueSoundName(playerSlotCue)) == "player-pain01");

        playerSlotCue.soundSlot = 14u; // out of range
        FR_REQUIRE(pp::resolveCueSoundName(playerSlotCue) == nullptr);

        playerSlotCue.soundSlot = 11u;
        playerSlotCue.soundName = "custom-pain";
        FR_REQUIRE(std::string_view(pp::resolveCueSoundName(playerSlotCue)) == "custom-pain");

        pp::FieldAudioCueEvent nonPlayerNull{};
        nonPlayerNull.soundGroup = pp::kWeaponSoundGroup;
        nonPlayerNull.soundSlot = 0u;
        FR_REQUIRE(pp::resolveCueSoundName(nonPlayerNull) == nullptr);

        pp::SoundIndex slotIndex({"player-pain01.wav", "player-death.wav", "bone crunch.wav"});
        pp::AudioCueRouter slotRouter;
        slotRouter.setDefaultOneShotDurationSeconds(1.0f);
        FR_REQUIRE(slotRouter.setWavStemDuration("player-pain01", 0.3f));
        FR_REQUIRE(slotRouter.setWavStemDuration("player-death", 0.7f));
        slotRouter.setListenerState(pp::AudioListenerState::fromYaw({10.0f, 0.0f, 20.0f}, 0.0f));
        slotRouter.setDistanceCullEnabled(true);

        pp::FieldAudioCueEvent hurtCue{};
        hurtCue.actorId = 1u;
        hurtCue.soundGroup = pp::kPlayerSoundGroup;
        hurtCue.soundSlot = 11u;
        const auto hurtRec = slotRouter.submitCue(hurtCue, &slotIndex);
        FR_REQUIRE(hurtRec.voiceId != 0u);
        FR_REQUIRE(hurtRec.resolvedWavIndices.size() == 1u);
        FR_REQUIRE(slotRouter.stats().wavDurationHits == 1u);
        FR_REQUIRE(!slotRouter.activeVoices().empty());
        FR_REQUIRE(slotRouter.activeVoices().back().soundName == "player-pain01");

        slotRouter.advance(0.35);
        FR_REQUIRE(slotRouter.stats().activeVoiceCount == 0u);

        // Regression: spatialized cue at distSq == 0.0f (exact listener position) must NOT be culled.
        pp::FieldAudioCueEvent atListener{};
        atListener.actorId = 55u;
        atListener.position = {10.0f, 0.0f, 20.0f};
        atListener.soundName = "bone crunch";
        const auto localRec = slotRouter.submitCue(atListener, &slotIndex);
        FR_REQUIRE(!localRec.culledByDistance);
        FR_REQUIRE(localRec.voiceId != 0u);
        FR_REQUIRE(slotRouter.stats().cuesCulledByDistance == 0u);

        // FieldSession death cue carries populated soundName from resolvePlayerSoundName.
        auto flatGround = [](float, float) {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            return s;
        };
        pp::FieldSessionConfig cfg{};
        cfg.player.maxHealth = 50.0f;
        cfg.player.chargeContactDamage = 60.0f;
        cfg.player.useSpeciesAttackDamage = false;
        cfg.player.chargeDamageCooldownSeconds = 0.0f;
        cfg.mission.missionId = "death_sound_names";
        cfg.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec obj{};
        obj.id = "survive";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        cfg.mission.objectives = {obj};

        pp::FieldAnimalSpawn spawn{};
        spawn.actorId = 9002u;
        spawn.position = pp::Point{0.0f, 0.0f, 1.5f};
        spawn.yawRadians = 3.14159265f;
        spawn.species.maxHealth = 200.0f;
        spawn.species.canCharge = true;
        spawn.species.canFlee = false;
        spawn.species.aggression = 1.0f;
        spawn.species.chargeSpeed = 10.0f;
        spawn.species.chargeContactRadius = 3.0f;
        spawn.species.chargeCooldownSeconds = 0.0f;
        spawn.species.chargeTriggerRange = 20.0f;
        spawn.species.sightRange = 30.0f;
        spawn.species.killAnimType = 1;
        spawn.species.halfExtents = pp::Point{1.0f, 1.0f, 1.0f};

        pp::FieldSession session(cfg, {spawn});
        session.placeAnimals(flatGround);
        if (auto* a = session.findMutableAnimal(9002u)) {
            pp::applyWildlifeShot(a->agent, pp::makeDamageShotPayload(1.0f), a->species,
                                  cfg.wildlife, pp::Point{0.0f, 1.6f, 0.0f}, true);
        }
        pp::FieldSessionInput input{};
        input.player.present = true;
        input.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
        input.player.eyePosition = pp::Point{0.0f, 1.6f, 0.0f};
        input.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
        pp::FieldSessionStepResult step{};
        for (int i = 0; i < 40 && !step.playerDownedThisTick; ++i) {
            step = session.step(input, 0.05f, flatGround);
        }
        FR_REQUIRE(step.playerDownedThisTick);
        std::vector<std::string_view> deathNames;
        for (const auto& cue : step.audioCues) {
            if (cue.actorId == session.player().id &&
                cue.soundGroup != nullptr &&
                std::string_view(cue.soundGroup) == pp::kPlayerSoundGroup) {
                FR_REQUIRE(cue.soundName != nullptr);
                deathNames.emplace_back(cue.soundName);
            }
        }
        FR_REQUIRE(deathNames.size() == 2u);
        FR_REQUIRE(deathNames[0] == "bone crunch");
        FR_REQUIRE(deathNames[1] == "player-death");
    }

    // 61. PlayerSounds footstep/quicksand slot mapping (slots 0..8), AudioCueRouter counter,
    //     and opt-in FieldSession footstep cue emission across surfaces and stances.
    {
        static_assert(pp::isPlayerFootstepSoundSlot(0u));
        static_assert(pp::isPlayerFootstepSoundSlot(7u));
        static_assert(pp::isPlayerFootstepSoundSlot(8u));
        static_assert(!pp::isPlayerFootstepSoundSlot(9u));
        static_assert(pp::selectPlayerFootstepSoundSlot(pp::PlayerFootstepSurface::Default, false) == 0u);
        static_assert(pp::selectPlayerFootstepSoundSlot(pp::PlayerFootstepSurface::Default, true) == 1u);
        static_assert(pp::selectPlayerFootstepSoundSlot(pp::PlayerFootstepSurface::Water, false) == 2u);
        static_assert(pp::selectPlayerFootstepSoundSlot(pp::PlayerFootstepSurface::Water, true) == 3u);
        static_assert(pp::selectPlayerFootstepSoundSlot(pp::PlayerFootstepSurface::Mud, false) == 4u);
        static_assert(pp::selectPlayerFootstepSoundSlot(pp::PlayerFootstepSurface::Mud, true) == 5u);
        static_assert(pp::selectPlayerFootstepSoundSlot(pp::PlayerFootstepSurface::Stone, false) == 6u);
        static_assert(pp::selectPlayerFootstepSoundSlot(pp::PlayerFootstepSurface::Stone, true) == 7u);
        static_assert(pp::selectPlayerFootstepSoundSlot(pp::PlayerFootstepSurface::Quicksand, false) == 8u);
        static_assert(pp::selectPlayerFootstepSoundSlot(pp::PlayerFootstepSurface::Quicksand, true) == 8u);
        FR_REQUIRE(pp::resolvePlayerFootstepSoundName(pp::PlayerFootstepSurface::Default, false) == "footstep01");
        FR_REQUIRE(pp::resolvePlayerFootstepSoundName(pp::PlayerFootstepSurface::Default, true) == "footstep02");
        FR_REQUIRE(pp::resolvePlayerFootstepSoundName(pp::PlayerFootstepSurface::Water, false) == "footstep-water01");
        FR_REQUIRE(pp::resolvePlayerFootstepSoundName(pp::PlayerFootstepSurface::Water, true) == "footstep-water02");
        FR_REQUIRE(pp::resolvePlayerFootstepSoundName(pp::PlayerFootstepSurface::Mud, false) == "footstep-mud01");
        FR_REQUIRE(pp::resolvePlayerFootstepSoundName(pp::PlayerFootstepSurface::Mud, true) == "footstep-mud02");
        FR_REQUIRE(pp::resolvePlayerFootstepSoundName(pp::PlayerFootstepSurface::Stone, false) == "footstep-stone01");
        FR_REQUIRE(pp::resolvePlayerFootstepSoundName(pp::PlayerFootstepSurface::Stone, true) == "footstep-stone02");
        FR_REQUIRE(pp::resolvePlayerFootstepSoundName(pp::PlayerFootstepSurface::Quicksand, false) == "player-in-quicksand");
        FR_REQUIRE(pp::resolvePlayerFootstepSoundName(pp::PlayerFootstepSurface::Quicksand, true) == "player-in-quicksand");

        auto flatGround = [](float, float) {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            return s;
        };

        pp::FieldSessionConfig cfg{};
        cfg.player.emitFootstepAudioCues = true;
        cfg.player.footstepStrideMeters = 1.0f;
        cfg.player.crouchFootstepStrideMultiplier = 0.5f;
        cfg.player.sprintFootstepStrideMultiplier = 2.0f;
        cfg.mission.missionId = "footstep_cues";
        cfg.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec obj{};
        obj.id = "survive";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        cfg.mission.objectives = {obj};

        pp::FieldSession session(cfg, {});
        pp::AudioCueRouter router;
        pp::FieldSessionInput in{};
        in.player.present = true;
        in.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};

        auto stepTo = [&](float z, pp::PlayerFootstepSurface surf,
                          pp::GroundStance stance = pp::GroundStance::Standing) {
            in.player.footPosition = pp::Point{0.0f, 0.0f, z};
            in.player.eyePosition = pp::Point{0.0f, 1.6f, z};
            in.player.footstepSurface = surf;
            in.player.stance = stance;
            auto res = session.step(in, 0.05f, flatGround);
            for (const auto& cue : res.audioCues) {
                (void)router.submitCue(cue);
            }
            return res;
        };

        // First pose establishes prevPose -> no footstep yet.
        const auto s0 = stepTo(0.0f, pp::PlayerFootstepSurface::Default);
        FR_REQUIRE(s0.audioCues.empty());

        // Move 1.0m on Default -> slot 0 ("footstep01").
        const auto s1 = stepTo(1.0f, pp::PlayerFootstepSurface::Default);
        FR_REQUIRE(s1.audioCues.size() == 1u);
        FR_REQUIRE(s1.audioCues[0].soundSlot == 0u);
        FR_REQUIRE(std::string_view(s1.audioCues[0].soundName) == "footstep01");

        // Move 1.0m on Water (alternate=true) -> slot 3 ("footstep-water02").
        const auto s2 = stepTo(2.0f, pp::PlayerFootstepSurface::Water);
        FR_REQUIRE(s2.audioCues.size() == 1u);
        FR_REQUIRE(s2.audioCues[0].soundSlot == 3u);
        FR_REQUIRE(std::string_view(s2.audioCues[0].soundName) == "footstep-water02");

        // Move 0.5m crouched on Mud (stride=0.5m, alternate=false) -> slot 4 ("footstep-mud01").
        const auto s3 = stepTo(2.5f, pp::PlayerFootstepSurface::Mud, pp::GroundStance::Crouching);
        FR_REQUIRE(s3.audioCues.size() == 1u);
        FR_REQUIRE(s3.audioCues[0].soundSlot == 4u);
        FR_REQUIRE(std::string_view(s3.audioCues[0].soundName) == "footstep-mud01");

        // Move 1.0m sprinting (stride=2.0m) -> no cue yet; then another 1.0m -> slot 7 ("footstep-stone02").
        const auto s4 = stepTo(3.5f, pp::PlayerFootstepSurface::Stone, pp::GroundStance::Sprinting);
        FR_REQUIRE(s4.audioCues.empty());
        const auto s5 = stepTo(4.5f, pp::PlayerFootstepSurface::Stone, pp::GroundStance::Sprinting);
        FR_REQUIRE(s5.audioCues.size() == 1u);
        FR_REQUIRE(s5.audioCues[0].soundSlot == 7u);
        FR_REQUIRE(std::string_view(s5.audioCues[0].soundName) == "footstep-stone02");

        // Large jump on Quicksand emits exactly one cue (bounded burst) with slot 8.
        const auto s6 = stepTo(20.5f, pp::PlayerFootstepSurface::Quicksand);
        FR_REQUIRE(s6.audioCues.size() == 1u);
        FR_REQUIRE(s6.audioCues[0].soundSlot == pp::kPlayerQuicksandSoundSlot);
        FR_REQUIRE(std::string_view(s6.audioCues[0].soundName) == "player-in-quicksand");

        FR_REQUIRE(router.stats().playerFootstepCues == 5u);
        FR_REQUIRE(router.stats().playerHurtCues == 0u);
        FR_REQUIRE(router.stats().playerDeathCues == 0u);
    }

    // 62) Walk-frame water/dry surface classification wired into makeFieldPlayerPose & FieldRuntime::stepWithWalkFrame.
    {
        FR_REQUIRE(pp::classifyPlayerFootstepSurface(false, 0.0f) == pp::PlayerFootstepSurface::Default);
        FR_REQUIRE(pp::classifyPlayerFootstepSurface(false, 1.5f) == pp::PlayerFootstepSurface::Default);
        FR_REQUIRE(pp::classifyPlayerFootstepSurface(true, 0.0f) == pp::PlayerFootstepSurface::Default);
        FR_REQUIRE(pp::classifyPlayerFootstepSurface(true, -0.25f) == pp::PlayerFootstepSurface::Default);
        FR_REQUIRE(pp::classifyPlayerFootstepSurface(true, std::numeric_limits<float>::quiet_NaN()) ==
                   pp::PlayerFootstepSurface::Default);
        FR_REQUIRE(pp::classifyPlayerFootstepSurface(true, 0.4f) == pp::PlayerFootstepSurface::Water);

        pp::CameraPose cam{};
        cam.eye = pp::Point{0.0f, 1.7f, 0.0f};
        cam.lookDirection = pp::Point{0.0f, 0.0f, 1.0f};
        const pp::FieldPlayerPose dryPose = pp::makeFieldPlayerPose(
            pp::Point{0.0f, 0.0f, 0.0f}, cam, pp::GroundStance::Standing, false,
            pp::Point{0.0f, 0.0f, 0.0f}, pp::classifyPlayerFootstepSurface(false, 0.0f));
        FR_REQUIRE(dryPose.footstepSurface == pp::PlayerFootstepSurface::Default);
        const pp::FieldPlayerPose wetPose = pp::makeFieldPlayerPose(
            pp::Point{0.0f, 0.0f, 0.0f}, cam, pp::GroundStance::Standing, false,
            pp::Point{0.0f, 0.0f, 0.0f}, pp::classifyPlayerFootstepSurface(true, 0.35f));
        FR_REQUIRE(wetPose.footstepSurface == pp::PlayerFootstepSurface::Water);

        const pp::ZoneMap map = buildSyntheticOutdoorZone();
        pp::WalkRuntime walkRuntime = pp::WalkRuntime::create(map);
        pp::FieldRuntimeConfig rtCfg{};
        rtCfg.session.player.emitFootstepAudioCues = true;
        rtCfg.session.player.footstepStrideMeters = 1.0f;
        rtCfg.session.mission.missionId = "footstep_walk_frame";
        rtCfg.session.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec obj{};
        obj.id = "survive";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        rtCfg.session.mission.objectives = {obj};
        rtCfg.missionOverride = rtCfg.session.mission;
        pp::FieldRuntime runtime =
            pp::FieldRuntime::create(walkRuntime, nullptr, nullptr, nullptr, rtCfg);

        pp::AudioCueRouter router;
        auto stepWalk = [&](float z, bool hasWater, float waterDepth) {
            pp::ZoneWalkFrame wf{};
            wf.walk.step.clampedDtSeconds = 0.05f;
            wf.footPosition = pp::Point{0.0f, 0.0f, z};
            wf.cameraPose.eye = pp::Point{0.0f, 1.7f, z};
            wf.cameraPose.lookDirection = pp::Point{0.0f, 0.0f, 1.0f};
            wf.hasWater = hasWater;
            wf.waterDepth = waterDepth;
            const auto tick = runtime.stepWithWalkFrame(
                wf, pp::GroundStance::Standing, walkRuntime.session().sampler(), {}, 0.05f);
            for (const auto& cue : tick.sim.audioCues) {
                (void)router.submitCue(cue);
            }
            return tick;
        };

        // Initial pose establishes prevPose -> no cue.
        FR_REQUIRE(stepWalk(0.0f, false, 0.0f).sim.audioCues.empty());

        // Dry travel 1.0m -> slot 0 ("footstep01").
        const auto dryTick = stepWalk(1.0f, false, 0.0f);
        FR_REQUIRE(dryTick.sim.audioCues.size() == 1u);
        FR_REQUIRE(dryTick.sim.audioCues[0].soundSlot == 0u);
        FR_REQUIRE(std::string_view(dryTick.sim.audioCues[0].soundName) == "footstep01");

        // Wet travel 1.0m (alternate=true) -> slot 3 ("footstep-water02").
        const auto wetTick = stepWalk(2.0f, true, 0.25f);
        FR_REQUIRE(wetTick.sim.audioCues.size() == 1u);
        FR_REQUIRE(wetTick.sim.audioCues[0].soundSlot == 3u);
        FR_REQUIRE(std::string_view(wetTick.sim.audioCues[0].soundName) == "footstep-water02");
        FR_REQUIRE(router.stats().playerFootstepCues == 2u);
    }

    // 63) FieldBridge opt-in audio distance cull config & stats (exe 0x004C59C0 / 0x004C5A0C > 400.0f).
    {
        const pp::ZoneMap map = buildSyntheticOutdoorZone();
        pp::WalkRuntime walk = pp::WalkRuntime::create(map);
        const pp::ActorPlaybackScene emptyPlayback{};
        const pp::HuntSpawnResult emptyHunt{};

        pp::FieldBridgeConfig defaultCfg{};
        defaultCfg.enableReticle = false;
        FR_REQUIRE(!defaultCfg.enableAudioDistanceCull);
        pp::FieldBridge defaultBridge = pp::FieldBridge::create(
            walk, emptyPlayback, emptyHunt, nullptr, nullptr, defaultCfg);
        FR_REQUIRE(!defaultBridge.audioDistanceCullEnabled());
        FR_REQUIRE(!defaultBridge.audioRouter().distanceCullEnabled());
        FR_REQUIRE(defaultBridge.stats().audioCuesCulledByDistance == 0u);

        defaultBridge.setAudioDistanceCullEnabled(true);
        FR_REQUIRE(defaultBridge.config().enableAudioDistanceCull);
        FR_REQUIRE(defaultBridge.audioDistanceCullEnabled());
        FR_REQUIRE(defaultBridge.audioRouter().distanceCullEnabled());

        pp::FieldBridgeConfig cullCfg{};
        cullCfg.enableReticle = false;
        cullCfg.enableAudioDistanceCull = true;
        pp::FieldBridge cullBridge = pp::FieldBridge::create(
            walk, emptyPlayback, emptyHunt, nullptr, nullptr, cullCfg);
        FR_REQUIRE(cullBridge.audioDistanceCullEnabled());
        FR_REQUIRE(cullBridge.audioRouter().distanceCullEnabled());

        // Toggle back off cleanly.
        cullBridge.setAudioDistanceCullEnabled(false);
        FR_REQUIRE(!cullBridge.config().enableAudioDistanceCull);
        FR_REQUIRE(!cullBridge.audioDistanceCullEnabled());
    }

    // 64) FieldBridge opt-in footstep audio cues config and logSummary counters.
    {
        const pp::ZoneMap map = buildSyntheticOutdoorZone();
        pp::WalkRuntime walk = pp::WalkRuntime::create(map);
        const pp::ActorPlaybackScene emptyPlayback{};
        const pp::HuntSpawnResult emptyHunt{};

        pp::FieldBridgeConfig defaultCfg{};
        defaultCfg.enableReticle = false;
        FR_REQUIRE(!defaultCfg.enableFootstepAudioCues);
        pp::FieldBridge defaultBridge = pp::FieldBridge::create(
            walk, emptyPlayback, emptyHunt, nullptr, nullptr, defaultCfg);
        FR_REQUIRE(!defaultBridge.footstepAudioCuesEnabled());
        FR_REQUIRE(!defaultBridge.runtime().session().config().player.emitFootstepAudioCues);
        FR_REQUIRE(defaultBridge.stats().audioPlayerFootstepCues == 0u);

        pp::FieldBridgeConfig topLevelCfg{};
        topLevelCfg.enableReticle = false;
        topLevelCfg.enableFootstepAudioCues = true;
        pp::FieldBridge topLevelBridge = pp::FieldBridge::create(
            walk, emptyPlayback, emptyHunt, nullptr, nullptr, topLevelCfg);
        FR_REQUIRE(topLevelBridge.footstepAudioCuesEnabled());
        FR_REQUIRE(topLevelBridge.config().enableFootstepAudioCues);
        FR_REQUIRE(topLevelBridge.runtime().session().config().player.emitFootstepAudioCues);

        pp::FieldBridgeConfig nestedCfg{};
        nestedCfg.enableReticle = false;
        nestedCfg.runtime.session.player.emitFootstepAudioCues = true;
        pp::FieldBridge nestedBridge = pp::FieldBridge::create(
            walk, emptyPlayback, emptyHunt, nullptr, nullptr, nestedCfg);
        FR_REQUIRE(nestedBridge.footstepAudioCuesEnabled());
        FR_REQUIRE(nestedBridge.config().enableFootstepAudioCues);

        std::ostringstream summaryOut;
        defaultBridge.logSummary(summaryOut, "unit_test");
        const std::string summary = summaryOut.str();
        FR_REQUIRE(summary.find("audio_footstep_cues=0") != std::string::npos);
        FR_REQUIRE(summary.find("audio_culled_by_distance=0") != std::string::npos);
    }

    // 65) Symmetric audio policy mutators and logSummary enabled flags.
    {
        const pp::ZoneMap map = buildSyntheticOutdoorZone();
        pp::WalkRuntime walk = pp::WalkRuntime::create(map);
        const pp::ActorPlaybackScene emptyPlayback{};
        const pp::HuntSpawnResult emptyHunt{};

        pp::FieldBridgeConfig cfg{};
        cfg.enableReticle = false;
        pp::FieldBridge bridge = pp::FieldBridge::create(
            walk, emptyPlayback, emptyHunt, nullptr, nullptr, cfg);
        FR_REQUIRE(!bridge.audioDistanceCullEnabled());
        FR_REQUIRE(!bridge.footstepAudioCuesEnabled());

        {
            std::ostringstream summaryOut;
            bridge.logSummary(summaryOut, "unit_off");
            const std::string summary = summaryOut.str();
            FR_REQUIRE(summary.find("audio_cull_enabled=0") != std::string::npos);
            FR_REQUIRE(summary.find("audio_footsteps_enabled=0") != std::string::npos);
        }

        bridge.setAudioDistanceCullEnabled(true);
        bridge.setFootstepAudioCuesEnabled(true);
        FR_REQUIRE(bridge.audioDistanceCullEnabled());
        FR_REQUIRE(bridge.footstepAudioCuesEnabled());
        FR_REQUIRE(bridge.config().enableFootstepAudioCues);
        FR_REQUIRE(bridge.config().runtime.session.player.emitFootstepAudioCues);
        FR_REQUIRE(bridge.runtime().session().config().player.emitFootstepAudioCues);

        {
            std::ostringstream summaryOut;
            bridge.logSummary(summaryOut, "unit_on");
            const std::string summary = summaryOut.str();
            FR_REQUIRE(summary.find("audio_cull_enabled=1") != std::string::npos);
            FR_REQUIRE(summary.find("audio_footsteps_enabled=1") != std::string::npos);
        }

        bridge.setFootstepAudioCuesEnabled(false);
        bridge.setAudioDistanceCullEnabled(false);
        FR_REQUIRE(!bridge.footstepAudioCuesEnabled());
        FR_REQUIRE(!bridge.config().enableFootstepAudioCues);
        FR_REQUIRE(!bridge.runtime().session().config().player.emitFootstepAudioCues);
        FR_REQUIRE(!bridge.audioDistanceCullEnabled());
    }

    // 66) DirectSound3D caps / mute-at-maxDistance and dinosaur FootSound cap constants.
    {
        FR_REQUIRE(pp::kOriginalSound3DBufferCaps == 0x000200b2u);
        FR_REQUIRE((pp::kOriginalSound3DBufferCaps & 0x00020000u) != 0u); // DSBCAPS_MUTE3DATMAXDISTANCE
        FR_REQUIRE(pp::kOriginalSoundMaxDinoFootSounds == 4u);            // 0x0044A4B6

        const pp::AudioListenerState listener = pp::AudioListenerState::fromYaw(pp::Point{0.f, 0.f, 0.f}, 0.f);
        pp::AudioSpatialParams params{};
        params.minDistance = 8.f;
        params.maxDistance = 240.f;
        params.rolloffFactor = 1.f;
        const pp::AudioSpatialGain atMax =
            pp::computeAudioSpatialGain(pp::Point{0.f, 0.f, 240.f}, listener, params, true);
        const pp::AudioSpatialGain beyondMax =
            pp::computeAudioSpatialGain(pp::Point{0.f, 0.f, 300.f}, listener, params, true);
        FR_REQUIRE(atMax.gain == 0.f);
        FR_REQUIRE(beyondMax.gain == 0.f);
    }

    // 67) Default AudioSpatialParams::maxDistance aligned with kSoundCullDistance (400.0f,
    //     0x004C5A0C), AudioCueRouter::computeVoiceSpatialGain, and FootSound cap helper (0x0044A4B6).
    {
        const pp::AudioSpatialParams defParams{};
        FR_REQUIRE(defParams.minDistance == pp::kOriginalSound3DMinDistance);
        FR_REQUIRE(defParams.minDistance == 1.0f);
        FR_REQUIRE(defParams.rolloffFactor == pp::kOriginalSound3DRolloffFactor);
        FR_REQUIRE(defParams.rolloffFactor == 1.0f);
        FR_REQUIRE(pp::kOriginalSound3DMaxDistance == 1.0e9f);
        FR_REQUIRE(pp::kOriginalSound3DConeAngleDeg == 360);
        FR_REQUIRE(defParams.maxDistance == pp::kSoundCullDistance);
        FR_REQUIRE(defParams.maxDistance == 400.0f);

        const pp::AudioListenerState listener =
            pp::AudioListenerState::fromYaw(pp::Point{0.0f, 0.0f, 0.0f}, 0.0f);
        const pp::AudioSpatialGain insideCull =
            pp::computeAudioSpatialGain(pp::Point{0.0f, 0.0f, 300.0f}, listener, defParams, true);
        const pp::AudioSpatialGain atCull =
            pp::computeAudioSpatialGain(pp::Point{0.0f, 0.0f, 400.0f}, listener, defParams, true);
        FR_REQUIRE(insideCull.gain > 0.0f);
        FR_REQUIRE(!pp::shouldCullSoundByDistance(300.0f));
        FR_REQUIRE(atCull.gain == 0.0f);
        FR_REQUIRE(pp::shouldCullSoundByDistance(400.01f));

        pp::AudioCueRouter router;
        router.setListenerState(listener);
        pp::AudioVoiceHandle playerVoice{};
        playerVoice.soundGroup = "PlayerSounds";
        playerVoice.position = pp::Point{500.0f, 0.0f, 0.0f};
        const pp::AudioSpatialGain playerGain = router.computeVoiceSpatialGain(playerVoice);
        FR_REQUIRE(playerGain.gain == 1.0f);
        FR_REQUIRE(playerGain.pan == 0.0f);

        pp::AudioVoiceHandle dinoVoice{};
        dinoVoice.soundGroup = "Dinosaur";
        dinoVoice.position = pp::Point{300.0f, 0.0f, 0.0f};
        const pp::AudioSpatialGain dinoGain = router.computeVoiceSpatialGain(dinoVoice);
        FR_REQUIRE(dinoGain.gain > 0.0f);
        FR_REQUIRE(std::fabs(dinoGain.pan - 1.0f) < 1e-5f);

        static_assert(pp::clampDinoFootSoundCount(0u) == 0u);
        static_assert(pp::clampDinoFootSoundCount(3u) == 3u);
        static_assert(pp::clampDinoFootSoundCount(4u) == 4u);
        static_assert(pp::clampDinoFootSoundCount(9u) == 4u);
    }

    // 68. SSound 3D distance helper (0x004C4AA9) & dinosaur FootSound collector cap (0x0044A4B6).
    {
        const pp::Point origin{0.0f, 0.0f, 0.0f};
        FR_REQUIRE(pp::computeAudioDistance(origin, origin) == 0.0f);
        FR_REQUIRE(std::fabs(pp::computeAudioDistance(pp::Point{3.0f, 4.0f, 0.0f}, origin) - 5.0f) < 1e-5f);
        const float nan = std::numeric_limits<float>::quiet_NaN();
        FR_REQUIRE(pp::computeAudioDistance(pp::Point{nan, 0.0f, 0.0f}, origin) == pp::kSoundDistanceFallback);

        const pp::AudioListenerState listener = pp::AudioListenerState::fromYaw(origin, 0.0f);
        const pp::AudioSpatialGain nanGain =
            pp::computeAudioSpatialGain(pp::Point{nan, 0.0f, 0.0f}, listener, pp::AudioSpatialParams{}, true);
        FR_REQUIRE(nanGain.gain == 0.0f);
        FR_REQUIRE(nanGain.distance == pp::kSoundDistanceFallback);

        std::vector<pp::SoundReference> refs;
        auto addRef = [&](const char* obj, const char* key, pp::SoundKeyFamily fam) {
            pp::SoundReference r{};
            r.object = obj;
            r.key = key;
            r.family = fam;
            refs.push_back(std::move(r));
        };
        addRef("Raptor", "FootSound04", pp::SoundKeyFamily::FootSound);
        addRef("Raptor", "FootSound02", pp::SoundKeyFamily::FootSound);
        addRef("raptor", "FootSound00", pp::SoundKeyFamily::FootSound);
        addRef("Raptor", "FootSound05", pp::SoundKeyFamily::FootSound);
        addRef("Raptor", "FootSound01", pp::SoundKeyFamily::FootSound);
        addRef("Raptor", "FootSound03", pp::SoundKeyFamily::FootSound);
        addRef("Raptor", "Sound00", pp::SoundKeyFamily::Sound);
        addRef("TRex", "FootSound00", pp::SoundKeyFamily::FootSound);

        const std::vector<pp::SoundReference> capped =
            pp::collectDinoFootSoundReferences(refs, "RAPTOR");
        FR_REQUIRE(capped.size() == pp::kOriginalSoundMaxDinoFootSounds);
        FR_REQUIRE(capped[0].key == "FootSound00");
        FR_REQUIRE(capped[1].key == "FootSound01");
        FR_REQUIRE(capped[2].key == "FootSound02");
        FR_REQUIRE(capped[3].key == "FootSound03");
    }

    // 69. Dinosaurs.sss FootSound00..03 (capped at 4, exe 0x0044A4B6) & SplashSound00..01
    //     parsing + transfer into WildlifeSpeciesTuning.
    {
        const std::string_view kSoundDinoSss = R"(
OBJECT Dinosaur
{
    set FootSound00 "As-footstep-small01"
    set FootSound01 "As-footstep-small02"
    set SplashSound00 "As-footstep-small-water01"
    set SplashSound01 "As-footstep-small-water02"
}
OBJECT Triceratops:Dinosaur
{
    set FootSound00 "As-footstep-big01"
    set FootSound01 "As-footstep-big02"
    set FootSound02 "As-footstep-big03"
    set FootSound03 "As-footstep-big04"
    set FootSound04 "As-footstep-ignored05"
    set SplashSound00 "As-footstep-big-water01"
    set SplashSound01 "As-footstep-big-water02"
}
OBJECT Quetzalcoatlus:Dinosaur
{
    set FootSound00 "none"
    set FootSound01 "none"
    set SplashSound00 "none"
    set SplashSound01 "none"
}
)";
        const pp::DinosaurScript parsed = pp::parseDinosaurScript(kSoundDinoSss);
        const pp::DinosaurSpec* trike = parsed.findByName("Triceratops");
        const pp::DinosaurSpec* quetz = parsed.findByName("Quetzalcoatlus");
        FR_REQUIRE(trike != nullptr && quetz != nullptr);

        const std::vector<std::string> trikeFeet = trike->resolveFootSounds();
        FR_REQUIRE(trikeFeet.size() == pp::kOriginalSoundMaxDinoFootSounds);
        FR_REQUIRE(trikeFeet[0] == "As-footstep-big01");
        FR_REQUIRE(trikeFeet[3] == "As-footstep-big04");
        const std::vector<std::string> trikeSplash = trike->resolveSplashSounds();
        FR_REQUIRE(trikeSplash.size() == 2u);
        FR_REQUIRE(trikeSplash[0] == "As-footstep-big-water01");
        FR_REQUIRE(trikeSplash[1] == "As-footstep-big-water02");

        FR_REQUIRE(quetz->resolveFootSounds().empty());
        FR_REQUIRE(quetz->resolveSplashSounds().empty());

        pp::HuntDinosaurSpawn spawn{};
        spawn.species = pp::DinosaurSpecies::Triceratops;
        spawn.speciesName = "Triceratops";
        const pp::WildlifeSpeciesTuning tuning =
            pp::makeDefaultSpeciesTuning(spawn, trike, nullptr, 12);
        FR_REQUIRE(tuning.footSounds.size() == pp::kOriginalSoundMaxDinoFootSounds);
        FR_REQUIRE(tuning.footSounds[0] == "As-footstep-big01");
        FR_REQUIRE(tuning.splashSounds.size() == 2u);
        FR_REQUIRE(tuning.splashSounds[1] == "As-footstep-big-water02");

        const pp::WildlifeSpeciesTuning silentTuning =
            pp::makeDefaultSpeciesTuning(spawn, quetz, nullptr, 12);
        FR_REQUIRE(silentTuning.footSounds.empty());
        FR_REQUIRE(silentTuning.splashSounds.empty());
    }

    // 70. Opt-in dinosaur footstep/splash cue emission from moving wildlife agents into
    //     FieldSession::audioCues and AudioCueRouter (respecting water surface and 400.0f cull).
    {
        auto makeFlatGround = [](bool hasWater, float waterDepth) {
            return [hasWater, waterDepth](float /*x*/, float /*z*/) {
                pp::GroundSample gs{};
                gs.valid = true;
                gs.groundY = 0.0f;
                gs.hasNormal = true;
                gs.normal = pp::Point{0.0f, 1.0f, 0.0f};
                gs.hasWater = hasWater;
                gs.waterY = waterDepth;
                return gs;
            };
        };

        pp::WildlifeSpeciesTuning dinoSpecies{};
        dinoSpecies.footSounds = {"As-footstep-big01", "As-footstep-big02"};
        dinoSpecies.splashSounds = {"As-footstep-big-water01", "As-footstep-big-water02"};
        dinoSpecies.emitFootstepAudioCues = true;
        dinoSpecies.footstepStrideMeters = 0.9f;
        dinoSpecies.idleMinSeconds = 0.0f;
        dinoSpecies.idleMaxSeconds = 0.0f;
        dinoSpecies.wanderSpeed = 4.0f;
        dinoSpecies.fleeSpeed = 4.0f;
        dinoSpecies.wanderMinSeconds = 5.0f;
        dinoSpecies.wanderMaxSeconds = 5.0f;
        dinoSpecies.maxWaterDepth = 10.0f;

        pp::WildlifeMissionTuning mission{};
        mission.maxDtSeconds = 0.25f;

        pp::FieldSessionConfig cfg{};
        cfg.wildlife = mission;
        cfg.player.invulnerable = true;
        cfg.freezeSimulationOnMissionEnd = false;

        pp::FieldAnimalSpawn spawn{};
        spawn.actorId = 42u;
        spawn.position = pp::Point{0.0f, 0.0f, 10.0f};
        spawn.species = dinoSpecies;

        pp::FieldSessionInput tick{};
        tick.player.present = false;
        const auto dryGround = makeFlatGround(false, 0.0f);

        auto stepUntilCue = [&](pp::FieldSession& session, const auto& ground) {
            std::vector<pp::FieldAudioCueEvent> cues;
            for (int step = 0; step < 12 && cues.empty(); ++step) {
                const auto res = session.step(tick, 0.25f, ground);
                for (const auto& c : res.audioCues) {
                    cues.push_back(c);
                }
            }
            return cues;
        };

        // Dry ground: emits DinoFootSounds cycling 0 -> 1.
        pp::FieldSession drySession(cfg);
        FR_REQUIRE(drySession.addAnimal(spawn) == 42u);
        const auto dryCues1 = stepUntilCue(drySession, dryGround);
        FR_REQUIRE(dryCues1.size() == 1u);
        FR_REQUIRE(dryCues1[0].actorId == 42u);
        FR_REQUIRE(std::string(dryCues1[0].soundGroup) == pp::kDinosaurFootSoundGroup);
        FR_REQUIRE(std::string(dryCues1[0].soundName) == "As-footstep-big01");
        FR_REQUIRE(dryCues1[0].soundSlot == 0u);

        const auto dryCues2 = stepUntilCue(drySession, dryGround);
        FR_REQUIRE(dryCues2.size() == 1u);
        FR_REQUIRE(std::string(dryCues2[0].soundGroup) == pp::kDinosaurFootSoundGroup);
        FR_REQUIRE(std::string(dryCues2[0].soundName) == "As-footstep-big02");
        FR_REQUIRE(dryCues2[0].soundSlot == 1u);

        // Route near dry footstep cue through AudioCueRouter with distance culling enabled.
        pp::AudioCueRouter router{};
        router.setDistanceCullEnabled(true);
        router.setListenerState(pp::AudioListenerState::fromYaw(pp::Point{0.0f, 0.0f, 0.0f}, 0.0f));
        const auto nearRec = router.submitCue(dryCues1[0]);
        FR_REQUIRE(!nearRec.culledByDistance);
        FR_REQUIRE(nearRec.voiceId != 0u);
        FR_REQUIRE(router.stats().dinosaurFootstepCues == 1u);
        FR_REQUIRE(router.stats().cuesCulledByDistance == 0u);

        // Same cue beyond 400.0f cull distance is culled.
        pp::FieldAudioCueEvent farCue = dryCues1[0];
        farCue.position = pp::Point{0.0f, 0.0f, pp::kSoundCullDistance + 10.0f};
        const auto farRec = router.submitCue(farCue);
        FR_REQUIRE(farRec.culledByDistance);
        FR_REQUIRE(farRec.voiceId == 0u);
        FR_REQUIRE(router.stats().dinosaurFootstepCues == 2u);
        FR_REQUIRE(router.stats().cuesCulledByDistance == 1u);

        // Water ground: emits DinoSplashSounds.
        pp::FieldSession wetSession(cfg);
        FR_REQUIRE(wetSession.addAnimal(spawn) == 42u);
        const auto wetCues = stepUntilCue(wetSession, makeFlatGround(true, 0.5f));
        FR_REQUIRE(wetCues.size() == 1u);
        FR_REQUIRE(std::string(wetCues[0].soundGroup) == pp::kDinosaurSplashSoundGroup);
        FR_REQUIRE(std::string(wetCues[0].soundName) == "As-footstep-big-water01");

        // Water ground with empty splashSounds falls back to footSounds.
        pp::FieldSession fallbackSession(cfg);
        pp::FieldAnimalSpawn fbSpawn = spawn;
        fbSpawn.species.splashSounds.clear();
        FR_REQUIRE(fallbackSession.addAnimal(fbSpawn) == 42u);
        const auto fbCues = stepUntilCue(fallbackSession, makeFlatGround(true, 0.5f));
        FR_REQUIRE(fbCues.size() == 1u);
        FR_REQUIRE(std::string(fbCues[0].soundGroup) == pp::kDinosaurFootSoundGroup);
        FR_REQUIRE(std::string(fbCues[0].soundName) == "As-footstep-big01");

        // Silent species (empty footSounds & splashSounds) emits zero cues.
        pp::FieldSession silentSession(cfg);
        pp::FieldAnimalSpawn silentSpawn = spawn;
        silentSpawn.species.footSounds.clear();
        silentSpawn.species.splashSounds.clear();
        FR_REQUIRE(silentSession.addAnimal(silentSpawn) == 42u);
        const auto silentCues = stepUntilCue(silentSession, dryGround);
        FR_REQUIRE(silentCues.empty());
    }

    // 71) FieldBridge opt-in wildlife footstep audio cue wiring and summary counters.
    {
        const pp::ZoneMap map = buildSyntheticOutdoorZone();
        pp::WalkRuntime walk = pp::WalkRuntime::create(map);
        const pp::ActorPlaybackScene emptyPlayback{};
        const pp::HuntSpawnResult emptyHunt{};

        pp::FieldBridgeConfig defaultCfg{};
        defaultCfg.enableReticle = false;
        pp::FieldBridge defaultBridge = pp::FieldBridge::create(
            walk, emptyPlayback, emptyHunt, nullptr, nullptr, defaultCfg);
        FR_REQUIRE(!defaultBridge.wildlifeFootstepAudioCuesEnabled());
        FR_REQUIRE(!defaultBridge.runtime().session().emitWildlifeFootstepAudioCues());
        FR_REQUIRE(defaultBridge.stats().audioDinosaurFootstepCues == 0u);

        {
            std::ostringstream summaryOut;
            defaultBridge.logSummary(summaryOut, "dino_off");
            const std::string summary = summaryOut.str();
            FR_REQUIRE(summary.find("audio_dino_footstep_cues=0") != std::string::npos);
        }

        // Top-level enableFootstepAudioCues enables both player and wildlife footsteps.
        pp::FieldBridgeConfig enabledCfg{};
        enabledCfg.enableReticle = false;
        enabledCfg.enableFootstepAudioCues = true;
        pp::FieldBridge enabledBridge = pp::FieldBridge::create(
            walk, emptyPlayback, emptyHunt, nullptr, nullptr, enabledCfg);
        FR_REQUIRE(enabledBridge.footstepAudioCuesEnabled());
        FR_REQUIRE(enabledBridge.wildlifeFootstepAudioCuesEnabled());
        FR_REQUIRE(enabledBridge.config().runtime.session.emitWildlifeFootstepAudioCues);
        FR_REQUIRE(enabledBridge.config().runtime.speciesTuning.emitFootstepAudioCues);

        // Dynamic toggle updates both player and wildlife flags on FieldBridge/FieldRuntime/FieldSession.
        defaultBridge.setFootstepAudioCuesEnabled(true);
        FR_REQUIRE(defaultBridge.wildlifeFootstepAudioCuesEnabled());
        FR_REQUIRE(defaultBridge.runtime().session().emitWildlifeFootstepAudioCues());
        defaultBridge.setWildlifeFootstepAudioCuesEnabled(false);
        FR_REQUIRE(!defaultBridge.wildlifeFootstepAudioCuesEnabled());
        FR_REQUIRE(defaultBridge.footstepAudioCuesEnabled());
        defaultBridge.setFootstepAudioCuesEnabled(false);
        FR_REQUIRE(!defaultBridge.footstepAudioCuesEnabled());
        FR_REQUIRE(!defaultBridge.wildlifeFootstepAudioCuesEnabled());
    }

    // 72) Original binary SDinosaur group name & SplashSound collector/cap.
    {
        FR_REQUIRE(std::string_view(pp::kOriginalSoundGroupDinosaur) == "Dinosaur");
        FR_REQUIRE(pp::kOriginalSoundMaxDinoSplashSounds == 2u);
        FR_REQUIRE(pp::clampDinoSplashSoundCount(0u) == 0u);
        FR_REQUIRE(pp::clampDinoSplashSoundCount(1u) == 1u);
        FR_REQUIRE(pp::clampDinoSplashSoundCount(2u) == 2u);
        FR_REQUIRE(pp::clampDinoSplashSoundCount(5u) == 2u);

        auto makeRef = [](const char* obj, const char* key, pp::SoundKeyFamily fam, const char* val) {
            pp::SoundReference r{};
            r.object = obj;
            r.key = key;
            r.family = fam;
            r.rawValue = val;
            return r;
        };
        const std::vector<pp::SoundReference> refs = {
            makeRef("Triceratops", "SplashSound02", pp::SoundKeyFamily::SplashSound, "splash2"),
            makeRef("Raptor", "SplashSound00", pp::SoundKeyFamily::SplashSound, "raptor_splash"),
            makeRef("triceratops", "SplashSound01", pp::SoundKeyFamily::SplashSound, "splash1"),
            makeRef("Triceratops", "FootSound00", pp::SoundKeyFamily::FootSound, "foot0"),
            makeRef("Triceratops", "SplashSound00", pp::SoundKeyFamily::SplashSound, "splash0"),
            makeRef("TRICERATOPS", "SplashSound03", pp::SoundKeyFamily::SplashSound, "splash3"),
        };
        const auto splashes = pp::collectDinoSplashSoundReferences(refs, "Triceratops");
        FR_REQUIRE(splashes.size() == 2u);
        FR_REQUIRE(splashes[0].key == "SplashSound00" && splashes[0].rawValue == "splash0");
        FR_REQUIRE(splashes[1].key == "SplashSound01" && splashes[1].rawValue == "splash1");
        FR_REQUIRE(pp::collectDinoSplashSoundReferences(refs, "Quetzalcoatlus").empty());
    }

    // 73. SPlayer::vtable[22] night-vision hour window and mode transition (0x004B4580..0x004B488E).
    {
        FR_REQUIRE(std::string_view(pp::kNightVisionBinocsItemName) == "NightVisionBinocs");
        FR_REQUIRE_NEAR(pp::kNightVisionHourEndExclusive, 5.0f, 1e-6f);
        FR_REQUIRE_NEAR(pp::kNightVisionHourStartExclusive, 18.0f, 1e-6f);
        FR_REQUIRE(pp::kPlayerOpticsModeOff == 0u);
        FR_REQUIRE(pp::kPlayerOpticsModeNightVision == 2u);

        // Exclusive boundary checks: hour < 5.0 || hour > 18.0.
        FR_REQUIRE(pp::isNightVisionHour(0.0f));
        FR_REQUIRE(pp::isNightVisionHour(4.99f));
        FR_REQUIRE(!pp::isNightVisionHour(5.0f));
        FR_REQUIRE(!pp::isNightVisionHour(12.0f));
        FR_REQUIRE(!pp::isNightVisionHour(18.0f));
        FR_REQUIRE(pp::isNightVisionHour(18.01f));
        FR_REQUIRE(pp::isNightVisionHour(23.0f));
        FR_REQUIRE(!pp::isNightVisionHour(std::numeric_limits<float>::quiet_NaN()));

        // Mode activation gate: night hour && optics active && mode currently Off (0).
        FR_REQUIRE(pp::shouldActivateNightVisionMode(4.0f, true, pp::kPlayerOpticsModeOff));
        FR_REQUIRE(pp::shouldActivateNightVisionMode(19.0f, true, pp::kPlayerOpticsModeOff));
        FR_REQUIRE(!pp::shouldActivateNightVisionMode(12.0f, true, pp::kPlayerOpticsModeOff));
        FR_REQUIRE(!pp::shouldActivateNightVisionMode(19.0f, false, pp::kPlayerOpticsModeOff));
        FR_REQUIRE(!pp::shouldActivateNightVisionMode(19.0f, true, pp::kPlayerOpticsModeNightVision));

        // SDENightVision ctor (0x00442860..0x0044291C), vtable[13] (0x0044291D..0x004429DD)
        // & vtable[18] (0x004429DE..0x00442A57).
        pp::NightVisionItemState nvItem{};
        FR_REQUIRE(!nvItem.active);
        FR_REQUIRE(nvItem.effectHandle == pp::kInvalidNightVisionEffectHandle);
        FR_REQUIRE(!pp::deactivateNightVisionItem(nvItem)); // inactive -> no vtable[136] call
        FR_REQUIRE(!nvItem.active);

        const auto nvOn = pp::toggleNightVisionItem(nvItem, 42); // inactive -> vtable[135], stores handle 42
        FR_REQUIRE(nvOn.action == pp::NightVisionToggleAction::ActivateVtable135);
        FR_REQUIRE(nvOn.effectHandle == 42);
        FR_REQUIRE(nvItem.active);
        FR_REQUIRE(nvItem.effectHandle == 42);

        const auto nvOff = pp::toggleNightVisionItem(nvItem, 99); // active -> vtable[136](42), ignores newHandle
        FR_REQUIRE(nvOff.action == pp::NightVisionToggleAction::DeactivateVtable136);
        FR_REQUIRE(nvOff.effectHandle == 42);
        FR_REQUIRE(!nvItem.active);
        FR_REQUIRE(nvItem.effectHandle == 42);

        const auto nvOn2 = pp::toggleNightVisionItem(nvItem, 7); // inactive -> vtable[135], stores handle 7
        FR_REQUIRE(nvOn2.action == pp::NightVisionToggleAction::ActivateVtable135);
        FR_REQUIRE(nvOn2.effectHandle == 7);
        FR_REQUIRE(nvItem.active);
        FR_REQUIRE(nvItem.effectHandle == 7);

        FR_REQUIRE(pp::deactivateNightVisionItem(nvItem));  // active -> calls vtable[136](7) and clears active
        FR_REQUIRE(!nvItem.active);
        FR_REQUIRE(nvItem.effectHandle == 7);               // vtable[18] leaves [this+0x198] unchanged
        FR_REQUIRE(!pp::deactivateNightVisionItem(nvItem)); // idempotent once cleared
    }

    // 74. FieldSession, FieldRuntime & FieldBridge night-vision optics mode wiring.
    {
        pp::FieldSessionConfig sc{};
        sc.timeOfDayHour = 20.0f;
        sc.hasNightVisionBinocs = false;
        pp::FieldSession session(sc);
        FR_REQUIRE(session.opticsVisionMode() == pp::kPlayerOpticsModeOff);
        FR_REQUIRE(!session.isNightVisionActive());

        // Without NightVisionBinocs owned, activating binoculars keeps mode Off.
        session.setCrosshairAttachments(true, false);
        FR_REQUIRE(session.opticsVisionMode() == pp::kPlayerOpticsModeOff);
        FR_REQUIRE(!session.isNightVisionActive());

        // Owning NightVisionBinocs during night hour (20.0f > 18.0f) with binoculars active toggles mode 2.
        session.setHasNightVisionBinocs(true);
        FR_REQUIRE(session.opticsVisionMode() == pp::kPlayerOpticsModeNightVision);
        FR_REQUIRE(session.isNightVisionActive());

        // Step propagates opticsVisionMode and nightVisionActive into FieldSessionStepResult.
        auto flatGround = [](float, float) {
            pp::GroundSample gs{};
            gs.valid = true;
            gs.groundY = 0.0f;
            gs.hasWater = false;
            return gs;
        };
        pp::FieldSessionInput in{};
        in.player.present = true;
        auto stepOut = session.step(in, 0.016f, flatGround);
        FR_REQUIRE(stepOut.opticsVisionMode == pp::kPlayerOpticsModeNightVision);
        FR_REQUIRE(stepOut.nightVisionActive);

        // Switching to daytime hour (12.0f) turns night vision off.
        session.setTimeOfDayHour(12.0f);
        FR_REQUIRE(session.opticsVisionMode() == pp::kPlayerOpticsModeOff);
        FR_REQUIRE(!session.isNightVisionActive());
        stepOut = session.step(in, 0.016f, flatGround);
        FR_REQUIRE(stepOut.opticsVisionMode == pp::kPlayerOpticsModeOff);
        FR_REQUIRE(!stepOut.nightVisionActive);

        // Switching to early-morning night hour (4.0f < 5.0f) re-activates mode 2.
        session.setTimeOfDayHour(4.0f);
        FR_REQUIRE(session.opticsVisionMode() == pp::kPlayerOpticsModeNightVision);
        FR_REQUIRE(session.isNightVisionActive());

        // Turning off binoculars disables night vision.
        session.setCrosshairAttachments(false, false);
        FR_REQUIRE(session.opticsVisionMode() == pp::kPlayerOpticsModeOff);
        FR_REQUIRE(!session.isNightVisionActive());

        // SDENightVision item state wired into FieldSession (0x00442860..0x00442A57).
        FR_REQUIRE(!session.nightVisionItemState().active);
        FR_REQUIRE(session.nightVisionItemState().effectHandle ==
                   pp::kInvalidNightVisionEffectHandle);
        FR_REQUIRE(!session.deactivateNightVisionItemState());

        const auto sessionNvOn = session.toggleNightVisionItemState(17);
        FR_REQUIRE(sessionNvOn.action == pp::NightVisionToggleAction::ActivateVtable135);
        FR_REQUIRE(sessionNvOn.effectHandle == 17);
        FR_REQUIRE(session.nightVisionItemState().active);
        FR_REQUIRE(session.nightVisionItemState().effectHandle == 17);
        FR_REQUIRE(session.isNightVisionActive());
        stepOut = session.step(in, 0.016f, flatGround);
        FR_REQUIRE(stepOut.nightVisionActive);

        FR_REQUIRE(session.deactivateNightVisionItemState());
        FR_REQUIRE(!session.nightVisionItemState().active);
        FR_REQUIRE(session.nightVisionItemState().effectHandle == 17);
        FR_REQUIRE(!session.isNightVisionActive());
        FR_REQUIRE(!session.deactivateNightVisionItemState());

        const auto sessionNvOn2 = session.toggleNightVisionItemState(23);
        FR_REQUIRE(sessionNvOn2.action == pp::NightVisionToggleAction::ActivateVtable135);
        FR_REQUIRE(sessionNvOn2.effectHandle == 23);
        session.reset();
        FR_REQUIRE(!session.nightVisionItemState().active);
        FR_REQUIRE(session.nightVisionItemState().effectHandle ==
                   pp::kInvalidNightVisionEffectHandle);

        // Reset restores initial opticsVisionMode == Off.
        session.setCrosshairAttachments(true, false);
        FR_REQUIRE(session.isNightVisionActive());
        session.reset();
        FR_REQUIRE(session.opticsVisionMode() == pp::kPlayerOpticsModeOff);
        FR_REQUIRE(!session.isNightVisionActive());

        // FieldRuntime propagates todHour into session.timeOfDayHour(), and FieldBridge logs it.
        const pp::ZoneMap map = buildSyntheticOutdoorZone();
        pp::WalkRuntime walkRuntime = pp::WalkRuntime::create(map);
        const pp::ActorPlaybackScene emptyPlayback{};
        const pp::HuntSpawnResult emptyHunt{};
        pp::FieldBridgeConfig bCfg{};
        bCfg.enableReticle = false;
        bCfg.runtime.timeOfDayHourOverride = 21;
        pp::FieldBridge bridge = pp::FieldBridge::create(
            walkRuntime, emptyPlayback, emptyHunt, nullptr, nullptr, bCfg);
        FR_REQUIRE_NEAR(bridge.runtime().session().timeOfDayHour(), 21.0f, 1e-6f);
        std::ostringstream oss;
        bridge.logSummary(oss, "nv-test");
        const std::string log = oss.str();
        FR_REQUIRE(log.find("optics_vision_mode=0") != std::string::npos);
        FR_REQUIRE(log.find("night_vision=0") != std::string::npos);
        FR_REQUIRE(log.find("night_vision_draws=0") != std::string::npos);
    }

    // 75. Night-vision overlay params helper and FieldBridge optics toggle mutators.
    {
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
        const auto offParams = pp::d3d11::makeNightVisionOverlayParams(false, true);
        FR_REQUIRE(offParams.enabled);
        FR_REQUIRE_NEAR(offParams.alpha, 0.0f, 1e-6f);
        const auto disabledParams = pp::d3d11::makeNightVisionOverlayParams(true, false);
        FR_REQUIRE(!disabledParams.enabled);
        FR_REQUIRE_NEAR(disabledParams.alpha, 0.0f, 1e-6f);
        const auto activeParams = pp::d3d11::makeNightVisionOverlayParams(true, true);
        FR_REQUIRE(activeParams.enabled);
        FR_REQUIRE(pp::d3d11::isValidFieldScreenFlashParams(activeParams));
        FR_REQUIRE_NEAR(activeParams.r, pp::d3d11::kNightVisionOverlayR, 1e-6f);
        FR_REQUIRE_NEAR(activeParams.g, pp::d3d11::kNightVisionOverlayG, 1e-6f);
        FR_REQUIRE_NEAR(activeParams.b, pp::d3d11::kNightVisionOverlayB, 1e-6f);
        FR_REQUIRE_NEAR(activeParams.alpha, pp::d3d11::kNightVisionOverlayAlpha, 1e-6f);
        FR_REQUIRE_NEAR(pp::d3d11::kNightVisionOverlayR, 0.0f, 1e-6f);
        FR_REQUIRE_NEAR(pp::d3d11::kNightVisionOverlayG, 1.0f, 1e-6f);
        FR_REQUIRE_NEAR(pp::d3d11::kNightVisionOverlayB, 0.0f, 1e-6f);
        FR_REQUIRE_NEAR(pp::d3d11::kNightVisionLightR, 0.5f, 1e-6f);
        FR_REQUIRE_NEAR(pp::d3d11::kNightVisionLightG, 1.0f, 1e-6f);
        FR_REQUIRE_NEAR(pp::d3d11::kNightVisionLightB, 0.5f, 1e-6f);
        FR_REQUIRE_NEAR(pp::d3d11::kNightVisionLightRange, 500.0f, 1e-6f);
#endif

        const pp::ZoneMap map = buildSyntheticOutdoorZone();
        pp::WalkRuntime walkRuntime = pp::WalkRuntime::create(map);
        const pp::ActorPlaybackScene emptyPlayback{};
        const pp::HuntSpawnResult emptyHunt{};
        pp::FieldBridgeConfig bCfg{};
        bCfg.enableReticle = true;
        bCfg.enableNightVisionOverlay = true;
        bCfg.runtime.timeOfDayHourOverride = 22;
        pp::FieldBridge bridge = pp::FieldBridge::create(
            walkRuntime, emptyPlayback, emptyHunt, nullptr, nullptr, bCfg);
        FR_REQUIRE(!bridge.isNightVisionActive());
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
        FR_REQUIRE_NEAR(bridge.currentNightVisionOverlayParams().alpha, 0.0f, 1e-6f);
#endif

        struct MockNightVisionSubmitter {
            bool active = false;
            int calls = 0;
            void setNightVisionActive(bool v) noexcept {
                active = v;
                ++calls;
            }
        } nvSubmitter;
        bridge.syncNightVisionState(nvSubmitter);
        FR_REQUIRE(!nvSubmitter.active);
        FR_REQUIRE(nvSubmitter.calls == 1);

        bridge.setHasNightVisionBinocs(true);
        FR_REQUIRE(bridge.hasNightVisionBinocs());
        FR_REQUIRE(!bridge.isNightVisionActive());
        bridge.syncNightVisionState(nvSubmitter);
        FR_REQUIRE(!nvSubmitter.active);

        FR_REQUIRE(bridge.toggleBinoculars());
        FR_REQUIRE(bridge.isNightVisionActive());
        bridge.syncNightVisionState(nvSubmitter);
        FR_REQUIRE(nvSubmitter.active);
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
        FR_REQUIRE_NEAR(
            bridge.currentNightVisionOverlayParams().alpha,
            pp::d3d11::kNightVisionOverlayAlpha,
            1e-6f);
#endif

        bridge.setNightVisionOverlayEnabled(false);
        FR_REQUIRE(!bridge.nightVisionOverlayEnabled());
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
        FR_REQUIRE(!bridge.currentNightVisionOverlayParams().enabled);
        FR_REQUIRE_NEAR(bridge.currentNightVisionOverlayParams().alpha, 0.0f, 1e-6f);
#endif
        bridge.clearNightVisionState(nvSubmitter);
        FR_REQUIRE(!nvSubmitter.active);

        bridge.setNightVisionOverlayEnabled(true);
        std::ostringstream oss;
        bridge.logSummary(oss, "nv-overlay");
        const std::string log = oss.str();
        FR_REQUIRE(log.find("optics_vision_mode=2") != std::string::npos);
        FR_REQUIRE(log.find("night_vision=1") != std::string::npos);
        FR_REQUIRE(log.find("night_vision_draws=0") != std::string::npos);

        FR_REQUIRE(!bridge.toggleBinoculars());
        FR_REQUIRE(!bridge.isNightVisionActive());
        bridge.setBinocularsActive(true);
        FR_REQUIRE(bridge.isNightVisionActive());

        // Block 76: WalkActionInput optics toggles (usebinoculars / usenightvision) via stepLive.
        pp::WalkActionConfig actCfg{};
        FR_REQUIRE(actCfg.keyBinocularsToggle == pp::input::Control::B);
        FR_REQUIRE(actCfg.keyNightVisionToggle == pp::input::Control::N);
        actCfg.keyBinocularsToggle = pp::input::Control::Ctrl;
        FR_REQUIRE(pp::walkActionConfigUsesCtrl(actCfg));

        const pp::input::WalkInput zeroWalk{};
        const pp::input::Pad zeroPad{};
        pp::WalkActionInput bPress{};
        bPress.binocularsTogglePressed = true;
        bridge.stepLive(walkRuntime, zeroWalk, bPress, zeroPad, true, 0.016f);
        FR_REQUIRE(!bridge.isNightVisionActive());

        pp::WalkActionInput nPress{};
        nPress.nightVisionTogglePressed = true;
        bridge.stepLive(walkRuntime, zeroWalk, nPress, zeroPad, true, 0.016f);
        FR_REQUIRE(bridge.isNightVisionActive());
        FR_REQUIRE(bridge.nightVisionItemState().active);
        FR_REQUIRE(!bridge.runtime().session().crosshairState().binocActive);
        bridge.syncNightVisionState(nvSubmitter);
        FR_REQUIRE(nvSubmitter.active);

        // Unfocused toggle press must be ignored.
        bridge.stepLive(walkRuntime, zeroWalk, nPress, zeroPad, false, 0.016f);
        FR_REQUIRE(bridge.isNightVisionActive());
        FR_REQUIRE(bridge.nightVisionItemState().active);

        // Second focused press toggles SDENightVision off without affecting binocActive.
        bridge.stepLive(walkRuntime, zeroWalk, nPress, zeroPad, true, 0.016f);
        FR_REQUIRE(!bridge.isNightVisionActive());
        FR_REQUIRE(!bridge.nightVisionItemState().active);
        FR_REQUIRE(!bridge.runtime().session().crosshairState().binocActive);
        bridge.syncNightVisionState(nvSubmitter);
        FR_REQUIRE(!nvSubmitter.active);

        // Direct toggle/deactivate preserves effectHandle across vtable[18] and is idempotent.
        const auto actRes = bridge.toggleNightVisionItem(77);
        FR_REQUIRE(actRes.action == pp::NightVisionToggleAction::ActivateVtable135);
        FR_REQUIRE(actRes.effectHandle == 77);
        FR_REQUIRE(bridge.nightVisionItemState().active);
        FR_REQUIRE(bridge.nightVisionItemState().effectHandle == 77);
        FR_REQUIRE(bridge.isNightVisionActive());
        FR_REQUIRE(bridge.deactivateNightVisionItem());
        FR_REQUIRE(!bridge.nightVisionItemState().active);
        FR_REQUIRE(bridge.nightVisionItemState().effectHandle == 77);
        FR_REQUIRE(!bridge.isNightVisionActive());
        FR_REQUIRE(!bridge.deactivateNightVisionItem());

        // Full SDENightVision::vtable[13]/[18] <-> SD3D6Parser::vtable[135]/[136] handle handshake.
        struct MockHandleSubmitter {
            std::int32_t nextHandle = 10;
            int activateCalls = 0;
            int deactivateCalls = 0;
            std::int32_t lastDeactivatedHandle = -1;
            std::vector<std::int32_t> activeHandles;
            std::int32_t activateNightVisionEffect() {
                ++activateCalls;
                const std::int32_t h = nextHandle++;
                activeHandles.push_back(h);
                return h;
            }
            bool deactivateNightVisionEffect(std::int32_t handle) noexcept {
                ++deactivateCalls;
                lastDeactivatedHandle = handle;
                for (std::size_t i = 0u; i < activeHandles.size(); ++i) {
                    if (activeHandles[i] == handle) {
                        activeHandles.erase(
                            activeHandles.begin() + static_cast<std::ptrdiff_t>(i));
                        return true;
                    }
                }
                return false;
            }
        } handleSubmitter;

        // Deactivate when already inactive must not call vtable[136].
        FR_REQUIRE(!bridge.dispatchNightVisionDeactivate(handleSubmitter));
        FR_REQUIRE(handleSubmitter.deactivateCalls == 0);

        const auto hOn = bridge.dispatchNightVisionToggle(handleSubmitter);
        FR_REQUIRE(hOn.action == pp::NightVisionToggleAction::ActivateVtable135);
        FR_REQUIRE(hOn.effectHandle == 10);
        FR_REQUIRE(handleSubmitter.activateCalls == 1);
        FR_REQUIRE(handleSubmitter.activeHandles.size() == 1u);
        FR_REQUIRE(bridge.nightVisionItemState().active);
        FR_REQUIRE(bridge.nightVisionItemState().effectHandle == 10);

        // Concurrent external handle stays active when SDENightVision toggles off.
        const std::int32_t externalHandle = handleSubmitter.activateNightVisionEffect();
        FR_REQUIRE(externalHandle == 11);
        FR_REQUIRE(handleSubmitter.activeHandles.size() == 2u);

        const auto hOff = bridge.dispatchNightVisionToggle(handleSubmitter);
        FR_REQUIRE(hOff.action == pp::NightVisionToggleAction::DeactivateVtable136);
        FR_REQUIRE(hOff.effectHandle == 10);
        FR_REQUIRE(handleSubmitter.deactivateCalls == 1);
        FR_REQUIRE(handleSubmitter.lastDeactivatedHandle == 10);
        FR_REQUIRE(handleSubmitter.activeHandles.size() == 1u);
        FR_REQUIRE(handleSubmitter.activeHandles[0] == 11);
        FR_REQUIRE(!bridge.nightVisionItemState().active);

        // Re-activate and holster via dispatchNightVisionDeactivate (vtable[18]).
        const auto hOn2 = bridge.dispatchNightVisionToggle(handleSubmitter);
        FR_REQUIRE(hOn2.action == pp::NightVisionToggleAction::ActivateVtable135);
        FR_REQUIRE(hOn2.effectHandle == 12);
        FR_REQUIRE(bridge.dispatchNightVisionDeactivate(handleSubmitter));
        FR_REQUIRE(handleSubmitter.deactivateCalls == 2);
        FR_REQUIRE(handleSubmitter.lastDeactivatedHandle == 12);
        FR_REQUIRE(bridge.nightVisionItemState().effectHandle == 12);
        FR_REQUIRE(!bridge.nightVisionItemState().active);
        // Second holster call is a no-op and does not invoke vtable[136] again.
        FR_REQUIRE(!bridge.dispatchNightVisionDeactivate(handleSubmitter));
        FR_REQUIRE(handleSubmitter.deactivateCalls == 2);
        FR_REQUIRE(handleSubmitter.deactivateNightVisionEffect(externalHandle));
        FR_REQUIRE(handleSubmitter.activeHandles.empty());
        FR_REQUIRE(bridge.syncedNightVisionHandle() == pp::kInvalidNightVisionEffectHandle);

        // Per-frame reconciliation (syncNightVisionFrame / clearNightVisionFrame) for stepLive toggles.
        struct MockFrameNightVisionSubmitter {
            bool boolActive = false;
            std::int32_t nextHandle = 30;
            int activateCalls = 0;
            int deactivateCalls = 0;
            std::int32_t lastDeactivatedHandle = -1;
            std::vector<std::int32_t> activeHandles;
            void setNightVisionActive(bool v) noexcept { boolActive = v; }
            std::int32_t activateNightVisionEffect() {
                ++activateCalls;
                const std::int32_t h = nextHandle++;
                activeHandles.push_back(h);
                return h;
            }
            bool deactivateNightVisionEffect(std::int32_t handle) noexcept {
                ++deactivateCalls;
                lastDeactivatedHandle = handle;
                for (std::size_t i = 0u; i < activeHandles.size(); ++i) {
                    if (activeHandles[i] == handle) {
                        activeHandles.erase(
                            activeHandles.begin() + static_cast<std::ptrdiff_t>(i));
                        return true;
                    }
                }
                return false;
            }
        } frameNvSubmitter;

        bridge.setBinocularsActive(false);
        bridge.syncNightVisionFrame(frameNvSubmitter);
        FR_REQUIRE(!frameNvSubmitter.boolActive);
        FR_REQUIRE(frameNvSubmitter.activateCalls == 0);
        FR_REQUIRE(frameNvSubmitter.deactivateCalls == 0);

        // Focused N press toggles standalone SDENightVision on; next frame sync allocates a handle
        // via vtable[135] and leaves the binocs boolean flag false.
        bridge.stepLive(walkRuntime, zeroWalk, nPress, zeroPad, true, 0.016f);
        FR_REQUIRE(bridge.nightVisionItemState().active);
        bridge.syncNightVisionFrame(frameNvSubmitter);
        FR_REQUIRE(frameNvSubmitter.activateCalls == 1);
        FR_REQUIRE(frameNvSubmitter.activeHandles.size() == 1u);
        FR_REQUIRE(frameNvSubmitter.activeHandles[0] == 30);
        FR_REQUIRE(bridge.syncedNightVisionHandle() == 30);
        FR_REQUIRE(bridge.nightVisionItemState().effectHandle == 30);
        FR_REQUIRE(!frameNvSubmitter.boolActive);

        // Second sync while active must not double-allocate.
        bridge.syncNightVisionFrame(frameNvSubmitter);
        FR_REQUIRE(frameNvSubmitter.activateCalls == 1);
        FR_REQUIRE(frameNvSubmitter.activeHandles.size() == 1u);

        // Second focused N press toggles standalone SDENightVision off; next frame sync releases
        // handle 30 via vtable[136] and leaves item.effectHandle unchanged.
        bridge.stepLive(walkRuntime, zeroWalk, nPress, zeroPad, true, 0.016f);
        FR_REQUIRE(!bridge.nightVisionItemState().active);
        bridge.syncNightVisionFrame(frameNvSubmitter);
        FR_REQUIRE(frameNvSubmitter.deactivateCalls == 1);
        FR_REQUIRE(frameNvSubmitter.lastDeactivatedHandle == 30);
        FR_REQUIRE(frameNvSubmitter.activeHandles.empty());
        FR_REQUIRE(bridge.syncedNightVisionHandle() == pp::kInvalidNightVisionEffectHandle);
        FR_REQUIRE(bridge.nightVisionItemState().effectHandle == 30);

        // Mixing dispatchNightVisionToggle with syncNightVisionFrame adopts handle without duplicating.
        const auto adoptOn = bridge.dispatchNightVisionToggle(frameNvSubmitter);
        FR_REQUIRE(adoptOn.effectHandle == 31);
        FR_REQUIRE(frameNvSubmitter.activateCalls == 2);
        bridge.syncNightVisionFrame(frameNvSubmitter);
        FR_REQUIRE(frameNvSubmitter.activateCalls == 2);
        FR_REQUIRE(bridge.syncedNightVisionHandle() == 31);

        // clearNightVisionFrame releases the active handle and clears the binocs boolean flag.
        bridge.setBinocularsActive(true);
        bridge.syncNightVisionFrame(frameNvSubmitter);
        FR_REQUIRE(frameNvSubmitter.boolActive);
        bridge.clearNightVisionFrame(frameNvSubmitter);
        FR_REQUIRE(!frameNvSubmitter.boolActive);
        FR_REQUIRE(frameNvSubmitter.deactivateCalls == 2);
        FR_REQUIRE(frameNvSubmitter.lastDeactivatedHandle == 31);
        FR_REQUIRE(frameNvSubmitter.activeHandles.empty());
        FR_REQUIRE(bridge.syncedNightVisionHandle() == pp::kInvalidNightVisionEffectHandle);
    }

    // 77. SDinosaur shrink floor (0.1f, 0x0044BFD8), ShrinkPct/StunDelayTime defaults (0x00448CDD/0x00448CEA, vtable[36] 0x00449CC6/0x00449D26),
    // and stun-delay speed scale curve (0x0044D9B5..0x0044DA20).
    {
        FR_REQUIRE(pp::kDinosaurDamageTypeShrink == 5u);
        FR_REQUIRE_NEAR(pp::kDinosaurDefaultShrinkPct, 1.0, 1e-6);
        FR_REQUIRE(pp::kDinosaurDefaultStunDelayMs == 1000u);
        FR_REQUIRE_NEAR(pp::kDinosaurShrinkScaleDivisor, 10000.0, 1e-4);
        FR_REQUIRE_NEAR(pp::kDinosaurShrinkMinScale, 0.1, 1e-6);
        FR_REQUIRE_NEAR(pp::kDinosaurStunDelayScaleFloor, 0.2, 1e-6);

        // Shrink step formula: currentScale - (damage * shrinkPct) / (10000 * damageScale), clamped >= 0.1f.
        FR_REQUIRE_NEAR(pp::computeDinosaurShrinkScaleStep(1.0f, 1000.0f, 2.0f, 1.0f), 0.8, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurShrinkScaleStep(1.0f, 1000.0f, 2.0f, 2.0f), 0.9, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurShrinkScaleStep(0.15f, 2000.0f, 1.0f, 1.0f), 0.1, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurShrinkScaleStep(0.05f, 0.0f), 0.1, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurShrinkScaleStep(0.7f, -10.0f), 0.7, 1e-5);

        // applyShotPayload defaults to useExeShrinkFormula=true (verified vs Dinosaurs.sss ShrinkPct & Projectiles.sss ShrinkProj).
        {
            pp::ActorVitalState exeShrink{};
            FR_REQUIRE(exeShrink.useExeShrinkFormula);
            exeShrink.shrinkPct = 2.0f;
            exeShrink.shrinkScale = 1.0f;
            pp::ShotPayload sp = pp::makeShrinkShotPayload(1000.0f);
            sp.damageScale = 1.0f;
            const auto r1 = pp::applyShotPayload(exeShrink, sp);
            FR_REQUIRE(r1.affected);
            FR_REQUIRE_NEAR(exeShrink.shrinkScale, 0.8, 1e-5);
            FR_REQUIRE_NEAR(r1.shrinkApplied, 0.2, 1e-5);

            sp.damageScale = 2.0f;
            const auto r2 = pp::applyShotPayload(exeShrink, sp);
            FR_REQUIRE(r2.affected);
            FR_REQUIRE_NEAR(exeShrink.shrinkScale, 0.7, 1e-5);
            FR_REQUIRE_NEAR(r2.shrinkApplied, 0.1, 1e-5);

            sp.shrinkDose = 50000.0f;
            sp.damageScale = 1.0f;
            const auto r3 = pp::applyShotPayload(exeShrink, sp);
            FR_REQUIRE(r3.affected);
            FR_REQUIRE_NEAR(exeShrink.shrinkScale, 0.1, 1e-5);

            // Real ShrinkProj midpoint (DmgHeadMin=5, DmgHeadMax=15 -> 10.0) against Dinosaurs.sss ShrinkPct:
            // TRex (100) steps 1.0 -> 0.90; Styracosaurus (50) steps 1.0 -> 0.95 (0.95 -> 0.925 at DamageScale=2.0).
            pp::ActorVitalState trexShrink{};
            trexShrink.shrinkPct = 100.0f;
            const auto rTrex = pp::applyShotPayload(trexShrink, pp::makeShrinkShotPayload(10.0f));
            FR_REQUIRE(rTrex.affected);
            FR_REQUIRE_NEAR(trexShrink.shrinkScale, 0.9, 1e-5);

            pp::ActorVitalState styraShrink{};
            styraShrink.shrinkPct = 50.0f;
            pp::ShotPayload styraShot = pp::makeShrinkShotPayload(10.0f);
            const auto rStyra1 = pp::applyShotPayload(styraShrink, styraShot);
            FR_REQUIRE(rStyra1.affected);
            FR_REQUIRE_NEAR(styraShrink.shrinkScale, 0.95, 1e-5);
            styraShot.damageScale = 2.0f;
            const auto rStyra2 = pp::applyShotPayload(styraShrink, styraShot);
            FR_REQUIRE(rStyra2.affected);
            FR_REQUIRE_NEAR(styraShrink.shrinkScale, 0.925, 1e-5);

            // Legacy shell opt-out preserves [0, 100] linear mapping.
            pp::ActorVitalState shellShrink{};
            shellShrink.useExeShrinkFormula = false;
            shellShrink.shrinkPct = 100.0f;
            const auto rShell = pp::applyShotPayload(shellShrink, pp::makeShrinkShotPayload(10.0f));
            FR_REQUIRE(rShell.affected);
            FR_REQUIRE_NEAR(shellShrink.shrinkScale, 0.91, 1e-5);
        }

        // normalizeActorVitalState clamps shrinkScale to [0.1f, 1.0f].
        pp::ActorVitalState vs{};
        vs.shrinkScale = 0.01f;
        pp::normalizeActorVitalState(vs);
        FR_REQUIRE_NEAR(vs.shrinkScale, 0.1, 1e-5);
        vs.shrinkScale = 0.15f;
        pp::normalizeActorVitalState(vs);
        FR_REQUIRE_NEAR(vs.shrinkScale, 0.15, 1e-5);

        // Stun delay speed scale: min(1.0, remaining/total + 0.2), floor 0.2 when expired.
        FR_REQUIRE_NEAR(pp::computeDinosaurStunDelaySpeedScale(1.0f, 1.0f), 1.0, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurStunDelaySpeedScale(0.9f, 1.0f), 1.0, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurStunDelaySpeedScale(0.5f, 1.0f), 0.7, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurStunDelaySpeedScale(0.25f, 1.0f), 0.45, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurStunDelaySpeedScale(0.0f, 1.0f), 0.2, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurStunDelaySpeedScale(-0.5f, 1.0f), 0.2, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurStunDelaySpeedScale(0.5f, 0.0f), 0.2, 1e-5);

        // makeWildlifeAgent wires StunDelayTime -> stunDurationSeconds with 1.0s exe default (0x00448CEA).
        {
            pp::WildlifeMissionTuning mt{};
            pp::WildlifeSpeciesTuning spDefault{};
            spDefault.sleepDelaySeconds = 0.0f;
            const auto aDefault = pp::makeWildlifeAgent(1u, pp::Point{0.0f, 0.0f, 0.0f}, 0.0f, 1u, spDefault, mt);
            FR_REQUIRE_NEAR(aDefault.vitals.stunDurationSeconds, 1.0, 1e-6);

            pp::WildlifeSpeciesTuning spCustom{};
            spCustom.sleepDelaySeconds = 3.5f;
            const auto aCustom = pp::makeWildlifeAgent(2u, pp::Point{0.0f, 0.0f, 0.0f}, 0.0f, 2u, spCustom, mt);
            FR_REQUIRE_NEAR(aCustom.vitals.stunDurationSeconds, 3.5, 1e-6);
        }

        // wildlifeStunDelaySpeedFactor helper: 1.0 when inactive, scaled curve when Awake & pending.
        pp::ActorVitalState stunVs{};
        stunVs.status = pp::ActorVitalStatus::Awake;
        stunVs.sleepDelaySeconds = 2.0f;
        stunVs.sleepPendingSeconds = 0.0f;
        FR_REQUIRE_NEAR(pp::wildlifeStunDelaySpeedFactor(stunVs), 1.0, 1e-6);
        stunVs.sleepPendingSeconds = 0.6f;
        FR_REQUIRE_NEAR(pp::wildlifeStunDelaySpeedFactor(stunVs), 0.5, 1e-5);
        stunVs.status = pp::ActorVitalStatus::Asleep;
        FR_REQUIRE_NEAR(pp::wildlifeStunDelaySpeedFactor(stunVs), 1.0, 1e-6);

        // stepWildlifeAgent applies stun-delay speed multiplier during sleepPendingSeconds.
        pp::WildlifeSpeciesTuning sp{};
        sp.wanderSpeed = 4.0f;
        sp.wanderTurnRate = 10.0f;
        sp.waypointArrivalRadius = 0.2f;
        sp.maxSlopeRadians = 1.0f;
        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = {0.0f, 1.0f, 0.0f};
            return g;
        };
        pp::WildlifeAgent normalA{};
        normalA.id = 7701u;
        normalA.position = {0.0f, 0.0f, 0.0f};
        normalA.behavior = pp::WildlifeBehaviorState::Wander;
        normalA.waypoint = {0.0f, 0.0f, 20.0f};
        normalA.stateDurationSeconds = 5.0f;
        normalA.vitals.sleepThreshold = 100.0f;
        normalA.vitals.sleepDelaySeconds = 2.0f;

        pp::WildlifeAgent delayedA = normalA;
        delayedA.id = 7702u;
        delayedA.vitals.sleepMeter = 100.0f;
        delayedA.vitals.sleepPendingSeconds = 0.7f; // after dt=0.1s -> 0.6s remaining -> 0.6/2.0+0.2 = 0.5

        pp::WildlifeMissionTuning mt{};
        pp::WildlifePlayerStimulus stim{};
        const auto rNorm = pp::stepWildlifeAgent(normalA, stim, 0.1f, sp, mt, flatGround);
        const auto rDelayed = pp::stepWildlifeAgent(delayedA, stim, 0.1f, sp, mt, flatGround);
        FR_REQUIRE(rNorm.moved && rDelayed.moved);
        FR_REQUIRE_NEAR(rNorm.stunDelaySpeedScale, 1.0, 1e-6);
        FR_REQUIRE_NEAR(rNorm.foamSpeedScale, 1.0, 1e-6);
        FR_REQUIRE_NEAR(rNorm.tranqSpeedScale, 1.0, 1e-6);
        FR_REQUIRE_NEAR(rDelayed.stunDelaySpeedScale, 0.5, 1e-5);
        FR_REQUIRE_NEAR(rDelayed.foamSpeedScale, 1.0, 1e-6);
        FR_REQUIRE_NEAR(rDelayed.tranqSpeedScale, 0.6, 1e-5); // sleepMeter == sleepThreshold -> 0.4*0+0.6
        // SDinosaur::vtable[37] multiplies stunDelay * foam * tranq (0.5 * 1.0 * 0.6 = 0.3).
        FR_REQUIRE_NEAR(rDelayed.horizontalDistance, rNorm.horizontalDistance * 0.5f * 0.6f, 1e-4);
        FR_REQUIRE_NEAR(delayedA.vitals.sleepPendingSeconds, 0.6, 1e-5);

        // Per-actor ActorPlaybackScene speed scaling driven by stunDelaySpeedScale.
        FR_REQUIRE_NEAR(pp::FieldActorSyncState{}.stunDelaySpeedScale, 1.0, 1e-6);
        pp::ActorPlaybackScene scaledPlayback = pp_test::makeAnimatedTriangle();
        FR_REQUIRE(scaledPlayback.actorCount() >= 1u);
        FR_REQUIRE_NEAR(scaledPlayback.actorPlaybackSpeedScale(0u), 1.0, 1e-6);
        FR_REQUIRE_NEAR(scaledPlayback.actorPlaybackSpeedScale(999u), 1.0, 1e-6);
        scaledPlayback.setActorPlaybackSpeedScale(0u, 0.5);
        FR_REQUIRE_NEAR(scaledPlayback.actorPlaybackSpeedScale(0u), 0.5, 1e-6);
        scaledPlayback.advance(0.4);
        FR_REQUIRE_NEAR(scaledPlayback.elapsedSeconds(), 0.4, 1e-6);
        FR_REQUIRE_NEAR(scaledPlayback.actors()[0].clipTimeSeconds, 0.2, 1e-6);
        scaledPlayback.setActorPlaybackSpeedScale(0u, -2.0);
        FR_REQUIRE_NEAR(scaledPlayback.actorPlaybackSpeedScale(0u), 0.0, 1e-6);
        scaledPlayback.advance(0.2);
        FR_REQUIRE_NEAR(scaledPlayback.elapsedSeconds(), 0.6, 1e-6);
        FR_REQUIRE_NEAR(scaledPlayback.actors()[0].clipTimeSeconds, 0.2, 1e-6);
        scaledPlayback.setActorPlaybackSpeedScale(
            0u, std::numeric_limits<double>::quiet_NaN());
        FR_REQUIRE_NEAR(scaledPlayback.actorPlaybackSpeedScale(0u), 0.0, 1e-6);
        // Out-of-bounds setter is a safe no-op.
        scaledPlayback.setActorPlaybackSpeedScale(999u, 0.25);

        // Dynamic clip switching: out-of-bounds / missing clip leave current clip intact,
        // candidate list selects first playable clip case-insensitively.
        const std::string origClipName = scaledPlayback.actors()[0].clip.resolvedName;
        FR_REQUIRE(!scaledPlayback.setActorClip(999u, origClipName));
        FR_REQUIRE(!scaledPlayback.setActorClip(0u, "missing_clip_xyz"));
        FR_REQUIRE(scaledPlayback.actors()[0].clip.resolvedName == origClipName);
        FR_REQUIRE(scaledPlayback.setActorClip(0u, origClipName, false));
        FR_REQUIRE(scaledPlayback.actors()[0].spec.playbackOptions.wrap == pp::ClipWrapMode::Clamp);
        const auto matchedCandidate = scaledPlayback.setActorClipFromCandidates(
            0u, {"none", "missing_clip_xyz", origClipName}, true);
        FR_REQUIRE(matchedCandidate.has_value());
        FR_REQUIRE(*matchedCandidate == origClipName);
        FR_REQUIRE(scaledPlayback.actors()[0].spec.playbackOptions.wrap == pp::ClipWrapMode::Loop);
        FR_REQUIRE(!scaledPlayback.setActorClipFromCandidates(
                        0u, {"none", "missing_clip_xyz"}, false)
                        .has_value());
        FR_REQUIRE(scaledPlayback.actors()[0].clip.resolvedName == origClipName);

        // FieldBridge::syncActorPlaybackSpeeds on an empty runtime/playback pair is a safe no-op.
        const pp::FieldBridge emptySpeedBridge{};
        emptySpeedBridge.syncActorPlaybackSpeeds(scaledPlayback);

        // SDinosaur::vtable[37] foam slowdown (0x0044DA38..0x0044DA95) & tranq slowdown (0x0044DA98..0x0044DADC).
        FR_REQUIRE_NEAR(pp::kDinosaurFoamSlowdownSlope, 0.75, 1e-6);
        FR_REQUIRE_NEAR(pp::kDinosaurFoamSlowdownFloor, 0.25, 1e-6);
        FR_REQUIRE_NEAR(pp::kDinosaurTranqSlowdownSlope, 0.4, 1e-6);
        FR_REQUIRE_NEAR(pp::kDinosaurTranqSlowdownFloor, 0.6, 1e-6);

        FR_REQUIRE_NEAR(pp::computeDinosaurFoamSpeedScale(10.0f, 10.0f), 1.0, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurFoamSpeedScale(5.0f, 10.0f), 0.625, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurFoamSpeedScale(2.0f, 10.0f), 0.4, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurFoamSpeedScale(0.0f, 10.0f), 1.0, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurFoamSpeedScale(5.0f, 0.0f), 1.0, 1e-5);

        FR_REQUIRE_NEAR(pp::computeDinosaurTranqSpeedScale(100.0f, 100.0f), 1.0, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurTranqSpeedScale(50.0f, 100.0f), 0.8, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurTranqSpeedScale(0.0f, 100.0f), 0.6, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurTranqSpeedScale(-10.0f, 100.0f), 0.6, 1e-5);
        FR_REQUIRE_NEAR(pp::computeDinosaurTranqSpeedScale(50.0f, 0.0f), 1.0, 1e-5);

        pp::ActorVitalState foamDiscreteVitals{};
        foamDiscreteVitals.useDiscreteFoamHits = true;
        foamDiscreteVitals.foamThreshold = 4.0f;
        foamDiscreteVitals.foamHitsRemaining = 2;
        FR_REQUIRE_NEAR(pp::wildlifeFoamSpeedFactor(foamDiscreteVitals), 0.625, 1e-5);
        foamDiscreteVitals.foamHitsRemaining = 4;
        FR_REQUIRE_NEAR(pp::wildlifeFoamSpeedFactor(foamDiscreteVitals), 1.0, 1e-5);

        pp::WildlifeAgent foamedA = normalA;
        foamedA.id = 7703u;
        foamedA.vitals.foamThreshold = 100.0f;
        foamedA.vitals.foamMeter = 50.0f; // rem=50 -> 0.75*0.5+0.25 = 0.625
        const auto rFoamed = pp::stepWildlifeAgent(foamedA, stim, 0.1f, sp, mt, flatGround);
        FR_REQUIRE(rFoamed.moved);
        FR_REQUIRE_NEAR(rFoamed.foamSpeedScale, 0.625, 1e-5);
        FR_REQUIRE_NEAR(rFoamed.tranqSpeedScale, 1.0, 1e-6);
        FR_REQUIRE_NEAR(rFoamed.horizontalDistance, rNorm.horizontalDistance * 0.625f, 1e-4);

        pp::WildlifeAgent tranqA = normalA;
        tranqA.id = 7704u;
        tranqA.vitals.sleepThreshold = 100.0f;
        tranqA.vitals.sleepMeter = 50.0f; // rem=50 -> 0.4*0.5+0.6 = 0.8
        const auto rTranq = pp::stepWildlifeAgent(tranqA, stim, 0.1f, sp, mt, flatGround);
        FR_REQUIRE(rTranq.moved);
        FR_REQUIRE_NEAR(rTranq.foamSpeedScale, 1.0, 1e-6);
        FR_REQUIRE_NEAR(rTranq.tranqSpeedScale, 0.8, 1e-5);
        FR_REQUIRE_NEAR(rTranq.horizontalDistance, rNorm.horizontalDistance * 0.8f, 1e-4);

        FR_REQUIRE_NEAR(pp::FieldActorSyncState{}.foamSpeedScale, 1.0, 1e-6);
        FR_REQUIRE_NEAR(pp::FieldActorSyncState{}.tranqSpeedScale, 1.0, 1e-6);
    }

    // SDinosaur::vtable[42] (0x0044F08A) blood-drop timer: separate from call audio cues.
    {
        pp::WildlifeSpeciesTuning bloodSp{};
        bloodSp.minBloodDropRateMs = 200;
        bloodSp.maxBloodDropRateMs = 1000;
        bloodSp.minBloodDropTimeMs = 1000;
        bloodSp.maxBloodDropTimeMs = 2000;
        bloodSp.bloodSize = 50.0f;

        pp::DinosaurBloodDropState bt{};
        FR_REQUIRE(pp::activateBloodDropTimer(bt, bloodSp, 0.5));
        FR_REQUIRE(bt.active);
        FR_REQUIRE(bt.remainingMs == 1500);
        FR_REQUIRE(bt.nextDropMs == 0);
        // Step 0.1s (100 ms): emits immediately, scales by actorScale * bloodSize * lerp(0.8, 1.2, 0.5),
        // schedules next drop using healthFrac01 = 0.5 -> 200 + 0.5 * (1000 - 200) = 600 ms.
        const auto bd1 = pp::stepDinosaurBloodDropTimer(bt, 0.1f, 2.0f, 0.5, 0.5);
        FR_REQUIRE(bd1.emittedDrop);
        FR_REQUIRE(!bd1.deactivated);
        FR_REQUIRE_NEAR(bd1.dropScale, 100.0f, 1e-4);
        FR_REQUIRE(bt.nextDropMs == 600);
        FR_REQUIRE(bt.remainingMs == 1400);

        // Next 0.2s (200 ms): no drop yet.
        const auto bd2 = pp::stepDinosaurBloodDropTimer(bt, 0.2f, 2.0f, 0.0, 0.0);
        FR_REQUIRE(!bd2.emittedDrop);
        FR_REQUIRE(bt.nextDropMs == 400);

        // Remaining 1.2s (1200 ms): emits and deactivates cleanly.
        const auto bd3 = pp::stepDinosaurBloodDropTimer(bt, 1.2f, 1.0f, 0.0, 0.0);
        FR_REQUIRE(bd3.emittedDrop);
        FR_REQUIRE(bd3.deactivated);
        FR_REQUIRE(!bt.active);
        FR_REQUIRE_NEAR(bd3.dropScale, 40.0f, 1e-4);

        // stepWildlifeAgent drives bloodDropTimer independently of callTimer.
        pp::WildlifeAgent bleedAgent{};
        bleedAgent.id = 8801u;
        bleedAgent.vitals.maxHealth = 100.0f;
        bleedAgent.vitals.health = 50.0f;
        bleedAgent.vitals.status = pp::ActorVitalStatus::Awake;
        bleedAgent.behavior = pp::WildlifeBehaviorState::Idle;
        bleedAgent.callTimer.active = false;
        FR_REQUIRE(pp::activateBloodDropTimer(bleedAgent.bloodDropTimer, bloodSp, 0.0));
        auto flatGround = [](float, float) -> pp::GroundSample {
            pp::GroundSample gs{};
            gs.valid = true;
            gs.groundY = 0.0f;
            return gs;
        };
        pp::WildlifePlayerStimulus stim{};
        pp::WildlifeMissionTuning mt{};
        const auto wr = pp::stepWildlifeAgent(bleedAgent, stim, 0.1f, bloodSp, mt, flatGround);
        FR_REQUIRE(!wr.emittedCall);
        FR_REQUIRE(wr.emittedBloodDrop);
        FR_REQUIRE(wr.bloodDropScale >= 40.0f - 1e-4f && wr.bloodDropScale <= 60.0f + 1e-4f);
        FR_REQUIRE(wr.bloodDropJitterX >= -pp::kBloodDropJitterRange &&
                   wr.bloodDropJitterX <= pp::kBloodDropJitterRange);
        FR_REQUIRE(wr.bloodDropJitterZ >= -pp::kBloodDropJitterRange &&
                   wr.bloodDropJitterZ <= pp::kBloodDropJitterRange);
        FR_REQUIRE(!wr.bloodDropDeactivated);

        // 0x004500F7..0x004501BD zero-scale fallback (u = rand(0.5..1.0); u*u*2.0 + 1.0)
        // and horizontal jitter helper.
        FR_REQUIRE_NEAR(pp::computeBloodDropSpawnScale(2.5f, 0.0), 2.5f, 1e-6);
        FR_REQUIRE_NEAR(pp::computeBloodDropSpawnScale(0.0f, 0.0), 1.5f, 1e-6);
        FR_REQUIRE_NEAR(pp::computeBloodDropSpawnScale(0.0f, 0.5), 2.125f, 1e-6);
        FR_REQUIRE_NEAR(pp::computeBloodDropSpawnScale(0.0f, 1.0), 3.0f, 1e-6);
        FR_REQUIRE_NEAR(pp::computeBloodDropJitterOffset(0.0, 1.0f), -1.0f, 1e-6);
        FR_REQUIRE_NEAR(pp::computeBloodDropJitterOffset(0.5, 1.0f), 0.0f, 1e-6);
        FR_REQUIRE_NEAR(pp::computeBloodDropJitterOffset(1.0, 1.0f), 1.0f, 1e-6);
        FR_REQUIRE_NEAR(pp::computeBloodDropJitterOffset(0.75, 0.0f), 0.0f, 1e-6);

        // Zero requested dropScale triggers 0x00450183..0x004501BD fallback scale in [1.5, 3.0].
        // (activateBloodDropTimer itself rejects bloodSize <= 0.0f, so arm the timer state directly
        // to exercise the 0x004500F7(0.0f) spawn path.)
        pp::WildlifeSpeciesTuning zeroBloodSp = bloodSp;
        zeroBloodSp.bloodSize = 0.0f;
        pp::WildlifeAgent zeroBloodAgent{};
        zeroBloodAgent.id = 8805u;
        zeroBloodAgent.vitals.maxHealth = 100.0f;
        zeroBloodAgent.vitals.health = 50.0f;
        zeroBloodAgent.vitals.status = pp::ActorVitalStatus::Awake;
        zeroBloodAgent.behavior = pp::WildlifeBehaviorState::Idle;
        zeroBloodAgent.callTimer.active = false;
        FR_REQUIRE(!pp::activateBloodDropTimer(zeroBloodAgent.bloodDropTimer, zeroBloodSp, 0.0));
        zeroBloodAgent.bloodDropTimer.active = true;
        zeroBloodAgent.bloodDropTimer.bloodSize = 0.0f;
        zeroBloodAgent.bloodDropTimer.minRateMs = 200;
        zeroBloodAgent.bloodDropTimer.maxRateMs = 1000;
        zeroBloodAgent.bloodDropTimer.remainingMs = 1000;
        zeroBloodAgent.bloodDropTimer.nextDropMs = 0;
        const auto zeroWr =
            pp::stepWildlifeAgent(zeroBloodAgent, stim, 0.1f, zeroBloodSp, mt, flatGround);
        FR_REQUIRE(zeroWr.emittedBloodDrop);
        FR_REQUIRE(zeroWr.bloodDropScale >= 1.5f - 1e-5f && zeroWr.bloodDropScale <= 3.0f + 1e-5f);
        FR_REQUIRE(zeroWr.bloodDropJitterX >= -pp::kBloodDropJitterRange &&
                   zeroWr.bloodDropJitterX <= pp::kBloodDropJitterRange);
        FR_REQUIRE(zeroWr.bloodDropJitterZ >= -pp::kBloodDropJitterRange &&
                   zeroWr.bloodDropJitterZ <= pp::kBloodDropJitterRange);

        // Non-lethal damage hit arms bloodDropTimer; zero-damage tranq and lethal hits do not.
        pp::WildlifeAgent shotAgent{};
        shotAgent.id = 8802u;
        shotAgent.vitals.maxHealth = 100.0f;
        shotAgent.vitals.health = 100.0f;
        shotAgent.vitals.sleepThreshold = 50.0f;
        shotAgent.vitals.status = pp::ActorVitalStatus::Awake;
        shotAgent.behavior = pp::WildlifeBehaviorState::Idle;

        pp::ShotPayload tranqOnly{};
        tranqOnly.mode = pp::ShotEffectMode::Sleep;
        tranqOnly.sleepDose = 10.0f;
        const auto tranqImpact = pp::applyWildlifeShot(shotAgent, tranqOnly, bloodSp, mt);
        FR_REQUIRE(!tranqImpact.bloodDropActivated);
        FR_REQUIRE(!shotAgent.bloodDropTimer.active);

        pp::ShotPayload nonLethal{};
        nonLethal.mode = pp::ShotEffectMode::Damage;
        nonLethal.healthDamage = 25.0f;
        const auto nonLethalImpact = pp::applyWildlifeShot(shotAgent, nonLethal, bloodSp, mt);
        FR_REQUIRE(nonLethalImpact.bloodDropActivated);
        FR_REQUIRE(shotAgent.bloodDropTimer.active);

        pp::WildlifeAgent lethalAgent{};
        lethalAgent.id = 8803u;
        lethalAgent.vitals.maxHealth = 100.0f;
        lethalAgent.vitals.health = 20.0f;
        lethalAgent.vitals.status = pp::ActorVitalStatus::Awake;
        lethalAgent.behavior = pp::WildlifeBehaviorState::Idle;
        const auto lethalImpact = pp::applyWildlifeShot(lethalAgent, nonLethal, bloodSp, mt);
        FR_REQUIRE(!lethalImpact.bloodDropActivated);
        FR_REQUIRE(!lethalAgent.bloodDropTimer.active);

        // Verify FieldSession::step forwards emitted blood drops into result.bloodDrops.
        pp::FieldSessionConfig sCfg{};
        sCfg.weapon.payload = pp::makeDamageShotPayload(25.0f, false);
        sCfg.weapon.maxRange = 200.0f;
        pp::FieldObjectiveSpec bloodObj{};
        bloodObj.id = "track_blood";
        bloodObj.role = pp::ObjectiveRole::Required;
        bloodObj.targetCount = 1u;
        sCfg.mission.objectives.push_back(bloodObj);

        pp::FieldAnimalSpawn bloodSpawn{};
        bloodSpawn.actorId = 8804u;
        bloodSpawn.identity.actorId = 8804u;
        bloodSpawn.position = pp::Point{0.0f, 0.0f, 10.0f};
        bloodSpawn.species = bloodSp;
        bloodSpawn.species.maxHealth = 100.0f;
        bloodSpawn.species.minBloodDropRateMs = 100;
        bloodSpawn.species.maxBloodDropRateMs = 200;
        bloodSpawn.species.minBloodDropTimeMs = 1000;
        bloodSpawn.species.maxBloodDropTimeMs = 1000;
        bloodSpawn.species.bloodSize = 50.0f;
        pp::FieldSession bloodSession(sCfg, {bloodSpawn});
        bloodSession.placeAnimals(flatGround);

        pp::FieldSessionInput fireIn{};
        fireIn.player.present = true;
        fireIn.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
        fireIn.player.eyePosition = pp::Point{0.0f, 1.0f, 0.0f};
        fireIn.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
        fireIn.weapon.fireHeld = true;
        const auto fireStep = bloodSession.step(fireIn, 0.05f, flatGround);
        FR_REQUIRE(fireStep.shotHitAnimal);
        FR_REQUIRE(fireStep.wildlifeShotImpact.bloodDropActivated);

        fireIn.weapon.fireHeld = false;
        std::size_t totalDrops = fireStep.bloodDrops.size();
        for (int t = 0; t < 10; ++t) {
            const auto tick = bloodSession.step(fireIn, 0.05f, flatGround);
            const pp::Point curPos = bloodSession.animals()[0].agent.position;
            // 0x004501C5..0x00450244 emits 3 decals per blood-drop trigger.
            FR_REQUIRE(tick.bloodDrops.size() % pp::kBloodDropDecalCountPerSpawn == 0u);
            for (std::size_t d = 0u; d < tick.bloodDrops.size(); ++d) {
                const auto& drop = tick.bloodDrops[d];
                FR_REQUIRE(drop.actorId == 8804u);
                FR_REQUIRE(drop.animalIndex == 0u);
                // actorScale (1.0 unshrunk) * (bloodSize 50.0 * 0.01) * rng(0.8..1.2) = [0.4, 0.6]
                FR_REQUIRE(drop.scale >= 0.39f && drop.scale <= 0.61f);
                // Initial jitter [-1, +1] + (step+1) random-walk steps of [-1, +1].
                const std::size_t walkIdx = d % pp::kBloodDropDecalCountPerSpawn;
                const float maxOffset =
                    static_cast<float>(walkIdx + 2u) * pp::kBloodDropJitterRange + 1e-4f;
                FR_REQUIRE(std::fabs(drop.position.x - curPos.x) <= maxOffset);
                FR_REQUIRE(std::fabs(drop.position.z - curPos.z) <= maxOffset);
                if (walkIdx > 0u) {
                    const auto& prev = tick.bloodDrops[d - 1u];
                    FR_REQUIRE(std::fabs(drop.position.x - prev.position.x) <=
                               pp::kBloodDropJitterRange + 1e-4f);
                    FR_REQUIRE(std::fabs(drop.position.z - prev.position.z) <=
                               pp::kBloodDropJitterRange + 1e-4f);
                    FR_REQUIRE(std::fabs(drop.scale - prev.scale) <= 1e-6f);
                }
            }
            totalDrops += tick.bloodDrops.size();
        }
        FR_REQUIRE(totalDrops >= pp::kBloodDropDecalCountPerSpawn);
        FR_REQUIRE(totalDrops % pp::kBloodDropDecalCountPerSpawn == 0u);

        // Verify FieldRuntime accumulates blood-drop decals, enforces cap, and clears on reset.
        const pp::ZoneMap bloodMap = buildSyntheticOutdoorZone();
        pp::WalkRuntime bloodWalk = pp::WalkRuntime::create(bloodMap);
        FR_REQUIRE(bloodWalk.mutableSession().placeAtPlayerStart() == pp::GroundRejectReason::None);
        const pp::Point startFoot = bloodWalk.currentFrame().footPosition;

        pp::FieldRuntimeConfig rtBloodCfg{};
        FR_REQUIRE(rtBloodCfg.maxBloodDropDecals == pp::kOriginalDecalCellCap);
        FR_REQUIRE(rtBloodCfg.maxFootprintDecals == pp::kOriginalDecalCellCap);
        FR_REQUIRE(pp::kOriginalDecalCellCap == 60u);
        FR_REQUIRE(pp::kBloodDropDecalCountPerSpawn == 3u);
        FR_REQUIRE(std::fabs(pp::computeBloodDropJitterOffset(0.0, 1.0f) + 1.0f) < 1e-6f);
        FR_REQUIRE(std::fabs(pp::computeBloodDropJitterOffset(1.0, 1.0f) - 1.0f) < 1e-6f);
        rtBloodCfg.maxBloodDropDecals = 2u;
        rtBloodCfg.session.weapon.payload = pp::makeDamageShotPayload(25.0f, false);
        rtBloodCfg.session.weapon.maxRange = 200.0f;
        rtBloodCfg.session.player.chargeContactDamage = 0.0f;
        pp::FieldMissionConfig rtBloodMission{};
        rtBloodMission.objectives.push_back(bloodObj);
        rtBloodCfg.missionOverride = rtBloodMission;
        pp::FieldLoadedActor loadedBlood{};
        loadedBlood.huntSpawnIndex = 0u;
        loadedBlood.spawn.actorName = "blood_test_actor";
        loadedBlood.spawn.speciesName = "Utahraptor";
        loadedBlood.spawn.species = pp::DinosaurSpecies::Utahraptor;
        loadedBlood.spawn.x = startFoot.x;
        loadedBlood.spawn.y = startFoot.y;
        loadedBlood.spawn.z = startFoot.z + 10.0f;
        loadedBlood.spawn.hasResolvedGround = true;
        loadedBlood.spawn.groundY = startFoot.y;
        loadedBlood.speciesOverride = bloodSp;
        loadedBlood.speciesOverride->maxHealth = 100.0f;
        loadedBlood.speciesOverride->minBloodDropRateMs = 50;
        loadedBlood.speciesOverride->maxBloodDropRateMs = 50;
        loadedBlood.speciesOverride->minBloodDropTimeMs = 1000;
        loadedBlood.speciesOverride->maxBloodDropTimeMs = 1000;
        loadedBlood.speciesOverride->bloodSize = 50.0f;
        const std::vector<pp::FieldLoadedActor> loadedBloodActors{loadedBlood};

        pp::FieldRuntime rtBlood =
            pp::FieldRuntime::create(bloodWalk, nullptr, nullptr, nullptr, rtBloodCfg, &loadedBloodActors);
        FR_REQUIRE(rtBlood.actors().size() == 1u);
        const pp::ActorId expectedActorId = rtBlood.actors().front().actorId;
        const pp::Point targetEye{loadedBlood.spawn.x,
                                  rtBlood.actors().front().position.y + 1.0f,
                                  loadedBlood.spawn.z};
        const pp::Point rayOrigin = bloodWalk.currentFrame().cameraPose.eye;
        const pp::Point rayDir{targetEye.x - rayOrigin.x,
                               targetEye.y - rayOrigin.y,
                               targetEye.z - rayOrigin.z};
        pp::FieldTickInput rtFire{};
        rtFire.focused = true;
        rtFire.weapon.focused = true;
        rtFire.weapon.fireHeld = true;
        rtFire.hasRayOverride = true;
        rtFire.rayOverride.origin = rayOrigin;
        rtFire.rayOverride.direction = rayDir;
        const auto rtFireStep = rtBlood.step(bloodWalk, rtFire, 0.05f);
        FR_REQUIRE(rtFireStep.sim.shotHitAnimal);
        FR_REQUIRE(rtFireStep.sim.wildlifeShotImpact.bloodDropActivated);

        rtFire.weapon.fireHeld = false;
        rtFire.hasRayOverride = false;
        for (int t = 0; t < 8; ++t) {
            (void)rtBlood.step(bloodWalk, rtFire, 0.05f);
        }
        FR_REQUIRE(rtBlood.stats().bloodDropsEmitted >= 3u);
        FR_REQUIRE(rtBlood.bloodDropDecals().size() == 2u);
        for (const auto& decal : rtBlood.bloodDropDecals()) {
            FR_REQUIRE(decal.actorId == expectedActorId);
            FR_REQUIRE(decal.scale >= 0.39f && decal.scale <= 0.61f);
        }
        const std::uint64_t emittedBeforeClear = rtBlood.stats().bloodDropsEmitted;
        rtBlood.clearBloodDropDecals();
        FR_REQUIRE(rtBlood.bloodDropDecals().empty());
        FR_REQUIRE(rtBlood.stats().bloodDropsEmitted == emittedBeforeClear);
        const auto bloodFrame = bloodWalk.currentFrame();
        rtBlood.reset(&bloodWalk.sampler(), &bloodFrame);
        FR_REQUIRE(rtBlood.bloodDropDecals().empty());
        FR_REQUIRE(rtBlood.stats().bloodDropsEmitted == 0u);
    }

    // Verify FieldSession::step and FieldRuntime emit/buffer dry footprint decals
    // driven by Dinosaurs.sss FootPrintScale (100 = full size).
    {
        const pp::ZoneMap fpMap = buildSyntheticOutdoorZone();
        pp::WalkRuntime fpWalk = pp::WalkRuntime::create(fpMap);
        FR_REQUIRE(fpWalk.mutableSession().placeAtPlayerStart() == pp::GroundRejectReason::None);
        const pp::Point fpStartFoot = fpWalk.currentFrame().footPosition;

        pp::FieldRuntimeConfig rtFpCfg{};
        rtFpCfg.maxFootprintDecals = 2u;
        rtFpCfg.session.player.chargeContactDamage = 0.0f;

        pp::FieldLoadedActor loadedFp{};
        loadedFp.huntSpawnIndex = 0u;
        loadedFp.spawn.actorName = "trex_fp";
        loadedFp.spawn.speciesName = "T-Rex";
        loadedFp.spawn.species = pp::DinosaurSpecies::TRex;
        loadedFp.spawn.x = fpStartFoot.x;
        loadedFp.spawn.y = fpStartFoot.y;
        loadedFp.spawn.z = fpStartFoot.z + 8.0f;
        loadedFp.spawn.hasResolvedGround = true;
        loadedFp.spawn.groundY = fpStartFoot.y;
        loadedFp.speciesOverride = pp::WildlifeSpeciesTuning{};
        loadedFp.speciesOverride->maxHealth = 200.0f;
        loadedFp.speciesOverride->wanderSpeed = 5.0f;
        loadedFp.speciesOverride->footstepStrideMeters = 0.25f;
        loadedFp.speciesOverride->footPrintScale = 120.0f;
        loadedFp.speciesOverride->emitFootstepAudioCues = true;
        loadedFp.speciesOverride->footSounds = {"step0.wav", "step1.wav"};
        loadedFp.speciesOverride->canFlee = false;
        loadedFp.speciesOverride->canCharge = false;
        loadedFp.speciesOverride->aggression = 0.0f;
        loadedFp.speciesOverride->idleMinSeconds = 0.0f;
        loadedFp.speciesOverride->idleMaxSeconds = 0.0f;
        loadedFp.speciesOverride->wanderMinSeconds = 5.0f;
        loadedFp.speciesOverride->wanderMaxSeconds = 5.0f;
        const std::vector<pp::FieldLoadedActor> loadedFpActors{loadedFp};

        pp::FieldRuntime rtFp =
            pp::FieldRuntime::create(fpWalk, nullptr, nullptr, nullptr, rtFpCfg, &loadedFpActors);
        FR_REQUIRE(rtFp.actors().size() == 1u);
        FR_REQUIRE(rtFp.footprintDecals().empty());

        pp::FieldTickInput fpIn{};
        fpIn.focused = true;
        for (int t = 0; t < 20; ++t) {
            (void)rtFp.step(fpWalk, fpIn, 0.1f);
        }
        FR_REQUIRE(rtFp.stats().footprintsEmitted >= 3u);
        FR_REQUIRE(rtFp.footprintDecals().size() == 2u);
        for (const auto& fp : rtFp.footprintDecals()) {
            FR_REQUIRE(std::fabs(fp.scale - 1.2f) < 1e-4f);
            FR_REQUIRE(std::isfinite(fp.yawRad));
            FR_REQUIRE(fp.species == pp::DinosaurSpecies::TRex);
        }
        const std::uint64_t fpEmittedBeforeClear = rtFp.stats().footprintsEmitted;
        rtFp.clearFootprintDecals();
        FR_REQUIRE(rtFp.footprintDecals().empty());
        FR_REQUIRE(rtFp.stats().footprintsEmitted == fpEmittedBeforeClear);
        const auto fpFrame = fpWalk.currentFrame();
        rtFp.reset(&fpWalk.sampler(), &fpFrame);
        FR_REQUIRE(rtFp.footprintDecals().empty());
        FR_REQUIRE(rtFp.stats().footprintsEmitted == 0u);
    }

    // Verify FieldSession::step emits opt-in hunter dry footprint events (footprint_hunter.stx)
    // and skips Water and Quicksand surfaces.
    {
        auto flatGround = [](float, float) {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            return s;
        };

        pp::FieldSessionConfig cfg{};
        cfg.player.emitFootstepAudioCues = false;
        cfg.player.emitHunterFootprints = true;
        cfg.player.hunterFootprintScale = 0.8f;
        cfg.player.footstepStrideMeters = 1.0f;
        cfg.mission.missionId = "hunter_footprint_test";
        cfg.mission.autoCompleteOnRequiredMet = false;
        pp::FieldObjectiveSpec obj{};
        obj.id = "survive";
        obj.role = pp::ObjectiveRole::Required;
        obj.targetCount = 1u;
        cfg.mission.objectives = {obj};

        pp::FieldSession session(cfg, {});
        pp::FieldSessionInput in{};
        in.player.present = true;
        in.player.footPosition = pp::Point{0.f, 0.f, 0.f};
        in.player.eyePosition = pp::Point{0.f, 1.7f, 0.f};
        in.player.aimDirection = pp::Point{1.f, 0.f, 0.f}; // yaw = +pi/2
        in.player.footstepSurface = pp::PlayerFootstepSurface::Default;
        const auto s0 = session.step(in, 0.1f, flatGround);
        FR_REQUIRE(s0.footprints.empty());

        in.player.footPosition = pp::Point{1.2f, 0.f, 0.f};
        const auto s1 = session.step(in, 0.1f, flatGround);
        FR_REQUIRE(s1.footprints.size() == 1u);
        FR_REQUIRE(s1.audioCues.empty());
        FR_REQUIRE(s1.footprints[0].isHunter);
        FR_REQUIRE(s1.footprints[0].species == pp::DinosaurSpecies::Unknown);
        FR_REQUIRE(std::fabs(s1.footprints[0].scale - 0.8f) < 1e-4f);
        FR_REQUIRE(std::fabs(s1.footprints[0].yawRad - 1.5707963f) < 1e-3f);
        const bool firstLeft = s1.footprints[0].leftFoot;

        // Second dry step alternates leftFoot.
        in.player.footPosition = pp::Point{2.4f, 0.f, 0.f};
        const auto s2 = session.step(in, 0.1f, flatGround);
        FR_REQUIRE(s2.footprints.size() == 1u);
        FR_REQUIRE(s2.footprints[0].leftFoot != firstLeft);

        // Water and Quicksand skip hunter footprint decals.
        in.player.footstepSurface = pp::PlayerFootstepSurface::Water;
        in.player.footPosition = pp::Point{3.6f, 0.f, 0.f};
        const auto sWater = session.step(in, 0.1f, flatGround);
        FR_REQUIRE(sWater.footprints.empty());

        in.player.footstepSurface = pp::PlayerFootstepSurface::Quicksand;
        in.player.footPosition = pp::Point{4.8f, 0.f, 0.f};
        const auto sSand = session.step(in, 0.1f, flatGround);
        FR_REQUIRE(sSand.footprints.empty());
    }

    // 78) FieldMissionSnapshot & FieldBridge::logSummary propagate original mission scoring/recap fields.
    {
        const pp::ZoneMap map = buildSyntheticOutdoorZone();
        pp::WalkRuntime walkRuntime = pp::WalkRuntime::create(map);
        const pp::ActorPlaybackScene emptyPlayback{};
        const pp::HuntSpawnResult emptyHunt{};

        pp::FieldMissionConfig mCfg{};
        mCfg.missionId = "recap-test";
        mCfg.missionName = "Recap Test";
        mCfg.mapName = "synthetic";
        mCfg.episodeNumber = 2;
        mCfg.missionIndex = 3;
        mCfg.specialKind = static_cast<std::int32_t>(pp::MissionSpecialKind::PayByPound);
        mCfg.missionPay = 1000;
        mCfg.perTakePayFlag = false;
        mCfg.winWeightLbs = 5000;
        mCfg.winTimeSeconds = 180;
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj-1";
        obj.targetCount = 1u;
        obj.reward = 1000;
        mCfg.objectives.push_back(obj);

        pp::FieldBridgeConfig bCfg{};
        bCfg.enableReticle = false;
        bCfg.runtime.missionOverride = mCfg;
        pp::FieldBridge bridge = pp::FieldBridge::create(
            walkRuntime, emptyPlayback, emptyHunt, nullptr, nullptr, bCfg);

        const pp::FieldMissionSnapshot& snap = bridge.runtime().missionSnapshot();
        FR_REQUIRE(snap.episodeNumber == 2);
        FR_REQUIRE(snap.missionIndex == 3);
        FR_REQUIRE(snap.specialKind == static_cast<std::int32_t>(pp::MissionSpecialKind::PayByPound));
        FR_REQUIRE(snap.missionPay == 1000);
        FR_REQUIRE(!snap.perTakePayFlag);
        FR_REQUIRE(snap.payDisplay == "1000 / ton");
        FR_REQUIRE(snap.rescueCostCredits == 500);
        FR_REQUIRE(snap.starsEligible);
        FR_REQUIRE(snap.winWeightLbs == 5000);
        FR_REQUIRE(snap.winTimeSeconds == 180);
        FR_REQUIRE(!snap.metWinWeight);
        FR_REQUIRE(!snap.metWinTime);
        FR_REQUIRE_NEAR(snap.totalWeightTaken, 0.0, 1e-6);

        std::ostringstream oss;
        bridge.logSummary(oss, "recap-test");
        const std::string log = oss.str();
        FR_REQUIRE(log.find("total_weight=0.0000") != std::string::npos);
        FR_REQUIRE(log.find("win_weight=5000") != std::string::npos);
        FR_REQUIRE(log.find("met_win_weight=0") != std::string::npos);
        FR_REQUIRE(log.find("win_time=180") != std::string::npos);
        FR_REQUIRE(log.find("met_win_time=0") != std::string::npos);
        FR_REQUIRE(log.find("episode=2") != std::string::npos);
        FR_REQUIRE(log.find("mission_index=3") != std::string::npos);
        FR_REQUIRE(log.find("special_kind=4") != std::string::npos);
        FR_REQUIRE(log.find("mission_pay=1000") != std::string::npos);
        FR_REQUIRE(log.find("per_take_pay=0") != std::string::npos);
        FR_REQUIRE(log.find("pay_display=\"1000 / ton\"") != std::string::npos);
        FR_REQUIRE(log.find("rescue_cost=500") != std::string::npos);
        FR_REQUIRE(log.find("stars_eligible=1") != std::string::npos);
    }

    std::cout << "field_runtime_synthetic PASS\n";
}

// ---------------------------------------------------------------------------
// Outdoor Mission Corpus Integration Suite (PREY_SSS_ROOT + PREY_ZONE_ROOT)
// ---------------------------------------------------------------------------

struct CorpusMissionCase {
    const char* missionName;
    const char* expectedZoneFile;
    std::uint32_t seed;
    std::optional<int> needIndex;
    bool normalizeAliases;
};

void runCorpusTests(const fs::path& sssRoot,
                    const fs::path& zoneRoot,
                    const std::optional<fs::path>& catalogPath,
                    const std::optional<std::string>& onlyMission,
                    std::optional<std::uint32_t> seedOverride) {
    const pp::MissionScript missions = pp::parseMissionScript(readTextFile(sssRoot / "Missions.sss"));
    const pp::DinosaurScript dinos = pp::parseDinosaurScript(readTextFile(sssRoot / "Dinosaurs.sss"));
    const fs::path equipPath = sssRoot / "Equip.sss";
    std::size_t equipCount = 0u;
    if (fs::exists(equipPath)) {
        const pp::EquipmentScript equip = pp::parseEquipmentScript(readTextFile(equipPath));
        FR_REQUIRE(equip.diagnostics.empty());
        FR_REQUIRE(equip.items.size() == 9u);
        FR_REQUIRE(equip.findByKind(pp::EquipmentKind::CallBox) != nullptr);
        FR_REQUIRE(equip.findByKind(pp::EquipmentKind::Binoculars) != nullptr);
        FR_REQUIRE(equip.findByKind(pp::EquipmentKind::WeaponScope) != nullptr);
        FR_REQUIRE(equip.findByKind(pp::EquipmentKind::DinoBait) != nullptr);
        FR_REQUIRE(equip.findByKind(pp::EquipmentKind::Nightvision) != nullptr);
        FR_REQUIRE(equip.findByKind(pp::EquipmentKind::StasisMine) != nullptr);
        FR_REQUIRE(equip.findByKind(pp::EquipmentKind::ThermalOptics) != nullptr);
        FR_REQUIRE(equip.findByKind(pp::EquipmentKind::MappingDevice) != nullptr);
        FR_REQUIRE(equip.findByKind(pp::EquipmentKind::CoverScent) != nullptr);
        equipCount = equip.items.size();
    }
    const fs::path weatherPath = sssRoot / "weather.sss";
    if (fs::exists(weatherPath)) {
        const pp::WeatherScript weather = pp::parseWeatherScript(readTextFile(weatherPath));
        FR_REQUIRE(weather.diagnostics.empty());
        FR_REQUIRE(weather.hasWeatherObject);
        FR_REQUIRE(weather.weather.thunderCues.size() == 2u);
        FR_REQUIRE(weather.weather.lightningModels.size() == 1u);
        FR_REQUIRE(weather.weather.elementNames.size() == 1u);
        FR_REQUIRE(weather.findElementByMapTag("MapAllowRain") != nullptr);
        FR_REQUIRE(weather.findElementByMapTag("MapAllowSnow") != nullptr);
    }

    std::optional<pp::Catalog> catalog;
    if (catalogPath.has_value()) {
        pp::Reader catReader(*catalogPath);
        catalog.emplace(catReader);
    }

    pp::Reader r13(zoneRoot / "cretaceous13.zon");
    const pp::ZoneMap map13(r13);
    pp::Reader r24(zoneRoot / "cretaceous24.zon");
    const pp::ZoneMap map24(r24);

    pp::WalkRuntime walk13 = pp::WalkRuntime::create(map13);
    pp::WalkRuntime walk24 = pp::WalkRuntime::create(map24);
    FR_REQUIRE(walk13.isGrounded() && walk24.isGrounded());

    const std::array<CorpusMissionCase, 4> defaultCases{{
        {"Mission11", "cretaceous13.zon", 0x11001301u, std::nullopt, false},
        {"Mission31", "cretaceous13.zon", 0x31001301u, std::nullopt, false},
        {"Mission21", "cretaceous24.zon", 0x21002401u, std::nullopt, false},
        {"Mission27", "cretaceous24.zon", 0x27002401u, 2, true},
    }};

    std::size_t ranCount = 0u, creditedC13 = 0u, creditedC24 = 0u;
    auto runOne = [&](const CorpusMissionCase& mc) {
        const pp::MissionSpec* spec = missions.findMission(mc.missionName);
        FR_REQUIRE(spec != nullptr);
        const std::string mapLower = toLowerAscii(spec->mapName);
        const bool isC13 = (mapLower == "cretaceous13.zon");
        const bool isC24 = (mapLower == "cretaceous24.zon");
        FR_REQUIRE(isC13 || isC24);
        if (mc.expectedZoneFile != nullptr && mc.expectedZoneFile[0] != '\0') {
            FR_REQUIRE(mapLower == toLowerAscii(mc.expectedZoneFile));
        }

        pp::HuntSpawnOptions spawnOpts{};
        spawnOpts.catalog = catalog.has_value() ? &(*catalog) : nullptr;
        spawnOpts.needIndex = mc.needIndex;
        if (mc.normalizeAliases) spawnOpts.speciesAliasPolicy = pp::HuntSpeciesAliasPolicy::NormalizeKnownAliases;

        const pp::HuntSpawnResult hunt = pp::spawnHuntDinosaurs(
            missions, dinos, isC13 ? map13 : map24, mc.missionName, seedOverride.value_or(mc.seed), spawnOpts);
        const auto sum = verifyFieldRuntimeMission(
            isC13 ? walk13 : walk24, hunt, *spec, dinos, mc.missionName, false);
        ++ranCount;
        if (sum.objectiveCredited) {
            if (isC13) ++creditedC13; else ++creditedC24;
        }
    };

    if (onlyMission.has_value()) {
        bool matched = false;
        for (const CorpusMissionCase& mc : defaultCases) {
            if (toLowerAscii(mc.missionName) == toLowerAscii(*onlyMission)) {
                runOne(mc);
                matched = true;
                break;
            }
        }
        if (!matched) {
            const pp::MissionSpec* spec = missions.findMission(*onlyMission);
            FR_REQUIRE(spec != nullptr);
            runOne(CorpusMissionCase{
                spec->objectName.c_str(),
                "",
                seedOverride.value_or(0x12345678u),
                spec->usesNeedGroups() ? std::optional<int>(1) : std::nullopt,
                true,
            });
        }
    } else {
        for (const CorpusMissionCase& mc : defaultCases) runOne(mc);
        FR_REQUIRE(creditedC13 >= 1u && creditedC24 >= 1u);
    }

    FR_REQUIRE(ranCount >= 1u);
    std::cout << "field_runtime_corpus PASS missions=" << ranCount
              << " credited_c13=" << creditedC13
              << " credited_c24=" << creditedC24
              << " equip_items=" << equipCount << '\n';
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            runSyntheticTests();
            return 0;
        }

        std::optional<fs::path> sssRoot, zoneRoot, catalogPath;
        std::optional<std::string> onlyMission;
        std::optional<std::uint32_t> seedOverride;

        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            auto needValue = [&](const char* flag) -> std::string {
                if (i + 1 >= argc) throw std::runtime_error(std::string("missing value after ") + flag);
                return std::string(argv[++i]);
            };
            if (arg == "--sss") sssRoot = fs::path(needValue("--sss"));
            else if (arg == "--zones") zoneRoot = fs::path(needValue("--zones"));
            else if (arg == "--catalog") catalogPath = fs::path(needValue("--catalog"));
            else if (arg == "--only") onlyMission = needValue("--only");
            else if (arg == "--seed") seedOverride = static_cast<std::uint32_t>(std::stoul(needValue("--seed"), nullptr, 0));
            else throw std::runtime_error(
                "usage: PreyFieldRuntimeTests [--sss <dir> --zones <dir> [--catalog <file>] [--only <MissionNN>] [--seed <u32>]]");
        }

        FR_REQUIRE(sssRoot.has_value() && zoneRoot.has_value());
        runCorpusTests(*sssRoot, *zoneRoot, catalogPath, onlyMission, seedOverride);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
