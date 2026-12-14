#include "controller.hpp"
#include <cmath>
#include <stdexcept>

namespace pp::input {
namespace {
Profile gameplayProfile(const ControllerProfile& config) {
    Profile profile(config.sticks);
    profile.triggers = config.triggers;
    for (std::size_t i = 0; i < firstSlot; ++i)
        profile.bindings[index(config.physical(i))] = config.bindings[i];
    return profile;
}

void validate(Device d) {
    if (!d.valid()) throw std::invalid_argument("Invalid controller slot or instance ID");
}

unsigned sector(Wheel page, const Pad& pad, const StickSettings& settings) {
    const Vec stick = settings.swapSticks ? pad.left : pad.right;
    const auto radius = std::hypot(stick.x, stick.y);
    if (!std::isfinite(radius) || radius < .55f || radius <= settings.lookDeadzone) return 0;
    constexpr double tau = 6.283185307179586;
    const unsigned count = page == Wheel::Slots ? firstExtra - firstSlot : routeCount - firstExtra;
    const auto turns = std::atan2(stick.x, stick.y) / tau;
    return 1 + static_cast<unsigned>((1 + turns) * count + .5) % count;
}
} // namespace

void ControllerProfile::validate() const {
    for (std::size_t i = 0; i < routeCount; ++i)
        if (!allows(i, bindings[i])) throw std::invalid_argument("Unsupported controller binding");
    (void)Mapper(gameplayProfile(*this)); // reuse the mapper's tuning limits
}

ControllerSession::ControllerSession(Device device, StickSettings sticks)
    : selected_(device), profile_(sticks), mapper_(gameplayProfile(profile_)), menu_(sticks) {
    validate(device);
}

void ControllerSession::setSticks(StickSettings sticks) {
    auto config = profile_;
    config.sticks = sticks;
    setProfile(config);
}

void ControllerSession::setProfile(const ControllerProfile& config) {
    config.validate();
    const Mapper gameplay(gameplayProfile(config));
    const Menu menu(config.sticks);
    profile_ = config;
    mapper_ = gameplay;
    menu_ = menu;
    interrupt();
}

void ControllerSession::interrupt() {
    ++pauseEpoch_;
    paused_ = true;
    pauseReady_ = false;
    pendingMission_ = queuedStart_ = recentering_ = false;
    wheel_ = Wheel::None;
    mapper_.reset();
    resetMenuInput();
}

void ControllerSession::resetMenuInput() {
    digitalMenu_ = true;
    canResume_ = false;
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

void ControllerSession::notePairPress(Device source, Control button) {
    if (!accepts(source) || !active_) return;
    if (paused_) {
        if (button == Control::Start || button == Control::Back) resetMenuInput();
        return;
    }
    // Start shares the sampled digital recovery gate even during analog drift.
    // Select still needs full gameplay readiness.
    if (button == Control::Start && (mapper_.armed() || pauseReady_)) queuedStart_ = true;
    if (button == Control::Back && mapper_.armed() && !recentering_ && wheel_ == Wheel::None)
        pendingMission_ = true;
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
    if (queuedStart_) {
        pad.buttons.set(index(Control::Start));
        queuedStart_ = false;
    }
    // Only the 14 digital gamepad positions may enter. Triggers are analog.
    for (auto i = index(Control::LT); i < pad.buttons.size(); ++i) pad.buttons.reset(i);
    Sample sample;
    sample.pad = pad;
    if (paused_) {
        out.pauseEpoch = pauseEpoch_;
        // A reserved button cannot confirm, navigate or apply an edit.
        // Require release without changing the page or discarding a draft.
        if (pad.buttons[index(Control::Start)] || pad.buttons[index(Control::Back)]) {
            resetMenuInput();
            return out;
        }
        // Let the player correct analog drift using the D-pad. Never invent
        // a neutral sample for Resume or navigate from a stick held on entry.
        if (digitalMenu_) {
            const auto& sticks = mapper_.sticks();
            const auto move = sticks.swapSticks ? pad.right : pad.left;
            const auto look = sticks.swapSticks ? pad.left : pad.right;
            if (pad.buttons.none() && profile_.triggers.released(pad.lt, pad.rt) &&
                std::hypot(move.x, move.y) <= sticks.moveDeadzone &&
                std::hypot(look.x, look.y) <= sticks.lookDeadzone)
                digitalMenu_ = false;
            else sample.pad.left = sample.pad.right = {};
        }
        // Trigger thresholds apply to the real neutral check above. They
        // cannot navigate, confirm or lock out the digital recovery menu.
        sample.pad.lt = sample.pad.rt = 0;
        out.menu = menu_.update(sample, seconds);
        canResume_ = canResume_ || (!digitalMenu_ && menu_.armed());
        if (!menu_.armed()) digitalMenu_ = true;
        return out;
    }

    const bool ready = mapper_.armed();
    auto frame = mapper_.update(sample, seconds);
    if (!ready) {
        // Analog drift must not lock out Settings.
        // Require a fresh digital press even on attachment or resume.
        if (pad.buttons.none()) pauseReady_ = true;
        const bool settings = pad.buttons[index(Control::Down)];
        if (pauseReady_ && (settings || pad.buttons[index(Control::Start)])) {
            interrupt();
            out.pauseEpoch = pauseEpoch_;
            out.gameplay.requestPause = true;
            out.gameplay.pressed.set(index(settings ? Action::Settings : Action::Pause));
            out.gameplay.held = out.gameplay.pressed;
        }
        return out;
    }
    if (frame.requestPause) {
        interrupt();
        out.pauseEpoch = pauseEpoch_;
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
                const auto base = wheel_ == Wheel::Slots ? firstSlot : firstExtra;
                const auto action = profile_.bindings[base + choice - 1];
                if (action != Action::None) out.gameplay.pressed.set(index(action));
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
