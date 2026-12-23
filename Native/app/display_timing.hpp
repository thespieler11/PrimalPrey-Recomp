#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace pp::app {

// Display mode, aspect ratio, FOV, borderless-window config, and fixed-timestep
// high-refresh (60/120/144/240 Hz safe) simulation clock.
//
// Original binary references (_local_disasm/strings_gameplay.txt, floats_and_tables.txt):
//   - 0x005EEE5C: "cl_fov"
//   - 0x005EE790: "[SAppLayoutItemRender::Render] Changing ViewPort... Rect: %d %d %d %d : FOV: %.1f OldWFOV: %.1f Near: %.1f Far: %.1f"
//   - 0x005FCE08 / 0x005FCE0C: f32 0.5773502 = tan(30 deg) (60 deg FOV half-angle tangent)

enum class DisplayMode : std::uint8_t {
    Windowed = 0,
    BorderlessFullscreen = 1,
    ExclusiveFullscreen = 2,
};

inline const char* displayModeName(DisplayMode mode) noexcept {
    switch (mode) {
        case DisplayMode::Windowed: return "Windowed";
        case DisplayMode::BorderlessFullscreen: return "BorderlessFullscreen";
        case DisplayMode::ExclusiveFullscreen: return "ExclusiveFullscreen";
    }
    return "BorderlessFullscreen";
}

inline constexpr std::array<int, 4> kStandardRefreshRatesHz{60, 120, 144, 240};
inline constexpr double kPi = 3.14159265358979323846;

// PLACEHOLDER: pending original binary parity
// Default resolution, vertical FOV, and clip distances are M5 native shell defaults.
struct DisplayConfig {
    int width = 1280;
    int height = 720;
    int refreshHz = 60;
    DisplayMode mode = DisplayMode::BorderlessFullscreen;
    bool vsync = true;
    float verticalFovDegrees = 60.0f; // matches cl_fov concept (0x005EEE5C)
    float nearClip = 0.2f;
    float farClip = 1500.0f;
    float aspectOverride = 0.0f; // <= 0 derives from width / height

    float aspectRatio() const noexcept {
        if (std::isfinite(aspectOverride) && aspectOverride > 0.0f) {
            if (aspectOverride < 0.5f) return 0.5f;
            if (aspectOverride > 6.0f) return 6.0f;
            return aspectOverride;
        }
        const int w = width > 0 ? width : 1280;
        const int h = height > 0 ? height : 720;
        return static_cast<float>(w) / static_cast<float>(h);
    }

    float horizontalFovDegrees() const noexcept {
        const float safeVFov = (std::isfinite(verticalFovDegrees) && verticalFovDegrees >= 10.0f && verticalFovDegrees <= 130.0f)
            ? verticalFovDegrees
            : (std::isfinite(verticalFovDegrees)
                   ? (verticalFovDegrees < 10.0f ? 10.0f : 130.0f)
                   : 60.0f);
        const double vFovRad = static_cast<double>(safeVFov) * (kPi / 180.0);
        const double hFovRad = 2.0 * std::atan(std::tan(vFovRad * 0.5) * static_cast<double>(aspectRatio()));
        return static_cast<float>(hFovRad * (180.0 / kPi));
    }

    bool isBorderless() const noexcept {
        return mode == DisplayMode::BorderlessFullscreen;
    }

    bool isHighRefresh() const noexcept {
        return refreshHz >= 120;
    }
};

inline std::string formatDisplaySummaryLine(const DisplayConfig& disp) {
    const float safeFov = std::isfinite(disp.verticalFovDegrees) ? disp.verticalFovDegrees : 60.0f;
    char buf[128];
    std::snprintf(
        buf,
        sizeof(buf),
        "res=%dx%d@%dHz mode=%s vsync=%s fov=%.1f",
        disp.width,
        disp.height,
        disp.refreshHz,
        displayModeName(disp.mode),
        disp.vsync ? "on" : "off",
        static_cast<double>(safeFov));
    return std::string(buf);
}

inline DisplayConfig sanitizeDisplayConfig(const DisplayConfig& in) noexcept {
    DisplayConfig out = in;
    if (out.width < 320) out.width = 320;
    if (out.width > 16384) out.width = 16384;
    if (out.height < 200) out.height = 200;
    if (out.height > 16384) out.height = 16384;
    if (out.refreshHz < 24) out.refreshHz = 24;
    if (out.refreshHz > 500) out.refreshHz = 500;
    if (!std::isfinite(out.verticalFovDegrees)) {
        out.verticalFovDegrees = 60.0f;
    } else if (out.verticalFovDegrees < 20.0f) {
        out.verticalFovDegrees = 20.0f;
    } else if (out.verticalFovDegrees > 120.0f) {
        out.verticalFovDegrees = 120.0f;
    }
    if (!std::isfinite(out.nearClip) || out.nearClip < 0.01f) {
        out.nearClip = 0.01f;
    }
    if (!std::isfinite(out.farClip) || out.farClip <= out.nearClip + 1.0f) {
        out.farClip = out.nearClip + 100.0f;
    }
    if (!std::isfinite(out.aspectOverride) || out.aspectOverride <= 0.0f) {
        out.aspectOverride = 0.0f;
    } else if (out.aspectOverride < 0.5f) {
        out.aspectOverride = 0.5f;
    } else if (out.aspectOverride > 6.0f) {
        out.aspectOverride = 6.0f;
    }
    return out;
}

inline float zoomedVerticalFovDegrees(float baseVerticalFovDeg, float zoomFactor) noexcept {
    const float safeBase = std::isfinite(baseVerticalFovDeg)
        ? (baseVerticalFovDeg < 10.0f ? 10.0f : (baseVerticalFovDeg > 130.0f ? 130.0f : baseVerticalFovDeg))
        : 60.0f;
    const float safeZoom = (std::isfinite(zoomFactor) && zoomFactor > 1.0f) ? zoomFactor : 1.0f;
    const double baseRad = static_cast<double>(safeBase) * (kPi / 180.0);
    const double zoomedRad = 2.0 * std::atan(std::tan(baseRad * 0.5) / static_cast<double>(safeZoom));
    return static_cast<float>(zoomedRad * (180.0 / kPi));
}

struct ClockConfig {
    double fixedStepSeconds = 1.0 / 60.0;
    double maxFrameDtSeconds = 0.1;
    int maxStepsPerFrame = 8;
};

struct ClockAdvanceResult {
    double clampedDtSeconds = 0.0;
    double fixedStepSeconds = 1.0 / 60.0;
    int stepsToRun = 0;
    double interpolationAlpha = 0.0; // [0, 1) for rendering between prev & curr sim ticks
    bool droppedTime = false;
};

class SimulationClock {
public:
    explicit SimulationClock(const ClockConfig& config = ClockConfig{}) noexcept {
        setConfig(config);
    }

    const ClockConfig& config() const noexcept { return config_; }

    void setConfig(const ClockConfig& config) noexcept {
        config_.fixedStepSeconds =
            (std::isfinite(config.fixedStepSeconds) && config.fixedStepSeconds >= (1.0 / 1000.0))
                ? config.fixedStepSeconds
                : (1.0 / 60.0);
        config_.maxFrameDtSeconds =
            (std::isfinite(config.maxFrameDtSeconds) && config.maxFrameDtSeconds >= config_.fixedStepSeconds)
                ? config.maxFrameDtSeconds
                : (config_.fixedStepSeconds > 0.1 ? config_.fixedStepSeconds : 0.1);
        config_.maxStepsPerFrame = (config.maxStepsPerFrame >= 1 && config.maxStepsPerFrame <= 64)
            ? config.maxStepsPerFrame
            : 8;
    }

    bool paused() const noexcept { return paused_; }
    bool focused() const noexcept { return focused_; }
    double accumulatorSeconds() const noexcept { return accumulator_; }
    double simTimeSeconds() const noexcept { return simTimeSeconds_; }
    std::uint64_t totalFixedSteps() const noexcept { return totalFixedSteps_; }

    void setPaused(bool paused) noexcept {
        if (paused_ != paused) {
            paused_ = paused;
            // Discard partial residual on pause/resume so no stale dt spike fires.
            accumulator_ = 0.0;
        }
    }

    void setFocused(bool focused) noexcept {
        if (focused_ != focused) {
            focused_ = focused;
            accumulator_ = 0.0;
        }
    }

    void reset() noexcept {
        accumulator_ = 0.0;
        simTimeSeconds_ = 0.0;
        totalFixedSteps_ = 0;
        paused_ = false;
        focused_ = true;
    }

    ClockAdvanceResult advance(double rawFrameDtSeconds) noexcept {
        ClockAdvanceResult out{};
        out.fixedStepSeconds = config_.fixedStepSeconds;
        if (paused_ || !focused_) {
            accumulator_ = 0.0;
            return out;
        }
        if (!std::isfinite(rawFrameDtSeconds) || rawFrameDtSeconds <= 0.0) {
            out.interpolationAlpha = accumulator_ / config_.fixedStepSeconds;
            return out;
        }

        double dt = rawFrameDtSeconds;
        if (dt > config_.maxFrameDtSeconds) {
            dt = config_.maxFrameDtSeconds;
            out.droppedTime = true;
        }
        out.clampedDtSeconds = dt;
        accumulator_ += dt;

        int steps = 0;
        while (accumulator_ + 1e-12 >= config_.fixedStepSeconds && steps < config_.maxStepsPerFrame) {
            accumulator_ -= config_.fixedStepSeconds;
            if (accumulator_ < 0.0) accumulator_ = 0.0;
            simTimeSeconds_ += config_.fixedStepSeconds;
            totalFixedSteps_ += 1;
            steps += 1;
        }
        if (accumulator_ >= config_.fixedStepSeconds) {
            // Hit maxStepsPerFrame cap: drop remaining backlog to prevent spiral of death.
            accumulator_ = 0.0;
            out.droppedTime = true;
        }

        out.stepsToRun = steps;
        out.interpolationAlpha = accumulator_ / config_.fixedStepSeconds;
        return out;
    }

private:
    ClockConfig config_{};
    double accumulator_ = 0.0;
    double simTimeSeconds_ = 0.0;
    std::uint64_t totalFixedSteps_ = 0;
    bool paused_ = false;
    bool focused_ = true;
};

inline float interpolateScalar(float prev, float curr, double alpha) noexcept {
    if (!std::isfinite(prev) || !std::isfinite(curr)) {
        return std::isfinite(curr) ? curr : (std::isfinite(prev) ? prev : 0.0f);
    }
    const double t = (std::isnan(alpha) || alpha < 0.0) ? 0.0 : (alpha > 1.0 ? 1.0 : alpha);
    return static_cast<float>(static_cast<double>(prev) + (static_cast<double>(curr) - static_cast<double>(prev)) * t);
}

inline float interpolateAngleRad(float prevRad, float currRad, double alpha) noexcept {
    if (!std::isfinite(prevRad) || !std::isfinite(currRad)) {
        return std::isfinite(currRad) ? currRad : (std::isfinite(prevRad) ? prevRad : 0.0f);
    }
    const double t = (std::isnan(alpha) || alpha < 0.0) ? 0.0 : (alpha > 1.0 ? 1.0 : alpha);
    double diff = std::remainder(
        static_cast<double>(currRad) - static_cast<double>(prevRad),
        2.0 * kPi);
    return static_cast<float>(static_cast<double>(prevRad) + diff * t);
}

} // namespace pp::app
