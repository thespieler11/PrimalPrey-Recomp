// Offline only. Verify default host dispatch after selection and Resume.
// Emit identities, never source command text, OS input or a game operation.
#include "controller_driver.hpp"
#ifdef PREY_INPUT_SDL
#include "diagnostic_sdl.hpp"
#endif
#include <chrono>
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

// Start with movement strong enough to navigate the menu and both triggers
// above release. Recovery must stay usable before the player can tune them.
template<class Driver, class SamplePad>
void driftTrace(Driver& driver, SamplePad sample, const char* name, std::ostream& log) {
    const auto& host = driver.host();
    const auto& menu = host.menu();
    Pad p;
    p.left.y = .72f;
    p.right.x = -.31f;
    p.lt = .47f;
    p.rt = .62f;
    auto tick = [&](Control key = Control::Count, bool pair = false) {
        p.buttons.reset();
        if (key != Control::Count) p.buttons.set(index(key));
        if (pair) p.buttons.set(index(Control::Back));
        require(!sample(p) && host.paused(), "Unexpected gameplay during recovery");
    };
    auto tap = [&](Control key) { tick(key); tick(); };
    auto expect = [&](bool left, bool right, bool lt, bool rt) {
        const auto rest = host.pausedAnalog();
        require(rest && rest->leftCentered == left && rest->rightCentered == right &&
                rest->ltReleased == lt && rest->rtReleased == rt, "Wrong physical release hint");
    };
    tick();
    require(!host.pausedAnalog(), "Unselected input produced a hint");
    tap(Control::South);
    require(host.selected() && !host.pausedAnalog(), "Unexpected selection sample");
    for (int i = 0; i < 48; ++i) {
        tick();
        require(menu.pendingRecovery() && menu.row() == index(RecoveryRow::Cancel),
                "Drift navigated the recovery page");
    }
    expect(false, false, false, false);
    const auto observed = host.sampledPad().value();
    require(std::abs(observed.left.y - p.left.y) < .001f &&
            std::abs(observed.right.x - p.right.x) < .001f &&
            std::abs(observed.lt - p.lt) < .003f && std::abs(observed.rt - p.rt) < .003f,
            "Drift did not reach the selected driver");
    log << name << " sampled left Y " << observed.left.y << ", right X " << observed.right.x
        << ", LT " << observed.lt << ", RT " << observed.rt << '\n';
    tap(Control::Up);
    require(menu.row() == index(RecoveryRow::LastVerified), "D-pad blocked by drift");
    driver.setInterrupted(Interruption::Overlay, true);
    driver.setInterrupted(Interruption::FocusLost, true);
    tick(Control::South);
    driver.setInterrupted(Interruption::Overlay, false);
    tick(Control::South);
    require(host.blocked() && !host.pausedAnalog(), "Stale hints while blocked");
    driver.setInterrupted(Interruption::FocusLost, false);
    tick(Control::South);
    tick();
    require(menu.pendingRecovery() && menu.row() == index(RecoveryRow::Cancel),
            "Interrupted confirmation crossed a pause boundary");
    tap(Control::Up);
    tick(Control::Start, true);
    tick();
    require(menu.pendingRecovery() && menu.row() == index(RecoveryRow::LastVerified),
            "Select+Start changed the recovery choice");
    tap(Control::South);
    require(menu.page() == Page::Pause && host.profile().sticks.swapSticks,
            "D-pad recovery failed under drift");
    expect(false, false, false, false);
    tap(Control::South);

    tap(Control::Down);
    tap(Control::South);
    for (int i = 0; i < 5; ++i) tap(Control::Up);
    tap(Control::South);
    require(menu.analogTest() && menu.analogTest()->idle.state == IdleState::Off,
            "Test page should wait for explicit idle measurement");
    p.left.y = .207f;
    p.right.x = -.317f;
    p.lt = .32f;
    p.rt = .56f;
    tap(Control::West);
    for (int i = 0; i < 121; ++i) tick();
    const auto idle = menu.analogTest().value().idle;
    require(idle.state == IdleState::Complete && idle.left.setting == SettingsRow::LookDeadzone &&
            idle.right.setting == SettingsRow::MoveDeadzone && idle.left.suggestedPercent == 21 &&
            idle.right.suggestedPercent == 32 && idle.lt.suggestedPercent == 35 &&
            idle.rt.suggestedPercent == 60, "Unexpected calibration advice");
    require(!menu.canUndo() && !menu.savedGeneration() && menu.draft().sticks.lookDeadzone == .15f &&
            host.profile().triggers.left.release == 25, "Idle check edited settings");
    log << name << " suggested percentages for look, movement, LT and RT release "
        << *idle.left.suggestedPercent << ' ' << *idle.right.suggestedPercent << ' '
        << *idle.lt.suggestedPercent << ' ' << *idle.rt.suggestedPercent << '\n';
    require(menu.analogTest()->canPreview(), "No eligible preview");
    p.buttons.set(index(Control::North)).set(index(Control::Back)).set(index(Control::Start));
    require(!sample(p) && host.paused(), "Chord left Test");
    tick(Control::North);
    tick();
    require(!menu.canUndo() && menu.analogTest()->canPreview(), "Chord staged a preview");
    tap(Control::North);
    require(menu.analogTest()->previewed && menu.analogTest()->centered && menu.analogTest()->released &&
            menu.draft().sticks.moveDeadzone == .32f && menu.draft().sticks.lookDeadzone == .21f &&
            menu.draft().triggers.left.release == 35 && menu.draft().triggers.right.release == 60 &&
            menu.canUndo() && !menu.savedGeneration(), "Preview failed");
    expect(false, false, false, false); // Resume still checks the active profile
    tap(Control::West);
    for (int i = 0; i < 121; ++i) tick();
    require(menu.analogTest()->idle.state == IdleState::Complete && !menu.analogTest()->canPreview(),
            "Already neutral settings offered another preview");
    tap(Control::North);
    tap(Control::East);
    tap(Control::Down);
    require(menu.row() == index(SettingsRow::Undo), "Expected Undo");
    tap(Control::South);
    require(!menu.canUndo() && menu.draft().sticks.moveDeadzone == .30f &&
            menu.draft().sticks.lookDeadzone == .15f && menu.draft().triggers.left.release == 25 &&
            menu.draft().triggers.right.release == 50, "Undo did not restore all four settings");
    tap(Control::Up);
    tap(Control::South);
    p.rt = .90f;
    tap(Control::West);
    for (int i = 0; i < 121; ++i) tick();
    require(menu.analogTest()->idle.rt.advice == IdleAdvice::Limit &&
            menu.analogTest()->idle.left.advice == IdleAdvice::Increase &&
            !menu.analogTest()->canPreview(), "Offered a partial preview at a trigger limit");
    tap(Control::North);
    require(!menu.canUndo() && !menu.analogTest()->previewed, "Applied a partial preview");
    log << name << " chord suppression, draft preview, neutral retest, grouped Undo and limit passed\n";
    p.rt = .56f;
    tap(Control::West);
    tick(Control::Start, true);
    tick();
    require(menu.analogTest()->idle.state == IdleState::Retry, "Pair contaminated idle measurement");
    tap(Control::West);
    driver.setInterrupted(Interruption::Overlay, true);
    driver.setInterrupted(Interruption::Overlay, false);
    tick();
    require(!menu.analogTest() && menu.page() == Page::Pause, "Interrupted calibration survived");

    // The recovered profile swaps sticks and has asymmetric trigger releases.
    // Each test leaves just one physical control outside its neutral range.
    auto veto = [&](bool left, bool right, bool lt, bool rt) {
        tick();
        expect(left, right, lt, rt);
        tap(Control::South);
        require(menu.page() == Page::Pause && menu.row() == index(PauseRow::Resume),
                "Expected Resume to stay selected");
    };
    p = {};
    p.left.x = p.right.x = .18f;
    veto(false, true, true, true);
    p.left.x = 0;
    p.right = {.24f, .20f};
    veto(true, false, true, true);
    p.right = {};
    p.lt = p.rt = .32f;
    veto(true, true, false, true);
    p.lt = 0;
    p.rt = .56f;
    veto(true, true, true, false);
    // Holding a rejected Confirm through centering cannot resume.
    tick(Control::South);
    p.rt = 0;
    tick(Control::South);
    tick();
    expect(true, true, true, true);
    p.buttons.set(index(Control::South));
    require(!sample(p) && !host.paused() && !host.pausedAnalog(), "Fresh Resume failed");
    checkOutput(sample(p).value());
    checkOutput(sample(Pad{}).value());
    log << name << " recovery, interruption, pair, four individual vetoes and fresh Resume passed\n";
}

// Each invocation gets fresh driver state. The replay exchanges the two
// complete profile histories before starting the read-only verification.
template<class Driver, class SamplePad>
void calibrationTrace(Driver& driver, SamplePad sample, bool reload) {
    const auto& host = driver.host();
    const auto& menu = host.menu();
    Pad p;
    p.left.y = .207f;
    p.right.x = -.317f;
    p.lt = .42f;
    p.rt = .46f;
    auto tick = [&](Control key = Control::Count) {
        p.buttons.reset();
        if (key != Control::Count) p.buttons.set(index(key));
        require(!sample(p) && host.paused(), "Calibration leaked gameplay");
    };
    auto tap = [&](Control key) { tick(key); tick(); };
    auto go = [&](SettingsRow target) {
        for (auto n = index(SettingsRow::Count); n && menu.row() != index(target); --n)
            tap(Control::Down);
        require(menu.page() == Page::Controls && menu.row() == index(target), "Cannot reach calibration row");
    };
    auto preview = [&] {
        go(SettingsRow::Test);
        tap(Control::South);
        tap(Control::West);
        for (int i = 0; i < 121; ++i) tick();
        require(menu.analogTest().value().canPreview(), "Missing complete calibration");
        tap(Control::North);
        require(menu.analogTest()->previewed && menu.analogTest()->centered &&
                menu.analogTest()->released && !host.pausedAnalog().value().atRest() &&
                !menu.savedGeneration(), "Expected draft-only preview");
    };
    tick();
    tap(Control::South);
    tick();
    require(host.selected() && menu.page() == Page::Pause, "Calibration pick failed");
    if (!reload) {
        tap(Control::Down);
        tap(Control::South);
        preview();
        driver.setInterrupted(Interruption::Overlay, true);
        driver.setInterrupted(Interruption::Overlay, false);
        tick();
        require(menu.page() == Page::Pause && !menu.canUndo() && !menu.savedGeneration() &&
                menu.draft().sticks.moveDeadzone == .20f, "Interrupted preview persisted");
        tap(Control::Down);
        tap(Control::South);
        go(SettingsRow::InvertY);
        tap(Control::Right);
        preview();
        tap(Control::East);
        go(SettingsRow::Undo);
        tap(Control::South);
        require(!menu.canUndo() && menu.draft().sticks.invertStickY &&
                menu.draft().sticks.moveDeadzone == .20f && menu.draft().sticks.lookDeadzone == .16f &&
                menu.draft().triggers.left.release == 40 && menu.draft().triggers.right.release == 40,
                "Undo did not preserve the previous draft");
        preview();
        tap(Control::East);
        go(SettingsRow::Apply);
        tap(Control::South);
        require(menu.savedGeneration() == 2 && !menu.canUndo(), "Calibration Apply failed");
    }
    const auto& active = host.profile();
    require(host.pausedAnalog().value().atRest() && active.sticks.swapSticks &&
            active.sticks.invertStickY && active.sticks.lookDeadzone == .21f &&
            active.sticks.moveDeadzone == .32f && active.triggers.left.release == 45 &&
            active.triggers.right.release == 50 && active.triggers.left.press == 55 &&
            active.triggers.right.press == 55 && active.toggleCrouch &&
            active.bindings[0] == Action::Crouch && active.bindings[1] == Action::LegacyQ,
            "Unexpected active calibration");
    p.buttons.set(index(Control::South));
    require(!sample(p) && !host.paused(), "Explicit Resume rejected calibrated idle");
    checkOutput(sample(p).value());
    p.buttons.reset();
    checkOutput(sample(p).value());
    p.buttons.set(index(Control::Start)).set(index(Control::Back));
    require(!sample(p) && host.paused(), "Pair failed after calibration");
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
    const bool calibrated = mode == "--check-calibration";
    const bool calibration = mode == "--calibrate" || calibrated;
    const bool drift = mode == "--drift" && argc == 2;
    require(argc == 1 || drift || (argc == 3 && (save || recover || migrate || calibration || mode == "--reload" ||
                                         mode == "--no-valid")),
            "Expected no arguments, --drift or --save|--reload|--recover|--migrate|--no-valid|"
            "--calibrate|--check-calibration <diagnostic folder>");
    fs::path root = argc == 3 ? argv[2] : "";
    if (drift) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root = fs::current_path() / ("recovery drift " + std::to_string(stamp));
        require(fs::create_directory(root), "Expected a fresh drift directory");
        std::cout << "Offline drift diagnostic in " << root << '\n';
    }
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
        if (calibration) {
            auto settings = openControllerSettings(dir);
            const bool xSource = (std::string(name) == "XInput_synthetic") != calibrated;
            require(settings.generation == (calibrated ? 2 : 1) &&
                    settings.profile.sticks.yawPerSecond == (xSource ? 215 : 245),
                    "Unexpected calibration source");
            return settings;
        }
        if (drift) {
            require(fs::create_directory(dir), "Expected fresh drift settings");
            ControllerProfile tuned;
            tuned.sticks.swapSticks = true;
            tuned.sticks.moveDeadzone = .30f;
            tuned.sticks.lookDeadzone = .15f;
            tuned.triggers = {{25, 45}, {50, 70}};
            saveProfile(dir, tuned);
            require(fs::create_directory(dir / "pad-profile-2"), "Expected new reservation");
            return openControllerSettings(dir, ProfileRecovery::Prompt);
        }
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
    auto run = [&](auto& driver, auto sample, const char* name) {
        if (calibration) {
            calibrationTrace(driver, sample, calibrated);
            log << name << ' ' << mode << " generation 2, yaw " << driver.host().profile().sticks.yawPerSecond
                << (calibrated ? ", cross-backend reload" : ", interruption, grouped Undo and Apply")
                << ", neutral, Resume and pair passed\n";
            return;
        }
        if (drift) {
            driftTrace(driver, sample, name, log);
            const auto scan = scanProfiles(root / name);
            require(scan.newest == 2 && scan.skipped == 1 && scan.latest &&
                    scan.latest->generation == 1 && fs::is_empty(root / name / "pad-profile-2"),
                    "Drift diagnostic changed storage");
            return;
        }
        auto poll = [&](Control button, Vec stick, bool pair = false) {
            Pad p;
            p.right = stick;
            if (button != Control::Count) p.buttons.set(index(button));
            if (pair) p.buttons.set(index(Control::Back));
            return sample(p);
        };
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
    run(x, [&](const Pad& p) {
        struct {
            std::uint16_t wButtons{};
            std::uint8_t bLeftTrigger{}, bRightTrigger{};
            std::int16_t sThumbLX{}, sThumbLY{}, sThumbRX{}, sThumbRY{};
        } raw;
        for (std::size_t i = 0; i < xinputMasks.size(); ++i)
            if (p.buttons[i]) raw.wButtons |= xinputMasks[i];
        raw.sThumbLX = quantize(p.left.x);
        raw.sThumbLY = quantize(p.left.y);
        raw.sThumbRX = quantize(p.right.x);
        raw.sThumbRY = quantize(p.right.y);
        raw.bLeftTrigger = static_cast<std::uint8_t>(std::lround(p.lt * 255));
        raw.bRightTrigger = static_cast<std::uint8_t>(std::lround(p.rt * 255));
        return x.tickWithReader(dt, [&](std::uint32_t id) { return id == 2 ? decodeXInput(raw) : Pad{}; });
    }, "XInput_synthetic");
#ifdef PREY_INPUT_SDL
    DiagnosticSDL fixture(true);
    fixture.attach();
    auto ss = setup("SDL_virtual");
    SDLDriver sdl(ss.menu, ss.profile, SDLDriver::Discovery::VirtualOnly);
    auto* pad = SDL_GetGamepadJoystick(fixture.device);
    require(pad && SDL_IsJoystickVirtual(SDL_GetJoystickID(pad)), "Expected SDL fixture");
    run(sdl, [&](const Pad& p) {
        for (std::size_t i = 0; i < index(Control::LT); ++i)
            require(SDL_SetJoystickVirtualButton(pad, sdlButtons[i], p.buttons[i]), "Button failed");
        require(SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTX, quantize(p.left.x)) &&
                SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTY, quantize(-p.left.y)) &&
                SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX, quantize(p.right.x)) &&
                SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY, quantize(-p.right.y)), "Stick failed");
        require(SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, quantize(2*p.lt - 1)) &&
                SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, quantize(2*p.rt - 1)),
                "Trigger failed");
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
