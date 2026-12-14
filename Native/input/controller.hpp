#pragma once

#include "controller_profile.hpp"
#include <optional>

namespace pp::input {

enum class Backend { XInput, SDL3 };
struct Device {
    Backend backend;
    std::uint32_t id; // XInput slot or opened SDL instance ID, never an SDL ordinal
    bool valid() const {
        return (backend == Backend::XInput && id < 4) || (backend == Backend::SDL3 && id != 0);
    }
};

enum class StickAxis { LeftX, LeftY, RightX, RightY };
enum class Wheel { None, Slots, Extras };
struct ControllerFrame {
    Frame gameplay;
    MenuEvent menu = MenuEvent::None;
    Pad menuPad; // unfiltered axes for the paused tuning page only
    Wheel wheel = Wheel::None;
    unsigned highlight = 0; // one-based clockwise from up, zero cancels
    std::uint64_t pauseEpoch = 0; // discard stale menu events after interruption
    float menuSeconds = 0; // elapsed poll interval for the paused idle check
    bool menuArmed = false; // sampled shortcuts require armed input with no hidden digital tap
    bool menuRepeat = false; // continuation of a held menu direction
};

// Single-device host prototype. The host owns polling, focus events and simulation.
class ControllerSession {
public:
    explicit ControllerSession(Device selected, StickSettings sticks = {});
    StickSettings sticks() const { return profile_.sticks; }
    const ControllerProfile& profile() const { return profile_; }
    void setProfile(const ControllerProfile& profile);
    // Apply as one change. Invalid settings throw without disturbing the session.
    // Successful changes pause and require fresh neutral input before Resume.
    void setSticks(StickSettings sticks);
    // Call immediately on focus loss, overlay open or minimize, even between ticks.
    void setActive(bool active);
    // On removal the session forgets its selection. Reconfirm before polling again.
    void select(Device device);
    void clearSelection(); // explicit handoff or loss, always stays paused
    bool accepts(Device device) const;
    bool invalidate(Device device) {
        if (!accepts(device)) return false;
        update(device, {}, 0);
        return true;
    }
    std::optional<Device> selected() const { return selected_; }
    bool paused() const { return paused_; }
    std::uint64_t pauseEpoch() const { return pauseEpoch_; }
    // Only call after choosing Resume in the menu. Requires a neutral menu sample.
    bool resume();
    // Preserve short gameplay taps from the host event pump. Poll once
    // after draining events to resolve the pair against the latest state.
    void noteButtonPress(Device source, Control button);
    void noteButtonRelease(Device source, Control button);
    void noteTrigger(Device source, Control trigger, float travel);
    // While paused, delivered excursions can veto Resume even if both
    // snapshots are centered. Stick values use the normalized Pad signs.
    void noteStick(Device source, StickAxis axis, float value);
    ControllerFrame update(Device source, Pad pad, float seconds);
private:
    void interrupt();
    void resetMenuInput();
    bool active_ = true;
    std::uint64_t pauseEpoch_ = 0;
    std::optional<Device> selected_;
    ControllerProfile profile_;
    Mapper mapper_;
    Menu menu_;
    Wheel wheel_ = Wheel::None;
    unsigned highlight_ = 0; // only valid during this shoulder hold
    bool recentering_ = false;
    Buttons releasedShortcuts_;
    bool digitalMenu_ = true;
    bool paused_ = false, canResume_ = false, pendingMission_ = false;
    bool resumeConflict_ = false;
    Pad pausedAxes_{};
    Buttons queued_;
    Actions toggled_; // Walk and Crouch only, never persisted
};

} // namespace pp::input
