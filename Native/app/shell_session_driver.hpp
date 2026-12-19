#pragma once

#include "app/frame_limiter.hpp"
#include "app/loading_coordinator.hpp"
#include "app/settings_menu_model.hpp"
#include "app/shell_controller.hpp"

#include <string>
#include <string_view>

namespace pp::app {

// Thin unified M5 session driver wiring:
//   - ShellController (AppShell + MenuNavigator + catalog + view cards)
//   - SettingsMenuModel (working-copy editing, dirty tracking, apply/revert)
//   - LoadingCoordinator (staged hunt loading + failure recovery)
//
// Automatically synchronizes SettingsMenuModel when settings open, reverts
// unsaved edits when settings are dismissed without applying, and starts
// LoadingCoordinator whenever a frame transitions into AppState::Loading.

struct ShellSessionStepReport {
    ShellControllerStepReport controller{};
    LoadCoordinatorStatus loadStatus{};
    bool settingsDirty = false;
    bool settingsSynced = false;
    bool loadAutoStarted = false;
};

class ShellSessionDriver {
public:
    ShellSessionDriver() {
        settingsModel_.syncFromShell(controller_.shell());
    }

    ShellController& controller() noexcept { return controller_; }
    const ShellController& controller() const noexcept { return controller_; }

    SettingsMenuModel& settingsModel() noexcept { return settingsModel_; }
    const SettingsMenuModel& settingsModel() const noexcept { return settingsModel_; }

    LoadingCoordinator& loader() noexcept { return loader_; }
    const LoadingCoordinator& loader() const noexcept { return loader_; }

    bool autoBeginLoadOnEnter() const noexcept { return autoBeginLoadOnEnter_; }
    void setAutoBeginLoadOnEnter(bool enabled) noexcept { autoBeginLoadOnEnter_ = enabled; }

    bool shouldSuppressPauseToggle() const noexcept {
        return controller_.shouldSuppressPauseToggle();
    }

    bool pauseAndCancelShareBinding() const noexcept {
        return controller_.pauseAndCancelShareBinding();
    }

    void syncSettingsFromShell() noexcept {
        settingsModel_.syncFromShell(controller_.shell());
    }

    // Forwards menu item activation to ShellController, routing restart_hunt /
    // restart / replay in PauseMenu or TrophySummary through restartHunt() for
    // full overlay/settings/loader cleanup, and auto-starting LoadingCoordinator
    // when transitioning into AppState::Loading.
    bool activateMenuItemId(std::string_view itemId) {
        const AppState stateBefore = controller_.shell().router().state();
        if ((stateBefore == AppState::PauseMenu &&
             (itemId == "restart" || itemId == "restart_hunt")) ||
            (stateBefore == AppState::TrophySummary &&
             (itemId == "replay" || itemId == "restart_hunt"))) {
            return restartHunt();
        }
        const bool wasSettingsOpen = controller_.isSettingsOpen();
        const bool ok = controller_.activateMenuItemId(itemId);
        const bool isSettingsOpen = controller_.isSettingsOpen();
        if (!wasSettingsOpen && isSettingsOpen) {
            settingsModel_.syncFromShell(controller_.shell());
        } else if (wasSettingsOpen && !isSettingsOpen && settingsModel_.isDirty()) {
            settingsModel_.revert();
        }
        const AppState stateAfter = controller_.shell().router().state();
        if (ok && (stateBefore == AppState::Loading || loader_.isActive()) &&
            stateAfter != AppState::Loading) {
            loader_.reset();
        }
        if (ok && stateAfter == AppState::Loading && stateBefore != AppState::Loading) {
            loader_.reset();
            if (autoBeginLoadOnEnter_) {
                loader_.begin(controller_);
            }
        }
        return ok;
    }

    void reset() {
        controller_.reset();
        loader_.reset();
        settingsModel_.syncFromShell(controller_.shell());
    }

    // Returns to MainMenu cleanly from Briefing/Loading/LiveHunt/Pause/Trophy,
    // resetting any active load, closing the settings overlay, and discarding
    // unsaved settings edits. Preserves Terminal Exiting state (returns false).
    bool resetToMainMenu() {
        GameStateRouter& router = controller_.shell().router();
        if (router.isExiting()) {
            return false;
        }
        const TransitionResult tr = router.backToMenu();
        if (tr != TransitionResult::Ok && tr != TransitionResult::IgnoredSameState) {
            return false;
        }
        loader_.reset();
        controller_.closeSettings();
        controller_.syncAfterExternalTransition();
        settingsModel_.syncFromShell(controller_.shell());
        return true;
    }

    // Restarts the active contract by transitioning to Loading cleanly: closes
    // any settings overlay, discards dirty working-copy edits, resets loader
    // progress, and starts LoadingCoordinator when autoBeginLoadOnEnter() is true.
    bool restartHunt(std::string_view message = "Restarting hunt") {
        GameStateRouter& router = controller_.shell().router();
        if (router.restartHunt() != TransitionResult::Ok) {
            return false;
        }
        loader_.reset();
        controller_.closeSettings();
        controller_.syncAfterExternalTransition();
        settingsModel_.syncFromShell(controller_.shell());
        if (autoBeginLoadOnEnter_) {
            loader_.begin(controller_, message);
        }
        return true;
    }

    // Explicitly opens the settings overlay on MainMenu or PauseMenu and syncs the working copy.
    // Idempotent: if already open, preserves any unsaved working-copy edits.
    bool openSettings() {
        const AppState st = controller_.shell().router().state();
        if (st != AppState::MainMenu && st != AppState::PauseMenu) {
            return false;
        }
        if (!controller_.isSettingsOpen()) {
            controller_.activateMenuItemId("settings");
            settingsModel_.syncFromShell(controller_.shell());
        }
        return true;
    }

    // Applies pending working-copy edits to the live AppShell and optionally
    // refreshes a FrameLimiter using the updated DisplayConfig.
    bool applySettings(FrameLimiter* limiter = nullptr, int fpsCapOverride = 0) noexcept {
        const bool changed = settingsModel_.apply(controller_.shell());
        if (limiter != nullptr) {
            limiter->configureFromDisplay(controller_.shell().display(), fpsCapOverride);
        }
        return changed;
    }

    void revertSettings() noexcept {
        settingsModel_.revert();
    }

    void resetSettingsToDefaults() noexcept {
        settingsModel_.resetWorkingToDefaults();
    }

    bool beginLoad(std::string_view message = "Loading zone geometry") {
        return loader_.begin(controller_, message);
    }

    bool setLoadStageProgress(LoadStage stage,
                              float stageFraction,
                              std::string_view message = {}) {
        return loader_.setStageProgress(controller_, stage, stageFraction, message);
    }

    bool advanceLoadStage() {
        return loader_.advanceStage(controller_);
    }

    bool completeLoad() {
        return loader_.complete(controller_);
    }

    bool failLoad(const std::string& reason) {
        return loader_.fail(controller_, reason);
    }

    template <typename FixedStepFn>
    ShellSessionStepReport advanceFrame(double rawFrameDtSeconds,
                                        const RawFrameInput& rawInput,
                                        FixedStepFn&& onFixedStep,
                                        float zoomFactor = 1.0f,
                                        float externalZoomSensScale = 1.0f,
                                        int hoveredMenuIndex = -1,
                                        bool menuConfirmClick = false) {
        ShellSessionStepReport out{};
        const bool wasSettingsOpen = controller_.isSettingsOpen();
        const AppState stateBefore = controller_.shell().router().state();

        out.controller = controller_.advanceFrame(
            rawFrameDtSeconds,
            rawInput,
            static_cast<FixedStepFn&&>(onFixedStep),
            zoomFactor,
            externalZoomSensScale,
            hoveredMenuIndex,
            menuConfirmClick);

        const bool isSettingsOpen = controller_.isSettingsOpen();
        if (!wasSettingsOpen && isSettingsOpen) {
            settingsModel_.syncFromShell(controller_.shell());
            out.settingsSynced = true;
        } else if (wasSettingsOpen && !isSettingsOpen && settingsModel_.isDirty()) {
            settingsModel_.revert();
            out.settingsSynced = true;
        }

        const AppState stateAfter = controller_.shell().router().state();
        if (isSettingsOpen && stateAfter != AppState::MainMenu && stateAfter != AppState::PauseMenu) {
            controller_.closeSettings();
            out.controller.settingsOpen = false;
            if (settingsModel_.isDirty()) {
                settingsModel_.revert();
            } else {
                settingsModel_.syncFromShell(controller_.shell());
            }
            out.settingsSynced = true;
        }
        if ((stateBefore == AppState::Loading || loader_.isActive()) &&
            stateAfter != AppState::Loading) {
            loader_.reset();
        }
        if (stateAfter == AppState::Loading && stateBefore != AppState::Loading) {
            const bool isRestartActivation =
                (out.controller.activatedItemId == "restart" ||
                 out.controller.activatedItemId == "restart_hunt" ||
                 out.controller.activatedItemId == "replay");
            loader_.reset();
            if (isRestartActivation) {
                controller_.closeSettings();
                settingsModel_.syncFromShell(controller_.shell());
                out.settingsSynced = true;
            }
            if (autoBeginLoadOnEnter_) {
                out.loadAutoStarted = loader_.begin(
                    controller_,
                    isRestartActivation ? std::string_view("Restarting hunt")
                                        : std::string_view("Loading zone geometry"));
            }
        }

        out.loadStatus = loader_.status();
        out.settingsDirty = settingsModel_.isDirty();
        return out;
    }

private:
    ShellController controller_{};
    SettingsMenuModel settingsModel_{};
    LoadingCoordinator loader_{};
    bool autoBeginLoadOnEnter_ = true;
};

} // namespace pp::app
