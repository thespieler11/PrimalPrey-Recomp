#pragma once

#include "core/hunt.hpp"
#include "core/sss.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace pp {

// Typed loader for Projectiles.sss (H:\PP-scratch\native\verify-1215\corpus\scripts\Projectiles.sss).
// Uses detail::hunt::resolveSssInheritance to preserve Object:Parent inheritance and
// last-wins duplicate key semantics.
//
// Simulation fields (Velocity, Deceleration, EnergyOfVelocity, Drift, DropAcceleration,
// SpreadAngle, SpreadShots, StateChangePercent, DmgNonKZ*/DmgKZ*/DmgHead*/DmgType, LifeSpan,
// GroundSpan, ActorSpan, GrowPS) are kept strictly separate from shop/UI display bar stats
// (uiRangeBar, uiStunBar, uiAmmoBar, price, baseEpisode, subEpisode, ssm*).

enum class ProjectileDamageType : std::int32_t {
    Unknown = 0,
    Wound = 1,       // Projectiles.sss: DmgType 1 (Projectile base, RailProj, RifleProj, ShotgunProj)
    Tranquilize = 2, // Projectiles.sss: DmgType 2 (ElectroProj, SonicProj, SonicVisible, TrankProj, TrankRifleProj)
    Stun = 3,        // Projectiles.sss: DmgType 3 (StasisProj)
    Foam = 4,        // Projectiles.sss: DmgType 4 (FoamProj)
    Shrink = 5,      // Projectiles.sss: DmgType 5 (ShrinkProj)
};

inline ProjectileDamageType projectileDamageTypeFromInt(std::int64_t raw) noexcept {
    switch (raw) {
        case 1: return ProjectileDamageType::Wound;
        case 2: return ProjectileDamageType::Tranquilize;
        case 3: return ProjectileDamageType::Stun;
        case 4: return ProjectileDamageType::Foam;
        case 5: return ProjectileDamageType::Shrink;
        default: return ProjectileDamageType::Unknown;
    }
}

struct ProjectileDamageRange {
    double min = 0.0;
    double max = 0.0;
};

// Shop / UI metadata parsed from Projectiles.sss.
// NOTE: Range, Stun, and Ammo in Projectiles.sss are UI bar percentages/ratings (not meters,
// seconds, or magazine counts; cf. Equip.sss where every equipment item sets Range/Stun/Ammo 100).
struct ProjectileUiMetadata {
    bool hasUiMetadata = false;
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

struct ProjectileSpec {
    std::string id;     // SSS object name, e.g. "TrankProj"
    std::string parent; // Immediate SSS parent, e.g. "Projectile"

    // Simulation flags
    bool isSonic = false;
    bool isRailgun = false;
    bool isFireArm = false;
    bool hasIsFireArm = false;
    bool canCollide = true;
    bool floating = false;
    bool spriteAct = false;

    // Spread
    double spreadAngleDeg = 0.0;
    std::int64_t spreadShots = 1;

    // Ballistics (units from Projectiles.sss comments lines 73-79)
    double velocity = 0.0;           // m/s (muzzle velocity)
    double deceleration = 0.0;       // m/s/s (drag)
    double energyOfVelocity = 0.0;   // foot-pounds factor (velocity * this)
    double drift = 0.0;              // wind acceleration multiplier (this * wind velocity)
    double dropAcceleration = 0.0;   // m/s/s (gravity)
    double stateChangePercent = 0.0; // fraction of muzzle velocity to start approximating

    // Damage ranges and type
    ProjectileDamageRange dmgNonKz{};
    ProjectileDamageRange dmgKz{};
    ProjectileDamageRange dmgHead{};
    std::int64_t dmgTypeRaw = 0;
    ProjectileDamageType dmgType = ProjectileDamageType::Unknown;

    // Lifespan and spans
    double lifeSpan = 0.0;
    double groundSpan = 0.0;
    double actorSpan = 0.0;
    double growPerSecond = 0.0;

    // Presentation / model references
    std::string ammoChar;
    std::string model;
    std::string modelClass;
    std::string collision;

    // Separate shop/UI metadata (NOT simulation units)
    ProjectileUiMetadata ui{};
};

struct ProjectileCollisionScheme {
    std::string id;
    std::string parent;
    std::map<std::string, std::string> particles;
    std::map<std::string, std::string> overlays;
    std::map<std::string, std::string> models;
    std::map<std::string, std::string> sounds;
};

struct ProjectileScript {
    std::vector<ProjectileSpec> projectiles;
    std::vector<ProjectileCollisionScheme> collisionSchemes;
    std::map<std::string, std::size_t> indexByIdLower;

    const ProjectileSpec* findById(std::string_view id) const noexcept {
        const auto it = indexByIdLower.find(detail::hunt::toLowerAscii(id));
        if (it == indexByIdLower.end()) {
            return nullptr;
        }
        return &projectiles[it->second];
    }

    const ProjectileSpec* findByDisplayName(std::string_view name) const noexcept {
        const std::string target = detail::hunt::toLowerAscii(name);
        for (const auto& spec : projectiles) {
            if (spec.ui.hasUiMetadata && detail::hunt::toLowerAscii(spec.ui.displayName) == target) {
                return &spec;
            }
        }
        return nullptr;
    }
};

namespace detail {
namespace projectiles {

inline bool isDerivedFrom(
    const std::map<std::string, std::string>& parentLowerByLower,
    std::string_view nameLower,
    std::string_view ancestorLower) noexcept {
    std::string cur(nameLower);
    for (std::size_t guard = 0u; guard < 64u; ++guard) {
        if (cur == ancestorLower) {
            return true;
        }
        const auto it = parentLowerByLower.find(cur);
        if (it == parentLowerByLower.end() || it->second.empty()) {
            return false;
        }
        cur = it->second;
    }
    return false;
}

inline std::optional<double> readDouble(const std::map<std::string, sss::Value>& fields, const char* keyLower) {
    const auto it = fields.find(keyLower);
    if (it == fields.end()) {
        return std::nullopt;
    }
    if (const auto* d = std::get_if<double>(&it->second)) {
        return *d;
    }
    if (const auto* i = std::get_if<std::int64_t>(&it->second)) {
        return static_cast<double>(*i);
    }
    if (const auto* b = std::get_if<bool>(&it->second)) {
        return *b ? 1.0 : 0.0;
    }
    return std::nullopt;
}

inline std::optional<std::int64_t> readInt(const std::map<std::string, sss::Value>& fields, const char* keyLower) {
    const auto it = fields.find(keyLower);
    if (it == fields.end()) {
        return std::nullopt;
    }
    if (const auto* i = std::get_if<std::int64_t>(&it->second)) {
        return *i;
    }
    if (const auto* b = std::get_if<bool>(&it->second)) {
        return *b ? 1 : 0;
    }
    if (const auto* d = std::get_if<double>(&it->second)) {
        if (std::isfinite(*d) && std::trunc(*d) == *d) {
            return static_cast<std::int64_t>(*d);
        }
    }
    return std::nullopt;
}

inline std::optional<bool> readBool(const std::map<std::string, sss::Value>& fields, const char* keyLower) {
    if (const auto i = readInt(fields, keyLower)) {
        return *i != 0;
    }
    return std::nullopt;
}

inline std::optional<std::string> readString(const std::map<std::string, sss::Value>& fields, const char* keyLower) {
    const auto it = fields.find(keyLower);
    if (it == fields.end()) {
        return std::nullopt;
    }
    if (const auto* s = std::get_if<std::string>(&it->second)) {
        return *s;
    }
    return std::nullopt;
}

inline void collectPrefixedStrings(
    const std::map<std::string, sss::Value>& fields,
    std::string_view prefixLower,
    std::map<std::string, std::string>& out) {
    for (const auto& [k, v] : fields) {
        if (k.size() >= prefixLower.size() && k.compare(0u, prefixLower.size(), prefixLower) == 0) {
            if (const auto* s = std::get_if<std::string>(&v)) {
                out[k] = *s;
            }
        }
    }
}

} // namespace projectiles
} // namespace detail

inline ProjectileScript parseProjectileScript(const sss::Document& doc) {
    const auto resolved = detail::hunt::resolveSssInheritance(doc);

    std::map<std::string, std::string> parentLowerByLower;
    for (const auto& obj : resolved) {
        parentLowerByLower[detail::hunt::toLowerAscii(obj.name)] = detail::hunt::toLowerAscii(obj.parent);
    }

    ProjectileScript script{};
    for (const auto& obj : resolved) {
        const std::string nameLower = detail::hunt::toLowerAscii(obj.name);
        if (detail::projectiles::isDerivedFrom(parentLowerByLower, nameLower, "projectilecollision")) {
            ProjectileCollisionScheme scheme{};
            scheme.id = obj.name;
            scheme.parent = obj.parent;
            detail::projectiles::collectPrefixedStrings(obj.fieldsLower, "particle", scheme.particles);
            detail::projectiles::collectPrefixedStrings(obj.fieldsLower, "overlay", scheme.overlays);
            detail::projectiles::collectPrefixedStrings(obj.fieldsLower, "model", scheme.models);
            detail::projectiles::collectPrefixedStrings(obj.fieldsLower, "sound", scheme.sounds);
            script.collisionSchemes.push_back(std::move(scheme));
            continue;
        }
        if (!detail::projectiles::isDerivedFrom(parentLowerByLower, nameLower, "projectile")) {
            continue;
        }

        ProjectileSpec spec{};
        spec.id = obj.name;
        spec.parent = obj.parent;
        const auto& f = obj.fieldsLower;

        if (const auto v = detail::projectiles::readBool(f, "issonic")) spec.isSonic = *v;
        if (const auto v = detail::projectiles::readBool(f, "israilgun")) spec.isRailgun = *v;
        if (const auto v = detail::projectiles::readBool(f, "isfirearm")) {
            spec.hasIsFireArm = true;
            spec.isFireArm = *v;
        }
        if (const auto v = detail::projectiles::readBool(f, "cancollide")) spec.canCollide = *v;
        if (const auto v = detail::projectiles::readBool(f, "floating")) spec.floating = *v;
        if (const auto v = detail::projectiles::readBool(f, "spriteact")) spec.spriteAct = *v;

        if (const auto v = detail::projectiles::readDouble(f, "spreadangle")) spec.spreadAngleDeg = *v;
        if (const auto v = detail::projectiles::readInt(f, "spreadshots")) spec.spreadShots = *v;

        if (const auto v = detail::projectiles::readDouble(f, "velocity")) spec.velocity = *v;
        if (const auto v = detail::projectiles::readDouble(f, "deceleration")) spec.deceleration = *v;
        if (const auto v = detail::projectiles::readDouble(f, "energyofvelocity")) spec.energyOfVelocity = *v;
        if (const auto v = detail::projectiles::readDouble(f, "drift")) spec.drift = *v;
        if (const auto v = detail::projectiles::readDouble(f, "dropacceleration")) spec.dropAcceleration = *v;
        if (const auto v = detail::projectiles::readDouble(f, "statechangepercent")) spec.stateChangePercent = *v;

        if (const auto v = detail::projectiles::readDouble(f, "dmgnonkzmin")) spec.dmgNonKz.min = *v;
        if (const auto v = detail::projectiles::readDouble(f, "dmgnonkzmax")) spec.dmgNonKz.max = *v;
        if (const auto v = detail::projectiles::readDouble(f, "dmgkzmin")) spec.dmgKz.min = *v;
        if (const auto v = detail::projectiles::readDouble(f, "dmgkzmax")) spec.dmgKz.max = *v;
        if (const auto v = detail::projectiles::readDouble(f, "dmgheadmin")) spec.dmgHead.min = *v;
        if (const auto v = detail::projectiles::readDouble(f, "dmgheadmax")) spec.dmgHead.max = *v;
        if (const auto v = detail::projectiles::readInt(f, "dmgtype")) {
            spec.dmgTypeRaw = *v;
            spec.dmgType = projectileDamageTypeFromInt(*v);
        }

        if (const auto v = detail::projectiles::readDouble(f, "lifespan")) spec.lifeSpan = *v;
        if (const auto v = detail::projectiles::readDouble(f, "groundspan")) spec.groundSpan = *v;
        if (const auto v = detail::projectiles::readDouble(f, "actorspan")) spec.actorSpan = *v;
        if (const auto v = detail::projectiles::readDouble(f, "growps")) spec.growPerSecond = *v;

        if (const auto v = detail::projectiles::readString(f, "ammochar")) spec.ammoChar = *v;
        if (const auto v = detail::projectiles::readString(f, "model")) spec.model = *v;
        if (const auto v = detail::projectiles::readString(f, "modelclass")) spec.modelClass = *v;
        if (const auto v = detail::projectiles::readString(f, "collision")) spec.collision = *v;

        // UI / shop metadata
        if (const auto v = detail::projectiles::readString(f, "name")) {
            spec.ui.hasUiMetadata = true;
            spec.ui.displayName = *v;
        }
        if (const auto v = detail::projectiles::readString(f, "desc")) spec.ui.description = *v;
        if (const auto v = detail::projectiles::readInt(f, "price")) spec.ui.price = *v;
        if (const auto v = detail::projectiles::readInt(f, "range")) spec.ui.uiRangeBar = *v;
        if (const auto v = detail::projectiles::readInt(f, "stun")) spec.ui.uiStunBar = *v;
        if (const auto v = detail::projectiles::readInt(f, "ammo")) spec.ui.uiAmmoBar = *v;
        if (const auto v = detail::projectiles::readInt(f, "baseepisode")) spec.ui.baseEpisode = *v;
        if (const auto v = detail::projectiles::readInt(f, "subepisode")) spec.ui.subEpisode = *v;
        if (const auto v = detail::projectiles::readString(f, "ssmsource")) spec.ui.ssmSource = *v;
        if (const auto v = detail::projectiles::readString(f, "ssmclass")) spec.ui.ssmClass = *v;
        if (const auto v = detail::projectiles::readString(f, "ssmname")) spec.ui.ssmName = *v;
        if (const auto v = detail::projectiles::readDouble(f, "ssmscale")) spec.ui.ssmScale = *v;

        const std::size_t idx = script.projectiles.size();
        script.indexByIdLower[nameLower] = idx;
        script.projectiles.push_back(std::move(spec));
    }

    return script;
}

inline ProjectileScript parseProjectileScript(std::string_view text) {
    return parseProjectileScript(sss::parse(text));
}

} // namespace pp
