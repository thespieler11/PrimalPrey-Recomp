#pragma once

#include "app/contract_catalog.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace pp::app {

// UI-agnostic briefing card model built from a ContractCatalogEntry for
// AppState::ContractBriefing ("gameinfo:missiondialog", original binary VA 0x005F14E0).

struct BriefingCard {
    std::string contractId;
    std::string title;
    std::string zoneFile;
    std::string missionKey;
    std::string timeOfDay = "12:00";
    std::string description;
    std::string dinoDescription;

    std::string targetSpecies;
    std::string gender;
    std::int32_t payDollars = 0;
    std::int32_t quantity = 0;
    std::int32_t weightReqPounds = 0;
    std::int32_t timeLimitSeconds = 0;
    std::int32_t winWeightPounds = 0;
    std::int32_t winTimeSeconds = 0;
    std::int32_t missionId = 0;
    std::int32_t special = 0;

    bool aliveRequired = false;
    bool isTrophyHunt = false;
    bool isEggMission = false;
    bool isPayByPound = false;
    bool isRandom = false;
    bool hasTriggerData = false;

    std::vector<std::string> otherSpecies;
    std::vector<std::string> summaryLines;

    bool valid() const noexcept {
        return !contractId.empty() && !zoneFile.empty();
    }
};

inline std::string formatBriefingTimeLimit(std::int32_t seconds) {
    if (seconds <= 0) {
        return "Unlimited";
    }
    const std::int32_t mins = seconds / 60;
    const std::int32_t secs = seconds % 60;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d:%02d", static_cast<int>(mins), static_cast<int>(secs));
    return std::string(buf);
}

inline std::string joinSpeciesList(const std::vector<std::string>& species) {
    if (species.empty()) {
        return "None";
    }
    std::string out;
    for (std::size_t i = 0; i < species.size(); ++i) {
        if (i > 0) {
            out += ", ";
        }
        out += species[i];
    }
    return out;
}

inline BriefingCard buildBriefingCard(const ContractCatalogEntry& entry) {
    BriefingCard card{};
    card.contractId = detail::trimAsciiWhitespace(entry.selection.contractId);
    const std::string trimmedTitle = detail::trimAsciiWhitespace(entry.selection.title);
    card.title = trimmedTitle.empty() ? card.contractId : trimmedTitle;
    card.zoneFile = detail::trimAsciiWhitespace(entry.selection.zoneFile);
    card.missionKey = detail::trimAsciiWhitespace(entry.selection.missionKey);
    const std::string trimmedTime = detail::trimAsciiWhitespace(entry.timeOfDay);
    card.timeOfDay = trimmedTime.empty() ? "12:00" : trimmedTime;
    card.description = entry.description;
    card.dinoDescription = entry.dinoDescription;
    card.winWeightPounds = entry.winWeightPounds;
    card.winTimeSeconds = entry.winTimeSeconds;
    card.isTrophyHunt = entry.isTrophyHunt;
    card.isRandom = entry.isRandom;
    card.hasTriggerData = entry.hasParsedTrigger1;

    if (entry.hasParsedTrigger1) {
        const auto& t = entry.parsedTrigger1;
        card.targetSpecies = detail::trimAsciiWhitespace(t.species);
        card.gender = detail::trimAsciiWhitespace(t.gender);
        card.payDollars = t.pay;
        card.quantity = t.quantity;
        card.weightReqPounds = t.weightReqPounds;
        card.timeLimitSeconds = t.timeSeconds;
        card.missionId = t.missionId;
        card.special = t.special;
        card.aliveRequired = t.aliveRequired;
        card.isEggMission = t.isEggMission();
        card.isPayByPound = t.isPayByPound();
        card.otherSpecies = decodeOtherDinosMask(t.otherDinosMask);
    }

    const std::string displayTitle = card.title.empty() ? std::string("Unnamed") : card.title;
    const std::string displayId = card.contractId.empty() ? std::string("Unknown") : card.contractId;
    const std::string displayZone = card.zoneFile.empty() ? std::string("Unknown") : card.zoneFile;
    card.summaryLines.push_back("Contract: " + displayTitle + " (" + displayId + ")");
    card.summaryLines.push_back("Zone: " + displayZone + "  Time: " + card.timeOfDay);
    if (card.hasTriggerData) {
        std::string targetLine =
            "Target: " + (card.targetSpecies.empty() ? std::string("Unknown") : card.targetSpecies);
        if (card.quantity > 1) {
            targetLine += " x" + std::to_string(card.quantity);
        }
        if (!card.gender.empty()) {
            targetLine += " [" + card.gender + "]";
        }
        targetLine += card.aliveRequired ? " (Alive)" : " (Any)";
        card.summaryLines.push_back(std::move(targetLine));

        std::string payoutLine = "Pay: $" + std::to_string(card.payDollars);
        if (card.isPayByPound) {
            payoutLine += " (by weight)";
        }
        payoutLine += "  Limit: " + formatBriefingTimeLimit(card.timeLimitSeconds);
        card.summaryLines.push_back(std::move(payoutLine));

        if (card.weightReqPounds > 0) {
            card.summaryLines.push_back("Min Weight: " + std::to_string(card.weightReqPounds) + " lb");
        }
        card.summaryLines.push_back("Other Wildlife: " + joinSpeciesList(card.otherSpecies));
    }
    if (card.isTrophyHunt) {
        card.summaryLines.push_back("Type: Trophy Hunt");
    } else if (card.isEggMission) {
        card.summaryLines.push_back("Type: Egg Retrieval");
    }
    return card;
}

inline std::string formatBriefingCardText(const BriefingCard& card) {
    std::string out;
    for (std::size_t i = 0; i < card.summaryLines.size(); ++i) {
        if (i > 0) {
            out.push_back('\n');
        }
        out += card.summaryLines[i];
    }
    return out;
}

} // namespace pp::app
