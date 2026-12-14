#pragma once
#include "controller_profile.hpp"
#include <vector>

namespace pp::input {

// Physical positions only. The host supplies glyphs and localized labels.
// A button prompt makes no assumption about an opaque action's duration.
enum class PromptGesture { Button, Hold, Toggle, Release, Stick, WheelRelease };
enum class PromptStick { None, Left, Right };
struct ControllerPrompt {
    PromptGesture gesture;
    Control button = Control::Count; // shoulder for a wheel, absent for stick movement
    PromptStick stick = PromptStick::None;
    Vec direction{}; // physical direction, positive Y up
    unsigned sector = 0, sectors = 0; // wheel positions start at one, clockwise from up
};

// Query a validated applied profile or a remap preview. Keep all aliases
// in route order. An empty list means there is no active gameplay gesture.
inline std::vector<ControllerPrompt> gameplayPrompts(const ControllerProfile& profile, Action action) {
    using Gesture = PromptGesture;
    const auto& tuning = profile.sticks;
    const auto move = tuning.swapSticks ? PromptStick::Right : PromptStick::Left;
    const auto look = tuning.swapSticks ? PromptStick::Left : PromptStick::Right;
    const auto stick = [](PromptStick side, float x, float y) {
        return std::vector<ControllerPrompt>{{Gesture::Stick, Control::Count, side, {x, y}}};
    };
    switch (action) {
    case Action::None:
    case Action::Count:
    case Action::Confirm:
    case Action::Cancel: return {};
    case Action::Pause: return {{Gesture::Button, Control::Start}};
    case Action::Settings: return {{Gesture::Button, Control::Down}};
    case Action::Mission: return {{Gesture::Release, Control::Back}};
    case Action::Forward: return stick(move, 0, 1);
    case Action::Backward: return stick(move, 0, -1);
    case Action::Left: return stick(move, -1, 0);
    case Action::Right: return stick(move, 1, 0);
    case Action::LookLeft:
    case Action::LookRight:
        if (!tuning.yawPerSecond) return {};
        return stick(look, action == Action::LookLeft ? -1.f : 1.f, 0);
    case Action::LookUp:
    case Action::LookDown:
        if (!tuning.pitchPerSecond) return {};
        return stick(look, 0, (action == Action::LookUp) != tuning.invertStickY ? 1.f : -1.f);
    default: break;
    }

    auto direct = Gesture::Button;
    if (action == Action::Walk) direct = profile.toggleWalk ? Gesture::Toggle : Gesture::Hold;
    if (action == Action::Crouch) direct = profile.toggleCrouch ? Gesture::Toggle : Gesture::Hold;
    std::vector<ControllerPrompt> result;
    const auto sources = profile.sources(action);
    for (std::size_t i = 0; i < routeCount; ++i) {
        if (!sources[i]) continue;
        if (i < firstSlot) {
            result.push_back({direct, profile.physical(i)});
        } else {
            const bool slots = i < firstExtra;
            const auto base = slots ? firstSlot : firstExtra;
            const auto end = slots ? firstExtra : routeCount;
            result.push_back({Gesture::WheelRelease, slots ? Control::LB : Control::RB, look, {},
                              static_cast<unsigned>(i - base + 1), static_cast<unsigned>(end - base)});
        }
    }
    return result;
}

} // namespace pp::input
