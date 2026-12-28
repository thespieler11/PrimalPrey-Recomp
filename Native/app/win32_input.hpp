#pragma once

#include "app/input_controls.hpp"

#include <cmath>
#include <cstdint>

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

// Portable Win32 window-message & virtual-key translation into RawFrameInput.
// On Windows, message and VK constants match <windows.h>; on other platforms,
// identical numeric constants are used so translation logic remains testable.

namespace win32_msg {
#ifdef _WIN32
inline constexpr std::uint32_t kSetFocus = WM_SETFOCUS;
inline constexpr std::uint32_t kKillFocus = WM_KILLFOCUS;
inline constexpr std::uint32_t kKeyDown = WM_KEYDOWN;
inline constexpr std::uint32_t kKeyUp = WM_KEYUP;
inline constexpr std::uint32_t kSysKeyDown = WM_SYSKEYDOWN;
inline constexpr std::uint32_t kSysKeyUp = WM_SYSKEYUP;
inline constexpr std::uint32_t kMouseMove = WM_MOUSEMOVE;
inline constexpr std::uint32_t kLButtonDown = WM_LBUTTONDOWN;
inline constexpr std::uint32_t kLButtonUp = WM_LBUTTONUP;
inline constexpr std::uint32_t kRButtonDown = WM_RBUTTONDOWN;
inline constexpr std::uint32_t kRButtonUp = WM_RBUTTONUP;
inline constexpr std::uint32_t kMButtonDown = WM_MBUTTONDOWN;
inline constexpr std::uint32_t kMButtonUp = WM_MBUTTONUP;
inline constexpr std::uint32_t kMouseWheel = WM_MOUSEWHEEL;
inline constexpr std::uint32_t kCaptureChanged = WM_CAPTURECHANGED;
inline constexpr std::uint32_t kInput = WM_INPUT;
inline constexpr std::int32_t kWheelDelta = WHEEL_DELTA;
#else
inline constexpr std::uint32_t kSetFocus = 0x0007u;
inline constexpr std::uint32_t kKillFocus = 0x0008u;
inline constexpr std::uint32_t kKeyDown = 0x0100u;
inline constexpr std::uint32_t kKeyUp = 0x0101u;
inline constexpr std::uint32_t kSysKeyDown = 0x0104u;
inline constexpr std::uint32_t kSysKeyUp = 0x0105u;
inline constexpr std::uint32_t kMouseMove = 0x0200u;
inline constexpr std::uint32_t kLButtonDown = 0x0201u;
inline constexpr std::uint32_t kLButtonUp = 0x0202u;
inline constexpr std::uint32_t kRButtonDown = 0x0204u;
inline constexpr std::uint32_t kRButtonUp = 0x0205u;
inline constexpr std::uint32_t kMButtonDown = 0x0207u;
inline constexpr std::uint32_t kMButtonUp = 0x0208u;
inline constexpr std::uint32_t kMouseWheel = 0x020Au;
inline constexpr std::uint32_t kCaptureChanged = 0x0215u;
inline constexpr std::uint32_t kInput = 0x00FFu;
inline constexpr std::int32_t kWheelDelta = 120;
#endif
} // namespace win32_msg

inline AppKey translateWin32VirtualKey(std::uint32_t vk) noexcept {
    switch (vk) {
    case 'W': return AppKey::W;
    case 'A': return AppKey::A;
    case 'S': return AppKey::S;
    case 'D': return AppKey::D;
    case 'C': return AppKey::C;
    case 'B': return AppKey::B;
    case 'R': return AppKey::R;
    case 'Q': return AppKey::Q;
    case 'E': return AppKey::E;
    case 'F': return AppKey::F;
    case 'M': return AppKey::M;
    case '1': return AppKey::Digit1;
    case '2': return AppKey::Digit2;
    case '3': return AppKey::Digit3;
    case '4': return AppKey::Digit4;
    case '5': return AppKey::Digit5;
    case '6': return AppKey::Digit6;
    case 0x26u: return AppKey::Up;           // VK_UP
    case 0x28u: return AppKey::Down;         // VK_DOWN
    case 0x25u: return AppKey::Left;         // VK_LEFT
    case 0x27u: return AppKey::Right;        // VK_RIGHT
    case 0x10u:                              // VK_SHIFT
    case 0xA0u:                              // VK_LSHIFT
    case 0xA1u: return AppKey::LeftShift;    // VK_RSHIFT
    case 0x11u:                              // VK_CONTROL
    case 0xA2u:                              // VK_LCONTROL
    case 0xA3u: return AppKey::LeftCtrl;     // VK_RCONTROL
    case 0x09u: return AppKey::Tab;          // VK_TAB
    case 0x1Bu: return AppKey::Escape;       // VK_ESCAPE
    case 0x0Du: return AppKey::Enter;        // VK_RETURN
    case 0x20u: return AppKey::Space;        // VK_SPACE
    case 0xDBu: return AppKey::BracketLeft;  // VK_OEM_4 '['
    case 0xDDu: return AppKey::BracketRight; // VK_OEM_6 ']'
    default: return AppKey::None;
    }
}

class Win32InputAccumulator {
public:
    Win32InputAccumulator() noexcept = default;

    bool isFocused() const noexcept { return state_.focused; }

    // Feeds a single Win32 window message (msg, wParam, lParam).
    // Returns true if the message was recognized and consumed as input/focus state.
    bool handleMessage(std::uint32_t msg,
                       std::uintptr_t wParam,
                       std::intptr_t lParam) noexcept {
        switch (msg) {
        case win32_msg::kSetFocus:
            clearTransientState();
            state_.focused = true;
            return true;

        case win32_msg::kKillFocus:
            clearTransientState();
            state_.focused = false;
            return true;

        case win32_msg::kKeyDown:
        case win32_msg::kSysKeyDown: {
            const AppKey key = translateWin32VirtualKey(static_cast<std::uint32_t>(wParam));
            if (key != AppKey::None) {
                if (!state_.hasKey(key)) {
                    pendingKeyPressMask_ |= (1ULL << static_cast<std::uint64_t>(key));
                }
                state_.setKey(key, true);
                return true;
            }
            return false;
        }

        case win32_msg::kKeyUp:
        case win32_msg::kSysKeyUp: {
            const AppKey key = translateWin32VirtualKey(static_cast<std::uint32_t>(wParam));
            if (key != AppKey::None) {
                if (state_.hasKey(key)) {
                    pendingKeyReleaseMask_ |= (1ULL << static_cast<std::uint64_t>(key));
                }
                state_.setKey(key, false);
                return true;
            }
            return false;
        }

        case win32_msg::kLButtonDown:
            updateCursorPosFromButtonLParam(lParam);
            if (!state_.hasMouse(AppMouseBtn::Left)) {
                state_.setMouse(AppMouseBtn::Left, true);
                pendingLeftPress_ = true;
            }
            return true;
        case win32_msg::kLButtonUp:
            updateCursorPosFromButtonLParam(lParam);
            if (state_.hasMouse(AppMouseBtn::Left)) {
                state_.setMouse(AppMouseBtn::Left, false);
                pendingLeftRelease_ = true;
            }
            return true;
        case win32_msg::kRButtonDown:
            updateCursorPosFromButtonLParam(lParam);
            if (!state_.hasMouse(AppMouseBtn::Right)) {
                pendingMousePressMask_ = static_cast<std::uint16_t>(
                    pendingMousePressMask_ | (1U << static_cast<std::uint16_t>(AppMouseBtn::Right)));
            }
            state_.setMouse(AppMouseBtn::Right, true);
            return true;
        case win32_msg::kRButtonUp:
            updateCursorPosFromButtonLParam(lParam);
            if (state_.hasMouse(AppMouseBtn::Right)) {
                pendingMouseReleaseMask_ = static_cast<std::uint16_t>(
                    pendingMouseReleaseMask_ | (1U << static_cast<std::uint16_t>(AppMouseBtn::Right)));
            }
            state_.setMouse(AppMouseBtn::Right, false);
            return true;
        case win32_msg::kMButtonDown:
            updateCursorPosFromButtonLParam(lParam);
            if (!state_.hasMouse(AppMouseBtn::Middle)) {
                pendingMousePressMask_ = static_cast<std::uint16_t>(
                    pendingMousePressMask_ | (1U << static_cast<std::uint16_t>(AppMouseBtn::Middle)));
            }
            state_.setMouse(AppMouseBtn::Middle, true);
            return true;
        case win32_msg::kMButtonUp:
            updateCursorPosFromButtonLParam(lParam);
            if (state_.hasMouse(AppMouseBtn::Middle)) {
                pendingMouseReleaseMask_ = static_cast<std::uint16_t>(
                    pendingMouseReleaseMask_ | (1U << static_cast<std::uint16_t>(AppMouseBtn::Middle)));
            }
            state_.setMouse(AppMouseBtn::Middle, false);
            return true;

        case win32_msg::kCaptureChanged:
            clearPointerState();
            return true;

        case win32_msg::kMouseWheel: {
            const std::int16_t delta = static_cast<std::int16_t>(
                (static_cast<std::uint32_t>(wParam) >> 16) & 0xFFFFu);
            if (delta != 0) {
                // Reset residual accumulator when scroll direction reverses.
                if ((delta > 0 && wheelDeltaAccum_ < 0) ||
                    (delta < 0 && wheelDeltaAccum_ > 0)) {
                    wheelDeltaAccum_ = 0;
                }
                wheelDeltaAccum_ += static_cast<std::int32_t>(delta);
                const std::int32_t notches = wheelDeltaAccum_ / win32_msg::kWheelDelta;
                if (notches != 0) {
                    wheelDeltaAccum_ %= win32_msg::kWheelDelta;
                    wheelNotches_ += notches;
                    state_.setMouse(AppMouseBtn::WheelUp, wheelNotches_ > 0);
                    state_.setMouse(AppMouseBtn::WheelDown, wheelNotches_ < 0);
                }
            }
            return true;
        }

        case win32_msg::kMouseMove: {
            const std::int16_t x = static_cast<std::int16_t>(
                static_cast<std::uint32_t>(lParam) & 0xFFFFu);
            const std::int16_t y = static_cast<std::int16_t>(
                (static_cast<std::uint32_t>(lParam) >> 16) & 0xFFFFu);
            if (hasLastCursor_ && !rawMousePreferred_) {
                const std::int32_t dx = static_cast<std::int32_t>(x) - static_cast<std::int32_t>(lastCursorX_);
                // RawFrameInput expects +Y up; Win32 client coords are +Y down.
                const std::int32_t dy = static_cast<std::int32_t>(lastCursorY_) - static_cast<std::int32_t>(y);
                state_.mouseDeltaX += static_cast<float>(dx);
                state_.mouseDeltaY += static_cast<float>(dy);
            }
            lastCursorX_ = x;
            lastCursorY_ = y;
            hasLastCursor_ = true;
            cursorPosX_ = x;
            cursorPosY_ = y;
            hasCursorPos_ = true;
            return true;
        }

        default:
            return false;
        }
    }

    // Sets optional multiplier applied to raw relative mouse deltas (clamped to [0.05, 10.0]).
    // Non-finite values reset to 1.0f. Default is 1.0f (unscaled hardware counts).
    void setRawMouseScale(float scale) noexcept {
        if (!std::isfinite(scale)) {
            rawMouseScale_ = 1.0f;
        } else if (scale < 0.05f) {
            rawMouseScale_ = 0.05f;
        } else if (scale > 10.0f) {
            rawMouseScale_ = 10.0f;
        } else {
            rawMouseScale_ = scale;
        }
    }

    float rawMouseScale() const noexcept { return rawMouseScale_; }

    // When true (e.g. while raw WM_INPUT mouse is registered), WM_MOUSEMOVE still
    // updates the cursor anchor but does not add duplicate relative deltas on top of
    // hardware raw counts.
    void setRawMousePreferred(bool preferred) noexcept {
        rawMousePreferred_ = preferred;
    }

    bool rawMousePreferred() const noexcept { return rawMousePreferred_; }

    // Adds relative raw mouse counts (e.g. from WM_INPUT / GetRawInputData).
    // dx: +X right, dy: +Y up. Non-finite inputs or sums are ignored.
    void addRawMouseDelta(float dx, float dy) noexcept {
        if (std::isfinite(dx)) {
            const float nextX = state_.mouseDeltaX + dx * rawMouseScale_;
            if (std::isfinite(nextX)) {
                state_.mouseDeltaX = nextX;
            }
        }
        if (std::isfinite(dy)) {
            const float nextY = state_.mouseDeltaY + dy * rawMouseScale_;
            if (std::isfinite(nextY)) {
                state_.mouseDeltaY = nextY;
            }
        }
    }

    // Portable helper converting Windows RAWMOUSE relative counts (lLastX +X right,
    // lLastY +Y down) into RawFrameInput deltas (+X right, +Y up).
    void addWin32RawMouseCounts(std::int32_t lastX, std::int32_t lastY) noexcept {
        // Cast before negating so INT32_MIN never triggers signed overflow UB.
        addRawMouseDelta(static_cast<float>(lastX), -static_cast<float>(lastY));
    }

#ifdef _WIN32
    // Consumes a Win32 WM_INPUT lParam (HRAWINPUT) for relative mouse motion.
    // Returns true if the packet was a relative RIM_TYPEMOUSE event and applied.
    bool handleRawMouseInput(std::intptr_t lParam) noexcept {
        const HRAWINPUT handle = reinterpret_cast<HRAWINPUT>(lParam);
        if (!handle) {
            return false;
        }
        RAWINPUT raw{};
        UINT size = sizeof(RAWINPUT);
        const UINT copied = GetRawInputData(
            handle, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER));
        if (copied == static_cast<UINT>(-1) || copied < sizeof(RAWINPUTHEADER)) {
            return false;
        }
        if (raw.header.dwType != RIM_TYPEMOUSE) {
            return false;
        }
        // Ignore absolute positioning packets (tablets / remote desktop).
        if ((raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) != 0) {
            return false;
        }
        addWin32RawMouseCounts(raw.data.mouse.lLastX, raw.data.mouse.lLastY);
        return true;
    }
#endif

    // Resets cursor-delta anchor (call after SetCursorPos recentering).
    void resetCursorAnchor() noexcept {
        hasLastCursor_ = false;
        hasCursorPos_ = false;
    }

    // Clears mouse buttons, accumulated mouse/wheel deltas, and cursor anchor
    // without dropping focus or held keyboard keys (e.g. WM_CAPTURECHANGED).
    void clearPointerState() noexcept {
        state_.mouseMask = 0;
        state_.mouseDeltaX = 0.0f;
        state_.mouseDeltaY = 0.0f;
        state_.wheelNotches = 0;
        wheelDeltaAccum_ = 0;
        wheelNotches_ = 0;
        pendingLeftPress_ = false;
        lastConsumedLeftPress_ = false;
        pendingLeftRelease_ = false;
        pendingMousePressMask_ = 0;
        lastConsumedMousePressMask_ = 0;
        pendingMouseReleaseMask_ = 0;
        lastConsumedMouseReleaseMask_ = 0;
        lastConsumedLeftRelease_ = false;
        hasLastCursor_ = false;
        hasCursorPos_ = false;
    }

    // Clears held keys, buttons, and accumulated deltas (focus lost / reset).
    void clearTransientState() noexcept {
        state_.keyMask = 0;
        pendingKeyPressMask_ = 0;
        lastConsumedKeyPressMask_ = 0;
        pendingKeyReleaseMask_ = 0;
        lastConsumedKeyReleaseMask_ = 0;
        clearPointerState();
    }

    // Returns current fractional high-DPI wheel accumulator residual (in WHEEL_DELTA units).
    std::int32_t wheelDeltaRemainder() const noexcept {
        return wheelDeltaAccum_;
    }

    // Latest client-area cursor coordinates from WM_MOUSEMOVE or mouse button
    // messages (for menu hit-testing).
    bool hasCursorPos() const noexcept { return hasCursorPos_; }
    std::int32_t cursorX() const noexcept { return static_cast<std::int32_t>(cursorPosX_); }
    std::int32_t cursorY() const noexcept { return static_cast<std::int32_t>(cursorPosY_); }

    // True if WM_LBUTTONDOWN was observed during the most recently consumed frame,
    // including fast same-frame clicks where WM_LBUTTONUP arrived before polling.
    bool lastConsumedLeftPress() const noexcept { return lastConsumedLeftPress_; }

    // True if WM_LBUTTONUP was observed during the most recently consumed frame,
    // including rapid release+re-press sequences before polling.
    bool lastConsumedLeftRelease() const noexcept { return lastConsumedLeftRelease_; }

    // Bitmask of AppKey values that transitioned up->down during the most recently
    // consumed frame, including fast same-frame key taps (WM_KEYDOWN + WM_KEYUP
    // arriving before polling).
    std::uint64_t lastConsumedKeyPressMask() const noexcept { return lastConsumedKeyPressMask_; }

    // Bitmask of AppKey values that transitioned down->up during the most recently
    // consumed frame, including rapid release+re-press sequences before polling.
    std::uint64_t lastConsumedKeyReleaseMask() const noexcept { return lastConsumedKeyReleaseMask_; }

    // Bitmask of non-left AppMouseBtn values (Right/Middle) that transitioned
    // up->down during the most recently consumed frame.
    std::uint16_t lastConsumedMousePressMask() const noexcept { return lastConsumedMousePressMask_; }

    // Bitmask of non-left AppMouseBtn values (Right/Middle) that transitioned
    // down->up during the most recently consumed frame.
    std::uint16_t lastConsumedMouseReleaseMask() const noexcept { return lastConsumedMouseReleaseMask_; }

    // Returns the current frame's RawFrameInput snapshot and clears one-shot
    // per-frame mouse deltas and wheel pulses.
    RawFrameInput consumeFrameInput() noexcept {
        RawFrameInput out = state_;
        out.wheelNotches = wheelNotches_;
        lastConsumedLeftPress_ = pendingLeftPress_;
        pendingLeftPress_ = false;
        lastConsumedLeftRelease_ = pendingLeftRelease_;
        pendingLeftRelease_ = false;
        lastConsumedKeyPressMask_ = pendingKeyPressMask_;
        pendingKeyPressMask_ = 0;
        lastConsumedKeyReleaseMask_ = pendingKeyReleaseMask_;
        pendingKeyReleaseMask_ = 0;
        lastConsumedMousePressMask_ = pendingMousePressMask_;
        pendingMousePressMask_ = 0;
        lastConsumedMouseReleaseMask_ = pendingMouseReleaseMask_;
        pendingMouseReleaseMask_ = 0;
        state_.mouseDeltaX = 0.0f;
        state_.mouseDeltaY = 0.0f;
        state_.wheelNotches = 0;
        wheelNotches_ = 0;
        state_.setMouse(AppMouseBtn::WheelUp, false);
        state_.setMouse(AppMouseBtn::WheelDown, false);
        return out;
    }

private:
    void updateCursorPosFromButtonLParam(std::intptr_t lParam) noexcept {
        // Seed or update menu hit-test cursor coordinates from mouse-button
        // lParam WITHOUT disturbing the WM_MOUSEMOVE relative-delta anchor, so
        // clicks arriving immediately after WM_SIZE/WM_SETFOCUS/WM_CAPTURECHANGED
        // still hit-test authentic menu rects and never inject a jump delta.
        // Preserve a prior WM_MOUSEMOVE position when synthetic tests pass lParam==0.
        if (!hasCursorPos_ || lParam != 0) {
            cursorPosX_ = static_cast<std::int16_t>(
                static_cast<std::uint32_t>(lParam) & 0xFFFFu);
            cursorPosY_ = static_cast<std::int16_t>(
                (static_cast<std::uint32_t>(lParam) >> 16) & 0xFFFFu);
            hasCursorPos_ = true;
        }
    }

    RawFrameInput state_{};
    float rawMouseScale_ = 1.0f;
    std::int32_t wheelDeltaAccum_ = 0;
    std::int32_t wheelNotches_ = 0;
    std::int16_t lastCursorX_ = 0;
    std::int16_t lastCursorY_ = 0;
    bool hasLastCursor_ = false;
    std::int16_t cursorPosX_ = 0;
    std::int16_t cursorPosY_ = 0;
    bool hasCursorPos_ = false;
    bool rawMousePreferred_ = false;
    bool pendingLeftPress_ = false;
    bool lastConsumedLeftPress_ = false;
    bool pendingLeftRelease_ = false;
    bool lastConsumedLeftRelease_ = false;
    std::uint64_t pendingKeyPressMask_ = 0;
    std::uint64_t lastConsumedKeyPressMask_ = 0;
    std::uint64_t pendingKeyReleaseMask_ = 0;
    std::uint64_t lastConsumedKeyReleaseMask_ = 0;
    std::uint16_t pendingMousePressMask_ = 0;
    std::uint16_t lastConsumedMousePressMask_ = 0;
    std::uint16_t pendingMouseReleaseMask_ = 0;
    std::uint16_t lastConsumedMouseReleaseMask_ = 0;
};

} // namespace pp::app
