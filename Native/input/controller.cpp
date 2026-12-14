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

unsigned sector(Wheel page, const Pad& pad, const StickSettings& settings, unsigned previous) {
    const Vec stick = settings.swapSticks ? pad.left : pad.right;
    const auto radius = std::hypot(stick.x, stick.y);
    if (!std::isfinite(radius) || radius < .55f || radius <= settings.lookDeadzone) return 0;
    constexpr double tau = 6.283185307179586;
    const unsigned count = page == Wheel::Slots ? firstExtra - firstSlot : routeCount - firstExtra;
    const double turns = std::atan2(stick.x, stick.y) / tau;
    // Keep the preview through small angular changes, including on release.
    // Measure the shortest arc so the margin also works across the wrap.
    if (previous) {
        constexpr double margin = 3.0 / 360;
        const double center = (previous - 1.0) / count;
        if (std::abs(std::remainder(turns - center, 1.0)) <= .5 / count + margin)
            return previous;
    }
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
    pendingMission_ = recentering_ = false;
    toggled_.reset();
    wheel_ = Wheel::None;
    highlight_ = 0;
    mapper_.reset();
    resetMenuInput();
}

void ControllerSession::resetMenuInput() {
    queued_.reset();
    digitalMenu_ = true;
    canResume_ = resumeConflict_ = false;
    pausedAxes_ = {};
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

void ControllerSession::clearSelection() {
    interrupt();
    selected_.reset();
}

bool ControllerSession::accepts(Device d) const {
    return selected_ && selected_->backend == d.backend && selected_->id == d.id;
}

bool ControllerSession::resume() {
    if (!paused_ || !canResume_ || resumeConflict_ || !selected_) return false;
    mapper_.reset();
    menu_.reset();
    paused_ = canResume_ = false;
    return true;
}

void ControllerSession::noteTrigger(Device source, Control trigger, float travel) {
    if (!accepts(source) || !active_) return;
    if (!paused_) mapper_.noteTrigger(trigger, travel);
    else if (trigger == Control::LT) resumeConflict_ |= profile_.triggers.left.down(travel, true);
    else if (trigger == Control::RT) resumeConflict_ |= profile_.triggers.right.down(travel, true);
}

void ControllerSession::noteStick(Device source, StickAxis axis, float value) {
    if (!accepts(source) || !active_ || !paused_) return;
    switch (axis) {
    case StickAxis::LeftX:  pausedAxes_.left.x = value; break;
    case StickAxis::LeftY:  pausedAxes_.left.y = value; break;
    case StickAxis::RightX: pausedAxes_.right.x = value; break;
    case StickAxis::RightY: pausedAxes_.right.y = value; break;
    }
    resumeConflict_ |= !sticksCentered(pausedAxes_, profile_.sticks);
}

void ControllerSession::noteButtonRelease(Device source, Control button) {
    if (accepts(source) && active_ && !paused_) mapper_.noteButton(button, false);
}

void ControllerSession::noteButtonPress(Device source, Control button) {
    if (!accepts(source) || !active_) return;
    // The SDL adapter reports an unmapped button (including Guide) as
    // Count. It can block a menu gesture but must never index the bindings.
    if (button == Control::Count && paused_) resetMenuInput();
    if (index(button) >= index(Control::LT)) return;
    if (paused_) {
        if (button != Control::South) resumeConflict_ = true;
        if (button == Control::Start || button == Control::Back) resetMenuInput();
        else if (menu_.armed()) queued_.set(index(button));
        return;
    }
    if (button == Control::Back) {
        if (mapper_.armed() && !recentering_ && wheel_ == Wheel::None) pendingMission_ = true;
        return;
    }
    mapper_.noteButton(button, true);
    const bool shortcut = button == Control::Start || button == Control::Down;
    if (mapper_.armed() || (shortcut && pauseReady_)) queued_.set(index(button));
}

ControllerFrame ControllerSession::update(Device source, Pad pad, float seconds) {
    ControllerFrame out;
    if (!accepts(source)) return out;
    if (!pad.connected) {
        out.gameplay.requestPause = !paused_;
        clearSelection();
        return out;
    }
    if (!active_) return out;
    const Buttons taps = queued_;
    queued_.reset();
    // Only the 14 digital gamepad positions may enter. Triggers are analog.
    for (auto i = index(Control::LT); i < pad.buttons.size(); ++i) pad.buttons.reset(i);
    Sample sample;
    sample.pad = pad;
    if (paused_) {
        out.pauseEpoch = pauseEpoch_;
        out.menuPad = pad;
        out.menuSeconds = seconds;
        // A reserved button cannot confirm, navigate or apply an edit.
        // Require release without changing the page or discarding a draft.
        if (pad.unmappedButtonHeld || pad.buttons[index(Control::Start)] || pad.buttons[index(Control::Back)]) {
            resetMenuInput();
            return out;
        }
        // Track both axes from this sample through the next event batch.
        // A short extra input only vetoes Resume, leaving drift tuning usable.
        pausedAxes_.left = pad.left;
        pausedAxes_.right = pad.right;
        const bool conflict = resumeConflict_;
        resumeConflict_ = false;
        // Let the player correct analog drift using the D-pad. Never invent
        // a neutral sample for Resume or navigate from a stick held on entry.
        const bool atRest = analogRest(pad, profile_.sticks, profile_.triggers).atRest();
        if (digitalMenu_) {
            if (pad.buttons.none() && atRest)
                digitalMenu_ = false;
            else sample.pad.left = sample.pad.right = {};
        }
        // Trigger thresholds apply to the real neutral check above. They
        // cannot navigate, confirm or lock out the digital recovery menu.
        sample.pad.lt = sample.pad.rt = 0;
        // Only Cancel can fire from a tap alone. Other delivered presses
        // prevent an apparently isolated confirmation or idle reading.
        if (taps[index(Control::East)]) sample.pad.buttons.set(index(Control::East));
        out.menuArmed = menu_.armed() && (taps & ~pad.buttons).none();
        out.menu = menu_.update(sample, seconds);
        // Consume the Confirm edge before suppressing it so lifting only
        // the other button cannot apply a draft on the following poll.
        // Analog drift must still allow access to tuning and Apply.
        if (out.menu == MenuEvent::Confirm && (!out.menuArmed || pad.buttons.count() != 1))
            out.menu = MenuEvent::None;
        // A previous neutral poll arms navigation, not a future Resume
        // while another control is active. Confirm itself resets the menu.
        canResume_ = !digitalMenu_ && atRest && !conflict &&
                     (out.menu == MenuEvent::Confirm || (pad.buttons.none() && menu_.armed()));
        if (!menu_.armed()) digitalMenu_ = true;
        return out;
    }

    const bool ready = mapper_.armed();
    auto frame = mapper_.update(sample, seconds);
    if (!ready) {
        // Analog drift must not lock out Settings.
        // Require a fresh digital press even on attachment or resume.
        if (pad.buttons.none()) pauseReady_ = true;
        const auto shortcuts = pad.buttons | taps;
        const bool settings = shortcuts[index(Control::Down)];
        if (pauseReady_ && (settings || shortcuts[index(Control::Start)])) {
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
    const auto seen = pad.buttons | taps;
    if (seen[index(Control::LB)] || seen[index(Control::RB)] || wheel_ != Wheel::None) {
        pendingMission_ = false;
        const Wheel held = lb ? Wheel::Slots : rb ? Wheel::Extras : Wheel::None;
        // A shoulder tap with no sampled open wheel cannot choose a sector.
        // An opposing shoulder or East cancels even on the release poll.
        const bool slots = seen[index(Control::LB)] || wheel_ == Wheel::Slots;
        const bool extras = seen[index(Control::RB)] || wheel_ == Wheel::Extras;
        const bool cancel = (slots && extras) || seen[index(Control::East)] ||
            (held == Wheel::None && wheel_ == Wheel::None);
        if (!cancel && held != Wheel::None) {
            out.wheel = wheel_ = held;
            out.highlight = highlight_ = sector(held, pad, mapper_.sticks(), highlight_);
            return out;
        }
        if (!cancel) {
            const auto choice = sector(wheel_, pad, mapper_.sticks(), highlight_);
            if (choice) {
                const auto base = wheel_ == Wheel::Slots ? firstSlot : firstExtra;
                const auto action = profile_.bindings[base + choice - 1];
                if (action != Action::None) out.gameplay.pressed.set(index(action));
            }
        }
        wheel_ = Wheel::None;
        highlight_ = 0;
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

    // Only routed gameplay presses can change a toggle. Keep the mapper's
    // physical edges intact so shared controls still require release.
    const auto toggle = [&](Action action) {
        const auto bit = index(action);
        if (frame.pressed[bit]) toggled_.flip(bit);
        frame.held.set(bit, toggled_[bit]);
    };
    if (profile_.toggleWalk) toggle(Action::Walk);
    if (profile_.toggleCrouch) toggle(Action::Crouch);
    out.gameplay = frame;
    return out;
}

} // namespace pp::input
