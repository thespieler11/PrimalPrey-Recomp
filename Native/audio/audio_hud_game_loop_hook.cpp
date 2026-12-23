#include "audio/audio_hud_game_loop_hook.hpp"

#include <cmath>
#include <cstdlib>
#include <utility>

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
#include "renderer/d3d11.hpp"
#endif

namespace pp::audio {

namespace {

std::filesystem::path readEnvPath(const char* name) {
#if defined(_MSC_VER)
    char* val = nullptr;
    std::size_t len = 0u;
    if (_dupenv_s(&val, &len, name) == 0 && val != nullptr) {
        std::filesystem::path p(val);
        std::free(val);
        return p;
    }
    return {};
#else
    const char* val = std::getenv(name);
    return (val && *val) ? std::filesystem::path(val) : std::filesystem::path{};
#endif
}

std::filesystem::path discoverHomeDir(const std::filesystem::path& configured,
                                      const std::filesystem::path& audioDir,
                                      const std::filesystem::path& scriptsDir,
                                      const std::filesystem::path& stxDir) {
    std::error_code ec;
    if (!configured.empty() && std::filesystem::is_directory(configured, ec)) {
        return configured;
    }
    if (auto envHome = readEnvPath("PP_HOME_DIR");
        !envHome.empty() && std::filesystem::is_directory(envHome, ec)) {
        return envHome;
    }
    // Check if any supplied asset path sits inside or beneath a Home folder.
    for (const auto& start : {audioDir, scriptsDir, stxDir}) {
        if (start.empty()) continue;
        std::filesystem::path cur = start;
        for (int depth = 0; depth < 6 && !cur.empty(); ++depth) {
            const std::filesystem::path fontsCheck = cur / "2d art" / "Interface" / "fonts";
            if (std::filesystem::is_directory(fontsCheck, ec)) {
                return cur;
            }
            const std::filesystem::path siblingHome = cur / "Home";
            if (std::filesystem::is_directory(siblingHome / "2d art" / "Interface" / "fonts", ec)) {
                return siblingHome;
            }
            const std::filesystem::path parent = cur.parent_path();
            if (parent == cur) break;
            cur = parent;
        }
    }
    return {};
}

std::filesystem::path discoverUprezEmbeddedDir(const std::filesystem::path& configured) {
    std::error_code ec;
    if (!configured.empty() && std::filesystem::is_directory(configured, ec)) {
        return configured;
    }
    if (auto envDir = readEnvPath("PP_UPREZ_EMBEDDED_DIR");
        !envDir.empty() && std::filesystem::is_directory(envDir, ec)) {
        return envDir;
    }
    return {};
}

} // namespace

AudioHudGameLoopHook::AudioHudGameLoopHook(AudioHudHookConfig config)
    : config_(std::move(config)),
      integration_(config_.live) {}

AudioHudGameLoopHook::AudioHudGameLoopHook(IAudioBackend& externalBackend,
                                           AudioHudHookConfig config)
    : config_(std::move(config)),
      integration_(externalBackend, config_.live) {}

AudioHudGameLoopHook::~AudioHudGameLoopHook() {
    onShutdown();
}

void AudioHudGameLoopHook::setUseWasapiIfAvailable(bool enable) noexcept {
    config_.live.useWasapiIfAvailable = enable;
    integration_.setUseWasapiIfAvailable(enable);
}

void AudioHudGameLoopHook::setSkipUntexturedTextQuads(bool skip) noexcept {
    config_.skipUntexturedTextQuads = skip;
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    if (overlay_.isInitialized()) {
        overlay_.setSkipUntexturedTextQuads(skip);
    }
#endif
}

void AudioHudGameLoopHook::setRenderTextGlyphs(bool enable) noexcept {
    config_.renderTextGlyphs = enable;
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    if (overlay_.isInitialized()) {
        overlay_.setRenderTextGlyphs(enable);
    }
#endif
}

void AudioHudGameLoopHook::setCorpusPaths(const std::filesystem::path& audioDir,
                                          const std::filesystem::path& scriptsDir,
                                          const std::filesystem::path& stxDir) {
    config_.audioDir = audioDir;
    config_.scriptsDir = scriptsDir;
    config_.stxDir = stxDir;
    corpusLoaded_ = false;
}

void AudioHudGameLoopHook::setFrameInputs(LiveAudioHudFrameInputs inputs) {
    frameInputs_ = std::move(inputs);
}

bool AudioHudGameLoopHook::isOverlayInitialized() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    return overlay_.isInitialized();
#else
    return false;
#endif
}

bool AudioHudGameLoopHook::ensureOverlayInitialized(void* d3dDevice) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    if (!config_.enableHudOverlayD3D11) {
        return false;
    }
    if (overlay_.isInitialized()) {
        return true;
    }
    if (d3dDevice == nullptr) {
        return false;
    }
    auto* device = static_cast<ID3D11Device*>(d3dDevice);
    if (FAILED(overlay_.initialize(device))) {
        return false;
    }
    overlay_.setRenderTextGlyphs(config_.renderTextGlyphs);
    overlay_.setSkipUntexturedTextQuads(config_.skipUntexturedTextQuads);
    const std::filesystem::path resolvedHome = discoverHomeDir(
        config_.homeDir, config_.audioDir, config_.scriptsDir, config_.stxDir);
    const std::filesystem::path resolvedUprez = discoverUprezEmbeddedDir(
        config_.uprezEmbeddedDir);
    if (!resolvedHome.empty() || !resolvedUprez.empty()) {
        std::vector<std::string> hudErrors;
        loadedHudTextures_ = overlay_.loadAuthenticHudAssets(
            resolvedHome, resolvedUprez, config_.stxDir, &hudErrors);
        for (std::string& err : hudErrors) {
            lastLoadErrors_.push_back(std::move(err));
        }
    } else if (!config_.stxDir.empty()) {
        std::vector<std::string> stxErrors;
        loadedHudTextures_ = overlay_.loadStexDirectory(config_.stxDir, &stxErrors);
        for (std::string& err : stxErrors) {
            lastLoadErrors_.push_back(std::move(err));
        }
    }
    return true;
#else
    (void)d3dDevice;
    return false;
#endif
}

bool AudioHudGameLoopHook::onInit(const pp::GameLoopFrameContext& ctx) {
    if (ctx.viewportWidth > 0u && ctx.viewportHeight > 0u) {
        integration_.setViewportSize(
            static_cast<float>(ctx.viewportWidth),
            static_cast<float>(ctx.viewportHeight));
    }

    auto& hudCfg = integration_.session().hud().config();
    hudCfg.clShowWind = config_.defaultClShowWind;
    hudCfg.clAmmoString = config_.defaultClAmmoString;

    lastLoadErrors_.clear();
    if (config_.autoLoadCorpus && !corpusLoaded_ &&
        (!config_.audioDir.empty() || !config_.scriptsDir.empty() || !config_.stxDir.empty())) {
        corpusLoaded_ = integration_.loadCorpus(
            config_.audioDir, config_.scriptsDir, config_.stxDir, &lastLoadErrors_);
    }

    if (config_.autoStartOutput) {
        // Opens WASAPI if compiled & available; falls back cleanly to SoftwareAudioMixer.
        integration_.initializeOutput();
    }

    if (config_.enableHudOverlayD3D11 && ctx.d3dDevice != nullptr) {
        ensureOverlayInitialized(ctx.d3dDevice);
    }

    initialized_ = true;
    // Never abort game-loop boot due to an absent audio endpoint or optional corpus dir.
    return true;
}

void AudioHudGameLoopHook::onResize(std::uint32_t width, std::uint32_t height) {
    if (width == 0u || height == 0u) {
        return;
    }
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    integration_.setViewportSize(w, h);

    // Rebuild the cached HUD overlay immediately so paused or sub-step frames
    // do not stretch the previous viewport's layout onto the resized back
    // buffer, without replaying one-shot audio cues or stepping timers.
    if (hasLastFrame_ && integration_.config().emitOverlayDrawList &&
        (std::fabs(lastFrame_.overlay.viewportWidth - w) > 0.5f ||
         std::fabs(lastFrame_.overlay.viewportHeight - h) > 0.5f)) {
        auto& hud = integration_.session().hud();
        pp::hud::HudFrameOutput resizedFrame = lastFrame_.sessionStep.hudFrame;
        resizedFrame.mergedSprites.clear();
        resizedFrame.mergedTexts.clear();

        auto appendSprites = [](std::vector<pp::hud::HudSpriteCommand>& dst,
                                const std::vector<pp::hud::HudSpriteCommand>& src) {
            dst.insert(dst.end(), src.begin(), src.end());
        };
        auto appendTexts = [](std::vector<pp::hud::HudTextCommand>& dst,
                              const std::vector<pp::hud::HudTextCommand>& src) {
            dst.insert(dst.end(), src.begin(), src.end());
        };

        resizedFrame.baseLayout = pp::hud::computeHudLayout(hud.config(), lastFrame_.snapshot);
        appendSprites(resizedFrame.mergedSprites, resizedFrame.baseLayout.sprites);
        appendTexts(resizedFrame.mergedTexts, resizedFrame.baseLayout.texts);

        if (hud.optics().mode() != pp::hud::OpticsMode::None) {
            resizedFrame.opticsLayout = hud.optics().buildOverlayLayout(
                w, h, hud.smallFont().fallbackMetrics());
            appendSprites(resizedFrame.mergedSprites, resizedFrame.opticsLayout.sprites);
            appendTexts(resizedFrame.mergedTexts, resizedFrame.opticsLayout.texts);
        } else {
            resizedFrame.opticsLayout = {};
        }

        if (hud.callBox().isEquipped()) {
            resizedFrame.callBoxLayout = hud.callBox().buildLayout(
                hud.config(), resizedFrame.baseLayout.anchors);
            appendSprites(resizedFrame.mergedSprites, resizedFrame.callBoxLayout.sprites);
            appendTexts(resizedFrame.mergedTexts, resizedFrame.callBoxLayout.texts);
        } else {
            resizedFrame.callBoxLayout = {};
        }

        if (hud.config().clHud &&
            (!resizedFrame.tsuKeyLegend.sprites.empty() ||
             !resizedFrame.tsuKeyLegend.texts.empty())) {
            appendSprites(resizedFrame.mergedSprites, resizedFrame.tsuKeyLegend.sprites);
            appendTexts(resizedFrame.mergedTexts, resizedFrame.tsuKeyLegend.texts);
        } else {
            resizedFrame.tsuKeyLegend = {};
        }

        if (resizedFrame.hasDialogPanel) {
            const float newPanelX = (w - resizedFrame.dialogPanel.bounds.w) * 0.5f;
            const float newPanelY = (h - resizedFrame.dialogPanel.bounds.h) * 0.5f;
            const float dx = newPanelX - resizedFrame.dialogPanel.bounds.x;
            const float dy = newPanelY - resizedFrame.dialogPanel.bounds.y;
            if (std::fabs(dx) > 0.5f || std::fabs(dy) > 0.5f) {
                resizedFrame.dialogPanel.bounds.x = newPanelX;
                resizedFrame.dialogPanel.bounds.y = newPanelY;
                for (auto& spr : resizedFrame.dialogPanel.sprites) {
                    spr.rect.x += dx;
                    spr.rect.y += dy;
                }
                for (auto& txt : resizedFrame.dialogPanel.texts) {
                    txt.x += dx;
                    txt.y += dy;
                }
            }
            appendSprites(resizedFrame.mergedSprites, resizedFrame.dialogPanel.sprites);
            appendTexts(resizedFrame.mergedTexts, resizedFrame.dialogPanel.texts);
        }

        pp::hud::sortHudSpritesByLayer(resizedFrame.mergedSprites);

        float hurtAlpha = lastFrame_.hurtFlashActive
                              ? lastFrame_.sessionStep.hurtFlashAlpha
                              : 0.0f;
        if (lastFrame_.hurtFlashActive && !lastFrame_.sessionStep.hasHurtFlashOverlay &&
            !(hurtAlpha > 0.0f)) {
            for (const auto& q : lastFrame_.overlay.quads) {
                if (q.category == pp::hud::HudOverlayCategory::HurtFlash && q.color.a > 0.0f) {
                    hurtAlpha = q.color.a;
                    break;
                }
            }
        }
        if (lastFrame_.sessionStep.hasHurtFlashOverlay) {
            lastFrame_.sessionStep.hurtFlashOverlay.rect = {0.0f, 0.0f, w, h};
        }
        lastFrame_.sessionStep.hudFrame = resizedFrame;
        lastFrame_.overlay = pp::hud::buildHudOverlayDrawList(
            resizedFrame,
            w,
            h,
            lastFrame_.nightVisionActive,
            hurtAlpha,
            lastFrame_.sessionStep.hasHurtFlashOverlay
                ? &lastFrame_.sessionStep.hurtFlashOverlay
                : nullptr,
            integration_.config().overlayOptions);
    }
}

void AudioHudGameLoopHook::onAfterStep(const pp::GameLoopFrameContext& ctx) {
    if (ctx.lastTick == nullptr) {
        return;
    }

    // Pause active audio voices while the game loop is paused or outside
    // active play (Menu, Summary, Loading, Exiting), and resume them cleanly
    // when returning to Playing so ambient/weather/SFX loops do not keep
    // playing behind menus or post-hunt summary screens. Allow the single
    // transition frame into Summary when mission status changes so the
    // authentic hunt-complete / mission-failed outcome cue and banner still fire.
    const bool missionOutcomeTransition =
        hasLastFrame_ &&
        !ctx.paused &&
        ctx.phase == pp::GameLoopPhase::Summary &&
        ctx.lastTick->mission.status != pp::MissionStatus::Active &&
        ctx.lastTick->mission.status != integration_.previousMissionStatus();
    // Allow the single transition frame back into Playing with Active mission
    // status so retry cleanup (banner, player life, deployables, optics,
    // callbox, queued equipment, scheduler, stale voices) runs immediately
    // even on a zero-substep frame (e.g. >60 FPS displays).
    const bool missionRetryTransition =
        hasLastFrame_ &&
        !ctx.paused &&
        ctx.phase == pp::GameLoopPhase::Playing &&
        ctx.lastTick->mission.status == pp::MissionStatus::Active &&
        integration_.previousMissionStatus() != pp::MissionStatus::Active;

    const bool nonPlayingPhase =
        ctx.paused || (ctx.phase != pp::GameLoopPhase::Playing);
    if (nonPlayingPhase && !missionOutcomeTransition) {
        if (!voicesPaused_) {
            integration_.backend().setAllVoicesPaused(true);
            voicesPaused_ = true;
        }
        if (hasLastFrame_) {
            return;
        }
    } else if (missionOutcomeTransition) {
        if (!voicesPaused_) {
            integration_.backend().setAllVoicesPaused(true);
            voicesPaused_ = true;
        }
    } else if (voicesPaused_ && !missionRetryTransition) {
        integration_.backend().setAllVoicesPaused(false);
        voicesPaused_ = false;
    }

    // Do not replay a stale FieldTickResult's one-shot audio cues, damage hits,
    // dry-fire clicks, or thunder triggers on sub-step frames where
    // GameLoopStepper did not advance simulation (e.g. >60 FPS displays).
    // Still process Summary mission-outcome and Playing mission-retry
    // transition frames even if no sim step ran on that frame.
    if (hasLastFrame_ && !missionOutcomeTransition && !missionRetryTransition &&
        (ctx.simStepsThisFrame == 0u && !(ctx.simDtSeconds > 0.0))) {
        return;
    }

    if (missionOutcomeTransition || missionRetryTransition ||
        !(ctx.lastTick->sim.playerHealth > 0.0f)) {
        clearOpticsState();
        frameInputs_.callboxActive = false;
        frameInputs_.callboxText.clear();
    }

    LiveAudioHudFrameInputs inputs = frameInputs_;
    if (ctx.simDtSeconds > 0.0 && std::isfinite(ctx.simDtSeconds)) {
        inputs.dtSec = ctx.simDtSeconds;
    } else if (ctx.rawDtSeconds > 0.0 && std::isfinite(ctx.rawDtSeconds)) {
        inputs.dtSec = ctx.rawDtSeconds;
    } else if (!(inputs.dtSec > 0.0) || !std::isfinite(inputs.dtSec)) {
        inputs.dtSec = 1.0 / 60.0;
    }

    if (inputs.weatherElement.empty() && !config_.defaultWeatherElement.empty()) {
        inputs.weatherElement = config_.defaultWeatherElement;
        inputs.weatherIntensity = config_.defaultWeatherIntensity;
    }

    const std::vector<pp::FieldActorSyncState> emptyActors;
    const std::vector<pp::FieldActorSyncState>& actors =
        (ctx.field != nullptr) ? ctx.field->actors() : emptyActors;

    lastFrame_ = integration_.updateFromFieldTick(*ctx.lastTick, actors, inputs);
    hasLastFrame_ = true;

    // On a Summary mission-outcome transition, leave the newly triggered
    // one-shot outcome cue unpaused so the player hears it, stop callbox lure
    // and weapon loop voices so retrying Playing never briefly unpauses them,
    // pause any persistent ambient/weather/emitter loops, and clear pending
    // scheduled sounds so they do not keep looping behind Summary or leak onto
    // a subsequent Playing session.
    if (missionOutcomeTransition) {
        auto& backend = integration_.backend();
        auto& sr = integration_.session().sound();
        sr.scheduler().clear();
        sr.stopCallBoxLoop();
        sr.stopWeaponLoop();
        const VoiceHandle ambVoice = integration_.ambientLoopVoice();
        if (ambVoice != kInvalidVoice) {
            backend.setVoicePaused(ambVoice, true);
        }
        const VoiceHandle weatherVoice = sr.weather().loopVoice();
        if (weatherVoice != kInvalidVoice) {
            backend.setVoicePaused(weatherVoice, true);
        }
        for (const auto& emitter : sr.emitters()) {
            if (emitter.activeVoice != kInvalidVoice) {
                backend.setVoicePaused(emitter.activeVoice, true);
            }
        }
    }

    // If the very first frame ran while paused or outside active play to seed
    // the HUD snapshot, pause any ambient/weather/field voices just started.
    // On a retry transition back into Playing, resume the surviving persistent
    // loops (ambient/weather/emitters) after stale one-shots were stopped.
    if (nonPlayingPhase && !missionOutcomeTransition) {
        integration_.backend().setAllVoicesPaused(true);
        voicesPaused_ = true;
    } else if (voicesPaused_ && !nonPlayingPhase) {
        integration_.backend().setAllVoicesPaused(false);
        voicesPaused_ = false;
    }
}

void AudioHudGameLoopHook::onRenderOverlay(const pp::GameLoopFrameContext& ctx) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    if (!config_.enableHudOverlayD3D11 || suppressOverlay_ || !hasLastFrame_) {
        return;
    }
    const bool phaseVisible =
        (ctx.phase == pp::GameLoopPhase::Playing) ||
        (config_.renderWhenPaused && ctx.phase == pp::GameLoopPhase::Paused);
    if (!phaseVisible) {
        return;
    }
    if (!overlay_.isInitialized() && ctx.d3dDevice != nullptr) {
        ensureOverlayInitialized(ctx.d3dDevice);
    }
    if (!overlay_.isInitialized() ||
        ctx.rendererSubmitter == nullptr ||
        ctx.backBufferRtv == nullptr ||
        ctx.viewportWidth == 0u ||
        ctx.viewportHeight == 0u) {
        return;
    }

    // If the render target viewport changed without an explicit onResize call,
    // rebuild the cached overlay for the live target dimensions before drawing.
    if (integration_.config().emitOverlayDrawList &&
        (std::fabs(lastFrame_.overlay.viewportWidth - static_cast<float>(ctx.viewportWidth)) > 0.5f ||
         std::fabs(lastFrame_.overlay.viewportHeight - static_cast<float>(ctx.viewportHeight)) > 0.5f)) {
        onResize(ctx.viewportWidth, ctx.viewportHeight);
    }

    auto* submitter = static_cast<pp::d3d11::ProductionD3D11Submitter*>(ctx.rendererSubmitter);
    auto* rtv = static_cast<ID3D11RenderTargetView*>(ctx.backBufferRtv);
    ++overlayDrawAttempts_;
    const HRESULT hr = overlay_.draw(
        *submitter,
        rtv,
        static_cast<float>(ctx.viewportWidth),
        static_cast<float>(ctx.viewportHeight),
        lastFrame_.overlay);
    if (SUCCEEDED(hr)) {
        ++overlayDrawSuccesses_;
        lastOverlaySubmittedQuads_ = overlay_.lastSubmittedQuadCount();
        lastOverlayGlyphQuads_ = overlay_.lastTextGlyphQuadCount();
    }
#else
    (void)ctx;
#endif
}

void AudioHudGameLoopHook::onShutdown() {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    overlay_.shutdown();
#endif
    integration_.shutdownOutput();
    initialized_ = false;
    hasLastFrame_ = false;
    voicesPaused_ = false;
    loadedHudTextures_ = 0u;
}

} // namespace pp::audio
