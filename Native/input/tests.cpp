#include "input.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include "xinput_pad.hpp"
#ifdef PREY_INPUT_SDL
#include "sdl_pad.hpp"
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
    adapters();
    analogAndDesktop();
    edgesAndRemap();
    transitions();
    menus();
    std::cout << "Synthetic input failures: " << failures << '\n';
    return failures ? 1 : 0;
}
