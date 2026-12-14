#include "controller.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace pp::input;

namespace {
constexpr Device device{Backend::XInput, 2};
constexpr float dt = 1.f / 60;
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; \
    std::cerr << "Line " << __LINE__ << ": " #expr "\n"; } } while (false)

Pad centered() {
    Pad pad;
    pad.connected = true;
    return pad;
}

void remapEveryRoute() {
    unsigned accepted = 0, refused = 0;
    for (std::size_t position = 0; position < routeCount; ++position) {
        for (std::size_t id = 0; id <= index(Action::Count); ++id) {
            const auto action = static_cast<Action>(id);
            const bool direct = position < 11;
            const bool valid = action == Action::None || (direct ?
                (action >= Action::Walk && action <= Action::Secondary) ||
                 action == Action::Help || (action >= Action::LegacyR && action <= Action::LegacyB)
                : action >= Action::Slot1 && action <= Action::LegacyN);
            ControllerSession s(device);
            auto config = s.profile();
            config.bindings[position] = action;
            auto pad = centered();
            const auto tick = [&] { return s.update(device, pad, dt).gameplay; };
            tick();
            pad.buttons.set(index(Control::Back));
            tick();
            pad.buttons.reset();
            try {
                s.setProfile(config);
            } catch (const std::invalid_argument&) {
                CHECK(!valid && !s.paused());
                CHECK(s.profile().bindings[position] == routes[position].initial);
                CHECK(tick().pressed[index(Action::Mission)]); // transaction preserved
                ++refused;
                continue;
            }
            CHECK(valid && s.paused() && !s.resume());
            CHECK(tick().pressed.none() && s.resume());
            CHECK(tick().pressed.none());
            Actions expected;
            if (action != Action::None) expected.set(id);
            if (direct) {
                const auto control = routes[position].control;
                if (index(control) < index(Control::LT)) {
                    s.noteButtonPress(device, control);
                    s.noteButtonPress(device, control);
                    const auto pulse = tick();
                    CHECK(pulse.pressed == expected && pulse.held.none() && tick().pressed.none());
                    s.noteButtonPress(device, control); // coincident with the snapshot below
                }
                if (control == Control::LT) pad.lt = 1;
                else if (control == Control::RT) pad.rt = 1;
                else pad.buttons.set(index(control));
                const auto first = tick(), repeat = tick();
                CHECK(first.pressed == expected && first.held == expected);
                CHECK(repeat.pressed.none() && repeat.held == expected);
            } else {
                const bool slots = position < firstExtra;
                const auto sector = position - (slots ? firstSlot : firstExtra);
                const auto angle = 6.28318530718f * static_cast<float>(sector) / (slots ? 10 : 5);
                pad.buttons.set(index(slots ? Control::LB : Control::RB));
                pad.right = {std::sin(angle), std::cos(angle)};
                CHECK(s.update(device, pad, dt).highlight == sector + 1);
                pad.buttons.reset();
                const auto release = tick();
                CHECK(release.pressed == expected && release.held.none() && tick().pressed.none());
            }
            pad = centered();
            tick();
            pad.buttons.set(index(Control::Back)).set(index(Control::Start));
            const auto pause = tick();
            CHECK(pause.requestPause && pause.pressed.count() == 1 && pause.pressed[index(Action::Pause)]);
            pad = centered();
            tick();
            pad.buttons.set(index(Control::South));
            CHECK(s.update(device, pad, dt).menu == MenuEvent::Confirm);
            ++accepted;
        }
    }
    CHECK(accepted == 11 * 12 + 15 * 16);
    std::cout << accepted << " valid bindings, " << refused << " refused\n";
}

void thresholdRanges() {
    ControllerSession s(device);
    for (int release = 0; release <= 105; release += 5) {
        for (int press = 0; press <= 105; press += 5) {
            const bool valid = release > 0 && release < press && press <= 100;
            auto draft = s.profile();
            draft.triggers.left = {release, press};
            try {
                s.setProfile(draft);
                CHECK(valid);
            } catch (const std::invalid_argument&) {
                CHECK(!valid);
            }
        }
    }
    auto bad = s.profile();
    bad.triggers.right = {41, 45};
    try { s.setProfile(bad); CHECK(false); } catch (const std::invalid_argument&) {}
    CHECK(s.profile().triggers.right.release == 40);
}

void sharedAction() {
    ControllerSession s(device);
    auto config = s.profile();
    config.bindings[0] = config.bindings[4] = Action::Primary;
    CHECK(config.sources(Action::Primary).count() == 3);
    s.setProfile(config);
    auto tuning = s.sticks();
    tuning.swapSticks = true;
    s.setSticks(tuning);
    CHECK(s.profile().bindings == config.bindings && s.profile().physical(4) == Control::R3);
    auto pad = centered();
    const auto tick = [&] { return s.update(device, pad, dt).gameplay; };
    tick();
    CHECK(s.resume());
    tick();
    s.noteButtonPress(device, Control::R3);
    s.noteButtonPress(device, Control::South);
    const auto shared = tick();
    CHECK(shared.pressed.count() == 1 && shared.pressed[index(Action::Primary)] && shared.held.none());
    pad.buttons.set(index(Control::R3));
    CHECK(tick().pressed[index(Action::Primary)]);
    pad.rt = 1;
    pad.buttons.set(index(Control::South));
    CHECK(tick().pressed.none());
    pad.buttons.reset();
    s.noteButtonPress(device, Control::R3);
    const auto held = tick();
    CHECK(held.pressed.none() && held.held[index(Action::Primary)]);
    pad.rt = 0;
    CHECK(tick().held.none());
    pad.buttons.set(index(Control::South));
    CHECK(tick().pressed[index(Action::Primary)]);
}
} // namespace

int main() {
    remapEveryRoute();
    thresholdRanges();
    sharedAction();
    return failures ? 1 : 0;
}
