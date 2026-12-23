#pragma once

#include "input.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace pp::input {

// Portable C++17 normalized walk input adapter built on Native/input types.
//
// Coordinate & sign conventions:
//   - Movement: right in [-1, +1] (+1 = right / D / stick +X),
//               forward in [-1, +1] (+1 = forward / W / stick +Y),
//               normalized to the unit disk (hypot(right, forward) <= 1).
//   - Analog look: lookRight in [-1, +1] (+1 = right),
//                  lookUp in [-1, +1] (+1 = up, after invertStickY),
//                  normalized to the unit disk (hypot(lookRight, lookUp) <= 1).
//   - Per-step look deltas (radians, matching Native/core/free_fly.hpp & camera.hpp):
//       lookYawDeltaRad   > 0 turns right (+Z toward +X)
//       lookPitchDeltaRad > 0 tilts upward (+Y elevation)
//   - Mouse delta matches pp::input::Sample::mouse: relative counts per step,
//     +X right and +Y up. Callers forwarding screen-down mouse deltas (where +Y
//     is downward) can either negate Y before passing or set invertMouseY = true.
//   - Stance priority: crouch always overrides sprint so (crouch && sprint) is
//     never simultaneously true.
//   - Movement source priority: when any keyboard WASD key is pressed, keyboard
//     owns the movement vector (so opposing keys cancel cleanly to zero without
//     stick bleed-through); otherwise the connected controller move stick drives
//     movement after radial deadzone and curve shaping.

// PLACEHOLDER: pending PrimalPrey.exe parity
// Default deadzones, max dt, and mouse sensitivity match Native/input/input.hpp
// (StickSettings / Profile) adapter defaults only; no verified PrimalPrey.exe
// player sensitivity, deadzone, or timing table is wired here.
// Verified in Docs/native/PHYSICS.md: Dinosaurs.sss animal WalkSpeed/RunSpeed/
// WalkTurnRate/RunTurnRate keys only (not player input/camera tuning).
inline constexpr float kWalkDefaultMoveDeadzone = 0.20f;
inline constexpr float kWalkDefaultLookDeadzone = 0.16f;
inline constexpr float kWalkDefaultMaxDtSeconds = 0.1f;
inline constexpr float kWalkDefaultMouseDegreesPerCount = 0.08f;
inline constexpr double kWalkDegreesToRadians = 3.14159265358979323846 / 180.0;

enum class WalkStance : std::uint8_t {
    Normal = 0,
    Crouch = 1,
    Sprint = 2,
};

struct WalkInputConfig {
    // PLACEHOLDER: pending PrimalPrey.exe parity
    // Default sensitivity, invert, bindings, toggle rules, and Action::Walk ->
    // sprint mapping are native adapter conventions until player config keys
    // and executable input paths are verified.
    StickSettings sticks{};
    float mouseYawDegreesPerCount = kWalkDefaultMouseDegreesPerCount;
    float mousePitchDegreesPerCount = kWalkDefaultMouseDegreesPerCount;
    bool invertMouseY = false;
    float maxDtSeconds = kWalkDefaultMaxDtSeconds;

    // Bindings used when adapting pp::input::Sample / Buttons / Pad.
    Control keyForward = Control::W;
    Control keyBackward = Control::S;
    Control keyLeft = Control::A;
    Control keyRight = Control::D;
    Control keyCrouch = Control::Ctrl;
    Control keySprint = Control::Shift;
    Control padCrouch = Control::East;
    Control padSprint = Control::L3; // Swaps L3 <-> R3 when sticks.swapSticks is true.

    // Optional toggle modes used by stateful WalkInputAdapter.
    bool toggleCrouch = false;
    bool toggleSprint = false;

    // When adapting pp::input::Frame (whose Action enum provides Walk & Crouch),
    // map Action::Walk to sprint when true.
    bool frameWalkActionAsSprint = true;
};

struct WalkKeyboardInput {
    bool forward = false;  // W
    bool backward = false; // S
    bool left = false;     // A
    bool right = false;    // D
    bool crouch = false;   // e.g. Ctrl
    bool sprint = false;   // e.g. Shift
    Vec mouseDelta{};      // relative counts for this step (+X right, +Y up)
};

struct WalkControllerInput {
    bool connected = false;
    Vec leftStick{};       // physical left stick (+X right, +Y up)
    Vec rightStick{};      // physical right stick (+X right, +Y up)
    bool crouch = false;   // e.g. East
    bool sprint = false;   // e.g. L3 (or R3 when swapSticks is true)
};

struct WalkRawInput {
    WalkKeyboardInput keyboard{};
    WalkControllerInput controller{};
    bool focused = true;
};

struct WalkInput {
    float forward = 0.0f;           // normalized [-1, +1], +1 forward
    float right = 0.0f;             // normalized [-1, +1], +1 right
    float lookRight = 0.0f;         // normalized analog look [-1, +1], +1 right
    float lookUp = 0.0f;            // normalized analog look [-1, +1], +1 up
    float lookYawDeltaRad = 0.0f;   // per-step yaw delta in radians (+ turns right)
    float lookPitchDeltaRad = 0.0f; // per-step pitch delta in radians (+ tilts up)
    bool crouch = false;            // effective crouch state (overrides sprint)
    bool sprint = false;            // effective sprint state (false when crouched)
    WalkStance stance = WalkStance::Normal;
};

namespace detail {

inline double sanitizeFiniteD(double value) noexcept {
    return std::isfinite(value) ? value : 0.0;
}

inline double sanitizeNonNegativeD(double value) noexcept {
    if (!std::isfinite(value) || value <= 0.0) {
        return 0.0;
    }
    return value;
}

inline float normalizeZeroF(float value) noexcept {
    return value == 0.0f ? 0.0f : value;
}

inline float safeNarrowFloat(double value) noexcept {
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    constexpr double kMaxFloat = static_cast<double>((std::numeric_limits<float>::max)());
    if (value > kMaxFloat) {
        return (std::numeric_limits<float>::max)();
    }
    if (value < -kMaxFloat) {
        return -(std::numeric_limits<float>::max)();
    }
    return normalizeZeroF(static_cast<float>(value));
}

inline double clampDtD(float dtSeconds, float maxDtSeconds) noexcept {
    const double dt = sanitizeNonNegativeD(static_cast<double>(dtSeconds));
    const double cap = sanitizeNonNegativeD(static_cast<double>(maxDtSeconds));
    return dt > cap ? cap : dt;
}

inline bool readDesktopControl(const Buttons& buttons, Control control) noexcept {
    const std::size_t idx = index(control);
    return idx >= index(Control::W) && idx < index(Control::Count) && buttons[idx];
}

inline bool readPadControl(const Buttons& buttons, Control control) noexcept {
    const std::size_t idx = index(control);
    return idx < index(Control::LT) && buttons[idx];
}

inline Control resolveSwappedPadControl(Control control, bool swapSticks) noexcept {
    if (!swapSticks) {
        return control;
    }
    if (control == Control::L3) {
        return Control::R3;
    }
    if (control == Control::R3) {
        return Control::L3;
    }
    return control;
}

inline bool isValidStickCurve(StickCurve curve) noexcept {
    return curve == StickCurve::Linear ||
           curve == StickCurve::Quadratic ||
           curve == StickCurve::Cubic;
}

inline double shapeStickCurve(double amount, StickCurve curve) noexcept {
    if (curve == StickCurve::Quadratic) {
        return amount * amount;
    }
    if (curve == StickCurve::Cubic) {
        return amount * amount * amount;
    }
    return amount;
}

// PLACEHOLDER: pending PrimalPrey.exe parity
// Control rule: crouch always overrides sprint so both cannot be active at once.
inline void resolveWalkStance(bool rawCrouch, bool rawSprint, WalkInput& out) noexcept {
    if (rawCrouch) {
        out.crouch = true;
        out.sprint = false;
        out.stance = WalkStance::Crouch;
    } else if (rawSprint) {
        out.crouch = false;
        out.sprint = true;
        out.stance = WalkStance::Sprint;
    } else {
        out.crouch = false;
        out.sprint = false;
        out.stance = WalkStance::Normal;
    }
}

} // namespace detail

// Header-only signed 16-bit stick axis normalization matching pp::input::axis.
inline float normalizeStickAxis(std::int16_t value) noexcept {
    const double denom = value < 0 ? 32768.0 : 32767.0;
    return detail::normalizeZeroF(static_cast<float>(static_cast<double>(value) / denom));
}

// Header-only radial deadzone with rescaling in [deadzone, 1] -> [0, 1] and curve shaping.
// Matches pp::input::radial semantics while remaining header-only and non-finite safe.
inline Vec applyRadialDeadzone(Vec raw,
                               float deadzone,
                               StickCurve curve = StickCurve::Linear) noexcept {
    if (!detail::isValidStickCurve(curve)) {
        return Vec{};
    }
    const double dz = static_cast<double>(deadzone);
    if (!std::isfinite(dz) || dz < 0.0 || dz >= 1.0) {
        return Vec{};
    }
    const double x = static_cast<double>(raw.x);
    const double y = static_cast<double>(raw.y);
    if (!std::isfinite(x) || !std::isfinite(y)) {
        return Vec{};
    }
    const double lenSq = x * x + y * y;
    if (lenSq <= 0.0) {
        return Vec{};
    }
    const double len = std::sqrt(lenSq);
    if (len <= dz) {
        return Vec{};
    }
    const double clampedLen = len > 1.0 ? 1.0 : len;
    const double linearAmount = (clampedLen - dz) / (1.0 - dz);
    const double shapedAmount = detail::shapeStickCurve(linearAmount, curve);
    const double scale = shapedAmount / len;
    return Vec{
        detail::safeNarrowFloat(x * scale),
        detail::safeNarrowFloat(y * scale),
    };
}

// Sanitizes and clamps a 2D walk vector into the unit disk while preserving sub-unit magnitudes.
inline Vec normalizeWalkVector(float right, float forward) noexcept {
    const double rx = detail::sanitizeFiniteD(static_cast<double>(right));
    const double fy = detail::sanitizeFiniteD(static_cast<double>(forward));
    const double lenSq = rx * rx + fy * fy;
    if (lenSq <= 0.0) {
        return Vec{};
    }
    if (lenSq > 1.0) {
        const double invLen = 1.0 / std::sqrt(lenSq);
        return Vec{
            detail::safeNarrowFloat(rx * invLen),
            detail::safeNarrowFloat(fy * invLen),
        };
    }
    return Vec{
        detail::safeNarrowFloat(rx),
        detail::safeNarrowFloat(fy),
    };
}

// Normalizes digital WASD booleans with opposing-key cancellation and diagonal clamping.
inline Vec normalizeKeyboardWasd(bool forward,
                                 bool backward,
                                 bool left,
                                 bool right) noexcept {
    const float rx = (right ? 1.0f : 0.0f) - (left ? 1.0f : 0.0f);
    const float fy = (forward ? 1.0f : 0.0f) - (backward ? 1.0f : 0.0f);
    return normalizeWalkVector(rx, fy);
}

inline WalkControllerInput makeWalkControllerInput(const Pad& pad,
                                                   const WalkInputConfig& config = {}) noexcept {
    WalkControllerInput out{};
    if (!pad.connected) {
        return out;
    }
    out.connected = true;
    out.leftStick = pad.left;
    out.rightStick = pad.right;
    const Control crouchBtn =
        detail::resolveSwappedPadControl(config.padCrouch, config.sticks.swapSticks);
    const Control sprintBtn =
        detail::resolveSwappedPadControl(config.padSprint, config.sticks.swapSticks);
    out.crouch = detail::readPadControl(pad.buttons, crouchBtn);
    out.sprint = detail::readPadControl(pad.buttons, sprintBtn);
    return out;
}

inline WalkKeyboardInput makeWalkKeyboardInput(const Buttons& desktop,
                                               Vec mouseDelta = {},
                                               const WalkInputConfig& config = {}) noexcept {
    WalkKeyboardInput out{};
    out.forward = detail::readDesktopControl(desktop, config.keyForward);
    out.backward = detail::readDesktopControl(desktop, config.keyBackward);
    out.left = detail::readDesktopControl(desktop, config.keyLeft);
    out.right = detail::readDesktopControl(desktop, config.keyRight);
    out.crouch = detail::readDesktopControl(desktop, config.keyCrouch);
    out.sprint = detail::readDesktopControl(desktop, config.keySprint);
    out.mouseDelta = mouseDelta;
    return out;
}

inline WalkRawInput makeWalkRawInput(const Sample& sample,
                                     const WalkInputConfig& config = {}) noexcept {
    WalkRawInput out{};
    out.focused = sample.focused;
    out.keyboard = makeWalkKeyboardInput(sample.desktop, sample.mouse, config);
    out.controller = makeWalkControllerInput(sample.pad, config);
    return out;
}

inline WalkInput adaptWalkInput(const WalkRawInput& raw,
                                float dtSeconds = 0.0f,
                                const WalkInputConfig& config = {}) noexcept {
    WalkInput out{};
    if (!raw.focused) {
        return out;
    }

    const bool hasDigitalMove =
        raw.keyboard.forward || raw.keyboard.backward ||
        raw.keyboard.left || raw.keyboard.right;

    Vec padMove{};
    Vec padLook{};
    bool padCrouch = false;
    bool padSprint = false;

    if (raw.controller.connected) {
        const Vec rawMoveStick = config.sticks.swapSticks
            ? raw.controller.rightStick
            : raw.controller.leftStick;
        const Vec rawLookStick = config.sticks.swapSticks
            ? raw.controller.leftStick
            : raw.controller.rightStick;

        padMove = applyRadialDeadzone(
            rawMoveStick, config.sticks.moveDeadzone, config.sticks.moveCurve);
        padLook = applyRadialDeadzone(
            rawLookStick, config.sticks.lookDeadzone, config.sticks.lookCurve);
        if (config.sticks.invertStickY) {
            padLook.y = detail::normalizeZeroF(-padLook.y);
        }
        padCrouch = raw.controller.crouch;
        padSprint = raw.controller.sprint;
    }

    // PLACEHOLDER: pending PrimalPrey.exe parity
    // Control rule: any pressed keyboard move key overrides the connected stick.
    const Vec move = hasDigitalMove
        ? normalizeKeyboardWasd(
              raw.keyboard.forward, raw.keyboard.backward,
              raw.keyboard.left, raw.keyboard.right)
        : padMove;

    out.right = move.x;
    out.forward = move.y;
    out.lookRight = padLook.x;
    out.lookUp = padLook.y;

    const double dt = detail::clampDtD(dtSeconds, config.maxDtSeconds);
    const double yawRateDeg = detail::sanitizeNonNegativeD(
        static_cast<double>(config.sticks.yawPerSecond));
    const double pitchRateDeg = detail::sanitizeNonNegativeD(
        static_cast<double>(config.sticks.pitchPerSecond));
    const double mouseYawSens = detail::sanitizeNonNegativeD(
        static_cast<double>(config.mouseYawDegreesPerCount));
    const double mousePitchSens = detail::sanitizeNonNegativeD(
        static_cast<double>(config.mousePitchDegreesPerCount));

    const double mouseX =
        detail::sanitizeFiniteD(static_cast<double>(raw.keyboard.mouseDelta.x));
    const double mouseY =
        detail::sanitizeFiniteD(static_cast<double>(raw.keyboard.mouseDelta.y));

    const double yawDeg =
        static_cast<double>(padLook.x) * yawRateDeg * dt +
        mouseX * mouseYawSens;
    const double pitchDeg =
        static_cast<double>(padLook.y) * pitchRateDeg * dt +
        mouseY * mousePitchSens * (config.invertMouseY ? -1.0 : 1.0);

    out.lookYawDeltaRad = detail::safeNarrowFloat(yawDeg * kWalkDegreesToRadians);
    out.lookPitchDeltaRad = detail::safeNarrowFloat(pitchDeg * kWalkDegreesToRadians);

    const bool rawCrouch = raw.keyboard.crouch || padCrouch;
    const bool rawSprint = raw.keyboard.sprint || padSprint;
    detail::resolveWalkStance(rawCrouch, rawSprint, out);

    return out;
}

inline WalkInput adaptWalkInput(const WalkKeyboardInput& keyboard,
                                float dtSeconds = 0.0f,
                                const WalkInputConfig& config = {}) noexcept {
    WalkRawInput raw{};
    raw.keyboard = keyboard;
    return adaptWalkInput(raw, dtSeconds, config);
}

inline WalkInput adaptWalkInput(const WalkControllerInput& controller,
                                float dtSeconds = 0.0f,
                                const WalkInputConfig& config = {}) noexcept {
    WalkRawInput raw{};
    raw.controller = controller;
    return adaptWalkInput(raw, dtSeconds, config);
}

inline WalkInput adaptWalkInput(const Sample& sample,
                                float dtSeconds = 0.0f,
                                const WalkInputConfig& config = {}) noexcept {
    return adaptWalkInput(makeWalkRawInput(sample, config), dtSeconds, config);
}

// Adapts an already-mapped pp::input::Frame (from Mapper, DesktopSession, or ControllerSession).
// Because Frame::lookDegrees has already merged stick rate, dt, and mouse deltas, lookRight and
// lookUp remain zero while lookYawDeltaRad / lookPitchDeltaRad carry the converted frame delta.
inline WalkInput adaptWalkInput(const Frame& frame,
                                const WalkInputConfig& config = {}) noexcept {
    WalkInput out{};
    if (frame.requestPause) {
        return out;
    }

    const Vec move = normalizeWalkVector(frame.movement.x, frame.movement.y);
    out.right = move.x;
    out.forward = move.y;

    const double yawDeg = detail::sanitizeFiniteD(static_cast<double>(frame.lookDegrees.x));
    const double pitchDeg = detail::sanitizeFiniteD(static_cast<double>(frame.lookDegrees.y));
    out.lookYawDeltaRad = detail::safeNarrowFloat(yawDeg * kWalkDegreesToRadians);
    out.lookPitchDeltaRad = detail::safeNarrowFloat(pitchDeg * kWalkDegreesToRadians);

    const bool rawCrouch = frame.held[index(Action::Crouch)];
    const bool rawSprint = config.frameWalkActionAsSprint && frame.held[index(Action::Walk)];
    detail::resolveWalkStance(rawCrouch, rawSprint, out);
    return out;
}

// Optional stateful walk input adapter adding deterministic toggle crouch/sprint
// latching and focus-loss reset on top of the stateless adaptWalkInput pipeline.
class WalkInputAdapter {
public:
    explicit WalkInputAdapter(const WalkInputConfig& config = {}) noexcept
        : config_(config) {}

    const WalkInputConfig& config() const noexcept { return config_; }

    void setConfig(const WalkInputConfig& config) noexcept {
        config_ = config;
        if (!config_.toggleCrouch) {
            crouchLatched_ = false;
        }
        if (!config_.toggleSprint) {
            sprintLatched_ = false;
        }
    }

    void reset() noexcept {
        crouchLatched_ = false;
        sprintLatched_ = false;
        prevCrouch_ = false;
        prevSprint_ = false;
    }

    bool crouchLatched() const noexcept { return crouchLatched_; }
    bool sprintLatched() const noexcept { return sprintLatched_; }

    WalkInput update(const WalkRawInput& raw, float dtSeconds = 0.0f) noexcept {
        if (!raw.focused) {
            reset();
            return WalkInput{};
        }

        WalkInput out = adaptWalkInput(raw, dtSeconds, config_);

        const bool rawCrouch =
            raw.keyboard.crouch || (raw.controller.connected && raw.controller.crouch);
        const bool rawSprint =
            raw.keyboard.sprint || (raw.controller.connected && raw.controller.sprint);

        const bool crouchRising = rawCrouch && !prevCrouch_;
        const bool sprintRising = rawSprint && !prevSprint_;
        prevCrouch_ = rawCrouch;
        prevSprint_ = rawSprint;

        if (config_.toggleCrouch) {
            if (crouchRising) {
                crouchLatched_ = !crouchLatched_;
            }
        } else {
            crouchLatched_ = false;
        }

        const bool effectiveCrouch = config_.toggleCrouch ? crouchLatched_ : rawCrouch;
        if (effectiveCrouch) {
            sprintLatched_ = false;
        } else if (config_.toggleSprint && sprintRising) {
            sprintLatched_ = !sprintLatched_;
        }

        const bool effectiveSprint =
            effectiveCrouch ? false : (config_.toggleSprint ? sprintLatched_ : rawSprint);

        detail::resolveWalkStance(effectiveCrouch, effectiveSprint, out);
        return out;
    }

    WalkInput update(const WalkKeyboardInput& keyboard, float dtSeconds = 0.0f) noexcept {
        WalkRawInput raw{};
        raw.keyboard = keyboard;
        return update(raw, dtSeconds);
    }

    WalkInput update(const WalkControllerInput& controller, float dtSeconds = 0.0f) noexcept {
        WalkRawInput raw{};
        raw.controller = controller;
        return update(raw, dtSeconds);
    }

    WalkInput update(const Sample& sample, float dtSeconds = 0.0f) noexcept {
        return update(makeWalkRawInput(sample, config_), dtSeconds);
    }

private:
    WalkInputConfig config_{};
    bool crouchLatched_ = false;
    bool sprintLatched_ = false;
    bool prevCrouch_ = false;
    bool prevSprint_ = false;
};

} // namespace pp::input
