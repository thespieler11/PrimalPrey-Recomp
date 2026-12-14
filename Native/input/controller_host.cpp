#include "controller_host.hpp"
#include <stdexcept>
#include <utility>

namespace pp::input {

ControllerHost::ControllerHost(Backend backend, ControlsMenu menu, ControllerProfile profile)
    : backend_(backend), picker_(backend), menu_(std::move(menu)), initial_(profile) {
    if (backend != Backend::XInput && backend != Backend::SDL3)
        throw std::invalid_argument("Unsupported controller backend");
    initial_.validate();
}

std::optional<Device> ControllerHost::selected() const {
    return session_ ? session_->selected() : std::nullopt;
}

void ControllerHost::setInterrupted(Interruption reason, bool present) {
    const bool wasBlocked = blocked();
    interruptions_.set(index(reason), present);
    if (blocked() == wasBlocked) return;
    picker_.reset();
    sampledPad_.reset();
    if (session_) {
        session_->setActive(!blocked());
        menu_.update(*session_, {}); // discard an interrupted draft immediately
    }
}

std::optional<Device> ControllerHost::pick(const std::vector<PadSource>& pads) {
    if (blocked() || selected()) return {};
    const auto device = picker_.update(pads);
    if (!device) return {};
    picker_.reset();
    if (session_) {
        session_->select(*device); // keep the player's applied profile
    } else {
        session_.emplace(*device);
        session_->setProfile(initial_); // open paused, even on first selection
    }
    menu_.update(*session_, {});
    return device;
}

void ControllerHost::noteButtonPress(Device device, Control button) {
    if (session_) session_->noteButtonPress(device, button);
}

bool ControllerHost::invalidate(Device device) {
    if (device.backend != backend_) return false;
    if (!selected()) {
        picker_.reset();
        return false;
    }
    if (!session_->accepts(device)) return false;
    update(device, {}, 0);
    return true;
}

std::optional<ControllerFrame> ControllerHost::update(Device source, Pad pad, float seconds) {
    if (!session_ || !session_->accepts(source)) return {};
    if (pad.connected && !blocked()) sampledPad_ = pad;
    else sampledPad_.reset();
    const bool wasPaused = session_->paused();
    const auto frame = session_->update(source, pad, seconds);
    menu_.update(*session_, frame);
    if (!selected()) sampledPad_.reset(); // menu may have released the selected pad
    if (wasPaused || paused()) return {};
    return frame;
}

} // namespace pp::input
