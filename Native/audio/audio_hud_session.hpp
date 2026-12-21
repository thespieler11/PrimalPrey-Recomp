#pragma once

#include "audio/sound_runtime.hpp"
#include "hud/hud_runtime.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace pp::audio {

inline constexpr float kStasisMineBeepIntervalSec = 1.0f; // PLACEHOLDER: pending PrimalPrey.exe parity

struct AudioHudSessionStats {
    std::size_t stepCalls = 0;
    std::size_t forwardedCallBoxEvents = 0;
    std::size_t forwardedEquipmentEvents = 0;
    std::size_t dispatchedSoundEvents = 0;
    std::size_t playerDamageHits = 0;
    std::size_t collisionToastsShown = 0;
    std::size_t playerMessagesRouted = 0;
    std::size_t equipFrameSteps = 0;
    std::size_t deployablesDeployed = 0;
    std::size_t deployablesReclaimed = 0;
    std::size_t itemUsedDialogsShown = 0;
    std::size_t stasisMineBeeps = 0;
    std::size_t stasisMineDetonations = 0;
    std::size_t consoleCommands = 0;
};

struct DinoBaitDeployResult {
    pp::hud::DinoBaitDeployPlan plan{};
    int newCount = 0;
};

struct StasisMineDeployResult {
    pp::hud::StasisMineDeployPlan plan{};
    int newCount = 0;
    std::vector<CuePlayResult> soundEvents;
};

struct AudioHudPlayerHitResult {
    PlayerDamageResult damage{};
    PlayerHurtPlan hurt{};
    PlayerDeathPlan death{};
    std::vector<CuePlayResult> soundEvents;
};

struct AudioHudStepResult {
    pp::hud::HudFrameOutput hudFrame{};
    std::vector<CuePlayResult> soundEvents;
    std::vector<CuePlayResult> callBoxSoundEvents;
    float hurtFlashRemainingSec = 0.0f;
    float hurtFlashAlpha = 0.0f;
    bool hasHurtFlashOverlay = false;
    pp::hud::HudSpriteCommand hurtFlashOverlay{};
    float stunTimerSec = 0.0f;
    const char* itemUsedDialogKey = nullptr;
    std::uint32_t itemUsedDialogMs = 0u;
    bool playerAlive = true;
};

// Pure helpers converting SPlayer::vtable[37] (0x004B669C) hurt flash state
// into normalized alpha [0..flash.alpha] and a full-screen HUD tint overlay.
float computePlayerHurtFlashAlpha(const PlayerHurtFlashParams& flash,
                                  float remainingSec) noexcept;
pp::hud::HudSpriteCommand buildPlayerHurtFlashOverlay(const PlayerHurtFlashParams& flash,
                                                      float remainingSec,
                                                      float viewportWidth,
                                                      float viewportHeight);

// Unified headless M5 Audio + HUD session coordinator tying together:
//   - pp::hud::HudRuntime (reticle, compass/radar, fonts, screens, optics, callbox)
//   - pp::audio::SoundRuntime (bank, cues, listener, emitters, weather, buses)
//
// Each step() advances both runtimes deterministically, routes any drained
// SDECallBox audio events from HudRuntime into SoundRuntime::dispatchCallBoxEvents(),
// and exposes unified console command routing and status reporting.
class AudioHudSession {
public:
    explicit AudioHudSession(IAudioBackend& backend) noexcept : sound_(backend) {}

    // Load WAV corpus + scripts into SoundRuntime and STX metadata into HudRuntime.
    // Attempts both even if one fails so all diagnostics are collected in `errors`.
    bool loadCorpus(const std::filesystem::path& audioDir,
                    const std::filesystem::path& scriptsDir,
                    const std::filesystem::path& stxDir,
                    std::vector<std::string>* errors = nullptr);

    // Advance HUD and Audio by `dtSec` and forward callbox audio events.
    AudioHudStepResult step(const pp::hud::HudSnapshot& snapshot,
                            double dtSec,
                            const pp::hud::HudRuntimeInputs& hudInputs = {},
                            const HudAudioTriggers& audioTriggers = {},
                            float eyeHeight = 0.0f,
                            IAudioBackend* liveTarget = nullptr);

    // Evaluate SPlayer::vtable[27]/[37]/[40] projectile damage, hurt/death state,
    // camera hurt flash, stun timer, loop stop on death, and ordered sound slots.
    AudioHudPlayerHitResult applyPlayerProjectileHit(
        float currentHealth,
        bool invulnerable,
        float rawProjectileDamage,
        int damageType,
        bool hasActiveEquipment = true,
        int attackerKind = 0,
        int randomValue = 0,
        const pp::hud::AreaLimitations* areaLimitations = nullptr);

    // SPlayer::vtable[38]/[39] stand/crouch request gated by isPlayerDeadState().
    PlayerPostureResult requestPlayerPosture(PlayerAnimState requestedState) noexcept;

    // Evaluate SPlayer::vtable[26] collision bitmask priority and out-of-bounds toast.
    pp::hud::PlayerCollisionToastPlan applyPlayerCollisionToast(
        std::uint32_t collisionFlags,
        bool terrainOutOfBounds,
        bool outOfBoundsActive) noexcept;

    // SPlayer::vtable[8] (0x004B0A8F) message dispatch gated by current playerAnimState_.
    PlayerMessageRoute routePlayerMessage(int msgKind, bool handlerHandled) noexcept;

    // SPlayer::vtable[11]/[12] (0x004B5223/0x004B5345) camera/weapon attachment pose.
    PlayerAttachmentPose updatePlayerAttachmentPose(const Vec3& basePosition,
                                                    const Vec3& baseRotationDeg,
                                                    const Vec3& attachOffset,
                                                    const Vec3& attachRotationRad,
                                                    float height,
                                                    float scale) noexcept;

    // SPlayer::vtable[34] (0x004B546C) active equipment animation frame step & wrap.
    PlayerEquipFrameStep stepPlayerEquipAnimation(int activeEquipIndex,
                                                  bool loopEnabled,
                                                  int frameCount) noexcept;

    // Stateful SDEDinoBait / SDEStasisMine deploy & Reclaimer vtable[2]/[4] callbacks.
    DinoBaitDeployResult deployDinoBait(std::uintptr_t handle) noexcept;
    StasisMineDeployResult deployStasisMine(
        std::uintptr_t handle,
        const pp::hud::AreaLimitations* areaLimitations = nullptr,
        const Vec3* deployPosition = nullptr);
    pp::hud::ReclaimResult reclaimDinoBait(std::uintptr_t targetHandle) noexcept;
    pp::hud::ReclaimResult reclaimStasisMine() noexcept;
    std::vector<CuePlayResult> detonateStasisMine(
        const Vec3& position,
        const pp::hud::AreaLimitations* areaLimitations = nullptr);
    void resetDeployables(int baitCount = pp::hud::kDinoBaitMaxCount,
                          int mineCount = 1) noexcept;

    // Route a console command to session diagnostics, SoundRuntime, or HudRuntime.
    // Supported session commands:
    //   "session [status|stats|audit|help|?|reset]"
    // Returns true if handled.
    bool executeConsoleCommand(std::string_view command, std::string* outMessage = nullptr);

    // Combined multi-line diagnostic report of session, HUD, and sound runtimes.
    std::string formatStatus() const;
    std::string formatStats() const;
    std::string formatAudit() const;
    std::string formatHelp() const;

    // Reset HUD state, sound runtime state, and session counters.
    void reset();

    // Clear player death/hurt/stun/flash/dialog state when retrying or starting
    // a new mission without wiping loaded corpus, buses, emitters, or stats.
    void resetPlayerLifeState() noexcept;
    void clearPlayerHurtFlash() noexcept;

    SoundRuntime& sound() noexcept { return sound_; }
    const SoundRuntime& sound() const noexcept { return sound_; }
    pp::hud::HudRuntime& hud() noexcept { return hud_; }
    const pp::hud::HudRuntime& hud() const noexcept { return hud_; }
    const AudioHudSessionStats& stats() const noexcept { return stats_; }
    PlayerAnimState playerAnimState() const noexcept { return playerAnimState_; }
    // SPlayer::vtable[35] (0x004B687E) and vtable[36] (0x004B68D0) queries.
    bool isPlayerDead() const noexcept {
        return isPlayerDeadState(static_cast<int>(playerAnimState_));
    }
    bool isPlayerHurt(bool hasActiveEquipment = true) const noexcept {
        return isPlayerHurtState(static_cast<int>(playerAnimState_), hasActiveEquipment);
    }
    float playerStunTimerSec() const noexcept { return playerStunTimerSec_; }
    const PlayerHurtFlashParams& playerHurtFlash() const noexcept { return playerHurtFlash_; }
    float playerHurtFlashRemainingSec() const noexcept { return playerHurtFlashRemainingSec_; }
    bool isPlayerHurtFlashActive() const noexcept { return playerHurtFlashRemainingSec_ > 0.0f; }
    float playerHurtFlashAlpha() const noexcept {
        return computePlayerHurtFlashAlpha(playerHurtFlash_, playerHurtFlashRemainingSec_);
    }
    const pp::hud::PlayerCollisionToastPlan& lastCollisionToast() const noexcept {
        return lastCollisionToast_;
    }
    const PlayerAttachmentPose& lastAttachmentPose() const noexcept {
        return lastAttachmentPose_;
    }
    int playerEquipFrame() const noexcept { return playerEquipFrame_; }
    const pp::hud::DinoBaitReclaimState& dinoBaitState() const noexcept { return dinoBait_; }
    const pp::hud::StasisMineReclaimState& stasisMineState() const noexcept { return stasisMine_; }
    float stasisMineBeepTimerSec() const noexcept { return stasisMineBeepTimerSec_; }
    const Vec3& stasisMinePosition() const noexcept { return stasisMinePosition_; }
    const char* lastItemUsedDialogKey() const noexcept { return lastItemUsedDialogKey_; }
    std::uint32_t lastItemUsedDialogMs() const noexcept { return lastItemUsedDialogMs_; }

private:
    SoundRuntime sound_;
    pp::hud::HudRuntime hud_{};
    AudioHudSessionStats stats_{};
    PlayerAnimState playerAnimState_ = PlayerAnimState::Stand;
    float playerStunTimerSec_ = 0.0f;
    PlayerHurtFlashParams playerHurtFlash_{};
    float playerHurtFlashRemainingSec_ = 0.0f;
    pp::hud::PlayerCollisionToastPlan lastCollisionToast_{};
    PlayerAttachmentPose lastAttachmentPose_{};
    int playerEquipFrame_ = 0;
    pp::hud::DinoBaitReclaimState dinoBait_{pp::hud::kDinoBaitMaxCount, {}};
    pp::hud::StasisMineReclaimState stasisMine_{1, 0u};
    float stasisMineBeepTimerSec_ = 0.0f;
    Vec3 stasisMinePosition_{};
    const char* lastItemUsedDialogKey_ = nullptr;
    std::uint32_t lastItemUsedDialogMs_ = 0u;
    double itemUsedDialogAccumMs_ = 0.0;
};

} // namespace pp::audio
