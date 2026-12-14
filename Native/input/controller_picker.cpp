#include "controller_picker.hpp"
#include <algorithm>
#include <stdexcept>

namespace pp::input {

void ControllerPicker::reset() {
    ids_.clear();
    observed_.reset();
    pending_.reset();
    ready_ = ambiguous_ = false;
}

void ControllerPicker::observePress(Device device, bool south) {
    if (device.backend != backend_ || !device.valid()) return;
    if (!south || (pending_ && pending_->id != device.id) ||
        (observed_ && observed_->id != device.id)) {
        pending_.reset();
        ready_ = false;
        ambiguous_ = true;
    }
    observed_ = device;
}

std::optional<Device> ControllerPicker::update(const std::vector<PadSource>& sources) {
    // Never choose by enumeration order or analog activity. Drift must not
    // prevent reaching the digital recovery menu on the chosen pad.
    if (sources.empty()) {
        reset();
        return {};
    }
    bool changed = ids_.size() != sources.size();
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const auto& source = sources[i];
        const auto id = source.device.id;
        if (source.device.backend != backend_ || !source.device.valid() ||
            std::any_of(sources.begin(), sources.begin() + i,
                        [id](const PadSource& other) { return other.device.id == id; })) {
            reset();
            throw std::invalid_argument("Expected distinct devices from one controller backend");
        }
        if (!source.pad.connected) {
            reset();
            return {};
        }
        if (!changed && ids_[i] != id) changed = true;
    }
    if (changed) {
        reset();
        for (const auto& source : sources) ids_.push_back(source.device.id);
    }

    const auto observed = observed_;
    observed_.reset();
    std::optional<Device> pressed;
    for (const auto& source : sources) {
        const auto buttons = source.pad.buttons;
        if (buttons.none() && !source.pad.unmappedButtonHeld) continue;
        if (source.pad.unmappedButtonHeld || pressed || (observed && observed->id != source.device.id) ||
            (pending_ && pending_->id != source.device.id) ||
            buttons.count() != 1 || !buttons[index(Control::South)]) {
            pending_.reset();
            ready_ = false;
            ambiguous_ = true;
            return {};
        }
        pressed = source.device;
    }
    if (pressed) {
        if (ready_) pending_ = pressed;
        return {};
    }
    const auto result = pending_;
    pending_.reset();
    ready_ = true;
    ambiguous_ = false;
    return result;
}

} // namespace pp::input
