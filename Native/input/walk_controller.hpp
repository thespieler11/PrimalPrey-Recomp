#pragma once

#include "core/camera.hpp"
#include "core/ground_walk.hpp"
#include "input/walk_input.hpp"

#include <cmath>

namespace pp::input {

// Small reusable C++17 adapter connecting Native/input/walk_input.hpp to
// Native/core/ground_walk.hpp and Native/core/camera.hpp.
//
// Responsibilities:
//   - Translates normalized WalkInput (movement, stance, and per-step radian look
//     deltas where +lookYawDeltaRad turns right and +lookPitchDeltaRad tilts up)
//     into pp::GroundWalkInput (where +mouseX turns right and +mouseY tilts down)
//     without double-scaling by GroundWalkConfig::mouseSensitivity.
//   - Bridges stateful WalkInputAdapter (toggle crouch/sprint latching and focus
//     loss reset) with pp::GroundWalkState placement and terrain-following steps.
//   - Exposes camera yaw/pitch, world-space eye position, orthonormal D3D LH basis,
//     pp::FlyPose, and pp::CameraPose ready for Native/core/camera.hpp.

struct WalkControllerConfig {
    WalkInputConfig input{};
    pp::GroundWalkConfig ground{};
};

struct WalkCameraState {
    pp::Point eye{};                     // world-space eye position (x, eyeY, z)
    float yaw = 0.0f;                    // radians in [-pi, +pi], + turns right
    float pitch = 0.0f;                  // radians strictly inside (-pi/2, +pi/2), + tilts up
    pp::Point forward{0.0f, 0.0f, 1.0f}; // D3D LH orthonormal forward
    pp::Point right{1.0f, 0.0f, 0.0f};   // D3D LH orthonormal right
    pp::Point up{0.0f, 1.0f, 0.0f};      // D3D LH orthonormal up
};

struct WalkStepOutput {
    WalkInput input{};
    pp::GroundStepResult step{};
    WalkCameraState camera{};
};

namespace controller_detail {

// PLACEHOLDER: pending PrimalPrey.exe parity
// Exceeds pi/2 so pp::clampFlyPitch clamps to kFlyHardMaxPitchRadians, matching
// pp::flyBasis while preserving custom GroundWalkConfig::maxPitchRadians limits.
// Live PrimalPrey.exe pitch clamp limits are not yet verified.
inline constexpr float kHardPitchProbeF = 1.5707964f;

inline float sanitizeFiniteF(float value) noexcept {
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    return detail::normalizeZeroF(value);
}

inline float sanitizeNonNegativeF(float value) noexcept {
    if (!std::isfinite(value) || value <= 0.0f) {
        return 0.0f;
    }
    return detail::normalizeZeroF(value);
}

} // namespace controller_detail

// PLACEHOLDER: pending PrimalPrey.exe parity
// Runtime override: forces mouseSensitivity = 1.0 rad/unit so radian deltas
// emitted by toGroundWalkInput are not double-scaled in pp::stepGroundWalk.
// Not a verified PrimalPrey.exe sensitivity value.
inline pp::GroundWalkConfig makeRadianLookGroundConfig(
    const pp::GroundWalkConfig& config = pp::GroundWalkConfig{}) noexcept {
    pp::GroundWalkConfig out = config;
    out.mouseSensitivity = 1.0f;
    return out;
}

// Converts a WalkInput into a pp::GroundWalkInput carrying pre-scaled radian
// look deltas (mouseX = +lookYawDeltaRad, mouseY = -lookPitchDeltaRad).
// Intended to be paired with makeRadianLookGroundConfig(config).
inline pp::GroundWalkInput toGroundWalkInput(const WalkInput& walkInput) noexcept {
    pp::GroundWalkInput out{};
    out.forward = controller_detail::sanitizeFiniteF(walkInput.forward);
    out.right = controller_detail::sanitizeFiniteF(walkInput.right);
    out.mouseX = controller_detail::sanitizeFiniteF(walkInput.lookYawDeltaRad);
    out.mouseY = detail::normalizeZeroF(
        -controller_detail::sanitizeFiniteF(walkInput.lookPitchDeltaRad));
    out.crouch = walkInput.crouch;
    // PLACEHOLDER: pending PrimalPrey.exe parity
    // Control rule: crouch suppresses sprint during GroundWalkInput conversion.
    out.sprint = walkInput.crouch ? false : walkInput.sprint;
    return out;
}

// Extracts sanitized camera yaw/pitch, world-space eye position, and D3D LH
// orthonormal basis from a GroundWalkState.
inline WalkCameraState makeWalkCameraState(const pp::GroundWalkState& state) {
    const float yaw = pp::wrapFlyYaw(state.yaw);
    const float pitch = pp::clampFlyPitch(state.pitch, controller_detail::kHardPitchProbeF);

    pp::GroundWalkState cleanState = state;
    cleanState.x = controller_detail::sanitizeFiniteF(state.x);
    cleanState.groundY = controller_detail::sanitizeFiniteF(state.groundY);
    cleanState.z = controller_detail::sanitizeFiniteF(state.z);
    cleanState.eyeY = controller_detail::sanitizeFiniteF(state.eyeY);
    cleanState.yaw = yaw;
    cleanState.pitch = pitch;

    const pp::FlyBasis basis = pp::groundWalkBasis(cleanState);
    WalkCameraState out{};
    out.eye = pp::Point{cleanState.x, cleanState.eyeY, cleanState.z};
    out.yaw = yaw;
    out.pitch = pitch;
    out.forward = pp::Point{basis.forward.x, basis.forward.y, basis.forward.z};
    out.right = pp::Point{basis.right.x, basis.right.y, basis.right.z};
    out.up = pp::Point{basis.up.x, basis.up.y, basis.up.z};
    return out;
}

// PLACEHOLDER: pending PrimalPrey.exe parity
// Converts GroundWalkState into a sanitized pp::CameraPose using the native
// D3DLeftHandedZeroToOne math contract (Docs/native/CAMERA.md). Original
// 1.0.0.1 camera handedness, up vector, eye height, and direction remain unverified.
inline pp::CameraPose makeWalkCameraPose(const pp::GroundWalkState& state) {
    const WalkCameraState cam = makeWalkCameraState(state);
    pp::CameraPose pose{};
    pose.eye = cam.eye;
    pose.lookDirection = cam.forward;
    pose.up = pp::Point{0.0f, 1.0f, 0.0f};
    pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
    return pose;
}

// Converts GroundWalkState into a sanitized pp::FlyPose at the eye position.
inline pp::FlyPose makeWalkFlyPose(const pp::GroundWalkState& state) {
    return pp::FlyPose{
        controller_detail::sanitizeFiniteF(state.x),
        controller_detail::sanitizeFiniteF(state.eyeY),
        controller_detail::sanitizeFiniteF(state.z),
        pp::wrapFlyYaw(state.yaw),
        pp::clampFlyPitch(state.pitch, controller_detail::kHardPitchProbeF),
    };
}

// Stateless integrated step helpers.
template <typename Sampler>
inline WalkStepOutput stepWalk(pp::GroundWalkState& state,
                               const WalkInput& walkInput,
                               float dtSeconds,
                               const Sampler& sampler,
                               const pp::GroundWalkConfig& groundConfig = pp::GroundWalkConfig{}) {
    WalkStepOutput out{};
    out.input = walkInput;
    const pp::GroundWalkInput gwInput = toGroundWalkInput(walkInput);
    const pp::GroundWalkConfig stepConfig = makeRadianLookGroundConfig(groundConfig);
    out.step = pp::stepGroundWalk(state, gwInput, dtSeconds, sampler, stepConfig);
    out.camera = makeWalkCameraState(state);
    return out;
}

template <typename Sampler>
inline WalkStepOutput stepWalk(pp::GroundWalkState& state,
                               const WalkRawInput& raw,
                               float dtSeconds,
                               const Sampler& sampler,
                               const WalkControllerConfig& config = WalkControllerConfig{}) {
    const WalkInput adapted = adaptWalkInput(raw, dtSeconds, config.input);
    return stepWalk(state, adapted, dtSeconds, sampler, config.ground);
}

template <typename Sampler>
inline WalkStepOutput stepWalk(pp::GroundWalkState& state,
                               const WalkKeyboardInput& keyboard,
                               float dtSeconds,
                               const Sampler& sampler,
                               const WalkControllerConfig& config = WalkControllerConfig{}) {
    const WalkInput adapted = adaptWalkInput(keyboard, dtSeconds, config.input);
    return stepWalk(state, adapted, dtSeconds, sampler, config.ground);
}

template <typename Sampler>
inline WalkStepOutput stepWalk(pp::GroundWalkState& state,
                               const WalkControllerInput& controller,
                               float dtSeconds,
                               const Sampler& sampler,
                               const WalkControllerConfig& config = WalkControllerConfig{}) {
    const WalkInput adapted = adaptWalkInput(controller, dtSeconds, config.input);
    return stepWalk(state, adapted, dtSeconds, sampler, config.ground);
}

template <typename Sampler>
inline WalkStepOutput stepWalk(pp::GroundWalkState& state,
                               const Sample& sample,
                               float dtSeconds,
                               const Sampler& sampler,
                               const WalkControllerConfig& config = WalkControllerConfig{}) {
    const WalkInput adapted = adaptWalkInput(sample, dtSeconds, config.input);
    return stepWalk(state, adapted, dtSeconds, sampler, config.ground);
}

template <typename Sampler>
inline WalkStepOutput stepWalk(pp::GroundWalkState& state,
                               const Frame& frame,
                               float dtSeconds,
                               const Sampler& sampler,
                               const WalkControllerConfig& config = WalkControllerConfig{}) {
    const WalkInput adapted = adaptWalkInput(frame, config.input);
    return stepWalk(state, adapted, dtSeconds, sampler, config.ground);
}

// Stateful reusable walk controller combining WalkInputAdapter and GroundWalkState.
class WalkController {
public:
    explicit WalkController(const WalkControllerConfig& config = WalkControllerConfig{}) noexcept
        : config_(config), inputAdapter_(config.input) {
        // PLACEHOLDER: pending PrimalPrey.exe parity
        // Default standEyeHeight (1.7f in core/ground_walk.hpp) is unverified
        // per Docs/native/CAMERA.md and Docs/native/PHYSICS.md.
        const float standEye = controller_detail::sanitizeNonNegativeF(config_.ground.standEyeHeight);
        state_.eyeOffset = standEye;
        state_.eyeY = standEye;
    }

    const WalkControllerConfig& config() const noexcept { return config_; }

    void setConfig(const WalkControllerConfig& config) noexcept {
        config_ = config;
        inputAdapter_.setConfig(config_.input);
    }

    const WalkInputAdapter& inputAdapter() const noexcept { return inputAdapter_; }

    const pp::GroundWalkState& state() const noexcept { return state_; }
    pp::GroundWalkState& mutableState() noexcept { return state_; }

    void setState(const pp::GroundWalkState& state) noexcept {
        state_ = state;
    }

    void resetInput() noexcept {
        inputAdapter_.reset();
    }

    void reset() noexcept {
        inputAdapter_.reset();
        state_ = pp::GroundWalkState{};
        const float standEye = controller_detail::sanitizeNonNegativeF(config_.ground.standEyeHeight);
        state_.eyeOffset = standEye;
        state_.eyeY = standEye;
    }

    void reset(const pp::GroundWalkState& state) noexcept {
        inputAdapter_.reset();
        state_ = state;
    }

    template <typename Sampler>
    pp::GroundRejectReason place(const Sampler& sampler) {
        return pp::placeGroundWalk(state_, sampler, config_.ground);
    }

    template <typename Sampler>
    pp::GroundRejectReason place(float x,
                                 float z,
                                 float yawRadians,
                                 float pitchRadians,
                                 const Sampler& sampler) {
        state_.x = x;
        state_.z = z;
        state_.yaw = yawRadians;
        state_.pitch = pitchRadians;
        return pp::placeGroundWalk(state_, sampler, config_.ground);
    }

    pp::Point eyePosition() const noexcept {
        return pp::Point{
            controller_detail::sanitizeFiniteF(state_.x),
            controller_detail::sanitizeFiniteF(state_.eyeY),
            controller_detail::sanitizeFiniteF(state_.z),
        };
    }

    pp::Point footPosition() const noexcept {
        return pp::Point{
            controller_detail::sanitizeFiniteF(state_.x),
            controller_detail::sanitizeFiniteF(state_.groundY),
            controller_detail::sanitizeFiniteF(state_.z),
        };
    }

    float yaw() const {
        return pp::wrapFlyYaw(state_.yaw);
    }

    float pitch() const {
        return pp::clampFlyPitch(state_.pitch, controller_detail::kHardPitchProbeF);
    }

    WalkCameraState cameraState() const {
        return makeWalkCameraState(state_);
    }

    pp::CameraPose cameraPose() const {
        return makeWalkCameraPose(state_);
    }

    pp::FlyPose flyPose() const {
        return makeWalkFlyPose(state_);
    }

    pp::FlyBasis basis() const {
        const WalkCameraState cam = makeWalkCameraState(state_);
        return pp::FlyBasis{
            pp::FlyVec3{cam.right.x, cam.right.y, cam.right.z},
            pp::FlyVec3{cam.up.x, cam.up.y, cam.up.z},
            pp::FlyVec3{cam.forward.x, cam.forward.y, cam.forward.z},
        };
    }

    template <typename Sampler>
    WalkStepOutput step(const WalkRawInput& raw, float dtSeconds, const Sampler& sampler) {
        const WalkInput adapted = inputAdapter_.update(raw, dtSeconds);
        return stepWalk(state_, adapted, dtSeconds, sampler, config_.ground);
    }

    template <typename Sampler>
    WalkStepOutput step(const WalkKeyboardInput& keyboard, float dtSeconds, const Sampler& sampler) {
        const WalkInput adapted = inputAdapter_.update(keyboard, dtSeconds);
        return stepWalk(state_, adapted, dtSeconds, sampler, config_.ground);
    }

    template <typename Sampler>
    WalkStepOutput step(const WalkControllerInput& controller,
                        float dtSeconds,
                        const Sampler& sampler) {
        const WalkInput adapted = inputAdapter_.update(controller, dtSeconds);
        return stepWalk(state_, adapted, dtSeconds, sampler, config_.ground);
    }

    template <typename Sampler>
    WalkStepOutput step(const Sample& sample, float dtSeconds, const Sampler& sampler) {
        const WalkInput adapted = inputAdapter_.update(sample, dtSeconds);
        return stepWalk(state_, adapted, dtSeconds, sampler, config_.ground);
    }

    template <typename Sampler>
    WalkStepOutput step(const Frame& frame, float dtSeconds, const Sampler& sampler) {
        // PLACEHOLDER: pending PrimalPrey.exe parity
        // Runtime override: clears stateful input latches on Frame::requestPause.
        if (frame.requestPause) {
            inputAdapter_.reset();
        }
        const WalkInput adapted = adaptWalkInput(frame, config_.input);
        return stepWalk(state_, adapted, dtSeconds, sampler, config_.ground);
    }

    template <typename Sampler>
    WalkStepOutput step(const WalkInput& walkInput, float dtSeconds, const Sampler& sampler) {
        return stepWalk(state_, walkInput, dtSeconds, sampler, config_.ground);
    }

private:
    WalkControllerConfig config_{};
    WalkInputAdapter inputAdapter_{};
    pp::GroundWalkState state_{};
};

} // namespace pp::input
