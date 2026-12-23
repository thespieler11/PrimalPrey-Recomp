#include "controls_menu.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace pp::input;
namespace {
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

void begin(IdleCheck& check, Pad pad, const ControllerProfile& profile, float dt) {
    check.update(pad, profile, dt);
    pad.buttons.set(index(Control::West));
    for (int i = 0; i < 3; ++i) check.update(pad, profile, dt);
    require(check.state == IdleState::ReleaseWest && !check.elapsed, "Counted West hold time");
    pad.buttons.reset();
    check.update(pad, profile, dt);
    require(check.state == IdleState::Sampling && !check.elapsed, "Bad idle start");
}

IdleCheck measure(Pad pad, const ControllerProfile& profile) {
    IdleCheck check;
    begin(check, pad, profile, .05f);
    for (int i = 0; i < 40; ++i) check.update(pad, profile, .05f);
    require(check.state == IdleState::Complete && check.elapsed == 2, "Bad duration");
    return check;
}

void boundaries() {
    ControllerProfile profile;
    Pad pad;
    pad.connected = true;
    for (int i = 0; i <= 95; ++i) {
        const float threshold = i / 100.f;
        profile.sticks.moveDeadzone = profile.sticks.lookDeadzone = threshold;
        pad.left.x = threshold;
        pad.right.x = std::nextafter(threshold, 1.f);
        const auto result = measure(pad, profile);
        require(result.left.advice == IdleAdvice::Keep && !result.left.suggestedPercent,
                "Stick equality raised the deadzone");
        require(i == 95 ? result.right.advice == IdleAdvice::Limit && !result.right.suggestedPercent
                        : result.right.suggestedPercent == i + 1, "Bad stick step");
    }
    pad.left = pad.right = {};
    for (int release = 5; release <= 95; ++release) {
        profile.triggers.left = profile.triggers.right = {release, 100};
        pad.lt = release / 100.f;
        pad.rt = std::nextafter(pad.lt, 0.f);
        const auto result = measure(pad, profile);
        const int target = release > 90 ? 95 : release + 5;
        require(release == 95 ? result.lt.advice == IdleAdvice::Limit && !result.lt.suggestedPercent
                              : result.lt.suggestedPercent == target, "Bad trigger step");
        require(result.rt.advice == IdleAdvice::Keep && !result.rt.suggestedPercent,
                "Below-release travel produced advice");
    }
    std::cout << "96 stick and 91 trigger boundaries passed, including editor limits\n";
}

void fractionalBoundaries() {
    ControllerProfile profile;
    Pad pad;
    pad.connected = true;
    for (int percent = 95; percent > 0; --percent) {
        const auto limit = percent / 100.f;
        profile.sticks.moveDeadzone = std::nextafter(limit, 0.f);
        profile.sticks.lookDeadzone = limit - .001f;
        pad.left.x = pad.right.y = limit;
        auto check = measure(pad, profile);
        require(check.left.suggestedPercent == percent && check.right.suggestedPercent == percent,
                "Fractional profile skipped a reachable deadzone");
        pad.left.x = pad.right.y = std::nextafter(limit, 1.f);
        check = measure(pad, profile);
        for (const auto* reading : {&check.left, &check.right})
            require(percent == 95 ? reading->advice == IdleAdvice::Limit
                                  : reading->suggestedPercent == percent + 1,
                    "Suggested deadzone would not center the stick");
    }
    std::cout << "95 fractional deadzone boundaries passed on both sticks at and above each limit\n";
}

void noise() {
    ControllerProfile profile;
    for (const int rate : {30, 60, 120, 240}) {
        const float dt = 1.f / rate;
        IdleCheck check;
        Pad pad;
        pad.connected = true;
        pad.left.x = .199f;
        pad.right.x = .159f;
        pad.lt = .401f;
        pad.rt = .52f;
        begin(check, pad, profile, dt);
        for (int i = 1; i <= 2 * rate; ++i) {
            pad.left.x = i % 2 ? .201f : .199f;
            pad.right.x = i == 4 ? .161f : .159f;
            pad.lt = i % 2 ? .401f : .399f;
            check.update(pad, profile, dt);
            if (i < 2 * rate) require(check.state == IdleState::Sampling, "Early result");
        }
        require(check.state == IdleState::Complete && check.left.suggestedPercent == 21 &&
                check.lt.suggestedPercent == 45 && check.rt.advice == IdleAdvice::Limit &&
                !check.rt.suggestedPercent, "Unstable rate-dependent suggestions");
        require(check.right.advice == IdleAdvice::Retest && !check.right.suggestedPercent,
                "One-sample spike became a recommendation");
        pad.left = {1,1};
        check.update(pad, profile, dt);
        require(check.left.suggestedPercent == 21 && check.left.peak == .201f, "Frozen result changed");
        pad.left = {.207f, 0};
        pad.lt = .44f;
        begin(check, pad, profile, dt);
        for (int i = 1; i <= 2 * rate; ++i) {
            pad.left.x = i == rate ? .223f : .207f;
            pad.lt = i == rate ? .451f : .44f;
            check.update(pad, profile, dt);
        }
        require(check.left.outsideSeconds == 2 && check.lt.outsideSeconds == 2 &&
                check.left.advice == IdleAdvice::Retest && !check.left.suggestedPercent &&
                check.lt.advice == IdleAdvice::Retest && !check.lt.suggestedPercent,
                "Brief spike inflated a sustained adjustment");
    }
    std::cout << "Chatter, isolated and superimposed spikes and press-point limit passed at 30/60/120/240 Hz\n";
}

void invalid() {
    ControllerProfile profile;
    Pad pad;
    pad.connected = true;
    pad.left.y = .26f;
    IdleCheck sweep;
    begin(sweep, pad, profile, .05f);
    pad.left.y = -.26f; // constant radius, changing direction
    for (int i = 0; i < 40; ++i) sweep.update(pad, profile, .05f);
    require(sweep.left.advice == IdleAdvice::Retest && !sweep.left.suggestedPercent,
            "Mistook deliberate movement for drift");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    auto retry = [&](Pad bad, float dt) {
        IdleCheck check;
        begin(check, pad, profile, .05f);
        check.update(bad, profile, dt);
        require(check.state == IdleState::Retry && !check.left.suggestedPercent, "Invalid sample accepted");
    };
    for (float dt : {0.f, -.01f, .101f, nan}) retry(pad, dt);
    Pad bad = pad;
    bad.lt = nan;
    retry(bad, .05f);
    bad = pad;
    bad.right.x = 1.01f;
    retry(bad, .05f);
    bad = pad;
    bad.connected = false;
    retry(bad, .05f);
    bad = pad;
    bad.buttons.set(index(Control::Back)).set(index(Control::Start));
    retry(bad, .05f);
    std::cout << "Sweeps, invalid intervals, invalid axes, disconnection and reserved pair rejected\n";
}

void reservedCalibration() {
    const Device source{Backend::SDL3, 1};
    ControllerSession session(source);
    session.setProfile(ControllerProfile{});
    ControlsMenu menu;
    auto tick = [&](Control button = Control::Count, bool extra = false) {
        Pad pad;
        pad.connected = true;
        pad.unmappedButtonHeld = extra;
        if (button != Control::Count) pad.buttons.set(index(button));
        menu.update(session, session.update(source, pad, .05f));
        require(session.paused(), "Unexpected Resume");
    };
    auto tap = [&](Control button) { tick(button); tick(); };
    tick();
    tap(Control::Down);
    tap(Control::South);
    for (int i = 0; i < 5; ++i) tap(Control::Up);
    tap(Control::South);
    require(menu.page() == Page::Test, "Test page unavailable");
    auto state = [&] { return menu.analogTest()->idle.state; };
    for (auto reserved : {Control::Back, Control::Start, Control::Count}) {
        session.noteButtonPress(source, reserved);
        session.noteButtonRelease(source, reserved);
        tap(Control::West);
        require(state() != IdleState::Sampling, "Reserved tap started idle calibration");
        tap(Control::West);
        require(state() == IdleState::Sampling, "Clean West did not start calibration");
        session.noteButtonPress(source, reserved);
        session.noteButtonRelease(source, reserved);
        tick();
        require(state() == IdleState::Retry, "Hidden tap did not interrupt calibration");
    }
    for (auto button : {Control::South, Control::North, Control::Left, Control::RB, Control::R3}) {
        tick();
        tap(Control::West);
        require(state() == IdleState::Sampling, "Clean West did not arm idle sampling");
        session.noteButtonPress(source, button);
        session.noteButtonRelease(source, button);
        tick();
        require(state() == IdleState::Retry, "Between-poll button tap counted as idle");
    }
    tick(Control::West, true);
    tick(Control::West);
    tick();
    require(state() == IdleState::Retry, "Held extra button allowed calibration");
    tap(Control::West);
    tick(Control::Count, true);
    require(state() == IdleState::Retry, "Held extra button counted as rest");
    tick();
    tap(Control::West);
    for (int i = 0; i < 40; ++i) tick();
    require(state() == IdleState::Complete, "Clean retry failed");
    std::cout << "Reserved taps and held extra buttons excluded from idle calibration\n";
}

void previewSubsets() {
    const Device source{Backend::XInput, 0};
    for (bool swap : {false, true}) for (unsigned mask = 0; mask < 16; ++mask) {
        ControllerProfile initial;
        initial.sticks.swapSticks = swap;
        ControllerSession session(source);
        session.setProfile(initial);
        ControlsMenu menu;
        Pad pad;
        pad.connected = true;
        pad.left.x = (mask & 1) ? .224f : .01f;
        pad.right.y = (mask & 2) ? .274f : .01f;
        pad.lt = (mask & 4) ? .42f : .1f;
        pad.rt = (mask & 8) ? .46f : .1f;
        auto tick = [&](Control button = Control::Count) {
            pad.buttons.reset();
            if (button != Control::Count) pad.buttons.set(index(button));
            const auto frame = session.update(source, pad, .05f);
            menu.update(session, frame);
            require(session.paused() && frame.gameplay.pressed.none(), "Preview leaked gameplay");
        };
        auto tap = [&](Control button) { tick(button); tick(); };
        tick();
        tap(Control::Down);
        tap(Control::South);
        for (int i = 0; i < 5; ++i) tap(Control::Up);
        tap(Control::South);
        require(menu.page() == Page::Test, "Cannot enter Test");
        tap(Control::West);
        for (int i = 0; i < 40; ++i) tick();
        require(menu.analogTest()->canPreview() == (mask != 0), "Incorrect preview eligibility");
        // A delivered reserved press can fall entirely between two polls.
        session.noteButtonPress(source, Control::Start);
        session.noteButtonRelease(source, Control::Start);
        tap(Control::North);
        require(!menu.canUndo() && !menu.analogTest()->previewed, "Short Start allowed preview");
        session.noteButtonPress(source, Control::LB);
        session.noteButtonRelease(source, Control::LB);
        tap(Control::North);
        require(!menu.canUndo() && !menu.analogTest()->previewed, "Short LB allowed preview");
        tap(Control::North);
        const auto& draft = menu.draft();
        const float move = swap ? ((mask & 2) ? .28f : .20f) : ((mask & 1) ? .23f : .20f);
        const float look = swap ? ((mask & 1) ? .23f : .16f) : ((mask & 2) ? .28f : .16f);
        require(draft.sticks.moveDeadzone == move && draft.sticks.lookDeadzone == look &&
                draft.triggers.left.release == ((mask & 4) ? 45 : 40) &&
                draft.triggers.right.release == ((mask & 8) ? 50 : 40) &&
                menu.canUndo() == (mask != 0) && menu.analogTest()->centered && menu.analogTest()->released,
                "Incorrect subset or swapped adjustment");
        tap(Control::East);
        tap(Control::East);
        require(menu.page() == Page::Pause && !menu.canUndo() && !menu.savedGeneration() &&
                menu.draft().sticks.moveDeadzone == .20f && menu.draft().sticks.lookDeadzone == .16f &&
                session.profile().triggers.left.release == 40 && session.profile().triggers.right.release == 40,
                "Discard retained preview settings");
    }
    std::cout << "All 32 drift subsets and stick orientations passed preview, short Start and discard\n";
}
} // namespace

int main() try {
    reservedCalibration();
    boundaries();
    fractionalBoundaries();
    noise();
    invalid();
    previewSubsets();
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
