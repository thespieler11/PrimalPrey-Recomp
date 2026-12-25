#include "core/ground_walk.hpp"
#include "core/camera.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHalfPi = 0.5 * kPi;
constexpr double kSqrt2 = 1.41421356237309504880;
constexpr double kDegToRad = kPi / 180.0;

// C++17 API contract checks.
static_assert(std::is_aggregate_v<pp::GroundSample>, "pp::GroundSample must be an aggregate");
static_assert(std::is_aggregate_v<pp::GroundWalkBounds>, "pp::GroundWalkBounds must be an aggregate");
static_assert(std::is_aggregate_v<pp::GroundWalkInput>, "pp::GroundWalkInput must be an aggregate");
static_assert(std::is_aggregate_v<pp::GroundWalkConfig>, "pp::GroundWalkConfig must be an aggregate");
static_assert(std::is_aggregate_v<pp::GroundWalkState>, "pp::GroundWalkState must be an aggregate");
static_assert(std::is_aggregate_v<pp::GroundStepResult>, "pp::GroundStepResult must be an aggregate");

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void requireCheck(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("ground_walk test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("ground_walk near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tol));
    }
}

#define PP_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define PP_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)

void requireFiniteState(const pp::GroundWalkState& s) {
    PP_REQUIRE(std::isfinite(s.x));
    PP_REQUIRE(std::isfinite(s.groundY));
    PP_REQUIRE(std::isfinite(s.z));
    PP_REQUIRE(std::isfinite(s.yaw));
    PP_REQUIRE(std::isfinite(s.pitch));
    PP_REQUIRE(std::isfinite(s.eyeOffset));
    PP_REQUIRE(std::isfinite(s.eyeY));
}

pp::GroundSample flatTerrain(float /*x*/, float /*z*/) noexcept {
    pp::GroundSample s{};
    s.valid = true;
    s.groundY = 0.0f;
    return s;
}

pp::GroundSample elevatedFlatTerrain(float altitude) noexcept {
    pp::GroundSample s{};
    s.valid = true;
    s.groundY = altitude;
    return s;
}

// Deterministic synthetic bilinear grid heightfield for reusable terrain testing.
struct SyntheticHeightfield {
    std::size_t width = 0u;
    std::size_t depth = 0u;
    float originX = 0.0f;
    float originZ = 0.0f;
    float cellSize = 1.0f;
    bool hasWaterPlane = false;
    float waterY = 0.0f;
    std::vector<float> heights; // row-major: iz * width + ix

    pp::GroundSample operator()(float x, float z) const noexcept {
        pp::GroundSample out{};
        if (width < 2u || depth < 2u || !(cellSize > 0.0f) || heights.size() != width * depth) {
            return out;
        }
        const double gx = (static_cast<double>(x) - static_cast<double>(originX)) /
                          static_cast<double>(cellSize);
        const double gz = (static_cast<double>(z) - static_cast<double>(originZ)) /
                          static_cast<double>(cellSize);
        const double maxGx = static_cast<double>(width - 1u);
        const double maxGz = static_cast<double>(depth - 1u);
        if (gx < 0.0 || gx > maxGx || gz < 0.0 || gz > maxGz) {
            return out;
        }

        const std::size_t ix0 = static_cast<std::size_t>(gx >= maxGx ? (width - 2u) : gx);
        const std::size_t iz0 = static_cast<std::size_t>(gz >= maxGz ? (depth - 2u) : gz);
        const std::size_t ix1 = ix0 + 1u;
        const std::size_t iz1 = iz0 + 1u;

        const double tx = gx - static_cast<double>(ix0);
        const double tz = gz - static_cast<double>(iz0);

        const double h00 = static_cast<double>(heights[iz0 * width + ix0]);
        const double h10 = static_cast<double>(heights[iz0 * width + ix1]);
        const double h01 = static_cast<double>(heights[iz1 * width + ix0]);
        const double h11 = static_cast<double>(heights[iz1 * width + ix1]);

        const double hx0 = h00 + (h10 - h00) * tx;
        const double hx1 = h01 + (h11 - h01) * tx;
        const double h = hx0 + (hx1 - hx0) * tz;

        const double dhdx = (((h10 - h00) * (1.0 - tz)) + ((h11 - h01) * tz)) /
                            static_cast<double>(cellSize);
        const double dhdz = (((h01 - h00) * (1.0 - tx)) + ((h11 - h10) * tx)) /
                            static_cast<double>(cellSize);

        out.valid = true;
        out.groundY = static_cast<float>(h);
        out.hasWater = hasWaterPlane;
        out.waterY = waterY;
        out.hasNormal = true;
        out.normal = pp::Point{
            static_cast<float>(-dhdx),
            1.0f,
            static_cast<float>(-dhdz),
        };
        return out;
    }
};

void testApiContractsAndDefaults() {
    const pp::GroundWalkState state{};
    PP_REQUIRE(state.x == 0.0f);
    PP_REQUIRE(state.groundY == 0.0f);
    PP_REQUIRE(state.z == 0.0f);
    PP_REQUIRE(state.yaw == 0.0f);
    PP_REQUIRE(state.pitch == 0.0f);
    PP_REQUIRE_NEAR(state.eyeOffset, pp::kDefaultStandEyeHeight, 1e-6);
    PP_REQUIRE_NEAR(state.eyeY, pp::kDefaultStandEyeHeight, 1e-6);
    PP_REQUIRE(state.stance == pp::GroundStance::Standing);
    PP_REQUIRE(!state.grounded);

    const pp::GroundWalkInput input{};
    PP_REQUIRE(input.forward == 0.0f);
    PP_REQUIRE(input.right == 0.0f);
    PP_REQUIRE(input.mouseX == 0.0f);
    PP_REQUIRE(input.mouseY == 0.0f);
    PP_REQUIRE(!input.sprint);
    PP_REQUIRE(!input.crouch);

    const pp::GroundWalkConfig cfg{};
    PP_REQUIRE(cfg.walkSpeed > 0.0f);
    PP_REQUIRE(cfg.crouchSpeedMultiplier > 0.0f && cfg.crouchSpeedMultiplier < 1.0f);
    PP_REQUIRE(cfg.sprintSpeedMultiplier > 1.0f);
    PP_REQUIRE(cfg.standEyeHeight > cfg.crouchEyeHeight);
    PP_REQUIRE(cfg.maxSubstepDistance > 0.0f);
    PP_REQUIRE(cfg.maxSubsteps > 0u);
    PP_REQUIRE(!cfg.bounds.enabled);

    const pp::Point fwd0 = pp::groundWalkHorizontalForward(0.0f);
    const pp::Point right0 = pp::groundWalkHorizontalRight(0.0f);
    PP_REQUIRE_NEAR(fwd0.x, 0.0, 1e-6);
    PP_REQUIRE_NEAR(fwd0.y, 0.0, 1e-6);
    PP_REQUIRE_NEAR(fwd0.z, 1.0, 1e-6);
    PP_REQUIRE_NEAR(right0.x, 1.0, 1e-6);
    PP_REQUIRE_NEAR(right0.y, 0.0, 1e-6);
    PP_REQUIRE_NEAR(right0.z, 0.0, 1e-6);
}

void testPlacementAndLazyGrounding() {
    const auto mesaTerrain = [](float x, float z) -> pp::GroundSample {
        if (x < -10.0f || x > 10.0f || z < -10.0f || z > 10.0f) {
            return pp::GroundSample{}; // invalid outside coverage
        }
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = 12.5f;
        return s;
    };

    // Valid standing placement snaps groundY and eyeY.
    {
        pp::GroundWalkState s{};
        s.x = 2.0f;
        s.z = -3.0f;
        const pp::GroundRejectReason r = pp::placeGroundWalk(s, mesaTerrain);
        PP_REQUIRE(r == pp::GroundRejectReason::None);
        PP_REQUIRE(s.grounded);
        PP_REQUIRE(s.stance == pp::GroundStance::Standing);
        PP_REQUIRE_NEAR(s.groundY, 12.5, 1e-6);
        PP_REQUIRE_NEAR(s.eyeOffset, pp::kDefaultStandEyeHeight, 1e-6);
        PP_REQUIRE_NEAR(s.eyeY, 12.5 + static_cast<double>(pp::kDefaultStandEyeHeight), 1e-5);
    }

    // Crouched placement starts at crouchEyeHeight.
    {
        pp::GroundWalkState s{};
        s.x = 1.0f;
        s.z = 1.0f;
        s.stance = pp::GroundStance::Crouching;
        const pp::GroundRejectReason r = pp::placeGroundWalk(s, mesaTerrain);
        PP_REQUIRE(r == pp::GroundRejectReason::None);
        PP_REQUIRE(s.grounded);
        PP_REQUIRE(s.stance == pp::GroundStance::Crouching);
        PP_REQUIRE_NEAR(s.eyeOffset, pp::kDefaultCrouchEyeHeight, 1e-6);
        PP_REQUIRE_NEAR(s.eyeY, 12.5 + static_cast<double>(pp::kDefaultCrouchEyeHeight), 1e-5);
    }

    // Placement rejects invalid terrain, out-of-bounds, water, and steep normal.
    {
        pp::GroundWalkState s{};
        s.x = 25.0f;
        s.z = 0.0f;
        PP_REQUIRE(pp::placeGroundWalk(s, mesaTerrain) == pp::GroundRejectReason::InvalidTerrain);
        PP_REQUIRE(!s.grounded);

        pp::GroundWalkConfig cfg{};
        cfg.bounds = pp::GroundWalkBounds{true, 0.0f, 5.0f, 0.0f, 5.0f, 0.5f};
        s.x = 0.2f; // inside [0, 5] but outside margin inset [0.5, 4.5]
        s.z = 2.0f;
        PP_REQUIRE(pp::placeGroundWalk(s, flatTerrain, cfg) == pp::GroundRejectReason::OutOfBounds);
        PP_REQUIRE(!s.grounded);

        const auto waterSampler = [](float, float) {
            pp::GroundSample ws{};
            ws.valid = true;
            ws.groundY = 1.0f;
            ws.hasWater = true;
            ws.waterY = 2.0f;
            return ws;
        };
        s.x = 2.0f;
        s.z = 2.0f;
        PP_REQUIRE(pp::placeGroundWalk(s, waterSampler, cfg) == pp::GroundRejectReason::Water);
        PP_REQUIRE(!s.grounded);

        const auto cliffNormalSampler = [](float, float) {
            pp::GroundSample ns{};
            ns.valid = true;
            ns.groundY = 0.0f;
            ns.hasNormal = true;
            // 60 degree tilt: normal = (sin 60, cos 60, 0)
            ns.normal = pp::Point{0.8660254f, 0.5f, 0.0f};
            return ns;
        };
        PP_REQUIRE(pp::placeGroundWalk(s, cliffNormalSampler, cfg) == pp::GroundRejectReason::SteepSlope);
        PP_REQUIRE(!s.grounded);
    }

    // Lazy grounding on first stepGroundWalk when grounded == false.
    {
        pp::GroundWalkState s{};
        s.x = 0.0f;
        s.z = 0.0f;
        PP_REQUIRE(!s.grounded);
        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        const pp::GroundStepResult res = pp::stepGroundWalk(
            s, in, 0.05f, [](float, float) { return elevatedFlatTerrain(4.25f); });
        PP_REQUIRE(s.grounded);
        PP_REQUIRE(res.moved);
        PP_REQUIRE(!res.blocked);
        PP_REQUIRE_NEAR(s.groundY, 4.25, 1e-6);
        PP_REQUIRE_NEAR(s.eyeY, 4.25 + static_cast<double>(pp::kDefaultStandEyeHeight), 1e-5);
        PP_REQUIRE_NEAR(s.z, static_cast<double>(pp::kDefaultGroundWalkSpeed) * 0.05, 1e-5);
    }
}

void testNormalizedYawMovementAndPitchIndependence() {
    constexpr float dt = 0.05f;
    const double stepDist = static_cast<double>(pp::kDefaultGroundWalkSpeed) * static_cast<double>(dt);

    // Cardinal directions at yaw = 0: W -> +Z, S -> -Z, D -> +X, A -> -X.
    {
        pp::GroundWalkState s{};
        pp::placeGroundWalk(s, flatTerrain);
        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        const pp::GroundStepResult r = pp::stepGroundWalk(s, in, dt, flatTerrain);
        PP_REQUIRE(r.moved && !r.blocked);
        PP_REQUIRE_NEAR(s.x, 0.0, 1e-6);
        PP_REQUIRE_NEAR(s.z, stepDist, 1e-5);
        PP_REQUIRE_NEAR(r.horizontalDistance, stepDist, 1e-5);
    }
    {
        pp::GroundWalkState s{};
        pp::placeGroundWalk(s, flatTerrain);
        pp::GroundWalkInput in{};
        in.forward = -1.0f;
        pp::stepGroundWalk(s, in, dt, flatTerrain);
        PP_REQUIRE_NEAR(s.x, 0.0, 1e-6);
        PP_REQUIRE_NEAR(s.z, -stepDist, 1e-5);
    }
    {
        pp::GroundWalkState s{};
        pp::placeGroundWalk(s, flatTerrain);
        pp::GroundWalkInput in{};
        in.right = 1.0f;
        pp::stepGroundWalk(s, in, dt, flatTerrain);
        PP_REQUIRE_NEAR(s.x, stepDist, 1e-5);
        PP_REQUIRE_NEAR(s.z, 0.0, 1e-6);
    }
    {
        pp::GroundWalkState s{};
        pp::placeGroundWalk(s, flatTerrain);
        pp::GroundWalkInput in{};
        in.right = -1.0f;
        pp::stepGroundWalk(s, in, dt, flatTerrain);
        PP_REQUIRE_NEAR(s.x, -stepDist, 1e-5);
        PP_REQUIRE_NEAR(s.z, 0.0, 1e-6);
    }

    // Yaw rotation parity with Native/core/free_fly.hpp:
    //   yaw = +pi/2: forward -> +X, right -> -Z
    //   yaw = -pi/2: forward -> -X, right -> +Z
    //   yaw =  pi:   forward -> -Z, right -> -X
    {
        pp::GroundWalkState s{};
        s.yaw = static_cast<float>(kHalfPi);
        pp::placeGroundWalk(s, flatTerrain);
        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        pp::stepGroundWalk(s, in, dt, flatTerrain);
        PP_REQUIRE_NEAR(s.x, stepDist, 1e-5);
        PP_REQUIRE_NEAR(s.z, 0.0, 1e-5);

        s = pp::GroundWalkState{};
        s.yaw = static_cast<float>(kHalfPi);
        pp::placeGroundWalk(s, flatTerrain);
        in = pp::GroundWalkInput{};
        in.right = 1.0f;
        pp::stepGroundWalk(s, in, dt, flatTerrain);
        PP_REQUIRE_NEAR(s.x, 0.0, 1e-5);
        PP_REQUIRE_NEAR(s.z, -stepDist, 1e-5);
    }
    {
        pp::GroundWalkState s{};
        s.yaw = static_cast<float>(-kHalfPi);
        pp::placeGroundWalk(s, flatTerrain);
        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        pp::stepGroundWalk(s, in, dt, flatTerrain);
        PP_REQUIRE_NEAR(s.x, -stepDist, 1e-5);
        PP_REQUIRE_NEAR(s.z, 0.0, 1e-5);
    }
    {
        pp::GroundWalkState s{};
        s.yaw = static_cast<float>(kPi);
        pp::placeGroundWalk(s, flatTerrain);
        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        pp::stepGroundWalk(s, in, dt, flatTerrain);
        PP_REQUIRE_NEAR(s.x, 0.0, 1e-5);
        PP_REQUIRE_NEAR(s.z, -stepDist, 1e-5);
    }

    // Extreme pitch MUST NOT slow down or alter horizontal yaw movement.
    {
        pp::GroundWalkState ref{};
        ref.yaw = 0.73f;
        ref.pitch = 0.0f;
        pp::placeGroundWalk(ref, flatTerrain);

        pp::GroundWalkState upPitch = ref;
        upPitch.pitch = 1.45f;
        pp::GroundWalkState downPitch = ref;
        downPitch.pitch = -1.45f;

        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        in.right = -0.5f;

        pp::stepGroundWalk(ref, in, dt, flatTerrain);
        pp::stepGroundWalk(upPitch, in, dt, flatTerrain);
        pp::stepGroundWalk(downPitch, in, dt, flatTerrain);

        PP_REQUIRE_NEAR(upPitch.x, ref.x, 1e-6);
        PP_REQUIRE_NEAR(upPitch.z, ref.z, 1e-6);
        PP_REQUIRE_NEAR(downPitch.x, ref.x, 1e-6);
        PP_REQUIRE_NEAR(downPitch.z, ref.z, 1e-6);
        PP_REQUIRE_NEAR(std::hypot(ref.x, ref.z), stepDist, 1e-5);
    }

    // Diagonal normalization, sub-unit analog preservation, and over-unit clamping.
    {
        pp::GroundWalkState diag{};
        pp::placeGroundWalk(diag, flatTerrain);
        pp::GroundWalkInput inDiag{};
        inDiag.forward = 1.0f;
        inDiag.right = 1.0f;
        const pp::GroundStepResult rDiag = pp::stepGroundWalk(diag, inDiag, dt, flatTerrain);
        PP_REQUIRE_NEAR(diag.x, stepDist / kSqrt2, 1e-5);
        PP_REQUIRE_NEAR(diag.z, stepDist / kSqrt2, 1e-5);
        PP_REQUIRE_NEAR(rDiag.horizontalDistance, stepDist, 1e-5);

        pp::GroundWalkState analog{};
        pp::placeGroundWalk(analog, flatTerrain);
        pp::GroundWalkInput inAnalog{};
        inAnalog.forward = 0.3f;
        inAnalog.right = 0.4f;
        const pp::GroundStepResult rAnalog = pp::stepGroundWalk(analog, inAnalog, dt, flatTerrain);
        PP_REQUIRE_NEAR(analog.x, 0.4 * stepDist, 1e-5);
        PP_REQUIRE_NEAR(analog.z, 0.3 * stepDist, 1e-5);
        PP_REQUIRE_NEAR(rAnalog.horizontalDistance, 0.5 * stepDist, 1e-5);

        pp::GroundWalkState over{};
        pp::placeGroundWalk(over, flatTerrain);
        pp::GroundWalkInput inOver{};
        inOver.forward = 3.0f;
        inOver.right = 4.0f;
        const pp::GroundStepResult rOver = pp::stepGroundWalk(over, inOver, dt, flatTerrain);
        PP_REQUIRE_NEAR(over.x, 0.8 * stepDist, 1e-5);
        PP_REQUIRE_NEAR(over.z, 0.6 * stepDist, 1e-5);
        PP_REQUIRE_NEAR(rOver.horizontalDistance, stepDist, 1e-5);
    }
}

void testMouseLookWrapAndPitchClamp() {
    pp::GroundWalkState s{};
    pp::placeGroundWalk(s, flatTerrain);

    // Positive mouseX turns right (+yaw), positive mouseY looks down (-pitch), independent of dt.
    pp::GroundWalkInput look{};
    look.mouseX = 200.0f;
    look.mouseY = 100.0f;
    pp::stepGroundWalk(s, look, 0.0f, flatTerrain);
    PP_REQUIRE_NEAR(s.yaw, 200.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity), 1e-6);
    PP_REQUIRE_NEAR(s.pitch, -100.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity), 1e-6);

    // Crouch and sprint do NOT scale mouse look.
    pp::GroundWalkState sCrouch{};
    pp::GroundWalkState sSprint{};
    pp::placeGroundWalk(sCrouch, flatTerrain);
    pp::placeGroundWalk(sSprint, flatTerrain);
    look.crouch = true;
    pp::stepGroundWalk(sCrouch, look, 0.05f, flatTerrain);
    look.crouch = false;
    look.sprint = true;
    pp::stepGroundWalk(sSprint, look, 0.05f, flatTerrain);
    PP_REQUIRE_NEAR(sCrouch.yaw, s.yaw, 1e-6);
    PP_REQUIRE_NEAR(sCrouch.pitch, s.pitch, 1e-6);
    PP_REQUIRE_NEAR(sSprint.yaw, s.yaw, 1e-6);
    PP_REQUIRE_NEAR(sSprint.pitch, s.pitch, 1e-6);

    // Multi-revolution yaw wrap stays inside [-pi, +pi].
    pp::GroundWalkState spin{};
    pp::placeGroundWalk(spin, flatTerrain);
    const double oneRevMouse = (2.0 * kPi) / static_cast<double>(pp::kDefaultFlyMouseSensitivity);
    pp::GroundWalkInput spinIn{};
    spinIn.mouseX = static_cast<float>(3.0 * oneRevMouse + 80.0);
    pp::stepGroundWalk(spin, spinIn, 0.016f, flatTerrain);
    PP_REQUIRE(spin.yaw >= static_cast<float>(-kPi));
    PP_REQUIRE(spin.yaw <= static_cast<float>(kPi));
    PP_REQUIRE_NEAR(spin.yaw, 80.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity), 1e-4);

    // Extreme mouseY clamps pitch strictly inside (-pi/2, +pi/2) with immediate recovery.
    pp::GroundWalkState pitchState{};
    pp::placeGroundWalk(pitchState, flatTerrain);
    pp::GroundWalkInput hugeDown{};
    hugeDown.mouseY = 1.0e8f;
    pp::stepGroundWalk(pitchState, hugeDown, 0.016f, flatTerrain);
    PP_REQUIRE_NEAR(pitchState.pitch, -pp::kDefaultFlyMaxPitchRadians, 1e-6);
    PP_REQUIRE(pitchState.pitch > static_cast<float>(-kHalfPi));

    pp::GroundWalkInput backUp{};
    backUp.mouseY = -100.0f;
    pp::stepGroundWalk(pitchState, backUp, 0.016f, flatTerrain);
    PP_REQUIRE_NEAR(
        pitchState.pitch,
        -static_cast<double>(pp::kDefaultFlyMaxPitchRadians) +
            100.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity),
        1e-5);
}

void testSyntheticCurvedAndGridTerrainFollowing() {
    // 1. Smooth analytic rolling hills with analytical normals (max slope well under 45 deg).
    const auto hills = [](float x, float z) -> pp::GroundSample {
        const double xd = static_cast<double>(x);
        const double zd = static_cast<double>(z);
        const double h = 2.0 * std::sin(0.1 * xd) + 1.5 * std::cos(0.1 * zd);
        const double dhdx = 0.2 * std::cos(0.1 * xd);
        const double dhdz = -0.15 * std::sin(0.1 * zd);
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = static_cast<float>(h);
        s.hasNormal = true;
        s.normal = pp::Point{static_cast<float>(-dhdx), 1.0f, static_cast<float>(-dhdz)};
        return s;
    };

    pp::GroundWalkState state{};
    state.yaw = 0.52f;
    PP_REQUIRE(pp::placeGroundWalk(state, hills) == pp::GroundRejectReason::None);

    pp::GroundWalkInput in{};
    in.forward = 1.0f;
    for (int step = 0; step < 40; ++step) {
        const pp::GroundStepResult res = pp::stepGroundWalk(state, in, 0.05f, hills);
        PP_REQUIRE(res.moved);
        PP_REQUIRE(!res.blocked);
        const pp::GroundSample expected = hills(state.x, state.z);
        PP_REQUIRE_NEAR(state.groundY, expected.groundY, 1e-5);
        PP_REQUIRE_NEAR(state.eyeY,
                        static_cast<double>(state.groundY) + static_cast<double>(state.eyeOffset),
                        1e-5);
    }

    // 2. Deterministic bilinear grid heightfield (11x11 cells, gentle bowl + central hill).
    SyntheticHeightfield grid{};
    grid.width = 11u;
    grid.depth = 11u;
    grid.originX = 0.0f;
    grid.originZ = 0.0f;
    grid.cellSize = 2.0f;
    grid.heights.resize(grid.width * grid.depth);
    for (std::size_t iz = 0u; iz < grid.depth; ++iz) {
        for (std::size_t ix = 0u; ix < grid.width; ++ix) {
            const double x = static_cast<double>(ix) * 2.0;
            const double z = static_cast<double>(iz) * 2.0;
            const double dx = x - 10.0;
            const double dz = z - 10.0;
            grid.heights[iz * grid.width + ix] =
                static_cast<float>(3.0 * std::exp(-(dx * dx + dz * dz) / 36.0));
        }
    }

    pp::GroundWalkState gs{};
    gs.x = 2.0f;
    gs.z = 2.0f;
    gs.yaw = static_cast<float>(0.25 * kPi); // northeast toward hill summit (10, 10)
    PP_REQUIRE(pp::placeGroundWalk(gs, grid) == pp::GroundRejectReason::None);
    const float startY = gs.groundY;

    for (int i = 0; i < 30; ++i) {
        const pp::GroundStepResult res = pp::stepGroundWalk(gs, in, 0.05f, grid);
        PP_REQUIRE(res.moved && !res.blocked);
        const pp::GroundSample refSample = grid(gs.x, gs.z);
        PP_REQUIRE(refSample.valid);
        PP_REQUIRE_NEAR(gs.groundY, refSample.groundY, 1e-5);
    }
    PP_REQUIRE(gs.groundY > startY + 1.0f);
}

void testSlopeRejectionAndDownhillPolicy() {
    auto makeRamp = [](double angleDegrees, bool includeNormal) {
        const double slope = std::tan(angleDegrees * kDegToRad);
        const double nx = 0.0;
        const double ny = 1.0;
        const double nz = -slope;
        return [=](float /*x*/, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = static_cast<float>(static_cast<double>(z) * slope);
            s.hasNormal = includeNormal;
            if (includeNormal) {
                s.normal = pp::Point{static_cast<float>(nx), static_cast<float>(ny), static_cast<float>(nz)};
            }
            return s;
        };
    };

    // 30-degree ramp (< 45 deg): walkable uphill and downhill.
    {
        const auto ramp30 = makeRamp(30.0, false);
        pp::GroundWalkState s{};
        PP_REQUIRE(pp::placeGroundWalk(s, ramp30) == pp::GroundRejectReason::None);
        pp::GroundWalkInput up{};
        up.forward = 1.0f;
        const pp::GroundStepResult rUp = pp::stepGroundWalk(s, up, 0.1f, ramp30);
        PP_REQUIRE(rUp.moved && !rUp.blocked);
        PP_REQUIRE(s.z > 0.45f && s.groundY > 0.25f);

        pp::GroundWalkInput down{};
        down.forward = -1.0f;
        const pp::GroundStepResult rDown = pp::stepGroundWalk(s, down, 0.1f, ramp30);
        PP_REQUIRE(rDown.moved && !rDown.blocked);
        PP_REQUIRE_NEAR(s.z, 0.0, 1e-4);
        PP_REQUIRE_NEAR(s.groundY, 0.0, 1e-4);
    }

    // Exact 45-degree boundary ramp: accepted cleanly without float-rounding false rejection.
    {
        const auto ramp45 = makeRamp(45.0, true);
        pp::GroundWalkState s{};
        PP_REQUIRE(pp::placeGroundWalk(s, ramp45) == pp::GroundRejectReason::None);
        pp::GroundWalkInput up{};
        up.forward = 1.0f;
        const pp::GroundStepResult rUp = pp::stepGroundWalk(s, up, 0.1f, ramp45);
        PP_REQUIRE(rUp.moved && !rUp.blocked);
        PP_REQUIRE_NEAR(s.groundY, s.z, 1e-4);
    }

    // 60-degree ramp (> 45 deg): rejected uphill.
    {
        const auto ramp60 = makeRamp(60.0, false);
        pp::GroundWalkState s{};
        PP_REQUIRE(pp::placeGroundWalk(s, ramp60) == pp::GroundRejectReason::None);
        pp::GroundWalkInput up{};
        up.forward = 1.0f;
        const pp::GroundStepResult rUp = pp::stepGroundWalk(s, up, 0.1f, ramp60);
        PP_REQUIRE(!rUp.moved && rUp.blocked);
        PP_REQUIRE(rUp.rejectReason == pp::GroundRejectReason::SteepSlope);
        PP_REQUIRE_NEAR(s.z, 0.0, 1e-6);
        PP_REQUIRE_NEAR(s.groundY, 0.0, 1e-6);
    }

    // Steep downhill drop: rejected when rejectSteepDownhill=true, allowed when false.
    {
        const auto ramp60 = makeRamp(60.0, false);
        pp::GroundWalkState sBlock{};
        sBlock.z = 5.0f;
        pp::GroundWalkConfig cfgBlock{};
        cfgBlock.rejectSteepDownhill = true;
        PP_REQUIRE(pp::placeGroundWalk(sBlock, ramp60, cfgBlock) == pp::GroundRejectReason::None);

        pp::GroundWalkInput down{};
        down.forward = -1.0f;
        const pp::GroundStepResult rBlock = pp::stepGroundWalk(sBlock, down, 0.1f, ramp60, cfgBlock);
        PP_REQUIRE(!rBlock.moved && rBlock.blocked);
        PP_REQUIRE(rBlock.rejectReason == pp::GroundRejectReason::SteepSlope);
        PP_REQUIRE_NEAR(sBlock.z, 5.0, 1e-6);

        pp::GroundWalkState sAllow{};
        sAllow.z = 5.0f;
        pp::GroundWalkConfig cfgAllow{};
        cfgAllow.rejectSteepDownhill = false;
        PP_REQUIRE(pp::placeGroundWalk(sAllow, ramp60, cfgAllow) == pp::GroundRejectReason::None);
        const pp::GroundStepResult rAllow = pp::stepGroundWalk(sAllow, down, 0.1f, ramp60, cfgAllow);
        PP_REQUIRE(rAllow.moved && !rAllow.blocked);
        PP_REQUIRE(sAllow.z < 4.6f);
    }

    // Steep downhill drop with surface normals: still allowed when rejectSteepDownhill=false.
    {
        const auto ramp60Norm = makeRamp(60.0, true);
        pp::GroundWalkState sTop{};
        sTop.z = 5.0f;
        sTop.groundY = static_cast<float>(5.0 * std::tan(60.0 * kPi / 180.0));
        sTop.grounded = true;
        pp::GroundWalkConfig cfgAllow{};
        cfgAllow.rejectSteepDownhill = false;
        pp::GroundWalkInput down{};
        down.forward = -1.0f;
        const pp::GroundStepResult rDown = pp::stepGroundWalk(sTop, down, 0.1f, ramp60Norm, cfgAllow);
        PP_REQUIRE(rDown.moved && !rDown.blocked);
        PP_REQUIRE(sTop.z < 4.6f);

        pp::GroundWalkInput up{};
        up.forward = 1.0f;
        const pp::GroundStepResult rUp = pp::stepGroundWalk(sTop, up, 0.1f, ramp60Norm, cfgAllow);
        PP_REQUIRE(!rUp.moved && rUp.blocked);
        PP_REQUIRE(rUp.rejectReason == pp::GroundRejectReason::SteepSlope);
    }

    // Sheer vertical cliff ledge between two flat plateaus (even with vertical up normals).
    {
        const auto cliffLedge = [](float /*x*/, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = (z >= 1.0f) ? 8.0f : 0.0f;
            s.hasNormal = true;
            s.normal = pp::Point{0.0f, 1.0f, 0.0f};
            return s;
        };

        pp::GroundWalkState s{};
        s.z = 0.5f;
        PP_REQUIRE(pp::placeGroundWalk(s, cliffLedge) == pp::GroundRejectReason::None);
        pp::GroundWalkInput fwd{};
        fwd.forward = 1.0f;
        const pp::GroundStepResult r = pp::stepGroundWalk(s, fwd, 0.2f, cliffLedge);
        PP_REQUIRE(r.blocked);
        PP_REQUIRE(r.rejectReason == pp::GroundRejectReason::SteepSlope);
        PP_REQUIRE(s.z < 1.0f);
        PP_REQUIRE_NEAR(s.groundY, 0.0, 1e-6);
    }

    // Sideways contour motion onto a steep normal surface (deltaY == 0) is still rejected by normal.
    {
        const auto steepSideWall = [](float x, float /*z*/) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            s.hasNormal = true;
            if (x > 0.35f) {
                s.normal = pp::Point{0.8660254f, 0.5f, 0.0f}; // 60 deg tilt
            } else {
                s.normal = pp::Point{0.0f, 1.0f, 0.0f};
            }
            return s;
        };

        pp::GroundWalkState s{};
        PP_REQUIRE(pp::placeGroundWalk(s, steepSideWall) == pp::GroundRejectReason::None);
        pp::GroundWalkInput right{};
        right.right = 1.0f;
        const pp::GroundStepResult r = pp::stepGroundWalk(s, right, 0.2f, steepSideWall);
        PP_REQUIRE(r.blocked);
        PP_REQUIRE(r.rejectReason == pp::GroundRejectReason::SteepSlope);
        PP_REQUIRE(s.x <= 0.35f);
    }
}

void testWaterRejectionAndWadingDepth() {
    // Sloping beach: groundY = 1.0 - 0.5 * z, global sea plane waterY = 0.0.
    // Dry land: z <= 2.0 (groundY >= 0.0); submerged: z > 2.0 (waterDepth = 0.5 * (z - 2.0)).
    const auto beach = [](float /*x*/, float z) -> pp::GroundSample {
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = static_cast<float>(1.0 - 0.5 * static_cast<double>(z));
        s.hasWater = true;
        s.waterY = 0.0f;
        return s;
    };

    // Default maxWaterDepth = 0.0f: walks across dry beach above sea plane, stops at shoreline z <= 2.0.
    {
        pp::GroundWalkState s{};
        s.z = 0.0f;
        pp::GroundWalkConfig cfg{};
        cfg.maxWaterDepth = 0.0f;
        cfg.maxSubstepDistance = 0.25f;
        PP_REQUIRE(pp::placeGroundWalk(s, beach, cfg) == pp::GroundRejectReason::None);

        pp::GroundWalkInput fwd{};
        fwd.forward = 1.0f;
        bool hitWater = false;
        for (int i = 0; i < 10; ++i) {
            const pp::GroundStepResult r = pp::stepGroundWalk(s, fwd, 0.1f, beach, cfg);
            if (r.blocked) {
                PP_REQUIRE(r.rejectReason == pp::GroundRejectReason::Water);
                hitWater = true;
                break;
            }
        }
        PP_REQUIRE(hitWater);
        PP_REQUIRE(s.z >= 1.75f && s.z <= 2.0f + 1e-5f);
        PP_REQUIRE(s.groundY >= -1e-5f);
    }

    // Wading maxWaterDepth = 0.5f: walks down to groundY = -0.5 (z = 3.0), stops before deeper water.
    {
        pp::GroundWalkState s{};
        s.z = 0.0f;
        pp::GroundWalkConfig cfg{};
        cfg.maxWaterDepth = 0.5f;
        cfg.maxSubstepDistance = 0.25f;
        PP_REQUIRE(pp::placeGroundWalk(s, beach, cfg) == pp::GroundRejectReason::None);

        pp::GroundWalkInput fwd{};
        fwd.forward = 1.0f;
        bool hitDeepWater = false;
        for (int i = 0; i < 15; ++i) {
            const pp::GroundStepResult r = pp::stepGroundWalk(s, fwd, 0.1f, beach, cfg);
            if (r.blocked) {
                PP_REQUIRE(r.rejectReason == pp::GroundRejectReason::Water);
                hitDeepWater = true;
                break;
            }
        }
        PP_REQUIRE(hitDeepWater);
        PP_REQUIRE(s.z >= 2.75f && s.z <= 3.0f + 1e-5f);
        PP_REQUIRE(s.groundY >= -0.5f - 1e-5f);
    }

    // Water-only surface (waterOnly = true) is rejected even when groundY == waterY.
    {
        const auto flatCanal = [](float /*x*/, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            if (z > 0.35f) {
                s.waterOnly = true;
                s.hasWater = true;
                s.waterY = 0.0f;
            }
            return s;
        };

        pp::GroundWalkState s{};
        pp::GroundWalkConfig cfg{};
        cfg.maxWaterDepth = 10.0f; // waterOnly still rejects
        PP_REQUIRE(pp::placeGroundWalk(s, flatCanal, cfg) == pp::GroundRejectReason::None);

        pp::GroundWalkInput fwd{};
        fwd.forward = 1.0f;
        const pp::GroundStepResult r = pp::stepGroundWalk(s, fwd, 0.2f, flatCanal, cfg);
        PP_REQUIRE(r.blocked);
        PP_REQUIRE(r.rejectReason == pp::GroundRejectReason::Water);
        PP_REQUIRE(s.z <= 0.35f);
    }
}

void testBoundaryRejectionMarginAndAxisSlide() {
    pp::GroundWalkConfig cfg{};
    cfg.bounds = pp::GroundWalkBounds{true, 0.0f, 10.0f, 0.0f, 10.0f, 1.0f}; // effective [1, 9] x [1, 9]
    cfg.maxSubstepDistance = 0.25f;

    // Guarded sampler asserts it is NEVER queried outside the effective bounds.
    int samplerOutOfBoundsCalls = 0;
    const auto guardedTerrain = [&](float x, float z) -> pp::GroundSample {
        if (x < 1.0f - 1e-6f || x > 9.0f + 1e-6f || z < 1.0f - 1e-6f || z > 9.0f + 1e-6f) {
            ++samplerOutOfBoundsCalls;
        }
        return flatTerrain(x, z);
    };

    PP_REQUIRE(pp::isInsideGroundWalkBounds(1.0f, 9.0f, cfg.bounds));
    PP_REQUIRE(!pp::isInsideGroundWalkBounds(0.99f, 5.0f, cfg.bounds));
    PP_REQUIRE(!pp::isInsideGroundWalkBounds(5.0f, 9.01f, cfg.bounds));

    // Push against all four boundaries.
    const std::array<std::pair<float, float>, 4> dirs = {{
        {1.0f, 0.0f},  // +Z (north)
        {-1.0f, 0.0f}, // -Z (south)
        {0.0f, 1.0f},  // +X (east)
        {0.0f, -1.0f}, // -X (west)
    }};
    for (const auto& dir : dirs) {
        pp::GroundWalkState s{};
        s.x = 5.0f;
        s.z = 5.0f;
        PP_REQUIRE(pp::placeGroundWalk(s, guardedTerrain, cfg) == pp::GroundRejectReason::None);

        pp::GroundWalkInput in{};
        in.forward = dir.first;
        in.right = dir.second;
        bool hitWall = false;
        for (int i = 0; i < 20; ++i) {
            const pp::GroundStepResult r = pp::stepGroundWalk(s, in, 0.1f, guardedTerrain, cfg);
            PP_REQUIRE(pp::isInsideGroundWalkBounds(s.x, s.z, cfg.bounds));
            if (r.blocked) {
                PP_REQUIRE(r.rejectReason == pp::GroundRejectReason::OutOfBounds);
                PP_REQUIRE(!r.slid);
                hitWall = true;
            }
        }
        PP_REQUIRE(hitWall);
    }
    PP_REQUIRE(samplerOutOfBoundsCalls == 0);

    // Diagonal approach to north boundary (z = 9.0):
    //   allowAxisSlide = true  -> slides along +X while clamped inside z <= 9.0
    //   allowAxisSlide = false -> stops without sliding
    {
        pp::GroundWalkState sSlide{};
        sSlide.x = 5.0f;
        sSlide.z = 8.9f;
        cfg.allowAxisSlide = true;
        PP_REQUIRE(pp::placeGroundWalk(sSlide, guardedTerrain, cfg) == pp::GroundRejectReason::None);

        pp::GroundWalkInput diag{};
        diag.forward = 1.0f;
        diag.right = 1.0f;
        const pp::GroundStepResult rSlide = pp::stepGroundWalk(sSlide, diag, 0.1f, guardedTerrain, cfg);
        PP_REQUIRE(rSlide.blocked);
        PP_REQUIRE(rSlide.rejectReason == pp::GroundRejectReason::OutOfBounds);
        PP_REQUIRE(rSlide.slid);
        PP_REQUIRE(rSlide.moved);
        PP_REQUIRE(sSlide.x > 5.2f);
        PP_REQUIRE(sSlide.z <= 9.0f);

        pp::GroundWalkState sNoSlide{};
        sNoSlide.x = 5.0f;
        sNoSlide.z = 8.9f;
        cfg.allowAxisSlide = false;
        PP_REQUIRE(pp::placeGroundWalk(sNoSlide, guardedTerrain, cfg) == pp::GroundRejectReason::None);
        const pp::GroundStepResult rNoSlide = pp::stepGroundWalk(sNoSlide, diag, 0.1f, guardedTerrain, cfg);
        PP_REQUIRE(rNoSlide.blocked);
        PP_REQUIRE(rNoSlide.rejectReason == pp::GroundRejectReason::OutOfBounds);
        PP_REQUIRE(!rNoSlide.slid);
        PP_REQUIRE(!rNoSlide.moved);
        PP_REQUIRE_NEAR(sNoSlide.x, 5.0, 1e-6);
        PP_REQUIRE_NEAR(sNoSlide.z, 8.9, 1e-6);
    }
    PP_REQUIRE(samplerOutOfBoundsCalls == 0);

    // Inverted bounds (margin too large) fail closed.
    {
        pp::GroundWalkConfig badBoundsCfg{};
        badBoundsCfg.bounds = pp::GroundWalkBounds{true, 0.0f, 4.0f, 0.0f, 4.0f, 3.0f};
        PP_REQUIRE(!pp::isInsideGroundWalkBounds(2.0f, 2.0f, badBoundsCfg.bounds));
        pp::GroundWalkState s{};
        s.x = 2.0f;
        s.z = 2.0f;
        PP_REQUIRE(pp::placeGroundWalk(s, flatTerrain, badBoundsCfg) == pp::GroundRejectReason::OutOfBounds);
    }
}

void testSubstepsAntiTunnelingAndFrameIndependence() {
    // 1. Anti-tunneling across a narrow water moat (width 0.3 units) in one large frame step (1.0 unit).
    {
        const auto narrowMoat = [](float /*x*/, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            if (z > 0.60f && z < 0.90f) {
                s.waterOnly = true;
                s.hasWater = true;
                s.waterY = 0.0f;
            }
            return s;
        };

        pp::GroundWalkConfig cfg{};
        cfg.walkSpeed = 10.0f;
        cfg.maxDtSeconds = 0.1f;
        cfg.maxSubstepDistance = 0.25f; // 1.0 unit -> 4 exact substeps of 0.25 units each

        pp::GroundWalkState s{};
        s.z = 0.0f;
        PP_REQUIRE(pp::placeGroundWalk(s, narrowMoat, cfg) == pp::GroundRejectReason::None);

        pp::GroundWalkInput fwd{};
        fwd.forward = 1.0f;
        const pp::GroundStepResult r = pp::stepGroundWalk(s, fwd, 0.1f, narrowMoat, cfg);
        PP_REQUIRE(r.substepsPlanned == 4u);
        PP_REQUIRE(r.substepsAccepted == 2u); // 0.0 -> 0.25 -> 0.50; 0.75 hits moat and stops!
        PP_REQUIRE(r.substepsExecuted == 3u);
        PP_REQUIRE(r.moved && r.blocked);
        PP_REQUIRE(r.rejectReason == pp::GroundRejectReason::Water);
        PP_REQUIRE_NEAR(s.z, 0.5, 1e-5);
    }

    // 2. Anti-tunneling across a narrow terrain hole (invalid strip).
    {
        const auto narrowChasm = [](float /*x*/, float z) -> pp::GroundSample {
            if (z > 0.60f && z < 0.90f) {
                return pp::GroundSample{}; // valid = false
            }
            return flatTerrain(0.0f, z);
        };

        pp::GroundWalkConfig cfg{};
        cfg.walkSpeed = 10.0f;
        cfg.maxSubstepDistance = 0.25f;

        pp::GroundWalkState s{};
        PP_REQUIRE(pp::placeGroundWalk(s, narrowChasm, cfg) == pp::GroundRejectReason::None);
        pp::GroundWalkInput fwd{};
        fwd.forward = 1.0f;
        const pp::GroundStepResult r = pp::stepGroundWalk(s, fwd, 0.1f, narrowChasm, cfg);
        PP_REQUIRE(r.blocked);
        PP_REQUIRE(r.rejectReason == pp::GroundRejectReason::InvalidTerrain);
        PP_REQUIRE(s.z <= 0.60f);
    }

    // 3. maxSubsteps caps execution cleanly without losing speed or hanging.
    {
        pp::GroundWalkConfig cfg{};
        cfg.walkSpeed = 20.0f;
        cfg.maxSubstepDistance = 0.01f; // would demand 200 substeps for 2.0 units
        cfg.maxSubsteps = 8u;

        pp::GroundWalkState s{};
        PP_REQUIRE(pp::placeGroundWalk(s, flatTerrain, cfg) == pp::GroundRejectReason::None);
        pp::GroundWalkInput fwd{};
        fwd.forward = 1.0f;
        const pp::GroundStepResult r = pp::stepGroundWalk(s, fwd, 0.1f, flatTerrain, cfg);
        PP_REQUIRE(r.substepsPlanned == 8u);
        PP_REQUIRE(r.substepsExecuted == 8u);
        PP_REQUIRE(r.substepsAccepted == 8u);
        PP_REQUIRE_NEAR(s.z, 2.0, 1e-4);
    }

    // 4. Frame-rate independence across 10 Hz, 60 Hz, 120 Hz, and irregular dt summing to 1.0s
    //    on a sloped synthetic terrain.
    {
        const auto gentleSlope = [](float x, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = static_cast<float>(0.15 * static_cast<double>(x) +
                                           0.25 * static_cast<double>(z));
            return s;
        };

        pp::GroundWalkState start{};
        start.x = 1.5f;
        start.z = -2.0f;
        start.yaw = 0.65f;
        PP_REQUIRE(pp::placeGroundWalk(start, gentleSlope) == pp::GroundRejectReason::None);

        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        in.right = -0.5f;
        in.sprint = true;

        pp::GroundWalkState p10 = start;
        for (int i = 0; i < 10; ++i) {
            pp::stepGroundWalk(p10, in, 0.1f, gentleSlope);
        }

        pp::GroundWalkState p60 = start;
        for (int i = 0; i < 60; ++i) {
            pp::stepGroundWalk(p60, in, 1.0f / 60.0f, gentleSlope);
        }

        pp::GroundWalkState p120 = start;
        for (int i = 0; i < 120; ++i) {
            pp::stepGroundWalk(p120, in, 1.0f / 120.0f, gentleSlope);
        }

        const std::array<float, 20> irregularDts = {
            0.004f, 0.033f, 0.016f, 0.095f, 0.012f,
            0.050f, 0.025f, 0.075f, 0.010f, 0.080f,
            0.005f, 0.045f, 0.090f, 0.060f, 0.040f,
            0.020f, 0.070f, 0.085f, 0.095f, 0.090f,
        }; // sum == 1.000s
        pp::GroundWalkState pVar = start;
        for (float dt : irregularDts) {
            pp::stepGroundWalk(pVar, in, dt, gentleSlope);
        }

        const double expectedDist =
            static_cast<double>(pp::kDefaultGroundWalkSpeed) *
            static_cast<double>(pp::kDefaultGroundSprintMultiplier);

        for (const pp::GroundWalkState& actual : {p10, p60, p120, pVar}) {
            PP_REQUIRE_NEAR(actual.x, p10.x, 1e-3);
            PP_REQUIRE_NEAR(actual.z, p10.z, 1e-3);
            PP_REQUIRE_NEAR(actual.groundY, p10.groundY, 1e-3);
            PP_REQUIRE_NEAR(actual.eyeY, p10.eyeY, 1e-3);
            const double dist = std::hypot(
                static_cast<double>(actual.x) - static_cast<double>(start.x),
                static_cast<double>(actual.z) - static_cast<double>(start.z));
            PP_REQUIRE_NEAR(dist, expectedDist, 1e-3);
        }
    }
}

void testCrouchSprintPriorityAndEyeHeight() {
    constexpr float dt = 0.05f;
    const double walkDist = static_cast<double>(pp::kDefaultGroundWalkSpeed) * dt;
    const double crouchDist = walkDist * static_cast<double>(pp::kDefaultGroundCrouchMultiplier);
    const double sprintDist = walkDist * static_cast<double>(pp::kDefaultGroundSprintMultiplier);

    // Walk, sprint, crouch, and crouch-overrides-sprint speed + stance checks.
    {
        pp::GroundWalkState sWalk{};
        pp::GroundWalkState sSprint{};
        pp::GroundWalkState sCrouch{};
        pp::GroundWalkState sBoth{};
        pp::placeGroundWalk(sWalk, flatTerrain);
        pp::placeGroundWalk(sSprint, flatTerrain);
        pp::placeGroundWalk(sCrouch, flatTerrain);
        pp::placeGroundWalk(sBoth, flatTerrain);

        pp::GroundWalkInput inWalk{};
        inWalk.forward = 1.0f;
        pp::stepGroundWalk(sWalk, inWalk, dt, flatTerrain);
        PP_REQUIRE(sWalk.stance == pp::GroundStance::Standing);
        PP_REQUIRE_NEAR(sWalk.z, walkDist, 1e-5);

        pp::GroundWalkInput inSprint{};
        inSprint.forward = 1.0f;
        inSprint.sprint = true;
        pp::stepGroundWalk(sSprint, inSprint, dt, flatTerrain);
        PP_REQUIRE(sSprint.stance == pp::GroundStance::Sprinting);
        PP_REQUIRE_NEAR(sSprint.z, sprintDist, 1e-5);

        pp::GroundWalkInput inCrouch{};
        inCrouch.forward = 1.0f;
        inCrouch.crouch = true;
        pp::stepGroundWalk(sCrouch, inCrouch, dt, flatTerrain);
        PP_REQUIRE(sCrouch.stance == pp::GroundStance::Crouching);
        PP_REQUIRE_NEAR(sCrouch.z, crouchDist, 1e-5);

        pp::GroundWalkInput inBoth{};
        inBoth.forward = 1.0f;
        inBoth.crouch = true;
        inBoth.sprint = true;
        pp::stepGroundWalk(sBoth, inBoth, dt, flatTerrain);
        PP_REQUIRE(sBoth.stance == pp::GroundStance::Crouching);
        PP_REQUIRE_NEAR(sBoth.z, crouchDist, 1e-5);

        // Idle + sprint held stays Standing.
        pp::GroundWalkState sIdleSprint{};
        pp::placeGroundWalk(sIdleSprint, flatTerrain);
        pp::GroundWalkInput inIdleSprint{};
        inIdleSprint.sprint = true;
        pp::stepGroundWalk(sIdleSprint, inIdleSprint, dt, flatTerrain);
        PP_REQUIRE(sIdleSprint.stance == pp::GroundStance::Standing);
    }

    // Frame-rate-independent linear eye-height transition between standEyeHeight and crouchEyeHeight.
    {
        pp::GroundWalkConfig cfg{};
        cfg.standEyeHeight = 1.8f;
        cfg.crouchEyeHeight = 1.0f;
        cfg.eyeHeightTransitionSpeed = 4.0f; // 0.8 units / 4.0 = 0.2s exact full transition

        pp::GroundWalkState sCoarse{};
        pp::GroundWalkState sFine{};
        const auto highFloor = [](float, float) { return elevatedFlatTerrain(10.0f); };
        pp::placeGroundWalk(sCoarse, highFloor, cfg);
        pp::placeGroundWalk(sFine, highFloor, cfg);

        pp::GroundWalkInput crouchIn{};
        crouchIn.crouch = true;

        // Halfway at t = 0.1s: expected eyeOffset = 1.8 - 4.0 * 0.1 = 1.4.
        pp::stepGroundWalk(sCoarse, crouchIn, 0.1f, highFloor, cfg);
        for (int i = 0; i < 10; ++i) {
            pp::stepGroundWalk(sFine, crouchIn, 0.01f, highFloor, cfg);
        }
        PP_REQUIRE_NEAR(sCoarse.eyeOffset, 1.4, 1e-5);
        PP_REQUIRE_NEAR(sFine.eyeOffset, 1.4, 1e-5);
        PP_REQUIRE_NEAR(sCoarse.eyeY, 11.4, 1e-5);
        PP_REQUIRE_NEAR(sFine.eyeY, 11.4, 1e-5);

        // Complete transition at t = 0.2s: reaches exact 1.0 with zero overshoot.
        pp::stepGroundWalk(sCoarse, crouchIn, 0.1f, highFloor, cfg);
        pp::stepGroundWalk(sCoarse, crouchIn, 0.1f, highFloor, cfg);
        PP_REQUIRE_NEAR(sCoarse.eyeOffset, 1.0, 1e-6);
        PP_REQUIRE_NEAR(sCoarse.eyeY, 11.0, 1e-6);

        // Stand back up smoothly.
        pp::GroundWalkInput standIn{};
        pp::stepGroundWalk(sCoarse, standIn, 0.1f, highFloor, cfg);
        PP_REQUIRE_NEAR(sCoarse.eyeOffset, 1.4, 1e-5);
        pp::stepGroundWalk(sCoarse, standIn, 0.1f, highFloor, cfg);
        PP_REQUIRE_NEAR(sCoarse.eyeOffset, 1.8, 1e-6);
        PP_REQUIRE_NEAR(sCoarse.eyeY, 11.8, 1e-6);
    }

    // Instant eye-height snap when eyeHeightTransitionSpeed == 0.0f.
    {
        pp::GroundWalkConfig cfg{};
        cfg.standEyeHeight = 1.7f;
        cfg.crouchEyeHeight = 0.9f;
        cfg.eyeHeightTransitionSpeed = 0.0f;

        pp::GroundWalkState s{};
        pp::placeGroundWalk(s, flatTerrain, cfg);
        PP_REQUIRE_NEAR(s.eyeOffset, 1.7, 1e-6);

        pp::GroundWalkInput crouchIn{};
        crouchIn.crouch = true;
        pp::stepGroundWalk(s, crouchIn, 0.016f, flatTerrain, cfg);
        PP_REQUIRE_NEAR(s.eyeOffset, 0.9, 1e-6);
        PP_REQUIRE_NEAR(s.eyeY, 0.9, 1e-6);

        pp::stepGroundWalk(s, pp::GroundWalkInput{}, 0.016f, flatTerrain, cfg);
        PP_REQUIRE_NEAR(s.eyeOffset, 1.7, 1e-6);
        PP_REQUIRE_NEAR(s.eyeY, 1.7, 1e-6);
    }
}

void testNonFiniteAndMalformedConfigResilience() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float posInf = std::numeric_limits<float>::infinity();
    const float negInf = -posInf;

    // Non-finite and negative dt produce no translation and preserve finite state.
    for (float badDt : {0.0f, -0.5f, qnan, posInf, negInf}) {
        pp::GroundWalkState s{};
        s.x = 3.0f;
        s.z = 4.0f;
        pp::placeGroundWalk(s, flatTerrain);
        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        const pp::GroundStepResult r = pp::stepGroundWalk(s, in, badDt, flatTerrain);
        requireFiniteState(s);
        PP_REQUIRE(!r.moved);
        PP_REQUIRE_NEAR(s.x, 3.0, 1e-6);
        PP_REQUIRE_NEAR(s.z, 4.0, 1e-6);
        PP_REQUIRE(r.clampedDtSeconds == 0.0f);
    }

    // Non-finite inputs are sanitized safely.
    {
        pp::GroundWalkState s{};
        pp::placeGroundWalk(s, flatTerrain);
        pp::GroundWalkInput badIn{qnan, posInf, negInf, qnan, true, false};
        const pp::GroundStepResult r = pp::stepGroundWalk(s, badIn, 0.05f, flatTerrain);
        requireFiniteState(s);
        PP_REQUIRE(!r.moved);
        PP_REQUIRE_NEAR(s.x, 0.0, 1e-6);
        PP_REQUIRE_NEAR(s.z, 0.0, 1e-6);
    }

    // Non-finite initial state sanitizes cleanly without crashing or NaN leaks.
    {
        pp::GroundWalkState badState{qnan, posInf, negInf, qnan, posInf, qnan, negInf,
                                     pp::GroundStance::Standing, true};
        const pp::GroundStepResult r = pp::stepGroundWalk(badState, pp::GroundWalkInput{}, 0.05f, flatTerrain);
        requireFiniteState(badState);
        PP_REQUIRE(r.blocked);
        PP_REQUIRE(!badState.grounded);
    }

    // Non-finite terrain samples (groundY, waterY, normal, zero-length normal) reject as InvalidTerrain.
    {
        const std::array<pp::GroundSample, 4> badSamples = {{
            pp::GroundSample{true, qnan, false, 0.0f, false, false, pp::Point{0.0f, 1.0f, 0.0f}},
            pp::GroundSample{true, 0.0f, true, posInf, false, false, pp::Point{0.0f, 1.0f, 0.0f}},
            pp::GroundSample{true, 0.0f, false, 0.0f, false, true, pp::Point{qnan, 1.0f, 0.0f}},
            pp::GroundSample{true, 0.0f, false, 0.0f, false, true, pp::Point{0.0f, 0.0f, 0.0f}},
        }};

        for (const pp::GroundSample& bad : badSamples) {
            pp::GroundWalkState s{};
            pp::placeGroundWalk(s, flatTerrain);
            const auto badAhead = [&](float /*x*/, float z) -> pp::GroundSample {
                return z > 0.1f ? bad : flatTerrain(0.0f, z);
            };
            pp::GroundWalkInput fwd{};
            fwd.forward = 1.0f;
            const pp::GroundStepResult r = pp::stepGroundWalk(s, fwd, 0.1f, badAhead);
            requireFiniteState(s);
            PP_REQUIRE(r.blocked);
            PP_REQUIRE(r.rejectReason == pp::GroundRejectReason::InvalidTerrain);
            PP_REQUIRE(s.z <= 0.1f);
        }
    }

    // Malformed config parameters clamp safely without NaN or infinite loops.
    {
        pp::GroundWalkConfig badCfg{};
        badCfg.walkSpeed = -10.0f;
        badCfg.crouchSpeedMultiplier = qnan;
        badCfg.sprintSpeedMultiplier = negInf;
        badCfg.mouseSensitivity = -1.0f;
        badCfg.maxDtSeconds = qnan;
        badCfg.maxPitchRadians = 10.0f;
        badCfg.standEyeHeight = -2.0f;
        badCfg.crouchEyeHeight = qnan;
        badCfg.eyeHeightTransitionSpeed = -5.0f;
        badCfg.maxSlopeRadians = posInf;
        badCfg.maxWaterDepth = -3.0f;
        badCfg.maxSubstepDistance = -1.0f;
        badCfg.maxSubsteps = 0u;

        pp::GroundWalkState s{};
        pp::placeGroundWalk(s, flatTerrain, badCfg);
        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        in.mouseX = 100.0f;
        in.mouseY = -10000.0f;
        pp::stepGroundWalk(s, in, 0.05f, flatTerrain, badCfg);
        requireFiniteState(s);
        PP_REQUIRE(std::abs(s.pitch) < static_cast<float>(kHalfPi));
    }
}

void testCameraIntegrationAndDeterminism() {
    // 1. Verify GroundWalkState integrates directly with Native/core/free_fly.hpp and Native/core/camera.hpp.
    {
        const auto hill = [](float x, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = static_cast<float>(5.0 + 0.1 * static_cast<double>(x) + 0.2 * static_cast<double>(z));
            return s;
        };

        pp::GroundWalkState s{};
        s.x = 3.0f;
        s.z = 4.0f;
        s.yaw = 0.8f;
        s.pitch = -0.35f;
        PP_REQUIRE(pp::placeGroundWalk(s, hill) == pp::GroundRejectReason::None);

        const pp::FlyBasis wb = pp::groundWalkBasis(s);
        const pp::Point eye = pp::groundWalkEyePosition(s);
        const pp::FlyPose fp = pp::toFlyPose(s);
        PP_REQUIRE_NEAR(fp.x, eye.x, 1e-6);
        PP_REQUIRE_NEAR(fp.y, eye.y, 1e-6);
        PP_REQUIRE_NEAR(fp.z, eye.z, 1e-6);

        pp::CameraPose camPose{};
        camPose.eye = eye;
        camPose.lookDirection = pp::Point{wb.forward.x, wb.forward.y, wb.forward.z};
        camPose.up = pp::Point{0.0f, 1.0f, 0.0f};
        camPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

        pp::PerspectiveParams persp{};
        persp.verticalFovRadians = static_cast<float>(60.0 * kDegToRad);
        persp.aspectRatio = 16.0f / 9.0f;
        persp.nearPlane = 0.1f;
        persp.farPlane = 1000.0f;
        persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

        const pp::CameraMatrices mats = pp::buildCameraMatrices(camPose, persp);
        PP_REQUIRE_NEAR(mats.basis.right.x, wb.right.x, 1e-5);
        PP_REQUIRE_NEAR(mats.basis.right.y, wb.right.y, 1e-5);
        PP_REQUIRE_NEAR(mats.basis.right.z, wb.right.z, 1e-5);
        PP_REQUIRE_NEAR(mats.basis.up.x, wb.up.x, 1e-5);
        PP_REQUIRE_NEAR(mats.basis.up.y, wb.up.y, 1e-5);
        PP_REQUIRE_NEAR(mats.basis.up.z, wb.up.z, 1e-5);
        PP_REQUIRE_NEAR(mats.basis.forward.x, wb.forward.x, 1e-5);
        PP_REQUIRE_NEAR(mats.basis.forward.y, wb.forward.y, 1e-5);
        PP_REQUIRE_NEAR(mats.basis.forward.z, wb.forward.z, 1e-5);
    }

    // 2. Bit-for-bit determinism across two identical scripted runs on combined synthetic terrain.
    {
        const auto combinedTerrain = [](float x, float z) -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            const double xd = static_cast<double>(x);
            const double zd = static_cast<double>(z);
            s.groundY = static_cast<float>(1.2 * std::sin(0.15 * xd) + 0.8 * std::cos(0.15 * zd));
            s.hasWater = true;
            s.waterY = -0.7f;
            return s;
        };

        pp::GroundWalkConfig cfg{};
        cfg.bounds = pp::GroundWalkBounds{true, -20.0f, 20.0f, -20.0f, 20.0f, 1.0f};
        cfg.maxSubstepDistance = 0.25f;

        auto runTrajectory = [&]() -> pp::GroundWalkState {
            pp::GroundWalkState s{};
            s.x = 0.0f;
            s.z = 0.0f;
            PP_REQUIRE(pp::placeGroundWalk(s, combinedTerrain, cfg) == pp::GroundRejectReason::None);

            for (int tick = 0; tick < 120; ++tick) {
                pp::GroundWalkInput in{};
                in.forward = (tick % 17 < 12) ? 1.0f : -0.5f;
                in.right = (tick % 9 < 4) ? 0.6f : -0.4f;
                in.mouseX = (tick % 5 == 0) ? 35.0f : -12.0f;
                in.mouseY = (tick % 7 == 0) ? 15.0f : -10.0f;
                in.sprint = (tick >= 20 && tick < 60);
                in.crouch = (tick >= 50 && tick < 90);
                pp::stepGroundWalk(s, in, 0.033f, combinedTerrain, cfg);
                requireFiniteState(s);
                PP_REQUIRE(pp::isInsideGroundWalkBounds(s.x, s.z, cfg.bounds));
            }
            return s;
        };

        const pp::GroundWalkState runA = runTrajectory();
        const pp::GroundWalkState runB = runTrajectory();
        PP_REQUIRE(runA.x == runB.x);
        PP_REQUIRE(runA.groundY == runB.groundY);
        PP_REQUIRE(runA.z == runB.z);
        PP_REQUIRE(runA.yaw == runB.yaw);
        PP_REQUIRE(runA.pitch == runB.pitch);
        PP_REQUIRE(runA.eyeOffset == runB.eyeOffset);
        PP_REQUIRE(runA.eyeY == runB.eyeY);
        PP_REQUIRE(runA.stance == runB.stance);
        PP_REQUIRE(runA.grounded == runB.grounded);
    }
}

void testOriginalSClientPhysicsSpeeds() {
    // Verify exact PrimalPrey.exe SClientPhysics (0x0042A4A0 / 0x0042A600) & SPlayer (0x004B0381) speeds:
    // Running=true default -> 10.0 m/s forward/strafe, 6.0 m/s backward (0.6x), 0.6x crouch multiplier.
    PP_REQUIRE_NEAR(pp::kOriginalPlayerDefaultForwardSpeed, 10.0f, 1e-5);
    PP_REQUIRE_NEAR(pp::kOriginalPlayerDefaultBackwardSpeed, 6.0f, 1e-5);
    PP_REQUIRE_NEAR(pp::kOriginalPlayerCrouchSpeedMultiplier, 0.6f, 1e-5);
    PP_REQUIRE_NEAR(pp::kOriginalPlayerBackwardSpeedRatio, 0.6f, 1e-5);

    pp::GroundWalkConfig cfg{};
    cfg.walkSpeed = pp::kOriginalPlayerDefaultForwardSpeed;
    cfg.backwardSpeedMultiplier = pp::kOriginalPlayerBackwardSpeedRatio;
    cfg.crouchSpeedMultiplier = pp::kOriginalPlayerCrouchSpeedMultiplier;
    cfg.sprintSpeedMultiplier = 1.0f;

    auto flat = [](float, float) {
        pp::GroundSample gs{};
        gs.valid = true;
        gs.groundY = 0.0f;
        return gs;
    };

    const float dt = 0.1f;
    // Forward: +10.0 * 0.1 = +1.0 m
    {
        pp::GroundWalkState st{};
        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        (void)pp::stepGroundWalk(st, in, dt, flat, cfg);
        PP_REQUIRE_NEAR(st.z, 1.0, 1e-4);
    }
    // Backward: -6.0 * 0.1 = -0.6 m
    {
        pp::GroundWalkState st{};
        pp::GroundWalkInput in{};
        in.forward = -1.0f;
        (void)pp::stepGroundWalk(st, in, dt, flat, cfg);
        PP_REQUIRE_NEAR(st.z, -0.6, 1e-4);
    }
    // Crouched forward: +6.0 * 0.1 = +0.6 m
    {
        pp::GroundWalkState st{};
        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        in.crouch = true;
        (void)pp::stepGroundWalk(st, in, dt, flat, cfg);
        PP_REQUIRE_NEAR(st.z, 0.6, 1e-4);
    }
    // Crouched backward: -3.6 * 0.1 = -0.36 m
    {
        pp::GroundWalkState st{};
        pp::GroundWalkInput in{};
        in.forward = -1.0f;
        in.crouch = true;
        (void)pp::stepGroundWalk(st, in, dt, flat, cfg);
        PP_REQUIRE_NEAR(st.z, -0.36, 1e-4);
    }
}

} // namespace

int main() {
    try {
        testApiContractsAndDefaults();
        testOriginalSClientPhysicsSpeeds();
        testPlacementAndLazyGrounding();
        testNormalizedYawMovementAndPitchIndependence();
        testMouseLookWrapAndPitchClamp();
        testSyntheticCurvedAndGridTerrainFollowing();
        testSlopeRejectionAndDownhillPolicy();
        testWaterRejectionAndWadingDepth();
        testBoundaryRejectionMarginAndAxisSlide();
        testSubstepsAntiTunnelingAndFrameIndependence();
        testCrouchSprintPriorityAndEyeHeight();
        testNonFiniteAndMalformedConfigResilience();
        testCameraIntegrationAndDeterminism();
        std::cout << "ground_walk_tests: all synthetic checks passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "ground_walk_tests FAILED: " << ex.what() << '\n';
        return 1;
    }
}
