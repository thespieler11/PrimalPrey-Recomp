#pragma once
#include "controller.hpp"
#include <vector>

namespace pp::input {

struct PadSource {
    Device device;
    Pad pad;
};

// Use only on the controller selection screen. Sample one backend at a time,
// with the complete list in stable order. Never forward a pick as gameplay.
class ControllerPicker {
public:
    explicit ControllerPicker(Backend backend) : backend_(backend) {}
    // Call on focus loss, remapping or an interruption between samples.
    void reset();
    // Returns a single pulse on release of an isolated South press.
    std::optional<Device> update(const std::vector<PadSource>& sources);
    // Button-down events can veto a pick, never complete one.
    void observePress(Device device, bool south);
    bool ambiguous() const { return ambiguous_; }
private:
    Backend backend_;
    std::vector<std::uint32_t> ids_;
    std::optional<Device> pending_, observed_;
    bool ready_ = false, ambiguous_ = false;
};

} // namespace pp::input
