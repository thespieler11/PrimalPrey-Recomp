#pragma once

// <winuser.h> (via <windows.h>) defines DrawState as DrawStateA/DrawStateW,
// which collides with pp::DrawState in core/scene.hpp.
#ifdef DrawState
#undef DrawState
#endif

#include "core/audio_router.hpp"
#include "core/bounds.hpp"
#include "core/camera.hpp"
#include "core/field_objectives.hpp"
#include "core/field_session.hpp"
#include "core/field_weapon.hpp"
#include "core/geometry.hpp"
#include "core/hunt.hpp"
#include "core/playback.hpp"
#include "core/projectiles.hpp"
#include "core/scene.hpp"
#include "renderer/actor_playback.hpp"
#include "renderer/field_runtime.hpp"
#include "renderer/placed_models.hpp"
#include "renderer/walk_device.hpp"
#include "renderer/walk_runtime.hpp"

#if defined(_WIN32) && defined(_WIN64) && !defined(PP_FIELD_BRIDGE_CPU_ONLY)
#include "renderer/d3d11.hpp"
#include "renderer/field_reticle.hpp"
#define PP_FIELD_BRIDGE_HAS_D3D11 1
#endif

#ifdef DrawState
#undef DrawState
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <ios>
#include <limits>
#include <memory>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp {

// Compact C++17 host gameplay bridge connecting:
//   - Native/renderer/field_runtime.hpp  (FieldRuntime / FieldSession / FieldActorSyncState)
//   - Native/renderer/field_reticle.hpp  (FieldReticleOverlay / FieldReticleHitTimer)
//   - Native/renderer/walk_device.hpp    (WalkActionInput / WalkActionConfig)
//   - Native/renderer/walk_runtime.hpp   (WalkRuntime / ZoneWalkFrame)
//   - Native/renderer/actor_playback.hpp (ActorPlaybackScene animated local meshes)
//
// Responsibilities:
//   1) Builds FieldLoadedActor descriptors (including frame-0 world AABBs) from an assembled
//      ActorPlaybackScene + HuntSpawnResult and initializes FieldRuntime.
//   2) Translates WalkDevice actions (fire, aim, reload, wheel/button zoom & payload switch)
//      into FieldTickInput + payload mode toggles without double-applying shared wheel/pad edges.
//   3) Mirrors animated actor batches from ActorPlaybackScene with zero per-frame heap
//      allocations, updates world matrices & frustum bounds from FieldActorSyncState
//      (freezing pose animation when incapacitated), and submits through D3D11Renderer or
//      ProductionD3D11Submitter while preserving mandatory boundary fog.
//   4) Drives optical aim-zoom FOV and high-contrast reticle + recent-hit feedback rendering
//      identically for live swapchain (--walk) and offscreen PNG (--walk-seconds) targets.

enum class FieldWeaponPayloadMode : std::uint8_t {
    Damage = 0u,
    Sleep = 1u,
};

inline const char* fieldWeaponPayloadModeLabel(FieldWeaponPayloadMode mode) noexcept {
    switch (mode) {
        case FieldWeaponPayloadMode::Damage: return "damage";
        case FieldWeaponPayloadMode::Sleep: return "sleep";
    }
    return "damage";
}

// PLACEHOLDER: pending PrimalPrey.exe parity — shell bridge gameplay defaults (zoom range/step, damage/sleep per shot, reticle feedback tuning).
struct FieldBridgeConfig {
    FieldRuntimeConfig runtime = [] {
        FieldRuntimeConfig cfg{};
        // Never override the equipped weapon's real payload from the mission type: a lethal
        // weapon (sniper, shotgun, ...) must always fire its lethal projectile.
        cfg.autoSelectWeaponPayloadFromMission = false;
        cfg.session.weapon.aimZoomMin = 2.0f;
        cfg.session.weapon.aimZoomMax = 4.0f;
        cfg.session.weapon.aimZoomStep = 0.5f;
        return cfg;
    }();
    float damagePerShot = 25.0f;
    float sleepDosePerShot = 50.0f;
    std::optional<ProjectileSpec> damageProjectile;
    std::optional<ProjectileSpec> sleepProjectile;
    float projectileDamageRoll01 = 0.5f;
    bool enableReticle = true;
    bool enableNightVisionOverlay = true; // Tints viewport when SPlayer::vtable[22] activates mode 2.
    bool enableHudStatus = false; // Enabled in interactive --walk mode; off in offscreen reticle readbacks.
    bool enableAudioDistanceCull = false; // Opt-in exe 0x004C59C0 / 0x004C5A0C > 400.0f spatialized sound cull.
    bool enableFootstepAudioCues = false; // Opt-in PlayerSounds footstep/quicksand slots 0..8 (0x004B0BB0..0x004B115E).
    float hudTextPixelSize = 2.0f;
    bool tightenReticleOnAim = true;
    float aimReticleGapScale = 0.55f;
    float hitFeedbackDurationSeconds = 0.22f;
    bool logLiveEvents = true;
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
    d3d11::FieldReticleParams reticle{};
#endif
};

struct FieldActionBridgeOutput {
    FieldTickInput tickInput{};
    std::int32_t payloadSwitchDelta = 0;
    float zoomDelta = 0.0f;
};

struct FieldBridgeStats {
    std::uint64_t payloadSwitches = 0u;
    float maxAimZoom = 1.0f;
    std::uint64_t reticleDrawCalls = 0u;
    std::uint64_t offscreenReticleChangedPixels = 0u;
    std::uint64_t hurtFlashTriggers = 0u;
    std::uint64_t hurtFlashDrawCalls = 0u;
    std::uint64_t nightVisionOverlayDrawCalls = 0u;
    std::uint64_t outOfBoundsMessageEvents = 0u;
    std::uint64_t outOfBoundsBannerDrawCalls = 0u;
    std::uint64_t hudStatusDrawCalls = 0u;
    std::uint64_t railTrailDrawCalls = 0u;
    std::uint64_t railTrailSegmentsSubmitted = 0u;
    std::uint64_t bloodDropDecalDrawCalls = 0u;
    std::uint64_t bloodDropDecalsSubmitted = 0u;
    std::uint64_t footprintDecalDrawCalls = 0u;
    std::uint64_t footprintDecalsSubmitted = 0u;
    std::uint64_t audioCuesDispatched = 0u;
    std::uint64_t audioLoopsStarted = 0u;
    std::uint64_t audioLoopsStopped = 0u;
    std::uint64_t audioPlayerHurtCues = 0u;
    std::uint64_t audioPlayerDeathCues = 0u;
    std::uint64_t audioPlayerFootstepCues = 0u;
    std::uint64_t audioDinosaurFootstepCues = 0u;
    std::uint64_t audioCuesCulledByDistance = 0u;
    std::uint64_t audioDinosaurCallCues = 0u;
    std::uint64_t audioWeaponLoopCues = 0u;
    std::uint64_t audioWavDurationHits = 0u;
    std::size_t audioWavFilesRegistered = 0u;
    std::size_t audioActiveVoices = 0u;
    std::size_t audioActiveLoops = 0u;
    bool playerHurtVoiceActive = false;
    PlayerCollisionKind lastCollisionKind = PlayerCollisionKind::None;
    bool outOfBoundsMessageActive = false;
    std::uint32_t outOfBoundsMessageDurationMs = 0u;
    const char* outOfBoundsMessageKey = nullptr;
    std::size_t actorsMovedCount = 0u;
    double maxActorDisplacementXZ = 0.0;
    double wallElapsedSeconds = 0.0;
    double simulatedElapsedSeconds = 0.0;
};

inline const char* playerCollisionKindLabel(PlayerCollisionKind kind) noexcept {
    switch (kind) {
        case PlayerCollisionKind::None: return "none";
        case PlayerCollisionKind::StaticActor: return "static_actor";
        case PlayerCollisionKind::TreePixel: return "tree_pixel";
        case PlayerCollisionKind::Tree: return "tree";
        case PlayerCollisionKind::Terrain: return "terrain";
        case PlayerCollisionKind::Water: return "water";
        case PlayerCollisionKind::OtherActor: return "other_actor";
    }
    return "unknown";
}

namespace detail {
namespace field_bridge {

template <class T>
constexpr T minVal(T a, T b) noexcept {
    return (b < a) ? b : a;
}

template <class T>
constexpr T maxVal(T a, T b) noexcept {
    return (a < b) ? b : a;
}

template <class T>
constexpr T clampVal(T v, T lo, T hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline std::int32_t saturatingAddI32(std::int32_t a, std::int32_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + static_cast<std::int64_t>(b);
    constexpr std::int64_t kMin =
        static_cast<std::int64_t>((std::numeric_limits<std::int32_t>::min)());
    constexpr std::int64_t kMax =
        static_cast<std::int64_t>((std::numeric_limits<std::int32_t>::max)());
    if (sum < kMin) {
        return (std::numeric_limits<std::int32_t>::min)();
    }
    if (sum > kMax) {
        return (std::numeric_limits<std::int32_t>::max)();
    }
    return static_cast<std::int32_t>(sum);
}

inline std::int32_t saturatingSubI32(std::int32_t a, std::int32_t b) noexcept {
    const std::int64_t diff = static_cast<std::int64_t>(a) - static_cast<std::int64_t>(b);
    constexpr std::int64_t kMin =
        static_cast<std::int64_t>((std::numeric_limits<std::int32_t>::min)());
    constexpr std::int64_t kMax =
        static_cast<std::int64_t>((std::numeric_limits<std::int32_t>::max)());
    if (diff < kMin) {
        return (std::numeric_limits<std::int32_t>::min)();
    }
    if (diff > kMax) {
        return (std::numeric_limits<std::int32_t>::max)();
    }
    return static_cast<std::int32_t>(diff);
}

inline std::uint32_t floatBits(float v) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return bits;
}

inline bool samePlaybackSample(const PlaybackSample& a, const PlaybackSample& b) noexcept {
    return a.animated == b.animated &&
           a.hasNextFrame == b.hasNextFrame &&
           a.frameA == b.frameA &&
           a.frameB == b.frameB &&
           floatBits(a.mix) == floatBits(b.mix);
}

inline void expandBounds(Bounds& bounds, bool& hasBounds, Point p) noexcept {
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
        return;
    }
    if (!hasBounds) {
        bounds.min = p;
        bounds.max = p;
        hasBounds = true;
        return;
    }
    bounds.min.x = minVal(bounds.min.x, p.x);
    bounds.min.y = minVal(bounds.min.y, p.y);
    bounds.min.z = minVal(bounds.min.z, p.z);
    bounds.max.x = maxVal(bounds.max.x, p.x);
    bounds.max.y = maxVal(bounds.max.y, p.y);
    bounds.max.z = maxVal(bounds.max.z, p.z);
}

inline bool computeLocalVertexBounds(const std::vector<SceneVertex>& vertices,
                                     Bounds& outBounds) noexcept {
    Bounds b{};
    bool has = false;
    for (const SceneVertex& v : vertices) {
        expandBounds(b, has, v.position);
    }
    if (has) {
        outBounds = b;
    }
    return has;
}

inline bool transformBoundsToWorld(const Bounds& localBounds,
                                   const Matrix& world,
                                   Bounds& outWorldBounds) noexcept {
    const Point& mn = localBounds.min;
    const Point& mx = localBounds.max;
    const std::array<Point, 8> corners{{
        {mn.x, mn.y, mn.z},
        {mx.x, mn.y, mn.z},
        {mn.x, mx.y, mn.z},
        {mx.x, mx.y, mn.z},
        {mn.x, mn.y, mx.z},
        {mx.x, mn.y, mx.z},
        {mn.x, mx.y, mx.z},
        {mx.x, mx.y, mx.z},
    }};
    Bounds wb{};
    bool has = false;
    for (const Point& c : corners) {
        const Point wp = transformPoint(c, world);
        if (!std::isfinite(wp.x) || !std::isfinite(wp.y) || !std::isfinite(wp.z)) {
            return false;
        }
        expandBounds(wb, has, wp);
    }
    if (has) {
        outWorldBounds = wb;
    }
    return has;
}

inline bool isValidPassFilter(ModelPassFilter filter) noexcept {
    return filter == ModelPassFilter::All ||
           filter == ModelPassFilter::OpaqueOnly ||
           filter == ModelPassFilter::AlphaTestOnly ||
           filter == ModelPassFilter::OpaqueAndAlphaTest ||
           filter == ModelPassFilter::AlphaBlendOnly;
}

inline bool matchesPassFilter(ModelRenderPass pass, ModelPassFilter filter) noexcept {
    switch (filter) {
        case ModelPassFilter::All: return true;
        case ModelPassFilter::OpaqueOnly: return pass == ModelRenderPass::Opaque;
        case ModelPassFilter::AlphaTestOnly: return pass == ModelRenderPass::AlphaTest;
        case ModelPassFilter::OpaqueAndAlphaTest:
            return pass == ModelRenderPass::Opaque || pass == ModelRenderPass::AlphaTest;
        case ModelPassFilter::AlphaBlendOnly: return pass == ModelRenderPass::AlphaBlend;
    }
    return false;
}

struct StreamStateGuard {
    std::ostream& os;
    std::ios::fmtflags flags;
    std::streamsize precision;

    explicit StreamStateGuard(std::ostream& stream) noexcept
        : os(stream), flags(stream.flags()), precision(stream.precision()) {}
    ~StreamStateGuard() noexcept {
        os.flags(flags);
        os.precision(precision);
    }

    StreamStateGuard(const StreamStateGuard&) = delete;
    StreamStateGuard& operator=(const StreamStateGuard&) = delete;
};

} // namespace field_bridge
} // namespace detail

// PLACEHOLDER: pending PrimalPrey.exe parity — shell fallback damage (25.0f) and sleep (50.0f) payload values.
inline FieldWeaponConfig makeFieldWeaponConfigForPayload(
    const FieldWeaponConfig& base,
    FieldWeaponPayloadMode mode,
    float damagePerShot = 25.0f,
    float sleepDosePerShot = 50.0f) noexcept {
    FieldWeaponConfig out = base;
    if (mode == FieldWeaponPayloadMode::Sleep) {
        const float dose =
            (std::isfinite(sleepDosePerShot) && sleepDosePerShot > 0.0f)
                ? sleepDosePerShot
                : 50.0f;
        out.payload = makeSleepShotPayload(dose);
    } else {
        const float dmg =
            (std::isfinite(damagePerShot) && damagePerShot > 0.0f)
                ? damagePerShot
                : 25.0f;
        out.payload = makeDamageShotPayload(dmg, false);
    }
    return out;
}

// Binds damage (Wound) and sleep (Tranquilize) ProjectileSpecs from a parsed Projectiles.sss script
// onto FieldBridgeConfig. Returns true when at least one valid spec was bound.
inline bool applyProjectileScriptToBridgeConfig(
    FieldBridgeConfig& config,
    const ProjectileScript& script,
    std::string_view damageProjectileId = "RifleProj",
    std::string_view sleepProjectileId = "TrankProj") noexcept {
    bool any = false;
    if (const ProjectileSpec* dmg = script.findById(damageProjectileId)) {
        ShotPayload check{};
        if (makeShotPayloadFromProjectile(*dmg, check, config.projectileDamageRoll01) &&
            check.mode == ShotEffectMode::Damage) {
            config.damageProjectile = *dmg;
            any = true;
        }
    }
    if (const ProjectileSpec* slp = script.findById(sleepProjectileId)) {
        ShotPayload check{};
        if (makeShotPayloadFromProjectile(*slp, check, config.projectileDamageRoll01) &&
            check.mode == ShotEffectMode::Sleep) {
            config.sleepProjectile = *slp;
            any = true;
        }
    }
    return any;
}

// Converts assembled ActorPlaybackScene actors into FieldLoadedActor descriptors carrying
// placement/playback indices and frame-0 world AABBs for accurate shot hitboxes.
inline std::vector<FieldLoadedActor> buildFieldLoadedActorsFromPlayback(
    const ActorPlaybackScene& playback,
    const HuntSpawnResult& huntResult) {
    namespace fb = detail::field_bridge;
    const auto& animActors = playback.actors();
    std::vector<FieldLoadedActor> out;
    out.reserve(animActors.size());

    for (std::size_t ai = 0u; ai < animActors.size(); ++ai) {
        const AnimatedActorState& anim = animActors[ai];
        if (anim.spec.huntSpawnIndex >= huntResult.spawns.size()) {
            continue;
        }
        FieldLoadedActor rec{};
        rec.huntSpawnIndex = anim.spec.huntSpawnIndex;
        rec.placementIndex = anim.spec.placementIndex;
        rec.playbackActorIndex = ai;
        rec.spawn = huntResult.spawns[anim.spec.huntSpawnIndex];

        Bounds actorBounds{};
        bool hasBounds = false;
        for (const AnimatedActorBatch& ab : anim.batches) {
            if (ab.hasWorldBounds) {
                fb::expandBounds(actorBounds, hasBounds, ab.worldBounds.min);
                fb::expandBounds(actorBounds, hasBounds, ab.worldBounds.max);
            } else {
                Bounds localB{};
                Bounds worldB{};
                if (fb::computeLocalVertexBounds(ab.pmb.batch.vertices, localB) &&
                    fb::transformBoundsToWorld(localB, ab.pmb.batch.world, worldB)) {
                    fb::expandBounds(actorBounds, hasBounds, worldB.min);
                    fb::expandBounds(actorBounds, hasBounds, worldB.max);
                }
            }
        }
        if (hasBounds) {
            rec.initialWorldBounds = actorBounds;
        }
        out.push_back(std::move(rec));
    }
    return out;
}

struct FieldHudStatusLines {
    std::string weaponAmmoLine;
    std::string windLine;
};

// PLACEHOLDER: pending PrimalPrey.exe parity — shell HUD status text formatting and screen corners.
// Original exe HUD cvar/layout strings (from _local_disasm/strings_gameplay.txt):
//   cl_ammostring (0x005EED28), cl_showwind (0x005EEE04),
//   game_wind_dir (0x005EE910), game_wind_mph (0x005EE920), game_wind_mps (0x005EE930),
//   layout s hudweapon screens.scr:hudweapon (0x005F10E4).
inline const char* fieldCompassCardinal8(double bearingDeg) noexcept {
    static constexpr const char* kDirs[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    double deg = std::fmod(bearingDeg, 360.0);
    if (deg < 0.0) deg += 360.0;
    const int idx = static_cast<int>(std::floor((deg + 22.5) / 45.0)) & 7;
    return kDirs[idx];
}

inline FieldHudStatusLines formatFieldHudStatusLines(
    FieldWeaponPayloadMode payloadMode,
    const FieldWeaponConfig& weaponConfig,
    const FieldWeaponState& weaponState,
    const Point& windDirection,
    float windStrength) {
    FieldHudStatusLines out{};

    const char* modeText = (payloadMode == FieldWeaponPayloadMode::Sleep) ? "SLEEP" : "DAMAGE";
    char ammoBuf[96]{};
    if (weaponConfig.equipmentMode != kEquipmentModeDiscrete) {
        const std::int32_t disp = fieldWeaponDisplayCount(weaponState, weaponConfig);
        const std::int32_t dispMax = fieldWeaponMaxAmmoDisplay(weaponConfig);
        if (weaponState.reloading) {
            std::snprintf(ammoBuf, sizeof(ammoBuf), "%s RLD %d/%d", modeText, disp, dispMax);
        } else {
            std::snprintf(ammoBuf, sizeof(ammoBuf), "%s %d/%d", modeText, disp, dispMax);
        }
    } else if (weaponConfig.infiniteReserve) {
        if (weaponState.reloading) {
            std::snprintf(ammoBuf, sizeof(ammoBuf), "%s RLD %u/INF",
                          modeText, weaponState.ammoInMagazine);
        } else {
            std::snprintf(ammoBuf, sizeof(ammoBuf), "%s %u/INF",
                          modeText, weaponState.ammoInMagazine);
        }
    } else if (weaponState.reloading) {
        std::snprintf(ammoBuf, sizeof(ammoBuf), "%s RLD %u/%u",
                      modeText, weaponState.ammoInMagazine, weaponState.reserveAmmo);
    } else {
        std::snprintf(ammoBuf, sizeof(ammoBuf), "%s %u/%u",
                      modeText, weaponState.ammoInMagazine, weaponState.reserveAmmo);
    }
    out.weaponAmmoLine = ammoBuf;
    if (std::isfinite(weaponState.effectiveZoom) && weaponState.effectiveZoom > 1.01f) {
        char zoomBuf[24]{};
        std::snprintf(zoomBuf, sizeof(zoomBuf), " %.1fX", weaponState.effectiveZoom);
        out.weaponAmmoLine += zoomBuf;
    }

    const double wx = std::isfinite(windDirection.x) ? static_cast<double>(windDirection.x) : 0.0;
    const double wz = std::isfinite(windDirection.z) ? static_cast<double>(windDirection.z) : 0.0;
    const double mag = std::hypot(wx, wz);
    const double strength =
        (std::isfinite(windStrength) && windStrength > 0.0f) ? static_cast<double>(windStrength) : 0.0;
    const double speedMps = mag * strength;
    if (speedMps <= 1e-4) {
        out.windLine = "WIND CALM";
    } else {
        constexpr double kRadToDeg = 57.295779513082320876;
        double bearingDeg = std::atan2(wx, wz) * kRadToDeg;
        if (bearingDeg < 0.0) bearingDeg += 360.0;
        const int degInt = static_cast<int>(std::floor(bearingDeg + 0.5)) % 360;
        char windBuf[64]{};
        std::snprintf(windBuf, sizeof(windBuf), "WIND %s %03d %.1f MPS",
                      fieldCompassCardinal8(bearingDeg), degInt, speedMps);
        out.windLine = windBuf;
    }
    return out;
}

class FieldBridge {
public:
    FieldBridge() = default;
    FieldBridge(FieldBridge&&) = default;
    FieldBridge& operator=(FieldBridge&&) = default;
    FieldBridge(const FieldBridge&) = delete;
    FieldBridge& operator=(const FieldBridge&) = delete;

    static FieldBridge create(const WalkRuntime& walkRuntime,
                              const ActorPlaybackScene& playback,
                              const HuntSpawnResult& huntResult,
                              const MissionSpec* missionSpec = nullptr,
                              const DinosaurScript* dinosaurs = nullptr,
                              const FieldBridgeConfig& config = FieldBridgeConfig{}) {
        namespace fb = detail::field_bridge;

        std::vector<FieldLoadedActor> loadedActors =
            buildFieldLoadedActorsFromPlayback(playback, huntResult);

        FieldRuntimeConfig runtimeCfg = config.runtime;
        runtimeCfg.session.player.emitFootstepAudioCues =
            runtimeCfg.session.player.emitFootstepAudioCues || config.enableFootstepAudioCues;
        const bool enableDinoFootsteps =
            runtimeCfg.session.emitWildlifeFootstepAudioCues ||
            runtimeCfg.speciesTuning.emitFootstepAudioCues ||
            config.enableFootstepAudioCues;
        runtimeCfg.session.emitWildlifeFootstepAudioCues = enableDinoFootsteps;
        runtimeCfg.speciesTuning.emitFootstepAudioCues = enableDinoFootsteps;

        FieldRuntime runtime = FieldRuntime::create(
            walkRuntime,
            &huntResult,
            missionSpec,
            dinosaurs,
            runtimeCfg,
            &loadedActors);

        FieldBridge out{};
        out.config_ = config;
        out.config_.enableFootstepAudioCues = runtimeCfg.session.player.emitFootstepAudioCues;
        out.config_.runtime.session.player.emitFootstepAudioCues =
            runtimeCfg.session.player.emitFootstepAudioCues;
        out.config_.runtime.session.emitWildlifeFootstepAudioCues = enableDinoFootsteps;
        out.config_.runtime.speciesTuning.emitFootstepAudioCues = enableDinoFootsteps;
        out.audioRouter_.setDistanceCullEnabled(config.enableAudioDistanceCull);
        out.runtime_ = std::move(runtime);
        out.payloadMode_ =
            (out.runtime_.session().weaponConfig().payload.mode == ShotEffectMode::Sleep)
                ? FieldWeaponPayloadMode::Sleep
                : FieldWeaponPayloadMode::Damage;
        const std::optional<ProjectileSpec>& initProj =
            (out.payloadMode_ == FieldWeaponPayloadMode::Sleep)
                ? out.config_.sleepProjectile
                : out.config_.damageProjectile;
        if (initProj.has_value()) {
            FieldWeaponConfig nextCfg = out.runtime_.session().weaponConfig();
            if (applyProjectileSpecToWeaponConfig(
                    nextCfg, *initProj, out.config_.projectileDamageRoll01)) {
                out.runtime_.setWeapon(nextCfg, false);
            }
        }

        const auto& animActors = playback.actors();
        const auto& simActors = out.runtime_.actors();

        std::size_t opaqueCount = 0u;
        std::size_t alphaTestCount = 0u;
        std::size_t alphaBlendCount = 0u;

        out.visualActors_.reserve(animActors.size());
        for (std::size_t ai = 0u; ai < animActors.size(); ++ai) {
            const AnimatedActorState& srcActor = animActors[ai];
            std::size_t matchedSim = kInvalidFieldIndex;
            for (std::size_t si = 0u; si < simActors.size(); ++si) {
                if (simActors[si].playbackActorIndex == ai) {
                    matchedSim = si;
                    break;
                }
            }
            if (matchedSim == kInvalidFieldIndex) {
                for (std::size_t si = 0u; si < simActors.size(); ++si) {
                    if (simActors[si].placementIndex == srcActor.spec.placementIndex) {
                        matchedSim = si;
                        break;
                    }
                }
            }

            VisualActor va{};
            va.playbackActorIndex = ai;
            va.simActorIndex = matchedSim;
            va.placementIndex = srcActor.spec.placementIndex;
            va.huntSpawnIndex = srcActor.spec.huntSpawnIndex;
            va.actorId = (matchedSim < simActors.size()) ? simActors[matchedSim].actorId : kInvalidActorId;
            va.lastSyncedSample = srcActor.lastSample;
            va.poseSynced = srcActor.poseInitialized;
            va.batches.reserve(srcActor.batches.size());

            for (const AnimatedActorBatch& srcBatch : srcActor.batches) {
                VisualActorBatch vb{};
                vb.initialWorld = srcBatch.pmb.batch.world;
                vb.initialFog = srcBatch.initialFog;
                vb.acceptsFrameFog = srcBatch.acceptsFrameFog;
                vb.visibleAtSampleFrame = srcBatch.visibleAtSampleFrame;
                vb.pmb = srcBatch.pmb;
                vb.hasLocalBounds = fb::computeLocalVertexBounds(vb.pmb.batch.vertices, vb.localBounds);
                if (vb.hasLocalBounds) {
                    vb.hasWorldBounds =
                        fb::transformBoundsToWorld(vb.localBounds, vb.pmb.batch.world, vb.worldBounds);
                } else {
                    vb.worldBounds = srcBatch.worldBounds;
                    vb.hasWorldBounds = srcBatch.hasWorldBounds;
                }
                if (vb.pmb.pass == ModelRenderPass::Opaque) {
                    ++opaqueCount;
                } else if (vb.pmb.pass == ModelRenderPass::AlphaTest) {
                    ++alphaTestCount;
                } else {
                    ++alphaBlendCount;
                }
                va.batches.push_back(std::move(vb));
            }
            out.visualActors_.push_back(std::move(va));
        }

        out.hasOpaqueOrAlphaTest_ = (opaqueCount + alphaTestCount) > 0u;
        out.hasAlphaBlend_ = alphaBlendCount > 0u;
        out.visibleOpaque_.reserve(opaqueCount);
        out.visibleAlphaTest_.reserve(alphaTestCount);
        out.visibleAlphaBlend_.reserve(alphaBlendCount);
        out.alphaSortScratch_.reserve(alphaBlendCount);

        out.syncVisualActors(playback);
        return out;
    }

    FieldHudStatusLines currentHudStatusLines() const {
        const FieldSession& session = runtime_.session();
        const WildlifeMissionTuning& wt = session.config().wildlife;
        return formatFieldHudStatusLines(
            payloadMode_,
            session.weaponConfig(),
            session.weaponState(),
            wt.windDirection,
            wt.windStrength);
    }

#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
    HRESULT initializeReticle(ID3D11Device* device) noexcept {
        reticle_.reset();
        if (!config_.enableReticle) {
            return S_OK;
        }
        if (!device) {
            return E_INVALIDARG;
        }
        try {
            auto overlay = std::make_unique<d3d11::FieldReticleOverlay>();
            const HRESULT hr = overlay->initialize(device);
            if (FAILED(hr)) {
                return hr;
            }
            reticle_ = std::move(overlay);
            return S_OK;
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }
    }

    bool isReticleReady() const noexcept {
        return config_.enableReticle && reticle_ != nullptr && reticle_->isInitialized();
    }

    bool setRailTrailFrameSrv(std::size_t frameIndex,
                              d3d11::ComRef<ID3D11ShaderResourceView> srv) noexcept {
        if (!reticle_ || !reticle_->isInitialized()) {
            return false;
        }
        return reticle_->setRailTrailFrameSrv(frameIndex, std::move(srv));
    }

    void clearRailTrailFrameSrvs() noexcept {
        if (reticle_) {
            reticle_->clearRailTrailFrameSrvs();
        }
    }

    std::size_t loadedRailTrailFrameCount() const noexcept {
        return reticle_ ? reticle_->loadedRailTrailFrameCount() : 0u;
    }

    bool setBloodDropDecalSrv(d3d11::ComRef<ID3D11ShaderResourceView> srv) noexcept {
        if (!srv) {
            return false;
        }
        bloodDropDecalSrv_ = std::move(srv);
        return true;
    }

    void clearBloodDropDecalSrv() noexcept {
        bloodDropDecalSrv_.reset();
    }

    bool hasBloodDropDecalSrv() const noexcept {
        return static_cast<bool>(bloodDropDecalSrv_);
    }

    bool setFootprintDecalSrv(d3d11::ComRef<ID3D11ShaderResourceView> srv) noexcept {
        if (!srv) {
            return false;
        }
        footprintDecalSrv_ = std::move(srv);
        return true;
    }

    bool setFootprintDecalSrvForSpecies(DinosaurSpecies species,
                                        d3d11::ComRef<ID3D11ShaderResourceView> srv) noexcept {
        if (!srv || species == DinosaurSpecies::Unknown) {
            return false;
        }
        const std::size_t slot = footprintSpeciesSlot(species);
        if (slot == 0u) {
            return false;
        }
        footprintDecalSpeciesSrvs_[slot] = std::move(srv);
        return true;
    }

    void clearFootprintDecalSpeciesSrvs() noexcept {
        for (auto& srv : footprintDecalSpeciesSrvs_) {
            srv.reset();
        }
    }

    bool setHunterFootprintDecalSrv(d3d11::ComRef<ID3D11ShaderResourceView> srv) noexcept {
        if (!srv) {
            return false;
        }
        hunterFootprintDecalSrv_ = std::move(srv);
        return true;
    }

    void clearFootprintDecalSrv() noexcept {
        footprintDecalSrv_.reset();
        hunterFootprintDecalSrv_.reset();
        clearFootprintDecalSpeciesSrvs();
    }

    bool hasHunterFootprintDecalSrv() const noexcept {
        return static_cast<bool>(hunterFootprintDecalSrv_);
    }

    bool hasFootprintDecalSrvForSpecies(DinosaurSpecies species) const noexcept {
        const std::size_t slot = footprintSpeciesSlot(species);
        return slot != 0u && static_cast<bool>(footprintDecalSpeciesSrvs_[slot]);
    }

    std::size_t loadedFootprintDecalSrvCount() const noexcept {
        std::size_t count = 0u;
        for (std::size_t i = 1u; i < kMaxDinosaurSpeciesSlot; ++i) {
            if (footprintDecalSpeciesSrvs_[i]) {
                ++count;
            }
        }
        return count;
    }

    bool hasFootprintDecalSrv() const noexcept {
        return static_cast<bool>(footprintDecalSrv_) ||
               static_cast<bool>(hunterFootprintDecalSrv_) ||
               loadedFootprintDecalSrvCount() > 0u;
    }

    // PLACEHOLDER: pending PrimalPrey.exe parity — shell aim-reticle gap tightening formula.
    d3d11::FieldReticleParams currentReticleParams() const noexcept {
        namespace fb = detail::field_bridge;
        d3d11::FieldReticleParams params = config_.reticle;
        params.enabled = config_.enableReticle && params.enabled;
        if (config_.tightenReticleOnAim && std::isfinite(params.centerGapPx) && params.centerGapPx > 0.f) {
            const float blend = fb::clampVal(lastAimBlend_, 0.0f, 1.0f);
            const float targetScale = fb::clampVal(config_.aimReticleGapScale, 0.1f, 1.0f);
            const float scale = 1.0f - (1.0f - targetScale) * blend;
            params.centerGapPx = fb::clampVal(params.centerGapPx * scale, 0.0f, 256.0f);
        }
        params.hit = hitTimer_.feedback();
        return params;
    }

    template <class SubmitterT>
    HRESULT drawReticle(SubmitterT& submitter,
                        const d3d11::OffscreenPassTarget& target) noexcept {
        if (!config_.enableReticle) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        const d3d11::FieldReticleParams params = currentReticleParams();
        const HRESULT hr = reticle_->draw(submitter, target, params);
        if (SUCCEEDED(hr) && params.enabled) {
            ++stats_.reticleDrawCalls;
        }
        return hr;
    }

    d3d11::FieldScreenFlashParams currentNightVisionOverlayParams() const noexcept {
        return d3d11::makeNightVisionOverlayParams(
            runtime_.session().isNightVisionActive(),
            config_.enableReticle && config_.enableNightVisionOverlay);
    }

    template <class SubmitterT>
    HRESULT drawNightVisionOverlay(SubmitterT& submitter,
                                   const d3d11::OffscreenPassTarget& target) noexcept {
        if (!config_.enableReticle || !config_.enableNightVisionOverlay) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        const d3d11::FieldScreenFlashParams params = currentNightVisionOverlayParams();
        if (!params.enabled || !(params.alpha > 0.f)) {
            return S_OK;
        }
        const HRESULT hr = reticle_->drawScreenFlash(submitter, target, params);
        if (SUCCEEDED(hr)) {
            ++stats_.nightVisionOverlayDrawCalls;
        }
        return hr;
    }

    template <class SubmitterT>
    HRESULT drawNightVisionOverlay(SubmitterT& submitter,
                                   ID3D11RenderTargetView* colorTarget) noexcept {
        if (!config_.enableReticle || !config_.enableNightVisionOverlay) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        const d3d11::FieldScreenFlashParams params = currentNightVisionOverlayParams();
        if (!params.enabled || !(params.alpha > 0.f)) {
            return S_OK;
        }
        const HRESULT hr = reticle_->drawScreenFlash(submitter, colorTarget, params);
        if (SUCCEEDED(hr)) {
            ++stats_.nightVisionOverlayDrawCalls;
        }
        return hr;
    }

    d3d11::FieldScreenFlashParams currentHurtFlashParams() const noexcept {
        d3d11::FieldScreenFlashParams params = hurtFlashTimer_.params();
        params.enabled = config_.enableReticle && params.enabled;
        return params;
    }

    template <class SubmitterT>
    HRESULT drawHurtFlash(SubmitterT& submitter,
                          const d3d11::OffscreenPassTarget& target) noexcept {
        if (!config_.enableReticle) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        const d3d11::FieldScreenFlashParams params = currentHurtFlashParams();
        if (!params.enabled || !(params.alpha > 0.f)) {
            return S_OK;
        }
        const HRESULT hr = reticle_->drawScreenFlash(submitter, target, params);
        if (SUCCEEDED(hr)) {
            ++stats_.hurtFlashDrawCalls;
        }
        return hr;
    }

    template <class SubmitterT>
    HRESULT drawHurtFlash(SubmitterT& submitter,
                          ID3D11RenderTargetView* colorTarget) noexcept {
        if (!config_.enableReticle) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        const d3d11::FieldScreenFlashParams params = currentHurtFlashParams();
        if (!params.enabled || !(params.alpha > 0.f)) {
            return S_OK;
        }
        const HRESULT hr = reticle_->drawScreenFlash(submitter, colorTarget, params);
        if (SUCCEEDED(hr)) {
            ++stats_.hurtFlashDrawCalls;
        }
        return hr;
    }

    d3d11::FieldOutOfBoundsBannerParams currentOutOfBoundsBannerParams() const noexcept {
        d3d11::FieldOutOfBoundsBannerParams params = outOfBoundsBannerTimer_.params();
        params.enabled = config_.enableReticle && params.enabled;
        return params;
    }

    template <class SubmitterT>
    HRESULT drawOutOfBoundsBanner(SubmitterT& submitter,
                                  const d3d11::OffscreenPassTarget& target) noexcept {
        if (!config_.enableReticle) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        const d3d11::FieldOutOfBoundsBannerParams params = currentOutOfBoundsBannerParams();
        if (!params.enabled || !(params.opacity > 0.f)) {
            return S_OK;
        }
        const HRESULT hr = reticle_->drawOutOfBoundsBanner(submitter, target, params);
        if (SUCCEEDED(hr)) {
            ++stats_.outOfBoundsBannerDrawCalls;
        }
        return hr;
    }

    template <class SubmitterT>
    HRESULT drawOutOfBoundsBanner(SubmitterT& submitter,
                                  ID3D11RenderTargetView* colorTarget) noexcept {
        if (!config_.enableReticle) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        const d3d11::FieldOutOfBoundsBannerParams params = currentOutOfBoundsBannerParams();
        if (!params.enabled || !(params.opacity > 0.f)) {
            return S_OK;
        }
        const HRESULT hr = reticle_->drawOutOfBoundsBanner(submitter, colorTarget, params);
        if (SUCCEEDED(hr)) {
            ++stats_.outOfBoundsBannerDrawCalls;
        }
        return hr;
    }

    template <class SubmitterT>
    HRESULT drawHudText(SubmitterT& submitter,
                        const d3d11::OffscreenPassTarget& target,
                        const d3d11::FieldHudTextParams& params) noexcept {
        if (!config_.enableReticle) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        if (!params.enabled || !params.text || params.text[0] == '\0' || !(params.opacity > 0.f)) {
            return S_OK;
        }
        return reticle_->drawHudText(submitter, target, params);
    }

    template <class SubmitterT>
    HRESULT drawHudText(SubmitterT& submitter,
                        ID3D11RenderTargetView* colorTarget,
                        const d3d11::FieldHudTextParams& params) noexcept {
        if (!config_.enableReticle) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        if (!params.enabled || !params.text || params.text[0] == '\0' || !(params.opacity > 0.f)) {
            return S_OK;
        }
        return reticle_->drawHudText(submitter, colorTarget, params);
    }

    template <class SubmitterT>
    HRESULT drawHudStatus(SubmitterT& submitter,
                          const d3d11::OffscreenPassTarget& target) noexcept {
        if (!config_.enableHudStatus || !config_.enableReticle) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        if (target.viewport.width <= 0.f || target.viewport.height <= 0.f) {
            return S_OK;
        }
        try {
            const FieldHudStatusLines lines = currentHudStatusLines();
            const float px = (std::isfinite(config_.hudTextPixelSize) && config_.hudTextPixelSize > 0.f)
                ? config_.hudTextPixelSize
                : 2.0f;
            const float margin = 16.0f;
            const float lineH = 7.0f * px;

            d3d11::FieldHudTextParams windParams{};
            windParams.text = lines.windLine.c_str();
            windParams.xPx = margin;
            windParams.yPx = margin;
            windParams.pixelSize = px;
            windParams.color = d3d11::FieldReticleColor{226u, 240u, 250u, 236u};

            HRESULT hr = drawHudText(submitter, target, windParams);
            if (FAILED(hr)) return hr;

            d3d11::FieldHudTextParams ammoParams{};
            ammoParams.text = lines.weaponAmmoLine.c_str();
            ammoParams.xPx = margin;
            ammoParams.yPx = std::max(margin, target.viewport.height - lineH - margin);
            ammoParams.pixelSize = px;
            ammoParams.color = (payloadMode_ == FieldWeaponPayloadMode::Sleep)
                ? d3d11::FieldReticleColor{170u, 224u, 255u, 244u}
                : d3d11::FieldReticleColor{246u, 250u, 220u, 244u};

            hr = drawHudText(submitter, target, ammoParams);
            if (SUCCEEDED(hr)) {
                ++stats_.hudStatusDrawCalls;
            }
            return hr;
        } catch (...) {
            return E_OUTOFMEMORY;
        }
    }

    template <class SubmitterT>
    HRESULT drawHudStatus(SubmitterT& submitter,
                          ID3D11RenderTargetView* colorTarget) noexcept {
        if (!config_.enableHudStatus || !config_.enableReticle) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        if (!colorTarget) {
            return E_INVALIDARG;
        }
        pp::Viewport vp{};
        ID3D11Resource* res = nullptr;
        colorTarget->GetResource(&res);
        if (res) {
            ID3D11Texture2D* tex = nullptr;
            if (SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D),
                                              reinterpret_cast<void**>(&tex))) && tex) {
                D3D11_TEXTURE2D_DESC desc{};
                tex->GetDesc(&desc);
                vp.width = static_cast<float>(desc.Width);
                vp.height = static_cast<float>(desc.Height);
                tex->Release();
            }
            res->Release();
        }
        if (vp.width <= 0.f || vp.height <= 0.f) {
            return S_OK;
        }
        d3d11::OffscreenPassTarget target{};
        target.colorTarget = colorTarget;
        target.viewport = vp;
        return drawHudStatus(submitter, target);
    }

    template <class SubmitterT>
    HRESULT drawRailTrails(SubmitterT& submitter,
                           const d3d11::OffscreenPassTarget& target) noexcept {
        if (!hasFrameCamera_ || !reticle_ || !reticle_->isInitialized()) {
            return S_OK;
        }
        const auto& trails = runtime_.session().activeRailTrails();
        if (trails.empty()) {
            return S_OK;
        }
        try {
            railTrailScratch_.clear();
            railTrailScratch_.reserve(trails.size());
            for (const FieldRailTrailInstance& inst : trails) {
                if (inst.state.expired) {
                    continue;
                }
                d3d11::FieldRailTrailSegment seg{};
                seg.origin = inst.origin;
                seg.endPoint = inst.endPoint;
                seg.frameIndex = inst.state.currentFrame;
                railTrailScratch_.push_back(seg);
            }
            if (railTrailScratch_.empty()) {
                return S_OK;
            }
            d3d11::FieldRailTrailRenderParams params{};
            params.viewProjection = lastViewProjection_;
            params.cameraEye = lastCameraEye_;
            params.useDepthReadOnly = (target.depthTarget != nullptr);
            params.frameSrvs = reticle_->railTrailFrameSrvs();
            const HRESULT hr = reticle_->drawRailTrails(
                submitter, target, railTrailScratch_.data(), railTrailScratch_.size(), params);
            if (SUCCEEDED(hr)) {
                ++stats_.railTrailDrawCalls;
                stats_.railTrailSegmentsSubmitted += railTrailScratch_.size();
            }
            return hr;
        } catch (...) {
            return E_OUTOFMEMORY;
        }
    }

    // Submits accumulated FieldRuntime blood-drop decals (SDinosaur::vtable[42] -> 0x004500F7)
    // as a single alpha-blended, read-only-depth DrawBatch when a decal SRV is bound.
    template <class SubmitterT>
    HRESULT submitBloodDropDecals(SubmitterT& submitter,
                                  const d3d11::OffscreenPassTarget& target,
                                  const FogParams& fog = {},
                                  const BloodDropDecalBatchOptions* overrides = nullptr) noexcept {
        if (!hasFrameCamera_ || !bloodDropDecalSrv_ || runtime_.bloodDropDecals().empty()) {
            return S_OK;
        }
        try {
            BloodDropDecalBatchOptions opts =
                overrides ? *overrides : BloodDropDecalBatchOptions{};
            opts.viewProjection = lastViewProjection_;
            opts.fog = fog;
            opts.enableDepthTest = (target.depthTarget != nullptr);
            opts.texture.bound = true;
            if (!runtime_.buildBloodDropDecalBatch(opts, bloodDropBatchScratch_)) {
                return S_OK;
            }
            const HRESULT hr =
                submitter.submitBatch(target, bloodDropBatchScratch_, bloodDropDecalSrv_.get());
            if (SUCCEEDED(hr)) {
                ++stats_.bloodDropDecalDrawCalls;
                stats_.bloodDropDecalsSubmitted +=
                    static_cast<std::uint64_t>(bloodDropBatchScratch_.indices.size() / 6u);
            }
            return hr;
        } catch (...) {
            return E_OUTOFMEMORY;
        }
    }

    // Submits accumulated FieldRuntime footprint decals (Dinosaurs.sss FootPrintScale)
    // grouped by DinosaurSpecies when per-species SRVs are bound, falling back to
    // the single default footprintDecalSrv_ otherwise.
    template <class SubmitterT>
    HRESULT submitFootprintDecals(SubmitterT& submitter,
                                  const d3d11::OffscreenPassTarget& target,
                                  const FogParams& fog = {},
                                  const FootprintDecalBatchOptions* overrides = nullptr) noexcept {
        const auto& decals = runtime_.footprintDecals();
        if (!hasFrameCamera_ || decals.empty() || !hasFootprintDecalSrv()) {
            return S_OK;
        }
        try {
            FootprintDecalBatchOptions opts =
                overrides ? *overrides : FootprintDecalBatchOptions{};
            opts.viewProjection = lastViewProjection_;
            opts.fog = fog;
            opts.enableDepthTest = (target.depthTarget != nullptr);
            opts.texture.bound = true;

            if (loadedFootprintDecalSrvCount() == 0u && !hunterFootprintDecalSrv_) {
                if (!footprintDecalSrv_ ||
                    !runtime_.buildFootprintDecalBatch(opts, footprintBatchScratch_)) {
                    return S_OK;
                }
                const HRESULT hr =
                    submitter.submitBatch(target, footprintBatchScratch_, footprintDecalSrv_.get());
                if (SUCCEEDED(hr)) {
                    ++stats_.footprintDecalDrawCalls;
                    stats_.footprintDecalsSubmitted +=
                        static_cast<std::uint64_t>(footprintBatchScratch_.indices.size() / 6u);
                }
                return hr;
            }

            std::array<bool, kMaxDinosaurSpeciesSlot> present{};
            bool hasHunter = false;
            for (const FieldFootprintEvent& fp : decals) {
                if (fp.isHunter) {
                    hasHunter = true;
                } else {
                    present[footprintSpeciesSlot(fp.species)] = true;
                }
            }

            HRESULT lastHr = S_OK;
            for (std::size_t slot = 0u; slot < kMaxDinosaurSpeciesSlot; ++slot) {
                if (!present[slot]) {
                    continue;
                }
                ID3D11ShaderResourceView* srv =
                    (slot != 0u && footprintDecalSpeciesSrvs_[slot])
                        ? footprintDecalSpeciesSrvs_[slot].get()
                        : footprintDecalSrv_.get();
                if (!srv) {
                    continue;
                }
                const DinosaurSpecies sp = static_cast<DinosaurSpecies>(slot);
                if (!runtime_.buildFootprintDecalBatchForSpecies(sp, opts, footprintBatchScratch_)) {
                    continue;
                }
                const HRESULT hr = submitter.submitBatch(target, footprintBatchScratch_, srv);
                if (FAILED(hr)) {
                    return hr;
                }
                lastHr = hr;
                ++stats_.footprintDecalDrawCalls;
                stats_.footprintDecalsSubmitted +=
                    static_cast<std::uint64_t>(footprintBatchScratch_.indices.size() / 6u);
            }
            if (hasHunter) {
                ID3D11ShaderResourceView* hunterSrv =
                    hunterFootprintDecalSrv_ ? hunterFootprintDecalSrv_.get()
                                             : footprintDecalSrv_.get();
                if (hunterSrv &&
                    runtime_.buildHunterFootprintDecalBatch(opts, footprintBatchScratch_)) {
                    const HRESULT hr =
                        submitter.submitBatch(target, footprintBatchScratch_, hunterSrv);
                    if (FAILED(hr)) {
                        return hr;
                    }
                    lastHr = hr;
                    ++stats_.footprintDecalDrawCalls;
                    stats_.footprintDecalsSubmitted +=
                        static_cast<std::uint64_t>(footprintBatchScratch_.indices.size() / 6u);
                }
            }
            return lastHr;
        } catch (...) {
            return E_OUTOFMEMORY;
        }
    }

    template <class SubmitterT>
    HRESULT drawFieldOverlays(SubmitterT& submitter,
                              const d3d11::OffscreenPassTarget& target) noexcept {
        HRESULT hr = drawRailTrails(submitter, target);
        if (FAILED(hr)) return hr;
        hr = drawNightVisionOverlay(submitter, target);
        if (FAILED(hr)) return hr;
        hr = drawHurtFlash(submitter, target);
        if (FAILED(hr)) return hr;
        hr = drawOutOfBoundsBanner(submitter, target);
        if (FAILED(hr)) return hr;
        hr = drawHudStatus(submitter, target);
        if (FAILED(hr)) return hr;
        return drawReticle(submitter, target);
    }

    template <class SubmitterT>
    HRESULT drawFieldOverlays(SubmitterT& submitter,
                              ID3D11RenderTargetView* colorTarget) noexcept {
        HRESULT hr = drawNightVisionOverlay(submitter, colorTarget);
        if (FAILED(hr)) return hr;
        hr = drawHurtFlash(submitter, colorTarget);
        if (FAILED(hr)) return hr;
        hr = drawOutOfBoundsBanner(submitter, colorTarget);
        if (FAILED(hr)) return hr;
        hr = drawHudStatus(submitter, colorTarget);
        if (FAILED(hr)) return hr;
        return drawReticle(submitter, colorTarget);
    }

    template <class SubmitterT>
    HRESULT drawReticle(SubmitterT& submitter,
                        ID3D11RenderTargetView* colorTarget) noexcept {
        if (!config_.enableReticle) {
            return S_OK;
        }
        if (!reticle_ || !reticle_->isInitialized()) {
            return E_UNEXPECTED;
        }
        const d3d11::FieldReticleParams params = currentReticleParams();
        const HRESULT hr = reticle_->draw(submitter, colorTarget, params);
        if (SUCCEEDED(hr) && params.enabled) {
            ++stats_.reticleDrawCalls;
        }
        return hr;
    }

    template <class SubmitterT>
    HRESULT submitActors(SubmitterT& submitter,
                         const d3d11::OffscreenPassTarget& target,
                         const d3d11::PlacedModelGpuCache& gpuCache,
                         ModelPassFilter filter = ModelPassFilter::All,
                         d3d11::PlacedModelSubmitStats* outStats = nullptr,
                         bool allowSkipMissingSrv = true) const noexcept {
        if (outStats) {
            *outStats = d3d11::PlacedModelSubmitStats{};
        }
        if (!detail::field_bridge::isValidPassFilter(filter)) {
            return E_INVALIDARG;
        }

        HRESULT resultHr = S_OK;
        forEachVisibleActorBatchWhile(filter, [&](const PlacedModelBatch& pmb) noexcept -> bool {
            if (!pmb.batch.texture.bound) {
                if (allowSkipMissingSrv) {
                    if (outStats) ++outStats->batchesSkippedUnbound;
                    return true;
                }
                resultHr = E_INVALIDARG;
                return false;
            }
            ID3D11ShaderResourceView* srv = gpuCache.findSrv(pmb.batch.texture.id);
            if (!srv) {
                if (allowSkipMissingSrv) {
                    if (outStats) ++outStats->batchesSkippedMissingSrv;
                    return true;
                }
                resultHr = E_INVALIDARG;
                return false;
            }
            const d3d11::BlendMode blendMode =
                pmb.usesAdditiveBlend ? d3d11::BlendMode::Additive : d3d11::BlendMode::Standard;
            const HRESULT hr = submitter.submitBatch(target, pmb.batch, srv, blendMode);
            if (FAILED(hr)) {
                resultHr = hr;
                return false;
            }
            if (outStats) {
                ++outStats->batchesSubmitted;
                if (pmb.usesAdditiveBlend) {
                    ++outStats->batchesSubmittedAdditive;
                }
                outStats->trianglesSubmitted += pmb.batch.indices.size() / 3u;
            }
            return true;
        });
        return resultHr;
    }
#endif

    // Translates WalkDevice actions (already merged across desktop Raw Input + XInput with
    // trigger hysteresis and sub-frame tap preservation) into FieldTickInput + payload/zoom edges.
    // While aiming: mouse wheel and gamepad RB/LB adjust optical magnification without switching
    // payload; Q / Mouse3 / gamepad North still switch payload. When un-aimed: all payloadSwitchDelta
    // sources switch weapon payload (damage <-> sleep).
    // PLACEHOLDER: pending PrimalPrey.exe parity — shell input arbitration rules (zoom vs payload switch while aiming).
    FieldActionBridgeOutput translateWalkActionInput(
        const pp::input::WalkInput& walkInput,
        const WalkActionInput& actions,
        const pp::input::Pad& pad,
        bool focused,
        const WalkActionConfig& actionConfig = {}) noexcept {
        FieldActionBridgeOutput out{};
        out.tickInput.focused = focused;
        if (!focused) {
            out.tickInput.weapon.focused = false;
            prevPadZoomIn_ = false;
            prevPadZoomOut_ = false;
            return out;
        }

        out.tickInput.walk = walkInput;
        out.tickInput.weapon.focused = true;
        out.tickInput.weapon.fireHeld = actions.effectiveFireHeld();
        out.tickInput.weapon.aimHeld = actions.aimHeld;
        out.tickInput.weapon.reloadHeld = actions.effectiveReloadHeld();

        std::int32_t rbEdge = 0;
        std::int32_t lbEdge = 0;
        if (pad.connected) {
            const std::size_t zinIdx = pp::input::index(pp::input::Control::RB);
            const std::size_t zoutIdx = pp::input::index(pp::input::Control::LB);
            const bool zin = (zinIdx < pp::input::index(pp::input::Control::LT)) && pad.buttons[zinIdx];
            const bool zout = (zoutIdx < pp::input::index(pp::input::Control::LT)) && pad.buttons[zoutIdx];
            if (zin && !prevPadZoomIn_) {
                rbEdge = 1;
            }
            if (zout && !prevPadZoomOut_) {
                lbEdge = 1;
            }
            prevPadZoomIn_ = zin;
            prevPadZoomOut_ = zout;
        } else {
            prevPadZoomIn_ = false;
            prevPadZoomOut_ = false;
        }

        std::int32_t payloadDelta = actions.payloadSwitchDelta;
        std::int32_t zoomNotches = 0;
        if (actions.aimHeld) {
            namespace fb = detail::field_bridge;
            if (actions.mouseWheelNotches != 0) {
                zoomNotches = fb::saturatingAddI32(zoomNotches, actions.mouseWheelNotches);
                if (actionConfig.mouseWheelSwitchesPayload) {
                    payloadDelta = fb::saturatingSubI32(payloadDelta, actions.mouseWheelNotches);
                }
            }
            if (rbEdge != 0) {
                zoomNotches = fb::saturatingAddI32(zoomNotches, rbEdge);
                if (actionConfig.padPayloadNext == pp::input::Control::RB &&
                    actionConfig.padPayloadNext != actionConfig.padPayloadSwitch) {
                    payloadDelta = fb::saturatingSubI32(payloadDelta, rbEdge);
                }
            }
            if (lbEdge != 0) {
                zoomNotches = fb::saturatingSubI32(zoomNotches, lbEdge);
                if (actionConfig.padPayloadPrev == pp::input::Control::LB &&
                    actionConfig.padPayloadPrev != actionConfig.padPayloadSwitch &&
                    actionConfig.padPayloadPrev != actionConfig.padPayloadNext) {
                    payloadDelta = fb::saturatingAddI32(payloadDelta, lbEdge);
                }
            }
        }

        out.zoomDelta = static_cast<float>(zoomNotches);
        out.tickInput.weapon.zoomDelta = out.zoomDelta;
        out.payloadSwitchDelta = payloadDelta;
        return out;
    }

    bool setPayloadMode(FieldWeaponPayloadMode mode) noexcept {
        if (!runtime_.hasSession()) {
            return false;
        }
        if (mode == payloadMode_) {
            return true;
        }
        FieldWeaponConfig nextCfg = runtime_.session().weaponConfig();
        const std::optional<ProjectileSpec>& boundProj =
            (mode == FieldWeaponPayloadMode::Sleep)
                ? config_.sleepProjectile
                : config_.damageProjectile;
        if (!(boundProj.has_value() &&
              applyProjectileSpecToWeaponConfig(
                  nextCfg, *boundProj, config_.projectileDamageRoll01))) {
            nextCfg = makeFieldWeaponConfigForPayload(
                nextCfg, mode, config_.damagePerShot, config_.sleepDosePerShot);
        }
        if (!runtime_.setWeapon(nextCfg, false)) {
            return false;
        }
        payloadMode_ = mode;
        ++stats_.payloadSwitches;
        return true;
    }

    // Applies an explicit ProjectileSpec (e.g. RailProj, ShotgunProj, TrankRifleProj) to the
    // active weapon configuration, layering matching SDW* constructor defaults from
    // kOriginalWeaponSpecs (0x00462B70..0x004666B0) when available, and updating payloadMode_.
    bool setProjectile(const ProjectileSpec& spec, float damageRoll01 = 0.5f) noexcept {
        if (!runtime_.hasSession()) {
            return false;
        }
        FieldWeaponConfig nextCfg = runtime_.session().weaponConfig();
        if (!applyProjectileSpecToWeaponConfig(nextCfg, spec, damageRoll01)) {
            return false;
        }
        if (const OriginalWeaponSpec* origSpec = findOriginalWeaponSpecByProjectile(spec.id)) {
            applyOriginalWeaponSpecToWeaponConfig(nextCfg, *origSpec);
        }
        if (!runtime_.setWeapon(nextCfg, false)) {
            return false;
        }
        const FieldWeaponPayloadMode nextMode =
            (nextCfg.payload.mode == ShotEffectMode::Sleep)
                ? FieldWeaponPayloadMode::Sleep
                : FieldWeaponPayloadMode::Damage;
        if (nextMode != payloadMode_) {
            payloadMode_ = nextMode;
            ++stats_.payloadSwitches;
        }
        return true;
    }

    // Applies an OriginalWeaponSpec (by RTTI class name, internal name, or projectile name)
    // to the active weapon configuration and optionally resets its runtime state from the
    // original SDW* constructor defaults.
    bool applyOriginalWeaponSpec(std::string_view key, bool resetState = true) noexcept {
        if (!runtime_.hasSession()) {
            return false;
        }
        const OriginalWeaponSpec* origSpec = findOriginalWeaponSpec(key);
        if (origSpec == nullptr) {
            origSpec = findOriginalWeaponSpecByProjectile(key);
        }
        if (origSpec == nullptr) {
            return false;
        }
        FieldWeaponConfig nextCfg = runtime_.session().weaponConfig();
        applyOriginalWeaponSpecToWeaponConfig(nextCfg, *origSpec);
        FieldWeaponState nextState = resetState
                                         ? makeFieldWeaponState(nextCfg)
                                         : runtime_.session().weaponState();
        if (resetState) {
            applyOriginalWeaponSpecToWeaponState(nextState, *origSpec);
        }
        return runtime_.setWeapon(nextCfg, nextState);
    }

    bool togglePayloadMode() noexcept {
        const FieldWeaponPayloadMode nextMode =
            (payloadMode_ == FieldWeaponPayloadMode::Damage)
                ? FieldWeaponPayloadMode::Sleep
                : FieldWeaponPayloadMode::Damage;
        return setPayloadMode(nextMode);
    }

    FieldTickResult stepLive(WalkRuntime& walkRuntime,
                             const pp::input::WalkInput& walkInput,
                             const WalkActionInput& actions,
                             const pp::input::Pad& pad,
                             bool focused,
                             float dtSeconds,
                             std::ostream* eventLog = nullptr) {
        const FieldActionBridgeOutput translated = translateWalkActionInput(
            walkInput, actions, pad, focused, walkRuntime.config().device.actions);

        bool payloadSwitched = false;
        if (focused && (translated.payloadSwitchDelta % 2) != 0) {
            payloadSwitched = togglePayloadMode();
        }
        if (focused && actions.binocularsTogglePressed) {
            toggleBinoculars();
        }
        if (focused && actions.nightVisionTogglePressed) {
            toggleNightVisionItem();
        }

        FieldTickResult tick = runtime_.step(walkRuntime, translated.tickInput, dtSeconds);
        recordTickEffects(tick, dtSeconds);

        if (eventLog != nullptr && config_.logLiveEvents) {
            logLiveEventsIfAny(*eventLog, tick, payloadSwitched);
        }
        return tick;
    }

    // Convenience overload accepting any WalkWindowFrame-like struct (input, actions, pad, focused, dtSeconds).
    template <class WalkFrameT>
    FieldTickResult stepLiveFrame(WalkRuntime& walkRuntime,
                                  const WalkFrameT& frame,
                                  std::ostream* eventLog = nullptr) {
        return stepLive(
            walkRuntime,
            frame.input,
            frame.actions,
            frame.pad,
            frame.focused,
            frame.dtSeconds,
            eventLog);
    }

    FieldTickResult runDeterministicForward(WalkRuntime& walkRuntime,
                                            double durationSeconds,
                                            const FieldWeaponInput& weaponInput = {}) {
        const WalkDeterministicSchedule schedule =
            planDeterministicWalkSteps(durationSeconds, walkRuntime.config().deterministicHz);
        if (schedule.totalSteps() == 0u) {
            FieldTickInput idle{};
            idle.focused = weaponInput.focused;
            idle.weapon = weaponInput;
            FieldTickResult tick = runtime_.step(walkRuntime, idle, 0.0f);
            recordTickEffects(tick, 0.0f);
            return tick;
        }

        FieldTickInput forwardIn{};
        forwardIn.focused = true;
        forwardIn.walk.forward = 1.0f;
        forwardIn.weapon = weaponInput;
        forwardIn.weapon.focused = weaponInput.focused;

        FieldTickResult latest{};
        for (std::uint64_t i = 0u; i < schedule.fullSteps; ++i) {
            latest = runtime_.step(walkRuntime, forwardIn, schedule.fixedDtSeconds);
            recordTickEffects(latest, schedule.fixedDtSeconds);
        }
        if (schedule.remainderDtSeconds > 0.0f) {
            latest = runtime_.step(walkRuntime, forwardIn, schedule.remainderDtSeconds);
            recordTickEffects(latest, schedule.remainderDtSeconds);
        }
        return latest;
    }

    // Propagates FieldRuntime per-actor SDinosaur::vtable[37] speed multipliers:
    //   - stun-delay (0x0044D9B5..0x0044DA20, floor 0.2f at 0x005C0EF8)
    //   - foam slowdown (0x0044DA38..0x0044DA95, floor 0.25f at 0x005C1F84)
    //   - tranq slowdown (0x0044DA98..0x0044DADC, floor 0.6f at 0x005C1F7C)
    // into ActorPlaybackScene clip advance rates before advance(dt). Zero heap allocations.
    void syncActorPlaybackSpeeds(ActorPlaybackScene& playback) const noexcept {
        const auto& simActors = runtime_.actors();
        for (const VisualActor& va : visualActors_) {
            if (va.simActorIndex >= simActors.size()) {
                continue;
            }
            const FieldActorSyncState& sim = simActors[va.simActorIndex];
            const double scale = sim.freezeAnimation
                                     ? 0.0
                                     : static_cast<double>(sim.stunDelaySpeedScale) *
                                           static_cast<double>(sim.foamSpeedScale) *
                                           static_cast<double>(sim.tranqSpeedScale);
            playback.setActorPlaybackSpeedScale(va.playbackActorIndex, scale);
        }
    }

    // Synchronizes mirrored actor batches with current ActorPlaybackScene local poses and
    // FieldRuntime simulated world transforms/incapacitation states (zero per-frame heap allocs).
    void syncVisualActors(const ActorPlaybackScene& playback) {
        namespace fb = detail::field_bridge;
        const auto& animActors = playback.actors();
        const auto& simActors = runtime_.actors();
        const float yawSign = runtime_.config().yawSign;

        stats_.actorsMovedCount = 0u;
        stats_.maxActorDisplacementXZ = 0.0;

        for (VisualActor& va : visualActors_) {
            if (va.playbackActorIndex >= animActors.size()) {
                continue;
            }
            const AnimatedActorState& srcActor = animActors[va.playbackActorIndex];
            const FieldActorSyncState* simActor =
                (va.simActorIndex < simActors.size()) ? &simActors[va.simActorIndex] : nullptr;

            bool shouldFreeze = false;
            if (simActor != nullptr) {
                shouldFreeze = simActor->freezeAnimation;
                const double dx =
                    static_cast<double>(simActor->position.x) -
                    static_cast<double>(simActor->initialPosition.x);
                const double dz =
                    static_cast<double>(simActor->position.z) -
                    static_cast<double>(simActor->initialPosition.z);
                const double dispXZ = std::hypot(dx, dz);
                if (std::isfinite(dispXZ)) {
                    if (dispXZ > 1.0e-3) {
                        ++stats_.actorsMovedCount;
                    }
                    if (dispXZ > stats_.maxActorDisplacementXZ) {
                        stats_.maxActorDisplacementXZ = dispXZ;
                    }
                }
            }

            const bool poseChanged =
                !va.poseSynced || !fb::samePlaybackSample(va.lastSyncedSample, srcActor.lastSample);
            const bool copyPose = (!shouldFreeze && poseChanged) || !va.poseSynced;

            const std::size_t batchCount = fb::minVal(va.batches.size(), srcActor.batches.size());
            for (std::size_t bi = 0u; bi < batchCount; ++bi) {
                VisualActorBatch& vb = va.batches[bi];
                const AnimatedActorBatch& srcBatch = srcActor.batches[bi];
                if (copyPose) {
                    vb.visibleAtSampleFrame = srcBatch.visibleAtSampleFrame;
                    if (vb.visibleAtSampleFrame) {
                        vb.pmb.batch.vertices = srcBatch.pmb.batch.vertices;
                        vb.hasLocalBounds =
                            fb::computeLocalVertexBounds(vb.pmb.batch.vertices, vb.localBounds);
                    } else {
                        vb.hasLocalBounds = false;
                        vb.hasWorldBounds = false;
                    }
                }
                if (!vb.visibleAtSampleFrame) {
                    vb.hasWorldBounds = false;
                    continue;
                }
                if (simActor != nullptr) {
                    vb.pmb.batch.world =
                        computeFieldActorWorldMatrix(vb.initialWorld, *simActor, yawSign);
                    vb.pmb.worldOrigin = simActor->position;
                } else {
                    vb.pmb.batch.world = vb.initialWorld;
                }
                if (vb.hasLocalBounds) {
                    vb.hasWorldBounds =
                        fb::transformBoundsToWorld(vb.localBounds, vb.pmb.batch.world, vb.worldBounds);
                } else {
                    vb.hasWorldBounds = false;
                }
            }

            if (copyPose) {
                va.lastSyncedSample = srcActor.lastSample;
                va.poseSynced = true;
            }
            va.frozen = shouldFreeze;
        }
    }

    // Updates per-frame viewProjection, boundary fog parameters, conservative frustum culling,
    // and back-to-front AlphaBlend ordering across all simulated actor batches.
    void updateFrame(const Matrix& viewProjection,
                     Point cameraEye,
                     const FogParams* frameFog = nullptr) {
        validateMatrix(viewProjection, "non-finite viewProjection for field bridge actor update");
        require(std::isfinite(cameraEye.x) &&
                    std::isfinite(cameraEye.y) &&
                    std::isfinite(cameraEye.z),
                "non-finite cameraEye for field bridge actor update");
        if (frameFog != nullptr) {
            validateFog(*frameFog);
        }
        lastViewProjection_ = viewProjection;
        lastCameraEye_ = cameraEye;
        hasFrameCamera_ = true;

        visibleOpaque_.clear();
        visibleAlphaTest_.clear();
        visibleAlphaBlend_.clear();
        alphaSortScratch_.clear();

        if (visualActors_.empty()) {
            return;
        }

        const FrustumPlanes frustum = extractD3DFrustumPlanes(viewProjection);

        auto alphaOrderBefore = [](const AlphaSortEntry& a, const AlphaSortEntry& b) noexcept -> bool {
            const bool aFin = std::isfinite(a.distSq);
            const bool bFin = std::isfinite(b.distSq);
            if (aFin != bFin) {
                return aFin;
            }
            return aFin && (a.distSq > b.distSq);
        };
        bool alphaAlreadySorted = true;

        for (std::size_t ai = 0u; ai < visualActors_.size(); ++ai) {
            VisualActor& va = visualActors_[ai];
            for (std::size_t bi = 0u; bi < va.batches.size(); ++bi) {
                VisualActorBatch& vb = va.batches[bi];
                if (!vb.visibleAtSampleFrame) {
                    continue;
                }
                if (vb.hasWorldBounds &&
                    classifyBoundsAgainstFrustum(frustum, vb.worldBounds) ==
                        FrustumRelation::Outside) {
                    continue;
                }
                vb.pmb.batch.viewProjection = viewProjection;
                vb.pmb.batch.fog =
                    (frameFog != nullptr && vb.acceptsFrameFog) ? *frameFog : vb.initialFog;

                const BatchRef ref{static_cast<std::uint32_t>(ai), static_cast<std::uint32_t>(bi)};
                if (vb.pmb.pass == ModelRenderPass::Opaque) {
                    visibleOpaque_.push_back(ref);
                } else if (vb.pmb.pass == ModelRenderPass::AlphaTest) {
                    visibleAlphaTest_.push_back(ref);
                } else {
                    const double dx =
                        static_cast<double>(vb.pmb.worldOrigin.x) - static_cast<double>(cameraEye.x);
                    const double dy =
                        static_cast<double>(vb.pmb.worldOrigin.y) - static_cast<double>(cameraEye.y);
                    const double dz =
                        static_cast<double>(vb.pmb.worldOrigin.z) - static_cast<double>(cameraEye.z);
                    const double distSq = dx * dx + dy * dy + dz * dz;
                    const AlphaSortEntry nextEntry{distSq, ref};
                    if (!alphaSortScratch_.empty() &&
                        alphaOrderBefore(nextEntry, alphaSortScratch_.back())) {
                        alphaAlreadySorted = false;
                    }
                    alphaSortScratch_.push_back(nextEntry);
                }
            }
        }

        if (!alphaAlreadySorted && alphaSortScratch_.size() > 1u) {
            std::stable_sort(
                alphaSortScratch_.begin(), alphaSortScratch_.end(), alphaOrderBefore);
        }
        for (const AlphaSortEntry& entry : alphaSortScratch_) {
            visibleAlphaBlend_.push_back(entry.ref);
        }
    }

    template <class Fn>
    void forEachVisibleActorBatchWhile(ModelPassFilter filter, Fn&& fn) const {
        if (!detail::field_bridge::isValidPassFilter(filter)) {
            return;
        }
        if (detail::field_bridge::matchesPassFilter(ModelRenderPass::Opaque, filter)) {
            for (const BatchRef& ref : visibleOpaque_) {
                if (!fn(visualActors_[ref.actorIndex].batches[ref.batchIndex].pmb)) {
                    return;
                }
            }
        }
        if (detail::field_bridge::matchesPassFilter(ModelRenderPass::AlphaTest, filter)) {
            for (const BatchRef& ref : visibleAlphaTest_) {
                if (!fn(visualActors_[ref.actorIndex].batches[ref.batchIndex].pmb)) {
                    return;
                }
            }
        }
        if (detail::field_bridge::matchesPassFilter(ModelRenderPass::AlphaBlend, filter)) {
            for (const BatchRef& ref : visibleAlphaBlend_) {
                if (!fn(visualActors_[ref.actorIndex].batches[ref.batchIndex].pmb)) {
                    return;
                }
            }
        }
    }

    template <class Fn>
    void forEachActiveActorBatch(Fn&& fn) const {
        for (const VisualActor& va : visualActors_) {
            for (const VisualActorBatch& vb : va.batches) {
                if (vb.visibleAtSampleFrame) {
                    fn(vb.pmb);
                }
            }
        }
    }

    float effectiveZoom() const noexcept { return runtime_.effectiveZoom(); }

    double zoomedVerticalFovDegrees(double baseVerticalFovDeg) const noexcept {
        return runtime_.zoomedVerticalFovDegrees(baseVerticalFovDeg);
    }

    FieldWeaponPayloadMode payloadMode() const noexcept { return payloadMode_; }
    bool hasOpaqueOrAlphaTest() const noexcept { return hasOpaqueOrAlphaTest_; }
    bool hasAlphaBlend() const noexcept { return hasAlphaBlend_; }
    std::size_t visualActorCount() const noexcept { return visualActors_.size(); }
    const FieldRuntime& runtime() const noexcept { return runtime_; }
    const FieldBridgeConfig& config() const noexcept { return config_; }
    const AudioCueRouter& audioRouter() const noexcept { return audioRouter_; }
    const AudioRouterStats& audioStats() const noexcept { return audioRouter_.stats(); }
    const SoundIndex* soundIndex() const noexcept { return soundIndex_; }
    const std::vector<FieldRailTrailInstance>& activeRailTrails() const noexcept {
        return runtime_.session().activeRailTrails();
    }
    void setSoundIndex(const SoundIndex* index) noexcept { soundIndex_ = index; }
    void setAudioPlaybackBackend(IAudioPlaybackBackend* backend) noexcept {
        audioRouter_.setPlaybackBackend(backend);
    }
    void setAudioDistanceCullEnabled(bool enabled) noexcept {
        config_.enableAudioDistanceCull = enabled;
        audioRouter_.setDistanceCullEnabled(enabled);
    }
    bool audioDistanceCullEnabled() const noexcept {
        return audioRouter_.distanceCullEnabled();
    }
    void setFootstepAudioCuesEnabled(bool enabled) noexcept {
        config_.enableFootstepAudioCues = enabled;
        config_.runtime.session.player.emitFootstepAudioCues = enabled;
        config_.runtime.session.emitWildlifeFootstepAudioCues = enabled;
        config_.runtime.speciesTuning.emitFootstepAudioCues = enabled;
        runtime_.setEmitFootstepAudioCues(enabled);
        runtime_.setEmitWildlifeFootstepAudioCues(enabled);
    }
    bool footstepAudioCuesEnabled() const noexcept {
        return runtime_.session().config().player.emitFootstepAudioCues;
    }
    void setWildlifeFootstepAudioCuesEnabled(bool enabled) noexcept {
        config_.runtime.session.emitWildlifeFootstepAudioCues = enabled;
        config_.runtime.speciesTuning.emitFootstepAudioCues = enabled;
        runtime_.setEmitWildlifeFootstepAudioCues(enabled);
    }
    bool wildlifeFootstepAudioCuesEnabled() const noexcept {
        return runtime_.session().emitWildlifeFootstepAudioCues();
    }
    void setNightVisionOverlayEnabled(bool enabled) noexcept {
        config_.enableNightVisionOverlay = enabled;
    }
    bool nightVisionOverlayEnabled() const noexcept {
        return config_.enableNightVisionOverlay;
    }
    void setHasNightVisionBinocs(bool owned) noexcept {
        config_.runtime.session.hasNightVisionBinocs = owned;
        runtime_.setHasNightVisionBinocs(owned);
    }
    bool hasNightVisionBinocs() const noexcept {
        return runtime_.session().hasNightVisionBinocs();
    }
    void setBinocularsActive(bool active) noexcept {
        runtime_.setBinocularsActive(active);
    }
    bool toggleBinoculars() noexcept {
        return runtime_.toggleBinoculars();
    }
    // SDENightVision ctor (0x00442860..0x0044291C, vt=0x005C1C24),
    // vtable[13] (0x0044291D..0x004429DD), and vtable[18] (0x004429DE..0x00442A57).
    NightVisionItemState nightVisionItemState() const noexcept {
        return runtime_.nightVisionItemState();
    }
    NightVisionToggleResult toggleNightVisionItem(
        std::int32_t activatedEffectHandle = kInvalidNightVisionEffectHandle) noexcept {
        return runtime_.toggleNightVisionItem(activatedEffectHandle);
    }
    bool deactivateNightVisionItem() noexcept {
        return runtime_.deactivateNightVisionItem();
    }
    bool isNightVisionActive() const noexcept {
        return runtime_.session().isNightVisionActive();
    }
    // Mirrors SD3D6Parser::vtable[135] (0x005131F0) / vtable[136] (0x005132A0):
    // propagates session night-vision state onto a D3D11 submitter so scene and water
    // batches receive the exact (0, 1, 0) RGB tint instead of the translucent overlay.
    template <class SubmitterT>
    void syncNightVisionState(SubmitterT& submitter) const noexcept {
        submitter.setNightVisionActive(runtime_.session().isNightVisionActive());
    }
    template <class SubmitterT>
    void clearNightVisionState(SubmitterT& submitter) const noexcept {
        submitter.setNightVisionActive(false);
    }
    // Full SDENightVision::vtable[13] (0x0044291D..0x004429DD) handshake against
    // SD3D6Parser::vtable[135] (+0x21c) / vtable[136] (+0x220):
    // allocates a handle when inactive, or releases the stored handle when active.
    std::int32_t syncedNightVisionHandle() const noexcept {
        return syncedNightVisionHandle_;
    }
    template <class SubmitterT>
    NightVisionToggleResult dispatchNightVisionToggle(SubmitterT& submitter) {
        if (!runtime_.nightVisionItemState().active) {
            const std::int32_t handle = submitter.activateNightVisionEffect();
            syncedNightVisionHandle_ = handle;
            return runtime_.toggleNightVisionItem(handle);
        }
        const NightVisionToggleResult result = runtime_.toggleNightVisionItem();
        submitter.deactivateNightVisionEffect(result.effectHandle);
        if (syncedNightVisionHandle_ == result.effectHandle) {
            syncedNightVisionHandle_ = kInvalidNightVisionEffectHandle;
        }
        return result;
    }
    // Full SDENightVision::vtable[18] (0x004429DE..0x00442A57) handshake:
    // invokes SD3D6Parser::vtable[136] (+0x220) with the stored handle ONLY when active,
    // clearing [this+0x194] while leaving [this+0x198] unchanged.
    template <class SubmitterT>
    bool dispatchNightVisionDeactivate(SubmitterT& submitter) noexcept {
        const std::int32_t storedHandle = runtime_.nightVisionItemState().effectHandle;
        if (runtime_.deactivateNightVisionItem()) {
            submitter.deactivateNightVisionEffect(storedHandle);
            if (syncedNightVisionHandle_ == storedHandle) {
                syncedNightVisionHandle_ = kInvalidNightVisionEffectHandle;
            }
            return true;
        }
        return false;
    }
    // Per-frame reconciliation between FieldBridge::stepLive toggles (no submitter)
    // and SD3D6Parser::vtable[135]/[136] dynamic handles, while keeping SPlayer::vtable[22]
    // binoculars night-vision mode on setNightVisionActive(bool).
    template <class SubmitterT>
    void syncNightVisionFrame(SubmitterT& submitter) {
        const NightVisionItemState item = runtime_.nightVisionItemState();
        if (item.active) {
            if (syncedNightVisionHandle_ == kInvalidNightVisionEffectHandle) {
                if (item.effectHandle != kInvalidNightVisionEffectHandle) {
                    syncedNightVisionHandle_ = item.effectHandle;
                } else {
                    const std::int32_t handle = submitter.activateNightVisionEffect();
                    syncedNightVisionHandle_ = handle;
                    runtime_.setNightVisionItemEffectHandle(handle);
                }
            }
        } else if (syncedNightVisionHandle_ != kInvalidNightVisionEffectHandle) {
            submitter.deactivateNightVisionEffect(syncedNightVisionHandle_);
            syncedNightVisionHandle_ = kInvalidNightVisionEffectHandle;
        }
        submitter.setNightVisionActive(runtime_.isBinocNightVisionActive());
    }
    template <class SubmitterT>
    void clearNightVisionFrame(SubmitterT& submitter) noexcept {
        if (syncedNightVisionHandle_ != kInvalidNightVisionEffectHandle) {
            submitter.deactivateNightVisionEffect(syncedNightVisionHandle_);
            syncedNightVisionHandle_ = kInvalidNightVisionEffectHandle;
        }
        submitter.setNightVisionActive(false);
    }
    WavDurationScanResult loadAudioDirectory(const std::filesystem::path& audioDir,
                                             const Catalog* catalog = nullptr) {
        WavDurationScanResult scan = scanWavDurationsFromDirectory(audioDir, audioRouter_);
        if (!scan.wavBasenames.empty()) {
            if (catalog != nullptr) {
                ownedSoundIndex_.emplace(scan.wavBasenames, *catalog);
            } else {
                ownedSoundIndex_.emplace(scan.wavBasenames);
            }
            soundIndex_ = &(*ownedSoundIndex_);
        }
        stats_.audioWavFilesRegistered = audioRouter_.registeredWavDurationCount();
        return scan;
    }
    bool registerAudioWavDuration(std::string_view nameOrStem, float durationSeconds) {
        const bool ok = audioRouter_.setWavStemDuration(nameOrStem, durationSeconds);
        stats_.audioWavFilesRegistered = audioRouter_.registeredWavDurationCount();
        return ok;
    }
    bool registerAudioWave(std::string_view nameOrStem, const Wave& wave) {
        const bool ok = audioRouter_.registerWaveDuration(nameOrStem, wave);
        stats_.audioWavFilesRegistered = audioRouter_.registeredWavDurationCount();
        return ok;
    }
    void clearAudioWavDurations() noexcept {
        audioRouter_.clearWavDurations();
        stats_.audioWavFilesRegistered = 0u;
    }
    bool isPlayerHurtAndPlaying() const noexcept {
        return audioRouter_.isPlayerHurtAndPlaying(runtime_.session().player().hurtState);
    }

    const FieldBridgeStats& stats() const noexcept { return stats_; }

    void recordOffscreenReticleReadbackPixels(std::uint64_t changedPixels) noexcept {
        stats_.offscreenReticleChangedPixels = changedPixels;
    }

    void logStart(std::ostream& os) const {
        if (!runtime_.hasSession()) {
            return;
        }
        logFieldStart(os, runtime_);
        const detail::field_bridge::StreamStateGuard guard(os);
        const FieldWeaponConfig& wc = runtime_.session().weaponConfig();
        const FieldWeaponState& ws = runtime_.session().weaponState();
        os << std::fixed << std::setprecision(4)
           << "field_bridge_init"
           << " visual_actors=" << visualActors_.size()
           << " payload=" << fieldWeaponPayloadModeLabel(payloadMode_)
           << " ammo=" << ws.ammoInMagazine << "/" << wc.magazineCapacity
           << " reserve=" << ws.reserveAmmo
           << " zoom_range=[" << wc.aimZoomMin << ".." << wc.aimZoomMax << "]"
           << " reticle_enabled=" << (config_.enableReticle ? 1 : 0)
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
           << " reticle_ready=" << (isReticleReady() ? 1 : 0)
#else
           << " reticle_ready=0"
#endif
           << "\n";
    }

    void logSummary(std::ostream& os, const char* modeLabel) const {
        if (!runtime_.hasSession()) {
            return;
        }
        const char* label = (modeLabel && modeLabel[0] != '\0') ? modeLabel : "field";
        logFieldStats(os, runtime_, label);
        const detail::field_bridge::StreamStateGuard guard(os);
        const HuntSummary sum = runtime_.summary();
        const FieldWeaponConfig& wc = runtime_.session().weaponConfig();
        const FieldWeaponState& ws = runtime_.session().weaponState();
        const FieldPlayerState& ps = runtime_.session().player();
        os << std::fixed << std::setprecision(4)
           << "field_summary"
           << " mode=" << label
           << " mission_id=\"" << sum.missionId << "\""
           << " status=" << fieldMissionStatusLabel(sum.status)
           << " failure=" << fieldMissionFailureLabel(sum.failureReason)
           << " payload=" << fieldWeaponPayloadModeLabel(payloadMode_)
           << " payload_switches=" << stats_.payloadSwitches
           << " aim_zoom=" << runtime_.effectiveZoom()
           << " max_aim_zoom=" << stats_.maxAimZoom
           << " ammo=" << ws.ammoInMagazine << "/" << wc.magazineCapacity
           << " reserve=" << ws.reserveAmmo
           << " player_hp=" << ps.health << "/" << ps.maxHealth
           << " player_downed=" << (ps.downed ? 1 : 0)
           << " optics_vision_mode=" << ps.opticsVisionMode
           << " night_vision=" << (runtime_.session().isNightVisionActive() ? 1 : 0)
           << " night_vision_draws=" << stats_.nightVisionOverlayDrawCalls
           << " actors_moved=" << stats_.actorsMovedCount << "/" << visualActors_.size()
           << " max_actor_disp_xz=" << stats_.maxActorDisplacementXZ
           << " objectives_req=" << sum.completedRequiredObjectives << "/" << sum.requiredObjectives
           << " objectives_opt=" << sum.completedOptionalObjectives << "/" << sum.optionalObjectives
           << " unique_targets=" << sum.uniqueTargetsTaken
           << " reward=" << sum.earnedReward << "/" << sum.maxPossibleReward
           << " total_weight=" << sum.totalWeightTaken
           << " win_weight=" << sum.winWeightLbs
           << " met_win_weight=" << (sum.metWinWeight ? 1 : 0)
           << " win_time=" << sum.winTimeSeconds
           << " met_win_time=" << (sum.metWinTime ? 1 : 0)
           << " episode=" << sum.episodeNumber
           << " mission_index=" << sum.missionIndex
           << " special_kind=" << sum.specialKind
           << " mission_pay=" << sum.missionPay
           << " per_take_pay=" << (sum.perTakePayFlag ? 1 : 0)
           << " pay_display=\"" << sum.payDisplay << "\""
           << " rescue_cost=" << sum.rescueCostCredits
           << " stars_eligible=" << (sum.starsEligible ? 1 : 0)
           << " reticle_draws=" << stats_.reticleDrawCalls
           << " reticle_offscreen_changed_px=" << stats_.offscreenReticleChangedPixels
           << " hurt_flash_triggers=" << stats_.hurtFlashTriggers
           << " hurt_flash_draws=" << stats_.hurtFlashDrawCalls
           << " oob_events=" << stats_.outOfBoundsMessageEvents
           << " oob_banner_draws=" << stats_.outOfBoundsBannerDrawCalls
           << " hud_status_draws=" << stats_.hudStatusDrawCalls
           << " rail_trail_draws=" << stats_.railTrailDrawCalls
           << " rail_trail_segments=" << stats_.railTrailSegmentsSubmitted
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
           << " rail_trail_srvs=" << loadedRailTrailFrameCount()
#else
           << " rail_trail_srvs=0"
#endif
           << " blood_drop_draws=" << stats_.bloodDropDecalDrawCalls
           << " blood_drop_decals=" << stats_.bloodDropDecalsSubmitted
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
           << " blood_drop_srv=" << (hasBloodDropDecalSrv() ? 1 : 0)
#else
           << " blood_drop_srv=0"
#endif
           << " footprint_draws=" << stats_.footprintDecalDrawCalls
           << " footprint_decals=" << stats_.footprintDecalsSubmitted
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
           << " footprint_srv=" << (hasFootprintDecalSrv() ? 1 : 0)
           << " footprint_species_srvs=" << loadedFootprintDecalSrvCount()
           << " footprint_hunter_srv=" << (hasHunterFootprintDecalSrv() ? 1 : 0)
#else
           << " footprint_srv=0 footprint_species_srvs=0 footprint_hunter_srv=0"
#endif
           << " audio_cues=" << stats_.audioCuesDispatched
           << " audio_cull_enabled=" << (audioDistanceCullEnabled() ? 1 : 0)
           << " audio_footsteps_enabled=" << (footstepAudioCuesEnabled() ? 1 : 0)
           << " audio_footstep_cues=" << stats_.audioPlayerFootstepCues
           << " audio_dino_footstep_cues=" << stats_.audioDinosaurFootstepCues
           << " audio_culled_by_distance=" << stats_.audioCuesCulledByDistance
           << " audio_active_voices=" << stats_.audioActiveVoices
           << " audio_active_loops=" << stats_.audioActiveLoops
           << " audio_wav_duration_hits=" << stats_.audioWavDurationHits
           << " audio_wav_registered=" << stats_.audioWavFilesRegistered
           << " audio_hurt_voice=" << (stats_.playerHurtVoiceActive ? 1 : 0)
           << " last_collision=" << playerCollisionKindLabel(stats_.lastCollisionKind)
           << " wall_elapsed_seconds=" << stats_.wallElapsedSeconds
           << " sim_elapsed_seconds=" << stats_.simulatedElapsedSeconds
           << "\n";
    }

private:
    struct VisualActorBatch {
        Matrix initialWorld = identityMatrix();
        FogParams initialFog{};
        bool acceptsFrameFog = false;
        bool visibleAtSampleFrame = true;
        PlacedModelBatch pmb{};
        Bounds localBounds{};
        bool hasLocalBounds = false;
        Bounds worldBounds{};
        bool hasWorldBounds = false;
    };

    struct VisualActor {
        std::size_t playbackActorIndex = kInvalidFieldIndex;
        std::size_t simActorIndex = kInvalidFieldIndex;
        std::size_t placementIndex = kInvalidFieldIndex;
        std::size_t huntSpawnIndex = kInvalidFieldIndex;
        ActorId actorId = kInvalidActorId;
        PlaybackSample lastSyncedSample{};
        bool poseSynced = false;
        bool frozen = false;
        std::vector<VisualActorBatch> batches;
    };

    struct BatchRef {
        std::uint32_t actorIndex = 0u;
        std::uint32_t batchIndex = 0u;
    };

    struct AlphaSortEntry {
        double distSq = 0.0;
        BatchRef ref{};
    };

    void recordTickEffects(const FieldTickResult& tick, float wallDtSeconds) noexcept {
        if (std::isfinite(wallDtSeconds) && wallDtSeconds > 0.0f) {
            stats_.wallElapsedSeconds += static_cast<double>(wallDtSeconds);
        }
        const float simDtSeconds =
            (!tick.sim.simulationFrozen &&
             std::isfinite(tick.sim.clampedDtSeconds) &&
             tick.sim.clampedDtSeconds > 0.0f)
                ? tick.sim.clampedDtSeconds
                : 0.0f;
        if (simDtSeconds > 0.0f) {
            stats_.simulatedElapsedSeconds += static_cast<double>(simDtSeconds);
        }
        lastAimBlend_ = std::isfinite(tick.sim.aimBlend)
                            ? detail::field_bridge::clampVal(tick.sim.aimBlend, 0.0f, 1.0f)
                            : 0.0f;
        if (std::isfinite(tick.sim.effectiveZoom) && tick.sim.effectiveZoom > stats_.maxAimZoom) {
            stats_.maxAimZoom = tick.sim.effectiveZoom;
        }
        stats_.lastCollisionKind = tick.walk.collisionKind;
        stats_.outOfBoundsMessageActive = tick.walk.outOfBoundsMessage;
        stats_.outOfBoundsMessageDurationMs = tick.walk.outOfBoundsMessageDurationMs;
        stats_.outOfBoundsMessageKey = tick.walk.outOfBoundsMessageKey;
        if (tick.walk.outOfBoundsMessage) {
            ++stats_.outOfBoundsMessageEvents;
        }
        if (tick.sim.hurtFlash.active) {
            ++stats_.hurtFlashTriggers;
        }
        audioRouter_.setListenerState(
            AudioListenerState::fromYaw(tick.walk.cameraPose.eye, tick.walk.flyPose.yaw));
        audioRouter_.advance(wallDtSeconds);
        for (const FieldAudioCueEvent& cue : tick.sim.audioCues) {
            audioRouter_.submitCue(cue, soundIndex_);
        }
        const AudioRouterStats& aStats = audioRouter_.stats();
        stats_.audioCuesDispatched = aStats.cuesReceived;
        stats_.audioLoopsStarted = aStats.loopsStarted;
        stats_.audioLoopsStopped = aStats.loopsStopped;
        stats_.audioPlayerHurtCues = aStats.playerHurtCues;
        stats_.audioPlayerDeathCues = aStats.playerDeathCues;
        stats_.audioPlayerFootstepCues = aStats.playerFootstepCues;
        stats_.audioDinosaurFootstepCues = aStats.dinosaurFootstepCues;
        stats_.audioCuesCulledByDistance = aStats.cuesCulledByDistance;
        stats_.audioDinosaurCallCues = aStats.dinosaurCallCues;
        stats_.audioWeaponLoopCues = aStats.weaponLoopCues;
        stats_.audioWavDurationHits = aStats.wavDurationHits;
        stats_.audioActiveVoices = aStats.activeVoiceCount;
        stats_.audioActiveLoops = aStats.activeLoopCount;
        stats_.playerHurtVoiceActive = aStats.playerHurtVoiceActive;
        // SPlayer::vtable[36] (0x004B68D0): feed live router voice state back into FieldSession
        // so SPlayer::vtable[37] hurt flash/pain cues gate on voice->isPlaying() (0x518750).
        runtime_.setPlayerHurtVoicePlaying(aStats.playerHurtVoiceActive, true);
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
        hitTimer_.advance(wallDtSeconds);
        if (tick.sim.shotHitAnimal) {
            hitTimer_.trigger(
                tick.sim.wildlifeShotImpact.incapacitated,
                config_.hitFeedbackDurationSeconds);
        }
        hurtFlashTimer_.advance(wallDtSeconds);
        if (tick.sim.hurtFlash.active) {
            hurtFlashTimer_.trigger(
                tick.sim.hurtFlash.durationOrScale,
                tick.sim.hurtFlash.r,
                tick.sim.hurtFlash.g,
                tick.sim.hurtFlash.b,
                tick.sim.hurtFlash.alpha);
        }
        outOfBoundsBannerTimer_.advance(wallDtSeconds);
        if (tick.walk.outOfBoundsMessage) {
            const float durationSeconds =
                static_cast<float>(tick.walk.outOfBoundsMessageDurationMs) / 1000.0f;
            outOfBoundsBannerTimer_.trigger(durationSeconds, tick.walk.outOfBoundsMessageKey);
        }
        stats_.outOfBoundsMessageActive = outOfBoundsBannerTimer_.active();
        if (outOfBoundsBannerTimer_.active()) {
            stats_.outOfBoundsMessageKey = outOfBoundsBannerTimer_.messageKey();
        }
#endif
    }

    void logLiveEventsIfAny(std::ostream& os,
                            const FieldTickResult& tick,
                            bool payloadSwitched) const {
        const detail::field_bridge::StreamStateGuard guard(os);
        os << std::fixed << std::setprecision(4);

        if (payloadSwitched) {
            os << "field_event type=payload_switch"
               << " payload=" << fieldWeaponPayloadModeLabel(payloadMode_)
               << " ammo=" << tick.ammoInMagazine << "/" << tick.magazineCapacity
               << " reserve=" << tick.reserveAmmo << "\n";
        }
        if (tick.sim.weapon.fired) {
            const char* hitKind = "miss";
            if (tick.sim.shotHitAnimal) {
                hitKind = "actor";
            } else if (tick.sim.weapon.shotResolved &&
                       tick.sim.weapon.shot.trace.hitKind == ShotHitKind::World) {
                hitKind = "world";
            }
            os << "field_event type=shot"
               << " payload=" << fieldWeaponPayloadModeLabel(payloadMode_)
               << " hit=" << hitKind;
            if (tick.sim.shotHitAnimal) {
                os << " actor_id=" << tick.sim.hitAnimalId;
                if (const FieldActorSyncState* a = runtime_.findActorById(tick.sim.hitAnimalId)) {
                    os << " actor=\"" << a->actorName << "\""
                       << " species=" << a->speciesName
                       << " vital=" << fieldVitalStatusLabel(a->vitalStatus)
                       << " hp=" << a->health << "/" << a->maxHealth
                       << " sleep=" << a->sleepMeter << "/" << a->sleepThreshold;
                }
                os << " incapacitated=" << (tick.sim.wildlifeShotImpact.incapacitated ? 1 : 0);
            }
            os << " zoom=" << tick.sim.effectiveZoom
               << " ammo=" << tick.ammoInMagazine << "/" << tick.magazineCapacity
               << " reserve=" << tick.reserveAmmo << "\n";
        } else if (tick.sim.weapon.dryFired) {
            os << "field_event type=dry_fire"
               << " ammo=" << tick.ammoInMagazine << "/" << tick.magazineCapacity
               << " reserve=" << tick.reserveAmmo << "\n";
        }
        if (tick.sim.weapon.reloadCompleted) {
            os << "field_event type=reload_complete"
               << " loaded=" << tick.sim.weapon.ammoLoaded
               << " ammo=" << tick.ammoInMagazine << "/" << tick.magazineCapacity
               << " reserve=" << tick.reserveAmmo << "\n";
        }
        if (tick.sim.missionStatusChanged) {
            os << "field_event type=mission_status"
               << " status=" << fieldMissionStatusLabel(tick.mission.status)
               << " failure=" << fieldMissionFailureLabel(tick.mission.failureReason)
               << " required=" << tick.mission.completedRequiredObjectives
               << "/" << tick.mission.requiredObjectives
               << " reward=" << tick.mission.earnedReward
               << "/" << tick.mission.maxPossibleReward << "\n";
        }
        if (tick.sim.hurtFlash.active) {
            os << "field_event type=hurt_flash"
               << " duration_or_scale=" << tick.sim.hurtFlash.durationOrScale
               << " r=" << tick.sim.hurtFlash.r
               << " g=" << tick.sim.hurtFlash.g
               << " b=" << tick.sim.hurtFlash.b
               << " alpha=" << tick.sim.hurtFlash.alpha << "\n";
        }
        if (tick.walk.outOfBoundsMessage) {
            os << "field_event type=out_of_bounds_message"
               << " key=" << (tick.walk.outOfBoundsMessageKey ? tick.walk.outOfBoundsMessageKey : "")
               << " duration_ms=" << tick.walk.outOfBoundsMessageDurationMs
               << " collision=" << playerCollisionKindLabel(tick.walk.collisionKind) << "\n";
        }
        for (const FieldAudioCueEvent& cue : tick.sim.audioCues) {
            os << "field_event type=audio_cue"
               << " actor=" << cue.actorId
               << " group=" << (cue.soundGroup ? cue.soundGroup : "")
               << " name=" << (cue.soundName ? cue.soundName : "")
               << " slot=" << cue.soundSlot
               << " pitch=" << cue.pitchScale
               << " loop=" << (cue.looping ? 1 : 0)
               << " stop_loop=" << (cue.stopLoop ? 1 : 0) << "\n";
        }
    }

    FieldBridgeConfig config_{};
    FieldRuntime runtime_{};
    FieldWeaponPayloadMode payloadMode_ = FieldWeaponPayloadMode::Damage;
    FieldBridgeStats stats_{};
    AudioCueRouter audioRouter_{};
    std::optional<SoundIndex> ownedSoundIndex_{};
    const SoundIndex* soundIndex_ = nullptr;
    float lastAimBlend_ = 0.0f;
    bool prevPadZoomIn_ = false;
    bool prevPadZoomOut_ = false;
    bool hasOpaqueOrAlphaTest_ = false;
    bool hasAlphaBlend_ = false;
    bool hasFrameCamera_ = false;
    Matrix lastViewProjection_ = identityMatrix();
    Point lastCameraEye_{};
    std::vector<VisualActor> visualActors_;
    std::vector<BatchRef> visibleOpaque_;
    std::vector<BatchRef> visibleAlphaTest_;
    std::vector<BatchRef> visibleAlphaBlend_;
    std::vector<AlphaSortEntry> alphaSortScratch_;
    std::int32_t syncedNightVisionHandle_ = kInvalidNightVisionEffectHandle;
#if defined(PP_FIELD_BRIDGE_HAS_D3D11)
    std::unique_ptr<d3d11::FieldReticleOverlay> reticle_;
    std::vector<d3d11::FieldRailTrailSegment> railTrailScratch_;
    d3d11::ComRef<ID3D11ShaderResourceView> bloodDropDecalSrv_;
    DrawBatch bloodDropBatchScratch_{};
    d3d11::ComRef<ID3D11ShaderResourceView> footprintDecalSrv_;
    d3d11::ComRef<ID3D11ShaderResourceView> hunterFootprintDecalSrv_;
    std::array<d3d11::ComRef<ID3D11ShaderResourceView>, kMaxDinosaurSpeciesSlot>
        footprintDecalSpeciesSrvs_{};
    DrawBatch footprintBatchScratch_{};
    d3d11::FieldReticleHitTimer hitTimer_{};
    d3d11::FieldScreenFlashTimer hurtFlashTimer_{};
    d3d11::FieldOutOfBoundsBannerTimer outOfBoundsBannerTimer_{};
#endif
};

} // namespace pp
