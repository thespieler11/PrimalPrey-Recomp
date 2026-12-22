#pragma once

#include "app/authentic_ui_layout.hpp"
#include "app/frame_limiter.hpp"
#include "app/shell_host_entry.hpp"
#include "app/shell_hud_bridge.hpp"
#include "app/shell_session_driver.hpp"
#include "app/win32_display.hpp"
#include "app/win32_window_pump.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace pp::app {

// Portable M5 Win32 host loop contract combining:
//   - ShellHostSession (CLI parsing, INI load/save, Missions.sss catalog)
//   - ShellSessionDriver (ShellController + SettingsMenuModel + LoadingCoordinator)
//   - Win32WindowPump (keyboard/mouse/raw-input + lifecycle messages)
//   - FrameLimiter (60/120/144/240 Hz hybrid sleep/spin pacing decisions)
//
// Core message dispatch and frame stepping remain completely portable and
// unit-testable without creating a visible OS window; OS message pumping and
// high-resolution frame sleep/spin are guarded under _WIN32.

struct Win32HostFrameReport {
    bool shouldQuit = false;
    bool displayResized = false;
    bool displayChanged = false;
    bool dpiChanged = false;
    std::int32_t prevClientWidth = 0;
    std::int32_t prevClientHeight = 0;
    std::int32_t clientWidth = 0;
    std::int32_t clientHeight = 0;
    std::int32_t displayChangeWidth = 0;
    std::int32_t displayChangeHeight = 0;
    std::int32_t prevDpi = 0;
    std::int32_t dpiX = 0;
    std::int32_t dpiY = 0;
    ShellSessionStepReport session{};
    FramePaceDecision pace{};
};

// Formats concise single-line Win32 frame profiling telemetry (pace budget,
// resize/display-change flags, and quit state) for host logging.
inline std::string formatWin32HostFrameReport(const Win32HostFrameReport& report) {
    char buf[256];
    std::string pacePart;
    if (!report.pace.active) {
        pacePart = "pace=off";
    } else if (report.pace.overBudget) {
        const double elapsedMs =
            (std::isfinite(report.pace.elapsedSeconds) && report.pace.elapsedSeconds > 0.0)
                ? report.pace.elapsedSeconds * 1000.0
                : 0.0;
        const double targetMs =
            (std::isfinite(report.pace.targetFrameSeconds) && report.pace.targetFrameSeconds > 0.0)
                ? report.pace.targetFrameSeconds * 1000.0
                : 0.0;
        const double overMs = elapsedMs > targetMs ? (elapsedMs - targetMs) : 0.0;
        std::snprintf(
            buf,
            sizeof(buf),
            "pace=OVER(elapsed=%.2fms,target=%.2fms,over=%.2fms)",
            elapsedMs,
            targetMs,
            overMs);
        pacePart = buf;
    } else {
        const double remMs =
            (std::isfinite(report.pace.remainingSeconds) && report.pace.remainingSeconds > 0.0)
                ? report.pace.remainingSeconds * 1000.0
                : 0.0;
        const double sleepMs =
            (std::isfinite(report.pace.sleepSeconds) && report.pace.sleepSeconds > 0.0)
                ? report.pace.sleepSeconds * 1000.0
                : 0.0;
        std::snprintf(
            buf,
            sizeof(buf),
            "pace=ok(rem=%.2fms,sleep=%.2fms)",
            remMs,
            sleepMs);
        pacePart = buf;
    }

    std::string dispPart;
    if (report.displayResized) {
        if (report.prevClientWidth > 0 && report.prevClientHeight > 0 &&
            (report.prevClientWidth != report.clientWidth ||
             report.prevClientHeight != report.clientHeight)) {
            std::snprintf(
                buf,
                sizeof(buf),
                "resized=%dx%d(from %dx%d)",
                report.clientWidth,
                report.clientHeight,
                report.prevClientWidth,
                report.prevClientHeight);
        } else {
            std::snprintf(buf, sizeof(buf), "resized=%dx%d", report.clientWidth, report.clientHeight);
        }
        dispPart = buf;
    }
    if (report.displayChanged) {
        if (!dispPart.empty()) {
            dispPart.push_back(' ');
        }
        if (report.displayChangeWidth > 0 && report.displayChangeHeight > 0) {
            std::snprintf(
                buf,
                sizeof(buf),
                "displayChanged=1(%dx%d)",
                report.displayChangeWidth,
                report.displayChangeHeight);
            dispPart += buf;
        } else {
            dispPart += "displayChanged=1";
        }
    }
    if (report.dpiChanged && (report.dpiX > 0 || report.dpiY > 0)) {
        const std::int32_t effDpi = (report.dpiX > 0) ? report.dpiX : report.dpiY;
        if (!dispPart.empty()) {
            dispPart.push_back(' ');
        }
        const float scale = dpiScaleFactor(effDpi);
        if (report.prevDpi > 0 && report.prevDpi != effDpi) {
            std::snprintf(
                buf,
                sizeof(buf),
                "dpi=%d(from %d,scale=%.2f)",
                effDpi,
                report.prevDpi,
                scale);
        } else {
            std::snprintf(buf, sizeof(buf), "dpi=%d(scale=%.2f)", effDpi, scale);
        }
        dispPart += buf;
    }

    std::string out = pacePart;
    if (!dispPart.empty()) {
        out.push_back(' ');
        out += dispPart;
    }
    if (report.shouldQuit) {
        out += " quit=1";
    }
    return out;
}

struct Win32FrameBudgetStats {
    static constexpr std::size_t kStateBucketCount = 7;
    static constexpr std::size_t kRecentWindowSize = 64;

    struct StateBucket {
        std::uint64_t pacedFrames = 0;
        std::uint64_t overBudgetFrames = 0;
        double maxElapsedSeconds = 0.0;
    };

    std::uint64_t totalFrames = 0;
    std::uint64_t pacedFrames = 0;
    std::uint64_t overBudgetFrames = 0;
    double lastElapsedSeconds = 0.0;
    double maxElapsedSeconds = 0.0;
    double maxOverBudgetSeconds = 0.0;
    std::array<StateBucket, kStateBucketCount> byState{};
    std::array<double, kRecentWindowSize> recentElapsedSeconds{};
    std::size_t recentCount = 0;
    std::size_t recentCursor = 0;

    void reset() noexcept { *this = Win32FrameBudgetStats{}; }

    void record(const FramePaceDecision& decision) noexcept {
        ++totalFrames;
        const double safeElapsed =
            (std::isfinite(decision.elapsedSeconds) && decision.elapsedSeconds > 0.0)
                ? decision.elapsedSeconds
                : 0.0;
        const double safeTarget =
            (std::isfinite(decision.targetFrameSeconds) && decision.targetFrameSeconds > 0.0)
                ? decision.targetFrameSeconds
                : 0.0;
        lastElapsedSeconds = safeElapsed;
        if (safeElapsed > maxElapsedSeconds) {
            maxElapsedSeconds = safeElapsed;
        }
        recentElapsedSeconds[recentCursor] = safeElapsed;
        recentCursor = (recentCursor + 1) % kRecentWindowSize;
        if (recentCount < kRecentWindowSize) {
            ++recentCount;
        }
        if (!decision.active) {
            return;
        }
        ++pacedFrames;
        if (decision.overBudget) {
            ++overBudgetFrames;
            const double over = safeElapsed - safeTarget;
            if (over > maxOverBudgetSeconds) {
                maxOverBudgetSeconds = over;
            }
        }
    }

    void record(const FramePaceDecision& decision, AppState state) noexcept {
        record(decision);
        const std::size_t idx = static_cast<std::size_t>(state);
        if (idx >= kStateBucketCount || !decision.active) {
            return;
        }
        const double safeElapsed =
            (std::isfinite(decision.elapsedSeconds) && decision.elapsedSeconds > 0.0)
                ? decision.elapsedSeconds
                : 0.0;
        StateBucket& bucket = byState[idx];
        ++bucket.pacedFrames;
        if (safeElapsed > bucket.maxElapsedSeconds) {
            bucket.maxElapsedSeconds = safeElapsed;
        }
        if (decision.overBudget) {
            ++bucket.overBudgetFrames;
        }
    }

    StateBucket stateStats(AppState state) const noexcept {
        const std::size_t idx = static_cast<std::size_t>(state);
        if (idx >= kStateBucketCount) {
            return StateBucket{};
        }
        return byState[idx];
    }

    double worstRecentElapsedSeconds() const noexcept {
        double worst = 0.0;
        for (std::size_t i = 0; i < recentCount; ++i) {
            if (recentElapsedSeconds[i] > worst) {
                worst = recentElapsedSeconds[i];
            }
        }
        return worst;
    }

    double recentPercentileElapsedSeconds(double percentile) const noexcept {
        if (recentCount == 0 || std::isnan(percentile)) {
            return 0.0;
        }
        const double clamped = percentile < 0.0 ? 0.0 : (percentile > 1.0 ? 1.0 : percentile);
        std::array<double, kRecentWindowSize> sorted{};
        for (std::size_t i = 0; i < recentCount; ++i) {
            sorted[i] = recentElapsedSeconds[i];
        }
        std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(recentCount));
        const std::size_t rank = static_cast<std::size_t>(
            clamped * static_cast<double>(recentCount - 1) + 0.5);
        return sorted[rank < recentCount ? rank : (recentCount - 1)];
    }

    double overBudgetRatio() const noexcept {
        if (pacedFrames == 0) {
            return 0.0;
        }
        return static_cast<double>(overBudgetFrames) / static_cast<double>(pacedFrames);
    }
};

// Formats rolling frame-budget spike telemetry for 60/120/144/240 Hz verification logs.
inline std::string formatWin32FrameBudgetStats(const Win32FrameBudgetStats& stats) {
    if (stats.pacedFrames == 0) {
        return "budget=off";
    }
    char buf[224];
    std::snprintf(
        buf,
        sizeof(buf),
        "budget=%llu/%llu(%.1f%%) max=%.2fms maxOver=%.2fms p95=%.2fms",
        static_cast<unsigned long long>(stats.overBudgetFrames),
        static_cast<unsigned long long>(stats.pacedFrames),
        stats.overBudgetRatio() * 100.0,
        stats.maxElapsedSeconds * 1000.0,
        stats.maxOverBudgetSeconds * 1000.0,
        stats.recentPercentileElapsedSeconds(0.95) * 1000.0);
    return buf;
}

// Formats per-state frame budget counts so LiveHunt spikes are separated from Loading frames.
inline std::string formatWin32StateBudgetBreakdown(const Win32FrameBudgetStats& stats) {
    std::string out;
    char buf[96];
    for (std::size_t i = 0; i < Win32FrameBudgetStats::kStateBucketCount; ++i) {
        const auto& bucket = stats.byState[i];
        if (bucket.pacedFrames == 0) {
            continue;
        }
        if (!out.empty()) {
            out += " ";
        }
        std::snprintf(
            buf,
            sizeof(buf),
            "%s=%llu/%llu(max=%.2fms)",
            appStateName(static_cast<AppState>(i)),
            static_cast<unsigned long long>(bucket.overBudgetFrames),
            static_cast<unsigned long long>(bucket.pacedFrames),
            bucket.maxElapsedSeconds * 1000.0);
        out += buf;
    }
    return out.empty() ? std::string("none") : out;
}

class AppShellWin32Host {
public:
    AppShellWin32Host() = default;

    ShellHostSession& hostSession() noexcept { return hostSession_; }
    const ShellHostSession& hostSession() const noexcept { return hostSession_; }

    ShellSessionDriver& driver() noexcept { return driver_; }
    const ShellSessionDriver& driver() const noexcept { return driver_; }

    Win32WindowPump& windowPump() noexcept { return windowPump_; }
    const Win32WindowPump& windowPump() const noexcept { return windowPump_; }

    FrameLimiter& frameLimiter() noexcept { return hostSession_.frameLimiter; }
    const FrameLimiter& frameLimiter() const noexcept { return hostSession_.frameLimiter; }

    const Win32FrameBudgetStats& budgetStats() const noexcept { return budgetStats_; }
    void resetBudgetStats() noexcept { budgetStats_.reset(); }
    void recordFrameBudget(const FramePaceDecision& pace, AppState state) noexcept {
        budgetStats_.record(pace, state);
    }

    // Transfers coalesced resize/display/DPI transition flags into report and clears them.
    void consumePendingWindowEvents(Win32HostFrameReport& report) noexcept {
        report.displayResized = pendingResize_;
        report.displayChanged = pendingDisplayChange_;
        report.dpiChanged = pendingDpiChange_;
        report.prevClientWidth = pendingPrevWidth_;
        report.prevClientHeight = pendingPrevHeight_;
        report.clientWidth = lastClientWidth_;
        report.clientHeight = lastClientHeight_;
        report.displayChangeWidth = pendingDisplayChangeWidth_;
        report.displayChangeHeight = pendingDisplayChangeHeight_;
        report.prevDpi = pendingPrevDpi_;
        report.dpiX = pendingDpiX_;
        report.dpiY = pendingDpiY_;
        pendingResize_ = false;
        pendingDisplayChange_ = false;
        pendingDpiChange_ = false;
        pendingPrevWidth_ = 0;
        pendingPrevHeight_ = 0;
        pendingDisplayChangeWidth_ = 0;
        pendingDisplayChangeHeight_ = 0;
        pendingPrevDpi_ = 0;
        pendingDpiX_ = 0;
        pendingDpiY_ = 0;
    }

    std::int32_t windowDpi() const noexcept { return windowDpi_; }
    float windowDpiScale() const noexcept { return dpiScaleFactor(windowDpi_); }
    bool isMinimized() const noexcept { return minimized_; }

    bool isInitialized() const noexcept { return initialized_; }
    const std::string& startupSummary() const noexcept {
        return hostSession_.startup.startupSummary;
    }
    const std::string& homeDir() const noexcept {
        return hostSession_.startup.homeDir;
    }
    bool startPlay() const noexcept {
        return hostSession_.startup.startPlay;
    }

    ShellHudViewState buildOverlayViewState(
        PromptDeviceFamily promptDevice = PromptDeviceFamily::KeyboardMouse) const {
        return buildShellHudViewState(driver_, promptDevice);
    }

    std::string formatOverlaySummary(
        PromptDeviceFamily promptDevice = PromptDeviceFamily::KeyboardMouse) const {
        const ShellHudViewState view = buildOverlayViewState(promptDevice);
        if (view.hasActivePause && view.settingsOpen) {
            const std::string footer = !view.pauseSettingsFooterText.empty()
                ? view.pauseSettingsFooterText
                : formatPauseSettingsFooter(view);
            std::string out = appStateName(view.state);
            const std::string_view title = trimPromptAscii(view.pause.contractTitle);
            const std::string_view elapsed = trimPromptAscii(view.pause.elapsedText);
            const std::string_view headline = !title.empty() ? title : elapsed;
            if (!headline.empty()) {
                out += " | ";
                out += headline;
            }
            if (!footer.empty()) {
                out += " | ";
                out += footer;
            }
            return out;
        }
        return formatShellHudOverlaySummary(view);
    }

    // Emits a single-line host status snapshot combining startupSummary() (when set)
    // and formatShellHudOverlaySummary(view) for Win32 host logging/reporting.
    std::string formatFrameStatusSnapshot(
        PromptDeviceFamily promptDevice = PromptDeviceFamily::KeyboardMouse) const {
        const std::string overlay = formatOverlaySummary(promptDevice);
        if (hostSession_.startup.startupSummary.empty()) {
            return overlay;
        }
        return hostSession_.startup.startupSummary + " || " + overlay;
    }

    // Formats rolling frame-budget stats together with per-state breakdown
    // for easy post-hunt logging or shutdown dumps.
    std::string formatBudgetSummary() const {
        if (budgetStats_.pacedFrames == 0) {
            return "budget=off";
        }
        return formatWin32FrameBudgetStats(budgetStats_) + " [" +
               formatWin32StateBudgetBreakdown(budgetStats_) + "]";
    }

    // Formats a concise teardown summary line combining saved-settings status,
    // the final frame-budget summary, and the canonical display summary line.
    std::string formatShutdownSummary(bool savedSettings, bool persistRequested) const {
        const char* settingsState = "skipped";
        if (persistRequested && !hostSession_.startup.settingsPath.empty()) {
            settingsState = savedSettings ? "saved" : "failed";
        }
        return std::string("shutdown settings=") + settingsState + " " +
               formatBudgetSummary() + " " +
               formatDisplaySummaryLine(driver_.controller().shell().display());
    }

    const std::string& lastShutdownSummary() const noexcept {
        return lastShutdownSummary_;
    }

    // Combines formatWin32HostFrameReport(report), rolling frame-budget stats,
    // canonical display summary, and formatFrameStatusSnapshot() into a concise
    // single-line log entry.
    std::string formatFrameDiagnostics(
        const Win32HostFrameReport& report,
        PromptDeviceFamily promptDevice = PromptDeviceFamily::KeyboardMouse) const {
        return formatWin32HostFrameReport(report) + " " +
               formatWin32FrameBudgetStats(budgetStats_) + " " +
               formatDisplaySummaryLine(driver_.controller().shell().display()) + " | " +
               formatFrameStatusSnapshot(promptDevice);
    }

    bool shouldQuit() const noexcept {
        return closeRequested_ || driver_.controller().shell().router().isExiting();
    }

    ShellHostStartupResult startup(int argc, const char* const* argv) {
        const ShellHostStartupResult res = initializeShellHost(hostSession_, argc, argv);
        pendingResize_ = false;
        pendingDisplayChange_ = false;
        pendingDpiChange_ = false;
        pendingPrevWidth_ = 0;
        pendingPrevHeight_ = 0;
        pendingDisplayChangeWidth_ = 0;
        pendingDisplayChangeHeight_ = 0;
        pendingPrevDpi_ = 0;
        pendingDpiX_ = 0;
        pendingDpiY_ = 0;
        if (!res.ok || res.exitEarly) {
            initialized_ = false;
            return res;
        }
        // Reset driver and transient window state so repeated startup -> shutdown -> startup
        // cycles always start cleanly from MainMenu with shouldQuit() == false.
        driver_.reset();
        windowPump_.clearTransientState();
        applySettings(driver_.controller().shell(), hostSession_.settings);
        driver_.controller().setCatalog(hostSession_.controller.catalog());
        if (hostSession_.startup.selectedInitialContract) {
            driver_.controller().selectCatalogContractById(hostSession_.cli.initialContractId);
        }
        driver_.syncSettingsFromShell();
        hostSession_.frameLimiter.configureFromDisplay(
            driver_.controller().shell().display(),
            hostSession_.startup.effectiveFpsCap);
        closeRequested_ = false;
        minimized_ = false;
        lastClientWidth_ = 0;
        lastClientHeight_ = 0;
        windowDpi_ = kWin32DefaultDpi;
        budgetStats_.reset();
        lastShutdownSummary_.clear();
        initialized_ = true;
        return res;
    }

    bool shutdown(bool persistSettings = true) {
#ifdef _WIN32
        windowPump_.detachRawMouse();
#endif
        windowPump_.clearTransientState();
        // Sync live driver settings back to hostSession_ before persistence.
        applySettings(hostSession_.controller.shell(), captureSettings(driver_.controller().shell()));
        const bool saved = shutdownShellHost(hostSession_, persistSettings);
        lastShutdownSummary_ = formatShutdownSummary(saved, persistSettings);
        if (!driver_.controller().shell().router().isExiting()) {
            driver_.controller().shell().router().requestExit();
        }
        driver_.controller().syncAfterExternalTransition();
        initialized_ = false;
        return saved;
    }

    void syncFrameLimiterFromDisplay() noexcept {
        hostSession_.frameLimiter.configureFromDisplay(
            driver_.controller().shell().display(),
            hostSession_.startup.effectiveFpsCap);
    }

    CanvasViewport640x480 canvasViewport() const noexcept {
        if (lastClientWidth_ > 0 && lastClientHeight_ > 0) {
            return computeCanvasViewport640x480(lastClientWidth_, lastClientHeight_);
        }
        const DisplayConfig& d = driver_.controller().shell().display();
        return computeCanvasViewport640x480(d.width, d.height);
    }

    HudScaleTransform hudScaleTransform() const noexcept {
        if (lastClientWidth_ > 0 && lastClientHeight_ > 0) {
            return computeHudScaleTransform(lastClientWidth_, lastClientHeight_);
        }
        const DisplayConfig& d = driver_.controller().shell().display();
        return computeHudScaleTransform(d.width, d.height);
    }

    bool applyWorkingSettings() noexcept {
        const bool changed = driver_.applySettings(
            &hostSession_.frameLimiter,
            hostSession_.startup.effectiveFpsCap);
        hostSession_.settings = captureSettings(driver_.controller().shell());
        return changed;
    }

    // Dispatches a single Win32 message into input accumulation and host lifecycle state.
    WindowPumpResult dispatchWindowMessage(std::uint32_t msg,
                                           std::uintptr_t wParam,
                                           std::intptr_t lParam) noexcept {
        // Intercept Alt+Enter and pass through Alt+Tab / Alt+Space / Alt+Esc
        // without leaking AppKey::Enter / Tab / Space / Escape into gameplay or
        // menu input, matching AppShellGameLoopHooks and Win32WindowAdapter.
        if ((msg == win32_msg::kSysKeyDown || msg == win32_msg::kSysKeyUp) &&
            (static_cast<std::uintptr_t>(lParam) & (static_cast<std::uintptr_t>(1) << 29)) != 0u) {
            if (wParam == 0x0Du /* VK_RETURN */) {
                WindowPumpResult res{};
                res.handled = true;
                return res;
            }
            if (wParam == 0x09u /* VK_TAB */ ||
                wParam == 0x20u /* VK_SPACE */ ||
                wParam == 0x1Bu /* VK_ESCAPE */) {
                return WindowPumpResult{};
            }
        }

        const WindowPumpResult res = windowPump_.dispatchMessage(msg, wParam, lParam);

        if (res.closeRequested || res.destroyReceived) {
            closeRequested_ = true;
            windowPump_.clearTransientState();
            if (!driver_.controller().shell().router().isExiting()) {
                driver_.controller().shell().router().requestExit();
            }
            driver_.controller().syncAfterExternalTransition();
        } else if (closeRequested_) {
            windowPump_.accumulator().handleMessage(win32_msg::kKillFocus, 0, 0);
            windowPump_.clearTransientState();
        }

        if (res.sizeChanged) {
            if (res.minimized || res.width <= 0 || res.height <= 0) {
                minimized_ = true;
                windowPump_.clearTransientState();
            } else if (!closeRequested_) {
                minimized_ = false;
                DisplayConfig cfg = driver_.controller().shell().display();
                if (!pendingResize_) {
                    pendingPrevWidth_ = cfg.width;
                    pendingPrevHeight_ = cfg.height;
                }
                cfg.width = res.width;
                cfg.height = res.height;
                const DisplayConfig sanitized = sanitizeDisplayConfig(cfg);
                driver_.controller().shell().setDisplay(sanitized);
                lastClientWidth_ = sanitized.width;
                lastClientHeight_ = sanitized.height;
                pendingResize_ = true;
            }
        }

        if (res.displayChanged && !closeRequested_) {
            pendingDisplayChange_ = true;
            if (res.width > 0 && res.height > 0) {
                pendingDisplayChangeWidth_ = res.width;
                pendingDisplayChangeHeight_ = res.height;
            }
        }

        if (res.dpiChanged && !closeRequested_ && (res.dpiX > 0 || res.dpiY > 0)) {
            const std::int32_t effDpiX = (res.dpiX > 0) ? res.dpiX : res.dpiY;
            const std::int32_t effDpiY = (res.dpiY > 0) ? res.dpiY : res.dpiX;
            if (!pendingDpiChange_) {
                pendingPrevDpi_ = windowDpi_;
            }
            windowDpi_ = effDpiX;
            pendingDpiX_ = effDpiX;
            pendingDpiY_ = effDpiY;
            pendingDpiChange_ = true;
        }

        return res;
    }

    template <typename FixedStepFn>
    Win32HostFrameReport stepFrame(double rawFrameDtSeconds,
                                   double workElapsedSeconds,
                                   FixedStepFn&& onFixedStep,
                                   float zoomFactor = 1.0f,
                                   float externalZoomSensScale = 1.0f,
                                   int hoveredMenuIndex = -1,
                                   bool menuConfirmClick = false) {
        Win32HostFrameReport report{};
        consumePendingWindowEvents(report);

        RawFrameInput rawInput = windowPump_.consumeFrameInput();
        if (minimized_ || closeRequested_) {
            rawInput.focused = false;
        }
        report.session = driver_.advanceFrame(
            rawFrameDtSeconds,
            rawInput,
            static_cast<FixedStepFn&&>(onFixedStep),
            zoomFactor,
            externalZoomSensScale,
            hoveredMenuIndex,
            menuConfirmClick);

        report.pace = hostSession_.frameLimiter.evaluate(workElapsedSeconds);
        budgetStats_.record(report.pace, report.session.controller.stateAfter);
        report.shouldQuit = shouldQuit();
        return report;
    }

#ifdef _WIN32
    // Non-blocking Win32 message pump.
    // Set forwardToHost=false if your WndProc already calls dispatchWindowMessage().
    int pumpPendingMessages(HWND hwnd = nullptr, bool forwardToHost = true) noexcept {
        int pumped = 0;
        MSG msg{};
        while (PeekMessageW(&msg, hwnd, 0, 0, PM_REMOVE) != 0) {
            if (msg.message == WM_QUIT) {
                closeRequested_ = true;
                windowPump_.clearTransientState();
                if (!driver_.controller().shell().router().isExiting()) {
                    driver_.controller().shell().router().requestExit();
                }
                driver_.controller().syncAfterExternalTransition();
                ++pumped;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (forwardToHost) {
                dispatchWindowMessage(
                    static_cast<std::uint32_t>(msg.message),
                    static_cast<std::uintptr_t>(msg.wParam),
                    static_cast<std::intptr_t>(msg.lParam));
            }
            ++pumped;
        }
        return pumped;
    }

    // Applies hybrid sleep + QPC spin pacing for an active FramePaceDecision.
    static void paceFrame(const FramePaceDecision& decision) noexcept {
        if (!decision.active || decision.overBudget || decision.remainingSeconds <= 0.0) {
            return;
        }
        LARGE_INTEGER freq{};
        LARGE_INTEGER start{};
        if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) {
            return;
        }
        QueryPerformanceCounter(&start);

        if (decision.sleepSeconds >= 0.001) {
            const DWORD sleepMs = static_cast<DWORD>(decision.sleepSeconds * 1000.0);
            if (sleepMs > 0) {
                Sleep(sleepMs);
            }
        }

        const double targetTicks = decision.remainingSeconds * static_cast<double>(freq.QuadPart);
        LARGE_INTEGER now{};
        for (;;) {
            QueryPerformanceCounter(&now);
            const double elapsedTicks = static_cast<double>(now.QuadPart - start.QuadPart);
            if (elapsedTicks >= targetTicks) {
                break;
            }
            YieldProcessor();
        }
    }
#endif

private:
    ShellHostSession hostSession_{};
    ShellSessionDriver driver_{};
    Win32WindowPump windowPump_{};
    bool initialized_ = false;
    bool closeRequested_ = false;
    bool minimized_ = false;
    bool pendingResize_ = false;
    bool pendingDisplayChange_ = false;
    bool pendingDpiChange_ = false;
    std::int32_t pendingPrevWidth_ = 0;
    std::int32_t pendingPrevHeight_ = 0;
    std::int32_t lastClientWidth_ = 0;
    std::int32_t lastClientHeight_ = 0;
    std::int32_t pendingDisplayChangeWidth_ = 0;
    std::int32_t pendingDisplayChangeHeight_ = 0;
    std::int32_t windowDpi_ = kWin32DefaultDpi;
    std::int32_t pendingPrevDpi_ = 0;
    std::int32_t pendingDpiX_ = 0;
    std::int32_t pendingDpiY_ = 0;
    Win32FrameBudgetStats budgetStats_{};
    std::string lastShutdownSummary_{};
};

} // namespace pp::app
