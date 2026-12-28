#pragma once

#include "app/authentic_ui_layout.hpp"
#include "app/live_app_host.hpp"
#include "app/win32_display.hpp"
#include "app/win32_window_pump.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace pp::app {

// Encapsulates the Win32 window lifecycle (RegisterClassExW, CreateWindowExW,
// display-mode switching via win32_display.hpp, DPI tracking, non-blocking
// message pumping, and raw-mouse/cursor-clip binding) beside LiveGameHost so
// Native/main.cpp can stay minimal.
//
// Safe to construct and exercise headlessly: attachHost(...) + routeMessage(...)
// + syncDisplayIfChanged(...) operate purely on LiveGameHost without creating
// or showing an OS window.

enum class WindowCursorAction : std::uint8_t {
    UseOsDefault = 0,
    HideCursor = 1,
    ShowAuthenticMenu = 2,
};

struct Win32WindowAdapterConfig {
    std::wstring className = L"PreyNativeHostWindowClass";
    std::wstring title = L"Primal Prey";
    DisplayConfig initialDisplay{};
    bool showWindow = true;
    bool enableDpiAwareness = true;
};

class Win32WindowAdapter {
public:
    Win32WindowAdapter() noexcept = default;
    ~Win32WindowAdapter() noexcept { destroy(); }

    Win32WindowAdapter(const Win32WindowAdapter&) = delete;
    Win32WindowAdapter& operator=(const Win32WindowAdapter&) = delete;

    // Attaches a LiveGameHost without creating an OS window (headless routing).
    void attachHost(LiveGameHost& host) noexcept {
#ifdef _WIN32
        if (attachedHost_ != nullptr && attachedHost_ != &host) {
            attachedHost_->setAuthenticMenuCursor(nullptr);
        }
#endif
        attachedHost_ = &host;
        destroyed_ = false;
        windowMaximized_ = false;
        const DisplayConfig clean = sanitizeDisplayConfig(
            host.host().driver().controller().shell().display());
        lastDisplayMode_ = clean.mode;
        lastAppliedWidth_ = clean.width;
        lastAppliedHeight_ = clean.height;
        lastAppliedRefreshHz_ = clean.refreshHz;
        lastAppliedVsync_ = clean.vsync;
        if (clean.mode == DisplayMode::Windowed && clean.width > 0 && clean.height > 0) {
            savedWindowedWidth_ = clean.width;
            savedWindowedHeight_ = clean.height;
        }
#ifdef _WIN32
        attachedHost_->setAuthenticMenuCursor(authenticCursor_);
#endif
        refreshAuthenticCursorScale();
#ifdef _WIN32
        enforceActiveCursor();
#endif
    }

    // Routes a portable or Win32 window message directly to the attached host,
    // tracking DPI and destroy lifecycle without requiring a real HWND.
    WindowPumpResult routeMessage(std::uint32_t msg,
                                  std::uintptr_t wParam,
                                  std::intptr_t lParam) noexcept {
#ifdef _WIN32
        // Prevent Win32 GDI from erasing or painting over the D3D11 FLIP_DISCARD swapchain
        // (eliminates horizontal background-erase flicker on the Main Menu and during resizes).
        if (msg == WM_ERASEBKGND) {
            WindowPumpResult res{};
            res.handled = true;
            res.lResult = 1;
            return res;
        }
        if (msg == WM_PAINT) {
            if (hwnd_ != nullptr) {
                ValidateRect(hwnd_, nullptr);
            }
            WindowPumpResult res{};
            res.handled = true;
            res.lResult = 0;
            return res;
        }
#endif
        // Intercept Alt+Enter (both key-down and key-up) so it toggles
        // Windowed <-> BorderlessFullscreen instead of leaking as AppKey::Enter
        // or menu Confirm.
        if ((msg == win32_msg::kSysKeyDown || msg == win32_msg::kSysKeyUp) &&
            wParam == 0x0Du /* VK_RETURN */ &&
            (static_cast<std::uintptr_t>(lParam) & (static_cast<std::uintptr_t>(1) << 29)) != 0u) {
            WindowPumpResult res{};
            res.handled = true;
            if (msg == win32_msg::kSysKeyDown) {
                const bool isRepeat =
                    (static_cast<std::uintptr_t>(lParam) & (static_cast<std::uintptr_t>(1) << 30)) != 0u;
                if (!isRepeat) {
                    bool keepVisible = false;
#ifdef _WIN32
                    keepVisible = (hwnd_ != nullptr && IsWindowVisible(hwnd_) != FALSE);
#endif
                    toggleFullscreenBorderless(keepVisible);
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

        WindowPumpResult res{};
        if (attachedHost_ != nullptr) {
            res = attachedHost_->dispatchWindowMessage(msg, wParam, lParam);
        }
        if (res.sizeChanged && !res.minimized && !destroyed_ &&
            !(attachedHost_ != nullptr && attachedHost_->host().shouldQuit()) &&
            res.width > 0 && res.height > 0) {
            const bool isMaximized =
                (msg == win32_window_msg::kSize && wParam == win32_window_msg::kSizeMaximized);
            const bool isRestored =
                (msg == win32_window_msg::kSize && wParam == win32_window_msg::kSizeRestored);
            if (isMaximized) {
                windowMaximized_ = true;
            } else if (isRestored) {
                windowMaximized_ = false;
            }
            // Keep applied dimensions in sync with OS-driven WM_SIZE resizes so
            // syncDisplayIfChanged() does not call SetWindowPos and snap the window back.
            if (attachedHost_ != nullptr) {
                const DisplayConfig clean = sanitizeDisplayConfig(
                    attachedHost_->host().driver().controller().shell().display());
                lastAppliedWidth_ = clean.width;
                lastAppliedHeight_ = clean.height;
                if (!isMaximized && clean.mode == DisplayMode::Windowed &&
                    clean.width > 0 && clean.height > 0) {
                    savedWindowedWidth_ = clean.width;
                    savedWindowedHeight_ = clean.height;
                }
            } else {
                lastAppliedWidth_ = res.width;
                lastAppliedHeight_ = res.height;
                if (!isMaximized && lastDisplayMode_ == DisplayMode::Windowed) {
                    savedWindowedWidth_ = res.width;
                    savedWindowedHeight_ = res.height;
                }
            }
            refreshAuthenticCursorScale();
#ifdef _WIN32
            enforceActiveCursor();
#endif
        }
        if (res.displayChanged && !destroyed_ &&
            !(attachedHost_ != nullptr && attachedHost_->host().shouldQuit()) &&
            res.width > 0 && res.height > 0 &&
            lastDisplayMode_ != DisplayMode::Windowed) {
            bool keepVisible = false;
#ifdef _WIN32
            keepVisible = (hwnd_ != nullptr && IsWindowVisible(hwnd_) != FALSE);
#endif
            DisplayConfig next{};
            if (attachedHost_ != nullptr) {
                next = sanitizeDisplayConfig(
                    attachedHost_->host().driver().controller().shell().display());
            } else {
                next.mode = lastDisplayMode_;
                next.refreshHz = lastAppliedRefreshHz_;
                next.vsync = lastAppliedVsync_;
            }
            next.width = res.width;
            next.height = res.height;
            applyDisplayMode(next, keepVisible);
        } else if (res.displayChanged) {
#ifdef _WIN32
            enforceActiveCursor();
#endif
        }
        if (res.dpiChanged && !destroyed_ &&
            !(attachedHost_ != nullptr && attachedHost_->host().shouldQuit())) {
            const std::int32_t nextDpi = res.dpiX > 0 ? res.dpiX : res.dpiY;
            if (nextDpi > 0) {
                lastDpi_ = nextDpi;
            }
        }
        if (res.modalLoopEntered || res.modalLoopExited || res.closeRequested) {
#ifdef _WIN32
            enforceActiveCursor();
#endif
        }
        if (res.sizeChanged && res.minimized) {
#ifdef _WIN32
            enforceActiveCursor();
#endif
        }
        if (res.destroyReceived) {
#ifdef _WIN32
            if (attachedHost_ != nullptr) {
                attachedHost_->unbindWin32Window();
            }
            hwnd_ = nullptr;
#endif
            destroyed_ = true;
        }
        return res;
    }

    // Applies a DisplayConfig to the OS window (when present) and syncs the
    // host's FrameLimiter to the sanitized refresh/vsync configuration.
    bool applyDisplayMode(const DisplayConfig& config, bool showWindow = false) noexcept {
        if (destroyed_ || (attachedHost_ != nullptr && attachedHost_->host().shouldQuit())) {
            return false;
        }
        const DisplayConfig clean = sanitizeDisplayConfig(config);
        bool ok = true;
#ifdef _WIN32
        if (hwnd_ != nullptr) {
            ok = applyWindowDisplayMode(hwnd_, clean, showWindow);
            const int dpi = queryWindowDpi(hwnd_);
            if (dpi > 0) {
                lastDpi_ = dpi;
            }
        }
#else
        (void)showWindow;
#endif
        if (ok) {
            windowMaximized_ = false;
            if (clean.mode == DisplayMode::Windowed && clean.width > 0 && clean.height > 0) {
                savedWindowedWidth_ = clean.width;
                savedWindowedHeight_ = clean.height;
            }
            lastDisplayMode_ = clean.mode;
            lastAppliedWidth_ = clean.width;
            lastAppliedHeight_ = clean.height;
            lastAppliedRefreshHz_ = clean.refreshHz;
            lastAppliedVsync_ = clean.vsync;
            hasAppliedDisplay_ = true;
            ++displayApplyCount_;
            if (attachedHost_ != nullptr) {
                attachedHost_->host().driver().controller().shell().setDisplay(clean);
                attachedHost_->host().syncFrameLimiterFromDisplay();
            }
            refreshAuthenticCursorScale();
#ifdef _WIN32
            enforceActiveCursor();
#endif
        }
        return ok;
    }

    // Toggles cleanly between Windowed and BorderlessFullscreen, remembering
    // the previous windowed client dimensions so returning to Windowed restores them.
    bool toggleFullscreenBorderless(bool showWindow = false) noexcept {
        if (destroyed_ || (attachedHost_ != nullptr && attachedHost_->host().shouldQuit())) {
            return false;
        }
        DisplayConfig next{};
        if (attachedHost_ != nullptr) {
            next = sanitizeDisplayConfig(
                attachedHost_->host().driver().controller().shell().display());
        } else {
            next.mode = lastDisplayMode_;
            next.width = lastAppliedWidth_;
            next.height = lastAppliedHeight_;
            next.refreshHz = lastAppliedRefreshHz_;
            next.vsync = lastAppliedVsync_;
        }
        if (next.mode == DisplayMode::Windowed) {
            if (!windowMaximized_ && next.width > 0 && next.height > 0) {
                savedWindowedWidth_ = next.width;
                savedWindowedHeight_ = next.height;
            }
            next.mode = DisplayMode::BorderlessFullscreen;
        } else {
            next.mode = DisplayMode::Windowed;
            windowMaximized_ = false;
            if (savedWindowedWidth_ > 0 && savedWindowedHeight_ > 0) {
                next.width = savedWindowedWidth_;
                next.height = savedWindowedHeight_;
            }
        }
        return applyDisplayMode(next, showWindow);
    }

    // Re-applies display settings only when mode, resolution, refresh rate, or vsync changed.
    bool syncDisplayIfChanged(const DisplayConfig& config, bool showWindow = false) noexcept {
        if (destroyed_ || (attachedHost_ != nullptr && attachedHost_->host().shouldQuit())) {
            return false;
        }
        const DisplayConfig clean = sanitizeDisplayConfig(config);
        if (hasAppliedDisplay_ &&
            clean.mode == lastDisplayMode_ &&
            clean.width == lastAppliedWidth_ &&
            clean.height == lastAppliedHeight_ &&
            clean.refreshHz == lastAppliedRefreshHz_ &&
            clean.vsync == lastAppliedVsync_) {
            return false;
        }
        return applyDisplayMode(clean, showWindow);
    }

#ifdef _WIN32
    // Registers the window class, creates a real Win32 HWND, applies the initial
    // display mode, and binds the HWND to LiveGameHost for raw mouse and cursor clip.
    bool create(LiveGameHost& host,
                const Win32WindowAdapterConfig& config = {},
                std::string* outError = nullptr) noexcept {
        destroy();
        if (config.enableDpiAwareness) {
            LiveGameHost::enableProcessDpiAwareness();
        }
        hInstance_ = GetModuleHandleW(nullptr);
        className_ = config.className.empty() ? L"PreyNativeHostWindowClass" : config.className;
        title_ = config.title.empty() ? L"Primal Prey" : config.title;

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = &Win32WindowAdapter::windowProcThunk;
        wc.hInstance = hInstance_;
        wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
        wc.lpszClassName = className_.c_str();

        if (!RegisterClassExW(&wc)) {
            const DWORD err = GetLastError();
            if (err != ERROR_CLASS_ALREADY_EXISTS) {
                if (outError != nullptr) {
                    *outError = "RegisterClassExW failed (error " + std::to_string(err) + ")";
                }
                return false;
            }
        } else {
            classRegistered_ = true;
        }

        const DisplayConfig clean = sanitizeDisplayConfig(config.initialDisplay);
        DWORD style = windowStyleForDisplayMode(clean.mode);
        if (!config.showWindow) {
            style &= ~static_cast<DWORD>(WS_VISIBLE);
        }

        hwnd_ = CreateWindowExW(
            0,
            className_.c_str(),
            title_.c_str(),
            style,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            clean.width > 0 ? clean.width : 1280,
            clean.height > 0 ? clean.height : 720,
            nullptr,
            nullptr,
            hInstance_,
            this);
        if (hwnd_ == nullptr) {
            const DWORD err = GetLastError();
            if (outError != nullptr) {
                *outError = "CreateWindowExW failed (error " + std::to_string(err) + ")";
            }
            if (classRegistered_) {
                UnregisterClassW(className_.c_str(), hInstance_);
                classRegistered_ = false;
            }
            return false;
        }

        attachedHost_ = &host;
        destroyed_ = false;
        windowMaximized_ = false;
#ifdef _WIN32
        attachedHost_->setAuthenticMenuCursor(authenticCursor_);
#endif
        applyDisplayMode(clean, config.showWindow);
        host.bindWin32Window(hwnd_);
        host.setAuthenticMenuCursor(authenticCursor_);
        const int dpi = queryWindowDpi(hwnd_);
        if (dpi > 0) {
            lastDpi_ = dpi;
        }
        return true;
    }

    // Non-blocking message pump routing queued OS messages through windowProcThunk.
    std::size_t pumpMessages(std::size_t maxMessages = 0) noexcept {
        std::size_t count = 0;
        MSG msg{};
        while ((maxMessages == 0 || count < maxMessages) &&
               PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE) != FALSE) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            ++count;
        }
        return count;
    }

    HWND hwnd() const noexcept { return hwnd_; }

    // Loads Interface\cursors\c_menu.bmp scaled to the uniform 640x480 viewport scale.
    bool loadAuthenticCursor(const std::filesystem::path& homeRoot) noexcept {
        if (attachedHost_ != nullptr) {
            attachedHost_->setAuthenticMenuCursor(nullptr);
        }
        if (authenticCursor_ != nullptr && GetCursor() == authenticCursor_) {
            SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        }
        destroyWin32Cursor(authenticCursor_);
        authenticCursorScale_ = 1.0f;
        authenticCursorHomeRoot_.clear();
        if (homeRoot.empty()) {
            if (cursorAction() != WindowCursorAction::HideCursor && GetCursor() == nullptr) {
                SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
            }
            return false;
        }
        try {
            const float targetScale = std::clamp(
                computeCanvasViewport640x480(lastAppliedWidth_, lastAppliedHeight_).scale,
                1.0f, 8.0f);
            authenticCursor_ = loadAuthenticMenuCursor(homeRoot, targetScale);
            if (authenticCursor_ == nullptr) {
                if (cursorAction() != WindowCursorAction::HideCursor && GetCursor() == nullptr) {
                    SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
                }
                return false;
            }
            authenticCursorHomeRoot_ = homeRoot;
            authenticCursorScale_ = targetScale;
            if (attachedHost_ != nullptr) {
                attachedHost_->setAuthenticMenuCursor(authenticCursor_);
            }
            if (cursorAction() == WindowCursorAction::ShowAuthenticMenu) {
                SetCursor(authenticCursor_);
            }
            return true;
        } catch (...) {
            destroyWin32Cursor(authenticCursor_);
            authenticCursorScale_ = 1.0f;
            authenticCursorHomeRoot_.clear();
            if (attachedHost_ != nullptr) {
                attachedHost_->setAuthenticMenuCursor(nullptr);
            }
            if (cursorAction() != WindowCursorAction::HideCursor && GetCursor() == nullptr) {
                SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
            }
            return false;
        }
    }

    bool hasAuthenticCursor() const noexcept { return authenticCursor_ != nullptr; }

    // Handles WM_SETCURSOR (HTCLIENT) using cursorAction():
    //   HideCursor        -> SetCursor(nullptr) and return true
    //   ShowAuthenticMenu -> SetCursor(authenticCursor_) if loaded, else false
    //   UseOsDefault      -> return false so DefWindowProcW restores the OS cursor
    bool handleSetCursor() const noexcept {
        const WindowCursorAction action = cursorAction();
        if (action == WindowCursorAction::HideCursor) {
            SetCursor(nullptr);
            return true;
        }
        if (action == WindowCursorAction::ShowAuthenticMenu && authenticCursor_ != nullptr) {
            SetCursor(authenticCursor_);
            return true;
        }
        return false;
    }
#endif

    // Computes cursor policy from the attached LiveGameHost focus, minimize, and
    // state/settings flags (independent of enableCursorClip so LiveHunt still hides
    // the OS cursor even when clip is disabled).
    WindowCursorAction cursorAction() const noexcept {
        if (attachedHost_ == nullptr || attachedHost_->host().shouldQuit() ||
            attachedHost_->host().isMinimized() ||
            attachedHost_->isModalLoopCursorReleased() ||
            !attachedHost_->host().windowPump().accumulator().isFocused()) {
            return WindowCursorAction::UseOsDefault;
        }
        const auto& controller = attachedHost_->host().driver().controller();
        const AppState state = controller.shell().router().state();
        if (state == AppState::LiveHunt && !controller.isSettingsOpen()) {
            return WindowCursorAction::HideCursor;
        }
        return WindowCursorAction::ShowAuthenticMenu;
    }

    float authenticCursorScale() const noexcept { return authenticCursorScale_; }

    void destroy() noexcept {
#ifdef _WIN32
        if (attachedHost_ != nullptr) {
            attachedHost_->setAuthenticMenuCursor(nullptr);
        }
        if (authenticCursor_ != nullptr && GetCursor() == authenticCursor_) {
            SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        }
        destroyWin32Cursor(authenticCursor_);
        authenticCursorScale_ = 1.0f;
        authenticCursorHomeRoot_.clear();
        if (attachedHost_ != nullptr) {
            attachedHost_->unbindWin32Window();
        }
        if (hwnd_ != nullptr) {
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        if (classRegistered_ && !className_.empty()) {
            UnregisterClassW(className_.c_str(), hInstance_);
            classRegistered_ = false;
        }
#endif
        attachedHost_ = nullptr;
        hasAppliedDisplay_ = false;
        windowMaximized_ = false;
        destroyed_ = true;
    }

    bool hasAttachedHost() const noexcept { return attachedHost_ != nullptr; }
    bool isDestroyed() const noexcept { return destroyed_; }
    const std::wstring& title() const noexcept { return title_; }
    void setTitle(const std::wstring& title) noexcept {
        title_ = title.empty() ? L"Primal Prey" : title;
#ifdef _WIN32
        if (hwnd_ != nullptr) {
            SetWindowTextW(hwnd_, title_.c_str());
        }
#endif
    }
    DisplayMode lastDisplayMode() const noexcept { return lastDisplayMode_; }
    std::int32_t lastAppliedWidth() const noexcept { return lastAppliedWidth_; }
    std::int32_t lastAppliedHeight() const noexcept { return lastAppliedHeight_; }
    CanvasViewport640x480 canvasViewport() const noexcept {
        return computeCanvasViewport640x480(lastAppliedWidth_, lastAppliedHeight_);
    }
    HudScaleTransform hudScaleTransform() const noexcept {
        return computeHudScaleTransform(lastAppliedWidth_, lastAppliedHeight_);
    }
    std::int32_t lastAppliedRefreshHz() const noexcept { return lastAppliedRefreshHz_; }
    bool lastAppliedVsync() const noexcept { return lastAppliedVsync_; }
    std::int32_t savedWindowedWidth() const noexcept { return savedWindowedWidth_; }
    std::int32_t savedWindowedHeight() const noexcept { return savedWindowedHeight_; }
    std::int32_t lastDpi() const noexcept { return lastDpi_; }
    std::size_t displayApplyCount() const noexcept { return displayApplyCount_; }

private:
#ifdef _WIN32
    static LRESULT CALLBACK windowProcThunk(HWND hwnd,
                                            UINT msg,
                                            WPARAM wParam,
                                            LPARAM lParam) noexcept {
        if (msg == WM_NCCREATE) {
            const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            if (cs != nullptr && cs->lpCreateParams != nullptr) {
                SetWindowLongPtrW(
                    hwnd,
                    GWLP_USERDATA,
                    reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        auto* self = reinterpret_cast<Win32WindowAdapter*>(
            GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self != nullptr) {
            const WindowPumpResult res = self->routeMessage(
                static_cast<std::uint32_t>(msg),
                static_cast<std::uintptr_t>(wParam),
                static_cast<std::intptr_t>(lParam));
            if (msg == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT &&
                self->handleSetCursor()) {
                return TRUE;
            }
            if ((msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP) && wParam == VK_RETURN &&
                (static_cast<std::uintptr_t>(lParam) & (static_cast<std::uintptr_t>(1) << 29)) != 0) {
                return 0;
            }
            if (msg == WM_MENUCHAR) {
                // Suppress the system beep Windows plays after TranslateMessage emits
                // WM_SYSCHAR for our handled Alt+Enter toggle.
                return MAKELRESULT(0, MNC_CLOSE);
            }
            if (msg == WM_SYSCOMMAND && (wParam & 0xFFF0u) == SC_KEYMENU && lParam == 0) {
                // Prevent bare Alt / F10 from entering Windows' modal menu bar loop
                // and stalling input/rendering; Alt+Space passes lParam != 0 through.
                return 0;
            }
            if (msg == WM_CLOSE) {
                return 0;
            }
            if (msg == WM_DESTROY) {
                PostQuitMessage(0);
                return 0;
            }
            if (msg == WM_DPICHANGED && lParam != 0 &&
                !self->isDestroyed() &&
                !(self->attachedHost_ != nullptr && self->attachedHost_->host().shouldQuit()) &&
                self->lastDisplayMode() == DisplayMode::Windowed) {
                const auto* suggested = reinterpret_cast<const RECT*>(lParam);
                const int w = suggested->right - suggested->left;
                const int h = suggested->bottom - suggested->top;
                if (w > 0 && h > 0) {
                    SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, w, h,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
                return 0;
            }
            if (msg == WM_INPUT || msg == WM_SIZE || msg == WM_DPICHANGED ||
                msg == WM_DISPLAYCHANGE || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP ||
                msg == WM_ENTERSIZEMOVE || msg == WM_EXITSIZEMOVE ||
                msg == WM_ENTERMENULOOP || msg == WM_EXITMENULOOP) {
                return DefWindowProcW(hwnd, msg, wParam, lParam);
            }
            if (res.handled) {
                return 0;
            }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    HWND hwnd_ = nullptr;
    HINSTANCE hInstance_ = nullptr;
    HCURSOR authenticCursor_ = nullptr;
    std::filesystem::path authenticCursorHomeRoot_{};
    std::wstring className_;
    bool classRegistered_ = false;
#endif

    void enforceActiveCursor() const noexcept {
#ifdef _WIN32
        const WindowCursorAction action = cursorAction();
        if (action == WindowCursorAction::HideCursor) {
            SetCursor(nullptr);
        } else if (action == WindowCursorAction::ShowAuthenticMenu &&
                   authenticCursor_ != nullptr) {
            SetCursor(authenticCursor_);
        } else if ((authenticCursor_ != nullptr && GetCursor() == authenticCursor_) ||
                   GetCursor() == nullptr) {
            SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        }
#endif
    }

    void refreshAuthenticCursorScale() noexcept {
#ifdef _WIN32
        if (!authenticCursorHomeRoot_.empty()) {
            const float targetScale = std::clamp(
                computeCanvasViewport640x480(lastAppliedWidth_, lastAppliedHeight_).scale,
                1.0f, 8.0f);
            if (std::fabs(targetScale - authenticCursorScale_) > 0.01f) {
                if (attachedHost_ != nullptr) {
                    attachedHost_->setAuthenticMenuCursor(nullptr);
                }
                if (authenticCursor_ != nullptr && GetCursor() == authenticCursor_) {
                    SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
                }
                destroyWin32Cursor(authenticCursor_);
                authenticCursor_ = loadAuthenticMenuCursor(authenticCursorHomeRoot_, targetScale);
                authenticCursorScale_ = (authenticCursor_ != nullptr) ? targetScale : 1.0f;
                if (attachedHost_ != nullptr) {
                    attachedHost_->setAuthenticMenuCursor(authenticCursor_);
                }
                if (authenticCursor_ == nullptr) {
                    authenticCursorHomeRoot_.clear();
                    if (cursorAction() != WindowCursorAction::HideCursor && GetCursor() == nullptr) {
                        SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
                    }
                } else if (cursorAction() == WindowCursorAction::ShowAuthenticMenu) {
                    SetCursor(authenticCursor_);
                }
            }
        }
#endif
    }

    std::wstring title_ = L"Primal Prey";
    LiveGameHost* attachedHost_ = nullptr;
    float authenticCursorScale_ = 1.0f;
    DisplayMode lastDisplayMode_ = DisplayMode::Windowed;
    std::int32_t lastAppliedWidth_ = 1280;
    std::int32_t lastAppliedHeight_ = 720;
    std::int32_t lastAppliedRefreshHz_ = 60;
    bool lastAppliedVsync_ = true;
    std::int32_t savedWindowedWidth_ = 1280;
    std::int32_t savedWindowedHeight_ = 720;
    bool windowMaximized_ = false;
    std::int32_t lastDpi_ = kWin32DefaultDpi;
    std::size_t displayApplyCount_ = 0;
    bool hasAppliedDisplay_ = false;
    bool destroyed_ = false;
};

// Convenience entry point ready for Native/main.cpp to invoke directly.
// Chooses headless attachHost(...) when config.headless is true, or real Win32
// window creation/pumping via Win32WindowAdapter when !config.headless, and
// automatically syncs live display-config changes from the Settings overlay to
// the adapter and FrameLimiter each frame.
inline LiveGameHostResult RunLiveGameHostWithWindow(
    const LiveGameHostConfig& config,
    const Win32WindowAdapterConfig& windowConfig = {}) {
    LiveGameHost host;
    std::string err;
    if (!host.startup(config, &err)) {
        LiveGameHostResult fail{};
        fail.exitCode = 1;
        fail.started = false;
        fail.error = std::move(err);
        return fail;
    }
    if (host.exitEarly()) {
        LiveGameHostResult done{};
        done.exitCode = 0;
        done.started = false;
        done.exitEarly = true;
        done.startupSummary = host.host().hostSession().startup.message;
        return done;
    }

    Win32WindowAdapter adapter;
#ifdef _WIN32
    if (config.headless) {
        adapter.attachHost(host);
    } else {
        Win32WindowAdapterConfig effectiveWinCfg = windowConfig;
        effectiveWinCfg.initialDisplay =
            sanitizeDisplayConfig(host.host().driver().controller().shell().display());
        if (!adapter.create(host, effectiveWinCfg, &err)) {
            LiveGameHostResult fail = host.shutdown(false);
            fail.exitCode = 1;
            fail.started = false;
            fail.error = std::move(err);
            return fail;
        }
    }
#else
    (void)windowConfig;
    adapter.attachHost(host);
#endif

#ifdef _WIN32
    if (!host.homeDir().empty() && !adapter.hasAuthenticCursor()) {
        adapter.loadAuthenticCursor(std::filesystem::u8path(host.homeDir()));
    }
#endif

    const std::size_t limit = config.maxFrames;
    double prevWorkSeconds = 0.0;
    auto prevFrameStart = std::chrono::steady_clock::now();
    for (std::size_t i = 0; limit == 0 || i < limit; ++i) {
        const auto frameStart = std::chrono::steady_clock::now();
        const DisplayConfig& activeDisplay =
            host.host().driver().controller().shell().display();
        double frameDt = activeDisplay.refreshHz > 0
                             ? 1.0 / static_cast<double>(activeDisplay.refreshHz)
                             : (1.0 / 60.0);
        if (!config.headless && i > 0) {
            const double measuredDt =
                std::chrono::duration<double>(frameStart - prevFrameStart).count();
            if (std::isfinite(measuredDt) && measuredDt > 0.0) {
                frameDt = measuredDt;
            }
        }
        prevFrameStart = frameStart;
#ifdef _WIN32
        if (!config.headless) {
            adapter.pumpMessages();
        }
#endif
        if (adapter.isDestroyed()) {
            break;
        }
        adapter.syncDisplayIfChanged(
            host.host().driver().controller().shell().display(),
            !config.headless);
        const LiveGameHostFrameResult step = host.stepFrame(frameDt, prevWorkSeconds);
        const auto frameEnd = std::chrono::steady_clock::now();
        const double workSeconds =
            std::chrono::duration<double>(frameEnd - frameStart).count();
        prevWorkSeconds = (std::isfinite(workSeconds) && workSeconds > 0.0) ? workSeconds : 0.0;
#ifdef _WIN32
        if (!config.headless) {
            const FramePaceDecision pace =
                host.host().hostSession().frameLimiter.evaluate(prevWorkSeconds);
            AppShellWin32Host::paceFrame(pace);
        }
#endif
        if (step.exitRequested || adapter.isDestroyed()) {
            break;
        }
    }

    adapter.destroy();
    return host.shutdown(config.persistSettingsOnShutdown);
}

} // namespace pp::app
