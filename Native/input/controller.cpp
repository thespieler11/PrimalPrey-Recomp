#include "controller.hpp"
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace pp::input {
namespace {
Profile controllerProfile(StickSettings sticks) {
    Profile profile(sticks);
    auto& b = profile.bindings;
    b[index(Control::West)] = Action::LegacyR;
    b[index(Control::South)] = Action::LegacyQ;
    b[index(Control::R3)] = Action::LegacyF;
    b[index(Control::North)] = Action::LegacyE;
    b[index(Control::Left)] = Action::LegacyM;
    b[index(Control::Right)] = Action::LegacyB;
    if (sticks.swapSticks) std::swap(b[index(Control::L3)], b[index(Control::R3)]);
    return profile;
}

void validate(Device d) {
    const bool valid = (d.backend == Backend::XInput && d.id < 4) ||
                       (d.backend == Backend::SDL3 && d.id != 0);
    if (!valid) throw std::invalid_argument("Invalid controller slot or instance ID");
}

constexpr Action slots[] = {
    Action::Slot1, Action::Slot2, Action::Slot3, Action::Slot4, Action::Slot5,
    Action::Slot6, Action::Slot7, Action::Slot8, Action::Slot9, Action::Slot10
};
constexpr Action extras[] = {
    Action::LegacyC, Action::LegacyX, Action::LegacyI, Action::LegacyT, Action::LegacyN
};

unsigned sector(Wheel page, const Pad& pad, const StickSettings& settings) {
    const Vec stick = settings.swapSticks ? pad.left : pad.right;
    const auto radius = std::hypot(stick.x, stick.y);
    if (!std::isfinite(radius) || radius < .55f || radius <= settings.lookDeadzone) return 0;
    constexpr double tau = 6.283185307179586;
    const unsigned count = page == Wheel::Slots ? std::size(slots) : std::size(extras);
    const auto turns = std::atan2(stick.x, stick.y) / tau;
    return 1 + static_cast<unsigned>((1 + turns) * count + .5) % count;
}
} // namespace

ControllerSession::ControllerSession(Device device, StickSettings sticks)
    : selected_(device), mapper_(controllerProfile(sticks)), menu_(sticks) {
    validate(device);
}

void ControllerSession::setSticks(StickSettings sticks) {
    const Mapper gameplay(controllerProfile(sticks));
    const Menu menu(sticks);
    mapper_ = gameplay;
    menu_ = menu;
    interrupt();
}

void ControllerSession::interrupt() {
    paused_ = true;
    pauseReady_ = false;
    digitalMenu_ = true;
    canResume_ = pendingMission_ = recentering_ = false;
    wheel_ = Wheel::None;
    mapper_.reset();
    menu_.reset();
}

void ControllerSession::setActive(bool active) {
    if (!active) interrupt();
    active_ = active;
}

void ControllerSession::select(Device device) {
    validate(device);
    interrupt();
    selected_ = device;
}

bool ControllerSession::accepts(Device d) const {
    return selected_ && selected_->backend == d.backend && selected_->id == d.id;
}

bool ControllerSession::resume() {
    if (!paused_ || !canResume_ || !selected_) return false;
    mapper_.reset();
    menu_.reset();
    paused_ = canResume_ = false;
    return true;
}

ControllerFrame ControllerSession::update(Device source, Pad pad, float seconds) {
    ControllerFrame out;
    if (!accepts(source)) return out;
    if (!pad.connected) {
        out.gameplay.requestPause = !paused_;
        interrupt();
        selected_.reset();
        return out;
    }
    if (!active_) return out;
    // Only the 14 digital gamepad positions may enter. Triggers are analog.
    for (auto i = index(Control::LT); i < pad.buttons.size(); ++i) pad.buttons.reset(i);
    Sample sample;
    sample.pad = pad;
    if (paused_) {
        // Let the player correct stick drift using the D-pad. Never invent
        // a neutral sample for Resume or navigate from a stick held on entry.
        if (digitalMenu_) {
            const auto& sticks = mapper_.sticks();
            const auto move = sticks.swapSticks ? pad.right : pad.left;
            const auto look = sticks.swapSticks ? pad.left : pad.right;
            if (pad.buttons.none() && pad.lt < .40f && pad.rt < .40f &&
                std::hypot(move.x, move.y) <= sticks.moveDeadzone &&
                std::hypot(look.x, look.y) <= sticks.lookDeadzone)
                digitalMenu_ = false;
            else sample.pad.left = sample.pad.right = {};
        }
        out.menu = menu_.update(sample, seconds);
        canResume_ = canResume_ || (!digitalMenu_ && menu_.armed());
        if (!menu_.armed()) digitalMenu_ = true;
        return out;
    }

    const bool ready = mapper_.armed();
    auto frame = mapper_.update(sample, seconds);
    if (!ready) {
        // A stick outside the configured deadzone must not lock out Settings.
        // Require a fresh digital press even on attachment or resume.
        if (pad.buttons.none() && pad.lt < .40f && pad.rt < .40f) pauseReady_ = true;
        const bool settings = pad.buttons[index(Control::Down)];
        if (pauseReady_ && (settings || pad.buttons[index(Control::Start)])) {
            interrupt();
            out.gameplay.requestPause = true;
            out.gameplay.pressed.set(index(settings ? Action::Settings : Action::Pause));
            out.gameplay.held = out.gameplay.pressed;
        }
        return out;
    }
    if (frame.requestPause) {
        interrupt();
        out.gameplay = frame;
        return out;
    }

    if (recentering_) {
        recentering_ = !mapper_.neutral();
        return out;
    }

    const auto down = [&](Control key) { return pad.buttons[index(key)]; };
    const bool lb = down(Control::LB), rb = down(Control::RB);
    if (lb || rb || wheel_ != Wheel::None) {
        pendingMission_ = false;
        const Wheel held = lb ? Wheel::Slots : rb ? Wheel::Extras : Wheel::None;
        const bool cancel = (lb && rb) || down(Control::East) ||
            (wheel_ != Wheel::None && held != Wheel::None && held != wheel_);
        if (!cancel && held != Wheel::None) {
            out.wheel = wheel_ = held;
            out.highlight = sector(held, pad, mapper_.sticks());
            return out;
        }
        if (!cancel) {
            const auto choice = sector(wheel_, pad, mapper_.sticks());
            if (choice) {
                const auto action = (wheel_ == Wheel::Slots ? slots : extras)[choice - 1];
                out.gameplay.pressed.set(index(action));
            }
        }
        wheel_ = Wheel::None;
        // Keep Pause and Settings available while waiting for neutral.
        // All other outputs, including camera and trigger edges, stay muted.
        recentering_ = !mapper_.neutral();
        return out;
    }

    // Resolve Select on release. Start always wins during overlap, in either order.
    const auto mission = index(Action::Mission);
    frame.pressed.set(mission, pendingMission_ && !down(Control::Back));
    frame.held.reset(mission);
    pendingMission_ = down(Control::Back);
    out.gameplay = frame;
    return out;
}

} // namespace pp::input
