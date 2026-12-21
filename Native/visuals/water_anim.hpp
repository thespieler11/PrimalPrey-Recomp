#pragma once

#include "assets.hpp"
#include "core/vegetation.hpp"
#include "visuals/weather_sky.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pp::visuals {

// Water surface/reflection parameters and deterministic dinosaur/weapon animation
// state transitions for Primal Prey 1.0.0.1.
//
// Evidence citations (image base 0x00400000, SHA-256 4FE6AEB8...B6278):
//   Water & floating vegetation:
//   - 0x005FE4F4: "GroundTexture-Water1--24-0"
//   - 0x005FB7D0: "MiscTextures-Water--24-0"
//   - 0x005FEDD8: "FOG-WaterRGB"
//   - 0x005ED7B4, 0x005ED8DC, 0x005FE8F0: "ClipToWater"
//   - 0x005FAC9C, 0x005FACC0: "footstep-water01", "footstep-water02"
//   - 0x005FE854: "Hunt_Init2::Generating Water..."
//   - Reused from core/vegetation.hpp:
//       kVegetationSurfaceMaskWater (0x43u),
//       kVegetationFloatingWaterClearanceRaw (0.0625f),
//       kVegetationFloatingWaterProbeRadiusRaw (0.75f),
//       kVegetationFloatingWaterMaxProbeStepRaw (0.5)
//
//   Animation string keys:
//   - 0x005F2884: "Animwalk"
//   - 0x005F2898: "Animrun"
//   - 0x005F28A0: "Animroar"
//   - 0x005F28B8: "Animstunned"
//   - 0x005F28DC: "Animsleep"
//   - 0x005F20E4 / 0x005F6F80: "Anim_Load"
//   - 0x005F20FC / 0x005F6F98: "Anim_Open2Load"
//   - 0x005F210C / 0x005F6FA8: "Anim_Load2Open"
//   - 0x005F3894: "reload_raise"
//   - 0x005F398C: "reload_lower"

inline constexpr std::string_view kWaterGroundTexture = "GroundTexture-Water1--24-0";
inline constexpr std::string_view kWaterMiscTexture = "MiscTextures-Water--24-0";
inline constexpr std::string_view kWaterFogTag = "FOG-WaterRGB";
inline constexpr std::string_view kClipToWaterTag = "ClipToWater";

// ---------------------------------------------------------------------------
// 1. Water Surface, Ripple/Foam & Floating Vegetation Clearance State
// ---------------------------------------------------------------------------

struct WaterSurfaceState {
    float elevationRaw = 0.0f;
    float uvOffsetU = 0.0f;
    float uvOffsetV = 0.0f;
    float ripplePhaseRad = 0.0f;
    float rippleAmplitude = 0.04f;      // PLACEHOLDER: pending original binary parity
    float shorelineFoamWidthRaw = 0.5f; // PLACEHOLDER: pending original binary parity
    float windScrollScale = 0.04f;      // PLACEHOLDER: pending original binary parity
    float reflectivity = 0.45f;         // PLACEHOLDER: pending original binary parity
    // Default FOG-WaterRGB from stock dawn/day/night skybox *_top.stx tags (19, 17, 35);
    // dusk/dusk2 override to (240, 213, 188) via applyWaterFogRgb().
    std::array<float, 3> waterFogRgb{19.0f / 255.0f, 17.0f / 255.0f, 35.0f / 255.0f};

    void step(const WindState& wind, float precipitation, float dtSec) noexcept {
        const float dt = (std::isfinite(dtSec) && dtSec > 0.0f) ? dtSec : 0.0f;
        const float safeWindScroll = std::isfinite(windScrollScale) ? windScrollScale : 0.0f;
        const float baseU = std::isfinite(uvOffsetU) ? uvOffsetU : 0.0f;
        const float baseV = std::isfinite(uvOffsetV) ? uvOffsetV : 0.0f;
        const auto v = wind.velocityXZ();
        const float vx = std::isfinite(v[0]) ? v[0] : 0.0f;
        const float vz = std::isfinite(v[1]) ? v[1] : 0.0f;
        const double nextU = static_cast<double>(baseU) +
            (static_cast<double>(vx) * static_cast<double>(safeWindScroll) + 0.02) *
                static_cast<double>(dt);
        const double nextV = static_cast<double>(baseV) +
            (static_cast<double>(vz) * static_cast<double>(safeWindScroll) + 0.01) *
                static_cast<double>(dt);
        double remU = std::isfinite(nextU) ? std::fmod(nextU, 1.0) : 0.0;
        double remV = std::isfinite(nextV) ? std::fmod(nextV, 1.0) : 0.0;
        if (remU < 0.0) {
            remU += 1.0;
        }
        if (remV < 0.0) {
            remV += 1.0;
        }
        uvOffsetU = static_cast<float>(remU);
        uvOffsetV = static_cast<float>(remV);
        if (uvOffsetU >= 1.0f) {
            uvOffsetU = 0.0f;
        }
        if (uvOffsetV >= 1.0f) {
            uvOffsetV = 0.0f;
        }

        const float safeWindSpeed = (std::isfinite(wind.speedMps) && wind.speedMps >= 0.0f)
            ? wind.speedMps
            : 0.0f;
        const float safePrecip = std::isfinite(precipitation)
            ? std::clamp(precipitation, 0.0f, 1.0f)
            : 0.0f;
        const double windBoost = 1.0 + static_cast<double>(safeWindSpeed) * 0.2;
        const double rainBoost = 1.0 + static_cast<double>(safePrecip) * 1.5;
        const float basePhase = std::isfinite(ripplePhaseRad) ? ripplePhaseRad : 0.0f;
        const double nextPhase = static_cast<double>(basePhase) +
            static_cast<double>(dt) * 2.2 * windBoost * rainBoost;
        constexpr double kTwoPiD = 6.28318530717958647692;
        double remPhase = std::isfinite(nextPhase) ? std::fmod(nextPhase, kTwoPiD) : 0.0;
        if (remPhase < 0.0) {
            remPhase += kTwoPiD;
        }
        ripplePhaseRad = static_cast<float>(remPhase);
        if (ripplePhaseRad >= kTwoPiF) {
            ripplePhaseRad = 0.0f;
        }
    }

    // Shoreline foam intensity [0..1] based on water depth (waterY - groundY).
    float shorelineFoamFactor(float groundYRaw) const noexcept {
        if (!std::isfinite(elevationRaw) || !std::isfinite(groundYRaw) ||
            !std::isfinite(shorelineFoamWidthRaw) || shorelineFoamWidthRaw <= 0.0f) {
            return 0.0f;
        }
        const double depthD = static_cast<double>(elevationRaw) - static_cast<double>(groundYRaw);
        if (depthD <= 0.0) {
            return 0.0f;
        }
        const double ratio = depthD / static_cast<double>(shorelineFoamWidthRaw);
        const double t = 1.0 - std::clamp(ratio, 0.0, 1.0);
        const double safePhase = std::isfinite(ripplePhaseRad) ? static_cast<double>(ripplePhaseRad) : 0.0;
        const double wave = 0.75 + 0.25 * std::sin(safePhase);
        return static_cast<float>(std::clamp(t * wave, 0.0, 1.0));
    }

    // Applies parsed skybox .stx FOG-WaterRGB (0x005FEDD8) when present.
    void applyWaterFogRgb(const std::optional<StockRgb8>& rgb8) noexcept {
        if (!rgb8.has_value()) {
            return;
        }
        waterFogRgb = {
            static_cast<float>((*rgb8)[0]) / 255.0f,
            static_cast<float>((*rgb8)[1]) / 255.0f,
            static_cast<float>((*rgb8)[2]) / 255.0f,
        };
    }

    // Convenience helper to apply the latest SkyTodFrame water fog color.
    void applySkyTodFrame(const SkyTodFrame& frame) noexcept {
        applyWaterFogRgb(frame.waterFogRgb);
    }

    // Schlick-style Fresnel reflection factor [0..1] from cosine of view angle to surface normal.
    float reflectionFactor(float cosViewAngle) const noexcept {
        const double c = std::isfinite(cosViewAngle)
            ? std::clamp(static_cast<double>(cosViewAngle), 0.0, 1.0)
            : 0.0;
        const double oneMinus = 1.0 - c;
        const double p5 = oneMinus * oneMinus * oneMinus * oneMinus * oneMinus;
        const double r = std::isfinite(reflectivity)
            ? std::clamp(static_cast<double>(reflectivity), 0.0, 1.0)
            : 0.0;
        return static_cast<float>(std::clamp(r + (1.0 - r) * p5, 0.0, 1.0));
    }
};

// Planar water reflection & fog-tint parameters derived from WaterSurfaceState
// and SkyTodFrame for renderer backend binding.
// Grounded in:
//   - 0x005FE4F4: "GroundTexture-Water1--24-0"
//   - 0x005FB7D0: "MiscTextures-Water--24-0"
//   - 0x005FEDD8: "FOG-WaterRGB"
//   - 0x005FE854: "Hunt_Init2::Generating Water..."
struct WaterReflectionParams {
    float planeElevationRaw = 0.0f;
    float mirroredCameraYRaw = 0.0f;
    float fresnelFactor = 0.45f;
    float ripplePhaseRad = 0.0f;
    float rippleAmplitude = 0.04f;
    float uvOffsetU = 0.0f;
    float uvOffsetV = 0.0f;
    std::array<float, 3> reflectionTintRgb{1.0f, 1.0f, 1.0f};
    std::array<float, 3> waterFogRgb{19.0f / 255.0f, 17.0f / 255.0f, 35.0f / 255.0f};
    bool cameraUnderwater = false;
};

inline WaterReflectionParams buildWaterReflectionParams(
    const WaterSurfaceState& water,
    const SkyTodFrame& sky,
    float cameraYRaw,
    float cameraCosViewAngle) noexcept {
    WaterReflectionParams out{};
    const float safeElevation = std::isfinite(water.elevationRaw) ? water.elevationRaw : 0.0f;
    const float safeCameraY = std::isfinite(cameraYRaw) ? cameraYRaw : safeElevation;
    out.planeElevationRaw = safeElevation;
    const double mirroredYD =
        2.0 * static_cast<double>(safeElevation) - static_cast<double>(safeCameraY);
    out.mirroredCameraYRaw =
        (std::isfinite(mirroredYD) &&
         std::abs(mirroredYD) <= static_cast<double>(std::numeric_limits<float>::max()))
            ? static_cast<float>(mirroredYD)
            : safeElevation;
    out.cameraUnderwater = (safeCameraY < safeElevation);
    out.fresnelFactor = out.cameraUnderwater ? 1.0f : water.reflectionFactor(cameraCosViewAngle);
    out.ripplePhaseRad = std::isfinite(water.ripplePhaseRad) ? water.ripplePhaseRad : 0.0f;
    out.rippleAmplitude = (std::isfinite(water.rippleAmplitude) && water.rippleAmplitude >= 0.0f)
        ? water.rippleAmplitude
        : 0.0f;
    out.uvOffsetU = std::isfinite(water.uvOffsetU) ? water.uvOffsetU : 0.0f;
    out.uvOffsetV = std::isfinite(water.uvOffsetV) ? water.uvOffsetV : 0.0f;
    for (std::size_t i = 0; i < 3; ++i) {
        out.waterFogRgb[i] = std::isfinite(water.waterFogRgb[i])
            ? std::clamp(water.waterFogRgb[i], 0.0f, 1.0f)
            : 0.0f;
    }

    // Blend sky clear color toward water fog RGB by Fresnel factor.
    // PLACEHOLDER: pending original binary parity (exact reflection tint weighting).
    const double blend = std::clamp(static_cast<double>(out.fresnelFactor), 0.0, 1.0);
    for (std::size_t i = 0; i < 3; ++i) {
        const double skyC = std::isfinite(sky.lighting.clearColor[i])
            ? std::clamp(static_cast<double>(sky.lighting.clearColor[i]), 0.0, 1.0)
            : 0.0;
        const double fogC = static_cast<double>(out.waterFogRgb[i]);
        out.reflectionTintRgb[i] = static_cast<float>(
            std::clamp(fogC * (1.0 - blend) + skyC * blend, 0.0, 1.0));
    }
    return out;
}

// Computes floating plant Y elevation using verified Stock 1.0.0.1 ClipToWater clearance.
inline float computeFloatingWaterY(float waterElevationRaw, float candidateWaterRaw) noexcept {
    if (!std::isfinite(waterElevationRaw)) {
        return kVegetationFloatingWaterClearanceRaw;
    }
    if (!std::isfinite(candidateWaterRaw)) {
        return waterElevationRaw + kVegetationFloatingWaterClearanceRaw;
    }
    const double delta = std::abs(static_cast<double>(candidateWaterRaw) - static_cast<double>(waterElevationRaw));
    const double baseD = (delta <= static_cast<double>(kVegetationFloatingWaterMaxProbeStepRaw))
        ? static_cast<double>(std::max(waterElevationRaw, candidateWaterRaw))
        : static_cast<double>(waterElevationRaw);
    const double outD = baseD + static_cast<double>(kVegetationFloatingWaterClearanceRaw);
    if (!std::isfinite(outD)) {
        return std::numeric_limits<float>::max();
    }
    return static_cast<float>(std::min(outD, static_cast<double>(std::numeric_limits<float>::max())));
}

// Floating water-plant / shoreline clearance evaluation grounded in Stock 1.0.0.1
// ClipToWater (0x005ED7B4/0x005FE8F0) and core/vegetation.hpp constants.
struct FloatingFloraPlacement {
    float renderYRaw = 0.0f;
    float waterDepthRaw = 0.0f;
    float shorelineFoam = 0.0f;
    float probeRadiusRaw = kVegetationFloatingWaterProbeRadiusRaw;
    bool submerged = false;
    bool usesWaterSurface = false;
};

// Returns true for known Stock 1.0.0.1 floating water plant stems (explicit "ClipToWater" SSM tag:
// Lilly_pad.SSM, Lilly_Blossom.SSM).
inline bool isFloatingWaterPlantStem(std::string_view stemOrPath) noexcept {
    const std::string low = detail::toLowerAscii(stemOrPath);
    return low.find("lilly_pad") != std::string::npos ||
           low.find("lilly_blossom") != std::string::npos ||
           low.find("lily_pad") != std::string::npos ||
           low.find("lily_blossom") != std::string::npos;
}

// Evaluates placement elevation, depth, and shoreline foam for a floating plant over a water cell
// (surface mask kVegetationSurfaceMaskWater = 0x43u).
inline FloatingFloraPlacement evaluateFloatingWaterPlacement(
    const WaterSurfaceState& water,
    float groundYRaw,
    float candidateWaterRaw,
    std::uint8_t surfaceCode = kVegetationSurfaceMaskWater) noexcept {
    FloatingFloraPlacement out{};
    out.probeRadiusRaw = kVegetationFloatingWaterProbeRadiusRaw;
    out.usesWaterSurface = (surfaceCode == kVegetationSurfaceMaskWater);
    const float safeGroundY = std::isfinite(groundYRaw) ? groundYRaw : 0.0f;
    if (!out.usesWaterSurface) {
        out.renderYRaw = safeGroundY;
        return out;
    }
    const float safeWaterY = std::isfinite(water.elevationRaw) ? water.elevationRaw : 0.0f;
    const double depthD = static_cast<double>(safeWaterY) - static_cast<double>(safeGroundY);
    out.waterDepthRaw = (depthD > 0.0)
        ? static_cast<float>(std::min(depthD, static_cast<double>(std::numeric_limits<float>::max())))
        : 0.0f;
    out.submerged = (depthD > 0.0);
    out.renderYRaw = out.submerged
        ? computeFloatingWaterY(safeWaterY, candidateWaterRaw)
        : safeGroundY;
    out.shorelineFoam = water.shorelineFoamFactor(safeGroundY);
    return out;
}

// Billboard/vegetation LOD visibility check using verified Stock 1.0.0.1 distance
// kVegetationLodDistanceRaw (56.25f raw / 900.0f scaled world units at 0x005FCE14).
inline bool isWithinVegetationLodDistance(float distanceRaw) noexcept {
    return distanceRaw >= 0.0f && distanceRaw <= kVegetationLodDistanceRaw;
}

// Computes a smooth billboard fade factor [0..1] across the trailing 15% of
// kVegetationLodDistanceRaw (returns 0 beyond the cutoff).
inline float evaluateVegetationBillboardAlpha(float distanceRaw) noexcept {
    if (!std::isfinite(distanceRaw) || distanceRaw < 0.0f || distanceRaw > kVegetationLodDistanceRaw) {
        return 0.0f;
    }
    constexpr double kLodD = static_cast<double>(kVegetationLodDistanceRaw);
    constexpr double kFadeStartD = kLodD * 0.85;
    const double distD = static_cast<double>(distanceRaw);
    if (distD <= kFadeStartD) {
        return 1.0f;
    }
    constexpr double kSpanD = kLodD - kFadeStartD;
    return static_cast<float>(std::clamp(1.0 - (distD - kFadeStartD) / kSpanD, 0.0, 1.0));
}

// Advances sky/TOD/cloud/weather rig and water surface in one synchronized step.
inline const SkyTodFrame& stepEnvironment(SkyTodRig& rig,
                                          WaterSurfaceState& water,
                                          std::int32_t minuteOfDay,
                                          float dtSec,
                                          const WindState& wind) {
    const SkyTodFrame& frame = rig.update(minuteOfDay, dtSec, wind);
    water.step(wind, rig.weather.precipitation, dtSec);
    water.applySkyTodFrame(frame);
    return frame;
}

// ---------------------------------------------------------------------------
// 2. Dinosaur Animation State Machine
// ---------------------------------------------------------------------------

enum class DinoAnimState : std::uint8_t {
    Idle = 0,
    Walk = 1,    // "Animwalk"    (0x005F2884)
    Run = 2,     // "Animrun"     (0x005F2898)
    Roar = 3,    // "Animroar"    (0x005F28A0)
    Attack = 4,
    Hurt = 5,
    Stunned = 6, // "Animstunned" (0x005F28B8)
    Sleep = 7,   // "Animsleep"   (0x005F28DC)
    Death = 8,
};

constexpr std::string_view dinoAnimKey(DinoAnimState state) noexcept {
    switch (state) {
        case DinoAnimState::Idle:    return "Animidle";
        case DinoAnimState::Walk:    return "Animwalk";
        case DinoAnimState::Run:     return "Animrun";
        case DinoAnimState::Roar:    return "Animroar";
        case DinoAnimState::Attack:  return "Animattack";
        case DinoAnimState::Hurt:    return "Animhurt";
        case DinoAnimState::Stunned: return "Animstunned";
        case DinoAnimState::Sleep:   return "Animsleep";
        case DinoAnimState::Death:   return "Animdeath";
    }
    return "Animidle";
}

struct DinoAnimClipSpec {
    float durationSec = 1.0f; // PLACEHOLDER: pending original binary parity (.ssm frame counts)
    float blendInSec = 0.15f; // PLACEHOLDER: pending original binary parity
    bool looping = true;
    std::size_t keyCount = 0; // Populated when derived from a real .ssm Clip
};

// Exact animation timing metadata extracted from a parsed pp::Model (.ssm).
struct SsmClipTiming {
    std::string name;
    std::size_t keyCount = 0;
    float totalDurationSec = 0.0f;
    float averageKeyDurationSec = 0.0f;
};

inline std::vector<SsmClipTiming> extractClipTimings(const std::vector<Clip>& clips) {
    std::vector<SsmClipTiming> out;
    out.reserve(clips.size());
    for (const auto& clip : clips) {
        SsmClipTiming timing{};
        timing.name = clip.name;
        timing.keyCount = clip.keys.size();
        double totalD = 0.0;
        for (float d : clip.duration) {
            if (std::isfinite(d) && d > 0.0f) {
                totalD += static_cast<double>(d);
            }
        }
        const double maxF = static_cast<double>(std::numeric_limits<float>::max());
        const double clampedTotal = std::isfinite(totalD) ? std::min(totalD, maxF) : maxF;
        timing.totalDurationSec = static_cast<float>(clampedTotal);
        if (timing.keyCount > 0) {
            const double avgD = clampedTotal / static_cast<double>(timing.keyCount);
            timing.averageKeyDurationSec =
                (std::isfinite(avgD) && avgD <= maxF) ? static_cast<float>(avgD) : 0.0f;
        } else {
            timing.averageKeyDurationSec = 0.0f;
        }
        out.push_back(std::move(timing));
    }
    return out;
}

inline std::vector<SsmClipTiming> extractSsmClipTimings(const Model& model) {
    return extractClipTimings(model.clips);
}

inline constexpr std::size_t dinoAnimStateIndex(DinoAnimState state) noexcept {
    return static_cast<std::size_t>(state);
}

constexpr DinoAnimClipSpec defaultDinoClipSpec(DinoAnimState state) noexcept {
    // Durations grounded in corpus .ssm medians (gastonia, triceratops, troodon, t_rex, utahraptor);
    // Hurt is grounded in quetzalcoatlus.SSM (1.60s / 16k), the only corpus dino with an Animhurt clip.
    // Blend-in durations and Sleep duration remain placeholders pending original binary parity.
    switch (state) {
        case DinoAnimState::Idle:    return {3.00f, 0.20f, true};
        case DinoAnimState::Walk:    return {1.76f, 0.15f, true};
        case DinoAnimState::Run:     return {0.88f, 0.12f, true};
        case DinoAnimState::Roar:    return {4.00f, 0.15f, false};
        case DinoAnimState::Attack:  return {1.65f, 0.10f, false};
        case DinoAnimState::Hurt:    return {1.60f, 0.08f, false, 16};
        case DinoAnimState::Stunned: return {3.00f, 0.15f, true};
        case DinoAnimState::Sleep:   return {3.00f, 0.35f, true};  // PLACEHOLDER: pending original binary parity
        case DinoAnimState::Death:   return {2.80f, 0.10f, false};
    }
    return {1.0f, 0.15f, true};
}

struct DinoAnimClipTable {
    std::array<DinoAnimClipSpec, 9> specs{{
        defaultDinoClipSpec(DinoAnimState::Idle),
        defaultDinoClipSpec(DinoAnimState::Walk),
        defaultDinoClipSpec(DinoAnimState::Run),
        defaultDinoClipSpec(DinoAnimState::Roar),
        defaultDinoClipSpec(DinoAnimState::Attack),
        defaultDinoClipSpec(DinoAnimState::Hurt),
        defaultDinoClipSpec(DinoAnimState::Stunned),
        defaultDinoClipSpec(DinoAnimState::Sleep),
        defaultDinoClipSpec(DinoAnimState::Death),
    }};
    std::array<bool, 9> fromSsm{};
    std::array<std::string, 9> sourceClipNames{};
    std::size_t matchedCount = 0;

    const DinoAnimClipSpec& get(DinoAnimState state) const noexcept {
        return specs[dinoAnimStateIndex(state)];
    }

    bool hasSsmClip(DinoAnimState state) const noexcept {
        return fromSsm[dinoAnimStateIndex(state)];
    }
};

namespace detail {

inline std::optional<DinoAnimState> classifyDinoClipName(std::string_view rawName) {
    const std::string low = toLowerAscii(rawName);
    if (low.find("sleep") != std::string::npos) {
        return DinoAnimState::Sleep;
    }
    if (low.find("stun") != std::string::npos || low.find("tranq") != std::string::npos) {
        return DinoAnimState::Stunned;
    }
    if (low.find("death") != std::string::npos || low.find("die") != std::string::npos || low.find("dead") != std::string::npos) {
        return DinoAnimState::Death;
    }
    if (low.find("roar") != std::string::npos || low.find("call") != std::string::npos) {
        return DinoAnimState::Roar;
    }
    if (low.find("attack") != std::string::npos || low.find("bite") != std::string::npos || low.find("eat") != std::string::npos) {
        return DinoAnimState::Attack;
    }
    if (low.find("hurt") != std::string::npos || low.find("pain") != std::string::npos || low.find("hit") != std::string::npos) {
        return DinoAnimState::Hurt;
    }
    if (low.find("run") != std::string::npos || low.find("sprint") != std::string::npos || low.find("charge") != std::string::npos) {
        return DinoAnimState::Run;
    }
    if (low.find("walk") != std::string::npos || low.find("trot") != std::string::npos) {
        return DinoAnimState::Walk;
    }
    if (low.find("idle") != std::string::npos || low.find("stand") != std::string::npos || low.find("rest") != std::string::npos) {
        return DinoAnimState::Idle;
    }
    return std::nullopt;
}

} // namespace detail

// Builds a DinoAnimClipTable populated with exact durations extracted from Clip entries.
// Any state without a matching clip retains defaultDinoClipSpec() (fromSsm[i] == false).
inline DinoAnimClipTable buildDinoClipTableFromClips(const std::vector<Clip>& clips) {
    DinoAnimClipTable table{};
    const auto timings = extractClipTimings(clips);
    for (const auto& t : timings) {
        if (t.totalDurationSec <= 0.0f) {
            continue;
        }
        const auto stateOpt = detail::classifyDinoClipName(t.name);
        if (!stateOpt.has_value()) {
            continue;
        }
        const std::size_t idx = dinoAnimStateIndex(*stateOpt);
        if (!table.fromSsm[idx]) {
            table.specs[idx].durationSec = t.totalDurationSec;
            table.specs[idx].keyCount = t.keyCount;
            table.sourceClipNames[idx] = t.name;
            table.fromSsm[idx] = true;
            ++table.matchedCount;
        }
    }
    return table;
}

inline DinoAnimClipTable buildDinoClipTableFromModel(const Model& model) {
    return buildDinoClipTableFromClips(model.clips);
}

// ---------------------------------------------------------------------------
// 2b. Dinosaurs.sss Animation Profile, Skin Overrides & Step-Frame Events
// ---------------------------------------------------------------------------
// Parsed via pp::sss::parse from corpus scripts/Dinosaurs.sss:
//   - Per-species Anim* clip name mappings (including Animsleep -> "stand"
//     and Quetzalcoatlus overrides: Animstand="fly", Animwalk="glide", etc.)
//   - StepFrameXX ("anim:frame:scalepct:orientationoffset[:extra]") event frames
//   - DeathDropSoundDelay timing in seconds
//   - FemaleSkinXX / CorpseSkinXX / HoloSkinXX material overrides

struct DinoStepFrameEvent {
    std::string slotKey;   // Lowercased key, e.g. "stepframe00"
    std::string animName;  // Lowercased clip name, e.g. "walk", "run", "attack"
    std::uint32_t frameIndex = 0;
    float scalePct = 0.0f;
    float orientationOffsetDeg = 0.0f;
    float extraParam = 0.0f;
};

struct DinoSkinOverrides {
    std::array<std::string, 3> skinGroups{};
    std::array<std::string, 3> femaleSkins{};
    std::array<std::string, 3> corpseSkins{};
    std::array<std::string, 3> holoSkins{};
};

struct DinoAnimProfile {
    std::string speciesName;
    std::string baseName;
    float walkSpeed = 1.5f;
    float runSpeed = 3.5f;
    float deathDropSoundDelaySec = 0.5f;
    bool carnivore = false;
    std::array<std::string, 9> stateClipNames{};
    std::string deadClipName;
    std::string eatClipName;
    std::string fallClipName;
    std::vector<DinoStepFrameEvent> stepFrames;
    DinoSkinOverrides skins;

    const std::string& clipNameForState(DinoAnimState state) const noexcept {
        return stateClipNames[dinoAnimStateIndex(state)];
    }
};

namespace detail {

inline bool parseStrictFiniteFloat(std::string_view token, float& out) noexcept {
    if (token.empty()) {
        return false;
    }
    const std::string buf(token);
    errno = 0;
    char* end = nullptr;
    const double parsed = std::strtod(buf.c_str(), &end);
    if (!end || end == buf.c_str() || *end != '\0' || errno == ERANGE || !std::isfinite(parsed)) {
        return false;
    }
    constexpr double kMaxFloat = static_cast<double>(std::numeric_limits<float>::max());
    if (std::abs(parsed) > kMaxFloat) {
        return false;
    }
    const float f = static_cast<float>(parsed);
    if (!std::isfinite(f)) {
        return false;
    }
    out = f;
    return true;
}

inline bool parseStrictFrameIndex(std::string_view token, std::uint32_t& out) noexcept {
    if (token.empty()) {
        return false;
    }
    const std::string buf(token);
    errno = 0;
    char* end = nullptr;
    const long long parsed = std::strtoll(buf.c_str(), &end, 10);
    if (!end || end == buf.c_str() || *end != '\0' || errno == ERANGE) {
        return false;
    }
    if (parsed <= 0) {
        out = 0;
        return true;
    }
    constexpr long long kMaxU32 = static_cast<long long>(std::numeric_limits<std::uint32_t>::max());
    out = static_cast<std::uint32_t>(std::min(parsed, kMaxU32));
    return true;
}

inline bool parseStepFrameString(std::string_view slotKey,
                                 std::string_view raw,
                                 DinoStepFrameEvent& out) {
    // Format: "anim:frame:scalepct:orientationoffset[:extra]"
    std::array<std::string_view, 5> parts{};
    std::size_t count = 0;
    std::size_t pos = 0;
    while (count < parts.size()) {
        const std::size_t colon = raw.find(':', pos);
        if (colon == std::string_view::npos) {
            parts[count++] = raw.substr(pos);
            break;
        }
        parts[count++] = raw.substr(pos, colon - pos);
        pos = colon + 1;
    }
    if (count < 2 || parts[0].empty()) {
        return false;
    }
    out = DinoStepFrameEvent{};
    out.slotKey = toLowerAscii(slotKey);
    out.animName = toLowerAscii(parts[0]);
    if (!parseStrictFrameIndex(parts[1], out.frameIndex)) {
        return false;
    }
    if (count >= 3 && !parts[2].empty() && !parseStrictFiniteFloat(parts[2], out.scalePct)) {
        return false;
    }
    if (count >= 4 && !parts[3].empty() &&
        !parseStrictFiniteFloat(parts[3], out.orientationOffsetDeg)) {
        return false;
    }
    if (count >= 5 && !parts[4].empty() && !parseStrictFiniteFloat(parts[4], out.extraParam)) {
        return false;
    }
    return true;
}

inline std::optional<std::size_t> parseTwoDigitSuffix(std::string_view key, std::string_view prefix) {
    if (key.size() != prefix.size() + 2 || key.substr(0, prefix.size()) != prefix) {
        return std::nullopt;
    }
    const char c0 = key[prefix.size()];
    const char c1 = key[prefix.size() + 1];
    if (c0 < '0' || c0 > '9' || c1 < '0' || c1 > '9') {
        return std::nullopt;
    }
    return static_cast<std::size_t>((c0 - '0') * 10 + (c1 - '0'));
}

inline void applyDinoProfileFields(const std::vector<sss::Field>& fields, DinoAnimProfile& profile) {
    for (const auto& field : fields) {
        const std::string key = toLowerAscii(field.key);
        const std::string val = valueToString(field.value);
        const std::string lowVal = toLowerAscii(val);

        if (key == "walkspeed") {
            profile.walkSpeed = detail::valueToFloat(field.value, profile.walkSpeed);
        } else if (key == "runspeed") {
            profile.runSpeed = detail::valueToFloat(field.value, profile.runSpeed);
        } else if (key == "deathdropsounddelay") {
            profile.deathDropSoundDelaySec =
                std::max(0.0f, detail::valueToFloat(field.value, profile.deathDropSoundDelaySec));
        } else if (key == "carnivore") {
            profile.carnivore = (lowVal == "true" || lowVal == "1" || lowVal == "yes");
        } else if (key == "animstand") {
            profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Idle)] = lowVal;
        } else if (key == "animwalk") {
            profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Walk)] = lowVal;
        } else if (key == "animrun") {
            profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Run)] = lowVal;
        } else if (key == "animroar") {
            profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Roar)] = lowVal;
        } else if (key == "animattack") {
            profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Attack)] = lowVal;
        } else if (key == "animhit" || key == "animhurt") {
            profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Hurt)] = lowVal;
        } else if (key == "animstunned") {
            profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Stunned)] = lowVal;
        } else if (key == "animsleep") {
            profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Sleep)] = lowVal;
        } else if (key == "animdeath") {
            profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Death)] = lowVal;
        } else if (key == "animdead") {
            profile.deadClipName = lowVal;
        } else if (key == "animeat") {
            profile.eatClipName = lowVal;
        } else if (key == "animfall") {
            profile.fallClipName = lowVal;
        } else if (key.rfind("stepframe", 0) == 0) {
            DinoStepFrameEvent ev{};
            if (parseStepFrameString(key, val, ev)) {
                auto it = std::find_if(profile.stepFrames.begin(), profile.stepFrames.end(),
                                       [&](const DinoStepFrameEvent& e) { return e.slotKey == ev.slotKey; });
                if (it != profile.stepFrames.end()) {
                    *it = std::move(ev);
                } else {
                    profile.stepFrames.push_back(std::move(ev));
                }
            }
        } else if (const auto idx = parseTwoDigitSuffix(key, "skingroup"); idx && *idx < 3) {
            profile.skins.skinGroups[*idx] = val;
        } else if (const auto idx = parseTwoDigitSuffix(key, "femaleskin"); idx && *idx < 3) {
            profile.skins.femaleSkins[*idx] = val;
        } else if (const auto idx = parseTwoDigitSuffix(key, "corpseskin"); idx && *idx < 3) {
            profile.skins.corpseSkins[*idx] = val;
        } else if (const auto idx = parseTwoDigitSuffix(key, "holoskin"); idx && *idx < 3) {
            profile.skins.holoSkins[*idx] = val;
        }
    }
}

inline std::string normalizeDinoSpeciesKey(std::string_view raw) {
    if (raw.size() >= 5u &&
        (raw[0] == 'f' || raw[0] == 'F') &&
        (raw[1] == 'i' || raw[1] == 'I') &&
        (raw[2] == 'l' || raw[2] == 'L') &&
        (raw[3] == 'e' || raw[3] == 'E') &&
        raw[4] == ';') {
        raw.remove_prefix(5u);
    }
    const std::size_t slash = raw.find_last_of("/\\");
    if (slash != std::string_view::npos) {
        raw.remove_prefix(slash + 1u);
    }
    const std::size_t dot = raw.find_last_of('.');
    if (dot != std::string_view::npos) {
        const std::string_view ext = raw.substr(dot);
        if (ext.size() == 4u &&
            (ext[1] == 's' || ext[1] == 'S') &&
            (((ext[2] == 's' || ext[2] == 'S') && (ext[3] == 'm' || ext[3] == 'M')) ||
             ((ext[2] == 't' || ext[2] == 'T') && (ext[3] == 'x' || ext[3] == 'X')))) {
            raw = raw.substr(0u, dot);
        }
    }
    std::string out;
    out.reserve(raw.size());
    for (char ch : raw) {
        if (ch == '_' || ch == '-' || ch == ' ') {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    // Reconcile corpus .ssm spelling variants against Dinosaurs.sss object names.
    if (out == "iguanadon") {
        return "iguanodon";
    }
    if (out == "styrachosaurus") {
        return "styracosaurus";
    }
    return out;
}

} // namespace detail

inline std::vector<DinoAnimProfile> parseDinosaursAnimProfilesSss(std::string_view text) {
    const sss::Document doc = sss::parse(text);
    const auto& objects = doc.objects();
    struct RawEntry {
        std::string name;
        std::string lowName;
        std::string baseName;
        std::string lowBase;
        const std::vector<sss::Field>* fields = nullptr;
    };
    std::vector<RawEntry> raw;
    raw.reserve(objects.size());
    for (const auto& obj : objects) {
        std::string_view baseView;
        std::string name = detail::stripInheritanceBase(obj.name, &baseView);
        std::string base(baseView);
        raw.push_back(RawEntry{
            name,
            detail::toLowerAscii(name),
            base,
            detail::toLowerAscii(base),
            &obj.fields,
        });
    }

    auto findRaw = [&](const std::string& lowName) -> const RawEntry* {
        if (lowName.empty()) {
            return nullptr;
        }
        for (const auto& e : raw) {
            if (e.lowName == lowName) {
                return &e;
            }
        }
        return nullptr;
    };

    std::vector<DinoAnimProfile> out;
    out.reserve(raw.size());
    for (const auto& entry : raw) {
        // Walk inheritance chain up to root, then apply root -> derived.
        std::vector<const RawEntry*> chain;
        const RawEntry* cur = &entry;
        for (int depth = 0; cur && depth < 8; ++depth) {
            chain.push_back(cur);
            cur = findRaw(cur->lowBase);
        }
        DinoAnimProfile profile{};
        profile.speciesName = entry.name;
        profile.baseName = entry.baseName;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            if ((*it)->fields) {
                detail::applyDinoProfileFields(*(*it)->fields, profile);
            }
        }
        std::sort(profile.stepFrames.begin(), profile.stepFrames.end(),
                  [](const DinoStepFrameEvent& a, const DinoStepFrameEvent& b) {
                      return a.slotKey < b.slotKey;
                  });
        out.push_back(std::move(profile));
    }
    return out;
}

inline const DinoAnimProfile* findDinoAnimProfile(const std::vector<DinoAnimProfile>& profiles,
                                                  std::string_view speciesName) noexcept {
    const std::string want = detail::normalizeDinoSpeciesKey(speciesName);
    if (want.empty()) {
        return nullptr;
    }
    for (const auto& p : profiles) {
        if (detail::normalizeDinoSpeciesKey(p.speciesName) == want) {
            return &p;
        }
    }
    return nullptr;
}

// Builds a DinoAnimClipTable driven by Dinosaurs.sss per-species Anim* mappings,
// falling back to heuristic clip-name classification for unmapped states.
inline DinoAnimClipTable buildDinoClipTableFromProfileAndClips(const DinoAnimProfile& profile,
                                                               const std::vector<Clip>& clips) {
    DinoAnimClipTable table{};
    const auto timings = extractClipTimings(clips);

    auto findExactTiming = [&](std::string_view wantLow) -> const SsmClipTiming* {
        if (wantLow.empty() || wantLow == "xxx" || wantLow == "none") {
            return nullptr;
        }
        for (const auto& t : timings) {
            if (t.totalDurationSec > 0.0f && detail::toLowerAscii(t.name) == wantLow) {
                return &t;
            }
        }
        return nullptr;
    };

    for (std::size_t i = 0; i < 9; ++i) {
        const std::string& want = profile.stateClipNames[i];
        if (const auto* t = findExactTiming(want)) {
            table.specs[i].durationSec = t->totalDurationSec;
            table.specs[i].keyCount = t->keyCount;
            table.sourceClipNames[i] = t->name;
            table.fromSsm[i] = true;
            ++table.matchedCount;
        }
    }

    // Fill any remaining unmatched states via the generic clip classifier.
    for (const auto& t : timings) {
        if (t.totalDurationSec <= 0.0f) {
            continue;
        }
        const auto stateOpt = detail::classifyDinoClipName(t.name);
        if (!stateOpt.has_value()) {
            continue;
        }
        const std::size_t idx = dinoAnimStateIndex(*stateOpt);
        if (!table.fromSsm[idx]) {
            table.specs[idx].durationSec = t.totalDurationSec;
            table.specs[idx].keyCount = t.keyCount;
            table.sourceClipNames[idx] = t.name;
            table.fromSsm[idx] = true;
            ++table.matchedCount;
        }
    }
    return table;
}

inline DinoAnimClipTable buildDinoClipTableFromProfileAndModel(const DinoAnimProfile& profile,
                                                               const Model& model) {
    return buildDinoClipTableFromProfileAndClips(profile, model.clips);
}

struct DinoTriggeredEvent {
    enum class Kind : std::uint8_t {
        StepFrame = 0,
        DeathDrop = 1,
    };
    Kind kind = Kind::StepFrame;
    DinoAnimState state = DinoAnimState::Walk;
    std::uint32_t frameIndex = 0;
    float eventTimeSec = 0.0f;
    float scalePct = 0.0f;
};

// Evaluates deterministic Dinosaurs.sss step-frame and death-drop events crossed
// during the interval (prevTimeSec, currTimeSec] (with optional wrap-around for loops).
inline std::vector<DinoTriggeredEvent> evaluateDinoAnimEvents(
    const DinoAnimProfile& profile,
    DinoAnimState state,
    const DinoAnimClipSpec& spec,
    float prevTimeSec,
    float currTimeSec,
    bool wrappedLoop = false) {
    std::vector<DinoTriggeredEvent> out;
    if (!std::isfinite(spec.durationSec) || spec.durationSec <= 0.0f ||
        !std::isfinite(prevTimeSec) || !std::isfinite(currTimeSec)) {
        return out;
    }
    auto crossed = [&](double t) noexcept -> bool {
        if (!std::isfinite(t)) {
            return false;
        }
        const double prevD = static_cast<double>(prevTimeSec);
        const double currD = static_cast<double>(currTimeSec);
        const double durD = static_cast<double>(spec.durationSec);
        if (!wrappedLoop) {
            return (t > prevD && t <= currD);
        }
        return (t > prevD && t <= durD) || (t >= 0.0 && t <= currD);
    };

    const std::string& activeClip = profile.clipNameForState(state);
    if (spec.keyCount > 0 && !activeClip.empty() && activeClip != "xxx" && activeClip != "none") {
        for (const auto& sf : profile.stepFrames) {
            if (sf.animName != activeClip) {
                continue;
            }
            const double eventTimeD =
                static_cast<double>(spec.durationSec) *
                (static_cast<double>(sf.frameIndex) / static_cast<double>(spec.keyCount));
            if (crossed(eventTimeD) &&
                std::abs(eventTimeD) <= static_cast<double>(std::numeric_limits<float>::max())) {
                out.push_back(DinoTriggeredEvent{
                    DinoTriggeredEvent::Kind::StepFrame,
                    state,
                    sf.frameIndex,
                    static_cast<float>(eventTimeD),
                    sf.scalePct,
                });
            }
        }
    }

    if (state == DinoAnimState::Death && crossed(static_cast<double>(profile.deathDropSoundDelaySec))) {
        out.push_back(DinoTriggeredEvent{
            DinoTriggeredEvent::Kind::DeathDrop,
            state,
            0,
            profile.deathDropSoundDelaySec,
            1.0f,
        });
    }
    return out;
}

// ---------------------------------------------------------------------------
// 2c. Verified SDinosaur::vtable[43]/[44] Transition Gate & Step-Frame Cursor
// ---------------------------------------------------------------------------
// Mirrors original binary logic in:
//   - SDinosaur::vtable[44] (0x0044F3EA, vt=0x005C1EA4):
//       currentAnimSlot (+0x234), desiredAnimSlot (+0x238), animLocked (+0x2f0),
//       12-byte anim slot table (+0x23c): { clipIndex (+0), clipName (+4), flags (+8) }.
//       Flag 0x8 marks a non-looping clip as interruptible; unresolved clips are -1,
//       failed lookups are cached as -2 (0xfffffffe).
//   - SDinosaur::vtable[43] (0x0044F1B2, vt=0x005C1EA4):
//       Reads currentClipId (word [model+0xc]) and currentFrame (0x518800(-1)).
//       Resets lastFrame (+0x348) to -1 whenever currentClipId != lastClipId (+0x34c)
//       or currentFrame < lastFrame (loop wrap / backwards seek).
//       Lazily resolves step-frame clip IDs using format "Anim%s" (0x005F2D3C).

inline constexpr std::uint32_t kStockDinoAnimSlotInterruptibleFlag = 0x8u; // 0x0044F499
inline constexpr std::int32_t kStockDinoAnimClipUnresolved = -1;           // 0x0044F4B3
inline constexpr std::int32_t kStockDinoAnimClipMissing = -2;              // 0x0044F554 (0xfffffffe)
inline constexpr std::string_view kStockDinoAnimFormatPrefix = "Anim";     // 0x005F2D3C "Anim%s"

enum class DinoAnimTransitionGateResult : std::uint8_t {
    NoChange = 0,          // currentSlot == desiredSlot (0x0044F42B)
    BlockedLocked = 1,     // animLocked != 0 (0x0044F43C)
    BlockedNoModel = 2,    // model pointer == nullptr (0x0044F452)
    WaitCurrentOneShot = 3,// animating && !looping && (flags & 0x8) == 0 (0x0044F465..0x0044F49E)
    Proceed = 4,           // transition allowed (0x0044F4A4)
};

struct DinoAnimTransitionGateInput {
    std::int32_t currentSlot = 0;       // [this+0x234]
    std::int32_t desiredSlot = 0;       // [this+0x238]
    bool animLocked = false;            // [this+0x2f0]
    bool hasModel = true;               // [this+0x168] != nullptr
    bool isAnimating = false;           // 0x518750()
    bool isLooping = false;             // 0x518290(-1)
    std::uint32_t desiredSlotFlags = 0; // [this + desiredSlot*0xc + 0x244]
    std::int32_t desiredClipIndex = kStockDinoAnimClipUnresolved; // [this + desiredSlot*0xc + 0x23c]
};

struct DinoAnimTransitionDecision {
    DinoAnimTransitionGateResult result = DinoAnimTransitionGateResult::NoChange;
    bool shouldResolveClip = false; // true when result == Proceed && desiredClipIndex == -1
    std::int32_t resolvedClipIndex = kStockDinoAnimClipUnresolved;
};

inline DinoAnimTransitionDecision evaluateDinoAnimTransitionGate(
    const DinoAnimTransitionGateInput& in) noexcept {
    DinoAnimTransitionDecision out{};
    out.resolvedClipIndex = in.desiredClipIndex;
    if (in.currentSlot == in.desiredSlot) {
        out.result = DinoAnimTransitionGateResult::NoChange;
        return out;
    }
    if (in.animLocked) {
        out.result = DinoAnimTransitionGateResult::BlockedLocked;
        return out;
    }
    if (!in.hasModel) {
        out.result = DinoAnimTransitionGateResult::BlockedNoModel;
        return out;
    }
    if (in.isAnimating && !in.isLooping &&
        (in.desiredSlotFlags & kStockDinoAnimSlotInterruptibleFlag) == 0u) {
        out.result = DinoAnimTransitionGateResult::WaitCurrentOneShot;
        return out;
    }
    out.result = DinoAnimTransitionGateResult::Proceed;
    out.shouldResolveClip = (in.desiredClipIndex == kStockDinoAnimClipUnresolved);
    return out;
}

inline std::int32_t cacheDinoAnimClipLookup(std::int32_t lookupResult) noexcept {
    return (lookupResult == kStockDinoAnimClipUnresolved)
        ? kStockDinoAnimClipMissing
        : lookupResult;
}

inline std::string formatDinoAnimLookupKey(std::string_view suffix) {
    std::string out;
    out.reserve(kStockDinoAnimFormatPrefix.size() + suffix.size());
    out.append(kStockDinoAnimFormatPrefix);
    out.append(suffix);
    return out;
}

struct DinoStepFrameCursor {
    std::int32_t lastClipId = -1; // [this+0x34c]
    std::int32_t lastFrame = -1;  // [this+0x348]

    struct AdvanceResult {
        std::int32_t prevFrame = -1;
        bool resetTriggered = false;
    };

    // Mirrors SDinosaur::vtable[43] (0x0044F23E..0x0044F267):
    // resets lastFrame to -1 on clip switch or loop wrap (currentFrame < lastFrame).
    AdvanceResult advance(std::int32_t currentClipId, std::int32_t currentFrame) noexcept {
        AdvanceResult r{};
        if (currentClipId != lastClipId || currentFrame < lastFrame) {
            lastFrame = -1;
            r.resetTriggered = true;
        }
        r.prevFrame = lastFrame;
        lastClipId = currentClipId;
        lastFrame = currentFrame;
        return r;
    }

    void reset() noexcept {
        lastClipId = -1;
        lastFrame = -1;
    }
};

// Evaluates Dinosaurs.sss StepFrame events using SDinosaur::vtable[43] integer frame cursors.
inline std::vector<DinoTriggeredEvent> evaluateStepFramesForCursor(
    const DinoAnimProfile& profile,
    DinoAnimState state,
    std::int32_t currentClipId,
    std::int32_t currentFrame,
    DinoStepFrameCursor& cursor) {
    std::vector<DinoTriggeredEvent> out;
    const auto adv = cursor.advance(currentClipId, currentFrame);
    const std::string& activeClip = profile.clipNameForState(state);
    if (activeClip.empty() || activeClip == "xxx" || activeClip == "none") {
        return out;
    }
    for (const auto& sf : profile.stepFrames) {
        if (sf.animName != activeClip) {
            continue;
        }
        const std::int64_t frameIdx = static_cast<std::int64_t>(sf.frameIndex);
        if (frameIdx > static_cast<std::int64_t>(adv.prevFrame) &&
            frameIdx <= static_cast<std::int64_t>(currentFrame)) {
            out.push_back(DinoTriggeredEvent{
                DinoTriggeredEvent::Kind::StepFrame,
                state,
                sf.frameIndex,
                0.0f,
                sf.scalePct,
            });
        }
    }
    return out;
}

// Verified SDinosaur::vtable[42] (0x0044F08A, vt=0x005C1EA4) ambient vocal/call timer.
inline constexpr float kStockDinoMsScale = 1000.0f; // .rdata 0x005C14A8, xref 0x0044F0B0
inline constexpr double kStockDinoVocalVolumeMin = 0.800000011920929;  // double 0x3fe99999a0000000, pushed 0x0044F129
inline constexpr double kStockDinoVocalVolumeMax = 1.2000000476837158; // double 0x3ff3333340000000, pushed 0x0044F11F

struct DinoVocalTimerState {
    bool active = false;                  // [this+0x328]
    std::int32_t nextIntervalMs = 0;      // [this+0x32c]
    std::int32_t remainingDurationMs = 0; // [this+0x330]
    float volumeScale = 1.0f;             // [this+0x334]
    std::int32_t minIntervalMs = 0;       // [this+0x338]
    std::int32_t maxIntervalMs = 0;       // [this+0x33c]
};

struct DinoVocalTimerStepResult {
    bool triggeredSound = false;
    float resolvedVolume = 0.0f;
    bool ended = false;
};

// Deterministic mirror of SDinosaur::vtable[42] (0x0044F08A):
// - dtMs = trunc(dtSec * 1000.0f)
// - decrements nextIntervalMs and remainingDurationMs when active
// - when nextIntervalMs <= 0, emits sound scaled by baseVolume * volumeScale * lerp(0.8, 1.2, volumeRand01)
//   and reschedules nextIntervalMs = minIntervalMs + trunc(intervalRand01 * (maxIntervalMs - minIntervalMs))
// - when remainingDurationMs <= 0, clears active = false.
inline DinoVocalTimerStepResult stepDinoVocalTimer(
    DinoVocalTimerState& state,
    float dtSec,
    float baseVolume,
    float volumeRand01,
    float intervalRand01) noexcept {
    DinoVocalTimerStepResult out{};
    if (!state.active || !std::isfinite(dtSec) || dtSec <= 0.0f) {
        return out;
    }
    const double scaledDtMs = static_cast<double>(dtSec) * static_cast<double>(kStockDinoMsScale);
    const std::int32_t dtMs = static_cast<std::int32_t>(std::clamp(
        scaledDtMs,
        static_cast<double>(std::numeric_limits<std::int32_t>::min() / 2),
        static_cast<double>(std::numeric_limits<std::int32_t>::max() / 2)));
    const std::int64_t minI32 = static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min());
    const std::int64_t maxI32 = static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max());
    state.nextIntervalMs = static_cast<std::int32_t>(std::clamp<std::int64_t>(
        static_cast<std::int64_t>(state.nextIntervalMs) - static_cast<std::int64_t>(dtMs),
        minI32, maxI32));
    state.remainingDurationMs = static_cast<std::int32_t>(std::clamp<std::int64_t>(
        static_cast<std::int64_t>(state.remainingDurationMs) - static_cast<std::int64_t>(dtMs),
        minI32, maxI32));
    if (state.nextIntervalMs <= 0) {
        const float safeVolRand = std::isfinite(volumeRand01)
            ? std::clamp(volumeRand01, 0.0f, 1.0f)
            : 0.0f;
        const float safeIntRand = std::isfinite(intervalRand01)
            ? std::clamp(intervalRand01, 0.0f, 1.0f)
            : 0.0f;
        const float safeBaseVol = std::isfinite(baseVolume) ? baseVolume : 0.0f;
        const float safeVolScale = std::isfinite(state.volumeScale) ? state.volumeScale : 0.0f;
        const double volFactor = kStockDinoVocalVolumeMin +
            (kStockDinoVocalVolumeMax - kStockDinoVocalVolumeMin) *
            static_cast<double>(safeVolRand);
        out.triggeredSound = true;
        const double rawVol =
            static_cast<double>(safeBaseVol) * static_cast<double>(safeVolScale) * volFactor;
        out.resolvedVolume =
            (std::isfinite(rawVol) &&
             std::abs(rawVol) <= static_cast<double>(std::numeric_limits<float>::max()))
                ? static_cast<float>(rawVol)
                : 0.0f;
        const std::int64_t spanMs =
            static_cast<std::int64_t>(state.maxIntervalMs) - static_cast<std::int64_t>(state.minIntervalMs);
        const double offsetMsD = static_cast<double>(safeIntRand) * static_cast<double>(spanMs);
        const std::int64_t nextMs =
            static_cast<std::int64_t>(state.minIntervalMs) +
            (std::isfinite(offsetMsD) ? static_cast<std::int64_t>(offsetMsD) : 0);
        state.nextIntervalMs = static_cast<std::int32_t>(std::clamp<std::int64_t>(
            nextMs, minI32, maxI32));
    }
    if (state.remainingDurationMs <= 0) {
        state.active = false;
        out.ended = true;
    }
    return out;
}

// Verified SDinosaur::vtable[45] (0x0044F73A, vt=0x005C1EA4) look/head angle step limiter.
inline constexpr float kStockDinoLookErrorScale = 2.0f; // fadd st(0), st(0) at 0x0044F7F6
inline constexpr float kStockDinoLookStepMaxDeg = 5.0f; // .rdata 0x005C1674, xref 0x0044F810..0x0044F844

struct DinoLookTrackInput {
    bool suppressed = false;     // true when 0x44ca84 / 0x44ca2b / 0x44c97b return non-zero
    bool trackPrimary = false;   // 0x44c8cc
    bool trackSecondary = false; // 0x44c912
    float currentAngleDeg = 0.0f;
    float targetAngleDeg = 0.0f;
    float currentTrackDeg = 0.0f;
};

// Mirrors SDinosaur::vtable[45] (0x0044F779..0x0044F876).
inline float stepDinoLookTrackAngle(const DinoLookTrackInput& in) noexcept {
    const float safeCurrentTrack = std::isfinite(in.currentTrackDeg) ? in.currentTrackDeg : 0.0f;
    if (in.suppressed) {
        return safeCurrentTrack;
    }
    if (!in.trackPrimary && !in.trackSecondary) {
        return 0.0f;
    }
    if (!std::isfinite(in.targetAngleDeg) || !std::isfinite(in.currentAngleDeg)) {
        return safeCurrentTrack;
    }
    const double desiredDegD =
        (static_cast<double>(in.targetAngleDeg) - static_cast<double>(in.currentAngleDeg)) *
        static_cast<double>(kStockDinoLookErrorScale);
    if (!std::isfinite(desiredDegD)) {
        return safeCurrentTrack;
    }
    const double trackD = static_cast<double>(safeCurrentTrack);
    const double stepD = static_cast<double>(kStockDinoLookStepMaxDeg);
    if (trackD + stepD < desiredDegD) {
        const float stepped = static_cast<float>(trackD + stepD);
        return std::isfinite(stepped) ? stepped : safeCurrentTrack;
    }
    if (trackD - stepD > desiredDegD) {
        const float stepped = static_cast<float>(trackD - stepD);
        return std::isfinite(stepped) ? stepped : safeCurrentTrack;
    }
    return safeCurrentTrack;
}

// Verified SDinosaur::vtable[34] (0x0044927A, vt=0x005C1EA4) numeric species IDs
// ([this+0x1c4]) visible in _local_disasm/disasm_gameplay.txt before truncation.
inline std::optional<std::int32_t> resolveVerifiedDinoSpeciesId(std::string_view name) noexcept {
    if (name.find("Gastonia") != std::string_view::npos) {
        return 2; // 0x005F2800 -> [this+0x1c4] = 2 (0x0044934B)
    }
    if (name.find("Utahraptor") != std::string_view::npos) {
        return 3; // 0x005F280C -> [this+0x1c4] = 3 (0x00449376)
    }
    if (name.find("Styracosaurus") != std::string_view::npos) {
        return 4; // 0x005F2818 -> [this+0x1c4] = 4 (0x004493A1)
    }
    if (name.find("Iguanodon") != std::string_view::npos) {
        return 5; // 0x005F2828 -> [this+0x1c4] = 5 (0x004493CC)
    }
    return std::nullopt;
}

// Verified SDinosaur::vtable[35] (0x00449933, vt=0x005C1EA4) female skin swap loop:
// when sex ([this+0x1c0]) == 1, replaces 3 texture slots ([this+0x354 + i*4])
// with their corresponding female skin textures ([this+0x36c + i*4]).
inline constexpr std::size_t kStockDinoSkinSlotCount = 3;

struct DinoSkinSlotState {
    std::int32_t sex = 0; // [this+0x1c0] (1 == female)
    std::array<std::string, kStockDinoSkinSlotCount> activeTextures{}; // [this+0x354..0x35c]
    std::array<std::string, kStockDinoSkinSlotCount> femaleTextures{}; // [this+0x36c..0x374]
};

inline std::size_t applyDinoFemaleSkinSwap(DinoSkinSlotState& state) {
    if (state.sex != 1) {
        return 0;
    }
    std::size_t swapped = 0;
    for (std::size_t i = 0; i < kStockDinoSkinSlotCount; ++i) {
        if (!state.femaleTextures[i].empty() && state.activeTextures[i] != state.femaleTextures[i]) {
            state.activeTextures[i] = state.femaleTextures[i];
            ++swapped;
        }
    }
    return swapped;
}

// Verified SDinosaur::vtable[36] (0x00449BA1, vt=0x005C1EA4) initialization keys
// and vtable[40]/[41] (0x0044ECCD / 0x0044ECE8) accessors.
inline constexpr std::string_view kStockDinoAgeKey = "Age";                 // 0x005F293C -> [this+0x1bc]
inline constexpr std::string_view kStockDinoHitPointsKey = "HitPoints";     // 0x005F2940 -> [this+0x384]
inline constexpr std::string_view kStockDinoTranqPointsKey = "TranqPoints"; // 0x005F294C -> [this+0x38c]
inline constexpr std::string_view kStockDinoShrinkPctKey = "ShrinkPct";     // 0x005F2958 -> [this+0x39c]

struct DinoInstanceStats {
    std::int32_t age = 0;         // [this+0x1bc]
    std::int32_t field380 = 0;    // [this+0x380] (returned by vtable[41])
    std::int32_t hitPoints = 0;   // [this+0x384] (returned by vtable[40])
    std::int32_t tranqPoints = 0; // [this+0x38c]
    float shrinkPct = 0.0f;       // [this+0x39c]
};

// Mirrors SDinosaur::vtable[40] (0x0044ECCD, vt=0x005C1EA4): mov eax, [ecx+0x384].
inline std::int32_t getDinoHitPoints(const DinoInstanceStats& stats) noexcept {
    return stats.hitPoints;
}

// Mirrors SDinosaur::vtable[41] (0x0044ECE8, vt=0x005C1EA4): mov eax, [ecx+0x380].
inline std::int32_t getDinoField380(const DinoInstanceStats& stats) noexcept {
    return stats.field380;
}

// Verified SDinosaur::vtable[24] (0x0044A9A7, vt=0x005C1EA4) 10 Hz update tick gate:
// decrements timer ([this+0x1e8]) by dt; skips while timer > 0.0f (0x005C0F10),
// then resets timer to 0.1f (0x3dcccccd), checks active flag (0x410aa0), skips
// terminal anim slots 11 (0xb) / 12 (0xc) at [this+0x234], and flags expiry when
// [this+0x37c] > 0 && nowMs > [this+0x37c].
inline constexpr float kStockDinoTickIntervalSec = 0.1f; // 0x3dcccccd at 0x0044AA20
inline constexpr std::int32_t kStockDinoTerminalSlotA = 11; // 0xb at 0x0044AA48
inline constexpr std::int32_t kStockDinoTerminalSlotB = 12; // 0xc at 0x0044AA55

struct DinoTickGateInput {
    float tickTimerSec = 0.0f;      // [this+0x1e8]
    float dtSec = 0.0f;             // [ebp+8]
    bool isActive = true;           // 0x410aa0()
    std::int32_t animSlot = 0;      // [this+0x234]
    std::uint32_t expireAtMs = 0;   // [this+0x37c]
    std::uint32_t nowMs = 0;        // timeGetTime() ([0x005C0084])
    bool hasBrain = false;          // [this+0x1b0]
};

struct DinoTickGateResult {
    float nextTickTimerSec = 0.0f;
    bool shouldUpdate = false;
    bool shouldExpire = false;      // call 0x44c680
    bool shouldUpdateBrain = false; // call brain->update(dt) at 0x452819
};

inline DinoTickGateResult stepDinoTickGate(const DinoTickGateInput& in) noexcept {
    DinoTickGateResult out{};
    const float safeTimer = std::isfinite(in.tickTimerSec) ? in.tickTimerSec : 0.0f;
    const float safeDt = (std::isfinite(in.dtSec) && in.dtSec > 0.0f) ? in.dtSec : 0.0f;
    const float remaining = safeTimer - safeDt;
    if (remaining > 0.0f) {
        out.nextTickTimerSec = remaining;
        return out;
    }
    out.nextTickTimerSec = kStockDinoTickIntervalSec;
    if (!in.isActive ||
        in.animSlot == kStockDinoTerminalSlotA ||
        in.animSlot == kStockDinoTerminalSlotB) {
        return out;
    }
    out.shouldUpdate = true;
    out.shouldExpire = (in.expireAtMs > 0u && in.nowMs > in.expireAtMs);
    out.shouldUpdateBrain = in.hasBrain;
    return out;
}

// Verified SDinosaur::vtable[27] (0x0044B8E8, vt=0x005C1EA4) hit-damage scaling:
// reads "DamageScale" (0x005F2C0C, default 1.0f = 0x3f800000), multiplies by
// projectile baseDamage ([edx+0x18]), and uses 400.0f (0x43c80000) fallback before
// hit resolution. Brain hit-reaction checks scaledDamage > 1.0f (0x005C0EE8).
inline constexpr std::string_view kStockDinoDamageScaleKey = "DamageScale"; // 0x005F2C0C
inline constexpr float kStockDinoFallbackDamage = 400.0f;                 // 0x43c80000 at 0x0044B90D
inline constexpr float kStockDinoDefaultDamageScale = 1.0f;               // 0x3f800000 at 0x0044B933
inline constexpr float kStockDinoHitReactDamageThreshold = 1.0f;          // 0x005C0EE8 xref 0x0044BA36

struct DinoHitDamageInput {
    bool hasHitInfo = false;
    bool hasDamageScaleOverride = false;
    float damageScaleOverride = kStockDinoDefaultDamageScale;
    float baseDamage = 0.0f;
    bool hasBrain = false;
};

struct DinoHitDamageResult {
    float damageScale = kStockDinoDefaultDamageScale;
    float finalDamage = kStockDinoFallbackDamage;
    bool triggersBrainReact = false;
};

inline DinoHitDamageResult computeDinoHitDamage(const DinoHitDamageInput& in) noexcept {
    DinoHitDamageResult out{};
    if (!in.hasHitInfo) {
        return out;
    }
    const float rawScale = in.hasDamageScaleOverride
        ? in.damageScaleOverride
        : kStockDinoDefaultDamageScale;
    out.damageScale = std::isfinite(rawScale) ? rawScale : kStockDinoDefaultDamageScale;
    const float safeBase = std::isfinite(in.baseDamage) ? in.baseDamage : 0.0f;
    const double scaledD = static_cast<double>(out.damageScale) * static_cast<double>(safeBase);
    out.finalDamage = (std::isfinite(scaledD) &&
                       std::abs(scaledD) <= static_cast<double>(std::numeric_limits<float>::max()))
        ? static_cast<float>(scaledD)
        : 0.0f;
    out.triggersBrainReact = in.hasBrain && (out.finalDamage > kStockDinoHitReactDamageThreshold);
    return out;
}

// Verified SDinosaur::vtable[8] (0x0044DCA3, vt=0x005C1EA4) command strings.
inline constexpr std::string_view kStockDinoCmdKill = "kill";                 // 0x005F2C54
inline constexpr std::string_view kStockDinoCmdBrandNewFunk = "brandnewfunk"; // 0x005F2C5C

enum class DinoCommandKind : std::uint8_t {
    Unknown = 0,
    Kill = 1,
    BrandNewFunk = 2,
};

inline DinoCommandKind classifyDinoCommand(std::string_view cmd) noexcept {
    if (cmd == kStockDinoCmdKill) {
        return DinoCommandKind::Kill;
    }
    if (cmd == kStockDinoCmdBrandNewFunk) {
        return DinoCommandKind::BrandNewFunk;
    }
    return DinoCommandKind::Unknown;
}

// Secondary / species-specific dinosaur clip kinds observed across the 9 corpus
// dinosaur .ssm models without altering the 9-state DinoAnimState enum:
//   - DeadPose: resting corpse pose ("dead" ~0.1s/1k when "die" already claims Death)
//   - Graze:    herbivore feeding/grazing loop ("graze" ~3.3s-4.5s)
//   - Fly:      pterosaur flapping loop ("fly" ~1.0s)
//   - Glide:    pterosaur soaring loop ("glide" ~2.0s)
//   - Fall:     pterosaur falling clip ("fall" ~1.5s)
enum class DinoAuxClipKind : std::uint8_t {
    DeadPose = 0,
    Graze = 1,
    Fly = 2,
    Glide = 3,
    Fall = 4,
};

constexpr std::string_view dinoAuxClipKey(DinoAuxClipKind kind) noexcept {
    switch (kind) {
        case DinoAuxClipKind::DeadPose: return "dead_pose";
        case DinoAuxClipKind::Graze:    return "graze";
        case DinoAuxClipKind::Fly:      return "fly";
        case DinoAuxClipKind::Glide:    return "glide";
        case DinoAuxClipKind::Fall:     return "fall";
    }
    return "dead_pose";
}

namespace detail {

inline std::optional<DinoAuxClipKind> classifyDinoAuxClipName(std::string_view rawName) {
    const std::string low = toLowerAscii(rawName);
    if (low == "dead" || low.find("deadpose") != std::string::npos || low.find("dead_pose") != std::string::npos) {
        return DinoAuxClipKind::DeadPose;
    }
    if (low.find("graze") != std::string::npos) {
        return DinoAuxClipKind::Graze;
    }
    if (low.find("glide") != std::string::npos) {
        return DinoAuxClipKind::Glide;
    }
    if (low.find("fly") != std::string::npos) {
        return DinoAuxClipKind::Fly;
    }
    if (low.find("fall") != std::string::npos) {
        return DinoAuxClipKind::Fall;
    }
    return std::nullopt;
}

} // namespace detail

struct DinoAuxClipEntry {
    DinoAuxClipKind kind = DinoAuxClipKind::DeadPose;
    SsmClipTiming timing{};
};

// Extracts secondary/species-specific dinosaur clips that were NOT already claimed
// by buildDinoClipTableFromClips().
inline std::vector<DinoAuxClipEntry> extractDinoAuxClips(const std::vector<Clip>& clips,
                                                         const DinoAnimClipTable* primaryTable = nullptr) {
    DinoAnimClipTable localTable{};
    const DinoAnimClipTable& table = primaryTable ? *primaryTable : (localTable = buildDinoClipTableFromClips(clips));
    const auto timings = extractClipTimings(clips);
    std::vector<DinoAuxClipEntry> out;
    for (const auto& t : timings) {
        if (t.totalDurationSec <= 0.0f) {
            continue;
        }
        bool claimedByPrimary = false;
        for (std::size_t i = 0; i < 9; ++i) {
            if (table.fromSsm[i] && table.sourceClipNames[i] == t.name) {
                claimedByPrimary = true;
                break;
            }
        }
        if (claimedByPrimary) {
            continue;
        }
        if (const auto aux = detail::classifyDinoAuxClipName(t.name); aux.has_value()) {
            out.push_back(DinoAuxClipEntry{*aux, t});
        }
    }
    return out;
}

inline std::vector<DinoAuxClipEntry> extractDinoAuxClipsFromModel(const Model& model,
                                                                  const DinoAnimClipTable* primaryTable = nullptr) {
    return extractDinoAuxClips(model.clips, primaryTable);
}

// Verified .rdata threshold from SDinosaur::vtable[37] (0x0044D838, xref 0x0044D901):
// movement magnitude above 0.1f triggers walk-speed fallback when state speed is 0.
inline constexpr float kStockDinoWalkFallbackSpeedThreshold = 0.1f; // 0x005C1638

struct DinoLocomotionSpeedInput {
    bool hasAnimData = true;      // [this+0x1cc] != nullptr
    std::int32_t rawState = 0;    // [this+0x234] (2=walk, 4=run, 6=attack-run, 0xb/0xc=exempt)
    float walkSpeed = 0.0f;       // [animData+0x28]
    float runSpeed = 0.0f;        // [animData+0x24]
    float baseSpeedFactor = 1.0f; // return of 0x425a70
    float instanceScale = 1.0f;   // [this+0x2f4] (used by SDinosaur::vtable[38])
    float field1d4 = 1.0f;        // [this+0x1d4] (returned by SDinosaur::vtable[39])
    float moveInputMag = 0.0f;    // [this+0x1dc]
    bool exemptFromWalkFallback = false;
};

struct DinoLocomotionSpeedResult {
    float effectiveScale = 0.0f;  // baseSpeedFactor * instanceScale
    float targetSpeed = 0.0f;     // selected walk/run/fallback speed
};

// Mirrors the verified state-selection and walk-fallback logic in
// SDinosaur::vtable[37] (0x0044D838).
inline DinoLocomotionSpeedResult computeDinoLocomotionSpeed(
    const DinoLocomotionSpeedInput& in) noexcept {
    DinoLocomotionSpeedResult out{};
    if (!in.hasAnimData) {
        return out;
    }
    const float safeBase = std::isfinite(in.baseSpeedFactor) ? in.baseSpeedFactor : 0.0f;
    const float safeScale = std::isfinite(in.instanceScale) ? in.instanceScale : 0.0f;
    const double effScaleD = static_cast<double>(safeBase) * static_cast<double>(safeScale);
    out.effectiveScale = (std::isfinite(effScaleD) &&
                          std::abs(effScaleD) <= static_cast<double>(std::numeric_limits<float>::max()))
        ? static_cast<float>(effScaleD)
        : 0.0f;
    const float safeWalk = std::isfinite(in.walkSpeed) ? in.walkSpeed : 0.0f;
    const float safeRun = std::isfinite(in.runSpeed) ? in.runSpeed : 0.0f;
    const float safeMoveMag = std::isfinite(in.moveInputMag) ? in.moveInputMag : 0.0f;
    switch (in.rawState) {
    case 2:
        out.targetSpeed = safeWalk;
        break;
    case 4:
    case 6:
        out.targetSpeed = safeRun;
        break;
    default:
        out.targetSpeed = 0.0f;
        break;
    }
    if (safeMoveMag > kStockDinoWalkFallbackSpeedThreshold &&
        !in.exemptFromWalkFallback &&
        in.rawState != 0xb &&
        in.rawState != 0xc &&
        out.targetSpeed == 0.0f) {
        out.targetSpeed = safeWalk;
    }
    return out;
}

// Returns [this+0x2f4] instanceScale used by SDinosaur::vtable[38] (0x0044DB44).
inline float computeDinoInstanceScale(const DinoLocomotionSpeedInput& in) noexcept {
    return in.instanceScale;
}

// Mirrors SDinosaur::vtable[39] (0x0044DBB6, vt=0x005C1EA4):
//   fld dword ptr [ecx + 0x1d4]
// Distinct field from [this+0x2f4] used by vtable[38].
inline float computeDinoField1d4(const DinoLocomotionSpeedInput& in) noexcept {
    return in.field1d4;
}

// Mirrors SDinosaur::vtable[38] (0x0044DB44, vt=0x005C1EA4):
//   if (animData == nullptr) return 0.0f (0x005C0F10);
//   return runSpeed * (baseSpeedFactor * instanceScale);
inline float computeDinoMaxRunSpeed(const DinoLocomotionSpeedInput& in) noexcept {
    if (!in.hasAnimData) {
        return 0.0f;
    }
    const float safeBase = std::isfinite(in.baseSpeedFactor) ? in.baseSpeedFactor : 0.0f;
    const float safeScale = std::isfinite(in.instanceScale) ? in.instanceScale : 0.0f;
    const float safeRun = std::isfinite(in.runSpeed) ? in.runSpeed : 0.0f;
    const double maxRunD =
        static_cast<double>(safeRun) * static_cast<double>(safeBase) * static_cast<double>(safeScale);
    return (std::isfinite(maxRunD) &&
            std::abs(maxRunD) <= static_cast<double>(std::numeric_limits<float>::max()))
        ? static_cast<float>(maxRunD)
        : 0.0f;
}

// Mirrors SDinosaur::vtable[37] (0x0044D838) target speed scaled by effectiveScale.
inline float computeDinoEffectiveSpeed(const DinoLocomotionSpeedInput& in) noexcept {
    const DinoLocomotionSpeedResult r = computeDinoLocomotionSpeed(in);
    const float safeBase = std::isfinite(in.baseSpeedFactor) ? in.baseSpeedFactor : 0.0f;
    const float safeScale = std::isfinite(in.instanceScale) ? in.instanceScale : 0.0f;
    const double effD =
        static_cast<double>(r.targetSpeed) * static_cast<double>(safeBase) * static_cast<double>(safeScale);
    return (std::isfinite(effD) &&
            std::abs(effD) <= static_cast<double>(std::numeric_limits<float>::max()))
        ? static_cast<float>(effD)
        : 0.0f;
}

// Verified .rdata modifier constants from SDinosaur::vtable[37] (0x0044D838):
//   0x005C0EF8 (xref 0x0044DA00) = 0.2f
//   0x005C1F84 (xref 0x0044DA7D) = 0.25f
//   0x005C1F80 (xref 0x0044DABE) = 0.4f
//   0x005C1F7C (xref 0x0044DAC4) = 0.6f
inline constexpr float kStockDinoSpeedMod020 = 0.2f;   // 0x005C0EF8
inline constexpr float kStockDinoSpeedMod025 = 0.25f;  // 0x005C1F84
inline constexpr float kStockDinoSpeedMod040 = 0.4f;   // 0x005C1F80
inline constexpr float kStockDinoSpeedMod060 = 0.6f;   // 0x005C1F7C

struct DinoAnimMachine {
    DinoAnimState current = DinoAnimState::Idle;
    DinoAnimState previous = DinoAnimState::Idle;
    float clipTimeSec = 0.0f;
    float blendElapsedSec = 0.0f;
    float blendDurationSec = 0.0f;
    bool finishedOneShot = false;
    bool completedEventThisStep = false;
    bool wrappedLoopThisStep = false;
    const DinoAnimClipTable* clipTable = nullptr;

    void setClipTable(const DinoAnimClipTable* table) noexcept {
        clipTable = table;
    }

    const DinoAnimClipSpec& currentSpec(DinoAnimState state) const noexcept {
        return clipTable ? clipTable->get(state) : defaultDinoClipSpecRef(state);
    }

    static const DinoAnimClipSpec& defaultDinoClipSpecRef(DinoAnimState state) noexcept {
        static const DinoAnimClipTable kDefaults{};
        return kDefaults.get(state);
    }

    float blendWeight() const noexcept {
        if (!std::isfinite(blendDurationSec) || blendDurationSec <= 0.0f) {
            return 1.0f;
        }
        if (!std::isfinite(blendElapsedSec) || blendElapsedSec <= 0.0f) {
            return 0.0f;
        }
        const double ratio =
            static_cast<double>(blendElapsedSec) / static_cast<double>(blendDurationSec);
        if (!std::isfinite(ratio)) {
            return 0.0f;
        }
        return static_cast<float>(std::clamp(ratio, 0.0, 1.0));
    }

    float normalizedTime() const noexcept {
        const auto& spec = currentSpec(current);
        if (!std::isfinite(spec.durationSec) || spec.durationSec <= 0.0f ||
            !std::isfinite(clipTimeSec) || clipTimeSec <= 0.0f) {
            return 0.0f;
        }
        const double ratio =
            static_cast<double>(clipTimeSec) / static_cast<double>(spec.durationSec);
        if (!std::isfinite(ratio)) {
            return 0.0f;
        }
        return static_cast<float>(std::clamp(ratio, 0.0, 1.0));
    }

    bool canTransitionTo(DinoAnimState next) const noexcept {
        if (current == DinoAnimState::Death && next != DinoAnimState::Death) {
            return false; // Death is terminal until reset.
        }
        if (current == next) {
            return false;
        }
        return true;
    }

    bool transitionTo(DinoAnimState next) noexcept {
        if (!canTransitionTo(next)) {
            return false;
        }
        previous = current;
        current = next;
        clipTimeSec = 0.0f;
        blendElapsedSec = 0.0f;
        blendDurationSec = currentSpec(next).blendInSec;
        finishedOneShot = false;
        completedEventThisStep = false;
        wrappedLoopThisStep = false;
        return true;
    }

    void reset(DinoAnimState initial = DinoAnimState::Idle) noexcept {
        current = initial;
        previous = initial;
        clipTimeSec = 0.0f;
        blendElapsedSec = 0.0f;
        blendDurationSec = 0.0f;
        finishedOneShot = false;
        completedEventThisStep = false;
        wrappedLoopThisStep = false;
    }

    void step(float dtSec, float speedScale = 1.0f) noexcept {
        completedEventThisStep = false;
        wrappedLoopThisStep = false;
        const float safeDt = (std::isfinite(dtSec) && dtSec > 0.0f) ? dtSec : 0.0f;
        const float safeScale = (std::isfinite(speedScale) && speedScale >= 0.0f) ? speedScale : 0.0f;
        const double rawDtD = static_cast<double>(safeDt) * static_cast<double>(safeScale);
        const double dtD = std::isfinite(rawDtD)
            ? rawDtD
            : ((safeDt > 0.0f && safeScale > 0.0f)
                   ? static_cast<double>(std::numeric_limits<float>::max())
                   : 0.0);
        if (std::isfinite(blendDurationSec) && blendDurationSec > 0.0f) {
            if (!std::isfinite(blendElapsedSec) || blendElapsedSec < 0.0f) {
                blendElapsedSec = 0.0f;
            }
            if (blendElapsedSec < blendDurationSec) {
                const double nextBlendD = static_cast<double>(blendElapsedSec) + dtD;
                blendElapsedSec = (std::isfinite(nextBlendD) &&
                                   nextBlendD < static_cast<double>(blendDurationSec))
                    ? static_cast<float>(nextBlendD)
                    : blendDurationSec;
            }
        }

        if (!std::isfinite(clipTimeSec) || clipTimeSec < 0.0f) {
            clipTimeSec = 0.0f;
        }
        const auto& spec = currentSpec(current);
        if (spec.looping) {
            if (std::isfinite(spec.durationSec) && spec.durationSec > 0.0f) {
                const double period = static_cast<double>(spec.durationSec);
                const double nextTime = static_cast<double>(clipTimeSec) + dtD;
                if (std::isfinite(nextTime)) {
                    wrappedLoopThisStep = (nextTime >= period);
                    const double rem = std::fmod(nextTime, period);
                    const float wrapped = std::isfinite(rem) ? static_cast<float>(rem) : 0.0f;
                    clipTimeSec = (wrapped >= spec.durationSec) ? 0.0f : wrapped;
                } else {
                    wrappedLoopThisStep = true;
                    clipTimeSec = 0.0f;
                }
            } else {
                clipTimeSec = 0.0f;
            }
            return;
        }

        if (!finishedOneShot) {
            const float safeDur = (std::isfinite(spec.durationSec) && spec.durationSec > 0.0f)
                ? spec.durationSec
                : 0.0f;
            const double safeDurD = static_cast<double>(safeDur);
            const double nextTimeD = static_cast<double>(clipTimeSec) + dtD;
            if (!std::isfinite(nextTimeD) || nextTimeD >= safeDurD) {
                clipTimeSec = safeDur;
                finishedOneShot = true;
                completedEventThisStep = true;
                // Non-terminal one-shots automatically return to Idle on completion.
                if (current == DinoAnimState::Roar ||
                    current == DinoAnimState::Attack ||
                    current == DinoAnimState::Hurt) {
                    transitionTo(DinoAnimState::Idle);
                    completedEventThisStep = true;
                }
            } else {
                clipTimeSec = static_cast<float>(nextTimeD);
            }
        }
    }
};

// ---------------------------------------------------------------------------
// 3. Weapon Animation State Machine (Anim_Open2Load / Anim_Load / Anim_Load2Open)
// ---------------------------------------------------------------------------

enum class WeaponAnimState : std::uint8_t {
    Idle = 0,
    Open2Load = 1, // "Anim_Open2Load" (0x005F20FC / 0x005F6F98) / "reload_lower" (0x005F398C)
    Load = 2,      // "Anim_Load"      (0x005F20E4 / 0x005F6F80)
    Load2Open = 3, // "Anim_Load2Open" (0x005F210C / 0x005F6FA8) / "reload_raise" (0x005F3894)
    Fire = 4,
    Raise = 5,     // Equip / draw transition -> Idle
    Lower = 6,     // Holster / put-away transition (terminal until Raise or reset)
};

constexpr std::string_view weaponAnimKey(WeaponAnimState state) noexcept {
    switch (state) {
        case WeaponAnimState::Idle:      return "Anim_Idle";
        case WeaponAnimState::Open2Load: return "Anim_Open2Load";
        case WeaponAnimState::Load:      return "Anim_Load";
        case WeaponAnimState::Load2Open: return "Anim_Load2Open";
        case WeaponAnimState::Fire:      return "Anim_Fire";
        case WeaponAnimState::Raise:     return "Anim_Raise";
        case WeaponAnimState::Lower:     return "Anim_Lower";
    }
    return "Anim_Idle";
}

constexpr float defaultWeaponClipDurationSec(WeaponAnimState state, bool isItem = false) noexcept {
    // Grounded in observed corpus v_*.ssm medians (14 weapon/item viewmodels):
    //   raise=0.825s, lower=0.66s, use=0.60s, reload_lower=0.715s,
    //   reload_raise=0.77s, ready=8.0s (guns) / 0.1s (items).
    // Note: Load ("Anim_Load") has no standalone clip in v_*.ssm and remains a placeholder.
    switch (state) {
        case WeaponAnimState::Idle:      return isItem ? 0.10f : 8.00f;
        case WeaponAnimState::Open2Load: return 0.715f;
        case WeaponAnimState::Load:      return 0.65f; // PLACEHOLDER: pending original binary parity (no v_*.ssm standalone load clip)
        case WeaponAnimState::Load2Open: return 0.77f;
        case WeaponAnimState::Fire:      return 0.60f;
        case WeaponAnimState::Raise:     return 0.825f;
        case WeaponAnimState::Lower:     return 0.66f;
    }
    return isItem ? 0.10f : 8.00f;
}

inline constexpr std::size_t weaponAnimStateIndex(WeaponAnimState state) noexcept {
    return static_cast<std::size_t>(state);
}

struct WeaponAnimClipTable {
    static constexpr std::size_t kStateCount = 7;

    std::array<float, kStateCount> durationsSec{{
        defaultWeaponClipDurationSec(WeaponAnimState::Idle),
        defaultWeaponClipDurationSec(WeaponAnimState::Open2Load),
        defaultWeaponClipDurationSec(WeaponAnimState::Load),
        defaultWeaponClipDurationSec(WeaponAnimState::Load2Open),
        defaultWeaponClipDurationSec(WeaponAnimState::Fire),
        defaultWeaponClipDurationSec(WeaponAnimState::Raise),
        defaultWeaponClipDurationSec(WeaponAnimState::Lower),
    }};
    std::array<std::size_t, kStateCount> keyCounts{};
    std::array<bool, kStateCount> fromSsm{};
    std::array<std::string, kStateCount> sourceClipNames{};
    std::size_t matchedCount = 0;

    float durationSec(WeaponAnimState state) const noexcept {
        return durationsSec[weaponAnimStateIndex(state)];
    }

    bool hasSsmClip(WeaponAnimState state) const noexcept {
        return fromSsm[weaponAnimStateIndex(state)];
    }
};

// Returns a default WeaponAnimClipTable populated with corpus v_*.ssm medians
// for either guns (isItem == false, Idle = 8.0s) or hand items (isItem == true, Idle = 0.1s).
inline WeaponAnimClipTable defaultWeaponClipTable(bool isItem = false) noexcept {
    WeaponAnimClipTable table{};
    for (std::size_t i = 0; i < WeaponAnimClipTable::kStateCount; ++i) {
        const auto st = static_cast<WeaponAnimState>(i);
        table.durationsSec[i] = defaultWeaponClipDurationSec(st, isItem);
    }
    return table;
}

namespace detail {

inline std::optional<WeaponAnimState> classifyWeaponClipName(std::string_view rawName) {
    const std::string low = toLowerAscii(rawName);
    // Check reload_lower / reload_raise BEFORE generic lower / raise so they stay mapped to reload phases.
    if (low.find("open2load") != std::string::npos ||
        low.find("open_to_load") != std::string::npos ||
        low.find("reload_lower") != std::string::npos) {
        return WeaponAnimState::Open2Load;
    }
    if (low.find("load2open") != std::string::npos ||
        low.find("load_to_open") != std::string::npos ||
        low.find("reload_raise") != std::string::npos) {
        return WeaponAnimState::Load2Open;
    }
    if (low.find("load") != std::string::npos || low.find("reload") != std::string::npos) {
        return WeaponAnimState::Load;
    }
    if (low.find("raise") != std::string::npos || low.find("draw") != std::string::npos ||
        low.find("equip") != std::string::npos) {
        return WeaponAnimState::Raise;
    }
    if (low.find("lower") != std::string::npos || low.find("holster") != std::string::npos ||
        low.find("unequip") != std::string::npos) {
        return WeaponAnimState::Lower;
    }
    if (low.find("fire") != std::string::npos ||
        low.find("shoot") != std::string::npos ||
        low == "use") {
        return WeaponAnimState::Fire;
    }
    if (low.find("idle") != std::string::npos ||
        low.find("stand") != std::string::npos ||
        low == "ready") {
        return WeaponAnimState::Idle;
    }
    return std::nullopt;
}

} // namespace detail

inline WeaponAnimClipTable buildWeaponClipTableFromClips(const std::vector<Clip>& clips) {
    WeaponAnimClipTable table{};
    const auto timings = extractClipTimings(clips);
    for (const auto& t : timings) {
        if (t.totalDurationSec <= 0.0f) {
            continue;
        }
        const auto stateOpt = detail::classifyWeaponClipName(t.name);
        if (!stateOpt.has_value()) {
            continue;
        }
        const std::size_t idx = weaponAnimStateIndex(*stateOpt);
        if (!table.fromSsm[idx]) {
            table.durationsSec[idx] = t.totalDurationSec;
            table.keyCounts[idx] = t.keyCount;
            table.sourceClipNames[idx] = t.name;
            table.fromSsm[idx] = true;
            ++table.matchedCount;
        }
    }
    return table;
}

inline WeaponAnimClipTable buildWeaponClipTableFromModel(const Model& model) {
    return buildWeaponClipTableFromClips(model.clips);
}

struct WeaponAnimMachine {
    WeaponAnimState current = WeaponAnimState::Idle;
    float clipTimeSec = 0.0f;
    bool reloadRequested = false;
    bool lowered = false;
    bool finishedOneShot = false;
    bool completedEventThisStep = false;
    const WeaponAnimClipTable* clipTable = nullptr;

    void setClipTable(const WeaponAnimClipTable* table) noexcept {
        clipTable = table;
    }

    void reset(WeaponAnimState initial = WeaponAnimState::Idle) noexcept {
        current = initial;
        clipTimeSec = 0.0f;
        reloadRequested = false;
        lowered = (initial == WeaponAnimState::Lower);
        finishedOneShot = false;
        completedEventThisStep = false;
    }

    float currentDurationSec(WeaponAnimState state) const noexcept {
        return clipTable ? clipTable->durationSec(state) : defaultWeaponClipDurationSec(state);
    }

    float normalizedTime() const noexcept {
        const float dur = currentDurationSec(current);
        if (!std::isfinite(dur) || dur <= 0.0f || !std::isfinite(clipTimeSec)) {
            return 0.0f;
        }
        return static_cast<float>(std::clamp(
            static_cast<double>(clipTimeSec) / static_cast<double>(dur), 0.0, 1.0));
    }

    bool isBusy() const noexcept {
        return current != WeaponAnimState::Idle && !lowered;
    }

    bool triggerRaise() noexcept {
        if (current == WeaponAnimState::Raise) {
            return false;
        }
        current = WeaponAnimState::Raise;
        clipTimeSec = 0.0f;
        reloadRequested = false;
        lowered = false;
        finishedOneShot = false;
        completedEventThisStep = false;
        return true;
    }

    bool triggerLower() noexcept {
        if (current == WeaponAnimState::Lower) {
            return false;
        }
        current = WeaponAnimState::Lower;
        clipTimeSec = 0.0f;
        reloadRequested = false;
        lowered = false;
        finishedOneShot = false;
        completedEventThisStep = false;
        return true;
    }

    bool triggerFire() noexcept {
        if (current != WeaponAnimState::Idle) {
            return false;
        }
        current = WeaponAnimState::Fire;
        clipTimeSec = 0.0f;
        finishedOneShot = false;
        completedEventThisStep = false;
        return true;
    }

    bool triggerReload() noexcept {
        if (current == WeaponAnimState::Open2Load ||
            current == WeaponAnimState::Load ||
            current == WeaponAnimState::Load2Open ||
            current == WeaponAnimState::Raise ||
            current == WeaponAnimState::Lower) {
            return false;
        }
        reloadRequested = true;
        if (current == WeaponAnimState::Idle) {
            current = WeaponAnimState::Open2Load;
            clipTimeSec = 0.0f;
            reloadRequested = false;
            finishedOneShot = false;
            completedEventThisStep = false;
        }
        return true;
    }

    void step(float dtSec) noexcept {
        completedEventThisStep = false;
        const float dt = (std::isfinite(dtSec) && dtSec > 0.0f) ? dtSec : 0.0f;
        if (!std::isfinite(clipTimeSec) || clipTimeSec < 0.0f) {
            clipTimeSec = 0.0f;
        }
        const float rawDur = currentDurationSec(current);
        const float dur = (std::isfinite(rawDur) && rawDur > 0.0f) ? rawDur : 0.0f;
        if (current == WeaponAnimState::Idle) {
            if (dur > 0.0f) {
                const double period = static_cast<double>(dur);
                const double nextTime = static_cast<double>(clipTimeSec) + static_cast<double>(dt);
                const double rem = std::fmod(nextTime, period);
                const float wrapped = std::isfinite(rem) ? static_cast<float>(rem) : 0.0f;
                clipTimeSec = (wrapped >= dur) ? 0.0f : wrapped;
            } else {
                clipTimeSec = 0.0f;
            }
            return;
        }

        if (current == WeaponAnimState::Lower && finishedOneShot) {
            return;
        }

        const double nextTimeD = static_cast<double>(clipTimeSec) + static_cast<double>(dt);
        if (!std::isfinite(nextTimeD)) {
            clipTimeSec = dur;
        } else if (nextTimeD < static_cast<double>(dur)) {
            clipTimeSec = static_cast<float>(nextTimeD);
            return;
        } else {
            clipTimeSec = static_cast<float>(std::min(nextTimeD, static_cast<double>(dur)));
        }

        completedEventThisStep = true;
        switch (current) {
            case WeaponAnimState::Fire:
                clipTimeSec = 0.0f;
                if (reloadRequested) {
                    current = WeaponAnimState::Open2Load;
                    reloadRequested = false;
                } else {
                    current = WeaponAnimState::Idle;
                }
                break;
            case WeaponAnimState::Open2Load:
                clipTimeSec = 0.0f;
                current = WeaponAnimState::Load;
                break;
            case WeaponAnimState::Load:
                clipTimeSec = 0.0f;
                current = WeaponAnimState::Load2Open;
                break;
            case WeaponAnimState::Load2Open:
            case WeaponAnimState::Raise:
                clipTimeSec = 0.0f;
                current = WeaponAnimState::Idle;
                break;
            case WeaponAnimState::Lower:
                clipTimeSec = dur;
                finishedOneShot = true;
                lowered = true;
                break;
            case WeaponAnimState::Idle:
                break;
        }
    }
};

// ---------------------------------------------------------------------------
// 4. Lightweight Animation Playback Bridge & Event Log (for renderer/session)
// ---------------------------------------------------------------------------

enum class AnimEventSource : std::uint8_t {
    Dino = 0,
    Weapon = 1,
};

enum class AnimEventKind : std::uint8_t {
    StateChanged = 0,
    OneShotCompleted = 1,
    StepFrame = 2,
    DeathDrop = 3,
};

struct AnimEvent {
    AnimEventSource source = AnimEventSource::Dino;
    AnimEventKind kind = AnimEventKind::StateChanged;
    std::string_view key;
    std::uint8_t prevState = 0;
    std::uint8_t nextState = 0;
    float timeSec = 0.0f;
};

struct AnimPlaybackSnapshot {
    DinoAnimState dinoState = DinoAnimState::Idle;
    std::string_view dinoKey = dinoAnimKey(DinoAnimState::Idle);
    float dinoNormalizedTime = 0.0f;
    float dinoBlendWeight = 1.0f;
    bool dinoTerminalDeath = false;
    std::uint32_t dinoTriggeredCountThisStep = 0;

    WeaponAnimState weaponState = WeaponAnimState::Idle;
    std::string_view weaponKey = weaponAnimKey(WeaponAnimState::Idle);
    float weaponNormalizedTime = 0.0f;
    bool weaponBusy = false;
    bool weaponLowered = false;
};

// Non-owning bridge pairing a DinoAnimMachine and WeaponAnimMachine with a
// deterministic event log so field_session / renderer callers can poll animation
// transitions without coupling directly to state-machine internals.
struct AnimPlaybackBridge {
    DinoAnimMachine dino{};
    WeaponAnimMachine weapon{};
    const DinoAnimProfile* dinoProfile = nullptr;
    std::vector<AnimEvent> events{};
    std::vector<DinoTriggeredEvent> dinoTriggeredEvents{};
    std::uint32_t dinoTriggeredCountThisStep = 0;
    float elapsedSec = 0.0f;

    void setDinoProfile(const DinoAnimProfile* profile) noexcept {
        dinoProfile = profile;
    }

    void attachDinoProfile(const DinoAnimProfile* profile,
                           const DinoAnimClipTable* table = nullptr) noexcept {
        dinoProfile = profile;
        if (table != nullptr) {
            dino.setClipTable(table);
        }
    }

    void clearEvents() noexcept {
        events.clear();
        dinoTriggeredEvents.clear();
        dinoTriggeredCountThisStep = 0;
    }

    void reset(DinoAnimState dinoInit = DinoAnimState::Idle,
               WeaponAnimState weaponInit = WeaponAnimState::Idle) {
        dino.reset(dinoInit);
        weapon.reset(weaponInit);
        events.clear();
        dinoTriggeredEvents.clear();
        dinoTriggeredCountThisStep = 0;
        elapsedSec = 0.0f;
    }

    // Event-logging wrappers for caller-initiated state transitions so events
    // capture both explicit commands and automatic one-shot completions.
    bool transitionDino(DinoAnimState next) {
        const DinoAnimState before = dino.current;
        if (!dino.transitionTo(next)) {
            return false;
        }
        events.push_back(AnimEvent{
            AnimEventSource::Dino,
            AnimEventKind::StateChanged,
            dinoAnimKey(dino.current),
            static_cast<std::uint8_t>(before),
            static_cast<std::uint8_t>(dino.current),
            elapsedSec,
        });
        return true;
    }

    bool fireWeapon() {
        const WeaponAnimState before = weapon.current;
        if (!weapon.triggerFire()) {
            return false;
        }
        if (weapon.current != before) {
            events.push_back(AnimEvent{
                AnimEventSource::Weapon,
                AnimEventKind::StateChanged,
                weaponAnimKey(weapon.current),
                static_cast<std::uint8_t>(before),
                static_cast<std::uint8_t>(weapon.current),
                elapsedSec,
            });
        }
        return true;
    }

    bool reloadWeapon() {
        const WeaponAnimState before = weapon.current;
        if (!weapon.triggerReload()) {
            return false;
        }
        // Only emit immediately when entering Open2Load; if queued during Fire,
        // step() emits StateChanged when Fire finishes.
        if (weapon.current != before) {
            events.push_back(AnimEvent{
                AnimEventSource::Weapon,
                AnimEventKind::StateChanged,
                weaponAnimKey(weapon.current),
                static_cast<std::uint8_t>(before),
                static_cast<std::uint8_t>(weapon.current),
                elapsedSec,
            });
        }
        return true;
    }

    bool raiseWeapon() {
        const WeaponAnimState before = weapon.current;
        if (!weapon.triggerRaise()) {
            return false;
        }
        events.push_back(AnimEvent{
            AnimEventSource::Weapon,
            AnimEventKind::StateChanged,
            weaponAnimKey(weapon.current),
            static_cast<std::uint8_t>(before),
            static_cast<std::uint8_t>(weapon.current),
            elapsedSec,
        });
        return true;
    }

    bool lowerWeapon() {
        const WeaponAnimState before = weapon.current;
        if (!weapon.triggerLower()) {
            return false;
        }
        events.push_back(AnimEvent{
            AnimEventSource::Weapon,
            AnimEventKind::StateChanged,
            weaponAnimKey(weapon.current),
            static_cast<std::uint8_t>(before),
            static_cast<std::uint8_t>(weapon.current),
            elapsedSec,
        });
        return true;
    }

    AnimPlaybackSnapshot snapshot() const noexcept {
        AnimPlaybackSnapshot s{};
        s.dinoState = dino.current;
        s.dinoKey = dinoAnimKey(dino.current);
        s.dinoNormalizedTime = dino.normalizedTime();
        s.dinoBlendWeight = dino.blendWeight();
        s.dinoTerminalDeath = (dino.current == DinoAnimState::Death && dino.finishedOneShot);
        s.dinoTriggeredCountThisStep = dinoTriggeredCountThisStep;

        s.weaponState = weapon.current;
        s.weaponKey = weaponAnimKey(weapon.current);
        s.weaponNormalizedTime = weapon.normalizedTime();
        s.weaponBusy = weapon.isBusy();
        s.weaponLowered = weapon.lowered;
        return s;
    }

    void step(float dtSec, float dinoSpeedScale = 1.0f) {
        const float dt = (std::isfinite(dtSec) && dtSec > 0.0f) ? dtSec : 0.0f;
        if (!std::isfinite(elapsedSec) || elapsedSec < 0.0f) {
            elapsedSec = 0.0f;
        }
        const float nextElapsed = elapsedSec + dt;
        elapsedSec = std::isfinite(nextElapsed) ? nextElapsed : std::numeric_limits<float>::max();
        dinoTriggeredCountThisStep = 0;

        const DinoAnimState dinoBefore = dino.current;
        const float dinoPrevTime = dino.clipTimeSec;
        const DinoAnimClipSpec dinoSpecBefore = dino.currentSpec(dinoBefore);
        dino.step(dt, dinoSpeedScale);
        if (dinoProfile != nullptr) {
            const bool stayedInState = (dino.current == dinoBefore);
            const float evalEndSec = stayedInState ? dino.clipTimeSec : dinoSpecBefore.durationSec;
            const bool wrapped = stayedInState && dino.wrappedLoopThisStep;
            const bool shouldEval = stayedInState || dino.completedEventThisStep;
            if (shouldEval) {
                const auto triggered = evaluateDinoAnimEvents(
                    *dinoProfile, dinoBefore, dinoSpecBefore, dinoPrevTime, evalEndSec, wrapped);
                for (const auto& ev : triggered) {
                    dinoTriggeredEvents.push_back(ev);
                    events.push_back(AnimEvent{
                        AnimEventSource::Dino,
                        ev.kind == DinoTriggeredEvent::Kind::DeathDrop
                            ? AnimEventKind::DeathDrop
                            : AnimEventKind::StepFrame,
                        ev.kind == DinoTriggeredEvent::Kind::DeathDrop
                            ? std::string_view("DeathDropSoundDelay")
                            : std::string_view("StepFrame"),
                        static_cast<std::uint8_t>(ev.state),
                        static_cast<std::uint8_t>(ev.state),
                        elapsedSec,
                    });
                    ++dinoTriggeredCountThisStep;
                }
            }
        }
        if (dino.completedEventThisStep) {
            events.push_back(AnimEvent{
                AnimEventSource::Dino,
                AnimEventKind::OneShotCompleted,
                dinoAnimKey(dinoBefore),
                static_cast<std::uint8_t>(dinoBefore),
                static_cast<std::uint8_t>(dino.current),
                elapsedSec,
            });
        }
        if (dino.current != dinoBefore) {
            events.push_back(AnimEvent{
                AnimEventSource::Dino,
                AnimEventKind::StateChanged,
                dinoAnimKey(dino.current),
                static_cast<std::uint8_t>(dinoBefore),
                static_cast<std::uint8_t>(dino.current),
                elapsedSec,
            });
        }

        const WeaponAnimState wepBefore = weapon.current;
        weapon.step(dt);
        if (weapon.completedEventThisStep) {
            events.push_back(AnimEvent{
                AnimEventSource::Weapon,
                AnimEventKind::OneShotCompleted,
                weaponAnimKey(wepBefore),
                static_cast<std::uint8_t>(wepBefore),
                static_cast<std::uint8_t>(weapon.current),
                elapsedSec,
            });
        }
        if (weapon.current != wepBefore) {
            events.push_back(AnimEvent{
                AnimEventSource::Weapon,
                AnimEventKind::StateChanged,
                weaponAnimKey(weapon.current),
                static_cast<std::uint8_t>(wepBefore),
                static_cast<std::uint8_t>(weapon.current),
                elapsedSec,
            });
        }
    }
};

// ---------------------------------------------------------------------------
// 5. Combined Renderer Frame Snapshot (Sky/TOD/Weather + Water + Animation)
// ---------------------------------------------------------------------------

struct WaterFrameSnapshot {
    float elevationRaw = 0.0f;
    float uvOffsetU = 0.0f;
    float uvOffsetV = 0.0f;
    float ripplePhaseRad = 0.0f;
    float rippleAmplitude = 0.04f;      // PLACEHOLDER: pending original binary parity
    float shorelineFoamWidthRaw = 0.5f; // PLACEHOLDER: pending original binary parity
    float reflectivity = 0.45f;         // PLACEHOLDER: pending original binary parity
    std::array<float, 3> waterFogRgb{19.0f / 255.0f, 17.0f / 255.0f, 35.0f / 255.0f};
};

inline WaterFrameSnapshot snapshotWaterSurface(const WaterSurfaceState& water) noexcept {
    WaterFrameSnapshot out{};
    out.elevationRaw = water.elevationRaw;
    out.uvOffsetU = water.uvOffsetU;
    out.uvOffsetV = water.uvOffsetV;
    out.ripplePhaseRad = water.ripplePhaseRad;
    out.rippleAmplitude = water.rippleAmplitude;
    out.shorelineFoamWidthRaw = water.shorelineFoamWidthRaw;
    out.reflectivity = water.reflectivity;
    out.waterFogRgb = water.waterFogRgb;
    return out;
}

// Single-call renderer submission snapshot combining sky/TOD/cloud/weather,
// water surface, and dinosaur/weapon animation playback state.
struct VisualFrameState {
    SkyTodFrame sky{};
    WaterFrameSnapshot water{};
    AnimPlaybackSnapshot anim{};
};

inline VisualFrameState buildVisualFrameState(const SkyTodFrame& sky,
                                              const WaterSurfaceState& water,
                                              const AnimPlaybackBridge& anim) noexcept {
    VisualFrameState frame{};
    frame.sky = sky;
    frame.water = snapshotWaterSurface(water);
    frame.anim = anim.snapshot();
    return frame;
}

// Synchronized rig advancing SkyTodRig, WaterSurfaceState, and AnimPlaybackBridge
// together and returning a single VisualFrameState for renderer submission, plus
// a lightweight material-tag cache mapping script stems to pp::DrawState.
struct VisualRig {
    SkyTodRig sky{};
    WaterSurfaceState water{};
    AnimPlaybackBridge anim{};
    VisualMaterialCache materials{};
    VisualFrameState lastFrame{};

    DrawState resolveMaterialDrawState(std::string_view stem) const noexcept {
        return materials.drawStateOrDefault(stem);
    }

    bool isMaterialFogEnabled(std::string_view stem) const noexcept {
        return materials.isFogEnabled(stem);
    }

    MaterialSortBucket materialSortBucket(std::string_view stem) const noexcept {
        return materials.sortBucket(stem);
    }

    MaterialSortKey materialSortKey(std::string_view stem, std::uint16_t materialId = 0) const noexcept {
        return materials.computeSortKey(stem, materialId);
    }

    const WeatherElementSpec* selectWeatherFromZone(const WeatherProfile& profile,
                                                    const ZoneWeatherFlags& flags,
                                                    bool preferSnow = false) noexcept {
        return sky.selectWeatherFromZone(profile, flags, preferSnow);
    }

    const VisualFrameState& step(std::int32_t minuteOfDay,
                                 float dtSec,
                                 const WindState& wind,
                                 float dinoSpeedScale = 1.0f) {
        const SkyTodFrame& skyFrame = stepEnvironment(sky, water, minuteOfDay, dtSec, wind);
        anim.step(dtSec, dinoSpeedScale);
        lastFrame = buildVisualFrameState(skyFrame, water, anim);
        return lastFrame;
    }
};

} // namespace pp::visuals
