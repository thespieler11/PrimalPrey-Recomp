#pragma once

#include "core/field_objectives.hpp"

#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp::app {

// UI-agnostic post-hunt trophy summary model built from pp::HuntSummary for
// AppState::TrophySummary ("gameinfo:trophydialog", original binary VA 0x005F108C).

struct TrophyObjectiveLine {
    std::string id;
    std::string label;
    std::string roleText;
    std::string statusText;
    std::uint32_t currentCount = 0u;
    std::uint32_t targetCount = 0u;
    std::int64_t earnedReward = 0;
};

struct TrophySpeciesLine {
    std::string speciesTag;
    std::size_t totalTaken = 0u;
    std::size_t defeatedCount = 0u;
    std::size_t sedatedCount = 0u;
    float heaviestWeight = 0.0f;
};

struct TrophyCard {
    std::string missionId;
    std::string missionName;
    std::string mapName;
    pp::MissionStatus status = pp::MissionStatus::Active;
    std::string statusText;
    std::string failureReasonText;
    std::string failureDetail;

    std::int64_t earnedReward = 0;
    std::int64_t maxPossibleReward = 0;
    double elapsedSeconds = 0.0;
    double timeLimitSeconds = 0.0;
    bool hasTimeLimit = false;

    std::size_t requiredCompleted = 0u;
    std::size_t requiredTotal = 0u;
    std::size_t optionalCompleted = 0u;
    std::size_t optionalTotal = 0u;
    std::size_t uniqueTargetsTaken = 0u;
    std::size_t defeatedCount = 0u;
    std::size_t sedatedCount = 0u;
    std::size_t violationCount = 0u;
    float heaviestTargetWeight = 0.0f;

    std::vector<TrophyObjectiveLine> objectives;
    std::vector<TrophySpeciesLine> speciesLines;
    std::vector<std::string> summaryLines;

    bool succeeded() const noexcept { return status == pp::MissionStatus::Succeeded; }
};

inline const char* missionStatusLabel(pp::MissionStatus status) noexcept {
    switch (status) {
        case pp::MissionStatus::Active: return "In Progress";
        case pp::MissionStatus::Succeeded: return "Succeeded";
        case pp::MissionStatus::Failed: return "Failed";
    }
    return "Unknown";
}

inline const char* missionFailureReasonLabel(pp::MissionFailureReason reason) noexcept {
    switch (reason) {
        case pp::MissionFailureReason::None: return "None";
        case pp::MissionFailureReason::InvalidMission: return "Invalid Mission";
        case pp::MissionFailureReason::TimeExpired: return "Time Expired";
        case pp::MissionFailureReason::ProhibitedTarget: return "Prohibited Target";
        case pp::MissionFailureReason::WrongOutcome: return "Wrong Outcome";
        case pp::MissionFailureReason::UnauthorizedTargetLimit: return "Unauthorized Target Limit";
        case pp::MissionFailureReason::HunterDowned: return "Hunter Downed";
        case pp::MissionFailureReason::TargetsExhausted: return "Targets Exhausted";
        case pp::MissionFailureReason::Aborted: return "Aborted";
    }
    return "Unknown";
}

inline const char* objectiveRoleLabel(pp::ObjectiveRole role) noexcept {
    switch (role) {
        case pp::ObjectiveRole::Required: return "Required";
        case pp::ObjectiveRole::Optional: return "Optional";
        case pp::ObjectiveRole::Prohibited: return "Prohibited";
    }
    return "Unknown";
}

inline const char* objectiveStatusLabel(pp::ObjectiveStatus status) noexcept {
    switch (status) {
        case pp::ObjectiveStatus::InProgress: return "In Progress";
        case pp::ObjectiveStatus::Completed: return "Completed";
        case pp::ObjectiveStatus::Failed: return "Failed";
    }
    return "Unknown";
}

inline std::string formatElapsedTime(double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0.0) {
        return "0:00";
    }
    constexpr double kMaxElapsedSeconds = 999999999999.0; // exact in IEEE-754 double, safe for long long & buf[32]
    const double clamped = seconds > kMaxElapsedSeconds ? kMaxElapsedSeconds : seconds;
    const long long total = static_cast<long long>(clamped);
    const long long mins = total / 60;
    const long long secs = total % 60;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%lld:%02lld", mins, secs);
    return std::string(buf);
}

inline std::string trimTrophyWhitespace(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return std::string(s);
}

inline TrophyCard buildTrophyCard(const pp::HuntSummary& summary) {
    TrophyCard card{};
    card.missionId = trimTrophyWhitespace(summary.missionId);
    const std::string trimmedName = trimTrophyWhitespace(summary.missionName);
    card.missionName = trimmedName.empty() ? card.missionId : trimmedName;
    card.mapName = trimTrophyWhitespace(summary.mapName);
    card.status = summary.status;
    card.statusText = missionStatusLabel(summary.status);
    card.failureReasonText = missionFailureReasonLabel(summary.failureReason);
    card.failureDetail = trimTrophyWhitespace(summary.failureDetail);

    card.earnedReward = summary.earnedReward;
    card.maxPossibleReward = summary.maxPossibleReward;
    card.elapsedSeconds = summary.elapsedSeconds;
    card.timeLimitSeconds = summary.timeLimitSeconds;
    card.hasTimeLimit = summary.hasTimeLimit;

    card.requiredCompleted = summary.completedRequiredObjectives;
    card.requiredTotal = summary.requiredObjectives;
    card.optionalCompleted = summary.completedOptionalObjectives;
    card.optionalTotal = summary.optionalObjectives;
    card.uniqueTargetsTaken = summary.uniqueTargetsTaken;
    card.defeatedCount = summary.defeatedCount;
    card.sedatedCount = summary.sedatedCount;
    card.violationCount = summary.violationCount;
    card.heaviestTargetWeight = summary.heaviestTargetWeight;

    for (const auto& obj : summary.objectives) {
        TrophyObjectiveLine line{};
        line.id = trimTrophyWhitespace(obj.id);
        const std::string trimmedLabel = trimTrophyWhitespace(obj.label);
        line.label = trimmedLabel.empty() ? line.id : trimmedLabel;
        line.roleText = objectiveRoleLabel(obj.role);
        line.statusText = objectiveStatusLabel(obj.status);
        line.currentCount = obj.currentCount;
        line.targetCount = obj.targetCount;
        line.earnedReward = obj.earnedReward;
        card.objectives.push_back(std::move(line));
    }

    for (const auto& tally : summary.speciesTallies) {
        TrophySpeciesLine line{};
        line.speciesTag = trimTrophyWhitespace(tally.speciesTag);
        line.totalTaken = tally.totalTaken;
        line.defeatedCount = tally.defeatedCount;
        line.sedatedCount = tally.sedatedCount;
        line.heaviestWeight = tally.heaviestWeight;
        card.speciesLines.push_back(std::move(line));
    }

    std::string header = "Mission: " + (card.missionName.empty() ? "(Unnamed)" : card.missionName);
    if (!card.mapName.empty()) {
        header += "  Map: " + card.mapName;
    }
    card.summaryLines.push_back(std::move(header));

    std::string statusLine = "Status: " + card.statusText;
    if (card.status == pp::MissionStatus::Failed && summary.failureReason != pp::MissionFailureReason::None) {
        statusLine += " (" + card.failureReasonText + ")";
    }
    card.summaryLines.push_back(std::move(statusLine));
    if (card.status == pp::MissionStatus::Failed && !card.failureDetail.empty()) {
        card.summaryLines.push_back("Detail: " + card.failureDetail);
    }

    std::string payLine = "Payout: $" + std::to_string(card.earnedReward);
    if (card.maxPossibleReward > 0) {
        payLine += " / $" + std::to_string(card.maxPossibleReward);
    }
    card.summaryLines.push_back(std::move(payLine));

    std::string timeLine = "Time: " + formatElapsedTime(card.elapsedSeconds);
    if (card.hasTimeLimit && std::isfinite(card.timeLimitSeconds) && card.timeLimitSeconds > 0.0) {
        timeLine += " / " + formatElapsedTime(card.timeLimitSeconds);
    }
    card.summaryLines.push_back(std::move(timeLine));

    card.summaryLines.push_back(
        "Objectives: " + std::to_string(card.requiredCompleted) + "/" + std::to_string(card.requiredTotal) +
        " required, " + std::to_string(card.optionalCompleted) + "/" + std::to_string(card.optionalTotal) +
        " optional");

    if (std::isfinite(card.heaviestTargetWeight) && card.heaviestTargetWeight > 0.0f) {
        char numBuf[64];
        std::snprintf(numBuf, sizeof(numBuf), "%.1f lb", static_cast<double>(card.heaviestTargetWeight));
        card.summaryLines.push_back(std::string("Heaviest Target: ") + numBuf);
    }

    for (const auto& sp : card.speciesLines) {
        const float safeWeight =
            (std::isfinite(sp.heaviestWeight) && sp.heaviestWeight > 0.0f)
                ? sp.heaviestWeight
                : 0.0f;
        char weightBuf[64];
        std::snprintf(weightBuf, sizeof(weightBuf), "%.1f", static_cast<double>(safeWeight));
        std::string line = "Species: ";
        line += sp.speciesTag.empty() ? std::string("Unknown") : sp.speciesTag;
        line += " (total=" + std::to_string(sp.totalTaken) +
                ", defeated=" + std::to_string(sp.defeatedCount) +
                ", sedated=" + std::to_string(sp.sedatedCount) +
                ", max=" + weightBuf + " lb)";
        card.summaryLines.push_back(std::move(line));
    }

    return card;
}

inline std::string formatTrophyCardText(const TrophyCard& card) {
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
