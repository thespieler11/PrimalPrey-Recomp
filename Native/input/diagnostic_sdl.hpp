#pragma once
#include <SDL3/SDL.h>
#include <stdexcept>

namespace pp::input {

// Standalone monitor/test process only. The game host owns its own SDL lifetime.
struct DiagnosticPad {
    DiagnosticPad() = default;
    DiagnosticPad(const DiagnosticPad&) = delete;
    ~DiagnosticPad() { close(); }
    DiagnosticPad& operator=(const DiagnosticPad&) = delete;
    static void require(bool ok, const char* message) {
        if (!ok) throw std::runtime_error(message);
    }
    SDL_JoystickID virtualId = 0;
    SDL_Gamepad* device = nullptr;

    void close() {
        if (device) SDL_CloseGamepad(device);
        device = nullptr;
        if (virtualId) SDL_DetachVirtualJoystick(virtualId);
        virtualId = 0;
    }
    void attach() {
        SDL_VirtualJoystickDesc desc{};
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
        desc.name = "Controls lane virtual fixture";
        virtualId = SDL_AttachVirtualJoystick(&desc);
        require(virtualId != 0 && SDL_IsJoystickVirtual(virtualId), "Virtual attachment failed");
        device = SDL_OpenGamepad(virtualId);
        require(device != nullptr, "Virtual gamepad open failed");
    }
};

// Additional virtual devices must be destroyed before the SDL owner.
struct DiagnosticSDL : DiagnosticPad {
    enum class Input { Fixture, Live };
    inline static constexpr const char* fixtureHints[] = {
        SDL_HINT_JOYSTICK_HIDAPI, SDL_HINT_JOYSTICK_IOKIT, SDL_HINT_JOYSTICK_MFI,
        SDL_HINT_JOYSTICK_DIRECTINPUT, SDL_HINT_XINPUT_ENABLED, SDL_HINT_JOYSTICK_GAMEINPUT,
        SDL_HINT_JOYSTICK_RAWINPUT, SDL_HINT_JOYSTICK_WGI
    };
    explicit DiagnosticSDL(bool events = false, Input input = Input::Fixture) {
#ifndef _WIN32
        require(input == Input::Fixture, "Live diagnostics require Windows");
#endif
        // Each monitor process runs one mode. Disable hardware backends
        // before SDL initialization in tests, including on Windows.
        if (input == Input::Fixture) {
            for (const auto hint : fixtureHints)
                require(SDL_SetHintWithPriority(hint, "0", SDL_HINT_OVERRIDE), "Driver hint failed");
        }
        if (!SDL_Init(SDL_INIT_GAMEPAD)) throw std::runtime_error(SDL_GetError());
        SDL_SetGamepadEventsEnabled(events);
    }
    ~DiagnosticSDL() { close(); SDL_Quit(); }
};

} // namespace pp::input
