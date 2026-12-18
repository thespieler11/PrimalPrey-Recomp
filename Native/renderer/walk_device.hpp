#pragma once

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// <winuser.h> defines DrawState as DrawStateA/DrawStateW, which collides with
// pp::DrawState in core/scene.hpp when included after this header.
#ifdef DrawState
#undef DrawState
#endif
#endif

#include "../input/walk_input.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>

namespace pp {

// Reusable zero-link-dependency walk input device layer bridging Win32 Raw Input
// (WASD, sprint, crouch, relative mouse look, Esc safety) and dynamically loaded
// XInput analog polling to Native/input/walk_input.hpp.
//
// Conventions:
//   - Mouse deltas passed to Native/input/walk_input.hpp use +X right, +Y up
//     (Win32 RAWMOUSE screen-down lLastY is negated before forwarding so default
//     WalkInputConfig::invertMouseY == false pitches upward on upward mouse motion).
//   - XInput DLLs (xinput1_4.dll -> xinput1_3.dll -> xinput9_1_0.dll) are loaded
//     dynamically at runtime strictly from System32 via LoadLibraryExW with
//     LOAD_LIBRARY_SEARCH_SYSTEM32 + GetProcAddress (no bare LoadLibraryW
//     fallback, no import library dependency), and only when walk-mode XInput
//     polling runs; if unavailable, polling gracefully falls back to
//     keyboard-only operation.
//   - Focus loss clears keyboard keys, mouse deltas, cursor engagement, XInput
//     active slot/output, and stateful WalkInputAdapter crouch/sprint toggle latches.

inline constexpr std::uint32_t kWalkXInputMaxSlots = 4u;
inline constexpr std::uint32_t kWalkXInputAutoSlot = 0xFFFFFFFFu;
inline constexpr std::uint32_t kWalkXInputNoSlot = 0xFFFFFFFFu;
inline constexpr std::uint32_t kWalkXInputStatusSuccess = 0u;
inline constexpr std::uint32_t kWalkXInputStatusNotConnected = 1167u;
inline constexpr std::uint32_t kWalkDefaultXInputRescanIntervalMs = 250u;

// XInput gamepad button bitmasks in pp::input::Control order (South..Right),
// matching Native/input/xinput_pad.hpp and the Windows XInput ABI.
inline constexpr std::array<std::uint16_t, pp::input::index(pp::input::Control::LT)>
    kWalkXInputButtonMasks{
        0x1000u, 0x2000u, 0x4000u, 0x8000u, // A (South), B (East), X (West), Y (North)
        0x0010u, 0x0020u, 0x0040u, 0x0080u, // Start, Back, L3, R3
        0x0100u, 0x0200u,                   // LB, RB
        0x0001u, 0x0002u, 0x0004u, 0x0008u, // DPad Up, Down, Left, Right
    };

// Binary-compatible XINPUT_GAMEPAD / XINPUT_STATE layout (no <Xinput.h> or xinput.lib).
struct WalkXInputGamepad {
    std::uint16_t wButtons = 0u;
    std::uint8_t bLeftTrigger = 0u;
    std::uint8_t bRightTrigger = 0u;
    std::int16_t sThumbLX = 0;
    std::int16_t sThumbLY = 0;
    std::int16_t sThumbRX = 0;
    std::int16_t sThumbRY = 0;
};

struct WalkXInputState {
    std::uint32_t dwPacketNumber = 0u;
    WalkXInputGamepad Gamepad{};
};

static_assert(sizeof(WalkXInputGamepad) == 12u, "WalkXInputGamepad must match XINPUT_GAMEPAD ABI");
static_assert(sizeof(WalkXInputState) == 16u, "WalkXInputState must match XINPUT_STATE ABI");

struct WalkDeviceOptions {
    bool enableXInput = true;
    std::uint32_t preferredXInputSlot = kWalkXInputAutoSlot;
    std::uint32_t xinputRescanIntervalMs = kWalkDefaultXInputRescanIntervalMs;
};

enum class WalkDeviceEscAction : std::uint8_t {
    None = 0,
    DisengageCursor = 1,
    CloseWindow = 2,
};

struct WalkXInputPollResult {
    pp::input::Pad pad{};
    pp::input::WalkControllerInput controller{};
    std::uint32_t slot = kWalkXInputNoSlot;
    bool connected = false;
};

// Pure header-only XInput gamepad decoder using pp::input::normalizeStickAxis.
inline pp::input::Pad decodeWalkXInputGamepad(const WalkXInputGamepad& raw) noexcept {
    pp::input::Pad pad{};
    pad.connected = true;
    pad.left = pp::input::Vec{
        pp::input::normalizeStickAxis(raw.sThumbLX),
        pp::input::normalizeStickAxis(raw.sThumbLY),
    };
    pad.right = pp::input::Vec{
        pp::input::normalizeStickAxis(raw.sThumbRX),
        pp::input::normalizeStickAxis(raw.sThumbRY),
    };
    pad.lt = static_cast<float>(raw.bLeftTrigger) / 255.0f;
    pad.rt = static_cast<float>(raw.bRightTrigger) / 255.0f;
    for (std::size_t i = 0u; i < kWalkXInputButtonMasks.size(); ++i) {
        pad.buttons.set(i, (raw.wButtons & kWalkXInputButtonMasks[i]) != 0u);
    }
    return pad;
}

inline pp::input::WalkControllerInput decodeWalkXInputController(
    const WalkXInputGamepad& raw,
    const pp::input::WalkInputConfig& config = {}) noexcept {
    return pp::input::makeWalkControllerInput(decodeWalkXInputGamepad(raw), config);
}

inline bool walkConfigUsesCtrl(const pp::input::WalkInputConfig& config) noexcept {
    using pp::input::Control;
    return config.keyForward == Control::Ctrl ||
           config.keyBackward == Control::Ctrl ||
           config.keyLeft == Control::Ctrl ||
           config.keyRight == Control::Ctrl ||
           config.keyCrouch == Control::Ctrl ||
           config.keySprint == Control::Ctrl;
}

namespace walk_device_detail {

inline constexpr std::uint16_t kRawKeyBreak = 0x0001u;
inline constexpr std::uint16_t kRawKeyE0 = 0x0002u;
inline constexpr std::uint16_t kRawKeyE1 = 0x0004u;

inline constexpr std::uint16_t kVkTab = 0x09u;
inline constexpr std::uint16_t kVkReturn = 0x0Du;
inline constexpr std::uint16_t kVkShift = 0x10u;
inline constexpr std::uint16_t kVkControl = 0x11u;
inline constexpr std::uint16_t kVkMenu = 0x12u;
inline constexpr std::uint16_t kVkEscape = 0x1Bu;
inline constexpr std::uint16_t kVkLeft = 0x25u;
inline constexpr std::uint16_t kVkUp = 0x26u;
inline constexpr std::uint16_t kVkRight = 0x27u;
inline constexpr std::uint16_t kVkDown = 0x28u;
inline constexpr std::uint16_t kVkLWin = 0x5Bu;
inline constexpr std::uint16_t kVkRWin = 0x5Cu;
inline constexpr std::uint16_t kVkF1 = 0x70u;
inline constexpr std::uint16_t kVkLShift = 0xA0u;
inline constexpr std::uint16_t kVkRShift = 0xA1u;
inline constexpr std::uint16_t kVkLControl = 0xA2u;
inline constexpr std::uint16_t kVkRControl = 0xA3u;
inline constexpr std::uint16_t kVkLMenu = 0xA4u;
inline constexpr std::uint16_t kVkRMenu = 0xA5u;
inline constexpr std::uint16_t kRightShiftMakeCode = 0x36u;

#if defined(_WIN32)
static_assert(kRawKeyBreak == RI_KEY_BREAK, "kRawKeyBreak mismatch");
static_assert(kRawKeyE0 == RI_KEY_E0, "kRawKeyE0 mismatch");
static_assert(kRawKeyE1 == RI_KEY_E1, "kRawKeyE1 mismatch");
static_assert(kVkTab == VK_TAB, "kVkTab mismatch");
static_assert(kVkReturn == VK_RETURN, "kVkReturn mismatch");
static_assert(kVkShift == VK_SHIFT, "kVkShift mismatch");
static_assert(kVkControl == VK_CONTROL, "kVkControl mismatch");
static_assert(kVkMenu == VK_MENU, "kVkMenu mismatch");
static_assert(kVkEscape == VK_ESCAPE, "kVkEscape mismatch");
static_assert(kVkLeft == VK_LEFT, "kVkLeft mismatch");
static_assert(kVkUp == VK_UP, "kVkUp mismatch");
static_assert(kVkRight == VK_RIGHT, "kVkRight mismatch");
static_assert(kVkDown == VK_DOWN, "kVkDown mismatch");
static_assert(kVkLWin == VK_LWIN, "kVkLWin mismatch");
static_assert(kVkRWin == VK_RWIN, "kVkRWin mismatch");
static_assert(kVkF1 == VK_F1, "kVkF1 mismatch");
static_assert(kVkLShift == VK_LSHIFT, "kVkLShift mismatch");
static_assert(kVkRShift == VK_RSHIFT, "kVkRShift mismatch");
static_assert(kVkLControl == VK_LCONTROL, "kVkLControl mismatch");
static_assert(kVkRControl == VK_RCONTROL, "kVkRControl mismatch");
static_assert(kVkLMenu == VK_LMENU, "kVkLMenu mismatch");
static_assert(kVkRMenu == VK_RMENU, "kVkRMenu mismatch");
static_assert(kWalkXInputStatusSuccess == ERROR_SUCCESS, "XInput success code mismatch");
static_assert(kWalkXInputStatusNotConnected == ERROR_DEVICE_NOT_CONNECTED,
              "XInput not-connected code mismatch");
#endif

inline std::uint64_t saturatingAddMs(std::uint64_t baseMs, std::uint32_t deltaMs) noexcept {
    const std::uint64_t d = static_cast<std::uint64_t>(deltaMs);
    constexpr std::uint64_t kMax = (std::numeric_limits<std::uint64_t>::max)();
    if (baseMs > kMax - d) {
        return kMax;
    }
    return baseMs + d;
}

inline float sanitizeMouseFloat(double value) noexcept {
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    const float narrowed = static_cast<float>(value);
    if (!std::isfinite(narrowed) || narrowed == 0.0f) {
        return 0.0f;
    }
    return narrowed;
}

inline bool isRightShiftMakeCode(std::uint16_t makeCode) noexcept {
#if defined(_WIN32)
    return MapVirtualKeyW(makeCode, MAPVK_VSC_TO_VK_EX) == VK_RSHIFT;
#else
    return makeCode == kRightShiftMakeCode;
#endif
}

inline bool mapVirtualKeyToDesktopControl(std::uint16_t vkey,
                                          pp::input::Control& outControl) noexcept {
    using pp::input::Control;
    switch (vkey) {
        case 'W': outControl = Control::W; return true;
        case 'A': outControl = Control::A; return true;
        case 'S': outControl = Control::S; return true;
        case 'D': outControl = Control::D; return true;
        case kVkTab: outControl = Control::Tab; return true;
        case kVkF1: outControl = Control::F1; return true;
        case kVkReturn: outControl = Control::Enter; return true;
        case kVkUp: outControl = Control::ArrowUp; return true;
        case kVkDown: outControl = Control::ArrowDown; return true;
        case kVkLeft: outControl = Control::ArrowLeft; return true;
        case kVkRight: outControl = Control::ArrowRight; return true;
        case 'R': outControl = Control::R; return true;
        case 'Q': outControl = Control::Q; return true;
        case 'F': outControl = Control::F; return true;
        case 'E': outControl = Control::E; return true;
        case '1': outControl = Control::Digit1; return true;
        case '2': outControl = Control::Digit2; return true;
        case '3': outControl = Control::Digit3; return true;
        case '4': outControl = Control::Digit4; return true;
        case '5': outControl = Control::Digit5; return true;
        case '6': outControl = Control::Digit6; return true;
        case '7': outControl = Control::Digit7; return true;
        case '8': outControl = Control::Digit8; return true;
        case '9': outControl = Control::Digit9; return true;
        case '0': outControl = Control::Digit0; return true;
        case 'M': outControl = Control::M; return true;
        case 'C': outControl = Control::C; return true;
        case 'X': outControl = Control::X; return true;
        case 'I': outControl = Control::I; return true;
        case 'B': outControl = Control::B; return true;
        case 'T': outControl = Control::T; return true;
        case 'N': outControl = Control::N; return true;
        default: return false;
    }
}

#if defined(_WIN32)
// Dynamically loads XInputGetState from System32 xinput1_4.dll, xinput1_3.dll,
// or xinput9_1_0.dll (LOAD_LIBRARY_SEARCH_SYSTEM32 only; no bare LoadLibraryW
// fallback) with zero import library dependencies and RAII cleanup.
class WalkWin32XInputLoader {
public:
    using GetStateFn = DWORD(WINAPI*)(DWORD, WalkXInputState*);

    WalkWin32XInputLoader() noexcept = default;
    ~WalkWin32XInputLoader() noexcept { unload(); }

    WalkWin32XInputLoader(const WalkWin32XInputLoader&) = delete;
    WalkWin32XInputLoader& operator=(const WalkWin32XInputLoader&) = delete;

    WalkWin32XInputLoader(WalkWin32XInputLoader&& other) noexcept
        : module_(other.module_),
          getState_(other.getState_),
          attempted_(other.attempted_),
          dllIndex_(other.dllIndex_) {
        other.module_ = nullptr;
        other.getState_ = nullptr;
        other.attempted_ = false;
        other.dllIndex_ = -1;
    }

    WalkWin32XInputLoader& operator=(WalkWin32XInputLoader&& other) noexcept {
        if (this != &other) {
            unload();
            module_ = other.module_;
            getState_ = other.getState_;
            attempted_ = other.attempted_;
            dllIndex_ = other.dllIndex_;
            other.module_ = nullptr;
            other.getState_ = nullptr;
            other.attempted_ = false;
            other.dllIndex_ = -1;
        }
        return *this;
    }

    bool ensureLoaded() noexcept {
        if (getState_ != nullptr) {
            return true;
        }
        if (attempted_) {
            return false;
        }
        attempted_ = true;

#ifdef LOAD_LIBRARY_SEARCH_SYSTEM32
        static constexpr const wchar_t* kDllNames[3] = {
            L"xinput1_4.dll",
            L"xinput1_3.dll",
            L"xinput9_1_0.dll",
        };
        for (int i = 0; i < 3; ++i) {
            HMODULE mod = LoadLibraryExW(kDllNames[i], nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!mod) {
                continue;
            }
            const FARPROC proc = GetProcAddress(mod, "XInputGetState");
            if (proc != nullptr) {
                static_assert(sizeof(GetStateFn) == sizeof(FARPROC),
                              "XInputGetState function pointer size mismatch");
                GetStateFn fn = nullptr;
                std::memcpy(&fn, &proc, sizeof(fn));
                if (fn != nullptr) {
                    module_ = mod;
                    getState_ = fn;
                    dllIndex_ = i;
                    return true;
                }
            }
            FreeLibrary(mod);
        }
#endif
        return false;
    }

    void unload() noexcept {
        if (module_ != nullptr) {
            FreeLibrary(module_);
            module_ = nullptr;
        }
        getState_ = nullptr;
        attempted_ = false;
        dllIndex_ = -1;
    }

    bool isLoaded() const noexcept { return getState_ != nullptr; }

    const wchar_t* loadedDllName() const noexcept {
        switch (dllIndex_) {
            case 0: return L"xinput1_4.dll";
            case 1: return L"xinput1_3.dll";
            case 2: return L"xinput9_1_0.dll";
            default: return nullptr;
        }
    }

    std::uint32_t getState(std::uint32_t slot, WalkXInputState& outState) noexcept {
        outState = WalkXInputState{};
        if (slot >= kWalkXInputMaxSlots) {
            return kWalkXInputStatusNotConnected;
        }
        if (!ensureLoaded()) {
            return kWalkXInputStatusNotConnected;
        }
        return static_cast<std::uint32_t>(getState_(static_cast<DWORD>(slot), &outState));
    }

private:
    HMODULE module_ = nullptr;
    GetStateFn getState_ = nullptr;
    bool attempted_ = false;
    int dllIndex_ = -1;
};
#endif

} // namespace walk_device_detail

// Focus-safe XInput slot poller with disconnect/reconnect rescan pacing and
// injectable reader support for deterministic unit tests.
class WalkXInputPoller {
public:
    explicit WalkXInputPoller(const WalkDeviceOptions& options = {}) noexcept
        : options_(options) {}

    const WalkDeviceOptions& options() const noexcept { return options_; }

    void setOptions(const WalkDeviceOptions& options) noexcept {
        options_ = options;
        if (!options_.enableXInput ||
            (options_.preferredXInputSlot != kWalkXInputAutoSlot &&
             options_.preferredXInputSlot != activeSlot_)) {
            activeSlot_ = kWalkXInputNoSlot;
            hasScanTimestamp_ = false;
            nextScanAtMs_ = 0u;
        }
    }

    std::uint32_t activeSlot() const noexcept { return activeSlot_; }

    void onFocusLost() noexcept {
        activeSlot_ = kWalkXInputNoSlot;
        hasScanTimestamp_ = false;
        nextScanAtMs_ = 0u;
    }

    void reset() noexcept {
        onFocusLost();
#if defined(_WIN32)
        loader_.unload();
#endif
    }

#if defined(_WIN32)
    bool isDllLoaded() const noexcept { return loader_.isLoaded(); }
    const wchar_t* loadedDllName() const noexcept { return loader_.loadedDllName(); }
#endif

    template <class Reader>
    WalkXInputPollResult pollWithReader(bool focused,
                                        std::uint64_t nowMs,
                                        const pp::input::WalkInputConfig& config,
                                        Reader&& readSlot) noexcept {
        WalkXInputPollResult out{};
        if (!options_.enableXInput || !focused) {
            onFocusLost();
            return out;
        }

        const bool autoSelect = (options_.preferredXInputSlot == kWalkXInputAutoSlot);
        if (!autoSelect && options_.preferredXInputSlot >= kWalkXInputMaxSlots) {
            onFocusLost();
            return out;
        }

        auto trySlot = [&](std::uint32_t slot) noexcept -> bool {
            WalkXInputState state{};
            const std::uint32_t status =
                static_cast<std::uint32_t>(readSlot(slot, state));
            if (status != kWalkXInputStatusSuccess) {
                return false;
            }
            activeSlot_ = slot;
            hasScanTimestamp_ = false;
            nextScanAtMs_ = 0u;
            out.pad = decodeWalkXInputGamepad(state.Gamepad);
            out.controller = pp::input::makeWalkControllerInput(out.pad, config);
            out.slot = slot;
            out.connected = true;
            return true;
        };

        auto shouldScanNow = [&]() noexcept -> bool {
            if (!hasScanTimestamp_ || options_.xinputRescanIntervalMs == 0u ||
                nowMs >= nextScanAtMs_) {
                return true;
            }
            // Guard against non-monotonic timestamps jumping backward.
            const std::uint64_t remaining = nextScanAtMs_ - nowMs;
            return remaining > static_cast<std::uint64_t>(options_.xinputRescanIntervalMs);
        };

        auto scheduleNextScan = [&]() noexcept {
            activeSlot_ = kWalkXInputNoSlot;
            hasScanTimestamp_ = true;
            nextScanAtMs_ =
                walk_device_detail::saturatingAddMs(nowMs, options_.xinputRescanIntervalMs);
        };

        if (!autoSelect) {
            const std::uint32_t pinnedSlot = options_.preferredXInputSlot;
            if (activeSlot_ == pinnedSlot) {
                if (trySlot(pinnedSlot)) {
                    return out;
                }
                scheduleNextScan();
                return out;
            }
            if (!shouldScanNow()) {
                return out;
            }
            if (trySlot(pinnedSlot)) {
                return out;
            }
            scheduleNextScan();
            return out;
        }

        std::uint32_t failedActiveSlot = kWalkXInputNoSlot;
        if (activeSlot_ < kWalkXInputMaxSlots) {
            if (trySlot(activeSlot_)) {
                return out;
            }
            failedActiveSlot = activeSlot_;
            activeSlot_ = kWalkXInputNoSlot;
            hasScanTimestamp_ = false;
            nextScanAtMs_ = 0u;
        }

        if (!shouldScanNow()) {
            return out;
        }

        for (std::uint32_t slot = 0u; slot < kWalkXInputMaxSlots; ++slot) {
            if (slot == failedActiveSlot) {
                continue;
            }
            if (trySlot(slot)) {
                return out;
            }
        }

        scheduleNextScan();
        return out;
    }

    WalkXInputPollResult poll(bool focused,
                              std::uint64_t nowMs,
                              const pp::input::WalkInputConfig& config) noexcept {
#if defined(_WIN32)
        return pollWithReader(
            focused,
            nowMs,
            config,
            [this](std::uint32_t slot, WalkXInputState& state) noexcept -> std::uint32_t {
                return loader_.getState(slot, state);
            });
#else
        (void)focused;
        (void)nowMs;
        (void)config;
        onFocusLost();
        return WalkXInputPollResult{};
#endif
    }

private:
    WalkDeviceOptions options_{};
    std::uint32_t activeSlot_ = kWalkXInputNoSlot;
    bool hasScanTimestamp_ = false;
    std::uint64_t nextScanAtMs_ = 0u;
#if defined(_WIN32)
    walk_device_detail::WalkWin32XInputLoader loader_{};
#endif
};

// Foreground raw keyboard & mouse state for walk mode.
// Tracks desktop Control buttons (including left/right Shift and Ctrl pairing),
// safe Esc disengage/close lifecycle, system-modifier chord suppression (while
// allowing Ctrl+WASD crouch-walking when Ctrl is bound), and +Y-up mouse deltas.
struct WalkKeyboardState {
    bool hasFocus = false;
    bool engaged = false;

    pp::input::Buttons desktop{};
    bool keyLeftShift = false;
    bool keyRightShift = false;
    bool keyLeftCtrl = false;
    bool keyRightCtrl = false;
    bool keyLeftCtrlGameplay = false;
    bool keyRightCtrlGameplay = false;
    bool keyLeftAlt = false;
    bool keyRightAlt = false;
    bool keyLeftWin = false;
    bool keyRightWin = false;
    bool keyEsc = false;

    // Accumulated relative mouse counts in walk_input convention (+X right, +Y up).
    double pendingMouseX = 0.0;
    double pendingMouseY = 0.0;

    bool hasAltOrWinModifier() const noexcept {
        return keyLeftAlt || keyRightAlt || keyLeftWin || keyRightWin;
    }

    bool hasSystemModifier() const noexcept {
        return keyLeftCtrl || keyRightCtrl || hasAltOrWinModifier();
    }

    void clearKeys() noexcept {
        desktop.reset();
        keyLeftShift = false;
        keyRightShift = false;
        keyLeftCtrl = false;
        keyRightCtrl = false;
        keyLeftCtrlGameplay = false;
        keyRightCtrlGameplay = false;
        keyLeftAlt = false;
        keyRightAlt = false;
        keyLeftWin = false;
        keyRightWin = false;
        keyEsc = false;
    }

    void clearMouseDelta() noexcept {
        pendingMouseX = 0.0;
        pendingMouseY = 0.0;
    }

    void clearAll() noexcept {
        clearKeys();
        clearMouseDelta();
        engaged = false;
    }

    void setCursorEngaged(bool value) noexcept {
        engaged = value && hasFocus;
        clearMouseDelta();
    }

    void setFocus(bool focused) noexcept {
        if (!focused) {
            hasFocus = false;
            clearAll();
            return;
        }
        if (!hasFocus) {
            clearKeys();
            clearMouseDelta();
            hasFocus = true;
        }
    }

    WalkDeviceEscAction onRawKeyboard(std::uint16_t vkey,
                                      std::uint16_t makeCode,
                                      std::uint16_t flags,
                                      const pp::input::WalkInputConfig& config,
                                      bool externalAltOrWin = false,
                                      bool externalCtrl = false) noexcept {
        using namespace walk_device_detail;
        using pp::input::Control;
        using pp::input::index;

        if (!hasFocus || vkey == 0xFFu) {
            return WalkDeviceEscAction::None;
        }

        const bool keyUp = (flags & kRawKeyBreak) != 0u;
        const bool keyDown = !keyUp;

        switch (vkey) {
            case kVkLMenu:
                keyLeftAlt = keyDown;
                return WalkDeviceEscAction::None;
            case kVkRMenu:
                keyRightAlt = keyDown;
                return WalkDeviceEscAction::None;
            case kVkMenu:
                if ((flags & kRawKeyE1) != 0u) {
                    return WalkDeviceEscAction::None;
                }
                if ((flags & kRawKeyE0) != 0u) {
                    keyRightAlt = keyDown;
                } else {
                    keyLeftAlt = keyDown;
                }
                return WalkDeviceEscAction::None;
            case kVkLWin:
                keyLeftWin = keyDown;
                return WalkDeviceEscAction::None;
            case kVkRWin:
                keyRightWin = keyDown;
                return WalkDeviceEscAction::None;
            default:
                break;
        }

        const bool altOrWinActive = externalAltOrWin || hasAltOrWinModifier();

        auto updateCtrlSide = [&](bool isRight) noexcept {
            bool& rawSlot = isRight ? keyRightCtrl : keyLeftCtrl;
            bool& gameplaySlot = isRight ? keyRightCtrlGameplay : keyLeftCtrlGameplay;
            rawSlot = keyDown;
            if (!keyDown) {
                gameplaySlot = false;
            } else if (!altOrWinActive) {
                gameplaySlot = true;
            }
            desktop.set(index(Control::Ctrl), keyLeftCtrlGameplay || keyRightCtrlGameplay);
        };

        switch (vkey) {
            case kVkLControl:
                updateCtrlSide(false);
                return WalkDeviceEscAction::None;
            case kVkRControl:
                updateCtrlSide(true);
                return WalkDeviceEscAction::None;
            case kVkControl:
                if ((flags & kRawKeyE1) != 0u) {
                    return WalkDeviceEscAction::None;
                }
                updateCtrlSide((flags & kRawKeyE0) != 0u);
                return WalkDeviceEscAction::None;
            default:
                break;
        }

        const bool ctrlActive = externalCtrl || keyLeftCtrl || keyRightCtrl;
        const bool escCloseBlocked = altOrWinActive || ctrlActive;
        const bool movementBlocked =
            altOrWinActive || (!walkConfigUsesCtrl(config) && ctrlActive);

        if (vkey == kVkEscape) {
            if (keyDown) {
                if (!keyEsc) {
                    keyEsc = true;
                    desktop.set(index(Control::Esc), true);
                    if (engaged) {
                        return WalkDeviceEscAction::DisengageCursor;
                    }
                    return escCloseBlocked ? WalkDeviceEscAction::None
                                           : WalkDeviceEscAction::CloseWindow;
                }
            } else {
                keyEsc = false;
                desktop.set(index(Control::Esc), false);
            }
            return WalkDeviceEscAction::None;
        }

        auto updateShiftSide = [&](bool isRight) noexcept {
            bool& slot = isRight ? keyRightShift : keyLeftShift;
            if (!keyDown) {
                slot = false;
            } else if (!movementBlocked) {
                slot = true;
            }
            desktop.set(index(Control::Shift), keyLeftShift || keyRightShift);
        };

        switch (vkey) {
            case kVkLShift:
                updateShiftSide(false);
                return WalkDeviceEscAction::None;
            case kVkRShift:
                updateShiftSide(true);
                return WalkDeviceEscAction::None;
            case kVkShift:
                // Ignore fake E0/E1-prefixed shift scancodes synthesized for extended keys.
                if ((flags & (kRawKeyE0 | kRawKeyE1)) != 0u) {
                    return WalkDeviceEscAction::None;
                }
                updateShiftSide(isRightShiftMakeCode(makeCode));
                return WalkDeviceEscAction::None;
            default:
                break;
        }

        Control mapped = Control::Count;
        if (mapVirtualKeyToDesktopControl(vkey, mapped)) {
            if (!keyDown) {
                desktop.set(index(mapped), false);
            } else if (!movementBlocked) {
                desktop.set(index(mapped), true);
            }
        }
        return WalkDeviceEscAction::None;
    }

    // Accepts screen-space relative mouse delta (+X right, +Y down) and converts
    // to walk_input convention (+X right, +Y up).
    void onRawMouseDelta(std::int32_t screenDeltaX,
                         std::int32_t screenDeltaY,
                         bool absoluteMove = false) noexcept {
        if (!hasFocus || !engaged || absoluteMove) {
            return;
        }
        pendingMouseX += static_cast<double>(screenDeltaX);
        pendingMouseY -= static_cast<double>(screenDeltaY);
    }

#if defined(_WIN32)
    void onRawMouse(const RAWMOUSE& mouse) noexcept {
        const bool isAbsolute = (mouse.usFlags & MOUSE_MOVE_ABSOLUTE) != 0u;
        onRawMouseDelta(
            static_cast<std::int32_t>(mouse.lLastX),
            static_cast<std::int32_t>(mouse.lLastY),
            isAbsolute);
    }
#endif

    pp::input::WalkKeyboardInput consumeKeyboardInput(
        const pp::input::WalkInputConfig& config) noexcept {
        pp::input::WalkKeyboardInput out{};
        if (hasFocus) {
            pp::input::Vec mouseDelta{};
            if (engaged) {
                mouseDelta.x = walk_device_detail::sanitizeMouseFloat(pendingMouseX);
                mouseDelta.y = walk_device_detail::sanitizeMouseFloat(pendingMouseY);
            }
            out = pp::input::makeWalkKeyboardInput(desktop, mouseDelta, config);
        }
        clearMouseDelta();
        return out;
    }
};

struct WalkDeviceSample {
    pp::input::WalkInput input{};
    pp::input::WalkRawInput raw{};
    pp::input::Pad pad{};
    bool focused = false;
    bool cursorEngaged = false;
    bool controllerConnected = false;
    std::uint32_t controllerSlot = kWalkXInputNoSlot;
};

// Combined walk input device state: Win32 raw keyboard/mouse + dynamic XInput +
// stateful Native/input/walk_input.hpp WalkInputAdapter with focus-loss safety.
class WalkDevice {
public:
    explicit WalkDevice(const pp::input::WalkInputConfig& inputConfig = {},
                        const WalkDeviceOptions& deviceOptions = {}) noexcept
        : inputConfig_(inputConfig),
          adapter_(inputConfig),
          xinput_(deviceOptions) {}

    void configure(const pp::input::WalkInputConfig& inputConfig,
                   const WalkDeviceOptions& deviceOptions = {}) noexcept {
        inputConfig_ = inputConfig;
        adapter_.setConfig(inputConfig);
        xinput_.setOptions(deviceOptions);
    }

    const pp::input::WalkInputConfig& inputConfig() const noexcept { return inputConfig_; }
    const WalkDeviceOptions& deviceOptions() const noexcept { return xinput_.options(); }
    const pp::input::WalkInputAdapter& adapter() const noexcept { return adapter_; }
    const WalkKeyboardState& keyboard() const noexcept { return keyboard_; }
    WalkKeyboardState& mutableKeyboard() noexcept { return keyboard_; }
    const WalkXInputPoller& xinput() const noexcept { return xinput_; }

    void setFocus(bool focused) noexcept {
        if (!focused) {
            onFocusLost();
            return;
        }
        if (!keyboard_.hasFocus) {
            keyboard_.setFocus(true);
            adapter_.reset();
            xinput_.onFocusLost();
        }
    }

    void setCursorEngaged(bool engaged) noexcept {
        keyboard_.setCursorEngaged(engaged);
    }

    void clearInputAndDisengage() noexcept {
        keyboard_.clearAll();
        adapter_.reset();
        xinput_.onFocusLost();
    }

    void onFocusLost() noexcept {
        keyboard_.setFocus(false);
        adapter_.reset();
        xinput_.onFocusLost();
    }

    void reset() noexcept {
        keyboard_.setFocus(false);
        adapter_.reset();
        xinput_.reset();
    }

    WalkDeviceEscAction onRawKeyboard(std::uint16_t vkey,
                                      std::uint16_t makeCode,
                                      std::uint16_t flags,
                                      bool externalAltOrWin = false,
                                      bool externalCtrl = false) noexcept {
        return keyboard_.onRawKeyboard(
            vkey, makeCode, flags, inputConfig_, externalAltOrWin, externalCtrl);
    }

    void onRawMouseDelta(std::int32_t screenDeltaX,
                         std::int32_t screenDeltaY,
                         bool absoluteMove = false) noexcept {
        keyboard_.onRawMouseDelta(screenDeltaX, screenDeltaY, absoluteMove);
    }

#if defined(_WIN32)
    void onRawMouse(const RAWMOUSE& mouse) noexcept {
        keyboard_.onRawMouse(mouse);
    }
#endif

    template <class Reader>
    WalkDeviceSample pollFrameWithReader(bool foregroundEligible,
                                         float dtSeconds,
                                         std::uint64_t nowMs,
                                         Reader&& readSlot) noexcept {
        WalkDeviceSample out{};
        const bool effectiveFocused = foregroundEligible && keyboard_.hasFocus;
        const pp::input::WalkKeyboardInput kb = keyboard_.consumeKeyboardInput(inputConfig_);
        if (!effectiveFocused) {
            keyboard_.clearKeys();
            keyboard_.clearMouseDelta();
            xinput_.onFocusLost();
            adapter_.reset();
            out.raw.focused = false;
            out.focused = false;
            out.cursorEngaged = false;
            return out;
        }

        const WalkXInputPollResult padResult =
            xinput_.pollWithReader(true, nowMs, inputConfig_, std::forward<Reader>(readSlot));

        out.focused = true;
        out.cursorEngaged = keyboard_.engaged;
        out.pad = padResult.pad;
        out.controllerConnected = padResult.connected;
        out.controllerSlot = padResult.slot;
        out.raw.focused = true;
        out.raw.keyboard = kb;
        out.raw.controller = padResult.controller;
        out.input = adapter_.update(out.raw, dtSeconds);
        return out;
    }

    WalkDeviceSample pollFrame(bool foregroundEligible,
                               float dtSeconds,
                               std::uint64_t nowMs) noexcept {
        WalkDeviceSample out{};
        const bool effectiveFocused = foregroundEligible && keyboard_.hasFocus;
        const pp::input::WalkKeyboardInput kb = keyboard_.consumeKeyboardInput(inputConfig_);
        if (!effectiveFocused) {
            keyboard_.clearKeys();
            keyboard_.clearMouseDelta();
            xinput_.onFocusLost();
            adapter_.reset();
            out.raw.focused = false;
            out.focused = false;
            out.cursorEngaged = false;
            return out;
        }

        const WalkXInputPollResult padResult = xinput_.poll(true, nowMs, inputConfig_);

        out.focused = true;
        out.cursorEngaged = keyboard_.engaged;
        out.pad = padResult.pad;
        out.controllerConnected = padResult.connected;
        out.controllerSlot = padResult.slot;
        out.raw.focused = true;
        out.raw.keyboard = kb;
        out.raw.controller = padResult.controller;
        out.input = adapter_.update(out.raw, dtSeconds);
        return out;
    }

private:
    pp::input::WalkInputConfig inputConfig_{};
    pp::input::WalkInputAdapter adapter_{};
    WalkKeyboardState keyboard_{};
    WalkXInputPoller xinput_{};
};

} // namespace pp
