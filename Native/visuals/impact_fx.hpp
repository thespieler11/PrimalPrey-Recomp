#pragma once

#include "visuals/water_anim.hpp"
#include "visuals/weather_sky.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pp::visuals {

// Clean-room parser and resolver for Primal Prey 1.0.0.1 projectile visual
// effects, collision-surface particles/overlays/models, and decal parameters
// sourced from Projectiles.sss.

enum class ImpactSurfaceKind : std::size_t {
    Dirt = 0,
    Water = 1,
    Animal = 2,
    Wood = 3,
    Branch = 4,
    Generic = 5,
};

inline constexpr std::size_t kImpactSurfaceCount = 6;

inline constexpr std::string_view impactSurfaceKey(ImpactSurfaceKind surface) noexcept {
    switch (surface) {
        case ImpactSurfaceKind::Dirt:    return "dirt";
        case ImpactSurfaceKind::Water:   return "water";
        case ImpactSurfaceKind::Animal:  return "animal";
        case ImpactSurfaceKind::Wood:    return "wood";
        case ImpactSurfaceKind::Branch:  return "branch";
        case ImpactSurfaceKind::Generic: return "generic";
    }
    return "generic";
}

inline std::optional<ImpactSurfaceKind> parseImpactSurfaceKind(std::string_view token) {
    const std::string low = detail::toLowerAscii(token);
    if (low == "dirt") {
        return ImpactSurfaceKind::Dirt;
    }
    if (low == "water") {
        return ImpactSurfaceKind::Water;
    }
    if (low == "animal") {
        return ImpactSurfaceKind::Animal;
    }
    if (low == "wood") {
        return ImpactSurfaceKind::Wood;
    }
    if (low == "branch") {
        return ImpactSurfaceKind::Branch;
    }
    if (low == "generic") {
        return ImpactSurfaceKind::Generic;
    }
    return std::nullopt;
}

namespace detail {

// Parses Projectiles.sss entries formatted as "surface:[asset]".
// Returns false if malformed or surface unknown.
inline bool parseSurfaceAssetEntry(std::string_view raw,
                                   ImpactSurfaceKind& outSurface,
                                   std::string& outAsset) {
    const std::size_t colon = raw.find(':');
    if (colon == std::string_view::npos) {
        return false;
    }
    const auto surface = parseImpactSurfaceKind(raw.substr(0, colon));
    if (!surface.has_value()) {
        return false;
    }
    std::string_view rest = raw.substr(colon + 1);
    if (rest.size() >= 2 && rest.front() == '[' && rest.back() == ']') {
        rest = rest.substr(1, rest.size() - 2);
    }
    outSurface = *surface;
    outAsset = std::string(rest);
    return true;
}

inline bool isProjectileCollisionAncestor(
    const std::unordered_map<std::string, std::string>& baseByLowerName,
    std::string_view lowerName,
    std::string_view targetLowerBase) {
    std::string cur(lowerName);
    for (int depth = 0; depth < 16; ++depth) {
        if (cur == targetLowerBase) {
            return true;
        }
        const auto it = baseByLowerName.find(cur);
        if (it == baseByLowerName.end() || it->second.empty()) {
            return false;
        }
        cur = it->second;
    }
    return false;
}

inline std::vector<const sss::Object*> buildInheritanceChain(
    const std::unordered_map<std::string, const sss::Object*>& objByLowerName,
    const std::unordered_map<std::string, std::string>& baseByLowerName,
    std::string_view lowerName) {
    std::vector<const sss::Object*> chain;
    std::string cur(lowerName);
    for (int depth = 0; depth < 16; ++depth) {
        const auto objIt = objByLowerName.find(cur);
        if (objIt == objByLowerName.end()) {
            break;
        }
        chain.push_back(objIt->second);
        const auto baseIt = baseByLowerName.find(cur);
        if (baseIt == baseByLowerName.end() || baseIt->second.empty()) {
            break;
        }
        cur = baseIt->second;
    }
    std::reverse(chain.begin(), chain.end());
    return chain;
}

} // namespace detail

struct ProjectileCollisionScheme {
    std::string objectName;
    std::string baseName;
    std::array<std::vector<std::string>, kImpactSurfaceCount> particles{};
    std::array<std::vector<std::string>, kImpactSurfaceCount> overlays{};
    std::array<std::vector<std::string>, kImpactSurfaceCount> models{};

    std::string_view firstParticle(ImpactSurfaceKind surface) const noexcept {
        const auto& list = particles[static_cast<std::size_t>(surface)];
        return list.empty() ? std::string_view{} : std::string_view(list.front());
    }

    std::string_view firstOverlay(ImpactSurfaceKind surface) const noexcept {
        const auto& list = overlays[static_cast<std::size_t>(surface)];
        return list.empty() ? std::string_view{} : std::string_view(list.front());
    }

    std::string_view firstModel(ImpactSurfaceKind surface) const noexcept {
        const auto& list = models[static_cast<std::size_t>(surface)];
        return list.empty() ? std::string_view{} : std::string_view(list.front());
    }
};

struct ProjectileVisualSpec {
    std::string objectName;
    std::string baseName;
    std::string collisionName;

    bool isSonic = false;
    bool isRailgun = false;
    bool floating = false;
    bool spriteAct = false;

    std::string model;
    std::string modelClass;

    float lifeSpanSec = 15.0f;
    float groundSpanSec = 30.0f;
    float actorSpanSec = 0.0001f;
    float growPerSec = 0.0f;

    std::string groundHitClassId;
    std::string actorHitClassId;
    std::string staticHitClassId;
    float groundHoleScale = 0.5f;
    float actorHoleScale = 1.0f;
    float staticHoleScale = 1.0f;

    std::string particleTexture;
    float particleSpeed = 4.0f;
    float particleLifeSpanSec = 5.0f;
    float particleGravity = 20.0f;
    float particleScale = 1.0f;

    bool hasParticleTexture() const noexcept {
        if (particleTexture.empty()) {
            return false;
        }
        return detail::toLowerAscii(particleTexture) != "null";
    }
};

struct ProjectilesVisualTable {
    std::vector<ProjectileCollisionScheme> collisionSchemes;
    std::vector<ProjectileVisualSpec> projectiles;

    const ProjectileCollisionScheme* findCollision(std::string_view name) const noexcept {
        const std::string target = detail::toLowerAscii(name);
        for (const auto& scheme : collisionSchemes) {
            if (detail::toLowerAscii(scheme.objectName) == target) {
                return &scheme;
            }
        }
        return nullptr;
    }

    const ProjectileVisualSpec* findProjectile(std::string_view name) const noexcept {
        const std::string target = detail::toLowerAscii(name);
        for (const auto& proj : projectiles) {
            if (detail::toLowerAscii(proj.objectName) == target) {
                return &proj;
            }
        }
        return nullptr;
    }

    const ProjectileCollisionScheme* resolveCollisionForProjectile(
        const ProjectileVisualSpec& proj) const noexcept {
        if (!proj.collisionName.empty()) {
            if (const auto* exact = findCollision(proj.collisionName)) {
                return exact;
            }
        }
        if (const auto* base = findCollision("ProjectileCollision")) {
            return base;
        }
        return collisionSchemes.empty() ? nullptr : &collisionSchemes.front();
    }
};

inline ProjectilesVisualTable parseProjectilesVisualSss(std::string_view text) {
    const sss::Document doc = sss::parse(text);
    ProjectilesVisualTable table{};

    std::unordered_map<std::string, const sss::Object*> objByLowerName;
    std::unordered_map<std::string, std::string> baseByLowerName;
    struct ParsedMeta {
        const sss::Object* obj = nullptr;
        std::string name;
        std::string lowerName;
        std::string baseName;
        std::string lowerBase;
    };
    std::vector<ParsedMeta> metas;
    metas.reserve(doc.objects().size());

    for (const auto& obj : doc.objects()) {
        std::string_view baseView;
        std::string name = detail::stripInheritanceBase(obj.name, &baseView);
        std::string lowerName = detail::toLowerAscii(name);
        std::string baseName(baseView);
        std::string lowerBase = detail::toLowerAscii(baseName);
        objByLowerName[lowerName] = &obj;
        baseByLowerName[lowerName] = lowerBase;
        metas.push_back(ParsedMeta{&obj, std::move(name), std::move(lowerName),
                                   std::move(baseName), std::move(lowerBase)});
    }

    for (const auto& meta : metas) {
        if (detail::isProjectileCollisionAncestor(baseByLowerName, meta.lowerName,
                                                  "projectilecollision")) {
            ProjectileCollisionScheme scheme{};
            scheme.objectName = meta.name;
            scheme.baseName = meta.baseName;

            const auto chain = detail::buildInheritanceChain(objByLowerName, baseByLowerName,
                                                             meta.lowerName);
            for (const sss::Object* layer : chain) {
                for (const auto& field : layer->fields) {
                    const std::string key = detail::toLowerAscii(field.key);
                    const std::string val = detail::valueToString(field.value);
                    ImpactSurfaceKind surface{};
                    std::string asset;
                    if (key.rfind("particle", 0) == 0) {
                        if (detail::parseSurfaceAssetEntry(val, surface, asset) && !asset.empty()) {
                            scheme.particles[static_cast<std::size_t>(surface)].push_back(
                                std::move(asset));
                        }
                    } else if (key.rfind("overlay", 0) == 0) {
                        if (detail::parseSurfaceAssetEntry(val, surface, asset) && !asset.empty()) {
                            scheme.overlays[static_cast<std::size_t>(surface)].push_back(
                                std::move(asset));
                        }
                    } else if (key.rfind("model", 0) == 0) {
                        if (detail::parseSurfaceAssetEntry(val, surface, asset) && !asset.empty()) {
                            scheme.models[static_cast<std::size_t>(surface)].push_back(
                                std::move(asset));
                        }
                    }
                }
            }
            table.collisionSchemes.push_back(std::move(scheme));
            continue;
        }

        if (detail::isProjectileCollisionAncestor(baseByLowerName, meta.lowerName, "projectile")) {
            ProjectileVisualSpec spec{};
            spec.objectName = meta.name;
            spec.baseName = meta.baseName;

            const auto chain = detail::buildInheritanceChain(objByLowerName, baseByLowerName,
                                                             meta.lowerName);
            for (const sss::Object* layer : chain) {
                for (const auto& field : layer->fields) {
                    const std::string key = detail::toLowerAscii(field.key);
                    const std::string val = detail::valueToString(field.value);
                    if (key == "collision") {
                        spec.collisionName = val;
                    } else if (key == "issonic") {
                        spec.isSonic = (detail::valueToInt32(field.value, 0) != 0);
                    } else if (key == "israilgun") {
                        spec.isRailgun = (detail::valueToInt32(field.value, 0) != 0);
                    } else if (key == "floating") {
                        spec.floating = (detail::valueToInt32(field.value, 0) != 0);
                    } else if (key == "spriteact") {
                        spec.spriteAct = (detail::valueToInt32(field.value, 0) != 0);
                    } else if (key == "model") {
                        spec.model = val;
                    } else if (key == "modelclass") {
                        spec.modelClass = val;
                    } else if (key == "lifespan") {
                        spec.lifeSpanSec = detail::valueToFloat(field.value, spec.lifeSpanSec);
                    } else if (key == "groundspan") {
                        spec.groundSpanSec = detail::valueToFloat(field.value, spec.groundSpanSec);
                    } else if (key == "actorspan") {
                        spec.actorSpanSec = detail::valueToFloat(field.value, spec.actorSpanSec);
                    } else if (key == "growps") {
                        spec.growPerSec = detail::valueToFloat(field.value, spec.growPerSec);
                    } else if (key == "groundhitclassid") {
                        spec.groundHitClassId = val;
                    } else if (key == "actorhitclassid") {
                        spec.actorHitClassId = val;
                    } else if (key == "statichitclassid") {
                        spec.staticHitClassId = val;
                    } else if (key == "groundholescale") {
                        spec.groundHoleScale =
                            detail::valueToFloat(field.value, spec.groundHoleScale);
                    } else if (key == "actorholescale") {
                        spec.actorHoleScale =
                            detail::valueToFloat(field.value, spec.actorHoleScale);
                    } else if (key == "staticholescale") {
                        spec.staticHoleScale =
                            detail::valueToFloat(field.value, spec.staticHoleScale);
                    } else if (key == "particletexture") {
                        spec.particleTexture = val;
                    } else if (key == "particlespeed") {
                        spec.particleSpeed = detail::valueToFloat(field.value, spec.particleSpeed);
                    } else if (key == "particlelifespan") {
                        spec.particleLifeSpanSec =
                            detail::valueToFloat(field.value, spec.particleLifeSpanSec);
                    } else if (key == "particlegravity") {
                        spec.particleGravity =
                            detail::valueToFloat(field.value, spec.particleGravity);
                    } else if (key == "particlescale") {
                        spec.particleScale = detail::valueToFloat(field.value, spec.particleScale);
                    }
                }
            }
            table.projectiles.push_back(std::move(spec));
        }
    }

    return table;
}

struct ImpactFxSpawnDesc {
    ImpactSurfaceKind surface = ImpactSurfaceKind::Generic;
    std::string particleTexture;
    std::string decalClassId;
    std::string impactModel;
    float decalScale = 1.0f;
    float decalLifeSpanSec = 0.0f;
    float trailParticleScale = 0.0f;
    bool hasWaterSplash = false;
};

inline ImpactFxSpawnDesc resolveImpactFx(const ProjectilesVisualTable& table,
                                         std::string_view projectileName,
                                         ImpactSurfaceKind surface,
                                         bool isStaticGeometry = false) {
    ImpactFxSpawnDesc out{};
    out.surface = surface;
    out.hasWaterSplash = (surface == ImpactSurfaceKind::Water);

    const auto* proj = table.findProjectile(projectileName);
    const auto* scheme = proj ? table.resolveCollisionForProjectile(*proj)
                              : table.findCollision("ProjectileCollision");

    if (scheme) {
        out.particleTexture = std::string(scheme->firstParticle(surface));
        out.impactModel = std::string(scheme->firstModel(surface));
        out.decalClassId = std::string(scheme->firstOverlay(surface));
    }

    if (proj) {
        if (proj->hasParticleTexture()) {
            out.trailParticleScale = proj->particleScale;
        }
        if (surface == ImpactSurfaceKind::Animal) {
            if (!proj->actorHitClassId.empty()) {
                out.decalClassId = proj->actorHitClassId;
            }
            out.decalScale = proj->actorHoleScale;
            out.decalLifeSpanSec = proj->actorSpanSec;
        } else if (surface == ImpactSurfaceKind::Water) {
            out.decalClassId.clear();
            out.decalScale = 0.0f;
            out.decalLifeSpanSec = 0.0f;
        } else if (isStaticGeometry) {
            if (!proj->staticHitClassId.empty()) {
                out.decalClassId = proj->staticHitClassId;
            }
            out.decalScale = proj->staticHoleScale;
            out.decalLifeSpanSec = proj->groundSpanSec;
        } else {
            if (!proj->groundHitClassId.empty()) {
                out.decalClassId = proj->groundHitClassId;
            }
            out.decalScale = proj->groundHoleScale;
            out.decalLifeSpanSec = proj->groundSpanSec;
        }
    }

    return out;
}

// ---------------------------------------------------------------------------
// Footprint decals (corpus STX stems) & bounded transient FX queue
// ---------------------------------------------------------------------------

// Grounded in corpus STX assets:
//   0034-footprint_gastonia.stx .. 0043-footprint_utahraptor.stx
//   0046-ripple.stx (water footsteps: footstep-water01/02 at 0x005FAC9C/0x005FACC0)
inline constexpr std::array<std::string_view, 10> kStockFootprintTextureStems = {
    "footprint_gastonia",
    "footprint_hunter",
    "footprint_iguanadon",
    "footprint_lambeosaurus",
    "footprint_raptor",
    "footprint_styrachosaurus",
    "footprint_trex",
    "footprint_triceratops",
    "footprint_troodon",
    "footprint_utahraptor",
};

inline constexpr std::string_view kStockWaterRippleTextureStem = "ripple";

// PLACEHOLDER: pending original binary parity
inline constexpr float kPlaceholderFootprintLifeSec = 20.0f;
// PLACEHOLDER: pending original binary parity
inline constexpr float kPlaceholderWaterRippleLifeSec = 2.5f;
// PLACEHOLDER: pending original binary parity
inline constexpr float kPlaceholderImpactParticleLifeSec = 0.75f;
// PLACEHOLDER: pending original binary parity
inline constexpr float kPlaceholderWaterSplashLifeSec = 1.0f;
// PLACEHOLDER: pending original binary parity
inline constexpr float kPlaceholderImpactModelLifeSec = 10.0f;

namespace detail {

// Strips optional "file;" prefix, directory path, file extension, and 4-digit
// archive prefix (e.g. "0252-flash_railgun.stx" -> "flash_railgun") in-place
// without allocating so callers remain constexpr-friendly.
inline constexpr std::string_view stripAssetStemPrefixAndExt(std::string_view raw) noexcept {
    const std::size_t slash = raw.find_last_of("/\\");
    if (slash != std::string_view::npos) {
        raw.remove_prefix(slash + 1u);
    }
    if (raw.size() >= 5u &&
        (raw[0] == 'f' || raw[0] == 'F') &&
        (raw[1] == 'i' || raw[1] == 'I') &&
        (raw[2] == 'l' || raw[2] == 'L') &&
        (raw[3] == 'e' || raw[3] == 'E') &&
        raw[4] == ';') {
        raw.remove_prefix(5u);
    }
    const std::size_t dot = raw.find_last_of('.');
    if (dot != std::string_view::npos) {
        raw = raw.substr(0u, dot);
    }
    if (raw.size() > 5u &&
        raw[0] >= '0' && raw[0] <= '9' &&
        raw[1] >= '0' && raw[1] <= '9' &&
        raw[2] >= '0' && raw[2] <= '9' &&
        raw[3] >= '0' && raw[3] <= '9' &&
        raw[4] == '-') {
        raw.remove_prefix(5u);
    }
    return raw;
}

} // namespace detail

// Resolves a dinosaur/hunter species or Dinosaurs.sss object name to its
// corpus footprint STX stem (note stock spelling: iguanadon, styrachosaurus).
// Returns empty string_view if no matching stock footprint exists (e.g. flyer).
inline constexpr std::string_view resolveFootprintTextureStem(std::string_view speciesName) noexcept {
    speciesName = detail::stripAssetStemPrefixAndExt(speciesName);

    // Compare ASCII lowercased without allocating so this works cleanly in tight paths.
    auto eqLower = [](std::string_view a, std::string_view b) constexpr noexcept -> bool {
        if (a.size() != b.size()) {
            return false;
        }
        for (std::size_t i = 0; i < a.size(); ++i) {
            unsigned char c = static_cast<unsigned char>(a[i]);
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<unsigned char>(c + ('a' - 'A'));
            }
            if (static_cast<char>(c) != b[i]) {
                return false;
            }
        }
        return true;
    };

    if (eqLower(speciesName, "gastonia") || eqLower(speciesName, "footprint_gastonia")) {
        return "footprint_gastonia";
    }
    if (eqLower(speciesName, "hunter") || eqLower(speciesName, "player") ||
        eqLower(speciesName, "footprint_hunter")) {
        return "footprint_hunter";
    }
    if (eqLower(speciesName, "iguanodon") || eqLower(speciesName, "iguanadon") ||
        eqLower(speciesName, "footprint_iguanadon") ||
        eqLower(speciesName, "footprint_iguanodon")) {
        return "footprint_iguanadon";
    }
    if (eqLower(speciesName, "lambeosaurus") || eqLower(speciesName, "footprint_lambeosaurus")) {
        return "footprint_lambeosaurus";
    }
    if (eqLower(speciesName, "raptor") || eqLower(speciesName, "velociraptor") ||
        eqLower(speciesName, "footprint_raptor")) {
        return "footprint_raptor";
    }
    if (eqLower(speciesName, "styracosaurus") || eqLower(speciesName, "styrachosaurus") ||
        eqLower(speciesName, "footprint_styrachosaurus") ||
        eqLower(speciesName, "footprint_styracosaurus")) {
        return "footprint_styrachosaurus";
    }
    if (eqLower(speciesName, "trex") || eqLower(speciesName, "t_rex") ||
        eqLower(speciesName, "t-rex") || eqLower(speciesName, "tyrannosaurus") ||
        eqLower(speciesName, "footprint_trex") || eqLower(speciesName, "footprint_t_rex") ||
        eqLower(speciesName, "footprint_t-rex") || eqLower(speciesName, "footprint_tyrannosaurus")) {
        return "footprint_trex";
    }
    if (eqLower(speciesName, "triceratops") || eqLower(speciesName, "footprint_triceratops")) {
        return "footprint_triceratops";
    }
    if (eqLower(speciesName, "troodon") || eqLower(speciesName, "footprint_troodon")) {
        return "footprint_troodon";
    }
    if (eqLower(speciesName, "utahraptor") || eqLower(speciesName, "footprint_utahraptor")) {
        return "footprint_utahraptor";
    }
    return {};
}

enum class TransientFxKind : std::uint8_t {
    ImpactParticle = 0,
    ImpactDecal = 1,
    ImpactModel = 2,
    WaterSplash = 3,
    FootprintDecal = 4,
    WaterRipple = 5,
    MuzzleFlash = 6,
    RailTrail = 7,
    SpecialArc = 8,
    StasisField = 9,
    GroundShadow = 10,
    LensFlare = 11,
};

// ---------------------------------------------------------------------------
// Generic overlays (exe VAs) and special weapon arc/status/projectile FX
// ---------------------------------------------------------------------------

// Grounded in original binary strings:
//   0x005FE580: "2D Art\Overlays\Generic_Flare.stx"
//   0x005FE904: "2D Art\Overlays\Generic_Shadow.stx"
inline constexpr std::string_view kStockGenericFlareTextureStem = "Generic_Flare";
inline constexpr std::string_view kStockGenericShadowTextureStem = "Generic_Shadow";

enum class SpecialWeaponFxKind : std::uint8_t {
    None = 0,
    ShockArc = 1,
    ShrinkArc = 2,
    StasisEffect = 3,
    StasisEffectRing = 4,
    StasisProjectile = 5,
    SonicProjectile = 6,
    TrankDart = 7,
};

inline constexpr const char* specialWeaponFxKey(SpecialWeaponFxKind kind) noexcept {
    switch (kind) {
    case SpecialWeaponFxKind::None:
        return "";
    case SpecialWeaponFxKind::ShockArc:
        return "shock_arc";
    case SpecialWeaponFxKind::ShrinkArc:
        return "shrink_arc"; // 0x005F4314
    case SpecialWeaponFxKind::StasisEffect:
        return "stasis_effect"; // 0x005F2228
    case SpecialWeaponFxKind::StasisEffectRing:
        return "stasis_effect_ring";
    case SpecialWeaponFxKind::StasisProjectile:
        return "stasis_projectile"; // 0x005F39F0 / 0x005F3A44
    case SpecialWeaponFxKind::SonicProjectile:
        return "sonic_projectile"; // 0x005F3A14 / 0x005F3A68
    case SpecialWeaponFxKind::TrankDart:
        return "dart";
    }
    return "";
}

struct SpecialWeaponFxAsset {
    SpecialWeaponFxKind kind = SpecialWeaponFxKind::None;
    std::string_view modelStem;
    std::string_view textureStem;
    std::string_view secondaryTextureStem;
    bool noFog = true;
    bool isAdditiveBeam = false;
};

// Grounded in original binary VAs and corpus STX/SSM assets:
//   - shock_arc.SSM, 0274-shock_arc.stx
//   - shrink_arc.SSM, 0277-shrink_arc.stx (0x005F4314: "shrink_arc")
//   - stasis_effect.SSM, 0180-stasis_effect.stx, 0181-stasis_effect_ring.stx (0x005F2228: "stasis_effect")
//   - stasis_projectile.SSM, 0282-stasis_projectile.stx (0x005F39F0 / 0x005F3A44)
//   - sonic_projectile.SSM, 0280-sonic_projectile.stx (0x005F3A14 / 0x005F3A68, 0x005F442C: "SonicVisible")
//   - dart.SSM, 0251-dart.stx
inline constexpr std::array<SpecialWeaponFxAsset, 7> kStockSpecialWeaponFxAssets = {{
    {SpecialWeaponFxKind::ShockArc, "shock_arc", "shock_arc", {}, true, true},
    {SpecialWeaponFxKind::ShrinkArc, "shrink_arc", "shrink_arc", {}, true, true},
    {SpecialWeaponFxKind::StasisEffect, "stasis_effect", "stasis_effect", "stasis_effect_ring", true, true},
    {SpecialWeaponFxKind::StasisEffectRing, "stasis_effect", "stasis_effect_ring", {}, true, true},
    {SpecialWeaponFxKind::StasisProjectile, "stasis_projectile", "stasis_projectile", {}, true, true},
    {SpecialWeaponFxKind::SonicProjectile, "sonic_projectile", "sonic_projectile", {}, true, true},
    {SpecialWeaponFxKind::TrankDart, "dart", "dart", {}, false, false},
}};

inline const SpecialWeaponFxAsset* resolveSpecialWeaponFxAsset(
    std::string_view weaponOrProjectileName) noexcept {
    weaponOrProjectileName = detail::stripAssetStemPrefixAndExt(weaponOrProjectileName);
    auto eqLower = [](std::string_view a, std::string_view b) constexpr noexcept -> bool {
        if (a.size() != b.size()) {
            return false;
        }
        for (std::size_t i = 0; i < a.size(); ++i) {
            unsigned char c = static_cast<unsigned char>(a[i]);
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<unsigned char>(c + ('a' - 'A'));
            }
            if (static_cast<char>(c) != b[i]) {
                return false;
            }
        }
        return true;
    };

    if (eqLower(weaponOrProjectileName, "shock_arc") ||
        eqLower(weaponOrProjectileName, "shockarc") ||
        eqLower(weaponOrProjectileName, "shock") ||
        eqLower(weaponOrProjectileName, "shockrod") ||
        eqLower(weaponOrProjectileName, "shock_rod") ||
        eqLower(weaponOrProjectileName, "electro") ||
        eqLower(weaponOrProjectileName, "electroproj") ||
        eqLower(weaponOrProjectileName, "sdwshock") ||
        eqLower(weaponOrProjectileName, "sdwshockrod") ||
        eqLower(weaponOrProjectileName, "v_shock_rod")) {
        return &kStockSpecialWeaponFxAssets[0];
    }
    if (eqLower(weaponOrProjectileName, "shrink_arc") ||
        eqLower(weaponOrProjectileName, "shrinkarc") ||
        eqLower(weaponOrProjectileName, "shrink") ||
        eqLower(weaponOrProjectileName, "shrinkray") ||
        eqLower(weaponOrProjectileName, "shrink_ray") ||
        eqLower(weaponOrProjectileName, "shrinkproj") ||
        eqLower(weaponOrProjectileName, "sdwshrink") ||
        eqLower(weaponOrProjectileName, "v_shrink_ray")) {
        return &kStockSpecialWeaponFxAssets[1];
    }
    if (eqLower(weaponOrProjectileName, "stasis_effect") ||
        eqLower(weaponOrProjectileName, "stasiseffect") ||
        eqLower(weaponOrProjectileName, "stasismine") ||
        eqLower(weaponOrProjectileName, "stasis_mine") ||
        eqLower(weaponOrProjectileName, "sdestasismine") ||
        eqLower(weaponOrProjectileName, "usestasismine") ||
        eqLower(weaponOrProjectileName, "v_stasis_mine")) {
        return &kStockSpecialWeaponFxAssets[2];
    }
    if (eqLower(weaponOrProjectileName, "stasis_effect_ring") ||
        eqLower(weaponOrProjectileName, "stasiseffectring")) {
        return &kStockSpecialWeaponFxAssets[3];
    }
    if (eqLower(weaponOrProjectileName, "stasis_projectile") ||
        eqLower(weaponOrProjectileName, "stasisprojectile") ||
        eqLower(weaponOrProjectileName, "stasisproj") ||
        eqLower(weaponOrProjectileName, "stasis") ||
        eqLower(weaponOrProjectileName, "stasisgun") ||
        eqLower(weaponOrProjectileName, "stasis_gun") ||
        eqLower(weaponOrProjectileName, "sdwstasis") ||
        eqLower(weaponOrProjectileName, "v_stasis_gun")) {
        return &kStockSpecialWeaponFxAssets[4];
    }
    if (eqLower(weaponOrProjectileName, "sonic_projectile") ||
        eqLower(weaponOrProjectileName, "sonicprojectile") ||
        eqLower(weaponOrProjectileName, "sonicproj") ||
        eqLower(weaponOrProjectileName, "sonicvisible") ||
        eqLower(weaponOrProjectileName, "sonic") ||
        eqLower(weaponOrProjectileName, "sonicgun") ||
        eqLower(weaponOrProjectileName, "sonic_gun") ||
        eqLower(weaponOrProjectileName, "sdwsonic") ||
        eqLower(weaponOrProjectileName, "v_sonic_gun")) {
        return &kStockSpecialWeaponFxAssets[5];
    }
    if (eqLower(weaponOrProjectileName, "dart") ||
        eqLower(weaponOrProjectileName, "trankproj") ||
        eqLower(weaponOrProjectileName, "trankrifleproj") ||
        eqLower(weaponOrProjectileName, "tranq") ||
        eqLower(weaponOrProjectileName, "trank") ||
        eqLower(weaponOrProjectileName, "tranqpistol") ||
        eqLower(weaponOrProjectileName, "trankpistol") ||
        eqLower(weaponOrProjectileName, "tranq_pistol") ||
        eqLower(weaponOrProjectileName, "trank_pistol") ||
        eqLower(weaponOrProjectileName, "tranquilizerpistol") ||
        eqLower(weaponOrProjectileName, "tranquilizer_pistol") ||
        eqLower(weaponOrProjectileName, "tranquilizer pistol") ||
        eqLower(weaponOrProjectileName, "tranqrifle") ||
        eqLower(weaponOrProjectileName, "trankrifle") ||
        eqLower(weaponOrProjectileName, "tranq_rifle") ||
        eqLower(weaponOrProjectileName, "trank_rifle") ||
        eqLower(weaponOrProjectileName, "tranquilizerrifle") ||
        eqLower(weaponOrProjectileName, "tranquilizer_rifle") ||
        eqLower(weaponOrProjectileName, "v_tranquilizer_pistol") ||
        eqLower(weaponOrProjectileName, "v_tranquilizer_rifle") ||
        eqLower(weaponOrProjectileName, "sdwtranq") ||
        eqLower(weaponOrProjectileName, "sdwtranqr") ||
        eqLower(weaponOrProjectileName, "tranquilizer")) {
        return &kStockSpecialWeaponFxAssets[6];
    }
    return nullptr;
}

// PLACEHOLDER: pending original binary parity
inline constexpr float kPlaceholderSpecialArcLifeSec = 0.20f;
// PLACEHOLDER: pending original binary parity
inline constexpr float kPlaceholderStasisFieldLifeSec = 4.0f;

// ---------------------------------------------------------------------------
// Weapon muzzle flashes & animated railgun trail sequence (corpus STX/SSM)
// ---------------------------------------------------------------------------

// Grounded in corpus STX assets:
//   0252-flash_railgun.stx
//   0253-flash_rifle.stx
//   0254-flash_shock.stx
//   0255-flash_shotgun.stx
//   0256-flash_shrink.stx
//   0257-flash_sonic.stx
//   0258-flash_stasis.stx
//   0259-flash_tranquilizer.stx
inline constexpr std::array<std::string_view, 8> kStockMuzzleFlashTextureStems = {
    "flash_railgun",
    "flash_rifle",
    "flash_shock",
    "flash_shotgun",
    "flash_shrink",
    "flash_sonic",
    "flash_stasis",
    "flash_tranquilizer",
};

// Grounded in original binary SRailTrail::vtable[24] (0x00464520):
//   - elapsed_ms = timeGetTime() - spawn_ms
//   - frame = elapsed_ms / 0x64 (100 ms per frame at 0x0046456D)
//   - if (frame >= 0x0b) remove actor (11 frames total at 0x00464585 -> 1.10s)
//   - swaps texture on "rail_trail" (0x005F3FE8) to rail_trail0000..0010
// Verified corpus STX/SSM assets:
//   0260-rail_trail.stx, 0261-rail_trail0000.stx .. 0271-rail_trail0010.stx
//   rail_trail.SSM
inline constexpr std::string_view kStockRailTrailBaseTextureStem = "rail_trail";
inline constexpr std::string_view kStockRailTrailModelStem = "rail_trail";
inline constexpr std::size_t kStockRailTrailFrameCount = 11u;
inline constexpr std::uint32_t kStockRailTrailFrameMs = 100u; // 0x64 at 0x0046456D
inline constexpr float kStockRailTrailFrameDurationSec = 0.10f; // 100 ms / 1000.0
inline constexpr float kStockRailTrailLifeSec =
    static_cast<float>(kStockRailTrailFrameCount) * kStockRailTrailFrameDurationSec; // 1.10s

inline constexpr std::array<std::string_view, kStockRailTrailFrameCount>
    kStockRailTrailFrameTextureStems = {
        "rail_trail0000",
        "rail_trail0001",
        "rail_trail0002",
        "rail_trail0003",
        "rail_trail0004",
        "rail_trail0005",
        "rail_trail0006",
        "rail_trail0007",
        "rail_trail0008",
        "rail_trail0009",
        "rail_trail0010",
    };

// PLACEHOLDER: pending original binary parity
inline constexpr float kPlaceholderMuzzleFlashLifeSec = 0.08f;

// Resolves a weapon, viewmodel, or Projectiles.sss projectile name to its stock
// muzzle flash STX stem. Returns empty string_view for weapons without a stock
// flash texture (e.g. foam gun / equipment).
inline constexpr std::string_view resolveMuzzleFlashTextureStem(
    std::string_view weaponOrProjectileName) noexcept {
    weaponOrProjectileName = detail::stripAssetStemPrefixAndExt(weaponOrProjectileName);
    auto eqLower = [](std::string_view a, std::string_view b) constexpr noexcept -> bool {
        if (a.size() != b.size()) {
            return false;
        }
        for (std::size_t i = 0; i < a.size(); ++i) {
            unsigned char c = static_cast<unsigned char>(a[i]);
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<unsigned char>(c + ('a' - 'A'));
            }
            if (static_cast<char>(c) != b[i]) {
                return false;
            }
        }
        return true;
    };

    if (eqLower(weaponOrProjectileName, "railgun") ||
        eqLower(weaponOrProjectileName, "rail") ||
        eqLower(weaponOrProjectileName, "railproj") ||
        eqLower(weaponOrProjectileName, "railtrail") ||
        eqLower(weaponOrProjectileName, "rail_trail") ||
        eqLower(weaponOrProjectileName, "v_railgun") ||
        eqLower(weaponOrProjectileName, "sdwrail") ||
        eqLower(weaponOrProjectileName, "flash_railgun")) {
        return "flash_railgun";
    }
    if (eqLower(weaponOrProjectileName, "rifle") ||
        eqLower(weaponOrProjectileName, "rifleproj") ||
        eqLower(weaponOrProjectileName, "v_rifle") ||
        eqLower(weaponOrProjectileName, "sdwrifle") ||
        eqLower(weaponOrProjectileName, "flash_rifle")) {
        return "flash_rifle";
    }
    if (eqLower(weaponOrProjectileName, "shock") ||
        eqLower(weaponOrProjectileName, "shockarc") ||
        eqLower(weaponOrProjectileName, "shock_arc") ||
        eqLower(weaponOrProjectileName, "shockrod") ||
        eqLower(weaponOrProjectileName, "shock_rod") ||
        eqLower(weaponOrProjectileName, "electro") ||
        eqLower(weaponOrProjectileName, "electroproj") ||
        eqLower(weaponOrProjectileName, "sdwshock") ||
        eqLower(weaponOrProjectileName, "sdwshockrod") ||
        eqLower(weaponOrProjectileName, "v_shock_rod") ||
        eqLower(weaponOrProjectileName, "flash_shock")) {
        return "flash_shock";
    }
    if (eqLower(weaponOrProjectileName, "shotgun") ||
        eqLower(weaponOrProjectileName, "shotgunproj") ||
        eqLower(weaponOrProjectileName, "v_shotgun") ||
        eqLower(weaponOrProjectileName, "sdwshotgun") ||
        eqLower(weaponOrProjectileName, "flash_shotgun")) {
        return "flash_shotgun";
    }
    if (eqLower(weaponOrProjectileName, "shrink") ||
        eqLower(weaponOrProjectileName, "shrinkarc") ||
        eqLower(weaponOrProjectileName, "shrink_arc") ||
        eqLower(weaponOrProjectileName, "shrinkray") ||
        eqLower(weaponOrProjectileName, "shrink_ray") ||
        eqLower(weaponOrProjectileName, "shrinkproj") ||
        eqLower(weaponOrProjectileName, "v_shrink_ray") ||
        eqLower(weaponOrProjectileName, "sdwshrink") ||
        eqLower(weaponOrProjectileName, "flash_shrink")) {
        return "flash_shrink";
    }
    if (eqLower(weaponOrProjectileName, "sonic") ||
        eqLower(weaponOrProjectileName, "sonicgun") ||
        eqLower(weaponOrProjectileName, "sonic_gun") ||
        eqLower(weaponOrProjectileName, "sonicproj") ||
        eqLower(weaponOrProjectileName, "sonicprojectile") ||
        eqLower(weaponOrProjectileName, "sonic_projectile") ||
        eqLower(weaponOrProjectileName, "sonicvisible") ||
        eqLower(weaponOrProjectileName, "v_sonic_gun") ||
        eqLower(weaponOrProjectileName, "sdwsonic") ||
        eqLower(weaponOrProjectileName, "flash_sonic")) {
        return "flash_sonic";
    }
    if (eqLower(weaponOrProjectileName, "stasis") ||
        eqLower(weaponOrProjectileName, "stasisgun") ||
        eqLower(weaponOrProjectileName, "stasis_gun") ||
        eqLower(weaponOrProjectileName, "stasisproj") ||
        eqLower(weaponOrProjectileName, "stasisprojectile") ||
        eqLower(weaponOrProjectileName, "stasis_projectile") ||
        eqLower(weaponOrProjectileName, "v_stasis_gun") ||
        eqLower(weaponOrProjectileName, "sdwstasis") ||
        eqLower(weaponOrProjectileName, "flash_stasis")) {
        return "flash_stasis";
    }
    if (eqLower(weaponOrProjectileName, "tranq") ||
        eqLower(weaponOrProjectileName, "trank") ||
        eqLower(weaponOrProjectileName, "tranquilizer") ||
        eqLower(weaponOrProjectileName, "tranqpistol") ||
        eqLower(weaponOrProjectileName, "trankpistol") ||
        eqLower(weaponOrProjectileName, "tranq_pistol") ||
        eqLower(weaponOrProjectileName, "trank_pistol") ||
        eqLower(weaponOrProjectileName, "tranquilizerpistol") ||
        eqLower(weaponOrProjectileName, "tranquilizer_pistol") ||
        eqLower(weaponOrProjectileName, "tranquilizer pistol") ||
        eqLower(weaponOrProjectileName, "tranqrifle") ||
        eqLower(weaponOrProjectileName, "trankrifle") ||
        eqLower(weaponOrProjectileName, "tranq_rifle") ||
        eqLower(weaponOrProjectileName, "trank_rifle") ||
        eqLower(weaponOrProjectileName, "tranquilizerrifle") ||
        eqLower(weaponOrProjectileName, "tranquilizer_rifle") ||
        eqLower(weaponOrProjectileName, "trankproj") ||
        eqLower(weaponOrProjectileName, "trankrifleproj") ||
        eqLower(weaponOrProjectileName, "v_tranquilizer_pistol") ||
        eqLower(weaponOrProjectileName, "v_tranquilizer_rifle") ||
        eqLower(weaponOrProjectileName, "sdwtranq") ||
        eqLower(weaponOrProjectileName, "sdwtranqr") ||
        eqLower(weaponOrProjectileName, "flash_tranquilizer")) {
        return "flash_tranquilizer";
    }
    return {};
}

// Returns the corpus STX stem for a railgun trail animation frame clamped to [0..10].
inline constexpr std::string_view railTrailFrameTextureStem(std::size_t frameIndex) noexcept {
    if (frameIndex >= kStockRailTrailFrameCount) {
        return kStockRailTrailFrameTextureStems[kStockRailTrailFrameCount - 1u];
    }
    return kStockRailTrailFrameTextureStems[frameIndex];
}

// Exact original binary SRailTrail::vtable[24] (0x00464520) frame stepping:
// integer division by 100 ms (0x64 at 0x0046456D), removing actor when >= 11 (0x0b at 0x00464585).
inline constexpr std::optional<std::size_t> evaluateRailTrailFrameMs(
    std::uint32_t elapsedMs) noexcept {
    const std::uint32_t frame = elapsedMs / kStockRailTrailFrameMs;
    if (frame >= kStockRailTrailFrameCount) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(frame);
}

// Maps elapsed railgun trail time into a discrete animation frame [0..10],
// matching the uniform 11-bucket stepping of SRailTrail::vtable[24] (0x00464520).
inline std::size_t evaluateRailTrailFrame(float elapsedSec,
                                          float durationSec = kStockRailTrailLifeSec) noexcept {
    if (!std::isfinite(durationSec) || !std::isfinite(elapsedSec) ||
        durationSec <= 0.0f || elapsedSec <= 0.0f) {
        return 0u;
    }
    const double ratio = static_cast<double>(elapsedSec) / static_cast<double>(durationSec);
    if (!std::isfinite(ratio)) {
        return kStockRailTrailFrameCount - 1u;
    }
    const double t = std::clamp(ratio, 0.0, 1.0);
    const std::size_t idx = static_cast<std::size_t>(
        std::floor(t * static_cast<double>(kStockRailTrailFrameCount) + 1e-4));
    return std::min(idx, kStockRailTrailFrameCount - 1u);
}

struct TransientVisualFx {
    TransientFxKind kind = TransientFxKind::ImpactParticle;
    ImpactSurfaceKind surface = ImpactSurfaceKind::Generic;
    std::string assetStem;
    std::array<float, 3> position{0.0f, 0.0f, 0.0f};
    float yawRad = 0.0f;
    float scale = 1.0f;
    float remainingLifeSec = 0.0f;
    float initialLifeSec = 0.0f;
    float cameraDistance = 0.0f; // <= 0 means compute from camera position at submit time

    bool isAlive() const noexcept {
        return std::isfinite(remainingLifeSec) && remainingLifeSec > 0.0f;
    }

    float elapsedSec() const noexcept {
        if (!std::isfinite(initialLifeSec) || !std::isfinite(remainingLifeSec)) {
            return 0.0f;
        }
        const double diff =
            static_cast<double>(initialLifeSec) - static_cast<double>(remainingLifeSec);
        if (!std::isfinite(diff) || diff <= 0.0) {
            return 0.0f;
        }
        return static_cast<float>(
            std::min(diff, static_cast<double>(std::numeric_limits<float>::max())));
    }

    float progress01() const noexcept {
        if (!std::isfinite(initialLifeSec) || !std::isfinite(remainingLifeSec)) {
            return 1.0f;
        }
        if (initialLifeSec <= 0.0f) {
            return remainingLifeSec > 0.0f ? 0.0f : 1.0f;
        }
        if (remainingLifeSec <= 0.0f) {
            return 1.0f;
        }
        if (remainingLifeSec >= initialLifeSec) {
            return 0.0f;
        }
        const double ratio =
            static_cast<double>(remainingLifeSec) / static_cast<double>(initialLifeSec);
        if (!std::isfinite(ratio)) {
            return 0.0f;
        }
        return static_cast<float>(std::clamp(1.0 - ratio, 0.0, 1.0));
    }

    // PLACEHOLDER: pending original binary parity (linear fade-out over remaining life)
    float opacity() const noexcept {
        if (!std::isfinite(initialLifeSec) || !std::isfinite(remainingLifeSec)) {
            return 0.0f;
        }
        if (initialLifeSec <= 0.0f) {
            return remainingLifeSec > 0.0f ? 1.0f : 0.0f;
        }
        if (remainingLifeSec <= 0.0f) {
            return 0.0f;
        }
        if (remainingLifeSec >= initialLifeSec) {
            return 1.0f;
        }
        const double ratio =
            static_cast<double>(remainingLifeSec) / static_cast<double>(initialLifeSec);
        if (!std::isfinite(ratio)) {
            return 1.0f;
        }
        return static_cast<float>(std::clamp(ratio, 0.0, 1.0));
    }
};

// Converts a StepFrame DinoTriggeredEvent into a FootprintDecal (dry land) or
// WaterRipple (submerged/water step). Returns nullopt for non-StepFrame events
// or land species without a matching footprint texture stem.
inline std::optional<TransientVisualFx> buildFootprintDecalFromStepEvent(
    const DinoTriggeredEvent& ev,
    std::string_view speciesName,
    const std::array<float, 3>& position,
    float actorYawRad,
    bool inWater,
    float orientationOffsetDeg = 0.0f,
    float baseScale = 1.0f,
    float lifeSpanSec = -1.0f) {
    if (ev.kind != DinoTriggeredEvent::Kind::StepFrame) {
        return std::nullopt;
    }

    constexpr double kDegToRad = 0.01745329251994329577;
    constexpr double kTwoPi = 6.28318530717958647692;
    const double eventScale =
        (std::isfinite(ev.scalePct) && ev.scalePct > 0.0f)
            ? (static_cast<double>(ev.scalePct) * 0.01)
            : 1.0;
    const double safeBaseScale =
        (std::isfinite(baseScale) && baseScale > 0.0f) ? static_cast<double>(baseScale) : 1.0;
    const double safeYaw = std::isfinite(actorYawRad) ? static_cast<double>(actorYawRad) : 0.0;
    const double safeOffsetDeg =
        std::isfinite(orientationOffsetDeg) ? static_cast<double>(orientationOffsetDeg) : 0.0;

    TransientVisualFx fx{};
    fx.position = {
        std::isfinite(position[0]) ? position[0] : 0.0f,
        std::isfinite(position[1]) ? position[1] : 0.0f,
        std::isfinite(position[2]) ? position[2] : 0.0f,
    };
    const double rawYawSum = safeYaw + safeOffsetDeg * kDegToRad;
    if (!std::isfinite(rawYawSum) || !std::isfinite(static_cast<float>(rawYawSum))) {
        fx.yawRad = 0.0f;
    } else {
        const double wrappedYaw = std::remainder(rawYawSum, kTwoPi);
        fx.yawRad = std::isfinite(wrappedYaw) ? static_cast<float>(wrappedYaw) : 0.0f;
    }
    const double combinedScale = safeBaseScale * eventScale;
    fx.scale = std::isfinite(combinedScale)
                   ? static_cast<float>(std::clamp(
                         combinedScale,
                         0.01,
                         static_cast<double>(std::numeric_limits<float>::max())))
                   : std::numeric_limits<float>::max();

    if (inWater) {
        fx.kind = TransientFxKind::WaterRipple;
        fx.assetStem = std::string(kStockWaterRippleTextureStem);
        const float life =
            (std::isfinite(lifeSpanSec) && lifeSpanSec > 0.0f) ? lifeSpanSec
                                                               : kPlaceholderWaterRippleLifeSec;
        fx.remainingLifeSec = life;
        fx.initialLifeSec = life;
        return fx;
    }

    const std::string_view stem = resolveFootprintTextureStem(speciesName);
    if (stem.empty()) {
        return std::nullopt;
    }
    fx.kind = TransientFxKind::FootprintDecal;
    fx.assetStem = std::string(stem);
    const float life =
        (std::isfinite(lifeSpanSec) && lifeSpanSec > 0.0f) ? lifeSpanSec
                                                           : kPlaceholderFootprintLifeSec;
    fx.remainingLifeSec = life;
    fx.initialLifeSec = life;
    return fx;
}

// Deterministic bounded queue of active transient FX (impacts, decals, splashes,
// footprints, water ripples). Oldest entries are evicted FIFO when maxActive is reached.
class TransientFxQueue {
public:
    explicit TransientFxQueue(std::size_t maxActive = 128u)
        : maxActive_(maxActive == 0u ? 1u : maxActive) {}

    std::size_t maxActive() const noexcept { return maxActive_; }
    std::size_t size() const noexcept { return active_.size(); }
    bool empty() const noexcept { return active_.empty(); }
    const std::vector<TransientVisualFx>& active() const noexcept { return active_; }

    void clear() noexcept { active_.clear(); }

    void push(TransientVisualFx fx) {
        if (!std::isfinite(fx.remainingLifeSec) || fx.remainingLifeSec <= 0.0f) {
            return;
        }
        if (!std::isfinite(fx.initialLifeSec) || fx.initialLifeSec <= 0.0f) {
            fx.initialLifeSec = fx.remainingLifeSec;
        }
        for (float& coord : fx.position) {
            if (!std::isfinite(coord)) {
                coord = 0.0f;
            }
        }
        if (!std::isfinite(fx.yawRad)) {
            fx.yawRad = 0.0f;
        }
        if (!std::isfinite(fx.scale) || fx.scale <= 0.0f) {
            fx.scale = 1.0f;
        }
        if (!std::isfinite(fx.cameraDistance) || fx.cameraDistance < 0.0f) {
            fx.cameraDistance = 0.0f;
        }
        if (active_.size() >= maxActive_) {
            active_.erase(active_.begin());
        }
        active_.push_back(std::move(fx));
    }

    // Spawns particle/splash, decal (if non-empty and not water), and optional
    // impact model from a resolved ImpactFxSpawnDesc. Returns number spawned.
    std::size_t spawnImpact(const ImpactFxSpawnDesc& desc,
                            const std::array<float, 3>& position,
                            float yawRad = 0.0f,
                            float cameraDistance = 0.0f) {
        const float safeYaw = std::isfinite(yawRad) ? yawRad : 0.0f;
        const float safeDist =
            (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 0.0f;
        std::size_t spawned = 0u;
        if (!desc.particleTexture.empty()) {
            TransientVisualFx p{};
            p.kind = desc.hasWaterSplash ? TransientFxKind::WaterSplash
                                         : TransientFxKind::ImpactParticle;
            p.surface = desc.surface;
            p.assetStem = desc.particleTexture;
            p.position = position;
            p.yawRad = safeYaw;
            p.scale = (std::isfinite(desc.trailParticleScale) && desc.trailParticleScale > 0.0f)
                          ? desc.trailParticleScale
                          : 1.0f;
            p.remainingLifeSec = desc.hasWaterSplash ? kPlaceholderWaterSplashLifeSec
                                                     : kPlaceholderImpactParticleLifeSec;
            p.initialLifeSec = p.remainingLifeSec;
            p.cameraDistance = safeDist;
            push(std::move(p));
            ++spawned;
        }
        if (!desc.hasWaterSplash && !desc.decalClassId.empty() &&
            std::isfinite(desc.decalLifeSpanSec) && desc.decalLifeSpanSec > 0.0f) {
            TransientVisualFx d{};
            d.kind = TransientFxKind::ImpactDecal;
            d.surface = desc.surface;
            d.assetStem = desc.decalClassId;
            d.position = position;
            d.yawRad = safeYaw;
            d.scale = (std::isfinite(desc.decalScale) && desc.decalScale > 0.0f)
                          ? desc.decalScale
                          : 1.0f;
            d.remainingLifeSec = desc.decalLifeSpanSec;
            d.initialLifeSec = d.remainingLifeSec;
            d.cameraDistance = safeDist;
            push(std::move(d));
            ++spawned;
        }
        if (!desc.impactModel.empty()) {
            TransientVisualFx m{};
            m.kind = TransientFxKind::ImpactModel;
            m.surface = desc.surface;
            m.assetStem = desc.impactModel;
            m.position = position;
            m.yawRad = safeYaw;
            m.scale = 1.0f;
            m.remainingLifeSec = kPlaceholderImpactModelLifeSec;
            m.initialLifeSec = m.remainingLifeSec;
            m.cameraDistance = safeDist;
            push(std::move(m));
            ++spawned;
        }
        return spawned;
    }

    bool spawnFootprint(const DinoTriggeredEvent& ev,
                        std::string_view speciesName,
                        const std::array<float, 3>& position,
                        float actorYawRad,
                        bool inWater,
                        float orientationOffsetDeg = 0.0f,
                        float baseScale = 1.0f,
                        float lifeSpanSec = -1.0f) {
        auto fx = buildFootprintDecalFromStepEvent(ev, speciesName, position, actorYawRad,
                                                   inWater, orientationOffsetDeg, baseScale,
                                                   lifeSpanSec);
        if (!fx.has_value()) {
            return false;
        }
        push(std::move(*fx));
        return true;
    }

    bool spawnMuzzleFlash(std::string_view weaponOrProjectileName,
                          const std::array<float, 3>& position,
                          float yawRad = 0.0f,
                          float scale = 1.0f,
                          float lifeSpanSec = -1.0f,
                          float cameraDistance = 0.0f) {
        const std::string_view stem = resolveMuzzleFlashTextureStem(weaponOrProjectileName);
        if (stem.empty()) {
            return false;
        }
        TransientVisualFx fx{};
        fx.kind = TransientFxKind::MuzzleFlash;
        fx.assetStem = std::string(stem);
        fx.position = position;
        fx.yawRad = std::isfinite(yawRad) ? yawRad : 0.0f;
        fx.scale = (std::isfinite(scale) && scale > 0.01f) ? scale : 0.01f;
        const float life =
            (std::isfinite(lifeSpanSec) && lifeSpanSec > 0.0f) ? lifeSpanSec
                                                               : kPlaceholderMuzzleFlashLifeSec;
        fx.remainingLifeSec = life;
        fx.initialLifeSec = life;
        fx.cameraDistance =
            (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 0.0f;
        push(std::move(fx));
        return true;
    }

    void spawnRailTrail(const std::array<float, 3>& position,
                        float yawRad = 0.0f,
                        float scale = 1.0f,
                        float lifeSpanSec = -1.0f,
                        float cameraDistance = 0.0f) {
        TransientVisualFx fx{};
        fx.kind = TransientFxKind::RailTrail;
        fx.assetStem = std::string(kStockRailTrailBaseTextureStem);
        fx.position = position;
        fx.yawRad = std::isfinite(yawRad) ? yawRad : 0.0f;
        fx.scale = (std::isfinite(scale) && scale > 0.01f) ? scale : 0.01f;
        const float life =
            (std::isfinite(lifeSpanSec) && lifeSpanSec > 0.0f) ? lifeSpanSec
                                                               : kStockRailTrailLifeSec;
        fx.remainingLifeSec = life;
        fx.initialLifeSec = life;
        fx.cameraDistance =
            (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 0.0f;
        push(std::move(fx));
    }

    bool spawnSpecialArc(std::string_view weaponOrProjectileName,
                         const std::array<float, 3>& position,
                         float yawRad = 0.0f,
                         float scale = 1.0f,
                         float lifeSpanSec = -1.0f,
                         float cameraDistance = 0.0f) {
        const SpecialWeaponFxAsset* asset = resolveSpecialWeaponFxAsset(weaponOrProjectileName);
        if (!asset || asset->textureStem.empty()) {
            return false;
        }
        TransientVisualFx fx{};
        fx.kind = TransientFxKind::SpecialArc;
        fx.assetStem = std::string(asset->textureStem);
        fx.position = position;
        fx.yawRad = std::isfinite(yawRad) ? yawRad : 0.0f;
        fx.scale = (std::isfinite(scale) && scale > 0.01f) ? scale : 0.01f;
        const float life =
            (std::isfinite(lifeSpanSec) && lifeSpanSec > 0.0f) ? lifeSpanSec
                                                               : kPlaceholderSpecialArcLifeSec;
        fx.remainingLifeSec = life;
        fx.initialLifeSec = life;
        fx.cameraDistance =
            (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 0.0f;
        push(std::move(fx));
        return true;
    }

    void spawnStasisField(const std::array<float, 3>& position,
                          float yawRad = 0.0f,
                          float scale = 1.0f,
                          float lifeSpanSec = -1.0f,
                          float cameraDistance = 0.0f) {
        TransientVisualFx fx{};
        fx.kind = TransientFxKind::StasisField;
        fx.assetStem = "stasis_effect";
        fx.position = position;
        fx.yawRad = std::isfinite(yawRad) ? yawRad : 0.0f;
        fx.scale = (std::isfinite(scale) && scale > 0.01f) ? scale : 0.01f;
        const float life =
            (std::isfinite(lifeSpanSec) && lifeSpanSec > 0.0f) ? lifeSpanSec
                                                               : kPlaceholderStasisFieldLifeSec;
        fx.remainingLifeSec = life;
        fx.initialLifeSec = life;
        fx.cameraDistance =
            (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 0.0f;
        push(std::move(fx));
    }

    void spawnGroundShadow(const std::array<float, 3>& position,
                           float scale = 1.0f,
                           float lifeSpanSec = 0.05f,
                           float cameraDistance = 0.0f) {
        TransientVisualFx fx{};
        fx.kind = TransientFxKind::GroundShadow;
        fx.assetStem = std::string(kStockGenericShadowTextureStem);
        fx.position = position;
        fx.scale = (std::isfinite(scale) && scale > 0.01f) ? scale : 0.01f;
        const float life =
            (std::isfinite(lifeSpanSec) && lifeSpanSec > 0.001f) ? lifeSpanSec : 0.001f;
        fx.remainingLifeSec = life;
        fx.initialLifeSec = life;
        fx.cameraDistance =
            (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 0.0f;
        push(std::move(fx));
    }

    void spawnLensFlare(const std::array<float, 3>& position,
                        float scale = 1.0f,
                        float lifeSpanSec = 0.05f,
                        float cameraDistance = 0.0f) {
        TransientVisualFx fx{};
        fx.kind = TransientFxKind::LensFlare;
        fx.assetStem = std::string(kStockGenericFlareTextureStem);
        fx.position = position;
        fx.scale = (std::isfinite(scale) && scale > 0.01f) ? scale : 0.01f;
        const float life =
            (std::isfinite(lifeSpanSec) && lifeSpanSec > 0.001f) ? lifeSpanSec : 0.001f;
        fx.remainingLifeSec = life;
        fx.initialLifeSec = life;
        fx.cameraDistance =
            (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 0.0f;
        push(std::move(fx));
    }

    // Advances all active FX lifetimes deterministically and compacts expired
    // entries while preserving relative FIFO order. Returns number expired.
    std::size_t step(float dtSec) {
        if (!std::isfinite(dtSec) || dtSec <= 0.0f) {
            return 0u;
        }
        std::size_t expired = 0u;
        std::size_t writeIdx = 0u;
        for (std::size_t i = 0; i < active_.size(); ++i) {
            if (std::isfinite(active_[i].remainingLifeSec)) {
                const double nextLife =
                    static_cast<double>(active_[i].remainingLifeSec) - static_cast<double>(dtSec);
                active_[i].remainingLifeSec =
                    (std::isfinite(nextLife) && nextLife > 0.0) ? static_cast<float>(nextLife) : 0.0f;
            } else {
                active_[i].remainingLifeSec = 0.0f;
            }
            if (active_[i].remainingLifeSec > 0.0f) {
                if (writeIdx != i) {
                    active_[writeIdx] = std::move(active_[i]);
                }
                ++writeIdx;
            } else {
                ++expired;
            }
        }
        active_.resize(writeIdx);
        return expired;
    }

private:
    std::size_t maxActive_ = 128u;
    std::vector<TransientVisualFx> active_;
};

} // namespace pp::visuals
