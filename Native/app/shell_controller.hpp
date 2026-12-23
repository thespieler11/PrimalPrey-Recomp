#pragma once

#include "app/app_shell.hpp"
#include "app/briefing_card.hpp"
#include "app/contract_catalog.hpp"
#include "app/menu_nav.hpp"
#include "app/pause_snapshot.hpp"
#include "app/trophy_card.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp::app {

// End-to-end M5 shell controller wiring:
//   - AppShell (router + controls + display + fixed-timestep clock)
//   - ContractCatalogEntry list browsing
//   - MenuNavigator + MenuNavEdgeTracker synced to AppState
//   - UI-agnostic view cards (BriefingCard, PauseSnapshot, TrophyCard)
//
// Menu item activations drive GameStateRouter transitions directly.

struct ShellControllerStepReport {
    AppState stateBefore = AppState::MainMenu;
    AppState stateAfter = AppState::MainMenu;
    bool stateChanged = false;
    std::string activatedItemId;
    bool cancelled = false;
    bool settingsOpen = false;
    bool pauseToggleSuppressed = false;
    AppFrameReport frame{};
};

class ShellController {
public:
    ShellController() {
        syncMenuForState(shell_.router().state());
    }

    AppShell& shell() noexcept { return shell_; }
    const AppShell& shell() const noexcept { return shell_; }

    MenuNavigator& menu() noexcept { return menu_; }
    const MenuNavigator& menu() const noexcept { return menu_; }

    const std::vector<ContractCatalogEntry>& catalog() const noexcept { return catalog_; }
    int browsedContractIndex() const noexcept { return browsedContractIndex_; }
    bool isSettingsOpen() const noexcept { return settingsOpen_; }
    double elapsedHuntSeconds() const noexcept { return elapsedHuntSeconds_; }

    const BriefingCard& briefingCard() const noexcept { return briefingCard_; }
    const TrophyCard& trophyCard() const noexcept { return trophyCard_; }
    const PauseSnapshot& pauseSnapshot() const noexcept { return pauseSnapshot_; }

    void setCatalog(std::vector<ContractCatalogEntry> catalog) {
        catalog_ = std::move(catalog);
        browsedContractIndex_ = catalog_.empty() ? -1 : 0;
        if (shell_.router().state() == AppState::MainMenu) {
            if (settingsOpen_ && !menu_.items().empty() && menu_.items()[0].id == "select_contract") {
                menu_.setItemEnabled(0, !catalog_.empty());
            } else {
                syncMenuForState(AppState::MainMenu);
            }
        }
    }

    const ContractCatalogEntry* browsedContract() const noexcept {
        if (browsedContractIndex_ < 0 ||
            static_cast<std::size_t>(browsedContractIndex_) >= catalog_.size()) {
            return nullptr;
        }
        return &catalog_[static_cast<std::size_t>(browsedContractIndex_)];
    }

    bool browseContractNext() noexcept {
        if (catalog_.empty()) {
            return false;
        }
        browsedContractIndex_ = (browsedContractIndex_ + 1) % static_cast<int>(catalog_.size());
        return true;
    }

    bool browseContractPrev() noexcept {
        if (catalog_.empty()) {
            return false;
        }
        const int count = static_cast<int>(catalog_.size());
        browsedContractIndex_ = (browsedContractIndex_ - 1 + count) % count;
        return true;
    }

    bool selectCatalogContractById(std::string_view contractId) {
        const ContractCatalogEntry* entry = findContractById(catalog_, contractId);
        if (!entry) {
            return false;
        }
        return selectCatalogContractByIndex(static_cast<int>(entry - catalog_.data()));
    }

    bool selectCatalogContractByIndex(int index) {
        if (index < 0 || static_cast<std::size_t>(index) >= catalog_.size()) {
            return false;
        }
        const auto& entry = catalog_[static_cast<std::size_t>(index)];
        const TransitionResult tr = shell_.router().selectContract(entry.selection);
        if (tr == TransitionResult::Ok || tr == TransitionResult::IgnoredSameState) {
            browsedContractIndex_ = index;
            briefingCard_ = buildBriefingCard(entry);
            settingsOpen_ = false;
            edgeTracker_.reset();
            const AppState st = shell_.router().state();
            syncMenuForState(st);
            syncCardsForState(st);
            return true;
        }
        return false;
    }

    bool applyQuickSettings(const PauseQuickSettingsDelta& delta) noexcept {
        const bool changed = applyPauseQuickSettingsDelta(shell_, delta);
        if (shell_.router().state() == AppState::PauseMenu) {
            pauseSnapshot_ = buildPauseSnapshot(shell_, elapsedHuntSeconds_);
        }
        return changed;
    }

    void closeSettings() noexcept {
        settingsOpen_ = false;
    }

    // Returns true when Pause input should be suppressed from toggling PauseMenu -> LiveHunt
    // (currently while the settings overlay is open so Cancel closes the overlay instead).
    bool shouldSuppressPauseToggle() const noexcept {
        return shell_.router().state() == AppState::PauseMenu && settingsOpen_;
    }

    // Returns true when Pause and Cancel share at least one active binding slot
    // (keyboard primary/secondary, mouse, or gamepad). When false (e.g., gamepad
    // Start vs East), Cancel closes the open settings overlay while Pause is
    // suppressed without unpausing.
    bool pauseAndCancelShareBinding() const noexcept {
        const ActionBinding& p = shell_.controls().bindings().get(AppAction::Pause);
        const ActionBinding& c = shell_.controls().bindings().get(AppAction::Cancel);
        if (p.primaryKey != AppKey::None &&
            (p.primaryKey == c.primaryKey || p.primaryKey == c.secondaryKey)) {
            return true;
        }
        if (p.secondaryKey != AppKey::None &&
            (p.secondaryKey == c.primaryKey || p.secondaryKey == c.secondaryKey)) {
            return true;
        }
        if (p.mouse != AppMouseBtn::None && p.mouse == c.mouse) {
            return true;
        }
        if (p.pad != AppPadBtn::None && p.pad == c.pad) {
            return true;
        }
        return false;
    }

    void reset() {
        shell_.reset();
        edgeTracker_.reset();
        settingsOpen_ = false;
        elapsedHuntSeconds_ = 0.0;
        briefingCard_ = BriefingCard{};
        trophyCard_ = TrophyCard{};
        pauseSnapshot_ = PauseSnapshot{};
        browsedContractIndex_ = catalog_.empty() ? -1 : 0;
        syncMenuForState(shell_.router().state());
    }

    // Dispatches a menu item ID against the current AppState.
    // Returns true if the item triggered a state transition or recognized action.
    bool activateMenuItemId(std::string_view itemId) {
        const AppState st = shell_.router().state();

        if (st == AppState::MainMenu) {
            if (itemId == "select_contract") {
                if (const auto* entry = browsedContract()) {
                    return selectCatalogContractByIndex(browsedContractIndex_);
                }
                return false;
            }
            if (itemId == "settings") {
                settingsOpen_ = !settingsOpen_;
                return true;
            }
            if (itemId == "exit") {
                settingsOpen_ = false;
                const bool ok = (shell_.router().requestExit() == TransitionResult::Ok);
                const AppState next = shell_.router().state();
                syncMenuForState(next);
                syncCardsForState(next);
                return ok;
            }
            return false;
        }

        if (st == AppState::ContractBriefing) {
            if (itemId == "start_hunt") {
                elapsedHuntSeconds_ = 0.0;
                const bool ok = (shell_.router().startLoad() == TransitionResult::Ok);
                const AppState next = shell_.router().state();
                syncMenuForState(next);
                syncCardsForState(next);
                return ok;
            }
            if (itemId == "back") {
                const bool ok = (shell_.router().backToMenu() == TransitionResult::Ok);
                const AppState next = shell_.router().state();
                syncMenuForState(next);
                syncCardsForState(next);
                return ok;
            }
            return false;
        }

        if (st == AppState::PauseMenu) {
            if (itemId == "resume") {
                settingsOpen_ = false;
                const bool ok = (shell_.router().resume() == TransitionResult::Ok);
                const AppState next = shell_.router().state();
                syncMenuForState(next);
                syncCardsForState(next);
                return ok;
            }
            if (itemId == "settings") {
                settingsOpen_ = !settingsOpen_;
                return true;
            }
            if (itemId == "restart" || itemId == "restart_hunt") {
                settingsOpen_ = false;
                elapsedHuntSeconds_ = 0.0;
                const bool ok = (shell_.router().restartHunt() == TransitionResult::Ok);
                const AppState next = shell_.router().state();
                syncMenuForState(next);
                syncCardsForState(next);
                return ok;
            }
            if (itemId == "main_menu") {
                settingsOpen_ = false;
                elapsedHuntSeconds_ = 0.0;
                const bool ok = (shell_.router().backToMenu() == TransitionResult::Ok);
                const AppState next = shell_.router().state();
                syncMenuForState(next);
                syncCardsForState(next);
                return ok;
            }
            if (itemId == "exit") {
                settingsOpen_ = false;
                const bool ok = (shell_.router().requestExit() == TransitionResult::Ok);
                const AppState next = shell_.router().state();
                syncMenuForState(next);
                syncCardsForState(next);
                return ok;
            }
            return false;
        }

        if (st == AppState::TrophySummary) {
            if (itemId == "replay" || itemId == "restart_hunt") {
                elapsedHuntSeconds_ = 0.0;
                const bool ok = (shell_.router().restartHunt() == TransitionResult::Ok);
                const AppState next = shell_.router().state();
                syncMenuForState(next);
                syncCardsForState(next);
                return ok;
            }
            if (itemId == "briefing") {
                if (shell_.router().selectedContract().valid()) {
                    const bool ok = (shell_.router().selectContract(shell_.router().selectedContract()) == TransitionResult::Ok);
                    const AppState next = shell_.router().state();
                    syncMenuForState(next);
                    syncCardsForState(next);
                    return ok;
                }
                return false;
            }
            if (itemId == "main_menu") {
                elapsedHuntSeconds_ = 0.0;
                const bool ok = (shell_.router().backToMenu() == TransitionResult::Ok);
                const AppState next = shell_.router().state();
                syncMenuForState(next);
                syncCardsForState(next);
                return ok;
            }
            return false;
        }

        return false;
    }

    template <typename FixedStepFn>
    ShellControllerStepReport advanceFrame(double rawFrameDtSeconds,
                                           const RawFrameInput& rawInput,
                                           FixedStepFn&& onFixedStep,
                                           float zoomFactor = 1.0f,
                                           float externalZoomSensScale = 1.0f,
                                           int hoveredMenuIndex = -1,
                                           bool menuConfirmClick = false) {
        ShellControllerStepReport report{};
        const AppState stateBefore = shell_.router().state();
        report.stateBefore = stateBefore;

        if (!rawInput.focused) {
            edgeTracker_.reset();
        }

        // When the settings overlay is open on PauseMenu, keep Pause/Escape from
        // toggling straight back to LiveHunt so MenuNav can close the overlay instead.
        RawFrameInput shellInput = rawInput;
        if (shouldSuppressPauseToggle()) {
            const ActionBinding& pauseBind = shell_.controls().bindings().get(AppAction::Pause);
            shellInput.setKey(pauseBind.primaryKey, false);
            shellInput.setKey(pauseBind.secondaryKey, false);
            shellInput.setMouse(pauseBind.mouse, false);
            shellInput.setPad(pauseBind.pad, false);
            report.pauseToggleSuppressed = true;
        }

        // Advance simulation/controls/pause toggle first.
        report.frame = shell_.advanceFrame(
            rawFrameDtSeconds,
            shellInput,
            [&](double fixedDt, const FrameInputSnapshot& input) {
                elapsedHuntSeconds_ += fixedDt;
                onFixedStep(fixedDt, input);
            },
            zoomFactor,
            externalZoomSensScale);

        AppState stateNow = shell_.router().state();
        if (stateNow != stateBefore) {
            settingsOpen_ = false;
            syncMenuForState(stateNow);
            syncCardsForState(stateNow);
            // Re-latch currently held keys so holding Escape/Enter across a state
            // transition (e.g. LiveHunt -> PauseMenu) cannot immediately emit a
            // spurious rising edge and cancel/confirm/unpause on the very next frame.
            edgeTracker_.syncHeldFromRaw(rawInput, shell_.controls().bindings());
            if (rawInput.focused) {
                shell_.controls().syncHeldFromRaw(rawInput);
            }
        } else if (stateNow == AppState::MainMenu ||
                   stateNow == AppState::ContractBriefing ||
                   stateNow == AppState::PauseMenu ||
                   stateNow == AppState::TrophySummary) {
            // When Pause toggle is suppressed and Pause/Cancel are distinct bindings
            // (e.g. Start vs East), feed the suppressed input to MenuNav so Pause
            // doesn't also trigger Cancel via MenuNavEdgeTracker.
            const RawFrameInput& navRaw =
                (report.pauseToggleSuppressed && !pauseAndCancelShareBinding())
                    ? shellInput
                    : rawInput;
            MenuNavInput navIn = edgeTracker_.sample(navRaw, shell_.controls().bindings());
            navIn.hoveredIndex = rawInput.focused ? hoveredMenuIndex : -1;
            navIn.confirmClick = rawInput.focused && menuConfirmClick;
            const MenuNavResult navRes = menu_.step(navIn);

            if (navRes.cancelled) {
                report.cancelled = true;
                handleCancelForState(stateNow);
            } else if (navRes.activated()) {
                if (const MenuNavItem* item = menu_.selectedItem()) {
                    report.activatedItemId = item->id;
                    activateMenuItemId(item->id);
                }
            }
            if (shell_.router().state() != stateNow) {
                edgeTracker_.syncHeldFromRaw(rawInput, shell_.controls().bindings());
                if (rawInput.focused) {
                    shell_.controls().syncHeldFromRaw(rawInput);
                }
            }
        }

        syncCardsForState(shell_.router().state());

        if (report.pauseToggleSuppressed && !settingsOpen_ && rawInput.focused) {
            // Re-latch raw inputs into ControlsState so holding a shared Pause/Cancel
            // key (e.g. Escape) while closing the pause settings overlay does not
            // spuriously emit a Pause rising edge and unpause on the next frame.
            shell_.controls().syncHeldFromRaw(rawInput);
        }

        report.stateAfter = shell_.router().state();
        report.stateChanged = (report.stateAfter != report.stateBefore);
        report.settingsOpen = settingsOpen_;
        return report;
    }

    // Convenience helper to sync cards/menu after external router transitions
    // (e.g. async loader calling completeLoad() or FieldSession calling completeHunt()).
    void syncAfterExternalTransition() {
        const AppState st = shell_.router().state();
        if (st != lastSyncedState_) {
            settingsOpen_ = false;
            edgeTracker_.reset();
        }
        syncMenuForState(st);
        syncCardsForState(st);
    }

private:
    void syncCardsForState(AppState st) {
        if (st == AppState::PauseMenu) {
            pauseSnapshot_ = buildPauseSnapshot(shell_, elapsedHuntSeconds_);
        } else {
            pauseSnapshot_ = PauseSnapshot{};
        }
        if (st == AppState::TrophySummary && shell_.router().hasSummary()) {
            trophyCard_ = buildTrophyCard(shell_.router().lastSummary());
        } else {
            trophyCard_ = TrophyCard{};
        }
    }

private:
    void syncMenuForState(AppState state) {
        lastSyncedState_ = state;
        auto items = defaultMenuItemsForState(state);
        if (state == AppState::MainMenu && !items.empty() && catalog_.empty()) {
            // Disable contract entry button until a catalog is loaded.
            items[0].enabled = false;
        }
        menu_.setItems(std::move(items));
    }

    void handleCancelForState(AppState state) {
        if (state == AppState::MainMenu) {
            if (settingsOpen_) {
                settingsOpen_ = false;
            }
            return;
        }
        if (state == AppState::ContractBriefing) {
            activateMenuItemId("back");
            return;
        }
        if (state == AppState::PauseMenu) {
            if (settingsOpen_) {
                settingsOpen_ = false;
                return;
            }
            activateMenuItemId("resume");
            return;
        }
        if (state == AppState::TrophySummary) {
            activateMenuItemId("main_menu");
            return;
        }
    }

    AppShell shell_{};
    MenuNavigator menu_{};
    MenuNavEdgeTracker edgeTracker_{};
    std::vector<ContractCatalogEntry> catalog_{};
    int browsedContractIndex_ = -1;
    bool settingsOpen_ = false;
    AppState lastSyncedState_ = AppState::MainMenu;
    double elapsedHuntSeconds_ = 0.0;

    BriefingCard briefingCard_{};
    TrophyCard trophyCard_{};
    PauseSnapshot pauseSnapshot_{};
};

} // namespace pp::app
