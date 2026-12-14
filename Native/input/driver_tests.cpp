#include "controller_driver.hpp"
#include "recovery_audit.hpp"
#ifdef PREY_INPUT_SDL
#include "diagnostic_sdl.hpp"
#endif
#include <iostream>
#include <stdexcept>
#include <string>

using namespace pp::input;
namespace {
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error("Line " + \
    std::to_string(__LINE__) + ": " #expr); } while (false)
constexpr float dt = .016f;

template<class F> void expectRecoveryStop(F run) {
    try { run(); }
    catch (const std::runtime_error& error) {
        CHECK(std::string(error.what()).find("Another controller active") != std::string::npos ||
              std::string(error.what()).find("during controller pick") != std::string::npos ||
              std::string(error.what()).find("Unexpected stick motion") != std::string::npos);
        return;
    }
    throw std::runtime_error("Missed secondary recovery activity");
}

void slotReadFailures() {
    struct Fields {
        std::uint16_t wButtons = 0;
        std::uint8_t bLeftTrigger = 0, bRightTrigger = 0;
        std::int16_t sThumbLX = 0, sThumbLY = 0, sThumbRX = 0, sThumbRY = 0;
    } raw;
    constexpr auto south = xinputMasks[index(Control::South)];
    constexpr auto select = xinputMasks[index(Control::Back)];
    constexpr auto start = xinputMasks[index(Control::Start)];
    raw.wButtons = south;
    CHECK(!decodeXInputSlot(slotAbsent, raw).value().connected);
    CHECK(!decodeXInputSlot(5, raw) && !decodeXInputSlot(1, raw));
    CHECK(decodeXInputSlot(0, raw).value().buttons[index(Control::South)]);

    for (unsigned chosen = 0; chosen < 4; ++chosen) {
        for (unsigned failed = 0; failed < 4; ++failed) {
            for (int phase = 0; phase < 3; ++phase) {
                XInputDriver driver;
                const auto& host = driver.host();
                auto tick = [&](std::uint16_t keys, unsigned error = 4) {
                    raw.wButtons = keys;
                    const bool pinned = host.selected().has_value();
                    unsigned reads = 0;
                    auto frame = driver.tickWithReader(dt, [&](std::uint32_t id) {
                        CHECK(id == (pinned ? chosen : reads));
                        ++reads;
                        return decodeXInputSlot(id == error ? 5u : id == chosen ? 0u : slotAbsent, raw);
                    });
                    CHECK(reads == (pinned ? 1u : error < 4 ? error + 1 : 4u));
                    if (error < 4) CHECK(driver.failedSlot() == error);
                    else CHECK(!driver.failedSlot());
                    return frame;
                };
                // The bad read can precede, coincide with or follow South.
                // All other slots are normally empty, so the visible roster
                // would not change if an error were mistaken for absence.
                for (int i = 0; i < 3; ++i) {
                    CHECK(!tick(i == 1 ? south : 0, i == phase ? failed : 4));
                    CHECK(!host.selected() && host.paused());
                }
                CHECK(!tick(0) && !host.selected());
                auto enter = [&] {
                    CHECK(!tick(south) && !tick(0));
                    CHECK(host.selected().value().id == chosen && host.paused());
                    CHECK(!tick(0) && !tick(south) && !host.paused());
                    const auto first = tick(0).value();
                    CHECK(first.gameplay.pressed.none() && first.gameplay.held.none());
                };
                enter();
                CHECK(tick(select).value().gameplay.pressed.none());
                CHECK(!tick(select | start, chosen));
                CHECK(host.paused() && !host.selected() && !host.sampledPad());
                CHECK(!tick(south) && !tick(0) && !host.selected());
                enter();
                CHECK(!tick(select | start) && host.paused());
                CHECK(host.selected().value().id == chosen);
            }
        }
    }
}

void checkRecoverySlots() {
    XInputDriver driver;
    std::array<Pad, 4> pads{};
    pads[1].connected = pads[3].connected = true;
    auto tick = [&] {
        std::array<unsigned, 4> reads{};
        const auto result = tickXInputRecovery(driver, dt, [&](std::uint32_t id) {
            ++reads.at(id);
            return pads.at(id);
        });
        for (auto count : reads) CHECK(count == 1);
        CHECK(!result);
    };
    pads[1].rt = .40f;
    expectRecoveryStop(tick);
    pads[1].rt = .39f;
    tick();
    pads[3].buttons.set(index(Control::South));
    pads[3].right.x = .17f;
    expectRecoveryStop(tick);
    pads[3].right.x = .15f;
    tick();
    pads[3].buttons.reset();
    tick();
    CHECK(driver.host().selected().value().id == 3);
    pads[1].left.x = .15f;
    tick();
    pads[1].left.y = .15f;
    expectRecoveryStop(tick);
    pads[1].left = {};
    pads[1].rt = .40f;
    expectRecoveryStop(tick);
    pads[1].rt = 0;
    pads[3].buttons.set(index(Control::Back)).set(index(Control::Start));
    pads[1].buttons = pads[3].buttons;
    expectRecoveryStop(tick);
    CHECK(driver.host().selected().value().id == 3 && driver.host().paused());
    pads[1] = {};
    tick();
    pads[3] = {};
    tick();
    CHECK(!driver.host().selected());
    pads[2].connected = true;
    pads[2].left.x = .21f;
    expectRecoveryStop(tick);
}

#ifdef PREY_INPUT_SDL
void checkRecoveryPads() {
    DiagnosticSDL owner(true);
    DiagnosticPad other, third;
    owner.attach();
    other.attach();
    third.attach();
    for (auto* pad : {owner.device, other.device, third.device}) {
        auto* joystick = SDL_GetGamepadJoystick(pad);
        CHECK(joystick && SDL_IsJoystickVirtual(SDL_GetJoystickID(joystick)));
        for (auto axisId : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER})
            CHECK(SDL_SetJoystickVirtualAxis(joystick, axisId, SDL_JOYSTICK_AXIS_MIN));
    }
    RestingSDL audit(SDLDriver::Discovery::VirtualOnly);
    auto sample = [&] {
        SDL_UpdateGamepads();
        audit.sample(Device{Backend::SDL3, owner.virtualId});
    };
    auto* joystick = SDL_GetGamepadJoystick(other.device);
    CHECK(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 4915));
    sample();
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {}
    // A second axis on the third device cannot combine with the other pad.
    SDL_GamepadAxisEvent cross{};
    cross.which = third.virtualId;
    cross.axis = SDL_GAMEPAD_AXIS_LEFTY;
    cross.value = 4915;
    audit.observe(cross);
    for (auto y : {4915, 0}) {
        CHECK(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, static_cast<Sint16>(y)));
        SDL_UpdateGamepads();
    }
    bool seen = false;
    while (SDL_PollEvent(&event)) {
        if (event.type != SDL_EVENT_GAMEPAD_AXIS_MOTION || event.gaxis.which != other.virtualId) continue;
        if (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY && event.gaxis.value == 4915) {
            expectRecoveryStop([&] { audit.observe(event.gaxis); });
            seen = true;
        }
    }
    CHECK(seen);
    sample();
    CHECK(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_START, true));
    expectRecoveryStop(sample);
    CHECK(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_START, false));
    sample();
    SDL_CloseGamepad(other.device);
    other.device = nullptr;
    CHECK(SDL_GetGamepadFromID(other.virtualId));
    audit.sample({});
    CHECK(!SDL_GetGamepadFromID(other.virtualId));
}
#endif

void preview() {
    XInputDriver driver;
    const auto& host = driver.host();
    struct {
        std::uint16_t wButtons;
        std::uint8_t bLeftTrigger, bRightTrigger;
        std::int16_t sThumbLX, sThumbLY, sThumbRX, sThumbRY;
    } raw{};
    const auto tick = [&] {
        CHECK(!driver.tickWithReader(dt, [&](std::uint32_t slot) {
            return slot == 2 ? decodeXInput(raw) : Pad{};
        }));
        CHECK(host.paused());
    };
    const auto tap = [&](Control button) {
        raw.wButtons = xinputMasks[index(button)];
        tick();
        raw.wButtons = 0;
        tick();
    };
    raw.sThumbLX = 9830; // drift on entry
    tick();
    tap(Control::South);
    tick();
    tap(Control::Down);
    tap(Control::South);
    CHECK(host.menu().page() == Page::Controls);
    for (auto i = index(SettingsRow::Count); i > index(SettingsRow::Test); --i)
        tap(Control::Up);
    tap(Control::South);
    CHECK(host.menu().analogTest() && !host.menu().analogTest()->centered);
    raw.sThumbRY = -32768;
    raw.bRightTrigger = 255;
    tick();
    const auto& test = *host.menu().analogTest();
    CHECK(test.response.movement.x > .12f && test.response.lookPerSecond.y == -120 &&
          test.rt.down && !test.lt.down && !test.released);
    CHECK(host.sampledPad() && host.sampledPad()->right.y == -1 && host.sampledPad()->rt == 1);
    driver.lostSlot(2);
    CHECK(!host.sampledPad());
    CHECK(!host.selected() && !host.menu().analogTest() && host.paused());
}

void handoff() {
    ControllerProfile profile;
    profile.sticks.swapSticks = true;
    XInputDriver driver({}, profile);
    const auto& host = driver.host();
    std::array<Pad, 4> pads{};
    pads[1].connected = pads[3].connected = true;
    auto tick = [&] {
        return driver.tickWithReader(dt, [&](std::uint32_t id) { return pads.at(id); });
    };
    auto tap = [&](unsigned id, Control key) {
        pads[id].buttons.set(index(key));
        CHECK(!tick());
        pads[id].buttons.reset();
        CHECK(!tick());
    };
    CHECK(!tick());
    tap(1, Control::South);
    CHECK(!tick() && host.selected().value().id == 1);
    tap(1, Control::Up);
    CHECK(host.menu().row() == index(PauseRow::ChangeController));
    // A reserved pair cannot confirm the change. The unselected pad
    // cannot take over, even while holding South on entry to discovery.
    pads[3].buttons.set(index(Control::South));
    pads[1].buttons.set(index(Control::Back)).set(index(Control::Start));
    tap(1, Control::South);
    pads[1].buttons.reset();
    CHECK(!tick() && host.selected().value().id == 1);
    pads[1].buttons.set(index(Control::South));
    CHECK(!tick() && host.paused() && !host.selected() && !host.sampledPad());
    CHECK(!tick() && !host.selected());
    pads[1].buttons.reset();
    CHECK(!tick() && !host.selected());
    pads[3].buttons.reset();
    CHECK(!tick() && !host.selected());
    tap(3, Control::South);
    CHECK(!tick() && host.selected().value().id == 3 && host.paused());
    CHECK(host.menu().row() == index(PauseRow::Resume) && host.profile().sticks.swapSticks);
    pads[1].buttons.set(index(Control::Start));
    pads[3].buttons.set(index(Control::South));
    CHECK(!tick() && !host.paused());
    pads[3].buttons.reset();
    CHECK(tick().value().gameplay.pressed.none());
    pads[3].buttons.set(index(Control::R3));
    CHECK(tick().value().gameplay.pressed[index(Action::Walk)]);
}

void slots() {
    XInputDriver driver;
    const auto& host = driver.host();
    std::array<Pad, 4> pads{};
    pads[0].connected = pads[3].connected = true;
    auto tick = [&] {
        const auto selected = host.selected();
        std::bitset<4> seen;
        const auto frame = driver.tickWithReader(dt, [&](std::uint32_t slot) {
            CHECK(!seen.test(slot));
            seen.set(slot);
            return pads.at(slot);
        });
        if (selected) CHECK(seen.count() == 1 && seen[selected->id]);
        else CHECK(host.blocked() ? seen.none() : seen.all());
        return frame;
    };
    auto south = [&](unsigned slot, bool held) { pads[slot].buttons.set(index(Control::South), held); };
    CHECK(!tick());
    south(0, true);
    south(3, true);
    CHECK(!tick() && host.ambiguous());
    south(0, false);
    south(3, false);
    CHECK(!tick());
    south(3, true);
    CHECK(!tick());
    driver.setInterrupted(Interruption::Overlay, true);
    south(3, false);
    CHECK(!tick());
    driver.setInterrupted(Interruption::Overlay, false);
    CHECK(!tick() && !host.selected());
    auto enter = [&](unsigned slot) {
        south(slot, true);
        CHECK(!tick());
        south(slot, false);
        CHECK(!tick() && host.selected().value().id == slot && host.paused());
        CHECK(!tick());
        south(slot, true);
        CHECK(!tick() && !host.paused());
        south(slot, false);
        CHECK(tick().value().gameplay.pressed.none());
    };
    enter(3);
    pads[0].buttons.set(index(Control::Start));
    driver.lostSlot(0);
    pads[3].buttons.set(index(Control::Back));
    CHECK(tick().value().gameplay.pressed.none());
    pads[3] = {};
    CHECK(!tick() && !host.selected() && host.paused());
    pads[0].buttons.reset();
    CHECK(!tick());
    enter(0);
    driver.lostSlot(0);
    CHECK(!host.selected() && host.paused());
    CHECK(!tick());
    enter(0);
    pads[0].buttons.set(index(Control::Back));
    CHECK(tick().value().gameplay.pressed.none());
    pads[0].buttons.set(index(Control::Start));
    CHECK(!tick() && host.paused());
}

#ifdef PREY_INPUT_SDL
void virtualPads() {
    DiagnosticSDL owner(true);
    DiagnosticPad second;
    SDLDriver driver({}, ControllerProfile{}, SDLDriver::Discovery::VirtualOnly);
    const auto& host = driver.host();
    auto drain = [&] {
        SDL_UpdateGamepads();
        SDL_Event event{};
        while (SDL_PollEvent(&event)) driver.handleEvent(event);
    };
    auto tick = [&] {
        drain();
        return driver.tick(dt);
    };
    auto attach = [](DiagnosticPad& pad) {
        pad.attach();
        auto* j = SDL_GetGamepadJoystick(pad.device);
        CHECK(j && SDL_IsJoystickVirtual(pad.virtualId));
        for (int axis : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER})
            CHECK(SDL_SetJoystickVirtualAxis(j, axis, SDL_JOYSTICK_AXIS_MIN));
    };
    auto press = [](DiagnosticPad& pad, SDL_GamepadButton key, bool held) {
        CHECK(SDL_SetJoystickVirtualButton(SDL_GetGamepadJoystick(pad.device), key, held));
        SDL_UpdateGamepads();
    };
    auto choose = [&](DiagnosticPad& pad) {
        CHECK(!tick() && !host.selected());
        press(pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(!tick());
        press(pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
        CHECK(!tick() && host.selected().value().id == pad.virtualId && host.paused());
    };
    auto resume = [&](DiagnosticPad& pad) {
        CHECK(!tick() && host.paused());
        press(pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(!tick() && !host.paused());
        press(pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
        CHECK(tick().value().gameplay.pressed.none());
    };
    CHECK(!tick() && !host.selected());
    attach(owner);
    attach(second);
    CHECK(!tick());
    // The mirrored South tap ends before either selection snapshot.
    press(owner, SDL_GAMEPAD_BUTTON_SOUTH, true);
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, true);
    press(owner, SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(!tick() && host.ambiguous());
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(!tick() && !host.selected());
    // A brief reserved button on the same device also cancels a pending pick.
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(!tick());
    press(second, SDL_GAMEPAD_BUTTON_START, true);
    press(second, SDL_GAMEPAD_BUTTON_START, false);
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(!tick() && !host.selected());
    // Relinquish the fixture's first handle. The driver owns the remaining
    // reference while choosing and must drop it when the other pad wins.
    SDL_CloseGamepad(owner.device);
    owner.device = nullptr;
    CHECK(SDL_GetGamepadFromID(owner.virtualId));
    choose(second);
    CHECK(!SDL_GetGamepadFromID(owner.virtualId));
    resume(second);
    const auto travel = [&](SDL_GamepadAxis trigger, Sint16 value) {
        CHECK(SDL_SetJoystickVirtualAxis(SDL_GetGamepadJoystick(second.device), trigger, value));
        SDL_UpdateGamepads();
    };
    const auto lt = SDL_GAMEPAD_AXIS_LEFT_TRIGGER, rt = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    // Release and press again between snapshots. Both final values
    // match the previous snapshot, but each has one new press.
    press(second, SDL_GAMEPAD_BUTTON_WEST, true);
    travel(rt, 32767);
    const auto first = tick().value().gameplay;
    CHECK(first.held == first.pressed && first.pressed.count() == 2);
    press(second, SDL_GAMEPAD_BUTTON_WEST, false);
    travel(rt, -32768);
    press(second, SDL_GAMEPAD_BUTTON_WEST, true);
    travel(rt, 32767);
    const auto repeated = tick().value().gameplay;
    CHECK(repeated.pressed == first.pressed && repeated.held == first.held);
    CHECK(tick().value().gameplay.pressed.none());
    press(second, SDL_GAMEPAD_BUTTON_WEST, false);
    travel(rt, -32768);
    CHECK(tick().value().gameplay.held.none());
    travel(lt, 32767);
    travel(rt, 32767);
    travel(lt, -32768); // complete tap before the snapshot
    travel(rt, 0);      // half travel after crossing the press threshold
    const auto both = tick().value().gameplay;
    CHECK(both.pressed.count() == 2 && both.pressed[index(Action::Primary)] &&
          both.pressed[index(Action::Secondary)]);
    CHECK(both.held.count() == 1 && both.held[index(Action::Primary)]);
    CHECK(tick().value().gameplay.pressed.none());
    travel(rt, -32768);
    travel(rt, 0); // same final travel after crossing the release threshold
    const auto released = tick().value().gameplay;
    CHECK(released.held.none() && released.pressed.none());
    travel(rt, -32768);
    CHECK(tick().value().gameplay.pressed.none());
    const auto tap = [&](SDL_GamepadButton button) {
        press(second, button, true);
        press(second, button, false);
    };
    const auto point = [&](Sint16 value) {
        CHECK(SDL_SetJoystickVirtualAxis(SDL_GetGamepadJoystick(second.device),
                                         SDL_GAMEPAD_AXIS_RIGHTY, value));
    };
    for (auto cancel : {SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER}) {
        point(SDL_JOYSTICK_AXIS_MIN);
        press(second, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true);
        CHECK(tick().value().highlight == 1);
        tap(cancel);
        travel(rt, 32767);
        travel(rt, -32768);
        press(second, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false);
        const auto cancelled = tick().value();
        CHECK(cancelled.gameplay.pressed.none() && cancelled.wheel == Wheel::None);
        CHECK(!tick().value().gameplay.lookDegrees.y);
        point(0);
        CHECK(tick().value().gameplay.pressed.none());
    }
    tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    CHECK(!tick() && host.menu().page() == Page::Controls);
    // A tap between snapshots must never confirm a menu item or Resume.
    tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!tick() && host.paused() && host.menu().page() == Page::Controls);
    press(second, SDL_GAMEPAD_BUTTON_EAST, true);
    CHECK(!tick() && host.menu().page() == Page::Pause);
    press(second, SDL_GAMEPAD_BUTTON_EAST, false);
    CHECK(!tick());
    press(second, SDL_GAMEPAD_BUTTON_DPAD_UP, true);
    CHECK(!tick() && host.menu().row() == index(PauseRow::Resume));
    press(second, SDL_GAMEPAD_BUTTON_DPAD_UP, false);
    CHECK(!tick());
    tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!tick() && host.paused());
    // The final snapshot is South alone. Extra activity delivered since
    // the last neutral poll must still prevent this Resume.
    auto blockedConfirm = [&] {
        press(second, SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(!tick() && host.paused() && host.menu().row() == index(PauseRow::Resume));
        CHECK(!tick() && host.paused());
        press(second, SDL_GAMEPAD_BUTTON_SOUTH, false);
        CHECK(!tick() && host.paused());
    };
    tap(SDL_GAMEPAD_BUTTON_WEST);
    blockedConfirm();
    // Guide is outside the gameplay button mask. Still require an isolated
    // Resume when it ends between snapshots, repeats quickly or stays held.
    for (int i = 0; i < 2; ++i) {
        tap(SDL_GAMEPAD_BUTTON_GUIDE);
        blockedConfirm();
    }
    press(second, SDL_GAMEPAD_BUTTON_GUIDE, true);
    CHECK(!tick() && host.paused());
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(!tick() && host.paused());
    press(second, SDL_GAMEPAD_BUTTON_GUIDE, false);
    CHECK(!tick() && host.paused());
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(!tick() && host.paused());
    for (auto axis : {lt, rt, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY,
                       SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY}) {
        const bool trigger = axis == lt || axis == rt;
        press(second, SDL_GAMEPAD_BUTTON_SOUTH, true);
        travel(axis, trigger ? 0 : 12000);
        travel(axis, trigger ? SDL_JOYSTICK_AXIS_MIN : 0);
        blockedConfirm();
    }
    travel(SDL_GAMEPAD_AXIS_LEFTX, 5000);
    CHECK(!tick() && host.paused());
    travel(SDL_GAMEPAD_AXIS_LEFTY, 5000);
    travel(SDL_GAMEPAD_AXIS_LEFTY, 0);
    blockedConfirm();
    travel(SDL_GAMEPAD_AXIS_LEFTX, 0);
    // Rechecking rest at confirmation matters even after a neutral poll.
    travel(lt, 0);
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(!tick() && host.paused());
    travel(lt, SDL_JOYSTICK_AXIS_MIN);
    CHECK(!tick() && host.paused());
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(!tick() && host.paused());
    // East ends between polls while Confirm is still down.
    tap(SDL_GAMEPAD_BUTTON_EAST);
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(!tick() && host.paused() && host.menu().page() == Page::Pause);
    CHECK(!tick() && host.paused());
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, false);
    resume(second);
    travel(lt, 32767);
    travel(lt, -32768);
    tap(SDL_GAMEPAD_BUTTON_NORTH);
    tap(SDL_GAMEPAD_BUTTON_BACK);
    tap(SDL_GAMEPAD_BUTTON_START);
    CHECK(!tick() && host.paused());
    resume(second);
    CHECK(tick().value().gameplay.pressed.none());
    press(second, SDL_GAMEPAD_BUTTON_BACK, true);
    CHECK(tick().value().gameplay.pressed.none());
    press(second, SDL_GAMEPAD_BUTTON_START, true);
    press(second, SDL_GAMEPAD_BUTTON_START, false);
    press(second, SDL_GAMEPAD_BUTTON_BACK, false);
    CHECK(!tick() && host.paused());
    resume(second);
    SDL_Event change{};
    change.type = SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED;
    change.gdevice.which = owner.virtualId;
    CHECK(!driver.handleEvent(change) && !host.paused());
    change.gdevice.which = second.virtualId;
    CHECK(driver.handleEvent(change) && host.paused() && !host.selected());
    choose(second);
    resume(second);
    press(second, SDL_GAMEPAD_BUTTON_BACK, true);
    CHECK(tick().value().gameplay.pressed.none());
    const auto previous = second.virtualId;
    second.close();
    drain();
    CHECK(!host.selected() && host.paused());
    attach(second);
    CHECK(second.virtualId != previous);
    choose(second);
    resume(second);
    // Set both preferences through the selected pad alone.
    tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    CHECK(!tick() && host.menu().page() == Page::Controls);
    CHECK(!tick()); // release before navigating the new page
    const auto menuTap = [&](SDL_GamepadButton key) {
        press(second, key, true);
        CHECK(!tick());
        press(second, key, false);
        CHECK(!tick());
    };
    for (std::size_t i = 0; i < index(SettingsRow::WalkMode); ++i)
        menuTap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    menuTap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    menuTap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    menuTap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    CHECK(host.menu().draft().toggleWalk && host.menu().draft().toggleCrouch);
    CHECK(!host.profile().toggleWalk && !host.profile().toggleCrouch);
    for (auto i = index(SettingsRow::CrouchMode); i > 0; --i)
        menuTap(SDL_GAMEPAD_BUTTON_DPAD_UP);
    menuTap(SDL_GAMEPAD_BUTTON_DPAD_UP);
    menuTap(SDL_GAMEPAD_BUTTON_DPAD_UP);
    CHECK(host.menu().row() == index(SettingsRow::Apply));
    menuTap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(host.profile().toggleWalk && host.profile().toggleCrouch);
    resume(second);
    tap(SDL_GAMEPAD_BUTTON_LEFT_STICK);
    tap(SDL_GAMEPAD_BUTTON_EAST);
    const auto latched = tick().value().gameplay;
    CHECK(latched.pressed.count() == 2 && latched.held == latched.pressed);
    CHECK(tick().value().gameplay.held == latched.held);
    tap(SDL_GAMEPAD_BUTTON_BACK);
    tap(SDL_GAMEPAD_BUTTON_START);
    CHECK(!tick() && host.paused());
    resume(second);
    CHECK(tick().value().gameplay.held.none());
    // Both pads stay attached. Explicit change must relinquish the
    // selected handle, preserve settings and require a new gesture.
    tap(SDL_GAMEPAD_BUTTON_START);
    CHECK(!tick() && host.paused());
    CHECK(!tick());
    menuTap(SDL_GAMEPAD_BUTTON_DPAD_UP);
    CHECK(host.menu().row() == index(PauseRow::ChangeController));
    // Give the fixture a reference to the other attached virtual pad.
    owner.device = SDL_OpenGamepad(owner.virtualId);
    CHECK(owner.device);
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(!tick() && !host.selected() && !host.sampledPad() && host.paused());
    press(second, SDL_GAMEPAD_BUTTON_SOUTH, false);
    SDL_CloseGamepad(second.device);
    second.device = nullptr;
    CHECK(!SDL_GetGamepadFromID(second.virtualId));
    choose(owner);
    CHECK(host.profile().toggleWalk && host.profile().toggleCrouch);
    resume(owner);
    press(owner, SDL_GAMEPAD_BUTTON_EAST, true);
    press(owner, SDL_GAMEPAD_BUTTON_EAST, false);
    CHECK(tick().value().gameplay.held[index(Action::Crouch)]);
    CHECK(tick().value().gameplay.held[index(Action::Crouch)]);
    // Fallback if removal events were not delivered before the next poll.
    owner.close();
    CHECK(!driver.tick(dt) && !host.selected() && host.paused());
}
#endif
} // namespace

int main() try {
    slotReadFailures();
    std::cout << "48 XInput read failure cases passed, including fresh selection and Resume\n";
    checkRecoverySlots();
    preview();
    slots();
    handoff();
    std::cout << "Sparse XInput discovery, pinning and reselection passed\n";
#ifdef PREY_INPUT_SDL
    checkRecoveryPads();
    virtualPads();
    std::cout << "SDL virtual discovery, handle release, invalidation and reconnect passed\n";
#endif
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
