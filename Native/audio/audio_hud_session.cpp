#include "audio/audio_hud_session.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <sstream>

namespace pp::audio {

namespace {

std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::vector<std::string_view> splitTokens(std::string_view sv) {
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < sv.size()) {
        while (i < sv.size() && std::isspace(static_cast<unsigned char>(sv[i]))) ++i;
        const std::size_t start = i;
        while (i < sv.size() && !std::isspace(static_cast<unsigned char>(sv[i]))) ++i;
        if (i > start) {
            tokens.push_back(sv.substr(start, i - start));
        }
    }
    return tokens;
}

float computeSfxAreaGain(const SoundRuntime& sound,
                         const pp::hud::AreaLimitations* areaLimitations,
                         float baseScale = 1.0f) noexcept {
    const float safeScale = (std::isfinite(baseScale) && baseScale > 0.0f) ? baseScale : 0.0f;
    const float rawBus = sound.buses().effectiveGain(AudioBus::Sfx);
    const float safeBus = (std::isfinite(rawBus) && rawBus > 0.0f) ? rawBus : 0.0f;
    float gain = safeScale * safeBus;
    if (areaLimitations && areaLimitations->valid) {
        const float pct = areaLimitations->soundPct;
        const float clamped = !(pct > 0.0f) ? 0.0f : (pct > 100.0f ? 100.0f : pct);
        gain *= clamped * 0.01f;
    }
    if (!std::isfinite(gain) || !(gain > 0.0f)) {
        return 0.0f;
    }
    return gain > 1.0f ? 1.0f : gain;
}

std::uint8_t floatToByte(float v) noexcept {
    if (!(v > 0.0f)) {
        return 0;
    }
    const float clamped = v > 1.0f ? 1.0f : v;
    return static_cast<std::uint8_t>(std::lround(clamped * 255.0f));
}

Vec3 sanitizeVec3(const Vec3& v) noexcept {
    return Vec3{
        std::isfinite(v.x) ? v.x : 0.0f,
        std::isfinite(v.y) ? v.y : 0.0f,
        std::isfinite(v.z) ? v.z : 0.0f,
    };
}

} // namespace

float computePlayerHurtFlashAlpha(const PlayerHurtFlashParams& flash,
                                  float remainingSec) noexcept {
    if (!std::isfinite(remainingSec) || !std::isfinite(flash.durationOrScale) ||
        !std::isfinite(flash.alpha) || remainingSec <= 0.0f ||
        flash.durationOrScale <= 0.0f || flash.alpha <= 0.0f) {
        return 0.0f;
    }
    const float t = std::clamp(remainingSec / flash.durationOrScale, 0.0f, 1.0f);
    return std::clamp(flash.alpha * t, 0.0f, 1.0f);
}

pp::hud::HudSpriteCommand buildPlayerHurtFlashOverlay(const PlayerHurtFlashParams& flash,
                                                      float remainingSec,
                                                      float viewportWidth,
                                                      float viewportHeight) {
    pp::hud::HudSpriteCommand cmd{};
    cmd.id = "player_hurt_flash";
    cmd.rect = pp::hud::HudRect{
        0.0f,
        0.0f,
        (std::isfinite(viewportWidth) && viewportWidth > 0.0f) ? viewportWidth : 0.0f,
        (std::isfinite(viewportHeight) && viewportHeight > 0.0f) ? viewportHeight : 0.0f,
    };
    const float alpha = computePlayerHurtFlashAlpha(flash, remainingSec);
    cmd.tint = pp::hud::HudColorRgba{
        floatToByte(flash.r),
        floatToByte(flash.g),
        floatToByte(flash.b),
        floatToByte(alpha),
    };
    cmd.blend = pp::hud::CrosshairBlendMode::AlphaBlend;
    cmd.layer = 50;
    return cmd;
}

bool AudioHudSession::loadCorpus(const std::filesystem::path& audioDir,
                                 const std::filesystem::path& scriptsDir,
                                 const std::filesystem::path& stxDir,
                                 std::vector<std::string>* errors) {
    const bool audioOk = sound_.loadCorpus(audioDir, scriptsDir, errors);
    const bool hudOk = hud_.loadCatalog(stxDir, errors);
    return audioOk && hudOk;
}

AudioHudStepResult AudioHudSession::step(const pp::hud::HudSnapshot& snapshot,
                                         double dtSec,
                                         const pp::hud::HudRuntimeInputs& hudInputs,
                                         const HudAudioTriggers& audioTriggers,
                                         float eyeHeight,
                                         IAudioBackend* liveTarget) {
    AudioHudStepResult out{};
    ++stats_.stepCalls;

    if (std::isfinite(dtSec) && dtSec > 0.0) {
        if (playerHurtFlashRemainingSec_ > 0.0f) {
            const double rem = static_cast<double>(playerHurtFlashRemainingSec_) - dtSec;
            playerHurtFlashRemainingSec_ = rem > 0.0 ? static_cast<float>(rem) : 0.0f;
            if (playerHurtFlashRemainingSec_ == 0.0f) {
                playerHurtFlash_ = PlayerHurtFlashParams{};
            }
        }
        if (playerStunTimerSec_ > 0.0f) {
            const double rem = static_cast<double>(playerStunTimerSec_) - dtSec;
            playerStunTimerSec_ = rem > 0.0 ? static_cast<float>(rem) : 0.0f;
        }
        if (lastItemUsedDialogMs_ > 0u) {
            itemUsedDialogAccumMs_ += dtSec * 1000.0;
            if (itemUsedDialogAccumMs_ >= static_cast<double>(lastItemUsedDialogMs_)) {
                lastItemUsedDialogMs_ = 0u;
                lastItemUsedDialogKey_ = nullptr;
                itemUsedDialogAccumMs_ = 0.0;
            } else if (itemUsedDialogAccumMs_ >= 1.0) {
                const auto wholeMs = static_cast<std::uint32_t>(itemUsedDialogAccumMs_);
                lastItemUsedDialogMs_ -= wholeMs;
                itemUsedDialogAccumMs_ -= static_cast<double>(wholeMs);
            }
        }
    }

    const bool playerDeadByState = isPlayerDead();
    const bool playerAlive = snapshot.vitals.health > 0.0f && !playerDeadByState;

    // When playerAnimState_ is already dead but the caller passes a stale
    // snapshot.vitals.health > 0, synthesize health=0 and suppress edge triggers
    // for BOTH HudRuntime and SoundRuntime so HUD state, queued equipment/callbox
    // events, and audio triggers stay consistent on death.
    pp::hud::HudSnapshot deadSnapshot{};
    const pp::hud::HudSnapshot& effectiveSnapshot = [&]() -> const pp::hud::HudSnapshot& {
        if (playerDeadByState && snapshot.vitals.health > 0.0f) {
            deadSnapshot = snapshot;
            deadSnapshot.vitals.health = 0.0f;
            return deadSnapshot;
        }
        return snapshot;
    }();

    if (!playerAlive) {
        if (lastItemUsedDialogMs_ > 0u) {
            lastItemUsedDialogMs_ = 0u;
            lastItemUsedDialogKey_ = nullptr;
        }
        itemUsedDialogAccumMs_ = 0.0;
        playerHurtFlash_ = PlayerHurtFlashParams{};
        playerHurtFlashRemainingSec_ = 0.0f;
        playerStunTimerSec_ = 0.0f;
        sound_.scheduler().clear();
    }

    out.hudFrame = hud_.update(effectiveSnapshot, dtSec, hudInputs);

    // Sync listener, AreaLimitations, HUD edge triggers, scheduler, and emitters.
    if (!playerAlive) {
        out.soundEvents = sound_.update(effectiveSnapshot, dtSec, HudAudioTriggers{}, eyeHeight, liveTarget);
    } else {
        out.soundEvents = sound_.update(effectiveSnapshot, dtSec, audioTriggers, eyeHeight, liveTarget);
    }
    stats_.dispatchedSoundEvents += out.soundEvents.size();

    // Forward queued usestasismine equipment cue when alive.
    // (usebait has no dedicated .wav in verify-1215/corpus/audio.)
    if (!playerAlive) {
        sound_.stopCallBoxLoop();
        sound_.stopWeaponLoop();
    }
    if (playerAlive && !out.hudFrame.equipmentUseEvents.empty()) {
        for (const pp::hud::EquipmentUseKind kind : out.hudFrame.equipmentUseEvents) {
            if (kind == pp::hud::EquipmentUseKind::StasisMine && sound_.soundEnabled()) {
                SpatialSoundParams params{};
                params.position = sound_.listener().position;
                params.baseGain = computeSfxAreaGain(sound_, &snapshot.areaLimitations, 0.9f);
                const CuePlayResult res = playCueAt(
                    sound_.backend(), sound_.bank(), sound_.cues(),
                    kWeaponCueStasisMine, sound_.listener(), params);
                if (res.ok()) {
                    out.soundEvents.push_back(res);
                    ++stats_.dispatchedSoundEvents;
                    ++stats_.forwardedEquipmentEvents;
                }
            }
        }
    }

    // Tick armed stasis mine periodic beep cue ("ws-mine-beep", VA 0x005F21A8)
    // emitted from the mine's deployed 3D world position.
    if (stasisMine_.handle != 0u && playerAlive && std::isfinite(dtSec) && dtSec > 0.0 &&
        dtSec <= static_cast<double>(std::numeric_limits<float>::max())) {
        const float dtF = static_cast<float>(dtSec);
        stasisMineBeepTimerSec_ += dtF;
        if (stasisMineBeepTimerSec_ >= kStasisMineBeepIntervalSec) {
            stasisMineBeepTimerSec_ -= kStasisMineBeepIntervalSec;
            if (stasisMineBeepTimerSec_ >= kStasisMineBeepIntervalSec) {
                stasisMineBeepTimerSec_ = 0.0f;
            }
            if (sound_.soundEnabled()) {
                SpatialSoundParams params{};
                params.position = stasisMinePosition_;
                params.baseGain = computeSfxAreaGain(sound_, &snapshot.areaLimitations, 0.8f);
                const CuePlayResult res = playCueAt(
                    sound_.backend(), sound_.bank(), sound_.cues(),
                    kWeaponCueMineBeep, sound_.listener(), params);
                if (res.ok()) {
                    out.soundEvents.push_back(res);
                    ++stats_.dispatchedSoundEvents;
                    ++stats_.stasisMineBeeps;
                }
            }
        }
    }

    // Forward callbox audio events drained by HudRuntime through SoundRuntime.
    // When the player is dead (health <= 0 or dead SPlayer anim state), only
    // forward LoopStop so queued LoopStart/Roar/Switch events cannot restart
    // equipment audio after death.
    if (!out.hudFrame.callBoxAudioEvents.empty()) {
        if (!playerAlive) {
            std::vector<pp::hud::CallBoxAudioEvent> stopOnly;
            for (const auto& ev : out.hudFrame.callBoxAudioEvents) {
                if (ev.kind == pp::hud::CallBoxAudioEventKind::LoopStop) {
                    stopOnly.push_back(ev);
                }
            }
            if (!stopOnly.empty()) {
                out.callBoxSoundEvents = sound_.dispatchCallBoxEvents(stopOnly);
                stats_.forwardedCallBoxEvents += stopOnly.size();
            }
        } else {
            out.callBoxSoundEvents = sound_.dispatchCallBoxEvents(out.hudFrame.callBoxAudioEvents);
            stats_.forwardedCallBoxEvents += out.hudFrame.callBoxAudioEvents.size();
        }
    }

    out.hurtFlashRemainingSec = playerHurtFlashRemainingSec_;
    out.hurtFlashAlpha = computePlayerHurtFlashAlpha(playerHurtFlash_, playerHurtFlashRemainingSec_);
    if (out.hurtFlashAlpha > 0.0f) {
        out.hasHurtFlashOverlay = true;
        out.hurtFlashOverlay = buildPlayerHurtFlashOverlay(
            playerHurtFlash_,
            playerHurtFlashRemainingSec_,
            hud_.config().viewportWidth,
            hud_.config().viewportHeight);
    }
    out.stunTimerSec = playerStunTimerSec_;
    out.itemUsedDialogKey = lastItemUsedDialogKey_;
    out.itemUsedDialogMs = lastItemUsedDialogMs_;
    out.playerAlive = playerAlive;
    return out;
}

AudioHudPlayerHitResult AudioHudSession::applyPlayerProjectileHit(
    float currentHealth,
    bool invulnerable,
    float rawProjectileDamage,
    int damageType,
    bool hasActiveEquipment,
    int attackerKind,
    int randomValue,
    const pp::hud::AreaLimitations* areaLimitations) {
    AudioHudPlayerHitResult out{};
    const int curState = static_cast<int>(playerAnimState_);
    out.damage = evaluatePlayerProjectileDamage(
        currentHealth, curState, invulnerable, rawProjectileDamage, damageType);
    if (!out.damage.applied) {
        return out;
    }

    ++stats_.playerDamageHits;
    if (out.damage.halvedAndStunned) {
        playerStunTimerSec_ = out.damage.stunTimerSec;
    }

    const float gain = computeSfxAreaGain(sound_, areaLimitations, 1.0f);

    if (out.damage.triggeredDeath) {
        out.death = planPlayerDeathReaction(curState, attackerKind);
        if (out.death.applied) {
            playerAnimState_ = out.death.state;
            if (out.death.clearActiveTimer) {
                playerStunTimerSec_ = 0.0f;
                playerHurtFlash_ = PlayerHurtFlashParams{};
                playerHurtFlashRemainingSec_ = 0.0f;
                lastItemUsedDialogMs_ = 0u;
                lastItemUsedDialogKey_ = nullptr;
                itemUsedDialogAccumMs_ = 0.0;
            }
            sound_.stopCallBoxLoop();
            sound_.stopWeaponLoop();
            sound_.scheduler().clear();
            sound_.resetHudDispatcher();
            if (sound_.soundEnabled() && !out.death.soundSlots.empty()) {
                out.soundEvents = dispatchPlayerSoundSlots(
                    sound_.backend(), sound_.bank(), sound_.cues(),
                    out.death.soundSlots, sound_.listener(), gain);
                stats_.dispatchedSoundEvents += out.soundEvents.size();
            }
        }
        return out;
    }

    out.hurt = planPlayerHurtReaction(
        out.damage.newHealth, curState, hasActiveEquipment, randomValue);
    if (out.hurt.applied) {
        playerAnimState_ = out.hurt.state;
        if (out.hurt.triggerFlashAndPain) {
            playerHurtFlash_ = out.hurt.flash;
            playerHurtFlashRemainingSec_ = out.hurt.flash.durationOrScale;
            if (sound_.soundEnabled()) {
                const std::vector<PlayerSoundSlot> slots{out.hurt.painSlot};
                out.soundEvents = dispatchPlayerSoundSlots(
                    sound_.backend(), sound_.bank(), sound_.cues(),
                    slots, sound_.listener(), gain);
                stats_.dispatchedSoundEvents += out.soundEvents.size();
            }
        }
    }
    return out;
}

PlayerPostureResult AudioHudSession::requestPlayerPosture(
    PlayerAnimState requestedState) noexcept {
    const PlayerPostureResult res =
        planPlayerPostureTransition(static_cast<int>(playerAnimState_), requestedState);
    if (res.applied) {
        playerAnimState_ = res.state;
    }
    return res;
}

pp::hud::PlayerCollisionToastPlan AudioHudSession::applyPlayerCollisionToast(
    std::uint32_t collisionFlags,
    bool terrainOutOfBounds,
    bool outOfBoundsActive) noexcept {
    lastCollisionToast_ =
        pp::hud::planPlayerCollisionToast(collisionFlags, terrainOutOfBounds, outOfBoundsActive);
    if (lastCollisionToast_.showOutOfBoundsToast) {
        ++stats_.collisionToastsShown;
    }
    return lastCollisionToast_;
}

PlayerMessageRoute AudioHudSession::routePlayerMessage(int msgKind, bool handlerHandled) noexcept {
    const PlayerMessageRoute route =
        pp::audio::routePlayerMessage(static_cast<int>(playerAnimState_), msgKind, handlerHandled);
    if (route != PlayerMessageRoute::IgnoredDead) {
        ++stats_.playerMessagesRouted;
    }
    return route;
}

PlayerAttachmentPose AudioHudSession::updatePlayerAttachmentPose(const Vec3& basePosition,
                                                                 const Vec3& baseRotationDeg,
                                                                 const Vec3& attachOffset,
                                                                 const Vec3& attachRotationRad,
                                                                 float height,
                                                                 float scale) noexcept {
    lastAttachmentPose_ = computePlayerAttachmentPose(
        basePosition, baseRotationDeg, attachOffset, attachRotationRad, height, scale);
    return lastAttachmentPose_;
}

PlayerEquipFrameStep AudioHudSession::stepPlayerEquipAnimation(int activeEquipIndex,
                                                               bool loopEnabled,
                                                               int frameCount) noexcept {
    if (isPlayerDead()) {
        return PlayerEquipFrameStep{false, playerEquipFrame_, false};
    }
    const PlayerEquipFrameStep step = stepPlayerEquipAnimationFrame(
        activeEquipIndex, loopEnabled, playerEquipFrame_, frameCount);
    if (step.valid) {
        playerEquipFrame_ = step.nextFrame;
        ++stats_.equipFrameSteps;
    }
    return step;
}

DinoBaitDeployResult AudioHudSession::deployDinoBait(std::uintptr_t handle) noexcept {
    DinoBaitDeployResult out{};
    if (isPlayerDead()) {
        out.newCount = dinoBait_.remainingCount;
        return out;
    }
    out.plan = pp::hud::planDinoBaitDeploy(dinoBait_.remainingCount);
    if (out.plan.allowed) {
        if (out.plan.slotIndex >= 0 &&
            static_cast<std::size_t>(out.plan.slotIndex) < pp::hud::kDinoBaitSlotCount) {
            dinoBait_.slots[static_cast<std::size_t>(out.plan.slotIndex)] = handle;
        }
        dinoBait_.remainingCount -= 1;
        ++stats_.deployablesDeployed;
    }
    out.newCount = dinoBait_.remainingCount;
    return out;
}

StasisMineDeployResult AudioHudSession::deployStasisMine(
    std::uintptr_t handle,
    const pp::hud::AreaLimitations* areaLimitations,
    const Vec3* deployPosition) {
    StasisMineDeployResult out{};
    if (isPlayerDead()) {
        out.newCount = stasisMine_.remainingCount;
        return out;
    }
    out.plan = pp::hud::planStasisMineDeploy(stasisMine_.remainingCount);
    if (out.plan.allowed) {
        stasisMine_.remainingCount = out.plan.nextCount;
        stasisMine_.handle = handle;
        stasisMinePosition_ =
            sanitizeVec3(deployPosition ? *deployPosition : sound_.listener().position);
        stasisMineBeepTimerSec_ = 0.0f;
        ++stats_.deployablesDeployed;
        if (sound_.soundEnabled()) {
            SpatialSoundParams params{};
            params.position = stasisMinePosition_;
            params.baseGain = computeSfxAreaGain(sound_, areaLimitations, 0.9f);
            const CuePlayResult res = playCueAt(
                sound_.backend(), sound_.bank(), sound_.cues(),
                kWeaponCueStasisMine, sound_.listener(), params);
            if (res.ok()) {
                out.soundEvents.push_back(res);
                ++stats_.dispatchedSoundEvents;
            }
        }
    } else if (out.plan.showItemUsedDialog) {
        lastItemUsedDialogKey_ = out.plan.dialogKey;
        lastItemUsedDialogMs_ = out.plan.dialogDurationMs;
        itemUsedDialogAccumMs_ = 0.0;
        ++stats_.itemUsedDialogsShown;
    }
    out.newCount = stasisMine_.remainingCount;
    return out;
}

pp::hud::ReclaimResult AudioHudSession::reclaimDinoBait(std::uintptr_t targetHandle) noexcept {
    if (isPlayerDead()) {
        return pp::hud::ReclaimResult{0, -1, 0u, dinoBait_.remainingCount};
    }
    const pp::hud::ReclaimResult res = pp::hud::reclaimDinoBait(dinoBait_, targetHandle);
    ++stats_.deployablesReclaimed;
    return res;
}

pp::hud::ReclaimResult AudioHudSession::reclaimStasisMine() noexcept {
    if (isPlayerDead()) {
        return pp::hud::ReclaimResult{0, -1, 0u, stasisMine_.remainingCount};
    }
    const pp::hud::ReclaimResult res = pp::hud::reclaimStasisMine(stasisMine_);
    stasisMinePosition_ = Vec3{};
    stasisMineBeepTimerSec_ = 0.0f;
    ++stats_.deployablesReclaimed;
    return res;
}

std::vector<CuePlayResult> AudioHudSession::detonateStasisMine(
    const Vec3& position,
    const pp::hud::AreaLimitations* areaLimitations) {
    std::vector<CuePlayResult> events;
    if (stasisMine_.handle == 0u) {
        return events;
    }
    stasisMine_.handle = 0u;
    stasisMinePosition_ = Vec3{};
    stasisMineBeepTimerSec_ = 0.0f;
    ++stats_.stasisMineDetonations;
    if (sound_.soundEnabled()) {
        SpatialSoundParams params{};
        params.position = sanitizeVec3(position);
        params.baseGain = computeSfxAreaGain(sound_, areaLimitations, 1.0f);
        const CuePlayResult res = playCueAt(
            sound_.backend(), sound_.bank(), sound_.cues(),
            kWeaponCueMineExplosion, sound_.listener(), params);
        if (res.ok()) {
            events.push_back(res);
            ++stats_.dispatchedSoundEvents;
        }
    }
    return events;
}

void AudioHudSession::resetDeployables(int baitCount, int mineCount) noexcept {
    const int safeBait = baitCount > 0 ? baitCount : 0;
    const int safeMine = mineCount > 0 ? mineCount : 0;
    dinoBait_ = pp::hud::DinoBaitReclaimState{safeBait, {}};
    stasisMine_ = pp::hud::StasisMineReclaimState{safeMine, 0u};
    stasisMinePosition_ = Vec3{};
    stasisMineBeepTimerSec_ = 0.0f;
    lastItemUsedDialogKey_ = nullptr;
    lastItemUsedDialogMs_ = 0u;
    itemUsedDialogAccumMs_ = 0.0;
}

bool AudioHudSession::executeConsoleCommand(std::string_view command, std::string* outMessage) {
    const auto tokens = splitTokens(command);
    const bool hasNewline = command.find_first_of("\r\n") != std::string_view::npos;
    if (tokens.empty()) {
        if (outMessage) {
            *outMessage = hasNewline ? "Single-line session command required."
                                     : "Empty command (try: session help)";
        }
        return false;
    }
    const std::string first = toLowerAscii(tokens[0]);
    if (hasNewline) {
        if (first != "mapsound" && first != "mapsoundloop") {
            if (outMessage) {
                *outMessage = "Single-line session command required.";
            }
            return false;
        }
    }
    if (first == "session") {
        if (tokens.size() == 1 ||
            (tokens.size() == 2 && toLowerAscii(tokens[1]) == "status")) {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = formatStatus();
            return true;
        }
        if (tokens.size() == 2) {
            const std::string sub = toLowerAscii(tokens[1]);
            if (sub == "help" || sub == "?") {
                ++stats_.consoleCommands;
                if (outMessage) *outMessage = formatHelp();
                return true;
            }
            if (sub == "stats") {
                ++stats_.consoleCommands;
                if (outMessage) *outMessage = formatStats();
                return true;
            }
            if (sub == "audit") {
                ++stats_.consoleCommands;
                if (outMessage) *outMessage = formatAudit();
                return true;
            }
            if (sub == "reset") {
                reset();
                if (outMessage) *outMessage = "AudioHudSession reset.";
                return true;
            }
            if (outMessage) {
                *outMessage = "Unknown session subcommand: " + sub;
            }
            return false;
        }
        if (outMessage) {
            *outMessage = "Usage: session [status|stats|audit|help|?|reset]";
        }
        return false;
    }
    std::string soundMsg;
    if (sound_.executeConsoleCommand(command, outMessage ? &soundMsg : nullptr)) {
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = std::move(soundMsg);
        return true;
    }
    std::string hudMsg;
    if (hud_.executeConsoleCommand(command, outMessage ? &hudMsg : nullptr)) {
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = std::move(hudMsg);
        return true;
    }
    if (outMessage) {
        const bool soundUnknown =
            soundMsg.empty() ||
            soundMsg.rfind("Unknown audio bus command:", 0) == 0;
        *outMessage = soundUnknown ? std::move(hudMsg) : std::move(soundMsg);
    }
    return false;
}

std::string AudioHudSession::formatStats() const {
    std::ostringstream oss;
    oss << "steps=" << stats_.stepCalls
        << " soundEvents=" << stats_.dispatchedSoundEvents
        << " forwardedCallBox=" << stats_.forwardedCallBoxEvents
        << " forwardedEquip=" << stats_.forwardedEquipmentEvents
        << " dmgHits=" << stats_.playerDamageHits
        << " toasts=" << stats_.collisionToastsShown
        << " msgs=" << stats_.playerMessagesRouted
        << " eqSteps=" << stats_.equipFrameSteps
        << " deployed=" << stats_.deployablesDeployed
        << " reclaimed=" << stats_.deployablesReclaimed
        << " itemUsed=" << stats_.itemUsedDialogsShown
        << " mineBeeps=" << stats_.stasisMineBeeps
        << " mineDet=" << stats_.stasisMineDetonations
        << " pstate=" << static_cast<int>(playerAnimState_)
        << " commands=" << stats_.consoleCommands
        << " hudUpdates=" << hud_.stats().updateCalls
        << " hudCommands=" << hud_.stats().consoleCommands;
    return oss.str();
}

std::string AudioHudSession::formatAudit() const {
    const CueCoverageReport cues = sound_.auditCueCoverage();
    const EmitterAuditReport emitters = sound_.auditEmitters();
    std::ostringstream oss;
    oss << hud_.formatAudit() << "\n"
        << "audioAudit: clips=" << cues.totalClips
        << " bound=" << cues.boundClips
        << " unbound=" << cues.unboundStems.size()
        << " missingCue=" << cues.missingCueStems.size()
        << " complete=" << (cues.complete() ? 1 : 0)
        << " emitters=" << emitters.resolvedEmitters << "/" << emitters.totalEmitters
        << " unresolvedEmitters=" << emitters.unresolvedIds.size();
    return oss.str();
}

std::string AudioHudSession::formatHelp() const {
    return "Session commands:\n"
           " STATUS - Shows combined session, HUD, and sound status\n"
           " STATS - Shows session and HUD runtime counters\n"
           " AUDIT - Audits HUD STX/font readiness and audio cue/emitter coverage\n"
           " HELP - Lists session diagnostic commands\n"
           " RESET - Resets HUD, sound runtime, and session counters\n"
           "Also routes all SOUND ... and HUD ... commands.";
}

std::string AudioHudSession::formatStatus() const {
    std::ostringstream oss;
    oss << "AudioHudSession: " << formatStats()
        << " dead=" << (isPlayerDead() ? 1 : 0)
        << " hurt=" << (isPlayerHurt() ? 1 : 0)
        << " bait=" << dinoBait_.remainingCount
        << " mines=" << stasisMine_.remainingCount
        << " mineArmed=" << (stasisMine_.handle != 0u ? 1 : 0)
        << " stun=" << playerStunTimerSec_
        << " flash=" << playerHurtFlashRemainingSec_
        << " flashAlpha=" << playerHurtFlashAlpha()
        << " itemUsedMs=" << lastItemUsedDialogMs_ << "\n";
    oss << hud_.formatStatus() << "\n";
    oss << sound_.formatSoundStatus();
    return oss.str();
}

void AudioHudSession::resetPlayerLifeState() noexcept {
    playerAnimState_ = PlayerAnimState::Stand;
    playerStunTimerSec_ = 0.0f;
    playerHurtFlash_ = PlayerHurtFlashParams{};
    playerHurtFlashRemainingSec_ = 0.0f;
    lastItemUsedDialogKey_ = nullptr;
    lastItemUsedDialogMs_ = 0u;
    itemUsedDialogAccumMs_ = 0.0;
}

void AudioHudSession::clearPlayerHurtFlash() noexcept {
    playerHurtFlash_ = PlayerHurtFlashParams{};
    playerHurtFlashRemainingSec_ = 0.0f;
}

void AudioHudSession::reset() {
    hud_.reset();
    sound_.reset();
    stats_ = AudioHudSessionStats{};
    resetPlayerLifeState();
    lastCollisionToast_ = pp::hud::PlayerCollisionToastPlan{};
    lastAttachmentPose_ = PlayerAttachmentPose{};
    playerEquipFrame_ = 0;
    resetDeployables();
}

} // namespace pp::audio
