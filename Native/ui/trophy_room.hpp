#pragma once

#include "ui/career_flow.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pp::ui {

// Trophy Room display & sign metadata modeled after Primal Prey 1.0.0.1.
// String/RTTI citations from _local_disasm/strings_gameplay.txt:
//   0x005F5564  "session init trophy_gallery 1"
//   0x005FC524  "STrophyRoom::STrophyRoom"
//   0x005FC67C  "ssm:trophy_sign_"
//   0x005FC690  "TrophyActors"
//   0x005F2758  "Trophy-"
//   0x005F5B50  "FAILED TO ADD TROPHY MODEL (%s)"
//   0x005F5B74  "Added trophy %s"
//   0x005F5B88  "FAILED TO ADD TROPHY SIGN (%s)"
//   0x005F5BA8  "Added trophy sign for %s"
//   0x005F65A8  ".?AVSTrophyRoomSign@@"
//   0x005F6570  ".?AVTrophyRoomMapBehavior@MapBehaviors@@"
//   0x005FC5C0  ".?AVTrophyMaker@Trophy@@"
//   0x005FC708  ".?AVTrophyFinder@?%C:\Projects\DinoHunter\STrophyRoomSign.cpp639816481@@"
//   0x005FAFB4  "layout s gameinfo screens.scr:trophyroominfo"

inline std::string toLowerKey(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

// Authentic Trophy Room sign texture key from _local_disasm/strings_gameplay.txt:
//   0x005FC67C  "ssm:trophy_sign_"
inline std::string trophySignAssetKey(std::string_view species) {
    const std::string_view trimmed = trimAscii(species);
    return "ssm:trophy_sign_" +
           (!trimmed.empty() ? toLowerKey(trimmed) : std::string("unknown"));
}

struct TrophyRoomSign {
    std::size_t slotIndex = 0;
    std::string signAssetKey; // "ssm:trophy_sign_<species_lower>" (VA 0x005FC67C)
    std::string actorName;    // "Trophy-<species>-<slot>" (VA 0x005F2758)
    TrophyRecord trophy;
    std::string weightLabel;
    std::string sexLabel;
    std::string missionLabel;
    bool isPersonalBestForSpecies = false;
};

enum class TrophySortOrder : std::uint8_t {
    SlotIndex = 0u,
    WeightDescending,
    SpeciesAscending,
};

inline std::string_view sortOrderName(TrophySortOrder order) noexcept {
    switch (order) {
        case TrophySortOrder::SlotIndex: return "Slot";
        case TrophySortOrder::WeightDescending: return "Weight";
        case TrophySortOrder::SpeciesAscending: return "Species";
    }
    return "Slot";
}

inline TrophySortOrder nextSortOrder(TrophySortOrder order) noexcept {
    switch (order) {
        case TrophySortOrder::SlotIndex: return TrophySortOrder::WeightDescending;
        case TrophySortOrder::WeightDescending: return TrophySortOrder::SpeciesAscending;
        case TrophySortOrder::SpeciesAscending: return TrophySortOrder::SlotIndex;
    }
    return TrophySortOrder::SlotIndex;
}

// Aggregate weight statistics for a Trophy Room gallery or filtered slice.
struct TrophyWeightStats {
    std::size_t count = 0;
    std::int64_t totalWeight = 0;
    double averageWeight = 0.0;
    std::int32_t minWeight = 0;
    std::int32_t maxWeight = 0;

    bool empty() const noexcept { return count == 0u; }
};

inline std::string formatAverageWeightLabel(double averageWeight) {
    if (!std::isfinite(averageWeight) || averageWeight <= 0.0) {
        return "0.0 lbs";
    }
    const double scaled = averageWeight * 10.0;
    if (!std::isfinite(scaled) || scaled >= 9.0e18) {
        return "0.0 lbs";
    }
    const auto tenths = static_cast<std::int64_t>(std::llround(scaled));
    const std::int64_t whole = tenths / 10;
    const std::int64_t frac = std::abs(tenths % 10);
    return std::to_string(whole) + "." + std::to_string(frac) + " lbs";
}

// Per-bucket (species, zone, mission, or sex) aggregate summary for a Trophy Room gallery.
struct TrophyBucketSummary {
    std::string key;
    std::string label;
    std::string signAssetKey;
    TrophyWeightStats stats;
    const TrophyRoomSign* heaviest = nullptr;
    const TrophyRoomSign* lightest = nullptr;
};

// Owning, value-typed snapshot of a TrophyBucketSummary (safe to return beyond
// the lifetime of the TrophyRoomGallery that produced it).
struct TrophyBucketSnapshot {
    std::string key;
    std::string label;
    std::string signAssetKey;
    TrophyWeightStats stats;
    std::optional<TrophyRoomSign> heaviest;
    std::optional<TrophyRoomSign> lightest;
};

enum class TrophyBucketSortOrder : std::uint8_t {
    LabelAscending = 0u,
    CountDescending,
    TotalWeightDescending,
    AverageWeightDescending,
    MaxWeightDescending,
};

inline std::string_view bucketSortOrderName(TrophyBucketSortOrder order) noexcept {
    switch (order) {
        case TrophyBucketSortOrder::LabelAscending: return "Label";
        case TrophyBucketSortOrder::CountDescending: return "Count";
        case TrophyBucketSortOrder::TotalWeightDescending: return "TotalWeight";
        case TrophyBucketSortOrder::AverageWeightDescending: return "AverageWeight";
        case TrophyBucketSortOrder::MaxWeightDescending: return "MaxWeight";
    }
    return "Label";
}

inline TrophyBucketSortOrder nextBucketSortOrder(TrophyBucketSortOrder order) noexcept {
    switch (order) {
        case TrophyBucketSortOrder::LabelAscending: return TrophyBucketSortOrder::CountDescending;
        case TrophyBucketSortOrder::CountDescending: return TrophyBucketSortOrder::TotalWeightDescending;
        case TrophyBucketSortOrder::TotalWeightDescending: return TrophyBucketSortOrder::AverageWeightDescending;
        case TrophyBucketSortOrder::AverageWeightDescending: return TrophyBucketSortOrder::MaxWeightDescending;
        case TrophyBucketSortOrder::MaxWeightDescending: return TrophyBucketSortOrder::LabelAscending;
    }
    return TrophyBucketSortOrder::LabelAscending;
}

// Renderer-agnostic display card for "layout s gameinfo screens.scr:trophyroominfo" (VA 0x005FAFB4).
struct TrophyRoomInfoCard {
    std::size_t slotIndex = 0;
    std::string actorName;
    std::string signAssetKey;
    std::string title;
    std::string species;
    std::string sexLabel;
    std::string weightLabel;
    std::string missionLabel;
    std::string mapName;
    bool isPersonalBest = false;
    std::vector<std::string> detailLines;

    std::string formatText() const {
        std::string out = title + "\n";
        for (const auto& line : detailLines) {
            out += line + "\n";
        }
        return out;
    }
};

class TrophyRoomGallery {
public:
    static TrophyRoomGallery build(const std::vector<TrophyRecord>& trophies) {
        TrophyRoomGallery gallery;
        gallery.signs_.reserve(trophies.size());

        std::map<std::string, std::int32_t> maxWeight;
        for (const auto& t : trophies) {
            const std::string key = speciesKeyOrUnknown(t.species);
            auto it = maxWeight.find(key);
            if (it == maxWeight.end() || t.weight > it->second) {
                maxWeight[key] = t.weight;
            }
        }

        std::map<std::string, bool> bestClaimed;
        for (std::size_t i = 0; i < trophies.size(); ++i) {
            const auto& t = trophies[i];
            const std::string key = speciesKeyOrUnknown(t.species);
            const std::string_view trimmedSpecies = trimAscii(t.species);
            const std::string displaySpecies =
                !trimmedSpecies.empty() ? std::string(trimmedSpecies) : std::string("Unknown");
            const std::string_view trimmedSex = trimAscii(t.sex);
            const std::string_view trimmedMission = trimAscii(t.missionName);
            const std::string_view trimmedMap = trimAscii(t.mapName);

            TrophyRoomSign sign;
            sign.slotIndex = i;
            sign.signAssetKey = trophySignAssetKey(t.species);
            sign.actorName = "Trophy-" + displaySpecies + "-" + std::to_string(i);
            sign.trophy = t;
            sign.weightLabel = std::to_string(t.weight) + " lbs";
            sign.sexLabel = trimmedSex.empty() ? "unknown" : std::string(trimmedSex);
            sign.missionLabel = !trimmedMission.empty()
                                    ? std::string(trimmedMission)
                                    : (!trimmedMap.empty() ? std::string(trimmedMap) : std::string{});

            if (t.weight == maxWeight[key] && !bestClaimed[key]) {
                sign.isPersonalBestForSpecies = true;
                bestClaimed[key] = true;
            }

            gallery.signs_.push_back(std::move(sign));
        }

        gallery.speciesCount_ = maxWeight.size();
        return gallery;
    }

    const std::vector<TrophyRoomSign>& signs() const noexcept { return signs_; }
    std::size_t totalCount() const noexcept { return signs_.size(); }
    std::size_t speciesCount() const noexcept { return speciesCount_; }

    const TrophyRoomSign* findBySlot(std::size_t slotIndex) const noexcept {
        if (slotIndex >= signs_.size()) return nullptr;
        return &signs_[slotIndex];
    }

    const TrophyRoomSign* findByActor(std::string_view actorName) const noexcept {
        const std::string_view trimmed = trimAscii(actorName);
        if (trimmed.empty()) return nullptr;
        for (const auto& s : signs_) {
            if (::pp::detail::hunt::iequalsAscii(s.actorName, trimmed)) {
                return &s;
            }
        }
        return nullptr;
    }

    std::optional<TrophyRoomInfoCard> buildInfoCard(std::size_t slotIndex) const {
        const TrophyRoomSign* sign = findBySlot(slotIndex);
        if (!sign) return std::nullopt;
        return makeInfoCard(*sign);
    }

    std::optional<TrophyRoomInfoCard> buildInfoCardByActor(std::string_view actorName) const {
        const TrophyRoomSign* sign = findByActor(actorName);
        if (!sign) return std::nullopt;
        return makeInfoCard(*sign);
    }

    std::string exportFilteredInfoText(TrophySortOrder order = TrophySortOrder::SlotIndex,
                                       std::string_view speciesFilter = {},
                                       std::string_view sexFilter = {},
                                       std::int32_t minWeight = 0) const {
        std::string out;
        for (const TrophyRoomSign* sign : filteredSigns(order, speciesFilter, sexFilter, minWeight)) {
            if (!out.empty()) out.push_back('\n');
            out += makeInfoCard(*sign).formatText();
        }
        return out;
    }

    std::string exportInfoText(TrophySortOrder order = TrophySortOrder::SlotIndex,
                               std::string_view speciesFilter = {}) const {
        return exportFilteredInfoText(order, speciesFilter);
    }

    std::int64_t totalWeight() const noexcept {
        std::int64_t total = 0;
        for (const auto& s : signs_) {
            total += static_cast<std::int64_t>(s.trophy.weight);
        }
        return total;
    }

    double averageWeight() const noexcept {
        if (signs_.empty()) return 0.0;
        return static_cast<double>(totalWeight()) / static_cast<double>(signs_.size());
    }

    TrophyWeightStats weightStats() const noexcept {
        TrophyWeightStats stats;
        for (const auto& s : signs_) {
            accumulateWeightStats(stats, s.trophy.weight);
        }
        finalizeWeightStats(stats);
        return stats;
    }

    TrophyWeightStats weightStatsForSpecies(std::string_view species) const noexcept {
        TrophyWeightStats stats;
        const std::string_view trimmed = trimAscii(species);
        if (trimmed.empty()) return stats;
        for (const auto& s : signs_) {
            if (matchesKeyOrUnknown(s.trophy.species, trimmed)) {
                accumulateWeightStats(stats, s.trophy.weight);
            }
        }
        finalizeWeightStats(stats);
        return stats;
    }

    TrophyWeightStats weightStatsForZone(std::string_view zone) const noexcept {
        TrophyWeightStats stats;
        const std::string_view trimmed = trimAscii(zone);
        if (trimmed.empty()) return stats;
        for (const auto& s : signs_) {
            if (matchesKeyOrUnknown(s.trophy.mapName, trimmed)) {
                accumulateWeightStats(stats, s.trophy.weight);
            }
        }
        finalizeWeightStats(stats);
        return stats;
    }

    TrophyWeightStats weightStatsForMission(std::string_view mission) const noexcept {
        TrophyWeightStats stats;
        const std::string_view trimmed = trimAscii(mission);
        if (trimmed.empty()) return stats;
        for (const auto& s : signs_) {
            if (matchesKeyOrUnknown(s.missionLabel, trimmed)) {
                accumulateWeightStats(stats, s.trophy.weight);
            }
        }
        finalizeWeightStats(stats);
        return stats;
    }

    TrophyWeightStats weightStatsForSex(std::string_view sex) const noexcept {
        TrophyWeightStats stats;
        const std::string_view trimmed = trimAscii(sex);
        if (trimmed.empty()) return stats;
        for (const auto& s : signs_) {
            if (matchesKeyOrUnknown(s.sexLabel, trimmed)) {
                accumulateWeightStats(stats, s.trophy.weight);
            }
        }
        finalizeWeightStats(stats);
        return stats;
    }

    std::vector<TrophyBucketSummary> speciesSummaries() const {
        return buildBucketSummaries([](const TrophyRoomSign& s) -> std::string_view {
            if (hasNonWhitespace(s.trophy.species)) return s.trophy.species;
            return "Unknown";
        });
    }

    std::vector<TrophyBucketSummary> zoneSummaries() const {
        return buildBucketSummaries([](const TrophyRoomSign& s) -> std::string_view {
            if (hasNonWhitespace(s.trophy.mapName)) return s.trophy.mapName;
            return "Unknown";
        });
    }

    std::vector<TrophyBucketSummary> missionSummaries() const {
        return buildBucketSummaries([](const TrophyRoomSign& s) -> std::string_view {
            if (hasNonWhitespace(s.missionLabel)) return s.missionLabel;
            return "Unknown";
        });
    }

    std::vector<TrophyBucketSummary> sexSummaries() const {
        return buildBucketSummaries([](const TrophyRoomSign& s) -> std::string_view {
            if (hasNonWhitespace(s.sexLabel)) return s.sexLabel;
            return "Unknown";
        });
    }

    std::vector<std::string> uniqueSpecies() const {
        return extractBucketLabels(speciesSummaries());
    }

    std::vector<std::string> uniqueZones() const {
        return extractBucketLabels(zoneSummaries());
    }

    std::vector<std::string> uniqueMissions() const {
        return extractBucketLabels(missionSummaries());
    }

    std::vector<std::string> uniqueSexes() const {
        return extractBucketLabels(sexSummaries());
    }

    static const TrophyBucketSummary* findBucketByKey(
        const std::vector<TrophyBucketSummary>& buckets,
        std::string_view query) noexcept {
        const std::string_view trimmed = trimAscii(query);
        if (trimmed.empty()) return nullptr;
        for (const auto& bucket : buckets) {
            if (::pp::detail::hunt::iequalsAscii(bucket.key, trimmed) ||
                ::pp::detail::hunt::iequalsAscii(bucket.label, trimmed)) {
                return &bucket;
            }
        }
        return nullptr;
    }

    static TrophyBucketSnapshot makeBucketSnapshot(const TrophyBucketSummary& bucket) {
        TrophyBucketSnapshot out;
        out.key = bucket.key;
        out.label = bucket.label;
        out.signAssetKey = bucket.signAssetKey;
        out.stats = bucket.stats;
        if (bucket.heaviest) {
            out.heaviest = *bucket.heaviest;
        }
        if (bucket.lightest) {
            out.lightest = *bucket.lightest;
        }
        return out;
    }

    static std::vector<TrophyBucketSnapshot> snapshotBuckets(
        const std::vector<TrophyBucketSummary>& buckets) {
        std::vector<TrophyBucketSnapshot> out;
        out.reserve(buckets.size());
        for (const auto& bucket : buckets) {
            out.push_back(makeBucketSnapshot(bucket));
        }
        return out;
    }

    static std::optional<TrophyBucketSnapshot> findBucketSnapshotByKey(
        const std::vector<TrophyBucketSummary>& buckets,
        std::string_view query) {
        const TrophyBucketSummary* found = findBucketByKey(buckets, query);
        if (!found) {
            return std::nullopt;
        }
        return makeBucketSnapshot(*found);
    }

    static std::string formatBucketLine(std::string_view label,
                                        const TrophyWeightStats& stats,
                                        const TrophyRoomSign* heaviest) {
        const std::string_view trimmedLabel = trimAscii(label);
        std::string out;
        out.reserve(96);
        out += std::string(trimmedLabel) + " | Count: " + std::to_string(stats.count) +
               " | Total: " + std::to_string(stats.totalWeight) +
               " lbs | Avg: " + formatAverageWeightLabel(stats.averageWeight) +
               " | Range: " + std::to_string(stats.minWeight) + "-" +
               std::to_string(stats.maxWeight) + " lbs";
        if (heaviest) {
            const std::string_view trimmedSpecies = trimAscii(heaviest->trophy.species);
            const std::string bestSpecies =
                !trimmedSpecies.empty()
                    ? std::string(trimmedSpecies)
                    : std::string("Unknown");
            out += " | Best: " + bestSpecies + " " + heaviest->weightLabel;
        }
        return out;
    }

    static std::string exportBucketSummaryText(
        const std::vector<TrophyBucketSummary>& buckets,
        std::string_view heading = {}) {
        std::string out;
        const std::string_view trimmedHeading = trimAscii(heading);
        if (!trimmedHeading.empty()) {
            out += std::string(trimmedHeading) + "\n";
        }
        if (buckets.empty()) {
            out += "None\n";
            return out;
        }
        for (const auto& b : buckets) {
            out += formatBucketLine(b.label, b.stats, b.heaviest) + "\n";
        }
        return out;
    }

    static std::string exportBucketSnapshotText(
        const std::vector<TrophyBucketSnapshot>& buckets,
        std::string_view heading = {}) {
        std::string out;
        const std::string_view trimmedHeading = trimAscii(heading);
        if (!trimmedHeading.empty()) {
            out += std::string(trimmedHeading) + "\n";
        }
        if (buckets.empty()) {
            out += "None\n";
            return out;
        }
        for (const auto& b : buckets) {
            const TrophyRoomSign* heaviest = b.heaviest.has_value() ? &(*b.heaviest) : nullptr;
            out += formatBucketLine(b.label, b.stats, heaviest) + "\n";
        }
        return out;
    }

    static void sortBucketSnapshots(std::vector<TrophyBucketSnapshot>& buckets,
                                    TrophyBucketSortOrder order) {
        std::sort(buckets.begin(), buckets.end(),
                  [order](const TrophyBucketSnapshot& a, const TrophyBucketSnapshot& b) {
                      switch (order) {
                          case TrophyBucketSortOrder::LabelAscending:
                              if (a.key != b.key) return a.key < b.key;
                              return a.label < b.label;
                          case TrophyBucketSortOrder::CountDescending:
                              if (a.stats.count != b.stats.count) {
                                  return a.stats.count > b.stats.count;
                              }
                              return a.key < b.key;
                          case TrophyBucketSortOrder::TotalWeightDescending:
                              if (a.stats.totalWeight != b.stats.totalWeight) {
                                  return a.stats.totalWeight > b.stats.totalWeight;
                              }
                              return a.key < b.key;
                          case TrophyBucketSortOrder::AverageWeightDescending:
                              if (a.stats.averageWeight != b.stats.averageWeight) {
                                  return a.stats.averageWeight > b.stats.averageWeight;
                              }
                              return a.key < b.key;
                          case TrophyBucketSortOrder::MaxWeightDescending:
                              if (a.stats.maxWeight != b.stats.maxWeight) {
                                  return a.stats.maxWeight > b.stats.maxWeight;
                              }
                              return a.key < b.key;
                      }
                      return a.key < b.key;
                  });
    }

    static std::optional<TrophyBucketSnapshot> topBucketSnapshot(
        const std::vector<TrophyBucketSummary>& buckets,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) {
        if (buckets.empty()) {
            return std::nullopt;
        }
        std::vector<TrophyBucketSnapshot> ranked = snapshotBuckets(buckets);
        sortBucketSnapshots(ranked, order);
        return std::move(ranked.front());
    }

    static std::vector<TrophyBucketSnapshot> takeTopBucketSnapshots(
        const std::vector<TrophyBucketSummary>& buckets,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) {
        if (buckets.empty() || maxCount == 0u) {
            return {};
        }
        std::vector<TrophyBucketSnapshot> ranked = snapshotBuckets(buckets);
        sortBucketSnapshots(ranked, order);
        if (maxCount < ranked.size()) {
            ranked.resize(maxCount);
        }
        return ranked;
    }

    static std::string exportRankedBucketSummaryText(
        const std::vector<TrophyBucketSummary>& buckets,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) {
        std::vector<TrophyBucketSnapshot> ranked = snapshotBuckets(buckets);
        sortBucketSnapshots(ranked, order);
        return exportBucketSnapshotText(ranked, heading);
    }

    static std::string exportTopBucketSummaryText(
        const std::vector<TrophyBucketSummary>& buckets,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) {
        return exportBucketSnapshotText(
            takeTopBucketSnapshots(buckets, maxCount, order), heading);
    }

    std::vector<const TrophyRoomSign*> signsForZone(
        std::string_view zone,
        TrophySortOrder order = TrophySortOrder::SlotIndex) const {
        std::vector<const TrophyRoomSign*> out;
        const std::string_view trimmed = trimAscii(zone);
        if (trimmed.empty()) return out;
        for (const auto& s : signs_) {
            if (matchesKeyOrUnknown(s.trophy.mapName, trimmed)) {
                out.push_back(&s);
            }
        }
        sortSignPointers(out, order);
        return out;
    }

    std::vector<const TrophyRoomSign*> signsForMission(
        std::string_view mission,
        TrophySortOrder order = TrophySortOrder::SlotIndex) const {
        std::vector<const TrophyRoomSign*> out;
        const std::string_view trimmed = trimAscii(mission);
        if (trimmed.empty()) return out;
        for (const auto& s : signs_) {
            if (matchesKeyOrUnknown(s.missionLabel, trimmed)) {
                out.push_back(&s);
            }
        }
        sortSignPointers(out, order);
        return out;
    }

    std::vector<const TrophyRoomSign*> signsForSpecies(std::string_view species) const {
        std::vector<const TrophyRoomSign*> out;
        const std::string_view trimmed = trimAscii(species);
        if (trimmed.empty()) return out;
        for (const auto& s : signs_) {
            if (matchesKeyOrUnknown(s.trophy.species, trimmed)) {
                out.push_back(&s);
            }
        }
        return out;
    }

    const TrophyRoomSign* heaviest() const noexcept {
        const TrophyRoomSign* best = nullptr;
        for (const auto& s : signs_) {
            if (!best || s.trophy.weight > best->trophy.weight) {
                best = &s;
            }
        }
        return best;
    }

    const TrophyRoomSign* lightest() const noexcept {
        const TrophyRoomSign* best = nullptr;
        for (const auto& s : signs_) {
            if (!best || s.trophy.weight < best->trophy.weight) {
                best = &s;
            }
        }
        return best;
    }

    const TrophyRoomSign* heaviestForSpecies(std::string_view species) const noexcept {
        const std::string_view trimmed = trimAscii(species);
        if (trimmed.empty()) return nullptr;
        const TrophyRoomSign* best = nullptr;
        for (const auto& s : signs_) {
            if (matchesKeyOrUnknown(s.trophy.species, trimmed)) {
                if (!best || s.trophy.weight > best->trophy.weight) {
                    best = &s;
                }
            }
        }
        return best;
    }

    const TrophyRoomSign* lightestForSpecies(std::string_view species) const noexcept {
        const std::string_view trimmed = trimAscii(species);
        if (trimmed.empty()) return nullptr;
        const TrophyRoomSign* best = nullptr;
        for (const auto& s : signs_) {
            if (matchesKeyOrUnknown(s.trophy.species, trimmed)) {
                if (!best || s.trophy.weight < best->trophy.weight) {
                    best = &s;
                }
            }
        }
        return best;
    }

    std::vector<const TrophyRoomSign*> sortedSigns(TrophySortOrder order) const {
        std::vector<const TrophyRoomSign*> out;
        out.reserve(signs_.size());
        for (const auto& s : signs_) {
            out.push_back(&s);
        }
        sortSignPointers(out, order);
        return out;
    }

    std::vector<const TrophyRoomSign*> filteredSigns(TrophySortOrder order,
                                                     std::string_view species = {},
                                                     std::string_view sex = {},
                                                     std::int32_t minWeight = 0) const {
        std::vector<const TrophyRoomSign*> out = filter(species, sex, minWeight);
        sortSignPointers(out, order);
        return out;
    }

    std::vector<const TrophyRoomSign*> personalBests() const {
        std::vector<const TrophyRoomSign*> out;
        for (const auto& s : signs_) {
            if (s.isPersonalBestForSpecies) {
                out.push_back(&s);
            }
        }
        return out;
    }

    std::vector<const TrophyRoomSign*> filter(std::string_view species = {},
                                              std::string_view sex = {},
                                              std::int32_t minWeight = 0) const {
        const std::string_view trimmedSpecies = trimAscii(species);
        const std::string_view trimmedSex = trimAscii(sex);
        std::vector<const TrophyRoomSign*> out;
        for (const auto& s : signs_) {
            if (!trimmedSpecies.empty() && !matchesKeyOrUnknown(s.trophy.species, trimmedSpecies)) continue;
            if (!trimmedSex.empty() && !matchesKeyOrUnknown(s.sexLabel, trimmedSex)) continue;
            if (s.trophy.weight < minWeight) continue;
            out.push_back(&s);
        }
        return out;
    }

private:
    static std::string speciesKeyOrUnknown(std::string_view species) {
        const std::string_view trimmed = trimAscii(species);
        return !trimmed.empty() ? toLowerKey(trimmed) : std::string("unknown");
    }

    static bool matchesKeyOrUnknown(std::string_view candidate, std::string_view query) noexcept {
        const std::string_view trimmed = trimAscii(candidate);
        const std::string_view effective = !trimmed.empty() ? trimmed : "unknown";
        return ::pp::detail::hunt::iequalsAscii(effective, query);
    }

    static void accumulateWeightStats(TrophyWeightStats& stats, std::int32_t weight) noexcept {
        if (stats.count == 0u) {
            stats.minWeight = weight;
            stats.maxWeight = weight;
        } else {
            if (weight < stats.minWeight) stats.minWeight = weight;
            if (weight > stats.maxWeight) stats.maxWeight = weight;
        }
        stats.totalWeight += static_cast<std::int64_t>(weight);
        ++stats.count;
    }

    static void finalizeWeightStats(TrophyWeightStats& stats) noexcept {
        if (stats.count > 0u) {
            stats.averageWeight =
                static_cast<double>(stats.totalWeight) / static_cast<double>(stats.count);
        }
    }

    template <typename LabelFn>
    std::vector<TrophyBucketSummary> buildBucketSummaries(LabelFn&& labelFn) const {
        std::map<std::string, TrophyBucketSummary> buckets;
        for (const auto& sign : signs_) {
            const std::string_view rawDisplay = trimAscii(labelFn(sign));
            const std::string_view display = !rawDisplay.empty() ? rawDisplay : std::string_view("Unknown");
            const std::string key = toLowerKey(display);
            auto& bucket = buckets[key];
            if (bucket.key.empty()) {
                bucket.key = key;
                bucket.label = std::string(display);
            }
            accumulateWeightStats(bucket.stats, sign.trophy.weight);
            if (!bucket.heaviest || sign.trophy.weight > bucket.heaviest->trophy.weight) {
                bucket.heaviest = &sign;
                bucket.signAssetKey = trophySignAssetKey(sign.trophy.species);
            }
            if (!bucket.lightest || sign.trophy.weight < bucket.lightest->trophy.weight) {
                bucket.lightest = &sign;
            }
        }
        std::vector<TrophyBucketSummary> out;
        out.reserve(buckets.size());
        for (auto& [key, bucket] : buckets) {
            (void)key;
            finalizeWeightStats(bucket.stats);
            out.push_back(std::move(bucket));
        }
        return out;
    }

    static std::vector<std::string> extractBucketLabels(
        const std::vector<TrophyBucketSummary>& buckets) {
        std::vector<std::string> out;
        out.reserve(buckets.size());
        for (const auto& bucket : buckets) {
            out.push_back(bucket.label);
        }
        return out;
    }

    static void sortSignPointers(std::vector<const TrophyRoomSign*>& out, TrophySortOrder order) {
        if (order == TrophySortOrder::WeightDescending) {
            std::sort(out.begin(), out.end(), [](const TrophyRoomSign* a, const TrophyRoomSign* b) {
                if (a->trophy.weight != b->trophy.weight) {
                    return a->trophy.weight > b->trophy.weight;
                }
                return a->slotIndex < b->slotIndex;
            });
        } else if (order == TrophySortOrder::SpeciesAscending) {
            std::sort(out.begin(), out.end(), [](const TrophyRoomSign* a, const TrophyRoomSign* b) {
                const std::string ka = speciesKeyOrUnknown(a->trophy.species);
                const std::string kb = speciesKeyOrUnknown(b->trophy.species);
                if (ka != kb) return ka < kb;
                if (a->trophy.weight != b->trophy.weight) return a->trophy.weight > b->trophy.weight;
                return a->slotIndex < b->slotIndex;
            });
        }
    }

    static TrophyRoomInfoCard makeInfoCard(const TrophyRoomSign& sign) {
        TrophyRoomInfoCard card;
        card.slotIndex = sign.slotIndex;
        card.actorName = sign.actorName;
        card.signAssetKey = sign.signAssetKey;
        const std::string_view trimmedSpecies = trimAscii(sign.trophy.species);
        const std::string displaySpecies =
            !trimmedSpecies.empty() ? std::string(trimmedSpecies) : std::string("Unknown");
        const std::string_view trimmedMission = trimAscii(sign.missionLabel);
        const std::string_view trimmedMap = trimAscii(sign.trophy.mapName);
        card.species = displaySpecies;
        card.sexLabel = sign.sexLabel;
        card.weightLabel = sign.weightLabel;
        card.missionLabel = std::string(trimmedMission);
        card.mapName = std::string(trimmedMap);
        card.isPersonalBest = sign.isPersonalBestForSpecies;
        card.title = displaySpecies +
                     (sign.isPersonalBestForSpecies ? " (Personal Best)" : "");
        card.detailLines.push_back("Actor: " + sign.actorName);
        card.detailLines.push_back("Sign: " + sign.signAssetKey);
        card.detailLines.push_back("Weight: " + sign.weightLabel);
        card.detailLines.push_back("Sex: " + sign.sexLabel);
        if (!trimmedMission.empty()) {
            card.detailLines.push_back("Mission: " + std::string(trimmedMission));
        }
        if (!trimmedMap.empty()) {
            card.detailLines.push_back("Zone: " + std::string(trimmedMap));
        }
        return card;
    }

    std::vector<TrophyRoomSign> signs_;
    std::size_t speciesCount_ = 0;
};

} // namespace pp::ui
