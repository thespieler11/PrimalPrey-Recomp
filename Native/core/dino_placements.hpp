#pragma once

#include "core/catalog.hpp"
#include "core/zone.hpp"
#include "core/zone_placements.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp {

// Verified SZoneActor::Init (004DA9E9..004DAB57, Primal Prey 1.0.0.1) species IDs
// stored at SZoneActor+0x1D8 from Section 10 Territory=<species> / Nest=<species> pairs.
enum class DinosaurSpecies : std::uint8_t {
    Unknown = 0u,
    Gastonia = 2u,
    Utahraptor = 3u,
    Styracosaurus = 4u,
    Iguanodon = 5u,
    Troodon = 6u,
    Triceratops = 7u,
    Quetzalcoatlus = 8u,
    Lambeosaurus = 9u,
    TRex = 10u,
};

struct DinosaurActorIdentity {
    DinosaurSpecies species = DinosaurSpecies::Unknown;
    bool isTrophy = false;
    bool isFemale = false;
};

namespace detail {
namespace dino_placements {

inline bool startsWithAscii(std::string_view text, std::string_view prefix) noexcept {
    return text.size() >= prefix.size() &&
           text.compare(0u, prefix.size(), prefix) == 0;
}

inline bool endsWithAscii(std::string_view text, std::string_view suffix) noexcept {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

inline bool isSafeMetadataString(std::string_view text) noexcept {
    return !text.empty() && text.find('\0') == std::string_view::npos;
}

inline std::optional<DinosaurSpecies> speciesFromLowerStem(std::string_view lowerStem) noexcept {
    // Matches canonical Dinosaurs.sss / SZoneActor names (004DA9E9..004DAB57) plus
    // verified binary/corpus spelling aliases normalized at 00478891..00478945
    // ("styrachosaurus" -> "styracosaurus", "t_rex" -> "trex", "iguanadon" -> "iguanodon").
    if (lowerStem == "gastonia") return DinosaurSpecies::Gastonia;
    if (lowerStem == "utahraptor") return DinosaurSpecies::Utahraptor;
    if (lowerStem == "styracosaurus" || lowerStem == "styrachosaurus") {
        return DinosaurSpecies::Styracosaurus;
    }
    if (lowerStem == "iguanodon" || lowerStem == "iguanadon") {
        return DinosaurSpecies::Iguanodon;
    }
    if (lowerStem == "troodon") return DinosaurSpecies::Troodon;
    if (lowerStem == "triceratops") return DinosaurSpecies::Triceratops;
    if (lowerStem == "quetzalcoatlus") return DinosaurSpecies::Quetzalcoatlus;
    if (lowerStem == "lambeosaurus") return DinosaurSpecies::Lambeosaurus;
    if (lowerStem == "trex" || lowerStem == "t_rex") return DinosaurSpecies::TRex;
    return std::nullopt;
}

inline std::optional<DinosaurActorIdentity> parseIdentityFromLowerStem(
    std::string_view lowerStem) noexcept {
    if (lowerStem.empty()) {
        return std::nullopt;
    }
    if (endsWithAscii(lowerStem, "_f_troph")) {
        const std::string_view base = lowerStem.substr(0u, lowerStem.size() - 8u);
        if (const auto sp = speciesFromLowerStem(base); sp.has_value()) {
            return DinosaurActorIdentity{*sp, true, true};
        }
        return std::nullopt;
    }
    if (endsWithAscii(lowerStem, "_m_troph")) {
        const std::string_view base = lowerStem.substr(0u, lowerStem.size() - 8u);
        if (const auto sp = speciesFromLowerStem(base); sp.has_value()) {
            return DinosaurActorIdentity{*sp, true, false};
        }
        return std::nullopt;
    }
    if (const auto sp = speciesFromLowerStem(lowerStem); sp.has_value()) {
        return DinosaurActorIdentity{*sp, false, false};
    }
    return std::nullopt;
}

inline std::optional<std::string> findUniqueFileFinderPath(
    const Catalog& catalog,
    const CatalogRecord& container,
    std::string_view lowerFinderKey) {
    if (container.className != "SCatalogItem" || container.kind != 22u) {
        return std::nullopt;
    }
    std::optional<std::string> resolved;
    for (CatalogId childId : container.children) {
        const auto it = catalog.records.find(childId);
        if (it == catalog.records.end()) {
            continue;
        }
        const CatalogRecord& child = it->second;
        if (child.className != "SFileFinder" || child.strings.size() < 2u) {
            continue;
        }
        if (!isSafeMetadataString(child.strings[0]) || !isSafeMetadataString(child.strings[1])) {
            continue;
        }
        if (zone_placements::toLowerAscii(child.strings[0]) != lowerFinderKey) {
            continue;
        }
        const std::string lowerPath = zone_placements::toLowerAscii(child.strings[1]);
        if (!endsWithAscii(lowerPath, ".ssm")) {
            continue;
        }
        if (resolved.has_value()) {
            if (zone_placements::toLowerAscii(*resolved) != lowerPath) {
                return std::nullopt;
            }
        } else {
            resolved = child.strings[1];
        }
    }
    return resolved;
}

inline std::string makeKind22CompositeKeyLower(const CatalogRecord& rec) {
    if (rec.strings.size() < 3u) {
        return {};
    }
    return zone_placements::toLowerAscii(
        rec.strings[0] + "-" + rec.strings[1] + "-" + rec.strings[2] + "-22-0");
}

inline const CatalogRecord* findUniqueKind22Container(
    const Catalog& catalog,
    std::string_view lowerCategory,
    std::string_view lowerGroup) {
    const CatalogRecord* match = nullptr;
    for (const auto& kv : catalog.records) {
        const CatalogRecord& rec = kv.second;
        if (rec.className != "SCatalogItem" || rec.kind != 22u || rec.strings.size() < 2u) {
            continue;
        }
        if (zone_placements::toLowerAscii(rec.strings[0]) == lowerCategory &&
            zone_placements::toLowerAscii(rec.strings[1]) == lowerGroup) {
            if (match != nullptr) {
                return nullptr;
            }
            match = &rec;
        }
    }
    return match;
}

inline const CatalogRecord* findKind22ContainerByCompositeKey(
    const Catalog& catalog,
    const CatalogRecord& k19Record,
    std::string_view lowerCompositeKey) {
    const CatalogRecord* match = nullptr;
    for (CatalogId depId : k19Record.dependencies) {
        const auto it = catalog.records.find(depId);
        if (it == catalog.records.end()) {
            continue;
        }
        const CatalogRecord& dep = it->second;
        if (dep.className == "SCatalogItem" && dep.kind == 22u &&
            makeKind22CompositeKeyLower(dep) == lowerCompositeKey) {
            if (match != nullptr && match != &dep) {
                return nullptr;
            }
            match = &dep;
        }
    }
    if (match != nullptr) {
        return match;
    }
    for (const auto& kv : catalog.records) {
        const CatalogRecord& rec = kv.second;
        if (rec.className == "SCatalogItem" && rec.kind == 22u &&
            makeKind22CompositeKeyLower(rec) == lowerCompositeKey) {
            if (match != nullptr) {
                return nullptr;
            }
            match = &rec;
        }
    }
    return match;
}

} // namespace dino_placements
} // namespace detail

// Parses a dinosaur species name (Dinosaurs.sss / SZoneActor canonical spelling or
// verified binary/corpus alias such as "Iguanadon", "Styrachosaurus", "t_rex").
inline DinosaurSpecies parseDinosaurSpecies(std::string_view name) {
    if (const auto sp = detail::dino_placements::speciesFromLowerStem(
            detail::zone_placements::toLowerAscii(name));
        sp.has_value()) {
        return *sp;
    }
    return DinosaurSpecies::Unknown;
}

// Canonical Dinosaurs.sss / SZoneActor species name (empty for Unknown).
inline std::string_view dinosaurSpeciesName(DinosaurSpecies species) noexcept {
    switch (species) {
        case DinosaurSpecies::Gastonia: return "Gastonia";
        case DinosaurSpecies::Utahraptor: return "Utahraptor";
        case DinosaurSpecies::Styracosaurus: return "Styracosaurus";
        case DinosaurSpecies::Iguanodon: return "Iguanodon";
        case DinosaurSpecies::Troodon: return "Troodon";
        case DinosaurSpecies::Triceratops: return "Triceratops";
        case DinosaurSpecies::Quetzalcoatlus: return "Quetzalcoatlus";
        case DinosaurSpecies::Lambeosaurus: return "Lambeosaurus";
        case DinosaurSpecies::TRex: return "TRex";
        case DinosaurSpecies::Unknown: break;
    }
    return {};
}

// Verified Missions.sss OtherDinos bitmask bit per species (0 for Unknown).
inline std::uint32_t dinosaurSpeciesMissionBit(DinosaurSpecies species) noexcept {
    switch (species) {
        case DinosaurSpecies::Gastonia: return 1u;
        case DinosaurSpecies::Utahraptor: return 2u;
        case DinosaurSpecies::Styracosaurus: return 4u;
        case DinosaurSpecies::Iguanodon: return 8u;
        case DinosaurSpecies::Troodon: return 16u;
        case DinosaurSpecies::Triceratops: return 32u;
        case DinosaurSpecies::Quetzalcoatlus: return 64u;
        case DinosaurSpecies::Lambeosaurus: return 128u;
        case DinosaurSpecies::TRex: return 256u;
        case DinosaurSpecies::Unknown: break;
    }
    return 0u;
}

// Verified SDinosaur::InitStats (00449F63..00449F86) Size-to-scale conversion:
//   scale = interpolatedSize / 100.0f (divisor at 005C1F64).
// Note: Whether SDinosaur applies an additional engine-wide SSM unit multiplier
// (comparable to CallBox's 16.0f at 0043D95A) is unverified in current traces.
inline std::optional<float> dinosaurScaleFromSize(float interpolatedSize) noexcept {
    if (!std::isfinite(interpolatedSize) || !(interpolatedSize > 0.f)) {
        return std::nullopt;
    }
    const float scale = interpolatedSize / 100.f;
    if (!std::isfinite(scale) || !(scale > 0.f)) {
        return std::nullopt;
    }
    return scale;
}

// Classifies a Section 5 actor name or direct .ssm reference as a dinosaur species
// (live or mounted trophy), excluding PlayerStart, trophy signs, ambient rocks/nests/eggs,
// and non-dinosaur animals (fish, dragonfly).
inline std::optional<DinosaurActorIdentity> parseDinosaurActorIdentity(
    std::string_view actorName) {
    if (actorName.empty() || actorName.find('\0') != std::string_view::npos) {
        return std::nullopt;
    }
    if (actorName.find("PlayerStart") != std::string_view::npos) {
        return std::nullopt;
    }

    if (const auto parsed = detail::zone_placements::parseCatalogCompositeKey(actorName);
        parsed.has_value()) {
        if (parsed->catalogKind != detail::zone_placements::kCatalogModelKind) {
            return std::nullopt;
        }
        const std::string lowerCat = detail::zone_placements::toLowerAscii(parsed->category);
        const std::string lowerItem = detail::zone_placements::toLowerAscii(parsed->itemName);
        if (lowerCat == "ambient" || lowerCat == "dinosaur" || lowerCat == "dinosaurs" ||
            lowerCat == "corpsedinos" || lowerCat == "femaledinos" ||
            lowerCat == "hologramdinos") {
            return detail::dino_placements::parseIdentityFromLowerStem(lowerItem);
        }
        return std::nullopt;
    }

    std::string lower = detail::zone_placements::toLowerAscii(actorName);
    if (detail::dino_placements::startsWithAscii(lower, "file;")) {
        lower.erase(0u, 5u);
    }
    if (!detail::dino_placements::endsWithAscii(lower, ".ssm") || lower.size() <= 4u) {
        return std::nullopt;
    }
    const std::size_t lastSep = lower.find_last_of("/\\");
    const std::size_t stemStart = (lastSep == std::string::npos) ? 0u : (lastSep + 1u);
    const std::size_t stemEnd = lower.size() - 4u;
    if (stemEnd <= stemStart) {
        return std::nullopt;
    }
    const std::string_view lowerStem(lower.data() + stemStart, stemEnd - stemStart);
    return detail::dino_placements::parseIdentityFromLowerStem(lowerStem);
}

// Resolves a live dinosaur species to its Dino.cat SFileFinder .ssm path via
// ModelFiles-Animals--22-0 (kind 22, catalog id=5, children id=7..15 in 1.0.0.1).
inline std::optional<std::string> resolveDinosaurAnimalModel(
    const Catalog& catalog,
    DinosaurSpecies species) {
    const std::string_view canonical = dinosaurSpeciesName(species);
    if (canonical.empty()) {
        return std::nullopt;
    }
    const CatalogRecord* animals =
        detail::dino_placements::findUniqueKind22Container(catalog, "modelfiles", "animals");
    if (animals == nullptr) {
        return std::nullopt;
    }
    return detail::dino_placements::findUniqueFileFinderPath(
        catalog, *animals, detail::zone_placements::toLowerAscii(canonical));
}

inline std::optional<std::string> resolveDinosaurAnimalModel(
    const Catalog& catalog,
    std::string_view speciesName) {
    return resolveDinosaurAnimalModel(catalog, parseDinosaurSpecies(speciesName));
}

// Resolves a mounted dinosaur trophy (species + gender) to its Dino.cat SFileFinder .ssm path
// via ModelFiles-TrophyActors--22-0 (kind 22, catalog id=706, keys "<Species><M|F>") or
// ModelFiles-Trophies--22-0 (kind 22, catalog id=608, keys "ssm:<stem>_{m|f}_troph").
inline std::optional<std::string> resolveDinosaurTrophyModel(
    const Catalog& catalog,
    DinosaurSpecies species,
    bool isFemale) {
    const std::string_view canonical = dinosaurSpeciesName(species);
    if (canonical.empty()) {
        return std::nullopt;
    }
    if (const CatalogRecord* trophyActors =
            detail::dino_placements::findUniqueKind22Container(catalog, "modelfiles", "trophyactors");
        trophyActors != nullptr) {
        const std::string key =
            detail::zone_placements::toLowerAscii(canonical) + (isFemale ? "f" : "m");
        if (auto found = detail::dino_placements::findUniqueFileFinderPath(
                catalog, *trophyActors, key);
            found.has_value()) {
            return found;
        }
    }
    if (const CatalogRecord* trophies =
            detail::dino_placements::findUniqueKind22Container(catalog, "modelfiles", "trophies");
        trophies != nullptr) {
        std::optional<std::string> resolved;
        for (CatalogId childId : trophies->children) {
            const auto it = catalog.records.find(childId);
            if (it == catalog.records.end()) {
                continue;
            }
            const CatalogRecord& child = it->second;
            if (child.className != "SFileFinder" || child.strings.size() < 2u ||
                !detail::dino_placements::isSafeMetadataString(child.strings[0]) ||
                !detail::dino_placements::isSafeMetadataString(child.strings[1])) {
                continue;
            }
            std::string finderKey = detail::zone_placements::toLowerAscii(child.strings[0]);
            if (detail::dino_placements::startsWithAscii(finderKey, "ssm:")) {
                finderKey.erase(0u, 4u);
            }
            const auto id = detail::dino_placements::parseIdentityFromLowerStem(finderKey);
            if (!id.has_value() || !id->isTrophy || id->species != species ||
                id->isFemale != isFemale) {
                continue;
            }
            const std::string lowerPath = detail::zone_placements::toLowerAscii(child.strings[1]);
            if (!detail::dino_placements::endsWithAscii(lowerPath, ".ssm")) {
                continue;
            }
            if (resolved.has_value()) {
                if (detail::zone_placements::toLowerAscii(*resolved) != lowerPath) {
                    return std::nullopt;
                }
            } else {
                resolved = child.strings[1];
            }
        }
        return resolved;
    }
    return std::nullopt;
}

// Resolves a Dino.cat kind-19 composite key (e.g., "Ambient-gastonia_f_troph--19-0" or
// "Ambient-quetzalcoatlus_m_troph--19-0") to its exact SFileFinder .ssm path by pairing
// the kind-19 record's SModelFrame (containerKey, finderKey) against the referenced
// kind-22 container. This avoids treating all 18 siblings of ModelFiles-Trophies--22-0
// as ambiguous candidates.
inline std::optional<std::string> resolveDinosaurCatalogKind19Model(
    const Catalog& catalog,
    std::string_view compositeKey) {
    const auto parsed = detail::zone_placements::parseCatalogCompositeKey(compositeKey);
    if (!parsed.has_value() || parsed->catalogKind != detail::zone_placements::kCatalogModelKind) {
        return std::nullopt;
    }
    const std::string lowerCat = detail::zone_placements::toLowerAscii(parsed->category);
    const std::string lowerItem = detail::zone_placements::toLowerAscii(parsed->itemName);
    const std::string lowerSub = detail::zone_placements::toLowerAscii(parsed->subdir);

    const CatalogRecord* k19 = nullptr;
    for (const auto& kv : catalog.records) {
        const CatalogRecord& rec = kv.second;
        if (rec.className != "SCatalogItem" || rec.kind != 19u || rec.strings.size() < 3u) {
            continue;
        }
        if (detail::zone_placements::toLowerAscii(rec.strings[0]) == lowerCat &&
            detail::zone_placements::toLowerAscii(rec.strings[1]) == lowerItem &&
            detail::zone_placements::toLowerAscii(rec.strings[2]) == lowerSub) {
            if (k19 != nullptr) {
                return std::nullopt;
            }
            k19 = &rec;
        }
    }
    if (k19 == nullptr) {
        return std::nullopt;
    }

    std::optional<std::string> resolved;
    for (CatalogId childId : k19->children) {
        const auto it = catalog.records.find(childId);
        if (it == catalog.records.end()) {
            continue;
        }
        const CatalogRecord& frame = it->second;
        if (frame.className != "SModelFrame" || frame.strings.size() < 2u ||
            !detail::dino_placements::isSafeMetadataString(frame.strings[0]) ||
            !detail::dino_placements::isSafeMetadataString(frame.strings[1])) {
            continue;
        }
        const std::string lowerContainer = detail::zone_placements::toLowerAscii(frame.strings[0]);
        const std::string lowerFinder = detail::zone_placements::toLowerAscii(frame.strings[1]);
        const CatalogRecord* k22 =
            detail::dino_placements::findKind22ContainerByCompositeKey(catalog, *k19, lowerContainer);
        if (k22 == nullptr) {
            continue;
        }
        const auto path =
            detail::dino_placements::findUniqueFileFinderPath(catalog, *k22, lowerFinder);
        if (!path.has_value()) {
            continue;
        }
        if (resolved.has_value()) {
            if (detail::zone_placements::toLowerAscii(*resolved) !=
                detail::zone_placements::toLowerAscii(*path)) {
                return std::nullopt;
            }
        } else {
            resolved = *path;
        }
    }
    return resolved;
}

// Decodes authored dinosaur placements present in ZoneMap Section 5 without inventing
// hunt-zone spawns from Section 10 territory/nest polygons.
//
// Verified scope (Primal Prey 1.0.0.1):
//   - trophy_gallery.ZON Section 5 (actors A01..A18): emits all 18 authored mounted
//     dinosaur trophy placements (9 species x female/male) with kind = "dinosaur",
//     exact actor (x, y, z) position (00478BD2..00478BE6), exact yawRadians from
//     actor.fields[2] (parser +0x18, converted to degrees via 57.2957802 at 00478BFB),
//     scale = 1.0f (TrophyRoom 00478666 ignores actor+0x1C for mounted trophies and spawns
//     them at unit scale; 12 of 18 trophy actors store exact 0x3F800000 x3 in tail29[0..11]
//     and 6 Z-rotated trophy actors [A04, A05, A07, A08, A09, A14] store 0x3F7FFFFF,
//     0x3F7FFFFF, 0x3F800000 from binary32 matrix-to-TRS decomposition, canonicalized to
//     1.0f by decodeZoneActorTails while preserving rawScale/rawScaleBits), and skin = ""
//     (each *_troph.SSM embeds its single gender-specific texture set).
//     Note: in runtime gameplay, 00478666 gates spawning each trophy on the hunter's
//     saved trophy roster and clears bit 0x80 on actor+0x22.
//   - When catalog != nullptr, each kind-19 actor key is resolved through Dino.cat
//     (SModelFrame -> kind-22 SFileFinder) to its unambiguous .ssm path
//     (e.g. "models\\animals\\gastonia_f_troph.SSM") so downstream placed-model assembly
//     does not collide with sibling entries in ModelFiles-Trophies--22-0.
//   - cretaceous13.zon / cretaceous24.zon Section 5 contain 0 dinosaur actors (only
//     PlayerStart + 27 ambient props). Live hunt dinosaurs are spawned dynamically at
//     runtime from Section 10 Territory/Nest polygons (SZoneActor::Init 004DA611) by
//     SAnimalWorld / SAnimalHerd / SDinosaur; ZoneMap does not yet retain Section 10
//     pairs/vertices and the 1.0.0.1 herd placement/sampling/scale-multiplier logic is
//     not yet traced, so hunt zones return 0 placements here rather than invented points.
inline std::vector<ZonePlacement> dinoPlacements(
    const ZoneMap& map,
    const Catalog* catalog = nullptr) {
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

        const auto identity = parseDinosaurActorIdentity(actor.name);
        if (!identity.has_value()) {
            continue;
        }

        std::string modelRef = actor.name;
        if (catalog != nullptr) {
            if (auto k19Path = resolveDinosaurCatalogKind19Model(*catalog, actor.name);
                k19Path.has_value()) {
                modelRef = std::move(*k19Path);
            } else if (identity->isTrophy) {
                if (auto trophyPath =
                        resolveDinosaurTrophyModel(*catalog, identity->species, identity->isFemale);
                    trophyPath.has_value()) {
                    modelRef = std::move(*trophyPath);
                }
            } else if (auto animalPath = resolveDinosaurAnimalModel(*catalog, identity->species);
                       animalPath.has_value()) {
                modelRef = std::move(*animalPath);
            }
        }

        ZonePlacement placement{};
        placement.model = std::move(modelRef);
        placement.skin.clear();
        placement.kind = "dinosaur";
        placement.x = actor.position.x;
        placement.y = actor.position.y;
        placement.z = actor.position.z;
        placement.yawRadians = (actor.fields[2] == 0.f) ? 0.f : actor.fields[2];
        placement.scale = 1.f;
        out.push_back(std::move(placement));
    }

    return out;
}

inline std::vector<ZonePlacement> dinoPlacements(
    const ZoneMap& map,
    const Catalog& catalog) {
    return dinoPlacements(map, &catalog);
}

} // namespace pp
