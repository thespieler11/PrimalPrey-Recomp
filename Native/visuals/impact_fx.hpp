#pragma once

#include "visuals/weather_sky.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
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
                        spec.lifeSpanSec = static_cast<float>(
                            detail::valueToDouble(field.value, spec.lifeSpanSec));
                    } else if (key == "groundspan") {
                        spec.groundSpanSec = static_cast<float>(
                            detail::valueToDouble(field.value, spec.groundSpanSec));
                    } else if (key == "actorspan") {
                        spec.actorSpanSec = static_cast<float>(
                            detail::valueToDouble(field.value, spec.actorSpanSec));
                    } else if (key == "growps") {
                        spec.growPerSec = static_cast<float>(
                            detail::valueToDouble(field.value, spec.growPerSec));
                    } else if (key == "groundhitclassid") {
                        spec.groundHitClassId = val;
                    } else if (key == "actorhitclassid") {
                        spec.actorHitClassId = val;
                    } else if (key == "statichitclassid") {
                        spec.staticHitClassId = val;
                    } else if (key == "groundholescale") {
                        spec.groundHoleScale = static_cast<float>(
                            detail::valueToDouble(field.value, spec.groundHoleScale));
                    } else if (key == "actorholescale") {
                        spec.actorHoleScale = static_cast<float>(
                            detail::valueToDouble(field.value, spec.actorHoleScale));
                    } else if (key == "staticholescale") {
                        spec.staticHoleScale = static_cast<float>(
                            detail::valueToDouble(field.value, spec.staticHoleScale));
                    } else if (key == "particletexture") {
                        spec.particleTexture = val;
                    } else if (key == "particlespeed") {
                        spec.particleSpeed = static_cast<float>(
                            detail::valueToDouble(field.value, spec.particleSpeed));
                    } else if (key == "particlelifespan") {
                        spec.particleLifeSpanSec = static_cast<float>(
                            detail::valueToDouble(field.value, spec.particleLifeSpanSec));
                    } else if (key == "particlegravity") {
                        spec.particleGravity = static_cast<float>(
                            detail::valueToDouble(field.value, spec.particleGravity));
                    } else if (key == "particlescale") {
                        spec.particleScale = static_cast<float>(
                            detail::valueToDouble(field.value, spec.particleScale));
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

} // namespace pp::visuals
