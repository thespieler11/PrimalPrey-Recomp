#pragma once

#include "core/free_fly.hpp"
#include "core/geometry.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace pp {

// Original standalone C++17 grounded movement simulation.
//
// Coordinate & orientation convention (matching Native/core/camera.hpp and Native/core/free_fly.hpp):
//   - Left-handed D3D space: +X right, +Y up, +Z forward.
//   - yaw = 0 faces +Z with horizontal right = +X.
//   - Positive yaw turns right (rotating +Z toward +X around +Y), wrapped into [-pi, +pi].
//   - Positive pitch tilts upward (+Y), clamped strictly inside (-pi/2, +pi/2).
//   - Horizontal movement is driven strictly by yaw (pitch never alters walk direction or speed),
//     with diagonal and over-unit inputs normalized to unit speed.
//
// Terrain sampler contract:
//   Any callable invocable as `GroundSample sample = sampler(float x, float z);`
//   (also accepts callables taking `(double, double)` without narrowing warnings).

// Movement, stance, eye-height, slope, water, and substep defaults below are standalone
// tuning values with no verified player-physics constants in Docs/native/PHYSICS.md or
// Docs/native/CAMERA.md (Dinosaurs.sss WalkSpeed/RunSpeed apply to animal objects only).
// PLACEHOLDER: pending PrimalPrey.exe parity
constexpr float kDefaultGroundWalkSpeed = 5.0f;                // world units per second
// PLACEHOLDER: pending PrimalPrey.exe parity
constexpr float kDefaultGroundCrouchMultiplier = 0.5f;         // crouch speed scale vs walk
// PLACEHOLDER: pending PrimalPrey.exe parity
constexpr float kDefaultGroundSprintMultiplier = 1.8f;         // sprint speed scale vs walk
// Verified SPlayer / SZoneActor eye-level constants from original-1.0.0.1.bin:
//   - setter 0x0040E947 writes [this+0x100] (current) and raises [this+0xC8] (stand/max)
//   - getters: 0x00408DD0 returns [this+0x100], 0x0042A420 returns [this+0xC8]
//   - 0x004AEE27 / 0x004B20B7: 2.0f (0x005C4390) SPlayer init/standing eye level
//   - 0x004B30FB: 1.9f (0x005C4398) eye level when exiting crouch
//   - 0x004B20A3: 0.5f (0x005C4394) crouching event eye level
//   - 0x00427205..0x0042733A: per-frame crouch target = stand * 0.61f (0x005C1648),
//     transition speed = 2.5f units/s (0x005C1644)
inline constexpr float kOriginalPlayerInitEyeLevel = 2.0f;
inline constexpr float kOriginalPlayerCrouchExitEyeLevel = 1.9f;
inline constexpr float kOriginalPlayerCrouchEventEyeLevel = 0.5f;
inline constexpr float kOriginalPlayerCrouchEyeRatio = 0.61f;
inline constexpr float kOriginalPlayerEyeTransitionSpeed = 2.5f;

// Verified SClientPhysics / SPlayer movement constants from PrimalPrey.exe (v1.0.0.1):
//   - SClientPhysics::SClientPhysics() @ 0x0042A4A0:
//       [+0x04] = 5.0f  (0x40a00000) base strafe speed (m/s)
//       [+0x08] = 5.0f  (0x40a00000) base forward speed (m/s)
//       [+0x0c] = 3.0f  (0x40400000) base backward speed (m/s)
//       [+0x10] = 0.6f  (0x3f19999a) crouch speed multiplier
//       [+0x14] = 2.0f  (0x40000000) Running flag speed multiplier
//       [+0x18] = 20.0f (0x41a00000) ground acceleration (m/s^2)
//   - SPlayer::SPlayer() @ 0x004B0381 calls SetRunning(this, 1) -> Running is ON by default.
//   - SClientPhysics::0x0042A600 applies base * (crouched ? 0.6f : 1.0f) * (running ? 2.0f : 1.0f).
//   - config.cfg binds lshift to "walktoggle" (0x0042CE54); no Sprint exists in PrimalPrey.exe.
inline constexpr float kOriginalPlayerBaseStrafeSpeed = 5.0f;
inline constexpr float kOriginalPlayerBaseForwardSpeed = 5.0f;
inline constexpr float kOriginalPlayerBaseBackwardSpeed = 3.0f;
inline constexpr float kOriginalPlayerCrouchSpeedMultiplier = 0.6f;
inline constexpr float kOriginalPlayerRunSpeedMultiplier = 2.0f;
inline constexpr float kOriginalPlayerGroundAccel = 20.0f;
inline constexpr float kOriginalPlayerDefaultForwardSpeed =
    kOriginalPlayerBaseForwardSpeed * kOriginalPlayerRunSpeedMultiplier; // 10.0 m/s
inline constexpr float kOriginalPlayerDefaultBackwardSpeed =
    kOriginalPlayerBaseBackwardSpeed * kOriginalPlayerRunSpeedMultiplier; // 6.0 m/s
inline constexpr float kOriginalPlayerBackwardSpeedRatio =
    kOriginalPlayerBaseBackwardSpeed / kOriginalPlayerBaseForwardSpeed; // 0.6f

// Verified from SPlayer / SZoneActor eye-level init & interpolation above.
constexpr float kDefaultStandEyeHeight = kOriginalPlayerInitEyeLevel; // 2.0f
constexpr float kDefaultCrouchEyeHeight =
    kOriginalPlayerInitEyeLevel * kOriginalPlayerCrouchEyeRatio; // 1.22f
constexpr float kDefaultEyeHeightTransitionSpeed =
    kOriginalPlayerEyeTransitionSpeed; // 2.5f units/sec
// PLACEHOLDER: pending PrimalPrey.exe parity
constexpr float kDefaultGroundMaxSlopeRadians = 0.7853981634f; // 45 degrees in radians
// PLACEHOLDER: pending PrimalPrey.exe parity
constexpr float kDefaultGroundMaxWaterDepth = 0.0f;            // max walkable waterY - groundY depth
// PLACEHOLDER: pending PrimalPrey.exe parity
constexpr float kDefaultGroundMaxSubstepDistance = 0.25f;      // max horizontal travel per substep
// PLACEHOLDER: pending PrimalPrey.exe parity
constexpr std::uint32_t kDefaultGroundMaxSubsteps = 64u;       // hard cap on substeps per frame

// PLACEHOLDER: pending PrimalPrey.exe parity
enum class GroundStance : std::uint8_t {
    Standing = 0,
    Crouching = 1,
    Sprinting = 2,
};

enum class GroundRejectReason : std::uint8_t {
    None = 0,
    OutOfBounds = 1,
    InvalidTerrain = 2,
    Water = 3,
    SteepSlope = 4,
};

// PrimalPrey.exe SPlayer::vtable[26] (0x004B6AED, vt=0x005C43A0) collision flag bitmask
// and terrain out-of-bounds warning constants:
//   - 0x004B6B02: bit 0x10  -> "Collided with static actor"
//   - 0x004B6B2D: bit 0x02  -> "Collided with a tree pixel"
//   - 0x004B6B58: bit 0x01  -> "Collided with a tree"
//   - 0x004B6B83: bit 0x100 -> "Collided with terrain"
//       0x004B6BD0: push 0x1388 (5000 ms), 0x004B6BD5: push "screens.scr:outofbounds"
//   - 0x004B6BEE: bit 0x400 -> "Collided with water"
//   - 0x004B6C19: bit 0x20  -> "Collided with another actor"
inline constexpr std::uint32_t kPlayerCollideTree = 0x01u;
inline constexpr std::uint32_t kPlayerCollideTreePixel = 0x02u;
inline constexpr std::uint32_t kPlayerCollideStaticActor = 0x10u;
inline constexpr std::uint32_t kPlayerCollideActor = 0x20u;
inline constexpr std::uint32_t kPlayerCollideTerrain = 0x100u;
inline constexpr std::uint32_t kPlayerCollideWater = 0x400u;
inline constexpr std::uint32_t kPlayerOutOfBoundsMessageDurationMs = 5000u;
inline constexpr const char* kPlayerOutOfBoundsMessageKey = "screens.scr:outofbounds";

inline constexpr std::uint32_t playerCollisionMaskFromGroundReject(GroundRejectReason reason) noexcept {
    switch (reason) {
    case GroundRejectReason::OutOfBounds:
    case GroundRejectReason::InvalidTerrain:
    case GroundRejectReason::SteepSlope:
        return kPlayerCollideTerrain;
    case GroundRejectReason::Water:
        return kPlayerCollideWater;
    case GroundRejectReason::None:
    default:
        return 0u;
    }
}

// SPlayer::vtable[26] (0x004B6AED, vt=0x005C43A0) collision classification priority:
//   0x10 (static actor), 0x02 (tree pixel), 0x01 (tree),
//   0x100 (terrain; byte [col+0x8d] != 0 pushes "screens.scr:outofbounds" for 5000 ms),
//   0x400 (water), 0x20 (another actor).
enum class PlayerCollisionKind : std::uint8_t {
    None = 0u,
    StaticActor = 1u,
    TreePixel = 2u,
    Tree = 3u,
    Terrain = 4u,
    Water = 5u,
    OtherActor = 6u,
};

inline constexpr PlayerCollisionKind classifyPlayerCollision(std::uint32_t flags) noexcept {
    if ((flags & kPlayerCollideStaticActor) != 0u) return PlayerCollisionKind::StaticActor;
    if ((flags & kPlayerCollideTreePixel) != 0u) return PlayerCollisionKind::TreePixel;
    if ((flags & kPlayerCollideTree) != 0u) return PlayerCollisionKind::Tree;
    if ((flags & kPlayerCollideTerrain) != 0u) return PlayerCollisionKind::Terrain;
    if ((flags & kPlayerCollideWater) != 0u) return PlayerCollisionKind::Water;
    if ((flags & kPlayerCollideActor) != 0u) return PlayerCollisionKind::OtherActor;
    return PlayerCollisionKind::None;
}

// Matches SPlayer::vtable[26] (0x004B6B83..0x004B6BE1): triggers "screens.scr:outofbounds"
// for 5000 ms when terrain (0x100) wins priority classification, byte [collisionInfo+0x8d] != 0,
// and the message is not already active.
inline constexpr bool shouldShowOutOfBoundsMessage(std::uint32_t collisionFlags,
                                                   bool outOfBoundsByte,
                                                   bool messageSuppressed) noexcept {
    return classifyPlayerCollision(collisionFlags) == PlayerCollisionKind::Terrain &&
           outOfBoundsByte &&
           !messageSuppressed;
}

inline constexpr bool shouldTriggerOutOfBoundsMessage(std::uint32_t collisionFlags,
                                                      bool terrainOutOfBoundsFlag,
                                                      bool messageAlreadyShowing) noexcept {
    return shouldShowOutOfBoundsMessage(
        collisionFlags, terrainOutOfBoundsFlag, messageAlreadyShowing);
}

// Verified SClientPhysics (vt=0x005C1694, 0x0042AF90..0x0042B441) steering, tilt,
// deadzone, range, and arc-angle constants from original-1.0.0.1.bin
// (SHA-256 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278).
inline constexpr float kClientPhysicsTurnRateScale = 40.0f;       // 0x005C16D0 @ 0x0042AF93, 0x0042AFA8
inline constexpr float kClientPhysicsMoveBaseWalk = 5.0f;         // 0x005C16B4 @ 0x0042AEC5 (0x00410EE0 bit 0x02 == 0)
inline constexpr float kClientPhysicsMoveBaseRun = 10.0f;         // 0x005C16B8 @ 0x0042AEBD (0x00410EE0 bit 0x02 != 0)
inline constexpr float kClientPhysicsTiltScaleAlt = 0.3f;         // 0x3E99999A @ 0x0042AF9C (when Crouching 0x00411000 bit 0x400 != 0)
inline constexpr float kClientPhysicsTiltScaleDefault = 0.5f;     // 0x3F000000 @ 0x0042AFB1, 0x0042AFBD
inline constexpr double kClientPhysicsTurnDeadzone = 0.05;        // 0x005C16C8 @ 0x0042AFE1
inline constexpr double kClientPhysicsTurnStepEpsilon = 0.0001;   // 0x005C10B8 @ 0x0042B05A
inline constexpr float kClientPhysicsSnapTurnDegPerSec = 180.0f;  // 0x005C16B0 @ 0x0042B00A, 0x0042B018
inline constexpr float kClientPhysicsPitchSlopeRefDeg = 90.0f;    // 0x005C16C0 @ 0x0042B158, 0x0042B1A2
inline constexpr float kClientPhysicsSpeedBase = 100.0f;          // 0x005C16A8 @ 0x0042B2CB, 0x0042B2DA
inline constexpr float kClientPhysicsSpeedMinRange = 50.0f;       // 100.0f / 2.0f @ 0x0042B2CB..0x0042B2D7
inline constexpr float kClientPhysicsSpeedMaxRange = 70.0f;       // 100.0f * 0.7f @ 0x0042B2DA..0x0042B2E6 (0x005C16D4)
inline constexpr float kClientPhysicsArcRefHalfAngleDeg = 45.0f;  // 180.0f - 45.0f - 90.0f @ 0x0042B3E8..0x0042B3F4

// Mirrors 0x00427205..0x0042733A crouch/stand eye-level interpolation toward standEye * 0.61f
// (crouching) or standEye (standing) at 2.5f units/sec.
inline float stepOriginalPlayerEyeLevel(float currentEye,
                                        float standEye,
                                        bool crouching,
                                        float dtSeconds) noexcept {
    if (!std::isfinite(currentEye) || !std::isfinite(standEye) || !std::isfinite(dtSeconds) ||
        dtSeconds < 0.0f) {
        return currentEye;
    }
    const float delta = dtSeconds * kOriginalPlayerEyeTransitionSpeed;
    if (crouching) {
        const float target = standEye * kOriginalPlayerCrouchEyeRatio;
        if (currentEye > target) {
            const float next = currentEye - delta;
            return (next > target) ? next : target;
        }
        return target;
    }
    if (currentEye < standEye) {
        const float next = currentEye + delta;
        return (next < standEye) ? next : standEye;
    }
    return standEye;
}

// Mirrors 0x0042B049..0x0042B065: returns true when |turnStepDeg| > 0.0001 (rotation applied).
inline bool shouldApplyClientPhysicsTurnStep(float turnStepDeg) noexcept {
    if (!std::isfinite(turnStepDeg)) {
        return false;
    }
    return std::abs(static_cast<double>(turnStepDeg)) > kClientPhysicsTurnStepEpsilon;
}

// Mirrors 0x0042B29F..0x0042B3CC: proximity speed clamp helper.
// Indirect helpers 0x0079E0E4 = min(float, float) and 0x0079E0E8 = max(float, float)
// (also used as AABB min/max in 0x005117C5..0x00511841).
// Callers 0x0042A806/0x0042A826/0x0042A846/0x0042AEE6/0x0042AF06 pass minFloor = 1.0f / [this+0x14].
inline float computeClientPhysicsProximityClamp(float value,
                                                float distance,
                                                float minFloor,
                                                bool activeTarget) noexcept {
    if (!std::isfinite(value) || !std::isfinite(distance) || !std::isfinite(minFloor)) {
        return 0.0f;
    }
    if (!activeTarget || distance >= kClientPhysicsSpeedMaxRange) {
        return value;
    }
    const float sign = (value > 0.0f) ? 1.0f : -1.0f;
    const float span = kClientPhysicsSpeedMaxRange - kClientPhysicsSpeedMinRange; // 20.0f
    const float rawFactor = (distance - kClientPhysicsSpeedMinRange) / span;
    const float factor = (rawFactor < 1.0f) ? rawFactor : 1.0f; // call [0x79E0E4] = min(1.0f, rawFactor)
    const float mag = std::abs(value);
    const float scaled = factor * mag;
    const float floorVal = minFloor * mag;
    const float clampedMag = (floorVal > scaled) ? floorVal : scaled; // call [0x79E0E8] = max(floorVal, scaled)
    return sign * clampedMag;
}

// Mirrors 0x0042AFE1..0x0042B049: deadzone 0.05, snaps turn step to +/-180 deg/s * dtSeconds.
inline float computeClientPhysicsSnapTurnStepDeg(float input, float dtSeconds) noexcept {
    if (!std::isfinite(input) || !std::isfinite(dtSeconds)) {
        return 0.0f;
    }
    if (std::abs(static_cast<double>(input)) <= kClientPhysicsTurnDeadzone) {
        return 0.0f;
    }
    return (input > 0.0f ? kClientPhysicsSnapTurnDegPerSec : -kClientPhysicsSnapTurnDegPerSec) *
           dtSeconds;
}

// Mirrors 0x0042B156..0x0042B1BB:
//   tilt = pitchDeg - pitchDeg * tiltScale * (|targetSlopeDeg - 90.0f| / 90.0f)
inline float computeClientPhysicsPitchTiltDeg(float pitchDeg,
                                              float targetSlopeDeg,
                                              bool altTilt) noexcept {
    if (!std::isfinite(pitchDeg) || !std::isfinite(targetSlopeDeg)) {
        return 0.0f;
    }
    const float tiltScale = altTilt ? kClientPhysicsTiltScaleAlt : kClientPhysicsTiltScaleDefault;
    const float slopeDelta = std::abs(targetSlopeDeg - kClientPhysicsPitchSlopeRefDeg);
    return pitchDeg - (pitchDeg * tiltScale * (slopeDelta / kClientPhysicsPitchSlopeRefDeg));
}

// Mirrors 0x0042B3CD..0x0042B441:
//   halfAngle = (180 - 45 - 90) deg = 45 deg
//   radius = distance / tan(halfAngle * pi / 180)
//   angleDeg = (arcLength / (radius * 2*pi)) * 360
inline float computeClientPhysicsArcDegrees(float distance, float arcLength) noexcept {
    constexpr double kPi = 3.14159265358979323846;
    if (!std::isfinite(distance) || !std::isfinite(arcLength) || distance == 0.0f) {
        return 0.0f;
    }
    const double halfRad =
        (static_cast<double>(180.0f) - static_cast<double>(kClientPhysicsArcRefHalfAngleDeg) -
         static_cast<double>(kClientPhysicsPitchSlopeRefDeg)) *
        kPi / 180.0;
    const double radius = static_cast<double>(distance) / std::tan(halfRad);
    if (!std::isfinite(radius) || radius == 0.0) {
        return 0.0f;
    }
    const double angle = (static_cast<double>(arcLength) / (radius * (2.0 * kPi))) * 360.0;
    return std::isfinite(angle) ? static_cast<float>(angle) : 0.0f;
}

// Verified actor physics flags and ground/water clip helper from original-1.0.0.1.bin
// (SHA-256 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278):
//   - Flags word accessed via 0x00408EF0:
//       0x00408F30: bit 0x001
//       0x00410F00: bit 0x010 (SlopeEffect, setter 0x00411930)
//       0x00408ED0: bit 0x020 (clipToGround)
//       0x00408F10: bit 0x040 (ClipToWater, setter 0x00411120; SPlayer clears to 0 @ 0x004B1D5D)
//       0x00410D60: bit 0x200 (PitchToSlope, setter 0x004113D0)
//   - SlopeEffect look-ahead @ 0x004A57CC..0x004A5860:
//       velocity length threshold 0.001 (f64 @ 0x005C0FA8), look-ahead scale 0.1f (0x3DCCCCCD)
//   - PitchToSlope @ 0x0040B90F: sets pitch to pi/2 (1.5707964f = 0x3FC90FDB)
//   - Vertical clip helper 0x004050B8(pos, sample, clipToGround, unused, clipToWater)
inline constexpr std::uint32_t kOriginalActorFlagSlopeEffect = 0x10u;
inline constexpr std::uint32_t kOriginalActorFlagClipToGround = 0x20u;
inline constexpr std::uint32_t kOriginalActorFlagClipToWater = 0x40u;
inline constexpr std::uint32_t kOriginalActorFlagPitchToSlope = 0x200u;
inline constexpr double kOriginalSlopeEffectVelThreshold = 0.001; // 0x005C0FA8 @ 0x004A57E4
inline constexpr float kOriginalSlopeEffectLookAheadScale = 0.1f;   // 0x3DCCCCCD @ 0x004A5853
inline constexpr float kOriginalPitchToSlopeHalfPi = 1.5707964f;    // 0x3FC90FDB @ 0x0040B924

// Mirrors 0x004050B8(pos*, groundSample*, clipToGround, unused, clipToWater)
// with ground bit 0x01 (0x00403F4D / 0x00403EEF) and water bit 0x02 (0x00403F6B / 0x00403EC0).
inline float resolveOriginalActorClipY(float currentY,
                                       bool hasGround,
                                       float groundY,
                                       bool hasWater,
                                       float waterY,
                                       bool clipToGround,
                                       bool clipToWater) noexcept {
    if (!clipToGround && clipToWater) {
        return hasWater ? waterY : currentY;
    }
    if (hasWater && clipToWater) {
        return waterY;
    }
    if (!clipToGround && hasGround) {
        return groundY;
    }
    if (!clipToGround && hasWater) {
        return waterY;
    }
    return currentY;
}

struct GroundSample {
    bool valid = false;             // false if outside terrain coverage or missing surface
    float groundY = 0.0f;           // walkable terrain altitude at (x, z)
    bool hasWater = false;          // true if a water plane/surface exists at (x, z)
    float waterY = 0.0f;            // water altitude (used when hasWater is true)
    bool waterOnly = false;         // true if surface is impassable water with no walkable bed
    bool hasNormal = false;         // true if normal contains a valid terrain surface normal
    Point normal{0.0f, 1.0f, 0.0f}; // surface normal (normalized internally when hasNormal is true)
    bool isQuicksand = false;
    bool isLava = false;       // true if surface is quicksand (groundY <= quicksandY)
    bool hasQuicksand = false;      // true if SMAP bit 0x08 quicksand surface exists at (x, z)
    float quicksandY = 0.0f;        // quicksand surface elevation (0x00403F1E)
};

struct GroundWalkBounds {
    bool enabled = false;
    float minX = 0.0f;
    float maxX = 0.0f;
    float minZ = 0.0f;
    float maxZ = 0.0f;
    float margin = 0.0f; // inward inset applied to all four edges (>= 0)
};

struct GroundWalkInput {
    float forward = 0.0f; // +1 forward (W), -1 backward (S)
    float right = 0.0f;   // +1 right (D),   -1 left (A)
    float mouseX = 0.0f;  // positive turns right (+yaw)
    float mouseY = 0.0f;  // positive looks down (-pitch)
    bool sprint = false;  // sprint modifier (ignored while crouching)
    bool crouch = false;  // crouch modifier (takes precedence over sprint)
};

struct GroundWalkConfig {
    float walkSpeed = kDefaultGroundWalkSpeed;
    float crouchSpeedMultiplier = kDefaultGroundCrouchMultiplier;
    // Ratio of backward speed to forward speed (1.0 = symmetric; original PrimalPrey.exe SClientPhysics = 3.0/5.0 = 0.6f).
    float backwardSpeedMultiplier = 1.0f;
    float sprintSpeedMultiplier = kDefaultGroundSprintMultiplier;
    // Look defaults inherited from standalone Native/core/free_fly.hpp.
    // PLACEHOLDER: pending PrimalPrey.exe parity
    float mouseSensitivity = kDefaultFlyMouseSensitivity;
    float maxDtSeconds = kDefaultFlyMaxDtSeconds;
    float maxPitchRadians = kDefaultFlyMaxPitchRadians;
    float standEyeHeight = kDefaultStandEyeHeight;
    float crouchEyeHeight = kDefaultCrouchEyeHeight;
    float eyeHeightTransitionSpeed = kDefaultEyeHeightTransitionSpeed;
    float maxSlopeRadians = kDefaultGroundMaxSlopeRadians;
    float maxWaterDepth = kDefaultGroundMaxWaterDepth;
    float maxSubstepDistance = kDefaultGroundMaxSubstepDistance;
    std::uint32_t maxSubsteps = kDefaultGroundMaxSubsteps;
    // PLACEHOLDER: pending PrimalPrey.exe parity
    bool rejectSteepDownhill = true;
    // PLACEHOLDER: pending PrimalPrey.exe parity
    bool allowAxisSlide = true;
    // Swimming & quicksand gameplay mechanics (opt-in so legacy unit tests remain unchanged).
    bool allowSwimming = false;
    // When false, swimming requires an underlying terrain lakebed (hasTerrain);
    // waterOnly faces outside the walkable terrain mesh remain blocked so the
    // player cannot fall/swim out of level boundaries (e.g. behind Ep4 spawn portal).
    bool allowWaterOnlySwimming = true;
    float swimSpeedMultiplier = 0.28f;
    float swimDepthThreshold = 1.10f;
    float swimSubmergeOffset = 1.35f;
    bool enableQuicksand = false;
    // Exact PrimalPrey.exe quicksand constants (0x004A543B..0x004A5548, 0x004B52F0..0x004B530D):
    //   heightScale starts at 1.0f, sinks at 0.1f/s to 0.0f, recovers at 0.2f/s to 1.0f,
    //   walk speed scales by max(0.1f, heightScale * heightScale),
    //   eyeY = groundY + eyeOffset * heightScale, damage starts at heightScale < 0.5f.
    float quicksandSinkScaleRate = 0.10f;
    float quicksandRecoverScaleRate = 1.80f;
    float quicksandMinSpeedMultiplier = 0.16f;
    float quicksandSinkRate = 0.35f;
    float quicksandRecoverRate = 1.50f;
    float quicksandMaxSinkDepth = 2.00f;
    float quicksandDamageDepth = 1.00f;
    float quicksandSpeedMultiplier = 0.43f;
    GroundWalkBounds bounds{};
};

struct GroundWalkState {
    float x = 0.0f;
    float groundY = 0.0f;
    float z = 0.0f;
    float yaw = 0.0f;   // radians, [-pi, +pi]
    float pitch = 0.0f; // radians, strictly inside (-pi/2, +pi/2)
    float eyeOffset = kDefaultStandEyeHeight;
    float eyeY = kDefaultStandEyeHeight;
    GroundStance stance = GroundStance::Standing;
    bool grounded = false;
    bool inWater = false;
    bool swimming = false;
    float waterY = 0.0f;
    float waterDepth = 0.0f;
    bool inQuicksand = false;
    bool inLava = false;
    float quicksandHeightScale = 1.0f; // PrimalPrey.exe [player+0xe0]: 1.0 normal -> 0.0 fully sunk
    float quicksandSinkDepth = 0.0f;
};

struct GroundStepResult {
    bool moved = false;
    bool blocked = false;
    bool slid = false;
    GroundRejectReason rejectReason = GroundRejectReason::None;
    std::uint32_t substepsPlanned = 0u;
    std::uint32_t substepsExecuted = 0u;
    std::uint32_t substepsAccepted = 0u;
    float horizontalDistance = 0.0f;
    float speedApplied = 0.0f;
    float clampedDtSeconds = 0.0f;
};

namespace ground_detail {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kHalfPi = 0.5 * kPi;
constexpr double kHardMaxSlopeRadians = kHalfPi - 1.0e-4;
constexpr double kMinNormalLengthSq = 1.0e-12;
constexpr double kSlopeEpsilon = 1.0e-5;
constexpr double kRiseAbsEpsilon = 1.0e-6;
constexpr double kSlideAxisRatioEpsilon = 1.0e-5;
// Relative tolerance on maxSubstepDistance when planning substep counts so exact decimal
// binary32 float multiples (e.g., 10.0f * 0.1f / 0.25f where double(0.1f) > 0.1) do not
// spuriously round up to an extra substep via std::ceil.
constexpr double kSubstepDistRelEpsilon = 1.0e-6;
// Matches Native/core/free_fly.hpp kFlyMaxWrappedYawF: largest binary32 float <= pi.
constexpr float kMaxWrappedYawF = 0x1.921fb4p+1f;
static_assert(static_cast<double>(kMaxWrappedYawF) <= kPi,
              "kMaxWrappedYawF must not exceed kPi");

inline double sanitizeFiniteD(double value) noexcept {
    return std::isfinite(value) ? value : 0.0;
}

inline double sanitizeNonNegativeD(float value) noexcept {
    const double v = sanitizeFiniteD(static_cast<double>(value));
    return v > 0.0 ? v : 0.0;
}

inline float normalizeZeroF(float value) noexcept {
    return value == 0.0f ? 0.0f : value;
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

inline bool isNarrowableToFloat(double value) noexcept {
    constexpr double kMaxFloatD = static_cast<double>((std::numeric_limits<float>::max)());
    return std::isfinite(value) && std::abs(value) <= kMaxFloatD;
}

inline float safeNarrowFloat(double nextValue, double fallbackValue) noexcept {
    if (isNarrowableToFloat(nextValue)) {
        return normalizeZeroF(static_cast<float>(nextValue));
    }
    if (isNarrowableToFloat(fallbackValue)) {
        return normalizeZeroF(static_cast<float>(fallbackValue));
    }
    return 0.0f;
}

inline double wrapYawD(double yawRadians) noexcept {
    const double y = sanitizeFiniteD(yawRadians);
    const double wrapped = std::remainder(y, kTwoPi);
    if (!std::isfinite(wrapped)) {
        return 0.0;
    }
    return wrapped == 0.0 ? 0.0 : wrapped;
}

inline float narrowWrappedYawF(double wrappedYaw) noexcept {
    const float narrowed = normalizeZeroF(static_cast<float>(wrappedYaw));
    if (narrowed > kMaxWrappedYawF) {
        return kMaxWrappedYawF;
    }
    if (narrowed < -kMaxWrappedYawF) {
        return -kMaxWrappedYawF;
    }
    return narrowed;
}

inline double sanitizeMaxPitchD(float maxPitchRadians) noexcept {
    constexpr float kProbePitch = 1.5707964f; // > pi/2; clamped by clampFlyPitch to safe limit
    return static_cast<double>(clampFlyPitch(kProbePitch, maxPitchRadians));
}

inline double sanitizeMaxSlopeD(float maxSlopeRadians) noexcept {
    const double s = sanitizeFiniteD(static_cast<double>(maxSlopeRadians));
    return clampD(s, 0.0, kHardMaxSlopeRadians);
}

inline double moveTowardsD(double current, double target, double maxDelta) noexcept {
    const double diff = target - current;
    if (std::abs(diff) <= maxDelta) {
        return target;
    }
    return diff > 0.0 ? (current + maxDelta) : (current - maxDelta);
}

inline bool isInsideBoundsD(double x, double z, const GroundWalkBounds& bounds) noexcept {
    if (!std::isfinite(x) || !std::isfinite(z)) {
        return false;
    }
    if (!bounds.enabled) {
        return true;
    }
    if (!std::isfinite(bounds.minX) || !std::isfinite(bounds.maxX) ||
        !std::isfinite(bounds.minZ) || !std::isfinite(bounds.maxZ) ||
        !std::isfinite(bounds.margin)) {
        return false;
    }
    const double inset = bounds.margin > 0.0f ? static_cast<double>(bounds.margin) : 0.0;
    const double loX = static_cast<double>(bounds.minX) + inset;
    const double hiX = static_cast<double>(bounds.maxX) - inset;
    const double loZ = static_cast<double>(bounds.minZ) + inset;
    const double hiZ = static_cast<double>(bounds.maxZ) - inset;
    if (!std::isfinite(loX) || !std::isfinite(hiX) ||
        !std::isfinite(loZ) || !std::isfinite(hiZ) ||
        loX > hiX || loZ > hiZ) {
        return false;
    }
    return x >= loX && x <= hiX && z >= loZ && z <= hiZ;
}

struct CandidateEval {
    GroundRejectReason reason = GroundRejectReason::None;
    float x = 0.0f;
    float z = 0.0f;
    float groundY = 0.0f;
};

template <typename Sampler>
inline CandidateEval evaluateCandidate(double candX,
                                       double candZ,
                                       bool checkTransition,
                                       double curX,
                                       double curGroundY,
                                       double curZ,
                                       const Sampler& sampler,
                                       const GroundWalkConfig& config,
                                       double cosMaxSlope,
                                       double tanMaxSlope,
                                       double maxWaterDepth) {
    CandidateEval out{};
    if (!isNarrowableToFloat(candX) || !isNarrowableToFloat(candZ)) {
        out.reason = GroundRejectReason::OutOfBounds;
        return out;
    }

    const float candXF = normalizeZeroF(static_cast<float>(candX));
    const float candZF = normalizeZeroF(static_cast<float>(candZ));
    out.x = candXF;
    out.z = candZF;

    if (!isInsideBoundsD(static_cast<double>(candXF), static_cast<double>(candZF), config.bounds)) {
        out.reason = GroundRejectReason::OutOfBounds;
        return out;
    }

    const GroundSample sample = sampler(candXF, candZF);
    if (!sample.valid || !std::isfinite(sample.groundY)) {
        out.reason = GroundRejectReason::InvalidTerrain;
        return out;
    }
    if (sample.hasWater && !std::isfinite(sample.waterY)) {
        out.reason = GroundRejectReason::InvalidTerrain;
        return out;
    }

    double unitNormalY = 1.0;
    if (sample.hasNormal) {
        const double nx = static_cast<double>(sample.normal.x);
        const double ny = static_cast<double>(sample.normal.y);
        const double nz = static_cast<double>(sample.normal.z);
        if (!std::isfinite(nx) || !std::isfinite(ny) || !std::isfinite(nz)) {
            out.reason = GroundRejectReason::InvalidTerrain;
            return out;
        }
        const double lenSq = nx * nx + ny * ny + nz * nz;
        if (!std::isfinite(lenSq) || lenSq <= kMinNormalLengthSq) {
            out.reason = GroundRejectReason::InvalidTerrain;
            return out;
        }
        unitNormalY = ny / std::sqrt(lenSq);
        if (!std::isfinite(unitNormalY)) {
            out.reason = GroundRejectReason::InvalidTerrain;
            return out;
        }
    }

    bool isSwimmingCandidate = false;
    double effectiveGroundY = static_cast<double>(sample.groundY);
    if (sample.waterOnly) {
        if (!config.allowSwimming || !config.allowWaterOnlySwimming) {
            out.reason = GroundRejectReason::Water;
            return out;
        }
        isSwimmingCandidate = true;
        effectiveGroundY = static_cast<double>(sample.waterY) - static_cast<double>(config.swimSubmergeOffset);
    } else if (sample.hasWater) {
        const double waterDepth =
            static_cast<double>(sample.waterY) - static_cast<double>(sample.groundY);
        if (!std::isfinite(waterDepth)) {
            out.reason = GroundRejectReason::Water;
            return out;
        }
        if (config.allowSwimming) {
            if (waterDepth > static_cast<double>(config.swimDepthThreshold)) {
                isSwimmingCandidate = true;
                const double floatY =
                    static_cast<double>(sample.waterY) - static_cast<double>(config.swimSubmergeOffset);
                effectiveGroundY = (floatY > effectiveGroundY) ? floatY : effectiveGroundY;
            }
        } else if (waterDepth > maxWaterDepth) {
            out.reason = GroundRejectReason::Water;
            return out;
        }
    }

    const double sampleGroundY = effectiveGroundY;
    const bool movingDownhill =
        checkTransition && std::isfinite(curGroundY) && (sampleGroundY < curGroundY);

    // Temporary surface-normal slope cutoff.
    // PLACEHOLDER: pending PrimalPrey.exe parity
    if (sample.hasNormal && !isSwimmingCandidate) {
        if (unitNormalY <= 0.0) {
            out.reason = GroundRejectReason::SteepSlope;
            return out;
        }
        if ((unitNormalY + kSlopeEpsilon) < cosMaxSlope &&
            (config.rejectSteepDownhill || !movingDownhill)) {
            out.reason = GroundRejectReason::SteepSlope;
            return out;
        }
    }

    if (checkTransition) {
        const double dx = static_cast<double>(candXF) - curX;
        const double dz = static_cast<double>(candZF) - curZ;
        const double horizDist = std::hypot(dx, dz);
        if (std::isfinite(horizDist) && horizDist > 0.0) {
            const double deltaY = sampleGroundY - curGroundY;
            if (!std::isfinite(deltaY)) {
                out.reason = GroundRejectReason::InvalidTerrain;
                return out;
            }
            // Temporary symmetric rise/drop transition guard.
            // PLACEHOLDER: pending PrimalPrey.exe parity
            const double maxRise = horizDist * (tanMaxSlope + kSlopeEpsilon) + kRiseAbsEpsilon;
            if (deltaY > maxRise) {
                out.reason = GroundRejectReason::SteepSlope;
                return out;
            }
            if (config.rejectSteepDownhill && (-deltaY) > maxRise) {
                out.reason = GroundRejectReason::SteepSlope;
                return out;
            }
        }
    }

    out.reason = GroundRejectReason::None;
    out.groundY = normalizeZeroF(static_cast<float>(sampleGroundY));
    return out;
}

} // namespace ground_detail

inline bool isInsideGroundWalkBounds(float x, float z, const GroundWalkBounds& bounds) noexcept {
    return ground_detail::isInsideBoundsD(static_cast<double>(x), static_cast<double>(z), bounds);
}

// Unit horizontal forward vector in the XZ plane for yaw (D3D LH: yaw=0 -> +Z, +yaw -> +X).
inline Point groundWalkHorizontalForward(float yawRadians) {
    const double yaw = static_cast<double>(wrapFlyYaw(yawRadians));
    return Point{
        ground_detail::normalizeZeroF(static_cast<float>(std::sin(yaw))),
        0.0f,
        ground_detail::normalizeZeroF(static_cast<float>(std::cos(yaw))),
    };
}

// Unit horizontal right vector in the XZ plane for yaw (D3D LH: yaw=0 -> +X, +pi/2 -> -Z).
inline Point groundWalkHorizontalRight(float yawRadians) {
    const double yaw = static_cast<double>(wrapFlyYaw(yawRadians));
    return Point{
        ground_detail::normalizeZeroF(static_cast<float>(std::cos(yaw))),
        0.0f,
        ground_detail::normalizeZeroF(static_cast<float>(-std::sin(yaw))),
    };
}

inline Point groundWalkFootPosition(const GroundWalkState& state) noexcept {
    return Point{state.x, state.groundY, state.z};
}

inline Point groundWalkEyePosition(const GroundWalkState& state) noexcept {
    return Point{state.x, state.eyeY, state.z};
}

// Converts GroundWalkState eye position and orientation into pp::FlyPose for camera integration.
inline FlyPose toFlyPose(const GroundWalkState& state) noexcept {
    return FlyPose{state.x, state.eyeY, state.z, state.yaw, state.pitch};
}

// Returns the orthonormal D3D LH camera basis (right, up, forward) via Native/core/free_fly.hpp.
inline FlyBasis groundWalkBasis(const GroundWalkState& state) {
    return flyBasis(toFlyPose(state));
}

// Places/validates state onto terrain at (state.x, state.z), updating groundY, eyeOffset, eyeY,
// and grounded. Preserves Crouching stance if set; otherwise normalizes stance to Standing.
template <typename Sampler>
inline GroundRejectReason placeGroundWalk(GroundWalkState& state,
                                          const Sampler& sampler,
                                          const GroundWalkConfig& config = GroundWalkConfig{}) {
    const double maxPitch = ground_detail::sanitizeMaxPitchD(config.maxPitchRadians);
    const double maxSlope = ground_detail::sanitizeMaxSlopeD(config.maxSlopeRadians);
    const double cosMaxSlope = std::cos(maxSlope);
    const double tanMaxSlope = std::tan(maxSlope);
    const double maxWaterDepth = ground_detail::sanitizeNonNegativeD(config.maxWaterDepth);
    const double standEye = ground_detail::sanitizeNonNegativeD(config.standEyeHeight);
    const double crouchEye = ground_detail::sanitizeNonNegativeD(config.crouchEyeHeight);

    const double yaw = ground_detail::wrapYawD(static_cast<double>(state.yaw));
    const double pitch = ground_detail::clampD(
        ground_detail::sanitizeFiniteD(static_cast<double>(state.pitch)),
        -maxPitch,
        maxPitch);
    state.yaw = ground_detail::narrowWrappedYawF(yaw);
    state.pitch = ground_detail::normalizeZeroF(static_cast<float>(pitch));

    // Temporary stance normalization & instant eye offset on placement.
    // PLACEHOLDER: pending PrimalPrey.exe parity
    const bool crouched = (state.stance == GroundStance::Crouching);
    state.stance = crouched ? GroundStance::Crouching : GroundStance::Standing;
    const double targetEye = crouched ? crouchEye : standEye;
    state.eyeOffset = ground_detail::safeNarrowFloat(targetEye, 0.0);

    if (!std::isfinite(state.x) || !std::isfinite(state.z)) {
        state.x = ground_detail::safeNarrowFloat(ground_detail::sanitizeFiniteD(state.x), 0.0);
        state.z = ground_detail::safeNarrowFloat(ground_detail::sanitizeFiniteD(state.z), 0.0);
        state.groundY = ground_detail::safeNarrowFloat(ground_detail::sanitizeFiniteD(state.groundY), 0.0);
        state.eyeY = ground_detail::safeNarrowFloat(
            static_cast<double>(state.groundY) + static_cast<double>(state.eyeOffset),
            static_cast<double>(state.groundY));
        state.grounded = false;
        return GroundRejectReason::OutOfBounds;
    }

    const ground_detail::CandidateEval eval = ground_detail::evaluateCandidate(
        static_cast<double>(state.x),
        static_cast<double>(state.z),
        false,
        0.0,
        0.0,
        0.0,
        sampler,
        config,
        cosMaxSlope,
        tanMaxSlope,
        maxWaterDepth);

    state.x = ground_detail::normalizeZeroF(state.x);
    state.z = ground_detail::normalizeZeroF(state.z);
    if (eval.reason != GroundRejectReason::None) {
        state.groundY = ground_detail::safeNarrowFloat(ground_detail::sanitizeFiniteD(state.groundY), 0.0);
        state.eyeY = ground_detail::safeNarrowFloat(
            static_cast<double>(state.groundY) + static_cast<double>(state.eyeOffset),
            static_cast<double>(state.groundY));
        state.grounded = false;
        return eval.reason;
    }

    state.groundY = eval.groundY;
    state.eyeY = ground_detail::safeNarrowFloat(
        static_cast<double>(state.groundY) + static_cast<double>(state.eyeOffset),
        static_cast<double>(state.groundY));
    state.grounded = true;
    return GroundRejectReason::None;
}

// Advances grounded player movement by dtSeconds using normalized yaw-plane motion, crouch/sprint
// speed & eye-height transition, substep integration, and boundary/terrain/water/slope rejection.
template <typename Sampler>
inline GroundStepResult stepGroundWalk(GroundWalkState& state,
                                       const GroundWalkInput& input,
                                       float dtSeconds,
                                       const Sampler& sampler,
                                       const GroundWalkConfig& config = GroundWalkConfig{}) {
    GroundStepResult result{};

    const double walkSpeed = ground_detail::sanitizeNonNegativeD(config.walkSpeed);
    const double crouchMult = ground_detail::sanitizeNonNegativeD(config.crouchSpeedMultiplier);
    const double sprintMult = ground_detail::sanitizeNonNegativeD(config.sprintSpeedMultiplier);
    const double mouseSens = ground_detail::sanitizeNonNegativeD(config.mouseSensitivity);
    const double maxPitch = ground_detail::sanitizeMaxPitchD(config.maxPitchRadians);
    const double standEye = ground_detail::sanitizeNonNegativeD(config.standEyeHeight);
    const double crouchEye = ground_detail::sanitizeNonNegativeD(config.crouchEyeHeight);
    const double eyeRate = ground_detail::sanitizeNonNegativeD(config.eyeHeightTransitionSpeed);
    const double maxSlope = ground_detail::sanitizeMaxSlopeD(config.maxSlopeRadians);
    const double cosMaxSlope = std::cos(maxSlope);
    const double tanMaxSlope = std::tan(maxSlope);
    const double maxWaterDepth = ground_detail::sanitizeNonNegativeD(config.maxWaterDepth);
    const double maxSubstepDist = ground_detail::sanitizeNonNegativeD(config.maxSubstepDistance);
    const std::uint32_t maxSubsteps = config.maxSubsteps > 0u ? config.maxSubsteps : 1u;

    const float dtF = clampFlyDt(dtSeconds, config.maxDtSeconds);
    const double dt = static_cast<double>(dtF);
    result.clampedDtSeconds = dtF;

    // 1. Frame-rate-independent look update (matching Native/core/free_fly.hpp).
    const double startYaw = ground_detail::wrapYawD(static_cast<double>(state.yaw));
    const double startPitch = ground_detail::clampD(
        ground_detail::sanitizeFiniteD(static_cast<double>(state.pitch)),
        -maxPitch,
        maxPitch);
    const double mouseX = ground_detail::sanitizeFiniteD(static_cast<double>(input.mouseX));
    const double mouseY = ground_detail::sanitizeFiniteD(static_cast<double>(input.mouseY));

    const double yawDelta = ground_detail::wrapYawD(mouseX * mouseSens);
    const double nextYaw = ground_detail::wrapYawD(startYaw + yawDelta);
    const double nextPitch = ground_detail::clampD(startPitch - mouseY * mouseSens, -maxPitch, maxPitch);

    state.yaw = ground_detail::narrowWrappedYawF(nextYaw);
    state.pitch = ground_detail::normalizeZeroF(static_cast<float>(nextPitch));

    // 2. Normalize local horizontal input and resolve crouch/sprint stance & speed.
    const double rawForward = ground_detail::sanitizeFiniteD(static_cast<double>(input.forward));
    const double rawRight = ground_detail::sanitizeFiniteD(static_cast<double>(input.right));
    const double inputLenSq = rawForward * rawForward + rawRight * rawRight;
    const bool hasMoveInput = std::isfinite(inputLenSq) && inputLenSq > 0.0;

    double normForward = 0.0;
    double normRight = 0.0;
    if (hasMoveInput) {
        if (inputLenSq > 1.0) {
            const double invLen = 1.0 / std::sqrt(inputLenSq);
            normForward = rawForward * invLen;
            normRight = rawRight * invLen;
        } else {
            normForward = rawForward;
            normRight = rawRight;
        }
        const double backMult =
            (std::isfinite(config.backwardSpeedMultiplier) && config.backwardSpeedMultiplier > 0.0f)
                ? static_cast<double>(config.backwardSpeedMultiplier)
                : 1.0;
        if (normForward < 0.0 && backMult != 1.0) {
            normForward *= backMult;
        }
    }

    // Temporary crouch-over-sprint priority & speed multipliers.
    // PLACEHOLDER: pending PrimalPrey.exe parity
    double speed = walkSpeed;
    if (input.crouch) {
        state.stance = GroundStance::Crouching;
        speed = walkSpeed * crouchMult;
    } else if (input.sprint && hasMoveInput) {
        state.stance = GroundStance::Sprinting;
        speed = walkSpeed * sprintMult;
    } else {
        state.stance = GroundStance::Standing;
        speed = walkSpeed;
    }
    if (config.allowSwimming && state.swimming) {
        speed *= static_cast<double>(config.swimSpeedMultiplier);
    }
    if (config.enableQuicksand && state.inQuicksand) {
        // Immediately slow walking speed in quicksand (matching water drag) and slow
        // further toward quicksandMinSpeedMultiplier as the player sinks deeper.
        const double h = ground_detail::clampD(static_cast<double>(state.quicksandHeightScale), 0.0, 1.0);
        const double baseMult = ground_detail::clampD(static_cast<double>(config.quicksandSpeedMultiplier), 0.01, 1.0);
        const double minMult = ground_detail::clampD(static_cast<double>(config.quicksandMinSpeedMultiplier), 0.01, 1.0);
        speed *= std::max(minMult, baseMult * h * h);
    }
    if (!std::isfinite(speed) || speed < 0.0) {
        speed = 0.0;
    }
    result.speedApplied = ground_detail::safeNarrowFloat(speed, 0.0);

    // 3. Deterministic frame-rate-independent linear eye-height transition.
    // Temporary linear eye-height transition rate/curve.
    // PLACEHOLDER: pending PrimalPrey.exe parity
    const double targetEye = (state.stance == GroundStance::Crouching) ? crouchEye : standEye;
    double curEyeOffset = std::isfinite(state.eyeOffset)
                              ? static_cast<double>(state.eyeOffset)
                              : targetEye;
    if (curEyeOffset < 0.0) {
        curEyeOffset = 0.0;
    }
    double nextEyeOffset = curEyeOffset;
    if (eyeRate == 0.0) {
        nextEyeOffset = targetEye;
    } else if (dt > 0.0) {
        nextEyeOffset = ground_detail::moveTowardsD(curEyeOffset, targetEye, eyeRate * dt);
    }
    state.eyeOffset = ground_detail::safeNarrowFloat(nextEyeOffset, targetEye);

    // 4. Sanitize current position and lazily ground if not yet grounded.
    const bool rawPosFinite = std::isfinite(state.x) && std::isfinite(state.z);
    double curX = ground_detail::sanitizeFiniteD(static_cast<double>(state.x));
    double curZ = ground_detail::sanitizeFiniteD(static_cast<double>(state.z));
    double curGroundY = ground_detail::sanitizeFiniteD(static_cast<double>(state.groundY));

    if (!rawPosFinite) {
        state.x = ground_detail::safeNarrowFloat(curX, 0.0);
        state.z = ground_detail::safeNarrowFloat(curZ, 0.0);
        state.groundY = ground_detail::safeNarrowFloat(curGroundY, 0.0);
        state.eyeY = ground_detail::safeNarrowFloat(
            static_cast<double>(state.groundY) + static_cast<double>(state.eyeOffset),
            static_cast<double>(state.groundY));
        state.grounded = false;
        result.blocked = true;
        result.rejectReason = GroundRejectReason::OutOfBounds;
        return result;
    }

    const bool needsGrounding = !state.grounded || !std::isfinite(state.groundY);
    if (needsGrounding) {
        const ground_detail::CandidateEval initEval = ground_detail::evaluateCandidate(
            curX,
            curZ,
            false,
            0.0,
            0.0,
            0.0,
            sampler,
            config,
            cosMaxSlope,
            tanMaxSlope,
            maxWaterDepth);
        if (initEval.reason != GroundRejectReason::None) {
            state.x = ground_detail::safeNarrowFloat(curX, 0.0);
            state.z = ground_detail::safeNarrowFloat(curZ, 0.0);
            state.groundY = ground_detail::safeNarrowFloat(curGroundY, 0.0);
            state.eyeY = ground_detail::safeNarrowFloat(
                static_cast<double>(state.groundY) + static_cast<double>(state.eyeOffset),
                static_cast<double>(state.groundY));
            state.grounded = false;
            result.blocked = true;
            result.rejectReason = initEval.reason;
            return result;
        }
        curX = static_cast<double>(initEval.x);
        curZ = static_cast<double>(initEval.z);
        curGroundY = static_cast<double>(initEval.groundY);
        state.grounded = true;
    }

    // 5. Compute yaw-only horizontal displacement (pitch has zero effect on ground travel).
    const double moveYaw = static_cast<double>(state.yaw);
    const double sy = std::sin(moveYaw);
    const double cy = std::cos(moveYaw);
    const double dirX = sy * normForward + cy * normRight;
    const double dirZ = cy * normForward - sy * normRight;

    const double totalDx = dirX * speed * dt;
    const double totalDz = dirZ * speed * dt;
    const double totalDist = std::hypot(totalDx, totalDz);

    auto updateSurfaceHazardState = [&](double sx, double sz) {
        if (!config.allowSwimming && !config.enableQuicksand) {
            state.inWater = false;
            state.swimming = false;
            state.inQuicksand = false;
            state.inLava = false;
            state.quicksandSinkDepth = 0.0f;
            return;
        }
        const GroundSample curSample = sampler(static_cast<float>(sx), static_cast<float>(sz));
        if (curSample.valid && curSample.hasWater && std::isfinite(curSample.waterY)) {
            const double depth = curSample.waterOnly
                ? static_cast<double>(config.swimDepthThreshold) + 1.0
                : (static_cast<double>(curSample.waterY) - static_cast<double>(curSample.groundY));
            state.inWater = (depth > 0.05);
            state.swimming = config.allowSwimming && (curSample.waterOnly || depth > static_cast<double>(config.swimDepthThreshold));
            state.waterY = curSample.waterY;
            state.waterDepth = (depth > 0.0) ? static_cast<float>(depth) : 0.0f;
        } else {
            state.inWater = false;
            state.swimming = false;
            state.waterDepth = 0.0f;
        }
        const bool hasQsHeight = curSample.hasQuicksand && std::isfinite(curSample.quicksandY);
        // Match PrimalPrey.exe 0x004A5362..0x004A53A7: when pool height is known, require
        // isQuicksand && groundY <= quicksandY so shallow edges recover to full height.
        const bool onQsSurface = curSample.valid &&
            (hasQsHeight
                 ? (curSample.isQuicksand && curSample.groundY <= curSample.quicksandY + 1.0e-3f)
                 : curSample.isQuicksand);
        state.inQuicksand = config.enableQuicksand && onQsSurface && !state.swimming;
        state.inLava = curSample.valid && curSample.isLava && !state.swimming;
        if (state.inQuicksand) {
            // Exact PrimalPrey.exe 0x004A543B..0x004A5464: heightScale = max(0.0, heightScale - 0.1 * dt)
            const double sinkRate = std::max(0.0, static_cast<double>(config.quicksandSinkScaleRate));
            const double nextH = ground_detail::clampD(static_cast<double>(state.quicksandHeightScale) - sinkRate * dt, 0.0, 1.0);
            state.quicksandHeightScale = static_cast<float>(nextH);
        } else if (state.quicksandHeightScale < 1.0f) {
            // Exact PrimalPrey.exe 0x004A54E3..0x004A5548: heightScale = min(1.0, heightScale + 0.2 * dt)
            const double recRate = std::max(0.0, static_cast<double>(config.quicksandRecoverScaleRate));
            const double nextH = ground_detail::clampD(static_cast<double>(state.quicksandHeightScale) + recRate * dt, 0.0, 1.0);
            state.quicksandHeightScale = static_cast<float>(nextH);
        }
        state.quicksandSinkDepth = static_cast<float>(
            std::max(0.0, static_cast<double>(state.eyeOffset) * (1.0 - static_cast<double>(state.quicksandHeightScale))));
    };

    if (!std::isfinite(totalDist) || totalDist <= 0.0) {
        updateSurfaceHazardState(curX, curZ);
        state.x = ground_detail::safeNarrowFloat(curX, 0.0);
        state.z = ground_detail::safeNarrowFloat(curZ, 0.0);
        state.groundY = ground_detail::safeNarrowFloat(curGroundY, 0.0);
        // Exact PrimalPrey.exe SPlayer::GetCameraEyePosition (0x004B52F0..0x004B530D):
        // eyeY = footY + eyeOffset * quicksandHeightScale (never sinks below surface floor).
        const double qsScaleStat = ground_detail::clampD(static_cast<double>(state.quicksandHeightScale), 0.0, 1.0);
        state.eyeY = ground_detail::safeNarrowFloat(
            static_cast<double>(state.groundY) + static_cast<double>(state.eyeOffset) * qsScaleStat,
            static_cast<double>(state.groundY));
        return result;
    }

    // 6. Plan and execute bounded substeps with rejection and optional axis sliding.
    std::uint32_t substepCount = 1u;
    if (maxSubstepDist > 0.0) {
        const double allowedSubstepDist =
            maxSubstepDist * (1.0 + ground_detail::kSubstepDistRelEpsilon);
        if (totalDist > allowedSubstepDist) {
            const double needed = std::ceil(totalDist / allowedSubstepDist);
            if (!std::isfinite(needed) || needed >= static_cast<double>(maxSubsteps)) {
                substepCount = maxSubsteps;
            } else if (needed > 1.0) {
                substepCount = static_cast<std::uint32_t>(needed);
            }
        }
    }
    result.substepsPlanned = substepCount;

    const double stepDx = totalDx / static_cast<double>(substepCount);
    const double stepDz = totalDz / static_cast<double>(substepCount);
    const double stepLen = std::hypot(stepDx, stepDz);
    double movedDist = 0.0;

    for (std::uint32_t i = 0u; i < substepCount; ++i) {
        ++result.substepsExecuted;

        const ground_detail::CandidateEval fullEval = ground_detail::evaluateCandidate(
            curX + stepDx,
            curZ + stepDz,
            true,
            curX,
            curGroundY,
            curZ,
            sampler,
            config,
            cosMaxSlope,
            tanMaxSlope,
            maxWaterDepth);

        if (fullEval.reason == GroundRejectReason::None) {
            const double actualDx = static_cast<double>(fullEval.x) - curX;
            const double actualDz = static_cast<double>(fullEval.z) - curZ;
            const double actualDist = std::hypot(actualDx, actualDz);
            curX = static_cast<double>(fullEval.x);
            curZ = static_cast<double>(fullEval.z);
            curGroundY = static_cast<double>(fullEval.groundY);
            movedDist += actualDist;
            ++result.substepsAccepted;
            if (actualDist > 0.0) {
                result.moved = true;
            }
            continue;
        }

        result.blocked = true;
        if (result.rejectReason == GroundRejectReason::None) {
            result.rejectReason = fullEval.reason;
        }

        bool slidThisSubstep = false;
        const bool isDiagonal = config.allowAxisSlide &&
                                stepLen > 0.0 &&
                                std::abs(stepDx) > ground_detail::kSlideAxisRatioEpsilon * stepLen &&
                                std::abs(stepDz) > ground_detail::kSlideAxisRatioEpsilon * stepLen;

        if (isDiagonal) {
            const float curXF = ground_detail::normalizeZeroF(static_cast<float>(curX));
            const float curZF = ground_detail::normalizeZeroF(static_cast<float>(curZ));

            // Temporary axis-priority slide fallback.
            // Deterministic priority: attempt the larger axis component first (X before Z on ties).
            // PLACEHOLDER: pending PrimalPrey.exe parity
            const bool tryXFirst = std::abs(stepDx) >= std::abs(stepDz);
            for (int attempt = 0; attempt < 2; ++attempt) {
                const bool tryX = (attempt == 0) ? tryXFirst : !tryXFirst;
                const double slideX = tryX ? (curX + stepDx) : curX;
                const double slideZ = tryX ? curZ : (curZ + stepDz);

                if (!ground_detail::isNarrowableToFloat(slideX) ||
                    !ground_detail::isNarrowableToFloat(slideZ)) {
                    continue;
                }
                const float slideXF = ground_detail::normalizeZeroF(static_cast<float>(slideX));
                const float slideZF = ground_detail::normalizeZeroF(static_cast<float>(slideZ));
                if (slideXF == curXF && slideZF == curZF) {
                    continue;
                }

                const ground_detail::CandidateEval slideEval = ground_detail::evaluateCandidate(
                    slideX,
                    slideZ,
                    true,
                    curX,
                    curGroundY,
                    curZ,
                    sampler,
                    config,
                    cosMaxSlope,
                    tanMaxSlope,
                    maxWaterDepth);

                if (slideEval.reason == GroundRejectReason::None) {
                    const double actualDx = static_cast<double>(slideEval.x) - curX;
                    const double actualDz = static_cast<double>(slideEval.z) - curZ;
                    const double actualDist = std::hypot(actualDx, actualDz);
                    curX = static_cast<double>(slideEval.x);
                    curZ = static_cast<double>(slideEval.z);
                    curGroundY = static_cast<double>(slideEval.groundY);
                    movedDist += actualDist;
                    ++result.substepsAccepted;
                    result.slid = true;
                    if (actualDist > 0.0) {
                        result.moved = true;
                    }
                    slidThisSubstep = true;
                    break;
                }
            }
        }

        if (!slidThisSubstep) {
            break;
        }
    }

    updateSurfaceHazardState(curX, curZ);
    state.x = ground_detail::safeNarrowFloat(curX, 0.0);
    state.z = ground_detail::safeNarrowFloat(curZ, 0.0);
    state.groundY = ground_detail::safeNarrowFloat(curGroundY, 0.0);
    // Exact PrimalPrey.exe SPlayer::GetCameraEyePosition (0x004B52F0..0x004B530D):
    // eyeY = footY + eyeOffset * quicksandHeightScale (never sinks below surface floor).
    const double qsScaleMove = ground_detail::clampD(static_cast<double>(state.quicksandHeightScale), 0.0, 1.0);
    state.eyeY = ground_detail::safeNarrowFloat(
        static_cast<double>(state.groundY) + static_cast<double>(state.eyeOffset) * qsScaleMove,
        static_cast<double>(state.groundY));
    result.horizontalDistance = ground_detail::safeNarrowFloat(movedDist, 0.0);
    return result;
}

} // namespace pp
