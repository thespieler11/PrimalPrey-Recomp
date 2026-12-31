#pragma once

#include "core/bounds.hpp"
#include "core/geometry.hpp"
#include "core/ground_walk.hpp"
#include "core/shot_trace.hpp"
#include "core/field_weapon.hpp"

#include <algorithm>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace pp {

// Original compact portable C++17 deterministic wildlife behavior engine:
//   - States: Idle, Wander, Alert, Flee, Charge, plus Asleep / Defeated incapacitation
//   - Perception: player visibility (range, FOV, occlusion) + continuous/impulse noise
//   - Hysteresis & cooldowns: charge cooldown, flee cooldown, alert calm-down
//   - Configurable species tuning and mission-wide tuning multipliers/policies
//   - Ground sampler callback compatible with pp::GroundSample (Native/core/ground_walk.hpp)
//   - Direct incapacitation and swept-target integration with Native/core/shot_trace.hpp
//
// Coordinate & orientation convention (matching Native/core/ground_walk.hpp):
//   - Left-handed D3D space: +X right, +Y up, +Z forward.
//   - yaw = 0 faces +Z; +yaw turns right (+Z toward +X around +Y), wrapped in [-pi, +pi].
//   - Ground sampler contract: `GroundSample sample = sampler(float x, float z);`.

enum class WildlifeBehaviorState : std::uint8_t {
    Idle = 0,
    Wander = 1,
    Alert = 2,
    Flee = 3,
    Charge = 4,
    Asleep = 5,
    Defeated = 6,
};

inline const char* wildlifeBehaviorStateName(WildlifeBehaviorState state) noexcept {
    switch (state) {
        case WildlifeBehaviorState::Idle: return "Idle";
        case WildlifeBehaviorState::Wander: return "Wander";
        case WildlifeBehaviorState::Alert: return "Alert";
        case WildlifeBehaviorState::Flee: return "Flee";
        case WildlifeBehaviorState::Charge: return "Charge";
        case WildlifeBehaviorState::Asleep: return "Asleep";
        case WildlifeBehaviorState::Defeated: return "Defeated";
    }
    return "Unknown";
}

// Weapon categories matching Dinosaurs.sss Fear*/Anger* 8-slot modifier keys.
// Slot index in WildlifeSpeciesTuning::fearWeapon / angerWeapon is (value - 1).
enum class WildlifeGunKind : std::uint8_t {
    None = 0u,
    AnyGun = 1u,
    TranqPistol = 2u,
    Shotgun = 3u,
    SonicGun = 4u,
    ElectronRod = 5u,
    TranqRifle = 6u,
    ShrinkRay = 7u,
    FoamGun = 8u,
    Rifle = 9u,
    StasisGun = 10u,
    RailGun = 11u,
};

inline constexpr std::size_t kWildlifeGunKindCount = 11u;

// PrimalPrey.exe SDinosaur::vtable[36] (0x00449BA1, vt=0x005C1EA4) stat/SSS keys:
inline constexpr const char* kDinosaurStatKeyAge = "Age";
inline constexpr const char* kDinosaurStatKeyHitPoints = "HitPoints";
inline constexpr const char* kDinosaurStatKeyTranqPoints = "TranqPoints";
inline constexpr const char* kDinosaurStatKeyShrinkPct = "ShrinkPct";
inline constexpr const char* kDinosaurStatKeyStunDelayTime = "StunDelayTime";
inline constexpr const char* kDinosaurStatKeyFoamPoints = "FoamPoints";

// PrimalPrey.exe SDinosaur::vtable[35] (0x00449933, vt=0x005C1EA4):
//   loads 3 brain stat slots (loop 0..2 at 0x004499B3).
inline constexpr std::uint32_t kDinosaurBrainStatSlotCount = 3u;

// PrimalPrey.exe SDinosaur::vtable[44] (0x0044F3EA, vt=0x005C1EA4) anim state transition gate:
//   - Only transitions when currentState ([this+0x234]) != targetState ([this+0x238])
//     and blocked ([this+0x2f0]) == 0.
//   - If current anim is playing (0x518750), waits unless looping (0x518290 != 0)
//     or target flags ([this + target*0xc + 0x244]) & 0x8 != 0.
//   - Anim index cache sentinel: -1 = unresolved, -2 = missing (0xfffffffe).
inline constexpr std::uint32_t kDinosaurAnimFlagInterruptible = 0x8u;
inline constexpr std::int32_t kDinosaurAnimIndexUnresolved = -1;
inline constexpr std::int32_t kDinosaurAnimIndexMissing = -2;

inline constexpr bool canTransitionDinosaurAnim(std::int32_t currentState,
                                                std::int32_t targetState,
                                                bool blocked,
                                                bool currentAnimPlaying,
                                                bool currentAnimLooping,
                                                std::uint32_t targetAnimFlags) noexcept {
    if (currentState == targetState || blocked) return false;
    if (!currentAnimPlaying || currentAnimLooping) return true;
    return (targetAnimFlags & kDinosaurAnimFlagInterruptible) != 0u;
}

// PrimalPrey.exe SDinosaur::vtable[43] (0x0044F1B2, vt=0x005C1EA4) anim-event watcher:
//   - Resets lastProcessedFrame ([this+0x348]) to -1 when anim index ([model+0xc]) changes
//     from [this+0x34c] or currentFrame < lastProcessedFrame (0x0044F23E..0x0044F25D).
//   - Formats anim key with "Anim%s" (0x0044F2C2).
inline constexpr const char* kDinosaurAnimKeyFormat = "Anim%s";
inline constexpr std::int32_t kDinosaurAnimEventFrameReset = -1;

inline constexpr bool shouldResetDinosaurAnimEventFrame(std::int32_t currentAnimIndex,
                                                        std::int32_t lastAnimIndex,
                                                        std::int32_t currentFrame,
                                                        std::int32_t lastProcessedFrame) noexcept {
    return currentAnimIndex != lastAnimIndex || currentFrame < lastProcessedFrame;
}

// PrimalPrey.exe SDinosaurBrain::vtable[1] (0x0045BC2F, vt=0x005C1FB0) debug state formatting:
//   "Main Interest: %s SubInterest: %s Action: %s"
//   When [this+0x14] == 2 -> subinterest from [this+0x24] (0x4516d4);
//   when [this+0x14] == 1 -> subinterest from [this+0x1c] (0x4517f6);
//   otherwise -> "????".
inline constexpr std::uint32_t kBrainInterestSub1 = 1u;
inline constexpr std::uint32_t kBrainInterestSub2 = 2u;
inline constexpr const char* kBrainSubInterestUnknown = "????";
inline constexpr const char* kBrainDebugFormat = "Main Interest: %s SubInterest: %s Action: %s";

inline constexpr std::int32_t selectDinosaurBrainSubInterestSlot(std::uint32_t mainInterest,
                                                                 std::int32_t subInterest1,
                                                                 std::int32_t subInterest2) noexcept {
    if (mainInterest == kBrainInterestSub2) return subInterest2;
    if (mainInterest == kBrainInterestSub1) return subInterest1;
    return -1;
}

// PrimalPrey.exe SDinosaur::vtable[37] (0x0044D838) & vtable[38] (0x0044DB44, vt=0x005C1EA4):
//   - Run speed (vtable[38]): scale = modelScale * ageOrSizeScale ([this+0x2f4]);
//     returns [data+0x24] * scale (0.0f if data == nullptr).
//   - Current move speed (vtable[37]):
//       state ([this+0x234]) == 2      -> walkSpeed ([data+0x28])
//       state == 4 or 6                -> runSpeed  ([data+0x24])
//       otherwise                      -> 0.0f
//     If vitality ([this+0x1dc]) > 0.1f (0x5c1638) and not dead/tranq/stunned and
//     state != 11 (0xb) and state != 12 (0xc) and baseSpeed == 0.0f, falls back to walkSpeed.
inline constexpr std::int32_t kDinosaurMoveStateWalk = 2;
inline constexpr std::int32_t kDinosaurMoveStateRun4 = 4;
inline constexpr std::int32_t kDinosaurMoveStateRun6 = 6;
inline constexpr std::int32_t kDinosaurMoveStateBlocked11 = 11;
inline constexpr std::int32_t kDinosaurMoveStateBlocked12 = 12;
inline constexpr float kDinosaurMoveMinVitality = 0.1f;

inline constexpr float computeDinosaurRunSpeed(bool hasSpeciesData,
                                               float runSpeed,
                                               float modelScale,
                                               float sizeScale) noexcept {
    if (!hasSpeciesData) return 0.0f;
    return runSpeed * (modelScale * sizeScale);
}

inline constexpr float computeDinosaurMoveSpeedBase(bool hasSpeciesData,
                                                    std::int32_t state,
                                                    float walkSpeed,
                                                    float runSpeed,
                                                    float vitality,
                                                    bool incapacitated) noexcept {
    if (!hasSpeciesData) return 0.0f;
    float baseSpeed = 0.0f;
    if (state == kDinosaurMoveStateWalk) {
        baseSpeed = walkSpeed;
    } else if (state == kDinosaurMoveStateRun4 || state == kDinosaurMoveStateRun6) {
        baseSpeed = runSpeed;
    }
    if (baseSpeed == 0.0f &&
        !incapacitated &&
        vitality > kDinosaurMoveMinVitality &&
        state != kDinosaurMoveStateBlocked11 &&
        state != kDinosaurMoveStateBlocked12) {
        baseSpeed = walkSpeed;
    }
    return baseSpeed;
}

// PrimalPrey.exe SDinosaur::vtable[24] (0x0044A9A7..0x0044AB2F, vt=0x005C1EA4) per-frame tick gate
// and SDinosaur::vtable[34] (0x004492DD) SDinosaurBrain allocation size:
inline constexpr std::uint32_t kDinosaurBrainStructSize = 0x5d8u;       // 0x004492DD: push 0x5d8
inline constexpr float kDinosaurUpdateIntervalSeconds = 0.1f;           // 0x0044AA20: 0x3dcccccd (10 Hz)

struct DinosaurTickGateState {
    float accumulatorSeconds = 0.0f;      // [this+0x1e8]
    std::uint32_t stateCode = 0u;         // [this+0x234]
    std::uint32_t statusExpireTickMs = 0u;// [this+0x37c]
    bool aiActive = true;                 // [this+0x1b0]
    bool activeFlag = true;               // 0x0044AA30: call 0x410aa0
};

struct DinosaurTickGateResult {
    bool shouldTick = false;
    bool expireStatus = false;   // 0x0044AA68..0x0044AA9A: call 0x44c680
    bool tickBrain = false;      // 0x0044AAA5..0x0044AAC1: call 0x452819(dt)
    bool callSubUpdates = false; // 0x0044AAC6..0x0044AB2F: vtable[46],[45],[44],[43]
};

inline DinosaurTickGateResult stepDinosaurTickGate(DinosaurTickGateState& state,
                                                   float dtSeconds,
                                                   std::uint32_t nowTickMs) noexcept {
    DinosaurTickGateResult out{};
    if (!std::isfinite(dtSeconds)) return out;
    state.accumulatorSeconds -= dtSeconds;
    if (state.accumulatorSeconds > 0.0f) return out;

    state.accumulatorSeconds = kDinosaurUpdateIntervalSeconds;
    if (!state.activeFlag) return out;
    if (state.stateCode == kDinosaurMoveStateBlocked11 ||
        state.stateCode == kDinosaurMoveStateBlocked12) {
        return out;
    }

    out.shouldTick = true;
    out.expireStatus = (state.statusExpireTickMs > 0u && state.statusExpireTickMs < nowTickMs);
    out.tickBrain = state.aiActive;
    out.callSubUpdates = true;
    return out;
}

// PrimalPrey.exe SDinosaur::vtable[40] (0x0044ECCD) & vtable[41] (0x0044ECE8, vt=0x005C1EA4):
//   simple DWORD field getters at [this+0x384] and [this+0x380].
inline constexpr std::uint32_t kDinosaurFieldOffset380 = 0x380u;
inline constexpr std::uint32_t kDinosaurFieldOffset384 = 0x384u;

// PrimalPrey.exe SDinosaur::vtable[8] (0x0044DCA3..0x0044DDF6, vt=0x005C1EA4) command dispatch:
//   - "kill" (0x005F2C54): clears focus target if self (0x40f160/0x40f16a), calls 0x4112e0(this, 1).
//   - "brandnewfunk" (0x005F2C5C): reloads species data and calls vtable[34] ([eax+0x88]).
inline constexpr const char* kDinosaurCmdKill = "kill";
inline constexpr const char* kDinosaurCmdReloadSpecies = "brandnewfunk";

enum class DinosaurCommandKind : std::uint8_t {
    Unknown = 0,
    Kill = 1,
    ReloadSpecies = 2,
};

inline bool asciiEqualNoCase(const char* a, const char* b) noexcept {
    if (!a || !b) return false;
    while (*a != '\0' && *b != '\0') {
        const unsigned char ca = static_cast<unsigned char>(*a++);
        const unsigned char cb = static_cast<unsigned char>(*b++);
        const unsigned char la = (ca >= 'A' && ca <= 'Z') ? static_cast<unsigned char>(ca + 32u) : ca;
        const unsigned char lb = (cb >= 'A' && cb <= 'Z') ? static_cast<unsigned char>(cb + 32u) : cb;
        if (la != lb) return false;
    }
    return *a == '\0' && *b == '\0';
}

inline DinosaurCommandKind classifyDinosaurCommand(const char* cmd) noexcept {
    if (asciiEqualNoCase(cmd, kDinosaurCmdKill)) return DinosaurCommandKind::Kill;
    if (asciiEqualNoCase(cmd, kDinosaurCmdReloadSpecies)) return DinosaurCommandKind::ReloadSpecies;
    return DinosaurCommandKind::Unknown;
}

// PrimalPrey.exe SDinosaur::vtable[45] (0x0044F73A, vt=0x005C1EA4) terrain pitch slew:
//   - When active and not incapacitated: target = (baseOffset - terrainSlope) * 2.0f;
//     otherwise target = 0.0f.
//   - Slews current toward target by at most 5.0f (0x5c1674) per tick.
inline constexpr float kDinosaurPitchSlewStep = 5.0f;
inline constexpr float kDinosaurPitchSlopeScale = 2.0f;

inline constexpr float stepDinosaurTerrainPitch(float currentPitch,
                                                bool activePitchState,
                                                bool incapacitated,
                                                float baseOffset,
                                                float terrainSlope) noexcept {
    if (incapacitated) return currentPitch;
    if (!activePitchState) return 0.0f;
    const float target = (baseOffset - terrainSlope) * kDinosaurPitchSlopeScale;
    if (currentPitch + kDinosaurPitchSlewStep < target) {
        return currentPitch + kDinosaurPitchSlewStep;
    }
    if (currentPitch - kDinosaurPitchSlewStep > target) {
        return currentPitch - kDinosaurPitchSlewStep;
    }
    return currentPitch;
}

// PrimalPrey.exe SDinosaur::vtable[44] (0x0044F3EA..0x0044F554, vt=0x005C1EA4):
//   Each state record at [this+0x23c + state*0xc] is 12 bytes (0xc).
inline constexpr std::uint32_t kDinosaurAnimStateRecordSize = 0xcu;

// PrimalPrey.exe SDinosaur::vtable[47] (0x00450BCB..0x00450C88, vt=0x005C1EA4):
//   Scans a 3x3 zone grid neighborhood (dx in [-1, 1], dz in [-1, 1]) around the dinosaur's cell.
inline constexpr std::int32_t kDinosaurNeighborCellRadius = 1;
inline constexpr std::int32_t kDinosaurNeighborCellGridSide = (kDinosaurNeighborCellRadius * 2) + 1;
inline constexpr std::int32_t kDinosaurNeighborCellCount =
    kDinosaurNeighborCellGridSide * kDinosaurNeighborCellGridSide;

// PrimalPrey.exe SDinosaur::vtable[34] tail (0x004493DB..0x00449522, vt=0x005C1EA4):
//   - Species IDs stored at [this+0x1c4] match pp::DinosaurSpecies in core/dino_placements.hpp:
//       Troodon=6 (0x005F2834), Triceratops=7 (0x005F283C), Quetzalcoatlus=8 (0x005F2848),
//       Lambeosaurus=9 (0x005F2858), TRex=10 (0x005F2868), fallback=0 (0x004494AC).
//   - Init scale/blend parameter = 0.5f (0x3f000000 @ 0x004494D9).
//   - Fallback animation lookup key = "Animxxx" (0x005F2870 @ 0x00449522).
inline constexpr float kDinosaurInitScaleBias = 0.5f;
inline constexpr const char* kDinosaurAnimFallbackKey = "Animxxx";

// PrimalPrey.exe SDinosaur::vtable[40]/[41] (0x0044ECCD/0x0044ECE8, vt=0x005C1EA4):
//   - vtable[40] returns [this+0x384] (HitPoints loaded in vtable[36] at 0x00449C36..0x00449C51).
//   - vtable[41] returns [this+0x380].
// PrimalPrey.exe SDinosaur::vtable[42] (0x0044F08A, vt=0x005C1EA4) periodic call/jitter timer
// is implemented canonically below via DinosaurCallTimerState / stepDinosaurCallTimer.

struct WildlifeWeaponEmotionMods {
    float fear = 0.0f;
    float anger = 0.0f;
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell species tuning defaults (bounds, vitals, speeds, turn rates, perception, thresholds, flee/charge rules).
struct WildlifeSpeciesTuning {
    std::uint32_t speciesId = 0u;
    Point halfExtents{0.6f, 0.9f, 1.0f};
    float eyeHeight = 1.4f;

    float maxHealth = 100.0f;
    float sleepThreshold = 100.0f;
    float sleepDecayPerSecond = 2.0f;
    float sleepDurationSeconds = 12.0f;
    float sleepDelaySeconds = 0.0f;        // Dinosaurs.sss StunDelayTime (ms / 1000)
    float tranqAbsorptionRatePerSec = 0.0f; // 76.0f for PrimalPrey.exe dinosaurs (0x005C1F74)
    float tranqScaleDivisor = 1.0f;         // Physical Size/100 scale ([this+0xe4] via 0x00425A70)
    float foamThreshold = 0.0f;            // Dinosaurs.sss FoamPoints (0 = disabled until populated)
    float shrinkPct = 100.0f;              // Dinosaurs.sss ShrinkPct (shrink speed modifier %)
    float attackDamage = 0.0f;             // Dinosaurs.sss AttackDamage; 0 = use player config fallback
    std::int32_t killAnimType = 0;         // SPlayer::vtable[40] (0x004B6173) killer type via 0x450900 (0, 1, or 2)
    float deathDropSoundDelay = 0.0f;      // Dinosaurs.sss DeathDropSoundDelay (seconds)
    float treeColDistance = 6.0f;          // Dinosaurs.sss TreeColDistance (meters; Dinosaur base line 27 = 6.0)
    // Dinosaurs.sss blood-drop & footprint 8-slot ranges (SDinosaur::vtable[42], 0x0044F08A).
    std::int32_t minBloodDropRateMs = 0;   // MinBloodDropRate (ms; 0 = unset/disabled)
    std::int32_t maxBloodDropRateMs = 0;   // MaxBloodDropRate (ms)
    std::int32_t minBloodDropTimeMs = 0;   // MinBloodDropTime (ms)
    std::int32_t maxBloodDropTimeMs = 0;   // MaxBloodDropTime (ms)
    float bloodSize = 0.0f;                // BloodSize (100 = full size)
    float footPrintScale = 100.0f;         // FootPrintScale (100 = full size)
    // SDinosaur FootSound loader (0x0044A430..0x0044A5F7, 0x0044A4B6): FootSound00..03 (max 4) & SplashSound00..01.
    std::vector<std::string> footSounds{};
    std::vector<std::string> splashSounds{};
    bool emitFootstepAudioCues = false; // Opt-in: emits FootSound/SplashSound cues during horizontal travel
    float footstepStrideMeters = 2.0f;  // PLACEHOLDER: pending PrimalPrey.exe parity — SDinosaur anim/stride trigger
    bool immuneToDamage = false;
    bool immuneToSleep = false;

    float wanderSpeed = 2.5f;
    float fleeSpeed = 8.0f;
    float chargeSpeed = 9.5f;
    float wanderTurnRate = 2.5f;
    float alertTurnRate = 4.0f;
    float fleeTurnRate = 6.0f;
    float chargeTurnRate = 5.0f;
    float maxSlopeRadians = kDefaultGroundMaxSlopeRadians;
    float maxWaterDepth = kDefaultGroundMaxWaterDepth;
    float maxSubstepDistance = 0.5f;
    std::uint32_t maxSubsteps = 32u;

    float idleMinSeconds = 1.5f;
    float idleMaxSeconds = 4.0f;
    float wanderMinSeconds = 2.0f;
    float wanderMaxSeconds = 5.0f;
    float wanderRadius = 12.0f;
    float waypointArrivalRadius = 0.75f;

    float sightRange = 28.0f;
    float sightFovRadians = 2.0943951f; // 120 deg
    float hearingRange = 20.0f;
    float scentRange = 0.0f;           // Dinosaurs.sss MaxScentRange (0 disables until populated)
    float sightAwarenessRate = 1.2f;
    float hearingAwarenessRate = 0.9f;
    float scentAwarenessRate = 0.45f;  // PLACEHOLDER: pending PrimalPrey.exe parity
    float impulseAwarenessGain = 0.85f;
    float awarenessDecayPerSecond = 0.25f;
    float calmThreshold = 0.15f;
    float alertThreshold = 0.35f;
    float threatThreshold = 0.85f;
    float alertMinDurationSeconds = 1.5f;
    float wakeAlertAwareness = 0.5f;

    bool canFlee = true;
    bool canCharge = false;
    bool hasReactionProfile = false;   // True when populated from Dinosaurs.sss reaction lists
    bool canDefend = false;            // Dinosaurs.sss WaryReaction/AngerReaction "Defend"
    bool canStampede = false;          // Dinosaurs.sss AngerReaction/HungerReaction "Stampede"
    bool canScatter = false;           // Dinosaurs.sss AngerReaction "Scatter"
    bool canSurround = false;          // Dinosaurs.sss AngerReaction/HungerReaction "Surround"
    bool prefersChargeOnAnger = false; // Dinosaurs.sss AngerReaction contains Strike/DiveStrike/SoloStrike/Surround
    float herdRadius = 0.0f;           // Dinosaurs.sss HerdRadius (0 disables herd propagation until populated)
    float fearPain = 0.0f;             // Dinosaurs.sss FearPain (pain-driven flee impulse)
    float angerPain = 0.0f;            // Dinosaurs.sss AngerPain (pain-driven anger/charge impulse)
    std::array<float, kWildlifeGunKindCount> fearWeapon{};  // Dinosaurs.sss FearAnyGun..FearRailGun
    std::array<float, kWildlifeGunKindCount> angerWeapon{}; // Dinosaurs.sss AngerAnyGun..AngerRailGun
    float aggression = 0.0f;
    float chargeAggressionThreshold = 0.5f;
    float chargeTriggerRange = 18.0f;
    float chargeContactRadius = 1.5f;
    float flightHeight = 0.0f;            // Dinosaurs.sss FlightHeight (>0.1f => airborne flyer, e.g. Quetzalcoatlus = 50)
    float chargeMaxDurationSeconds = 6.0f;
    float chargeLeashDistance = 35.0f;
    float chargeCooldownSeconds = 3.0f;
    float fleeSafeDistance = 36.0f;
    float fleeMinDurationSeconds = 2.5f;
    float fleeMaxDurationSeconds = 10.0f;
    float fleeCooldownSeconds = 2.0f;
    float lowHealthFleeFraction = 0.25f;
    float defaultDamageScale = kDefaultDamageScale; // SDinosaur::vtable[27] (0x0044B933): default DamageScale = 1.0f
    bool provokeOnHit = true;
    bool permanentSleep = false;
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell mission-wide wildlife multiplier and dt-cap defaults.
struct WildlifeMissionTuning {
    float speedScale = 1.0f;
    float sightRangeScale = 1.0f;
    float hearingRangeScale = 1.0f;
    float scentRangeScale = 1.0f;
    Point windDirection{0.0f, 0.0f, 0.0f}; // Horizontal (X, Z) direction wind blows TOWARD; zero = calm
    float windStrength = 1.0f;             // Multiplier on downwind scent carry (>= 0)
    float visibilityScale = 1.0f;
    float noiseScale = 1.0f;
    float awarenessGainScale = 1.0f;
    float awarenessDecayScale = 1.0f;
    float aggressionScale = 1.0f;
    float cooldownScale = 1.0f;
    float healthScale = 1.0f;
    float sleepThresholdScale = 1.0f;
    bool allowFlee = true;
    bool allowCharge = true;
    // Opt-in SDinosaur::vtable[24] (0x0044A9A7..0x0044AB2F) 10 Hz tick gate (0.1f accumulator).
    bool enableDinosaurTickGate = false;
    std::uint32_t nowTickMs = 0u;
    float maxDtSeconds = 0.1f;
    GroundWalkBounds worldBounds{};
};

struct WildlifePlayerStimulus {
    bool present = false;
    Point position{0.0f, 0.0f, 0.0f};
    Point velocity{0.0f, 0.0f, 0.0f};
    float noiseLevel = 0.0f;
    float visibility = 1.0f;
    float scentLevel = 1.0f;
    bool lineOfSightBlocked = false;
    bool emittedLoudImpulse = false;
    Point impulsePosition{0.0f, 0.0f, 0.0f};
    float impulseNoise = 0.0f;
    WildlifeGunKind impulseGunKind = WildlifeGunKind::None;
};

// Resolves Dinosaurs.sss Fear*/Anger* modifier for a given weapon category.
// Takes max(AnyGun, specific) so species specifying both (e.g. Gastonia FearAnyGun & FearSonicGun)
// do not double-count, while specific overrides (e.g. TRex AngerRailGun, Styracosaurus FearShotgun)
// apply on top of a zero AnyGun base.
// PLACEHOLDER: pending PrimalPrey.exe parity — exact exe combination formula is not yet extracted.
inline WildlifeWeaponEmotionMods resolveWildlifeWeaponEmotion(const WildlifeSpeciesTuning& s,
                                                              WildlifeGunKind gunKind) noexcept {
    if (gunKind == WildlifeGunKind::None) return {};
    const auto sanitize = [](float v) noexcept -> float {
        return (std::isfinite(v) && v > 0.0f) ? v : 0.0f;
    };
    const float anyFear = sanitize(s.fearWeapon[0]);
    const float anyAnger = sanitize(s.angerWeapon[0]);
    if (gunKind == WildlifeGunKind::AnyGun) return {anyFear, anyAnger};
    const std::size_t idx = static_cast<std::size_t>(gunKind) - 1u;
    if (idx >= kWildlifeGunKindCount) return {anyFear, anyAnger};
    const float specFear = sanitize(s.fearWeapon[idx]);
    const float specAnger = sanitize(s.angerWeapon[idx]);
    return {
        specFear > anyFear ? specFear : anyFear,
        specAnger > anyAnger ? specAnger : anyAnger,
    };
}

// Verified SPlayer stealth/scent profile constants from original-1.0.0.1.bin
// (SHA-256 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278):
//   - 0x004B6C81..0x004B6D7D sets [profile+0x0c] (noise) and [profile+0x08] (visibility):
//       stationary = 0.2f (0x3e4ccccd @ 0x004B6D05, 0x004B6D1C)
//       walking    = 0.5f (0x3f000000 @ 0x004B6CEF, 0x004B6CFC)
//       running    = 0.9f (0x3f666666 @ 0x004B6CD9, 0x004B6CE6; 0x00410EE0 bit 0x02)
//       crouching  = visibility *= 0.5f (0x005C1F6C @ 0x004B6D4C..0x004B6D61; 0x00411000 bit 0x400)
//   - 0x004B6D26..0x004B6D43 sets [profile+0x04] (scent):
//       CoverScent ([SPlayer+0x1fc] != 0) -> 0.0f (@ 0x004B6D2F)
//       normal                            -> 0.1f (0x3dcccccd @ 0x004B6D3B)
inline constexpr float kOriginalPlayerStealthIdle = 0.2f;
inline constexpr float kOriginalPlayerStealthWalk = 0.5f;
inline constexpr float kOriginalPlayerStealthRun = 0.9f;
inline constexpr float kOriginalPlayerCrouchVisibilityMultiplier = 0.5f;
inline constexpr float kOriginalPlayerBaseScent = 0.1f;
inline constexpr float kOriginalCoverScentMultiplier = 0.0f;

inline void applyCoverScentToStimulus(WildlifePlayerStimulus& stimulus,
                                      bool coverScentActive,
                                      float multiplier = kOriginalCoverScentMultiplier) noexcept {
    if (!coverScentActive) return;
    const float clamped = (std::isfinite(multiplier) && multiplier >= 0.0f)
                              ? (multiplier <= 1.0f ? multiplier : 1.0f)
                              : kOriginalCoverScentMultiplier;
    stimulus.scentLevel *= clamped;
}

// PrimalPrey.exe SWeather::vtable[1] (vt=0x005C4910) wind unit conversion constants:
//   - 0x005C4928 (f64 = 1609.344, ref 0x004D7DDC): meters per mile
//   - 0x005C4930 (f64 = 3600.0,   ref 0x004D7DD6): seconds per hour
// Used for game_wind_mph (0x005EE920) <-> game_wind_mps (0x005EE930).
inline constexpr double kWeatherMetersPerMile = 1609.344;
inline constexpr double kWeatherSecondsPerHour = 3600.0;

inline double windMphToMps(double mph) noexcept {
    if (!std::isfinite(mph) || mph <= 0.0) return 0.0;
    return mph * (kWeatherMetersPerMile / kWeatherSecondsPerHour);
}

inline double windMpsToMph(double mps) noexcept {
    if (!std::isfinite(mps) || mps <= 0.0) return 0.0;
    return mps * (kWeatherSecondsPerHour / kWeatherMetersPerMile);
}

// Sets WildlifeMissionTuning wind vector from speed in mph (converted via SWeather::vtable[1]
// constants to m/s) and heading in degrees (0 = +Z, +90 = +X, matching core camera/walk yaw).
inline void setWildlifeWindFromMphAndDeg(WildlifeMissionTuning& mission,
                                         double windMph,
                                         double windDirDeg) noexcept {
    const double mps = windMphToMps(windMph);
    if (mps <= 0.0 || !std::isfinite(windDirDeg)) {
        mission.windStrength = 0.0f;
        mission.windDirection = {0.0f, 0.0f, 0.0f};
        return;
    }
    constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
    const double rad = windDirDeg * kDegToRad;
    mission.windStrength = static_cast<float>(mps);
    mission.windDirection = {static_cast<float>(std::sin(rad)), 0.0f, static_cast<float>(std::cos(rad))};
}

struct DinosaurCallTimerState {
    bool active = false;
    std::int32_t nextCallMs = 0;      // [this + 0x32c]
    std::int32_t remainingMs = 0;     // [this + 0x330]
    float baseCallScale = 1.0f;       // [this + 0x334]
    std::int32_t minIntervalMs = 0;   // [this + 0x338]
    std::int32_t maxIntervalMs = 0;   // [this + 0x33c]
};

struct DinosaurCallStepResult {
    bool emittedCall = false;
    float callScale = 0.0f;
    bool deactivated = false;
};

// Matches SDinosaur::vtable[42] (0x0044F08A, vt=0x005C1EA4) blood-drop timer state.
struct DinosaurBloodDropState {
    bool active = false;             // [this + 0x328]
    std::int32_t nextDropMs = 0;     // [this + 0x32c]
    std::int32_t remainingMs = 0;    // [this + 0x330]
    float bloodSize = 0.0f;          // [this + 0x334] (Dinosaurs.sss BloodSize)
    std::int32_t minRateMs = 0;      // [this + 0x338] (Dinosaurs.sss MinBloodDropRate, ms)
    std::int32_t maxRateMs = 0;      // [this + 0x33c] (Dinosaurs.sss MaxBloodDropRate, ms)
};

struct DinosaurBloodDropStepResult {
    bool emittedDrop = false;
    float dropScale = 0.0f;
    bool deactivated = false;
};

struct WildlifeAgent {
    ActorId id = kInvalidActorId;
    std::uint32_t speciesId = 0u;
    Point position{0.0f, 0.0f, 0.0f};
    Point velocity{0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    bool grounded = false;
    Point homePosition{0.0f, 0.0f, 0.0f};
    Point waypoint{0.0f, 0.0f, 0.0f};
    Point chargeOrigin{0.0f, 0.0f, 0.0f};
    Point lastStimulusPosition{0.0f, 0.0f, 0.0f};
    bool hasLastStimulus = false;
    WildlifeBehaviorState behavior = WildlifeBehaviorState::Idle;
    float awareness = 0.0f;
    float stateElapsedSeconds = 0.0f;
    float stateDurationSeconds = 0.0f;
    float chargeCooldownSeconds = 0.0f;
    float fleeCooldownSeconds = 0.0f;
    float surroundAngleOffsetRadians = 0.0f;
    std::uint64_t rngState = 0x9E3779B97F4A7C15ull;
    ActorVitalState vitals{};
    DinosaurCallTimerState callTimer{};
    DinosaurBloodDropState bloodDropTimer{};
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
    float pitchBaseOffsetDeg = 0.0f;
    bool animBlocked = false;
    bool currentAnimPlaying = false;
    bool currentAnimLooping = true;
    std::uint32_t targetAnimFlags = kDinosaurAnimFlagInterruptible;
    std::int32_t animStateId = 0;
    DinosaurTickGateState tickGate{};
    float footstepDistanceAccum = 0.0f;
    std::uint32_t footstepSoundIndex = 0u;
    bool onWaterSurface = false;
    float waterDepth = 0.0f;
};

struct WildlifeStepResult {
    WildlifeBehaviorState previousBehavior = WildlifeBehaviorState::Idle;
    WildlifeBehaviorState newBehavior = WildlifeBehaviorState::Idle;
    bool stateChanged = false;
    bool moved = false;
    bool blocked = false;
    bool steeredAroundObstacle = false;
    bool sawPlayer = false;
    bool heardPlayer = false;
    bool heardImpulse = false;
    bool smelledPlayer = false;
    bool chargeContact = false;
    bool wokeFromSleep = false;
    bool fellAsleep = false;
    bool becameDefeated = false;
    bool emittedCall = false;
    float callScale = 0.0f;
    bool callDeactivated = false;
    bool emittedBloodDrop = false;
    float bloodDropScale = 0.0f;
    float bloodDropJitterX = 0.0f;
    float bloodDropJitterZ = 0.0f;
    // 0x004501C5..0x00450244: 3-drop X/Z random walk starting from (bloodDropJitterX, bloodDropJitterZ).
    std::array<float, 3u> bloodDropWalkJitterX{};
    std::array<float, 3u> bloodDropWalkJitterZ{};
    bool bloodDropDeactivated = false;
    bool emittedFootstep = false;
    bool footstepIsSplash = false;
    std::uint32_t footstepSlot = 0u;
    GroundRejectReason rejectReason = GroundRejectReason::None;
    float clampedDtSeconds = 0.0f;
    float horizontalDistance = 0.0f;
    float stunDelaySpeedScale = 1.0f;
    float foamSpeedScale = 1.0f;
    float tranqSpeedScale = 1.0f;
    float sightSignal = 0.0f;
    float noiseSignal = 0.0f;
    float scentSignal = 0.0f;
    float terrainPitchDeg = 0.0f;
    float terrainRollDeg = 0.0f;
    bool tickGated = false;
    DinosaurTickGateResult tickGate{};
};

struct WildlifeShotImpact {
    ShotApplyResult vital{};
    WildlifeBehaviorState previousBehavior = WildlifeBehaviorState::Idle;
    WildlifeBehaviorState newBehavior = WildlifeBehaviorState::Idle;
    bool behaviorChanged = false;
    bool incapacitated = false;
    bool provoked = false;
    // Verified SDinosaur::vtable[27] (0x0044BA54..0x0044BF50) derived outputs:
    DinosaurHitVfxScale hitVfxScale{};       // 0x0044BA65..0x0044BAC9
    float remainingHealthRatio = 0.0f;       // 0x0044BC1A..0x0044BC59
    float remainingTranqRatio = 0.0f;        // 0x0044BEBD..0x0044BF1E
    bool triggersKnockback = false;          // 0x0044BD37 (damage >= 1.0f)
    bool bloodDropActivated = false;         // SDinosaur::vtable[42] (0x0044F08A) armed on non-lethal hit
};

struct WildlifeShotResolution {
    ShotTraceResult trace{};
    WildlifeShotImpact impact{};
};

struct WildlifeAlwaysClearSight {
    bool operator()(Point /*fromEye*/, Point /*toTarget*/) const noexcept { return true; }
};

namespace detail {
namespace wildlife {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 2.0 * kPi;
inline constexpr double kHalfPi = 0.5 * kPi;
inline constexpr double kHardMaxSlopeRadians = kHalfPi - 1.0e-4;
inline constexpr double kMinNormalLengthSq = 1.0e-12;
inline constexpr double kSlopeEpsilon = 1.0e-5;
inline constexpr double kRiseAbsEpsilon = 1.0e-6;
inline constexpr double kSubstepDistRelEpsilon = 1.0e-6;
inline constexpr double kMinDirSq = 1.0e-12;
inline constexpr float kMaxWrappedYawF = 0x1.921fb4p+1f;
// PLACEHOLDER: pending PrimalPrey.exe parity — shell wander sampling attempt limit.
inline constexpr int kWanderSampleAttempts = 8;

inline float normalizeZeroF(float v) noexcept { return v == 0.0f ? 0.0f : v; }
inline double sanitizeFiniteD(double v) noexcept { return std::isfinite(v) ? v : 0.0; }

inline double sanitizeNonNegativeD(float v) noexcept {
    const double d = sanitizeFiniteD(static_cast<double>(v));
    return d > 0.0 ? d : 0.0;
}

inline double clampD(double v, double lo, double hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float safeNarrowF(double v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    constexpr double kMaxF = static_cast<double>((std::numeric_limits<float>::max)());
    if (v > kMaxF) return (std::numeric_limits<float>::max)();
    if (v < -kMaxF) return -(std::numeric_limits<float>::max)();
    return normalizeZeroF(static_cast<float>(v));
}

inline bool isNarrowableToFloat(double v) noexcept {
    constexpr double kMaxF = static_cast<double>((std::numeric_limits<float>::max)());
    return std::isfinite(v) && std::abs(v) <= kMaxF;
}

inline bool isFinitePoint(Point p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline Point sanitizePoint(Point p) noexcept {
    return Point{
        safeNarrowF(sanitizeFiniteD(static_cast<double>(p.x))),
        safeNarrowF(sanitizeFiniteD(static_cast<double>(p.y))),
        safeNarrowF(sanitizeFiniteD(static_cast<double>(p.z))),
    };
}

inline double wrapYawD(double yaw) noexcept {
    const double wrapped = std::remainder(sanitizeFiniteD(yaw), kTwoPi);
    return (!std::isfinite(wrapped) || wrapped == 0.0) ? 0.0 : wrapped;
}

inline float narrowYawF(double wrappedYaw) noexcept {
    const float f = normalizeZeroF(static_cast<float>(wrappedYaw));
    return f > kMaxWrappedYawF ? kMaxWrappedYawF : (f < -kMaxWrappedYawF ? -kMaxWrappedYawF : f);
}

inline double turnTowardsYawD(double currentYaw, double targetYaw, double maxDelta) noexcept {
    const double diff = wrapYawD(targetYaw - currentYaw);
    if (std::abs(diff) <= maxDelta) return wrapYawD(targetYaw);
    return wrapYawD(currentYaw + (diff > 0.0 ? maxDelta : -maxDelta));
}

inline double horizDistD(Point a, Point b) noexcept {
    return std::hypot(static_cast<double>(b.x) - static_cast<double>(a.x),
                      static_cast<double>(b.z) - static_cast<double>(a.z));
}

inline double dist3D(Point a, Point b) noexcept {
    const double dx = static_cast<double>(b.x) - static_cast<double>(a.x);
    const double dy = static_cast<double>(b.y) - static_cast<double>(a.y);
    const double dz = static_cast<double>(b.z) - static_cast<double>(a.z);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Deterministic SplitMix64 PRNG (portable across compilers/platforms).
inline std::uint64_t nextRngU64(std::uint64_t& state) noexcept {
    state += 0x9E3779B97F4A7C15ull;
    std::uint64_t z = state;
    z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31u);
}

inline double nextRngUnitD(std::uint64_t& state) noexcept {
    return static_cast<double>(nextRngU64(state) >> 11u) * (1.0 / 9007199254740992.0);
}

inline double sampleRangeD(std::uint64_t& state, float minVal, float maxVal) noexcept {
    const double lo = sanitizeNonNegativeD(minVal);
    const double hi = sanitizeNonNegativeD(maxVal);
    return hi <= lo ? lo : (lo + nextRngUnitD(state) * (hi - lo));
}

struct Thresholds { double calm, alert, threat; };

inline Thresholds resolveThresholds(const WildlifeSpeciesTuning& s) noexcept {
    const double alert = clampD(sanitizeFiniteD(s.alertThreshold), 0.0, 1.0);
    return Thresholds{
        clampD(sanitizeFiniteD(s.calmThreshold), 0.0, alert),
        alert,
        clampD(sanitizeFiniteD(s.threatThreshold), alert, 1.0),
    };
}

struct ReactionPolicy {
    bool canFlee = false;
    bool canCharge = false;
    double effChargeRange = 0.0;
    double lowHealthFleeFraction = 0.0;
    double cooldownScale = 1.0;
};

inline ReactionPolicy resolveReactionPolicy(const WildlifeSpeciesTuning& s,
                                            const WildlifeMissionTuning& m) noexcept {
    const double agg = clampD(sanitizeNonNegativeD(s.aggression) * sanitizeNonNegativeD(m.aggressionScale),
                              0.0, 1.0);
    const double aggThresh = clampD(sanitizeFiniteD(s.chargeAggressionThreshold), 0.0, 1.0);
    return ReactionPolicy{
        s.canFlee && m.allowFlee,
        s.canCharge && m.allowCharge && (agg >= aggThresh),
        sanitizeNonNegativeD(s.chargeTriggerRange),
        clampD(sanitizeFiniteD(s.lowHealthFleeFraction), 0.0, 1.0),
        sanitizeNonNegativeD(m.cooldownScale),
    };
}

inline double agentHealthFraction(const WildlifeAgent& agent) noexcept {
    const double maxHp = sanitizeNonNegativeD(agent.vitals.maxHealth);
    return maxHp <= 0.0 ? 0.0 : clampD(sanitizeNonNegativeD(agent.vitals.health) / maxHp, 0.0, 1.0);
}

struct GroundEval {
    GroundRejectReason reason = GroundRejectReason::None;
    float x = 0.0f;
    float z = 0.0f;
    float groundY = 0.0f;
};

template <typename Sampler>
inline GroundEval evaluateGround(double candX, double candZ, bool checkTransition,
                                 double curX, double curY, double curZ,
                                 const Sampler& sampler, const GroundWalkBounds& worldBounds,
                                 double cosMaxSlope, double tanMaxSlope, double maxWaterDepth) {
    GroundEval out{};
    if (!isNarrowableToFloat(candX) || !isNarrowableToFloat(candZ)) {
        out.reason = GroundRejectReason::OutOfBounds;
        return out;
    }
    const float xf = normalizeZeroF(static_cast<float>(candX));
    const float zf = normalizeZeroF(static_cast<float>(candZ));
    out.x = xf;
    out.z = zf;
    if (!isInsideGroundWalkBounds(xf, zf, worldBounds)) {
        out.reason = GroundRejectReason::OutOfBounds;
        return out;
    }

    const GroundSample sample = sampler(xf, zf);
    if (!sample.valid || !std::isfinite(sample.groundY) ||
        (sample.hasWater && !std::isfinite(sample.waterY))) {
        out.reason = GroundRejectReason::InvalidTerrain;
        return out;
    }
    if (sample.waterOnly) {
        out.reason = GroundRejectReason::Water;
        return out;
    }
    if (sample.hasWater) {
        const double depth = static_cast<double>(sample.waterY) - static_cast<double>(sample.groundY);
        if (!std::isfinite(depth) || depth > maxWaterDepth) {
            out.reason = GroundRejectReason::Water;
            return out;
        }
    }
    if (sample.hasNormal) {
        const double nx = static_cast<double>(sample.normal.x);
        const double ny = static_cast<double>(sample.normal.y);
        const double nz = static_cast<double>(sample.normal.z);
        const double lenSq = nx * nx + ny * ny + nz * nz;
        if (!std::isfinite(nx) || !std::isfinite(ny) || !std::isfinite(nz) ||
            !std::isfinite(lenSq) || lenSq <= kMinNormalLengthSq) {
            out.reason = GroundRejectReason::InvalidTerrain;
            return out;
        }
        const double unitNy = ny / std::sqrt(lenSq);
        if (!std::isfinite(unitNy) || unitNy <= 0.0 || (unitNy + kSlopeEpsilon) < cosMaxSlope) {
            out.reason = GroundRejectReason::SteepSlope;
            return out;
        }
    }
    if (checkTransition) {
        const double horiz = std::hypot(static_cast<double>(xf) - curX, static_cast<double>(zf) - curZ);
        if (std::isfinite(horiz) && horiz > 0.0) {
            const double dy = static_cast<double>(sample.groundY) - curY;
            const double maxRise = horiz * (tanMaxSlope + kSlopeEpsilon) + kRiseAbsEpsilon;
            if (!std::isfinite(dy)) {
                out.reason = GroundRejectReason::InvalidTerrain;
                return out;
            }
            if (std::abs(dy) > maxRise) {
                out.reason = GroundRejectReason::SteepSlope;
                return out;
            }
        }
    }

    out.reason = GroundRejectReason::None;
    out.groundY = normalizeZeroF(sample.groundY);
    return out;
}

struct MoveAttemptResult {
    bool moved = false;
    bool blocked = false;
    bool steered = false;
    GroundRejectReason rejectReason = GroundRejectReason::None;
    double movedDist = 0.0;
};

template <typename Sampler>
inline MoveAttemptResult advanceOnGround(WildlifeAgent& agent, double moveYaw, double totalDist,
                                         bool allowSteeringProbes, const Sampler& sampler,
                                         const WildlifeSpeciesTuning& species,
                                         const WildlifeMissionTuning& mission,
                                         double cosMaxSlope, double tanMaxSlope, double maxWaterDepth) {
    MoveAttemptResult out{};
    if (!std::isfinite(totalDist) || totalDist <= 0.0) return out;

    const double maxSubstepDist = sanitizeNonNegativeD(species.maxSubstepDistance);
    const std::uint32_t maxSubsteps = species.maxSubsteps > 0u ? species.maxSubsteps : 1u;
    std::uint32_t substeps = 1u;
    if (maxSubstepDist > 0.0) {
        const double allowed = maxSubstepDist * (1.0 + kSubstepDistRelEpsilon);
        if (totalDist > allowed) {
            const double needed = std::ceil(totalDist / allowed);
            if (!std::isfinite(needed) || needed >= static_cast<double>(maxSubsteps)) substeps = maxSubsteps;
            else if (needed > 1.0) substeps = static_cast<std::uint32_t>(needed);
        }
    }

    const double stepLen = totalDist / static_cast<double>(substeps);
    double curX = static_cast<double>(agent.position.x);
    double curY = static_cast<double>(agent.position.y);
    double curZ = static_cast<double>(agent.position.z);
    double activeYaw = moveYaw;

    // PLACEHOLDER: pending PrimalPrey.exe parity — shell obstacle-avoidance steering probe angles.
    static constexpr double kProbeOffsets[6] = {
        0.5235987756, -0.5235987756, 1.0471975512, -1.0471975512, 1.5707963268, -1.5707963268,
    };

    const bool isAirborneFlyer =
        (std::isfinite(species.flightHeight) && species.flightHeight > 0.1f &&
         agent.behavior != WildlifeBehaviorState::Asleep &&
         agent.behavior != WildlifeBehaviorState::Defeated);

    for (std::uint32_t i = 0u; i < substeps; ++i) {
        if (isAirborneFlyer) {
            const double nextX = curX + std::sin(activeYaw) * stepLen;
            const double nextZ = curZ + std::cos(activeYaw) * stepLen;
            const bool inBounds = !mission.worldBounds.enabled ||
                                  (nextX >= static_cast<double>(mission.worldBounds.minX) &&
                                   nextX <= static_cast<double>(mission.worldBounds.maxX) &&
                                   nextZ >= static_cast<double>(mission.worldBounds.minZ) &&
                                   nextZ <= static_cast<double>(mission.worldBounds.maxZ));
            if (inBounds) {
                curX = nextX;
                curZ = nextZ;
                out.movedDist += stepLen;
                if (stepLen > 0.0) out.moved = true;
                continue;
            }
            out.blocked = true;
            out.rejectReason = GroundRejectReason::OutOfBounds;
            break;
        }
        const GroundEval eval = evaluateGround(
            curX + std::sin(activeYaw) * stepLen, curZ + std::cos(activeYaw) * stepLen, true,
            curX, curY, curZ, sampler, mission.worldBounds, cosMaxSlope, tanMaxSlope, maxWaterDepth);
        if (eval.reason == GroundRejectReason::None) {
            const double movedThis = std::hypot(static_cast<double>(eval.x) - curX,
                                                static_cast<double>(eval.z) - curZ);
            curX = static_cast<double>(eval.x);
            curY = static_cast<double>(eval.groundY);
            curZ = static_cast<double>(eval.z);
            out.movedDist += movedThis;
            if (movedThis > 0.0) out.moved = true;
            continue;
        }

        if (out.rejectReason == GroundRejectReason::None) out.rejectReason = eval.reason;

        bool foundProbe = false;
        if (allowSteeringProbes) {
            for (double offset : kProbeOffsets) {
                const double probeYaw = wrapYawD(activeYaw + offset);
                const GroundEval pe = evaluateGround(
                    curX + std::sin(probeYaw) * stepLen, curZ + std::cos(probeYaw) * stepLen, true,
                    curX, curY, curZ, sampler, mission.worldBounds, cosMaxSlope, tanMaxSlope, maxWaterDepth);
                if (pe.reason == GroundRejectReason::None) {
                    const double movedThis = std::hypot(static_cast<double>(pe.x) - curX,
                                                        static_cast<double>(pe.z) - curZ);
                    curX = static_cast<double>(pe.x);
                    curY = static_cast<double>(pe.groundY);
                    curZ = static_cast<double>(pe.z);
                    activeYaw = probeYaw;
                    out.movedDist += movedThis;
                    if (movedThis > 0.0) out.moved = true;
                    out.steered = true;
                    foundProbe = true;
                    break;
                }
            }
        }
        if (!foundProbe) {
            out.blocked = true;
            break;
        }
    }

    agent.position = Point{safeNarrowF(curX), safeNarrowF(curY), safeNarrowF(curZ)};
    if (out.steered) agent.yaw = narrowYawF(activeYaw);
    return out;
}

template <typename Sampler>
inline bool tryPickWanderWaypoint(WildlifeAgent& agent, const WildlifeSpeciesTuning& species,
                                  const WildlifeMissionTuning& mission, const Sampler& sampler,
                                  double cosMaxSlope, double tanMaxSlope, double maxWaterDepth) {
    const bool isFlyer = (std::isfinite(species.flightHeight) && species.flightHeight > 0.1f);
    const double baseRadius = sanitizeNonNegativeD(species.wanderRadius);
    const double radius = isFlyer ? (baseRadius < 120.0 ? 120.0 : baseRadius) : baseRadius;
    const double arrival = sanitizeNonNegativeD(species.waypointArrivalRadius);
    if (radius <= arrival || sanitizeNonNegativeD(species.wanderSpeed) <= 0.0) return false;

    const double minR = isFlyer ? (radius * 0.45) : (arrival < radius ? arrival : 0.0);
    const double homeX = sanitizeFiniteD(agent.homePosition.x);
    const double homeZ = sanitizeFiniteD(agent.homePosition.z);

    if (isFlyer) {
        // Airborne flyers soar over terrain, lakes, and hills alike without ground-slope rejection,
        // picking broad territory waypoints across the map that keep them gliding continuously.
        for (int attempt = 0; attempt < kWanderSampleAttempts; ++attempt) {
            const double angle = (nextRngUnitD(agent.rngState) * kTwoPi) - kPi;
            const double r = minR + std::sqrt(nextRngUnitD(agent.rngState)) * (radius - minR);
            const double cx = homeX + std::sin(angle) * r;
            const double cz = homeZ + std::cos(angle) * r;
            if (mission.worldBounds.enabled) {
                const double margin = 12.0;
                if (cx < static_cast<double>(mission.worldBounds.minX) + margin ||
                    cx > static_cast<double>(mission.worldBounds.maxX) - margin ||
                    cz < static_cast<double>(mission.worldBounds.minZ) + margin ||
                    cz > static_cast<double>(mission.worldBounds.maxZ) - margin) {
                    continue;
                }
            }
            const GroundSample gs = sampler(safeNarrowF(cx), safeNarrowF(cz));
            const float gy = (gs.valid && std::isfinite(gs.groundY)) ? gs.groundY : agent.homePosition.y;
            const Point cand{safeNarrowF(cx), safeNarrowF(static_cast<double>(gy) + static_cast<double>(species.flightHeight)), safeNarrowF(cz)};
            if (horizDistD(agent.position, cand) > (arrival > 18.0 ? arrival : 18.0)) {
                agent.waypoint = cand;
                return true;
            }
        }
        return false;
    }

    for (int attempt = 0; attempt < kWanderSampleAttempts; ++attempt) {
        const double angle = (nextRngUnitD(agent.rngState) * kTwoPi) - kPi;
        const double r = minR + std::sqrt(nextRngUnitD(agent.rngState)) * (radius - minR);
        const GroundEval eval = evaluateGround(
            homeX + std::sin(angle) * r, homeZ + std::cos(angle) * r, false,
            0.0, 0.0, 0.0, sampler, mission.worldBounds, cosMaxSlope, tanMaxSlope, maxWaterDepth);
        if (eval.reason == GroundRejectReason::None) {
            const Point cand{eval.x, eval.groundY, eval.z};
            if (horizDistD(agent.position, cand) > arrival) {
                agent.waypoint = cand;
                return true;
            }
        }
    }
    return false;
}

inline void enterState(WildlifeAgent& agent, WildlifeBehaviorState nextState,
                       double durationSeconds = 0.0) noexcept {
    const std::int32_t targetAnimState = static_cast<std::int32_t>(nextState);
    if (canTransitionDinosaurAnim(agent.animStateId, targetAnimState,
                                  agent.animBlocked, agent.currentAnimPlaying,
                                  agent.currentAnimLooping, agent.targetAnimFlags)) {
        agent.animStateId = targetAnimState;
    }
    agent.behavior = nextState;
    agent.stateElapsedSeconds = 0.0f;
    agent.stateDurationSeconds = safeNarrowF(durationSeconds > 0.0 ? durationSeconds : 0.0);
    if (nextState == WildlifeBehaviorState::Charge) agent.chargeOrigin = agent.position;
}

inline void enterIdle(WildlifeAgent& agent, const WildlifeSpeciesTuning& species) noexcept {
    enterState(agent, WildlifeBehaviorState::Idle,
               sampleRangeD(agent.rngState, species.idleMinSeconds, species.idleMaxSeconds));
}

inline bool tryEscalateThreat(WildlifeAgent& agent, const WildlifeSpeciesTuning& species,
                              const WildlifeMissionTuning& mission, bool allowAlertFallback,
                              bool fromPain = false,
                              WildlifeGunKind gunKind = WildlifeGunKind::None) noexcept {
    const ReactionPolicy policy = resolveReactionPolicy(species, mission);
    const double hpFrac = agentHealthFraction(agent);
    const double threatDist =
        agent.hasLastStimulus ? horizDistD(agent.position, agent.lastStimulusPosition) : 0.0;
    bool prefersCharge = policy.canCharge && (hpFrac > policy.lowHealthFleeFraction) &&
                         (!agent.hasLastStimulus || threatDist <= policy.effChargeRange);
    // Derived from Dinosaurs.sss FearPain / AngerPain and weapon-specific Fear* / Anger* modifiers:
    // bias between charging (anger > fear) and fleeing (fear > anger).
    double fearBias = fromPain ? sanitizeNonNegativeD(species.fearPain) : 0.0;
    double angerBias = fromPain ? sanitizeNonNegativeD(species.angerPain) : 0.0;
    if (gunKind != WildlifeGunKind::None) {
        const WildlifeWeaponEmotionMods gunMods = resolveWildlifeWeaponEmotion(species, gunKind);
        fearBias += sanitizeNonNegativeD(gunMods.fear);
        angerBias += sanitizeNonNegativeD(gunMods.anger);
    }
    if (fearBias > 0.0 || angerBias > 0.0) {
        if (fearBias > angerBias && policy.canFlee) {
            prefersCharge = false;
        } else if (angerBias > fearBias && policy.canCharge && (hpFrac > policy.lowHealthFleeFraction) &&
                   (!agent.hasLastStimulus || threatDist <= policy.effChargeRange)) {
            prefersCharge = true;
        }
    }

    if (prefersCharge) {
        if (agent.chargeCooldownSeconds <= 0.0f) {
            enterState(agent, WildlifeBehaviorState::Charge,
                       sanitizeNonNegativeD(species.chargeMaxDurationSeconds));
            return true;
        }
        if (allowAlertFallback && agent.behavior != WildlifeBehaviorState::Alert) {
            enterState(agent, WildlifeBehaviorState::Alert, 0.0);
            return true;
        }
        return false;
    }
    if (policy.canFlee && agent.fleeCooldownSeconds <= 0.0f) {
        enterState(agent, WildlifeBehaviorState::Flee, sanitizeNonNegativeD(species.fleeMaxDurationSeconds));
        return true;
    }
    if (allowAlertFallback && agent.behavior != WildlifeBehaviorState::Alert) {
        enterState(agent, WildlifeBehaviorState::Alert, 0.0);
        return true;
    }
    return false;
}

} // namespace wildlife
} // namespace detail

inline bool isWildlifeIncapacitated(const WildlifeAgent& agent) noexcept {
    return agent.vitals.status != ActorVitalStatus::Awake ||
           agent.behavior == WildlifeBehaviorState::Asleep ||
           agent.behavior == WildlifeBehaviorState::Defeated;
}

// PrimalPrey.exe SDinosaur movement/turn constants:
//   - SDinosaur::vtable[37] (0x0044D838, vt=0x005C1EA4):
//       0x0044D880..0x0044D897: scale = getActorScale() * [this+0x2f4]
//       0x0044D89D: state == 2 -> [dinoData+0x28] (walkSpeed)
//       0x0044D8BA: state == 4 -> [dinoData+0x24] (runSpeed)
//       0x0044D8D7: state == 6 -> [dinoData+0x24] (runSpeed)
//       0x0044D901: fcomp [0x5c1638] (f32 = 0.1f) -> fallback to walkSpeed when moveWeight > 0.1f
//   - SDinosaur::vtable[45] (0x0044F73A, vt=0x005C1EA4):
//       0x0044F810..0x0044F844: fadd/fsub [0x5c1674] (f32 = 5.0f) per-tick turn/lean step clamp
//   - SDinosaur::vtable[38] (0x0044DB44, vt=0x005C1EA4):
//       getMaxSpeed() = getActorScale() * [this+0x2f4] * [dinoData+0x24]
//   - SDinosaur::vtable[34] (0x0044927A, vt=0x005C1EA4):
//       species integer IDs stored at [this+0x1c4]
//   - SDinosaur::vtable[42] (0x0044F08A, vt=0x005C1EA4):
//       timed vocal/call emitter: dtMs = (int)(dt * 1000.0f),
//       scales emitted call by randRange(0.8, 1.2) * actorScale * baseScale,
//       resets interval to minMs + rand01 * (maxMs - minMs), deactivates when durationMs <= 0.
inline constexpr float kDinosaurMinActiveMoveScale = 0.1f;
inline constexpr float kDinosaurMaxTurnStepDeg = 5.0f;
inline constexpr float kDinosaurMsPerSecond = 1000.0f;
inline constexpr double kDinosaurCallPitchScaleMin = 0.8;
inline constexpr double kDinosaurCallPitchScaleMax = 1.2;
inline constexpr std::uint32_t kDinosaurStateWalk = 2u;
inline constexpr std::uint32_t kDinosaurStateRun = 4u;
inline constexpr std::uint32_t kDinosaurStateFlee = 6u;
inline constexpr std::uint32_t kDinosaurExeIdFallback = 0u;
inline constexpr std::uint32_t kDinosaurExeIdGastonia = 2u;       // 0x005F2800
inline constexpr std::uint32_t kDinosaurExeIdUtahraptor = 3u;     // 0x005F280C
inline constexpr std::uint32_t kDinosaurExeIdStyracosaurus = 4u;  // 0x005F2818
inline constexpr std::uint32_t kDinosaurExeIdIguanodon = 5u;      // 0x005F2828
inline constexpr std::uint32_t kDinosaurExeIdTroodon = 6u;        // 0x005F2834
inline constexpr std::uint32_t kDinosaurExeIdTriceratops = 7u;    // 0x005F283C
inline constexpr std::uint32_t kDinosaurExeIdQuetzalcoatlus = 8u; // 0x005F2848
inline constexpr std::uint32_t kDinosaurExeIdLambeosaurus = 9u;   // 0x005F2858
inline constexpr std::uint32_t kDinosaurExeIdTRex = 10u;          // 0x005F2868

// Matches SDinosaur::vtable[34] (0x0044932F..0x004494AC, vt=0x005C1EA4) substring dispatch.
inline constexpr std::uint32_t resolveDinosaurExeSpeciesId(std::string_view name) noexcept {
    if (name.find("Gastonia") != std::string_view::npos) return kDinosaurExeIdGastonia;
    if (name.find("Utahraptor") != std::string_view::npos) return kDinosaurExeIdUtahraptor;
    if (name.find("Styracosaurus") != std::string_view::npos) return kDinosaurExeIdStyracosaurus;
    if (name.find("Iguanodon") != std::string_view::npos) return kDinosaurExeIdIguanodon;
    if (name.find("Troodon") != std::string_view::npos) return kDinosaurExeIdTroodon;
    if (name.find("Triceratops") != std::string_view::npos) return kDinosaurExeIdTriceratops;
    if (name.find("Quetzalcoatlus") != std::string_view::npos) return kDinosaurExeIdQuetzalcoatlus;
    if (name.find("Lambeosaurus") != std::string_view::npos) return kDinosaurExeIdLambeosaurus;
    if (name.find("TRex") != std::string_view::npos) return kDinosaurExeIdTRex;
    return kDinosaurExeIdFallback;
}

// Matches SDinosaur::vtable[38] (0x0044DB44): returns runSpeed * scaleFactor (0 when invalid).
inline float resolveDinosaurMaxSpeed(const WildlifeSpeciesTuning& species,
                                     float scaleFactor = 1.0f) noexcept {
    if (!std::isfinite(scaleFactor) || scaleFactor <= 0.0f) {
        return 0.0f;
    }
    const float runSpeed = species.chargeSpeed > 0.0f ? species.chargeSpeed : species.fleeSpeed;
    if (!std::isfinite(runSpeed) || runSpeed <= 0.0f) {
        return 0.0f;
    }
    return computeDinosaurRunSpeed(true, runSpeed, scaleFactor, 1.0f);
}

// Matches SDinosaur::vtable[42] (0x0044F08A) blood-drop / periodic timer update.
// Note: disassembly shows [this+0x328] active, [this+0x32c] nextMs, [this+0x330] remainingMs,
// [this+0x334] BloodSize, [this+0x338] MinBloodDropRate (ms), [this+0x33c] MaxBloodDropRate (ms),
// and health-fraction scaling at 0x0044F168..0x0044F186. Symbol name retained for caller compatibility.
inline DinosaurCallStepResult stepDinosaurCallTimer(DinosaurCallTimerState& state,
                                                    float dtSeconds,
                                                    float actorScale,
                                                    double rand01Pitch,
                                                    double rand01Interval) noexcept {
    DinosaurCallStepResult out{};
    if (!state.active || !std::isfinite(dtSeconds)) {
        return out;
    }
    const std::int32_t dtMs = static_cast<std::int32_t>(dtSeconds * kDinosaurMsPerSecond);
    state.nextCallMs -= dtMs;
    state.remainingMs -= dtMs;
    if (state.nextCallMs <= 0) {
        const double p = std::isfinite(rand01Pitch)
                             ? (rand01Pitch < 0.0 ? 0.0 : (rand01Pitch > 1.0 ? 1.0 : rand01Pitch))
                             : 0.5;
        const double pitchScale =
            kDinosaurCallPitchScaleMin + (kDinosaurCallPitchScaleMax - kDinosaurCallPitchScaleMin) * p;
        const double safeScale = (std::isfinite(actorScale) && actorScale > 0.0f)
                                     ? static_cast<double>(actorScale)
                                     : 0.0;
        const double safeBase = std::isfinite(state.baseCallScale)
                                    ? static_cast<double>(state.baseCallScale)
                                    : 0.0;
        out.emittedCall = true;
        out.callScale = static_cast<float>(safeScale * safeBase * pitchScale);

        const double ri = std::isfinite(rand01Interval)
                              ? (rand01Interval < 0.0 ? 0.0 : (rand01Interval > 1.0 ? 1.0 : rand01Interval))
                              : 0.0;
        const float span = static_cast<float>(state.maxIntervalMs - state.minIntervalMs);
        state.nextCallMs = state.minIntervalMs + static_cast<std::int32_t>(ri * static_cast<double>(span));
    }
    if (state.remainingMs <= 0) {
        state.active = false;
        out.deactivated = true;
    }
    return out;
}

// Activates a dinosaur's blood-drop timer from Dinosaurs.sss-derived WildlifeSpeciesTuning.
// Returns false when bloodSize <= 0 or no valid duration/rate range is configured.
inline bool activateBloodDropTimer(DinosaurBloodDropState& state,
                                   const WildlifeSpeciesTuning& species,
                                   double rand01Duration = 0.5) noexcept {
    if (!(std::isfinite(species.bloodSize) && species.bloodSize > 0.0f)) {
        state = DinosaurBloodDropState{};
        return false;
    }
    const std::int32_t minTime = (species.minBloodDropTimeMs > 0) ? species.minBloodDropTimeMs : 0;
    const std::int32_t maxTime = (species.maxBloodDropTimeMs > minTime) ? species.maxBloodDropTimeMs : minTime;
    if (maxTime <= 0) {
        state = DinosaurBloodDropState{};
        return false;
    }
    const std::int32_t minRate = (species.minBloodDropRateMs > 0) ? species.minBloodDropRateMs : 0;
    const std::int32_t maxRate = (species.maxBloodDropRateMs > minRate) ? species.maxBloodDropRateMs : minRate;
    const double t = std::isfinite(rand01Duration)
                         ? (rand01Duration < 0.0 ? 0.0 : (rand01Duration > 1.0 ? 1.0 : rand01Duration))
                         : 0.5;
    state.active = true;
    state.bloodSize = species.bloodSize;
    state.minRateMs = minRate;
    state.maxRateMs = maxRate;
    state.nextDropMs = 0; // Immediate first drop on next step, matching 0x0044F0FE (<= 0).
    state.remainingMs = minTime + static_cast<std::int32_t>(t * static_cast<double>(maxTime - minTime));
    return true;
}

// Matches SDinosaur::vtable[42] (0x0044F08A, vt=0x005C1EA4) blood-drop timer update:
//   - dtMs = int32(dtSeconds * 1000.0f) (0x0044F0AD..0x0044F0BB)
//   - nextDropMs -= dtMs; remainingMs -= dtMs (0x0044F0D1..0x0044F0F5)
//   - when nextDropMs <= 0:
//       dropScale = actorScale * bloodSize * lerp(0.8, 1.2, rand01Scale) (0x0044F10E..0x0044F13E)
//       nextDropMs = minRateMs + int32(healthFrac01 * float(maxRateMs - minRateMs)) (0x0044F153..0x0044F186)
//   - when remainingMs <= 0: active = false (0x0044F18F..0x0044F19B)
inline DinosaurBloodDropStepResult stepDinosaurBloodDropTimer(DinosaurBloodDropState& state,
                                                              float dtSeconds,
                                                              float actorScale,
                                                              double rand01Scale,
                                                              double healthFrac01) noexcept {
    DinosaurBloodDropStepResult out{};
    if (!state.active || !std::isfinite(dtSeconds)) {
        return out;
    }
    const std::int32_t dtMs = static_cast<std::int32_t>(dtSeconds * kDinosaurMsPerSecond);
    state.nextDropMs -= dtMs;
    state.remainingMs -= dtMs;
    if (state.nextDropMs <= 0) {
        const double p = std::isfinite(rand01Scale)
                             ? (rand01Scale < 0.0 ? 0.0 : (rand01Scale > 1.0 ? 1.0 : rand01Scale))
                             : 0.5;
        const double sizeJitter =
            kDinosaurCallPitchScaleMin + (kDinosaurCallPitchScaleMax - kDinosaurCallPitchScaleMin) * p;
        const double safeScale = (std::isfinite(actorScale) && actorScale > 0.0f)
                                     ? static_cast<double>(actorScale)
                                     : 0.0;
        const double safeBase = std::isfinite(state.bloodSize) && state.bloodSize > 0.0f
                                    ? static_cast<double>(state.bloodSize)
                                    : 0.0;
        out.emittedDrop = true;
        out.dropScale = static_cast<float>(safeScale * safeBase * sizeJitter);

        const double hf = std::isfinite(healthFrac01)
                              ? (healthFrac01 < 0.0 ? 0.0 : (healthFrac01 > 1.0 ? 1.0 : healthFrac01))
                              : 0.0;
        const float span = static_cast<float>(state.maxRateMs - state.minRateMs);
        state.nextDropMs = state.minRateMs + static_cast<std::int32_t>(hf * static_cast<double>(span));
    }
    if (state.remainingMs <= 0) {
        state.active = false;
        out.deactivated = true;
    }
    return out;
}

// Blood-drop decal spawn helper 0x004500F7..0x00450244 (_local_disasm/helium_extra3.txt,
// _local_disasm/helium_extra14.txt, _local_disasm/helium_extra15.txt):
//   - adds rand_range(-1.0, +1.0) jitter (callee 0x0042C8E0) to X and Y (world horizontal X/Z).
//   - when arg0 == 0.0f (0x00450183..0x004501BD), computes
//     u = rand_range(0.5, 1.0) (0x418e90); scale = u * u * 2.0 + 1.0 (range [1.5, 3.0], f64[0x5C0EE0] = 1.0).
//   - loops 3 times (0x004501D7: cmp [ebp-0x10], 3), walking X/Z by rand_range(-1.0, +1.0)
//     and calling 0x0046DF34("Markings-Blood--24-0", x, z, y, scale, 0, 1, 0).
//   - 0x0046DF34 caps shared world decals per cell at 60 (0x0046DFA2: mov [ebp-0x28], 0x3c),
//     evicting the oldest matching decal entry.
inline constexpr double kBloodDropFallbackRandMin = 0.5;     // 0x0045019A: 0x3FE0000000000000
inline constexpr double kBloodDropFallbackRandMax = 1.0;     // 0x00450193: 0x3FF0000000000000
inline constexpr double kBloodDropFallbackScaleOffset = 1.0; // 0x004501B4: f64[0x5C0EE0]
inline constexpr float kBloodDropJitterRange = 1.0f;         // 0x00450133 / 0x0045015A: double 1.0
inline constexpr std::uint32_t kBloodDropDecalCountPerSpawn = 3u; // 0x004501D7: cmp [ebp-0x10], 3
static_assert(std::tuple_size_v<decltype(WildlifeStepResult::bloodDropWalkJitterX)> ==
                  kBloodDropDecalCountPerSpawn,
              "WildlifeStepResult::bloodDropWalkJitterX size must match kBloodDropDecalCountPerSpawn");
static_assert(std::tuple_size_v<decltype(WildlifeStepResult::bloodDropWalkJitterZ)> ==
                  kBloodDropDecalCountPerSpawn,
              "WildlifeStepResult::bloodDropWalkJitterZ size must match kBloodDropDecalCountPerSpawn");
inline constexpr std::size_t kOriginalDecalCellCap = 60u;    // 0x0046DFA2: mov [ebp-0x28], 0x3c

// Mirrors 0x00450183..0x004501BD: preserves non-zero positive scale passed by
// SDinosaur::vtable[42] (0x0044F08A..0x0044F148), or computes u*u*2.0 + 1.0 in [1.5, 3.0]
// when requestedScale == 0.0f.
inline float computeBloodDropSpawnScale(float requestedScale, double rand01Fallback) noexcept {
    if (std::isfinite(requestedScale) && requestedScale != 0.0f) {
        return requestedScale;
    }
    const double p = std::isfinite(rand01Fallback)
                         ? (rand01Fallback < 0.0 ? 0.0 : (rand01Fallback > 1.0 ? 1.0 : rand01Fallback))
                         : 0.5;
    const double u = kBloodDropFallbackRandMin +
                     (kBloodDropFallbackRandMax - kBloodDropFallbackRandMin) * p;
    return static_cast<float>(u * u * 2.0 + kBloodDropFallbackScaleOffset);
}

// Verified against original binary 0x0042C8E0..0x0042C906 (_local_disasm/helium_extra14.txt):
//   fld qword ptr [ebp+8]; fchs; call 0x418e90  -> symmetric rand_range(-range, +range).
// Matches 0x00450133..0x0045016C calling 0x0042C8E0(1.0) for each horizontal axis;
// SDEDinoBait (0x00441B95..0x00441BC9) also calls 0x0042C8E0(2.0) to scatter bait around the player.
inline float computeBloodDropJitterOffset(double rand01,
                                          float range = kBloodDropJitterRange) noexcept {
    if (!std::isfinite(range) || range <= 0.0f) {
        return 0.0f;
    }
    const double p = std::isfinite(rand01)
                         ? (rand01 < 0.0 ? 0.0 : (rand01 > 1.0 ? 1.0 : rand01))
                         : 0.5;
    return static_cast<float>((2.0 * p - 1.0) * static_cast<double>(range));
}

inline double wildlifeShrinkSpeedFactor(const ActorVitalState& vitals) noexcept {
    return (std::isfinite(vitals.shrinkScale) && vitals.shrinkScale > 0.0f)
               ? static_cast<double>(vitals.shrinkScale)
               : 1.0;
}

// Mirrors SDinosaur stun-delay speed multiplier (0x0044D9B5..0x0044DA20):
// returns 1.0 when no StunDelayTime countdown is active; otherwise returns
// computeDinosaurStunDelaySpeedScale(sleepPendingSeconds, sleepDelaySeconds) in [0.2, 1.0].
inline double wildlifeStunDelaySpeedFactor(const ActorVitalState& vitals) noexcept {
    if (vitals.status != ActorVitalStatus::Awake ||
        !(std::isfinite(vitals.sleepPendingSeconds) && vitals.sleepPendingSeconds > 0.0f)) {
        return 1.0;
    }
    return static_cast<double>(
        computeDinosaurStunDelaySpeedScale(vitals.sleepPendingSeconds, vitals.sleepDelaySeconds));
}

// Mirrors SDinosaur::vtable[37] foam slowdown multiplier (0x0044DA38..0x0044DA95):
// returns 1.0 when unfoamed, disabled, or invalid; otherwise 0.75 * (rem / max) + 0.25.
inline double wildlifeFoamSpeedFactor(const ActorVitalState& vitals) noexcept {
    if (vitals.status != ActorVitalStatus::Awake) {
        return 1.0;
    }
    if (vitals.useDiscreteFoamHits) {
        const float maxFoam = vitals.foamThreshold;
        const float remFoam = static_cast<float>(vitals.foamHitsRemaining);
        return static_cast<double>(computeDinosaurFoamSpeedScale(remFoam, maxFoam));
    }
    if (!(std::isfinite(vitals.foamThreshold) && vitals.foamThreshold > 0.0f) ||
        !(std::isfinite(vitals.foamMeter) && vitals.foamMeter > 0.0f)) {
        return 1.0;
    }
    const float remFoam = vitals.foamThreshold - vitals.foamMeter;
    return static_cast<double>(computeDinosaurFoamSpeedScale(remFoam, vitals.foamThreshold));
}

// Mirrors SDinosaur::vtable[37] tranq slowdown multiplier (0x0044DA98..0x0044DADC):
// returns 1.0 when untranq'd or invalid; otherwise 0.4 * (rem / max) + 0.6.
inline double wildlifeTranqSpeedFactor(const ActorVitalState& vitals) noexcept {
    if (vitals.status != ActorVitalStatus::Awake ||
        !(std::isfinite(vitals.sleepThreshold) && vitals.sleepThreshold > 0.0f) ||
        !(std::isfinite(vitals.sleepMeter) && vitals.sleepMeter > 0.0f)) {
        return 1.0;
    }
    const float remTranq = vitals.sleepThreshold - vitals.sleepMeter;
    return static_cast<double>(computeDinosaurTranqSpeedScale(remTranq, vitals.sleepThreshold));
}

inline float resolveDinosaurExeSpeed(const WildlifeSpeciesTuning& species,
                                     std::uint32_t exeState,
                                     float scaleFactor = 1.0f,
                                     float moveWeight = 0.0f,
                                     bool incapacitated = false) noexcept {
    if (!std::isfinite(scaleFactor) || scaleFactor <= 0.0f) {
        return 0.0f;
    }
    const float walkSpeed = (std::isfinite(species.wanderSpeed) && species.wanderSpeed > 0.0f)
                                ? species.wanderSpeed
                                : 0.0f;
    const float rawRun = species.chargeSpeed > 0.0f ? species.chargeSpeed : species.fleeSpeed;
    const float runSpeed = (std::isfinite(rawRun) && rawRun > 0.0f) ? rawRun : 0.0f;
    const float safeWeight = std::isfinite(moveWeight) ? moveWeight : 0.0f;
    const float base = computeDinosaurMoveSpeedBase(
        true, static_cast<std::int32_t>(exeState), walkSpeed, runSpeed, safeWeight, incapacitated);
    if (!std::isfinite(base) || base <= 0.0f) {
        return 0.0f;
    }
    return static_cast<float>(static_cast<double>(base) * static_cast<double>(scaleFactor));
}

inline float clampDinosaurTurnStepDeg(float currentDeg, float targetDeg) noexcept {
    if (!std::isfinite(currentDeg) || !std::isfinite(targetDeg)) {
        return 0.0f;
    }
    if (currentDeg + kDinosaurMaxTurnStepDeg < targetDeg) {
        return currentDeg + kDinosaurMaxTurnStepDeg;
    }
    if (currentDeg - kDinosaurMaxTurnStepDeg >= targetDeg) {
        return currentDeg - kDinosaurMaxTurnStepDeg;
    }
    return currentDeg;
}

inline Bounds wildlifeWorldBounds(const WildlifeAgent& agent,
                                  const WildlifeSpeciesTuning& species) noexcept {
    namespace dw = detail::wildlife;
    const double shrink = wildlifeShrinkSpeedFactor(agent.vitals);
    const Point scaledHalf{
        dw::safeNarrowF(dw::sanitizeNonNegativeD(species.halfExtents.x) * shrink),
        dw::safeNarrowF(dw::sanitizeNonNegativeD(species.halfExtents.y) * shrink),
        dw::safeNarrowF(dw::sanitizeNonNegativeD(species.halfExtents.z) * shrink),
    };
    const Point center{
        dw::safeNarrowF(dw::sanitizeFiniteD(agent.position.x)),
        dw::safeNarrowF(dw::sanitizeFiniteD(agent.position.y) + dw::sanitizeNonNegativeD(scaledHalf.y)),
        dw::safeNarrowF(dw::sanitizeFiniteD(agent.position.z)),
    };
    return makeCenterHalfExtentsBounds(center, scaledHalf);
}

inline ShotActorTarget makeWildlifeShotTarget(const WildlifeAgent& agent,
                                              const WildlifeSpeciesTuning& species,
                                              bool includeDefeated = false) noexcept {
    ShotActorTarget t{};
    t.id = agent.id;
    t.bounds = wildlifeWorldBounds(agent, species);
    t.velocity = detail::wildlife::sanitizePoint(agent.velocity);
    t.active = includeDefeated || (agent.vitals.status != ActorVitalStatus::Defeated);
    return t;
}

inline WildlifeAgent makeWildlifeAgent(ActorId id, Point position, float yawRadians, std::uint64_t rngSeed,
                                       const WildlifeSpeciesTuning& species = WildlifeSpeciesTuning{},
                                       const WildlifeMissionTuning& mission = WildlifeMissionTuning{}) noexcept {
    namespace dw = detail::wildlife;
    WildlifeAgent agent{};
    agent.id = id;
    agent.speciesId = species.speciesId;
    agent.position = dw::sanitizePoint(position);
    agent.homePosition = agent.position;
    agent.waypoint = agent.position;
    agent.chargeOrigin = agent.position;
    agent.yaw = dw::narrowYawF(dw::wrapYawD(yawRadians));
    agent.rngState = rngSeed;

    agent.vitals.maxHealth =
        dw::safeNarrowF(dw::sanitizeNonNegativeD(species.maxHealth) * dw::sanitizeNonNegativeD(mission.healthScale));
    agent.vitals.health = agent.vitals.maxHealth;
    agent.vitals.sleepThreshold =
        dw::safeNarrowF(dw::sanitizeNonNegativeD(species.sleepThreshold) *
                        dw::sanitizeNonNegativeD(mission.sleepThresholdScale));
    agent.vitals.sleepMeter = 0.0f;
    agent.vitals.sleepDecayPerSecond = dw::safeNarrowF(dw::sanitizeNonNegativeD(species.sleepDecayPerSecond));
    agent.vitals.sleepDurationSeconds = dw::safeNarrowF(dw::sanitizeNonNegativeD(species.sleepDurationSeconds));
    agent.vitals.permanentSleep = species.permanentSleep;
    agent.vitals.sleepDelaySeconds = dw::safeNarrowF(dw::sanitizeNonNegativeD(species.sleepDelaySeconds));
    agent.vitals.sleepPendingSeconds = 0.0f;
    agent.vitals.sleepPendingDose = 0.0f;
    agent.vitals.tranqAbsorptionRatePerSec =
        dw::safeNarrowF(dw::sanitizeNonNegativeD(species.tranqAbsorptionRatePerSec));
    agent.vitals.tranqScaleDivisor =
        (std::isfinite(species.tranqScaleDivisor) && species.tranqScaleDivisor > 0.0f)
            ? species.tranqScaleDivisor
            : 1.0f;
    // SDinosaur::vtable[27] DmgType 3 (0x0044BD74..0x0044BDE0) arms [+0x3ac] with StunDelayTime ([+0x3a8], default 1000ms at 0x00448CEA).
    const double specStunDelay = dw::sanitizeNonNegativeD(species.sleepDelaySeconds);
    agent.vitals.stunDurationSeconds =
        (specStunDelay > 0.0) ? dw::safeNarrowF(specStunDelay)
                              : (static_cast<float>(kDinosaurDefaultStunDelayMs) / 1000.0f);
    agent.vitals.foamThreshold = dw::safeNarrowF(dw::sanitizeNonNegativeD(species.foamThreshold));
    agent.vitals.shrinkPct = dw::safeNarrowF(dw::sanitizeNonNegativeD(species.shrinkPct));
    agent.vitals.immuneToDamage = species.immuneToDamage;
    agent.vitals.immuneToSleep = species.immuneToSleep;
    agent.vitals.status = ActorVitalStatus::Awake;
    normalizeActorVitalState(agent.vitals);

    if (agent.vitals.status == ActorVitalStatus::Defeated) {
        agent.behavior = WildlifeBehaviorState::Defeated;
    } else {
        dw::enterIdle(agent, species);
    }
    return agent;
}

template <typename Sampler>
inline GroundRejectReason placeWildlifeAgent(WildlifeAgent& agent, const WildlifeSpeciesTuning& species,
                                             const WildlifeMissionTuning& mission, const Sampler& sampler) {
    namespace dw = detail::wildlife;
    normalizeActorVitalState(agent.vitals);
    agent.yaw = dw::narrowYawF(dw::wrapYawD(agent.yaw));
    agent.velocity = Point{0.0f, 0.0f, 0.0f};

    if (!std::isfinite(agent.position.x) || !std::isfinite(agent.position.z)) {
        agent.position = dw::sanitizePoint(agent.position);
        agent.grounded = false;
        return GroundRejectReason::OutOfBounds;
    }

    const double maxSlope = dw::clampD(dw::sanitizeFiniteD(species.maxSlopeRadians), 0.0, dw::kHardMaxSlopeRadians);
    const dw::GroundEval eval = dw::evaluateGround(
        static_cast<double>(agent.position.x), static_cast<double>(agent.position.z), false,
        0.0, 0.0, 0.0, sampler, mission.worldBounds,
        std::cos(maxSlope), std::tan(maxSlope), dw::sanitizeNonNegativeD(species.maxWaterDepth));
    if (eval.reason != GroundRejectReason::None) {
        agent.grounded = false;
        return eval.reason;
    }

    const Point prevPos = agent.position;
    agent.position = Point{eval.x, eval.groundY, eval.z};
    if (!agent.grounded && agent.homePosition.x == prevPos.x && agent.homePosition.z == prevPos.z) {
        agent.homePosition = agent.position;
    }
    agent.grounded = true;

    if (agent.vitals.status == ActorVitalStatus::Defeated) agent.behavior = WildlifeBehaviorState::Defeated;
    else if (agent.vitals.status == ActorVitalStatus::Asleep) agent.behavior = WildlifeBehaviorState::Asleep;
    return GroundRejectReason::None;
}

enum class WildlifeHitZone : std::uint8_t { NonKillZone = 0, KillZone = 1, Head = 2 };

inline const char* wildlifeHitZoneLabel(WildlifeHitZone z) noexcept {
    switch (z) {
        case WildlifeHitZone::Head: return "head";
        case WildlifeHitZone::KillZone: return "kill_zone";
        case WildlifeHitZone::NonKillZone: return "non_kill_zone";
    }
    return "non_kill_zone";
}

// Classifies a shot hit point against the dinosaur's world AABB (aligned to model bounds and yaw):
//   Head         - upper, forward portion of the body (front ~30% along facing, top ~45%)
//   KillZone     - upper torso / chest vitals
//   NonKillZone  - legs, tail and lower body
inline WildlifeHitZone classifyWildlifeHitZone(const WildlifeAgent& agent,
                                               const WildlifeSpeciesTuning& species,
                                               Point hitPoint) noexcept {
    const Bounds b = wildlifeWorldBounds(agent, species);
    const double minY = b.min.y, maxY = b.max.y;
    const double h = maxY - minY;
    const double heightFrac = h > 1.0e-4 ? (static_cast<double>(hitPoint.y) - minY) / h : 0.5;
    const double fx = std::sin(static_cast<double>(agent.yaw));
    const double fz = std::cos(static_cast<double>(agent.yaw));
    const double cx = 0.5 * (static_cast<double>(b.min.x) + static_cast<double>(b.max.x));
    const double cz = 0.5 * (static_cast<double>(b.min.z) + static_cast<double>(b.max.z));
    const double halfLen = std::max(0.5 * std::fabs(static_cast<double>(b.max.x) - static_cast<double>(b.min.x)) * std::fabs(fx) +
                                    0.5 * std::fabs(static_cast<double>(b.max.z) - static_cast<double>(b.min.z)) * std::fabs(fz), 1.0e-3);
    const double along = ((static_cast<double>(hitPoint.x) - cx) * fx + (static_cast<double>(hitPoint.z) - cz) * fz) / halfLen;
    if (heightFrac >= 0.55 && along >= 0.40) {
        return WildlifeHitZone::Head;
    }
    if (heightFrac >= 0.40 && along >= -0.35 && along < 0.40) {
        return WildlifeHitZone::KillZone;
    }
    if (heightFrac >= 0.55 && along > -0.35) {
        return WildlifeHitZone::KillZone;
    }
    return WildlifeHitZone::NonKillZone;
}

// Applies the Projectiles.sss zone damage range for the hit zone to a copy of the payload.
// Original exe (SDinosaur::vtable[27] 0x0044BA08..0x0044BA14) applies the head damage roll scaled
// by the hit part's DamageScale; retail Projectiles.sss leaves DmgKZ/DmgNonKZ at 0, so when a zone
// range is zero the head roll uses the material UV region (default 1.0 at 0x0044B933).
inline ShotPayload wildlifePayloadForHitZone(const ShotPayload& payload,
                                             const FieldWeaponConfig& weapon,
                                             WildlifeHitZone zone,
                                             float roll01 = 0.5f,
                                             float materialScale = kDefaultDamageScale) noexcept {
    if (!weapon.hasZoneDamage) {
        return payload;
    }
    auto lerp = [&](float lo, float hi) {
        const float u = std::isfinite(roll01) ? std::clamp(roll01, 0.0f, 1.0f) : 0.5f;
        return lo + (hi - lo) * u;
    };
    const float head = lerp(weapon.dmgHeadMin, weapon.dmgHeadMax);
    float amount = head;
    switch (zone) {
        case WildlifeHitZone::Head:
            amount = head;
            break;
        case WildlifeHitZone::KillZone:
            amount = weapon.dmgKzMax > 0.0f ? lerp(weapon.dmgKzMin, weapon.dmgKzMax) : head;
            break;
        case WildlifeHitZone::NonKillZone:
            amount = weapon.dmgNonKzMax > 0.0f ? lerp(weapon.dmgNonKzMin, weapon.dmgNonKzMax) : head;
            break;
    }
    ShotPayload out = payload;
    // Health applies the scale in applyShotPayload. Shrink divides the scaled
    // amount by the same material scale (0x44BF87..9F). The type 3/4 paths
    // at 0x44BD74..44BE79 do not consume the scaled amount.
    out.damageScale *= materialScale;
    switch (out.mode) {
        case ShotEffectMode::Sleep: out.sleepDose = amount * materialScale; break;
        case ShotEffectMode::Stun: out.stunDose = amount; break;
        case ShotEffectMode::Foam: out.foamDose = amount; break;
        case ShotEffectMode::Shrink: out.shrinkDose = amount * materialScale; break;
        default: out.healthDamage = amount; break;
    }
    return out;
}

inline WildlifeShotImpact applyWildlifeShot(WildlifeAgent& agent, const ShotPayload& payload,
                                            const WildlifeSpeciesTuning& species,
                                            const WildlifeMissionTuning& mission = WildlifeMissionTuning{},
                                            Point sourcePosition = Point{0.0f, 0.0f, 0.0f},
                                            bool hasSourcePosition = false,
                                            WildlifeGunKind gunKind = WildlifeGunKind::None) noexcept {
    namespace dw = detail::wildlife;
    WildlifeShotImpact out{};
    out.previousBehavior = agent.behavior;
    ShotPayload scaledPayload = payload;
    const float speciesScale = (std::isfinite(species.defaultDamageScale) && species.defaultDamageScale >= 0.0f)
                                   ? species.defaultDamageScale
                                   : kDefaultDamageScale;
    const float payloadScale = (std::isfinite(payload.damageScale) && payload.damageScale >= 0.0f)
                                   ? payload.damageScale
                                   : kDefaultDamageScale;
    scaledPayload.damageScale = payloadScale * speciesScale;
    out.vital = applyShotPayload(agent.vitals, scaledPayload);

    // Populate verified SDinosaur::vtable[27] (0x0044BA54..0x0044BF50) outputs.
    out.hitVfxScale = computeDinosaurHitVfxScale(agent.vitals.shrinkScale);
    out.remainingHealthRatio =
        normalizeDinosaurRemainingRatio(agent.vitals.health, agent.vitals.maxHealth);
    out.remainingTranqRatio = normalizeDinosaurRemainingRatio(
        agent.vitals.sleepThreshold - agent.vitals.sleepMeter, agent.vitals.sleepThreshold);
    out.triggersKnockback = (out.vital.damageApplied >= kDinosaurMinKnockbackDamage);

    if (agent.vitals.status == ActorVitalStatus::Defeated) {
        agent.behavior = WildlifeBehaviorState::Defeated;
        agent.velocity = Point{0.0f, 0.0f, 0.0f};
        agent.awareness = 0.0f;
        agent.stateElapsedSeconds = 0.0f;
        agent.stateDurationSeconds = 0.0f;
        out.incapacitated = true;
    } else if (agent.vitals.status == ActorVitalStatus::Asleep) {
        agent.behavior = WildlifeBehaviorState::Asleep;
        agent.velocity = Point{0.0f, 0.0f, 0.0f};
        agent.stateElapsedSeconds = 0.0f;
        agent.stateDurationSeconds = 0.0f;
        out.incapacitated = true;
    } else {
        if (out.vital.damageApplied > 0.0f &&
            agent.vitals.status == ActorVitalStatus::Awake &&
            activateBloodDropTimer(agent.bloodDropTimer, species, dw::nextRngUnitD(agent.rngState))) {
            out.bloodDropActivated = true;
        }
        const bool wasIncap = (out.previousBehavior == WildlifeBehaviorState::Asleep ||
                               out.previousBehavior == WildlifeBehaviorState::Defeated);
        if (out.vital.wokeFromDamage || (out.vital.affected && species.provokeOnHit)) {
            out.provoked = true;
            agent.awareness = 1.0f;
            if (hasSourcePosition && dw::isFinitePoint(sourcePosition)) {
                agent.lastStimulusPosition = dw::sanitizePoint(sourcePosition);
                agent.hasLastStimulus = true;
            }
            agent.fleeCooldownSeconds = 0.0f;
            const bool isFlyerHit = (std::isfinite(species.flightHeight) && species.flightHeight > 0.1f);
            const bool keepFlyerDive = isFlyerHit && species.prefersChargeOnAnger &&
                                       agent.behavior == WildlifeBehaviorState::Charge &&
                                       dw::agentHealthFraction(agent) > species.lowHealthFleeFraction;
            if (!keepFlyerDive) {
                if (!dw::tryEscalateThreat(agent, species, mission, true, true, gunKind)) {
                    dw::enterState(agent, WildlifeBehaviorState::Alert, 0.0);
                }
            }
        } else if (wasIncap) {
            dw::enterIdle(agent, species);
        }
    }

    out.newBehavior = agent.behavior;
    out.behaviorChanged = (out.newBehavior != out.previousBehavior);
    return out;
}

// PLACEHOLDER: pending PrimalPrey.exe parity — shell perception (sight/hearing/impulse), awareness decay, and behavior FSM rules.
template <typename Sampler, typename SightChecker = WildlifeAlwaysClearSight>
inline WildlifeStepResult stepWildlifeAgent(WildlifeAgent& agent, const WildlifePlayerStimulus& stimulus,
                                            float dtSeconds, const WildlifeSpeciesTuning& species,
                                            const WildlifeMissionTuning& mission, const Sampler& sampler,
                                            const SightChecker& sightChecker = SightChecker{}) {
    namespace dw = detail::wildlife;
    WildlifeStepResult result{};
    result.previousBehavior = agent.behavior;
    result.terrainPitchDeg = agent.pitchDeg;

    const double maxDt = dw::sanitizeNonNegativeD(mission.maxDtSeconds);
    const double rawDt = dw::sanitizeNonNegativeD(dtSeconds);
    const double dt = (maxDt > 0.0 && rawDt > maxDt) ? maxDt : rawDt;
    result.clampedDtSeconds = dw::safeNarrowF(dt);

    // Optional SDinosaur::vtable[24] (0x0044A9A7..0x0044AB2F) 10 Hz update gate.
    if (mission.enableDinosaurTickGate) {
        if (agent.animStateId >= 0) {
            agent.tickGate.stateCode = static_cast<std::uint32_t>(agent.animStateId);
        }
        result.tickGate = stepDinosaurTickGate(agent.tickGate, result.clampedDtSeconds, mission.nowTickMs);
        if (!result.tickGate.shouldTick) {
            result.tickGated = true;
            result.newBehavior = agent.behavior;
            return result;
        }
    }

    agent.yaw = dw::narrowYawF(dw::wrapYawD(agent.yaw));
    agent.awareness = dw::safeNarrowF(dw::clampD(dw::sanitizeFiniteD(agent.awareness), 0.0, 1.0));
    agent.chargeCooldownSeconds = dw::safeNarrowF(dw::sanitizeNonNegativeD(agent.chargeCooldownSeconds));
    agent.fleeCooldownSeconds = dw::safeNarrowF(dw::sanitizeNonNegativeD(agent.fleeCooldownSeconds));

    // 1. Vital state step and incapacitation enforcement.
    const ActorVitalStatus preVitalStatus = agent.vitals.status;
    const bool wokeFromSleep = stepActorVitalState(agent.vitals, result.clampedDtSeconds);
    result.wokeFromSleep = wokeFromSleep;
    result.fellAsleep = (preVitalStatus == ActorVitalStatus::Awake &&
                         agent.vitals.status == ActorVitalStatus::Asleep);
    result.becameDefeated = (preVitalStatus != ActorVitalStatus::Defeated &&
                             agent.vitals.status == ActorVitalStatus::Defeated);
    if (dt > 0.0) {
        const double nextChargeCd = static_cast<double>(agent.chargeCooldownSeconds) - dt;
        const double nextFleeCd = static_cast<double>(agent.fleeCooldownSeconds) - dt;
        agent.chargeCooldownSeconds = dw::safeNarrowF(nextChargeCd > 0.0 ? nextChargeCd : 0.0);
        agent.fleeCooldownSeconds = dw::safeNarrowF(nextFleeCd > 0.0 ? nextFleeCd : 0.0);
    }

    auto applyDownedFallAndSlope = [&]() {
        const bool isFlyerSpecies = (std::isfinite(species.flightHeight) && species.flightHeight > 0.1f);
        const GroundSample gs = sampler(agent.position.x, agent.position.z);
        if (isFlyerSpecies && gs.valid && std::isfinite(gs.groundY)) {
            const double groundY = static_cast<double>(gs.groundY);
            const double curY = static_cast<double>(agent.position.y);
            const double fallStep = 18.0 * dt;
            const double nextY = (curY - fallStep > groundY) ? (curY - fallStep) : groundY;
            agent.position.y = dw::safeNarrowF(nextY);
            agent.grounded = (nextY <= groundY + 0.05);
        } else if (!isFlyerSpecies && gs.valid && std::isfinite(gs.groundY)) {
            agent.position.y = gs.groundY;
            agent.grounded = true;
        }
        if (agent.grounded) {
            const float halfLen = (std::isfinite(species.halfExtents.z) && species.halfExtents.z > 0.5f)
                                      ? species.halfExtents.z
                                      : 0.5f;
            const float halfWid = (std::isfinite(species.halfExtents.x) && species.halfExtents.x > 0.35f)
                                      ? species.halfExtents.x
                                      : 0.35f;
            const double sinY = std::sin(static_cast<double>(agent.yaw));
            const double cosY = std::cos(static_cast<double>(agent.yaw));
            const double fx = sinY * static_cast<double>(halfLen);
            const double fz = cosY * static_cast<double>(halfLen);
            const double rx = cosY * static_cast<double>(halfWid);
            const double rz = -sinY * static_cast<double>(halfWid);
            const GroundSample fwd = sampler(
                dw::safeNarrowF(static_cast<double>(agent.position.x) + fx),
                dw::safeNarrowF(static_cast<double>(agent.position.z) + fz));
            const GroundSample back = sampler(
                dw::safeNarrowF(static_cast<double>(agent.position.x) - fx),
                dw::safeNarrowF(static_cast<double>(agent.position.z) - fz));
            const GroundSample rightS = sampler(
                dw::safeNarrowF(static_cast<double>(agent.position.x) + rx),
                dw::safeNarrowF(static_cast<double>(agent.position.z) + rz));
            const GroundSample leftS = sampler(
                dw::safeNarrowF(static_cast<double>(agent.position.x) - rx),
                dw::safeNarrowF(static_cast<double>(agent.position.z) - rz));
            constexpr double kRadToDeg = 57.29577951308232;
            const float basePitch = std::isfinite(agent.pitchBaseOffsetDeg) ? agent.pitchBaseOffsetDeg : 0.0f;
            float targetPitch = basePitch;
            float targetRoll = 0.0f;
            if (fwd.valid && back.valid && std::isfinite(fwd.groundY) && std::isfinite(back.groundY)) {
                const double rise = static_cast<double>(fwd.groundY) - static_cast<double>(back.groundY);
                const float slopePitch = static_cast<float>(dw::clampD(
                    std::atan2(rise, 2.0 * static_cast<double>(halfLen)) * kRadToDeg, -38.0, 38.0));
                targetPitch = basePitch + slopePitch;
            }
            if (rightS.valid && leftS.valid && std::isfinite(rightS.groundY) && std::isfinite(leftS.groundY)) {
                const double rRise = static_cast<double>(rightS.groundY) - static_cast<double>(leftS.groundY);
                targetRoll = static_cast<float>(dw::clampD(
                    std::atan2(rRise, 2.0 * static_cast<double>(halfWid)) * kRadToDeg, -35.0, 35.0));
            }
            const float blend = static_cast<float>(dw::clampD(dt * 8.0, 0.0, 1.0));
            agent.pitchDeg = agent.pitchDeg + (targetPitch - agent.pitchDeg) * blend;
            agent.rollDeg = agent.rollDeg + (targetRoll - agent.rollDeg) * blend;
        }
        result.terrainPitchDeg = agent.pitchDeg;
        result.terrainRollDeg = agent.rollDeg;
    };

    if (agent.vitals.status == ActorVitalStatus::Defeated) {
        agent.behavior = WildlifeBehaviorState::Defeated;
        agent.velocity = Point{0.0f, 0.0f, 0.0f};
        agent.awareness = 0.0f;
        applyDownedFallAndSlope();
        result.newBehavior = agent.behavior;
        result.stateChanged = (result.newBehavior != result.previousBehavior);
        return result;
    }
    if (agent.vitals.status == ActorVitalStatus::Asleep) {
        agent.behavior = WildlifeBehaviorState::Asleep;
        agent.velocity = Point{0.0f, 0.0f, 0.0f};
        if (result.fellAsleep) {
            agent.stateElapsedSeconds = 0.0f;
            agent.stateDurationSeconds = 0.0f;
        } else {
            agent.stateElapsedSeconds = dw::safeNarrowF(dw::sanitizeNonNegativeD(agent.stateElapsedSeconds) + dt);
        }
        applyDownedFallAndSlope();
        result.newBehavior = agent.behavior;
        result.stateChanged = (result.newBehavior != result.previousBehavior);
        return result;
    }

    if (agent.vitals.foamed || agent.vitals.stunRemainingSeconds > 0.0f) {
        agent.velocity = Point{0.0f, 0.0f, 0.0f};
        agent.stateElapsedSeconds = dw::safeNarrowF(dw::sanitizeNonNegativeD(agent.stateElapsedSeconds) + dt);
        result.newBehavior = agent.behavior;
        result.stateChanged = (result.newBehavior != result.previousBehavior);
        return result;
    }

    const dw::Thresholds thresh = dw::resolveThresholds(species);
    if (wokeFromSleep || agent.behavior == WildlifeBehaviorState::Asleep ||
        agent.behavior == WildlifeBehaviorState::Defeated) {
        const double wakeAw = dw::clampD(dw::sanitizeFiniteD(species.wakeAlertAwareness), 0.0, 1.0);
        agent.awareness = dw::safeNarrowF(wakeAw);
        if (wakeAw >= thresh.alert) dw::enterState(agent, WildlifeBehaviorState::Alert, 0.0);
        else dw::enterIdle(agent, species);
    }

    // 2. Grounding validation.
    const bool pursuing = (agent.behavior == WildlifeBehaviorState::Charge);
    const double baseMaxSlope = dw::clampD(dw::sanitizeFiniteD(species.maxSlopeRadians), 0.0, dw::kHardMaxSlopeRadians);
    const double maxSlope = pursuing ? (std::max)(baseMaxSlope, 1.05) : baseMaxSlope;
    const double cosMaxSlope = std::cos(maxSlope);
    const double tanMaxSlope = std::tan(maxSlope);
    const double maxWaterDepth = dw::sanitizeNonNegativeD(species.maxWaterDepth);

    auto advanceBloodDrops = [&]() {
        // 5.52. Blood-drop timer (SDinosaur::vtable[42], 0x0044F08A) independent of call audio cues
        // and terrain walkability.
        if (agent.bloodDropTimer.active &&
            agent.behavior != WildlifeBehaviorState::Asleep &&
            agent.behavior != WildlifeBehaviorState::Defeated) {
            const double scaleRand = dw::nextRngUnitD(agent.rngState);
            const double healthFrac =
                (std::isfinite(agent.vitals.maxHealth) && agent.vitals.maxHealth > 0.0f)
                    ? static_cast<double>(agent.vitals.health / agent.vitals.maxHealth)
                    : 0.0;
            const float actorScale = static_cast<float>(wildlifeShrinkSpeedFactor(agent.vitals));
            const DinosaurBloodDropStepResult bloodRes = stepDinosaurBloodDropTimer(
                agent.bloodDropTimer, static_cast<float>(dt), actorScale, scaleRand, healthFrac);
            result.emittedBloodDrop = bloodRes.emittedDrop;
            result.bloodDropDeactivated = bloodRes.deactivated;
            if (bloodRes.emittedDrop) {
                // Mirror 0x004500F7..0x00450244: initial horizontal jitter, zero-scale fallback,
                // and 3-drop X/Z rand_range(-1.0, +1.0) random walk.
                const double jitterRandX = dw::nextRngUnitD(agent.rngState);
                const double jitterRandZ = dw::nextRngUnitD(agent.rngState);
                result.bloodDropJitterX = computeBloodDropJitterOffset(jitterRandX);
                result.bloodDropJitterZ = computeBloodDropJitterOffset(jitterRandZ);
                if (bloodRes.dropScale == 0.0f) {
                    const double fallbackRand = dw::nextRngUnitD(agent.rngState);
                    result.bloodDropScale = computeBloodDropSpawnScale(0.0f, fallbackRand);
                } else {
                    result.bloodDropScale = bloodRes.dropScale;
                }
                float walkX = result.bloodDropJitterX;
                float walkZ = result.bloodDropJitterZ;
                for (std::uint32_t d = 0u; d < kBloodDropDecalCountPerSpawn; ++d) {
                    walkX += computeBloodDropJitterOffset(dw::nextRngUnitD(agent.rngState));
                    walkZ += computeBloodDropJitterOffset(dw::nextRngUnitD(agent.rngState));
                    result.bloodDropWalkJitterX[d] = walkX;
                    result.bloodDropWalkJitterZ[d] = walkZ;
                }
            }
        }
    };

    const bool isAliveFlyer = (std::isfinite(species.flightHeight) && species.flightHeight > 0.1f);
    if ((!isAliveFlyer && !agent.grounded) || !dw::isFinitePoint(agent.position)) {
        const GroundRejectReason groundErr = placeWildlifeAgent(agent, species, mission, sampler);
        if (groundErr != GroundRejectReason::None) {
            agent.velocity = Point{0.0f, 0.0f, 0.0f};
            result.blocked = true;
            result.rejectReason = groundErr;
            advanceBloodDrops();
            result.newBehavior = agent.behavior;
            result.stateChanged = (result.newBehavior != result.previousBehavior);
            return result;
        }
    }

    // 3. Player visibility, continuous noise, wind-carried scent, and transient loud impulse perception.
    double sightSignal = 0.0;
    double noiseSignal = 0.0;
    double scentSignal = 0.0;
    double impulseSignal = 0.0;
    Point perceivedPos = agent.lastStimulusPosition;
    bool perceivedAny = false;

    const Point agentEye{
        agent.position.x,
        dw::safeNarrowF(static_cast<double>(agent.position.y) + dw::sanitizeNonNegativeD(species.eyeHeight)),
        agent.position.z,
    };
    const double hearBase =
        dw::sanitizeNonNegativeD(species.hearingRange) * dw::sanitizeNonNegativeD(mission.hearingRangeScale) *
        dw::sanitizeNonNegativeD(mission.noiseScale);

    if (stimulus.present && dw::isFinitePoint(stimulus.position)) {
        const double distPlayer = dw::dist3D(agentEye, stimulus.position);
        const double effSightRange =
            dw::sanitizeNonNegativeD(species.sightRange) * dw::sanitizeNonNegativeD(mission.sightRangeScale) *
            dw::sanitizeNonNegativeD(stimulus.visibility) * dw::sanitizeNonNegativeD(mission.visibilityScale);
        const double halfFov = 0.5 * dw::clampD(dw::sanitizeFiniteD(species.sightFovRadians), 0.0, dw::kTwoPi);
        if (effSightRange > 0.0 && distPlayer < effSightRange && !stimulus.lineOfSightBlocked) {
            const double dx = static_cast<double>(stimulus.position.x) - static_cast<double>(agent.position.x);
            const double dz = static_cast<double>(stimulus.position.z) - static_cast<double>(agent.position.z);
            const double hLenSq = dx * dx + dz * dz;
            bool inFov = true;
            if (hLenSq > dw::kMinDirSq && halfFov < dw::kPi) {
                const double yawD = static_cast<double>(agent.yaw);
                const double cosAngle = (dx * std::sin(yawD) + dz * std::cos(yawD)) / std::sqrt(hLenSq);
                inFov = (cosAngle >= std::cos(halfFov));
            }
            if (inFov && sightChecker(agentEye, stimulus.position)) {
                sightSignal = 1.0 - (distPlayer / effSightRange);
                result.sawPlayer = true;
                perceivedPos = stimulus.position;
                perceivedAny = true;
            }
        }

        const double effHearRange = hearBase * dw::sanitizeNonNegativeD(stimulus.noiseLevel);
        if (effHearRange > 0.0 && distPlayer < effHearRange) {
            noiseSignal = 1.0 - (distPlayer / effHearRange);
            result.heardPlayer = true;
            if (!result.sawPlayer) perceivedPos = stimulus.position;
            perceivedAny = true;
        }

        // Downwind scent detection (windDirection points in the direction wind blows TOWARD).
        // Zero windDirection disables wind-carried scent so calm/unconfigured missions do not
        // detect players globally from Dinosaurs.sss MaxScentRange (~450m).
        const double windBase =
            dw::sanitizeNonNegativeD(species.scentRange) *
            dw::sanitizeNonNegativeD(mission.scentRangeScale) *
            dw::sanitizeNonNegativeD(stimulus.scentLevel) *
            dw::sanitizeNonNegativeD(mission.windStrength);
        const double wx = dw::sanitizeFiniteD(static_cast<double>(mission.windDirection.x));
        const double wz = dw::sanitizeFiniteD(static_cast<double>(mission.windDirection.z));
        const double windLen = std::hypot(wx, wz);
        if (windBase > 0.0 && windLen > 1.0e-6) {
            const double fromPlayerX = static_cast<double>(agent.position.x) - static_cast<double>(stimulus.position.x);
            const double fromPlayerZ = static_cast<double>(agent.position.z) - static_cast<double>(stimulus.position.z);
            const double toDinoLen = std::hypot(fromPlayerX, fromPlayerZ);
            if (toDinoLen > 1.0e-6) {
                const double alignment = ((wx / windLen) * fromPlayerX + (wz / windLen) * fromPlayerZ) / toDinoLen;
                if (alignment > 0.0) {
                    const double effScentRange = windBase * alignment;
                    if (distPlayer < effScentRange) {
                        scentSignal = 1.0 - (distPlayer / effScentRange);
                        result.smelledPlayer = true;
                        if (!result.sawPlayer && !result.heardPlayer) perceivedPos = stimulus.position;
                        perceivedAny = true;
                    }
                }
            }
        }
    }

    if (stimulus.emittedLoudImpulse && dw::isFinitePoint(stimulus.impulsePosition)) {
        const double effImpRange = hearBase * dw::sanitizeNonNegativeD(stimulus.impulseNoise);
        const double distImp = dw::dist3D(agentEye, stimulus.impulsePosition);
        if (effImpRange > 0.0 && distImp < effImpRange) {
            impulseSignal = 1.0 - (distImp / effImpRange);
            result.heardImpulse = true;
            if (!result.sawPlayer) perceivedPos = stimulus.impulsePosition;
            perceivedAny = true;
        }
    }

    result.sightSignal = dw::safeNarrowF(sightSignal);
    result.noiseSignal = dw::safeNarrowF(noiseSignal > impulseSignal ? noiseSignal : impulseSignal);
    result.scentSignal = dw::safeNarrowF(scentSignal);

    double awarenessD = static_cast<double>(agent.awareness);
    const double gainScale = dw::sanitizeNonNegativeD(mission.awarenessGainScale);
    if (impulseSignal > 0.0) {
        awarenessD += impulseSignal * dw::sanitizeNonNegativeD(species.impulseAwarenessGain) * gainScale;
    }
    if (perceivedAny) {
        agent.lastStimulusPosition = dw::sanitizePoint(perceivedPos);
        agent.hasLastStimulus = true;
        const double rate = (sightSignal * dw::sanitizeNonNegativeD(species.sightAwarenessRate) +
                             noiseSignal * dw::sanitizeNonNegativeD(species.hearingAwarenessRate) +
                             scentSignal * dw::sanitizeNonNegativeD(species.scentAwarenessRate)) *
                            gainScale;
        awarenessD += rate * dt;
    } else if (dt > 0.0) {
        awarenessD -= dw::sanitizeNonNegativeD(species.awarenessDecayPerSecond) *
                      dw::sanitizeNonNegativeD(mission.awarenessDecayScale) * dt;
    }
    awarenessD = dw::clampD(awarenessD, 0.0, 1.0);
    agent.awareness = dw::safeNarrowF(awarenessD);

    // 4. Behavior state machine.
    agent.stateElapsedSeconds = dw::safeNarrowF(dw::sanitizeNonNegativeD(agent.stateElapsedSeconds) + dt);
    const Point startPos = agent.position;
    const float stunDelayScale = static_cast<float>(wildlifeStunDelaySpeedFactor(agent.vitals));
    const float foamScale = static_cast<float>(wildlifeFoamSpeedFactor(agent.vitals));
    const float tranqScale = static_cast<float>(wildlifeTranqSpeedFactor(agent.vitals));
    result.stunDelaySpeedScale = stunDelayScale;
    result.foamSpeedScale = foamScale;
    result.tranqSpeedScale = tranqScale;
    const double speedScale =
        dw::sanitizeNonNegativeD(mission.speedScale) *
        wildlifeShrinkSpeedFactor(agent.vitals) *
        static_cast<double>(stunDelayScale) *
        static_cast<double>(foamScale) *
        static_cast<double>(tranqScale);
    const dw::ReactionPolicy policy = dw::resolveReactionPolicy(species, mission);
    const double arrivalRadius = dw::sanitizeNonNegativeD(species.waypointArrivalRadius);

    auto steerAndMove = [&](Point target, double speed, float turnRate,
                            bool away, bool clampToTarget) -> dw::MoveAttemptResult {
        const double sign = away ? -1.0 : 1.0;
        const double dx = (static_cast<double>(target.x) - static_cast<double>(agent.position.x)) * sign;
        const double dz = (static_cast<double>(target.z) - static_cast<double>(agent.position.z)) * sign;
        const double hDist = std::hypot(dx, dz);
        const double desiredYaw = hDist > 1.0e-6 ? std::atan2(dx, dz) : static_cast<double>(agent.yaw);
        double effTurnRate = dw::sanitizeNonNegativeD(turnRate);
        if (isAliveFlyer) {
            // Soaring flyers bank smoothly into turns; diving Quetzalcoatlus turns crisply head-on toward target.
            const double minFlyTurn = (agent.behavior == WildlifeBehaviorState::Charge) ? 3.80 : 1.15;
            if (effTurnRate < minFlyTurn) effTurnRate = minFlyTurn;
        }
        const double nextYaw = dw::turnTowardsYawD(static_cast<double>(agent.yaw), desiredYaw,
                                                   effTurnRate * dt);
        agent.yaw = dw::narrowYawF(nextYaw);

        const double yawErr = std::abs(dw::wrapYawD(desiredYaw - nextYaw));
        // Airborne flyers maintain forward airspeed while banking; ground predators pivot tightly.
        const double minAlign = isAliveFlyer ? 0.65 : (clampToTarget ? 0.0 : 0.04);
        const double align = (yawErr >= dw::kHalfPi)
                                 ? minAlign
                                 : (yawErr > 1.0e-4 ? (std::cos(yawErr) > minAlign ? std::cos(yawErr) : minAlign) : 1.0);
        double dist = speed * dt * align;
        if (!isAliveFlyer && clampToTarget && dist > hDist) dist = hDist;
        return dw::advanceOnGround(agent, nextYaw, dist, true, sampler, species, mission,
                                   cosMaxSlope, tanMaxSlope, maxWaterDepth);
    };

    switch (agent.behavior) {
        case WildlifeBehaviorState::Idle: {
            if (awarenessD >= thresh.threat && agent.hasLastStimulus) {
                dw::tryEscalateThreat(agent, species, mission, true, false,
                                      result.heardImpulse ? stimulus.impulseGunKind : WildlifeGunKind::None);
            } else if (awarenessD >= thresh.alert && !isAliveFlyer) {
                dw::enterState(agent, WildlifeBehaviorState::Alert, 0.0);
            } else if (isAliveFlyer) {
                // Airborne flyers never hover motionless in Idle; immediately soar to a territory waypoint.
                if (dw::tryPickWanderWaypoint(agent, species, mission, sampler,
                                              cosMaxSlope, tanMaxSlope, maxWaterDepth)) {
                    dw::enterState(agent, WildlifeBehaviorState::Wander, 18.0);
                } else {
                    const dw::MoveAttemptResult mv = dw::advanceOnGround(
                        agent, static_cast<double>(agent.yaw) + 0.35 * dt,
                        dw::sanitizeNonNegativeD(species.wanderSpeed) * speedScale * dt,
                        false, sampler, species, mission, cosMaxSlope, tanMaxSlope, maxWaterDepth);
                    result.moved = mv.moved;
                    result.horizontalDistance = dw::safeNarrowF(mv.movedDist);
                }
            } else {
                if (agent.stateDurationSeconds <= 0.0f && dw::sanitizeNonNegativeD(species.idleMaxSeconds) > 0.0) {
                    agent.stateDurationSeconds = dw::safeNarrowF(
                        dw::sampleRangeD(agent.rngState, species.idleMinSeconds, species.idleMaxSeconds));
                }
                if (agent.stateElapsedSeconds >= agent.stateDurationSeconds) {
                    if (dw::tryPickWanderWaypoint(agent, species, mission, sampler,
                                                  cosMaxSlope, tanMaxSlope, maxWaterDepth)) {
                        dw::enterState(agent, WildlifeBehaviorState::Wander,
                                       dw::sampleRangeD(agent.rngState, species.wanderMinSeconds,
                                                        species.wanderMaxSeconds));
                    } else {
                        dw::enterIdle(agent, species);
                    }
                }
            }
            break;
        }

        case WildlifeBehaviorState::Wander: {
            if (awarenessD >= thresh.threat && agent.hasLastStimulus) {
                dw::tryEscalateThreat(agent, species, mission, true, false,
                                      result.heardImpulse ? stimulus.impulseGunKind : WildlifeGunKind::None);
            } else if (awarenessD >= thresh.alert) {
                dw::enterState(agent, WildlifeBehaviorState::Alert, 0.0);
            } else {
                const dw::MoveAttemptResult mv = steerAndMove(
                    agent.waypoint, dw::sanitizeNonNegativeD(species.wanderSpeed) * speedScale,
                    species.wanderTurnRate, false, true);
                result.moved = mv.moved;
                result.blocked = mv.blocked;
                result.steeredAroundObstacle = mv.steered;
                result.rejectReason = mv.rejectReason;
                result.horizontalDistance = dw::safeNarrowF(mv.movedDist);

                const bool expired = (agent.stateDurationSeconds > 0.0f &&
                                      agent.stateElapsedSeconds >= agent.stateDurationSeconds);
                if (dw::horizDistD(agent.position, agent.waypoint) <= arrivalRadius || expired || mv.blocked) {
                    dw::enterIdle(agent, species);
                }
            }
            break;
        }

        case WildlifeBehaviorState::Alert: {
            if (isAliveFlyer) {
                // Airborne flyers circle overhead while Alert instead of freezing in mid-air.
                const Point orbitCenter = agent.hasLastStimulus ? agent.lastStimulusPosition : agent.homePosition;
                const double toAng = std::atan2(
                    static_cast<double>(agent.position.x) - static_cast<double>(orbitCenter.x),
                    static_cast<double>(agent.position.z) - static_cast<double>(orbitCenter.z));
                const double orbitAng = toAng + 0.55;
                const Point orbitPt{
                    dw::safeNarrowF(static_cast<double>(orbitCenter.x) + std::sin(orbitAng) * 34.0),
                    agent.position.y,
                    dw::safeNarrowF(static_cast<double>(orbitCenter.z) + std::cos(orbitAng) * 34.0)};
                const dw::MoveAttemptResult mv = steerAndMove(
                    orbitPt, dw::sanitizeNonNegativeD(species.wanderSpeed) * speedScale,
                    species.wanderTurnRate, false, false);
                result.moved = mv.moved;
                result.horizontalDistance = dw::safeNarrowF(mv.movedDist);
            } else if (agent.hasLastStimulus) {
                const double dx = static_cast<double>(agent.lastStimulusPosition.x) -
                                  static_cast<double>(agent.position.x);
                const double dz = static_cast<double>(agent.lastStimulusPosition.z) -
                                  static_cast<double>(agent.position.z);
                if (dx * dx + dz * dz > dw::kMinDirSq) {
                    agent.yaw = dw::narrowYawF(dw::turnTowardsYawD(
                        static_cast<double>(agent.yaw), std::atan2(dx, dz),
                        dw::sanitizeNonNegativeD(species.alertTurnRate) * dt));
                }
            }
            if (awarenessD >= thresh.threat && agent.hasLastStimulus) {
                dw::tryEscalateThreat(agent, species, mission, false, false,
                                      result.heardImpulse ? stimulus.impulseGunKind : WildlifeGunKind::None);
            } else if (awarenessD < thresh.calm &&
                       agent.stateElapsedSeconds >=
                           dw::safeNarrowF(dw::sanitizeNonNegativeD(species.alertMinDurationSeconds))) {
                dw::enterIdle(agent, species);
            }
            break;
        }

        case WildlifeBehaviorState::Flee: {
            const Point threatPos = agent.hasLastStimulus ? agent.lastStimulusPosition : agent.homePosition;
            const dw::MoveAttemptResult mv = steerAndMove(
                threatPos, dw::sanitizeNonNegativeD(species.fleeSpeed) * speedScale,
                species.fleeTurnRate, true, false);
            result.moved = mv.moved;
            result.blocked = mv.blocked;
            result.steeredAroundObstacle = mv.steered;
            result.rejectReason = mv.rejectReason;
            result.horizontalDistance = dw::safeNarrowF(mv.movedDist);

            const double elapsed = static_cast<double>(agent.stateElapsedSeconds);
            const double fleeMax = dw::sanitizeNonNegativeD(species.fleeMaxDurationSeconds);
            const bool safeAndDone =
                (elapsed >= dw::sanitizeNonNegativeD(species.fleeMinDurationSeconds)) &&
                (dw::horizDistD(agent.position, threatPos) >= dw::sanitizeNonNegativeD(species.fleeSafeDistance) ||
                 awarenessD < thresh.calm);
            if (safeAndDone || (fleeMax > 0.0 && elapsed >= fleeMax)) {
                agent.fleeCooldownSeconds = dw::safeNarrowF(
                    dw::sanitizeNonNegativeD(species.fleeCooldownSeconds) * policy.cooldownScale);
                if (awarenessD >= thresh.alert) dw::enterState(agent, WildlifeBehaviorState::Alert, 0.0);
                else dw::enterIdle(agent, species);
            }
            break;
        }

        case WildlifeBehaviorState::Charge: {
            if (policy.canFlee && dw::agentHealthFraction(agent) <= policy.lowHealthFleeFraction) {
                dw::enterState(agent, WildlifeBehaviorState::Flee,
                               dw::sanitizeNonNegativeD(species.fleeMaxDurationSeconds));
                break;
            }
            const Point targetPos = (perceivedAny && stimulus.present && dw::isFinitePoint(stimulus.position))
                                        ? stimulus.position
                                        : agent.lastStimulusPosition;
            const double preDistPlayer = dw::horizDistD(agent.position, targetPos);
            Point steerTarget = targetPos;
            if (species.canSurround && agent.surroundAngleOffsetRadians != 0.0f &&
                preDistPlayer > 12.0 &&
                preDistPlayer > dw::sanitizeNonNegativeD(species.chargeContactRadius) * 2.0) {
                // Flank around the threat using the herd-assigned angular offset before converging to strike.
                const double toAgentYaw = std::atan2(
                    static_cast<double>(agent.position.x) - static_cast<double>(targetPos.x),
                    static_cast<double>(agent.position.z) - static_cast<double>(targetPos.z));
                const double flankYaw = toAgentYaw + static_cast<double>(agent.surroundAngleOffsetRadians);
                const double contactR = dw::sanitizeNonNegativeD(species.chargeContactRadius);
                const double flankRadius = dw::clampD(preDistPlayer * 0.5, contactR > 1.0 ? contactR : 1.0, 6.0);
                steerTarget = Point{
                    dw::safeNarrowF(static_cast<double>(targetPos.x) + std::sin(flankYaw) * flankRadius),
                    targetPos.y,
                    dw::safeNarrowF(static_cast<double>(targetPos.z) + std::cos(flankYaw) * flankRadius),
                };
            }
            const dw::MoveAttemptResult mv = steerAndMove(
                steerTarget, dw::sanitizeNonNegativeD(species.chargeSpeed) * speedScale,
                species.chargeTurnRate, false, false);
            result.moved = mv.moved;
            result.blocked = mv.blocked;
            result.steeredAroundObstacle = mv.steered;
            result.rejectReason = mv.rejectReason;
            result.horizontalDistance = dw::safeNarrowF(mv.movedDist);

            const double distPlayer = (stimulus.present && dw::isFinitePoint(stimulus.position))
                                          ? dw::horizDistD(agent.position, stimulus.position)
                                          : (std::numeric_limits<double>::infinity)();
            const double dyPlayer = (stimulus.present && dw::isFinitePoint(stimulus.position))
                                        ? std::abs(static_cast<double>(agent.position.y) - (static_cast<double>(stimulus.position.y) + 1.2))
                                        : (std::numeric_limits<double>::infinity)();
            const double maxDur = dw::sanitizeNonNegativeD(species.chargeMaxDurationSeconds);
            const double leash = dw::sanitizeNonNegativeD(species.chargeLeashDistance);
            const double contactR = dw::sanitizeNonNegativeD(species.chargeContactRadius);
            const bool hitPlayer = stimulus.present &&
                                   (distPlayer <= (isAliveFlyer ? (contactR > 5.0 ? contactR : 5.0) : contactR)) &&
                                   (!isAliveFlyer || dyPlayer <= 5.5);
            const bool timedOut = maxDur > 0.0 && static_cast<double>(agent.stateElapsedSeconds) >= (isAliveFlyer ? (maxDur < 10.0 ? 10.0 : maxDur) : maxDur);
            const bool leashExceeded = !isAliveFlyer && leash > 0.0 && dw::horizDistD(agent.position, agent.chargeOrigin) >= leash;
            const bool reachedStale = !perceivedAny && dw::horizDistD(agent.position, targetPos) <= arrivalRadius;

            if (hitPlayer) result.chargeContact = true;
            if (hitPlayer || timedOut || leashExceeded || reachedStale) {
                agent.chargeCooldownSeconds = dw::safeNarrowF(
                    dw::sanitizeNonNegativeD(species.chargeCooldownSeconds) * policy.cooldownScale);
                if (isAliveFlyer) {
                    // After a dive-strike pass, pull up and climb away before banking for another swoop.
                    if (dw::tryPickWanderWaypoint(agent, species, mission, sampler,
                                                  cosMaxSlope, tanMaxSlope, maxWaterDepth)) {
                        dw::enterState(agent, WildlifeBehaviorState::Wander, 6.0);
                    } else {
                        dw::enterState(agent, WildlifeBehaviorState::Flee, 4.0);
                    }
                } else if (awarenessD >= thresh.alert || hitPlayer) {
                    dw::enterState(agent, WildlifeBehaviorState::Alert, 0.0);
                } else {
                    dw::enterIdle(agent, species);
                }
            }
            break;
        }

        case WildlifeBehaviorState::Asleep:
        case WildlifeBehaviorState::Defeated:
            break;
    }

    // 5. Realized velocity for swept shot_trace.hpp queries.
    if (dt > 0.0 && result.moved) {
        agent.velocity = Point{
            dw::safeNarrowF((static_cast<double>(agent.position.x) - static_cast<double>(startPos.x)) / dt),
            dw::safeNarrowF((static_cast<double>(agent.position.y) - static_cast<double>(startPos.y)) / dt),
            dw::safeNarrowF((static_cast<double>(agent.position.z) - static_cast<double>(startPos.z)) / dt),
        };
    } else {
        agent.velocity = Point{0.0f, 0.0f, 0.0f};
    }

    // 5.45. Emit immediate aggro roar when escalating into Charge (e.g. TRex/Utahraptor).
    if (result.previousBehavior != WildlifeBehaviorState::Charge &&
        agent.behavior == WildlifeBehaviorState::Charge &&
        agent.behavior != WildlifeBehaviorState::Asleep &&
        agent.behavior != WildlifeBehaviorState::Defeated) {
        result.emittedCall = true;
        result.callScale = wildlifeShrinkSpeedFactor(agent.vitals);
    }

    // 5.5. Timed vocal/call emitter (SDinosaur::vtable[42], 0x0044F08A).
    if (!result.emittedCall &&
        agent.callTimer.active &&
        agent.behavior != WildlifeBehaviorState::Asleep &&
        agent.behavior != WildlifeBehaviorState::Defeated) {
        const double pitchRand = dw::nextRngUnitD(agent.rngState);
        const double intervalRand = dw::nextRngUnitD(agent.rngState);
        const float actorScale = wildlifeShrinkSpeedFactor(agent.vitals);
        const DinosaurCallStepResult callRes = stepDinosaurCallTimer(
            agent.callTimer, static_cast<float>(dt), actorScale, pitchRand, intervalRand);
        result.emittedCall = callRes.emittedCall;
        result.callScale = callRes.callScale;
        result.callDeactivated = callRes.deactivated;
    }

    advanceBloodDrops();

    // 5.55. Opt-in dinosaur footstep/splash cue emitter (FootSound00..03 / SplashSound00..01,
    // exe 0x0044A430..0x0044A5F7, 0x005F2AC0..0x005F2B04).
    if (species.emitFootstepAudioCues && result.moved && result.horizontalDistance > 0.0f &&
        agent.behavior != WildlifeBehaviorState::Asleep &&
        agent.behavior != WildlifeBehaviorState::Defeated) {
        const GroundSample gs = sampler(agent.position.x, agent.position.z);
        const float waterDepth =
            (gs.valid && gs.hasWater) ? std::max(0.0f, gs.waterY - gs.groundY) : 0.0f;
        const bool inWater = gs.valid && gs.hasWater && waterDepth > 0.0f;
        agent.onWaterSurface = inWater;
        agent.waterDepth = waterDepth;

        const double stride = dw::sanitizeNonNegativeD(species.footstepStrideMeters);
        if (stride > 0.0) {
            const double accum = dw::sanitizeNonNegativeD(agent.footstepDistanceAccum) +
                                 dw::sanitizeNonNegativeD(result.horizontalDistance);
            if (accum >= stride) {
                const bool useSplash = inWater && !species.splashSounds.empty();
                const std::vector<std::string>& pool =
                    useSplash ? species.splashSounds : species.footSounds;
                if (!pool.empty()) {
                    const std::size_t idx =
                        static_cast<std::size_t>(agent.footstepSoundIndex) % pool.size();
                    result.emittedFootstep = true;
                    result.footstepIsSplash = useSplash;
                    result.footstepSlot = static_cast<std::uint32_t>(idx);
                    agent.footstepSoundIndex = static_cast<std::uint32_t>((idx + 1u) % pool.size());
                }
                agent.footstepDistanceAccum = dw::safeNarrowF(std::fmod(accum, stride));
            } else {
                agent.footstepDistanceAccum = dw::safeNarrowF(accum);
            }
        }
    }

    // 5.6. Terrain pitch slew (SDinosaur::vtable[45], 0x0044F73A).
    // 5.8. Airborne flyer altitude controller (PrimalPrey.exe 0x0044DE11..0x0044E01B:
    // Quetzalcoatlus cruises at groundY + FlightHeight [50], dives toward player during Charge/DiveStrike,
    // and falls smoothly to groundY only when incapacitated/Asleep/Defeated).
    {
        const bool isFlyerSpecies = (std::isfinite(species.flightHeight) && species.flightHeight > 0.1f);
        if (isFlyerSpecies) {
            const GroundSample gs = sampler(agent.position.x, agent.position.z);
            const double groundY = (gs.valid && std::isfinite(gs.groundY))
                                       ? static_cast<double>(gs.groundY)
                                       : static_cast<double>(agent.position.y);
            const bool incapacitatedFlyer =
                (agent.behavior == WildlifeBehaviorState::Asleep ||
                 agent.behavior == WildlifeBehaviorState::Defeated);
            if (incapacitatedFlyer) {
                const double curY = static_cast<double>(agent.position.y);
                const double fallStep = 18.0 * dt;
                const double nextY = (curY - fallStep > groundY) ? (curY - fallStep) : groundY;
                agent.position.y = dw::safeNarrowF(nextY);
                agent.grounded = (nextY <= groundY + 0.05);
            } else {
                const double cruiseHeight = static_cast<double>(species.flightHeight);
                const double thermalWave = std::sin(static_cast<double>(agent.stateElapsedSeconds) * 0.65 +
                                                    static_cast<double>(agent.id) * 1.7) * 2.0;
                const double minAirY = groundY + 1.4;
                const double maxAirY = groundY + cruiseHeight + 5.0; // Verified [0x5C1674]=5.0f slack
                double desiredAlt = cruiseHeight;
                if (agent.behavior == WildlifeBehaviorState::Alert) {
                    desiredAlt = (std::min)(cruiseHeight, 26.0);
                } else if (agent.behavior == WildlifeBehaviorState::Flee) {
                    desiredAlt = cruiseHeight * 0.72;
                }
                double targetY = groundY + desiredAlt + thermalWave;
                if (agent.behavior == WildlifeBehaviorState::Charge && stimulus.present &&
                    dw::isFinitePoint(stimulus.position)) {
                    const double hd = dw::horizDistD(agent.position, stimulus.position);
                    const double diveT = dw::clampD(1.0 - (hd / 105.0), 0.0, 1.0);
                    const double smoothDive = diveT * diveT * (3.0 - 2.0 * diveT);
                    const double strikeY = static_cast<double>(stimulus.position.y) + 1.4;
                    targetY = (groundY + cruiseHeight + thermalWave) + (strikeY - (groundY + cruiseHeight + thermalWave)) * smoothDive;
                    // Emit echoing Quetzalcoatlus screech when initiating DiveStrike.
                    if (agent.behavior != result.previousBehavior) {
                        result.emittedCall = true;
                        result.callScale = 1.0f;
                    }
                }
                targetY = dw::clampD(targetY, minAirY, maxAirY);
                const double curY = static_cast<double>(agent.position.y);
                const double vhNow = std::hypot(static_cast<double>(agent.velocity.x),
                                                static_cast<double>(agent.velocity.z));
                // Keep climb angle shallow relative to horizontal airspeed so flyers never rocket straight up.
                const double climbRate = (agent.behavior == WildlifeBehaviorState::Charge)
                                             ? 24.0
                                             : dw::clampD(vhNow * 0.32, 3.0, 5.5);
                const double maxClimb = climbRate * dt;
                const double dy = targetY - curY;
                const double nextY = (std::abs(dy) <= maxClimb)
                                         ? targetY
                                         : (curY + (dy > 0.0 ? maxClimb : -maxClimb));
                const double clampedNextY = dw::clampD(nextY, minAirY, maxAirY);
                agent.position.y = dw::safeNarrowF(clampedNextY);
                agent.grounded = false;

                // Aerodynamic beak-down dive pitch, climb-out pitch, and soaring wing bank.
                const double vy = (dt > 1e-4) ? ((clampedNextY - curY) / dt) : 0.0;
                const double vh = std::hypot(static_cast<double>(agent.velocity.x),
                                             static_cast<double>(agent.velocity.z));
                constexpr double kRadToDeg = 57.29577951308232;
                double targetPitchDeg = 0.0;
                double targetRollDeg = 0.0;
                if (agent.behavior == WildlifeBehaviorState::Charge && stimulus.present &&
                    dw::isFinitePoint(stimulus.position)) {
                    // Aim beak cleanly downward along the 3D dive vector toward the player with level outstretched wings.
                    const double hdDive = dw::horizDistD(agent.position, stimulus.position);
                    const double dropY = static_cast<double>(agent.position.y) - (static_cast<double>(stimulus.position.y) + 1.2);
                    if (dropY > 0.5 || vy < -0.2) {
                        const double geomAngle = std::atan2((std::max)(dropY, -vy * 0.75), (std::max)(hdDive, 4.0)) * kRadToDeg;
                        targetPitchDeg = dw::clampD(-geomAngle * 1.45, -56.0, -24.0);
                    } else {
                        targetPitchDeg = -14.0;
                    }
                    targetRollDeg = 0.0;
                } else if (vy > 0.5) {
                    // Smooth nose-up climb-out after strike or ascending to canopy clearance.
                    targetPitchDeg = dw::clampD(
                        std::atan2(vy, (std::max)(vh, 4.5)) * kRadToDeg * 1.15, 8.0, 34.0);
                    targetRollDeg = std::sin(static_cast<double>(agent.stateElapsedSeconds) * 0.8 +
                                             static_cast<double>(agent.id)) * 8.0;
                } else {
                    targetPitchDeg = dw::clampD(vy * 3.0, -6.0, 6.0);
                    targetRollDeg = std::sin(static_cast<double>(agent.stateElapsedSeconds) * 0.85 +
                                             static_cast<double>(agent.id) * 1.3) * 16.0;
                }
                const double slew = dw::clampD(dt * 6.5, 0.0, 1.0);
                agent.pitchDeg = dw::safeNarrowF(
                    static_cast<double>(agent.pitchDeg) + (targetPitchDeg - static_cast<double>(agent.pitchDeg)) * slew);
                agent.rollDeg = dw::safeNarrowF(
                    static_cast<double>(agent.rollDeg) + (targetRollDeg - static_cast<double>(agent.rollDeg)) * slew);
            }
        }
    }

    // Uses symmetric forward/back and left/right terrain probes along actor heading to derive
    // terrain pitch and roll in degrees, including downed carcasses so T-Rex conforms to slopes.
    {
        const bool incapacitated =
            (agent.behavior == WildlifeBehaviorState::Asleep ||
             agent.behavior == WildlifeBehaviorState::Defeated);
        const bool isFlyerSpecies = (std::isfinite(species.flightHeight) && species.flightHeight > 0.1f);
        const bool activePitchState =
            agent.grounded &&
            (agent.behavior == WildlifeBehaviorState::Wander ||
             agent.behavior == WildlifeBehaviorState::Flee ||
             agent.behavior == WildlifeBehaviorState::Charge);
        float slopeDeg = 0.0f;
        float slopeRollDeg = 0.0f;
        if ((activePitchState || (incapacitated && agent.grounded)) && (!isFlyerSpecies || incapacitated)) {
            const float halfLen = (std::isfinite(species.halfExtents.z) && species.halfExtents.z > 0.5f)
                                      ? species.halfExtents.z
                                      : 0.5f;
            const float halfWid = (std::isfinite(species.halfExtents.x) && species.halfExtents.x > 0.35f)
                                      ? species.halfExtents.x
                                      : 0.35f;
            const double sinY = std::sin(static_cast<double>(agent.yaw));
            const double cosY = std::cos(static_cast<double>(agent.yaw));
            const double fx = sinY * static_cast<double>(halfLen);
            const double fz = cosY * static_cast<double>(halfLen);
            const GroundSample fwd = sampler(
                dw::safeNarrowF(static_cast<double>(agent.position.x) + fx),
                dw::safeNarrowF(static_cast<double>(agent.position.z) + fz));
            const GroundSample back = sampler(
                dw::safeNarrowF(static_cast<double>(agent.position.x) - fx),
                dw::safeNarrowF(static_cast<double>(agent.position.z) - fz));
            constexpr double kRadToDeg = 57.29577951308232;
            if (fwd.valid && back.valid && std::isfinite(fwd.groundY) && std::isfinite(back.groundY)) {
                const double rise = static_cast<double>(fwd.groundY) - static_cast<double>(back.groundY);
                slopeDeg = static_cast<float>(dw::clampD(
                    std::atan2(rise, 2.0 * static_cast<double>(halfLen)) * kRadToDeg, -38.0, 38.0));
            }
            if (incapacitated) {
                const double rx = cosY * static_cast<double>(halfWid);
                const double rz = -sinY * static_cast<double>(halfWid);
                const GroundSample rightS = sampler(
                    dw::safeNarrowF(static_cast<double>(agent.position.x) + rx),
                    dw::safeNarrowF(static_cast<double>(agent.position.z) + rz));
                const GroundSample leftS = sampler(
                    dw::safeNarrowF(static_cast<double>(agent.position.x) - rx),
                    dw::safeNarrowF(static_cast<double>(agent.position.z) - rz));
                if (rightS.valid && leftS.valid && std::isfinite(rightS.groundY) && std::isfinite(leftS.groundY)) {
                    const double rRise = static_cast<double>(rightS.groundY) - static_cast<double>(leftS.groundY);
                    slopeRollDeg = static_cast<float>(dw::clampD(
                        std::atan2(rRise, 2.0 * static_cast<double>(halfWid)) * kRadToDeg, -35.0, 35.0));
                }
            }
        }
        if (isFlyerSpecies && !incapacitated) {
            // Preserve airborne dive/climb pitch and soaring bank roll computed above.
        } else if (incapacitated && agent.grounded) {
            const float blend = static_cast<float>(dw::clampD(dt * 8.0, 0.0, 1.0));
            agent.pitchDeg = agent.pitchDeg + (slopeDeg - agent.pitchDeg) * blend;
            agent.rollDeg = agent.rollDeg + (slopeRollDeg - agent.rollDeg) * blend;
        } else {
            agent.pitchDeg = stepDinosaurTerrainPitch(
                agent.pitchDeg, activePitchState, incapacitated, agent.pitchBaseOffsetDeg, slopeDeg);
            agent.rollDeg = agent.rollDeg * static_cast<float>(dw::clampD(1.0 - dt * 8.0, 0.0, 1.0));
        }
        result.terrainPitchDeg = agent.pitchDeg;
        result.terrainRollDeg = agent.rollDeg;
    }

    result.newBehavior = agent.behavior;
    result.stateChanged = (result.newBehavior != result.previousBehavior);
    return result;
}

// Herd-wide Stampede / Scatter / Surround reaction coordination (Dinosaurs.sss HerdRadius &
// AngerReaction/HungerReaction tokens). Returns the number of herd mates notified.
template <typename AgentAccessor, typename SpeciesAccessor>
inline std::size_t propagateWildlifeHerdReaction(
    std::size_t sourceIndex,
    std::size_t count,
    Point stimulusPosition,
    bool hasStimulusPosition,
    const WildlifeMissionTuning& mission,
    AgentAccessor&& agentAt,
    SpeciesAccessor&& speciesAt) noexcept {
    namespace dw = detail::wildlife;
    if (sourceIndex >= count) return 0u;
    WildlifeAgent& source = agentAt(sourceIndex);
    const WildlifeSpeciesTuning& srcSpecies = speciesAt(sourceIndex);
    const double radius = dw::sanitizeNonNegativeD(srcSpecies.herdRadius);
    if (radius <= 0.0) return 0u;
    if (!srcSpecies.canStampede && !srcSpecies.canScatter && !srcSpecies.canSurround) return 0u;

    std::vector<std::size_t> members;
    members.push_back(sourceIndex);
    std::size_t notified = 0u;

    for (std::size_t i = 0u; i < count; ++i) {
        if (i == sourceIndex) continue;
        WildlifeAgent& mate = agentAt(i);
        if (isWildlifeIncapacitated(mate) || mate.speciesId != srcSpecies.speciesId) continue;
        if (dw::horizDistD(source.position, mate.position) > radius) continue;

        members.push_back(i);
        mate.awareness = 1.0f;
        if (hasStimulusPosition && dw::isFinitePoint(stimulusPosition)) {
            mate.lastStimulusPosition = dw::sanitizePoint(stimulusPosition);
            mate.hasLastStimulus = true;
        }
        const WildlifeSpeciesTuning& mateSpecies = speciesAt(i);
        const dw::ReactionPolicy policy = dw::resolveReactionPolicy(mateSpecies, mission);
        if (srcSpecies.canStampede) {
            if (srcSpecies.prefersChargeOnAnger && policy.canCharge &&
                dw::agentHealthFraction(mate) > policy.lowHealthFleeFraction) {
                dw::enterState(mate, WildlifeBehaviorState::Charge,
                               dw::sanitizeNonNegativeD(mateSpecies.chargeMaxDurationSeconds));
            } else if (policy.canFlee) {
                mate.fleeCooldownSeconds = 0.0f;
                dw::enterState(mate, WildlifeBehaviorState::Flee,
                               dw::sanitizeNonNegativeD(mateSpecies.fleeMaxDurationSeconds));
            } else {
                dw::enterState(mate, WildlifeBehaviorState::Alert, 0.0);
            }
            ++notified;
        } else if (srcSpecies.canScatter) {
            if (policy.canFlee) {
                mate.fleeCooldownSeconds = 0.0f;
                dw::enterState(mate, WildlifeBehaviorState::Flee,
                               dw::sanitizeNonNegativeD(mateSpecies.fleeMaxDurationSeconds));
            } else {
                dw::enterState(mate, WildlifeBehaviorState::Alert, 0.0);
            }
            ++notified;
        } else if (srcSpecies.canSurround) {
            if (policy.canCharge && dw::agentHealthFraction(mate) > policy.lowHealthFleeFraction) {
                dw::enterState(mate, WildlifeBehaviorState::Charge,
                               dw::sanitizeNonNegativeD(mateSpecies.chargeMaxDurationSeconds));
            } else if (policy.canFlee) {
                dw::enterState(mate, WildlifeBehaviorState::Flee,
                               dw::sanitizeNonNegativeD(mateSpecies.fleeMaxDurationSeconds));
            } else {
                dw::enterState(mate, WildlifeBehaviorState::Alert, 0.0);
            }
            ++notified;
        }
    }

    if (srcSpecies.canSurround && members.size() > 1u) {
        const double step = dw::kTwoPi / static_cast<double>(members.size());
        for (std::size_t k = 0u; k < members.size(); ++k) {
            agentAt(members[k]).surroundAngleOffsetRadians = dw::narrowYawF(dw::wrapYawD(step * static_cast<double>(k)));
        }
    }
    return notified;
}

template <typename Sampler, typename SightChecker = WildlifeAlwaysClearSight>
inline std::vector<WildlifeStepResult> stepWildlifeAgents(
    std::vector<WildlifeAgent>& agents, const WildlifeSpeciesTuning& species,
    const WildlifePlayerStimulus& stimulus, float dtSeconds, const WildlifeMissionTuning& mission,
    const Sampler& sampler, const SightChecker& sightChecker = SightChecker{}) {
    std::vector<WildlifeStepResult> results;
    results.reserve(agents.size());
    for (WildlifeAgent& agent : agents) {
        results.push_back(stepWildlifeAgent(agent, stimulus, dtSeconds, species, mission, sampler, sightChecker));
    }
    return results;
}

// Herd-wide Stampede / Scatter / Surround reaction coordination (Dinosaurs.sss HerdRadius &
template <typename Sampler, typename SightChecker = WildlifeAlwaysClearSight>
inline std::vector<WildlifeStepResult> stepWildlifeAgents(
    std::vector<WildlifeAgent>& agents, const std::vector<WildlifeSpeciesTuning>& speciesPerAgent,
    const WildlifePlayerStimulus& stimulus, float dtSeconds, const WildlifeMissionTuning& mission,
    const Sampler& sampler, const SightChecker& sightChecker = SightChecker{}) {
    if (agents.size() != speciesPerAgent.size()) return {};
    std::vector<WildlifeStepResult> results;
    results.reserve(agents.size());
    for (std::size_t i = 0u; i < agents.size(); ++i) {
        results.push_back(stepWildlifeAgent(
            agents[i], stimulus, dtSeconds, speciesPerAgent[i], mission, sampler, sightChecker));
    }
    return results;
}

namespace detail {
namespace wildlife {

template <typename SpeciesLookup, typename TraceFn>
inline WildlifeShotResolution resolveShotImpl(const ShotQuery& query, const ShotPayload& payload,
                                              WildlifeAgent* agents, std::size_t count,
                                              const SpeciesLookup& speciesAt,
                                              const WildlifeMissionTuning& mission,
                                              bool includeDefeated, TraceFn&& traceFn) {
    WildlifeShotResolution out{};
    if (agents == nullptr && count > 0u) {
        out.trace.status = ShotTraceStatus::InvalidParameters;
        return out;
    }
    std::vector<ShotActorTarget> targets;
    targets.reserve(count);
    for (std::size_t i = 0u; i < count; ++i) {
        targets.push_back(makeWildlifeShotTarget(agents[i], speciesAt(i), includeDefeated));
    }
    out.trace = traceFn(query, targets);
    if (out.trace.status == ShotTraceStatus::Ok &&
        out.trace.hitKind == ShotHitKind::Actor &&
        out.trace.hitActorIndex < count) {
        const std::size_t idx = out.trace.hitActorIndex;
        out.impact = applyWildlifeShot(agents[idx], payload, speciesAt(idx), mission, query.origin, true);
    }
    return out;
}

} // namespace wildlife
} // namespace detail

inline WildlifeShotResolution resolveWildlifeShot(
    const ShotQuery& query, const ShotPayload& payload, WildlifeAgent* agents, std::size_t count,
    const WildlifeSpeciesTuning& species, const WildlifeMissionTuning& mission = WildlifeMissionTuning{},
    bool includeDefeated = false) {
    return detail::wildlife::resolveShotImpl(
        query, payload, agents, count,
        [&](std::size_t) -> const WildlifeSpeciesTuning& { return species; },
        mission, includeDefeated,
        [](const ShotQuery& q, const std::vector<ShotActorTarget>& t) { return traceShot(q, t); });
}

inline WildlifeShotResolution resolveWildlifeShot(
    const ShotQuery& query, const ShotPayload& payload, std::vector<WildlifeAgent>& agents,
    const WildlifeSpeciesTuning& species, const WildlifeMissionTuning& mission = WildlifeMissionTuning{},
    bool includeDefeated = false) {
    return resolveWildlifeShot(query, payload, agents.empty() ? nullptr : agents.data(), agents.size(),
                               species, mission, includeDefeated);
}

inline WildlifeShotResolution resolveWildlifeShot(
    const ShotQuery& query, const ShotPayload& payload, std::vector<WildlifeAgent>& agents,
    const std::vector<WildlifeSpeciesTuning>& speciesPerAgent,
    const WildlifeMissionTuning& mission = WildlifeMissionTuning{}, bool includeDefeated = false) {
    if (agents.size() != speciesPerAgent.size()) {
        WildlifeShotResolution invalid{};
        invalid.trace.status = ShotTraceStatus::InvalidParameters;
        return invalid;
    }
    return detail::wildlife::resolveShotImpl(
        query, payload, agents.empty() ? nullptr : agents.data(), agents.size(),
        [&](std::size_t i) -> const WildlifeSpeciesTuning& { return speciesPerAgent[i]; },
        mission, includeDefeated,
        [](const ShotQuery& q, const std::vector<ShotActorTarget>& t) { return traceShot(q, t); });
}

template <typename WorldOccluder>
inline WildlifeShotResolution resolveWildlifeShotWithWorld(
    const ShotQuery& query, const ShotPayload& payload, std::vector<WildlifeAgent>& agents,
    const WildlifeSpeciesTuning& species, WorldOccluder&& worldOccluder,
    const WildlifeMissionTuning& mission = WildlifeMissionTuning{}, bool includeDefeated = false) {
    return detail::wildlife::resolveShotImpl(
        query, payload, agents.empty() ? nullptr : agents.data(), agents.size(),
        [&](std::size_t) -> const WildlifeSpeciesTuning& { return species; },
        mission, includeDefeated,
        [&](const ShotQuery& q, const std::vector<ShotActorTarget>& t) {
            return traceShotWithWorld(q, t, static_cast<WorldOccluder&&>(worldOccluder));
        });
}

template <typename WorldOccluder>
inline WildlifeShotResolution resolveWildlifeShotWithWorld(
    const ShotQuery& query, const ShotPayload& payload, std::vector<WildlifeAgent>& agents,
    const std::vector<WildlifeSpeciesTuning>& speciesPerAgent, WorldOccluder&& worldOccluder,
    const WildlifeMissionTuning& mission = WildlifeMissionTuning{}, bool includeDefeated = false) {
    if (agents.size() != speciesPerAgent.size()) {
        WildlifeShotResolution invalid{};
        invalid.trace.status = ShotTraceStatus::InvalidParameters;
        return invalid;
    }
    return detail::wildlife::resolveShotImpl(
        query, payload, agents.empty() ? nullptr : agents.data(), agents.size(),
        [&](std::size_t i) -> const WildlifeSpeciesTuning& { return speciesPerAgent[i]; },
        mission, includeDefeated,
        [&](const ShotQuery& q, const std::vector<ShotActorTarget>& t) {
            return traceShotWithWorld(q, t, static_cast<WorldOccluder&&>(worldOccluder));
        });
}

} // namespace pp
