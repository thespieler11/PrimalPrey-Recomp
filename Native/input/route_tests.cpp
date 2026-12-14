// Drive every documented controller intent against the compiled session.
// The ledger is restricted to unquoted ASCII fields by the layout contract.
#include "xinput_pad.hpp"
#ifdef PREY_INPUT_SDL
#include "diagnostic_sdl.hpp"
#include "sdl_pad.hpp"
#endif
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace pp::input;

namespace {
constexpr Device slot{Backend::XInput, 0};
constexpr float dt = 1.f / 60;

std::string output(const ControllerFrame& frame) {
    const auto& g = frame.gameplay;
    if (frame.menu != MenuEvent::None || frame.wheel != Wheel::None || frame.highlight)
        throw std::runtime_error("unexpected menu or open wheel");
    const auto count = (g.movement.x != 0) + (g.movement.y != 0) +
                      (g.lookDegrees.x != 0) + (g.lookDegrees.y != 0);
    if (static_cast<std::size_t>(count) + g.pressed.count() != 1 || g.requestPause != g.pressed[index(Action::Pause)])
        throw std::runtime_error("expected exactly one output");
    if (g.movement.x) return g.movement.x > 0 ? "move.right" : "move.left";
    if (g.movement.y) return g.movement.y > 0 ? "move.up" : "move.down";
    if (g.lookDegrees.x) return g.lookDegrees.x > 0 ? "look.right" : "look.left";
    if (g.lookDegrees.y) return g.lookDegrees.y > 0 ? "look.up" : "look.down";
    // Compare named enum members even if the bit positions change.
    #define MATCH(action) if (g.pressed[index(Action::action)]) return #action
    MATCH(Walk); MATCH(Crouch); MATCH(Primary); MATCH(Secondary);
    MATCH(Mission); MATCH(Help); MATCH(Pause);
    MATCH(LegacyR); MATCH(LegacyQ); MATCH(LegacyF); MATCH(LegacyE); MATCH(LegacyM); MATCH(LegacyB);
    MATCH(Slot1); MATCH(Slot2); MATCH(Slot3); MATCH(Slot4); MATCH(Slot5);
    MATCH(Slot6); MATCH(Slot7); MATCH(Slot8); MATCH(Slot9); MATCH(Slot10);
    MATCH(LegacyC); MATCH(LegacyX); MATCH(LegacyI); MATCH(LegacyT); MATCH(LegacyN);
    #undef MATCH
    throw std::runtime_error("no action");
}

std::int16_t quantize(float value) {
    return static_cast<std::int16_t>(std::lround(value * (value < 0 ? 32768.f : 32767.f)));
}

ControllerFrame syntheticXInput(ControllerSession& session, const Pad& input) {
#ifdef _WIN32
    XINPUT_GAMEPAD raw{};
#else
    struct {
        std::uint16_t wButtons;
        std::uint8_t bLeftTrigger, bRightTrigger;
        std::int16_t sThumbLX, sThumbLY, sThumbRX, sThumbRY;
    } raw{};
#endif
    for (std::size_t i = 0; i < xinputMasks.size(); ++i)
        if (input.buttons[i]) raw.wButtons |= xinputMasks[i];
    raw.bLeftTrigger = input.lt ? 255 : 0;
    raw.bRightTrigger = input.rt ? 255 : 0;
    raw.sThumbLX = quantize(input.left.x);
    raw.sThumbLY = quantize(input.left.y);
    raw.sThumbRX = quantize(input.right.x);
    raw.sThumbRY = quantize(input.right.y);
    return session.update(slot, decodeXInput(raw), dt);
}

#ifdef PREY_INPUT_SDL
ControllerFrame virtualSDL(DiagnosticSDL& fixture, ControllerSession& session, const Pad& input) {
    auto* joystick = SDL_GetGamepadJoystick(fixture.device);
    if (!joystick || !SDL_IsJoystickVirtual(SDL_GetJoystickID(joystick)))
        throw std::runtime_error("Expected virtual gamepad");
    const Sint16 axes[] = {
        quantize(input.left.x), quantize(-input.left.y), quantize(input.right.x), quantize(-input.right.y),
        quantize(input.lt ? 1 : -1), quantize(input.rt ? 1 : -1)
    };
    static_assert(sizeof(axes) / sizeof(*axes) == SDL_GAMEPAD_AXIS_COUNT);
    for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i)
        if (!SDL_SetJoystickVirtualAxis(joystick, i, axes[i])) throw std::runtime_error(SDL_GetError());
    constexpr SDL_GamepadButton positions[] = {
        SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
        SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK,
        SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
        SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
        SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
        SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT
    };
    static_assert(sizeof(positions) / sizeof(*positions) == index(Control::LT));
    for (std::size_t i = 0; i < index(Control::LT); ++i)
        if (!SDL_SetJoystickVirtualButton(joystick, positions[i], input.buttons[i]))
            throw std::runtime_error(SDL_GetError());
    SDL_UpdateGamepads();
    return pollSDL(session, fixture.device, dt);
}
#endif

template<class Poll>
ControllerFrame perform(const std::string& intent, Device device, Poll poll) {
    ControllerSession session(device);
    Pad pad;
    pad.connected = true;
    const auto tick = [&] { return poll(session, pad); };
    tick();
    const struct { const char* name; Control control; } direct[] = {
        {"Left stick click", Control::L3}, {"Right stick click", Control::R3},
        {"A in gameplay", Control::South}, {"B", Control::East}, {"X", Control::West},
        {"Y", Control::North}, {"D-pad left", Control::Left}, {"D-pad right", Control::Right},
        {"D-pad up", Control::Up}, {"Start", Control::Start}, {"Select", Control::Back}
    };
    for (auto key : direct) {
        if (intent != key.name) continue;
        pad.buttons.set(index(key.control));
        const auto first = tick();
        if (key.control != Control::Back) return first;
        if (first.gameplay.pressed.any() || first.gameplay.held.any())
            throw std::runtime_error("Select fired before release");
        pad.buttons.reset();
        return tick();
    }
    if (intent == "RT shared primary") pad.rt = 1;
    else if (intent == "LT secondary") pad.lt = 1;
    else if (intent.rfind("Left stick ", 0) == 0 || intent.rfind("Right stick ", 0) == 0) {
        Vec& stick = intent.front() == 'L' ? pad.left : pad.right;
        const auto direction = intent.substr(intent.rfind(' ') + 1);
        if (direction == "up") stick.y = 1;
        else if (direction == "down") stick.y = -1;
        else if (direction == "left") stick.x = -1;
        else if (direction == "right") stick.x = 1;
        else throw std::runtime_error("unknown stick direction");
    } else if (intent.rfind("LB held + radial slot ", 0) == 0 ||
               intent.rfind("RB held + radial slot ", 0) == 0) {
        const bool slots = intent.front() == 'L';
        const auto choice = std::stoul(intent.substr(intent.rfind(' ') + 1));
        const float angle = 6.28318530718f * static_cast<float>(choice - 1) / (slots ? 10 : 5);
        pad.buttons.set(index(slots ? Control::LB : Control::RB));
        pad.right = {std::sin(angle), std::cos(angle)};
        const auto held = tick();
        if (held.highlight != choice || held.wheel != (slots ? Wheel::Slots : Wheel::Extras) ||
            held.gameplay.pressed.any()) throw std::runtime_error("incorrect wheel preview");
        pad.buttons.reset();
    } else throw std::runtime_error("unknown controller intent");
    return tick();
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    std::ifstream file(argv[1]);
    std::string line;
    if (!std::getline(file, line)) return 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != "original_input,controller_intent,native_status,session_output") return 1;
#ifdef PREY_INPUT_SDL
    DiagnosticSDL fixture;
    fixture.attach();
    const Device instance{Backend::SDL3, fixture.virtualId};
    const auto poll = [&](ControllerSession& session, const Pad& pad) {
        return virtualSDL(fixture, session, pad);
    };
#endif
    unsigned count = 0;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        try {
            const auto start = line.find(',') + 1;
            const auto intent = line.substr(start, line.find(',', start) - start);
            const auto expected = line.substr(line.rfind(',') + 1);
            const auto actual = output(perform(intent, slot, syntheticXInput));
            if (actual != expected) throw std::runtime_error("XInput received " + actual);
#ifdef PREY_INPUT_SDL
            const auto other = output(perform(intent, instance, poll));
            if (other != expected) throw std::runtime_error("SDL received " + other);
#endif
        } catch (const std::exception& e) {
            std::cerr << line << " - " << e.what() << '\n';
            return 1;
        }
        ++count;
    }
    std::cout << count << " staged routes exercised via synthetic XInput";
#ifdef PREY_INPUT_SDL
    std::cout << " and SDL virtual gamepad";
#endif
    std::cout << '\n';
    return count == 37 && file.eof() ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
