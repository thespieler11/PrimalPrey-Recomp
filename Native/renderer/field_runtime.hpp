#pragma once

// <winuser.h> (via <windows.h>) defines DrawState as DrawStateA/DrawStateW,
// which collides with pp::DrawState in core/scene.hpp.
#ifdef DrawState
#undef DrawState
#endif

#include "core/bounds.hpp"
#include "core/camera.hpp"
#include "core/field_objectives.hpp"
#include "core/field_session.hpp"
#include "core/field_weapon.hpp"
#include "core/geometry.hpp"
#include "core/ground_walk.hpp"
#include "core/hunt.hpp"
#include "core/scene.hpp"
#include "core/shot_trace.hpp"
#include "core/wildlife.hpp"
#include "core/zone_walk.hpp"
#include "input/input.hpp"
#include "input/walk_input.hpp"
#include "renderer/blood_drop_decals.hpp"
#include "renderer/footprint_decals.hpp"
#include "renderer/walk_runtime.hpp"

#ifdef DrawState
#undef DrawState
#endif

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <ios>
#include <limits>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pp {

// Original compact portable C++17 gameplay runtime adapter bridging:
//   - Native/core/field_session.hpp    (FieldSession: wildlife AI, weapon fire/aim/reload, objectives)
//   - Native/core/hunt.hpp             (HuntSpawnResult / HuntDinosaurSpawn / MissionSpec / DinosaurScript)
//   - Native/core/zone_walk.hpp        (ZoneWalkSampler / ZoneWalkFrame)
//   - Native/renderer/walk_runtime.hpp (WalkRuntime / WalkFrameView)
//
// Converts loaded hunt actors into deterministic FieldSession wildlife agents, steps walk +
// weapon + wildlife + mission rules each tick (with zoomed look scaling, optical FOV zoom,
// optional ZoneWalkSampler terrain occlusion/LOS, and incapacitation state), and emits
// updated world positions, orientations, world-transform deltas, and mission/HUD snapshots
// ready to wire into zone_capture.cpp without modifying rendering internals.

inline constexpr std::size_t kInvalidFieldIndex = static_cast<std::size_t>(-1);
inline constexpr ActorId kFirstFieldActorId = 100u;

inline const char* fieldMissionStatusLabel(MissionStatus status) noexcept {
    switch (status) {
        case MissionStatus::Active: return "active";
        case MissionStatus::Succeeded: return "succeeded";
        case MissionStatus::Failed: return "failed";
    }
    return "unknown";
}

inline const char* fieldMissionFailureLabel(MissionFailureReason reason) noexcept {
    switch (reason) {
        case MissionFailureReason::None: return "none";
        case MissionFailureReason::InvalidMission: return "invalid_mission";
        case MissionFailureReason::TimeExpired: return "time_expired";
        case MissionFailureReason::ProhibitedTarget: return "prohibited_target";
        case MissionFailureReason::WrongOutcome: return "wrong_outcome";
        case MissionFailureReason::UnauthorizedTargetLimit: return "unauthorized_target_limit";
        case MissionFailureReason::HunterDowned: return "hunter_downed";
        case MissionFailureReason::TargetsExhausted: return "targets_exhausted";
        case MissionFailureReason::Aborted: return "aborted";
    }
    return "unknown";
}

inline const char* fieldVitalStatusLabel(ActorVitalStatus status) noexcept {
    switch (status) {
        case ActorVitalStatus::Awake: return "awake";
        case ActorVitalStatus::Asleep: return "asleep";
        case ActorVitalStatus::Defeated: return "defeated";
    }
    return "unknown";
}

inline const char* fieldWeaponBlockReasonLabel(FieldWeaponBlockReason reason) noexcept {
    switch (reason) {
        case FieldWeaponBlockReason::None: return "none";
        case FieldWeaponBlockReason::NoFireInput: return "no_fire_input";
        case FieldWeaponBlockReason::WaitingForTriggerRelease: return "waiting_for_trigger_release";
        case FieldWeaponBlockReason::Cooldown: return "cooldown";
        case FieldWeaponBlockReason::Reloading: return "reloading";
        case FieldWeaponBlockReason::Empty: return "empty";
        case FieldWeaponBlockReason::InvalidParameters: return "invalid_parameters";
        case FieldWeaponBlockReason::InvalidRay: return "invalid_ray";
    }
    return "unknown";
}

// Descriptor for one loaded hunt actor passed from zone_capture.cpp into FieldRuntime.
struct FieldLoadedActor {
    std::size_t huntSpawnIndex = kInvalidFieldIndex;
    std::size_t placementIndex = kInvalidFieldIndex;
    std::size_t playbackActorIndex = kInvalidFieldIndex;
    HuntDinosaurSpawn spawn{};
    std::optional<Bounds> initialWorldBounds; // Optional tight frame-0 world AABB for shot hitboxes
    std::optional<WildlifeSpeciesTuning> speciesOverride;
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell default gamepad weapon bindings.
struct FieldPadWeaponBindings {
    pp::input::Control reloadButton = pp::input::Control::West;
    pp::input::Control zoomInButton = pp::input::Control::RB;
    pp::input::Control zoomOutButton = pp::input::Control::LB;
    pp::input::TriggerSettings triggers{};
};

struct FieldTickInput {
    pp::input::WalkInput walk{};
    FieldWeaponInput weapon{};
    bool focused = true;
    bool hasRayOverride = false;
    FieldWeaponRay rayOverride{};
    bool requestExtract = false;
    bool failExtractIfIncomplete = false;
    bool requestAbort = false;
    bool confirmClaimPressed = false;
    bool baitPressed = false;
    bool minePressed = false;
    bool coverScentActive = false;
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell fallback species tuning defaults (bounds, HP, aggression, speeds, slope/water limits).
struct FieldSpeciesTuningPolicy {
    float minHalfExtent = 0.35f;
    float defaultHalfExtentXZ = 0.85f;
    float defaultHalfExtentY = 1.0f;
    float defaultMaxHealth = 100.0f;
    float predatorAggression = 0.75f;
    float preyAggression = 0.10f;
    float predatorChargeSpeed = 9.0f;
    float preyFleeSpeed = 8.0f;
    float defaultWanderSpeed = 2.4f;
    float maxSlopeRadians = kDefaultGroundMaxSlopeRadians;
    float maxWaterDepth = kDefaultGroundMaxWaterDepth;
    bool scaleHealthFromDinosaurScript = true;
    bool emitFootstepAudioCues = false; // Opt-in: emits DinoFootSounds/DinoSplashSounds cues (exe 0x0044A430..0x0044A5F7).
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell runtime policy defaults (occlusion/sight march params, incapacitated roll, freeze flags).
struct FieldRuntimeConfig {
    FieldSessionConfig session{};
    HuntMissionAdapterOptions missionAdapter{};
    std::optional<FieldMissionConfig> missionOverride;
    FieldSpeciesTuningPolicy speciesTuning{};

    bool syncWildlifeBoundsFromSampler = true;
    bool placeAnimalsOnCreate = true;
    bool skipUnresolvedGroundSpawns = true;
    bool autoSelectWeaponPayloadFromMission = false;

    bool enableTerrainShotOcclusion = true;
    float terrainOcclusionStep = 1.0f;
    std::uint32_t terrainOcclusionMaxSteps = 512u;

    bool enableTerrainSightOcclusion = true;
    float terrainSightStep = 2.0f;
    std::uint32_t terrainSightMaxSteps = 64u;

    bool alignActorPitchToTerrainSlope = true;
    float yawSign = 1.0f; // Matches zone_capture.cpp / placed_models.hpp ModelTransformOptions::yawSign
    float incapacitatedRollRadians = 1.5707963268f; // Visual side-lying roll on Asleep/Defeated (0 disables)
    bool freezeWalkOnPlayerDowned = true;
    bool freezeWalkOnMissionEnd = false;

    // Original binary shared decal spawner 0x0046DF34 (0x0046DFA2: mov [ebp-0x28], 0x3c)
    // caps decals per cell at 60 and evicts the oldest matching entry (called by both
    // blood-drop spawner 0x0045023F and footprint spawner 0x00450685).
    // Match-long footprint cap used by live hunts so dinosaur tracks persist
    // across the entire match for tracking (while keeping kOriginalDecalCellCap
    // as the default for original-parity unit tests).
    static constexpr std::size_t kMatchLongFootprintDecalCap = 8192u;

    std::size_t maxBloodDropDecals = kOriginalDecalCellCap;
    std::size_t maxFootprintDecals = kOriginalDecalCellCap;

    std::uint32_t fallbackRngSeed = 1u;
    int fallbackTimeOfDayHour = 12;
    std::optional<int> timeOfDayHourOverride;
    std::optional<double> windMph;
    double windDirectionDeg = 0.0;
};

// Configures FieldRuntimeConfig wind from speed in mph (converted via SWeather::vtable[1]
// constants in setWildlifeWindFromMphAndDeg) and heading in degrees (0 = +Z, +90 = +X).
inline void configureFieldRuntimeWindFromMphAndDeg(FieldRuntimeConfig& cfg,
                                                   double windMph,
                                                   double windDirDeg) noexcept {
    cfg.windMph = windMph;
    cfg.windDirectionDeg = windDirDeg;
    setWildlifeWindFromMphAndDeg(cfg.session.wildlife, windMph, windDirDeg);
}

// Per-actor simulation & renderer synchronization snapshot updated every tick.
struct FieldActorSyncState {
    ActorId actorId = kInvalidActorId;
    std::size_t simIndex = 0u;
    std::size_t huntSpawnIndex = kInvalidFieldIndex;
    std::size_t placementIndex = kInvalidFieldIndex;
    std::size_t playbackActorIndex = kInvalidFieldIndex;
    std::string actorName;
    std::string speciesName;
    DinosaurSpecies species = DinosaurSpecies::Unknown;
    bool isFlyer = false;
    bool portaledAway = false;

    Point initialPosition{0.0f, 0.0f, 0.0f};
    float initialYawRadians = 0.0f;
    float initialPitchRadians = 0.0f;
    float initialRollRadians = 0.0f;
    float scale = 1.0f;
    float shrinkScale = 1.0f; // ActorVitalState::shrinkScale [0.1, 1.0] (0x0044BFC5/0x0044BFD8)
    GroundRejectReason initialPlacementReason = GroundRejectReason::None;

    Point position{0.0f, 0.0f, 0.0f};
    Point velocity{0.0f, 0.0f, 0.0f};
    float yawRadians = 0.0f;
    float pitchRadians = 0.0f;
    float rollRadians = 0.0f;
    bool grounded = false;
    Bounds worldBounds{};
    Matrix worldDeltaMatrix = identityMatrix();

    WildlifeBehaviorState behavior = WildlifeBehaviorState::Idle;
    ActorVitalStatus vitalStatus = ActorVitalStatus::Awake;
    bool incapacitated = false;
    bool asleep = false;
    bool defeated = false;
    bool freezeAnimation = false;
    bool hitThisTick = false;
    bool provokedThisTick = false;
    bool incapacitatedThisTick = false;
    bool wokeThisTick = false;
    bool behaviorChangedThisTick = false;

    float health = 100.0f;
    float maxHealth = 100.0f;
    float sleepMeter = 0.0f;
    float sleepThreshold = 100.0f;
    float sleepRemainingSeconds = 0.0f;
    float sleepPendingSeconds = 0.0f;
    float stunDelaySpeedScale = 1.0f; // computeDinosaurStunDelaySpeedScale [0.2, 1.0] (0x0044D9B5..0x0044DA20)
    float foamSpeedScale = 1.0f;      // computeDinosaurFoamSpeedScale [0.25, 1.0] (0x0044DA38..0x0044DA95)
    float tranqSpeedScale = 1.0f;     // computeDinosaurTranqSpeedScale [0.6, 1.0] (0x0044DA98..0x0044DADC)
    std::uint64_t timesHit = 0u;
};

struct FieldMissionSnapshot {
    std::string missionId;
    std::string missionName;
    std::string mapName;
    MissionStatus status = MissionStatus::Active;
    MissionFailureReason failureReason = MissionFailureReason::None;
    std::string failureDetail;
    double elapsedSeconds = 0.0;
    bool hasTimeLimit = false;
    double remainingTimeSeconds = 0.0;
    std::size_t requiredObjectives = 0u;
    std::size_t completedRequiredObjectives = 0u;
    std::size_t optionalObjectives = 0u;
    std::size_t completedOptionalObjectives = 0u;
    std::size_t failedObjectives = 0u;
    std::size_t uniqueTargetsTaken = 0u;
    std::size_t defeatedCount = 0u;
    std::size_t sedatedCount = 0u;
    std::int64_t earnedReward = 0;
    std::int64_t maxPossibleReward = 0;
    double totalWeightTaken = 0.0;
    std::int32_t winWeightLbs = 0;
    std::int32_t winTimeSeconds = 0;
    bool metWinWeight = false;
    bool metWinTime = false;
    std::int32_t episodeNumber = 0;
    std::int32_t missionIndex = 0;
    std::int32_t specialKind = 0;
    std::int32_t missionPay = 0;
    bool perTakePayFlag = false;
    std::string payDisplay;
    std::int32_t rescueCostCredits = 0;
    bool starsEligible = false;
    std::size_t totalActors = 0u;
    std::size_t awakeActors = 0u;
    std::size_t asleepActors = 0u;
    std::size_t defeatedActors = 0u;
};

struct FieldRuntimeStats {
    std::uint64_t ticksExecuted = 0u;
    double elapsedSeconds = 0.0;
    std::size_t actorsConverted = 0u;
    std::size_t actorsGrounded = 0u;
    std::size_t actorsUngrounded = 0u;
    std::uint64_t shotsFired = 0u;
    std::uint64_t shotsHitActor = 0u;
    std::uint64_t shotsHitWorld = 0u;
    std::uint64_t shotsMissed = 0u;
    std::uint64_t dryFires = 0u;
    std::uint64_t reloadsCompleted = 0u;
    std::uint64_t actorsIncapacitated = 0u;
    std::uint64_t actorsDefeated = 0u;
    std::uint64_t actorsSedated = 0u;
    std::uint64_t chargeContacts = 0u;
    std::uint64_t bloodDropsEmitted = 0u;
    std::uint64_t footprintsEmitted = 0u;
    double totalPlayerDamageTaken = 0.0;
};

struct FieldTickResult {
    ZoneWalkFrame walk{};
    FieldSessionStepResult sim{};
    FieldMissionSnapshot mission{};
    std::uint32_t ammoInMagazine = 0u;
    std::uint32_t magazineCapacity = 0u;
    std::uint32_t reserveAmmo = 0u;
    std::int32_t equipmentMode = kEquipmentModeDiscrete;
    float chargeValue = 0.0f;
    bool reloading = false;
    float reloadProgress = 0.0f;
    bool walkFrozen = false;
};

namespace detail {
namespace field_runtime {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kDegToRad = kPi / 180.0;
inline constexpr double kRadToDeg = 180.0 / kPi;

using Mat3d = std::array<std::array<double, 3>, 3>;

template <typename T>
constexpr T minVal(T a, T b) noexcept { return (b < a) ? b : a; }

template <typename T>
constexpr T maxVal(T a, T b) noexcept { return (a < b) ? b : a; }

inline float normalizeZeroF(float v) noexcept { return v == 0.0f ? 0.0f : v; }
inline double sanitizeFiniteD(double v) noexcept { return std::isfinite(v) ? v : 0.0; }

inline double sanitizeNonNegativeD(float v) noexcept {
    const double d = static_cast<double>(v);
    return (std::isfinite(d) && d > 0.0) ? d : 0.0;
}

inline float safeNarrowF(double v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    constexpr double kMaxF = static_cast<double>((std::numeric_limits<float>::max)());
    if (v > kMaxF) return (std::numeric_limits<float>::max)();
    if (v < -kMaxF) return -(std::numeric_limits<float>::max)();
    return normalizeZeroF(static_cast<float>(v));
}

inline std::uint64_t splitMix64(std::uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31u);
}

inline std::uint64_t deriveActorSeed(std::uint32_t huntSeed,
                                     std::size_t index,
                                     const HuntDinosaurSpawn& spawn) noexcept {
    std::uint64_t h = splitMix64(static_cast<std::uint64_t>(huntSeed) ^ 0xA5A5A5A55A5A5A5Aull);
    h = splitMix64(h ^ static_cast<std::uint64_t>(index + 1u));
    h = splitMix64(h ^ (static_cast<std::uint64_t>(spawn.herdIndex) << 16u) ^
                   static_cast<std::uint64_t>(spawn.memberIndexInHerd));
    return h == 0u ? 0x9E3779B97F4A7C15ull : h;
}

inline bool isDefaultPredatorSpecies(DinosaurSpecies sp) noexcept {
    return sp == DinosaurSpecies::TRex ||
           sp == DinosaurSpecies::Utahraptor ||
           sp == DinosaurSpecies::Troodon;
}

inline bool iequalsAscii(const std::string& a, const char* b) noexcept {
    if (b == nullptr) return false;
    std::size_t i = 0u;
    for (; i < a.size() && b[i] != '\0'; ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + ('a' - 'A'));
        if (ca != cb) return false;
    }
    return i == a.size() && b[i] == '\0';
}

inline bool hasReactionToken(const std::vector<std::string>& list, const char* token) noexcept {
    for (const std::string& entry : list) {
        if (iequalsAscii(entry, token)) return true;
    }
    return false;
}

inline bool reactionListCharges(const std::vector<std::string>& list) noexcept {
    return hasReactionToken(list, "Strike") ||
           hasReactionToken(list, "SoloStrike") ||
           hasReactionToken(list, "DiveStrike") ||
           hasReactionToken(list, "Surround");
}

inline bool reactionListDefends(const std::vector<std::string>& list) noexcept {
    return hasReactionToken(list, "Defend");
}

inline bool reactionListFlees(const std::vector<std::string>& list) noexcept {
    return hasReactionToken(list, "Scatter") ||
           hasReactionToken(list, "Stampede") ||
           hasReactionToken(list, "Flee");
}

inline Mat3d mulMat3d(const Mat3d& a, const Mat3d& b) noexcept {
    Mat3d out{};
    for (std::size_t r = 0u; r < 3u; ++r) {
        for (std::size_t c = 0u; c < 3u; ++c) {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
        }
    }
    return out;
}

inline Mat3d transposeMat3d(const Mat3d& m) noexcept {
    return Mat3d{{
        {m[0][0], m[1][0], m[2][0]},
        {m[0][1], m[1][1], m[2][1]},
        {m[0][2], m[1][2], m[2][2]},
    }};
}

// Row-vector Euler rotation matching zone_capture.cpp::makeStockEulerDelta3x3:
//   RotZ(-roll) * RotX(+pitch) * RotY(-yaw * yawSign)
// Maps +Z forward to (sin(yaw * yawSign), 0, cos(yaw * yawSign)) at pitch=roll=0.
// Signed side-slope roll in radians matching makeActorEuler3x3's RotZ(-roll) convention:
//   right = (cos(yaw), 0, -sin(yaw)); +roll lifts the +X (right) side when terrain rises to the right.
inline float computeHuntTerrainSlopeRollRadians(const std::array<float, 3>& surfaceNormal,
                                                float yawRadians) noexcept {
    if (!std::isfinite(surfaceNormal[0]) || !std::isfinite(surfaceNormal[1]) ||
        !std::isfinite(surfaceNormal[2]) || !std::isfinite(yawRadians)) {
        return 0.0f;
    }
    const double nx = static_cast<double>(surfaceNormal[0]);
    const double ny = static_cast<double>(surfaceNormal[1]);
    const double nz = static_cast<double>(surfaceNormal[2]);
    const double lenSq = nx * nx + ny * ny + nz * nz;
    if (!std::isfinite(lenSq) || lenSq <= 1e-12) {
        return 0.0f;
    }
    const double invLen = 1.0 / std::sqrt(lenSq);
    const double unx = nx * invLen;
    const double uny = std::abs(ny * invLen);
    const double unz = nz * invLen;
    if (uny <= 1e-6) {
        return 0.0f;
    }
    const double rx = std::cos(static_cast<double>(yawRadians));
    const double rz = -std::sin(static_cast<double>(yawRadians));
    // Terrain rising toward +right tilts the upward normal toward -right (dot < 0),
    // so -(N . right) > 0 => positive roll lifting the right side onto the uphill slope.
    const double sideSlope = -(unx * rx + unz * rz);
    const double roll = std::atan2(sideSlope, uny);
    if (!std::isfinite(roll)) {
        return 0.0f;
    }
    return static_cast<float>(std::clamp(roll, -0.55, 0.55));
}

inline Mat3d makeActorEuler3x3(double pitchRad, double yawRad, double rollRad, double yawSign) noexcept {
    const double p = sanitizeFiniteD(pitchRad);
    const double y = sanitizeFiniteD(yawRad) * (std::isfinite(yawSign) && yawSign != 0.0 ? yawSign : 1.0);
    const double r = sanitizeFiniteD(rollRad);
    const double cx = std::cos(p), sx = std::sin(p);
    const double cy = std::cos(y), sy = std::sin(y);
    const double cz = std::cos(r), sz = std::sin(r);

    const Mat3d rotZ{{{cz, sz, 0.0}, {-sz, cz, 0.0}, {0.0, 0.0, 1.0}}};
    const Mat3d rotX{{{1.0, 0.0, 0.0}, {0.0, cx, -sx}, {0.0, sx, cx}}};
    const Mat3d rotY{{{cy, 0.0, -sy}, {0.0, 1.0, 0.0}, {sy, 0.0, cy}}};
    return mulMat3d(mulMat3d(rotZ, rotX), rotY);
}

inline Mat3d makeActorRotationDelta3x3(float initPitch, float initYaw, float initRoll,
                                       float curPitch, float curYaw, float curRoll,
                                       float yawSign) noexcept {
    const Mat3d r0 = makeActorEuler3x3(initPitch, initYaw, initRoll, yawSign);
    const Mat3d r1 = makeActorEuler3x3(curPitch, curYaw, curRoll, yawSign);
    return mulMat3d(transposeMat3d(r0), r1);
}

inline Matrix makeWorldDeltaMatrix(Point initPivot, Point curPivot, const Mat3d& rotDelta) noexcept {
    const double p0x = sanitizeFiniteD(initPivot.x);
    const double p0y = sanitizeFiniteD(initPivot.y);
    const double p0z = sanitizeFiniteD(initPivot.z);
    const double rx = p0x * rotDelta[0][0] + p0y * rotDelta[1][0] + p0z * rotDelta[2][0];
    const double ry = p0x * rotDelta[0][1] + p0y * rotDelta[1][1] + p0z * rotDelta[2][1];
    const double rz = p0x * rotDelta[0][2] + p0y * rotDelta[1][2] + p0z * rotDelta[2][2];

    Matrix m = identityMatrix();
    for (std::size_t r = 0u; r < 3u; ++r) {
        for (std::size_t c = 0u; c < 3u; ++c) m[r][c] = safeNarrowF(rotDelta[r][c]);
        m[r][3] = 0.0f;
    }
    m[3][0] = safeNarrowF(sanitizeFiniteD(curPivot.x) - rx);
    m[3][1] = safeNarrowF(sanitizeFiniteD(curPivot.y) - ry);
    m[3][2] = safeNarrowF(sanitizeFiniteD(curPivot.z) - rz);
    m[3][3] = 1.0f;
    return m;
}

inline FieldMissionConfig makeFreeRoamMissionConfig(std::string mapName = {}) {
    FieldMissionConfig cfg{};
    cfg.missionId = "free_hunt";
    cfg.missionName = "Free Hunt";
    cfg.mapName = std::move(mapName);
    cfg.autoCompleteOnRequiredMet = false;
    FieldObjectiveSpec openObj{};
    openObj.id = "free_hunt_open";
    openObj.label = "Free Hunt";
    openObj.role = ObjectiveRole::Optional;
    openObj.outcomeReq = ObjectiveOutcomeReq::Any;
    openObj.targetCount = 1u;
    cfg.objectives.push_back(std::move(openObj));
    return cfg;
}

struct StreamStateGuard {
    std::ostream& os;
    std::ios::fmtflags flags;
    std::streamsize precision;
    explicit StreamStateGuard(std::ostream& stream) noexcept
        : os(stream), flags(stream.flags()), precision(stream.precision()) {}
    ~StreamStateGuard() noexcept { os.flags(flags); os.precision(precision); }
    StreamStateGuard(const StreamStateGuard&) = delete;
    StreamStateGuard& operator=(const StreamStateGuard&) = delete;
};

} // namespace field_runtime
} // namespace detail

// Terrain ray occluder backed by ZoneWalkSampler::sampleRaw (invoked only when a shot fires).
// PLACEHOLDER: pending PrimalPrey.exe parity — shell terrain ray-march step/bisection heuristic.
struct ZoneTerrainRayOccluder {
    const ZoneWalkSampler* sampler = nullptr;
    float stepDistance = 1.0f;
    std::uint32_t maxSteps = 512u;

    WorldOcclusionHit operator()(Point origin, Point unitDirection, float maxDistance) const noexcept {
        namespace dfr = detail::field_runtime;
        WorldOcclusionHit out{};
        if (sampler == nullptr ||
            !std::isfinite(origin.x) || !std::isfinite(origin.y) || !std::isfinite(origin.z) ||
            !std::isfinite(unitDirection.x) || !std::isfinite(unitDirection.y) ||
            !std::isfinite(unitDirection.z) || !std::isfinite(maxDistance) || maxDistance <= 0.0f) {
            return out;
        }

        const double maxD = static_cast<double>(maxDistance);
        const double baseStep =
            (std::isfinite(stepDistance) && stepDistance > 0.05f) ? static_cast<double>(stepDistance) : 1.0;
        const std::uint32_t cap = (maxSteps > 0u) ? maxSteps : 1u;
        const double step = dfr::maxVal(baseStep, maxD / static_cast<double>(cap));

        auto sampleHeightDiff = [&](double t, ZoneWalkSample& sampleOut) noexcept -> double {
            const float px = dfr::safeNarrowF(static_cast<double>(origin.x) + static_cast<double>(unitDirection.x) * t);
            const float py = dfr::safeNarrowF(static_cast<double>(origin.y) + static_cast<double>(unitDirection.y) * t);
            const float pz = dfr::safeNarrowF(static_cast<double>(origin.z) + static_cast<double>(unitDirection.z) * t);
            sampleOut = sampler->sampleRaw(px, pz);
            if (!sampleOut.hasTerrain || !std::isfinite(sampleOut.ground.groundY)) {
                return std::numeric_limits<double>::quiet_NaN();
            }
            return static_cast<double>(py) - static_cast<double>(sampleOut.ground.groundY);
        };

        double prevT = 0.0;
        ZoneWalkSample prevSample{};
        double prevDiff = sampleHeightDiff(0.0, prevSample);
        bool havePrev = std::isfinite(prevDiff);
        if (havePrev && prevDiff <= 0.0 && static_cast<double>(unitDirection.y) <= 0.0) {
            out.hit = true;
            out.distance = 0.0f;
            out.normal = prevSample.ground.hasNormal ? prevSample.ground.normal : Point{0.0f, 1.0f, 0.0f};
            return out;
        }

        for (std::uint32_t i = 1u; i <= cap; ++i) {
            const double curT = dfr::minVal(maxD, step * static_cast<double>(i));
            ZoneWalkSample curSample{};
            const double curDiff = sampleHeightDiff(curT, curSample);
            if (std::isfinite(curDiff) && curDiff <= 0.0) {
                double lo = prevT;
                double hi = curT;
                ZoneWalkSample hitSample = curSample;
                if (havePrev && prevDiff > 0.0) {
                    for (int b = 0; b < 6; ++b) {
                        const double mid = 0.5 * (lo + hi);
                        ZoneWalkSample midSample{};
                        const double midDiff = sampleHeightDiff(mid, midSample);
                        if (std::isfinite(midDiff) && midDiff <= 0.0) {
                            hi = mid;
                            hitSample = midSample;
                        } else {
                            lo = mid;
                        }
                    }
                }
                out.hit = true;
                out.distance = dfr::safeNarrowF(hi);
                out.normal = hitSample.ground.hasNormal ? hitSample.ground.normal : Point{0.0f, 1.0f, 0.0f};
                return out;
            }
            prevT = curT;
            prevDiff = curDiff;
            havePrev = std::isfinite(curDiff);
            if (curT >= maxD) break;
        }
        return out;
    }
};

// Terrain line-of-sight checker backed by ZoneWalkSampler::sampleRaw.
// PLACEHOLDER: pending PrimalPrey.exe parity — shell terrain line-of-sight step/clearance heuristic.
struct ZoneTerrainSightChecker {
    const ZoneWalkSampler* sampler = nullptr;
    float stepDistance = 2.0f;
    std::uint32_t maxSteps = 64u;
    float clearanceBias = 0.05f;

    bool operator()(Point fromEye, Point toTarget) const noexcept {
        namespace dfr = detail::field_runtime;
        if (sampler == nullptr) return true;
        if (!std::isfinite(fromEye.x) || !std::isfinite(fromEye.y) || !std::isfinite(fromEye.z) ||
            !std::isfinite(toTarget.x) || !std::isfinite(toTarget.y) || !std::isfinite(toTarget.z)) {
            return false;
        }
        const double dx = static_cast<double>(toTarget.x) - static_cast<double>(fromEye.x);
        const double dy = static_cast<double>(toTarget.y) - static_cast<double>(fromEye.y);
        const double dz = static_cast<double>(toTarget.z) - static_cast<double>(fromEye.z);
        const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(dist) || dist <= 1.0e-4) return true;

        const double baseStep =
            (std::isfinite(stepDistance) && stepDistance > 0.1f) ? static_cast<double>(stepDistance) : 2.0;
        const std::uint32_t cap = (maxSteps > 0u) ? maxSteps : 1u;
        const double needed = std::ceil(dist / baseStep);
        const std::uint32_t segments =
            (!std::isfinite(needed) || needed >= static_cast<double>(cap))
                ? cap
                : (needed < 2.0 ? 2u : static_cast<std::uint32_t>(needed));
        const double bias = dfr::sanitizeNonNegativeD(clearanceBias);

        for (std::uint32_t i = 1u; i < segments; ++i) {
            const double u = static_cast<double>(i) / static_cast<double>(segments);
            const float px = dfr::safeNarrowF(static_cast<double>(fromEye.x) + dx * u);
            const float py = dfr::safeNarrowF(static_cast<double>(fromEye.y) + dy * u);
            const float pz = dfr::safeNarrowF(static_cast<double>(fromEye.z) + dz * u);
            const ZoneWalkSample s = sampler->sampleRaw(px, pz);
            if (s.hasTerrain && std::isfinite(s.ground.groundY) &&
                static_cast<double>(py) + bias < static_cast<double>(s.ground.groundY)) {
                return false;
            }
        }
        return true;
    }
};

// Scales walk look deltas by FieldSession::lookSensitivityScale() prior to WalkRuntime::stepLive.
inline pp::input::WalkInput scaleWalkInputForZoom(const pp::input::WalkInput& input,
                                                  float lookSensitivityScale) noexcept {
    namespace dfr = detail::field_runtime;
    pp::input::WalkInput out = input;
    const double scale = dfr::sanitizeNonNegativeD(lookSensitivityScale);
    if (scale == 1.0) return out;
    out.lookYawDeltaRad = dfr::safeNarrowF(dfr::sanitizeFiniteD(input.lookYawDeltaRad) * scale);
    out.lookPitchDeltaRad = dfr::safeNarrowF(dfr::sanitizeFiniteD(input.lookPitchDeltaRad) * scale);
    out.lookRight = dfr::safeNarrowF(dfr::sanitizeFiniteD(input.lookRight) * scale);
    out.lookUp = dfr::safeNarrowF(dfr::sanitizeFiniteD(input.lookUp) * scale);
    return out;
}

// Stateless gamepad weapon input decoder (RT=fire, LT=aim, West/X=reload).
inline FieldWeaponInput makeFieldWeaponInputFromPad(
    const pp::input::Pad& pad,
    bool focused = true,
    const FieldPadWeaponBindings& bindings = {}) noexcept {
    FieldWeaponInput out{};
    out.focused = focused;
    if (!focused || !pad.connected) return out;
    out.fireHeld = bindings.triggers.right.down(pad.rt, false);
    out.aimHeld = bindings.triggers.left.down(pad.lt, false);
    const std::size_t reloadIdx = pp::input::index(bindings.reloadButton);
    if (reloadIdx < pp::input::index(pp::input::Control::LT)) out.reloadHeld = pad.buttons[reloadIdx];
    return out;
}

// Merges desktop weapon inputs (LMB/RMB/R/wheel) with gamepad inputs under focus gating.
inline FieldWeaponInput mergeFieldWeaponInputs(
    const FieldWeaponInput& desktop,
    const pp::input::Pad& pad,
    bool focused = true,
    const FieldPadWeaponBindings& bindings = {}) noexcept {
    FieldWeaponInput out{};
    out.focused = focused && desktop.focused;
    if (!out.focused) return out;
    const FieldWeaponInput padIn = makeFieldWeaponInputFromPad(pad, true, bindings);
    out.fireHeld = desktop.fireHeld || padIn.fireHeld;
    out.aimHeld = desktop.aimHeld || padIn.aimHeld;
    out.reloadHeld = desktop.reloadHeld || padIn.reloadHeld;
    out.zoomDelta = std::isfinite(desktop.zoomDelta) ? desktop.zoomDelta : 0.0f;
    return out;
}

inline FieldTickInput makeFieldTickInput(
    const pp::input::WalkInput& walk,
    const pp::input::Pad& pad,
    bool focused = true,
    const FieldWeaponInput& desktopWeapon = {},
    const FieldPadWeaponBindings& bindings = {}) noexcept {
    FieldTickInput out{};
    out.focused = focused;
    out.walk = focused ? walk : pp::input::WalkInput{};
    out.weapon = mergeFieldWeaponInputs(desktopWeapon, pad, focused, bindings);
    return out;
}

inline FieldTickInput makeFieldTickInput(
    const pp::input::Sample& sample,
    float dtSeconds,
    const pp::input::WalkInputConfig& walkConfig = {},
    float desktopZoomDelta = 0.0f,
    const FieldPadWeaponBindings& bindings = {}) noexcept {
    FieldWeaponInput desktop{};
    desktop.focused = sample.focused;
    desktop.fireHeld = sample.desktop[pp::input::index(pp::input::Control::Mouse1)];
    desktop.aimHeld = sample.desktop[pp::input::index(pp::input::Control::Mouse2)];
    desktop.reloadHeld = sample.desktop[pp::input::index(pp::input::Control::R)];
    desktop.zoomDelta = std::isfinite(desktopZoomDelta) ? desktopZoomDelta : 0.0f;
    const pp::input::WalkInput walk = pp::input::adaptWalkInput(sample, dtSeconds, walkConfig);
    return makeFieldTickInput(walk, sample.pad, sample.focused, desktop, bindings);
}

// Stateful focus-safe input helper adding gamepad trigger hysteresis and RB/LB rising-edge zoom notches.
class FieldInputBridge {
public:
    explicit FieldInputBridge(const FieldPadWeaponBindings& bindings = {}) noexcept
        : bindings_(bindings) {}

    void reset() noexcept {
        padFireHeld_ = false;
        padAimHeld_ = false;
        prevZoomIn_ = false;
        prevZoomOut_ = false;
    }

    const FieldPadWeaponBindings& bindings() const noexcept { return bindings_; }
    void setBindings(const FieldPadWeaponBindings& bindings) noexcept { bindings_ = bindings; }

    FieldWeaponInput updateWeapon(const FieldWeaponInput& desktop,
                                  const pp::input::Pad& pad,
                                  bool focused = true) noexcept {
        FieldWeaponInput out{};
        out.focused = focused && desktop.focused;
        if (!out.focused) {
            reset();
            return out;
        }

        bool padReload = false;
        float padZoomDelta = 0.0f;
        if (pad.connected) {
            padFireHeld_ = bindings_.triggers.right.down(pad.rt, padFireHeld_);
            padAimHeld_ = bindings_.triggers.left.down(pad.lt, padAimHeld_);

            const std::size_t padLimit = pp::input::index(pp::input::Control::LT);
            const std::size_t reloadIdx = pp::input::index(bindings_.reloadButton);
            const std::size_t zinIdx = pp::input::index(bindings_.zoomInButton);
            const std::size_t zoutIdx = pp::input::index(bindings_.zoomOutButton);
            padReload = (reloadIdx < padLimit) && pad.buttons[reloadIdx];
            const bool zin = (zinIdx < padLimit) && pad.buttons[zinIdx];
            const bool zout = (zoutIdx < padLimit) && pad.buttons[zoutIdx];
            if (zin && !prevZoomIn_) padZoomDelta += 1.0f;
            if (zout && !prevZoomOut_) padZoomDelta -= 1.0f;
            prevZoomIn_ = zin;
            prevZoomOut_ = zout;
        } else {
            reset();
        }

        out.fireHeld = desktop.fireHeld || padFireHeld_;
        out.aimHeld = desktop.aimHeld || padAimHeld_;
        out.reloadHeld = desktop.reloadHeld || padReload;
        const float deskZoom = std::isfinite(desktop.zoomDelta) ? desktop.zoomDelta : 0.0f;
        out.zoomDelta = detail::field_runtime::safeNarrowF(
            static_cast<double>(deskZoom) + static_cast<double>(padZoomDelta));
        return out;
    }

    FieldTickInput update(const pp::input::WalkInput& walk,
                          const pp::input::Pad& pad,
                          bool focused = true,
                          const FieldWeaponInput& desktopWeapon = {}) noexcept {
        FieldTickInput out{};
        out.focused = focused;
        out.walk = focused ? walk : pp::input::WalkInput{};
        out.weapon = updateWeapon(desktopWeapon, pad, focused);
        return out;
    }

private:
    FieldPadWeaponBindings bindings_{};
    bool padFireHeld_ = false;
    bool padAimHeld_ = false;
    bool prevZoomIn_ = false;
    bool prevZoomOut_ = false;
};

// Derives original WildlifeSpeciesTuning from a HuntDinosaurSpawn, optional DinosaurSpec,
// and optional measured frame-0 world AABB.
// PLACEHOLDER: pending PrimalPrey.exe parity — shell mapping of parsed DinosaurSpec/bounds to placeholder WildlifeSpeciesTuning coefficients.
inline WildlifeSpeciesTuning makeDefaultSpeciesTuning(
    const HuntDinosaurSpawn& spawn,
    const DinosaurSpec* spec = nullptr,
    const Bounds* measuredWorldBounds = nullptr,
    int timeOfDayHour = 12,
    const FieldSpeciesTuningPolicy& policy = {}) noexcept {
    namespace dfr = detail::field_runtime;
    WildlifeSpeciesTuning t{};
    t.speciesId = static_cast<std::uint32_t>(spawn.species);
    t.emitFootstepAudioCues = policy.emitFootstepAudioCues;

    const double minH = dfr::maxVal(0.1, dfr::sanitizeNonNegativeD(policy.minHalfExtent));
    const double scale = (std::isfinite(spawn.scale) && spawn.scale > 0.0f)
                             ? static_cast<double>(spawn.scale)
                             : 1.0;

    bool usedBounds = false;
    if (measuredWorldBounds != nullptr &&
        std::isfinite(measuredWorldBounds->min.x) && std::isfinite(measuredWorldBounds->max.x) &&
        std::isfinite(measuredWorldBounds->min.y) && std::isfinite(measuredWorldBounds->max.y) &&
        std::isfinite(measuredWorldBounds->min.z) && std::isfinite(measuredWorldBounds->max.z) &&
        measuredWorldBounds->max.x >= measuredWorldBounds->min.x &&
        measuredWorldBounds->max.y >= measuredWorldBounds->min.y &&
        measuredWorldBounds->max.z >= measuredWorldBounds->min.z) {
        const double hx = 0.5 * (static_cast<double>(measuredWorldBounds->max.x) -
                                 static_cast<double>(measuredWorldBounds->min.x));
        const double hy = 0.5 * (static_cast<double>(measuredWorldBounds->max.y) -
                                 static_cast<double>(measuredWorldBounds->min.y));
        const double hz = 0.5 * (static_cast<double>(measuredWorldBounds->max.z) -
                                 static_cast<double>(measuredWorldBounds->min.z));
        if (std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz)) {
            t.halfExtents = Point{
                dfr::safeNarrowF(dfr::maxVal(minH, hx)),
                dfr::safeNarrowF(dfr::maxVal(minH, hy)),
                dfr::safeNarrowF(dfr::maxVal(minH, hz)),
            };
            usedBounds = true;
        }
    }
    if (!usedBounds) {
        const double xz = dfr::maxVal(minH, dfr::sanitizeNonNegativeD(policy.defaultHalfExtentXZ) * scale);
        const double y = dfr::maxVal(minH, dfr::sanitizeNonNegativeD(policy.defaultHalfExtentY) * scale);
        t.halfExtents = Point{dfr::safeNarrowF(xz), dfr::safeNarrowF(y), dfr::safeNarrowF(xz)};
    }
    t.eyeHeight = dfr::safeNarrowF(dfr::maxVal(0.4, static_cast<double>(t.halfExtents.y) * 1.4));

    double maxHp = dfr::maxVal(1.0, dfr::sanitizeNonNegativeD(policy.defaultMaxHealth));
    double sleepThreshold = maxHp;
    const int clampedHour = (timeOfDayHour < 0) ? 0 : (timeOfDayHour > 23 ? 23 : timeOfDayHour);
    const float rf = (std::isfinite(spawn.randFactor) && spawn.randFactor >= 0.0f && spawn.randFactor <= 1.0f)
                         ? spawn.randFactor
                         : 0.5f;
    if (policy.scaleHealthFromDinosaurScript && spec != nullptr && spec->hitPoints.valid) {
        const float interpHp = spec->hitPoints.interpolate(clampedHour, spawn.sex, rf);
        if (std::isfinite(interpHp) && interpHp > 0.0f) maxHp = static_cast<double>(interpHp);
        sleepThreshold = maxHp;
    }
    // Derived from Dinosaurs.sss TranqPoints (8-slot day/night, female/male min:max range).
    // Falls back to maxHp only when TranqPoints is absent/invalid in the script or policy disabled.
    if (policy.scaleHealthFromDinosaurScript && spec != nullptr && spec->tranqPoints.valid) {
        const float interpTranq = spec->tranqPoints.interpolate(clampedHour, spawn.sex, rf);
        if (std::isfinite(interpTranq) && interpTranq > 0.0f) sleepThreshold = static_cast<double>(interpTranq);
    }
    t.maxHealth = dfr::safeNarrowF(maxHp);
    t.sleepThreshold = dfr::safeNarrowF(sleepThreshold);
    // Authentic PrimalPrey.exe tranquilizer mechanics (0x0044BE8E, 0x0044ADD9):
    // divide tranq dose by physical Size/100 scale and absorb at 76.0 pts/sec.
    t.tranqAbsorptionRatePerSec = 76.0f;
    t.tranqScaleDivisor = static_cast<float>(scale);
    // v1.0.8: tranquilized dinosaurs stay asleep for the entire mission (Clint's playtest rule).
    t.sleepDurationSeconds = 0.0f;
    t.permanentSleep = true;

    // Derived from Dinosaurs.sss StunDelayTime (ms -> s) and AttackDamage (8-slot ranges).
    if (policy.scaleHealthFromDinosaurScript && spec != nullptr) {
        if (spec->stunDelayTimeMs.valid) {
            const float interpDelayMs = spec->stunDelayTimeMs.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(interpDelayMs) && interpDelayMs >= 0.0f) {
                t.sleepDelaySeconds = dfr::safeNarrowF(static_cast<double>(interpDelayMs) * 0.001);
            }
        }
        if (spec->attackDamage.valid) {
            const float interpAtk = spec->attackDamage.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(interpAtk) && interpAtk > 0.0f) {
                t.attackDamage = interpAtk;
            }
        }
        if (spec->foamPoints.valid) {
            const float interpFoam = spec->foamPoints.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(interpFoam) && interpFoam > 0.0f) {
                t.foamThreshold = interpFoam;
            }
        }
        if (spec->shrinkPct.valid) {
            const float interpShrink = spec->shrinkPct.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(interpShrink) && interpShrink > 0.0f) {
                t.shrinkPct = interpShrink;
            }
        }
        // Derived from Dinosaurs.sss blood-drop & footprint 8-slot ranges (SDinosaur::vtable[42], 0x0044F08A).
        if (spec->minBloodDropRateMs.valid) {
            const float v = spec->minBloodDropRateMs.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(v) && v >= 0.0f) t.minBloodDropRateMs = static_cast<std::int32_t>(v);
        }
        if (spec->maxBloodDropRateMs.valid) {
            const float v = spec->maxBloodDropRateMs.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(v) && v >= 0.0f) t.maxBloodDropRateMs = static_cast<std::int32_t>(v);
        }
        if (t.maxBloodDropRateMs < t.minBloodDropRateMs) t.maxBloodDropRateMs = t.minBloodDropRateMs;
        if (spec->minBloodDropTimeMs.valid) {
            const float v = spec->minBloodDropTimeMs.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(v) && v >= 0.0f) t.minBloodDropTimeMs = static_cast<std::int32_t>(v);
        }
        if (spec->maxBloodDropTimeMs.valid) {
            const float v = spec->maxBloodDropTimeMs.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(v) && v >= 0.0f) t.maxBloodDropTimeMs = static_cast<std::int32_t>(v);
        }
        if (t.maxBloodDropTimeMs < t.minBloodDropTimeMs) t.maxBloodDropTimeMs = t.minBloodDropTimeMs;
        if (spec->bloodSize.valid) {
            const float v = spec->bloodSize.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(v) && v >= 0.0f) t.bloodSize = v;
        }
        if (spec->footPrintScale.valid) {
            const float v = spec->footPrintScale.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(v) && v > 0.0f) t.footPrintScale = v;
        }
    }

    const bool isPredator = (spec != nullptr) ? spec->isCarnivore : dfr::isDefaultPredatorSpecies(spawn.species);
    t.canFlee = true;
    t.canCharge = isPredator;
    t.aggression = isPredator ? policy.predatorAggression : policy.preyAggression;
    if (spec != nullptr &&
        (!spec->angerReactions.empty() || !spec->waryReactions.empty() || !spec->hungerReactions.empty())) {
        // Derived from Dinosaurs.sss AngerReaction / WaryReaction / HungerReaction lists.
        // Note: Styracosaurus ("Strike"/"Defend"), Triceratops ("Stampede:Scatter:Strike"/"Defend"),
        // and Quetzalcoatlus ("DiveStrike") are herbivores that fight back when provoked.
        const bool hasChargeReaction =
            dfr::reactionListCharges(spec->angerReactions) || dfr::reactionListCharges(spec->waryReactions);
        const bool hasDefendReaction =
            dfr::reactionListDefends(spec->waryReactions) || dfr::reactionListDefends(spec->angerReactions);
        const bool hasFleeReaction =
            dfr::reactionListFlees(spec->angerReactions) ||
            dfr::reactionListFlees(spec->waryReactions) ||
            dfr::reactionListFlees(spec->hungerReactions);
        t.hasReactionProfile = true;
        t.canDefend = hasDefendReaction;
        t.canStampede = dfr::hasReactionToken(spec->angerReactions, "Stampede") ||
                        dfr::hasReactionToken(spec->hungerReactions, "Stampede");
        t.canScatter = dfr::hasReactionToken(spec->angerReactions, "Scatter");
        t.canSurround = dfr::hasReactionToken(spec->angerReactions, "Surround") ||
                        dfr::hasReactionToken(spec->hungerReactions, "Surround");
        t.prefersChargeOnAnger = hasChargeReaction;
        t.canCharge = hasChargeReaction || hasDefendReaction;
        // Apex carnivores with charge reactions and no FearReaction (e.g. TRex in Dinosaurs.sss)
        // must not flee when spotting the player outside the default 18m trigger range.
        t.canFlee = hasFleeReaction || (!isPredator && !hasChargeReaction);
        if (hasChargeReaction || hasDefendReaction || isPredator) {
            t.aggression = policy.predatorAggression;
        } else {
            t.aggression = policy.preyAggression;
        }
    }
    t.wanderSpeed = policy.defaultWanderSpeed;
    t.fleeSpeed = policy.preyFleeSpeed;
    t.chargeSpeed = policy.predatorChargeSpeed;
    if (spec != nullptr) {
        // Derived from Dinosaurs.sss scalar movement/combat fields (inherited from Dinosaur base).
        // Exact PrimalPrey.exe SDinosaur::vtable[37]/[38] (0x0044D838 / 0x0044DB44):
        // speed = baseSpeed * GetScale() with no artificial clamp.
        const float sizeSpeedScale =
            (std::isfinite(spawn.scale) && spawn.scale > 0.0f)
                ? spawn.scale
                : 1.0f;
        if (spec->hasWalkSpeed && std::isfinite(spec->walkSpeed) && spec->walkSpeed > 0.0f) {
            t.wanderSpeed = spec->walkSpeed * sizeSpeedScale;
        }
        if (spec->hasRunSpeed && std::isfinite(spec->runSpeed) && spec->runSpeed > 0.0f) {
            t.fleeSpeed = spec->runSpeed * sizeSpeedScale;
            t.chargeSpeed = spec->runSpeed * sizeSpeedScale;
        }
        // Exact PrimalPrey.exe SDinosaur::UpdateTurnRate (0x0044E6A7..0x0044E7CF):
        // WalkTurnRate (+0x30), RunTurnRate (+0x2c), AttackTurnRate (+0x34) passed directly.
        if (spec->hasWalkTurnRate && std::isfinite(spec->walkTurnRateDeg) && spec->walkTurnRateDeg >= 0.0f) {
            t.wanderTurnRate = dfr::safeNarrowF(static_cast<double>(spec->walkTurnRateDeg) * dfr::kDegToRad);
        }
        if (spec->hasRunTurnRate && std::isfinite(spec->runTurnRateDeg) && spec->runTurnRateDeg >= 0.0f) {
            t.fleeTurnRate = dfr::safeNarrowF(static_cast<double>(spec->runTurnRateDeg) * dfr::kDegToRad);
            // During a running Charge, PrimalPrey.exe uses RunTurnRate (90 deg/s for TRex)
            // rather than the close-quarters AttackTurnRate (40 deg/s), which caused TRex to
            // overshoot and stall mid-charge at high run speeds.
            t.chargeTurnRate = std::max(t.fleeTurnRate, 1.35f);
        } else if (spec->hasAttackTurnRate && std::isfinite(spec->attackTurnRateDeg) && spec->attackTurnRateDeg >= 0.0f) {
            t.chargeTurnRate = std::max(dfr::safeNarrowF(static_cast<double>(spec->attackTurnRateDeg) * dfr::kDegToRad), 1.35f);
        }
        // Prevent state thrashing and give wildlife natural grazing/wandering cadence.
        t.idleMinSeconds = 3.0f;
        t.idleMaxSeconds = 7.5f;
        t.wanderMinSeconds = 4.0f;
        t.wanderMaxSeconds = 9.0f;
        t.wanderRadius = 24.0f;
        t.alertMinDurationSeconds = 2.5f;
        t.fleeCooldownSeconds = 5.0f;
        t.chargeCooldownSeconds = (spec->species == DinosaurSpecies::TRex ||
                                   spec->species == DinosaurSpecies::Utahraptor ||
                                   spec->species == DinosaurSpecies::Troodon)
                                      ? 1.25f
                                      : 3.0f;
        if (std::isfinite(spec->flightHeight) && spec->flightHeight > kHuntFlightHeightThreshold) {
            t.flightHeight = spec->flightHeight;
        }
        if (spec->hasDamageRange && std::isfinite(spec->damageRange) && spec->damageRange > 0.0f) {
            t.chargeContactRadius = spec->damageRange;
        }
        // Ensure chargeContactRadius always exceeds (dino horizontal collision radius + player radius)
        // so solid dinosaur collision never prevents attacking herbivores or carnivores from landing hits.
        const float bodyHorizR = std::clamp(
            std::hypot(t.halfExtents.x, t.halfExtents.z), 0.55f, 2.20f);
        const float minReachableContactR = bodyHorizR + 1.25f;
        if (t.chargeContactRadius < minReachableContactR) {
            t.chargeContactRadius = minReachableContactR;
        }
        if (spec->hasDeathDropSoundDelay && std::isfinite(spec->deathDropSoundDelay) &&
            spec->deathDropSoundDelay >= 0.0f) {
            t.deathDropSoundDelay = spec->deathDropSoundDelay;
        }
        t.footSounds = spec->resolveFootSounds();
        t.splashSounds = spec->resolveSplashSounds();
        if (spec->hasTreeColDistance && std::isfinite(spec->treeColDistance) && spec->treeColDistance >= 0.0f) {
            t.treeColDistance = spec->treeColDistance;
        }
        // Derived from Dinosaurs.sss 8-slot perception ranges (day/night, female/male min:max).
        if (spec->maxSightRange.valid) {
            const float interpSight = spec->maxSightRange.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(interpSight) && interpSight > 0.0f) t.sightRange = interpSight;
        }
        // Dinosaurs.sss carnivores (TRex MaxSightRange 90..100m, HungerReaction=Sprint, AngerReaction=Strike)
        // pursue across their sight range instead of stopping at the 18m default chargeTriggerRange.
        if (t.canCharge && (isPredator || spec->species == DinosaurSpecies::TRex ||
                            spec->species == DinosaurSpecies::Utahraptor ||
                            spec->species == DinosaurSpecies::Troodon)) {
            t.chargeTriggerRange = std::max(t.chargeTriggerRange, t.sightRange);
            t.chargeLeashDistance = std::max(t.chargeLeashDistance, t.sightRange * 1.5f);
            t.chargeMaxDurationSeconds = std::max(t.chargeMaxDurationSeconds, 18.0f);
        }
        if (spec->maxHearingRange.valid) {
            const float interpHear = spec->maxHearingRange.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(interpHear) && interpHear > 0.0f) t.hearingRange = interpHear;
        }
        if (spec->maxScentRange.valid) {
            const float interpScent = spec->maxScentRange.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(interpScent) && interpScent > 0.0f) t.scentRange = interpScent;
        }
        // Derived from Dinosaurs.sss HerdRadius and pain emotion modifiers (FearPain / AngerPain).
        if (spec->herdRadiusRange.valid) {
            const float interpHerd = spec->herdRadiusRange.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(interpHerd) && interpHerd > 0.0f) t.herdRadius = interpHerd;
        } else if (std::isfinite(spec->herdRadius) && spec->herdRadius > 0.0f) {
            t.herdRadius = spec->herdRadius;
        }
        if (spec->fearPain.valid) {
            const float interpFear = spec->fearPain.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(interpFear) && interpFear >= 0.0f) t.fearPain = interpFear;
        }
        if (spec->angerPain.valid) {
            const float interpAnger = spec->angerPain.interpolate(clampedHour, spawn.sex, rf);
            if (std::isfinite(interpAnger) && interpAnger >= 0.0f) t.angerPain = interpAnger;
        }
        // Derived from Dinosaurs.sss weapon-specific Fear*/Anger* 8-slot modifier ranges.
        auto setGunRange = [&](std::size_t slot,
                               const DinosaurStatRange& fearRange,
                               const DinosaurStatRange& angerRange) noexcept {
            if (fearRange.valid) {
                const float v = fearRange.interpolate(clampedHour, spawn.sex, rf);
                if (std::isfinite(v) && v >= 0.0f) t.fearWeapon[slot] = v;
            }
            if (angerRange.valid) {
                const float v = angerRange.interpolate(clampedHour, spawn.sex, rf);
                if (std::isfinite(v) && v >= 0.0f) t.angerWeapon[slot] = v;
            }
        };
        setGunRange(0u, spec->fearAnyGun, spec->angerAnyGun);
        setGunRange(1u, spec->fearTranqPistol, spec->angerTranqPistol);
        setGunRange(2u, spec->fearShotgun, spec->angerShotgun);
        setGunRange(3u, spec->fearSonicGun, spec->angerSonicGun);
        setGunRange(4u, spec->fearElectronRod, spec->angerElectronRod);
        setGunRange(5u, spec->fearTranqRifle, spec->angerTranqRifle);
        setGunRange(6u, spec->fearShrinkRay, spec->angerShrinkRay);
        setGunRange(7u, spec->fearFoamGun, spec->angerFoamGun);
        setGunRange(8u, spec->fearRifle, spec->angerRifle);
        setGunRange(9u, spec->fearStasisGun, spec->angerStasisGun);
        setGunRange(10u, spec->fearRailGun, spec->angerRailGun);
    }
    t.maxSlopeRadians = policy.maxSlopeRadians;
    t.maxWaterDepth = policy.maxWaterDepth;

    if (spec != nullptr && std::isfinite(spec->herdRadius) && spec->herdRadius > 2.0f) {
        t.wanderRadius = dfr::safeNarrowF(dfr::minVal(60.0, static_cast<double>(spec->herdRadius)));
    }
    return t;
}

// Convenience helper converting HuntSpawnResult::spawns into FieldLoadedActor records.
inline std::vector<FieldLoadedActor> makeFieldLoadedActors(
    const HuntSpawnResult& huntResult,
    bool skipUnresolvedGround = true) {
    std::vector<FieldLoadedActor> out;
    out.reserve(huntResult.spawns.size());
    for (std::size_t i = 0u; i < huntResult.spawns.size(); ++i) {
        const HuntDinosaurSpawn& dino = huntResult.spawns[i];
        if (skipUnresolvedGround && !dino.hasResolvedGround) continue;
        FieldLoadedActor rec{};
        rec.huntSpawnIndex = i;
        rec.spawn = dino;
        out.push_back(std::move(rec));
    }
    return out;
}

// Converts loaded hunt actors into FieldSession initial animal spawns with collision-free ActorIds.
inline std::vector<FieldAnimalSpawn> convertLoadedActorsToFieldSpawns(
    const std::vector<FieldLoadedActor>& loadedActors,
    const DinosaurScript* dinosaurs = nullptr,
    std::uint32_t huntSeed = 1u,
    int timeOfDayHour = 12,
    const FieldSpeciesTuningPolicy& policy = {},
    ActorId firstActorId = kFirstFieldActorId,
    ActorId reservedPlayerActorId = 1u) {
    std::vector<FieldAnimalSpawn> out;
    out.reserve(loadedActors.size());

    const ActorId playerId = (reservedPlayerActorId != kInvalidActorId) ? reservedPlayerActorId : 1u;
    ActorId nextId = (firstActorId != kInvalidActorId && firstActorId != playerId)
                         ? firstActorId
                         : kFirstFieldActorId;

    for (std::size_t i = 0u; i < loadedActors.size(); ++i) {
        while (nextId == kInvalidActorId || nextId == playerId) ++nextId;
        const ActorId actorId = nextId++;

        const FieldLoadedActor& loaded = loadedActors[i];
        const HuntDinosaurSpawn& dino = loaded.spawn;
        const DinosaurSpec* dSpec = nullptr;
        if (dinosaurs != nullptr) {
            dSpec = dinosaurs->findSpecies(dino.species);
            if (dSpec == nullptr && !dino.speciesName.empty()) {
                dSpec = dinosaurs->findByName(dino.speciesName);
            }
        }

        FieldAnimalSpawn spawn{};
        spawn.actorId = actorId;
        spawn.identity = makeFieldTargetIdentity(dino, actorId);
        spawn.position = Point{dino.x, dino.y, dino.z};
        spawn.yawRadians = std::isfinite(dino.yawRadians) ? dino.yawRadians : 0.0f;
        spawn.rngSeed = detail::field_runtime::deriveActorSeed(huntSeed, i, dino);
        spawn.callTimer.active = true;
        spawn.callTimer.minIntervalMs = 12000;
        spawn.callTimer.maxIntervalMs = 28000;
        spawn.callTimer.nextCallMs = 4000 + static_cast<std::int32_t>(spawn.rngSeed % 12000u);
        spawn.callTimer.remainingMs = 0x7FFFFFFF;
        spawn.species = loaded.speciesOverride.has_value()
                            ? *loaded.speciesOverride
                            : makeDefaultSpeciesTuning(
                                  dino,
                                  dSpec,
                                  loaded.initialWorldBounds.has_value()
                                      ? &(*loaded.initialWorldBounds)
                                      : nullptr,
                                  timeOfDayHour,
                                  policy);
        out.push_back(std::move(spawn));
    }
    return out;
}

// Optionally selects a nonlethal sleep payload when every required mission objective requires SedatedOnly.
// PLACEHOLDER: pending PrimalPrey.exe parity — shell auto-selection of sleep payload (default 50.0f dose) for SedatedOnly missions.
inline FieldWeaponConfig makeFieldWeaponForMission(
    const FieldMissionConfig& mission,
    const FieldWeaponConfig& base = {}) noexcept {
    FieldWeaponConfig out = base;
    std::size_t reqCount = 0u;
    bool allSedatedOnly = true;
    for (const FieldObjectiveSpec& obj : mission.objectives) {
        if (obj.role != ObjectiveRole::Required) continue;
        ++reqCount;
        if (obj.outcomeReq != ObjectiveOutcomeReq::SedatedOnly) {
            allSedatedOnly = false;
            break;
        }
    }
    if (reqCount > 0u && allSedatedOnly) {
        const float dose = (std::isfinite(base.payload.sleepDose) && base.payload.sleepDose > 0.0f)
                               ? base.payload.sleepDose
                               : ((std::isfinite(base.payload.healthDamage) && base.payload.healthDamage > 0.0f)
                                      ? base.payload.healthDamage
                                      : 50.0f);
        out.payload = makeSleepShotPayload(dose);
    }
    return out;
}

// Computes an updated affine 4x4 row-major world matrix from a loaded actor's frame-0
// world matrix and current FieldActorSyncState, preserving Normal-anchor & axis remap.
inline Matrix computeFieldActorWorldMatrix(const Matrix& initialWorld,
                                           const FieldActorSyncState& actor,
                                           float yawSign = 1.0f) noexcept {
    namespace dfr = detail::field_runtime;
    dfr::Mat3d rotDelta = dfr::makeActorRotationDelta3x3(
        actor.initialPitchRadians, actor.initialYawRadians, actor.initialRollRadians,
        actor.pitchRadians, actor.yawRadians, actor.rollRadians, yawSign);
    const double shrink = (std::isfinite(actor.shrinkScale) && actor.shrinkScale > 0.0f)
                              ? static_cast<double>(actor.shrinkScale)
                              : 1.0;
    if (shrink != 1.0) {
        for (std::size_t r = 0u; r < 3u; ++r) {
            for (std::size_t c = 0u; c < 3u; ++c) rotDelta[r][c] *= shrink;
        }
    }

    dfr::Mat3d linearInit{};
    for (std::size_t r = 0u; r < 3u; ++r) {
        for (std::size_t c = 0u; c < 3u; ++c) linearInit[r][c] = dfr::sanitizeFiniteD(initialWorld[r][c]);
    }
    const dfr::Mat3d linearNew = dfr::mulMat3d(linearInit, rotDelta);

    const double relX = dfr::sanitizeFiniteD(initialWorld[3][0]) - dfr::sanitizeFiniteD(actor.initialPosition.x);
    const double relY = dfr::sanitizeFiniteD(initialWorld[3][1]) - dfr::sanitizeFiniteD(actor.initialPosition.y);
    const double relZ = dfr::sanitizeFiniteD(initialWorld[3][2]) - dfr::sanitizeFiniteD(actor.initialPosition.z);

    const double rotRelX = relX * rotDelta[0][0] + relY * rotDelta[1][0] + relZ * rotDelta[2][0];
    const double rotRelY = relX * rotDelta[0][1] + relY * rotDelta[1][1] + relZ * rotDelta[2][1];
    const double rotRelZ = relX * rotDelta[0][2] + relY * rotDelta[1][2] + relZ * rotDelta[2][2];

    Matrix out = identityMatrix();
    for (std::size_t r = 0u; r < 3u; ++r) {
        for (std::size_t c = 0u; c < 3u; ++c) out[r][c] = dfr::safeNarrowF(linearNew[r][c]);
        out[r][3] = 0.0f;
    }
    out[3][0] = dfr::safeNarrowF(dfr::sanitizeFiniteD(actor.position.x) + rotRelX);
    out[3][1] = dfr::safeNarrowF(dfr::sanitizeFiniteD(actor.position.y) + rotRelY);
    out[3][2] = dfr::safeNarrowF(dfr::sanitizeFiniteD(actor.position.z) + rotRelZ);
    out[3][3] = 1.0f;
    return out;
}

// Templated batch helper for PlacedModelBatch-like records (`batch.world`, `worldOrigin`).
template <typename PlacedBatchT>
inline void applyFieldActorToPlacedBatch(PlacedBatchT& placedBatch,
                                         const Matrix& initialWorld,
                                         const FieldActorSyncState& actor,
                                         float yawSign = 1.0f) noexcept {
    placedBatch.batch.world = computeFieldActorWorldMatrix(initialWorld, actor, yawSign);
    placedBatch.worldOrigin = actor.position;
}

// Integrated gameplay runtime bridging FieldSession, hunt.hpp spawns/missions,
// ZoneWalkSampler, and WalkRuntime.
class FieldRuntime {
public:
    FieldRuntime() noexcept = default;

    static FieldRuntime create(
        const ZoneWalkSampler& walkSampler,
        const HuntSpawnResult* huntResult = nullptr,
        const MissionSpec* missionSpec = nullptr,
        const DinosaurScript* dinosaurs = nullptr,
        const FieldRuntimeConfig& config = {},
        const std::vector<FieldLoadedActor>* loadedActorsOverride = nullptr,
        const ZoneWalkFrame* initialWalkFrame = nullptr) {
        FieldRuntimeConfig resolvedConfig = config;
        std::vector<std::string> warnings;

        if (resolvedConfig.missionOverride.has_value()) {
            resolvedConfig.session.mission = *resolvedConfig.missionOverride;
        } else if (missionSpec != nullptr) {
            HuntMissionAdapterOptions adapterOpts = resolvedConfig.missionAdapter;
            if (!adapterOpts.needIndex.has_value() &&
                huntResult != nullptr &&
                huntResult->selectedNeedIndex.has_value()) {
                adapterOpts.needIndex = huntResult->selectedNeedIndex;
            }
            HuntMissionAdaptResult adapted = adaptHuntMissionSpec(*missionSpec, adapterOpts);
            if (!adapted.ok) {
                throw std::runtime_error("field runtime failed to adapt MissionSpec: " + adapted.error);
            }
            resolvedConfig.session.mission = std::move(adapted.config);
            warnings = std::move(adapted.warnings);
        } else {
            resolvedConfig.session.mission = detail::field_runtime::makeFreeRoamMissionConfig(
                huntResult != nullptr ? huntResult->mapName : std::string{});
        }

        if (resolvedConfig.autoSelectWeaponPayloadFromMission) {
            resolvedConfig.session.weapon = makeFieldWeaponForMission(
                resolvedConfig.session.mission, resolvedConfig.session.weapon);
        }

        if (resolvedConfig.windMph.has_value()) {
            setWildlifeWindFromMphAndDeg(resolvedConfig.session.wildlife,
                                         *resolvedConfig.windMph,
                                         resolvedConfig.windDirectionDeg);
        }

        if (resolvedConfig.syncWildlifeBoundsFromSampler &&
            !resolvedConfig.session.wildlife.worldBounds.enabled &&
            walkSampler.hasBoundaryPolygon()) {
            resolvedConfig.session.wildlife.worldBounds = walkSampler.recommendedBounds();
        }

        std::vector<FieldLoadedActor> loadedActors;
        if (loadedActorsOverride != nullptr) {
            loadedActors = *loadedActorsOverride;
        } else if (huntResult != nullptr) {
            loadedActors = makeFieldLoadedActors(*huntResult, resolvedConfig.skipUnresolvedGroundSpawns);
        }

        const std::uint32_t seed =
            (huntResult != nullptr) ? huntResult->seed : resolvedConfig.fallbackRngSeed;
        const int todHour = resolvedConfig.timeOfDayHourOverride.has_value()
                                ? *resolvedConfig.timeOfDayHourOverride
                                : (huntResult != nullptr
                                       ? huntResult->timeOfDayHour
                                       : (missionSpec != nullptr
                                              ? missionSpec->timeOfDayHour
                                              : resolvedConfig.fallbackTimeOfDayHour));

        resolvedConfig.session.timeOfDayHour = static_cast<float>(todHour);

        std::vector<FieldAnimalSpawn> spawns = convertLoadedActorsToFieldSpawns(
            loadedActors,
            dinosaurs,
            seed,
            todHour,
            resolvedConfig.speciesTuning,
            kFirstFieldActorId,
            resolvedConfig.session.player.actorId);

        // Applies to default and overridden species, including animals added later and mission resets.
        resolvedConfig.session.permanentTranqSleep = true;
        FieldSession session(resolvedConfig.session, std::move(spawns));
        if (!session.isValid()) {
            throw std::runtime_error(
                "field runtime failed to initialize valid FieldSession"
                " (check mission config, weapon config, or duplicate actor IDs)");
        }

        FieldRuntime rt(std::move(session),
                        std::move(resolvedConfig),
                        std::move(loadedActors),
                        std::move(warnings));
        rt.initializePlacementAndSync(&walkSampler, initialWalkFrame);
        return rt;
    }

    static FieldRuntime create(
        const WalkRuntime& walkRuntime,
        const HuntSpawnResult* huntResult = nullptr,
        const MissionSpec* missionSpec = nullptr,
        const DinosaurScript* dinosaurs = nullptr,
        const FieldRuntimeConfig& config = {},
        const std::vector<FieldLoadedActor>* loadedActorsOverride = nullptr) {
        const ZoneWalkFrame initFrame = walkRuntime.currentFrame();
        return create(walkRuntime.sampler(),
                      huntResult,
                      missionSpec,
                      dinosaurs,
                      config,
                      loadedActorsOverride,
                      &initFrame);
    }

    void reset(const ZoneWalkSampler* walkSampler = nullptr,
               const ZoneWalkFrame* initialWalkFrame = nullptr) {
        if (!session_.has_value()) return;
        session_->reset();
        stats_ = FieldRuntimeStats{};
        bloodDropDecals_.clear();
        footprintDecals_.clear();
        hasLastPlayerFoot_ = false;
        lastPlayerFoot_ = Point{0.0f, 0.0f, 0.0f};
        initializePlacementAndSync(walkSampler, initialWalkFrame);
    }

    // Updates live wildlife wind vector using SWeather::vtable[1] mph->m/s constants.
    void setWindFromMphAndDeg(double windMph, double windDirDeg) noexcept {
        config_.windMph = windMph;
        config_.windDirectionDeg = windDirDeg;
        if (session_.has_value()) {
            session_->setWindFromMphAndDeg(windMph, windDirDeg);
        } else {
            setWildlifeWindFromMphAndDeg(config_.session.wildlife, windMph, windDirDeg);
        }
    }

    // Opt-in toggle for PlayerSounds footstep/quicksand slots 0..8 (0x004B0BB0..0x004B115E).
    void setEmitFootstepAudioCues(bool enabled) noexcept {
        config_.session.player.emitFootstepAudioCues = enabled;
        if (session_.has_value()) {
            session_->setEmitFootstepAudioCues(enabled);
        }
    }

    // Opt-in toggle for dinosaur FootSound/SplashSound cues (0x0044A430..0x0044A5F7).
    void setEmitWildlifeFootstepAudioCues(bool enabled) noexcept {
        config_.speciesTuning.emitFootstepAudioCues = enabled;
        config_.session.emitWildlifeFootstepAudioCues = enabled;
        if (session_.has_value()) {
            session_->setEmitWildlifeFootstepAudioCues(enabled);
        }
    }

    // SPlayer::vtable[22] (0x004B3D1A) night-vision optics controls.
    void setHasNightVisionBinocs(bool owned) noexcept {
        config_.session.hasNightVisionBinocs = owned;
        if (session_.has_value()) {
            session_->setHasNightVisionBinocs(owned);
        }
    }

    void setBinocularsActive(bool active) noexcept {
        if (session_.has_value()) {
            session_->setCrosshairAttachments(active, session_->crosshairState().scopeActive);
        }
    }

    bool toggleBinoculars() noexcept {
        if (!session_.has_value()) {
            return false;
        }
        const bool next = !session_->crosshairState().binocActive;
        session_->setCrosshairAttachments(next, session_->crosshairState().scopeActive);
        return next;
    }

    // SDENightVision ctor (0x00442860..0x0044291C, vt=0x005C1C24),
    // vtable[13] (0x0044291D..0x004429DD), and vtable[18] (0x004429DE..0x00442A57).
    bool isBinocNightVisionActive() const noexcept {
        return session_.has_value() && session_->isBinocNightVisionActive();
    }

    NightVisionItemState nightVisionItemState() const noexcept {
        return session_.has_value() ? session_->nightVisionItemState() : NightVisionItemState{};
    }

    void setNightVisionItemEffectHandle(std::int32_t handle) noexcept {
        if (session_.has_value()) {
            session_->setNightVisionItemEffectHandle(handle);
        }
    }

    NightVisionToggleResult toggleNightVisionItem(
        std::int32_t activatedEffectHandle = kInvalidNightVisionEffectHandle) noexcept {
        if (!session_.has_value()) {
            return NightVisionToggleResult{};
        }
        return session_->toggleNightVisionItemState(activatedEffectHandle);
    }

    bool deactivateNightVisionItem() noexcept {
        return session_.has_value() ? session_->deactivateNightVisionItemState() : false;
    }

    // Steps WalkRuntime (with zoom-scaled look) and FieldSession in one synchronized tick.
    FieldTickResult step(WalkRuntime& walkRuntime,
                         const FieldTickInput& input,
                         float dtSeconds) {
        if (!session_.has_value()) {
            throw std::runtime_error("FieldRuntime::step called on uninitialized runtime");
        }

        const bool frozenWalk =
            (config_.freezeWalkOnPlayerDowned && session_->player().downed) ||
            (config_.freezeWalkOnMissionEnd && !session_->isActive());

        ZoneWalkFrame walkFrame{};
        if (!input.focused) walkRuntime.resetInput();
        if (frozenWalk) {
            walkFrame = walkRuntime.currentFrame();
        } else {
            const pp::input::WalkInput scaledWalk =
                input.focused
                    ? scaleWalkInputForZoom(input.walk, session_->lookSensitivityScale())
                    : pp::input::WalkInput{};
            walkFrame = walkRuntime.stepLive(scaledWalk, dtSeconds);
        }

        const GroundStance stance = walkRuntime.session().controller().state().stance;
        FieldTickResult out =
            stepWithWalkFrame(walkFrame, stance, walkRuntime.sampler(), input, dtSeconds);
        out.walkFrozen = frozenWalk;
        return out;
    }

    // Steps FieldSession against a caller-provided ZoneWalkFrame and ZoneWalkSampler.
    FieldTickResult stepWithWalkFrame(const ZoneWalkFrame& walkFrame,
                                      GroundStance stance,
                                      const ZoneWalkSampler& walkSampler,
                                      const FieldTickInput& input,
                                      float dtSeconds) {
        namespace dfr = detail::field_runtime;
        if (!session_.has_value()) {
            throw std::runtime_error("FieldRuntime::stepWithWalkFrame called on uninitialized runtime");
        }

        float velDt = 0.0f;
        if (std::isfinite(walkFrame.walk.step.clampedDtSeconds) &&
            walkFrame.walk.step.clampedDtSeconds > 0.0f) {
            velDt = walkFrame.walk.step.clampedDtSeconds;
        } else if (std::isfinite(dtSeconds) && dtSeconds > 0.0f) {
            velDt = (config_.session.maxDtSeconds > 0.0f)
                        ? dfr::minVal(dtSeconds, config_.session.maxDtSeconds)
                        : dtSeconds;
        }

        bool hasVel = false;
        Point playerVel{0.0f, 0.0f, 0.0f};
        if (hasLastPlayerFoot_ && velDt > 0.0f) {
            const double invDt = 1.0 / static_cast<double>(velDt);
            playerVel = Point{
                dfr::safeNarrowF((static_cast<double>(walkFrame.footPosition.x) -
                                  static_cast<double>(lastPlayerFoot_.x)) * invDt),
                dfr::safeNarrowF((static_cast<double>(walkFrame.footPosition.y) -
                                  static_cast<double>(lastPlayerFoot_.y)) * invDt),
                dfr::safeNarrowF((static_cast<double>(walkFrame.footPosition.z) -
                                  static_cast<double>(lastPlayerFoot_.z)) * invDt),
            };
            hasVel = true;
        }
        lastPlayerFoot_ = walkFrame.footPosition;
        hasLastPlayerFoot_ = true;

        FieldSessionInput sessionIn{};
        const PlayerFootstepSurface surface = walkFrame.inQuicksand
            ? PlayerFootstepSurface::Quicksand
            : classifyPlayerFootstepSurface(walkFrame.hasWater || walkFrame.swimming, walkFrame.waterDepth);
        sessionIn.player = makeFieldPlayerPose(
            walkFrame.footPosition, walkFrame.cameraPose, stance, hasVel, playerVel, surface);
        sessionIn.player.inQuicksand = walkFrame.inQuicksand;
        sessionIn.player.inLava = walkFrame.inLava;
        sessionIn.player.quicksandHeightScale = walkFrame.quicksandHeightScale;
        sessionIn.player.quicksandSinkDepth = walkFrame.quicksandSinkDepth;
        sessionIn.weapon = input.weapon;
        sessionIn.weapon.focused = input.focused && input.weapon.focused;
        sessionIn.hasRayOverride = input.hasRayOverride;
        sessionIn.rayOverride = input.rayOverride;
        sessionIn.requestExtract = input.requestExtract;
        sessionIn.failExtractIfIncomplete = input.failExtractIfIncomplete;
        sessionIn.requestAbort = input.requestAbort;
        sessionIn.confirmClaimPressed = input.focused && input.confirmClaimPressed;
        sessionIn.baitPressed = input.focused && input.baitPressed;
        sessionIn.minePressed = input.focused && input.minePressed;
        sessionIn.player.coverScentActive = input.coverScentActive;

        ZoneTerrainRayOccluder occ{
            config_.enableTerrainShotOcclusion ? &walkSampler : nullptr,
            config_.terrainOcclusionStep,
            config_.terrainOcclusionMaxSteps};
        ZoneTerrainSightChecker los{
            config_.enableTerrainSightOcclusion ? &walkSampler : nullptr,
            config_.terrainSightStep,
            config_.terrainSightMaxSteps};

        FieldSessionStepResult simStep = session_->step(sessionIn, dtSeconds, walkSampler, occ, los);
        resolveAnimalStaticObstacles(walkSampler);
        syncActorsFromSession(&walkSampler, &simStep, dtSeconds);
        recordBloodDrops(simStep);
        recordFootprints(simStep, &walkSampler);
        recordStepStats(simStep);
        refreshMissionSnapshot();

        FieldTickResult out{};
        out.walk = walkFrame;
        out.sim = std::move(simStep);
        out.mission = missionSnapshot_;
        const FieldWeaponState& ws = session_->weaponState();
        const FieldWeaponConfig& wc = session_->weaponConfig();
        out.ammoInMagazine = ws.ammoInMagazine;
        out.magazineCapacity = wc.magazineCapacity;
        out.reserveAmmo = ws.reserveAmmo;
        out.equipmentMode = wc.equipmentMode;
        out.chargeValue = ws.chargeValue;
        out.reloading = ws.reloading;
        out.reloadProgress = fieldWeaponReloadProgress(ws, wc);
        return out;
    }

    // Deterministic fixed-timestep forward walk + field simulation matching WalkRuntime schedule.
    FieldTickResult runDeterministicForward(WalkRuntime& walkRuntime,
                                            double durationSeconds,
                                            const FieldWeaponInput& weaponInput = {}) {
        const WalkDeterministicSchedule schedule =
            planDeterministicWalkSteps(durationSeconds, walkRuntime.config().deterministicHz);
        if (schedule.totalSteps() == 0u) {
            FieldTickInput idle{};
            idle.focused = weaponInput.focused;
            idle.weapon = weaponInput;
            return step(walkRuntime, idle, 0.0f);
        }

        FieldTickInput forwardIn{};
        forwardIn.focused = true;
        forwardIn.walk.forward = 1.0f;
        forwardIn.weapon = weaponInput;
        forwardIn.weapon.focused = weaponInput.focused;

        FieldTickResult latest{};
        for (std::uint64_t i = 0u; i < schedule.fullSteps; ++i) {
            latest = step(walkRuntime, forwardIn, schedule.fixedDtSeconds);
        }
        if (schedule.remainderDtSeconds > 0.0f) {
            latest = step(walkRuntime, forwardIn, schedule.remainderDtSeconds);
        }
        return latest;
    }

    bool setWeapon(const FieldWeaponConfig& config, bool resetState = true) noexcept {
        return session_.has_value() && session_->setWeapon(config, resetState);
    }

    bool setWeapon(const FieldWeaponConfig& config, const FieldWeaponState& state) noexcept {
        return session_.has_value() && session_->setWeapon(config, state);
    }

    bool completeExtraction(bool failIfIncomplete = false) {
        if (!session_.has_value()) return false;
        const bool ok = session_->completeExtraction(failIfIncomplete);
        refreshMissionSnapshot();
        return ok;
    }

    bool abortMission(std::string detail = "mission aborted") {
        if (!session_.has_value()) return false;
        const bool ok = session_->abortMission(std::move(detail));
        refreshMissionSnapshot();
        return ok;
    }

    float effectiveZoom() const noexcept { return session_.has_value() ? session_->effectiveZoom() : 1.0f; }
    float lookSensitivityScale() const noexcept {
        return session_.has_value() ? session_->lookSensitivityScale() : 1.0f;
    }
    float zoomedVerticalFovRadians(float baseVerticalFovRadians) const noexcept {
        return session_.has_value() ? session_->zoomedVerticalFovRadians(baseVerticalFovRadians)
                                    : baseVerticalFovRadians;
    }
    double zoomedVerticalFovDegrees(double baseVerticalFovDeg) const noexcept {
        if (!std::isfinite(baseVerticalFovDeg) || baseVerticalFovDeg <= 0.0 || baseVerticalFovDeg >= 180.0) {
            return baseVerticalFovDeg;
        }
        const float zoomedRad =
            zoomedVerticalFovRadians(static_cast<float>(baseVerticalFovDeg * detail::field_runtime::kDegToRad));
        return (zoomedRad > 0.0f)
                   ? (static_cast<double>(zoomedRad) * detail::field_runtime::kRadToDeg)
                   : baseVerticalFovDeg;
    }
    PerspectiveParams zoomedPerspective(const PerspectiveParams& basePerspective) const noexcept {
        return session_.has_value() ? session_->zoomedPerspective(basePerspective) : basePerspective;
    }
    WalkFrameView buildFrameView(const ZoneWalkFrame& frame,
                                 const BoundaryFogPolicy& policy,
                                 std::uint32_t width,
                                 std::uint32_t height,
                                 double baseVerticalFovDeg,
                                 double inradius) const {
        return buildWalkFrameView(
            frame, policy, width, height, zoomedVerticalFovDegrees(baseVerticalFovDeg), inradius);
    }

    bool hasSession() const noexcept { return session_.has_value(); }
    bool isValid() const noexcept { return session_.has_value() && session_->isValid(); }
    bool isActive() const noexcept { return session_.has_value() && session_->isActive(); }
    MissionStatus missionStatus() const noexcept {
        return session_.has_value() ? session_->missionStatus() : MissionStatus::Failed;
    }
    MissionFailureReason missionFailureReason() const noexcept {
        return session_.has_value() ? session_->missionFailureReason() : MissionFailureReason::InvalidMission;
    }
    const FieldSession& session() const {
        if (!session_.has_value()) throw std::runtime_error("FieldRuntime has no active FieldSession");
        return *session_;
    }
    void setPlayerHurtVoicePlaying(bool playing, bool enableGate = true) noexcept {
        if (session_.has_value()) {
            session_->setPlayerHurtVoicePlaying(playing, enableGate);
        }
    }
    const FieldRuntimeConfig& config() const noexcept { return config_; }
    const FieldRuntimeStats& stats() const noexcept { return stats_; }
    const FieldMissionSnapshot& missionSnapshot() const noexcept { return missionSnapshot_; }
    const std::vector<FieldActorSyncState>& actors() const noexcept { return actors_; }
    const std::vector<FieldBloodDropEvent>& bloodDropDecals() const noexcept { return bloodDropDecals_; }
    void clearBloodDropDecals() noexcept { bloodDropDecals_.clear(); }
    bool buildBloodDropDecalBatch(const BloodDropDecalBatchOptions& options, DrawBatch& out) const {
        return pp::buildBloodDropDecalBatch(bloodDropDecals_, options, out);
    }
    const std::vector<FieldFootprintEvent>& footprintDecals() const noexcept { return footprintDecals_; }
    void clearFootprintDecals() noexcept { footprintDecals_.clear(); }
    bool buildFootprintDecalBatch(const FootprintDecalBatchOptions& options, DrawBatch& out) const {
        return pp::buildFootprintDecalBatch(footprintDecals_, options, out);
    }
    bool buildFootprintDecalBatchForSpecies(DinosaurSpecies species,
                                            const FootprintDecalBatchOptions& options,
                                            DrawBatch& out) const {
        return pp::buildFootprintDecalBatchForSpecies(footprintDecals_, species, options, out);
    }
    bool buildHunterFootprintDecalBatch(const FootprintDecalBatchOptions& options,
                                        DrawBatch& out) const {
        return pp::buildHunterFootprintDecalBatch(footprintDecals_, options, out);
    }
    const std::vector<std::string>& missionAdapterWarnings() const noexcept { return adapterWarnings_; }
    HuntSummary summary() const { return session_.has_value() ? session_->summary() : HuntSummary{}; }

    const FieldActorSyncState* findActorById(ActorId id) const noexcept {
        for (const FieldActorSyncState& a : actors_) {
            if (a.actorId == id) return &a;
        }
        return nullptr;
    }

    const FieldActorSyncState* findActorByPlacementIndex(std::size_t placementIndex) const noexcept {
        if (placementIndex == kInvalidFieldIndex) return nullptr;
        for (const FieldActorSyncState& a : actors_) {
            if (a.placementIndex == placementIndex) return &a;
        }
        return nullptr;
    }

    const FieldActorSyncState* findActorByHuntSpawnIndex(std::size_t huntSpawnIndex) const noexcept {
        if (huntSpawnIndex == kInvalidFieldIndex) return nullptr;
        for (const FieldActorSyncState& a : actors_) {
            if (a.huntSpawnIndex == huntSpawnIndex) return &a;
        }
        return nullptr;
    }

private:
    FieldRuntime(FieldSession session,
                 FieldRuntimeConfig config,
                 std::vector<FieldLoadedActor> loadedActors,
                 std::vector<std::string> adapterWarnings)
        : session_(std::move(session)),
          config_(std::move(config)),
          loadedActors_(std::move(loadedActors)),
          adapterWarnings_(std::move(adapterWarnings)) {}

    void initializePlacementAndSync(const ZoneWalkSampler* walkSampler,
                                    const ZoneWalkFrame* initialWalkFrame) {
        if (!session_.has_value()) return;
        if (initialWalkFrame != nullptr) {
            lastPlayerFoot_ = initialWalkFrame->footPosition;
            hasLastPlayerFoot_ = true;
        }

        std::vector<GroundRejectReason> placeReasons;
        if (config_.placeAnimalsOnCreate && walkSampler != nullptr) {
            placeReasons = session_->placeAnimals(*walkSampler);
        }

        const auto& simAnimals = session_->animals();
        actors_.clear();
        actors_.resize(simAnimals.size());
        stats_.actorsConverted = simAnimals.size();
        stats_.actorsGrounded = 0u;
        stats_.actorsUngrounded = 0u;

        for (std::size_t i = 0u; i < simAnimals.size(); ++i) {
            const FieldAnimalState& sim = simAnimals[i];
            FieldActorSyncState& out = actors_[i];
            out.actorId = sim.agent.id;
            out.simIndex = i;
            if (i < loadedActors_.size()) {
                const FieldLoadedActor& src = loadedActors_[i];
                out.huntSpawnIndex = src.huntSpawnIndex;
                out.placementIndex = src.placementIndex;
                out.playbackActorIndex = src.playbackActorIndex;
                out.actorName = src.spawn.actorName;
                out.speciesName = src.spawn.speciesName;
                out.species = src.spawn.species;
                out.isFlyer = (src.spawn.species == DinosaurSpecies::Quetzalcoatlus) ||
                              (src.spawn.flightHeight > kHuntFlightHeightThreshold);
                out.initialPosition = Point{src.spawn.x, src.spawn.y, src.spawn.z};
                out.initialYawRadians = src.spawn.yawRadians;
                // PlacedModelSpec bakes initial actor meshes with yaw only (0 pitch, 0 roll).
                // Keeping initialPitch/Roll at 0 prevents makeActorRotationDelta3x3 from
                // subtracting a spawn slope pitch that was never baked into the mesh.
                out.initialPitchRadians = 0.0f;
                out.initialRollRadians = 0.0f;
                out.scale = src.spawn.scale;
            } else {
                out.actorName = sim.identity.actorKey;
                out.speciesName = sim.identity.speciesTag;
                out.species = sim.identity.species;
                out.initialPosition = sim.agent.position;
                out.initialYawRadians = sim.agent.yaw;
            }
            if (i < placeReasons.size()) out.initialPlacementReason = placeReasons[i];
            if (sim.agent.grounded) ++stats_.actorsGrounded;
            else ++stats_.actorsUngrounded;
        }

        syncActorsFromSession(walkSampler, nullptr);
        refreshMissionSnapshot();
    }

  public:
    void setStaticObstacles(std::vector<ZoneWalkSession::HorizontalCylinderObstacle> obstacles) {
        staticObstacles_ = std::move(obstacles);
    }

    const std::vector<ZoneWalkSession::HorizontalCylinderObstacle>& staticObstacles() const noexcept {
        return staticObstacles_;
    }
  private:

    void resolveAnimalStaticObstacles(const ZoneWalkSampler& walkSampler) noexcept {
        if (!session_.has_value() || staticObstacles_.empty()) {
            return;
        }
        auto& animals = session_->mutableAnimals();
        for (FieldAnimalState& sim : animals) {
            if (!sim.agent.grounded ||
                sim.agent.vitals.status != ActorVitalStatus::Awake ||
                sim.identity.species == DinosaurSpecies::Quetzalcoatlus) {
                continue;
            }
            const bool validBounds =
                std::isfinite(sim.worldBounds.min.x) && std::isfinite(sim.worldBounds.max.x) &&
                std::isfinite(sim.worldBounds.min.z) && std::isfinite(sim.worldBounds.max.z) &&
                sim.worldBounds.max.x > sim.worldBounds.min.x &&
                sim.worldBounds.max.z > sim.worldBounds.min.z;
            const float rawHalf = validBounds
                ? 0.5f * std::min(sim.worldBounds.max.x - sim.worldBounds.min.x, sim.worldBounds.max.z - sim.worldBounds.min.z)
                : 0.75f;
            const float bodyR = std::isfinite(rawHalf) ? std::clamp(rawHalf * 0.55f, 0.40f, 1.85f) : 0.75f;
            double ax = static_cast<double>(sim.agent.position.x);
            double az = static_cast<double>(sim.agent.position.z);
            bool pushed = false;
            for (int iter = 0; iter < 2; ++iter) {
                for (const auto& obs : staticObstacles_) {
                    if (!std::isfinite(obs.x) || !std::isfinite(obs.z) ||
                        !std::isfinite(obs.radius) || obs.radius <= 0.05f) {
                        continue;
                    }
                    const double minDist = static_cast<double>(bodyR) + static_cast<double>(obs.radius);
                    const double dx = ax - static_cast<double>(obs.x);
                    const double dz = az - static_cast<double>(obs.z);
                    const double distSq = dx * dx + dz * dz;
                    if (distSq >= minDist * minDist) {
                        continue;
                    }
                    double nx = 1.0, nz = 0.0;
                    if (distSq > 1.0e-8) {
                        const double dist = std::sqrt(distSq);
                        nx = dx / dist;
                        nz = dz / dist;
                    } else {
                        nx = -std::sin(static_cast<double>(sim.agent.yaw));
                        nz = -std::cos(static_cast<double>(sim.agent.yaw));
                    }
                    ax = static_cast<double>(obs.x) + nx * (minDist + 0.02);
                    az = static_cast<double>(obs.z) + nz * (minDist + 0.02);
                    pushed = true;
                }
            }
            if (pushed) {
                const ZoneWalkSample gs = walkSampler.sampleRaw(static_cast<float>(ax), static_cast<float>(az));
                if (gs.hasTerrain && gs.ground.valid && !gs.ground.waterOnly &&
                    std::isfinite(gs.ground.groundY)) {
                    sim.agent.position.x = static_cast<float>(ax);
                    sim.agent.position.z = static_cast<float>(az);
                    sim.agent.position.y = gs.ground.groundY;
                }
            }
        }
    }

    void syncActorsFromSession(const ZoneWalkSampler* walkSampler,
                               const FieldSessionStepResult* stepResult,
                               float dtSeconds = 0.0f) noexcept {
        namespace dfr = detail::field_runtime;
        if (!session_.has_value()) return;
        const auto& simAnimals = session_->animals();
        const std::size_t count = dfr::minVal(actors_.size(), simAnimals.size());

        for (std::size_t i = 0u; i < count; ++i) {
            const FieldAnimalState& sim = simAnimals[i];
            FieldActorSyncState& out = actors_[i];

            out.actorId = sim.agent.id;
            out.simIndex = i;
            out.position = sim.agent.position;
            out.velocity = sim.agent.velocity;
            out.yawRadians = sim.agent.yaw;
            out.grounded = sim.agent.grounded;
            out.worldBounds = sim.worldBounds;

            const bool wasIncapacitated = out.incapacitated;
            out.behavior = sim.agent.behavior;
            out.vitalStatus = sim.agent.vitals.status;
            out.portaledAway = sim.portaledAway;
            out.asleep = (out.vitalStatus == ActorVitalStatus::Asleep);
            out.defeated = (out.vitalStatus == ActorVitalStatus::Defeated);
            out.incapacitated = out.asleep || out.defeated;
            out.freezeAnimation = out.incapacitated || (sim.agent.vitals.stunRemainingSeconds > 0.0f) || sim.agent.vitals.foamed;

            out.health = sim.agent.vitals.health;
            out.maxHealth = sim.agent.vitals.maxHealth;
            out.sleepMeter = sim.agent.vitals.sleepMeter;
            out.sleepThreshold = sim.agent.vitals.sleepThreshold;
            out.sleepRemainingSeconds = sim.agent.vitals.sleepRemainingSeconds;
            out.sleepPendingSeconds = sim.agent.vitals.sleepPendingSeconds;
            out.stunDelaySpeedScale = static_cast<float>(wildlifeStunDelaySpeedFactor(sim.agent.vitals));
            out.foamSpeedScale = static_cast<float>(wildlifeFoamSpeedFactor(sim.agent.vitals));
            out.tranqSpeedScale = static_cast<float>(wildlifeTranqSpeedFactor(sim.agent.vitals));
            out.shrinkScale = (std::isfinite(sim.agent.vitals.shrinkScale) && sim.agent.vitals.shrinkScale > 0.0f)
                                  ? sim.agent.vitals.shrinkScale
                                  : 1.0f;
            out.timesHit = sim.timesHit;

            out.hitThisTick = false;
            out.provokedThisTick = false;
            out.incapacitatedThisTick = false;
            out.wokeThisTick = false;
            out.behaviorChangedThisTick = false;
            if (stepResult != nullptr && i < stepResult->animalSteps.size()) {
                const FieldAnimalStepInfo& info = stepResult->animalSteps[i];
                out.hitThisTick = info.hitByShot;
                out.provokedThisTick = info.provokedByShot;
                out.incapacitatedThisTick =
                    !wasIncapacitated &&
                    (info.incapacitatedByShot || info.wildlife.fellAsleep || info.wildlife.becameDefeated);
                out.wokeThisTick = info.wildlife.wokeFromSleep;
                out.behaviorChangedThisTick = info.behaviorChanged;
            }

            constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
            if (out.isFlyer && !out.incapacitated && !out.grounded) {
                out.pitchRadians = std::isfinite(sim.agent.pitchDeg) ? (sim.agent.pitchDeg * kDegToRad) : 0.0f;
                out.rollRadians = std::isfinite(sim.agent.rollDeg) ? (sim.agent.rollDeg * kDegToRad) : 0.0f;
            } else {
                float targetPitch = 0.0f;
                float targetRoll = 0.0f;
                if (config_.alignActorPitchToTerrainSlope &&
                    walkSampler != nullptr &&
                    out.grounded) {
                    const ZoneWalkSample s = walkSampler->sampleRaw(out.position.x, out.position.z);
                    if (s.hasTerrain && s.ground.hasNormal) {
                        const std::array<float, 3> n{s.ground.normal.x, s.ground.normal.y, s.ground.normal.z};
                        targetPitch = std::clamp(
                            computeHuntTerrainSlopePitchRadians(n, out.yawRadians),
                            -0.60f,
                            0.60f);
                        targetRoll = std::clamp(
                            dfr::computeHuntTerrainSlopeRollRadians(n, out.yawRadians),
                            -0.50f,
                            0.50f);
                    }
                }
                const float finalTargetRoll =
                    (out.incapacitated && std::isfinite(config_.incapacitatedRollRadians))
                        ? (config_.incapacitatedRollRadians + targetRoll)
                        : targetRoll;
                if (stepResult != nullptr && std::isfinite(dtSeconds) && dtSeconds > 0.0f) {
                    const float blend = static_cast<float>(
                        std::clamp(static_cast<double>(dtSeconds) * 8.0, 0.0, 1.0));
                    out.pitchRadians = out.pitchRadians + (targetPitch - out.pitchRadians) * blend;
                    out.rollRadians = out.rollRadians + (finalTargetRoll - out.rollRadians) * blend;
                } else {
                    out.pitchRadians = targetPitch;
                    out.rollRadians = finalTargetRoll;
                }
            }

            dfr::Mat3d rotDelta = dfr::makeActorRotationDelta3x3(
                out.initialPitchRadians, out.initialYawRadians, out.initialRollRadians,
                out.pitchRadians, out.yawRadians, out.rollRadians, config_.yawSign);
            if (out.shrinkScale != 1.0f) {
                const double s = static_cast<double>(out.shrinkScale);
                for (std::size_t r = 0u; r < 3u; ++r) {
                    for (std::size_t c = 0u; c < 3u; ++c) rotDelta[r][c] *= s;
                }
            }
            out.worldDeltaMatrix = dfr::makeWorldDeltaMatrix(out.initialPosition, out.position, rotDelta);
        }
    }

    void recordBloodDrops(const FieldSessionStepResult& step) {
        if (step.bloodDrops.empty()) return;
        for (const FieldBloodDropEvent& drop : step.bloodDrops) {
            ++stats_.bloodDropsEmitted;
            if (config_.maxBloodDropDecals == 0u) continue;
            if (bloodDropDecals_.size() >= config_.maxBloodDropDecals) {
                bloodDropDecals_.erase(bloodDropDecals_.begin());
            }
            bloodDropDecals_.push_back(drop);
        }
    }

    void recordFootprints(const FieldSessionStepResult& step,
                          const ZoneWalkSampler* walkSampler = nullptr) {
        if (step.footprints.empty()) return;
        for (FieldFootprintEvent fp : step.footprints) {
            ++stats_.footprintsEmitted;
            if (config_.maxFootprintDecals == 0u) continue;
            if (walkSampler != nullptr &&
                std::isfinite(fp.position.x) && std::isfinite(fp.position.z) &&
                std::isfinite(fp.yawRad) && std::isfinite(fp.scale) && fp.scale > 0.0f) {
                const GroundSample centerSample = walkSampler->sample(fp.position.x, fp.position.z);
                if (centerSample.valid && std::isfinite(centerSample.groundY)) {
                    fp.position.y = centerSample.groundY;
                }
                const FootprintDecalBatchOptions defOpts{};
                const float half = std::min(defOpts.baseHalfExtent * fp.scale, defOpts.maxHalfExtent);
                const float sy = std::sin(fp.yawRad);
                const float cy = std::cos(fp.yawRad);
                const float fx = sy * half;
                const float fz = cy * half;
                const float rx = cy * half;
                const float rz = -sy * half;
                const float cx[4] = {
                    fp.position.x - rx - fx,
                    fp.position.x + rx - fx,
                    fp.position.x + rx + fx,
                    fp.position.x - rx + fx,
                };
                const float cz[4] = {
                    fp.position.z - rz - fz,
                    fp.position.z + rz - fz,
                    fp.position.z + rz + fz,
                    fp.position.z - rz + fz,
                };
                bool anyValid = false;
                for (std::size_t ci = 0u; ci < 4u; ++ci) {
                    const GroundSample cs = walkSampler->sample(cx[ci], cz[ci]);
                    if (cs.valid && std::isfinite(cs.groundY)) {
                        fp.cornerGroundY[ci] = cs.groundY;
                        anyValid = true;
                    } else {
                        fp.cornerGroundY[ci] = fp.position.y;
                    }
                }
                fp.hasCornerHeights = anyValid;
            }
            if (footprintDecals_.size() >= config_.maxFootprintDecals) {
                footprintDecals_.erase(footprintDecals_.begin());
            }
            footprintDecals_.push_back(fp);
        }
    }

    void recordStepStats(const FieldSessionStepResult& step) noexcept {
        if (!step.simulationFrozen) ++stats_.ticksExecuted;
        stats_.elapsedSeconds = step.elapsedSeconds;
        if (step.weapon.fired) {
            ++stats_.shotsFired;
            if (step.shotHitAnimal) ++stats_.shotsHitActor;
            else if (step.weapon.shotResolved && step.weapon.shot.trace.hitKind == ShotHitKind::World) {
                ++stats_.shotsHitWorld;
            } else {
                ++stats_.shotsMissed;
            }
        }
        if (step.weapon.dryFired) ++stats_.dryFires;
        if (step.weapon.reloadCompleted) ++stats_.reloadsCompleted;
        if (step.shotHitAnimal && step.wildlifeShotImpact.incapacitated) {
            if (step.wildlifeShotImpact.vital.transitionedToDefeated) {
                ++stats_.actorsIncapacitated;
                ++stats_.actorsDefeated;
            } else if (step.wildlifeShotImpact.vital.transitionedToAsleep) {
                ++stats_.actorsIncapacitated;
                ++stats_.actorsSedated;
            }
        }
        for (const FieldAnimalStepInfo& info : step.animalSteps) {
            if (info.wildlife.becameDefeated) {
                if (info.previousBehavior != WildlifeBehaviorState::Asleep) {
                    ++stats_.actorsIncapacitated;
                }
                ++stats_.actorsDefeated;
            } else if (info.wildlife.fellAsleep) {
                ++stats_.actorsIncapacitated;
                ++stats_.actorsSedated;
            }
        }
        if (step.anyChargeContact) ++stats_.chargeContacts;
        if (std::isfinite(step.playerDamageTaken) && step.playerDamageTaken > 0.0f) {
            stats_.totalPlayerDamageTaken += static_cast<double>(step.playerDamageTaken);
        }
    }

    void refreshMissionSnapshot() {
        if (!session_.has_value()) {
            missionSnapshot_ = FieldMissionSnapshot{};
            return;
        }
        const HuntSummary sum = session_->summary();
        FieldMissionSnapshot snap{};
        snap.missionId = sum.missionId;
        snap.missionName = sum.missionName;
        snap.mapName = sum.mapName;
        snap.status = sum.status;
        snap.failureReason = sum.failureReason;
        snap.failureDetail = sum.failureDetail;
        snap.elapsedSeconds = sum.elapsedSeconds;
        snap.hasTimeLimit = sum.hasTimeLimit;
        snap.remainingTimeSeconds = sum.remainingTimeSeconds;
        snap.requiredObjectives = sum.requiredObjectives;
        snap.completedRequiredObjectives = sum.completedRequiredObjectives;
        snap.optionalObjectives = sum.optionalObjectives;
        snap.completedOptionalObjectives = sum.completedOptionalObjectives;
        snap.failedObjectives = sum.failedObjectives;
        snap.uniqueTargetsTaken = sum.uniqueTargetsTaken;
        snap.defeatedCount = sum.defeatedCount;
        snap.sedatedCount = sum.sedatedCount;
        snap.earnedReward = sum.earnedReward;
        snap.maxPossibleReward = sum.maxPossibleReward;
        snap.totalWeightTaken = sum.totalWeightTaken;
        snap.winWeightLbs = sum.winWeightLbs;
        snap.winTimeSeconds = sum.winTimeSeconds;
        snap.metWinWeight = sum.metWinWeight;
        snap.metWinTime = sum.metWinTime;
        snap.episodeNumber = sum.episodeNumber;
        snap.missionIndex = sum.missionIndex;
        snap.specialKind = sum.specialKind;
        snap.missionPay = sum.missionPay;
        snap.perTakePayFlag = sum.perTakePayFlag;
        snap.payDisplay = sum.payDisplay;
        snap.rescueCostCredits = sum.rescueCostCredits;
        snap.starsEligible = sum.starsEligible;
        snap.totalActors = actors_.size();
        for (const FieldActorSyncState& a : actors_) {
            if (a.defeated) ++snap.defeatedActors;
            else if (a.asleep) ++snap.asleepActors;
            else ++snap.awakeActors;
        }
        missionSnapshot_ = std::move(snap);
    }

    std::optional<FieldSession> session_;
    FieldRuntimeConfig config_{};
    std::vector<FieldLoadedActor> loadedActors_;
    std::vector<std::string> adapterWarnings_;
    std::vector<FieldActorSyncState> actors_;
    std::vector<FieldBloodDropEvent> bloodDropDecals_;
    std::vector<FieldFootprintEvent> footprintDecals_;
    FieldMissionSnapshot missionSnapshot_{};
    FieldRuntimeStats stats_{};
    std::vector<ZoneWalkSession::HorizontalCylinderObstacle> staticObstacles_;
    bool hasLastPlayerFoot_ = false;
    Point lastPlayerFoot_{0.0f, 0.0f, 0.0f};
};

inline void logFieldStart(std::ostream& os, const FieldRuntime& runtime) {
    const detail::field_runtime::StreamStateGuard guard(os);
    const FieldMissionSnapshot& m = runtime.missionSnapshot();
    const FieldRuntimeStats& s = runtime.stats();
    os << std::fixed << std::setprecision(4)
       << "field_start"
       << " mission_id=\"" << m.missionId << "\""
       << " mission_name=\"" << m.missionName << "\""
       << " status=" << fieldMissionStatusLabel(m.status)
       << " required_objectives=" << m.requiredObjectives
       << " optional_objectives=" << m.optionalObjectives
       << " actors=" << s.actorsConverted
       << " actors_grounded=" << s.actorsGrounded
       << " actors_ungrounded=" << s.actorsUngrounded
       << " adapter_warnings=" << runtime.missionAdapterWarnings().size()
       << "\n";
}

inline void logFieldStats(std::ostream& os,
                          const FieldRuntime& runtime,
                          const char* modeLabel = "field") {
    const detail::field_runtime::StreamStateGuard guard(os);
    const FieldMissionSnapshot& m = runtime.missionSnapshot();
    const FieldRuntimeStats& s = runtime.stats();
    const char* label = (modeLabel && modeLabel[0] != '\0') ? modeLabel : "field";
    os << std::fixed << std::setprecision(4)
       << "field_stats"
       << " mode=" << label
       << " status=" << fieldMissionStatusLabel(m.status)
       << " failure=" << fieldMissionFailureLabel(m.failureReason)
       << " ticks=" << s.ticksExecuted
       << " elapsed_seconds=" << s.elapsedSeconds
       << " required=" << m.completedRequiredObjectives << "/" << m.requiredObjectives
       << " shots=" << s.shotsFired
       << " hits_actor=" << s.shotsHitActor
       << " hits_world=" << s.shotsHitWorld
       << " misses=" << s.shotsMissed
       << " reloads=" << s.reloadsCompleted
       << " awake=" << m.awakeActors
       << " asleep=" << m.asleepActors
       << " defeated=" << m.defeatedActors
       << " charge_contacts=" << s.chargeContacts
       << " player_damage=" << s.totalPlayerDamageTaken
       << " reward=" << m.earnedReward << "/" << m.maxPossibleReward
       << "\n";
}

} // namespace pp
