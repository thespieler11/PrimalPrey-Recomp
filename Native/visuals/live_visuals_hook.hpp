#pragma once

// Portable IGameLoopHooks adapter for W4 (Native/visuals).
//
// Register ONE instance of pp::visuals::LiveVisualsHook as hooks.visuals inside
// pp::GameLoopStepper (Native/renderer/game_loop.hpp):
//
//   pp::visuals::LiveVisualsHook visualsHook;
//   stepper.hooks().visuals = &visualsHook;
//
// Lifecycle:
//   - onInit:          captures viewport dimensions & prepares LiveVisualsPipeline.
//   - onResize:        tracks swap-chain / viewport dimensions.
//   - onAfterStep:     extracts camera/weapon/fog state from GameLoopFrameContext,
//                      steps LiveVisualsPipeline (dinos, viewmodel, weather, clouds,
//                      water, flora, TOD lighting, transient FX), and updates the
//                      D3D11VisualFrameBinding snapshot.
//   - onRenderWorld:   forwards (ctx, lastFrame, lastBinding) to the registered
//                      world-render callback (e.g. submitLiveVisualsFrame via
//                      d3d11_visuals_adapter.hpp on Win64).
//   - onRenderOverlay: forwards (ctx, lastFrame, lastBinding) to the registered
//                      overlay-render callback (e.g. active optics overlay).
//   - onShutdown:      clears runtime state cleanly.
//
// Kept free of <d3d11.h> so both Win32 and x64 targets can compile and test it.

#ifdef DrawState
#undef DrawState
#endif

#include "../renderer/game_loop.hpp"
#include "live_visuals_pipeline.hpp"

#include <cmath>
#include <cstdint>
#include <functional>

namespace pp::visuals {

// Extracts a baseline LiveVisualsFrameInput from GameLoopFrameContext so hosts
// do not duplicate camera/fog/weapon plumbing across subsystems.
[[nodiscard]] inline LiveVisualsFrameInput buildLiveVisualsFrameInputFromContext(
    const GameLoopFrameContext& ctx,
    const LiveVisualsConfig& config = {}) noexcept {
    LiveVisualsFrameInput in{};
    const double rawDt = (ctx.simDtSeconds > 0.0) ? ctx.simDtSeconds : ctx.rawDtSeconds;
    in.dtSec = (std::isfinite(rawDt) && rawDt > 0.0 && !ctx.paused)
                   ? static_cast<float>(rawDt)
                   : 0.0f;
    in.farClip = config.defaultFarClip;
    in.boundaryFog = ctx.boundaryFog;

    if (ctx.walk != nullptr) {
        const WalkRuntimeStats& ws = ctx.walk->stats();
        in.cameraPos = {ws.currentEye.x, ws.currentEye.y, ws.currentEye.z};
        in.cameraYawRad = ws.currentYawRadians;
        in.cameraPitchRad = ws.currentPitchRadians;
        const Point lookDir = ctx.walk->currentFrame().cameraPose.lookDirection;
        const float lenSq = lookDir.x * lookDir.x + lookDir.y * lookDir.y + lookDir.z * lookDir.z;
        if (std::isfinite(lenSq) && lenSq > 1e-6f) {
            const float invLen = 1.0f / std::sqrt(lenSq);
            in.cameraForward = {lookDir.x * invLen, lookDir.y * invLen, lookDir.z * invLen};
            in.hasCameraForward = true;
        }
        in.boundaryCameraXZ = BoundaryPoint2D{ws.currentEye.x, ws.currentEye.z};
    }

    if (ctx.lastTick != nullptr) {
        in.weaponAiming = ctx.lastTick->sim.weapon.aiming;
        const float effZoom = ctx.lastTick->sim.weapon.effectiveZoom;
        in.weaponAimZoom = (std::isfinite(effZoom) && effZoom > 1.0f) ? effZoom : 1.0f;
        in.showWeaponViewmodel = ctx.lastTick->sim.showWeaponViewmodel;
        if (ctx.lastTick->walk.walk.step.moved && ctx.walk != nullptr) {
            in.playerMoveSpeedMps =
                static_cast<float>(ctx.walk->session().controller().config().ground.walkSpeed);
        }
        if (ctx.lastTick->sim.nightVisionActive ||
            ctx.lastTick->sim.opticsVisionMode == kPlayerOpticsModeNightVision) {
            in.activeOptic = OpticsOverlayKind::NightVision;
            in.nightVisionActive = true;
        }
    }

    return in;
}

// Single W4 hook class implementing pp::IGameLoopHooks for GameLoopHookRegistry::visuals.
class LiveVisualsHook final : public pp::IGameLoopHooks {
public:
    using FrameInputProvider = std::function<void(const GameLoopFrameContext&, LiveVisualsFrameInput&)>;
    using RenderCallback = std::function<void(const GameLoopFrameContext&,
                                              const LiveVisualsFrameOutput&,
                                              const D3D11VisualFrameBinding&)>;

    LiveVisualsHook() = default;
    explicit LiveVisualsHook(ZoneVisualSession* externalSession)
        : pipeline_(externalSession) {}

    void configure(const LiveVisualsConfig& config) {
        pipeline_.configure(config);
    }

    void attachSession(ZoneVisualSession* externalSession) noexcept {
        pipeline_.attachSession(externalSession);
    }

    void attachUprezIndex(const UprezTextureIndex* uprezIndex) noexcept {
        pipeline_.attachUprezIndex(uprezIndex);
    }

    [[nodiscard]] const UprezTextureIndex* uprezIndex() const noexcept {
        return pipeline_.uprezIndex();
    }

    [[nodiscard]] const UprezTextureEntry* resolveWorldTexture(
        std::string_view stemOrRelPath,
        TextureVisualCategory preferredCategory = TextureVisualCategory::Unknown) const noexcept {
        return pipeline_.resolveWorldTexture(stemOrRelPath, preferredCategory);
    }

    [[nodiscard]] const UprezTextureEntry* resolveDinoSkin(
        std::string_view skinStemOrPath) const noexcept {
        return pipeline_.resolveDinoSkin(skinStemOrPath);
    }

    [[nodiscard]] const UprezTextureEntry* resolveWeaponOrViewmodel(
        std::string_view weaponOrViewmodelStemOrPath) const noexcept {
        return pipeline_.resolveWeaponOrViewmodel(weaponOrViewmodelStemOrPath);
    }

    [[nodiscard]] const UprezTextureEntry* resolveHudOverlay(
        std::string_view stemOrRelPath) const noexcept {
        return pipeline_.resolveHudOverlay(stemOrRelPath);
    }

    [[nodiscard]] const UprezTextureEntry* resolveMenuArt(
        std::string_view stemOrRelPath) const noexcept {
        return pipeline_.resolveMenuArt(stemOrRelPath);
    }

    // Optional hook to supply host-specific inputs each frame (flora instances,
    // weapon key, active optic, view/projection overrides, extra material stems).
    void setFrameInputProvider(FrameInputProvider provider) {
        frameInputProvider_ = std::move(provider);
    }

    // Optional world-pass callback invoked from onRenderWorld (e.g. calling
    // pp::visuals::d3d11_adapter::submitLiveVisualsFrame on Win64).
    void setRenderWorldCallback(RenderCallback callback) {
        renderWorldCallback_ = std::move(callback);
    }

    // Optional overlay-pass callback invoked from onRenderOverlay (e.g. active
    // optics overlay via submitOpticsOverlayWithVisualFrame on Win64).
    void setRenderOverlayCallback(RenderCallback callback) {
        renderOverlayCallback_ = std::move(callback);
    }

    bool onInit(const GameLoopFrameContext& ctx) override {
        viewportWidth_ = ctx.viewportWidth;
        viewportHeight_ = ctx.viewportHeight;
        hasFrame_ = false;
        framesStepped_ = 0u;
        worldRenders_ = 0u;
        overlayRenders_ = 0u;
        lastPresentFrameIndex_ = 0u;
        initialized_ = true;
        return true;
    }

    void onResize(std::uint32_t width, std::uint32_t height) override {
        if (width > 0u && height > 0u) {
            viewportWidth_ = width;
            viewportHeight_ = height;
        }
    }

    void onBeforeStep(GameLoopFrameContext& /*ctx*/, FieldTickInput& /*input*/) override {}

    // Drop-in weapon & optics setters matching VisualsHook in live_subsystem_hooks.hpp.
    void setWeaponKey(std::string weaponKey) {
        activeWeaponKey_ = std::move(weaponKey);
    }
    void setBinocularsActive(bool active) noexcept {
        binocularsActive_ = active;
    }
    void setScopeActive(bool active) noexcept {
        scopeActive_ = active;
    }
    void setNightVisionActive(bool active) noexcept {
        nightVisionActive_ = active;
    }
    void setThermalActive(bool active) noexcept {
        thermalActive_ = active;
    }
    void clearOpticsState() noexcept {
        binocularsActive_ = false;
        scopeActive_ = false;
        nightVisionActive_ = false;
        thermalActive_ = false;
    }
    [[nodiscard]] const std::string& activeWeaponKey() const noexcept { return activeWeaponKey_; }
    [[nodiscard]] bool binocularsActive() const noexcept { return binocularsActive_; }
    [[nodiscard]] bool scopeActive() const noexcept { return scopeActive_; }
    [[nodiscard]] bool nightVisionActive() const noexcept { return nightVisionActive_; }
    [[nodiscard]] bool thermalActive() const noexcept { return thermalActive_; }

    void onAfterStep(const GameLoopFrameContext& ctx) override {
        LiveVisualsFrameInput input =
            buildLiveVisualsFrameInputFromContext(ctx, pipeline_.config());
        if (!activeWeaponKey_.empty()) {
            input.weaponKey = activeWeaponKey_;
        }
        if (thermalActive_) {
            input.nightVisionActive = false;
        }
        if (binocularsActive_) {
            input.activeOptic = OpticsOverlayKind::Binoculars;
            input.showWeaponViewmodel = false;
        } else if (scopeActive_) {
            input.activeOptic = OpticsOverlayKind::WeaponScope;
            input.showWeaponViewmodel = false;
        } else if (thermalActive_) {
            input.activeOptic = OpticsOverlayKind::ThermalOptics;
            input.nightVisionActive = false;
        } else if (nightVisionActive_) {
            input.activeOptic = OpticsOverlayKind::NightVision;
            input.nightVisionActive = true;
        }
        if (frameInputProvider_) {
            frameInputProvider_(ctx, input);
        }

        if (ctx.field != nullptr && ctx.lastTick != nullptr) {
            lastFrame_ = pipeline_.stepFromFieldRuntime(*ctx.field, *ctx.lastTick, input);
        } else {
            lastFrame_ = pipeline_.stepFrame(input, ctx.lastTick,
                                             ctx.field ? &ctx.field->actors() : nullptr);
        }
        lastBinding_ = buildD3D11VisualFrameBinding(lastFrame_);
        hasFrame_ = true;
        ++framesStepped_;
    }

    void onRenderWorld(const GameLoopFrameContext& ctx) override {
        if (!hasFrame_) {
            return;
        }
        if (renderWorldCallback_) {
            renderWorldCallback_(ctx, lastFrame_, lastBinding_);
        }
        ++worldRenders_;
    }

    void onRenderOverlay(const GameLoopFrameContext& ctx) override {
        if (!hasFrame_) {
            return;
        }
        if (renderOverlayCallback_) {
            renderOverlayCallback_(ctx, lastFrame_, lastBinding_);
        }
        ++overlayRenders_;
    }

    void onPresent(const GameLoopFrameContext& ctx) override {
        lastPresentFrameIndex_ = ctx.frameIndex;
    }

    void onShutdown() override {
        pipeline_.reset();
        activeWeaponKey_.clear();
        clearOpticsState();
        lastFrame_ = LiveVisualsFrameOutput{};
        lastBinding_ = D3D11VisualFrameBinding{};
        hasFrame_ = false;
        initialized_ = false;
    }

    [[nodiscard]] LiveVisualsPipeline& pipeline() noexcept { return pipeline_; }
    [[nodiscard]] const LiveVisualsPipeline& pipeline() const noexcept { return pipeline_; }
    [[nodiscard]] const LiveVisualsFrameOutput& lastFrame() const noexcept { return lastFrame_; }
    [[nodiscard]] const LiveVisualsFrameOutput& lastOutput() const noexcept { return lastFrame_; }
    [[nodiscard]] const D3D11VisualFrameBinding& lastBinding() const noexcept { return lastBinding_; }
    [[nodiscard]] bool hasFrame() const noexcept { return hasFrame_; }
    [[nodiscard]] bool hasBinding() const noexcept { return hasFrame_; }
    [[nodiscard]] bool isInitialized() const noexcept { return initialized_; }
    [[nodiscard]] std::uint32_t viewportWidth() const noexcept { return viewportWidth_; }
    [[nodiscard]] std::uint32_t viewportHeight() const noexcept { return viewportHeight_; }
    [[nodiscard]] std::uint64_t framesStepped() const noexcept { return framesStepped_; }
    [[nodiscard]] std::uint64_t worldRenders() const noexcept { return worldRenders_; }
    [[nodiscard]] std::uint64_t worldFrames() const noexcept { return worldRenders_; }
    [[nodiscard]] std::uint64_t overlayRenders() const noexcept { return overlayRenders_; }
    [[nodiscard]] std::uint64_t lastPresentFrameIndex() const noexcept { return lastPresentFrameIndex_; }

private:
    LiveVisualsPipeline pipeline_{};
    LiveVisualsFrameOutput lastFrame_{};
    D3D11VisualFrameBinding lastBinding_{};
    FrameInputProvider frameInputProvider_{};
    RenderCallback renderWorldCallback_{};
    RenderCallback renderOverlayCallback_{};
    std::uint32_t viewportWidth_ = 0u;
    std::uint32_t viewportHeight_ = 0u;
    std::uint64_t framesStepped_ = 0u;
    std::uint64_t worldRenders_ = 0u;
    std::uint64_t overlayRenders_ = 0u;
    std::uint64_t lastPresentFrameIndex_ = 0u;
    std::string activeWeaponKey_;
    bool binocularsActive_ = false;
    bool scopeActive_ = false;
    bool nightVisionActive_ = false;
    bool thermalActive_ = false;
    bool hasFrame_ = false;
    bool initialized_ = false;
};

} // namespace pp::visuals
