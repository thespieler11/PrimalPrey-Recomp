// Drive every original input and controller intent against the compiled sessions.
// The ledger is restricted to unquoted ASCII fields by the layout contract.
#include "xinput_pad.hpp"
#include "desktop_input.hpp"
#include "controller_prompts.hpp"
#ifdef PREY_INPUT_SDL
#include "diagnostic_sdl.hpp"
#include "sdl_desktop.hpp"
#include "sdl_pad.hpp"
#endif
#include <algorithm>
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

std::string desktopOutput(Frame frame) {
    if (frame.pressed.count() != 1 || frame.held != frame.pressed)
        throw std::runtime_error("expected one desktop edge and matching hold");
    // The ledger uses a direction for movement and look. Verify the digital
    // action agrees with the axis before using the common output check.
    const auto axis = [&](float value, Action negative, Action positive) {
        if (value == 0) return;
        const auto bit = index(value > 0 ? positive : negative);
        if (!frame.pressed[bit]) throw std::runtime_error("desktop axis and action disagree");
        frame.pressed.reset(bit);
    };
    axis(frame.movement.x, Action::Left, Action::Right);
    axis(frame.movement.y, Action::Backward, Action::Forward);
    axis(frame.lookDegrees.x, Action::LookLeft, Action::LookRight);
    axis(frame.lookDegrees.y, Action::LookDown, Action::LookUp);
    ControllerFrame result;
    result.gameplay = frame;
    return output(result);
}

Action checkDesktop(const std::string& original, const std::string& expected) {
    struct Input {
        const char* name;
        Control key;
#ifdef PREY_INPUT_SDL
        SDL_Scancode code;
#define KEY(name, key, code) {name, Control::key, SDL_SCANCODE_##code}
#else
#define KEY(name, key, code) {name, Control::key}
#endif
    };
    constexpr Input inputs[] = {
        KEY("w", W, W), KEY("a", A, A), KEY("s", S, S), KEY("d", D, D),
        KEY("up", ArrowUp, UP), KEY("down", ArrowDown, DOWN),
        KEY("left", ArrowLeft, LEFT), KEY("right", ArrowRight, RIGHT),
        KEY("lshift", Shift, LSHIFT), KEY("lctrl", Ctrl, LCTRL), KEY("return", Enter, RETURN),
        KEY("mouse1", Mouse1, UNKNOWN), KEY("mouse2", Mouse2, UNKNOWN),
        KEY("esc", Esc, ESCAPE), KEY("tab", Tab, TAB), KEY("f1", F1, F1),
        KEY("r", R, R), KEY("q", Q, Q), KEY("f", F, F), KEY("e", E, E),
        KEY("1", Digit1, 1), KEY("2", Digit2, 2), KEY("3", Digit3, 3), KEY("4", Digit4, 4),
        KEY("5", Digit5, 5), KEY("6", Digit6, 6), KEY("7", Digit7, 7), KEY("8", Digit8, 8),
        KEY("9", Digit9, 9), KEY("0", Digit0, 0),
        KEY("m", M, M), KEY("c", C, C), KEY("x", X, X), KEY("i", I, I),
        KEY("b", B, B), KEY("t", T, T), KEY("n", N, N)
    };
#undef KEY
    for (const auto& input : inputs) {
        if (original != input.name) continue;
        DesktopSession direct;
        direct.begin({});
        direct.update(dt);
        direct.button(input.key, true);
        const auto first = direct.update(dt);
        const auto actual = desktopOutput(first);
        if (actual != expected) throw std::runtime_error("desktop received " + actual);
#ifdef PREY_INPUT_SDL
        // Local values only. No event is posted to SDL or the system.
        SDLDesktopSession window(7);
        window.begin({}, 0);
        window.update(dt);
        SDL_Event event{};
        if (input.code == SDL_SCANCODE_UNKNOWN) {
            event.button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            event.button.windowID = 7;
            event.button.which = 1;
            event.button.button = original == "mouse1" ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
        } else {
            event.key.type = SDL_EVENT_KEY_DOWN;
            event.key.windowID = 7;
            event.key.scancode = input.code;
        }
        window.handleEvent(event);
        const auto result = desktopOutput(window.update(dt));
        if (result != expected) throw std::runtime_error("SDL desktop received " + result);
#endif
        for (std::size_t i = 0; i < first.pressed.size(); ++i)
            if (first.pressed[i]) return static_cast<Action>(i);
        throw std::runtime_error("no action for prompt lookup");
    }
    throw std::runtime_error("unrecognized original input");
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

// Follow the physical prompt and compare the resulting action with the
// original ledger. No controller or desktop input leaves the test process.
template<class Poll>
void checkPrompts(Action action, const std::string& expected, Device device, Poll poll) {
    for (bool remapped : {false, true}) {
        ControllerProfile profile;
        if (remapped) {
            profile.sticks.swapSticks = profile.sticks.invertStickY = true;
            profile.toggleWalk = profile.toggleCrouch = true;
            auto first = profile.bindings.begin(), wheel = first + firstSlot;
            std::rotate(first, first + 1, wheel);
            std::rotate(wheel, wheel + 1, profile.bindings.end());
        }
        ControllerSession session(device);
        session.setProfile(profile);
        Pad pad;
        pad.connected = true;
        const auto tick = [&] { return poll(session, pad); };
        tick();
        if (!session.resume()) throw std::runtime_error("prompt fixture could not Resume");
        tick();
        const auto prompts = gameplayPrompts(session.profile(), action);
        if (prompts.size() != 1) throw std::runtime_error("expected one physical prompt");
        const auto& p = prompts.front();
        if (p.button == Control::LT) pad.lt = 1;
        else if (p.button == Control::RT) pad.rt = 1;
        else if (p.button != Control::Count) pad.buttons.set(index(p.button));
        const bool radial = p.gesture == PromptGesture::WheelRelease;
        if (p.stick != PromptStick::None) {
            auto& stick = p.stick == PromptStick::Left ? pad.left : pad.right;
            stick = p.direction;
            if (radial) {
                if (!p.sector || p.sector > p.sectors) throw std::runtime_error("invalid wheel prompt");
                const float angle = 6.28318530718f * (p.sector - 1) / p.sectors;
                stick = {std::sin(angle), std::cos(angle)};
            }
        }
        auto frame = tick();
        if (radial || p.gesture == PromptGesture::Release) {
            if (frame.gameplay.pressed.any() || frame.highlight != p.sector)
                throw std::runtime_error("wrong highlight or early action");
            pad.buttons.reset();
            frame = tick();
        }
        if (output(frame) != expected) throw std::runtime_error("prompt led to the wrong output");
        if (action == Action::Walk || action == Action::Crouch) {
            pad.buttons.reset();
            pad.lt = pad.rt = 0;
            if (p.gesture != (remapped ? PromptGesture::Toggle : PromptGesture::Hold) ||
                tick().gameplay.held[index(action)] != remapped)
                throw std::runtime_error("wrong hold or toggle prompt");
        }
    }
}

// Approach every sector boundary from both sides, including the wrap at up.
// The release poll can drift across the boundary even when the preview was steady.
template<class Poll>
bool checkWheelEdges(Device device, Poll poll) {
    unsigned trials = 0, wrongPreviews = 0, wrongReleases = 0;
    for (bool swap : {false, true}) {
        ControllerProfile profile;
        profile.sticks.swapSticks = swap;
        if (swap) std::reverse(profile.bindings.begin() + firstSlot, profile.bindings.end());
        ControllerSession session(device);
        session.setProfile(profile);
        Pad pad;
        pad.connected = true;
        const auto tick = [&] { return poll(session, pad); };
        tick();
        if (!session.resume()) throw std::runtime_error("wheel fixture could not Resume");
        tick();
        auto& stick = swap ? pad.left : pad.right;
        for (bool slots : {true, false}) {
            const unsigned count = slots ? 10 : 5;
            const float step = 360.f / count;
            for (unsigned i = 0; i < count; ++i) {
                for (float sign : {-1.f, 1.f}) {
                    const auto point = [&](float pastEdge) {
                        const float degrees = i * step + sign * (.5f * step + pastEdge);
                        const float angle = degrees * (6.28318530718f / 360);
                        stick = {std::sin(angle), std::cos(angle)};
                    };
                    const unsigned adjacent = (i + (sign > 0 ? 1 : count - 1)) % count;
                    for (bool turn : {false, true}) {
                        ++trials;
                        pad.buttons.set(index(slots ? Control::LB : Control::RB));
                        point(-5);
                        if (tick().highlight != i + 1) throw std::runtime_error("wrong initial sector");
                        for (float wobble : {1.f, -1.f, 1.f, -1.f}) {
                            point(wobble);
                            const auto held = tick();
                            if (held.highlight != i + 1 || held.gameplay.pressed.any()) ++wrongPreviews;
                        }
                        if (turn) {
                            point(5);
                            if (tick().highlight != adjacent + 1) throw std::runtime_error("deliberate turn lost");
                        }
                        point(turn ? -1.f : 1.f);
                        pad.buttons.reset();
                        const auto action = profile.bindings[(slots ? firstSlot : firstExtra) + (turn ? adjacent : i)];
                        const auto release = tick().gameplay;
                        if (release.pressed.count() != 1 || !release.pressed[index(action)] || release.held.any())
                            ++wrongReleases;
                        stick = {};
                        if (tick().gameplay.pressed.any()) throw std::runtime_error("duplicate wheel action");
                    }
                }
            }
        }
    }
    std::cout << (device.backend == Backend::SDL3 ? "Virtual SDL" : "Synthetic XInput")
              << " wheel trials " << trials << ", wrong previews " << wrongPreviews
              << ", wrong releases " << wrongReleases << '\n';
    return !wrongPreviews && !wrongReleases;
}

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
            const auto action = checkDesktop(line.substr(0, start - 1), expected);
            const auto actual = output(perform(intent, slot, syntheticXInput));
            if (actual != expected) throw std::runtime_error("XInput received " + actual);
            checkPrompts(action, expected, slot, syntheticXInput);
#ifdef PREY_INPUT_SDL
            const auto other = output(perform(intent, instance, poll));
            if (other != expected) throw std::runtime_error("SDL received " + other);
            checkPrompts(action, expected, instance, poll);
#endif
        } catch (const std::exception& e) {
            std::cerr << line << " - " << e.what() << '\n';
            return 1;
        }
        ++count;
    }
    std::cout << count << " staged routes exercised via synthetic XInput and desktop";
#ifdef PREY_INPUT_SDL
    std::cout << ", SDL virtual gamepad and in-memory SDL desktop events";
#endif
    std::cout << "\n" << count * 2 << " default and remapped prompts followed per controller backend\n";
    bool edges = checkWheelEdges(slot, syntheticXInput);
#ifdef PREY_INPUT_SDL
    edges &= checkWheelEdges(instance, poll);
#endif
    return count == 37 && file.eof() && edges ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
