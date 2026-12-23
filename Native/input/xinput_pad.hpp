#pragma once
#include "controller.hpp"
#ifdef _WIN32
#include <windows.h>
#include <Xinput.h>
#endif

namespace pp::input {

// XINPUT_GAMEPAD button masks in Control order. The Windows build checks
// the SDK values while other platforms can replay the same numeric fields.
inline constexpr std::array<std::uint16_t, index(Control::LT)> xinputMasks{
    0x1000, 0x2000, 0x4000, 0x8000, // A B X Y
    0x0010, 0x0020, 0x0040, 0x0080, // Start Back L3 R3
    0x0100, 0x0200,                 // shoulders
    0x0001, 0x0002, 0x0004, 0x0008  // up down left right
};

template<class Gamepad>
Pad decodeXInput(const Gamepad& raw) {
    Pad p;
    p.connected = true;
    p.left = {axis(raw.sThumbLX), axis(raw.sThumbLY)};
    p.right = {axis(raw.sThumbRX), axis(raw.sThumbRY)};
    p.lt = raw.bLeftTrigger / 255.f;
    p.rt = raw.bRightTrigger / 255.f;
    for (std::size_t i = 0; i < xinputMasks.size(); ++i)
        p.buttons.set(i, (raw.wButtons & xinputMasks[i]) != 0);
    return p;
}

// An absent slot is a valid, disconnected sample. All other failures
// leave its state unknown, so discovery cannot use the current roster.
inline constexpr std::uint32_t slotAbsent = 1167;
template<class Gamepad>
std::optional<Pad> decodeXInputSlot(std::uint32_t status, const Gamepad& raw) {
    if (status == slotAbsent) return Pad{};
    if (status != 0) return std::nullopt;
    return decodeXInput(raw);
}

// Injectable reader keeps slot selection testable without opening a real pad.
template<class Target, class Reader>
auto pollXInputWithReader(Target& session, float seconds, Reader read)
    -> decltype(session.update(Device{}, Pad{}, seconds)) {
    const auto selected = session.selected();
    if (!selected || selected->backend != Backend::XInput) return {};
    return session.update(*selected, read(selected->id), seconds);
}

#ifdef _WIN32
static_assert([] {
    constexpr WORD masks[] = {
        XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
        XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_LEFT_THUMB,
        XINPUT_GAMEPAD_RIGHT_THUMB, XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER,
        XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN,
        XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT
    };
    static_assert(sizeof(masks) / sizeof(*masks) == xinputMasks.size());
    for (std::size_t i = 0; i < xinputMasks.size(); ++i)
        if (masks[i] != xinputMasks[i]) return false;
    return true;
}(), "XInput masks differ from the Windows SDK");

static_assert(ERROR_SUCCESS == 0 && ERROR_DEVICE_NOT_CONNECTED == slotAbsent);
inline std::optional<Pad> readXInputSlot(DWORD slot) {
    if (slot >= XUSER_MAX_COUNT) return std::nullopt;
    XINPUT_STATE state{};
    const auto status = XInputGetState(slot, &state);
    return decodeXInputSlot(status, state.Gamepad);
}

// For a pinned session both absence and an unknown state require a pause.
inline Pad readXInput(DWORD slot) {
    return readXInputSlot(slot).value_or(Pad{});
}

template<class Target>
auto pollXInput(Target& session, float seconds)
    -> decltype(session.update(Device{}, Pad{}, seconds)) {
    return pollXInputWithReader(session, seconds, readXInput);
}
#endif

} // namespace pp::input
