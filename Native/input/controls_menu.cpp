#include "controls_menu.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace pp::input {
namespace {
constexpr auto first = index(SettingsRow::FirstBinding);
std::size_t next(std::size_t current, bool forward, std::size_t count) {
    return (current + (forward ? 1 : count - 1)) % count;
}
} // namespace

ControllerSetup openControllerSettings(const std::filesystem::path& directory, ProfileRecovery recovery) {
    if (directory.empty()) throw std::invalid_argument("Expected a controller settings directory");
    const auto root = std::filesystem::absolute(directory);
    const auto scan = scanProfiles(root);
    if (scan.skipped && recovery == ProfileRecovery::RequireClean)
        throw ProfileRecoveryRequired(scan);
    if (scan.skipped && recovery == ProfileRecovery::Prompt)
        return {ControlsMenu::recovery(root, scan), ControllerProfile{}, std::nullopt, scan.skipped};
    if (!scan.latest && recovery == ProfileRecovery::LastVerified)
        throw std::runtime_error("No verified controller profile is available");
    if (scan.latest && recovery != ProfileRecovery::Defaults)
        return {ControlsMenu(root, scan), scan.latest->profile, scan.latest->generation, scan.skipped,
                scan.latest->version};
    return {ControlsMenu(root, scan), ControllerProfile{}, std::nullopt, scan.skipped};
}

ControlsMenu ControlsMenu::recovery(const std::filesystem::path& root, const ProfileScan& scan) {
    ControlsMenu menu(root, scan);
    menu.open(Page::Recovery);
    return menu;
}

void ControlsMenu::reviewRecovery(ControllerSession& session, const ControllerFrame& frame) {
    if (epoch_ != session.pauseEpoch()) {
        epoch_ = session.pauseEpoch();
        row_ = index(RecoveryRow::Cancel);
    }
    if (frame.pauseEpoch != epoch_) return;
    const auto event = frame.menu;
    if (event == MenuEvent::Up || event == MenuEvent::Down) {
        const auto count = baseline_.latest ? index(RecoveryRow::Count) : index(RecoveryRow::LastVerified);
        row_ = next(row_, event == MenuEvent::Down, count);
        return;
    }
    if (event == MenuEvent::Cancel) {
        open(Page::RecoveryCancelled);
        return;
    }
    if (event != MenuEvent::Confirm || !frame.menuPad.buttons[index(Control::South)] ||
        frame.menuPad.buttons.count() != 1) return;
    if (row_ == index(RecoveryRow::Cancel)) {
        open(Page::RecoveryCancelled);
        return;
    }
    const auto current = scanProfiles(*root_);
    if (!baseline_.sameRevision(current)) {
        // Never reinterpret a pending choice against a different list, even
        // when a late publication has made the newest generation readable.
        baseline_ = current;
        recoveryChanged_ = true;
        row_ = index(RecoveryRow::Cancel);
        return;
    }
    session.setProfile(row_ == index(RecoveryRow::LastVerified)
                       ? baseline_.latest->profile : ControllerProfile{});
    draft_ = session.profile();
    epoch_ = session.pauseEpoch();
    open(Page::Pause);
}

void StickMeter::sample(Vec value, bool reset) {
    raw = value;
    radius = std::hypot(value.x, value.y);
    if (reset) {
        low = high = raw;
        peak = radius;
    } else {
        low = {std::min(low.x, raw.x), std::min(low.y, raw.y)};
        high = {std::max(high.x, raw.x), std::max(high.y, raw.y)};
        peak = std::max(peak, radius);
    }
}

void TriggerMeter::sample(float value, TriggerThresholds thresholds, bool reset) {
    raw = value;
    peak = reset ? raw : std::max(peak, raw);
    down = thresholds.down(raw, down); // clearing peaks must preserve hysteresis
}

bool AnalogTest::canPreview() const {
    if (!buttonsReleased_ || idle.state != IdleState::Complete) return false;
    bool changed = false;
    for (const auto* reading : {&idle.left, &idle.right, &idle.lt, &idle.rt}) {
        if (reading->advice == IdleAdvice::Keep) continue;
        if (reading->advice != IdleAdvice::Increase || !reading->suggestedPercent) return false;
        changed = true;
    }
    return changed;
}

void AnalogTest::sample(const Pad& pad, const ControllerProfile& draft, bool reset, float seconds, bool menuArmed) {
    buttonsReleased_ = pad.buttons.none() && !pad.unmappedButtonHeld;
    if (reset) idle = {};
    else idle.update(pad, draft, seconds, menuArmed);
    left.sample(pad.left, reset);
    right.sample(pad.right, reset);
    lt.sample(pad.lt, draft.triggers.left, reset);
    rt.sample(pad.rt, draft.triggers.right, reset);
    response = mapSticks(pad, draft.sticks);
    const auto rest = analogRest(pad, draft.sticks, draft.triggers);
    centered = rest.centered();
    released = rest.released();
}

void ControlsMenu::previewCalibration() {
    // The complete set is one draft edit. A subsequent Apply is still required.
    auto candidate = draft_;
    const auto& idle = test_->idle;
    for (const auto* reading : {&idle.left, &idle.right, &idle.lt, &idle.rt}) {
        if (reading->advice == IdleAdvice::Keep) continue;
        const int percent = reading->suggestedPercent.value();
        switch (reading->setting) {
        case SettingsRow::MoveDeadzone: candidate.sticks.moveDeadzone = deadzoneSteps.at(percent); break;
        case SettingsRow::LookDeadzone: candidate.sticks.lookDeadzone = deadzoneSteps.at(percent); break;
        case SettingsRow::LTRelease: candidate.triggers.left.release = percent; break;
        case SettingsRow::RTRelease: candidate.triggers.right.release = percent; break;
        default: throw std::logic_error("Unexpected calibration setting");
        }
    }
    candidate.validate();
    undo_ = draft_;
    draft_ = candidate;
    test_->previewed = true;
}

void ControlsMenu::open(Page page, std::size_t row) {
    if (page != Page::Test) test_.reset();
    page_ = page;
    row_ = row;
}

ChangedRows ControlsMenu::changedRows(const ControllerProfile& reference) const {
    // Compare stored values directly. Fractional settings can look identical
    // at the editor's displayed precision but still change the response.
    const auto& a = draft_.sticks;
    const auto& b = reference.sticks;
    ChangedRows rows;
    rows.set(index(SettingsRow::MoveDeadzone), a.moveDeadzone != b.moveDeadzone);
    rows.set(index(SettingsRow::LookDeadzone), a.lookDeadzone != b.lookDeadzone);
    rows.set(index(SettingsRow::Yaw), a.yawPerSecond != b.yawPerSecond);
    rows.set(index(SettingsRow::Pitch), a.pitchPerSecond != b.pitchPerSecond);
    rows.set(index(SettingsRow::InvertY), a.invertStickY != b.invertStickY);
    rows.set(index(SettingsRow::SwapSticks), a.swapSticks != b.swapSticks);
    rows.set(index(SettingsRow::MoveCurve), a.moveCurve != b.moveCurve);
    rows.set(index(SettingsRow::LookCurve), a.lookCurve != b.lookCurve);
    rows.set(index(SettingsRow::LTRelease), draft_.triggers.left.release != reference.triggers.left.release);
    rows.set(index(SettingsRow::LTPress), draft_.triggers.left.press != reference.triggers.left.press);
    rows.set(index(SettingsRow::RTRelease), draft_.triggers.right.release != reference.triggers.right.release);
    rows.set(index(SettingsRow::RTPress), draft_.triggers.right.press != reference.triggers.right.press);
    rows.set(index(SettingsRow::WalkMode), draft_.toggleWalk != reference.toggleWalk);
    rows.set(index(SettingsRow::CrouchMode), draft_.toggleCrouch != reference.toggleCrouch);
    for (std::size_t i = 0; i < routeCount; ++i)
        rows.set(first + i, draft_.bindings[i] != reference.bindings[i]);
    return rows;
}

void ControlsMenu::adjust(bool increase, bool repeat) {
    auto& sticks = draft_.sticks;
    const auto set = [this, repeat](auto& target, auto value) {
        if (target == value) return; // a held direction at the limit must preserve Undo
        // Undo the entire hold, including a fractional starting value.
        if (!repeat) undo_ = draft_;
        target = value;
    };
    const auto deadzone = [increase](float value) {
        const auto begin = deadzoneSteps.begin(), end = deadzoneSteps.end();
        if (increase) {
            const auto above = std::upper_bound(begin, end, value);
            return above == end ? deadzoneSteps.back() : *above;
        }
        const auto atOrAbove = std::lower_bound(begin, end, value);
        return atOrAbove == begin ? deadzoneSteps.front() : *(atOrAbove - 1);
    };
    const auto speed = [increase](float value) {
        return std::clamp(value + (increase ? 5 : -5), 0.f, 1080.f);
    };
    const auto curve = [increase](StickCurve current) {
        const int step = static_cast<int>(current) + (increase ? 1 : -1);
        return static_cast<StickCurve>(std::clamp(step, 0, static_cast<int>(StickCurve::Cubic)));
    };
    const auto threshold = [increase, &set](TriggerThresholds& t, bool press) {
        const int change = increase ? 5 : -5;
        if (press) set(t.press, std::clamp(t.press + change, t.release + 5, 100));
        else set(t.release, std::clamp(t.release + change, 5, t.press - 5));
    };
    switch (static_cast<SettingsRow>(row_)) {
    case SettingsRow::MoveDeadzone: set(sticks.moveDeadzone, deadzone(sticks.moveDeadzone)); break;
    case SettingsRow::LookDeadzone: set(sticks.lookDeadzone, deadzone(sticks.lookDeadzone)); break;
    case SettingsRow::WalkMode: set(draft_.toggleWalk, increase); break;
    case SettingsRow::CrouchMode: set(draft_.toggleCrouch, increase); break;
    case SettingsRow::MoveCurve: set(sticks.moveCurve, curve(sticks.moveCurve)); break;
    case SettingsRow::LookCurve: set(sticks.lookCurve, curve(sticks.lookCurve)); break;
    case SettingsRow::Yaw: set(sticks.yawPerSecond, speed(sticks.yawPerSecond)); break;
    case SettingsRow::Pitch: set(sticks.pitchPerSecond, speed(sticks.pitchPerSecond)); break;
    case SettingsRow::InvertY: set(sticks.invertStickY, increase); break;
    case SettingsRow::SwapSticks: set(sticks.swapSticks, increase); break;
    case SettingsRow::LTRelease: threshold(draft_.triggers.left, false); break;
    case SettingsRow::LTPress: threshold(draft_.triggers.left, true); break;
    case SettingsRow::RTRelease: threshold(draft_.triggers.right, false); break;
    case SettingsRow::RTPress: threshold(draft_.triggers.right, true); break;
    default: return;
    }
}

void ControlsMenu::cycle(bool increase) {
    // Default actions in route order, followed by Unbound.
    const auto begin = position_ < firstSlot ? 0 : firstSlot;
    const auto end = position_ < firstSlot ? firstSlot : routeCount;
    auto i = begin;
    while (i < end && routes[i].initial != candidate_) ++i;
    i = begin + next(i - begin, increase, end - begin + 1);
    candidate_ = i == end ? Action::None : routes[i].initial;
}

std::optional<BindingPreview> ControlsMenu::previewBinding(BindingEdit edit) const {
    if (page_ != Page::Binding && page_ != Page::Conflict) return {};
    if (candidate_ == draft_.bindings[position_]) return {};
    BindingPreview result{draft_, {}, {}, {}};
    auto& bindings = result.profile.bindings;
    if (edit == BindingEdit::Swap) {
        if (candidate_ == Action::None || draft_.sources(candidate_).count() != 1) return {};
        const auto other = std::find(bindings.begin(), bindings.end(), candidate_);
        result.changedSources.set(other - bindings.begin());
        *other = bindings[position_];
    } else if (edit != BindingEdit::Assign) {
        return {};
    }
    bindings[position_] = candidate_;
    result.changedSources.set(position_);
    const auto before = draft_.unassignedActions();
    const auto after = result.profile.unassignedActions();
    result.lost = after & ~before;
    result.restored = before & ~after;
    return result;
}

void ControlsMenu::changeBinding(BindingEdit edit) {
    const auto preview = previewBinding(edit);
    if (!preview) return;
    undo_ = draft_;
    draft_ = preview->profile;
    open(Page::Controls, first + position_);
}

void ControlsMenu::update(ControllerSession& session, const ControllerFrame& frame) {
    if (page_ == Page::RecoveryCancelled) return; // host returns to launcher
    if (page_ == Page::Recovery) {
        reviewRecovery(session, frame);
        return;
    }
    if (!session.paused()) {
        open(Page::Gameplay);
        return;
    }
    if (epoch_ != session.pauseEpoch()) {
        epoch_ = session.pauseEpoch();
        draft_ = session.profile();
        undo_.reset();
        const bool settings = frame.pauseEpoch == epoch_ &&
                              frame.gameplay.pressed[index(Action::Settings)];
        open(settings ? Page::Controls : Page::Pause);
    }
    if (frame.pauseEpoch != epoch_) return;
    const auto event = frame.menu;
    if (page_ == Page::Test) {
        if (event == MenuEvent::Cancel) open(Page::Controls, index(SettingsRow::Test));
        else if (frame.menuPad.connected) {
            const auto& buttons = frame.menuPad.buttons;
            const bool preview = frame.menuArmed && buttons.count() == 1 &&
                                 buttons[index(Control::North)] && test_->canPreview();
            if (preview) previewCalibration();
            test_->sample(frame.menuPad, draft_, preview || event == MenuEvent::Confirm,
                          frame.menuSeconds, frame.menuArmed);
        }
        return; // sweeping the sticks must never navigate or edit
    }
    if (event == MenuEvent::None) return;
    const bool down = event == MenuEvent::Down;
    const bool confirm = event == MenuEvent::Confirm;
    if (event == MenuEvent::Cancel) {
        if (page_ == Page::Conflict) open(Page::Binding);
        else if (page_ == Page::Binding) open(Page::Controls, first + position_);
        else if (page_ == Page::Controls) {
            draft_ = session.profile();
            undo_.reset();
            open(Page::Pause, index(PauseRow::Controls));
        }
        return; // never auto-resume
    }
    if (page_ == Page::Binding) {
        if (!confirm) cycle(down || event == MenuEvent::Right);
        else if (candidate_ == draft_.bindings[position_]) open(Page::Controls, first + position_);
        else if (candidate_ != Action::None && draft_.sources(candidate_).any()) open(Page::Conflict);
        else changeBinding(BindingEdit::Assign);
        return;
    }
    if (event == MenuEvent::Up || down) {
        const auto count = page_ == Page::Pause ? index(PauseRow::Count) :
            page_ == Page::Controls ? index(SettingsRow::Count) :
            canSwap() ? index(ConflictRow::Count) : index(ConflictRow::Swap);
        row_ = next(row_, down, count);
        return;
    }
    if (!confirm) {
        if (page_ == Page::Controls) adjust(event == MenuEvent::Right, frame.menuRepeat);
        return;
    }
    if (page_ == Page::Pause) {
        if (row_ == index(PauseRow::Controls)) open(Page::Controls);
        else if (row_ == index(PauseRow::ChangeController)) {
            session.clearSelection();
            open(Page::Pause);
        } else if (row_ == index(PauseRow::Resume) && session.resume()) open(Page::Gameplay);
    } else if (page_ == Page::Conflict) {
        if (row_ == index(ConflictRow::Cancel)) open(Page::Binding);
        else changeBinding(row_ == index(ConflictRow::Swap) ? BindingEdit::Swap : BindingEdit::Assign);
    } else if (page_ == Page::Controls) {
        if (row_ >= first && row_ < first + routeCount) {
            position_ = row_ - first;
            candidate_ = draft_.bindings[position_];
            open(Page::Binding);
        } else if (row_ == index(SettingsRow::Test)) {
            if (!frame.menuPad.connected) return;
            open(Page::Test);
            test_.emplace().sample(frame.menuPad, draft_, true, frame.menuSeconds);
        } else if (row_ == index(SettingsRow::Undo)) {
            if (undo_) draft_ = *undo_;
            undo_.reset();
        } else if (row_ == index(SettingsRow::Defaults)) {
            if (defaultsRows().none()) return; // keep the previous Undo point
            undo_ = draft_;
            draft_ = ControllerProfile{};
        } else if (row_ == index(SettingsRow::Apply)) {
            if (baseline_.newer) return; // retain the paused draft for inspection or discard
            if (root_) {
                const auto saved = saveProfile(*root_, draft_, &baseline_);
                baseline_ = {saved, 0, saved.generation};
                session.setProfile(saved.profile);
                saved_ = saved.generation;
            } else session.setProfile(draft_);
            epoch_ = session.pauseEpoch();
            undo_.reset();
            open(Page::Pause);
        } else if (row_ == index(SettingsRow::Discard)) {
            draft_ = session.profile();
            undo_.reset();
            open(Page::Pause, index(PauseRow::Controls));
        }
    }
}

} // namespace pp::input
