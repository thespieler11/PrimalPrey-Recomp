#pragma once
#include "controller_driver.hpp"
#include "trial_error.hpp"
#include <chrono>
#include <ostream>
#include <iomanip>
#include <limits>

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
                   "wheel,motion,lx,ly,rx,ry,lt,rt\n"
                << std::setprecision(std::numeric_limits<float>::max_digits10);
    }
    bool sample(const ControllerHost& host, const std::optional<ControllerFrame>& frame,
                Clock::time_point now) {
        if (host.ambiguous()) throw TrialError("Ambiguous pick during recovery");
        const auto selected = host.selected();
        if (selected) picked_ = true;
        else if (picked_) lost_ = true;
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - start_);
        // Match the offline review, including the interval ending in
        // selection loss. Waiting for discovery has no maximum gap.
        if (previous_ && elapsed <= *previous_) throw TrialError("Recovery clock did not advance");
        if (previous_ && wasSelected_ && elapsed - *previous_ > std::chrono::milliseconds(100))
            throw TrialError("Sampling gap over 100 ms during recovery");
        previous_ = elapsed;
        wasSelected_ = selected.has_value();
        const auto& pad = host.sampledPad();
        const auto gameplay = frame ? frame->gameplay : Frame{};
        output_ << source_ << ',' << elapsed.count() << ',';
        if (selected) output_ << selected->id;
        output_ << ',';
        if (pad) output_ << std::hex << pad->buttons.to_ullong() << std::dec;
        output_ << ',' << host.paused() << ',' << index(host.menu().page()) << ',' << frame.has_value()
                << ',' << std::hex << gameplay.pressed.to_ullong() << ',' << gameplay.held.to_ullong()
                << std::dec << ',' << (frame && frame->wheel != Wheel::None)
                << ',' << (gameplay.movement.x || gameplay.movement.y ||
                           gameplay.lookDegrees.x || gameplay.lookDegrees.y);
        if (pad)
            output_ << ',' << pad->left.x << ',' << pad->left.y << ',' << pad->right.x << ','
                    << pad->right.y << ',' << pad->lt << ',' << pad->rt;
        else output_ << ",,,,,,";
        output_ << std::endl;
        if (elapsed >= std::chrono::seconds(60))
            throw TrialError("Recovery trial timed out");
        if (!mission_ && lost_ && selected && gameplay.pressed[index(Action::Mission)]) mission_ = now;
        return mission_ && now - *mission_ >= std::chrono::milliseconds(500);
    }
private:
    std::ostream& output_;
    const char* source_;
    Clock::time_point start_;
    std::optional<Clock::time_point> mission_;
    std::optional<std::chrono::microseconds> previous_;
    bool wasSelected_ = false, picked_ = false, lost_ = false;
};

} // namespace pp::input
