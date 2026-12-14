#include "controls_menu.hpp"
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace pp::input;
namespace fs = std::filesystem;

namespace {
constexpr Device source{Backend::XInput, 0};
constexpr auto confirm = Control::South, cancel = Control::East;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error("Line " + \
    std::to_string(__LINE__) + ": " #expr); } while (false)

struct Driver {
    ControllerSession session{source};
    ControlsMenu menu;
    Pad pad;
    explicit Driver(ControlsMenu controls = {}) : menu(controls) {
        pad.connected = true;
    }
    ControllerFrame poll() {
        const auto frame = session.update(source, pad, 1.f / 60);
        menu.update(session, frame);
        return frame;
    }
    void tap(Control key) {
        pad.buttons.set(index(key));
        poll();
        pad.buttons.reset();
        poll();
    }
    void go(std::size_t row) {
        for (unsigned i = 0; i < index(SettingsRow::Count) && menu.row() != row; ++i)
            tap(Control::Down);
        CHECK(menu.row() == row);
    }
    void choose(SettingsRow row) {
        go(index(row));
        tap(confirm);
    }
};

void editAndRestart(const fs::path& root) {
    Driver d{ControlsMenu(root)};
    d.poll();
    d.tap(Control::Down);
    CHECK(d.menu.page() == Page::Controls);
    d.tap(Control::Right);
    CHECK(d.menu.draft().sticks.moveDeadzone == .21f);
    d.go(index(SettingsRow::MoveCurve));
    d.tap(Control::Right);
    d.go(index(SettingsRow::LookCurve));
    for (int i = 0; i < 3; ++i) d.tap(Control::Right);
    CHECK(d.menu.draft().sticks.lookCurve == StickCurve::Cubic);
    d.choose(SettingsRow::Undo);
    CHECK(d.menu.draft().sticks.lookCurve == StickCurve::Quadratic);
    d.go(index(SettingsRow::LookCurve));
    d.tap(Control::Right);
    CHECK(d.session.sticks().moveCurve == StickCurve::Linear);
    d.go(index(SettingsRow::CrouchMode));
    d.tap(Control::Right);
    d.go(index(SettingsRow::WalkMode));
    d.tap(Control::Right);
    d.tap(Control::Right); // at the limit, must preserve undo
    d.choose(SettingsRow::Undo);
    CHECK(!d.menu.draft().toggleWalk && d.menu.draft().toggleCrouch);
    CHECK(!d.session.profile().toggleCrouch);
    d.go(index(SettingsRow::InvertY));
    d.tap(Control::Right);
    d.choose(SettingsRow::FirstBinding);
    CHECK(d.menu.page() == Page::Binding && d.menu.candidate() == Action::LegacyQ);
    d.tap(Control::Right);
    d.tap(confirm);
    CHECK(d.menu.page() == Page::Conflict && d.menu.canSwap() && d.menu.row() == 0);
    d.tap(cancel);
    CHECK(d.menu.page() == Page::Binding);
    d.tap(confirm);
    d.go(index(ConflictRow::Swap));
    d.tap(confirm);
    CHECK(d.menu.draft().bindings[0] == Action::Crouch && d.menu.draft().bindings[1] == Action::LegacyQ);
    CHECK(d.session.profile().bindings[0] == Action::LegacyQ);
    d.choose(SettingsRow::Defaults);
    CHECK(!d.menu.draft().sticks.invertStickY && d.menu.canUndo());
    CHECK(!d.menu.draft().toggleCrouch);
    d.choose(SettingsRow::Undo);
    CHECK(d.menu.draft().sticks.invertStickY && !d.menu.canUndo());
    d.choose(SettingsRow::Apply);
    CHECK(d.session.paused() && d.menu.page() == Page::Pause && d.menu.savedGeneration() == 1);
    d.pad.buttons.set(index(confirm));
    d.poll();
    CHECK(!d.session.paused() && d.menu.page() == Page::Gameplay);
    CHECK(d.poll().gameplay.pressed.none()); // Resume still held
    d.pad.buttons.reset();
    d.poll();
    d.pad.buttons.set(index(confirm));
    CHECK(d.poll().gameplay.pressed[index(Action::Crouch)]);
    const auto scan = scanProfiles(root);
    CHECK(scan.latest && !scan.skipped);
    Driver other;
    other.session.setProfile(scan.latest->profile);
    other.poll();
    CHECK(other.session.paused());
    other.tap(confirm);
    CHECK(!other.session.paused());
    other.pad.buttons.set(index(cancel));
    CHECK(other.session.sticks().moveCurve == StickCurve::Quadratic &&
          other.session.sticks().lookCurve == StickCurve::Cubic);
    other.pad.right.y = 1;
    const auto afterRestart = other.poll().gameplay;
    CHECK(afterRestart.pressed[index(Action::LegacyQ)] && afterRestart.lookDegrees.y < 0);
    CHECK(!other.session.profile().toggleWalk && other.session.profile().toggleCrouch);
    CHECK(afterRestart.held.count() == 1);
    other.pad = {};
    other.pad.connected = true;
    other.poll();
    other.tap(confirm); // swapped south now toggles Crouch
    CHECK(other.poll().gameplay.held[index(Action::Crouch)]);
    other.tap(confirm);
    CHECK(other.poll().gameplay.held.none());
}

void conflictAndInterruption() {
    Driver d;
    d.poll();
    d.tap(Control::Start);
    d.tap(cancel);
    CHECK(d.menu.page() == Page::Pause && d.session.paused());
    d.tap(Control::Down);
    d.tap(confirm);
    d.choose(SettingsRow::FirstBinding);
    d.tap(Control::Right);
    d.tap(confirm);
    d.go(index(ConflictRow::Share));
    d.tap(confirm);
    CHECK(d.menu.draft().sources(Action::Crouch).count() == 2);
    d.go(index(SettingsRow::FirstBinding) + 2);
    d.tap(confirm);
    d.tap(Control::Left);
    d.tap(confirm);
    CHECK(!d.menu.canSwap());
    d.tap(Control::Up);
    CHECK(d.menu.row() == index(ConflictRow::Share)); // no ambiguous swap
    d.tap(cancel);
    d.tap(cancel);
    d.choose(SettingsRow::FirstBinding);
    d.tap(Control::Left);
    d.tap(Control::Left);
    CHECK(d.menu.candidate() == Action::None);
    d.tap(confirm);
    CHECK(d.menu.draft().bindings[0] == Action::None);
    d.tap(cancel);
    CHECK(d.menu.page() == Page::Pause && d.menu.draft().bindings[0] == Action::LegacyQ);
    d.tap(confirm);
    d.tap(Control::Right);
    d.go(index(SettingsRow::Apply));
    d.pad.buttons.set(index(confirm));
    const auto stale = d.session.update(source, d.pad, .016f);
    CHECK(stale.menu == MenuEvent::Confirm);
    d.session.setActive(false);
    d.session.setActive(true);
    d.menu.update(d.session, stale);
    CHECK(d.menu.page() == Page::Pause && d.session.sticks().moveDeadzone == .20f);
    d.poll();
    CHECK(d.session.paused());
    d.pad.connected = false;
    d.poll();
    CHECK(!d.session.selected() && d.session.paused());
}

void testDraft() {
    Driver d;
    d.poll();
    d.tap(Control::Down);
    for (auto row : {SettingsRow::SwapSticks, SettingsRow::InvertY, SettingsRow::MoveCurve,
                     SettingsRow::LookCurve, SettingsRow::LookCurve, SettingsRow::LTPress}) {
        d.go(index(row));
        d.tap(Control::Right);
    }
    d.choose(SettingsRow::Test);
    CHECK(d.menu.page() == Page::Test && d.menu.analogTest() && d.session.paused());
    const auto& t = *d.menu.analogTest();
    CHECK(t.centered && t.released && !t.lt.down && !t.rt.down);
    d.pad.left.y = .58f;
    d.pad.right.x = -.60f;
    d.pad.lt = d.pad.rt = .56f;
    const auto first = d.poll().gameplay;
    CHECK(!t.centered && !t.released && !t.lt.down && t.rt.down);
    CHECK(std::abs(t.response.movement.x + .25f) < .0001f &&
          std::abs(t.response.lookPerSecond.y + 15) < .0001f);
    CHECK(!first.movement.x && !first.lookDegrees.y && first.held.none() && first.pressed.none());
    d.pad.left = {-1, 1};
    d.pad.right = {1, -1};
    d.pad.lt = .60f;
    d.pad.rt = .40f;
    d.tap(Control::Down);
    CHECK(t.left.peak > 1.41f && t.right.peak > 1.41f && t.lt.down && t.rt.down);
    d.pad.left = d.pad.right = {};
    d.pad.lt = d.pad.rt = .47f;
    d.pad.buttons.set(index(Control::Start)).set(index(Control::Back));
    d.tap(confirm);
    CHECK(d.menu.page() == Page::Test && t.left.low.x == -1 && t.right.high.x == 1);
    CHECK(t.lt.peak == .60f && t.rt.peak == .56f);
    d.pad.buttons.reset();
    d.poll();
    d.tap(confirm);
    CHECK(t.lt.down && t.rt.down && t.centered && !t.released);
    CHECK(!t.left.peak && !t.right.peak && t.lt.peak == .47f && t.rt.peak == .47f);
    d.pad.lt = d.pad.rt = .39f;
    d.poll();
    CHECK(t.released && !t.lt.down && !t.rt.down && d.session.paused());
    d.tap(cancel);
    CHECK(!d.menu.analogTest() && d.menu.row() == index(SettingsRow::Test));
    CHECK(d.menu.canUndo() && d.menu.draft().sticks.swapSticks && !d.session.sticks().swapSticks);
    d.tap(confirm);
    CHECK(d.menu.analogTest());
    d.session.setActive(false);
    d.poll();
    CHECK(d.session.paused() && !d.menu.analogTest() && d.menu.page() == Page::Pause);
    CHECK(!d.menu.draft().sticks.swapSticks && !d.menu.canUndo());
}

void cancelBeforeConfirm() {
    for (int mask = 0; mask < 4; ++mask) {
        Driver d;
        d.poll();
        d.tap(Control::Down);
        d.tap(Control::Right);
        d.go(index(SettingsRow::Apply));
        if (mask & 1) d.session.noteButtonPress(source, Control::Start);
        d.session.noteButtonPress(source, Control::East);
        if (mask & 2) d.session.noteButtonPress(source, Control::Back);
        d.tap(confirm);
        CHECK(d.session.paused() && d.session.sticks().moveDeadzone == .20f);
        // Reserved buttons suppress Cancel too. Keep the draft in that case.
        CHECK(d.menu.page() == (mask ? Page::Controls : Page::Pause));
        CHECK(d.menu.draft().sticks.moveDeadzone == (mask ? .21f : .20f));
    }
}

void isolatedApply(const fs::path& root) {
    CHECK(fs::create_directory(root));
    Driver d{ControlsMenu(root)};
    d.poll();
    d.tap(Control::Down);
    d.tap(Control::Right);
    d.go(index(SettingsRow::Apply));
    for (auto extra : {Control::Up, Control::Down, Control::Left, Control::Right, Control::L3,
                       Control::R3, Control::West, Control::North, Control::LB, Control::RB}) {
        for (bool between : {false, true}) {
            if (between) {
                d.session.noteButtonPress(source, extra);
                d.session.noteButtonRelease(source, extra);
            } else d.pad.buttons.set(index(extra));
            d.pad.buttons.set(index(confirm));
            const auto frame = d.poll();
            CHECK(!d.menu.savedGeneration() && fs::is_empty(root));
            CHECK(frame.menu == MenuEvent::None);
            d.pad.buttons.reset(index(extra));
            d.poll(); // holding South after the other button lifts cannot Apply
            d.pad.buttons.reset();
            d.poll();
            CHECK(d.menu.page() == Page::Controls && d.menu.row() == index(SettingsRow::Apply));
            CHECK(d.session.sticks().moveDeadzone == .20f && d.menu.draft().sticks.moveDeadzone == .21f);
        }
    }
    CHECK(fs::is_empty(root));
    d.session.noteButtonPress(source, confirm);
    d.tap(confirm);
    CHECK(d.menu.savedGeneration() == 1 && d.session.sticks().moveDeadzone == .21f);
    std::cout << "20 mixed confirmations left storage empty until a separate Apply\n";
}

void triggerRecovery() {
    Driver d;
    d.pad.rt = .47f;
    d.poll();
    d.tap(Control::Down);
    CHECK(d.menu.page() == Page::Controls && !d.session.resume());
    d.go(index(SettingsRow::RTRelease));
    for (int i = 0; i < 5; ++i) d.tap(Control::Right);
    CHECK(d.menu.draft().triggers.right.release == 50); // clamped below press
    d.choose(SettingsRow::Undo);
    CHECK(d.menu.draft().triggers.right.release == 45);
    d.go(index(SettingsRow::RTRelease));
    d.tap(Control::Right);
    d.go(index(SettingsRow::RTPress));
    for (int i = 0; i < 5; ++i) d.tap(Control::Right);
    d.go(index(SettingsRow::LTRelease));
    for (int i = 0; i < 5; ++i) d.tap(Control::Left);
    d.go(index(SettingsRow::LTPress));
    for (int i = 0; i < 5; ++i) d.tap(Control::Left);
    d.choose(SettingsRow::Apply);
    CHECK(d.session.paused() && d.session.profile().triggers.right.press == 80);
    d.tap(confirm);
    CHECK(!d.session.paused());
    d.pad.lt = .30f;
    d.pad.rt = .79f;
    const auto left = d.poll().gameplay;
    CHECK(left.pressed.count() == 1 && left.pressed[index(Action::Secondary)]);
    d.pad.lt = .15f;
    d.pad.rt = .80f;
    const auto both = d.poll().gameplay;
    CHECK(both.held.count() == 2 && both.pressed.count() == 1 && both.pressed[index(Action::Primary)]);
    d.pad.rt = .50f;
    d.pad.lt = .149f;
    const auto right = d.poll().gameplay;
    CHECK(right.held.count() == 1 && right.held[index(Action::Primary)] && right.pressed.none());
    d.pad.rt = .499f;
    CHECK(d.poll().gameplay.held.none());
    d.session.setActive(false);
    d.session.setActive(true);
    d.pad.lt = .15f;
    d.poll();
    CHECK(!d.session.resume()); // LT must release below its own threshold
    d.pad.lt = .14f;
    d.poll();
    CHECK(d.session.resume());
}

void fractionalDeadzones() {
    for (int i = 0; i < 95; ++i) {
        const float low = i / 100.f, high = (i + 1) / 100.f;
        for (bool increase : {false, true}) {
            Driver d;
            ControllerProfile initial;
            initial.sticks.moveDeadzone = increase ? high - .001f : low + .001f;
            initial.sticks.lookDeadzone = increase ? std::nextafter(high, low) : std::nextafter(low, high);
            d.session.setProfile(initial);
            d.poll();
            d.tap(Control::Down);
            d.tap(confirm);
            const auto key = increase ? Control::Right : Control::Left;
            const auto expected = increase ? high : low;
            d.tap(key);
            CHECK(d.menu.draft().sticks.moveDeadzone == expected);
            d.tap(Control::Down);
            d.tap(key);
            CHECK(d.menu.draft().sticks.lookDeadzone == expected);
            d.choose(SettingsRow::Undo);
            CHECK(d.menu.draft().sticks.lookDeadzone == initial.sticks.lookDeadzone);
            CHECK(d.session.sticks().moveDeadzone == initial.sticks.moveDeadzone);
        }
    }
    std::cout << "190 fractional profile edits reached both adjacent steps and preserved Undo\n";
}

void driftAndRetry(const fs::path& root) {
    Driver d{ControlsMenu(root)};
    d.pad.left.x = .22f;
    d.poll();
    d.tap(Control::Down);
    CHECK(d.menu.page() == Page::Controls);
    for (int i = 0; i < 3; ++i) d.tap(Control::Right);
    CHECK(d.menu.draft().sticks.moveDeadzone == .23f);
    d.go(index(SettingsRow::Apply));
    bool failed = false;
    try { d.tap(confirm); } catch (const fs::filesystem_error&) { failed = true; }
    CHECK(failed && d.session.paused() && d.menu.page() == Page::Controls);
    CHECK(!d.menu.savedGeneration() && d.session.sticks().moveDeadzone == .20f);
    CHECK(fs::create_directory(root));
    d.pad.buttons.reset();
    d.poll();
    d.tap(confirm);
    CHECK(d.session.sticks().moveDeadzone == .23f && d.session.paused());
    d.tap(confirm);
    CHECK(!d.session.paused());
}
} // namespace

int main() {
    try {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto root = fs::current_path() / ("menu tests " + std::to_string(stamp));
        CHECK(fs::create_directory(root));
        editAndRestart(root);
        conflictAndInterruption();
        testDraft();
        cancelBeforeConfirm();
        isolatedApply(root / "isolated");
        triggerRecovery();
        fractionalDeadzones();
        driftAndRetry(root / "retry");
        std::cout << "Controller-only profile menu passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
