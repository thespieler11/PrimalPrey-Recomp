#pragma once
#include "controller_picker.hpp"
#include "controls_menu.hpp"

namespace pp::input {

enum class Interruption { FocusLost, Minimized, Overlay, Count };

// One backend, one session and one menu. Owns neither platform handles nor
// the event queue. Calls are synchronous on the host's input thread.
class ControllerHost {
public:
    explicit ControllerHost(Backend backend, ControlsMenu menu = {},
                            ControllerProfile profile = ControllerProfile{});
    Backend backend() const { return backend_; }
    // For hosts owning both platform adapters. Stop polling the old source
    // first. A change keeps the applied profile and requires a new pick.
    bool switchBackend(Backend backend);
    std::optional<Device> selected() const;
    // Selected pad's last raw snapshot for diagnostics. No sample on a
    // pick, a lost selection or while blocked. Never use this for dispatch.
    const std::optional<Pad>& sampledPad() const { return sampledPad_; }
    std::optional<Buttons> sampledButtons() const {
        if (sampledPad_) return sampledPad_->buttons;
        return {};
    }
    bool blocked() const { return interruptions_.any(); }
    bool paused() const { return !session_ || session_->paused(); }
    const ControlsMenu& menu() const { return menu_; }
    const ControllerProfile& profile() const { return session_ ? session_->profile() : initial_; }
    // Show which physical inputs need release. This snapshot cannot authorize
    // Resume, which also checks digital controls and intervening events.
    std::optional<AnalogRest> pausedAnalog() const {
        if (!paused() || !sampledPad_ || menu_.page() == Page::RecoveryCancelled) return {};
        return analogRest(*sampledPad_, profile().sticks, profile().triggers);
    }
    bool ambiguous() const { return picker_.ambiguous(); }

    // Set or clear only the reason reported by the platform event.
    void setInterrupted(Interruption reason, bool present);
    // Only while unselected. Never pass the same sample on to update().
    std::optional<Device> pick(const std::vector<PadSource>& pads);
    void notePickPress(Device device, bool south) {
        if (!blocked() && !selected()) picker_.observePress(device, south);
    }
    // Forward before discovery as well as selected-pad polling. An unmapped
    // digital press (Control::Count) can veto a pick or paused menu input.
    void noteButtonPress(Device device, Control button);
    void noteButtonRelease(Device device, Control button) {
        if (session_) session_->noteButtonRelease(device, button);
    }
    void noteTrigger(Device device, Control trigger, float travel) {
        if (!session_ || blocked() || !session_->accepts(device)) return;
        session_->noteTrigger(device, trigger, travel);
        menu_.noteTrigger(trigger, travel);
    }
    void noteStick(Device device, StickAxis axis, float value) {
        if (!session_ || blocked() || !session_->accepts(device)) return;
        session_->noteStick(device, axis, value);
        menu_.noteStick(axis, value);
    }
    bool invalidate(Device device);

    // No value means do not step the simulation. Includes the entire
    // Resume sample. The menu consumes pause and settings events internally.
    std::optional<ControllerFrame> update(Device source, Pad pad, float seconds);
private:
    Backend backend_;
    ControllerPicker picker_;
    std::optional<Pad> sampledPad_;
    ControlsMenu menu_;
    ControllerProfile initial_;
    std::optional<ControllerSession> session_;
    std::bitset<index(Interruption::Count)> interruptions_;
};

} // namespace pp::input
