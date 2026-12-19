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

// Strips directory path, file extension, and leading numeric archive prefix
// (e.g. "0205-Lilly_pad.stx" -> "Lilly_pad").
inline std::string_view stripAssetStemAndPrefix(std::string_view input) noexcept {
    const std::size_t slash = input.find_last_of("/\\");
    if (slash != std::string_view::npos) {
        input = input.substr(slash + 1);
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
    const std::string want = detail::toLowerAscii(detail::stripAssetStemAndPrefix(stemOrPath));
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
    const std::string want = detail::toLowerAscii(detail::stripAssetStemAndPrefix(stemOrPath));
    for (const auto& rule : kStockTerrainSurfaceRules) {
        if (detail::toLowerAscii(rule.stem) == want) {
            return &rule;
        }
    }
    return nullptr;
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
    const std::string low = detail::toLowerAscii(speciesOrAlias);
    if (low == "iguanadon") {
        return &kStockDinoSkinPrefixes[1];
    }
    if (low == "styrachosaurus" || low == "stys") {
        return &kStockDinoSkinPrefixes[4];
    }
    if (low == "trex" || low == "tyrannosaurus" || low == "tyrannosaurus_rex") {
        return &kStockDinoSkinPrefixes[5];
    }
    if (low == "raptor") {
        return &kStockDinoSkinPrefixes[8];
    }
    for (const auto& entry : kStockDinoSkinPrefixes) {
        if (entry.species == low || entry.prefix == low) {
            return &entry;
        }
    }
    return nullptr;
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
    if (low == "dragonfly_body" || low == "dragonfly_wings" || low == "dragonfly" ||
        low == "fish" || low == "fish_a") {
        return WorldPropCategory::AmbientFauna;
    }
    if (low == "fallen_log" || low == "haystack_rock" || low == "haystack_rock_arch" ||
        low == "skeletal_remains") {
        return WorldPropCategory::TerrainProp;
    }
    if (low == "nest" || low == "eggs" || low == "gastonia_eggs" ||
        low == "iguanodon_eggs" || low == "lambeosaurus_eggs" ||
        low == "styracosaurus_eggs" || low == "triceratops_eggs") {
        return WorldPropCategory::NestOrEggs;
    }
    if (low == "time_portal" || low == "time portal" || low == "portal_temp") {
        return WorldPropCategory::TimePortal;
    }
    if (low == "kiosk_pedastal" || low == "kiosk_screen" || low.rfind("sign_", 0) == 0 ||
        low.rfind("trophy_sign_", 0) == 0) {
        return WorldPropCategory::TrophyGallery;
    }
    return WorldPropCategory::Unknown;
}

} // namespace pp::visuals
