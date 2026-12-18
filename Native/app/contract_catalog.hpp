#pragma once

#include "app/game_state_router.hpp"
#include "core/sss.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace pp::app {

// Contract catalog built from Missions.sss for deterministic MainMenu -> ContractBriefing
// selection in the M5 playable app shell.

struct ContractCatalogEntry {
    ContractSelection selection{};
    std::string description;
    std::string dinoDescription;
    std::string timeOfDay = "12:00";
    std::string trigger1;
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

inline std::int32_t valueToInt32(const pp::sss::Value& v, std::int32_t fallback = 0) noexcept {
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return static_cast<std::int32_t>(*i);
    }
    if (const auto* d = std::get_if<double>(&v)) {
        return static_cast<std::int32_t>(*d);
    }
    if (const auto* s = std::get_if<std::string>(&v)) {
        char* end = nullptr;
        const long parsed = std::strtol(s->c_str(), &end, 10);
        if (end != s->c_str()) {
            return static_cast<std::int32_t>(parsed);
        }
    }
    return fallback;
}

inline bool valueToYesNo(const pp::sss::Value& v, bool fallback = false) {
    if (const auto* b = std::get_if<bool>(&v)) {
        return *b;
    }
    const std::string lower = asciiLower(valueToString(v));
    if (lower == "yes" || lower == "true" || lower == "1") {
        return true;
    }
    if (lower == "no" || lower == "false" || lower == "0") {
        return false;
    }
    return fallback;
}

inline std::string objectBaseId(std::string_view rawName) {
    const std::size_t colon = rawName.find(':');
    return std::string(colon == std::string_view::npos ? rawName : rawName.substr(0, colon));
}

} // namespace detail

inline std::vector<ContractCatalogEntry> buildContractCatalog(
    const pp::sss::Document& doc,
    const ContractCatalogOptions& options = ContractCatalogOptions{}) {
    std::vector<ContractCatalogEntry> out;
    out.reserve(doc.objects().size());

    std::int32_t nextIndex = 0;
    for (const auto& obj : doc.objects()) {
        if (obj.name.empty()) {
            continue;
        }
        const std::string id = detail::objectBaseId(obj.name);
        const std::string idLower = detail::asciiLower(id);
        if (!options.includeBaseTemplate && idLower == "mission") {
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
                const std::string val = detail::valueToString(field.value);
                if (!val.empty()) {
                    entry.selection.title = val;
                }
            } else if (key == "mapname") {
                const std::string val = detail::valueToString(field.value);
                if (!val.empty()) {
                    entry.selection.zoneFile = val;
                }
            } else if (key == "desc") {
                entry.description = detail::valueToString(field.value);
            } else if (key == "dinodesc") {
                entry.dinoDescription = detail::valueToString(field.value);
            } else if (key == "timeofday") {
                const std::string val = detail::valueToString(field.value);
                if (!val.empty()) {
                    entry.timeOfDay = val;
                }
            } else if (key == "trigger1") {
                entry.trigger1 = detail::valueToString(field.value);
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
        entry.selection.missionIndex = nextIndex++;
        out.push_back(std::move(entry));
    }
    return out;
}

inline bool loadContractCatalogFile(
    const std::filesystem::path& missionsPath,
    std::vector<ContractCatalogEntry>& outEntries,
    const ContractCatalogOptions& options = ContractCatalogOptions{}) {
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
    for (const auto& entry : catalog) {
        if (entry.selection.contractId == contractId) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace pp::app
