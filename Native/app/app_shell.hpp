#pragma once

#include "app/display_timing.hpp"
#include "app/game_state_router.hpp"
#include "app/input_controls.hpp"

namespace pp::app {

// Top-level M5 App Shell integrating:
//   - GameStateRouter (menu -> briefing -> loading -> hunt -> pause -> trophy -> exit)
//   - ControlsState   (unified action bindings, mouse/scope sensitivity, toggles, focus release)
//   - DisplayConfig   (mode/aspect/FOV/borderless configuration)
//   - SimulationClock (fixed-timestep accumulator + high-refresh interpolation)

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

    void reset() {
        router_.reset();
        controls_.resetAll();
        clock_.reset();
        display_ = DisplayConfig{};
    }

    template <typename FixedStepFn>
    AppFrameReport advanceFrame(double rawFrameDtSeconds,
                                const RawFrameInput& rawInput,
                                FixedStepFn&& onFixedStep,
                                float zoomFactor = 1.0f,
                                float externalZoomSensScale = 1.0f) {
        AppFrameReport report{};

        router_.setFocused(rawInput.focused);
        clock_.setFocused(rawInput.focused);

        const bool inHuntBefore = (router_.state() == AppState::LiveHunt);
        FrameInputSnapshot input = controls_.update(
            rawInput,
            rawFrameDtSeconds,
            inHuntBefore,
            externalZoomSensScale);

        if (input.pausePressed) {
            if (router_.state() == AppState::LiveHunt) {
                router_.requestPause();
            } else if (router_.state() == AppState::PauseMenu) {
                router_.resume();
            }
        }

        const bool releasedByRouter = router_.consumeInputRelease();
        if (releasedByRouter) {
            controls_.releaseAll();
            input.released = true;
        }

        const bool simAllowed = router_.shouldStepSimulation();
        clock_.setPaused(!simAllowed);

        const RouterStepInfo routerInfo = router_.step(rawFrameDtSeconds);
        if (routerInfo.releaseInputs) {
            controls_.releaseAll();
            input.released = true;
        }

        const ClockAdvanceResult clockRes = clock_.advance(rawFrameDtSeconds);
        if (simAllowed) {
            for (int i = 0; i < clockRes.stepsToRun; ++i) {
                onFixedStep(clockRes.fixedStepSeconds, input);
            }
        }

        report.state = router_.state();
        report.stepsExecuted = simAllowed ? clockRes.stepsToRun : 0;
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
};

} // namespace pp::app
