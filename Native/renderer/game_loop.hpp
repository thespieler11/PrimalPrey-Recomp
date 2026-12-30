#pragma once

// Portable C++17 live game-loop contract & fixed-timestep driver.
//
// Purpose (W1 -> W2/W3/W4/W5 integration boundary):
//   - Owns the deterministic fixed-timestep accumulator, phase transitions,
//     and frame lifecycle around FieldRuntime + SwapChainTarget.
//   - Exposes dedicated, non-overlapping hook slots for each merged subsystem:
//       * W2 (audio-hud):   hooks.audioHud   (WASAPI cues + live HUD overlay)
//       * W3 (menus-saves): hooks.menusSaves (menu/pause UI + sandbox saves)
//       * W4 (visuals):     hooks.visuals    (weather/water/sky/FX/flora)
//       * W5 (app-shell):   hooks.appShell   (Win32 input/raw mouse/XInput/limiter)
//   - Remains header-only and free of mandatory D3D11/Win32 headers so both
//     Win32 and x64 targets can drive and test it identically.

#ifdef DrawState
#undef DrawState
#endif

#include "core/boundary_fog.hpp"
#include "renderer/field_runtime.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

namespace pp {

enum class GameLoopMode : std::uint8_t {
    Headless = 0,
    Interactive = 1,
    Verify = 2,
    PrepareSource = 3,
};

enum class GameLoopPhase : std::uint8_t {
    Boot = 0,
    Menu = 1,
    Loading = 2,
    Playing = 3,
    Paused = 4,
    Summary = 5,
    Exiting = 6,
};

inline const char* gameLoopPhaseLabel(GameLoopPhase phase) noexcept {
    switch (phase) {
        case GameLoopPhase::Boot: return "boot";
        case GameLoopPhase::Menu: return "menu";
        case GameLoopPhase::Loading: return "loading";
        case GameLoopPhase::Playing: return "playing";
        case GameLoopPhase::Paused: return "paused";
        case GameLoopPhase::Summary: return "summary";
        case GameLoopPhase::Exiting: return "exiting";
    }
    return "unknown";
}

struct GameLoopConfig {
    std::uint32_t width = 1280u;
    std::uint32_t height = 720u;
    // PLACEHOLDER: pending PrimalPrey.exe parity — shell fixed simulation tick rate (60 Hz).
    double fixedDtSeconds = 1.0 / 60.0;
    double maxFrameDtSeconds = 0.10;
    std::uint32_t maxSubstepsPerFrame = 8u;
    std::uint32_t syncInterval = 1u;
    std::array<float, 4> clearColor{0.50f, 0.67f, 0.84f, 1.0f};
    std::array<float, 3> skyZenithColor{0.24f, 0.44f, 0.72f};
    bool allowWarpFallback = true;
    bool startInPlaying = true;
    std::wstring windowTitle = L"Primal Prey";
};

struct GameLoopCliOptions {
    GameLoopMode mode = GameLoopMode::Interactive;
    std::wstring homeOverride;
    std::wstring gameDir;
    std::wstring zoneName = L"cretaceous13.zon";
    std::wstring missionName;
    std::wstring smokeCaptureDir;
    std::wstring menuCaptureDir;
    std::wstring prepareSource;
    std::wstring dataDir;
    std::wstring uprezDir;
    std::uint64_t huntSeed = 1u;
    std::uint32_t width = 1280u;
    std::uint32_t height = 720u;
    std::uint32_t headlessFrames = 0u;
    bool smoke = false;
    bool noWarp = false;
};

// Parses command-line arguments passed to wWinMain (excluding executable path).
inline GameLoopCliOptions parseGameLoopCli(const std::vector<std::wstring>& args) {
    GameLoopCliOptions out{};
    for (std::size_t i = 0u; i < args.size(); ++i) {
        const std::wstring& arg = args[i];
        if (arg == L"--verify") {
            out.mode = GameLoopMode::Verify;
        } else if (arg == L"--smoke") {
            out.smoke = true;
            if (out.headlessFrames == 0u) {
                out.headlessFrames = 6u;
            }
            if (out.mode != GameLoopMode::Verify) {
                out.mode = GameLoopMode::Headless;
            }
        } else if (arg == L"--headless-frames" && i + 1u < args.size()) {
            const unsigned long val = std::wcstoul(args[++i].c_str(), nullptr, 10);
            out.headlessFrames = static_cast<std::uint32_t>(std::max<unsigned long>(1ul, val));
            if (out.mode != GameLoopMode::Verify) {
                out.mode = GameLoopMode::Headless;
            }
        } else if (arg == L"--home" && i + 1u < args.size()) {
            out.homeOverride = args[++i];
        } else if (arg == L"--game-dir" && i + 1u < args.size()) {
            out.gameDir = args[++i];
        } else if (arg == L"--play") {
            if (out.mode != GameLoopMode::Verify &&
                out.mode != GameLoopMode::Headless &&
                out.mode != GameLoopMode::PrepareSource) {
                out.mode = GameLoopMode::Interactive;
            }
        } else if (arg == L"--zone" && i + 1u < args.size()) {
            out.zoneName = args[++i];
        } else if (arg == L"--mission" && i + 1u < args.size()) {
            out.missionName = args[++i];
        } else if (arg == L"--smoke-capture-dir" && i + 1u < args.size()) {
            out.smokeCaptureDir = args[++i];
        } else if (arg == L"--menu-capture-dir" && i + 1u < args.size()) {
            out.menuCaptureDir = args[++i];
            out.mode = GameLoopMode::Headless;
        } else if (arg == L"--prepare-source" && i + 1u < args.size()) {
            out.prepareSource = args[++i];
            if (out.mode != GameLoopMode::Verify) {
                out.mode = GameLoopMode::PrepareSource;
            }
        } else if (arg == L"--data-dir" && i + 1u < args.size()) {
            out.dataDir = args[++i];
        } else if (arg == L"--uprez-dir" && i + 1u < args.size()) {
            out.uprezDir = args[++i];
        } else if (arg == L"--seed" && i + 1u < args.size()) {
            const unsigned long long val = std::wcstoull(args[++i].c_str(), nullptr, 10);
            out.huntSeed = static_cast<std::uint64_t>(val);
        } else if (arg == L"--width" && i + 1u < args.size()) {
            const unsigned long val = std::wcstoul(args[++i].c_str(), nullptr, 10);
            if (val > 0ul) {
                out.width = static_cast<std::uint32_t>(val);
            }
        } else if (arg == L"--height" && i + 1u < args.size()) {
            const unsigned long val = std::wcstoul(args[++i].c_str(), nullptr, 10);
            if (val > 0ul) {
                out.height = static_cast<std::uint32_t>(val);
            }
        } else if (arg == L"--no-warp") {
            out.noWarp = true;
        }
    }
    return out;
}

// Per-frame read/write context shared across all subsystem hooks.
// On x64 Windows, the opaque void* D3D11 pointers point to:
//   - d3dDevice:         ID3D11Device*
//   - d3dContext:        ID3D11DeviceContext*
//   - backBufferRtv:     ID3D11RenderTargetView*
//   - depthDsv:          ID3D11DepthStencilView*
//   - rendererSubmitter: pp::d3d11::ProductionD3D11Submitter*
// On headless or Win32 runs these pointers may be nullptr.
struct GameLoopFrameContext {
    std::uint64_t frameIndex = 0u;
    double rawDtSeconds = 0.0;
    double simDtSeconds = 0.0;
    std::uint32_t simStepsThisFrame = 0u;
    double totalSimSeconds = 0.0;
    std::uint32_t viewportWidth = 0u;
    std::uint32_t viewportHeight = 0u;
    GameLoopPhase phase = GameLoopPhase::Boot;
    bool resized = false;
    bool paused = false;
    bool focused = true;

    const FieldRuntime* field = nullptr;
    const WalkRuntime* walk = nullptr;
    const FieldTickResult* lastTick = nullptr;
    const FieldMissionSnapshot* mission = nullptr;
    const BoundaryFogPolicy* boundaryFog = nullptr;

    void* d3dDevice = nullptr;
    void* d3dContext = nullptr;
    void* backBufferRtv = nullptr;
    void* depthDsv = nullptr;
    void* rendererSubmitter = nullptr;

    // World/scene diagnostics exposed read-only for W2-W5 hooks.
    bool realBoundaryLoop = false;
    std::size_t terrainBatchCount = 0u;
    std::size_t loadedRealTextures = 0u;
    std::size_t loadedSkyboxFaces = 0u;
    std::size_t placedModelInstances = 0u;
    std::size_t placedModelBatches = 0u;
    std::size_t loadedModelTextures = 0u;
    std::size_t actorInstances = 0u;
    std::size_t actorBatches = 0u;
    std::string skyboxStem;
    std::string activeZoneName;
};

// Stable virtual hook interface for W2/W3/W4/W5 subsystems.
// Every method has a safe no-op default so each subsystem implements only what it needs.
class IGameLoopHooks {
public:
    virtual ~IGameLoopHooks() = default;

    // Called once after renderer/window/field initialization. Return false to abort boot.
    virtual bool onInit(const GameLoopFrameContext& /*ctx*/) { return true; }

    // Called whenever the swap chain / viewport resizes to valid non-zero dimensions.
    virtual void onResize(std::uint32_t /*width*/, std::uint32_t /*height*/) {}

    // Called before stepping FieldRuntime. Subsystems may populate/modify FieldTickInput.
    virtual void onBeforeStep(GameLoopFrameContext& /*ctx*/, FieldTickInput& /*input*/) {}

    // Called after FieldRuntime completes its fixed-timestep update(s) for this frame.
    virtual void onAfterStep(const GameLoopFrameContext& /*ctx*/) {}

    // Called inside the active D3D11 frame after sky/terrain clears (world/FX/water pass).
    virtual void onRenderWorld(const GameLoopFrameContext& /*ctx*/) {}

    // Called after world rendering and before Present (HUD/reticle/menu overlay pass).
    virtual void onRenderOverlay(const GameLoopFrameContext& /*ctx*/) {}

    // Called immediately after Present (frame pacing / telemetry).
    virtual void onPresent(const GameLoopFrameContext& /*ctx*/) {}

    // Called once during teardown before destroying D3D11 resources.
    virtual void onShutdown() {}
};

// Dedicated non-owning hook slots prevent merge conflicts across parallel workers.
// Dispatch order is deterministic: appShell -> menusSaves -> visuals -> audioHud -> extra[].
struct GameLoopHookRegistry {
    IGameLoopHooks* appShell = nullptr;   // W5: Win32 host, raw mouse/XInput, frame limiter
    IGameLoopHooks* menusSaves = nullptr; // W3: menus, career/trophy UI, sandbox saves
    IGameLoopHooks* visuals = nullptr;    // W4: live weather/sky/water/flora/FX
    IGameLoopHooks* audioHud = nullptr;   // W2: WASAPI audio cues + live HUD overlay
    std::vector<IGameLoopHooks*> extra;

    template <class Fn>
    void forEach(Fn&& fn) const {
        if (appShell) {
            fn(*appShell);
        }
        if (menusSaves) {
            fn(*menusSaves);
        }
        if (visuals) {
            fn(*visuals);
        }
        if (audioHud) {
            fn(*audioHud);
        }
        for (IGameLoopHooks* hook : extra) {
            if (hook) {
                fn(*hook);
            }
        }
    }

    template <class Fn>
    bool forEachWhileTrue(Fn&& fn) const {
        bool ok = true;
        forEach([&](IGameLoopHooks& hook) {
            if (ok && !fn(hook)) {
                ok = false;
            }
        });
        return ok;
    }

    template <class Fn>
    void forEachReverse(Fn&& fn) const {
        for (std::size_t i = extra.size(); i > 0u; --i) {
            if (extra[i - 1u]) {
                fn(*extra[i - 1u]);
            }
        }
        if (audioHud) {
            fn(*audioHud);
        }
        if (visuals) {
            fn(*visuals);
        }
        if (menusSaves) {
            fn(*menusSaves);
        }
        if (appShell) {
            fn(*appShell);
        }
    }
};

struct GameLoopStats {
    std::uint64_t framesRendered = 0u;
    std::uint64_t simStepsTotal = 0u;
    std::uint64_t resizeCount = 0u;
    std::uint64_t presentCount = 0u;
    double totalSimSeconds = 0.0;
    double lastFrameDtSeconds = 0.0;
    double peakFrameDtSeconds = 0.0;
    std::size_t actorsTracked = 0u;
    MissionStatus missionStatus = MissionStatus::Active;
};

// Portable fixed-timestep game-loop driver uniting FieldRuntime, phase state,
// resize tracking, and W2/W3/W4/W5 hook dispatch.
class GameLoopStepper {
public:
    GameLoopStepper() = default;

    bool initialize(const GameLoopConfig& config,
                    FieldRuntime* field = nullptr,
                    WalkRuntime* walk = nullptr,
                    const BoundaryFogPolicy* boundaryFog = nullptr,
                    GameLoopFrameContext initialCtx = {}) {
        config_ = config;
        if (!(config_.fixedDtSeconds > 0.0) || !std::isfinite(config_.fixedDtSeconds)) {
            config_.fixedDtSeconds = 1.0 / 60.0;
        }
        if (!(config_.maxFrameDtSeconds > 0.0) || !std::isfinite(config_.maxFrameDtSeconds)) {
            config_.maxFrameDtSeconds = 0.10;
        }
        if (config_.maxSubstepsPerFrame == 0u) {
            config_.maxSubstepsPerFrame = 8u;
        }
        field_ = field;
        walk_ = walk;
        boundaryFog_ = boundaryFog;
        accumulator_ = 0.0;
        pendingClaim_ = pendingBait_ = pendingMine_ = false;
        stats_ = GameLoopStats{};
        phase_ = config_.startInPlaying ? GameLoopPhase::Playing : GameLoopPhase::Menu;
        width_ = config_.width;
        height_ = config_.height;
        pendingResize_ = false;
        quitRequested_ = false;
        hasLastTick_ = false;
        lastTick_ = FieldTickResult{};
        lastMission_ = FieldMissionSnapshot{};
        if (field_) {
            stats_.actorsTracked = field_->actors().size();
            lastMission_ = field_->missionSnapshot();
            stats_.missionStatus = lastMission_.status;
        }

        initialCtx.viewportWidth = width_;
        initialCtx.viewportHeight = height_;
        initialCtx.phase = phase_;
        initialCtx.field = field_;
        initialCtx.walk = walk_;
        initialCtx.mission = field_ ? &lastMission_ : nullptr;
        initialCtx.boundaryFog = boundaryFog_;
        const bool ok = hooks_.forEachWhileTrue([&](IGameLoopHooks& hook) {
            return hook.onInit(initialCtx);
        });
        initialized_ = ok;
        return ok;
    }

    void shutdown() {
        if (!initialized_) {
            return;
        }
        hooks_.forEachReverse([](IGameLoopHooks& hook) {
            hook.onShutdown();
        });
        initialized_ = false;
        phase_ = GameLoopPhase::Exiting;
    }

    void notifyResize(std::uint32_t width, std::uint32_t height) {
        if (width == 0u || height == 0u) {
            return;
        }
        width_ = width;
        height_ = height;
        pendingResize_ = true;
        ++stats_.resizeCount;
        if (initialized_) {
            hooks_.forEach([&](IGameLoopHooks& hook) {
                hook.onResize(width_, height_);
            });
        }
    }

    void setPaused(bool paused) noexcept {
        if (paused && phase_ == GameLoopPhase::Playing) {
            phase_ = GameLoopPhase::Paused;
        } else if (!paused && phase_ == GameLoopPhase::Paused) {
            phase_ = GameLoopPhase::Playing;
        }
    }

    bool isPaused() const noexcept { return phase_ == GameLoopPhase::Paused; }
    void setPhase(GameLoopPhase phase) noexcept { phase_ = phase; }
    GameLoopPhase phase() const noexcept { return phase_; }
    void requestQuit() noexcept { quitRequested_ = true; }
    bool quitRequested() const noexcept { return quitRequested_; }
    bool isInitialized() const noexcept { return initialized_; }

    void setFieldRuntime(FieldRuntime* field) noexcept { field_ = field; }
    FieldRuntime* fieldRuntime() const noexcept { return field_; }
    void setWalkRuntime(WalkRuntime* walk) noexcept { walk_ = walk; }
    WalkRuntime* walkRuntime() const noexcept { return walk_; }
    void setBoundaryFogPolicy(const BoundaryFogPolicy* policy) noexcept { boundaryFog_ = policy; }
    const BoundaryFogPolicy* boundaryFogPolicy() const noexcept { return boundaryFog_; }

    GameLoopHookRegistry& hooks() noexcept { return hooks_; }
    const GameLoopHookRegistry& hooks() const noexcept { return hooks_; }
    const GameLoopConfig& config() const noexcept { return config_; }
    const GameLoopStats& stats() const noexcept { return stats_; }
    std::uint32_t width() const noexcept { return width_; }
    std::uint32_t height() const noexcept { return height_; }
    const FieldTickResult& lastTickResult() const noexcept { return lastTick_; }
    const FieldMissionSnapshot& lastMissionSnapshot() const noexcept { return lastMission_; }

    // Advances simulation and dispatches hooks for a single frame.
    // The caller supplies an optional renderCallback(const GameLoopFrameContext&)
    // that executes swap-chain beginFrame, world draws, and present around the hooks.
    template <class BeginRenderFn, class PresentFn>
    GameLoopFrameContext runFrame(double rawDtSeconds,
                                  FieldTickInput input,
                                  bool focused,
                                  BeginRenderFn&& beginAndDrawCoreWorld,
                                  PresentFn&& presentFrame,
                                  void* d3dDevice = nullptr,
                                  void* d3dContext = nullptr,
                                  void* backBufferRtv = nullptr,
                                  void* depthDsv = nullptr,
                                  void* rendererSubmitter = nullptr) {
        GameLoopFrameContext ctx{};
        ctx.frameIndex = stats_.framesRendered;
        ctx.rawDtSeconds = (std::isfinite(rawDtSeconds) && rawDtSeconds > 0.0) ? rawDtSeconds : 0.0;
        const double clampedDt = std::min(ctx.rawDtSeconds, config_.maxFrameDtSeconds);
        ctx.viewportWidth = width_;
        ctx.viewportHeight = height_;
        ctx.phase = phase_;
        ctx.resized = pendingResize_;
        ctx.paused = (phase_ == GameLoopPhase::Paused);
        ctx.focused = focused;
        ctx.field = field_;
        ctx.walk = walk_;
        ctx.lastTick = hasLastTick_ ? &lastTick_ : nullptr;
        ctx.mission = field_ ? &lastMission_ : nullptr;
        ctx.boundaryFog = boundaryFog_;
        ctx.d3dDevice = d3dDevice;
        ctx.d3dContext = d3dContext;
        ctx.backBufferRtv = backBufferRtv;
        ctx.depthDsv = depthDsv;
        ctx.rendererSubmitter = rendererSubmitter;
        pendingResize_ = false;

        stats_.lastFrameDtSeconds = ctx.rawDtSeconds;
        if (ctx.rawDtSeconds > stats_.peakFrameDtSeconds) {
            stats_.peakFrameDtSeconds = ctx.rawDtSeconds;
        }

        hooks_.forEach([&](IGameLoopHooks& hook) {
            hook.onBeforeStep(ctx, input);
        });

        // Fixed-timestep simulation step (only while Playing and not paused).
        std::uint32_t steps = 0u;
        // A key edge belongs to exactly one fixed tick, even on zero/multi-tick frames.
        const bool accept = phase_ == GameLoopPhase::Playing && !ctx.paused && focused;
        pendingClaim_ = accept && (pendingClaim_ || input.confirmClaimPressed);
        pendingBait_ = accept && (pendingBait_ || input.baitPressed);
        pendingMine_ = accept && (pendingMine_ || input.minePressed);
        ActorId claimed = kInvalidActorId;
        bool anyFiredThisFrame = false;
        bool anyReloadCompletedThisFrame = false;
        bool anyShotHitAnimal = false;
        ActorId hitAnimalIdThisFrame = kInvalidActorId;
        std::size_t hitAnimalIndexThisFrame = 0u;
        WildlifeShotImpact hitImpactThisFrame{};
        if (phase_ == GameLoopPhase::Playing && !ctx.paused) {
            accumulator_ += clampedDt;
            while (accumulator_ + 1.0e-12 >= config_.fixedDtSeconds &&
                   steps < config_.maxSubstepsPerFrame) {
                accumulator_ -= config_.fixedDtSeconds;
                if (accumulator_ < 0.0) {
                    accumulator_ = 0.0;
                }
                if (field_ && walk_) {
                    input.confirmClaimPressed = pendingClaim_;
                    input.baitPressed = pendingBait_;
                    input.minePressed = pendingMine_;
                    pendingClaim_ = pendingBait_ = pendingMine_ = false;
                    lastTick_ = field_->step(*walk_, input, static_cast<float>(config_.fixedDtSeconds));
                    hasLastTick_ = true;
                    if (lastTick_.sim.animalClaimedThisTick) claimed = lastTick_.sim.claimedAnimalId;
                    if (lastTick_.sim.weapon.fired) {
                        anyFiredThisFrame = true;
                    }
                    if (lastTick_.sim.weapon.reloadCompleted) {
                        anyReloadCompletedThisFrame = true;
                    }
                    if (lastTick_.sim.shotHitAnimal && !anyShotHitAnimal) {
                        anyShotHitAnimal = true;
                        hitAnimalIdThisFrame = lastTick_.sim.hitAnimalId;
                        hitAnimalIndexThisFrame = lastTick_.sim.hitAnimalIndex;
                        hitImpactThisFrame = lastTick_.sim.wildlifeShotImpact;
                    }
                    lastMission_ = field_->missionSnapshot();
                    stats_.actorsTracked = field_->actors().size();
                    stats_.missionStatus = lastMission_.status;
                    if (lastMission_.status != MissionStatus::Active &&
                        phase_ == GameLoopPhase::Playing) {
                        phase_ = GameLoopPhase::Summary;
                        ctx.phase = phase_;
                    }
                }
                stats_.totalSimSeconds += config_.fixedDtSeconds;
                ctx.simDtSeconds += config_.fixedDtSeconds;
                ++stats_.simStepsTotal;
                ++steps;
            }
            if (steps == config_.maxSubstepsPerFrame && accumulator_ > config_.fixedDtSeconds) {
                // Prevent spiral of death on very slow frames.
                accumulator_ = 0.0;
            }
            // Preserve edge-triggered weapon events across multi-substep frames so
            // muzzle flash, recoil, and gunshot audio never drop below 60 FPS.
            if (steps > 0u && hasLastTick_) {
                if (claimed != kInvalidActorId) {
                    lastTick_.sim.animalClaimedThisTick = true;
                    lastTick_.sim.claimedAnimalId = claimed;
                }
                if (anyFiredThisFrame) {
                    lastTick_.sim.weapon.fired = true;
                }
                if (anyReloadCompletedThisFrame) {
                    lastTick_.sim.weapon.reloadCompleted = true;
                }
                if (anyShotHitAnimal && !lastTick_.sim.shotHitAnimal) {
                    lastTick_.sim.shotHitAnimal = true;
                    lastTick_.sim.hitAnimalId = hitAnimalIdThisFrame;
                    lastTick_.sim.hitAnimalIndex = hitAnimalIndexThisFrame;
                    lastTick_.sim.wildlifeShotImpact = hitImpactThisFrame;
                }
            } else if (steps == 0u && hasLastTick_) {
                // On >60Hz displays (e.g. 120Hz), intermediate render-only frames run 0 sim steps.
                // Clear edge-triggered per-tick events so gunshot SFX, reload SFX, and hit cues
                // never replay a second time ~8ms later (shotgun double-echo bug).
                lastTick_.sim.weapon.fired = false;
                lastTick_.sim.weapon.reloadStarted = false;
                lastTick_.sim.weapon.reloadCompleted = false;
                lastTick_.sim.weapon.shotResolved = false;
                lastTick_.sim.shotHitAnimal = false;
                lastTick_.sim.animalClaimedThisTick = false;
                lastTick_.sim.claimedAnimalId = kInvalidActorId;
                lastTick_.sim.audioCues.clear();
            }
        }
        ctx.simStepsThisFrame = steps;
        ctx.totalSimSeconds = stats_.totalSimSeconds;
        ctx.lastTick = hasLastTick_ ? &lastTick_ : nullptr;
        ctx.mission = field_ ? &lastMission_ : nullptr;

        hooks_.forEach([&](IGameLoopHooks& hook) {
            hook.onAfterStep(ctx);
        });

        beginAndDrawCoreWorld(ctx);

        hooks_.forEach([&](IGameLoopHooks& hook) {
            hook.onRenderWorld(ctx);
        });

        hooks_.forEach([&](IGameLoopHooks& hook) {
            hook.onRenderOverlay(ctx);
        });

        presentFrame(ctx);
        ++stats_.presentCount;
        ++stats_.framesRendered;

        hooks_.forEach([&](IGameLoopHooks& hook) {
            hook.onPresent(ctx);
        });

        return ctx;
    }

private:
    GameLoopConfig config_{};
    GameLoopHookRegistry hooks_{};
    FieldRuntime* field_ = nullptr;
    WalkRuntime* walk_ = nullptr;
    const BoundaryFogPolicy* boundaryFog_ = nullptr;
    double accumulator_ = 0.0;
    bool pendingClaim_ = false, pendingBait_ = false, pendingMine_ = false;
    std::uint32_t width_ = 0u;
    std::uint32_t height_ = 0u;
    GameLoopPhase phase_ = GameLoopPhase::Boot;
    bool initialized_ = false;
    bool pendingResize_ = false;
    bool quitRequested_ = false;
    bool hasLastTick_ = false;
    FieldTickResult lastTick_{};
    FieldMissionSnapshot lastMission_{};
    GameLoopStats stats_{};
};

} // namespace pp
