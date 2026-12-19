#include "input/walk_controller.hpp"
#include "core/camera.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

using namespace pp::input;

constexpr double kPi = 3.14159265358979323846;
constexpr double kHalfPi = 0.5 * kPi;
constexpr double kSqrt2 = 1.41421356237309504880;
constexpr double kInvSqrt2 = 1.0 / kSqrt2;
constexpr double kDegToRad = kPi / 180.0;

static_assert(std::is_aggregate_v<WalkControllerConfig>,
              "WalkControllerConfig must be an aggregate");
static_assert(std::is_aggregate_v<WalkCameraState>,
              "WalkCameraState must be an aggregate");
static_assert(std::is_aggregate_v<WalkStepOutput>,
              "WalkStepOutput must be an aggregate");

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void requireCheck(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("walk_controller test failed at line " +
                                 std::to_string(line) + ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("walk_controller near check failed at line " +
                                 std::to_string(line) + " (" + expr +
                                 "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tol));
    }
}

#define WC_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define WC_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)

void requireNoNegZero(float value) {
    if (value == 0.0f) {
        WC_REQUIRE(!std::signbit(value));
    }
}

void requireFiniteOnly(pp::Point p) {
    WC_REQUIRE(std::isfinite(p.x));
    WC_REQUIRE(std::isfinite(p.y));
    WC_REQUIRE(std::isfinite(p.z));
}

void requireFinitePoint(pp::Point p) {
    requireFiniteOnly(p);
    requireNoNegZero(p.x);
    requireNoNegZero(p.y);
    requireNoNegZero(p.z);
}

void requireValidCameraState(const WalkCameraState& cam) {
    requireFinitePoint(cam.eye);
    requireFinitePoint(cam.forward);
    requireFinitePoint(cam.right);
    requireFinitePoint(cam.up);
    WC_REQUIRE(std::isfinite(cam.yaw));
    WC_REQUIRE(std::isfinite(cam.pitch));
    requireNoNegZero(cam.yaw);
    requireNoNegZero(cam.pitch);
    WC_REQUIRE(std::abs(static_cast<double>(cam.yaw)) <= kPi + 1e-6);
    WC_REQUIRE(std::abs(static_cast<double>(cam.pitch)) < kHalfPi);

    const auto dot = [](pp::Point a, pp::Point b) {
        return static_cast<double>(a.x) * static_cast<double>(b.x) +
               static_cast<double>(a.y) * static_cast<double>(b.y) +
               static_cast<double>(a.z) * static_cast<double>(b.z);
    };
    WC_REQUIRE_NEAR(dot(cam.forward, cam.forward), 1.0, 1e-5);
    WC_REQUIRE_NEAR(dot(cam.right, cam.right), 1.0, 1e-5);
    WC_REQUIRE_NEAR(dot(cam.up, cam.up), 1.0, 1e-5);
    WC_REQUIRE_NEAR(dot(cam.forward, cam.right), 0.0, 1e-5);
    WC_REQUIRE_NEAR(dot(cam.forward, cam.up), 0.0, 1e-5);
    WC_REQUIRE_NEAR(dot(cam.right, cam.up), 0.0, 1e-5);

    // D3D LH cross product: up x forward == right.
    const double cx = static_cast<double>(cam.up.y) * static_cast<double>(cam.forward.z) -
                      static_cast<double>(cam.up.z) * static_cast<double>(cam.forward.y);
    const double cy = static_cast<double>(cam.up.z) * static_cast<double>(cam.forward.x) -
                      static_cast<double>(cam.up.x) * static_cast<double>(cam.forward.z);
    const double cz = static_cast<double>(cam.up.x) * static_cast<double>(cam.forward.y) -
                      static_cast<double>(cam.up.y) * static_cast<double>(cam.forward.x);
    WC_REQUIRE_NEAR(cx, cam.right.x, 1e-5);
    WC_REQUIRE_NEAR(cy, cam.right.y, 1e-5);
    WC_REQUIRE_NEAR(cz, cam.right.z, 1e-5);
}

pp::GroundSample flatTerrain(float /*x*/, float /*z*/) noexcept {
    pp::GroundSample s{};
    s.valid = true;
    s.groundY = 0.0f;
    return s;
}

void testApiContractsAndConversions() {
    // Default WalkController state & camera.
    {
        WalkController controller{};
        WC_REQUIRE(!controller.state().grounded);
        WC_REQUIRE(controller.state().stance == pp::GroundStance::Standing);

        const pp::Point eye = controller.eyePosition();
        const pp::Point foot = controller.footPosition();
        WC_REQUIRE_NEAR(eye.x, 0.0, 1e-6);
        WC_REQUIRE_NEAR(eye.y, pp::kDefaultStandEyeHeight, 1e-6);
        WC_REQUIRE_NEAR(eye.z, 0.0, 1e-6);
        WC_REQUIRE_NEAR(foot.x, 0.0, 1e-6);
        WC_REQUIRE_NEAR(foot.y, 0.0, 1e-6);
        WC_REQUIRE_NEAR(foot.z, 0.0, 1e-6);
        WC_REQUIRE(controller.yaw() == 0.0f);
        WC_REQUIRE(controller.pitch() == 0.0f);

        const WalkCameraState cam = controller.cameraState();
        requireValidCameraState(cam);
        WC_REQUIRE_NEAR(cam.forward.z, 1.0, 1e-6);
        WC_REQUIRE_NEAR(cam.right.x, 1.0, 1e-6);
        WC_REQUIRE_NEAR(cam.up.y, 1.0, 1e-6);
    }

    // Custom standEyeHeight initializes eyePosition cleanly.
    {
        WalkControllerConfig cfg{};
        cfg.ground.standEyeHeight = 2.15f;
        WalkController controller(cfg);
        WC_REQUIRE_NEAR(controller.eyePosition().y, 2.15, 1e-6);
    }

    // toGroundWalkInput sign mapping, crouch > sprint priority, and non-finite safety.
    {
        WalkInput wi{};
        wi.forward = 0.6f;
        wi.right = -0.4f;
        wi.lookYawDeltaRad = 0.25f;
        wi.lookPitchDeltaRad = 0.15f; // +up -> mouseY must be -0.15f (+mouseY looks down)
        wi.crouch = true;
        wi.sprint = true;

        const pp::GroundWalkInput gwi = toGroundWalkInput(wi);
        WC_REQUIRE_NEAR(gwi.forward, 0.6, 1e-6);
        WC_REQUIRE_NEAR(gwi.right, -0.4, 1e-6);
        WC_REQUIRE_NEAR(gwi.mouseX, 0.25, 1e-6);
        WC_REQUIRE_NEAR(gwi.mouseY, -0.15, 1e-6);
        WC_REQUIRE(gwi.crouch);
        WC_REQUIRE(!gwi.sprint);

        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        WalkInput bad{};
        bad.forward = qnan;
        bad.right = inf;
        bad.lookYawDeltaRad = -inf;
        bad.lookPitchDeltaRad = -0.0f;
        const pp::GroundWalkInput clean = toGroundWalkInput(bad);
        WC_REQUIRE(clean.forward == 0.0f);
        WC_REQUIRE(clean.right == 0.0f);
        WC_REQUIRE(clean.mouseX == 0.0f);
        WC_REQUIRE(clean.mouseY == 0.0f);
        requireNoNegZero(clean.mouseY);
    }

    // makeRadianLookGroundConfig sets mouseSensitivity = 1 without mutating input config.
    {
        pp::GroundWalkConfig original{};
        original.walkSpeed = 7.5f;
        original.mouseSensitivity = 0.0025f;
        const pp::GroundWalkConfig radCfg = makeRadianLookGroundConfig(original);
        WC_REQUIRE_NEAR(original.mouseSensitivity, 0.0025, 1e-6);
        WC_REQUIRE_NEAR(radCfg.mouseSensitivity, 1.0, 1e-6);
        WC_REQUIRE_NEAR(radCfg.walkSpeed, 7.5, 1e-6);
    }
}

void testLookSignConventionsYawWrapAndPitchClamp() {
    // 1. Mouse look signs (+X turns right, +Y tilts up unless invertMouseY=true)
    //    and independence from GroundWalkConfig::mouseSensitivity.
    for (const float unusedGroundSens : {0.0f, 0.0025f, 42.0f}) {
        WalkControllerConfig cfg{};
        cfg.input.mouseYawDegreesPerCount = 0.08f;
        cfg.input.mousePitchDegreesPerCount = 0.08f;
        cfg.input.invertMouseY = false;
        cfg.ground.mouseSensitivity = unusedGroundSens;

        WalkController controller(cfg);
        WC_REQUIRE(controller.place(0.0f, 0.0f, 0.0f, 0.0f, flatTerrain) ==
                   pp::GroundRejectReason::None);

        WalkKeyboardInput kb{};
        kb.mouseDelta = Vec{100.0f, 50.0f}; // +8 deg yaw (right), +4 deg pitch (up)
        const WalkStepOutput out = controller.step(kb, 0.016f, flatTerrain);
        requireValidCameraState(out.camera);
        WC_REQUIRE_NEAR(controller.yaw(), 8.0 * kDegToRad, 1e-5);
        WC_REQUIRE_NEAR(controller.pitch(), 4.0 * kDegToRad, 1e-5);
        WC_REQUIRE(out.camera.forward.x > 0.0f); // turned right toward +X
        WC_REQUIRE(out.camera.forward.y > 0.0f); // tilted upward toward +Y

        // Invert mouse Y flips pitch sign while leaving yaw unchanged.
        cfg.input.invertMouseY = true;
        controller.setConfig(cfg);
        controller.place(0.0f, 0.0f, 0.0f, 0.0f, flatTerrain);
        const WalkStepOutput invOut = controller.step(kb, 0.016f, flatTerrain);
        requireValidCameraState(invOut.camera);
        WC_REQUIRE_NEAR(controller.yaw(), 8.0 * kDegToRad, 1e-5);
        WC_REQUIRE_NEAR(controller.pitch(), -4.0 * kDegToRad, 1e-5);
        WC_REQUIRE(invOut.camera.forward.y < 0.0f);
    }

    // 2. Analog right stick look with deadzone, curve shaping, invertStickY, and frame-rate independence.
    {
        WalkControllerConfig cfg{};
        cfg.input.sticks.lookDeadzone = 0.16f;
        cfg.input.sticks.yawPerSecond = 90.0f;
        cfg.input.sticks.pitchPerSecond = 60.0f;
        cfg.input.sticks.lookCurve = StickCurve::Quadratic;
        cfg.input.sticks.invertStickY = true;

        WalkController controller(cfg);
        WC_REQUIRE(controller.place(flatTerrain) == pp::GroundRejectReason::None);

        WalkControllerInput pad{};
        pad.connected = true;
        // (0.58 - 0.16) / (1 - 0.16) = 0.5 -> quadratic = 0.25, inverted = -0.25
        pad.rightStick = Vec{0.0f, 0.58f};
        controller.step(pad, 0.05f, flatTerrain);
        WC_REQUIRE_NEAR(controller.pitch(), -0.25 * 60.0 * 0.05 * kDegToRad, 1e-5);

        // Frame-rate independence: 90 deg/s full right stick for 1.0s -> +pi/2 at 30/60/120 Hz.
        cfg.input.sticks.lookCurve = StickCurve::Linear;
        cfg.input.sticks.invertStickY = false;
        pad.rightStick = Vec{1.0f, 0.0f};
        for (const int hz : {30, 60, 120}) {
            WalkController rateCtrl(cfg);
            rateCtrl.place(flatTerrain);
            const float dt = 1.0f / static_cast<float>(hz);
            for (int i = 0; i < hz; ++i) {
                rateCtrl.step(pad, dt, flatTerrain);
            }
            WC_REQUIRE_NEAR(rateCtrl.yaw(), kHalfPi, 1e-4);
        }
    }

    // 3. Multi-revolution yaw wrap into [-pi, +pi] and pitch clamping strictly inside (-pi/2, +pi/2).
    {
        WalkControllerConfig cfg{};
        cfg.input.mouseYawDegreesPerCount = 1.0f;
        cfg.input.mousePitchDegreesPerCount = 1.0f;
        WalkController controller(cfg);
        controller.place(flatTerrain);

        WalkKeyboardInput spin{};
        spin.mouseDelta = Vec{1110.0f, 10000.0f}; // 3 * 360 + 30 deg yaw; huge upward pitch
        const WalkStepOutput out = controller.step(spin, 0.016f, flatTerrain);
        requireValidCameraState(out.camera);
        WC_REQUIRE_NEAR(controller.yaw(), 30.0 * kDegToRad, 1e-4);
        WC_REQUIRE_NEAR(controller.pitch(), pp::kDefaultFlyMaxPitchRadians, 1e-6);
        WC_REQUIRE(controller.pitch() < static_cast<float>(kHalfPi));

        // Immediate recovery downward from clamp.
        WalkKeyboardInput down{};
        down.mouseDelta = Vec{0.0f, -15.0f};
        controller.step(down, 0.016f, flatTerrain);
        WC_REQUIRE_NEAR(controller.pitch(),
                        static_cast<double>(pp::kDefaultFlyMaxPitchRadians) - 15.0 * kDegToRad,
                        1e-5);

        // Extreme pitch does NOT alter horizontal walk distance.
        WalkController flatCtrl(cfg);
        flatCtrl.place(0.0f, 0.0f, 0.7f, 0.0f, flatTerrain);
        WalkController pitchedCtrl(cfg);
        pitchedCtrl.place(0.0f, 0.0f, 0.7f, 1.45f, flatTerrain);

        WalkKeyboardInput move{};
        move.forward = true;
        move.left = true;
        flatCtrl.step(move, 0.05f, flatTerrain);
        pitchedCtrl.step(move, 0.05f, flatTerrain);
        WC_REQUIRE_NEAR(pitchedCtrl.state().x, flatCtrl.state().x, 1e-6);
        WC_REQUIRE_NEAR(pitchedCtrl.state().z, flatCtrl.state().z, 1e-6);
    }
}

void testKeyboardControllerMovementAndTerrainFollowing() {
    constexpr float dt = 0.05f;
    const double stepDist = static_cast<double>(pp::kDefaultGroundWalkSpeed) * static_cast<double>(dt);

    // Rotated yaw (+pi/2: forward -> +X, right -> -Z) and diagonal normalization.
    {
        WalkController controller{};
        WC_REQUIRE(controller.place(0.0f, 0.0f, static_cast<float>(kHalfPi), 0.0f, flatTerrain) ==
                   pp::GroundRejectReason::None);

        WalkKeyboardInput wd{};
        wd.forward = true;
        wd.right = true;
        const WalkStepOutput out = controller.step(wd, dt, flatTerrain);
        WC_REQUIRE(out.step.moved && !out.step.blocked);
        WC_REQUIRE_NEAR(out.step.horizontalDistance, stepDist, 1e-5);
        WC_REQUIRE_NEAR(controller.state().x, stepDist * kInvSqrt2, 1e-5);
        WC_REQUIRE_NEAR(controller.state().z, -stepDist * kInvSqrt2, 1e-5);
    }

    // Opposing WASD keys cancel cleanly with zero controller left-stick bleed-through.
    {
        WalkController controller{};
        controller.place(flatTerrain);

        WalkRawInput raw{};
        raw.keyboard.forward = true;
        raw.keyboard.backward = true;
        raw.controller.connected = true;
        raw.controller.leftStick = Vec{1.0f, 0.0f};
        const WalkStepOutput out = controller.step(raw, dt, flatTerrain);
        WC_REQUIRE(!out.step.moved);
        WC_REQUIRE_NEAR(controller.state().x, 0.0, 1e-6);
        WC_REQUIRE_NEAR(controller.state().z, 0.0, 1e-6);
    }

    // Analog left stick deadzone, partial magnitude, and swapSticks.
    {
        WalkControllerConfig cfg{};
        cfg.input.sticks.moveDeadzone = 0.20f;
        WalkController controller(cfg);
        controller.place(flatTerrain);

        WalkControllerInput pad{};
        pad.connected = true;
        pad.leftStick = Vec{0.10f, 0.10f}; // inside 0.20 deadzone
        const WalkStepOutput deadOut = controller.step(pad, dt, flatTerrain);
        WC_REQUIRE(!deadOut.step.moved);

        pad.leftStick = Vec{0.0f, 0.60f}; // linear amount = 0.5
        const WalkStepOutput halfOut = controller.step(pad, dt, flatTerrain);
        WC_REQUIRE(halfOut.step.moved);
        WC_REQUIRE_NEAR(halfOut.step.horizontalDistance, 0.5 * stepDist, 1e-5);
        WC_REQUIRE_NEAR(controller.state().z, 0.5 * stepDist, 1e-5);

        // swapSticks routes rightStick to movement and leftStick to look.
        cfg.input.sticks.swapSticks = true;
        cfg.input.sticks.yawPerSecond = 100.0f;
        WalkController swapped(cfg);
        swapped.place(flatTerrain);
        WalkControllerInput swapPad{};
        swapPad.connected = true;
        swapPad.rightStick = Vec{0.0f, 1.0f}; // move forward
        swapPad.leftStick = Vec{1.0f, 0.0f};  // look right (+5 deg over 0.05s)
        const WalkStepOutput swapOut = swapped.step(swapPad, dt, flatTerrain);
        WC_REQUIRE_NEAR(swapped.yaw(), 5.0 * kDegToRad, 1e-5);
        WC_REQUIRE_NEAR(swapOut.step.horizontalDistance, stepDist, 1e-5);
    }

    // Rolling hills terrain updates groundY and camera eyePosition().y continuously.
    {
        const auto hills = [](float x, float z) -> pp::GroundSample {
            const double xd = static_cast<double>(x);
            const double zd = static_cast<double>(z);
            const double h = 2.0 + 1.5 * std::sin(0.15 * xd) + 1.2 * std::cos(0.15 * zd);
            const double dhdx = 1.5 * 0.15 * std::cos(0.15 * xd);
            const double dhdz = -1.2 * 0.15 * std::sin(0.15 * zd);
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = static_cast<float>(h);
            s.hasNormal = true;
            s.normal = pp::Point{static_cast<float>(-dhdx), 1.0f, static_cast<float>(-dhdz)};
            return s;
        };

        WalkController controller{};
        WC_REQUIRE(controller.place(1.0f, -2.0f, 0.4f, 0.1f, hills) ==
                   pp::GroundRejectReason::None);
        const pp::GroundSample startSample = hills(1.0f, -2.0f);
        WC_REQUIRE_NEAR(controller.footPosition().y, startSample.groundY, 1e-5);
        WC_REQUIRE_NEAR(controller.eyePosition().y,
                        static_cast<double>(startSample.groundY) +
                            static_cast<double>(pp::kDefaultStandEyeHeight),
                        1e-5);

        WalkKeyboardInput fwd{};
        fwd.forward = true;
        for (int i = 0; i < 30; ++i) {
            const WalkStepOutput out = controller.step(fwd, 0.05f, hills);
            WC_REQUIRE(out.step.moved && !out.step.blocked);
            requireValidCameraState(out.camera);
            const pp::GroundSample expected = hills(controller.state().x, controller.state().z);
            WC_REQUIRE_NEAR(controller.footPosition().y, expected.groundY, 1e-5);
            WC_REQUIRE_NEAR(out.camera.eye.y,
                            static_cast<double>(expected.groundY) +
                                static_cast<double>(controller.state().eyeOffset),
                            1e-5);
            const pp::Point refEye = pp::groundWalkEyePosition(controller.state());
            WC_REQUIRE(out.camera.eye.x == refEye.x);
            WC_REQUIRE(out.camera.eye.y == refEye.y);
            WC_REQUIRE(out.camera.eye.z == refEye.z);
        }
    }
}

void testStanceTogglesEyeHeightAndFocusLoss() {
    // Hold mode speeds & crouch-over-sprint priority.
    {
        WalkController controller{};
        controller.place(flatTerrain);

        WalkKeyboardInput kb{};
        kb.forward = true;
        kb.sprint = true;
        const WalkStepOutput sprintOut = controller.step(kb, 0.05f, flatTerrain);
        WC_REQUIRE(controller.state().stance == pp::GroundStance::Sprinting);
        WC_REQUIRE_NEAR(sprintOut.step.speedApplied,
                        static_cast<double>(pp::kDefaultGroundWalkSpeed) *
                            static_cast<double>(pp::kDefaultGroundSprintMultiplier),
                        1e-5);
        WC_REQUIRE_NEAR(sprintOut.camera.eye.y, pp::kDefaultStandEyeHeight, 1e-6);

        // Crouch overrides sprint and lowers eye offset linearly (2.0 -> 1.875 -> 1.22 at 2.5 u/s).
        kb.crouch = true;
        const WalkStepOutput crouch1 = controller.step(kb, 0.05f, flatTerrain);
        WC_REQUIRE(controller.state().stance == pp::GroundStance::Crouching);
        WC_REQUIRE(crouch1.input.crouch && !crouch1.input.sprint);
        WC_REQUIRE_NEAR(crouch1.step.speedApplied,
                        static_cast<double>(pp::kDefaultGroundWalkSpeed) *
                            static_cast<double>(pp::kDefaultGroundCrouchMultiplier),
                        1e-5);
        WC_REQUIRE_NEAR(crouch1.camera.eye.y, 1.875, 1e-5);

        WalkStepOutput crouch2{};
        for (int i = 0; i < 7; ++i) {
            crouch2 = controller.step(kb, 0.05f, flatTerrain);
        }
        WC_REQUIRE_NEAR(crouch2.camera.eye.y, pp::kDefaultCrouchEyeHeight, 1e-5);
    }

    // Stateful toggle crouch & sprint latching + focus-loss reset.
    {
        WalkControllerConfig cfg{};
        cfg.input.toggleCrouch = true;
        cfg.input.toggleSprint = true;
        WalkController controller(cfg);
        controller.place(flatTerrain);

        WalkKeyboardInput kb{};
        kb.forward = true;
        kb.sprint = true;
        controller.step(kb, 0.05f, flatTerrain);
        WC_REQUIRE(controller.inputAdapter().sprintLatched());
        WC_REQUIRE(controller.state().stance == pp::GroundStance::Sprinting);

        // Release sprint key -> stays sprinting.
        kb.sprint = false;
        controller.step(kb, 0.05f, flatTerrain);
        WC_REQUIRE(controller.inputAdapter().sprintLatched());
        WC_REQUIRE(controller.state().stance == pp::GroundStance::Sprinting);

        // Tap crouch -> latches crouch and clears sprint latch.
        kb.crouch = true;
        const WalkStepOutput c1 = controller.step(kb, 0.05f, flatTerrain);
        WC_REQUIRE(controller.inputAdapter().crouchLatched());
        WC_REQUIRE(!controller.inputAdapter().sprintLatched());
        WC_REQUIRE(controller.state().stance == pp::GroundStance::Crouching);
        WC_REQUIRE_NEAR(c1.camera.eye.y, 1.875, 1e-5);

        // Release crouch and tap sprint while crouched -> stays crouched, sprint stays unlatched.
        kb.crouch = false;
        kb.sprint = true;
        WalkStepOutput c2{};
        for (int i = 0; i < 7; ++i) {
            c2 = controller.step(kb, 0.05f, flatTerrain);
        }
        WC_REQUIRE(controller.inputAdapter().crouchLatched());
        WC_REQUIRE(!controller.inputAdapter().sprintLatched());
        WC_REQUIRE_NEAR(c2.camera.eye.y, pp::kDefaultCrouchEyeHeight, 1e-5);

        // Focus loss clears latches, halts movement & look, and transitions eye toward standing.
        const float xBefore = controller.state().x;
        const float zBefore = controller.state().z;
        const float yawBefore = controller.yaw();
        WalkRawInput unfocused{};
        unfocused.focused = false;
        unfocused.keyboard.forward = true;
        unfocused.keyboard.mouseDelta = Vec{200.0f, 100.0f};
        const WalkStepOutput lost = controller.step(unfocused, 0.05f, flatTerrain);
        WC_REQUIRE(!lost.step.moved);
        WC_REQUIRE(!controller.inputAdapter().crouchLatched());
        WC_REQUIRE(!controller.inputAdapter().sprintLatched());
        WC_REQUIRE(controller.state().x == xBefore);
        WC_REQUIRE(controller.state().z == zBefore);
        WC_REQUIRE(controller.yaw() == yawBefore);
        WC_REQUIRE_NEAR(lost.camera.eye.y, 1.345, 1e-5);
    }
}

void testSampleFrameAndTerrainObstacles() {
    // 1. pp::input::Sample integration.
    {
        WalkControllerConfig cfg{};
        cfg.input.sticks.swapSticks = true;
        WalkController controller(cfg);
        controller.place(flatTerrain);

        Sample s{};
        s.focused = true;
        s.desktop.set(index(Control::W));
        s.desktop.set(index(Control::D));
        s.mouse = Vec{25.0f, 12.5f}; // +2 deg yaw, +1 deg pitch
        s.pad.connected = true;
        s.pad.buttons.set(index(Control::R3)); // physical sprint when sticks swapped
        const WalkStepOutput out = controller.step(s, 0.05f, flatTerrain);
        WC_REQUIRE(out.step.moved);
        WC_REQUIRE(controller.state().stance == pp::GroundStance::Sprinting);
        WC_REQUIRE_NEAR(controller.yaw(), 2.0 * kDegToRad, 1e-5);
        WC_REQUIRE_NEAR(controller.pitch(), 1.0 * kDegToRad, 1e-5);
        WC_REQUIRE_NEAR(out.step.horizontalDistance,
                        static_cast<double>(pp::kDefaultGroundWalkSpeed) *
                            static_cast<double>(pp::kDefaultGroundSprintMultiplier) * 0.05,
                        1e-4);
    }

    // 2. pp::input::Frame integration and pause shortcut latch reset.
    {
        WalkControllerConfig cfg{};
        cfg.input.toggleCrouch = true;
        WalkController controller(cfg);
        controller.place(flatTerrain);

        // Latch crouch first via keyboard, then verify Frame::pauseShortcut resets it.
        WalkKeyboardInput crouchTap{};
        crouchTap.crouch = true;
        controller.step(crouchTap, 0.05f, flatTerrain);
        WC_REQUIRE(controller.inputAdapter().crouchLatched());

        const Frame pause = Frame::pauseShortcut(false);
        const WalkStepOutput pausedOut = controller.step(pause, 0.05f, flatTerrain);
        WC_REQUIRE(!pausedOut.step.moved);
        WC_REQUIRE(!controller.inputAdapter().crouchLatched());

        Frame f{};
        f.movement = Vec{0.0f, 1.0f};
        f.lookDegrees = Vec{45.0f, 20.0f};
        f.held.set(index(Action::Walk));
        const WalkStepOutput frameOut = controller.step(f, 0.05f, flatTerrain);
        WC_REQUIRE(frameOut.step.moved);
        WC_REQUIRE(controller.state().stance == pp::GroundStance::Sprinting);
        WC_REQUIRE_NEAR(controller.yaw(), 45.0 * kDegToRad, 1e-5);
        WC_REQUIRE_NEAR(controller.pitch(), 20.0 * kDegToRad, 1e-5);
    }

    // 3. Steep slope, water shoreline, and boundary margin + diagonal axis slide.
    {
        const double slope60 = std::tan(60.0 * kDegToRad);
        const auto ramp60 = [=](float /*x*/, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = static_cast<float>(static_cast<double>(z) * slope60);
            return s;
        };
        WalkController slopeCtrl{};
        WC_REQUIRE(slopeCtrl.place(ramp60) == pp::GroundRejectReason::None);
        WalkKeyboardInput fwd{};
        fwd.forward = true;
        const WalkStepOutput slopeOut = slopeCtrl.step(fwd, 0.1f, ramp60);
        WC_REQUIRE(slopeOut.step.blocked && !slopeOut.step.moved);
        WC_REQUIRE(slopeOut.step.rejectReason == pp::GroundRejectReason::SteepSlope);

        const auto beach = [](float /*x*/, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = static_cast<float>(1.0 - 0.5 * static_cast<double>(z));
            s.hasWater = true;
            s.waterY = 0.0f;
            return s;
        };
        WalkController waterCtrl{};
        WC_REQUIRE(waterCtrl.place(0.0f, 0.0f, 0.0f, 0.0f, beach) ==
                   pp::GroundRejectReason::None);
        bool hitWater = false;
        for (int i = 0; i < 10; ++i) {
            const WalkStepOutput r = waterCtrl.step(fwd, 0.1f, beach);
            if (r.step.blocked) {
                WC_REQUIRE(r.step.rejectReason == pp::GroundRejectReason::Water);
                hitWater = true;
                break;
            }
        }
        WC_REQUIRE(hitWater);
        WC_REQUIRE(waterCtrl.state().z <= 2.0f + 1e-5f);

        WalkControllerConfig boundCfg{};
        boundCfg.ground.bounds = pp::GroundWalkBounds{true, 0.0f, 10.0f, 0.0f, 10.0f, 1.0f};
        boundCfg.ground.allowAxisSlide = true;
        WalkController boundCtrl(boundCfg);
        WC_REQUIRE(boundCtrl.place(8.8f, 5.0f, 0.0f, 0.0f, flatTerrain) ==
                   pp::GroundRejectReason::None);
        WalkKeyboardInput diag{};
        diag.forward = true;
        diag.right = true;
        const WalkStepOutput slideOut = boundCtrl.step(diag, 0.1f, flatTerrain);
        WC_REQUIRE(slideOut.step.blocked);
        WC_REQUIRE(slideOut.step.slid);
        WC_REQUIRE(slideOut.step.moved);
        WC_REQUIRE(slideOut.step.rejectReason == pp::GroundRejectReason::OutOfBounds);
        WC_REQUIRE(boundCtrl.state().x <= 9.0f + 1e-5f);
        WC_REQUIRE(boundCtrl.state().z > 5.0f);
    }
}

void testCameraPoseMatricesAndProjection() {
    pp::PerspectiveParams persp{};
    persp.verticalFovRadians = static_cast<float>(60.0 * kDegToRad);
    persp.aspectRatio = 16.0f / 9.0f;
    persp.nearPlane = 0.1f;
    persp.farPlane = 1000.0f;
    persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    struct AngleCase {
        double yawDeg;
        double pitchDeg;
    };
    const std::array<AngleCase, 5> cases = {{
        {0.0, 0.0},
        {35.0, 38.0},
        {-120.0, -45.0},
        {179.5, 65.0},
        {-179.5, -75.0},
    }};

    for (const auto& c : cases) {
        WalkController controller{};
        WC_REQUIRE(controller.place(3.5f,
                                    -7.25f,
                                    static_cast<float>(c.yawDeg * kDegToRad),
                                    static_cast<float>(c.pitchDeg * kDegToRad),
                                    [](float x, float z) {
                                        pp::GroundSample s{};
                                        s.valid = true;
                                        s.groundY = 4.0f + 0.05f * x - 0.05f * z;
                                        return s;
                                    }) == pp::GroundRejectReason::None);

        const WalkCameraState cam = controller.cameraState();
        requireValidCameraState(cam);

        const pp::FlyPose fp = controller.flyPose();
        WC_REQUIRE_NEAR(fp.x, cam.eye.x, 1e-6);
        WC_REQUIRE_NEAR(fp.y, cam.eye.y, 1e-6);
        WC_REQUIRE_NEAR(fp.z, cam.eye.z, 1e-6);
        WC_REQUIRE_NEAR(fp.yaw, cam.yaw, 1e-6);
        WC_REQUIRE_NEAR(fp.pitch, cam.pitch, 1e-6);

        const pp::CameraPose pose = controller.cameraPose();
        const pp::CameraMatrices mats = pp::buildCameraMatrices(pose, persp);
        WC_REQUIRE_NEAR(mats.basis.right.x, cam.right.x, 1e-5);
        WC_REQUIRE_NEAR(mats.basis.right.y, cam.right.y, 1e-5);
        WC_REQUIRE_NEAR(mats.basis.right.z, cam.right.z, 1e-5);
        WC_REQUIRE_NEAR(mats.basis.up.x, cam.up.x, 1e-5);
        WC_REQUIRE_NEAR(mats.basis.up.y, cam.up.y, 1e-5);
        WC_REQUIRE_NEAR(mats.basis.up.z, cam.up.z, 1e-5);
        WC_REQUIRE_NEAR(mats.basis.forward.x, cam.forward.x, 1e-5);
        WC_REQUIRE_NEAR(mats.basis.forward.y, cam.forward.y, 1e-5);
        WC_REQUIRE_NEAR(mats.basis.forward.z, cam.forward.z, 1e-5);

        // Point directly ahead projects to NDC center (0, 0) within D3D LH clip volume.
        const pp::Point ahead{
            cam.eye.x + 10.0f * cam.forward.x,
            cam.eye.y + 10.0f * cam.forward.y,
            cam.eye.z + 10.0f * cam.forward.z,
        };
        const pp::ClipPoint clipAhead = pp::transformToClip(ahead, mats.viewProjection);
        WC_REQUIRE(pp::isInsideClipVolume(clipAhead));
        const pp::Point ndcAhead = pp::perspectiveDivide(clipAhead);
        WC_REQUIRE_NEAR(ndcAhead.x, 0.0, 1e-4);
        WC_REQUIRE_NEAR(ndcAhead.y, 0.0, 1e-4);
        WC_REQUIRE(ndcAhead.z > 0.0f && ndcAhead.z < 1.0f);

        // Point shifted +right projects to +X NDC; shifted +up projects to +Y NDC.
        const pp::Point aheadRight{
            ahead.x + 2.0f * cam.right.x,
            ahead.y + 2.0f * cam.right.y,
            ahead.z + 2.0f * cam.right.z,
        };
        const pp::Point ndcRight =
            pp::perspectiveDivide(pp::transformToClip(aheadRight, mats.viewProjection));
        WC_REQUIRE(ndcRight.x > 0.1f);
        WC_REQUIRE_NEAR(ndcRight.y, 0.0, 1e-4);

        const pp::Point aheadUp{
            ahead.x + 2.0f * cam.up.x,
            ahead.y + 2.0f * cam.up.y,
            ahead.z + 2.0f * cam.up.z,
        };
        const pp::Point ndcUp =
            pp::perspectiveDivide(pp::transformToClip(aheadUp, mats.viewProjection));
        WC_REQUIRE_NEAR(ndcUp.x, 0.0, 1e-4);
        WC_REQUIRE(ndcUp.y > 0.1f);
    }
}

void testNonFiniteSafetyAndDeterministicCombinedScenario() {
    // 1. Non-finite inputs and corrupted state remain finite and safe for cameraPose().
    {
        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float posInf = std::numeric_limits<float>::infinity();
        const float maxF = (std::numeric_limits<float>::max)();

        WalkController controller{};
        controller.place(flatTerrain);

        WalkRawInput bad{};
        bad.keyboard.mouseDelta = Vec{qnan, posInf};
        bad.controller.connected = true;
        bad.controller.leftStick = Vec{maxF, qnan};
        bad.controller.rightStick = Vec{-posInf, maxF};
        const WalkStepOutput out = controller.step(bad, qnan, flatTerrain);
        requireValidCameraState(out.camera);

        controller.mutableState().x = qnan;
        controller.mutableState().eyeY = posInf;
        controller.mutableState().yaw = qnan;
        controller.mutableState().pitch = -posInf;
        const WalkCameraState recoveredCam = controller.cameraState();
        requireValidCameraState(recoveredCam);
        const pp::CameraBasis basis = pp::computeCameraBasis(controller.cameraPose());
        requireFiniteOnly(basis.forward);
        requireFiniteOnly(basis.right);
        requireFiniteOnly(basis.up);
    }

    // 2. Stateless stepWalk matches stateful WalkController::step bit-for-bit in hold mode.
    {
        const auto gentleTerrain = [](float x, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = static_cast<float>(0.8 * std::sin(0.2 * static_cast<double>(x)) +
                                           0.6 * std::cos(0.2 * static_cast<double>(z)));
            return s;
        };

        WalkControllerConfig cfg{};
        cfg.ground.bounds = pp::GroundWalkBounds{true, -12.0f, 12.0f, -12.0f, 12.0f, 0.5f};

        WalkController stateful(cfg);
        WC_REQUIRE(stateful.place(0.0f, 0.0f, 0.2f, -0.1f, gentleTerrain) ==
                   pp::GroundRejectReason::None);

        pp::GroundWalkState statelessState{};
        statelessState.yaw = 0.2f;
        statelessState.pitch = -0.1f;
        WC_REQUIRE(pp::placeGroundWalk(statelessState, gentleTerrain, cfg.ground) ==
                   pp::GroundRejectReason::None);

        for (int tick = 0; tick < 60; ++tick) {
            WalkRawInput raw{};
            raw.focused = (tick != 25);
            raw.keyboard.forward = (tick % 6 < 4);
            raw.keyboard.right = (tick % 5 == 0);
            raw.keyboard.sprint = (tick >= 10 && tick < 30);
            raw.keyboard.crouch = (tick >= 20 && tick < 40);
            raw.keyboard.mouseDelta = Vec{(tick % 3 == 0) ? 14.0f : -6.0f,
                                          (tick % 4 == 0) ? 8.0f : -4.0f};
            raw.controller.connected = true;
            raw.controller.leftStick = Vec{0.5f, 0.7f};
            raw.controller.rightStick = Vec{-0.4f, 0.6f};

            const WalkStepOutput a = stateful.step(raw, 0.033f, gentleTerrain);
            const WalkStepOutput b = stepWalk(statelessState, raw, 0.033f, gentleTerrain, cfg);

            WC_REQUIRE(stateful.state().x == statelessState.x);
            WC_REQUIRE(stateful.state().groundY == statelessState.groundY);
            WC_REQUIRE(stateful.state().z == statelessState.z);
            WC_REQUIRE(stateful.state().yaw == statelessState.yaw);
            WC_REQUIRE(stateful.state().pitch == statelessState.pitch);
            WC_REQUIRE(stateful.state().eyeOffset == statelessState.eyeOffset);
            WC_REQUIRE(stateful.state().eyeY == statelessState.eyeY);
            WC_REQUIRE(stateful.state().stance == statelessState.stance);
            WC_REQUIRE(a.camera.eye.x == b.camera.eye.x);
            WC_REQUIRE(a.camera.eye.y == b.camera.eye.y);
            WC_REQUIRE(a.camera.eye.z == b.camera.eye.z);
            WC_REQUIRE(a.camera.yaw == b.camera.yaw);
            WC_REQUIRE(a.camera.pitch == b.camera.pitch);
        }
    }

    // 3. Deterministic combined 240-tick multi-phase scenario across hills, cliff, water, and bounds.
    {
        const auto worldTerrain = [](float x, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            const double xd = static_cast<double>(x);
            const double zd = static_cast<double>(z);
            double h = 1.0 * std::sin(0.12 * xd) + 0.8 * std::cos(0.12 * zd);
            if (xd >= 18.0) {
                h += 10.0; // sheer cliff ridge
            }
            s.groundY = static_cast<float>(h);
            s.hasWater = true;
            s.waterY = -0.85f;
            return s;
        };

        WalkControllerConfig cfg{};
        cfg.input.toggleCrouch = true;
        cfg.input.toggleSprint = true;
        cfg.ground.bounds = pp::GroundWalkBounds{true, -25.0f, 25.0f, -25.0f, 25.0f, 1.0f};
        cfg.ground.maxSubstepDistance = 0.25f;
        cfg.ground.allowAxisSlide = true;

        struct RunSummary {
            pp::GroundWalkState finalState{};
            WalkCameraState finalCamera{};
            std::uint32_t movedTicks = 0u;
            std::uint32_t blockedTicks = 0u;
            std::uint32_t crouchedTicks = 0u;
            std::uint32_t sprintedTicks = 0u;
            double totalHorizontalDist = 0.0;
        };

        auto runCombined = [&]() -> RunSummary {
            WalkController controller(cfg);
            WC_REQUIRE(controller.place(0.0f, 0.0f, 0.0f, 0.0f, worldTerrain) ==
                       pp::GroundRejectReason::None);

            RunSummary summary{};
            for (int tick = 0; tick < 240; ++tick) {
                WalkRawInput raw{};
                raw.focused = !(tick >= 100 && tick < 105);

                if (tick < 50) {
                    // Phase 1: Keyboard WASD + mouse look + toggle sprint.
                    raw.keyboard.forward = true;
                    raw.keyboard.right = (tick % 10 < 4);
                    raw.keyboard.sprint = (tick == 5);
                    raw.keyboard.mouseDelta = Vec{12.0f, (tick % 8 < 4) ? 6.0f : -4.0f};
                } else if (tick < 100) {
                    // Phase 2: Toggle crouch (clears sprint) + diagonal WASD + mouse look.
                    raw.keyboard.forward = true;
                    raw.keyboard.left = (tick % 7 < 3);
                    raw.keyboard.crouch = (tick == 50);
                    raw.keyboard.sprint = (tick == 65); // ignored while crouched
                    raw.keyboard.mouseDelta = Vec{-15.0f, 5.0f};
                } else if (tick < 120) {
                    // Phase 3: Focus loss (100..104) then recovery forward walk.
                    raw.keyboard.forward = true;
                    raw.keyboard.mouseDelta = Vec{10.0f, -5.0f};
                } else if (tick < 180) {
                    // Phase 4: Pure twin-stick controller movement and look.
                    raw.controller.connected = true;
                    raw.controller.leftStick = Vec{0.75f, 0.55f};
                    raw.controller.rightStick = Vec{(tick % 20 < 10) ? 0.6f : -0.4f, 0.35f};
                    raw.controller.sprint = (tick == 125);
                    raw.controller.crouch = (tick == 155);
                } else {
                    // Phase 5: Hybrid stick movement + mouse look toward ridge/water/bounds.
                    raw.controller.connected = true;
                    raw.controller.leftStick = Vec{0.9f, 0.4f};
                    raw.keyboard.mouseDelta = Vec{8.0f, -3.0f};
                }

                const WalkStepOutput out = controller.step(raw, 0.033f, worldTerrain);
                requireValidCameraState(out.camera);
                WC_REQUIRE(pp::isInsideGroundWalkBounds(
                    controller.state().x, controller.state().z, cfg.ground.bounds));
                // Verify CameraPose remains valid for Native/core/camera.cpp every tick.
                const pp::CameraBasis camBasis = pp::computeCameraBasis(controller.cameraPose());
                requireFiniteOnly(camBasis.forward);

                if (out.step.moved) {
                    ++summary.movedTicks;
                }
                if (out.step.blocked) {
                    ++summary.blockedTicks;
                }
                if (controller.state().stance == pp::GroundStance::Crouching) {
                    ++summary.crouchedTicks;
                }
                if (controller.state().stance == pp::GroundStance::Sprinting) {
                    ++summary.sprintedTicks;
                }
                summary.totalHorizontalDist += static_cast<double>(out.step.horizontalDistance);
            }

            summary.finalState = controller.state();
            summary.finalCamera = controller.cameraState();
            return summary;
        };

        const RunSummary runA = runCombined();
        const RunSummary runB = runCombined();

        WC_REQUIRE(runA.movedTicks > 100u);
        WC_REQUIRE(runA.crouchedTicks > 40u);
        WC_REQUIRE(runA.sprintedTicks > 40u);
        WC_REQUIRE(runA.totalHorizontalDist > 20.0);

        // Exact bit-for-bit determinism across repeated runs.
        WC_REQUIRE(runA.movedTicks == runB.movedTicks);
        WC_REQUIRE(runA.blockedTicks == runB.blockedTicks);
        WC_REQUIRE(runA.crouchedTicks == runB.crouchedTicks);
        WC_REQUIRE(runA.sprintedTicks == runB.sprintedTicks);
        WC_REQUIRE(runA.totalHorizontalDist == runB.totalHorizontalDist);

        WC_REQUIRE(runA.finalState.x == runB.finalState.x);
        WC_REQUIRE(runA.finalState.groundY == runB.finalState.groundY);
        WC_REQUIRE(runA.finalState.z == runB.finalState.z);
        WC_REQUIRE(runA.finalState.yaw == runB.finalState.yaw);
        WC_REQUIRE(runA.finalState.pitch == runB.finalState.pitch);
        WC_REQUIRE(runA.finalState.eyeOffset == runB.finalState.eyeOffset);
        WC_REQUIRE(runA.finalState.eyeY == runB.finalState.eyeY);
        WC_REQUIRE(runA.finalState.stance == runB.finalState.stance);
        WC_REQUIRE(runA.finalState.grounded == runB.finalState.grounded);

        WC_REQUIRE(runA.finalCamera.eye.x == runB.finalCamera.eye.x);
        WC_REQUIRE(runA.finalCamera.eye.y == runB.finalCamera.eye.y);
        WC_REQUIRE(runA.finalCamera.eye.z == runB.finalCamera.eye.z);
        WC_REQUIRE(runA.finalCamera.yaw == runB.finalCamera.yaw);
        WC_REQUIRE(runA.finalCamera.pitch == runB.finalCamera.pitch);
        WC_REQUIRE(runA.finalCamera.forward.x == runB.finalCamera.forward.x);
        WC_REQUIRE(runA.finalCamera.forward.y == runB.finalCamera.forward.y);
        WC_REQUIRE(runA.finalCamera.forward.z == runB.finalCamera.forward.z);
        WC_REQUIRE(runA.finalCamera.right.x == runB.finalCamera.right.x);
        WC_REQUIRE(runA.finalCamera.right.y == runB.finalCamera.right.y);
        WC_REQUIRE(runA.finalCamera.right.z == runB.finalCamera.right.z);
        WC_REQUIRE(runA.finalCamera.up.x == runB.finalCamera.up.x);
        WC_REQUIRE(runA.finalCamera.up.y == runB.finalCamera.up.y);
        WC_REQUIRE(runA.finalCamera.up.z == runB.finalCamera.up.z);
    }
}

} // namespace

int main() {
    try {
        testApiContractsAndConversions();
        testLookSignConventionsYawWrapAndPitchClamp();
        testKeyboardControllerMovementAndTerrainFollowing();
        testStanceTogglesEyeHeightAndFocusLoss();
        testSampleFrameAndTerrainObstacles();
        testCameraPoseMatricesAndProjection();
        testNonFiniteSafetyAndDeterministicCombinedScenario();
        std::cout << "walk_controller_tests: all integrated synthetic checks passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "walk_controller_tests FAILED: " << ex.what() << '\n';
        return 1;
    }
}
