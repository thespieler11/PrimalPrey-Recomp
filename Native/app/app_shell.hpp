#pragma once

#include "app/display_timing.hpp"
#include "app/game_state_router.hpp"
#include "app/input_controls.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace pp::app {

// Top-level M5 App Shell integrating:
//   - GameStateRouter (menu -> briefing -> loading -> hunt -> pause -> trophy -> exit)
//   - ControlsState   (unified action bindings, mouse/scope sensitivity, toggles, focus release)
//   - DisplayConfig   (mode/aspect/FOV/borderless configuration)
//   - SimulationClock (fixed-timestep accumulator + high-refresh interpolation)

struct AppShellDiagnostics {
    std::uint64_t framesProcessed = 0;
    std::uint64_t totalStepsExecuted = 0;
    std::uint64_t droppedTimeFrames = 0;
    std::uint64_t focusLossEvents = 0;
    std::uint64_t pauseTransitions = 0;
    double accumulatedClampedDtSeconds = 0.0;
    double minClampedDtSeconds = 0.0;
    double maxClampedDtSeconds = 0.0;
    double lastClampedDtSeconds = 0.0;
    double lastInterpolationAlpha = 0.0;
    bool hasDtSample = false;

    double averageClampedDtSeconds() const noexcept {
        return framesProcessed > 0
            ? (accumulatedClampedDtSeconds / static_cast<double>(framesProcessed))
            : 0.0;
    }

    double averageStepsPerFrame() const noexcept {
        return framesProcessed > 0
            ? (static_cast<double>(totalStepsExecuted) / static_cast<double>(framesProcessed))
            : 0.0;
    }
};

// Compact single-line summary for HUD/debug overlays without depending on Native/hud/*.
inline std::string formatDiagnosticsSummary(const AppShellDiagnostics& d) {
    auto safeNonNeg = [](double v) noexcept -> double {
        return (std::isfinite(v) && v > 0.0) ? v : 0.0;
    };
    const double avgDtMs = safeNonNeg(d.averageClampedDtSeconds()) * 1000.0;
    const double maxDtMs = safeNonNeg(d.maxClampedDtSeconds) * 1000.0;
    const double avgSteps = safeNonNeg(d.averageStepsPerFrame());
    double alpha = std::isfinite(d.lastInterpolationAlpha) ? d.lastInterpolationAlpha : 0.0;
    if (alpha < 0.0) alpha = 0.0;
    if (alpha > 1.0) alpha = 1.0;

    char buf[256];
    std::snprintf(
        buf,
        sizeof(buf),
        "frames=%llu steps=%llu avgDt=%.2fms maxDt=%.2fms avgSteps=%.2f alpha=%.2f drops=%llu pauses=%llu focusLoss=%llu",
        static_cast<unsigned long long>(d.framesProcessed),
        static_cast<unsigned long long>(d.totalStepsExecuted),
        avgDtMs,
        maxDtMs,
        avgSteps,
        alpha,
        static_cast<unsigned long long>(d.droppedTimeFrames),
        static_cast<unsigned long long>(d.pauseTransitions),
        static_cast<unsigned long long>(d.focusLossEvents));
    return std::string(buf);
}

struct AppFrameReport {
    AppState state = AppState::MainMenu;
    int stepsExecuted = 0;
    double interpolationAlpha = 0.0;
    double clampedDtSeconds = 0.0;
    bool droppedTime = false;
    bool inputReleased = false;
    FrameInputSnapshot input{};
    float effectiveVerticalFovDeg = 60.0f;
};

class AppShell {
public:
    AppShell() noexcept = default;

    GameStateRouter& router() noexcept { return router_; }
    const GameStateRouter& router() const noexcept { return router_; }

    ControlsState& controls() noexcept { return controls_; }
    const ControlsState& controls() const noexcept { return controls_; }

    const DisplayConfig& display() const noexcept { return display_; }
    void setDisplay(const DisplayConfig& config) noexcept {
        display_ = sanitizeDisplayConfig(config);
    }

    SimulationClock& clock() noexcept { return clock_; }
    const SimulationClock& clock() const noexcept { return clock_; }

    const AppShellDiagnostics& diagnostics() const noexcept { return diagnostics_; }
    void resetDiagnostics() noexcept {
        diagnostics_ = AppShellDiagnostics{};
    }

    void reset() {
        router_.reset();
        controls_.resetAll();
        clock_.reset();
        display_ = DisplayConfig{};
        diagnostics_ = AppShellDiagnostics{};
        prevFocused_ = true;
    }

    template <typename FixedStepFn>
    AppFrameReport advanceFrame(double rawFrameDtSeconds,
                                const RawFrameInput& rawInput,
                                FixedStepFn&& onFixedStep,
                                float zoomFactor = 1.0f,
                                float externalZoomSensScale = 1.0f) {
        AppFrameReport report{};
        const AppState stateBefore = router_.state();
        if (prevFocused_ && !rawInput.focused) {
            diagnostics_.focusLossEvents += 1;
        }
        prevFocused_ = rawInput.focused;

        router_.setFocused(rawInput.focused);
        clock_.setFocused(rawInput.focused);

        const bool inHuntBefore = (stateBefore == AppState::LiveHunt);
        const double maxLookDt = (std::isfinite(clock_.config().maxFrameDtSeconds) &&
                                  clock_.config().maxFrameDtSeconds > 0.0)
            ? clock_.config().maxFrameDtSeconds
            : 0.10;
        const double lookDtSeconds = (std::isfinite(rawFrameDtSeconds) && rawFrameDtSeconds > 0.0)
            ? (rawFrameDtSeconds > maxLookDt ? maxLookDt : rawFrameDtSeconds)
            : 0.0;
        FrameInputSnapshot input = controls_.update(
            rawInput,
            lookDtSeconds,
            inHuntBefore,
            externalZoomSensScale);

        if (input.pausePressed) {
            if (router_.state() == AppState::LiveHunt) {
                router_.requestPause();
            } else if (router_.state() == AppState::PauseMenu) {
                router_.resume();
            }
        }

        if (stateBefore != AppState::PauseMenu && router_.state() == AppState::PauseMenu) {
            diagnostics_.pauseTransitions += 1;
        }

        const bool releasedByRouter = router_.consumeInputRelease();
        const bool resumingLiveHunt =
            (stateBefore == AppState::PauseMenu && router_.state() == AppState::LiveHunt);
        if (releasedByRouter) {
            controls_.releaseAll();
            if (rawInput.focused && resumingLiveHunt) {
                controls_.syncHeldFromRaw(rawInput);
            }
            input.released = true;
        }

        const bool simAllowed = router_.shouldStepSimulation();
        clock_.setPaused(!simAllowed);

        const RouterStepInfo routerInfo = router_.step(rawFrameDtSeconds);
        if (routerInfo.releaseInputs) {
            controls_.releaseAll();
            if (rawInput.focused && resumingLiveHunt) {
                controls_.syncHeldFromRaw(rawInput);
            }
            input.released = true;
        }

        const ClockAdvanceResult clockRes = clock_.advance(rawFrameDtSeconds);
        if (simAllowed) {
            for (int i = 0; i < clockRes.stepsToRun; ++i) {
                onFixedStep(clockRes.fixedStepSeconds, input);
            }
        }

        const int executed = simAllowed ? clockRes.stepsToRun : 0;
        diagnostics_.framesProcessed += 1;
        diagnostics_.totalStepsExecuted += static_cast<std::uint64_t>(executed);
        if (clockRes.droppedTime) {
            diagnostics_.droppedTimeFrames += 1;
        }
        diagnostics_.accumulatedClampedDtSeconds += clockRes.clampedDtSeconds;
        diagnostics_.lastClampedDtSeconds = clockRes.clampedDtSeconds;
        diagnostics_.lastInterpolationAlpha = clockRes.interpolationAlpha;
        if (!diagnostics_.hasDtSample) {
            diagnostics_.minClampedDtSeconds = clockRes.clampedDtSeconds;
            diagnostics_.maxClampedDtSeconds = clockRes.clampedDtSeconds;
            diagnostics_.hasDtSample = true;
        } else {
            if (clockRes.clampedDtSeconds < diagnostics_.minClampedDtSeconds) {
                diagnostics_.minClampedDtSeconds = clockRes.clampedDtSeconds;
            }
            if (clockRes.clampedDtSeconds > diagnostics_.maxClampedDtSeconds) {
                diagnostics_.maxClampedDtSeconds = clockRes.clampedDtSeconds;
            }
        }

        report.state = router_.state();
        report.stepsExecuted = executed;
        report.interpolationAlpha = clockRes.interpolationAlpha;
        report.clampedDtSeconds = clockRes.clampedDtSeconds;
        report.droppedTime = clockRes.droppedTime;
        report.inputReleased = input.released;
        report.input = input;
        report.effectiveVerticalFovDeg = zoomedVerticalFovDegrees(
            display_.verticalFovDegrees, zoomFactor);
        return report;
    }

private:
    GameStateRouter router_{};
    ControlsState controls_{};
    DisplayConfig display_{};
    SimulationClock clock_{};
    AppShellDiagnostics diagnostics_{};
    bool prevFocused_ = true;
};

} // namespace pp::app
