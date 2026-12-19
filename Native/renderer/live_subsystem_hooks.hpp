#pragma once

// Concrete IGameLoopHooks adapters wiring all four merged live subsystems into
// GameLoopHookRegistry without modifying any W2-W5 adapter internals:
//
//   - hooks.appShell   (W5): pp::app::LiveGameHost + pp::app::Win32WindowAdapter
//   - hooks.menusSaves (W3): pp::ui::LiveMenuIntegration + SandboxProfileStore
//   - hooks.visuals    (W4): pp::visuals::LiveVisualsPipeline + D3D11VisualFrameBinding
//   - hooks.audioHud   (W2): pp::audio::LiveAudioHudIntegration + HudD3D11Overlay (x64 D3D11)
//
// Safe to include and step headlessly on both Win32 and x64 targets (no OS window
// is created or shown unless explicitly created by the interactive host).

#ifdef DrawState
#undef DrawState
#endif

#include "app/live_app_host.hpp"
#include "app/win32_window_adapter.hpp"
#include "audio/live_audio_hud_integration.hpp"
#include "hud/hud_d3d11_overlay.hpp"
#include "profile/sandbox_io.hpp"
#include "renderer/game_loop.hpp"
#include "ui/live_menu_integration.hpp"
#ifdef DrawState
#undef DrawState
#endif
#include "visuals/live_visuals_pipeline.hpp"

#ifdef DrawState
#undef DrawState
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace pp {

// ============================================================================
// W5 — AppShellHook (LiveGameHost + Win32WindowAdapter)
// ============================================================================
class AppShellHook final : public IGameLoopHooks {
public:
    AppShellHook() = default;
    ~AppShellHook() override { onShutdown(); }

    AppShellHook(const AppShellHook&) = delete;
    AppShellHook& operator=(const AppShellHook&) = delete;

    void setHeadless(bool headless) noexcept { headless_ = headless; }
    void setEnableXInput(bool enable) noexcept { enableXInput_ = enable; }
    void setEnableRawMouse(bool enable) noexcept { enableRawMouse_ = enable; }

    bool onInit(const GameLoopFrameContext& ctx) override {
        pp::app::LiveGameHostConfig cfg{};
        cfg.headless = headless_;
        cfg.persistSettingsOnShutdown = false;
        cfg.enableRawMouse = enableRawMouse_ && !headless_;
        cfg.enableXInput = enableXInput_;
        cfg.enableCursorClip = !headless_;
        cfg.attachDefaultFlatField = true;
        cfg.enableDpiAwareness = !headless_;
        std::string err;
        hostInitialized_ = host_.startup(cfg, &err);
        if (!hostInitialized_) {
            lastError_ = err;
            return false;
        }
        windowAdapter_.attachHost(host_);
        if (ctx.viewportWidth > 0u && ctx.viewportHeight > 0u) {
            pp::app::DisplayConfig disp = host_.host().driver().controller().shell().display();
            disp.width = static_cast<std::int32_t>(ctx.viewportWidth);
            disp.height = static_cast<std::int32_t>(ctx.viewportHeight);
            (void)windowAdapter_.syncDisplayIfChanged(disp, false);
        }
        framesStepped_ = 0u;
        controllerConnectedCount_ = 0u;
        inputMergedFrames_ = 0u;
        return true;
    }

    void onResize(std::uint32_t width, std::uint32_t height) override {
        if (!hostInitialized_ || width == 0u || height == 0u) {
            return;
        }
        pp::app::DisplayConfig disp = host_.host().driver().controller().shell().display();
        disp.width = static_cast<std::int32_t>(width);
        disp.height = static_cast<std::int32_t>(height);
        (void)windowAdapter_.syncDisplayIfChanged(disp, false);
    }

    void onBeforeStep(GameLoopFrameContext& ctx, FieldTickInput& input) override {
        if (!hostInitialized_) {
            return;
        }
        const double dt = (std::isfinite(ctx.rawDtSeconds) && ctx.rawDtSeconds > 0.0)
            ? ctx.rawDtSeconds
            : (1.0 / 60.0);
        lastFrame_ = host_.stepFrame(dt, 0.0);
        ++framesStepped_;
        if (lastFrame_.controllerConnected) {
            ++controllerConnectedCount_;
        }
        if (ctx.phase == GameLoopPhase::Playing) {
            // Forward injected/XInput controller movement when live host supplies it.
            const auto& pad = injectedPad_;
            if (hasInjectedPad_ && pad.padConnected) {
                input.walk.forward = std::clamp(input.walk.forward + pad.moveStickY, -1.0f, 1.0f);
                input.walk.right = std::clamp(input.walk.right + pad.moveStickX, -1.0f, 1.0f);
                input.walk.lookRight = std::clamp(input.walk.lookRight + pad.lookStickX, -1.0f, 1.0f);
                input.walk.lookUp = std::clamp(input.walk.lookUp + pad.lookStickY, -1.0f, 1.0f);
                input.walk.lookYawDeltaRad += pad.lookStickX * 0.05f;
                input.walk.lookPitchDeltaRad += pad.lookStickY * 0.04f;
                ++inputMergedFrames_;
            } else if (lastFrame_.controllerConnected) {
                ++inputMergedFrames_;
            }
        }
    }

    void onShutdown() override {
        if (hostInitialized_) {
            windowAdapter_.destroy();
            (void)host_.shutdown(false);
            hostInitialized_ = false;
        }
    }

    void setExternalControllerInput(const pp::app::RawFrameInput& pad) noexcept {
        injectedPad_ = pad;
        hasInjectedPad_ = true;
        host_.setExternalControllerInput(pad);
    }

    void clearExternalControllerInput() noexcept {
        injectedPad_ = pp::app::RawFrameInput{};
        hasInjectedPad_ = false;
        host_.clearExternalControllerInput();
    }

    pp::app::LiveGameHost& host() noexcept { return host_; }
    const pp::app::LiveGameHost& host() const noexcept { return host_; }
    pp::app::Win32WindowAdapter& windowAdapter() noexcept { return windowAdapter_; }
    const pp::app::Win32WindowAdapter& windowAdapter() const noexcept { return windowAdapter_; }
    const pp::app::LiveGameHostFrameResult& lastFrame() const noexcept { return lastFrame_; }
    bool isInitialized() const noexcept { return hostInitialized_; }
    std::uint64_t framesStepped() const noexcept { return framesStepped_; }
    std::uint64_t controllerConnectedCount() const noexcept { return controllerConnectedCount_; }
    std::uint64_t inputMergedFrames() const noexcept { return inputMergedFrames_; }
    const std::string& lastError() const noexcept { return lastError_; }

private:
    pp::app::LiveGameHost host_{};
    pp::app::Win32WindowAdapter windowAdapter_{};
    pp::app::LiveGameHostFrameResult lastFrame_{};
    pp::app::RawFrameInput injectedPad_{};
    bool hasInjectedPad_ = false;
    bool headless_ = true;
    bool enableXInput_ = true;
    bool enableRawMouse_ = true;
    bool hostInitialized_ = false;
    std::uint64_t framesStepped_ = 0u;
    std::uint64_t controllerConnectedCount_ = 0u;
    std::uint64_t inputMergedFrames_ = 0u;
    std::string lastError_;
};

// ============================================================================
// W3 — MenusSavesHook (LiveMenuIntegration + SandboxProfileStore)
// ============================================================================
class MenusSavesHook final : public IGameLoopHooks {
public:
    MenusSavesHook() = default;
    ~MenusSavesHook() override { onShutdown(); }

    MenusSavesHook(const MenusSavesHook&) = delete;
    MenusSavesHook& operator=(const MenusSavesHook&) = delete;

    // Optional caller-supplied sandbox directory. If empty, a unique directory
    // under std::filesystem::temp_directory_path() is created and cleaned up on shutdown.
    void setSandboxDirectory(std::filesystem::path dir) {
        customSandboxDir_ = std::move(dir);
    }

    static pp::ui::CareerCatalog makeDefaultSyntheticCatalog() {
        pp::MissionScript ms{};
        pp::MissionSpec m{};
        m.objectName = "Hunt_TRex_01";
        m.displayName = "Tyrannosaur Hunt";
        m.mapName = "cretaceous13.zon";
        m.missionRank = 1;
        m.resolvedFields["episode"] = "1";
        m.resolvedFields["pay"] = "5000";
        m.resolvedFields["name"] = "Tyrannosaur Hunt";
        ms.missions.push_back(std::move(m));

        pp::ProjectileScript ps{};
        pp::EquipmentScript es{};
        return pp::ui::CareerCatalog::build(ms, ps, es, nullptr);
    }

    bool onInit(const GameLoopFrameContext& ctx) override {
        try {
            if (!customSandboxDir_.empty()) {
                sandboxDir_ = customSandboxDir_;
                ownsTempSandbox_ = false;
            } else {
                const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
                sandboxDir_ = std::filesystem::temp_directory_path() /
                              ("pp_native_live_sandbox_" + std::to_string(stamp));
                ownsTempSandbox_ = true;
            }
            std::filesystem::create_directories(sandboxDir_);
            const pp::profile::SandboxRoot root = pp::profile::SandboxRoot::fromPath(sandboxDir_);
            store_ = std::make_unique<pp::profile::SandboxProfileStore>(root);
            catalog_ = makeDefaultSyntheticCatalog();
            menu_ = std::make_unique<pp::ui::LiveMenuIntegration>(
                *store_, catalog_, nullptr, nullptr, nullptr, false);
            menu_->syncNavigation();

            const float w = ctx.viewportWidth > 0u ? static_cast<float>(ctx.viewportWidth) : 1280.0f;
            const float h = ctx.viewportHeight > 0u ? static_cast<float>(ctx.viewportHeight) : 720.0f;
            lastDrawList_ = menu_->buildDrawList(w, h);
            initialized_ = true;
            return true;
        } catch (const std::exception& e) {
            lastError_ = e.what();
            initialized_ = false;
            return false;
        }
    }

    void onBeforeStep(GameLoopFrameContext& ctx, FieldTickInput& /*input*/) override {
        if (!initialized_ || !menu_) {
            return;
        }
        syncPhaseToMenu(ctx.phase);
    }

    void onRenderOverlay(const GameLoopFrameContext& ctx) override {
        if (!initialized_ || !menu_) {
            return;
        }
        const float w = ctx.viewportWidth > 0u ? static_cast<float>(ctx.viewportWidth) : 1280.0f;
        const float h = ctx.viewportHeight > 0u ? static_cast<float>(ctx.viewportHeight) : 720.0f;
        lastDrawList_ = menu_->buildDrawList(w, h);
        ++overlayFrames_;
        lastPrimitiveCount_ = lastDrawList_.primitives.size();
    }

    void onShutdown() override {
        menu_.reset();
        store_.reset();
        if (ownsTempSandbox_ && !sandboxDir_.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(sandboxDir_, ec);
            ownsTempSandbox_ = false;
        }
        initialized_ = false;
    }

    void syncPhaseToMenu(GameLoopPhase phase) {
        if (!menu_) {
            return;
        }
        if (phase == GameLoopPhase::Paused) {
            if (!menu_->isPauseMenuOpen() && menu_->currentScreen() == pp::ui::ScreenId::InHunt) {
                (void)menu_->openPauseMenu();
            }
        } else if (phase == GameLoopPhase::Playing) {
            if (menu_->isPauseMenuOpen()) {
                (void)menu_->resumeHunt();
            }
        }
    }

    pp::ui::LiveMenuIntegration* menu() noexcept { return menu_.get(); }
    const pp::ui::LiveMenuIntegration* menu() const noexcept { return menu_.get(); }
    const pp::ui::UiDrawList& lastDrawList() const noexcept { return lastDrawList_; }
    pp::ui::ScreenId currentScreen() const noexcept {
        return menu_ ? menu_->currentScreen() : pp::ui::ScreenId::MainMenu;
    }
    bool isInitialized() const noexcept { return initialized_; }
    std::uint64_t overlayFrames() const noexcept { return overlayFrames_; }
    std::size_t lastPrimitiveCount() const noexcept { return lastPrimitiveCount_; }
    const std::string& lastError() const noexcept { return lastError_; }
    const std::filesystem::path& sandboxDir() const noexcept { return sandboxDir_; }

private:
    std::filesystem::path customSandboxDir_;
    std::filesystem::path sandboxDir_;
    bool ownsTempSandbox_ = false;
    std::unique_ptr<pp::profile::SandboxProfileStore> store_;
    pp::ui::CareerCatalog catalog_{};
    std::unique_ptr<pp::ui::LiveMenuIntegration> menu_;
    pp::ui::UiDrawList lastDrawList_{};
    bool initialized_ = false;
    std::uint64_t overlayFrames_ = 0u;
    std::size_t lastPrimitiveCount_ = 0u;
    std::string lastError_;
};

// ============================================================================
// W4 — VisualsHook (LiveVisualsPipeline + D3D11VisualFrameBinding)
// ============================================================================
class VisualsHook final : public IGameLoopHooks {
public:
    VisualsHook() = default;
    ~VisualsHook() override { onShutdown(); }

    bool onInit(const GameLoopFrameContext& /*ctx*/) override {
        pp::visuals::LiveVisualsConfig cfg{};
        cfg.enforceMandatoryFogWall = true;
        cfg.defaultFarClip = 128.0f;
        cfg.enableWeatherParticles = true;
        pipeline_.configure(cfg);
        initialized_ = true;
        framesStepped_ = 0u;
        hasBinding_ = false;
        return true;
    }

    void onAfterStep(const GameLoopFrameContext& ctx) override {
        if (!initialized_) {
            return;
        }
        pp::visuals::LiveVisualsFrameInput in{};
        in.dtSec = (std::isfinite(ctx.simDtSeconds) && ctx.simDtSeconds > 0.0)
            ? static_cast<float>(ctx.simDtSeconds)
            : ((std::isfinite(ctx.rawDtSeconds) && ctx.rawDtSeconds > 0.0)
                   ? static_cast<float>(ctx.rawDtSeconds)
                   : (1.0f / 60.0f));
        in.boundaryFog = ctx.boundaryFog;
        if (ctx.walk) {
            const ZoneWalkFrame wf = ctx.walk->currentFrame();
            in.cameraPos = {wf.cameraPose.eye.x, wf.cameraPose.eye.y, wf.cameraPose.eye.z};
            in.cameraYawRad = wf.flyPose.yaw;
            in.cameraPitchRad = wf.flyPose.pitch;
            in.boundaryCameraXZ = BoundaryPoint2D{wf.cameraPose.eye.x, wf.cameraPose.eye.z};
        }
        if (ctx.field && ctx.lastTick) {
            lastOutput_ = pipeline_.stepFromFieldRuntime(*ctx.field, *ctx.lastTick, in);
        } else {
            lastOutput_ = pipeline_.stepFrame(in, ctx.lastTick, nullptr);
        }
        lastBinding_ = pp::visuals::buildD3D11VisualFrameBinding(lastOutput_);
        hasBinding_ = true;
        ++framesStepped_;
    }

    void onRenderWorld(const GameLoopFrameContext& /*ctx*/) override {
        if (initialized_ && hasBinding_) {
            ++worldFrames_;
        }
    }

    void onShutdown() override {
        initialized_ = false;
        hasBinding_ = false;
    }

    pp::visuals::LiveVisualsPipeline& pipeline() noexcept { return pipeline_; }
    const pp::visuals::LiveVisualsPipeline& pipeline() const noexcept { return pipeline_; }
    const pp::visuals::LiveVisualsFrameOutput& lastOutput() const noexcept { return lastOutput_; }
    const pp::visuals::D3D11VisualFrameBinding& lastBinding() const noexcept { return lastBinding_; }
    bool isInitialized() const noexcept { return initialized_; }
    bool hasBinding() const noexcept { return hasBinding_; }
    std::uint64_t framesStepped() const noexcept { return framesStepped_; }
    std::uint64_t worldFrames() const noexcept { return worldFrames_; }

private:
    pp::visuals::LiveVisualsPipeline pipeline_{};
    pp::visuals::LiveVisualsFrameOutput lastOutput_{};
    pp::visuals::D3D11VisualFrameBinding lastBinding_{};
    bool initialized_ = false;
    bool hasBinding_ = false;
    std::uint64_t framesStepped_ = 0u;
    std::uint64_t worldFrames_ = 0u;
};

// ============================================================================
// W2 — AudioHudHook (LiveAudioHudIntegration + optional HudD3D11Overlay)
// ============================================================================
class AudioHudHook final : public IGameLoopHooks {
public:
    AudioHudHook() = default;
    ~AudioHudHook() override { onShutdown(); }

    AudioHudHook(const AudioHudHook&) = delete;
    AudioHudHook& operator=(const AudioHudHook&) = delete;

    void setUseWasapiIfAvailable(bool enable) noexcept { useWasapi_ = enable; }
    void setSkipUntexturedTextQuads(bool skip) noexcept { skipUntexturedTextQuads_ = skip; }
    void setRenderTextGlyphs(bool enable) noexcept { renderTextGlyphs_ = enable; }

    bool onInit(const GameLoopFrameContext& ctx) override {
        pp::audio::LiveAudioHudConfig cfg{};
        cfg.useWasapiIfAvailable = useWasapi_;
        cfg.viewportWidth = ctx.viewportWidth > 0u ? static_cast<float>(ctx.viewportWidth) : 1280.0f;
        cfg.viewportHeight = ctx.viewportHeight > 0u ? static_cast<float>(ctx.viewportHeight) : 720.0f;
        cfg.emitOverlayDrawList = true;
        audioHud_ = std::make_unique<pp::audio::LiveAudioHudIntegration>(cfg);
        if (useWasapi_) {
            (void)audioHud_->initializeOutput();
        }
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        if (ctx.d3dDevice != nullptr) {
            auto* dev = static_cast<ID3D11Device*>(ctx.d3dDevice);
            if (SUCCEEDED(hudOverlay_.initialize(dev))) {
                hudOverlay_.setSkipUntexturedTextQuads(skipUntexturedTextQuads_);
                hudOverlay_.setRenderTextGlyphs(renderTextGlyphs_);
                overlayInitialized_ = true;
            }
        }
#endif
        initialized_ = true;
        framesStepped_ = 0u;
        overlayQuadsEmitted_ = 0u;
        audioCuesDispatched_ = 0u;
        overlayDrawsSubmitted_ = 0u;
        return true;
    }

    void onResize(std::uint32_t width, std::uint32_t height) override {
        if (audioHud_ && width > 0u && height > 0u) {
            audioHud_->setViewportSize(static_cast<float>(width), static_cast<float>(height));
        }
    }

    void onAfterStep(const GameLoopFrameContext& ctx) override {
        if (!initialized_ || !audioHud_) {
            return;
        }
        pp::audio::LiveAudioHudFrameInputs in{};
        in.dtSec = (std::isfinite(ctx.simDtSeconds) && ctx.simDtSeconds > 0.0)
            ? ctx.simDtSeconds
            : ((std::isfinite(ctx.rawDtSeconds) && ctx.rawDtSeconds > 0.0)
                   ? ctx.rawDtSeconds
                   : (1.0 / 60.0));
        in.weaponName = "Rifle";
        if (ctx.lastTick) {
            const std::vector<FieldActorSyncState> emptyActors;
            const auto& actors = ctx.field ? ctx.field->actors() : emptyActors;
            lastResult_ = audioHud_->updateFromFieldTick(*ctx.lastTick, actors, in);
            audioCuesDispatched_ += lastResult_.fieldSoundEvents.size();
            overlayQuadsEmitted_ += lastResult_.overlay.quads.size();
            hasResult_ = true;
            ++framesStepped_;
        }
    }

    void onRenderOverlay(const GameLoopFrameContext& ctx) override {
        if (!initialized_ || !hasResult_) {
            return;
        }
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        if (overlayInitialized_ &&
            ctx.rendererSubmitter != nullptr &&
            ctx.backBufferRtv != nullptr &&
            ctx.viewportWidth > 0u &&
            ctx.viewportHeight > 0u &&
            !lastResult_.overlay.quads.empty()) {
            auto* submitter = static_cast<pp::d3d11::ProductionD3D11Submitter*>(ctx.rendererSubmitter);
            auto* rtv = static_cast<ID3D11RenderTargetView*>(ctx.backBufferRtv);
            if (SUCCEEDED(hudOverlay_.draw(
                    *submitter,
                    rtv,
                    static_cast<float>(ctx.viewportWidth),
                    static_cast<float>(ctx.viewportHeight),
                    lastResult_.overlay))) {
                ++overlayDrawsSubmitted_;
            }
        }
#else
        (void)ctx;
#endif
    }

    void onShutdown() override {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        if (overlayInitialized_) {
            hudOverlay_.shutdown();
            overlayInitialized_ = false;
        }
#endif
        if (audioHud_) {
            audioHud_->shutdownOutput();
            audioHud_.reset();
        }
        initialized_ = false;
        hasResult_ = false;
    }

    pp::audio::LiveAudioHudIntegration* audioHud() noexcept { return audioHud_.get(); }
    const pp::audio::LiveAudioHudIntegration* audioHud() const noexcept { return audioHud_.get(); }
    const pp::audio::LiveAudioHudFrameResult& lastResult() const noexcept { return lastResult_; }
    bool isInitialized() const noexcept { return initialized_; }
    bool isOverlayInitialized() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return overlayInitialized_;
#else
        return false;
#endif
    }
    std::uint64_t framesStepped() const noexcept { return framesStepped_; }
    std::uint64_t overlayQuadsEmitted() const noexcept { return overlayQuadsEmitted_; }
    std::uint64_t audioCuesDispatched() const noexcept { return audioCuesDispatched_; }
    std::uint64_t overlayDrawsSubmitted() const noexcept { return overlayDrawsSubmitted_; }

private:
    std::unique_ptr<pp::audio::LiveAudioHudIntegration> audioHud_;
    pp::audio::LiveAudioHudFrameResult lastResult_{};
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    pp::hud::HudD3D11Overlay hudOverlay_{};
    bool overlayInitialized_ = false;
#endif
    bool useWasapi_ = false;
    bool skipUntexturedTextQuads_ = true;
    bool renderTextGlyphs_ = true;
    bool initialized_ = false;
    bool hasResult_ = false;
    std::uint64_t framesStepped_ = 0u;
    std::uint64_t overlayQuadsEmitted_ = 0u;
    std::uint64_t audioCuesDispatched_ = 0u;
    std::uint64_t overlayDrawsSubmitted_ = 0u;
};

} // namespace pp
