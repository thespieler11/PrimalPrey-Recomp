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
    // Available until the next tick. A disconnected pad is not a read error.
    std::optional<std::uint32_t> failedSlot() const { return failedSlot_; }

    // Readers may return Pad for known samples or optional<Pad> to signal
    // an unreadable slot with nullopt. Never infer absence from a read error.
    template<class Reader>
    std::optional<ControllerFrame> tickWithReader(float seconds, Reader read) {
        failedSlot_.reset();
        if (const auto selected = host_.selected()) {
            const std::optional<Pad> pad = read(selected->id);
            if (!pad) failedSlot_ = selected->id;
            return host_.update(*selected, pad.value_or(Pad{}), seconds);
        }
        if (host_.blocked()) return {};
        candidates_.clear();
        for (std::uint32_t slot = 0; slot < 4; ++slot) {
            const std::optional<Pad> pad = read(slot);
            if (!pad) {
                failedSlot_ = slot;
                host_.pick({}); // cancel even a South release on another slot
                return {};
            }
            if (pad->connected) candidates_.push_back({{Backend::XInput, slot}, *pad});
        }
        host_.pick(candidates_);
        return {};
    }
#ifdef _WIN32
    std::optional<ControllerFrame> tick(float seconds) { return tickWithReader(seconds, readXInputSlot); }
#endif
private:
    ControllerHost host_;
    std::optional<std::uint32_t> failedSlot_;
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
