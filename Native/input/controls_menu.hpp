#pragma once
#include "controller.hpp"
#include "profile_store.hpp"

namespace pp::input {

enum class Page { Gameplay, Pause, Controls, Binding, Conflict };
enum class PauseRow { Resume, Controls, Count };
enum class SettingsRow {
    MoveDeadzone, LookDeadzone, Yaw, Pitch, InvertY, SwapSticks,
    LTRelease, LTPress, RTRelease, RTPress, MoveCurve, LookCurve,
    FirstBinding, Undo = FirstBinding + routeCount, Defaults, Apply, Discard, Count
};
enum class ConflictRow { Cancel, Share, Swap, Count };

// Renderer-independent. One menu per session. Forward each poll result once.
// A storage failure throws and leaves the paused draft available for retry.
class ControlsMenu {
public:
    ControlsMenu() = default; // in-memory only
    explicit ControlsMenu(const std::filesystem::path& root) : root_(root) {}
    void update(ControllerSession& session, const ControllerFrame& frame);
    Page page() const { return page_; }
    std::size_t row() const { return row_; }
    const ControllerProfile& draft() const { return draft_; }
    bool canUndo() const { return undo_.has_value(); }
    // On Binding and Conflict, position identifies the edited source.
    std::size_t position() const { return position_; }
    Action candidate() const { return candidate_; }
    bool canSwap() const { return draft_.sources(candidate_).count() == 1; }
    std::optional<std::uint64_t> savedGeneration() const { return saved_; }
private:
    void open(Page page, std::size_t row = 0);
    void adjust(bool increase);
    void changeBinding(bool swap);
    void cycle(bool increase);
    std::optional<std::filesystem::path> root_;
    std::optional<std::uint64_t> saved_;
    std::uint64_t epoch_ = 0;
    Page page_ = Page::Gameplay;
    std::size_t row_ = 0, position_ = 0;
    ControllerProfile draft_;
    std::optional<ControllerProfile> undo_;
    Action candidate_ = Action::None;
};

} // namespace pp::input
