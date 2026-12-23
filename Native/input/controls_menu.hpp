#pragma once
#include "controller.hpp"
#include "profile_store.hpp"
#include <array>
#include <stdexcept>

namespace pp::input {

enum class Page { Gameplay, Pause, Controls, Binding, Conflict, Test, Recovery, RecoveryCancelled };
enum class RecoveryRow { Cancel, Defaults, LastVerified, Count };
enum class PauseRow { Resume, Controls, ChangeController, Count };
enum class SettingsRow {
    MoveDeadzone, LookDeadzone, Yaw, Pitch, InvertY, SwapSticks,
    LTRelease, LTPress, RTRelease, RTPress, MoveCurve, LookCurve,
    WalkMode, CrouchMode, FirstBinding, Test = FirstBinding + routeCount, Undo, Defaults, Apply, Discard, Count
};
enum class ConflictRow { Cancel, Share, Swap, Count };

// One bit per editable row, including each binding in logical route order.
using ChangedRows = std::bitset<index(SettingsRow::Test)>;

enum class BindingEdit { Assign, Swap }; // Assign also covers Share and Unbound
struct BindingPreview {
    ControllerProfile profile;
    std::bitset<routeCount> changedSources;
    Actions lost, restored; // relative to the draft immediately before this edit
};

// Profiles preserve arbitrary float deadzones. Compare against the same
// values the editor writes, including at the two neighboring float values.
inline constexpr auto deadzoneSteps = [] {
    std::array<float, 96> steps{};
    for (std::size_t i = 0; i < steps.size(); ++i) steps[i] = static_cast<float>(i) / 100.f;
    return steps;
}();

// Physical ranges are independent of stick swap. The predicted response
// uses the draft. No measurements are persisted or applied automatically.
struct StickMeter {
    Vec raw, low, high;
    float radius = 0, peak = 0;
    void sample(Vec value, bool reset);
};
struct TriggerMeter {
    float raw = 0, peak = 0;
    bool down = false;
    void sample(float value, TriggerThresholds thresholds, bool reset);
};

enum class IdleState { Off, ReleaseWest, Sampling, Complete, Retry };
enum class IdleAdvice { Keep, Increase, Retest, Limit };
struct IdleReading {
    SettingsRow setting{};
    float peak = 0;
    double outsideSeconds = 0;
    IdleAdvice advice = IdleAdvice::Keep;
    std::optional<int> suggestedPercent;
private:
    friend struct IdleCheck;
    int highestStep_ = 0;
    double stepSeconds_ = 0;
    void record(float value, int requiredStep, double interval);
    void finish(float spread);
};

// Opt-in observation only. Results are valid only in Complete and disappear
// on reset, departure or interruption. The draft is never edited here.
struct IdleCheck {
    static constexpr double duration = 2.0;
    IdleState state = IdleState::Off;
    double elapsed = 0;
    IdleReading left, right, lt, rt;
    void update(const Pad& pad, const ControllerProfile& draft, float seconds, bool menuArmed = true);
    void noteStick(StickAxis axis, float value, const ControllerProfile& draft);
    void noteTrigger(Control trigger, float travel, const ControllerProfile& draft);
private:
    void measure(const Pad& pad, const ControllerProfile& draft, double interval);
    Pad latest_{};
    bool westReady_ = false;
    Vec leftLow_, leftHigh_, rightLow_, rightHigh_;
    float ltLow_ = 0, rtLow_ = 0;
};
struct AnalogTest {
    StickMeter left, right;
    TriggerMeter lt, rt;
    StickOutput response;
    bool centered = false, released = false;
    IdleCheck idle;
    bool previewed = false;
    bool canPreview() const;
    void sample(const Pad& pad, const ControllerProfile& draft, bool reset, float seconds, bool menuArmed = true);
private:
    bool buttonsReleased_ = false;
};

// Renderer-independent. One menu per session. Forward each poll result once.
// A storage failure throws and leaves the paused draft available for retry.
class ControlsMenu {
public:
    ControlsMenu() = default; // in-memory only
    // A bare path expects empty storage. Use openControllerSettings for existing profiles.
    explicit ControlsMenu(const std::filesystem::path& root, const ProfileScan& baseline = {})
        : root_(root), baseline_(baseline) {}
    static ControlsMenu recovery(const std::filesystem::path& root, const ProfileScan& scan);
    const ProfileScan* pendingRecovery() const { return page_ == Page::Recovery ? &baseline_ : nullptr; }
    // Expose the reason to disable Apply even after leaving recovery.
    std::optional<NewerProfile> newerProfile() const { return baseline_.newer; }
    bool recoveryChanged() const { return page_ == Page::Recovery && recoveryChanged_; }
    void update(ControllerSession& session, const ControllerFrame& frame);
    // Selected-device events during the idle test only. Never navigate here.
    void noteStick(StickAxis axis, float value) {
        if (test_) test_->idle.noteStick(axis, value, draft_);
    }
    void noteTrigger(Control trigger, float travel) {
        if (test_) test_->idle.noteTrigger(trigger, travel, draft_);
    }
    Page page() const { return page_; }
    std::size_t row() const { return row_; }
    const ControllerProfile& draft() const { return draft_; }
    ChangedRows changedRows(const ControllerProfile& reference) const;
    ChangedRows defaultsRows() const { return changedRows(ControllerProfile{}); }
    ChangedRows undoRows() const { return undo_ ? changedRows(*undo_) : ChangedRows{}; }
    const std::optional<AnalogTest>& analogTest() const { return test_; }
    bool canUndo() const { return undo_.has_value(); }
    // On Binding and Conflict, position identifies the edited source.
    std::size_t position() const { return position_; }
    Action candidate() const { return candidate_; }
    // Empty for a no-op, an unavailable swap or an unrelated menu page.
    std::optional<BindingPreview> previewBinding(BindingEdit edit) const;
    bool canSwap() const { return previewBinding(BindingEdit::Swap).has_value(); }
    std::optional<std::uint64_t> savedGeneration() const { return saved_; }
private:
    void open(Page page, std::size_t row = 0);
    void reviewRecovery(ControllerSession& session, const ControllerFrame& frame);
    void previewCalibration();
    void adjust(bool increase, bool repeat);
    void changeBinding(BindingEdit edit);
    void cycle(bool increase);
    std::optional<std::filesystem::path> root_;
    ProfileScan baseline_;
    bool recoveryChanged_ = false;
    std::optional<std::uint64_t> saved_;
    std::uint64_t epoch_ = 0;
    Page page_ = Page::Gameplay;
    std::size_t row_ = 0, position_ = 0;
    ControllerProfile draft_;
    std::optional<ControllerProfile> undo_;
    std::optional<AnalogTest> test_;
    Action candidate_ = Action::None;
};

// Keep the profile used at startup and the destination for Apply together.
// Opening a profile is read-only. Recovery never publishes a generation.
// Prompt is the interactive policy. LastVerified and Defaults are immediate choices.
enum class ProfileRecovery { RequireClean, LastVerified, Defaults, Prompt };
struct ProfileRecoveryRequired : std::runtime_error {
    explicit ProfileRecoveryRequired(const ProfileScan& scan)
        : std::runtime_error(scan.newer
              ? "Newer controller settings found. Recovery is read-only in this build."
              : "Incomplete or unreadable controller settings. Choose a recovery profile."),
          skipped(scan.skipped), hasVerified(scan.latest.has_value()), newer(scan.newer) {}
    std::size_t skipped;
    bool hasVerified;
    std::optional<NewerProfile> newer;
};
struct ControllerSetup {
    ControlsMenu menu;
    ControllerProfile profile;
    std::optional<std::uint64_t> generation;
    std::size_t skipped;
    std::optional<int> sourceVersion{};
    bool needsMigration() const {
        return sourceVersion && *sourceVersion < currentProfileVersion;
    }
};
ControllerSetup openControllerSettings(const std::filesystem::path& root,
                                      ProfileRecovery recovery = ProfileRecovery::RequireClean);

} // namespace pp::input
