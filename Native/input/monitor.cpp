// Windowless controller diagnostic. No game, keyboard, pointer, overlay or haptics.
#include "xinput_pad.hpp"
#include "sdl_pad.hpp"
#include <SDL3/SDL.h>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

using namespace pp::input;

struct Reading {
    Pad pad;
    Frame frame;
    bool armed;
    int devices;
    int step;
};

#ifdef _WIN32
#include "monitor_capture.hpp"
#endif

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Session {
    SDL_JoystickID virtualId = 0;
    SDL_Gamepad* device = nullptr;

    Session() {
        if (!SDL_Init(SDL_INIT_GAMEPAD)) throw std::runtime_error(SDL_GetError());
        SDL_SetGamepadEventsEnabled(false);
    }
    void close() {
        if (device) SDL_CloseGamepad(device);
        device = nullptr;
        if (virtualId) SDL_DetachVirtualJoystick(virtualId);
        virtualId = 0;
    }
    ~Session() { close(); SDL_Quit(); }
    void attach() {
        SDL_VirtualJoystickDesc desc{};
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
        desc.name = "Controls lane virtual fixture";
        virtualId = SDL_AttachVirtualJoystick(&desc);
        require(virtualId != 0 && SDL_IsJoystickVirtual(virtualId), "Virtual attachment failed");
        device = SDL_OpenGamepad(virtualId);
        require(device != nullptr, "Virtual gamepad open failed");
    }
};

class Monitor {
    Mapper mapper;
public:
    Reading peak{};
    int received = 0, edges = 0, pauses = 0;
    float best = -1;
    const char* source;
    explicit Monitor(const char* name) : source(name) {
        std::cout << "source,step,phase,devices,connected,armed,lx,ly,rx,ry,lt,rt,buttons_hex,"
                     "select,start,move_x,move_y,yaw_deg,pitch_deg,pressed_hex,pause_request\n"
                  << std::fixed << std::setprecision(4);
    }

    Reading sample(Pad pad, int count, int step, const char* phase, float seconds = 1.f / 60) {
        Sample s;
        s.pad = pad;
        const auto f = mapper.update(s, seconds);
        Reading row{pad, f, mapper.armed(), count, step};
        received += pad.connected;
        edges += static_cast<int>(f.pressed.count());
        pauses += f.requestPause;
        const float score = float(pad.connected) + std::hypot(pad.left.x, pad.left.y)
            + std::hypot(pad.right.x, pad.right.y) + pad.lt + pad.rt + .1f * pad.buttons.count();
        if (score > best) { best = score; peak = row; }
        std::cout << source << ',' << step << ',' << phase << ',' << count << ',' << pad.connected
                  << ',' << row.armed << ',' << pad.left.x << ',' << pad.left.y << ','
                  << pad.right.x << ',' << pad.right.y << ',' << pad.lt << ',' << pad.rt << ','
                  << std::hex << pad.buttons.to_ulong() << std::dec << ','
                  << pad.buttons[index(Control::Back)] << ',' << pad.buttons[index(Control::Start)]
                  << ',' << f.movement.x << ',' << f.movement.y << ',' << f.lookDegrees.x
                  << ',' << f.lookDegrees.y << ',' << std::hex << f.pressed.to_ullong() << std::dec
                  << ',' << f.requestPause << std::endl;
        return row;
    }
};

// Exercise the host route separately so its deferred Mission and pause latch
// never change the low-level diagnostic CSV.
void exerciseController(Session& fixture) {
    auto* device = fixture.device;
    const Device source{Backend::SDL3, fixture.virtualId};
    ControllerSession session(source);
    auto* joystick = SDL_GetGamepadJoystick(device);
    require(joystick && SDL_IsJoystickVirtual(SDL_GetJoystickID(joystick)), "Expected SDL fixture");
    auto button = [&](SDL_GamepadButton key, bool down) {
        require(SDL_SetJoystickVirtualButton(joystick, key, down), "Virtual button failed");
    };
    auto poll = [&] {
        SDL_UpdateGamepads();
        return pollSDL(session, device, 1.f / 60);
    };
    auto pair = [&](bool select, bool start) {
        button(SDL_GAMEPAD_BUTTON_BACK, select);
        button(SDL_GAMEPAD_BUTTON_START, start);
        return poll().gameplay;
    };
    pair(false, false);
    require(pair(true, false).pressed.none(), "Premature Mission");
    require(pair(false, false).pressed[index(Action::Mission)], "No Mission on release");
    for (int order = 0; order < 3; ++order) {
        const auto first = pair(order != 1, order != 0);
        const auto both = pair(true, true);
        const auto held = pair(true, true);
        const auto& pause = order == 0 ? both : first;
        require(pause.requestPause && pause.pressed[index(Action::Pause)] &&
                first.pressed.count() + both.pressed.count() == 1 &&
                !held.requestPause && held.pressed.none() && session.paused(), "Bad Select/Start route");
        pair(false, false);
        button(SDL_GAMEPAD_BUTTON_SOUTH, true);
        require(poll().menu == MenuEvent::Confirm && session.resume(), "Resume failed");
        require(poll().gameplay.pressed.none(), "Confirm leaked into gameplay");
        button(SDL_GAMEPAD_BUTTON_SOUTH, false);
        poll();
    }
    button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true);
    require(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, SDL_JOYSTICK_AXIS_MIN),
            "Virtual stick failed");
    const auto wheel = poll();
    require(wheel.wheel == Wheel::Slots && wheel.highlight == 1, "SDL wheel selection failed");
    button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false);
    require(poll().gameplay.pressed[index(Action::Slot1)], "SDL wheel release failed");

    // Observe loss through an open handle before closing it.
    require(SDL_DetachVirtualJoystick(fixture.virtualId), "Virtual removal failed");
    fixture.virtualId = 0;
    require(poll().gameplay.requestPause && session.paused() && !session.selected(),
            "SDL removal failed to clear selection");
}

void exercise(Monitor& monitor) {
#ifdef __APPLE__
    // Restrict this process to the virtual fixture on Mac.
    for (const auto hint : {SDL_HINT_JOYSTICK_HIDAPI, SDL_HINT_JOYSTICK_IOKIT, SDL_HINT_JOYSTICK_MFI})
        require(SDL_SetHintWithPriority(hint, "0", SDL_HINT_OVERRIDE), "Driver hint failed");
#endif
    Session session;
    session.attach();
    int step = 0;
    auto read = [&](const char* phase, bool analog, bool select, bool start) {
        SDL_Joystick* j = SDL_GetGamepadJoystick(session.device);
        require(j && SDL_IsJoystickVirtual(SDL_GetJoystickID(j)), "Expected local SDL fixture");
        const Sint16 raw[] = {16384, -24576, -20480, -8192, 16383, 32767};
        for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i) {
            const Sint16 rest = i >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? SDL_JOYSTICK_AXIS_MIN : 0;
            require(SDL_SetJoystickVirtualAxis(j, i, analog ? raw[i] : rest), "Axis update failed");
        }
        require(SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_BACK, select) &&
                SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_START, start), "Button update failed");
        SDL_UpdateGamepads();
        const auto p = readSDL(session.device);
        const auto row = monitor.sample(p, 1, step++, phase);
        require(p.connected && p.buttons[index(Control::Back)] == select &&
                p.buttons[index(Control::Start)] == start, "Unexpected SDL button state");
        return row;
    };
    require(read("neutral", false, false, false).armed, "No neutral");
    const auto move = read("analog", true, false, false);
    const auto& p = move.pad;
    const auto close = [](float a, float b) { return std::abs(a-b) < .001f; };
    require(close(p.left.x, .5f) && close(p.left.y, .75f) && close(p.right.x, -.625f) &&
            close(p.right.y, .25f) && close(p.lt, .75f) && close(p.rt, 1), "Axis mismatch");
    require(move.frame.movement.y > 0 && move.frame.lookDegrees.x < 0 &&
            move.frame.pressed[index(Action::Primary)] && move.frame.pressed[index(Action::Secondary)],
            "Mapper did not receive both triggers and sticks");
    require(read("held", true, false, false).frame.pressed.none(), "Duplicate trigger");
    require(read("release", false, false, false).frame.held.none(), "Release failed");
    require(read("select", false, true, false).frame.pressed[index(Action::Mission)], "Select failed");
    require(read("select_start", false, true, true).frame.requestPause, "Start after Select failed");
    require(!read("held_pair", false, true, true).frame.requestPause, "Repeated pause");
    require(read("neutral", false, false, false).armed, "Rearm failed");
    require(read("start", false, false, true).frame.requestPause, "Start failed");
    require(read("start_select", false, true, true).frame.pressed.none(), "Unexpected extra edge");
    read("neutral", false, false, false);
    require(read("simultaneous", false, true, true).frame.pressed.count() == 1 &&
            monitor.pauses == 3, "Simultaneous press failed");
    exerciseController(session);
    session.close();
    const auto lost = monitor.sample(readSDL(session.device), 0, step, "detached");
    // A neutral desktop can immediately rearm the shared mapper after removal.
    require(!lost.pad.connected && lost.frame.requestPause && lost.frame.held.none()
            && lost.frame.pressed.none(), "Detach failed");
}

#ifdef _WIN32
void live(Monitor& monitor, bool useSDL, int selected) {
    // Pin the first responding slot or the explicitly requested ordinal for this run.
    // No virtual input is created here. An OS-visible device may itself be emulated.
    using Clock = std::chrono::steady_clock;
    std::unique_ptr<Session> session;
    if (useSDL) session = std::make_unique<Session>();
    auto previous = Clock::now();
    const auto end = previous + std::chrono::seconds(5);
    int step = 0, count = 0;
    bool pinned = false;
    do {
        Pad pad;
        if (useSDL) {
            SDL_UpdateGamepads();
            SDL_JoystickID* ids = SDL_GetGamepads(&count);
            require(ids != nullptr, "SDL enumeration failed");
            if (!pinned && count > selected) {
                session->device = SDL_OpenGamepad(ids[selected]);
                pinned = true;
            }
            SDL_free(ids);
            require(!pinned || session->device, "SDL open failed");
            pad = readSDL(session->device);
        } else {
            count = 0;
            for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
                const auto value = readXInput(slot);
                if (!value.connected) continue;
                ++count;
                if (selected < 0) selected = static_cast<int>(slot);
                if (selected == static_cast<int>(slot)) pad = value;
            }
        }
        const auto now = Clock::now();
        const auto label = useSDL ? "sdl_" : "slot_";
        const auto phase = selected < 0 ? std::string("scan") : label + std::to_string(selected);
        monitor.sample(pad, count, step++, phase.c_str(), std::chrono::duration<float>(now-previous).count());
        previous = now;
        std::this_thread::sleep_for(std::chrono::milliseconds(pad.connected ? 16 : 500));
    } while (Clock::now() < end);
}
#endif
} // namespace

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        const bool fixture = mode == "--virtual";
#ifdef _WIN32
        const bool sdl = mode == "--sdl";
        require(argc >= 2 && argc <= 4 && (fixture || sdl || mode == "--xinput"),
                "pad_monitor --virtual|--sdl|--xinput [new.png] [device 0-3]");
        int selected = sdl ? 0 : -1;
        if (argc == 4) {
            require(!fixture && std::string(argv[3]).size() == 1 && argv[3][0] >= '0' &&
                    argv[3][0] <= '3', "Expected a device index 0-3");
            selected = argv[3][0] - '0';
        }
        Monitor monitor(fixture ? "SDL_virtual" : sdl ? "SDL_live" : "XInput_live");
        if (fixture) exercise(monitor);
        else live(monitor, sdl, selected);
        if (argc >= 3)
            capture(argv[2], monitor.source, monitor.peak, monitor.received, monitor.edges, monitor.pauses);
#else
        require(argc == 2 && fixture, "pad_monitor --virtual");
        Monitor monitor("SDL_virtual");
        exercise(monitor);
#endif
        std::cerr << monitor.source << " connected samples=" << monitor.received
                  << " action edges=" << monitor.edges << " pause requests=" << monitor.pauses
                  << (fixture ? " virtual assertions passed" : "") << '\n';
        return monitor.received ? 0 : 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
