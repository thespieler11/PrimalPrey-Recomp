#include "controller.hpp"
#include "controller_prompts.hpp"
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
            const auto hints = gameplayPrompts(s.profile(), action);
            const bool unchanged = routes[position].initial == action;
            CHECK(hints.size() == (action == Action::None ? 0u : unchanged ? 1u : 2u));
            CHECK(gameplayPrompts(s.profile(), routes[position].initial).empty() == !unchanged);
            unsigned matches = 0;
            if (direct) {
                const auto control = routes[position].control;
                for (const auto& hint : hints) {
                    CHECK(hint.stick == PromptStick::None);
                    if (hint.button == control) ++matches;
                }
                if (index(control) < index(Control::LT)) {
                    s.noteButtonPress(device, control);
                    s.noteButtonPress(device, control);
                    const auto pulse = tick();
                    CHECK(pulse.pressed == expected && pulse.held.none() && tick().pressed.none());
                    s.noteButtonPress(device, control); // coincident with the snapshot below
                } else {
                    s.noteTrigger(device, control, 1);
                    s.noteTrigger(device, control, 0);
                    const auto pulse = tick();
                    CHECK(pulse.pressed == expected && pulse.held.none() && tick().pressed.none());
                    s.noteTrigger(device, control, 1);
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
                for (const auto& hint : hints) {
                    CHECK(hint.gesture == PromptGesture::WheelRelease && hint.stick == PromptStick::Right);
                    if (hint.button == (slots ? Control::LB : Control::RB) &&
                        hint.sector == sector + 1 && hint.sectors == (slots ? 10u : 5u)) ++matches;
                }
                const auto angle = 6.28318530718f * static_cast<float>(sector) / (slots ? 10 : 5);
                pad.buttons.set(index(slots ? Control::LB : Control::RB));
                pad.right = {std::sin(angle), std::cos(angle)};
                CHECK(s.update(device, pad, dt).highlight == sector + 1);
                pad.buttons.reset();
                const auto release = tick();
                CHECK(release.pressed == expected && release.held.none() && tick().pressed.none());
            }
            CHECK(matches == expected.count());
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
    std::cout << "Prompts checked against " << accepted << " individual binding choices\n";
}

void promptCoverage() {
    ControllerProfile p;
    const auto prompts = [&](Action action) { return gameplayPrompts(p, action); };
    for (auto action : {Action::None, Action::Confirm, Action::Cancel, Action::Count})
        CHECK(prompts(action).empty());
    CHECK(prompts(Action::Mission).at(0).button == Control::Back &&
          prompts(Action::Mission).at(0).gesture == PromptGesture::Release);
    CHECK(prompts(Action::Pause).at(0).button == Control::Start);
    CHECK(prompts(Action::Settings).at(0).button == Control::Down);
    p.sticks.yawPerSecond = 0;
    CHECK(prompts(Action::LookLeft).empty() && prompts(Action::LookRight).empty());
    CHECK(prompts(Action::LookUp).size() == 1 && prompts(Action::LookDown).size() == 1);
    p.sticks.pitchPerSecond = 0;
    CHECK(prompts(Action::LookUp).empty() && prompts(Action::LookDown).empty());
    p.sticks.swapSticks = true;
    for (std::size_t i = 0; i < routeCount; ++i)
        p.bindings[i] = i < firstSlot ? Action::Walk : Action::Slot1;
    p.validate();
    const auto walk = prompts(Action::Walk), slots = prompts(Action::Slot1);
    CHECK(walk.size() == firstSlot && slots.size() == routeCount - firstSlot);
    for (std::size_t i = 0; i < walk.size(); ++i) {
        CHECK(walk[i].gesture == PromptGesture::Hold && walk[i].button == p.physical(i));
        CHECK(walk[i].stick == PromptStick::None);
    }
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const bool leftWheel = i < 10;
        CHECK(slots[i].gesture == PromptGesture::WheelRelease && slots[i].stick == PromptStick::Left);
        CHECK(slots[i].button == (leftWheel ? Control::LB : Control::RB));
        CHECK(slots[i].sectors == (leftWheel ? 10u : 5u) && slots[i].sector == i % 10 + 1);
    }
    for (const auto& route : routes)
        CHECK(prompts(route.initial).empty() == p.unassignedActions()[index(route.initial)]);
    p.bindings.fill(Action::None);
    for (const auto& route : routes) CHECK(prompts(route.initial).empty());
    CHECK(prompts(Action::None).empty() && prompts(Action::Pause).size() == 1);
    std::cout << "Prompt aliases, zero camera speeds, fixed controls and unbinding passed\n";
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

void triggerEvents() {
    constexpr Device source{Backend::SDL3, 12};
    ControllerSession s(source);
    auto config = s.profile();
    config.triggers = {{15, 30}, {50, 80}};
    s.setProfile(config);
    auto pad = centered();
    const auto tick = [&] { return s.update(source, pad, dt).gameplay; };
    tick();
    CHECK(s.resume());
    s.noteTrigger(source, Control::RT, 1); // still waiting for neutral
    tick();
    s.noteTrigger(device, Control::LT, 1);
    s.noteTrigger(source, Control::Start, 1);
    s.noteTrigger(source, Control::RT, 1.1f);
    s.noteTrigger(source, Control::LT, .299f);
    s.noteTrigger(source, Control::RT, .799f);
    CHECK(tick().pressed.none());
    s.noteTrigger(source, Control::LT, .30f);
    s.noteTrigger(source, Control::RT, .80f);
    pad.lt = .15f;
    pad.rt = .50f;
    const auto both = tick();
    CHECK(both.pressed.count() == 2 && both.held == both.pressed);
    s.noteTrigger(source, Control::LT, .149f);
    CHECK(tick().held.count() == 1);
    s.noteTrigger(source, Control::RT, .499f);
    CHECK(tick().held.none());
    pad = centered();
    s.noteTrigger(source, Control::RT, 1);
    s.setActive(false);
    s.setActive(true);
    tick();
    CHECK(s.resume());
    tick();
    CHECK(tick().pressed.none());
}

void toggles() {
    const auto walk = index(Action::Walk), crouch = index(Action::Crouch);
    for (unsigned mask = 0; mask < 4; ++mask) {
        ControllerSession s(device);
        ControllerProfile draft;
        draft.toggleWalk = (mask & 1) != 0;
        draft.toggleCrouch = (mask & 2) != 0;
        draft.sticks.swapSticks = true;
        draft.bindings[0] = Action::Walk; // shared with R3
        draft.bindings[9] = Action::Crouch; // shared with east
        s.setProfile(draft);
        auto pad = centered();
        const auto tick = [&] { return s.update(device, pad, dt).gameplay; };
        tick();
        CHECK(s.resume());
        tick();
        pad.buttons.set(index(Control::R3)).set(index(Control::East));
        const auto first = tick();
        CHECK(first.pressed[walk] && first.pressed[crouch] && first.held == first.pressed);
        pad.buttons.set(index(Control::South));
        pad.lt = 1;
        CHECK(tick().pressed.none());
        pad.buttons.reset();
        pad.lt = 0;
        const auto released = tick();
        CHECK(released.held[walk] == draft.toggleWalk && released.held[crouch] == draft.toggleCrouch);
        s.noteButtonPress(device, Control::South);
        s.noteTrigger(device, Control::LT, 1);
        s.noteTrigger(device, Control::LT, 0);
        const auto second = tick();
        CHECK(second.pressed[walk] && second.pressed[crouch] && second.held.none());
        CHECK(tick().held.none());
        s.noteButtonPress(device, Control::South);
        s.noteButtonPress(device, Control::East);
        tick();
        pad.buttons.set(index(Control::LB));
        CHECK(tick().held.none());
        pad.buttons.reset();
        s.noteButtonPress(device, Control::East); // cancel wheel, never toggle
        CHECK(tick().pressed.none());
        CHECK(tick().held == released.held);
        pad.buttons.set(index(Control::Back)).set(index(Control::Start));
        const auto pause = tick();
        CHECK(pause.requestPause && pause.held.count() == 1 && pause.held[index(Action::Pause)]);
        pad.buttons.reset();
        tick();
        CHECK(s.resume());
        tick();
        CHECK(tick().held.none());
        for (int reason = 0; reason < 3; ++reason) {
            s.noteButtonPress(device, Control::R3);
            s.noteButtonPress(device, Control::East);
            CHECK(tick().held == released.held);
            if (reason == 0) { s.setActive(false); s.setActive(true); }
            if (reason == 1) { s.invalidate(device); s.select(device); }
            if (reason == 2) s.setProfile(draft);
            tick();
            CHECK(s.resume());
            tick();
            CHECK(tick().held.none());
        }
    }
}

// Starting holds and ending snapshots vary independently. Exhaust every
// four-event sequence on two controls sharing an action, including repeats.
void orderedAliases() {
    constexpr Device pad{Backend::SDL3, 7};
    const auto sample = [](unsigned mask) {
        auto p = centered();
        p.buttons.set(index(Control::West), mask & 1);
        p.rt = (mask & 2) ? 1.f : 0.f;
        return p;
    };
    ControllerProfile profile;
    profile.bindings[2] = Action::Primary;
    for (unsigned initial = 0; initial < 4; ++initial) {
        ControllerSession ready(pad);
        ready.setProfile(profile);
        ready.update(pad, centered(), dt);
        CHECK(ready.resume());
        ready.update(pad, centered(), dt);
        ready.update(pad, sample(initial), dt);
        for (unsigned sequence = 0; sequence < 256; ++sequence) {
            auto s = ready;
            unsigned held = initial;
            bool edge = false;
            for (unsigned shift = 0; shift < 8; shift += 2) {
                const auto event = (sequence >> shift) & 3;
                const bool down = event & 1;
                const unsigned bit = event < 2 ? 1 : 2;
                edge |= !held && down;
                held = down ? held | bit : held & ~bit;
                if (bit == 2) s.noteTrigger(pad, Control::RT, down ? 1.f : 0.f);
                else if (down) s.noteButtonPress(pad, Control::West);
                else s.noteButtonRelease(pad, Control::West);
            }
            for (unsigned final = 0; final < 4; ++final) {
                auto trial = s;
                const auto f = trial.update(pad, sample(final), dt).gameplay;
                CHECK(f.pressed[index(Action::Primary)] == (edge || (!held && final)));
                CHECK(f.held[index(Action::Primary)] == (final != 0));
                CHECK(trial.update(pad, sample(final), dt).gameplay.pressed.none());
            }
        }
    }
    std::cout << "4096 ordered button and trigger alias checks\n";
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
    s.noteTrigger(device, Control::RT, 1);
    s.noteTrigger(device, Control::RT, 0);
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
    promptCoverage();
    thresholdRanges();
    triggerEvents();
    toggles();
    orderedAliases();
    sharedAction();
    return failures ? 1 : 0;
}
