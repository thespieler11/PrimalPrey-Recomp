#include "controller.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace pp::input;

namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; \
    std::cerr << "Line " << __LINE__ << ": " #expr "\n"; } } while (false)

constexpr Device slot{Backend::XInput, 1}, instance{Backend::SDL3, 1};
constexpr float dt = 1.f / 60;
Pad neutral() {
    Pad p;
    p.connected = true;
    return p;
}
Pad press(Control button) {
    auto p = neutral();
    p.buttons.set(index(button));
    return p;
}
bool quiet(const ControllerFrame& out) {
    const auto& g = out.gameplay;
    return g.held.none() && g.pressed.none() && !g.movement.x && !g.movement.y &&
        !g.lookDegrees.x && !g.lookDegrees.y && !g.requestPause &&
        out.menu == MenuEvent::None && out.wheel == Wheel::None && !out.highlight;
}

void direct() {
    const struct { Control key; Action action; } cases[] = {
        {Control::West, Action::LegacyR}, {Control::South, Action::LegacyQ},
        {Control::R3, Action::LegacyF}, {Control::North, Action::LegacyE},
        {Control::Left, Action::LegacyM}, {Control::Right, Action::LegacyB},
        {Control::Up, Action::Help}, {Control::L3, Action::Walk}, {Control::East, Action::Crouch}
    };
    ControllerSession session(slot);
    for (auto binding : cases) {
        CHECK(quiet(session.update(slot, neutral(), dt)));
        const auto p = press(binding.key);
        const auto first = session.update(slot, p, dt).gameplay;
        CHECK(first.pressed.count() == 1 && first.pressed[index(binding.action)]);
        const auto again = session.update(slot, p, dt).gameplay;
        CHECK(again.pressed.none() && again.held == first.pressed);
    }
    auto p = neutral();
    for (auto i = index(Control::LT); i < p.buttons.size(); ++i) p.buttons.set(i);
    CHECK(quiet(session.update(slot, p, dt)));
    p.rt = p.lt = 1;
    p.left.x = p.right.y = 1;
    const auto f = session.update(slot, p, dt).gameplay;
    CHECK(f.pressed.count() == 2 && f.pressed[index(Action::Primary)] &&
          f.pressed[index(Action::Secondary)] && f.movement.x == 1 && f.lookDegrees.y > 0);
}

void selectStart() {
    const auto back = press(Control::Back), start = press(Control::Start);
    auto pair = back;
    pair.buttons |= start.buttons;
    for (auto first : {back, start, pair}) {
        for (auto last : {back, start, pair, neutral()}) {
            ControllerSession s(slot);
            s.update(slot, neutral(), dt);
            unsigned pauses = 0;
            for (auto p : {first, first, pair, pair, last, neutral()}) {
                const auto out = s.update(slot, p, dt);
                if (out.gameplay.requestPause) {
                    ++pauses;
                    CHECK(out.gameplay.pressed.count() == 1 &&
                          out.gameplay.pressed[index(Action::Pause)]);
                } else CHECK(quiet(out));
            }
            CHECK(pauses == 1 && s.paused());
            CHECK(s.resume() && !s.paused());
        }
    }
    ControllerSession s(slot);
    CHECK(quiet(s.update(slot, back, dt))); // held at attach
    CHECK(quiet(s.update(slot, neutral(), dt)));
    CHECK(quiet(s.update(slot, back, dt)));
    CHECK(quiet(s.update(slot, back, dt)));
    const auto release = s.update(slot, neutral(), dt).gameplay;
    CHECK(release.pressed.count() == 1 && release.pressed[index(Action::Mission)]);
    CHECK(quiet(s.update(slot, neutral(), dt)));
    s.update(slot, back, dt);
    CHECK(s.update(slot, start, dt).gameplay.pressed.count() == 1); // same-tick handoff
    CHECK(s.paused());
}

void betweenPolls() {
    for (auto first : {Control::Back, Control::Start}) {
        for (unsigned snapshot = 0; snapshot < 4; ++snapshot) {
            ControllerSession s(instance);
            s.noteButtonPress(instance, first); // ignored before arming
            CHECK(quiet(s.update(instance, neutral(), dt)));
            s.noteButtonPress(slot, first);
            s.noteButtonPress(instance, Control::Mouse1);
            CHECK(quiet(s.update(instance, neutral(), dt)));
            s.noteButtonPress(instance, first);
            s.noteButtonPress(instance, first == Control::Back ? Control::Start : Control::Back);
            s.noteButtonPress(instance, first); // duplicate down
            CHECK(quiet(s.update(slot, neutral(), dt))); // cannot consume
            auto pad = neutral();
            pad.buttons.set(index(Control::Start), (snapshot & 1) != 0);
            pad.buttons.set(index(Control::Back), (snapshot & 2) != 0);
            const auto f = s.update(instance, pad, dt).gameplay;
            CHECK(s.paused() && f.requestPause && f.pressed.count() == 1 && f.pressed[index(Action::Pause)]);
            s.noteButtonPress(instance, first);
            CHECK(quiet(s.update(instance, neutral(), dt)) && s.resume());
            CHECK(quiet(s.update(instance, neutral(), dt)));
            CHECK(quiet(s.update(instance, neutral(), dt)));
        }
    }
    ControllerSession s(instance);
    s.update(instance, neutral(), dt);
    s.noteButtonPress(instance, Control::Back);
    CHECK(quiet(s.update(instance, press(Control::Back), dt)));
    CHECK(s.update(instance, neutral(), dt).gameplay.pressed[index(Action::Mission)]);
    CHECK(quiet(s.update(instance, neutral(), dt)));
    s.noteButtonPress(instance, Control::Back);
    s.noteButtonPress(instance, Control::Start);
    s.noteButtonPress(instance, Control::West);
    s.setActive(false);
    s.setActive(true);
    CHECK(quiet(s.update(instance, neutral(), dt)) && s.resume());
    CHECK(quiet(s.update(instance, neutral(), dt)));
    CHECK(quiet(s.update(instance, neutral(), dt)));
    auto wheel = press(Control::RB);
    wheel.right.y = 1;
    s.update(instance, wheel, dt);
    s.noteButtonPress(instance, Control::Back);
    wheel.buttons.reset();
    CHECK(s.update(instance, wheel, dt).gameplay.pressed[index(Action::LegacyC)]);
    s.noteButtonPress(instance, Control::Back);
    CHECK(quiet(s.update(instance, neutral(), dt)));
    CHECK(quiet(s.update(instance, neutral(), dt)));
    s.noteButtonPress(instance, Control::Start);
    CHECK(s.update(instance, {}, dt).gameplay.pressed.none());
    CHECK(!s.selected() && s.paused());
}

void recovery() {
    for (Device d : {Device{Backend::XInput, 4}, Device{Backend::SDL3, 0}}) {
        try { ControllerSession s(d); CHECK(false); } catch (const std::invalid_argument&) {}
    }
    ControllerSession s(slot);
    auto held = press(Control::South);
    held.rt = 1;
    s.update(slot, neutral(), dt);
    CHECK(quiet(s.update(instance, held, dt)));
    CHECK(quiet(s.update({Backend::XInput, 2}, {}, dt)));
    CHECK(!s.paused());
    s.update(slot, press(Control::Back), dt);
    s.setActive(false);
    CHECK(s.paused() && !s.resume());
    CHECK(quiet(s.update(slot, neutral(), dt)));
    CHECK(quiet(s.update(slot, held, dt)) && !s.resume());
    s.setActive(true);
    CHECK(quiet(s.update(slot, held, dt)) && !s.resume());
    CHECK(quiet(s.update(slot, neutral(), dt)) && s.paused());
    CHECK(s.update(slot, held, dt).menu == MenuEvent::Confirm);
    CHECK(!s.resume()); // RT is down again after the earlier neutral poll
    CHECK(quiet(s.update(slot, neutral(), dt)));
    CHECK(s.update(slot, press(Control::South), dt).menu == MenuEvent::Confirm);
    CHECK(s.resume());
    CHECK(quiet(s.update(slot, held, dt)));
    CHECK(quiet(s.update(slot, neutral(), dt)));
    CHECK(s.update(slot, held, dt).gameplay.pressed.count() == 2);
    s.setActive(false);
    s.setActive(true); // interruption entirely between polls
    CHECK(s.paused() && !s.resume());
    s.update(slot, neutral(), dt);
    CHECK(s.resume());
    s.update(slot, neutral(), dt);
    CHECK(s.update(slot, {}, dt).gameplay.requestPause);
    CHECK(s.paused() && !s.accepts(slot) && !s.resume());
    CHECK(quiet(s.update(slot, {}, dt)));
    CHECK(quiet(s.update(slot, neutral(), dt)) && !s.resume());
    s.select(instance);
    CHECK(quiet(s.update(instance, held, dt)) && !s.resume());
    CHECK(quiet(s.update(instance, neutral(), dt)));
    CHECK(s.update(instance, press(Control::East), dt).menu == MenuEvent::Cancel);
    CHECK(s.paused());
    s.update(instance, neutral(), dt);
    CHECK(s.resume());
    s.update(instance, neutral(), dt);
    auto settings = press(Control::Down);
    settings.buttons.set(index(Control::Start));
    const auto f = s.update(instance, settings, dt).gameplay;
    CHECK(s.paused() && f.requestPause && f.pressed.count() == 1 && f.pressed[index(Action::Settings)]);
}

void heldButtonRecovery() {
    unsigned trials = 0, missed = 0;
    for (auto device : {slot, instance}) {
        for (std::size_t bit = 0; bit < index(Control::LT); ++bit) {
            if (bit == index(Control::Start) || bit == index(Control::Down)) continue;
            for (auto key : {Control::Start, Control::Down}) {
                ControllerSession s(device);
                auto held = press(static_cast<Control>(bit));
                held.rt = .6f;
                held.left.x = .4f;
                CHECK(quiet(s.update(device, held, dt)));
                held.buttons.set(index(Control::Back));
                CHECK(quiet(s.update(device, held, dt)));
                if (device.backend == Backend::SDL3) {
                    s.noteButtonPress(slot, key); // unrelated device
                    CHECK(quiet(s.update(device, held, dt)));
                    s.noteButtonPress(device, key);
                    s.noteButtonRelease(device, key);
                } else held.buttons.set(index(key));
                const auto out = s.update(device, held, dt);
                const auto& f = out.gameplay;
                ++trials;
                if (!s.paused() || !f.requestPause || f.pressed.count() != 1 ||
                    !f.pressed[index(key == Control::Start ? Action::Pause : Action::Settings)] ||
                    f.held != f.pressed || f.movement.x || f.lookDegrees.x || out.wheel != Wheel::None)
                    ++missed;
                CHECK(quiet(s.update(device, held, dt)));
                CHECK(quiet(s.update(device, neutral(), dt)));
            }
        }
    }
    std::cout << "Held-button recovery: " << trials << " trials, " << missed << " missed shortcuts\n";
    CHECK(trials == 48 && !missed);
    for (auto stale : {Control::Start, Control::Down}) {
        ControllerSession s(slot);
        auto p = press(stale);
        CHECK(quiet(s.update(slot, p, dt)) && quiet(s.update(slot, p, dt)));
        // A stale Settings must not upgrade a fresh Pause or vice versa.
        p.buttons.set(index(Control::Down)).set(index(Control::Start));
        const auto f = s.update(slot, p, dt).gameplay;
        CHECK(f.requestPause && f.pressed.count() == 1 &&
              f.pressed[index(stale == Control::Down ? Action::Pause : Action::Settings)]);
        CHECK(quiet(s.update(slot, neutral(), dt)) && s.resume());
        CHECK(quiet(s.update(slot, p, dt)) && !s.paused()); // fresh gate on every Resume
        p.buttons.reset(index(Control::Down)).reset(index(Control::Start)).set(index(Control::South));
        CHECK(quiet(s.update(slot, p, dt)));
        p.buttons.set(index(Control::Down)).set(index(Control::Start));
        const auto both = s.update(slot, p, dt).gameplay;
        CHECK(both.requestPause && both.pressed.count() == 1 && both.pressed[index(Action::Settings)]);
    }
}

void driftRecovery() {
    for (bool trigger : {false, true}) {
        ControllerSession s(instance);
        auto p = neutral();
        if (trigger) p.rt = .48f;
        else p.left.x = .3f;
        // A stale down before the first digital release cannot pause.
        s.noteButtonPress(instance, Control::Start);
        CHECK(quiet(s.update(instance, p, dt)) && !s.paused());
        s.noteButtonPress(instance, Control::Back);
        CHECK(quiet(s.update(instance, p, dt)));
        s.noteButtonPress(instance, Control::Back);
        s.noteButtonPress(instance, Control::Start);
        const auto f = s.update(instance, p, dt).gameplay;
        CHECK(s.paused() && f.requestPause && f.pressed.count() == 1 && f.pressed[index(Action::Pause)]);
        CHECK(quiet(s.update(instance, p, dt)) && !s.resume());
        CHECK(quiet(s.update(instance, neutral(), dt)) && s.resume());
        CHECK(quiet(s.update(instance, neutral(), dt)));
    }
    {
        ControllerSession s(instance);
        auto p = neutral();
        p.rt = .48f;
        s.update(instance, p, dt);
        s.noteButtonPress(instance, Control::West);
        CHECK(quiet(s.update(instance, p, dt)));
        s.noteButtonPress(instance, Control::Down);
        const auto f = s.update(instance, p, dt).gameplay;
        CHECK(s.paused() && f.requestPause && f.pressed.count() == 1 && f.pressed[index(Action::Settings)]);
    }
    for (auto key : {Control::Down, Control::Start}) {
        ControllerSession s(slot);
        auto p = press(key);
        p.left.x = .31f;
        p.right.y = -.25f;
        CHECK(quiet(s.update(slot, p, dt))); // held at startup
        p.buttons.reset();
        CHECK(quiet(s.update(slot, p, dt)));
        p.buttons.set(index(Control::Back));
        CHECK(quiet(s.update(slot, p, dt)));
        p.buttons.set(index(key));
        const auto f = s.update(slot, p, dt).gameplay;
        CHECK(s.paused() && f.requestPause && f.pressed.count() == 1 &&
              f.pressed[index(key == Control::Start ? Action::Pause : Action::Settings)]);
        CHECK(quiet(s.update(slot, p, dt)));
        p.buttons.reset();
        p.left.x = 1;
        CHECK(quiet(s.update(slot, p, dt)) && !s.resume());
        CHECK(quiet(s.update(slot, p, dt))); // do not navigate from drift
        p.buttons.set(index(Control::Down));
        CHECK(s.update(slot, p, dt).menu == MenuEvent::Down);
        p.buttons.reset();
        CHECK(quiet(s.update(slot, p, dt)));
        p.buttons.set(index(Control::South));
        CHECK(s.update(slot, p, dt).menu == MenuEvent::Confirm && !s.resume());
        s.setActive(false);
        s.setActive(true);
        CHECK(quiet(s.update(slot, p, dt)) && !s.resume());
        p.buttons.reset();
        p.left.x = .31f;
        auto tuning = s.sticks();
        tuning.moveDeadzone = tuning.lookDeadzone = .35f;
        s.setSticks(tuning);
        CHECK(!s.resume());
        CHECK(quiet(s.update(slot, p, dt)) && s.resume());
        CHECK(quiet(s.update(slot, p, dt)));
        p.buttons.set(index(Control::South));
        CHECK(s.update(slot, p, dt).gameplay.pressed[index(Action::LegacyQ)]);
    }
}

void resumeConflicts() {
    for (bool swap : {false, true}) {
        for (auto axis : {StickAxis::LeftX, StickAxis::RightY}) {
            ControllerProfile config;
            config.sticks.swapSticks = swap;
            ControllerSession s(instance);
            s.setProfile(config);
            s.update(instance, neutral(), dt);
            s.noteStick(slot, axis, 1.f);
            s.noteStick(instance, axis, .18f); // between the two deadzones
            s.noteStick(instance, axis, 0.f);
            s.update(instance, press(Control::South), dt);
            CHECK(s.resume() == ((axis == StickAxis::LeftX) != swap));
        }
    }
    for (std::size_t i = 1; i < index(Control::LT); ++i) {
        ControllerSession s(instance);
        s.setProfile(ControllerProfile{});
        s.update(instance, neutral(), dt);
        const auto button = static_cast<Control>(i);
        s.noteButtonPress(instance, button);
        s.noteButtonRelease(instance, button);
        s.update(instance, press(Control::South), dt);
        CHECK(!s.resume());
    }
    for (auto key : {Control::LT, Control::RT}) {
        ControllerProfile config;
        config.triggers.left = {20, 40};
        config.triggers.right = {65, 90};
        const float threshold = key == Control::LT ? .20f : .65f;
        for (bool active : {false, true}) {
            ControllerSession s(instance);
            s.setProfile(config);
            s.update(instance, neutral(), dt);
            s.noteTrigger(slot, key, 1);
            s.noteTrigger(instance, key, active ? threshold : threshold - .01f);
            s.noteTrigger(instance, key, 0);
            s.update(instance, press(Control::South), dt);
            CHECK(s.resume() == !active);
        }
    }
}

void stickSettings() {
    StickSettings settings;
    settings.swapSticks = settings.invertStickY = true;
    settings.moveDeadzone = .35f;
    settings.lookDeadzone = .65f;
    settings.yawPerSecond = 90;
    settings.pitchPerSecond = 60;
    ControllerSession s(slot, settings);
    auto drift = neutral();
    drift.left.y = .6f;
    drift.right.x = .3f;
    CHECK(quiet(s.update(slot, drift, dt)));
    auto p = press(Control::R3);
    p.left.y = p.right.x = 1;
    auto frame = s.update(slot, p, dt).gameplay;
    CHECK(frame.movement.x == 1 && std::abs(frame.lookDegrees.y + 1) < .001f);
    CHECK(frame.pressed[index(Action::Walk)]);
    p = press(Control::L3);
    p.left.x = 1;
    frame = s.update(slot, p, dt).gameplay;
    CHECK(frame.pressed[index(Action::LegacyF)] && std::abs(frame.lookDegrees.x - 1.5f) < .001f);

    p = press(Control::LB);
    p.right.y = 1;
    p.left.y = .6f;
    CHECK(!s.update(slot, p, dt).highlight); // inside the tuned look deadzone
    p.left.y = 1;
    CHECK(s.update(slot, p, dt).highlight == 1); // inversion affects camera only
    p.buttons.reset();
    CHECK(s.update(slot, p, dt).gameplay.pressed[index(Action::Slot1)]);
    CHECK(quiet(s.update(slot, drift, dt)));
    CHECK(s.update(slot, press(Control::Start), dt).gameplay.requestPause);
    CHECK(quiet(s.update(slot, drift, dt))); // menu uses same deadzones
    p = neutral();
    p.left.y = 1;
    CHECK(quiet(s.update(slot, p, dt)));
    p.right.y = 1;
    CHECK(s.update(slot, p, dt).menu == MenuEvent::Up);
    CHECK(quiet(s.update(slot, drift, dt)));
    CHECK(s.resume());

    s.update(slot, drift, dt);
    s.update(slot, press(Control::Back), dt);
    auto invalid = settings;
    invalid.moveDeadzone = 1;
    try { s.setSticks(invalid); CHECK(false); } catch (const std::invalid_argument&) {}
    CHECK(!s.paused() && s.sticks().moveDeadzone == .35f);
    CHECK(s.update(slot, drift, dt).gameplay.pressed[index(Action::Mission)]);
    s.update(slot, press(Control::Back), dt);
    s.setSticks({});
    CHECK(s.paused() && !s.resume() && !s.sticks().swapSticks);
    CHECK(quiet(s.update(slot, drift, dt)) && !s.resume()); // default deadzones
    CHECK(quiet(s.update(slot, neutral(), dt)) && s.resume());
    CHECK(quiet(s.update(slot, neutral(), dt))); // no deferred Mission
    CHECK(s.update(slot, press(Control::L3), dt).gameplay.pressed[index(Action::Walk)]);
    s.setActive(false);
    s.setSticks(settings);
    CHECK(quiet(s.update(slot, drift, dt)) && !s.resume());
    s.setActive(true);
    CHECK(quiet(s.update(slot, drift, dt)) && s.resume());
    s.update(slot, {}, dt);
    s.setSticks({});
    CHECK(!s.selected() && !s.resume());
}

void wheelPause() {
    for (bool cancel : {false, true}) {
        for (bool settings : {false, true}) {
            ControllerSession s(slot);
            auto p = press(Control::LB);
            p.right.y = p.rt = 1;
            s.update(slot, neutral(), dt);
            CHECK(s.update(slot, p, dt).wheel == Wheel::Slots);
            p.buttons.reset();
            p.buttons.set(index(Control::East), cancel);
            const auto edge = s.update(slot, p, dt);
            CHECK(cancel ? quiet(edge) : edge.gameplay.pressed[index(Action::Slot1)]);
            p.buttons.set(index(Control::Back));
            CHECK(quiet(s.update(slot, p, dt)));
            p.buttons.set(index(Control::Start));
            p.buttons.set(index(Control::Down), settings);
            const auto pause = s.update(slot, p, dt).gameplay;
            CHECK(s.paused() && pause.requestPause && pause.pressed.count() == 1 &&
                  pause.pressed[index(settings ? Action::Settings : Action::Pause)] &&
                  pause.held == pause.pressed && !pause.lookDegrees.y);
            CHECK(quiet(s.update(slot, p, dt)));
            CHECK(quiet(s.update(slot, neutral(), dt)) && s.resume());
            CHECK(quiet(s.update(slot, p, dt))); // held on resume still suppressed
            CHECK(quiet(s.update(slot, neutral(), dt)));
            CHECK(s.update(slot, press(Control::South), dt).gameplay.pressed[index(Action::LegacyQ)]);
        }
    }
}

void wheelReset() {
    // 17 and 19 degrees straddle the first slot boundary. Once the preview
    // clears, 19 must start on slot two without inheriting the old margin.
    const auto point = [](float degrees, float radius = 1.f) {
        auto pad = press(Control::LB);
        const float angle = degrees * (6.28318530718f / 360);
        pad.right = {radius * std::sin(angle), radius * std::cos(angle)};
        return pad;
    };
    for (bool highDeadzone : {false, true}) {
        StickSettings sticks;
        if (highDeadzone) sticks.lookDeadzone = .75f;
        ControllerSession s(slot, sticks);
        const auto tick = [&](Pad pad) { return s.update(slot, pad, dt); };
        CHECK(quiet(tick(neutral())));
        CHECK(tick(point(17)).highlight == 1);
        auto inside = point(19, highDeadzone ? .70f : .54f);
        CHECK(!tick(inside).highlight);
        CHECK(tick(point(19)).highlight == 2);
        inside.buttons.reset();
        CHECK(quiet(tick(inside)));
        CHECK(quiet(tick(neutral())));
        CHECK(tick(point(17)).highlight == 1);
        auto released = point(23); // a deliberate turn on release still counts
        released.buttons.reset();
        CHECK(tick(released).gameplay.pressed[index(Action::Slot2)]);
        CHECK(quiet(tick(neutral())));
        CHECK(tick(point(19)).highlight == 2);
        auto cancel = point(19);
        cancel.buttons.set(index(Control::East));
        CHECK(quiet(tick(cancel)));
        CHECK(quiet(tick(neutral())));
        CHECK(tick(point(17)).highlight == 1);
        auto pair = point(19);
        pair.buttons.set(index(Control::Back)).set(index(Control::Start));
        const auto pause = tick(pair);
        CHECK(pause.gameplay.requestPause && pause.gameplay.pressed.count() == 1 &&
              pause.gameplay.pressed[index(Action::Pause)] && !pause.highlight && pause.wheel == Wheel::None);
        CHECK(quiet(tick(pair)));
        CHECK(quiet(tick(neutral())) && s.resume());
        CHECK(quiet(tick(neutral())));
        CHECK(tick(point(19)).highlight == 2);
    }
}

void wheels() {
    constexpr Action routes[] = {
        Action::Slot1, Action::Slot2, Action::Slot3, Action::Slot4, Action::Slot5,
        Action::Slot6, Action::Slot7, Action::Slot8, Action::Slot9, Action::Slot10,
        Action::LegacyC, Action::LegacyX, Action::LegacyI, Action::LegacyT, Action::LegacyN
    };
    ControllerSession s(instance);
    for (unsigned i = 0; i < 15; ++i) {
        const bool lb = i < 10;
        auto p = press(lb ? Control::LB : Control::RB);
        const float angle = 6.28318530718f * (i % 10) / (lb ? 10 : 5);
        p.right = {std::sin(angle), std::cos(angle)};
        p.rt = p.left.x = 1;
        s.update(instance, neutral(), dt);
        for (int hold = 0; hold < 3; ++hold) {
            const auto out = s.update(instance, p, dt);
            CHECK(out.wheel == (lb ? Wheel::Slots : Wheel::Extras) && out.highlight == 1 + i % 10);
            CHECK(out.gameplay.held.none() && out.gameplay.pressed.none());
            CHECK(!out.gameplay.movement.x && !out.gameplay.lookDegrees.x && !out.gameplay.lookDegrees.y);
        }
        p.buttons.reset();
        const auto f = s.update(instance, p, dt).gameplay;
        CHECK(f.pressed.count() == 1 && f.pressed[index(routes[i])] && f.held.none());
        CHECK(quiet(s.update(instance, p, dt))); // stick and RT still held
    }
    for (auto cancel : {Control::East, Control::RB, Control::LB}) {
        auto p = press(Control::LB);
        p.right.y = 1;
        s.update(instance, neutral(), dt);
        s.update(instance, p, dt);
        if (cancel == Control::LB) {
            p.right.y = .54f;
            CHECK(!s.update(instance, p, dt).highlight);
            p.buttons.reset();
        } else p.buttons.set(index(cancel));
        CHECK(quiet(s.update(instance, p, dt)));
        CHECK(quiet(s.update(instance, neutral(), dt)));
    }
    s.update(instance, press(Control::LB), dt);
    CHECK(quiet(s.update(instance, neutral(), dt)));
    auto p = press(Control::RB);
    p.right.x = 1;
    CHECK(s.update(instance, p, dt).highlight == 2);
    p.buttons.set(index(Control::Start));
    CHECK(s.update(instance, p, dt).gameplay.requestPause);
    CHECK(quiet(s.update(instance, neutral(), dt)) && s.resume());
    CHECK(quiet(s.update(instance, neutral(), dt)));
}
} // namespace

int main() {
    direct();
    selectStart();
    betweenPolls();
    recovery();
    wheels();
    wheelReset();
    wheelPause();
    driftRecovery();
    heldButtonRecovery();
    resumeConflicts();
    stickSettings();
    std::cout << "Controller session failures: " << failures << '\n';
    return failures ? 1 : 0;
}
