#pragma once

// Clean-room deterministic .SSM model-to-visual-route classifier and draw-batcher
// helper covering all 113 stock corpus models. Reuses surface_flora.hpp,
// equip_visuals.hpp, impact_fx.hpp, and draw_batcher.hpp without duplicating
// material tables.

#include "draw_batcher.hpp"
#include "equip_visuals.hpp"
#include "impact_fx.hpp"
#include "surface_flora.hpp"
#include "weather_sky.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace pp::visuals {

enum class ModelVisualCategory : std::uint8_t {
    Unknown = 0,
    Dinosaur,          // gastonia.SSM .. utahraptor.ssm (9 species)
    TrophyMount,       // *_m_troph.SSM / *_f_troph.SSM (18 mounts)
    TrophySign,        // trophy_sign_*.SSM (9 gallery signs)
    Flora,             // araucaria, conifer, cycad, equisite, metasequoia, Mollusk_shell, sabal, todite, etc.
    AquaticFlora,      // coral_*, Lilly_pad, Lilly_Blossom, seaweed*
    WorldProp,         // Fallen_log, Haystack_rock*, nest, eggs, skeletal_remains
    AmbientFauna,      // dragonfly, fish
    WeaponWorld,       // railgun, rifle, shock_rod, shotgun, shrink_ray, sonic_gun, stasis_gun, tranq*
    WeaponViewmodel,   // v_railgun, v_rifle, v_player, v_weapon, etc.
    EquipmentWorld,    // binoculars, call_box, cover_scent, dino_bait, night_vision, scope, stasis_mine, themal_optics, tsu
    EquipmentBeam,     // call_box_beam, tsu_hologram
    EquipmentOverlay,  // tsu_map, tsu_blip
    CrosshairModel,    // crosshair_binoculars, crosshair_scope, crosshair_full, crosshair_indicator, bak_*
    ProjectileFx,      // dart, muzzle_flash, rail_trail, shock_arc, shrink_arc, sonic_projectile, stasis_effect, stasis_projectile
    CelestialBody,     // Celestial Body.SSM (0x006021B4)
    Portal,            // time portal.SSM, time portal_bak.SSM, portal_temp.SSM (SClaimPortal)
};

inline constexpr std::string_view modelVisualCategoryKey(ModelVisualCategory cat) noexcept {
    switch (cat) {
    case ModelVisualCategory::Unknown:          return "unknown";
    case ModelVisualCategory::Dinosaur:         return "dinosaur";
    case ModelVisualCategory::TrophyMount:      return "trophy_mount";
    case ModelVisualCategory::TrophySign:       return "trophy_sign";
    case ModelVisualCategory::Flora:            return "flora";
    case ModelVisualCategory::AquaticFlora:     return "aquatic_flora";
    case ModelVisualCategory::WorldProp:        return "world_prop";
    case ModelVisualCategory::AmbientFauna:     return "ambient_fauna";
    case ModelVisualCategory::WeaponWorld:      return "weapon_world";
    case ModelVisualCategory::WeaponViewmodel:  return "weapon_viewmodel";
    case ModelVisualCategory::EquipmentWorld:   return "equipment_world";
    case ModelVisualCategory::EquipmentBeam:    return "equipment_beam";
    case ModelVisualCategory::EquipmentOverlay: return "equipment_overlay";
    case ModelVisualCategory::CrosshairModel:   return "crosshair_model";
    case ModelVisualCategory::ProjectileFx:     return "projectile_fx";
    case ModelVisualCategory::CelestialBody:    return "celestial_body";
    case ModelVisualCategory::Portal:           return "portal";
    }
    return "unknown";
}

struct ModelVisualRoute {
    ModelVisualCategory category = ModelVisualCategory::Unknown;
    VisualDrawPass pass = VisualDrawPass::WorldOpaque;
    std::string_view materialStem = "bark";
    bool noFog = false;
    bool floatingOnWater = false;
    bool isViewmodel = false;
    bool isLegacyBackup = false;
};

namespace detail {

inline std::string normalizeModelStem(std::string_view nameOrPath) {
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
    if (low.size() > 4u && low.substr(low.size() - 4u) == ".ssm") {
        low.resize(low.size() - 4u);
    }
    return low;
}

inline bool isStockWeaponModelStem(std::string_view lowStem) noexcept {
    return lowStem == "railgun" || lowStem == "rifle" || lowStem == "shock_rod" ||
           lowStem == "shotgun" || lowStem == "shrink_ray" || lowStem == "sonic_gun" ||
           lowStem == "stasis_gun" || lowStem == "tranquilizer_pistol" ||
           lowStem == "tranquilizer pistol" || lowStem == "tranquilizer_rifle" ||
           lowStem == "weapon";
}

inline bool isStockEquipmentModelStem(std::string_view lowStem) noexcept {
    return lowStem == "binoculars" || lowStem == "call_box" || lowStem == "cover_scent" ||
           lowStem == "dino_bait" || lowStem == "night_vision" || lowStem == "scope" ||
           lowStem == "stasis_mine" || lowStem == "themal_optics" ||
           lowStem == "thermal_optics" || lowStem == "tsu";
}

} // namespace detail

// Deterministically resolves any stock corpus .SSM filename or stem into its
// visual category, draw pass, and stock .sss material script tag.
inline ModelVisualRoute resolveModelVisualRoute(std::string_view modelNameOrPath) noexcept {
    const std::string low = detail::normalizeModelStem(modelNameOrPath);
    if (low.empty()) {
        return {};
    }

    // 1. Celestial body (0x006021B4: "Celestial Body.SSM")
    if (low == "celestial body") {
        return {ModelVisualCategory::CelestialBody, VisualDrawPass::Sky, "no_fog", true, false, false, false};
    }

    // 2. Time / claim portals (SClaimPortal, vt=0x005C15A8)
    if (low == "time portal" || low == "portal_temp") {
        return {ModelVisualCategory::Portal, VisualDrawPass::WorldAlphaBlend, "no_fog", true, false, false, false};
    }
    if (low == "time portal_bak") {
        return {ModelVisualCategory::Portal, VisualDrawPass::WorldAlphaBlend, "no_fog", true, false, false, true};
    }

    // 3. Crosshair 3D models (crosshair.sss)
    if (low == "crosshair_binoculars" || low == "crosshair_scope" ||
        low == "crosshair_full" || low == "crosshair_indicator") {
        return {ModelVisualCategory::CrosshairModel, VisualDrawPass::Overlay, "crosshair", true, false, false, false};
    }
    if (low == "bak_crosshair_full" || low == "bak_crosshair_indicator") {
        return {ModelVisualCategory::CrosshairModel, VisualDrawPass::Overlay, "crosshair", true, false, false, true};
    }

    // 4. Equipment beams / holograms / TSU overlays
    if (low == "call_box_beam" || low == "tsu_hologram") {
        return {ModelVisualCategory::EquipmentBeam, VisualDrawPass::WorldAlphaBlend, "no_fog", true, false, false, false};
    }
    if (low == "tsu_map" || low == "tsu_blip") {
        return {ModelVisualCategory::EquipmentOverlay, VisualDrawPass::Overlay, "tsu", true, false, false, false};
    }

    // 5. Projectiles, muzzle flashes, rail trails, arcs & stasis fields
    if (low == "muzzle_flash" || low == "rail_trail" || low == "shock_arc" ||
        low == "shrink_arc" || low == "stasis_effect" || low == "stasis_projectile" ||
        low == "sonic_projectile") {
        return {ModelVisualCategory::ProjectileFx, VisualDrawPass::WorldAlphaBlend, "no_fog", true, false, false, false};
    }
    if (low == "dart") {
        return {ModelVisualCategory::ProjectileFx, VisualDrawPass::WorldOpaque, "bark", false, false, false, false};
    }

    // 6. Trophy mounts (*_m_troph.SSM / *_f_troph.SSM)
    if (parseTrophyMountStem(low).has_value()) {
        return {ModelVisualCategory::TrophyMount, VisualDrawPass::WorldOpaque, "bark", false, false, false, false};
    }

    // 7. Trophy room gallery signs (trophy_sign_*.SSM)
    if (low.rfind("trophy_sign_", 0u) == 0u) {
        return {ModelVisualCategory::TrophySign, VisualDrawPass::WorldOpaque, "bark", false, false, false, false};
    }

    // 8. Dinosaurs (9 stock species)
    if (resolveDinoSkinPrefix(low) != nullptr) {
        return {ModelVisualCategory::Dinosaur, VisualDrawPass::WorldOpaque, "bark", false, false, false, false};
    }

    // 9. First-person viewmodels (v_*.SSM)
    if (low.rfind("v_", 0u) == 0u) {
        const std::string_view suffix = std::string_view(low).substr(2u);
        if (suffix == "tsu") {
            // tsu.sss sets TXT-SortType="Alpha", TXT-RSAlphaBlend="Yes", TXT-RSZWrite="False", TXT-RSZTest="False"
            // (matching submitEquipVisual's submitAuto(cache, "tsu", ...)).
            return {ModelVisualCategory::WeaponViewmodel, VisualDrawPass::WorldAlphaBlend, "tsu", false, false, true, false};
        }
        if (suffix == "player" || detail::isStockWeaponModelStem(suffix) ||
            detail::isStockEquipmentModelStem(suffix)) {
            return {ModelVisualCategory::WeaponViewmodel, VisualDrawPass::WorldOpaque, "bark", false, false, true, false};
        }
    }

    // 10. World weapons & equipment
    if (detail::isStockWeaponModelStem(low)) {
        return {ModelVisualCategory::WeaponWorld, VisualDrawPass::WorldOpaque, "bark", false, false, false, false};
    }
    if (detail::isStockEquipmentModelStem(low)) {
        const bool isTsu = (low == "tsu");
        const std::string_view mat = isTsu ? "tsu" : "bark";
        const VisualDrawPass pass = isTsu ? VisualDrawPass::WorldAlphaBlend : VisualDrawPass::WorldOpaque;
        return {ModelVisualCategory::EquipmentWorld, pass, mat, false, false, false, false};
    }

    // 11. Floating water plants & aquatic flora
    if (low == "lilly_pad" || low == "lilly_blossom") {
        // alpha.sss sets TXT-RSFog="No".
        return {ModelVisualCategory::AquaticFlora, VisualDrawPass::Water, "alpha", true, true, false, false};
    }
    if (low == "coral_cluster" || low == "coral_fan" || low == "coral_red") {
        // alpha.sss sets TXT-RSAlphaBlend="Yes", TXT-RSZWrite="No", TXT-SortType="Alpha", TXT-RSFog="No".
        return {ModelVisualCategory::AquaticFlora, VisualDrawPass::WorldAlphaBlend, "alpha", true, false, false, false};
    }

    // 12. Land & underwater flora (reusing surface_flora.hpp rule table)
    if (low == "todite") {
        return {ModelVisualCategory::Flora, VisualDrawPass::WorldAlphaTest, "todite", false, false, false, false};
    }
    if (const FloraAssetRule* rule = resolveFloraAssetRule(low)) {
        const bool isAquatic = (rule->isFloating ||
                                rule->renderClass == FloraRenderClass::UnderwaterCoral ||
                                rule->renderClass == FloraRenderClass::UnderwaterSeaweed);
        ModelVisualRoute out{};
        out.category = isAquatic ? ModelVisualCategory::AquaticFlora
                                 : ModelVisualCategory::Flora;
        if (rule->isFloating) {
            out.pass = VisualDrawPass::Water;
        } else if (rule->renderClass == FloraRenderClass::Bark) {
            out.pass = VisualDrawPass::WorldOpaque;
        } else if (rule->renderClass == FloraRenderClass::Branches ||
                   rule->renderClass == FloraRenderClass::Todite) {
            out.pass = VisualDrawPass::WorldAlphaTest;
        } else {
            // AlphaProp / UnderwaterCoral / UnderwaterSeaweed use alpha.sss (alpha blend).
            out.pass = VisualDrawPass::WorldAlphaBlend;
        }
        out.materialStem = floraMaterialTagStem(rule->renderClass);
        // alpha.sss explicitly sets TXT-RSFog="No"; bark/branches/todite keep fog enabled.
        out.noFog = (out.materialStem == "alpha");
        out.floatingOnWater = rule->isFloating;
        return out;
    }

    // 13. Ambient fauna
    if (low == "dragonfly") {
        // Aligns with texture_routing.hpp dragonfly_wings (branches.sss: AlphaTest, fog enabled).
        return {ModelVisualCategory::AmbientFauna, VisualDrawPass::WorldAlphaTest, "branches", false, false, false, false};
    }
    if (low == "fish") {
        return {ModelVisualCategory::AmbientFauna, VisualDrawPass::WorldOpaque, "bark", false, false, false, false};
    }

    // 14. World props (fallen logs, rocks, nests, eggs, skeletal remains;
    // Mollusk_shell is routed above via surface_flora.hpp as AlphaProp)
    if (low == "fallen_log" || low == "haystack_rock" || low == "haystack_rock_arch" ||
        low == "nest" || low == "eggs" || low == "skeletal_remains") {
        return {ModelVisualCategory::WorldProp, VisualDrawPass::WorldOpaque, "bark", false, false, false, false};
    }

    return {};
}

// Submits any corpus .SSM model to RenderDrawBatcher using its resolved route.
// Returns false only when the model stem is unrecognized.
inline bool submitModelByStem(RenderDrawBatcher& batcher,
                              const VisualMaterialCache& cache,
                              std::string_view modelNameOrPath,
                              std::uint32_t meshId,
                              float cameraDistance,
                              std::uint16_t materialId = 0) {
    const ModelVisualRoute route = resolveModelVisualRoute(modelNameOrPath);
    if (route.category == ModelVisualCategory::Unknown) {
        return false;
    }
    const float safeCameraDistance =
        (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 0.0f;
    batcher.submit(route.pass,
                   cache,
                   route.materialStem,
                   meshId,
                   materialId,
                   safeCameraDistance);
    return true;
}

// ---------------------------------------------------------------------------
// SClaimPortal visual state machine (vt=0x005C15A8)
// Grounded in SClaimPortal::vtable[24] (0x00425727):
//   - Checks actor isAnimating() (0x518750); if non-zero, returns early.
//   - If phase ([this+0x1b0]) == 0: calls playAnim(0, 1.0f, 0x10, 0, 0, 1)
//     (0x517ed0) and sets [this+0x1b0] = 1.
//   - Else ([this+0x1b0] != 0): notifies owner ([this+0x1ac]) to finalize
//     claim and retires the portal actor.
// ---------------------------------------------------------------------------

enum class ClaimPortalPhase : std::uint8_t {
    WaitingToOpen = 0, // [this+0x1b0] == 0
    Opening = 1,       // [this+0x1b0] == 1, waiting for open anim completion
    Claimed = 2,       // claim finalized, portal actor retired
};

struct ClaimPortalAnimCommand {
    bool issued = false;
    std::int32_t animIndex = 0;  // 0
    float speed = 1.0f;          // 0x3f800000
    std::uint32_t flags = 0x10u; // 0x10
    std::int32_t param4 = 0;
    std::int32_t param5 = 0;
    std::int32_t param6 = 1;     // 1
};

struct ClaimPortalStepResult {
    ClaimPortalAnimCommand playCommand{};
    bool shouldFinalizeClaim = false;
};

struct ClaimPortalVisualState {
    ClaimPortalPhase phase = ClaimPortalPhase::WaitingToOpen;
    bool animPlaying = false;
    std::string_view modelStem = "time portal";

    ClaimPortalStepResult step() noexcept {
        ClaimPortalStepResult out{};
        if (phase == ClaimPortalPhase::Claimed || animPlaying) {
            return out;
        }
        if (phase == ClaimPortalPhase::WaitingToOpen) {
            out.playCommand.issued = true;
            animPlaying = true;
            phase = ClaimPortalPhase::Opening;
            return out;
        }
        // phase == Opening && !animPlaying -> finalize claim & retire portal.
        phase = ClaimPortalPhase::Claimed;
        out.shouldFinalizeClaim = true;
        return out;
    }

    void notifyAnimCompleted() noexcept {
        animPlaying = false;
    }

    bool isVisible() const noexcept {
        return phase != ClaimPortalPhase::Claimed;
    }

    void reset() noexcept {
        phase = ClaimPortalPhase::WaitingToOpen;
        animPlaying = false;
    }
};

// Submits a claim portal model when still visible (not yet Claimed).
inline bool submitClaimPortal(RenderDrawBatcher& batcher,
                              const VisualMaterialCache& cache,
                              const ClaimPortalVisualState& portal,
                              std::uint32_t meshId,
                              float cameraDistance,
                              std::uint16_t materialId = 0) {
    if (!portal.isVisible()) {
        return false;
    }
    return submitModelByStem(batcher, cache, portal.modelStem, meshId, cameraDistance, materialId);
}

} // namespace pp::visuals
