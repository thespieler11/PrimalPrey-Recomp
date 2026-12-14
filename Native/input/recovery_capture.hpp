#pragma once
#include "controller_driver.hpp"
#include <chrono>
#include <ostream>
#include <stdexcept>

namespace pp::input {

// Diagnostic only. Record the actual driver result without polling twice.
// Keep half a second after the first Mission following reselection. The
// offline reviewer checks the sequence and the separate keyboard observation.
class RecoveryCapture {
public:
    using Clock = std::chrono::steady_clock;
    RecoveryCapture(std::ostream& output, const char* source, Clock::time_point start)
        : output_(output), source_(source), start_(start) {
        output_ << "source,elapsed_us,device_id,buttons_hex,paused,page,frame,pressed_hex,held_hex,"
                   "wheel,motion\n";
    }
    bool sample(const ControllerHost& host, const std::optional<ControllerFrame>& frame,
                Clock::time_point now) {
        if (host.ambiguous()) throw std::runtime_error("Ambiguous pick during recovery");
        const auto selected = host.selected();
        if (selected) picked_ = true;
        else if (picked_) lost_ = true;
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - start_);
        const auto& buttons = host.sampledButtons();
        const auto gameplay = frame ? frame->gameplay : Frame{};
        output_ << source_ << ',' << elapsed.count() << ',';
        if (selected) output_ << selected->id;
        output_ << ',';
        if (buttons) output_ << std::hex << buttons->to_ulong() << std::dec;
        output_ << ',' << host.paused() << ',' << index(host.menu().page()) << ',' << frame.has_value()
                << ',' << std::hex << gameplay.pressed.to_ullong() << ',' << gameplay.held.to_ullong()
                << std::dec << ',' << (frame && frame->wheel != Wheel::None)
                << ',' << (gameplay.movement.x || gameplay.movement.y ||
                           gameplay.lookDegrees.x || gameplay.lookDegrees.y) << std::endl;
        if (elapsed >= std::chrono::seconds(60))
            throw std::runtime_error("Recovery trial timed out");
        if (!mission_ && lost_ && selected && gameplay.pressed[index(Action::Mission)]) mission_ = now;
        return mission_ && now - *mission_ >= std::chrono::milliseconds(500);
    }
private:
    std::ostream& output_;
    const char* source_;
    Clock::time_point start_;
    std::optional<Clock::time_point> mission_;
    bool picked_ = false, lost_ = false;
};

} // namespace pp::input
