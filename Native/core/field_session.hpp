#pragma once

#include "core/camera.hpp"
#include "core/equipment.hpp"
#include "core/field_objectives.hpp"
#include "core/field_weapon.hpp"
#include "core/ground_walk.hpp"
#include "core/sound_refs.hpp"
#include "core/wildlife.hpp"

#include <cmath>
#include <cstdio>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace pp {

// Original compact portable C++17 integrated playable field-hunt simulation.
//
// Integrates:
//   - Native/core/wildlife.hpp         (per-animal perception, behavior FSM, terrain motion, vitals)
//   - Native/core/field_weapon.hpp     (aim/zoom, fire trigger edges, ammo/reload, swept shot trace)
//   - Native/core/field_objectives.hpp (mission goals, deduplicated credits, outcomes, HuntSummary)
//
// Coordinate & orientation convention (matching ground_walk.hpp, zone_walk.hpp, camera.hpp):
//   - Left-handed D3D space: +X right, +Y up, +Z forward.
//   - yaw = 0 faces +Z; +yaw turns right (+Z toward +X around +Y); +pitch tilts up (+Y).
//
// Walk runtime integration interface:
//   1. Before stepping player look/camera each tick, query:
//        - `session.lookSensitivityScale()` to scale mouse/stick turn sensitivity while zoomed
//        - `session.zoomedVerticalFovRadians(baseFov)` or `session.zoomedPerspective(basePersp)`
//          for optical aim-zoom projection
//   2. Step the walk runtime (`pp::ZoneWalkSession`, `pp::input::WalkController`, or
//      `pp::stepGroundWalk`) using the host ground sampler (`GroundSample sampler(float x, float z)`).
//   3. Build `FieldPlayerPose` via `makeFieldPlayerPose(walkState)` or
//      `makeFieldPlayerPose(frame.footPosition, frame.cameraPose, stance)` and populate
//      `FieldSessionInput` (weapon inputs + optional ray/extraction/abort controls).
//   4. Call `FieldSessionStepResult step = session.step(input, dtSeconds, groundSampler [, worldOccluder [, sightChecker]])`.
//      `groundSampler` is directly compatible with `pp::ZoneWalkSampler`.
//      `worldOccluder` (optional) matches `WorldOcclusionHit(Point origin, Point unitDir, float maxDist)`.
//      `sightChecker` (optional) matches `bool(Point fromEye, Point toTarget)`.
//   5. Consume `session.animals()` (position, yaw, velocity, `worldBounds`, behavior, vitals),
//      `session.player()`, `step`, and `session.summary()` (`pp::HuntSummary`) for rendering & HUD.

// PrimalPrey.exe SPlayer damage & health-state constants:
//   - SPlayer::vtable[27] (0x004B5FE6, vt=0x005C43A0):
//       0x004B605E: fdiv dword ptr [0x5c1fc4] (f32 = 2000.0f) — normalizes incoming raw damage
//       0x004B6070: cmp dmgType, 3; if equal:
//         0x004B6079: fdiv dword ptr [0x5c1630] (f32 = 2.0f) — halves damage
//         0x004B6093: mov [player + 0x248], 0x41f00000 (30.0f) — status timer
//   - SPlayer::vtable[37] (0x004B669C, vt=0x005C43A0):
//       0x004B66EF: fcomp qword ptr [0x5c18f0] (f64 = 0.5)  -> state 4 if health > 0.5
//       0x004B670B: fcomp qword ptr [0x5c4470] (f64 = 0.25) -> state 5 if health > 0.25, else 6
//       0x004B6754..0x004B677E: screen flash args (1.125f, 1.0f, 0.0f, 0.0f, 0.8f)
//       0x004B678B..0x004B67DA: random hurt sound slot in {11, 12, 13} (0xb..0xd)
//   - SPlayer::vtable[38] (0x004B67EE, vt=0x005C43A0): state 1 (if alive)
//   - SPlayer::vtable[39] (0x004B6836, vt=0x005C43A0): state 2 (if alive)
//   - SPlayer::vtable[40] (0x004B6173, vt=0x005C43A0): death state 7 (default),
//       8 (killAnimType == 1, sound slots 10 & 9), 9 (killAnimType == 2, sound slot 9)
//   - SPlayer::vtable[35] (0x004B687E, vt=0x005C43A0): isDead() -> state in {7, 8, 9}
//   - SPlayer::vtable[36] (0x004B68D0, vt=0x005C43A0): isHurt() -> state in {4, 5, 6}
//       and hurt sound handle non-null && sound->isPlaying() (0x518750) != 0
inline constexpr float kPlayerDamageDivisor = 2000.0f;
inline constexpr float kPlayerType3DamageDivisor = 2.0f;
inline constexpr float kPlayerType3EffectTimerSeconds = 30.0f;
inline constexpr float kPlayerHealthHighThreshold = 0.5f;
inline constexpr float kPlayerHealthLowThreshold = 0.25f;
inline constexpr float kPlayerDefaultMaxHealthRaw = kPlayerDamageDivisor;
inline constexpr std::uint32_t kPlayerStateUnhurt = 0u;
inline constexpr std::uint32_t kPlayerStateAction1 = 1u;
inline constexpr std::uint32_t kPlayerStateAction2 = 2u;
inline constexpr std::uint32_t kPlayerStateHurtLight = 4u;
inline constexpr std::uint32_t kPlayerStateHurtMedium = 5u;
inline constexpr std::uint32_t kPlayerStateHurtHeavy = 6u;
inline constexpr std::uint32_t kPlayerStateDeathDefault = 7u;
inline constexpr std::uint32_t kPlayerStateDeathAnim1 = 8u;
inline constexpr std::uint32_t kPlayerStateDeathAnim2 = 9u;
inline constexpr std::uint32_t kPlayerDeathSoundSlotSecondary = 9u;
inline constexpr std::uint32_t kPlayerDeathSoundSlotPrimary = 10u;
inline constexpr std::uint32_t kPlayerHurtSoundSlotMin = 11u;
inline constexpr std::uint32_t kPlayerHurtSoundSlotCount = 3u;
// SPlayer::vtable[26] (0x004B6AED, vt=0x005C43A0) collision classification helpers
// (PlayerCollisionKind, classifyPlayerCollision, shouldShowOutOfBoundsMessage) live in
// core/ground_walk.hpp alongside kPlayerCollide* and kPlayerOutOfBoundsMessage*.
// SPlayer::vtable[37] (0x004B6754..0x004B677E) screen flash args pushed right-to-left:
//   (1.125f, 1.0f, 0.0f, 0.0f, 0.8f) -> (scale/duration, R, G, B, A).
inline constexpr float kPlayerHurtFlashArg0 = 1.125f;
inline constexpr float kPlayerHurtFlashR = 1.0f;
inline constexpr float kPlayerHurtFlashG = 0.0f;
inline constexpr float kPlayerHurtFlashB = 0.0f;
inline constexpr float kPlayerHurtFlashAlpha = 0.8f;
// Sound group & pain names from strings_gameplay.txt (lines 1064..1088, 0x005FAD90..0x005FADD0).
// Note: 0x004B04A1 is SPlayer::~SPlayer (dtor); 0x004B06DB..0x004B0A8E initializes the 10-entry
// animation table below ([player + 0x280]). All 14 exact slot-to-name bindings (0..13) live in
// core/sound_refs.hpp (kPlayerSoundNames / resolvePlayerSoundName, 0x005FAC64..0x005FAE1C).
inline constexpr const char* kPlayerSoundGroup = "PlayerSounds";
inline constexpr const char* kPlayerPainSoundNames[3] = {
    "player-pain01",
    "player-pain02",
    "player-pain03",
};

// PrimalPrey.exe SPlayer init (0x004B08D8..0x004B0A54, [player + 0x280], 10 entries x 12 bytes):
//   entry { int32 animId = -1, const char* name, int32 looping }.
// Slots 0..3 keep looping=1 (default from 0x004B09F1); slots 4..9 are cleared to 0 (0x004B09FB..0x004B0A54).
struct PlayerAnimEntry {
    const char* name = "";
    bool looping = false;
};

inline constexpr std::size_t kPlayerAnimTableCount = 10u;
inline constexpr PlayerAnimEntry kPlayerAnimTable[kPlayerAnimTableCount] = {
    {"xxx",    true},  // 0x004B08D8 (0x005FAC1C)
    {"stand",  true},  // 0x004B08EE (0x005FAC20)
    {"walk",   true},  // 0x004B0904 (0x005FAC28)
    {"run",    true},  // 0x004B091A (0x005FAC30)
    {"pain1",  false}, // 0x004B0930 (0x005FAC34)
    {"pain2",  false}, // 0x004B0946 (0x005FAC3C)
    {"pain3",  false}, // 0x004B095C (0x005FAC44)
    {"death",  false}, // 0x004B0972 (0x005FAC4C)
    {"death2", false}, // 0x004B0988 (0x005FAC54)
    {"death3", false}, // 0x004B099E (0x005FAC5C)
};

inline constexpr std::uint32_t selectPlayerHurtSoundSlot(std::uint32_t sample) noexcept {
    return kPlayerHurtSoundSlotMin + (sample % kPlayerHurtSoundSlotCount);
}

struct FieldPlayerHurtFlashEvent {
    bool active = false;
    float durationOrScale = 0.0f;
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float alpha = 0.0f;
};

// Scales raw Primal Prey damage (e.g. Dinosaurs.sss AttackDamage 200..800) using
// SPlayer::vtable[27]'s exact /2000.0f normalization (and /2.0f when damageType == 3),
// then maps into targetMaxHealth units (1.0f = normalized exe health, 2000.0f = raw).
inline float scalePlayerDamageFromExe(float rawDamage,
                                      std::uint32_t damageType = 0u,
                                      float targetMaxHealth = 1.0f) noexcept {
    if (!std::isfinite(rawDamage) || rawDamage <= 0.0f ||
        !std::isfinite(targetMaxHealth) || targetMaxHealth <= 0.0f) {
        return 0.0f;
    }
    double normalized = static_cast<double>(rawDamage) / static_cast<double>(kPlayerDamageDivisor);
    if (damageType == 3u) {
        normalized /= static_cast<double>(kPlayerType3DamageDivisor);
    }
    return static_cast<float>(normalized * static_cast<double>(targetMaxHealth));
}

// Returns SPlayer::vtable[37] (0x004B669C) hurt state code: 4 (> 50%), 5 (> 25%), 6 (<= 25%).
inline std::uint32_t playerHurtStateFromHealth(float health, float maxHealth) noexcept {
    if (!std::isfinite(maxHealth) || maxHealth <= 0.0f) {
        return 4u;
    }
    const double ratio = std::isfinite(health)
                             ? (static_cast<double>(health) / static_cast<double>(maxHealth))
                             : 0.0;
    if (ratio > static_cast<double>(kPlayerHealthHighThreshold)) return kPlayerStateHurtLight;
    if (ratio > static_cast<double>(kPlayerHealthLowThreshold)) return kPlayerStateHurtMedium;
    return kPlayerStateHurtHeavy;
}

// Returns SPlayer::vtable[40] (0x004B6173) death state code from killer dino killAnimType (0x450900).
inline std::uint32_t playerDeathStateFromKillType(std::int32_t killAnimType) noexcept {
    if (killAnimType == 1) return kPlayerStateDeathAnim1;
    if (killAnimType == 2) return kPlayerStateDeathAnim2;
    return kPlayerStateDeathDefault;
}

// Returns SPlayer::vtable[40] (0x004B622B..0x004B62D3) PlayerSounds slot(s) for a death state:
//   - deathState == 8 (kPlayerStateDeathAnim1): emits slot 10 (primary), then slot 9 (secondary).
//   - deathState == 7 or 9: emits slot 9 (secondary) only.
inline std::size_t selectPlayerDeathSoundSlots(std::uint32_t deathState,
                                               std::uint32_t outSlots[2]) noexcept {
    if (deathState == kPlayerStateDeathAnim1) {
        outSlots[0] = kPlayerDeathSoundSlotPrimary;
        outSlots[1] = kPlayerDeathSoundSlotSecondary;
        return 2u;
    }
    outSlots[0] = kPlayerDeathSoundSlotSecondary;
    return 1u;
}

// Matches SPlayer::vtable[35] (0x004B687E): true iff [this+0x250] is 7, 8, or 9.
inline bool playerStateIsDead(std::uint32_t state) noexcept {
    return state == kPlayerStateDeathDefault ||
           state == kPlayerStateDeathAnim1 ||
           state == kPlayerStateDeathAnim2;
}

// Matches SPlayer::vtable[36] (0x004B68D0): true iff [this+0x250] is 4, 5, or 6.
inline bool playerStateIsHurt(std::uint32_t state) noexcept {
    return state == kPlayerStateHurtLight ||
           state == kPlayerStateHurtMedium ||
           state == kPlayerStateHurtHeavy;
}

// PrimalPrey.exe SPlayer::vtable[8] (0x004B0A8F..0x004B0B2A, vt=0x005C43A0) message dispatch gate:
//   - Checks isDead() (vtable[35]) first; dead players reject all messages.
//   - msgType == 1 dispatches to 0x4b3d51; msgType == 3 dispatches to 0x4b5123.
//   - Unhandled or other message types forward to base 0x40ebd0.
inline constexpr std::uint32_t kPlayerMsgType1 = 1u; // 0x004B0AC2
inline constexpr std::uint32_t kPlayerMsgType3 = 3u; // 0x004B0AE5

enum class PlayerMsgDispatch : std::uint8_t {
    RejectedDead = 0,
    HandledType1 = 1,
    HandledType3 = 2,
    ForwardToBase = 3,
};

inline PlayerMsgDispatch classifyPlayerMessageDispatch(std::uint32_t playerState,
                                                       std::uint32_t msgType,
                                                       bool type1Handled,
                                                       bool type3Handled) noexcept {
    if (playerStateIsDead(playerState)) return PlayerMsgDispatch::RejectedDead;
    if (msgType == kPlayerMsgType1 && type1Handled) return PlayerMsgDispatch::HandledType1;
    if (msgType == kPlayerMsgType3 && type3Handled) return PlayerMsgDispatch::HandledType3;
    return PlayerMsgDispatch::ForwardToBase;
}

// PrimalPrey.exe SPlayer::vtable[12] (0x004B5345..0x004B5469, vt=0x005C43A0):
//   - 0x004B53F5/0x004B5417/0x004B5439: fmul qword ptr [0x5c4458] (f64 = 57.29577951308232).
inline constexpr double kPlayerRadToDeg = 57.29577951308232;

inline Point accumulatePlayerAnglesDeg(const Point& baseDeg,
                                       float radX,
                                       float radY,
                                       float radZ) noexcept {
    return Point{
        static_cast<float>(static_cast<double>(baseDeg.x) + static_cast<double>(radX) * kPlayerRadToDeg),
        static_cast<float>(static_cast<double>(baseDeg.y) + static_cast<double>(radY) * kPlayerRadToDeg),
        static_cast<float>(static_cast<double>(baseDeg.z) + static_cast<double>(radZ) * kPlayerRadToDeg),
    };
}

// PrimalPrey.exe SPlayer::vtable[11] (0x004B5223..0x004B5342, vt=0x005C43A0):
//   out = basePos + animOffset (from vtable[34] / +0x88), with Y += eyeHeight (0x4a8470) * scale (0x408dd0).
inline Point computePlayerEyePosition(const Point& basePos,
                                      const Point& animOffset,
                                      float eyeHeight,
                                      float modelScale) noexcept {
    return Point{
        basePos.x + animOffset.x,
        basePos.y + animOffset.y + eyeHeight * modelScale,
        basePos.z + animOffset.z,
    };
}

// PrimalPrey.exe SPlayer::vtable[24] (0x004B1F89..0x004B1FE5, vt=0x005C43A0):
//   If neither dead (vtable[35]) nor hurt (vtable[36]), resets player state to kPlayerStateAction1 (vtable[38]).
inline bool shouldResetPlayerToAction1(std::uint32_t state) noexcept {
    return !playerStateIsDead(state) && !playerStateIsHurt(state);
}

// PrimalPrey.exe SPlayer::vtable[38] (0x004B67EE) & vtable[39] (0x004B6836, vt=0x005C43A0):
//   Transitions to kPlayerStateAction1 (1) or kPlayerStateAction2 (2) only when not dead.
inline std::uint32_t resolvePlayerActionStateOnEvent(std::uint32_t currentState,
                                                     bool isAction2) noexcept {
    if (playerStateIsDead(currentState)) return currentState;
    return isAction2 ? kPlayerStateAction2 : kPlayerStateAction1;
}

struct PlayerDamageExeResult {
    bool applied = false;
    float scaledDamage = 0.0f;
    float newHealth = 0.0f;
    bool setType3EffectTimer = false;
    float type3EffectTimerSeconds = 0.0f;
    bool shouldTriggerDeath = false;
};

// Mirrors SPlayer::vtable[27] (0x004B5FE6..0x004B60FA, vt=0x005C43A0):
//   - Returns early if invulnMode (0x47094f -> 0x43b390 -> 0x578c10) is non-zero.
//   - Scales rawDamage / 2000.0f (and / 2.0f + 30.0f status timer when damageType == 3).
//   - Subtracts from currentHealth and requests death if newHealth <= 0.0f and not already dead.
inline PlayerDamageExeResult evaluatePlayerDamageFromExe(float currentHealth,
                                                         float maxHealth,
                                                         std::uint32_t currentState,
                                                         float rawDamage,
                                                         std::uint32_t damageType,
                                                         bool invulnMode) noexcept {
    PlayerDamageExeResult out{};
    out.newHealth = currentHealth;
    if (invulnMode) return out;
    out.applied = true;
    out.scaledDamage = scalePlayerDamageFromExe(rawDamage, damageType, maxHealth);
    if (damageType == 3u) {
        out.setType3EffectTimer = true;
        out.type3EffectTimerSeconds = kPlayerType3EffectTimerSeconds;
    }
    out.newHealth = currentHealth - out.scaledDamage;
    if (out.newHealth <= 0.0f && !playerStateIsDead(currentState)) {
        out.shouldTriggerDeath = true;
    }
    return out;
}

struct PlayerHurtReactionExe {
    bool applied = false;
    std::uint32_t nextState = kPlayerStateUnhurt;
    bool emitFlash = false;
    FieldPlayerHurtFlashEvent flash{};
    std::uint32_t painSoundSlot = 0u;
};

// Mirrors SPlayer::vtable[37] (0x004B669C..0x004B67DA, vt=0x005C43A0):
//   - Dead players ignore hurt reaction.
//   - Selects state 4 (>0.5), 5 (>0.25), or 6 (<=0.25).
//   - When hurt sound is not already playing (!vtable[36]), emits screen flash
//     (1.125f, 1.0f, 0.0f, 0.0f, 0.8f) and pain slot in {11, 12, 13}.
inline PlayerHurtReactionExe evaluatePlayerHurtReactionFromExe(std::uint32_t currentState,
                                                               float health,
                                                               float maxHealth,
                                                               bool wasHurtSoundPlaying,
                                                               std::uint32_t randSample) noexcept {
    PlayerHurtReactionExe out{};
    out.nextState = currentState;
    if (playerStateIsDead(currentState)) return out;
    out.applied = true;
    out.nextState = playerHurtStateFromHealth(health, maxHealth);
    if (!wasHurtSoundPlaying) {
        out.emitFlash = true;
        out.flash.active = true;
        out.flash.durationOrScale = kPlayerHurtFlashArg0;
        out.flash.r = kPlayerHurtFlashR;
        out.flash.g = kPlayerHurtFlashG;
        out.flash.b = kPlayerHurtFlashB;
        out.flash.alpha = kPlayerHurtFlashAlpha;
        out.painSoundSlot = selectPlayerHurtSoundSlot(randSample);
    }
    return out;
}

// SPlayer::vtable[26] (0x004B6AED, vt=0x005C43A0) collision flag bitmask and
// "screens.scr:outofbounds" (5000 ms) constants live in Native/core/ground_walk.hpp.

// Audio cue event emitted by FieldSession::step when a dinosaur call timer fires
// (SDinosaur::vtable[42], 0x0044F08A), a weapon loop sound starts/stops
// (SDWRail/SDWShrink::vtable[17]/[18]), or SPlayer hurt/death slot cues fire
// (SPlayer::vtable[37]/[40], 0x004B669C/0x004B6173).
struct FieldAudioCueEvent {
    ActorId actorId = kInvalidActorId;
    std::size_t animalIndex = 0u;
    Point position{0.0f, 0.0f, 0.0f};
    float pitchScale = 1.0f;
    float gainScale = 1.0f;
    const char* soundName = nullptr;
    const char* soundGroup = nullptr;
    std::uint32_t soundSlot = 0u;
    bool looping = false;
    bool stopLoop = false;
};

// OBS Dec 26 2026 original-game audio & portal parity constants/helpers:
inline constexpr float kFootstepPrimaryGain = 1.0f;
inline constexpr float kFootstepAlternateGain = 0.55f;
inline constexpr float kQuicksandSquelchIntervalMinSec = 1.15f;
inline constexpr float kQuicksandSquelchIntervalMaxSec = 1.35f;
inline constexpr float kQuicksandSquelchGain = 0.72f;
inline constexpr float kQuicksandSquelchPitchLow = 0.88f;
inline constexpr float kQuicksandSquelchPitchHigh = 0.94f;
inline constexpr double kTeleportMiniPortalDurationSec = 5.0;
inline constexpr double kTeleportMiniPortalCloseWhooshLeadSec = 0.20;

inline constexpr float computeAlternatingFootstepGain(bool isAlternateFoot) noexcept {
    return isAlternateFoot ? kFootstepAlternateGain : kFootstepPrimaryGain;
}

struct TeleportMiniPortalState {
    bool active = false;
    Point position{0.0f, 0.0f, 0.0f};
    double elapsedSec = 0.0;
    double durationSec = kTeleportMiniPortalDurationSec;
    float scale = 0.75f;
    bool closeWhooshPlayed = false;

    void spawn(Point pos, float portalScale = 0.75f, double duration = kTeleportMiniPortalDurationSec) noexcept {
        active = true;
        position = pos;
        elapsedSec = 0.0;
        durationSec = (duration > 0.1) ? duration : kTeleportMiniPortalDurationSec;
        scale = (portalScale > 0.05f) ? portalScale : 0.75f;
        closeWhooshPlayed = false;
    }

    void reset() noexcept {
        active = false;
        elapsedSec = 0.0;
        closeWhooshPlayed = false;
    }

    // Returns true on the single tick when the ~140ms close whoosh should fire.
    bool step(double dtSec) noexcept {
        if (!active) return false;
        if (std::isfinite(dtSec) && dtSec > 0.0) {
            elapsedSec += dtSec;
        }
        bool fireCloseWhoosh = false;
        const double remaining = durationSec - elapsedSec;
        if (!closeWhooshPlayed && remaining <= kTeleportMiniPortalCloseWhooshLeadSec) {
            closeWhooshPlayed = true;
            fireCloseWhoosh = true;
        }
        if (elapsedSec >= durationSec) {
            active = false;
        }
        return fireCloseWhoosh;
    }
};

struct VortexProximityDistortion {
    float intensity01 = 0.0f;
    float fovDeltaDeg = 0.0f;
    float aspectScale = 1.0f;
};

inline VortexProximityDistortion computeVortexProximityDistortion(
    float distanceMeters,
    double elapsedSeconds,
    float effectRadiusMeters = 12.0f) noexcept {
    VortexProximityDistortion out{};
    if (!std::isfinite(distanceMeters) || !std::isfinite(effectRadiusMeters) ||
        effectRadiusMeters <= 0.0f || distanceMeters >= effectRadiusMeters) {
        return out;
    }
    const float clampedDist = (distanceMeters < 0.0f) ? 0.0f : distanceMeters;
    const float norm = 1.0f - (clampedDist / effectRadiusMeters);
    const float intensity = std::pow(std::clamp(norm, 0.0f, 1.0f), 1.6f);
    const double t = std::isfinite(elapsedSeconds) ? elapsedSeconds : 0.0;
    out.intensity01 = intensity;
    out.fovDeltaDeg = intensity * (5.5f + 2.8f * static_cast<float>(std::sin(t * 5.2)));
    out.aspectScale = 1.0f + intensity * 0.045f * static_cast<float>(std::cos(t * 4.3));
    return out;
}

// PLACEHOLDER: pending PrimalPrey.exe parity — shell player vitals, charge damage/cooldown, stance visibility/noise, and gunshot impulse defaults.
struct FieldPlayerConfig {
    ActorId actorId = 1u;                    // Excluded from actor shot hits via ShotQuery::ownerId
    float maxHealth = kPlayerDefaultMaxHealthRaw; // SPlayer::vtable[27] (0x004B605E) raw scale: 2000.0f
    bool invulnerable = false;               // True prevents charge contact damage
    float chargeContactDamage = 35.0f;       // PLACEHOLDER: fallback when speciesAttackDamage == 0 (>= 0)
    bool useSpeciesAttackDamage = true;      // Dinosaurs.sss AttackDamage (scaled via SPlayer::vtable[27])
    bool useExeDamageScale = true;           // SPlayer::vtable[27] (0x004B605E) /2000.0f scaling to player.maxHealth
    float coverScentMultiplier = kOriginalCoverScentMultiplier; // Verified 0.0f: SPlayer 0x004B6D26..0x004B6D39
    float chargeDamageCooldownSeconds = 0.75f; // Brief post-hit invulnerability window (>= 0)
    // Verified SPlayer stealth profile (0x004B6C81..0x004B6D61):
    //   idle=0.2f, walk=0.5f, run=0.9f, crouch visibility *= 0.5f.
    float standVisibility = kOriginalPlayerStealthWalk;
    float crouchVisibility = kOriginalPlayerStealthWalk * kOriginalPlayerCrouchVisibilityMultiplier;
    float sprintVisibility = kOriginalPlayerStealthRun;
    float idleNoise = kOriginalPlayerStealthIdle;
    float crouchMoveNoise = kOriginalPlayerStealthWalk;
    float walkMoveNoise = kOriginalPlayerStealthWalk;
    float sprintMoveNoise = kOriginalPlayerStealthRun;
    float gunshotImpulseNoise = 2.5f;        // Multiplier on hearing range when weapon fires
    bool gunshotAlertsWildlife = true;
    bool emitFootstepAudioCues = false;      // Opt-in: emits PlayerSounds slots 0..8 during horizontal travel
    bool emitHunterFootprints = false;       // Opt-in: emits footprint_hunter.stx decals on dry footsteps
    // Exact PrimalPrey.exe SPlayer::UpdateFootsteps (0x004B181E..0x004B1872):
    // time-based cadence: 333ms running, 500ms walking, x1.5 crouching (500ms / 750ms).
    bool useOriginalTimedFootsteps = false;
    float hunterFootprintScale = 1.0f;       // PLACEHOLDER: pending PrimalPrey.exe parity (hunter footprint scale)
    float footstepStrideMeters = 1.6f;       // PLACEHOLDER: pending PrimalPrey.exe parity
    float crouchFootstepStrideMultiplier = 0.75f; // PLACEHOLDER: pending PrimalPrey.exe parity
    float sprintFootstepStrideMultiplier = 1.25f; // PLACEHOLDER: pending PrimalPrey.exe parity
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell session policy defaults (dt cap, trace/freeze/exhaustion flags).
struct StuckDartLocalAttachment {
    Point localOffset{};
    float localYaw = 0.0f;
    float localPitch = 0.0f;
};

struct StuckDartWorldPose {
    Point worldPosition{};
    float worldYaw = 0.0f;
    float worldPitch = 0.0f;
};

// Project a tranq dart hit onto the dinosaur's tight inner torso ellipsoid in actor-local
// space (matching makeActorEuler3x3 rotY) and embed slightly inward so the dart visibly
// contacts and sticks into the dinosaur body rather than floating on the outer AABB.
inline StuckDartLocalAttachment computeStuckTranqDartLocalAttachment(
    Point actorPosition,
    float actorYawRadians,
    const Bounds& actorWorldBounds,
    Point hitWorld,
    Point incomingDirection,
    float actorShrinkScale = 1.0f) noexcept {
    const float shrink = (std::isfinite(actorShrinkScale) && actorShrinkScale > 0.05f)
                             ? actorShrinkScale
                             : 1.0f;
    const float dx = hitWorld.x - actorPosition.x;
    const float dy = hitWorld.y - actorPosition.y;
    const float dz = hitWorld.z - actorPosition.z;
    const float ca = std::cos(-actorYawRadians);
    const float sa = std::sin(-actorYawRadians);
    const Point localHit{ca * dx + sa * dz, dy, -sa * dx + ca * dz};

    const float dirLen = std::sqrt(incomingDirection.x * incomingDirection.x +
                                   incomingDirection.y * incomingDirection.y +
                                   incomingDirection.z * incomingDirection.z);
    const Point normDir = (std::isfinite(dirLen) && dirLen > 1.0e-5f)
                              ? Point{incomingDirection.x / dirLen,
                                      incomingDirection.y / dirLen,
                                      incomingDirection.z / dirLen}
                              : Point{0.0f, 0.0f, 1.0f};
    const Point localDir{
        ca * normDir.x + sa * normDir.z,
        normDir.y,
        -sa * normDir.x + ca * normDir.z};

    const float halfX = (std::max)(0.18f, 0.5f * (actorWorldBounds.max.x - actorWorldBounds.min.x));
    const float halfY = (std::max)(0.22f, 0.5f * (actorWorldBounds.max.y - actorWorldBounds.min.y));
    const float halfZ = (std::max)(0.18f, 0.5f * (actorWorldBounds.max.z - actorWorldBounds.min.z));
    const float torsoCenterY = std::clamp(
        0.5f * (actorWorldBounds.min.y + actorWorldBounds.max.y) - actorPosition.y,
        0.20f * shrink,
        halfY * 1.25f);
    // Inner torso ellipsoid radii inside the outer AABB so darts seat directly on the body mesh.
    const float rx = (std::max)(0.12f, halfX * 0.36f);
    const float ry = (std::max)(0.16f, halfY * 0.44f);
    const float rz = (std::max)(0.12f, halfZ * 0.42f);

    const float ox = localHit.x;
    const float oy = localHit.y - torsoCenterY;
    const float oz = localHit.z;

    // Intersect shot ray with inner torso ellipsoid; fall back to radial projection if grazing.
    const float a = (localDir.x * localDir.x) / (rx * rx) +
                    (localDir.y * localDir.y) / (ry * ry) +
                    (localDir.z * localDir.z) / (rz * rz);
    const float b = 2.0f * ((ox * localDir.x) / (rx * rx) +
                            (oy * localDir.y) / (ry * ry) +
                            (oz * localDir.z) / (rz * rz));
    const float c = (ox * ox) / (rx * rx) +
                    (oy * oy) / (ry * ry) +
                    (oz * oz) / (rz * rz) - 1.0f;
    const float disc = b * b - 4.0f * a * c;

    Point surfaceLocal{};
    if (a > 1.0e-6f && disc >= 0.0f) {
        const float sqrtDisc = std::sqrt(disc);
        const float t0 = (-b - sqrtDisc) / (2.0f * a);
        const float t1 = (-b + sqrtDisc) / (2.0f * a);
        const float t = (t0 >= 0.0f) ? t0 : ((t1 >= 0.0f) ? t1 : t0);
        surfaceLocal = Point{
            localHit.x + localDir.x * t,
            localHit.y + localDir.y * t,
            localHit.z + localDir.z * t};
    } else {
        const float q = std::sqrt((std::max)(1.0e-6f,
            (ox * ox) / (rx * rx) + (oy * oy) / (ry * ry) + (oz * oz) / (rz * rz)));
        surfaceLocal = Point{
            ox / q,
            torsoCenterY + oy / q,
            oz / q};
    }

    // Embed needle slightly into the body along the shot direction so the dart seats firmly.
    const float embedDepth = (std::min)(0.06f, 0.25f * (std::min)(rx, rz));
    const Point embedded{
        surfaceLocal.x + localDir.x * embedDepth,
        surfaceLocal.y + localDir.y * embedDepth,
        surfaceLocal.z + localDir.z * embedDepth};

    StuckDartLocalAttachment out{};
    out.localOffset = Point{embedded.x / shrink, embedded.y / shrink, embedded.z / shrink};
    const float shotYaw = std::atan2(normDir.x, normDir.z);
    const float horiz = std::sqrt(normDir.x * normDir.x + normDir.z * normDir.z);
    out.localYaw = shotYaw - actorYawRadians;
    out.localPitch = std::atan2(-normDir.y, (std::max)(horiz, 1.0e-4f));
    return out;
}

inline StuckDartWorldPose computeStuckTranqDartWorldPose(
    const StuckDartLocalAttachment& att,
    Point actorPosition,
    float actorYawRadians,
    float actorShrinkScale = 1.0f) noexcept {
    const float shrink = (std::isfinite(actorShrinkScale) && actorShrinkScale > 0.05f)
                             ? actorShrinkScale
                             : 1.0f;
    const float ca = std::cos(actorYawRadians);
    const float sa = std::sin(actorYawRadians);
    const float lx = att.localOffset.x * shrink;
    const float ly = att.localOffset.y * shrink;
    const float lz = att.localOffset.z * shrink;
    StuckDartWorldPose out{};
    out.worldPosition = Point{
        actorPosition.x + ca * lx + sa * lz,
        actorPosition.y + ly,
        actorPosition.z - sa * lx + ca * lz};
    out.worldYaw = actorYawRadians + att.localYaw;
    out.worldPitch = att.localPitch;
    return out;
}

struct FieldSessionConfig {
    FieldMissionConfig mission{};
    FieldWeaponConfig weapon{};
    WildlifeMissionTuning wildlife{};
    FieldPlayerConfig player{};
    float maxDtSeconds = 0.1f;               // Per-tick dt cap (0 = uncapped; synced with wildlife)
    float timeOfDayHour = 12.0f;             // Exe SPlayer::vtable[22] night-vision hour window (<5 || >18)
    bool hasNightVisionBinocs = false;       // Exe SPlayer::vtable[22] inventory "NightVisionBinocs" (0x005FB12C)
    bool emitWildlifeFootstepAudioCues = false; // Opt-in: emits DinoFootSounds/DinoSplashSounds cues for moving wildlife
    bool includeDefeatedInShotTrace = false; // Forwarded to makeWildlifeShotTarget
    bool freezeSimulationOnMissionEnd = true; // Stops simulation updates once Succeeded or Failed
    bool failOnTargetsExhausted = false;     // Opt-in: fails with TargetsExhausted if unwinnable
    // Authentic Primal Prey mission loop: downed animals are inspected and confirmed
    // (portaled away) rather than auto-ending the mission, and the player must return
    // to the starting spawn portal once objectives are claimed.
    bool requireClaimAndExtract = false;
    float inspectRangeMeters = 8.0f;
    float spawnPortalRadiusMeters = 4.0f;
    Point spawnPortalPosition{};
    bool hasSpawnPortalPosition = false;
    std::function<float(const ShotTraceResult&)> hitMaterialScale;
    bool permanentTranqSleep = false;        // FieldRuntime enables this for every dinosaur in a hunt
};

struct FieldAnimalSpawn {
    ActorId actorId = kInvalidActorId;       // Auto-assigned deterministic unique ID if invalid
    FieldTargetIdentity identity{};          // identity.actorId is always synced to resolved actorId
    Point position{0.0f, 0.0f, 0.0f};
    float yawRadians = 0.0f;
    bool hasInitialVelocity = false;
    Point initialVelocity{0.0f, 0.0f, 0.0f};
    std::uint64_t rngSeed = 0x9E3779B97F4A7C15ull;
    WildlifeSpeciesTuning species{};
    DinosaurCallTimerState callTimer{};      // Optional SDinosaur::vtable[42] call timer state
};

struct FieldPlayerPose {
    bool present = true;
    Point footPosition{0.0f, 0.0f, 0.0f};
    Point eyePosition{0.0f, kDefaultStandEyeHeight, 0.0f};
    Point aimDirection{0.0f, 0.0f, 1.0f};
    bool hasExplicitVelocity = false;
    Point velocity{0.0f, 0.0f, 0.0f};
    GroundStance stance = GroundStance::Standing;
    bool hasVisibilityOverride = false;
    float visibilityOverride = 1.0f;
    bool hasNoiseOverride = false;
    float noiseOverride = 0.0f;
    bool lineOfSightBlocked = false;
    bool coverScentActive = false;           // Equip.sss CoverScent active state
    PlayerFootstepSurface footstepSurface = PlayerFootstepSurface::Default;
    bool inQuicksand = false;
    bool inLava = false;
    float quicksandHeightScale = 1.0f;
    float quicksandSinkDepth = 0.0f;
};

struct FieldDeployment {
    Point position{};
    float yaw = 0.f;
    bool active = false;
};

struct FieldSessionInput {
    FieldPlayerPose player{};
    FieldWeaponInput weapon{};
    bool hasRayOverride = false;
    FieldWeaponRay rayOverride{};
    bool requestExtract = false;
    bool failExtractIfIncomplete = false;
    bool requestAbort = false;
    bool confirmClaimPressed = false;
    bool baitPressed = false;
    bool minePressed = false;
};

struct FieldPlayerState {
    ActorId id = 1u;
    bool present = false;
    bool hasPose = false;
    Point footPosition{0.0f, 0.0f, 0.0f};
    Point eyePosition{0.0f, kDefaultStandEyeHeight, 0.0f};
    Point aimDirection{0.0f, 0.0f, 1.0f};
    Point velocity{0.0f, 0.0f, 0.0f};
    GroundStance stance = GroundStance::Standing;
    float maxHealth = 100.0f;
    float health = 100.0f;
    bool downed = false;
    std::uint32_t hurtState = kPlayerStateUnhurt; // SPlayer::vtable[37]: 0 (unhurt), 4 (>50%), 5 (>25%), 6 (<=25%)
    bool useExternalHurtVoiceGate = false; // True when live audio backend/router supplies 0x518750 isPlaying()
    bool hurtVoicePlaying = false;         // Result of voice->isPlaying() (0x518750) for SPlayer::vtable[36] (0x004B68D0)
    bool hasNightVisionBinocs = false;     // SPlayer::vtable[22] inventory check for "NightVisionBinocs" (0x005FB12C)
    std::uint32_t opticsVisionMode = kPlayerOpticsModeOff; // [player+0x270]: 0 = off, 2 = night vision
    bool coverScentActive = false;
    float damageCooldownRemainingSeconds = 0.0f;
    float type3EffectTimerRemainingSeconds = 0.0f; // SPlayer::vtable[27] (0x004B6093): 30.0f on damageType == 3
    float noiseLevel = 0.0f;
    float visibility = 1.0f;
    float footstepDistanceAccum = 0.0f;
    float footstepTimerSeconds = 0.0f;
    bool footstepAlternate = false;
    PlayerFootstepSurface lastFootstepSurface = PlayerFootstepSurface::Default;
    float quicksandSfxCooldownSeconds = 0.0f;
    bool quicksandSquelchAlternate = false;
    bool wasInQuicksand = false;
    float quicksandDamageAccum = 0.0f;
    std::uint64_t chargeHitsTaken = 0u;
};

struct FieldAnimalState {
    WildlifeAgent agent{};
    WildlifeSpeciesTuning species{};
    FieldTargetIdentity identity{};
    Bounds worldBounds{};
    WildlifeStepResult lastStep{};
    std::uint64_t timesHit = 0u;
    bool awaitingClaim = false;
    bool claimed = false;
    bool portaledAway = false;
    TargetOutcome pendingOutcome = TargetOutcome::Defeated;
};

struct FieldAnimalStepInfo {
    ActorId actorId = kInvalidActorId;
    std::size_t animalIndex = 0u;
    WildlifeBehaviorState previousBehavior = WildlifeBehaviorState::Idle;
    WildlifeBehaviorState newBehavior = WildlifeBehaviorState::Idle;
    bool behaviorChanged = false;
    bool hitByShot = false;
    bool provokedByShot = false;
    bool incapacitatedByShot = false;
    WildlifeStepResult wildlife{};
    Bounds worldBounds{};
};

struct FieldRailTrailInstance {
    std::uint64_t id = 0u;
    Point origin{0.0f, 0.0f, 0.0f};
    Point endPoint{0.0f, 0.0f, 0.0f};
    FieldRailTrailState state{};
};

// Blood-drop decal event emitted by FieldSession::step when SDinosaur::vtable[42]
// (0x0044F08A..0x0044F148) triggers decal spawn helper 0x004500F7.
struct FieldBloodDropEvent {
    ActorId actorId = kInvalidActorId;
    std::size_t animalIndex = 0u;
    Point position{0.0f, 0.0f, 0.0f};
    float scale = 0.0f;
};

// Ground footprint decal event emitted by FieldSession::step on dry dinosaur footsteps
// using Dinosaurs.sss FootPrintScale (100 = full size).
// Exact exe footprint decal spawner VA is not yet in _local_disasm/.
struct FieldFootprintEvent {
    ActorId actorId = kInvalidActorId;
    std::size_t animalIndex = 0u;
    Point position{0.0f, 0.0f, 0.0f};
    float yawRad = 0.0f;
    float scale = 0.0f;
    bool leftFoot = false;
    DinosaurSpecies species = DinosaurSpecies::Unknown;
    bool isHunter = false;
    bool hasCornerHeights = false;
    std::array<float, 4> cornerGroundY{0.0f, 0.0f, 0.0f, 0.0f};
};

// Exact PrimalPrey.exe missionlong objective text (0x004A8F1E..0x004A9680, .rdata 0x005FA674..0x005FA834).
inline std::string formatOriginalMissionObjective(const FieldMissionConfig& cfg, bool complete) {
    if (cfg.specialKind == 1) {
        const std::string sp = (!cfg.objectives.empty() && !cfg.objectives[0].filter.speciesTag.empty())
            ? cfg.objectives[0].filter.speciesTag
            : std::string("Dinosaur");
        if (complete) return "Complete, find more " + sp + " nesting sites for extra earnings.";
        const std::uint32_t qty = !cfg.objectives.empty() ? std::max<std::uint32_t>(1u, cfg.objectives[0].targetCount) : 2u;
        return "FIND " + (qty >= 2u ? std::string("two or more") : std::to_string(qty)) + " " + sp + " nesting sites";
    }
    if (complete) {
        return "Complete, take more trophies for extra earnings.";
    }
    if (cfg.specialKind == 2) {
        return "TRAP a male and a female Styracosaurus";
    }
    if (cfg.specialKind == 3) {
        return "TRAP OR KILL Utahraptor of either sex" + std::string(1, char(10)) + "TRAP Styracosaurus MALES";
    }
    std::string out;
    for (const auto& obj : cfg.objectives) {
        if (obj.role == ObjectiveRole::Prohibited) continue;
        if (!out.empty()) out.push_back(char(10));
        const char* verb = (obj.outcomeReq == ObjectiveOutcomeReq::SedatedOnly)  ? "TRAP "
                         : (obj.outcomeReq == ObjectiveOutcomeReq::DefeatedOnly) ? "KILL "
                                                                                 : "TRAP OR KILL ";
        const std::string sp = !obj.filter.speciesTag.empty() ? obj.filter.speciesTag : std::string("Dinosaur");
        if (!obj.openEnded && obj.targetCount == 1u) {
            const bool startsVowel = !sp.empty() && (sp[0] == 'I' || sp[0] == 'A' || sp[0] == 'E' || sp[0] == 'O' || sp[0] == 'U');
            if (obj.filter.sex == TargetSexReq::Male) {
                out += std::string(verb) + "a MALE " + sp;
            } else if (obj.filter.sex == TargetSexReq::Female) {
                out += std::string(verb) + "a FEMALE " + sp;
            } else {
                out += std::string(verb) + (startsVowel ? "an " : "a ") + sp + " of either sex.";
            }
        } else {
            const char* sexSuf = (obj.filter.sex == TargetSexReq::Male)   ? " MALES"
                               : (obj.filter.sex == TargetSexReq::Female) ? " FEMALES"
                                                                          : " of either sex.";
            out += std::string(verb) + sp + sexSuf;
            if (!obj.openEnded && obj.targetCount > 1u) out += ", two or more";
        }
    }
    if (out.empty()) {
        out = !cfg.missionName.empty() ? cfg.missionName : cfg.missionId;
    }
    return out;
}

enum class ClaimFeedbackKind : std::uint8_t {
    None = 0u,
    CantClaimMore = 1u, // screens.scr:cantclaimthat (0x00473184, 5000 ms)
    NoItem = 2u,        // screens.scr:noitemdialog (0x00473275)
    CantTake = 3u,      // screens.scr:canttakedialog (0x004733AB)
};

struct FieldSessionStepResult {
    std::uint64_t tickIndex = 0u;
    float clampedDtSeconds = 0.0f;
    double elapsedSeconds = 0.0;
    bool simulationFrozen = false;
    bool missionActive = true;
    MissionStatus missionStatus = MissionStatus::Active;
    MissionFailureReason missionFailureReason = MissionFailureReason::None;
    bool missionStatusChanged = false;
    bool missionTimeExpired = false;
    FieldWeaponStepResult weapon{};
    bool aiming = false;
    float aimBlend = 0.0f;
    float effectiveZoom = 1.0f;
    float lookSensitivityScale = 1.0f;
    bool showWeaponViewmodel = true;
    bool showShrinkBeam = false;
    bool weaponLoopSoundActive = false;
    const char* weaponLoopSoundName = nullptr;
    bool railTrailSpawned = false;
    std::size_t activeRailTrailCount = 0u;
    float crosshairRangeMeters = kCrosshairDefaultRange;
    bool crosshairRangeUpdateDue = false;
    bool inspectingDownedAnimal = false;
    ActorId inspectedAnimalId = kInvalidActorId;
    std::string inspectedSpecies;
    float inspectedWeightLbs = 0.0f;
    TargetSex inspectedSex = TargetSex::Unknown;
    std::int64_t inspectedReward = 0;
    bool inspectedWasTranq = false;
    bool animalClaimedThisTick = false;
    ActorId claimedAnimalId = kInvalidActorId;
    ClaimFeedbackKind claimFeedback = ClaimFeedbackKind::None;
    bool extractionReady = false;
    std::string missionObjectiveText; // PrimalPrey.exe 0x004A8F1E / 0x005FA674..0x005FA834
    float distanceToSpawnPortalMeters = 0.0f;
    Point spawnPortalPosition{};
    bool showPortalPrompt = false;
    bool extractedAtSpawnPortal = false;
    bool shotHitAnimal = false;
    std::size_t hitAnimalIndex = kInvalidShotTargetIndex;
    ActorId hitAnimalId = kInvalidActorId;
    WildlifeShotImpact wildlifeShotImpact{};
    bool objectiveEventSubmitted = false;
    TargetEventResult objectiveEvent{};
    bool anyChargeContact = false;
    float playerDamageTaken = 0.0f;
    bool playerDownedThisTick = false;
    float playerHealth = 100.0f;
    bool playerDowned = false;
    std::uint32_t playerHurtState = kPlayerStateUnhurt;
    std::uint32_t opticsVisionMode = kPlayerOpticsModeOff;
    bool nightVisionActive = false;
    FieldPlayerHurtFlashEvent hurtFlash{};
    std::vector<FieldAnimalStepInfo> animalSteps;
    std::vector<FieldAudioCueEvent> audioCues;
    std::vector<FieldBloodDropEvent> bloodDrops;
    std::vector<FieldFootprintEvent> footprints;
};

struct FieldNoWorldOcclusion {
    WorldOcclusionHit operator()(Point /*origin*/,
                                 Point /*unitDirection*/,
                                 float /*maxDistance*/) const noexcept {
        return WorldOcclusionHit{};
    }
};

// Walk-runtime adapter: builds FieldPlayerPose from pp::GroundWalkState.
inline FieldPlayerPose makeFieldPlayerPose(const GroundWalkState& walkState,
                                           bool hasExplicitVelocity = false,
                                           Point velocity = Point{0.0f, 0.0f, 0.0f}) {
    const FlyBasis basis = groundWalkBasis(walkState);
    FieldPlayerPose pose{};
    pose.present = true;
    pose.footPosition = groundWalkFootPosition(walkState);
    pose.eyePosition = groundWalkEyePosition(walkState);
    pose.aimDirection = Point{basis.forward.x, basis.forward.y, basis.forward.z};
    pose.hasExplicitVelocity = hasExplicitVelocity;
    pose.velocity = velocity;
    pose.stance = walkState.stance;
    return pose;
}

// Walk-runtime adapter: builds FieldPlayerPose from ZoneWalkFrame / WalkController foot + CameraPose.
inline FieldPlayerPose makeFieldPlayerPose(Point footPosition,
                                           const CameraPose& cameraPose,
                                           GroundStance stance = GroundStance::Standing,
                                           bool hasExplicitVelocity = false,
                                           Point velocity = Point{0.0f, 0.0f, 0.0f},
                                           PlayerFootstepSurface footstepSurface =
                                               PlayerFootstepSurface::Default) noexcept {
    FieldPlayerPose pose{};
    pose.present = true;
    pose.footPosition = footPosition;
    pose.eyePosition = cameraPose.eye;
    pose.aimDirection = cameraPose.lookDirection;
    pose.hasExplicitVelocity = hasExplicitVelocity;
    pose.velocity = velocity;
    pose.stance = stance;
    pose.footstepSurface = footstepSurface;
    return pose;
}

namespace detail {
namespace field_session {

inline constexpr double kMoveSpeedNoiseEpsilon = 1.0e-4;
inline constexpr ActorId kFirstAutoActorId = 100u;

inline double sanitizeNonNegativeD(float value) noexcept {
    const double d = static_cast<double>(value);
    return (std::isfinite(d) && d > 0.0) ? d : 0.0;
}

inline float safeNarrowF(double value) noexcept {
    return detail::shot_trace::safeNarrowF(value);
}

inline Point sanitizePoint(Point p) noexcept {
    return detail::wildlife::sanitizePoint(p);
}

inline float resolveClampedDt(float dtSeconds,
                              float sessionMaxDt,
                              float wildlifeMaxDt) noexcept {
    double dt = sanitizeNonNegativeD(dtSeconds);
    const double sCap = sanitizeNonNegativeD(sessionMaxDt);
    const double wCap = sanitizeNonNegativeD(wildlifeMaxDt);
    if (sCap > 0.0 && dt > sCap) {
        dt = sCap;
    }
    if (wCap > 0.0 && dt > wCap) {
        dt = wCap;
    }
    return safeNarrowF(dt);
}

inline GroundStance sanitizeStance(GroundStance stance) noexcept {
    if (stance == GroundStance::Crouching || stance == GroundStance::Sprinting) {
        return stance;
    }
    return GroundStance::Standing;
}

inline float computePlayerVisibility(const FieldPlayerPose& pose,
                                     const FieldPlayerConfig& cfg) noexcept {
    if (pose.hasVisibilityOverride) {
        return safeNarrowF(sanitizeNonNegativeD(pose.visibilityOverride));
    }
    switch (sanitizeStance(pose.stance)) {
        case GroundStance::Crouching:
            return safeNarrowF(sanitizeNonNegativeD(cfg.crouchVisibility));
        case GroundStance::Sprinting:
            return safeNarrowF(sanitizeNonNegativeD(cfg.sprintVisibility));
        case GroundStance::Standing:
            return safeNarrowF(sanitizeNonNegativeD(cfg.standVisibility));
    }
    return safeNarrowF(sanitizeNonNegativeD(cfg.standVisibility));
}

inline float computePlayerNoise(const FieldPlayerPose& pose,
                                Point resolvedVelocity,
                                const FieldPlayerConfig& cfg) noexcept {
    if (pose.hasNoiseOverride) {
        return safeNarrowF(sanitizeNonNegativeD(pose.noiseOverride));
    }
    const double horizSpeed = std::hypot(
        static_cast<double>(resolvedVelocity.x),
        static_cast<double>(resolvedVelocity.z));
    if (!std::isfinite(horizSpeed) || horizSpeed <= kMoveSpeedNoiseEpsilon) {
        return safeNarrowF(sanitizeNonNegativeD(cfg.idleNoise));
    }
    switch (sanitizeStance(pose.stance)) {
        case GroundStance::Crouching:
            return safeNarrowF(sanitizeNonNegativeD(cfg.crouchMoveNoise));
        case GroundStance::Sprinting:
            return safeNarrowF(sanitizeNonNegativeD(cfg.sprintMoveNoise));
        case GroundStance::Standing:
            return safeNarrowF(sanitizeNonNegativeD(cfg.walkMoveNoise));
    }
    return safeNarrowF(sanitizeNonNegativeD(cfg.walkMoveNoise));
}

} // namespace field_session
} // namespace detail

// Deterministic reusable playable field-hunt simulation session.
class FieldSession {
public:
    explicit FieldSession(FieldSessionConfig config,
                          std::vector<FieldAnimalSpawn> initialAnimals = {})
        : config_(prepareConfig(std::move(config))),
          initialAnimals_(std::move(initialAnimals)),
          weaponConfig_(config_.weapon),
          tracker_(config_.mission) {
        reset();
    }

    // Restores initial mission, player, weapon, and animal state for deterministic replay.
    void reset() {
        tickCount_ = 0u;
        nextAutoActorId_ = detail::field_session::kFirstAutoActorId;
        rejectedInitialSpawns_ = 0u;

        weaponConfig_ = config_.weapon;
        weaponState_ = makeFieldWeaponState(weaponConfig_);
        crosshairState_ = FieldCrosshairState{};
        deployableEquipment_ = DeployableEquipmentState{};
        deployments_ = {};
        mineDelay_ = 0.f;
        placementSeed_ = initialAnimals_.empty() ? 1u : initialAnimals_.front().rngSeed;
        spawnPortalInitialized_ = false;
        nightVisionItemState_ = NightVisionItemState{};
        weaponLoopSoundActive_ = false;
        weaponLoopSoundName_ = nullptr;
        railTrails_.clear();
        nextRailTrailId_ = 1u;
        tracker_.reset();

        player_ = FieldPlayerState{};
        player_.id = (config_.player.actorId != kInvalidActorId) ? config_.player.actorId : 1u;
        player_.maxHealth = detail::field_session::safeNarrowF(
            detail::field_session::sanitizeNonNegativeD(config_.player.maxHealth));
        player_.health = player_.maxHealth;
        player_.hurtState = kPlayerStateUnhurt;
        player_.hasNightVisionBinocs = config_.hasNightVisionBinocs;
        player_.opticsVisionMode = kPlayerOpticsModeOff;
        player_.downed = false;
        player_.damageCooldownRemainingSeconds = 0.0f;
        player_.type3EffectTimerRemainingSeconds = 0.0f;

        animals_.clear();
        animals_.reserve(initialAnimals_.size());
        for (const FieldAnimalSpawn& spawn : initialAnimals_) {
            if (addAnimal(spawn) == kInvalidActorId) {
                ++rejectedInitialSpawns_;
            }
        }
    }

    bool isValid() const noexcept {
        return tracker_.isValid() &&
               isValidFieldWeaponConfig(weaponConfig_) &&
               rejectedInitialSpawns_ == 0u;
    }

    std::size_t rejectedInitialSpawns() const noexcept { return rejectedInitialSpawns_; }
    bool isActive() const noexcept { return tracker_.status() == MissionStatus::Active; }
    MissionStatus missionStatus() const noexcept { return tracker_.status(); }
    MissionFailureReason missionFailureReason() const noexcept { return tracker_.failureReason(); }
    const std::string& missionFailureDetail() const noexcept { return tracker_.failureDetail(); }
    double elapsedSeconds() const noexcept { return tracker_.elapsedSeconds(); }
    std::uint64_t tickCount() const noexcept { return tickCount_; }

    const FieldSessionConfig& config() const noexcept { return config_; }
    void setPlayerHurtVoicePlaying(bool playing, bool enableGate = true) noexcept {
        player_.useExternalHurtVoiceGate = enableGate;
        player_.hurtVoicePlaying = playing;
    }

    const FieldPlayerState& player() const noexcept { return player_; }
    const FieldWeaponConfig& weaponConfig() const noexcept { return weaponConfig_; }
    const FieldWeaponState& weaponState() const noexcept { return weaponState_; }
    std::int32_t weaponDisplayCount() const noexcept {
        return fieldWeaponDisplayCount(weaponState_, weaponConfig_);
    }
    std::int32_t weaponMaxAmmoDisplay() const noexcept {
        return fieldWeaponMaxAmmoDisplay(weaponConfig_);
    }
    const FieldCrosshairState& crosshairState() const noexcept { return crosshairState_; }
    const std::vector<FieldRailTrailInstance>& activeRailTrails() const noexcept {
        return railTrails_;
    }
    void setCrosshairAttachments(bool binocActive, bool scopeActive) noexcept {
        crosshairState_.binocActive = binocActive;
        crosshairState_.scopeActive = scopeActive;
        updateNightVisionMode();
    }

    void setTimeOfDayHour(float hour) noexcept {
        config_.timeOfDayHour = hour;
        updateNightVisionMode();
    }

    float timeOfDayHour() const noexcept { return config_.timeOfDayHour; }

    void setHasNightVisionBinocs(bool owned) noexcept {
        config_.hasNightVisionBinocs = owned;
        player_.hasNightVisionBinocs = owned;
        updateNightVisionMode();
    }

    bool hasNightVisionBinocs() const noexcept { return player_.hasNightVisionBinocs; }

    std::uint32_t opticsVisionMode() const noexcept { return player_.opticsVisionMode; }

    bool isBinocNightVisionActive() const noexcept {
        return player_.opticsVisionMode == kPlayerOpticsModeNightVision;
    }

    bool isNightVisionActive() const noexcept {
        return isBinocNightVisionActive() ||
               nightVisionItemState_.active;
    }

    // Exe parity: SDENightVision ctor (0x00442860..0x0044291C, vt=0x005C1C24),
    // vtable[13] (0x0044291D..0x004429DD), and vtable[18] (0x004429DE..0x00442A57).
    const NightVisionItemState& nightVisionItemState() const noexcept {
        return nightVisionItemState_;
    }

    void setNightVisionItemEffectHandle(std::int32_t handle) noexcept {
        nightVisionItemState_.effectHandle = handle;
    }

    NightVisionToggleResult toggleNightVisionItemState(
        std::int32_t activatedEffectHandle = kInvalidNightVisionEffectHandle) noexcept {
        return toggleNightVisionItem(nightVisionItemState_, activatedEffectHandle);
    }

    bool deactivateNightVisionItemState() noexcept {
        return deactivateNightVisionItem(nightVisionItemState_);
    }

    void setCrosshairBarInputs(std::int32_t styleFlagB8,
                               std::int32_t valueA4,
                               std::int32_t valueBC) noexcept {
        crosshairState_.barStyleFlagB8 = styleFlagB8;
        crosshairState_.barValueA4 = valueA4;
        crosshairState_.barValueBC = valueBC;
    }

    void setDinosaurTickGateEnabled(bool enabled) noexcept {
        config_.wildlife.enableDinosaurTickGate = enabled;
    }

    bool dinosaurTickGateEnabled() const noexcept {
        return config_.wildlife.enableDinosaurTickGate;
    }

    CrosshairBarFrames crosshairBarFrames() const noexcept {
        return crosshairState_.barFrames();
    }

    const auto& deployments() const noexcept { return deployments_; }
    const DeployableEquipmentState& deployableEquipment() const noexcept {
        return deployableEquipment_;
    }

    DinoBaitDeployResult deployDinoBait(std::uintptr_t spawnedInstance,
                                        bool decrementRemaining = true) noexcept {
        return deployableEquipment_.deployDinoBait(spawnedInstance, decrementRemaining);
    }

    bool reclaimDinoBait(std::uintptr_t reclaimedInstance) noexcept {
        return deployableEquipment_.reclaimDinoBait(reclaimedInstance);
    }

    StasisMineDeployResult deployStasisMine(std::uintptr_t spawnedInstance) noexcept {
        return deployableEquipment_.deployStasisMine(spawnedInstance);
    }

    bool reclaimStasisMine() noexcept {
        return deployableEquipment_.reclaimStasisMine();
    }

    void setWeaponExeState(std::int16_t exeWeaponState, std::uint32_t exeWeaponFlags) noexcept {
        weaponState_.exeWeaponState = exeWeaponState;
        weaponState_.exeWeaponFlags = exeWeaponFlags;
    }
    const std::vector<FieldAnimalState>& animals() const noexcept { return animals_; }
    std::vector<FieldAnimalState>& mutableAnimals() noexcept { return animals_; }
    const FieldMissionTracker& missionTracker() const noexcept { return tracker_; }

    HuntSummary summary() const { return tracker_.summary(); }

    // Adds an animal to the session. Returns assigned ActorId, or kInvalidActorId on ID collision.
    ActorId addAnimal(const FieldAnimalSpawn& spawn) {
        ActorId assignedId = spawn.actorId;
        if (assignedId == kInvalidActorId) {
            assignedId = allocateActorId();
            if (assignedId == kInvalidActorId) {
                return kInvalidActorId;
            }
        } else if (assignedId == player_.id || hasAnimalId(assignedId)) {
            return kInvalidActorId;
        }

        FieldAnimalState state{};
        state.species = spawn.species;
        state.species.emitFootstepAudioCues =
            state.species.emitFootstepAudioCues || config_.emitWildlifeFootstepAudioCues;
        if (config_.permanentTranqSleep) {
            state.species.permanentSleep = true;
            state.species.sleepDurationSeconds = 0.0f;
        }
        state.agent = makeWildlifeAgent(
            assignedId,
            spawn.position,
            spawn.yawRadians,
            spawn.rngSeed,
            config_.permanentTranqSleep ? state.species : spawn.species,
            config_.wildlife);
        if (spawn.hasInitialVelocity &&
            state.agent.vitals.status == ActorVitalStatus::Awake) {
            state.agent.velocity = detail::field_session::sanitizePoint(spawn.initialVelocity);
        }
        state.agent.callTimer = spawn.callTimer;
        state.identity = spawn.identity;
        state.identity.actorId = assignedId;
        state.worldBounds = wildlifeWorldBounds(state.agent, state.species);
        animals_.push_back(std::move(state));
        return assignedId;
    }

    // Grounds all animals onto terrain via the walk/zone ground sampler and refreshes world bounds.
    template <typename GroundSampler>
    std::vector<GroundRejectReason> placeAnimals(const GroundSampler& groundSampler) {
        std::vector<GroundRejectReason> reasons;
        reasons.reserve(animals_.size());
        for (FieldAnimalState& animal : animals_) {
            const Point savedVelocity = animal.agent.velocity;
            const GroundRejectReason reason = placeWildlifeAgent(
                animal.agent, animal.species, config_.wildlife, groundSampler);
            if (reason == GroundRejectReason::None &&
                animal.agent.vitals.status == ActorVitalStatus::Awake) {
                animal.agent.velocity = savedVelocity;
            }
            animal.worldBounds = wildlifeWorldBounds(animal.agent, animal.species);
            reasons.push_back(reason);
        }
        return reasons;
    }

    const FieldAnimalState* findAnimal(ActorId id) const noexcept {
        for (const FieldAnimalState& animal : animals_) {
            if (animal.agent.id == id) {
                return &animal;
            }
        }
        return nullptr;
    }

    FieldAnimalState* findMutableAnimal(ActorId id) noexcept {
        for (FieldAnimalState& animal : animals_) {
            if (animal.agent.id == id) {
                return &animal;
            }
        }
        return nullptr;
    }

    // Builds current moving-target descriptors (world AABB + velocity) for shot traces or debug UI.
    std::vector<ShotActorTarget> buildShotTargets() const {
        std::vector<ShotActorTarget> targets;
        targets.reserve(animals_.size());
        for (const FieldAnimalState& animal : animals_) {
            targets.push_back(makeWildlifeShotTarget(
                animal.agent, animal.species, config_.includeDefeatedInShotTrace));
            if (animal.portaledAway) targets.back().active = false;
        }
        return targets;
    }

    // Equips a new weapon configuration. Returns false without modifying state if config is invalid.
    bool setWeapon(const FieldWeaponConfig& config, bool resetState = true) noexcept {
        if (!isValidFieldWeaponConfig(config)) {
            return false;
        }
        weaponConfig_ = config;
        if (resetState) {
            weaponState_ = makeFieldWeaponState(weaponConfig_);
        } else {
            cancelFieldWeaponReload(weaponState_);
            resetFieldWeaponInputEdges(weaponState_);
            normalizeFieldWeaponState(weaponState_, weaponConfig_);
        }
        return true;
    }

    bool setWeapon(const FieldWeaponConfig& config, const FieldWeaponState& state) noexcept {
        if (!isValidFieldWeaponConfig(config)) {
            return false;
        }
        weaponConfig_ = config;
        weaponState_ = state;
        resetFieldWeaponInputEdges(weaponState_);
        normalizeFieldWeaponState(weaponState_, weaponConfig_);
        return true;
    }

    // Updates live wildlife wind vector using SWeather::vtable[1] mph->m/s constants.
    void setWindFromMphAndDeg(double windMph, double windDirDeg) noexcept {
        setWildlifeWindFromMphAndDeg(config_.wildlife, windMph, windDirDeg);
    }

    // Opt-in toggle for PlayerSounds footstep/quicksand slots 0..8 (0x004B0BB0..0x004B115E).
    void setEmitFootstepAudioCues(bool enabled) noexcept {
        config_.player.emitFootstepAudioCues = enabled;
    }

    // Opt-in toggle for dinosaur FootSound/SplashSound cues (0x0044A430..0x0044A5F7).
    void setEmitWildlifeFootstepAudioCues(bool enabled) noexcept {
        config_.emitWildlifeFootstepAudioCues = enabled;
        for (FieldAnimalState& animal : animals_) {
            animal.species.emitFootstepAudioCues = enabled;
        }
        for (FieldAnimalSpawn& spawn : initialAnimals_) {
            spawn.species.emitFootstepAudioCues = enabled;
        }
    }

    bool emitWildlifeFootstepAudioCues() const noexcept {
        return config_.emitWildlifeFootstepAudioCues;
    }

    // Aim/zoom helpers for walk runtime look scaling and camera projection.
    float effectiveZoom() const noexcept { return weaponState_.effectiveZoom; }

    float lookSensitivityScale() const noexcept {
        return computeAimLookSensitivityScale(weaponState_.effectiveZoom);
    }

    float zoomedVerticalFovRadians(float baseVerticalFovRadians) const noexcept {
        return computeZoomedVerticalFovRadians(
            baseVerticalFovRadians, weaponState_.effectiveZoom);
    }

    PerspectiveParams zoomedPerspective(const PerspectiveParams& basePerspective) const noexcept {
        PerspectiveParams out = basePerspective;
        out.verticalFovRadians = zoomedVerticalFovRadians(basePerspective.verticalFovRadians);
        return out;
    }

    bool completeExtraction(bool failIfIncomplete = false) {
        return !config_.requireClaimAndExtract && tracker_.completeExtraction(failIfIncomplete);
    }

    bool abortMission(std::string detail = "mission aborted") {
        return tracker_.failMission(MissionFailureReason::Aborted, std::move(detail));
    }

    // Advances player pose/stimuli, weapon aim/fire/swept shot, wildlife reaction/motion,
    // charge contact damage, objective tracking, and mission clock by one deterministic tick.
    // PLACEHOLDER: pending PrimalPrey.exe parity — shell simulation tick ordering, player stimulus derivation, and charge-contact damage rules.
    template <typename GroundSampler,
              typename WorldOccluder = FieldNoWorldOcclusion,
              typename SightChecker = WildlifeAlwaysClearSight>
    FieldSessionStepResult step(const FieldSessionInput& input,
                                float dtSeconds,
                                const GroundSampler& groundSampler,
                                WorldOccluder&& worldOccluder = WorldOccluder{},
                                const SightChecker& sightChecker = SightChecker{}) {
        namespace dfs = detail::field_session;

        FieldSessionStepResult result{};
        const MissionStatus prevMissionStatus = tracker_.status();
        const float clampedDt =
            dfs::resolveClampedDt(dtSeconds, config_.maxDtSeconds, config_.wildlife.maxDtSeconds);
        result.clampedDtSeconds = clampedDt;

        if (prevMissionStatus != MissionStatus::Active && config_.freezeSimulationOnMissionEnd) {
            result.tickIndex = tickCount_;
            result.elapsedSeconds = tracker_.elapsedSeconds();
            result.simulationFrozen = true;
            result.missionActive = false;
            result.missionStatus = prevMissionStatus;
            result.missionFailureReason = tracker_.failureReason();
            result.aiming = weaponState_.aiming;
            result.aimBlend = weaponState_.aimBlend;
            result.effectiveZoom = weaponState_.effectiveZoom;
            result.lookSensitivityScale = lookSensitivityScale();
            result.showWeaponViewmodel = crosshairState_.showWeaponViewmodel();
            result.weaponLoopSoundActive = weaponLoopSoundActive_;
            result.weaponLoopSoundName = weaponLoopSoundName_;
            result.activeRailTrailCount = railTrails_.size();
            result.crosshairRangeMeters = crosshairState_.rangeMeters;
            result.playerHealth = player_.health;
            result.playerDowned = player_.downed;
            result.opticsVisionMode = player_.opticsVisionMode;
            result.nightVisionActive = isNightVisionActive();
            return result;
        }

        const std::uint64_t currentTick = tickCount_;
        ++tickCount_;
        result.tickIndex = tickCount_;

        // Advance active SRailTrail instances (vtable[24], 0x00464520: 100 ms / 11 frames)
        // and prune expired trails before spawning any new railgun shot trail this tick.
        if (clampedDt > 0.0f && !railTrails_.empty()) {
            std::size_t writeIdx = 0u;
            for (std::size_t readIdx = 0u; readIdx < railTrails_.size(); ++readIdx) {
                FieldRailTrailInstance& trail = railTrails_[readIdx];
                trail.state.advanceSeconds(clampedDt);
                if (!trail.state.expired) {
                    if (writeIdx != readIdx) {
                        railTrails_[writeIdx] = trail;
                    }
                    ++writeIdx;
                }
            }
            railTrails_.resize(writeIdx);
        }

        // Update SPlayer::vtable[22] night-vision mode state for this tick.
        updateNightVisionMode();

        // 1. Explicit mission abort short-circuits before modifying world state.
        if (input.requestAbort && tracker_.status() == MissionStatus::Active) {
            tracker_.failMission(MissionFailureReason::Aborted, "mission aborted by player");
            if (config_.freezeSimulationOnMissionEnd) {
                populateStepSummary(result, prevMissionStatus);
                return result;
            }
        }

        // 2. Update per-tick player state, derived velocity, noise, and visibility.
        if (player_.damageCooldownRemainingSeconds > 0.0f && clampedDt > 0.0f) {
            const double nextCd =
                static_cast<double>(player_.damageCooldownRemainingSeconds) -
                static_cast<double>(clampedDt);
            player_.damageCooldownRemainingSeconds =
                nextCd > 0.0 ? dfs::safeNarrowF(nextCd) : 0.0f;
        }
        if (player_.type3EffectTimerRemainingSeconds > 0.0f && clampedDt > 0.0f) {
            const double nextType3 =
                static_cast<double>(player_.type3EffectTimerRemainingSeconds) -
                static_cast<double>(clampedDt);
            player_.type3EffectTimerRemainingSeconds =
                nextType3 > 0.0 ? dfs::safeNarrowF(nextType3) : 0.0f;
        }

        const Point prevFootPos = player_.footPosition;
        const bool hadPrevPose = player_.hasPose;
        const Point nextFootPos = dfs::sanitizePoint(input.player.footPosition);
        const Point nextEyePos = dfs::sanitizePoint(input.player.eyePosition);

        Point resolvedVelocity{0.0f, 0.0f, 0.0f};
        if (input.player.hasExplicitVelocity) {
            resolvedVelocity = dfs::sanitizePoint(input.player.velocity);
        } else if (hadPrevPose && clampedDt > 0.0f) {
            const double invDt = 1.0 / static_cast<double>(clampedDt);
            resolvedVelocity = Point{
                dfs::safeNarrowF((static_cast<double>(nextFootPos.x) - static_cast<double>(prevFootPos.x)) * invDt),
                dfs::safeNarrowF((static_cast<double>(nextFootPos.y) - static_cast<double>(prevFootPos.y)) * invDt),
                dfs::safeNarrowF((static_cast<double>(nextFootPos.z) - static_cast<double>(prevFootPos.z)) * invDt),
            };
        }

        player_.present = input.player.present;
        player_.footPosition = nextFootPos;
        player_.eyePosition = nextEyePos;
        player_.velocity = resolvedVelocity;
        player_.stance = dfs::sanitizeStance(input.player.stance);
        player_.hasPose = true;

        double aimUx = 0.0;
        double aimUy = 0.0;
        double aimUz = 0.0;
        if (detail::shot_trace::tryNormalizeDirection(
                input.player.aimDirection, aimUx, aimUy, aimUz)) {
            player_.aimDirection = Point{
                dfs::safeNarrowF(aimUx),
                dfs::safeNarrowF(aimUy),
                dfs::safeNarrowF(aimUz),
            };
        } else {
            player_.aimDirection = Point{0.0f, 0.0f, 0.0f};
        }

        player_.visibility = dfs::computePlayerVisibility(input.player, config_.player);
        player_.noiseLevel = dfs::computePlayerNoise(input.player, resolvedVelocity, config_.player);

        // Emit opt-in PlayerSounds footsteps (slots 0..7) or quicksand (slot 8) and optional
        // dry footprint_hunter.stx decals on horizontal travel.
        if ((config_.player.emitFootstepAudioCues || config_.player.emitHunterFootprints) &&
            hadPrevPose && input.player.present && !player_.downed) {
            const double dx = static_cast<double>(nextFootPos.x) - static_cast<double>(prevFootPos.x);
            const double dz = static_cast<double>(nextFootPos.z) - static_cast<double>(prevFootPos.z);
            const double horizDist = std::hypot(dx, dz);
            const bool movingHoriz = std::isfinite(horizDist) && horizDist > 1.0e-4;
            bool emitStep = false;
            if (config_.player.useOriginalTimedFootsteps) {
                // Exact PrimalPrey.exe SPlayer::UpdateFootsteps (0x004B181E..0x004B1872):
                //   IsRunning() -> 333ms (0x14d), Walking -> 500ms (0x1f4), Crouching -> * 1.5f.
                if (movingHoriz && !input.player.inQuicksand &&
                    input.player.footstepSurface != PlayerFootstepSurface::Quicksand &&
                    clampedDt > 0.0) {
                    const double horizSpeed = horizDist / clampedDt;
                    const bool isCrouching = (player_.stance == GroundStance::Crouching);
                    // Base run is 10 m/s (6 m/s crouched), walktoggle is 5 m/s (3 m/s crouched).
                    const double runThreshold = isCrouching ? 4.5 : 7.5;
                    const bool isRunning = (horizSpeed >= runThreshold);
                    double intervalSec = isRunning ? 0.333 : 0.500;
                    if (isCrouching) {
                        intervalSec *= 1.5;
                    }
                    if (input.player.footstepSurface != player_.lastFootstepSurface) {
                        // Avoid rapid double-firing when crossing dry/water surface edges.
                        const float maxCarry = dfs::safeNarrowF(intervalSec * 0.55);
                        if (player_.footstepTimerSeconds > maxCarry) {
                            player_.footstepTimerSeconds = maxCarry;
                        }
                        player_.lastFootstepSurface = input.player.footstepSurface;
                    }
                    const double nextTimer = static_cast<double>(player_.footstepTimerSeconds) + clampedDt;
                    if (nextTimer >= intervalSec) {
                        emitStep = true;
                        player_.footstepTimerSeconds = dfs::safeNarrowF(std::fmod(nextTimer, intervalSec));
                    } else {
                        player_.footstepTimerSeconds = dfs::safeNarrowF(nextTimer);
                    }
                } else {
                    player_.footstepTimerSeconds = 0.0f;
                }
            } else if (std::isfinite(config_.player.footstepStrideMeters) &&
                       config_.player.footstepStrideMeters > 0.0f && movingHoriz) {
                double strideMult = 1.0;
                if (player_.stance == GroundStance::Crouching &&
                    std::isfinite(config_.player.crouchFootstepStrideMultiplier) &&
                    config_.player.crouchFootstepStrideMultiplier > 0.0f) {
                    strideMult = static_cast<double>(config_.player.crouchFootstepStrideMultiplier);
                } else if (player_.stance == GroundStance::Sprinting &&
                           std::isfinite(config_.player.sprintFootstepStrideMultiplier) &&
                           config_.player.sprintFootstepStrideMultiplier > 0.0f) {
                    strideMult = static_cast<double>(config_.player.sprintFootstepStrideMultiplier);
                }
                const double stride = static_cast<double>(config_.player.footstepStrideMeters) * strideMult;
                if (std::isfinite(stride) && stride > 0.0) {
                    const double accum = static_cast<double>(player_.footstepDistanceAccum) + horizDist;
                    if (accum >= stride) {
                        emitStep = true;
                        player_.footstepDistanceAccum = dfs::safeNarrowF(std::fmod(accum, stride));
                    } else {
                        player_.footstepDistanceAccum = dfs::safeNarrowF(accum);
                    }
                }
            }
            if (emitStep) {
                if (config_.player.emitFootstepAudioCues) {
                    FieldAudioCueEvent footstepCue{};
                    footstepCue.actorId = player_.id;
                    footstepCue.position = player_.footPosition;
                    footstepCue.soundGroup = kPlayerSoundGroup;
                    footstepCue.soundSlot = selectPlayerFootstepSoundSlot(
                        input.player.footstepSurface, player_.footstepAlternate);
                    footstepCue.gainScale = computeAlternatingFootstepGain(player_.footstepAlternate);
                    const std::string_view footstepName = resolvePlayerSoundName(footstepCue.soundSlot);
                    if (!footstepName.empty()) {
                        footstepCue.soundName = footstepName.data();
                    }
                    result.audioCues.push_back(footstepCue);
                }
                if (config_.player.emitHunterFootprints &&
                    input.player.footstepSurface != PlayerFootstepSurface::Water &&
                    input.player.footstepSurface != PlayerFootstepSurface::Quicksand &&
                    std::isfinite(config_.player.hunterFootprintScale) &&
                    config_.player.hunterFootprintScale > 0.0f) {
                    FieldFootprintEvent fp{};
                    fp.actorId = player_.id;
                    fp.animalIndex = kInvalidShotTargetIndex;
                    fp.position = player_.footPosition;
                    fp.yawRad = std::atan2(input.player.aimDirection.x, input.player.aimDirection.z);
                    if (!std::isfinite(fp.yawRad)) {
                        fp.yawRad = 0.0f;
                    }
                    fp.scale = config_.player.hunterFootprintScale;
                    fp.leftFoot = player_.footstepAlternate;
                    fp.species = DinosaurSpecies::Unknown;
                    fp.isHunter = true;
                    result.footprints.push_back(fp);
                }
                player_.footstepAlternate = !player_.footstepAlternate;
            }
        }

        // 2b. Quicksand hazard: intermittent low-frequency squelch bursts every ~1.15-1.35s
        // while sinking (matching OBS Dec 26 recording), stopping cleanly on exit/death,
        // plus binary-accurate damage once sunk past depth threshold.
        const bool inQuicksandActive = input.player.present && !player_.downed && input.player.inQuicksand;
        auto emitQuicksandSquelch = [&](bool stopCue) {
            FieldAudioCueEvent qsCue{};
            qsCue.actorId = player_.id;
            qsCue.position = player_.footPosition;
            qsCue.soundGroup = kPlayerSoundGroup;
            qsCue.soundSlot = kPlayerQuicksandSoundSlot;
            const std::string_view qsName = resolvePlayerSoundName(kPlayerQuicksandSoundSlot);
            if (!qsName.empty()) {
                qsCue.soundName = qsName.data();
            }
            qsCue.looping = false;
            qsCue.stopLoop = stopCue;
            if (!stopCue) {
                qsCue.gainScale = kQuicksandSquelchGain;
                qsCue.pitchScale = player_.quicksandSquelchAlternate
                                       ? kQuicksandSquelchPitchHigh
                                       : kQuicksandSquelchPitchLow;
                player_.quicksandSquelchAlternate = !player_.quicksandSquelchAlternate;
                player_.quicksandSfxCooldownSeconds = player_.quicksandSquelchAlternate
                                                          ? kQuicksandSquelchIntervalMinSec
                                                          : kQuicksandSquelchIntervalMaxSec;
            }
            result.audioCues.push_back(qsCue);
        };
        if (inQuicksandActive && !player_.wasInQuicksand) {
            emitQuicksandSquelch(false);
            player_.wasInQuicksand = true;
        } else if (!inQuicksandActive && player_.wasInQuicksand) {
            emitQuicksandSquelch(true);
            player_.wasInQuicksand = false;
        } else if (inQuicksandActive) {
            player_.quicksandSfxCooldownSeconds -= static_cast<float>(clampedDt);
            if (player_.quicksandSfxCooldownSeconds <= 0.0f) {
                emitQuicksandSquelch(false);
            }
        }
        const bool inLavaActive = input.player.present && !player_.downed && input.player.inLava;
        if (inQuicksandActive || inLavaActive) {
            // Exact PrimalPrey.exe 0x004A53E2..0x004A5403 (IsLava: push 0x43480000 = 200.0f immediately)
            // and 0x004A546B..0x004A548B (quicksand when heightScale < 0.5f: 200.0f/s on 2000 raw HP = 10% maxHealth/s).
            const bool belowDamageThreshold =
                inLavaActive ||
                (input.player.quicksandHeightScale < 0.5f) ||
                (input.player.quicksandSinkDepth >= 1.0f);
            if (belowDamageThreshold && !config_.player.invulnerable) {
                const float dmgRate = (std::max)(1.0f, player_.maxHealth * 0.10f);
                player_.quicksandDamageAccum += dmgRate * static_cast<float>(clampedDt);
                const float tickChunk = (std::max)(1.0f, player_.maxHealth * 0.06f);
                if (player_.quicksandDamageAccum >= tickChunk) {
                    const float applyDmg = player_.quicksandDamageAccum;
                    player_.quicksandDamageAccum = 0.0f;
                    player_.health = (std::max)(0.0f, player_.health - applyDmg);
                    result.hurtFlash = FieldPlayerHurtFlashEvent{
                        true,
                        kPlayerHurtFlashArg0,
                        kPlayerHurtFlashR,
                        kPlayerHurtFlashG,
                        kPlayerHurtFlashB,
                        kPlayerHurtFlashAlpha,
                    };
                    if (player_.health <= 0.0f) {
                        player_.downed = true;
                        result.playerDownedThisTick = true;
                        tracker_.failMission(
                            MissionFailureReason::HunterDowned,
                            "hunter sunk in quicksand");
                    } else {
                        FieldAudioCueEvent painCue{};
                        painCue.actorId = player_.id;
                        painCue.position = player_.footPosition;
                        painCue.soundGroup = kPlayerSoundGroup;
                        painCue.soundSlot = selectPlayerHurtSoundSlot(static_cast<std::uint32_t>(currentTick));
                        const std::string_view painName = resolvePlayerSoundName(painCue.soundSlot);
                        if (!painName.empty()) {
                            painCue.soundName = painName.data();
                        }
                        result.audioCues.push_back(painCue);
                    }
                }
            }
        } else {
            player_.quicksandSfxCooldownSeconds = 0.0f;
            player_.quicksandDamageAccum = 0.0f;
        }

        // 3. Snapshot pre-shot wildlife state and step weapon against moving actor bounds.
        std::vector<WildlifeBehaviorState> preTickBehaviors;
        std::vector<ShotActorTarget> targets;
        std::vector<ActorVitalState> scratchVitals;
        preTickBehaviors.reserve(animals_.size());
        targets.reserve(animals_.size());
        scratchVitals.reserve(animals_.size());
        for (const FieldAnimalState& animal : animals_) {
            preTickBehaviors.push_back(animal.agent.behavior);
            targets.push_back(makeWildlifeShotTarget(
                animal.agent, animal.species, config_.includeDefeatedInShotTrace));
            if (animal.portaledAway) targets.back().active = false;
            scratchVitals.push_back(animal.agent.vitals);
        }

        FieldWeaponRay ray{};
        if (input.hasRayOverride) {
            ray = input.rayOverride;
            if (ray.ownerId == kInvalidActorId) {
                ray.ownerId = player_.id;
            }
        } else {
            ray.origin = input.player.eyePosition;
            ray.direction = input.player.aimDirection;
            ray.ownerId = player_.id;
        }

        FieldWeaponInput weaponInput = input.weapon;
        if (!player_.present || player_.downed) {
            weaponInput.fireHeld = false;
            weaponInput.aimHeld = false;
            weaponInput.reloadHeld = false;
            weaponInput.zoomDelta = 0.0f;
            weaponInput.focused = false;
        }

        result.weapon = stepFieldWeaponWithWorld(
            weaponState_,
            weaponConfig_,
            weaponInput,
            clampedDt,
            ray,
            targets,
            scratchVitals,
            worldOccluder);
        if (result.weapon.loopSoundActive != weaponLoopSoundActive_ ||
            result.weapon.loopSoundName != weaponLoopSoundName_) {
            if (weaponLoopSoundActive_ && weaponLoopSoundName_ != nullptr) {
                FieldAudioCueEvent stopCue{};
                stopCue.actorId = player_.id;
                stopCue.position = player_.eyePosition;
                stopCue.soundName = weaponLoopSoundName_;
                stopCue.soundGroup = kWeaponSoundGroup;
                stopCue.looping = false;
                stopCue.stopLoop = true;
                result.audioCues.push_back(stopCue);
            }
            if (result.weapon.loopSoundActive && result.weapon.loopSoundName != nullptr) {
                FieldAudioCueEvent startCue{};
                startCue.actorId = player_.id;
                startCue.position = player_.eyePosition;
                startCue.soundName = result.weapon.loopSoundName;
                startCue.soundGroup = kWeaponSoundGroup;
                startCue.looping = true;
                startCue.stopLoop = false;
                result.audioCues.push_back(startCue);
            }
            weaponLoopSoundActive_ = result.weapon.loopSoundActive;
            weaponLoopSoundName_ = result.weapon.loopSoundName;
        }
        result.crosshairRangeUpdateDue = shouldUpdateCrosshairRange(crosshairState_, clampedDt);
        if (result.crosshairRangeUpdateDue) {
            // SDECrosshair::vtable[14] (0x004413AD, vt=0x005C1B30):
            // 250 ms rangefinder raycast out to 1024.0f; -1.0f when nothing is hit.
            if (player_.present && !player_.downed) {
                ShotQuery rangeQuery{};
                rangeQuery.origin = ray.origin;
                rangeQuery.direction = ray.direction;
                rangeQuery.maxDistance = kCrosshairRangeRayDistance;
                rangeQuery.sweepDurationSeconds = 0.0f;
                rangeQuery.ownerId = ray.ownerId;
                rangeQuery.hasWorldOcclusion = ray.hasWorldOcclusion;
                rangeQuery.worldOcclusionDistance = ray.worldOcclusionDistance;
                rangeQuery.worldOcclusionNormal = ray.worldOcclusionNormal;
                const ShotTraceResult rangeTrace =
                    traceShotWithWorld(rangeQuery, targets, worldOccluder);
                if (rangeTrace.status == ShotTraceStatus::Ok &&
                    rangeTrace.hitKind != ShotHitKind::None) {
                    crosshairState_.rangeMeters = rangeTrace.distance;
                } else {
                    crosshairState_.rangeMeters = kCrosshairDefaultRange;
                }
            } else {
                crosshairState_.rangeMeters = kCrosshairDefaultRange;
            }
        }

        // 4. Apply wildlife shot reaction and deduplicated objective transition for every hit pellet.
        if (result.weapon.fired && result.weapon.shotResolved) {
            if (weaponConfig_.gunKind == kWeaponGunKindRailGun) {
                FieldRailTrailInstance trail{};
                trail.id = nextRailTrailId_++;
                trail.origin = ray.origin;
                if (result.weapon.shot.trace.hitKind != ShotHitKind::None) {
                    trail.endPoint = result.weapon.shot.trace.hitPoint;
                } else {
                    double ux = 0.0;
                    double uy = 0.0;
                    double uz = 0.0;
                    if (detail::shot_trace::tryNormalizeDirection(ray.direction, ux, uy, uz)) {
                        const double range = dfs::sanitizeNonNegativeD(weaponConfig_.maxRange);
                        trail.endPoint = Point{
                            dfs::safeNarrowF(static_cast<double>(ray.origin.x) + ux * range),
                            dfs::safeNarrowF(static_cast<double>(ray.origin.y) + uy * range),
                            dfs::safeNarrowF(static_cast<double>(ray.origin.z) + uz * range),
                        };
                    } else {
                        trail.endPoint = ray.origin;
                    }
                }
                railTrails_.push_back(trail);
                result.railTrailSpawned = true;
            }
            auto applyPelletHit = [&](const ShotResolution& pellet) {
                if (pellet.trace.hitKind != ShotHitKind::Actor ||
                    pellet.trace.hitActorIndex >= animals_.size()) {
                    if (weaponConfig_.diagnosticShotLog) {
                        std::fprintf(stderr, "[shot] miss hitKind=%d mag=%u reserve=%u\n",
                                     static_cast<int>(pellet.trace.hitKind),
                                     static_cast<unsigned>(weaponState_.ammoInMagazine),
                                     static_cast<unsigned>(weaponState_.reserveAmmo));
                    }
                    return;
                }
                const std::size_t hitIdx = pellet.trace.hitActorIndex;
                FieldAnimalState& hitAnimal = animals_[hitIdx];
                const WildlifeHitZone hitZone = classifyWildlifeHitZone(
                    hitAnimal.agent, hitAnimal.species, pellet.trace.hitPoint);
                const ShotPayload zonePayload = wildlifePayloadForHitZone(
                    weaponConfig_.payload, weaponConfig_, hitZone, 0.5f,
                    config_.hitMaterialScale ? config_.hitMaterialScale(pellet.trace) : kDefaultDamageScale);
                const float hpBefore = hitAnimal.agent.vitals.health;
                const WildlifeShotImpact impact = applyWildlifeShot(
                    hitAnimal.agent,
                    zonePayload,
                    hitAnimal.species,
                    config_.wildlife,
                    ray.origin,
                    true,
                    static_cast<WildlifeGunKind>(weaponConfig_.gunKind));
                ++hitAnimal.timesHit;
                hitAnimal.worldBounds = wildlifeWorldBounds(hitAnimal.agent, hitAnimal.species);
                if (weaponConfig_.diagnosticShotLog) {
                    std::fprintf(stderr,
                                 "[shot] hit actor=%u zone=%s scale=%.3f payloadMode=%d hp=%.1f->%.1f/%.1f status=%d\n",
                                 static_cast<unsigned>(hitAnimal.agent.id),
                                 wildlifeHitZoneLabel(hitZone),
                                 static_cast<double>(zonePayload.damageScale),
                                 static_cast<int>(zonePayload.mode),
                                 static_cast<double>(hpBefore),
                                 static_cast<double>(hitAnimal.agent.vitals.health),
                                 static_cast<double>(hitAnimal.agent.vitals.maxHealth),
                                 static_cast<int>(hitAnimal.agent.vitals.status));
                }

                if (impact.provoked) {
                    propagateWildlifeHerdReaction(
                        hitIdx,
                        animals_.size(),
                        ray.origin,
                        true,
                        config_.wildlife,
                        [&](std::size_t idx) -> WildlifeAgent& { return animals_[idx].agent; },
                        [&](std::size_t idx) -> const WildlifeSpeciesTuning& { return animals_[idx].species; });
                }

                if (!result.shotHitAnimal) {
                    result.shotHitAnimal = true;
                    result.hitAnimalIndex = hitIdx;
                    result.hitAnimalId = hitAnimal.agent.id;
                    result.wildlifeShotImpact = impact;
                }

                // Submit mission events only on actual incapacitation transitions; FieldMissionTracker
                // additionally deduplicates by ActorId (including wake-and-resedate & escalation).
                if (impact.vital.transitionedToDefeated) {
                    if (config_.requireClaimAndExtract) {
                        if (!hitAnimal.claimed) {
                            hitAnimal.awaitingClaim = true;
                            hitAnimal.pendingOutcome = TargetOutcome::Defeated;
                        }
                    } else {
                        FieldTargetEvent ev{};
                        ev.target = hitAnimal.identity;
                        ev.outcome = TargetOutcome::Defeated;
                        const auto evRes = tracker_.recordTargetEvent(ev);
                        if (!result.objectiveEventSubmitted) {
                            result.objectiveEvent = evRes;
                            result.objectiveEventSubmitted = true;
                        }
                    }
                } else if (impact.vital.transitionedToAsleep) {
                    if (config_.requireClaimAndExtract) {
                        if (!hitAnimal.claimed) {
                            hitAnimal.awaitingClaim = true;
                            hitAnimal.pendingOutcome = TargetOutcome::Sedated;
                        }
                    } else {
                        FieldTargetEvent ev{};
                        ev.target = hitAnimal.identity;
                        ev.outcome = TargetOutcome::Sedated;
                        const auto evRes = tracker_.recordTargetEvent(ev);
                        if (!result.objectiveEventSubmitted) {
                            result.objectiveEvent = evRes;
                            result.objectiveEventSubmitted = true;
                        }
                    }
                }
            };

            if (result.weapon.pelletShots.size() > 1u) {
                for (const ShotResolution& pellet : result.weapon.pelletShots) {
                    applyPelletHit(pellet);
                }
            } else {
                applyPelletHit(result.weapon.shot);
            }
        }

        // If the shot just ended the mission and freeze-on-end is active, finalize without
        // advancing wildlife or letting post-completion charge contacts/timers mutate state.
        if (tracker_.status() != MissionStatus::Active && config_.freezeSimulationOnMissionEnd) {
            result.animalSteps.reserve(animals_.size());
            for (std::size_t i = 0u; i < animals_.size(); ++i) {
                FieldAnimalStepInfo info{};
                info.actorId = animals_[i].agent.id;
                info.animalIndex = i;
                info.previousBehavior = preTickBehaviors[i];
                info.newBehavior = animals_[i].agent.behavior;
                info.behaviorChanged = (info.newBehavior != info.previousBehavior);
                info.hitByShot = (result.shotHitAnimal && result.hitAnimalIndex == i);
                if (info.hitByShot) {
                    info.provokedByShot = result.wildlifeShotImpact.provoked;
                    info.incapacitatedByShot = result.wildlifeShotImpact.incapacitated;
                }
                info.worldBounds = animals_[i].worldBounds;
                result.animalSteps.push_back(info);
            }
            populateStepSummary(result, prevMissionStatus);
            return result;
        }

        if (player_.present && !player_.downed) {
            stepDeployments(input, groundSampler, clampedDt);
        }

        // 5. Step wildlife perception, gunshot impulse reaction, terrain movement, and charge contact.
        WildlifePlayerStimulus stimulus{};
        stimulus.present = player_.present && !player_.downed;
        stimulus.position = player_.eyePosition;
        stimulus.velocity = player_.velocity;
        stimulus.noiseLevel = player_.noiseLevel;
        stimulus.visibility = player_.visibility;
        stimulus.lineOfSightBlocked = input.player.lineOfSightBlocked;
        player_.coverScentActive = input.player.coverScentActive;
        applyCoverScentToStimulus(stimulus,
                                  input.player.coverScentActive,
                                  config_.player.coverScentMultiplier);
        const bool quietPneumaticWeapon =
            (static_cast<WildlifeGunKind>(weaponConfig_.gunKind) == WildlifeGunKind::TranqPistol ||
             static_cast<WildlifeGunKind>(weaponConfig_.gunKind) == WildlifeGunKind::TranqRifle);
        stimulus.emittedLoudImpulse =
            result.weapon.fired && config_.player.gunshotAlertsWildlife && !quietPneumaticWeapon;
        stimulus.impulsePosition = dfs::sanitizePoint(ray.origin);
        stimulus.impulseNoise = (result.weapon.fired && !quietPneumaticWeapon)
                                    ? dfs::safeNarrowF(dfs::sanitizeNonNegativeD(
                                          config_.player.gunshotImpulseNoise))
                                    : 0.0f;
        stimulus.impulseGunKind = result.weapon.fired
                                      ? static_cast<WildlifeGunKind>(weaponConfig_.gunKind)
                                      : WildlifeGunKind::None;

        result.animalSteps.reserve(animals_.size());
        for (std::size_t i = 0u; i < animals_.size(); ++i) {
            FieldAnimalState& animal = animals_[i];
            if (animal.portaledAway) {
                FieldAnimalStepInfo gone{};
                gone.actorId = animal.agent.id;
                gone.animalIndex = i;
                result.animalSteps.push_back(gone);
                continue;
            }
            followNearestBait(animal);
            const WildlifeStepResult wStep = stepWildlifeAgent(
                animal.agent,
                stimulus,
                clampedDt,
                animal.species,
                config_.wildlife,
                groundSampler,
                sightChecker);
            animal.lastStep = wStep;
            animal.worldBounds = wildlifeWorldBounds(animal.agent, animal.species);

            FieldAnimalStepInfo info{};
            info.actorId = animal.agent.id;
            info.animalIndex = i;
            info.previousBehavior = preTickBehaviors[i];
            info.newBehavior = animal.agent.behavior;
            info.behaviorChanged = (info.newBehavior != info.previousBehavior);
            info.hitByShot = (result.shotHitAnimal && result.hitAnimalIndex == i);
            if (info.hitByShot) {
                info.provokedByShot = result.wildlifeShotImpact.provoked;
                info.incapacitatedByShot = result.wildlifeShotImpact.incapacitated;
            }
            info.wildlife = wStep;
            info.worldBounds = animal.worldBounds;
            result.animalSteps.push_back(info);

            if (wStep.emittedCall) {
                FieldAudioCueEvent cue{};
                cue.actorId = animal.agent.id;
                cue.animalIndex = i;
                cue.position = animal.agent.position;
                cue.pitchScale = wStep.callScale;
                result.audioCues.push_back(cue);
            }

            if (wStep.emittedBloodDrop) {
                // Mirror 0x004501C5..0x00450244: spawn 3 "Markings-Blood--24-0" decals
                // along the X/Z rand_range(-1.0, +1.0) random walk.
                for (std::uint32_t d = 0u; d < kBloodDropDecalCountPerSpawn; ++d) {
                    FieldBloodDropEvent drop{};
                    drop.actorId = animal.agent.id;
                    drop.animalIndex = i;
                    drop.position = Point{
                        animal.agent.position.x + wStep.bloodDropWalkJitterX[d],
                        animal.agent.position.y,
                        animal.agent.position.z + wStep.bloodDropWalkJitterZ[d],
                    };
                    // PLACEHOLDER: pending original binary parity (BloodSize 100 = full size normalization, matching FootPrintScale).
                    drop.scale = wStep.bloodDropScale * 0.01f;
                    result.bloodDrops.push_back(drop);
                }
            }

            if (wStep.emittedFootstep) {
                const std::vector<std::string>& pool =
                    wStep.footstepIsSplash ? animal.species.splashSounds : animal.species.footSounds;
                if (wStep.footstepSlot < pool.size() && !pool[wStep.footstepSlot].empty()) {
                    FieldAudioCueEvent footCue{};
                    footCue.actorId = animal.agent.id;
                    footCue.animalIndex = i;
                    footCue.position = animal.agent.position;
                    footCue.pitchScale = 1.0f;
                    footCue.soundGroup = wStep.footstepIsSplash
                                             ? kDinosaurSplashSoundGroup
                                             : kDinosaurFootSoundGroup;
                    footCue.soundName = pool[wStep.footstepSlot].c_str();
                    footCue.soundSlot = wStep.footstepSlot;
                    result.audioCues.push_back(footCue);
                }
                if (!wStep.footstepIsSplash) {
                    const float actorScale =
                        static_cast<float>(wildlifeShrinkSpeedFactor(animal.agent.vitals));
                    const float rawFootScale = animal.species.footPrintScale;
                    if (std::isfinite(actorScale) && actorScale > 0.0f &&
                        std::isfinite(rawFootScale) && rawFootScale > 0.0f) {
                        FieldFootprintEvent fp{};
                        fp.actorId = animal.agent.id;
                        fp.animalIndex = i;
                        fp.position = animal.agent.position;
                        fp.yawRad = animal.agent.yaw;
                        // PLACEHOLDER: pending PrimalPrey.exe parity (FootPrintScale 100 = full size normalization).
                        fp.scale = actorScale * (rawFootScale * 0.01f);
                        fp.leftFoot = (wStep.footstepSlot & 1u) != 0u;
                        fp.species = animal.identity.species;
                        result.footprints.push_back(fp);
                    }
                }
            }

            if (animal.agent.vitals.status == ActorVitalStatus::Awake) animal.awaitingClaim = false;
            if (wStep.becameDefeated) {
                if (config_.requireClaimAndExtract) {
                    if (!animal.claimed) {
                        animal.awaitingClaim = true;
                        animal.pendingOutcome = TargetOutcome::Defeated;
                    }
                } else {
                    FieldTargetEvent ev{};
                    ev.target = animal.identity;
                    ev.outcome = TargetOutcome::Defeated;
                    const TargetEventResult evRes = tracker_.recordTargetEvent(ev);
                    if (!result.objectiveEventSubmitted) {
                        result.objectiveEvent = evRes;
                        result.objectiveEventSubmitted = true;
                    }
                }
            } else if (wStep.fellAsleep) {
                if (config_.requireClaimAndExtract) {
                    if (!animal.claimed) {
                        animal.awaitingClaim = true;
                        animal.pendingOutcome = TargetOutcome::Sedated;
                    }
                } else {
                    FieldTargetEvent ev{};
                    ev.target = animal.identity;
                    ev.outcome = TargetOutcome::Sedated;
                    const TargetEventResult evRes = tracker_.recordTargetEvent(ev);
                    if (!result.objectiveEventSubmitted) {
                        result.objectiveEvent = evRes;
                        result.objectiveEventSubmitted = true;
                    }
                }
            }

            if (wStep.chargeContact && player_.present && !player_.downed) {
                result.anyChargeContact = true;
                applyPlayerChargeContactDamage(
                    result, animal.species.attackDamage, 0u, animal.species.killAnimType);
            }
        }

        // 5.5. Pairwise horizontal separation for live ground wildlife so herds do not stack inside each other.
        if (clampedDt > 0.0f && animals_.size() > 1u) {
            for (std::size_t i = 0u; i < animals_.size(); ++i) {
                FieldAnimalState& a = animals_[i];
                if (a.portaledAway || !a.agent.grounded ||
                    a.agent.vitals.status != ActorVitalStatus::Awake) {
                    continue;
                }
                for (std::size_t j = i + 1u; j < animals_.size(); ++j) {
                    FieldAnimalState& b = animals_[j];
                    if (b.portaledAway || !b.agent.grounded ||
                        b.agent.vitals.status != ActorVitalStatus::Awake) {
                        continue;
                    }
                    const double ra = (std::max)(1.25, std::hypot(static_cast<double>(a.species.halfExtents.x), static_cast<double>(a.species.halfExtents.z)));
                    const double rb = (std::max)(1.25, std::hypot(static_cast<double>(b.species.halfExtents.x), static_cast<double>(b.species.halfExtents.z)));
                    const double minSep = (std::max)(2.5, (ra + rb) * 1.15);
                    double dx = static_cast<double>(b.agent.position.x) - static_cast<double>(a.agent.position.x);
                    double dz = static_cast<double>(b.agent.position.z) - static_cast<double>(a.agent.position.z);
                    const double distSq = dx * dx + dz * dz;
                    if (distSq >= minSep * minSep) {
                        continue;
                    }
                    double dist = std::sqrt(distSq);
                    if (dist < 1.0e-4) {
                        const double angle = static_cast<double>((i * 31u + j * 17u) % 360u) * 0.017453292519943295;
                        dx = std::cos(angle);
                        dz = std::sin(angle);
                        dist = 1.0;
                    } else {
                        dx /= dist;
                        dz /= dist;
                    }
                    const double overlap = minSep - dist;
                    const double push = (std::min)(overlap * 0.5, static_cast<double>(clampedDt) * 3.0);
                    auto tryNudge = [&](FieldAnimalState& target, double sign) {
                        const float nx = static_cast<float>(static_cast<double>(target.agent.position.x) + dx * push * sign);
                        const float nz = static_cast<float>(static_cast<double>(target.agent.position.z) + dz * push * sign);
                        const GroundSample gs = groundSampler(nx, nz);
                        if (gs.valid && !gs.waterOnly && std::isfinite(gs.groundY)) {
                            const float waterDepth = gs.hasWater ? (gs.waterY - gs.groundY) : 0.0f;
                            if (waterDepth <= target.species.maxWaterDepth) {
                                target.agent.position.x = nx;
                                target.agent.position.y = gs.groundY;
                                target.agent.position.z = nz;
                                target.worldBounds = wildlifeWorldBounds(target.agent, target.species);
                            }
                        }
                    };
                    tryNudge(a, -1.0);
                    tryNudge(b, +1.0);
                }
            }
        }

        // 6. Advance mission timer, check optional target exhaustion, and process extraction.
        if (tracker_.status() == MissionStatus::Active && clampedDt > 0.0f) {
            const bool timerChanged = tracker_.advanceTime(static_cast<double>(clampedDt));
            result.missionTimeExpired =
                timerChanged && (tracker_.failureReason() == MissionFailureReason::TimeExpired);
        }

        if (tracker_.status() == MissionStatus::Active &&
            config_.failOnTargetsExhausted &&
            (currentTick == 0u || result.shotHitAnimal)) {
            if (areRequiredTargetsExhausted()) {
                tracker_.failMission(
                    MissionFailureReason::TargetsExhausted,
                    "insufficient remaining wildlife to complete required objectives");
            }
        }

        if (tracker_.status() == MissionStatus::Active && config_.requireClaimAndExtract) {
            if (!spawnPortalInitialized_ && player_.present) {
                spawnPortalPosition_ = config_.hasSpawnPortalPosition
                                           ? config_.spawnPortalPosition
                                           : player_.footPosition;
                spawnPortalInitialized_ = true;
            }
            const float inspectRange = (std::isfinite(config_.inspectRangeMeters) && config_.inspectRangeMeters > 0.0f)
                                           ? config_.inspectRangeMeters
                                           : 8.0f;
            const auto& claimMission = tracker_.config();
            auto isMissionClaimable = [&](const FieldAnimalState& a) -> bool {
                if (claimMission.objectives.empty()) {
                    return true;
                }
                for (const auto& obj : claimMission.objectives) {
                    if (obj.role == ObjectiveRole::Prohibited) {
                        continue;
                    }
                    if (matchesTargetFilter(obj.filter, a.identity, claimMission.normalizeSpeciesAliases)) {
                        return true;
                    }
                }
                return false;
            };
            std::size_t closestIdx = animals_.size();
            float closestDistSq = inspectRange * inspectRange;
            for (std::size_t i = 0u; i < animals_.size(); ++i) {
                const FieldAnimalState& a = animals_[i];
                if (!a.awaitingClaim || a.claimed || a.portaledAway || !isMissionClaimable(a)) {
                    continue;
                }
                const float dx = a.agent.position.x - player_.footPosition.x;
                const float dz = a.agent.position.z - player_.footPosition.z;
                const float dSq = dx * dx + dz * dz;
                if (dSq <= closestDistSq) {
                    closestDistSq = dSq;
                    closestIdx = i;
                }
            }
            if (closestIdx < animals_.size()) {
                FieldAnimalState& a = animals_[closestIdx];
                result.inspectingDownedAnimal = true;
                result.inspectedAnimalId = a.agent.id;
                result.inspectedSpecies = !a.identity.speciesTag.empty()
                                              ? a.identity.speciesTag
                                              : std::string("Dinosaur");
                result.inspectedWeightLbs = a.identity.weight;
                result.inspectedSex = a.identity.sex;
                const auto& mission = tracker_.config();
                for (const auto& obj : mission.objectives) {
                    if (obj.role != ObjectiveRole::Prohibited && obj.reward > 0 &&
                        matchesTargetFilter(obj.filter, a.identity, mission.normalizeSpeciesAliases) &&
                        matchesOutcomeRequirement(obj.outcomeReq, a.pendingOutcome)) {
                        result.inspectedReward = obj.reward;
                        break;
                    }
                }
                result.inspectedWasTranq = (a.pendingOutcome == TargetOutcome::Sedated);
                if (input.confirmClaimPressed) {
                    a.claimed = true;
                    a.awaitingClaim = false;
                    a.portaledAway = true;
                    FieldTargetEvent ev{};
                    ev.target = a.identity;
                    ev.outcome = a.pendingOutcome;
                    const TargetEventResult evRes = tracker_.recordTargetEvent(ev);
                    result.objectiveEvent = evRes;
                    result.objectiveEventSubmitted = true;
                    result.animalClaimedThisTick = true;
                    result.claimedAnimalId = a.agent.id;
                    result.inspectingDownedAnimal = false;
                }
            }
            result.extractionReady = tracker_.allRequiredCompleted() &&
                std::any_of(animals_.begin(), animals_.end(), [](const auto& a) { return a.claimed; });
            if (input.confirmClaimPressed && !result.animalClaimedThisTick) {
                // PrimalPrey.exe 0x00473184..0x004733F3: Q-claim feedback dialogs when no target claimed.
                if (result.extractionReady || tracker_.allRequiredCompleted()) {
                    result.claimFeedback = ClaimFeedbackKind::CantClaimMore;
                } else {
                    bool nonClaimableNearby = false;
                    const float checkR2 = 10.0f * 10.0f;
                    for (const auto& a : animals_) {
                        if (a.portaledAway || a.claimed) continue;
                        const float dx = a.agent.position.x - player_.footPosition.x;
                        const float dz = a.agent.position.z - player_.footPosition.z;
                        if (dx * dx + dz * dz <= checkR2) {
                            nonClaimableNearby = true;
                            break;
                        }
                    }
                    result.claimFeedback = nonClaimableNearby
                        ? ClaimFeedbackKind::CantTake
                        : ClaimFeedbackKind::NoItem;
                }
            }
            if (spawnPortalInitialized_) {
                const float pdx = player_.footPosition.x - spawnPortalPosition_.x;
                const float pdy = player_.footPosition.y - spawnPortalPosition_.y;
                const float pdz = player_.footPosition.z - spawnPortalPosition_.z;
                // STimePortal compares squared distance with 400 and 16 (0x4CD3B9, 0x4CD445).
                const float distSq = pdx * pdx + pdy * pdy + pdz * pdz;
                const float dist = std::sqrt(distSq);
                result.spawnPortalPosition = spawnPortalPosition_;
                result.distanceToSpawnPortalMeters = dist;
                const float portalRadius =
                    (std::isfinite(config_.spawnPortalRadiusMeters) && config_.spawnPortalRadiusMeters > 0.0f)
                        ? config_.spawnPortalRadiusMeters
                        : 4.0f;
                if (distSq >= portalRadius * portalRadius) {
                    spawnPortalArmedForIncompleteExit_ = true;
                }
                result.showPortalPrompt = distSq < 400.0f && dist >= portalRadius;
                if (distSq < portalRadius * portalRadius) {
                    if (result.extractionReady) {
                        tracker_.completeExtraction(false);
                        result.extractedAtSpawnPortal = (tracker_.status() == MissionStatus::Succeeded);
                    } else if (spawnPortalArmedForIncompleteExit_) {
                        // PrimalPrey.exe STimePortal::vfunc_24 (0x004CD445..0x004CD55C):
                        // walking into the spawn Time Portal (< 4 m) while mission is incomplete
                        // triggers screens.scr:losedialog ("Mission incomplete. / No payment collected.").
                        tracker_.completeExtraction(true);
                        result.extractedAtSpawnPortal = (tracker_.status() == MissionStatus::Failed);
                    }
                }
            }
        }

        if (tracker_.status() == MissionStatus::Active && input.requestExtract) {
            completeExtraction(input.failExtractIfIncomplete);
        }

        populateStepSummary(result, prevMissionStatus);
        result.missionObjectiveText = formatOriginalMissionObjective(tracker_.config(), result.extractionReady);
        return result;
    }

private:
    static FieldSessionConfig prepareConfig(FieldSessionConfig config) {
        if (config.requireClaimAndExtract) config.mission.autoCompleteOnRequiredMet = false;
        return config;
    }

    template<class GroundSampler>
    void stepDeployments(const FieldSessionInput& input, const GroundSampler& ground, float dt) {
        // Both item handlers project five units forward, jitter X/Z and probe terrain
        // (0x441B1B..441C75, 0x442E3E..442F63). Spend inventory only on valid ground.
        auto place = [&](std::size_t slot) {
            auto scatter = [&] {
                return computeBloodDropJitterOffset(detail::wildlife::nextRngUnitD(placementSeed_),
                                                    kDinoBaitScatterRange);
            };
            Point p = player_.footPosition;
            p.x += kStasisMineThrowDistance * player_.aimDirection.x + scatter();
            p.z += kStasisMineThrowDistance * player_.aimDirection.z + scatter();
            const auto sample = ground(p.x, p.z);
            if (!sample.valid || !std::isfinite(sample.groundY)) return false;
            p.y = sample.groundY;
            deployments_[slot] = {p, static_cast<float>(detail::wildlife::nextRngUnitD(placementSeed_) *
                                                       detail::wildlife::kTwoPi), true};
            return true;
        };
        const int slot = dinoBaitSlotIndexForRemainingCount(deployableEquipment_.dinoBaitCount);
        if (input.baitPressed && slot >= 0 && place(slot)) deployDinoBait(slot + 1);
        auto& mine = deployments_.back();
        if (input.minePressed && deployableEquipment_.stasisMineCount > 0 && place(kDinoBaitMaxCount)) {
            deployStasisMine(kDinoBaitMaxCount + 1);
            mineDelay_ = 5.f; // SMineItem +1FC, 0x4431DD..44326B
        }
        if (!mine.active) return;
        mineDelay_ = std::max(0.f, mineDelay_ - dt);
        if (mineDelay_ > 0.f) return;
        for (auto& animal : animals_) {
            if (animal.portaledAway || animal.agent.vitals.status != ActorVitalStatus::Awake) continue;
            const Point p = animal.agent.position;
            const float x = p.x - mine.position.x, y = p.y - mine.position.y, z = p.z - mine.position.z;
            // 0x4437AC..4437CB compares dot(delta,delta) < 250.0 (0x5C1D68).
            if (x*x + y*y + z*z >= 250.f) continue;
            // 0x44388B..4438BD constructs DmgType 3, projectile amount 0.5.
            applyShotPayload(animal.agent.vitals, makeStunShotPayload(.5f));
            mine.active = false;
            deployableEquipment_.stasisMineSlot = 0;
        }
    }

    void followNearestBait(FieldAnimalState& animal) const {
        auto& agent = animal.agent;
        if (agent.behavior != WildlifeBehaviorState::Idle &&
            agent.behavior != WildlifeBehaviorState::Wander) return;
        // Use the species scent range and existing walking/avoidance. Threats
        // still interrupt wandering. Original hunger arbitration is unresolved.
        double best = animal.species.scentRange;
        for (std::size_t i = 0; i < kDinoBaitMaxCount; ++i) {
            if (!deployments_[i].active) continue;
            const auto& p = deployments_[i].position;
            const double d = detail::wildlife::horizDistD(agent.position, p);
            if (d >= best) continue;
            best = d;
            agent.waypoint = p;
            detail::wildlife::enterState(agent, WildlifeBehaviorState::Wander);
        }
    }

    bool hasAnimalId(ActorId id) const noexcept {
        for (const FieldAnimalState& animal : animals_) {
            if (animal.agent.id == id) {
                return true;
            }
        }
        return false;
    }

    ActorId allocateActorId() noexcept {
        for (std::uint32_t attempts = 0u; attempts < 1000000u; ++attempts) {
            const ActorId candidate = nextAutoActorId_++;
            if (candidate == kInvalidActorId) {
                nextAutoActorId_ = detail::field_session::kFirstAutoActorId;
                continue;
            }
            if (candidate != player_.id && !hasAnimalId(candidate)) {
                return candidate;
            }
        }
        return kInvalidActorId;
    }

    void applyPlayerChargeContactDamage(FieldSessionStepResult& result,
                                        float speciesAttackDamage = 0.0f,
                                        std::uint32_t damageType = 0u,
                                        std::int32_t killAnimType = 0) {
        namespace dfs = detail::field_session;
        if (config_.player.invulnerable || player_.maxHealth <= 0.0f) {
            return;
        }
        if (player_.damageCooldownRemainingSeconds > 0.0f) {
            return;
        }
        double dmg = dfs::sanitizeNonNegativeD(config_.player.chargeContactDamage);
        if (config_.player.useSpeciesAttackDamage) {
            const double spDmg = dfs::sanitizeNonNegativeD(speciesAttackDamage);
            if (spDmg > 0.0) {
                dmg = config_.player.useExeDamageScale
                          ? static_cast<double>(
                                scalePlayerDamageFromExe(static_cast<float>(spDmg), damageType, player_.maxHealth))
                          : (damageType == 3u ? spDmg / static_cast<double>(kPlayerType3DamageDivisor) : spDmg);
            }
        } else if (damageType == 3u) {
            dmg /= static_cast<double>(kPlayerType3DamageDivisor);
        }
        if (dmg <= 0.0) {
            return;
        }
        if (damageType == 3u) {
            player_.type3EffectTimerRemainingSeconds = kPlayerType3EffectTimerSeconds;
        }

        // SPlayer::vtable[36] (0x004B68D0, vt=0x005C43A0): hurt state in {4,5,6} AND voice->isPlaying() (0x518750).
        // Falls back to hurtState-only when no audio router/backend is attached.
        const bool wasHurt = player_.useExternalHurtVoiceGate
                                 ? (playerStateIsHurt(player_.hurtState) && player_.hurtVoicePlaying)
                                 : playerStateIsHurt(player_.hurtState);
        const double prevHp = static_cast<double>(player_.health);
        const double nextHp = prevHp > dmg ? (prevHp - dmg) : 0.0;
        const double applied = prevHp - nextHp;

        player_.health = dfs::safeNarrowF(nextHp);
        player_.hurtState = playerHurtStateFromHealth(player_.health, player_.maxHealth);
        player_.damageCooldownRemainingSeconds =
            dfs::safeNarrowF(dfs::sanitizeNonNegativeD(config_.player.chargeDamageCooldownSeconds));
        ++player_.chargeHitsTaken;
        result.playerDamageTaken =
            dfs::safeNarrowF(static_cast<double>(result.playerDamageTaken) + applied);

        if (nextHp <= 0.0) {
            player_.health = 0.0f;
            player_.downed = true;
            const std::uint32_t deathState = playerDeathStateFromKillType(killAnimType);
            player_.hurtState = deathState;
            result.playerDownedThisTick = true;
            std::uint32_t deathSlots[2]{};
            const std::size_t deathSlotCount = selectPlayerDeathSoundSlots(deathState, deathSlots);
            for (std::size_t i = 0u; i < deathSlotCount; ++i) {
                FieldAudioCueEvent deathCue{};
                deathCue.actorId = player_.id;
                deathCue.position = player_.eyePosition;
                deathCue.soundGroup = kPlayerSoundGroup;
                deathCue.soundSlot = deathSlots[i];
                const std::string_view deathName = resolvePlayerSoundName(deathCue.soundSlot);
                if (!deathName.empty()) {
                    deathCue.soundName = deathName.data();
                }
                result.audioCues.push_back(deathCue);
            }
            tracker_.failMission(
                MissionFailureReason::HunterDowned,
                "hunter downed by charging wildlife");
        } else if (!wasHurt) {
            // SPlayer::vtable[37] (0x004B6738..0x004B67DA): screen flash + random hurt slot {11,12,13}
            // emitted when not already in a hurt state (vtable[36] == false).
            result.hurtFlash = FieldPlayerHurtFlashEvent{
                true,
                kPlayerHurtFlashArg0,
                kPlayerHurtFlashR,
                kPlayerHurtFlashG,
                kPlayerHurtFlashB,
                kPlayerHurtFlashAlpha,
            };
            FieldAudioCueEvent hurtCue{};
            hurtCue.actorId = player_.id;
            hurtCue.position = player_.eyePosition;
            hurtCue.soundGroup = kPlayerSoundGroup;
            hurtCue.soundSlot = selectPlayerHurtSoundSlot(
                static_cast<std::uint32_t>(player_.chargeHitsTaken - 1u));
            const std::string_view hurtName = resolvePlayerSoundName(hurtCue.soundSlot);
            if (!hurtName.empty()) {
                hurtCue.soundName = hurtName.data();
            }
            result.audioCues.push_back(hurtCue);
        }
    }

    bool areRequiredTargetsExhausted() const {
        const HuntSummary snap = tracker_.summary();
        const FieldMissionConfig& mCfg = tracker_.config();
        const std::size_t objCount = mCfg.objectives.size();

        for (std::size_t i = 0u; i < objCount && i < snap.objectives.size(); ++i) {
            const FieldObjectiveSpec& spec = mCfg.objectives[i];
            const ObjectiveProgressSnapshot& prog = snap.objectives[i];
            if (spec.role != ObjectiveRole::Required || prog.status != ObjectiveStatus::InProgress) {
                continue;
            }
            if (spec.openEnded) {
                continue;
            }
            if (prog.currentCount >= prog.targetCount) {
                continue;
            }
            const std::uint32_t needed = prog.targetCount - prog.currentCount;
            std::uint32_t potential = 0u;

            for (const FieldAnimalState& animal : animals_) {
                if (!matchesTargetFilter(spec.filter, animal.identity, mCfg.normalizeSpeciesAliases)) {
                    continue;
                }
                if (animal.agent.vitals.status == ActorVitalStatus::Defeated) {
                    continue;
                }
                if (spec.outcomeReq == ObjectiveOutcomeReq::DefeatedOnly &&
                    animal.agent.vitals.immuneToDamage) {
                    continue;
                }
                if (spec.outcomeReq == ObjectiveOutcomeReq::SedatedOnly &&
                    animal.agent.vitals.immuneToSleep) {
                    continue;
                }

                if (!tracker_.hasRecordedActor(animal.agent.id)) {
                    ++potential;
                    continue;
                }

                // Already recorded: can only contribute again via Sedated -> Defeated escalation.
                if (mCfg.deduplicationMode != DeduplicationMode::AllowSedatedToDefeatedTransition ||
                    spec.outcomeReq == ObjectiveOutcomeReq::SedatedOnly ||
                    animal.agent.vitals.immuneToDamage) {
                    continue;
                }

                for (const RecordedTargetTake& take : snap.recordedTakes) {
                    if (take.actorId == animal.agent.id &&
                        take.outcome == TargetOutcome::Sedated) {
                        bool alreadyCreditedObj = false;
                        for (std::size_t cIdx : take.creditedObjectiveIndices) {
                            if (cIdx == i) {
                                alreadyCreditedObj = true;
                                break;
                            }
                        }
                        if (!alreadyCreditedObj) {
                            ++potential;
                        }
                        break;
                    }
                }
            }

            if (potential < needed) {
                return true;
            }
        }
        return false;
    }

    void updateNightVisionMode() noexcept {
        if (shouldActivateNightVisionMode(config_.timeOfDayHour,
                                          player_.hasNightVisionBinocs && crosshairState_.binocActive,
                                          player_.opticsVisionMode)) {
            player_.opticsVisionMode = kPlayerOpticsModeNightVision;
        } else if (!crosshairState_.binocActive ||
                   !player_.hasNightVisionBinocs ||
                   !isNightVisionHour(config_.timeOfDayHour)) {
            player_.opticsVisionMode = kPlayerOpticsModeOff;
        }
    }

    void populateStepSummary(FieldSessionStepResult& result,
                             MissionStatus prevMissionStatus) const noexcept {
        result.elapsedSeconds = tracker_.elapsedSeconds();
        result.missionStatus = tracker_.status();
        result.missionActive = (result.missionStatus == MissionStatus::Active);
        result.missionFailureReason = tracker_.failureReason();
        result.missionStatusChanged = (result.missionStatus != prevMissionStatus);
        result.aiming = weaponState_.aiming;
        result.aimBlend = weaponState_.aimBlend;
        result.effectiveZoom = weaponState_.effectiveZoom;
        result.lookSensitivityScale = lookSensitivityScale();
        result.showWeaponViewmodel = crosshairState_.showWeaponViewmodel();
        result.showShrinkBeam = result.weapon.showShrinkBeam;
        result.weaponLoopSoundActive = weaponLoopSoundActive_;
        result.weaponLoopSoundName = weaponLoopSoundName_;
        result.activeRailTrailCount = railTrails_.size();
        result.crosshairRangeMeters = crosshairState_.rangeMeters;
        result.playerHealth = player_.health;
        result.playerDowned = player_.downed;
        result.playerHurtState = player_.hurtState;
        result.opticsVisionMode = player_.opticsVisionMode;
        result.nightVisionActive = isNightVisionActive();
    }

    FieldSessionConfig config_{};
    std::vector<FieldAnimalSpawn> initialAnimals_;
    FieldWeaponConfig weaponConfig_{};
    FieldWeaponState weaponState_{};
    FieldCrosshairState crosshairState_{};
    DeployableEquipmentState deployableEquipment_{};
    // First three slots hold bait. The last holds the single mine.
    std::array<FieldDeployment, kDinoBaitMaxCount + 1> deployments_{};
    float mineDelay_ = 0.f;
    std::uint64_t placementSeed_ = 1u;
    NightVisionItemState nightVisionItemState_{};
    bool weaponLoopSoundActive_ = false;
    const char* weaponLoopSoundName_ = nullptr;
    Point spawnPortalPosition_{};
    bool spawnPortalInitialized_ = false;
    bool spawnPortalArmedForIncompleteExit_ = false;
    std::vector<FieldRailTrailInstance> railTrails_;
    std::uint64_t nextRailTrailId_ = 1u;
    FieldMissionTracker tracker_;
    FieldPlayerState player_{};
    std::vector<FieldAnimalState> animals_;
    std::uint64_t tickCount_ = 0u;
    ActorId nextAutoActorId_ = detail::field_session::kFirstAutoActorId;
    std::size_t rejectedInitialSpawns_ = 0u;
};

} // namespace pp
