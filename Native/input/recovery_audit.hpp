#pragma once
#include "controller_driver.hpp"
#include "pick_audit.hpp"
#ifdef PREY_INPUT_SDL
#include "trial_picker.hpp"
#endif

namespace pp::input {

// Diagnostic only. Keep the game driver pinned to its selected device.
// Secondary samples can veto evidence but never supply session input.
inline void requireRestingPad(const Pad& pad) {
    if (pad.buttons.any() || !sticksCentered(pad, {}) || !TriggerSettings{}.released(pad.lt, pad.rt))
        throw TrialError("Another controller active during recovery");
}

template<class Reader>
std::optional<ControllerFrame> tickXInputRecovery(XInputDriver& driver, float seconds, Reader read) {
    if (const auto selected = driver.host().selected()) {
        // While picking, the driver already polls all four slots. After a
        // pick it reads only the selected slot. Do not sample that slot twice.
        for (std::uint32_t id = 0; id < 4; ++id) {
            if (id == selected->id) continue;
            const auto pad = read(id);
            if (pad.connected) requireRestingPad(pad);
        }
        return driver.tickWithReader(seconds, read);
    }
    return driver.tickWithReader(seconds, [&](std::uint32_t id) {
        const auto pad = read(id);
        if (pad.connected) requirePickRest(pad);
        return pad;
    });
}

#ifdef PREY_INPUT_SDL
class RestingSDL {
    struct Other {
        std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)> handle{nullptr, SDL_CloseGamepad};
        Pad previous;
    };
    std::map<SDL_JoystickID, Other> others_;
    SDLDriver::Discovery discovery_;
public:
    PickAxes picking;
    explicit RestingSDL(SDLDriver::Discovery discovery) : discovery_(discovery) {}

    // While a selection exists, keep one independent state per other
    // instance. A diagonal can cross the deadzone in two separate polls.
    void observe(const SDL_GamepadAxisEvent& motion) {
        checkRestingAxis(others_[motion.which].previous, motion);
    }

    void sample(std::optional<Device> selected) {
        if (!selected) {
            others_.clear();
            return;
        }
        int count = 0;
        std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), SDL_free);
        if (!ids) throw TrialError("Recovery enumeration failed");
        decltype(others_) current;
        for (int i = 0; i < count; ++i) {
            const auto id = ids.get()[i];
            if (id == selected->id ||
                (discovery_ == SDLDriver::Discovery::VirtualOnly && !SDL_IsJoystickVirtual(id))) continue;
            auto& other = current[id];
            auto prior = others_.find(id);
            if (prior != others_.end()) other.handle = std::move(prior->second.handle);
            if (!other.handle) other.handle.reset(SDL_OpenGamepad(id));
            other.previous = readSDL(other.handle.get());
            if (!other.previous.connected) throw TrialError("Cannot check secondary SDL controller");
            requireMappedButtons(other.handle.get());
            requireRestingPad(other.previous);
        }
        others_ = std::move(current);
    }
};
#endif
} // namespace pp::input
