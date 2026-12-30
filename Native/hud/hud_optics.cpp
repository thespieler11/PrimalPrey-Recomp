#include "hud/hud_optics.hpp"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <sstream>

namespace pp::hud {

namespace {

float clampToFloat(double v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    const double maxF = static_cast<double>(std::numeric_limits<float>::max());
    return static_cast<float>(std::clamp(v, -maxF, maxF));
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

std::vector<std::string> splitTokens(std::string_view s) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) {
            ++i;
        }
        if (i >= s.size()) break;
        const std::size_t start = i;
        while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) {
            ++i;
        }
        tokens.emplace_back(s.substr(start, i - start));
    }
    return tokens;
}

std::string_view trimAscii(std::string_view s) noexcept {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

bool parseBoolInt(std::string_view token, bool& out) noexcept {
    // Accepts "yes"/"no" to match SDECrosshair::vtable[2] (0x0044125C, VA 0x005F1DB4).
    const std::string_view trimmed = trimAscii(token);
    if (trimmed.empty()) return false;
    const std::string lower = toLowerAscii(trimmed);
    if (trimmed == "1" || lower == "true" || lower == "on" || lower == "yes") {
        out = true;
        return true;
    }
    if (trimmed == "0" || lower == "false" || lower == "off" || lower == "no") {
        out = false;
        return true;
    }
    return false;
}

bool parseInt(std::string_view token, int& out) noexcept {
    token = trimAscii(token);
    if (token.empty()) return false;
    std::size_t i = 0;
    bool neg = false;
    if (token[0] == '-' || token[0] == '+') {
        neg = (token[0] == '-');
        i = 1;
    }
    if (i >= token.size()) return false;
    const long long limit = neg ? -static_cast<long long>(INT_MIN)
                                : static_cast<long long>(INT_MAX);
    long long value = 0;
    for (; i < token.size(); ++i) {
        unsigned char ch = static_cast<unsigned char>(token[i]);
        if (!std::isdigit(ch)) return false;
        const int digit = static_cast<int>(ch - '0');
        if (value > (limit - digit) / 10) return false;
        value = value * 10 + digit;
    }
    out = static_cast<int>(neg ? -value : value);
    return true;
}

std::string formatOneDecimal(float v) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1) << v;
    return oss.str();
}

std::string formatZeroDecimal(float v) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(0) << v;
    return oss.str();
}

} // namespace

const char* opticsModeName(OpticsMode mode) noexcept {
    switch (mode) {
    case OpticsMode::None: return "None";
    case OpticsMode::Binoculars: return "Binoculars";
    case OpticsMode::NightVisionBinocs: return "NightVisionBinocs";
    case OpticsMode::ThermalOptics: return "ThermalOptics";
    case OpticsMode::Scope: return "Scope";
    }
    return "None";
}

int computeEquipReadoutValue(bool solidBar, int ammoValue, float chargeValue) noexcept {
    // Shared vtable[6] (0x0045F194..0x0045F1EF):
    //   0x0045F1AE: cmp [ecx+0x174], 1  -> solidbar path clamps ammo <=0 to 0
    //   0x0045F1D5: fld [eax+0x138]; fmul [0x5c0fbc] (10.0f); call _ftol (0x59b058)
    if (solidBar) {
        return ammoValue > 0 ? ammoValue : 0;
    }
    if (!std::isfinite(chargeValue)) {
        return 0;
    }
    const double scaled = static_cast<double>(chargeValue) * static_cast<double>(kEquipBaseReadoutScale);
    if (scaled >= static_cast<double>(INT_MAX)) return INT_MAX;
    if (scaled <= static_cast<double>(INT_MIN)) return INT_MIN;
    return static_cast<int>(scaled);
}

int computeEquipMaxAmmo(bool solidBar, int maxAmmo) noexcept {
    // Shared vtable[2] (0x00461197..0x00461214) "maxammo?" (0x005F3908):
    //   if ([this + 0x174] == 1) return [this + 0x16c];
    //   else                     return 0x0A (10);
    return solidBar ? maxAmmo : kEquipContinuousMaxAmmo;
}

int computeDeployableReadout(int remainingCount) noexcept {
    // SDEDinoBait::vtable[6] (0x00441EC8..0x00441EE2) and
    // SDEStasisMine::vtable[6] (0x0044317F..0x00443199):
    //   return [this + 0x16c] directly without solidbar branching or clamping.
    return remainingCount;
}

bool isEquipUseBlocked(bool solidBar, float timer, float cooldown, int ammoValue, float chargeValue, float cost) noexcept {
    // Shared vtable[13] (0x00461E4E..0x00461EF3):
    //   Returns 1 (blocked) when [this + 0x144] < [this + 0x13c] (cooldown active),
    //   or when solidbar == 1 and [this + 0x170] <= 0,
    //   or when solidbar != 1 and [this + 0x138] < [this + 0x12c].
    if (!std::isfinite(timer) || !std::isfinite(cooldown) || timer < cooldown) {
        return true;
    }
    if (solidBar) {
        return ammoValue <= 0;
    }
    if (!std::isfinite(chargeValue) || !std::isfinite(cost) || chargeValue < cost) {
        return true;
    }
    return false;
}

void tickEquipTimers(EquipTimerBank& bank, bool active, float dt) noexcept {
    // Shared vtable[4] (0x0045FF98..0x00460115):
    //   Early return when [this + 0x4] == 0.
    //   For each of the 5 timer/limit pairs (+0x144/+0x158 .. +0x154/+0x168):
    //     if (timer <= limit) timer += dt;
    //     else                timer = FLT_MAX (0x7F7FFFFF);
    if (!active || !std::isfinite(dt)) {
        return;
    }
    for (std::size_t i = 0; i < kEquipTimerCount; ++i) {
        if (!std::isfinite(bank.timers[i]) || !std::isfinite(bank.limits[i])) {
            continue;
        }
        if (bank.timers[i] <= bank.limits[i]) {
            const double next = static_cast<double>(bank.timers[i]) + static_cast<double>(dt);
            const double maxF = static_cast<double>(kEquipTimerSaturated);
            if (next >= maxF) {
                bank.timers[i] = kEquipTimerSaturated;
            } else if (next <= -maxF) {
                bank.timers[i] = -kEquipTimerSaturated;
            } else {
                bank.timers[i] = static_cast<float>(next);
            }
        } else {
            bank.timers[i] = kEquipTimerSaturated;
        }
    }
}

bool finishEquipReload(std::uint32_t& flags, int ammoValue, int maxAmmo, float& reloadTimer) noexcept {
    // Shared vtable[19] (0x00462A79..0x00462AC9):
    //   Clears bit 0x02 at [this + 0x188].
    //   Returns 1 if ammo [this + 0x170] >= maxAmmo [this + 0x16c].
    //   Otherwise resets [this + 0x160] to 0 and returns 0.
    flags &= ~kEquipFlagReloading;
    if (ammoValue >= maxAmmo) {
        return true;
    }
    reloadTimer = 0.0f;
    return false;
}

DeployableUseResult tryConsumeDeployableItem(int& remainingCount,
                                             int initialMaxCount,
                                             bool showItemUsedOnEmpty) noexcept {
    // SDEStasisMine::vtable[13] (0x00442CFE..0x00442D73):
    //   when [this + 0x16c] == 0, push 0x1388 (5000 ms) and "screens.scr:itemuseddialog"
    //   (0x005F21C0), then return 0.
    // SDEDinoBait::vtable[13] (0x00441A60..0x00441AE5):
    //   checks [this + 0x16c] > 0 and computes slot index = 3 - [this + 0x16c].
    DeployableUseResult result{};
    if (remainingCount <= 0) {
        if (showItemUsedOnEmpty) {
            result.dialogId = kDeployableItemUsedDialog;
            result.dialogDurationMs = kDeployableItemUsedDialogMs;
        }
        return result;
    }
    result.deployed = true;
    result.slotIndex = initialMaxCount - remainingCount;
    --remainingCount;
    return result;
}

CrosshairInitState initCrosshairState() noexcept {
    // Mirrors SDECrosshair::vtable[1] (0x0043FB67..0x0043FCCC).
    CrosshairInitState state;
    state.modelSource = kCrosshairModelSource;
    state.modelClass = kCrosshairModelClass;
    state.modelName = kCrosshairModelName;
    state.initialAnim = kCrosshairInitialAnim;
    state.modelScale = kCrosshairInitModelScale;
    state.defaultAlpha = kCrosshairInitDefaultAlpha;
    state.handle = kCrosshairInitInvalidHandle;
    state.flags = kCrosshairFlagActive;
    state.slotA4 = 0;
    state.slotA8 = 0;
    return state;
}

int computeCrosshairVtable5() noexcept {
    // Mirrors SDECrosshair::vtable[5] (0x00441860..0x00441873).
    return 0;
}

int computeDeployableVtable5() noexcept {
    // Mirrors SDEDinoBait::vtable[5] (0x00441EE3..0x00441EF9) and
    // SDEStasisMine::vtable[5] (0x0044319A..0x004431B0).
    return 1;
}

bool isEquipSharedVtable11() noexcept {
    // Mirrors shared vtable[11] (0x0043F820..0x0043F833).
    return false;
}

EquipBaseInitState initEquipBaseState() noexcept {
    // Mirrors SDEDinoBait/SDEStasisMine/SDWFoam::vtable[1] (0x0045F1F0..0x0045F3B1).
    EquipBaseInitState state;
    state.modelSource = kCrosshairModelSource;
    state.initialAnim = kCrosshairInitialAnim;
    state.modelScale = kCrosshairInitModelScale;
    state.defaultAlpha = kCrosshairInitDefaultAlpha;
    state.handle = kCrosshairInitInvalidHandle;
    state.transformZeroes.fill(0u);
    state.stateWord60 = 0;
    state.stateWord62 = 0;
    state.flags = 0u;
    return state;
}

float computeEquipSharedVtable8() noexcept {
    // Mirrors shared vtable[8] (0x0043BF00..0x0043BF17, fld [0x5c0ee8] = 1.0f).
    return kEquipSharedVtable8Scale;
}

int computeEquipSharedVtable12() noexcept {
    // Mirrors shared vtable[12] (0x0043BF40..0x0043BF53).
    return 0;
}

int computeEquipSharedVtable14() noexcept {
    // Mirrors shared vtable[14] (0x00462A62..0x00462A78).
    return 1;
}

int computeEquipSharedVtable15() noexcept {
    // Mirrors shared vtable[15] (0x0043BF60..0x0043BF73).
    return 0;
}

int computeEquipSharedVtable16() noexcept {
    // Mirrors shared vtable[16] (0x0043BF80..0x0043BF93).
    return 0;
}

int computeEquipSharedVtable17() noexcept {
    // Mirrors shared vtable[17] (0x0043BFA0..0x0043BFB3).
    return 0;
}

int computeEquipSharedVtable18() noexcept {
    // Mirrors shared vtable[18] (0x0043BFC0..0x0043BFD3).
    return 0;
}

ScopeAttachmentInitResult initScopedWeaponAttachment(bool baseInitOk,
                                                     bool hasScope,
                                                     bool modelFound,
                                                     bool isTranqR) noexcept {
    // Mirrors SDWRifle::vtable[1] (0x00464C6A..0x00464D8A) and
    // SDWTranqR::vtable[1] (0x0046689D..0x004669C2).
    ScopeAttachmentInitResult result;
    if (!baseInitOk) {
        return result;
    }
    if (isTranqR) {
        result.wroteTranqROffset3C = true;
        result.tranqROffset3C = kTranqRModelOffset3C;
    }
    if (!hasScope) {
        result.ok = true;
        return result;
    }
    result.allocatedBytes = kScopeAttachmentObjectBytes;
    result.modelSource = kScopeAttachmentModelSource;
    result.modelClass = kScopeAttachmentModelClass;
    result.modelName = kScopeAttachmentModelName;
    if (!modelFound) {
        // Mirrors [this + 0x194] = 0 and return 0 when model lookup fails.
        result.ok = false;
        result.attached = false;
        return result;
    }
    result.ok = true;
    result.attached = true;
    return result;
}

ShrinkArcInitResult initShrinkWeaponAttachment(bool baseInitOk,
                                               bool modelFound) noexcept {
    // Mirrors SDWShrink::vtable[1] (0x004656FA..0x0046584C, vt=0x005C2350).
    ShrinkArcInitResult result;
    if (!baseInitOk) {
        return result;
    }
    result.allocatedBytes = kShrinkArcObjectBytes;
    result.modelSource = kShrinkArcModelSource;
    result.modelClass = kShrinkArcModelClass;
    result.modelName = kShrinkArcModelName;
    if (!modelFound) {
        return result;
    }
    result.ok = true;
    result.attached = true;
    result.parentTableSlots = kShrinkArcParentTableSlots;
    result.parentTableBytes = kShrinkArcParentTableBytes;
    return result;
}

bool isShrinkArcVisible(int weaponState, std::uint32_t flags188) noexcept {
    // Mirrors SDWShrink::vtable[4] (0x00465AA7..0x00465AF3, vt=0x005C2350).
    return weaponState == kShrinkArcActiveWeaponState &&
           (flags188 & kShrinkArcVisibleFlagMask) != 0u;
}

ShrinkStopAction planShrinkWeaponStop(int animState) noexcept {
    // Mirrors SDWShrink::vtable[16] (0x00465E87..0x00465EE2, vt=0x005C2350).
    ShrinkStopAction action;
    action.stopSoundHandleF8 = true;
    action.stopAnimModel04 = (animState == kShrinkStopAnimActiveState);
    action.callBaseStop = true;
    return action;
}

StasisInitResult initStasisWeapon(bool baseInitOk) noexcept {
    // Mirrors SDWStasis::vtable[1] (0x004663D6..0x00466419, vt=0x005C23F8).
    StasisInitResult result;
    if (!baseInitOk) {
        return result;
    }
    result.ok = true;
    result.wroteFlag88 = true;
    result.flag88Value = 1u;
    return result;
}

ScopedWeaponDispatchResult dispatchScopedWeaponCommand(WeaponScopeState& state,
                                                       std::string_view command,
                                                       int zoomFovValue,
                                                       bool isRailgun,
                                                       bool railUseAllowed) noexcept {
    // Mirrors SDWRail::vtable[2] (0x00463E2B), SDWRifle::vtable[2] (0x00465025),
    // and SDWTranqR::vtable[2] (0x00466C68).
    ScopedWeaponDispatchResult result;
    const std::string cmd = toLowerAscii(command);

    if (cmd == "zoomfov") {
        result.handled = true;
        result.returnValue = zoomFovValue;
        return result;
    }
    if (cmd == "zoomed") {
        result.handled = true;
        result.returnValue = state.zoomed ? 1 : 0;
        return result;
    }
    if (isRailgun && cmd == "use" && railUseAllowed) {
        result.triggeredRailUse = true;
    }

    if (state.weaponState == kWeaponScopeCancelStateA ||
        state.weaponState == kWeaponScopeCancelStateB) {
        state.zoomed = false;
    }

    if (cmd == "loadscope") {
        state.hasScope = true;
        result.handled = true;
        result.returnValue = 1;
        return result;
    }
    if (cmd == "usescope" && !state.hasScope) {
        result.handled = true;
        result.returnValue = 0;
        return result;
    }

    result.delegatedToBase = true;
    return result;
}

LoopingWeaponSoundAction planRailLoopStart() noexcept {
    // Mirrors SDWRail::vtable[17] (0x00464086, vt=0x005C2254).
    LoopingWeaponSoundAction action;
    action.callBaseFirst = true;
    action.playLoop = true;
    action.soundHandleOffset = kRailLoopSoundOffset;
    action.returnValue = 0;
    return action;
}

LoopingWeaponSoundAction planRailLoopStop() noexcept {
    // Mirrors SDWRail::vtable[18] (0x004640C8, vt=0x005C2254).
    LoopingWeaponSoundAction action;
    action.callBaseFirst = true;
    action.stopSound = true;
    action.soundHandleOffset = kRailLoopSoundOffset;
    action.returnValue = 0;
    return action;
}

LoopingWeaponSoundAction planShrinkLoopStart() noexcept {
    // Mirrors SDWShrink::vtable[17] (0x00465EE3, vt=0x005C2350).
    LoopingWeaponSoundAction action;
    action.callBaseFirst = true;
    action.playLoop = true;
    action.soundHandleOffset = kShrinkLoopSoundOffset;
    action.returnValue = 0;
    return action;
}

LoopingWeaponSoundAction planShrinkLoopStop() noexcept {
    // Mirrors SDWShrink::vtable[18] (0x00465F25, vt=0x005C2350).
    LoopingWeaponSoundAction action;
    action.callBaseFirst = true;
    action.stopSound = true;
    action.soundHandleOffset = kShrinkLoopSoundOffset;
    action.returnValue = 0;
    return action;
}

EquipQueryResult dispatchEquipBaseQuery(const EquipQueryState& state,
                                        std::string_view query) noexcept {
    // Mirrors shared equipment/weapon vtable[2] (0x00461156).
    EquipQueryResult result;
    const std::string q = toLowerAscii(query);
    if (q == "maxammo?") {
        result.handled = true;
        result.returnValue = state.solidBar ? state.maxAmmo : kEquipBarModeMaxAmmo;
        return result;
    }
    if (q == "solidbar?") {
        result.handled = true;
        result.returnValue = state.solidBar ? 1 : 0;
        return result;
    }
    if (q == "numclips?") {
        result.handled = true;
        result.returnValue = state.numClips;
        return result;
    }
    if (q == "cliptype?") {
        result.handled = true;
        result.returnValue = state.clipType;
        return result;
    }
    return result;
}

EquipUseGateOutcome evaluateEquipUseGate(bool solidBar,
                                         float cooldownTimer,
                                         float cooldownMin,
                                         int currentAmmo,
                                         float currentEnergy,
                                         float energyCost) noexcept {
    // Mirrors shared equipment/weapon vtable[13] (0x00461E54..0x00461EF2).
    if (!std::isfinite(cooldownTimer) || !std::isfinite(cooldownMin) ||
        cooldownTimer < cooldownMin) {
        return EquipUseGateOutcome::BlockedCooldown;
    }
    if (solidBar) {
        return currentAmmo <= 0 ? EquipUseGateOutcome::BlockedNoAmmo
                                : EquipUseGateOutcome::ReadyToFire;
    }
    if (!std::isfinite(currentEnergy) || !std::isfinite(energyCost) ||
        currentEnergy < energyCost) {
        return EquipUseGateOutcome::BlockedLowEnergy;
    }
    return EquipUseGateOutcome::ReadyToFire;
}

int computeWeaponSharedVtable5() noexcept {
    // Mirrors shared weapon vtable[5] (0x0043F7C0).
    return 1;
}

std::string dispatchEquipName(std::string_view name) {
    // Mirrors shared equipment vtable[3] (0x0043BE90): copy [this + 0x7C].
    return std::string(name);
}

bool isEquipSharedVtable7NoOp() noexcept {
    // Mirrors shared equipment vtable[7] (0x0043BEE0).
    return true;
}

bool isEquipSharedVtable9NoOp() noexcept {
    // Mirrors shared equipment vtable[9] (0x0043BF20).
    return true;
}

bool isCrosshairVtable12NoOp() noexcept {
    // Mirrors SDECrosshair::vtable[12] (0x00441840).
    return true;
}

ShrinkProjectileSpawnPlan planShrinkProjectileSpawn(bool allocOk,
                                                    std::string_view modelClass,
                                                    std::string_view modelName) noexcept {
    // Mirrors SDWShrink::vtable[15] (0x00465B1F..0x00465C7B).
    ShrinkProjectileSpawnPlan plan;
    if (!allocOk) {
        return plan;
    }
    plan.allocated = true;
    plan.allocatedBytes = kEquipProjectileObjectBytes;
    plan.copyOwner = true;
    plan.srcOwnerOffset = kEquipOwnerOffset;
    plan.dstOwnerOffset = kProjectileOwnerOffset;
    plan.invokeModelInitVtable7 = true;
    plan.modelSource = kShrinkProjectileModelSource;
    plan.modelClass = modelClass;
    plan.modelName = modelName;
    return plan;
}

int dispatchEquipSharedVtable12() noexcept {
    // Mirrors shared equipment vtable[12] (0x0043BF40).
    return 0;
}

int dispatchEquipSharedVtable14() noexcept {
    // Mirrors shared equipment vtable[14] (0x00462A62).
    return 1;
}

int dispatchEquipSharedVtable15() noexcept {
    // Mirrors shared equipment vtable[15] (0x0043BF60).
    return 0;
}

int dispatchEquipSharedVtable16() noexcept {
    // Mirrors shared equipment vtable[16] (0x0043BF80).
    return 0;
}

int dispatchEquipSharedVtable17() noexcept {
    // Mirrors shared equipment vtable[17] (0x0043BFA0).
    return 0;
}

int dispatchEquipSharedVtable18() noexcept {
    // Mirrors shared equipment vtable[18] (0x0043BFC0).
    return 0;
}

RailTrailTickPlan planRailTrailTick(std::uint32_t nowMs,
                                    std::uint32_t startMs,
                                    std::uint32_t lastFrame) noexcept {
    // Mirrors SRailTrail::vtable[24] (0x00464520..0x0046460E).
    const std::uint32_t step = (nowMs - startMs) / kRailTrailFrameMs;
    RailTrailTickPlan plan;
    plan.frameIndex = step;
    plan.nextLastFrame = lastFrame;
    if (step == lastFrame) {
        plan.unchanged = true;
        return plan;
    }
    if (step < kRailTrailMaxFrames) {
        plan.emitFrame = true;
        plan.nextLastFrame = step;
        plan.textureName = kRailTrailTextureName;
        return plan;
    }
    plan.removeTrail = true;
    return plan;
}

int dispatchEquipAmmoReadout(bool solidBar,
                             int currentAmmo,
                             float currentEnergy) noexcept {
    // Mirrors shared equipment vtable[6] (0x0045F194).
    if (solidBar) {
        return currentAmmo > 0 ? currentAmmo : 0;
    }
    if (!std::isfinite(currentEnergy)) {
        return 0;
    }
    const double scaled = static_cast<double>(currentEnergy) * static_cast<double>(kEquipChargeReadoutScale);
    if (scaled >= static_cast<double>(INT_MAX)) return INT_MAX;
    if (scaled <= static_cast<double>(INT_MIN)) return INT_MIN;
    return static_cast<int>(scaled);
}

EquipVtable19Result dispatchEquipSharedVtable19(std::uint32_t flags,
                                                int currentAmmo,
                                                int maxAmmo) noexcept {
    // Mirrors shared equipment vtable[19] (0x00462A79).
    EquipVtable19Result result;
    result.nextFlags = flags & ~kEquipFlagBit1;
    if (currentAmmo >= maxAmmo) {
        result.returnValue = 1;
        return result;
    }
    result.clearedState = true;
    result.clearedOffset = kEquipStateTimerOffset;
    result.returnValue = 0;
    return result;
}

ShrinkVtable16Plan planShrinkVtable16(int animState) noexcept {
    // Mirrors SDWShrink::vtable[16] (0x00465E87).
    ShrinkVtable16Plan plan;
    plan.stopSoundLoop = true;
    plan.soundHandleOffset = kShrinkSoundHandleOffset;
    plan.animIsActive = (animState == 1);
    plan.stopAnimIfActive = plan.animIsActive;
    plan.baseReturnValue = dispatchEquipSharedVtable16();
    return plan;
}

DinoBaitDeployPlan planDinoBaitDeploy(int remainingCount) noexcept {
    // Mirrors SDEDinoBait::vtable[13] (0x00441A17..0x00441BA1, vt=0x005C1B94).
    DinoBaitDeployPlan plan;
    if (remainingCount <= 0) {
        return plan;
    }
    plan.allowed = true;
    plan.allocatedBytes = kDinoBaitObjectBytes;
    plan.slotIndex = kDinoBaitMaxCount - remainingCount;
    plan.slotOffset = kDinoBaitSlotsOffset +
                      static_cast<std::size_t>(std::max(0, plan.slotIndex)) * 4u;
    plan.forwardDistance = kDeployForwardDistance;
    plan.throwParam = kDinoBaitThrowParam;
    plan.entityName = kDinoBaitEntityName;
    return plan;
}

StasisMineDeployPlan planStasisMineDeploy(int remainingCount) noexcept {
    // Mirrors SDEStasisMine::vtable[13] (0x00442CC4..0x00442E69, vt=0x005C1C78).
    StasisMineDeployPlan plan;
    if (remainingCount <= 0) {
        plan.allowed = false;
        plan.showItemUsedDialog = (remainingCount == 0);
        plan.dialogKey = (remainingCount == 0) ? kDeployableItemUsedDialog : nullptr;
        plan.dialogDurationMs = (remainingCount == 0) ? kDeployableItemUsedDialogMs : 0u;
        plan.nextCount = remainingCount;
        return plan;
    }
    plan.allowed = true;
    plan.nextCount = remainingCount - 1;
    plan.allocatedBytes = kStasisMineObjectBytes;
    plan.forwardDistance = kDeployForwardDistance;
    plan.copyOwnerAndConfig = true;
    plan.clearMineState = true;
    return plan;
}

ReclaimResult reclaimDinoBait(DinoBaitReclaimState& state,
                              std::uintptr_t targetHandle) noexcept {
    // Mirrors Reclaimer::vtable[2] (0x004B75A0..0x004B7668, vt=0x005C447C).
    ReclaimResult result;
    state.remainingCount += 1;
    result.newCount = state.remainingCount;
    for (std::size_t i = 0; i < kDinoBaitSlotCount; ++i) {
        if (state.slots[i] == targetHandle) {
            state.slots[i] = 0u;
            result.clearedSlot = static_cast<int>(i);
            result.clearedOffset = kDinoBaitSlotsOffset + i * 4u;
            break;
        }
    }
    result.returnValue = 1;
    return result;
}

ReclaimResult reclaimStasisMine(StasisMineReclaimState& state) noexcept {
    // Mirrors Reclaimer::vtable[4] (0x004B7670..0x004B76C3, vt=0x005C447C).
    ReclaimResult result;
    state.remainingCount += 1;
    result.newCount = state.remainingCount;
    state.handle = 0u;
    result.clearedSlot = 0;
    result.clearedOffset = kStasisMineHandleOffset;
    result.returnValue = 1;
    return result;
}

bool CrosshairRangefinderThrottle::shouldSample(std::uint32_t nowMs) noexcept {
    // Mirrors SDECrosshair::vtable[14] (0x00441443..0x00441452):
    //   ecx = [0x0070ECC0] + 0xFA (250 ms)
    //   cmp nowMs, ecx
    //   jbe skip
    if (initialized && (nowMs - lastSampleMs) <= kCrosshairRangefinderThrottleMs) {
        return false;
    }
    initialized = true;
    lastSampleMs = nowMs;
    return true;
}

bool isCrosshairFlagActive(std::uint32_t flags) noexcept {
    // Mirrors SDECrosshair::vtable[13] (0x004400E9..0x00440104).
    return (flags & kCrosshairFlagActive) != 0u;
}

int WeaponScopeState::loadScope() noexcept {
    hasScope = true;
    return 1;
}

bool WeaponScopeState::useScope(bool enable) noexcept {
    if (weaponState == kWeaponScopeCancelStateA || weaponState == kWeaponScopeCancelStateB) {
        zoomed = false;
    }
    if (!hasScope) {
        return false;
    }
    zoomed = enable;
    if (weaponState == kWeaponScopeCancelStateA || weaponState == kWeaponScopeCancelStateB) {
        zoomed = false;
    }
    return zoomed || !enable;
}

void WeaponScopeState::setWeaponState(int state) noexcept {
    weaponState = state;
    if (weaponState == kWeaponScopeCancelStateA || weaponState == kWeaponScopeCancelStateB) {
        zoomed = false;
    }
}

void OpticsState::setBaseFovDeg(float fovDeg) noexcept {
    if (!std::isfinite(fovDeg)) return;
    baseFovDeg_ = std::clamp(fovDeg, 10.0f, 120.0f);
    scopeFovDeg_ = std::clamp(scopeFovDeg_, 2.0f, baseFovDeg_);
}

void OpticsState::setBinoc(bool enabled, bool nightVision) noexcept {
    if (!enabled) {
        if (isBinocActive()) {
            mode_ = OpticsMode::None;
        }
        return;
    }
    mode_ = nightVision ? OpticsMode::NightVisionBinocs : OpticsMode::Binoculars;
    scopeFovDeg_ = std::clamp(static_cast<float>(baseFovDeg_ / kBinocDefaultZoom), 2.0f, baseFovDeg_);
}

void OpticsState::setThermal(bool enabled) noexcept {
    if (!enabled) {
        if (isThermalActive()) {
            mode_ = OpticsMode::None;
        }
        return;
    }
    mode_ = OpticsMode::ThermalOptics;
    scopeFovDeg_ = std::clamp(static_cast<float>(baseFovDeg_ / kBinocDefaultZoom), 2.0f, baseFovDeg_); // PLACEHOLDER: pending PrimalPrey.exe parity
}

void OpticsState::setScope(bool enabled, int scopeIndex) noexcept {
    if (!enabled) {
        if (isScopeActive()) {
            mode_ = OpticsMode::None;
        }
        return;
    }
    if (!hasScopeLoaded_) {
        return;
    }
    if (weaponState_ == kWeaponScopeCancelStateA || weaponState_ == kWeaponScopeCancelStateB) {
        if (isScopeActive()) {
            mode_ = OpticsMode::None;
        }
        return;
    }
    mode_ = OpticsMode::Scope;
    scopeIndex_ = std::max(0, scopeIndex);
}

void OpticsState::setScopeFovDeg(float fovDeg) noexcept {
    if (!std::isfinite(fovDeg)) return;
    scopeFovDeg_ = std::clamp(fovDeg, 2.0f, baseFovDeg_);
    scopeFovInt_ = static_cast<int>(scopeFovDeg_);
}

void OpticsState::setScopeFovInt(int fovInt) noexcept {
    // Grounded in SDECrosshair::vtable[2] (0x00441236..0x0044123F):
    // stores the raw atoi() result into [this + 0xc8].
    scopeFovInt_ = fovInt;
    scopeFovDeg_ = std::clamp(static_cast<float>(fovInt), 2.0f, baseFovDeg_);
}

void OpticsState::setScopeIndex(int scopeIndex) noexcept {
    scopeIndex_ = std::max(0, scopeIndex);
}

void OpticsState::setWeaponState(int state) noexcept {
    weaponState_ = state;
    if ((weaponState_ == kWeaponScopeCancelStateA || weaponState_ == kWeaponScopeCancelStateB) &&
        isScopeActive()) {
        mode_ = OpticsMode::None;
    }
}

void OpticsState::loadScope() noexcept {
    hasScopeLoaded_ = true;
}

void OpticsState::unloadScope() noexcept {
    hasScopeLoaded_ = false;
    if (isScopeActive()) {
        mode_ = OpticsMode::None;
    }
}

void OpticsState::clearOptics() noexcept {
    mode_ = OpticsMode::None;
}

void OpticsState::setTargetTelemetry(bool hasTarget,
                                     std::string dinoName,
                                     float distanceMeters,
                                     float bearingDeg) {
    hasTarget_ = hasTarget;
    targetDinoName_ = hasTarget ? std::move(dinoName) : std::string{};
    targetDistanceMeters_ = (hasTarget && std::isfinite(distanceMeters))
        ? std::clamp(distanceMeters, 0.0f, kBinocMaxRangeMeters)
        : 0.0f;
    targetBearingDeg_ = hasTarget ? normalizeAngleDeg(bearingDeg) : 0.0f;
}

bool OpticsState::executeConsoleCommand(std::string_view command, std::string* outMessage) {
    if (command.find_first_of("\r\n") != std::string_view::npos) {
        if (outMessage) *outMessage = "Single-line optics command required.";
        return false;
    }
    const auto tokens = splitTokens(command);
    if (tokens.empty()) {
        if (outMessage) *outMessage = "Usage: <optics command> [args]";
        return false;
    }
    const std::string cmd = toLowerAscii(tokens[0]);

    if (cmd == "setbinoc") {
        if (tokens.size() < 2 || tokens.size() > 3) {
            if (outMessage) *outMessage = "Usage: setbinoc <0|1|on|off> [nightvision|0|1]";
            return false;
        }
        bool on = false;
        if (!parseBoolInt(tokens[1], on)) {
            if (outMessage) *outMessage = "Usage: setbinoc <0|1|on|off> [nightvision|0|1]";
            return false;
        }
        bool nv = false;
        if (tokens.size() == 3) {
            if (!parseBoolInt(tokens[2], nv)) {
                if (toLowerAscii(tokens[2]) == "nightvision") {
                    nv = true;
                } else {
                    if (outMessage) *outMessage = "Usage: setbinoc <0|1|on|off> [nightvision|0|1]";
                    return false;
                }
            }
        }
        setBinoc(on, nv);
        if (outMessage) *outMessage = std::string("optics=") + opticsModeName(mode_);
        return true;
    }

    if (cmd == "setscope") {
        if (tokens.size() < 2 || tokens.size() > 3) {
            if (outMessage) *outMessage = "Usage: setscope <0|1|on|off> [index]";
            return false;
        }
        bool on = false;
        if (!parseBoolInt(tokens[1], on)) {
            if (outMessage) *outMessage = "Usage: setscope <0|1|on|off> [index]";
            return false;
        }
        int idx = scopeIndex_;
        if (tokens.size() == 3 && !parseInt(tokens[2], idx)) {
            if (outMessage) *outMessage = "Usage: setscope <0|1|on|off> [index]";
            return false;
        }
        setScope(on, idx);
        if (outMessage) *outMessage = std::string("optics=") + opticsModeName(mode_);
        return true;
    }

    if (cmd == "setscopefov") {
        if (tokens.size() != 2) {
            if (outMessage) *outMessage = "Usage: setscopefov <fovInt>";
            return false;
        }
        // SDECrosshair::vtable[2] (0x00441204..0x0044123F, str=0x005F1D9C):
        // calls atoi() via [0x5c07a8] and stores the int32 result at [this + 0xc8].
        const int fovInt = std::atoi(tokens[1].c_str());
        setScopeFovInt(fovInt);
        if (outMessage) *outMessage = std::string("optics=") + opticsModeName(mode_);
        return true;
    }

    if (cmd == "usebinoculars") {
        if (tokens.size() > 2) {
            if (outMessage) *outMessage = "Usage: usebinoculars [0|1|on|off]";
            return false;
        }
        bool on = !isBinocActive();
        if (tokens.size() == 2 && !parseBoolInt(tokens[1], on)) {
            if (outMessage) *outMessage = "Usage: usebinoculars [0|1|on|off]";
            return false;
        }
        setBinoc(on, false);
        if (outMessage) *outMessage = std::string("optics=") + opticsModeName(mode_);
        return true;
    }

    if (cmd == "usenightvision") {
        if (tokens.size() > 2) {
            if (outMessage) *outMessage = "Usage: usenightvision [0|1|on|off]";
            return false;
        }
        bool on = !isNightVisionActive();
        if (tokens.size() == 2 && !parseBoolInt(tokens[1], on)) {
            if (outMessage) *outMessage = "Usage: usenightvision [0|1|on|off]";
            return false;
        }
        setBinoc(on, on);
        if (outMessage) *outMessage = std::string("optics=") + opticsModeName(mode_);
        return true;
    }

    if (cmd == "usethermal") {
        if (tokens.size() > 2) {
            if (outMessage) *outMessage = "Usage: usethermal [0|1|on|off]";
            return false;
        }
        bool on = !isThermalActive();
        if (tokens.size() == 2 && !parseBoolInt(tokens[1], on)) {
            if (outMessage) *outMessage = "Usage: usethermal [0|1|on|off]";
            return false;
        }
        setThermal(on);
        if (outMessage) *outMessage = std::string("optics=") + opticsModeName(mode_);
        return true;
    }

    if (cmd == "loadscope") {
        if (tokens.size() != 1) {
            if (outMessage) *outMessage = "Usage: loadscope";
            return false;
        }
        loadScope();
        if (outMessage) *outMessage = std::string("optics=") + opticsModeName(mode_);
        return true;
    }

    if (cmd == "usescope") {
        if (tokens.size() > 2) {
            if (outMessage) *outMessage = "Usage: usescope [0|1|on|off] (requires loaded scope)";
            return false;
        }
        bool on = !isScopeActive();
        if (tokens.size() == 2 && !parseBoolInt(tokens[1], on)) {
            if (outMessage) *outMessage = "Usage: usescope [0|1|on|off] (requires loaded scope)";
            return false;
        }
        if (on && !hasScopeLoaded_) {
            if (outMessage) *outMessage = "usescope requires loaded scope";
            return false;
        }
        setScope(on, scopeIndex_);
        if (outMessage) *outMessage = std::string("optics=") + opticsModeName(mode_);
        return true;
    }

    if (cmd == "unusescope") {
        if (tokens.size() != 1) {
            if (outMessage) *outMessage = "Usage: unusescope";
            return false;
        }
        setScope(false, scopeIndex_);
        if (outMessage) *outMessage = std::string("optics=") + opticsModeName(mode_);
        return true;
    }

    if (cmd == "cl_scopeindex") {
        if (tokens.size() != 2) {
            if (outMessage) *outMessage = "Usage: cl_scopeindex <int>";
            return false;
        }
        int idx = 0;
        if (!parseInt(tokens[1], idx)) {
            if (outMessage) *outMessage = "Usage: cl_scopeindex <int>";
            return false;
        }
        setScopeIndex(idx);
        if (outMessage) *outMessage = "cl_scopeindex=" + std::to_string(scopeIndex_);
        return true;
    }

    if (outMessage) *outMessage = "Unknown optics command: " + cmd;
    return false;
}

float OpticsState::effectiveFovDeg() const noexcept {
    if (mode_ == OpticsMode::None) return baseFovDeg_;
    if (isBinocActive()) {
        return std::clamp(static_cast<float>(baseFovDeg_ / kBinocDefaultZoom), 2.0f, baseFovDeg_);
    }
    return std::clamp(scopeFovDeg_, 2.0f, baseFovDeg_);
}

float OpticsState::effectiveZoomFactor() const noexcept {
    const float eff = effectiveFovDeg();
    if (!(eff > 0.0f)) return kBinocUnitScale;
    return baseFovDeg_ / eff;
}

ReticleMode OpticsState::activeReticleMode() const noexcept {
    if (isBinocActive()) return ReticleMode::Binoculars;
    if (isScopeActive()) return ReticleMode::Scope;
    return ReticleMode::Default;
}

void OpticsState::syncScreenState(HudScreenState& screens, float viewportW) const {
    screens.setBinocVisible(isBinocActive(), viewportW);
    if (showsWeapon()) {
        screens.show(ScreenLayoutSlot::HudWeapon);
    } else {
        screens.hide(ScreenLayoutSlot::HudWeapon);
    }
}

void OpticsState::applyToSnapshot(HudSnapshot& snapshot) const {
    snapshot.reticleMode = activeReticleMode();
    if (isBinocActive() || isScopeActive()) {
        snapshot.binocTarget.active = true;
        snapshot.binocTarget.targetName = hasTarget_ ? targetDinoName_ : "";
        snapshot.binocTarget.distanceMeters = hasTarget_ ? targetDistanceMeters_ : 0.0f;
        snapshot.binocTarget.bearingDeg = hasTarget_ ? targetBearingDeg_ : 0.0f;
        snapshot.binocTarget.zoomFactor = effectiveZoomFactor();
        snapshot.binocTarget.weightLbs = hasTarget_ ? targetWeightLbs_ : 0.0f;
        snapshot.binocTarget.gender = hasTarget_ ? targetGender_ : std::string{};
    } else {
        snapshot.binocTarget.active = false;
        snapshot.binocTarget.targetName.clear();
        snapshot.binocTarget.distanceMeters = 0.0f;
        snapshot.binocTarget.bearingDeg = 0.0f;
        snapshot.binocTarget.zoomFactor = 1.0f;
    }
}

OpticsOverlayLayout OpticsState::buildOverlayLayout(float viewportW,
                                                    float viewportH,
                                                    const BitmapFontMetrics& font) const {
    OpticsOverlayLayout out;
    out.mode = mode_;
    if (mode_ == OpticsMode::None || !std::isfinite(viewportW) || !std::isfinite(viewportH) ||
        viewportW <= 0.0f || viewportH <= 0.0f) {
        return out;
    }

    const HudScreenAnchors anchors = computeHudScreenAnchors(viewportW, viewportH);
    out.anchorRect = anchors.binocInfo;

    const std::uint8_t overlayAlpha =
        static_cast<std::uint8_t>(std::clamp(kBinocOverlayAlphaScale * 255.0f, 0.0f, 255.0f));

    if (isThermalActive()) {
        HudSpriteCommand overlay;
        overlay.id = "optics_thermal_overlay";
        overlay.textureStem = kThermalOverlayStem;
        overlay.rect = HudRect{0.0f, 0.0f, viewportW, viewportH};
        overlay.tint = HudColorRgba{255, 160, 64, overlayAlpha}; // PLACEHOLDER: pending PrimalPrey.exe parity
        overlay.blend = CrosshairBlendMode::AlphaBlend;
        overlay.layer = 4;
        out.sprites.push_back(std::move(overlay));
    } else if (isBinocActive() || isScopeActive()) {
        const float w43 = viewportH * (4.0f / 3.0f);
        const bool pillarbox = (viewportW > w43 + 1.0f);
        const float centerX = pillarbox ? ((viewportW - w43) * 0.5f) : 0.0f;
        const float centerW = pillarbox ? w43 : viewportW;

        HudSpriteCommand overlay;
        if (isBinocActive()) {
            overlay.id = isNightVisionActive() ? "optics_nightvision_overlay" : "optics_binoculars_overlay";
            overlay.textureStem = kBinocularsOverlayStem;
            overlay.tint = isNightVisionActive()
                ? HudColorRgba{96, 255, 112, overlayAlpha}
                : HudColorRgba{255, 255, 255, overlayAlpha};
            overlay.blend = isNightVisionActive()
                ? CrosshairBlendMode::Multiply
                : CrosshairBlendMode::AlphaBlend;
        } else {
            overlay.id = "optics_scope_overlay";
            overlay.textureStem = kScopeOverlayStem;
            overlay.tint = HudColorRgba{255, 255, 255, 255};
            overlay.blend = CrosshairBlendMode::AlphaBlend;
        }
        overlay.rect = HudRect{centerX, 0.0f, centerW, viewportH};
        overlay.layer = 4;
        out.sprites.push_back(std::move(overlay));

        if (pillarbox) {
            HudSpriteCommand leftBar;
            leftBar.id = "optics_pillarbox_left";
            leftBar.rect = HudRect{0.0f, 0.0f, centerX, viewportH};
            leftBar.tint = HudColorRgba{0, 0, 0, 255};
            leftBar.blend = CrosshairBlendMode::AlphaBlend;
            leftBar.layer = 4;
            out.sprites.push_back(std::move(leftBar));

            HudSpriteCommand rightBar;
            rightBar.id = "optics_pillarbox_right";
            rightBar.rect = HudRect{centerX + centerW, 0.0f, viewportW - (centerX + centerW), viewportH};
            rightBar.tint = HudColorRgba{0, 0, 0, 255};
            rightBar.blend = CrosshairBlendMode::AlphaBlend;
            rightBar.layer = 4;
            out.sprites.push_back(std::move(rightBar));
        }
    }

    // Telemetry lines anchored in binocinfo region.
    // Exact line spacing/padding pending PrimalPrey.exe parity.
    const float safeLineSpacing =
        (std::isfinite(font.lineSpacing) && font.lineSpacing > 0.0f)
            ? font.lineSpacing
            : 14.0f;
    const double lineStep = std::max(14.0, static_cast<double>(safeLineSpacing)); // PLACEHOLDER: pending PrimalPrey.exe parity
    const float tx = clampToFloat(static_cast<double>(out.anchorRect.x) + 8.0);
    double ty = static_cast<double>(out.anchorRect.y) + 6.0;
    const HudColorRgba textColor = isNightVisionActive()
        ? HudColorRgba{140, 255, 140, 255}
        : isThermalActive()
            ? HudColorRgba{255, 200, 120, 255} // PLACEHOLDER: pending PrimalPrey.exe parity
            : HudColorRgba{230, 240, 220, 255};

    auto pushLine = [&](std::string id, std::string text) {
        HudTextCommand cmd;
        cmd.id = std::move(id);
        cmd.text = std::move(text);
        cmd.x = tx;
        cmd.y = clampToFloat(ty);
        cmd.scale = 1.0f;
        cmd.color = textColor;
        cmd.layer = 12;
        out.texts.push_back(std::move(cmd));
        ty += lineStep;
    };

    const std::string zoomLine =
        std::string(opticsModeName(mode_)) + " " +
        formatOneDecimal(effectiveZoomFactor()) + "x (FOV " +
        formatZeroDecimal(effectiveFovDeg()) + ")";
    pushLine("optics_zoom", zoomLine);

    if (hasTarget_) {
        std::string targetLine = targetDinoName_.empty() ? "Unknown" : targetDinoName_;
        pushLine("optics_target", targetLine);

        std::string rangeLine =
            formatZeroDecimal(targetDistanceMeters_) + "m  " +
            formatZeroDecimal(targetBearingDeg_) + " deg " +
            windDirectionCardinal(targetBearingDeg_);
        pushLine("optics_range", rangeLine);
    }

    return out;
}

} // namespace pp::hud
