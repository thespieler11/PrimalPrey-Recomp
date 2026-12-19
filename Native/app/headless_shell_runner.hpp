#pragma once

#include "app/app_settings.hpp"
#include "app/app_shell.hpp"
#include "app/briefing_card.hpp"
#include "app/contract_catalog.hpp"
#include "app/frame_limiter.hpp"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace pp::app {

// Deterministic headless driver exercising the full M5 App Shell lifecycle:
//   MainMenu -> ContractBriefing -> Loading -> LiveHunt -> PauseMenu -> LiveHunt -> TrophySummary
// against a real ContractCatalogEntry and serialized AppSettings round-trip.

struct HeadlessScenarioConfig {
    double frameDtSeconds = 1.0 / 120.0;
    int loadingFrames = 4;
    int prePauseHuntFrames = 12;
    int pauseFrames = 4;
    int postPauseHuntFrames = 12;
    int fpsCapOverride = 0;
    std::string playerMoveForwardKey = "W"; // informational
};

struct HeadlessScenarioResult {
    bool ok = false;
    bool settingsRoundTripOk = false;
    bool sawPauseInputRelease = false;
    int fixedStepsPrePause = 0;
    int fixedStepsWhilePaused = 0;
    int fixedStepsPostPause = 0;
    std::uint64_t totalFixedSteps = 0;
    AppState finalState = AppState::MainMenu;
    BriefingCard briefing{};
    FramePaceDecision samplePaceDecision{};
    std::vector<AppState> visitedStates;
    std::string diagnosticsSummary;
    std::string serializedSettings;
    std::string error;
};

inline void recordVisitedState(std::vector<AppState>& visited, AppState state) {
    if (visited.empty() || visited.back() != state) {
        visited.push_back(state);
    }
}

inline HeadlessScenarioResult runHeadlessShellScenario(
    const ContractCatalogEntry& contract,
    const AppSettings& initialSettings,
    const pp::HuntSummary& completionSummary,
    const HeadlessScenarioConfig& config = HeadlessScenarioConfig{}) {
    HeadlessScenarioResult res{};
    if (!contract.selection.valid()) {
        res.error = "Invalid contract selection";
        return res;
    }

    AppShell shell{};
    applySettings(shell, initialSettings);

    // Verify settings round-trip inside the runner.
    const AppSettings captured = captureSettings(shell);
    res.serializedSettings = serializeAppSettings(captured);
    AppSettings parsed{};
    const AppSettingsParseResult parseRes = parseAppSettings(res.serializedSettings, parsed);
    res.settingsRoundTripOk = parseRes.ok && parseRes.malformedLines == 0;
    if (!res.settingsRoundTripOk) {
        res.error = "Settings round-trip failed: " + parseRes.error;
        return res;
    }
    applySettings(shell, parsed);

    res.briefing = buildBriefingCard(contract);

    FrameLimiter limiter{};
    limiter.configureFromDisplay(shell.display(), config.fpsCapOverride);
    res.samplePaceDecision = limiter.evaluate(config.frameDtSeconds * 0.5);

    const double dt = (std::isfinite(config.frameDtSeconds) && config.frameDtSeconds > 0.0)
        ? config.frameDtSeconds
        : (1.0 / 60.0);
    recordVisitedState(res.visitedStates, shell.router().state());

    // 1. MainMenu -> ContractBriefing
    if (shell.router().selectContract(contract.selection) != TransitionResult::Ok) {
        res.error = "Failed to select contract";
        return res;
    }
    recordVisitedState(res.visitedStates, shell.router().state());

    // 2. ContractBriefing -> Loading
    if (shell.router().startLoad() != TransitionResult::Ok) {
        res.error = "Failed to start load";
        return res;
    }
    recordVisitedState(res.visitedStates, shell.router().state());

    RawFrameInput idleInput{};
    idleInput.focused = true;
    int stepSink = 0;
    auto onStep = [&](double, const FrameInputSnapshot&) { ++stepSink; };

    const int loadFrames = config.loadingFrames > 0 ? config.loadingFrames : 1;
    for (int i = 0; i < loadFrames; ++i) {
        const float progress = static_cast<float>(i + 1) / static_cast<float>(loadFrames);
        shell.router().setLoadProgress(progress);
        shell.advanceFrame(dt, idleInput, onStep);
    }

    // 3. Loading -> LiveHunt
    if (shell.router().completeLoad() != TransitionResult::Ok) {
        res.error = "Failed to complete load";
        return res;
    }
    recordVisitedState(res.visitedStates, shell.router().state());

    // 4. LiveHunt (pre-pause)
    stepSink = 0;
    RawFrameInput moveInput{};
    moveInput.focused = true;
    moveInput.setKey(AppKey::W, true);
    for (int i = 0; i < config.prePauseHuntFrames; ++i) {
        shell.advanceFrame(dt, moveInput, onStep);
    }
    res.fixedStepsPrePause = stepSink;

    // 5. LiveHunt -> PauseMenu via pause action edge
    RawFrameInput pauseEdgeInput{};
    pauseEdgeInput.focused = true;
    pauseEdgeInput.setKey(AppKey::Escape, true);
    const AppFrameReport pauseReport = shell.advanceFrame(dt, pauseEdgeInput, onStep);
    if (pauseReport.inputReleased) {
        res.sawPauseInputRelease = true;
    }
    recordVisitedState(res.visitedStates, shell.router().state());
    if (shell.router().state() != AppState::PauseMenu) {
        res.error = "Expected PauseMenu after Escape edge";
        return res;
    }

    // 6. Advance while paused (must execute 0 fixed steps; release Escape first)
    stepSink = 0;
    for (int i = 0; i < config.pauseFrames; ++i) {
        shell.advanceFrame(dt, moveInput, onStep);
    }
    res.fixedStepsWhilePaused = stepSink;

    // 7. PauseMenu -> LiveHunt via fresh Escape edge
    shell.advanceFrame(dt, pauseEdgeInput, onStep);
    recordVisitedState(res.visitedStates, shell.router().state());
    if (shell.router().state() != AppState::LiveHunt) {
        res.error = "Expected LiveHunt after resume Escape edge";
        return res;
    }

    // 8. LiveHunt (post-pause)
    stepSink = 0;
    for (int i = 0; i < config.postPauseHuntFrames; ++i) {
        shell.advanceFrame(dt, moveInput, onStep);
    }
    res.fixedStepsPostPause = stepSink;

    // 9. LiveHunt -> TrophySummary
    if (shell.router().completeHunt(completionSummary) != TransitionResult::Ok) {
        res.error = "Failed to complete hunt";
        return res;
    }
    recordVisitedState(res.visitedStates, shell.router().state());

    res.finalState = shell.router().state();
    res.totalFixedSteps = shell.diagnostics().totalStepsExecuted;
    res.diagnosticsSummary = formatDiagnosticsSummary(shell.diagnostics());
    res.ok = (res.finalState == AppState::TrophySummary) &&
             (res.fixedStepsWhilePaused == 0) &&
             (res.fixedStepsPrePause > 0) &&
             (res.fixedStepsPostPause > 0) &&
             res.sawPauseInputRelease &&
             shell.router().hasSummary();
    return res;
}

} // namespace pp::app
