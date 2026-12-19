#pragma once

#include "core/field_objectives.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace pp::app {

// Top-level application state machine for the playable M5 app shell.
//
// Original binary screen layout string references (_local_disasm/strings_gameplay.txt,
// SHA-256 4FE6AEB8...B6278):
//   - 0x005F0269: "layout s screen:mainmenu mainmenu.scr"
//   - 0x005F14E0: "layout s gameinfo screens.scr:missiondialog"
//   - 0x005F5FD4: "layout s screen:loading_screen screens.scr:loadingscreen"
//   - 0x005F108C: "layout s gameinfo screens.scr:trophydialog"
//   - 0x005F1250: "layout s gameinfo screens.scr:windialog"
//   - 0x005F0574: "quickexitmenu"

enum class AppState : std::uint8_t {
    MainMenu = 0,
    ContractBriefing = 1,
    Loading = 2,
    LiveHunt = 3,
    PauseMenu = 4,
    TrophySummary = 5,
    Exiting = 6,
};

enum class RouterEventKind : std::uint8_t {
    SelectContract = 0,
    BackToMenu = 1,
    StartLoad = 2,
    LoadComplete = 3,
    LoadFailed = 4,
    RequestPause = 5,
    Resume = 6,
    CompleteHunt = 7,
    RestartHunt = 8,
    QuitToMenu = 9,
    RequestExit = 10,
};

enum class TransitionResult : std::uint8_t {
    Ok = 0,
    IgnoredSameState = 1,
    InvalidTransition = 2,
    MissingContract = 3,
    TerminalState = 4,
};

struct ContractSelection {
    std::string contractId;
    std::string title;
    std::string zoneFile;
    std::string missionKey;
    std::int32_t missionIndex = -1;

    bool valid() const noexcept {
        return !contractId.empty() && !zoneFile.empty();
    }
};

struct TransitionRecord {
    AppState from = AppState::MainMenu;
    AppState to = AppState::MainMenu;
    RouterEventKind event = RouterEventKind::BackToMenu;
    double appTimeSeconds = 0.0;
};

struct RouterStepInfo {
    AppState state = AppState::MainMenu;
    bool stateChanged = false;
    bool shouldStepSim = false;
    bool releaseInputs = false;
};

inline const char* appStateName(AppState state) noexcept {
    switch (state) {
        case AppState::MainMenu: return "MainMenu";
        case AppState::ContractBriefing: return "ContractBriefing";
        case AppState::Loading: return "Loading";
        case AppState::LiveHunt: return "LiveHunt";
        case AppState::PauseMenu: return "PauseMenu";
        case AppState::TrophySummary: return "TrophySummary";
        case AppState::Exiting: return "Exiting";
    }
    return "Unknown";
}

// PLACEHOLDER: pending original binary parity
// Screen layout tag mapping references verified exe strings above for MainMenu,
// ContractBriefing, Loading, and TrophySummary; PauseMenu/LiveHunt/Exiting tags
// are native shell identifiers until pausemenu/hud script wiring is verified.
inline const char* appStateLayoutTag(AppState state) noexcept {
    switch (state) {
        case AppState::MainMenu: return "screen:mainmenu";
        case AppState::ContractBriefing: return "gameinfo:missiondialog";
        case AppState::Loading: return "screen:loading_screen";
        case AppState::LiveHunt: return "hud:live";
        case AppState::PauseMenu: return "menu:pause";
        case AppState::TrophySummary: return "gameinfo:trophydialog";
        case AppState::Exiting: return "quickexitmenu";
    }
    return "";
}

inline bool isAllowedTransition(AppState from, AppState to) noexcept {
    if (from == AppState::Exiting) {
        return false;
    }
    if (from == to) {
        return false;
    }
    switch (from) {
        case AppState::MainMenu:
            return to == AppState::ContractBriefing ||
                   to == AppState::Loading ||
                   to == AppState::Exiting;
        case AppState::ContractBriefing:
            return to == AppState::MainMenu ||
                   to == AppState::Loading ||
                   to == AppState::Exiting;
        case AppState::Loading:
            return to == AppState::LiveHunt ||
                   to == AppState::ContractBriefing ||
                   to == AppState::MainMenu ||
                   to == AppState::Exiting;
        case AppState::LiveHunt:
            return to == AppState::PauseMenu ||
                   to == AppState::TrophySummary ||
                   to == AppState::Loading ||
                   to == AppState::MainMenu ||
                   to == AppState::Exiting;
        case AppState::PauseMenu:
            return to == AppState::LiveHunt ||
                   to == AppState::Loading ||
                   to == AppState::TrophySummary ||
                   to == AppState::MainMenu ||
                   to == AppState::Exiting;
        case AppState::TrophySummary:
            return to == AppState::MainMenu ||
                   to == AppState::ContractBriefing ||
                   to == AppState::Loading ||
                   to == AppState::Exiting;
        case AppState::Exiting:
            return false;
    }
    return false;
}

class GameStateRouter {
public:
    static constexpr std::size_t kMaxHistory = 64;

    AppState state() const noexcept { return state_; }
    bool isExiting() const noexcept { return state_ == AppState::Exiting; }
    bool isPaused() const noexcept { return state_ == AppState::PauseMenu; }
    bool isInHunt() const noexcept { return state_ == AppState::LiveHunt; }
    bool focused() const noexcept { return focused_; }
    bool shouldStepSimulation() const noexcept {
        return state_ == AppState::LiveHunt && focused_;
    }

    double timeInStateSeconds() const noexcept { return timeInStateSeconds_; }
    double totalAppTimeSeconds() const noexcept { return totalAppTimeSeconds_; }
    std::uint64_t ticksInState() const noexcept { return ticksInState_; }
    float loadProgress() const noexcept { return loadProgress_; }

    const ContractSelection& selectedContract() const noexcept { return contract_; }
    const pp::HuntSummary& lastSummary() const noexcept { return lastSummary_; }
    bool hasSummary() const noexcept { return hasSummary_; }
    const std::string& lastError() const noexcept { return lastError_; }
    const std::vector<TransitionRecord>& history() const noexcept { return history_; }

    bool consumeInputRelease() noexcept {
        const bool pending = pendingInputRelease_;
        pendingInputRelease_ = false;
        return pending;
    }

    void setFocused(bool focused) noexcept {
        if (focused_ != focused) {
            focused_ = focused;
            if (!focused_) {
                pendingInputRelease_ = true;
            }
        }
    }

    void setLoadProgress(float progress) noexcept {
        if (!std::isfinite(progress) || progress < 0.0f) {
            loadProgress_ = 0.0f;
        } else if (progress > 1.0f) {
            loadProgress_ = 1.0f;
        } else {
            loadProgress_ = progress;
        }
    }

    TransitionResult selectContract(const ContractSelection& contract) {
        if (state_ == AppState::Exiting) {
            return TransitionResult::TerminalState;
        }
        if (!contract.valid()) {
            return TransitionResult::MissingContract;
        }
        if (state_ != AppState::MainMenu &&
            state_ != AppState::ContractBriefing &&
            state_ != AppState::TrophySummary) {
            return TransitionResult::InvalidTransition;
        }
        contract_ = contract;
        lastError_.clear();
        if (state_ == AppState::ContractBriefing) {
            return TransitionResult::IgnoredSameState;
        }
        return commitTransition(AppState::ContractBriefing, RouterEventKind::SelectContract);
    }

    TransitionResult startLoad() {
        if (state_ == AppState::Exiting) {
            return TransitionResult::TerminalState;
        }
        if (!contract_.valid()) {
            return TransitionResult::MissingContract;
        }
        if (!isAllowedTransition(state_, AppState::Loading)) {
            return TransitionResult::InvalidTransition;
        }
        loadProgress_ = 0.0f;
        lastError_.clear();
        hasSummary_ = false;
        return commitTransition(AppState::Loading, RouterEventKind::StartLoad);
    }

    TransitionResult completeLoad() {
        if (state_ == AppState::Exiting) {
            return TransitionResult::TerminalState;
        }
        if (state_ != AppState::Loading) {
            return TransitionResult::InvalidTransition;
        }
        loadProgress_ = 1.0f;
        lastError_.clear();
        return commitTransition(AppState::LiveHunt, RouterEventKind::LoadComplete);
    }

    TransitionResult failLoad(const std::string& reason) {
        if (state_ == AppState::Exiting) {
            return TransitionResult::TerminalState;
        }
        if (state_ != AppState::Loading) {
            return TransitionResult::InvalidTransition;
        }
        loadProgress_ = 0.0f;
        lastError_ = reason;
        return commitTransition(AppState::ContractBriefing, RouterEventKind::LoadFailed);
    }

    TransitionResult requestPause() {
        if (state_ == AppState::Exiting) {
            return TransitionResult::TerminalState;
        }
        if (state_ == AppState::PauseMenu) {
            return TransitionResult::IgnoredSameState;
        }
        if (!isAllowedTransition(state_, AppState::PauseMenu)) {
            return TransitionResult::InvalidTransition;
        }
        return commitTransition(AppState::PauseMenu, RouterEventKind::RequestPause);
    }

    TransitionResult resume() {
        if (state_ == AppState::Exiting) {
            return TransitionResult::TerminalState;
        }
        if (state_ == AppState::LiveHunt) {
            return TransitionResult::IgnoredSameState;
        }
        if (state_ != AppState::PauseMenu) {
            return TransitionResult::InvalidTransition;
        }
        return commitTransition(AppState::LiveHunt, RouterEventKind::Resume);
    }

    TransitionResult completeHunt(const pp::HuntSummary& summary) {
        if (state_ == AppState::Exiting) {
            return TransitionResult::TerminalState;
        }
        if (!isAllowedTransition(state_, AppState::TrophySummary)) {
            return TransitionResult::InvalidTransition;
        }
        lastSummary_ = summary;
        hasSummary_ = true;
        return commitTransition(AppState::TrophySummary, RouterEventKind::CompleteHunt);
    }

    TransitionResult restartHunt() {
        if (state_ == AppState::Exiting) {
            return TransitionResult::TerminalState;
        }
        if (!contract_.valid()) {
            return TransitionResult::MissingContract;
        }
        if (!isAllowedTransition(state_, AppState::Loading)) {
            return TransitionResult::InvalidTransition;
        }
        loadProgress_ = 0.0f;
        lastError_.clear();
        hasSummary_ = false;
        return commitTransition(AppState::Loading, RouterEventKind::RestartHunt);
    }

    TransitionResult backToMenu() {
        if (state_ == AppState::Exiting) {
            return TransitionResult::TerminalState;
        }
        if (state_ == AppState::MainMenu) {
            return TransitionResult::IgnoredSameState;
        }
        if (!isAllowedTransition(state_, AppState::MainMenu)) {
            return TransitionResult::InvalidTransition;
        }
        const RouterEventKind event =
            (state_ == AppState::ContractBriefing)
                ? RouterEventKind::BackToMenu
                : RouterEventKind::QuitToMenu;
        return commitTransition(AppState::MainMenu, event);
    }

    TransitionResult requestExit() {
        if (state_ == AppState::Exiting) {
            return TransitionResult::TerminalState;
        }
        return commitTransition(AppState::Exiting, RouterEventKind::RequestExit);
    }

    RouterStepInfo step(double dtSeconds) noexcept {
        RouterStepInfo info{};
        const double safeDt = (std::isfinite(dtSeconds) && dtSeconds > 0.0) ? dtSeconds : 0.0;
        totalAppTimeSeconds_ += safeDt;
        timeInStateSeconds_ += safeDt;
        ticksInState_ += 1;

        info.state = state_;
        info.stateChanged = pendingStateChanged_;
        pendingStateChanged_ = false;
        info.shouldStepSim = shouldStepSimulation();
        info.releaseInputs = consumeInputRelease();
        return info;
    }

    void reset() {
        state_ = AppState::MainMenu;
        focused_ = true;
        pendingInputRelease_ = false;
        pendingStateChanged_ = false;
        timeInStateSeconds_ = 0.0;
        totalAppTimeSeconds_ = 0.0;
        ticksInState_ = 0;
        loadProgress_ = 0.0f;
        contract_ = ContractSelection{};
        lastSummary_ = pp::HuntSummary{};
        hasSummary_ = false;
        lastError_.clear();
        history_.clear();
    }

private:
    TransitionResult commitTransition(AppState next, RouterEventKind event) {
        const AppState prev = state_;
        if (!isAllowedTransition(prev, next)) {
            return TransitionResult::InvalidTransition;
        }
        state_ = next;
        pendingStateChanged_ = true;
        timeInStateSeconds_ = 0.0;
        ticksInState_ = 0;
        // Release held inputs whenever leaving live gameplay or entering a menu/exit state.
        if (prev == AppState::LiveHunt || next != AppState::LiveHunt) {
            pendingInputRelease_ = true;
        }
        if (history_.size() >= kMaxHistory) {
            history_.erase(history_.begin());
        }
        history_.push_back(TransitionRecord{prev, next, event, totalAppTimeSeconds_});
        return TransitionResult::Ok;
    }

    AppState state_ = AppState::MainMenu;
    bool focused_ = true;
    bool pendingInputRelease_ = false;
    bool pendingStateChanged_ = false;
    double timeInStateSeconds_ = 0.0;
    double totalAppTimeSeconds_ = 0.0;
    std::uint64_t ticksInState_ = 0;
    float loadProgress_ = 0.0f;
    ContractSelection contract_{};
    pp::HuntSummary lastSummary_{};
    bool hasSummary_ = false;
    std::string lastError_{};
    std::vector<TransitionRecord> history_{};
};

} // namespace pp::app
