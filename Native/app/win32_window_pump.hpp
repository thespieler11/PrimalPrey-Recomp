#pragma once

#include "app/win32_input.hpp"
#include "app/win32_raw_input_reg.hpp"

#include <cstdint>

namespace pp::app {

// Minimal WndProc-friendly message dispatcher combining Win32InputAccumulator,
// raw-mouse registration (win32_raw_input_reg.hpp), and WM_INPUT consumption.
// Portable window-lifecycle message constants mirror <windows.h> so the
// dispatcher remains unit-testable on non-Windows hosts as well.

namespace win32_window_msg {
#ifdef _WIN32
inline constexpr std::uint32_t kDestroy = WM_DESTROY;
inline constexpr std::uint32_t kActivate = WM_ACTIVATE;
inline constexpr std::uint32_t kSize = WM_SIZE;
inline constexpr std::uintptr_t kActivateInactive = WA_INACTIVE;
inline constexpr std::uintptr_t kSizeRestored = SIZE_RESTORED;
inline constexpr std::uintptr_t kSizeMinimized = SIZE_MINIMIZED;
inline constexpr std::uintptr_t kSizeMaximized = SIZE_MAXIMIZED;
inline constexpr std::uint32_t kClose = WM_CLOSE;
inline constexpr std::uint32_t kDisplayChange = WM_DISPLAYCHANGE;
inline constexpr std::uint32_t kEnterMenuLoop = WM_ENTERMENULOOP;
inline constexpr std::uint32_t kExitMenuLoop = WM_EXITMENULOOP;
inline constexpr std::uint32_t kEnterSizeMove = WM_ENTERSIZEMOVE;
inline constexpr std::uint32_t kExitSizeMove = WM_EXITSIZEMOVE;
#ifdef WM_DPICHANGED
inline constexpr std::uint32_t kDpiChanged = WM_DPICHANGED;
#else
inline constexpr std::uint32_t kDpiChanged = 0x02E0u;
#endif
#else
inline constexpr std::uint32_t kDestroy = 0x0002u;
inline constexpr std::uint32_t kActivate = 0x0006u;
inline constexpr std::uint32_t kSize = 0x0005u;
inline constexpr std::uintptr_t kActivateInactive = 0u;
inline constexpr std::uintptr_t kSizeRestored = 0u;
inline constexpr std::uintptr_t kSizeMinimized = 1u;
inline constexpr std::uintptr_t kSizeMaximized = 2u;
inline constexpr std::uint32_t kClose = 0x0010u;
inline constexpr std::uint32_t kDisplayChange = 0x007Eu;
inline constexpr std::uint32_t kEnterMenuLoop = 0x0211u;
inline constexpr std::uint32_t kExitMenuLoop = 0x0212u;
inline constexpr std::uint32_t kEnterSizeMove = 0x0231u;
inline constexpr std::uint32_t kExitSizeMove = 0x0232u;
inline constexpr std::uint32_t kDpiChanged = 0x02E0u;
#endif
} // namespace win32_window_msg

struct WindowPumpResult {
    bool handled = false;
    bool closeRequested = false;
    bool destroyReceived = false;
    bool sizeChanged = false;
    bool minimized = false;
    bool displayChanged = false;
    bool dpiChanged = false;
    bool modalLoopEntered = false;
    bool modalLoopExited = false;
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::int32_t dpiX = 0;
    std::int32_t dpiY = 0;
};

class Win32WindowPump {
public:
    Win32WindowPump() noexcept = default;

    Win32InputAccumulator& accumulator() noexcept { return accumulator_; }
    const Win32InputAccumulator& accumulator() const noexcept { return accumulator_; }

    bool isRawMouseAttached() const noexcept { return rawMouseAttached_; }
    bool isFocused() const noexcept { return accumulator_.isFocused(); }

    void resetCursorAnchor() noexcept { accumulator_.resetCursorAnchor(); }
    void clearTransientState() noexcept { accumulator_.clearTransientState(); }

    RawFrameInput consumeFrameInput() noexcept {
        return accumulator_.consumeFrameInput();
    }

#ifdef _WIN32
    // Registers raw mouse WM_INPUT delivery for hwnd.
    bool attachRawMouse(
        HWND hwnd,
        const RawMouseRegistrationOptions& options = RawMouseRegistrationOptions{}) noexcept {
        if (registerRawMouseDevice(hwnd, true, options)) {
            rawMouseAttached_ = true;
            accumulator_.setRawMousePreferred(true);
            return true;
        }
        return false;
    }

    // Unregisters raw mouse WM_INPUT delivery and clears attached state.
    bool detachRawMouse() noexcept {
        if (!rawMouseAttached_) {
            accumulator_.setRawMousePreferred(false);
            return true;
        }
        const bool ok = unregisterRawMouseDevice();
        if (ok) {
            rawMouseAttached_ = false;
            accumulator_.setRawMousePreferred(false);
        }
        return ok;
    }
#endif

    // Dispatches a single Win32 message into input accumulation and lifecycle flags.
    // On Windows, WM_INPUT packets are forwarded directly to handleRawMouseInput.
    WindowPumpResult dispatchMessage(
        std::uint32_t msg,
        std::uintptr_t wParam,
        std::intptr_t lParam) noexcept {
        WindowPumpResult res{};

        switch (msg) {
        case win32_window_msg::kClose:
            accumulator_.handleMessage(win32_msg::kKillFocus, 0, 0);
            res.handled = true;
            res.closeRequested = true;
            return res;

        case win32_window_msg::kDestroy:
            accumulator_.handleMessage(win32_msg::kKillFocus, 0, 0);
#ifdef _WIN32
            detachRawMouse();
#endif
            res.handled = true;
            res.destroyReceived = true;
            return res;

        case win32_window_msg::kActivate: {
            const std::uint32_t activeState = static_cast<std::uint32_t>(wParam & 0xFFFFu);
            const bool isMinimized = ((wParam >> 16) & 0xFFFFu) != 0u;
            if (activeState == win32_window_msg::kActivateInactive || isMinimized) {
                accumulator_.handleMessage(win32_msg::kKillFocus, 0, 0);
            } else {
                accumulator_.handleMessage(win32_msg::kSetFocus, 0, 0);
            }
            res.handled = true;
            return res;
        }

        case win32_window_msg::kSize:
            res.handled = true;
            res.sizeChanged = true;
            res.width = static_cast<std::int32_t>(static_cast<std::uint32_t>(lParam) & 0xFFFFu);
            res.height = static_cast<std::int32_t>((static_cast<std::uint32_t>(lParam) >> 16) & 0xFFFFu);
            res.minimized = (wParam == win32_window_msg::kSizeMinimized) ||
                            res.width == 0 || res.height == 0;
            if (res.minimized) {
                accumulator_.clearPointerState();
            } else {
                accumulator_.resetCursorAnchor();
            }
            return res;

        case win32_window_msg::kDisplayChange:
            res.handled = true;
            res.displayChanged = true;
            res.width = static_cast<std::int32_t>(static_cast<std::uint32_t>(lParam) & 0xFFFFu);
            res.height = static_cast<std::int32_t>((static_cast<std::uint32_t>(lParam) >> 16) & 0xFFFFu);
            if (res.width == 0 || res.height == 0) {
                res.width = 0;
                res.height = 0;
            }
            accumulator_.resetCursorAnchor();
            return res;

        case win32_window_msg::kDpiChanged:
            res.handled = true;
            res.dpiChanged = true;
            res.dpiX = static_cast<std::int32_t>(static_cast<std::uint32_t>(wParam) & 0xFFFFu);
            res.dpiY = static_cast<std::int32_t>((static_cast<std::uint32_t>(wParam) >> 16) & 0xFFFFu);
            accumulator_.resetCursorAnchor();
            return res;

        case win32_window_msg::kEnterMenuLoop:
        case win32_window_msg::kEnterSizeMove:
            // Modal OS loops (title-bar drag/resize, Alt+Space system menu) can
            // swallow WM_KEYUP messages; drop transient held state while keeping
            // window focus intact, and let DefWindowProcW process the message.
            accumulator_.clearTransientState();
            res.modalLoopEntered = true;
            return res;

        case win32_window_msg::kExitMenuLoop:
        case win32_window_msg::kExitSizeMove:
            // Reset any stale cursor anchor from the modal drag/resize/menu loop
            // and let DefWindowProcW process the message.
            accumulator_.resetCursorAnchor();
            res.modalLoopExited = true;
            return res;

        case win32_msg::kInput:
#ifdef _WIN32
            res.handled = accumulator_.handleRawMouseInput(lParam);
#else
            res.handled = false;
#endif
            return res;

        default:
            res.handled = accumulator_.handleMessage(msg, wParam, lParam);
            return res;
        }
    }

private:
    Win32InputAccumulator accumulator_{};
    bool rawMouseAttached_ = false;
};

} // namespace pp::app
