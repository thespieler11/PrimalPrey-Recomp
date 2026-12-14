#pragma once
#include "input.hpp"
#include <cmath>
#include <stdexcept>

namespace pp::input {

struct DesktopProfile {
    Profile mapping;
    bool toggleWalk = true, toggleCrouch = false;
};

// Optional desktop gameplay path. Feed only the active game window's events.
// No device polling, global hooks, cursor control or controller translation.
class DesktopSession {
public:
    explicit DesktopSession(const DesktopProfile& profile = {})
        : mapper_(profile.mapping) {
        if (profile.mapping.bindings[index(Control::Esc)] != Action::Pause)
            throw std::invalid_argument("Desktop gameplay reserves Esc for Pause");
        toggles_.set(index(Action::Walk), profile.toggleWalk);
        toggles_.set(index(Action::Crouch), profile.toggleCrouch);
    }

    // Begin after explicit entry or Resume. A held key must be released
    // before a neutral update can arm gameplay. Never replay menu clicks.
    void begin(Buttons held) {
        stop();
        for (auto i = index(Control::W); i < held.size(); ++i)
            sample_.desktop[i] = held[i];
        active_ = true;
    }
    void stop() {
        active_ = false;
        mapper_.reset();
        sample_ = {};
        latched_.reset();
        shortcut_ = Action::None;
        dx_ = dy_ = 0;
    }
    bool active() const { return active_; }
    bool armed() const { return active_ && mapper_.armed(); }

    void button(Control key, bool down, bool repeat = false) {
        if (!active_ || key < Control::W || key >= Control::Count || (down && repeat)) return;
        // begin() seeds the held keys. Only a new edge can escape the
        // neutral wait, even if the entire tap falls between two updates.
        if (!armed() && down && !sample_.desktop[index(key)]) {
            const auto action = mapper_.binding(key);
            if (action == Action::Settings || (action == Action::Pause && shortcut_ == Action::None))
                shortcut_ = action;
        }
        sample_.desktop.set(index(key), down);
        mapper_.noteDesktopButton(key, down);
    }
    // Relative counts, positive Y up. Sum before converting to float so
    // small motion survives cancellation of large opposing deltas.
    void motion(double x, double y) {
        // Accept fractional SDL counts but reject non-finite or corrupt packets.
        if (!armed() || !(std::abs(x) <= 2147483648. && std::abs(y) <= 2147483648.)) return;
        dx_ += x;
        dy_ += y;
    }
    Frame update(float seconds) {
        if (!active_) return {};
        if (shortcut_ != Action::None) {
            const bool settings = shortcut_ == Action::Settings;
            stop();
            return Frame::pauseShortcut(settings);
        }
        sample_.mouse = {static_cast<float>(dx_), static_cast<float>(dy_)};
        dx_ = dy_ = 0;
        auto frame = mapper_.update(sample_, seconds);
        if (frame.requestPause) {
            stop();
            return frame;
        }
        latched_ ^= frame.pressed & toggles_;
        frame.held = (frame.held & ~toggles_) | latched_;
        return frame;
    }
private:
    Mapper mapper_;
    Action shortcut_ = Action::None;
    Sample sample_;
    Actions toggles_, latched_;
    double dx_ = 0, dy_ = 0;
    bool active_ = false;
};

} // namespace pp::input
