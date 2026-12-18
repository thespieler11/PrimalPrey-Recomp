#pragma once

#include <cmath>
#include <limits>

namespace pp {

// Portable C++17 free-fly camera motion matching Native/core/camera.hpp
// (CameraConvention::D3DLeftHandedZeroToOne):
//   +X right, +Y up, +Z forward.
//
// Orientation convention (all angles in radians):
//   - yaw = 0, pitch = 0 looks along +Z, with right = +X and up = +Y.
//   - Positive yaw turns right (rotating +Z toward +X around +Y).
//   - Positive pitch tilts upward (+Y elevation); negative pitch tilts downward (-Y).
//   - Positive input.mouseX turns right (increases yaw).
//   - Positive input.mouseY pitches down (decreases pitch, matching screen-down +Y).
//   - Pitch is clamped strictly inside (-pi/2, +pi/2) so the look vector never becomes
//     parallel to world +Y, preserving Native/core/camera.cpp computeCameraBasis conditioning.

constexpr float kDefaultFlyMoveSpeed = 16.0f;                     // world units per second
constexpr float kDefaultFlyFastMultiplier = 3.0f;                 // Shift speed multiplier
constexpr float kDefaultFlyMouseSensitivity = 0.0025f;            // radians per mouse delta unit
constexpr float kDefaultFlyMaxDtSeconds = 0.1f;                   // 100 ms max integration step
constexpr float kDefaultFlyMaxPitchRadians = 1.5533430342749532f; // 89 degrees in radians

struct FlyPose {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float yaw = 0.0f;   // radians
    float pitch = 0.0f; // radians
};

struct FlyInput {
    float forward = 0.0f; // +1 W (forward), -1 S (backward)
    float right = 0.0f;   // +1 D (right),   -1 A (left)
    float up = 0.0f;      // +1 E (up),      -1 Q (down)
    float mouseX = 0.0f;  // positive turns right
    float mouseY = 0.0f;  // positive looks down
    bool fast = false;    // Shift speed boost
};

struct FlyConfig {
    float moveSpeed = kDefaultFlyMoveSpeed;
    float fastMultiplier = kDefaultFlyFastMultiplier;
    float mouseSensitivity = kDefaultFlyMouseSensitivity;
    float maxDtSeconds = kDefaultFlyMaxDtSeconds;
    float maxPitchRadians = kDefaultFlyMaxPitchRadians;
};

struct FlyVec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct FlyBasis {
    FlyVec3 right{};
    FlyVec3 up{};
    FlyVec3 forward{};
};

namespace detail {

constexpr double kFlyPi = 3.14159265358979323846;
constexpr double kFlyTwoPi = 2.0 * kFlyPi;
constexpr double kFlyHalfPi = 0.5 * kFlyPi;
// Strictly below pi/2 so cos(pitch) remains well above Native/core/camera.cpp kMinBasisSine (1e-6).
constexpr double kFlyHardMaxPitchRadians = kFlyHalfPi - 1.0e-3;
// Largest binary32 float <= kFlyPi so narrowed wrapped yaw stays inside [-kFlyPi, +kFlyPi],
// keeping wrapFlyYaw idempotent and avoiding +/-pi seam flips on subsequent idle steps.
constexpr float kFlyMaxWrappedYawF = 0x1.921fb4p+1f;
static_assert(static_cast<double>(kFlyMaxWrappedYawF) <= kFlyPi,
              "kFlyMaxWrappedYawF must not exceed kFlyPi");

inline double sanitizeFinite(double value) noexcept {
    return std::isfinite(value) ? value : 0.0;
}

inline double normalizeZero(double value) noexcept {
    return value == 0.0 ? 0.0 : value;
}

inline float normalizeZeroF(float value) noexcept {
    return value == 0.0f ? 0.0f : value;
}

inline double clampDouble(double value, double lo, double hi) noexcept {
    if (value < lo) {
        return lo;
    }
    if (value > hi) {
        return hi;
    }
    return value;
}

inline double sanitizeMaxPitchD(float maxPitchRadians) noexcept {
    const double limit = sanitizeFinite(static_cast<double>(maxPitchRadians));
    return clampDouble(limit, 0.0, kFlyHardMaxPitchRadians);
}

inline double clampPitchD(double pitchRadians, double maxPitchRadians) noexcept {
    const double p = sanitizeFinite(pitchRadians);
    return normalizeZero(clampDouble(p, -maxPitchRadians, maxPitchRadians));
}

inline double wrapYawD(double yawRadians) noexcept {
    const double y = sanitizeFinite(yawRadians);
    const double wrapped = std::remainder(y, kFlyTwoPi);
    if (!std::isfinite(wrapped)) {
        return 0.0;
    }
    return normalizeZero(wrapped);
}

inline float narrowWrappedYawF(double wrappedYaw) noexcept {
    const float narrowed = normalizeZeroF(static_cast<float>(wrappedYaw));
    if (narrowed > kFlyMaxWrappedYawF) {
        return kFlyMaxWrappedYawF;
    }
    if (narrowed < -kFlyMaxWrappedYawF) {
        return -kFlyMaxWrappedYawF;
    }
    return narrowed;
}

inline double clampDtD(double dtSeconds, double maxDtSeconds) noexcept {
    const double dt = sanitizeFinite(dtSeconds);
    const double cap = maxDtSeconds > 0.0 ? maxDtSeconds : 0.0;
    return normalizeZero(clampDouble(dt, 0.0, cap));
}

inline bool isNarrowableToFloat(double value) noexcept {
    constexpr double kMaxFloatD = static_cast<double>((std::numeric_limits<float>::max)());
    return std::isfinite(value) && std::abs(value) <= kMaxFloatD;
}

inline float safeNarrowFloat(double nextValue, double fallbackValue) noexcept {
    if (isNarrowableToFloat(nextValue)) {
        return normalizeZeroF(static_cast<float>(nextValue));
    }
    if (isNarrowableToFloat(fallbackValue)) {
        return normalizeZeroF(static_cast<float>(fallbackValue));
    }
    return 0.0f;
}

struct FlyBasisD {
    double rx = 1.0;
    double ry = 0.0;
    double rz = 0.0;
    double ux = 0.0;
    double uy = 1.0;
    double uz = 0.0;
    double fx = 0.0;
    double fy = 0.0;
    double fz = 1.0;
};

inline FlyBasisD computeFlyBasisD(double yaw, double pitch) noexcept {
    const double cp = std::cos(pitch);
    const double sp = std::sin(pitch);
    const double cy = std::cos(yaw);
    const double sy = std::sin(yaw);

    // D3D left-handed orthonormal basis (+X right, +Y up, +Z forward):
    //   forward = (cos(pitch) * sin(yaw), sin(pitch), cos(pitch) * cos(yaw))
    //   right   = normalize(worldUp x forward) = (cos(yaw), 0, -sin(yaw))  (cos(pitch) > 0)
    //   up      = forward x right              = (-sin(pitch) * sin(yaw), cos(pitch), -sin(pitch) * cos(yaw))
    FlyBasisD basis{};
    basis.fx = cp * sy;
    basis.fy = sp;
    basis.fz = cp * cy;

    basis.rx = cy;
    basis.ry = 0.0;
    basis.rz = -sy;

    basis.ux = -sp * sy;
    basis.uy = cp;
    basis.uz = -sp * cy;
    return basis;
}

} // namespace detail

inline float clampFlyPitch(float pitchRadians,
                           float maxPitchRadians = kDefaultFlyMaxPitchRadians) {
    const double maxPitch = detail::sanitizeMaxPitchD(maxPitchRadians);
    return detail::normalizeZeroF(
        static_cast<float>(detail::clampPitchD(static_cast<double>(pitchRadians), maxPitch)));
}

inline float wrapFlyYaw(float yawRadians) {
    return detail::narrowWrappedYawF(detail::wrapYawD(static_cast<double>(yawRadians)));
}

inline float clampFlyDt(float dtSeconds, float maxDtSeconds = kDefaultFlyMaxDtSeconds) {
    const double maxDt = detail::sanitizeFinite(static_cast<double>(maxDtSeconds));
    return detail::normalizeZeroF(
        static_cast<float>(detail::clampDtD(static_cast<double>(dtSeconds), maxDt)));
}

// Returns the orthonormal D3D left-handed basis (+X right, +Y up, +Z forward) for a FlyPose.
// Clamps pitch to the hard singularity guard (strictly inside (-pi/2, +pi/2)) so poses
// stepped with custom FlyConfig::maxPitchRadians above kDefaultFlyMaxPitchRadians stay
// consistent with stepFlyWithConfig while remaining well-conditioned for
// Native/core/camera.hpp computeCameraBasis.
inline FlyBasis flyBasis(const FlyPose& pose) {
    const double yaw = detail::wrapYawD(static_cast<double>(pose.yaw));
    const double pitch = detail::clampPitchD(
        static_cast<double>(pose.pitch),
        detail::kFlyHardMaxPitchRadians);
    const detail::FlyBasisD b = detail::computeFlyBasisD(yaw, pitch);
    return FlyBasis{
        FlyVec3{detail::normalizeZeroF(static_cast<float>(b.rx)),
                detail::normalizeZeroF(static_cast<float>(b.ry)),
                detail::normalizeZeroF(static_cast<float>(b.rz))},
        FlyVec3{detail::normalizeZeroF(static_cast<float>(b.ux)),
                detail::normalizeZeroF(static_cast<float>(b.uy)),
                detail::normalizeZeroF(static_cast<float>(b.uz))},
        FlyVec3{detail::normalizeZeroF(static_cast<float>(b.fx)),
                detail::normalizeZeroF(static_cast<float>(b.fy)),
                detail::normalizeZeroF(static_cast<float>(b.fz))},
    };
}

inline void stepFlyWithConfig(FlyPose& pose,
                              const FlyInput& input,
                              float dtSeconds,
                              const FlyConfig& config) {
    const double maxPitch = detail::sanitizeMaxPitchD(config.maxPitchRadians);
    const double maxDt = detail::sanitizeFinite(static_cast<double>(config.maxDtSeconds));
    const double rawSpeed = detail::sanitizeFinite(static_cast<double>(config.moveSpeed));
    const double rawFastMult = detail::sanitizeFinite(static_cast<double>(config.fastMultiplier));
    const double rawMouseSens = detail::sanitizeFinite(static_cast<double>(config.mouseSensitivity));

    const double baseSpeed = rawSpeed > 0.0 ? rawSpeed : 0.0;
    const double fastMult = rawFastMult > 0.0 ? rawFastMult : 0.0;
    const double mouseSens = rawMouseSens > 0.0 ? rawMouseSens : 0.0;

    const double x = detail::sanitizeFinite(static_cast<double>(pose.x));
    const double y = detail::sanitizeFinite(static_cast<double>(pose.y));
    const double z = detail::sanitizeFinite(static_cast<double>(pose.z));
    const double startYaw = detail::wrapYawD(static_cast<double>(pose.yaw));
    const double startPitch = detail::clampPitchD(static_cast<double>(pose.pitch), maxPitch);

    const double mouseX = detail::sanitizeFinite(static_cast<double>(input.mouseX));
    const double mouseY = detail::sanitizeFinite(static_cast<double>(input.mouseY));

    // Mouse look deltas are already per-frame displacements (frame-rate independent).
    // Wrap startYaw and yawDelta separately so huge finite angles cannot absorb small deltas.
    const double yawDelta = detail::wrapYawD(mouseX * mouseSens);
    const double yaw = detail::wrapYawD(startYaw + yawDelta);
    const double pitch = detail::clampPitchD(startPitch - mouseY * mouseSens, maxPitch);

    pose.yaw = detail::narrowWrappedYawF(yaw);
    pose.pitch = detail::normalizeZeroF(static_cast<float>(pitch));

    const double dt = detail::clampDtD(static_cast<double>(dtSeconds), maxDt);
    const double speed = input.fast ? (baseSpeed * fastMult) : baseSpeed;
    const double distance = speed * dt;
    if (!std::isfinite(distance) || distance <= 0.0) {
        pose.x = detail::safeNarrowFloat(x, 0.0);
        pose.y = detail::safeNarrowFloat(y, 0.0);
        pose.z = detail::safeNarrowFloat(z, 0.0);
        return;
    }

    const double inForward = detail::sanitizeFinite(static_cast<double>(input.forward));
    const double inRight = detail::sanitizeFinite(static_cast<double>(input.right));
    const double inUp = detail::sanitizeFinite(static_cast<double>(input.up));

    const detail::FlyBasisD basis = detail::computeFlyBasisD(
        static_cast<double>(pose.yaw), static_cast<double>(pose.pitch));

    // W/S travel along 3D look forward, D/A along horizontal right, E/Q along world +Y.
    double moveX = basis.fx * inForward + basis.rx * inRight;
    double moveY = basis.fy * inForward + inUp;
    double moveZ = basis.fz * inForward + basis.rz * inRight;

    // Normalize diagonals (and over-unit inputs) so combined movement never exceeds unit speed,
    // while preserving sub-unit analog magnitudes cleanly.
    const double moveLenSq = moveX * moveX + moveY * moveY + moveZ * moveZ;
    if (moveLenSq > 1.0) {
        const double invLen = 1.0 / std::sqrt(moveLenSq);
        moveX *= invLen;
        moveY *= invLen;
        moveZ *= invLen;
    }

    const double nextX = x + moveX * distance;
    const double nextY = y + moveY * distance;
    const double nextZ = z + moveZ * distance;
    if (detail::isNarrowableToFloat(nextX) &&
        detail::isNarrowableToFloat(nextY) &&
        detail::isNarrowableToFloat(nextZ)) {
        pose.x = detail::normalizeZeroF(static_cast<float>(nextX));
        pose.y = detail::normalizeZeroF(static_cast<float>(nextY));
        pose.z = detail::normalizeZeroF(static_cast<float>(nextZ));
    } else {
        pose.x = detail::safeNarrowFloat(x, 0.0);
        pose.y = detail::safeNarrowFloat(y, 0.0);
        pose.z = detail::safeNarrowFloat(z, 0.0);
    }
}

inline void stepFly(FlyPose& pose, const FlyInput& input, float dtSeconds) {
    stepFlyWithConfig(pose, input, dtSeconds, FlyConfig{});
}

} // namespace pp
