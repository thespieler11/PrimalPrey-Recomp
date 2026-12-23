#pragma once

#include "core/zone.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pp {

// Authored world-space object placement decoded from supplied ZoneMap (.zon) data.
//
// Current evidence and scope boundaries (Primal Prey 1.0.0.1, ZoneMap):
//   - Section 5 (ZoneMap::actors): emits only authored non-PlayerStart actors carrying
//     an explicit 3D model reference (Dino.cat kind-19 composite key such as
//     "Ambient-Haystack_rock--19-0" or a direct ".ssm" reference). Coordinates are raw
//     map units in terrain (X, Y, Z) order from ZoneMap::Actor::position with no
//     invented ground snapping.
//   - yawRadians: taken from ZoneMap::Actor::fields[2] (file displacement +0x14, parser
//     +0x18), which holds the authored [-pi, +pi] radian heading on rotated hunt props
//     in cretaceous13/24.zon while fields[0] and fields[1] are ~0. Sign convention and
//     the 1.0.0.1 SZoneActor / SD3D6Parser runtime consumer of +0x10/+0x14/+0x18 remain
//     unverified (SPlayerStart at 00478F2C reads parser +0x14 = fields[1]).
//   - scale: set to neutral 1.0f because ZoneMap::ZoneMap skips the 29-byte Section 5
//     actor tail (Native/core/zone.cpp). In 1.0.0.1, ZonLoad_Sec05_Actors (00531DB5..00531E09)
//     stores tail29[0..3] at actor+0x1C and skips tail29[4..11]; SEggs (00478586) and static
//     Section 5 prop instantiation (004F85C8 -> obj+0x48) consume actor+0x1C as uniform scale,
//     whereas TrophyRoom (00478666) spawns mounted gallery trophies at unit scale without
//     reading actor+0x1C. Callers with raw .zon bytes should use decodeZoneActorTails /
//     decodeZonePropPlacements in core/vegetation.hpp to recover verified tail29 scale.
//   - skin: left empty ("") because Section 5 stores no skin override string; model
//     skins live in .ssm Model::groupskins and Dinosaurs.sss overrides.
//   - Section 7 (records7): ambient sound emitters (Dino.cat kind 20); not visual models.
//   - Section 10 (areas): territory/nest/food/visibility polygons for runtime AI/mission
//     spawning (coordinates and key-value pairs are skipped by ZoneMap). No dinosaur
//     placements are invented from territory polygons.
//   - Sections 12 & 13 (placementNames / placements): procedural scatter region tables
//     for trees/foliage/props (coordinates, 15B/58B region fields, and 004F6B80 scatter
//     rules are not stored in ZoneMap). No tree or prop placements are invented.
struct ZonePlacement {
    std::string model;
    std::string skin;
    std::string kind;
    float x = 0.f;
    float y = 0.f;
    float z = 0.f;
    float yawRadians = 0.f;
    float scale = 1.f;
};

namespace detail {
namespace zone_placements {

constexpr std::uint32_t kCatalogModelKind = 19u;

struct ParsedCatalogKey {
    std::string_view category;
    std::string_view itemName;
    std::string_view subdir;
    std::uint32_t catalogKind = 0u;
    std::uint32_t subIndex = 0u;
};

inline std::string toLowerAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        if (ch >= 'A' && ch <= 'Z') {
            out.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

inline std::optional<std::uint32_t> parseUnsignedDecimal(std::string_view text) noexcept {
    if (text.empty()) {
        return std::nullopt;
    }
    std::uint64_t value = 0u;
    for (char ch : text) {
        if (ch < '0' || ch > '9') {
            return std::nullopt;
        }
        value = value * 10u + static_cast<std::uint64_t>(ch - '0');
        if (value > 0xFFFFFFFFull) {
            return std::nullopt;
        }
    }
    return static_cast<std::uint32_t>(value);
}

// Parses Dino.cat composite keys of the form "<Category>-<ItemName>-<Subdir>-<Kind>-<Idx>".
inline std::optional<ParsedCatalogKey> parseCatalogCompositeKey(std::string_view name) noexcept {
    const std::size_t lastDash = name.rfind('-');
    if (lastDash == std::string_view::npos || lastDash == 0u) {
        return std::nullopt;
    }
    const auto subIndex = parseUnsignedDecimal(name.substr(lastDash + 1u));
    if (!subIndex.has_value()) {
        return std::nullopt;
    }
    const std::size_t kindDash = name.rfind('-', lastDash - 1u);
    if (kindDash == std::string_view::npos || kindDash == 0u) {
        return std::nullopt;
    }
    const auto catalogKind = parseUnsignedDecimal(
        name.substr(kindDash + 1u, lastDash - kindDash - 1u));
    if (!catalogKind.has_value()) {
        return std::nullopt;
    }
    const std::size_t subDash = name.rfind('-', kindDash - 1u);
    if (subDash == std::string_view::npos || subDash == 0u) {
        return std::nullopt;
    }
    const std::string_view prefix = name.substr(0u, subDash);
    const std::size_t firstDash = prefix.find('-');
    if (firstDash == std::string_view::npos || firstDash == 0u ||
        firstDash + 1u >= prefix.size()) {
        return std::nullopt;
    }
    ParsedCatalogKey parsed{};
    parsed.category = prefix.substr(0u, firstDash);
    parsed.itemName = prefix.substr(firstDash + 1u);
    parsed.subdir = name.substr(subDash + 1u, kindDash - subDash - 1u);
    parsed.catalogKind = *catalogKind;
    parsed.subIndex = *subIndex;
    return parsed;
}

inline std::string classifyCatalogKind19(std::string_view category) {
    const std::string lower = toLowerAscii(category);
    if (lower == "dinosaur" || lower == "dinosaurs" ||
        lower == "corpsedinos" || lower == "femaledinos" ||
        lower == "hologramdinos") {
        return "dinosaur";
    }
    if (lower == "seasonalmodels" || lower == "trees" || lower == "tree" ||
        lower == "foliage" || lower == "plants" || lower == "vegetation") {
        return "tree";
    }
    return "prop";
}

inline bool isKnownDinosaurStem(std::string_view lowerStem) noexcept {
    return lowerStem == "gastonia" ||
           lowerStem == "utahraptor" ||
           lowerStem == "styracosaurus" ||
           lowerStem == "iguanodon" ||
           lowerStem == "troodon" ||
           lowerStem == "triceratops" ||
           lowerStem == "quetzalcoatlus" ||
           lowerStem == "lambeosaurus" ||
           lowerStem == "t_rex" ||
           lowerStem == "trex";
}

inline std::optional<std::string> classifyDirectSsmReference(std::string_view name) {
    std::string lower = toLowerAscii(name);
    if (lower.size() >= 5u && lower.compare(0u, 5u, "file;") == 0) {
        lower.erase(0u, 5u);
    }
    if (lower.size() <= 4u || lower.compare(lower.size() - 4u, 4u, ".ssm") != 0) {
        return std::nullopt;
    }
    const std::size_t lastSep = lower.find_last_of("/\\");
    const std::size_t stemStart = (lastSep == std::string::npos) ? 0u : (lastSep + 1u);
    const std::size_t stemEnd = lower.size() - 4u;
    if (stemEnd <= stemStart) {
        return std::nullopt;
    }

    // Inspect directory segments first so path structure classifies animals vs trees cleanly.
    std::size_t pos = 0u;
    while (lastSep != std::string::npos && pos < lastSep) {
        const std::size_t nextSep = lower.find_first_of("/\\", pos);
        const std::size_t segEnd = (nextSep == std::string::npos || nextSep > lastSep) ? lastSep : nextSep;
        const std::string_view seg(lower.data() + pos, segEnd - pos);
        if (seg == "animals" || seg == "dinosaur" || seg == "dinosaurs" ||
            seg == "corpsedinos" || seg == "femaledinos" || seg == "hologramdinos") {
            return std::string("dinosaur");
        }
        if (seg == "trees" || seg == "tree" || seg == "foliage" ||
            seg == "plants" || seg == "vegetation" || seg == "seasonalmodels") {
            return std::string("tree");
        }
        if (nextSep == std::string::npos || nextSep >= lastSep) {
            break;
        }
        pos = nextSep + 1u;
    }

    const std::string_view stem(lower.data() + stemStart, stemEnd - stemStart);
    if (isKnownDinosaurStem(stem)) {
        return std::string("dinosaur");
    }
    return std::string("prop");
}

} // namespace zone_placements
} // namespace detail

// Decodes authored object placements present in ZoneMap without inventing placements.
inline std::vector<ZonePlacement> zonePlacements(const ZoneMap& map) {
    std::vector<ZonePlacement> out;
    out.reserve(map.actors.size());

    for (const auto& actor : map.actors) {
        require(actor.name.find('\0') == std::string::npos,
                "embedded NUL in zone actor name");
        require(std::isfinite(actor.position.x) &&
                    std::isfinite(actor.position.y) &&
                    std::isfinite(actor.position.z),
                "non-finite zone actor position");
        require(std::isfinite(actor.fields[0]) &&
                    std::isfinite(actor.fields[1]) &&
                    std::isfinite(actor.fields[2]),
                "non-finite zone actor fields");

        if (actor.name.empty()) {
            continue;
        }
        // 00478EBE: PlayerStart actors are player spawn markers (SPlayerStart), not world objects.
        if (actor.name.find("PlayerStart") != std::string::npos) {
            continue;
        }

        std::string kind;
        if (const auto parsed = detail::zone_placements::parseCatalogCompositeKey(actor.name);
            parsed.has_value()) {
            if (parsed->catalogKind != detail::zone_placements::kCatalogModelKind) {
                continue;
            }
            kind = detail::zone_placements::classifyCatalogKind19(parsed->category);
        } else if (const auto ssmKind = detail::zone_placements::classifyDirectSsmReference(actor.name);
                   ssmKind.has_value()) {
            kind = *ssmKind;
        } else {
            // Unrecognized non-model marker (e.g. dynamic slot/trigger); do not invent a model.
            continue;
        }

        ZonePlacement placement{};
        placement.model = actor.name;
        placement.skin.clear();
        placement.kind = std::move(kind);
        placement.x = actor.position.x;
        placement.y = actor.position.y;
        placement.z = actor.position.z;
        placement.yawRadians = (actor.fields[2] == 0.f) ? 0.f : actor.fields[2];
        placement.scale = 1.f;
        out.push_back(std::move(placement));
    }

    return out;
}

} // namespace pp
