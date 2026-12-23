// Headless only. The fixture owns a virtual SDL pad and an injected XInput slot.
#include "controller_driver.hpp"
#include "diagnostic_sdl.hpp"
#include <chrono>
#include <fstream>
#include <iostream>

using namespace pp::input;
namespace fs = std::filesystem;
namespace {
constexpr float dt = 1.f / 60;
constexpr auto X = Backend::XInput, S = Backend::SDL3;
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

std::string contents(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    require(input.good(), "Missing fixture file");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

struct Fixture {
    DiagnosticSDL& pad;
    ControllerHost host;
    std::uint32_t slot = 1;

    Fixture(DiagnosticSDL& pad, Backend backend, ControllerSetup settings)
        : pad(pad), host(backend, settings.menu, settings.profile) {}

    void pump() {
        SDL_UpdateGamepads();
        SDL_Event event{};
        while (SDL_PollEvent(&event)) handleSDLInputEvent(host, event);
    }

    std::optional<ControllerFrame> tick(Control key = Control::Count, bool pair = false) {
        Pad current;
        current.connected = true;
        current.left.y = .207f;
        current.right.x = -.317f;
        current.lt = .42f;
        current.rt = .46f;
        if (key != Control::Count) current.buttons.set(index(key));
        if (pair) current.buttons.set(index(Control::Back));
        const bool sdl = host.backend() == S;
        if (sdl) {
            auto* joystick = SDL_GetGamepadJoystick(pad.device);
            require(joystick && SDL_IsJoystickVirtual(pad.virtualId), "Virtual fixture required");
            for (std::size_t i = 0; i < index(Control::LT); ++i)
                require(SDL_SetJoystickVirtualButton(joystick, sdlButtons[i], current.buttons[i]),
                        "Virtual button failed");
            require(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, -6783) &&
                    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, -10388) &&
                    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -5243) &&
                    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -2621),
                    "Virtual drift failed");
            pump();
            if (host.selected()) return pollSDL(host, pad.device, dt);
            current = readSDL(pad.device);
        } else if (host.selected()) {
            return pollXInputWithReader(host, dt, [&](std::uint32_t id) {
                return id == slot ? current : Pad{};
            });
        }
        host.pick({{{host.backend(), sdl ? pad.virtualId : slot}, current}});
        return {};
    }

    void tap(Control key) {
        require(!tick(key) && !tick() && host.paused(), "Menu input escaped pause");
    }
    void pick() {
        require(!host.selected() && !host.sampledPad() && host.paused(), "Stale selection or sample");
        tap(Control::South); // held on arrival, release only arms the picker
        require(!host.selected(), "Held Confirm picked a pad");
        tap(Control::South);
        require(host.selected() && host.selected()->backend == host.backend() && !host.sampledPad(),
                "Fresh selection failed or forwarded sample");
        require(!tick() && host.paused(), "Selection resumed gameplay");
    }
    void disconnect() {
        const auto old = host.selected().value();
        if (old.backend == X) {
            require(!pollXInputWithReader(host, dt, [](std::uint32_t) { return Pad{}; }),
                    "Lost slot emitted gameplay");
            slot = (slot + 1) % 4;
        } else {
            pad.close();
            pump();
            require(!host.selected(), "SDL removal did not invalidate selection");
            pad.attach();
        }
        pick();
        require(host.selected()->id != old.id, "Expected a different endpoint");
    }
    void change(Backend destination) {
        const auto old = host.selected().value();
        require(host.switchBackend(destination) && !host.selected() && host.paused() &&
                !host.sampledPad() && !host.ambiguous(), "Handoff kept old input");
        require(!host.invalidate(old) && !host.update(old, {}, dt), "Stale endpoint accepted");
        pick();
    }
    void preview() {
        tap(Control::Down);
        tap(Control::South);
        for (int i = 0; i < 5; ++i) tap(Control::Up);
        tap(Control::South);
        tap(Control::West);
        for (int i = 0; i < 121; ++i) require(!tick(), "Idle check emitted gameplay");
        tap(Control::North);
        const auto& menu = host.menu();
        require(menu.analogTest().value().previewed && menu.canUndo() && !menu.savedGeneration() &&
                menu.draft().sticks.moveDeadzone == .32f && !host.pausedAnalog().value().atRest(),
                "Expected unsaved calibration");
    }
    void cleanDraft() const {
        const auto& menu = host.menu();
        require(menu.page() == Page::Pause && !menu.analogTest() && !menu.canUndo() &&
                !menu.savedGeneration() && menu.draft().sticks.moveDeadzone == .20f &&
                host.profile().triggers.left.release == 40, "Uncommitted adjustment survived");
    }
    void resumeCalibrated() {
        const auto& active = host.profile();
        require(active.sticks.swapSticks && active.toggleCrouch &&
                active.sticks.moveDeadzone == .32f && active.sticks.lookDeadzone == .21f &&
                active.triggers.left.release == 45 && active.triggers.right.release == 50 &&
                host.pausedAnalog().value().atRest(), "Applied calibration lost");
        require(!tick(Control::South) && !host.paused(), "Explicit Resume failed");
        for (auto key : {Control::South, Control::Count}) {
            const auto frame = tick(key).value().gameplay;
            require(frame.held.none() && frame.pressed.none() && !frame.movement.x && !frame.movement.y &&
                    !frame.lookDegrees.x && !frame.lookDegrees.y, "Stale input after Resume");
        }
    }
};

void fractionalProfile(DiagnosticSDL& pad, const fs::path& root, Backend first) {
    require(fs::create_directory(root), "Expected fresh player directory");
    ControllerProfile initial;
    initial.sticks.swapSticks = true;
    initial.sticks.moveDeadzone = .316f;
    initial.sticks.lookDeadzone = .206f;
    initial.toggleCrouch = true;
    saveProfile(root, initial);
    const auto original = root / "pad-profile-1" / "controls.txt";
    const auto before = contents(original);
    Fixture f(pad, first, openControllerSettings(root));
    f.pick();
    f.preview();
    f.tap(Control::East);
    for (int i = 0; i < 3; ++i) f.tap(Control::Down);
    f.tap(Control::South);
    require(f.host.menu().savedGeneration() == 2 && contents(original) == before,
            "Fractional calibration changed the original generation");
    f.resumeCalibrated();
    Fixture restored(pad, first == X ? S : X, openControllerSettings(root));
    restored.pick();
    restored.resumeCalibrated();
    std::cout << root.filename() << " fractional profile calibrated to 32% and 21% and reloaded\n";
}

void run(DiagnosticSDL& pad, const fs::path& root, Backend first) {
    const auto second = first == X ? S : X;
    require(fs::create_directory(root), "Expected fresh player directory");
    ControllerProfile initial;
    initial.sticks.swapSticks = true;
    initial.toggleCrouch = true;
    saveProfile(root, initial);
    const auto original = root / "pad-profile-1" / "controls.txt";
    const auto before = contents(original);
    Fixture f(pad, first, openControllerSettings(root));
    require(!f.tick() && !f.tick(Control::South) && !f.host.selected(), "Expected pending pick");
    require(f.host.switchBackend(second) && !f.tick() && !f.host.selected(),
            "Release completed a previous backend's pick");
    require(f.host.switchBackend(first), "Could not return to initial backend");
    f.pick();
    f.preview();
    require(!f.host.switchBackend(first) && f.host.menu().canUndo(), "Same backend lost draft");
    bool invalid = false;
    try { f.host.switchBackend(static_cast<Backend>(-1)); }
    catch (const std::invalid_argument&) { invalid = true; }
    require(invalid && f.host.backend() == first && f.host.selected() && f.host.menu().canUndo(),
            "Invalid backend changed the session");
    f.disconnect();
    f.cleanDraft();
    f.preview();
    f.change(second);
    f.cleanDraft();
    f.preview();
    f.tap(Control::East);
    for (int i = 0; i < 3; ++i) f.tap(Control::Down);
    f.tap(Control::South);
    require(f.host.menu().savedGeneration() == 2, "Apply used wrong generation");
    const auto applied = root / "pad-profile-2" / "controls.txt";
    const auto saved = contents(applied);
    f.resumeCalibrated();
    require(f.tick(Control::East).value().gameplay.held[index(Action::Crouch)] &&
            f.tick(Control::Back).value().gameplay.held[index(Action::Crouch)], "Missing toggle");
    f.change(first); // discard a latched toggle and pending Select release
    f.resumeCalibrated();
    f.disconnect();
    f.resumeCalibrated();
    require(!f.tick(Control::Start, true) && f.host.paused(), "Pair failed to pause");
    f.host.setInterrupted(Interruption::Overlay, true);
    f.host.setInterrupted(Interruption::FocusLost, true);
    require(f.host.switchBackend(second), "Blocked handoff failed");
    f.host.setInterrupted(Interruption::Overlay, false);
    f.tap(Control::South);
    require(f.host.blocked() && !f.host.selected(), "Handoff dropped an interruption");
    f.host.setInterrupted(Interruption::FocusLost, false);
    f.pick();
    f.resumeCalibrated();

    // Simulate a writer interrupted before the rename. Even a valid file
    // must remain unpublished. Both the live editor and restart must notice.
    require(!f.tick(Control::Start) && !f.tick(), "Expected Pause");
    f.tap(Control::Down);
    f.tap(Control::South);
    f.tap(Control::Right);
    f.tap(Control::Up);
    f.tap(Control::Up);
    const auto pending = root / "pad-profile-3";
    require(fs::create_directory(pending), "Expected new reservation");
    fs::copy_file(original, pending / "controls.partial");
    bool rejected = false;
    try { f.tap(Control::South); } catch (const ProfileConflict&) { rejected = true; }
    require(rejected && f.host.paused() && f.host.menu().canUndo() &&
            f.host.menu().savedGeneration() == 2, "Stale Apply bypassed interrupted save");
    f.disconnect();
    require(!f.host.menu().canUndo() && f.host.menu().draft().sticks.moveDeadzone == .32f &&
            f.host.menu().savedGeneration() == 2, "Lost controller retained conflicting edit");
    f.resumeCalibrated();
    Fixture restored(pad, second, openControllerSettings(root, ProfileRecovery::Prompt));
    restored.pick();
    restored.tap(Control::Up);
    require(restored.host.menu().row() == index(RecoveryRow::LastVerified), "Missing verified save");
    restored.change(first);
    const auto* recovery = restored.host.menu().pendingRecovery();
    require(recovery && recovery->skipped == 1 && recovery->latest && recovery->latest->generation == 2 &&
            restored.host.menu().row() == index(RecoveryRow::Cancel), "Handoff bypassed recovery");
    restored.tap(Control::Up);
    restored.tap(Control::South);
    restored.resumeCalibrated();
    require(contents(original) == before && contents(applied) == saved &&
            contents(pending / "controls.partial") == before && !fs::exists(pending / "controls.txt") &&
            scanProfiles(root).newest == 3, "Recovery changed files");
    std::cout << root.filename() << " pending pick, preview loss, Apply, reconnect, nested pause, pair, conflict and recovery passed\n";
}
} // namespace

int main() try {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::current_path() / ("calibration handoff " + std::to_string(stamp));
    require(fs::create_directory(root), "Expected fresh fixture root");
    std::cout << "Offline handoff diagnostic in " << root << '\n';
    DiagnosticSDL pad(true);
    pad.attach();
    run(pad, root / "XInput_synthetic-to-SDL_virtual", X);
    run(pad, root / "SDL_virtual-to-XInput_synthetic", S);
    fractionalProfile(pad, root / "fractional-XInput-to-SDL", X);
    fractionalProfile(pad, root / "fractional-SDL-to-XInput", S);
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
