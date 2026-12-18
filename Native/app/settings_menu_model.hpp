#pragma once

#include "app/app_settings.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pp::app {

// UI-agnostic settings screen model exposing:
//   - Display settings (mode, width, height, refreshHz, vsync, cl_fov)
//   - Sensitivity & toggle settings (mouse yaw/pitch, scope multiplier,
//     invert-Y, stick deadzones, toggleCrouch, toggleSprint, game_autoreload)
//   - Rebindable action rows (all kAppActionCount actions)
//
// Provides working-copy editing with apply / revert / resetDefaults semantics
// and dirty detection against the committed AppSettings snapshot.

struct SettingsActionRow {
    AppAction action = AppAction::MoveForward;
    std::string label;
    ActionBinding binding{};
};

enum class SettingsRebindSlot : std::uint8_t {
    PrimaryKey = 0,
    SecondaryKey = 1,
    Mouse = 2,
    Pad = 3,
};

struct RebindConflict {
    AppAction action = AppAction::MoveForward;
    SettingsRebindSlot slot = SettingsRebindSlot::PrimaryKey;
    std::string label;
};

struct RebindResult {
    bool ok = false;
    std::vector<RebindConflict> conflicts;

    bool hadConflict() const noexcept { return !conflicts.empty(); }
};

inline bool settingsApproxEq(float a, float b, float eps = 1e-5f) noexcept {
    return std::fabs(a - b) <= eps;
}

inline bool displayConfigEquals(const DisplayConfig& a, const DisplayConfig& b) noexcept {
    return a.width == b.width &&
           a.height == b.height &&
           a.refreshHz == b.refreshHz &&
           a.mode == b.mode &&
           a.vsync == b.vsync &&
           settingsApproxEq(a.verticalFovDegrees, b.verticalFovDegrees) &&
           settingsApproxEq(a.nearClip, b.nearClip) &&
           settingsApproxEq(a.farClip, b.farClip) &&
           settingsApproxEq(a.aspectOverride, b.aspectOverride);
}

inline bool sensitivitySettingsEquals(const SensitivitySettings& a,
                                      const SensitivitySettings& b) noexcept {
    return settingsApproxEq(a.mouseYawDegPerCount, b.mouseYawDegPerCount) &&
           settingsApproxEq(a.mousePitchDegPerCount, b.mousePitchDegPerCount) &&
           a.invertMouseY == b.invertMouseY &&
           a.invertStickY == b.invertStickY &&
           settingsApproxEq(a.stickYawDegPerSec, b.stickYawDegPerSec) &&
           settingsApproxEq(a.stickPitchDegPerSec, b.stickPitchDegPerSec) &&
           settingsApproxEq(a.moveDeadzone, b.moveDeadzone) &&
           settingsApproxEq(a.lookDeadzone, b.lookDeadzone) &&
           settingsApproxEq(a.scopeZoomSensMultiplier, b.scopeZoomSensMultiplier) &&
           a.toggleCrouch == b.toggleCrouch &&
           a.toggleSprint == b.toggleSprint &&
           a.autoReload == b.autoReload;
}

inline bool actionBindingEquals(const ActionBinding& a, const ActionBinding& b) noexcept {
    return a.action == b.action &&
           a.primaryKey == b.primaryKey &&
           a.secondaryKey == b.secondaryKey &&
           a.mouse == b.mouse &&
           a.pad == b.pad;
}

inline bool appSettingsEquals(const AppSettings& a, const AppSettings& b) noexcept {
    if (!displayConfigEquals(a.display, b.display)) {
        return false;
    }
    if (!sensitivitySettingsEquals(a.sensitivity, b.sensitivity)) {
        return false;
    }
    for (std::size_t i = 0; i < kAppActionCount; ++i) {
        if (!actionBindingEquals(a.bindings[i], b.bindings[i])) {
            return false;
        }
    }
    return true;
}

class SettingsMenuModel {
public:
    SettingsMenuModel() = default;

    explicit SettingsMenuModel(const AppShell& shell) {
        syncFromShell(shell);
    }

    explicit SettingsMenuModel(const AppSettings& initial) {
        resetFromSettings(initial);
    }

    void syncFromShell(const AppShell& shell) noexcept {
        resetFromSettings(captureSettings(shell));
    }

    void resetFromSettings(const AppSettings& settings) noexcept {
        const AppSettings clean = sanitizeAppSettings(settings);
        committed_ = clean;
        working_ = clean;
    }

    const AppSettings& committed() const noexcept { return committed_; }
    const AppSettings& working() const noexcept { return working_; }

    bool isDirty() const noexcept {
        return !appSettingsEquals(working_, committed_);
    }

    // --- Display setters ---
    void setDisplayMode(DisplayMode mode) noexcept {
        working_.display.mode = mode;
    }

    void cycleDisplayMode(int dir = 1) noexcept {
        const int count = 3;
        const int cur = static_cast<int>(working_.display.mode);
        const int next = ((cur + dir) % count + count) % count;
        working_.display.mode = static_cast<DisplayMode>(next);
    }

    void setResolution(int width, int height) noexcept {
        working_.display.width = width;
        working_.display.height = height;
        working_.display = sanitizeDisplayConfig(working_.display);
    }

    void setRefreshHz(int refreshHz) noexcept {
        working_.display.refreshHz = refreshHz;
        working_.display = sanitizeDisplayConfig(working_.display);
    }

    void setVsync(bool enabled) noexcept {
        working_.display.vsync = enabled;
    }

    void toggleVsync() noexcept {
        working_.display.vsync = !working_.display.vsync;
    }

    void setVerticalFovDegrees(float fovDegrees) noexcept {
        working_.display.verticalFovDegrees = fovDegrees;
        working_.display = sanitizeDisplayConfig(working_.display);
    }

    // --- Sensitivity & toggle setters ---
    void setMouseSensitivity(float yawDegPerCount, float pitchDegPerCount) noexcept {
        working_.sensitivity.mouseYawDegPerCount = yawDegPerCount;
        working_.sensitivity.mousePitchDegPerCount = pitchDegPerCount;
        working_.sensitivity = sanitizeSensitivity(working_.sensitivity);
    }

    void setScopeZoomSensitivityMultiplier(float mult) noexcept {
        working_.sensitivity.scopeZoomSensMultiplier = mult;
        working_.sensitivity = sanitizeSensitivity(working_.sensitivity);
    }

    void setInvertMouseY(bool invert) noexcept {
        working_.sensitivity.invertMouseY = invert;
    }

    void setInvertStickY(bool invert) noexcept {
        working_.sensitivity.invertStickY = invert;
    }

    void setDeadzones(float moveDeadzone, float lookDeadzone) noexcept {
        working_.sensitivity.moveDeadzone = moveDeadzone;
        working_.sensitivity.lookDeadzone = lookDeadzone;
        working_.sensitivity = sanitizeSensitivity(working_.sensitivity);
    }

    void setToggleCrouch(bool toggle) noexcept {
        working_.sensitivity.toggleCrouch = toggle;
    }

    void setToggleSprint(bool toggle) noexcept {
        working_.sensitivity.toggleSprint = toggle;
    }

    void setAutoReload(bool autoReload) noexcept {
        working_.sensitivity.autoReload = autoReload;
    }

    // --- Rebindable action rows ---
    std::vector<SettingsActionRow> actionRows() const {
        std::vector<SettingsActionRow> rows;
        rows.reserve(kAppActionCount);
        for (std::size_t i = 0; i < kAppActionCount; ++i) {
            const auto action = static_cast<AppAction>(i);
            SettingsActionRow row{};
            row.action = action;
            row.label = appActionName(action);
            row.binding = working_.bindings[i];
            rows.push_back(std::move(row));
        }
        return rows;
    }

    RebindResult rebindKeyWithReport(AppAction action, AppKey key, bool secondary = false) {
        RebindResult result{};
        const auto idx = static_cast<std::size_t>(action);
        if (idx >= kAppActionCount) {
            return result;
        }
        if (key != AppKey::None) {
            for (const auto& entry : working_.bindings) {
                if (entry.action == action) {
                    continue;
                }
                if (entry.primaryKey == key) {
                    result.conflicts.push_back(RebindConflict{
                        entry.action,
                        SettingsRebindSlot::PrimaryKey,
                        appActionName(entry.action),
                    });
                }
                if (entry.secondaryKey == key) {
                    result.conflicts.push_back(RebindConflict{
                        entry.action,
                        SettingsRebindSlot::SecondaryKey,
                        appActionName(entry.action),
                    });
                }
            }
        }
        ActionBindingTable temp;
        temp.setAll(working_.bindings);
        temp.bindKey(action, key, secondary);
        working_.bindings = temp.all();
        result.ok = true;
        return result;
    }

    RebindResult rebindMouseWithReport(AppAction action, AppMouseBtn button) {
        RebindResult result{};
        const auto idx = static_cast<std::size_t>(action);
        if (idx >= kAppActionCount) {
            return result;
        }
        if (button != AppMouseBtn::None) {
            for (const auto& entry : working_.bindings) {
                if (entry.action != action && entry.mouse == button) {
                    result.conflicts.push_back(RebindConflict{
                        entry.action,
                        SettingsRebindSlot::Mouse,
                        appActionName(entry.action),
                    });
                }
            }
        }
        ActionBindingTable temp;
        temp.setAll(working_.bindings);
        temp.bindMouse(action, button);
        working_.bindings = temp.all();
        result.ok = true;
        return result;
    }

    RebindResult rebindPadWithReport(AppAction action, AppPadBtn button) {
        RebindResult result{};
        const auto idx = static_cast<std::size_t>(action);
        if (idx >= kAppActionCount) {
            return result;
        }
        if (button != AppPadBtn::None) {
            for (const auto& entry : working_.bindings) {
                if (entry.action != action && entry.pad == button) {
                    result.conflicts.push_back(RebindConflict{
                        entry.action,
                        SettingsRebindSlot::Pad,
                        appActionName(entry.action),
                    });
                }
            }
        }
        ActionBindingTable temp;
        temp.setAll(working_.bindings);
        temp.bindPad(action, button);
        working_.bindings = temp.all();
        result.ok = true;
        return result;
    }

    bool rebindKey(AppAction action, AppKey key, bool secondary = false) noexcept {
        const auto idx = static_cast<std::size_t>(action);
        if (idx >= kAppActionCount) {
            return false;
        }
        ActionBindingTable temp;
        temp.setAll(working_.bindings);
        temp.bindKey(action, key, secondary);
        working_.bindings = temp.all();
        return true;
    }

    bool rebindMouse(AppAction action, AppMouseBtn button) noexcept {
        const auto idx = static_cast<std::size_t>(action);
        if (idx >= kAppActionCount) {
            return false;
        }
        ActionBindingTable temp;
        temp.setAll(working_.bindings);
        temp.bindMouse(action, button);
        working_.bindings = temp.all();
        return true;
    }

    bool rebindPad(AppAction action, AppPadBtn button) noexcept {
        const auto idx = static_cast<std::size_t>(action);
        if (idx >= kAppActionCount) {
            return false;
        }
        ActionBindingTable temp;
        temp.setAll(working_.bindings);
        temp.bindPad(action, button);
        working_.bindings = temp.all();
        return true;
    }

    // Commits working copy into the live AppShell and updates committed snapshot.
    // Returns true if there were pending changes applied.
    bool apply(AppShell& shell) noexcept {
        working_ = sanitizeAppSettings(working_);
        const bool changed = isDirty();
        applySettings(shell, working_);
        committed_ = working_;
        return changed;
    }

    // Discards unsaved working-copy edits and restores committed snapshot.
    void revert() noexcept {
        working_ = committed_;
    }

    // Resets working copy to factory defaults without modifying committed_ until apply().
    void resetWorkingToDefaults() noexcept {
        working_ = sanitizeAppSettings(AppSettings{});
    }

private:
    AppSettings committed_{};
    AppSettings working_{};
};

} // namespace pp::app
