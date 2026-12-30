#pragma once

#include "profile/sandbox_io.hpp"
#include "ui/career_flow.hpp"
#include "ui/screen_models.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp::profile {

namespace detail {

inline std::string toLowerKeyAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        out.push_back((u >= 'A' && u <= 'Z') ? static_cast<char>(u + ('a' - 'A')) : c);
    }
    return out;
}

inline std::set<std::string>::const_iterator findSetCaseInsensitive(
    const std::set<std::string>& items,
    std::string_view target) {
    const std::string_view trimmed = ui::trimAscii(target);
    if (trimmed.empty()) {
        return items.end();
    }
    const std::string targetKey = toLowerKeyAscii(trimmed);
    for (auto it = items.begin(); it != items.end(); ++it) {
        if (toLowerKeyAscii(ui::trimAscii(*it)) == targetKey) {
            return it;
        }
    }
    return items.end();
}

inline std::string joinCsv(const std::set<std::string>& items) {
    std::string out;
    std::set<std::string> seenLower;
    bool first = true;
    for (const auto& item : items) {
        const std::string_view trimmed = ui::trimAscii(item);
        if (trimmed.empty()) {
            continue;
        }
        if (!seenLower.insert(toLowerKeyAscii(trimmed)).second) {
            continue;
        }
        if (!first) {
            out.push_back(',');
        }
        first = false;
        out.append(trimmed);
    }
    return out;
}

inline std::string joinOrderedCsv(const std::vector<std::string>& items) {
    std::string out;
    std::set<std::string> seenLower;
    bool first = true;
    for (const auto& item : items) {
        const std::string_view trimmed = ui::trimAscii(item);
        if (trimmed.empty()) {
            continue;
        }
        if (!seenLower.insert(toLowerKeyAscii(trimmed)).second) {
            continue;
        }
        if (!first) {
            out.push_back(',');
        }
        first = false;
        out.append(trimmed);
    }
    return out;
}

inline std::vector<std::string> splitOrderedCsv(std::string_view csv) {
    std::vector<std::string> out;
    std::set<std::string> seenLower;
    std::size_t start = 0;
    while (start <= csv.size()) {
        const std::size_t comma = csv.find(',', start);
        const std::size_t end = (comma == std::string_view::npos) ? csv.size() : comma;
        const std::string_view tok = ui::trimAscii(csv.substr(start, end - start));
        if (!tok.empty()) {
            if (seenLower.insert(toLowerKeyAscii(tok)).second) {
                out.emplace_back(tok);
            }
        }
        if (comma == std::string_view::npos) break;
        start = comma + 1;
    }
    return out;
}

inline std::set<std::string> splitCsv(std::string_view csv) {
    std::set<std::string> out;
    std::set<std::string> seenLower;
    std::size_t start = 0;
    while (start <= csv.size()) {
        const std::size_t comma = csv.find(',', start);
        const std::size_t end = (comma == std::string_view::npos) ? csv.size() : comma;
        const std::string_view tok = ui::trimAscii(csv.substr(start, end - start));
        if (!tok.empty()) {
            if (seenLower.insert(toLowerKeyAscii(tok)).second) {
                out.emplace(tok);
            }
        }
        if (comma == std::string_view::npos) break;
        start = comma + 1;
    }
    return out;
}

inline std::string sanitizePipeField(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '|' || c == '"' || c == '\r' || c == '\n' || c == '\0') {
            out.push_back('_');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

inline std::vector<std::string> splitPipe(std::string_view s) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t bar = s.find('|', start);
        if (bar == std::string_view::npos) {
            parts.emplace_back(s.substr(start));
            break;
        }
        parts.emplace_back(s.substr(start, bar - start));
        start = bar + 1;
    }
    return parts;
}

inline std::string serializeTrophyEntry(const ui::TrophyRecord& t) {
    const std::string_view sex = ui::trimAscii(t.sex);
    return sanitizePipeField(ui::trimAscii(t.species)) + "|" +
           sanitizePipeField(!sex.empty() ? sex : std::string_view("unknown")) + "|" +
           std::to_string(t.weight) + "|" +
           sanitizePipeField(ui::trimAscii(t.mapName)) + "|" +
           sanitizePipeField(ui::trimAscii(t.missionName));
}

inline std::optional<ui::TrophyRecord> parseTrophyEntry(std::string_view s) {
    const auto parts = splitPipe(s);
    if (parts.size() != 5u) {
        return std::nullopt;
    }
    ui::TrophyRecord t;
    t.species = std::string(ui::trimAscii(parts[0]));
    const std::string_view sex = ui::trimAscii(parts[1]);
    t.sex = !sex.empty() ? std::string(sex) : "unknown";
    if (auto w = ui::parseInt32(parts[2])) {
        t.weight = *w;
    }
    t.mapName = std::string(ui::trimAscii(parts[3]));
    t.missionName = std::string(ui::trimAscii(parts[4]));
    if (t.species.empty()) {
        return std::nullopt;
    }
    return t;
}

inline std::int32_t clampToInt32(std::int64_t v) noexcept {
    if (v > std::numeric_limits<std::int32_t>::max()) {
        return std::numeric_limits<std::int32_t>::max();
    }
    if (v < std::numeric_limits<std::int32_t>::min()) {
        return std::numeric_limits<std::int32_t>::min();
    }
    return static_cast<std::int32_t>(v);
}

inline std::string singleTokenOrDefault(std::string_view s, std::string_view fallback) {
    const std::string_view trimmed = ui::trimAscii(s);
    if (trimmed.empty()) {
        return std::string(fallback);
    }
    std::string out;
    out.reserve(trimmed.size());
    for (char c : trimmed) {
        if (ui::isSpaceAscii(static_cast<unsigned char>(c)) || c == '\0') {
            out.push_back('_');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace detail

// Convert the primary trophy record into the observed 6-line trophies.txt format.
// PLACEHOLDER: pending PrimalPrey.exe parity for exact header[0..2], rowPrefix,
// rowValues[0..8], and multi-trophy packing in trophies.txt.
inline TrophyObserved toObservedTrophy(const ui::TrophyRecord& record, std::int32_t totalTrophies = 1) {
    TrophyObserved obs;
    obs.header = {totalTrophies, 0, 0};
    obs.rowPrefix = 1;
    obs.firstWord = detail::singleTokenOrDefault(record.species, "Unknown");
    obs.secondWord = detail::singleTokenOrDefault(record.sex, "unknown");
    obs.rowValues = {record.weight, 0, 0, 0, 0, 0, 0, 0, 0};
    obs.subsequentLines = {"0", "", "0", ""};
    return obs;
}

struct PreparedEpisodeWrite {
    std::string basename;
    std::string text;
};

// Validate and serialize an episode marker (ep<base><sub>.dat) in memory without writing to disk.
inline PreparedEpisodeWrite prepareEpisodeProgress(const ui::HunterProfileState& state,
                                                   std::string_view token = "ABCDE") {
    SandboxRoot::validateComponent(state.name);
    EpisodeMarker marker;
    marker.firstDigit = state.unlockedEpisode.baseEpisode;
    marker.secondDigit = state.unlockedEpisode.subEpisode;
    marker.token = std::string(token);
    PreparedEpisodeWrite out;
    out.basename = episodeBasename(marker.firstDigit, marker.secondDigit);
    out.text = serializeEpisodeMarker(marker);
    return out;
}

namespace detail {

inline void requireWriteTargetNotDirectory(const std::filesystem::path& target) {
    std::error_code dirEc;
    const bool isDir = std::filesystem::is_directory(target, dirEc);
    require(dirEc || !isDir, "sandbox write target must not be a directory");
}

inline void saveProfileStateImpl(const SandboxProfileStore& store,
                                 const ui::HunterProfileState& state,
                                 bool updateLastHunter,
                                 std::optional<std::string_view> episodeToken) {
    SandboxRoot::validateComponent(state.name);

    SaveScript prefs = store.loadDinoPrefs(state.name).value_or(SaveScript{});
    // PLACEHOLDER: pending PrimalPrey.exe parity for exact DinoPrefs.txt key names
    // for career credits/inventory/trophy serialization.
    upsertSetRecord(prefs, "hunter_name", state.name, true);
    upsertSetInt(prefs, "credits", detail::clampToInt32(state.credits), false);
    upsertSetInt(prefs, "total_earned", detail::clampToInt32(state.totalEarned), false);
    upsertSetInt(prefs, "unlocked_base_ep", state.unlockedEpisode.baseEpisode, false);
    upsertSetInt(prefs, "unlocked_sub_ep", state.unlockedEpisode.subEpisode, false);
    upsertSetRecord(prefs, "equipped_weapon", ui::trimAscii(state.equippedWeaponId), true);
    upsertSetRecord(prefs, "equipped_weapons", detail::joinOrderedCsv(state.equippedWeaponIds), true);
    upsertSetRecord(prefs, "owned_weapons", detail::joinCsv(state.ownedWeapons), true);
    upsertSetRecord(prefs, "owned_equipment", detail::joinCsv(state.ownedEquipment), true);
    upsertSetRecord(prefs, "equipped_equipment", detail::joinCsv(state.equippedEquipmentIds), true);
    upsertSetRecord(prefs, "completed_missions", detail::joinCsv(state.completedMissions), true);
    {
        std::string recCsv;
        bool firstRec = true;
        for (const auto& kv : state.missionRecords) {
            const std::string_view key = ui::trimAscii(kv.first);
            if (key.empty()) continue;
            if (!firstRec) recCsv.push_back(',');
            firstRec = false;
            recCsv += detail::sanitizePipeField(key) + "|" +
                      std::to_string(std::max<std::int32_t>(0, kv.second.bestWeight)) + "|" +
                      std::to_string(std::max<std::int32_t>(0, kv.second.bestTimeSeconds));
        }
        upsertSetRecord(prefs, "mission_records", recCsv, true);
    }

    const std::int32_t trophyCount = detail::clampToInt32(static_cast<std::int64_t>(state.trophies.size()));
    upsertSetInt(prefs, "trophy_count", trophyCount, false);
    for (std::size_t i = 0; i < state.trophies.size(); ++i) {
        upsertSetRecord(prefs,
                        "trophy_" + std::to_string(i),
                        detail::serializeTrophyEntry(state.trophies[i]),
                        true);
    }
    // Remove stale trophy_<i> entries left over if the trophy list shrank.
    prefs.entries.erase(
        std::remove_if(prefs.entries.begin(), prefs.entries.end(),
                       [&](const ScriptEntry& e) {
                           if (e.kind != ScriptKind::set || e.args.size() != 2u) {
                               return false;
                           }
                           const std::string_view k = e.args[0].text;
                           if (k.size() <= 7u || k.substr(0, 7u) != "trophy_") {
                               return false;
                           }
                           const auto idx = ui::parseInt32(k.substr(7u));
                           return idx.has_value() && *idx >= trophyCount;
                       }),
        prefs.entries.end());

    // Pre-validate all serialized payloads and target paths before writing any file on disk.
    const std::string prefsText = serializeSaveScript(prefs);

    std::optional<std::string> trophyText;
    if (!state.trophies.empty()) {
        trophyText = serializeTrophyObserved(toObservedTrophy(state.trophies.front(), trophyCount));
    }

    std::optional<std::string> configText;
    if (updateLastHunter) {
        GameConfig cfg = store.loadConfig();
        cfg.setLastHunter(state.name);
        configText = serializeSaveScript(cfg.script);
    }

    std::optional<PreparedEpisodeWrite> episodeWrite;
    if (episodeToken.has_value()) {
        episodeWrite = prepareEpisodeProgress(state, *episodeToken);
    }

    const auto& root = store.root();
    const auto prefsPath = root.resolveNested({"profiles", state.name, kDinoPrefsFileName});
    requireWriteTargetNotDirectory(prefsPath);

    std::optional<std::filesystem::path> trophyPath;
    if (trophyText.has_value()) {
        trophyPath = root.resolveNested({"profiles", state.name, kTrophiesFileName});
        requireWriteTargetNotDirectory(*trophyPath);
    }

    std::optional<std::filesystem::path> configPath;
    if (configText.has_value()) {
        configPath = root.resolveChild(kConfigFileName);
        requireWriteTargetNotDirectory(*configPath);
    }

    std::optional<std::filesystem::path> episodePath;
    if (episodeWrite.has_value()) {
        episodePath = root.resolveNested({"profiles", state.name, episodeWrite->basename});
        requireWriteTargetNotDirectory(*episodePath);
    }

    store.createProfile(state.name);
    root.writeTextFileAtomic(prefsPath, prefsText);

    if (trophyPath.has_value()) {
        root.writeTextFileAtomic(*trophyPath, *trophyText);
    }

    if (configPath.has_value()) {
        root.writeTextFileAtomic(*configPath, *configText);
    }

    if (episodePath.has_value()) {
        root.writeTextFileAtomic(*episodePath, episodeWrite->text);
    }
}

inline ui::HunterProfileState decodeProfileState(std::string_view fallbackName,
                                               const SaveScript& prefs) {
    ui::HunterProfileState state;
    if (auto savedName = getLastSetValue(prefs, "hunter_name")) {
        const std::string_view trimmed = ui::trimAscii(*savedName);
        if (!trimmed.empty()) {
            state.name.assign(trimmed);
        } else {
            state.name = std::string(fallbackName);
        }
    } else {
        state.name = std::string(fallbackName);
    }
    if (auto credits = getLastSetInt(prefs, "credits")) {
        state.credits = *credits;
    }
    if (auto total = getLastSetInt(prefs, "total_earned")) {
        state.totalEarned = *total;
    }
    if (auto baseEp = getLastSetInt(prefs, "unlocked_base_ep")) {
        state.unlockedEpisode.baseEpisode = (*baseEp >= 1 && *baseEp <= 4) ? *baseEp : 1;
    }
    if (auto subEp = getLastSetInt(prefs, "unlocked_sub_ep")) {
        state.unlockedEpisode.subEpisode = (*subEp >= 1 && *subEp <= 3) ? *subEp : 1;
    }
    state.ownedWeapons = detail::splitCsv(getLastSetValue(prefs, "owned_weapons").value_or(""));
    state.ownedEquipment = detail::splitCsv(getLastSetValue(prefs, "owned_equipment").value_or(""));
    const std::set<std::string> rawEquippedEquipment =
        detail::splitCsv(getLastSetValue(prefs, "equipped_equipment").value_or(""));
    std::set<std::string> seenEquipmentLower;
    for (const auto& eq : rawEquippedEquipment) {
        const auto ownedIt = detail::findSetCaseInsensitive(state.ownedEquipment, eq);
        const std::string canonical = (ownedIt != state.ownedEquipment.end()) ? *ownedIt : eq;
        if (seenEquipmentLower.insert(detail::toLowerKeyAscii(canonical)).second) {
            state.equippedEquipmentIds.insert(canonical);
        }
    }
    state.completedMissions =
        detail::splitCsv(getLastSetValue(prefs, "completed_missions").value_or(""));
    for (const std::string& rawRec :
         detail::splitCsv(getLastSetValue(prefs, "mission_records").value_or(""))) {
        const auto parts = detail::splitPipe(rawRec);
        if (parts.size() == 3u) {
            const std::string key(ui::trimAscii(parts[0]));
            if (!key.empty()) {
                ui::MissionScoreRecord mr{};
                if (auto w = ui::parseInt32(parts[1])) mr.bestWeight = std::max<std::int32_t>(0, *w);
                if (auto t = ui::parseInt32(parts[2])) mr.bestTimeSeconds = std::max<std::int32_t>(0, *t);
                state.missionRecords[key] = mr;
            }
        }
    }

    if (auto eqW = getLastSetValue(prefs, "equipped_weapon")) {
        const std::string_view trimmed = ui::trimAscii(*eqW);
        if (!trimmed.empty()) {
            const auto ownedIt = detail::findSetCaseInsensitive(state.ownedWeapons, trimmed);
            state.equippedWeaponId =
                (ownedIt != state.ownedWeapons.end()) ? *ownedIt : std::string(trimmed);
        }
    }
    const std::vector<std::string> rawWeaponIds =
        detail::splitOrderedCsv(getLastSetValue(prefs, "equipped_weapons").value_or(""));
    std::set<std::string> seenWeaponLower;
    for (const auto& wid : rawWeaponIds) {
        const auto ownedIt = detail::findSetCaseInsensitive(state.ownedWeapons, wid);
        const std::string canonical = (ownedIt != state.ownedWeapons.end()) ? *ownedIt : wid;
        if (seenWeaponLower.insert(detail::toLowerKeyAscii(canonical)).second) {
            state.equippedWeaponIds.push_back(canonical);
        }
    }
    if (state.equippedWeaponIds.empty() && ui::hasNonWhitespace(state.equippedWeaponId)) {
        state.equippedWeaponIds.push_back(state.equippedWeaponId);
    } else if (!state.equippedWeaponIds.empty() && !ui::hasNonWhitespace(state.equippedWeaponId)) {
        state.equippedWeaponId = state.equippedWeaponIds.front();
    }

    const std::int32_t trophyCount = getLastSetInt(prefs, "trophy_count").value_or(0);
    if (trophyCount > 0) {
        // Bound reservation and iteration to the number of entries actually present in the file
        // so a corrupted huge trophy_count cannot cause excessive allocation or spinning.
        const std::size_t maxEntries = prefs.entries.size();
        const std::size_t boundedCount =
            std::min<std::size_t>(static_cast<std::size_t>(trophyCount), maxEntries);
        state.trophies.reserve(boundedCount);
        for (std::size_t i = 0; i < boundedCount; ++i) {
            if (auto raw = getLastSetValue(prefs, "trophy_" + std::to_string(i))) {
                if (auto parsed = detail::parseTrophyEntry(*raw)) {
                    state.trophies.push_back(std::move(*parsed));
                }
            }
        }
    }

    return state;
}

} // namespace detail

// Persist HunterProfileState strictly inside the SandboxProfileStore:
//   - profiles/<name>/DinoPrefs.txt: full lossless career state via `set` records.
//   - profiles/<name>/trophies.txt: observed 6-line record when at least one trophy exists.
//   - config.cfg: updates `last_hunter` (VA 0x005F4EA0) while preserving other cvars.
// Pre-loads and pre-validates all touched payloads and target paths in memory before
// creating the profile directory or writing any file, avoiding partial cross-file writes.
inline void saveProfileState(const SandboxProfileStore& store,
                             const ui::HunterProfileState& state,
                             bool updateLastHunter = true) {
    detail::saveProfileStateImpl(store, state, updateLastHunter, std::nullopt);
}

// Persist HunterProfileState and ep<base><sub>.dat together, pre-validating all touched
// payloads (DinoPrefs.txt, optional trophies.txt, optional config.cfg, ep*.dat) and target
// paths before creating the profile directory or writing any file on disk.
inline void saveProfileStateAndEpisodeProgress(const SandboxProfileStore& store,
                                               const ui::HunterProfileState& state,
                                               bool updateLastHunter = true,
                                               std::string_view token = "ABCDE") {
    detail::saveProfileStateImpl(store, state, updateLastHunter, token);
}

// Load HunterProfileState from profiles/<hunterName>/DinoPrefs.txt.
// Returns std::nullopt if DinoPrefs.txt does not exist.
inline std::optional<ui::HunterProfileState> loadProfileState(const SandboxProfileStore& store,
                                                              std::string_view hunterName) {
    SandboxRoot::validateComponent(hunterName);
    const auto prefs = store.loadDinoPrefs(hunterName);
    if (!prefs.has_value()) {
        return std::nullopt;
    }
    return detail::decodeProfileState(hunterName, *prefs);
}

// Load HunterProfileState from profile_backups/<snapshotName>/DinoPrefs.txt.
// Returns std::nullopt if the backup snapshot or its DinoPrefs.txt does not exist.
inline std::optional<ui::HunterProfileState> loadProfileBackupState(const SandboxProfileStore& store,
                                                                    std::string_view snapshotName) {
    SandboxRoot::validateComponent(snapshotName);
    const auto prefs = store.loadProfileBackupDinoPrefs(snapshotName);
    if (!prefs.has_value()) {
        return std::nullopt;
    }
    return detail::decodeProfileState(snapshotName, *prefs);
}

inline std::optional<ui::HunterProfileState> loadLastHunterProfile(const SandboxProfileStore& store) {
    const GameConfig cfg = store.loadConfig();
    const std::string last = cfg.lastHunter();
    if (!ui::hasNonWhitespace(last)) {
        return std::nullopt;
    }
    return loadProfileState(store, last);
}

struct ProfileSummary {
    std::string name;
    bool exists = false;
    bool hasDinoPrefs = false;
    bool hasTrophies = false;
    bool valid = true;
    std::size_t episodeMarkerCount = 0;
    std::int64_t credits = 0;
    std::int64_t totalEarned = 0;
    std::size_t trophyCount = 0;
    std::size_t completedMissionCount = 0;
    ui::EpisodeRank unlockedEpisode{};
    std::string equippedWeaponId;
    std::vector<std::string> episodeMarkers;
    std::string error;
};

namespace detail {

inline ProfileSummary loadProfileSummaryImpl(const SandboxProfileStore& store,
                                             std::string_view name,
                                             std::string_view parentDir,
                                             bool exists,
                                             std::string_view notFoundMessage,
                                             bool isBackup) {
    ProfileSummary summary;
    summary.name = std::string(name);
    if (!exists) {
        summary.exists = false;
        summary.valid = false;
        summary.error = std::string(notFoundMessage);
        return summary;
    }
    summary.exists = true;

    const auto& root = store.root();
    const auto prefsPath = root.resolveNested({parentDir, name, kDinoPrefsFileName});
    const auto trophiesPath = root.resolveNested({parentDir, name, kTrophiesFileName});
    std::error_code ec;
    summary.hasDinoPrefs = std::filesystem::is_regular_file(prefsPath, ec) && !ec;
    ec.clear();
    summary.hasTrophies = std::filesystem::is_regular_file(trophiesPath, ec) && !ec;

    try {
        summary.episodeMarkers = isBackup ? store.listProfileBackupEpisodeMarkers(name)
                                          : store.listProfileEpisodeMarkers(name);
        summary.episodeMarkerCount = summary.episodeMarkers.size();
    } catch (const std::exception& ex) {
        summary.valid = false;
        summary.error = ex.what();
        return summary;
    }

    if (summary.hasDinoPrefs) {
        try {
            auto loaded = isBackup ? loadProfileBackupState(store, name)
                                   : loadProfileState(store, name);
            if (loaded) {
                summary.credits = loaded->credits;
                summary.totalEarned = loaded->totalEarned;
                summary.trophyCount = loaded->trophies.size();
                summary.completedMissionCount = loaded->completedMissions.size();
                summary.unlockedEpisode = loaded->unlockedEpisode;
                summary.equippedWeaponId = loaded->equippedWeaponId;
            }
        } catch (const std::exception& ex) {
            summary.valid = false;
            summary.error = ex.what();
            return summary;
        }
    }

    if (summary.hasTrophies) {
        try {
            if (isBackup) {
                (void)store.loadProfileBackupTrophies(name);
            } else {
                (void)store.loadTrophies(name);
            }
        } catch (const std::exception& ex) {
            summary.valid = false;
            summary.error = ex.what();
            return summary;
        }
    }

    for (const auto& base : summary.episodeMarkers) {
        try {
            auto text = root.readTextFileIfExists(root.resolveNested({parentDir, name, base}));
            if (text) {
                (void)parseEpisodeMarker(base, *text);
            }
        } catch (const std::exception& ex) {
            summary.valid = false;
            summary.error = ex.what();
            return summary;
        }
    }

    return summary;
}

} // namespace detail

// Inspect a single profile directory without throwing on malformed save files.
// Always validates hunterName as a sandbox path component.
inline ProfileSummary loadProfileSummary(const SandboxProfileStore& store,
                                         std::string_view hunterName) {
    SandboxRoot::validateComponent(hunterName);
    return detail::loadProfileSummaryImpl(store, hunterName, "profiles",
                                          store.profileExists(hunterName),
                                          "profile not found", false);
}

// Inspect a single profile backup snapshot without throwing on malformed save files.
// Always validates snapshotName as a sandbox path component.
inline ProfileSummary loadProfileBackupSummary(const SandboxProfileStore& store,
                                               std::string_view snapshotName) {
    SandboxRoot::validateComponent(snapshotName);
    return detail::loadProfileSummaryImpl(store, snapshotName, kProfileBackupsDirName,
                                          store.profileBackupExists(snapshotName),
                                          "profile backup not found", true);
}

// Inspect all profile directories inside the sandbox, sorted by hunter name.
// Corrupt individual profiles are returned with valid=false and error set rather
// than aborting the listing.
inline std::vector<ProfileSummary> listProfileSummaries(const SandboxProfileStore& store) {
    std::vector<ProfileSummary> summaries;
    const auto names = store.listProfiles();
    summaries.reserve(names.size());
    for (const auto& name : names) {
        try {
            summaries.push_back(loadProfileSummary(store, name));
        } catch (const std::exception& ex) {
            ProfileSummary failed;
            failed.name = name;
            failed.exists = true;
            failed.valid = false;
            failed.error = ex.what();
            summaries.push_back(std::move(failed));
        }
    }
    return summaries;
}

// Inspect all profile backup snapshots inside profile_backups/, sorted by name.
// Corrupt individual snapshots are returned with valid=false and error set rather
// than aborting the listing.
inline std::vector<ProfileSummary> listProfileBackupSummaries(const SandboxProfileStore& store) {
    std::vector<ProfileSummary> summaries;
    const auto names = store.listProfileBackups();
    summaries.reserve(names.size());
    for (const auto& name : names) {
        try {
            summaries.push_back(loadProfileBackupSummary(store, name));
        } catch (const std::exception& ex) {
            ProfileSummary failed;
            failed.name = name;
            failed.exists = true;
            failed.valid = false;
            failed.error = ex.what();
            summaries.push_back(std::move(failed));
        }
    }
    return summaries;
}

struct ProfileDiff {
    std::string baseName;
    std::string otherName;
    bool valid = true;
    std::string error;
    bool equal = true;

    bool creditsChanged = false;
    std::int64_t baseCredits = 0;
    std::int64_t otherCredits = 0;

    bool totalEarnedChanged = false;
    std::int64_t baseTotalEarned = 0;
    std::int64_t otherTotalEarned = 0;

    bool unlockedEpisodeChanged = false;
    ui::EpisodeRank baseUnlockedEpisode{};
    ui::EpisodeRank otherUnlockedEpisode{};

    bool equippedWeaponChanged = false;
    std::string baseEquippedWeaponId;
    std::string otherEquippedWeaponId;

    bool equippedWeaponsChanged = false;
    std::vector<std::string> baseEquippedWeaponIds;
    std::vector<std::string> otherEquippedWeaponIds;

    std::vector<std::string> addedWeapons;
    std::vector<std::string> removedWeapons;

    std::vector<std::string> addedEquipment;
    std::vector<std::string> removedEquipment;

    std::vector<std::string> addedEquippedEquipment;
    std::vector<std::string> removedEquippedEquipment;

    std::vector<std::string> addedMissions;
    std::vector<std::string> removedMissions;

    bool trophyCountChanged = false;
    std::size_t baseTrophyCount = 0;
    std::size_t otherTrophyCount = 0;

    std::vector<std::string> addedEpisodeMarkers;
    std::vector<std::string> removedEpisodeMarkers;
};

namespace detail {

inline std::vector<std::string> trimStringVector(const std::vector<std::string>& items) {
    std::vector<std::string> out;
    std::set<std::string> seenLower;
    out.reserve(items.size());
    for (const auto& item : items) {
        const std::string_view trimmed = ui::trimAscii(item);
        if (trimmed.empty()) {
            continue;
        }
        if (seenLower.insert(toLowerKeyAscii(trimmed)).second) {
            out.emplace_back(trimmed);
        }
    }
    return out;
}

inline std::map<std::string, std::string> normalizeStringSetCaseInsensitive(
    const std::set<std::string>& items) {
    std::map<std::string, std::string> out;
    for (const auto& item : items) {
        const std::string_view trimmed = ui::trimAscii(item);
        if (!trimmed.empty()) {
            out.try_emplace(toLowerKeyAscii(trimmed), trimmed);
        }
    }
    return out;
}

inline bool vectorsEqualCaseInsensitive(const std::vector<std::string>& a,
                                        const std::vector<std::string>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (toLowerKeyAscii(a[i]) != toLowerKeyAscii(b[i])) {
            return false;
        }
    }
    return true;
}

inline void computeSetDiff(const std::set<std::string>& rawBase,
                           const std::set<std::string>& rawOther,
                           std::vector<std::string>& added,
                           std::vector<std::string>& removed) {
    const std::map<std::string, std::string> base = normalizeStringSetCaseInsensitive(rawBase);
    const std::map<std::string, std::string> other = normalizeStringSetCaseInsensitive(rawOther);
    added.clear();
    removed.clear();
    for (const auto& [key, display] : other) {
        if (base.find(key) == base.end()) {
            added.push_back(display);
        }
    }
    for (const auto& [key, display] : base) {
        if (other.find(key) == other.end()) {
            removed.push_back(display);
        }
    }
}

inline void computeSortedVectorDiff(const std::vector<std::string>& baseVec,
                                    const std::vector<std::string>& otherVec,
                                    std::vector<std::string>& added,
                                    std::vector<std::string>& removed) {
    std::set<std::string> base;
    for (const auto& item : baseVec) {
        const std::string_view trimmed = ui::trimAscii(item);
        if (!trimmed.empty()) {
            base.emplace(trimmed);
        }
    }
    std::set<std::string> other;
    for (const auto& item : otherVec) {
        const std::string_view trimmed = ui::trimAscii(item);
        if (!trimmed.empty()) {
            other.emplace(trimmed);
        }
    }
    computeSetDiff(base, other, added, removed);
}

} // namespace detail

// Pure in-memory comparison of two HunterProfileState values (and optional
// sorted/unsorted episode marker filename lists).
inline ProfileDiff diffProfileStates(const ui::HunterProfileState& base,
                                     const ui::HunterProfileState& other,
                                     const std::vector<std::string>& baseMarkers = {},
                                     const std::vector<std::string>& otherMarkers = {}) {
    ProfileDiff diff;
    diff.baseName = std::string(ui::trimAscii(base.name));
    diff.otherName = std::string(ui::trimAscii(other.name));

    diff.baseCredits = base.credits;
    diff.otherCredits = other.credits;
    diff.creditsChanged = (base.credits != other.credits);

    diff.baseTotalEarned = base.totalEarned;
    diff.otherTotalEarned = other.totalEarned;
    diff.totalEarnedChanged = (base.totalEarned != other.totalEarned);

    diff.baseUnlockedEpisode = base.unlockedEpisode;
    diff.otherUnlockedEpisode = other.unlockedEpisode;
    diff.unlockedEpisodeChanged =
        (base.unlockedEpisode.baseEpisode != other.unlockedEpisode.baseEpisode ||
         base.unlockedEpisode.subEpisode != other.unlockedEpisode.subEpisode);

    diff.baseEquippedWeaponId = std::string(ui::trimAscii(base.equippedWeaponId));
    diff.otherEquippedWeaponId = std::string(ui::trimAscii(other.equippedWeaponId));
    diff.equippedWeaponChanged =
        (detail::toLowerKeyAscii(diff.baseEquippedWeaponId) !=
         detail::toLowerKeyAscii(diff.otherEquippedWeaponId));

    diff.baseEquippedWeaponIds = detail::trimStringVector(base.equippedWeaponIds);
    diff.otherEquippedWeaponIds = detail::trimStringVector(other.equippedWeaponIds);
    diff.equippedWeaponsChanged =
        !detail::vectorsEqualCaseInsensitive(diff.baseEquippedWeaponIds,
                                             diff.otherEquippedWeaponIds);

    detail::computeSetDiff(base.ownedWeapons, other.ownedWeapons,
                           diff.addedWeapons, diff.removedWeapons);
    detail::computeSetDiff(base.ownedEquipment, other.ownedEquipment,
                           diff.addedEquipment, diff.removedEquipment);
    detail::computeSetDiff(base.equippedEquipmentIds, other.equippedEquipmentIds,
                           diff.addedEquippedEquipment, diff.removedEquippedEquipment);
    detail::computeSetDiff(base.completedMissions, other.completedMissions,
                           diff.addedMissions, diff.removedMissions);

    diff.baseTrophyCount = base.trophies.size();
    diff.otherTrophyCount = other.trophies.size();
    diff.trophyCountChanged = (base.trophies.size() != other.trophies.size());

    detail::computeSortedVectorDiff(baseMarkers, otherMarkers,
                                    diff.addedEpisodeMarkers, diff.removedEpisodeMarkers);

    diff.equal =
        !diff.creditsChanged &&
        !diff.totalEarnedChanged &&
        !diff.unlockedEpisodeChanged &&
        !diff.equippedWeaponChanged &&
        !diff.equippedWeaponsChanged &&
        diff.addedWeapons.empty() &&
        diff.removedWeapons.empty() &&
        diff.addedEquipment.empty() &&
        diff.removedEquipment.empty() &&
        diff.addedEquippedEquipment.empty() &&
        diff.removedEquippedEquipment.empty() &&
        diff.addedMissions.empty() &&
        diff.removedMissions.empty() &&
        !diff.trophyCountChanged &&
        diff.addedEpisodeMarkers.empty() &&
        diff.removedEpisodeMarkers.empty();

    return diff;
}

// Compare two sandboxed profiles without throwing on missing or corrupt saves.
// Both names are validated as sandbox path components.
inline ProfileDiff diffProfiles(const SandboxProfileStore& store,
                                std::string_view baseHunter,
                                std::string_view otherHunter) {
    SandboxRoot::validateComponent(baseHunter);
    SandboxRoot::validateComponent(otherHunter);

    ProfileDiff diff;
    diff.baseName = std::string(baseHunter);
    diff.otherName = std::string(otherHunter);

    std::optional<ui::HunterProfileState> baseState;
    std::optional<ui::HunterProfileState> otherState;
    std::vector<std::string> baseMarkers;
    std::vector<std::string> otherMarkers;

    try {
        baseState = loadProfileState(store, baseHunter);
        if (!baseState) {
            diff.valid = false;
            diff.equal = false;
            diff.error = "base profile not found: " + std::string(baseHunter);
            return diff;
        }
        baseMarkers = store.listProfileEpisodeMarkers(baseHunter);

        otherState = loadProfileState(store, otherHunter);
        if (!otherState) {
            diff.valid = false;
            diff.equal = false;
            diff.error = "other profile not found: " + std::string(otherHunter);
            return diff;
        }
        otherMarkers = store.listProfileEpisodeMarkers(otherHunter);
    } catch (const std::exception& ex) {
        diff.valid = false;
        diff.equal = false;
        diff.error = ex.what();
        return diff;
    }

    return diffProfileStates(*baseState, *otherState, baseMarkers, otherMarkers);
}

// Compare a live sandboxed profile against a saved snapshot in profile_backups/<snapshotName>/
// without throwing on missing or corrupt saves. Both names are validated as sandbox components.
inline ProfileDiff diffProfileBackup(const SandboxProfileStore& store,
                                     std::string_view hunterName,
                                     std::string_view snapshotName) {
    SandboxRoot::validateComponent(hunterName);
    SandboxRoot::validateComponent(snapshotName);

    ProfileDiff diff;
    diff.baseName = std::string(hunterName);
    diff.otherName = std::string(snapshotName);

    std::optional<ui::HunterProfileState> baseState;
    std::optional<ui::HunterProfileState> backupState;
    std::vector<std::string> baseMarkers;
    std::vector<std::string> backupMarkers;

    try {
        baseState = loadProfileState(store, hunterName);
        if (!baseState) {
            diff.valid = false;
            diff.equal = false;
            diff.error = "base profile not found: " + std::string(hunterName);
            return diff;
        }
        baseMarkers = store.listProfileEpisodeMarkers(hunterName);

        backupState = loadProfileBackupState(store, snapshotName);
        if (!backupState) {
            diff.valid = false;
            diff.equal = false;
            diff.error = "profile backup not found: " + std::string(snapshotName);
            return diff;
        }
        backupMarkers = store.listProfileBackupEpisodeMarkers(snapshotName);
    } catch (const std::exception& ex) {
        diff.valid = false;
        diff.equal = false;
        diff.error = ex.what();
        return diff;
    }

    ProfileDiff result = diffProfileStates(*baseState, *backupState, baseMarkers, backupMarkers);
    result.baseName = std::string(hunterName);
    result.otherName = std::string(snapshotName);
    return result;
}

// Compare two saved profile backup snapshots inside profile_backups/ without
// throwing on missing or corrupt saves. Both names are validated as sandbox components.
inline ProfileDiff diffProfileBackups(const SandboxProfileStore& store,
                                      std::string_view baseSnapshot,
                                      std::string_view otherSnapshot) {
    SandboxRoot::validateComponent(baseSnapshot);
    SandboxRoot::validateComponent(otherSnapshot);

    ProfileDiff diff;
    diff.baseName = std::string(baseSnapshot);
    diff.otherName = std::string(otherSnapshot);

    std::optional<ui::HunterProfileState> baseState;
    std::optional<ui::HunterProfileState> otherState;
    std::vector<std::string> baseMarkers;
    std::vector<std::string> otherMarkers;

    try {
        baseState = loadProfileBackupState(store, baseSnapshot);
        if (!baseState) {
            diff.valid = false;
            diff.equal = false;
            diff.error = "base profile backup not found: " + std::string(baseSnapshot);
            return diff;
        }
        baseMarkers = store.listProfileBackupEpisodeMarkers(baseSnapshot);

        otherState = loadProfileBackupState(store, otherSnapshot);
        if (!otherState) {
            diff.valid = false;
            diff.equal = false;
            diff.error = "other profile backup not found: " + std::string(otherSnapshot);
            return diff;
        }
        otherMarkers = store.listProfileBackupEpisodeMarkers(otherSnapshot);
    } catch (const std::exception& ex) {
        diff.valid = false;
        diff.equal = false;
        diff.error = ex.what();
        return diff;
    }

    ProfileDiff result = diffProfileStates(*baseState, *otherState, baseMarkers, otherMarkers);
    result.baseName = std::string(baseSnapshot);
    result.otherName = std::string(otherSnapshot);
    return result;
}

// Write an episode marker file (ep<base><sub>.dat) for the profile's unlocked episode.
inline void saveEpisodeProgress(const SandboxProfileStore& store,
                                const ui::HunterProfileState& state,
                                std::string_view token = "ABCDE") {
    const PreparedEpisodeWrite prepared = prepareEpisodeProgress(state, token);
    const auto& root = store.root();
    root.writeTextFileAtomic(root.resolveNested({"profiles", state.name, prepared.basename}),
                             prepared.text);
}

// Complete the active hunt in CareerFlow and persist the updated profile inside the sandbox.
// Rolls back `flow` if persistence throws so in-memory state stays consistent with disk.
inline ui::TransitionResult finishHuntAndSave(const SandboxProfileStore& store,
                                              ui::CareerFlow& flow,
                                              ui::PostHuntOutcome outcome) {
    ui::CareerFlow prevFlow = flow;
    const ui::TransitionResult res = flow.finishHunt(std::move(outcome));
    if (res.ok && flow.activeProfile().has_value()) {
        try {
            saveProfileState(store, *flow.activeProfile(), true);
        } catch (...) {
            flow = std::move(prevFlow);
            throw;
        }
    }
    return res;
}

inline ui::SettingsSnapshot toSettingsSnapshot(const GameConfig& cfg) {
    ui::SettingsSnapshot s;
    const std::string last = cfg.lastHunter();
    const std::string_view trimmedLast = ui::trimAscii(last);
    if (!trimmedLast.empty()) {
        s.lastHunter.assign(trimmedLast);
    }
    const std::string lastMission = cfg.lastMission();
    const std::string_view trimmedLastMission = ui::trimAscii(lastMission);
    if (!trimmedLastMission.empty()) {
        s.lastMission.assign(trimmedLastMission);
    }
    if (auto v = cfg.hudEnabled()) s.hudEnabled = (*v != 0);
    if (auto v = cfg.ammoStringEnabled()) s.ammoStringEnabled = (*v != 0);
    if (auto v = cfg.hudDepth()) s.hudDepth = *v;
    if (auto v = cfg.showWindEnabled()) s.showWindEnabled = (*v != 0);
    if (auto v = cfg.scopeIndex()) s.scopeIndex = *v;
    if (auto v = cfg.fov()) s.fov = *v;
    if (auto v = cfg.autoReloadEnabled()) s.autoReloadEnabled = (*v != 0);
    if (auto v = cfg.interfaceMusicEnabled()) s.interfaceMusicEnabled = (*v != 0);
    if (auto v = cfg.quickExitMenuEnabled()) s.quickExitMenuEnabled = (*v != 0);
    if (auto v = cfg.sound3DEnabled()) s.sound3DEnabled = (*v != 0);
    if (auto v = cfg.soundMusicEnabled()) s.soundMusicEnabled = (*v != 0);
    if (auto v = cfg.ambientAnimalsEnabled()) s.ambientAnimalsEnabled = (*v != 0);
    if (auto v = cfg.fastScopesEnabled()) s.fastScopesEnabled = (*v != 0);
    if (auto v = cfg.sound3DResolution()) s.sound3DResolution = *v;
    if (auto v = cfg.sound3DSoftware()) s.sound3DSoftware = (*v != 0);
    if (auto v = cfg.inputAimingNoLoad()) s.inputAimingNoLoad = (*v != 0);
    if (auto v = cfg.inputSlopeEnabled()) s.inputSlopeEnabled = (*v != 0);
    if (auto v = cfg.leftGunImage()) s.leftGunImage = (*v != 0);
    if (auto v = cfg.systemProfile()) s.systemProfile = *v;
    if (auto v = cfg.gameProjectilesEnabled()) s.gameProjectilesEnabled = (*v != 0);
    if (auto v = cfg.borderlessFullscreen()) s.borderlessFullscreen = (*v != 0);
    if (auto v = cfg.resolutionWidth(); v.has_value() && *v >= 320 && *v <= 16384) s.resolutionWidth = *v;
    if (auto v = cfg.resolutionHeight(); v.has_value() && *v >= 200 && *v <= 16384) s.resolutionHeight = *v;
    if (auto v = cfg.vsyncEnabled()) s.vsyncEnabled = (*v != 0);
    if (auto v = cfg.fpsCap(); v.has_value() && *v >= 0 && *v <= 1000) s.fpsCap = *v;
    if (auto v = cfg.masterVolume(); v.has_value()) {
        s.masterVolume = (*v < 0) ? 0 : ((*v > 100) ? 100 : *v);
    }
    if (auto v = cfg.mouseSensitivity(); v.has_value()) {
        s.mouseSensitivity = (*v < 20) ? 20 : ((*v > 300) ? 300 : *v);
    }
    if (auto v = cfg.invertMouseY()) s.invertMouseY = (*v != 0);
    if (auto v = cfg.fogMode(); v.has_value() && *v >= 0 && *v <= 2) s.fogMode = *v;
    if (auto v = cfg.menuCrtFilter()) s.menuCrtFilterEnabled = (*v != 0);
    if (auto v = cfg.msaaSamples()) s.msaaSamples = (*v >= 8) ? 8 : ((*v >= 4) ? 4 : ((*v >= 2) ? 2 : 0));
    if (auto v = cfg.anisoLevel()) s.anisoLevel = (*v >= 16) ? 16 : ((*v >= 8) ? 8 : ((*v >= 4) ? 4 : 0));
    if (auto v = cfg.drawDistance()) s.drawDistance = (*v < 0) ? 0 : ((*v > 3) ? 3 : *v);
    if (auto v = cfg.shadowMode()) s.shadowMode = (*v < 0) ? 0 : ((*v > 2) ? 2 : *v);
    if (auto v = cfg.reflectionsEnabled()) s.reflectionsEnabled = (*v != 0);
    return s;
}

inline void applySettingsSnapshot(GameConfig& cfg, const ui::SettingsSnapshot& s) {
    const std::string_view trimmedLast = ui::trimAscii(s.lastHunter);
    if (!trimmedLast.empty()) {
        cfg.setLastHunter(trimmedLast);
    }
    const std::string_view trimmedLastMission = ui::trimAscii(s.lastMission);
    if (!trimmedLastMission.empty()) {
        cfg.setLastMission(trimmedLastMission);
    }
    cfg.setHudEnabled(s.hudEnabled);
    cfg.setAmmoStringEnabled(s.ammoStringEnabled);
    cfg.setHudDepth(s.hudDepth);
    cfg.setShowWindEnabled(s.showWindEnabled);
    cfg.setScopeIndex(s.scopeIndex);
    cfg.setFov(s.fov);
    cfg.setAutoReloadEnabled(s.autoReloadEnabled);
    cfg.setInterfaceMusicEnabled(s.interfaceMusicEnabled);
    cfg.setQuickExitMenuEnabled(s.quickExitMenuEnabled);
    cfg.setSound3DEnabled(s.sound3DEnabled);
    cfg.setSoundMusicEnabled(s.soundMusicEnabled);
    cfg.setAmbientAnimalsEnabled(s.ambientAnimalsEnabled);
    cfg.setFastScopesEnabled(s.fastScopesEnabled);
    cfg.setSound3DResolution(s.sound3DResolution);
    cfg.setSound3DSoftware(s.sound3DSoftware);
    cfg.setInputAimingNoLoad(s.inputAimingNoLoad);
    cfg.setInputSlopeEnabled(s.inputSlopeEnabled);
    cfg.setLeftGunImage(s.leftGunImage);
    cfg.setSystemProfile(s.systemProfile);
    cfg.setGameProjectilesEnabled(s.gameProjectilesEnabled);
    cfg.setBorderlessFullscreen(s.borderlessFullscreen);
    cfg.setResolutionWidth((s.resolutionWidth < 320) ? 320 : ((s.resolutionWidth > 16384) ? 16384 : s.resolutionWidth));
    cfg.setResolutionHeight((s.resolutionHeight < 200) ? 200 : ((s.resolutionHeight > 16384) ? 16384 : s.resolutionHeight));
    cfg.setVsyncEnabled(s.vsyncEnabled);
    cfg.setFpsCap(s.fpsCap);
    cfg.setMasterVolume((s.masterVolume < 0) ? 0 : ((s.masterVolume > 100) ? 100 : s.masterVolume));
    cfg.setMouseSensitivity((s.mouseSensitivity < 20) ? 20 : ((s.mouseSensitivity > 300) ? 300 : s.mouseSensitivity));
    cfg.setInvertMouseY(s.invertMouseY);
    cfg.setFogMode((s.fogMode < 0) ? 0 : ((s.fogMode > 2) ? 2 : s.fogMode));
    cfg.setMenuCrtFilter(s.menuCrtFilterEnabled);
    cfg.setMsaaSamples((s.msaaSamples >= 8) ? 8 : ((s.msaaSamples >= 4) ? 4 : ((s.msaaSamples >= 2) ? 2 : 0)));
    cfg.setAnisoLevel((s.anisoLevel >= 16) ? 16 : ((s.anisoLevel >= 8) ? 8 : ((s.anisoLevel >= 4) ? 4 : 0)));
    cfg.setDrawDistance((s.drawDistance < 0) ? 0 : ((s.drawDistance > 3) ? 3 : s.drawDistance));
    cfg.setShadowMode((s.shadowMode < 0) ? 0 : ((s.shadowMode > 2) ? 2 : s.shadowMode));
    cfg.setReflectionsEnabled(s.reflectionsEnabled);
}

// Result of safely importing an external hunter profile into a sandboxed store.
// Source directories are strictly read-only; no writes ever target sourceDir.
struct ImportProfileResult {
    bool ok = false;
    std::string hunterName;
    std::string error;
    std::vector<std::string> warnings;
    std::size_t trophiesImported = 0;
    std::size_t episodeMarkersImported = 0;
    bool configImported = false;
};

namespace detail {

inline std::optional<std::string> readExternalTextFileReadOnly(
    const std::filesystem::path& path,
    std::string& outError) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) {
        return std::nullopt;
    }
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        outError = "source entry is not a regular file: " + path.filename().string();
        return std::nullopt;
    }
    const auto sz = std::filesystem::file_size(path, ec);
    if (ec || sz > kMaxSaveInputBytes) {
        outError = "source file exceeds 1 MiB limit or size unreadable: " +
                   path.filename().string();
        return std::nullopt;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        outError = "failed to open source file for reading: " + path.filename().string();
        return std::nullopt;
    }
    std::string data;
    data.resize(static_cast<std::size_t>(sz));
    if (sz > 0) {
        in.read(data.data(), static_cast<std::streamsize>(sz));
        if (!in) {
            outError = "failed to read source file: " + path.filename().string();
            return std::nullopt;
        }
    }
    return data;
}

} // namespace detail

// Safely imports a hunter profile directory (real or synthetic) into destStore
// using strictly read-only reads on sourceDir. All writes go solely through
// SandboxProfileStore inside the validated sandbox root.
inline ImportProfileResult importProfileReadOnly(const std::filesystem::path& sourceDir,
                                                 std::string_view destHunterName,
                                                 const SandboxProfileStore& destStore,
                                                 bool importConfig = false) {
    ImportProfileResult result;
    const std::string_view trimmedDest = ui::trimAscii(destHunterName);
    result.hunterName = std::string(trimmedDest);

    try {
        SandboxRoot::validateComponent(trimmedDest);
    } catch (const std::exception& ex) {
        result.error = ex.what();
        return result;
    }

    if (sourceDir.empty()) {
        result.error = "source profile directory must not be empty";
        return result;
    }

    std::error_code ec;
    if (!std::filesystem::exists(sourceDir, ec) || ec ||
        !std::filesystem::is_directory(sourceDir, ec) || ec) {
        result.error = "source profile directory does not exist or is not a directory";
        return result;
    }

    // Read DinoPrefs.txt (required).
    std::string readErr;
    const auto prefsText =
        detail::readExternalTextFileReadOnly(sourceDir / std::string(kDinoPrefsFileName), readErr);
    if (!prefsText.has_value()) {
        result.error = readErr.empty() ? "source profile is missing DinoPrefs.txt" : readErr;
        return result;
    }

    ui::HunterProfileState state;
    try {
        const SaveScript prefs = parseSaveScript(*prefsText);
        state = detail::decodeProfileState(trimmedDest, prefs);
        state.name = std::string(trimmedDest);
    } catch (const std::exception& ex) {
        result.error = std::string("failed to parse source DinoPrefs.txt: ") + ex.what();
        return result;
    }

    // Optionally read trophies.txt read-only.
    readErr.clear();
    const auto trophiesText =
        detail::readExternalTextFileReadOnly(sourceDir / std::string(kTrophiesFileName), readErr);
    if (!readErr.empty()) {
        result.warnings.push_back(readErr);
    } else if (trophiesText.has_value()) {
        try {
            const TrophyDocument doc = parseTrophies(*trophiesText);
            if (doc.status == TrophyStatus::observedSixLine && doc.observed.has_value()) {
                const TrophyObserved& obs = *doc.observed;
                if (state.trophies.empty() && ui::hasNonWhitespace(obs.firstWord)) {
                    ui::TrophyRecord tr;
                    tr.species = obs.firstWord;
                    tr.sex = ui::hasNonWhitespace(obs.secondWord) ? obs.secondWord : "unknown";
                    tr.weight = obs.rowValues[0];
                    state.trophies.push_back(std::move(tr));
                }
            }
        } catch (const std::exception& ex) {
            result.warnings.push_back(std::string("ignored malformed trophies.txt: ") + ex.what());
        }
    }

    // Collect valid episode markers (epXY.dat) read-only before writing anything.
    std::vector<EpisodeMarker> markers;
    for (std::filesystem::directory_iterator it(sourceDir, ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code entryEc;
        if (!it->is_regular_file(entryEc) || entryEc) {
            continue;
        }
        const std::string fname = it->path().filename().string();
        const std::string lower = detail::toLowerKeyAscii(fname);
        if (lower.size() != 8u || lower.rfind("ep", 0) != 0 ||
            lower.compare(4u, 4u, ".dat") != 0) {
            continue;
        }
        std::string markerErr;
        const auto markerText = detail::readExternalTextFileReadOnly(it->path(), markerErr);
        if (!markerText.has_value()) {
            if (!markerErr.empty()) {
                result.warnings.push_back(markerErr);
            }
            continue;
        }
        try {
            markers.push_back(parseEpisodeMarker(fname, *markerText));
        } catch (const std::exception& ex) {
            result.warnings.push_back("ignored invalid episode marker " + fname + ": " +
                                      ex.what());
        }
    }

    // Optionally read config.cfg read-only before writing anything.
    std::optional<ui::SettingsSnapshot> importedSettings;
    if (importConfig) {
        readErr.clear();
        const auto cfgText =
            detail::readExternalTextFileReadOnly(sourceDir / std::string(kConfigFileName), readErr);
        if (!readErr.empty()) {
            result.warnings.push_back(readErr);
        } else if (cfgText.has_value()) {
            try {
                GameConfig srcCfg;
                srcCfg.script = parseSaveScript(*cfgText);
                importedSettings = toSettingsSnapshot(srcCfg);
            } catch (const std::exception& ex) {
                result.warnings.push_back(std::string("ignored malformed config.cfg: ") +
                                          ex.what());
            }
        }
    }

    // Persist strictly into the validated sandbox store.
    try {
        saveProfileState(destStore, state, /*setAsLastHunter=*/true);
        result.trophiesImported = state.trophies.size();
        for (const auto& marker : markers) {
            destStore.saveEpisodeMarker(trimmedDest, marker);
            ++result.episodeMarkersImported;
        }
        if (importedSettings.has_value()) {
            GameConfig destCfg = destStore.loadConfig();
            applySettingsSnapshot(destCfg, *importedSettings);
            destCfg.setLastHunter(trimmedDest);
            destStore.saveConfig(destCfg);
            result.configImported = true;
        }
    } catch (const std::exception& ex) {
        result.error = std::string("failed to persist imported profile to sandbox: ") + ex.what();
        return result;
    }

    result.ok = true;
    return result;
}

} // namespace pp::profile
