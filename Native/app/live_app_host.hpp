#pragma once

// Win32 headers included transitively define DrawState as DrawStateA/DrawStateW,
// which collides with pp::DrawState in core/scene.hpp, visuals/*.hpp, and
// renderer/field_runtime.hpp.
#include "visuals/zone_visuals.hpp"

#include "app/app_shell_win32_host.hpp"
#include "app/field_session_bridge.hpp"
#include "app/shell_audio_cue_bridge.hpp"
#include "app/shell_hud_bridge.hpp"
#include "app/shell_input_prompt_hints.hpp"
#include "app/win32_display.hpp"
#include "app/win32_raw_input_reg.hpp"
#include "audio/audio_hud_session.hpp"
#include "core/zone_walk.hpp"
#include "input/xinput_pad.hpp"
#include "ui/session_bridge.hpp"

#ifdef DrawState
#undef DrawState
#endif

#include "renderer/field_runtime.hpp"

#ifdef DrawState
#undef DrawState
#endif

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace pp::app {

// Top-level unified interactive Win32 application host wiring together:
//   - AppShellWin32Host (Win32WindowPump + Win32RawInputReg + Win32Input +
//     FrameLimiter + LoadingCoordinator + GameStateRouter + ShellSessionDriver)
//   - FieldSessionBridge + real pp::FieldRuntime + pp::ZoneWalkSession
//   - ShellAudioCueTracker + real pp::audio::AudioHudSession (SoundRuntime + HudRuntime)
//   - ShellHudBridge (ShellHudViewState + live prompt hints)
//   - pp::ui::CareerSessionBridge / HuntLaunchDescriptor
//   - pp::visuals::VisualAssetPack / ZoneVisualSession
//
// Safe to construct and step completely headlessly (no OS window, no visible exe,
// NullAudioBackend fallback) and ready for Native/main.cpp to invoke via
// RunLiveGameHost(...).

struct LiveGameHostConfig {
    std::vector<std::string> cliArgs;
    bool headless = true;
    bool persistSettingsOnShutdown = false;
    bool enableRawMouse = true;
    bool enableXInput = true;
    bool enableCursorClip = true;
    bool loadVisualAssetPack = false;
    bool loadAudioHudCorpus = false;
    bool enableZoneVisuals = false;
    bool enableDpiAwareness = true;
    std::size_t maxFrames = 0; // 0 = run until quit/close (non-headless) or caller stops
    std::size_t maxAudioCueHistory = 64;
    PromptDeviceFamily promptDevice = PromptDeviceFamily::KeyboardMouse;

    // Optional private asset root directories (never hardcoded to real installs).
    std::filesystem::path scriptsDir;
    std::filesystem::path audioDir;
    std::filesystem::path texturesDir;
    std::filesystem::path zonePath;

    // Optional visual environment settings.
    pp::visuals::WindState initialWind{};
    float todMinutesPerSecond = 0.0f;
    std::int32_t fallbackStartMinuteOfDay = 720;
    bool preferSnowWeather = false;

    // Optional display overrides applied after CLI/INI load.
    std::optional<DisplayMode> displayModeOverride;
    std::optional<std::int32_t> targetRefreshHz;

    // Optional pre-built live zone/field runtime inputs.
    bool attachDefaultFlatField = false;
    FieldRuntimeConfig fieldConfig{};
    std::optional<FieldMissionConfig> missionOverride;
    std::vector<FieldLoadedActor> loadedActors;
    std::optional<ZoneWalkFrame> initialWalkFrame;

    // Optional host frame callbacks for external renderer/swapchain and audio backends.
    std::function<void(const pp::audio::AudioHudStepResult&,
                       const std::vector<ShellAudioCueEvent>&)> onAudioStep;
    std::function<void(const struct LiveGameHostFrameResult&,
                       const pp::visuals::VisualDrawSubmission*)> onRenderFrame;
};

struct LiveGameHostFrameResult {
    Win32HostFrameReport hostReport{};
    AppState stateBefore = AppState::MainMenu;
    AppState stateAfter = AppState::MainMenu;
    bool focused = true;
    bool cursorClipped = false;
    bool controllerConnected = false;
    bool fieldStepped = false;
    bool missionCompletedThisFrame = false;
    bool opticsBinocActive = false;
    bool opticsScopeActive = false;
    bool callBoxTriggered = false;
    bool visualStepped = false;
    bool exitRequested = false;
    FieldTickResult fieldTick{};
    std::vector<ShellAudioCueEvent> shellAudioCues;
    pp::audio::AudioHudStepResult audioHud{};
    ShellHudViewState shellHud{};
    pp::visuals::SessionRuntimeSnapshot visualSnapshot{};
    pp::visuals::SessionDrawSummary visualSummary{};
    std::size_t callBoxEventsForwarded = 0;
};

struct LiveGameHostResult {
    int exitCode = 0;
    bool started = false;
    bool exitEarly = false;
    bool savedSettings = false;
    std::uint64_t framesExecuted = 0;
    AppState finalState = AppState::MainMenu;
    std::string startupSummary;
    std::string shutdownSummary;
    std::string error;
    std::vector<std::string> warnings;
};

// Merges an XInput/controller RawFrameInput snapshot into `dst` without overwriting
// held keyboard or raw mouse deltas.
inline void mergeControllerInput(RawFrameInput& dst, const RawFrameInput& pad) noexcept {
    dst.padConnected = pad.padConnected;
    if (!pad.padConnected) {
        return;
    }
    dst.moveStickX = pad.moveStickX;
    dst.moveStickY = pad.moveStickY;
    dst.lookStickX = pad.lookStickX;
    dst.lookStickY = pad.lookStickY;
    dst.padMask |= pad.padMask;
}

class LiveGameHost {
public:
    LiveGameHost();
    ~LiveGameHost();

    LiveGameHost(const LiveGameHost&) = delete;
    LiveGameHost& operator=(const LiveGameHost&) = delete;

    // Initializes the unified host, display/timing configuration, audio/HUD session,
    // optional visual pack, and optional flat synthetic FieldRuntime.
    bool startup(const LiveGameHostConfig& config, std::string* outError = nullptr);

    // Attaches a real pp::FieldRuntime + pp::ZoneWalkSession driven by the live host
    // whenever GameStateRouter is in AppState::LiveHunt.
    bool attachFieldRuntime(const ZoneWalkSampler& sampler,
                            const ZoneWalkFrame* initialWalkFrame = nullptr,
                            const HuntSpawnResult* huntResult = nullptr,
                            const MissionSpec* missionSpec = nullptr,
                            const DinosaurScript* dinosaurs = nullptr,
                            const FieldRuntimeConfig& fieldConfig = {},
                            const std::vector<FieldLoadedActor>* loadedActorsOverride = nullptr,
                            std::string* outError = nullptr);

    // Attaches a simple flat synthetic FieldRuntime for headless end-to-end verification
    // without requiring disk zone files.
    bool attachFlatSyntheticField(const FieldRuntimeConfig& fieldConfig = {},
                                  const std::vector<FieldLoadedActor>& loadedActors = {},
                                  std::string* outError = nullptr);

    // Initializes (or reloads) the live ZoneVisualSession from an optional .zon path
    // or from the loaded VisualAssetPack with default empty TOD slots.
    bool initializeZoneVisuals(const std::filesystem::path& zonePath = {},
                               std::string_view missionObjectName = {},
                               std::int32_t fallbackMinuteOfDay = 720,
                               bool preferSnow = false,
                               std::string* outError = nullptr);

    void setWindState(const pp::visuals::WindState& wind) noexcept {
        windState_ = wind.sanitized();
    }
    const pp::visuals::WindState& windState() const noexcept { return windState_; }
    void setTodMinutesPerSecond(float rate) noexcept {
        todMinutesPerSecond_ = std::isfinite(rate) ? rate : 0.0f;
    }

    // Forwards a Win32 message to AppShellWin32Host and releases cursor clip on focus
    // loss, minimize, or close/destroy.
    WindowPumpResult dispatchWindowMessage(std::uint32_t msg,
                                           std::uintptr_t wParam,
                                           std::intptr_t lParam) noexcept;

    // Injects controller state (used by headless tests or external input loops).
    void setAllowSprint(bool allow) noexcept { allowSprint_ = allow; }
    void setAllowScopeAim(bool allow) noexcept { allowScopeAim_ = allow; }

    void setExternalControllerInput(const RawFrameInput& padInput) noexcept {
        externalControllerInput_ = padInput;
        hasExternalControllerInput_ = true;
    }
    void clearExternalControllerInput() noexcept {
        externalControllerInput_ = RawFrameInput{};
        hasExternalControllerInput_ = false;
    }

    // Triggers the HUD callbox cue sequence and queues audio events for the next step.
    bool triggerCallBox() noexcept;

    // Toggles binocular/scope optics on both FieldRuntime and HudRuntime.
    bool toggleOpticsBinoculars() noexcept;
    bool toggleOpticsScope() noexcept;

    // Executes one full interactive host frame:
    //   1. Input gathering (Win32WindowPump + optional XInput/injected controller)
    //   2. AppShellWin32Host fixed-timestep advance (driving ZoneWalkSession + FieldRuntime)
    //   3. ShellAudioCueTracker state/menu/settings/load cues
    //   4. Real pp::audio::AudioHudSession step (HudSnapshot + CallBox audio forwarding)
    //   5. ShellHudViewState export
    //   6. Cursor clip & focus release policy update
    LiveGameHostFrameResult stepFrame(double rawFrameDtSeconds,
                                      double workElapsedSeconds = 0.0,
                                      const RawFrameInput* rawInputOverride = nullptr,
                                      float zoomDelta = 0.0f,
                                      bool requestExtract = false,
                                      bool requestAbort = false,
                                      int hoveredMenuIndex = -1,
                                      bool menuConfirmClick = false);

    // Cleanly releases cursor clip, raw mouse registration, runtime state, and
    // persists settings only when explicitly requested.
    LiveGameHostResult shutdown(bool persistSettings = false);

    // Convenience: builds a HuntLaunchDescriptor from the currently selected contract
    // so Native/ui callers share the exact same contract metadata as the live host.
    std::optional<pp::ui::HuntLaunchDescriptor> buildActiveLaunchDescriptor(
        const std::string& hunterName = "Hunter") const;

    // Builds the current pp::hud::HudSnapshot from live FieldRuntime/ZoneWalk/Controls state.
    pp::hud::HudSnapshot buildCurrentHudSnapshot() const;

    // Portable helper computing whether cursor capture/hiding should be active right now.
    bool shouldHideCursor(bool focused) const noexcept;
    bool shouldCaptureCursor(bool focused) const noexcept;

#ifdef _WIN32
    // Opts the process into per-monitor DPI awareness v2 (best effort).
    static void enableProcessDpiAwareness() noexcept;
    // Polls XInput slot 0 into a portable RawFrameInput snapshot.
    static RawFrameInput pollWin32XInputSlot(std::uint32_t slot = 0) noexcept;
    // Attaches/detaches raw mouse and cursor clip to a real Win32 HWND.
    bool bindWin32Window(HWND hwnd) noexcept;
    void unbindWin32Window() noexcept;
    // Non-owning handle set by Win32WindowAdapter so pause/menu transitions
    // restore the scaled authentic cursor instead of flashing IDC_ARROW.
    void setAuthenticMenuCursor(HCURSOR cursor) noexcept {
        const HCURSOR prevCursor = authenticMenuCursor_;
        authenticMenuCursor_ = cursor;
        if (prevCursor != cursor) {
            prevAllowCustomCursor_ = false;
            if (prevCursor != nullptr && GetCursor() == prevCursor) {
                const bool allowCustomCursor =
                    cursor != nullptr && !cursorHidden_ && !host_.shouldQuit() &&
                    !host_.isMinimized() && !modalLoopCursorReleased_ &&
                    host_.windowPump().accumulator().isFocused();
                SetCursor(allowCustomCursor
                              ? cursor
                              : LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
            }
        }
    }
    HCURSOR authenticMenuCursor() const noexcept { return authenticMenuCursor_; }
#endif

    AppShellWin32Host& host() noexcept { return host_; }
    const AppShellWin32Host& host() const noexcept { return host_; }
    const std::string& homeDir() const noexcept { return host_.homeDir(); }
    bool startPlay() const noexcept { return host_.startPlay(); }
    CanvasViewport640x480 canvasViewport() const noexcept { return host_.canvasViewport(); }
    HudScaleTransform hudScaleTransform() const noexcept { return host_.hudScaleTransform(); }

    FieldRuntime* fieldRuntime() noexcept { return fieldRuntime_.get(); }
    const FieldRuntime* fieldRuntime() const noexcept { return fieldRuntime_.get(); }

    ZoneWalkSession* zoneWalk() noexcept { return zoneWalk_.get(); }
    const ZoneWalkSession* zoneWalk() const noexcept { return zoneWalk_.get(); }

    pp::audio::AudioHudSession& audioHudSession() noexcept { return *audioHudSession_; }
    const pp::audio::AudioHudSession& audioHudSession() const noexcept { return *audioHudSession_; }

    ShellAudioCueTracker& audioCueTracker() noexcept { return audioCueTracker_; }
    const ShellAudioCueTracker& audioCueTracker() const noexcept { return audioCueTracker_; }

    const pp::visuals::VisualAssetPack& visualPack() const noexcept { return visualPack_; }
    pp::visuals::ZoneVisualSession& visualSession() noexcept { return visualSession_; }
    const pp::visuals::ZoneVisualSession& visualSession() const noexcept { return visualSession_; }
    bool hasZoneVisualSession() const noexcept { return visualSessionInitialized_; }
    const std::optional<pp::visuals::VisualDrawSubmission>& lastVisualSubmission() const noexcept {
        return lastVisualSubmission_;
    }

    bool isInitialized() const noexcept { return initialized_; }
    bool exitEarly() const noexcept { return exitEarly_; }
    bool isCursorClipped() const noexcept { return cursorClipped_; }
    bool isCursorHidden() const noexcept { return cursorHidden_; }
    bool isModalLoopCursorReleased() const noexcept { return modalLoopCursorReleased_; }
    bool shouldQuit() const noexcept { return !initialized_ || host_.shouldQuit(); }
    std::uint64_t framesExecuted() const noexcept { return framesExecuted_; }
    const LiveGameHostConfig& config() const noexcept { return config_; }
    const LiveGameHostFrameResult& lastFrame() const noexcept { return lastFrame_; }
    const std::vector<std::string>& warnings() const noexcept { return warnings_; }

private:
    void releaseCursorClipOnly() noexcept;
    void keepCursorHiddenNoClip() noexcept;
    void enforceActiveCursor(bool focused) noexcept;
    void updateCursorClipState(bool focused) noexcept;
    void applyOpticsToHud(bool binocActive, bool scopeActive) noexcept;
    void clearCarriedInput() noexcept {
        carriedLookYawRad_ = 0.0f;
        carriedLookPitchRad_ = 0.0f;
        carriedZoomDelta_ = 0.0f;
        carriedReloadPressed_ = false;
    }

    LiveGameHostConfig config_{};
    AppShellWin32Host host_{};
    ShellAudioCueTracker audioCueTracker_{};
    pp::audio::NullAudioBackend audioBackend_{};
    std::unique_ptr<pp::audio::AudioHudSession> audioHudSession_;
    std::unique_ptr<ZoneWalkSession> zoneWalk_;
    std::unique_ptr<FieldRuntime> fieldRuntime_;
    pp::visuals::VisualAssetPack visualPack_{};
    pp::visuals::ZoneVisualSession visualSession_{};
    std::optional<pp::visuals::VisualDrawSubmission> lastVisualSubmission_;
    pp::visuals::WindState windState_{};
    float todMinutesPerSecond_ = 0.0f;
    bool visualSessionInitialized_ = false;

    RawFrameInput externalControllerInput_{};
    bool hasExternalControllerInput_ = false;
    bool prevSecondaryAim_ = false;
    bool allowSprint_ = true;
    bool allowScopeAim_ = true;
    bool prevToggleEquip_ = false;
    bool prevToggleRadar_ = false;
    bool hasPrevToggleState_ = false;
    bool opticsBinocActive_ = false;
    bool opticsScopeActive_ = false;
    bool pendingCallBoxTrigger_ = false;
    float carriedLookYawRad_ = 0.0f;
    float carriedLookPitchRad_ = 0.0f;
    float carriedZoomDelta_ = 0.0f;
    bool carriedReloadPressed_ = false;
    bool cursorClipped_ = false;
    bool cursorHidden_ = false;
    bool modalLoopCursorReleased_ = false;
    bool prevAllowCustomCursor_ = false;
    bool initialized_ = false;
    bool exitEarly_ = false;
    std::uint64_t framesExecuted_ = 0;
    std::string startupSummary_;
    std::vector<std::string> warnings_;
    LiveGameHostFrameResult lastFrame_{};

#ifdef _WIN32
    HWND hwnd_ = nullptr;
    HCURSOR authenticMenuCursor_ = nullptr;
#endif
};

// Top-level entry point ready for Native/main.cpp to invoke.
// Starts LiveGameHost, steps headless frames up to config.maxFrames (or runs
// a non-blocking Win32 pump when !config.headless), and cleanly shuts down.
LiveGameHostResult RunLiveGameHost(const LiveGameHostConfig& config);

} // namespace pp::app
