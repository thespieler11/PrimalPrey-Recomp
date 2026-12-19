#pragma once

#include "app/app_settings.hpp"
#include "app/game_state_router.hpp"
#include "app/input_controls.hpp"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp::app {

// Thin UI-agnostic input prompt hint formatter for M5 HUD/menu overlays.
// Reads the live ActionBindingTable so rebound keyboard, mouse, and gamepad
// bindings are reflected immediately without exposing table internals.

enum class PromptDeviceFamily : std::uint8_t {
    KeyboardMouse = 0,
    Gamepad = 1,
    Auto = 2,
};

struct ActionPromptHint {
    AppAction action = AppAction::Confirm;
    std::string label;
    std::string keyboardLabel;
    std::string gamepadLabel;
    std::string preferredLabel;
};

inline std::string keyLabelForPrompt(AppKey key) {
    switch (key) {
        case AppKey::None: return {};
        case AppKey::LeftShift: return "Shift";
        case AppKey::LeftCtrl: return "Ctrl";
        case AppKey::Digit1: return "1";
        case AppKey::Digit2: return "2";
        case AppKey::Digit3: return "3";
        case AppKey::Digit4: return "4";
        case AppKey::Digit5: return "5";
        case AppKey::Digit6: return "6";
        case AppKey::Escape: return "Esc";
        case AppKey::BracketLeft: return "[";
        case AppKey::BracketRight: return "]";
        default: return appKeyName(key);
    }
}

inline std::string mouseLabelForPrompt(AppMouseBtn btn) {
    switch (btn) {
        case AppMouseBtn::None: return {};
        case AppMouseBtn::Left: return "LMB";
        case AppMouseBtn::Right: return "RMB";
        case AppMouseBtn::Middle: return "MMB";
        case AppMouseBtn::WheelUp: return "MWheel+";
        case AppMouseBtn::WheelDown: return "MWheel-";
    }
    return {};
}

inline std::string padLabelForPrompt(AppPadBtn btn) {
    switch (btn) {
        case AppPadBtn::None: return {};
        case AppPadBtn::South: return "A";
        case AppPadBtn::East: return "B";
        case AppPadBtn::West: return "X";
        case AppPadBtn::North: return "Y";
        default: return appPadBtnName(btn);
    }
}

inline std::string formatKeyboardMouseBinding(const ActionBinding& binding) {
    if (binding.primaryKey != AppKey::None) {
        return keyLabelForPrompt(binding.primaryKey);
    }
    if (binding.secondaryKey != AppKey::None) {
        return keyLabelForPrompt(binding.secondaryKey);
    }
    if (binding.mouse != AppMouseBtn::None) {
        return mouseLabelForPrompt(binding.mouse);
    }
    return {};
}

inline std::string formatGamepadBinding(const ActionBinding& binding) {
    if (binding.pad != AppPadBtn::None) {
        return padLabelForPrompt(binding.pad);
    }
    return {};
}

inline std::string defaultPromptActionLabel(AppAction action) {
    switch (action) {
        case AppAction::MoveForward: return "Forward";
        case AppAction::MoveBackward: return "Back";
        case AppAction::MoveLeft: return "Left";
        case AppAction::MoveRight: return "Right";
        case AppAction::Crouch: return "Crouch";
        case AppAction::Sprint: return "Sprint";
        case AppAction::PrimaryFire: return "Fire";
        case AppAction::SecondaryAim: return "Aim";
        case AppAction::Reload: return "Reload";
        case AppAction::Slot1: return "Slot 1";
        case AppAction::Slot2: return "Slot 2";
        case AppAction::Slot3: return "Slot 3";
        case AppAction::Slot4: return "Slot 4";
        case AppAction::Slot5: return "Slot 5";
        case AppAction::Slot6: return "Slot 6";
        case AppAction::NextWeapon: return "Next Weapon";
        case AppAction::PrevWeapon: return "Prev Weapon";
        case AppAction::ToggleEquipment: return "Equipment";
        case AppAction::ToggleRadar: return "Radar";
        case AppAction::ToggleMissionInfo: return "Mission";
        case AppAction::Pause: return "Pause";
        case AppAction::Confirm: return "Confirm";
        case AppAction::Cancel: return "Cancel";
        case AppAction::Count: break;
    }
    return appActionName(action);
}

inline bool isBlankAscii(std::string_view s) noexcept {
    for (const char ch : s) {
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '\v' && ch != '\f') {
            return false;
        }
    }
    return true;
}

inline std::string_view trimPromptAscii(std::string_view s) noexcept {
    std::size_t begin = 0;
    while (begin < s.size()) {
        const char ch = s[begin];
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '\v' && ch != '\f') {
            break;
        }
        ++begin;
    }
    std::size_t end = s.size();
    while (end > begin) {
        const char ch = s[end - 1];
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '\v' && ch != '\f') {
            break;
        }
        --end;
    }
    return s.substr(begin, end - begin);
}

inline ActionPromptHint buildActionPromptHint(
    const ActionBindingTable& bindings,
    AppAction action,
    std::string_view labelOverride = {},
    PromptDeviceFamily family = PromptDeviceFamily::KeyboardMouse) {
    const ActionBinding& binding = bindings.get(action);
    const std::string_view trimmedOverride = trimPromptAscii(labelOverride);
    ActionPromptHint hint{};
    hint.action = action;
    hint.label = trimmedOverride.empty()
        ? defaultPromptActionLabel(action)
        : std::string(trimmedOverride);
    hint.keyboardLabel = formatKeyboardMouseBinding(binding);
    hint.gamepadLabel = formatGamepadBinding(binding);

    if (family == PromptDeviceFamily::Gamepad) {
        hint.preferredLabel = !hint.gamepadLabel.empty()
            ? hint.gamepadLabel
            : hint.keyboardLabel;
    } else if (family == PromptDeviceFamily::Auto) {
        hint.preferredLabel = !hint.keyboardLabel.empty()
            ? hint.keyboardLabel
            : hint.gamepadLabel;
    } else {
        hint.preferredLabel = hint.keyboardLabel;
    }
    if (hint.preferredLabel.empty()) {
        hint.preferredLabel = "Unbound";
    }
    return hint;
}

inline std::vector<ActionPromptHint> buildStatePromptHints(
    const ActionBindingTable& bindings,
    AppState state,
    PromptDeviceFamily family = PromptDeviceFamily::KeyboardMouse) {
    std::vector<ActionPromptHint> hints;
    switch (state) {
        case AppState::MainMenu:
            hints.push_back(buildActionPromptHint(bindings, AppAction::MoveForward, "Up", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::MoveBackward, "Down", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::Confirm, "Select", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::Cancel, "Back", family));
            break;
        case AppState::ContractBriefing:
            hints.push_back(buildActionPromptHint(bindings, AppAction::Confirm, "Start Hunt", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::Cancel, "Back", family));
            break;
        case AppState::Loading:
            break;
        case AppState::LiveHunt:
            hints.push_back(buildActionPromptHint(bindings, AppAction::PrimaryFire, "Fire", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::SecondaryAim, "Aim", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::Reload, "Reload", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::Crouch, "Crouch", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::Sprint, "Sprint", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::ToggleRadar, "Radar", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::Pause, "Pause", family));
            break;
        case AppState::PauseMenu:
            hints.push_back(buildActionPromptHint(bindings, AppAction::Confirm, "Select", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::Cancel, "Resume", family));
            break;
        case AppState::TrophySummary:
            hints.push_back(buildActionPromptHint(bindings, AppAction::Confirm, "Continue", family));
            hints.push_back(buildActionPromptHint(bindings, AppAction::Cancel, "Main Menu", family));
            break;
        case AppState::Exiting:
            break;
    }
    return hints;
}

inline bool pauseAndCancelShareBindingForDevice(
    const ActionBindingTable& bindings,
    PromptDeviceFamily family = PromptDeviceFamily::KeyboardMouse) noexcept {
    const ActionBinding& p = bindings.get(AppAction::Pause);
    const ActionBinding& c = bindings.get(AppAction::Cancel);
    const auto shareKb = [&]() noexcept {
        if (p.primaryKey != AppKey::None &&
            (p.primaryKey == c.primaryKey || p.primaryKey == c.secondaryKey)) {
            return true;
        }
        if (p.secondaryKey != AppKey::None &&
            (p.secondaryKey == c.primaryKey || p.secondaryKey == c.secondaryKey)) {
            return true;
        }
        if (p.mouse != AppMouseBtn::None && p.mouse == c.mouse) {
            return true;
        }
        return false;
    };
    const auto sharePad = [&]() noexcept {
        return p.pad != AppPadBtn::None && p.pad == c.pad;
    };

    if (family == PromptDeviceFamily::KeyboardMouse) {
        return shareKb();
    }
    if (family == PromptDeviceFamily::Gamepad) {
        return sharePad();
    }
    // Auto: compare the device source that will actually be displayed.
    const bool pHasKb = (p.primaryKey != AppKey::None || p.secondaryKey != AppKey::None ||
                         p.mouse != AppMouseBtn::None);
    const bool cHasKb = (c.primaryKey != AppKey::None || c.secondaryKey != AppKey::None ||
                         c.mouse != AppMouseBtn::None);
    if (pHasKb && cHasKb) {
        return shareKb();
    }
    if (!pHasKb && !cHasKb) {
        return sharePad();
    }
    return false;
}

inline std::vector<ActionPromptHint> buildPauseSettingsPromptHints(
    const ActionBindingTable& bindings,
    bool pauseAndCancelShareBinding,
    PromptDeviceFamily family = PromptDeviceFamily::KeyboardMouse) {
    std::vector<ActionPromptHint> hints;
    hints.push_back(buildActionPromptHint(bindings, AppAction::Cancel, "Close", family));
    if (!pauseAndCancelShareBinding) {
        hints.push_back(buildActionPromptHint(bindings, AppAction::Pause, "Pause (Suppressed)", family));
    }
    return hints;
}

inline std::vector<ActionPromptHint> buildWeaponSlotPromptHints(
    const ActionBindingTable& bindings,
    PromptDeviceFamily family = PromptDeviceFamily::KeyboardMouse) {
    std::vector<ActionPromptHint> hints;
    hints.reserve(6);
    hints.push_back(buildActionPromptHint(bindings, AppAction::Slot1, "1", family));
    hints.push_back(buildActionPromptHint(bindings, AppAction::Slot2, "2", family));
    hints.push_back(buildActionPromptHint(bindings, AppAction::Slot3, "3", family));
    hints.push_back(buildActionPromptHint(bindings, AppAction::Slot4, "4", family));
    hints.push_back(buildActionPromptHint(bindings, AppAction::Slot5, "5", family));
    hints.push_back(buildActionPromptHint(bindings, AppAction::Slot6, "6", family));
    return hints;
}

inline std::string formatPromptBarText(const std::vector<ActionPromptHint>& hints,
                                       std::string_view separator = "  |  ") {
    std::string out;
    std::vector<std::pair<std::string_view, std::string_view>> emitted;
    emitted.reserve(hints.size());
    for (std::size_t i = 0; i < hints.size(); ++i) {
        const ActionPromptHint& hint = hints[i];
        const std::string_view pref = trimPromptAscii(hint.preferredLabel);
        const std::string_view label = trimPromptAscii(hint.label);
        if (pref.empty() && label.empty()) {
            continue;
        }
        bool duplicate = false;
        for (const auto& prev : emitted) {
            if (prev.first == pref && prev.second == label) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        if (!emitted.empty()) {
            out += separator;
        }
        emitted.emplace_back(pref, label);
        if (!pref.empty()) {
            out += '[';
            out += pref;
            out += ']';
            if (!label.empty()) {
                out.push_back(' ');
                out += label;
            }
        } else {
            out += label;
        }
    }
    return out;
}

inline std::string formatWeaponSlotPromptBar(const std::vector<ActionPromptHint>& hints,
                                             std::string_view separator = "  ") {
    return formatPromptBarText(hints, separator);
}

} // namespace pp::app
