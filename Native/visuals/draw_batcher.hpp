#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "impact_fx.hpp"
#include "surface_flora.hpp"
#include "water_anim.hpp"
#include "weather_sky.hpp"

namespace pp::visuals {

// ---------------------------------------------------------------------------
// Deterministic Render Draw Batcher over VisualFrameState + VisualMaterialCache
// ---------------------------------------------------------------------------

enum class VisualDrawPass : std::uint8_t {
    Sky = 0,             // skybox 5 faces, clouds, celestial bodies
    WorldOpaque = 1,     // terrain & solid opaque meshes (e.g. bark, no_fog)
    WorldAlphaTest = 2,  // cutout/foliage meshes (e.g. todite, branches)
    Water = 3,           // water plane & reflections
    WorldAlphaBlend = 4, // translucent meshes & weather particles (e.g. alpha)
    Overlay = 5,         // depth-disabled HUD/overlay draws (e.g. crosshair_*, tsu)
};

inline constexpr std::size_t kVisualDrawPassCount = 6;

inline constexpr const char* visualDrawPassName(VisualDrawPass pass) noexcept {
    switch (pass) {
    case VisualDrawPass::Sky:
        return "Sky";
    case VisualDrawPass::WorldOpaque:
        return "WorldOpaque";
    case VisualDrawPass::WorldAlphaTest:
        return "WorldAlphaTest";
    case VisualDrawPass::Water:
        return "Water";
    case VisualDrawPass::WorldAlphaBlend:
        return "WorldAlphaBlend";
    case VisualDrawPass::Overlay:
        return "Overlay";
    }
    return "WorldOpaque";
}

inline constexpr std::size_t visualDrawPassIndex(VisualDrawPass pass) noexcept {
    const auto idx = static_cast<std::size_t>(pass);
    return idx < kVisualDrawPassCount ? idx : 1;
}

inline constexpr VisualDrawPass passForMaterialBucket(MaterialSortBucket bucket) noexcept {
    switch (bucket) {
    case MaterialSortBucket::Opaque:
        return VisualDrawPass::WorldOpaque;
    case MaterialSortBucket::AlphaTest:
        return VisualDrawPass::WorldAlphaTest;
    case MaterialSortBucket::AlphaBlend:
        return VisualDrawPass::WorldAlphaBlend;
    case MaterialSortBucket::Overlay:
        return VisualDrawPass::Overlay;
    }
    return VisualDrawPass::WorldOpaque;
}

inline constexpr bool isBackToFrontPass(VisualDrawPass pass) noexcept {
    return pass == VisualDrawPass::Water || pass == VisualDrawPass::WorldAlphaBlend;
}

struct DrawQueueItem {
    VisualDrawPass pass = VisualDrawPass::WorldOpaque;
    MaterialSortKey sortKey{};
    DrawState drawState{};
    std::string materialStem;
    std::uint32_t meshId = 0;
    std::uint16_t materialId = 0;
    float cameraDistance = 0.0f;
    bool fogEnabled = true;
    std::uint8_t blendModeCode = 0;
    std::uint8_t alphaFuncCode = 4; // Greater
    std::uint8_t zFuncCode = 3;     // LessEqual
    bool lightEnabled = true;
};

struct DrawQueueRange {
    VisualDrawPass pass = VisualDrawPass::WorldOpaque;
    std::size_t offset = 0;
    std::size_t count = 0;
};

struct DrawStateDiff {
    bool passChanged = false;
    bool alphaChanged = false;
    bool blendChanged = false;
    bool depthChanged = false;
    bool cullChanged = false;
    bool addressChanged = false;
    bool fogChanged = false;
    bool lightChanged = false;
    bool materialChanged = false;

    bool anyRenderStateChanged() const noexcept {
        return alphaChanged || blendChanged || depthChanged || cullChanged ||
               addressChanged || fogChanged || lightChanged;
    }
};

inline DrawStateDiff initialDrawStateDiff() noexcept {
    return DrawStateDiff{true, true, true, true, true, true, true, true, true};
}

inline DrawStateDiff computeDrawStateDiff(const DrawQueueItem& prev,
                                          const DrawQueueItem& next) noexcept {
    DrawStateDiff diff{};
    diff.passChanged = next.pass != prev.pass;
    diff.alphaChanged = next.drawState.alpha != prev.drawState.alpha ||
                        next.alphaFuncCode != prev.alphaFuncCode ||
                        next.drawState.alphaReference != prev.drawState.alphaReference;
    diff.blendChanged = next.blendModeCode != prev.blendModeCode;
    diff.depthChanged = next.drawState.depth != prev.drawState.depth ||
                        next.zFuncCode != prev.zFuncCode;
    diff.cullChanged = next.drawState.cull != prev.drawState.cull;
    diff.addressChanged = next.drawState.addressU != prev.drawState.addressU ||
                          next.drawState.addressV != prev.drawState.addressV ||
                          next.drawState.filter != prev.drawState.filter;
    diff.fogChanged = next.fogEnabled != prev.fogEnabled;
    diff.lightChanged = next.lightEnabled != prev.lightEnabled;
    diff.materialChanged = next.sortKey.value != prev.sortKey.value ||
                           next.drawState.vertexColor != prev.drawState.vertexColor ||
                           diff.fogChanged || diff.lightChanged ||
                           diff.blendChanged || diff.alphaChanged ||
                           diff.depthChanged || diff.addressChanged ||
                           diff.cullChanged;
    return diff;
}

struct PassStateStats {
    std::size_t drawCount = 0;
    std::size_t materialChanges = 0;
    std::size_t alphaChanges = 0;
    std::size_t blendChanges = 0;
    std::size_t depthChanges = 0;
    std::size_t cullChanges = 0;
    std::size_t addressChanges = 0;
    std::size_t fogChanges = 0;
    std::size_t lightChanges = 0;

    [[nodiscard]] std::size_t totalRenderStateChanges() const noexcept {
        return alphaChanges + blendChanges + depthChanges + cullChanges +
               addressChanges + fogChanges + lightChanges;
    }
};

struct DrawBatchStats {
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
    std::array<PassStateStats, kVisualDrawPassCount> perPass{};

    [[nodiscard]] std::size_t totalRenderStateChanges() const noexcept {
        return alphaStateChanges + blendStateChanges + depthStateChanges +
               cullStateChanges + addressStateChanges + fogStateChanges +
               lightStateChanges;
    }
};

namespace detail {

[[nodiscard]] inline DrawBatchStats computeDrawBatchStats(
    const std::vector<DrawQueueItem>& items) noexcept {
    DrawBatchStats stats{};
    stats.totalItems = items.size();
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        const std::size_t passIdx = static_cast<std::size_t>(item.pass);
        if (passIdx >= kVisualDrawPassCount) {
            continue;
        }
        ++stats.passCounts[passIdx];
        auto& pstats = stats.perPass[passIdx];
        ++pstats.drawCount;

        const DrawStateDiff diff = (i == 0)
            ? initialDrawStateDiff()
            : computeDrawStateDiff(items[i - 1], item);

        if (diff.passChanged) {
            ++stats.passChanges;
        }
        if (diff.materialChanged || diff.passChanged) {
            ++pstats.materialChanges;
        }
        if (diff.materialChanged) {
            ++stats.materialChanges;
        }
        if (diff.alphaChanged || diff.passChanged) {
            ++pstats.alphaChanges;
        }
        if (diff.alphaChanged) {
            ++stats.alphaStateChanges;
        }
        if (diff.blendChanged || diff.passChanged) {
            ++pstats.blendChanges;
        }
        if (diff.blendChanged) {
            ++stats.blendStateChanges;
        }
        if (diff.depthChanged || diff.passChanged) {
            ++pstats.depthChanges;
        }
        if (diff.depthChanged) {
            ++stats.depthStateChanges;
        }
        if (diff.cullChanged || diff.passChanged) {
            ++pstats.cullChanges;
        }
        if (diff.cullChanged) {
            ++stats.cullStateChanges;
        }
        if (diff.addressChanged || diff.passChanged) {
            ++pstats.addressChanges;
        }
        if (diff.addressChanged) {
            ++stats.addressStateChanges;
        }
        if (diff.fogChanged || diff.passChanged) {
            ++pstats.fogChanges;
        }
        if (diff.fogChanged) {
            ++stats.fogStateChanges;
        }
        if (diff.lightChanged || diff.passChanged) {
            ++pstats.lightChanges;
        }
        if (diff.lightChanged) {
            ++stats.lightStateChanges;
        }
    }
    return stats;
}

[[nodiscard]] inline bool drawBatchStatsDiffsEqual(const DrawBatchStats& a,
                                                   const DrawBatchStats& b) noexcept {
    if (a.totalItems != b.totalItems ||
        a.passChanges != b.passChanges ||
        a.materialChanges != b.materialChanges ||
        a.alphaStateChanges != b.alphaStateChanges ||
        a.blendStateChanges != b.blendStateChanges ||
        a.depthStateChanges != b.depthStateChanges ||
        a.cullStateChanges != b.cullStateChanges ||
        a.addressStateChanges != b.addressStateChanges ||
        a.fogStateChanges != b.fogStateChanges ||
        a.lightStateChanges != b.lightStateChanges) {
        return false;
    }
    for (std::size_t p = 0; p < kVisualDrawPassCount; ++p) {
        if (a.passCounts[p] != b.passCounts[p]) {
            return false;
        }
        const PassStateStats& pa = a.perPass[p];
        const PassStateStats& pb = b.perPass[p];
        if (pa.drawCount != pb.drawCount ||
            pa.materialChanges != pb.materialChanges ||
            pa.alphaChanges != pb.alphaChanges ||
            pa.blendChanges != pb.blendChanges ||
            pa.depthChanges != pb.depthChanges ||
            pa.cullChanges != pb.cullChanges ||
            pa.addressChanges != pb.addressChanges ||
            pa.fogChanges != pb.fogChanges ||
            pa.lightChanges != pb.lightChanges) {
            return false;
        }
    }
    return true;
}

inline bool drawItemPrecedes(const DrawQueueItem& a, const DrawQueueItem& b) noexcept {
    if (a.pass != b.pass) {
        return static_cast<std::uint8_t>(a.pass) < static_cast<std::uint8_t>(b.pass);
    }
    if (isBackToFrontPass(a.pass)) {
        if (a.cameraDistance != b.cameraDistance) {
            return a.cameraDistance > b.cameraDistance;
        }
        if (a.sortKey.value != b.sortKey.value) {
            return a.sortKey.value < b.sortKey.value;
        }
        return a.meshId < b.meshId;
    }
    if (a.sortKey.value != b.sortKey.value) {
        return a.sortKey.value < b.sortKey.value;
    }
    if (a.cameraDistance != b.cameraDistance) {
        return a.cameraDistance < b.cameraDistance;
    }
    return a.meshId < b.meshId;
}

} // namespace detail

// Lightweight draw queue batcher that resolves material stems against
// VisualMaterialCache and sorts items deterministically into verified
// sky -> opaque -> alpha-test -> water -> alpha-blend -> overlay pass order.
struct RenderDrawBatcher {
    std::vector<DrawQueueItem> items;

    void clear() noexcept {
        items.clear();
    }

    void reserve(std::size_t count) {
        items.reserve(count);
    }

    bool empty() const noexcept {
        return items.empty();
    }

    std::size_t size() const noexcept {
        return items.size();
    }

    void submit(VisualDrawPass pass,
                const VisualMaterialCache& cache,
                std::string_view materialStem,
                std::uint32_t meshId,
                std::uint16_t materialId = 0,
                float cameraDistance = 0.0f) {
        DrawQueueItem item{};
        item.pass = pass;
        item.materialStem = VisualMaterialCache::normalizeStem(materialStem);
        item.meshId = meshId;
        item.materialId = materialId;
        item.cameraDistance =
            (std::isfinite(cameraDistance) && cameraDistance >= 0.0f) ? cameraDistance : 0.0f;
        item.sortKey = cache.computeSortKey(item.materialStem, materialId);
        item.drawState = cache.drawStateOrDefault(item.materialStem);
        item.fogEnabled = cache.isFogEnabled(item.materialStem);
        if (const auto* entry = cache.find(item.materialStem)) {
            item.blendModeCode = entry->tags.blendModeCode();
            item.alphaFuncCode = entry->tags.alphaFuncCode();
            item.zFuncCode = entry->tags.zFuncCode();
            item.lightEnabled = entry->tags.lightEnabled;
        } else {
            const VisualMaterialTags defaults{};
            item.blendModeCode = defaults.blendModeCode();
            item.alphaFuncCode = defaults.alphaFuncCode();
            item.zFuncCode = defaults.zFuncCode();
            item.lightEnabled = defaults.lightEnabled;
        }
        items.push_back(std::move(item));
    }

    void submitAuto(const VisualMaterialCache& cache,
                    std::string_view materialStem,
                    std::uint32_t meshId,
                    std::uint16_t materialId = 0,
                    float cameraDistance = 0.0f) {
        const VisualDrawPass pass = passForMaterialBucket(cache.sortBucket(materialStem));
        submit(pass, cache, materialStem, meshId, materialId, cameraDistance);
    }

    void sort() {
        std::sort(items.begin(), items.end(), detail::drawItemPrecedes);
    }

    std::array<DrawQueueRange, kVisualDrawPassCount> passRanges() const noexcept {
        std::array<DrawQueueRange, kVisualDrawPassCount> ranges{};
        for (std::size_t i = 0; i < kVisualDrawPassCount; ++i) {
            ranges[i].pass = static_cast<VisualDrawPass>(i);
        }
        std::size_t i = 0;
        while (i < items.size()) {
            const VisualDrawPass pass = items[i].pass;
            const std::size_t idx = static_cast<std::size_t>(pass);
            const std::size_t start = i;
            while (i < items.size() && items[i].pass == pass) {
                ++i;
            }
            if (idx < kVisualDrawPassCount && ranges[idx].count == 0) {
                ranges[idx].offset = start;
                ranges[idx].count = i - start;
            }
        }
        return ranges;
    }

    DrawBatchStats computeStats() const noexcept {
        return detail::computeDrawBatchStats(items);
    }
};

// ---------------------------------------------------------------------------
// Explicit Per-Frame Renderer Uniform Bindings (zero-coupling consumption)
// ---------------------------------------------------------------------------

struct FogUniforms {
    bool enabled = false;
    bool hasStockFog = false;
    std::array<float, 3> colorRgb{
        static_cast<float>(kStockFallbackClearColorRgb[0]) / 255.0f,
        static_cast<float>(kStockFallbackClearColorRgb[1]) / 255.0f,
        static_cast<float>(kStockFallbackClearColorRgb[2]) / 255.0f,
    };
    std::uint32_t packedRgb = 0u;
    float start = 0.0f;
    float end = 0.0f;
    float baseStartScaled = 0.0f;
    float effectiveStartScaled = 0.0f;
    float endScaled = 0.0f;
    std::array<float, 3> waterFogRgb{19.0f / 255.0f, 17.0f / 255.0f, 35.0f / 255.0f};
};

struct LightingUniforms {
    std::int32_t minuteOfDay = 720;
    std::int32_t todGate = kStockConfigDefaultTodGate;
    std::array<float, 3> sunDirection{0.0f, 1.0f, 0.0f};
    std::array<float, 3> sunColor{1.0f, 1.0f, 1.0f};
    std::array<float, 3> ambientColor{0.35f, 0.35f, 0.40f};
    std::array<float, 3> clearColor{
        static_cast<float>(kStockFallbackClearColorRgb[0]) / 255.0f,
        static_cast<float>(kStockFallbackClearColorRgb[1]) / 255.0f,
        static_cast<float>(kStockFallbackClearColorRgb[2]) / 255.0f,
    };
    float sunElevationRad = kPiF * 0.5f;
    float sunAzimuthRad = 0.0f;
    std::array<float, 3> moonDirection{0.0f, -1.0f, 0.0f};
    float moonElevationRad = -kPiF * 0.5f;
    float daylightFactor = 1.0f;
    bool sunVisible = true;
    bool moonVisible = false;
};

struct CloudUniforms {
    float altitude = 0.0f;
    float uvOffsetU = 0.0f;
    float uvOffsetV = 0.0f;
};

struct WaterUniforms {
    float elevationRaw = 0.0f;
    float uvOffsetU = 0.0f;
    float uvOffsetV = 0.0f;
    float ripplePhaseRad = 0.0f;
    float rippleAmplitude = 0.04f;      // PLACEHOLDER: pending original binary parity
    float shorelineFoamWidthRaw = 0.5f; // PLACEHOLDER: pending original binary parity
    float reflectivity = 0.45f;         // PLACEHOLDER: pending original binary parity
    std::array<float, 3> waterFogRgb{19.0f / 255.0f, 17.0f / 255.0f, 35.0f / 255.0f};
};

struct WeatherUniforms {
    std::int32_t activeParticles = 0;
    std::int32_t loopVolumeDb100 = -10000;
    float lightningFlash = 0.0f;
    bool wetSurface = false;
    bool lightningActive = false;
};

struct VisualFrameUniforms {
    FogUniforms fog{};
    LightingUniforms lighting{};
    CloudUniforms clouds{};
    WaterUniforms water{};
    WeatherUniforms weather{};
};

inline VisualFrameUniforms extractFrameUniforms(const VisualFrameState& frame) noexcept {
    VisualFrameUniforms out{};

    out.fog.hasStockFog = frame.sky.hasStockFog;
    out.fog.enabled = frame.sky.hasStockFog && frame.sky.stockFog.fogConfigured;
    out.fog.colorRgb = frame.sky.lighting.clearColor;
    if (frame.sky.stockFog.fogConfigured) {
        out.fog.packedRgb = frame.sky.stockFog.packedRgb;
        out.fog.start = frame.sky.stockFog.fog.start;
        out.fog.end = frame.sky.stockFog.fog.end;
        out.fog.baseStartScaled = frame.sky.stockFog.baseStartScaled;
        out.fog.effectiveStartScaled = frame.sky.stockFog.effectiveStartScaled;
        out.fog.endScaled = frame.sky.stockFog.endScaled;
    }
    if (frame.sky.waterFogRgb.has_value()) {
        const auto& w = *frame.sky.waterFogRgb;
        out.fog.waterFogRgb = {
            static_cast<float>(w[0]) / 255.0f,
            static_cast<float>(w[1]) / 255.0f,
            static_cast<float>(w[2]) / 255.0f,
        };
    } else {
        out.fog.waterFogRgb = frame.water.waterFogRgb;
    }

    out.lighting.minuteOfDay = frame.sky.lighting.minuteOfDay;
    out.lighting.todGate = frame.sky.lighting.todGate;
    out.lighting.sunDirection = frame.sky.lighting.sunDirection;
    out.lighting.sunColor = frame.sky.lighting.sunColor;
    out.lighting.ambientColor = frame.sky.lighting.ambientColor;
    out.lighting.clearColor = frame.sky.lighting.clearColor;
    out.lighting.sunElevationRad = frame.sky.lighting.sunElevationRad;
    out.lighting.sunAzimuthRad = frame.sky.lighting.sunAzimuthRad;
    out.lighting.moonDirection = frame.sky.celestial.moonDirection;
    out.lighting.moonElevationRad = frame.sky.celestial.moonElevationRad;
    out.lighting.daylightFactor = frame.sky.celestial.daylightFactor;
    out.lighting.sunVisible = frame.sky.celestial.sunVisible;
    out.lighting.moonVisible = frame.sky.celestial.moonVisible;

    out.clouds.altitude = frame.sky.cloudAltitude;
    out.clouds.uvOffsetU = frame.sky.cloudUvOffsetU;
    out.clouds.uvOffsetV = frame.sky.cloudUvOffsetV;

    out.water.elevationRaw = frame.water.elevationRaw;
    out.water.uvOffsetU = frame.water.uvOffsetU;
    out.water.uvOffsetV = frame.water.uvOffsetV;
    out.water.ripplePhaseRad = frame.water.ripplePhaseRad;
    out.water.rippleAmplitude = frame.water.rippleAmplitude;
    out.water.shorelineFoamWidthRaw = frame.water.shorelineFoamWidthRaw;
    out.water.reflectivity = frame.water.reflectivity;
    out.water.waterFogRgb = frame.water.waterFogRgb;

    out.weather.activeParticles = frame.sky.activeParticles;
    out.weather.loopVolumeDb100 = frame.sky.weatherLoopVolumeDb100;
    out.weather.lightningFlash = frame.sky.lightningFlash;
    out.weather.wetSurface = frame.sky.wetSurface;
    out.weather.lightningActive = (frame.sky.lightningFlash > 0.0f);

    return out;
}

struct FloraInstanceDesc {
    std::string_view modelStem;    // e.g. "Lilly_pad.SSM", "Lilly_Blossom.SSM", "conifer.SSM"
    std::string_view materialStem; // e.g. "branches", "alpha", "todite"
    std::uint32_t meshId = 0;
    std::uint16_t materialId = 0;
    float cameraDistanceRaw = 0.0f;
    float groundYRaw = 0.0f;
    float candidateWaterRaw = 0.0f;
    std::uint8_t surfaceCode = kVegetationSurfaceCodeTerrain;
};

struct EvaluatedFloraInstance {
    std::uint32_t meshId = 0;
    float renderYRaw = 0.0f;
    float waveBobOffsetRaw = 0.0f; // PLACEHOLDER: pending original binary parity
    float windSwayOffset = 0.0f;   // PLACEHOLDER: pending original binary parity
    float billboardAlpha = 1.0f;
    float shorelineFoam = 0.0f;
    bool visible = true;
    bool floatingOnWater = false;

    float effectiveRenderYRaw() const noexcept {
        const double sum = static_cast<double>(renderYRaw) + static_cast<double>(waveBobOffsetRaw);
        if (!std::isfinite(sum)) {
            return 0.0f;
        }
        constexpr double kMaxF = static_cast<double>(std::numeric_limits<float>::max());
        return static_cast<float>(std::clamp(sum, -kMaxF, kMaxF));
    }
};

// Evaluates vegetation LOD cutoff, billboard fade alpha, ClipToWater shoreline
// clearance, wave bobbing, and wind sway for a flora instance, submitting visible
// instances into batcher. Floating water plants submerged on water cells are routed
// into VisualDrawPass::Water so they sort back-to-front with the water plane; other
// flora uses submitAuto.
inline EvaluatedFloraInstance evaluateAndSubmitFloraInstance(
    RenderDrawBatcher& batcher,
    const VisualFrameState& frame,
    const VisualMaterialCache& cache,
    const FloraInstanceDesc& desc,
    float windSpeedMps = 0.0f) {
    EvaluatedFloraInstance out{};
    out.meshId = desc.meshId;
    const float safeGroundYRaw = std::isfinite(desc.groundYRaw) ? desc.groundYRaw : 0.0f;
    out.renderYRaw = safeGroundYRaw;

    if (!isWithinVegetationLodDistance(desc.cameraDistanceRaw)) {
        out.visible = false;
        out.billboardAlpha = 0.0f;
        return out;
    }

    out.billboardAlpha = evaluateVegetationBillboardAlpha(desc.cameraDistanceRaw);
    if (out.billboardAlpha <= 0.0f) {
        out.visible = false;
        return out;
    }

    // PLACEHOLDER: pending original binary parity (per-instance phase & wind sway gain).
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    const float safeRipplePhase =
        std::isfinite(frame.water.ripplePhaseRad) ? frame.water.ripplePhaseRad : 0.0f;
    const float safeRippleAmplitude =
        (std::isfinite(frame.water.rippleAmplitude) && frame.water.rippleAmplitude >= 0.0f)
            ? frame.water.rippleAmplitude
            : 0.0f;
    const double wrappedRipple = std::fmod(static_cast<double>(safeRipplePhase), kTwoPi);
    const double wrappedMesh =
        std::fmod(static_cast<double>(desc.meshId) * 0.73, kTwoPi);
    const double instancePhase = wrappedRipple + wrappedMesh;
    const double sinPhase = std::sin(instancePhase);
    const double clampedWind =
        (std::isfinite(windSpeedMps) && windSpeedMps > 0.0f)
            ? static_cast<double>(windSpeedMps)
            : 0.0;
    const double windSwayD = sinPhase * clampedWind * 0.015;
    out.windSwayOffset = std::isfinite(windSwayD) ? static_cast<float>(windSwayD) : 0.0f;
    if (!std::isfinite(out.windSwayOffset)) {
        out.windSwayOffset = 0.0f;
    }

    const std::string_view resolvedMaterialStem = [&]() -> std::string_view {
        if (!desc.materialStem.empty()) {
            return desc.materialStem;
        }
        if (const FloraAssetRule* rule = resolveFloraAssetRule(desc.modelStem)) {
            return floraMaterialTagStem(rule->renderClass);
        }
        return "branches";
    }();

    const FloraAssetRule* floraRule = resolveFloraAssetRule(desc.modelStem);
    const bool treatAsFloating =
        isFloatingWaterPlantStem(desc.modelStem) || (floraRule && floraRule->isFloating);

    if (treatAsFloating) {
        WaterSurfaceState waterState{};
        waterState.elevationRaw =
            std::isfinite(frame.water.elevationRaw) ? frame.water.elevationRaw : 0.0f;
        waterState.shorelineFoamWidthRaw =
            (std::isfinite(frame.water.shorelineFoamWidthRaw) &&
             frame.water.shorelineFoamWidthRaw > 0.0f)
                ? frame.water.shorelineFoamWidthRaw
                : 0.5f;
        waterState.ripplePhaseRad = safeRipplePhase;
        waterState.rippleAmplitude = safeRippleAmplitude;
        const FloatingFloraPlacement placement = evaluateFloatingWaterPlacement(
            waterState, safeGroundYRaw, desc.candidateWaterRaw, desc.surfaceCode);
        out.renderYRaw = placement.renderYRaw;
        out.shorelineFoam = placement.shorelineFoam;
        out.floatingOnWater = placement.usesWaterSurface && placement.submerged;
        if (out.floatingOnWater) {
            const double waveBobD = sinPhase * static_cast<double>(safeRippleAmplitude);
            out.waveBobOffsetRaw = std::isfinite(waveBobD) ? static_cast<float>(waveBobD) : 0.0f;
            if (!std::isfinite(out.waveBobOffsetRaw)) {
                out.waveBobOffsetRaw = 0.0f;
            }
            batcher.submit(VisualDrawPass::Water, cache, resolvedMaterialStem,
                           desc.meshId, desc.materialId, desc.cameraDistanceRaw);
            return out;
        }
    }

    batcher.submitAuto(cache, resolvedMaterialStem, desc.meshId, desc.materialId, desc.cameraDistanceRaw);
    return out;
}

// Submits a corpus flora/aquatic stem by resolving its stock FloraAssetRule
// (bark/branches/todite/alpha material tag and floating flag). Floating water
// plants are routed to VisualDrawPass::Water; all other flora uses submitAuto.
// Returns the matched FloraAssetRule, or nullptr if stemOrPath fell back to "branches".
inline const FloraAssetRule* submitFloraByAssetRule(
    RenderDrawBatcher& batcher,
    const VisualMaterialCache& cache,
    std::string_view stemOrPath,
    std::uint32_t meshId,
    std::uint16_t materialId = 0,
    float cameraDistance = 0.0f) {
    const FloraAssetRule* rule = resolveFloraAssetRule(stemOrPath);
    if (!rule) {
        batcher.submitAuto(cache, "branches", meshId, materialId, cameraDistance);
        return nullptr;
    }
    const std::string_view matStem = floraMaterialTagStem(rule->renderClass);
    if (rule->isFloating) {
        batcher.submit(VisualDrawPass::Water, cache, matStem, meshId, materialId, cameraDistance);
    } else {
        batcher.submitAuto(cache, matStem, meshId, materialId, cameraDistance);
    }
    return rule;
}

// Submits a water surface texture stem ("water" / "swamp_water", including archive
// prefixes like "0096-water.stx") into VisualDrawPass::Water using "alpha".
// Returns WaterSurfaceKind::None without submitting if the stem is not a water surface.
inline WaterSurfaceKind submitWaterSurfaceByStem(
    RenderDrawBatcher& batcher,
    const VisualMaterialCache& cache,
    std::string_view stemOrPath,
    std::uint32_t meshId,
    std::uint16_t materialId = 0,
    float cameraDistance = 0.0f) {
    const WaterSurfaceKind kind = classifyWaterSurfaceStem(stemOrPath);
    if (kind != WaterSurfaceKind::None) {
        batcher.submit(VisualDrawPass::Water, cache, "alpha", meshId, materialId, cameraDistance);
    }
    return kind;
}

// Submits a stock particle sprite by stem or alias (e.g. "Rain01", "shock",
// "railgun", "splash", "0047-Blood.stx") using resolveParticleTextureStem.
// Water uses "alpha" in Water pass; all other particles (including energy
// particles Electron/Rail/Shrink/Sonic) use "alpha" in WorldAlphaBlend,
// matching texture_routing.hpp and corpus alpha.sss (TXT-RSFog="No" plus
// TXT-RSAlphaBlend="Yes", TXT-RSZWrite="No", TXT-RSCull="None").
// PLACEHOLDER: pending original binary parity for per-draw energy particle blend overrides.
// Returns the resolved particle texture stem (empty if nothing was submitted).
inline std::string_view submitParticleByKey(
    RenderDrawBatcher& batcher,
    const VisualMaterialCache& cache,
    std::string_view key,
    std::uint32_t meshId,
    std::uint16_t materialId = 0,
    float cameraDistance = 0.0f) {
    const std::string_view resolved = resolveParticleTextureStem(key);
    if (resolved.empty()) {
        return {};
    }
    if (resolved == "Water") {
        batcher.submit(VisualDrawPass::Water, cache, "alpha", meshId, materialId, cameraDistance);
    } else {
        batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "alpha",
                       meshId, materialId, cameraDistance);
    }
    return resolved;
}

// Submits a corpus world prop, ambient fauna, nest/egg, time portal, or trophy
// gallery stem using classifyWorldPropStem:
//   - TimePortal            -> WorldAlphaBlend with "no_fog"
//   - AmbientFauna          -> "branches" for dragonfly/dragonfly_wings/fish_a, else "bark" via submitAuto
//   - TrophyGallery         -> "no_fog" for kiosk_screen, else "bark" via submitAuto
//   - TerrainProp/NestOrEggs-> "bark" via submitAuto
//   - Unknown               -> returns WorldPropCategory::Unknown without submitting.
inline WorldPropCategory submitWorldPropByStem(
    RenderDrawBatcher& batcher,
    const VisualMaterialCache& cache,
    std::string_view stemOrPath,
    std::uint32_t meshId,
    std::uint16_t materialId = 0,
    float cameraDistance = 0.0f) {
    const WorldPropCategory cat = classifyWorldPropStem(stemOrPath);
    if (cat == WorldPropCategory::Unknown) {
        return cat;
    }
    const std::string low = detail::toLowerAscii(detail::stripAssetStemAndPrefix(stemOrPath));
    switch (cat) {
        case WorldPropCategory::TimePortal:
            batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "no_fog",
                           meshId, materialId, cameraDistance);
            break;
        case WorldPropCategory::AmbientFauna: {
            const std::string_view mat =
                (low == "dragonfly" || low == "dragonfly_wings" || low == "fish_a")
                    ? "branches"
                    : "bark";
            batcher.submitAuto(cache, mat, meshId, materialId, cameraDistance);
            break;
        }
        case WorldPropCategory::TrophyGallery: {
            const std::string_view mat =
                (low == "kiosk_screen") ? "no_fog" : "bark";
            batcher.submitAuto(cache, mat, meshId, materialId, cameraDistance);
            break;
        }
        case WorldPropCategory::TerrainProp:
        case WorldPropCategory::NestOrEggs:
            batcher.submitAuto(cache, "bark", meshId, materialId, cameraDistance);
            break;
        case WorldPropCategory::Unknown:
            break;
    }
    return cat;
}

// End-to-end terrain impact helper bridging surface_flora.hpp terrain registries,
// Projectiles.sss impact resolution, and TransientFxQueue spawning.
inline std::size_t spawnTerrainImpactFx(
    TransientFxQueue& fxQueue,
    std::string_view terrainStemOrPath,
    const ProjectilesVisualTable& projectiles,
    std::string_view projectileName,
    const std::array<float, 3>& worldPosition,
    bool isStaticGeometry = false,
    float yawRad = 0.0f,
    float cameraDistance = 0.0f) {
    const ImpactSurfaceKind surface = resolveImpactSurfaceFromTerrainStem(terrainStemOrPath);
    ImpactFxSpawnDesc desc = resolveImpactFx(projectiles, projectileName, surface, isStaticGeometry);
    if (desc.particleTexture.empty()) {
        const std::string_view fallbackParticle =
            (surface == ImpactSurfaceKind::Water) ? resolveParticleTextureStem("water")
            : (surface == ImpactSurfaceKind::Dirt) ? resolveParticleTextureStem("dirt")
            : (surface == ImpactSurfaceKind::Animal) ? resolveParticleTextureStem("blood")
            : std::string_view{};
        if (!fallbackParticle.empty()) {
            desc.particleTexture = std::string(fallbackParticle);
        }
    }
    return fxQueue.spawnImpact(desc, worldPosition, yawRad, cameraDistance);
}

// Routes a weapon world/viewmodel stem (e.g. "v_rifle.SSM", "0273-rifle.stx", "tranq")
// through resolveWeaponTextureStem and submits it using opaque "bark" material tags.
// Returns the resolved weapon texture stem, or empty if unknown (nothing submitted).
inline std::string_view submitWeaponModelByStem(
    RenderDrawBatcher& batcher,
    const VisualMaterialCache& cache,
    std::string_view stemOrAlias,
    std::uint32_t meshId,
    std::uint16_t materialId = 0,
    float cameraDistance = 1.0f) {
    const std::string_view texStem = resolveWeaponTextureStem(stemOrAlias);
    if (texStem.empty()) {
        return {};
    }
    batcher.submitAuto(cache, "bark", meshId, materialId, cameraDistance);
    return texStem;
}

// Routes a crosshair/reticle overlay STX stem (0214..0227) through
// resolveCrosshairTextureRule into VisualDrawPass::Overlay using its exact
// stock material script ("crosshair", "crosshair_add", or "crosshair_multiply").
inline const CrosshairTextureRule* submitCrosshairTextureByStem(
    RenderDrawBatcher& batcher,
    const VisualMaterialCache& cache,
    std::string_view stemOrPath,
    std::uint32_t meshId,
    std::uint16_t materialId = 0) {
    const CrosshairTextureRule* rule = resolveCrosshairTextureRule(stemOrPath);
    if (!rule) {
        return nullptr;
    }
    batcher.submit(VisualDrawPass::Overlay, cache, rule->materialTagStem,
                   meshId, materialId, 0.0f);
    return rule;
}

// Routes a corpus trophy mount model stem ("*_m_troph.SSM" / "*_f_troph.SSM")
// through parseTrophyMountStem / resolveDinoSkinTextureStem, submitting distinct
// Primary ("bark"), Secondary ("bark"), and Alpha ("branches") sheets when present.
// Returns the number of draw items submitted (0 if stem is not a valid trophy mount).
inline std::size_t submitTrophyMountByStem(
    RenderDrawBatcher& batcher,
    const VisualMaterialCache& cache,
    std::string_view stemOrPath,
    std::uint32_t& nextMeshId,
    std::uint16_t materialId = 0,
    float cameraDistance = 0.0f) {
    const auto info = parseTrophyMountStem(stemOrPath);
    if (!info) {
        return 0u;
    }
    std::size_t submitted = 0u;
    const std::string_view primary =
        resolveDinoSkinTextureStem(info->species, info->variant, DinoSkinPart::Primary);
    if (!primary.empty()) {
        batcher.submitAuto(cache, "bark", nextMeshId++, materialId, cameraDistance);
        ++submitted;
    }
    const std::string_view secondary =
        resolveDinoSkinTextureStem(info->species, info->variant, DinoSkinPart::Secondary);
    if (!secondary.empty() && secondary != primary) {
        batcher.submitAuto(cache, "bark", nextMeshId++, materialId, cameraDistance);
        ++submitted;
    }
    const std::string_view alpha =
        resolveDinoSkinTextureStem(info->species, info->variant, DinoSkinPart::Alpha);
    if (!alpha.empty()) {
        batcher.submitAuto(cache, "branches", nextMeshId++, materialId, cameraDistance);
        ++submitted;
    }
    return submitted;
}

struct VisualDrawSubmission {
    VisualFrameState frame{};
    VisualFrameUniforms uniforms{};
    std::vector<DrawQueueItem> sortedItems;
    std::vector<EvaluatedFloraInstance> floraInstances;
    std::vector<CelestialObjectDrawDesc> celestialDraws;
    std::optional<WeatherRenderDesc> weatherRender;
    std::array<DrawQueueRange, kVisualDrawPassCount> passRanges{};
    DrawBatchStats stats{};
};

inline WaterReflectionParams computeWaterReflectionForSubmission(
    const VisualDrawSubmission& submission,
    float cameraYRaw,
    float cameraCosViewAngle) noexcept {
    WaterSurfaceState water{};
    water.elevationRaw = submission.frame.water.elevationRaw;
    water.uvOffsetU = submission.frame.water.uvOffsetU;
    water.uvOffsetV = submission.frame.water.uvOffsetV;
    water.ripplePhaseRad = submission.frame.water.ripplePhaseRad;
    water.rippleAmplitude = submission.frame.water.rippleAmplitude;
    water.shorelineFoamWidthRaw = submission.frame.water.shorelineFoamWidthRaw;
    water.reflectivity = submission.frame.water.reflectivity;
    water.waterFogRgb = submission.frame.water.waterFogRgb;
    return buildWaterReflectionParams(water, submission.frame.sky, cameraYRaw, cameraCosViewAngle);
}

inline VisualDrawSubmission finalizeVisualSubmission(const VisualFrameState& frame,
                                                     RenderDrawBatcher& batcher) {
    batcher.sort();
    VisualDrawSubmission out{};
    out.frame = frame;
    out.uniforms = extractFrameUniforms(frame);
    out.sortedItems = batcher.items;
    out.passRanges = batcher.passRanges();
    out.stats = batcher.computeStats();
    return out;
}

// Emits deterministic camera-centered weather particle instances for a finalized
// submission when submission.weatherRender is populated and active.
inline std::vector<WeatherParticleInstance> generateWeatherParticlesForSubmission(
    const VisualDrawSubmission& submission,
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f},
    std::uint32_t seed = 0x51A7E123u) {
    if (!submission.weatherRender.has_value()) {
        return {};
    }
    return generateWeatherParticleBox(*submission.weatherRender, cameraPos, seed);
}

// Builds a deterministic default scene submission containing the 5 skybox faces
// (_front, _left, _back, _right, _top), cloud plane, water plane, and any
// caller-supplied world/overlay material stems routed via submitAuto.
inline VisualDrawSubmission buildDefaultSceneBatch(
    const VisualFrameState& frame,
    const VisualMaterialCache& cache,
    std::string_view skyboxBaseName = "sky",
    const std::vector<std::string_view>& extraMaterialStems = {}) {
    RenderDrawBatcher batcher;
    batcher.reserve(kStockSkyboxFaceSuffixes.size() + 2 + extraMaterialStems.size());

    const SkyboxFaceNames faces = buildSkyboxFaceNames(skyboxBaseName);
    std::uint32_t meshId = 1;
    for (std::size_t i = 0; i < faces.faces.size(); ++i) {
        batcher.submit(VisualDrawPass::Sky, cache, "no_fog", meshId++,
                       static_cast<std::uint16_t>(i), 1000.0f);
    }
    // Cloud plane in Sky pass.
    batcher.submit(VisualDrawPass::Sky, cache, "no_fog", meshId++,
                   static_cast<std::uint16_t>(faces.faces.size()), 900.0f);
    // Water surface in Water pass.
    batcher.submit(VisualDrawPass::Water, cache, "alpha", meshId++, 100u, 200.0f);

    std::uint16_t extraMatId = 200u;
    for (std::string_view stem : extraMaterialStems) {
        batcher.submitAuto(cache, stem, meshId++, extraMatId++, 50.0f);
    }
    return finalizeVisualSubmission(frame, batcher);
}

// Builds a deterministic scene submission containing the 5 skybox faces, cloud plane,
// water plane, extra world/overlay material stems, and evaluated flora instances
// (routed through ClipToWater shoreline clearance, wave bob, wind sway, and vegetation LOD).
inline VisualDrawSubmission buildSceneBatchWithFlora(
    const VisualFrameState& frame,
    const VisualMaterialCache& cache,
    std::string_view skyboxBaseName,
    const std::vector<std::string_view>& extraMaterialStems,
    const std::vector<FloraInstanceDesc>& floraInstances,
    float windSpeedMps = 0.0f) {
    RenderDrawBatcher batcher;
    batcher.reserve(kStockSkyboxFaceSuffixes.size() + 2 + extraMaterialStems.size() + floraInstances.size());

    const SkyboxFaceNames faces = buildSkyboxFaceNames(skyboxBaseName);
    std::uint32_t meshId = 1;
    for (std::size_t i = 0; i < faces.faces.size(); ++i) {
        batcher.submit(VisualDrawPass::Sky, cache, "no_fog", meshId++,
                       static_cast<std::uint16_t>(i), 1000.0f);
    }
    batcher.submit(VisualDrawPass::Sky, cache, "no_fog", meshId++,
                   static_cast<std::uint16_t>(faces.faces.size()), 900.0f);
    batcher.submit(VisualDrawPass::Water, cache, "alpha", meshId++, 100u, 200.0f);

    std::uint16_t extraMatId = 200u;
    for (std::string_view stem : extraMaterialStems) {
        batcher.submitAuto(cache, stem, meshId++, extraMatId++, 50.0f);
    }

    std::vector<EvaluatedFloraInstance> evaluated;
    evaluated.reserve(floraInstances.size());
    for (const auto& flora : floraInstances) {
        FloraInstanceDesc desc = flora;
        if (desc.meshId == 0) {
            desc.meshId = meshId++;
        }
        evaluated.push_back(
            evaluateAndSubmitFloraInstance(batcher, frame, cache, desc, windSpeedMps));
    }

    VisualDrawSubmission sub = finalizeVisualSubmission(frame, batcher);
    sub.floraInstances = std::move(evaluated);
    return sub;
}

inline VisualDrawSubmission buildSceneBatchWithFlora(
    const VisualRig& rig,
    std::string_view skyboxBaseName,
    const std::vector<std::string_view>& extraMaterialStems,
    const std::vector<FloraInstanceDesc>& floraInstances,
    float windSpeedMps = 0.0f) {
    return buildSceneBatchWithFlora(rig.lastFrame, rig.materials, skyboxBaseName,
                                    extraMaterialStems, floraInstances, windSpeedMps);
}

// Advances VisualRig by one frame and immediately returns the finalized scene
// submission including evaluated flora instances (with wave bob & wind sway).
inline VisualDrawSubmission stepAndSubmitSceneWithFlora(
    VisualRig& rig,
    std::int32_t minuteOfDay,
    float dtSec,
    const WindState& wind,
    std::string_view skyboxBaseName,
    const std::vector<std::string_view>& extraMaterialStems,
    const std::vector<FloraInstanceDesc>& floraInstances,
    float dinoSpeedScale = 1.0f) {
    const VisualFrameState& frame = rig.step(minuteOfDay, dtSec, wind, dinoSpeedScale);
    return buildSceneBatchWithFlora(frame, rig.materials, skyboxBaseName,
                                    extraMaterialStems, floraInstances,
                                    rig.sky.weather.wind.speedMps);
}

// Invokes callback(const DrawQueueItem& item, const DrawStateDiff& diff) for
// every sorted draw item so a renderer backend only applies changed states.
template <typename Fn>
inline void forEachDrawTransition(const VisualDrawSubmission& submission, Fn&& callback) {
    for (std::size_t i = 0; i < submission.sortedItems.size(); ++i) {
        const DrawQueueItem& item = submission.sortedItems[i];
        const DrawStateDiff diff = (i == 0)
            ? initialDrawStateDiff()
            : computeDrawStateDiff(submission.sortedItems[i - 1], item);
        callback(item, diff);
    }
}

// Convenience wrapper building a default scene batch directly from VisualRig's
// last stepped frame and owned material cache.
// Submits active weather particle batches and lightning bolt geometry into
// VisualDrawPass::WorldAlphaBlend. Rain/snow particles use the "alpha" material
// stem; lightning bolts use "no_fog" so flashes stay crisp through storm fog.
// Returns the number of draw items submitted (0, 1, or 2).
inline std::size_t buildWeatherDrawBatch(RenderDrawBatcher& batcher,
                                         const VisualMaterialCache& cache,
                                         const WeatherRenderDesc& weather,
                                         std::uint32_t& nextMeshId,
                                         float particleCameraDistance = 4.0f,
                                         float lightningCameraDistance = 250.0f) {
    const float safeParticleDist =
        (std::isfinite(particleCameraDistance) && particleCameraDistance >= 0.0f)
            ? particleCameraDistance
            : 4.0f;
    const float safeLightningDist =
        (std::isfinite(lightningCameraDistance) && lightningCameraDistance >= 0.0f)
            ? lightningCameraDistance
            : 250.0f;
    std::size_t submitted = 0;
    if (weather.active && weather.activeParticles > 0) {
        batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "alpha",
                       nextMeshId++, 300u, safeParticleDist);
        ++submitted;
    }
    if (weather.lightningActive) {
        batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "no_fog",
                       nextMeshId++, 301u, safeLightningDist);
        ++submitted;
    }
    return submitted;
}

// Submits active transient FX items (projectile impact particles, decals,
// hit models, water splashes, footprint decals, and water ripples) into the
// appropriate ordered draw pass.
//   - WaterSplash / WaterRipple       -> VisualDrawPass::Water ("alpha")
//   - ImpactParticle / ImpactDecal /
//     FootprintDecal                  -> VisualDrawPass::WorldAlphaBlend ("alpha")
//   - MuzzleFlash / RailTrail         -> VisualDrawPass::WorldAlphaBlend ("no_fog")
//   - ImpactModel                     -> VisualDrawPass::WorldAlphaTest (submitAuto "todite")
// Returns the number of draw items queued.
inline std::size_t submitTransientFx(
    RenderDrawBatcher& batcher,
    const VisualMaterialCache& cache,
    const TransientFxQueue& fxQueue,
    std::uint32_t& nextMeshId,
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f}) {
    std::size_t submitted = 0u;
    for (const auto& fx : fxQueue.active()) {
        if (!fx.isAlive()) {
            continue;
        }
        float dist = fx.cameraDistance;
        if (!std::isfinite(dist) || dist <= 0.0f) {
            const double dx = static_cast<double>(fx.position[0]) - static_cast<double>(cameraPos[0]);
            const double dy = static_cast<double>(fx.position[1]) - static_cast<double>(cameraPos[1]);
            const double dz = static_cast<double>(fx.position[2]) - static_cast<double>(cameraPos[2]);
            const double distSq = dx * dx + dy * dy + dz * dz;
            if (std::isfinite(distSq) && distSq >= 0.0) {
                const double distD = std::sqrt(distSq);
                dist = (distD <= static_cast<double>(std::numeric_limits<float>::max()))
                    ? static_cast<float>(distD)
                    : std::numeric_limits<float>::max();
            } else {
                dist = 0.0f;
            }
        }
        const std::uint16_t matId =
            static_cast<std::uint16_t>(400u + static_cast<std::uint16_t>(fx.kind));
        switch (fx.kind) {
            case TransientFxKind::WaterSplash:
            case TransientFxKind::WaterRipple:
                batcher.submit(VisualDrawPass::Water, cache, "alpha",
                               nextMeshId++, matId, dist);
                ++submitted;
                break;
            case TransientFxKind::ImpactParticle:
            case TransientFxKind::ImpactDecal:
            case TransientFxKind::FootprintDecal:
                batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "alpha",
                               nextMeshId++, matId, dist);
                ++submitted;
                break;
            case TransientFxKind::MuzzleFlash:
            case TransientFxKind::RailTrail:
            case TransientFxKind::SpecialArc:
            case TransientFxKind::StasisField:
                batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "no_fog",
                               nextMeshId++, matId, dist);
                ++submitted;
                break;
            case TransientFxKind::GroundShadow:
                batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "alpha",
                               nextMeshId++, matId, dist);
                ++submitted;
                break;
            case TransientFxKind::LensFlare:
                batcher.submit(VisualDrawPass::Overlay, cache, "no_fog",
                               nextMeshId++, matId, dist);
                ++submitted;
                break;
            case TransientFxKind::ImpactModel:
                batcher.submitAuto(cache, "todite", nextMeshId++, matId, dist);
                ++submitted;
                break;
        }
    }
    return submitted;
}

// Convenience wrapper that creates a finalized submission containing a full
// scene batch plus any active transient FX entries.
inline VisualDrawSubmission buildImpactFxDrawBatch(
    const VisualFrameState& frame,
    const VisualMaterialCache& cache,
    const TransientFxQueue& fxQueue,
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f},
    std::uint32_t startMeshId = 1000u) {
    RenderDrawBatcher batcher;
    batcher.reserve(fxQueue.size());
    std::uint32_t nextMeshId = startMeshId;
    submitTransientFx(batcher, cache, fxQueue, nextMeshId, cameraPos);
    return finalizeVisualSubmission(frame, batcher);
}

// Builds a complete deterministic scene submission containing the 5 skybox faces,
// cloud plane, water plane, extra world/overlay material stems, evaluated flora
// instances, and optional active weather particles / lightning bolt draw items.
// Outputs from populateFullSceneBatch so callers can append extra drawables
// (e.g. active equipment or claim portals) before finalizing the submission.
struct SceneBatchPopulated {
    std::uint32_t nextMeshId = 1;
    std::vector<EvaluatedFloraInstance> floraInstances{};
    std::vector<CelestialObjectDrawDesc> celestialDraws{};
};

// Populates batcher with the 5 skybox faces, celestial sun/moon billboards,
// cloud plane, water plane, extra world/overlay material stems, evaluated flora
// instances, optional active weather/lightning draws, and optional transient FX.
inline SceneBatchPopulated populateFullSceneBatch(
    RenderDrawBatcher& batcher,
    const VisualFrameState& frame,
    const VisualMaterialCache& cache,
    std::string_view skyboxBaseName,
    const std::vector<std::string_view>& extraMaterialStems,
    const std::vector<FloraInstanceDesc>& floraInstances,
    const WeatherRenderDesc* weatherRender = nullptr,
    float windSpeedMps = 0.0f,
    const TransientFxQueue* fxQueue = nullptr,
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f}) {
    SceneBatchPopulated out{};
    const SkyboxFaceNames faces = buildSkyboxFaceNames(skyboxBaseName);
    std::uint32_t meshId = 1;
    for (std::size_t i = 0; i < faces.faces.size(); ++i) {
        batcher.submit(VisualDrawPass::Sky, cache, "no_fog", meshId++,
                       static_cast<std::uint16_t>(i), 1000.0f);
    }
    out.celestialDraws =
        buildCelestialObjectDraws(frame.sky.celestial, frame.sky.precipitation);
    for (std::size_t i = 0; i < out.celestialDraws.size(); ++i) {
        batcher.submit(VisualDrawPass::Sky, cache, "alpha", meshId++,
                       static_cast<std::uint16_t>(50u + i), 950.0f);
    }
    batcher.submit(VisualDrawPass::Sky, cache, "no_fog", meshId++,
                   static_cast<std::uint16_t>(faces.faces.size()), 900.0f);
    batcher.submit(VisualDrawPass::Water, cache, "alpha", meshId++, 100u, 200.0f);

    std::uint16_t extraMatId = 200u;
    for (std::string_view stem : extraMaterialStems) {
        batcher.submitAuto(cache, stem, meshId++, extraMatId++, 50.0f);
    }

    out.floraInstances.reserve(floraInstances.size());
    for (const auto& flora : floraInstances) {
        FloraInstanceDesc desc = flora;
        if (desc.meshId == 0) {
            desc.meshId = meshId++;
        }
        out.floraInstances.push_back(
            evaluateAndSubmitFloraInstance(batcher, frame, cache, desc, windSpeedMps));
    }

    if (weatherRender) {
        buildWeatherDrawBatch(batcher, cache, *weatherRender, meshId);
    }

    if (fxQueue && fxQueue->size() > 0u) {
        submitTransientFx(batcher, cache, *fxQueue, meshId, cameraPos);
    }

    out.nextMeshId = meshId;
    return out;
}

inline VisualDrawSubmission buildFullSceneBatch(
    const VisualFrameState& frame,
    const VisualMaterialCache& cache,
    std::string_view skyboxBaseName,
    const std::vector<std::string_view>& extraMaterialStems,
    const std::vector<FloraInstanceDesc>& floraInstances,
    const WeatherRenderDesc* weatherRender = nullptr,
    float windSpeedMps = 0.0f,
    const TransientFxQueue* fxQueue = nullptr,
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f}) {
    RenderDrawBatcher batcher;
    batcher.reserve(kStockSkyboxFaceSuffixes.size() + 4 + extraMaterialStems.size() +
                    floraInstances.size() + (fxQueue ? fxQueue->size() : 0u));

    SceneBatchPopulated populated = populateFullSceneBatch(
        batcher, frame, cache, skyboxBaseName, extraMaterialStems,
        floraInstances, weatherRender, windSpeedMps, fxQueue, cameraPos);

    VisualDrawSubmission sub = finalizeVisualSubmission(frame, batcher);
    sub.floraInstances = std::move(populated.floraInstances);
    sub.celestialDraws = std::move(populated.celestialDraws);
    if (weatherRender) {
        sub.weatherRender = *weatherRender;
    }
    return sub;
}

inline VisualDrawSubmission buildFullSceneBatch(
    const VisualRig& rig,
    std::string_view skyboxBaseName,
    const std::vector<std::string_view>& extraMaterialStems,
    const std::vector<FloraInstanceDesc>& floraInstances,
    const WeatherRenderDesc* weatherRender = nullptr,
    float windSpeedMps = 0.0f,
    const TransientFxQueue* fxQueue = nullptr,
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f}) {
    return buildFullSceneBatch(rig.lastFrame, rig.materials, skyboxBaseName,
                               extraMaterialStems, floraInstances, weatherRender, windSpeedMps,
                               fxQueue, cameraPos);
}

inline VisualDrawSubmission buildDefaultSceneBatch(
    const VisualRig& rig,
    std::string_view skyboxBaseName = "sky",
    const std::vector<std::string_view>& extraMaterialStems = {}) {
    return buildDefaultSceneBatch(rig.lastFrame, rig.materials, skyboxBaseName, extraMaterialStems);
}

// Advances VisualRig by one frame and immediately returns the finalized default
// scene submission (uniforms + sorted 6-pass draw queue + transition stats).
inline VisualDrawSubmission stepAndSubmitVisualRig(
    VisualRig& rig,
    std::int32_t minuteOfDay,
    float dtSec,
    const WindState& wind,
    std::string_view skyboxBaseName = "sky",
    const std::vector<std::string_view>& extraMaterialStems = {},
    float dinoSpeedScale = 1.0f) {
    const VisualFrameState& frame = rig.step(minuteOfDay, dtSec, wind, dinoSpeedScale);
    return buildDefaultSceneBatch(frame, rig.materials, skyboxBaseName, extraMaterialStems);
}

// Advances VisualRig by one frame, builds WeatherRenderDesc from the stepped
// weather simulation and active spec (plus optional WeatherProfile for lightning
// model metadata), and returns a complete finalized scene submission containing
// skybox, cloud plane, water plane, extra stems, evaluated flora (wave bob &
// wind sway), and active weather/lightning draw items.
inline VisualDrawSubmission stepAndSubmitFullScene(
    VisualRig& rig,
    std::int32_t minuteOfDay,
    float dtSec,
    const WindState& wind,
    std::string_view skyboxBaseName,
    const std::vector<std::string_view>& extraMaterialStems,
    const std::vector<FloraInstanceDesc>& floraInstances,
    const WeatherProfile* weatherProfile = nullptr,
    float dinoSpeedScale = 1.0f,
    WeatherRenderDesc* outWeatherRender = nullptr) {
    const VisualFrameState& frame = rig.step(minuteOfDay, dtSec, wind, dinoSpeedScale);
    const WeatherRenderDesc weatherRender =
        buildWeatherRenderDesc(rig.sky.weather, rig.sky.activeWeatherSpec, weatherProfile);
    if (outWeatherRender) {
        *outWeatherRender = weatherRender;
    }
    return buildFullSceneBatch(frame, rig.materials, skyboxBaseName,
                               extraMaterialStems, floraInstances, &weatherRender,
                               rig.sky.weather.wind.speedMps);
}

// ---------------------------------------------------------------------------
// Deterministic Regression / Parity Digest
// ---------------------------------------------------------------------------

namespace detail {

inline void fnv1aMixBytes(std::uint64_t& hash, const void* data, std::size_t len) noexcept {
    constexpr std::uint64_t kFnvPrime = 1099511628211ULL;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < len; ++i) {
        hash ^= static_cast<std::uint64_t>(bytes[i]);
        hash *= kFnvPrime;
    }
}

inline void fnv1aMixU64(std::uint64_t& hash, std::uint64_t v) noexcept {
    fnv1aMixBytes(hash, &v, sizeof(v));
}

inline void fnv1aMixI32(std::uint64_t& hash, std::int32_t v) noexcept {
    fnv1aMixBytes(hash, &v, sizeof(v));
}

inline void fnv1aMixU8(std::uint64_t& hash, std::uint8_t v) noexcept {
    fnv1aMixBytes(hash, &v, sizeof(v));
}

inline void fnv1aMixString(std::uint64_t& hash, std::string_view s) noexcept {
    fnv1aMixU64(hash, static_cast<std::uint64_t>(s.size()));
    if (!s.empty()) {
        fnv1aMixBytes(hash, s.data(), s.size());
    }
}

// Quantize floats to 1e-4 so minor FP formatting/rounding noise doesn't mask real drift,
// while preserving strict sensitivity to visual state changes.
inline void fnv1aMixFloatQ(std::uint64_t& hash, float v) noexcept {
    constexpr double kMaxSafeScaled = 9.0e18;
    std::int64_t q = 0x7FFFFFFFFFFFFFFFLL;
    if (std::isfinite(v)) {
        const double scaled = static_cast<double>(v) * 10000.0;
        if (scaled >= kMaxSafeScaled) {
            q = 0x7FFFFFFFFFFFFFFELL;
        } else if (scaled <= -kMaxSafeScaled) {
            q = -0x7FFFFFFFFFFFFFFELL;
        } else {
            q = static_cast<std::int64_t>(std::llround(scaled));
        }
    }
    fnv1aMixU64(hash, static_cast<std::uint64_t>(q));
}

} // namespace detail

struct VisualSubmissionDigest {
    std::uint64_t frameHash = 0u;
    std::uint64_t queueHash = 0u;
    std::uint64_t combinedHash = 0u;
    std::size_t itemCount = 0u;
    std::size_t passChanges = 0u;
    std::size_t materialChanges = 0u;

    bool operator==(const VisualSubmissionDigest& other) const noexcept {
        return frameHash == other.frameHash &&
               queueHash == other.queueHash &&
               combinedHash == other.combinedHash &&
               itemCount == other.itemCount &&
               passChanges == other.passChanges &&
               materialChanges == other.materialChanges;
    }
};

// Computes a deterministic 64-bit FNV-1a digest across a finalized submission's
// uniforms, animation snapshot, sorted draw queue, pass ranges, and state-diff stats.
inline VisualSubmissionDigest computeSubmissionDigest(const VisualDrawSubmission& submission) noexcept {
    constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;

    std::uint64_t fh = kFnvOffset;
    const auto& u = submission.uniforms;
    detail::fnv1aMixU8(fh, u.fog.enabled ? 1u : 0u);
    detail::fnv1aMixU8(fh, u.fog.hasStockFog ? 1u : 0u);
    detail::fnv1aMixU64(fh, u.fog.packedRgb);
    detail::fnv1aMixFloatQ(fh, u.fog.start);
    detail::fnv1aMixFloatQ(fh, u.fog.end);
    detail::fnv1aMixFloatQ(fh, u.fog.baseStartScaled);
    detail::fnv1aMixFloatQ(fh, u.fog.effectiveStartScaled);
    detail::fnv1aMixFloatQ(fh, u.fog.endScaled);
    for (float c : u.fog.colorRgb) {
        detail::fnv1aMixFloatQ(fh, c);
    }
    for (float c : u.fog.waterFogRgb) {
        detail::fnv1aMixFloatQ(fh, c);
    }
    detail::fnv1aMixI32(fh, u.lighting.minuteOfDay);
    detail::fnv1aMixI32(fh, u.lighting.todGate);
    for (float c : u.lighting.sunDirection) {
        detail::fnv1aMixFloatQ(fh, c);
    }
    detail::fnv1aMixFloatQ(fh, u.lighting.sunElevationRad);
    detail::fnv1aMixFloatQ(fh, u.lighting.sunAzimuthRad);
    for (float c : u.lighting.moonDirection) {
        detail::fnv1aMixFloatQ(fh, c);
    }
    detail::fnv1aMixFloatQ(fh, u.lighting.moonElevationRad);
    detail::fnv1aMixFloatQ(fh, u.lighting.daylightFactor);
    detail::fnv1aMixU8(fh, u.lighting.sunVisible ? 1u : 0u);
    detail::fnv1aMixU8(fh, u.lighting.moonVisible ? 1u : 0u);
    for (float c : u.lighting.sunColor) {
        detail::fnv1aMixFloatQ(fh, c);
    }
    for (float c : u.lighting.ambientColor) {
        detail::fnv1aMixFloatQ(fh, c);
    }
    for (float c : u.lighting.clearColor) {
        detail::fnv1aMixFloatQ(fh, c);
    }
    detail::fnv1aMixFloatQ(fh, u.clouds.altitude);
    detail::fnv1aMixFloatQ(fh, u.clouds.uvOffsetU);
    detail::fnv1aMixFloatQ(fh, u.clouds.uvOffsetV);
    detail::fnv1aMixFloatQ(fh, u.water.elevationRaw);
    detail::fnv1aMixFloatQ(fh, u.water.uvOffsetU);
    detail::fnv1aMixFloatQ(fh, u.water.uvOffsetV);
    detail::fnv1aMixFloatQ(fh, u.water.ripplePhaseRad);
    detail::fnv1aMixFloatQ(fh, u.water.rippleAmplitude);
    detail::fnv1aMixFloatQ(fh, u.water.shorelineFoamWidthRaw);
    detail::fnv1aMixFloatQ(fh, u.water.reflectivity);
    for (float c : u.water.waterFogRgb) {
        detail::fnv1aMixFloatQ(fh, c);
    }
    detail::fnv1aMixI32(fh, u.weather.activeParticles);
    detail::fnv1aMixI32(fh, u.weather.loopVolumeDb100);
    detail::fnv1aMixFloatQ(fh, u.weather.lightningFlash);
    detail::fnv1aMixU8(fh, u.weather.wetSurface ? 1u : 0u);
    detail::fnv1aMixU8(fh, u.weather.lightningActive ? 1u : 0u);
    detail::fnv1aMixU8(fh, static_cast<std::uint8_t>(submission.frame.anim.dinoState));
    detail::fnv1aMixString(fh, submission.frame.anim.dinoKey);
    detail::fnv1aMixFloatQ(fh, submission.frame.anim.dinoNormalizedTime);
    detail::fnv1aMixFloatQ(fh, submission.frame.anim.dinoBlendWeight);
    detail::fnv1aMixU8(fh, submission.frame.anim.dinoTerminalDeath ? 1u : 0u);
    detail::fnv1aMixU64(fh, static_cast<std::uint64_t>(submission.frame.anim.dinoTriggeredCountThisStep));
    detail::fnv1aMixU8(fh, static_cast<std::uint8_t>(submission.frame.anim.weaponState));
    detail::fnv1aMixString(fh, submission.frame.anim.weaponKey);
    detail::fnv1aMixFloatQ(fh, submission.frame.anim.weaponNormalizedTime);
    detail::fnv1aMixU8(fh, submission.frame.anim.weaponBusy ? 1u : 0u);
    detail::fnv1aMixU8(fh, submission.frame.anim.weaponLowered ? 1u : 0u);

    std::uint64_t qh = kFnvOffset;
    for (const auto& r : submission.passRanges) {
        detail::fnv1aMixU8(qh, static_cast<std::uint8_t>(r.pass));
        detail::fnv1aMixU64(qh, static_cast<std::uint64_t>(r.offset));
        detail::fnv1aMixU64(qh, static_cast<std::uint64_t>(r.count));
    }
    for (const auto& item : submission.sortedItems) {
        detail::fnv1aMixU8(qh, static_cast<std::uint8_t>(item.pass));
        detail::fnv1aMixU64(qh, item.sortKey.value);
        detail::fnv1aMixU64(qh, static_cast<std::uint64_t>(item.meshId));
        detail::fnv1aMixU64(qh, static_cast<std::uint64_t>(item.materialId));
        detail::fnv1aMixString(qh, item.materialStem);
        detail::fnv1aMixFloatQ(qh, item.cameraDistance);
        detail::fnv1aMixU8(qh, item.fogEnabled ? 1u : 0u);
        detail::fnv1aMixU8(qh, item.blendModeCode);
        detail::fnv1aMixU8(qh, item.alphaFuncCode);
        detail::fnv1aMixU8(qh, item.zFuncCode);
        detail::fnv1aMixU8(qh, item.lightEnabled ? 1u : 0u);
        detail::fnv1aMixU8(qh, static_cast<std::uint8_t>(item.drawState.alpha));
        detail::fnv1aMixFloatQ(qh, item.drawState.alphaReference);
        detail::fnv1aMixU8(qh, static_cast<std::uint8_t>(item.drawState.depth));
        detail::fnv1aMixU8(qh, static_cast<std::uint8_t>(item.drawState.cull));
        detail::fnv1aMixU8(qh, static_cast<std::uint8_t>(item.drawState.vertexColor));
        detail::fnv1aMixU8(qh, static_cast<std::uint8_t>(item.drawState.addressU));
        detail::fnv1aMixU8(qh, static_cast<std::uint8_t>(item.drawState.addressV));
        detail::fnv1aMixU8(qh, static_cast<std::uint8_t>(item.drawState.filter));
    }
    detail::fnv1aMixU64(qh, static_cast<std::uint64_t>(submission.floraInstances.size()));
    for (const auto& f : submission.floraInstances) {
        detail::fnv1aMixU64(qh, static_cast<std::uint64_t>(f.meshId));
        detail::fnv1aMixFloatQ(qh, f.renderYRaw);
        detail::fnv1aMixFloatQ(qh, f.waveBobOffsetRaw);
        detail::fnv1aMixFloatQ(qh, f.windSwayOffset);
        detail::fnv1aMixFloatQ(qh, f.billboardAlpha);
        detail::fnv1aMixFloatQ(qh, f.shorelineFoam);
        detail::fnv1aMixU8(qh, f.visible ? 1u : 0u);
        detail::fnv1aMixU8(qh, f.floatingOnWater ? 1u : 0u);
    }
    detail::fnv1aMixU64(qh, static_cast<std::uint64_t>(submission.celestialDraws.size()));
    for (const auto& c : submission.celestialDraws) {
        detail::fnv1aMixU8(qh, static_cast<std::uint8_t>(c.type));
        detail::fnv1aMixString(qh, c.textureStem);
        detail::fnv1aMixFloatQ(qh, c.elevationRad);
        detail::fnv1aMixFloatQ(qh, c.opacity);
        for (float d : c.direction) {
            detail::fnv1aMixFloatQ(qh, d);
        }
    }
    if (submission.weatherRender.has_value()) {
        const auto& w = *submission.weatherRender;
        detail::fnv1aMixU8(qh, 1u);
        detail::fnv1aMixU8(qh, w.active ? 1u : 0u);
        detail::fnv1aMixString(qh, w.textureName);
        detail::fnv1aMixI32(qh, w.activeParticles);
        detail::fnv1aMixU8(qh, w.isSprite ? 1u : 0u);
        detail::fnv1aMixFloatQ(qh, w.boxSizeMeters);
        detail::fnv1aMixFloatQ(qh, w.fallRateMps);
        detail::fnv1aMixFloatQ(qh, w.dropRange);
        detail::fnv1aMixFloatQ(qh, w.textureScale);
        detail::fnv1aMixFloatQ(qh, w.minLengthMeters);
        detail::fnv1aMixFloatQ(qh, w.maxLengthMeters);
        for (std::uint8_t ch : w.lineHeadRgb) {
            detail::fnv1aMixU8(qh, ch);
        }
        detail::fnv1aMixU8(qh, w.lineHeadTint);
        for (std::uint8_t ch : w.lineTailRgb) {
            detail::fnv1aMixU8(qh, ch);
        }
        detail::fnv1aMixU8(qh, w.lineTailTint);
        detail::fnv1aMixI32(qh, w.intensityRange);
        detail::fnv1aMixFloatQ(qh, w.driftXZ[0]);
        detail::fnv1aMixFloatQ(qh, w.driftXZ[1]);
        detail::fnv1aMixFloatQ(qh, w.windVelocityXZ[0]);
        detail::fnv1aMixFloatQ(qh, w.windVelocityXZ[1]);
        detail::fnv1aMixFloatQ(qh, w.streakSlopeXZ[0]);
        detail::fnv1aMixFloatQ(qh, w.streakSlopeXZ[1]);
        detail::fnv1aMixU8(qh, w.wetSurface ? 1u : 0u);
        detail::fnv1aMixFloatQ(qh, w.lightningFlash);
        detail::fnv1aMixU8(qh, w.lightningActive ? 1u : 0u);
        detail::fnv1aMixString(qh, w.lightningModelName);
    } else {
        detail::fnv1aMixU8(qh, 0u);
    }

    std::uint64_t ch = kFnvOffset;
    detail::fnv1aMixU64(ch, fh);
    detail::fnv1aMixU64(ch, qh);
    detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.totalItems));
    detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.passChanges));
    detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.materialChanges));
    detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.alphaStateChanges));
    detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.blendStateChanges));
    detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.depthStateChanges));
    detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.cullStateChanges));
    detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.addressStateChanges));
    detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.fogStateChanges));
    detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.lightStateChanges));
    for (std::size_t p = 0; p < kVisualDrawPassCount; ++p) {
        detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(submission.stats.passCounts[p]));
        const PassStateStats& ps = submission.stats.perPass[p];
        detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(ps.drawCount));
        detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(ps.materialChanges));
        detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(ps.alphaChanges));
        detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(ps.blendChanges));
        detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(ps.depthChanges));
        detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(ps.cullChanges));
        detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(ps.addressChanges));
        detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(ps.fogChanges));
        detail::fnv1aMixU64(ch, static_cast<std::uint64_t>(ps.lightChanges));
    }

    VisualSubmissionDigest digest{};
    digest.frameHash = fh;
    digest.queueHash = qh;
    digest.combinedHash = ch;
    digest.itemCount = submission.stats.totalItems;
    digest.passChanges = submission.stats.passChanges;
    digest.materialChanges = submission.stats.materialChanges;
    return digest;
}

// Rolling FNV-1a accumulator over a multi-frame sequence of VisualSubmissionDigest values.
struct VisualSequenceDigest {
    std::uint64_t hash = 14695981039346656037ULL;
    std::size_t frameCount = 0u;
    std::size_t totalItems = 0u;

    void append(const VisualSubmissionDigest& frameDigest) noexcept {
        detail::fnv1aMixU64(hash, frameDigest.combinedHash);
        detail::fnv1aMixU64(hash, static_cast<std::uint64_t>(frameDigest.itemCount));
        detail::fnv1aMixU64(hash, static_cast<std::uint64_t>(frameDigest.passChanges));
        detail::fnv1aMixU64(hash, static_cast<std::uint64_t>(frameDigest.materialChanges));
        ++frameCount;
        totalItems += frameDigest.itemCount;
    }

    bool operator==(const VisualSequenceDigest& other) const noexcept {
        return hash == other.hash &&
               frameCount == other.frameCount &&
               totalItems == other.totalItems;
    }
};

// ---------------------------------------------------------------------------
// Visual Submission Invariant Validator
// ---------------------------------------------------------------------------

enum class SubmissionInvariantIssue : std::uint32_t {
    None                 = 0u,
    StatsTotalMismatch   = 1u << 0,
    PassRangeMismatch    = 1u << 1,
    PassCountMismatch    = 1u << 2,
    ItemOrderViolation   = 1u << 3,
    NonFiniteUniform     = 1u << 4,
    NonFiniteDrawItem    = 1u << 5,
    InvalidFloraInstance   = 1u << 6,
    InvalidCelestialDraw   = 1u << 7,
    InvalidWeatherRender   = 1u << 8,
    StateDiffStatsMismatch = 1u << 9,
    FrameUniformMismatch   = 1u << 10,
};

struct SubmissionInvariantReport {
    std::uint32_t issueMask = 0u;
    std::size_t violationCount = 0u;
    std::size_t firstBadIndex = 0u;

    [[nodiscard]] bool ok() const noexcept {
        return issueMask == 0u && violationCount == 0u;
    }

    [[nodiscard]] bool has(SubmissionInvariantIssue issue) const noexcept {
        return (issueMask & static_cast<std::uint32_t>(issue)) != 0u;
    }

    void record(SubmissionInvariantIssue issue, std::size_t index = 0u) noexcept {
        if (violationCount == 0u) {
            firstBadIndex = index;
        }
        issueMask |= static_cast<std::uint32_t>(issue);
        ++violationCount;
    }

    void merge(const SubmissionInvariantReport& other, std::size_t fallbackIndex = 0u) noexcept {
        if (other.ok()) {
            return;
        }
        if (violationCount == 0u) {
            firstBadIndex = fallbackIndex;
        }
        issueMask |= other.issueMask;
        violationCount += other.violationCount;
    }
};

[[nodiscard]] inline SubmissionInvariantReport validateVisualSubmission(
    const VisualDrawSubmission& submission) noexcept {
    SubmissionInvariantReport report{};

    const std::size_t n = submission.sortedItems.size();
    if (submission.stats.totalItems != n) {
        report.record(SubmissionInvariantIssue::StatsTotalMismatch, n);
    }

    std::size_t cursor = 0u;
    for (std::size_t p = 0; p < kVisualDrawPassCount; ++p) {
        const DrawQueueRange& r = submission.passRanges[p];
        if (static_cast<std::size_t>(r.pass) != p) {
            report.record(SubmissionInvariantIssue::PassRangeMismatch, p);
            continue;
        }
        if (r.count != submission.stats.passCounts[p]) {
            report.record(SubmissionInvariantIssue::PassCountMismatch, p);
        }
        if (r.count == 0u) {
            if (r.offset != 0u) {
                report.record(SubmissionInvariantIssue::PassRangeMismatch, p);
            }
            continue;
        }
        if (r.offset != cursor || r.offset > n || r.count > n - r.offset) {
            report.record(SubmissionInvariantIssue::PassRangeMismatch, r.offset);
            break;
        }
        for (std::size_t i = r.offset; i < r.offset + r.count; ++i) {
            if (static_cast<std::size_t>(submission.sortedItems[i].pass) != p) {
                report.record(SubmissionInvariantIssue::PassRangeMismatch, i);
                break;
            }
        }
        cursor += r.count;
    }
    if (cursor != n) {
        report.record(SubmissionInvariantIssue::PassRangeMismatch, cursor);
    }

    for (std::size_t i = 0; i < n; ++i) {
        const DrawQueueItem& item = submission.sortedItems[i];
        const bool itemAlphaTest =
            item.drawState.alpha == AlphaMode::AlphaTest ||
            item.drawState.alpha == AlphaMode::AlphaTestAndBlend;
        const bool itemAlphaBlend =
            item.drawState.alpha == AlphaMode::AlphaBlend ||
            item.drawState.alpha == AlphaMode::AlphaTestAndBlend;
        const bool alphaRefFinite =
            std::isfinite(item.drawState.alphaReference) &&
            item.drawState.alphaReference >= 0.0f &&
            item.drawState.alphaReference <= 1.0f;
        const std::uint8_t unpackedAlphaRef = alphaRefFinite
            ? static_cast<std::uint8_t>(std::lround(static_cast<double>(item.drawState.alphaReference) * 255.0))
            : 0u;
        const bool itemClampAddress =
            item.drawState.addressU == AddressMode::Clamp &&
            item.drawState.addressV == AddressMode::Clamp;
        const std::uint64_t sk = item.sortKey.value;
        const bool sortKeyMismatch =
            static_cast<std::uint8_t>(item.sortKey.bucket) !=
                static_cast<std::uint8_t>((sk >> 62) & 0x3ULL) ||
            ((sk >> 59) & 0x7ULL) != static_cast<std::uint64_t>(item.blendModeCode) ||
            (((sk >> 58) & 0x1ULL) != 0ULL) != itemAlphaTest ||
            (((sk >> 57) & 0x1ULL) != 0ULL) != itemAlphaBlend ||
            ((sk >> 55) & 0x3ULL) != static_cast<std::uint64_t>(item.drawState.depth) ||
            ((sk >> 53) & 0x3ULL) != static_cast<std::uint64_t>(item.drawState.cull) ||
            ((sk >> 50) & 0x7ULL) != static_cast<std::uint64_t>(item.zFuncCode) ||
            (((sk >> 49) & 0x1ULL) != 0ULL) != item.fogEnabled ||
            (((sk >> 48) & 0x1ULL) != 0ULL) != item.lightEnabled ||
            (((sk >> 47) & 0x1ULL) != 0ULL) != itemClampAddress ||
            (alphaRefFinite &&
             static_cast<std::uint8_t>((sk >> 39) & 0xFFULL) != unpackedAlphaRef) ||
            static_cast<std::uint16_t>(sk & 0xFFFFULL) != item.materialId;
        if (static_cast<std::size_t>(item.pass) >= kVisualDrawPassCount ||
            !std::isfinite(item.cameraDistance) ||
            item.cameraDistance < 0.0f ||
            !alphaRefFinite ||
            item.drawState.addressU != item.drawState.addressV ||
            static_cast<std::uint8_t>(item.drawState.alpha) >
                static_cast<std::uint8_t>(AlphaMode::AlphaTestAndBlend) ||
            static_cast<std::uint8_t>(item.drawState.depth) >
                static_cast<std::uint8_t>(DepthMode::Disabled) ||
            static_cast<std::uint8_t>(item.drawState.cull) >
                static_cast<std::uint8_t>(CullMode::Front) ||
            static_cast<std::uint8_t>(item.drawState.vertexColor) >
                static_cast<std::uint8_t>(VertexColorMode::AlphaOnly) ||
            static_cast<std::uint8_t>(item.drawState.addressU) >
                static_cast<std::uint8_t>(AddressMode::Clamp) ||
            static_cast<std::uint8_t>(item.drawState.addressV) >
                static_cast<std::uint8_t>(AddressMode::Clamp) ||
            static_cast<std::uint8_t>(item.drawState.filter) >
                static_cast<std::uint8_t>(FilterMode::Linear) ||
            item.blendModeCode > 4u ||
            (itemAlphaBlend != (item.blendModeCode != 0u)) ||
            item.alphaFuncCode > 7u ||
            item.zFuncCode > 7u ||
            sortKeyMismatch) {
            report.record(SubmissionInvariantIssue::NonFiniteDrawItem, i);
        }
        if (i > 0u) {
            const DrawQueueItem& prev = submission.sortedItems[i - 1u];
            if (static_cast<std::uint8_t>(prev.pass) > static_cast<std::uint8_t>(item.pass) ||
                detail::drawItemPrecedes(item, prev)) {
                report.record(SubmissionInvariantIssue::ItemOrderViolation, i);
            }
        }
    }

    const DrawBatchStats expectedStats = detail::computeDrawBatchStats(submission.sortedItems);
    if (!detail::drawBatchStatsDiffsEqual(submission.stats, expectedStats)) {
        report.record(SubmissionInvariantIssue::StateDiffStatsMismatch, 0u);
    }

    const VisualFrameUniforms& u = submission.uniforms;
    const VisualFrameUniforms expectedUniforms = extractFrameUniforms(submission.frame);
    const auto eqF = [](float a, float b) noexcept {
        return std::isfinite(a) && std::isfinite(b) &&
               std::fabs(static_cast<double>(a) - static_cast<double>(b)) <= 1e-6;
    };
    const auto eqF3 = [&](const std::array<float, 3>& a, const std::array<float, 3>& b) noexcept {
        return eqF(a[0], b[0]) && eqF(a[1], b[1]) && eqF(a[2], b[2]);
    };
    const bool frameUniformsMatch =
        u.fog.hasStockFog == expectedUniforms.fog.hasStockFog &&
        u.fog.enabled == expectedUniforms.fog.enabled &&
        u.fog.packedRgb == expectedUniforms.fog.packedRgb &&
        eqF(u.fog.start, expectedUniforms.fog.start) &&
        eqF(u.fog.end, expectedUniforms.fog.end) &&
        eqF(u.fog.baseStartScaled, expectedUniforms.fog.baseStartScaled) &&
        eqF(u.fog.effectiveStartScaled, expectedUniforms.fog.effectiveStartScaled) &&
        eqF(u.fog.endScaled, expectedUniforms.fog.endScaled) &&
        eqF3(u.fog.colorRgb, expectedUniforms.fog.colorRgb) &&
        eqF3(u.fog.waterFogRgb, expectedUniforms.fog.waterFogRgb) &&
        u.lighting.minuteOfDay == expectedUniforms.lighting.minuteOfDay &&
        u.lighting.todGate == expectedUniforms.lighting.todGate &&
        eqF3(u.lighting.sunDirection, expectedUniforms.lighting.sunDirection) &&
        eqF3(u.lighting.sunColor, expectedUniforms.lighting.sunColor) &&
        eqF3(u.lighting.ambientColor, expectedUniforms.lighting.ambientColor) &&
        eqF3(u.lighting.clearColor, expectedUniforms.lighting.clearColor) &&
        eqF(u.lighting.sunElevationRad, expectedUniforms.lighting.sunElevationRad) &&
        eqF(u.lighting.sunAzimuthRad, expectedUniforms.lighting.sunAzimuthRad) &&
        eqF3(u.lighting.moonDirection, expectedUniforms.lighting.moonDirection) &&
        eqF(u.lighting.moonElevationRad, expectedUniforms.lighting.moonElevationRad) &&
        eqF(u.lighting.daylightFactor, expectedUniforms.lighting.daylightFactor) &&
        u.lighting.sunVisible == expectedUniforms.lighting.sunVisible &&
        u.lighting.moonVisible == expectedUniforms.lighting.moonVisible &&
        eqF(u.clouds.altitude, expectedUniforms.clouds.altitude) &&
        eqF(u.clouds.uvOffsetU, expectedUniforms.clouds.uvOffsetU) &&
        eqF(u.clouds.uvOffsetV, expectedUniforms.clouds.uvOffsetV) &&
        eqF(u.water.elevationRaw, expectedUniforms.water.elevationRaw) &&
        eqF(u.water.uvOffsetU, expectedUniforms.water.uvOffsetU) &&
        eqF(u.water.uvOffsetV, expectedUniforms.water.uvOffsetV) &&
        eqF(u.water.ripplePhaseRad, expectedUniforms.water.ripplePhaseRad) &&
        eqF(u.water.rippleAmplitude, expectedUniforms.water.rippleAmplitude) &&
        eqF(u.water.shorelineFoamWidthRaw, expectedUniforms.water.shorelineFoamWidthRaw) &&
        eqF(u.water.reflectivity, expectedUniforms.water.reflectivity) &&
        eqF3(u.water.waterFogRgb, expectedUniforms.water.waterFogRgb) &&
        u.weather.activeParticles == expectedUniforms.weather.activeParticles &&
        u.weather.loopVolumeDb100 == expectedUniforms.weather.loopVolumeDb100 &&
        eqF(u.weather.lightningFlash, expectedUniforms.weather.lightningFlash) &&
        u.weather.wetSurface == expectedUniforms.weather.wetSurface &&
        u.weather.lightningActive == expectedUniforms.weather.lightningActive;
    if (!frameUniformsMatch) {
        report.record(SubmissionInvariantIssue::FrameUniformMismatch, 0u);
    }
    const auto allFinite3 = [](const std::array<float, 3>& v) noexcept {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    };
    const auto allUnitColor3 = [](const std::array<float, 3>& v) noexcept {
        return std::isfinite(v[0]) && v[0] >= 0.0f && v[0] <= 1.0f &&
               std::isfinite(v[1]) && v[1] >= 0.0f && v[1] <= 1.0f &&
               std::isfinite(v[2]) && v[2] >= 0.0f && v[2] <= 1.0f;
    };
    const auto isZeroDir3 = [](const std::array<float, 3>& v) noexcept {
        return v[0] == 0.0f && v[1] == 0.0f && v[2] == 0.0f;
    };
    const auto isUnitDir3 = [](const std::array<float, 3>& v) noexcept {
        const double vx = static_cast<double>(v[0]);
        const double vy = static_cast<double>(v[1]);
        const double vz = static_cast<double>(v[2]);
        const double lenSq = vx * vx + vy * vy + vz * vz;
        return std::isfinite(lenSq) && std::fabs(lenSq - 1.0) <= 1e-2;
    };
    const auto isAntipodal3 = [](const std::array<float, 3>& a,
                                 const std::array<float, 3>& b) noexcept {
        return std::fabs(static_cast<double>(a[0]) + static_cast<double>(b[0])) <= 1e-4 &&
               std::fabs(static_cast<double>(a[1]) + static_cast<double>(b[1])) <= 1e-4 &&
               std::fabs(static_cast<double>(a[2]) + static_cast<double>(b[2])) <= 1e-4;
    };
    constexpr double kMaxElevationRad = static_cast<double>(kPiF) * 0.5 + 1e-4;
    const double sunElD = static_cast<double>(u.lighting.sunElevationRad);
    const double sunAzD = static_cast<double>(u.lighting.sunAzimuthRad);
    const double moonElD = static_cast<double>(u.lighting.moonElevationRad);
    const double expectedCosEl = std::cos(sunElD);
    const double expectedDaylight =
        std::clamp((static_cast<double>(u.lighting.sunDirection[1]) + 0.12) / 0.62, 0.0, 1.0);
    const bool sunVisibilityMismatch =
        (u.lighting.sunVisible && u.lighting.sunDirection[1] < -0.05f - 1e-4f) ||
        (!u.lighting.sunVisible && u.lighting.sunDirection[1] > -0.05f + 1e-4f);
    const bool moonVisibilityMismatch =
        (u.lighting.moonVisible && u.lighting.moonDirection[1] < -0.05f - 1e-4f) ||
        (!u.lighting.moonVisible && u.lighting.moonDirection[1] > -0.05f + 1e-4f);
    if (u.fog.packedRgb > 0x00FFFFFFu ||
        (u.fog.enabled && !u.fog.hasStockFog) ||
        !std::isfinite(u.fog.start) ||
        u.fog.start < 0.0f ||
        !std::isfinite(u.fog.end) ||
        u.fog.end < u.fog.start ||
        !std::isfinite(u.fog.baseStartScaled) ||
        u.fog.baseStartScaled < 0.0f ||
        !std::isfinite(u.fog.effectiveStartScaled) ||
        u.fog.effectiveStartScaled < 0.0f ||
        !std::isfinite(u.fog.endScaled) ||
        u.fog.endScaled < 0.0f ||
        u.fog.endScaled < u.fog.effectiveStartScaled ||
        !allUnitColor3(u.fog.colorRgb) ||
        !allUnitColor3(u.fog.waterFogRgb) ||
        !allFinite3(u.lighting.sunDirection) ||
        isZeroDir3(u.lighting.sunDirection) ||
        !isUnitDir3(u.lighting.sunDirection) ||
        !std::isfinite(u.lighting.sunElevationRad) ||
        std::fabs(sunElD) > kMaxElevationRad ||
        std::fabs(std::sin(sunElD) - static_cast<double>(u.lighting.sunDirection[1])) > 1e-3 ||
        !std::isfinite(u.lighting.sunAzimuthRad) ||
        sunAzD < -1e-4 ||
        sunAzD > static_cast<double>(kTwoPiF) + 1e-4 ||
        std::fabs(static_cast<double>(u.lighting.sunDirection[0]) * std::cos(sunAzD) -
                  static_cast<double>(u.lighting.sunDirection[2]) * std::sin(sunAzD)) > 1e-3 ||
        std::fabs(std::hypot(static_cast<double>(u.lighting.sunDirection[0]),
                             static_cast<double>(u.lighting.sunDirection[2])) -
                  std::fabs(expectedCosEl)) > 1e-3 ||
        !allFinite3(u.lighting.moonDirection) ||
        isZeroDir3(u.lighting.moonDirection) ||
        !isUnitDir3(u.lighting.moonDirection) ||
        !isAntipodal3(u.lighting.sunDirection, u.lighting.moonDirection) ||
        !std::isfinite(u.lighting.moonElevationRad) ||
        std::fabs(moonElD) > kMaxElevationRad ||
        std::fabs(moonElD + sunElD) > 1e-4 ||
        std::fabs(std::sin(moonElD) - static_cast<double>(u.lighting.moonDirection[1])) > 1e-3 ||
        sunVisibilityMismatch ||
        moonVisibilityMismatch ||
        u.lighting.minuteOfDay < 0 ||
        u.lighting.minuteOfDay >= pp::kStockMinutesPerDay ||
        !std::isfinite(u.lighting.daylightFactor) ||
        u.lighting.daylightFactor < 0.0f || u.lighting.daylightFactor > 1.0f ||
        std::fabs(static_cast<double>(u.lighting.daylightFactor) - expectedDaylight) > 1e-3 ||
        !allUnitColor3(u.lighting.sunColor) ||
        !allUnitColor3(u.lighting.ambientColor) ||
        !allUnitColor3(u.lighting.clearColor) ||
        !std::isfinite(u.clouds.altitude) ||
        !std::isfinite(u.clouds.uvOffsetU) ||
        !std::isfinite(u.clouds.uvOffsetV) ||
        !std::isfinite(u.water.elevationRaw) ||
        !std::isfinite(u.water.uvOffsetU) ||
        !std::isfinite(u.water.uvOffsetV) ||
        !std::isfinite(u.water.ripplePhaseRad) ||
        !std::isfinite(u.water.rippleAmplitude) ||
        u.water.rippleAmplitude < 0.0f ||
        !std::isfinite(u.water.shorelineFoamWidthRaw) ||
        u.water.shorelineFoamWidthRaw < 0.0f ||
        !std::isfinite(u.water.reflectivity) ||
        u.water.reflectivity < 0.0f || u.water.reflectivity > 1.0f ||
        !allUnitColor3(u.water.waterFogRgb) ||
        u.weather.activeParticles < 0 ||
        u.weather.loopVolumeDb100 < -10000 ||
        u.weather.loopVolumeDb100 > 0 ||
        !std::isfinite(u.weather.lightningFlash) ||
        u.weather.lightningFlash < 0.0f ||
        u.weather.lightningFlash > 1.0f ||
        u.weather.lightningActive != (u.weather.lightningFlash > 0.0f) ||
        !std::isfinite(submission.frame.anim.dinoNormalizedTime) ||
        submission.frame.anim.dinoNormalizedTime < 0.0f ||
        submission.frame.anim.dinoNormalizedTime > 1.0f ||
        !std::isfinite(submission.frame.anim.dinoBlendWeight) ||
        submission.frame.anim.dinoBlendWeight < 0.0f ||
        submission.frame.anim.dinoBlendWeight > 1.0f ||
        static_cast<std::uint8_t>(submission.frame.anim.dinoState) >
            static_cast<std::uint8_t>(DinoAnimState::Death) ||
        (submission.frame.anim.dinoKey != dinoAnimKey(submission.frame.anim.dinoState)) ||
        (submission.frame.anim.dinoTerminalDeath &&
         submission.frame.anim.dinoState != DinoAnimState::Death) ||
        static_cast<std::uint8_t>(submission.frame.anim.weaponState) >
            static_cast<std::uint8_t>(WeaponAnimState::Lower) ||
        (submission.frame.anim.weaponKey != weaponAnimKey(submission.frame.anim.weaponState)) ||
        (submission.frame.anim.weaponBusy !=
         (submission.frame.anim.weaponState != WeaponAnimState::Idle &&
          !submission.frame.anim.weaponLowered)) ||
        !std::isfinite(submission.frame.anim.weaponNormalizedTime) ||
        submission.frame.anim.weaponNormalizedTime < 0.0f ||
        submission.frame.anim.weaponNormalizedTime > 1.0f) {
        report.record(SubmissionInvariantIssue::NonFiniteUniform, 0u);
    }

    for (std::size_t i = 0; i < submission.floraInstances.size(); ++i) {
        const EvaluatedFloraInstance& f = submission.floraInstances[i];
        if (!std::isfinite(f.renderYRaw) ||
            !std::isfinite(f.waveBobOffsetRaw) ||
            !std::isfinite(f.windSwayOffset) ||
            !std::isfinite(f.billboardAlpha) || f.billboardAlpha < 0.0f || f.billboardAlpha > 1.0f ||
            (f.visible && f.billboardAlpha <= 0.0f) ||
            (!f.floatingOnWater && f.waveBobOffsetRaw != 0.0f) ||
            (f.floatingOnWater &&
             (std::fabs(static_cast<double>(f.waveBobOffsetRaw)) >
                  static_cast<double>(u.water.rippleAmplitude) + 1e-5 ||
              static_cast<double>(f.renderYRaw) <
                  static_cast<double>(u.water.elevationRaw) +
                      static_cast<double>(kVegetationFloatingWaterClearanceRaw) - 1e-5)) ||
            (!f.visible && (f.billboardAlpha != 0.0f || f.floatingOnWater ||
                            f.waveBobOffsetRaw != 0.0f || f.windSwayOffset != 0.0f ||
                            f.shorelineFoam != 0.0f)) ||
            !std::isfinite(f.shorelineFoam) || f.shorelineFoam < 0.0f || f.shorelineFoam > 1.0f) {
            report.record(SubmissionInvariantIssue::InvalidFloraInstance, i);
        }
    }

    std::size_t sunCount = 0u;
    std::size_t moonCount = 0u;
    for (std::size_t i = 0; i < submission.celestialDraws.size(); ++i) {
        const CelestialObjectDrawDesc& c = submission.celestialDraws[i];
        if (c.type == CelestialObjectType::Sun) {
            ++sunCount;
        } else if (c.type == CelestialObjectType::Moon) {
            ++moonCount;
        }
        const bool visibilityMismatch =
            (c.type == CelestialObjectType::Sun && !u.lighting.sunVisible) ||
            (c.type == CelestialObjectType::Moon && !u.lighting.moonVisible);
        const bool duplicateBody =
            (c.type == CelestialObjectType::Sun && sunCount > 1u) ||
            (c.type == CelestialObjectType::Moon && moonCount > 1u);
        const bool zeroDir = allFinite3(c.direction) && isZeroDir3(c.direction);
        const bool transformMismatch =
            (c.type == CelestialObjectType::Sun &&
             (!eqF(c.elevationRad, u.lighting.sunElevationRad) ||
              !eqF3(c.direction, u.lighting.sunDirection))) ||
            (c.type == CelestialObjectType::Moon &&
             (!eqF(c.elevationRad, u.lighting.moonElevationRad) ||
              !eqF3(c.direction, u.lighting.moonDirection)));
        const bool validTextureStem =
            (c.type == CelestialObjectType::Sun &&
             (c.textureStem == kStockSunTextureStems[0] ||
              c.textureStem == kStockSunTextureStems[1])) ||
            (c.type == CelestialObjectType::Moon &&
             (c.textureStem == kStockMoonTextureStems[0] ||
              c.textureStem == kStockMoonTextureStems[1]));
        if ((c.type != CelestialObjectType::Sun && c.type != CelestialObjectType::Moon) ||
            visibilityMismatch ||
            duplicateBody ||
            c.textureStem.empty() ||
            !validTextureStem ||
            !allFinite3(c.direction) ||
            zeroDir ||
            !std::isfinite(c.elevationRad) ||
            std::fabs(c.elevationRad) > kMaxElevationRad ||
            transformMismatch ||
            !std::isfinite(c.opacity) || c.opacity <= 0.0f || c.opacity > 1.0f) {
            report.record(SubmissionInvariantIssue::InvalidCelestialDraw, i);
        }
    }

    if (submission.weatherRender.has_value()) {
        const WeatherRenderDesc& w = *submission.weatherRender;
        const double sx = static_cast<double>(w.streakSlopeXZ[0]);
        const double sz = static_cast<double>(w.streakSlopeXZ[1]);
        const double wx = static_cast<double>(w.windVelocityXZ[0]);
        const double wz = static_cast<double>(w.windVelocityXZ[1]);
        const double slopeWindCross = sx * wz - sz * wx;
        const double slopeWindScale = std::max(
            1.0,
            std::fabs(sx * wz) + std::fabs(sz * wx));
        const double fallMps = static_cast<double>(w.fallRateMps);
        const bool slopeExceedsWind =
            fallMps > 0.0 &&
            (std::fabs(sx) * fallMps > std::fabs(wx) * (1.0 + 1e-4) + 1e-6 ||
             std::fabs(sz) * fallMps > std::fabs(wz) * (1.0 + 1e-4) + 1e-6);
        if (w.activeParticles < 0 ||
            (w.active && w.activeParticles <= 0) ||
            (!w.textureName.empty() && w.active != (w.activeParticles > 0)) ||
            (w.active && w.isSprite && (w.textureName.empty() || w.textureScale <= 0.0f)) ||
            (w.active && !w.isSprite && w.maxLengthMeters <= 0.0f) ||
            (w.active && w.boxSizeMeters <= 0.0f) ||
            !std::isfinite(w.boxSizeMeters) || w.boxSizeMeters < 0.0f ||
            !std::isfinite(w.fallRateMps) || w.fallRateMps < 0.0f ||
            !std::isfinite(w.dropRange) || w.dropRange < 0.0f ||
            !std::isfinite(w.textureScale) || w.textureScale < 0.0f ||
            !std::isfinite(w.minLengthMeters) || w.minLengthMeters < 0.0f ||
            !std::isfinite(w.maxLengthMeters) || w.maxLengthMeters < w.minLengthMeters ||
            w.intensityRange < 0 ||
            !std::isfinite(w.driftXZ[0]) || !std::isfinite(w.driftXZ[1]) ||
            !std::isfinite(w.windVelocityXZ[0]) || !std::isfinite(w.windVelocityXZ[1]) ||
            !std::isfinite(w.streakSlopeXZ[0]) || !std::isfinite(w.streakSlopeXZ[1]) ||
            (w.fallRateMps == 0.0f && (w.streakSlopeXZ[0] != 0.0f || w.streakSlopeXZ[1] != 0.0f)) ||
            (w.windVelocityXZ[0] == 0.0f && w.streakSlopeXZ[0] != 0.0f) ||
            (w.windVelocityXZ[1] == 0.0f && w.streakSlopeXZ[1] != 0.0f) ||
            (wx * sx < -1e-6) ||
            (wz * sz < -1e-6) ||
            std::fabs(slopeWindCross) > 1e-4 * slopeWindScale ||
            slopeExceedsWind ||
            !std::isfinite(w.lightningFlash) || w.lightningFlash < 0.0f || w.lightningFlash > 1.0f ||
            w.lightningActive != (w.lightningFlash > 0.0f) ||
            w.activeParticles != u.weather.activeParticles ||
            w.wetSurface != u.weather.wetSurface ||
            w.lightningActive != u.weather.lightningActive ||
            std::fabs(w.lightningFlash - u.weather.lightningFlash) > 1e-6f) {
            report.record(SubmissionInvariantIssue::InvalidWeatherRender, 0u);
        }
    }

    return report;
}

} // namespace pp::visuals
