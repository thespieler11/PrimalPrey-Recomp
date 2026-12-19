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
    const WeatherProfile* weatherProfile = nullptr;
    std::string skyboxBaseName = "sky";
    std::int32_t currentMinuteOfDay = 720;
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
    session.rig.materials = pack.materials;
    session.transientFx = TransientFxQueue(transientFxCapacity);

    // Resolve starting time-of-day from Missions.sss if available.
    const std::int32_t wrappedFallback =
        ((fallbackMinuteOfDay % kStockMinutesPerDay) + kStockMinutesPerDay) % kStockMinutesPerDay;
    std::int32_t startMinute = wrappedFallback;
    bool fromMission = false;
    if (!missionObjectName.empty() && !pack.missionsTod.empty()) {
        if (findMissionTodByObjectName(pack.missionsTod, missionObjectName) != nullptr) {
            startMinute = resolveMissionStartMinuteOfDay(
                pack.missionsTod, missionObjectName, wrappedFallback);
            fromMission = true;
        }
    }
    session.currentMinuteOfDay = startMinute;

    // Bind zone TOD slots to skybox *_top.stx FOG-* tags.
    session.rig.sky.loadFromZoneSlots(todSlots, pack.skyboxFogByStem);

    // Select permitted weather element (rain/snow) for this zone.
    const WeatherElementSpec* selectedWeather =
        session.rig.selectWeatherFromZone(pack.weatherProfile, weatherFlags, preferSnow);

    // Evaluate initial TOD frame (zero dt) to prime skybox stem & water fog RGB.
    const WindState calmWind{};
    const VisualFrameState& initialFrame = session.rig.step(startMinute, 0.0f, calmWind, 1.0f);
    session.skyboxBaseName = detail::resolveSkyboxStemFromFrame(
        session.rig.sky, initialFrame.sky, session.skyboxBaseName);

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

// Steps the entire zone visual environment (sky/TOD/clouds/weather, water,
// animations, and transient FX) and builds one finalized 6-pass submission.
inline VisualDrawSubmission stepZoneVisualFrame(
    ZoneVisualSession& session,
    float dtSec,
    const WindState& wind,
    const std::vector<std::string_view>& extraMaterialStems = {},
    const std::vector<FloraInstanceDesc>& floraInstances = {},
    float dinoSpeedScale = 1.0f,
    WeatherRenderDesc* outWeatherRender = nullptr,
    float minutesPerSecond = 0.0f) {
    if (dtSec > 0.0f && minutesPerSecond != 0.0f) {
        const std::int32_t deltaMinutes =
            static_cast<std::int32_t>(minutesPerSecond * dtSec);
        session.currentMinuteOfDay =
            ((session.currentMinuteOfDay + deltaMinutes) % kStockMinutesPerDay +
             kStockMinutesPerDay) %
            kStockMinutesPerDay;
    }

    if (dtSec > 0.0f) {
        session.transientFx.step(dtSec);
    }

    const VisualFrameState& frame =
        session.rig.step(session.currentMinuteOfDay, dtSec, wind, dinoSpeedScale);
    session.skyboxBaseName = detail::resolveSkyboxStemFromFrame(
        session.rig.sky, frame.sky, session.skyboxBaseName);

    const WeatherRenderDesc weatherRender = buildWeatherRenderDesc(
        session.rig.sky.weather, session.rig.sky.activeWeatherSpec, session.weatherProfile);
    if (outWeatherRender) {
        *outWeatherRender = weatherRender;
    }

    return buildFullSceneBatch(
        frame,
        session.rig.materials,
        session.skyboxBaseName,
        extraMaterialStems,
        floraInstances,
        &weatherRender,
        wind.speedMps,
        &session.transientFx);
}

struct ZoneAssetAudit {
    std::size_t modelsTotal = 0;
    std::size_t modelsRouted = 0;
    std::size_t modelsUnknown = 0;
    std::size_t texturesTotal = 0;
    std::size_t texturesRouted = 0;
    std::size_t texturesUnknown = 0;

    [[nodiscard]] bool allKnown() const noexcept {
        return modelsUnknown == 0 && texturesUnknown == 0;
    }
};

// Audits every .ssm model and .stx texture in the provided asset directories
// against the complete corpus routers (model_routing.hpp / texture_routing.hpp).
inline ZoneAssetAudit auditAssetRouting(const std::filesystem::path& modelRoot,
                                        const std::filesystem::path& textureRoot) {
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
            }
        }
    }
    return audit;
}

} // namespace pp::visuals
