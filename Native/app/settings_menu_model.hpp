#pragma once

#include "app/app_settings.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <sstream>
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
    if (!std::isfinite(a) || !std::isfinite(b)) {
        return (std::isnan(a) && std::isnan(b)) || (a == b);
    }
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
        const int step = dir % count;
        const int next = (cur + step + count) % count;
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

    void setAspectOverride(float aspectOverride) noexcept {
        working_.display.aspectOverride = aspectOverride;
        working_.display = sanitizeDisplayConfig(working_.display);
    }

    void setClipPlanes(float nearClip, float farClip) noexcept {
        working_.display.nearClip = nearClip;
        working_.display.farClip = farClip;
        working_.display = sanitizeDisplayConfig(working_.display);
    }

    // --- Sensitivity & toggle setters ---
    void setMouseSensitivity(float yawDegPerCount, float pitchDegPerCount) noexcept {
        working_.sensitivity.mouseYawDegPerCount = yawDegPerCount;
        working_.sensitivity.mousePitchDegPerCount = pitchDegPerCount;
        working_.sensitivity = sanitizeSensitivity(working_.sensitivity);
    }

    void setStickSensitivity(float yawDegPerSec, float pitchDegPerSec) noexcept {
        working_.sensitivity.stickYawDegPerSec = yawDegPerSec;
        working_.sensitivity.stickPitchDegPerSec = pitchDegPerSec;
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

    // Compact single-line summary of unsaved edits for status bars / dialogs.
    std::string diffSummaryLine(std::size_t maxEntries = 3) const;

private:
    AppSettings committed_{};
    AppSettings working_{};
};

struct SettingsDiffEntry {
    std::string key;
    std::string fromValue;
    std::string toValue;
};

namespace settings_diff_detail {

inline std::string fmtBool(bool v) {
    return v ? "true" : "false";
}

inline std::string fmtFloat(float v) {
    if (!std::isfinite(v)) {
        if (std::isnan(v)) {
            return "nan";
        }
        return v < 0.0f ? "-inf" : "inf";
    }
    if (v == 0.0f) {
        v = 0.0f;
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4) << v;
    std::string s = oss.str();
    while (s.size() > 1 && s.back() == '0' && s[s.size() - 2] != '.') {
        s.pop_back();
    }
    return s;
}

inline std::string fmtBinding(const ActionBinding& b) {
    std::string out = appKeyName(b.primaryKey);
    out.push_back(',');
    out += appKeyName(b.secondaryKey);
    out.push_back(',');
    out += appMouseBtnName(b.mouse);
    out.push_back(',');
    out += appPadBtnName(b.pad);
    return out;
}

} // namespace settings_diff_detail

// Collects only changed display, sensitivity, and binding entries between
// committed() and working() so confirmation dialogs can preview unsaved edits.
inline std::vector<SettingsDiffEntry> collectSettingsDiff(const SettingsMenuModel& model) {
    std::vector<SettingsDiffEntry> out;
    const AppSettings& c = model.committed();
    const AppSettings& w = model.working();

    auto push = [&](std::string key, std::string fromVal, std::string toVal) {
        out.push_back(SettingsDiffEntry{std::move(key), std::move(fromVal), std::move(toVal)});
    };

    // Display
    if (c.display.mode != w.display.mode) {
        push("display.mode", displayModeName(c.display.mode), displayModeName(w.display.mode));
    }
    if (c.display.width != w.display.width) {
        push("display.width", std::to_string(c.display.width), std::to_string(w.display.width));
    }
    if (c.display.height != w.display.height) {
        push("display.height", std::to_string(c.display.height), std::to_string(w.display.height));
    }
    if (c.display.refreshHz != w.display.refreshHz) {
        push("display.refresh_hz", std::to_string(c.display.refreshHz), std::to_string(w.display.refreshHz));
    }
    if (c.display.vsync != w.display.vsync) {
        push("display.vsync", settings_diff_detail::fmtBool(c.display.vsync), settings_diff_detail::fmtBool(w.display.vsync));
    }
    if (!settingsApproxEq(c.display.verticalFovDegrees, w.display.verticalFovDegrees)) {
        push("display.cl_fov", settings_diff_detail::fmtFloat(c.display.verticalFovDegrees), settings_diff_detail::fmtFloat(w.display.verticalFovDegrees));
    }
    if (!settingsApproxEq(c.display.aspectOverride, w.display.aspectOverride)) {
        push("display.aspect_override", settings_diff_detail::fmtFloat(c.display.aspectOverride), settings_diff_detail::fmtFloat(w.display.aspectOverride));
    }
    if (!settingsApproxEq(c.display.nearClip, w.display.nearClip)) {
        push("display.near_clip", settings_diff_detail::fmtFloat(c.display.nearClip), settings_diff_detail::fmtFloat(w.display.nearClip));
    }
    if (!settingsApproxEq(c.display.farClip, w.display.farClip)) {
        push("display.far_clip", settings_diff_detail::fmtFloat(c.display.farClip), settings_diff_detail::fmtFloat(w.display.farClip));
    }

    // Sensitivity & toggles
    if (!settingsApproxEq(c.sensitivity.mouseYawDegPerCount, w.sensitivity.mouseYawDegPerCount)) {
        push("input.mouse_yaw", settings_diff_detail::fmtFloat(c.sensitivity.mouseYawDegPerCount), settings_diff_detail::fmtFloat(w.sensitivity.mouseYawDegPerCount));
    }
    if (!settingsApproxEq(c.sensitivity.mousePitchDegPerCount, w.sensitivity.mousePitchDegPerCount)) {
        push("input.mouse_pitch", settings_diff_detail::fmtFloat(c.sensitivity.mousePitchDegPerCount), settings_diff_detail::fmtFloat(w.sensitivity.mousePitchDegPerCount));
    }
    if (!settingsApproxEq(c.sensitivity.stickYawDegPerSec, w.sensitivity.stickYawDegPerSec)) {
        push("input.stick_yaw", settings_diff_detail::fmtFloat(c.sensitivity.stickYawDegPerSec), settings_diff_detail::fmtFloat(w.sensitivity.stickYawDegPerSec));
    }
    if (!settingsApproxEq(c.sensitivity.stickPitchDegPerSec, w.sensitivity.stickPitchDegPerSec)) {
        push("input.stick_pitch", settings_diff_detail::fmtFloat(c.sensitivity.stickPitchDegPerSec), settings_diff_detail::fmtFloat(w.sensitivity.stickPitchDegPerSec));
    }
    if (!settingsApproxEq(c.sensitivity.scopeZoomSensMultiplier, w.sensitivity.scopeZoomSensMultiplier)) {
        push("input.scope_sens_mult", settings_diff_detail::fmtFloat(c.sensitivity.scopeZoomSensMultiplier), settings_diff_detail::fmtFloat(w.sensitivity.scopeZoomSensMultiplier));
    }
    if (c.sensitivity.invertMouseY != w.sensitivity.invertMouseY) {
        push("input.invert_mouse_y", settings_diff_detail::fmtBool(c.sensitivity.invertMouseY), settings_diff_detail::fmtBool(w.sensitivity.invertMouseY));
    }
    if (c.sensitivity.invertStickY != w.sensitivity.invertStickY) {
        push("input.invert_stick_y", settings_diff_detail::fmtBool(c.sensitivity.invertStickY), settings_diff_detail::fmtBool(w.sensitivity.invertStickY));
    }
    if (!settingsApproxEq(c.sensitivity.moveDeadzone, w.sensitivity.moveDeadzone)) {
        push("input.move_deadzone", settings_diff_detail::fmtFloat(c.sensitivity.moveDeadzone), settings_diff_detail::fmtFloat(w.sensitivity.moveDeadzone));
    }
    if (!settingsApproxEq(c.sensitivity.lookDeadzone, w.sensitivity.lookDeadzone)) {
        push("input.look_deadzone", settings_diff_detail::fmtFloat(c.sensitivity.lookDeadzone), settings_diff_detail::fmtFloat(w.sensitivity.lookDeadzone));
    }
    if (c.sensitivity.toggleCrouch != w.sensitivity.toggleCrouch) {
        push("input.toggle_crouch", settings_diff_detail::fmtBool(c.sensitivity.toggleCrouch), settings_diff_detail::fmtBool(w.sensitivity.toggleCrouch));
    }
    if (c.sensitivity.toggleSprint != w.sensitivity.toggleSprint) {
        push("input.toggle_sprint", settings_diff_detail::fmtBool(c.sensitivity.toggleSprint), settings_diff_detail::fmtBool(w.sensitivity.toggleSprint));
    }
    if (c.sensitivity.autoReload != w.sensitivity.autoReload) {
        push("input.game_autoreload", settings_diff_detail::fmtBool(c.sensitivity.autoReload), settings_diff_detail::fmtBool(w.sensitivity.autoReload));
    }

    // Bindings
    for (std::size_t i = 0; i < kAppActionCount; ++i) {
        if (!actionBindingEquals(c.bindings[i], w.bindings[i])) {
            push(std::string("bind.") + appActionName(static_cast<AppAction>(i)),
                 settings_diff_detail::fmtBinding(c.bindings[i]),
                 settings_diff_detail::fmtBinding(w.bindings[i]));
        }
    }

    return out;
}

inline std::string formatSettingsDiff(const SettingsMenuModel& model) {
    const auto entries = collectSettingsDiff(model);
    if (entries.empty()) {
        return {};
    }
    std::string out;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i != 0) {
            out.push_back('\n');
        }
        out += entries[i].key;
        out += ": ";
        out += entries[i].fromValue;
        out += " -> ";
        out += entries[i].toValue;
    }
    return out;
}

// Compact single-line formatter for confirmation dialogs and pause-menu status bars.
inline std::string formatSettingsDiffCompact(const SettingsMenuModel& model,
                                             std::size_t maxEntries = 3) {
    const auto entries = collectSettingsDiff(model);
    if (entries.empty()) {
        return {};
    }
    if (maxEntries == 0) {
        return std::to_string(entries.size()) +
               (entries.size() == 1 ? " change" : " changes");
    }
    const std::size_t shown = entries.size() < maxEntries ? entries.size() : maxEntries;
    std::string out;
    for (std::size_t i = 0; i < shown; ++i) {
        if (i != 0) {
            out += ", ";
        }
        out += entries[i].key;
        out.push_back(':');
        out += entries[i].fromValue;
        out += "->";
        out += entries[i].toValue;
    }
    if (entries.size() > shown) {
        out += " (+";
        out += std::to_string(entries.size() - shown);
        out += " more)";
    }
    return out;
}

inline std::string SettingsMenuModel::diffSummaryLine(std::size_t maxEntries) const {
    return formatSettingsDiffCompact(*this, maxEntries);
}

} // namespace pp::app
