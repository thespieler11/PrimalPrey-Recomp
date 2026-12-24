#pragma once

#include "hud/hud_layout.hpp"
#include "hud/hud_screens.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace pp::hud {

// Authentic STX overlay stems verified in verify-1215/stx:
//   0140-thermal.stx        -> "thermal"
//   0174-binoculars.stx     -> "binoculars"
//   0179-scope.stx          -> "scope"
//   0183-thermal_optics.stx -> "thermal_optics"
inline constexpr const char* kBinocularsOverlayStem = "binoculars";
inline constexpr const char* kScopeOverlayStem = "scope";
inline constexpr const char* kThermalOverlayStem = "thermal_optics";
inline constexpr const char* kThermalIconStem = "thermal";

// Disassembly-grounded SDEBinoc float/double constants from PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) floats_and_tables.txt:
// - 0x005C19C8 (f32 10240.0) xref 0x0043BB4D SDEBinoc::vtable[4] (vt=0x005C1974)
// - 0x005C0FBC (f32 10.0)    xref 0x0045F1DB SDEBinoc::vtable[6] (vt=0x005C1974),
//                            shared with SDWFoam::vtable[6] / SDWRail::vtable[6] (+6 more)
//                            at 0x0045F194..0x0045F1EF (scales [this + 0x138] before _ftol @ 0x0059B058)
// - 0x005C1A20 (f32 0.85)    xref 0x0043C987 SDEBinoc::vtable[0] (vt=0x005C1974)
// - 0x005C1A28 (f64 0.7)     xref 0x0043C933 SDEBinoc::vtable[0] (vt=0x005C1974)
// - 0x005C1A30 (f64 2.0)     xref 0x0043C917 SDEBinoc::vtable[0] (vt=0x005C1974)
// - 0x005C0EE8 (f32 1.0)     xref 0x0043BF0E SDEBinoc::vtable[8] (vt=0x005C1974)
inline constexpr float kBinocMaxRangeMeters = 10240.0f;
inline constexpr float kEquipBaseReadoutScale = 10.0f;
inline constexpr float kBinocZoomStepRef = kEquipBaseReadoutScale; // compatibility alias for 0x005C0FBC
inline constexpr float kBinocOverlayAlphaScale = 0.85f;
inline constexpr double kBinocContrastScale = 0.7;
inline constexpr double kBinocDefaultZoom = 2.0;
inline constexpr float kBinocUnitScale = 1.0f;

// Shared equipment base-class constants grounded in PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) disasm_gameplay.txt:
// - vtable[2]  (0x00461156): "solidbar?" (0x005F3914) returns [this + 0x174];
//                            "maxammo?"  (0x005F3908) returns [this + 0x16c] when
//                            [this + 0x174] == 1, else 0x0A (10);
//                            "numclips?" (0x005F3920) returns [this + 0x180];
//                            "cliptype?" (0x005F392C) returns [this + 0x184].
// - vtable[6]  (0x0045F194..0x0045F1EF):
//                            if ([this + 0x174] == 1) return max(0, [this + 0x170]);
//                            else                     return _ftol(float([this + 0x138]) * 10.0f);
// - vtable[13] (0x00461E14..0x00461EF3):
//                            returns 1 (blocked/cannot use) if timer [this + 0x144] < cooldown [this + 0x13c],
//                            or if solidbar == 1 and ammo [this + 0x170] <= 0,
//                            or if solidbar != 1 and charge [this + 0x138] < cost [this + 0x12c].
// - vtable[4]  (0x0045FF5E..0x00460115, shared across SDEDinoBait, SDEStasisMine, SDWFoam +6 more):
//                            early-outs if [this + 0x4] == 0; advances 5 timer/max pairs at
//                            (+0x144,+0x158), (+0x148,+0x15c), (+0x14c,+0x160), (+0x150,+0x164),
//                            (+0x154,+0x168): if (timer <= max) timer += dt; else timer = FLT_MAX (0x7F7FFFFF).
// - vtable[19] (0x00462A79..0x00462AC9, shared across SDEBinoc, SDEDinoBait, SDEStasisMine +8 more):
//                            clears bit 0x02 of flags [this + 0x188]; returns 1 when
//                            ammo [this + 0x170] >= maxAmmo [this + 0x16c], else clears
//                            [this + 0x160] = 0 and returns 0.
inline constexpr int kEquipContinuousMaxAmmo = 10;
inline constexpr std::size_t kEquipTimerCount = 5;
inline constexpr float kEquipTimerSaturated = std::numeric_limits<float>::max(); // 0x7F7FFFFF
inline constexpr std::uint32_t kEquipFlagReloading = 0x02u;

// Deployable equipment & static-readout constants grounded in PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) disasm_gameplay.txt:
// - SDECrosshair/SDEMap::vtable[6] (0x0043F7E0..0x0043F7F6): always returns 0x0A (10).
// - SDEDinoBait::vtable[6]         (0x00441EC8..0x00441EE2): returns [this + 0x16c] directly.
// - SDEStasisMine::vtable[6]       (0x0044317F..0x00443199): returns [this + 0x16c] directly.
// - Shared vtable[10]              (0x0043F800..0x0043F814): returns 0 (non-deployable).
// - SDEDinoBait/SDEStasisMine::vtable[10] (0x00441F20 / 0x00443DD0): returns 1 (deployable).
// - SDEDinoBait::vtable[13]        (0x00441A60..0x00441AE5): checks [this + 0x16c] > 0;
//                                  slot index = 3 - [this + 0x16c].
// - SDEStasisMine::vtable[13]      (0x00442CFE..0x00442D73): when [this + 0x16c] == 0,
//                                  triggers "screens.scr:itemuseddialog" (0x005F21C0) for
//                                  5000 ms (0x1388) and returns 0; else decrements [this + 0x16c].
inline constexpr int kCrosshairStaticReadout = 10;
inline constexpr const char* kDeployableItemUsedDialog = "screens.scr:itemuseddialog";
inline constexpr std::uint32_t kDeployableItemUsedDialogMs = 5000u;
inline constexpr int kDinoBaitMaxCount = 3;

// Crosshair init, vtable[5]/[7]/[9]/[11], and rangefinder/flag constants
// grounded in PrimalPrey.exe (SHA-256 4FE6AEB8...B6278) disasm_gameplay.txt:
// - SDECrosshair::vtable[1]  (0x0043FB67..0x0043FCCC):
//     0x0043FB9A..0x0043FBA4: "ModelFiles" (0x005F1B0C), "Weapons" (0x005F1B04),
//                             "Crosshair" (0x005F1AF8).
//     0x0043FBF2: model scale 16.0f (0x41800000).
//     0x0043FC08: initial animation "Normal" (0x005F1B18).
//     0x0043FC37: [this + 0x5c] = -1 (0xFFFFFFFF).
//     0x0043FC9B: [this + 0x50] = 1.0f (0x3F800000).
//     0x0043FCCC: [this + 0x14] = 1 (active flag).
// - SDECrosshair::vtable[5]  (0x00441860..0x00441873): returns 0.
// - SDECrosshair::vtable[7]  (0x00441880..0x0044189D): sets [this + 0xa4].
// - SDECrosshair::vtable[9]  (0x004418A0..0x004418BD): sets [this + 0xa8].
// - Shared vtable[11]        (0x0043F820..0x0043F833): returns false (xor al, al)
//                            across SDECrosshair, SDEDinoBait, SDEMap (+9 more).
// - SDEDinoBait::vtable[5]   (0x00441EE3..0x00441EF9): returns 1.
// - SDEStasisMine::vtable[5] (0x0044319A..0x004431B0): returns 1.
// - SDECrosshair::vtable[13] (0x004400E9..0x00440104): returns (([this + 0x14] & 1) != 0).
// - SDECrosshair::vtable[14] (0x004413AD..0x0044151C):
//     0x0044143D: writes sentinel -1.0f (0xBF800000) to out-distance before check.
//     0x00441443..0x00441452: skips raycast if nowMs <= lastTickMs + 0xFA (250 ms).
//     0x004414EB: max rangefinder ray distance 1024.0f (0x44800000).
inline constexpr const char* kCrosshairModelSource = "ModelFiles";
inline constexpr const char* kCrosshairModelClass = "Weapons";
inline constexpr const char* kCrosshairModelName = "Crosshair";
inline constexpr const char* kCrosshairInitialAnim = "Normal";
inline constexpr float kCrosshairInitModelScale = 16.0f;
inline constexpr float kCrosshairInitDefaultAlpha = 1.0f;
inline constexpr int kCrosshairInitInvalidHandle = -1;
inline constexpr std::uint32_t kCrosshairFlagActive = 0x01u;
inline constexpr std::uint32_t kCrosshairRangefinderThrottleMs = 250u;
inline constexpr float kCrosshairRangefinderMaxDistance = 1024.0f;
inline constexpr float kCrosshairRangefinderNoTarget = -1.0f;

struct CrosshairInitState {
    const char* modelSource = kCrosshairModelSource;
    const char* modelClass = kCrosshairModelClass;
    const char* modelName = kCrosshairModelName;
    const char* initialAnim = kCrosshairInitialAnim;
    float modelScale = kCrosshairInitModelScale;      // 0x0043FBF2
    float defaultAlpha = kCrosshairInitDefaultAlpha;  // [this + 0x50], 0x0043FC9B
    int handle = kCrosshairInitInvalidHandle;         // [this + 0x5c], 0x0043FC37
    std::uint32_t flags = kCrosshairFlagActive;       // [this + 0x14], 0x0043FCCC
    std::uint32_t slotA4 = 0;                         // [this + 0xa4], vtable[7]
    std::uint32_t slotA8 = 0;                         // [this + 0xa8], vtable[9]

    void setSlotA4(std::uint32_t value) noexcept { slotA4 = value; }
    void setSlotA8(std::uint32_t value) noexcept { slotA8 = value; }
};

CrosshairInitState initCrosshairState() noexcept;
int computeCrosshairVtable5() noexcept;
int computeDeployableVtable5() noexcept;
bool isEquipSharedVtable11() noexcept;

// Shared equipment base-class init and stub constants grounded in PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) disasm_gameplay.txt:
// - SDEDinoBait/SDEStasisMine/SDWFoam::vtable[1] (0x0045F1F0..0x0045F3B1):
//     0x0045F250: "ModelFiles" (0x005F3838), lookup via [this+0xa4]/[this+0xa8].
//     0x0045F29E: model scale 16.0f (0x41800000).
//     0x0045F2B7: initial animation "Normal" (0x005F3844).
//     0x0045F2F8: [this + 0x5c] = -1 (0xFFFFFFFF).
//     0x0045F305..0x0045F36D: zeroes 9 dwords at [this + 0x28 .. +0x48].
//     0x0045F37A: [this + 0x50] = 1.0f (0x3F800000).
//     0x0045F399..0x0045F3A5: [this + 0x60] = 0 (u16), [this + 0x62] = 0 (u16).
//     0x0045F3B1: [this + 0x14] = 0 (unlike SDECrosshair::vtable[1] which sets 1).
// - Shared vtable[8]  (0x0043BF00..0x0043BF17): returns 1.0f (0x005C0EE8).
// - Shared vtable[12] (0x0043BF40..0x0043BF53): returns 0.
// - Shared vtable[14] (0x00462A62..0x00462A78): returns 1.
// - Shared vtable[15..18] (0x0043BF60 / 0x0043BF80 / 0x0043BFA0 / 0x0043BFC0): return 0.
inline constexpr std::size_t kEquipInitZeroDwordCount = 9;
inline constexpr float kEquipSharedVtable8Scale = 1.0f;

struct EquipBaseInitState {
    const char* modelSource = kCrosshairModelSource;   // "ModelFiles" (0x005F3838)
    const char* initialAnim = kCrosshairInitialAnim;   // "Normal" (0x005F3844)
    float modelScale = kCrosshairInitModelScale;       // 0x0045F29E (16.0f)
    float defaultAlpha = kCrosshairInitDefaultAlpha;   // [this + 0x50], 0x0045F37A (1.0f)
    int handle = kCrosshairInitInvalidHandle;          // [this + 0x5c], 0x0045F2F8 (-1)
    std::array<std::uint32_t, kEquipInitZeroDwordCount> transformZeroes{}; // [this + 0x28..0x48]
    std::uint16_t stateWord60 = 0;                     // [this + 0x60], 0x0045F399
    std::uint16_t stateWord62 = 0;                     // [this + 0x62], 0x0045F3A5
    std::uint32_t flags = 0;                           // [this + 0x14], 0x0045F3B1
};

EquipBaseInitState initEquipBaseState() noexcept;
float computeEquipSharedVtable8() noexcept;
int computeEquipSharedVtable12() noexcept;
int computeEquipSharedVtable14() noexcept;
int computeEquipSharedVtable15() noexcept;
int computeEquipSharedVtable16() noexcept;
int computeEquipSharedVtable17() noexcept;
int computeEquipSharedVtable18() noexcept;

struct CrosshairRangefinderThrottle {
    bool initialized = false;
    std::uint32_t lastSampleMs = 0; // mirrors global [0x0070ECC0]

    // Mirrors 0x00441443..0x00441452 (cmp nowMs, lastTickMs + 0xFA; jbe skip).
    bool shouldSample(std::uint32_t nowMs) noexcept;
};

bool isCrosshairFlagActive(std::uint32_t flags) noexcept;

struct EquipTimerBank {
    std::array<float, kEquipTimerCount> timers{}; // [this + 0x144 .. +0x154]
    std::array<float, kEquipTimerCount> limits{}; // [this + 0x158 .. +0x168]
};

struct DeployableUseResult {
    bool deployed = false;
    int slotIndex = -1;                  // 0..maxCount-1 when deployed (e.g. 3 - [this + 0x16c])
    const char* dialogId = nullptr;      // kDeployableItemUsedDialog when empty
    std::uint32_t dialogDurationMs = 0;  // kDeployableItemUsedDialogMs when empty
};

int computeEquipReadoutValue(bool solidBar, int ammoValue, float chargeValue) noexcept;
int computeEquipMaxAmmo(bool solidBar, int maxAmmo) noexcept;
int computeDeployableReadout(int remainingCount) noexcept;
bool isEquipUseBlocked(bool solidBar, float timer, float cooldown, int ammoValue, float chargeValue, float cost) noexcept;
void tickEquipTimers(EquipTimerBank& bank, bool active, float dt) noexcept;
bool finishEquipReload(std::uint32_t& flags, int ammoValue, int maxAmmo, float& reloadTimer) noexcept;
DeployableUseResult tryConsumeDeployableItem(int& remainingCount,
                                             int initialMaxCount,
                                             bool showItemUsedOnEmpty) noexcept;

// Optics modes grounded in PrimalPrey.exe strings_gameplay.txt:
// - "Binoculars"        (0x005F1698, .?AVSDEBinoc@@       0x005F1688)
// - "NightVisionBinocs" (0x005F1F80, .?AVSDENightVision@@ 0x005F1F68)
// - "ThermalOptics"     (0x005F4A28, "Thermal Optics"     0x005F7410)
// - "Scope"             (0x005F40EC, "crosshair_scope"    0x005F1B74)
enum class OpticsMode {
    None = 0,
    Binoculars,
    NightVisionBinocs,
    ThermalOptics,
    Scope,
};

const char* opticsModeName(OpticsMode mode) noexcept;

struct OpticsOverlayLayout {
    OpticsMode mode = OpticsMode::None;
    HudRect anchorRect{};
    std::vector<HudSpriteCommand> sprites;
    std::vector<HudTextCommand> texts;
};

// Disassembly-grounded scoped-weapon state constants from PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) disasm_gameplay.txt:
// - SDWRail::vtable[2]   (0x00463E2B, vt=0x005C2254)
// - SDWRifle::vtable[2]  (0x00465025, vt=0x005C22A8)
// - SDWTranqR::vtable[2] (0x00466C68, vt=0x005C24A0)
// All three check weapon state int16 at [this + 0x80]: states 3 and 4
// forcibly clear [this + 0x1a0] ("zoomed" = 0).
// "loadscope" sets [this + 0x198] = 1 and returns 1; "usescope" returns 0
// when [this + 0x198] == 0. "zoomfov" returns [this + 0x19c].
inline constexpr int kWeaponScopeCancelStateA = 3;
inline constexpr int kWeaponScopeCancelStateB = 4;

// Per-weapon scope state matching SDWRail/SDWRifle/SDWTranqR::vtable[2].
// Starts with hasScope=false ([this + 0x198] == 0) until loadScope() is called.
struct WeaponScopeState {
    bool hasScope = false;   // [this + 0x198]
    int zoomFov = 0;         // [this + 0x19c]
    bool zoomed = false;     // [this + 0x1a0]
    int weaponState = 0;     // int16 [this + 0x80]

    // Mirrors "loadscope": sets hasScope=true and returns 1.
    int loadScope() noexcept;
    // Mirrors "usescope": refuses (returns false) if hasScope is false.
    bool useScope(bool enable) noexcept;
    // Updates [this + 0x80] and clears zoomed when state is 3 or 4.
    void setWeaponState(int state) noexcept;
    // Mirrors "zoomfov" / "zoomed" queries.
    int queryZoomFov() const noexcept { return zoomFov; }
    bool queryZoomed() const noexcept { return zoomed; }
};

// Scoped-weapon attachment init constants grounded in PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) disasm_gameplay.txt:
// - SDWRifle::vtable[1]  (0x00464C6A..0x00464D8A, vt=0x005C22A8):
//     0x00464C9E: calls base init 0x0045F1F0; returns 0 on failure.
//     0x00464CB1: checks [this + 0x198] (hasScope); returns 1 without attaching if 0.
//     0x00464CC4: allocates 0xA4-byte (164-byte) scope object into [this + 0x194].
//     0x00464D10..0x00464D1A: looks up ("ModelFiles" 0x005F4100,
//                             "Equipment" 0x005F40F4, "Scope" 0x005F40EC).
//     0x00464D58..0x00464D6B: if model handle is null, clears [this + 0x194] = 0 and returns 0.
// - SDWTranqR::vtable[1] (0x0046689D..0x004669C2, vt=0x005C24A0):
//     0x004668D1: calls base init 0x0045F1F0; returns 0 on failure.
//     0x004668EA: uniquely writes -4.0f (0xC0800000) to [[this + 0xe0] + 0x3c].
//     0x004668F4..0x004669B0: identical hasScope / 0xA4 alloc /
//                             ("ModelFiles" 0x005F4678, "Equipment" 0x005F466C,
//                              "Scope" 0x005F4664) lookup / null-handle cleanup.
inline constexpr std::size_t kScopeAttachmentObjectBytes = 0xA4u;
inline constexpr const char* kScopeAttachmentModelSource = "ModelFiles";
inline constexpr const char* kScopeAttachmentModelClass = "Equipment";
inline constexpr const char* kScopeAttachmentModelName = "Scope";
inline constexpr float kTranqRModelOffset3C = -4.0f; // 0xC0800000 @ 0x004668EA

struct ScopeAttachmentInitResult {
    bool ok = false;
    bool attached = false;
    std::size_t allocatedBytes = 0;
    bool wroteTranqROffset3C = false;
    float tranqROffset3C = 0.0f;
    const char* modelSource = nullptr;
    const char* modelClass = nullptr;
    const char* modelName = nullptr;
};

ScopeAttachmentInitResult initScopedWeaponAttachment(bool baseInitOk,
                                                     bool hasScope,
                                                     bool modelFound,
                                                     bool isTranqR) noexcept;

// Disassembly-grounded shrink ray arc attachment & lifecycle:
// - SDWShrink::vtable[1]  (0x004656FA..0x0046584C, vt=0x005C2350):
//     calls base init 0x45f1f0; returns 0 if != 1.
//     allocates 0xA4 bytes for arc object, looks up "ModelFiles"/"Weapons"/"shrink_arc"
//     (0x005F4328 / 0x005F4320 / 0x005F4314); returns 0 if lookup fails.
//     attaches to [this+0xE0]+0x8C and replaces [this+0xE0]+0x6C with a 2-slot (8-byte) table.
// - SDWShrink::vtable[4]  (0x00465A8D..0x00465B1C, vt=0x005C2350):
//     [arc+0x14] = (int16([this+0x80]) == 2 && ([this+0x188] & 1) != 0) ? 1 : 0.
// - SDWShrink::vtable[16] (0x00465E87..0x00465EE2, vt=0x005C2350):
//     stops sound handle [this+0xF8]; if animState([this+0x4]) == 1 stops anim; calls base 0x43bf80.
// - SDWStasis::vtable[1]  (0x004663D6..0x00466419, vt=0x005C23F8):
//     calls base init 0x45f1f0; if ok sets [[this+0x18C]+0x88] = 1 and returns 1.
// - SDWRail::vtable[1]    (0x00463D3B..0x00463E2A, vt=0x005C2254):
//     registers sound "ws-railgun-loop" (0x005F3E08) in category "Weapon" (0x005F3E18)
//     into handle slot [this+0x1A4].
inline constexpr std::size_t kShrinkArcObjectBytes = 0xA4u;
inline constexpr const char* kShrinkArcModelSource = "ModelFiles";
inline constexpr const char* kShrinkArcModelClass = "Weapons";
inline constexpr const char* kShrinkArcModelName = "shrink_arc";
inline constexpr std::uint16_t kShrinkArcParentTableSlots = 2u;
inline constexpr std::size_t kShrinkArcParentTableBytes = 8u;
inline constexpr int kShrinkArcActiveWeaponState = 2;
inline constexpr std::uint32_t kShrinkArcVisibleFlagMask = 0x1u;
inline constexpr int kShrinkStopAnimActiveState = 1;
inline constexpr const char* kRailLoopSoundCategory = "Weapon";
inline constexpr const char* kRailLoopSoundName = "ws-railgun-loop";
inline constexpr std::size_t kRailLoopSoundOffset = 0x1A4u;

struct ShrinkArcInitResult {
    bool ok = false;
    bool attached = false;
    std::size_t allocatedBytes = 0;
    std::uint16_t parentTableSlots = 0;
    std::size_t parentTableBytes = 0;
    const char* modelSource = nullptr;
    const char* modelClass = nullptr;
    const char* modelName = nullptr;
};

ShrinkArcInitResult initShrinkWeaponAttachment(bool baseInitOk,
                                               bool modelFound) noexcept;

bool isShrinkArcVisible(int weaponState, std::uint32_t flags188) noexcept;

struct ShrinkStopAction {
    bool stopSoundHandleF8 = false;
    bool stopAnimModel04 = false;
    bool callBaseStop = false;
};

ShrinkStopAction planShrinkWeaponStop(int animState) noexcept;

struct StasisInitResult {
    bool ok = false;
    bool wroteFlag88 = false;
    std::uint32_t flag88Value = 0;
};

StasisInitResult initStasisWeapon(bool baseInitOk) noexcept;

// Disassembly-grounded scoped weapon command dispatch:
// - SDWRail::vtable[2]   (0x00463E2B, vt=0x005C2254):
//     "zoomfov" (0x005F3E20) -> returns [this+0x19C]
//     "zoomed"  (0x005F3E28) -> returns [this+0x1A0]
//     "use"     (0x005F3E30) -> if 0x46410b() != 0 calls 0x463950()
//     if int16([this+0x80]) == 3 or 4 -> sets [this+0x1A0] = 0
//     "loadscope" (0x005F3E34) -> sets [this+0x198] = 1, returns 1
//     "usescope"  (0x005F3E40) -> if [this+0x198] == 0 returns 0
// - SDWRifle::vtable[2]  (0x00465025, vt=0x005C22A8):
//     same "zoomfov"/"zoomed"/state-cancel/"loadscope"/"usescope" flow (no "use" hook)
// - SDWTranqR::vtable[2] (0x00466C68, vt=0x005C24A0):
//     same flow with "zoomed" checked before "zoomfov" (no "use" hook)
inline constexpr std::size_t kScopedHasScopeOffset = 0x198u;
inline constexpr std::size_t kScopedZoomFovOffset = 0x19Cu;
inline constexpr std::size_t kScopedZoomedOffset = 0x1A0u;

struct ScopedWeaponDispatchResult {
    bool handled = false;
    bool delegatedToBase = false;
    bool triggeredRailUse = false;
    int returnValue = 0;
};

ScopedWeaponDispatchResult dispatchScopedWeaponCommand(WeaponScopeState& state,
                                                       std::string_view command,
                                                       int zoomFovValue,
                                                       bool isRailgun = false,
                                                       bool railUseAllowed = false) noexcept;

// Disassembly-grounded looping weapon sound lifecycle:
// - SDWRail::vtable[17]   (0x00464086, vt=0x005C2254): base 0x43bfa0, play([this+0x1A4], 0, 0, loop=1)
// - SDWRail::vtable[18]   (0x004640C8, vt=0x005C2254): base 0x43bfc0, stop([this+0x1A4])
// - SDWShrink::vtable[17] (0x00465EE3, vt=0x005C2350): base 0x43bfa0, play([this+0x198], 0, 0, loop=1)
// - SDWShrink::vtable[18] (0x00465F25, vt=0x005C2350): base 0x43bfc0, stop([this+0x198])
inline constexpr std::size_t kShrinkLoopSoundOffset = 0x198u;

struct LoopingWeaponSoundAction {
    bool callBaseFirst = false;
    bool playLoop = false;
    bool stopSound = false;
    std::size_t soundHandleOffset = 0;
    int returnValue = 0;
};

LoopingWeaponSoundAction planRailLoopStart() noexcept;
LoopingWeaponSoundAction planRailLoopStop() noexcept;
LoopingWeaponSoundAction planShrinkLoopStart() noexcept;
LoopingWeaponSoundAction planShrinkLoopStop() noexcept;

// Disassembly-grounded shared equipment/weapon vtable[2] query dispatch
// (0x00461156, shared across SDEBinoc, SDEDinoBait, SDEStasisMine, +5 more):
// - "maxammo?"  (0x005F3908): [this+0x174] == 1 ? [this+0x16C] : 0xA (10)
// - "solidbar?" (0x005F3914): [this+0x174]
// - "numclips?" (0x005F3920): [this+0x180]
// - "cliptype?" (0x005F392C): [this+0x184]
inline constexpr std::size_t kEquipMaxAmmoOffset = 0x16Cu;
inline constexpr std::size_t kEquipCurrentAmmoOffset = 0x170u;
inline constexpr std::size_t kEquipSolidBarFlagOffset = 0x174u;
inline constexpr std::size_t kEquipNumClipsOffset = 0x180u;
inline constexpr std::size_t kEquipClipTypeOffset = 0x184u;
inline constexpr int kEquipBarModeMaxAmmo = 10;

struct EquipQueryState {
    bool solidBar = false;   // [this + 0x174] == 1
    int maxAmmo = 0;         // [this + 0x16c]
    int currentAmmo = 0;     // [this + 0x170]
    int numClips = 0;        // [this + 0x180]
    int clipType = 0;        // [this + 0x184]
};

struct EquipQueryResult {
    bool handled = false;
    int returnValue = 0;
};

EquipQueryResult dispatchEquipBaseQuery(const EquipQueryState& state,
                                        std::string_view query) noexcept;

// Disassembly-grounded shared equipment/weapon vtable[13] fire/use gate
// (0x00461E14, shared across SDEBinoc, SDWFoam, SDWRail, +6 more):
// - [this+0x174] == 1 (solid/discrete ammo):
//     if float([this+0x144]) < float([this+0x13C]) -> return 1 (blocked)
//     if int([this+0x170]) <= 0                    -> return 1 (blocked)
// - [this+0x174] != 1 (energy/bar mode):
//     if float([this+0x144]) < float([this+0x13C]) -> return 1 (blocked)
//     if float([this+0x138]) < float([this+0x12C]) -> return 1 (blocked)
// - On pass, spawns projectile objects of size 0x1F0 bytes (0x00461F30,
//   also used by SDWShrink::vtable[15] @ 0x00465B59) from [this+0x18C].
inline constexpr std::size_t kEquipEnergyCostOffset = 0x12Cu;
inline constexpr std::size_t kEquipCurrentEnergyOffset = 0x138u;
inline constexpr std::size_t kEquipCooldownMinOffset = 0x13Cu;
inline constexpr std::size_t kEquipCooldownTimerOffset = 0x144u;
inline constexpr std::size_t kEquipProjectileSpecOffset = 0x18Cu;
inline constexpr std::size_t kEquipProjectileObjectBytes = 0x1F0u;

enum class EquipUseGateOutcome {
    ReadyToFire,
    BlockedCooldown,
    BlockedNoAmmo,
    BlockedLowEnergy,
};

EquipUseGateOutcome evaluateEquipUseGate(bool solidBar,
                                         float cooldownTimer,
                                         float cooldownMin,
                                         int currentAmmo,
                                         float currentEnergy,
                                         float energyCost) noexcept;

// Shared weapon vtable[5] (0x0043F7C0, SDWFoam/SDWRail/SDWRifle +5 more): returns 1.
int computeWeaponSharedVtable5() noexcept;

// Disassembly-grounded shared equipment name getter & stub vtable slots:
// - Shared vtable[3] (0x0043BE90, SDEBinoc/SDECrosshair/SDEDinoBait +10 more):
//     copies the equipment name string at [this + 0x7C].
// - Shared vtable[7] (0x0043BEE0, SDEBinoc/SDEDinoBait/SDEMap +9 more): no-op (ret 4).
// - Shared vtable[9] (0x0043BF20, SDEBinoc/SDEDinoBait/SDEMap +9 more): no-op (ret 4).
// - SDECrosshair::vtable[12] (0x00441840, vt=0x005C1B30): no-op (ret).
inline constexpr std::size_t kEquipNameOffset = 0x7Cu;
std::string dispatchEquipName(std::string_view name);
bool isEquipSharedVtable7NoOp() noexcept;
bool isEquipSharedVtable9NoOp() noexcept;
bool isCrosshairVtable12NoOp() noexcept;

// Disassembly-grounded SDECrosshair::vtable[2] (0x00441116, vt=0x005C1B30) offsets:
// - [this + 0xB0]: scope active flag (showweapon returns 0 when 1)
// - [this + 0xB4]: binoc active flag (showweapon returns 0 when 1; setbinoc "yes" -> 1)
// - [this + 0xC8]: raw integer scope FOV parsed via atoi on "setscopefov"
inline constexpr std::size_t kCrosshairScopeActiveOffset = 0xB0u;
inline constexpr std::size_t kCrosshairBinocActiveOffset = 0xB4u;
inline constexpr std::size_t kCrosshairScopeFovIntOffset = 0xC8u;

// Disassembly-grounded SDWShrink::vtable[15] (0x00465B1F, vt=0x005C2350) projectile spawn:
// - Allocates 0x1F0-byte projectile (matching kEquipProjectileObjectBytes).
// - Copies owner [this + 0x84] -> [projectile + 0x1B4].
// - Resolves model triple ("ModelFiles" @ 0x005F4374, [spec + 0x14], [spec + 0x10])
//   and invokes projectile->vtable[7] (+0x1C).
inline constexpr std::size_t kEquipOwnerOffset = 0x84u;
inline constexpr std::size_t kProjectileOwnerOffset = 0x1B4u;
inline constexpr std::size_t kProjectileSpecModelNameOffset = 0x10u;
inline constexpr std::size_t kProjectileSpecModelClassOffset = 0x14u;
inline constexpr const char* kShrinkProjectileModelSource = "ModelFiles";

struct ShrinkProjectileSpawnPlan {
    bool allocated = false;
    std::size_t allocatedBytes = 0;
    bool copyOwner = false;
    std::size_t srcOwnerOffset = 0;
    std::size_t dstOwnerOffset = 0;
    bool invokeModelInitVtable7 = false;
    const char* modelSource = nullptr;
    std::string_view modelClass{};
    std::string_view modelName{};
};

ShrinkProjectileSpawnPlan planShrinkProjectileSpawn(bool allocOk,
                                                    std::string_view modelClass,
                                                    std::string_view modelName) noexcept;

// Disassembly-grounded shared equipment constant-return virtual stubs
// (PrimalPrey.exe, SHA-256 4FE6AEB8...B6278):
// - vtable[12] (0x0043BF40): returns 0 across SDEBinoc, SDEDinoBait, SDEStasisMine (+8 more).
// - vtable[14] (0x00462A62): returns 1 across SDEBinoc, SDEDinoBait, SDEStasisMine (+8 more).
// - vtable[15] (0x0043BF60): returns 0 across SDEBinoc, SDEDinoBait, SDEStasisMine (+7 more).
// - vtable[16] (0x0043BF80): returns 0 across SDEBinoc, SDEDinoBait, SDEStasisMine (+7 more).
// - vtable[17] (0x0043BFA0): returns 0 across SDEBinoc, SDEDinoBait, SDEStasisMine (+6 more).
// - vtable[18] (0x0043BFC0): returns 0 across SDEBinoc, SDEDinoBait, SDEStasisMine (+6 more).
int dispatchEquipSharedVtable12() noexcept;
int dispatchEquipSharedVtable14() noexcept;
int dispatchEquipSharedVtable15() noexcept;
int dispatchEquipSharedVtable16() noexcept;
int dispatchEquipSharedVtable17() noexcept;
int dispatchEquipSharedVtable18() noexcept;

// Disassembly-grounded SRailTrail::vtable[24] (0x00464520..0x0046460E, vt=0x005C21C8):
// - step = (nowMs - [this + 0x1AC]) / 100 (0x64 ms per frame).
// - Compares against cached [this + 0x1B0]:
//     * if step == lastFrame: no-op.
//     * if step < 11 (0x0B): emits texture/effect "rail_trail" (0x005F3FE8) using
//       frame index step from table [this + 0x1B4] and updates [this + 0x1B0] = step.
//     * if step >= 11 (0x0B): marks trail for removal (call 0x4112e0(this, 1)).
inline constexpr std::uint32_t kRailTrailFrameMs = 100u;
inline constexpr std::uint32_t kRailTrailMaxFrames = 11u;
inline constexpr std::size_t kRailTrailStartMsOffset = 0x1ACu;
inline constexpr std::size_t kRailTrailLastFrameOffset = 0x1B0u;
inline constexpr std::size_t kRailTrailTableOffset = 0x1B4u;
inline constexpr const char* kRailTrailTextureName = "rail_trail";

struct RailTrailTickPlan {
    std::uint32_t frameIndex = 0;
    bool unchanged = false;
    bool emitFrame = false;
    bool removeTrail = false;
    std::uint32_t nextLastFrame = 0;
    const char* textureName = nullptr;
};

RailTrailTickPlan planRailTrailTick(std::uint32_t nowMs,
                                    std::uint32_t startMs,
                                    std::uint32_t lastFrame) noexcept;

// Disassembly-grounded shared equipment vtable[6] ammo/charge readout
// (0x0045F194, shared across SDEBinoc, SDWFoam, SDWRail, +6 more):
// - If [this + 0x174] == 1 (solid/discrete ammo mode):
//     returns max(0, int([this + 0x170])).
// - Otherwise (energy/bar mode):
//     returns trunc(float([this + 0x138]) * 10.0f) (f32=10 at 0x005C0FBC, _ftol @ 0x59B058).
inline constexpr float kEquipChargeReadoutScale = 10.0f;

int dispatchEquipAmmoReadout(bool solidBar,
                             int currentAmmo,
                             float currentEnergy) noexcept;

// Disassembly-grounded shared equipment vtable[19]
// (0x00462A79, shared across SDEBinoc, SDEDinoBait, SDEStasisMine, +8 more):
// - Clears bit 1 (0x2) in [this + 0x188] (and ecx, 0xFFFFFFFD).
// - If int([this + 0x170]) >= int([this + 0x16C]): returns 1.
// - Otherwise clears [this + 0x160] = 0 and returns 0.
inline constexpr std::size_t kEquipStateTimerOffset = 0x160u;
inline constexpr std::size_t kEquipFlagsOffset = 0x188u;
inline constexpr std::uint32_t kEquipFlagBit1 = 0x2u;

struct EquipVtable19Result {
    std::uint32_t nextFlags = 0;
    bool clearedState = false;
    std::size_t clearedOffset = 0;
    int returnValue = 0;
};

EquipVtable19Result dispatchEquipSharedVtable19(std::uint32_t flags,
                                                int currentAmmo,
                                                int maxAmmo) noexcept;

// Disassembly-grounded SDWShrink::vtable[16] (0x00465E87, vt=0x005C2350):
// - Stops loop sound handle [this + 0xF8] (0x47094F -> 0x41BD30 -> 0x4C3ED4).
// - Checks anim/state object [this + 0x04] (call 0x518750); if == 1 calls 0x518790.
// - Tail-calls shared base stub vtable[16] (0x0043BF80 -> returns 0).
inline constexpr std::size_t kShrinkSoundHandleOffset = 0xF8u;
inline constexpr std::size_t kShrinkAnimObjectOffset = 0x04u;

struct ShrinkVtable16Plan {
    bool stopSoundLoop = false;
    std::size_t soundHandleOffset = 0;
    bool stopAnimIfActive = false;
    bool animIsActive = false;
    int baseReturnValue = 0;
};

ShrinkVtable16Plan planShrinkVtable16(int animState) noexcept;

// Disassembly-grounded SDEDinoBait::vtable[13] (0x00441A17..0x00441BA1, vt=0x005C1B94)
// and SDEStasisMine::vtable[13] (0x00442CC4..0x00442E69, vt=0x005C1C78) deploy plans:
// - SDEDinoBait::vtable[13]:
//     * Early-outs if [this + 0x16C] <= 0.
//     * Allocates 0x1F8 (504) bytes, names object "SDEDinoBait" (0x005F1E4C).
//     * Stores pointer at [this + (3 - count) * 4 + 0x194].
//     * Projects forward spawn offset by 5.0f (0x40A00000 at 0x00441B1B).
//     * Invokes secondary helper 0x42C8E0(0, 2.0f) (0x40000000 at 0x00441B95).
// - SDEStasisMine::vtable[13]:
//     * If [this + 0x16C] == 0: shows "screens.scr:itemuseddialog" (0x005F21C0)
//       for 5000 ms (0x1388) and returns 0.
//     * Decrements [this + 0x16C], allocates 0x200 (512) bytes into [this + 0x194].
//     * Copies owner [this + 0x84] -> [mine + 0x194], copies [this + 0x19C] -> [mine + 0x1EC],
//       clears [mine + 0x1F0] = 0.
//     * Projects forward spawn offset by 5.0f (0x40A00000 at 0x00442E3E).
inline constexpr std::size_t kDinoBaitObjectBytes = 0x1F8u;
inline constexpr std::size_t kDinoBaitSlotsOffset = 0x194u;
inline constexpr float kDeployForwardDistance = 5.0f; // 0x40A00000
inline constexpr float kDinoBaitThrowParam = 2.0f;    // 0x40000000
inline constexpr const char* kDinoBaitEntityName = "SDEDinoBait";

inline constexpr std::size_t kStasisMineObjectBytes = 0x200u;
inline constexpr std::size_t kStasisMineHandleOffset = 0x194u;
inline constexpr std::size_t kStasisMineConfigSrcOffset = 0x19Cu;
inline constexpr std::size_t kStasisMineOwnerDstOffset = 0x194u;
inline constexpr std::size_t kStasisMineConfigDstOffset = 0x1ECu;
inline constexpr std::size_t kStasisMineStateDstOffset = 0x1F0u;

struct DinoBaitDeployPlan {
    bool allowed = false;
    std::size_t allocatedBytes = 0;
    int slotIndex = -1;
    std::size_t slotOffset = 0;
    float forwardDistance = 0.0f;
    float throwParam = 0.0f;
    const char* entityName = nullptr;
};

DinoBaitDeployPlan planDinoBaitDeploy(int remainingCount) noexcept;

struct StasisMineDeployPlan {
    bool allowed = false;
    bool showItemUsedDialog = false;
    const char* dialogKey = nullptr;
    std::uint32_t dialogDurationMs = 0;
    int nextCount = 0;
    std::size_t allocatedBytes = 0;
    float forwardDistance = 0.0f;
    bool copyOwnerAndConfig = false;
    bool clearMineState = false;
};

StasisMineDeployPlan planStasisMineDeploy(int remainingCount) noexcept;

// Disassembly-grounded Reclaimer (vt=0x005C447C) deployable reclaim callbacks:
// - Reclaimer::vtable[2] (0x004B75A0..0x004B7668):
//     * Reads item = [player + 0x268] (SDEDinoBait slot on SPlayer).
//     * Increments [item + 0x16C] by 1 unconditionally.
//     * Searches deployed slots [item + 0x194], [item + 0x198], [item + 0x19C]
//       for targetHandle and clears the first matching slot to 0.
//     * Returns 1.
// - Reclaimer::vtable[4] (0x004B7670..0x004B76C3):
//     * Reads item = [player + 0x26C] (SDEStasisMine slot on SPlayer).
//     * Increments [item + 0x16C] by 1 unconditionally.
//     * Unconditionally clears [item + 0x194] to 0.
//     * Returns 1.
inline constexpr std::size_t kReclaimerPlayerOffset = 0x04u;
inline constexpr std::size_t kPlayerDinoBaitOffset = 0x268u;
inline constexpr std::size_t kPlayerStasisMineOffset = 0x26Cu;
inline constexpr std::size_t kDinoBaitSlotCount = 3u;

struct DinoBaitReclaimState {
    int remainingCount = 0; // [item + 0x16C]
    std::array<std::uintptr_t, kDinoBaitSlotCount> slots{}; // [item + 0x194..0x19C]
};

struct StasisMineReclaimState {
    int remainingCount = 0;      // [item + 0x16C]
    std::uintptr_t handle = 0u;  // [item + 0x194]
};

struct ReclaimResult {
    int returnValue = 0; // EAX=1 on both vtable[2] and vtable[4]
    int clearedSlot = -1;
    std::size_t clearedOffset = 0u;
    int newCount = 0;
};

ReclaimResult reclaimDinoBait(DinoBaitReclaimState& state,
                              std::uintptr_t targetHandle) noexcept;
ReclaimResult reclaimStasisMine(StasisMineReclaimState& state) noexcept;

// Headless optics controller coordinating binoculars, night-vision binoculars,
// and weapon scopes along with console commands from PrimalPrey.exe:
// - "setbinoc"       (0x005F1DA8)
// - "setscope"       (0x005F1DC8)
// - "setscopefov"    (0x005F1D9C)
// - "usebinoculars"  (0x005EF608)
// - "usenightvision" (0x005EF5EC)
// - "usethermal"     (0x005EF5FC)
// - "usescope"       (0x005F39CC)
// - "unusescope"     (0x005FAF88)
// - "loadscope"      (0x005F3E34 / 0x005F4134 / 0x005F46AC)
// - "cl_scopeindex"  (0x005EEE38)
// - "binoculardino"  (0x005EEAA0)
class OpticsState {
public:
    OpticsState() noexcept = default;

    void setBaseFovDeg(float fovDeg) noexcept;
    void setBinoc(bool enabled, bool nightVision = false) noexcept;
    void setThermal(bool enabled) noexcept;
    void setScope(bool enabled, int scopeIndex = 0) noexcept;
    void setScopeFovDeg(float fovDeg) noexcept;
    void setScopeFovInt(int fovInt) noexcept;
    void setScopeIndex(int scopeIndex) noexcept;
    void setWeaponState(int state) noexcept;
    void loadScope() noexcept;
    void unloadScope() noexcept;
    void clearOptics() noexcept;

    void setTargetTelemetry(bool hasTarget,
                            std::string dinoName,
                            float distanceMeters,
                            float bearingDeg);

    // Parses and applies optics console commands:
    //   "setbinoc 0|1 [nightvision]", "setscope 0|1 [index]",
    //   "setscopefov <deg>", "usebinoculars [0|1]",
    //   "usenightvision [0|1]", "usethermal [0|1]",
    //   "usescope [0|1]", "unusescope", "loadscope", "cl_scopeindex <index>".
    // Returns true if recognized and applied.
    bool executeConsoleCommand(std::string_view command, std::string* outMessage = nullptr);

    OpticsMode mode() const noexcept { return mode_; }
    bool isBinocActive() const noexcept {
        return mode_ == OpticsMode::Binoculars ||
               mode_ == OpticsMode::NightVisionBinocs ||
               mode_ == OpticsMode::ThermalOptics;
    }
    bool isNightVisionActive() const noexcept {
        return mode_ == OpticsMode::NightVisionBinocs;
    }
    bool isThermalActive() const noexcept {
        return mode_ == OpticsMode::ThermalOptics;
    }
    bool isScopeActive() const noexcept { return mode_ == OpticsMode::Scope; }
    bool showsWeapon() const noexcept {
        return crosshairShowsWeapon(isBinocActive(), isScopeActive());
    }

    int scopeIndex() const noexcept { return scopeIndex_; }
    bool hasScopeLoaded() const noexcept { return hasScopeLoaded_; }
    int weaponState() const noexcept { return weaponState_; }
    float baseFovDeg() const noexcept { return baseFovDeg_; }
    float scopeFovDeg() const noexcept { return scopeFovDeg_; }
    // Raw integer scope FOV matching SDECrosshair::vtable[2] [this + 0xc8]
    // (0x00441204..0x0044123F, parsed via atoi @ [0x5c07a8]).
    int scopeFovInt() const noexcept { return scopeFovInt_; }
    float effectiveFovDeg() const noexcept;
    float effectiveZoomFactor() const noexcept;
    ReticleMode activeReticleMode() const noexcept;

    bool hasTarget() const noexcept { return hasTarget_; }
    const std::string& targetDinoName() const noexcept { return targetDinoName_; }
    float targetDistanceMeters() const noexcept { return targetDistanceMeters_; }
    float targetBearingDeg() const noexcept { return targetBearingDeg_; }

    // Synchronize screens.scr layout slots (binocinfo hi/low-res and hudweapon).
    void syncScreenState(HudScreenState& screens, float viewportW) const;

    // Populate HudSnapshot reticleMode and binocTarget fields from current optics state.
    void applyToSnapshot(HudSnapshot& snapshot) const;

    // Build deterministic overlay sprite + telemetry text commands.
    // Exact overlay UV framing and text offsets are provisional pending
    // full SDEBinoc::vtable draw-path extraction.
    OpticsOverlayLayout buildOverlayLayout(float viewportW,
                                           float viewportH,
                                           const BitmapFontMetrics& font = {}) const;

private:
    OpticsMode mode_ = OpticsMode::None;
    int scopeIndex_ = 0;
    bool hasScopeLoaded_ = true; // default true for backward compatibility; unloadScope() / WeaponScopeState enforce strict loadscope gating
    int weaponState_ = 0;        // int16 [this + 0x80]
    float baseFovDeg_ = 65.0f;   // PLACEHOLDER: pending PrimalPrey.exe parity
    float scopeFovDeg_ = 32.5f;  // PLACEHOLDER: pending PrimalPrey.exe parity
    int scopeFovInt_ = 32;       // [this + 0xc8] in SDECrosshair::vtable[2] (0x0044123F)
    bool hasTarget_ = false;
    std::string targetDinoName_;
    float targetDistanceMeters_ = 0.0f;
    float targetBearingDeg_ = 0.0f;

public:
    // Binocular telemetry extras shown by the original (Weight lbs / Gender).
    void setTargetDetails(float weightLbs, std::string gender) noexcept {
        targetWeightLbs_ = weightLbs;
        targetGender_ = std::move(gender);
    }
    float targetWeightLbs() const noexcept { return targetWeightLbs_; }
    const std::string& targetGender() const noexcept { return targetGender_; }

private:
    float targetWeightLbs_ = 0.0f;
    std::string targetGender_;
};

} // namespace pp::hud
