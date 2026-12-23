#pragma once

#include "app/settings_menu_model.hpp"

#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>

namespace pp::app {

// Portable, UI-agnostic display & input presets for M5 settings screens.
// Presets apply through SettingsMenuModel's working-copy setters so dirty
// detection, collectSettingsDiff(), revert(), and apply() all stay coherent.
//
// PLACEHOLDER: pending original binary parity (all preset numeric values are
// clean-room defaults tuned for modern displays/controllers).

enum class ShellSettingsPreset : std::uint8_t {
    Default = 0,
    HighRefreshCompetitive = 1,
    ControllerCouch = 2,
};

inline const char* shellSettingsPresetName(ShellSettingsPreset preset) noexcept {
    switch (preset) {
        case ShellSettingsPreset::Default: return "default";
        case ShellSettingsPreset::HighRefreshCompetitive: return "high_refresh_competitive";
        case ShellSettingsPreset::ControllerCouch: return "controller_couch";
    }
    return "default";
}

inline const char* shellSettingsPresetDescription(ShellSettingsPreset preset) noexcept {
    switch (preset) {
        case ShellSettingsPreset::Default:
            return "Balanced factory defaults for display, sensitivity, and toggles.";
        case ShellSettingsPreset::HighRefreshCompetitive:
            return "240 Hz borderless fullscreen, VSync off, wide FOV, hold crouch/sprint, manual reload.";
        case ShellSettingsPreset::ControllerCouch:
            return "60 Hz VSync borderless fullscreen, moderate FOV, larger stick deadzones, toggle crouch/sprint, auto-reload.";
    }
    return "";
}

inline bool parseShellSettingsPreset(std::string_view name, ShellSettingsPreset& out) noexcept {
    std::size_t start = 0;
    while (start < name.size() && std::isspace(static_cast<unsigned char>(name[start]))) {
        ++start;
    }
    std::size_t end = name.size();
    while (end > start && std::isspace(static_cast<unsigned char>(name[end - 1]))) {
        --end;
    }
    std::string lower;
    lower.reserve(end - start);
    for (std::size_t i = start; i < end; ++i) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(name[i]))));
    }
    if (lower == "default" || lower == "factory") {
        out = ShellSettingsPreset::Default;
        return true;
    }
    if (lower == "high_refresh_competitive" || lower == "high-refresh-competitive" ||
        lower == "high_refresh" || lower == "high-refresh" || lower == "competitive") {
        out = ShellSettingsPreset::HighRefreshCompetitive;
        return true;
    }
    if (lower == "controller_couch" || lower == "controller-couch" ||
        lower == "controller" || lower == "couch") {
        out = ShellSettingsPreset::ControllerCouch;
        return true;
    }
    return false;
}

inline AppSettings buildShellSettingsPreset(ShellSettingsPreset preset,
                                            const AppSettings& base = AppSettings{}) noexcept {
    AppSettings out = sanitizeAppSettings(base);
    switch (preset) {
        case ShellSettingsPreset::Default: {
            // Preserve factory defaults for display/sensitivity/bindings.
            out = sanitizeAppSettings(AppSettings{});
            break;
        }
        case ShellSettingsPreset::HighRefreshCompetitive: {
            // PLACEHOLDER: pending original binary parity
            out.display.mode = DisplayMode::BorderlessFullscreen;
            out.display.refreshHz = 240;
            out.display.vsync = false;
            out.display.verticalFovDegrees = 90.0f;

            out.sensitivity.mouseYawDegPerCount = 0.018f;
            out.sensitivity.mousePitchDegPerCount = 0.018f;
            out.sensitivity.scopeZoomSensMultiplier = 0.55f;
            out.sensitivity.toggleCrouch = false;
            out.sensitivity.toggleSprint = false;
            out.sensitivity.autoReload = false;
            break;
        }
        case ShellSettingsPreset::ControllerCouch: {
            // PLACEHOLDER: pending original binary parity
            out.display.mode = DisplayMode::BorderlessFullscreen;
            out.display.refreshHz = 60;
            out.display.vsync = true;
            out.display.verticalFovDegrees = 68.0f;

            out.sensitivity.moveDeadzone = 0.16f;
            out.sensitivity.lookDeadzone = 0.14f;
            out.sensitivity.scopeZoomSensMultiplier = 0.65f;
            out.sensitivity.toggleCrouch = true;
            out.sensitivity.toggleSprint = true;
            out.sensitivity.autoReload = true;
            break;
        }
    }
    return sanitizeAppSettings(out);
}

// Applies a preset to the working copy of a SettingsMenuModel without modifying
// committed_ or the live AppShell until model.apply(shell) is called.
inline void applySettingsPreset(SettingsMenuModel& model, ShellSettingsPreset preset) noexcept {
    if (preset == ShellSettingsPreset::Default) {
        model.resetWorkingToDefaults();
        return;
    }

    const AppSettings target = buildShellSettingsPreset(preset, model.working());
    model.setDisplayMode(target.display.mode);
    model.setResolution(target.display.width, target.display.height);
    model.setRefreshHz(target.display.refreshHz);
    model.setVsync(target.display.vsync);
    model.setVerticalFovDegrees(target.display.verticalFovDegrees);

    model.setMouseSensitivity(target.sensitivity.mouseYawDegPerCount,
                              target.sensitivity.mousePitchDegPerCount);
    model.setStickSensitivity(target.sensitivity.stickYawDegPerSec,
                              target.sensitivity.stickPitchDegPerSec);
    model.setScopeZoomSensitivityMultiplier(target.sensitivity.scopeZoomSensMultiplier);
    model.setDeadzones(target.sensitivity.moveDeadzone, target.sensitivity.lookDeadzone);
    model.setToggleCrouch(target.sensitivity.toggleCrouch);
    model.setToggleSprint(target.sensitivity.toggleSprint);
    model.setAutoReload(target.sensitivity.autoReload);
}

} // namespace pp::app
