#pragma once

#include "app/game_state_router.hpp"
#include "app/input_controls.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace pp::app {

// UI-agnostic keyboard/gamepad/mouse focus-navigation helper for menu states
// (MainMenu, ContractBriefing, PauseMenu, TrophySummary).
// Supports wrap-around selection skipping disabled items, rising-edge
// confirm/cancel handling, and mouse-hover focus override.

enum class MenuAction : std::uint8_t {
    None = 0,
    MovePrev = 1,
    MoveNext = 2,
    Confirm = 3,
    Cancel = 4,
    HoverSelect = 5,
};

struct MenuNavItem {
    std::string id;
    std::string label;
    bool enabled = true;
};

struct MenuNavInput {
    bool movePrevPressed = false;
    bool moveNextPressed = false;
    bool confirmPressed = false;
    bool cancelPressed = false;
    int hoveredIndex = -1; // >= 0 overrides focus when item is valid and enabled
    bool confirmClick = false;
};

struct MenuNavResult {
    int selectedIndex = -1;
    int activatedIndex = -1;
    bool cancelled = false;
    bool selectionChanged = false;
    MenuAction action = MenuAction::None;

    bool activated() const noexcept { return activatedIndex >= 0; }
};

class MenuNavigator {
public:
    MenuNavigator() = default;

    explicit MenuNavigator(std::vector<MenuNavItem> items) {
        setItems(std::move(items));
    }

    void setItems(std::vector<MenuNavItem> items) {
        items_ = std::move(items);
        selectedIndex_ = findFirstEnabled();
    }

    void clear() noexcept {
        items_.clear();
        selectedIndex_ = -1;
    }

    const std::vector<MenuNavItem>& items() const noexcept { return items_; }
    std::size_t itemCount() const noexcept { return items_.size(); }
    int selectedIndex() const noexcept { return selectedIndex_; }

    const MenuNavItem* selectedItem() const noexcept {
        if (!isValidIndex(selectedIndex_)) {
            return nullptr;
        }
        return &items_[static_cast<std::size_t>(selectedIndex_)];
    }

    bool setItemEnabled(int index, bool enabled) noexcept {
        if (!isValidIndex(index)) {
            return false;
        }
        items_[static_cast<std::size_t>(index)].enabled = enabled;
        if (!enabled && selectedIndex_ == index) {
            selectedIndex_ = findNextEnabledFrom(index);
            if (selectedIndex_ == index) {
                selectedIndex_ = -1;
            }
        } else if (enabled && selectedIndex_ < 0) {
            selectedIndex_ = index;
        }
        return true;
    }

    bool selectIndex(int index) noexcept {
        if (!isEnabledIndex(index)) {
            return false;
        }
        selectedIndex_ = index;
        return true;
    }

    bool moveNext() noexcept {
        const int next = findNextEnabledFrom(selectedIndex_);
        if (next < 0 || next == selectedIndex_) {
            return false;
        }
        selectedIndex_ = next;
        return true;
    }

    bool movePrev() noexcept {
        const int prev = findPrevEnabledFrom(selectedIndex_);
        if (prev < 0 || prev == selectedIndex_) {
            return false;
        }
        selectedIndex_ = prev;
        return true;
    }

    MenuNavResult step(const MenuNavInput& input) noexcept {
        MenuNavResult res{};
        res.selectedIndex = selectedIndex_;

        if (input.cancelPressed) {
            res.cancelled = true;
            res.action = MenuAction::Cancel;
            return res;
        }

        const int before = selectedIndex_;
        if (isEnabledIndex(input.hoveredIndex)) {
            if (selectedIndex_ != input.hoveredIndex) {
                selectedIndex_ = input.hoveredIndex;
                res.selectionChanged = true;
                res.action = MenuAction::HoverSelect;
            }
            if (input.confirmClick) {
                res.selectedIndex = selectedIndex_;
                res.activatedIndex = selectedIndex_;
                res.action = MenuAction::Confirm;
                return res;
            }
        }

        if (input.movePrevPressed && !input.moveNextPressed) {
            if (movePrev()) {
                res.selectionChanged = (selectedIndex_ != before);
                res.action = MenuAction::MovePrev;
            }
        } else if (input.moveNextPressed && !input.movePrevPressed) {
            if (moveNext()) {
                res.selectionChanged = (selectedIndex_ != before);
                res.action = MenuAction::MoveNext;
            }
        }

        res.selectedIndex = selectedIndex_;
        if (input.confirmPressed && isEnabledIndex(selectedIndex_)) {
            res.activatedIndex = selectedIndex_;
            res.action = MenuAction::Confirm;
        }
        return res;
    }

private:
    bool isValidIndex(int index) const noexcept {
        return index >= 0 && static_cast<std::size_t>(index) < items_.size();
    }

    bool isEnabledIndex(int index) const noexcept {
        return isValidIndex(index) && items_[static_cast<std::size_t>(index)].enabled;
    }

    int findFirstEnabled() const noexcept {
        for (std::size_t i = 0; i < items_.size(); ++i) {
            if (items_[i].enabled) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    int findNextEnabledFrom(int start) const noexcept {
        const int count = static_cast<int>(items_.size());
        if (count <= 0) {
            return -1;
        }
        const int base = (start >= 0 && start < count) ? start : -1;
        for (int offset = 1; offset <= count; ++offset) {
            const int candidate = (base + offset) % count;
            if (items_[static_cast<std::size_t>(candidate)].enabled) {
                return candidate;
            }
        }
        return -1;
    }

    int findPrevEnabledFrom(int start) const noexcept {
        const int count = static_cast<int>(items_.size());
        if (count <= 0) {
            return -1;
        }
        const int base = (start >= 0 && start < count) ? start : 0;
        for (int offset = 1; offset <= count; ++offset) {
            const int candidate = (base - offset + count * 2) % count;
            if (items_[static_cast<std::size_t>(candidate)].enabled) {
                return candidate;
            }
        }
        return -1;
    }

    std::vector<MenuNavItem> items_{};
    int selectedIndex_ = -1;
};

// Tracks rising edges for menu navigation from RawFrameInput + ActionBindingTable.
class MenuNavEdgeTracker {
public:
    void reset() noexcept {
        prevUp_ = false;
        prevDown_ = false;
        prevConfirm_ = false;
        prevCancel_ = false;
    }

    // Re-latches currently held inputs without emitting rising edges on the next
    // frame (e.g. holding Escape/Enter across a state transition).
    void syncHeldFromRaw(const RawFrameInput& raw, const ActionBindingTable& bindings) noexcept {
        if (!raw.focused) {
            reset();
            return;
        }
        const bool stickYFinite = raw.padConnected && std::isfinite(raw.moveStickY);
        prevUp_ = raw.hasKey(AppKey::Up) || raw.hasKey(AppKey::W) ||
                  raw.hasPad(AppPadBtn::DPadUp) || (stickYFinite && raw.moveStickY > 0.6f);
        prevDown_ = raw.hasKey(AppKey::Down) || raw.hasKey(AppKey::S) ||
                    raw.hasPad(AppPadBtn::DPadDown) || (stickYFinite && raw.moveStickY < -0.6f);
        prevConfirm_ = isActionActive(raw, bindings, AppAction::Confirm);
        prevCancel_ = isActionActive(raw, bindings, AppAction::Cancel) ||
                      isActionActive(raw, bindings, AppAction::Pause);
    }

    MenuNavInput sample(const RawFrameInput& raw, const ActionBindingTable& bindings) noexcept {
        MenuNavInput out{};
        if (!raw.focused) {
            reset();
            return out;
        }
        const bool stickYFinite = raw.padConnected && std::isfinite(raw.moveStickY);
        const bool up = raw.hasKey(AppKey::Up) || raw.hasKey(AppKey::W) ||
                        raw.hasPad(AppPadBtn::DPadUp) || (stickYFinite && raw.moveStickY > 0.6f);
        const bool down = raw.hasKey(AppKey::Down) || raw.hasKey(AppKey::S) ||
                          raw.hasPad(AppPadBtn::DPadDown) || (stickYFinite && raw.moveStickY < -0.6f);
        const bool confirm = isActionActive(raw, bindings, AppAction::Confirm);
        const bool cancel = isActionActive(raw, bindings, AppAction::Cancel) ||
                            isActionActive(raw, bindings, AppAction::Pause);

        out.movePrevPressed = up && !prevUp_;
        out.moveNextPressed = down && !prevDown_;
        out.confirmPressed = confirm && !prevConfirm_;
        out.cancelPressed = cancel && !prevCancel_;

        prevUp_ = up;
        prevDown_ = down;
        prevConfirm_ = confirm;
        prevCancel_ = cancel;
        return out;
    }

private:
    static bool isActionActive(const RawFrameInput& raw,
                               const ActionBindingTable& bindings,
                               AppAction action) noexcept {
        const auto& b = bindings.get(action);
        return raw.hasKey(b.primaryKey) || raw.hasKey(b.secondaryKey) ||
               raw.hasMouse(b.mouse) || raw.hasPad(b.pad);
    }

    bool prevUp_ = false;
    bool prevDown_ = false;
    bool prevConfirm_ = false;
    bool prevCancel_ = false;
};

// PLACEHOLDER: pending original binary parity
// Default button lists for M5 shell menu states until .scr layout button wiring is complete.
inline std::vector<MenuNavItem> defaultMenuItemsForState(AppState state) {
    switch (state) {
        case AppState::MainMenu:
            return {
                {"select_contract", "Contracts", true},
                {"settings", "Settings", true},
                {"exit", "Exit", true},
            };
        case AppState::ContractBriefing:
            return {
                {"start_hunt", "Start Hunt", true},
                {"back", "Back", true},
            };
        case AppState::PauseMenu:
            return {
                {"resume", "Resume", true},
                {"restart", "Restart Hunt", true},
                {"main_menu", "Main Menu", true},
                {"exit", "Exit", true},
            };
        case AppState::TrophySummary:
            return {
                {"replay", "Replay Contract", true},
                {"briefing", "Briefing", true},
                {"main_menu", "Main Menu", true},
            };
        case AppState::Loading:
        case AppState::LiveHunt:
        case AppState::Exiting:
            return {};
    }
    return {};
}

} // namespace pp::app
