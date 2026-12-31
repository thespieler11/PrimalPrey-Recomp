#pragma once

#include "audio/live_audio_hud_integration.hpp"
#include "hud/hud_d3d11_overlay.hpp"
#include "renderer/game_loop.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace pp::audio {

// Configuration for the unified W2 audio + HUD game-loop hook.
// W1 can instantiate AudioHudGameLoopHook with these settings and register it
// directly as stepper.hooks().audioHud without touching audio/hud internals.
struct AudioHudHookConfig {
    LiveAudioHudConfig live{};
    std::filesystem::path audioDir;
    std::filesystem::path scriptsDir;
    std::filesystem::path stxDir;
    // Optional authentic asset roots for original Interface\fonts\*.tga,
    // models\weapons\crosshair\*, models\equipment\*, and Clint's Topaz
    // embedded-stx uprez PNGs (loaded at full resolution over .stx / .jpg).
    std::filesystem::path homeDir;
    std::filesystem::path uprezEmbeddedDir;
    bool enableHudOverlayD3D11 = true;
    bool renderTextGlyphs = true;
    bool skipUntexturedTextQuads = true;
    bool renderWhenPaused = true;
    bool autoLoadCorpus = true;
    bool autoStartOutput = true;
    // Keep the default live hunt HUD uncluttered to match the authentic
    // bottom-center layout (no top-left wind readout or extra weapon/ammo
    // text string unless explicitly toggled via cl_showwind / cl_ammostring).
    bool defaultClShowWind = false;
    bool defaultClAmmoString = false;
    // Optional default ambient weather loop element when frame inputs leave weatherElement empty.
    std::string defaultWeatherElement;
    float defaultWeatherIntensity = 0.0f;
};

// Single IGameLoopHooks implementation unifying:
//   1. LiveAudioHudIntegration (WASAPI with automatic SoftwareAudioMixer fallback,
//      FieldRuntime audio cues for weapons/footsteps/dinos, ambient & weather audio).
//   2. HudD3D11Overlay (authentic original Primal Prey HUD sprites preferring
//      Clint's Topaz uprez PNGs at full resolution + original Interface\fonts\*.tga
//      bitmap fonts submitted directly onto the live D3D11 back buffer RTV).
class AudioHudGameLoopHook final : public pp::IGameLoopHooks {
public:
    explicit AudioHudGameLoopHook(AudioHudHookConfig config = {});
    AudioHudGameLoopHook(IAudioBackend& externalBackend, AudioHudHookConfig config = {});
    ~AudioHudGameLoopHook() override;

    AudioHudGameLoopHook(const AudioHudGameLoopHook&) = delete;
    AudioHudGameLoopHook& operator=(const AudioHudGameLoopHook&) = delete;

    // Drop-in compatibility setters matching legacy pp::AudioHudHook so W1 can
    // swap the hook type in main.cpp without modifying audio/hud internals.
    void setUseWasapiIfAvailable(bool enable) noexcept;
    void setSkipUntexturedTextQuads(bool skip) noexcept;
    void setRenderTextGlyphs(bool enable) noexcept;

    // Optional corpus path override before onInit().
    void setCorpusPaths(const std::filesystem::path& audioDir,
                        const std::filesystem::path& scriptsDir,
                        const std::filesystem::path& stxDir);
    void setAssetPaths(const std::filesystem::path& audioDir,
                       const std::filesystem::path& scriptsDir,
                       const std::filesystem::path& stxDir) {
        setCorpusPaths(audioDir, scriptsDir, stxDir);
    }
    void setAuthenticAssetRoots(const std::filesystem::path& homeDir,
                                const std::filesystem::path& uprezEmbeddedDir = {}) {
        config_.homeDir = homeDir;
        config_.uprezEmbeddedDir = uprezEmbeddedDir;
    }

    // Overlay visibility & live optics / weapon display controls (drop-in parity
    // with legacy pp::AudioHudHook so W1 can swap hooks cleanly in main.cpp).
    void setSuppressOverlay(bool suppress) noexcept { suppressOverlay_ = suppress; }
    bool isOverlaySuppressed() const noexcept { return suppressOverlay_; }
    void setBinocularsActive(bool active) noexcept { frameInputs_.binocularsActive = active; }
    void setNearestLavaDistance(float distMeters) noexcept {
        integration_.setNearestLavaDistance(distMeters);
    }
    bool binocularsActive() const noexcept { return frameInputs_.binocularsActive; }
    void setNightVisionActive(bool active) noexcept { frameInputs_.nightVisionActive = active; }
    bool nightVisionActive() const noexcept { return frameInputs_.nightVisionActive; }
    void setScopeActive(bool active) noexcept { frameInputs_.scopeActive = active; }
    bool scopeActive() const noexcept { return frameInputs_.scopeActive; }
    void setAiming(bool aiming) noexcept { setScopeActive(aiming); }
    bool isAiming() const noexcept { return scopeActive(); }
    void clearOpticsState() noexcept {
        frameInputs_.binocularsActive = false;
        frameInputs_.nightVisionActive = false;
        frameInputs_.scopeActive = false;
    }
    void setActiveWeaponDisplay(
        std::string label,
        pp::hud::HudAmmoIcon icon = pp::hud::HudAmmoIcon::Bullet) {
        frameInputs_.weaponName = std::move(label);
        frameInputs_.ammoIcon = icon;
    }
    void setActiveWeaponCharge(bool chargeMode, float charge = 1.0f) noexcept {
        frameInputs_.weaponChargeMode = chargeMode;
        frameInputs_.weaponCharge = charge;
    }
    const std::string& activeWeaponLabel() const noexcept { return frameInputs_.weaponName; }
    pp::hud::HudAmmoIcon activeAmmoIcon() const noexcept { return frameInputs_.ammoIcon; }
    bool activeWeaponChargeMode() const noexcept { return frameInputs_.weaponChargeMode; }
    float activeWeaponCharge() const noexcept { return frameInputs_.weaponCharge; }

    // Optional per-frame inputs (weather, wind, optics, callbox, extra triggers).
    void setFrameInputs(LiveAudioHudFrameInputs inputs);
    LiveAudioHudFrameInputs& mutableFrameInputs() noexcept { return frameInputs_; }
    const LiveAudioHudFrameInputs& frameInputs() const noexcept { return frameInputs_; }

    // IGameLoopHooks implementation.
    bool onInit(const pp::GameLoopFrameContext& ctx) override;
    void onResize(std::uint32_t width, std::uint32_t height) override;
    void onAfterStep(const pp::GameLoopFrameContext& ctx) override;
    void onRenderOverlay(const pp::GameLoopFrameContext& ctx) override;
    void onShutdown() override;

    LiveAudioHudIntegration& integration() noexcept { return integration_; }
    const LiveAudioHudIntegration& integration() const noexcept { return integration_; }
    const AudioHudHookConfig& hookConfig() const noexcept { return config_; }
    const LiveAudioHudFrameResult& lastFrameResult() const noexcept { return lastFrame_; }
    const LiveAudioHudFrameResult& lastResult() const noexcept { return lastFrame_; }
    bool hasLastFrameResult() const noexcept { return hasLastFrame_; }
    bool isInitialized() const noexcept { return initialized_; }
    std::uint64_t framesStepped() const noexcept { return integration_.stats().framesProcessed; }
    bool isCorpusLoaded() const noexcept { return corpusLoaded_; }
    bool isOverlayInitialized() const noexcept;
    const std::vector<std::string>& lastLoadErrors() const noexcept { return lastLoadErrors_; }
    std::uint64_t overlayDrawAttempts() const noexcept { return overlayDrawAttempts_; }
    std::uint64_t overlayDrawSuccesses() const noexcept { return overlayDrawSuccesses_; }
    std::uint64_t overlayDrawsSubmitted() const noexcept { return overlayDrawSuccesses_; }
    std::uint64_t overlayQuadsEmitted() const noexcept { return integration_.stats().overlayQuadsEmitted; }
    std::uint64_t audioCuesDispatched() const noexcept { return integration_.stats().fieldAudioCuesDispatched; }
    std::size_t loadedHudTextures() const noexcept { return loadedHudTextures_; }
    std::uint64_t lastOverlaySubmittedQuads() const noexcept { return lastOverlaySubmittedQuads_; }
    std::uint64_t lastOverlayGlyphQuads() const noexcept { return lastOverlayGlyphQuads_; }

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    pp::hud::HudD3D11Overlay& overlay() noexcept { return overlay_; }
    const pp::hud::HudD3D11Overlay& overlay() const noexcept { return overlay_; }
#endif

private:
    bool ensureOverlayInitialized(void* d3dDevice);

    AudioHudHookConfig config_{};
    LiveAudioHudIntegration integration_;
    LiveAudioHudFrameInputs frameInputs_{};
    LiveAudioHudFrameResult lastFrame_{};
    std::vector<std::string> lastLoadErrors_;
    bool corpusLoaded_ = false;
    bool initialized_ = false;
    bool hasLastFrame_ = false;
    bool voicesPaused_ = false;
    bool suppressOverlay_ = false;
    std::size_t loadedHudTextures_ = 0u;
    std::uint64_t overlayDrawAttempts_ = 0u;
    std::uint64_t overlayDrawSuccesses_ = 0u;
    std::uint64_t lastOverlaySubmittedQuads_ = 0u;
    std::uint64_t lastOverlayGlyphQuads_ = 0u;
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    pp::hud::HudD3D11Overlay overlay_;
#endif
};

} // namespace pp::audio
