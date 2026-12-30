#pragma once
#include <algorithm>

#include "core/projectiles.hpp"
#include "core/shot_trace.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <vector>

namespace pp {

// Original compact portable C++17 simulated game weapon state and shot resolution:
//   - Aim/zoom blend with hold or toggle aim, variable magnification, and optical FOV math
//   - Fire trigger edge detection (rising/falling edges, SemiAuto vs FullAuto, dry-fire edge)
//   - Cooldown, magazine/reserve ammo accounting, timed/instant reload, and reload cancellation
//   - Moving-target swept shot resolution via core/shot_trace.hpp with world occlusion and
//     abstract game health/sleep vital-state payloads
//
// Coordinate & ray convention matches Native/core/shot_trace.hpp and Native/core/camera.hpp:
//   FieldWeaponRay accepts caller world-space origin/direction (compatible with
//   pp::CameraPose::eye / lookDirection) and optional world occlusion data or callable.

enum class WeaponFireMode : std::uint8_t {
    SemiAuto = 0, // Fires strictly on fireHeld rising edge
    FullAuto = 1, // Fires on rising edge and repeats while fireHeld remains true after cooldown
};

enum class FieldWeaponBlockReason : std::uint8_t {
    None = 0,
    NoFireInput = 1,
    WaitingForTriggerRelease = 2,
    Cooldown = 3,
    Reloading = 4,
    Empty = 5,
    InvalidParameters = 6,
    InvalidRay = 7,
};

// PrimalPrey.exe weapon state machine / scope / beam / audio constants:
//   - SDWRail::vtable[1] (0x00463D3B, vt=0x005C2254):
//       0x00463D85 pushes "ws-railgun-loop", 0x00463DA7 pushes "Weapon", handle stored at [this+0x1a4].
//       vtable[17] (0x00464086) starts loop (1,0,0); vtable[18] (0x004640C8) stops loop.
//   - SDWRail::vtable[2] (0x00463E2B), SDWRifle::vtable[2] (0x00465025), SDWTranqR::vtable[2] (0x00466C68):
//       checks signed word [this+0x80] == 3 or 4 and clears [this+0x1a0] ("zoomed") = 0.
//       "loadscope" sets [this+0x198] = 1; "usescope" checks [this+0x198] != 0.
//   - SDWShrink::vtable[4] (0x00465A8D, vt=0x005C2350):
//       beam visibility [([this+0x194])+0x14] = 1 iff [this+0x80] == 2 && ([this+0x188] & 1) != 0.
//   - SDWTranqR::vtable[1] (0x0046689D, vt=0x005C24A0):
//       0x004668EA writes 0xC0800000 (-4.0f) to [([this+0xe0])+0x3c].
//       when [this+0x198] != 0, allocates 0xa4-byte scope object and loads
//       "ModelFiles" / "Equipment" / "Scope" (0x00466953..0x0046695D).
//   - SDWStasis::vtable[1] (0x004663D6, vt=0x005C23F8):
//       0x004663FD writes 1 to [([this+0x18c])+0x88] after base init succeeds.
//   - SDECrosshair::vtable[1] (0x0043FB67, vt=0x005C1B30):
//       loads model "Crosshair" under "ModelFiles"/"Weapons" (0x0043FB9A..0x0043FBA4),
//       sets scale 16.0f (0x41800000, 0x0043FBF2), anim "Normal" (0x0043FC08),
//       [this+0x50] = 1.0f (0x3f800000, 0x0043FC9B), [this+0x14] = 1 (0x0043FCCC).
//   - SDECrosshair::vtable[13] (0x004400E9, vt=0x005C1B30):
//       returns ([this+0x14] & 1) != 0.
//   - SDECrosshair::vtable[2] (0x00441116, vt=0x005C1B30):
//       "showweapon" returns 0 when binocActive ([this+0xb4]) == 1 or scopeActive ([this+0xb0]) == 1, else 1.
//       "setscopefov" stores atoi(arg) at [this+0xc8]; "setbinoc" sets [this+0xb4] = (arg == "yes").
//   - SDECrosshair::vtable[14] (0x004413AD, vt=0x005C1B30):
//       default range = -1.0f (0x0044143D), update interval = 250 ms (0x00441449, 0xfa),
//       rangefinder ray distance = 1024.0f (0x004414EB, 0x44800000).
//   - SDWRifle::vtable[1] (0x00464C6A, vt=0x005C22A8):
//       when [this+0x198] != 0, allocates 0xa4-byte scope object and loads "Scope" (0x00464D10).
//   - SDWShrink::vtable[1] (0x004656FA, vt=0x005C2350):
//       loads model "shrink_arc" under "ModelFiles"/"Weapons" (0x00465785..0x0046578F),
//       initializes word ptr [([this+0xe0])+0x64] = 2 (0x00465812).
//       vtable[16] (0x00465E87) stops [this+0xf8] and anim if playing;
//       vtable[17] (0x00465EE3) starts looping [this+0x198] ("ws-shrinkray-hum-loop", 0x005F4354);
//       vtable[18] (0x00465F25) stops it.
//   - SDEDinoBait::vtable[13] (0x00441A17, vt=0x005C1B94):
//       max 3 baits (slot index = 3 - [this+0x16c], 0x00441AE0..0x00441AF4),
//       forward throw offset = 5.0f (0x40a00000, 0x00441B1B).
//   - SDEStasisMine::vtable[13] (0x00442CC4, vt=0x005C1C78):
//       when [this+0x16c] == 0, displays "screens.scr:itemuseddialog" for 5000 ms (0x1388).
//   - SRailTrail::vtable[24] (0x00464520, vt=0x005C21C8):
//       frame = (GetTickCount() - startTick[+0x1ac]) / 0x64 (100 ms/frame).
//       if frame != currentFrame[+0x1b0]:
//         if frame < 0x0b (11 frames: 0..10): swaps texture prefix "rail_trail" (0x005F3FE8)
//         using "RailTrail-rail_trail0000--24-0" (0x005F3FAC) .. "RailTrail-rail_trail0010--24-0"
//         (0x005F3E6C), and stores frame at [+0x1b0].
//         if frame >= 0x0b (>= 1100 ms): calls 0x4112e0(this, 1) to destroy trail actor.
inline constexpr const char* kWeaponSoundGroup = "Weapon";
inline constexpr const char* kRailgunLoopSoundName = "ws-railgun-loop";
inline constexpr const char* kShrinkRayLoopSoundName = "ws-shrinkray-hum-loop";
inline constexpr std::uint8_t kWeaponGunKindShrinkRay = 7u; // matches WildlifeGunKind::ShrinkRay
inline constexpr std::uint8_t kWeaponGunKindRailGun = 11u;  // matches WildlifeGunKind::RailGun
inline constexpr std::int16_t kWeaponStateActive = 2;
inline constexpr std::int16_t kWeaponStateZoomBlocked3 = 3;
inline constexpr std::int16_t kWeaponStateZoomBlocked4 = 4;
inline constexpr float kTranqRifleDataOffset3C = -4.0f;
inline constexpr const char* kTranqRifleScopeModelSection = "ModelFiles";
inline constexpr const char* kTranqRifleScopeModelGroup = "Equipment";
inline constexpr const char* kTranqRifleScopeModelName = "Scope";
inline constexpr std::uint32_t kStasisDataOffset88Flag = 1u;
inline constexpr const char* kCrosshairModelSection = "ModelFiles";
inline constexpr const char* kCrosshairModelGroup = "Weapons";
inline constexpr const char* kCrosshairModelName = "Crosshair";
inline constexpr float kCrosshairModelScale = 16.0f;
inline constexpr const char* kCrosshairDefaultAnimName = "Normal";
inline constexpr float kCrosshairInitialAlphaOrScale = 1.0f;
inline constexpr float kCrosshairDefaultRange = -1.0f;
inline constexpr std::uint32_t kCrosshairRangeUpdateIntervalMs = 250u;
inline constexpr float kCrosshairRangeRayDistance = 1024.0f;
inline constexpr const char* kRifleScopeModelName = "Scope";
inline constexpr const char* kShrinkArcModelSection = "ModelFiles";
inline constexpr const char* kShrinkArcModelGroup = "Weapons";
inline constexpr const char* kShrinkArcModelName = "shrink_arc";
inline constexpr std::uint16_t kShrinkDataOffset64Init = 2u;
inline constexpr std::int32_t kShrinkRayAnimPlayingState = 1; // SDWShrink::vtable[16] (0x00465EBD)
inline constexpr std::uint32_t kDinoBaitMaxCount = 3u;
inline constexpr float kDinoBaitThrowDistance = 5.0f;
inline constexpr std::uint32_t kDinoBaitSpawnMode = 2u;              // SDEDinoBait::vtable[13] (0x00441C9D)
inline constexpr const char* kDinoBaitModelSection = "ModelFiles";   // SDEDinoBait::vtable[13] (0x00441D2D, 0x005F1E6C)
inline constexpr const char* kDinoBaitModelGroup = "Equipment";      // SDEDinoBait::vtable[13] (0x00441D08, 0x005F1E60)
inline constexpr const char* kDinoBaitModelName = "Bait";            // SDEDinoBait::vtable[13] (0x00441CE3, 0x005F1E58)
inline constexpr const char* kStasisMineEmptyMessageKey = "screens.scr:itemuseddialog";
inline constexpr std::uint32_t kStasisMineEmptyMessageDurationMs = 5000u;
inline constexpr std::uint32_t kStasisMineInitialState = 0u; // SDEStasisMine::vtable[13] (0x00442E14)
inline constexpr float kStasisMineThrowDistance = 5.0f;      // SDEStasisMine::vtable[13] (0x00442E3E, 0x40a00000)

// Mirrors SDWShrink::vtable[16] (0x00465EB2..0x00465ECD, vt=0x005C2350):
// stops the weapon animation when isPlaying() (0x518750) returns 1.
inline constexpr bool shouldStopShrinkRayAnimOnDeactivate(std::int32_t animPlayingState) noexcept {
    return animPlayingState == kShrinkRayAnimPlayingState;
}

struct StasisMineDeployExeResult {
    bool deployed = false;
    std::uint32_t initialMineState = kStasisMineInitialState;
    float throwDistance = 0.0f;
    const char* emptyMessageKey = nullptr;
    std::uint32_t emptyMessageDurationMs = 0u;
};

// Mirrors SDEStasisMine::vtable[13] (0x00442CFE..0x00442E3E, vt=0x005C1C78):
// shows "screens.scr:itemuseddialog" for 5000 ms when count == 0; otherwise
// decrements count, initializes mine state ([mine+0x1f0] = 0), and throws 5.0f forward.
inline StasisMineDeployExeResult deployStasisMineExe(std::uint32_t& remainingCount) noexcept {
    StasisMineDeployExeResult out{};
    if (remainingCount == 0u) {
        out.emptyMessageKey = kStasisMineEmptyMessageKey;
        out.emptyMessageDurationMs = kStasisMineEmptyMessageDurationMs;
        return out;
    }
    --remainingCount;
    out.deployed = true;
    out.initialMineState = kStasisMineInitialState;
    out.throwDistance = kStasisMineThrowDistance;
    return out;
}
inline constexpr const char* kRailTrailTexturePrefix = "rail_trail"; // 0x005F3FE8
inline constexpr const char* kRailTrailActorName = "RailTrailTempActor"; // 0x005F3FF4
inline constexpr std::uint32_t kRailTrailFrameDurationMs = 100u; // 0x64 at 0x0046456D
inline constexpr std::uint32_t kRailTrailFrameCount = 11u;       // 0x0b at 0x00464585 (frames 0..10)
inline constexpr float kRailTrailLifetimeSeconds =
    static_cast<float>(kRailTrailFrameDurationMs * kRailTrailFrameCount) * 0.001f; // 1.1f

// Indexed SRailTrail texture names from .data (0x005F3FAC..0x005F3E6C), frame 0..10.
inline constexpr const char* kRailTrailTextureNames[kRailTrailFrameCount] = {
    "RailTrail-rail_trail0000--24-0",
    "RailTrail-rail_trail0001--24-0",
    "RailTrail-rail_trail0002--24-0",
    "RailTrail-rail_trail0003--24-0",
    "RailTrail-rail_trail0004--24-0",
    "RailTrail-rail_trail0005--24-0",
    "RailTrail-rail_trail0006--24-0",
    "RailTrail-rail_trail0007--24-0",
    "RailTrail-rail_trail0008--24-0",
    "RailTrail-rail_trail0009--24-0",
    "RailTrail-rail_trail0010--24-0",
};

// Corpus STX basenames corresponding to kRailTrailTextureNames (0x005F3FAC..0x005F3E6C).
inline constexpr const char* kRailTrailStxBasenames[kRailTrailFrameCount] = {
    "rail_trail0000.stx",
    "rail_trail0001.stx",
    "rail_trail0002.stx",
    "rail_trail0003.stx",
    "rail_trail0004.stx",
    "rail_trail0005.stx",
    "rail_trail0006.stx",
    "rail_trail0007.stx",
    "rail_trail0008.stx",
    "rail_trail0009.stx",
    "rail_trail0010.stx",
};

// Matches SRailTrail::vtable[24] (0x00464520): returns frame index [0..10] or -1 if expired (>= 1100 ms).
inline constexpr int railTrailFrameForElapsedMs(std::uint32_t elapsedMs) noexcept {
    const std::uint32_t frame = elapsedMs / kRailTrailFrameDurationMs;
    return (frame < kRailTrailFrameCount) ? static_cast<int>(frame) : -1;
}

inline constexpr const char* railTrailFrameTextureName(int frame) noexcept {
    if (frame < 0 || static_cast<std::uint32_t>(frame) >= kRailTrailFrameCount) {
        return nullptr;
    }
    return kRailTrailTextureNames[frame];
}

inline constexpr const char* railTrailFrameStxBasename(int frame) noexcept {
    if (frame < 0 || static_cast<std::uint32_t>(frame) >= kRailTrailFrameCount) {
        return nullptr;
    }
    return kRailTrailStxBasenames[frame];
}

// PrimalPrey.exe shared equipment/weapon vtable[6] (0x0045F194; SDEBinoc, SDWFoam, SDWRail, +6 more):
//   - If [this+0x174] == 1 (discrete count mode): returns max(0, [this+0x170]).
//   - Otherwise (charge/float mode): returns trunc([this+0x138] * 10.0f) (.rdata 0x005C0FBC @ 0x0045F1DB).
inline constexpr std::int32_t kEquipmentModeDiscrete = 1;
inline constexpr float kEquipmentChargeDisplayScale = 10.0f;

inline std::int32_t getEquipmentDisplayCount(std::int32_t mode,
                                             std::int32_t ammoCount,
                                             float chargeValue) noexcept {
    if (mode == kEquipmentModeDiscrete) {
        return (ammoCount > 0) ? ammoCount : 0;
    }
    if (!std::isfinite(chargeValue)) {
        return 0;
    }
    return static_cast<std::int32_t>(chargeValue * kEquipmentChargeDisplayScale);
}

// PrimalPrey.exe equipment/weapon per-class vtable[5/6/10/14] overrides:
//   - SDEStasisMine::vtable[6] (0x0044317F, vt=0x005C1C78):
//       returns signed int32 [this+0x16c] directly (remaining mine count).
//   - SDECrosshair::vtable[6] / SDEMap::vtable[6] (0x0043F7E0, vt=0x005C1B30 / 0x005C1BE8):
//       returns fixed constant 0x0a (10).
//   - vtable[5] (0x0043F7C0 SDW*, 0x00441EE3 SDEDinoBait, 0x0044319A SDEStasisMine): returns 1.
//   - vtable[10] (0x0043F800 SDECrosshair/SDEMap/SDW*, 0x00441F20 SDEDinoBait,
//                 0x00443DD0 SDEStasisMine): returns 1.
//   - vtable[14] (0x00462A62 shared SDEBinoc/SDEDinoBait/SDEStasisMine/SDW*): returns 1.
inline constexpr std::int32_t kCrosshairOrMapDisplayCount = 10; // 0x0a @ 0x0043F7EE
inline constexpr std::int32_t kEquipmentVtable5Flag = 1;        // 0x0043F7CE / 0x00441EF1 / 0x004431A8
inline constexpr std::int32_t kEquipmentVtable10Flag = 1;       // 0x0043F80B / 0x00441F2E / 0x00443DDE
inline constexpr std::int32_t kEquipmentVtable14Flag = 1;       // 0x00462A70

inline constexpr std::int32_t getStasisMineDisplayCount(std::int32_t remainingCount) noexcept {
    return remainingCount;
}

// PrimalPrey.exe shared equipment/weapon vtable[4] (0x0045FF5E..0x00460115;
// SDEDinoBait, SDEStasisMine, SDWFoam, +6 more):
//   - 5 timer channels at [this+0x144..0x154] compared against durations at [this+0x158..0x168].
//   - If elapsed <= duration (fcomp / test ah,0x41 / je): elapsed += dt.
//   - Else: elapsed = FLT_MAX (0x7f7fffff) to latch expired.
inline constexpr std::size_t kEquipmentTimerChannelCount = 5u;

inline bool stepEquipmentTimerChannel(float& elapsed, float duration, float dt) noexcept {
    if (elapsed <= duration) {
        elapsed += dt;
        return true;
    }
    elapsed = std::numeric_limits<float>::max();
    return false;
}

inline std::uint32_t stepEquipmentTimers(float (&elapsed)[kEquipmentTimerChannelCount],
                                         const float (&durations)[kEquipmentTimerChannelCount],
                                         float dt) noexcept {
    std::uint32_t activeMask = 0u;
    for (std::size_t i = 0u; i < kEquipmentTimerChannelCount; ++i) {
        if (stepEquipmentTimerChannel(elapsed[i], durations[i], dt)) {
            activeMask |= (1u << i);
        }
    }
    return activeMask;
}

// PrimalPrey.exe shared equipment/weapon vtable[2] (0x00461156..0x004612EE):
//   - "maxammo?" (0x00461197..0x00461214): if [this+0x174] == 1 (discrete/solidbar mode)
//     returns [this+0x16c] (max ammo); otherwise (charge/bar mode) returns 10 (0x0A @ 0x004611EF),
//     matching vtable[6] * 10.0f.
//   - "solidbar?" (0x00461219..0x0046125D): returns [this+0x174].
//   - "numclips?" (0x00461262..0x004612A6): returns [this+0x180].
//   - "cliptype?" (0x004612AB..0x004612EE): returns [this+0x184].
inline constexpr std::int32_t kEquipmentChargeBarMaxAmmo = 10;

inline std::int32_t getEquipmentMaxAmmoDisplay(std::int32_t mode,
                                               std::int32_t maxAmmo) noexcept {
    return (mode == kEquipmentModeDiscrete) ? maxAmmo : kEquipmentChargeBarMaxAmmo;
}

struct BaseEquipmentState {
    std::int32_t maxAmmo = 0;   // [this+0x16c]
    std::int32_t solidBar = 0;  // [this+0x174] (1 = discrete/solidbar mode)
    std::int32_t numClips = 0;  // [this+0x180]
    std::int32_t clipType = 0;  // [this+0x184]
};

struct BaseEquipmentQueryResult {
    bool handled = false;
    std::int32_t value = 0;
};

inline BaseEquipmentQueryResult queryBaseEquipmentCommand(const BaseEquipmentState& state,
                                                          std::string_view cmd) noexcept {
    BaseEquipmentQueryResult out{};
    if (cmd == "maxammo?") {
        out.handled = true;
        out.value = getEquipmentMaxAmmoDisplay(state.solidBar, state.maxAmmo);
        return out;
    }
    if (cmd == "solidbar?") {
        out.handled = true;
        out.value = state.solidBar;
        return out;
    }
    if (cmd == "numclips?") {
        out.handled = true;
        out.value = state.numClips;
        return out;
    }
    if (cmd == "cliptype?") {
        out.handled = true;
        out.value = state.clipType;
        return out;
    }
    return out;
}

// PrimalPrey.exe shared equipment/weapon vtable[13] (0x00461E14..0x00461EF3; primary fire gate):
//   - Both modes require [this+0x144] >= [this+0x13c] (fire timer elapsed >= fire interval).
//   - Discrete mode ([this+0x174] == 1): requires [this+0x170] > 0 (ammoCount > 0).
//   - Charge/bar mode ([this+0x174] != 1): requires [this+0x138] >= [this+0x12c] (charge >= cost).
inline bool canEquipmentFirePrimary(std::int32_t mode,
                                    float fireElapsed,
                                    float fireInterval,
                                    std::int32_t ammoCount,
                                    float chargeValue,
                                    float chargeCost) noexcept {
    if (!std::isfinite(fireElapsed) || !std::isfinite(fireInterval) ||
        fireElapsed < fireInterval) {
        return false;
    }
    if (mode == kEquipmentModeDiscrete) {
        return ammoCount > 0;
    }
    return std::isfinite(chargeValue) && std::isfinite(chargeCost) && chargeValue >= chargeCost;
}

// PrimalPrey.exe shared equipment/weapon flags ([this+0x188]) & actor state ([this+0x80], int16):
//   - vtable[19] (0x00462A79..0x00462AC9): clears bit 1 (&= ~2), returns 1 if ammo >= maxAmmo,
//     else clears [this+0x160] = 0 and returns 0.
//   - Scoped vtable[2] (SDWRail 0x00463F1B, SDWRifle 0x004650E8, SDWTranqR 0x00466D2B):
//     forces [this+0x1a0] = 0 (unzoomed) when [this+0x80] == 3 or [this+0x80] == 4.
//   - SDWShrink::vtable[4] (0x00465AA7..0x00465AFA): shrink_arc->visible ([+0x14]) is 1 iff
//     [this+0x80] == 2 && ([this+0x188] & 1) != 0.
inline constexpr std::uint32_t kEquipmentFlagPrimaryActive = 1u;
inline constexpr std::uint32_t kEquipmentFlagSecondaryMask = 2u;
inline constexpr std::int16_t kEquipmentStateActive = 2;
inline constexpr std::int16_t kEquipmentStateAutoUnzoomA = 3;
inline constexpr std::int16_t kEquipmentStateAutoUnzoomB = 4;

inline bool releaseEquipmentReloadCheck(std::uint32_t& flags,
                                        std::int32_t ammoCount,
                                        std::int32_t maxAmmo,
                                        float& timer160) noexcept {
    flags &= ~kEquipmentFlagSecondaryMask;
    if (ammoCount >= maxAmmo) {
        return true;
    }
    timer160 = 0.0f;
    return false;
}

inline bool updateScopedWeaponZoomState(std::int16_t actorState, bool& zoomed) noexcept {
    if (actorState == kEquipmentStateAutoUnzoomA || actorState == kEquipmentStateAutoUnzoomB) {
        zoomed = false;
        return true;
    }
    return false;
}

inline bool isShrinkArcVisible(std::int16_t actorState, std::uint32_t flags) noexcept {
    return (actorState == kEquipmentStateActive) &&
           ((flags & kEquipmentFlagPrimaryActive) != 0u);
}

// PrimalPrey.exe SDWTranqR::vtable[1] (0x004668EA, vt=0x005C24A0):
//   mov dword ptr [ecx + 0x3c], 0xc0800000  (-4.0f)
inline constexpr float kTranqRifleInitOffset3C = -4.0f;

// PrimalPrey.exe scoped weapon vtable[2] command dispatch:
//   - SDWRail::vtable[2]   (0x00463E2B, vt=0x005C2254)
//   - SDWRifle::vtable[2]  (0x00465025, vt=0x005C22A8)
//   - SDWTranqR::vtable[2] (0x00466C68, vt=0x005C24A0)
// Query order matches the original binary:
//   1. "zoomfov" -> returns [this+0x19c] (before auto-unzoom)
//   2. "zoomed"  -> returns [this+0x1a0] (before auto-unzoom)
//   3. (SDWRail only, 0x00463EEE..0x00463F1B) "use" -> invokes SDWRail::canFire()
//      (0x0046410B) and if true invokes SDWRail::fire() (0x00463950, allocates
//      0x1c4-byte SRailTrail via 0x464190 [vt=0x005C21C8, "RailTrailTempActor",
//      "ModelFiles"/"Weapons"/"rail_trail", anim "Normal" speed 1.0f,
//      [+0x1ac]=GetTickCount(), [+0x1b0]=-1, preloads 11 "RailTrail-rail_trail0000..0010--24-0"
//      textures] at player pos + eyeHeight(0), registers via 0x413875(proj, 1, -1)),
//      then falls through to auto-unzoom
//   4. Auto-unzoom: if [this+0x80] == 3 or 4, forces [this+0x1a0] = 0
//   5. "loadscope" -> sets [this+0x198] = 1, returns 1
//   6. "usescope"  -> returns 0 immediately if [this+0x198] == 0; else toggles
//                     [this+0x1a0] (1 -> 0, otherwise -> 1) and falls through to
//                     base equipment vtable[2] (0x461156)
//                     (0x00463F9B..0x0046403F, 0x00465168..0x0046520C, 0x00466DAB..0x00466E4F)
struct RailFireGateState {
    std::int32_t fireMode = 0;       // [this+0x174] (== 1 bypasses [0x138]/[0x12c] check; 0=energy, 1=magazine)
    float cooldownElapsed = 0.0f;    // [this+0x144]
    float fireInterval = 0.0f;       // [this+0x13c]
    float secondaryValue = 0.0f;     // [this+0x138] (initial charge ratio 1.0f on energy weapons)
    float secondaryThreshold = 0.0f; // [this+0x12c] (min charge threshold per shot on energy weapons)
};

// PrimalPrey.exe SDWRail::canFire() (0x0046410B..0x00464183):
//   if [this+0x174] == 1: return !([this+0x144] < [this+0x13c])
//   else:                 return !([this+0x144] < [this+0x13c]) && !([this+0x138] < [this+0x12c])
inline bool canFireRailgun(const RailFireGateState& gate) noexcept {
    if (gate.cooldownElapsed < gate.fireInterval) {
        return false;
    }
    if (gate.fireMode != 1 && gate.secondaryValue < gate.secondaryThreshold) {
        return false;
    }
    return true;
}

// Per-weapon constructor defaults recovered from original-1.0.0.1.bin SDW* ctors
// (SHA-256 4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278;
// _local_disasm/helium_extra17.txt and _local_disasm/helium_extra18.txt).
// Fields not written in a subclass ctor inherit SDWBase (0x0045E960) or remain 0 here.
struct OriginalWeaponSpec {
    const char* className = "";      // RTTI class name
    const char* internalName = "";   // [this+0x74]
    const char* projectileName = ""; // [this+0xe8]
    const char* fireSound = "";      // [this+0xf0]
    const char* loadSound = "";      // [this+0x10c]
    std::uint32_t ctorVa = 0u;
    std::uint32_t vtableVa = 0u;
    std::int32_t fireMode174 = 0;    // [this+0x174]: 0 = energy-gated, 1 = magazine-gated
    float energyCap128 = 0.0f;       // [this+0x128]
    float minEnergy12c = 0.0f;       // [this+0x12c]
    float energyDrain130 = 0.0f;     // [this+0x130]
    float initEnergy138 = 0.0f;      // [this+0x138]
    float fireInterval13c = 0.0f;    // [this+0x13c] (seconds)
    float reloadDuration140 = 0.0f;  // [this+0x140] (seconds)
    float cockDelay108 = 0.0f;       // [this+0x108] (seconds)
    std::int32_t ammo16c = 0;        // [this+0x16c]
    std::int32_t magSize170 = 0;     // [this+0x170]
    std::int32_t zoomFov19c = 0;     // [this+0x19c] (returned by "zoomfov" query)
    std::int32_t valueA0 = 0;        // [this+0xa0] (semantic unit pending consumer RE)
    std::int32_t spareClips180 = 0;  // [this+0x180] "numclips?": spare clips carried besides the loaded magazine
};

inline constexpr std::array<OriginalWeaponSpec, 10> kOriginalWeaponSpecs = {{
    {"SDWRail",    "railgun",        "RailProj",       "Railgun",          "ws-railgun-powerup", 0x00463B34u, 0x005C2254u, 0, 12.0f, 1.0f,  0.0f,  1.0f, 0.0f,  0.0f,  0.0f,  0,  0,  20, 25000, 0},
    {"SDWRifle",   "Highpowerrifle", "RifleProj",      "high power rifle", "ws-rifle-load",      0x00464A30u, 0x005C22A8u, 1,  0.0f, 0.0f,  0.0f,  0.0f, 0.75f, 0.6f,  0.25f, 5,  5,   5, 12000, 3},
    {"SDWShotg",   "Shotgun",        "ShotgunProj",    "Shotgun",          "ws-shotgun-load",    0x004652D0u, 0x005C22FCu, 1,  0.0f, 0.0f,  0.0f,  0.0f, 0.75f, 0.45f, 0.25f, 7,  7,   0,     0, 4},
    {"SDWShrink",  "ShrinkRay",      "ShrinkProj",     "ShrinkRay",        "",                   0x00465540u, 0x005C2350u, 0, 15.0f, 0.2f,  0.15f, 1.0f, 0.0f,  0.0f,  0.0f,  0,  0,   0, 10000, 0},
    {"SDWSonic",   "sonicgun",       "SonicProj",      "ws-sonic-fire",    "",                   0x00465FE0u, 0x005C23A4u, 0, 18.0f, 0.15f, 0.0f,  1.0f, 0.75f, 0.0f,  0.0f,  0,  0,   0,  2000, 0},
    {"SDWStasis",  "stasisgun",      "StasisProj",     "StasisMine",       "ws-stasis-powerup",  0x00466210u, 0x005C23F8u, 0, 20.0f, 1.0f,  0.0f,  1.0f, 0.5f,  0.0f,  0.0f,  0,  0,   0, 18000, 0},
    {"SDWTranq",   "TrankPistol",    "TrankProj",      "TrankPistol",      "ws-trank-load",      0x00466490u, 0x005C244Cu, 1,  0.0f, 0.0f,  0.0f,  0.0f, 1.5f,  2.5f,  0.0f,  5,  5,   0,     0, 5},
    {"SDWTranqR",  "TrankRifle",     "TrankRifleProj", "TrankRifle",       "ws-trank-load",      0x004666B0u, 0x005C24A0u, 1,  0.0f, 0.0f,  0.0f,  0.0f, 2.0f,  3.0f,  0.0f,  3,  3,  30,  5000, 5},
    {"SDWElectro", "ElectronGun",    "ElectroProj",    "ws-electron-rod",  "",                   0x00462B70u, 0x005C2120u, 0, 10.0f, 0.1f,  0.1f,  1.0f, 0.0f,  0.0f,  0.0f,  0,  0,   0,  3500, 0},
    {"SDWFoam",    "FoamGun",        "FoamProj",       "Foamgun",          "ws-foamgun-load",    0x00463740u, 0x005C2174u, 1,  0.0f, 0.0f,  0.0f,  0.0f, 0.7f,  4.5f,  0.0f, 10, 10,   0, 15000, 0},
}};

inline const OriginalWeaponSpec* findOriginalWeaponSpec(std::string_view key) noexcept {
    for (const auto& spec : kOriginalWeaponSpecs) {
        if (key == spec.className || key == spec.internalName) {
            return &spec;
        }
    }
    return nullptr;
}

inline const OriginalWeaponSpec* findOriginalWeaponSpecByProjectile(std::string_view projectileName) noexcept {
    for (const auto& spec : kOriginalWeaponSpecs) {
        if (detail::hunt::iequalsAscii(projectileName, spec.projectileName)) {
            return &spec;
        }
    }
    return nullptr;
}

struct ScopedWeaponState {
    std::int16_t actorState = 0;   // [this+0x80]
    std::int32_t scopeLoaded = 0;  // [this+0x198]
    std::int32_t zoomFov = 0;      // [this+0x19c]
    std::int32_t zoomed = 0;       // [this+0x1a0]
};

struct ScopedWeaponQueryResult {
    bool handled = false;
    bool autoUnzoomed = false;
    bool fellThroughToBase = false;
    bool invokeRailUse = false;
    std::int32_t value = 0;
};

inline ScopedWeaponQueryResult queryScopedWeaponCommand(ScopedWeaponState& state,
                                                        std::string_view cmd,
                                                        bool isRailgun = false) noexcept {
    ScopedWeaponQueryResult out{};
    if (cmd == "zoomfov") {
        out.handled = true;
        out.value = state.zoomFov;
        return out;
    }
    if (cmd == "zoomed") {
        out.handled = true;
        out.value = state.zoomed;
        return out;
    }
    if (isRailgun && cmd == "use") {
        out.invokeRailUse = true;
    }
    bool zoomedBool = (state.zoomed != 0);
    if (updateScopedWeaponZoomState(state.actorState, zoomedBool)) {
        state.zoomed = 0;
        out.autoUnzoomed = true;
    }
    if (cmd == "loadscope") {
        state.scopeLoaded = 1;
        out.handled = true;
        out.value = 1;
        return out;
    }
    if (cmd == "usescope") {
        if (state.scopeLoaded == 0) {
            out.handled = true;
            out.value = 0;
            return out;
        }
        state.zoomed = (state.zoomed == 1) ? 0 : 1;
        out.handled = true;
        out.fellThroughToBase = true;
        out.value = state.zoomed;
        return out;
    }
    return out;
}

// PrimalPrey.exe Reclaimer vtable[2]/[4] (vt=0x005C447C):
//   - Reclaimer::vtable[2] (0x004B75A0..0x004B7668): player equipment [player+0x268]
//     increments [item+0x16c] by 1, clears first matching active slot in
//     {[item+0x194], [item+0x198], [item+0x19c]}, returns 1.
//   - Reclaimer::vtable[4] (0x004B7670..0x004B76C3): player equipment [player+0x26c]
//     increments [item+0x16c] by 1, clears [item+0x194] = 0, returns 1.
inline constexpr std::size_t kReclaimerMultiSlotCount = 3u;

inline bool reclaimMultiSlotEquipment(std::int32_t& countField16C,
                                      std::array<std::uintptr_t, kReclaimerMultiSlotCount>& activeSlots,
                                      std::uintptr_t reclaimedInstance) noexcept {
    countField16C += 1;
    for (std::uintptr_t& slot : activeSlots) {
        if (slot == reclaimedInstance) {
            slot = 0u;
            break;
        }
    }
    return true;
}

inline bool reclaimSingleSlotEquipment(std::int32_t& countField16C,
                                       std::uintptr_t& activeSlot) noexcept {
    countField16C += 1;
    activeSlot = 0u;
    return true;
}

// PrimalPrey.exe SDEDinoBait::vtable[13] (0x00441A17..0x00441B1B, vt=0x005C1B94) &
// SDEDinoBait::vtable[6] (0x00441EC8):
//   - Actor allocation size = 0x1f8 bytes (0x00441A82), tag = "SDEDinoBait" (0x00441AC6).
//   - When [this+0x16c] > 0, slot index = 3 - [this+0x16c] (0x00441AE0..0x00441AF4),
//     written to [this + slot*4 + 0x194]. Spawn tail continues in 0x00441B00..0x00441D9D
//     (scatter [0, 2.0f], terrain probe Y=1000.0f, yaw [0, 360.0f], scale 1.0f,
//     model "ModelFiles"/"Equipment"/"Bait").
//   - deployDinoBaitSlot mirrors the checked index rule and optionally decrements
//     when requested by the caller.
//   - vtable[6] returns [this+0x16c] directly.
inline constexpr std::uint32_t kDinoBaitActorStructSize = 0x1f8u;
inline constexpr const char* kDinoBaitClassTag = "SDEDinoBait";
// SDEDinoBait::vtable[13] spawn scatter & grounding constants (0x00441B95..0x00441C75):
//   - X/Z random scatter in [0, 2.0f] via 0x42c8e0(0.0, 2.0) (0x40000000 @ 0x00441B95, 0x00441BB0)
//   - Terrain height probe origin Y = 1000.0f (0x447a0000 @ 0x00441C02)
//   - Random yaw in [0, 360.0f] via 0x42c8c0(0.0, 360.0) (0x40768000 @ 0x00441C4B)
//   - Initial actor scale = 1.0f (0x3f800000 @ 0x00441C75)
inline constexpr float kDinoBaitScatterRange = 2.0f;
inline constexpr float kDinoBaitGroundProbeY = 1000.0f;
inline constexpr float kDinoBaitYawMaxDeg = 360.0f;
inline constexpr float kDinoBaitScale = 1.0f;

inline constexpr std::int32_t dinoBaitSlotIndexForRemainingCount(std::int32_t remainingCount) noexcept {
    if (remainingCount <= 0 || remainingCount > static_cast<std::int32_t>(kDinoBaitMaxCount)) {
        return -1;
    }
    return static_cast<std::int32_t>(kDinoBaitMaxCount) - remainingCount;
}

struct DinoBaitDeployResult {
    bool deployed = false;
    std::int32_t slotIndex = -1;
};

inline DinoBaitDeployResult deployDinoBaitSlot(
    std::int32_t& countField16C,
    std::array<std::uintptr_t, kReclaimerMultiSlotCount>& activeSlots,
    std::uintptr_t spawnedInstance,
    bool decrementRemaining = true) noexcept {
    const std::int32_t slot = dinoBaitSlotIndexForRemainingCount(countField16C);
    if (slot < 0) {
        return DinoBaitDeployResult{false, -1};
    }
    activeSlots[static_cast<std::size_t>(slot)] = spawnedInstance;
    if (decrementRemaining) {
        countField16C -= 1;
    }
    return DinoBaitDeployResult{true, slot};
}

// PrimalPrey.exe SDEStasisMine::vtable[13] (0x00442CC4..0x00442E30, vt=0x005C1C78):
//   - When [this+0x16c] == 0: displays "screens.scr:itemuseddialog" for 5000 ms (0x1388)
//     and returns 0.
//   - Otherwise decrements [this+0x16c] by 1, allocates 0x200-byte mine actor (0x00442D79),
//     and stores pointer at [this+0x194] (0x00442DC0).
inline constexpr std::uint32_t kStasisMineActorStructSize = 0x200u;

struct StasisMineDeployResult {
    bool deployed = false;
    bool showItemUsedDialog = false;
    const char* messageKey = nullptr;
    std::uint32_t messageDurationMs = 0u;
};

inline StasisMineDeployResult deployStasisMineSlot(std::int32_t& countField16C,
                                                   std::uintptr_t& activeSlot,
                                                   std::uintptr_t spawnedInstance) noexcept {
    if (countField16C <= 0) {
        return StasisMineDeployResult{false,
                                      countField16C == 0,
                                      kStasisMineEmptyMessageKey,
                                      kStasisMineEmptyMessageDurationMs};
    }
    countField16C -= 1;
    activeSlot = spawnedInstance;
    return StasisMineDeployResult{true, false, nullptr, 0u};
}

// PrimalPrey.exe SDWShrink::vtable[15] (0x00465B1F..0x00465C7E, vt=0x005C2350) &
// SDWShrink::vtable[16] (0x00465E87..0x00465EE2):
//   - vtable[15] allocates 0x1f0-byte projectile (0x00465B59), copies owner [this+0x84]
//     to [proj+0x1b4] (0x00465BB5..0x00465BC1), and loads model under "ModelFiles".
//   - vtable[16] stops sound [this+0xf8], stops animation iff 0x518750 returns 1,
//     then calls base release (0x43bf80).
inline constexpr std::uint32_t kShrinkProjectileStructSize = 0x1f0u;
inline constexpr const char* kShrinkProjectileModelSection = "ModelFiles";

struct ShrinkReleaseActions {
    bool stopSoundF8 = true;
    bool stopAnim = false;
    bool callBaseRelease = true;
};

inline constexpr ShrinkReleaseActions planShrinkWeaponRelease(bool animIsPlaying) noexcept {
    return ShrinkReleaseActions{true, animIsPlaying, true};
}

// PrimalPrey.exe SDECrosshair::vtable[4] (0x0044010A..0x0044021F, vt=0x005C1B30):
//   - Base bar frame indices {0, 1, 2}; shifted by +3 to {3, 4, 5} when [this+0xb8] == 1.
//   - Applies "bar_right_10" frame in order: default frameB, override with frameC if
//     [this+0xbc] <= 0, override with frameA if [this+0xa4] > 0.
inline constexpr std::int16_t kCrosshairBarStyleAltOffset = 3;
inline constexpr const char* kCrosshairBarRight10Key = "bar_right_10";
inline constexpr const char* kCrosshairBarRight20Key = "bar_right_20";

struct CrosshairBarFrames {
    std::int16_t frameA = 0;
    std::int16_t frameB = 1;
    std::int16_t frameC = 2;
    std::int16_t selectedFrame = 1;
};

inline constexpr CrosshairBarFrames selectCrosshairBarFrames(std::int32_t styleFlagB8,
                                                             std::int32_t valueA4,
                                                             std::int32_t valueBC) noexcept {
    const std::int16_t offset = (styleFlagB8 == 1) ? kCrosshairBarStyleAltOffset : 0;
    const std::int16_t frameA = static_cast<std::int16_t>(0 + offset);
    const std::int16_t frameB = static_cast<std::int16_t>(1 + offset);
    const std::int16_t frameC = static_cast<std::int16_t>(2 + offset);
    std::int16_t selected = frameB;
    if (valueBC <= 0) {
        selected = frameC;
    }
    if (valueA4 > 0) {
        selected = frameA;
    }
    return CrosshairBarFrames{frameA, frameB, frameC, selected};
}

// Lightweight deployable equipment inventory backing SDEDinoBait (vt=0x005C1B94),
// SDEStasisMine (vt=0x005C1C78), and Reclaimer vtable[2]/[4] (vt=0x005C447C).
struct DeployableEquipmentState {
    std::int32_t dinoBaitCount = static_cast<std::int32_t>(kDinoBaitMaxCount); // [bait+0x16c]
    std::array<std::uintptr_t, kReclaimerMultiSlotCount> dinoBaitSlots{};      // [bait+0x194..0x19c]
    std::int32_t stasisMineCount = 1;                                          // [mine+0x16c]
    std::uintptr_t stasisMineSlot = 0u;                                        // [mine+0x194]

    DinoBaitDeployResult deployDinoBait(std::uintptr_t spawnedInstance,
                                        bool decrementRemaining = true) noexcept {
        return deployDinoBaitSlot(dinoBaitCount, dinoBaitSlots, spawnedInstance, decrementRemaining);
    }

    bool reclaimDinoBait(std::uintptr_t reclaimedInstance) noexcept {
        return reclaimMultiSlotEquipment(dinoBaitCount, dinoBaitSlots, reclaimedInstance);
    }

    StasisMineDeployResult deployStasisMine(std::uintptr_t spawnedInstance) noexcept {
        return deployStasisMineSlot(stasisMineCount, stasisMineSlot, spawnedInstance);
    }

    bool reclaimStasisMine() noexcept {
        return reclaimSingleSlotEquipment(stasisMineCount, stasisMineSlot);
    }
};

struct FieldRailTrailStepResult {
    bool frameChanged = false;
    bool expired = false;
    int currentFrame = 0;
    const char* textureName = kRailTrailTextureNames[0];
};

// Clean-room runtime state for SRailTrail::vtable[24] (0x00464520, vt=0x005C21C8).
struct FieldRailTrailState {
    std::uint32_t elapsedMs = 0u;
    int currentFrame = 0;
    bool expired = false;

    const char* currentTextureName() const noexcept {
        return expired ? nullptr : railTrailFrameTextureName(currentFrame);
    }

    FieldRailTrailStepResult advanceMs(std::uint32_t deltaMs) noexcept {
        FieldRailTrailStepResult out{};
        if (expired) {
            out.expired = true;
            out.currentFrame = -1;
            out.textureName = nullptr;
            return out;
        }
        const std::uint32_t maxMs = kRailTrailFrameDurationMs * kRailTrailFrameCount;
        if (deltaMs >= maxMs - elapsedMs) {
            elapsedMs = maxMs;
        } else {
            elapsedMs += deltaMs;
        }
        const int nextFrame = railTrailFrameForElapsedMs(elapsedMs);
        if (nextFrame < 0) {
            expired = true;
            currentFrame = -1;
            out.expired = true;
            out.frameChanged = true;
            out.currentFrame = -1;
            out.textureName = nullptr;
            return out;
        }
        if (nextFrame != currentFrame) {
            currentFrame = nextFrame;
            out.frameChanged = true;
        }
        out.currentFrame = currentFrame;
        out.textureName = railTrailFrameTextureName(currentFrame);
        return out;
    }

    FieldRailTrailStepResult advanceSeconds(float dtSeconds) noexcept {
        if (!(dtSeconds > 0.0f) || !std::isfinite(dtSeconds)) {
            return FieldRailTrailStepResult{false, expired, currentFrame, currentTextureName()};
        }
        const double maxMs = static_cast<double>(kRailTrailFrameDurationMs * kRailTrailFrameCount);
        const double ms = static_cast<double>(dtSeconds) * 1000.0;
        const double clampedMs = (ms >= maxMs) ? maxMs : ms;
        return advanceMs(static_cast<std::uint32_t>(std::llround(clampedMs)));
    }
};

inline constexpr bool isCrosshairVisible(std::uint32_t flags) noexcept {
    return (flags & 1u) != 0u;
}

inline constexpr bool canWeaponKeepZoom(std::int16_t weaponState) noexcept {
    return weaponState != kWeaponStateZoomBlocked3 && weaponState != kWeaponStateZoomBlocked4;
}

inline constexpr bool shouldShowShrinkBeam(std::int16_t weaponState,
                                           std::uint32_t weaponFlags) noexcept {
    return weaponState == kWeaponStateActive && (weaponFlags & 1u) != 0u;
}

inline constexpr const char* weaponLoopSoundName(std::uint8_t gunKind) noexcept {
    if (gunKind == kWeaponGunKindRailGun) return kRailgunLoopSoundName;
    if (gunKind == kWeaponGunKindShrinkRay) return kShrinkRayLoopSoundName;
    return nullptr;
}

inline constexpr bool shouldShowWeaponViewmodel(bool binocActive, bool scopeActive) noexcept {
    return !binocActive && !scopeActive;
}

inline constexpr bool shouldShowItemUsedDialog(std::int32_t remainingCount) noexcept {
    return remainingCount == 0;
}

// SDWStasis::vtable[1] (0x004663D6, vt=0x005C23F8): sets [([this+0x18c])+0x88] = 1
// only when base init (0x45f1f0) succeeds.
inline constexpr bool shouldEnableStasisOwnerFlag(bool baseInitSucceeded) noexcept {
    return baseInitSucceeded;
}

struct FieldCrosshairState {
    float rangeMeters = kCrosshairDefaultRange;
    float rangeUpdateCooldownSeconds = 0.0f;
    bool binocActive = false;
    bool scopeActive = false;
    std::uint32_t flags = 1u;
    std::int32_t barStyleFlagB8 = 0; // SDECrosshair::vtable[4] [this+0xb8]
    std::int32_t barValueA4 = 0;     // SDECrosshair::vtable[4] [this+0xa4]
    std::int32_t barValueBC = 0;     // SDECrosshair::vtable[4] [this+0xbc]

    bool showWeaponViewmodel() const noexcept {
        return shouldShowWeaponViewmodel(binocActive, scopeActive);
    }

    bool visible() const noexcept {
        return isCrosshairVisible(flags);
    }

    CrosshairBarFrames barFrames() const noexcept {
        return selectCrosshairBarFrames(barStyleFlagB8, barValueA4, barValueBC);
    }
};

inline bool shouldUpdateCrosshairRange(FieldCrosshairState& crosshair, float dtSeconds) noexcept {
    const float safeDt = (std::isfinite(dtSeconds) && dtSeconds > 0.0f) ? dtSeconds : 0.0f;
    if (crosshair.rangeUpdateCooldownSeconds > safeDt) {
        crosshair.rangeUpdateCooldownSeconds -= safeDt;
        return false;
    }
    crosshair.rangeUpdateCooldownSeconds =
        static_cast<float>(kCrosshairRangeUpdateIntervalMs) * 0.001f;
    return true;
}

// PLACEHOLDER: pending PrimalPrey.exe parity — shell weapon tuning defaults (fire rate, mag/reserve, reload, aim/zoom, range, damage).
struct FieldWeaponConfig {
    WeaponFireMode fireMode = WeaponFireMode::SemiAuto;
    float fireIntervalSeconds = 0.5f;      // Minimum interval between shots (>= 0)
    std::uint32_t magazineCapacity = 5u;   // Maximum rounds held in magazine
    std::uint32_t initialReserveAmmo = 20u;// Starting reserve ammo for makeFieldWeaponState
    bool infiniteReserve = false;          // If true, reload refills magazine without draining reserve
    float reloadDurationSeconds = 1.5f;    // Reload duration (>= 0; 0 = instant reload)
    bool autoReloadOnEmpty = false;        // Starts reload on empty fire attempt if reserve allows
    float aimTransitionSeconds = 0.15f;    // Blend duration between hip (0) and aimed (1); 0 = instant
    float aimZoomMin = 2.0f;               // Minimum magnification while aimed (>= 1)
    float aimZoomMax = 2.0f;               // Maximum magnification while aimed (>= aimZoomMin)
    float aimZoomStep = 1.0f;              // Magnification delta per zoomDelta unit (>= 0)
    bool toggleAim = false;                // False = hold-to-aim, true = rising-edge toggle
    bool allowAimWhileReloading = false;   // False = active reload suppresses aim and clears latch
    float maxRange = 120.0f;               // ShotQuery::maxDistance (>= 0)
    float sweepDurationSeconds = 0.0f;     // ShotQuery::sweepDurationSeconds (>= 0; 0 = hitscan)
    ShotPayload payload{ShotEffectMode::Damage, 25.0f, 0.0f, false};
    // Projectile simulation stats from Projectiles.sss (0/1 defaults when unbound).
    float spreadAngleDeg = 0.0f;           // SpreadAngle (degrees; >= 0)
    std::uint32_t spreadShots = 1u;        // SpreadShots (pellets/waves per pull; >= 1)
    float projectileVelocity = 0.0f;       // Velocity (m/s; >= 0, 0 = unspecified/shell)
    float projectileDeceleration = 0.0f;   // Deceleration (m/s/s; >= 0)
    float projectileDropAcceleration = 0.0f; // DropAcceleration (m/s/s; >= 0)
    float projectileDrift = 0.0f;          // Drift (wind acceleration multiplier; >= 0)
    float projectileLifeSpan = 0.0f;       // LifeSpan (s; 0 = unspecified/shell, e.g. 15.0 base, 1.0 SonicProj)
    float projectileEnergyOfVelocity = 0.0f; // EnergyOfVelocity (foot-pounds factor; >= 0)
    bool projectileIsSonic = false;        // IsSonic flag (1 for SonicVisible)
    bool projectileIsRailgun = false;      // IsRailgun flag (1 for RailProj)
    bool projectileFloating = false;       // Floating flag (1 for SonicProj/SonicVisible/StasisProj)
    bool projectileCanCollide = true;      // CanCollide flag (0 for SonicVisible)
    std::uint8_t gunKind = 0u;             // Matches pp::WildlifeGunKind (0=None, 1=AnyGun..11=RailGun)
    std::int32_t equipmentMode = kEquipmentModeDiscrete; // [this+0x174]: 1=discrete ammo, !=1=charge/bar
    float chargeSeconds = 0.f; // +128, seconds to refill one full charge
    float chargeDrainPerSecond = 0.f; // +130, while primary beam is active
    float beamPulseSeconds = 0.f; // +17c, enabled by +178
    float chargeCost = 0.0f;               // [this+0x12c]: required chargeValue per shot in charge/bar mode
    // Projectiles.sss zone damage ranges (DmgHead* = head/vital, DmgKZ* = kill zone, DmgNonKZ* = non-kill zone).
    bool hasZoneDamage = false;
    float dmgHeadMin = 0.0f;
    float dmgHeadMax = 0.0f;
    float dmgKzMin = 0.0f;
    float dmgKzMax = 0.0f;
    float dmgNonKzMin = 0.0f;
    float dmgNonKzMax = 0.0f;
    bool reloadConsumesFullClip = false;   // Clip-fed weapons: a reload loads a whole spare clip.
    bool diagnosticShotLog = false;        // Emit per-shot hit/zone/damage/HP diagnostics.
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell initial weapon runtime state defaults.
struct FieldWeaponState {
    std::uint32_t ammoInMagazine = 5u;
    std::uint32_t reserveAmmo = 20u;
    float cooldownRemainingSeconds = 0.0f;
    bool reloading = false;
    float reloadRemainingSeconds = 0.0f;
    bool aiming = false;                   // Effective aim state after toggle & reload rules
    bool aimLatched = false;               // Latched toggle-aim state (when config.toggleAim)
    float aimBlend = 0.0f;                 // Normalized aim blend in [0, 1]
    float aimZoomTarget = 2.0f;            // Selected magnification while aimed in [aimZoomMin, aimZoomMax]
    float effectiveZoom = 1.0f;            // Current magnification: 1 + (aimZoomTarget - 1) * aimBlend
    bool prevFireHeld = false;
    bool prevAimHeld = false;
    bool prevReloadHeld = false;
    std::uint64_t shotsFired = 0u;
    std::int16_t exeWeaponState = kWeaponStateActive; // PrimalPrey.exe [this+0x80]: 3/4 clear zoom
    std::uint32_t exeWeaponFlags = 0u;                // PrimalPrey.exe [this+0x188]: bit 0 = active beam/loop
    bool beamActive = false;
    float chargeValue = 1.0f;                         // [this+0x138]: charge/bar value (scaled by 10 for display)
    float reloadCheckTimer160 = 0.0f;                 // [this+0x160]: cleared by vtable[19] when ammo < maxAmmo
    bool useEquipmentTimers = false;                  // When true, steps vtable[4] 5-channel timers in stepCore
    float equipmentTimers[kEquipmentTimerChannelCount] = {};         // [this+0x144..0x154]
    float equipmentTimerDurations[kEquipmentTimerChannelCount] = {}; // [this+0x158..0x168]
};

struct FieldWeaponInput {
    bool fireHeld = false;
    bool aimHeld = false;
    bool reloadHeld = false;
    float zoomDelta = 0.0f;                // Signed zoom notches (+ zooms in, - zooms out) while aimed
    bool focused = true;                   // False clears held edge memory/latches and drops aim
};

struct FieldWeaponRay {
    Point origin{0.0f, 0.0f, 0.0f};
    Point direction{0.0f, 0.0f, 1.0f};
    ActorId ownerId = kInvalidActorId;
    bool hasWorldOcclusion = false;
    float worldOcclusionDistance = 0.0f;
    Point worldOcclusionNormal{0.0f, 0.0f, 0.0f};
};

struct FieldWeaponStepResult {
    bool firePressed = false;
    bool fireReleased = false;
    bool aimPressed = false;
    bool aimReleased = false;
    bool reloadPressed = false;
    bool fired = false;
    bool dryFired = false;
    bool reloadStarted = false;
    bool reloadCompleted = false;
    std::uint32_t ammoLoaded = 0u;
    FieldWeaponBlockReason blockReason = FieldWeaponBlockReason::None;
    bool aiming = false;
    float aimBlend = 0.0f;
    float effectiveZoom = 1.0f;
    bool shotResolved = false;
    bool showShrinkBeam = false;       // SDWShrink::vtable[4] (0x00465AA7..0x00465AFA) beam visibility
    bool loopSoundActive = false;      // SDWRail::vtable[17]/[18] (0x00464086/0x004640C8) loop state
    const char* loopSoundName = nullptr; // "ws-railgun-loop" (RailGun) or "ws-shrinkray-hum-loop" (ShrinkRay)
    std::int32_t displayCount = 0;     // vtable[6] (0x0045F194) HUD ammo/charge count
    std::int32_t maxAmmoDisplay = 0;   // vtable[2] (0x00461156..0x00461214) HUD max ammo/charge
    std::uint32_t equipmentTimerActiveMask = 0u; // vtable[4] (0x0045FF5E..0x00460115) active channel bitmask
    bool reloadCheckFullOnRelease = false;       // vtable[19] (0x00462A79..0x00462AC9) result on fireReleased
    bool autoUnzoomed = false;                   // scoped vtable[2] forced unzoom due to state 3/4
    ShotResolution shot{};
    // Populated only when config.spreadShots > 1 and a shot resolves (one entry per pellet/wave).
    std::vector<ShotResolution> pelletShots{};
};

namespace detail {
namespace field_weapon {

inline constexpr double kPi = 3.14159265358979323846;

inline bool isValidFireMode(WeaponFireMode mode) noexcept {
    return mode == WeaponFireMode::SemiAuto || mode == WeaponFireMode::FullAuto;
}

inline double sanitizeFiniteD(float value) noexcept {
    const double d = static_cast<double>(value);
    return std::isfinite(d) ? d : 0.0;
}

inline float computeEffectiveZoomF(float aimZoomTarget, float aimBlend) noexcept {
    const double z = detail::shot_trace::clampD(
        sanitizeFiniteD(aimZoomTarget), 1.0, static_cast<double>((std::numeric_limits<float>::max)()));
    const double b = detail::shot_trace::clampD(sanitizeFiniteD(aimBlend), 0.0, 1.0);
    if (b <= 0.0) {
        return 1.0f;
    }
    if (b >= 1.0) {
        return detail::shot_trace::safeNarrowF(z);
    }
    return detail::shot_trace::safeNarrowF(1.0 + (z - 1.0) * b);
}

inline std::uint32_t completeReload(FieldWeaponState& state,
                                    const FieldWeaponConfig& config) noexcept {
    state.reloading = false;
    state.reloadRemainingSeconds = 0.0f;
    if (state.ammoInMagazine >= config.magazineCapacity) {
        return 0u;
    }
    const std::uint32_t needed = config.magazineCapacity - state.ammoInMagazine;
    if (config.infiniteReserve) {
        state.ammoInMagazine = config.magazineCapacity;
        return needed;
    }
    if (config.reloadConsumesFullClip) {
        // Original clip-fed weapons: reloading consumes one spare clip (magazine-size rounds);
        // a partial last clip still loads whatever rounds remain.
        if (state.reserveAmmo == 0u) {
            return 0u;
        }
        const std::uint32_t clip = std::min(config.magazineCapacity, state.reserveAmmo);
        state.reserveAmmo -= clip;
        state.ammoInMagazine = std::min(config.magazineCapacity, state.ammoInMagazine + clip);
        return clip;
    }
    const std::uint32_t loaded = needed < state.reserveAmmo ? needed : state.reserveAmmo;
    state.ammoInMagazine += loaded;
    state.reserveAmmo -= loaded;
    return loaded;
}

inline void beginReload(FieldWeaponState& state,
                        const FieldWeaponConfig& config,
                        FieldWeaponStepResult& out) noexcept {
    out.reloadStarted = true;
    if (config.reloadDurationSeconds <= 0.0f) {
        out.ammoLoaded = completeReload(state, config);
        out.reloadCompleted = true;
        return;
    }
    state.reloading = true;
    state.reloadRemainingSeconds = config.reloadDurationSeconds;
    if (!config.allowAimWhileReloading) {
        state.aimLatched = false;
    }
}

} // namespace field_weapon
} // namespace detail

inline ShotPayload makeDamageShotPayload(float healthDamage, bool wakeOnDamage = false) noexcept {
    return ShotPayload{ShotEffectMode::Damage, healthDamage, 0.0f, wakeOnDamage};
}

inline ShotPayload makeSleepShotPayload(float sleepDose) noexcept {
    return ShotPayload{ShotEffectMode::Sleep, 0.0f, sleepDose, false};
}

inline ShotPayload makeCombinedShotPayload(float healthDamage,
                                           float sleepDose,
                                           bool wakeOnDamage = false) noexcept {
    return ShotPayload{ShotEffectMode::Combined, healthDamage, sleepDose, wakeOnDamage};
}

inline ShotPayload makeStunShotPayload(float stunDose) noexcept {
    ShotPayload p{};
    p.mode = ShotEffectMode::Stun;
    p.stunDose = stunDose;
    return p;
}

inline ShotPayload makeFoamShotPayload(float foamDose) noexcept {
    ShotPayload p{};
    p.mode = ShotEffectMode::Foam;
    p.foamDose = foamDose;
    return p;
}

inline ShotPayload makeShrinkShotPayload(float shrinkDose) noexcept {
    ShotPayload p{};
    p.mode = ShotEffectMode::Shrink;
    p.shrinkDose = shrinkDose;
    return p;
}

// Maps all 5 Projectiles.sss DmgType values to ShotEffectMode.
inline std::optional<ShotEffectMode> shotEffectModeFromProjectileDamageType(
    ProjectileDamageType type) noexcept {
    switch (type) {
        case ProjectileDamageType::Wound: return ShotEffectMode::Damage;
        case ProjectileDamageType::Tranquilize: return ShotEffectMode::Sleep;
        case ProjectileDamageType::Stun: return ShotEffectMode::Stun;
        case ProjectileDamageType::Foam: return ShotEffectMode::Foam;
        case ProjectileDamageType::Shrink: return ShotEffectMode::Shrink;
        default: return std::nullopt;
    }
}

// Builds a ShotPayload from a ProjectileSpec's DmgHeadMin..DmgHeadMax range and DmgType.
// Uses roll01 in [0, 1] (default 0.5 midpoint when no RNG roll is supplied).
// Returns false for unknown DmgType values or invalid/zero damage ranges.
inline bool makeShotPayloadFromProjectile(const ProjectileSpec& spec,
                                          ShotPayload& outPayload,
                                          float roll01 = 0.5f) noexcept {
    const auto mode = shotEffectModeFromProjectileDamageType(spec.dmgType);
    if (!mode.has_value()) {
        return false;
    }
    const double lo = spec.dmgHead.min;
    const double hi = spec.dmgHead.max;
    if (!std::isfinite(lo) || !std::isfinite(hi) || lo < 0.0 || hi < lo || hi <= 0.0) {
        return false;
    }
    const double rawU = static_cast<double>(roll01);
    const double u = std::isfinite(rawU) ? detail::shot_trace::clampD(rawU, 0.0, 1.0) : 0.5;
    const float amount = detail::shot_trace::safeNarrowF(lo + (hi - lo) * u);
    switch (*mode) {
        case ShotEffectMode::Sleep: outPayload = makeSleepShotPayload(amount); break;
        case ShotEffectMode::Stun: outPayload = makeStunShotPayload(amount); break;
        case ShotEffectMode::Foam: outPayload = makeFoamShotPayload(amount); break;
        case ShotEffectMode::Shrink: outPayload = makeShrinkShotPayload(amount); break;
        default: outPayload = makeDamageShotPayload(amount, false); break;
    }
    return true;
}

// Applies Projectiles.sss simulation payload, spread, and ballistic parameters to FieldWeaponConfig.
// Leaves maxRange, sweepDurationSeconds, fire rate, magazine/reload, and zoom untouched
// (ActorSpan in Projectiles.sss is post-hit persistence time, not range; weapon cadence is pending exe parity).
// Returns false (leaving config unchanged) if spec has an unsupported DmgType or invalid DmgHead range.
// Maps a Projectiles.sss objectName to its Dinosaurs.sss Fear*/Anger* weapon slot (matches pp::WildlifeGunKind).
inline std::uint8_t fieldGunKindFromProjectileId(std::string_view projName) noexcept {
    if (detail::hunt::iequalsAscii(projName, "TrankProj") ||
        detail::hunt::iequalsAscii(projName, "TranqProj")) return 2u;       // TranqPistol
    if (detail::hunt::iequalsAscii(projName, "ShotgunProj")) return 3u;     // Shotgun
    if (detail::hunt::iequalsAscii(projName, "SonicProj") ||
        detail::hunt::iequalsAscii(projName, "SonicVisible") ||
        detail::hunt::iequalsAscii(projName, "SonicWave")) return 4u;       // SonicGun
    if (detail::hunt::iequalsAscii(projName, "ElectroProj") ||
        detail::hunt::iequalsAscii(projName, "ElectronProj") ||
        detail::hunt::iequalsAscii(projName, "ElectronRod")) return 5u;     // ElectronRod
    if (detail::hunt::iequalsAscii(projName, "TrankRifleProj") ||
        detail::hunt::iequalsAscii(projName, "TranqRifleProj")) return 6u;  // TranqRifle
    if (detail::hunt::iequalsAscii(projName, "ShrinkProj")) return 7u;      // ShrinkRay
    if (detail::hunt::iequalsAscii(projName, "FoamProj")) return 8u;        // FoamGun
    if (detail::hunt::iequalsAscii(projName, "RifleProj")) return 9u;       // Rifle
    if (detail::hunt::iequalsAscii(projName, "StasisProj")) return 10u;     // StasisGun
    if (detail::hunt::iequalsAscii(projName, "RailProj")) return 11u;       // RailGun
    return 1u;                                                              // AnyGun
}

inline bool applyProjectileSpecToWeaponConfig(FieldWeaponConfig& config,
                                              const ProjectileSpec& spec,
                                              float roll01 = 0.5f) noexcept {
    ShotPayload payload{};
    if (!makeShotPayloadFromProjectile(spec, payload, roll01)) {
        return false;
    }
    config.payload = payload;
    {
        auto fin = [](double v) { return std::isfinite(v) && v >= 0.0 ? static_cast<float>(v) : 0.0f; };
        config.dmgHeadMin = fin(spec.dmgHead.min);
        config.dmgHeadMax = fin(spec.dmgHead.max);
        config.dmgKzMin = fin(spec.dmgKz.min);
        config.dmgKzMax = fin(spec.dmgKz.max);
        config.dmgNonKzMin = fin(spec.dmgNonKz.min);
        config.dmgNonKzMax = fin(spec.dmgNonKz.max);
        config.hasZoneDamage = config.dmgHeadMax > 0.0f;
    }
    config.spreadAngleDeg = detail::shot_trace::safeNarrowF(
        (std::isfinite(spec.spreadAngleDeg) && spec.spreadAngleDeg >= 0.0) ? spec.spreadAngleDeg : 0.0);
    config.spreadShots = (spec.spreadShots >= 1) ? static_cast<std::uint32_t>(spec.spreadShots) : 1u;
    config.projectileVelocity = detail::shot_trace::safeNarrowF(
        (std::isfinite(spec.velocity) && spec.velocity >= 0.0) ? spec.velocity : 0.0);
    config.projectileDeceleration = detail::shot_trace::safeNarrowF(
        (std::isfinite(spec.deceleration) && spec.deceleration >= 0.0) ? spec.deceleration : 0.0);
    config.projectileDropAcceleration = detail::shot_trace::safeNarrowF(
        (std::isfinite(spec.dropAcceleration) && spec.dropAcceleration >= 0.0) ? spec.dropAcceleration : 0.0);
    config.projectileDrift = detail::shot_trace::safeNarrowF(
        (std::isfinite(spec.drift) && spec.drift >= 0.0) ? spec.drift : 0.0);
    config.projectileLifeSpan = detail::shot_trace::safeNarrowF(
        (std::isfinite(spec.lifeSpan) && spec.lifeSpan >= 0.0) ? spec.lifeSpan : 0.0);
    config.projectileEnergyOfVelocity = detail::shot_trace::safeNarrowF(
        (std::isfinite(spec.energyOfVelocity) && spec.energyOfVelocity >= 0.0) ? spec.energyOfVelocity : 0.0);
    config.projectileIsSonic = spec.isSonic;
    config.projectileIsRailgun = spec.isRailgun;
    config.projectileFloating = spec.floating;
    config.projectileCanCollide = spec.canCollide;
    config.gunKind = fieldGunKindFromProjectileId(spec.id);
    return true;
}

// Applies verified SDW* constructor defaults (0x00462B70..0x004666B0) onto FieldWeaponConfig.
// Zero intervals are explicit writes. Do not inherit ammo or timing from a previous slot.
inline void applyOriginalWeaponSpecToWeaponConfig(FieldWeaponConfig& config,
                                                  const OriginalWeaponSpec& spec) noexcept {
    config.equipmentMode = spec.fireMode174;
    config.chargeCost = (std::isfinite(spec.minEnergy12c) && spec.minEnergy12c >= 0.0f)
                            ? spec.minEnergy12c
                            : 0.0f;
    config.fireIntervalSeconds = spec.fireInterval13c;
    // Tube-fed / bolt-action weapons (SDWShotg 0.45s/shell x 7 + 0.25s pump = 3.40s;
    // SDWRifle 0.60s/round x 5 + 0.25s bolt = 3.25s) store per-round timing at [+0x140]
    // and pump/bolt cock delay at [+0x108] in PrimalPrey.exe. Magazine weapons (cockDelay108 == 0)
    // store full-magazine reload time directly at [+0x140].
    config.reloadDurationSeconds =
        (spec.cockDelay108 > 0.0f && spec.magSize170 > 1)
            ? (spec.reloadDuration140 * static_cast<float>(spec.magSize170) + spec.cockDelay108)
            : spec.reloadDuration140;
    config.chargeSeconds = spec.energyCap128;
    config.chargeDrainPerSecond = spec.energyDrain130;
    // SDWElectro 0x462D11 and SDWShrink 0x4656A7 set +178=1 and +17C=.2.
    config.beamPulseSeconds = spec.energyDrain130 > 0.f ? 0.2f : 0.f;
    config.infiniteReserve = false;
    config.reloadConsumesFullClip = false;
    config.magazineCapacity = 0;
    config.initialReserveAmmo = 0;
    if (spec.fireMode174 == kEquipmentModeDiscrete && spec.magSize170 > 0) {
        config.magazineCapacity = static_cast<std::uint32_t>(spec.magSize170);
        // Reserve is counted in rounds: spare clips x magazine size (sniper 3x5 = 15).
        config.initialReserveAmmo = static_cast<std::uint32_t>(std::max(0, spec.spareClips180)) *
                                    static_cast<std::uint32_t>(spec.magSize170);
        config.reloadConsumesFullClip = true;
    }
    if (spec.projectileName != nullptr && spec.projectileName[0] != '\0') {
        config.gunKind = fieldGunKindFromProjectileId(spec.projectileName);
    }
}

// Applies verified SDW* constructor initial charge/ammo defaults onto FieldWeaponState.
inline void applyOriginalWeaponSpecToWeaponState(FieldWeaponState& state,
                                                 const OriginalWeaponSpec& spec) noexcept {
    if (spec.fireMode174 == kEquipmentModeDiscrete) {
        if (spec.magSize170 > 0) {
            state.ammoInMagazine = static_cast<std::uint32_t>(spec.magSize170);
        }
    } else if (std::isfinite(spec.initEnergy138) && spec.initEnergy138 >= 0.0f) {
        state.ammoInMagazine = state.reserveAmmo = 0;
        state.chargeValue = spec.initEnergy138;
    }
}

// Validates all numeric and enum configuration invariants (fail-closed gate).
inline bool isValidFieldWeaponConfig(const FieldWeaponConfig& config) noexcept {
    if (!detail::field_weapon::isValidFireMode(config.fireMode)) {
        return false;
    }
    if (!detail::shot_trace::isValidEffectMode(config.payload.mode)) {
        return false;
    }
    const double interval = static_cast<double>(config.fireIntervalSeconds);
    const double reloadDur = static_cast<double>(config.reloadDurationSeconds);
    const double aimDur = static_cast<double>(config.aimTransitionSeconds);
    const double zoomMin = static_cast<double>(config.aimZoomMin);
    const double zoomMax = static_cast<double>(config.aimZoomMax);
    const double zoomStep = static_cast<double>(config.aimZoomStep);
    const double maxRange = static_cast<double>(config.maxRange);
    const double sweepDur = static_cast<double>(config.sweepDurationSeconds);
    const double dmg = static_cast<double>(config.payload.healthDamage);
    const double sleep = static_cast<double>(config.payload.sleepDose);
    const double stun = static_cast<double>(config.payload.stunDose);
    const double foam = static_cast<double>(config.payload.foamDose);
    const double shrink = static_cast<double>(config.payload.shrinkDose);
    const double spreadAngle = static_cast<double>(config.spreadAngleDeg);
    const double vel = static_cast<double>(config.projectileVelocity);
    const double decel = static_cast<double>(config.projectileDeceleration);
    const double drop = static_cast<double>(config.projectileDropAcceleration);
    const double drift = static_cast<double>(config.projectileDrift);
    const double lifeSpan = static_cast<double>(config.projectileLifeSpan);
    const double energyFactor = static_cast<double>(config.projectileEnergyOfVelocity);
    const double chargeCost = static_cast<double>(config.chargeCost);

    return std::isfinite(interval) && interval >= 0.0 &&
           std::isfinite(reloadDur) && reloadDur >= 0.0 &&
           std::isfinite(aimDur) && aimDur >= 0.0 &&
           std::isfinite(zoomMin) && zoomMin >= 1.0 &&
           std::isfinite(zoomMax) && zoomMax >= zoomMin &&
           std::isfinite(zoomStep) && zoomStep >= 0.0 &&
           std::isfinite(maxRange) && maxRange >= 0.0 &&
           std::isfinite(sweepDur) && sweepDur >= 0.0 &&
           std::isfinite(dmg) && dmg >= 0.0 &&
           std::isfinite(sleep) && sleep >= 0.0 &&
           std::isfinite(stun) && stun >= 0.0 &&
           std::isfinite(foam) && foam >= 0.0 &&
           std::isfinite(shrink) && shrink >= 0.0 &&
           std::isfinite(spreadAngle) && spreadAngle >= 0.0 &&
           config.spreadShots >= 1u &&
           std::isfinite(vel) && vel >= 0.0 &&
           std::isfinite(decel) && decel >= 0.0 &&
           std::isfinite(drop) && drop >= 0.0 &&
           std::isfinite(drift) && drift >= 0.0 &&
           std::isfinite(lifeSpan) && lifeSpan >= 0.0 &&
           std::isfinite(energyFactor) && energyFactor >= 0.0 &&
           std::isfinite(config.chargeSeconds) && config.chargeSeconds >= 0.f &&
           std::isfinite(config.chargeDrainPerSecond) && config.chargeDrainPerSecond >= 0.f &&
           std::isfinite(config.beamPulseSeconds) && config.beamPulseSeconds >= 0.f &&
           std::isfinite(chargeCost) && chargeCost >= 0.0;
}

inline std::int32_t fieldWeaponDisplayCount(const FieldWeaponState& state,
                                            const FieldWeaponConfig& config) noexcept {
    return getEquipmentDisplayCount(config.equipmentMode,
                                    static_cast<std::int32_t>(state.ammoInMagazine),
                                    state.chargeValue);
}

inline std::int32_t fieldWeaponMaxAmmoDisplay(const FieldWeaponConfig& config) noexcept {
    return getEquipmentMaxAmmoDisplay(config.equipmentMode,
                                      static_cast<std::int32_t>(config.magazineCapacity));
}

// Sanitizes and enforces invariants on a FieldWeaponState relative to config.
inline void normalizeFieldWeaponState(FieldWeaponState& state,
                                      const FieldWeaponConfig& config) noexcept {
    if (state.ammoInMagazine > config.magazineCapacity) {
        state.ammoInMagazine = config.magazineCapacity;
    }
    state.cooldownRemainingSeconds = detail::shot_trace::safeNarrowF(
        detail::shot_trace::sanitizeNonNegativeD(state.cooldownRemainingSeconds));

    if (state.reloading) {
        state.reloadRemainingSeconds = detail::shot_trace::safeNarrowF(
            detail::shot_trace::sanitizeNonNegativeD(state.reloadRemainingSeconds));
    } else {
        state.reloadRemainingSeconds = 0.0f;
    }

    const double minZ =
        (std::isfinite(static_cast<double>(config.aimZoomMin)) && config.aimZoomMin >= 1.0f)
            ? static_cast<double>(config.aimZoomMin)
            : 1.0;
    const double maxZ =
        (std::isfinite(static_cast<double>(config.aimZoomMax)) &&
         static_cast<double>(config.aimZoomMax) >= minZ)
            ? static_cast<double>(config.aimZoomMax)
            : minZ;

    const double rawTarget = detail::field_weapon::sanitizeFiniteD(state.aimZoomTarget);
    const double clampedTarget =
        detail::shot_trace::clampD(rawTarget >= 1.0 ? rawTarget : minZ, minZ, maxZ);
    state.aimZoomTarget = detail::shot_trace::safeNarrowF(clampedTarget);

    const double clampedBlend = detail::shot_trace::clampD(
        detail::field_weapon::sanitizeFiniteD(state.aimBlend), 0.0, 1.0);
    state.aimBlend = detail::shot_trace::safeNarrowF(clampedBlend);
    state.effectiveZoom =
        detail::field_weapon::computeEffectiveZoomF(state.aimZoomTarget, state.aimBlend);
}

// Creates a fully loaded, ready-to-fire weapon state initialized from config.
inline FieldWeaponState makeFieldWeaponState(const FieldWeaponConfig& config) noexcept {
    FieldWeaponState state{};
    state.ammoInMagazine = config.magazineCapacity;
    state.reserveAmmo = config.initialReserveAmmo;
    state.aimZoomTarget = config.aimZoomMin;
    normalizeFieldWeaponState(state, config);
    return state;
}

// Clears edge-detection memory and toggle-aim latch (e.g. on pause or weapon switch).
inline void resetFieldWeaponInputEdges(FieldWeaponState& state) noexcept {
    state.prevFireHeld = false;
    state.prevAimHeld = false;
    state.prevReloadHeld = false;
    state.aimLatched = false;
}

// Cancels an in-progress reload without modifying ammo counts. Returns true if a reload was active.
inline bool cancelFieldWeaponReload(FieldWeaponState& state) noexcept {
    if (!state.reloading) {
        return false;
    }
    state.reloading = false;
    state.reloadRemainingSeconds = 0.0f;
    return true;
}

// Returns true if the weapon can legally begin a reload right now.
inline bool canStartFieldWeaponReload(const FieldWeaponState& state,
                                      const FieldWeaponConfig& config) noexcept {
    if (config.equipmentMode != kEquipmentModeDiscrete || state.reloading || state.ammoInMagazine >= config.magazineCapacity) {
        return false;
    }
    return config.infiniteReserve || state.reserveAmmo > 0u;
}

// Returns normalized reload progress in [0, 1] while reloading, or 0 when not reloading.
inline float fieldWeaponReloadProgress(const FieldWeaponState& state,
                                       const FieldWeaponConfig& config) noexcept {
    if (!state.reloading) {
        return 0.0f;
    }
    const double dur = detail::shot_trace::sanitizeNonNegativeD(config.reloadDurationSeconds);
    if (dur <= 0.0) {
        return 1.0f;
    }
    const double rem = detail::shot_trace::sanitizeNonNegativeD(state.reloadRemainingSeconds);
    return detail::shot_trace::safeNarrowF(detail::shot_trace::clampD(1.0 - (rem / dur), 0.0, 1.0));
}

// PLACEHOLDER: pending PrimalPrey.exe parity — shell optical zoom FOV projection and look sensitivity scaling.
// Computes optical zoomed vertical FOV (radians) compatible with pp::PerspectiveParams:
//   zoomedFov = 2 * atan(tan(baseFov / 2) / max(1, zoomFactor)).
// Returns 0 if baseVerticalFovRadians is non-finite or outside (0, pi).
inline float computeZoomedVerticalFovRadians(float baseVerticalFovRadians,
                                             float zoomFactor) noexcept {
    const double baseFov = static_cast<double>(baseVerticalFovRadians);
    if (!std::isfinite(baseFov) || baseFov <= 0.0 || baseFov >= detail::field_weapon::kPi) {
        return 0.0f;
    }
    const double zoom = static_cast<double>(zoomFactor);
    if (!std::isfinite(zoom) || zoom <= 1.0) {
        return detail::shot_trace::safeNarrowF(baseFov);
    }
    const double halfTan = std::tan(baseFov * 0.5);
    if (!std::isfinite(halfTan) || halfTan <= 0.0) {
        return 0.0f;
    }
    return detail::shot_trace::safeNarrowF(2.0 * std::atan(halfTan / zoom));
}

// Returns reciprocal-zoom look sensitivity scale in (0, 1] (1.0 when unzoomed).
inline float computeAimLookSensitivityScale(float effectiveZoom) noexcept {
    const double zoom = static_cast<double>(effectiveZoom);
    if (!std::isfinite(zoom) || zoom <= 1.0) {
        return 1.0f;
    }
    return detail::shot_trace::safeNarrowF(1.0 / zoom);
}

// Builds a core/shot_trace.hpp ShotQuery from weapon config and world-space aim ray.
inline ShotQuery buildFieldWeaponShotQuery(const FieldWeaponConfig& config,
                                           const FieldWeaponRay& ray) noexcept {
    ShotQuery query = makeShotQueryFromRay(
        ray.origin, ray.direction, config.maxRange, config.sweepDurationSeconds, ray.ownerId);
    query.hasWorldOcclusion = ray.hasWorldOcclusion;
    query.worldOcclusionDistance = ray.worldOcclusionDistance;
    query.worldOcclusionNormal = ray.worldOcclusionNormal;
    return query;
}

// Builds BallisticParams from FieldWeaponConfig's Projectiles.sss simulation stats.
inline BallisticParams buildFieldWeaponBallisticParams(
    const FieldWeaponConfig& config,
    Point windAcceleration = {0.0f, 0.0f, 0.0f}) noexcept {
    BallisticParams b{};
    b.velocity = config.projectileVelocity;
    b.deceleration = config.projectileDeceleration;
    b.dropAcceleration = config.projectileDropAcceleration;
    b.drift = config.projectileDrift;
    b.windAcceleration = windAcceleration;
    return b;
}

// Generates deterministic symmetric unit ray directions for multi-pellet weapons
// (e.g. Projectiles.sss ShotgunProj SpreadAngle=3.0 / SpreadShots=5, SonicProj 2.0 / 5).
// Index 0 is always the normalized center direction; remaining (spreadShots - 1) rays
// are spaced evenly around a cone of half-angle spreadAngleDeg * 0.5 degrees.
// Note: exact PrimalPrey.exe spread distribution (ring vs random) is pending exe parity.
inline std::vector<Point> buildFieldWeaponSpreadDirections(Point direction,
                                                           float spreadAngleDeg,
                                                           std::uint32_t spreadShots) {
    std::vector<Point> out;
    double ux = 0.0;
    double uy = 0.0;
    double uz = 0.0;
    if (!detail::shot_trace::tryNormalizeDirection(direction, ux, uy, uz)) {
        return out;
    }
    const Point center{
        detail::shot_trace::safeNarrowF(ux),
        detail::shot_trace::safeNarrowF(uy),
        detail::shot_trace::safeNarrowF(uz),
    };
    const std::uint32_t count = (spreadShots >= 1u) ? spreadShots : 1u;
    out.reserve(count);
    out.push_back(center);

    const double angleDeg = static_cast<double>(spreadAngleDeg);
    if (count == 1u || !std::isfinite(angleDeg) || angleDeg <= 0.0) {
        return out;
    }

    // Build orthonormal basis (right, up) perpendicular to center direction.
    const double refX = (std::fabs(uy) > 0.99) ? 1.0 : 0.0;
    const double refY = (std::fabs(uy) > 0.99) ? 0.0 : 1.0;
    const double refZ = 0.0;
    // right = normalize(cross(center, ref))
    double rx = uy * refZ - uz * refY;
    double ry = uz * refX - ux * refZ;
    double rz = ux * refY - uy * refX;
    const double rLen = std::sqrt(rx * rx + ry * ry + rz * rz);
    if (!std::isfinite(rLen) || rLen <= 1.0e-12) {
        return out;
    }
    rx /= rLen;
    ry /= rLen;
    rz /= rLen;
    // up = cross(right, center)
    const double tx = ry * uz - rz * uy;
    const double ty = rz * ux - rx * uz;
    const double tz = rx * uy - ry * ux;

    const double clampedHalfDeg = detail::shot_trace::clampD(angleDeg * 0.5, 0.0, 89.5);
    const double halfRad = clampedHalfDeg * (detail::field_weapon::kPi / 180.0);
    const double cosH = std::cos(halfRad);
    const double sinH = std::sin(halfRad);

    const std::uint32_t ringCount = count - 1u;
    for (std::uint32_t k = 0u; k < ringCount; ++k) {
        const double theta = (2.0 * detail::field_weapon::kPi * static_cast<double>(k)) /
                             static_cast<double>(ringCount);
        const double ct = std::cos(theta);
        const double st = std::sin(theta);
        const Point raw{
            detail::shot_trace::safeNarrowF(cosH * ux + sinH * (ct * rx + st * tx)),
            detail::shot_trace::safeNarrowF(cosH * uy + sinH * (ct * ry + st * ty)),
            detail::shot_trace::safeNarrowF(cosH * uz + sinH * (ct * rz + st * tz)),
        };
        double nx = 0.0;
        double ny = 0.0;
        double nz = 0.0;
        if (detail::shot_trace::tryNormalizeDirection(raw, nx, ny, nz)) {
            out.push_back(Point{
                detail::shot_trace::safeNarrowF(nx),
                detail::shot_trace::safeNarrowF(ny),
                detail::shot_trace::safeNarrowF(nz),
            });
        } else {
            out.push_back(center);
        }
    }
    return out;
}

namespace detail {
namespace field_weapon {

// PLACEHOLDER: pending PrimalPrey.exe parity — shell weapon step ordering, reload/aim gating, and auto-reload rules.
template <typename ShotResolver>
inline FieldWeaponStepResult stepCore(FieldWeaponState& state,
                                      const FieldWeaponConfig& config,
                                      const FieldWeaponInput& input,
                                      float dtSeconds,
                                      bool resolveShotEnabled,
                                      ShotResolver&& resolver) {
    FieldWeaponStepResult out{};
    if (!isValidFieldWeaponConfig(config)) {
        out.blockReason = FieldWeaponBlockReason::InvalidParameters;
        out.aiming = state.aiming;
        out.aimBlend = state.aimBlend;
        out.effectiveZoom = state.effectiveZoom;
        if (resolveShotEnabled) {
            out.shot.trace.status = ShotTraceStatus::InvalidParameters;
        }
        return out;
    }

    normalizeFieldWeaponState(state, config);
    const double dt = detail::shot_trace::sanitizeNonNegativeD(dtSeconds);

    if (input.focused) {
        out.firePressed = input.fireHeld && !state.prevFireHeld;
        out.fireReleased = !input.fireHeld && state.prevFireHeld;
        out.aimPressed = input.aimHeld && !state.prevAimHeld;
        out.aimReleased = !input.aimHeld && state.prevAimHeld;
        out.reloadPressed = input.reloadHeld && !state.prevReloadHeld;
        state.prevFireHeld = input.fireHeld;
        state.prevAimHeld = input.aimHeld;
        state.prevReloadHeld = input.reloadHeld;
    } else {
        resetFieldWeaponInputEdges(state);
    }

    // SDWBase 0x46012B..19B recharges outside state 2. Held beams drain
    // dt * +130 (0x460AE0) and repeat at +17C (0x460D1D), without a new start cost.
    const bool chargeMode = config.equipmentMode != kEquipmentModeDiscrete;
    if (!input.focused || !input.fireHeld || !chargeMode) state.beamActive = false;
    if (chargeMode && config.chargeSeconds > 0.f) {
        if (state.beamActive) {
            state.chargeValue = std::max(0.f, state.chargeValue - static_cast<float>(dt * config.chargeDrainPerSecond));
            if (state.chargeValue == 0.f) state.beamActive = false;
        } else {
            state.chargeValue = std::min(1.f, state.chargeValue + static_cast<float>(dt / config.chargeSeconds));
        }
    }

    // 1. Advance cooldown, active reload timers, and optional vtable[4] 5-channel equipment timers.
    if (state.cooldownRemainingSeconds > 0.0f && dt > 0.0) {
        const double nextCd = static_cast<double>(state.cooldownRemainingSeconds) - dt;
        state.cooldownRemainingSeconds =
            nextCd > 0.0 ? detail::shot_trace::safeNarrowF(nextCd) : 0.0f;
    }
    if (state.useEquipmentTimers && dt > 0.0) {
        out.equipmentTimerActiveMask = stepEquipmentTimers(
            state.equipmentTimers, state.equipmentTimerDurations,
            detail::shot_trace::safeNarrowF(dt));
    }

    if (state.reloading) {
        const double nextReload = static_cast<double>(state.reloadRemainingSeconds) - dt;
        if (nextReload <= 0.0) {
            out.ammoLoaded = completeReload(state, config);
            out.reloadCompleted = true;
        } else {
            state.reloadRemainingSeconds = detail::shot_trace::safeNarrowF(nextReload);
        }
    }

    // 2. Start manual reload on rising edge when eligible.
    if (out.reloadPressed && canStartFieldWeaponReload(state, config)) {
        beginReload(state, config, out);
    }

    // 3. Update aim state, adjustable zoom target, aim blend, and effective magnification.
    const bool aimBlockedByReload = state.reloading && !config.allowAimWhileReloading;
    if (!input.focused || aimBlockedByReload) {
        state.aiming = false;
        state.aimLatched = false;
    } else if (config.toggleAim) {
        if (out.aimPressed) {
            state.aimLatched = !state.aimLatched;
        }
        state.aiming = state.aimLatched;
    } else {
        state.aimLatched = false;
        state.aiming = input.aimHeld;
    }
    if (updateScopedWeaponZoomState(state.exeWeaponState, state.aiming)) {
        state.aimLatched = false;
        out.autoUnzoomed = true;
    }

    if (state.aiming && input.focused) {
        const double zoomDelta = sanitizeFiniteD(input.zoomDelta);
        if (zoomDelta != 0.0 && config.aimZoomStep > 0.0f) {
            const double nextZoom = static_cast<double>(state.aimZoomTarget) +
                                    zoomDelta * static_cast<double>(config.aimZoomStep);
            state.aimZoomTarget = detail::shot_trace::safeNarrowF(detail::shot_trace::clampD(
                nextZoom,
                static_cast<double>(config.aimZoomMin),
                static_cast<double>(config.aimZoomMax)));
        }
    }

    const double transition = static_cast<double>(config.aimTransitionSeconds);
    if (transition <= 0.0) {
        state.aimBlend = state.aiming ? 1.0f : 0.0f;
    } else if (dt > 0.0) {
        const double step = dt / transition;
        const double cur = static_cast<double>(state.aimBlend);
        if (state.aiming) {
            const double next = cur + step;
            state.aimBlend = detail::shot_trace::safeNarrowF(next < 1.0 ? next : 1.0);
        } else {
            const double next = cur - step;
            state.aimBlend = detail::shot_trace::safeNarrowF(next > 0.0 ? next : 0.0);
        }
    }
    state.effectiveZoom = computeEffectiveZoomF(state.aimZoomTarget, state.aimBlend);

    // 4. Evaluate fire trigger edges, gates, and optional shot_trace resolution.
    if (out.fireReleased) {
        out.reloadCheckFullOnRelease = releaseEquipmentReloadCheck(
            state.exeWeaponFlags,
            static_cast<std::int32_t>(state.ammoInMagazine),
            static_cast<std::int32_t>(config.magazineCapacity),
            state.reloadCheckTimer160);
    }
    const float fireElapsed =
        chargeMode ? (config.fireIntervalSeconds - state.cooldownRemainingSeconds)
                   : (state.cooldownRemainingSeconds > 0.0f ? 0.0f : config.fireIntervalSeconds);
    const bool equipmentCanFire = canEquipmentFirePrimary(
        config.equipmentMode, fireElapsed, config.fireIntervalSeconds,
        static_cast<std::int32_t>(state.ammoInMagazine), state.chargeValue, config.chargeCost);
    const bool effectiveFireHeld = input.focused && input.fireHeld;
    if (!effectiveFireHeld) {
        out.blockReason = FieldWeaponBlockReason::NoFireInput;
    } else if (config.fireMode == WeaponFireMode::SemiAuto && !out.firePressed && !state.beamActive) {
        out.blockReason = FieldWeaponBlockReason::WaitingForTriggerRelease;
    } else if (state.reloading || out.reloadStarted) {
        out.blockReason = FieldWeaponBlockReason::Reloading;
    } else if (state.cooldownRemainingSeconds > 0.0f) {
        out.blockReason = FieldWeaponBlockReason::Cooldown;
    } else if (chargeMode ? (!equipmentCanFire && !state.beamActive) : (state.ammoInMagazine == 0u)) {
        out.blockReason = FieldWeaponBlockReason::Empty;
        out.dryFired = out.firePressed;
        if (!chargeMode && config.autoReloadOnEmpty && canStartFieldWeaponReload(state, config)) {
            beginReload(state, config, out);
            if (state.reloading && !config.allowAimWhileReloading) {
                state.aiming = false;
                state.aimLatched = false;
                if (config.aimTransitionSeconds <= 0.0f) {
                    state.aimBlend = 0.0f;
                    state.effectiveZoom = 1.0f;
                }
            }
        }
    } else {
        bool commitShot = true;
        if (resolveShotEnabled) {
            ShotTraceResult traceResult{};
            commitShot = resolver(traceResult, out.shot.impact);
            out.shot.trace = traceResult;
            if (!commitShot) {
                out.shotResolved = false;
                out.blockReason = (traceResult.status == ShotTraceStatus::InvalidRay)
                                      ? FieldWeaponBlockReason::InvalidRay
                                      : FieldWeaponBlockReason::InvalidParameters;
            } else {
                out.shotResolved = true;
            }
        }
        if (commitShot) {
            out.fired = true;
            out.blockReason = FieldWeaponBlockReason::None;
            if (chargeMode) {
                if (!state.beamActive) state.chargeValue = std::max(0.f, state.chargeValue - config.chargeCost);
                state.beamActive = config.beamPulseSeconds > 0.f && state.chargeValue > 0.f;
            } else {
                --state.ammoInMagazine;
                // Authentic auto-reload: when the magazine empties and spare clips remain, reload.
                if (state.ammoInMagazine == 0u && config.autoReloadOnEmpty &&
                    canStartFieldWeaponReload(state, config)) {
                    beginReload(state, config, out);
                }
            }
            state.cooldownRemainingSeconds = state.beamActive ? config.beamPulseSeconds : config.fireIntervalSeconds;
            ++state.shotsFired;
        }
    }

    out.aiming = state.aiming;
    out.aimBlend = state.aimBlend;
    out.effectiveZoom = state.effectiveZoom;
    out.showShrinkBeam = (config.gunKind == kWeaponGunKindShrinkRay) &&
                         isShrinkArcVisible(state.exeWeaponState, state.exeWeaponFlags);
    out.loopSoundName = weaponLoopSoundName(config.gunKind);
    out.loopSoundActive = (out.loopSoundName != nullptr) &&
                          (state.exeWeaponState == kWeaponStateActive) &&
                          ((state.exeWeaponFlags & kEquipmentFlagPrimaryActive) != 0u);
    out.displayCount = fieldWeaponDisplayCount(state, config);
    out.maxAmmoDisplay = fieldWeaponMaxAmmoDisplay(config);
    return out;
}

inline FieldWeaponStepResult makeInvalidBufferResult(const FieldWeaponState& state) noexcept {
    FieldWeaponStepResult out{};
    out.blockReason = FieldWeaponBlockReason::InvalidParameters;
    out.aiming = state.aiming;
    out.aimBlend = state.aimBlend;
    out.effectiveZoom = state.effectiveZoom;
    out.shot.trace.status = ShotTraceStatus::InvalidParameters;
    return out;
}

} // namespace field_weapon
} // namespace detail

// Advances weapon timers, aim/zoom, reload, and fire edges without tracing targets.
inline FieldWeaponStepResult stepFieldWeaponState(FieldWeaponState& state,
                                                  const FieldWeaponConfig& config,
                                                  const FieldWeaponInput& input,
                                                  float dtSeconds) noexcept {
    auto noOpResolver = [](ShotTraceResult&, ShotApplyResult&) noexcept { return true; };
    return detail::field_weapon::stepCore(state, config, input, dtSeconds, false, noOpResolver);
}

// Advances weapon state and, when a shot fires, traces moving targets with ray world occlusion
// and applies the weapon's health/sleep payload to the hit actor's vital state.
// Invalid rays or target/vital buffers fail closed without consuming ammo or starting cooldown.
inline FieldWeaponStepResult stepFieldWeapon(FieldWeaponState& state,
                                             const FieldWeaponConfig& config,
                                             const FieldWeaponInput& input,
                                             float dtSeconds,
                                             const FieldWeaponRay& ray,
                                             const ShotActorTarget* targets,
                                             ActorVitalState* vitalStates,
                                             std::size_t count) noexcept {
    if ((targets == nullptr || vitalStates == nullptr) && count > 0u) {
        return detail::field_weapon::makeInvalidBufferResult(state);
    }
    std::vector<ShotResolution> pendingPellets;
    auto resolver = [&](ShotTraceResult& traceOut, ShotApplyResult& impactOut) -> bool {
        const BallisticParams ballistic = buildFieldWeaponBallisticParams(config);
        const auto noWorld = [](Point, Point, float) noexcept { return WorldOcclusionHit{}; };
        const ShotQuery baseQuery = buildFieldWeaponShotQuery(config, ray);

        if (config.spreadShots <= 1u) {
            traceOut = traceBallisticShotWithWorld(baseQuery, ballistic, targets, count, noWorld);
            if (traceOut.status != ShotTraceStatus::Ok) {
                return false;
            }
            if (traceOut.hitKind == ShotHitKind::Actor && traceOut.hitActorIndex < count) {
                impactOut = applyShotPayload(vitalStates[traceOut.hitActorIndex], config.payload);
            }
            return true;
        }

        const std::vector<Point> dirs =
            buildFieldWeaponSpreadDirections(ray.direction, config.spreadAngleDeg, config.spreadShots);
        if (dirs.empty()) {
            traceOut.status = ShotTraceStatus::InvalidRay;
            return false;
        }
        pendingPellets.clear();
        pendingPellets.reserve(dirs.size());
        std::size_t primaryIdx = 0u;
        bool foundActorHit = false;
        for (std::size_t i = 0u; i < dirs.size(); ++i) {
            ShotQuery pq = baseQuery;
            pq.direction = dirs[i];
            ShotResolution pr{};
            pr.trace = traceBallisticShotWithWorld(pq, ballistic, targets, count, noWorld);
            if (pr.trace.status != ShotTraceStatus::Ok) {
                traceOut = pr.trace;
                pendingPellets.clear();
                return false;
            }
            if (pr.trace.hitKind == ShotHitKind::Actor && pr.trace.hitActorIndex < count) {
                pr.impact = applyShotPayload(vitalStates[pr.trace.hitActorIndex], config.payload);
                if (!foundActorHit) {
                    primaryIdx = i;
                    foundActorHit = true;
                }
            }
            pendingPellets.push_back(pr);
        }
        traceOut = pendingPellets[primaryIdx].trace;
        impactOut = pendingPellets[primaryIdx].impact;
        return true;
    };
    FieldWeaponStepResult res =
        detail::field_weapon::stepCore(state, config, input, dtSeconds, true, resolver);
    if (res.shotResolved && !pendingPellets.empty()) {
        res.pelletShots = std::move(pendingPellets);
    }
    return res;
}

inline FieldWeaponStepResult stepFieldWeapon(FieldWeaponState& state,
                                             const FieldWeaponConfig& config,
                                             const FieldWeaponInput& input,
                                             float dtSeconds,
                                             const FieldWeaponRay& ray,
                                             const std::vector<ShotActorTarget>& targets,
                                             std::vector<ActorVitalState>& vitalStates) noexcept {
    if (targets.size() != vitalStates.size()) {
        return detail::field_weapon::makeInvalidBufferResult(state);
    }
    return stepFieldWeapon(state,
                           config,
                           input,
                           dtSeconds,
                           ray,
                           targets.empty() ? nullptr : targets.data(),
                           vitalStates.empty() ? nullptr : vitalStates.data(),
                           targets.size());
}

// Advances weapon state and, ONLY when a shot fires, queries caller world occlusion via:
//   WorldOcclusionHit occluder(Point origin, Point unitDirection, float maxDistance)
// before resolving moving-target hits and applying health/sleep payloads.
template <typename WorldOccluder>
inline FieldWeaponStepResult stepFieldWeaponWithWorld(FieldWeaponState& state,
                                                      const FieldWeaponConfig& config,
                                                      const FieldWeaponInput& input,
                                                      float dtSeconds,
                                                      const FieldWeaponRay& ray,
                                                      const ShotActorTarget* targets,
                                                      ActorVitalState* vitalStates,
                                                      std::size_t count,
                                                      WorldOccluder&& worldOccluder) {
    if ((targets == nullptr || vitalStates == nullptr) && count > 0u) {
        return detail::field_weapon::makeInvalidBufferResult(state);
    }
    std::vector<ShotResolution> pendingPellets;
    auto resolver = [&](ShotTraceResult& traceOut, ShotApplyResult& impactOut) -> bool {
        const BallisticParams ballistic = buildFieldWeaponBallisticParams(config);
        const ShotQuery baseQuery = buildFieldWeaponShotQuery(config, ray);

        if (config.spreadShots <= 1u) {
            traceOut = traceBallisticShotWithWorld(
                baseQuery, ballistic, targets, count, static_cast<WorldOccluder&&>(worldOccluder));
            if (traceOut.status != ShotTraceStatus::Ok) {
                return false;
            }
            if (traceOut.hitKind == ShotHitKind::Actor && traceOut.hitActorIndex < count) {
                impactOut = applyShotPayload(vitalStates[traceOut.hitActorIndex], config.payload);
            }
            return true;
        }

        const std::vector<Point> dirs =
            buildFieldWeaponSpreadDirections(ray.direction, config.spreadAngleDeg, config.spreadShots);
        if (dirs.empty()) {
            traceOut.status = ShotTraceStatus::InvalidRay;
            return false;
        }
        pendingPellets.clear();
        pendingPellets.reserve(dirs.size());
        std::size_t primaryIdx = 0u;
        bool foundActorHit = false;
        for (std::size_t i = 0u; i < dirs.size(); ++i) {
            ShotQuery pq = baseQuery;
            pq.direction = dirs[i];
            ShotResolution pr{};
            pr.trace = traceBallisticShotWithWorld(
                pq, ballistic, targets, count, static_cast<WorldOccluder&&>(worldOccluder));
            if (pr.trace.status != ShotTraceStatus::Ok) {
                traceOut = pr.trace;
                pendingPellets.clear();
                return false;
            }
            if (pr.trace.hitKind == ShotHitKind::Actor && pr.trace.hitActorIndex < count) {
                pr.impact = applyShotPayload(vitalStates[pr.trace.hitActorIndex], config.payload);
                if (!foundActorHit) {
                    primaryIdx = i;
                    foundActorHit = true;
                }
            }
            pendingPellets.push_back(pr);
        }
        traceOut = pendingPellets[primaryIdx].trace;
        impactOut = pendingPellets[primaryIdx].impact;
        return true;
    };
    FieldWeaponStepResult res =
        detail::field_weapon::stepCore(state, config, input, dtSeconds, true, resolver);
    if (res.shotResolved && !pendingPellets.empty()) {
        res.pelletShots = std::move(pendingPellets);
    }
    return res;
}

template <typename WorldOccluder>
inline FieldWeaponStepResult stepFieldWeaponWithWorld(FieldWeaponState& state,
                                                      const FieldWeaponConfig& config,
                                                      const FieldWeaponInput& input,
                                                      float dtSeconds,
                                                      const FieldWeaponRay& ray,
                                                      const std::vector<ShotActorTarget>& targets,
                                                      std::vector<ActorVitalState>& vitalStates,
                                                      WorldOccluder&& worldOccluder) {
    if (targets.size() != vitalStates.size()) {
        return detail::field_weapon::makeInvalidBufferResult(state);
    }
    return stepFieldWeaponWithWorld(state,
                                    config,
                                    input,
                                    dtSeconds,
                                    ray,
                                    targets.empty() ? nullptr : targets.data(),
                                    vitalStates.empty() ? nullptr : vitalStates.data(),
                                    targets.size(),
                                    static_cast<WorldOccluder&&>(worldOccluder));
}

} // namespace pp
