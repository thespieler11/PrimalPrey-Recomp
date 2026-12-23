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

void swapAvailability() {
    Driver d;
    d.poll();
    d.tap(Control::Down);
    d.choose(SettingsRow::FirstBinding);
    CHECK(!d.menu.canSwap()); // candidate is the current assignment
    d.tap(Control::Left);
    CHECK(d.menu.candidate() == Action::None && !d.menu.canSwap());
    d.tap(confirm);
    CHECK(d.menu.page() == Page::Controls && !d.menu.canSwap());
    d.tap(confirm);
    CHECK(d.menu.candidate() == Action::None && !d.menu.canSwap());
    d.tap(Control::Right);
    CHECK(!d.menu.canSwap()); // the old action now has no source
    d.tap(Control::Right);
    CHECK(d.menu.canSwap());
    d.tap(cancel);
    CHECK(!d.menu.canSwap());
}

void previewEveryBinding() {
    unsigned shares = 0, swaps = 0, unbinds = 0;
    for (std::size_t sourceIndex = 0; sourceIndex < routeCount; ++sourceIndex) {
        const auto begin = sourceIndex < firstSlot ? 0 : firstSlot;
        const auto end = sourceIndex < firstSlot ? firstSlot : routeCount;
        for (auto target = begin; target <= end; ++target) {
            const auto action = target == end ? Action::None : routes[target].initial;
            for (auto edit : {BindingEdit::Assign, BindingEdit::Swap}) {
                Driver d;
                ControllerProfile initial;
                initial.sticks.swapSticks = true;
                initial.toggleWalk = true;
                d.session.setProfile(initial);
                d.poll();
                d.tap(Control::Down);
                d.tap(confirm);
                d.go(index(SettingsRow::FirstBinding) + sourceIndex);
                d.tap(confirm);
                for (auto step = begin; step < end && d.menu.candidate() != action; ++step)
                    d.tap(Control::Right);
                CHECK(d.menu.page() == Page::Binding && d.menu.candidate() == action);
                const auto preview = d.menu.previewBinding(edit);
                CHECK(d.menu.draft().bindings == initial.bindings && !d.menu.canUndo());
                if (target == sourceIndex || (target == end && edit == BindingEdit::Swap)) {
                    CHECK(!preview && !d.menu.canSwap());
                    continue;
                }
                CHECK(preview && preview->restored.none());
                CHECK(preview->profile.sticks.swapSticks && preview->profile.toggleWalk);
                auto expected = initial.bindings;
                expected[sourceIndex] = action;
                std::bitset<routeCount> changed;
                changed.set(sourceIndex);
                Actions lost;
                if (edit == BindingEdit::Swap) {
                    expected[target] = initial.bindings[sourceIndex];
                    changed.set(target);
                    ++swaps;
                } else {
                    lost.set(index(initial.bindings[sourceIndex]));
                    if (target == end) ++unbinds;
                    else ++shares;
                }
                CHECK(preview->changedSources == changed && preview->lost == lost);
                CHECK(preview->profile.bindings == expected);
                d.tap(confirm);
                if (target != end) {
                    CHECK(d.menu.page() == Page::Conflict && d.menu.canSwap());
                    d.go(index(edit == BindingEdit::Swap ? ConflictRow::Swap : ConflictRow::Share));
                    CHECK(d.menu.previewBinding(edit).value().profile.bindings == expected);
                    d.tap(confirm);
                }
                CHECK(d.menu.page() == Page::Controls && !d.menu.previewBinding(edit));
                CHECK(d.menu.draft().bindings == expected && d.menu.draft().unassignedActions() == lost);
                CHECK(d.session.profile().bindings == initial.bindings && !d.menu.savedGeneration());
                d.choose(SettingsRow::Undo);
                CHECK(d.menu.draft().bindings == initial.bindings && !d.menu.canUndo());
            }
        }
    }
    CHECK(shares == 320 && swaps == 320 && unbinds == 26);
    std::cout << "Binding previews matched 320 shares, 320 swaps and 26 unbinds with Undo\n";
}

void previewSharedSources() {
    Driver d;
    d.poll();
    d.tap(Control::Down);
    d.choose(SettingsRow::FirstBinding);
    d.tap(Control::Right);
    d.tap(confirm);
    d.go(index(ConflictRow::Share));
    d.tap(confirm); // Crouch now has two sources and LegacyQ has none
    d.tap(confirm);
    d.tap(Control::Left);
    const auto restore = d.menu.previewBinding(BindingEdit::Assign).value();
    CHECK(restore.lost.none() && restore.restored.count() == 1 && restore.restored[index(Action::LegacyQ)]);
    CHECK(restore.profile.unassignedActions().none() && !d.menu.canSwap());
    d.tap(Control::Left);
    const auto remove = d.menu.previewBinding(BindingEdit::Assign).value();
    CHECK(remove.lost.none() && remove.restored.none()); // East still provides Crouch
    d.tap(confirm);
    d.tap(confirm);
    d.tap(Control::Right);
    d.tap(Control::Right);
    const auto move = d.menu.previewBinding(BindingEdit::Swap).value();
    CHECK(move.profile.bindings[0] == Action::Crouch && move.profile.bindings[1] == Action::None);
    CHECK(move.lost.none() && move.restored.none());
    d.tap(confirm);
    d.go(index(ConflictRow::Swap));
    d.tap(confirm);
    CHECK(d.menu.draft().bindings == move.profile.bindings);
    d.tap(confirm);
    d.tap(Control::Left);
    d.tap(confirm);
    CHECK(d.menu.draft().unassignedActions().count() == 1);
    CHECK(d.menu.draft().unassignedActions()[index(Action::Crouch)]);
}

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
    CHECK(d.menu.changedRows(d.session.profile()).none() && d.menu.undoRows().none());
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

void changedRows() {
    Driver d;
    d.poll();
    d.tap(Control::Down);
    const auto& menu = d.menu;
    const auto& applied = d.session.profile();
    CHECK(menu.defaultsRows().none() && menu.undoRows().none());
    for (std::size_t row = 0; row < index(SettingsRow::Test); ++row) {
        d.go(row);
        if (row < index(SettingsRow::FirstBinding)) {
            d.tap(Control::Right);
        } else {
            d.tap(confirm);
            for (std::size_t i = 0; i <= routeCount && menu.candidate() != Action::None; ++i)
                d.tap(Control::Left);
            CHECK(menu.candidate() == Action::None && menu.changedRows(applied).none());
            d.tap(confirm);
        }
        ChangedRows expected;
        expected.set(row);
        CHECK(menu.changedRows(applied) == expected && menu.defaultsRows() == expected);
        CHECK(menu.canUndo() && menu.undoRows() == expected);
        d.choose(SettingsRow::Defaults);
        CHECK(menu.changedRows(applied).none() && menu.defaultsRows().none() && menu.undoRows() == expected);
        d.choose(SettingsRow::Defaults);
        d.choose(SettingsRow::Undo);
        CHECK(menu.changedRows(applied) == expected && !menu.canUndo() && menu.undoRows().none());
        d.choose(SettingsRow::Discard);
        CHECK(menu.changedRows(applied).none() && !menu.savedGeneration());
        d.tap(confirm);
        CHECK(menu.page() == Page::Controls);
    }
    ControllerProfile fractional;
    fractional.sticks.moveDeadzone = std::nextafter(.20f, 1.f);
    d.session.setProfile(fractional);
    d.poll();
    d.tap(Control::Down);
    d.tap(confirm);
    CHECK(menu.changedRows(applied).none() && menu.defaultsRows().count() == 1);
    d.choose(SettingsRow::Defaults);
    CHECK(menu.changedRows(applied)[index(SettingsRow::MoveDeadzone)]);
    d.choose(SettingsRow::Defaults);
    d.choose(SettingsRow::Undo);
    CHECK(menu.draft().sticks.moveDeadzone == fractional.sticks.moveDeadzone && menu.changedRows(applied).none());
    std::cout << index(SettingsRow::Test) << " editable rows matched Defaults, Undo and Discard, plus fractional reset\n";
}

void repeatedDefaults() {
    Driver d;
    d.poll();
    d.tap(Control::Down);
    d.choose(SettingsRow::Defaults);
    const bool emptyUndo = d.menu.canUndo();
    d.go(index(SettingsRow::MoveDeadzone));
    d.tap(Control::Right);
    d.go(index(SettingsRow::WalkMode));
    d.tap(Control::Right);
    d.choose(SettingsRow::FirstBinding);
    d.tap(Control::Left);
    d.tap(confirm);
    CHECK(d.menu.draft().bindings[0] == Action::None);
    d.choose(SettingsRow::Defaults);
    CHECK(d.menu.canUndo() && d.menu.draft().sticks.moveDeadzone == .20f &&
          !d.menu.draft().toggleWalk && d.menu.draft().bindings[0] == Action::LegacyQ);
    d.choose(SettingsRow::Defaults);
    d.choose(SettingsRow::Undo);
    const auto& restored = d.menu.draft();
    const bool recovered = restored.sticks.moveDeadzone == .21f && restored.toggleWalk &&
                           restored.bindings[0] == Action::None;
    std::cout << "Defaults on unchanged profile offered Undo " << emptyUndo
              << ", second Defaults preserved custom draft " << recovered << '\n';
    CHECK(!emptyUndo && recovered && !d.menu.canUndo());
    CHECK(!d.menu.savedGeneration() && d.session.profile().bindings[0] == Action::LegacyQ);

    // Reaching defaults by hand can still leave a meaningful edit to undo.
    d.choose(SettingsRow::Discard);
    d.tap(confirm);
    d.tap(Control::Right);
    d.tap(Control::Left);
    CHECK(d.menu.defaultsRows().none() && d.menu.undoRows()[index(SettingsRow::MoveDeadzone)]);
    d.choose(SettingsRow::Defaults);
    d.choose(SettingsRow::Undo);
    CHECK(d.menu.draft().sticks.moveDeadzone == .21f && !d.menu.canUndo());
}

void heldAdjustments() {
    unsigned trials = 0, missed = 0;
    for (bool swap : {false, true}) for (bool stick : {false, true}) for (bool right : {false, true}) {
        ControllerProfile initial;
        initial.sticks.swapSticks = swap;
        initial.sticks.moveDeadzone = .316f;
        initial.sticks.lookDeadzone = .206f;
        initial.sticks.moveCurve = initial.sticks.lookCurve = right ? StickCurve::Linear : StickCurve::Cubic;
        initial.triggers.left = initial.triggers.right = {25, 65};
        const auto sweep = [&](SettingsRow row, auto read) {
            Driver d;
            d.session.setProfile(initial);
            d.poll();
            d.tap(Control::Down);
            d.tap(confirm);
            d.go(index(SettingsRow::InvertY));
            d.tap(Control::Right); // separate edit must survive Undo
            d.go(index(row));
            const auto before = read(d.menu.draft());
            if (stick) (swap ? d.pad.right : d.pad.left).x = right ? 1.f : -1.f;
            else d.pad.buttons.set(index(right ? Control::Right : Control::Left));
            for (int i = 0; i <= 60; ++i) d.poll();
            CHECK(read(d.menu.draft()) != before && d.menu.canUndo());
            d.pad.left = d.pad.right = {};
            d.pad.buttons.reset();
            d.poll();
            d.choose(SettingsRow::Undo);
            ++trials;
            if (read(d.menu.draft()) != before) ++missed;
            CHECK(d.menu.draft().sticks.invertStickY && !d.menu.canUndo());
            CHECK(!d.session.sticks().invertStickY && !d.menu.savedGeneration());
        };
        sweep(SettingsRow::MoveDeadzone, [](const auto& p) { return p.sticks.moveDeadzone; });
        sweep(SettingsRow::LookDeadzone, [](const auto& p) { return p.sticks.lookDeadzone; });
        sweep(SettingsRow::Yaw, [](const auto& p) { return p.sticks.yawPerSecond; });
        sweep(SettingsRow::Pitch, [](const auto& p) { return p.sticks.pitchPerSecond; });
        sweep(SettingsRow::MoveCurve, [](const auto& p) { return p.sticks.moveCurve; });
        sweep(SettingsRow::LookCurve, [](const auto& p) { return p.sticks.lookCurve; });
        sweep(SettingsRow::LTRelease, [](const auto& p) { return p.triggers.left.release; });
        sweep(SettingsRow::RTRelease, [](const auto& p) { return p.triggers.right.release; });
        sweep(SettingsRow::LTPress, [](const auto& p) { return p.triggers.left.press; });
        sweep(SettingsRow::RTPress, [](const auto& p) { return p.triggers.right.press; });
    }
    std::cout << "Held adjustments: " << trials << " trials, " << missed << " incomplete Undo results\n";
    CHECK(trials == 80 && missed == 0);

    for (bool reverse : {false, true}) {
        Driver d;
        d.poll();
        d.tap(Control::Down);
        d.pad.buttons.set(index(Control::Right));
        for (int i = 0; i <= 60; ++i) d.poll();
        CHECK(d.menu.draft().sticks.moveDeadzone == .28f);
        d.pad.buttons.reset();
        if (!reverse) d.poll(); // same direction after a sampled release
        d.pad.buttons.set(index(reverse ? Control::Left : Control::Right));
        for (int i = 0; i <= 60; ++i) d.poll();
        CHECK(d.menu.draft().sticks.moveDeadzone == (reverse ? .20f : .36f));
        d.pad.buttons.reset();
        d.poll();
        d.choose(SettingsRow::Undo);
        CHECK(d.menu.draft().sticks.moveDeadzone == .28f && !d.menu.canUndo());
    }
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
        swapAvailability();
        previewEveryBinding();
        previewSharedSources();
        editAndRestart(root);
        conflictAndInterruption();
        testDraft();
        cancelBeforeConfirm();
        isolatedApply(root / "isolated");
        triggerRecovery();
        fractionalDeadzones();
        heldAdjustments();
        repeatedDefaults();
        changedRows();
        driftAndRetry(root / "retry");
        std::cout << "Controller-only profile menu passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
