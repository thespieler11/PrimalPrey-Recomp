#pragma once

#include "core/hunt.hpp"
#include "core/sss.hpp"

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

} // namespace pp
