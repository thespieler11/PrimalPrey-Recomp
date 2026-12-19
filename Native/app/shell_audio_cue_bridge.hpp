#pragma once

#include "app/shell_session_driver.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pp::app {

// Thin, audio-agnostic cue event bridge for audio layers (e.g. Native/audio/*).
// Maps M5 shell state transitions, menu navigation/confirm/cancel edges,
// settings apply/revert, and loading stage/failure events into structured cues
// without coupling to any audio backend or Win32 headers.

enum class ShellAudioCueId : std::uint8_t {
    None = 0,
    MenuMove = 1,
    MenuConfirm = 2,
    MenuCancel = 3,
    StateEnterMainMenu = 4,
    StateEnterBriefing = 5,
    StateEnterLoading = 6,
    StateEnterLiveHunt = 7,
    StateEnterPauseMenu = 8,
    StateEnterTrophySummary = 9,
    StateEnterExiting = 10,
    SettingsOpened = 11,
    SettingsClosed = 12,
    SettingsApplied = 13,
    SettingsReverted = 14,
    LoadStageAdvanced = 15,
    LoadCompleted = 16,
    LoadFailed = 17,
    HuntRestarted = 18,
};

inline const char* shellAudioCueName(ShellAudioCueId id) noexcept {
    switch (id) {
        case ShellAudioCueId::None: return "None";
        case ShellAudioCueId::MenuMove: return "MenuMove";
        case ShellAudioCueId::MenuConfirm: return "MenuConfirm";
        case ShellAudioCueId::MenuCancel: return "MenuCancel";
        case ShellAudioCueId::StateEnterMainMenu: return "StateEnterMainMenu";
        case ShellAudioCueId::StateEnterBriefing: return "StateEnterBriefing";
        case ShellAudioCueId::StateEnterLoading: return "StateEnterLoading";
        case ShellAudioCueId::StateEnterLiveHunt: return "StateEnterLiveHunt";
        case ShellAudioCueId::StateEnterPauseMenu: return "StateEnterPauseMenu";
        case ShellAudioCueId::StateEnterTrophySummary: return "StateEnterTrophySummary";
        case ShellAudioCueId::StateEnterExiting: return "StateEnterExiting";
        case ShellAudioCueId::SettingsOpened: return "SettingsOpened";
        case ShellAudioCueId::SettingsClosed: return "SettingsClosed";
        case ShellAudioCueId::SettingsApplied: return "SettingsApplied";
        case ShellAudioCueId::SettingsReverted: return "SettingsReverted";
        case ShellAudioCueId::LoadStageAdvanced: return "LoadStageAdvanced";
        case ShellAudioCueId::LoadCompleted: return "LoadCompleted";
        case ShellAudioCueId::LoadFailed: return "LoadFailed";
        case ShellAudioCueId::HuntRestarted: return "HuntRestarted";
    }
    return "None";
}

inline ShellAudioCueId audioCueForEnteringState(AppState state) noexcept {
    switch (state) {
        case AppState::MainMenu: return ShellAudioCueId::StateEnterMainMenu;
        case AppState::ContractBriefing: return ShellAudioCueId::StateEnterBriefing;
        case AppState::Loading: return ShellAudioCueId::StateEnterLoading;
        case AppState::LiveHunt: return ShellAudioCueId::StateEnterLiveHunt;
        case AppState::PauseMenu: return ShellAudioCueId::StateEnterPauseMenu;
        case AppState::TrophySummary: return ShellAudioCueId::StateEnterTrophySummary;
        case AppState::Exiting: return ShellAudioCueId::StateEnterExiting;
    }
    return ShellAudioCueId::None;
}

struct ShellAudioCueEvent {
    ShellAudioCueId id = ShellAudioCueId::None;
    AppState state = AppState::MainMenu;
    LoadStage loadStage = LoadStage::Idle;
    std::string detail;
};

struct ShellAudioCueTracker {
    AppState lastState = AppState::MainMenu;
    bool lastSettingsOpen = false;
    int lastSelectedMenuIndex = -1;
    LoadStage lastLoadStage = LoadStage::Idle;
    std::string lastLoadError;
    bool initialized = false;

    void reset(const ShellSessionDriver& driver) {
        lastState = driver.controller().shell().router().state();
        lastSettingsOpen = driver.controller().isSettingsOpen();
        lastSelectedMenuIndex = driver.controller().menu().selectedIndex();
        lastLoadStage = driver.loader().stage();
        lastLoadError = driver.loader().error();
        initialized = true;
    }

    // Collects audio cues from a completed ShellSessionStepReport and current driver state.
    std::vector<ShellAudioCueEvent> collect(const ShellSessionDriver& driver,
                                            const ShellSessionStepReport& step) {
        std::vector<ShellAudioCueEvent> events;
        if (!initialized) {
            reset(driver);
            return events;
        }

        const AppState curState = driver.controller().shell().router().state();
        const bool curSettingsOpen = driver.controller().isSettingsOpen();
        const int curSelectedIndex = driver.controller().menu().selectedIndex();
        const LoadStage curLoadStage = driver.loader().stage();
        const auto isBlank = [](const std::string& s) noexcept {
            for (const char ch : s) {
                if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '\v' && ch != '\f') {
                    return false;
                }
            }
            return true;
        };
        std::string curLoadError = !isBlank(step.loadStatus.error)
            ? step.loadStatus.error
            : driver.loader().error();
        if (isBlank(curLoadError) && curLoadStage == LoadStage::Failed) {
            curLoadError = driver.controller().shell().router().lastError();
        }

        // Menu navigation edges.
        if (curState == lastState &&
            curSettingsOpen == lastSettingsOpen &&
            curSelectedIndex != lastSelectedMenuIndex &&
            curSelectedIndex >= 0) {
            events.push_back(ShellAudioCueEvent{
                ShellAudioCueId::MenuMove,
                curState,
                curLoadStage,
                {},
            });
        }
        if (!step.controller.activatedItemId.empty()) {
            events.push_back(ShellAudioCueEvent{
                ShellAudioCueId::MenuConfirm,
                curState,
                curLoadStage,
                step.controller.activatedItemId,
            });
        }
        if (step.controller.cancelled) {
            events.push_back(ShellAudioCueEvent{
                ShellAudioCueId::MenuCancel,
                curState,
                curLoadStage,
                {},
            });
        }

        // Settings overlay open/close edges.
        if (!lastSettingsOpen && curSettingsOpen) {
            events.push_back(ShellAudioCueEvent{
                ShellAudioCueId::SettingsOpened,
                curState,
                curLoadStage,
                {},
            });
        } else if (lastSettingsOpen && !curSettingsOpen) {
            events.push_back(ShellAudioCueEvent{
                ShellAudioCueId::SettingsClosed,
                curState,
                curLoadStage,
                {},
            });
        }

        // State transition cue.
        if (curState != lastState) {
            events.push_back(ShellAudioCueEvent{
                audioCueForEnteringState(curState),
                curState,
                curLoadStage,
                appStateName(curState),
            });
            if (curState == AppState::Loading) {
                const auto& history = driver.controller().shell().router().history();
                if (!history.empty() && history.back().event == RouterEventKind::RestartHunt) {
                    ShellAudioCueEvent restartCue = makeHuntRestartedCue(
                        curState,
                        driver.controller().shell().router().selectedContract().contractId);
                    restartCue.loadStage = curLoadStage;
                    events.push_back(std::move(restartCue));
                }
            }
        }

        // Loading stage/completion/failure transitions.
        if (curLoadStage != lastLoadStage) {
            if (curLoadStage == LoadStage::Completed) {
                events.push_back(ShellAudioCueEvent{
                    ShellAudioCueId::LoadCompleted,
                    curState,
                    curLoadStage,
                    "Load complete",
                });
            } else if (curLoadStage == LoadStage::Failed) {
                events.push_back(ShellAudioCueEvent{
                    ShellAudioCueId::LoadFailed,
                    curState,
                    curLoadStage,
                    curLoadError,
                });
            } else if (curLoadStage != LoadStage::Idle) {
                events.push_back(ShellAudioCueEvent{
                    ShellAudioCueId::LoadStageAdvanced,
                    curState,
                    curLoadStage,
                    loadStageName(curLoadStage),
                });
            }
        } else if (curLoadStage == LoadStage::Failed && curLoadError != lastLoadError) {
            events.push_back(ShellAudioCueEvent{
                ShellAudioCueId::LoadFailed,
                curState,
                curLoadStage,
                curLoadError,
            });
        }

        lastState = curState;
        lastSettingsOpen = curSettingsOpen;
        lastSelectedMenuIndex = curSelectedIndex;
        lastLoadStage = curLoadStage;
        lastLoadError = curLoadError;
        return events;
    }

    static ShellAudioCueEvent makeSettingsAppliedCue(AppState state, std::string detail = {}) {
        return ShellAudioCueEvent{
            ShellAudioCueId::SettingsApplied,
            state,
            LoadStage::Idle,
            std::move(detail),
        };
    }

    static ShellAudioCueEvent makeSettingsRevertedCue(AppState state, std::string detail = {}) {
        return ShellAudioCueEvent{
            ShellAudioCueId::SettingsReverted,
            state,
            LoadStage::Idle,
            std::move(detail),
        };
    }

    static ShellAudioCueEvent makeHuntRestartedCue(AppState state = AppState::Loading,
                                                   std::string detail = {}) {
        return ShellAudioCueEvent{
            ShellAudioCueId::HuntRestarted,
            state,
            LoadStage::ZoneGeometry,
            std::move(detail),
        };
    }

    // Optional bounded cue history buffer for deterministic test/debug diagnostics.
    // Set maxHistory > 0 (via setMaxHistory) to automatically record collected cues.
    void setMaxHistory(std::size_t maxEntries) noexcept {
        maxHistory_ = maxEntries;
        trimHistory();
    }

    std::size_t maxHistory() const noexcept { return maxHistory_; }
    const std::vector<ShellAudioCueEvent>& history() const noexcept { return history_; }
    void clearHistory() noexcept { history_.clear(); }

    void recordHistory(const std::vector<ShellAudioCueEvent>& events) {
        if (maxHistory_ == 0 || events.empty()) {
            return;
        }
        if (events.size() >= maxHistory_) {
            history_.clear();
            const std::size_t start = events.size() - maxHistory_;
            history_.insert(history_.end(),
                            events.begin() + static_cast<std::ptrdiff_t>(start),
                            events.end());
            return;
        }
        if (history_.size() + events.size() > maxHistory_) {
            const std::size_t drop = history_.size() + events.size() - maxHistory_;
            history_.erase(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(drop));
        }
        for (const auto& ev : events) {
            history_.push_back(ev);
        }
    }

    std::vector<ShellAudioCueEvent> collectAndRecord(const ShellSessionDriver& driver,
                                                     const ShellSessionStepReport& step) {
        std::vector<ShellAudioCueEvent> events = collect(driver, step);
        recordHistory(events);
        return events;
    }

private:
    void trimHistory() noexcept {
        if (maxHistory_ == 0) {
            history_.clear();
            return;
        }
        if (history_.size() > maxHistory_) {
            const std::size_t drop = history_.size() - maxHistory_;
            history_.erase(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(drop));
        }
    }

    std::size_t maxHistory_ = 0;
    std::vector<ShellAudioCueEvent> history_{};
};

// Formats a sequence of audio cue events into a compact single-line string
// (e.g. "MenuConfirm(start_hunt) -> StateEnterLoading -> LoadCompleted").
inline std::string formatShellAudioCueHistory(const std::vector<ShellAudioCueEvent>& events,
                                              bool includeDetail = true) {
    std::string out;
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (i > 0) {
            out += " -> ";
        }
        out += shellAudioCueName(events[i].id);
        if (includeDetail && !events[i].detail.empty()) {
            out.push_back('(');
            out += events[i].detail;
            out.push_back(')');
        }
    }
    return out;
}

} // namespace pp::app
