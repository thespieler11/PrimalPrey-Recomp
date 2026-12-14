#include "input.hpp"
#include "desktop_input.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include "xinput_pad.hpp"
#ifdef PREY_INPUT_SDL
#include "sdl_pad.hpp"
#include "sdl_desktop.hpp"
#endif

using namespace pp::input;

namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; \
    std::cerr << "Line " << __LINE__ << ": " #expr "\n"; } } while (false)

bool closeEnough(float a, float b) { return std::abs(a - b) < .0001f; }
bool idle(const Frame& f) {
    return f.held.none() && f.pressed.none() && !f.movement.x && !f.movement.y &&
           !f.lookDegrees.x && !f.lookDegrees.y;
}

void ranges() {
    CHECK(axis(-32768) == -1 && axis(32767) == 1 && axis(0) == 0);
    CHECK(radial({0, 0}, 0).x == 0);
    CHECK(radial({.12f, .16f}, .2f).y == 0);
    CHECK(closeEnough(radial({.6f, 0}, .2f).x, .5f));
    CHECK(closeEnough(radial({1, -1}, .2f).y, -.70710678f));
    for (int x = -20; x <= 20; ++x) {
        for (int y = -20; y <= 20; ++y) {
            Vec v = radial({x / 20.f, y / 20.f}, .16f);
            CHECK(std::hypot(v.x, v.y) <= 1.00001f);
            CHECK(closeEnough(v.x * y, v.y * x));
        }
    }
    Profile bad;
    bad.lookDeadzone = std::numeric_limits<float>::quiet_NaN();
    try { Mapper m(bad); CHECK(false); } catch (const std::invalid_argument&) {}
    bad = Profile{};
    bad.bindings[0] = Action::Count;
    try { Mapper m(bad); CHECK(false); } catch (const std::invalid_argument&) {}
}

void curves() {
    for (const auto curve : {StickCurve::Linear, StickCurve::Quadratic, StickCurve::Cubic}) {
        for (const float deadzone : {0.f, .16f, .2f, .95f}) {
            float previous = 0;
            for (int step = 0; step <= 1100; ++step) {
                const float r = step / 1000.f;
                const Vec v = radial({.6f * r, -.8f * r}, deadzone, curve);
                const auto amount = r <= deadzone ? 0.f : r >= 1 ? 1.f : (r - deadzone) / (1 - deadzone);
                const float expected = std::pow(amount, float(index(curve) + 1));
                CHECK(closeEnough(v.x, .6f * expected) && closeEnough(v.y, -.8f * expected));
                CHECK(v.x + .00001f >= previous);
                previous = v.x;
            }
        }
    }
    for (int invalid : {-1, 3}) {
        Profile bad;
        bad.moveCurve = static_cast<StickCurve>(invalid);
        try { Mapper m(bad); CHECK(false); } catch (const std::invalid_argument&) {}
    }
    Profile profile;
    profile.moveCurve = StickCurve::Cubic;
    profile.lookCurve = StickCurve::Quadratic;
    profile.swapSticks = profile.invertStickY = true;
    Mapper mapper(profile);
    Menu menu(profile);
    Sample s;
    s.pad.connected = true;
    mapper.update(s, 0);
    menu.update(s, 0);
    s.pad.right.x = .6f;
    s.pad.left.y = .58f;
    const auto frame = mapper.update(s, .01f);
    CHECK(closeEnough(frame.movement.x, .125f) && closeEnough(frame.lookDegrees.y, -.30f));
    CHECK(menu.update(s, .01f) == MenuEvent::Right); // linear even with cubic gameplay
    profile.yawPerSecond = profile.pitchPerSecond = 0;
    Mapper muted(profile);
    s.pad.right = {};
    CHECK(idle(muted.update(s, .01f)) && !muted.armed()); // zero speed is not centered
}

void adapters() {
#ifdef _WIN32
    XINPUT_GAMEPAD raw{};
#else
    struct {
        std::uint16_t wButtons;
        std::uint8_t bLeftTrigger, bRightTrigger;
        std::int16_t sThumbLX, sThumbLY, sThumbRX, sThumbRY;
    } raw{};
#endif
    raw.sThumbLX = -32768;
    raw.sThumbRY = 32767;
    raw.bRightTrigger = 255;
    raw.wButtons = 0x1018; // A, D-pad right and Start
    Pad p = decodeXInput(raw);
    CHECK(p.connected && p.left.x == -1 && p.right.y == 1 && p.rt == 1 && !p.lt);
    CHECK(p.buttons.count() == 3 && p.buttons[index(Control::South)] &&
          p.buttons[index(Control::Right)] && p.buttons[index(Control::Start)]);
#ifdef _WIN32
    CHECK(!readXInput(XUSER_MAX_COUNT).connected); // rejected before any OS call
#endif
#ifdef PREY_INPUT_SDL
    CHECK(!readSDL(nullptr).connected);
    {
        const Device device{Backend::SDL3, 1};
        ControllerSession session(device);
        Pad connected;
        connected.connected = true;
        session.update(device, connected, 0);
        SDL_Event event{};
        event.gbutton.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        event.gbutton.which = 2;
        event.gbutton.button = SDL_GAMEPAD_BUTTON_START;
        CHECK(!handleSDLInputEvent(session, event));
        event.gbutton.which = 1;
        event.gbutton.button = SDL_GAMEPAD_BUTTON_GUIDE;
        CHECK(!handleSDLInputEvent(session, event));
        CHECK(session.update(device, connected, 0).gameplay.pressed.none());
        event.gbutton.button = SDL_GAMEPAD_BUTTON_BACK;
        CHECK(!handleSDLInputEvent(session, event));
        event.gdevice.type = SDL_EVENT_GAMEPAD_REMAPPED;
        event.gdevice.which = 1;
        CHECK(handleSDLInputEvent(session, event) && session.paused() && !session.selected());
        session.select(device);
        session.update(device, connected, 0);
        CHECK(session.resume());
        session.update(device, connected, 0);
        CHECK(session.update(device, connected, 0).gameplay.pressed.none());
    }
    for (const auto type : {SDL_EVENT_GAMEPAD_REMOVED, SDL_EVENT_GAMEPAD_REMAPPED,
                            SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED}) {
        ControllerSession xinput({Backend::XInput, 1}), sdl({Backend::SDL3, 1});
        SDL_Event event{};
        event.gdevice.which = 1;
        event.gdevice.type = SDL_EVENT_GAMEPAD_ADDED;
        CHECK(!handleSDLDeviceEvent(sdl, event));
        event.gdevice.type = type;
        CHECK(!handleSDLDeviceEvent(xinput, event) && !xinput.paused());
        event.gdevice.which = 2;
        CHECK(!handleSDLDeviceEvent(sdl, event) && !sdl.paused());
        event.gdevice.which = 1;
        CHECK(handleSDLDeviceEvent(sdl, event) && sdl.paused() && !sdl.selected());
        CHECK(!handleSDLDeviceEvent(sdl, event) && !sdl.resume());
    }
    const auto pad = decodeSDL([](SDL_GamepadAxis a) -> Sint16 {
        switch (a) {
        case SDL_GAMEPAD_AXIS_LEFTX:
        case SDL_GAMEPAD_AXIS_RIGHTY: return -32768;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: return 32767;
        default: return 0;
        }
    }, [](SDL_GamepadButton b) {
        return b == SDL_GAMEPAD_BUTTON_SOUTH || b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT ||
               b == SDL_GAMEPAD_BUTTON_START;
    });
    CHECK(pad.connected && pad.left.x == -1 && pad.right.y == 1 && pad.rt == 1 && !pad.lt);
    CHECK(pad.buttons == p.buttons);
#endif
    constexpr Control bits[] = {
        Control::Up, Control::Down, Control::Left, Control::Right,
        Control::Start, Control::Back, Control::L3, Control::R3, Control::LB, Control::RB,
        Control::Count, Control::Count, // reserved bits must never become commands
        Control::South, Control::East, Control::West, Control::North
    };
#ifdef PREY_INPUT_SDL
    constexpr SDL_GamepadButton sdlBits[] = {
        SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
        SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
        SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK,
        SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
        SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
        SDL_GAMEPAD_BUTTON_GUIDE, SDL_GAMEPAD_BUTTON_MISC1,
        SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
        SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH
    };
#endif
    for (unsigned mask = 0; mask <= 0xffff; ++mask) {
        raw.wButtons = static_cast<std::uint16_t>(mask);
        Buttons expected;
        for (unsigned bit = 0; bit < 16; ++bit)
            if ((mask & (1u << bit)) && bits[bit] != Control::Count)
                expected.set(index(bits[bit]));
        CHECK(decodeXInput(raw).buttons == expected);
#ifdef PREY_INPUT_SDL
        const auto other = decodeSDL([](SDL_GamepadAxis) -> Sint16 { return 0; },
            [&](SDL_GamepadButton b) {
                for (unsigned bit = 0; bit < 16; ++bit)
                    if (sdlBits[bit] == b) return (mask & (1u << bit)) != 0;
                return false;
            });
        CHECK(other.buttons == expected);
#endif
    }
    // For each backend the first representable value at or above a
    // threshold is inclusive. Four decimals can hide the difference.
    const auto checkThresholds = [](Device device, auto read, int press, int release) {
        ControllerSession session(device);
        const auto step = [&](int value) {
            return session.update(device, read(value), .02f).gameplay;
        };
        CHECK(idle(step(0)));
        CHECK(idle(step(press - 1)));
        const auto first = step(press);
        CHECK(first.pressed.count() == 2 && first.held == first.pressed);
        const auto held = step(release);
        CHECK(held.held == first.held && held.pressed.none());
        CHECK(idle(step(release - 1)));
    };
    raw.wButtons = 0;
    raw.sThumbLX = raw.sThumbRY = 0;
    checkThresholds({Backend::XInput, 0}, [&](int value) {
        raw.bLeftTrigger = raw.bRightTrigger = static_cast<std::uint8_t>(value);
        return decodeXInput(raw);
    }, 141, 102); // 102 / 255 = .40
#ifdef PREY_INPUT_SDL
    checkThresholds({Backend::SDL3, 1}, [](int value) {
        return decodeSDL([value](SDL_GamepadAxis a) -> Sint16 {
            return a == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || a == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER
                ? static_cast<Sint16>(value) : 0;
        }, [](SDL_GamepadButton) { return false; });
    }, 18022, 13107); // 13106 / 32767 < .40 < 13107 / 32767
#endif
    for (int n = 0; n <= 255; ++n) {
        raw.bLeftTrigger = static_cast<std::uint8_t>(n);
        raw.bRightTrigger = static_cast<std::uint8_t>(255 - n);
        const auto x = decodeXInput(raw);
        CHECK(closeEnough(x.lt, n / 255.f) && closeEnough(x.rt, (255 - n) / 255.f));
#ifdef PREY_INPUT_SDL
        const auto other = decodeSDL([n](SDL_GamepadAxis a) -> Sint16 {
            if (a == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) return Sint16(n * 32767 / 255);
            if (a == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) return Sint16((255 - n) * 32767 / 255);
            return 0;
        }, [](SDL_GamepadButton) { return false; });
        CHECK(closeEnough(x.lt, other.lt) && closeEnough(x.rt, other.rt));
#endif
    }
}

void analogAndDesktop() {
    Profile profile;
    profile.invertMouseY = true;
    Sample s;
    s.pad.connected = true;
    Mapper m(profile);
    CHECK(idle(m.update(s, 0)));
    s.pad.left = {.6f, 0};
    s.pad.right = {0, 1};
    s.mouse = {10, 5};
    Frame f = m.update(s, .01f);
    CHECK(closeEnough(f.movement.x, .5f));
    CHECK(closeEnough(f.lookDegrees.x, .8f) && closeEnough(f.lookDegrees.y, .8f));
    s.mouse = {};
    s.desktop.set(index(Control::W)).set(index(Control::A));
    f = m.update(s, 3);
    CHECK(closeEnough(f.movement.x, -.70710678f) && closeEnough(f.movement.y, .70710678f));
    CHECK(closeEnough(f.lookDegrees.y, 6));
    const auto turn = [](int hz) {
        Sample s;
        s.pad.connected = true;
        Mapper m;
        m.update(s, 0);
        s.pad.right.x = 1;
        float degrees = 0;
        for (int i = 0; i < hz; ++i) degrees += m.update(s, 1.f / hz).lookDegrees.x;
        return degrees;
    };
    CHECK(closeEnough(turn(30), 180) && closeEnough(turn(60), turn(144)));
    profile.swapSticks = profile.invertStickY = true;
    Mapper swapped(profile);
    s = {};
    s.pad.connected = true;
    swapped.update(s, 0);
    s.pad.left.y = 1;
    s.pad.right.x = 1;
    f = swapped.update(s, .01f);
    CHECK(f.movement.x == 1 && closeEnough(f.lookDegrees.y, -1.2f));
}

void desktopEvents() {
    DesktopSession input;
    auto tick = [&] { return input.update(.01f); };
    auto tap = [&](Control key) { input.button(key, true); input.button(key, false); };
    input.motion(100, -100);
    tap(Control::Esc);
    CHECK(!input.active() && !tick().requestPause);
    Buttons held;
    held.set(index(Control::Enter)).set(index(Control::Start));
    input.begin(held);
    CHECK(idle(tick()) && !input.armed());
    input.motion(500, 500);
    input.button(Control::Enter, false);
    CHECK(idle(tick()) && input.armed());
    // Neither a controller control nor a stale key repeat can create input.
    for (std::size_t i = 0; i < index(Control::W); ++i)
        input.button(static_cast<Control>(i), true);
    tap(Control::Count);
    input.button(Control::Shift, true, true);
    auto f = tick();
    CHECK(idle(f) && !f.requestPause && input.active());

    tap(Control::Tab);
    tap(Control::F1);
    tap(Control::Mouse2);
    f = tick();
    CHECK(f.pressed.count() == 3 && f.held.none() && f.pressed[index(Action::Mission)] &&
          f.pressed[index(Action::Help)] && f.pressed[index(Action::Secondary)]);
    CHECK(idle(tick()));
    input.button(Control::Enter, true);
    CHECK(tick().pressed[index(Action::Primary)]);
    input.button(Control::Mouse1, true);
    input.button(Control::Enter, false);
    f = tick();
    CHECK(f.pressed.none() && f.held[index(Action::Primary)]);
    input.button(Control::Mouse1, false);
    tap(Control::Enter);
    f = tick();
    CHECK(f.pressed[index(Action::Primary)] && f.held.none());

    input.button(Control::Shift, true);
    CHECK(tick().held[index(Action::Walk)]);
    input.button(Control::Shift, true, true);
    input.button(Control::Shift, true);
    input.button(Control::Shift, false);
    f = tick();
    CHECK(f.pressed.none() && f.held[index(Action::Walk)]);
    input.button(Control::Ctrl, true);
    CHECK(tick().held[index(Action::Crouch)]);
    input.button(Control::Ctrl, false);
    CHECK(!tick().held[index(Action::Crouch)]);
    input.motion(20, 30);
    tap(Control::Mouse1);
    tap(Control::Esc);
    f = tick();
    CHECK(f.requestPause && f.pressed.count() == 1 && f.pressed[index(Action::Pause)] &&
          !f.lookDegrees.x && !f.lookDegrees.y && !input.active());
    tap(Control::Tab);
    input.motion(100, 100);
    CHECK(idle(tick()));
    input.begin({});
    CHECK(idle(tick()) && idle(tick()));
    input.motion(40, 25);
    tap(Control::Mouse2);
    input.stop();
    input.begin({});
    CHECK(idle(tick()) && idle(tick()));
}

void originalDesktopKeys() {
    // All additional keys can be held on entry or tapped between ticks.
    Buttons legacy;
    for (auto i = index(Control::R); i < index(Control::Count); ++i) legacy.set(i);
    DesktopSession input;
    input.begin(legacy);
    CHECK(idle(input.update(0)) && !input.armed());
    for (auto i = index(Control::R); i < index(Control::Count); ++i)
        input.button(static_cast<Control>(i), false);
    CHECK(idle(input.update(0)) && input.armed());
    for (auto i = index(Control::R); i < index(Control::Count); ++i) {
        const auto key = static_cast<Control>(i);
        input.button(key, true);
        input.button(key, false);
    }
    const auto taps = input.update(0);
    CHECK(taps.pressed.count() == 21 && taps.held.none() && idle(input.update(0)));
    input.button(Control::Digit0, true);
    input.button(Control::N, true);
    input.button(Control::Esc, true);
    const auto pause = input.update(0);
    CHECK(pause.requestPause && pause.pressed.count() == 1 && pause.pressed[index(Action::Pause)]);

    // A shared remap stays down until the final alias releases.
    DesktopProfile custom;
    custom.mapping.bindings[index(Control::N)] = Action::Slot10;
    DesktopSession shared(custom);
    shared.begin({});
    shared.update(0);
    shared.button(Control::Digit0, true);
    CHECK(shared.update(0).pressed[index(Action::Slot10)]);
    shared.button(Control::N, true);
    shared.button(Control::Digit0, false);
    const auto held = shared.update(0);
    CHECK(held.pressed.none() && held.held.count() == 1 && held.held[index(Action::Slot10)]);
    shared.button(Control::N, false);
    CHECK(idle(shared.update(0)));

    Mapper mapper;
    Sample sample;
    sample.pad.connected = true;
    mapper.update(sample, 0);
    sample.pad.buttons = legacy;
    sample.desktop.set(index(Control::Back)).set(index(Control::Start));
    const auto crossed = mapper.update(sample, 0);
    CHECK(idle(crossed) && !crossed.requestPause && mapper.neutral());
}

void desktopRecovery() {
    DesktopProfile profile;
    profile.mapping.bindings[index(Control::F1)] = Action::Settings;
    DesktopSession input(profile);
    unsigned trials = 0, missed = 0;
    for (auto held = index(Control::W); held < index(Control::Count); ++held) {
        for (auto key : {Control::Esc, Control::F1}) {
            Buttons entry;
            entry.set(held).set(index(key));
            input.begin(entry);
            input.button(key, true); // duplicate down from entry
            CHECK(idle(input.update(0)) && !input.armed() && input.active());
            input.button(key, false);
            input.button(key, true, true); // stale repeat
            input.motion(5, 6);
            input.button(Control::Tab, true);
            input.button(key, true);
            input.button(key, false);
            const auto f = input.update(.01f);
            ++trials;
            if (!f.requestPause || f.pressed.count() != 1 || f.held != f.pressed ||
                !f.pressed[index(key == Control::Esc ? Action::Pause : Action::Settings)] ||
                f.movement.x || f.movement.y || f.lookDegrees.x || f.lookDegrees.y || input.active()) ++missed;
        }
    }
    std::cout << "Desktop recovery: " << trials << " trials, " << missed << " missed shortcuts\n";
    CHECK(trials == 74 && !missed);
    for (auto first : {Control::F1, Control::Esc}) {
        input.begin({});
        input.button(first, true);
        input.button(first == Control::F1 ? Control::Esc : Control::F1, true);
        const auto both = input.update(0);
        CHECK(both.requestPause && both.pressed.count() == 1 && both.pressed[index(Action::Settings)]);
    }
    input.begin({});
    input.button(Control::Esc, true);
    input.stop();
    input.begin({});
    CHECK(idle(input.update(0)) && input.armed());
}

void desktopLook() {
    DesktopProfile p;
    p.mapping.mouseDegreesPerCount = .25f;
    p.mapping.mousePitchDegreesPerCount = .5f;
    p.mapping.invertMouseY = true;
    p.toggleCrouch = true;
    p.toggleWalk = false;
    p.mapping.bindings[index(Control::F1)] = Action::Settings;
    for (const int hz : {30, 60, 120, 240}) {
        DesktopSession input(p);
        input.begin({});
        CHECK(idle(input.update(0)) && input.armed());
        input.button(Control::ArrowRight, true);
        input.button(Control::ArrowUp, true);
        input.motion(2000000000, -2000000000);
        input.motion(8, 6);
        input.motion(-2000000000, 2000000000);
        Vec total;
        for (int i = 0; i < hz; ++i) {
            const auto f = input.update(1.f / hz);
            total.x += f.lookDegrees.x;
            total.y += f.lookDegrees.y;
        }
        CHECK(closeEnough(total.x, 182) && closeEnough(total.y, 117));
        input.button(Control::ArrowLeft, true);
        input.button(Control::ArrowDown, true);
        const auto canceled = input.update(.01f);
        CHECK(!canceled.lookDegrees.x && !canceled.lookDegrees.y);
        input.button(Control::ArrowRight, false);
        input.button(Control::ArrowUp, false);
        const auto capped = input.update(1.f);
        CHECK(closeEnough(capped.lookDegrees.x, -9) && closeEnough(capped.lookDegrees.y, -6));
        input.button(Control::Ctrl, true);
        input.button(Control::Ctrl, false);
        input.button(Control::Shift, true);
        input.button(Control::Shift, false);
        const auto toggled = input.update(0);
        CHECK(toggled.held[index(Action::Crouch)] && !toggled.held[index(Action::Walk)]);
        input.button(Control::F1, true);
        input.button(Control::F1, false);
        const auto settings = input.update(0);
        CHECK(settings.requestPause && settings.pressed[index(Action::Settings)] && !input.active());
    }
    for (float bad : {-1.f, 11.f, std::numeric_limits<float>::quiet_NaN()}) {
        p.mapping.mousePitchDegreesPerCount = bad;
        try { DesktopSession input(p); CHECK(false); } catch (const std::invalid_argument&) {}
    }
    p.mapping.mousePitchDegreesPerCount.reset();
    p.mapping.bindings[index(Control::Esc)] = Action::None;
    try { DesktopSession input(p); CHECK(false); } catch (const std::invalid_argument&) {}
}

#ifdef PREY_INPUT_SDL
void desktopWindow() {
    // These event values stay in process. Never enqueue input or open a window.
    try { SDLDesktopSession invalid(0); CHECK(false); } catch (const std::invalid_argument&) {}
    SDLDesktopSession input(7);
    auto tick = [&] { return input.update(.01f); };
    auto key = [&](SDL_Scancode code, bool down, SDL_WindowID id = 7, bool repeat = false) {
        SDL_Event e{};
        e.key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.scancode = code;
        e.key.repeat = repeat;
        e.key.windowID = id;
        input.handleEvent(e);
    };
    auto button = [&](bool down, SDL_WindowID id = 7, SDL_MouseID source = 1) {
        SDL_Event e{};
        e.button.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.windowID = id;
        e.button.which = source;
        input.handleEvent(e);
    };
    SDLDesktopSession::Keys held;
    held.set(SDL_SCANCODE_LCTRL).set(SDL_SCANCODE_RCTRL);
    input.begin(held, SDL_BUTTON_LMASK);
    key(SDL_SCANCODE_RCTRL, false);
    button(false, 8);
    CHECK(idle(tick()) && !input.armed());
    button(false);
    CHECK(idle(tick()) && !input.armed());
    key(SDL_SCANCODE_LCTRL, false);
    CHECK(idle(tick()) && input.armed());
    key(SDL_SCANCODE_ESCAPE, true, 9);
    key(SDL_SCANCODE_LSHIFT, true, 7, true);
    button(true, 7, SDL_TOUCH_MOUSEID);
    button(true, 7, SDL_PEN_MOUSEID);
    button(true, 0);
    SDL_Event e{};
    e.gbutton.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    for (auto pad : {SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START}) {
        e.gbutton.button = pad;
        input.handleEvent(e);
    }
    CHECK(idle(tick()) && input.active());
    e = {};
    e.motion.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.xrel = .25f;
    e.motion.yrel = -.5f;
    e.motion.windowID = 8;
    input.handleEvent(e);
    e.motion.windowID = 7;
    e.motion.which = SDL_TOUCH_MOUSEID;
    input.handleEvent(e);
    e.motion.which = 1;
    for (int i = 0; i < 4; ++i) input.handleEvent(e);
    e.motion.yrel = std::numeric_limits<float>::infinity();
    input.handleEvent(e);
    const auto look = tick().lookDegrees;
    CHECK(closeEnough(look.x, .08f) && closeEnough(look.y, .16f) && idle(tick()));
    key(SDL_SCANCODE_RETURN, true);
    key(SDL_SCANCODE_KP_ENTER, true);
    CHECK(tick().pressed[index(Action::Primary)]);
    key(SDL_SCANCODE_RETURN, false);
    button(true);
    key(SDL_SCANCODE_KP_ENTER, false);
    auto f = tick();
    CHECK(f.held[index(Action::Primary)] && !f.pressed.any());
    button(false);
    CHECK(idle(tick()));
    key(SDL_SCANCODE_W, true);
    CHECK(tick().movement.y == 1);
    input.stop();
    key(SDL_SCANCODE_W, true);
    input.begin({}, 0);
    CHECK(idle(tick()) && idle(tick()));
    held.reset();
    held.set(SDL_SCANCODE_N).set(SDL_SCANCODE_0);
    input.begin(held, 0);
    key(SDL_SCANCODE_N, false);
    key(SDL_SCANCODE_0, false, 8);
    CHECK(idle(tick()) && !input.armed());
    key(SDL_SCANCODE_0, false);
    CHECK(idle(tick()) && input.armed());
    key(SDL_SCANCODE_N, true, 7, true);
    key(SDL_SCANCODE_0, true, 8);
    CHECK(idle(tick()));
    key(SDL_SCANCODE_N, true);
    key(SDL_SCANCODE_N, false);
    key(SDL_SCANCODE_0, true);
    key(SDL_SCANCODE_0, false);
    f = tick();
    CHECK(f.pressed.count() == 2 && f.pressed[index(Action::LegacyN)] &&
          f.pressed[index(Action::Slot10)] && f.held.none() && idle(tick()));
    key(SDL_SCANCODE_ESCAPE, true);
    key(SDL_SCANCODE_ESCAPE, false);
    CHECK(tick().requestPause && !input.active());
    held.reset();
    held.set(SDL_SCANCODE_ESCAPE);
    input.begin(held, SDL_BUTTON_LMASK);
    key(SDL_SCANCODE_ESCAPE, false, 8);
    key(SDL_SCANCODE_ESCAPE, true);
    CHECK(idle(tick()) && !input.armed() && input.active());
    key(SDL_SCANCODE_ESCAPE, false);
    key(SDL_SCANCODE_ESCAPE, true, 7, true);
    key(SDL_SCANCODE_ESCAPE, true, 8);
    CHECK(idle(tick()) && !input.armed() && input.active());
    key(SDL_SCANCODE_ESCAPE, true);
    key(SDL_SCANCODE_ESCAPE, false);
    f = tick();
    CHECK(f.requestPause && f.pressed.count() == 1 && f.pressed[index(Action::Pause)] && !input.active());
    std::cout << "SDL desktop ignored repeats and other windows, then paused with the mouse held\n";
}
#endif

void edgesAndRemap() {
    Profile profile;
    profile.bindings[index(Control::South)] = Action::Mission;
    profile.bindings[index(Control::Back)] = Action::None;
    Mapper m(profile);
    Sample s;
    s.pad.connected = true;
    m.update(s, 0);
    s.pad.buttons.set(index(Control::Back));
    CHECK(idle(m.update(s, 0)));
    s.pad.buttons.set(index(Control::South));
    CHECK(m.update(s, 0).pressed[index(Action::Mission)]);
    s.desktop.set(index(Control::Tab));
    CHECK(m.update(s, 0).pressed.none());
    s.pad.buttons.reset();
    CHECK(m.update(s, 0).held[index(Action::Mission)]);
    s.desktop.reset();
    s.pad.rt = .54f;
    CHECK(idle(m.update(s, 0)));
    s.pad.rt = .55f;
    CHECK(m.update(s, 0).pressed[index(Action::Primary)]);
    s.pad.rt = .41f;
    s.pad.lt = 1;
    Frame f = m.update(s, 0);
    CHECK(f.held.count() == 2 && f.pressed.count() == 1 && f.pressed[index(Action::Secondary)]);
    s.pad.rt = .39f;
    s.pad.lt = 0;
    CHECK(idle(m.update(s, 0)));
}

void transitions() {
    Mapper m;
    Sample s;
    s.desktop.set(index(Control::W));
    CHECK(idle(m.update(s, 0)));
    s.desktop.reset();
    m.update(s, 0);
    s.desktop.set(index(Control::W));
    CHECK(m.update(s, 0).movement.y == 1);
    s.focused = false;
    Frame f = m.update(s, 0);
    CHECK(f.requestPause && idle(f));
    CHECK(!m.update(s, 0).requestPause);
    s.focused = true;
    s.mouse.x = 42;
    CHECK(idle(m.update(s, 0)));
    s.desktop.reset();
    CHECK(idle(m.update(s, 0)));
    s.mouse = {};
    s.pad.connected = true;
    s.pad.rt = .5f;
    CHECK(idle(m.update(s, 0)));
    s.pad.rt = 1;
    CHECK(idle(m.update(s, 0)));
    s.pad.rt = 0;
    m.update(s, 0);
    s.pad.rt = 1;
    CHECK(m.update(s, 0).pressed[index(Action::Primary)]);
    s.pad.connected = false;
    f = m.update(s, 0);
    CHECK(f.requestPause && idle(f));
    CHECK(idle(m.update(s, 0)));
    s.desktop.set(index(Control::Esc)).set(index(Control::W));
    f = m.update(s, 0);
    CHECK(f.requestPause && f.pressed.count() == 1 && f.pressed[index(Action::Pause)]);
    CHECK(!f.movement.y && idle(m.update(s, 0)));
    s.desktop.reset();
    s.pad = {};
    s.pad.connected = true;
    m.update(s, 0);
    s.pad.buttons.set(index(Control::Down));
    f = m.update(s, 0);
    CHECK(f.requestPause && f.pressed[index(Action::Settings)]);
    m.reset();
    CHECK(idle(m.update(s, 0)));
}
void menuRepeatTiming() {
    for (int hz : {30, 60, 90, 120, 144, 165, 240}) {
        Menu menu;
        Sample s;
        s.pad.connected = true;
        menu.update(s, 0);
        s.pad.buttons.set(index(Control::Down));
        CHECK(menu.update(s, 0) == MenuEvent::Down);
        int repeats = 0, nextMs = 350, wrong = 0;
        for (int i = 1; i <= 3 * hz; ++i) {
            const bool due = 1000 * i >= nextMs * hz;
            if (due) nextMs += 100;
            const auto event = menu.update(s, 1.f / hz);
            if (event != (due ? MenuEvent::Down : MenuEvent::None)) ++wrong;
            if (event == MenuEvent::Down) ++repeats;
        }
        std::cout << hz << " Hz, " << repeats << " repeats in three seconds, "
                  << wrong << " mismatched polls\n";
        CHECK(repeats == 27 && !wrong);
    }
    Menu menu;
    Sample s;
    menu.update(s, 0);
    s.desktop.set(index(Control::ArrowLeft));
    CHECK(menu.update(s, 0) == MenuEvent::Left);
    int elapsed = 0, due = 350, wrong = 0;
    for (int cycle = 0; cycle < 40; ++cycle) {
        for (int ms : {11, 19, 25, 13}) {
            elapsed += ms;
            const bool repeat = elapsed >= due;
            if (repeat) due += 100;
            if (menu.update(s, ms / 1000.f) != (repeat ? MenuEvent::Left : MenuEvent::None)) ++wrong;
        }
    }
    CHECK(wrong == 0);
    CHECK(menu.update(s, 2) == MenuEvent::Left); // one repeat, no backlog
    for (float dt : {0.f, -1.f, std::numeric_limits<float>::infinity(), .09f})
        CHECK(menu.update(s, dt) == MenuEvent::None);
    CHECK(menu.update(s, .01f) == MenuEvent::Left);
}

void menuStickNoise() {
    for (bool swap : {false, true}) {
        StickSettings tuning;
        tuning.swapSticks = swap;
        tuning.moveDeadzone = 0;
        Menu menu(tuning);
        Sample s;
        s.pad.connected = true;
        menu.update(s, 0);
        auto& stick = swap ? s.pad.right : s.pad.left;
        const auto tick = [&](float x, float y) {
            stick = {x, y};
            return menu.update(s, .005f);
        };
        CHECK(tick(0, .51f) == MenuEvent::Up);
        int extra = 0;
        for (int i = 0; i < 20; ++i) {
            if (tick(0, i % 2 ? .51f : .49f) != MenuEvent::None) ++extra;
            if (tick(i % 2 ? .70f : .69f, i % 2 ? .69f : .70f) != MenuEvent::None) ++extra;
        }
        std::cout << "Menu stick noise, swapped " << swap << ", extra events " << extra << '\n';
        CHECK(!extra);
        CHECK(tick(.9f, .3f) == MenuEvent::Right);
        CHECK(tick(-.9f, 0) == MenuEvent::Left);
        CHECK(tick(-.39f, 0) == MenuEvent::None);
        CHECK(tick(-.51f, 0) == MenuEvent::Left);
        s.pad.buttons.set(index(Control::Down));
        CHECK(tick(-.9f, 0) == MenuEvent::Down);
        s.pad.buttons.set(index(Control::Up));
        CHECK(tick(-.9f, 0) == MenuEvent::None); // opposing digital inputs suppress the stick
        s.pad.buttons.reset();
        CHECK(tick(0, -.45f) == MenuEvent::None);
    }
}

void menus() {
    Menu menu;
    Sample s;
    s.pad.connected = true;
    s.pad.buttons.set(index(Control::South));
    CHECK(menu.update(s, 0) == MenuEvent::None);
    s.pad.buttons.reset();
    menu.update(s, 0);
    s.pad.left.y = .4f;
    CHECK(menu.update(s, 0) == MenuEvent::None);
    s.pad.left.y = -1;
    CHECK(menu.update(s, 0) == MenuEvent::Down);
    CHECK(menu.update(s, .3f) == MenuEvent::None);
    CHECK(menu.update(s, .06f) == MenuEvent::Down);
    CHECK(menu.update(s, .11f) == MenuEvent::Down);
    s.pad.left = {};
    s.pad.buttons.set(index(Control::Left));
    CHECK(menu.update(s, 0) == MenuEvent::Left);
    s.pad.buttons.set(index(Control::South));
    CHECK(menu.update(s, 0) == MenuEvent::Confirm);
    CHECK(menu.update(s, 1) == MenuEvent::None);
    s.pad.buttons.reset();
    menu.update(s, 0);
    s.desktop.set(index(Control::ArrowRight));
    CHECK(menu.update(s, 0) == MenuEvent::Right);
    s.desktop.set(index(Control::Enter)).set(index(Control::Esc));
    CHECK(menu.update(s, 0) == MenuEvent::Cancel);
    s.focused = false;
    CHECK(menu.update(s, 0) == MenuEvent::None);
    s.focused = true;
    CHECK(menu.update(s, 0) == MenuEvent::None);
}
} // namespace

int main() {
    ranges();
    curves();
    adapters();
    analogAndDesktop();
    desktopEvents();
    originalDesktopKeys();
    desktopLook();
    desktopRecovery();
#ifdef PREY_INPUT_SDL
    desktopWindow();
#endif
    edgesAndRemap();
    transitions();
    menuRepeatTiming();
    menuStickNoise();
    menus();
    std::cout << "Synthetic input failures: " << failures << '\n';
    return failures ? 1 : 0;
}
