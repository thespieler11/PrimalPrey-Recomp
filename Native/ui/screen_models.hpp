#pragma once

#include "core/field_objectives.hpp"
#include "ui/career_flow.hpp"
#include "ui/dinopedia.hpp"
#include "ui/store_assets.hpp"
#include "ui/trophy_room.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pp::ui {

// Lightweight, deterministic screen view-model layer for M5 Menus, Career Flow,
// Trophy Room, and Dinopedia. Renderer-agnostic so tests and future UI frontends
// share exact rows, status badges, and enabled/disabled action states.
//
// Screen layout string citations (_local_disasm/strings_gameplay.txt):
//   0x005F0269  "layout s screen:mainmenu mainmenu.scr"
//   0x005F8900  "screens.scr:createhunter"
//   0x005F1200  "layout h create_hunter screens.scr:confirmdeletehunter"
//   0x005F6158  "layout s screen:mission_select screens.scr:choosemission"
//   0x005F5EE4  "gameinfo screens.scr:missionstartdialog"
//   0x005F543C  "layout s gameinfo screens.scr:missioncompletedialog"
//   0x005F1250  "layout s gameinfo screens.scr:windialog"
//   0x005F108C  "layout s gameinfo screens.scr:trophydialog"
//   0x005FAFB4  "layout s gameinfo screens.scr:trophyroominfo"
//   0x005FC6C4  "layout s screen:dinopedia_screen screens.scr:dinopedia"
//   0x005F04D4  "layout s screen:credit_screen screens.scr:credits"
//   0x005EE714  "Total money earned to date: $"
//   0x005EE8E8  "will cost %d Credits."
//   0x005EE974  "Prize money: "

struct ScreenAction {
    std::string id;
    std::string label;
    bool enabled = true;
    std::optional<ScreenId> targetScreen;
    std::string disabledReason;
    std::string tooltip;
};

struct ScreenRow {
    std::string id;
    std::string title;
    std::string subtitle;
    std::string badge;
    std::string value;
    bool selectable = true;
    bool selected = false;
    bool locked = false;
    std::string lockReason;
    std::string previewAssetKey;
    std::string tooltip;
    std::string starAssetKey;
};

struct ScreenViewModel {
    ScreenId screenId = ScreenId::MainMenu;
    std::string screenKey;
    std::string title;
    std::string creditsBadge;
    std::string backgroundAssetKey;
    std::vector<std::string> summaryLines;
    std::vector<ScreenRow> rows;
    std::vector<ScreenAction> actions;

    const ScreenAction* findAction(std::string_view id) const noexcept {
        const std::string_view trimmed = trimAscii(id);
        if (trimmed.empty()) return nullptr;
        for (const auto& a : actions) {
            if (a.id == trimmed) return &a;
        }
        return nullptr;
    }

    const ScreenRow* findRow(std::string_view id) const noexcept {
        const std::string_view trimmed = trimAscii(id);
        if (trimmed.empty()) return nullptr;
        for (const auto& r : rows) {
            if (r.id == trimmed) return &r;
        }
        return nullptr;
    }
};

inline std::string formatEpisodeBadge(int baseEp, int subEp) {
    return "Ep " + std::to_string(baseEp) + "." + std::to_string(subEp);
}

// Authentic UI credit badge string from _local_disasm/strings_gameplay.txt:
//   0x005F7568 / 0x005F7748 / 0x005F80E8 / 0x005F8664 / 0x005F89A0 / 0x005F8D1C  "CREDIT: $%d"
inline std::string formatCreditsBadge(std::int64_t credits) {
    return "CREDIT: $" + std::to_string(credits);
}

// Authentic mission preview texture keys from _local_disasm/strings_gameplay.txt:
//   0x005F85E4 / 0x005F923C  "mission_previews:random"
//   0x005F8630 / 0x005F926C  "mission_previews:e%d_m%d"
inline std::string missionPreviewAssetKey(const ContractEntry& contract) {
    if (contract.isRandom) {
        return "mission_previews:random";
    }
    if (contract.isTrophyHunt) {
        return "mission_previews:trophy";
    }
    if (contract.requiredBaseEpisode >= 1 && contract.requiredBaseEpisode <= 4 &&
        contract.requiredSubEpisode >= 1 && contract.requiredSubEpisode <= 6) {
        return "mission_previews:e" + std::to_string(contract.requiredBaseEpisode) +
               "_m" + std::to_string(contract.requiredSubEpisode);
    }
    return {};
}

// Authentic loading screen trophy background key from _local_disasm/strings_gameplay.txt:
//   0x005F8614  "loading_screen:trophy_bg"
inline std::string loadingBackgroundAssetKey(bool isTrophyHunt) {
    return isTrophyHunt ? std::string("loading_screen:trophy_bg") : std::string{};
}

// Authentic loader backdrop texture keys from _local_disasm/strings_gameplay.txt:
//   0x005F5E8C  "loader:load_trophy"
//   0x005F5F0C  "loader:load_day"
//   0x005F5F1C  "loader:load_dawn"
//   0x005F5F44  "loader:load_night"
inline std::string_view loaderBackgroundAssetKey(std::string_view timeOfDay,
                                                 bool isTrophyHunt) noexcept {
    if (isTrophyHunt) {
        return "loader:load_trophy";
    }
    timeOfDay = trimAscii(timeOfDay);
    if (timeOfDay.empty()) {
        return "loader:load_day";
    }
    auto ieq = [&](std::string_view rhs) noexcept {
        if (timeOfDay.size() != rhs.size()) return false;
        for (std::size_t i = 0; i < timeOfDay.size(); ++i) {
            unsigned char c = static_cast<unsigned char>(timeOfDay[i]);
            if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
            if (static_cast<char>(c) != rhs[i]) return false;
        }
        return true;
    };
    if (ieq("day")) return "loader:load_day";
    if (ieq("dawn") || ieq("dusk")) return "loader:load_dawn";
    if (ieq("night")) return "loader:load_night";

    // Handle zero-padded or 1-2 digit HH:MM time-of-day strings from CareerCatalog.
    const std::size_t colon = timeOfDay.find(':');
    if (colon != std::string_view::npos && colon >= 1u && colon <= 2u) {
        int hour = 0;
        for (std::size_t i = 0; i < colon; ++i) {
            const char c = timeOfDay[i];
            if (c < '0' || c > '9') return {};
            hour = hour * 10 + (c - '0');
        }
        const std::string_view minPart = timeOfDay.substr(colon + 1u);
        if (minPart.size() == 2u &&
            minPart[0] >= '0' && minPart[0] <= '9' &&
            minPart[1] >= '0' && minPart[1] <= '9') {
            const int minute = (minPart[0] - '0') * 10 + (minPart[1] - '0');
            if (hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59) {
                if (hour <= 4 || hour >= 20) return "loader:load_night";
                if (hour <= 7 || hour >= 18) return "loader:load_dawn";
                return "loader:load_day";
            }
        }
    }
    return {};
}

// Authentic loading screen tip key format from _local_disasm/strings_gameplay.txt:
//   0x005F7018  "TipS%03d"
inline std::string loadingTipKey(int tipIndex) {
    if (tipIndex < 0 || tipIndex > 999) {
        return {};
    }
    char buf[16];
    std::snprintf(buf, sizeof(buf), "TipS%03d", tipIndex);
    return std::string(buf);
}

// Authentic main menu upsell texture key from _local_disasm/strings_gameplay.txt:
//   0x005F78FC  "main_menu:pp_upsell_for_e%d"
inline std::string mainMenuUpsellAssetKey(int episode) {
    if (episode < 1 || episode > 4) {
        return {};
    }
    return "main_menu:pp_upsell_for_e" + std::to_string(episode);
}

// Authentic Dinopedia preview key from _local_disasm/strings_gameplay.txt:
//   0x005F7A4C  "dino_pedia_previews:%s"
inline std::string dinopediaPreviewAssetKey(std::string_view speciesId) {
    const std::string_view trimmed = trimAscii(speciesId);
    if (trimmed.empty()) {
        return {};
    }
    return "dino_pedia_previews:" + toLowerKey(trimmed);
}

// Preview asset key for Choose Equipment INFORMATION panel: prefers ssmName
// (e.g. "ssm:trank_icon") and falls back to ssmSource (e.g.
// "models/weapons/trank.ssm"), skipping empty or bare "ssm:" prefixes.
inline std::string storeItemPreviewAssetKey(const StoreItem& item) {
    auto pick = [](std::string_view raw) -> std::string {
        const std::string_view trimmed = trimAscii(raw);
        if (trimmed.empty()) {
            return {};
        }
        std::string_view payload = trimmed;
        if (payload.size() >= 4 &&
            (payload[0] == 's' || payload[0] == 'S') &&
            (payload[1] == 's' || payload[1] == 'S') &&
            (payload[2] == 'm' || payload[2] == 'M') &&
            payload[3] == ':') {
            payload.remove_prefix(4);
            payload = trimAscii(payload);
        }
        if (payload.empty()) {
            return {};
        }
        return std::string(trimmed);
    };
    std::string key = pick(item.ssmName);
    if (!key.empty()) {
        return key;
    }
    return pick(item.ssmSource);
}

// Authentic mission-select star icon keys from _local_disasm/strings_gameplay.txt:
//   0x005F7ADC / 0x005F8784  "choose_mission:big_star_hi"
//   0x005F7AF8 / 0x005F867C  "choose_mission:big_star_lo"
//   0x005F75F8 / 0x005F8E78  "choose_mission:small_star_hi"
//   0x005F7618 / 0x005F8E98  "choose_mission:small_star_lo"
inline std::string_view missionStarAssetKey(bool big, bool highlighted) noexcept {
    if (big) {
        return highlighted ? "choose_mission:big_star_hi" : "choose_mission:big_star_lo";
    }
    return highlighted ? "choose_mission:small_star_hi" : "choose_mission:small_star_lo";
}

// kMaxLoadoutWeapons (2) and kMaxLoadoutEquipment (3) are defined in career_flow.hpp
// from _local_disasm/strings_gameplay.txt (0x005F8180 / 0x005F81B8).
// Authentic loadout prompt strings from _local_disasm/strings_gameplay.txt:
//   0x005F8108  "You must select a weapon to continue."
//   0x005F8180  "Choose any two weapons to take on the hunt."
//   0x005F81B8  "Choose any three equipment items to take on the hunt."
inline constexpr std::string_view kRequireWeaponToContinuePrompt =
    "You must select a weapon to continue.";
inline constexpr std::string_view kChooseTwoWeaponsPrompt =
    "Choose any two weapons to take on the hunt.";
inline constexpr std::string_view kChooseThreeEquipmentPrompt =
    "Choose any three equipment items to take on the hunt.";

// Additional authentic UI titles, labels, and tooltips from
// _local_disasm/strings_gameplay.txt:
//   0x005F7544  "New Hunter"
//   0x005F758C  "Return to main menu."
//   0x005F75B0  "Delete the current hunter."
//   0x005F75D8  "Click to create a new hunter."
//   0x005F7A38  "Current Trophies"
//   0x005F80A4  "Choose Weapons"
//   0x005F813C  "Hunt."
//   0x005F8150  "Return to the choose mission menu."
//   0x005F8224  "You need more money to buy this item."
//   0x005F89C4  "Begin hunting."
//   0x005F89E0  "Add, remove, or change a hunter."
//   0x005F8A10  "View trophy dinos."
//   0x005F8CF4  "Choose Mission"
//   0x005F8D80  "Return to the main menu."
//   0x005F8DD0  "Click to choose a mission."
//   0x005F8DF8  "Hunt a random mission."
//   0x005F8E1C  "Hunt Trophy Dinosaurs."
//   0x005F9198  "Random Hunt"
//   0x005F9228  "Trophy Hunt"
//   0x005F771C  "NEW HUNTER"
//   0x005F78F4  "Credits"
//   0x005F9204  "Hunt dinos for profit"
//   0x005F9FD4  "Apply changes and exit to the main menu."
//   0x005FA00C  "Cancel changes and exit to the main menu."
//   0x005FA540  "Loading..."
//   0x005FA7F4  "Complete, take more trophies for extra earnings."
inline constexpr std::string_view kNewHunterLabel = "New Hunter";
inline constexpr std::string_view kNewHunterUpperLabel = "NEW HUNTER";
inline constexpr std::string_view kCreditsTitle = "Credits";
inline constexpr std::string_view kCurrentTrophiesLabel = "Current Trophies";
inline constexpr std::string_view kChooseWeaponsTitle = "Choose Weapons";
inline constexpr std::string_view kChooseMissionTitle = "Choose Mission";
inline constexpr std::string_view kRandomHuntLabel = "Random Hunt";
inline constexpr std::string_view kRandomHuntSubtitle = "Hunt dinos for profit";
inline constexpr std::string_view kTrophyHuntLabel = "Trophy Hunt";
inline constexpr std::string_view kNeedMoreMoneyPrompt =
    "You need more money to buy this item.";
inline constexpr std::string_view kLoadingProgressText = "Loading...";
inline constexpr std::string_view kMissionCompleteBonusPrompt =
    "Complete, take more trophies for extra earnings.";
inline constexpr std::string_view kMainMenuContractsTip = "Begin hunting.";
inline constexpr std::string_view kMainMenuProfilesTip =
    "Add, remove, or change a hunter.";
inline constexpr std::string_view kMainMenuTrophiesTip = "View trophy dinos.";
inline constexpr std::string_view kProfileCreateTip =
    "Click to create a new hunter.";
inline constexpr std::string_view kProfileDeleteTip =
    "Delete the current hunter.";
inline constexpr std::string_view kReturnToMainMenuTip = "Return to main menu.";
inline constexpr std::string_view kReturnToTheMainMenuTip =
    "Return to the main menu.";
inline constexpr std::string_view kReturnToChooseMissionTip =
    "Return to the choose mission menu.";
inline constexpr std::string_view kHuntTip = "Hunt.";
inline constexpr std::string_view kChooseMissionTip =
    "Click to choose a mission.";
inline constexpr std::string_view kRandomMissionTip = "Hunt a random mission.";
inline constexpr std::string_view kTrophyMissionTip = "Hunt Trophy Dinosaurs.";
inline constexpr std::string_view kSettingsApplyTip =
    "Apply changes and exit to the main menu.";
inline constexpr std::string_view kSettingsCancelTip =
    "Cancel changes and exit to the main menu.";

// Authentic settings toggle tooltips from _local_disasm/strings_gameplay.txt:
//   0x005F94BC  "Set 3D sound buffers on."
//   0x005F9528  "Set 3D sound buffers off."
//   0x005F9594  "Set sound on."
//   0x005F95F4  "Set sound off."
//   0x005F9654  "Set music on."
//   0x005F96B4  "Set music off."
//   0x005F9A6C  "Set ambient animals on."
//   0x005F9AD4  "Set ambient animals off."
inline constexpr std::string_view kSet3DSoundOnTip = "Set 3D sound buffers on.";
inline constexpr std::string_view kSet3DSoundOffTip =
    "Set 3D sound buffers off.";
inline constexpr std::string_view kSetSoundOnTip = "Set sound on.";
inline constexpr std::string_view kSetSoundOffTip = "Set sound off.";
inline constexpr std::string_view kSetMusicOnTip = "Set music on.";
inline constexpr std::string_view kSetMusicOffTip = "Set music off.";
inline constexpr std::string_view kSetAmbientAnimalsOnTip =
    "Set ambient animals on.";
inline constexpr std::string_view kSetAmbientAnimalsOffTip =
    "Set ambient animals off.";

// Authentic mission label format from _local_disasm/strings_gameplay.txt:
//   0x005F91F8  "Mission %d"
inline std::string formatMissionLabel(int missionNumber) {
    if (missionNumber < 0) {
        return {};
    }
    return "Mission " + std::to_string(missionNumber);
}

// Authentic control/keybind display labels from _local_disasm/strings_gameplay.txt:
//   0x005FA0A8  "Fire Weapon"
//   0x005FA0B4  "Reload Weapon"
//   0x005FA0C4  "Next Weapon"
//   0x005FA0D0  "Change Weapon Mode"
//   0x005FA0E4  "Collect Dinosaur"
//   0x005FA0F8  "Walk Forward"
//   0x005FA108  "Walk Backwards"
//   0x005FA118  "Walk Left"
//   0x005FA124  "Walk Right"
//   0x005FA130  "Crouch"
//   0x005FA148  "Stasis Mine"
//   0x005FA154  "Binoculars"
//   0x005FA170  "Thermal Optics"
//   0x005FA180  "Dino Bait"
//   0x005FA18C  "Mission Re-Cap"
inline constexpr std::string_view kControlFireWeaponLabel = "Fire Weapon";
inline constexpr std::string_view kControlReloadWeaponLabel = "Reload Weapon";
inline constexpr std::string_view kControlNextWeaponLabel = "Next Weapon";
inline constexpr std::string_view kControlChangeWeaponModeLabel = "Change Weapon Mode";
inline constexpr std::string_view kControlCollectDinoLabel = "Collect Dinosaur";
inline constexpr std::string_view kControlWalkForwardLabel = "Walk Forward";
inline constexpr std::string_view kControlWalkBackwardsLabel = "Walk Backwards";
inline constexpr std::string_view kControlWalkLeftLabel = "Walk Left";
inline constexpr std::string_view kControlWalkRightLabel = "Walk Right";
inline constexpr std::string_view kControlCrouchLabel = "Crouch";
inline constexpr std::string_view kControlStasisMineLabel = "Stasis Mine";
inline constexpr std::string_view kControlBinocularsLabel = "Binoculars";
inline constexpr std::string_view kControlThermalOpticsLabel = "Thermal Optics";
inline constexpr std::string_view kControlDinoBaitLabel = "Dino Bait";
inline constexpr std::string_view kControlMissionRecapLabel = "Mission Re-Cap";

// Authentic console/keybind command strings paired with the control labels above
// from _local_disasm/strings_gameplay.txt:
//   0x005FA1B0  "reload"
//   0x005FA1F4  "crouch"
//   0x005FA1FC  "set weapon TSU"        (also 0x005F749C)
//   0x005FA20C  "set weapon callbox"    (also 0x005F74AC)
//   0x005FA220  "set weapon StasisMine" (also 0x005F74C0)
//   0x005FA238  "usebinoculars"
//   0x005FA248  "usenightvision"
//   0x005FA258  "usethermal"
//   0x005FA264  "set weapon bait"       (also 0x005F7504)
//   0x005FA274  "showmission"           (also 0x005F7514)
inline constexpr std::string_view kControlReloadCmd = "reload";
inline constexpr std::string_view kControlCrouchCmd = "crouch";
inline constexpr std::string_view kControlCollectDinoCmd = "set weapon TSU";
inline constexpr std::string_view kControlCallboxCmd = "set weapon callbox";
inline constexpr std::string_view kControlStasisMineCmd = "set weapon StasisMine";
inline constexpr std::string_view kControlBinocularsCmd = "usebinoculars";
inline constexpr std::string_view kControlNightVisionCmd = "usenightvision";
inline constexpr std::string_view kControlThermalOpticsCmd = "usethermal";
inline constexpr std::string_view kControlDinoBaitCmd = "set weapon bait";
inline constexpr std::string_view kControlMissionRecapCmd = "showmission";

struct ControlBindingEntry {
    std::string_view label;
    std::string_view command;
};

inline constexpr std::array<ControlBindingEntry, 10> kDefaultControlBindings = {{
    {kControlReloadWeaponLabel, kControlReloadCmd},
    {kControlCrouchLabel, kControlCrouchCmd},
    {kControlCollectDinoLabel, kControlCollectDinoCmd},
    // Label is descriptive; binary string dump lists "set weapon callbox" at
    // 0x005FA20C / 0x005F74AC without an adjacent display label.
    {"Call Box", kControlCallboxCmd},
    {kControlStasisMineLabel, kControlStasisMineCmd},
    {kControlBinocularsLabel, kControlBinocularsCmd},
    {kControlThermalOpticsLabel, kControlThermalOpticsCmd},
    {kControlDinoBaitLabel, kControlDinoBaitCmd},
    {kControlMissionRecapLabel, kControlMissionRecapCmd},
    {"Night Vision Binoculars", kControlNightVisionCmd},
}};

inline constexpr std::string_view findControlCommand(std::string_view label) noexcept {
    const std::string_view trimmed = trimAscii(label);
    if (trimmed.empty()) {
        return {};
    }
    for (const auto& entry : kDefaultControlBindings) {
        if (entry.label == trimmed) {
            return entry.command;
        }
    }
    return {};
}

inline constexpr std::string_view findControlLabel(std::string_view command) noexcept {
    const std::string_view trimmed = trimAscii(command);
    if (trimmed.empty()) {
        return {};
    }
    for (const auto& entry : kDefaultControlBindings) {
        if (entry.command == trimmed) {
            return entry.label;
        }
    }
    return {};
}

inline std::string_view contractRowTooltip(const ContractEntry& contract) noexcept {
    if (contract.isRandom) {
        return kRandomMissionTip;
    }
    if (contract.isTrophyHunt) {
        return kTrophyMissionTip;
    }
    return kChooseMissionTip;
}

// Formats weapon/equipment UI stat bars using authentic labels from
// _local_disasm/strings_gameplay.txt (0x005F7FF4 "Ammo", 0x005F8004 "Stun").
// Returns empty string when all UI bar values are zero.
inline std::string formatStoreItemStats(const StoreItem& item) {
    if (item.uiRangeBar == 0 && item.uiStunBar == 0 && item.uiAmmoBar == 0) {
        return {};
    }
    std::string out;
    auto appendBar = [&](std::string_view label, std::int64_t val) {
        if (!out.empty()) {
            out += " / ";
        }
        out += label;
        out += ": ";
        out += std::to_string(val);
    };
    if (item.uiRangeBar != 0) {
        appendBar("Range", item.uiRangeBar);
    }
    if (item.uiStunBar != 0) {
        appendBar("Stun", item.uiStunBar);
    }
    if (item.uiAmmoBar != 0) {
        appendBar("Ammo", item.uiAmmoBar);
    }
    return out;
}

inline ScreenViewModel buildMainMenuView(const CareerFlow& flow) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::MainMenu;
    vm.screenKey = std::string(screenName(ScreenId::MainMenu));
    vm.title = "Primal Prey";

    const bool hasProfile = flow.activeProfile().has_value();
    if (hasProfile) {
        const auto& p = *flow.activeProfile();
        vm.creditsBadge = formatCreditsBadge(p.credits);
        vm.backgroundAssetKey = mainMenuUpsellAssetKey(p.unlockedEpisode.baseEpisode);
        const std::string_view hunterName = trimAscii(p.name);
        if (!hunterName.empty()) {
            vm.summaryLines.push_back("Hunter: " + std::string(hunterName));
        }
        vm.summaryLines.push_back("Credits: " + std::to_string(p.credits));
        vm.summaryLines.push_back("Total money earned to date: $" + std::to_string(p.totalEarned));
    } else {
        vm.summaryLines.push_back("No active hunter profile selected.");
    }

    vm.actions.push_back({"profiles", "Select / Create Hunter", true, ScreenId::ProfileSelect, {},
                          std::string(kMainMenuProfilesTip)});
    vm.actions.push_back({"contracts", "Contracts", hasProfile, ScreenId::ContractSelect,
                          hasProfile ? "" : "Select a hunter profile first.",
                          std::string(kMainMenuContractsTip)});
    vm.actions.push_back({"trophy_room", "Trophy Room", hasProfile, ScreenId::TrophyRoom,
                          hasProfile ? "" : "Select a hunter profile first.",
                          std::string(kMainMenuTrophiesTip)});
    vm.actions.push_back({"dinopedia", "Dinopedia", true, ScreenId::Dinopedia, {}});
    vm.actions.push_back({"credits", "Credits", true, ScreenId::Credits, {}});
    vm.actions.push_back({"settings", "Settings", true, std::nullopt, {},
                          "Configure audio, display, and gameplay options."});
    vm.actions.push_back({"exit", "Exit Game", true, std::nullopt, {},
                          "Exit Primal Prey."});
    return vm;
}

inline ScreenViewModel buildProfileSelectView(const std::vector<std::string>& profileNames,
                                              std::string_view activeName = {},
                                              std::string_view lastHunter = {}) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::ProfileSelect;
    vm.screenKey = std::string(screenName(ScreenId::ProfileSelect));
    vm.title = "New Hunter";

    const std::string_view activeTrimmed = trimAscii(activeName);
    const std::string_view lastTrimmed = trimAscii(lastHunter);
    const bool hasActive = !activeTrimmed.empty();
    const bool hasLast = !lastTrimmed.empty();
    if (hasLast) {
        vm.summaryLines.push_back("Last hunter: " + std::string(lastTrimmed));
    }
    std::vector<std::string> seenProfiles;
    for (const auto& name : profileNames) {
        const std::string_view nameTrimmed = trimAscii(name);
        if (nameTrimmed.empty()) {
            continue;
        }
        std::string key = toLowerKey(nameTrimmed);
        if (std::find(seenProfiles.begin(), seenProfiles.end(), key) !=
            seenProfiles.end()) {
            continue;
        }
        seenProfiles.push_back(std::move(key));
        ScreenRow row;
        row.id.assign(nameTrimmed);
        row.title.assign(nameTrimmed);
        row.selected = (hasActive && pp::detail::hunt::iequalsAscii(nameTrimmed, activeTrimmed));
        if (row.selected) {
            row.badge = "Active";
        } else if (hasLast && pp::detail::hunt::iequalsAscii(nameTrimmed, lastTrimmed)) {
            row.badge = "Last";
        }
        vm.rows.push_back(std::move(row));
    }
    vm.summaryLines.push_back("Profiles: " + std::to_string(vm.rows.size()));

    vm.actions.push_back({"create", "NEW HUNTER", true, std::nullopt, {},
                          std::string(kProfileCreateTip)});
    vm.actions.push_back({"delete", "Delete Hunter", hasActive, std::nullopt,
                          hasActive ? "" : "No hunter selected.",
                          std::string(kProfileDeleteTip)});
    vm.actions.push_back({"continue", "Continue to Contracts", hasActive,
                          ScreenId::ContractSelect,
                          hasActive ? "" : "Select or create a hunter.",
                          std::string(kMainMenuContractsTip)});
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

inline bool containsCaseInsensitive(const std::set<std::string>& values,
                                    std::string_view needle) noexcept {
    const std::string_view trimmed = trimAscii(needle);
    if (trimmed.empty()) {
        return false;
    }
    for (const auto& entry : values) {
        if (pp::detail::hunt::iequalsAscii(trimAscii(entry), trimmed)) {
            return true;
        }
    }
    return false;
}

inline ScreenViewModel buildContractSelectView(const CareerFlow& flow,
                                               const CareerCatalog& catalog,
                                               bool enforceEpisodeGate = true) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::ContractSelect;
    vm.screenKey = std::string(screenName(ScreenId::ContractSelect));
    vm.title = std::string(kChooseMissionTitle);

    const auto& profile = flow.activeProfile();
    const auto& selected = flow.selectedContract();
    if (profile.has_value()) {
        vm.creditsBadge = formatCreditsBadge(profile->credits);
        const std::string_view hunterName = trimAscii(profile->name);
        const std::string episodeBadge =
            formatEpisodeBadge(profile->unlockedEpisode.baseEpisode,
                               profile->unlockedEpisode.subEpisode);
        if (!hunterName.empty()) {
            vm.summaryLines.push_back("Hunter: " + std::string(hunterName) + " (" +
                                      episodeBadge + ")");
        } else {
            vm.summaryLines.push_back("Episode: " + episodeBadge);
        }
        vm.summaryLines.push_back("Credits: " + std::to_string(profile->credits));
    }

    std::vector<std::string> seenContracts;
    const std::string_view selectedObjectName =
        selected.has_value() ? trimAscii(selected->objectName) : std::string_view{};
    for (const auto& c : catalog.contracts) {
        const std::string_view objectName = trimAscii(c.objectName);
        if (objectName.empty()) {
            continue;
        }
        std::string key = toLowerKey(objectName);
        if (std::find(seenContracts.begin(), seenContracts.end(), key) !=
            seenContracts.end()) {
            continue;
        }
        seenContracts.push_back(std::move(key));
        ScreenRow row;
        const std::string_view displayName = trimAscii(c.displayName);
        const std::string_view mapName = trimAscii(c.mapName);
        row.id.assign(objectName);
        row.title = !displayName.empty() ? std::string(displayName) : std::string(objectName);
        row.subtitle = (c.isRandom && mapName.empty())
                           ? std::string(kRandomHuntSubtitle)
                           : std::string(mapName);
        row.value = (c.isRandom && c.rewardCredits <= 0)
                        ? std::string{}
                        : (pp::formatMissionPayString(c.rewardCredits, c.specialKind, c.perTakePayFlag) + " Credits");
        row.selected = (!selectedObjectName.empty() &&
                        pp::detail::hunt::iequalsAscii(selectedObjectName, objectName));
        row.previewAssetKey = missionPreviewAssetKey(c);
        row.tooltip = std::string(contractRowTooltip(c));

        const bool completed = profile.has_value() &&
                               containsCaseInsensitive(profile->completedMissions, objectName);
        // Trophy Hunt (Mission18/28/38/48) and Random Hunt (Mission17/27/37/47) are selectable
        // as soon as their base episode is unlocked (sub-episode 1), matching PrimalPrey.exe.
        const int effectiveSubEp = (c.isTrophyHunt || c.isRandom) ? 1 : c.requiredSubEpisode;
        const bool unlocked = !enforceEpisodeGate ||
                              (profile.has_value() &&
                               profile->unlockedEpisode.meets(c.requiredBaseEpisode,
                                                              effectiveSubEp));
        if (completed) {
            row.badge = "Completed";
        } else if (c.isTrophyHunt) {
            row.badge = "Trophy";
        } else if (c.isRandom) {
            row.badge = "Random";
        } else {
            row.badge = formatEpisodeBadge(c.requiredBaseEpisode, c.requiredSubEpisode);
        }
        row.starAssetKey = std::string(missionStarAssetKey(row.selected, completed || row.selected));

        if (!unlocked) {
            row.locked = true;
            row.selectable = false;
            row.lockReason = "Requires " +
                             formatEpisodeBadge(c.requiredBaseEpisode, c.requiredSubEpisode);
        }
        vm.rows.push_back(std::move(row));
    }

    vm.actions.push_back({"loadout", "Loadout / Store", profile.has_value(),
                          ScreenId::LoadoutStore, profile.has_value() ? "" : "No active profile."});
    vm.actions.push_back({"briefing", "Hunt Briefing", selected.has_value(),
                          ScreenId::HuntBriefing,
                          selected.has_value() ? "" : "Select a contract first.",
                          std::string(kHuntTip)});
    vm.actions.push_back({"trophy_room", "Trophy Room", profile.has_value(),
                          ScreenId::TrophyRoom, profile.has_value() ? "" : "No active profile.",
                          std::string(kMainMenuTrophiesTip)});
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToTheMainMenuTip)});
    return vm;
}

inline ScreenViewModel buildLoadoutStoreView(const CareerFlow& flow,
                                             const CareerCatalog& catalog,
                                             const StoreAssetReport* assetReport = nullptr) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::LoadoutStore;
    vm.screenKey = std::string(screenName(ScreenId::LoadoutStore));
    vm.title = std::string(kChooseWeaponsTitle);

    const auto& profile = flow.activeProfile();
    std::size_t equippedWeaponCount = 0u;
    if (profile.has_value()) {
        equippedWeaponCount = profile->equippedWeaponIds.size();
        if (equippedWeaponCount == 0u && hasNonWhitespace(profile->equippedWeaponId)) {
            equippedWeaponCount = 1u;
        }
        vm.creditsBadge = formatCreditsBadge(profile->credits);
        const std::string_view equippedWeapon = trimAscii(profile->equippedWeaponId);
        vm.summaryLines.push_back("Credits: " + std::to_string(profile->credits));
        vm.summaryLines.push_back("Equipped weapon: " +
                                  (!equippedWeapon.empty() ? std::string(equippedWeapon)
                                                           : std::string("None")));
        vm.summaryLines.push_back("Equipped weapons: " +
                                  std::to_string(equippedWeaponCount) + "/" +
                                  std::to_string(kMaxLoadoutWeapons));
        vm.summaryLines.push_back("Equipped gear: " +
                                  std::to_string(profile->equippedEquipmentIds.size()) + "/" +
                                  std::to_string(kMaxLoadoutEquipment));
    }
    if (assetReport != nullptr) {
        vm.summaryLines.push_back(assetReport->summaryLine());
    }

    auto appendItem = [&](const StoreItem& item, bool owned, bool equipped) {
        ScreenRow row;
        const std::string_view itemId = trimAscii(item.id);
        const std::string_view displayName = trimAscii(item.displayName);
        row.id.assign(itemId);
        row.title = !displayName.empty() ? std::string(displayName) : std::string(itemId);
        row.previewAssetKey = storeItemPreviewAssetKey(item);
        row.subtitle = (item.kind == StoreItem::Kind::Weapon) ? "Weapon" : "Equipment";
        if (item.kind == StoreItem::Kind::Weapon) {
            const std::string stats = formatStoreItemStats(item);
            if (!stats.empty()) {
                row.subtitle += " (" + stats + ")";
            }
        }
        if (assetReport != nullptr) {
            const StoreAssetCheck* check = assetReport->find(item.id);
            if (check != nullptr && !check->ok()) {
                row.subtitle += " [Missing asset]";
            }
        }
        row.selected = equipped;

        if (equipped) {
            row.badge = "Equipped";
            row.value = "Owned";
        } else if (owned) {
            row.badge = "Owned";
            row.value = "Owned";
            if (item.kind == StoreItem::Kind::Weapon &&
                profile.has_value() &&
                equippedWeaponCount >= kMaxLoadoutWeapons) {
                row.locked = true;
                row.lockReason = "Max " + std::to_string(kMaxLoadoutWeapons) +
                                 " weapons equipped.";
            } else if (item.kind == StoreItem::Kind::Equipment &&
                       profile.has_value() &&
                       profile->equippedEquipmentIds.size() >= kMaxLoadoutEquipment) {
                row.locked = true;
                row.lockReason = "Max " + std::to_string(kMaxLoadoutEquipment) +
                                 " equipment items equipped.";
            }
        } else {
            row.badge = formatEpisodeBadge(item.baseEpisode, item.subEpisode);
            row.value = std::to_string(item.price) + " Credits";
            if (profile.has_value()) {
                if (!profile->unlockedEpisode.meets(item.baseEpisode, item.subEpisode)) {
                    row.locked = true;
                    row.value = "EPISODE " + std::to_string(item.baseEpisode);
                    row.lockReason = "Requires " +
                                     formatEpisodeBadge(item.baseEpisode, item.subEpisode);
                    row.tooltip = "You don't own this episode.";
                } else if (profile->credits < item.price) {
                    row.locked = true;
                    row.lockReason = std::string(itemId) + " will cost " +
                                     std::to_string(item.price) + " Credits.";
                    row.tooltip = std::string(kNeedMoreMoneyPrompt);
                }
            }
        }
        vm.rows.push_back(std::move(row));
    };

    std::vector<std::string> seenWeapons;
    for (const auto& w : catalog.weapons) {
        const std::string_view itemId = trimAscii(w.id);
        if (itemId.empty()) {
            continue;
        }
        std::string key = toLowerKey(itemId);
        if (std::find(seenWeapons.begin(), seenWeapons.end(), key) != seenWeapons.end()) {
            continue;
        }
        seenWeapons.push_back(std::move(key));
        const bool owned = profile.has_value() &&
                           containsCaseInsensitive(profile->ownedWeapons, itemId);
        const bool equipped = profile.has_value() &&
                              profile->isWeaponEquipped(itemId);
        appendItem(w, owned, equipped);
    }
    std::vector<std::string> seenEquipment;
    for (const auto& e : catalog.equipment) {
        const std::string_view itemId = trimAscii(e.id);
        if (itemId.empty()) {
            continue;
        }
        std::string key = toLowerKey(itemId);
        if (std::find(seenEquipment.begin(), seenEquipment.end(), key) !=
            seenEquipment.end()) {
            continue;
        }
        seenEquipment.push_back(std::move(key));
        const bool owned = profile.has_value() &&
                           containsCaseInsensitive(profile->ownedEquipment, itemId);
        const bool equipped = profile.has_value() &&
                              containsCaseInsensitive(profile->equippedEquipmentIds, itemId);
        appendItem(e, owned, equipped);
    }

    const bool hasContract = flow.selectedContract().has_value();
    vm.actions.push_back({"briefing", "Proceed to Briefing", hasContract,
                          ScreenId::HuntBriefing,
                          hasContract ? "" : "Select a contract first.",
                          std::string(kHuntTip)});
    vm.actions.push_back({"back", "Back to Contracts", true, ScreenId::ContractSelect, {},
                          std::string(kReturnToChooseMissionTip)});
    return vm;
}

inline ScreenViewModel buildHuntBriefingView(const CareerFlow& flow) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::HuntBriefing;
    vm.screenKey = std::string(screenName(ScreenId::HuntBriefing));
    vm.title = "Hunt Briefing";

    const auto& b = flow.currentBriefing();
    if (!b.has_value()) {
        vm.summaryLines.push_back("No briefing prepared.");
        vm.actions.push_back({"back", "Back", true, ScreenId::ContractSelect, {},
                              std::string(kReturnToChooseMissionTip)});
        return vm;
    }

    const std::string_view displayName = trimAscii(b->contractDisplayName);
    const std::string_view hunterName = trimAscii(b->hunterName);
    const std::string_view mapName = trimAscii(b->mapName);
    const std::string_view timeOfDay = trimAscii(b->timeOfDay);
    const std::string_view description = trimAscii(b->description);
    const std::string_view primaryWeapon = trimAscii(b->equippedWeaponId);

    if (!displayName.empty()) {
        vm.title = std::string(displayName);
    }
    if (!hunterName.empty()) {
        vm.summaryLines.push_back("Hunter: " + std::string(hunterName));
    }
    if (!mapName.empty()) {
        vm.summaryLines.push_back("Zone: " + std::string(mapName));
    }
    if (!timeOfDay.empty()) {
        vm.summaryLines.push_back("Time: " + std::string(timeOfDay));
    }
    vm.summaryLines.push_back("Prize money: " +
                              pp::formatMissionPayString(b->rewardCredits, b->specialKind, b->perTakePayFlag));
    if (!description.empty()) {
        vm.summaryLines.push_back(std::string(description));
    }

    vm.rows.push_back({"weapon",
                       !primaryWeapon.empty() ? std::string(primaryWeapon) : "None",
                       "Primary Weapon",
                       "Equipped",
                       {},
                       false,
                       true,
                       false,
                       {}});
    std::vector<std::string_view> seenWeapons;
    if (!primaryWeapon.empty()) {
        seenWeapons.push_back(primaryWeapon);
    }
    for (const auto& w : b->equippedWeaponIds) {
        const std::string_view wTrimmed = trimAscii(w);
        if (wTrimmed.empty() ||
            std::find(seenWeapons.begin(), seenWeapons.end(), wTrimmed) != seenWeapons.end()) {
            continue;
        }
        seenWeapons.push_back(wTrimmed);
        const std::string ws(wTrimmed);
        vm.rows.push_back({ws, ws, "Secondary Weapon", "Equipped", {}, false, true, false, {}});
    }
    std::vector<std::string_view> seenEquipment;
    for (const auto& eq : b->equippedEquipmentIds) {
        const std::string_view eqTrimmed = trimAscii(eq);
        if (eqTrimmed.empty() ||
            std::find(seenEquipment.begin(), seenEquipment.end(), eqTrimmed) !=
                seenEquipment.end()) {
            continue;
        }
        seenEquipment.push_back(eqTrimmed);
        const std::string eqs(eqTrimmed);
        vm.rows.push_back({eqs, eqs, "Equipment", "Equipped", {}, false, true, false, {}});
    }

    vm.actions.push_back({"launch", "Launch Hunt", true, ScreenId::Loading, {},
                          std::string(kHuntTip)});
    vm.actions.push_back({"loadout", "Change Loadout", true, ScreenId::LoadoutStore, {}});
    vm.actions.push_back({"back", "Back to Contracts", true, ScreenId::ContractSelect, {},
                          std::string(kReturnToChooseMissionTip)});
    return vm;
}

// Loading screen view model mirroring screens.scr:loadingscreen (0x005F5FD4) /
// SLoadingScreen (0x005FA5A8).
inline ScreenViewModel buildLoadingView(const CareerFlow& flow) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::Loading;
    vm.screenKey = std::string(screenName(ScreenId::Loading));
    vm.title = std::string(kLoadingProgressText);

    const bool hasProfile = flow.activeProfile().has_value();
    const bool isTrophyHunt =
        flow.selectedContract().has_value() && flow.selectedContract()->isTrophyHunt;
    vm.backgroundAssetKey = loadingBackgroundAssetKey(isTrophyHunt);
    const auto& b = flow.currentBriefing();
    const bool hasBriefing = b.has_value();
    if (hasBriefing) {
        const std::string_view hunterName = trimAscii(b->hunterName);
        if (!hunterName.empty()) {
            vm.summaryLines.push_back("Hunter: " + std::string(hunterName));
        }
        const std::string_view displayName = trimAscii(b->contractDisplayName);
        const std::string_view objectName = trimAscii(b->contractObjectName);
        const std::string_view missionLabel = !displayName.empty() ? displayName : objectName;
        if (!missionLabel.empty()) {
            vm.summaryLines.push_back("Mission: " + std::string(missionLabel));
        }
        const std::string_view mapName = trimAscii(b->mapName);
        if (!mapName.empty()) {
            vm.summaryLines.push_back("Zone: " + std::string(mapName));
        }
        const std::string_view timeOfDay = trimAscii(b->timeOfDay);
        if (!timeOfDay.empty()) {
            vm.summaryLines.push_back("Time: " + std::string(timeOfDay));
        }
    } else {
        vm.summaryLines.push_back("No hunt briefing prepared.");
    }

    vm.actions.push_back({"enter_hunt", "Enter Hunt", hasBriefing, ScreenId::InHunt,
                          hasBriefing ? "" : "No hunt briefing prepared."});
    vm.actions.push_back({"cancel", "Cancel", hasProfile, ScreenId::ContractSelect,
                          hasProfile ? "" : "Select a hunter profile first.",
                          std::string(kReturnToChooseMissionTip)});
    return vm;
}

// Active hunt handoff view model for ScreenId::InHunt.
inline ScreenViewModel buildInHuntView(const CareerFlow& flow) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::InHunt;
    vm.screenKey = std::string(screenName(ScreenId::InHunt));
    vm.title = "Hunt In Progress";

    const auto& b = flow.currentBriefing();
    if (b.has_value()) {
        const std::string_view hunterName = trimAscii(b->hunterName);
        if (!hunterName.empty()) {
            vm.summaryLines.push_back("Hunter: " + std::string(hunterName));
        }
        const std::string_view displayName = trimAscii(b->contractDisplayName);
        const std::string_view objectName = trimAscii(b->contractObjectName);
        const std::string_view missionLabel = !displayName.empty() ? displayName : objectName;
        if (!missionLabel.empty()) {
            vm.summaryLines.push_back("Mission: " + std::string(missionLabel));
        }
        const std::string_view mapName = trimAscii(b->mapName);
        if (!mapName.empty()) {
            vm.summaryLines.push_back("Zone: " + std::string(mapName));
        }
    } else {
        vm.summaryLines.push_back("Active hunt session.");
    }

    vm.actions.push_back({"main_menu", "Abort to Main Menu", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

// Credits screen view model mirroring screens.scr:credits (0x005F04D4) /
// credit_screen (0x005EE338).
inline ScreenViewModel buildCreditsView() {
    ScreenViewModel vm;
    vm.screenId = ScreenId::Credits;
    vm.screenKey = std::string(screenName(ScreenId::Credits));
    vm.title = std::string(kCreditsTitle);
    vm.summaryLines.push_back("Primal Prey");
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

inline ScreenViewModel buildPostHuntSummaryView(const CareerFlow& flow) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::PostHuntSummary;
    vm.screenKey = std::string(screenName(ScreenId::PostHuntSummary));

    const auto& outcome = flow.lastOutcome();
    if (!outcome.has_value()) {
        vm.title = "Hunt Summary";
        vm.summaryLines.push_back("No hunt outcome recorded.");
        vm.actions.push_back({"main_menu", "Main Menu", true, ScreenId::MainMenu, {},
                              std::string(kReturnToMainMenuTip)});
        return vm;
    }

    vm.title = outcome->succeeded ? "Mission Complete" : "Mission Failed";
    if (outcome->succeeded) {
        vm.summaryLines.push_back(std::string(kMissionCompleteBonusPrompt));
    }
    const std::string_view missionObj = trimAscii(outcome->missionObjectName);
    if (!missionObj.empty()) {
        vm.summaryLines.push_back("Mission: " + std::string(missionObj));
    }
    vm.summaryLines.push_back("Prize money: " + std::to_string(outcome->prizeMoney));
    vm.summaryLines.push_back("Elapsed: " + std::to_string(outcome->elapsedSeconds) + "s");
    if (flow.activeProfile().has_value()) {
        vm.summaryLines.push_back("Total money earned to date: $" +
                                  std::to_string(flow.activeProfile()->totalEarned));
    }
    if (outcome->trophy.has_value()) {
        const auto& t = *outcome->trophy;
        const std::string_view speciesTrimmed = trimAscii(t.species);
        const std::string_view sexTrimmed = trimAscii(t.sex);
        const std::string displaySpecies =
            !speciesTrimmed.empty() ? std::string(speciesTrimmed) : std::string("Unknown");
        ScreenRow trophyRow;
        trophyRow.id = displaySpecies;
        trophyRow.title = displaySpecies;
        trophyRow.subtitle = !sexTrimmed.empty() ? std::string(sexTrimmed) : "unknown";
        trophyRow.badge = "Trophy";
        trophyRow.value = std::to_string(t.weight) + " lbs";
        trophyRow.selectable = false;
        trophyRow.selected = true;
        trophyRow.previewAssetKey = trophySignAssetKey(t.species);
        vm.rows.push_back(std::move(trophyRow));
    }

    vm.actions.push_back({"trophy_room", "Trophy Room", true, ScreenId::TrophyRoom, {},
                          std::string(kMainMenuTrophiesTip)});
    vm.actions.push_back({"contracts", "Contracts", true, ScreenId::ContractSelect, {},
                          std::string(kMainMenuContractsTip)});
    vm.actions.push_back({"main_menu", "Main Menu", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

inline ScreenViewModel buildTrophyRoomView(const TrophyRoomGallery& gallery,
                                           TrophySortOrder sort = TrophySortOrder::SlotIndex,
                                           std::string_view speciesFilter = {}) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::TrophyRoom;
    vm.screenKey = std::string(screenName(ScreenId::TrophyRoom));
    vm.title = "Trophy Room";
    vm.summaryLines.push_back("Trophies: " + std::to_string(gallery.totalCount()));
    vm.summaryLines.push_back("Species: " + std::to_string(gallery.speciesCount()));
    vm.summaryLines.push_back("Sort: " + std::string(sortOrderName(sort)));
    const std::string_view filterTrimmed = trimAscii(speciesFilter);
    const bool hasFilter = !filterTrimmed.empty();
    if (hasFilter) {
        vm.summaryLines.push_back("Filter: " + std::string(filterTrimmed));
    }

    for (const auto* s : gallery.filteredSigns(sort, filterTrimmed)) {
        const std::string_view speciesTrimmed = trimAscii(s->trophy.species);
        const std::string_view missionTrimmed = trimAscii(s->missionLabel);
        ScreenRow row;
        row.id = s->actorName;
        row.title = !speciesTrimmed.empty() ? std::string(speciesTrimmed) : "Unknown";
        row.subtitle = !missionTrimmed.empty() ? (s->sexLabel + " - " + std::string(missionTrimmed))
                                               : s->sexLabel;
        row.badge = s->isPersonalBestForSpecies ? "Best" : "Trophy";
        row.value = s->weightLabel;
        row.previewAssetKey = s->signAssetKey;
        vm.rows.push_back(std::move(row));
    }
    if (hasFilter) {
        vm.summaryLines.push_back("Showing: " + std::to_string(vm.rows.size()));
    }

    vm.actions.push_back({"cycle_sort", "Sort: " + std::string(sortOrderName(sort)), true, std::nullopt, {}});
    vm.actions.push_back({"sort_slot", "Sort by Slot", true, std::nullopt, {}});
    vm.actions.push_back({"sort_weight", "Sort by Weight", true, std::nullopt, {}});
    vm.actions.push_back({"sort_species", "Sort by Species", true, std::nullopt, {}});
    vm.actions.push_back({"clear_filter", "Clear Filter", hasFilter, std::nullopt,
                          hasFilter ? "" : "No species filter active."});
    vm.actions.push_back({"dinopedia", "Dinopedia", true, ScreenId::Dinopedia, {}});
    vm.actions.push_back({"contracts", "Contracts", true, ScreenId::ContractSelect, {},
                          std::string(kMainMenuContractsTip)});
    vm.actions.push_back({"main_menu", "Main Menu", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

inline ScreenViewModel buildDinopediaView(const DinopediaCatalog& catalog,
                                          std::optional<bool> carnivoreFilter = std::nullopt,
                                          bool hasActiveProfile = true) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::Dinopedia;
    vm.screenKey = std::string(screenName(ScreenId::Dinopedia));
    vm.title = "Dinopedia";

    const auto& cards = catalog.cards();
    std::vector<std::string> seenSpecies;
    for (const auto& c : cards) {
        if (carnivoreFilter.has_value() && c.isCarnivore != *carnivoreFilter) {
            continue;
        }
        const std::string_view speciesName = trimAscii(c.speciesName);
        if (speciesName.empty()) {
            continue;
        }
        const std::string key = toLowerKey(speciesName);
        if (std::find(seenSpecies.begin(), seenSpecies.end(), key) != seenSpecies.end()) {
            continue;
        }
        seenSpecies.push_back(key);
        ScreenRow row;
        row.id.assign(speciesName);
        row.title.assign(speciesName);
        row.subtitle = std::string(trimAscii(c.description));
        row.badge = c.isCarnivore ? "Carnivore" : "Herbivore";
        row.previewAssetKey = dinopediaPreviewAssetKey(speciesName);
        if (c.weightLbs.valid) {
            row.value = std::to_string(c.weightLbs.minValue()) + "-" +
                        std::to_string(c.weightLbs.maxValue()) + " lbs";
        }
        vm.rows.push_back(std::move(row));
    }

    vm.summaryLines.push_back("Entries: " + std::to_string(vm.rows.size()));
    if (carnivoreFilter.has_value()) {
        vm.summaryLines.push_back(*carnivoreFilter ? "Filter: Carnivores" : "Filter: Herbivores");
    }
    vm.actions.push_back({"filter_carnivore", "Carnivores", true, std::nullopt, {}});
    vm.actions.push_back({"filter_herbivore", "Herbivores", true, std::nullopt, {}});
    vm.actions.push_back({"clear_diet_filter", "All Species", carnivoreFilter.has_value(),
                          std::nullopt,
                          carnivoreFilter.has_value() ? "" : "No diet filter active."});
    vm.actions.push_back({"trophy_room", "Trophy Room", hasActiveProfile, ScreenId::TrophyRoom,
                          hasActiveProfile ? "" : "Select a hunter profile first.",
                          std::string(kMainMenuTrophiesTip)});
    vm.actions.push_back({"main_menu", "Main Menu", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

// Renderer-agnostic snapshot of verified config.cfg cvars (_local_disasm/strings_gameplay.txt):
//   0x005F4EA0  last_hunter
//   0x005F8950  last_mission
//   0x005EEBE8  game_autoreload
//   0x005EECFC  cl_hud
//   0x005EED28  cl_ammostring
//   0x005EED4C  cl_huddepth
//   0x005EEE04  cl_showwind
//   0x005EEE38  cl_scopeindex
//   0x005EEE5C  cl_fov
//   0x005F0508  interfacemusic (also 0x005F5FB0 / 0x005F60F8 / 0x005F9FA0)
//   0x005F57C4  quickexitmenu (also 0x005F5F58)
//   0x006023F8  snd_3denabled (-- Sound settings 0x006024AD)
//   0x00602470  snd_music
//   0x005F4EAC  ambient_animals (also ambientanimals 0x005F04A4)
//   0x0060024C  gfx_fastscopes
//   0x00602408  snd_3dresolution
//   0x0060241C  snd_3dsoftware
//   0x006095B4  inp_aiming_nload
//   0x00609680  inp_slope
//   0x005EEE24  cl_lgunimage
//   0x0060005C  cfg_sysprofile
//   0x005EEBC0  game_projectiles
struct SettingsSnapshot {
    std::string lastHunter;
    std::string lastMission;
    bool hudEnabled = true;
    bool ammoStringEnabled = true;
    std::int32_t hudDepth = 0;
    bool showWindEnabled = true;
    std::int32_t scopeIndex = 0;
    std::int32_t fov = 90;
    bool autoReloadEnabled = true;
    bool interfaceMusicEnabled = true;
    bool quickExitMenuEnabled = false;
    bool sound3DEnabled = true;
    bool soundMusicEnabled = true;
    bool ambientAnimalsEnabled = true;
    bool fastScopesEnabled = false;
    // PLACEHOLDER: pending PrimalPrey.exe parity for default values of
    // snd_3dresolution, snd_3dsoftware, inp_aiming_nload, inp_slope,
    // cl_lgunimage, cfg_sysprofile, and game_projectiles.
    std::int32_t sound3DResolution = 0;
    bool sound3DSoftware = false;
    bool inputAimingNoLoad = false;
    bool inputSlopeEnabled = true;
    bool leftGunImage = false;
    std::int32_t systemProfile = 0;
    bool gameProjectilesEnabled = true;
    // Live loop / host settings persisted in sandbox config.cfg.
    bool borderlessFullscreen = true;    // true = Borderless Fullscreen, false = Windowed
    std::int32_t resolutionWidth = 1920;
    std::int32_t resolutionHeight = 1080;
    bool vsyncEnabled = true;
    std::int32_t fpsCap = 120;           // default 120 FPS cap (0 = Uncapped, else 60/120/144/165/240)
    std::int32_t masterVolume = 100;     // [0..100] percent
    std::int32_t mouseSensitivity = 100; // [20..300] percent
    bool invertMouseY = false;
    // Fog option: 0 = Original (authentic Primal Prey atmospheric fog), 1 = Reduced, 2 = Off.
    std::int32_t fogMode = 0;
    // Optional retro CRT monitor scanlines (menus only). Default Off to match original Primal Prey 1:1
    // (original pp_screen_02.bmp and OBS recordings have flat dark-green monitor glass with no CRT filter).
    bool menuCrtFilterEnabled = false;
    // Modern graphics options (defaults reproduce the original look).
    std::int32_t msaaSamples = 0;     // 0 = Off, 2, 4, 8
    std::int32_t anisoLevel = 0;      // 0 = Off, 4, 8, 16
    std::int32_t drawDistance = 0;    // 0 = Original, 1 = Extended, 2 = Far, 3 = Max
    std::int32_t shadowMode = 0;      // 0 = Off, 1 = Classic, 2 = Dynamic
    bool reflectionsEnabled = false;  // Water & Gun reflections
};

inline bool operator==(const SettingsSnapshot& a, const SettingsSnapshot& b) noexcept {
    return a.lastHunter == b.lastHunter &&
           a.lastMission == b.lastMission &&
           a.hudEnabled == b.hudEnabled &&
           a.ammoStringEnabled == b.ammoStringEnabled &&
           a.hudDepth == b.hudDepth &&
           a.showWindEnabled == b.showWindEnabled &&
           a.scopeIndex == b.scopeIndex &&
           a.fov == b.fov &&
           a.autoReloadEnabled == b.autoReloadEnabled &&
           a.interfaceMusicEnabled == b.interfaceMusicEnabled &&
           a.quickExitMenuEnabled == b.quickExitMenuEnabled &&
           a.sound3DEnabled == b.sound3DEnabled &&
           a.soundMusicEnabled == b.soundMusicEnabled &&
           a.ambientAnimalsEnabled == b.ambientAnimalsEnabled &&
           a.fastScopesEnabled == b.fastScopesEnabled &&
           a.sound3DResolution == b.sound3DResolution &&
           a.sound3DSoftware == b.sound3DSoftware &&
           a.inputAimingNoLoad == b.inputAimingNoLoad &&
           a.inputSlopeEnabled == b.inputSlopeEnabled &&
           a.leftGunImage == b.leftGunImage &&
           a.systemProfile == b.systemProfile &&
           a.gameProjectilesEnabled == b.gameProjectilesEnabled &&
           a.borderlessFullscreen == b.borderlessFullscreen &&
           a.resolutionWidth == b.resolutionWidth &&
           a.resolutionHeight == b.resolutionHeight &&
           a.vsyncEnabled == b.vsyncEnabled &&
           a.fpsCap == b.fpsCap &&
           a.masterVolume == b.masterVolume &&
           a.mouseSensitivity == b.mouseSensitivity &&
           a.invertMouseY == b.invertMouseY &&
           a.fogMode == b.fogMode &&
           a.menuCrtFilterEnabled == b.menuCrtFilterEnabled &&
           a.msaaSamples == b.msaaSamples &&
           a.anisoLevel == b.anisoLevel &&
           a.drawDistance == b.drawDistance &&
           a.shadowMode == b.shadowMode &&
           a.reflectionsEnabled == b.reflectionsEnabled;
}
inline bool operator!=(const SettingsSnapshot& a, const SettingsSnapshot& b) noexcept { return !(a == b); }

inline ScreenViewModel buildSettingsView(const SettingsSnapshot& s) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::MainMenu;
    vm.screenKey = "settings";
    vm.title = "Settings";
    const std::string_view lastHunter = trimAscii(s.lastHunter);
    if (!lastHunter.empty()) {
        vm.summaryLines.push_back("Last hunter: " + std::string(lastHunter));
    }
    const std::string_view lastMission = trimAscii(s.lastMission);
    if (!lastMission.empty()) {
        vm.summaryLines.push_back("Last mission: " + std::string(lastMission));
    }

    vm.rows.push_back({"cl_hud", "HUD", "Display on-screen HUD", {}, s.hudEnabled ? "On" : "Off", true, s.hudEnabled, false, {}});
    vm.rows.push_back({"cl_ammostring", "Ammo String", "Display ammo text readout", {}, s.ammoStringEnabled ? "On" : "Off", true, s.ammoStringEnabled, false, {}});
    vm.rows.push_back({"cl_huddepth", "HUD Depth", "HUD depth layer", {}, std::to_string(s.hudDepth), true, false, false, {}});
    vm.rows.push_back({"cl_showwind", "Show Wind", "Display wind indicator", {}, s.showWindEnabled ? "On" : "Off", true, s.showWindEnabled, false, {}});
    vm.rows.push_back({"cl_scopeindex", "Scope Index", "Selected scope reticle", {}, std::to_string(s.scopeIndex), true, false, false, {}});
    vm.rows.push_back({"cl_fov", "Field of View", "Camera FOV degrees", {}, std::to_string(s.fov), true, false, false, {}});
    vm.rows.push_back({"game_autoreload", "Auto Reload", "Reload weapon automatically", {}, s.autoReloadEnabled ? "On" : "Off", true, s.autoReloadEnabled, false, {}});
    {
        ScreenRow musicRow;
        musicRow.id = "interfacemusic";
        musicRow.title = "Interface Music";
        musicRow.subtitle = "Play menu music";
        musicRow.value = s.interfaceMusicEnabled ? "On" : "Off";
        musicRow.selectable = true;
        musicRow.selected = s.interfaceMusicEnabled;
        musicRow.tooltip = std::string(s.interfaceMusicEnabled ? kSetMusicOnTip : kSetMusicOffTip);
        vm.rows.push_back(std::move(musicRow));
    }
    {
        ScreenRow quickExitRow;
        quickExitRow.id = "quickexitmenu";
        quickExitRow.title = "Quick Exit Menu";
        quickExitRow.subtitle = "Skip exit confirmation";
        quickExitRow.value = s.quickExitMenuEnabled ? "On" : "Off";
        quickExitRow.selectable = true;
        quickExitRow.selected = s.quickExitMenuEnabled;
        vm.rows.push_back(std::move(quickExitRow));
    }
    {
        ScreenRow sound3DRow;
        sound3DRow.id = "snd_3denabled";
        sound3DRow.title = "3D Sound";
        sound3DRow.subtitle = "Enable 3D sound buffers";
        sound3DRow.value = s.sound3DEnabled ? "On" : "Off";
        sound3DRow.selectable = true;
        sound3DRow.selected = s.sound3DEnabled;
        sound3DRow.tooltip = std::string(s.sound3DEnabled ? kSet3DSoundOnTip : kSet3DSoundOffTip);
        vm.rows.push_back(std::move(sound3DRow));
    }
    {
        ScreenRow soundMusicRow;
        soundMusicRow.id = "snd_music";
        soundMusicRow.title = "In-Game Music";
        soundMusicRow.subtitle = "Enable soundtrack music";
        soundMusicRow.value = s.soundMusicEnabled ? "On" : "Off";
        soundMusicRow.selectable = true;
        soundMusicRow.selected = s.soundMusicEnabled;
        soundMusicRow.tooltip = std::string(s.soundMusicEnabled ? kSetMusicOnTip : kSetMusicOffTip);
        vm.rows.push_back(std::move(soundMusicRow));
    }
    {
        ScreenRow ambientRow;
        ambientRow.id = "ambient_animals";
        ambientRow.title = "Ambient Animals";
        ambientRow.subtitle = "Display ambient wildlife";
        ambientRow.value = s.ambientAnimalsEnabled ? "On" : "Off";
        ambientRow.selectable = true;
        ambientRow.selected = s.ambientAnimalsEnabled;
        ambientRow.tooltip = std::string(s.ambientAnimalsEnabled ? kSetAmbientAnimalsOnTip
                                                                 : kSetAmbientAnimalsOffTip);
        vm.rows.push_back(std::move(ambientRow));
    }
    {
        ScreenRow fastScopesRow;
        fastScopesRow.id = "gfx_fastscopes";
        fastScopesRow.title = "Fast Scopes";
        fastScopesRow.subtitle = "Use fast scope rendering";
        fastScopesRow.value = s.fastScopesEnabled ? "On" : "Off";
        fastScopesRow.selectable = true;
        fastScopesRow.selected = s.fastScopesEnabled;
        vm.rows.push_back(std::move(fastScopesRow));
    }
    {
        ScreenRow sound3DResRow;
        sound3DResRow.id = "snd_3dresolution";
        sound3DResRow.title = "3D Sound Resolution";
        sound3DResRow.subtitle = "3D audio spatialization resolution";
        sound3DResRow.value = std::to_string(s.sound3DResolution);
        sound3DResRow.selectable = true;
        vm.rows.push_back(std::move(sound3DResRow));
    }
    {
        ScreenRow sound3DSwRow;
        sound3DSwRow.id = "snd_3dsoftware";
        sound3DSwRow.title = "Software 3D Sound";
        sound3DSwRow.subtitle = "Use software 3D audio mixing";
        sound3DSwRow.value = s.sound3DSoftware ? "On" : "Off";
        sound3DSwRow.selectable = true;
        sound3DSwRow.selected = s.sound3DSoftware;
        vm.rows.push_back(std::move(sound3DSwRow));
    }
    {
        ScreenRow aimingNoLoadRow;
        aimingNoLoadRow.id = "inp_aiming_nload";
        aimingNoLoadRow.title = "Aiming No-Load";
        aimingNoLoadRow.subtitle = "Disable aiming input load delay";
        aimingNoLoadRow.value = s.inputAimingNoLoad ? "On" : "Off";
        aimingNoLoadRow.selectable = true;
        aimingNoLoadRow.selected = s.inputAimingNoLoad;
        vm.rows.push_back(std::move(aimingNoLoadRow));
    }
    {
        ScreenRow slopeRow;
        slopeRow.id = "inp_slope";
        slopeRow.title = "Input Slope";
        slopeRow.subtitle = "Apply input slope sensitivity curve";
        slopeRow.value = s.inputSlopeEnabled ? "On" : "Off";
        slopeRow.selectable = true;
        slopeRow.selected = s.inputSlopeEnabled;
        vm.rows.push_back(std::move(slopeRow));
    }
    {
        ScreenRow lgunRow;
        lgunRow.id = "cl_lgunimage";
        lgunRow.title = "Left-Hand Gun Image";
        lgunRow.subtitle = "Display left-handed weapon image";
        lgunRow.value = s.leftGunImage ? "On" : "Off";
        lgunRow.selectable = true;
        lgunRow.selected = s.leftGunImage;
        vm.rows.push_back(std::move(lgunRow));
    }
    {
        ScreenRow sysProfileRow;
        sysProfileRow.id = "cfg_sysprofile";
        sysProfileRow.title = "System Profile";
        sysProfileRow.subtitle = "Hardware configuration profile";
        sysProfileRow.value = std::to_string(s.systemProfile);
        sysProfileRow.selectable = true;
        vm.rows.push_back(std::move(sysProfileRow));
    }
    {
        ScreenRow projectilesRow;
        projectilesRow.id = "game_projectiles";
        projectilesRow.title = "Game Projectiles";
        projectilesRow.subtitle = "Enable physical projectile simulation";
        projectilesRow.value = s.gameProjectilesEnabled ? "On" : "Off";
        projectilesRow.selectable = true;
        projectilesRow.selected = s.gameProjectilesEnabled;
        vm.rows.push_back(std::move(projectilesRow));
    }

    vm.actions.push_back({"save_settings", "Save Settings", true, std::nullopt, {},
                          std::string(kSettingsApplyTip)});
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kSettingsCancelTip)});
    return vm;
}

struct ActiveControlBind {
    std::string key;
    std::string primaryCommand;
    std::string secondaryCommand;
};

// Renderer-agnostic controls/keybind reference view model built from the
// authentic control labels (0x005FA0A8-0x005FA18C) and console commands
// (0x005FA1B0-0x005FA274) in _local_disasm/strings_gameplay.txt.
inline ScreenViewModel buildControlsView(const std::vector<ActiveControlBind>& activeBinds) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::MainMenu;
    vm.screenKey = "controls";
    vm.title = "Controls";
    vm.summaryLines.push_back("Bindings: " + std::to_string(kDefaultControlBindings.size()));
    std::size_t activeBindCount = 0u;
    auto isActiveBind = [](const ActiveControlBind& b) noexcept {
        return !trimAscii(b.key).empty() &&
               (!trimAscii(b.primaryCommand).empty() || !trimAscii(b.secondaryCommand).empty());
    };
    for (const auto& b : activeBinds) {
        if (isActiveBind(b)) {
            ++activeBindCount;
        }
    }
    if (activeBindCount > 0u) {
        vm.summaryLines.push_back("Active key binds: " + std::to_string(activeBindCount));
    }

    auto collectKeysForCommand = [&](std::string_view cmd) {
        std::string keys;
        std::vector<std::string_view> seenKeys;
        for (const auto& b : activeBinds) {
            const std::string_view key = trimAscii(b.key);
            if (key.empty()) {
                continue;
            }
            if (trimAscii(b.primaryCommand) == cmd || trimAscii(b.secondaryCommand) == cmd) {
                if (std::find(seenKeys.begin(), seenKeys.end(), key) != seenKeys.end()) {
                    continue;
                }
                seenKeys.push_back(key);
                if (!keys.empty()) {
                    keys += ", ";
                }
                keys.append(key);
            }
        }
        return keys;
    };

    for (const auto& binding : kDefaultControlBindings) {
        ScreenRow row;
        row.id = std::string(binding.command);
        row.title = std::string(binding.label);
        row.value = std::string(binding.command);
        if (activeBindCount > 0u) {
            const std::string keys = collectKeysForCommand(binding.command);
            row.selected = !keys.empty();
            row.subtitle = keys.empty() ? "Unbound" : ("Bound: " + keys);
        }
        vm.rows.push_back(std::move(row));
    }

    // Surface any active config.cfg binds whose commands are not in kDefaultControlBindings
    // so custom keybinds are never silently hidden from the UI.
    std::vector<std::string> customCommands;
    for (const auto& b : activeBinds) {
        if (trimAscii(b.key).empty()) {
            continue;
        }
        auto addIfCustom = [&](std::string_view rawCmd) {
            const std::string_view cmd = trimAscii(rawCmd);
            if (cmd.empty()) {
                return;
            }
            if (!findControlLabel(cmd).empty()) {
                return;
            }
            if (std::find(customCommands.begin(), customCommands.end(), cmd) ==
                customCommands.end()) {
                customCommands.emplace_back(cmd);
            }
        };
        addIfCustom(b.primaryCommand);
        addIfCustom(b.secondaryCommand);
    }
    for (const auto& cmd : customCommands) {
        const std::string keys = collectKeysForCommand(cmd);
        ScreenRow row;
        row.id = cmd;
        row.title = cmd;
        row.value = cmd;
        row.selected = true;
        row.subtitle = "Custom bind: " + keys;
        vm.rows.push_back(std::move(row));
    }

    if (activeBindCount > 0u) {
        vm.actions.push_back({"clear_binds", "Clear All Binds", true, ScreenId::MainMenu, {},
                              "Remove all active key binds from config.cfg"});
    }
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

inline ScreenViewModel buildControlsView() {
    static const std::vector<ActiveControlBind> kEmptyBinds;
    return buildControlsView(kEmptyBinds);
}

struct ActiveLayoutDirective {
    std::string mode;      // e.g. "s" (show), "sm" (show modal), or "h" (hide)
    std::string target;    // e.g. "screen:mainmenu" or "gameinfo"
    std::string screenRef; // e.g. "mainmenu.scr" or "screens.scr:credits"
};

struct AuthenticLayoutEntry {
    std::string_view mode;
    std::string_view target;
    std::string_view screenRef;
    std::string_view label;
};

// Authentic `layout <mode> <target> <screenRef>` directives extracted from
// _local_disasm/strings_gameplay.txt (each target appears once with its default
// or primary authentic directive).
inline constexpr std::array<AuthenticLayoutEntry, 14> kAuthenticLayouts{{
    {"s", "screen:mainmenu", "mainmenu.scr", "Main Menu"},                              // 0x005F0269
    {"s", "screen:create_hunter", "screens.scr:createhunter", "Create Hunter"},         // 0x005F8900
    {"h", "create_hunter", "screens.scr:confirmdeletehunter", "Confirm Delete Hunter"}, // 0x005F1200
    {"sm", "dialog:entername", "screens.scr:GetHunterName", "Enter Hunter Name"},       // 0x005F7888
    {"s", "screen:mission_select", "screens.scr:choosemission", "Choose Mission"},      // 0x005F6158
    {"s", "screen:loading_screen", "screens.scr:loadingscreen", "Loading Screen"},      // 0x005F5FD4
    {"s", "loadscreen", "screens.scr:loading", "Loading Overlay"},                      // 0x005F88B0
    {"s", "screen:dinopedia_screen", "screens.scr:dinopedia", "Dinopedia"},             // 0x005FC6C4
    {"s", "screen:credit_screen", "screens.scr:credits", "Credits"},                    // 0x005F04D4
    {"s", "hud", "screens.scr:hudtime", "HUD Timer"},                                   // 0x005F563C
    {"s", "hudweapon", "screens.scr:hudweapon", "HUD Weapon"},                          // 0x005F10E4
    {"s", "hudcallbox", "screens.scr:hudcallbox", "HUD Callbox"},                       // 0x005F18E4
    {"s", "binocinfo", "screens.scr:hiresbinoc", "Binoculars Info"},                    // 0x005F16B8
    {"s", "gameinfo", "screens.scr:missioncompletedialog", "Mission Complete Dialog"},  // 0x005F543C
}};

inline bool isAuthenticLayoutMode(std::string_view mode) noexcept {
    const std::string_view trimmed = trimAscii(mode);
    return trimmed == "s" || trimmed == "sm" || trimmed == "h";
}

inline std::string formatLayoutModeLabel(std::string_view mode) {
    const std::string_view trimmed = trimAscii(mode);
    if (trimmed == "s") {
        return "Show";
    }
    if (trimmed == "sm") {
        return "Show (Modal)";
    }
    if (trimmed == "h") {
        return "Hide";
    }
    if (trimmed.empty()) {
        return "Mode: <unset>";
    }
    return "Mode: " + std::string(trimmed);
}

inline const AuthenticLayoutEntry* findAuthenticLayout(std::string_view target) noexcept {
    const std::string_view trimmed = trimAscii(target);
    if (trimmed.empty()) {
        return nullptr;
    }
    for (const auto& entry : kAuthenticLayouts) {
        if (entry.target == trimmed) {
            return &entry;
        }
    }
    return nullptr;
}

inline const AuthenticLayoutEntry* findAuthenticLayoutByScreenRef(
    std::string_view screenRef) noexcept {
    const std::string_view trimmed = trimAscii(screenRef);
    if (trimmed.empty()) {
        return nullptr;
    }
    for (const auto& entry : kAuthenticLayouts) {
        if (entry.screenRef == trimmed) {
            return &entry;
        }
    }
    return nullptr;
}

inline bool isAuthenticLayoutTarget(std::string_view target) noexcept {
    return findAuthenticLayout(target) != nullptr;
}

// Renderer-agnostic layout directive view model built from active config.cfg
// `layout <mode> <target> <screenRef>` records.
// Binary / string citations (_local_disasm/strings_gameplay.txt):
//   0x005F0269  "layout s screen:mainmenu mainmenu.scr"
//   0x005F04D4  "layout s screen:credit_screen screens.scr:credits"
//   0x005F1200  "layout h create_hunter screens.scr:confirmdeletehunter"
//   0x005F7888  "layout sm dialog:entername screens.scr:GetHunterName"
inline ScreenViewModel buildLayoutsView(
    const std::vector<ActiveLayoutDirective>& activeLayouts) {
    ScreenViewModel vm;
    vm.screenId = ScreenId::MainMenu;
    vm.screenKey = "layouts";
    vm.title = "Layouts";

    struct DedupLayout {
        std::string_view target;
        std::string_view mode;
        std::string_view screenRef;
    };
    std::vector<DedupLayout> uniqueLayouts;
    for (const auto& layout : activeLayouts) {
        const std::string_view target = trimAscii(layout.target);
        if (target.empty()) {
            continue;
        }
        const std::string_view mode = trimAscii(layout.mode);
        const std::string_view screenRef = trimAscii(layout.screenRef);
        auto it = std::find_if(uniqueLayouts.begin(), uniqueLayouts.end(),
                               [target](const DedupLayout& entry) {
                                   return entry.target == target;
                               });
        if (it != uniqueLayouts.end()) {
            it->mode = mode;
            it->screenRef = screenRef;
        } else {
            uniqueLayouts.push_back({target, mode, screenRef});
        }
    }

    std::size_t shownCount = 0u;
    std::size_t hiddenCount = 0u;
    for (const auto& layout : uniqueLayouts) {
        const std::string_view target = layout.target;
        const std::string_view mode = layout.mode;
        const std::string_view screenRef = layout.screenRef;
        ScreenRow row;
        row.id.assign(target);
        row.title.assign(target);
        row.value.assign(screenRef);
        row.badge.assign(mode);
        row.subtitle = formatLayoutModeLabel(mode);
        if (mode == "s" || mode == "sm") {
            row.selected = true;
            ++shownCount;
        } else {
            row.selected = false;
            if (mode == "h") {
                ++hiddenCount;
            }
        }
        if (const AuthenticLayoutEntry* known = findAuthenticLayout(target)) {
            row.tooltip = std::string(known->label);
        } else if (const AuthenticLayoutEntry* byRef =
                       findAuthenticLayoutByScreenRef(screenRef)) {
            row.tooltip = std::string(byRef->label);
        }
        vm.rows.push_back(std::move(row));
    }

    vm.summaryLines.push_back("Active layout directives: " +
                              std::to_string(vm.rows.size()));
    if (!vm.rows.empty()) {
        vm.summaryLines.push_back("Shown: " + std::to_string(shownCount) +
                                  ", Hidden: " + std::to_string(hiddenCount));
    }

    vm.actions.push_back({"seed_layouts", "Seed Authentic Layouts", true, ScreenId::MainMenu, {},
                          "Populate config.cfg with authentic default layout directives"});
    if (!vm.rows.empty()) {
        vm.actions.push_back({"clear_layouts", "Clear All Layouts", true, ScreenId::MainMenu, {},
                              "Remove all active layout directives from config.cfg"});
    }
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

inline ScreenViewModel buildLayoutsView() {
    static const std::vector<ActiveLayoutDirective> kEmptyLayouts;
    return buildLayoutsView(kEmptyLayouts);
}

enum class CvarKind {
    Bool,
    Int,
    String,
};

inline std::string_view cvarKindName(CvarKind kind) noexcept {
    switch (kind) {
        case CvarKind::Bool:
            return "Bool";
        case CvarKind::Int:
            return "Int";
        case CvarKind::String:
            return "String";
    }
    return "Unknown";
}

struct VerifiedCvarEntry {
    std::string_view key;
    CvarKind kind;
    std::string_view label;
};

// Verified `config.cfg` cvars extracted from _local_disasm/strings_gameplay.txt.
inline constexpr std::array<VerifiedCvarEntry, 22> kVerifiedCvars{{
    {"last_hunter", CvarKind::String, "Last Hunter Profile"},             // 0x005F4EA0
    {"last_mission", CvarKind::String, "Last Mission"},                   // 0x005F8950
    {"cl_hud", CvarKind::Bool, "HUD Enabled"},                            // 0x005EECFC
    {"cl_ammostring", CvarKind::Bool, "Ammo String"},                     // 0x005EED28
    {"cl_huddepth", CvarKind::Int, "HUD Depth"},                          // 0x005EED4C
    {"cl_showwind", CvarKind::Bool, "Show Wind Indicator"},               // 0x005EEE04
    {"cl_scopeindex", CvarKind::Int, "Scope Index"},                      // 0x005EEE38
    {"cl_fov", CvarKind::Int, "Field of View"},                           // 0x005EEE5C
    {"cl_lgunimage", CvarKind::Bool, "Left-Hand Gun Image"},              // 0x005EEE24
    {"game_autoreload", CvarKind::Bool, "Auto-Reload"},                   // 0x005EEBE8
    {"game_projectiles", CvarKind::Bool, "Game Projectiles"},             // 0x005EEBC0
    {"interfacemusic", CvarKind::Bool, "Interface Music"},                // 0x005F0508
    {"quickexitmenu", CvarKind::Bool, "Quick Exit Menu"},                 // 0x005F57C4
    {"snd_3denabled", CvarKind::Bool, "3D Sound Enabled"},                // 0x006023F8
    {"snd_3dresolution", CvarKind::Int, "3D Sound Resolution"},           // 0x00602408
    {"snd_3dsoftware", CvarKind::Bool, "3D Sound Software Mixing"},       // 0x0060241C
    {"snd_music", CvarKind::Bool, "In-Game Music"},                       // 0x00602470
    {"ambient_animals", CvarKind::Bool, "Ambient Animals"},               // 0x005F4EAC
    {"gfx_fastscopes", CvarKind::Bool, "Fast Scopes"},                    // 0x0060024C
    {"inp_aiming_nload", CvarKind::Bool, "Aiming Without Reload"},        // 0x006095B4
    {"inp_slope", CvarKind::Bool, "Slope Input"},                         // 0x00609680
    {"cfg_sysprofile", CvarKind::Int, "System Profile"},                  // 0x0060005C
}};

inline const VerifiedCvarEntry* findVerifiedCvar(std::string_view key) noexcept {
    const std::string_view trimmed = trimAscii(key);
    if (trimmed.empty()) {
        return nullptr;
    }
    for (const auto& entry : kVerifiedCvars) {
        if (entry.key == trimmed) {
            return &entry;
        }
    }
    return nullptr;
}

inline bool isVerifiedCvar(std::string_view key) noexcept {
    return findVerifiedCvar(key) != nullptr;
}

inline std::vector<const VerifiedCvarEntry*> findVerifiedCvarsByPrefix(std::string_view prefix) {
    const std::string_view trimmed = trimAscii(prefix);
    std::vector<const VerifiedCvarEntry*> out;
    for (const auto& entry : kVerifiedCvars) {
        if (trimmed.empty() || entry.key.rfind(trimmed, 0) == 0) {
            out.push_back(&entry);
        }
    }
    return out;
}

inline std::vector<const VerifiedCvarEntry*> findVerifiedCvarsByKind(CvarKind kind) {
    std::vector<const VerifiedCvarEntry*> out;
    for (const auto& entry : kVerifiedCvars) {
        if (entry.kind == kind) {
            out.push_back(&entry);
        }
    }
    return out;
}

inline std::size_t countVerifiedCvarsByKind(CvarKind kind) noexcept {
    std::size_t count = 0u;
    for (const auto& entry : kVerifiedCvars) {
        if (entry.kind == kind) {
            ++count;
        }
    }
    return count;
}

struct ActiveCvarSetting {
    std::string key;
    std::string value;
};

enum class CvarFilterScope {
    All,
    VerifiedOnly,
    CustomOnly,
};

inline constexpr std::string_view cvarFilterScopeName(CvarFilterScope scope) noexcept {
    switch (scope) {
        case CvarFilterScope::All:
            return "All";
        case CvarFilterScope::VerifiedOnly:
            return "Verified only";
        case CvarFilterScope::CustomOnly:
            return "Custom only";
    }
    return "All";
}

// Renderer-agnostic cvar view model built from active config.cfg `set` records,
// with optional prefix filter (empty/whitespace-only shows all active cvars),
// optional scope filter (All / VerifiedOnly / CustomOnly), and optional
// CvarKind filter (when set, excludes custom cvars whose kind is unknown).
inline ScreenViewModel buildCvarsView(const std::vector<ActiveCvarSetting>& activeSettings,
                                      std::string_view prefixFilter,
                                      CvarFilterScope filterScope,
                                      std::optional<CvarKind> kindFilter) {
    const std::string_view effectivePrefix = trimAscii(prefixFilter);

    ScreenViewModel vm;
    vm.screenId = ScreenId::MainMenu;
    vm.screenKey = "cvars";
    vm.title = "Config Variables";

    struct DedupSetting {
        std::string_view key;
        std::string_view value;
    };
    std::vector<DedupSetting> uniqueSettings;
    for (const auto& setting : activeSettings) {
        const std::string_view key = trimAscii(setting.key);
        if (key.empty()) {
            continue;
        }
        const std::string_view value = trimAscii(setting.value);
        auto it = std::find_if(uniqueSettings.begin(), uniqueSettings.end(),
                               [key](const DedupSetting& entry) {
                                   return entry.key == key;
                               });
        if (it != uniqueSettings.end()) {
            it->value = value;
        } else {
            uniqueSettings.push_back({key, value});
        }
    }

    std::size_t totalNonBlank = uniqueSettings.size();
    std::size_t verifiedCount = 0u;
    std::size_t customCount = 0u;
    for (const auto& setting : uniqueSettings) {
        const std::string_view key = setting.key;
        if (!effectivePrefix.empty() && key.rfind(effectivePrefix, 0) != 0) {
            continue;
        }
        const VerifiedCvarEntry* known = findVerifiedCvar(key);
        if (filterScope == CvarFilterScope::VerifiedOnly && known == nullptr) {
            continue;
        }
        if (filterScope == CvarFilterScope::CustomOnly && known != nullptr) {
            continue;
        }
        if (kindFilter.has_value() && (known == nullptr || known->kind != *kindFilter)) {
            continue;
        }
        ScreenRow row;
        row.id.assign(key);
        row.title.assign(key);
        row.value.assign(setting.value);
        if (known != nullptr) {
            row.badge = std::string(cvarKindName(known->kind));
            row.subtitle = "Verified";
            row.tooltip = std::string(known->label);
            row.selected = true;
            ++verifiedCount;
        } else {
            row.badge = "Custom";
            row.subtitle = "Unverified / custom cvar";
            row.selected = false;
            ++customCount;
        }
        vm.rows.push_back(std::move(row));
    }

    vm.summaryLines.push_back("Active cvars: " + std::to_string(totalNonBlank));
    if (filterScope != CvarFilterScope::All) {
        vm.summaryLines.push_back("Scope: " + std::string(cvarFilterScopeName(filterScope)));
    }
    if (kindFilter.has_value()) {
        vm.summaryLines.push_back("Kind: " + std::string(cvarKindName(*kindFilter)));
    }
    if (!effectivePrefix.empty()) {
        vm.summaryLines.push_back("Showing: " + std::to_string(vm.rows.size()) +
                                  " (prefix: " + std::string(effectivePrefix) + ")");
    } else if (filterScope != CvarFilterScope::All || kindFilter.has_value()) {
        vm.summaryLines.push_back("Showing: " + std::to_string(vm.rows.size()));
    }
    if (!vm.rows.empty()) {
        vm.summaryLines.push_back("Verified: " + std::to_string(verifiedCount) +
                                  ", Custom: " + std::to_string(customCount));
    }

    vm.actions.push_back({"reset_settings", "Reset Defaults", true, ScreenId::MainMenu, {},
                          "Reset verified config.cfg cvars to default values"});
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

inline ScreenViewModel buildCvarsView(const std::vector<ActiveCvarSetting>& activeSettings,
                                      std::string_view prefixFilter,
                                      CvarFilterScope filterScope) {
    return buildCvarsView(activeSettings, prefixFilter, filterScope, std::nullopt);
}

inline ScreenViewModel buildCvarsView(const std::vector<ActiveCvarSetting>& activeSettings,
                                      std::string_view prefixFilter) {
    return buildCvarsView(activeSettings, prefixFilter, CvarFilterScope::All, std::nullopt);
}

inline ScreenViewModel buildCvarsView(const std::vector<ActiveCvarSetting>& activeSettings) {
    return buildCvarsView(activeSettings, {}, CvarFilterScope::All, std::nullopt);
}

inline ScreenViewModel buildCvarsView() {
    static const std::vector<ActiveCvarSetting> kEmptySettings;
    return buildCvarsView(kEmptySettings, {}, CvarFilterScope::All, std::nullopt);
}

struct CvarDiffEntry {
    std::string key;
    std::optional<std::string> baseValue;
    std::optional<std::string> otherValue;
};

inline ScreenViewModel buildCvarsDiffView(const std::vector<CvarDiffEntry>& diffs,
                                          std::string_view title = "Config Differences") {
    ScreenViewModel vm;
    vm.screenId = ScreenId::MainMenu;
    vm.screenKey = "cvars_diff";
    const std::string_view trimmedTitle = trimAscii(title);
    vm.title = !trimmedTitle.empty() ? std::string(trimmedTitle) : std::string("Config Differences");

    struct DedupCvarDiff {
        std::string_view key;
        const CvarDiffEntry* entry = nullptr;
    };
    std::vector<DedupCvarDiff> uniqueDiffs;
    for (const auto& diff : diffs) {
        const std::string_view key = trimAscii(diff.key);
        if (key.empty()) {
            continue;
        }
        auto it = std::find_if(uniqueDiffs.begin(), uniqueDiffs.end(),
                               [key](const DedupCvarDiff& d) { return d.key == key; });
        if (it != uniqueDiffs.end()) {
            it->entry = &diff;
        } else {
            uniqueDiffs.push_back({key, &diff});
        }
    }

    std::size_t addedCount = 0u;
    std::size_t removedCount = 0u;
    std::size_t changedCount = 0u;

    for (const auto& item : uniqueDiffs) {
        const std::string_view key = item.key;
        const auto& diff = *item.entry;
        const std::string_view baseText =
            diff.baseValue.has_value() ? trimAscii(*diff.baseValue) : std::string_view{};
        const std::string_view otherText =
            diff.otherValue.has_value() ? trimAscii(*diff.otherValue) : std::string_view{};
        if (baseText.empty() && otherText.empty()) {
            continue;
        }
        ScreenRow row;
        row.id.assign(key);
        row.title.assign(key);
        if (!diff.baseValue.has_value() && diff.otherValue.has_value()) {
            row.badge = "Added";
            row.subtitle = "<unset> -> " + std::string(otherText);
            row.value.assign(otherText);
            ++addedCount;
        } else if (diff.baseValue.has_value() && !diff.otherValue.has_value()) {
            row.badge = "Removed";
            row.subtitle = std::string(baseText) + " -> <unset>";
            row.value.assign(baseText);
            ++removedCount;
        } else {
            if (baseText == otherText) {
                continue;
            }
            row.badge = "Changed";
            row.subtitle = (baseText.empty() ? std::string("<unset>") : std::string(baseText)) +
                           " -> " +
                           (otherText.empty() ? std::string("<unset>") : std::string(otherText));
            row.value.assign(otherText);
            ++changedCount;
        }
        if (const VerifiedCvarEntry* known = findVerifiedCvar(key)) {
            row.tooltip = std::string(known->label);
            row.selected = true;
        }
        vm.rows.push_back(std::move(row));
    }

    vm.summaryLines.push_back("Differences: " + std::to_string(vm.rows.size()));
    if (!vm.rows.empty()) {
        vm.summaryLines.push_back("Added: " + std::to_string(addedCount) +
                                  ", Removed: " + std::to_string(removedCount) +
                                  ", Changed: " + std::to_string(changedCount));
    }
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

struct ControlBindDiffEntry {
    std::string key;
    std::optional<ActiveControlBind> baseBind;
    std::optional<ActiveControlBind> otherBind;
};

namespace detail {
inline std::string formatControlBindSummary(const ActiveControlBind& bind) {
    const std::string_view primary = trimAscii(bind.primaryCommand);
    const std::string_view secondary = trimAscii(bind.secondaryCommand);
    if (primary.empty()) {
        return std::string(secondary);
    }
    if (!secondary.empty()) {
        return std::string(primary) + " / " + std::string(secondary);
    }
    return std::string(primary);
}
inline std::string_view findControlLabelForBind(const ActiveControlBind& bind) noexcept {
    if (const std::string_view primaryLabel = findControlLabel(trimAscii(bind.primaryCommand));
        !primaryLabel.empty()) {
        return primaryLabel;
    }
    return findControlLabel(trimAscii(bind.secondaryCommand));
}
} // namespace detail

inline ScreenViewModel buildControlsDiffView(
    const std::vector<ControlBindDiffEntry>& diffs,
    std::string_view title = "Control Bind Differences") {
    ScreenViewModel vm;
    vm.screenId = ScreenId::MainMenu;
    vm.screenKey = "controls_diff";
    const std::string_view trimmedTitle = trimAscii(title);
    vm.title = !trimmedTitle.empty() ? std::string(trimmedTitle)
                                     : std::string("Control Bind Differences");

    struct DedupBindDiff {
        std::string_view key;
        const ControlBindDiffEntry* entry = nullptr;
    };
    std::vector<DedupBindDiff> uniqueDiffs;
    for (const auto& diff : diffs) {
        const std::string_view key = trimAscii(diff.key);
        if (key.empty()) {
            continue;
        }
        auto it = std::find_if(uniqueDiffs.begin(), uniqueDiffs.end(),
                               [key](const DedupBindDiff& d) { return d.key == key; });
        if (it != uniqueDiffs.end()) {
            it->entry = &diff;
        } else {
            uniqueDiffs.push_back({key, &diff});
        }
    }

    std::size_t addedCount = 0u;
    std::size_t removedCount = 0u;
    std::size_t changedCount = 0u;

    for (const auto& item : uniqueDiffs) {
        const std::string_view key = item.key;
        const auto& diff = *item.entry;
        const std::string baseText =
            diff.baseBind.has_value() ? detail::formatControlBindSummary(*diff.baseBind)
                                      : std::string{};
        const std::string otherText =
            diff.otherBind.has_value() ? detail::formatControlBindSummary(*diff.otherBind)
                                       : std::string{};
        if (baseText.empty() && otherText.empty()) {
            continue;
        }
        ScreenRow row;
        row.id.assign(key);
        row.title.assign(key);
        if (!diff.baseBind.has_value() && diff.otherBind.has_value()) {
            row.badge = "Added";
            row.subtitle = "<unbound> -> " + otherText;
            row.value = otherText;
            if (const std::string_view label = detail::findControlLabelForBind(*diff.otherBind);
                !label.empty()) {
                row.tooltip = std::string(label);
                row.selected = true;
            }
            ++addedCount;
        } else if (diff.baseBind.has_value() && !diff.otherBind.has_value()) {
            row.badge = "Removed";
            row.subtitle = baseText + " -> <unbound>";
            row.value = baseText;
            if (const std::string_view label = detail::findControlLabelForBind(*diff.baseBind);
                !label.empty()) {
                row.tooltip = std::string(label);
                row.selected = true;
            }
            ++removedCount;
        } else {
            if (baseText == otherText) {
                continue;
            }
            row.badge = "Changed";
            row.subtitle = (baseText.empty() ? std::string("<unbound>") : baseText) + " -> " +
                           (otherText.empty() ? std::string("<unbound>") : otherText);
            row.value = otherText;
            std::string_view label = detail::findControlLabelForBind(*diff.otherBind);
            if (label.empty()) {
                label = detail::findControlLabelForBind(*diff.baseBind);
            }
            if (!label.empty()) {
                row.tooltip = std::string(label);
                row.selected = true;
            }
            ++changedCount;
        }
        vm.rows.push_back(std::move(row));
    }

    vm.summaryLines.push_back("Differences: " + std::to_string(vm.rows.size()));
    if (!vm.rows.empty()) {
        vm.summaryLines.push_back("Added: " + std::to_string(addedCount) +
                                  ", Removed: " + std::to_string(removedCount) +
                                  ", Changed: " + std::to_string(changedCount));
    }
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

struct LayoutDiffEntry {
    std::string target;
    std::optional<ActiveLayoutDirective> baseLayout;
    std::optional<ActiveLayoutDirective> otherLayout;
};

inline ScreenViewModel buildLayoutsDiffView(
    const std::vector<LayoutDiffEntry>& diffs,
    std::string_view title = "Layout Differences") {
    ScreenViewModel vm;
    vm.screenId = ScreenId::MainMenu;
    vm.screenKey = "layouts_diff";
    const std::string_view trimmedTitle = trimAscii(title);
    vm.title = !trimmedTitle.empty() ? std::string(trimmedTitle)
                                     : std::string("Layout Differences");

    struct DedupLayoutDiff {
        std::string_view target;
        const LayoutDiffEntry* entry = nullptr;
    };
    std::vector<DedupLayoutDiff> uniqueDiffs;
    for (const auto& diff : diffs) {
        const std::string_view target = trimAscii(diff.target);
        if (target.empty()) {
            continue;
        }
        auto it = std::find_if(uniqueDiffs.begin(), uniqueDiffs.end(),
                               [target](const DedupLayoutDiff& d) { return d.target == target; });
        if (it != uniqueDiffs.end()) {
            it->entry = &diff;
        } else {
            uniqueDiffs.push_back({target, &diff});
        }
    }

    std::size_t addedCount = 0u;
    std::size_t removedCount = 0u;
    std::size_t changedCount = 0u;

    for (const auto& item : uniqueDiffs) {
        const std::string_view target = item.target;
        const auto& diff = *item.entry;
        auto formatLayout = [](const ActiveLayoutDirective& l) {
            const std::string_view mode = trimAscii(l.mode);
            const std::string_view ref = trimAscii(l.screenRef);
            if (mode.empty()) {
                return std::string(ref);
            }
            if (ref.empty()) {
                return std::string(mode);
            }
            return std::string(mode) + " " + std::string(ref);
        };
        const std::string baseText =
            diff.baseLayout.has_value() ? formatLayout(*diff.baseLayout) : std::string{};
        const std::string otherText =
            diff.otherLayout.has_value() ? formatLayout(*diff.otherLayout) : std::string{};
        if (baseText.empty() && otherText.empty()) {
            continue;
        }
        ScreenRow row;
        row.id.assign(target);
        row.title.assign(target);
        if (!diff.baseLayout.has_value() && diff.otherLayout.has_value()) {
            row.badge = "Added";
            row.subtitle = "<unset> -> " + otherText;
            row.value = otherText;
            ++addedCount;
        } else if (diff.baseLayout.has_value() && !diff.otherLayout.has_value()) {
            row.badge = "Removed";
            row.subtitle = baseText + " -> <unset>";
            row.value = baseText;
            ++removedCount;
        } else {
            if (baseText == otherText) {
                continue;
            }
            row.badge = "Changed";
            row.subtitle = (baseText.empty() ? std::string("<unset>") : baseText) + " -> " +
                           (otherText.empty() ? std::string("<unset>") : otherText);
            row.value = otherText;
            ++changedCount;
        }
        if (const AuthenticLayoutEntry* known = findAuthenticLayout(target)) {
            row.tooltip = std::string(known->label);
            row.selected = true;
        } else if (const AuthenticLayoutEntry* otherRef = diff.otherLayout.has_value()
                       ? findAuthenticLayoutByScreenRef(diff.otherLayout->screenRef)
                       : nullptr) {
            row.tooltip = std::string(otherRef->label);
            row.selected = true;
        } else if (const AuthenticLayoutEntry* baseRef = diff.baseLayout.has_value()
                       ? findAuthenticLayoutByScreenRef(diff.baseLayout->screenRef)
                       : nullptr) {
            row.tooltip = std::string(baseRef->label);
            row.selected = true;
        }
        vm.rows.push_back(std::move(row));
    }

    vm.summaryLines.push_back("Differences: " + std::to_string(vm.rows.size()));
    if (!vm.rows.empty()) {
        vm.summaryLines.push_back("Added: " + std::to_string(addedCount) +
                                  ", Removed: " + std::to_string(removedCount) +
                                  ", Changed: " + std::to_string(changedCount));
    }
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

// Unified renderer-agnostic diff overview combining `set`, `bind`, and `layout`
// differences with section counts and tagged rows.
inline ScreenViewModel buildConfigDiffSummaryView(
    const std::vector<CvarDiffEntry>& settingDiffs,
    const std::vector<ControlBindDiffEntry>& bindDiffs,
    const std::vector<LayoutDiffEntry>& layoutDiffs,
    std::string_view title = "Config Differences") {
    ScreenViewModel vm;
    vm.screenId = ScreenId::MainMenu;
    vm.screenKey = "config_diff";
    const std::string_view trimmedTitle = trimAscii(title);
    vm.title = !trimmedTitle.empty() ? std::string(trimmedTitle)
                                     : std::string("Config Differences");

    const ScreenViewModel setVm = buildCvarsDiffView(settingDiffs);
    const ScreenViewModel bindVm = buildControlsDiffView(bindDiffs);
    const ScreenViewModel layoutVm = buildLayoutsDiffView(layoutDiffs);

    auto appendTagged = [&](const ScreenViewModel& sectionVm,
                            std::string_view prefix,
                            std::string_view tag) {
        for (const auto& src : sectionVm.rows) {
            ScreenRow row = src;
            row.id = std::string(prefix) + ":" + src.id;
            row.title = std::string(tag) + " " + src.title;
            vm.rows.push_back(std::move(row));
        }
    };
    appendTagged(setVm, "set", "[Set]");
    appendTagged(bindVm, "bind", "[Bind]");
    appendTagged(layoutVm, "layout", "[Layout]");

    vm.summaryLines.push_back("Total: " + std::to_string(vm.rows.size()));
    vm.summaryLines.push_back("Settings: " + std::to_string(setVm.rows.size()) +
                              ", Binds: " + std::to_string(bindVm.rows.size()) +
                              ", Layouts: " + std::to_string(layoutVm.rows.size()));
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

struct ConfigBackupInfo {
    std::string name;
    std::size_t activeSettingCount = 0;
    std::size_t activeBindCount = 0;
    std::size_t activeLayoutCount = 0;
    std::size_t commentCount = 0;
    bool valid = true;
    std::string error;
};

// Renderer-agnostic view model listing saved config backups inside the sandbox.
inline ScreenViewModel buildConfigBackupsView(
    const std::vector<ConfigBackupInfo>& backups,
    std::string_view title = "Config Backups") {
    ScreenViewModel vm;
    vm.screenId = ScreenId::MainMenu;
    vm.screenKey = "config_backups";
    const std::string_view trimmedTitle = trimAscii(title);
    vm.title = !trimmedTitle.empty() ? std::string(trimmedTitle)
                                     : std::string("Config Backups");

    std::size_t validCount = 0u;
    std::size_t corruptCount = 0u;
    std::vector<std::string> seenNames;

    for (const auto& info : backups) {
        const std::string_view name = trimAscii(info.name);
        if (name.empty()) {
            continue;
        }
        std::string key = toLowerKey(name);
        if (std::find(seenNames.begin(), seenNames.end(), key) != seenNames.end()) {
            continue;
        }
        seenNames.push_back(std::move(key));
        ScreenRow row;
        row.id.assign(name);
        row.title.assign(name);
        if (info.valid) {
            row.badge = "Valid";
            row.subtitle = std::to_string(info.activeSettingCount) + " set, " +
                           std::to_string(info.activeBindCount) + " bind, " +
                           std::to_string(info.activeLayoutCount) + " layout";
            if (info.commentCount > 0u) {
                row.subtitle += ", " + std::to_string(info.commentCount) + " comment";
            }
            row.value = std::string(name) + ".cfg";
            ++validCount;
        } else {
            row.badge = "Corrupt";
            const std::string_view err = trimAscii(info.error);
            row.subtitle = !err.empty() ? std::string(err) : "Invalid config backup";
            row.value = std::string(name) + ".cfg";
            row.locked = true;
            row.lockReason = row.subtitle;
            ++corruptCount;
        }
        vm.rows.push_back(std::move(row));
    }

    vm.summaryLines.push_back("Backups: " + std::to_string(vm.rows.size()));
    if (corruptCount > 0u) {
        vm.summaryLines.push_back("Valid: " + std::to_string(validCount) +
                                  ", Corrupt: " + std::to_string(corruptCount));
    }

    const bool hasBackups = !vm.rows.empty();
    const bool hasValid = validCount > 0u;
    vm.actions.push_back({"backup_config", "New Backup", true, std::nullopt, {},
                          "Save a validated snapshot of config.cfg"});
    vm.actions.push_back({"restore_config", "Restore", hasValid, std::nullopt,
                          hasValid ? "" : "No valid backup available",
                          "Restore config.cfg from a saved backup"});
    vm.actions.push_back({"merge_config_backup", "Merge", hasValid, std::nullopt,
                          hasValid ? "" : "No valid backup available",
                          "Merge records from a saved backup into config.cfg"});
    vm.actions.push_back({"copy_config_backup", "Copy", hasValid, std::nullopt,
                          hasValid ? "" : "No valid backup available",
                          "Copy a saved config backup"});
    vm.actions.push_back({"rename_config_backup", "Rename", hasValid, std::nullopt,
                          hasValid ? "" : "No valid backup available",
                          "Rename a saved config backup"});
    vm.actions.push_back({"delete_config_backup", "Delete", hasBackups, std::nullopt,
                          hasBackups ? "" : "No backups to delete",
                          "Delete a saved config backup"});
    vm.actions.push_back({"clear_config_backups", "Clear All", hasBackups, std::nullopt,
                          hasBackups ? "" : "No backups to clear",
                          "Delete all saved config backups"});
    vm.actions.push_back({"back", "Back", true, ScreenId::MainMenu, {},
                          std::string(kReturnToMainMenuTip)});
    return vm;
}

} // namespace pp::ui
