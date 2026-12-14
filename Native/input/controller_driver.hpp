#pragma once
#include "controller_host.hpp"
#include "xinput_pad.hpp"
#include <utility>
#ifdef PREY_INPUT_SDL
#include "sdl_pad.hpp"
#include <map>
#include <memory>
#endif

namespace pp::input {

// Discover only while choosing. One tick consumes either a complete selection
// sample or one selected pad, never both. No window, thread or global polling.
class XInputDriver {
public:
    explicit XInputDriver(ControlsMenu menu = {}, ControllerProfile profile = ControllerProfile{})
        : host_(Backend::XInput, std::move(menu), profile) {}
    const ControllerHost& host() const { return host_; }
    void setInterrupted(Interruption reason, bool present) { host_.setInterrupted(reason, present); }
    void lostSlot(std::uint32_t slot) { host_.invalidate({Backend::XInput, slot}); }

    template<class Reader>
    std::optional<ControllerFrame> tickWithReader(float seconds, Reader read) {
        if (host_.selected()) return pollXInputWithReader(host_, seconds, read);
        if (host_.blocked()) return {};
        candidates_.clear();
        for (std::uint32_t slot = 0; slot < 4; ++slot) {
            const auto pad = read(slot);
            if (pad.connected) candidates_.push_back({{Backend::XInput, slot}, pad});
        }
        host_.pick(candidates_);
        return {};
    }
#ifdef _WIN32
    std::optional<ControllerFrame> tick(float seconds) { return tickWithReader(seconds, readXInput); }
#endif
private:
    ControllerHost host_;
    std::vector<PadSource> candidates_;
};

#ifdef PREY_INPUT_SDL
// The embedding program owns SDL initialization, event pumping and shutdown.
// Destroy the driver before SDL_Quit. Handle events even between ticks.
class SDLDriver {
public:
    enum class Discovery { All, VirtualOnly };
    explicit SDLDriver(ControlsMenu menu = {}, ControllerProfile profile = ControllerProfile{},
                       Discovery discovery = Discovery::All)
        : host_(Backend::SDL3, std::move(menu), profile), discovery_(discovery) {}
    const ControllerHost& host() const { return host_; }
    void setInterrupted(Interruption reason, bool present);
    bool handleEvent(const SDL_Event& event);
    // Optional diagnostic output for the otherwise unrecorded selection
    // samples. These are the exact candidates used for the pick.
    std::optional<ControllerFrame> tick(float seconds, std::vector<PadSource>* discoverySamples = nullptr);
private:
    using Handle = std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)>;
    ControllerHost host_;
    Discovery discovery_;
    std::map<SDL_JoystickID, Handle> handles_;
};
#endif

} // namespace pp::input
