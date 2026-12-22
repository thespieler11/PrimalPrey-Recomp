#pragma once

// Clean-room deterministic .STX texture-to-visual-route classifier covering all
// 307 stock corpus textures (0001-Dt_bark.stx .. 0307-sign_uta.stx). Reuses
// surface_flora.hpp, weather_sky.hpp, impact_fx.hpp, and equip_visuals.hpp
// without duplicating existing registries.

#include "draw_batcher.hpp"
#include "equip_visuals.hpp"
#include "impact_fx.hpp"
#include "surface_flora.hpp"
#include "weather_sky.hpp"

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace pp::visuals {

enum class TextureVisualCategory : std::uint8_t {
    Unknown = 0,
    Terrain,           // 0001..0029 (Dt_bark .. white_marble2, incl. glass_fence & transparent)
    ImpactDecal,       // 0030..0033 (Blood, bullet hole*, bullet_entry_wound)
    FootprintDecal,    // 0034..0043 (footprint_*)
    GenericOverlay,    // 0044..0045 (Generic_Flare, Generic_Shadow)
    WaterRipple,       // 0046 (ripple)
    Particle,          // 0047..0054 (Blood, Dirt, Electron, Rail, Rain01, Shrink, Sonic, Water)
    SkyboxFace,        // 0055..0094 (dawn/dawn2/day/day2/dusk/dusk2/night/night2 x 5 faces)
    WaterSurface,      // 0095..0096 (swamp_water, water)
    AmbientFauna,      // 0097..0100 (dragonfly_*, fish*)
    DinoSkin,          // 0101..0139, 0141..0169 (gas/igu/lam/que/sty/trex/tri/tro/uta)
    OpticsOverlay,     // 0140 (thermal)
    CelestialBody,     // 0170..0173 (Moon, Moon2, Sun, Sun2)
    Equipment,         // 0174..0179, 0182..0184 (binoculars .. tsu)
    EquipmentFx,       // 0180..0181, 0185 (stasis_effect*, tsu_beam)
    TsuOverlay,        // 0186..0192 (tsu_blip_*, tsu_compass, tsu_key, tsu_map)
    Flora,             // 0193..0197, 0201..0203, 0206..0211 (incl. Mollusk_shell AlphaProp)
    AquaticFlora,      // 0198..0200, 0204..0205, 0212..0213 (coral_*, Lilly_*, seaweed*)
    WorldProp,         // 0285..0298 (Fallen_log, rocks, eggs, nest, portal, kiosk)
    CrosshairOverlay,  // 0214..0227 (crosshair_*)
    HudOverlay,        // 0228..0250 (hud_bar_*, hud_compass, hud_icon_*)
    ProjectileFx,      // 0251, 0274, 0277, 0280, 0282 (dart, shock_arc, shrink_arc, sonic/stasis proj)
    MuzzleFlash,       // 0252..0259 (flash_*)
    RailTrail,         // 0260..0271 (rail_trail, rail_trail0000..0010)
    Weapon,            // 0272..0273, 0275..0276, 0278..0279, 0281, 0283..0284
    TrophySign,        // 0299..0307 (sign_*)
};

inline constexpr std::string_view textureVisualCategoryKey(TextureVisualCategory cat) noexcept {
    switch (cat) {
    case TextureVisualCategory::Unknown:          return "unknown";
    case TextureVisualCategory::Terrain:          return "terrain";
    case TextureVisualCategory::ImpactDecal:      return "impact_decal";
    case TextureVisualCategory::FootprintDecal:   return "footprint_decal";
    case TextureVisualCategory::GenericOverlay:   return "generic_overlay";
    case TextureVisualCategory::WaterRipple:      return "water_ripple";
    case TextureVisualCategory::Particle:         return "particle";
    case TextureVisualCategory::SkyboxFace:       return "skybox_face";
    case TextureVisualCategory::WaterSurface:     return "water_surface";
    case TextureVisualCategory::AmbientFauna:     return "ambient_fauna";
    case TextureVisualCategory::DinoSkin:         return "dino_skin";
    case TextureVisualCategory::OpticsOverlay:    return "optics_overlay";
    case TextureVisualCategory::CelestialBody:    return "celestial_body";
    case TextureVisualCategory::Equipment:        return "equipment";
    case TextureVisualCategory::EquipmentFx:      return "equipment_fx";
    case TextureVisualCategory::TsuOverlay:       return "tsu_overlay";
    case TextureVisualCategory::Flora:            return "flora";
    case TextureVisualCategory::AquaticFlora:     return "aquatic_flora";
    case TextureVisualCategory::WorldProp:        return "world_prop";
    case TextureVisualCategory::CrosshairOverlay: return "crosshair_overlay";
    case TextureVisualCategory::HudOverlay:       return "hud_overlay";
    case TextureVisualCategory::ProjectileFx:     return "projectile_fx";
    case TextureVisualCategory::MuzzleFlash:      return "muzzle_flash";
    case TextureVisualCategory::RailTrail:        return "rail_trail";
    case TextureVisualCategory::Weapon:           return "weapon";
    case TextureVisualCategory::TrophySign:       return "trophy_sign";
    }
    return "unknown";
}

struct TextureVisualRoute {
    TextureVisualCategory category = TextureVisualCategory::Unknown;
    VisualDrawPass pass = VisualDrawPass::WorldOpaque;
    std::string_view materialStem = "bark";
    bool isAlphaMask = false;
    bool noFog = false;
    bool isHudOrOverlay = false;
};

namespace detail {

// Strips directory path, ".stx" extension, and optional 4-digit archive prefix
// ("0074-day_top.stx" -> "day_top"), returning lowercase stem.
inline std::string normalizeTextureStem(std::string_view nameOrPath, int* outArchiveIndex = nullptr) {
    if (outArchiveIndex != nullptr) {
        *outArchiveIndex = -1;
    }
    if (nameOrPath.size() >= 5u &&
        (nameOrPath[0] == 'f' || nameOrPath[0] == 'F') &&
        (nameOrPath[1] == 'i' || nameOrPath[1] == 'I') &&
        (nameOrPath[2] == 'l' || nameOrPath[2] == 'L') &&
        (nameOrPath[3] == 'e' || nameOrPath[3] == 'E') &&
        nameOrPath[4] == ';') {
        nameOrPath.remove_prefix(5u);
    }
    std::string s(nameOrPath);
    const std::size_t slash = s.find_last_of("/\\");
    if (slash != std::string::npos) {
        s = s.substr(slash + 1u);
    }
    std::string low = toLowerAscii(s);
    if (low.size() >= 5u && low.compare(0u, 5u, "file;") == 0) {
        low.erase(0u, 5u);
    }
    if (low.size() > 4u) {
        const std::string_view ext4(low.data() + low.size() - 4u, 4u);
        if (ext4 == ".stx" || ext4 == ".png" || ext4 == ".tga" ||
            ext4 == ".bmp" || ext4 == ".jpg" || ext4 == ".ssm") {
            low.resize(low.size() - 4u);
        }
    }
    if (low.size() > 5u && low.compare(low.size() - 5u, 5u, ".jpeg") == 0) {
        low.resize(low.size() - 5u);
    }
    if (low.size() > 5u && low[4] == '-' &&
        std::isdigit(static_cast<unsigned char>(low[0])) &&
        std::isdigit(static_cast<unsigned char>(low[1])) &&
        std::isdigit(static_cast<unsigned char>(low[2])) &&
        std::isdigit(static_cast<unsigned char>(low[3]))) {
        if (outArchiveIndex != nullptr) {
            *outArchiveIndex = (low[0] - '0') * 1000 + (low[1] - '0') * 100 +
                               (low[2] - '0') * 10 + (low[3] - '0');
        }
        low.erase(0, 5u);
    }
    return low;
}

inline bool isStockSkyboxFaceStem(std::string_view lowStem) noexcept {
    constexpr std::string_view kBaseNames[] = {
        "dawn", "dawn2", "day", "day2", "dusk", "dusk2", "night", "night2"
    };
    for (std::string_view base : kBaseNames) {
        for (std::string_view suffix : pp::kStockSkyboxFaceSuffixes) {
            if (lowStem.size() == base.size() + suffix.size() &&
                lowStem.substr(0, base.size()) == base &&
                lowStem.substr(base.size()) == suffix) {
                return true;
            }
        }
        constexpr std::string_view kSideSuffix = "_side";
        if (lowStem.size() == base.size() + kSideSuffix.size() &&
            lowStem.substr(0, base.size()) == base &&
            lowStem.substr(base.size()) == kSideSuffix) {
            return true;
        }
    }
    return false;
}

inline bool isStockDinoSkinStem(std::string_view lowStem) noexcept {
    if (lowStem == "stys_c_a" || lowStem == "campitisaurus") {
        return true;
    }
    for (const auto& entry : kStockDinoSkinPrefixes) {
        const std::string_view p = entry.prefix;
        if (lowStem.size() > p.size() + 1u &&
            lowStem.substr(0, p.size()) == p &&
            lowStem[p.size()] == '_') {
            const char variant = lowStem[p.size() + 1u];
            if (variant == 'c' || variant == 'f' || variant == 'h' || variant == 'm') {
                return true;
            }
        }
    }
    return false;
}

inline bool isStockEquipmentStem(std::string_view lowStem) noexcept {
    return lowStem == "binoculars" || lowStem == "call_box" || lowStem == "cover_scent" ||
           lowStem == "dino_bait" || lowStem == "night_vision" || lowStem == "scope" ||
           lowStem == "stasis_mine" || lowStem == "themal_optics" ||
           lowStem == "thermal_optics" || lowStem == "tsu";
}

inline bool eqLowerAscii(std::string_view lowStem, std::string_view mixedCase) noexcept {
    if (lowStem.size() != mixedCase.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lowStem.size(); ++i) {
        if (lowStem[i] != static_cast<char>(std::tolower(static_cast<unsigned char>(mixedCase[i])))) {
            return false;
        }
    }
    return true;
}

inline bool isStockParticleStem(std::string_view lowStem) noexcept {
    for (std::string_view stem : kStockParticleTextureStems) {
        if (eqLowerAscii(lowStem, stem)) {
            return true;
        }
    }
    return false;
}

inline bool isStockImpactDecalStem(std::string_view lowStem) noexcept {
    if (lowStem == "bullet_hole_ground" || lowStem == "bullet_hole_general" ||
        lowStem == "blood_mask" || lowStem == "bullet_entry_wound_mask" ||
        lowStem == "bullet hole ground_mask" || lowStem == "bullet_hole_ground_mask") {
        return true;
    }
    for (std::string_view stem : kStockImpactDecalTextureStems) {
        if (eqLowerAscii(lowStem, stem)) {
            return true;
        }
    }
    return false;
}

inline bool isStockFootprintStem(std::string_view lowStem) noexcept {
    std::string_view base = lowStem;
    if (base.size() > 2u && base.substr(base.size() - 2u) == "_a") {
        base.remove_suffix(2u);
    }
    if (base == "footprint_iguanodon" || base == "footprint_styracosaurus" ||
        base == "footprint_t_rex" || base == "footprint_utah" ||
        base == "footprint_raptor" || base == "footprint_hunter" ||
        base == "footprint_black") {
        return true;
    }
    for (std::string_view stem : kStockFootprintTextureStems) {
        if (eqLowerAscii(base, stem)) {
            return true;
        }
    }
    return false;
}

inline bool isStockMuzzleFlashStem(std::string_view lowStem) noexcept {
    if (lowStem == "flash_tranqulizer") {
        return true;
    }
    for (std::string_view stem : kStockMuzzleFlashTextureStems) {
        if (eqLowerAscii(lowStem, stem)) {
            return true;
        }
    }
    return false;
}

inline bool isStockRailTrailStem(std::string_view lowStem) noexcept {
    if (eqLowerAscii(lowStem, kStockRailTrailBaseTextureStem)) {
        return true;
    }
    for (std::string_view stem : kStockRailTrailFrameTextureStems) {
        if (eqLowerAscii(lowStem, stem)) {
            return true;
        }
    }
    return false;
}

inline bool isStockWeaponStem(std::string_view lowStem) noexcept {
    if (lowStem == "raillgun" || lowStem == "tranquilizer pistol" ||
        lowStem == "tranquilizer rifle") {
        return true;
    }
    for (std::string_view stem : kStockWeaponTextureStems) {
        if (eqLowerAscii(lowStem, stem)) {
            return true;
        }
    }
    return false;
}

inline bool isStockCelestialStem(std::string_view lowStem) noexcept {
    return lowStem == "moon" || lowStem == "moon2" || lowStem == "sun" || lowStem == "sun2";
}

inline bool isStockTsuOverlayStem(std::string_view lowStem) noexcept {
    return lowStem == "tsu_blip_dino" || lowStem == "tsu_blip_goal" ||
           lowStem == "tsu_blip_item" || lowStem == "tsu_blip_player" ||
           lowStem == "tsu_compass" || lowStem == "tsu_compass_a" ||
           lowStem == "tsu_key" || lowStem == "tsu_key_a" ||
           lowStem == "tsu_map" || lowStem == "tsu_map_a" ||
           lowStem.rfind("tsu_blip_", 0u) == 0u ||
           lowStem.rfind("tsu_key_", 0u) == 0u;
}

inline bool isStockProjectileFxStem(std::string_view lowStem) noexcept {
    return lowStem == "dart" || lowStem == "shock_arc" || lowStem == "shrink_arc" ||
           lowStem == "sonic_projectile" || lowStem == "stasis_projectile" ||
           lowStem == "railgun_projectile" || lowStem == "raillgun_projectile";
}

inline bool isStockHudDigitIconStem(std::string_view lowStem) noexcept {
    if (lowStem.size() == 6u && lowStem.compare(0u, 5u, "icon_") == 0 &&
        std::isdigit(static_cast<unsigned char>(lowStem[5]))) {
        return true;
    }
    if (lowStem.size() == 8u && lowStem.compare(0u, 5u, "icon_") == 0 &&
        std::isdigit(static_cast<unsigned char>(lowStem[5])) &&
        lowStem[6] == '_' && lowStem[7] == 'a') {
        return true;
    }
    return false;
}

inline bool isStockHudOverlayStem(std::string_view lowStem) noexcept {
    if (lowStem.rfind("hud_bar_", 0) == 0 || lowStem.rfind("hud_bars_", 0) == 0 ||
        lowStem.rfind("hud_icon_", 0) == 0 ||
        lowStem.rfind("reticle_", 0) == 0 ||
        lowStem.rfind("bar_right_", 0) == 0 ||
        lowStem.rfind("bar_left_", 0) == 0 ||
        lowStem == "hud_compass" || lowStem == "hud_compass_a" ||
        lowStem == "hud_compass_ring" || lowStem == "hud_compass_indicators" ||
        lowStem == "hud_hurt_flash") {
        return true;
    }
    // Authentic ISO /Setup/Home/models/weapons/crosshair/ HUD sprite stems
    // (compass, segmented bar strips, health/ammo/battery icons & digit masks).
    if (lowStem == "compass" || lowStem == "compass_a" ||
        lowStem == "bars_a" || lowStem == "bars_empty" || lowStem == "bars_full" ||
        lowStem == "bars_unavailable" ||
        lowStem == "bars_solid_a" || lowStem == "bar_solid_a" ||
        lowStem == "bars_solid_full" || lowStem == "bar_solid_full" ||
        lowStem == "bars_solid_unavailable" || lowStem == "bar_solid_unavailable" ||
        lowStem == "bar_solid_empty" || lowStem == "bars_solid_empty" ||
        lowStem == "icon_back" || lowStem == "icon_back_a" ||
        lowStem == "icon_red" || lowStem == "icon_yellow" ||
        lowStem == "icon_health" || lowStem == "icon_health_a" ||
        lowStem == "icon_bullet" || lowStem == "icon_bullet_a" ||
        lowStem == "icon_shell" || lowStem == "icon_shell_a" ||
        lowStem == "icon_tranq" || lowStem == "icon_tranq_a" ||
        lowStem == "icon_battery" || lowStem == "icon_battery_a" ||
        // Legacy ISO /Setup/Home/models/weapons/crosshair/bak_crosshair/ sprites.
        lowStem == "bar_a" || lowStem == "bar_empty" || lowStem == "bar_full" ||
        lowStem == "bar_outline" || lowStem == "bar_unavailable" ||
        lowStem == "bars_outline" ||
        lowStem == "compass_ring" || lowStem == "compass_indicators") {
        return true;
    }
    return isStockHudDigitIconStem(lowStem);
}

} // namespace detail

// Deterministically resolves any stock corpus .STX filename or stem into its
// visual category, draw pass, and stock .sss material script tag.
inline TextureVisualRoute resolveTextureVisualRoute(std::string_view textureNameOrPath) noexcept {
    int archiveIndex = -1;
    const std::string low = detail::normalizeTextureStem(textureNameOrPath, &archiveIndex);
    if (low.empty()) {
        return {};
    }

    const bool hasAlphaSuffix = (low.size() > 2u && low.substr(low.size() - 2u) == "_a");

    // 1. Skybox faces (0055..0094)
    if (detail::isStockSkyboxFaceStem(low)) {
        return {TextureVisualCategory::SkyboxFace, VisualDrawPass::Sky, "no_fog", false, true, false};
    }

    // 2. Celestial sun/moon billboards (0170..0173)
    if (detail::isStockCelestialStem(low)) {
        return {TextureVisualCategory::CelestialBody, VisualDrawPass::Sky, "no_fog", true, true, false};
    }

    // 3. Particle sprites (0047..0054, incl. 0047-Blood, 0048-Dirt, 0054-Water)
    // Checked before water-surface / terrain / decal rules to disambiguate duplicate archive stems.
    // alpha.sss explicitly sets TXT-RSFog="No" plus alpha-blending/no-zwrite/two-sided state.
    if (archiveIndex == 54 || low == "water_a") {
        return {TextureVisualCategory::Particle, VisualDrawPass::Water, "alpha", true, true, false};
    }
    if (archiveIndex == 47 || archiveIndex == 48 || low == "blood_a" || low == "dirt_a" ||
        (archiveIndex < 0 && (low == "electron" || low == "rail" || low == "rain01" ||
                              low == "shrink" || low == "sonic"))) {
        return {TextureVisualCategory::Particle, VisualDrawPass::WorldAlphaBlend, "alpha", true, true, false};
    }
    if (detail::isStockParticleStem(low) && low != "blood" && low != "dirt" && low != "water") {
        return {TextureVisualCategory::Particle, VisualDrawPass::WorldAlphaBlend, "alpha", true, true, false};
    }

    // 4. Water surfaces (0095..0096) & water ripple (0046)
    if (classifyWaterSurfaceStem(low) != WaterSurfaceKind::None) {
        return {TextureVisualCategory::WaterSurface, VisualDrawPass::Water, "alpha", true, true, false};
    }
    if (low == kStockWaterRippleTextureStem || low == "ripple_mask") {
        return {TextureVisualCategory::WaterRipple, VisualDrawPass::Water, "alpha", true, true, false};
    }

    // 5. Generic flare / shadow (0044..0045)
    if (detail::eqLowerAscii(low, kStockGenericFlareTextureStem)) {
        return {TextureVisualCategory::GenericOverlay, VisualDrawPass::Overlay, "no_fog", true, true, true};
    }
    if (detail::eqLowerAscii(low, kStockGenericShadowTextureStem)) {
        return {TextureVisualCategory::GenericOverlay, VisualDrawPass::WorldAlphaBlend, "alpha", true, true, false};
    }

    // 6. Footprint decals (0034..0043) & impact decals (0030..0033)
    if (detail::isStockFootprintStem(low)) {
        return {TextureVisualCategory::FootprintDecal, VisualDrawPass::WorldAlphaBlend, "alpha", true, true, false};
    }
    if (detail::isStockImpactDecalStem(low) && archiveIndex != 47) {
        return {TextureVisualCategory::ImpactDecal, VisualDrawPass::WorldAlphaBlend, "alpha", true, true, false};
    }

    // 7. Crosshair overlays (0214..0227 + authentic ISO crosshair alpha masks)
    if (const CrosshairTextureRule* ch = resolveCrosshairTextureRule(low)) {
        return {TextureVisualCategory::CrosshairOverlay, VisualDrawPass::Overlay, ch->materialTagStem, true, true, true};
    }
    if (low == "crosshair_a" || low == "crosshair_cross" ||
        low == "crosshair_cross_a" ||
        low == "crosshair_green_a" || low == "crosshair_red_a" ||
        low == "crosshair_reticle_green_a" || low == "crosshair_reticle_red_a" ||
        low == "crosshair_reticle_cross_a" ||
        low == "crosshair_binoculars" || low == "crosshair_scope") {
        return {TextureVisualCategory::CrosshairOverlay, VisualDrawPass::Overlay, "crosshair", true, true, true};
    }

    // 8. HUD overlays (0228..0250)
    if (detail::isStockHudOverlayStem(low)) {
        return {TextureVisualCategory::HudOverlay, VisualDrawPass::Overlay, "no_fog", true, true, true};
    }

    // 9. TSU tactical scanner overlays (0186..0192) & FX beams (0180..0181, 0185)
    if (detail::isStockTsuOverlayStem(low)) {
        return {TextureVisualCategory::TsuOverlay, VisualDrawPass::Overlay, "tsu", true, true, true};
    }
    if (low == "tsu_beam" || low == "stasis_effect" || low == "stasis_effect_ring") {
        return {TextureVisualCategory::EquipmentFx, VisualDrawPass::WorldAlphaBlend, "no_fog", true, true, false};
    }

    // 10. Optics overlay ramp (0140-thermal.stx) & runtime NVG overlay
    if (low == "thermal" || low == "night_vision_overlay") {
        return {TextureVisualCategory::OpticsOverlay, VisualDrawPass::Overlay, "no_fog", true, true, true};
    }

    // 11. Muzzle flashes (0252..0259), rail trail (0260..0271), projectile FX
    if (detail::isStockMuzzleFlashStem(low)) {
        return {TextureVisualCategory::MuzzleFlash, VisualDrawPass::WorldAlphaBlend, "no_fog", true, true, false};
    }
    if (detail::isStockRailTrailStem(low)) {
        return {TextureVisualCategory::RailTrail, VisualDrawPass::WorldAlphaBlend, "no_fog", true, true, false};
    }
    if (detail::isStockProjectileFxStem(low)) {
        return {TextureVisualCategory::ProjectileFx, VisualDrawPass::WorldAlphaBlend, "no_fog", true, true, false};
    }

    // 12. Weapons (0272..0284) & equipment (0174..0184)
    if (detail::isStockWeaponStem(low)) {
        return {TextureVisualCategory::Weapon, VisualDrawPass::WorldOpaque, "bark", false, false, false};
    }
    if (detail::isStockEquipmentStem(low)) {
        const bool isTsu = (low == "tsu");
        const std::string_view mat = isTsu ? "tsu" : "bark";
        // tsu.sss sets TXT-SortType="Alpha", TXT-RSAlphaBlend="Yes", TXT-RSZWrite="False", TXT-RSZTest="False".
        const VisualDrawPass pass = isTsu ? VisualDrawPass::WorldAlphaBlend : VisualDrawPass::WorldOpaque;
        return {TextureVisualCategory::Equipment, pass, mat, isTsu, false, false};
    }

    // 13. Dinosaur skins (0101..0169, incl. stys_c_a)
    if (detail::isStockDinoSkinStem(low)) {
        const std::string_view mat = hasAlphaSuffix ? "branches" : "bark";
        const VisualDrawPass pass = hasAlphaSuffix ? VisualDrawPass::WorldAlphaTest : VisualDrawPass::WorldOpaque;
        return {TextureVisualCategory::DinoSkin, pass, mat, hasAlphaSuffix, false, false};
    }

    // 14. Flora & aquatic flora (0193..0213 + ISO *_alpha masks)
    const bool hasFloraAlphaSuffix = (low.size() > 6u && low.substr(low.size() - 6u) == "_alpha");
    const FloraAssetRule* flora = resolveFloraAssetRule(low);
    if (flora == nullptr && hasFloraAlphaSuffix) {
        flora = resolveFloraAssetRule(std::string_view(low).substr(0u, low.size() - 6u));
    }
    if (flora != nullptr) {
        const bool isAquatic = (flora->renderClass == FloraRenderClass::UnderwaterCoral ||
                                flora->renderClass == FloraRenderClass::FloatingWaterPlant ||
                                flora->renderClass == FloraRenderClass::UnderwaterSeaweed);
        const std::string_view mat = floraMaterialTagStem(flora->renderClass);
        VisualDrawPass pass = VisualDrawPass::WorldOpaque;
        bool alphaMask = hasFloraAlphaSuffix;
        if (flora->renderClass == FloraRenderClass::FloatingWaterPlant) {
            pass = VisualDrawPass::Water;
            alphaMask = true;
        } else if (flora->renderClass == FloraRenderClass::Branches ||
                   flora->renderClass == FloraRenderClass::Todite) {
            pass = VisualDrawPass::WorldAlphaTest;
            alphaMask = true;
        } else if (flora->renderClass == FloraRenderClass::AlphaProp ||
                   flora->renderClass == FloraRenderClass::UnderwaterCoral ||
                   flora->renderClass == FloraRenderClass::UnderwaterSeaweed) {
            pass = VisualDrawPass::WorldAlphaBlend;
            alphaMask = true;
        }
        return {isAquatic ? TextureVisualCategory::AquaticFlora : TextureVisualCategory::Flora,
                pass, mat, alphaMask, (mat == "alpha"), false};
    }

    // 15. Trophy signs (0299..0307, incl. trophy_sign_* alias from surface_flora.hpp)
    if (low.rfind("sign_", 0) == 0 || low.rfind("trophy_sign_", 0) == 0) {
        return {TextureVisualCategory::TrophySign, VisualDrawPass::WorldOpaque, "bark", false, false, false};
    }

    // 16. Ambient fauna (0097..0100 + ISO dragonfly_wings_a mask)
    if (low == "dragonfly_body" || low == "dragonfly_wings" ||
        low == "dragonfly_wings_a" || low == "fish" || low == "fish_a") {
        const bool isAlpha = (low == "dragonfly_wings" || low == "dragonfly_wings_a" || hasAlphaSuffix);
        return {TextureVisualCategory::AmbientFauna,
                isAlpha ? VisualDrawPass::WorldAlphaTest : VisualDrawPass::WorldOpaque,
                isAlpha ? "branches" : "bark", isAlpha, false, false};
    }

    // 17. World props (0285..0298; 0209-Mollusk_shell is routed above via surface_flora.hpp)
    if (low == "time_portal" || low == "time portal" || low == "portal_temp") {
        return {TextureVisualCategory::WorldProp, VisualDrawPass::WorldAlphaBlend, "no_fog", true, true, false};
    }
    if (low == "kiosk_screen" || low == "kiosk screen") {
        return {TextureVisualCategory::WorldProp, VisualDrawPass::WorldOpaque, "no_fog", false, true, false};
    }
    if (low == "skeletal_remains_mask" || low == "skeletal remains mask") {
        return {TextureVisualCategory::WorldProp, VisualDrawPass::WorldAlphaTest, "branches", true, false, false};
    }
    if (low == "fallen_log" || low == "fallen log" ||
        low == "haystack_rock" || low == "haystack rock" ||
        low == "haystack_rock_arch" || low == "haystack rock arch" ||
        low == "nest" ||
        low == "skeletal_remains" || low == "skeletal remains" ||
        low == "kiosk_pedastal" || low == "kiosk pedastal" ||
        low == "kiosk_pedestal" || low == "kiosk pedestal" ||
        low == "egg" || low == "eggs" ||
        (low.size() > 5u && low.substr(low.size() - 5u) == "_eggs")) {
        return {TextureVisualCategory::WorldProp, VisualDrawPass::WorldOpaque, "bark", false, false, false};
    }

    // 18. Terrain & gallery architecture (0001..0029 + ISO detail mips & mask variants)
    if (low == "basic_weave_alpha" || low == "glass_fence_a" || low == "transparent_mask") {
        return {TextureVisualCategory::Terrain, VisualDrawPass::WorldAlphaBlend, "alpha", true, true, false};
    }
    if (low == "bark1" || low == "bark2" || low == "bark3" || low == "bark4" ||
        low == "ground1" || low == "ground2" || low == "ground3" || low == "ground4") {
        return {TextureVisualCategory::Terrain, VisualDrawPass::WorldOpaque, "bark", false, false, false};
    }
    if (const TerrainSurfaceRule* terrain = resolveTerrainSurfaceRule(low)) {
        const bool isGlassOrClear = (low == "glass_fence" || low == "transparent");
        const bool isLava = (low == "lava");
        if (isGlassOrClear) {
            return {TextureVisualCategory::Terrain, VisualDrawPass::WorldAlphaBlend, "alpha", true, true, false};
        }
        if (isLava) {
            return {TextureVisualCategory::Terrain, VisualDrawPass::WorldOpaque, "no_fog", false, true, false};
        }
        (void)terrain;
        return {TextureVisualCategory::Terrain, VisualDrawPass::WorldOpaque, "bark", false, false, false};
    }

    return {};
}

} // namespace pp::visuals
