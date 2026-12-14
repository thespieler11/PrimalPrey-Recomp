// Offline only. Verify default host dispatch after selection and Resume.
// Emit identities, never source command text, OS input or a game operation.
#include "controller_driver.hpp"
#ifdef PREY_INPUT_SDL
#include "diagnostic_sdl.hpp"
#endif
#include <cmath>
#include <filesystem>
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

// A new process reads each saved setup on --reload. No input crosses into the OS.
template<class Driver, class Poll>
void profileTrace(Driver& driver, Poll poll, bool save, bool migrate, bool recover) {
    const auto& host = driver.host();
    const auto& menu = host.menu();
    auto tick = [&](Control key = Control::Count, bool pair = false) {
        return poll(key, Vec{}, pair);
    };
    auto tap = [&](Control key) {
        require(!tick(key) && !tick(), "Menu leaked gameplay");
    };
    auto go = [&](std::size_t target) {
        for (auto n = index(SettingsRow::Count); n > 0 && menu.row() != target; --n)
            tap(Control::Down);
        require(menu.row() == target, "Cannot reach settings row");
    };
    auto resume = [&] {
        require(host.paused() && menu.page() == Page::Pause && !tick(), "Expected Pause");
        require(!tick(Control::South) && !host.paused(), "Resume blocked");
        checkOutput(tick(Control::South).value()); // held Confirm must stay muted
        checkOutput(tick().value());
    };
    require(!tick(), "Unexpected startup output");
    tap(Control::South);
    require(host.selected().has_value() && !tick(), "Pick failed");
    if (recover) {
        require(menu.pendingRecovery() && menu.pendingRecovery()->latest &&
                menu.pendingRecovery()->latest->generation == 1 && !host.profile().toggleCrouch,
                "Expected unconfirmed recovery");
        go(index(RecoveryRow::LastVerified));
        require(!tick(Control::Start, true) && !tick() && menu.pendingRecovery() &&
                menu.row() == index(RecoveryRow::LastVerified), "Pair changed recovery");
        require(!tick(Control::South) && !tick(Control::South) && !tick() &&
                menu.page() == Page::Pause && host.paused() && host.profile().toggleCrouch,
                "Expected recovery without Resume");
    }
    if (migrate) {
        const auto& profile = host.profile();
        require(!profile.toggleCrouch && !profile.toggleWalk &&
                profile.bindings[0] == Action::Crouch && profile.bindings[1] == Action::LegacyQ,
                "Legacy hold or remap missing before Apply");
    }
    if (save || migrate) {
        tap(Control::Down);
        tap(Control::South);
        require(menu.page() == Page::Controls, "Controls unavailable");
        go(index(SettingsRow::CrouchMode));
        tap(Control::Right);
        if (save) {
            go(index(SettingsRow::FirstBinding));
            tap(Control::South);
            tap(Control::Right);
            tap(Control::South);
            require(menu.page() == Page::Conflict && menu.canSwap(), "Swap unavailable");
            go(index(ConflictRow::Swap));
            tap(Control::South);
        }
        go(index(SettingsRow::Apply));
        tap(Control::South);
        require(menu.savedGeneration() == (migrate ? 2 : 1), "Save failed");
    }
    require(host.profile().bindings[0] == Action::Crouch &&
            host.profile().bindings[1] == Action::LegacyQ && host.profile().toggleCrouch,
            "Applied remap or toggle missing");
    resume();
    checkOutput(tick(Control::East).value(), Action::LegacyQ, Action::LegacyQ);
    checkOutput(tick().value());
    checkOutput(tick(Control::South).value(), Action::Crouch, Action::Crouch);
    checkOutput(tick().value(), Action::None, Action::Crouch);
    require(!tick(Control::Start, true) && !tick(Control::Start, true) && !tick(),
            "Select and Start leaked gameplay");
    resume(); // no queued Mission and no stale toggle
    tap(Control::Down);
    require(menu.page() == Page::Controls, "Settings shortcut failed");
    go(index(SettingsRow::CrouchMode));
    tap(Control::Left);
    require(!menu.draft().toggleCrouch && menu.canUndo(), "Expected uncommitted edit");
    driver.setInterrupted(Interruption::Overlay, true);
    driver.setInterrupted(Interruption::FocusLost, true);
    driver.setInterrupted(Interruption::Overlay, false);
    require(host.blocked() && !tick(Control::South), "Nested block cleared early");
    driver.setInterrupted(Interruption::FocusLost, false);
    require(!tick(Control::South) && host.paused() && host.profile().toggleCrouch &&
            menu.draft().toggleCrouch && !menu.canUndo(), "Interrupted edit or Confirm leaked");
    resume();
    checkOutput(tick(Control::South).value(), Action::Crouch, Action::Crouch);
    checkOutput(tick().value(), Action::None, Action::Crouch);
}

std::int16_t quantize(float v) {
    return static_cast<std::int16_t>(std::lround(v * (v < 0 ? 32768.f : 32767.f)));
}
} // namespace

int main(int argc, char** argv) try {
    namespace fs = std::filesystem;
    const std::string mode = argc > 1 ? argv[1] : "";
    const bool save = mode == "--save", recover = mode == "--recover";
    const bool migrate = mode == "--migrate";
    require(argc == 1 || (argc == 3 && (save || recover || migrate || mode == "--reload" ||
                                         mode == "--no-valid")),
            "Expected no arguments or --save|--reload|--recover|--migrate|--no-valid <diagnostic folder>");
    const fs::path root = argc == 3 ? argv[2] : "";
    if (save) require(fs::create_directory(root), "Save needs a fresh diagnostic folder");
    if (mode == "--no-valid") {
        bool stopped = false, unavailable = false;
        try { openControllerSettings(root); }
        catch (const ProfileRecoveryRequired& error) { stopped = error.skipped && !error.hasVerified; }
        require(stopped, "Expected explicit recovery without a valid generation");
        try { openControllerSettings(root, ProfileRecovery::LastVerified); }
        catch (const std::runtime_error&) { unavailable = true; }
        const auto defaults = openControllerSettings(root, ProfileRecovery::Defaults);
        require(unavailable && !defaults.generation && !defaults.sourceVersion &&
                !defaults.needsMigration() && defaults.skipped &&
                defaults.profile.bindings == ControllerProfile{}.bindings, "Invalid fallback");
        std::cout << "No verified generation, explicit defaults only, skipped " << defaults.skipped << '\n';
        return 0;
    }
    auto setup = [&](const char* name) -> ControllerSetup {
        if (mode.empty()) return {ControlsMenu{}, ControllerProfile{}, {}, 0};
        const auto dir = root / name;
        if (save) require(fs::create_directory(dir), "Expected fresh settings directory");
        if (recover) {
            bool stopped = false;
            try { openControllerSettings(dir); }
            catch (const ProfileRecoveryRequired& error) { stopped = error.skipped && error.hasVerified; }
            require(stopped, "Unexpected recovery without confirmation");
            const auto defaults = openControllerSettings(dir, ProfileRecovery::Defaults);
            require(defaults.skipped && !defaults.generation && !defaults.profile.toggleCrouch,
                    "Explicit defaults unavailable");
        }
        auto settings = openControllerSettings(dir, recover ? ProfileRecovery::LastVerified :
                                                             ProfileRecovery::RequireClean);
        require((save ? !settings.generation : settings.generation == 1) &&
                (settings.skipped != 0) == recover, "Unexpected startup generation");
        require(settings.needsMigration() == migrate &&
                (save ? !settings.sourceVersion : settings.sourceVersion.has_value()),
                "Unexpected startup format");
        if (recover) return openControllerSettings(dir, ProfileRecovery::Prompt);
        return settings;
    };
    std::ostringstream log;
    if (mode.empty()) log << "source,controller_intent,session_output\n";
    auto run = [&](auto& driver, auto poll, const char* name) {
        if (mode.empty()) return trace(driver, poll, name, log);
        profileTrace(driver, poll, save, migrate, recover);
        const auto scan = scanProfiles(root / name);
        const auto generation = migrate ? 2 : 1;
        require(scan.latest && scan.latest->generation == generation &&
                scan.latest->version == currentProfileVersion && scan.latest->profile.toggleCrouch,
                "Interrupted edit changed storage");
        log << name << ' ' << mode << " generation " << generation << ", skipped " << scan.skipped
            << (recover ? ", controller recovery" : "") << ", swap, toggle, pair and interruption passed\n";
    };
    auto xs = setup("XInput_synthetic");
    XInputDriver x(xs.menu, xs.profile);
    run(x, [&](Control button, Vec stick, bool pair = false) {
        struct {
            std::uint16_t wButtons{};
            std::uint8_t bLeftTrigger{}, bRightTrigger{};
            std::int16_t sThumbLX{}, sThumbLY{}, sThumbRX{}, sThumbRY{};
        } raw;
        if (button != Control::Count) raw.wButtons = xinputMasks.at(index(button));
        if (pair) raw.wButtons |= xinputMasks.at(index(Control::Back));
        raw.sThumbRX = quantize(stick.x);
        raw.sThumbRY = quantize(stick.y);
        return x.tickWithReader(dt, [&](std::uint32_t id) { return id == 2 ? decodeXInput(raw) : Pad{}; });
    }, "XInput_synthetic");
#ifdef PREY_INPUT_SDL
    DiagnosticSDL fixture(true);
    fixture.attach();
    auto ss = setup("SDL_virtual");
    SDLDriver sdl(ss.menu, ss.profile, SDLDriver::Discovery::VirtualOnly);
    auto* pad = SDL_GetGamepadJoystick(fixture.device);
    require(pad && SDL_IsJoystickVirtual(SDL_GetJoystickID(pad)), "Expected SDL fixture");
    for (int axisId : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER})
        require(SDL_SetJoystickVirtualAxis(pad, axisId, SDL_JOYSTICK_AXIS_MIN), "Trigger init failed");
    run(sdl, [&](Control button, Vec stick, bool pair = false) {
        for (std::size_t i = 0; i < index(Control::LT); ++i)
            require(SDL_SetJoystickVirtualButton(pad, sdlButtons[i],
                    i == index(button) || (pair && i == index(Control::Back))), "Button failed");
        require(SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX, quantize(stick.x)) &&
                SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY, quantize(-stick.y)), "Stick failed");
        SDL_UpdateGamepads();
        SDL_Event event{};
        while (SDL_PollEvent(&event)) sdl.handleEvent(event);
        return sdl.tick(dt);
    }, "SDL_virtual");
#endif
    std::cout << log.str();
    return 0;
} catch (const std::exception& error) {
    std::cerr << "Host route audit failed. " << error.what() << '\n';
    return 1;
}
