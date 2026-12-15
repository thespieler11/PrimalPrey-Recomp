#include "input.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace pp::input {

Profile::Profile(StickSettings sticks) : StickSettings(sticks) {
    auto bind = [&](Control key, Action action) { bindings[index(key)] = action; };
    bind(Control::W, Action::Forward);
    bind(Control::S, Action::Backward);
    bind(Control::A, Action::Left);
    bind(Control::D, Action::Right);
    bind(Control::ArrowLeft, Action::LookLeft);
    bind(Control::ArrowRight, Action::LookRight);
    bind(Control::ArrowUp, Action::LookUp);
    bind(Control::ArrowDown, Action::LookDown);
    bind(Control::Shift, Action::Walk);
    bind(Control::L3, Action::Walk);
    bind(Control::Ctrl, Action::Crouch);
    bind(Control::East, Action::Crouch);
    bind(Control::Enter, Action::Primary);
    bind(Control::Mouse1, Action::Primary);
    bind(Control::RT, Action::Primary);
    bind(Control::Mouse2, Action::Secondary);
    bind(Control::LT, Action::Secondary);
    bind(Control::Tab, Action::Mission);
    bind(Control::Back, Action::Mission);
    bind(Control::F1, Action::Help);
    bind(Control::Up, Action::Help);
    bind(Control::Esc, Action::Pause);
    bind(Control::Start, Action::Pause);
    bind(Control::Down, Action::Settings);
    // Keep the remaining original bindings as opaque action IDs. The host
    // decides which actions consume a press or continuous held state.
    bind(Control::R, Action::LegacyR);
    bind(Control::Q, Action::LegacyQ);
    bind(Control::F, Action::LegacyF);
    bind(Control::E, Action::LegacyE);
    bind(Control::Digit1, Action::Slot1);
    bind(Control::Digit2, Action::Slot2);
    bind(Control::Digit3, Action::Slot3);
    bind(Control::Digit4, Action::Slot4);
    bind(Control::Digit5, Action::Slot5);
    bind(Control::Digit6, Action::Slot6);
    bind(Control::Digit7, Action::Slot7);
    bind(Control::Digit8, Action::Slot8);
    bind(Control::Digit9, Action::Slot9);
    bind(Control::Digit0, Action::Slot10);
    bind(Control::M, Action::LegacyM);
    bind(Control::C, Action::LegacyC);
    bind(Control::X, Action::LegacyX);
    bind(Control::I, Action::LegacyI);
    bind(Control::B, Action::LegacyB);
    bind(Control::T, Action::LegacyT);
    bind(Control::N, Action::LegacyN);
}

float axis(std::int16_t value) {
    return value / (value < 0 ? 32768.f : 32767.f);
}

Vec radial(Vec v, float deadzone, StickCurve curve) {
    const float length = std::hypot(v.x, v.y);
    if (!(deadzone >= 0 && deadzone < 1) || !std::isfinite(length) || length <= deadzone)
        return {};
    const float amount = (std::min(length, 1.f) - deadzone) / (1.f - deadzone);
    float scale = amount / length;
    if (curve == StickCurve::Quadratic) scale *= amount;
    if (curve == StickCurve::Cubic) scale *= amount * amount;
    return {v.x * scale, v.y * scale};
}

AnalogRest analogRest(const Pad& pad, const StickSettings& s, const TriggerSettings& triggers) {
    const float left = s.swapSticks ? s.lookDeadzone : s.moveDeadzone;
    const float right = s.swapSticks ? s.moveDeadzone : s.lookDeadzone;
    return {std::hypot(pad.left.x, pad.left.y) <= left,
            std::hypot(pad.right.x, pad.right.y) <= right,
            triggers.left.released(pad.lt), triggers.right.released(pad.rt)};
}

bool sticksCentered(const Pad& pad, const StickSettings& s) {
    return analogRest(pad, s, {}).centered();
}

StickOutput mapSticks(const Pad& pad, const StickSettings& s) {
    const Vec move = radial(s.swapSticks ? pad.right : pad.left, s.moveDeadzone, s.moveCurve);
    const Vec look = radial(s.swapSticks ? pad.left : pad.right, s.lookDeadzone, s.lookCurve);
    return {move, {look.x * s.yawPerSecond, look.y * s.pitchPerSecond * (s.invertStickY ? -1 : 1)}};
}

Mapper::Mapper(Profile profile) : profile_(profile) {
    const auto valid = [](float n, float limit) { return n >= 0 && n <= limit; };
    if (!profile.triggers.left.valid() || !profile.triggers.right.valid() ||
        index(profile.moveCurve) > index(StickCurve::Cubic) ||
        index(profile.lookCurve) > index(StickCurve::Cubic) ||
        !valid(profile.moveDeadzone, .95f) || !valid(profile.lookDeadzone, .95f) ||
        !valid(profile.yawPerSecond, 1080) || !valid(profile.pitchPerSecond, 1080) ||
        !valid(profile.mouseDegreesPerCount, 10) ||
        !valid(profile.mousePitchDegreesPerCount.value_or(profile.mouseDegreesPerCount), 10))
        throw std::invalid_argument("Input tuning outside supported range");
    for (auto action : profile.bindings)
        if (index(action) >= index(Action::Count))
            throw std::invalid_argument("Unknown action");
}

void Mapper::reset() {
    held_.reset();
    physical_.reset();
    pending_.reset();
    armed_ = neutral_ = lt_ = rt_ = false;
}

void Mapper::transition(Control control, bool down) {
    const auto key = index(control);
    if (physical_[key] == down) return;
    physical_.set(key, down);
    const auto action = profile_.bindings[key];
    if (action == Action::None) return;
    const auto bit = index(action);
    if (down) {
        if (!held_[bit]) pending_.set(bit);
        held_.set(bit);
        return;
    }
    // An action can fire again only after its last alias goes up.
    for (std::size_t i = 0; i < physical_.size(); ++i)
        if (physical_[i] && profile_.bindings[i] == action) return;
    held_.reset(bit);
}

void Mapper::noteButton(Control button, bool down) {
    if (armed_ && index(button) < index(Control::LT)) transition(button, down);
}

void Mapper::noteDesktopButton(Control button, bool down) {
    if (armed_ && button >= Control::W && button < Control::Count) transition(button, down);
}

void Mapper::noteTrigger(Control trigger, float travel) {
    if (!armed_ || !(travel >= 0 && travel <= 1) ||
        (trigger != Control::LT && trigger != Control::RT)) return;
    const bool left = trigger == Control::LT;
    auto& held = left ? lt_ : rt_;
    const auto& thresholds = left ? profile_.triggers.left : profile_.triggers.right;
    held = thresholds.down(travel, held);
    transition(trigger, held);
}

Frame Mapper::update(const Sample& s, float seconds) {
    Frame out;
    const bool connectionChanged = wasConnected_ != s.pad.connected;
    out.requestPause = wasFocused_ && (!s.focused || (connectionChanged && wasConnected_));
    wasFocused_ = s.focused;
    wasConnected_ = s.pad.connected;
    if (!s.focused || connectionChanged) reset();
    if (!s.focused) return out;

    const Pad pad = s.pad.connected ? s.pad : Pad{};
    const auto sticks = mapSticks(pad, profile_);
    // Each input owns its own positions. A stray high bit in a controller
    // snapshot must never become a desktop action, or vice versa.
    Buttons buttons = s.desktop;
    for (std::size_t i = 0; i < index(Control::LT); ++i) buttons[i] = pad.buttons[i];
    // Separate press and release points prevent chatter near threshold.
    lt_ = profile_.triggers.left.down(pad.lt, lt_);
    rt_ = profile_.triggers.right.down(pad.rt, rt_);
    buttons.set(index(Control::LT), lt_);
    buttons.set(index(Control::RT), rt_);

    neutral_ = buttons.none() && analogRest(pad, profile_, profile_.triggers).atRest();
    if (!armed_) {
        armed_ = neutral_;
        return out; // discard stale mouse deltas as well as held controls
    }

    for (std::size_t i = 0; i < buttons.size(); ++i) {
        const auto action = profile_.bindings[i];
        if (action == Action::None) continue;
        if (buttons[i]) out.held.set(index(action));
    }
    // Reconcile missing events as a single snapshot. Do not manufacture
    // an up/down interval when two aliases simply trade places in a poll.
    out.pressed = pending_ | (out.held & ~held_);
    pending_.reset();
    physical_ = buttons;
    held_ = out.held;
    if (out.pressed[index(Action::Pause)] || out.pressed[index(Action::Settings)]) {
        reset();
        return Frame::pauseShortcut(out.pressed[index(Action::Settings)]);
    }

    const auto down = [&](Action a) { return out.held[index(a)] ? 1.f : 0.f; };
    const Vec digital{down(Action::Right) - down(Action::Left),
                      down(Action::Forward) - down(Action::Backward)};
    out.movement = digital.x || digital.y ? radial(digital, 0) : sticks.movement;

    const float dt = std::isfinite(seconds) ? std::clamp(seconds, 0.f, .05f) : 0.f;
    const float yaw = (down(Action::LookRight) - down(Action::LookLeft)) * profile_.yawPerSecond;
    const float pitch = (down(Action::LookUp) - down(Action::LookDown)) * profile_.pitchPerSecond;
    const float mouseX = profile_.mouseDegreesPerCount;
    const float mouseY = profile_.mousePitchDegreesPerCount.value_or(mouseX);
    out.lookDegrees = {
        (sticks.lookPerSecond.x + yaw) * dt + s.mouse.x * mouseX,
        (sticks.lookPerSecond.y + pitch) * dt + s.mouse.y * mouseY * (profile_.invertMouseY ? -1 : 1)
    };
    return out;
}

static Profile menuProfile(StickSettings sticks) {
    sticks.moveCurve = sticks.lookCurve = StickCurve::Linear;
    Profile p(sticks);
    p.bindings.fill(Action::None);
    auto pair = [&](Control pad, Control key, Action action) {
        p.bindings[index(pad)] = p.bindings[index(key)] = action;
    };
    pair(Control::South, Control::Enter, Action::Confirm);
    pair(Control::East, Control::Esc, Action::Cancel);
    pair(Control::Up, Control::ArrowUp, Action::Forward);
    pair(Control::Down, Control::ArrowDown, Action::Backward);
    pair(Control::Left, Control::ArrowLeft, Action::Left);
    pair(Control::Right, Control::ArrowRight, Action::Right);
    return p;
}

Menu::Menu(StickSettings sticks) : mapper_(menuProfile(sticks)) {}

void Menu::reset() {
    mapper_.reset();
    direction_ = MenuEvent::None;
    stickHeld_ = false;
    repeated_ = false;
    repeatIn_ = 0;
}

static MenuEvent stickDirection(Vec v, MenuEvent previous) {
    // After entering a direction at half travel, tolerate small changes
    // near the threshold and the diagonals. A reversal is immediate.
    float along = 0;
    switch (previous) {
    case MenuEvent::Up: along = v.y; break;
    case MenuEvent::Down: along = -v.y; break;
    case MenuEvent::Left: along = -v.x; break;
    case MenuEvent::Right: along = v.x; break;
    default: break;
    }
    const float x = std::abs(v.x), y = std::abs(v.y);
    if (along >= .4f && std::max(x, y) < along + .1f) return previous;
    if (y >= x && y >= .5f) return v.y > 0 ? MenuEvent::Up : MenuEvent::Down;
    if (x >= .5f) return v.x > 0 ? MenuEvent::Right : MenuEvent::Left;
    return MenuEvent::None;
}

MenuEvent Menu::update(const Sample& sample, float seconds) {
    repeated_ = false;
    const auto frame = mapper_.update(sample, seconds);
    if (frame.pressed[index(Action::Cancel)] || frame.pressed[index(Action::Confirm)]) {
        reset();
        return frame.pressed[index(Action::Cancel)] ? MenuEvent::Cancel : MenuEvent::Confirm;
    }

    // Use digital navigation even when opposing directions cancel. A
    // deflected stick must not take over until the D-pad or arrows release.
    const bool up = frame.held[index(Action::Forward)], down = frame.held[index(Action::Backward)];
    const bool left = frame.held[index(Action::Left)], right = frame.held[index(Action::Right)];
    const bool digital = up || down || left || right;
    MenuEvent next = MenuEvent::None;
    if (!digital) next = stickDirection(frame.movement, stickHeld_ ? direction_ : MenuEvent::None);
    else if (up != down) next = up ? MenuEvent::Up : MenuEvent::Down;
    else if (left != right) next = left ? MenuEvent::Left : MenuEvent::Right;
    stickHeld_ = !digital && next != MenuEvent::None;

    if (next != direction_) {
        direction_ = next;
        repeatIn_ = .35;
        return next;
    }
    if (next == MenuEvent::None || !std::isfinite(seconds) || seconds <= 0)
        return MenuEvent::None;
    // Carry ordinary frame overshoot to the next deadline. After a stall
    // emit just one step and start a fresh interval without catching up.
    constexpr double interval = .10;
    constexpr double tolerance = 1e-6; // float frame times at an exact deadline
    repeatIn_ -= seconds;
    if (repeatIn_ > tolerance) return MenuEvent::None;
    repeatIn_ = seconds > interval + tolerance ? interval : repeatIn_ + interval;
    repeated_ = true;
    return next;
}

} // namespace pp::input
