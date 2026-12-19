#pragma once

#include "ui/career_flow.hpp"
#include "ui/screen_models.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pp::ui {

// Plain, renderer- and core-runtime-agnostic launch descriptor packaging a
// HuntBriefingData (and optional ContractEntry / SettingsSnapshot) for
// downstream M6 hunt session initialization without coupling Native/ui to
// Native/core/* session headers.
struct HuntLaunchDescriptor {
    std::string hunterName;
    std::string contractObjectName;
    std::string contractDisplayName;
    std::string zoneName;
    std::string timeOfDay;
    std::string weaponId;
    std::vector<std::string> equippedWeaponIds;
    std::vector<std::string> equippedEquipmentIds;
    std::int32_t rewardCredits = 0;
    std::int32_t winTimeSeconds = 0;
    std::int32_t winWeight = 0;
    bool isTrophyHunt = false;
    bool isRandom = false;
    std::int32_t fov = 90;
    bool autoReloadEnabled = true;
    bool hudEnabled = true;

    bool isValid() const noexcept {
        return hasNonWhitespace(hunterName) && hasNonWhitespace(contractObjectName) &&
               hasNonWhitespace(zoneName);
    }
};

class CareerSessionBridge {
public:
    static HuntLaunchDescriptor buildDescriptor(const HuntBriefingData& briefing,
                                                const ContractEntry* contract = nullptr,
                                                const SettingsSnapshot* settings = nullptr) {
        HuntLaunchDescriptor desc;
        desc.hunterName = std::string(trimAscii(briefing.hunterName));
        desc.contractObjectName = std::string(trimAscii(briefing.contractObjectName));
        desc.contractDisplayName = std::string(trimAscii(briefing.contractDisplayName));
        desc.zoneName = std::string(trimAscii(briefing.mapName));
        desc.timeOfDay = std::string(trimAscii(briefing.timeOfDay));
        desc.weaponId = std::string(trimAscii(briefing.equippedWeaponId));
        desc.equippedWeaponIds.clear();
        desc.equippedWeaponIds.reserve(briefing.equippedWeaponIds.size() + 1u);
        for (const auto& wid : briefing.equippedWeaponIds) {
            const std::string_view trimmed = trimAscii(wid);
            if (!trimmed.empty() &&
                std::find_if(desc.equippedWeaponIds.begin(), desc.equippedWeaponIds.end(),
                             [trimmed](const std::string& existing) {
                                 return ::pp::detail::hunt::iequalsAscii(existing, trimmed);
                             }) == desc.equippedWeaponIds.end()) {
                desc.equippedWeaponIds.emplace_back(trimmed);
            }
        }
        if (desc.equippedWeaponIds.empty() && !desc.weaponId.empty()) {
            desc.equippedWeaponIds.push_back(desc.weaponId);
        } else if (desc.weaponId.empty() && !desc.equippedWeaponIds.empty()) {
            desc.weaponId = desc.equippedWeaponIds.front();
        }
        desc.equippedEquipmentIds.clear();
        desc.equippedEquipmentIds.reserve(briefing.equippedEquipmentIds.size());
        for (const auto& eid : briefing.equippedEquipmentIds) {
            const std::string_view trimmed = trimAscii(eid);
            if (!trimmed.empty() &&
                std::find_if(desc.equippedEquipmentIds.begin(), desc.equippedEquipmentIds.end(),
                             [trimmed](const std::string& existing) {
                                 return ::pp::detail::hunt::iequalsAscii(existing, trimmed);
                             }) == desc.equippedEquipmentIds.end()) {
                desc.equippedEquipmentIds.emplace_back(trimmed);
            }
        }
        desc.rewardCredits = briefing.rewardCredits;
        desc.winTimeSeconds = briefing.winTimeSeconds;

        if (contract != nullptr) {
            desc.winWeight = contract->winWeight;
            desc.isTrophyHunt = contract->isTrophyHunt;
            desc.isRandom = contract->isRandom;
            if (desc.contractObjectName.empty()) {
                desc.contractObjectName = std::string(trimAscii(contract->objectName));
            }
            if (desc.contractDisplayName.empty()) {
                const std::string_view disp = trimAscii(contract->displayName);
                desc.contractDisplayName = !disp.empty()
                                               ? std::string(disp)
                                               : std::string(trimAscii(contract->objectName));
            }
            if (desc.zoneName.empty()) {
                desc.zoneName = std::string(trimAscii(contract->mapName));
            }
            if (desc.timeOfDay.empty()) {
                desc.timeOfDay = std::string(trimAscii(contract->timeOfDay));
            }
        }

        if (desc.contractDisplayName.empty() && !desc.contractObjectName.empty()) {
            desc.contractDisplayName = desc.contractObjectName;
        }

        if (settings != nullptr) {
            desc.fov = settings->fov;
            desc.autoReloadEnabled = settings->autoReloadEnabled;
            desc.hudEnabled = settings->hudEnabled;
        }

        return desc;
    }

    static std::optional<HuntLaunchDescriptor> buildDescriptor(
        const CareerFlow& flow,
        const SettingsSnapshot* settings = nullptr) {
        if (!flow.currentBriefing().has_value()) {
            return std::nullopt;
        }
        const ContractEntry* contract =
            flow.selectedContract().has_value() ? &(*flow.selectedContract()) : nullptr;
        return buildDescriptor(*flow.currentBriefing(), contract, settings);
    }
};

} // namespace pp::ui
