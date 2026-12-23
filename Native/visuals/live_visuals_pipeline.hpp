#pragma once

// Unified Live Real-Time D3D11 Visuals Frame Coordinator (M4/M5)
// Connects DrawBatcher, WeatherSky, WaterAnim, SurfaceFlora, EquipVisuals,
// ImpactFx, ModelRouting, TextureRouting, and ZoneVisuals directly to
// FieldRuntime / FieldBridge gameplay outputs and D3D11 renderer frame inputs.

// <winuser.h> defines DrawState as DrawStateA/DrawStateW, colliding with pp::DrawState.
#ifdef DrawState
#undef DrawState
#endif

#include "../core/boundary_fog.hpp"
#include "../core/scene.hpp"
#include "../renderer/field_runtime.hpp"
#include "draw_batcher.hpp"
#include "equip_visuals.hpp"
#include "impact_fx.hpp"
#include "model_routing.hpp"
#include "surface_flora.hpp"
#include "texture_routing.hpp"
#include "uprez_resolver.hpp"
#include "water_anim.hpp"
#include "weather_sky.hpp"
#include "zone_visuals.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pp::visuals {

// Configuration controlling the real-time visuals pipeline.
struct LiveVisualsConfig {
    WindState wind{};
    float minutesPerSecond = 0.0f;
    float waterElevationRaw = 0.0f;
    bool enforceMandatoryFogWall = true;
    float defaultFarClip = 128.0f;
    std::string defaultWeaponKey = "Rifle";
    std::string defaultDamageProjectileKey = "RifleProj";
    std::string defaultSleepProjectileKey = "TrankProj";
    bool enableWeatherParticles = true;
    std::size_t maxWeatherParticles = 256u;
    float recoilPitchKickRad = 0.035f;
    float recoilRollKickRad = 0.012f;
    float recoilBackOffsetMeters = 0.06f;
    float recoilRecoveryRate = 12.0f;
    float viewmodelSwayAmplitude = 0.008f;
    float viewmodelSwayFrequency = 6.5f;
    float dinoWalkSpeedThreshold = kStockDinoWalkFallbackSpeedThreshold;
    float dinoRunSpeedThreshold = 5.5f;
    float dustImpactScale = 1.0f;
    float bloodImpactScale = 1.0f;
};

// Resolved fog & sky modulation clamped to respect the mandatory fog wall.
struct LiveFogWallParams {
    float fogStart = 0.0f;
    float fogEnd = 128.0f;
    float farClip = 128.0f;
    std::array<float, 3> colorRgb{0.737f, 0.965f, 1.0f};
    std::array<float, 3> waterFogRgb{0.075f, 0.067f, 0.137f};
    bool clampedToWall = false;

    [[nodiscard]] FogParams toSceneFogParams() const noexcept {
        FogParams out{};
        out.enabled = true;
        out.start = fogStart;
        out.end = fogEnd;
        out.color = colorRgb;
        return out;
    }
};

// First-person weapon/equipment viewmodel & recoil/reload animation state.
struct LiveViewmodelState {
    std::string weaponKey = "Rifle";
    std::string modelStem = "v_rifle";
    ModelVisualRoute modelRoute{};
    WeaponAnimState animState = WeaponAnimState::Idle;
    float normalizedTime = 0.0f;
    bool aiming = false;
    float aimZoom = 1.0f;
    bool reloading = false;
    float reloadProgress01 = 0.0f;
    bool visible = true;
    float recoilPitchRad = 0.0f;
    float recoilRollRad = 0.0f;
    float recoilOffsetZ = 0.0f;
    std::array<float, 2> swayOffsetXZ{0.0f, 0.0f};
    bool nightVisionActive = false;
    std::optional<OpticsOverlayDrawDesc> opticsOverlay{};
    std::string uprezTexturePath;
    UprezTextureTier uprezTextureTier = UprezTextureTier::None;
    UprezImageDimensions uprezTextureDimensions{};
};

// Per-dinosaur animation & routing state tracked across gameplay frames.
struct LiveDinoAnimInstance {
    ActorId actorId = kInvalidActorId;
    std::string speciesKey;
    std::string modelStem;
    std::string skinStem;
    ModelVisualRoute modelRoute{};
    TextureVisualRoute skinRoute{};
    std::string uprezSkinPath;
    UprezTextureTier uprezSkinTier = UprezTextureTier::None;
    UprezImageDimensions uprezSkinDimensions{};
    DinoAnimClipTable clipTable{};
    bool hasCustomClipTable = false;
    DinoAnimMachine machine{};
    WildlifeBehaviorState lastBehavior = WildlifeBehaviorState::Idle;
    ActorVitalStatus lastVitalStatus = ActorVitalStatus::Awake;
    std::array<float, 3> lastWorldPos{0.0f, 0.0f, 0.0f};
    float lastYawRad = 0.0f;
    float lastRollRad = 0.0f;
    float lastSpeedMps = 0.0f;
    float lastShrinkScale = 1.0f;
    bool transitionedThisFrame = false;
};

// Per-frame caller inputs gathered from FieldRuntime / FieldBridge / camera.
struct LiveVisualsFrameInput {
    float dtSec = 1.0f / 60.0f;
    std::array<float, 3> cameraPos{0.0f, 1.7f, 0.0f};
    float cameraYawRad = 0.0f;
    float cameraPitchRad = 0.0f;
    bool hasCameraForward = false;
    std::array<float, 3> cameraForward{0.0f, 0.0f, 1.0f};
    float farClip = 0.0f; // <= 0 falls back to config.defaultFarClip
    float playerMoveSpeedMps = 0.0f;
    std::string_view weaponKey{};
    bool weaponIsSleepPayload = false;
    bool weaponAiming = false;
    float weaponAimZoom = 1.0f;
    bool showWeaponViewmodel = true;
    bool nightVisionActive = false;
    OpticsOverlayKind activeOptic = OpticsOverlayKind::None;
    float opticsIntensity01 = 1.0f;
    float claimPortalDistance = 15.0f;
    std::vector<std::string_view> extraMaterialStems;
    std::vector<FloraInstanceDesc> floraInstances;
    const BoundaryFogPolicy* boundaryFog = nullptr;
    BoundaryPoint2D boundaryCameraXZ{};
};

// Complete renderer-ready frame data produced by LiveVisualsPipeline::stepFrame.
struct LiveVisualsFrameOutput {
    std::uint64_t frameIndex = 0u;
    VisualDrawSubmission submission{};
    SessionDrawSummary summary{};
    VisualSubmissionDigest digest{};
    LiveFogWallParams fog{};
    TimeOfDayLighting lighting{};
    CelestialBodyState celestial{};
    WeatherRenderDesc weather{};
    std::vector<WeatherParticleInstance> weatherParticles;
    std::optional<ThunderCue> triggeredThunder{};
    WaterReflectionParams waterReflection{};
    float shorelineFoam = 0.0f;
    WindState wind{};
    float windTimeSec = 0.0f;
    LiveViewmodelState viewmodel{};
    std::size_t activeDinoCount = 0u;
    std::size_t dinoStateTransitionsThisFrame = 0u;
    std::size_t activeFxCount = 0u;
    std::size_t fxSpawnedThisFrame = 0u;
    bool weaponFiredThisFrame = false;
    bool reloadStartedThisFrame = false;
    bool reloadCompletedThisFrame = false;
    bool wasReloadingPrevFrame = false;
};

// Local-space transform offsets for rendering the first-person weapon/equipment viewmodel.
struct LiveViewmodelTransform {
    std::array<float, 3> offsetLocal{0.0f, 0.0f, 0.0f};
    float pitchRad = 0.0f;
    float rollRad = 0.0f;
    float fovScale = 1.0f;
};

// Computes recoil, movement sway, reload dip/tilt, and ADS FOV scaling for the active viewmodel.
[[nodiscard]] LiveViewmodelTransform computeViewmodelTransform(
    const LiveViewmodelState& vm) noexcept;

// Local-space animation pose offset for rendering a 3D dinosaur synchronized with
// its DinoAnimMachine state (idle breath, walk/run stride bob, roar tilt, attack lunge,
// hurt flinch, sleep/death slump).
struct LiveDinoPoseOffset {
    std::array<float, 3> offsetLocal{0.0f, 0.0f, 0.0f};
    float pitchRad = 0.0f;
    float rollRad = 0.0f;
    float scaleY = 1.0f;
};

[[nodiscard]] LiveDinoPoseOffset computeDinoAnimPoseOffset(
    const LiveDinoAnimInstance& inst) noexcept;

// Portable D3D11 frame binding snapshot extracted from LiveVisualsFrameOutput.
// Bridges LiveVisualsPipeline directly to D3D11Renderer / ProductionD3D11Submitter
// without coupling PreyVisuals to <d3d11.h>.
struct D3D11VisualFrameBinding {
    FogParams fog{};
    float farClip = 128.0f;
    bool fogClampedToWall = false;
    std::array<float, 3> skyZenithColor{0.392f, 0.592f, 0.855f};
    std::array<float, 3> sunDirection{0.0f, 1.0f, 0.0f};
    std::array<float, 3> sunColor{1.0f, 1.0f, 1.0f};
    std::array<float, 3> ambientColor{0.3f, 0.35f, 0.4f};
    float daylightFactor = 1.0f;
    bool nightVisionActive = false;
    std::array<float, 2> cloudUvOffset{0.0f, 0.0f};
    std::array<float, 2> waterUvOffset{0.0f, 0.0f};
    float waterFadeDepth = 1.5f;
    float waterReflectivity = 0.45f;
    float waterRipplePhaseRad = 0.0f;
    std::array<float, 3> waterFogRgb{0.075f, 0.067f, 0.137f};
    float lightningFlash = 0.0f;
    WindState wind{};
    float windTimeSec = 0.0f;
    LiveViewmodelTransform viewmodelTransform{};
    bool hasActiveOpticOverlay = false;
    OpticsOverlayKind activeOptic = OpticsOverlayKind::None;
    float activeOpticIntensity01 = 0.0f;

    // Applies resolved fog parameters to a D3D11 DrawBatch (honoring no_fog materials).
    void applyFogToBatch(DrawBatch& batch,
                         bool respectMaterialFog = true,
                         bool materialFogEnabled = true) const noexcept;
};

// Graphics "Fog" option shared by all hunt draws: 0 = Original, 1 = Reduced, 2 = Off.
inline int& liveFogOptionModeRef() noexcept {
    static int mode = 0;
    return mode;
}
inline int liveFogOptionMode() noexcept { return liveFogOptionModeRef(); }
inline void setLiveFogOptionMode(int mode) noexcept { liveFogOptionModeRef() = (mode < 0) ? 0 : ((mode > 2) ? 2 : mode); }

// Extracts D3D11-ready frame parameters from a LiveVisualsFrameOutput.
[[nodiscard]] D3D11VisualFrameBinding buildD3D11VisualFrameBinding(
    const LiveVisualsFrameOutput& output) noexcept;

// Returns true when a sorted draw item should use additive blending (One/One).
[[nodiscard]] bool isAdditiveDrawItem(const DrawQueueItem& item,
                                      const VisualMaterialCache& materials) noexcept;

// Shifts all vertex UVs of a water DrawBatch by the current frame's wind/rain UV scroll offset.
void applyWaterUvScrollToBatch(DrawBatch& batch,
                               const std::array<float, 2>& uvOffset) noexcept;

// Applies deterministic wind-sway displacement to elevated flora vertices in a DrawBatch
// while keeping base vertices (y <= heightThresholdY) anchored to terrain.
void applyFloraWindSwayToBatch(DrawBatch& batch,
                               const WindState& wind,
                               float timeSec,
                               float heightThresholdY = 0.05f,
                               float swayGain = 0.015f) noexcept;

// Modulates vertex RGB channels by time-of-day daylight factor and lightning flash
// while keeping alpha untouched and preserving a minimum moonlight floor so night
// silhouettes (dinos, terrain, flora, viewmodel) remain visible.
// No-op when daylightFactor >= 1.0f and lightningFlash <= 0.0f.
void applyTodLightingToBatch(DrawBatch& batch,
                             float daylightFactor,
                             float lightningFlash = 0.0f,
                             float minNightAmbient = 0.28f) noexcept;

// Real-time frame coordinator connecting all Native/visuals modules to
// FieldRuntime / FieldBridge and D3D11Renderer frame submission.
class LiveVisualsPipeline {
public:
    LiveVisualsPipeline();
    explicit LiveVisualsPipeline(ZoneVisualSession* externalSession);

    void attachSession(ZoneVisualSession* externalSession) noexcept;
    void attachUprezIndex(const UprezTextureIndex* uprezIndex) noexcept;
    [[nodiscard]] const UprezTextureIndex* uprezIndex() const noexcept { return uprezIndex_; }
    [[nodiscard]] const UprezTextureEntry* resolveWorldTexture(
        std::string_view stemOrRelPath,
        TextureVisualCategory preferredCategory = TextureVisualCategory::Unknown) const noexcept;
    [[nodiscard]] const UprezTextureEntry* resolveDinoSkin(
        std::string_view skinStemOrPath) const noexcept;
    [[nodiscard]] const UprezTextureEntry* resolveWeaponOrViewmodel(
        std::string_view weaponOrViewmodelStemOrPath) const noexcept;
    [[nodiscard]] const UprezTextureEntry* resolveHudOverlay(
        std::string_view stemOrRelPath) const noexcept;
    [[nodiscard]] const UprezTextureEntry* resolveMenuArt(
        std::string_view stemOrRelPath) const noexcept;
    void configure(const LiveVisualsConfig& config);
    const LiveVisualsConfig& config() const noexcept { return config_; }

    ZoneVisualSession& session() noexcept;
    const ZoneVisualSession& session() const noexcept;

    void setWind(const WindState& wind) noexcept;
    void setTimeOfDay(std::int32_t minuteOfDay);
    std::int32_t advanceTimeOfDay(std::int32_t deltaMinutes);
    void setWeatherIntensity(float intensity01) noexcept;
    void triggerLightning(float intensity = 1.0f) noexcept;
    void setWaterElevation(float elevationRaw) noexcept;
    bool selectWeatherElement(bool preferSnow = false) noexcept;
    bool bindDinoProfile(std::string_view speciesName, const DinoAnimClipTable* overrideClipTable = nullptr) noexcept;

    // Maps FieldActorSyncState behavior/vitals/velocity to a target DinoAnimState.
    static DinoAnimState classifyDinoAnimState(const FieldActorSyncState& actor,
                                               float speedMps,
                                               float walkSpeedThreshold,
                                               float runSpeedThreshold) noexcept;

    // Steps a full real-time frame using optional gameplay tick & actor sync state.
    LiveVisualsFrameOutput stepFrame(
        const LiveVisualsFrameInput& input,
        const FieldTickResult* tick = nullptr,
        const std::vector<FieldActorSyncState>* actors = nullptr);

    // Convenience helper driving directly from a FieldRuntime instance + latest tick.
    LiveVisualsFrameOutput stepFromFieldRuntime(
        const FieldRuntime& runtime,
        const FieldTickResult& tick,
        const LiveVisualsFrameInput& input);

    const std::unordered_map<ActorId, LiveDinoAnimInstance>& dinoAnims() const noexcept {
        return dinoAnims_;
    }
    const LiveViewmodelState& viewmodel() const noexcept { return viewmodel_; }
    const LiveVisualsFrameOutput& lastOutput() const noexcept { return lastOutput_; }
    std::uint64_t frameIndex() const noexcept { return frameIndex_; }

    void reset();

private:
    std::size_t syncFieldActors(const std::vector<FieldActorSyncState>& actors,
                                float dtSec,
                                const std::array<float, 3>& cameraPos,
                                std::string_view projectileKey,
                                bool isSleepPayload,
                                ActorId shotHitActorId = kInvalidActorId);
    std::size_t consumeFieldEvents(const FieldTickResult& tick,
                                   const std::vector<FieldActorSyncState>* actors,
                                   const LiveVisualsFrameInput& input,
                                   bool& outFired,
                                   bool& outReloadStarted,
                                   bool& outReloadCompleted);
    void updateViewmodel(const LiveVisualsFrameInput& input,
                         const FieldTickResult* tick,
                         float dtSec,
                         bool firedThisFrame,
                         bool reloadStarted,
                         bool reloadCompleted);
    LiveFogWallParams resolveFogWall(const VisualDrawSubmission& submission,
                                     const TimeOfDayLighting& lighting,
                                     const LiveVisualsFrameInput& input) const noexcept;

    LiveVisualsConfig config_{};
    ZoneVisualSession ownedSession_{};
    ZoneVisualSession* activeSession_ = nullptr;
    const UprezTextureIndex* uprezIndex_ = nullptr;
    std::unordered_map<ActorId, LiveDinoAnimInstance> dinoAnims_{};
    LiveViewmodelState viewmodel_{};
    LiveVisualsFrameOutput lastOutput_{};
    std::uint64_t frameIndex_ = 0u;
    float windTimeSec_ = 0.0f;
    float swayPhaseRad_ = 0.0f;
    bool wasReloading_ = false;
    float recoilImpulse_ = 0.0f;
};

} // namespace pp::visuals
