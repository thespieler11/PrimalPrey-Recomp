#pragma once

#include "app/shell_input_prompt_hints.hpp"
#include "app/shell_session_driver.hpp"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace pp::app {

// Thin, UI-agnostic view-state export for HUD/UI layers (e.g. Native/hud/*,
// Native/ui/*) so presentation code can read top-level M5 shell state without
// coupling to ShellController, SettingsMenuModel, or LoadingCoordinator internals.

struct ShellHudViewState {
    AppState state = AppState::MainMenu;
    const char* layoutTag = "";
    bool isExiting = false;
    bool settingsOpen = false;
    bool settingsDirty = false;
    bool pauseToggleSuppressed = false;
    bool pauseAndCancelShareBinding = true;
    std::string settingsDiffSummary;
    std::string lastError;
    double elapsedHuntSeconds = 0.0;

    DisplayConfig display{};
    AppShellDiagnostics diagnostics{};
    std::string diagnosticsSummary;
    LoadCoordinatorStatus loadStatus{};

    std::vector<MenuNavItem> menuItems;
    int selectedMenuIndex = -1;

    bool hasActiveBriefing = false;
    bool hasActivePause = false;
    bool hasActiveTrophy = false;
    BriefingCard briefing{};
    PauseSnapshot pause{};
    TrophyCard trophy{};

    PromptDeviceFamily promptDevice = PromptDeviceFamily::KeyboardMouse;
    std::vector<ActionPromptHint> promptHints;
    std::vector<ActionPromptHint> weaponSlotHints;
    std::string weaponSlotBarText;
    std::string promptBarText;
    std::string pauseSettingsFooterText;
};

inline std::string formatPauseSettingsFooter(
    const ShellHudViewState& view,
    std::string_view separator = "  |  ") {
    if (!view.hasActivePause || !view.settingsOpen) {
        return {};
    }
    std::string out = !view.promptHints.empty()
        ? formatPromptBarText(view.promptHints, separator)
        : view.promptBarText;
    if (view.settingsDirty) {
        if (!out.empty()) {
            out += separator;
        }
        out += "Apply / Revert";
        if (!isBlankAscii(view.settingsDiffSummary)) {
            out += " (";
            out += trimPromptAscii(view.settingsDiffSummary);
            out.push_back(')');
        }
    }
    return out;
}

inline ShellHudViewState buildShellHudViewState(
    const ShellSessionDriver& driver,
    PromptDeviceFamily promptDevice = PromptDeviceFamily::KeyboardMouse) {
    const ShellController& controller = driver.controller();
    const AppShell& shell = controller.shell();
    const GameStateRouter& router = shell.router();

    ShellHudViewState out{};
    out.state = router.state();
    out.layoutTag = appStateLayoutTag(out.state);
    out.isExiting = router.isExiting();
    out.settingsOpen = controller.isSettingsOpen();
    out.settingsDirty = driver.settingsModel().isDirty();
    out.pauseToggleSuppressed = controller.shouldSuppressPauseToggle();
    out.pauseAndCancelShareBinding = controller.pauseAndCancelShareBinding();
    if (out.settingsOpen && out.settingsDirty) {
        out.settingsDiffSummary = driver.settingsModel().diffSummaryLine();
    }
    out.lastError = router.lastError();
    out.elapsedHuntSeconds = controller.elapsedHuntSeconds();

    out.display = shell.display();
    out.diagnostics = shell.diagnostics();
    out.diagnosticsSummary = formatDiagnosticsSummary(out.diagnostics);
    out.loadStatus = driver.loader().status();

    out.menuItems = controller.menu().items();
    out.selectedMenuIndex = controller.menu().selectedIndex();

    out.briefing = controller.briefingCard();
    out.pause = controller.pauseSnapshot();
    out.trophy = controller.trophyCard();
    out.hasActiveBriefing = (out.state == AppState::ContractBriefing);
    out.hasActivePause = (out.state == AppState::PauseMenu);
    out.hasActiveTrophy = (out.state == AppState::TrophySummary);
    if (out.hasActivePause && !out.settingsDiffSummary.empty()) {
        out.pause.pendingSettingsDiff = out.settingsDiffSummary;
        out.pause.summaryLines.push_back("Pending: " + out.settingsDiffSummary);
    }

    out.promptDevice = promptDevice;
    if (out.pauseToggleSuppressed) {
        const bool shareForDevice = pauseAndCancelShareBindingForDevice(
            shell.controls().bindings(), promptDevice);
        out.promptHints = buildPauseSettingsPromptHints(
            shell.controls().bindings(), shareForDevice, promptDevice);
    } else {
        out.promptHints = buildStatePromptHints(shell.controls().bindings(), out.state, promptDevice);
    }
    if (out.state == AppState::LiveHunt) {
        out.weaponSlotHints = buildWeaponSlotPromptHints(shell.controls().bindings(), promptDevice);
        out.weaponSlotBarText = formatWeaponSlotPromptBar(out.weaponSlotHints);
    }
    out.promptBarText = formatPromptBarText(out.promptHints);
    out.pauseSettingsFooterText = formatPauseSettingsFooter(out);
    return out;
}

inline std::string formatShellHudStatusLine(const ShellHudViewState& view) {
    double loadProgress = std::isfinite(view.loadStatus.progress)
        ? static_cast<double>(view.loadStatus.progress)
        : 0.0;
    if (loadProgress < 0.0) {
        loadProgress = 0.0;
    } else if (loadProgress > 1.0) {
        loadProgress = 1.0;
    }
    const double huntSeconds = (std::isfinite(view.elapsedHuntSeconds) && view.elapsedHuntSeconds > 0.0)
        ? view.elapsedHuntSeconds
        : 0.0;

    std::string out = "state=";
    out += appStateName(view.state);
    out += " tag=";
    if (view.layoutTag != nullptr) {
        out += view.layoutTag;
    }

    char buf[128];
    std::snprintf(
        buf,
        sizeof(buf),
        " settings=%s/%s load=%.0f%% hunt=%.1fs ",
        view.settingsOpen ? "open" : "closed",
        view.settingsDirty ? "dirty" : "clean",
        loadProgress * 100.0,
        huntSeconds);
    out += buf;
    out += formatDisplaySummaryLine(view.display);
    if (!isBlankAscii(view.settingsDiffSummary)) {
        out += " pending=[";
        out += trimPromptAscii(view.settingsDiffSummary);
        out.push_back(']');
    }
    return out;
}

inline std::string formatShellHudOverlaySummary(const ShellHudViewState& view) {
    std::string out = appStateName(view.state);

    if (view.hasActiveBriefing) {
        const std::string_view title = trimPromptAscii(view.briefing.title);
        const std::string_view cid = trimPromptAscii(view.briefing.contractId);
        const std::string_view headline = !title.empty() ? title : cid;
        if (!headline.empty()) {
            out += " | ";
            out += headline;
        }
        const std::string_view routerErr = trimPromptAscii(view.lastError);
        const std::string_view loadErr = trimPromptAscii(view.loadStatus.error);
        if (!routerErr.empty()) {
            out += " | error: ";
            out += routerErr;
        } else if (view.loadStatus.failed && !loadErr.empty()) {
            out += " | error: ";
            out += loadErr;
        }
    } else if (view.hasActivePause) {
        const std::string_view title = trimPromptAscii(view.pause.contractTitle);
        const std::string_view elapsed = trimPromptAscii(view.pause.elapsedText);
        const std::string_view headline = !title.empty() ? title : elapsed;
        if (!headline.empty()) {
            out += " | ";
            out += headline;
        }
    } else if (view.hasActiveTrophy) {
        const std::string_view missionName = trimPromptAscii(view.trophy.missionName);
        if (!missionName.empty()) {
            out += " | ";
            out += missionName;
        }
        const std::string_view statusText = trimPromptAscii(view.trophy.statusText);
        if (!statusText.empty()) {
            out += " (";
            out += statusText;
            out += ")";
        }
    } else if (view.state == AppState::Loading) {
        double loadProgress = std::isfinite(view.loadStatus.progress)
            ? static_cast<double>(view.loadStatus.progress)
            : 0.0;
        if (loadProgress < 0.0) {
            loadProgress = 0.0;
        } else if (loadProgress > 1.0) {
            loadProgress = 1.0;
        }
        char buf[64];
        std::snprintf(
            buf,
            sizeof(buf),
            " | %.0f%%",
            loadProgress * 100.0);
        out += buf;
        const std::string_view statusMsg = trimPromptAscii(view.loadStatus.statusMessage);
        if (!statusMsg.empty()) {
            out += " ";
            out += statusMsg;
        }
    } else if (view.state == AppState::LiveHunt) {
        out += " | ";
        out += formatElapsedTime(view.elapsedHuntSeconds);
    }

    if (!view.promptBarText.empty()) {
        out += " | ";
        out += view.promptBarText;
    }
    if (!view.weaponSlotBarText.empty()) {
        out += " | ";
        out += view.weaponSlotBarText;
    }
    if (!isBlankAscii(view.settingsDiffSummary)) {
        out += " | pending: ";
        out += trimPromptAscii(view.settingsDiffSummary);
    }
    return out;
}

} // namespace pp::app
