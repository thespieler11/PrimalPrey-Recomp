#pragma once

#include "visuals/impact_fx.hpp"
#include "visuals/water_anim.hpp"
#include "visuals/weather_sky.hpp"

#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace pp::visuals {

// Clean-room registries connecting corpus STX textures & SSM models to the
// existing material tag cache (weather_sky.hpp), floating flora / water rules
// (water_anim.hpp), and impact FX resolver (impact_fx.hpp).
//
// Asset names verified against Primal Prey 1.0.0.1 corpus STX/SSM archives:
//   - Terrain/ground: 0001-Dt_bark.stx .. 0029-white_marble2.stx
//   - Decals:         0030-Blood.stx .. 0033-bullet_entry_wound.stx
//   - Particles:      0047-Blood.stx .. 0054-Water.stx
//   - Water surfaces: 0095-swamp_water.stx, 0096-water.stx
//   - Ambient fauna:  0097-dragonfly_body.stx .. 0100-fish_a.stx
//   - Dino skins:     0101-gas_c_body.stx .. 0169-uta_m_head_a.stx
//   - Flora/aquatic:  0193-araucaria.stx .. 0213-seaweed02.stx
//   - Props/gallery:  0285-Fallen_log.stx .. 0307-sign_uta.stx

namespace detail {

// Strips optional "file;" prefix, directory path, file extension, and leading
// numeric archive prefix (e.g. "file;0205-Lilly_pad.stx" -> "Lilly_pad").
inline std::string_view stripAssetStemAndPrefix(std::string_view input) noexcept {
    if (input.size() >= 5u &&
        (input[0] == 'f' || input[0] == 'F') &&
        (input[1] == 'i' || input[1] == 'I') &&
        (input[2] == 'l' || input[2] == 'L') &&
        (input[3] == 'e' || input[3] == 'E') &&
        input[4] == ';') {
        input.remove_prefix(5u);
    }
    const std::size_t slash = input.find_last_of("/\\");
    if (slash != std::string_view::npos) {
        input = input.substr(slash + 1);
    }
    if (input.size() >= 5u &&
        (input[0] == 'f' || input[0] == 'F') &&
        (input[1] == 'i' || input[1] == 'I') &&
        (input[2] == 'l' || input[2] == 'L') &&
        (input[3] == 'e' || input[3] == 'E') &&
        input[4] == ';') {
        input.remove_prefix(5u);
    }
    const std::size_t dot = input.rfind('.');
    if (dot != std::string_view::npos) {
        input = input.substr(0, dot);
    }
    if (input.size() > 5 && input[4] == '-' &&
        std::isdigit(static_cast<unsigned char>(input[0])) &&
        std::isdigit(static_cast<unsigned char>(input[1])) &&
        std::isdigit(static_cast<unsigned char>(input[2])) &&
        std::isdigit(static_cast<unsigned char>(input[3]))) {
        input = input.substr(5);
    }
    return input;
}

} // namespace detail

// ---------------------------------------------------------------------------
// 1. Flora / Vegetation / Aquatic material classification
// ---------------------------------------------------------------------------

enum class FloraRenderClass : std::uint8_t {
    Bark = 0,
    Branches = 1,
    Todite = 2,
    AlphaProp = 3,
    FloatingWaterPlant = 4,
    UnderwaterCoral = 5,
    UnderwaterSeaweed = 6,
};

inline constexpr std::string_view floraRenderClassKey(FloraRenderClass cls) noexcept {
    switch (cls) {
        case FloraRenderClass::Bark:               return "bark";
        case FloraRenderClass::Branches:           return "branches";
        case FloraRenderClass::Todite:             return "todite";
        case FloraRenderClass::AlphaProp:          return "alpha_prop";
        case FloraRenderClass::FloatingWaterPlant: return "floating_water_plant";
        case FloraRenderClass::UnderwaterCoral:    return "underwater_coral";
        case FloraRenderClass::UnderwaterSeaweed:  return "underwater_seaweed";
    }
    return "branches";
}

inline constexpr std::string_view floraMaterialTagStem(FloraRenderClass cls) noexcept {
    switch (cls) {
        case FloraRenderClass::Bark:               return "bark";
        case FloraRenderClass::Branches:           return "branches";
        case FloraRenderClass::Todite:             return "todite";
        case FloraRenderClass::AlphaProp:          return "alpha";
        case FloraRenderClass::FloatingWaterPlant: return "alpha";
        case FloraRenderClass::UnderwaterCoral:    return "alpha";
        case FloraRenderClass::UnderwaterSeaweed:  return "alpha";
    }
    return "branches";
}

struct FloraAssetRule {
    std::string_view stem;
    FloraRenderClass renderClass;
    bool isFloating;
    bool isUnderwater;
};

inline constexpr std::array<FloraAssetRule, 21> kStockFloraAssetRules = {{
    {"araucaria",         FloraRenderClass::Branches,           false, false},
    {"araucaria_bark",    FloraRenderClass::Bark,               false, false},
    {"conifer",           FloraRenderClass::Branches,           false, false},
    {"conifer_bark",      FloraRenderClass::Bark,               false, false},
    {"conifer_cone",      FloraRenderClass::Bark,               false, false},
    {"coral_cluster",     FloraRenderClass::UnderwaterCoral,    false, true},
    {"coral_fan",         FloraRenderClass::UnderwaterCoral,    false, true},
    {"coral_red",         FloraRenderClass::UnderwaterCoral,    false, true},
    {"cycad",             FloraRenderClass::Branches,           false, false},
    {"cycad_bark",        FloraRenderClass::Bark,               false, false},
    {"equisite",          FloraRenderClass::Branches,           false, false},
    {"Lilly_Blossom",     FloraRenderClass::FloatingWaterPlant, true,  false},
    {"Lilly_pad",         FloraRenderClass::FloatingWaterPlant, true,  false},
    {"metasequoia",       FloraRenderClass::Branches,           false, false},
    {"metasequoia_bark",  FloraRenderClass::Bark,               false, false},
    {"metatest",          FloraRenderClass::Branches,           false, false},
    {"Mollusk_shell",     FloraRenderClass::AlphaProp,          false, true},
    {"sabal",             FloraRenderClass::Branches,           false, false},
    {"todite",            FloraRenderClass::Todite,             false, false},
    {"seaweed01",         FloraRenderClass::UnderwaterSeaweed,  false, true},
    {"seaweed02",         FloraRenderClass::UnderwaterSeaweed,  false, true},
}};

inline const FloraAssetRule* resolveFloraAssetRule(std::string_view stemOrPath) noexcept {
    std::string want = detail::toLowerAscii(detail::stripAssetStemAndPrefix(stemOrPath));
    if (want == "lily_pad") {
        want = "lilly_pad";
    } else if (want == "lily_blossom") {
        want = "lilly_blossom";
    }
    for (const auto& rule : kStockFloraAssetRules) {
        if (detail::toLowerAscii(rule.stem) == want) {
            return &rule;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// 2. Water & Terrain surface texture classification
// ---------------------------------------------------------------------------

enum class WaterSurfaceKind : std::uint8_t {
    None = 0,
    OpenWater = 1,
    SwampWater = 2,
};

inline constexpr std::string_view kStockOpenWaterTextureStem = "water";        // 0096-water.stx
inline constexpr std::string_view kStockSwampWaterTextureStem = "swamp_water"; // 0095-swamp_water.stx

inline WaterSurfaceKind classifyWaterSurfaceStem(std::string_view stemOrPath) noexcept {
    const std::string want = detail::toLowerAscii(detail::stripAssetStemAndPrefix(stemOrPath));
    if (want == "water") {
        return WaterSurfaceKind::OpenWater;
    }
    if (want == "swamp_water") {
        return WaterSurfaceKind::SwampWater;
    }
    return WaterSurfaceKind::None;
}

enum class TerrainSurfaceClass : std::uint8_t {
    Detail = 0,
    Dirt = 1,
    Forest = 2,
    Sand = 3,
    Swamp = 4,
    Rock = 5,
    Lava = 6,
    Marble = 7,
    Glass = 8,
    Structure = 9,
    Transparent = 10,
};

struct TerrainSurfaceRule {
    std::string_view stem;
    TerrainSurfaceClass terrainClass;
    ImpactSurfaceKind impactSurface;
};

inline constexpr std::array<TerrainSurfaceRule, 29> kStockTerrainSurfaceRules = {{
    {"Dt_bark",        TerrainSurfaceClass::Detail,      ImpactSurfaceKind::Wood},
    {"Dt_ground",      TerrainSurfaceClass::Detail,      ImpactSurfaceKind::Dirt},
    {"alternate_tile", TerrainSurfaceClass::Marble,      ImpactSurfaceKind::Generic},
    {"basic_weave",    TerrainSurfaceClass::Structure,   ImpactSurfaceKind::Generic},
    {"cracked_mud",    TerrainSurfaceClass::Dirt,        ImpactSurfaceKind::Dirt},
    {"cracked_mud2",   TerrainSurfaceClass::Dirt,        ImpactSurfaceKind::Dirt},
    {"Dirt",           TerrainSurfaceClass::Dirt,        ImpactSurfaceKind::Dirt},
    {"Dirt2",          TerrainSurfaceClass::Dirt,        ImpactSurfaceKind::Dirt},
    {"forest",         TerrainSurfaceClass::Forest,      ImpactSurfaceKind::Dirt},
    {"forest2",        TerrainSurfaceClass::Forest,      ImpactSurfaceKind::Dirt},
    {"glass_fence",    TerrainSurfaceClass::Glass,       ImpactSurfaceKind::Generic},
    {"granite_tile",   TerrainSurfaceClass::Marble,      ImpactSurfaceKind::Generic},
    {"igneous rock2",  TerrainSurfaceClass::Rock,        ImpactSurfaceKind::Generic},
    {"igneous_rock",   TerrainSurfaceClass::Rock,        ImpactSurfaceKind::Generic},
    {"kiosk_pedestal", TerrainSurfaceClass::Structure,   ImpactSurfaceKind::Generic},
    {"Lava",           TerrainSurfaceClass::Lava,        ImpactSurfaceKind::Generic},
    {"marble_floor",   TerrainSurfaceClass::Marble,      ImpactSurfaceKind::Generic},
    {"pedistal",       TerrainSurfaceClass::Structure,   ImpactSurfaceKind::Generic},
    {"quicksand",      TerrainSurfaceClass::Sand,        ImpactSurfaceKind::Dirt},
    {"quicksand2",     TerrainSurfaceClass::Sand,        ImpactSurfaceKind::Dirt},
    {"sand",           TerrainSurfaceClass::Sand,        ImpactSurfaceKind::Dirt},
    {"sand2",          TerrainSurfaceClass::Sand,        ImpactSurfaceKind::Dirt},
    {"swamp_muck",     TerrainSurfaceClass::Swamp,       ImpactSurfaceKind::Dirt},
    {"swamp_muck2",    TerrainSurfaceClass::Swamp,       ImpactSurfaceKind::Dirt},
    {"transparent",    TerrainSurfaceClass::Transparent, ImpactSurfaceKind::Generic},
    {"wall_sides",     TerrainSurfaceClass::Structure,   ImpactSurfaceKind::Generic},
    {"wall_tops",      TerrainSurfaceClass::Structure,   ImpactSurfaceKind::Generic},
    {"white_marble",   TerrainSurfaceClass::Marble,      ImpactSurfaceKind::Generic},
    {"white_marble2",  TerrainSurfaceClass::Marble,      ImpactSurfaceKind::Generic},
}};

inline const TerrainSurfaceRule* resolveTerrainSurfaceRule(std::string_view stemOrPath) noexcept {
    std::string want = detail::toLowerAscii(detail::stripAssetStemAndPrefix(stemOrPath));
    if (want == "igneous rock") {
        want = "igneous_rock";
    } else if (want == "igneous_rock2") {
        want = "igneous rock2";
    } else if (want == "kiosk_pedastal") {
        want = "kiosk_pedestal";
    } else if (want == "pedestal") {
        want = "pedistal";
    }
    for (const auto& rule : kStockTerrainSurfaceRules) {
        if (detail::toLowerAscii(rule.stem) == want) {
            return &rule;
        }
    }
    return nullptr;
}

// Convenience wrapper connecting terrain texture stems directly to ImpactSurfaceKind
// (defaults to ImpactSurfaceKind::Generic when the stem is unrecognized).
inline ImpactSurfaceKind resolveImpactSurfaceFromTerrainStem(std::string_view stemOrPath) noexcept {
    if (const TerrainSurfaceRule* rule = resolveTerrainSurfaceRule(stemOrPath)) {
        return rule->impactSurface;
    }
    return ImpactSurfaceKind::Generic;
}

// ---------------------------------------------------------------------------
// 3. Stock impact decal & particle sprite texture registries (0030..0033, 0047..0054)
// ---------------------------------------------------------------------------

inline constexpr std::string_view kStockDecalBloodTextureStem = "Blood";                   // 0030-Blood.stx
inline constexpr std::string_view kStockDecalBulletGeneralTextureStem = "bullet hole general"; // 0031-bullet hole general.stx
inline constexpr std::string_view kStockDecalBulletGroundTextureStem = "bullet hole ground";   // 0032-bullet hole ground.stx
inline constexpr std::string_view kStockDecalBulletEntryWoundTextureStem = "bullet_entry_wound"; // 0033-bullet_entry_wound.stx

inline constexpr std::array<std::string_view, 4> kStockImpactDecalTextureStems = {
    kStockDecalBloodTextureStem,
    kStockDecalBulletGeneralTextureStem,
    kStockDecalBulletGroundTextureStem,
    kStockDecalBulletEntryWoundTextureStem,
};

inline constexpr std::string_view resolveImpactDecalTextureStem(ImpactSurfaceKind surface,
                                                                bool isEntryWound = false) noexcept {
    switch (surface) {
        case ImpactSurfaceKind::Water:
            return {};
        case ImpactSurfaceKind::Animal:
            return isEntryWound ? kStockDecalBulletEntryWoundTextureStem : kStockDecalBloodTextureStem;
        case ImpactSurfaceKind::Dirt:
            return kStockDecalBulletGroundTextureStem;
        case ImpactSurfaceKind::Wood:
        case ImpactSurfaceKind::Branch:
        case ImpactSurfaceKind::Generic:
            return kStockDecalBulletGeneralTextureStem;
    }
    return kStockDecalBulletGeneralTextureStem;
}

inline constexpr std::array<std::string_view, 8> kStockParticleTextureStems = {
    "Blood",    // 0047-Blood.stx
    "Dirt",     // 0048-Dirt.stx
    "Electron", // 0049-Electron.stx
    "Rail",     // 0050-Rail.stx
    "Rain01",   // 0051-Rain01.stx
    "Shrink",   // 0052-Shrink.stx
    "Sonic",    // 0053-Sonic.stx
    "Water",    // 0054-Water.stx
};

inline std::string_view resolveParticleTextureStem(std::string_view key) noexcept {
    const std::string low = detail::toLowerAscii(detail::stripAssetStemAndPrefix(key));
    if (low == "blood" || low == "animal" || low == "dinobloodspray") {
        return kStockParticleTextureStems[0];
    }
    if (low == "dirt" || low == "dust" || low == "mud") {
        return kStockParticleTextureStems[1];
    }
    if (low == "electron" || low == "electro" || low == "shock" || low == "electric") {
        return kStockParticleTextureStems[2];
    }
    if (low == "rail" || low == "railgun") {
        return kStockParticleTextureStems[3];
    }
    if (low == "rain01" || low == "rain") {
        return kStockParticleTextureStems[4];
    }
    if (low == "shrink" || low == "shrinkray") {
        return kStockParticleTextureStems[5];
    }
    if (low == "sonic" || low == "sonicgun") {
        return kStockParticleTextureStems[6];
    }
    if (low == "water" || low == "splash") {
        return kStockParticleTextureStems[7];
    }
    return {};
}

// ---------------------------------------------------------------------------
// 4. Dinosaur species skin prefix resolver (0101..0169)
// ---------------------------------------------------------------------------

struct DinoSkinPrefixEntry {
    std::string_view species;
    std::string_view prefix;
    bool hasCorpseVariant;
};

inline constexpr std::array<DinoSkinPrefixEntry, 9> kStockDinoSkinPrefixes = {{
    {"gastonia",       "gas",  true},
    {"iguanodon",      "igu",  true},
    {"lambeosaurus",   "lam",  true},
    {"quetzalcoatlus", "que",  false},
    {"styracosaurus",  "sty",  true},
    {"t_rex",          "trex", false},
    {"triceratops",    "tri",  false},
    {"troodon",        "tro",  false},
    {"utahraptor",     "uta",  true},
}};

inline const DinoSkinPrefixEntry* resolveDinoSkinPrefix(std::string_view speciesOrAlias) noexcept {
    const std::string low = detail::toLowerAscii(detail::stripAssetStemAndPrefix(speciesOrAlias));
    if (low == "iguanadon") {
        return &kStockDinoSkinPrefixes[1];
    }
    if (low == "styrachosaurus" || low == "stys") {
        return &kStockDinoSkinPrefixes[4];
    }
    if (low == "trex" || low == "tyrannosaurus" || low == "tyrannosaurus_rex") {
        return &kStockDinoSkinPrefixes[5];
    }
    if (low == "raptor" || low == "utah") {
        return &kStockDinoSkinPrefixes[8];
    }
    for (const auto& entry : kStockDinoSkinPrefixes) {
        if (entry.species == low || entry.prefix == low) {
            return &entry;
        }
    }
    return nullptr;
}

enum class DinoSkinVariant : std::uint8_t {
    Male = 0,
    Female = 1,
    Holo = 2,
    Corpse = 3,
};

enum class DinoSkinPart : std::uint8_t {
    Primary = 0,   // body or single-sheet texture
    Secondary = 1, // head / shell / frill / wings
    Alpha = 2,     // _a alpha-cutout accessory sheet (where present)
};

// Resolves a verified corpus dinosaur skin STX stem (0101..0169) from species/alias,
// skin variant (Male/Female/Holo/Corpse), and part (Primary/Secondary/Alpha).
// Falls back to Male when Corpse is requested for species without a corpse sheet
// (quetzalcoatlus, t_rex, triceratops, troodon), and returns empty when the species
// is unknown or the requested part/alpha sheet does not exist in the stock corpus.
inline std::string_view resolveDinoSkinTextureStem(std::string_view speciesOrAlias,
                                                   DinoSkinVariant variant,
                                                   DinoSkinPart part = DinoSkinPart::Primary) noexcept {
    const DinoSkinPrefixEntry* entry = resolveDinoSkinPrefix(speciesOrAlias);
    if (!entry) {
        return {};
    }
    const DinoSkinVariant effectiveVariant =
        (variant == DinoSkinVariant::Corpse && !entry->hasCorpseVariant)
            ? DinoSkinVariant::Male
            : variant;

    const std::string_view p = entry->prefix;
    if (p == "gas") {
        switch (effectiveVariant) {
            case DinoSkinVariant::Male:
                if (part == DinoSkinPart::Primary)   return "gas_m_body";
                if (part == DinoSkinPart::Secondary) return "gas_m_shell";
                return "gas_m_shell_a";
            case DinoSkinVariant::Female:
                if (part == DinoSkinPart::Primary)   return "gas_f_body";
                if (part == DinoSkinPart::Secondary) return "gas_f_shell";
                return "gas_f_shell_a";
            case DinoSkinVariant::Holo:
                if (part == DinoSkinPart::Primary)   return "gas_h_body";
                if (part == DinoSkinPart::Secondary) return "gas_h_shell";
                return {};
            case DinoSkinVariant::Corpse:
                if (part == DinoSkinPart::Primary)   return "gas_c_body";
                if (part == DinoSkinPart::Secondary) return "gas_c_shell";
                return "gas_c_shell_a";
        }
    } else if (p == "igu") {
        switch (effectiveVariant) {
            case DinoSkinVariant::Male:
                return (part == DinoSkinPart::Alpha) ? "igu_m_a" : "igu_m";
            case DinoSkinVariant::Female:
                return (part == DinoSkinPart::Alpha) ? "igu_f_a" : "igu_f";
            case DinoSkinVariant::Holo:
                return (part == DinoSkinPart::Alpha) ? std::string_view{} : "igu_h";
            case DinoSkinVariant::Corpse:
                return (part == DinoSkinPart::Alpha) ? "igu_c_a" : "igu_c";
        }
    } else if (p == "lam") {
        switch (effectiveVariant) {
            case DinoSkinVariant::Male:
                if (part == DinoSkinPart::Primary)   return "lam_m_body";
                if (part == DinoSkinPart::Secondary) return "lam_m_head";
                return "lam_m_head_a";
            case DinoSkinVariant::Female:
                if (part == DinoSkinPart::Primary)   return "lam_f_body";
                if (part == DinoSkinPart::Secondary) return "lam_f_head";
                return "lam_f_head_a";
            case DinoSkinVariant::Holo:
                if (part == DinoSkinPart::Primary)   return "lam_h_body";
                if (part == DinoSkinPart::Secondary) return "lam_h_head";
                return {};
            case DinoSkinVariant::Corpse:
                if (part == DinoSkinPart::Primary)   return "lam_c_body";
                if (part == DinoSkinPart::Secondary) return "lam_c_head";
                return "lam_c_head_a";
        }
    } else if (p == "que") {
        if (part == DinoSkinPart::Alpha) {
            return {};
        }
        switch (effectiveVariant) {
            case DinoSkinVariant::Male:
                return (part == DinoSkinPart::Secondary) ? "que_m_wings" : "que_m_body";
            case DinoSkinVariant::Female:
                return (part == DinoSkinPart::Secondary) ? "que_f_wings" : "que_f_body";
            case DinoSkinVariant::Holo:
                return (part == DinoSkinPart::Secondary) ? "que_h_wings" : "que_h_body";
            case DinoSkinVariant::Corpse:
                return {};
        }
    } else if (p == "sty") {
        switch (effectiveVariant) {
            case DinoSkinVariant::Male:
                return (part == DinoSkinPart::Alpha) ? "sty_m_a" : "sty_m";
            case DinoSkinVariant::Female:
                return (part == DinoSkinPart::Alpha) ? "sty_f_a" : "sty_f";
            case DinoSkinVariant::Holo:
                return (part == DinoSkinPart::Alpha) ? std::string_view{} : "sty_h";
            case DinoSkinVariant::Corpse:
                return "stys_c_a";
        }
    } else if (p == "trex") {
        switch (effectiveVariant) {
            case DinoSkinVariant::Male:
                if (part == DinoSkinPart::Primary)   return "trex_m_body";
                if (part == DinoSkinPart::Secondary) return "trex_m_head";
                return "trex_m_head_a";
            case DinoSkinVariant::Female:
                if (part == DinoSkinPart::Primary)   return "trex_f_body";
                if (part == DinoSkinPart::Secondary) return "trex_f_head";
                return "trex_f_head_a";
            case DinoSkinVariant::Holo:
                if (part == DinoSkinPart::Primary)   return "trex_h_body";
                if (part == DinoSkinPart::Secondary) return "trex_h_head";
                return {};
            case DinoSkinVariant::Corpse:
                return {};
        }
    } else if (p == "tri") {
        switch (effectiveVariant) {
            case DinoSkinVariant::Male:
                if (part == DinoSkinPart::Primary)   return "tri_m_body";
                if (part == DinoSkinPart::Secondary) return "tri_m_frill";
                return "tri_m_frill_a";
            case DinoSkinVariant::Female:
                if (part == DinoSkinPart::Primary)   return "tri_f_body";
                if (part == DinoSkinPart::Secondary) return "tri_f_frill";
                return "tri_f_frill_a";
            case DinoSkinVariant::Holo:
                if (part == DinoSkinPart::Primary)   return "tri_h_body";
                if (part == DinoSkinPart::Secondary) return "tri_h_frill";
                return {};
            case DinoSkinVariant::Corpse:
                return {};
        }
    } else if (p == "tro") {
        if (part == DinoSkinPart::Alpha) {
            return {};
        }
        switch (effectiveVariant) {
            case DinoSkinVariant::Male:   return "tro_m";
            case DinoSkinVariant::Female: return "tro_f";
            case DinoSkinVariant::Holo:   return "tro_h";
            case DinoSkinVariant::Corpse: return {};
        }
    } else if (p == "uta") {
        switch (effectiveVariant) {
            case DinoSkinVariant::Male:
                if (part == DinoSkinPart::Primary)   return "uta_m_body";
                if (part == DinoSkinPart::Secondary) return "uta_m_head";
                return "uta_m_head_a";
            case DinoSkinVariant::Female:
                if (part == DinoSkinPart::Primary)   return "uta_f_body";
                if (part == DinoSkinPart::Secondary) return "uta_f_head";
                return "uta_f_head_a";
            case DinoSkinVariant::Holo:
                if (part == DinoSkinPart::Primary)   return "uta_h_body";
                if (part == DinoSkinPart::Secondary) return "uta_h_head";
                return {};
            case DinoSkinVariant::Corpse:
                if (part == DinoSkinPart::Primary)   return "uta_c_body";
                if (part == DinoSkinPart::Secondary) return "uta_c_head";
                return "uta_c_head_a";
        }
    }
    return {};
}

// ---------------------------------------------------------------------------
// 5. World props, ambient fauna & trophy gallery signage (0097..0100, 0285..0307)
// ---------------------------------------------------------------------------

enum class WorldPropCategory : std::uint8_t {
    Unknown = 0,
    AmbientFauna = 1,
    TerrainProp = 2,
    NestOrEggs = 3,
    TimePortal = 4,
    TrophyGallery = 5,
};

inline WorldPropCategory classifyWorldPropStem(std::string_view stemOrPath) noexcept {
    const std::string low = detail::toLowerAscii(detail::stripAssetStemAndPrefix(stemOrPath));
    if (low == "dragonfly_body" || low == "dragonfly_wings" || low == "dragonfly_wings_a" ||
        low == "dragonfly" || low == "fish" || low == "fish_a") {
        return WorldPropCategory::AmbientFauna;
    }
    if (low == "fallen_log" || low == "fallen log" ||
        low == "haystack_rock" || low == "haystack rock" ||
        low == "haystack_rock_arch" || low == "haystack rock arch" ||
        low == "skeletal_remains" || low == "skeletal remains" ||
        low == "skeletal_remains_mask" || low == "skeletal remains mask") {
        return WorldPropCategory::TerrainProp;
    }
    if (low == "nest" || low == "egg" || low == "eggs" || low == "gastonia_eggs" ||
        low == "iguanodon_eggs" || low == "iguanadon_eggs" ||
        low == "lambeosaurus_eggs" || low == "styracosaurus_eggs" ||
        low == "styrachosaurus_eggs" || low == "triceratops_eggs") {
        return WorldPropCategory::NestOrEggs;
    }
    if (low == "time_portal" || low == "time portal" || low == "portal_temp") {
        return WorldPropCategory::TimePortal;
    }
    if (low == "kiosk_pedastal" || low == "kiosk pedastal" ||
        low == "kiosk_pedestal" || low == "kiosk pedestal" ||
        low == "kiosk_screen" || low == "kiosk screen" ||
        low.rfind("sign_", 0) == 0 ||
        low.rfind("trophy_sign_", 0) == 0) {
        return WorldPropCategory::TrophyGallery;
    }
    return WorldPropCategory::Unknown;
}

// ---------------------------------------------------------------------------
// 6. Weapon & viewmodel texture registry (0272..0284)
// ---------------------------------------------------------------------------

inline constexpr std::array<std::string_view, 9> kStockWeaponTextureStems = {
    "railgun",             // 0272-railgun.stx
    "rifle",               // 0273-rifle.stx
    "shock_rod",           // 0275-shock_rod.stx
    "shotgun",             // 0276-shotgun.stx
    "shrink_ray",          // 0278-shrink_ray.stx
    "sonic_gun",           // 0279-sonic_gun.stx
    "stasis_gun",          // 0281-stasis_gun.stx
    "tranquilizer_pistol", // 0283-tranquilizer_pistol.stx
    "tranquilizer_rifle",  // 0284-tranquilizer_rifle.stx
};

// Resolves a corpus weapon STX stem (0272..0284) from a weapon model, viewmodel
// (e.g. "v_rifle.SSM"), numbered STX name (e.g. "0273-rifle.stx"), or common alias.
// Returns empty for unknown names (e.g. "v_weapon", "foamgun").
inline std::string_view resolveWeaponTextureStem(std::string_view stemOrAlias) noexcept {
    std::string low = detail::toLowerAscii(detail::stripAssetStemAndPrefix(stemOrAlias));
    if (low.size() > 2u && low[0] == 'v' && low[1] == '_') {
        low.erase(0, 2);
    }
    for (std::string_view stem : kStockWeaponTextureStems) {
        if (low == stem) {
            return stem;
        }
    }
    if (low == "rail" || low == "raillgun" || low == "sdwrail" || low == "railproj" ||
        low == "railtrail" || low == "rail_trail") {
        return "railgun";
    }
    if (low == "sdwrifle" || low == "rifleproj") {
        return "rifle";
    }
    if (low == "shock" || low == "shockrod" || low == "electro" ||
        low == "sdwshock" || low == "sdwshockrod" ||
        low == "electroproj" || low == "shockarc" || low == "shock_arc") {
        return "shock_rod";
    }
    if (low == "sdwshotgun" || low == "shotgunproj") {
        return "shotgun";
    }
    if (low == "shrink" || low == "shrinkray" || low == "sdwshrink" ||
        low == "shrinkproj" || low == "shrinkarc" || low == "shrink_arc") {
        return "shrink_ray";
    }
    if (low == "sonic" || low == "sonicgun" || low == "sdwsonic" ||
        low == "sonicproj" || low == "sonicprojectile" ||
        low == "sonic_projectile" || low == "sonicvisible") {
        return "sonic_gun";
    }
    if (low == "stasis" || low == "stasisgun" || low == "sdwstasis" ||
        low == "stasisproj" || low == "stasisprojectile" ||
        low == "stasis_projectile") {
        return "stasis_gun";
    }
    if (low == "tranq" || low == "trank" || low == "tranquilizer" ||
        low == "tranq_pistol" || low == "tranqpistol" ||
        low == "trank_pistol" || low == "trankpistol" ||
        low == "tranquilizer pistol" || low == "tranquilizerpistol" ||
        low == "sdwtranq" || low == "trankproj") {
        return "tranquilizer_pistol";
    }
    if (low == "tranq_rifle" || low == "tranqrifle" ||
        low == "trank_rifle" || low == "trankrifle" ||
        low == "tranquilizer rifle" || low == "tranquilizerrifle" ||
        low == "sdwtranqr" || low == "trankrifleproj") {
        return "tranquilizer_rifle";
    }
    return {};
}

// ---------------------------------------------------------------------------
// 7. Crosshair & reticle overlay material registry (0214..0227)
// ---------------------------------------------------------------------------

struct CrosshairTextureRule {
    std::string_view stem;
    std::string_view materialTagStem;
};

inline constexpr std::array<CrosshairTextureRule, 14> kStockCrosshairTextureRules = {{
    {"crosshair_bar_outline",    "crosshair"},          // 0214
    {"crosshair_dark_green",     "crosshair"},          // 0215
    {"crosshair_dark_red",       "crosshair"},          // 0216
    {"crosshair_green_add",      "crosshair_add"},      // 0217
    {"crosshair_indicator",      "crosshair"},          // 0218
    {"crosshair_indicator_ring", "crosshair"},          // 0219
    {"crosshair_red",            "crosshair"},          // 0220 / 0227
    {"crosshair_reticle_cross",  "crosshair"},          // 0221
    {"crosshair_reticle_green",  "crosshair"},          // 0222
    {"crosshair_reticle_red",    "crosshair"},          // 0223
    {"crosshair_black",          "crosshair"},          // 0224
    {"crosshair_black_sub",      "crosshair_multiply"}, // 0225
    {"crosshair_green",          "crosshair"},          // 0226
    {"crosshair_red",            "crosshair"},          // 0227 (duplicate stem in corpus)
}};

inline const CrosshairTextureRule* resolveCrosshairTextureRule(std::string_view stemOrPath) noexcept {
    const std::string low = detail::toLowerAscii(detail::stripAssetStemAndPrefix(stemOrPath));
    for (const auto& rule : kStockCrosshairTextureRules) {
        if (rule.stem == low) {
            return &rule;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// 8. Trophy signs, species eggs & trophy mount skins (0288..0294, 0299..0307)
// ---------------------------------------------------------------------------

// Resolves a trophy gallery sign STX stem ("sign_gas".."sign_uta", 0299..0307)
// from a species name, alias, 3/4-char code, "sign_*", or "trophy_sign_*".
inline std::string_view resolveTrophySignTextureStem(std::string_view speciesOrStem) noexcept {
    std::string low = detail::toLowerAscii(detail::stripAssetStemAndPrefix(speciesOrStem));
    if (low.rfind("trophy_sign_", 0) == 0) {
        low.erase(0, 12);
    } else if (low.rfind("sign_", 0) == 0) {
        low.erase(0, 5);
    }
    const DinoSkinPrefixEntry* entry = resolveDinoSkinPrefix(low);
    if (!entry) {
        return {};
    }
    const std::string_view p = entry->prefix;
    if (p == "gas")  return "sign_gas";
    if (p == "igu")  return "sign_igu";
    if (p == "lam")  return "sign_lam";
    if (p == "que")  return "sign_que";
    if (p == "sty")  return "sign_sty";
    if (p == "trex") return "sign_trex";
    if (p == "tri")  return "sign_tri";
    if (p == "tro")  return "sign_tro";
    if (p == "uta")  return "sign_uta";
    return {};
}

// Resolves a species egg STX stem (0288..0294) from a species name or alias.
// Species without dedicated egg textures in the corpus fall back to "eggs".
inline std::string_view resolveSpeciesEggsTextureStem(std::string_view speciesOrAlias) noexcept {
    const DinoSkinPrefixEntry* entry = resolveDinoSkinPrefix(speciesOrAlias);
    if (!entry) {
        return {};
    }
    const std::string_view p = entry->prefix;
    if (p == "gas") return "Gastonia_eggs";
    if (p == "igu") return "Iguanodon_eggs";
    if (p == "lam") return "Lambeosaurus_eggs";
    if (p == "sty") return "Styracosaurus_eggs";
    if (p == "tri") return "Triceratops_eggs";
    return "eggs";
}

struct TrophyMountInfo {
    std::string_view species;
    DinoSkinVariant variant = DinoSkinVariant::Male;
};

// Parses corpus trophy mount model stems such as "t_rex_m_troph.SSM" or
// "gastonia_f_troph.SSM" into species + Male/Female skin variant.
inline std::optional<TrophyMountInfo> parseTrophyMountStem(std::string_view stemOrPath) noexcept {
    std::string low = detail::toLowerAscii(detail::stripAssetStemAndPrefix(stemOrPath));
    constexpr std::string_view kMaleSuffix = "_m_troph";
    constexpr std::string_view kFemaleSuffix = "_f_troph";
    DinoSkinVariant variant = DinoSkinVariant::Male;
    if (low.size() > kMaleSuffix.size() &&
        low.compare(low.size() - kMaleSuffix.size(), kMaleSuffix.size(), kMaleSuffix) == 0) {
        low.erase(low.size() - kMaleSuffix.size());
        variant = DinoSkinVariant::Male;
    } else if (low.size() > kFemaleSuffix.size() &&
               low.compare(low.size() - kFemaleSuffix.size(), kFemaleSuffix.size(), kFemaleSuffix) == 0) {
        low.erase(low.size() - kFemaleSuffix.size());
        variant = DinoSkinVariant::Female;
    } else {
        return std::nullopt;
    }
    const DinoSkinPrefixEntry* entry = resolveDinoSkinPrefix(low);
    if (!entry) {
        return std::nullopt;
    }
    return TrophyMountInfo{entry->species, variant};
}

// Resolves a trophy mount model stem ("*_m_troph" / "*_f_troph") directly to its
// corpus dinosaur skin STX stem (Primary, Secondary, or Alpha sheet).
inline std::string_view resolveTrophyMountSkinStem(std::string_view stemOrPath,
                                                   DinoSkinPart part = DinoSkinPart::Primary) noexcept {
    const auto info = parseTrophyMountStem(stemOrPath);
    if (!info) {
        return {};
    }
    return resolveDinoSkinTextureStem(info->species, info->variant, part);
}

} // namespace pp::visuals
