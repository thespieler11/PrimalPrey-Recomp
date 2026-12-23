#pragma once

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

// Portable HID usage & RAWINPUTDEVICE flag constants for Win32 raw-mouse opt-in/out.
// On Windows, values match <windows.h>; on other platforms identical numeric constants
// are exposed so configuration logic remains testable everywhere.
namespace win32_raw_input {
inline constexpr std::uint16_t kUsagePageGeneric = 0x01u; // HID_USAGE_PAGE_GENERIC
inline constexpr std::uint16_t kUsageGenericMouse = 0x02u; // HID_USAGE_GENERIC_MOUSE

#ifdef _WIN32
inline constexpr std::uint32_t kFlagRemove = RIDEV_REMOVE;
inline constexpr std::uint32_t kFlagNoLegacy = RIDEV_NOLEGACY;
inline constexpr std::uint32_t kFlagCaptureMouse = RIDEV_CAPTUREMOUSE;
inline constexpr std::uint32_t kFlagInputSink = RIDEV_INPUTSINK;
#else
inline constexpr std::uint32_t kFlagRemove = 0x00000001u;
inline constexpr std::uint32_t kFlagNoLegacy = 0x00000030u;
inline constexpr std::uint32_t kFlagCaptureMouse = 0x00000200u;
inline constexpr std::uint32_t kFlagInputSink = 0x00000100u;
#endif
} // namespace win32_raw_input

struct RawMouseRegistrationOptions {
    bool disableLegacyMouseMessages = false;
    bool captureMouse = false;
    bool inputSink = false;
};

// Computes the RAWINPUTDEVICE dwFlags mask for registering or unregistering raw mouse input.
inline std::uint32_t computeRawMouseFlags(
    bool enable,
    const RawMouseRegistrationOptions& options = RawMouseRegistrationOptions{}) noexcept {
    if (!enable) {
        return win32_raw_input::kFlagRemove;
    }
    std::uint32_t flags = 0u;
    if (options.disableLegacyMouseMessages) {
        flags |= win32_raw_input::kFlagNoLegacy;
    }
    if (options.captureMouse) {
        // Win32 requires RIDEV_NOLEGACY when RIDEV_CAPTUREMOUSE is set for a mouse device.
        flags |= win32_raw_input::kFlagCaptureMouse | win32_raw_input::kFlagNoLegacy;
    }
    if (options.inputSink) {
        flags |= win32_raw_input::kFlagInputSink;
    }
    return flags;
}

#ifdef _WIN32
// Registers or unregisters raw mouse WM_INPUT delivery for the target window handle.
// When enable == false, targetHwnd is ignored (Win32 requires hwndTarget == nullptr with RIDEV_REMOVE).
// Returns true if RegisterRawInputDevices succeeded.
inline bool registerRawMouseDevice(
    HWND targetHwnd,
    bool enable = true,
    const RawMouseRegistrationOptions& options = RawMouseRegistrationOptions{}) noexcept {
    if (enable && targetHwnd == nullptr) {
        return false;
    }
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = win32_raw_input::kUsagePageGeneric;
    rid.usUsage = win32_raw_input::kUsageGenericMouse;
    rid.dwFlags = static_cast<DWORD>(computeRawMouseFlags(enable, options));
    rid.hwndTarget = enable ? targetHwnd : nullptr;
    return RegisterRawInputDevices(&rid, 1u, sizeof(RAWINPUTDEVICE)) != FALSE;
}

inline bool unregisterRawMouseDevice() noexcept {
    return registerRawMouseDevice(nullptr, false);
}
#endif

} // namespace pp::app
