#include "live_visuals_pipeline.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace pp::visuals {

namespace {

inline float clamp01(float v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    return std::max(0.0f, std::min(1.0f, v));
}

inline float sanitizeDt(float dtSec) noexcept {
    if (!std::isfinite(dtSec) || dtSec <= 0.0f) return 0.0f;
    return std::min(dtSec, 0.25f);
}

inline float vec3Dist(const std::array<float, 3>& a,
                      const std::array<float, 3>& b) noexcept {
    const double dx = static_cast<double>(a[0]) - static_cast<double>(b[0]);
    const double dy = static_cast<double>(a[1]) - static_cast<double>(b[1]);
    const double dz = static_cast<double>(a[2]) - static_cast<double>(b[2]);
    return static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz));
}

inline float vec3Speed(const Point& v) noexcept {
    const double dx = static_cast<double>(v.x);
    const double dy = static_cast<double>(v.y);
    const double dz = static_cast<double>(v.z);
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz)) {
        return 0.0f;
    }
    return static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz));
}

inline std::string stripSeparatorsLower(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (char ch : input) {
        if (ch == '_' || ch == '-' || ch == ' ' || ch == '.') {
            continue;
        }
        out.push_back(static_cast<char>(
            (ch >= 'A' && ch <= 'Z') ? (ch - 'A' + 'a') : ch));
    }
    return out;
}

inline std::string normalizeWeaponFxKey(std::string_view weaponKey) {
    if (weaponKey.size() >= 5u &&
        (weaponKey[0] == 'f' || weaponKey[0] == 'F') &&
        (weaponKey[1] == 'i' || weaponKey[1] == 'I') &&
        (weaponKey[2] == 'l' || weaponKey[2] == 'L') &&
        (weaponKey[3] == 'e' || weaponKey[3] == 'E') &&
        weaponKey[4] == ';') {
        weaponKey.remove_prefix(5u);
    }
    std::string low = detail::normalizeTextureStem(weaponKey);
    const std::size_t dot = low.find_last_of('.');
    if (dot != std::string::npos) {
        const std::string_view ext(low.data() + dot, low.size() - dot);
        if (ext == ".ssm" || ext == ".stx" || ext == ".png" || ext == ".tga" ||
            ext == ".bmp" || ext == ".jpg" || ext == ".jpeg") {
            low.resize(dot);
        }
    }
    return low;
}

inline std::string resolveWeaponFireFxKey(std::string_view weaponKey) {
    if (weaponKey.empty()) {
        return {};
    }
    std::string low = normalizeWeaponFxKey(weaponKey);
    if (low.rfind("v_", 0) == 0) {
        low.erase(0, 2u);
    }
    const std::string key = stripSeparatorsLower(low);
    if (key == "railgun" || key == "rail" || key == "sdwrail" ||
        key == "railproj" || key == "railtrail") {
        return "railgun";
    }
    if (key == "rifle" || key == "sdwrifle" || key == "rifleproj") {
        return "rifle";
    }
    if (key == "shotgun" || key == "sdwshotgun" || key == "shotgunproj") {
        return "shotgun";
    }
    if (key == "shockrod" || key == "shock" || key == "electro" ||
        key == "sdwshock" || key == "sdwshockrod" ||
        key == "electroproj" || key == "shockarc") {
        return "shockrod";
    }
    if (key == "shrinkray" || key == "shrink" || key == "sdwshrink" ||
        key == "shrinkproj" || key == "shrinkarc") {
        return "shrinkray";
    }
    if (key == "sonicgun" || key == "sonic" || key == "sdwsonic" ||
        key == "sonicproj" || key == "sonicprojectile" ||
        key == "sonicvisible") {
        return "sonicgun";
    }
    if (key == "stasisgun" || key == "stasis" || key == "sdwstasis" ||
        key == "stasisproj" || key == "stasisprojectile") {
        return "stasisgun";
    }
    if (key == "tranquilizerrifle" || key == "tranqrifle" ||
        key == "trankrifle" || key == "sdwtranqr" || key == "trankrifleproj") {
        return "tranqrifle";
    }
    if (key == "tranquilizerpistol" || key == "tranqpistol" ||
        key == "trankpistol" || key == "tranq" || key == "trank" ||
        key == "tranquilizer" || key == "sdwtranq" || key == "trankproj") {
        return "tranqpistol";
    }
    if (key == "foamgun" || key == "foam" || key == "sdwfoam" ||
        key == "foamproj") {
        return "foamgun";
    }
    return normalizeWeaponFxKey(weaponKey);
}

inline std::string_view resolveWeaponProjectileKey(
    std::string_view weaponKey,
    bool isSleepPayload,
    std::string_view defaultDamageKey,
    std::string_view defaultSleepKey) {
    if (!weaponKey.empty()) {
        std::string low = normalizeWeaponFxKey(weaponKey);
        if (low.rfind("v_", 0) == 0) {
            low.erase(0, 2u);
        }
        const std::string key = stripSeparatorsLower(low);
        if (key == "tranquilizerrifle" || key == "tranqrifle" ||
            key == "trankrifle" || key == "sdwtranqr" || key == "trankrifleproj") {
            return "TrankRifleProj";
        }
        if (key == "tranquilizerpistol" || key == "tranqpistol" ||
            key == "trankpistol" || key == "tranq" || key == "trank" ||
            key == "tranquilizer" || key == "sdwtranq" || key == "trankproj") {
            return "TrankProj";
        }
        if (key == "shotgun" || key == "sdwshotgun" || key == "shotgunproj") {
            return "ShotgunProj";
        }
        if (key == "railgun" || key == "rail" || key == "sdwrail" ||
            key == "railproj" || key == "railtrail") {
            return "RailProj";
        }
        if (key == "shockrod" || key == "shock" || key == "electro" ||
            key == "sdwshock" || key == "sdwshockrod" ||
            key == "electroproj" || key == "shockarc") {
            return "ElectroProj";
        }
        if (key == "shrinkray" || key == "shrink" || key == "sdwshrink" ||
            key == "shrinkproj" || key == "shrinkarc") {
            return "ShrinkProj";
        }
        if (key == "sonicgun" || key == "sonic" || key == "sdwsonic" ||
            key == "sonicproj" || key == "sonicprojectile" ||
            key == "sonicvisible") {
            return "SonicProj";
        }
        if (key == "stasisgun" || key == "stasis" || key == "sdwstasis" ||
            key == "stasisproj" || key == "stasisprojectile") {
            return "StasisProj";
        }
        if (key == "foamgun" || key == "foam" || key == "sdwfoam" ||
            key == "foamproj") {
            return "FoamProj";
        }
        if (key == "rifle" || key == "sdwrifle" || key == "rifleproj") {
            return isSleepPayload ? defaultSleepKey : std::string_view("RifleProj");
        }
    }
    return isSleepPayload ? defaultSleepKey : defaultDamageKey;
}

inline bool isNonLethalProjectileKey(std::string_view projKey) noexcept {
    return projKey == "TrankProj" || projKey == "TrankRifleProj" ||
           projKey == "ShrinkProj" || projKey == "StasisProj" ||
           projKey == "SonicProj" || projKey == "FoamProj" ||
           projKey == "ElectroProj";
}

inline std::string resolveViewmodelStem(std::string_view weaponKey) {
    if (weaponKey.empty()) {
        return "v_rifle";
    }
    std::string low = normalizeWeaponFxKey(weaponKey);
    const bool hadVPrefix = (low.rfind("v_", 0) == 0);
    const std::string_view matchInput =
        hadVPrefix ? std::string_view(low).substr(2u) : std::string_view(low);
    const std::string key = stripSeparatorsLower(matchInput);
    if (key == "tranquilizerrifle" || key == "tranqrifle" ||
        key == "trankrifle" || key == "sdwtranqr" || key == "trankrifleproj") {
        return "v_tranquilizer_rifle";
    }
    if (key == "tranquilizerpistol" || key == "tranqpistol" ||
        key == "trankpistol" || key == "tranq" || key == "trank" ||
        key == "tranquilizer" || key == "sdwtranq" || key == "trankproj") {
        return "v_tranquilizer_pistol";
    }
    if (key == "shotgun" || key == "sdwshotgun" || key == "shotgunproj") {
        return "v_shotgun";
    }
    if (key == "railgun" || key == "rail" || key == "sdwrail" ||
        key == "railproj" || key == "railtrail") {
        return "v_railgun";
    }
    if (key == "shockrod" || key == "shock" || key == "electro" ||
        key == "sdwshock" || key == "sdwshockrod" ||
        key == "electroproj" || key == "shockarc") {
        return "v_shock_rod";
    }
    if (key == "shrinkray" || key == "shrink" || key == "sdwshrink" ||
        key == "shrinkproj" || key == "shrinkarc") {
        return "v_shrink_ray";
    }
    if (key == "sonicgun" || key == "sonic" || key == "sdwsonic" ||
        key == "sonicproj" || key == "sonicprojectile" ||
        key == "sonicvisible") {
        return "v_sonic_gun";
    }
    if (key == "stasisgun" || key == "stasis" || key == "sdwstasis" ||
        key == "stasisproj" || key == "stasisprojectile") {
        return "v_stasis_gun";
    }
    if (key == "callbox" || key == "sdecallbox" || key == "usecallbox") {
        return "v_call_box";
    }
    if (key == "dinobait" || key == "bait" || key == "sdedinobait" ||
        key == "usebait") {
        return "v_dino_bait";
    }
    if (key == "stasismine" || key == "mine" || key == "sdestasismine" ||
        key == "usestasismine") {
        return "v_stasis_mine";
    }
    if (key == "tsu" || key == "mappingdevice" || key == "sdemappingdevice") {
        return "v_tsu";
    }
    if (hadVPrefix) {
        return low;
    }
    return "v_rifle";
}

inline std::string_view footprintSpeciesName(DinosaurSpecies species) noexcept {
    switch (species) {
    case DinosaurSpecies::Gastonia:       return "gastonia";
    case DinosaurSpecies::Utahraptor:     return "utahraptor";
    case DinosaurSpecies::Styracosaurus:  return "styracosaurus";
    case DinosaurSpecies::Iguanodon:      return "iguanodon";
    case DinosaurSpecies::Troodon:        return "troodon";
    case DinosaurSpecies::Triceratops:    return "triceratops";
    case DinosaurSpecies::Quetzalcoatlus: return "quetzalcoatlus";
    case DinosaurSpecies::Lambeosaurus:   return "lambeosaurus";
    case DinosaurSpecies::TRex:           return "t_rex";
    case DinosaurSpecies::Unknown:        break;
    }
    return {};
}

inline std::string resolveDinoModelStem(std::string_view speciesName) {
    const std::string low = normalizeWeaponFxKey(speciesName);
    const std::string key = stripSeparatorsLower(low);
    if (key == "trex" || key == "tyrannosaurus" || key == "tyrannosaurusrex") {
        return "t_rex";
    }
    if (key == "iguanodon" || key == "iguanadon") {
        return "iguanadon";
    }
    if (key == "styracosaurus" || key == "styrachosaurus") {
        return "styrachosaurus";
    }
    if (key == "raptor" || key == "utahraptor") {
        return "utahraptor";
    }
    return low.empty() ? std::string("t_rex") : low;
}

inline void applyUprezToViewmodel(LiveViewmodelState& vm,
                                   const UprezTextureIndex* index) noexcept {
    vm.uprezTexturePath.clear();
    vm.uprezTextureTier = UprezTextureTier::None;
    vm.uprezTextureDimensions = UprezImageDimensions{};
    if (index == nullptr) {
        return;
    }
    const UprezTextureEntry* keyEntry =
        !vm.weaponKey.empty() ? index->resolveWeaponOrViewmodel(vm.weaponKey) : nullptr;
    const UprezTextureEntry* stemEntry =
        !vm.modelStem.empty() ? index->resolveWeaponOrViewmodel(vm.modelStem) : nullptr;
    const UprezTextureEntry* entry = keyEntry;
    if (entry == nullptr) {
        entry = stemEntry;
    } else if (stemEntry != nullptr) {
        if ((!keyEntry->isUprez() && stemEntry->isUprez()) ||
            (stemEntry->category == keyEntry->category &&
             detail::isBetterUprezCandidate(*stemEntry, *keyEntry, keyEntry->category))) {
            entry = stemEntry;
        }
    }
    if (entry != nullptr) {
        vm.uprezTexturePath = entry->path.generic_string();
        vm.uprezTextureTier = entry->tier;
        vm.uprezTextureDimensions = entry->dimensions;
    }
}

inline void applyUprezToDino(LiveDinoAnimInstance& inst,
                             const UprezTextureIndex* index) noexcept {
    inst.uprezSkinPath.clear();
    inst.uprezSkinTier = UprezTextureTier::None;
    inst.uprezSkinDimensions = UprezImageDimensions{};
    if (index == nullptr || inst.skinStem.empty()) {
        return;
    }
    if (const UprezTextureEntry* entry = index->resolveDinoSkin(inst.skinStem)) {
        inst.uprezSkinPath = entry->path.generic_string();
        inst.uprezSkinTier = entry->tier;
        inst.uprezSkinDimensions = entry->dimensions;
    }
}

} // namespace

LiveVisualsPipeline::LiveVisualsPipeline()
    : activeSession_(&ownedSession_) {
    ownedSession_.rig.water.elevationRaw = config_.waterElevationRaw;
    viewmodel_.weaponKey = config_.defaultWeaponKey;
    viewmodel_.modelStem = resolveViewmodelStem(config_.defaultWeaponKey);
    viewmodel_.modelRoute = resolveModelVisualRoute(viewmodel_.modelStem);
}

LiveVisualsPipeline::LiveVisualsPipeline(ZoneVisualSession* externalSession)
    : activeSession_(externalSession ? externalSession : &ownedSession_) {
    viewmodel_.weaponKey = config_.defaultWeaponKey;
    viewmodel_.modelStem = resolveViewmodelStem(config_.defaultWeaponKey);
    viewmodel_.modelRoute = resolveModelVisualRoute(viewmodel_.modelStem);
}

void LiveVisualsPipeline::attachSession(ZoneVisualSession* externalSession) noexcept {
    activeSession_ = externalSession ? externalSession : &ownedSession_;
}

void LiveVisualsPipeline::attachUprezIndex(const UprezTextureIndex* uprezIndex) noexcept {
    uprezIndex_ = uprezIndex;
    applyUprezToViewmodel(viewmodel_, uprezIndex_);
    for (auto& kv : dinoAnims_) {
        applyUprezToDino(kv.second, uprezIndex_);
    }
}

const UprezTextureEntry* LiveVisualsPipeline::resolveWorldTexture(
    std::string_view stemOrRelPath,
    TextureVisualCategory preferredCategory) const noexcept {
    return uprezIndex_ ? uprezIndex_->resolveWorldTexture(stemOrRelPath, preferredCategory) : nullptr;
}

const UprezTextureEntry* LiveVisualsPipeline::resolveDinoSkin(
    std::string_view skinStemOrPath) const noexcept {
    return uprezIndex_ ? uprezIndex_->resolveDinoSkin(skinStemOrPath) : nullptr;
}

const UprezTextureEntry* LiveVisualsPipeline::resolveWeaponOrViewmodel(
    std::string_view weaponOrViewmodelStemOrPath) const noexcept {
    return uprezIndex_ ? uprezIndex_->resolveWeaponOrViewmodel(weaponOrViewmodelStemOrPath) : nullptr;
}

const UprezTextureEntry* LiveVisualsPipeline::resolveHudOverlay(
    std::string_view stemOrRelPath) const noexcept {
    return uprezIndex_ ? uprezIndex_->resolveHudOverlay(stemOrRelPath) : nullptr;
}

const UprezTextureEntry* LiveVisualsPipeline::resolveMenuArt(
    std::string_view stemOrRelPath) const noexcept {
    return uprezIndex_ ? uprezIndex_->resolveMenuArt(stemOrRelPath) : nullptr;
}

void LiveVisualsPipeline::configure(const LiveVisualsConfig& config) {
    config_ = config;
    ZoneVisualSession& sess = session();
    sess.rig.water.elevationRaw = config_.waterElevationRaw;
    if (!config_.defaultWeaponKey.empty()) {
        viewmodel_.weaponKey = config_.defaultWeaponKey;
        viewmodel_.modelStem = resolveViewmodelStem(config_.defaultWeaponKey);
        viewmodel_.modelRoute = resolveModelVisualRoute(viewmodel_.modelStem);
        applyUprezToViewmodel(viewmodel_, uprezIndex_);
    }
}

ZoneVisualSession& LiveVisualsPipeline::session() noexcept {
    return activeSession_ ? *activeSession_ : ownedSession_;
}

const ZoneVisualSession& LiveVisualsPipeline::session() const noexcept {
    return activeSession_ ? *activeSession_ : ownedSession_;
}

void LiveVisualsPipeline::setWind(const WindState& wind) noexcept {
    config_.wind = wind.sanitized();
    session().rig.sky.weather.wind = config_.wind;
}

void LiveVisualsPipeline::setTimeOfDay(std::int32_t minuteOfDay) {
    setSessionTimeOfDay(session(), minuteOfDay);
}

std::int32_t LiveVisualsPipeline::advanceTimeOfDay(std::int32_t deltaMinutes) {
    return advanceSessionTimeOfDay(session(), deltaMinutes, config_.wind);
}

void LiveVisualsPipeline::setWeatherIntensity(float intensity01) noexcept {
    setSessionWeatherIntensity(session(), clamp01(intensity01));
}

void LiveVisualsPipeline::triggerLightning(float intensity) noexcept {
    triggerSessionLightning(session(), std::max(0.0f, intensity));
}

void LiveVisualsPipeline::setWaterElevation(float elevationRaw) noexcept {
    config_.waterElevationRaw = std::isfinite(elevationRaw) ? elevationRaw : 0.0f;
    setSessionWaterElevation(session(), config_.waterElevationRaw);
}

bool LiveVisualsPipeline::selectWeatherElement(bool preferSnow) noexcept {
    return selectSessionWeatherElement(session(), preferSnow) != nullptr;
}

bool LiveVisualsPipeline::bindDinoProfile(
    std::string_view speciesName,
    const DinoAnimClipTable* overrideClipTable) noexcept {
    return bindSessionDinoProfile(session(), speciesName, overrideClipTable) != nullptr;
}

DinoAnimState LiveVisualsPipeline::classifyDinoAnimState(
    const FieldActorSyncState& actor,
    float speedMps,
    float walkSpeedThreshold,
    float runSpeedThreshold) noexcept {
    if (actor.defeated || actor.vitalStatus == ActorVitalStatus::Defeated) {
        return DinoAnimState::Death;
    }
    if (actor.asleep || actor.vitalStatus == ActorVitalStatus::Asleep) {
        return DinoAnimState::Sleep;
    }
    if (actor.hitThisTick) {
        return DinoAnimState::Hurt;
    }
    if (actor.behavior == WildlifeBehaviorState::Charge &&
        speedMps < walkSpeedThreshold) {
        return DinoAnimState::Attack;
    }
    if (actor.behavior == WildlifeBehaviorState::Alert) {
        return DinoAnimState::Roar;
    }
    if (speedMps < walkSpeedThreshold &&
        ((std::isfinite(actor.stunDelaySpeedScale) && actor.stunDelaySpeedScale < 0.999f) ||
         (std::isfinite(actor.sleepPendingSeconds) && actor.sleepPendingSeconds > 0.0f))) {
        return DinoAnimState::Stunned;
    }
    if (speedMps >= runSpeedThreshold ||
        actor.behavior == WildlifeBehaviorState::Charge ||
        actor.behavior == WildlifeBehaviorState::Flee) {
        return DinoAnimState::Run;
    }
    if (speedMps >= walkSpeedThreshold ||
        actor.behavior == WildlifeBehaviorState::Wander) {
        return DinoAnimState::Walk;
    }
    return DinoAnimState::Idle;
}

std::size_t LiveVisualsPipeline::syncFieldActors(
    const std::vector<FieldActorSyncState>& actors,
    float dtSec,
    const std::array<float, 3>& cameraPos,
    std::string_view projectileKey,
    bool isSleepPayload,
    ActorId shotHitActorId) {
    ZoneVisualSession& sess = session();
    std::size_t transitions = 0u;

    for (const FieldActorSyncState& actor : actors) {
        if (actor.actorId == kInvalidActorId) {
            continue;
        }
        auto& inst = dinoAnims_[actor.actorId];
        inst.transitionedThisFrame = false;
        const bool isNew = (inst.actorId == kInvalidActorId);
        const bool isDead = (actor.defeated || actor.vitalStatus == ActorVitalStatus::Defeated);
        const bool wasDead = (inst.lastVitalStatus == ActorVitalStatus::Defeated);
        if (isNew) {
            inst.actorId = actor.actorId;
            inst.speciesKey = actor.speciesName;
            inst.modelStem = resolveDinoModelStem(actor.speciesName);
            inst.modelRoute = resolveModelVisualRoute(inst.modelStem);
            inst.skinStem = resolveSessionDinoSkinStem(
                sess, actor.speciesName,
                isDead ? DinoSkinVariant::Corpse : DinoSkinVariant::Male,
                DinoSkinPart::Primary);
            if (!inst.skinStem.empty()) {
                inst.skinRoute = resolveTextureVisualRoute(inst.skinStem);
                applyUprezToDino(inst, uprezIndex_);
            }
            if (sess.dinoProfiles && !sess.dinoProfiles->empty()) {
                if (const DinoAnimProfile* prof =
                        findDinoAnimProfile(*sess.dinoProfiles, actor.speciesName)) {
                    inst.clipTable =
                        buildDinoClipTableFromProfileAndClips(*prof, {});
                    inst.hasCustomClipTable = true;
                    inst.machine.setClipTable(&inst.clipTable);
                }
            }
        } else if (isDead != wasDead) {
            std::string nextSkin = resolveSessionDinoSkinStem(
                sess, actor.speciesName,
                isDead ? DinoSkinVariant::Corpse : DinoSkinVariant::Male,
                DinoSkinPart::Primary);
            if (!nextSkin.empty() && nextSkin != inst.skinStem) {
                inst.skinStem = std::move(nextSkin);
                inst.skinRoute = resolveTextureVisualRoute(inst.skinStem);
                applyUprezToDino(inst, uprezIndex_);
            }
        }

        const float speed = vec3Speed(actor.velocity);
        const DinoAnimState target = classifyDinoAnimState(
            actor, speed, config_.dinoWalkSpeedThreshold, config_.dinoRunSpeedThreshold);

        const bool holdActiveHurt =
            !isNew &&
            inst.machine.current == DinoAnimState::Hurt &&
            !inst.machine.finishedOneShot &&
            target != DinoAnimState::Death &&
            target != DinoAnimState::Sleep &&
            !actor.hitThisTick;
        const bool retriggerHurt = actor.hitThisTick && target == DinoAnimState::Hurt;
        if (!holdActiveHurt && (isNew || target != inst.machine.current || retriggerHurt)) {
            inst.machine.transitionTo(target);
            inst.transitionedThisFrame = true;
            ++transitions;
        }

        const float stunScale =
            (std::isfinite(actor.stunDelaySpeedScale) && actor.stunDelaySpeedScale > 0.0f)
                ? actor.stunDelaySpeedScale
                : 1.0f;
        const float foamScale =
            (std::isfinite(actor.foamSpeedScale) && actor.foamSpeedScale > 0.0f)
                ? actor.foamSpeedScale
                : 1.0f;
        const float tranqScale =
            (std::isfinite(actor.tranqSpeedScale) && actor.tranqSpeedScale > 0.0f)
                ? actor.tranqSpeedScale
                : 1.0f;
        const float animSpeed = actor.freezeAnimation
            ? 0.0f
            : std::clamp(stunScale * foamScale * tranqScale, 0.0f, 1.0f);
        inst.machine.step(dtSec, animSpeed);

        inst.lastBehavior = actor.behavior;
        inst.lastVitalStatus = isDead ? ActorVitalStatus::Defeated : actor.vitalStatus;
        inst.lastWorldPos = {actor.position.x, actor.position.y, actor.position.z};
        inst.lastYawRad = actor.yawRadians;
        inst.lastRollRad = std::isfinite(actor.rollRadians) ? actor.rollRadians : 0.0f;
        inst.lastSpeedMps = speed;
        inst.lastShrinkScale =
            (std::isfinite(actor.shrinkScale) && actor.shrinkScale > 0.0f)
                ? std::clamp(actor.shrinkScale, 0.1f, 1.0f)
                : 1.0f;

        // Bridge actor hit flags into impact FX (routing sleep payloads through
        // the sleep projectile spec, avoiding synthetic Blood fallback on tranq hits,
        // and deferring to consumeFieldEvents when this actor already gets exact ray-hit FX).
        if (actor.hitThisTick && actor.actorId != shotHitActorId) {
            const float camDist = vec3Dist(inst.lastWorldPos, cameraPos);
            std::size_t spawned = 0u;
            if (sess.projectiles != nullptr) {
                spawned = emitProjectileImpactFx(
                    sess, projectileKey,
                    ImpactSurfaceKind::Animal, inst.lastWorldPos,
                    actor.yawRadians, false, camDist, nullptr,
                    inst.lastShrinkScale);
            }
            if (spawned == 0u && !isSleepPayload &&
                !isNonLethalProjectileKey(projectileKey)) {
                ImpactFxSpawnDesc fallback{};
                fallback.surface = ImpactSurfaceKind::Animal;
                fallback.particleTexture = "Blood";
                fallback.trailParticleScale = config_.bloodImpactScale * inst.lastShrinkScale;
                fallback.decalClassId = "Blood";
                fallback.decalScale = config_.bloodImpactScale * inst.lastShrinkScale;
                fallback.decalLifeSpanSec = kPlaceholderImpactModelLifeSec;
                (void)sess.transientFx.spawnImpact(
                    fallback, inst.lastWorldPos, actor.yawRadians, camDist);
            }
        }
    }

    return transitions;
}

std::size_t LiveVisualsPipeline::consumeFieldEvents(
    const FieldTickResult& tick,
    const std::vector<FieldActorSyncState>* actors,
    const LiveVisualsFrameInput& input,
    bool& outFired,
    bool& outReloadStarted,
    bool& outReloadCompleted) {
    ZoneVisualSession& sess = session();
    std::size_t spawned = 0u;
    outFired = tick.sim.weapon.fired;
    outReloadCompleted = tick.sim.weapon.reloadCompleted;
    outReloadStarted = tick.reloading && !wasReloading_;

    const std::string_view weaponKey =
        input.weaponKey.empty() ? std::string_view(config_.defaultWeaponKey) : input.weaponKey;
    const std::string_view projKey = resolveWeaponProjectileKey(
        weaponKey, input.weaponIsSleepPayload,
        config_.defaultDamageProjectileKey,
        config_.defaultSleepProjectileKey);

    const std::string weaponFxKey = resolveWeaponFireFxKey(weaponKey);
    constexpr float kMuzzleForwardOffsetMeters = 0.85f;
    std::array<float, 3> muzzlePos = input.cameraPos;
    if (outFired || tick.sim.railTrailSpawned || tick.sim.showShrinkBeam) {
        // Place muzzle/beam FX forward of the camera eye so it is not clipped by the near plane.
        std::array<float, 3> fwd{0.0f, 0.0f, 1.0f};
        if (input.hasCameraForward) {
            const float lenSq = input.cameraForward[0] * input.cameraForward[0] +
                                input.cameraForward[1] * input.cameraForward[1] +
                                input.cameraForward[2] * input.cameraForward[2];
            if (std::isfinite(lenSq) && lenSq > 1e-6f) {
                const float invLen = 1.0f / std::sqrt(lenSq);
                fwd = {input.cameraForward[0] * invLen,
                       input.cameraForward[1] * invLen,
                       input.cameraForward[2] * invLen};
            }
        } else {
            const float cp = std::cos(input.cameraPitchRad);
            fwd = {std::sin(input.cameraYawRad) * cp,
                   std::sin(input.cameraPitchRad),
                   std::cos(input.cameraYawRad) * cp};
        }
        // Build camera-right and camera-up basis (LH: right = cross(up, fwd), camUp = cross(fwd, right))
        // so hip/ADS muzzle flash offsets stay aligned with the barrel at steep pitch angles.
        std::array<float, 3> right{1.0f, 0.0f, 0.0f};
        {
            const float rx = fwd[2];
            const float rz = -fwd[0];
            const float rLenSq = rx * rx + rz * rz;
            if (std::isfinite(rLenSq) && rLenSq > 1e-6f) {
                const float invRLen = 1.0f / std::sqrt(rLenSq);
                right = {rx * invRLen, 0.0f, rz * invRLen};
            }
        }
        const std::array<float, 3> camUp{
            fwd[1] * right[2] - fwd[2] * right[1],
            fwd[2] * right[0] - fwd[0] * right[2],
            fwd[0] * right[1] - fwd[1] * right[0],
        };
        const float muzzleRightOffsetMeters = input.weaponAiming ? 0.0f : 0.16f;
        const float muzzleDownOffsetMeters = input.weaponAiming ? 0.08f : 0.14f;
        muzzlePos = {
            input.cameraPos[0] + fwd[0] * kMuzzleForwardOffsetMeters +
                right[0] * muzzleRightOffsetMeters - camUp[0] * muzzleDownOffsetMeters,
            input.cameraPos[1] + fwd[1] * kMuzzleForwardOffsetMeters +
                right[1] * muzzleRightOffsetMeters - camUp[1] * muzzleDownOffsetMeters,
            input.cameraPos[2] + fwd[2] * kMuzzleForwardOffsetMeters +
                right[2] * muzzleRightOffsetMeters - camUp[2] * muzzleDownOffsetMeters,
        };
    }

    if (outFired) {
        (void)fireSessionWeapon(sess);
        spawned += emitWeaponFireFx(
            sess, weaponFxKey, muzzlePos, input.cameraYawRad, 1.0f, true,
            kMuzzleForwardOffsetMeters);

        if (tick.sim.weapon.shotResolved) {
            const auto& trace = tick.sim.weapon.shot.trace;
            const std::array<float, 3> hitPos{
                trace.hitPoint.x, trace.hitPoint.y, trace.hitPoint.z};
            const float camDist = vec3Dist(hitPos, input.cameraPos);
            if (trace.hitKind == ShotHitKind::Actor) {
                float hitShrinkScale = 1.0f;
                if (trace.hitActorId != kInvalidActorId) {
                    bool foundInActors = false;
                    if (actors != nullptr) {
                        for (const FieldActorSyncState& a : *actors) {
                            if (a.actorId == trace.hitActorId) {
                                hitShrinkScale =
                                    (std::isfinite(a.shrinkScale) && a.shrinkScale > 0.0f)
                                        ? std::clamp(a.shrinkScale, 0.1f, 1.0f)
                                        : 1.0f;
                                foundInActors = true;
                                break;
                            }
                        }
                    }
                    if (!foundInActors) {
                        if (const auto it = dinoAnims_.find(trace.hitActorId);
                            it != dinoAnims_.end()) {
                            hitShrinkScale = it->second.lastShrinkScale;
                        }
                    }
                }
                const std::size_t impactCount = emitProjectileImpactFx(
                    sess, projKey, ImpactSurfaceKind::Animal, hitPos,
                    input.cameraYawRad, false, camDist, nullptr,
                    hitShrinkScale);
                spawned += impactCount;
                if (impactCount == 0u && !input.weaponIsSleepPayload &&
                    !isNonLethalProjectileKey(projKey)) {
                    ImpactFxSpawnDesc fallback{};
                    fallback.surface = ImpactSurfaceKind::Animal;
                    fallback.particleTexture = "Blood";
                    fallback.trailParticleScale = config_.bloodImpactScale * hitShrinkScale;
                    fallback.decalClassId = "Blood";
                    fallback.decalScale = config_.bloodImpactScale * hitShrinkScale;
                    fallback.decalLifeSpanSec = kPlaceholderImpactModelLifeSec;
                    spawned += sess.transientFx.spawnImpact(
                        fallback, hitPos, input.cameraYawRad, camDist);
                }
            } else if (trace.hitKind == ShotHitKind::World) {
                const bool hitWater = hitPos[1] <= sess.rig.water.elevationRaw + 0.05f;
                const std::array<float, 3> fxHitPos = hitWater
                    ? std::array<float, 3>{hitPos[0], sess.rig.water.elevationRaw, hitPos[2]}
                    : hitPos;
                const float fxCamDist = hitWater ? vec3Dist(fxHitPos, input.cameraPos) : camDist;
                const ImpactSurfaceKind worldSurface =
                    hitWater ? ImpactSurfaceKind::Water : ImpactSurfaceKind::Dirt;
                const std::size_t impactCount = emitProjectileImpactFx(
                    sess, projKey, worldSurface, fxHitPos,
                    input.cameraYawRad, !hitWater, fxCamDist);
                spawned += impactCount;
                if (impactCount == 0u) {
                    ImpactFxSpawnDesc fallback{};
                    fallback.surface = worldSurface;
                    if (hitWater) {
                        fallback.hasWaterSplash = true;
                        fallback.particleTexture = "Water";
                        fallback.trailParticleScale = config_.dustImpactScale;
                    } else {
                        fallback.particleTexture = "Dirt";
                        fallback.trailParticleScale = config_.dustImpactScale;
                        fallback.decalClassId = "Dirt";
                        fallback.decalScale = config_.dustImpactScale;
                        fallback.decalLifeSpanSec = kPlaceholderImpactModelLifeSec;
                    }
                    spawned += sess.transientFx.spawnImpact(
                        fallback, fxHitPos, input.cameraYawRad, fxCamDist);
                }
            }
        }
    }

    if (tick.sim.railTrailSpawned && (!outFired || weaponFxKey != "railgun")) {
        sess.transientFx.spawnRailTrail(
            muzzlePos, input.cameraYawRad, 1.0f, -1.0f, kMuzzleForwardOffsetMeters);
        ++spawned;
    }

    if (tick.sim.showShrinkBeam && (!outFired || weaponFxKey != "shrinkray")) {
        if (sess.transientFx.spawnSpecialArc(
                "shrinkray", muzzlePos, input.cameraYawRad, 1.0f, -1.0f,
                kMuzzleForwardOffsetMeters)) {
            ++spawned;
        }
    }

    if (outReloadStarted) {
        (void)reloadSessionWeapon(sess);
    }

    // Bridge blood drops into transient FX (avoid floating ground decals over water,
    // and snap splashes up to the water surface when the drop is submerged).
    for (const FieldBloodDropEvent& drop : tick.sim.bloodDrops) {
        std::array<float, 3> pos{
            drop.position.x, drop.position.y, drop.position.z};
        const float rawScale =
            (std::isfinite(drop.scale) && drop.scale > 0.0f) ? drop.scale : 1.0f;
        const bool inWater = pos[1] <= sess.rig.water.elevationRaw + 0.05f;
        if (inWater) {
            pos[1] = sess.rig.water.elevationRaw;
        }
        const float camDist = vec3Dist(pos, input.cameraPos);
        ImpactFxSpawnDesc blood{};
        // Ground blood drips lie flat on the terrain (Generic surface), while
        // submerged drips spawn water splashes without a ground decal.
        blood.surface = inWater ? ImpactSurfaceKind::Water : ImpactSurfaceKind::Generic;
        blood.particleTexture = "Blood";
        blood.trailParticleScale = config_.bloodImpactScale * rawScale;
        if (inWater) {
            blood.hasWaterSplash = true;
        } else {
            blood.decalClassId = "Blood";
            blood.decalScale = config_.bloodImpactScale * rawScale;
            blood.decalLifeSpanSec = kPlaceholderFootprintLifeSec;
        }
        spawned += sess.transientFx.spawnImpact(blood, pos, 0.0f, camDist);
    }

    // Bridge footprints into grounded decals / water ripples (snapped to water surface).
    for (const FieldFootprintEvent& fp : tick.sim.footprints) {
        std::array<float, 3> pos{
            fp.position.x, fp.position.y, fp.position.z};
        const bool inWater = pos[1] <= sess.rig.water.elevationRaw + 0.05f;
        if (inWater) {
            pos[1] = sess.rig.water.elevationRaw;
        }
        DinoTriggeredEvent stepEv{};
        stepEv.kind = DinoTriggeredEvent::Kind::StepFrame;
        const float rawScale =
            (std::isfinite(fp.scale) && fp.scale > 0.0f) ? fp.scale : 1.0f;
        stepEv.scalePct = rawScale * 100.0f * config_.dustImpactScale;
        std::string_view speciesKey = "t_rex";
        if (fp.isHunter) {
            speciesKey = "hunter";
        } else if (const std::string_view fromEnum = footprintSpeciesName(fp.species);
                   !fromEnum.empty()) {
            speciesKey = fromEnum;
        } else if (fp.actorId != kInvalidActorId) {
            if (const auto it = dinoAnims_.find(fp.actorId);
                it != dinoAnims_.end() && !it->second.speciesKey.empty()) {
                speciesKey = it->second.speciesKey;
            }
        }
        if (sess.transientFx.spawnFootprint(
                stepEv, speciesKey, pos, fp.yawRad, inWater, 0.0f)) {
            ++spawned;
        }
    }

    return spawned;
}

void LiveVisualsPipeline::updateViewmodel(const LiveVisualsFrameInput& input,
                                          const FieldTickResult* tick,
                                          float dtSec,
                                          bool firedThisFrame,
                                          bool reloadStarted,
                                          bool /*reloadCompleted*/) {
    ZoneVisualSession& sess = session();
    const std::string_view reqKey =
        input.weaponKey.empty() ? std::string_view(config_.defaultWeaponKey) : input.weaponKey;
    if (viewmodel_.weaponKey != reqKey) {
        viewmodel_.weaponKey = std::string(reqKey);
        viewmodel_.modelStem = resolveViewmodelStem(reqKey);
        viewmodel_.modelRoute = resolveModelVisualRoute(viewmodel_.modelStem);
        applyUprezToViewmodel(viewmodel_, uprezIndex_);
        (void)raiseSessionWeapon(sess);
    }

    if (firedThisFrame) {
        recoilImpulse_ = std::min(1.5f, recoilImpulse_ + 1.0f);
    } else if (reloadStarted) {
        recoilImpulse_ *= 0.25f;
    }
    const float decay = std::exp(-std::max(0.1f, config_.recoilRecoveryRate) * dtSec);
    recoilImpulse_ *= decay;
    if (recoilImpulse_ < 1e-4f) {
        recoilImpulse_ = 0.0f;
    }

    const float aimDamp = input.weaponAiming ? 0.55f : 1.0f;
    viewmodel_.recoilPitchRad = config_.recoilPitchKickRad * recoilImpulse_ * aimDamp;
    viewmodel_.recoilRollRad = config_.recoilRollKickRad * recoilImpulse_ * aimDamp;
    viewmodel_.recoilOffsetZ = -config_.recoilBackOffsetMeters * recoilImpulse_ * aimDamp;

    if (input.playerMoveSpeedMps > 0.05f && dtSec > 0.0f) {
        swayPhaseRad_ += config_.viewmodelSwayFrequency * dtSec;
        const float amp = config_.viewmodelSwayAmplitude * aimDamp;
        viewmodel_.swayOffsetXZ[0] = std::sin(swayPhaseRad_) * amp;
        viewmodel_.swayOffsetXZ[1] = std::abs(std::cos(swayPhaseRad_)) * amp * 0.5f;
    } else {
        viewmodel_.swayOffsetXZ[0] *= decay;
        viewmodel_.swayOffsetXZ[1] *= decay;
    }

    viewmodel_.animState = sess.rig.anim.weapon.current;
    viewmodel_.normalizedTime = sess.rig.anim.weapon.normalizedTime();
    viewmodel_.aiming = input.weaponAiming;
    viewmodel_.aimZoom = std::max(1.0f, input.weaponAimZoom);
    viewmodel_.reloading = tick ? tick->reloading : false;
    viewmodel_.reloadProgress01 = tick ? clamp01(tick->reloadProgress) : 0.0f;
    if (input.activeOptic != OpticsOverlayKind::None && input.opticsIntensity01 > 0.0f) {
        const OpticsOverlayDrawDesc desc =
            buildOpticsOverlayDraw(input.activeOptic, clamp01(input.opticsIntensity01));
        viewmodel_.opticsOverlay = desc.active ? std::optional<OpticsOverlayDrawDesc>(desc)
                                               : std::nullopt;
    } else {
        viewmodel_.opticsOverlay = resolveSessionOpticsOverlay(sess, clamp01(input.opticsIntensity01));
    }

    const OpticsOverlayKind effectiveOptic =
        (input.activeOptic != OpticsOverlayKind::None)
            ? input.activeOptic
            : sess.equip.activeOptic();

    const bool opticHidesWeapon =
        effectiveOptic == OpticsOverlayKind::Binoculars ||
        effectiveOptic == OpticsOverlayKind::WeaponScope;
    viewmodel_.visible = input.showWeaponViewmodel && !opticHidesWeapon;

    const bool thermalActive = effectiveOptic == OpticsOverlayKind::ThermalOptics;
    const bool opticNightVision = effectiveOptic == OpticsOverlayKind::NightVision;
    viewmodel_.nightVisionActive =
        !thermalActive && (input.nightVisionActive || opticNightVision);
}

LiveFogWallParams LiveVisualsPipeline::resolveFogWall(
    const VisualDrawSubmission& submission,
    const TimeOfDayLighting& lighting,
    const LiveVisualsFrameInput& input) const noexcept {
    LiveFogWallParams out{};
    const float requestedFar =
        (std::isfinite(input.farClip) && input.farClip > 0.0f)
            ? input.farClip
            : config_.defaultFarClip;

    float fogStart = submission.uniforms.fog.start;
    float fogEnd = submission.uniforms.fog.end;
    float farClip = requestedFar;

    if (input.boundaryFog != nullptr) {
        const BoundaryViewFogResult vf =
            input.boundaryFog->evaluateViewFog(input.boundaryCameraXZ);
        fogStart = vf.fog.start;
        fogEnd = vf.fog.end;
        farClip = vf.farClip;
        out.colorRgb = vf.fog.color;
    } else {
        out.colorRgb = lighting.clearColor;
    }

    out.waterFogRgb = {
        static_cast<float>(submission.uniforms.water.waterFogRgb[0]) / 255.0f,
        static_cast<float>(submission.uniforms.water.waterFogRgb[1]) / 255.0f,
        static_cast<float>(submission.uniforms.water.waterFogRgb[2]) / 255.0f,
    };

    if (!std::isfinite(fogStart) || fogStart < 0.0f) fogStart = 0.0f;
    if (!std::isfinite(fogEnd) || fogEnd <= fogStart) fogEnd = fogStart + 1.0f;
    if (!std::isfinite(farClip) || farClip <= 0.0f) farClip = std::max(1.0f, fogEnd);

    if (config_.enforceMandatoryFogWall && fogEnd > farClip) {
        const BoundaryFogRange clamped = clampBoundaryFogRange(
            BoundaryFogRange{fogStart, fogEnd, farClip});
        fogStart = clamped.fogStart;
        fogEnd = clamped.fogEnd;
        farClip = clamped.farClip;
        out.clampedToWall = true;
    }

    out.fogStart = fogStart;
    out.fogEnd = fogEnd;
    out.farClip = farClip;
    return out;
}

LiveVisualsFrameOutput LiveVisualsPipeline::stepFrame(
    const LiveVisualsFrameInput& input,
    const FieldTickResult* tick,
    const std::vector<FieldActorSyncState>* actors) {
    ZoneVisualSession& sess = session();
    const float dt = sanitizeDt(input.dtSec);
    LiveVisualsFrameOutput out{};
    out.wasReloadingPrevFrame = wasReloading_;

    // 1. Sync dinosaur animation machines from gameplay actors.
    const std::string_view reqWeaponForProj =
        input.weaponKey.empty() ? std::string_view(config_.defaultWeaponKey) : input.weaponKey;
    const std::string_view activeProjKey = resolveWeaponProjectileKey(
        reqWeaponForProj, input.weaponIsSleepPayload,
        config_.defaultDamageProjectileKey,
        config_.defaultSleepProjectileKey);
    ActorId shotHitActorId = kInvalidActorId;
    if (tick != nullptr && tick->sim.weapon.fired && tick->sim.weapon.shotResolved &&
        tick->sim.weapon.shot.trace.hitKind == ShotHitKind::Actor) {
        shotHitActorId = tick->sim.weapon.shot.trace.hitActorId;
    }
    if (actors != nullptr) {
        out.dinoStateTransitionsThisFrame =
            syncFieldActors(*actors, dt, input.cameraPos, activeProjKey,
                            input.weaponIsSleepPayload, shotHitActorId);
    }

    // 2. Ensure active viewmodel weapon stem matches input before consuming tick events
    //    or building the draw batch. Skip raising if this same tick fires or starts
    //    reloading so WeaponAnimMachine::triggerFire/triggerReload are not rejected by Raise.
    const std::string_view reqWeaponKey =
        input.weaponKey.empty() ? std::string_view(config_.defaultWeaponKey) : input.weaponKey;
    const bool sameFrameFireOrReload =
        tick != nullptr &&
        (tick->sim.weapon.fired || (tick->reloading && !wasReloading_));
    if (viewmodel_.weaponKey != reqWeaponKey) {
        viewmodel_.weaponKey = std::string(reqWeaponKey);
        viewmodel_.modelStem = resolveViewmodelStem(reqWeaponKey);
        viewmodel_.modelRoute = resolveModelVisualRoute(viewmodel_.modelStem);
        applyUprezToViewmodel(viewmodel_, uprezIndex_);
        if (!sameFrameFireOrReload) {
            (void)raiseSessionWeapon(sess);
        }
    }

    // 3. Consume gameplay tick events (shots, reloads, blood drops, footprints).
    if (tick != nullptr) {
        out.fxSpawnedThisFrame = consumeFieldEvents(
            *tick, actors, input,
            out.weaponFiredThisFrame,
            out.reloadStartedThisFrame,
            out.reloadCompletedThisFrame);
    }

    // Build extra material stems including active viewmodel & dino models.
    std::vector<std::string_view> stems = input.extraMaterialStems;
    stems.push_back(viewmodel_.modelRoute.materialStem);
    for (const auto& kv : dinoAnims_) {
        if (!kv.second.modelRoute.materialStem.empty()) {
            stems.push_back(kv.second.modelRoute.materialStem);
        }
    }

    // 4. Step ZoneVisualSession (sky/TOD/clouds/weather, water, animations,
    //    transient FX, equipment, claim portal) and finalize sorted 6-pass batch.
    WeatherRenderDesc weatherRender{};
    out.submission = stepZoneVisualFrame(
        sess,
        dt,
        config_.wind,
        stems,
        input.floraInstances,
        1.0f,
        &weatherRender,
        config_.minutesPerSecond,
        input.cameraPos,
        clamp01(input.opticsIntensity01),
        input.claimPortalDistance);

    out.weather = weatherRender;
    out.summary = summarizeSessionSubmission(out.submission);
    out.digest = computeSubmissionDigest(out.submission);
    out.celestial = evaluateSessionCelestial(sess);
    out.lighting = evaluateSessionLighting(sess);
    if (const ThunderCue* cue = pollSessionThunderCue(sess)) {
        out.triggeredThunder = *cue;
    }
    out.waterReflection = evaluateSessionWaterReflection(out.submission, input.cameraPos[1]);
    out.shorelineFoam = evaluateSessionShorelineFoam(sess, input.cameraPos[1]);
    windTimeSec_ += dt;
    out.wind = config_.wind.sanitized();
    out.windTimeSec = windTimeSec_;
    out.fog = resolveFogWall(out.submission, out.lighting, input);

    // 5. Generate camera-centered weather particle geometry if enabled.
    if (config_.enableWeatherParticles && out.weather.activeParticles > 0) {
        out.weatherParticles =
            generateSessionWeatherParticles(out.submission, input.cameraPos);
        if (out.weatherParticles.size() > config_.maxWeatherParticles) {
            out.weatherParticles.resize(config_.maxWeatherParticles);
        }
    }

    // 6. Update first-person weapon/equipment viewmodel & recoil/sway/optics.
    updateViewmodel(input, tick, dt, out.weaponFiredThisFrame,
                    out.reloadStartedThisFrame, out.reloadCompletedThisFrame);
    out.viewmodel = viewmodel_;

    wasReloading_ = tick ? tick->reloading : false;
    out.activeDinoCount = dinoAnims_.size();
    out.activeFxCount = sess.transientFx.size();
    out.frameIndex = ++frameIndex_;
    lastOutput_ = out;
    return out;
}

LiveVisualsFrameOutput LiveVisualsPipeline::stepFromFieldRuntime(
    const FieldRuntime& runtime,
    const FieldTickResult& tick,
    const LiveVisualsFrameInput& input) {
    const auto& actors = runtime.actors();
    LiveVisualsFrameOutput out = stepFrame(input, &tick, &actors);
    if (!dinoAnims_.empty()) {
        std::vector<ActorId> liveIds;
        liveIds.reserve(actors.size());
        for (const FieldActorSyncState& actor : actors) {
            if (actor.actorId != kInvalidActorId) {
                liveIds.push_back(actor.actorId);
            }
        }
        std::sort(liveIds.begin(), liveIds.end());
        for (auto it = dinoAnims_.begin(); it != dinoAnims_.end();) {
            if (!std::binary_search(liveIds.begin(), liveIds.end(), it->first)) {
                it = dinoAnims_.erase(it);
            } else {
                ++it;
            }
        }
        out.activeDinoCount = dinoAnims_.size();
        lastOutput_.activeDinoCount = out.activeDinoCount;
    }
    return out;
}

void LiveVisualsPipeline::reset() {
    ZoneVisualSession& sess = session();
    resetZoneVisualRuntime(sess);
    dinoAnims_.clear();
    frameIndex_ = 0u;
    windTimeSec_ = 0.0f;
    swayPhaseRad_ = 0.0f;
    wasReloading_ = false;
    recoilImpulse_ = 0.0f;
    viewmodel_ = LiveViewmodelState{};
    viewmodel_.weaponKey = config_.defaultWeaponKey;
    viewmodel_.modelStem = resolveViewmodelStem(config_.defaultWeaponKey);
    viewmodel_.modelRoute = resolveModelVisualRoute(viewmodel_.modelStem);
    applyUprezToViewmodel(viewmodel_, uprezIndex_);
    lastOutput_ = LiveVisualsFrameOutput{};
}

LiveViewmodelTransform computeViewmodelTransform(
    const LiveViewmodelState& vm) noexcept {
    LiveViewmodelTransform out{};
    out.offsetLocal[0] = vm.swayOffsetXZ[0];
    out.offsetLocal[1] = -std::abs(vm.swayOffsetXZ[1]) * 0.5f;
    out.offsetLocal[2] = vm.recoilOffsetZ;
    out.pitchRad = vm.recoilPitchRad;
    out.rollRad = vm.recoilRollRad;

    // Reload dip/tilt motion: smooth lower -> hold -> raise curve driven by
    // FieldTickResult reloadProgress01, or by WeaponAnimMachine state/normalizedTime.
    float reloadDip = 0.0f;
    if (vm.reloading) {
        const float p = clamp01(vm.reloadProgress01);
        constexpr float kPi = 3.14159265358979323846f;
        reloadDip = std::sin(p * kPi);
    } else if (vm.animState == WeaponAnimState::Open2Load) {
        reloadDip = clamp01(vm.normalizedTime);
    } else if (vm.animState == WeaponAnimState::Load) {
        reloadDip = 1.0f;
    } else if (vm.animState == WeaponAnimState::Load2Open) {
        reloadDip = 1.0f - clamp01(vm.normalizedTime);
    }
    if (reloadDip > 0.0f) {
        out.offsetLocal[1] -= 0.12f * reloadDip;
        out.offsetLocal[2] -= 0.03f * reloadDip;
        out.pitchRad -= 0.45f * reloadDip;
        out.rollRad += 0.18f * reloadDip;
    }

    const float zoom = (std::isfinite(vm.aimZoom) && vm.aimZoom > 1.0f) ? vm.aimZoom : 1.0f;
    out.fovScale = 1.0f / zoom;
    return out;
}

LiveDinoPoseOffset computeDinoAnimPoseOffset(
    const LiveDinoAnimInstance& inst) noexcept {
    LiveDinoPoseOffset out{};
    constexpr float kTwoPi = 6.28318530717958647692f;
    constexpr float kPi = 3.14159265358979323846f;
    const float t = clamp01(inst.machine.normalizedTime());

    switch (inst.machine.current) {
    case DinoAnimState::Idle: {
        const float breath = std::sin(t * kTwoPi);
        out.scaleY = 1.0f + 0.02f * breath;
        out.pitchRad = 0.015f * breath;
        break;
    }
    case DinoAnimState::Walk: {
        const float stride = std::sin(t * kTwoPi);
        out.offsetLocal[1] = 0.06f * std::abs(stride);
        out.rollRad = 0.035f * stride;
        break;
    }
    case DinoAnimState::Run: {
        const float stride = std::sin(t * kTwoPi * 2.0f);
        out.offsetLocal[1] = 0.14f * std::abs(stride);
        out.pitchRad = 0.08f + 0.05f * stride;
        out.rollRad = 0.05f * std::cos(t * kTwoPi);
        break;
    }
    case DinoAnimState::Roar: {
        const float env = std::sin(t * kPi);
        out.pitchRad = -0.22f * env;
        out.offsetLocal[1] = 0.08f * env;
        out.scaleY = 1.0f + 0.04f * env;
        break;
    }
    case DinoAnimState::Attack: {
        const float lunge = std::sin(t * kPi);
        out.offsetLocal[2] = 0.35f * lunge;
        out.pitchRad = 0.25f * lunge;
        break;
    }
    case DinoAnimState::Hurt: {
        const float flinch = std::sin(t * kPi);
        out.pitchRad = -0.18f * flinch;
        out.rollRad = 0.12f * flinch;
        break;
    }
    case DinoAnimState::Stunned: {
        const float sway = std::sin(t * kTwoPi);
        out.rollRad = 0.10f * sway;
        out.offsetLocal[1] = -0.05f;
        break;
    }
    case DinoAnimState::Sleep: {
        const float breath = std::sin(t * kTwoPi);
        out.offsetLocal[1] = -0.12f;
        // FieldRuntime already rolls incapacitated dinos side-lying (~pi/2 rad);
        // avoid double-rolling them onto their backs when lastRollRad is populated.
        out.rollRad = (std::abs(inst.lastRollRad) > 0.5f) ? 0.0f : 0.35f;
        out.scaleY = 0.96f + 0.02f * breath;
        break;
    }
    case DinoAnimState::Death: {
        const float drop = std::min(1.0f, t * 1.4f);
        out.offsetLocal[1] = -0.35f * drop;
        out.rollRad = (std::abs(inst.lastRollRad) > 0.5f) ? 0.0f : (1.35f * drop);
        out.scaleY = 1.0f - 0.12f * drop;
        break;
    }
    }
    return out;
}

void D3D11VisualFrameBinding::applyFogToBatch(DrawBatch& batch,
                                              bool respectMaterialFog,
                                              bool materialFogEnabled) const noexcept {
    if (respectMaterialFog && !materialFogEnabled) {
        batch.fog.enabled = false;
        return;
    }
    batch.fog = fog;
    // Graphics option "Fog": 0 Original (authentic), 1 Reduced (fog pushed ~2x farther), 2 Off.
    const int fogMode = liveFogOptionMode();
    if (fogMode == 2) {
        batch.fog.enabled = false;
    } else if (fogMode == 1 && batch.fog.enabled) {
        batch.fog.start *= 2.0f;
        batch.fog.end *= 2.0f;
    }
}


D3D11VisualFrameBinding buildD3D11VisualFrameBinding(
    const LiveVisualsFrameOutput& output) noexcept {
    D3D11VisualFrameBinding out{};
    out.fog = output.fog.toSceneFogParams();
    out.farClip = output.fog.farClip;
    out.fogClampedToWall = output.fog.clampedToWall;
    out.skyZenithColor = output.lighting.clearColor;
    out.sunDirection = output.celestial.sunDirection;
    out.sunColor = output.lighting.sunColor;
    out.ambientColor = output.lighting.ambientColor;
    out.daylightFactor = output.celestial.daylightFactor;
    const bool thermalOverlayActive =
        output.viewmodel.opticsOverlay.has_value() &&
        output.viewmodel.opticsOverlay->active &&
        output.viewmodel.opticsOverlay->kind == OpticsOverlayKind::ThermalOptics;
    out.nightVisionActive =
        !thermalOverlayActive &&
        (output.viewmodel.nightVisionActive ||
         (output.viewmodel.opticsOverlay.has_value() &&
          output.viewmodel.opticsOverlay->active &&
          output.viewmodel.opticsOverlay->kind == OpticsOverlayKind::NightVision));
    out.cloudUvOffset = {
        output.submission.uniforms.clouds.uvOffsetU,
        output.submission.uniforms.clouds.uvOffsetV,
    };
    out.waterUvOffset = {
        output.submission.uniforms.water.uvOffsetU,
        output.submission.uniforms.water.uvOffsetV,
    };
    out.waterFadeDepth = std::max(0.25f, 1.5f + output.shorelineFoam * 0.5f);
    out.waterReflectivity = output.submission.uniforms.water.reflectivity;
    out.waterRipplePhaseRad = output.submission.uniforms.water.ripplePhaseRad;
    out.waterFogRgb = output.fog.waterFogRgb;
    out.lightningFlash = output.submission.uniforms.weather.lightningFlash;
    out.wind = output.wind.sanitized();
    out.windTimeSec = output.windTimeSec;
    out.viewmodelTransform = computeViewmodelTransform(output.viewmodel);
    if (output.viewmodel.opticsOverlay.has_value() &&
        output.viewmodel.opticsOverlay->active) {
        out.hasActiveOpticOverlay = true;
        out.activeOptic = output.viewmodel.opticsOverlay->kind;
        out.activeOpticIntensity01 = output.viewmodel.opticsOverlay->opacity01;
    }
    return out;
}

bool isAdditiveDrawItem(const DrawQueueItem& item,
                        const VisualMaterialCache& materials) noexcept {
    if (const VisualMaterialEntry* entry = materials.find(item.materialStem)) {
        return entry->tags.isAdditiveBlend();
    }
    return false;
}

void applyWaterUvScrollToBatch(DrawBatch& batch,
                               const std::array<float, 2>& uvOffset) noexcept {
    const float du = std::isfinite(uvOffset[0]) ? uvOffset[0] : 0.0f;
    const float dv = std::isfinite(uvOffset[1]) ? uvOffset[1] : 0.0f;
    for (SceneVertex& v : batch.vertices) {
        v.u += du;
        v.v += dv;
    }
}

void applyFloraWindSwayToBatch(DrawBatch& batch,
                               const WindState& wind,
                               float timeSec,
                               float heightThresholdY,
                               float swayGain) noexcept {
    if (!std::isfinite(timeSec) || !std::isfinite(swayGain) || swayGain == 0.0f) {
        return;
    }
    const WindState w = wind.sanitized();
    if (w.speedMps <= 0.0f) {
        return;
    }
    float minY = 0.0f;
    bool hasFiniteY = false;
    for (const SceneVertex& v : batch.vertices) {
        if (!std::isfinite(v.position.y)) {
            continue;
        }
        if (!hasFiniteY || v.position.y < minY) {
            minY = v.position.y;
            hasFiniteY = true;
        }
    }
    if (!hasFiniteY) {
        return;
    }
    // Anchor local-space meshes at heightThresholdY (unchanged) and elevated
    // world-space flora meshes at their own trunk base so trees on hills do
    // not shear sideways off the terrain.
    const float baseY = (minY > heightThresholdY)
                            ? (minY + heightThresholdY)
                            : heightThresholdY;
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float rad = w.directionDeg * kDegToRad;
    const float dirX = std::sin(rad);
    const float dirZ = std::cos(rad);
    const float amp = w.speedMps * swayGain;
    const float phase = timeSec * (1.2f + w.speedMps * 0.15f);
    for (SceneVertex& v : batch.vertices) {
        if (!std::isfinite(v.position.y) || v.position.y <= baseY) {
            continue;
        }
        const float heightFactor = v.position.y - baseY;
        const float spatial = v.position.x * 0.37f + v.position.z * 0.29f;
        const float wave = std::sin(phase + spatial) * amp * heightFactor;
        v.position.x += dirX * wave;
        v.position.z += dirZ * wave;
    }
}

void applyTodLightingToBatch(DrawBatch& batch,
                             float daylightFactor,
                             float lightningFlash,
                             float minNightAmbient) noexcept {
    const float day = clamp01(daylightFactor);
    const float flash = (std::isfinite(lightningFlash) && lightningFlash > 0.0f)
                            ? std::min(lightningFlash, 1.0f)
                            : 0.0f;
    if (day >= 0.999f && flash <= 0.001f) {
        return;
    }
    const float floorVal = clamp01(minNightAmbient);
    const float baseScale = floorVal + (1.0f - floorVal) * day;
    const float rScale = std::min(1.0f, baseScale + flash * 0.55f);
    const float gScale = std::min(1.0f, baseScale + flash * 0.60f);
    const float bScale = std::min(1.0f, baseScale + flash * 0.72f);
    if (batch.state.vertexColor == VertexColorMode::Ignore) {
        batch.state.vertexColor = VertexColorMode::ModulateRgb;
    } else if (batch.state.vertexColor == VertexColorMode::AlphaOnly) {
        batch.state.vertexColor = VertexColorMode::ModulateRgba;
    }
    for (SceneVertex& v : batch.vertices) {
        v.color[0] = static_cast<std::uint8_t>(
            std::clamp(static_cast<int>(std::lround(v.color[0] * rScale)), 0, 255));
        v.color[1] = static_cast<std::uint8_t>(
            std::clamp(static_cast<int>(std::lround(v.color[1] * gScale)), 0, 255));
        v.color[2] = static_cast<std::uint8_t>(
            std::clamp(static_cast<int>(std::lround(v.color[2] * bScale)), 0, 255));
    }
}

} // namespace pp::visuals
