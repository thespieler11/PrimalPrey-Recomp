#pragma once

// Single header-only IGameLoopHooks adapter inside Native/app/ for W1 to register
// as GameLoopHookRegistry::appShell in Native/main.cpp.
//
// Responsibilities:
//   - Raw mouse look (WM_INPUT with duplicate WM_MOUSEMOVE suppression), WASD/stick
//     movement, fire/reload/scope/crouch/sprint/pause bindings via ControlsState.
//   - Escape (or gamepad Start) toggles pause cleanly with rising-edge gating and
//     zeroed/released input on pause, non-Playing phase, minimize, or Alt-Tab focus loss.
//   - Window resize, DPI change tracking, borderless/fullscreen display state,
//     cursor-clip release, and FrameLimiter pacing in onPresent().
//
// Free of mandatory Win32 window creation so tests and headless runs execute
// identically without launching any visible window or executable.

#include "app/app_shell_win32_host.hpp"
#include "app/authentic_ui_layout.hpp"
#include "app/display_timing.hpp"
#include "app/field_session_bridge.hpp"
#include "app/frame_limiter.hpp"
#include "app/input_controls.hpp"
#include "app/win32_display.hpp"
#include "app/win32_window_pump.hpp"
#include "input/xinput_pad.hpp"
#include "renderer/game_loop.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>

namespace pp::app {

struct AppShellGameLoopHooksConfig {
    SensitivitySettings sensitivity{};
    DisplayConfig display{};
    int fpsCapOverride = 0;
    bool enableRawMouse = true;
    bool enableXInput = true;
    bool enableCursorClip = true;
    bool applyFramePacing = true; // Set false in headless tests to avoid Sleep/spin.
};

// Snapshot of keyboard/gamepad/mouse input routed to Menu and Paused screens.
// Always populated in onBeforeStep() on focused frames (even when allowGameplay
// is false) so menu hooks receive Up/Down/Left/Right/Enter/Escape and mouse
// move/click edges with uniform 640x480 coordinates.
struct MenuInputSnapshot {
    bool focused = false;
    bool upPressed = false;
    bool downPressed = false;
    bool leftPressed = false;
    bool rightPressed = false;
    bool confirmPressed = false;
    bool cancelPressed = false;
    bool mouseLeftDown = false;
    bool mouseLeftPressed = false;
    bool mouseLeftReleased = false;
    bool hasCursorPos = false;
    std::int32_t cursorX = 0;
    std::int32_t cursorY = 0;
    float virtualCursorX = 0.0f;
    float virtualCursorY = 0.0f;
    bool cursorInsideCanvas = false;
};

class AppShellGameLoopHooks final : public IGameLoopHooks {
public:
    explicit AppShellGameLoopHooks(const AppShellGameLoopHooksConfig& config = {}) noexcept
        : config_(config),
          controls_(config.sensitivity),
          display_(sanitizeDisplayConfig(config.display)) {
        if (display_.mode == DisplayMode::Windowed && display_.width > 0 && display_.height > 0) {
            savedWindowedWidth_ = display_.width;
            savedWindowedHeight_ = display_.height;
        }
        frameLimiter_.configureFromDisplay(display_, config_.fpsCapOverride);
    }

    ~AppShellGameLoopHooks() override {
        onShutdown();
    }

    AppShellGameLoopHooks(const AppShellGameLoopHooks&) = delete;
    AppShellGameLoopHooks& operator=(const AppShellGameLoopHooks&) = delete;

    // Routes a Win32 (or portable synthetic) window message into input & lifecycle state.
    WindowPumpResult routeWindowMessage(std::uint32_t msg,
                                        std::uintptr_t wParam,
                                        std::intptr_t lParam) noexcept {
        // Intercept Alt+Enter (both key-down and key-up) so it toggles
        // Windowed <-> BorderlessFullscreen instead of leaking as AppKey::Enter
        // or menu Confirm.
        if ((msg == win32_msg::kSysKeyDown || msg == win32_msg::kSysKeyUp) && wParam == 0x0Du &&
            (static_cast<std::uintptr_t>(lParam) & (static_cast<std::uintptr_t>(1) << 29)) != 0u) {
            WindowPumpResult res{};
            res.handled = true;
            if (msg == win32_msg::kSysKeyDown) {
                const bool isRepeat =
                    (static_cast<std::uintptr_t>(lParam) & (static_cast<std::uintptr_t>(1) << 30)) != 0u;
                if (!isRepeat) {
                    toggleFullscreenBorderless();
                }
            }
            return res;
        }
        // Do not leak Alt+Tab / Alt+Space / Alt+Esc as gameplay ToggleRadar,
        // menu Confirm, or Pause before DefWindowProcW handles window switching
        // or the system menu. Return handled=false on both key-down and key-up
        // so WndProc forwards the complete chord.
        if ((msg == win32_msg::kSysKeyDown || msg == win32_msg::kSysKeyUp) &&
            (wParam == 0x09u /* VK_TAB */ ||
             wParam == 0x20u /* VK_SPACE */ ||
             wParam == 0x1Bu /* VK_ESCAPE */) &&
            (static_cast<std::uintptr_t>(lParam) & (static_cast<std::uintptr_t>(1) << 29)) != 0u) {
            return WindowPumpResult{};
        }

        const WindowPumpResult res = windowPump_.dispatchMessage(msg, wParam, lParam);
        if (msg == win32_msg::kCaptureChanged) {
            // Do not synthesize a phantom mouseLeftReleased click in menus if
            // Windows steals mouse capture while LMB is held down.
            prevMenuMouseLeft_ = false;
            suppressMenuMouseRelease_ = false;
            lastMenuInput_.mouseLeftDown = false;
            lastMenuInput_.mouseLeftPressed = false;
            lastMenuInput_.mouseLeftReleased = false;
        }
        if (res.closeRequested || res.destroyReceived) {
            quitRequested_ = true;
            effectiveFocused_ = false;
            modalLoopCursorReleased_ = false;
            windowPump_.clearTransientState();
            controls_.releaseAll();
            suppressFireUntilRelease_ = false;
            resetMenuInputState();
            clearCarriedInput();
            updateCursorClip(false, false);
        } else if (quitRequested_) {
            effectiveFocused_ = false;
            windowPump_.accumulator().handleMessage(win32_msg::kKillFocus, 0, 0);
            windowPump_.clearTransientState();
            controls_.releaseAll();
            suppressFireUntilRelease_ = false;
            resetMenuInputState();
            clearCarriedInput();
            updateCursorClip(false, false);
        }
        if (msg == win32_msg::kKillFocus || !windowPump_.accumulator().isFocused()) {
            effectiveFocused_ = false;
            controls_.releaseAll();
            suppressFireUntilRelease_ = false;
            resetMenuInputState();
            clearCarriedInput();
            updateCursorClip(false, false);
        } else if (msg == win32_msg::kSetFocus || msg == win32_window_msg::kActivate) {
            effectiveFocused_ = !minimized_ && !quitRequested_;
            enforceActiveCursor();
        }
        if (res.modalLoopEntered) {
            modalLoopCursorReleased_ = true;
            controls_.releaseAll();
            suppressFireUntilRelease_ = false;
            resetMenuInputState();
            clearCarriedInput();
            updateCursorClip(false, false);
        }
        if (res.modalLoopExited) {
            modalLoopCursorReleased_ = false;
            enforceActiveCursor();
        }
        if (res.sizeChanged) {
            if (res.minimized || res.width <= 0 || res.height <= 0) {
                minimized_ = true;
                effectiveFocused_ = false;
                windowPump_.clearTransientState();
                controls_.releaseAll();
                suppressFireUntilRelease_ = false;
                resetMenuInputState();
                clearCarriedInput();
                updateCursorClip(false, false);
            } else if (!quitRequested_) {
                const bool wasMinimized = minimized_;
                minimized_ = false;
                if (wasMinimized) {
                    effectiveFocused_ = windowPump_.accumulator().isFocused() && !quitRequested_;
                }
                const bool isMaximized =
                    (msg == win32_window_msg::kSize && wParam == win32_window_msg::kSizeMaximized);
                const bool isRestored =
                    (msg == win32_window_msg::kSize && wParam == win32_window_msg::kSizeRestored);
                if (isMaximized) {
                    maximized_ = true;
                } else if (isRestored) {
                    maximized_ = false;
                }
                const std::int32_t prevSavedW = savedWindowedWidth_;
                const std::int32_t prevSavedH = savedWindowedHeight_;
                onResize(static_cast<std::uint32_t>(res.width),
                         static_cast<std::uint32_t>(res.height));
                if (isMaximized) {
                    savedWindowedWidth_ = prevSavedW;
                    savedWindowedHeight_ = prevSavedH;
                }
            }
        }
        if (res.displayChanged) {
            if (!quitRequested_ && res.width > 0 && res.height > 0 &&
                display_.mode != DisplayMode::Windowed) {
                DisplayConfig next = display_;
                next.width = res.width;
                next.height = res.height;
                setDisplay(next);
                windowPump_.resetCursorAnchor();
                fullscreenTogglePending_ = true;
            }
            enforceActiveCursor();
        }
        if (res.dpiChanged && !quitRequested_ && (res.dpiX > 0 || res.dpiY > 0)) {
            dpi_ = (res.dpiX > 0) ? res.dpiX : res.dpiY;
        }
        return res;
    }

    // Injects raw frame input for headless tests or external input sources.
    void setRawInputOverride(const RawFrameInput& input) noexcept {
        rawInputOverride_ = input;
        hasRawInputOverride_ = true;
    }
    void clearRawInputOverride() noexcept {
        rawInputOverride_ = RawFrameInput{};
        hasRawInputOverride_ = false;
    }

    // Optional per-frame zoom wheel delta forwarded into FieldWeaponInput::zoomDelta.
    void setPendingZoomDelta(float delta) noexcept {
        pendingZoomDelta_ = std::isfinite(delta) ? delta : 0.0f;
    }

    // Optional pause state sync if the host toggles GameLoopStepper::setPaused externally.
    void setAllowSprint(bool allow) noexcept { allowSprint_ = allow; }
    void setAllowScopeAim(bool allow) noexcept { allowScopeAim_ = allow; }

    void setPaused(bool paused) noexcept {
        if (paused != paused_) {
            paused_ = paused;
            pauseTogglePending_ = false;
            controls_.releaseAll();
            clearCarriedInput();
            if (paused_) {
                pendingResumeLatch_ = false;
                suppressFireUntilRelease_ = false;
                if (lastSeenPhase_ == GameLoopPhase::Playing && lastMenuInput_.mouseLeftDown) {
                    suppressMenuMouseRelease_ = true;
                }
                updateCursorClip(false, false);
            } else {
                pendingResumeLatch_ = true;
                suppressMenuMouseRelease_ = false;
                if (lastMenuInput_.mouseLeftDown) {
                    suppressFireUntilRelease_ = true;
                }
                if (lastSeenPhase_ == GameLoopPhase::Playing &&
                    effectiveFocused_ && !minimized_ && !modalLoopCursorReleased_ &&
                    !quitRequested_) {
                    keepCursorHiddenNoClip();
                }
            }
        }
    }

    bool paused() const noexcept { return paused_; }
    bool consumePauseToggle() noexcept {
        const bool toggled = pauseTogglePending_;
        pauseTogglePending_ = false;
        return toggled;
    }
    bool consumeFullscreenToggle() noexcept {
        const bool toggled = fullscreenTogglePending_;
        fullscreenTogglePending_ = false;
        return toggled;
    }
    void toggleFullscreenBorderless() noexcept {
        if (quitRequested_) {
            return;
        }
        DisplayConfig next = display_;
        if (next.mode == DisplayMode::Windowed) {
            if (!maximized_ && next.width > 0 && next.height > 0) {
                savedWindowedWidth_ = next.width;
                savedWindowedHeight_ = next.height;
            }
            next.mode = DisplayMode::BorderlessFullscreen;
        } else {
            next.mode = DisplayMode::Windowed;
            maximized_ = false;
            if (savedWindowedWidth_ > 0 && savedWindowedHeight_ > 0) {
                next.width = savedWindowedWidth_;
                next.height = savedWindowedHeight_;
            }
        }
        setDisplay(next);
        windowPump_.resetCursorAnchor();
        enforceActiveCursor();
        fullscreenTogglePending_ = true;
    }
    bool quitRequested() const noexcept { return quitRequested_; }
    bool isMinimized() const noexcept { return minimized_; }
    bool isCursorClipped() const noexcept { return cursorClipped_; }
    bool isCursorHidden() const noexcept { return cursorHidden_; }
    std::int32_t dpi() const noexcept { return dpi_; }
    float dpiScale() const noexcept { return dpiScaleFactor(dpi_); }
    bool hasCursorPos() const noexcept { return windowPump_.accumulator().hasCursorPos(); }
    std::int32_t cursorX() const noexcept { return windowPump_.accumulator().cursorX(); }
    std::int32_t cursorY() const noexcept { return windowPump_.accumulator().cursorY(); }
    CanvasViewport640x480 canvasViewport() const noexcept {
        return computeCanvasViewport640x480(display_.width, display_.height);
    }
    HudScaleTransform hudScaleTransform() const noexcept {
        return computeHudScaleTransform(display_.width, display_.height);
    }
    const ScreenButtonRect* hitTestScreenPoint(AuthenticScreen screen,
                                               std::int32_t clientX,
                                               std::int32_t clientY) const noexcept {
        return hitTestScreenButtons(screen, clientX, clientY, display_.width, display_.height);
    }
    const ScreenButtonRect* hitTestCursorOnScreen(AuthenticScreen screen) const noexcept {
        if (!hasCursorPos()) {
            return nullptr;
        }
        return hitTestScreenButtons(screen, cursorX(), cursorY(), display_.width, display_.height);
    }
    const DisplayConfig& display() const noexcept { return display_; }
    const FrameLimiter& frameLimiter() const noexcept { return frameLimiter_; }
    const FramePaceDecision& lastPaceDecision() const noexcept { return lastPaceDecision_; }
    const FrameInputSnapshot& lastSnapshot() const noexcept { return lastSnapshot_; }
    const MenuInputSnapshot& lastMenuInput() const noexcept { return lastMenuInput_; }
    const RawFrameInput& lastRawInput() const noexcept { return lastRawInput_; }
    float authenticCursorScale() const noexcept { return authenticCursorScale_; }
    ControlsState& controls() noexcept { return controls_; }
    const ControlsState& controls() const noexcept { return controls_; }
    Win32WindowPump& windowPump() noexcept { return windowPump_; }
    const Win32WindowPump& windowPump() const noexcept { return windowPump_; }

    void setDisplay(const DisplayConfig& display) noexcept {
        display_ = sanitizeDisplayConfig(display);
        if (display_.mode == DisplayMode::Windowed && display_.width > 0 && display_.height > 0) {
            savedWindowedWidth_ = display_.width;
            savedWindowedHeight_ = display_.height;
        }
        frameLimiter_.configureFromDisplay(display_, config_.fpsCapOverride);
        refreshAuthenticCursorScale();
        enforceActiveCursor();
    }

#ifdef _WIN32
    bool attachWindow(HWND hwnd) noexcept {
        if (hwnd == nullptr) {
            detachWindow();
            return false;
        }
        if (hwnd_ != nullptr && hwnd_ != hwnd) {
            updateCursorClip(false, false);
            windowPump_.detachRawMouse();
        }
        hwnd_ = hwnd;
        const int queriedDpi = queryWindowDpi(hwnd_);
        if (queriedDpi > 0) {
            dpi_ = queriedDpi;
        }
        if (config_.enableRawMouse) {
            RawMouseRegistrationOptions opts{};
            opts.captureMouse = false;
            opts.inputSink = false;
            return windowPump_.attachRawMouse(hwnd_, opts);
        }
        return true;
    }

    void detachWindow() noexcept {
        updateCursorClip(false, false);
        if (authenticCursor_ != nullptr && GetCursor() == authenticCursor_) {
            SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        }
        destroyWin32Cursor(authenticCursor_);
        authenticCursorScale_ = 1.0f;
        authenticCursorHomeRoot_.clear();
        if (hwnd_ != nullptr) {
            windowPump_.detachRawMouse();
            hwnd_ = nullptr;
        }
    }

    // Loads Interface\cursors\c_menu.bmp (11x19) from the given Home root,
    // scaled by the uniform 640x480 viewport scale factor (nearest-neighbor).
    bool loadAuthenticCursor(const std::filesystem::path& homeRoot) noexcept {
        if (authenticCursor_ != nullptr && GetCursor() == authenticCursor_) {
            SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        }
        destroyWin32Cursor(authenticCursor_);
        authenticCursorScale_ = 1.0f;
        authenticCursorHomeRoot_.clear();
        if (homeRoot.empty()) {
            if (!cursorHidden_ && GetCursor() == nullptr) {
                SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
            }
            return false;
        }
        try {
            const float targetScale = std::clamp(canvasViewport().scale, 1.0f, 8.0f);
            authenticCursor_ = loadAuthenticMenuCursor(homeRoot, targetScale);
            if (authenticCursor_ == nullptr) {
                if (!cursorHidden_ && GetCursor() == nullptr) {
                    SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
                }
                return false;
            }
            authenticCursorHomeRoot_ = homeRoot;
            authenticCursorScale_ = targetScale;
            if (!cursorHidden_ && effectiveFocused_ && !minimized_ && !modalLoopCursorReleased_ &&
                !quitRequested_) {
                SetCursor(authenticCursor_);
            }
            return true;
        } catch (...) {
            destroyWin32Cursor(authenticCursor_);
            authenticCursorScale_ = 1.0f;
            authenticCursorHomeRoot_.clear();
            if (!cursorHidden_ && GetCursor() == nullptr) {
                SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
            }
            return false;
        }
    }

    bool hasAuthenticCursor() const noexcept { return authenticCursor_ != nullptr; }

    // Call from WM_SETCURSOR (when LOWORD(lParam) == HTCLIENT).
    // During active FPS gameplay (cursorHidden_), hides the OS cursor cleanly
    // without ShowCursor refcount drift. In menus/pause, shows c_menu.bmp.
    // When unfocused (Alt-Tab / WM_KILLFOCUS / ctx.focused==false) or minimized,
    // returns false so DefWindowProcW restores the standard OS cursor.
    bool handleSetCursor() const noexcept {
        if (!effectiveFocused_ || minimized_ || modalLoopCursorReleased_ || quitRequested_) {
            return false;
        }
        if (cursorHidden_) {
            SetCursor(nullptr);
            return true;
        }
        if (authenticCursor_ == nullptr) {
            return false;
        }
        SetCursor(authenticCursor_);
        return true;
    }
#endif

    // --- IGameLoopHooks ---

    bool onInit(const GameLoopFrameContext& ctx) override {
        const bool viewportChanged = (ctx.viewportWidth > 0u && ctx.viewportHeight > 0u);
        if (viewportChanged) {
            DisplayConfig next = display_;
            next.width = static_cast<std::int32_t>(ctx.viewportWidth);
            next.height = static_cast<std::int32_t>(ctx.viewportHeight);
            display_ = sanitizeDisplayConfig(next);
            if (display_.mode == DisplayMode::Windowed && display_.width > 0 && display_.height > 0) {
                savedWindowedWidth_ = display_.width;
                savedWindowedHeight_ = display_.height;
            }
        }
        frameLimiter_.configureFromDisplay(display_, config_.fpsCapOverride);
        paused_ = (ctx.phase == GameLoopPhase::Paused) || ctx.paused;
        pendingResumeLatch_ = false;
        lastSeenPhase_ = ctx.phase;
        pauseTogglePending_ = false;
        fullscreenTogglePending_ = false;
        minimized_ = false;
        maximized_ = false;
        modalLoopCursorReleased_ = false;
        effectiveFocused_ = ctx.focused && windowPump_.accumulator().isFocused();
        if (viewportChanged) {
            refreshAuthenticCursorScale();
        }
        updateCursorClip(false, false);
        pendingZoomDelta_ = 0.0f;
        resetMenuInputState();
        clearCarriedInput();
        quitRequested_ = false;
        suppressFireUntilRelease_ = false;
        prevPrimaryFire_ = false;
        hasFrameStart_ = false;
        controls_.releaseAll();
        return true;
    }

    void onResize(std::uint32_t width, std::uint32_t height) override {
        if (quitRequested_ || width == 0u || height == 0u) {
            return;
        }
        const bool wasMinimized = minimized_;
        minimized_ = false;
        if (wasMinimized) {
            effectiveFocused_ = windowPump_.accumulator().isFocused() && !quitRequested_;
        }
        DisplayConfig next = display_;
        next.width = static_cast<std::int32_t>(width);
        next.height = static_cast<std::int32_t>(height);
        display_ = sanitizeDisplayConfig(next);
        if (display_.mode == DisplayMode::Windowed && display_.width > 0 && display_.height > 0) {
            savedWindowedWidth_ = display_.width;
            savedWindowedHeight_ = display_.height;
        }
        windowPump_.resetCursorAnchor();
        refreshAuthenticCursorScale();
        enforceActiveCursor();
    }

    void onBeforeStep(GameLoopFrameContext& ctx, FieldTickInput& input) override {
        frameStart_ = std::chrono::steady_clock::now();
        hasFrameStart_ = true;
        // Once the main loop resumes stepping, any Win32 modal loop has exited
        // even if a caller omitted WM_EXITSIZEMOVE / WM_EXITMENULOOP.
        const bool wasModalLoopCursorReleased = modalLoopCursorReleased_;
        modalLoopCursorReleased_ = false;

        RawFrameInput raw = hasRawInputOverride_
            ? rawInputOverride_
            : windowPump_.consumeFrameInput();

#ifdef _WIN32
        if (!hasRawInputOverride_ && config_.enableXInput && !raw.padConnected) {
            mergePadInput(raw, pollXInputSlotRaw(0));
        }
#endif

        const bool wasEffectiveFocused = effectiveFocused_;
        const bool effectiveFocused = ctx.focused && raw.focused && !minimized_ && !quitRequested_;
        effectiveFocused_ = effectiveFocused;
        raw.focused = effectiveFocused;
        lastRawInput_ = raw;

        // Populate MenuInputSnapshot on every frame before gameplay gating so
        // Menu/Paused screens always receive Up/Down/Left/Right/Enter/Escape
        // and mouse move/click edges in uniform 640x480 coordinates.
        const bool sameFrameLeftPress =
            !hasRawInputOverride_ && windowPump_.accumulator().lastConsumedLeftPress();
        const bool sameFrameLeftRelease =
            !hasRawInputOverride_ && windowPump_.accumulator().lastConsumedLeftRelease();
        const std::uint64_t sameFrameKeyPressMask =
            !hasRawInputOverride_ ? windowPump_.accumulator().lastConsumedKeyPressMask() : 0ULL;
        const std::uint64_t sameFrameKeyReleaseMask =
            !hasRawInputOverride_ ? windowPump_.accumulator().lastConsumedKeyReleaseMask() : 0ULL;
        const std::uint16_t sameFrameMousePressMask =
            !hasRawInputOverride_ ? windowPump_.accumulator().lastConsumedMousePressMask() : 0U;
        const std::uint16_t sameFrameMouseReleaseMask =
            !hasRawInputOverride_ ? windowPump_.accumulator().lastConsumedMouseReleaseMask() : 0U;
        const bool wasMenuMouseLeftHeld = prevMenuMouseLeft_;
        updateMenuInputSnapshot(raw, effectiveFocused, sameFrameLeftPress,
                                sameFrameLeftRelease, sameFrameKeyPressMask);

        // If external caller changed phase directly, keep paused_ and held-input
        // latches in sync so entering Playing from Menu/Loading/Paused never
        // leaks a held HUNT click or Escape press into frame-1 gunfire/pause,
        // and leaving Playing for Menu/Paused never leaks gameplay key edges or
        // an LMB release into the first frame of the destination screen.
        const GameLoopPhase prevPhase = lastSeenPhase_;
        bool externalPhaseSync = false;
        if (ctx.phase != GameLoopPhase::Playing && ctx.phase != GameLoopPhase::Paused) {
            if (prevPhase == GameLoopPhase::Playing) {
                suppressMenuEdgesForFrame();
                suppressMenuMouseRelease_ = lastMenuInput_.mouseLeftDown;
            } else if (prevPhase == GameLoopPhase::Paused && wasMenuMouseLeftHeld) {
                if (!lastMenuInput_.mouseLeftDown && !lastMenuInput_.mouseLeftPressed) {
                    // Returning Paused -> Menu while releasing a held pause-dialog click
                    // (e.g. QuickQuitDialog "yes" overlaps MainMenu "trophy_room") must
                    // not leak the trailing mouseLeftReleased edge into MainMenu.
                    lastMenuInput_.mouseLeftReleased = false;
                    suppressMenuMouseRelease_ = false;
                } else if (lastMenuInput_.mouseLeftDown && !lastMenuInput_.mouseLeftPressed) {
                    suppressMenuMouseRelease_ = true;
                } else {
                    if (lastMenuInput_.mouseLeftDown) {
                        // The release in a same-frame Paused->Menu up->down re-click belongs
                        // to the previous Paused press, not the new Menu click.
                        lastMenuInput_.mouseLeftReleased = false;
                    }
                    suppressMenuMouseRelease_ = false;
                }
            } else if (suppressMenuMouseRelease_) {
                if (lastMenuInput_.mouseLeftPressed ||
                    (sameFrameLeftPress && sameFrameLeftRelease)) {
                    if (lastMenuInput_.mouseLeftDown) {
                        // The release in a same-frame up->down re-click belongs to the
                        // suppressed prior press, not the new Menu click.
                        lastMenuInput_.mouseLeftReleased = false;
                    }
                    suppressMenuMouseRelease_ = false;
                } else if (!lastMenuInput_.mouseLeftDown && !lastMenuInput_.mouseLeftPressed) {
                    lastMenuInput_.mouseLeftReleased = false;
                    suppressMenuMouseRelease_ = false;
                }
            }
            pendingResumeLatch_ = false;
            prevPrimaryFire_ = false;
            suppressFireUntilRelease_ = false;
            if (paused_ || pauseTogglePending_) {
                paused_ = false;
                pauseTogglePending_ = false;
                controls_.releaseAll();
            }
        } else if ((ctx.phase == GameLoopPhase::Paused ||
                    (ctx.phase == GameLoopPhase::Playing && ctx.paused)) &&
                   !paused_) {
            externalPhaseSync = true;
            paused_ = true;
            pendingResumeLatch_ = false;
            pauseTogglePending_ = false;
            suppressFireUntilRelease_ = false;
            controls_.releaseAll();
            controls_.syncHeldFromRaw(raw);
            if (prevPhase == GameLoopPhase::Playing) {
                suppressMenuEdgesForFrame();
                suppressMenuMouseRelease_ = lastMenuInput_.mouseLeftDown;
            }
        } else if (ctx.phase == GameLoopPhase::Paused ||
                   (ctx.phase == GameLoopPhase::Playing && ctx.paused)) {
            if (prevPhase == GameLoopPhase::Playing) {
                suppressMenuEdgesForFrame();
                suppressMenuMouseRelease_ = lastMenuInput_.mouseLeftDown;
            } else if (suppressMenuMouseRelease_) {
                if (lastMenuInput_.mouseLeftPressed ||
                    (sameFrameLeftPress && sameFrameLeftRelease)) {
                    if (lastMenuInput_.mouseLeftDown) {
                        // The release in a same-frame up->down re-click belongs to the
                        // suppressed prior press, not the new Menu click.
                        lastMenuInput_.mouseLeftReleased = false;
                    }
                    suppressMenuMouseRelease_ = false;
                } else if (!lastMenuInput_.mouseLeftDown && !lastMenuInput_.mouseLeftPressed) {
                    lastMenuInput_.mouseLeftReleased = false;
                    suppressMenuMouseRelease_ = false;
                }
            }
        } else if (ctx.phase == GameLoopPhase::Playing && !ctx.paused &&
                   (paused_ || prevPhase != GameLoopPhase::Playing || pendingResumeLatch_)) {
            externalPhaseSync = true;
            const bool wasPaused = paused_ || pendingResumeLatch_;
            paused_ = false;
            pendingResumeLatch_ = false;
            pauseTogglePending_ = false;
            suppressMenuMouseRelease_ = false;
            controls_.releaseAll();
            RawFrameInput latchRaw = raw;
            if (!wasPaused && sameFrameKeyPressMask != 0ULL) {
                latchRaw.keyMask &= ~sameFrameKeyPressMask;
                // Never let an Escape / Pause key pressed on the exact transition
                // frame from Menu/Loading into Playing immediately pause frame 1.
                const ActionBinding& pauseBind = controls_.bindings().get(AppAction::Pause);
                if (raw.hasKey(AppKey::Escape)) {
                    latchRaw.setKey(AppKey::Escape, true);
                }
                if (pauseBind.primaryKey != AppKey::None && raw.hasKey(pauseBind.primaryKey)) {
                    latchRaw.setKey(pauseBind.primaryKey, true);
                }
                if (pauseBind.secondaryKey != AppKey::None && raw.hasKey(pauseBind.secondaryKey)) {
                    latchRaw.setKey(pauseBind.secondaryKey, true);
                }
            }
            const ActionBinding& fireBind = controls_.bindings().get(AppAction::PrimaryFire);
            auto keyPressedThisFrame = [sameFrameKeyPressMask](AppKey k) noexcept -> bool {
                return k != AppKey::None &&
                       (sameFrameKeyPressMask & (1ULL << static_cast<std::uint64_t>(k))) != 0ULL;
            };
            auto mousePressedThisFrame = [sameFrameMousePressMask](AppMouseBtn b) noexcept -> bool {
                return b != AppMouseBtn::None &&
                       (sameFrameMousePressMask &
                        static_cast<std::uint16_t>(1U << static_cast<std::uint16_t>(b))) != 0U;
            };
            const bool fireUsesLeftMouse = (fireBind.mouse == AppMouseBtn::Left);
            const bool preHeldLeftMouse =
                fireUsesLeftMouse && raw.hasMouse(AppMouseBtn::Left) && !sameFrameLeftPress;
            const bool preHeldOtherMouse =
                fireBind.mouse != AppMouseBtn::None && !fireUsesLeftMouse &&
                raw.hasMouse(fireBind.mouse) && !mousePressedThisFrame(fireBind.mouse);
            const bool preHeldPrimaryKey =
                fireBind.primaryKey != AppKey::None && raw.hasKey(fireBind.primaryKey) &&
                !keyPressedThisFrame(fireBind.primaryKey);
            const bool preHeldSecondaryKey =
                fireBind.secondaryKey != AppKey::None && raw.hasKey(fireBind.secondaryKey) &&
                !keyPressedThisFrame(fireBind.secondaryKey);
            const bool preHeldPad =
                fireBind.pad != AppPadBtn::None && raw.hasPad(fireBind.pad);
            if (preHeldLeftMouse || preHeldOtherMouse || preHeldPrimaryKey ||
                preHeldSecondaryKey || preHeldPad) {
                suppressFireUntilRelease_ = true;
            }
            // Drop any stale pending zoom delta queued while outside Playing.
            pendingZoomDelta_ = 0.0f;
            controls_.syncHeldFromRaw(latchRaw);
        }

        const bool allowGameplay =
            (ctx.phase == GameLoopPhase::Playing) && !paused_ && !ctx.paused && effectiveFocused;

        float zoomDelta = pendingZoomDelta_;
        pendingZoomDelta_ = 0.0f;

        // While holding SecondaryAim (RMB scope/aim) during live gameplay, route
        // mouse-wheel notches to scope zoom instead of accidentally cycling weapons.
        if (allowGameplay && controls_.actionHeld(raw, AppAction::SecondaryAim)) {
            if (raw.wheelNotches != 0) {
                zoomDelta += static_cast<float>(raw.wheelNotches);
                raw.wheelNotches = 0;
                raw.setMouse(AppMouseBtn::WheelUp, false);
                raw.setMouse(AppMouseBtn::WheelDown, false);
            } else {
                if (raw.hasMouse(AppMouseBtn::WheelUp)) {
                    zoomDelta += 1.0f;
                    raw.setMouse(AppMouseBtn::WheelUp, false);
                }
                if (raw.hasMouse(AppMouseBtn::WheelDown)) {
                    zoomDelta -= 1.0f;
                    raw.setMouse(AppMouseBtn::WheelDown, false);
                }
            }
        }

        float externalZoomScale = 1.0f;
        if (ctx.field != nullptr && ctx.field->hasSession()) {
            const float s = ctx.field->session().lookSensitivityScale();
            if (std::isfinite(s) && s > 0.0f) {
                externalZoomScale = s;
            }
        }

        // Clamp look dt (matching GameLoopConfig::maxFrameDtSeconds) so a post-hitch
        // or post-Alt-Tab frame never spins the camera via stick look.
        const double lookDtSeconds =
            (std::isfinite(ctx.rawDtSeconds) && ctx.rawDtSeconds > 0.0)
                ? std::min(ctx.rawDtSeconds, 0.10)
                : 0.0;

        // Pause binding (default Escape / Start) toggles pause on rising edge while
        // focused, including fast same-frame key/mouse taps (press + release before
        // polling). Only check the active Pause bindings so rebinding Pause away
        // from Escape does not allow a fast Escape tap to bypass the rebind.
        const ActionBinding& pauseBinding = controls_.bindings().get(AppAction::Pause);
        auto keyTapped = [sameFrameKeyPressMask](AppKey k) noexcept -> bool {
            return k != AppKey::None &&
                   (sameFrameKeyPressMask & (1ULL << static_cast<std::uint64_t>(k))) != 0ULL;
        };
        const bool sameFramePauseMouseTap =
            (pauseBinding.mouse == AppMouseBtn::Left)
                ? sameFrameLeftPress
                : (pauseBinding.mouse != AppMouseBtn::None &&
                   (sameFrameMousePressMask &
                    static_cast<std::uint16_t>(1U << static_cast<std::uint16_t>(pauseBinding.mouse))) != 0U);
        const bool sameFramePauseTap =
            !externalPhaseSync &&
            (prevPhase == GameLoopPhase::Playing || prevPhase == GameLoopPhase::Paused) &&
            (keyTapped(pauseBinding.primaryKey) ||
             keyTapped(pauseBinding.secondaryKey) ||
             sameFramePauseMouseTap);

        // Honor fast same-frame taps (press + release before polling) for
        // non-pause gameplay one-shot/toggle actions (e.g., 'M' radar/map, 'R'
        // reload, 'Q'/'E' equipment, 'F' mission info, weapon slots/cycling,
        // toggle crouch/sprint when enabled, and quick PrimaryFire shots).
        // Skip on transition frames (externalPhaseSync) and pause-tap frames so
        // menu keys/clicks or pause-frame inputs never leak into gameplay.
        RawFrameInput controlsRaw = raw;
        bool synthesizedGameplayTap = false;
        bool synthesizedFireTap = false;
        auto mouseTapped = [sameFrameLeftPress, sameFrameMousePressMask](AppMouseBtn b) noexcept -> bool {
            if (b == AppMouseBtn::Left) {
                return sameFrameLeftPress;
            }
            if (b == AppMouseBtn::Right || b == AppMouseBtn::Middle) {
                return (sameFrameMousePressMask &
                        static_cast<std::uint16_t>(1U << static_cast<std::uint16_t>(b))) != 0U;
            }
            return false;
        };
        if (allowGameplay && !externalPhaseSync && !sameFramePauseTap) {
            const bool anyTapEdge = (sameFrameKeyPressMask != 0ULL) ||
                                    sameFrameLeftPress ||
                                    (sameFrameMousePressMask != 0U);
            if (anyTapEdge) {
                constexpr AppAction kTapActions[] = {
                    AppAction::Reload,
                    AppAction::Slot1,
                    AppAction::Slot2,
                    AppAction::Slot3,
                    AppAction::Slot4,
                    AppAction::Slot5,
                    AppAction::Slot6,
                    AppAction::NextWeapon,
                    AppAction::PrevWeapon,
                    AppAction::ToggleEquipment,
                    AppAction::ToggleRadar,
                    AppAction::ToggleMissionInfo,
                };
                for (const AppAction act : kTapActions) {
                    const ActionBinding& bind = controls_.bindings().get(act);
                    if (!controls_.actionHeld(controlsRaw, act)) {
                        if (keyTapped(bind.primaryKey)) {
                            controlsRaw.setKey(bind.primaryKey, true);
                            synthesizedGameplayTap = true;
                        } else if (keyTapped(bind.secondaryKey)) {
                            controlsRaw.setKey(bind.secondaryKey, true);
                            synthesizedGameplayTap = true;
                        } else if (mouseTapped(bind.mouse)) {
                            controlsRaw.setMouse(bind.mouse, true);
                            synthesizedGameplayTap = true;
                        }
                    }
                }
                if (controls_.settings().toggleCrouch &&
                    !controls_.actionHeld(controlsRaw, AppAction::Crouch)) {
                    const ActionBinding& bind = controls_.bindings().get(AppAction::Crouch);
                    if (keyTapped(bind.primaryKey)) {
                        controlsRaw.setKey(bind.primaryKey, true);
                        synthesizedGameplayTap = true;
                    } else if (keyTapped(bind.secondaryKey)) {
                        controlsRaw.setKey(bind.secondaryKey, true);
                        synthesizedGameplayTap = true;
                    } else if (mouseTapped(bind.mouse)) {
                        controlsRaw.setMouse(bind.mouse, true);
                        synthesizedGameplayTap = true;
                    }
                }
                if (controls_.settings().toggleSprint &&
                    !controls_.actionHeld(controlsRaw, AppAction::Sprint)) {
                    const ActionBinding& bind = controls_.bindings().get(AppAction::Sprint);
                    if (keyTapped(bind.primaryKey)) {
                        controlsRaw.setKey(bind.primaryKey, true);
                        synthesizedGameplayTap = true;
                    } else if (keyTapped(bind.secondaryKey)) {
                        controlsRaw.setKey(bind.secondaryKey, true);
                        synthesizedGameplayTap = true;
                    } else if (mouseTapped(bind.mouse)) {
                        controlsRaw.setMouse(bind.mouse, true);
                        synthesizedGameplayTap = true;
                    }
                }
            }
            if (!suppressFireUntilRelease_ &&
                !controls_.actionHeld(controlsRaw, AppAction::PrimaryFire)) {
                const ActionBinding& fireBind = controls_.bindings().get(AppAction::PrimaryFire);
                if (mouseTapped(fireBind.mouse)) {
                    controlsRaw.setMouse(fireBind.mouse, true);
                    synthesizedGameplayTap = true;
                    synthesizedFireTap = true;
                } else if (keyTapped(fireBind.primaryKey)) {
                    controlsRaw.setKey(fireBind.primaryKey, true);
                    synthesizedGameplayTap = true;
                    synthesizedFireTap = true;
                } else if (keyTapped(fireBind.secondaryKey)) {
                    controlsRaw.setKey(fireBind.secondaryKey, true);
                    synthesizedGameplayTap = true;
                    synthesizedFireTap = true;
                }
            }
        }

        FrameInputSnapshot snap = controls_.update(
            controlsRaw, lookDtSeconds, allowGameplay, externalZoomScale);
        if (synthesizedGameplayTap) {
            controls_.syncHeldFromRaw(raw);
        }
        if (allowGameplay && suppressFireUntilRelease_) {
            const ActionBinding& fireBind = controls_.bindings().get(AppAction::PrimaryFire);
            auto keyReleasedThisFrame = [sameFrameKeyReleaseMask](AppKey k) noexcept -> bool {
                return k != AppKey::None &&
                       (sameFrameKeyReleaseMask & (1ULL << static_cast<std::uint64_t>(k))) != 0ULL;
            };
            const bool mouseFireHeld =
                fireBind.mouse != AppMouseBtn::None && raw.hasMouse(fireBind.mouse);
            const bool mouseFireReleasedThisFrame =
                (fireBind.mouse == AppMouseBtn::Left)
                    ? sameFrameLeftRelease
                    : (fireBind.mouse != AppMouseBtn::None &&
                       (sameFrameMouseReleaseMask &
                        static_cast<std::uint16_t>(1U << static_cast<std::uint16_t>(fireBind.mouse))) != 0U);
            const bool primaryKeyHeld =
                fireBind.primaryKey != AppKey::None && raw.hasKey(fireBind.primaryKey);
            const bool secondaryKeyHeld =
                fireBind.secondaryKey != AppKey::None && raw.hasKey(fireBind.secondaryKey);
            const bool padFireHeld =
                fireBind.pad != AppPadBtn::None && raw.hasPad(fireBind.pad);
            const bool allHeldBindingsRetapped =
                !padFireHeld &&
                (mouseFireHeld || primaryKeyHeld || secondaryKeyHeld) &&
                (!mouseFireHeld || mouseFireReleasedThisFrame) &&
                (!primaryKeyHeld || keyReleasedThisFrame(fireBind.primaryKey)) &&
                (!secondaryKeyHeld || keyReleasedThisFrame(fireBind.secondaryKey));
            if (!controls_.actionHeld(raw, AppAction::PrimaryFire) || allHeldBindingsRetapped) {
                suppressFireUntilRelease_ = false;
            } else {
                snap.primaryFire = false;
            }
        }
        lastSnapshot_ = snap;

        if (effectiveFocused && (snap.pausePressed || sameFramePauseTap) &&
            (ctx.phase == GameLoopPhase::Playing || ctx.phase == GameLoopPhase::Paused)) {
            paused_ = !paused_;
            pendingResumeLatch_ = false;
            pauseTogglePending_ = true;
            ctx.paused = paused_;
            if (paused_) {
                ctx.phase = GameLoopPhase::Paused;
            } else {
                ctx.phase = GameLoopPhase::Playing;
            }
            controls_.releaseAll();
            suppressFireUntilRelease_ =
                !paused_ && controls_.actionHeld(raw, AppAction::PrimaryFire);
            prevPrimaryFire_ = false;
            controls_.syncHeldFromRaw(raw);
            // Suppress menu navigation/cancel/confirm/mouse-click edges on the exact
            // pause-toggle frame so PauseMenu does not immediately consume the same
            // Escape press, a gameplay WASD/arrow movement key, or a gameplay LMB
            // release that coincided with opening it.
            // Keep prevMenu* latched so held keys do not re-fire next frame.
            suppressMenuEdgesForFrame();
            suppressMenuMouseRelease_ = paused_ && lastMenuInput_.mouseLeftDown;
            clearCarriedInput();
            input = FieldTickInput{};
            input.focused = effectiveFocused;
            lastSeenPhase_ = ctx.phase;
            updateCursorClip(ctx.phase == GameLoopPhase::Playing, effectiveFocused);
            return;
        }

        if (!allowGameplay || snap.released || paused_ || ctx.paused) {
            prevPrimaryFire_ = false;
            clearCarriedInput();
            input = FieldTickInput{};
            input.focused = effectiveFocused;
            lastSeenPhase_ = ctx.phase;
            updateCursorClip(false, false);
#ifdef _WIN32
            if (effectiveFocused && (!wasEffectiveFocused || wasModalLoopCursorReleased) && !minimized_) {
                if (authenticCursor_ != nullptr) {
                    SetCursor(authenticCursor_);
                } else if (GetCursor() == nullptr) {
                    SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
                }
            }
#endif
            return;
        }

        // Accumulate one-shot deltas so high-refresh frames where GameLoopStepper
        // runs 0 fixed-timestep substeps do not drop mouse look, zoom, or reload.
        const float frameYaw = std::isfinite(snap.lookYawDeltaRad) ? snap.lookYawDeltaRad : 0.0f;
        const float framePitch = std::isfinite(snap.lookPitchDeltaRad) ? snap.lookPitchDeltaRad : 0.0f;
        const float nextCarryYaw = carriedLookYawRad_ + frameYaw;
        const float nextCarryPitch = carriedLookPitchRad_ + framePitch;
        const float nextCarryZoom = carriedZoomDelta_ + zoomDelta;
        carriedLookYawRad_ = std::isfinite(nextCarryYaw) ? nextCarryYaw : 0.0f;
        carriedLookPitchRad_ = std::isfinite(nextCarryPitch) ? nextCarryPitch : 0.0f;
        carriedZoomDelta_ = std::isfinite(nextCarryZoom) ? nextCarryZoom : 0.0f;
        carriedReloadPressed_ = carriedReloadPressed_ || snap.reloadPressed;
        const bool fireRising = snap.primaryFire && !prevPrimaryFire_;
        prevPrimaryFire_ = snap.primaryFire;
        carriedFireTap_ = carriedFireTap_ || (synthesizedFireTap && snap.primaryFire) || fireRising;

        // Populate FieldTickInput::walk from normalized ControlsState snapshot.
        input.walk.forward = std::isfinite(snap.moveForward) ? snap.moveForward : 0.0f;
        input.walk.right = std::isfinite(snap.moveRight) ? snap.moveRight : 0.0f;
        input.walk.lookYawDeltaRad = carriedLookYawRad_;
        input.walk.lookPitchDeltaRad = carriedLookPitchRad_;
        input.walk.crouch = snap.crouch;
        input.walk.sprint = allowSprint_ && snap.sprint && !snap.crouch;
        if (input.walk.crouch) {
            input.walk.stance = pp::input::WalkStance::Crouch;
        } else if (input.walk.sprint) {
            input.walk.stance = pp::input::WalkStance::Sprint;
        } else {
            input.walk.stance = pp::input::WalkStance::Normal;
        }

        input.weapon = toFieldWeaponInput(snap, true, carriedZoomDelta_);
        if (!allowScopeAim_) {
            input.weapon.aimHeld = false;
        }
        input.weapon.reloadHeld = carriedReloadPressed_;
        if (carriedFireTap_) {
            input.weapon.fireHeld = true;
        }
        input.focused = true;
        lastSeenPhase_ = ctx.phase;
        updateCursorClip(true, true);
    }

    void onAfterStep(const GameLoopFrameContext& ctx) override {
        const bool inactive =
            ctx.phase != GameLoopPhase::Playing || ctx.paused || paused_ ||
            !ctx.focused || !effectiveFocused_ || minimized_ || quitRequested_;
        if (ctx.simStepsThisFrame > 0u || inactive) {
            clearCarriedInput();
        }
        if (inactive) {
            updateCursorClip(false, false);
        }
    }

    void onPresent(const GameLoopFrameContext& ctx) override {
        double elapsedSeconds = ctx.rawDtSeconds;
        if (hasFrameStart_) {
            const auto now = std::chrono::steady_clock::now();
            const double workSeconds = std::chrono::duration<double>(now - frameStart_).count();
            if (std::isfinite(workSeconds) && workSeconds >= 0.0) {
                elapsedSeconds = workSeconds;
            }
            hasFrameStart_ = false;
        }
        lastPaceDecision_ = frameLimiter_.evaluate(elapsedSeconds);
#ifdef _WIN32
        if (config_.applyFramePacing) {
            AppShellWin32Host::paceFrame(lastPaceDecision_);
        }
#endif
    }

    void onShutdown() override {
        hasFrameStart_ = false;
        effectiveFocused_ = false;
        modalLoopCursorReleased_ = false;
        pendingResumeLatch_ = false;
        prevPrimaryFire_ = false;
        suppressFireUntilRelease_ = false;
        controls_.releaseAll();
        resetMenuInputState();
        clearCarriedInput();
        windowPump_.clearTransientState();
        updateCursorClip(false, false);
#ifdef _WIN32
        detachWindow();
#endif
    }

private:
#ifdef _WIN32
    static RawFrameInput pollXInputSlotRaw(std::uint32_t slot) noexcept {
        RawFrameInput out{};
        const auto maybePad = pp::input::readXInputSlot(static_cast<DWORD>(slot));
        if (!maybePad.has_value() || !maybePad->connected) {
            out.padConnected = false;
            return out;
        }
        const pp::input::Pad& pad = *maybePad;
        out.padConnected = true;
        out.moveStickX = pad.left.x;
        out.moveStickY = pad.left.y;
        out.lookStickX = pad.right.x;
        out.lookStickY = pad.right.y;

        using C = pp::input::Control;
        auto mapBtn = [&](AppPadBtn dst, bool pressed) noexcept {
            if (pressed) {
                out.setPad(dst, true);
            }
        };
        mapBtn(AppPadBtn::South, pad.buttons.test(pp::input::index(C::South)));
        mapBtn(AppPadBtn::East, pad.buttons.test(pp::input::index(C::East)));
        mapBtn(AppPadBtn::West, pad.buttons.test(pp::input::index(C::West)));
        mapBtn(AppPadBtn::North, pad.buttons.test(pp::input::index(C::North)));
        mapBtn(AppPadBtn::LB, pad.buttons.test(pp::input::index(C::LB)));
        mapBtn(AppPadBtn::RB, pad.buttons.test(pp::input::index(C::RB)));
        mapBtn(AppPadBtn::L3, pad.buttons.test(pp::input::index(C::L3)));
        mapBtn(AppPadBtn::R3, pad.buttons.test(pp::input::index(C::R3)));
        mapBtn(AppPadBtn::Start, pad.buttons.test(pp::input::index(C::Start)));
        mapBtn(AppPadBtn::Back, pad.buttons.test(pp::input::index(C::Back)));
        mapBtn(AppPadBtn::DPadUp, pad.buttons.test(pp::input::index(C::Up)));
        mapBtn(AppPadBtn::DPadDown, pad.buttons.test(pp::input::index(C::Down)));
        mapBtn(AppPadBtn::DPadLeft, pad.buttons.test(pp::input::index(C::Left)));
        mapBtn(AppPadBtn::DPadRight, pad.buttons.test(pp::input::index(C::Right)));
        mapBtn(AppPadBtn::LT, pad.lt > 0.5f);
        mapBtn(AppPadBtn::RT, pad.rt > 0.5f);
        return out;
    }

    static void mergePadInput(RawFrameInput& dst, const RawFrameInput& pad) noexcept {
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
#endif

    void releaseCursorClipOnly() noexcept {
        cursorClipped_ = false;
#ifdef _WIN32
        ClipCursor(nullptr);
#endif
    }

    void keepCursorHiddenNoClip() noexcept {
        const bool wasHidden = cursorHidden_;
        cursorHidden_ = true;
        releaseCursorClipOnly();
        if (!wasHidden) {
            windowPump_.resetCursorAnchor();
        }
#ifdef _WIN32
        SetCursor(nullptr);
#endif
    }

    void enforceActiveCursor() noexcept {
        if (modalLoopCursorReleased_ || quitRequested_) {
            updateCursorClip(false, false);
            return;
        }
        const bool keepHidden =
            (lastSeenPhase_ == GameLoopPhase::Playing) && !paused_ && effectiveFocused_ && !minimized_;
        if (keepHidden) {
            keepCursorHiddenNoClip();
            return;
        }
        updateCursorClip(false, false);
#ifdef _WIN32
        if (effectiveFocused_ && !minimized_ && authenticCursor_ != nullptr) {
            SetCursor(authenticCursor_);
        } else if ((authenticCursor_ != nullptr && GetCursor() == authenticCursor_) ||
                   GetCursor() == nullptr) {
            SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        }
#endif
    }

    void updateCursorClip(bool activeGameplay, bool focused) noexcept {
        const bool wantHide = activeGameplay && focused && !minimized_;
        const bool wantClip = config_.enableCursorClip && wantHide;
        const bool wasHidden = cursorHidden_;
        const bool wasClipped = cursorClipped_;
        cursorHidden_ = wantHide;
        cursorClipped_ = wantClip;
        if ((wantHide && !wasHidden) || (wantClip && !wasClipped)) {
            // Drop any stale menu/pause or unclipped WM_MOUSEMOVE anchor so entering gameplay never jumps.
            windowPump_.resetCursorAnchor();
        }
#ifdef _WIN32
        const auto restoreVisibleCursor = [&]() noexcept {
            if (wasHidden || GetCursor() == nullptr) {
                SetCursor(authenticCursor_ != nullptr
                              ? authenticCursor_
                              : LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
            }
        };
        const auto restoreOsArrowIfOwned = [&]() noexcept {
            if (wasHidden ||
                (authenticCursor_ != nullptr && GetCursor() == authenticCursor_) ||
                GetCursor() == nullptr) {
                SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
            }
        };
        if (hwnd_ == nullptr) {
            if (wantHide && !wasHidden) {
                SetCursor(nullptr);
            } else if (!wantHide && effectiveFocused_ && !minimized_ && !modalLoopCursorReleased_) {
                restoreVisibleCursor();
            } else if (!wantHide) {
                restoreOsArrowIfOwned();
            }
            return;
        }
        if (wantClip) {
            RECT client{};
            if (GetClientRect(hwnd_, &client) != FALSE &&
                client.right > client.left && client.bottom > client.top) {
                POINT tl{client.left, client.top};
                POINT br{client.right, client.bottom};
                ClientToScreen(hwnd_, &tl);
                ClientToScreen(hwnd_, &br);
                RECT clip{tl.x, tl.y, br.x, br.y};
                ClipCursor(&clip);
                if (!wasHidden) {
                    SetCursor(nullptr);
                }
            } else {
                cursorClipped_ = false;
                cursorHidden_ = false;
                ClipCursor(nullptr);
                if (effectiveFocused_ && !minimized_ && !modalLoopCursorReleased_) {
                    restoreVisibleCursor();
                } else {
                    restoreOsArrowIfOwned();
                }
            }
        } else {
            ClipCursor(nullptr);
            if (wantHide && !wasHidden) {
                SetCursor(nullptr);
            } else if (!wantHide && effectiveFocused_ && !minimized_ && !modalLoopCursorReleased_) {
                restoreVisibleCursor();
            } else if (!wantHide) {
                restoreOsArrowIfOwned();
            }
        }
#endif
    }

    void refreshAuthenticCursorScale() noexcept {
#ifdef _WIN32
        if (!authenticCursorHomeRoot_.empty()) {
            const float targetScale = std::clamp(canvasViewport().scale, 1.0f, 8.0f);
            if (std::fabs(targetScale - authenticCursorScale_) > 0.01f) {
                if (authenticCursor_ != nullptr && GetCursor() == authenticCursor_) {
                    SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
                }
                destroyWin32Cursor(authenticCursor_);
                authenticCursor_ = loadAuthenticMenuCursor(authenticCursorHomeRoot_, targetScale);
                authenticCursorScale_ = (authenticCursor_ != nullptr) ? targetScale : 1.0f;
                if (authenticCursor_ == nullptr) {
                    authenticCursorHomeRoot_.clear();
                    if (!cursorHidden_ && GetCursor() == nullptr) {
                        SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
                    }
                } else if (!cursorHidden_ && effectiveFocused_ && !minimized_ &&
                           !modalLoopCursorReleased_ && !quitRequested_) {
                    SetCursor(authenticCursor_);
                }
            }
        }
#endif
    }

    void suppressMenuEdgesForFrame() noexcept {
        lastMenuInput_.upPressed = false;
        lastMenuInput_.downPressed = false;
        lastMenuInput_.leftPressed = false;
        lastMenuInput_.rightPressed = false;
        lastMenuInput_.cancelPressed = false;
        lastMenuInput_.confirmPressed = false;
        lastMenuInput_.mouseLeftPressed = false;
        lastMenuInput_.mouseLeftReleased = false;
    }

    void resetMenuInputState() noexcept {
        prevMenuUp_ = false;
        prevMenuDown_ = false;
        prevMenuLeft_ = false;
        prevMenuRight_ = false;
        prevMenuConfirm_ = false;
        prevMenuCancel_ = false;
        prevMenuMouseLeft_ = false;
        suppressMenuMouseRelease_ = false;
        lastMenuInput_ = MenuInputSnapshot{};
    }

    void updateMenuInputSnapshot(const RawFrameInput& raw,
                                 bool focused,
                                 bool sameFrameLeftPress = false,
                                 bool sameFrameLeftRelease = false,
                                 std::uint64_t sameFrameKeyPressMask = 0ULL) noexcept {
        MenuInputSnapshot out{};
        out.focused = focused;
        const bool hasPos = hasCursorPos();
        out.hasCursorPos = hasPos;
        if (hasPos) {
            out.cursorX = cursorX();
            out.cursorY = cursorY();
            const CanvasViewport640x480 vp = canvasViewport();
            const CanvasPoint virt = vp.clientToVirtual(
                static_cast<float>(out.cursorX), static_cast<float>(out.cursorY));
            out.virtualCursorX = virt.x;
            out.virtualCursorY = virt.y;
            out.cursorInsideCanvas = vp.isInsideCanvas(
                static_cast<float>(out.cursorX), static_cast<float>(out.cursorY));
        }

        if (!focused) {
            prevMenuUp_ = false;
            prevMenuDown_ = false;
            prevMenuLeft_ = false;
            prevMenuRight_ = false;
            prevMenuConfirm_ = false;
            prevMenuCancel_ = false;
            prevMenuMouseLeft_ = false;
            suppressMenuMouseRelease_ = false;
            lastMenuInput_ = out;
            return;
        }

        auto tap = [sameFrameKeyPressMask](AppKey k) noexcept -> bool {
            return k != AppKey::None &&
                   (sameFrameKeyPressMask & (1ULL << static_cast<std::uint64_t>(k))) != 0ULL;
        };
        const bool stickXFinite = raw.padConnected && std::isfinite(raw.moveStickX);
        const bool stickYFinite = raw.padConnected && std::isfinite(raw.moveStickY);
        const bool up = raw.hasKey(AppKey::Up) || raw.hasKey(AppKey::W) ||
                        raw.hasPad(AppPadBtn::DPadUp) || (stickYFinite && raw.moveStickY > 0.6f);
        const bool down = raw.hasKey(AppKey::Down) || raw.hasKey(AppKey::S) ||
                          raw.hasPad(AppPadBtn::DPadDown) || (stickYFinite && raw.moveStickY < -0.6f);
        const bool left = raw.hasKey(AppKey::Left) || raw.hasKey(AppKey::A) ||
                          raw.hasPad(AppPadBtn::DPadLeft) || (stickXFinite && raw.moveStickX < -0.6f);
        const bool right = raw.hasKey(AppKey::Right) || raw.hasKey(AppKey::D) ||
                           raw.hasPad(AppPadBtn::DPadRight) || (stickXFinite && raw.moveStickX > 0.6f);
        const bool confirm = controls_.actionHeld(raw, AppAction::Confirm) ||
                             raw.hasKey(AppKey::Enter);
        const bool cancel = controls_.actionHeld(raw, AppAction::Cancel) ||
                            controls_.actionHeld(raw, AppAction::Pause) ||
                            raw.hasKey(AppKey::Escape);
        const ActionBinding& confirmBinding = controls_.bindings().get(AppAction::Confirm);
        const ActionBinding& cancelBinding = controls_.bindings().get(AppAction::Cancel);
        const ActionBinding& pauseBinding = controls_.bindings().get(AppAction::Pause);
        const bool upTap = tap(AppKey::Up) || tap(AppKey::W);
        const bool downTap = tap(AppKey::Down) || tap(AppKey::S);
        const bool leftTap = tap(AppKey::Left) || tap(AppKey::A);
        const bool rightTap = tap(AppKey::Right) || tap(AppKey::D);
        const bool confirmTap = tap(AppKey::Enter) ||
                                tap(confirmBinding.primaryKey) ||
                                tap(confirmBinding.secondaryKey);
        const bool cancelTap = tap(AppKey::Escape) ||
                               tap(cancelBinding.primaryKey) ||
                               tap(cancelBinding.secondaryKey) ||
                               tap(pauseBinding.primaryKey) ||
                               tap(pauseBinding.secondaryKey);
        const bool mouseLeft = raw.hasMouse(AppMouseBtn::Left);
        const bool mouseLeftPulse = sameFrameLeftPress && !mouseLeft && !prevMenuMouseLeft_;
        const bool mouseLeftReclick = sameFrameLeftPress && sameFrameLeftRelease;

        out.upPressed = (up && !prevMenuUp_) || upTap;
        out.downPressed = (down && !prevMenuDown_) || downTap;
        out.leftPressed = (left && !prevMenuLeft_) || leftTap;
        out.rightPressed = (right && !prevMenuRight_) || rightTap;
        out.confirmPressed = (confirm && !prevMenuConfirm_) || confirmTap;
        out.cancelPressed = (cancel && !prevMenuCancel_) || cancelTap;
        out.mouseLeftDown = mouseLeft;
        out.mouseLeftPressed =
            ((mouseLeft || sameFrameLeftPress) && !prevMenuMouseLeft_) || mouseLeftReclick;
        out.mouseLeftReleased =
            (!mouseLeft && prevMenuMouseLeft_) || mouseLeftPulse || mouseLeftReclick;

        prevMenuUp_ = up;
        prevMenuDown_ = down;
        prevMenuLeft_ = left;
        prevMenuRight_ = right;
        prevMenuConfirm_ = confirm;
        prevMenuCancel_ = cancel;
        prevMenuMouseLeft_ = mouseLeft;

        lastMenuInput_ = out;
    }

    void clearCarriedInput() noexcept {
        pendingZoomDelta_ = 0.0f;
        carriedLookYawRad_ = 0.0f;
        carriedLookPitchRad_ = 0.0f;
        carriedZoomDelta_ = 0.0f;
        carriedReloadPressed_ = false;
        carriedFireTap_ = false;
    }

    AppShellGameLoopHooksConfig config_{};
    ControlsState controls_{};
    Win32WindowPump windowPump_{};
    DisplayConfig display_{};
    FrameLimiter frameLimiter_{};
    FramePaceDecision lastPaceDecision_{};
    std::chrono::steady_clock::time_point frameStart_{};
    bool hasFrameStart_ = false;
    FrameInputSnapshot lastSnapshot_{};
    RawFrameInput lastRawInput_{};
    MenuInputSnapshot lastMenuInput_{};
    bool prevMenuUp_ = false;
    bool prevMenuDown_ = false;
    bool prevMenuLeft_ = false;
    bool prevMenuRight_ = false;
    bool prevMenuConfirm_ = false;
    bool prevMenuCancel_ = false;
    bool prevMenuMouseLeft_ = false;
    bool suppressMenuMouseRelease_ = false;
    float authenticCursorScale_ = 1.0f;
    RawFrameInput rawInputOverride_{};
    bool hasRawInputOverride_ = false;
    float pendingZoomDelta_ = 0.0f;
    float carriedLookYawRad_ = 0.0f;
    float carriedLookPitchRad_ = 0.0f;
    float carriedZoomDelta_ = 0.0f;
    bool carriedReloadPressed_ = false;
    bool allowSprint_ = true;
    bool allowScopeAim_ = true;
    bool carriedFireTap_ = false;
    bool prevPrimaryFire_ = false;
    std::int32_t dpi_ = kWin32DefaultDpi;
    bool minimized_ = false;
    bool maximized_ = false;
    bool modalLoopCursorReleased_ = false;
    bool effectiveFocused_ = true;
    bool paused_ = false;
    bool pendingResumeLatch_ = false;
    GameLoopPhase lastSeenPhase_ = GameLoopPhase::Menu;
    bool pauseTogglePending_ = false;
    bool fullscreenTogglePending_ = false;
    std::int32_t savedWindowedWidth_ = 1280;
    std::int32_t savedWindowedHeight_ = 720;
    bool quitRequested_ = false;
    bool suppressFireUntilRelease_ = false;
    bool cursorClipped_ = false;
    bool cursorHidden_ = false;
#ifdef _WIN32
    HWND hwnd_ = nullptr;
    HCURSOR authenticCursor_ = nullptr;
    std::filesystem::path authenticCursorHomeRoot_{};
#endif
};

} // namespace pp::app
