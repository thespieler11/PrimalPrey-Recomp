#pragma once

#include "core/hunt.hpp"
#include "core/sss.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace pp {

// Typed loader for Equip.sss (H:\PP-scratch\native\verify-1215\corpus\scripts\Equip.sss).
// Defines the 9 non-firearm hunting equipment items (CallBox, Binoculars, WeaponScope,
// DinoBait, Nightvision, StasisMine, ThermalOptics, MappingDevice, CoverScent).
//
// NOTE: Range, Stun, and Ammo in Equip.sss are all set to 100 on every item and represent
// shop/UI bar ratings rather than simulation meters, seconds, or magazine counts.

enum class EquipmentKind : std::uint8_t {
    Unknown = 0u,
    CallBox,
    Binoculars,
    WeaponScope,
    DinoBait,
    Nightvision,
    StasisMine,
    ThermalOptics,
    MappingDevice,
    CoverScent,
};

inline EquipmentKind equipmentKindFromId(std::string_view id) noexcept {
    if (detail::hunt::iequalsAscii(id, "CallBox")) return EquipmentKind::CallBox;
    if (detail::hunt::iequalsAscii(id, "Binoculars")) return EquipmentKind::Binoculars;
    if (detail::hunt::iequalsAscii(id, "WeaponScope")) return EquipmentKind::WeaponScope;
    if (detail::hunt::iequalsAscii(id, "DinoBait")) return EquipmentKind::DinoBait;
    if (detail::hunt::iequalsAscii(id, "Nightvision")) return EquipmentKind::Nightvision;
    if (detail::hunt::iequalsAscii(id, "StasisMine")) return EquipmentKind::StasisMine;
    if (detail::hunt::iequalsAscii(id, "ThermalOptics")) return EquipmentKind::ThermalOptics;
    if (detail::hunt::iequalsAscii(id, "MappingDevice")) return EquipmentKind::MappingDevice;
    if (detail::hunt::iequalsAscii(id, "CoverScent")) return EquipmentKind::CoverScent;
    return EquipmentKind::Unknown;
}

struct EquipmentUiMetadata {
    std::string displayName;
    std::string description;
    std::int64_t price = 0;
    std::int64_t uiRangeBar = 0;
    std::int64_t uiStunBar = 0;
    std::int64_t uiAmmoBar = 0;
    std::int64_t baseEpisode = 0;
    std::int64_t subEpisode = 0;
    std::string ssmSource;
    std::string ssmClass;
    std::string ssmName;
    double ssmScale = 1.0;
};

struct EquipmentSpec {
    std::string id;     // SSS object name, e.g. "CoverScent"
    std::string parent; // Immediate SSS parent (empty in stock Equip.sss)
    EquipmentKind kind = EquipmentKind::Unknown;

    // Capability flags derived from EquipmentKind / Equip.sss descriptions.
    bool isOptics = false;       // Binoculars, WeaponScope, Nightvision, ThermalOptics
    bool attachesToWeapon = false; // WeaponScope (rail gun, rifle, tranquilizer rifle)
    bool reducesPlayerScent = false; // CoverScent
    bool emitsLureScent = false;     // DinoBait
    bool emitsDinoCall = false;      // CallBox
    bool isProximityMine = false;    // StasisMine
    bool showsOverheadMap = false;   // MappingDevice

    EquipmentUiMetadata ui{};
};

struct EquipmentScript {
    std::vector<EquipmentSpec> items;
    std::vector<sss::Diagnostic> diagnostics;

    const EquipmentSpec* findById(std::string_view id) const noexcept {
        for (const auto& item : items) {
            if (detail::hunt::iequalsAscii(item.id, id)) {
                return &item;
            }
        }
        return nullptr;
    }

    const EquipmentSpec* findByKind(EquipmentKind kind) const noexcept {
        if (kind == EquipmentKind::Unknown) {
            return nullptr;
        }
        for (const auto& item : items) {
            if (item.kind == kind) {
                return &item;
            }
        }
        return nullptr;
    }
};

inline EquipmentScript parseEquipmentScript(const sss::Document& doc) {
    EquipmentScript script{};
    script.diagnostics = doc.diagnostics();
    const auto resolved = detail::hunt::resolveSssInheritance(doc);
    script.items.reserve(resolved.size());

    for (const auto& obj : resolved) {
        EquipmentSpec spec{};
        spec.id = obj.name;
        spec.parent = obj.parent;
        spec.kind = equipmentKindFromId(obj.name);

        spec.isOptics = (spec.kind == EquipmentKind::Binoculars ||
                         spec.kind == EquipmentKind::WeaponScope ||
                         spec.kind == EquipmentKind::Nightvision ||
                         spec.kind == EquipmentKind::ThermalOptics);
        spec.attachesToWeapon = (spec.kind == EquipmentKind::WeaponScope);
        spec.reducesPlayerScent = (spec.kind == EquipmentKind::CoverScent);
        spec.emitsLureScent = (spec.kind == EquipmentKind::DinoBait);
        spec.emitsDinoCall = (spec.kind == EquipmentKind::CallBox);
        spec.isProximityMine = (spec.kind == EquipmentKind::StasisMine);
        spec.showsOverheadMap = (spec.kind == EquipmentKind::MappingDevice);

        if (const auto it = obj.fieldsLower.find("name"); it != obj.fieldsLower.end()) {
            spec.ui.displayName = detail::hunt::sssValueToString(it->second);
        }
        if (const auto it = obj.fieldsLower.find("desc"); it != obj.fieldsLower.end()) {
            spec.ui.description = detail::hunt::sssValueToString(it->second);
        }
        if (const auto it = obj.fieldsLower.find("price"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToInt(it->second); v.has_value()) {
                spec.ui.price = *v;
            }
        }
        if (const auto it = obj.fieldsLower.find("range"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToInt(it->second); v.has_value()) {
                spec.ui.uiRangeBar = *v;
            }
        }
        if (const auto it = obj.fieldsLower.find("stun"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToInt(it->second); v.has_value()) {
                spec.ui.uiStunBar = *v;
            }
        }
        if (const auto it = obj.fieldsLower.find("ammo"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToInt(it->second); v.has_value()) {
                spec.ui.uiAmmoBar = *v;
            }
        }
        if (const auto it = obj.fieldsLower.find("baseepisode"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToInt(it->second); v.has_value()) {
                spec.ui.baseEpisode = *v;
            }
        }
        if (const auto it = obj.fieldsLower.find("subepisode"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToInt(it->second); v.has_value()) {
                spec.ui.subEpisode = *v;
            }
        }
        if (const auto it = obj.fieldsLower.find("ssmsource"); it != obj.fieldsLower.end()) {
            spec.ui.ssmSource = detail::hunt::sssValueToString(it->second);
        }
        if (const auto it = obj.fieldsLower.find("ssmclass"); it != obj.fieldsLower.end()) {
            spec.ui.ssmClass = detail::hunt::sssValueToString(it->second);
        }
        if (const auto it = obj.fieldsLower.find("ssmname"); it != obj.fieldsLower.end()) {
            spec.ui.ssmName = detail::hunt::sssValueToString(it->second);
        }
        if (const auto it = obj.fieldsLower.find("ssmscale"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value()) {
                spec.ui.ssmScale = *v;
            }
        }

        script.items.push_back(std::move(spec));
    }
    return script;
}

inline EquipmentScript parseEquipmentScript(std::string_view text) {
    return parseEquipmentScript(sss::parse(text));
}

// Exe parity: SPlayer::vtable[22] (vt=0x005C43A0, entry 0x004B3D1A).
// Block A (0x004B4598..0x004B4639) and Block B (0x004B47EE..0x004B488E):
//   - Calls world->getHour() (0x47094f -> 0x472fdb -> 0x451350), converts int to float.
//   - Compares against 5.0 (0x005C1D60 f64) at 0x004B45BD/0x004B4813 and
//     18.0 (0x005C4450 f64) at 0x004B45CD/0x004B4823.
//   - Night-vision window is active when hour < 5.0 || hour > 18.0.
//   - Block A searches inventory list [player+0x220] for "NightVisionBinocs" (0x005FB12C).
//   - Block B checks [player+0x200] == 1 (optics active) and switches [player+0x270]
//     from 0 (off) to 2 (night vision).
inline constexpr const char* kNightVisionBinocsItemName = "NightVisionBinocs";
inline constexpr float kNightVisionHourEndExclusive = 5.0f;
inline constexpr float kNightVisionHourStartExclusive = 18.0f;
inline constexpr std::uint32_t kPlayerOpticsModeOff = 0u;
inline constexpr std::uint32_t kPlayerOpticsModeNightVision = 2u;

inline bool isNightVisionHour(float hour) noexcept {
    return std::isfinite(hour) &&
           (hour < kNightVisionHourEndExclusive || hour > kNightVisionHourStartExclusive);
}

inline bool shouldActivateNightVisionMode(float hour,
                                          bool opticsActive,
                                          std::uint32_t currentVisionMode) noexcept {
    return isNightVisionHour(hour) && opticsActive && currentVisionMode == kPlayerOpticsModeOff;
}

// Exe parity: SDENightVision ctor (0x00442860..0x0044291C, vt=0x005C1C24),
// SDENightVision::vtable[13] (0x0044291D..0x004429DD), and
// SDENightVision::vtable[18] (0x004429DE..0x00442A57):
//   - Ctor initializes [this+0x194] = 0 (inactive) and [this+0x198] = -1 (0xffffffff).
//   - vtable[13] (use/toggle): calls base SDEBinoc::vtable[13] (0x461e14), then:
//       * if [this+0x194] == 0: calls SD3D6Parser::vtable[135] (+0x21c) and stores the
//         returned handle into [this+0x198];
//       * if [this+0x194] != 0: calls SD3D6Parser::vtable[136] (+0x220) with [this+0x198];
//       * unconditionally flips [this+0x194] (0->1, nonzero->0).
//   - vtable[18] (holster/deactivate): calls base 0x43bfc0, invokes SD3D6Parser::vtable[136]
//     (+0x220) with [this+0x198] ONLY when [this+0x194] != 0, and clears [this+0x194] = 0
//     (leaves [this+0x198] unchanged).
inline constexpr std::int32_t kInvalidNightVisionEffectHandle = -1;

enum class NightVisionToggleAction : std::uint8_t {
    ActivateVtable135 = 0u,   // SD3D6Parser::vtable[135] (+0x21c) -> returns new handle
    DeactivateVtable136 = 1u, // SD3D6Parser::vtable[136] (+0x220) -> takes stored handle
};

struct NightVisionItemState {
    bool active = false;                                           // [this+0x194]
    std::int32_t effectHandle = kInvalidNightVisionEffectHandle;   // [this+0x198]
};

struct NightVisionToggleResult {
    NightVisionToggleAction action = NightVisionToggleAction::ActivateVtable135;
    std::int32_t effectHandle = kInvalidNightVisionEffectHandle;
};

inline NightVisionToggleResult toggleNightVisionItem(
    NightVisionItemState& state,
    std::int32_t activatedEffectHandle = kInvalidNightVisionEffectHandle) noexcept {
    NightVisionToggleResult result{};
    if (!state.active) {
        state.effectHandle = activatedEffectHandle;
        result.action = NightVisionToggleAction::ActivateVtable135;
        result.effectHandle = activatedEffectHandle;
    } else {
        result.action = NightVisionToggleAction::DeactivateVtable136;
        result.effectHandle = state.effectHandle;
    }
    state.active = !state.active;
    return result;
}

inline bool deactivateNightVisionItem(NightVisionItemState& state) noexcept {
    const bool wasActive = state.active;
    state.active = false;
    return wasActive; // Calls SD3D6Parser::vtable[136] (+0x220) with state.effectHandle only if previously active
}

} // namespace pp
