#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "draw_batcher.hpp"
#include "weather_sky.hpp"

namespace pp::visuals {

// ---------------------------------------------------------------------------
// Equipment visual definitions (Equip.sss, 0x005F66C8: "exec Equip.sss") and
// optics overlay asset bindings (binoculars, scope, night vision, thermal, TSU)
// ---------------------------------------------------------------------------

enum class OpticsOverlayKind : std::uint8_t {
    None = 0,
    Binoculars = 1,
    WeaponScope = 2,
    NightVision = 3,
    ThermalOptics = 4,
};

inline constexpr const char* opticsOverlayKey(OpticsOverlayKind kind) noexcept {
    switch (kind) {
    case OpticsOverlayKind::None:
        return "";
    case OpticsOverlayKind::Binoculars:
        return "Binoculars"; // 0x005F4A08 / 0x005F1698
    case OpticsOverlayKind::WeaponScope:
        return "Scope"; // 0x005F4A58 / 0x005F40EC
    case OpticsOverlayKind::NightVision:
        return "NightVisionBinocs"; // 0x005F1F80 / 0x005F4A38
    case OpticsOverlayKind::ThermalOptics:
        return "ThermalOptics"; // 0x005F4A28 / 0x005F4AB4
    }
    return "";
}

namespace detail {

// Strips optional "file;" prefix, directory path, file extension, and leading
// 4-digit archive prefix ("file;0140-thermal.stx" -> "thermal"), lowercase.
inline std::string normalizeEquipAssetKey(std::string_view input) {
    const std::size_t slash = input.find_last_of("/\\");
    if (slash != std::string_view::npos) {
        input = input.substr(slash + 1u);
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
        input = input.substr(0u, dot);
    }
    if (input.size() > 5u && input[4] == '-' &&
        input[0] >= '0' && input[0] <= '9' &&
        input[1] >= '0' && input[1] <= '9' &&
        input[2] >= '0' && input[2] <= '9' &&
        input[3] >= '0' && input[3] <= '9') {
        input.remove_prefix(5u);
    }
    return toLowerAscii(input);
}

} // namespace detail

inline OpticsOverlayKind classifyOpticsOverlay(std::string_view nameOrCommand) noexcept {
    const std::string low = detail::normalizeEquipAssetKey(nameOrCommand);
    if (low == "binoculars" || low == "binoc" || low == "sdebinoc" ||
        low == "sdebinoculars" || low == "usebinoculars" ||
        low == "crosshair_binoculars") {
        return OpticsOverlayKind::Binoculars;
    }
    if (low == "weaponscope" || low == "scope" || low == "sdeweaponscope" ||
        low == "sdescope" || low == "usescope" || low == "normal_scope" ||
        low == "crosshair_scope") {
        return OpticsOverlayKind::WeaponScope;
    }
    if (low == "nightvision" || low == "nightvisionbinocs" || low == "night_vision" ||
        low == "usenightvision" || low == "sdenightvision") {
        return OpticsOverlayKind::NightVision;
    }
    if (low == "thermaloptics" || low == "thermal_optics" || low == "themal_optics" ||
        low == "thermal" || low == "usethermal" || low == "sdethermaloptics" ||
        low == "sdethermal") {
        return OpticsOverlayKind::ThermalOptics;
    }
    return OpticsOverlayKind::None;
}

struct EquipVisualSpec {
    std::string objectName;
    std::string displayName;
    std::string ssmSource;
    std::string ssmClass;
    std::string ssmName;
    float ssmScale = 1.0f;
    float range = 0.0f;
    float stun = 0.0f;
    float ammo = 0.0f;
    std::int32_t price = 0;
    std::int32_t baseEpisode = 0;
    std::int32_t subEpisode = 0;
    OpticsOverlayKind opticsKind = OpticsOverlayKind::None;
};

struct EquipVisualTable {
    std::vector<EquipVisualSpec> entries;

    const EquipVisualSpec* findByObjectName(std::string_view objectName) const noexcept {
        const std::string want = detail::toLowerAscii(objectName);
        for (const auto& e : entries) {
            if (detail::toLowerAscii(e.objectName) == want) {
                return &e;
            }
        }
        return nullptr;
    }

    const EquipVisualSpec* findBySsmName(std::string_view ssmName) const noexcept {
        const std::string want = detail::normalizeEquipAssetKey(ssmName);
        if (want.empty()) {
            return nullptr;
        }
        for (const auto& e : entries) {
            if (!e.ssmName.empty() && detail::normalizeEquipAssetKey(e.ssmName) == want) {
                return &e;
            }
        }
        return nullptr;
    }
};

inline EquipVisualTable parseEquipVisualSss(std::string_view text) {
    EquipVisualTable table{};
    const auto doc = pp::sss::parse(text);

    for (const auto& obj : doc.objects()) {
        std::string_view baseView;
        EquipVisualSpec spec{};
        spec.objectName = detail::stripInheritanceBase(obj.name, &baseView);
        if (spec.objectName.empty()) {
            continue;
        }
        for (const auto& field : obj.fields) {
            const std::string key = detail::toLowerAscii(field.key);
            if (key == "name") {
                spec.displayName = detail::valueToString(field.value);
            } else if (key == "ssmsource") {
                spec.ssmSource = detail::valueToString(field.value);
            } else if (key == "ssmclass") {
                spec.ssmClass = detail::valueToString(field.value);
            } else if (key == "ssmname") {
                spec.ssmName = detail::valueToString(field.value);
            } else if (key == "ssmscale") {
                spec.ssmScale = detail::valueToFloat(field.value, spec.ssmScale);
            } else if (key == "range") {
                spec.range = detail::valueToFloat(field.value, spec.range);
            } else if (key == "stun") {
                spec.stun = detail::valueToFloat(field.value, spec.stun);
            } else if (key == "ammo") {
                spec.ammo = detail::valueToFloat(field.value, spec.ammo);
            } else if (key == "price") {
                spec.price = detail::valueToInt32(field.value, spec.price);
            } else if (key == "baseepisode") {
                spec.baseEpisode = detail::valueToInt32(field.value, spec.baseEpisode);
            } else if (key == "subepisode") {
                spec.subEpisode = detail::valueToInt32(field.value, spec.subEpisode);
            }
        }
        spec.opticsKind = classifyOpticsOverlay(spec.objectName);
        if (spec.opticsKind == OpticsOverlayKind::None && !spec.ssmName.empty()) {
            spec.opticsKind = classifyOpticsOverlay(spec.ssmName);
        }
        table.entries.push_back(std::move(spec));
    }
    return table;
}

// ---------------------------------------------------------------------------
// Verified corpus STX/SSM bindings for all 9 stock Equip.sss items
// ---------------------------------------------------------------------------

inline constexpr std::array<std::string_view, 9> kStockTsuTextureStems{
    "tsu",
    "tsu_beam",
    "tsu_blip_dino",
    "tsu_blip_goal",
    "tsu_blip_item",
    "tsu_blip_player",
    "tsu_compass",
    "tsu_key",
    "tsu_map",
};

struct EquipAssetBinding {
    std::string_view objectName;
    std::string_view ssmName;
    std::string_view worldModelStem;
    std::string_view viewmodelStem;
    std::string_view overlayModelStem;
    std::string_view beamModelStem;
    std::string_view iconTextureStem;
    std::string_view overlayTextureStem;
    std::string_view overlayMaterialStem;
    OpticsOverlayKind opticsKind = OpticsOverlayKind::None;
    float defaultSsmScale = 1.0f;
};

inline constexpr std::array<EquipAssetBinding, 9> kStockEquipAssetBindings{{
    // CallBox: world/viewmodel + holographic call_box_beam.SSM
    {"CallBox", "Callbox", "call_box", "v_call_box", "", "call_box_beam", "call_box", "", "no_fog",
     OpticsOverlayKind::None, 1.15f},
    // Binoculars: crosshair_binoculars.SSM (0x005F1BA4)
    {"Binoculars", "Binoculars", "binoculars", "", "crosshair_binoculars", "", "binoculars", "",
     "crosshair", OpticsOverlayKind::Binoculars, 3.0f},
    // WeaponScope: crosshair_scope.SSM (0x005F1B74)
    {"WeaponScope", "Scope", "scope", "", "crosshair_scope", "", "scope", "", "crosshair",
     OpticsOverlayKind::WeaponScope, 2.5f},
    // DinoBait: world/viewmodel
    {"DinoBait", "Bait", "dino_bait", "v_dino_bait", "", "", "dino_bait", "", "",
     OpticsOverlayKind::None, 1.1f},
    // Nightvision: night_vision.ssm / 0178-night_vision.stx
    {"Nightvision", "NightVisionBinocs", "night_vision", "", "", "", "night_vision", "",
     "crosshair_add", OpticsOverlayKind::NightVision, 3.0f},
    // StasisMine: world/viewmodel
    {"StasisMine", "StasisMine", "stasis_mine", "v_stasis_mine", "", "", "stasis_mine", "", "",
     OpticsOverlayKind::None, 1.65f},
    // ThermalOptics: themal_optics.ssm (stock typo) + 0183-thermal_optics.stx + 0140-thermal.stx overlay LUT/ramp
    {"ThermalOptics", "ThermalOptics", "themal_optics", "", "", "", "thermal_optics", "thermal",
     "crosshair_multiply", OpticsOverlayKind::ThermalOptics, 3.0f},
    // MappingDevice (TSU): world/viewmodel + tsu_hologram / tsu_map / tsu_blip + tsu.sss
    {"MappingDevice", "TSU", "tsu", "v_tsu", "tsu_map", "tsu_hologram", "tsu", "tsu_map", "tsu",
     OpticsOverlayKind::None, 1.0f},
    // CoverScent: cover_scent.SSM + 0176-cover_scent.stx
    {"CoverScent", "CoverScent", "cover_scent", "", "", "", "cover_scent", "", "",
     OpticsOverlayKind::None, 1.8f},
}};

inline const EquipAssetBinding* resolveEquipAssetBinding(std::string_view nameOrSsmName) noexcept {
    const std::string low = detail::normalizeEquipAssetKey(nameOrSsmName);
    if (low.empty()) {
        return nullptr;
    }
    for (const auto& b : kStockEquipAssetBindings) {
        if (detail::toLowerAscii(b.objectName) == low || detail::toLowerAscii(b.ssmName) == low) {
            return &b;
        }
    }
    // Common alias matching (e.g. viewmodel/script stems, class names, use* commands).
    if (low == "call_box" || low == "v_call_box" || low == "callbox" ||
        low == "sdecallbox" || low == "usecallbox") {
        return &kStockEquipAssetBindings[0];
    }
    if (low == "binoc" || low == "sdebinoc" || low == "sdebinoculars" ||
        low == "usebinoculars" || low == "crosshair_binoculars") {
        return &kStockEquipAssetBindings[1];
    }
    if (low == "usescope" || low == "sdeweaponscope" || low == "sdescope" ||
        low == "crosshair_scope" || low == "normal_scope") {
        return &kStockEquipAssetBindings[2];
    }
    if (low == "dino_bait" || low == "v_dino_bait" || low == "dinobait" ||
        low == "bait" || low == "sdedinobait" || low == "usebait") {
        return &kStockEquipAssetBindings[3];
    }
    if (low == "night_vision" || low == "usenightvision" || low == "sdenightvision" ||
        low == "nightvisionbinocs") {
        return &kStockEquipAssetBindings[4];
    }
    if (low == "stasis_mine" || low == "v_stasis_mine" || low == "stasismine" ||
        low == "mine" || low == "sdestasismine" || low == "usestasismine") {
        return &kStockEquipAssetBindings[5];
    }
    if (low == "thermal_optics" || low == "themal_optics" || low == "usethermal" ||
        low == "thermal" || low == "sdethermaloptics" || low == "sdethermal") {
        return &kStockEquipAssetBindings[6];
    }
    if (low == "v_tsu" || low == "tsu_map" || low == "tsu_hologram" ||
        low == "tsu" || low == "sdemappingdevice") {
        return &kStockEquipAssetBindings[7];
    }
    if (low == "cover_scent" || low == "coverscent" || low == "sdecoverscent") {
        return &kStockEquipAssetBindings[8];
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Optics overlay draw descriptors & batcher helpers
// ---------------------------------------------------------------------------

struct OpticsOverlayDrawDesc {
    OpticsOverlayKind kind = OpticsOverlayKind::None;
    bool active = false;
    std::string_view overlayModelStem;
    std::string_view overlayTextureStem;
    std::string_view materialStem;
    std::array<std::uint8_t, 3> tintRgb{255, 255, 255};
    float opacity01 = 1.0f;
    bool disablesFog = true;
};

inline OpticsOverlayDrawDesc buildOpticsOverlayDraw(OpticsOverlayKind kind,
                                                    float intensity01 = 1.0f) noexcept {
    OpticsOverlayDrawDesc desc{};
    desc.kind = kind;
    const float safeIntensity = std::isfinite(intensity01) ? intensity01 : 0.0f;
    const float clamped = std::clamp(safeIntensity, 0.0f, 1.0f);
    if (kind == OpticsOverlayKind::None || clamped <= 0.0f) {
        desc.opacity01 = 0.0f;
        return desc;
    }
    desc.active = true;
    desc.opacity01 = clamped;
    desc.disablesFog = true;
    switch (kind) {
    case OpticsOverlayKind::Binoculars:
        desc.overlayModelStem = "crosshair_binoculars";
        desc.materialStem = "crosshair";
        desc.tintRgb = {255, 255, 255};
        break;
    case OpticsOverlayKind::WeaponScope:
        desc.overlayModelStem = "crosshair_scope";
        desc.materialStem = "crosshair";
        desc.tintRgb = {255, 255, 255};
        break;
    case OpticsOverlayKind::NightVision:
        // PLACEHOLDER: pending original binary parity (exact NV green tint & gain curve)
        desc.materialStem = "crosshair_add";
        desc.tintRgb = {64, 255, 96};
        break;
    case OpticsOverlayKind::ThermalOptics:
        // PLACEHOLDER: pending original binary parity (exact thermal tint & ramp weighting)
        desc.overlayTextureStem = "thermal";
        desc.materialStem = "crosshair_multiply";
        desc.tintRgb = {255, 160, 64};
        break;
    case OpticsOverlayKind::None:
        desc.active = false;
        break;
    }
    return desc;
}

// Submits an equipment world/beam draw pair into RenderDrawBatcher:
// - World model uses material "bark" (opaque) or "tsu" when MappingDevice.
// - Beam/hologram model (call_box_beam / tsu_hologram) routes into WorldAlphaBlend
//   with "no_fog" so holographic beams remain crisp through storm fog.
inline std::size_t submitEquipVisual(RenderDrawBatcher& batcher,
                                     const VisualMaterialCache& cache,
                                     const EquipAssetBinding& binding,
                                     bool includeBeam,
                                     float cameraDistance,
                                     std::uint32_t& nextMeshId) {
    std::size_t submitted = 0u;
    const float safeCameraDistance =
        (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 1.0f;
    if (!binding.worldModelStem.empty()) {
        const std::string_view worldMat =
            (binding.objectName == "MappingDevice") ? "tsu" : "bark";
        batcher.submitAuto(cache, worldMat, nextMeshId++, 500u, safeCameraDistance);
        ++submitted;
    }
    if (includeBeam && !binding.beamModelStem.empty()) {
        batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "no_fog", nextMeshId++, 501u,
                       safeCameraDistance);
        ++submitted;
    }
    return submitted;
}

// Submits an active optics overlay into VisualDrawPass::Overlay.
inline bool submitOpticsOverlay(RenderDrawBatcher& batcher,
                                const VisualMaterialCache& cache,
                                OpticsOverlayKind kind,
                                float intensity01,
                                std::uint32_t& nextMeshId) {
    const OpticsOverlayDrawDesc desc = buildOpticsOverlayDraw(kind, intensity01);
    if (!desc.active) {
        return false;
    }
    batcher.submit(VisualDrawPass::Overlay, cache, desc.materialStem, nextMeshId++, 510u, 0.0f);
    return true;
}

// ---------------------------------------------------------------------------
// 3D crosshair visual state controller (SDECrosshair, vt=0x005C1B30)
// Grounded in:
//   - SDECrosshair::vtable[2] (0x00441116): showweapon/setscopefov/setbinoc/setscope
//   - SDECrosshair::vtable[4] (0x0044010A): bar_right_10.. sub-part state slots
//   - Strings: 0x005F1B2C crosshair_indicator, 0x005F1BDC bar_right_10,
//     0x005F1BEC bar_right_20, 0x005F1D04 icon_ammo, 0x005F1D68 reticle_dot,
//     0x005F1D74 reticle_red, 0x005F1D80 reticle_green, 0x005F1D90 showweapon,
//     0x005F1D9C setscopefov, 0x005F1DA8 setbinoc, 0x005F1DC8 setscope.
// ---------------------------------------------------------------------------

enum class CrosshairReticleKind : std::uint8_t {
    Dot = 0,
    Red = 1,
    Green = 2,
};

inline constexpr const char* crosshairReticleKey(CrosshairReticleKind kind) noexcept {
    switch (kind) {
    case CrosshairReticleKind::Dot:   return "reticle_dot";   // 0x005F1D68
    case CrosshairReticleKind::Red:   return "reticle_red";   // 0x005F1D74
    case CrosshairReticleKind::Green: return "reticle_green"; // 0x005F1D80
    }
    return "reticle_dot";
}

inline constexpr std::array<std::string_view, 10> kStockCrosshairBarPartNames{
    "bar_right_10",  // 0x005F1BDC
    "bar_right_20",  // 0x005F1BEC
    "bar_right_30",
    "bar_right_40",
    "bar_right_50",
    "bar_right_60",
    "bar_right_70",
    "bar_right_80",
    "bar_right_90",
    "bar_right_100",
};

// SDECrosshair::vtable[14] (0x004413AD) rangefinder query constants.
inline constexpr std::uint32_t kStockCrosshairRangefinderCooldownMs = 250u;   // 0xfa at 0x00441449
inline constexpr float kStockCrosshairRangefinderMaxDist = 1024.0f;         // 0x44800000 at 0x004414EB
inline constexpr float kStockCrosshairRangefinderNoHit = -1.0f;             // 0xbf800000 at 0x0044143D

struct CrosshairVisualState {
    bool isBinoculars = false;          // [this+0xb4] (setbinoc "yes")
    bool isScope = false;               // [this+0xb0] (setscope "yes")
    std::int32_t altPaletteMode = 0;    // [this+0xb8] (== 1 shifts slot indices by +3)
    std::int32_t barLevel = 0;          // [this+0xbc] (segments with idx >= barLevel hidden)
    std::int32_t indicatorActive = 0;   // [this+0xa4] (> 0 forces active slot index)
    std::int32_t scopeFovDeg = 0;       // [this+0xc8] (setscopefov)
    CrosshairReticleKind reticle = CrosshairReticleKind::Dot;
    std::uint32_t lastRangefinderQueryMs = 0; // [0x0070ECC0]
    float lastRangefinderDistance = kStockCrosshairRangefinderNoHit;
    bool hasRangefinderQuery = false;

    // SDECrosshair::vtable[14] (0x004413AD): throttles rangefinder queries
    // to strictly after lastQueryMs + 0xfa (250 ms).
    bool canQueryRangefinder(std::uint32_t nowMs) const noexcept {
        if (!hasRangefinderQuery) {
            return true;
        }
        return static_cast<std::uint32_t>(nowMs - lastRangefinderQueryMs) >
               kStockCrosshairRangefinderCooldownMs;
    }

    // Records a rangefinder result if the cooldown has elapsed.
    // Returns true if the query ran (distance updated), false if throttled.
    bool recordRangefinderSample(std::uint32_t nowMs, float distance) noexcept {
        if (!canQueryRangefinder(nowMs)) {
            return false;
        }
        hasRangefinderQuery = true;
        lastRangefinderQueryMs = nowMs;
        if (!std::isfinite(distance) || distance < 0.0f ||
            distance > kStockCrosshairRangefinderMaxDist) {
            lastRangefinderDistance = kStockCrosshairRangefinderNoHit;
        } else {
            lastRangefinderDistance = distance;
        }
        return true;
    }

    void resetRangefinder() noexcept {
        lastRangefinderQueryMs = 0;
        lastRangefinderDistance = kStockCrosshairRangefinderNoHit;
        hasRangefinderQuery = false;
    }

    // SDECrosshair::vtable[2] (0x00441116) "showweapon" (0x005F1D90):
    // returns false when in binoculars ([+0xb4]==1) or scope ([+0xb0]==1) mode.
    bool shouldShowWeapon() const noexcept {
        if (isBinoculars || isScope) {
            return false;
        }
        return true;
    }

    OpticsOverlayKind activeOpticsKind() const noexcept {
        if (isBinoculars) {
            return OpticsOverlayKind::Binoculars;
        }
        if (isScope) {
            return OpticsOverlayKind::WeaponScope;
        }
        return OpticsOverlayKind::None;
    }

    // Dispatches SDECrosshair::vtable[2] (0x00441116) string commands.
    // Returns 1/0 for "showweapon", 0 otherwise.
    std::int32_t handleCommand(std::string_view cmd, std::string_view arg = {}) noexcept {
        const std::string lowCmd = detail::toLowerAscii(cmd);
        if (lowCmd == "showweapon") {
            return shouldShowWeapon() ? 1 : 0;
        }
        if (lowCmd == "setscopefov") {
            const std::string argStr(arg);
            char* end = nullptr;
            const long long parsed = std::strtoll(argStr.c_str(), &end, 10);
            if (end && end != argStr.c_str()) {
                constexpr long long kMinI32 = static_cast<long long>(std::numeric_limits<std::int32_t>::min());
                constexpr long long kMaxI32 = static_cast<long long>(std::numeric_limits<std::int32_t>::max());
                scopeFovDeg = static_cast<std::int32_t>(std::clamp<long long>(parsed, kMinI32, kMaxI32));
            }
            return 0;
        }
        if (lowCmd == "setbinoc") {
            isBinoculars = (detail::toLowerAscii(arg) == "yes");
            return 0;
        }
        if (lowCmd == "setscope") {
            isScope = (detail::toLowerAscii(arg) == "yes");
            return 0;
        }
        return 0;
    }

    // SDECrosshair::vtable[4] (0x0044010A):
    // Exact slot-index override order for segment i (0 = bar_right_10, 1 = bar_right_20, ...):
    //   base: active=0, dim=1, hidden=2 (shifted by +3 when altPaletteMode == 1)
    //   1. Start with dim (1 or 4)
    //   2. If barLevel <= segmentIndex -> override to hidden (2 or 5)
    //   3. If indicatorActive > 0      -> override to active (0 or 3)
    std::uint16_t barSegmentSlotIndex(std::int32_t segmentIndex) const noexcept {
        std::uint16_t activeSlot = 0;
        std::uint16_t dimSlot = 1;
        std::uint16_t hiddenSlot = 2;
        if (altPaletteMode == 1) {
            activeSlot = static_cast<std::uint16_t>(activeSlot + 3);
            dimSlot = static_cast<std::uint16_t>(dimSlot + 3);
            hiddenSlot = static_cast<std::uint16_t>(hiddenSlot + 3);
        }
        std::uint16_t slot = dimSlot;
        if (barLevel <= segmentIndex) {
            slot = hiddenSlot;
        }
        if (indicatorActive > 0) {
            slot = activeSlot;
        }
        return slot;
    }

    std::array<std::uint16_t, 10> evaluateBarSegments() const noexcept {
        std::array<std::uint16_t, 10> out{};
        for (std::int32_t i = 0; i < 10; ++i) {
            out[static_cast<std::size_t>(i)] = barSegmentSlotIndex(i);
        }
        return out;
    }
};

// ---------------------------------------------------------------------------
// Scoped weapon visual state controller
// Shared identical layout/command logic across all three scoped weapons:
//   - SDWRail::vtable[2]   (0x00463E2B, vt=0x005C2254):
//       "zoomfov" (0x005F3E20), "zoomed" (0x005F3E28),
//       "loadscope" (0x005F3E34), "usescope" (0x005F3E40)
//   - SDWRifle::vtable[2]  (0x00465025, vt=0x005C22A8):
//       "zoomfov" (0x005F4124), "zoomed" (0x005F412C),
//       "loadscope" (0x005F4134), "usescope" (0x005F4140)
//   - SDWTranqR::vtable[2] (0x00466C68, vt=0x005C24A0):
//       "zoomed" (0x005F469C), "zoomfov" (0x005F46A4),
//       "loadscope" (0x005F46AC), "usescope" (0x005F46B8)
// Common layout:
//   - [this+0x198]: scopeLoaded ("loadscope" sets 1, returns 1)
//   - [this+0x19c]: zoomFov ("zoomfov" returns value)
//   - [this+0x1a0]: zoomed ("zoomed" returns value, "usescope" toggles if loaded)
//   - weaponState ([this+0x80], signed 16-bit) == 3 or 4 auto-clears zoomed = 0.
// ---------------------------------------------------------------------------
inline constexpr std::string_view kStockGfxFastScopesKey = "gfx_fastscopes"; // 0x0060024C
inline constexpr std::string_view kStockScopeIndexCvar = "cl_scopeindex";     // 0x005EEE38
inline constexpr std::string_view kStockLoadScopeCmd = "loadscope";          // 0x005F3E34 / 0x005F4134 / 0x005F46AC / 0x005FABBC
inline constexpr std::string_view kStockUnuseScopeCmd = "unusescope";        // 0x005FAF88

struct RailgunScopeVisualState {
    bool scopeLoaded = false;         // [this+0x198]
    std::int32_t zoomFov = 0;         // [this+0x19c]
    bool zoomed = false;              // [this+0x1a0]
    std::int16_t weaponState = 0;     // [this+0x80]
    bool overlayVisible = false;      // [this+0x1a4] via vtable[17]/[18]

    // SDWRail::vtable[17] (0x00464086): activates overlay ([+0x1a4]) via 0x4723e7(..., 0, 0, 1).
    void activate() noexcept {
        overlayVisible = true;
    }

    // SDWRail::vtable[18] (0x004640C8): deactivates/hides overlay ([+0x1a4]) via 0x4c3ed4.
    void deactivate() noexcept {
        overlayVisible = false;
        zoomed = false;
    }

    void enforceAutoUnzoom() noexcept {
        if (weaponState == 3 || weaponState == 4) {
            zoomed = false;
        }
    }

    // Dispatches SDWRail/SDWRifle/SDWTranqR::vtable[2] string commands.
    // Matches stock auto-unzoom check on weaponState 3/4 before "loadscope"/"usescope".
    std::int32_t handleCommand(std::string_view cmd, std::string_view /*arg*/ = {}) noexcept {
        const std::string lowCmd = detail::toLowerAscii(cmd);
        if (lowCmd == "zoomfov") {
            return zoomFov;
        }
        if (lowCmd == "zoomed") {
            return zoomed ? 1 : 0;
        }
        enforceAutoUnzoom();
        if (lowCmd == "loadscope") {
            scopeLoaded = true;
            return 1;
        }
        if (lowCmd == "usescope") {
            if (scopeLoaded && weaponState != 3 && weaponState != 4) {
                zoomed = !zoomed;
                return zoomed ? 1 : 0;
            }
            return 0;
        }
        if (lowCmd == "unusescope") {
            zoomed = false;
            return 0;
        }
        return 0;
    }

    void syncToCrosshair(CrosshairVisualState& crosshair) const noexcept {
        crosshair.isScope = zoomed;
        if (zoomed && zoomFov > 0) {
            crosshair.scopeFovDeg = zoomFov;
        }
    }
};

using ScopedWeaponVisualState = RailgunScopeVisualState;

// ---------------------------------------------------------------------------
// Shrink-ray arc visual state controller (SDWShrink, vt=0x005C2350)
// Grounded in SDWShrink::vtable[4] (0x00465A8D):
//   - weaponState = word ptr [this+0x80]
//   - inputFlags  = dword ptr [this+0x188]
//   - arcPtr      = dword ptr [this+0x194], active flag = dword ptr [arcPtr+0x14]
//   - If weaponState != 2 -> arc.active = false
//   - Else if (inputFlags & 1) != 0 -> arc.active = true
//   - Else -> arc.active = false
//   - Then advances arc actor timer with dt (0x5184b0).
// ---------------------------------------------------------------------------
struct ShrinkArcVisualState {
    std::int16_t weaponState = 0;   // [this+0x80]
    std::uint32_t inputFlags = 0;   // [this+0x188]
    bool arcActive = false;         // [arc+0x14]
    bool overlayVisible = false;    // [this+0x198] via vtable[17]/[18]
    float arcElapsedSec = 0.0f;

    // SDWShrink::vtable[17] (0x00465EE3): enables overlay ([+0x198]) via 0x4723e7(..., 0, 0, 1).
    void activate() noexcept {
        overlayVisible = true;
    }

    // SDWShrink::vtable[18] (0x00465F25): hides overlay ([+0x198]) via 0x4c3ed4.
    void deactivate() noexcept {
        overlayVisible = false;
        arcActive = false;
    }

    // SDWShrink::vtable[16] (0x00465E87): hides [+0xf8] overlay and stops actor anim (0x518790)
    // if and only if isAnimating (0x518750) == 1. Returns true when stopAnim was triggered.
    bool cancel(bool isAnimating) noexcept {
        arcActive = false;
        overlayVisible = false;
        return isAnimating;
    }

    void step(float dtSec) noexcept {
        if (weaponState != 2) {
            arcActive = false;
        } else {
            arcActive = ((inputFlags & 1u) != 0u);
        }
        if (std::isfinite(dtSec) && dtSec > 0.0f) {
            if (!std::isfinite(arcElapsedSec) || arcElapsedSec < 0.0f) {
                arcElapsedSec = 0.0f;
            }
            const double next =
                static_cast<double>(arcElapsedSec) + static_cast<double>(dtSec);
            constexpr double kMaxFloat = static_cast<double>(std::numeric_limits<float>::max());
            if (!std::isfinite(next) || next >= kMaxFloat) {
                arcElapsedSec = std::numeric_limits<float>::max();
            } else {
                arcElapsedSec = static_cast<float>(next);
            }
        }
    }

    void reset() noexcept {
        weaponState = 0;
        inputFlags = 0;
        arcActive = false;
        overlayVisible = false;
        arcElapsedSec = 0.0f;
    }
};

// ---------------------------------------------------------------------------
// Verified shared weapon/equipment HUD bar meter & reload completion parity
//   - SDECrosshair::vtable[6]  (0x0043F7E0, vt=0x005C1B30): returns 10 (0xa).
//   - SDECrosshair::vtable[13] (0x004400E9): ([this + 0x14] & 1) != 0.
//   - SDECrosshair::vtable[7]  (0x00441880): [this + 0xa4] = arg.
//   - SDECrosshair::vtable[9]  (0x004418A0): [this + 0xa8] = arg.
//   - SDEBinoc/SDW*::vtable[6] (0x0045F194):
//       if ([this+0x174] == 1) return max(0, [this+0x170]);
//       return (int)([this+0x138] * 10.0f); // 0x005C0FBC
//   - SDEBinoc/SDW*::vtable[19] (0x00462A79):
//       [this+0x188] &= ~2u;
//       if ([this+0x170] >= [this+0x16c]) return 1;
//       [this+0x160] = 0; return 0;
// ---------------------------------------------------------------------------
inline constexpr std::int32_t kStockCrosshairBarSlotCount = 10;     // 0x0043F7EE (0xa)
inline constexpr float kStockEquipBarChargeScale = 10.0f;           // 0x005C0FBC (xref 0x0045F1DB)
inline constexpr std::uint32_t kStockEquipReloadActiveFlag = 0x2u;  // 0x00462A90 (and ~2u)

struct EquipBarMeterInput {
    std::int32_t displayMode = 0;   // [this+0x174] (1 = discrete count, else charge * 10)
    std::int32_t currentCount = 0;  // [this+0x170]
    float chargeLevel = 0.0f;       // [this+0x138]
};

inline std::int32_t computeEquipBarLevel(const EquipBarMeterInput& in) noexcept {
    if (in.displayMode == 1) {
        return (in.currentCount > 0) ? in.currentCount : 0;
    }
    if (!std::isfinite(in.chargeLevel)) {
        return 0;
    }
    const double scaled =
        static_cast<double>(in.chargeLevel) * static_cast<double>(kStockEquipBarChargeScale);
    if (!std::isfinite(scaled)) {
        return 0;
    }
    const double lo = static_cast<double>(std::numeric_limits<std::int32_t>::min());
    const double hi = static_cast<double>(std::numeric_limits<std::int32_t>::max());
    return static_cast<std::int32_t>(std::clamp(scaled, lo, hi));
}

struct EquipReloadFinishInput {
    std::uint32_t flags = 0;        // [this+0x188]
    std::int32_t currentCount = 0;  // [this+0x170]
    std::int32_t maxCount = 0;      // [this+0x16c]
    std::int32_t state = 0;         // [this+0x160]
};

struct EquipReloadFinishResult {
    std::uint32_t flags = 0;
    std::int32_t state = 0;
    bool isFull = false;
};

inline EquipReloadFinishResult finishEquipReloadOrUse(const EquipReloadFinishInput& in) noexcept {
    EquipReloadFinishResult out{};
    out.flags = in.flags & ~kStockEquipReloadActiveFlag;
    if (in.currentCount >= in.maxCount) {
        out.state = in.state;
        out.isFull = true;
    } else {
        out.state = 0;
        out.isFull = false;
    }
    return out;
}

// Mirrors SDECrosshair::vtable[13] (0x004400E9) bitfield enable check.
inline bool isCrosshairFlagsEnabled(std::uint32_t crosshairFlags) noexcept {
    return (crosshairFlags & 1u) != 0u;
}

struct CrosshairSlotPair {
    std::uint32_t slotA = 0; // [this+0xa4] via SDECrosshair::vtable[7] (0x00441880)
    std::uint32_t slotB = 0; // [this+0xa8] via SDECrosshair::vtable[9] (0x004418A0)

    void setSlotA(std::uint32_t value) noexcept { slotA = value; }
    void setSlotB(std::uint32_t value) noexcept { slotB = value; }
};

// ---------------------------------------------------------------------------
// Verified shared weapon/equipment HUD query, tick timers & fire/use gate
//   - SDEBinoc/SDEDinoBait/SDEStasisMine/SDW*::vtable[2] (0x00461156):
//       "maxammo?"  (0x005F3908): ([this+0x174] == 1) ? [this+0x16c] : 10
//       "solidbar?" (0x005F3914): [this+0x174]
//       "numclips?" (0x005F3920): [this+0x180]
//       "cliptype?" (0x005F392C): [this+0x184]
//   - SDEDinoBait/SDEStasisMine/SDW*::vtable[4] (0x0045FF5E):
//       if ([this+0x4] == 0) return;
//       for each timer slot i in 0..4 ([+0x144..+0x154] vs [+0x158..+0x168]):
//         if (timer[i] <= limit[i]) timer[i] += dt;
//         else                      timer[i] = FLT_MAX (0x7f7fffff);
//   - SDEBinoc/SDW*::vtable[13] (0x00461E14):
//       if ([this+0x174] == 1): blocked if [+0x144] < [+0x13c] || [+0x170] <= 0
//       else:                   blocked if [+0x144] < [+0x13c] || [+0x138] < [+0x12c]
//   - SDW*::vtable[5] (0x0043F7C0), SDEDinoBait::vtable[5] (0x00441EE3),
//     SDEStasisMine::vtable[5] (0x0044319A): return 1 (has HUD bar).
//   - SDEBinoc/SDEDinoBait/SDEStasisMine/SDW*::vtable[14] (0x00462A62):
//     return 1 (supports use).
//   - SDEDinoBait::vtable[6] (0x00441EC8) / SDEStasisMine::vtable[6] (0x0044317F):
//     return [this+0x16c].
// ---------------------------------------------------------------------------
inline constexpr std::int32_t kStockEquipHasHudBar = 1;    // 0x0043F7CE / 0x00441EF1 / 0x004431A8
inline constexpr std::int32_t kStockEquipSupportsUse = 1; // 0x00462A70

struct EquipHudQueryState {
    std::int32_t solidBar = 0;  // [this+0x174]
    std::int32_t maxAmmo = 0;   // [this+0x16c]
    std::int32_t numClips = 0;  // [this+0x180]
    std::int32_t clipType = 0;  // [this+0x184]
};

struct EquipHudQueryResult {
    bool handled = false;
    std::int32_t value = 0;
};

inline EquipHudQueryResult evaluateEquipHudQuery(
    std::string_view cmd,
    const EquipHudQueryState& state) noexcept {
    if (cmd == "maxammo?") {
        return {true, (state.solidBar == 1) ? state.maxAmmo : kStockCrosshairBarSlotCount};
    }
    if (cmd == "solidbar?") {
        return {true, state.solidBar};
    }
    if (cmd == "numclips?") {
        return {true, state.numClips};
    }
    if (cmd == "cliptype?") {
        return {true, state.clipType};
    }
    return {false, 0};
}

inline std::int32_t computeItemMaxCountBarLevel(std::int32_t maxCount) noexcept {
    return maxCount;
}

struct EquipCooldownTimers {
    bool active = false;                    // [this+0x4] != 0
    std::array<float, 5> elapsed{};         // [this+0x144..+0x154]
    std::array<float, 5> limits{};          // [this+0x158..+0x168]
};

inline void stepEquipCooldownTimers(EquipCooldownTimers& timers, float dtSec) noexcept {
    if (!timers.active || !std::isfinite(dtSec) || dtSec <= 0.0f) {
        return;
    }
    constexpr float kStockTimerMax = std::numeric_limits<float>::max(); // 0x7f7fffff
    constexpr double kMaxFloat = static_cast<double>(kStockTimerMax);
    for (std::size_t i = 0; i < timers.elapsed.size(); ++i) {
        if (std::isfinite(timers.elapsed[i]) && std::isfinite(timers.limits[i]) &&
            timers.elapsed[i] <= timers.limits[i]) {
            const double next =
                static_cast<double>(timers.elapsed[i]) + static_cast<double>(dtSec);
            timers.elapsed[i] =
                (std::isfinite(next) && next < kMaxFloat) ? static_cast<float>(next) : kStockTimerMax;
        } else {
            timers.elapsed[i] = kStockTimerMax;
        }
    }
}

struct EquipFireGateInput {
    std::int32_t solidBar = 0;      // [this+0x174]
    float fireTimer = 0.0f;         // [this+0x144]
    float fireCooldown = 0.0f;      // [this+0x13c]
    std::int32_t currentAmmo = 0;   // [this+0x170]
    float currentCharge = 0.0f;     // [this+0x138]
    float shotChargeCost = 0.0f;    // [this+0x12c]
};

inline bool isEquipFireOrUseBlocked(const EquipFireGateInput& in) noexcept {
    if (!std::isfinite(in.fireTimer) || !std::isfinite(in.fireCooldown) ||
        in.fireTimer < in.fireCooldown) {
        return true;
    }
    if (in.solidBar == 1) {
        return in.currentAmmo <= 0;
    }
    if (!std::isfinite(in.currentCharge) || !std::isfinite(in.shotChargeCost)) {
        return true;
    }
    return in.currentCharge < in.shotChargeCost;
}

// ---------------------------------------------------------------------------
// Verified crosshair, shared equipment & per-weapon vtable[1] init defaults
//   - SDECrosshair::vtable[1] (0x0043FB67, vt=0x005C1B30):
//       model  "ModelFiles"/"Weapons"/"Crosshair" (0x005F1B0C/0x005F1B04/0x005F1AF8)
//       scale  16.0f (0x41800000 at 0x0043FBF2), skin "Normal" (0x005F1B18)
//       [+0x5c] = -1, [+0x28..+0x48] = 0, [+0x50] = 1.0f, [+0x60..+0x64] = 0, [+0x14] = 1
//   - SDEDinoBait/SDEStasisMine/SDW*::vtable[1] (0x0045F1F0):
//       same actor defaults (scale 16.0f at 0x0045F29E, skin "Normal" at 0x005F3844,
//       [+0x5c] = -1, [+0x28..+0x48] = 0, [+0x50] = 1.0f, [+0x60..+0x62] = 0)
//       EXCEPT [+0x14] = 0 (starts hidden/unequipped at 0x0045F3B1).
//   - Per-weapon vtable[1] bindings:
//       SDWRail   (0x00463D3B): registers loop sound "Weapon"/"ws-railgun-loop" (0x005F3E18/0x005F3E08)
//       SDWRifle  (0x00464C6A): if [+0x198]!=0 loads scope "ModelFiles"/"Equipment"/"Scope" (0x005F4100/0x005F40F4/0x005F40EC)
//       SDWShrink (0x004656FA): loads arc model "Weapons"/"shrink_arc" (0x005F4320/0x005F4314)
//       SDWStasis (0x004663D6): sets owner flag [owner+0x88] = 1 (0x004663FD)
//       SDWTranqR (0x0046689D): sets [[+0xe0]+0x3c] = -4.0f (0xc0800000 at 0x004668EA), scope overlay if [+0x198]!=0
// ---------------------------------------------------------------------------
inline constexpr float kStockEquipInitActorScale = 16.0f;           // 0x41800000
inline constexpr std::string_view kStockEquipInitSkinName = "Normal";
inline constexpr std::int32_t kStockEquipInitLockedTarget = -1;     // 0xffffffff
inline constexpr float kStockEquipInitAlphaScale = 1.0f;            // 0x3f800000
inline constexpr float kStockTranqRifleInitOffset = -4.0f;          // 0xc0800000 (0x004668EA)

inline constexpr std::string_view kStockCrosshairModelGroup = "ModelFiles";
inline constexpr std::string_view kStockCrosshairModelCategory = "Weapons";
inline constexpr std::string_view kStockCrosshairModelName = "Crosshair";

inline constexpr std::string_view kStockWeaponScopeModelGroup = "ModelFiles";
inline constexpr std::string_view kStockWeaponScopeModelCategory = "Equipment";
inline constexpr std::string_view kStockWeaponScopeModelName = "Scope";

inline constexpr std::string_view kStockRailgunLoopSoundGroup = "Weapon";
inline constexpr std::string_view kStockRailgunLoopSoundName = "ws-railgun-loop";

inline constexpr std::string_view kStockShrinkArcCategory = "Weapons";
inline constexpr std::string_view kStockShrinkArcModelName = "shrink_arc";

struct EquipActorInitDefaults {
    float scale = kStockEquipInitActorScale;                    // 0x517930 arg
    std::string_view skinName = kStockEquipInitSkinName;        // 0x517840 / 0x517d20
    std::int32_t lockedTarget = kStockEquipInitLockedTarget;    // [this+0x5c]
    std::array<std::int32_t, 9> barSlots{};                     // [this+0x28..+0x48]
    float alphaScale = kStockEquipInitAlphaScale;               // [this+0x50]
    std::uint16_t flag60 = 0;                                   // [this+0x60]
    std::uint16_t flag62 = 0;                                   // [this+0x62]
    std::uint16_t flag64 = 0;                                   // [this+0x64] (crosshair)
    std::int32_t enabled = 0;                                   // [this+0x14]
};

inline constexpr EquipActorInitDefaults makeCrosshairInitDefaults() noexcept {
    EquipActorInitDefaults out{};
    out.enabled = 1; // 0x0043FCCC
    return out;
}

inline constexpr EquipActorInitDefaults makeEquipInitDefaults() noexcept {
    EquipActorInitDefaults out{};
    out.enabled = 0; // 0x0045F3B1
    return out;
}

struct WeaponInitBinding {
    bool hasLoopSound = false;
    std::string_view soundGroup{};
    std::string_view soundName{};
    bool loadsScopeWhenFlagged = false;
    std::string_view scopeGroup{};
    std::string_view scopeCategory{};
    std::string_view scopeModel{};
    bool loadsArcModel = false;
    std::string_view arcCategory{};
    std::string_view arcModel{};
    bool setsOwnerFlag88 = false;
    bool setsOffsetE0_3c = false;
    float offsetE0_3c = 0.0f;
};

inline constexpr WeaponInitBinding resolveWeaponInitBinding(std::string_view className) noexcept {
    WeaponInitBinding out{};
    if (className == "SDWRail") {
        out.hasLoopSound = true;
        out.soundGroup = kStockRailgunLoopSoundGroup;
        out.soundName = kStockRailgunLoopSoundName;
    } else if (className == "SDWRifle") {
        out.loadsScopeWhenFlagged = true;
        out.scopeGroup = kStockWeaponScopeModelGroup;
        out.scopeCategory = kStockWeaponScopeModelCategory;
        out.scopeModel = kStockWeaponScopeModelName;
    } else if (className == "SDWShrink") {
        out.loadsArcModel = true;
        out.arcCategory = kStockShrinkArcCategory;
        out.arcModel = kStockShrinkArcModelName;
    } else if (className == "SDWStasis") {
        out.setsOwnerFlag88 = true;
    } else if (className == "SDWTranqR") {
        out.loadsScopeWhenFlagged = true;
        out.scopeGroup = kStockWeaponScopeModelGroup;
        out.scopeCategory = kStockWeaponScopeModelCategory;
        out.scopeModel = kStockWeaponScopeModelName;
        out.setsOffsetE0_3c = true;
        out.offsetE0_3c = kStockTranqRifleInitOffset;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Verified deployable equipment vtable[13] rules
//   - SDEDinoBait::vtable[13] (0x00441A17, vt=0x005C1B94):
//       if ([this+0x16c] <= 0) return without spawning.
//       slot index = 3 - [this+0x16c] (stored at [this + slot*4 + 0x194]).
//       spawn forward distance = 5.0f (0x40a00000 at 0x00441B1B).
//       drop/placement param = 2.0f (0x40000000 at 0x00441B95).
//   - SDEStasisMine::vtable[13] (0x00442CC4, vt=0x005C1C78):
//       if ([this+0x16c] == 0): show "screens.scr:itemuseddialog" (0x005F21C0)
//         for 5000 ms (0x1388 at 0x00442D0D) and return 0.
//       else: decrement [this+0x16c], allocate mine actor, copy owner
//         ([+0x84] -> [mine+0x194]) and [+0x19c] -> [mine+0x1ec], zero
//         [mine+0x1f0], spawn forward distance = 5.0f (0x40a00000 at 0x00442E3E).
// ---------------------------------------------------------------------------
inline constexpr float kStockEquipDeployForwardDistance = 5.0f;           // 0x40a00000 (0x00441B1B / 0x00442E3E)
inline constexpr std::int32_t kStockDinoBaitMaxSlots = 3;                 // 0x00441AE0
inline constexpr float kStockDinoBaitDropParam = 2.0f;                    // 0x40000000 (0x00441B95)
inline constexpr std::string_view kStockStasisMineUsedDialogKey = "screens.scr:itemuseddialog"; // 0x005F21C0
inline constexpr std::uint32_t kStockStasisMineUsedDialogMs = 5000u;      // 0x1388 (0x00442D0D)

struct EquipDeployResult {
    bool deployed = false;
    std::int32_t remainingAfter = 0;
    std::int32_t slotIndex = -1;
    float forwardDistance = 0.0f;
    float dropParam = 0.0f;
    bool showUsedDialog = false;
    std::string_view dialogKey{};
    std::uint32_t dialogDurationMs = 0u;
};

inline constexpr EquipDeployResult evaluateDinoBaitDeploy(std::int32_t remainingCount) noexcept {
    EquipDeployResult out{};
    if (remainingCount <= 0) {
        out.remainingAfter = 0;
        return out;
    }
    out.deployed = true;
    out.remainingAfter = remainingCount - 1;
    out.slotIndex = kStockDinoBaitMaxSlots - remainingCount;
    out.forwardDistance = kStockEquipDeployForwardDistance;
    out.dropParam = kStockDinoBaitDropParam;
    return out;
}

inline constexpr EquipDeployResult evaluateStasisMineDeploy(std::int32_t remainingCount) noexcept {
    EquipDeployResult out{};
    if (remainingCount <= 0) {
        out.remainingAfter = 0;
        out.showUsedDialog = true;
        out.dialogKey = kStockStasisMineUsedDialogKey;
        out.dialogDurationMs = kStockStasisMineUsedDialogMs;
        return out;
    }
    out.deployed = true;
    out.remainingAfter = remainingCount - 1;
    out.forwardDistance = kStockEquipDeployForwardDistance;
    return out;
}

// ---------------------------------------------------------------------------
// CallBox (SDECallBox) visual/animation state controller
// Grounded in original binary strings:
//   - "stand" animation required by SDECallBox::Init (0x005F17F4)
//   - "call" animation required by SDECallBox::Init (0x005F1840)
//   - "callbox-changecall-switch" sound key (0x005F178C)
//   - "callbox-loop" sound key (0x005F17B4)
//   - "usecallbox" command (0x005EF5C8 / 0x005FB1A0)
//   - "callboxdino" cvar (0x005EEAB0)
//   - "screens.scr:hudcallbox" HUD layout (0x005F18E4 / 0x005F1A00)
//   - Holographic beam model stem "call_box_beam" (bound in kStockEquipAssetBindings)
// ---------------------------------------------------------------------------
inline constexpr std::string_view kStockCallBoxStandAnim = "stand";                        // 0x005F17F4
inline constexpr std::string_view kStockCallBoxCallAnim = "call";                          // 0x005F1840
inline constexpr std::string_view kStockCallBoxChangeCallSound = "callbox-changecall-switch"; // 0x005F178C
inline constexpr std::string_view kStockCallBoxLoopSound = "callbox-loop";                 // 0x005F17B4
inline constexpr std::string_view kStockCallBoxUseCmd = "usecallbox";                      // 0x005EF5C8 / 0x005FB1A0
inline constexpr std::string_view kStockCallBoxDinoCvar = "callboxdino";                   // 0x005EEAB0
inline constexpr std::string_view kStockCallBoxHudLayout = "screens.scr:hudcallbox";       // 0x005F18E4 / 0x005F1A00
inline constexpr std::string_view kStockCallBoxBeamStem = "call_box_beam";
inline constexpr float kPlaceholderCallBoxCallLoopSec = 1.0f; // PLACEHOLDER: pending original binary parity

enum class CallBoxAnimState : std::uint8_t {
    Stand = 0,
    Call = 1,
};

inline constexpr std::string_view callBoxAnimKey(CallBoxAnimState state) noexcept {
    switch (state) {
        case CallBoxAnimState::Stand: return kStockCallBoxStandAnim;
        case CallBoxAnimState::Call:  return kStockCallBoxCallAnim;
    }
    return kStockCallBoxStandAnim;
}

struct CallBoxVisualState {
    CallBoxAnimState animState = CallBoxAnimState::Stand;
    bool beamVisible = false;
    std::int32_t selectedDinoIndex = 0;
    std::string selectedDinoName{};
    float elapsedInStateSec = 0.0f;
    std::uint32_t callLoopCount = 0;
    std::string_view lastSoundKey{};

    void beginCall(std::string_view dinoName = {}) {
        animState = CallBoxAnimState::Call;
        beamVisible = true;
        elapsedInStateSec = 0.0f;
        lastSoundKey = kStockCallBoxLoopSound;
        if (!dinoName.empty()) {
            selectedDinoName.assign(dinoName.data(), dinoName.size());
        }
    }

    void stopCall() noexcept {
        animState = CallBoxAnimState::Stand;
        beamVisible = false;
        elapsedInStateSec = 0.0f;
        lastSoundKey = {};
    }

    void switchCallDino(std::int32_t dinoIndex, std::string_view dinoName) {
        selectedDinoIndex = dinoIndex;
        selectedDinoName.assign(dinoName.data(), dinoName.size());
        lastSoundKey = kStockCallBoxChangeCallSound;
    }

    void step(float dtSec, float callClipDurationSec = kPlaceholderCallBoxCallLoopSec) noexcept {
        if (!std::isfinite(dtSec) || dtSec <= 0.0f) {
            return;
        }
        if (!std::isfinite(elapsedInStateSec) || elapsedInStateSec < 0.0f) {
            elapsedInStateSec = 0.0f;
        }
        const double nextElapsed =
            static_cast<double>(elapsedInStateSec) + static_cast<double>(dtSec);
        if (animState == CallBoxAnimState::Call) {
            if (!std::isfinite(callClipDurationSec) || callClipDurationSec <= 0.0f) {
                return;
            }
            const double period = static_cast<double>(callClipDurationSec);
            const double loopsD = std::floor(nextElapsed / period);
            if (loopsD >= 1.0) {
                const double maxLoops =
                    static_cast<double>(std::numeric_limits<std::uint32_t>::max() - callLoopCount);
                const std::uint32_t addLoops =
                    (loopsD >= maxLoops)
                        ? (std::numeric_limits<std::uint32_t>::max() - callLoopCount)
                        : static_cast<std::uint32_t>(loopsD);
                callLoopCount += addLoops;
                lastSoundKey = kStockCallBoxLoopSound;
            }
            const double rem = std::fmod(nextElapsed, period);
            float fRem = std::isfinite(rem) ? static_cast<float>(rem) : 0.0f;
            if (fRem < 0.0f || fRem >= callClipDurationSec) {
                fRem = 0.0f;
            }
            elapsedInStateSec = fRem;
        } else {
            const float fNext = static_cast<float>(nextElapsed);
            elapsedInStateSec = std::isfinite(fNext) ? fNext : std::numeric_limits<float>::max();
        }
    }

    std::string_view activeBeamStem() const noexcept {
        return beamVisible ? kStockCallBoxBeamStem : std::string_view{};
    }

    std::string_view activeAnimKey() const noexcept {
        return callBoxAnimKey(animState);
    }

    void reset() {
        animState = CallBoxAnimState::Stand;
        beamVisible = false;
        selectedDinoIndex = 0;
        selectedDinoName.clear();
        elapsedInStateSec = 0.0f;
        callLoopCount = 0;
        lastSoundKey = {};
    }
};

// ---------------------------------------------------------------------------
// Binoculars / Optics HUD & equip command constants
// Grounded in original binary strings:
//   - "usebinoculars"   (0x005EF608 / 0x005F74D8 / 0x005FA238 / 0x005FB1D0)
//   - "usenightvision"  (0x005EF5EC / 0x005F74E8 / 0x005FA248 / 0x005FB11C)
//   - "usethermal"      (0x005EF5FC / 0x005F74F8 / 0x005FA258 / 0x005FB15C)
//   - "binoculardino"   (0x005EEAA0)
//   - "layout h binocinfo"                          (0x005F16A4 / 0x005F1710)
//   - "layout s binocinfo screens.scr:hiresbinoc"   (0x005F16B8)
//   - "layout s binocinfo screens.scr:lowresbinoc"  (0x005F16E4)
//   - "crosshair_binoculars"                        (0x005F1BA4)
//   - "crosshair_scope"                             (0x005F1B74)
//   - "crosshair_indicator"                         (0x005F1B2C)
//   - "MiscTextures-thermal--24-0"                  (0x005FF810)
//   - "TSUBlips-tsu_blip_dino--24-0"                (0x005F2534)
//   - "set weapon TSU"                              (0x005F749C / 0x005FA1FC)
//   - "set weapon callbox"                          (0x005F74AC / 0x005FA20C)
//   - "set weapon StasisMine"                       (0x005F74C0 / 0x005FA220)
// ---------------------------------------------------------------------------
inline constexpr std::string_view kStockBinocUseCmd = "usebinoculars";
inline constexpr std::string_view kStockBinocNightVisionCmd = "usenightvision";
inline constexpr std::string_view kStockBinocThermalCmd = "usethermal";
inline constexpr std::string_view kStockBinocDinoCvar = "binoculardino";
inline constexpr std::string_view kStockBinocHideLayoutCmd = "layout h binocinfo";
inline constexpr std::string_view kStockBinocHiResLayoutCmd = "layout s binocinfo screens.scr:hiresbinoc";
inline constexpr std::string_view kStockBinocLowResLayoutCmd = "layout s binocinfo screens.scr:lowresbinoc";
inline constexpr std::string_view kStockBinocCrosshairModel = "crosshair_binoculars";
inline constexpr std::string_view kStockScopeCrosshairModel = "crosshair_scope";
inline constexpr std::string_view kStockCrosshairIndicatorName = "crosshair_indicator";
inline constexpr std::string_view kStockThermalTextureKey = "MiscTextures-thermal--24-0";
inline constexpr std::string_view kStockTsuBlipDinoTextureKey = "TSUBlips-tsu_blip_dino--24-0";
inline constexpr std::string_view kStockSetWeaponTsuCmd = "set weapon TSU";
inline constexpr std::string_view kStockSetWeaponCallBoxCmd = "set weapon callbox";
inline constexpr std::string_view kStockSetWeaponStasisMineCmd = "set weapon StasisMine";

enum class BinocHudMode : std::uint8_t {
    Hidden = 0,
    LowRes = 1,
    HiRes = 2,
};

struct BinocVisualState {
    OpticsOverlayKind activeOptic = OpticsOverlayKind::None;
    bool hiResHud = true;
    std::string targetDinoName{};

    bool isActive() const noexcept {
        return activeOptic != OpticsOverlayKind::None;
    }

    BinocHudMode hudMode() const noexcept {
        if (!isActive()) {
            return BinocHudMode::Hidden;
        }
        return hiResHud ? BinocHudMode::HiRes : BinocHudMode::LowRes;
    }

    std::string_view activeLayoutCmd() const noexcept {
        switch (hudMode()) {
            case BinocHudMode::Hidden: return kStockBinocHideLayoutCmd;
            case BinocHudMode::LowRes: return kStockBinocLowResLayoutCmd;
            case BinocHudMode::HiRes:  return kStockBinocHiResLayoutCmd;
        }
        return kStockBinocHideLayoutCmd;
    }

    std::string_view crosshairModel() const noexcept {
        return isActive() ? kStockBinocCrosshairModel : std::string_view{};
    }

    std::string_view opticsTextureKey() const noexcept {
        return (activeOptic == OpticsOverlayKind::ThermalOptics) ? kStockThermalTextureKey : std::string_view{};
    }

    void setTargetDino(std::string_view dinoName) {
        targetDinoName.assign(dinoName.data(), dinoName.size());
    }

    // Handles "usebinoculars", "usenightvision", "usethermal" toggles.
    // Returns 1 if the command changed optic state, 0 otherwise.
    std::int32_t handleCommand(std::string_view cmd) noexcept {
        const std::string low = detail::toLowerAscii(cmd);
        OpticsOverlayKind requested = OpticsOverlayKind::None;
        if (low == kStockBinocUseCmd) {
            requested = OpticsOverlayKind::Binoculars;
        } else if (low == kStockBinocNightVisionCmd) {
            requested = OpticsOverlayKind::NightVision;
        } else if (low == kStockBinocThermalCmd) {
            requested = OpticsOverlayKind::ThermalOptics;
        } else {
            return 0;
        }
        activeOptic = (activeOptic == requested) ? OpticsOverlayKind::None : requested;
        return 1;
    }

    void syncToCrosshair(CrosshairVisualState& crosshair) const noexcept {
        crosshair.isBinoculars = isActive();
    }

    void reset() {
        activeOptic = OpticsOverlayKind::None;
        hiResHud = true;
        targetDinoName.clear();
    }
};

// ---------------------------------------------------------------------------
// Deployable equipment visual state & command constants
// Grounded in original binary strings & vtable[13] rules:
//   - "usebait"              (0x005EF5E4 / 0x005FB184)
//   - "set weapon bait"      (0x005F7504 / 0x005FA264)
//   - "v_dino_bait"          (0x005F1E10)
//   - "SDEDinoBait"          (0x005F1E4C / 0x005FB42C; vtable[13] 0x00441A17:
//                             slot = 3 - [this+0x16c] at 0x00441AE0..0x00441AE5,
//                             forward offset 5.0f = 0x40a00000 at 0x00441B1B)
//   - "usestasismine"        (0x005EF5D4 / 0x005FB1B4)
//   - "v_stasis_mine"        (0x005F2164)
//   - "SDEStasisMine"        (0x005F21DC / 0x005FB458; vtable[13] 0x00442CC4:
//                             "screens.scr:itemuseddialog" 0x005F21C0 for 0x1388 = 5000 ms
//                             at 0x00442D0D..0x00442D12, forward 5.0f at 0x00442E3E)
//   - "ws-mine-beep"         (0x005F21A8)
//   - "MineTempActor"        (0x005F2218)
//   - "CoverScent"           (0x005F4A60 / 0x005F4AC4 / 0x005F7EB4 / 0x005F7F1C / 0x005FAB64)
// ---------------------------------------------------------------------------
inline constexpr std::string_view kStockDinoBaitUseCmd = "usebait";
inline constexpr std::string_view kStockDinoBaitSetWeaponCmd = "set weapon bait";
inline constexpr std::string_view kStockDinoBaitViewmodelStem = "v_dino_bait";
inline constexpr std::string_view kStockDinoBaitClassName = "SDEDinoBait";

inline constexpr std::string_view kStockStasisMineUseCmd = "usestasismine";
inline constexpr std::string_view kStockStasisMineViewmodelStem = "v_stasis_mine";
inline constexpr std::string_view kStockStasisMineClassName = "SDEStasisMine";
inline constexpr std::string_view kStockStasisMineBeepSound = "ws-mine-beep";
inline constexpr std::string_view kStockStasisMineTempActorName = "MineTempActor";

inline constexpr std::string_view kStockCoverScentName = "CoverScent";

inline constexpr float kPlaceholderStasisMineBeepIntervalSec = 1.0f; // PLACEHOLDER: pending original binary parity

struct DinoBaitVisualState {
    std::int32_t remainingCount = kStockDinoBaitMaxSlots;
    std::array<bool, kStockDinoBaitMaxSlots> slotDeployed{};
    std::int32_t lastSlotIndex = -1;
    float lastForwardDistance = 0.0f;
    float lastDropParam = 0.0f;

    std::int32_t deployedCount() const noexcept {
        std::int32_t count = 0;
        for (bool used : slotDeployed) {
            if (used) {
                ++count;
            }
        }
        return count;
    }

    std::string_view viewmodelStem() const noexcept {
        return kStockDinoBaitViewmodelStem;
    }

    EquipDeployResult deploy() noexcept {
        const EquipDeployResult res = evaluateDinoBaitDeploy(remainingCount);
        remainingCount = res.remainingAfter;
        if (res.deployed) {
            if (res.slotIndex >= 0 && res.slotIndex < kStockDinoBaitMaxSlots) {
                slotDeployed[static_cast<std::size_t>(res.slotIndex)] = true;
            }
            lastSlotIndex = res.slotIndex;
            lastForwardDistance = res.forwardDistance;
            lastDropParam = res.dropParam;
        }
        return res;
    }

    std::int32_t handleCommand(std::string_view cmd) noexcept {
        const std::string low = detail::toLowerAscii(cmd);
        if (low != kStockDinoBaitUseCmd) {
            return 0;
        }
        return deploy().deployed ? 1 : 0;
    }

    void reset(std::int32_t initialCount = kStockDinoBaitMaxSlots) noexcept {
        remainingCount = (initialCount > 0) ? initialCount : 0;
        slotDeployed.fill(false);
        lastSlotIndex = -1;
        lastForwardDistance = 0.0f;
        lastDropParam = 0.0f;
    }
};

struct StasisMineVisualState {
    std::int32_t remainingCount = kStockDinoBaitMaxSlots;
    std::int32_t deployedCount = 0;
    bool showingUsedDialog = false;
    std::uint32_t usedDialogRemainingMs = 0u;
    std::string_view activeDialogKey{};
    float beepTimerSec = 0.0f;
    std::uint32_t beepCount = 0u;
    std::string_view lastSoundKey{};

    std::string_view viewmodelStem() const noexcept {
        return kStockStasisMineViewmodelStem;
    }

    EquipDeployResult deploy() noexcept {
        const EquipDeployResult res = evaluateStasisMineDeploy(remainingCount);
        remainingCount = res.remainingAfter;
        if (res.deployed) {
            if (deployedCount < std::numeric_limits<std::int32_t>::max()) {
                ++deployedCount;
            }
            lastSoundKey = kStockStasisMineBeepSound;
        } else if (res.showUsedDialog) {
            showingUsedDialog = true;
            usedDialogRemainingMs = res.dialogDurationMs;
            activeDialogKey = res.dialogKey;
        }
        return res;
    }

    void step(float dtSec, float beepIntervalSec = kPlaceholderStasisMineBeepIntervalSec) noexcept {
        if (!std::isfinite(dtSec) || dtSec <= 0.0f) {
            return;
        }
        if (showingUsedDialog) {
            const double dtMsD = static_cast<double>(dtSec) * 1000.0;
            const std::uint32_t dtMs =
                (dtMsD >= static_cast<double>(usedDialogRemainingMs))
                    ? usedDialogRemainingMs
                    : static_cast<std::uint32_t>(dtMsD);
            if (dtMs >= usedDialogRemainingMs) {
                usedDialogRemainingMs = 0u;
                showingUsedDialog = false;
                activeDialogKey = {};
            } else {
                usedDialogRemainingMs -= dtMs;
            }
        }
        if (deployedCount > 0 && std::isfinite(beepIntervalSec) && beepIntervalSec > 0.0f) {
            if (!std::isfinite(beepTimerSec) || beepTimerSec < 0.0f) {
                beepTimerSec = 0.0f;
            }
            const double nextTimer =
                static_cast<double>(beepTimerSec) + static_cast<double>(dtSec);
            const double period = static_cast<double>(beepIntervalSec);
            const double beepsD = std::floor(nextTimer / period);
            if (beepsD >= 1.0) {
                const double maxBeeps =
                    static_cast<double>(std::numeric_limits<std::uint32_t>::max() - beepCount);
                const std::uint32_t addBeeps =
                    (beepsD >= maxBeeps)
                        ? (std::numeric_limits<std::uint32_t>::max() - beepCount)
                        : static_cast<std::uint32_t>(beepsD);
                beepCount += addBeeps;
                lastSoundKey = kStockStasisMineBeepSound;
            }
            const double rem = std::fmod(nextTimer, period);
            float fRem = std::isfinite(rem) ? static_cast<float>(rem) : 0.0f;
            if (fRem < 0.0f || fRem >= beepIntervalSec) {
                fRem = 0.0f;
            }
            beepTimerSec = fRem;
        }
    }

    std::int32_t handleCommand(std::string_view cmd) noexcept {
        const std::string low = detail::toLowerAscii(cmd);
        if (low != kStockStasisMineUseCmd) {
            return 0;
        }
        return deploy().deployed ? 1 : 0;
    }

    void reset(std::int32_t initialCount = kStockDinoBaitMaxSlots) noexcept {
        remainingCount = (initialCount > 0) ? initialCount : 0;
        deployedCount = 0;
        showingUsedDialog = false;
        usedDialogRemainingMs = 0u;
        activeDialogKey = {};
        beepTimerSec = 0.0f;
        beepCount = 0u;
        lastSoundKey = {};
    }
};

// ---------------------------------------------------------------------------
// MappingDevice (TSU) & CoverScent visual state controllers
// Grounded in original binary strings & Equip.sss:
//   - "set weapon TSU"               (0x005F749C / 0x005FA1FC) [kStockSetWeaponTsuCmd]
//   - "TSUBlips-tsu_blip_dino--24-0" (0x005F2534) [kStockTsuBlipDinoTextureKey]
//   - "CoverScent"                   (0x005F4A60 / 0x005F4AC4 / 0x005F7EB4 / 0x005F7F1C / 0x005FAB64)
//   - "Scent: "                      (0x005F6D64 / 0x005F6DA8)
//   - "MinScentRange"                (0x005F31C8)
//   - "MaxScentRange"                (0x005F31D8)
//   - Equip.sss MappingDevice: SSMName="TSU", SSMScale=1.0
//   - Equip.sss CoverScent:    SSMName="CoverScent", SSMScale=1.8
//   - Corpus assets: v_tsu.SSM, tsu_hologram.SSM, tsu_map.SSM, tsu.sss, cover_scent.SSM
// ---------------------------------------------------------------------------
inline constexpr std::string_view kStockTsuViewmodelStem = "v_tsu";
inline constexpr std::string_view kStockTsuHologramStem = "tsu_hologram";
inline constexpr std::string_view kStockTsuMapStem = "tsu_map";
inline constexpr std::string_view kStockTsuMaterialStem = "tsu";
inline constexpr std::string_view kStockTsuBlipDinoTextureStem = "tsu_blip_dino";
inline constexpr std::string_view kStockTsuBlipGoalTextureStem = "tsu_blip_goal";
inline constexpr std::string_view kStockTsuBlipItemTextureStem = "tsu_blip_item";
inline constexpr std::string_view kStockTsuBlipPlayerTextureStem = "tsu_blip_player";
inline constexpr std::string_view kStockTsuCompassTextureStem = "tsu_compass";
inline constexpr std::string_view kStockTsuKeyTextureStem = "tsu_key";

inline constexpr std::string_view kStockCoverScentWorldModelStem = "cover_scent";
inline constexpr float kStockCoverScentDefaultScale = 1.8f;
inline constexpr std::string_view kStockCoverScentHudLabel = "Scent: ";
inline constexpr std::string_view kStockCoverScentMinRangeKey = "MinScentRange";
inline constexpr std::string_view kStockCoverScentMaxRangeKey = "MaxScentRange";

inline constexpr float kPlaceholderCoverScentDurationSec = 120.0f; // PLACEHOLDER: pending original binary parity
inline constexpr float kPlaceholderCoverScentReductionFactor = 0.25f; // PLACEHOLDER: pending original binary parity

enum class TsuBlipKind : std::uint8_t {
    Player = 0,
    Dino = 1,
    Goal = 2,
    Item = 3,
};

inline constexpr std::string_view tsuBlipTextureStem(TsuBlipKind kind) noexcept {
    switch (kind) {
        case TsuBlipKind::Player: return kStockTsuBlipPlayerTextureStem;
        case TsuBlipKind::Dino:   return kStockTsuBlipDinoTextureStem;
        case TsuBlipKind::Goal:   return kStockTsuBlipGoalTextureStem;
        case TsuBlipKind::Item:   return kStockTsuBlipItemTextureStem;
    }
    return kStockTsuBlipDinoTextureStem;
}

struct TsuBlipDesc {
    TsuBlipKind kind = TsuBlipKind::Dino;
    float mapU = 0.5f; // normalized [0, 1]
    float mapV = 0.5f; // normalized [0, 1]
    std::string label{};

    constexpr std::string_view textureStem() const noexcept {
        return tsuBlipTextureStem(kind);
    }
};

struct TsuVisualState {
    static constexpr std::size_t kMaxBlips = 64;

    bool active = false;
    bool hologramVisible = false;
    float compassYawDeg = 0.0f;
    std::vector<TsuBlipDesc> blips{};

    std::string_view viewmodelStem() const noexcept {
        return kStockTsuViewmodelStem;
    }

    void setActive(bool enabled) noexcept {
        active = enabled;
        hologramVisible = enabled;
    }

    std::int32_t handleCommand(std::string_view cmd) noexcept {
        const std::string low = detail::toLowerAscii(cmd);
        if (low == detail::toLowerAscii(kStockSetWeaponTsuCmd)) {
            setActive(true);
            return 1;
        }
        return 0;
    }

    void addBlip(TsuBlipKind kind, float mapU, float mapV, std::string label = {}) {
        if (blips.size() >= kMaxBlips) {
            return;
        }
        TsuBlipDesc desc{};
        desc.kind = kind;
        desc.mapU = std::clamp(std::isfinite(mapU) ? mapU : 0.0f, 0.0f, 1.0f);
        desc.mapV = std::clamp(std::isfinite(mapV) ? mapV : 0.0f, 0.0f, 1.0f);
        desc.label = std::move(label);
        blips.push_back(std::move(desc));
    }

    void clearBlips() noexcept {
        blips.clear();
    }

    void submitTo(RenderDrawBatcher& batcher,
                  const VisualMaterialCache& cache,
                  std::uint32_t meshIdBase = 0u,
                  float cameraDistance = 1.0f) const {
        if (!active) {
            return;
        }
        const float safeCameraDistance =
            (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 1.0f;
        if (hologramVisible) {
            batcher.submit(VisualDrawPass::WorldAlphaBlend,
                           cache,
                           "no_fog",
                           meshIdBase,
                           0u,
                           safeCameraDistance);
        }
        batcher.submit(VisualDrawPass::Overlay,
                       cache,
                       kStockTsuMaterialStem,
                       meshIdBase + 1u,
                       0u,
                       0.0f);
    }

    void reset() noexcept {
        active = false;
        hologramVisible = false;
        compassYawDeg = 0.0f;
        blips.clear();
    }
};

struct CoverScentVisualState {
    bool active = false;
    float remainingDurationSec = 0.0f;
    float scentReductionFactor = kPlaceholderCoverScentReductionFactor; // PLACEHOLDER: pending original binary parity
    float modelScale = kStockCoverScentDefaultScale;

    std::string_view worldModelStem() const noexcept {
        return kStockCoverScentWorldModelStem;
    }

    void activate(float durationSec = kPlaceholderCoverScentDurationSec) noexcept {
        if (!std::isfinite(durationSec) || durationSec <= 0.0f) {
            active = false;
            remainingDurationSec = 0.0f;
            return;
        }
        active = true;
        remainingDurationSec = durationSec;
    }

    void step(float dtSec) noexcept {
        if (!active || !std::isfinite(dtSec) || dtSec <= 0.0f) {
            return;
        }
        if (!std::isfinite(remainingDurationSec) || remainingDurationSec <= 0.0f) {
            remainingDurationSec = 0.0f;
            active = false;
            return;
        }
        const double next =
            static_cast<double>(remainingDurationSec) - static_cast<double>(dtSec);
        if (!std::isfinite(next) || next <= 0.0) {
            remainingDurationSec = 0.0f;
            active = false;
        } else {
            remainingDurationSec = static_cast<float>(next);
        }
    }

    float effectiveScentPct(float baseScentPct) const noexcept {
        if (!std::isfinite(baseScentPct) || baseScentPct <= 0.0f) {
            return 0.0f;
        }
        if (!active) {
            return baseScentPct;
        }
        const double safeFactor =
            std::isfinite(scentReductionFactor)
                ? std::clamp(static_cast<double>(scentReductionFactor), 0.0, 1.0)
                : 1.0;
        const double scaled = static_cast<double>(baseScentPct) * safeFactor;
        constexpr double kMaxFloatD = static_cast<double>(std::numeric_limits<float>::max());
        return (std::isfinite(scaled) && scaled <= kMaxFloatD)
            ? static_cast<float>(scaled)
            : baseScentPct;
    }

    void reset() noexcept {
        active = false;
        remainingDurationSec = 0.0f;
        scentReductionFactor = kPlaceholderCoverScentReductionFactor;
        modelScale = kStockCoverScentDefaultScale;
    }
};

// ---------------------------------------------------------------------------
// Unified EquipVisualRig coordinating all 9/9 Equip.sss controllers plus
// crosshair, scoped weapon overlay, and shrink-ray arc visual states.
// ---------------------------------------------------------------------------
struct EquipVisualRig {
    CrosshairVisualState crosshair{};
    ScopedWeaponVisualState scope{};
    ShrinkArcVisualState shrinkArc{};
    CallBoxVisualState callBox{};
    BinocVisualState binoc{};
    DinoBaitVisualState dinoBait{};
    StasisMineVisualState stasisMine{};
    TsuVisualState tsu{};
    CoverScentVisualState coverScent{};

    OpticsOverlayKind activeOptic() const noexcept {
        if (binoc.isActive()) {
            return binoc.activeOptic;
        }
        if (scope.zoomed) {
            return OpticsOverlayKind::WeaponScope;
        }
        return OpticsOverlayKind::None;
    }

    // Dispatches verified equip/optics/crosshair/scope console commands and
    // enforces mutually exclusive active view overlays (Binoc/NV/Thermal vs
    // WeaponScope vs TSU vs CallBox).
    std::int32_t handleCommand(std::string_view cmd, std::string_view arg = {}) {
        const std::string low = detail::toLowerAscii(cmd);

        if (low == kStockBinocUseCmd ||
            low == kStockBinocNightVisionCmd ||
            low == kStockBinocThermalCmd) {
            const std::int32_t rc = binoc.handleCommand(low);
            if (binoc.isActive()) {
                scope.zoomed = false;
                tsu.setActive(false);
                callBox.stopCall();
            }
            binoc.syncToCrosshair(crosshair);
            scope.syncToCrosshair(crosshair);
            return rc;
        }

        if (low == detail::toLowerAscii(kStockSetWeaponTsuCmd)) {
            const std::int32_t rc = tsu.handleCommand(low);
            if (tsu.active) {
                binoc.activeOptic = OpticsOverlayKind::None;
                scope.zoomed = false;
                callBox.stopCall();
                binoc.syncToCrosshair(crosshair);
                scope.syncToCrosshair(crosshair);
            }
            return rc;
        }

        if (low == detail::toLowerAscii(kStockSetWeaponCallBoxCmd)) {
            binoc.activeOptic = OpticsOverlayKind::None;
            scope.zoomed = false;
            tsu.setActive(false);
            binoc.syncToCrosshair(crosshair);
            scope.syncToCrosshair(crosshair);
            return 1;
        }

        if (low == "usecallbox") {
            binoc.activeOptic = OpticsOverlayKind::None;
            scope.zoomed = false;
            tsu.setActive(false);
            callBox.beginCall(arg);
            binoc.syncToCrosshair(crosshair);
            scope.syncToCrosshair(crosshair);
            return 1;
        }

        if (low == detail::toLowerAscii(kStockDinoBaitSetWeaponCmd)) {
            binoc.activeOptic = OpticsOverlayKind::None;
            scope.zoomed = false;
            tsu.setActive(false);
            callBox.stopCall();
            binoc.syncToCrosshair(crosshair);
            scope.syncToCrosshair(crosshair);
            return 1;
        }

        if (low == "usebait") {
            return dinoBait.handleCommand(low);
        }

        if (low == detail::toLowerAscii(kStockSetWeaponStasisMineCmd)) {
            binoc.activeOptic = OpticsOverlayKind::None;
            scope.zoomed = false;
            tsu.setActive(false);
            callBox.stopCall();
            binoc.syncToCrosshair(crosshair);
            scope.syncToCrosshair(crosshair);
            return 1;
        }

        if (low == "usestasismine") {
            return stasisMine.handleCommand(low);
        }

        if (low == "loadscope" || low == "usescope" || low == "unusescope" ||
            low == "zoomfov" || low == "zoomed") {
            const std::int32_t rc = scope.handleCommand(low, arg);
            if (scope.zoomed) {
                binoc.activeOptic = OpticsOverlayKind::None;
                tsu.setActive(false);
                callBox.stopCall();
            }
            binoc.syncToCrosshair(crosshair);
            scope.syncToCrosshair(crosshair);
            return rc;
        }

        if (low == "showweapon" || low == "setscopefov" ||
            low == "setbinoc" || low == "setscope") {
            return crosshair.handleCommand(low, arg);
        }

        return 0;
    }

    void step(float dtSec) noexcept {
        shrinkArc.step(dtSec);
        callBox.step(dtSec);
        stasisMine.step(dtSec);
        coverScent.step(dtSec);
        binoc.syncToCrosshair(crosshair);
        scope.syncToCrosshair(crosshair);
    }

    std::size_t submitActiveTo(RenderDrawBatcher& batcher,
                               const VisualMaterialCache& cache,
                               std::uint32_t& nextMeshId,
                               float cameraDistance = 1.0f,
                               float opticsIntensity01 = 1.0f) const {
        std::size_t submitted = 0u;
        const float safeCameraDistance =
            (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 1.0f;
        if (callBox.beamVisible) {
            batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "no_fog",
                           nextMeshId++, 501u, safeCameraDistance);
            ++submitted;
        }
        if (tsu.active) {
            const std::uint32_t base = nextMeshId;
            tsu.submitTo(batcher, cache, base, safeCameraDistance);
            const std::uint32_t tsuCount = tsu.hologramVisible ? 2u : 1u;
            nextMeshId += tsuCount;
            submitted += tsuCount;
        }
        if (shrinkArc.arcActive) {
            batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "no_fog",
                           nextMeshId++, 502u, safeCameraDistance);
            ++submitted;
        }
        const OpticsOverlayKind optic = activeOptic();
        if (optic != OpticsOverlayKind::None &&
            submitOpticsOverlay(batcher, cache, optic, opticsIntensity01, nextMeshId)) {
            ++submitted;
        }
        return submitted;
    }

    void reset() {
        crosshair = CrosshairVisualState{};
        scope = ScopedWeaponVisualState{};
        shrinkArc.reset();
        callBox.reset();
        binoc.reset();
        dinoBait.reset();
        stasisMine.reset();
        tsu.reset();
        coverScent.reset();
    }
};

} // namespace pp::visuals
