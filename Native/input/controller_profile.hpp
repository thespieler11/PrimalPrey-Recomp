#pragma once
#include "input.hpp"
#include <string_view>

namespace pp::input {

// Direct bindings have held state. Wheel bindings are release-only pulses.
// Keep these domains separate so a hold can never become a one-shot by accident.
struct Route {
    std::string_view name;
    Action initial;
    std::string_view actionName;
    Control control = Control::Count; // wheel positions have no direct button
};

inline constexpr Route routes[] = {
    {"South", Action::LegacyQ, "LegacyQ", Control::South},
    {"East", Action::Crouch, "Crouch", Control::East},
    {"West", Action::LegacyR, "LegacyR", Control::West},
    {"North", Action::LegacyE, "LegacyE", Control::North},
    {"MoveClick", Action::Walk, "Walk", Control::L3},
    {"LookClick", Action::LegacyF, "LegacyF", Control::R3},
    {"Up", Action::Help, "Help", Control::Up},
    {"Left", Action::LegacyM, "LegacyM", Control::Left},
    {"Right", Action::LegacyB, "LegacyB", Control::Right},
    {"LT", Action::Secondary, "Secondary", Control::LT},
    {"RT", Action::Primary, "Primary", Control::RT},
    {"LB1", Action::Slot1, "Slot1"}, {"LB2", Action::Slot2, "Slot2"},
    {"LB3", Action::Slot3, "Slot3"}, {"LB4", Action::Slot4, "Slot4"},
    {"LB5", Action::Slot5, "Slot5"}, {"LB6", Action::Slot6, "Slot6"},
    {"LB7", Action::Slot7, "Slot7"}, {"LB8", Action::Slot8, "Slot8"},
    {"LB9", Action::Slot9, "Slot9"}, {"LB10", Action::Slot10, "Slot10"},
    {"RB1", Action::LegacyC, "LegacyC"}, {"RB2", Action::LegacyX, "LegacyX"},
    {"RB3", Action::LegacyI, "LegacyI"}, {"RB4", Action::LegacyT, "LegacyT"},
    {"RB5", Action::LegacyN, "LegacyN"}
};
inline constexpr std::size_t firstSlot = 11, firstExtra = firstSlot + 10;
inline constexpr std::size_t routeCount = firstExtra + 5;
static_assert(sizeof(routes) / sizeof(*routes) == routeCount);

struct ControllerProfile {
    StickSettings sticks;
    TriggerSettings triggers;
    bool toggleWalk = false, toggleCrouch = false;
    std::array<Action, routeCount> bindings{};

    explicit ControllerProfile(StickSettings tuning = {}) : sticks(tuning) {
        for (std::size_t i = 0; i < routeCount; ++i) bindings[i] = routes[i].initial;
    }

    // Multiple sources may intentionally map to one action. Use this for
    // prompt lookup and to preview duplicates before confirming an edit.
    std::bitset<routeCount> sources(Action action) const {
        std::bitset<routeCount> result;
        for (std::size_t i = 0; i < routeCount; ++i)
            result.set(i, bindings[i] == action);
        return result;
    }
    // Only the editable action set belongs here. Fixed menu controls,
    // Select, Start, movement and look never need a binding in this table.
    Actions unassignedActions() const {
        Actions missing;
        for (const auto& route : routes) missing.set(index(route.initial));
        for (auto action : bindings) missing.reset(index(action));
        return missing;
    }
    static bool allows(std::size_t position, Action action) {
        if (position >= routeCount) return false;
        if (action == Action::None) return true;
        for (std::size_t i = 0; i < routeCount; ++i)
            if (routes[i].initial == action) return (position < firstSlot) == (i < firstSlot);
        return false;
    }
    // Resolve physical prompts and gameplay clicks using the same swap.
    Control physical(std::size_t position) const {
        if (position >= firstSlot) return Control::Count;
        const auto button = routes[position].control;
        if (sticks.swapSticks && button == Control::L3) return Control::R3;
        if (sticks.swapSticks && button == Control::R3) return Control::L3;
        return button;
    }
    void validate() const;
};

} // namespace pp::input
