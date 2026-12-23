#include "controller_host.hpp"
#include "controller_prompts.hpp"
#include "xinput_pad.hpp"
#ifdef PREY_INPUT_SDL
#include "diagnostic_sdl.hpp"
#include "sdl_pad.hpp"
#endif
#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace pp::input;
namespace {
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error("Line " + \
    std::to_string(__LINE__) + ": " #expr); } while (false)
constexpr Device slot{Backend::XInput, 2}, other{Backend::XInput, 0};
constexpr float dt = 1.f / 60;
constexpr auto south = Control::South;
Pad sample(Control key = Control::Count) {
    struct {
        std::uint16_t wButtons;
        std::uint8_t bLeftTrigger, bRightTrigger;
        std::int16_t sThumbLX, sThumbLY, sThumbRX, sThumbRY;
    } raw{};
    if (key != Control::Count) raw.wButtons = xinputMasks[index(key)];
    return decodeXInput(raw);
}

void choose(ControllerHost& host, Device pad) {
    CHECK(!host.pick({{pad, sample()}}));
    CHECK(!host.pick({{pad, sample(south)}}));
    const auto picked = host.pick({{pad, sample()}});
    CHECK(picked && picked->id == pad.id && host.paused() && host.menu().page() == Page::Pause);
}

void resume(ControllerHost& host, Device pad) {
    CHECK(!host.update(pad, sample(south), dt) && host.paused()); // held on entry
    CHECK(!host.update(pad, sample(), dt) && host.paused());
    CHECK(!host.update(pad, sample(south), dt) && !host.paused());
    const auto held = host.update(pad, sample(south), dt);
    CHECK(held && held->gameplay.pressed.none() && held->gameplay.held.none());
    CHECK(host.update(pad, sample(), dt));
}

void resumeRequiresRest() {
    ControllerProfile profile;
    profile.sticks.swapSticks = true;
    profile.triggers.left.release = 25;
    for (unsigned i = 0; i < 6; ++i) {
        ControllerHost host(Backend::XInput, {}, profile);
        choose(host, slot);
        CHECK(!host.update(slot, sample(), dt)); // neutral once, then move again
        auto combined = sample(south);
        if (i == 0) combined.rt = .4f;
        if (i == 1) combined.lt = .25f;
        if (i == 2) combined.left.x = .17f;
        if (i == 3) combined.right.y = -.21f;
        if (i == 4) combined.buttons.set(index(Control::West));
        if (i == 5) combined.buttons.set(index(Control::Down));
        CHECK(!host.update(slot, combined, dt) && host.paused());
        CHECK(host.menu().row() == index(PauseRow::Resume));
        CHECK(!host.update(slot, sample(south), dt) && host.paused());
        CHECK(!host.update(slot, sample(), dt) && host.paused());
        auto relaxed = sample(south);
        relaxed.rt = .39f;
        relaxed.lt = .24f;
        relaxed.left.x = .16f;
        relaxed.right.y = .20f;
        CHECK(!host.update(slot, relaxed, dt) && !host.paused());
    }
}

void betweenPollCalibration() {
    constexpr Device pad{Backend::SDL3, 7}, bystander{Backend::SDL3, 8};
    for (bool swap : {false, true}) {
        ControllerProfile profile;
        profile.sticks.swapSticks = swap;
        ControllerHost host(Backend::SDL3, {}, profile);
        choose(host, pad);
        const auto tick = [&](Control key = Control::Count) {
            auto reading = sample(key);
            reading.left.x = .207f;
            reading.rt = .44f;
            CHECK(!host.update(pad, reading, .05f) && host.paused());
        };
        const auto tap = [&](Control key) { tick(key); tick(); };
        tick();
        tap(Control::Down);
        tap(Control::South);
        for (int i = 0; i < 5; ++i) tap(Control::Up);
        tap(Control::South);
        CHECK(host.menu().page() == Page::Test);
        const auto& test = host.menu().analogTest().value();
        tap(Control::West);
        CHECK(test.idle.state == IdleState::Sampling);
        // A brief excursion above a sustained drift cannot borrow its time.
        // The diagonal only crosses .21 when both components are considered.
        host.noteStick(pad, StickAxis::LeftY, .04f);
        host.noteStick(pad, StickAxis::LeftY, 0);
        host.noteTrigger(pad, Control::RT, .451f);
        host.noteTrigger(pad, Control::RT, .44f);
        CHECK(test.idle.elapsed == 0);
        for (int i = 0; i < 40; ++i) tick();
        const auto& idle = test.idle;
        CHECK(idle.state == IdleState::Complete && idle.elapsed == 2);
        std::cout << "Between polls, swap " << swap << ", left peak " << idle.left.peak
                  << ", RT peak " << idle.rt.peak << ", preview " << test.canPreview() << '\n';
        CHECK(idle.left.peak > .21f && idle.rt.peak == .451f);
        CHECK(idle.left.advice == IdleAdvice::Retest && idle.rt.advice == IdleAdvice::Retest);
        CHECK(!test.canPreview() && !host.menu().canUndo());
        tap(Control::North);
        CHECK(!test.previewed && !host.menu().canUndo());
        tap(Control::West);
        host.noteStick(bystander, StickAxis::LeftX, 1);
        host.noteTrigger(bystander, Control::RT, 1);
        for (int i = 0; i < 40; ++i) tick();
        CHECK(test.canPreview() && idle.left.suggestedPercent == 21 && idle.rt.suggestedPercent == 45);
        host.noteStick(pad, StickAxis::RightY, 1);
        host.noteTrigger(pad, Control::LT, 1);
        CHECK(test.canPreview() && idle.right.peak == 0 && idle.lt.peak == 0);
        tap(Control::West);
        host.noteStick(pad, StickAxis::LeftX, std::numeric_limits<float>::quiet_NaN());
        tick();
        CHECK(idle.state == IdleState::Retry);
        tap(Control::West);
        host.noteTrigger(pad, Control::RT, 1.1f);
        tick();
        CHECK(idle.state == IdleState::Retry && !test.canPreview());
    }
}

void repeatWhilePaused() {
    ControllerHost host(Backend::XInput);
    choose(host, slot);
    const auto tick = [&](Pad pad) {
        CHECK(!host.update(slot, pad, dt));
        CHECK(host.paused() && host.menu().page() == Page::Pause);
    };
    tick(sample());
    auto held = sample(Control::Down);
    tick(held);
    std::size_t row = index(PauseRow::Controls);
    CHECK(host.menu().row() == row);
    for (int frame = 1; frame <= 180; ++frame) {
        tick(held);
        if (frame >= 21 && (frame - 21) % 6 == 0) row = (row + 1) % index(PauseRow::Count);
        CHECK(host.menu().row() == row);
    }
    auto pair = held;
    pair.buttons.set(index(Control::Back)).set(index(Control::Start));
    tick(pair);
    for (int frame = 0; frame < 60; ++frame) {
        tick(held);
        CHECK(host.menu().row() == row);
    }
    tick(sample());
    tick(held);
    CHECK(host.menu().row() == (row + 1) % index(PauseRow::Count));
    std::cout << "Synthetic XInput matched all 180 held polls and stopped repeats on Select+Start\n";
}

void reservedMenuButtons() {
    for (unsigned mask = 1; mask <= 3; ++mask) {
        for (auto key : {south, Control::Down, Control::East}) {
            ControllerHost host(Backend::XInput);
            choose(host, slot);
            CHECK(!host.update(slot, sample(), dt));
            auto combined = sample(key);
            combined.buttons.set(index(Control::Start), mask & 1);
            combined.buttons.set(index(Control::Back), mask & 2);
            for (const auto& value : {combined, sample(key), sample()}) {
                CHECK(!host.update(slot, value, dt) && host.paused());
                CHECK(host.menu().row() == index(PauseRow::Resume));
            }
            CHECK(!host.update(slot, sample(south), dt) && !host.paused());
        }
    }
}

void protectedDraft() {
    const Device selected{Backend::SDL3, 1}, secondary{Backend::SDL3, 2};
    ControllerHost host(Backend::SDL3);
    choose(host, selected);
    auto tick = [&](Control key = Control::Count, bool extra = false) {
        auto pad = sample(key);
        pad.unmappedButtonHeld = extra;
        CHECK(!host.update(selected, pad, dt) && host.paused());
    };
    auto tap = [&](Control key) { tick(key); tick(); };
    tick();
    tap(Control::Down);
    tap(south);
    tap(Control::Right);
    tap(Control::Up);
    tap(Control::Up);
    auto unchanged = [&] {
        CHECK(host.menu().page() == Page::Controls && host.menu().row() == index(SettingsRow::Apply));
        CHECK(host.menu().draft().sticks.moveDeadzone == .21f && host.profile().sticks.moveDeadzone == .20f);
    };
    unchanged();
    for (auto key : {south, Control::Down, Control::East}) {
        tick(key, true);
        tick(key); // letting go of Guide alone cannot confirm, navigate or discard
        tick();
        unchanged();
        for (auto reserved : {Control::Start, Control::Back, Control::Count}) {
            host.noteButtonPress(selected, reserved);
            host.noteButtonRelease(selected, reserved);
            tap(key);
            unchanged();
        }
    }
    // A different endpoint's event cannot block a deliberate clean Apply.
    host.noteButtonPress(secondary, Control::Count);
    tap(south);
    CHECK(host.menu().page() == Page::Pause && host.profile().sticks.moveDeadzone == .21f);
    // A fresh Guide + South on the new page must block Resume through
    // Guide release. The helper keeps South held for the first sample.
    tick(south, true);
    resume(host, selected);
}

void overlaps() {
    std::array<Interruption, 3> start{Interruption::FocusLost, Interruption::Minimized, Interruption::Overlay};
    do {
        std::array<Interruption, 3> end{Interruption::FocusLost, Interruption::Minimized, Interruption::Overlay};
        do {
            ControllerHost host(Backend::XInput);
            choose(host, slot);
            resume(host, slot);
            CHECK(host.update(slot, sample(Control::Back), dt).value().gameplay.pressed.none());
            for (auto reason : start) {
                host.setInterrupted(reason, true);
                host.setInterrupted(reason, true);
                CHECK(host.paused() && host.blocked());
            }
            for (auto reason : end) {
                host.setInterrupted(reason, false);
                host.setInterrupted(reason, false);
                CHECK(host.paused() && host.blocked() == (reason != end.back()));
                if (host.blocked()) {
                    CHECK(!host.update(slot, sample(), dt));
                    CHECK(!host.update(slot, sample(south), dt));
                    CHECK(host.paused());
                }
            }
            resume(host, slot);
            CHECK(host.update(slot, sample(), dt).value().gameplay.pressed.none());
        } while (std::next_permutation(end.begin(), end.end()));
    } while (std::next_permutation(start.begin(), start.end()));
}

void lifecycle() {
    ControllerHost host(Backend::XInput);
    int polls = 0;
    auto tick = [&](Pad pad) {
        return pollXInputWithReader(host, dt, [&](std::uint32_t id) {
            CHECK(id == slot.id);
            ++polls;
            return pad;
        });
    };
    CHECK(host.paused() && !tick(sample()) && !polls);
    CHECK(!host.pick({{slot, sample()}}));
    CHECK(!host.pick({{slot, sample(south)}}));
    host.setInterrupted(Interruption::Overlay, true);
    CHECK(!host.pick({{slot, sample()}}));
    host.setInterrupted(Interruption::Overlay, false);
    CHECK(!host.pick({{slot, sample()}})); // no stale pick
    choose(host, slot);
    resume(host, slot);
    CHECK(!host.invalidate(other) && !host.pick({{other, sample()}}));
    CHECK(!host.update(other, sample(Control::Start), dt) && !host.paused());
    CHECK(tick(sample(Control::Back)).value().gameplay.pressed.none() && polls == 1);
    auto pair = sample(Control::Start);
    pair.buttons.set(index(Control::Back));
    CHECK(!tick(pair) && host.paused() && host.menu().page() == Page::Pause);
    resume(host, slot);
    const auto tap = [&](Control key) {
        CHECK(!tick(sample(key)));
        CHECK(!tick(sample()));
    };
    tap(Control::Down);
    tap(Control::Right);
    CHECK(host.menu().page() == Page::Controls && host.menu().draft().sticks.moveDeadzone == .21f);
    host.setInterrupted(Interruption::FocusLost, true);
    CHECK(host.menu().page() == Page::Pause && host.menu().draft().sticks.moveDeadzone == .20f);
    host.setInterrupted(Interruption::FocusLost, false);
    resume(host, slot);
    tap(Control::Down);
    tap(Control::Right);
    tap(Control::Up);
    tap(Control::Up);
    auto unsafeApply = pair;
    unsafeApply.buttons.set(index(south));
    CHECK(!tick(unsafeApply) && !tick(sample(south)) && !tick(sample()));
    CHECK(host.menu().page() == Page::Controls && host.menu().row() == index(SettingsRow::Apply));
    CHECK(host.menu().draft().sticks.moveDeadzone == .21f && host.profile().sticks.moveDeadzone == .20f);
    CHECK(!tick(sample(south))); // Apply, still held on return to Pause
    CHECK(host.profile().sticks.moveDeadzone == .21f);
    resume(host, slot);
    CHECK(tick(sample(Control::Back)).value().gameplay.pressed.none());
    host.setInterrupted(Interruption::Minimized, true);
    CHECK(!tick({}) && !host.selected() && host.paused());
    host.setInterrupted(Interruption::Minimized, false);
    choose(host, other);
    CHECK(host.profile().sticks.moveDeadzone == .21f);
    resume(host, other);
    const auto fresh = host.update(other, sample(south), dt);
    CHECK(fresh && fresh->gameplay.pressed.count() == 1 && fresh->gameplay.pressed[index(Action::LegacyQ)]);
}

#ifdef PREY_INPUT_SDL
void virtualDiscovery() {
    DiagnosticSDL first(true);
    DiagnosticPad second;
    first.attach();
    second.attach();
    ControllerHost host(Backend::SDL3);
    const auto press = [](DiagnosticPad& pad, SDL_GamepadButton key, bool down) {
        auto* joystick = SDL_GetGamepadJoystick(pad.device);
        CHECK(joystick && SDL_IsJoystickVirtual(pad.virtualId));
        CHECK(SDL_SetJoystickVirtualButton(joystick, key, down));
        SDL_UpdateGamepads();
    };
    const auto pick = [&] {
        SDL_Event event{};
        while (SDL_PollEvent(&event)) CHECK(!handleSDLInputEvent(host, event));
        return host.pick({{{Backend::SDL3, first.virtualId}, readSDL(first.device)},
                          {{Backend::SDL3, second.virtualId}, readSDL(second.device)}});
    };
    constexpr auto key = SDL_GAMEPAD_BUTTON_SOUTH;
    for (auto* candidate : {static_cast<DiagnosticPad*>(&first), &second}) {
        auto& otherPad = candidate == &first ? second : first;
        CHECK(!pick());
        // A Guide hold outlives the event batch that announced it.
        // Neither endpoint can be chosen until all buttons have cleared.
        press(otherPad, SDL_GAMEPAD_BUTTON_GUIDE, true);
        CHECK(!pick());
        press(*candidate, key, true);
        CHECK(!pick() && host.ambiguous());
        press(*candidate, key, false);
        CHECK(!pick() && !host.selected());
        press(otherPad, SDL_GAMEPAD_BUTTON_GUIDE, false);
        CHECK(!pick());
        // The second South is visible only in the queue, before either
        // the held sample or the final release sample.
        for (bool pending : {true, false}) {
            press(*candidate, key, true);
            if (pending) CHECK(!pick());
            press(otherPad, key, true);
            press(otherPad, key, false);
            if (!pending) CHECK(!pick() && host.ambiguous());
            press(*candidate, key, false);
            CHECK(!pick() && !host.selected());
        }
        for (auto extra : {SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START,
                           SDL_GAMEPAD_BUTTON_GUIDE}) {
            press(*candidate, key, true);
            CHECK(!pick());
            press(*candidate, extra, true);
            press(*candidate, extra, false);
            press(*candidate, key, false);
            CHECK(!pick() && !host.selected());
        }
        press(*candidate, key, true);
        CHECK(!pick());
        press(*candidate, key, false);
        const auto chosen = pick();
        CHECK(chosen && chosen->id == candidate->virtualId && host.paused());
        CHECK(host.invalidate(*chosen) && !host.selected());
    }
}

void virtualHost() {
    DiagnosticSDL fixture(true);
    fixture.attach();
    const Device device{Backend::SDL3, fixture.virtualId};
    ControllerHost host(Backend::SDL3);
    auto* j = SDL_GetGamepadJoystick(fixture.device);
    CHECK(j && SDL_IsJoystickVirtual(device.id));
    for (int axis : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER})
        CHECK(SDL_SetJoystickVirtualAxis(j, axis, SDL_JOYSTICK_AXIS_MIN));
    auto press = [&](SDL_GamepadButton key, bool down) {
        CHECK(SDL_SetJoystickVirtualButton(j, key, down));
        SDL_UpdateGamepads();
    };
    const auto drain = [&] {
        SDL_Event event{};
        while (SDL_PollEvent(&event)) handleSDLInputEvent(host, event);
    };
    const auto pick = [&](bool down) {
        press(SDL_GAMEPAD_BUTTON_SOUTH, down);
        drain();
        return host.pick({{device, readSDL(fixture.device)}});
    };
    CHECK(!pick(false) && !pick(true) && pick(false));
    CHECK(!pollXInputWithReader(host, dt, [](std::uint32_t) { CHECK(false); return Pad{}; }));
    const auto tick = [&] { drain(); return pollSDL(host, fixture.device, dt); };
    CHECK(!tick() && host.paused());
    // Check the queued SDL path on a non-Resume row. A D-pad tap can
    // finish between polls while South remains down in the snapshot.
    const auto tapPaused = [&](SDL_GamepadButton button) {
        press(button, true);
        CHECK(!tick() && host.paused());
        press(button, false);
        CHECK(!tick() && host.paused());
    };
    tapPaused(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    CHECK(host.menu().row() == index(PauseRow::Controls));
    for (bool southFirst : {false, true}) {
        if (southFirst) press(SDL_GAMEPAD_BUTTON_SOUTH, true);
        press(SDL_GAMEPAD_BUTTON_DPAD_UP, true);
        press(SDL_GAMEPAD_BUTTON_DPAD_UP, false);
        if (!southFirst) press(SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(!tick() && !tick());
        press(SDL_GAMEPAD_BUTTON_SOUTH, false);
        CHECK(!tick() && host.menu().page() == Page::Pause && host.menu().row() == index(PauseRow::Controls));
    }
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(host.menu().page() == Page::Controls);
    for (int i = 0; i < 5; ++i) tapPaused(SDL_GAMEPAD_BUTTON_DPAD_UP);
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(host.menu().page() == Page::Test);
    tapPaused(SDL_GAMEPAD_BUTTON_WEST);
    const auto& idle = host.menu().analogTest()->idle;
    CHECK(idle.state == IdleState::Sampling);
    // Deliver full travel and return through SDL without a host poll in between.
    for (bool moved : {true, false}) {
        for (int axis = 0; axis < SDL_GAMEPAD_AXIS_COUNT; ++axis) {
            const Sint16 rest = axis >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? SDL_JOYSTICK_AXIS_MIN : 0;
            CHECK(SDL_SetJoystickVirtualAxis(j, axis, moved ? SDL_JOYSTICK_AXIS_MAX : rest));
        }
        SDL_UpdateGamepads();
    }
    for (int i = 0; i < 120; ++i) CHECK(!tick() && host.paused());
    CHECK(idle.state == IdleState::Complete && host.pausedAnalog()->atRest());
    CHECK(idle.left.peak > 1.41f && idle.right.peak > 1.41f);
    for (auto reading : {&idle.left, &idle.right, &idle.lt, &idle.rt})
        CHECK(reading->advice == IdleAdvice::Retest && reading->peak >= .99f &&
              reading->outsideSeconds == 0 && !reading->suggestedPercent);
    tapPaused(SDL_GAMEPAD_BUTTON_WEST);
    CHECK(idle.state == IdleState::Sampling && idle.left.peak == 0 && idle.rt.peak == 0);
    press(SDL_GAMEPAD_BUTTON_BACK, true);
    press(SDL_GAMEPAD_BUTTON_START, true);
    press(SDL_GAMEPAD_BUTTON_BACK, false);
    press(SDL_GAMEPAD_BUTTON_START, false);
    CHECK(!tick() && host.paused() && host.menu().page() == Page::Test);
    CHECK(idle.state == IdleState::Retry && !host.menu().canUndo());
    std::cout << "Virtual SDL caught all six axes between polls with zero added drift time"
                 " and rejected Select+Start during calibration\n";
    tapPaused(SDL_GAMEPAD_BUTTON_EAST);
    for (int i = 0; i < 5; ++i) tapPaused(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    CHECK(host.menu().page() == Page::Controls && host.menu().row() == 0);
    // A physical reading near .60 maps to .50 after the default .20
    // deadzone. Dither around it, then hold through a reserved chord.
    auto stick = [&](Sint16 x) {
        CHECK(SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, x));
        SDL_UpdateGamepads();
        CHECK(!tick() && host.paused() && host.menu().page() == Page::Controls);
    };
    for (int i = 0; i < 12; ++i) stick(i % 2 ? 19333 : 19988);
    CHECK(host.menu().draft().sticks.moveDeadzone == .21f);
    press(SDL_GAMEPAD_BUTTON_BACK, true);
    press(SDL_GAMEPAD_BUTTON_START, true);
    stick(19988);
    press(SDL_GAMEPAD_BUTTON_START, false);
    press(SDL_GAMEPAD_BUTTON_BACK, false);
    for (int i = 0; i < 60; ++i) stick(19988);
    CHECK(host.menu().draft().sticks.moveDeadzone == .21f);
    stick(0);
    stick(19988);
    CHECK(host.menu().draft().sticks.moveDeadzone == .22f);
    stick(0);
    tapPaused(SDL_GAMEPAD_BUTTON_EAST);
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(host.menu().page() == Page::Controls && !host.menu().canUndo() &&
          host.menu().draft().sticks.moveDeadzone == .20f);
    std::cout << "Virtual SDL changed the draft once during noise and waited for center after Select+Start\n";
    // A reserved chord must stop the first hold. The next deliberate hold
    // owns a new Undo point, even when it continues in the same direction.
    for (int i = 0; i <= 60; ++i) stick(19988);
    CHECK(host.menu().draft().sticks.moveDeadzone == .28f);
    press(SDL_GAMEPAD_BUTTON_BACK, true);
    press(SDL_GAMEPAD_BUTTON_START, true);
    stick(19988);
    press(SDL_GAMEPAD_BUTTON_START, false);
    press(SDL_GAMEPAD_BUTTON_BACK, false);
    for (int i = 0; i < 60; ++i) stick(19988);
    CHECK(host.menu().draft().sticks.moveDeadzone == .28f && host.menu().canUndo());
    stick(0);
    for (int i = 0; i <= 60; ++i) stick(19988);
    stick(0);
    CHECK(host.menu().draft().sticks.moveDeadzone == .36f);
    for (int i = 0; i < 4; ++i) tapPaused(SDL_GAMEPAD_BUTTON_DPAD_UP);
    CHECK(host.menu().row() == index(SettingsRow::Undo));
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(host.menu().draft().sticks.moveDeadzone == .28f && !host.menu().canUndo());
    CHECK(host.profile().sticks.moveDeadzone == .20f && !host.menu().savedGeneration());
    tapPaused(SDL_GAMEPAD_BUTTON_EAST);
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(host.menu().page() == Page::Controls && host.menu().draft().sticks.moveDeadzone == .20f);
    std::cout << "Virtual SDL restored 28% after a second hold reached 36% across Select+Start\n";
    for (std::size_t i = 0; i < index(SettingsRow::FirstBinding); ++i)
        tapPaused(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    tapPaused(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(host.menu().page() == Page::Conflict);
    tapPaused(SDL_GAMEPAD_BUTTON_DPAD_UP); // wrap from Cancel to Swap
    CHECK(host.menu().row() == index(ConflictRow::Swap));
    const auto share = host.menu().previewBinding(BindingEdit::Assign).value();
    const auto swap = host.menu().previewBinding(BindingEdit::Swap).value();
    CHECK(share.lost[index(Action::LegacyQ)] && swap.lost.none());
    CHECK(gameplayPrompts(share.profile, Action::LegacyQ).empty());
    CHECK(gameplayPrompts(share.profile, Action::Crouch).size() == 2);
    CHECK(gameplayPrompts(swap.profile, Action::LegacyQ).at(0).button == Control::East);
    press(SDL_GAMEPAD_BUTTON_BACK, true);
    press(SDL_GAMEPAD_BUTTON_START, true);
    press(SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(!tick());
    press(SDL_GAMEPAD_BUTTON_BACK, false);
    press(SDL_GAMEPAD_BUTTON_START, false);
    CHECK(!tick());
    press(SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(!tick() && host.menu().page() == Page::Conflict && !host.menu().canUndo());
    CHECK(host.menu().previewBinding(BindingEdit::Swap).value().profile.bindings == swap.profile.bindings);
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(host.menu().draft().bindings == swap.profile.bindings);
    CHECK(host.profile().bindings[0] == Action::LegacyQ && !host.menu().canSwap());
    CHECK(gameplayPrompts(host.menu().draft(), Action::LegacyQ).at(0).button == Control::East);
    CHECK(gameplayPrompts(host.profile(), Action::LegacyQ).at(0).button == Control::South);
    std::cout << "Virtual SDL preserved the swap preview across Select+Start and held Confirm\n";
    ChangedRows swapped;
    swapped.set(index(SettingsRow::FirstBinding)).set(index(SettingsRow::FirstBinding) + 1);
    CHECK(host.menu().changedRows(host.profile()) == swapped && host.menu().defaultsRows() == swapped);
    for (auto i = index(SettingsRow::FirstBinding); i < index(SettingsRow::Defaults); ++i)
        tapPaused(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    CHECK(host.menu().row() == index(SettingsRow::Defaults));
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(host.menu().changedRows(host.profile()).none() && host.menu().undoRows() == swapped);
    press(SDL_GAMEPAD_BUTTON_START, true);
    press(SDL_GAMEPAD_BUTTON_BACK, true);
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    press(SDL_GAMEPAD_BUTTON_START, false);
    press(SDL_GAMEPAD_BUTTON_BACK, false);
    CHECK(!tick() && host.menu().undoRows() == swapped);
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH); // repeat Defaults after releasing the pair
    CHECK(host.menu().defaultsRows().none() && host.menu().undoRows() == swapped);
    tapPaused(SDL_GAMEPAD_BUTTON_DPAD_UP);
    tapPaused(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(host.menu().draft().bindings == swap.profile.bindings && host.menu().undoRows().none());
    CHECK(host.menu().changedRows(host.profile()) == swapped && !host.menu().savedGeneration());
    std::cout << "Virtual SDL restored both bindings after Select+Start and repeated Defaults\n";
    tapPaused(SDL_GAMEPAD_BUTTON_EAST);
    tapPaused(SDL_GAMEPAD_BUTTON_DPAD_UP);
    CHECK(host.menu().page() == Page::Pause && host.menu().row() == index(PauseRow::Resume));
    press(SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(!tick() && !host.paused());
    press(SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(tick());
    press(SDL_GAMEPAD_BUTTON_BACK, true);
    press(SDL_GAMEPAD_BUTTON_START, true);
    press(SDL_GAMEPAD_BUTTON_BACK, false);
    press(SDL_GAMEPAD_BUTTON_START, false);
    CHECK(!tick() && host.paused());
    CHECK(!tick());
    // Short pair between snapshots must also consume a coincident Confirm.
    press(SDL_GAMEPAD_BUTTON_START, true);
    press(SDL_GAMEPAD_BUTTON_BACK, true);
    press(SDL_GAMEPAD_BUTTON_START, false);
    press(SDL_GAMEPAD_BUTTON_BACK, false);
    press(SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(!tick() && host.paused());
    press(SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(!tick() && host.paused());
    // A held Confirm must neither block a fresh pair nor resume again.
    for (auto first : {SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_INVALID}) {
        press(SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(!tick() && !host.paused());
        const auto held = tick();
        CHECK(held && held->gameplay.pressed.none() && held->gameplay.held.none());
        if (first != SDL_GAMEPAD_BUTTON_INVALID) {
            press(first, true);
            const auto interim = tick();
            if (first == SDL_GAMEPAD_BUTTON_START) CHECK(!interim && host.paused());
            else CHECK(interim && interim->gameplay.pressed.none() && !host.paused());
        }
        if (first != SDL_GAMEPAD_BUTTON_BACK) press(SDL_GAMEPAD_BUTTON_BACK, true);
        if (first != SDL_GAMEPAD_BUTTON_START) press(SDL_GAMEPAD_BUTTON_START, true);
        press(SDL_GAMEPAD_BUTTON_START, false);
        press(SDL_GAMEPAD_BUTTON_BACK, false);
        CHECK(!tick() && host.paused() && host.menu().page() == Page::Pause);
        CHECK(!tick() && host.paused() && host.menu().row() == index(PauseRow::Resume));
        press(SDL_GAMEPAD_BUTTON_SOUTH, false);
        CHECK(!tick() && host.paused());
    }
    std::cout << "Virtual SDL paused for all three Select+Start orders with held Confirm after Resume\n";
    press(SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(!tick() && !host.paused());
    press(SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(tick());
    press(SDL_GAMEPAD_BUTTON_BACK, true);
    CHECK(tick().value().gameplay.pressed.none());
    CHECK(SDL_DetachVirtualJoystick(fixture.virtualId));
    fixture.virtualId = 0;
    drain();
    CHECK(host.paused() && !host.selected() && !tick());
}
#endif
} // namespace

int main() try {
    resumeRequiresRest();
    betweenPollCalibration();
    repeatWhilePaused();
    reservedMenuButtons();
    protectedDraft();
    std::cout << "12 reserved menu combinations preserved the draft until a separate Apply\n";
    overlaps();
    lifecycle();
#ifdef PREY_INPUT_SDL
    virtualDiscovery();
    std::cout << "Two virtual pads rejected transient mirrors and extra buttons in both orders\n";
    virtualHost();
    std::cout << "SDL virtual pick, Resume, queued pair and removal passed\n";
#endif
    std::cout << "36 interruption orders and synthetic XInput lifecycle passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
