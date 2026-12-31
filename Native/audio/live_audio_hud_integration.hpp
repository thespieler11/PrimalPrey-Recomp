#pragma once

#include "audio/audio_hud_session.hpp"
#include "audio/wasapi_backend.hpp"
#include "hud/hud_d3d11_overlay.hpp"
#include "renderer/field_runtime.hpp"

#include <cstddef>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace pp::audio {

// Verified PrimalPrey.exe SDinosaur::PlayRoar (0x0044E40D) juvenile pitch & volume scaling:
//   if (scale < 0.5f): pitch = 2.0f - scale (0x5c1630), volume = 0.85f + 0.15f * scale (0x5c1a20, 0x5c1f68)
//   else:              pitch = 1.0f, volume = 1.0f
struct OriginalDinoRoarPitchVolume {
    float pitch = 1.0f;
    float volume = 1.0f;
};

inline OriginalDinoRoarPitchVolume computeOriginalDinoRoarPitchVolume(float actorScale) noexcept {
    if (std::isfinite(actorScale) && actorScale > 0.0f && actorScale < 0.5f) {
        return OriginalDinoRoarPitchVolume{2.0f - actorScale, 0.85f + 0.15f * actorScale};
    }
    return OriginalDinoRoarPitchVolume{1.0f, 1.0f};
}

// Spawn Time Portal proximity hum & arrival burst tuning (Clint 2026-12-27):
// Must be unmistakably audible anywhere inside the 12m screen-distortion zone and fade smoothly beyond it.
inline constexpr float kSpawnPortalHumBaseGain = 1.00f;
inline constexpr float kSpawnPortalHumMinDist = 10.0f;
inline constexpr float kSpawnPortalHumMaxDist = 45.0f;
inline constexpr float kSpawnPortalArrivalBurstGain = 0.85f;

struct LiveAudioHudConfig {
    bool useWasapiIfAvailable = true;
    std::uint32_t sampleRate = 44100u;
    float viewportWidth = 1024.0f;
    float viewportHeight = 768.0f;
    float playerMaxHealth = kPlayerDefaultMaxHealthRaw;
    float maxAudioDistance = kSoundMaxDistance10000;
    float defaultMinDistance = 4.0f;
    bool enableAmbientLoop = true;
    bool enableWeatherAudio = true;
    bool emitOverlayDrawList = true;
    double dinoVocalActorCooldownSec = 10.0;
    double dinoVocalGlobalCooldownSec = 3.5;
    pp::hud::HudOverlayBuildOptions overlayOptions{};
};

struct LiveAudioHudFrameInputs {
    double dtSec = 1.0 / 60.0;
    bool scopeActive = false;
    bool binocularsActive = false;
    bool nightVisionActive = false;
    bool callboxActive = false;
    std::string callboxText;
    std::string weaponName;
    pp::hud::HudAmmoIcon ammoIcon = pp::hud::HudAmmoIcon::Bullet;
    // Optional energy/charge weapon state matching SDW*::vt[6]() (0x0045F194)
    // for Rail/Shrink/Stasis weapons until FieldTickResult exposes it directly.
    bool weaponChargeMode = false;
    float weaponCharge = 1.0f;
    float windDirDeg = 0.0f;
    float windSpeedMps = 0.0f;
    bool coverScentActive = false;
    float coverScentRemaining = 0.0f;
    std::string weatherElement;
    float weatherIntensity = 0.0f; // normalized [0, 1] or element count passed to weather controller
    bool thunderTrigger = false;
    HudAudioTriggers extraTriggers{};
    pp::hud::HudRuntimeInputs hudInputs{};
};

struct LiveAudioHudStats {
    std::uint64_t framesProcessed = 0u;
    std::uint64_t fieldAudioCuesDispatched = 0u;
    std::uint64_t fieldAudioCuesStopped = 0u;
    std::uint64_t listenerUpdates = 0u;
    std::uint64_t overlayQuadsEmitted = 0u;
    std::uint64_t hurtFlashFrames = 0u;
    std::uint64_t nightVisionFrames = 0u;
    std::uint64_t thunderEventsDispatched = 0u;
    bool ambientLoopActive = false;
    bool weatherLoopActive = false;
    bool wasapiInitialized = false;
    bool usingSoftwareFallback = false;
};

struct LiveAudioHudFrameResult {
    pp::hud::HudSnapshot snapshot{};
    AudioHudStepResult sessionStep{};
    pp::hud::HudOverlayDrawList overlay{};
    ListenerState listener{};
    std::vector<CuePlayResult> fieldSoundEvents;
    std::size_t stoppedLoopCount = 0u;
    bool ambientLoopActive = false;
    bool weatherLoopActive = false;
    bool thunderPlayed = false;
    bool nightVisionActive = false;
    bool hurtFlashActive = false;
};

// Build a pp::hud::HudSnapshot directly from live FieldRuntime frame output.
pp::hud::HudSnapshot buildHudSnapshotFromFieldTick(
    const pp::FieldTickResult& tick,
    const std::vector<pp::FieldActorSyncState>& actors,
    const LiveAudioHudFrameInputs& inputs = {},
    float playerMaxHealth = kPlayerDefaultMaxHealthRaw);

// Build a 3D ListenerState directly from ZoneWalkFrame (+Z=North/0deg, +X=East/90deg).
ListenerState buildListenerFromZoneWalk(const pp::ZoneWalkFrame& walk) noexcept;

// High-level live runtime bridge tying together:
//   - Optional WasapiAudioBackend (or caller-provided IAudioBackend)
//   - AudioHudSession (SoundRuntime + HudRuntime)
//   - Live FieldRuntime / FieldTickResult cue & state consumption
//   - HudOverlayDrawList generation for D3D11 / offscreen 2D overlay rendering
class LiveAudioHudIntegration {
public:
    void setNearestLavaDistance(float distMeters) noexcept {
        nearestLavaDistMeters_ = (std::isfinite(distMeters) && distMeters >= 0.0f) ? distMeters : 1.0e9f;
    }
    // Owning constructor: creates a WasapiAudioBackend (when enabled & available)
    // or falls back cleanly to SoftwareAudioMixer.
    explicit LiveAudioHudIntegration(LiveAudioHudConfig config = {});

    // Non-owning constructor: uses an external backend (e.g. deterministic mixer in tests).
    LiveAudioHudIntegration(IAudioBackend& externalBackend, LiveAudioHudConfig config = {});

    ~LiveAudioHudIntegration();

    LiveAudioHudIntegration(const LiveAudioHudIntegration&) = delete;
    LiveAudioHudIntegration& operator=(const LiveAudioHudIntegration&) = delete;

    // Load WAV corpus, scripts, and STX metadata into the underlying AudioHudSession.
    bool loadCorpus(const std::filesystem::path& audioDir,
                    const std::filesystem::path& scriptsDir,
                    const std::filesystem::path& stxDir,
                    std::vector<std::string>* errors = nullptr);

    // Attempt to open the WASAPI render device if owning and configured.
    // Returns true if live WASAPI shared-mode output is active.
    bool initializeOutput();
    void shutdownOutput() noexcept;

    // Advance audio + HUD from one live FieldRuntime frame and emit overlay draw commands.
    LiveAudioHudFrameResult updateFromFieldTick(
        const pp::FieldTickResult& tick,
        const std::vector<pp::FieldActorSyncState>& actors,
        const LiveAudioHudFrameInputs& inputs = {});

    // Update viewport dimensions for both HudRuntime layout and overlay NDC projection.
    // Non-positive or non-finite values are ignored.
    void setViewportSize(float width, float height) noexcept;

    // Enable or disable WASAPI output attempt before initializeOutput().
    // When disabled after default construction, switches activeBackend_ to SoftwareAudioMixer
    // so initializeOutput() never opens an audio endpoint on offscreen runs.
    void setUseWasapiIfAvailable(bool enable) noexcept;

    // Reset runtime state and stats (keeps loaded corpus and output backend intact).
    void reset();

    AudioHudSession& session() noexcept { return *session_; }
    const AudioHudSession& session() const noexcept { return *session_; }
    IAudioBackend& backend() noexcept { return *activeBackend_; }
    const IAudioBackend& backend() const noexcept { return *activeBackend_; }
    const LiveAudioHudConfig& config() const noexcept { return config_; }
    const LiveAudioHudStats& stats() const noexcept { return stats_; }
    bool isWasapiActive() const noexcept {
        return ownedWasapi_ != nullptr && ownedWasapi_->isInitialized();
    }
    bool isSoftwareFallbackActive() const noexcept {
        return stats_.usingSoftwareFallback;
    }
    const std::string& backendStatus() const noexcept { return backendStatus_; }
    bool combatBannerActive() const noexcept { return combatBannerRemainingSec_ > 0.0; }
    const std::string& combatBannerText() const noexcept { return combatBannerText_; }
    pp::MissionStatus previousMissionStatus() const noexcept { return prevMissionStatus_; }
    VoiceHandle ambientLoopVoice() const noexcept { return ambientLoopVoice_; }

private:
    class BackendProxy;

    std::vector<CuePlayResult> dispatchFieldAudioCues(
        const std::vector<pp::FieldAudioCueEvent>& cues,
        const pp::FieldTickResult& tick,
        const ListenerState& listener,
        std::size_t& outStoppedCount,
        bool skipPlayerHurtCue = false,
        bool skipPlayerDeathCue = false,
        const std::vector<pp::FieldActorSyncState>* actors = nullptr,
        bool skipLoopStart = false);

    LiveAudioHudConfig config_{};
    std::unique_ptr<WasapiAudioBackend> ownedWasapi_;
    std::unique_ptr<SoftwareAudioMixer> ownedSoftware_;
    IAudioBackend* activeBackend_ = nullptr;
    std::unique_ptr<BackendProxy> backendProxy_;
    std::unique_ptr<AudioHudSession> session_;
    LiveAudioHudStats stats_{};
    std::string backendStatus_;
    VoiceHandle ambientLoopVoice_ = kInvalidVoice;
    float ambientLoopGain_ = -1.0f;
    VoiceHandle lavaLoopVoice_ = kInvalidVoice;
    float lavaLoopGain_ = -1.0f;
    float nearestLavaDistMeters_ = 1.0e9f;
    VoiceHandle portalLoopVoice_ = kInvalidVoice;
    VoiceHandle menuMusicVoice_ = kInvalidVoice;
    bool menuMusicIntroStarted_ = false;
    bool menuMusicLoopStarted_ = false;
    float menuMusicGain_ = -1.0f;
    VoiceHandle loadingSfxVoice_ = kInvalidVoice;
    bool inMenuAudioPhase_ = false;
    bool inLoadingAudioPhase_ = false;
    std::uint32_t menuHoverSfxCount_ = 0u;
    std::uint32_t menuMusicStartCount_ = 0u;
public:
    // Synchronizes Main Menu theme music (dynointro -> dyno loop) and Loading
    // transition SFX strictly to their respective phases so Main Menu plays
    // theme music and NEVER plays loading/electrical SFX or hunt ambient loops.
    void syncPhaseAudio(bool inMenu,
                        bool inLoading,
                        bool musicEnabled = true,
                        float musicVolume01 = 1.0f);
    VoiceHandle menuMusicVoice() const noexcept { return menuMusicVoice_; }
    VoiceHandle loadingSfxVoice() const noexcept { return loadingSfxVoice_; }
    bool isMenuMusicPlaying() const noexcept;
    bool isLoadingSfxPlaying() const noexcept;
    // Authentic GUI rollover sound (sound/ms-mouseover.wav, cue ui:mouseover).
    bool playMenuHoverSfx(float volume01 = 1.0f);
    bool playMenuClickSfx(float volume01 = 1.0f);
    // Authentic TSU Mapping Device open/close SFX (tsu-on.wav / tsu-off.wav, 0x00445C5E..0x00445DAE).
    bool playTsuToggleSfx(bool open, float volume01 = 1.0f);
    // Egg-nest / objective teleport mini-portal warp-in (~600ms) and close (~140ms) whoosh SFX.
    bool playTeleportPortalWhoosh(bool isClose, Vec3 position, const ListenerState& listener);
    VoiceHandle portalLoopVoice() const noexcept { return portalLoopVoice_; }
    std::uint32_t menuHoverSfxCount() const noexcept { return menuHoverSfxCount_; }
    std::uint32_t menuMusicStartCount() const noexcept { return menuMusicStartCount_; }
private:
    bool prevHurtFlashActive_ = false;
    bool prevInputScopeActive_ = false;
    bool prevInputBinocActive_ = false;
    bool prevInputNightVisionActive_ = false;
    std::string combatBannerText_;
    double combatBannerRemainingSec_ = 0.0;
    double reticleHitConfirmRemainingSec_ = 0.0;
    pp::MissionStatus prevMissionStatus_ = pp::MissionStatus::Active;
    double elapsedAudioTimeSec_ = 0.0;
    double globalDinoVocalCooldownUntilSec_ = 0.0;
    std::unordered_map<pp::ActorId, double> dinoVocalCooldownUntilSec_;
    bool spawnPortalArrivalPlayed_ = false;
};

} // namespace pp::audio

namespace pp::audio {
// Debounce menu rollover SFX on hovered-target identity changes only.
struct MenuHoverSfxDebounce {
    std::string lastIdentity;
    bool primed = false;
    bool note(const std::string& identity, bool hasTarget) {
        if (!primed) {
            primed = true;
            lastIdentity = identity;
            return false;
        }
        if (identity == lastIdentity) {
            return false;
        }
        lastIdentity = identity;
        return hasTarget;
    }
};
} // namespace pp::audio
