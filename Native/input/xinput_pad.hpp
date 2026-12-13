#pragma once
#include "input.hpp"
#include <windows.h>
#include <Xinput.h>

namespace pp::input {

inline Pad decodeXInput(const XINPUT_GAMEPAD& raw) {
    Pad p;
    p.connected = true;
    p.left = {axis(raw.sThumbLX), axis(raw.sThumbLY)};
    p.right = {axis(raw.sThumbRX), axis(raw.sThumbRY)};
    p.lt = raw.bLeftTrigger / 255.f;
    p.rt = raw.bRightTrigger / 255.f;
    constexpr WORD masks[] = {
        XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
        XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_LEFT_THUMB,
        XINPUT_GAMEPAD_RIGHT_THUMB, XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER,
        XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN,
        XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT
    };
    static_assert(sizeof(masks) / sizeof(*masks) == index(Control::LT));
    for (std::size_t i = 0; i < index(Control::LT); ++i)
        p.buttons.set(i, (raw.wButtons & masks[i]) != 0);
    return p;
}

inline Pad readXInput(DWORD slot) {
    XINPUT_STATE state{};
    if (slot >= XUSER_MAX_COUNT || XInputGetState(slot, &state) != ERROR_SUCCESS) return {};
    return decodeXInput(state.Gamepad);
}

} // namespace pp::input
