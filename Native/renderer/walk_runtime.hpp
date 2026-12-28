#pragma once

// <winuser.h> (via <windows.h>) defines DrawState as DrawStateA/DrawStateW,
// which collides with pp::DrawState in core/scene.hpp.
#ifdef DrawState
#undef DrawState
#endif

#include "core/boundary_fog.hpp"
#include "core/camera.hpp"
#include "core/ground_walk.hpp"
#include "core/zone.hpp"
#include "core/zone_walk.hpp"
#include "input/walk_controller.hpp"
#include "input/walk_input.hpp"
#include "renderer/walk_device.hpp"

#ifdef DrawState
#undef DrawState
#endif

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <ios>
#include <limits>
#include <optional>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace pp {

// Reusable C++17 runtime bridge pairing ZoneWalkSession (core/zone_walk.hpp),
// WalkController (input/walk_controller.hpp), WalkDevice options (renderer/walk_device.hpp),
// boundary fog evaluation (core/boundary_fog.hpp), deterministic 60Hz forward simulation,
// live frame stepping, and structured eye/movement telemetry.

// PLACEHOLDER: pending PrimalPrey.exe parity (standalone deterministic simulation cadence; engine tick rate unverified)
inline constexpr double kWalkDeterministicHz = 60.0;
inline constexpr float kWalkDeterministicDtSeconds =
    static_cast<float>(1.0 / kWalkDeterministicHz);
inline constexpr double kWalkMaxDeterministicSeconds = 3600.0;
inline constexpr double kWalkTickSnapEpsilon = 1.0e-6;

inline const char* walkBoundarySourceLabel(ZoneWalkBoundarySource source) noexcept {
    switch (source) {
        case ZoneWalkBoundarySource::None: return "none";
        case ZoneWalkBoundarySource::MeshWallLoop: return "mesh_wall_loop";
        case ZoneWalkBoundarySource::TerrainOutline: return "terrain_outline";
        case ZoneWalkBoundarySource::Explicit: return "explicit";
    }
    return "none";
}

inline const char* walkRejectReasonLabel(GroundRejectReason reason) noexcept {
    switch (reason) {
        case GroundRejectReason::None: return "none";
        case GroundRejectReason::OutOfBounds: return "out_of_bounds";
        case GroundRejectReason::InvalidTerrain: return "invalid_terrain";
        case GroundRejectReason::Water: return "water";
        case GroundRejectReason::SteepSlope: return "steep_slope";
    }
    return "none";
}

inline const char* walkStanceLabel(GroundStance stance) noexcept {
    switch (stance) {
        case GroundStance::Standing: return "standing";
        case GroundStance::Crouching: return "crouching";
        case GroundStance::Sprinting: return "sprinting";
    }
    return "standing";
}

inline const char* walkBoundaryRegionLabel(BoundaryRegion region) noexcept {
    switch (region) {
        case BoundaryRegion::Exterior: return "exterior";
        case BoundaryRegion::Boundary: return "boundary";
        case BoundaryRegion::Interior: return "interior";
    }
    return "exterior";
}

struct WalkRuntimeConfig {
    ZoneWalkOptions session{};
    WalkDeviceOptions device{};
    double deterministicHz = kWalkDeterministicHz;
    std::optional<double> initialPitchRadians;
};

struct WalkDeterministicSchedule {
    double requestedSeconds = 0.0;
    double fixedHz = kWalkDeterministicHz;
    float fixedDtSeconds = kWalkDeterministicDtSeconds;
    std::uint64_t fullSteps = 0u;
    float remainderDtSeconds = 0.0f;

    std::uint64_t totalSteps() const noexcept {
        return fullSteps + (remainderDtSeconds > 0.0f ? 1u : 0u);
    }
};

struct WalkRuntimeStats {
    bool deterministic = false;
    double requestedSeconds = 0.0;
    double fixedHz = kWalkDeterministicHz;
    double elapsedSeconds = 0.0;

    std::uint64_t stepsExecuted = 0u;
    std::uint64_t stepsMoved = 0u;
    std::uint64_t stepsBlocked = 0u;
    std::uint64_t stepsSlid = 0u;
    std::uint64_t substepsExecuted = 0u;
    std::uint64_t substepsAccepted = 0u;

    std::uint64_t rejectBoundaryCount = 0u;
    std::uint64_t rejectTerrainCount = 0u;
    std::uint64_t rejectWaterCount = 0u;
    std::uint64_t rejectSlopeCount = 0u;
    GroundRejectReason lastRejectReason = GroundRejectReason::None;

    Point startEye{};
    Point startFoot{};
    float startEyeOffset = 0.0f;
    float startYawRadians = 0.0f;
    float startPitchRadians = 0.0f;

    Point currentEye{};
    Point currentFoot{};
    float currentEyeOffset = 0.0f;
    float currentYawRadians = 0.0f;
    float currentPitchRadians = 0.0f;

    float minEyeY = 0.0f;
    float maxEyeY = 0.0f;
    float minGroundY = 0.0f;
    float maxGroundY = 0.0f;

    double totalHorizontalDistance = 0.0;
    double maxGroundSlopeRadians = 0.0;
    float currentGroundSlopeRadians = 0.0f;
    std::uint32_t currentTerrainFace = kInvalidZoneFace;
    bool currentHasWater = false;
    float currentWaterDepth = 0.0f;
    BoundaryRegion currentBoundaryRegion = BoundaryRegion::Interior;
    float currentSignedBoundaryDistance = 0.0f;
    GroundStance currentStance = GroundStance::Standing;
    bool currentGrounded = false;

    double deltaX() const noexcept {
        return static_cast<double>(currentFoot.x) - static_cast<double>(startFoot.x);
    }

    double deltaZ() const noexcept {
        return static_cast<double>(currentFoot.z) - static_cast<double>(startFoot.z);
    }

    double displacementXZ() const noexcept {
        return std::hypot(deltaX(), deltaZ());
    }

    double deltaGroundY() const noexcept {
        return static_cast<double>(currentFoot.y) - static_cast<double>(startFoot.y);
    }

    double deltaEyeY() const noexcept {
        return static_cast<double>(currentEye.y) - static_cast<double>(startEye.y);
    }
};

struct WalkFrameView {
    CameraPose cameraPose{};
    PerspectiveParams perspective{};
    CameraMatrices matrices{};
    BoundaryPoint2D cameraXZ{};
    BoundaryViewFogResult viewFog{};
    float pitchRadians = 0.0f;
    double eyeOffset = 0.0;
    double horizonY = 0.5;
};

namespace detail {
namespace walk_runtime {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kRadToDeg = 180.0 / kPi;
inline constexpr double kDegToRad = kPi / 180.0;

template <typename T>
constexpr T minVal(T a, T b) noexcept {
    return (b < a) ? b : a;
}

template <typename T>
constexpr T maxVal(T a, T b) noexcept {
    return (a < b) ? b : a;
}

inline double clampD(double value, double lo, double hi) noexcept {
    if (value < lo) {
        return lo;
    }
    if (value > hi) {
        return hi;
    }
    return value;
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

} // namespace walk_runtime
} // namespace detail

inline WalkDeterministicSchedule planDeterministicWalkSteps(
    double durationSeconds,
    double fixedHz = kWalkDeterministicHz) {
    if (!std::isfinite(durationSeconds) ||
        durationSeconds < 0.0 ||
        durationSeconds > kWalkMaxDeterministicSeconds) {
        throw std::invalid_argument("deterministic walk duration must be finite and within [0, 3600]");
    }
    if (!std::isfinite(fixedHz) || fixedHz <= 0.0) {
        throw std::invalid_argument("deterministic walk frequency must be finite and > 0");
    }

    WalkDeterministicSchedule schedule{};
    schedule.requestedSeconds = (durationSeconds == 0.0) ? 0.0 : durationSeconds;
    schedule.fixedHz = fixedHz;
    schedule.fixedDtSeconds = static_cast<float>(1.0 / fixedHz);

    if (schedule.requestedSeconds == 0.0) {
        return schedule;
    }

    const double exactTicks = schedule.requestedSeconds * fixedHz;
    const double roundedTicks = std::round(exactTicks);
    if (std::abs(exactTicks - roundedTicks) <= kWalkTickSnapEpsilon) {
        schedule.fullSteps = static_cast<std::uint64_t>(roundedTicks);
        schedule.remainderDtSeconds = 0.0f;
    } else {
        schedule.fullSteps = static_cast<std::uint64_t>(std::floor(exactTicks));
        const double remaining =
            schedule.requestedSeconds - (static_cast<double>(schedule.fullSteps) / fixedHz);
        if (remaining > 0.0) {
            schedule.remainderDtSeconds = static_cast<float>(remaining);
        }
    }
    return schedule;
}

inline WalkFrameView buildWalkFrameView(const ZoneWalkFrame& frame,
                                        const BoundaryFogPolicy& policy,
                                        std::uint32_t width,
                                        std::uint32_t height,
                                        double verticalFovDeg,
                                        double inradius) {
    if (width == 0u || height == 0u) {
        throw std::invalid_argument("walk viewport dimensions must be positive");
    }
    if (!std::isfinite(verticalFovDeg) || verticalFovDeg <= 0.0 || verticalFovDeg >= 180.0) {
        throw std::invalid_argument("walk vertical FOV must be in (0, 180) degrees");
    }

    WalkFrameView out{};
    out.cameraPose = frame.cameraPose;
    out.cameraXZ = BoundaryPoint2D{frame.cameraPose.eye.x, frame.cameraPose.eye.z};
    out.viewFog = policy.evaluateViewFog(out.cameraXZ);

    const double eyeOffset = detail::walk_runtime::maxVal(
        0.0,
        static_cast<double>(frame.cameraPose.eye.y) -
            static_cast<double>(frame.footPosition.y));
    // PLACEHOLDER: pending PrimalPrey.exe parity (standalone D3D11 near-plane/eye-clearance heuristic;
    // Docs/native/PARITY.md cites stock 004DC770..004DC7D7 using fov=60, near=1.0)
    const double eyeClearance = detail::walk_runtime::maxVal(0.05, eyeOffset);
    const double inradiusBase = detail::walk_runtime::maxVal(1.0, inradius);
    const double farPlane = boundaryProjectionFar(out.viewFog.farClip, out.viewFog.blendFactor);
    const double nearPlane = detail::walk_runtime::maxVal(
        farPlane * 1e-4,
        detail::walk_runtime::minVal(
            0.12,
            detail::walk_runtime::minVal(
                farPlane * 0.01,
                detail::walk_runtime::minVal(0.20 * eyeClearance, 0.005 * inradiusBase))));
    const double aspect = detail::walk_runtime::clampD(
        static_cast<double>(width) / static_cast<double>(height), 1e-4, 1e4);
    const double fovY = verticalFovDeg * detail::walk_runtime::kDegToRad;

    out.perspective.verticalFovRadians = static_cast<float>(fovY);
    out.perspective.aspectRatio = static_cast<float>(aspect);
    out.perspective.nearPlane = static_cast<float>(nearPlane);
    out.perspective.farPlane = static_cast<float>(farPlane);
    out.perspective.convention = CameraConvention::D3DLeftHandedZeroToOne;

    out.matrices = buildCameraMatrices(out.cameraPose, out.perspective);
    out.pitchRadians = frame.flyPose.pitch;
    out.eyeOffset = eyeOffset;
    out.horizonY = 0.5 + 0.5 * std::tan(static_cast<double>(out.pitchRadians)) / std::tan(0.5 * fovY);
    return out;
}

class WalkRuntime {
public:
    WalkRuntime() noexcept = default;

    static WalkRuntime create(const ZoneMap& map,
                              const WalkRuntimeConfig& config = WalkRuntimeConfig{}) {
        WalkRuntimeConfig resolvedConfig = config;
        resolvedConfig.session.autoPlaceAtPlayerStart = true;

        ZoneWalkSession session = ZoneWalkSession::create(map, resolvedConfig.session);
        if (!session.isGrounded()) {
            const ZonePlayerStartInfo& ps = session.playerStart();
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(4)
                << "walk runtime failed to ground camera at PlayerStart"
                << " found=" << (ps.found ? 1 : 0)
                << " from_actor=" << (ps.fromActor ? 1 : 0)
                << " xz=(" << ps.x << "," << ps.z << ")"
                << " reason=" << walkRejectReasonLabel(session.initialPlacementReason());
            throw std::runtime_error(oss.str());
        }

        if (resolvedConfig.initialPitchRadians.has_value()) {
            // PLACEHOLDER: pending PrimalPrey.exe parity (spawn pitch override; original spawn pitch unverified)
            const double rawPitch = *resolvedConfig.initialPitchRadians;
            if (!std::isfinite(rawPitch)) {
                throw std::invalid_argument("walk runtime initial pitch must be finite");
            }
            const float clampedPitch = clampFlyPitch(
                static_cast<float>(rawPitch),
                session.controller().config().ground.maxPitchRadians);
            session.mutableController().mutableState().pitch = clampedPitch;
        }

        return WalkRuntime(std::move(session), resolvedConfig);
    }

    ZoneWalkFrame runDeterministicForward(double durationSeconds) {
        const WalkDeterministicSchedule schedule =
            planDeterministicWalkSteps(durationSeconds, config_.deterministicHz);
        stats_.deterministic = true;
        stats_.requestedSeconds = schedule.requestedSeconds;
        stats_.fixedHz = schedule.fixedHz;

        if (schedule.totalSteps() == 0u) {
            const ZoneWalkFrame initial = session_.currentFrame();
            syncCurrentSnapshot(initial);
            return initial;
        }

        pp::input::WalkKeyboardInput forwardKb{};
        forwardKb.forward = true;

        ZoneWalkFrame latest = session_.currentFrame();
        for (std::uint64_t stepIdx = 0u; stepIdx < schedule.fullSteps; ++stepIdx) {
            latest = session_.step(forwardKb, schedule.fixedDtSeconds);
            recordStep(latest, static_cast<double>(latest.walk.step.clampedDtSeconds));
        }
        if (schedule.remainderDtSeconds > 0.0f) {
            latest = session_.step(forwardKb, schedule.remainderDtSeconds);
            recordStep(latest, static_cast<double>(latest.walk.step.clampedDtSeconds));
        }
        return latest;
    }

    ZoneWalkFrame stepLive(const pp::input::WalkInput& input, float dtSeconds) {
        const ZoneWalkFrame frame = session_.step(input, dtSeconds);
        recordStep(frame, static_cast<double>(frame.walk.step.clampedDtSeconds));
        return frame;
    }

    void resetInput() noexcept {
        session_.resetInput();
    }

    ZoneWalkFrame currentFrame() const {
        return session_.currentFrame();
    }

    bool isGrounded() const noexcept { return session_.isGrounded(); }
    const ZoneWalkSession& session() const noexcept { return session_; }
    ZoneWalkSession& mutableSession() noexcept { return session_; }
    const ZoneWalkSampler& sampler() const noexcept { return session_.sampler(); }
    const ZonePlayerStartInfo& playerStart() const noexcept { return session_.playerStart(); }
    const WalkRuntimeConfig& config() const noexcept { return config_; }
    const WalkRuntimeStats& stats() const noexcept { return stats_; }

private:
    WalkRuntime(ZoneWalkSession session, const WalkRuntimeConfig& config)
        : session_(std::move(session)), config_(config) {
        const ZoneWalkFrame initial = session_.currentFrame();
        stats_.fixedHz = config_.deterministicHz;
        stats_.startEye = initial.cameraPose.eye;
        stats_.startFoot = initial.footPosition;
        stats_.startEyeOffset = session_.controller().state().eyeOffset;
        stats_.startYawRadians = initial.flyPose.yaw;
        stats_.startPitchRadians = initial.flyPose.pitch;
        stats_.minEyeY = initial.cameraPose.eye.y;
        stats_.maxEyeY = initial.cameraPose.eye.y;
        stats_.minGroundY = initial.footPosition.y;
        stats_.maxGroundY = initial.footPosition.y;
        stats_.maxGroundSlopeRadians = static_cast<double>(initial.groundSlopeRadians);
        syncCurrentSnapshot(initial);
    }

    void syncCurrentSnapshot(const ZoneWalkFrame& frame) noexcept {
        const GroundWalkState& st = session_.controller().state();
        stats_.currentEye = frame.cameraPose.eye;
        stats_.currentFoot = frame.footPosition;
        stats_.currentEyeOffset = st.eyeOffset;
        stats_.currentYawRadians = frame.flyPose.yaw;
        stats_.currentPitchRadians = frame.flyPose.pitch;
        stats_.currentGroundSlopeRadians = frame.groundSlopeRadians;
        stats_.currentTerrainFace = frame.terrainFace;
        stats_.currentHasWater = frame.hasWater;
        stats_.currentWaterDepth = frame.waterDepth;
        stats_.currentBoundaryRegion = frame.boundaryRegion;
        stats_.currentSignedBoundaryDistance = frame.signedBoundaryDistance;
        stats_.currentStance = st.stance;
        stats_.currentGrounded = st.grounded;

        stats_.minEyeY = detail::walk_runtime::minVal(stats_.minEyeY, frame.cameraPose.eye.y);
        stats_.maxEyeY = detail::walk_runtime::maxVal(stats_.maxEyeY, frame.cameraPose.eye.y);
        stats_.minGroundY = detail::walk_runtime::minVal(stats_.minGroundY, frame.footPosition.y);
        stats_.maxGroundY = detail::walk_runtime::maxVal(stats_.maxGroundY, frame.footPosition.y);
        stats_.maxGroundSlopeRadians = detail::walk_runtime::maxVal(
            stats_.maxGroundSlopeRadians,
            static_cast<double>(frame.groundSlopeRadians));
    }

    void recordStep(const ZoneWalkFrame& frame, double stepDtSeconds) noexcept {
        ++stats_.stepsExecuted;
        if (std::isfinite(stepDtSeconds) && stepDtSeconds > 0.0) {
            stats_.elapsedSeconds += stepDtSeconds;
        }
        const GroundStepResult& step = frame.walk.step;
        if (step.moved) {
            ++stats_.stepsMoved;
        }
        if (step.blocked) {
            ++stats_.stepsBlocked;
            stats_.lastRejectReason = frame.rejectReason;
            switch (frame.rejectReason) {
                case GroundRejectReason::OutOfBounds:
                    ++stats_.rejectBoundaryCount;
                    break;
                case GroundRejectReason::InvalidTerrain:
                    ++stats_.rejectTerrainCount;
                    break;
                case GroundRejectReason::Water:
                    ++stats_.rejectWaterCount;
                    break;
                case GroundRejectReason::SteepSlope:
                    ++stats_.rejectSlopeCount;
                    break;
                case GroundRejectReason::None:
                    break;
            }
        }
        if (step.slid) {
            ++stats_.stepsSlid;
        }
        stats_.substepsExecuted += static_cast<std::uint64_t>(step.substepsExecuted);
        stats_.substepsAccepted += static_cast<std::uint64_t>(step.substepsAccepted);
        if (std::isfinite(step.horizontalDistance) && step.horizontalDistance > 0.0f) {
            stats_.totalHorizontalDistance += static_cast<double>(step.horizontalDistance);
        }
        syncCurrentSnapshot(frame);
    }

    ZoneWalkSession session_{};
    WalkRuntimeConfig config_{};
    WalkRuntimeStats stats_{};
};

inline void logWalkStart(std::ostream& os, const WalkRuntime& runtime) {
    const detail::walk_runtime::StreamStateGuard guard(os);
    const ZonePlayerStartInfo& ps = runtime.playerStart();
    const ZoneWalkStats& zstats = runtime.sampler().stats();
    const WalkRuntimeStats& rstats = runtime.stats();
    const GroundWalkConfig& gcfg = runtime.session().controller().config().ground;

    os << std::fixed << std::setprecision(4)
       << "walk_start"
       << " start_source=" << (ps.fromActor ? "player_start_actor" : "header_terrain_start");
    if (ps.fromActor) {
        os << " actor_index=" << ps.actorIndex;
    }
    os << " grounded=" << (runtime.isGrounded() ? 1 : 0)
       << " start_foot=(" << rstats.startFoot.x << "," << rstats.startFoot.y << ","
       << rstats.startFoot.z << ")"
       << " start_eye=(" << rstats.startEye.x << "," << rstats.startEye.y << ","
       << rstats.startEye.z << ")"
       << " start_eye_offset=" << rstats.startEyeOffset
       << " start_yaw_rad=" << rstats.startYawRadians
       << " start_yaw_deg=" << (static_cast<double>(rstats.startYawRadians) * detail::walk_runtime::kRadToDeg)
       << " start_pitch_rad=" << rstats.startPitchRadians
       << " start_pitch_deg=" << (static_cast<double>(rstats.startPitchRadians) * detail::walk_runtime::kRadToDeg)
       << " walk_speed=" << gcfg.walkSpeed
       << " stand_eye_height=" << gcfg.standEyeHeight
       << " crouch_eye_height=" << gcfg.crouchEyeHeight
       << " terrain_tris=" << zstats.terrainTriangleCount
       << " water_tris=" << zstats.waterTriangleCount
       << " excluded_tris=" << zstats.excludedTriangleCount
       << " boundary_source=" << walkBoundarySourceLabel(zstats.boundarySource)
       << " boundary_verts=" << zstats.boundaryVertexCount
       << " grid=" << zstats.gridWidth << "x" << zstats.gridHeight << "\n";
}

inline void logWalkStats(std::ostream& os,
                         const WalkRuntime& runtime,
                         const char* modeLabel) {
    const detail::walk_runtime::StreamStateGuard guard(os);
    const WalkRuntimeStats& s = runtime.stats();
    const char* label = (modeLabel && modeLabel[0] != '\0') ? modeLabel : "walk";

    os << std::fixed << std::setprecision(4)
       << "walk_stats"
       << " mode=" << label
       << " deterministic=" << (s.deterministic ? 1 : 0);
    if (s.deterministic) {
        os << " requested_seconds=" << s.requestedSeconds
           << " fixed_hz=" << s.fixedHz;
    }
    os << " elapsed_seconds=" << s.elapsedSeconds
       << " steps=" << s.stepsExecuted
       << " steps_moved=" << s.stepsMoved
       << " steps_blocked=" << s.stepsBlocked
       << " steps_slid=" << s.stepsSlid
       << " substeps_executed=" << s.substepsExecuted
       << " substeps_accepted=" << s.substepsAccepted
       << " reject_boundary=" << s.rejectBoundaryCount
       << " reject_terrain=" << s.rejectTerrainCount
       << " reject_water=" << s.rejectWaterCount
       << " reject_slope=" << s.rejectSlopeCount
       << " last_reject=" << walkRejectReasonLabel(s.lastRejectReason)
       << " grounded=" << (s.currentGrounded ? 1 : 0)
       << " stance=" << walkStanceLabel(s.currentStance)
       << " eye=(" << s.currentEye.x << "," << s.currentEye.y << "," << s.currentEye.z << ")"
       << " foot=(" << s.currentFoot.x << "," << s.currentFoot.y << "," << s.currentFoot.z << ")"
       << " ground_y=" << s.currentFoot.y
       << " eye_offset=" << s.currentEyeOffset
       << " eye_y_range=[" << s.minEyeY << "," << s.maxEyeY << "]"
       << " ground_y_range=[" << s.minGroundY << "," << s.maxGroundY << "]"
       << " delta_xz=(" << s.deltaX() << "," << s.deltaZ() << ")"
       << " displacement_xz=" << s.displacementXZ()
       << " delta_ground_y=" << s.deltaGroundY()
       << " delta_eye_y=" << s.deltaEyeY()
       << " distance_traveled=" << s.totalHorizontalDistance
       << " yaw_rad=" << s.currentYawRadians
       << " yaw_deg=" << (static_cast<double>(s.currentYawRadians) * detail::walk_runtime::kRadToDeg)
       << " pitch_rad=" << s.currentPitchRadians
       << " pitch_deg=" << (static_cast<double>(s.currentPitchRadians) * detail::walk_runtime::kRadToDeg)
       << " slope_deg=" << (static_cast<double>(s.currentGroundSlopeRadians) * detail::walk_runtime::kRadToDeg)
       << " max_slope_deg=" << (s.maxGroundSlopeRadians * detail::walk_runtime::kRadToDeg)
       << " boundary_region=" << walkBoundaryRegionLabel(s.currentBoundaryRegion)
       << " signed_boundary_dist=" << s.currentSignedBoundaryDistance
       << " terrain_face=" << s.currentTerrainFace
       << " has_water=" << (s.currentHasWater ? 1 : 0)
       << " water_depth=" << s.currentWaterDepth << "\n";
}

} // namespace pp
