#pragma once
#include "pick_audit.hpp"
#include "sdl_pad.hpp"
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

namespace pp::input {

// Diagnostic only. Hold one reference per SDL endpoint through selection
// and recording. The host sends only the chosen pad to the session.
class SDLTrialPads {
public:
    std::vector<PadSource> read(const SDL_JoystickID* ids, int count) {
        if (pads_.empty()) {
            for (int i = 0; i < count; ++i) {
                Handle handle(SDL_OpenGamepad(ids[i]), SDL_CloseGamepad);
                if (!handle) throw std::runtime_error("Could not open an SDL trial endpoint");
                pads_.push_back(std::move(handle));
            }
        }
        if (static_cast<int>(pads_.size()) != count)
            throw std::runtime_error("SDL device count changed during trial");
        std::vector<PadSource> samples;
        for (int i = 0; i < count; ++i) {
            auto* pad = pads_[i].get();
            if (SDL_GetGamepadID(pad) != ids[i])
                throw std::runtime_error("SDL device order changed during trial");
            samples.push_back({{Backend::SDL3, ids[i]}, readSDL(pad)});
        }
        return samples;
    }
private:
    using Handle = std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)>;
    std::vector<Handle> pads_;
};

// For endpoints expected to stay at rest, advance both components in SDL
// delivery order. An excursion can disappear before the next snapshot.
inline void checkRestingAxis(Pad& previous, const SDL_GamepadAxisEvent& event) {
    const float value = axis(event.value);
    switch (event.axis) {
    case SDL_GAMEPAD_AXIS_LEFTX:  previous.left.x = value; break;
    case SDL_GAMEPAD_AXIS_LEFTY:  previous.left.y = -value; break;
    case SDL_GAMEPAD_AXIS_RIGHTX: previous.right.x = value; break;
    case SDL_GAMEPAD_AXIS_RIGHTY: previous.right.y = -value; break;
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
        if (TriggerThresholds{}.down(event.value / 32767.f, true))
            throw std::runtime_error("Unexpected trigger motion on a resting controller");
        return;
    default: return;
    }
    if (!sticksCentered(previous, {}))
        throw std::runtime_error("Unexpected stick motion on a resting controller");
}

// Keep a separate pair of axes for every endpoint even before selection.
// Replace the event state with each snapshot so unrelated pads or vanished
// instance IDs cannot contribute to a diagonal.
class PickAxes {
    std::map<std::uint32_t, Pad> last_;
public:
    void observe(const SDL_GamepadAxisEvent& event) {
        checkRestingAxis(last_[event.which], event);
    }
    void sample(const std::vector<PadSource>& pads) {
        last_.clear();
        for (const auto& source : pads) {
            requirePickRest(source.pad);
            if (source.device.backend == Backend::SDL3) last_[source.device.id] = source.pad;
        }
    }
    Pad previous(std::uint32_t id) const {
        const auto it = last_.find(id);
        return it == last_.end() ? Pad{} : it->second;
    }
};

// Fail the trial on ambiguity. Other pads are observed for duplicate input,
// never used as alternate sources of actions.
class TrialPicker {
public:
    explicit TrialPicker(Backend backend) : picker_(backend) {}

    // Between series trials retain the original roster and all checks on
    // resting pads. Require another neutral, South down and South release.
    void repick() {
        if (!chosen_) throw std::runtime_error("No controller picked in previous trial");
        picker_.reset();
        axes_.sample(roster_);
        waiting_ = true;
    }

    std::optional<std::size_t> update(const std::vector<PadSource>& pads) {
        if (pads.size() > 4) throw std::runtime_error("Trial supports at most four endpoints");
        for (const auto& source : pads)
            if (!source.pad.connected) throw std::runtime_error("Disconnected trial endpoint");
        if (!chosen_ || waiting_) axes_.sample(pads);
        if (!chosen_) {
            const auto result = picker_.update(pads);
            if (picker_.ambiguous())
                throw std::runtime_error("Ambiguous selection. Check for mirrored pads and press only South.");
            if (!result) return {};
            roster_ = pads;
            for (std::size_t i = 0; i < pads.size(); ++i) {
                if (pads[i].device.id == result->id) chosen_ = i;
            }
            const bool sdl = result->backend == Backend::SDL3;
            phase_ = (sdl ? "sdl_" : "slot_") + std::to_string(sdl ? *chosen_ : result->id);
        }
        if (pads.size() != roster_.size()) throw std::runtime_error("Device count changed during trial");
        for (std::size_t i = 0; i < pads.size(); ++i) {
            if (pads[i].device.backend != roster_[i].device.backend || pads[i].device.id != roster_[i].device.id)
                throw std::runtime_error("Device changed during trial");
            const auto& p = pads[i].pad;
            if (i != *chosen_ && (p.buttons.any() || !sticksCentered(p, {}) ||
                                  !TriggerSettings{}.released(p.lt, p.rt)))
                throw std::runtime_error("Another controller active during trial");
            roster_[i].pad = p;
        }
        if (waiting_) {
            const auto result = picker_.update(pads);
            if (picker_.ambiguous()) throw std::runtime_error("Expected South alone between trials");
            if (!result) return {};
            if (result->id != roster_[*chosen_].device.id)
                throw std::runtime_error("Controller changed between trials");
            waiting_ = false;
        }
        return chosen_;
    }
    void observe(const SDL_Event& event) {
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED || event.type == SDL_EVENT_GAMEPAD_REMAPPED ||
            event.type == SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED)
            throw std::runtime_error("SDL endpoint changed during selection or trial");
        if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
            if (!chosen_ || waiting_) {
                axes_.observe(event.gaxis);
                if (!chosen_) return;
            }
            for (auto& source : roster_) {
                if (source.device.id != event.gaxis.which) continue;
                if (!waiting_ && source.device.id != roster_[*chosen_].device.id)
                    checkRestingAxis(source.pad, event.gaxis);
                return;
            }
            throw std::runtime_error("Unknown controller sent axis input during trial");
        }
        if (event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN) return;
        if (chosen_ && event.gbutton.which != roster_[*chosen_].device.id)
            throw std::runtime_error("Another controller sent a button event during trial");
        if (!chosen_ || waiting_) {
            picker_.observePress({Backend::SDL3, event.gbutton.which},
                                 event.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH);
            if (picker_.ambiguous()) throw std::runtime_error("Ambiguous button events during selection");
        }
    }
    const char* phase() const { return phase_.c_str(); }
private:
    PickAxes axes_;
    ControllerPicker picker_;
    bool waiting_ = false;
    std::optional<std::size_t> chosen_;
    std::vector<PadSource> roster_;
    std::string phase_;
};

} // namespace pp::input
