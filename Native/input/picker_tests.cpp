#include "controller_picker.hpp"
#include "controls_menu.hpp"
#include "xinput_pad.hpp"
#ifdef PREY_INPUT_SDL
#include "diagnostic_sdl.hpp"
#include "trial_picker.hpp"
#endif
#include <iostream>
#include <stdexcept>
#include <utility>

using namespace pp::input;
namespace {
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error("Failed: " #expr); } while (false)

Pad buttons(std::uint16_t mask) {
    struct {
        std::uint16_t wButtons;
        std::uint8_t bLeftTrigger, bRightTrigger;
        std::int16_t sThumbLX, sThumbLY, sThumbRX, sThumbRY;
    } raw{};
    raw.wButtons = mask;
    return decodeXInput(raw);
}

void pick(Backend backend) {
    constexpr auto south = xinputMasks[index(Control::South)];
    const Device first{backend, 1}, second{backend, 3};
    ControllerPicker picker(backend);
    std::vector<PadSource> pads{{first, buttons(0)}, {second, buttons(south)}};
    auto tick = [&](std::uint16_t a, std::uint16_t b) {
        pads[0].pad = buttons(a);
        pads[1].pad = buttons(b);
        return picker.update(pads);
    };
    CHECK(!tick(0, south) && !tick(0, 0)); // held at attachment
    CHECK(!tick(south, south) && picker.ambiguous());
    CHECK(!tick(south, 0) && !tick(0, 0));
    CHECK(!tick(south, 0) && !tick(0, south) && picker.ambiguous());
    CHECK(!tick(0, 0));
    for (auto mask : xinputMasks) {
        if (mask == south) continue;
        CHECK(!tick(0, south) && !tick(0, south | mask) && picker.ambiguous());
        CHECK(!tick(0, south) && !tick(0, 0));
        CHECK(!tick(mask, south) && !tick(0, 0));
    }
    CHECK(!tick(0, south));
    picker.reset();
    CHECK(!tick(0, 0));
    CHECK(!tick(0, south));
    std::swap(pads[0], pads[1]);
    CHECK(!tick(0, 0)); // reordering invalidates an in-flight gesture
    CHECK(!tick(south, 0));
    pads[0].pad.connected = false;
    CHECK(!picker.update(pads) && !tick(0, 0));
    CHECK(!tick(south, 0) && !picker.update({}) && !tick(0, 0));
    for (auto d : {first, Device{backend, backend == Backend::XInput ? 4u : 0u},
                   Device{backend == Backend::XInput ? Backend::SDL3 : Backend::XInput, 2}}) {
        CHECK(!tick(south, 0));
        try {
            picker.update({{first, buttons(0)}, {d, buttons(0)}});
            CHECK(false);
        } catch (const std::invalid_argument&) {}
        CHECK(!tick(0, 0));
    }
    CHECK(!tick(south, 0) && !tick(south, 0));
    pads[0].pad = buttons(0);
    pads[0].pad.rt = .46f;
    pads[1].pad.left.x = .4f;
    const auto chosen = picker.update(pads);
    CHECK(chosen && chosen->id == second.id && chosen->backend == backend);
    CHECK(!picker.update(pads));

    // Reconnect must not convert the gesture into Resume or a gameplay edge.
    ControllerSession session(first);
    ControlsMenu menu;
    session.update(first, buttons(0), 0);
    session.update(first, buttons(xinputMasks[index(Control::Back)]), 0);
    CHECK(session.update(first, {}, 0).gameplay.requestPause);
    session.select(*chosen);
    const auto poll = [&](Pad pad) {
        const auto frame = session.update(second, pad, .016f);
        menu.update(session, frame);
        CHECK(frame.gameplay.pressed.none() && frame.gameplay.held.none());
    };
    poll(pads[0].pad);
    CHECK(session.paused() && !session.resume());
    poll(buttons(0));
    CHECK(menu.page() == Page::Pause && session.paused());
    poll(buttons(south));
    CHECK(!session.paused() && menu.page() == Page::Gameplay);
    poll(buttons(south));
    poll(buttons(0));
    CHECK(session.update(second, buttons(south), .016f).gameplay.pressed[index(Action::LegacyQ)]);
}
#ifdef PREY_INPUT_SDL
template<class F> void refused(F check) {
    try { check(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Ambiguous trial accepted");
}

void remappedGuide() {
    DiagnosticSDL pad(true);
    pad.attach();
    CHECK(SDL_IsJoystickVirtual(pad.virtualId));
    // Swap the fixture's raw South and Guide numbers in this process.
    CHECK(SDL_SetGamepadMapping(pad.virtualId, "*,Diagnostic,a:b5,guide:b0,"));
    SDL_Event raw{};
    raw.type = SDL_EVENT_JOYSTICK_BUTTON_DOWN;
    raw.jbutton.which = pad.virtualId;
    raw.jbutton.down = true;
    TrialPicker picker(Backend::SDL3);
    raw.jbutton.button = 5;
    picker.observe(raw);
    raw.jbutton.button = 0;
    refused([&] { picker.observe(raw); });
    raw.type = SDL_EVENT_JOYSTICK_BUTTON_UP;
    raw.jbutton.down = false;
    picker.observe(raw);
}

void trial() {
    DiagnosticSDL owner(true);
    owner.attach();
    DiagnosticPad second;
    second.attach();
    const SDL_JoystickID ids[] = {owner.virtualId, second.virtualId};
    SDLTrialPads handles;
    auto read = [&](bool a, bool b) {
        for (int i = 0; i < 2; ++i) {
            auto* j = SDL_GetGamepadJoystick(i ? second.device : owner.device);
            CHECK(j && SDL_IsJoystickVirtual(SDL_GetJoystickID(j)));
            CHECK(SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, i ? b : a));
            for (int axis : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER})
                CHECK(SDL_SetJoystickVirtualAxis(j, axis, SDL_JOYSTICK_AXIS_MIN));
        }
        SDL_UpdateGamepads();
        return handles.read(ids, 2);
    };
    // Guide can already be held when the diagnostic starts, with no
    // new down event. It stays outside the gameplay button mask.
    {
        DiagnosticPad held;
        held.attach();
        auto* joystick = SDL_GetGamepadJoystick(held.device);
        CHECK(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_GUIDE, true));
        SDL_UpdateGamepads();
        CHECK(SDL_GetGamepadButton(held.device, SDL_GAMEPAD_BUTTON_GUIDE));
        CHECK(readSDL(held.device).buttons.none());
        SDLTrialPads trialPads;
        refused([&] { trialPads.read(&held.virtualId, 1); });
    }
    // Motion hidden by the release snapshot must invalidate the pick.
    TrialPicker picking(Backend::SDL3);
    auto during = read(false, false);
    during[1].pad.left.x = .15f;
    CHECK(!picking.update(during));
    SDL_Event change{};
    change.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    change.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTY;
    change.gaxis.value = 4915;
    change.gaxis.which = owner.virtualId;
    picking.observe(change); // no diagonal across devices
    change.gaxis.which = second.virtualId;
    refused([&] { picking.observe(change); });
    for (const auto id : ids) {
        for (int channel = 0; channel < SDL_GAMEPAD_AXIS_COUNT; ++channel) {
            change.gaxis.which = id;
            change.gaxis.axis = static_cast<Uint8>(channel);
            change.gaxis.value = 24576;
            auto copy = picking;
            refused([&] { copy.observe(change); });
        }
    }
    TrialPicker duplicate(Backend::SDL3);
    CHECK(!duplicate.update(read(false, false)));
    refused([&] { duplicate.update(read(true, true)); });
    TrialPicker hidden(Backend::SDL3);
    CHECK(!hidden.update(read(false, false)));
    CHECK(!hidden.update(read(false, true)));
    SDL_Event tap{};
    tap.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    tap.gbutton.which = owner.virtualId;
    tap.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    refused([&] { hidden.observe(tap); });
    TrialPicker picker(Backend::SDL3);
    CHECK(!picker.update(read(false, false)));
    CHECK(!picker.update(read(false, true)));
    CHECK(picker.update(read(false, false)) == 1);
    CHECK(std::string(picker.phase()) == "sdl_1");
    CHECK(picker.update(read(false, true)) == 1);
    refused([&] { picker.update(read(true, true)); });
    // The other pad can move and return to center entirely between polls.
    SDL_Event motion{};
    while (SDL_PollEvent(&motion)) {} // isolate this trial from earlier pick fixtures
    for (auto channel : {SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY,
                         SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY}) {
        auto* j = SDL_GetGamepadJoystick(owner.device);
        for (int value : {24576, 0}) {
            CHECK(SDL_SetJoystickVirtualAxis(j, channel, static_cast<Sint16>(value)));
            SDL_UpdateGamepads();
        }
        auto hiddenMotion = picker;
        bool blocked = false;
        while (SDL_PollEvent(&motion)) {
            if (motion.type != SDL_EVENT_GAMEPAD_AXIS_MOTION) continue;
            if (motion.gaxis.which != owner.virtualId || motion.gaxis.axis != channel) continue;
            if (motion.gaxis.value == 24576) {
                refused([&] { hiddenMotion.observe(motion); });
                blocked = true;
                motion.gaxis.which = second.virtualId;
                picker.observe(motion); // the chosen pad can perform a sweep
            }
        }
        CHECK(blocked && picker.update(read(false, false)) == 1);
    }
    auto samples = read(false, false);
    // Each component is within .20, but the diagonal crosses the radius.
    auto diagonal = picker;
    samples[0].pad.left.x = .15f;
    CHECK(diagonal.update(samples) == 1);
    motion = {};
    motion.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    motion.gaxis.which = owner.virtualId;
    motion.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTY;
    motion.gaxis.value = 4915;
    refused([&] { diagonal.observe(motion); });
    samples[0].pad.left.x = 0;
    CHECK(diagonal.update(samples) == 1);
    diagonal.observe(motion);
    motion.gaxis.which = 0;
    refused([&] { diagonal.observe(motion); });
    for (auto value : {&samples[0].pad.left.x, &samples[0].pad.right.y, &samples[0].pad.rt}) {
        *value = .6f;
        refused([&] { picker.update(samples); });
        *value = 0;
    }
    SDL_Event event{};
    event.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    event.gbutton.which = second.virtualId;
    picker.observe(event);
    event.gbutton.which = owner.virtualId;
    refused([&] { picker.observe(event); });
    event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    event.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    event.gaxis.which = second.virtualId;
    event.gaxis.value = 32767;
    picker.observe(event);
    event.gaxis.which = owner.virtualId;
    refused([&] { picker.observe(event); });
    event.gaxis.value = 0;
    picker.observe(event);
    for (auto type : {SDL_EVENT_GAMEPAD_REMOVED, SDL_EVENT_GAMEPAD_REMAPPED,
                      SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED}) {
        event.type = type;
        refused([&] { picker.observe(event); });
    }
    picker.repick();
    change.gaxis.which = second.virtualId;
    refused([&] { picker.observe(change); });
    refused([&] { picker.observe(tap); }); // secondary pad during the next pick
    CHECK(!picker.update(read(false, false)));
    CHECK(!picker.update(read(false, true)));
    CHECK(picker.update(read(false, false)) == 1);
    const SDL_JoystickID reversed[] = {ids[1], ids[0]};
    refused([&] { handles.read(reversed, 2); });
    second.close();
    refused([&] { picker.update(handles.read(ids, 2)); });

    TrialPicker slots(Backend::XInput);
    std::vector<PadSource> pads{{{Backend::XInput, 0}, buttons(0)}, {{Backend::XInput, 3}, buttons(0)}};
    for (auto& source : pads) {
        source.pad.lt = .40f;
        refused([&] { slots.update(pads); });
        source.pad.lt = .39f;
        source.pad.right.x = .17f;
        refused([&] { slots.update(pads); });
        source.pad.right.x = .15f;
    }
    CHECK(!slots.update(pads));
    pads[1].pad = buttons(xinputMasks[index(Control::South)]);
    CHECK(!slots.update(pads));
    pads[1].pad = buttons(0);
    CHECK(slots.update(pads) == 1 && std::string(slots.phase()) == "slot_3");
    slots.repick();
    pads[1].pad.rt = .4f;
    refused([&] { slots.update(pads); });
    pads[1].pad = buttons(xinputMasks[index(Control::South)]);
    CHECK(!slots.update(pads)); // held through the boundary cannot start a new recording
    pads[1].pad = buttons(0);
    CHECK(!slots.update(pads));
    pads[0].pad = buttons(xinputMasks[index(Control::South)]);
    refused([&] { slots.update(pads); });
    pads[0].pad = buttons(0);
    pads[1].pad = buttons(xinputMasks[index(Control::South)]);
    CHECK(!slots.update(pads));
    pads[1].pad = buttons(0);
    CHECK(slots.update(pads) == 1);
    slots.repick();
    pads[1].device.id = 2;
    refused([&] { slots.update(pads); });
    pads.pop_back();
    refused([&] { slots.update(pads); });
}
#endif
} // namespace

int main() try {
    pick(Backend::XInput);
    pick(Backend::SDL3);
#ifdef PREY_INPUT_SDL
    trial();
    remappedGuide();
    std::cout << "Virtual Guide veto followed the SDL binding after a raw button swap\n";
    std::cout << "Two SDL virtual endpoints and sparse synthetic XInput slots passed\n";
#endif
    std::cout << "Selection and reconfirmation passed on both synthetic device lists\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
