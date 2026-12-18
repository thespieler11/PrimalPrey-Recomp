#pragma once

#include "ui/career_flow.hpp"
#include "ui/screen_models.hpp"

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

private:
    static bool hasNonWhitespace(std::string_view value) noexcept {
        for (const char ch : value) {
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '\v' && ch != '\f') {
                return true;
            }
        }
        return false;
    }
};

class CareerSessionBridge {
public:
    static HuntLaunchDescriptor buildDescriptor(const HuntBriefingData& briefing,
                                                const ContractEntry* contract = nullptr,
                                                const SettingsSnapshot* settings = nullptr) {
        HuntLaunchDescriptor desc;
        desc.hunterName = briefing.hunterName;
        desc.contractObjectName = briefing.contractObjectName;
        desc.contractDisplayName = briefing.contractDisplayName;
        desc.zoneName = briefing.mapName;
        desc.timeOfDay = briefing.timeOfDay;
        desc.weaponId = briefing.equippedWeaponId;
        desc.equippedEquipmentIds = briefing.equippedEquipmentIds;
        desc.rewardCredits = briefing.rewardCredits;
        desc.winTimeSeconds = briefing.winTimeSeconds;

        if (contract != nullptr) {
            desc.winWeight = contract->winWeight;
            desc.isTrophyHunt = contract->isTrophyHunt;
            desc.isRandom = contract->isRandom;
            if (desc.contractObjectName.empty()) {
                desc.contractObjectName = contract->objectName;
            }
            if (desc.contractDisplayName.empty()) {
                desc.contractDisplayName = contract->displayName.empty()
                                               ? contract->objectName
                                               : contract->displayName;
            }
            if (desc.zoneName.empty()) {
                desc.zoneName = contract->mapName;
            }
            if (desc.timeOfDay.empty()) {
                desc.timeOfDay = contract->timeOfDay;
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
