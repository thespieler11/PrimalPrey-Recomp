#include "controls_menu.hpp"
#include <algorithm>
#include <cmath>

namespace pp::input {
namespace {
// These are guidance heuristics, separate from gameplay and Resume thresholds.
constexpr float maxSpread = .05f;
constexpr double minimumStepSeconds = .2;
constexpr int beyondEditor = 101;

int stickStep(float radius, float current) {
    if (radius <= current) return 0;
    // Equality is centered. Pick the smallest editor step covering the
    // measured radius, even if the saved setting is just below that step.
    const auto step = std::lower_bound(deadzoneSteps.begin(), deadzoneSteps.end(), radius);
    return step == deadzoneSteps.end() ? beyondEditor : static_cast<int>(step - deadzoneSteps.begin());
}

int triggerStep(float travel, TriggerThresholds thresholds) {
    if (thresholds.released(travel)) return 0;
    // Release is strict. Do not silently move the player's press point.
    while (thresholds.release < thresholds.press - 5) {
        thresholds.release = std::min(thresholds.release + 5, thresholds.press - 5);
        if (thresholds.released(travel)) return thresholds.release;
    }
    return beyondEditor;
}
} // namespace

void IdleReading::record(float value, int requiredStep, double interval) {
    peak = std::max(peak, value);
    if (!requiredStep) return;
    outsideSeconds += interval;
    // Count only evidence for the largest adjustment. A spike on top of
    // sustained drift must not borrow the time spent one step lower.
    if (requiredStep > highestStep_) {
        highestStep_ = requiredStep;
        stepSeconds_ = 0;
    }
    if (requiredStep == highestStep_) stepSeconds_ += interval;
}

void IdleReading::finish(float spread) {
    if (spread > maxSpread || (highestStep_ && stepSeconds_ < minimumStepSeconds)) {
        advice = IdleAdvice::Retest;
    } else if (highestStep_ == beyondEditor) {
        advice = IdleAdvice::Limit;
    } else if (highestStep_) {
        advice = IdleAdvice::Increase;
        suggestedPercent = highestStep_;
    }
}

void IdleCheck::update(const Pad& pad, const ControllerProfile& draft, float seconds, bool menuArmed) {
    // A delivered button tap can fall entirely between snapshots.
    // The session excludes that poll even when the pad looks idle.
    const bool eligible = menuArmed && !pad.unmappedButtonHeld;
    const bool westOnly = eligible && pad.buttons[index(Control::West)] && pad.buttons.count() == 1;
    const bool start = westReady_ && westOnly;
    westReady_ = pad.buttons.none() && !pad.unmappedButtonHeld;
    if (start) {
        *this = {};
        state = IdleState::ReleaseWest;
        return;
    }
    if (state != IdleState::ReleaseWest && state != IdleState::Sampling) return;
    const bool first = state == IdleState::ReleaseWest;
    if (first && westOnly) return;
    const auto validStick = [](Vec v) { return std::abs(v.x) <= 1 && std::abs(v.y) <= 1; };
    if (!eligible || !pad.connected || pad.buttons.any() || !validStick(pad.left) || !validStick(pad.right) ||
        !(pad.lt >= 0 && pad.lt <= 1 && pad.rt >= 0 && pad.rt <= 1) ||
        !(seconds > 0 && seconds <= .1f)) {
        state = IdleState::Retry;
        return;
    }
    if (first) {
        state = IdleState::Sampling;
        leftLow_ = leftHigh_ = pad.left;
        rightLow_ = rightHigh_ = pad.right;
        ltLow_ = pad.lt;
        rtLow_ = pad.rt;
        left.setting = draft.sticks.swapSticks ? SettingsRow::LookDeadzone : SettingsRow::MoveDeadzone;
        right.setting = draft.sticks.swapSticks ? SettingsRow::MoveDeadzone : SettingsRow::LookDeadzone;
        lt.setting = SettingsRow::LTRelease;
        rt.setting = SettingsRow::RTRelease;
    }
    // The first sample establishes the start. Never count time spent holding West.
    const double interval = first ? 0 : std::min<double>(seconds, duration - elapsed);
    elapsed += interval;
    latest_ = pad;
    measure(pad, draft, interval);
    if (elapsed < duration) return;
    left.finish(std::hypot(leftHigh_.x - leftLow_.x, leftHigh_.y - leftLow_.y));
    right.finish(std::hypot(rightHigh_.x - rightLow_.x, rightHigh_.y - rightLow_.y));
    lt.finish(lt.peak - ltLow_);
    rt.finish(rt.peak - rtLow_);
    state = IdleState::Complete;
}

// Keep the other axis from the most recent snapshot or event. Events can
// raise a peak or widen a range, but cannot establish sustained drift.
void IdleCheck::noteStick(StickAxis axis, float value, const ControllerProfile& draft) {
    if (state != IdleState::Sampling) return;
    if (!(std::abs(value) <= 1)) {
        state = IdleState::Retry;
        return;
    }
    switch (axis) {
    case StickAxis::LeftX:  latest_.left.x = value; break;
    case StickAxis::LeftY:  latest_.left.y = value; break;
    case StickAxis::RightX: latest_.right.x = value; break;
    case StickAxis::RightY: latest_.right.y = value; break;
    }
    measure(latest_, draft, 0);
}

void IdleCheck::noteTrigger(Control trigger, float travel, const ControllerProfile& draft) {
    if (state != IdleState::Sampling || (trigger != Control::LT && trigger != Control::RT)) return;
    if (!(travel >= 0 && travel <= 1)) {
        state = IdleState::Retry;
        return;
    }
    if (trigger == Control::LT) latest_.lt = travel;
    else latest_.rt = travel;
    measure(latest_, draft, 0);
}

void IdleCheck::measure(const Pad& pad, const ControllerProfile& draft, double interval) {
    const auto stick = [&](IdleReading& reading, Vec raw, Vec& low, Vec& high, float deadzone) {
        low = {std::min(low.x, raw.x), std::min(low.y, raw.y)};
        high = {std::max(high.x, raw.x), std::max(high.y, raw.y)};
        const auto radius = std::hypot(raw.x, raw.y);
        reading.record(radius, stickStep(radius, deadzone), interval);
    };
    const auto& s = draft.sticks;
    stick(left, pad.left, leftLow_, leftHigh_, s.swapSticks ? s.lookDeadzone : s.moveDeadzone);
    stick(right, pad.right, rightLow_, rightHigh_, s.swapSticks ? s.moveDeadzone : s.lookDeadzone);
    ltLow_ = std::min(ltLow_, pad.lt);
    rtLow_ = std::min(rtLow_, pad.rt);
    lt.record(pad.lt, triggerStep(pad.lt, draft.triggers.left), interval);
    rt.record(pad.rt, triggerStep(pad.rt, draft.triggers.right), interval);
}
} // namespace pp::input
