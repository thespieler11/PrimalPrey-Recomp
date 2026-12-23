#pragma once

#include "core/hunt.hpp"
#include "core/shot_trace.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp {

// Original compact portable C++17 gameplay objective tracker:
//   - Configurable mission objectives filtered by target identity (species, sex,
//     weight range, group tag) and required outcome (defeated vs sedated)
//   - Objective success, optional goals, prohibited-target failure, wrong-outcome
//     failure, time limits, unauthorized-take limits, and explicit mission failure
//   - Per-actor deduplication (by ActorId or actorKey) with optional Sedated->Defeated
//     escalation handling without double-counting
//   - Deterministic HuntSummary snapshots and tallies
//   - Non-throwing adapter for existing core/hunt.hpp MissionSpec / MissionTrigger /
//     HuntDinosaurSpawn structs

enum class TargetSex : std::uint8_t {
    Unknown = 0u,
    Male = 1u,
    Female = 2u,
};

enum class TargetSexReq : std::uint8_t {
    Any = 0u,
    Male = 1u,
    Female = 2u,
};

enum class TargetOutcome : std::uint8_t {
    Defeated = 0u,
    Sedated = 1u,
};

enum class ObjectiveOutcomeReq : std::uint8_t {
    Any = 0u,
    DefeatedOnly = 1u,
    SedatedOnly = 2u,
};

enum class ObjectiveRole : std::uint8_t {
    Required = 0u,
    Optional = 1u,
    Prohibited = 2u,
};

enum class ObjectiveStatus : std::uint8_t {
    InProgress = 0u,
    Completed = 1u,
    Failed = 2u,
};

enum class ObjectiveFailureReason : std::uint8_t {
    None = 0u,
    TimeExpired = 1u,
    ProhibitedTargetTaken = 2u,
    WrongOutcome = 3u,
};

enum class MissionStatus : std::uint8_t {
    Active = 0u,
    Succeeded = 1u,
    Failed = 2u,
};

enum class MissionFailureReason : std::uint8_t {
    None = 0u,
    InvalidMission = 1u,
    TimeExpired = 2u,
    ProhibitedTarget = 3u,
    WrongOutcome = 4u,
    UnauthorizedTargetLimit = 5u,
    HunterDowned = 6u,
    TargetsExhausted = 7u,
    Aborted = 8u,
};

enum class DeduplicationMode : std::uint8_t {
    OncePerActor = 0u,
    AllowSedatedToDefeatedTransition = 1u,
};

enum class ObjectiveAllocationPolicy : std::uint8_t {
    FirstMatching = 0u,
    AllMatching = 1u,
};

enum class TargetEventDisposition : std::uint8_t {
    Accepted = 0u,
    EscalatedToDefeated = 1u,
    DuplicateIgnored = 2u,
    InvalidEvent = 3u,
    MissionAlreadyEnded = 4u,
};

struct FieldTargetIdentity {
    ActorId actorId = kInvalidActorId;
    std::string actorKey;                 // Fallback unique key when actorId == kInvalidActorId
    std::string speciesTag;               // Custom or canonical species tag (ASCII case-insensitive)
    DinosaurSpecies species = DinosaurSpecies::Unknown; // Optional typed fallback when speciesTag is empty
    TargetSex sex = TargetSex::Unknown;
    float weight = 0.0f;                  // Non-negative finite weight (0 if unspecified)
    std::string groupTag;                 // Optional category/group tag (e.g. "protected", "trophy")
};

struct FieldTargetEvent {
    FieldTargetIdentity target{};
    TargetOutcome outcome = TargetOutcome::Defeated;
    std::optional<double> timestampSeconds; // Defaults to tracker elapsedSeconds when unset
};

struct TargetFilter {
    std::string speciesTag;               // Empty matches any species
    std::string groupTag;                 // Empty matches any group
    TargetSexReq sex = TargetSexReq::Any;
    float minWeight = 0.0f;               // > 0 requires target.weight >= minWeight
    float maxWeight = 0.0f;               // > 0 requires target.weight <= maxWeight
};

struct FieldObjectiveSpec {
    std::string id;
    std::string label;
    ObjectiveRole role = ObjectiveRole::Required;
    TargetFilter filter{};
    ObjectiveOutcomeReq outcomeReq = ObjectiveOutcomeReq::Any;
    std::uint32_t targetCount = 1u;       // Required count (>= 1 when !openEnded); for Prohibited, failure threshold
    bool openEnded = false;               // Stock Missions.sss quantity == 0 (pay per take, no fixed completion cap)
    bool failOnWrongOutcome = false;      // Fails objective if matching target gets wrong outcome
    double timeLimitSeconds = 0.0;        // 0 = no per-objective timer
    std::int64_t reward = 0;
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell mission rule defaults (time limit, unauthorized limit, auto-complete, dedup, allocation).
struct FieldMissionConfig {
    std::string missionId;
    std::string missionName;
    std::string mapName;
    std::vector<FieldObjectiveSpec> objectives;
    double missionTimeLimitSeconds = 0.0; // 0 = no mission-wide timer
    std::int32_t winWeightLbs = 0;        // Missions.sss "winweight" (pounds; 0 = unset)
    std::int32_t winTimeSeconds = 0;      // Missions.sss "wintime" (seconds; 0 = unset)
    std::int32_t episodeNumber = 0;       // [mission+0x10] (0x004AC556)
    std::int32_t missionIndex = 0;        // [mission+0x14] (0x004AC570; <= kMaxStarMissionIndex for stars)
    std::int32_t specialKind = 0;         // [mission+0x08] (MissionSpecialKind; 1=each, 4=/ton)
    std::int32_t missionPay = 0;          // getPay (0x004AC616); 0 triggers episode*1000 rescue fallback
    bool perTakePayFlag = false;          // byte[mission+0x82] ("each" suffix when special != 1 && != 4)
    std::uint32_t maxUnauthorizedTakes = 0u; // 0 = unlimited non-objective takes
    bool autoCompleteOnRequiredMet = true;
    bool normalizeSpeciesAliases = true;
    DeduplicationMode deduplicationMode = DeduplicationMode::OncePerActor;
    ObjectiveAllocationPolicy allocationPolicy = ObjectiveAllocationPolicy::FirstMatching;
};

struct MissionConfigValidation {
    bool valid = true;
    std::string error;
};

struct TargetEventResult {
    TargetEventDisposition disposition = TargetEventDisposition::InvalidEvent;
    std::vector<std::size_t> creditedObjectiveIndices;
    std::vector<std::size_t> revokedObjectiveIndices;
    std::vector<std::size_t> failedObjectiveIndices;
    MissionStatus missionStatus = MissionStatus::Active;
    MissionFailureReason failureReason = MissionFailureReason::None;
};

struct ObjectiveProgressSnapshot {
    std::string id;
    std::string label;
    ObjectiveRole role = ObjectiveRole::Required;
    ObjectiveOutcomeReq outcomeReq = ObjectiveOutcomeReq::Any;
    ObjectiveStatus status = ObjectiveStatus::InProgress;
    ObjectiveFailureReason failureReason = ObjectiveFailureReason::None;
    std::uint32_t currentCount = 0u;
    std::uint32_t targetCount = 0u;
    bool openEnded = false;
    double timeLimitSeconds = 0.0;
    std::int64_t reward = 0;
    std::int64_t earnedReward = 0;
};

struct SpeciesTally {
    std::string speciesTag;
    std::size_t totalTaken = 0u;
    std::size_t defeatedCount = 0u;
    std::size_t sedatedCount = 0u;
    float heaviestWeight = 0.0f;
};

struct RecordedTargetTake {
    ActorId actorId = kInvalidActorId;
    std::string actorKey;
    std::string speciesTag;
    std::string groupTag;
    TargetSex sex = TargetSex::Unknown;
    float weight = 0.0f;
    TargetOutcome outcome = TargetOutcome::Defeated;
    double timestampSeconds = 0.0;
    bool escalatedFromSedated = false;
    std::vector<std::size_t> creditedObjectiveIndices;
    std::vector<std::size_t> violatedObjectiveIndices;
};

struct HuntSummary {
    std::string missionId;
    std::string missionName;
    std::string mapName;
    MissionStatus status = MissionStatus::Active;
    MissionFailureReason failureReason = MissionFailureReason::None;
    std::string failureDetail;
    double elapsedSeconds = 0.0;
    double timeLimitSeconds = 0.0;
    bool hasTimeLimit = false;
    double remainingTimeSeconds = 0.0;
    std::size_t totalObjectives = 0u;
    std::size_t requiredObjectives = 0u;
    std::size_t completedRequiredObjectives = 0u;
    std::size_t optionalObjectives = 0u;
    std::size_t completedOptionalObjectives = 0u;
    std::size_t prohibitedObjectives = 0u;
    std::size_t failedObjectives = 0u;
    std::size_t totalEventsSubmitted = 0u;
    std::size_t acceptedEvents = 0u;
    std::size_t duplicateEventsIgnored = 0u;
    std::size_t invalidEventsIgnored = 0u;
    std::size_t postCompletionEventsIgnored = 0u;
    std::size_t uniqueTargetsTaken = 0u;
    std::size_t defeatedCount = 0u;
    std::size_t sedatedCount = 0u;
    std::size_t objectiveCreditedCount = 0u;
    std::size_t nonObjectiveTakeCount = 0u;
    std::size_t violationCount = 0u;
    std::int64_t earnedReward = 0;
    std::int64_t maxPossibleReward = 0;
    float heaviestTargetWeight = 0.0f;
    double totalWeightTaken = 0.0;
    std::int32_t winWeightLbs = 0;        // Missions.sss "winweight" (pounds; 0 = unset)
    std::int32_t winTimeSeconds = 0;      // Missions.sss "wintime" (seconds; 0 = unset)
    bool metWinWeight = false;            // evaluateMissionStars(): winWeightLbs > 0 && floor(totalWeightTaken) >= winWeightLbs
    bool metWinTime = false;              // evaluateMissionStars(): winTimeSeconds > 0 && Succeeded && ceil(elapsedSeconds) <= winTimeSeconds
    std::int32_t episodeNumber = 0;       // [mission+0x10] (0x004AC556)
    std::int32_t missionIndex = 0;        // [mission+0x14] (0x004AC570)
    std::int32_t specialKind = 0;         // [mission+0x08] (MissionSpecialKind)
    std::int32_t missionPay = 0;          // getPay (0x004AC616)
    bool perTakePayFlag = false;          // byte[mission+0x82]
    std::string payDisplay;               // formatMissionPayString() (0x004AC681..0x004AC752)
    std::int32_t rescueCostCredits = 0;   // computeRescueCreditCost() (0x00420A9D / 0x00433FA5)
    bool starsEligible = false;           // missionIndex > 0 && missionIndex <= kMaxStarMissionIndex (0x00421848 / 0x0048D2BD)
    std::vector<ObjectiveProgressSnapshot> objectives;
    std::vector<SpeciesTally> speciesTallies;
    std::vector<RecordedTargetTake> recordedTakes;
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell adapter policies mapping parsed MissionSpec triggers to FieldObjectiveSpec.
struct HuntMissionAdapterOptions {
    std::optional<int> needIndex;         // Required (1..numNeed) for random/trophy missions
    bool normalizeSpeciesAliases = true;
    ObjectiveOutcomeReq lethalTriggerOutcome = ObjectiveOutcomeReq::DefeatedOnly;
    ObjectiveOutcomeReq aliveTriggerOutcome = ObjectiveOutcomeReq::SedatedOnly;
    // Stock Missions.sss aliveFlag == 0 (e.g. Mission43) accepts either outcome;
    // defaults to DefeatedOnly to preserve existing shell adapter expectations.
    ObjectiveOutcomeReq eitherTriggerOutcome = ObjectiveOutcomeReq::DefeatedOnly;
    bool failOnWrongOutcomeForAliveTriggers = true;
    bool failOnWrongOutcomeForLethalTriggers = false;
    bool failOnWrongOutcomeForEitherTriggers = false;
    // Verified against Missions.sss: Mission42 ("five minutes") has trigger timeLimit=300,
    // Mission45 ("nine minutes") has trigger timeLimit=540 -> 1 unit = 1.0 second.
    double timeLimitUnitSeconds = 1.0;    // Multiplier for positive MissionTrigger::timeLimit (0 disables)
    double missionTimeLimitOverrideSeconds = 0.0;
    bool applyWeightReqAsMinimum = true;
    bool allowOpenEndedTriggers = true;   // Stock Missions.sss quantity == 0 (Mission15/33/36/43/46)
    std::uint32_t maxUnauthorizedTakes = 0u;
    bool autoCompleteOnRequiredMet = true;
    DeduplicationMode deduplicationMode = DeduplicationMode::AllowSedatedToDefeatedTransition;
    ObjectiveAllocationPolicy allocationPolicy = ObjectiveAllocationPolicy::FirstMatching;
};

struct HuntMissionAdaptResult {
    bool ok = false;
    std::string error;
    FieldMissionConfig config{};
    std::vector<std::string> warnings;
};

namespace detail {
namespace field_objectives {

inline bool hasEmbeddedNul(std::string_view text) noexcept {
    return text.find('\0') != std::string_view::npos;
}

inline std::string_view trimAscii(std::string_view text) noexcept {
    return detail::hunt::trimAscii(text);
}

inline std::string toLowerAscii(std::string_view text) {
    return detail::hunt::toLowerAscii(text);
}

inline bool isValidTargetSex(TargetSex sex) noexcept {
    return sex == TargetSex::Unknown || sex == TargetSex::Male || sex == TargetSex::Female;
}

inline bool isValidTargetSexReq(TargetSexReq req) noexcept {
    return req == TargetSexReq::Any || req == TargetSexReq::Male || req == TargetSexReq::Female;
}

inline bool isValidTargetOutcome(TargetOutcome outcome) noexcept {
    return outcome == TargetOutcome::Defeated || outcome == TargetOutcome::Sedated;
}

inline bool isValidObjectiveOutcomeReq(ObjectiveOutcomeReq req) noexcept {
    return req == ObjectiveOutcomeReq::Any ||
           req == ObjectiveOutcomeReq::DefeatedOnly ||
           req == ObjectiveOutcomeReq::SedatedOnly;
}

inline bool isValidObjectiveRole(ObjectiveRole role) noexcept {
    return role == ObjectiveRole::Required ||
           role == ObjectiveRole::Optional ||
           role == ObjectiveRole::Prohibited;
}

inline bool isValidDeduplicationMode(DeduplicationMode mode) noexcept {
    return mode == DeduplicationMode::OncePerActor ||
           mode == DeduplicationMode::AllowSedatedToDefeatedTransition;
}

inline bool isValidAllocationPolicy(ObjectiveAllocationPolicy policy) noexcept {
    return policy == ObjectiveAllocationPolicy::FirstMatching ||
           policy == ObjectiveAllocationPolicy::AllMatching;
}

inline bool isValidFailureReason(MissionFailureReason reason) noexcept {
    switch (reason) {
        case MissionFailureReason::None:
        case MissionFailureReason::InvalidMission:
        case MissionFailureReason::TimeExpired:
        case MissionFailureReason::ProhibitedTarget:
        case MissionFailureReason::WrongOutcome:
        case MissionFailureReason::UnauthorizedTargetLimit:
        case MissionFailureReason::HunterDowned:
        case MissionFailureReason::TargetsExhausted:
        case MissionFailureReason::Aborted:
            return true;
    }
    return false;
}

inline std::string canonicalizeSpeciesTag(std::string_view raw, bool normalizeAliases) {
    const std::string_view trimmed = trimAscii(raw);
    if (trimmed.empty()) {
        return {};
    }
    if (normalizeAliases) {
        const DinosaurSpecies parsed = detail::hunt::parseHuntSpeciesWithAliases(trimmed);
        const std::string_view canonical = dinosaurSpeciesName(parsed);
        if (!canonical.empty()) {
            return std::string(canonical);
        }
    }
    return std::string(trimmed);
}

inline std::string resolveTargetSpeciesTag(const FieldTargetIdentity& target,
                                           bool normalizeAliases) {
    const std::string_view trimmed = trimAscii(target.speciesTag);
    if (!trimmed.empty()) {
        return canonicalizeSpeciesTag(trimmed, normalizeAliases);
    }
    const std::string_view fromEnum = dinosaurSpeciesName(target.species);
    if (!fromEnum.empty()) {
        return std::string(fromEnum);
    }
    return {};
}

struct ActorDedupKey {
    bool hasActorId = false;
    ActorId actorId = kInvalidActorId;
    std::string keyLower;

    bool operator<(const ActorDedupKey& rhs) const noexcept {
        if (hasActorId != rhs.hasActorId) {
            return hasActorId > rhs.hasActorId;
        }
        if (hasActorId) {
            return actorId < rhs.actorId;
        }
        return keyLower < rhs.keyLower;
    }
};

inline std::optional<ActorDedupKey> makeDedupKey(const FieldTargetIdentity& target) {
    if (target.actorId != kInvalidActorId) {
        return ActorDedupKey{true, target.actorId, {}};
    }
    const std::string_view trimmed = trimAscii(target.actorKey);
    if (trimmed.empty() || hasEmbeddedNul(trimmed)) {
        return std::nullopt;
    }
    return ActorDedupKey{false, kInvalidActorId, toLowerAscii(trimmed)};
}

} // namespace field_objectives
} // namespace detail

inline TargetSex targetSexFromDinosaurSex(DinosaurSex sex) noexcept {
    return (sex == DinosaurSex::Female) ? TargetSex::Female : TargetSex::Male;
}

inline TargetSexReq targetSexReqFromMissionGender(MissionGenderReq req) noexcept {
    switch (req) {
        case MissionGenderReq::Male: return TargetSexReq::Male;
        case MissionGenderReq::Female: return TargetSexReq::Female;
        case MissionGenderReq::DontCare: return TargetSexReq::Any;
    }
    return TargetSexReq::Any;
}

inline std::optional<TargetOutcome> targetOutcomeFromVitalStatus(ActorVitalStatus status) noexcept {
    switch (status) {
        case ActorVitalStatus::Defeated: return TargetOutcome::Defeated;
        case ActorVitalStatus::Asleep: return TargetOutcome::Sedated;
        case ActorVitalStatus::Awake: return std::nullopt;
    }
    return std::nullopt;
}

inline FieldTargetIdentity makeFieldTargetIdentity(const HuntDinosaurSpawn& spawn,
                                                   ActorId actorId = kInvalidActorId) {
    FieldTargetIdentity id{};
    id.actorId = actorId;
    id.actorKey = spawn.actorName;
    id.species = spawn.species;
    id.speciesTag = !detail::field_objectives::trimAscii(spawn.speciesName).empty()
                        ? spawn.speciesName
                        : std::string(dinosaurSpeciesName(spawn.species));
    id.sex = targetSexFromDinosaurSex(spawn.sex);
    id.weight = (std::isfinite(spawn.interpolatedWeight) && spawn.interpolatedWeight > 0.0f)
                    ? spawn.interpolatedWeight
                    : 0.0f;
    return id;
}

inline bool matchesOutcomeRequirement(ObjectiveOutcomeReq req, TargetOutcome outcome) noexcept {
    switch (req) {
        case ObjectiveOutcomeReq::Any:
            return true;
        case ObjectiveOutcomeReq::DefeatedOnly:
            return outcome == TargetOutcome::Defeated;
        case ObjectiveOutcomeReq::SedatedOnly:
            return outcome == TargetOutcome::Sedated;
    }
    return false;
}

inline bool matchesTargetFilter(const TargetFilter& filter,
                                const FieldTargetIdentity& target,
                                bool normalizeSpeciesAliases = true) {
    const std::string filterSpecies =
        detail::field_objectives::canonicalizeSpeciesTag(filter.speciesTag, normalizeSpeciesAliases);
    if (!filterSpecies.empty()) {
        const std::string targetSpecies =
            detail::field_objectives::resolveTargetSpeciesTag(target, normalizeSpeciesAliases);
        if (!detail::hunt::iequalsAscii(filterSpecies, targetSpecies)) {
            return false;
        }
    }

    const std::string_view filterGroup = detail::field_objectives::trimAscii(filter.groupTag);
    if (!filterGroup.empty()) {
        const std::string_view targetGroup = detail::field_objectives::trimAscii(target.groupTag);
        if (!detail::hunt::iequalsAscii(filterGroup, targetGroup)) {
            return false;
        }
    }

    if (filter.sex == TargetSexReq::Male && target.sex != TargetSex::Male) {
        return false;
    }
    if (filter.sex == TargetSexReq::Female && target.sex != TargetSex::Female) {
        return false;
    }

    const float weight = (std::isfinite(target.weight) && target.weight > 0.0f) ? target.weight : 0.0f;
    if (filter.minWeight > 0.0f && weight < filter.minWeight) {
        return false;
    }
    if (filter.maxWeight > 0.0f && weight > filter.maxWeight) {
        return false;
    }
    return true;
}

inline MissionConfigValidation validateMissionConfig(const FieldMissionConfig& config) {
    auto fail = [](std::string msg) -> MissionConfigValidation {
        return MissionConfigValidation{false, std::move(msg)};
    };

    if (detail::field_objectives::hasEmbeddedNul(config.missionId) ||
        detail::field_objectives::hasEmbeddedNul(config.missionName) ||
        detail::field_objectives::hasEmbeddedNul(config.mapName)) {
        return fail("mission metadata contains embedded NUL");
    }
    if (!std::isfinite(config.missionTimeLimitSeconds) || config.missionTimeLimitSeconds < 0.0) {
        return fail("missionTimeLimitSeconds must be finite and non-negative");
    }
    if (config.winWeightLbs < 0) {
        return fail("winWeightLbs cannot be negative");
    }
    if (config.winTimeSeconds < 0) {
        return fail("winTimeSeconds cannot be negative");
    }
    if (!detail::field_objectives::isValidDeduplicationMode(config.deduplicationMode)) {
        return fail("invalid deduplicationMode");
    }
    if (!detail::field_objectives::isValidAllocationPolicy(config.allocationPolicy)) {
        return fail("invalid allocationPolicy");
    }
    if (config.objectives.empty()) {
        return fail("mission requires at least one objective");
    }

    std::size_t requiredCount = 0u;
    std::set<std::string> seenIds;
    for (std::size_t i = 0u; i < config.objectives.size(); ++i) {
        const FieldObjectiveSpec& obj = config.objectives[i];
        if (detail::field_objectives::hasEmbeddedNul(obj.id) ||
            detail::field_objectives::hasEmbeddedNul(obj.label) ||
            detail::field_objectives::hasEmbeddedNul(obj.filter.speciesTag) ||
            detail::field_objectives::hasEmbeddedNul(obj.filter.groupTag)) {
            return fail("objective string field contains embedded NUL");
        }
        if (!detail::field_objectives::isValidObjectiveRole(obj.role)) {
            return fail("invalid objective role");
        }
        if (!detail::field_objectives::isValidObjectiveOutcomeReq(obj.outcomeReq)) {
            return fail("invalid objective outcome requirement");
        }
        if (!detail::field_objectives::isValidTargetSexReq(obj.filter.sex)) {
            return fail("invalid objective target sex requirement");
        }
        if (obj.openEnded && obj.role == ObjectiveRole::Prohibited) {
            return fail("prohibited objective cannot be openEnded");
        }
        if (!obj.openEnded && obj.targetCount == 0u) {
            return fail("objective targetCount must be at least 1");
        }
        if (!std::isfinite(obj.timeLimitSeconds) || obj.timeLimitSeconds < 0.0) {
            return fail("objective timeLimitSeconds must be finite and non-negative");
        }
        if (!std::isfinite(obj.filter.minWeight) || obj.filter.minWeight < 0.0f ||
            !std::isfinite(obj.filter.maxWeight) || obj.filter.maxWeight < 0.0f) {
            return fail("objective weight bounds must be finite and non-negative");
        }
        if (obj.filter.maxWeight > 0.0f && obj.filter.minWeight > obj.filter.maxWeight) {
            return fail("objective minWeight exceeds maxWeight");
        }
        const std::string_view trimmedId = detail::field_objectives::trimAscii(obj.id);
        if (!trimmedId.empty()) {
            const std::string key = detail::field_objectives::toLowerAscii(trimmedId);
            if (!seenIds.insert(key).second) {
                return fail("duplicate objective id: " + std::string(trimmedId));
            }
        }
        if (obj.role == ObjectiveRole::Required) {
            ++requiredCount;
        }
    }

    if (config.autoCompleteOnRequiredMet && requiredCount == 0u) {
        return fail("autoCompleteOnRequiredMet requires at least one Required objective");
    }

    return MissionConfigValidation{true, {}};
}

// Adapts parsed core/hunt.hpp MissionSpec (data source) into shell FieldMissionConfig rules.
// PLACEHOLDER: pending PrimalPrey.exe parity — trigger outcome/failure/time-limit/weight interpretation and unmapped special flag.
inline HuntMissionAdaptResult adaptHuntMissionSpec(
    const MissionSpec& mission,
    const HuntMissionAdapterOptions& options = {}) {
    HuntMissionAdaptResult out{};
    auto fail = [&](std::string msg) -> HuntMissionAdaptResult {
        out.ok = false;
        out.error = std::move(msg);
        out.config = FieldMissionConfig{};
        return out;
    };

    if (!std::isfinite(options.timeLimitUnitSeconds) || options.timeLimitUnitSeconds < 0.0) {
        return fail("timeLimitUnitSeconds must be finite and non-negative");
    }
    if (!std::isfinite(options.missionTimeLimitOverrideSeconds) ||
        options.missionTimeLimitOverrideSeconds < 0.0) {
        return fail("missionTimeLimitOverrideSeconds must be finite and non-negative");
    }

    const std::vector<MissionTrigger>* activeTriggers = nullptr;
    std::string groupNeedText;
    if (mission.usesNeedGroups()) {
        if (!options.needIndex.has_value()) {
            return fail("random/trophy mission requires an explicit needIndex (1..numNeed)");
        }
        if (*options.needIndex < 1 ||
            *options.needIndex > static_cast<int>(mission.needGroups.size())) {
            return fail("mission needIndex out of range");
        }
        const MissionNeedGroup& group =
            mission.needGroups[static_cast<std::size_t>(*options.needIndex - 1)];
        activeTriggers = &group.triggers;
        groupNeedText = group.needText;
    } else {
        if (options.needIndex.has_value()) {
            return fail("non-random mission does not accept a needIndex");
        }
        activeTriggers = &mission.triggers;
    }

    if (activeTriggers == nullptr || activeTriggers->empty()) {
        return fail("mission has no active triggers");
    }

    FieldMissionConfig cfg{};
    cfg.missionId = mission.objectName;
    cfg.missionName = !detail::field_objectives::trimAscii(mission.displayName).empty()
                          ? mission.displayName
                          : mission.objectName;
    cfg.mapName = mission.mapName;
    cfg.missionTimeLimitSeconds = options.missionTimeLimitOverrideSeconds;
    cfg.winWeightLbs = mission.winWeightLbs;
    cfg.winTimeSeconds = mission.winTimeSeconds;
    cfg.maxUnauthorizedTakes = options.maxUnauthorizedTakes;
    cfg.autoCompleteOnRequiredMet = options.autoCompleteOnRequiredMet;
    cfg.normalizeSpeciesAliases = options.normalizeSpeciesAliases;
    cfg.deduplicationMode = options.deduplicationMode;
    cfg.allocationPolicy = options.allocationPolicy;
    cfg.objectives.reserve(activeTriggers->size());

    std::set<std::string> usedIds;
    bool allOpenEnded = true;
    for (std::size_t i = 0u; i < activeTriggers->size(); ++i) {
        const MissionTrigger& trig = (*activeTriggers)[i];
        if (trig.quantity < 0) {
            return fail("mission trigger quantity cannot be negative");
        }
        if (trig.quantity == 0 && !options.allowOpenEndedTriggers) {
            return fail("mission trigger quantity must be positive");
        }
        const bool isOpenEnded = (trig.quantity == 0);
        if (!isOpenEnded) {
            allOpenEnded = false;
        }
        if (trig.timeLimit < 0) {
            return fail("mission trigger timeLimit cannot be negative");
        }
        if (trig.weightReq < 0) {
            return fail("mission trigger weightReq cannot be negative");
        }

        std::string speciesTag;
        if (options.normalizeSpeciesAliases) {
            const DinosaurSpecies sp =
                (trig.targetSpecies != DinosaurSpecies::Unknown)
                    ? trig.targetSpecies
                    : detail::hunt::parseHuntSpeciesWithAliases(trig.targetSpeciesRaw);
            const std::string_view canonical = dinosaurSpeciesName(sp);
            if (!canonical.empty()) {
                speciesTag = std::string(canonical);
            } else {
                speciesTag = std::string(detail::field_objectives::trimAscii(trig.targetSpeciesRaw));
            }
        } else {
            speciesTag = std::string(detail::field_objectives::trimAscii(trig.targetSpeciesRaw));
            if (speciesTag.empty() && trig.targetSpecies != DinosaurSpecies::Unknown) {
                speciesTag = std::string(dinosaurSpeciesName(trig.targetSpecies));
            }
        }

        if (speciesTag.empty()) {
            return fail("mission trigger missing target species");
        }

        std::string objId = std::string(detail::field_objectives::trimAscii(trig.key));
        if (objId.empty()) {
            objId = "trigger" + std::to_string(i + 1u);
        }
        if (!usedIds.insert(detail::field_objectives::toLowerAscii(objId)).second) {
            objId += "_" + std::to_string(i + 1u);
            usedIds.insert(detail::field_objectives::toLowerAscii(objId));
        }

        FieldObjectiveSpec obj{};
        obj.id = std::move(objId);
        obj.label = (!groupNeedText.empty() && activeTriggers->size() == 1u)
                        ? groupNeedText
                        : (isOpenEnded ? (speciesTag + " (open-ended)")
                                       : (speciesTag + " x" + std::to_string(trig.quantity)));
        obj.role = ObjectiveRole::Required;
        obj.filter.speciesTag = speciesTag;
        obj.filter.sex = targetSexReqFromMissionGender(trig.gender);
        if (options.applyWeightReqAsMinimum && trig.weightReq > 0) {
            obj.filter.minWeight = static_cast<float>(trig.weightReq);
        }
        // Stock Missions.sss trigger alive flag:
        //   1 = alive/tranquilized required (e.g. Mission11, Mission12, Mission21, Mission45)
        //   2 = dead/corpse/trophy (e.g. Mission13, Mission14, Mission16, Mission23, Mission44)
        //   0 = either (e.g. Mission43) -> options.eitherTriggerOutcome
        if (trig.aliveFlag == 1) {
            obj.outcomeReq = options.aliveTriggerOutcome;
            obj.failOnWrongOutcome = options.failOnWrongOutcomeForAliveTriggers;
        } else if (trig.aliveFlag == 2) {
            obj.outcomeReq = options.lethalTriggerOutcome;
            obj.failOnWrongOutcome = options.failOnWrongOutcomeForLethalTriggers;
        } else {
            obj.outcomeReq = options.eitherTriggerOutcome;
            obj.failOnWrongOutcome = options.failOnWrongOutcomeForEitherTriggers;
        }
        obj.openEnded = isOpenEnded;
        obj.targetCount = isOpenEnded ? 0u : static_cast<std::uint32_t>(trig.quantity);
        if (trig.timeLimit > 0 && options.timeLimitUnitSeconds > 0.0) {
            obj.timeLimitSeconds = static_cast<double>(trig.timeLimit) * options.timeLimitUnitSeconds;
        }
        obj.reward = static_cast<std::int64_t>(trig.pay);

        // Verified Missions.sss special flags (lines 8-9) and original binary pay formatter (0x004AC681..0x004AC752):
        //   1 = egg mission (e.g. Mission15); pay formats as "%d each" (0x005FAA58)
        //   4 = pay-by-weight special; pay formats as "%d / ton" (0x004AC6F8..0x004AC713, 0x005FAA60)
        //       (exact runtime ton-payout rounding still pending exe verification)
        if (trig.special == static_cast<std::int32_t>(MissionSpecialKind::EggMission)) {
            obj.filter.groupTag = "egg";
        } else if (trig.special == static_cast<std::int32_t>(MissionSpecialKind::PayByPound)) {
            // Recognized flag: formats as "%d / ton" per 0x004AC6F8..0x004AC713; payout math pending exe verification.
        } else if (trig.special != 0) {
            out.warnings.push_back("trigger '" + obj.id + "' carries unmapped special=" +
                                   std::to_string(trig.special));
        }
        if (activeTriggers->size() == 1u) {
            cfg.specialKind = trig.special;
            cfg.missionPay = trig.pay;
            cfg.perTakePayFlag = isOpenEnded;
        }
        cfg.objectives.push_back(std::move(obj));
    }

    if (allOpenEnded) {
        cfg.autoCompleteOnRequiredMet = false;
    }

    const MissionConfigValidation validation = validateMissionConfig(cfg);
    if (!validation.valid) {
        return fail(validation.error);
    }

    out.ok = true;
    out.config = std::move(cfg);
    return out;
}

inline HuntMissionAdaptResult adaptHuntMissionByName(
    const MissionScript& script,
    std::string_view missionName,
    const HuntMissionAdapterOptions& options = {}) {
    HuntMissionAdaptResult out{};
    if (detail::field_objectives::trimAscii(missionName).empty()) {
        out.error = "explicit missionName is required";
        return out;
    }
    const MissionSpec* spec = script.findMission(missionName);
    if (spec == nullptr) {
        out.error = "unknown missionName in MissionScript";
        return out;
    }
    return adaptHuntMissionSpec(*spec, options);
}

// Original binary mission scoring/payout helpers (SHA-256 4FE6AEB8...B6278):
//   - kMaxStarMissionIndex: 0x00421848 / 0x0048D2BD (`cmp eax, 6; jg/jle` on [mission+0x14])
//   - formatMissionPayString: 0x004AC681..0x004AC752 (`[+0x8]==1` -> "%d each", `[+0x8]==4` -> "%d / ton",
//     `byte[+0x82]!=0` -> "%d each", else "%d")
//   - computeRescueCreditCost: 0x00420A9D..0x00420AEB & 0x00433FA5..0x00433FF3 (`pay==0 ? episode*1000 : pay/2`)
//   - evaluateMissionStars: 0x0048F34D..0x0048F43A (`totalWeight>=winWeight`, `elapsed!=-1 && elapsed<=winTime`)
inline constexpr std::int32_t kMaxStarMissionIndex = 6;

inline std::string formatMissionPayString(std::int32_t pay, std::int32_t special, bool perTakeFlag) {
    if (special == static_cast<std::int32_t>(MissionSpecialKind::EggMission)) {
        return std::to_string(pay) + " each";
    }
    if (special == static_cast<std::int32_t>(MissionSpecialKind::PayByPound)) {
        return std::to_string(pay) + " / ton";
    }
    if (perTakeFlag) {
        return std::to_string(pay) + " each";
    }
    return std::to_string(pay);
}

inline std::int32_t computeRescueCreditCost(std::int32_t missionPay, std::int32_t episodeNumber) {
    if (missionPay == 0) {
        return episodeNumber * 1000;
    }
    return missionPay / 2;
}

struct MissionStarResult {
    bool weightStar = false;
    bool timeStar = false;
};

inline MissionStarResult evaluateMissionStars(std::int32_t totalWeightLbs,
                                              std::int32_t winWeightLbs,
                                              std::int32_t elapsedSeconds,
                                              std::int32_t winTimeSeconds) {
    MissionStarResult out{};
    out.weightStar = (totalWeightLbs >= winWeightLbs);
    out.timeStar = (elapsedSeconds != -1 && elapsedSeconds <= winTimeSeconds);
    return out;
}

class FieldMissionTracker {
public:
    explicit FieldMissionTracker(FieldMissionConfig config)
        : config_(std::move(config)) {
        reset();
    }

    bool isValid() const noexcept { return configValid_; }
    MissionStatus status() const noexcept { return status_; }
    MissionFailureReason failureReason() const noexcept { return failureReason_; }
    const std::string& failureDetail() const noexcept { return failureDetail_; }
    double elapsedSeconds() const noexcept { return elapsedSeconds_; }
    const FieldMissionConfig& config() const noexcept { return config_; }

    bool allRequiredCompleted() const noexcept {
        if (!configValid_) {
            return false;
        }
        for (std::size_t i = 0u; i < config_.objectives.size(); ++i) {
            const FieldObjectiveSpec& spec = config_.objectives[i];
            if (spec.role != ObjectiveRole::Required) {
                continue;
            }
            if (spec.openEnded) {
                if (objectiveStates_[i].currentCount == 0u) {
                    return false;
                }
            } else if (objectiveStates_[i].status != ObjectiveStatus::Completed) {
                return false;
            }
        }
        return true;
    }

    bool hasRecordedActor(ActorId actorId) const noexcept {
        if (actorId == kInvalidActorId) {
            return false;
        }
        const detail::field_objectives::ActorDedupKey key{true, actorId, {}};
        return actorIndexByKey_.find(key) != actorIndexByKey_.end();
    }

    bool hasRecordedActorKey(std::string_view actorKey) const {
        const std::string_view trimmed = detail::field_objectives::trimAscii(actorKey);
        if (trimmed.empty() || detail::field_objectives::hasEmbeddedNul(trimmed)) {
            return false;
        }
        const detail::field_objectives::ActorDedupKey key{
            false, kInvalidActorId, detail::field_objectives::toLowerAscii(trimmed)};
        return actorIndexByKey_.find(key) != actorIndexByKey_.end();
    }

    void reset() {
        elapsedSeconds_ = 0.0;
        totalEventsSubmitted_ = 0u;
        acceptedEvents_ = 0u;
        duplicateEventsIgnored_ = 0u;
        invalidEventsIgnored_ = 0u;
        postCompletionEventsIgnored_ = 0u;
        violationCount_ = 0u;
        actorIndexByKey_.clear();
        recordedTakes_.clear();
        objectiveStates_.clear();
        failureDetail_.clear();

        const MissionConfigValidation check = validateMissionConfig(config_);
        configValid_ = check.valid;
        if (!configValid_) {
            status_ = MissionStatus::Failed;
            failureReason_ = MissionFailureReason::InvalidMission;
            failureDetail_ = check.error;
            return;
        }

        status_ = MissionStatus::Active;
        failureReason_ = MissionFailureReason::None;
        objectiveStates_.resize(config_.objectives.size());
    }

    TargetEventResult recordTargetEvent(const FieldTargetEvent& event) {
        TargetEventResult out{};
        ++totalEventsSubmitted_;

        if (status_ != MissionStatus::Active) {
            ++postCompletionEventsIgnored_;
            out.disposition = TargetEventDisposition::MissionAlreadyEnded;
            out.missionStatus = status_;
            out.failureReason = failureReason_;
            return out;
        }

        if (!isValidEvent(event)) {
            ++invalidEventsIgnored_;
            out.disposition = TargetEventDisposition::InvalidEvent;
            out.missionStatus = status_;
            out.failureReason = failureReason_;
            return out;
        }

        const auto dedupKeyOpt = detail::field_objectives::makeDedupKey(event.target);
        if (!dedupKeyOpt.has_value()) {
            ++invalidEventsIgnored_;
            out.disposition = TargetEventDisposition::InvalidEvent;
            out.missionStatus = status_;
            out.failureReason = failureReason_;
            return out;
        }

        const double timestamp = event.timestampSeconds.value_or(elapsedSeconds_);
        const auto existingIt = actorIndexByKey_.find(*dedupKeyOpt);
        if (existingIt != actorIndexByKey_.end()) {
            RecordedTargetTake& existing = recordedTakes_[existingIt->second];
            const bool canEscalate =
                (config_.deduplicationMode == DeduplicationMode::AllowSedatedToDefeatedTransition) &&
                existing.outcome == TargetOutcome::Sedated &&
                event.outcome == TargetOutcome::Defeated;
            if (!canEscalate) {
                ++duplicateEventsIgnored_;
                out.disposition = TargetEventDisposition::DuplicateIgnored;
                out.missionStatus = status_;
                out.failureReason = failureReason_;
                return out;
            }

            ++acceptedEvents_;
            out.disposition = TargetEventDisposition::EscalatedToDefeated;
            existing.outcome = TargetOutcome::Defeated;
            existing.timestampSeconds = timestamp;
            existing.escalatedFromSedated = true;

            // Revoke credits on SedatedOnly objectives because the target is no longer alive.
            std::vector<std::size_t> retainedCredits;
            retainedCredits.reserve(existing.creditedObjectiveIndices.size());
            for (std::size_t objIdx : existing.creditedObjectiveIndices) {
                if (config_.objectives[objIdx].outcomeReq == ObjectiveOutcomeReq::SedatedOnly) {
                    ObjectiveRuntimeState& st = objectiveStates_[objIdx];
                    if (st.currentCount > 0u) {
                        --st.currentCount;
                    }
                    if (st.status == ObjectiveStatus::Completed &&
                        st.currentCount < config_.objectives[objIdx].targetCount) {
                        st.status = ObjectiveStatus::InProgress;
                    }
                    out.revokedObjectiveIndices.push_back(objIdx);
                } else {
                    retainedCredits.push_back(objIdx);
                }
            }
            existing.creditedObjectiveIndices = std::move(retainedCredits);

            evaluateTakeAgainstObjectives(event.target, TargetOutcome::Defeated, existing, out);
            out.missionStatus = status_;
            out.failureReason = failureReason_;
            return out;
        }

        ++acceptedEvents_;
        out.disposition = TargetEventDisposition::Accepted;

        RecordedTargetTake rec{};
        rec.actorId = event.target.actorId;
        rec.actorKey = std::string(detail::field_objectives::trimAscii(event.target.actorKey));
        rec.speciesTag = detail::field_objectives::resolveTargetSpeciesTag(
            event.target, config_.normalizeSpeciesAliases);
        rec.groupTag = std::string(detail::field_objectives::trimAscii(event.target.groupTag));
        rec.sex = event.target.sex;
        rec.weight = (event.target.weight > 0.0f) ? event.target.weight : 0.0f;
        rec.outcome = event.outcome;
        rec.timestampSeconds = timestamp;

        const std::size_t takeIndex = recordedTakes_.size();
        recordedTakes_.push_back(std::move(rec));
        actorIndexByKey_.emplace(*dedupKeyOpt, takeIndex);

        evaluateTakeAgainstObjectives(event.target, event.outcome, recordedTakes_[takeIndex], out);
        out.missionStatus = status_;
        out.failureReason = failureReason_;
        return out;
    }

    // Advances mission elapsed time. Returns true if mission status changed.
    bool advanceTime(double dtSeconds) {
        if (status_ != MissionStatus::Active || !std::isfinite(dtSeconds) || dtSeconds <= 0.0) {
            return false;
        }
        const double nextElapsed = elapsedSeconds_ + dtSeconds;
        if (!std::isfinite(nextElapsed)) {
            return false;
        }
        elapsedSeconds_ = nextElapsed;

        bool requiredExpired = false;
        for (std::size_t i = 0u; i < config_.objectives.size(); ++i) {
            const FieldObjectiveSpec& spec = config_.objectives[i];
            ObjectiveRuntimeState& st = objectiveStates_[i];
            if (spec.timeLimitSeconds <= 0.0 || st.status != ObjectiveStatus::InProgress) {
                continue;
            }
            if (elapsedSeconds_ >= spec.timeLimitSeconds) {
                if (spec.role == ObjectiveRole::Prohibited) {
                    st.status = ObjectiveStatus::Completed;
                } else {
                    st.status = ObjectiveStatus::Failed;
                    st.failureReason = ObjectiveFailureReason::TimeExpired;
                    if (spec.role == ObjectiveRole::Required) {
                        requiredExpired = true;
                    }
                }
            }
        }

        if (requiredExpired) {
            status_ = MissionStatus::Failed;
            failureReason_ = MissionFailureReason::TimeExpired;
            failureDetail_ = "required objective time limit expired";
            return true;
        }

        if (config_.missionTimeLimitSeconds > 0.0 &&
            elapsedSeconds_ >= config_.missionTimeLimitSeconds) {
            for (std::size_t i = 0u; i < config_.objectives.size(); ++i) {
                if (config_.objectives[i].role == ObjectiveRole::Required &&
                    objectiveStates_[i].status == ObjectiveStatus::InProgress) {
                    objectiveStates_[i].status = ObjectiveStatus::Failed;
                    objectiveStates_[i].failureReason = ObjectiveFailureReason::TimeExpired;
                }
            }
            status_ = MissionStatus::Failed;
            failureReason_ = MissionFailureReason::TimeExpired;
            failureDetail_ = "mission time limit expired";
            return true;
        }

        return false;
    }

    // Completes an active hunt on extraction (useful when autoCompleteOnRequiredMet == false).
    // Returns true if mission status changed.
    bool completeExtraction(bool failIfIncomplete = false) {
        if (status_ != MissionStatus::Active) {
            return false;
        }
        if (allRequiredCompleted()) {
            markMissionSucceeded();
            return true;
        }
        if (failIfIncomplete) {
            status_ = MissionStatus::Failed;
            failureReason_ = MissionFailureReason::Aborted;
            failureDetail_ = "extracted before completing required objectives";
            return true;
        }
        return false;
    }

    bool failMission(MissionFailureReason reason, std::string detail = {}) {
        if (status_ != MissionStatus::Active) {
            return false;
        }
        if (!detail::field_objectives::isValidFailureReason(reason) ||
            reason == MissionFailureReason::None) {
            reason = MissionFailureReason::Aborted;
        }
        status_ = MissionStatus::Failed;
        failureReason_ = reason;
        failureDetail_ = std::move(detail);
        return true;
    }

    HuntSummary summary() const {
        HuntSummary s{};
        s.missionId = config_.missionId;
        s.missionName = config_.missionName;
        s.mapName = config_.mapName;
        s.status = status_;
        s.failureReason = failureReason_;
        s.failureDetail = failureDetail_;
        s.elapsedSeconds = elapsedSeconds_;
        s.timeLimitSeconds = config_.missionTimeLimitSeconds;
        s.winWeightLbs = config_.winWeightLbs;
        s.winTimeSeconds = config_.winTimeSeconds;
        s.episodeNumber = config_.episodeNumber;
        s.missionIndex = config_.missionIndex;
        s.specialKind = config_.specialKind;
        s.missionPay = config_.missionPay;
        s.perTakePayFlag = config_.perTakePayFlag;
        s.hasTimeLimit = (config_.missionTimeLimitSeconds > 0.0);
        if (s.hasTimeLimit) {
            const double rem = config_.missionTimeLimitSeconds - elapsedSeconds_;
            s.remainingTimeSeconds = (rem > 0.0) ? rem : 0.0;
        }

        s.totalEventsSubmitted = totalEventsSubmitted_;
        s.acceptedEvents = acceptedEvents_;
        s.duplicateEventsIgnored = duplicateEventsIgnored_;
        s.invalidEventsIgnored = invalidEventsIgnored_;
        s.postCompletionEventsIgnored = postCompletionEventsIgnored_;
        s.violationCount = violationCount_;

        if (configValid_) {
            s.totalObjectives = config_.objectives.size();
            s.objectives.reserve(config_.objectives.size());
            for (std::size_t i = 0u; i < config_.objectives.size(); ++i) {
                const FieldObjectiveSpec& spec = config_.objectives[i];
                const ObjectiveRuntimeState& st = objectiveStates_[i];

                ObjectiveProgressSnapshot snap{};
                snap.id = spec.id;
                snap.label = spec.label;
                snap.role = spec.role;
                snap.outcomeReq = spec.outcomeReq;
                snap.status = st.status;
                snap.failureReason = st.failureReason;
                snap.currentCount = st.currentCount;
                snap.targetCount = spec.targetCount;
                snap.openEnded = spec.openEnded;
                snap.timeLimitSeconds = spec.timeLimitSeconds;
                snap.reward = spec.reward;
                snap.earnedReward = spec.openEnded
                                        ? (static_cast<std::int64_t>(st.currentCount) * spec.reward)
                                        : ((st.status == ObjectiveStatus::Completed) ? spec.reward : 0);

                if (spec.reward > 0 && !spec.openEnded) {
                    s.maxPossibleReward += spec.reward;
                }
                s.earnedReward += snap.earnedReward;

                if (spec.role == ObjectiveRole::Required) {
                    ++s.requiredObjectives;
                    if (st.status == ObjectiveStatus::Completed) {
                        ++s.completedRequiredObjectives;
                    }
                } else if (spec.role == ObjectiveRole::Optional) {
                    ++s.optionalObjectives;
                    if (st.status == ObjectiveStatus::Completed) {
                        ++s.completedOptionalObjectives;
                    }
                } else if (spec.role == ObjectiveRole::Prohibited) {
                    ++s.prohibitedObjectives;
                }
                if (st.status == ObjectiveStatus::Failed) {
                    ++s.failedObjectives;
                }
                s.objectives.push_back(std::move(snap));
            }
        }

        s.uniqueTargetsTaken = recordedTakes_.size();
        s.recordedTakes = recordedTakes_;

        std::map<std::string, SpeciesTally> tallyByLower;
        for (const RecordedTargetTake& take : recordedTakes_) {
            if (take.outcome == TargetOutcome::Defeated) {
                ++s.defeatedCount;
            } else {
                ++s.sedatedCount;
            }
            if (!take.creditedObjectiveIndices.empty()) {
                ++s.objectiveCreditedCount;
            } else {
                ++s.nonObjectiveTakeCount;
            }
            if (take.weight > s.heaviestTargetWeight) {
                s.heaviestTargetWeight = take.weight;
            }
            if (std::isfinite(take.weight) && take.weight > 0.0f) {
                s.totalWeightTaken += static_cast<double>(take.weight);
            }

            const std::string displayTag = take.speciesTag.empty() ? "Unknown" : take.speciesTag;
            const std::string sortKey = detail::field_objectives::toLowerAscii(displayTag);
            SpeciesTally& tally = tallyByLower[sortKey];
            if (tally.speciesTag.empty()) {
                tally.speciesTag = displayTag;
            }
            ++tally.totalTaken;
            if (take.outcome == TargetOutcome::Defeated) {
                ++tally.defeatedCount;
            } else {
                ++tally.sedatedCount;
            }
            if (take.weight > tally.heaviestWeight) {
                tally.heaviestWeight = take.weight;
            }
        }

        s.speciesTallies.reserve(tallyByLower.size());
        for (auto& kv : tallyByLower) {
            s.speciesTallies.push_back(std::move(kv.second));
        }

        const bool hasMissionPayMeta =
            (s.missionPay > 0 || s.specialKind != 0 || s.perTakePayFlag);
        if (hasMissionPayMeta) {
            s.payDisplay = formatMissionPayString(s.missionPay, s.specialKind, s.perTakePayFlag);
        }
        if (s.missionPay > 0 || s.episodeNumber > 0) {
            s.rescueCostCredits = computeRescueCreditCost(s.missionPay, s.episodeNumber);
        }
        s.starsEligible = (s.missionIndex > 0 && s.missionIndex <= kMaxStarMissionIndex);
        const std::int32_t totalWeightI32 = static_cast<std::int32_t>(
            std::clamp(std::floor(s.totalWeightTaken), 0.0,
                       static_cast<double>(std::numeric_limits<std::int32_t>::max())));
        const std::int32_t elapsedForStars =
            (s.status == MissionStatus::Succeeded)
                ? static_cast<std::int32_t>(
                      std::clamp(std::ceil(s.elapsedSeconds), 0.0,
                                 static_cast<double>(std::numeric_limits<std::int32_t>::max())))
                : -1;
        const MissionStarResult stars =
            evaluateMissionStars(totalWeightI32, s.winWeightLbs, elapsedForStars, s.winTimeSeconds);
        s.metWinWeight = (s.winWeightLbs > 0 && stars.weightStar);
        s.metWinTime = (s.winTimeSeconds > 0 && stars.timeStar);

        return s;
    }

private:
    struct ObjectiveRuntimeState {
        ObjectiveStatus status = ObjectiveStatus::InProgress;
        ObjectiveFailureReason failureReason = ObjectiveFailureReason::None;
        std::uint32_t currentCount = 0u;
    };

    static bool containsIndex(const std::vector<std::size_t>& list, std::size_t idx) noexcept {
        return std::find(list.begin(), list.end(), idx) != list.end();
    }

    static bool isValidEvent(const FieldTargetEvent& event) noexcept {
        if (!detail::field_objectives::isValidTargetOutcome(event.outcome) ||
            !detail::field_objectives::isValidTargetSex(event.target.sex)) {
            return false;
        }
        if (!std::isfinite(event.target.weight) || event.target.weight < 0.0f) {
            return false;
        }
        if (detail::field_objectives::hasEmbeddedNul(event.target.actorKey) ||
            detail::field_objectives::hasEmbeddedNul(event.target.speciesTag) ||
            detail::field_objectives::hasEmbeddedNul(event.target.groupTag)) {
            return false;
        }
        if (event.timestampSeconds.has_value() &&
            (!std::isfinite(*event.timestampSeconds) || *event.timestampSeconds < 0.0)) {
            return false;
        }
        return true;
    }

    std::size_t countNonObjectiveTakes() const noexcept {
        std::size_t count = 0u;
        for (const RecordedTargetTake& take : recordedTakes_) {
            if (take.creditedObjectiveIndices.empty()) {
                ++count;
            }
        }
        return count;
    }

    void markMissionSucceeded() noexcept {
        status_ = MissionStatus::Succeeded;
        failureReason_ = MissionFailureReason::None;
        failureDetail_.clear();
        for (std::size_t i = 0u; i < config_.objectives.size(); ++i) {
            if (config_.objectives[i].role == ObjectiveRole::Prohibited &&
                objectiveStates_[i].status == ObjectiveStatus::InProgress) {
                objectiveStates_[i].status = ObjectiveStatus::Completed;
            }
        }
    }

    // PLACEHOLDER: pending PrimalPrey.exe parity — shell objective evaluation order (Prohibited, Pass A credit, Pass B wrong-outcome, unauthorized limit, auto-complete).
    void evaluateTakeAgainstObjectives(const FieldTargetIdentity& target,
                                       TargetOutcome outcome,
                                       RecordedTargetTake& take,
                                       TargetEventResult& out) {
        // 1. Always evaluate active Prohibited rules first.
        bool prohibitedTriggered = false;
        for (std::size_t i = 0u; i < config_.objectives.size(); ++i) {
            const FieldObjectiveSpec& spec = config_.objectives[i];
            ObjectiveRuntimeState& st = objectiveStates_[i];
            if (spec.role != ObjectiveRole::Prohibited || st.status != ObjectiveStatus::InProgress) {
                continue;
            }
            if (containsIndex(take.violatedObjectiveIndices, i)) {
                continue;
            }
            if (!matchesTargetFilter(spec.filter, target, config_.normalizeSpeciesAliases) ||
                !matchesOutcomeRequirement(spec.outcomeReq, outcome)) {
                continue;
            }
            ++st.currentCount;
            ++violationCount_;
            take.violatedObjectiveIndices.push_back(i);
            if (st.currentCount >= spec.targetCount) {
                st.status = ObjectiveStatus::Failed;
                st.failureReason = ObjectiveFailureReason::ProhibitedTargetTaken;
                out.failedObjectiveIndices.push_back(i);
                prohibitedTriggered = true;
            }
        }

        if (prohibitedTriggered) {
            status_ = MissionStatus::Failed;
            failureReason_ = MissionFailureReason::ProhibitedTarget;
            failureDetail_ = "prohibited target taken";
            return;
        }

        // 2. Pass A: credit matching incomplete Required/Optional objectives with valid outcome.
        const bool alreadyHoldsCredit = !take.creditedObjectiveIndices.empty();
        if (!alreadyHoldsCredit ||
            config_.allocationPolicy == ObjectiveAllocationPolicy::AllMatching) {
            for (std::size_t i = 0u; i < config_.objectives.size(); ++i) {
                const FieldObjectiveSpec& spec = config_.objectives[i];
                ObjectiveRuntimeState& st = objectiveStates_[i];
                if (spec.role == ObjectiveRole::Prohibited ||
                    st.status != ObjectiveStatus::InProgress) {
                    continue;
                }
                if (containsIndex(take.creditedObjectiveIndices, i)) {
                    continue;
                }
                if (!matchesTargetFilter(spec.filter, target, config_.normalizeSpeciesAliases) ||
                    !matchesOutcomeRequirement(spec.outcomeReq, outcome)) {
                    continue;
                }
                ++st.currentCount;
                take.creditedObjectiveIndices.push_back(i);
                out.creditedObjectiveIndices.push_back(i);
                if (!spec.openEnded && st.currentCount >= spec.targetCount) {
                    st.status = ObjectiveStatus::Completed;
                }
                if (config_.allocationPolicy == ObjectiveAllocationPolicy::FirstMatching) {
                    break;
                }
            }
        }

        // 3. Pass B: if the target holds no objective credit, check failOnWrongOutcome rules.
        if (take.creditedObjectiveIndices.empty()) {
            bool requiredWrongOutcome = false;
            for (std::size_t i = 0u; i < config_.objectives.size(); ++i) {
                const FieldObjectiveSpec& spec = config_.objectives[i];
                ObjectiveRuntimeState& st = objectiveStates_[i];
                if (spec.role == ObjectiveRole::Prohibited ||
                    st.status != ObjectiveStatus::InProgress ||
                    !spec.failOnWrongOutcome) {
                    continue;
                }
                if (!matchesTargetFilter(spec.filter, target, config_.normalizeSpeciesAliases)) {
                    continue;
                }
                if (!matchesOutcomeRequirement(spec.outcomeReq, outcome)) {
                    st.status = ObjectiveStatus::Failed;
                    st.failureReason = ObjectiveFailureReason::WrongOutcome;
                    out.failedObjectiveIndices.push_back(i);
                    ++violationCount_;
                    if (spec.role == ObjectiveRole::Required) {
                        requiredWrongOutcome = true;
                    }
                }
            }
            if (requiredWrongOutcome) {
                status_ = MissionStatus::Failed;
                failureReason_ = MissionFailureReason::WrongOutcome;
                failureDetail_ = "matching target taken with wrong outcome";
                return;
            }
        }

        // 4. Unauthorized take limit check.
        if (config_.maxUnauthorizedTakes > 0u &&
            countNonObjectiveTakes() > config_.maxUnauthorizedTakes) {
            status_ = MissionStatus::Failed;
            failureReason_ = MissionFailureReason::UnauthorizedTargetLimit;
            failureDetail_ = "exceeded maximum unauthorized target takes";
            return;
        }

        // 5. Auto-complete when all Required objectives are met.
        if (config_.autoCompleteOnRequiredMet && allRequiredCompleted()) {
            markMissionSucceeded();
        }
    }

    FieldMissionConfig config_{};
    bool configValid_ = false;
    MissionStatus status_ = MissionStatus::Active;
    MissionFailureReason failureReason_ = MissionFailureReason::None;
    std::string failureDetail_;
    double elapsedSeconds_ = 0.0;
    std::size_t totalEventsSubmitted_ = 0u;
    std::size_t acceptedEvents_ = 0u;
    std::size_t duplicateEventsIgnored_ = 0u;
    std::size_t invalidEventsIgnored_ = 0u;
    std::size_t postCompletionEventsIgnored_ = 0u;
    std::size_t violationCount_ = 0u;
    std::vector<ObjectiveRuntimeState> objectiveStates_;
    std::map<detail::field_objectives::ActorDedupKey, std::size_t> actorIndexByKey_;
    std::vector<RecordedTargetTake> recordedTakes_;
};

// ---------------------------------------------------------------------------
// PrimalPrey.exe MapBehaviors::TrophyRoomMapBehavior (vt=0x005C2994)
//   - vtable[0] (0x0047998B..0x004799D0): time-of-day hour bounds [4, 20], fallback 6.
//   - vtable[1] (0x004799D3..0x00479A2E): loader screen "loader:load_trophy".
//   - vtable[2] (0x00479A8F..0x00479AE3): exit command "session end 1".
//   - vtable[3] (0x00479A31..0x00479A8C): prize dialog "gameinfo screens.scr:prizedialog".
//   - vtable[5] (0x0047CA80..0x0047CA93): returns false (0).
//   - vtable[6] (0x00479AFA..0x00479B34): copies [this+4] -> [out+4] if >= 1; clears [out+0x70], [out+0x74].
//   - vtable[7] (0x00479B37..0x00479C44): reads config key "last_hunter".
//   - vtable[8] (0x00479C47..0x00479D10): spawns trophy with float arg 10.0f (0x41200000).
// ---------------------------------------------------------------------------
inline constexpr std::int32_t kTrophyRoomMinHour = 4;
inline constexpr std::int32_t kTrophyRoomMaxHour = 20;     // 0x14 @ 0x004799AE
inline constexpr std::int32_t kTrophyRoomDefaultHour = 6;  // @ 0x004799B9
inline constexpr const char* kTrophyRoomLoaderScreen = "loader:load_trophy";
inline constexpr const char* kTrophyRoomSessionEndCommand = "session end 1";
inline constexpr const char* kTrophyRoomPrizeDialogCommand = "gameinfo screens.scr:prizedialog";
inline constexpr const char* kTrophyRoomLastHunterKey = "last_hunter";
inline constexpr float kTrophyRoomSpawnRadius = 10.0f;     // 0x41200000 @ 0x00479C94

inline constexpr std::int32_t normalizeTrophyRoomHour(std::int32_t hour) noexcept {
    if (hour < kTrophyRoomMinHour || hour > kTrophyRoomMaxHour) {
        return kTrophyRoomDefaultHour;
    }
    return hour;
}

inline constexpr bool trophyRoomAllowsDefaultFlag() noexcept {
    return false;
}

inline void applyTrophyRoomInitParams(std::int32_t behaviorField4,
                                      std::int32_t& outField4,
                                      std::int32_t& outField70,
                                      std::int32_t& outField74) noexcept {
    if (behaviorField4 >= 1) {
        outField4 = behaviorField4;
    }
    outField70 = 0;
    outField74 = 0;
}

// ---------------------------------------------------------------------------
// PrimalPrey.exe SClaimPortal::vtable[24] (0x00425727..0x0042585E, vt=0x005C15A8)
//   Two-phase claim portal tick:
//   - If the portal animation is still playing (0x518750 != 0): Wait.
//   - Else if phase ([this+0x1b0]) == 0: trigger portal anim
//       (rate = 1.0f / 0x3f800000, flags = 0x10, loop = 1) and set phase = 1.
//   - Else (phase != 0): claim & remove the linked target actor ([this+0x1ac])
//       and its attached child actors.
// ---------------------------------------------------------------------------
inline constexpr float kClaimPortalAnimRate = 1.0f;          // 0x3f800000 @ 0x0042576E
inline constexpr std::uint32_t kClaimPortalAnimFlags = 0x10u; // @ 0x0042576C

enum class ClaimPortalAction : std::uint8_t {
    Wait = 0,
    StartAnim = 1,
    ClaimAndRemoveTarget = 2,
};

inline constexpr ClaimPortalAction stepClaimPortal(bool animPlaying,
                                                   std::int32_t& phase1B0) noexcept {
    if (animPlaying) {
        return ClaimPortalAction::Wait;
    }
    if (phase1B0 == 0) {
        phase1B0 = 1;
        return ClaimPortalAction::StartAnim;
    }
    return ClaimPortalAction::ClaimAndRemoveTarget;
}

} // namespace pp
