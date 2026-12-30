#pragma once

#include "core/bounds.hpp"
#include "core/geometry.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace pp {

// Original compact portable C++17 game mechanic for simulated first-person shots:
//   - Swept segment nearest-hit intersection against moving actor AABBs
//   - World occlusion distance cap (blocking hits at or beyond the world surface)
//   - Owner actor exclusion and deterministic tie-breaking by ActorId
//   - Abstract game health and nonlethal sleep vital-state machine
//
// Coordinate convention matches Native/core/geometry.hpp and Native/core/camera.hpp:
//   3D points in caller world units; queries accept pp::Point origin/direction
//   (directly compatible with pp::CameraPose::eye / lookDirection) and pp::Bounds AABBs.

using ActorId = std::uint32_t;

inline constexpr ActorId kInvalidActorId = 0xFFFFFFFFu;
inline constexpr std::size_t kInvalidShotTargetIndex = static_cast<std::size_t>(-1);

// PrimalPrey.exe SDinosaur::vtable[27] (0x0044B8E8, vt=0x005C1EA4) damage-scaling constants:
//   - 0x0044B90D: mov [ebp-0x11c], 0x43c80000 (400.0f) — default damage before projectile lookup
//   - 0x0044B92C: mov [ebp-0x14],  0xffffffff (-1)     — default hitzone/material id
//   - 0x0044B933: mov [ebp-0x118], 0x3f800000 (1.0f)   — default "DamageScale" multiplier
//   - 0x0044B9BB..0x0044BA14: reads material "DamageScale" via 0x404320 and multiplies [proj+0x18]
//   - 0x0044BA4A: cmp [proj+0x20], 6                   — damage type excluded from armor/crit branch
inline constexpr float kDefaultDamageScale = 1.0f;
inline constexpr float kDefaultDinosaurFallbackDamage = 400.0f;
inline constexpr std::int32_t kInvalidHitMaterialId = -1;
inline constexpr std::uint32_t kDinosaurDamageTypeNoCrit = 6u;
inline constexpr float kDinosaurMinBranchDamage = 1.0f; // 0x0044BA36: fcomp [0x5c0ee8] (f32 = 1.0f)

// Mirrors SDinosaur::vtable[27] (0x0044BA1A..0x0044BA4E) entry gate for the post-DamageScale branch:
// requires actor flag +0x1b0 set, scaledDamage > 1.0f, and damageType != 6.
inline bool shouldApplyDinosaurArmorBranch(bool flag1b0,
                                           float scaledDamage,
                                           std::uint32_t damageType) noexcept {
    if (!flag1b0 || !std::isfinite(scaledDamage)) {
        return false;
    }
    return scaledDamage > kDinosaurMinBranchDamage && damageType != kDinosaurDamageTypeNoCrit;
}

// Applies SDinosaur::vtable[27] (0x0044BA0B..0x0044BA14) DamageScale multiplier to base projectile damage.
// Invalid/non-finite damageScale falls back to kDefaultDamageScale (1.0f); negative scale clamps to 0.0f.
inline float scaleShotDamageByZone(float baseDamage, float damageScale = kDefaultDamageScale) noexcept {
    if (!std::isfinite(baseDamage) || baseDamage <= 0.0f) {
        return 0.0f;
    }
    double scale = static_cast<double>(kDefaultDamageScale);
    if (std::isfinite(static_cast<double>(damageScale))) {
        scale = damageScale > 0.0f ? static_cast<double>(damageScale) : 0.0;
    }
    return static_cast<float>(static_cast<double>(baseDamage) * scale);
}

// PrimalPrey.exe SDinosaur::vtable[27] (0x0044BA54..0x0044BF50, vt=0x005C1EA4)
// verified constants for hit VFX scaling, damage-type fallback, actor-scale division,
// hit-reaction threshold, and discrete foam hit counting.
inline constexpr float kDinosaurHitVfxSmallScaleThreshold = 0.5f;   // 0x0044BA8E: fcomp [0x5c1f6c]
inline constexpr float kDinosaurHitVfxScaleBase = 2.0f;              // 0x0044BAA6: fsubr [0x5c1630]
inline constexpr float kDinosaurHitVfxSizeSlope = 0.15f;             // 0x0044BABD: fmul  [0x5c1f68]
inline constexpr float kDinosaurHitVfxSizeOffset = 0.85f;            // 0x0044BAC3: fadd  [0x5c1a20]
inline constexpr std::uint32_t kDinosaurHitVfxCooldownMs = 200u;     // 0x0044BB41: add eax, 0xc8
inline constexpr float kDinosaurMinKnockbackDamage = 1.0f;           // 0x0044BD37: fcomp [0x5c0ee8]
inline constexpr std::uint32_t kDinosaurDamageTypeLethal = 1u;       // 0x0044BBDA
inline constexpr std::uint32_t kDinosaurDamageTypeTranq = 2u;        // 0x0044BE7E
inline constexpr std::uint32_t kDinosaurDamageTypeStasis = 3u;       // 0x0044BD74
inline constexpr std::uint32_t kDinosaurDamageTypeFoam = 4u;         // 0x0044BDF9
inline constexpr std::uint32_t kDinosaurDamageTypeShrink = 5u;       // 0x0044BF64

// PrimalPrey.exe SDinosaur constructor defaults, vtable[36] SSS field offsets, & shrink/stun-delay curves:
//   - SDinosaur::vtable[36] (0x00449BA1):
//       0x00449C15: "Age"           -> int   [this+0x1bc]
//       0x00449C36: "HitPoints"     -> int   [this+0x384]
//       0x00449C57: "TranqPoints"   -> int   [this+0x38c]
//       0x00449C78: "ShrinkPct"     -> float [this+0x39c] (via atof 0x005C07AC)
//       0x00449CD8: "StunDelayTime" -> int   [this+0x3a8] (ms, via atoi 0x005C07A8)
//       0x00449D38: "FoamPoints"
//   - 0x00448CDD: mov [eax+0x39c], 0x3f800000 (1.0f) — default ShrinkPct
//   - 0x00448CEA: mov [ecx+0x3a8], 0x3e8      (1000) — default StunDelayTime (ms)
//   - 0x0044BF6A..0x0044BFDC: DmgType 5 (Shrink) subtracts (damage * shrinkPct) / (10000.0f * damageScale),
//     clamped to minimum floor 0.1f (0x005C1638 / 0x3dcccccd).
//   - 0x0044D9B5..0x0044DA20: stun-delay speed multiplier = min(1.0f, remainingMs / stunDelayMs + 0.2f).
//   - 0x0044DA38..0x0044DA95: foam slowdown multiplier = 0.75f * (foamRem / foamMax) + 0.25f (when 0 < foamRem != foamMax).
//   - 0x0044DA98..0x0044DADC: tranq slowdown multiplier = 0.4f * (tranqRem / tranqMax) + 0.6f (when tranqRem < tranqMax).
inline constexpr float kDinosaurDefaultShrinkPct = 1.0f;             // 0x00448CDD (loaded at 0x00449CC6)
inline constexpr std::uint32_t kDinosaurDefaultStunDelayMs = 1000u;  // 0x00448CEA (loaded at 0x00449D26)
inline constexpr float kDinosaurShrinkScaleDivisor = 10000.0f;       // 0x0044BF93: fld [0x5c1f78]
inline constexpr float kDinosaurShrinkMinScale = 0.1f;               // 0x0044BFC5: [0x5c1638], 0x0044BFD8: 0x3dcccccd
inline constexpr float kDinosaurStunDelayScaleFloor = 0.2f;          // 0x0044DA00: fadd [0x5c0ef8]
inline constexpr float kDinosaurFoamSlowdownSlope = 0.75f;           // 0x0044DA58: 0x3f400000
inline constexpr float kDinosaurFoamSlowdownFloor = 0.25f;           // 0x0044DA7D: fadd [0x5c1f84]
inline constexpr float kDinosaurTranqSlowdownSlope = 0.4f;           // 0x0044DABE: fmul [0x5c1f80]
inline constexpr float kDinosaurTranqSlowdownFloor = 0.6f;           // 0x0044DAC4: fadd [0x5c1f7c]

// Mirrors SDinosaur::vtable[27] DmgType 5 (Shrink) scale step (0x0044BF6A..0x0044BFDC):
// nextScale = max(0.1f, currentScale - (damage * shrinkPct) / (10000.0f * damageScale)).
inline float computeDinosaurShrinkScaleStep(float currentScale,
                                            float damage,
                                            float shrinkPct = kDinosaurDefaultShrinkPct,
                                            float damageScale = kDefaultDamageScale) noexcept {
    const float base = std::isfinite(currentScale) ? currentScale : 1.0f;
    if (!std::isfinite(damage) || damage <= 0.0f ||
        !std::isfinite(shrinkPct) || shrinkPct <= 0.0f ||
        !std::isfinite(damageScale) || damageScale <= 0.0f) {
        return base < kDinosaurShrinkMinScale ? kDinosaurShrinkMinScale : base;
    }
    const double delta = (static_cast<double>(damage) * static_cast<double>(shrinkPct)) /
                         (static_cast<double>(kDinosaurShrinkScaleDivisor) * static_cast<double>(damageScale));
    const double next = static_cast<double>(base) - delta;
    return static_cast<float>(next < static_cast<double>(kDinosaurShrinkMinScale)
                                  ? static_cast<double>(kDinosaurShrinkMinScale)
                                  : next);
}

// Mirrors SDinosaur stun-delay speed multiplier (0x0044D9B5..0x0044DA20):
// During StunDelayTime countdown, returns min(1.0f, remaining / total + 0.2f);
// when expired or total <= 0, returns the floor 0.2f.
inline float computeDinosaurStunDelaySpeedScale(float remainingSeconds,
                                                float totalDelaySeconds) noexcept {
    if (!std::isfinite(totalDelaySeconds) || totalDelaySeconds <= 0.0f ||
        !std::isfinite(remainingSeconds) || remainingSeconds <= 0.0f) {
        return kDinosaurStunDelayScaleFloor;
    }
    const double raw = static_cast<double>(remainingSeconds) / static_cast<double>(totalDelaySeconds) +
                       static_cast<double>(kDinosaurStunDelayScaleFloor);
    if (raw >= 1.0) {
        return 1.0f;
    }
    if (raw <= static_cast<double>(kDinosaurStunDelayScaleFloor)) {
        return kDinosaurStunDelayScaleFloor;
    }
    return static_cast<float>(raw);
}

// Mirrors SDinosaur::vtable[37] foam slowdown multiplier (0x0044DA38..0x0044DA95):
// When 0 < foamRemaining != foamMax, returns 0.75f * (foamRemaining / foamMax) + 0.25f.
// When unfoamed (foamRemaining == foamMax), invalid, or <= 0, returns 1.0f.
inline float computeDinosaurFoamSpeedScale(float foamRemaining, float foamMax) noexcept {
    if (!std::isfinite(foamMax) || foamMax <= 0.0f ||
        !std::isfinite(foamRemaining) || foamRemaining <= 0.0f ||
        foamRemaining >= foamMax) {
        return 1.0f;
    }
    const double raw = static_cast<double>(kDinosaurFoamSlowdownSlope) *
                           (static_cast<double>(foamRemaining) / static_cast<double>(foamMax)) +
                       static_cast<double>(kDinosaurFoamSlowdownFloor);
    if (raw >= 1.0) {
        return 1.0f;
    }
    if (raw <= static_cast<double>(kDinosaurFoamSlowdownFloor)) {
        return kDinosaurFoamSlowdownFloor;
    }
    return static_cast<float>(raw);
}

// Mirrors SDinosaur::vtable[37] tranq slowdown multiplier (0x0044DA98..0x0044DADC):
// When tranqRemaining < tranqMax, returns 0.4f * (tranqRemaining / tranqMax) + 0.6f.
// When untranq'd (tranqRemaining >= tranqMax) or invalid, returns 1.0f.
inline float computeDinosaurTranqSpeedScale(float tranqRemaining, float tranqMax) noexcept {
    if (!std::isfinite(tranqMax) || tranqMax <= 0.0f ||
        !std::isfinite(tranqRemaining) || tranqRemaining >= tranqMax) {
        return 1.0f;
    }
    if (tranqRemaining <= 0.0f) {
        return kDinosaurTranqSlowdownFloor;
    }
    const double raw = static_cast<double>(kDinosaurTranqSlowdownSlope) *
                           (static_cast<double>(tranqRemaining) / static_cast<double>(tranqMax)) +
                       static_cast<double>(kDinosaurTranqSlowdownFloor);
    if (raw >= 1.0) {
        return 1.0f;
    }
    if (raw <= static_cast<double>(kDinosaurTranqSlowdownFloor)) {
        return kDinosaurTranqSlowdownFloor;
    }
    return static_cast<float>(raw);
}

struct DinosaurHitVfxScale {
    float scaleA = 1.0f; // 0x0044BA65: [ebp-0x124]
    float scaleB = 1.0f; // 0x0044BA6F: [ebp-0x128]
};

// Mirrors SDinosaur::vtable[27] (0x0044BA65..0x0044BAC9):
// When actorScale < 0.5f, scaleA = 2.0f - actorScale and scaleB = actorScale * 0.15f + 0.85f.
inline DinosaurHitVfxScale computeDinosaurHitVfxScale(float actorScale) noexcept {
    DinosaurHitVfxScale out{};
    if (std::isfinite(actorScale) && actorScale < kDinosaurHitVfxSmallScaleThreshold) {
        out.scaleA = kDinosaurHitVfxScaleBase - actorScale;
        out.scaleB = actorScale * kDinosaurHitVfxSizeSlope + kDinosaurHitVfxSizeOffset;
    }
    return out;
}

// Mirrors SDinosaur::vtable[27] (0x0044BBA2..0x0044BBD0):
// When actor [+0x1dc] <= 0.0f, Stasis (3) and Foam (4) convert to Lethal (1).
inline std::uint32_t resolveDinosaurEffectiveDamageType(float field1dc,
                                                        std::uint32_t damageType) noexcept {
    if (std::isfinite(field1dc) && field1dc <= 0.0f &&
        (damageType == kDinosaurDamageTypeStasis || damageType == kDinosaurDamageTypeFoam)) {
        return kDinosaurDamageTypeLethal;
    }
    return damageType;
}

// Mirrors SDinosaur::vtable[27] (0x0044BBE4..0x0044BBF5 for type 1, 0x0044BE88..0x0044BE99 for type 2):
// Divides scaledDamage by actorScale (getScale(), 0x425a70). Non-finite or <= 0 actorScale returns 0.
inline float scaleDinosaurDamageByActorScale(float scaledDamage, float actorScale) noexcept {
    if (!std::isfinite(scaledDamage) || scaledDamage <= 0.0f ||
        !std::isfinite(actorScale) || actorScale <= 0.0f) {
        return 0.0f;
    }
    return static_cast<float>(static_cast<double>(scaledDamage) / static_cast<double>(actorScale));
}

// Mirrors SDinosaur::vtable[27] (0x0044BC1A..0x0044BC59 for type 1, 0x0044BEBD..0x0044BF1E for type 2):
// Returns 0.0f when remaining < 1.0f or maxPoints < 1.0f, else remaining / maxPoints.
inline float normalizeDinosaurRemainingRatio(float remaining, float maxPoints) noexcept {
    if (!std::isfinite(remaining) || !std::isfinite(maxPoints) ||
        remaining < 1.0f || maxPoints < 1.0f) {
        return 0.0f;
    }
    return static_cast<float>(static_cast<double>(remaining) / static_cast<double>(maxPoints));
}

struct DinosaurFoamHitResult {
    std::int32_t remainingHits = 0;
    bool completed = false;
};

// Mirrors SDinosaur::vtable[27] (0x0044BDF6..0x0044BE76):
// Each DmgType 4 (Foam) hit decrements [+0x390] by 1; reaching <= 0 clamps to 0 and completes foam capture.
inline DinosaurFoamHitResult stepDinosaurFoamHitCount(std::int32_t currentHitsRemaining) noexcept {
    DinosaurFoamHitResult out{};
    const std::int32_t next = currentHitsRemaining - 1;
    if (next <= 0) {
        out.remainingHits = 0;
        out.completed = true;
    } else {
        out.remainingHits = next;
        out.completed = false;
    }
    return out;
}

enum class ShotTraceStatus : std::uint8_t {
    Ok = 0,
    InvalidRay = 1,
    InvalidParameters = 2,
};

enum class ShotHitKind : std::uint8_t {
    None = 0,
    World = 1,
    Actor = 2,
};

enum class ActorVitalStatus : std::uint8_t {
    Awake = 0,
    Asleep = 1,
    Defeated = 2,
};

enum class ShotEffectMode : std::uint8_t {
    Damage = 0,   // Reduces health; transitions to Defeated when health reaches 0
    Sleep = 1,    // Nonlethal buildup on sleepMeter; transitions to Asleep at sleepThreshold
    Combined = 2, // Applies both health damage and sleep buildup (Defeated takes precedence)
    Stun = 3,     // Projectiles.sss DmgType 3 (StasisProj): temporary immobilization
    Foam = 4,     // Projectiles.sss DmgType 4 (FoamProj): builds foamMeter toward Dinosaurs.sss FoamPoints
    Shrink = 5,   // Projectiles.sss DmgType 5 (ShrinkProj): reduces scale scaled by Dinosaurs.sss ShrinkPct
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell swept-AABB shot query defaults (range/sweep mode).
struct ShotQuery {
    Point origin{0.0f, 0.0f, 0.0f};
    Point direction{0.0f, 0.0f, 1.0f};
    float maxDistance = 100.0f;            // Full segment length over sweepDurationSeconds (>= 0)
    float sweepDurationSeconds = 0.0f;     // Step duration for moving AABBs (0 = static hitscan)
    ActorId ownerId = kInvalidActorId;     // Excluded from actor hits when != kInvalidActorId
    bool hasWorldOcclusion = false;        // True if world geometry blocks the ray
    float worldOcclusionDistance = 0.0f;   // Distance along ray to world surface (>= 0)
    Point worldOcclusionNormal{0.0f, 0.0f, 0.0f}; // Optional outward normal of world surface
};

struct WorldOcclusionHit {
    bool hit = false;
    float distance = 0.0f;
    Point normal{0.0f, 0.0f, 0.0f};
};

struct ShotActorTarget {
    ActorId id = kInvalidActorId;
    Bounds bounds{};                       // World-space AABB at start of step (u = 0)
    Point velocity{0.0f, 0.0f, 0.0f};      // World units per second over sweepDurationSeconds
    bool active = true;                    // Inactive targets are skipped
};

struct ShotTraceResult {
    ShotTraceStatus status = ShotTraceStatus::Ok;
    ShotHitKind hitKind = ShotHitKind::None;
    ActorId hitActorId = kInvalidActorId;
    std::size_t hitActorIndex = kInvalidShotTargetIndex;
    float distance = 0.0f;                 // Distance traveled along unit ray direction
    float fraction = 0.0f;                 // Normalized sweep parameter u in [0, 1]
    float hitTimeSeconds = 0.0f;           // u * sweepDurationSeconds
    Point hitPoint{0.0f, 0.0f, 0.0f};
    Point hitNormal{0.0f, 0.0f, 0.0f};
    std::int32_t hitMaterialId = kInvalidHitMaterialId; // SDinosaur::vtable[27] (0x0044B92C): -1 default
    Point incomingDirection{}; // actual pellet / ballistic segment direction at impact
    bool startedInside = false;
    bool occludedByWorld = false;
    std::size_t testedActors = 0u;
    std::size_t skippedOwnerActors = 0u;
    std::size_t skippedInvalidActors = 0u;
};

struct ShotPayload {
    ShotEffectMode mode = ShotEffectMode::Damage;
    float healthDamage = 0.0f;             // Base health reduction before DamageScale (>= 0)
    float sleepDose = 0.0f;                // Abstract nonlethal sleep buildup (>= 0)
    bool wakeOnDamage = false;             // If true, non-fatal health damage wakes an Asleep actor
    float stunDose = 0.0f;                 // Projectiles.sss DmgType 3 (StasisProj) buildup (>= 0)
    float foamDose = 0.0f;                 // Projectiles.sss DmgType 4 (FoamProj) buildup (>= 0)
    float shrinkDose = 0.0f;               // Projectiles.sss DmgType 5 (ShrinkProj) buildup (>= 0)
    float damageScale = kDefaultDamageScale; // SDinosaur::vtable[27] "DamageScale" multiplier (default 1.0f)
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell actor vital-state defaults (health/sleep meter/decay/duration).
struct ActorVitalState {
    float maxHealth = 100.0f;
    float health = 100.0f;
    float sleepThreshold = 100.0f;         // Sleep meter required to enter Asleep (>= 0)
    float sleepMeter = 0.0f;               // Current buildup in [0, sleepThreshold]
    float sleepDecayPerSecond = 0.0f;      // Passive buildup decay while Awake (>= 0)
    float sleepDurationSeconds = 10.0f;    // Auto-wake timer (> 0) or 0 for indefinite sleep
    float sleepRemainingSeconds = 0.0f;    // Remaining auto-wake time while Asleep
    float sleepDelaySeconds = 0.0f;        // Delay (s) before entering Asleep (legacy countdown when tranqAbsorptionRatePerSec == 0)
    float sleepPendingSeconds = 0.0f;      // Remaining delay countdown once sleepMeter >= sleepThreshold while Awake
    // PrimalPrey.exe SDinosaur tranq mechanics (0x0044BE7B..0x0044BF5C, 0x0044AD8C..0x0044AEEA):
    //   - Incoming tranq dose is divided by physical Size/100 scale ([this+0xe4] via 0x00425A70)
    //     and queued into tranqAccum ([this+0x398] -> sleepPendingDose), whether Awake or Asleep.
    //   - Every tick while alive, tranqAccum absorbs at 76.0 pts/sec (0x005C1F74): filling
    //     sleepMeter while Awake and draining HitPoints via overdose once Asleep.
    //   - Default tranqAbsorptionRatePerSec == 0.0f preserves instant buildup for synthetic unit tests.
    float sleepPendingDose = 0.0f;         // Queued sedative bloodstream pool ([this+0x398])
    float tranqAbsorptionRatePerSec = 0.0f; // 76.0f for authentic PrimalPrey.exe dinosaurs (0x005C1F74)
    float tranqScaleDivisor = 1.0f;        // Physical Size/100 scale ([this+0xe4] via 0x00425A70)
    float stunMeter = 0.0f;                // Accumulated stasis/stun buildup
    float stunThreshold = 0.0f;            // Threshold to trigger temporary stun (0 = instant on any dose; PLACEHOLDER pending exe)
    float stunDurationSeconds = static_cast<float>(kDinosaurDefaultStunDelayMs) / 1000.0f; // 0x00448CEA (1000ms), 0x00449CD8 (StunDelayTime -> [+0x3a8]), 0x0044BDD4 (Stasis)
    float stunRemainingSeconds = 0.0f;     // Remaining temporary stun duration (> 0 = immobilized)
    float foamThreshold = 0.0f;            // Dinosaurs.sss FoamPoints (0 = disabled until populated)
    float foamMeter = 0.0f;                // Accumulated foam buildup
    std::int32_t foamHitsRemaining = 0;    // SDinosaur::vtable[27] [+0x390]: discrete foam hits remaining
    bool useDiscreteFoamHits = false;      // True to decrement foamHitsRemaining via stepDinosaurFoamHitCount
    bool foamed = false;                   // True once foamMeter >= foamThreshold or foamHitsRemaining reaches 0
    bool allowStasisAndFoam = true;        // False mirrors actor [+0x1dc] <= 0.0f (Stasis/Foam -> Lethal fallback)
    float shrinkPct = 100.0f;              // Dinosaurs.sss ShrinkPct raw scale: 50..110 (atof at 0x00449CB0..0x00449CC6; ctor default 1.0f at 0x00448CDD)
    float shrinkAmount = 0.0f;             // Accumulated shrink progress in [0, 100]
    float shrinkScale = 1.0f;              // Effective runtime scale factor in [0.1, 1.0] (0x0044BFC5/0x0044BFD8)
    bool useExeShrinkFormula = true;       // Steps shrinkScale via computeDinosaurShrinkScaleStep (0x0044BF6A..0x0044BFDC; verified vs Dinosaurs.sss/Projectiles.sss)
    bool immuneToDamage = false;
    bool immuneToSleep = false;
    ActorVitalStatus status = ActorVitalStatus::Awake;
    bool permanentSleep = false;           // v1.0.8: once tranquilized, stays asleep until killed or mission ends
};

inline bool isActorImmobilized(const ActorVitalState& state) noexcept {
    return state.status == ActorVitalStatus::Defeated ||
           state.status == ActorVitalStatus::Asleep ||
           state.foamed ||
           state.stunRemainingSeconds > 0.0f;
}

struct ShotApplyResult {
    bool affected = false;
    ActorVitalStatus previousStatus = ActorVitalStatus::Awake;
    ActorVitalStatus newStatus = ActorVitalStatus::Awake;
    float damageApplied = 0.0f;
    float sleepApplied = 0.0f;
    float stunApplied = 0.0f;
    float foamApplied = 0.0f;
    float shrinkApplied = 0.0f;
    bool transitionedToAsleep = false;
    bool transitionedToDefeated = false;
    bool transitionedToStunned = false;
    bool transitionedToFoamed = false;
    bool wokeFromDamage = false;
    bool convertedToLethalFallback = false; // True when Stasis(3)/Foam(4) fell back to Lethal(1) (0x0044BBA2..0x0044BBD0)
    std::uint32_t effectiveDamageType = 0u; // SDinosaur::vtable[27] damage type after [+0x1dc] fallback
    std::int32_t foamHitsRemaining = 0;     // Updated discrete [+0x390] count when useDiscreteFoamHits is true
};

struct ShotResolution {
    ShotTraceResult trace{};
    ShotApplyResult impact{};
};

// Ballistic flight parameters derived from Projectiles.sss (Velocity, Deceleration,
// DropAcceleration, Drift). Zero velocity disables ballistic stepping and falls back
// to straight-line traceShot/traceShotWithWorld.
struct BallisticParams {
    float velocity = 0.0f;             // Initial muzzle speed (m/s; >= 0)
    float deceleration = 0.0f;         // Linear drag deceleration (m/s/s; >= 0)
    float dropAcceleration = 0.0f;     // Gravity drop acceleration along -Y (m/s/s; >= 0)
    float drift = 0.0f;                // Wind drift multiplier (>= 0)
    Point windAcceleration{0.0f, 0.0f, 0.0f}; // World wind acceleration vector (m/s/s)
    std::uint32_t maxSubsteps = 16u;   // Maximum piecewise-linear sweep segments (>= 1)
};

inline bool isActiveBallistic(const BallisticParams& params) noexcept {
    const double v = static_cast<double>(params.velocity);
    if (!std::isfinite(v) || v <= 0.0) {
        return false;
    }
    const double decel = static_cast<double>(params.deceleration);
    const double drop = static_cast<double>(params.dropAcceleration);
    const double drift = static_cast<double>(params.drift);
    const bool hasWind =
        std::isfinite(drift) && drift > 0.0 &&
        std::isfinite(params.windAcceleration.x) &&
        std::isfinite(params.windAcceleration.y) &&
        std::isfinite(params.windAcceleration.z) &&
        (params.windAcceleration.x != 0.0f ||
         params.windAcceleration.y != 0.0f ||
         params.windAcceleration.z != 0.0f);
    return (std::isfinite(decel) && decel > 0.0) ||
           (std::isfinite(drop) && drop > 0.0) ||
           hasWind;
}

namespace detail {
namespace shot_trace {

inline constexpr double kMinDirectionLengthSq = 1.0e-24;

inline float normalizeZeroF(float value) noexcept {
    return value == 0.0f ? 0.0f : value;
}

inline float safeNarrowF(double value) noexcept {
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    constexpr double kMaxF = static_cast<double>((std::numeric_limits<float>::max)());
    if (value > kMaxF) {
        return (std::numeric_limits<float>::max)();
    }
    if (value < -kMaxF) {
        return -(std::numeric_limits<float>::max)();
    }
    return normalizeZeroF(static_cast<float>(value));
}

inline bool isFinitePoint(Point p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline bool isValidBounds(const Bounds& b) noexcept {
    return isFinitePoint(b.min) && isFinitePoint(b.max) &&
           b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z;
}

inline double sanitizeNonNegativeD(float value) noexcept {
    const double d = static_cast<double>(value);
    return (std::isfinite(d) && d > 0.0) ? d : 0.0;
}

inline double clampD(double value, double lo, double hi) noexcept {
    if (value < lo) {
        return lo;
    }
    if (value > hi) {
        return hi;
    }
    return value;
}

inline bool tryNormalizeDirection(Point dir, double& ux, double& uy, double& uz) noexcept {
    if (!isFinitePoint(dir)) {
        return false;
    }
    const double dx = static_cast<double>(dir.x);
    const double dy = static_cast<double>(dir.y);
    const double dz = static_cast<double>(dir.z);
    const double lenSq = dx * dx + dy * dy + dz * dz;
    if (!std::isfinite(lenSq) || lenSq <= kMinDirectionLengthSq) {
        return false;
    }
    const double len = std::sqrt(lenSq);
    if (!std::isfinite(len) || len <= 0.0) {
        return false;
    }
    ux = dx / len;
    uy = dy / len;
    uz = dz / len;
    return std::isfinite(ux) && std::isfinite(uy) && std::isfinite(uz);
}

inline bool isValidEffectMode(ShotEffectMode mode) noexcept {
    return mode == ShotEffectMode::Damage ||
           mode == ShotEffectMode::Sleep ||
           mode == ShotEffectMode::Combined ||
           mode == ShotEffectMode::Stun ||
           mode == ShotEffectMode::Foam ||
           mode == ShotEffectMode::Shrink;
}

struct SlabHit {
    bool hit = false;
    bool startedInside = false;
    double uEnter = 0.0;
    int enterAxis = -1;
    double enterSign = 0.0;
};

// Exact swept point-vs-moving-AABB slab test in relative coordinates:
//   P(u) in B(u)  <=>  P0 + u * (D_shot - D_actor) in [bMin, bMax], for u in [0, uMax].
inline SlabHit intersectSweptAabb(const double p0[3],
                                  const double dRel[3],
                                  const double bMin[3],
                                  const double bMax[3],
                                  double uMax) noexcept {
    SlabHit out{};
    double tEnter = 0.0;
    double tExit = uMax;
    int enterAxis = -1;
    double enterSign = 0.0;

    for (int axis = 0; axis < 3; ++axis) {
        const double d = dRel[axis];
        if (d == 0.0) {
            if (p0[axis] < bMin[axis] || p0[axis] > bMax[axis]) {
                return out;
            }
            continue;
        }

        double t0 = (bMin[axis] - p0[axis]) / d;
        double t1 = (bMax[axis] - p0[axis]) / d;
        if (std::isnan(t0) || std::isnan(t1)) {
            return out;
        }

        double axisSign = -1.0;
        if (d < 0.0) {
            const double tmp = t0;
            t0 = t1;
            t1 = tmp;
            axisSign = 1.0;
        }

        if (t0 > tEnter) {
            tEnter = t0;
            enterAxis = axis;
            enterSign = axisSign;
        }
        if (t1 < tExit) {
            tExit = t1;
        }
        if (tEnter > tExit) {
            return out;
        }
    }

    out.hit = true;
    out.startedInside = (enterAxis < 0);
    out.uEnter = tEnter;
    out.enterAxis = enterAxis;
    out.enterSign = enterSign;
    return out;
}

} // namespace shot_trace
} // namespace detail

// Builds a world-space AABB from center and non-negative half-extents.
inline Bounds makeCenterHalfExtentsBounds(Point center, Point halfExtents) noexcept {
    const double cx = std::isfinite(center.x) ? static_cast<double>(center.x) : 0.0;
    const double cy = std::isfinite(center.y) ? static_cast<double>(center.y) : 0.0;
    const double cz = std::isfinite(center.z) ? static_cast<double>(center.z) : 0.0;
    const double hx = detail::shot_trace::sanitizeNonNegativeD(halfExtents.x);
    const double hy = detail::shot_trace::sanitizeNonNegativeD(halfExtents.y);
    const double hz = detail::shot_trace::sanitizeNonNegativeD(halfExtents.z);
    Bounds b{};
    b.min = Point{
        detail::shot_trace::safeNarrowF(cx - hx),
        detail::shot_trace::safeNarrowF(cy - hy),
        detail::shot_trace::safeNarrowF(cz - hz),
    };
    b.max = Point{
        detail::shot_trace::safeNarrowF(cx + hx),
        detail::shot_trace::safeNarrowF(cy + hy),
        detail::shot_trace::safeNarrowF(cz + hz),
    };
    return b;
}

// Translates and uniformly scales a model-space Bounds (e.g. from core/bounds.hpp) into world space.
inline Bounds makeWorldBounds(Point position, const Bounds& localBounds, float scale = 1.0f) noexcept {
    const double px = std::isfinite(position.x) ? static_cast<double>(position.x) : 0.0;
    const double py = std::isfinite(position.y) ? static_cast<double>(position.y) : 0.0;
    const double pz = std::isfinite(position.z) ? static_cast<double>(position.z) : 0.0;
    const double s = std::isfinite(scale) ? static_cast<double>(scale) : 1.0;

    auto axisRange = [](double pos, float loF, float hiF, double sc, float& outMin, float& outMax) noexcept {
        const double a = pos + (std::isfinite(loF) ? static_cast<double>(loF) : 0.0) * sc;
        const double b = pos + (std::isfinite(hiF) ? static_cast<double>(hiF) : 0.0) * sc;
        const double lo = (a < b) ? a : b;
        const double hi = (a < b) ? b : a;
        outMin = detail::shot_trace::safeNarrowF(lo);
        outMax = detail::shot_trace::safeNarrowF(hi);
    };

    Bounds out{};
    axisRange(px, localBounds.min.x, localBounds.max.x, s, out.min.x, out.max.x);
    axisRange(py, localBounds.min.y, localBounds.max.y, s, out.min.y, out.max.y);
    axisRange(pz, localBounds.min.z, localBounds.max.z, s, out.min.z, out.max.z);
    return out;
}

// Evaluates a moving actor's world-space AABB at elapsed time `elapsedSeconds`.
inline Bounds actorBoundsAtTime(const ShotActorTarget& target, float elapsedSeconds) noexcept {
    const double t = std::isfinite(elapsedSeconds) ? static_cast<double>(elapsedSeconds) : 0.0;
    const double dx = std::isfinite(target.velocity.x) ? static_cast<double>(target.velocity.x) * t : 0.0;
    const double dy = std::isfinite(target.velocity.y) ? static_cast<double>(target.velocity.y) * t : 0.0;
    const double dz = std::isfinite(target.velocity.z) ? static_cast<double>(target.velocity.z) * t : 0.0;
    Bounds out{};
    out.min = Point{
        detail::shot_trace::safeNarrowF(static_cast<double>(target.bounds.min.x) + dx),
        detail::shot_trace::safeNarrowF(static_cast<double>(target.bounds.min.y) + dy),
        detail::shot_trace::safeNarrowF(static_cast<double>(target.bounds.min.z) + dz),
    };
    out.max = Point{
        detail::shot_trace::safeNarrowF(static_cast<double>(target.bounds.max.x) + dx),
        detail::shot_trace::safeNarrowF(static_cast<double>(target.bounds.max.y) + dy),
        detail::shot_trace::safeNarrowF(static_cast<double>(target.bounds.max.z) + dz),
    };
    return out;
}

// Builds a ShotQuery from an explicit ray (compatible with pp::CameraPose::eye / lookDirection).
inline ShotQuery makeShotQueryFromRay(Point origin,
                                      Point direction,
                                      float maxDistance,
                                      float sweepDurationSeconds = 0.0f,
                                      ActorId ownerId = kInvalidActorId) noexcept {
    ShotQuery q{};
    q.origin = origin;
    q.direction = direction;
    q.maxDistance = maxDistance;
    q.sweepDurationSeconds = sweepDurationSeconds;
    q.ownerId = ownerId;
    return q;
}

// Builds a ShotQuery from segment endpoints [start, end] over sweepDurationSeconds.
inline ShotQuery makeShotQueryFromSegment(Point start,
                                          Point end,
                                          float sweepDurationSeconds = 0.0f,
                                          ActorId ownerId = kInvalidActorId) noexcept {
    ShotQuery q{};
    q.origin = start;
    q.sweepDurationSeconds = sweepDurationSeconds;
    q.ownerId = ownerId;
    if (!detail::shot_trace::isFinitePoint(start) || !detail::shot_trace::isFinitePoint(end)) {
        q.direction = Point{0.0f, 0.0f, 0.0f};
        q.maxDistance = -1.0f;
        return q;
    }
    const double dx = static_cast<double>(end.x) - static_cast<double>(start.x);
    const double dy = static_cast<double>(end.y) - static_cast<double>(start.y);
    const double dz = static_cast<double>(end.z) - static_cast<double>(start.z);
    const double lenSq = dx * dx + dy * dy + dz * dz;
    if (!std::isfinite(lenSq)) {
        q.direction = Point{0.0f, 0.0f, 0.0f};
        q.maxDistance = -1.0f;
        return q;
    }
    const double len = std::sqrt(lenSq);
    if (len <= 0.0) {
        q.direction = Point{0.0f, 0.0f, 1.0f};
        q.maxDistance = 0.0f;
        return q;
    }
    q.direction = Point{
        detail::shot_trace::safeNarrowF(dx / len),
        detail::shot_trace::safeNarrowF(dy / len),
        detail::shot_trace::safeNarrowF(dz / len),
    };
    q.maxDistance = detail::shot_trace::safeNarrowF(len);
    return q;
}

// PLACEHOLDER: pending PrimalPrey.exe parity — shell hit resolution, owner exclusion, tie-breaking, and world occlusion rules.
// Traces a simulated first-person shot segment against moving actor AABBs with:
//   - Owner exclusion (`query.ownerId != kInvalidActorId && target.id == query.ownerId`)
//   - World occlusion cap (actors must be hit strictly before `worldOcclusionDistance`)
//   - Deterministic nearest-hit selection (minimum sweep fraction u, then ActorId, then index)
inline ShotTraceResult traceShot(const ShotQuery& query,
                                 const ShotActorTarget* targets,
                                 std::size_t targetCount) noexcept {
    ShotTraceResult result{};

    double ux = 0.0;
    double uy = 0.0;
    double uz = 0.0;
    if (!detail::shot_trace::isFinitePoint(query.origin) ||
        !detail::shot_trace::tryNormalizeDirection(query.direction, ux, uy, uz)) {
        result.status = ShotTraceStatus::InvalidRay;
        return result;
    }

    const double maxDist = static_cast<double>(query.maxDistance);
    const double dt = static_cast<double>(query.sweepDurationSeconds);
    if (!std::isfinite(maxDist) || maxDist < 0.0 ||
        !std::isfinite(dt) || dt < 0.0) {
        result.status = ShotTraceStatus::InvalidParameters;
        return result;
    }

    if (query.hasWorldOcclusion) {
        const double occ = static_cast<double>(query.worldOcclusionDistance);
        if (!std::isfinite(occ) || occ < 0.0) {
            result.status = ShotTraceStatus::InvalidParameters;
            return result;
        }
    }

    if (targets == nullptr && targetCount > 0u) {
        result.status = ShotTraceStatus::InvalidParameters;
        return result;
    }

    const double worldOccDist = static_cast<double>(query.worldOcclusionDistance);
    const bool worldBlocksWithinRange = query.hasWorldOcclusion && (worldOccDist <= maxDist);

    // Preserve shot speed (maxDist / dt) when capping the sweep interval at world occlusion.
    double uMax = 1.0;
    if (worldBlocksWithinRange) {
        uMax = (maxDist > 0.0) ? (worldOccDist / maxDist) : 0.0;
    }

    const double p0[3] = {
        static_cast<double>(query.origin.x),
        static_cast<double>(query.origin.y),
        static_cast<double>(query.origin.z),
    };
    const double dShot[3] = {
        ux * maxDist,
        uy * maxDist,
        uz * maxDist,
    };

    bool foundActor = false;
    double bestU = uMax;
    ActorId bestActorId = kInvalidActorId;
    std::size_t bestIndex = kInvalidShotTargetIndex;
    detail::shot_trace::SlabHit bestSlab{};

    for (std::size_t i = 0u; i < targetCount; ++i) {
        const ShotActorTarget& target = targets[i];
        if (!target.active) {
            continue;
        }
        if (query.ownerId != kInvalidActorId && target.id == query.ownerId) {
            ++result.skippedOwnerActors;
            continue;
        }
        if (!detail::shot_trace::isValidBounds(target.bounds) ||
            !detail::shot_trace::isFinitePoint(target.velocity)) {
            ++result.skippedInvalidActors;
            continue;
        }

        const double dRel[3] = {
            dShot[0] - static_cast<double>(target.velocity.x) * dt,
            dShot[1] - static_cast<double>(target.velocity.y) * dt,
            dShot[2] - static_cast<double>(target.velocity.z) * dt,
        };
        if (!std::isfinite(dRel[0]) || !std::isfinite(dRel[1]) || !std::isfinite(dRel[2])) {
            ++result.skippedInvalidActors;
            continue;
        }

        ++result.testedActors;

        const double bMin[3] = {
            static_cast<double>(target.bounds.min.x),
            static_cast<double>(target.bounds.min.y),
            static_cast<double>(target.bounds.min.z),
        };
        const double bMax[3] = {
            static_cast<double>(target.bounds.max.x),
            static_cast<double>(target.bounds.max.y),
            static_cast<double>(target.bounds.max.z),
        };

        const double searchMaxU = foundActor ? bestU : uMax;
        const detail::shot_trace::SlabHit slab =
            detail::shot_trace::intersectSweptAabb(p0, dRel, bMin, bMax, searchMaxU);
        if (!slab.hit) {
            continue;
        }

        // World surface strictly occludes actor hits at or beyond worldOccDist.
        const double hitDist = slab.uEnter * maxDist;
        if (worldBlocksWithinRange && !(hitDist < worldOccDist)) {
            continue;
        }

        const bool isBetter = !foundActor ||
                              (slab.uEnter < bestU) ||
                              (slab.uEnter == bestU && target.id < bestActorId) ||
                              (slab.uEnter == bestU && target.id == bestActorId && i < bestIndex);
        if (isBetter) {
            foundActor = true;
            bestU = slab.uEnter;
            bestActorId = target.id;
            bestIndex = i;
            bestSlab = slab;
        }
    }

    if (foundActor) {
        const double hitDist = bestU * maxDist;
        result.hitKind = ShotHitKind::Actor;
        result.incomingDirection = query.direction;
        result.hitActorId = bestActorId;
        result.hitActorIndex = bestIndex;
        result.distance = detail::shot_trace::safeNarrowF(hitDist);
        result.fraction = detail::shot_trace::safeNarrowF(bestU);
        result.hitTimeSeconds = detail::shot_trace::safeNarrowF(bestU * dt);
        result.hitPoint = Point{
            detail::shot_trace::safeNarrowF(p0[0] + ux * hitDist),
            detail::shot_trace::safeNarrowF(p0[1] + uy * hitDist),
            detail::shot_trace::safeNarrowF(p0[2] + uz * hitDist),
        };
        result.startedInside = bestSlab.startedInside;
        if (bestSlab.startedInside) {
            result.hitNormal = Point{
                detail::shot_trace::safeNarrowF(-ux),
                detail::shot_trace::safeNarrowF(-uy),
                detail::shot_trace::safeNarrowF(-uz),
            };
        } else {
            double n[3] = {0.0, 0.0, 0.0};
            n[bestSlab.enterAxis] = bestSlab.enterSign;
            result.hitNormal = Point{
                detail::shot_trace::safeNarrowF(n[0]),
                detail::shot_trace::safeNarrowF(n[1]),
                detail::shot_trace::safeNarrowF(n[2]),
            };
        }
        return result;
    }

    if (worldBlocksWithinRange) {
        result.hitKind = ShotHitKind::World;
        result.occludedByWorld = true;
        result.distance = detail::shot_trace::safeNarrowF(worldOccDist);
        result.fraction = detail::shot_trace::safeNarrowF(uMax);
        result.hitTimeSeconds = detail::shot_trace::safeNarrowF(uMax * dt);
        result.hitPoint = Point{
            detail::shot_trace::safeNarrowF(p0[0] + ux * worldOccDist),
            detail::shot_trace::safeNarrowF(p0[1] + uy * worldOccDist),
            detail::shot_trace::safeNarrowF(p0[2] + uz * worldOccDist),
        };
        double nx = 0.0;
        double ny = 0.0;
        double nz = 0.0;
        if (detail::shot_trace::tryNormalizeDirection(query.worldOcclusionNormal, nx, ny, nz)) {
            result.hitNormal = Point{
                detail::shot_trace::safeNarrowF(nx),
                detail::shot_trace::safeNarrowF(ny),
                detail::shot_trace::safeNarrowF(nz),
            };
        } else {
            result.hitNormal = Point{
                detail::shot_trace::safeNarrowF(-ux),
                detail::shot_trace::safeNarrowF(-uy),
                detail::shot_trace::safeNarrowF(-uz),
            };
        }
        return result;
    }

    result.hitKind = ShotHitKind::None;
    result.distance = detail::shot_trace::safeNarrowF(maxDist);
    result.fraction = 1.0f;
    result.hitTimeSeconds = detail::shot_trace::safeNarrowF(dt);
    result.hitPoint = Point{
        detail::shot_trace::safeNarrowF(p0[0] + dShot[0]),
        detail::shot_trace::safeNarrowF(p0[1] + dShot[1]),
        detail::shot_trace::safeNarrowF(p0[2] + dShot[2]),
    };
    return result;
}

inline ShotTraceResult traceShot(const ShotQuery& query,
                                 const std::vector<ShotActorTarget>& targets) noexcept {
    return traceShot(query, targets.empty() ? nullptr : targets.data(), targets.size());
}

// Convenience trace accepting a world-occlusion callable:
//   WorldOcclusionHit occluder(Point origin, Point unitDirection, float maxDistance)
template <typename WorldOccluder>
inline ShotTraceResult traceShotWithWorld(const ShotQuery& baseQuery,
                                          const ShotActorTarget* targets,
                                          std::size_t targetCount,
                                          WorldOccluder&& worldOccluder) {
    ShotQuery query = baseQuery;
    double ux = 0.0;
    double uy = 0.0;
    double uz = 0.0;
    const double maxDist = static_cast<double>(query.maxDistance);
    const double dt = static_cast<double>(query.sweepDurationSeconds);
    const bool existingWorldValid =
        !query.hasWorldOcclusion ||
        (std::isfinite(static_cast<double>(query.worldOcclusionDistance)) &&
         static_cast<double>(query.worldOcclusionDistance) >= 0.0);
    if (detail::shot_trace::isFinitePoint(query.origin) &&
        detail::shot_trace::tryNormalizeDirection(query.direction, ux, uy, uz) &&
        std::isfinite(maxDist) && maxDist >= 0.0 &&
        std::isfinite(dt) && dt >= 0.0 &&
        existingWorldValid) {
        const Point unitDir{
            detail::shot_trace::safeNarrowF(ux),
            detail::shot_trace::safeNarrowF(uy),
            detail::shot_trace::safeNarrowF(uz),
        };
        const WorldOcclusionHit worldHit = worldOccluder(query.origin, unitDir, query.maxDistance);
        if (worldHit.hit) {
            const double d = static_cast<double>(worldHit.distance);
            if (!std::isfinite(d) || d < 0.0) {
                ShotTraceResult invalid{};
                invalid.status = ShotTraceStatus::InvalidParameters;
                return invalid;
            }
            if (!query.hasWorldOcclusion || d < static_cast<double>(query.worldOcclusionDistance)) {
                query.hasWorldOcclusion = true;
                query.worldOcclusionDistance = worldHit.distance;
                query.worldOcclusionNormal = worldHit.normal;
            }
        }
    }
    return traceShot(query, targets, targetCount);
}

template <typename WorldOccluder>
inline ShotTraceResult traceShotWithWorld(const ShotQuery& baseQuery,
                                          const std::vector<ShotActorTarget>& targets,
                                          WorldOccluder&& worldOccluder) {
    return traceShotWithWorld(baseQuery,
                              targets.empty() ? nullptr : targets.data(),
                              targets.size(),
                              static_cast<WorldOccluder&&>(worldOccluder));
}

// Evaluates ballistic projectile position at elapsed flight time `timeSeconds`.
// Longitudinal speed decelerates linearly (`v(t) = max(0, v0 - decel * t)`), gravity
// drops along -Y by `0.5 * dropAcceleration * t^2`, and wind shifts by
// `0.5 * drift * windAcceleration * t^2`.
inline Point sampleBallisticPosition(Point origin,
                                     Point unitDirection,
                                     const BallisticParams& params,
                                     float timeSeconds) noexcept {
    const double t = detail::shot_trace::sanitizeNonNegativeD(timeSeconds);
    const double v0 = detail::shot_trace::sanitizeNonNegativeD(params.velocity);
    const double decel = detail::shot_trace::sanitizeNonNegativeD(params.deceleration);
    const double drop = detail::shot_trace::sanitizeNonNegativeD(params.dropAcceleration);
    const double drift = detail::shot_trace::sanitizeNonNegativeD(params.drift);

    double tEff = t;
    if (decel > 0.0) {
        const double tStop = v0 / decel;
        if (tEff > tStop) {
            tEff = tStop;
        }
    }
    const double s = v0 * tEff - 0.5 * decel * tEff * tEff;
    const double halfTSq = 0.5 * t * t;
    const double wx = std::isfinite(params.windAcceleration.x) ? static_cast<double>(params.windAcceleration.x) : 0.0;
    const double wy = std::isfinite(params.windAcceleration.y) ? static_cast<double>(params.windAcceleration.y) : 0.0;
    const double wz = std::isfinite(params.windAcceleration.z) ? static_cast<double>(params.windAcceleration.z) : 0.0;

    return Point{
        detail::shot_trace::safeNarrowF(static_cast<double>(origin.x) + static_cast<double>(unitDirection.x) * s + wx * drift * halfTSq),
        detail::shot_trace::safeNarrowF(static_cast<double>(origin.y) + static_cast<double>(unitDirection.y) * s - drop * halfTSq + wy * drift * halfTSq),
        detail::shot_trace::safeNarrowF(static_cast<double>(origin.z) + static_cast<double>(unitDirection.z) * s + wz * drift * halfTSq),
    };
}

// Computes the longitudinal flight time needed to travel `distance` under linear deceleration.
// If deceleration stops the projectile before `distance`, returns the stopping time.
inline double ballisticFlightTimeForDistance(const BallisticParams& params, double distance) noexcept {
    const double v0 = detail::shot_trace::sanitizeNonNegativeD(params.velocity);
    if (v0 <= 0.0 || distance <= 0.0) {
        return 0.0;
    }
    const double decel = detail::shot_trace::sanitizeNonNegativeD(params.deceleration);
    if (decel <= 0.0) {
        return distance / v0;
    }
    const double maxReach = (v0 * v0) / (2.0 * decel);
    if (distance >= maxReach) {
        return v0 / decel;
    }
    const double disc = v0 * v0 - 2.0 * decel * distance;
    return (v0 - std::sqrt(disc > 0.0 ? disc : 0.0)) / decel;
}

// Traces a ballistic projectile arc using piecewise-linear swept segments against moving
// actor AABBs and a world-occlusion callable. Falls back to straight-line traceShotWithWorld
// when ballistic parameters are inactive (velocity == 0 or no drop/drag/wind).
template <typename WorldOccluder>
inline ShotTraceResult traceBallisticShotWithWorld(const ShotQuery& baseQuery,
                                                   const BallisticParams& ballistic,
                                                   const ShotActorTarget* targets,
                                                   std::size_t targetCount,
                                                   WorldOccluder&& worldOccluder) {
    if (!isActiveBallistic(ballistic) || baseQuery.maxDistance <= 0.0f) {
        return traceShotWithWorld(
            baseQuery, targets, targetCount, static_cast<WorldOccluder&&>(worldOccluder));
    }

    double ux = 0.0;
    double uy = 0.0;
    double uz = 0.0;
    if (!detail::shot_trace::isFinitePoint(baseQuery.origin) ||
        !detail::shot_trace::tryNormalizeDirection(baseQuery.direction, ux, uy, uz)) {
        ShotTraceResult invalid{};
        invalid.status = ShotTraceStatus::InvalidRay;
        return invalid;
    }

    const double maxDist = static_cast<double>(baseQuery.maxDistance);
    const double v0 = detail::shot_trace::sanitizeNonNegativeD(ballistic.velocity);
    const double decel = detail::shot_trace::sanitizeNonNegativeD(ballistic.deceleration);
    const double baseDt = static_cast<double>(baseQuery.sweepDurationSeconds);
    if (!std::isfinite(maxDist) || maxDist < 0.0 ||
        !std::isfinite(baseDt) || baseDt < 0.0 ||
        (targets == nullptr && targetCount > 0u)) {
        ShotTraceResult invalid{};
        invalid.status = ShotTraceStatus::InvalidParameters;
        return invalid;
    }
    if (baseQuery.hasWorldOcclusion) {
        const double occ = static_cast<double>(baseQuery.worldOcclusionDistance);
        if (!std::isfinite(occ) || occ < 0.0) {
            ShotTraceResult invalid{};
            invalid.status = ShotTraceStatus::InvalidParameters;
            return invalid;
        }
    }

    const Point unitDir{
        detail::shot_trace::safeNarrowF(ux),
        detail::shot_trace::safeNarrowF(uy),
        detail::shot_trace::safeNarrowF(uz),
    };

    double maxReach = maxDist;
    if (decel > 0.0) {
        const double stopDist = (v0 * v0) / (2.0 * decel);
        if (stopDist < maxReach) {
            maxReach = stopDist;
        }
    }
    if (baseQuery.hasWorldOcclusion && static_cast<double>(baseQuery.worldOcclusionDistance) < maxReach) {
        maxReach = static_cast<double>(baseQuery.worldOcclusionDistance);
    }

    const double totalFlightTime = ballisticFlightTimeForDistance(ballistic, maxReach);
    const std::uint32_t maxSteps = (ballistic.maxSubsteps >= 1u && ballistic.maxSubsteps <= 64u)
                                       ? ballistic.maxSubsteps
                                       : (ballistic.maxSubsteps > 64u ? 64u : 1u);
    std::uint32_t steps = static_cast<std::uint32_t>(std::ceil(maxReach / 8.0));
    if (steps < 1u) steps = 1u;
    if (steps > maxSteps) steps = maxSteps;

    double cumulativeArc = 0.0;
    Point prevPt = baseQuery.origin;
    ShotTraceResult lastResult{};
    lastResult.status = ShotTraceStatus::Ok;
    lastResult.hitKind = ShotHitKind::None;

    for (std::uint32_t si = 0u; si < steps; ++si) {
        const double t0 = totalFlightTime * (static_cast<double>(si) / static_cast<double>(steps));
        const double t1 = totalFlightTime * (static_cast<double>(si + 1u) / static_cast<double>(steps));
        const Point nextPt = sampleBallisticPosition(
            baseQuery.origin, unitDir, ballistic, detail::shot_trace::safeNarrowF(t1));

        ShotQuery segQuery = makeShotQueryFromSegment(prevPt, nextPt, 0.0f, baseQuery.ownerId);
        if (baseQuery.hasWorldOcclusion) {
            const double remainingOcc = static_cast<double>(baseQuery.worldOcclusionDistance) - cumulativeArc;
            if (remainingOcc <= static_cast<double>(segQuery.maxDistance)) {
                segQuery.hasWorldOcclusion = true;
                segQuery.worldOcclusionDistance = detail::shot_trace::safeNarrowF(
                    remainingOcc > 0.0 ? remainingOcc : 0.0);
                segQuery.worldOcclusionNormal = baseQuery.worldOcclusionNormal;
            }
        }

        const ShotTraceResult segRes = traceShotWithWorld(
            segQuery, targets, targetCount, static_cast<WorldOccluder&&>(worldOccluder));
        if (segRes.status != ShotTraceStatus::Ok) {
            return segRes;
        }

        if (segRes.hitKind == ShotHitKind::Actor || segRes.hitKind == ShotHitKind::World) {
            const double hitDist = cumulativeArc + static_cast<double>(segRes.distance);
            const double hitFrac = (maxDist > 0.0) ? detail::shot_trace::clampD(hitDist / maxDist, 0.0, 1.0) : 0.0;
            const double segFrac = static_cast<double>(segRes.fraction);
            ShotTraceResult out = segRes;
            out.distance = detail::shot_trace::safeNarrowF(hitDist);
            out.fraction = detail::shot_trace::safeNarrowF(hitFrac);
            out.hitTimeSeconds = detail::shot_trace::safeNarrowF(t0 + (t1 - t0) * segFrac);
            return out;
        }

        cumulativeArc += static_cast<double>(segQuery.maxDistance);
        prevPt = nextPt;
        lastResult = segRes;
    }

    lastResult.hitKind = ShotHitKind::None;
    lastResult.distance = detail::shot_trace::safeNarrowF(cumulativeArc);
    lastResult.fraction = detail::shot_trace::safeNarrowF(
        maxDist > 0.0 ? detail::shot_trace::clampD(cumulativeArc / maxDist, 0.0, 1.0) : 1.0);
    lastResult.hitTimeSeconds = detail::shot_trace::safeNarrowF(totalFlightTime);
    lastResult.hitPoint = prevPt;
    return lastResult;
}

// Sanitizes and enforces invariants on an ActorVitalState.
inline void normalizeActorVitalState(ActorVitalState& state) noexcept {
    const double maxHp = detail::shot_trace::sanitizeNonNegativeD(state.maxHealth);
    const double sleepThresh = detail::shot_trace::sanitizeNonNegativeD(state.sleepThreshold);
    const double sleepDecay = detail::shot_trace::sanitizeNonNegativeD(state.sleepDecayPerSecond);
    const double sleepDur = detail::shot_trace::sanitizeNonNegativeD(state.sleepDurationSeconds);

    state.maxHealth = detail::shot_trace::safeNarrowF(maxHp);
    state.sleepThreshold = detail::shot_trace::safeNarrowF(sleepThresh);
    state.sleepDecayPerSecond = detail::shot_trace::safeNarrowF(sleepDecay);
    state.sleepDurationSeconds = detail::shot_trace::safeNarrowF(sleepDur);
    state.sleepDelaySeconds = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.sleepDelaySeconds));
    state.stunMeter = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.stunMeter));
    state.stunThreshold = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.stunThreshold));
    state.stunDurationSeconds = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.stunDurationSeconds));
    state.stunRemainingSeconds = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.stunRemainingSeconds));
    state.foamThreshold = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.foamThreshold));
    state.foamMeter = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.foamMeter));
    state.shrinkPct = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.shrinkPct));
    const double rawShrinkAmt = detail::shot_trace::sanitizeNonNegativeD(state.shrinkAmount);
    state.shrinkAmount = detail::shot_trace::safeNarrowF(detail::shot_trace::clampD(rawShrinkAmt, 0.0, 100.0));
    const double rawShrinkScale = std::isfinite(static_cast<double>(state.shrinkScale))
                                      ? static_cast<double>(state.shrinkScale)
                                      : 1.0;
    state.shrinkScale = detail::shot_trace::safeNarrowF(
        detail::shot_trace::clampD(rawShrinkScale, static_cast<double>(kDinosaurShrinkMinScale), 1.0));

    state.sleepPendingDose = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.sleepPendingDose));
    state.tranqAbsorptionRatePerSec = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.tranqAbsorptionRatePerSec));
    if (!std::isfinite(state.tranqScaleDivisor) || state.tranqScaleDivisor <= 0.0f) {
        state.tranqScaleDivisor = 1.0f;
    }

    const double rawHp = detail::shot_trace::sanitizeNonNegativeD(state.health);
    const double hp = detail::shot_trace::clampD(rawHp, 0.0, maxHp);

    if (state.status == ActorVitalStatus::Defeated || hp <= 0.0) {
        state.status = ActorVitalStatus::Defeated;
        state.health = 0.0f;
        state.sleepMeter = 0.0f;
        state.sleepRemainingSeconds = 0.0f;
        state.sleepPendingSeconds = 0.0f;
        state.sleepPendingDose = 0.0f;
        return;
    }

    state.health = detail::shot_trace::safeNarrowF(hp);

    if (state.status == ActorVitalStatus::Asleep) {
        state.sleepMeter = state.sleepThreshold;
        state.sleepRemainingSeconds =
            detail::shot_trace::safeNarrowF(detail::shot_trace::sanitizeNonNegativeD(state.sleepRemainingSeconds));
        state.sleepPendingSeconds = 0.0f;
        return;
    }

    state.status = ActorVitalStatus::Awake;
    const double rawSleep = detail::shot_trace::sanitizeNonNegativeD(state.sleepMeter);
    state.sleepMeter = detail::shot_trace::safeNarrowF(detail::shot_trace::clampD(rawSleep, 0.0, sleepThresh));
    state.sleepRemainingSeconds = 0.0f;
    state.sleepPendingSeconds = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.sleepPendingSeconds));
}

// PLACEHOLDER: pending PrimalPrey.exe parity — shell damage/sleep vital-state transition and wake-on-damage rules.
// Applies a game shot payload (health damage and/or nonlethal sleep dose) to an actor's vital state.
inline ShotApplyResult applyShotPayload(ActorVitalState& state, const ShotPayload& payload) noexcept {
    normalizeActorVitalState(state);

    ShotApplyResult out{};
    out.previousStatus = state.status;
    out.newStatus = state.status;

    if (state.status == ActorVitalStatus::Defeated ||
        !detail::shot_trace::isValidEffectMode(payload.mode)) {
        return out;
    }

    if (payload.mode == ShotEffectMode::Stun) {
        const std::uint32_t effType = resolveDinosaurEffectiveDamageType(
            state.allowStasisAndFoam ? 1.0f : 0.0f, kDinosaurDamageTypeStasis);
        out.effectiveDamageType = effType;
        if (effType == kDinosaurDamageTypeLethal) {
            out.convertedToLethalFallback = true;
            if (!state.immuneToDamage) {
                const float rawScaled = scaleShotDamageByZone(payload.healthDamage, payload.damageScale);
                const float dmg = scaleDinosaurDamageByActorScale(rawScaled, state.shrinkScale);
                const double damageIn = detail::shot_trace::sanitizeNonNegativeD(dmg);
                if (damageIn > 0.0) {
                    const double prevHp = static_cast<double>(state.health);
                    const double clampedHp = (prevHp - damageIn) > 0.0 ? (prevHp - damageIn) : 0.0;
                    state.health = detail::shot_trace::safeNarrowF(clampedHp);
                    out.damageApplied = detail::shot_trace::safeNarrowF(prevHp - clampedHp);
                    out.affected = (prevHp - clampedHp) > 0.0;
                    if (clampedHp <= 0.0) {
                        state.status = ActorVitalStatus::Defeated;
                        state.health = 0.0f;
                        state.sleepMeter = 0.0f;
                        state.sleepRemainingSeconds = 0.0f;
                        state.sleepPendingSeconds = 0.0f;
                        state.sleepPendingDose = 0.0f;
                        out.newStatus = ActorVitalStatus::Defeated;
                        out.transitionedToDefeated = true;
                        return out;
                    }
                    if (out.previousStatus == ActorVitalStatus::Asleep && payload.wakeOnDamage && !state.permanentSleep) {
                        state.status = ActorVitalStatus::Awake;
                        state.sleepMeter = 0.0f;
                        state.sleepRemainingSeconds = 0.0f;
                        state.sleepPendingSeconds = 0.0f;
                        state.sleepPendingDose = 0.0f;
                        out.wokeFromDamage = true;
                    }
                }
            }
            out.newStatus = state.status;
            return out;
        }
        const double stunIn = detail::shot_trace::sanitizeNonNegativeD(payload.stunDose);
        if (stunIn > 0.0) {
            const bool wasStunned = state.stunRemainingSeconds > 0.0f;
            state.stunMeter = detail::shot_trace::safeNarrowF(static_cast<double>(state.stunMeter) + stunIn);
            out.stunApplied = detail::shot_trace::safeNarrowF(stunIn);
            out.affected = true;
            if (state.stunThreshold <= 0.0f || state.stunMeter >= state.stunThreshold) {
                // SDinosaur::vtable[27] DmgType 3 (0x0044BDA7..0x0044BDE0):
                // only arm [+0x3ac] = GetTickCount() + StunDelayTime when no stun timer is already active.
                if (!wasStunned) {
                    const double dur = detail::shot_trace::sanitizeNonNegativeD(state.stunDurationSeconds);
                    state.stunRemainingSeconds = detail::shot_trace::safeNarrowF(dur);
                }
                if (state.stunThreshold > 0.0f) {
                    state.stunMeter = state.stunThreshold;
                }
                out.transitionedToStunned = !wasStunned && (state.stunRemainingSeconds > 0.0f);
            }
        }
        out.newStatus = state.status;
        return out;
    }

    if (payload.mode == ShotEffectMode::Foam) {
        const std::uint32_t effType = resolveDinosaurEffectiveDamageType(
            state.allowStasisAndFoam ? 1.0f : 0.0f, kDinosaurDamageTypeFoam);
        out.effectiveDamageType = effType;
        if (effType == kDinosaurDamageTypeLethal) {
            out.convertedToLethalFallback = true;
            if (!state.immuneToDamage) {
                const float rawScaled = scaleShotDamageByZone(payload.healthDamage, payload.damageScale);
                const float dmg = scaleDinosaurDamageByActorScale(rawScaled, state.shrinkScale);
                const double damageIn = detail::shot_trace::sanitizeNonNegativeD(dmg);
                if (damageIn > 0.0) {
                    const double prevHp = static_cast<double>(state.health);
                    const double clampedHp = (prevHp - damageIn) > 0.0 ? (prevHp - damageIn) : 0.0;
                    state.health = detail::shot_trace::safeNarrowF(clampedHp);
                    out.damageApplied = detail::shot_trace::safeNarrowF(prevHp - clampedHp);
                    out.affected = (prevHp - clampedHp) > 0.0;
                    if (clampedHp <= 0.0) {
                        state.status = ActorVitalStatus::Defeated;
                        state.health = 0.0f;
                        state.sleepMeter = 0.0f;
                        state.sleepRemainingSeconds = 0.0f;
                        state.sleepPendingSeconds = 0.0f;
                        state.sleepPendingDose = 0.0f;
                        out.newStatus = ActorVitalStatus::Defeated;
                        out.transitionedToDefeated = true;
                        return out;
                    }
                    if (out.previousStatus == ActorVitalStatus::Asleep && payload.wakeOnDamage && !state.permanentSleep) {
                        state.status = ActorVitalStatus::Awake;
                        state.sleepMeter = 0.0f;
                        state.sleepRemainingSeconds = 0.0f;
                        state.sleepPendingSeconds = 0.0f;
                        state.sleepPendingDose = 0.0f;
                        out.wokeFromDamage = true;
                    }
                }
            }
            out.newStatus = state.status;
            return out;
        }
        if (state.useDiscreteFoamHits) {
            const bool wasFoamed = state.foamed;
            const DinosaurFoamHitResult foamRes = stepDinosaurFoamHitCount(state.foamHitsRemaining);
            state.foamHitsRemaining = foamRes.remainingHits;
            out.foamHitsRemaining = foamRes.remainingHits;
            out.foamApplied = 1.0f;
            out.affected = true;
            if (foamRes.completed) {
                state.foamed = true;
                out.transitionedToFoamed = !wasFoamed;
            }
            out.newStatus = state.status;
            return out;
        }
        const double foamIn = detail::shot_trace::sanitizeNonNegativeD(payload.foamDose);
        if (foamIn > 0.0 && state.foamThreshold > 0.0f) {
            const bool wasFoamed = state.foamed;
            const double nextFoam = static_cast<double>(state.foamMeter) + foamIn;
            const double thresh = static_cast<double>(state.foamThreshold);
            state.foamMeter = detail::shot_trace::safeNarrowF(nextFoam < thresh ? nextFoam : thresh);
            out.foamApplied = detail::shot_trace::safeNarrowF(foamIn);
            out.affected = true;
            if (nextFoam >= thresh) {
                state.foamed = true;
                out.transitionedToFoamed = !wasFoamed;
            }
        }
        out.newStatus = state.status;
        return out;
    }

    if (payload.mode == ShotEffectMode::Shrink) {
        const double shrinkIn = detail::shot_trace::sanitizeNonNegativeD(payload.shrinkDose);
        if (shrinkIn > 0.0) {
            if (state.useExeShrinkFormula) {
                const float prevScale = state.shrinkScale;
                const float nextScale = computeDinosaurShrinkScaleStep(
                    prevScale,
                    static_cast<float>(shrinkIn),
                    state.shrinkPct,
                    payload.damageScale);
                const float deltaScale = prevScale - nextScale;
                state.shrinkScale = nextScale;
                const double span = 1.0 - static_cast<double>(kDinosaurShrinkMinScale);
                state.shrinkAmount = detail::shot_trace::safeNarrowF(
                    detail::shot_trace::clampD(((1.0 - static_cast<double>(nextScale)) / span) * 100.0, 0.0, 100.0));
                out.shrinkApplied = detail::shot_trace::safeNarrowF(deltaScale > 0.0f ? deltaScale : 0.0f);
                out.affected = deltaScale > 0.0f;
            } else {
                const double speedMod = (state.shrinkPct > 0.0f) ? (static_cast<double>(state.shrinkPct) * 0.01) : 1.0;
                const double effShrink = shrinkIn * speedMod;
                const double nextAmt = detail::shot_trace::clampD(static_cast<double>(state.shrinkAmount) + effShrink, 0.0, 100.0);
                state.shrinkAmount = detail::shot_trace::safeNarrowF(nextAmt);
                // Legacy shell opt-out: linear map over [0, 100] using real exe floor 0.1f (0x0044BFD8).
                const double span = 1.0 - static_cast<double>(kDinosaurShrinkMinScale);
                state.shrinkScale = detail::shot_trace::safeNarrowF(1.0 - span * (nextAmt * 0.01));
                out.shrinkApplied = detail::shot_trace::safeNarrowF(effShrink);
                out.affected = effShrink > 0.0;
            }
        }
        out.newStatus = state.status;
        return out;
    }

    const bool applyDamage =
        (payload.mode == ShotEffectMode::Damage || payload.mode == ShotEffectMode::Combined) &&
        !state.immuneToDamage;
    const bool applySleep =
        (payload.mode == ShotEffectMode::Sleep || payload.mode == ShotEffectMode::Combined) &&
        !state.immuneToSleep;

    const double damageIn = applyDamage
                                ? detail::shot_trace::sanitizeNonNegativeD(
                                      scaleShotDamageByZone(payload.healthDamage, payload.damageScale))
                                : 0.0;
    const double sleepIn = applySleep ? detail::shot_trace::sanitizeNonNegativeD(payload.sleepDose) : 0.0;

    if (damageIn > 0.0) {
        const double prevHp = static_cast<double>(state.health);
        const double nextHp = prevHp - damageIn;
        const double clampedHp = nextHp > 0.0 ? nextHp : 0.0;
        const double actualDamage = prevHp - clampedHp;

        state.health = detail::shot_trace::safeNarrowF(clampedHp);
        out.damageApplied = detail::shot_trace::safeNarrowF(actualDamage);
        out.affected = out.affected || (actualDamage > 0.0);

        if (clampedHp <= 0.0) {
            state.status = ActorVitalStatus::Defeated;
            state.health = 0.0f;
            state.sleepMeter = 0.0f;
            state.sleepRemainingSeconds = 0.0f;
            state.sleepPendingSeconds = 0.0f;
            state.sleepPendingDose = 0.0f;
            out.newStatus = ActorVitalStatus::Defeated;
            out.transitionedToDefeated = true;
            return out;
        }

        if (out.previousStatus == ActorVitalStatus::Asleep && payload.wakeOnDamage && !state.permanentSleep) {
            state.status = ActorVitalStatus::Awake;
            state.sleepMeter = 0.0f;
            state.sleepRemainingSeconds = 0.0f;
            state.sleepPendingSeconds = 0.0f;
            state.sleepPendingDose = 0.0f;
            out.wokeFromDamage = true;
        }
    }

    if (sleepIn > 0.0) {
        const double threshold = static_cast<double>(state.sleepThreshold);
        const double duration = static_cast<double>(state.sleepDurationSeconds);
        // PrimalPrey.exe 0x0044BE8E..0x0044BE99: dose = rawDose / dinoScale ([this+0xe4]).
        const double effDivisor =
            static_cast<double>(state.tranqScaleDivisor) *
            ((std::isfinite(state.shrinkScale) && state.shrinkScale > 0.05f)
                 ? static_cast<double>(state.shrinkScale)
                 : 1.0);
        const double scaledSleepIn = (effDivisor > 0.0) ? (sleepIn / effDivisor) : sleepIn;

        if (state.status == ActorVitalStatus::Asleep) {
            const double prevRemaining = static_cast<double>(state.sleepRemainingSeconds);
            const double refreshed = (duration > prevRemaining) ? duration : prevRemaining;
            state.sleepRemainingSeconds = detail::shot_trace::safeNarrowF(refreshed);
            state.sleepMeter = state.sleepThreshold;
            if (state.tranqAbsorptionRatePerSec > 0.0f) {
                // Authentic PrimalPrey.exe 0x0044BEAB..0x0044BEB7: additional sedative fired into
                // an already-sleeping dinosaur still queues into tranqAccum ([this+0x398]) and
                // drains HitPoints via overdose in stepActorVitalState (0x0044AE96..0x0044AEEA).
                state.sleepPendingDose = detail::shot_trace::safeNarrowF(
                    static_cast<double>(state.sleepPendingDose) + scaledSleepIn);
            }
            out.sleepApplied = detail::shot_trace::safeNarrowF(scaledSleepIn);
            out.affected = true;
        } else if (state.tranqAbsorptionRatePerSec > 0.0f) {
            // Authentic PrimalPrey.exe 0x0044BEAB..0x0044BEB7: queue sedative into
            // tranqAccum ([this+0x398]); stepActorVitals absorbs at 76.0 pts/sec (0x0044ADD9).
            state.sleepPendingDose = detail::shot_trace::safeNarrowF(
                static_cast<double>(state.sleepPendingDose) + scaledSleepIn);
            out.sleepApplied = detail::shot_trace::safeNarrowF(scaledSleepIn);
            out.affected = true;
            const double remainingToKo = threshold - static_cast<double>(state.sleepMeter);
            if (remainingToKo > 0.0 && static_cast<double>(state.sleepPendingDose) >= remainingToKo) {
                state.sleepPendingSeconds = detail::shot_trace::safeNarrowF(
                    remainingToKo / static_cast<double>(state.tranqAbsorptionRatePerSec));
            }
        } else {
            const double prevSleep = static_cast<double>(state.sleepMeter);
            const double nextSleep = prevSleep + scaledSleepIn;
            const double clampedSleep = (nextSleep < threshold) ? nextSleep : threshold;
            state.sleepMeter = detail::shot_trace::safeNarrowF(clampedSleep);
            out.sleepApplied = detail::shot_trace::safeNarrowF(scaledSleepIn);
            out.affected = true;

            if (nextSleep >= threshold) {
                if (state.sleepDelaySeconds > 0.0f) {
                    // Dinosaurs.sss StunDelayTime: keep Awake until countdown expires.
                    // Do not reset an already-running countdown on follow-up hits.
                    state.sleepMeter = state.sleepThreshold;
                    if (state.sleepPendingSeconds <= 0.0f) {
                        state.sleepPendingSeconds = state.sleepDelaySeconds;
                    }
                } else {
                    state.status = ActorVitalStatus::Asleep;
                    state.sleepMeter = state.sleepThreshold;
                    state.sleepRemainingSeconds = detail::shot_trace::safeNarrowF(duration);
                    state.sleepPendingSeconds = 0.0f;
                    out.transitionedToAsleep = (out.previousStatus != ActorVitalStatus::Asleep);
                    out.wokeFromDamage = false;
                }
            }
        }
    }

    out.newStatus = state.status;
    return out;
}

// Advances nonlethal sleep buildup decay (while Awake) or sleep countdown (while Asleep).
// Returns true if the actor transitioned from Asleep back to Awake during this step.
inline bool stepActorVitalState(ActorVitalState& state, float dtSeconds) noexcept {
    normalizeActorVitalState(state);

    const double dt = detail::shot_trace::sanitizeNonNegativeD(dtSeconds);
    if (dt <= 0.0 || state.status == ActorVitalStatus::Defeated) {
        return false;
    }

    if (state.stunRemainingSeconds > 0.0f) {
        const double nextStun = static_cast<double>(state.stunRemainingSeconds) - dt;
        state.stunRemainingSeconds = nextStun > 0.0 ? detail::shot_trace::safeNarrowF(nextStun) : 0.0f;
        if (state.stunRemainingSeconds == 0.0f && state.stunThreshold > 0.0f) {
            state.stunMeter = 0.0f;
        }
    }

    if (state.status == ActorVitalStatus::Awake) {
        if (state.tranqAbsorptionRatePerSec > 0.0f && state.sleepPendingDose > 0.0f) {
            // Exact PrimalPrey.exe SDinosaur tranq absorption loop (0x0044AD8C..0x0044AEEA):
            // absorbs dt * 76.0 pts/sec from tranqAccum ([+0x398]) into curTranq ([+0x388]).
            const double rate = static_cast<double>(state.tranqAbsorptionRatePerSec);
            const double pending = static_cast<double>(state.sleepPendingDose);
            const double stepAmt = (rate * dt < pending) ? (rate * dt) : pending;
            const double nextPending = pending - stepAmt;
            state.sleepPendingDose = detail::shot_trace::safeNarrowF(nextPending > 0.0 ? nextPending : 0.0);
            const double nextMeter = static_cast<double>(state.sleepMeter) + stepAmt;
            const double threshold = static_cast<double>(state.sleepThreshold);
            const double remAfter = threshold - nextMeter;
            if (remAfter > 0.0 && static_cast<double>(state.sleepPendingDose) >= remAfter) {
                state.sleepPendingSeconds = detail::shot_trace::safeNarrowF(remAfter / rate);
            } else {
                state.sleepPendingSeconds = 0.0f;
            }
            if (nextMeter >= threshold) {
                state.sleepMeter = state.sleepThreshold;
                state.status = ActorVitalStatus::Asleep;
                state.sleepPendingSeconds = 0.0f;
                state.sleepRemainingSeconds = detail::shot_trace::safeNarrowF(
                    detail::shot_trace::sanitizeNonNegativeD(state.sleepDurationSeconds));
                // Leftover sedative overdose drains HP (0x0044AE96..0x0044AEEA); any remaining
                // sleepPendingDose continues absorbing while Asleep on subsequent ticks.
                const double overflow = nextMeter - threshold;
                if (overflow > 0.0 && !state.immuneToDamage) {
                    const double remHp = static_cast<double>(state.health) - overflow;
                    state.health = detail::shot_trace::safeNarrowF(remHp > 0.0 ? remHp : 0.0);
                    if (state.health <= 0.0f) {
                        state.status = ActorVitalStatus::Defeated;
                        state.health = 0.0f;
                        state.sleepMeter = 0.0f;
                        state.sleepRemainingSeconds = 0.0f;
                        state.sleepPendingSeconds = 0.0f;
                        state.sleepPendingDose = 0.0f;
                    }
                }
            } else {
                state.sleepMeter = detail::shot_trace::safeNarrowF(nextMeter);
            }
            return false;
        }
        if (state.sleepPendingSeconds > 0.0f) {
            const double nextPending = static_cast<double>(state.sleepPendingSeconds) - dt;
            if (nextPending <= 0.0) {
                state.status = ActorVitalStatus::Asleep;
                state.sleepPendingSeconds = 0.0f;
                state.sleepMeter = state.sleepThreshold;
                state.sleepRemainingSeconds = detail::shot_trace::safeNarrowF(
                    detail::shot_trace::sanitizeNonNegativeD(state.sleepDurationSeconds));
            } else {
                state.sleepPendingSeconds = detail::shot_trace::safeNarrowF(nextPending);
            }
            return false;
        }
        const double decay = static_cast<double>(state.sleepDecayPerSecond);
        if (decay > 0.0 && state.sleepMeter > 0.0f) {
            const double next = static_cast<double>(state.sleepMeter) - decay * dt;
            state.sleepMeter = detail::shot_trace::safeNarrowF(next > 0.0 ? next : 0.0);
        }
        return false;
    }

    // Asleep: continue absorbing any remaining or newly queued sedative in tranqAccum
    // ([+0x398]) at 76.0 pts/sec as overdose HP damage (PrimalPrey.exe 0x0044AD8C..0x0044AEEA).
    if (state.tranqAbsorptionRatePerSec > 0.0f && state.sleepPendingDose > 0.0f) {
        const double rate = static_cast<double>(state.tranqAbsorptionRatePerSec);
        const double pending = static_cast<double>(state.sleepPendingDose);
        const double stepAmt = (rate * dt < pending) ? (rate * dt) : pending;
        const double nextPending = pending - stepAmt;
        state.sleepPendingDose = detail::shot_trace::safeNarrowF(nextPending > 0.0 ? nextPending : 0.0);
        if (stepAmt > 0.0 && !state.immuneToDamage) {
            const double remHp = static_cast<double>(state.health) - stepAmt;
            state.health = detail::shot_trace::safeNarrowF(remHp > 0.0 ? remHp : 0.0);
            if (state.health <= 0.0f) {
                state.status = ActorVitalStatus::Defeated;
                state.health = 0.0f;
                state.sleepMeter = 0.0f;
                state.sleepRemainingSeconds = 0.0f;
                state.sleepPendingSeconds = 0.0f;
                state.sleepPendingDose = 0.0f;
                return false;
            }
        }
    }

    // Asleep: permanent sleep or sleepDurationSeconds == 0 means no auto-wake.
    // Overdose absorption above still applies and can defeat a sleeping actor.
    if (state.permanentSleep || state.sleepDurationSeconds <= 0.0f) {
        return false;
    }

    const double remaining = static_cast<double>(state.sleepRemainingSeconds) - dt;
    if (remaining <= 0.0) {
        state.status = ActorVitalStatus::Awake;
        state.sleepRemainingSeconds = 0.0f;
        state.sleepMeter = 0.0f;
        state.sleepPendingSeconds = 0.0f;
        state.sleepPendingDose = 0.0f;
        return true;
    }

    state.sleepRemainingSeconds = detail::shot_trace::safeNarrowF(remaining);
    return false;
}

// Traces a shot and applies the payload to the hit actor's vital state when an actor is hit.
// `vitalStates` must be indexed identically to `targets` (length >= targetCount).
inline ShotResolution resolveShot(const ShotQuery& query,
                                  const ShotPayload& payload,
                                  const ShotActorTarget* targets,
                                  ActorVitalState* vitalStates,
                                  std::size_t count) noexcept {
    ShotResolution res{};
    if (vitalStates == nullptr && count > 0u) {
        res.trace.status = ShotTraceStatus::InvalidParameters;
        return res;
    }
    res.trace = traceShot(query, targets, count);
    if (res.trace.status == ShotTraceStatus::Ok &&
        res.trace.hitKind == ShotHitKind::Actor &&
        res.trace.hitActorIndex < count) {
        res.impact = applyShotPayload(vitalStates[res.trace.hitActorIndex], payload);
    }
    return res;
}

inline ShotResolution resolveShot(const ShotQuery& query,
                                  const ShotPayload& payload,
                                  const std::vector<ShotActorTarget>& targets,
                                  std::vector<ActorVitalState>& vitalStates) noexcept {
    if (targets.size() != vitalStates.size()) {
        ShotResolution res{};
        res.trace.status = ShotTraceStatus::InvalidParameters;
        return res;
    }
    return resolveShot(query,
                       payload,
                       targets.empty() ? nullptr : targets.data(),
                       vitalStates.empty() ? nullptr : vitalStates.data(),
                       targets.size());
}

} // namespace pp
