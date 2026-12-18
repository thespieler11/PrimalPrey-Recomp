#pragma once

#include "app/app_settings.hpp"
#include "app/app_shell.hpp"
#include "app/trophy_card.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace pp::app {

// UI-agnostic pause-menu summary helper for AppState::PauseMenu ("menu:pause").
// Exposes active contract metadata, elapsed hunt time, display/FOV summary,
// and bounded quick-delta helpers for sensitivity, FOV, and toggle preferences.

struct PauseQuickSettingsDelta {
    float mouseSensScaleDelta = 0.0f; // multiplicative factor delta (e.g. +0.1f / -0.1f)
    float scopeSensDelta = 0.0f;      // additive delta to scopeZoomSensMultiplier
    float fovDegreesDelta = 0.0f;     // additive delta to verticalFovDegrees
    bool toggleInvertMouseY = false;
    bool toggleCrouchMode = false;
    bool toggleSprintMode = false;
    bool toggleAutoReload = false;
    bool toggleVsync = false;
};

struct PauseSnapshot {
    AppState state = AppState::PauseMenu;
    std::string contractId;
    std::string contractTitle;
    std::string zoneFile;
    double elapsedHuntSeconds = 0.0;
    std::string elapsedText;

    int width = 0;
    int height = 0;
    int refreshHz = 0;
    DisplayMode displayMode = DisplayMode::BorderlessFullscreen;
    bool vsync = true;
    float verticalFovDegrees = 60.0f;

    float mouseYawDegPerCount = 0.0f;
    float mousePitchDegPerCount = 0.0f;
    float scopeZoomSensMultiplier = 1.0f;
    bool invertMouseY = false;
    bool toggleCrouch = false;
    bool toggleSprint = false;
    bool autoReload = false;

    std::string pendingSettingsDiff;
    std::vector<std::string> summaryLines;
};

inline PauseSnapshot buildPauseSnapshot(const AppShell& shell, double elapsedHuntSeconds) {
    PauseSnapshot snap{};
    snap.state = shell.router().state();

    const auto& contract = shell.router().selectedContract();
    snap.contractId = contract.contractId;
    snap.contractTitle = contract.title.empty() ? contract.contractId : contract.title;
    snap.zoneFile = contract.zoneFile;
    snap.elapsedHuntSeconds = (std::isfinite(elapsedHuntSeconds) && elapsedHuntSeconds > 0.0)
        ? elapsedHuntSeconds
        : 0.0;
    snap.elapsedText = formatElapsedTime(snap.elapsedHuntSeconds);

    const auto& disp = shell.display();
    snap.width = disp.width;
    snap.height = disp.height;
    snap.refreshHz = disp.refreshHz;
    snap.displayMode = disp.mode;
    snap.vsync = disp.vsync;
    snap.verticalFovDegrees = disp.verticalFovDegrees;

    const auto& sens = shell.controls().settings();
    snap.mouseYawDegPerCount = sens.mouseYawDegPerCount;
    snap.mousePitchDegPerCount = sens.mousePitchDegPerCount;
    snap.scopeZoomSensMultiplier = sens.scopeZoomSensMultiplier;
    snap.invertMouseY = sens.invertMouseY;
    snap.toggleCrouch = sens.toggleCrouch;
    snap.toggleSprint = sens.toggleSprint;
    snap.autoReload = sens.autoReload;

    snap.summaryLines.push_back(
        "Paused: " + (snap.contractTitle.empty() ? std::string("(No Contract)") : snap.contractTitle));
    if (!snap.zoneFile.empty()) {
        snap.summaryLines.push_back("Zone: " + snap.zoneFile + "  Elapsed: " + snap.elapsedText);
    } else {
        snap.summaryLines.push_back("Elapsed: " + snap.elapsedText);
    }

    char dispBuf[128];
    std::snprintf(
        dispBuf,
        sizeof(dispBuf),
        "Display: %dx%d@%dHz (%s, VSync=%s, FOV=%.1f)",
        snap.width,
        snap.height,
        snap.refreshHz,
        displayModeName(snap.displayMode),
        snap.vsync ? "On" : "Off",
        static_cast<double>(snap.verticalFovDegrees));
    snap.summaryLines.emplace_back(dispBuf);

    char sensBuf[128];
    std::snprintf(
        sensBuf,
        sizeof(sensBuf),
        "Controls: Sens=%.3f/%.3f Scope=%.2f InvertY=%s",
        static_cast<double>(snap.mouseYawDegPerCount),
        static_cast<double>(snap.mousePitchDegPerCount),
        static_cast<double>(snap.scopeZoomSensMultiplier),
        snap.invertMouseY ? "On" : "Off");
    snap.summaryLines.emplace_back(sensBuf);

    return snap;
}

inline std::string formatPauseSnapshotText(const PauseSnapshot& snap) {
    std::string out;
    for (std::size_t i = 0; i < snap.summaryLines.size(); ++i) {
        if (i > 0) {
            out.push_back('\n');
        }
        out += snap.summaryLines[i];
    }
    return out;
}

// Applies bounded quick-settings deltas directly to an AppShell instance.
// Returns true if any setting value changed.
inline bool applyPauseQuickSettingsDelta(AppShell& shell, const PauseQuickSettingsDelta& delta) noexcept {
    bool changed = false;

    DisplayConfig disp = shell.display();
    if (std::isfinite(delta.fovDegreesDelta) && delta.fovDegreesDelta != 0.0f) {
        disp.verticalFovDegrees += delta.fovDegreesDelta;
        changed = true;
    }
    if (delta.toggleVsync) {
        disp.vsync = !disp.vsync;
        changed = true;
    }
    if (changed) {
        const DisplayConfig prev = shell.display();
        const DisplayConfig clean = sanitizeDisplayConfig(disp);
        shell.setDisplay(clean);
        changed = (clean.verticalFovDegrees != prev.verticalFovDegrees) || (clean.vsync != prev.vsync);
    }

    const SensitivitySettings prevSens = shell.controls().settings();
    SensitivitySettings sens = prevSens;
    bool sensTouched = false;

    if (std::isfinite(delta.mouseSensScaleDelta) && delta.mouseSensScaleDelta != 0.0f) {
        const float factor = 1.0f + delta.mouseSensScaleDelta;
        if (factor > 0.05f && factor < 10.0f) {
            sens.mouseYawDegPerCount *= factor;
            sens.mousePitchDegPerCount *= factor;
            sensTouched = true;
        }
    }
    if (std::isfinite(delta.scopeSensDelta) && delta.scopeSensDelta != 0.0f) {
        sens.scopeZoomSensMultiplier += delta.scopeSensDelta;
        sensTouched = true;
    }
    if (delta.toggleInvertMouseY) {
        sens.invertMouseY = !sens.invertMouseY;
        sensTouched = true;
    }
    if (delta.toggleCrouchMode) {
        sens.toggleCrouch = !sens.toggleCrouch;
        sensTouched = true;
    }
    if (delta.toggleSprintMode) {
        sens.toggleSprint = !sens.toggleSprint;
        sensTouched = true;
    }
    if (delta.toggleAutoReload) {
        sens.autoReload = !sens.autoReload;
        sensTouched = true;
    }

    if (sensTouched) {
        AppSettings tmp{};
        tmp.display = shell.display();
        tmp.sensitivity = sens;
        const AppSettings clean = sanitizeAppSettings(tmp);
        shell.controls().setSettings(clean.sensitivity);
        const auto& after = shell.controls().settings();
        if (after.mouseYawDegPerCount != prevSens.mouseYawDegPerCount ||
            after.mousePitchDegPerCount != prevSens.mousePitchDegPerCount ||
            after.scopeZoomSensMultiplier != prevSens.scopeZoomSensMultiplier ||
            after.invertMouseY != prevSens.invertMouseY ||
            after.toggleCrouch != prevSens.toggleCrouch ||
            after.toggleSprint != prevSens.toggleSprint ||
            after.autoReload != prevSens.autoReload) {
            changed = true;
        }
    }

    return changed;
}

} // namespace pp::app
