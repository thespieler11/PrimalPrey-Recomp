#pragma once

#include "app/display_timing.hpp"

#include <cmath>
#include <cstdint>

namespace pp::app {

// Portable high-refresh frame-pacing helper decoupled from OS sleep/yield calls
// so frame-budget policy is deterministic and unit-testable across 60/120/144/240 Hz.

struct FrameLimiterConfig {
    int targetFps = 0;              // <= 0 means uncapped
    bool vsyncEnabled = true;       // when true, present sync owns pacing
    double spinGuardSeconds = 0.0015; // hybrid sleep/spin threshold (~1.5 ms)
};

struct FramePaceDecision {
    bool active = false;
    double targetFrameSeconds = 0.0;
    double elapsedSeconds = 0.0;
    double remainingSeconds = 0.0;
    double sleepSeconds = 0.0;
    double spinSeconds = 0.0;
    bool overBudget = false;
};

class FrameLimiter {
public:
    explicit FrameLimiter(const FrameLimiterConfig& config = FrameLimiterConfig{}) noexcept {
        setConfig(config);
    }

    const FrameLimiterConfig& config() const noexcept { return config_; }

    void setConfig(const FrameLimiterConfig& config) noexcept {
        config_.vsyncEnabled = config.vsyncEnabled;
        if (config.targetFps <= 0) {
            config_.targetFps = 0;
        } else if (config.targetFps > 1000) {
            config_.targetFps = 1000;
        } else {
            config_.targetFps = config.targetFps;
        }
        if (!std::isfinite(config.spinGuardSeconds) || config.spinGuardSeconds < 0.0) {
            config_.spinGuardSeconds = 0.0;
        } else if (config.spinGuardSeconds > 0.02) {
            config_.spinGuardSeconds = 0.02;
        } else {
            config_.spinGuardSeconds = config.spinGuardSeconds;
        }
    }

    // PLACEHOLDER: pending original binary parity
    // Derives software FPS cap from DisplayConfig when vsync is off.
    void configureFromDisplay(const DisplayConfig& display, int fpsCapOverride = 0) noexcept {
        FrameLimiterConfig cfg = config_;
        cfg.vsyncEnabled = display.vsync;
        if (fpsCapOverride > 0) {
            cfg.targetFps = fpsCapOverride;
        } else if (!display.vsync) {
            cfg.targetFps = display.refreshHz > 0 ? display.refreshHz : 0;
        } else {
            cfg.targetFps = 0;
        }
        setConfig(cfg);
    }

    bool isActive() const noexcept {
        return !config_.vsyncEnabled && config_.targetFps > 0;
    }

    double targetFrameSeconds() const noexcept {
        return (config_.targetFps > 0) ? (1.0 / static_cast<double>(config_.targetFps)) : 0.0;
    }

    FramePaceDecision evaluate(double elapsedFrameSeconds) const noexcept {
        FramePaceDecision out{};
        out.targetFrameSeconds = targetFrameSeconds();
        out.elapsedSeconds = (std::isfinite(elapsedFrameSeconds) && elapsedFrameSeconds > 0.0)
            ? elapsedFrameSeconds
            : 0.0;

        if (!isActive()) {
            return out;
        }
        out.active = true;

        const double remaining = out.targetFrameSeconds - out.elapsedSeconds;
        if (remaining <= 0.0) {
            out.overBudget = true;
            return out;
        }

        out.remainingSeconds = remaining;
        if (remaining > config_.spinGuardSeconds) {
            out.sleepSeconds = remaining - config_.spinGuardSeconds;
            out.spinSeconds = config_.spinGuardSeconds;
        } else {
            out.sleepSeconds = 0.0;
            out.spinSeconds = remaining;
        }
        return out;
    }

private:
    FrameLimiterConfig config_{};
};

} // namespace pp::app
