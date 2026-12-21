#pragma once

// Unified Zone Visual Environment Loader & Scene Orchestrator (M3/M4)
// Ties together weather.sss, Missions.sss, Dinosaurs.sss, Projectiles.sss,
// Equip.sss, stock material tag scripts, skybox *_top.stx FOG-* tables,
// zone .zon TOD/weather flags, TransientFxQueue, and full 6-pass draw batching
// into a single deterministic API ready for runtime rendering and parity tests.

#include "draw_batcher.hpp"
#include "equip_visuals.hpp"
#include "impact_fx.hpp"
#include "model_routing.hpp"
#include "surface_flora.hpp"
#include "texture_routing.hpp"
#include "water_anim.hpp"
#include "weather_sky.hpp"

#include "../assets.hpp"
#include "../core/stock_fog.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp::visuals {

namespace detail {

inline std::string readFileBytesAsString(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

inline std::string findFileCaseInsensitive(const std::filesystem::path& dir,
                                           std::string_view lowerTargetFilename) {
    if (!std::filesystem::is_directory(dir)) {
        return {};
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string lowerName = toLowerAscii(entry.path().filename().string());
        if (lowerName == lowerTargetFilename) {
            return entry.path().string();
        }
    }
    return {};
}

} // namespace detail

// Loads all stock skybox *_top.stx FOG-* tag tables from textureRoot in
// deterministic lowercase-stem order. Returns the number of skyboxes with fog.
inline std::size_t loadSkyboxFogTableFromDirectory(
    const std::filesystem::path& textureRoot,
    std::vector<std::pair<std::string, StockSkyboxFogData>>& outTable,
    bool fogGateEnabled = true) {
    outTable.clear();
    if (!std::filesystem::is_directory(textureRoot)) {
        return 0;
    }

    for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string name = entry.path().filename().string();
        const std::string low = detail::toLowerAscii(name);
        if (low.size() < 8 || low.compare(low.size() - 8, 8, "_top.stx") != 0) {
            continue;
        }
        try {
            Reader reader(entry.path());
            StexTexture tex(reader);
            const StockSkyboxFogData fog = parseStexFogTags(tex, fogGateEnabled);
            if (!fog.hasFog) {
                continue;
            }
            const std::string stem = name.substr(0, name.size() - 8);
            outTable.emplace_back(stem, fog);
        } catch (...) {
            // Skip unreadable or non-STEX files gracefully during directory scan.
        }
    }

    std::sort(outTable.begin(), outTable.end(),
              [](const auto& a, const auto& b) {
                  return detail::toLowerAscii(a.first) < detail::toLowerAscii(b.first);
              });
    return outTable.size();
}

struct VisualAssetPack {
    WeatherProfile weatherProfile{};
    std::vector<MissionTodEntry> missionsTod;
    std::vector<DinoAnimProfile> dinoProfiles;
    ProjectilesVisualTable projectiles{};
    EquipVisualTable equip{};
    VisualMaterialCache materials{};
    std::vector<std::pair<std::string, StockSkyboxFogData>> skyboxFogByStem;

    bool weatherLoaded = false;
    bool missionsLoaded = false;
    bool dinosaursLoaded = false;
    bool projectilesLoaded = false;
    bool equipLoaded = false;
    std::size_t materialScriptsLoaded = 0;
    std::size_t skyboxFogCount = 0;

    [[nodiscard]] bool hasAllScripts() const noexcept {
        return weatherLoaded && missionsLoaded && dinosaursLoaded &&
               projectilesLoaded && equipLoaded;
    }
};

// Loads all stock visual .sss scripts, material tag scripts (5 world + 4 overlay),
// and optional skybox *_top.stx FOG-* tags into a single VisualAssetPack.
inline VisualAssetPack loadVisualAssetPack(const std::filesystem::path& scriptsDir,
                                           const std::filesystem::path& textureRoot = {},
                                           bool includeOverlayMaterials = true) {
    VisualAssetPack pack{};
    if (std::filesystem::is_directory(scriptsDir)) {
        if (const std::string p = detail::findFileCaseInsensitive(scriptsDir, "weather.sss"); !p.empty()) {
            const std::string text = detail::readFileBytesAsString(p);
            if (!text.empty()) {
                pack.weatherProfile = parseWeatherSss(text);
                pack.weatherLoaded = true;
            }
        }
        if (const std::string p = detail::findFileCaseInsensitive(scriptsDir, "missions.sss"); !p.empty()) {
            const std::string text = detail::readFileBytesAsString(p);
            if (!text.empty()) {
                pack.missionsTod = parseMissionsTodTable(text);
                pack.missionsLoaded = !pack.missionsTod.empty();
            }
        }
        if (const std::string p = detail::findFileCaseInsensitive(scriptsDir, "dinosaurs.sss"); !p.empty()) {
            const std::string text = detail::readFileBytesAsString(p);
            if (!text.empty()) {
                pack.dinoProfiles = parseDinosaursAnimProfilesSss(text);
                pack.dinosaursLoaded = !pack.dinoProfiles.empty();
            }
        }
        if (const std::string p = detail::findFileCaseInsensitive(scriptsDir, "projectiles.sss"); !p.empty()) {
            const std::string text = detail::readFileBytesAsString(p);
            if (!text.empty()) {
                pack.projectiles = parseProjectilesVisualSss(text);
                pack.projectilesLoaded = !pack.projectiles.collisionSchemes.empty() || !pack.projectiles.projectiles.empty();
            }
        }
        if (const std::string p = detail::findFileCaseInsensitive(scriptsDir, "equip.sss"); !p.empty()) {
            const std::string text = detail::readFileBytesAsString(p);
            if (!text.empty()) {
                pack.equip = parseEquipVisualSss(text);
                pack.equipLoaded = !pack.equip.entries.empty();
            }
        }
        pack.materialScriptsLoaded =
            loadStockMaterialCacheFromDirectory(scriptsDir, pack.materials, includeOverlayMaterials);
    }

    if (!textureRoot.empty() && std::filesystem::is_directory(textureRoot)) {
        pack.skyboxFogCount =
            loadSkyboxFogTableFromDirectory(textureRoot, pack.skyboxFogByStem, true);
    }
    return pack;
}

struct ZoneVisualReport {
    std::string zoneName;
    std::size_t todSlotCount = 0;
    std::size_t matchedSkyboxFogCount = 0;
    ZoneWeatherFlags weatherFlags{};
    std::string activeWeatherElementName;
    std::int32_t startMinuteOfDay = 720;
    bool startMinuteFromMission = false;
    std::size_t materialCount = 0;
    std::string activeSkyboxStem;
    std::optional<StockRgb8> initialWaterFogRgb;
};

struct ZoneVisualSession {
    VisualRig rig{};
    TransientFxQueue transientFx{};
    EquipVisualRig equip{};
    ClaimPortalVisualState claimPortal{};
    bool claimPortalPresent = false;
    const WeatherProfile* weatherProfile = nullptr;
    const ProjectilesVisualTable* projectiles = nullptr;
    const std::vector<DinoAnimProfile>* dinoProfiles = nullptr;
    const std::vector<MissionTodEntry>* missionsTod = nullptr;
    std::string skyboxBaseName = "sky";
    std::int32_t currentMinuteOfDay = 720;
    double todRemainderMinutes = 0.0;
    ZoneVisualReport report{};
};

namespace detail {

inline std::string resolveSkyboxStemFromFrame(const SkyTodRig& sky,
                                              const SkyTodFrame& frame,
                                              std::string_view fallback) {
    if (frame.hasStockFog && frame.stockFog.selection.matchedPrimarySlot) {
        const std::uint8_t wantSlot = frame.stockFog.selection.primarySlot;
        for (const auto& entry : sky.entries) {
            if (entry.slot.slotIndex == wantSlot && !entry.slot.skyboxStem.empty()) {
                return entry.slot.skyboxStem;
            }
        }
    }
    if (!sky.entries.empty() && !sky.entries.front().slot.skyboxStem.empty()) {
        return sky.entries.front().slot.skyboxStem;
    }
    return std::string(fallback);
}

[[nodiscard]] inline std::int32_t wrapMinuteOfDay(std::int64_t minuteOfDay) noexcept {
    const std::int64_t period = static_cast<std::int64_t>(kStockMinutesPerDay);
    return static_cast<std::int32_t>(((minuteOfDay % period) + period) % period);
}

[[nodiscard]] inline WindState sanitizeWindState(const WindState& wind) noexcept {
    return wind.sanitized();
}

inline std::pair<std::int32_t, bool> resolveMissionMinuteOrFallback(
    const std::vector<MissionTodEntry>* missionsTod,
    std::string_view missionObjectName,
    std::int32_t fallbackMinuteOfDay) {
    const std::int32_t wrappedFallback = wrapMinuteOfDay(fallbackMinuteOfDay);
    if (!missionObjectName.empty() && missionsTod && !missionsTod->empty()) {
        if (findMissionTodByObjectName(*missionsTod, missionObjectName) != nullptr) {
            return {resolveMissionStartMinuteOfDay(
                        *missionsTod, missionObjectName, wrappedFallback),
                    true};
        }
    }
    return {wrappedFallback, false};
}

inline const VisualFrameState& refreshSessionSkyForMinute(
    ZoneVisualSession& session,
    std::int32_t minuteOfDay,
    const WindState& wind = WindState{}) {
    const VisualFrameState& frame =
        session.rig.step(minuteOfDay, 0.0f, sanitizeWindState(wind), 1.0f);
    session.skyboxBaseName = resolveSkyboxStemFromFrame(
        session.rig.sky, frame.sky, session.skyboxBaseName);
    return frame;
}

} // namespace detail

// Initializes a synchronized ZoneVisualSession from a loaded VisualAssetPack,
// parsed zone MapBackground00..04 TOD slots, and ZoneWeatherFlags.
inline ZoneVisualSession initializeZoneVisualSession(
    const VisualAssetPack& pack,
    const std::vector<StockTodSlotSpec>& todSlots,
    const ZoneWeatherFlags& weatherFlags,
    std::string_view zoneName = {},
    std::string_view missionObjectName = {},
    std::int32_t fallbackMinuteOfDay = 720,
    bool preferSnow = false,
    std::size_t transientFxCapacity = 256) {
    ZoneVisualSession session{};
    session.weatherProfile = &pack.weatherProfile;
    session.projectiles = &pack.projectiles;
    session.dinoProfiles = &pack.dinoProfiles;
    session.missionsTod = &pack.missionsTod;
    session.rig.materials = pack.materials;
    session.transientFx = TransientFxQueue(transientFxCapacity);

    // Resolve starting time-of-day from Missions.sss if available.
    const auto [startMinute, fromMission] = detail::resolveMissionMinuteOrFallback(
        session.missionsTod, missionObjectName, fallbackMinuteOfDay);
    session.currentMinuteOfDay = startMinute;

    // Bind zone TOD slots to skybox *_top.stx FOG-* tags.
    session.rig.sky.loadFromZoneSlots(todSlots, pack.skyboxFogByStem);

    // Select permitted weather element (rain/snow) for this zone.
    const WeatherElementSpec* selectedWeather =
        session.rig.selectWeatherFromZone(pack.weatherProfile, weatherFlags, preferSnow);

    // Evaluate initial TOD frame (zero dt) to prime skybox stem & water fog RGB.
    const VisualFrameState& initialFrame =
        detail::refreshSessionSkyForMinute(session, startMinute);

    ZoneVisualReport r{};
    r.zoneName = std::string(zoneName);
    r.todSlotCount = todSlots.size();
    r.matchedSkyboxFogCount = session.rig.sky.entries.size();
    r.weatherFlags = weatherFlags;
    r.activeWeatherElementName = selectedWeather ? selectedWeather->name : std::string{};
    r.startMinuteOfDay = startMinute;
    r.startMinuteFromMission = fromMission;
    r.materialCount = session.rig.materials.size();
    r.activeSkyboxStem = session.skyboxBaseName;
    r.initialWaterFogRgb = initialFrame.sky.waterFogRgb;
    session.report = std::move(r);
    return session;
}

// Loads a .zon file directly from disk, extracts TOD slots and weather flags,
// and returns a primed ZoneVisualSession.
inline ZoneVisualSession loadZoneVisualSessionFromFile(
    const VisualAssetPack& pack,
    const std::filesystem::path& zonePath,
    std::string_view missionObjectName = {},
    std::int32_t fallbackMinuteOfDay = 720,
    bool preferSnow = false,
    std::size_t transientFxCapacity = 256) {
    Reader zr(zonePath);
    const Zone zone(zr);
    const std::vector<StockTodSlotSpec> todSlots = parseZoneTodSlots(zone);
    const std::string rawBytes = detail::readFileBytesAsString(zonePath);
    const ZoneWeatherFlags weatherFlags = parseZoneWeatherFlags(rawBytes);
    return initializeZoneVisualSession(
        pack,
        todSlots,
        weatherFlags,
        zonePath.filename().string(),
        missionObjectName,
        fallbackMinuteOfDay,
        preferSnow,
        transientFxCapacity);
}

// Bridges any StepFrame events emitted during the latest rig step into
// session.transientFx as grounded footprint decals or water ripples.
inline std::size_t emitDinoStepFx(
    ZoneVisualSession& session,
    std::string_view speciesKey,
    const std::array<float, 3>& worldPos,
    float actorYawRad = 0.0f,
    bool inWater = false,
    float waterY = 0.0f,
    float orientationOffsetDeg = 0.0f) {
    std::size_t spawned = 0u;
    for (const DinoTriggeredEvent& ev : session.rig.anim.dinoTriggeredEvents) {
        if (ev.kind != DinoTriggeredEvent::Kind::StepFrame) {
            continue;
        }
        const std::array<float, 3> fxPos = {
            worldPos[0],
            inWater ? waterY : worldPos[1],
            worldPos[2],
        };
        if (session.transientFx.spawnFootprint(
                ev, speciesKey, fxPos, actorYawRad, inWater, orientationOffsetDeg)) {
            ++spawned;
        }
    }
    return spawned;
}

// Bridges weapon fire events into session.transientFx:
//   - Muzzle flash via resolveMuzzleFlashTextureStem (empty for FoamGun).
//   - Verified 11-frame 1.10s RailTrail for railgun (SRailTrail::vtable[24] 0x00464520).
//   - SpecialArc (ShockArc / ShrinkArc) or StasisField (StasisEffect / StasisEffectRing).
// Returns total transient FX entries spawned.
inline std::size_t emitWeaponFireFx(
    ZoneVisualSession& session,
    std::string_view weaponOrProjectileKey,
    const std::array<float, 3>& muzzlePos,
    float yawRad = 0.0f,
    float scale = 1.0f,
    bool spawnTrailOrArc = true,
    float cameraDistance = 0.0f) {
    if (weaponOrProjectileKey.size() >= 5u &&
        (weaponOrProjectileKey[0] == 'f' || weaponOrProjectileKey[0] == 'F') &&
        (weaponOrProjectileKey[1] == 'i' || weaponOrProjectileKey[1] == 'I') &&
        (weaponOrProjectileKey[2] == 'l' || weaponOrProjectileKey[2] == 'L') &&
        (weaponOrProjectileKey[3] == 'e' || weaponOrProjectileKey[3] == 'E') &&
        weaponOrProjectileKey[4] == ';') {
        weaponOrProjectileKey.remove_prefix(5u);
    }
    const std::string normalizedKey =
        detail::toLowerAscii(detail::stripAssetStemAndPrefix(weaponOrProjectileKey));
    const std::string_view lookupKey =
        normalizedKey.empty() ? weaponOrProjectileKey : std::string_view(normalizedKey);

    std::size_t spawned = 0u;
    if (session.transientFx.spawnMuzzleFlash(
            lookupKey, muzzlePos, yawRad, scale, -1.0f, cameraDistance)) {
        ++spawned;
    }
    if (!spawnTrailOrArc) {
        return spawned;
    }

    const bool isRailgun =
        lookupKey == "rail" || lookupKey == "railgun" || lookupKey == "railproj" ||
        lookupKey == "sdwrail" || lookupKey == "v_railgun" ||
        lookupKey == "rail_trail" || lookupKey == "railtrail" ||
        lookupKey == "flash_railgun";
    if (isRailgun) {
        session.transientFx.spawnRailTrail(muzzlePos, yawRad, scale, -1.0f, cameraDistance);
        ++spawned;
        return spawned;
    }

    if (const SpecialWeaponFxAsset* asset = resolveSpecialWeaponFxAsset(lookupKey)) {
        if (asset->kind == SpecialWeaponFxKind::ShockArc ||
            asset->kind == SpecialWeaponFxKind::ShrinkArc ||
            asset->kind == SpecialWeaponFxKind::StasisProjectile ||
            asset->kind == SpecialWeaponFxKind::SonicProjectile) {
            if (session.transientFx.spawnSpecialArc(
                    lookupKey, muzzlePos, yawRad, scale, -1.0f, cameraDistance)) {
                ++spawned;
            }
        } else if (asset->kind == SpecialWeaponFxKind::StasisEffect ||
                   asset->kind == SpecialWeaponFxKind::StasisEffectRing) {
            session.transientFx.spawnStasisField(muzzlePos, yawRad, scale, -1.0f, cameraDistance);
            ++spawned;
        }
    }
    return spawned;
}

// Bridges a projectile collision into session.transientFx using the session's
// bound ProjectilesVisualTable (or an explicit table when provided).
inline std::size_t emitProjectileImpactFx(
    ZoneVisualSession& session,
    std::string_view projectileName,
    ImpactSurfaceKind surface,
    const std::array<float, 3>& hitPos,
    float yawRad = 0.0f,
    bool isStaticGeometry = false,
    float cameraDistance = 0.0f,
    const ProjectilesVisualTable* overrideTable = nullptr,
    float scaleMultiplier = 1.0f) {
    const ProjectilesVisualTable* table = overrideTable ? overrideTable : session.projectiles;
    if (!table) {
        return 0u;
    }
    ImpactFxSpawnDesc desc =
        resolveImpactFx(*table, projectileName, surface, isStaticGeometry);
    if (std::isfinite(scaleMultiplier) && scaleMultiplier > 0.0f &&
        scaleMultiplier != 1.0f) {
        desc.decalScale *= scaleMultiplier;
        desc.trailParticleScale *= scaleMultiplier;
    }
    return session.transientFx.spawnImpact(desc, hitPos, yawRad, cameraDistance);
}

// Convenience overload that classifies water surfaces (0095/0096) and terrain
// STX stems (0001..0029) via surface_flora.hpp.
inline std::size_t emitTerrainProjectileImpactFx(
    ZoneVisualSession& session,
    std::string_view projectileName,
    std::string_view terrainStem,
    const std::array<float, 3>& hitPos,
    float yawRad = 0.0f,
    bool isStaticGeometry = false,
    float cameraDistance = 0.0f,
    const ProjectilesVisualTable* overrideTable = nullptr) {
    const ImpactSurfaceKind surface =
        (classifyWaterSurfaceStem(terrainStem) != WaterSurfaceKind::None)
            ? ImpactSurfaceKind::Water
            : resolveImpactSurfaceFromTerrainStem(terrainStem);
    return emitProjectileImpactFx(
        session, projectileName, surface, hitPos, yawRad, isStaticGeometry,
        cameraDistance, overrideTable);
}

// Triggers a lightning flash on the session's active weather simulation.
inline void triggerSessionLightning(ZoneVisualSession& session,
                                    float intensity = 1.0f) noexcept {
    triggerLightningFlash(session.rig.sky.weather, intensity);
}

// Updates the session's precipitation intensity clamped to [0, 1].
// Effective particle count and loop audio attenuation update on the next step.
inline void setSessionWeatherIntensity(ZoneVisualSession& session,
                                       float precipitation) noexcept {
    if (!std::isfinite(precipitation)) {
        return;
    }
    session.rig.sky.weather.precipitation = std::clamp(precipitation, 0.0f, 1.0f);
}

// Polls for an eligible weather.sss thunder cue on the active weather element
// (respecting HasThunder, activeParticles > 0, and thunderCooldownSec == 0).
// When a cue fires and triggerFlash is true, synchronizes a lightning flash
// and resets the cooldown timer.
inline const ThunderCue* pollSessionThunderCue(
    ZoneVisualSession& session,
    std::size_t cueIndex = 0u,
    bool triggerFlash = true,
    float flashIntensity = 1.0f,
    float cooldownSec = kPlaceholderThunderCooldownSec) noexcept {
    if (!session.weatherProfile) {
        return nullptr;
    }
    const ThunderCue* cue = selectEligibleThunderCue(
        *session.weatherProfile,
        session.rig.sky.weather,
        session.rig.sky.activeWeatherSpec,
        cueIndex);
    if (cue && triggerFlash) {
        triggerLightningFlash(session.rig.sky.weather, flashIntensity, cooldownSec);
    }
    return cue;
}

// Computes planar water reflection parameters for a finalized session submission.
[[nodiscard]] inline WaterReflectionParams evaluateSessionWaterReflection(
    const VisualDrawSubmission& submission,
    float cameraYRaw,
    float cameraCosViewAngle = 1.0f) noexcept {
    return computeWaterReflectionForSubmission(submission, cameraYRaw, cameraCosViewAngle);
}

// Binds a Dinosaurs.sss animation profile from session.dinoProfiles onto
// session.rig.anim (null-safe when session.dinoProfiles is detached or unknown).
// Optionally applies a caller-supplied DinoAnimClipTable extracted from .ssm.
inline const DinoAnimProfile* bindSessionDinoProfile(
    ZoneVisualSession& session,
    std::string_view speciesName,
    const DinoAnimClipTable* overrideClipTable = nullptr) noexcept {
    if (!session.dinoProfiles) {
        return nullptr;
    }
    const DinoAnimProfile* profile = findDinoAnimProfile(*session.dinoProfiles, speciesName);
    if (!profile) {
        return nullptr;
    }
    session.rig.anim.attachDinoProfile(profile, overrideClipTable);
    return profile;
}

// Emits deterministic camera-centered weather particle geometry from a
// finalized session submission's weatherRender state.
[[nodiscard]] inline std::vector<WeatherParticleInstance> generateSessionWeatherParticles(
    const VisualDrawSubmission& submission,
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f},
    std::uint32_t seed = 0x51A7E123u) {
    return generateWeatherParticlesForSubmission(submission, cameraPos, seed);
}

// Computes a deterministic 64-bit FNV-1a parity digest for a finalized
// session submission (frame uniforms, animations, draw queue, flora, weather).
[[nodiscard]] inline VisualSubmissionDigest computeSessionSubmissionDigest(
    const VisualDrawSubmission& submission) noexcept {
    return computeSubmissionDigest(submission);
}

// Re-selects the permitted weather element (rain/snow) for this zone from
// session.weatherProfile and updates session.report.activeWeatherElementName.
// Null-safe when session.weatherProfile is detached.
inline const WeatherElementSpec* selectSessionWeatherElement(
    ZoneVisualSession& session,
    bool preferSnow = false) noexcept {
    if (!session.weatherProfile) {
        session.rig.sky.activeWeatherSpec = nullptr;
        session.report.activeWeatherElementName.clear();
        return nullptr;
    }
    const WeatherElementSpec* selected =
        session.rig.selectWeatherFromZone(*session.weatherProfile, session.report.weatherFlags, preferSnow);
    session.report.activeWeatherElementName = selected ? selected->name : std::string{};
    return selected;
}

// Sets session.currentMinuteOfDay wrapped cleanly into [0..kStockMinutesPerDay-1]
// and clears any accumulated fractional TOD remainder.
inline void setSessionTimeOfDay(ZoneVisualSession& session,
                                std::int32_t minuteOfDay) noexcept {
    session.currentMinuteOfDay = detail::wrapMinuteOfDay(minuteOfDay);
    session.todRemainderMinutes = 0.0;
}

// Returns the exact wrapped time-of-day in [0, kStockMinutesPerDay) including
// any sub-minute fractional remainder accumulated by stepZoneVisualFrame.
[[nodiscard]] inline double sessionTimeOfDayExact(
    const ZoneVisualSession& session) noexcept {
    const double period = static_cast<double>(kStockMinutesPerDay);
    const double rem = std::isfinite(session.todRemainderMinutes) ? session.todRemainderMinutes : 0.0;
    double exact = std::fmod(
        static_cast<double>(session.currentMinuteOfDay) + rem,
        period);
    if (!std::isfinite(exact)) {
        return 0.0;
    }
    if (exact < 0.0) {
        exact += period;
    }
    if (exact >= period) {
        exact = 0.0;
    }
    return exact;
}

// Spawns a transient ground shadow decal (0000 Generic_Shadow.stx) on session.transientFx.
inline void emitSessionGroundShadow(ZoneVisualSession& session,
                                    const std::array<float, 3>& position,
                                    float scale = 1.0f,
                                    float lifeSpanSec = 0.05f,
                                    float cameraDistance = 0.0f) {
    session.transientFx.spawnGroundShadow(position, scale, lifeSpanSec, cameraDistance);
}

// Spawns a transient lens flare overlay (Generic_Flare.stx) on session.transientFx.
inline void emitSessionLensFlare(ZoneVisualSession& session,
                                 const std::array<float, 3>& position,
                                 float scale = 1.0f,
                                 float lifeSpanSec = 0.05f,
                                 float cameraDistance = 0.0f) {
    session.transientFx.spawnLensFlare(position, scale, lifeSpanSec, cameraDistance);
}

// Resolves a dinosaur skin texture stem preferring Dinosaurs.sss skin overrides
// from session.dinoProfiles when present and non-empty, falling back to the stock
// corpus STX resolver (resolveDinoSkinTextureStem, 0101..0169).
[[nodiscard]] inline std::string resolveSessionDinoSkinStem(
    const ZoneVisualSession& session,
    std::string_view speciesName,
    DinoSkinVariant variant = DinoSkinVariant::Male,
    DinoSkinPart part = DinoSkinPart::Primary) {
    if (session.dinoProfiles) {
        if (const DinoAnimProfile* profile = findDinoAnimProfile(*session.dinoProfiles, speciesName)) {
            const std::size_t idx = static_cast<std::size_t>(part);
            if (idx < 3u) {
                const std::string* overrideStem = nullptr;
                switch (variant) {
                case DinoSkinVariant::Female: overrideStem = &profile->skins.femaleSkins[idx]; break;
                case DinoSkinVariant::Corpse: overrideStem = &profile->skins.corpseSkins[idx]; break;
                case DinoSkinVariant::Holo:   overrideStem = &profile->skins.holoSkins[idx]; break;
                case DinoSkinVariant::Male:   overrideStem = &profile->skins.skinGroups[idx]; break;
                }
                if (overrideStem && !overrideStem->empty()) {
                    return *overrideStem;
                }
            }
        }
    }
    return std::string(resolveDinoSkinTextureStem(speciesName, variant, part));
}

// Applies a Missions.sss time-of-day entry to session (null-safe on
// session.missionsTod), updates session.report start metadata, and refreshes
// the skybox stem / initial water fog RGB with a zero-dt evaluation.
// Returns true when missionObjectName matched an entry in session.missionsTod.
inline bool applySessionMissionTod(ZoneVisualSession& session,
                                   std::string_view missionObjectName,
                                   std::int32_t fallbackMinuteOfDay = 720) {
    const auto [targetMinute, matched] = detail::resolveMissionMinuteOrFallback(
        session.missionsTod, missionObjectName, fallbackMinuteOfDay);
    session.currentMinuteOfDay = targetMinute;
    session.todRemainderMinutes = 0.0;
    session.report.startMinuteOfDay = targetMinute;
    session.report.startMinuteFromMission = matched;

    const VisualFrameState& frame =
        detail::refreshSessionSkyForMinute(session, targetMinute);
    session.report.activeSkyboxStem = session.skyboxBaseName;
    session.report.initialWaterFogRgb = frame.sky.waterFogRgb;
    return matched;
}

// Dispatches an equipment command string through session.equip (all 9/9
// Equip.sss visual controllers, preserving mutual-exclusivity and crosshair sync).
inline std::int32_t handleSessionEquipCommand(ZoneVisualSession& session,
                                              std::string_view cmd,
                                              std::string_view arg = {}) {
    return session.equip.handleCommand(cmd, arg);
}

// Activates a claim portal actor on the session (SClaimPortal, vt=0x005C15A8),
// resetting it to WaitingToOpen with the requested model stem.
inline void activateSessionClaimPortal(ZoneVisualSession& session,
                                       std::string_view modelStem = "time portal") noexcept {
    session.claimPortal.reset();
    session.claimPortal.modelStem = modelStem;
    session.claimPortalPresent = true;
}

// Marks the session claim portal's opening animation as completed so the next
// stepSessionClaimPortal() call finalizes and retires it (0x00425727).
inline void completeSessionClaimPortalAnim(ZoneVisualSession& session) noexcept {
    session.claimPortal.notifyAnimCompleted();
}

// Advances the session claim portal state machine (SClaimPortal::vtable[24]
// at 0x00425727) and clears claimPortalPresent once finalized.
inline ClaimPortalStepResult stepSessionClaimPortal(ZoneVisualSession& session) noexcept {
    if (!session.claimPortalPresent) {
        return {};
    }
    const ClaimPortalStepResult res = session.claimPortal.step();
    if (res.shouldFinalizeClaim) {
        session.claimPortalPresent = false;
    }
    return res;
}

// Event-logging dinosaur and weapon animation command bridges forwarding
// through session.rig.anim (preserving monotonic AnimEvent logs).
inline bool transitionSessionDino(ZoneVisualSession& session, DinoAnimState next) {
    return session.rig.anim.transitionDino(next);
}

inline bool fireSessionWeapon(ZoneVisualSession& session) {
    return session.rig.anim.fireWeapon();
}

inline bool reloadSessionWeapon(ZoneVisualSession& session) {
    return session.rig.anim.reloadWeapon();
}

inline bool raiseSessionWeapon(ZoneVisualSession& session) {
    return session.rig.anim.raiseWeapon();
}

inline bool lowerSessionWeapon(ZoneVisualSession& session) {
    return session.rig.anim.lowerWeapon();
}

// Material draw-state and sort-key lookup helpers forwarding through
// session.rig.materials (loaded from the 9 stock material tag .sss scripts).
[[nodiscard]] inline DrawState resolveSessionMaterialDrawState(
    const ZoneVisualSession& session,
    std::string_view materialStem) noexcept {
    return session.rig.resolveMaterialDrawState(materialStem);
}

[[nodiscard]] inline bool isSessionMaterialFogEnabled(
    const ZoneVisualSession& session,
    std::string_view materialStem) noexcept {
    return session.rig.isMaterialFogEnabled(materialStem);
}

[[nodiscard]] inline MaterialSortBucket resolveSessionMaterialSortBucket(
    const ZoneVisualSession& session,
    std::string_view materialStem) noexcept {
    return session.rig.materialSortBucket(materialStem);
}

[[nodiscard]] inline MaterialSortKey resolveSessionMaterialSortKey(
    const ZoneVisualSession& session,
    std::string_view materialStem,
    std::uint16_t materialId = 0) noexcept {
    return session.rig.materialSortKey(materialStem, materialId);
}

// Consumed animation and profile-triggered events drained from session.rig.anim.
struct SessionAnimEventBatch {
    std::vector<AnimEvent> events{};
    std::vector<DinoTriggeredEvent> dinoTriggeredEvents{};

    [[nodiscard]] bool empty() const noexcept {
        return events.empty() && dinoTriggeredEvents.empty();
    }
};

// Drains and clears all queued animation and dinosaur step/death-drop events
// from session.rig.anim so runtime callers can consume each event once.
inline SessionAnimEventBatch drainSessionAnimEvents(ZoneVisualSession& session) {
    SessionAnimEventBatch batch{};
    batch.events = std::move(session.rig.anim.events);
    batch.dinoTriggeredEvents = std::move(session.rig.anim.dinoTriggeredEvents);
    session.rig.anim.clearEvents();
    return batch;
}

// Clears all queued animation and dinosaur triggered events without copying.
inline void clearSessionAnimEvents(ZoneVisualSession& session) noexcept {
    session.rig.anim.clearEvents();
}

// Water plane state helpers forwarding through session.rig.water.
inline void setSessionWaterElevation(ZoneVisualSession& session,
                                     float elevationRaw) noexcept {
    if (!std::isfinite(elevationRaw)) {
        return;
    }
    session.rig.water.elevationRaw = elevationRaw;
}

[[nodiscard]] inline bool isSessionUnderwater(const ZoneVisualSession& session,
                                              float cameraYRaw) noexcept {
    if (!std::isfinite(cameraYRaw) || !std::isfinite(session.rig.water.elevationRaw)) {
        return false;
    }
    return cameraYRaw < session.rig.water.elevationRaw;
}

[[nodiscard]] inline float evaluateSessionShorelineFoam(
    const ZoneVisualSession& session,
    float groundYRaw) noexcept {
    return session.rig.water.shorelineFoamFactor(groundYRaw);
}

// Asset-routing helpers resolving corpus .ssm/.stx assets to their draw state
// using session.rig.materials (loaded from the 9 stock material tag scripts).
[[nodiscard]] inline DrawState resolveSessionModelDrawState(
    const ZoneVisualSession& session,
    std::string_view modelStem) noexcept {
    const ModelVisualRoute route = resolveModelVisualRoute(modelStem);
    return session.rig.resolveMaterialDrawState(route.materialStem);
}

[[nodiscard]] inline DrawState resolveSessionTextureDrawState(
    const ZoneVisualSession& session,
    std::string_view textureName) noexcept {
    const TextureVisualRoute route = resolveTextureVisualRoute(textureName);
    return session.rig.resolveMaterialDrawState(route.materialStem);
}

// Lightweight read-only runtime state snapshot for diagnostics, telemetry, or
// HUD/renderer polling without mutating ZoneVisualSession.
struct SessionRuntimeSnapshot {
    std::int32_t minuteOfDay = 0;
    std::string_view skyboxStem{};
    std::string_view weatherElementName{};
    float precipitation = 0.0f;
    float lightningFlash = 0.0f;
    bool wetSurface = false;
    std::int32_t activeParticles = 0;
    float waterElevationRaw = 0.0f;
    DinoAnimState dinoState = DinoAnimState::Idle;
    WeaponAnimState weaponState = WeaponAnimState::Idle;
    std::size_t transientFxCount = 0;
    OpticsOverlayKind activeOptic = OpticsOverlayKind::None;
    bool claimPortalPresent = false;
    ClaimPortalPhase claimPortalPhase = ClaimPortalPhase::WaitingToOpen;
    std::size_t pendingAnimEvents = 0;
    std::size_t pendingDinoTriggeredEvents = 0;
};

[[nodiscard]] inline SessionRuntimeSnapshot snapshotSessionRuntime(
    const ZoneVisualSession& session) noexcept {
    SessionRuntimeSnapshot snap{};
    snap.minuteOfDay = session.currentMinuteOfDay;
    snap.skyboxStem = session.skyboxBaseName;
    snap.weatherElementName = session.report.activeWeatherElementName;
    snap.precipitation = session.rig.sky.weather.precipitation;
    snap.lightningFlash = session.rig.sky.weather.lightningFlash;
    snap.wetSurface = session.rig.sky.weather.wetSurface;
    snap.activeParticles = session.rig.sky.weather.activeParticles;
    snap.waterElevationRaw = session.rig.water.elevationRaw;
    snap.dinoState = session.rig.anim.dino.current;
    snap.weaponState = session.rig.anim.weapon.current;
    snap.transientFxCount = session.transientFx.size();
    snap.activeOptic = session.equip.activeOptic();
    snap.claimPortalPresent = session.claimPortalPresent;
    snap.claimPortalPhase = session.claimPortal.phase;
    snap.pendingAnimEvents = session.rig.anim.events.size();
    snap.pendingDinoTriggeredEvents = session.rig.anim.dinoTriggeredEvents.size();
    return snap;
}

// Emits footprint decals or water ripples for every pending StepFrame event
// via emitDinoStepFx and removes only the consumed StepFrame entries, leaving
// DeathDrop events intact for audio/physics consumers.
inline std::size_t flushSessionStepEventsToFx(
    ZoneVisualSession& session,
    std::string_view speciesKey,
    const std::array<float, 3>& worldPos,
    float actorYawRad = 0.0f,
    bool inWater = false,
    float waterY = 0.0f,
    float orientationOffsetDeg = 0.0f) {
    const std::size_t spawned = emitDinoStepFx(
        session, speciesKey, worldPos, actorYawRad, inWater, waterY, orientationOffsetDeg);
    auto& events = session.rig.anim.dinoTriggeredEvents;
    events.erase(
        std::remove_if(events.begin(), events.end(), [](const DinoTriggeredEvent& ev) {
            return ev.kind == DinoTriggeredEvent::Kind::StepFrame;
        }),
        events.end());
    return spawned;
}

// Extracts and removes all pending DeathDrop events from dinoTriggeredEvents
// so callers can trigger death-drop cues exactly once.
inline std::vector<DinoTriggeredEvent> consumeSessionDeathDropEvents(
    ZoneVisualSession& session) {
    std::vector<DinoTriggeredEvent> out;
    auto& events = session.rig.anim.dinoTriggeredEvents;
    auto writeIt = events.begin();
    for (auto it = events.begin(); it != events.end(); ++it) {
        if (it->kind == DinoTriggeredEvent::Kind::DeathDrop) {
            out.push_back(*it);
        } else {
            *writeIt++ = *it;
        }
    }
    events.erase(writeIt, events.end());
    return out;
}

// Read-only projectile impact resolver forwarding through the session's bound
// ProjectilesVisualTable (or overrideTable) without mutating transientFx.
[[nodiscard]] inline std::optional<ImpactFxSpawnDesc> resolveSessionProjectileImpactSpec(
    const ZoneVisualSession& session,
    std::string_view projectileName,
    ImpactSurfaceKind surface,
    bool isStaticGeometry = false,
    const ProjectilesVisualTable* overrideTable = nullptr) {
    const ProjectilesVisualTable* table = overrideTable ? overrideTable : session.projectiles;
    if (!table) {
        return std::nullopt;
    }
    return resolveImpactFx(*table, projectileName, surface, isStaticGeometry);
}

// Advances session time-of-day by deltaMinutes (wrapped [0..1439]) and refreshes
// active skybox stem and water fog RGB with zero dt.
inline std::int32_t advanceSessionTimeOfDay(
    ZoneVisualSession& session,
    std::int32_t deltaMinutes,
    const WindState& wind = WindState{}) {
    const std::int32_t wrapped = detail::wrapMinuteOfDay(
        static_cast<std::int64_t>(session.currentMinuteOfDay) +
        static_cast<std::int64_t>(deltaMinutes));
    setSessionTimeOfDay(session, wrapped);
    (void)detail::refreshSessionSkyForMinute(session, session.currentMinuteOfDay, wind);
    return session.currentMinuteOfDay;
}

// Compact summary of a finalized VisualDrawSubmission for diagnostics and
// regression/parity assertions.
struct SessionDrawSummary {
    std::size_t totalItems = 0;
    std::array<std::size_t, kVisualDrawPassCount> passCounts{};
    std::size_t passChanges = 0;
    std::size_t materialChanges = 0;
    std::size_t alphaStateChanges = 0;
    std::size_t blendStateChanges = 0;
    std::size_t depthStateChanges = 0;
    std::size_t cullStateChanges = 0;
    std::size_t addressStateChanges = 0;
    std::size_t fogStateChanges = 0;
    std::size_t lightStateChanges = 0;
    std::size_t floraTotal = 0;
    std::size_t floraVisible = 0;
    std::size_t floraCulled = 0;
    std::size_t floraFloating = 0;
    std::size_t celestialCount = 0;
    std::int32_t activeWeatherParticles = 0;
    bool lightningActive = false;
    float fogStart = 0.0f;
    float fogEnd = 0.0f;
    float waterElevationRaw = 0.0f;

    [[nodiscard]] std::size_t totalRenderStateChanges() const noexcept {
        return alphaStateChanges + blendStateChanges + depthStateChanges +
               cullStateChanges + addressStateChanges + fogStateChanges +
               lightStateChanges;
    }
};

[[nodiscard]] inline SessionDrawSummary summarizeSessionSubmission(
    const VisualDrawSubmission& submission) noexcept {
    SessionDrawSummary s{};
    s.totalItems = submission.stats.totalItems;
    s.passCounts = submission.stats.passCounts;
    s.passChanges = submission.stats.passChanges;
    s.materialChanges = submission.stats.materialChanges;
    s.alphaStateChanges = submission.stats.alphaStateChanges;
    s.blendStateChanges = submission.stats.blendStateChanges;
    s.depthStateChanges = submission.stats.depthStateChanges;
    s.cullStateChanges = submission.stats.cullStateChanges;
    s.addressStateChanges = submission.stats.addressStateChanges;
    s.fogStateChanges = submission.stats.fogStateChanges;
    s.lightStateChanges = submission.stats.lightStateChanges;
    s.floraTotal = submission.floraInstances.size();
    for (const EvaluatedFloraInstance& f : submission.floraInstances) {
        if (f.visible) {
            ++s.floraVisible;
            if (f.floatingOnWater) {
                ++s.floraFloating;
            }
        } else {
            ++s.floraCulled;
        }
    }
    s.celestialCount = submission.celestialDraws.size();
    if (submission.weatherRender.has_value()) {
        s.activeWeatherParticles = submission.weatherRender->activeParticles;
        s.lightningActive = submission.weatherRender->lightningActive;
    } else {
        s.activeWeatherParticles = submission.uniforms.weather.activeParticles;
        s.lightningActive = submission.uniforms.weather.lightningActive;
    }
    s.fogStart = submission.uniforms.fog.start;
    s.fogEnd = submission.uniforms.fog.end;
    s.waterElevationRaw = submission.uniforms.water.elevationRaw;
    return s;
}

// Clears active transient FX without resetting equipment, claim portal, or TOD.
inline void clearSessionTransientFx(ZoneVisualSession& session) noexcept {
    session.transientFx.clear();
}

// Resets dino/weapon animation state machines and event queues while keeping
// any attached Dinosaurs.sss profile and clip table intact.
inline void resetSessionAnimations(ZoneVisualSession& session,
                                   DinoAnimState dinoInit = DinoAnimState::Idle,
                                   WeaponAnimState weaponInit = WeaponAnimState::Idle) {
    session.rig.anim.reset(dinoInit, weaponInit);
}

// Read-only celestial arc evaluation at the session's current minute-of-day.
[[nodiscard]] inline CelestialBodyState evaluateSessionCelestial(
    const ZoneVisualSession& session) noexcept {
    return evaluateCelestialArc(session.currentMinuteOfDay);
}

// Read-only time-of-day lighting evaluation incorporating the session's live
// weather state (sun/ambient/clear colors remain PLACEHOLDER curves).
[[nodiscard]] inline TimeOfDayLighting evaluateSessionLighting(
    const ZoneVisualSession& session,
    std::int32_t todGate = kStockConfigDefaultTodGate) noexcept {
    return evaluateTimeOfDayLighting(
        session.currentMinuteOfDay, &session.rig.sky.weather, todGate);
}

// Read-only renderer-ready weather descriptor built from the session's live
// weather state, active element spec, and optional weatherProfile.
[[nodiscard]] inline WeatherRenderDesc evaluateSessionWeatherRender(
    const ZoneVisualSession& session) noexcept {
    return buildWeatherRenderDesc(
        session.rig.sky.weather, session.rig.sky.activeWeatherSpec, session.weatherProfile);
}

// Quick runtime state queries for HUD, audio, and input gating.
[[nodiscard]] inline bool isSessionWeatherActive(
    const ZoneVisualSession& session) noexcept {
    return session.rig.sky.activeWeatherSpec != nullptr &&
           session.rig.sky.weather.activeParticles > 0;
}

[[nodiscard]] inline bool isSessionWeaponBusy(
    const ZoneVisualSession& session) noexcept {
    return session.rig.anim.weapon.isBusy();
}

[[nodiscard]] inline bool hasSessionActiveOptic(
    const ZoneVisualSession& session) noexcept {
    return session.equip.activeOptic() != OpticsOverlayKind::None;
}

// Read-only optics overlay draw descriptor for the session's active optic.
// Returns std::nullopt when no optic overlay is active or intensity <= 0.
[[nodiscard]] inline std::optional<OpticsOverlayDrawDesc> resolveSessionOpticsOverlay(
    const ZoneVisualSession& session,
    float intensity01 = 1.0f) noexcept {
    const OpticsOverlayKind kind = session.equip.activeOptic();
    if (kind == OpticsOverlayKind::None || !std::isfinite(intensity01) || intensity01 <= 0.0f) {
        return std::nullopt;
    }
    const OpticsOverlayDrawDesc desc = buildOpticsOverlayDraw(kind, intensity01);
    if (!desc.active) {
        return std::nullopt;
    }
    return desc;
}

[[nodiscard]] inline bool isSessionClaimPortalVisible(
    const ZoneVisualSession& session) noexcept {
    return session.claimPortalPresent && session.claimPortal.isVisible();
}

[[nodiscard]] inline std::string_view activeSessionWeatherName(
    const ZoneVisualSession& session) noexcept {
    if (session.rig.sky.activeWeatherSpec == nullptr) {
        return {};
    }
    return session.rig.sky.activeWeatherSpec->name;
}

// Clears transient FX, resets equipment visual controllers, and clears any
// active claim portal state without discarding loaded assets or TOD slots.
inline void resetZoneVisualRuntime(ZoneVisualSession& session) {
    session.transientFx.clear();
    session.equip.reset();
    session.claimPortal.reset();
    session.claimPortalPresent = false;
}

namespace detail {

inline VisualDrawSubmission buildZoneSubmission(
    const ZoneVisualSession& session,
    const VisualFrameState& frame,
    const WeatherRenderDesc& weatherRender,
    float windSpeedMps,
    const std::vector<std::string_view>& extraMaterialStems,
    const std::vector<FloraInstanceDesc>& floraInstances,
    const std::array<float, 3>& cameraPos,
    float opticsIntensity01,
    float claimPortalDistance) {
    const bool hasEquipDrawables =
        session.equip.callBox.beamVisible ||
        session.equip.tsu.active ||
        session.equip.shrinkArc.arcActive ||
        session.equip.activeOptic() != OpticsOverlayKind::None;
    const bool hasPortalDrawable = isSessionClaimPortalVisible(session);

    const float safeWindSpeedMps =
        (std::isfinite(windSpeedMps) && windSpeedMps >= 0.0f) ? windSpeedMps : 0.0f;
    const float safeOpticsIntensity01 =
        std::isfinite(opticsIntensity01) ? std::clamp(opticsIntensity01, 0.0f, 1.0f) : 0.0f;
    const float safeClaimPortalDistance =
        (std::isfinite(claimPortalDistance) && claimPortalDistance >= 0.0f)
            ? claimPortalDistance
            : 0.0f;

    if (!hasEquipDrawables && !hasPortalDrawable) {
        return buildFullSceneBatch(
            frame,
            session.rig.materials,
            session.skyboxBaseName,
            extraMaterialStems,
            floraInstances,
            &weatherRender,
            safeWindSpeedMps,
            &session.transientFx,
            cameraPos);
    }

    RenderDrawBatcher batcher;
    batcher.reserve(kStockSkyboxFaceSuffixes.size() + 8u + extraMaterialStems.size() +
                    floraInstances.size() + session.transientFx.size());

    SceneBatchPopulated populated = populateFullSceneBatch(
        batcher, frame, session.rig.materials, session.skyboxBaseName,
        extraMaterialStems, floraInstances, &weatherRender, safeWindSpeedMps,
        &session.transientFx, cameraPos);
    std::uint32_t meshId = populated.nextMeshId;

    if (hasEquipDrawables) {
        session.equip.submitActiveTo(batcher, session.rig.materials, meshId, 1.0f, safeOpticsIntensity01);
    }

    if (hasPortalDrawable) {
        submitClaimPortal(batcher, session.rig.materials, session.claimPortal,
                          meshId++, safeClaimPortalDistance, 600u);
    }

    VisualDrawSubmission sub = finalizeVisualSubmission(frame, batcher);
    sub.floraInstances = std::move(populated.floraInstances);
    sub.celestialDraws = std::move(populated.celestialDraws);
    sub.weatherRender = weatherRender;
    return sub;
}

} // namespace detail

// Rebuilds the current finalized 6-pass submission without advancing dt,
// weather, water, animations, transient FX, or equipment timers.
[[nodiscard]] inline VisualDrawSubmission buildCurrentZoneVisualFrame(
    const ZoneVisualSession& session,
    const WindState& wind = {},
    const std::vector<std::string_view>& extraMaterialStems = {},
    const std::vector<FloraInstanceDesc>& floraInstances = {},
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f},
    float opticsIntensity01 = 1.0f,
    float claimPortalDistance = 15.0f) {
    const VisualFrameState frame =
        buildVisualFrameState(session.rig.lastFrame.sky, session.rig.water, session.rig.anim);
    WeatherSimulationState weatherState = session.rig.sky.weather;
    weatherState.wind = detail::sanitizeWindState(wind);
    const WeatherRenderDesc weatherRender = buildWeatherRenderDesc(
        weatherState, session.rig.sky.activeWeatherSpec, session.weatherProfile);
    return detail::buildZoneSubmission(
        session, frame, weatherRender, weatherState.wind.speedMps,
        extraMaterialStems, floraInstances, cameraPos,
        opticsIntensity01, claimPortalDistance);
}

// Steps the entire zone visual environment (sky/TOD/clouds/weather, water,
// animations, transient FX, equipment visual rig, and optional claim portal)
// and builds one finalized 6-pass submission.
inline VisualDrawSubmission stepZoneVisualFrame(
    ZoneVisualSession& session,
    float dtSec,
    const WindState& wind,
    const std::vector<std::string_view>& extraMaterialStems = {},
    const std::vector<FloraInstanceDesc>& floraInstances = {},
    float dinoSpeedScale = 1.0f,
    WeatherRenderDesc* outWeatherRender = nullptr,
    float minutesPerSecond = 0.0f,
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f},
    float opticsIntensity01 = 1.0f,
    float claimPortalDistance = 15.0f) {
    const float safeDtSec = (std::isfinite(dtSec) && dtSec > 0.0f) ? dtSec : 0.0f;
    const float safeDinoSpeedScale =
        (std::isfinite(dinoSpeedScale) && dinoSpeedScale >= 0.0f) ? dinoSpeedScale : 0.0f;

    if (!std::isfinite(session.todRemainderMinutes)) {
        session.todRemainderMinutes = 0.0;
    }
    if (safeDtSec > 0.0f && std::isfinite(minutesPerSecond) && minutesPerSecond != 0.0f) {
        const double nextRem = session.todRemainderMinutes +
            static_cast<double>(minutesPerSecond) * static_cast<double>(safeDtSec);
        if (std::isfinite(nextRem)) {
            const double wholeMinutesD = std::trunc(nextRem);
            if (wholeMinutesD != 0.0) {
                const double wrappedWhole =
                    std::fmod(wholeMinutesD, static_cast<double>(pp::kStockMinutesPerDay));
                const std::int64_t deltaMinutes = static_cast<std::int64_t>(wrappedWhole);
                session.todRemainderMinutes = nextRem - wholeMinutesD;
                session.currentMinuteOfDay = detail::wrapMinuteOfDay(
                    static_cast<std::int64_t>(session.currentMinuteOfDay) + deltaMinutes);
            } else {
                session.todRemainderMinutes = nextRem;
            }
        } else {
            session.todRemainderMinutes = 0.0;
        }
    }

    if (safeDtSec > 0.0f) {
        session.transientFx.step(safeDtSec);
        session.equip.step(safeDtSec);
    }

    const WindState safeWind = detail::sanitizeWindState(wind);

    const VisualFrameState& frame =
        session.rig.step(session.currentMinuteOfDay, safeDtSec, safeWind, safeDinoSpeedScale);
    session.skyboxBaseName = detail::resolveSkyboxStemFromFrame(
        session.rig.sky, frame.sky, session.skyboxBaseName);

    const WeatherRenderDesc weatherRender = buildWeatherRenderDesc(
        session.rig.sky.weather, session.rig.sky.activeWeatherSpec, session.weatherProfile);
    if (outWeatherRender) {
        *outWeatherRender = weatherRender;
    }

    return detail::buildZoneSubmission(
        session, frame, weatherRender, safeWind.speedMps,
        extraMaterialStems, floraInstances, cameraPos,
        opticsIntensity01, claimPortalDistance);
}

// Steps ZoneVisualSession deterministically for frameCount frames at dtSec and
// returns a rolling VisualSequenceDigest (and optionally the final submission).
inline VisualSequenceDigest stepZoneVisualSequence(
    ZoneVisualSession& session,
    std::size_t frameCount,
    float dtSec,
    const WindState& wind,
    const std::vector<std::string_view>& extraMaterialStems = {},
    const std::vector<FloraInstanceDesc>& floraInstances = {},
    float dinoSpeedScale = 1.0f,
    float minutesPerSecond = 0.0f,
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f},
    float opticsIntensity01 = 1.0f,
    float claimPortalDistance = 15.0f,
    VisualDrawSubmission* outLastSubmission = nullptr,
    SubmissionInvariantReport* outInvariants = nullptr) {
    if (outInvariants != nullptr) {
        *outInvariants = SubmissionInvariantReport{};
    }
    VisualSequenceDigest seq{};
    for (std::size_t i = 0; i < frameCount; ++i) {
        VisualDrawSubmission sub = stepZoneVisualFrame(
            session, dtSec, wind, extraMaterialStems, floraInstances,
            dinoSpeedScale, nullptr, minutesPerSecond, cameraPos,
            opticsIntensity01, claimPortalDistance);
        if (outInvariants != nullptr) {
            outInvariants->merge(validateVisualSubmission(sub), i);
        }
        seq.append(computeSubmissionDigest(sub));
        if (outLastSubmission != nullptr && i + 1u == frameCount) {
            *outLastSubmission = std::move(sub);
        }
    }
    return seq;
}

struct ZoneAssetAudit {
    std::size_t modelsTotal = 0;
    std::size_t modelsRouted = 0;
    std::size_t modelsUnknown = 0;
    std::size_t modelsMissingMaterial = 0;
    std::size_t texturesTotal = 0;
    std::size_t texturesRouted = 0;
    std::size_t texturesUnknown = 0;
    std::size_t texturesMissingMaterial = 0;

    [[nodiscard]] bool allKnown() const noexcept {
        return modelsUnknown == 0 && texturesUnknown == 0;
    }

    [[nodiscard]] bool allMaterialsResolved() const noexcept {
        return modelsMissingMaterial == 0 && texturesMissingMaterial == 0;
    }
};

// Audits every .ssm model and .stx texture in the provided asset directories
// against the complete corpus routers (model_routing.hpp / texture_routing.hpp).
// When materialCache is supplied, also verifies every routed asset's materialStem
// resolves to an entry in the loaded cache.
inline ZoneAssetAudit auditAssetRouting(const std::filesystem::path& modelRoot,
                                        const std::filesystem::path& textureRoot,
                                        const VisualMaterialCache* materialCache = nullptr) {
    ZoneAssetAudit audit{};
    if (!modelRoot.empty() && std::filesystem::is_directory(modelRoot)) {
        for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
            if (!entry.is_regular_file()) {
                continue;
            }
            const std::string ext = detail::toLowerAscii(entry.path().extension().string());
            if (ext != ".ssm") {
                continue;
            }
            ++audit.modelsTotal;
            const ModelVisualRoute route =
                resolveModelVisualRoute(entry.path().stem().string());
            if (route.category == ModelVisualCategory::Unknown) {
                ++audit.modelsUnknown;
            } else {
                ++audit.modelsRouted;
                if (materialCache != nullptr &&
                    materialCache->find(route.materialStem) == nullptr) {
                    ++audit.modelsMissingMaterial;
                }
            }
        }
    }

    if (!textureRoot.empty() && std::filesystem::is_directory(textureRoot)) {
        for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
            if (!entry.is_regular_file()) {
                continue;
            }
            const std::string ext = detail::toLowerAscii(entry.path().extension().string());
            if (ext != ".stx") {
                continue;
            }
            ++audit.texturesTotal;
            const TextureVisualRoute route =
                resolveTextureVisualRoute(entry.path().filename().string());
            if (route.category == TextureVisualCategory::Unknown) {
                ++audit.texturesUnknown;
            } else {
                ++audit.texturesRouted;
                if (materialCache != nullptr &&
                    materialCache->find(route.materialStem) == nullptr) {
                    ++audit.texturesMissingMaterial;
                }
            }
        }
    }
    return audit;
}

} // namespace pp::visuals
