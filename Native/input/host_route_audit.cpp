// Offline only. Verify default host dispatch after selection and Resume.
// Emit identities, never source command text, OS input or a game operation.
#include "controller_driver.hpp"
#ifdef PREY_INPUT_SDL
#include "diagnostic_sdl.hpp"
#endif
#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace pp::input;

namespace {
constexpr float dt = 1.f / 60;
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

struct Gesture {
    Control button;
    const char* name;
    Action expected;
};
constexpr Gesture direct[] = {
    {Control::West, "X", Action::LegacyR}, {Control::South, "A in gameplay", Action::LegacyQ},
    {Control::R3, "Right stick click", Action::LegacyF}, {Control::North, "Y", Action::LegacyE},
    {Control::Left, "D-pad left", Action::LegacyM}, {Control::Right, "D-pad right", Action::LegacyB}
};

void checkOutput(const ControllerFrame& sample, Action edge = Action::None,
                 Action held = Action::None, Wheel wheel = Wheel::None, unsigned choice = 0) {
    const auto& frame = sample.gameplay;
    require(sample.menu == MenuEvent::None && sample.wheel == wheel && sample.highlight == choice,
            "Unexpected menu or radial preview");
    require(!frame.requestPause && !frame.movement.x && !frame.movement.y &&
            !frame.lookDegrees.x && !frame.lookDegrees.y, "Unexpected motion or pause");
    Actions edges, holds;
    if (edge != Action::None) edges.set(index(edge));
    if (held != Action::None) holds.set(index(held));
    require(frame.pressed == edges && frame.held == holds, "Unexpected host edge or hold");
}

template<class Driver, class Poll>
void trace(Driver& driver, Poll poll, const char* label, std::ostream& log) {
    const auto& host = driver.host();
    auto tick = [&](Control button = Control::Count, Vec stick = {}) {
        return poll(button, stick);
    };
    require(!tick() && !tick(Control::South) && !tick() && host.selected() && host.paused(),
            "Selection did not stop at Pause");
    require(!tick() && !tick(Control::South) && !host.paused(), "Resume failed");
    // South is also a gameplay binding. Holding Confirm cannot activate it.
    checkOutput(tick(Control::South).value());
    checkOutput(tick().value());

    Actions seen;
    auto record = [&](const std::string& intent, const ControllerFrame& sample) {
        for (const auto& route : routes) {
            const auto bit = index(route.initial);
            if (!sample.gameplay.pressed[bit]) continue;
            require(!seen[bit], "Repeated route");
            seen.set(bit);
            log << label << ',' << intent << ',' << route.actionName << '\n';
            return;
        }
        throw std::runtime_error("No matching host action");
    };
    for (const auto& entry : direct) {
        const auto first = tick(entry.button).value();
        checkOutput(first, entry.expected, entry.expected);
        checkOutput(tick(entry.button).value(), Action::None, entry.expected);
        checkOutput(tick().value());
        record(entry.name, first);
    }
    for (bool slots : {true, false}) {
        const unsigned count = slots ? 10 : 5;
        const Control shoulder = slots ? Control::LB : Control::RB;
        const Wheel wheel = slots ? Wheel::Slots : Wheel::Extras;
        for (unsigned i = 0; i < count; ++i) {
            const float angle = 6.28318530718f * i / count;
            const Vec stick{std::sin(angle), std::cos(angle)};
            const auto expected = routes[(slots ? firstSlot : firstExtra) + i].initial;
            checkOutput(tick(shoulder, stick).value(), Action::None, Action::None, wheel, i+1);
            const auto release = tick(Control::Count, stick).value();
            checkOutput(release, expected);
            checkOutput(tick(Control::Count, stick).value()); // waiting for center
            checkOutput(tick().value());
            record((slots ? "LB held + radial slot " : "RB held + radial slot ") +
                   std::to_string(i+1), release);
        }
    }
    require(seen.count() == 21, "Missing route");
    // Interrupt a wheel before release. A pending choice must never leak to the host.
    checkOutput(tick(Control::LB, {0,1}).value(), Action::None, Action::None, Wheel::Slots, 1);
    driver.setInterrupted(Interruption::Overlay, true);
    require(!tick() && host.paused(), "Overlay did not block gameplay");
    driver.setInterrupted(Interruption::Overlay, false);
    require(!tick() && host.paused(), "Unexpected automatic Resume");
}

std::int16_t quantize(float v) {
    return static_cast<std::int16_t>(std::lround(v * (v < 0 ? 32768.f : 32767.f)));
}
} // namespace

int main() try {
    std::ostringstream log;
    log << "source,controller_intent,session_output\n";
    XInputDriver x;
    trace(x, [&](Control button, Vec stick) {
        struct {
            std::uint16_t wButtons{};
            std::uint8_t bLeftTrigger{}, bRightTrigger{};
            std::int16_t sThumbLX{}, sThumbLY{}, sThumbRX{}, sThumbRY{};
        } raw;
        if (button != Control::Count) raw.wButtons = xinputMasks.at(index(button));
        raw.sThumbRX = quantize(stick.x);
        raw.sThumbRY = quantize(stick.y);
        return x.tickWithReader(dt, [&](std::uint32_t id) { return id == 2 ? decodeXInput(raw) : Pad{}; });
    }, "XInput_synthetic", log);
#ifdef PREY_INPUT_SDL
    DiagnosticSDL fixture(true);
    fixture.attach();
    SDLDriver sdl({}, ControllerProfile{}, SDLDriver::Discovery::VirtualOnly);
    auto* pad = SDL_GetGamepadJoystick(fixture.device);
    require(pad && SDL_IsJoystickVirtual(SDL_GetJoystickID(pad)), "Expected SDL fixture");
    for (int axisId : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER})
        require(SDL_SetJoystickVirtualAxis(pad, axisId, SDL_JOYSTICK_AXIS_MIN), "Trigger init failed");
    trace(sdl, [&](Control button, Vec stick) {
        for (std::size_t i = 0; i < index(Control::LT); ++i)
            require(SDL_SetJoystickVirtualButton(pad, sdlButtons[i], i == index(button)), "Button failed");
        require(SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX, quantize(stick.x)) &&
                SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY, quantize(-stick.y)), "Stick failed");
        SDL_UpdateGamepads();
        SDL_Event event{};
        while (SDL_PollEvent(&event)) sdl.handleEvent(event);
        return sdl.tick(dt);
    }, "SDL_virtual", log);
#endif
    std::cout << log.str();
    return 0;
} catch (const std::exception& error) {
    std::cerr << "Host route audit failed. " << error.what() << '\n';
    return 1;
}
