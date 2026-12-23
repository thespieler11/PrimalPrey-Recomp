#pragma once

#include "app/game_state_router.hpp"
#include "core/sss.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <variant>
#include <vector>

namespace pp::app {

// Contract catalog built from Missions.sss for deterministic MainMenu -> ContractBriefing
// selection in the M5 playable app shell.

// Structured decode of Missions.sss `trigger1` field.
// Schema documented in Missions.sss line 7:
// "Type Pay Gender Alive Quantity OtherDinos Time 0 0 Special MissionID WeightRequirents"
// Special 1 = egg mission, Special 4 = pay by the pound special.
struct MissionTrigger1 {
    std::string species;
    std::int32_t pay = 0;
    std::string gender;
    bool aliveRequired = false;
    std::int32_t quantity = 0;
    std::int32_t otherDinosMask = 0;
    std::int32_t timeSeconds = 0;
    std::int32_t reserved0 = 0;
    std::int32_t reserved1 = 0;
    std::int32_t special = 0;
    std::int32_t missionId = 0;
    std::int32_t weightReqPounds = 0;

    bool valid() const noexcept { return !species.empty(); }
    bool isEggMission() const noexcept { return special == 1; }
    bool isPayByPound() const noexcept { return special == 4; }
};

struct ContractCatalogEntry {
    ContractSelection selection{};
    std::string description;
    std::string dinoDescription;
    std::string timeOfDay = "12:00";
    std::string trigger1;
    MissionTrigger1 parsedTrigger1{};
    bool hasParsedTrigger1 = false;
    std::int32_t winWeightPounds = 0;
    std::int32_t winTimeSeconds = 0;
    bool isTrophyHunt = false;
    bool isRandom = false;
};

struct ContractCatalogOptions {
    bool includeBaseTemplate = false;
    bool includeRandomTemplate = false;
    std::string defaultZoneFile = "cretaceous13.zon";
};

namespace detail {

inline std::string asciiLower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

inline std::string valueToString(const pp::sss::Value& v) {
    if (const auto* s = std::get_if<std::string>(&v)) {
        return *s;
    }
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return std::to_string(*i);
    }
    if (const auto* d = std::get_if<double>(&v)) {
        return std::to_string(*d);
    }
    if (const auto* b = std::get_if<bool>(&v)) {
        return *b ? "yes" : "no";
    }
    if (const auto* p = std::get_if<pp::sss::ColonPair>(&v)) {
        return std::to_string(p->first) + ":" + std::to_string(p->second);
    }
    return {};
}

inline std::string_view trimAsciiWhitespaceView(std::string_view s) noexcept {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

inline std::string trimAsciiWhitespace(std::string_view s) {
    return std::string(trimAsciiWhitespaceView(s));
}

inline std::int32_t parseInt32Token(const std::string& token, std::int32_t fallback = 0) noexcept {
    const std::string trimmed = trimAsciiWhitespace(token);
    if (trimmed.empty()) {
        return fallback;
    }
    errno = 0;
    char* end = nullptr;
    const long long parsed = std::strtoll(trimmed.c_str(), &end, 10);
    if (end == trimmed.c_str() || *end != '\0' || errno == ERANGE) {
        return fallback;
    }
    if (parsed < static_cast<long long>(std::numeric_limits<std::int32_t>::min()) ||
        parsed > static_cast<long long>(std::numeric_limits<std::int32_t>::max())) {
        return fallback;
    }
    return static_cast<std::int32_t>(parsed);
}

inline std::int32_t valueToInt32(const pp::sss::Value& v, std::int32_t fallback = 0) noexcept {
    constexpr std::int64_t kMin = std::numeric_limits<std::int32_t>::min();
    constexpr std::int64_t kMax = std::numeric_limits<std::int32_t>::max();
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return static_cast<std::int32_t>(std::clamp(*i, kMin, kMax));
    }
    if (const auto* d = std::get_if<double>(&v)) {
        if (!std::isfinite(*d)) {
            return fallback;
        }
        const double clamped = std::clamp(*d, static_cast<double>(kMin), static_cast<double>(kMax));
        return static_cast<std::int32_t>(clamped);
    }
    if (const auto* s = std::get_if<std::string>(&v)) {
        return parseInt32Token(*s, fallback);
    }
    return fallback;
}

inline bool valueToYesNo(const pp::sss::Value& v, bool fallback = false) {
    if (const auto* b = std::get_if<bool>(&v)) {
        return *b;
    }
    const std::string lower = asciiLower(trimAsciiWhitespace(valueToString(v)));
    if (lower == "yes" || lower == "true" || lower == "1") {
        return true;
    }
    if (lower == "no" || lower == "false" || lower == "0") {
        return false;
    }
    return fallback;
}

inline bool asciiEqualsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

inline std::string objectBaseId(std::string_view rawName) {
    const std::size_t colon = rawName.find(':');
    const std::string_view base = (colon == std::string_view::npos) ? rawName : rawName.substr(0, colon);
    return trimAsciiWhitespace(base);
}

} // namespace detail

inline bool parseMissionTrigger1(std::string_view text, MissionTrigger1& out) {
    out = MissionTrigger1{};
    std::istringstream iss{std::string(text)};
    std::vector<std::string> tokens;
    std::string tok;
    while (iss >> tok) {
        tokens.push_back(std::move(tok));
    }
    if (tokens.size() < 12) {
        return false;
    }
    out.species = tokens[0];
    out.pay = detail::parseInt32Token(tokens[1], 0);
    out.gender = tokens[2];
    out.aliveRequired = (detail::parseInt32Token(tokens[3], 0) != 0);
    out.quantity = detail::parseInt32Token(tokens[4], 0);
    out.otherDinosMask = detail::parseInt32Token(tokens[5], 0);
    out.timeSeconds = detail::parseInt32Token(tokens[6], 0);
    out.reserved0 = detail::parseInt32Token(tokens[7], 0);
    out.reserved1 = detail::parseInt32Token(tokens[8], 0);
    out.special = detail::parseInt32Token(tokens[9], 0);
    out.missionId = detail::parseInt32Token(tokens[10], 0);
    out.weightReqPounds = detail::parseInt32Token(tokens[11], 0);
    return out.valid();
}

inline std::vector<ContractCatalogEntry> buildContractCatalog(
    const pp::sss::Document& doc,
    const ContractCatalogOptions& options = ContractCatalogOptions{}) {
    std::vector<ContractCatalogEntry> out;
    out.reserve(doc.objects().size());
    std::unordered_set<std::string> seenIds;
    seenIds.reserve(doc.objects().size());

    std::int32_t nextIndex = 0;
    for (const auto& obj : doc.objects()) {
        if (obj.name.empty()) {
            continue;
        }
        const std::string id = detail::objectBaseId(obj.name);
        if (id.empty()) {
            continue;
        }
        const std::string idLower = detail::asciiLower(id);
        if (!options.includeBaseTemplate && idLower == "mission") {
            continue;
        }
        if (seenIds.find(idLower) != seenIds.end()) {
            continue;
        }

        ContractCatalogEntry entry{};
        entry.selection.contractId = id;
        entry.selection.missionKey = obj.name;
        entry.selection.title = id;
        entry.selection.zoneFile = options.defaultZoneFile;

        for (const auto& field : obj.fields) {
            const std::string key = detail::asciiLower(field.key);
            if (key == "name") {
                const std::string val = detail::trimAsciiWhitespace(detail::valueToString(field.value));
                if (!val.empty()) {
                    entry.selection.title = val;
                }
            } else if (key == "mapname") {
                const std::string val = detail::trimAsciiWhitespace(detail::valueToString(field.value));
                if (!val.empty()) {
                    entry.selection.zoneFile = val;
                }
            } else if (key == "desc") {
                entry.description = detail::valueToString(field.value);
            } else if (key == "dinodesc") {
                entry.dinoDescription = detail::valueToString(field.value);
            } else if (key == "timeofday") {
                const std::string val = detail::trimAsciiWhitespace(detail::valueToString(field.value));
                if (!val.empty()) {
                    entry.timeOfDay = val;
                }
            } else if (key == "trigger1") {
                entry.trigger1 = detail::valueToString(field.value);
                entry.hasParsedTrigger1 = parseMissionTrigger1(entry.trigger1, entry.parsedTrigger1);
            } else if (key == "winweight") {
                entry.winWeightPounds = detail::valueToInt32(field.value, 0);
            } else if (key == "wintime") {
                entry.winTimeSeconds = detail::valueToInt32(field.value, 0);
            } else if (key == "trophyhunt") {
                entry.isTrophyHunt = detail::valueToYesNo(field.value, false);
            } else if (key == "random") {
                entry.isRandom = detail::valueToYesNo(field.value, false);
            }
        }

        if (!options.includeRandomTemplate && (entry.isRandom || idLower == "randommission")) {
            continue;
        }
        if (!entry.selection.valid()) {
            continue;
        }
        seenIds.insert(idLower);
        entry.selection.missionIndex = nextIndex++;
        out.push_back(std::move(entry));
    }
    return out;
}

inline bool loadContractCatalogFile(
    const std::filesystem::path& missionsPath,
    std::vector<ContractCatalogEntry>& outEntries,
    const ContractCatalogOptions& options = ContractCatalogOptions{}) {
    std::error_code ec;
    if (std::filesystem::is_directory(missionsPath, ec)) {
        return false;
    }
    std::ifstream in(missionsPath);
    if (!in.is_open()) {
        return false;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const auto doc = pp::sss::parse(buf.str());
    outEntries = buildContractCatalog(doc, options);
    return true;
}

inline const ContractCatalogEntry* findContractById(
    const std::vector<ContractCatalogEntry>& catalog,
    std::string_view contractId) noexcept {
    const std::string_view target = detail::trimAsciiWhitespaceView(contractId);
    if (target.empty()) {
        return nullptr;
    }
    for (const auto& entry : catalog) {
        if (detail::asciiEqualsIgnoreCase(entry.selection.contractId, target)) {
            return &entry;
        }
    }
    return nullptr;
}

// Species bitmask constants documented in Missions.sss lines 21-29.
namespace dino_species_mask {
inline constexpr std::int32_t kGastonia = 1;
inline constexpr std::int32_t kUtahraptor = 2;
inline constexpr std::int32_t kStyracosaurus = 4;
inline constexpr std::int32_t kIguanodon = 8;
inline constexpr std::int32_t kTroodon = 16;
inline constexpr std::int32_t kTriceratops = 32;
inline constexpr std::int32_t kQuetzalcoatlus = 64;
inline constexpr std::int32_t kLambeosaurus = 128;
inline constexpr std::int32_t kTRex = 256;
inline constexpr std::int32_t kAllKnownBits =
    kGastonia | kUtahraptor | kStyracosaurus | kIguanodon |
    kTroodon | kTriceratops | kQuetzalcoatlus | kLambeosaurus | kTRex;
} // namespace dino_species_mask

inline const char* speciesNameFromMask(std::int32_t singleBit) noexcept {
    switch (singleBit) {
    case dino_species_mask::kGastonia:       return "Gastonia";
    case dino_species_mask::kUtahraptor:     return "Utahraptor";
    case dino_species_mask::kStyracosaurus:  return "Styracosaurus";
    case dino_species_mask::kIguanodon:      return "Iguanodon";
    case dino_species_mask::kTroodon:        return "Troodon";
    case dino_species_mask::kTriceratops:    return "Triceratops";
    case dino_species_mask::kQuetzalcoatlus: return "Quetzalcoatlus";
    case dino_species_mask::kLambeosaurus:   return "Lambeosaurus";
    case dino_species_mask::kTRex:           return "TRex";
    default:                                 return "";
    }
}

inline std::vector<std::string> decodeOtherDinosMask(std::int32_t mask) {
    std::vector<std::string> names;
    static constexpr std::int32_t kBits[] = {
        dino_species_mask::kGastonia,
        dino_species_mask::kUtahraptor,
        dino_species_mask::kStyracosaurus,
        dino_species_mask::kIguanodon,
        dino_species_mask::kTroodon,
        dino_species_mask::kTriceratops,
        dino_species_mask::kQuetzalcoatlus,
        dino_species_mask::kLambeosaurus,
        dino_species_mask::kTRex,
    };
    for (std::int32_t bit : kBits) {
        if ((mask & bit) != 0) {
            names.emplace_back(speciesNameFromMask(bit));
        }
    }
    return names;
}

inline std::vector<const ContractCatalogEntry*> filterContractsBySpecies(
    const std::vector<ContractCatalogEntry>& catalog,
    std::string_view species) {
    std::vector<const ContractCatalogEntry*> out;
    const std::string target = detail::asciiLower(detail::trimAsciiWhitespace(species));
    if (target.empty()) {
        return out;
    }
    for (const auto& entry : catalog) {
        if (entry.hasParsedTrigger1 &&
            detail::asciiLower(entry.parsedTrigger1.species) == target) {
            out.push_back(&entry);
        }
    }
    return out;
}

inline std::vector<const ContractCatalogEntry*> filterTrophyHunts(
    const std::vector<ContractCatalogEntry>& catalog) {
    std::vector<const ContractCatalogEntry*> out;
    for (const auto& entry : catalog) {
        if (entry.isTrophyHunt) {
            out.push_back(&entry);
        }
    }
    return out;
}

} // namespace pp::app
