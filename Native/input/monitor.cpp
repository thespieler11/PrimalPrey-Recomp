// Windowless controller diagnostic. No game, keyboard, pointer, overlay or haptics.
#include "xinput_pad.hpp"
#include "sdl_pad.hpp"
#include "controls_menu.hpp"
#include "diagnostic_sdl.hpp"
#include "trial_picker.hpp"
#include "recovery_capture.hpp"
#include "recovery_audit.hpp"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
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
    ControllerFrame route{};
};

#ifdef _WIN32
#include "monitor_capture.hpp"
#endif

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// A shortcut has no shell redirection. Reserve a fresh directory for each
// launch and publish the CSV only after an error-free close.
class Recording {
    std::filesystem::path run;
    std::string name;
public:
    std::ofstream file;
    explicit Recording(const char* parent, const char* stem = "input", int sequence = 0) : name(stem) {
        namespace fs = std::filesystem;
        const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        require(fs::is_directory(parent), "Expected an existing recording directory");
        run = fs::path(parent) / ("pad-" + std::to_string(sequence ? sequence : stamp));
        require(fs::create_directory(run), "Run directory already exists");
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(run / (name + ".partial"), std::ios::binary);
    }
    void finish() {
        file.close();
        std::filesystem::rename(run / (name + ".partial"), run / (name + ".csv"));
        std::cerr << "Recorded " << run / (name + ".csv") << '\n';
    }
};

// The CSV is a snapshot format. Reject SDL recordings that would hide
// transitions or additional buttons, even if the final mask looks correct.
struct TriggerAudit {
    bool sampled = false, current = false;
    bool resting = true, excursion = false;
    unsigned changes = 0;
    void observe(float travel) {
        excursion |= TriggerThresholds{}.down(travel, true);
        const bool next = TriggerThresholds{}.down(travel, current);
        if (next != current) ++changes;
        current = next;
    }
    bool matches(float travel) {
        // A snapshot can encode at most one change. It must also reach
        // the same side of the hysteresis band without intermediate events.
        observe(travel);
        const bool atRest = !TriggerThresholds{}.down(travel, true);
        const bool ok = changes <= 1 && current == TriggerThresholds{}.down(travel, sampled) &&
                        !(resting && excursion && atRest);
        resting = atRest;
        excursion = false;
        sampled = current;
        changes = 0;
        return ok;
    }
};

// A visible sweep can leave or enter the deadzone. Reject an excursion
// entirely between two resting snapshots on the same stick.
struct StickAudit {
    float deadzone;
    Vec latest{};
    bool resting = true, excursion = false;
    void observe(bool horizontal, float value) {
        if (horizontal) latest.x = value;
        else latest.y = -value;
        excursion |= std::hypot(latest.x, latest.y) > deadzone;
    }
    bool matches(Vec snapshot) {
        const bool atRest = std::hypot(snapshot.x, snapshot.y) <= deadzone;
        const bool ok = !(resting && excursion && atRest);
        latest = snapshot;
        resting = atRest;
        excursion = false;
        return ok;
    }
};

struct InputAudit {
    StickAudit move{StickSettings{}.moveDeadzone}, look{StickSettings{}.lookDeadzone};
    TriggerAudit lt, rt;
    Buttons downs, ups;
    bool unsupported = false;
    void observe(Device device, const SDL_Event& event) {
        if (device.backend != Backend::SDL3) return;
        if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && event.gaxis.which == device.id) {
            const auto channel = event.gaxis.axis;
            if (channel == SDL_GAMEPAD_AXIS_LEFTX || channel == SDL_GAMEPAD_AXIS_LEFTY)
                move.observe(channel == SDL_GAMEPAD_AXIS_LEFTX, axis(event.gaxis.value));
            if (channel == SDL_GAMEPAD_AXIS_RIGHTX || channel == SDL_GAMEPAD_AXIS_RIGHTY)
                look.observe(channel == SDL_GAMEPAD_AXIS_RIGHTX, axis(event.gaxis.value));
            const auto trigger = sdlTrigger(channel);
            if (trigger == Control::LT) lt.observe(event.gaxis.value / 32767.f);
            if (trigger == Control::RT) rt.observe(event.gaxis.value / 32767.f);
            return;
        }
        if ((event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.type != SDL_EVENT_GAMEPAD_BUTTON_UP) ||
            event.gbutton.which != device.id) return;
        auto& seen = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? downs : ups;
        for (std::size_t i = 0; i < index(Control::LT); ++i) {
            if (event.gbutton.button == sdlButtons[i]) {
                seen.set(i);
                return;
            }
        }
        unsupported = true; // includes Guide, never bind or forward it
    }
    bool matches(const Pad& pad) {
        const auto& buttons = pad.buttons;
        const bool moveOk = move.matches(pad.left), lookOk = look.matches(pad.right);
        const bool leftOk = lt.matches(pad.lt), rightOk = rt.matches(pad.rt);
        const bool ok = !unsupported && (downs & ~buttons).none() && (ups & buttons).none();
        unsupported = false;
        downs.reset();
        ups.reset();
        return ok && leftOk && rightOk && moveOk && lookOk;
    }
};

class Monitor {
    Mapper mapper;
    std::ostream& output;
    bool record;
    bool picked = false;
    std::optional<ControllerSession> session;
    Device endpoint{};
    InputAudit audit;
    double elapsed = 0;
public:
    Reading peak{};
    int received = 0, edges = 0, pauses = 0;
    float best = -1;
    const char* source;
    Monitor(const char* name, Recording* recording)
        : output(recording ? static_cast<std::ostream&>(recording->file) : std::cout),
          record(recording != nullptr), source(name) {
        output << "source,step,phase,devices,connected,armed,lx,ly,rx,ry,lt,rt,buttons_hex,"
                  "select,start,move_x,move_y,yaw_deg,pitch_deg,pressed_hex,pause_request";
        if (record)
            output << ",device_id,session_pressed_hex,session_held_hex,session_pause_request,"
                      "session_paused,session_menu,session_wheel,elapsed_us,selection,"
                      "session_move_x,session_move_y,session_yaw_deg,session_pitch_deg";
        output << '\n' << std::fixed << std::setprecision(4);
    }

    void pin(Device device, bool byButton = false) {
        if (!record) return;
        require(!session, "Cannot switch devices during a recording");
        session.emplace(device);
        endpoint = device;
        picked = byButton;
    }

    bool recording() const { return record; }
    void handleEvent(const SDL_Event& event) {
        if (session && handleSDLInputEvent(*session, event))
            throw std::runtime_error("Selected SDL device changed during recording");
        if (session) audit.observe(endpoint, event);
    }

    Reading sample(Pad pad, int count, int step, const char* phase, float seconds = 1.f / 60) {
        require(audit.matches(pad),
                "Unexpected SDL button or hidden button, stick or trigger transition. Review the layout.");
        Sample s;
        s.pad = pad;
        const auto f = mapper.update(s, seconds);
        Reading row{pad, f, mapper.armed(), count, step};
        received += pad.connected;
        edges += static_cast<int>(f.pressed.count());
        pauses += f.requestPause;
        const float score = float(pad.connected) + std::hypot(pad.left.x, pad.left.y)
            + std::hypot(pad.right.x, pad.right.y) + pad.lt + pad.rt + .1f * pad.buttons.count();
        output << source << ',' << step << ',' << phase << ',' << count << ',' << pad.connected
                  << ',' << row.armed << ',';
        if (record) output << std::defaultfloat << std::setprecision(std::numeric_limits<float>::max_digits10);
        output << pad.left.x << ',' << pad.left.y << ',' << pad.right.x << ',' << pad.right.y << ','
                  << std::fixed << std::setprecision(record ? 6 : 4)
                  << pad.lt << ',' << pad.rt << ',' << std::setprecision(4) << std::hex << pad.buttons.to_ulong() << std::dec << ','
                  << pad.buttons[index(Control::Back)] << ',' << pad.buttons[index(Control::Start)]
                  << ',' << f.movement.x << ',' << f.movement.y << ',' << f.lookDegrees.x
                  << ',' << f.lookDegrees.y << ',' << std::hex << f.pressed.to_ullong() << std::dec
                  << ',' << f.requestPause;
        if (record) {
            require(session || !pad.connected, "Missing device selection");
            // Sum the same uncapped intervals passed to the mapper. Live runs use
            // steady_clock, the virtual fixture uses its deterministic 60 Hz step.
            if (step) elapsed += seconds;
            if (session) row.route = session->update(endpoint, pad, seconds);
            const auto& route = row.route;
            const auto& g = route.gameplay;
            output << ',';
            if (session) output << endpoint.id;
            output << ',' << std::hex << g.pressed.to_ullong() << ',' << g.held.to_ullong()
                   << std::dec << ',' << g.requestPause << ',' << (session && session->paused())
                   << ',' << index(route.menu) << ',' << index(route.wheel) << ',' << std::llround(elapsed * 1e6)
                   << ',' << (picked ? "pick" : "fixed") << ',' << g.movement.x << ',' << g.movement.y
                   << ',' << g.lookDegrees.x << ',' << g.lookDegrees.y;
        }
        if (score > best) { best = score; peak = row; }
        output << std::endl;
        return row;
    }
};

// Exercise the host route separately so its deferred Mission and pause latch
// never change the low-level diagnostic CSV.
void exerciseController(DiagnosticSDL& fixture) {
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
    // Independent signed virtual axes span the full joystick range. Check
    // the session on both sides of the trigger hysteresis band.
    auto squeeze = [&](Sint16 left, Sint16 right, bool lt, bool rt, bool edge) {
        require(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, left) &&
                SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, right),
                "Virtual trigger update failed");
        const auto frame = poll().gameplay;
        Actions expected;
        expected.set(index(Action::Secondary), lt);
        expected.set(index(Action::Primary), rt);
        require(frame.held == expected && frame.pressed.count() == (edge ? 1u : 0u) &&
                (!edge || frame.pressed[index(rt ? Action::Primary : Action::Secondary)]),
                "Unexpected virtual trigger overlap or edge");
    };
    squeeze(16383, -32768, true, false, true);
    squeeze(32767, 16383, true, true, true);
    squeeze(0, 32767, true, true, false); // .50 still held
    squeeze(-16384, 32767, false, true, false);
    squeeze(-32768, -32768, false, false, false);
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

    // A selection leaves the stick deflected. Start must still work, even
    // with Select held, without forwarding the stick as camera motion.
    require(pair(true, false).pressed.none(), "Select leaked after wheel");
    const auto pause = pair(true, true);
    require(session.paused() && pause.requestPause && pause.pressed.count() == 1 &&
            pause.pressed[index(Action::Pause)] && !pause.lookDegrees.y, "Pause blocked after wheel");
    require(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, 0), "Stick center failed");
    pair(false, false);
    require(session.resume(), "Resume after wheel failed");
    // A held stick after Resume blocks gameplay but leaves digital recovery.
    require(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 9830), "Drift failed");
    poll();
    ControlsMenu menu;
    auto tap = [&](SDL_GamepadButton key) {
        button(key, true);
        menu.update(session, poll());
        button(key, false);
        menu.update(session, poll());
    };
    tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    require(menu.page() == Page::Controls && !session.resume(), "Drift blocked Settings");
    for (int i = 0; i < 15; ++i) tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    require(menu.draft().sticks.moveDeadzone == .35f && session.sticks().moveDeadzone == .20f,
            "Virtual settings preview failed");
    for (auto i = index(SettingsRow::Count); i > index(SettingsRow::Test); --i)
        tap(SDL_GAMEPAD_BUTTON_DPAD_UP);
    tap(SDL_GAMEPAD_BUTTON_SOUTH);
    require(menu.analogTest() && menu.analogTest()->centered &&
            menu.analogTest()->left.radius > .29f && !menu.analogTest()->response.movement.x,
            "Draft deadzone failed to preview the actual drifting stick");
    require(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, SDL_JOYSTICK_AXIS_MIN) &&
            SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MAX),
            "Virtual analog test failed");
    menu.update(session, poll());
    require(menu.analogTest()->response.lookPerSecond.y == 120 && menu.analogTest()->lt.down &&
            !menu.analogTest()->rt.down && !session.resume(), "Preview bypassed drift or lost axes");
    require(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, 0) &&
            SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN),
            "Virtual analog reset failed");
    menu.update(session, poll());
    require(menu.analogTest()->right.peak == 1 && menu.analogTest()->released,
            "Virtual analog peaks lost");
    tap(SDL_GAMEPAD_BUTTON_EAST);
    require(!menu.analogTest() && menu.page() == Page::Controls, "Analog test did not close");
    for (auto i = index(SettingsRow::Test); i < index(SettingsRow::Apply); ++i)
        tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    tap(SDL_GAMEPAD_BUTTON_SOUTH);
    require(menu.page() == Page::Pause && session.sticks().moveDeadzone == .35f && session.paused(),
            "Virtual settings apply failed");
    tap(SDL_GAMEPAD_BUTTON_SOUTH);
    require(!session.paused() && menu.page() == Page::Gameplay, "Adjusted deadzone blocked Resume");
    require(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 0), "Drift reset failed");
    poll();

    // Change only this process's virtual device. A live mapping change
    // between polls must not commit a pending Select release.
    SDL_SetGamepadEventsEnabled(true);
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {} // clear any fixture setup events
    // Down and up both occur before polling. Only SDL's event queue sees them.
    InputAudit audit;
    for (auto axisId : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER}) {
        for (auto raw : {SDL_JOYSTICK_AXIS_MAX, SDL_JOYSTICK_AXIS_MIN}) {
            require(SDL_SetJoystickVirtualAxis(joystick, axisId, raw), "Transient trigger failed");
            SDL_UpdateGamepads();
            while (SDL_PollEvent(&event)) audit.observe(source, event);
        }
        require(!audit.matches(readSDL(device)), "Recorder hid a complete trigger tap");
    }
    // A controller may move and recenter entirely between samples during
    // a held pair. Neither resting snapshot should conceal that motion.
    for (auto axisId : {SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY,
                        SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY,
                        SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER}) {
        const bool trigger = sdlTrigger(axisId) != Control::Count;
        for (auto raw : {trigger ? 0 : 16000, trigger ? SDL_JOYSTICK_AXIS_MIN : 0}) {
            require(SDL_SetJoystickVirtualAxis(joystick, axisId, static_cast<Sint16>(raw)),
                    "Transient axis failed");
            SDL_UpdateGamepads();
            while (SDL_PollEvent(&event)) audit.observe(source, event);
        }
        require(!audit.matches(readSDL(device)), "Recorder hid a return to rest");
    }
    StickAudit diagonal{.20f};
    require(diagonal.matches({.15f, 0}), "Resting stick rejected");
    diagonal.observe(false, .15f);
    diagonal.observe(false, 0);
    require(!diagonal.matches({.15f, 0}), "Hidden diagonal accepted");
    diagonal.observe(true, .8f);
    require(diagonal.matches({.8f, 0}), "Visible stick motion rejected");
    diagonal.observe(true, .5f);
    diagonal.observe(true, 0);
    require(diagonal.matches({}), "Visible return to center rejected");
    // Identical .50 snapshots can hide a press or a release.
    for (bool held : {false, true}) {
        TriggerAudit channel;
        require(channel.matches(held ? 1.f : 0.f), "Visible trigger change rejected");
        channel.observe(held ? 0.f : 1.f);
        require(!channel.matches(.5f), "Recorder hid a trigger threshold crossing");
    }
    auto transient = [&](SDL_GamepadButton key, bool down) {
        button(key, down);
        SDL_UpdateGamepads();
        bool saw = false;
        while (SDL_PollEvent(&event)) {
            if (event.type == (down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP) &&
                event.gbutton.which == source.id && event.gbutton.button == key) saw = true;
            handleSDLInputEvent(session, event);
            audit.observe(source, event);
        }
        require(saw, "Missing transient SDL button event");
    };
    transient(SDL_GAMEPAD_BUTTON_WEST, true);
    transient(SDL_GAMEPAD_BUTTON_WEST, false);
    require(!audit.matches(readSDL(device)), "Recorder missed an extra face button between snapshots");
    const auto tapFrame = poll().gameplay;
    require(tapFrame.pressed.count() == 1 && tapFrame.pressed[index(Action::LegacyR)] &&
            tapFrame.held.none(), "Lost transient West or fabricated a held state");
    require(poll().gameplay.pressed.none(), "Duplicated transient West");
    SDL_Event extra{};
    extra.gbutton.which = source.id;
    for (auto type : {SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP}) {
        extra.type = type;
        for (std::size_t i = 0; i < index(Control::LT); ++i) {
            extra.gbutton.button = static_cast<Uint8>(sdlButtons[i]);
            Pad visible;
            visible.buttons.set(i, type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
            audit.observe(source, extra);
            require(audit.matches(visible), "Recorder rejected visible SDL button");
            visible.buttons.flip(i);
            audit.observe(source, extra);
            require(!audit.matches(visible), "Recorder missed a hidden SDL transition");
        }
        for (auto key : {SDL_GAMEPAD_BUTTON_GUIDE, SDL_GAMEPAD_BUTTON_MISC1}) {
            extra.gbutton.button = static_cast<Uint8>(key);
            audit.observe(source, extra);
            require(!audit.matches({}), "Recorder accepted unsupported button");
        }
    }
    transient(SDL_GAMEPAD_BUTTON_BACK, true);
    transient(SDL_GAMEPAD_BUTTON_BACK, false);
    require(!readSDL(device).buttons.any(), "Expected neutral snapshot");
    require(!audit.matches(readSDL(device)), "Recording would hide transient Select");
    require(poll().gameplay.pressed[index(Action::Mission)], "Missed transient Select");
    require(poll().gameplay.pressed.none(), "Duplicated transient Select");
    transient(SDL_GAMEPAD_BUTTON_BACK, true);
    transient(SDL_GAMEPAD_BUTTON_START, true);
    transient(SDL_GAMEPAD_BUTTON_START, false);
    transient(SDL_GAMEPAD_BUTTON_BACK, false);
    require(!audit.matches(readSDL(device)), "Recording would hide transient pair");
    const auto fast = poll().gameplay;
    require(fast.requestPause && fast.pressed.count() == 1 && fast.pressed[index(Action::Pause)],
            "Missed transient Start or leaked Mission");
    poll();
    require(session.resume(), "Transient pause recovery failed");
    require(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 16384), "Drift failed");
    poll();
    transient(SDL_GAMEPAD_BUTTON_BACK, true);
    transient(SDL_GAMEPAD_BUTTON_START, true);
    transient(SDL_GAMEPAD_BUTTON_BACK, false);
    transient(SDL_GAMEPAD_BUTTON_START, false);
    require(!audit.matches(readSDL(device)), "Recording would hide pair during drift");
    const auto recovery = poll().gameplay;
    require(recovery.requestPause && recovery.pressed.count() == 1 &&
            recovery.pressed[index(Action::Pause)], "Missed transient pair during drift");
    poll();
    require(!session.resume(), "Drift bypassed neutral");
    require(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 0), "Drift reset failed");
    poll();
    require(session.resume(), "Drift recovery failed");
    poll();
    transient(SDL_GAMEPAD_BUTTON_START, true);
    require(audit.matches(readSDL(device)) && poll().gameplay.requestPause, "Visible Start lost");
    transient(SDL_GAMEPAD_BUTTON_START, false);
    require(audit.matches(readSDL(device)), "Visible Start release rejected");
    poll();
    require(session.resume(), "Visible Start recovery failed");
    poll();
    require(pair(true, false).pressed.none(), "Select not deferred");
    std::unique_ptr<char, decltype(&SDL_free)> raw(SDL_GetGamepadMapping(device), SDL_free);
    require(raw != nullptr, "Missing virtual mapping");
    std::string mapping(raw.get());
    const auto south = mapping.find(",a:b0,");
    const auto east = mapping.find(",b:b1,");
    require(south != std::string::npos && east != std::string::npos, "Unexpected virtual mapping");
    std::swap(mapping[south + 4], mapping[east + 4]);
    require(SDL_SetGamepadMapping(fixture.virtualId, mapping.c_str()), "Virtual remap failed");
    bool remapped = false;
    while (SDL_PollEvent(&event)) {
        if (handleSDLDeviceEvent(session, event))
            remapped = event.type == SDL_EVENT_GAMEPAD_REMAPPED;
    }
    require(remapped && session.paused() && !session.selected(), "Remap did not clear selection");
    require(pair(false, false).pressed.none() && !session.resume(), "Remap leaked Mission");
    button(SDL_GAMEPAD_BUTTON_SOUTH, true);
    session.select(source);
    require(poll().menu == MenuEvent::None && !session.resume(), "Held remapped button accepted");
    require(readSDL(device).buttons[index(Control::East)], "Virtual button did not change");
    button(SDL_GAMEPAD_BUTTON_SOUTH, false);
    poll();
    require(session.resume(), "Remap reconfirmation failed");
    poll();

    // Observe loss through an open handle before closing it.
    require(SDL_DetachVirtualJoystick(fixture.virtualId), "Virtual removal failed");
    fixture.virtualId = 0;
    require(poll().gameplay.requestPause && session.paused() && !session.selected(),
            "SDL removal failed to clear selection");
}

void exercise(Monitor& monitor) {
    DiagnosticSDL session;
    session.attach();
    monitor.pin({Backend::SDL3, session.virtualId});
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

// The Windows shortcut and the local two-pad fixture share selection,
// timing, event auditing and CSV publication. Only the fixture supplies time.
class PickedRecording {
    using Clock = std::chrono::steady_clock;
    Monitor& monitor;
    TrialPicker& picker;
    Clock::time_point previous, end;
    const std::chrono::seconds duration;
    int step = 0;
public:
    PickedRecording(Monitor& output, TrialPicker& selection, Clock::time_point now, bool sweep)
        : monitor(output), picker(selection), previous(now), end(now + std::chrono::seconds(10)),
          duration(sweep ? 20 : 5) {}
    bool pending(Clock::time_point now) const { return now < end; }
    void handleEvent(const SDL_Event& event) {
        picker.observe(event);
        monitor.handleEvent(event);
    }
    std::optional<Reading> update(const std::vector<PadSource>& pads, Clock::time_point now) {
        if (!pending(now)) return {};
        const auto chosen = picker.update(pads);
        if (!chosen) return {};
        const auto& source = pads[*chosen];
        if (!step) {
            monitor.pin(source.device, true);
            end = now + duration;
            previous = now;
        }
        const auto result = monitor.sample(source.pad, static_cast<int>(pads.size()), step++, picker.phase(),
                                           std::chrono::duration<float>(now - previous).count());
        previous = now;
        return result;
    }
    void finish() const {
        require(step > 0, "No isolated South press and release within ten seconds");
    }
};

void drainTrial(PickedRecording& trial) {
    SDL_UpdateGamepads();
    SDL_Event event{};
    while (SDL_PollEvent(&event)) trial.handleEvent(event);
}

// A separate synthetic XInput slot picks its own session. Compare unrounded
// output before publishing the SDL fixture. This never calls XInputGetState.
struct SyntheticSlot {
    struct Fields {
        std::uint16_t wButtons;
        std::uint8_t bLeftTrigger, bRightTrigger;
        std::int16_t sThumbLX, sThumbLY, sThumbRX, sThumbRY;
    };
    TrialPicker picker{Backend::XInput};
    std::optional<ControllerSession> session;
    void compare(const Fields& fields, const std::optional<Reading>& row) {
        constexpr Device slot{Backend::XInput, 3};
        const Pad pad = decodeXInput(fields);
        const auto chosen = picker.update({{{Backend::XInput, 1}, decodeXInput(Fields{})}, {slot, pad}});
        require(chosen.has_value() == row.has_value(), "Virtual selection timing mismatch");
        if (!chosen) return;
        require(*chosen == 1, "Unexpected synthetic slot");
        if (!session) session.emplace(slot);
        const auto frame = session->update(slot, pad, .020f);
        const auto& a = frame.gameplay;
        const auto& b = row->route.gameplay;
        auto close = [](float x, float y) { return std::abs(x - y) < .0003f; };
        require(pad.buttons == row->pad.buttons &&
                std::abs(pad.lt - row->pad.lt) < .0021f && std::abs(pad.rt - row->pad.rt) < .0021f &&
                close(pad.left.x, row->pad.left.x) && close(pad.left.y, row->pad.left.y) &&
                close(pad.right.x, row->pad.right.x) && close(pad.right.y, row->pad.right.y) &&
                close(a.movement.x, b.movement.x) && close(a.movement.y, b.movement.y) &&
                close(a.lookDegrees.x, b.lookDegrees.x) && close(a.lookDegrees.y, b.lookDegrees.y) &&
                a.held == b.held && a.pressed == b.pressed && a.requestPause == b.requestPause &&
                frame.pauseEpoch == row->route.pauseEpoch && frame.menu == row->route.menu &&
                frame.wheel == row->route.wheel, "Synthetic slot and virtual SDL trial disagree");
    }
};

struct VirtualTrials {
    DiagnosticSDL first{true};
    DiagnosticPad second;
    SDLTrialPads handles;
    TrialPicker picker{Backend::SDL3};
    VirtualTrials() {
        first.attach();
        second.attach();
    }
    void record(Monitor& monitor, const std::string& pattern);
};

void VirtualTrials::record(Monitor& monitor, const std::string& pattern) {
    const SDL_JoystickID ids[] = {first.virtualId, second.virtualId};
    auto now = std::chrono::steady_clock::time_point{};
    const bool sweep = pattern == "buttons";
    PickedRecording trial(monitor, picker, now, sweep);
    for (auto* pad : {first.device, second.device}) {
        auto* j = SDL_GetGamepadJoystick(pad);
        require(j && SDL_IsJoystickVirtual(SDL_GetJoystickID(j)), "Expected a virtual gamepad");
        for (int axis : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER})
            require(SDL_SetJoystickVirtualAxis(j, axis, SDL_JOYSTICK_AXIS_MIN), "Trigger rest failed");
    }
    auto* j = SDL_GetGamepadJoystick(second.device);
    const bool select = pattern == "select" || pattern == "select-first" ||
                        pattern == "start-first" || pattern == "together";
    const bool start = pattern == "start" || (select && pattern != "select");
    const bool triggers = pattern == "triggers";
    const bool stick = pattern == "left" || pattern == "right";
    require(select || start || triggers || stick || sweep, "Unknown virtual trial");
    SyntheticSlot slot;
    auto quantize = [](double value) {
        return static_cast<Sint16>(std::lround(value * (value < 0 ? 32768 : 32767)));
    };
    auto axisValue = [&](int axis, double value) {
        require(SDL_SetJoystickVirtualAxis(j, axis, quantize(value)), "Virtual trial axis failed");
    };
    // Release South at zero and keep both ends of every trial neutral.
    for (int i = -10; trial.pending(now); ++i, now += std::chrono::milliseconds(20)) {
        const bool south = i >= -5 && i < 0;
        const bool back = select && i >= (pattern == "start-first" ? 50 : 25) && i < 175;
        const bool menu = start && i >= (pattern == "select-first" ? 50 : 25) && i < 150;
        require(SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, south) &&
                SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_BACK, back) &&
                SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_START, menu),
                "Virtual trial button failed");
        SyntheticSlot::Fields raw{};
        if (south) raw.wButtons |= 0x1000;
        if (back) raw.wButtons |= 0x0020;
        if (menu) raw.wButtons |= 0x0010;
        // Raw code pairs just inside both radial deadzones. Rounding the
        // components to four decimals would place both sticks outside.
        if (pattern == "together" && i >= 0) {
            const bool near = back && menu;
            raw.sThumbLX = near ? 6546 : 0;
            raw.sThumbLY = near ? -300 : 0;
            raw.sThumbRX = near ? 5232 : 0;
            raw.sThumbRY = near ? -320 : 0;
            require(SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, raw.sThumbLX) &&
                    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTY, -raw.sThumbLY) &&
                    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHTX, raw.sThumbRX) &&
                    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHTY, -raw.sThumbRY),
                    "Virtual pair deadzone test failed");
        }
        if (sweep && i >= 0) {
            // Independent physical codes. Pick was a separate south press.
            constexpr struct { SDL_GamepadButton sdl; std::uint16_t mask; } buttons[] = {
                {SDL_GAMEPAD_BUTTON_SOUTH, 0x1000}, {SDL_GAMEPAD_BUTTON_EAST, 0x2000},
                {SDL_GAMEPAD_BUTTON_WEST, 0x4000}, {SDL_GAMEPAD_BUTTON_NORTH, 0x8000},
                {SDL_GAMEPAD_BUTTON_LEFT_STICK, 0x0040}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, 0x0080},
                {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 0x0100}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 0x0200},
                {SDL_GAMEPAD_BUTTON_DPAD_UP, 0x0001}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 0x0008},
                {SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0x0004}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, 0x0002}
            };
            int begin = 50;
            for (const auto& button : buttons) {
                const bool held = i >= begin && i < begin + 25;
                require(SDL_SetJoystickVirtualButton(j, button.sdl, held), "Virtual sweep button failed");
                if (held) raw.wButtons |= button.mask;
                begin += 75;
            }
        } else if (triggers) {
            // Compare away from rounding ties. A separate adapter test
            // brackets the exact press and release thresholds on both APIs.
            const auto travel = [](int t) {
                if (t < 0 || t >= 124) return 0.;
                if (t < 24) return t / 24.;
                return t < 100 ? 1. : (124 - t) / 24.;
            };
            const auto lt = travel(i - 25), rt = travel(i - 75);
            raw.bLeftTrigger = static_cast<std::uint8_t>(std::lround(lt * 255));
            raw.bRightTrigger = static_cast<std::uint8_t>(std::lround(rt * 255));
            axisValue(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 2 * lt - 1);
            axisValue(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 2 * rt - 1);
        } else if (stick) {
            double radius = 0;
            if (i >= 25 && i < 50) radius = (i - 25) / 25.;
            if (i >= 50 && i < 175) radius = 1;
            if (i >= 175 && i < 200) radius = (200 - i) / 25.;
            const double angle = i < 50 || i >= 175 ? 0 : (i - 50) * 6.283185307179586 / 125;
            const bool left = pattern == "left";
            const double x = radius * std::sin(angle), y = radius * std::cos(angle);
            (left ? raw.sThumbLX : raw.sThumbRX) = quantize(x);
            (left ? raw.sThumbLY : raw.sThumbRY) = quantize(y);
            axisValue(left ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX, x);
            axisValue(left ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY, -y);
        }
        drainTrial(trial);
        slot.compare(raw, trial.update(handles.read(ids, 2), now));
    }
    trial.finish();
    if (sweep) {
        require(monitor.received == 1000 && monitor.pauses == 1 && monitor.edges == 4,
                "Incomplete or unexpected virtual button sweep");
        return;
    }
    const int edges = stick ? 0 : (triggers || pattern == "select-first") ? 2 : 1;
    require(monitor.received == 250 && monitor.pauses == int(start) && monitor.edges == edges,
            "Incomplete or unexpected virtual trial");
}

std::optional<ControllerFrame> tickRecovery(SDLDriver& driver, float seconds, RestingSDL& others) {
    SDL_UpdateGamepads();
    SDL_Event event{};
    InputAudit audit;
    const auto selected = driver.host().selected();
    auto resting = driver.host().sampledPad().value_or(Pad{});
    while (SDL_PollEvent(&event)) {
        if (selected) {
            if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
                require(event.gbutton.which == selected->id, "Another controller active during recovery");
            if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
                if (event.gaxis.which == selected->id) checkRestingAxis(resting, event.gaxis);
                else others.observe(event.gaxis);
            }
            audit.observe(*selected, event);
        }
        if (driver.handleEvent(event) && event.type != SDL_EVENT_GAMEPAD_REMOVED)
            throw std::runtime_error("SDL mapping changed during recovery");
        require(!driver.host().ambiguous(), "Ambiguous SDL events during recovery pick");
    }
    const auto frame = driver.tick(seconds);
    others.sample(driver.host().selected());
    require(audit.matches(driver.host().sampledPad().value_or(Pad{})),
            "Unexpected SDL button or hidden transition during recovery");
    return frame;
}

// Run the same scripted gestures through the compiled slot driver. This
// reader only supplies synthetic XInput fields, including on Windows.
void compareRecovery(XInputDriver& slots, const ControllerHost& sdl,
                     const std::optional<ControllerFrame>& result,
                     bool connected, bool reconnected, bool south, bool back, bool start) {
    const std::uint32_t slot = reconnected ? 0 : 3;
    const auto frame = tickXInputRecovery(slots, .020f, [&](std::uint32_t id) {
        if (!connected || id != slot) return Pad{};
        SyntheticSlot::Fields raw{};
        if (south) raw.wButtons |= 0x1000;
        if (back) raw.wButtons |= 0x0020;
        if (back && start) {
            raw.sThumbLX = 4096;
            raw.sThumbRY = -2048;
            raw.bLeftTrigger = 16;
        }
        if (start) raw.wButtons |= 0x0010;
        return decodeXInput(raw);
    });
    const auto& host = slots.host();
    require(host.selected().has_value() == sdl.selected().has_value() &&
            (!host.selected() || host.selected()->id == slot) &&
            host.sampledButtons() == sdl.sampledButtons() &&
            host.paused() == sdl.paused() && host.menu().page() == sdl.menu().page() &&
            host.menu().row() == sdl.menu().row() && frame.has_value() == result.has_value(),
            "Synthetic XInput and SDL recovery states differ");
    if (host.sampledPad()) {
        const auto& a = *host.sampledPad();
        const auto& b = sdl.sampledPad().value();
        require(std::abs(a.left.x - b.left.x) < .0001f && std::abs(a.left.y - b.left.y) < .0001f &&
                std::abs(a.right.x - b.right.x) < .0001f && std::abs(a.right.y - b.right.y) < .0001f &&
                std::abs(a.lt - b.lt) < .0021f && std::abs(a.rt - b.rt) < .0021f,
                "Synthetic XInput and SDL recovery axes differ");
    }
    if (frame) {
        const auto& game = frame->gameplay;
        require(game.held == result->gameplay.held && game.pressed == result->gameplay.pressed &&
                frame->wheel == result->wheel && !game.requestPause &&
                !game.movement.x && !game.movement.y && !game.lookDegrees.x && !game.lookDegrees.y,
                "Synthetic XInput and SDL recovery actions differ");
    }
}

void virtualRecovery(std::ostream& output) {
    DiagnosticSDL fixture(true);
    SDLDriver driver({}, ControllerProfile{}, SDLDriver::Discovery::VirtualOnly);
    RestingSDL others(SDLDriver::Discovery::VirtualOnly);
    XInputDriver slots;
    auto now = RecoveryCapture::Clock::time_point{};
    RecoveryCapture trial(output, "SDL_virtual", now);
    auto attach = [&] {
        fixture.attach();
        auto* j = SDL_GetGamepadJoystick(fixture.device);
        require(j && SDL_IsJoystickVirtual(fixture.virtualId), "Expected virtual recovery pad");
        for (int axis : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER})
            require(SDL_SetJoystickVirtualAxis(j, axis, SDL_JOYSTICK_AXIS_MIN), "Trigger rest failed");
    };
    attach();
    for (int i = 0; i <= 245; ++i) {
        if (i == 140) fixture.close();
        if (i == 160) attach();
        const auto during = [i](int start, int end) { return start <= i && i < end; };
        const bool south = during(5,10) || during(15,20) || during(120,125) ||
                           during(165,170) || during(180,185);
        const bool back = during(30,110) || during(200,220);
        const bool start = during(40,105);
        if (fixture.device) {
            auto* j = SDL_GetGamepadJoystick(fixture.device);
            // Small nonzero values under the deadzones distinguish a real
            // paused snapshot from the zeroed gameplay output.
            require(SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, start ? 4096 : 0) &&
                    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHTY, start ? 2048 : 0) &&
                    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFT_TRIGGER,
                                               start ? -28672 : SDL_JOYSTICK_AXIS_MIN),
                    "Virtual recovery axes failed");
            require(SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, south) &&
                    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_BACK, back) &&
                    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_START, start),
                    "Virtual recovery press failed");
        }
        const auto frame = tickRecovery(driver, .020f, others);
        compareRecovery(slots, driver.host(), frame, !during(140,160), i >= 160, south, back, start);
        const bool finished = trial.sample(driver.host(), frame, now);
        require(finished == (i == 245), "Unexpected virtual recovery result");
        now += std::chrono::milliseconds(20);
    }
}

#ifdef _WIN32
template<class Driver, class Tick>
void liveRecovery(std::ostream& output, const char* source, Driver& driver, Tick tick) {
    using Clock = RecoveryCapture::Clock;
    auto previous = Clock::now();
    RecoveryCapture trial(output, source, previous);
    for (;;) {
        const auto now = Clock::now();
        const auto frame = tick(driver, std::chrono::duration<float>(now - previous).count());
        previous = now;
        if (trial.sample(driver.host(), frame, Clock::now())) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}
#endif

void recovery(const char* directory, bool fixture, bool sdl) {
    Recording recording(directory, "recovery");
    if (fixture) virtualRecovery(recording.file);
#ifdef _WIN32
    else if (sdl) {
        DiagnosticSDL session(true);
        SDLDriver driver;
        RestingSDL others(SDLDriver::Discovery::All);
        liveRecovery(recording.file, "SDL_live", driver,
                     [&](SDLDriver& input, float seconds) { return tickRecovery(input, seconds, others); });
    } else {
        XInputDriver driver;
        liveRecovery(recording.file, "XInput_live", driver,
                     [](XInputDriver& input, float seconds) {
                         return tickXInputRecovery(input, seconds, readXInput);
                     });
    }
#else
    (void)sdl;
#endif
    recording.finish();
}

#ifdef _WIN32
struct LiveTrials {
    std::unique_ptr<DiagnosticSDL> session;
    SDLTrialPads handles;
    TrialPicker picker;
    explicit LiveTrials(bool useSDL) : picker(useSDL ? Backend::SDL3 : Backend::XInput) {
        if (useSDL) session = std::make_unique<DiagnosticSDL>(true);
    }
    void record(Monitor& monitor, bool sweep);
};

void LiveTrials::record(Monitor& monitor, bool sweep) {
    using Clock = std::chrono::steady_clock;
    PickedRecording trial(monitor, picker, Clock::now(), sweep);
    while (trial.pending(Clock::now())) {
        std::vector<PadSource> samples;
        if (session) {
            drainTrial(trial);
            int count = 0;
            std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), SDL_free);
            require(ids != nullptr && count <= 4, "Expected up to four SDL endpoints");
            samples = handles.read(ids.get(), count);
        } else {
            for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
                const auto pad = readXInput(slot);
                if (pad.connected) samples.push_back({{Backend::XInput, static_cast<std::uint32_t>(slot)}, pad});
            }
        }
        trial.update(samples, Clock::now());
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    trial.finish();
}

void live(Monitor& monitor, bool useSDL, int selected) {
    // Pin the first responding slot or the explicitly requested ordinal for this run.
    // No virtual input is created here. An OS-visible device may itself be emulated.
    using Clock = std::chrono::steady_clock;
    std::unique_ptr<DiagnosticSDL> session;
    if (useSDL) session = std::make_unique<DiagnosticSDL>(monitor.recording());
    else if (selected >= 0) monitor.pin({Backend::XInput, static_cast<std::uint32_t>(selected)});
    auto previous = Clock::now();
    const auto end = previous + std::chrono::seconds(5);
    int step = 0, count = 0;
    bool pinned = false;
    do {
        Pad pad;
        if (useSDL) {
            SDL_UpdateGamepads();
            if (monitor.recording()) {
                SDL_Event event{};
                while (SDL_PollEvent(&event)) monitor.handleEvent(event);
            }
            SDL_JoystickID* ids = SDL_GetGamepads(&count);
            require(ids != nullptr, "SDL enumeration failed");
            if (!pinned && count > selected) {
                session->device = SDL_OpenGamepad(ids[selected]);
                if (session->device) monitor.pin({Backend::SDL3, ids[selected]});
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

// One shortcut launch, eight independently armed sessions. The new folder
// owns the numbered run IDs. Only an observer can fill in either verdict.
void series(const char* directory, bool fixture, bool sdl) {
    namespace fs = std::filesystem;
    constexpr const char* names[] = {"select", "start", "select-first", "start-first",
                                     "together", "triggers", "left", "right"};
    require(fs::create_directory(directory), "Series needs a new directory");
    std::ofstream sheet;
    sheet.exceptions(std::ios::badbit | std::ios::failbit);
    sheet.open(fs::path(directory) / "trials.csv");
    sheet << "trial,run,keyboard,routing\n";
    int sequence = 0;
    for (auto name : names)
        sheet << name << ",pad-" << ++sequence << ",unobserved,unobserved\n";
    sheet << "recovery,,unobserved,unobserved\n";
    sheet.close();

    std::optional<VirtualTrials> scripted;
    if (fixture) scripted.emplace();
#ifdef _WIN32
    std::optional<LiveTrials> liveTrials;
    if (!fixture) liveTrials.emplace(sdl);
#endif
    sequence = 0;
    for (auto name : names) {
        Recording recording(directory, "input", ++sequence);
        Monitor monitor(fixture ? "SDL_virtual" : sdl ? "SDL_live" : "XInput_live", &recording);
        std::cerr << name << " - press and release South alone within ten seconds\n";
        if (scripted) {
            if (sequence > 1) scripted->picker.repick();
            scripted->record(monitor, name);
        }
#ifdef _WIN32
        else {
            if (sequence > 1) liveTrials->picker.repick();
            liveTrials->record(monitor, false);
        }
#endif
        recording.finish();
    }
}
} // namespace

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        const bool fixture = mode == "--virtual";
        const bool sweep = argc >= 3 && std::string(argv[2]) == "--buttons";
        if (sweep) require(argc == 4, "Expected --buttons directory");
        const bool record = sweep || (argc >= 3 && std::string(argv[2]) == "--record");
        const bool sdl = mode == "--sdl";
        const bool pick = sweep || (record && (argc == 5 || (fixture && argc == 6)) &&
                                    std::string(argv[4]) == "pick");
        const std::string pattern = fixture && pick && argc == 6 ? argv[5] : "select-first";
        require(pattern != "buttons", "Use --buttons directory for the button sweep");
#ifdef _WIN32
        require(fixture || sdl || mode == "--xinput", "Expected --virtual, --sdl or --xinput");
#else
        require(fixture, "Only --virtual is supported here");
#endif
        if (argc >= 3 && std::string(argv[2]) == "--series") {
            require(argc == 4, "Expected --series new-directory");
            series(argv[3], fixture, sdl);
            return 0;
        }
        if (argc >= 3 && std::string(argv[2]) == "--recover") {
            require(argc == 4, "Expected --recover directory");
            recovery(argv[3], fixture, sdl);
            return 0;
        }
#ifdef _WIN32
        require(record ? (pick || argc == (fixture ? 4 : 5)) : (argc <= (fixture ? 3 : 4)),
                "Expected [new.png [device]] or --record directory [device required for live]");
        int selected = sdl ? 0 : -1;
        if (!fixture && !pick && (record || argc == 4)) {
            const std::string id = argv[argc - 1];
            require(id.size() == 1 && id[0] >= '0' && id[0] <= '3', "Expected a device index 0-3 or pick with --record");
            selected = id[0] - '0';
        }
#else
        require(fixture && (argc == 2 || (record && argc == 4) || pick),
                "pad_monitor --virtual [--record directory [pick] | --buttons directory | --series new-directory | --recover directory]");
#endif
        std::optional<Recording> recording;
        if (record) recording.emplace(argv[3], sweep ? "buttons" : "input");
        Monitor monitor(fixture ? "SDL_virtual" : sdl ? "SDL_live" : "XInput_live",
                        record ? &*recording : nullptr);
        if (fixture && pick) VirtualTrials{}.record(monitor, sweep ? "buttons" : pattern);
        else if (fixture) exercise(monitor);
#ifdef _WIN32
        else if (pick) LiveTrials(sdl).record(monitor, sweep);
        else live(monitor, sdl, selected);
        if (!record && argc >= 3)
            capture(argv[2], monitor.source, monitor.peak, monitor.received, monitor.edges, monitor.pauses);
#endif
        if (record) recording->finish();
        std::cerr << monitor.source << " connected samples=" << monitor.received
                  << " action edges=" << monitor.edges << " pause requests=" << monitor.pauses
                  << (fixture ? " virtual assertions passed" : "") << '\n';
        return monitor.received ? 0 : 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
