#pragma once
#include "controller.hpp"
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_events.h>

namespace pp::input {

template<class ReadAxis, class ReadButton>
Pad decodeSDL(ReadAxis read, ReadButton pressed) {
    Pad p;
    p.connected = true;
    p.left = {axis(read(SDL_GAMEPAD_AXIS_LEFTX)), -axis(read(SDL_GAMEPAD_AXIS_LEFTY))};
    p.right = {axis(read(SDL_GAMEPAD_AXIS_RIGHTX)), -axis(read(SDL_GAMEPAD_AXIS_RIGHTY))};
    p.lt = read(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 32767.f;
    p.rt = read(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 32767.f;
    constexpr SDL_GamepadButton buttons[] = {
        SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
        SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
        SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK,
        SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
        SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
        SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
        SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT
    };
    static_assert(sizeof(buttons) / sizeof(*buttons) == index(Control::LT));
    for (std::size_t i = 0; i < index(Control::LT); ++i)
        p.buttons.set(i, pressed(buttons[i]));
    return p;
}

// The host pumps SDL events and owns the open gamepad and its lifetime.
inline Pad readSDL(SDL_Gamepad* device) {
    if (!device || !SDL_GamepadConnected(device)) return {};
    return decodeSDL(
        [device](SDL_GamepadAxis a) { return SDL_GetGamepadAxis(device, a); },
        [device](SDL_GamepadButton b) { return SDL_GetGamepadButton(device, b); });
}

// Forward events from the host pump before polling. A mapping or Steam
// handle change can reinterpret a held button without disconnecting the pad.
// Return true exactly when the host must stop and reconfirm the selection.
template<class Target>
bool handleSDLDeviceEvent(Target& session, const SDL_Event& event) {
    if (event.type != SDL_EVENT_GAMEPAD_REMOVED && event.type != SDL_EVENT_GAMEPAD_REMAPPED &&
        event.type != SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED) return false;
    const Device source{Backend::SDL3, event.gdevice.which};
    return session.invalidate(source);
}

// For gameplay hosts, use this instead of the device-only helper. Coalesce
// button downs with the next snapshot. Return true only on lost selection.
template<class Target>
bool handleSDLInputEvent(Target& session, const SDL_Event& event) {
    if (event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN) return handleSDLDeviceEvent(session, event);
    const Device source{Backend::SDL3, event.gbutton.which};
    if (event.gbutton.button == SDL_GAMEPAD_BUTTON_START)
        session.notePairPress(source, Control::Start);
    else if (event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK)
        session.notePairPress(source, Control::Back);
    return false;
}

// Call once for the selected device after pumping SDL events. A missing,
// disconnected or replaced handle loses selection and requires reconfirmation.
template<class Target>
auto pollSDL(Target& session, SDL_Gamepad* device, float seconds)
    -> decltype(session.update(Device{}, Pad{}, seconds)) {
    const auto selected = session.selected();
    if (!selected || selected->backend != Backend::SDL3) return {};
    const bool matches = device && SDL_GetGamepadID(device) == selected->id;
    return session.update(*selected, matches ? readSDL(device) : Pad{}, seconds);
}

} // namespace pp::input
