#include "input/walk_input.hpp"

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
constexpr double kSqrt2 = 1.41421356237309504880;
constexpr double kInvSqrt2 = 1.0 / kSqrt2;

// C++17 API contract assertions.
static_assert(std::is_aggregate_v<WalkInputConfig>, "WalkInputConfig must be an aggregate");
static_assert(std::is_aggregate_v<WalkKeyboardInput>, "WalkKeyboardInput must be an aggregate");
static_assert(std::is_aggregate_v<WalkControllerInput>, "WalkControllerInput must be an aggregate");
static_assert(std::is_aggregate_v<WalkRawInput>, "WalkRawInput must be an aggregate");
static_assert(std::is_aggregate_v<WalkInput>, "WalkInput must be an aggregate");

static_assert(std::is_same_v<decltype(WalkInput::forward), float>, "WalkInput::forward must be float");
static_assert(std::is_same_v<decltype(WalkInput::right), float>, "WalkInput::right must be float");
static_assert(std::is_same_v<decltype(WalkInput::lookRight), float>, "WalkInput::lookRight must be float");
static_assert(std::is_same_v<decltype(WalkInput::lookUp), float>, "WalkInput::lookUp must be float");
static_assert(std::is_same_v<decltype(WalkInput::lookYawDeltaRad), float>,
              "WalkInput::lookYawDeltaRad must be float");
static_assert(std::is_same_v<decltype(WalkInput::lookPitchDeltaRad), float>,
              "WalkInput::lookPitchDeltaRad must be float");
static_assert(std::is_same_v<decltype(WalkInput::crouch), bool>, "WalkInput::crouch must be bool");
static_assert(std::is_same_v<decltype(WalkInput::sprint), bool>, "WalkInput::sprint must be bool");
static_assert(std::is_same_v<decltype(WalkInput::stance), WalkStance>,
              "WalkInput::stance must be WalkStance");

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void requireCheck(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("walk_input test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("walk_input near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tol));
    }
}

#define WI_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define WI_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)

void requireNoNegZero(float value) {
    if (value == 0.0f) {
        WI_REQUIRE(!std::signbit(value));
    }
}

void requireValidWalkInput(const WalkInput& in) {
    WI_REQUIRE(std::isfinite(in.forward));
    WI_REQUIRE(std::isfinite(in.right));
    WI_REQUIRE(std::isfinite(in.lookRight));
    WI_REQUIRE(std::isfinite(in.lookUp));
    WI_REQUIRE(std::isfinite(in.lookYawDeltaRad));
    WI_REQUIRE(std::isfinite(in.lookPitchDeltaRad));

    requireNoNegZero(in.forward);
    requireNoNegZero(in.right);
    requireNoNegZero(in.lookRight);
    requireNoNegZero(in.lookUp);
    requireNoNegZero(in.lookYawDeltaRad);
    requireNoNegZero(in.lookPitchDeltaRad);

    const double moveLen = std::hypot(static_cast<double>(in.right),
                                      static_cast<double>(in.forward));
    const double lookLen = std::hypot(static_cast<double>(in.lookRight),
                                      static_cast<double>(in.lookUp));
    WI_REQUIRE(moveLen <= 1.0 + 1e-5);
    WI_REQUIRE(lookLen <= 1.0 + 1e-5);

    WI_REQUIRE(!(in.crouch && in.sprint));
    if (in.crouch) {
        WI_REQUIRE(in.stance == WalkStance::Crouch);
    } else if (in.sprint) {
        WI_REQUIRE(in.stance == WalkStance::Sprint);
    } else {
        WI_REQUIRE(in.stance == WalkStance::Normal);
    }
}

void requireZeroWalkInput(const WalkInput& in) {
    requireValidWalkInput(in);
    WI_REQUIRE(in.forward == 0.0f);
    WI_REQUIRE(in.right == 0.0f);
    WI_REQUIRE(in.lookRight == 0.0f);
    WI_REQUIRE(in.lookUp == 0.0f);
    WI_REQUIRE(in.lookYawDeltaRad == 0.0f);
    WI_REQUIRE(in.lookPitchDeltaRad == 0.0f);
    WI_REQUIRE(!in.crouch);
    WI_REQUIRE(!in.sprint);
    WI_REQUIRE(in.stance == WalkStance::Normal);
}

void testDefaultsAndIdle() {
    const WalkInput def{};
    requireZeroWalkInput(def);

    const WalkInputConfig cfg{};
    WI_REQUIRE_NEAR(cfg.sticks.moveDeadzone, kWalkDefaultMoveDeadzone, 1e-6);
    WI_REQUIRE_NEAR(cfg.sticks.lookDeadzone, kWalkDefaultLookDeadzone, 1e-6);
    WI_REQUIRE_NEAR(cfg.maxDtSeconds, kWalkDefaultMaxDtSeconds, 1e-6);
    WI_REQUIRE_NEAR(cfg.mouseYawDegreesPerCount, kWalkDefaultMouseDegreesPerCount, 1e-6);
    WI_REQUIRE_NEAR(cfg.mousePitchDegreesPerCount, kWalkDefaultMouseDegreesPerCount, 1e-6);
    WI_REQUIRE(!cfg.invertMouseY);
    WI_REQUIRE(!cfg.toggleCrouch);
    WI_REQUIRE(!cfg.toggleSprint);
    WI_REQUIRE(cfg.frameWalkActionAsSprint);

    requireZeroWalkInput(adaptWalkInput(WalkRawInput{}, 0.016f));
    requireZeroWalkInput(adaptWalkInput(WalkKeyboardInput{}, 0.016f));
    requireZeroWalkInput(adaptWalkInput(WalkControllerInput{}, 0.016f));
    requireZeroWalkInput(adaptWalkInput(Sample{}, 0.016f));
    requireZeroWalkInput(adaptWalkInput(Frame{}));
}

void testNormalizeStickAxis() {
    WI_REQUIRE(normalizeStickAxis(static_cast<std::int16_t>(-32768)) == -1.0f);
    WI_REQUIRE(normalizeStickAxis(static_cast<std::int16_t>(0)) == 0.0f);
    requireNoNegZero(normalizeStickAxis(static_cast<std::int16_t>(0)));
    WI_REQUIRE(normalizeStickAxis(static_cast<std::int16_t>(32767)) == 1.0f);
    WI_REQUIRE_NEAR(normalizeStickAxis(static_cast<std::int16_t>(-16384)), -0.5, 1e-6);
    WI_REQUIRE_NEAR(normalizeStickAxis(static_cast<std::int16_t>(16384)), 16384.0 / 32767.0, 1e-6);

    float prev = -2.0f;
    for (int v = -32768; v <= 32767; v += 257) {
        const float n = normalizeStickAxis(static_cast<std::int16_t>(v));
        WI_REQUIRE(std::isfinite(n));
        WI_REQUIRE(n >= -1.0f && n <= 1.0f);
        WI_REQUIRE(n > prev);
        prev = n;
    }
}

void testKeyboardWasdAndDiagonals() {
    // Cardinal directions.
    {
        WalkKeyboardInput kb{};
        kb.forward = true;
        const WalkInput out = adaptWalkInput(kb, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.forward, 1.0, 1e-6);
        WI_REQUIRE_NEAR(out.right, 0.0, 1e-6);
    }
    {
        WalkKeyboardInput kb{};
        kb.backward = true;
        const WalkInput out = adaptWalkInput(kb, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.forward, -1.0, 1e-6);
        WI_REQUIRE_NEAR(out.right, 0.0, 1e-6);
    }
    {
        WalkKeyboardInput kb{};
        kb.right = true;
        const WalkInput out = adaptWalkInput(kb, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.forward, 0.0, 1e-6);
        WI_REQUIRE_NEAR(out.right, 1.0, 1e-6);
    }
    {
        WalkKeyboardInput kb{};
        kb.left = true;
        const WalkInput out = adaptWalkInput(kb, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.forward, 0.0, 1e-6);
        WI_REQUIRE_NEAR(out.right, -1.0, 1e-6);
    }

    // All four diagonals normalize to unit length.
    struct DiagCase {
        bool f, b, l, r;
        double expectedRight;
        double expectedForward;
    };
    const std::array<DiagCase, 4> diags = {{
        {true, false, false, true, +kInvSqrt2, +kInvSqrt2},
        {true, false, true, false, -kInvSqrt2, +kInvSqrt2},
        {false, true, false, true, +kInvSqrt2, -kInvSqrt2},
        {false, true, true, false, -kInvSqrt2, -kInvSqrt2},
    }};
    for (const auto& c : diags) {
        WalkKeyboardInput kb{};
        kb.forward = c.f;
        kb.backward = c.b;
        kb.left = c.l;
        kb.right = c.r;
        const WalkInput out = adaptWalkInput(kb, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.right, c.expectedRight, 1e-6);
        WI_REQUIRE_NEAR(out.forward, c.expectedForward, 1e-6);
        WI_REQUIRE_NEAR(std::hypot(static_cast<double>(out.right),
                                   static_cast<double>(out.forward)),
                        1.0, 1e-6);
    }

    // Opposing key cancellation.
    {
        const Vec ws = normalizeKeyboardWasd(true, true, false, false);
        WI_REQUIRE(ws.x == 0.0f && ws.y == 0.0f);
        const Vec ad = normalizeKeyboardWasd(false, false, true, true);
        WI_REQUIRE(ad.x == 0.0f && ad.y == 0.0f);
        const Vec wsd = normalizeKeyboardWasd(true, true, false, true);
        WI_REQUIRE_NEAR(wsd.x, 1.0, 1e-6);
        WI_REQUIRE_NEAR(wsd.y, 0.0, 1e-6);
        const Vec all = normalizeKeyboardWasd(true, true, true, true);
        WI_REQUIRE(all.x == 0.0f && all.y == 0.0f);
    }

    // Sub-unit analog vectors preserve magnitude; over-unit vectors normalize to unit disk.
    {
        const Vec sub = normalizeWalkVector(0.3f, 0.4f);
        WI_REQUIRE_NEAR(sub.x, 0.3, 1e-6);
        WI_REQUIRE_NEAR(sub.y, 0.4, 1e-6);

        const Vec over = normalizeWalkVector(3.0f, -4.0f);
        WI_REQUIRE_NEAR(over.x, 0.6, 1e-6);
        WI_REQUIRE_NEAR(over.y, -0.8, 1e-6);
    }
}

void testCrouchAndSprintPriority() {
    // Keyboard crouch only.
    {
        WalkKeyboardInput kb{};
        kb.forward = true;
        kb.crouch = true;
        const WalkInput out = adaptWalkInput(kb, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE(out.crouch && !out.sprint && out.stance == WalkStance::Crouch);
    }

    // Keyboard sprint only.
    {
        WalkKeyboardInput kb{};
        kb.forward = true;
        kb.sprint = true;
        const WalkInput out = adaptWalkInput(kb, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE(!out.crouch && out.sprint && out.stance == WalkStance::Sprint);
    }

    // Crouch overrides sprint on keyboard.
    {
        WalkKeyboardInput kb{};
        kb.crouch = true;
        kb.sprint = true;
        const WalkInput out = adaptWalkInput(kb, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE(out.crouch && !out.sprint && out.stance == WalkStance::Crouch);
    }

    // Controller crouch / sprint / both.
    {
        WalkControllerInput pad{};
        pad.connected = true;
        pad.sprint = true;
        WalkInput out = adaptWalkInput(pad, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE(!out.crouch && out.sprint && out.stance == WalkStance::Sprint);

        pad.crouch = true;
        out = adaptWalkInput(pad, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE(out.crouch && !out.sprint && out.stance == WalkStance::Crouch);

        pad.connected = false;
        out = adaptWalkInput(pad, 0.016f);
        requireZeroWalkInput(out);
    }

    // Cross-device: keyboard crouch overrides controller sprint and vice versa.
    {
        WalkRawInput raw{};
        raw.keyboard.crouch = true;
        raw.controller.connected = true;
        raw.controller.sprint = true;
        const WalkInput out = adaptWalkInput(raw, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE(out.crouch && !out.sprint && out.stance == WalkStance::Crouch);
    }
    {
        WalkRawInput raw{};
        raw.keyboard.sprint = true;
        raw.controller.connected = true;
        raw.controller.crouch = true;
        const WalkInput out = adaptWalkInput(raw, 0.016f);
        requireValidWalkInput(out);
        WI_REQUIRE(out.crouch && !out.sprint && out.stance == WalkStance::Crouch);
    }
}

void testRadialDeadzoneAndCurves() {
    // Zero and deadzone boundary cases matching Native/input/tests.cpp.
    {
        const Vec z = applyRadialDeadzone(Vec{0.0f, 0.0f}, 0.0f);
        WI_REQUIRE(z.x == 0.0f && z.y == 0.0f);
        requireNoNegZero(z.x);
        requireNoNegZero(z.y);

        // sqrt(0.12^2 + 0.16^2) = 0.20 (at deadzone edge -> zero).
        const Vec edge = applyRadialDeadzone(Vec{0.12f, 0.16f}, 0.2f);
        WI_REQUIRE(edge.x == 0.0f && edge.y == 0.0f);

        // Midpoint linear, quadratic, cubic.
        const Vec lin = applyRadialDeadzone(Vec{0.6f, 0.0f}, 0.2f, StickCurve::Linear);
        const Vec quad = applyRadialDeadzone(Vec{0.6f, 0.0f}, 0.2f, StickCurve::Quadratic);
        const Vec cub = applyRadialDeadzone(Vec{0.6f, 0.0f}, 0.2f, StickCurve::Cubic);
        WI_REQUIRE_NEAR(lin.x, 0.5, 1e-6);
        WI_REQUIRE_NEAR(quad.x, 0.25, 1e-6);
        WI_REQUIRE_NEAR(cub.x, 0.125, 1e-6);
        WI_REQUIRE(lin.y == 0.0f && quad.y == 0.0f && cub.y == 0.0f);

        // Square-gate corner saturates smoothly to unit circle while preserving angle.
        const Vec corner = applyRadialDeadzone(Vec{1.0f, -1.0f}, 0.2f, StickCurve::Linear);
        WI_REQUIRE_NEAR(corner.x, +kInvSqrt2, 1e-6);
        WI_REQUIRE_NEAR(corner.y, -kInvSqrt2, 1e-6);
    }

    // 2D grid direction preservation and unit-disk bound.
    for (int ix = -20; ix <= 20; ++ix) {
        for (int iy = -20; iy <= 20; ++iy) {
            const float x = static_cast<float>(ix) / 20.0f;
            const float y = static_cast<float>(iy) / 20.0f;
            const Vec v = applyRadialDeadzone(Vec{x, y}, 0.16f, StickCurve::Linear);
            WI_REQUIRE(std::isfinite(v.x) && std::isfinite(v.y));
            WI_REQUIRE(std::hypot(static_cast<double>(v.x), static_cast<double>(v.y)) <= 1.0 + 1e-5);
            // Cross product v x input == 0 confirms exact direction preservation.
            WI_REQUIRE_NEAR(static_cast<double>(v.x) * static_cast<double>(y),
                            static_cast<double>(v.y) * static_cast<double>(x), 1e-5);
        }
    }

    // Curve monotonicity and analytical match across deadzones.
    for (const StickCurve curve : {StickCurve::Linear, StickCurve::Quadratic, StickCurve::Cubic}) {
        for (const float dz : {0.0f, 0.16f, 0.20f, 0.85f}) {
            double prevMag = 0.0;
            for (int step = 0; step <= 220; ++step) {
                const double r = static_cast<double>(step) / 200.0;
                const Vec raw{static_cast<float>(0.6 * r), static_cast<float>(-0.8 * r)};
                const Vec out = applyRadialDeadzone(raw, dz, curve);
                const double rawLen = std::hypot(static_cast<double>(raw.x),
                                                 static_cast<double>(raw.y));
                const double dzD = static_cast<double>(dz);
                double expected = 0.0;
                if (rawLen > dzD) {
                    const double clamped = rawLen > 1.0 ? 1.0 : rawLen;
                    const double t = (clamped - dzD) / (1.0 - dzD);
                    expected = std::pow(t, static_cast<double>(index(curve) + 1));
                }
                const double actualMag = std::hypot(static_cast<double>(out.x),
                                                    static_cast<double>(out.y));
                WI_REQUIRE_NEAR(actualMag, expected, 1e-5);
                WI_REQUIRE(actualMag + 1e-6 >= prevMag);
                prevMag = actualMag;
            }
        }
    }

    // Invalid deadzone and invalid curve safely produce zero.
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    for (const float badDz : {-0.1f, 1.0f, 1.5f, qnan, inf, -inf}) {
        const Vec out = applyRadialDeadzone(Vec{0.8f, 0.2f}, badDz, StickCurve::Linear);
        WI_REQUIRE(out.x == 0.0f && out.y == 0.0f);
    }
    for (const int badCurve : {-1, 3, 99}) {
        const Vec out = applyRadialDeadzone(
            Vec{0.8f, 0.2f}, 0.2f, static_cast<StickCurve>(badCurve));
        WI_REQUIRE(out.x == 0.0f && out.y == 0.0f);
    }
}

void testAnalogControllerMovementAndLook() {
    WalkInputConfig cfg{};
    cfg.sticks.moveDeadzone = 0.20f;
    cfg.sticks.lookDeadzone = 0.16f;
    cfg.sticks.yawPerSecond = 180.0f;
    cfg.sticks.pitchPerSecond = 120.0f;

    // Basic movement and look.
    {
        WalkControllerInput pad{};
        pad.connected = true;
        pad.leftStick = Vec{0.6f, 0.0f}; // linear amount = 0.5
        pad.rightStick = Vec{0.0f, 1.0f};
        const WalkInput out = adaptWalkInput(pad, 0.05f, cfg);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.right, 0.5, 1e-6);
        WI_REQUIRE_NEAR(out.forward, 0.0, 1e-6);
        WI_REQUIRE_NEAR(out.lookRight, 0.0, 1e-6);
        WI_REQUIRE_NEAR(out.lookUp, 1.0, 1e-6);
        WI_REQUIRE_NEAR(out.lookYawDeltaRad, 0.0, 1e-6);
        WI_REQUIRE_NEAR(out.lookPitchDeltaRad, 120.0 * 0.05 * kWalkDegreesToRadians, 1e-6);
    }

    // Invert stick Y and swap sticks + curves.
    {
        WalkInputConfig swapped = cfg;
        swapped.sticks.swapSticks = true;
        swapped.sticks.invertStickY = true;
        swapped.sticks.moveCurve = StickCurve::Cubic;
        swapped.sticks.lookCurve = StickCurve::Quadratic;

        WalkControllerInput pad{};
        pad.connected = true;
        pad.rightStick = Vec{0.6f, 0.0f}; // move: (0.6 - 0.2)/0.8 = 0.5 -> cubic = 0.125
        pad.leftStick = Vec{0.0f, 0.58f}; // look: (0.58 - 0.16)/0.84 = 0.5 -> quad = 0.25, inverted = -0.25
        const WalkInput out = adaptWalkInput(pad, 0.01f, swapped);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.right, 0.125, 1e-6);
        WI_REQUIRE_NEAR(out.forward, 0.0, 1e-6);
        WI_REQUIRE_NEAR(out.lookRight, 0.0, 1e-6);
        WI_REQUIRE_NEAR(out.lookUp, -0.25, 1e-6);
        WI_REQUIRE_NEAR(out.lookPitchDeltaRad,
                        -0.25 * 120.0 * 0.01 * kWalkDegreesToRadians, 1e-6);

        // Zero look Y inverted must not produce -0.0f.
        pad.leftStick = Vec{0.58f, 0.0f};
        const WalkInput zeroY = adaptWalkInput(pad, 0.01f, swapped);
        requireValidWalkInput(zeroY);
        WI_REQUIRE(zeroY.lookUp == 0.0f);
        requireNoNegZero(zeroY.lookUp);
    }

    // Disconnected pad ignores non-zero sticks.
    {
        WalkControllerInput pad{};
        pad.connected = false;
        pad.leftStick = Vec{1.0f, 1.0f};
        pad.rightStick = Vec{-1.0f, 1.0f};
        pad.crouch = true;
        pad.sprint = true;
        requireZeroWalkInput(adaptWalkInput(pad, 0.05f, cfg));
    }

    // Frame-rate independence of analog look delta integration over 1.0s.
    {
        WalkControllerInput pad{};
        pad.connected = true;
        pad.rightStick = Vec{1.0f, 0.0f};

        for (const int hz : {30, 60, 120}) {
            double totalYawRad = 0.0;
            for (int i = 0; i < hz; ++i) {
                const WalkInput step = adaptWalkInput(pad, 1.0f / static_cast<float>(hz), cfg);
                totalYawRad += static_cast<double>(step.lookYawDeltaRad);
            }
            WI_REQUIRE_NEAR(totalYawRad, kPi, 1e-4);
        }

        // Irregular dt steps summing to 1.0s (each <= maxDtSeconds).
        const std::array<float, 14> irregular = {
            0.01f, 0.08f, 0.05f, 0.09f, 0.07f, 0.10f, 0.06f,
            0.04f, 0.10f, 0.08f, 0.09f, 0.07f, 0.06f, 0.10f,
        };
        double totalYawRad = 0.0;
        for (const float dt : irregular) {
            totalYawRad += static_cast<double>(adaptWalkInput(pad, dt, cfg).lookYawDeltaRad);
        }
        WI_REQUIRE_NEAR(totalYawRad, kPi, 1e-4);
    }

    // dt clamping: dt <= 0 zeroes angular delta while preserving normalized look; huge dt clamps.
    {
        WalkControllerInput pad{};
        pad.connected = true;
        pad.rightStick = Vec{1.0f, 0.0f};

        for (const float nonPosDt : {0.0f, -0.016f, -10.0f}) {
            const WalkInput out = adaptWalkInput(pad, nonPosDt, cfg);
            requireValidWalkInput(out);
            WI_REQUIRE_NEAR(out.lookRight, 1.0, 1e-6);
            WI_REQUIRE(out.lookYawDeltaRad == 0.0f);
        }

        const WalkInput atCap = adaptWalkInput(pad, cfg.maxDtSeconds, cfg);
        const WalkInput huge = adaptWalkInput(pad, 5.0f, cfg);
        WI_REQUIRE_NEAR(huge.lookYawDeltaRad, atCap.lookYawDeltaRad, 1e-6);
    }
}

void testKeyboardControllerPrecedenceAndMouseLook() {
    WalkInputConfig cfg{};
    cfg.mouseYawDegreesPerCount = 0.25f;
    cfg.mousePitchDegreesPerCount = 0.50f;
    cfg.invertMouseY = true;

    // Active WASD owns movement while controller look stick and mouse still apply.
    {
        WalkRawInput raw{};
        raw.keyboard.forward = true;
        raw.keyboard.left = true;
        raw.keyboard.mouseDelta = Vec{8.0f, 4.0f};
        raw.controller.connected = true;
        raw.controller.leftStick = Vec{1.0f, 0.0f};  // suppressed by active WASD
        raw.controller.rightStick = Vec{0.0f, 1.0f}; // +120 deg/s pitch

        const WalkInput out = adaptWalkInput(raw, 0.05f, cfg);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.right, -kInvSqrt2, 1e-6);
        WI_REQUIRE_NEAR(out.forward, +kInvSqrt2, 1e-6);
        WI_REQUIRE_NEAR(out.lookRight, 0.0, 1e-6);
        WI_REQUIRE_NEAR(out.lookUp, 1.0, 1e-6);

        const double expectedYawDeg = 8.0 * 0.25;
        const double expectedPitchDeg = 120.0 * 0.05 + 4.0 * 0.50 * -1.0;
        WI_REQUIRE_NEAR(out.lookYawDeltaRad, expectedYawDeg * kWalkDegreesToRadians, 1e-6);
        WI_REQUIRE_NEAR(out.lookPitchDeltaRad, expectedPitchDeg * kWalkDegreesToRadians, 1e-6);
    }

    // Opposing WASD keys (W + S) cancel to zero and prevent stick bleed-through.
    {
        WalkRawInput raw{};
        raw.keyboard.forward = true;
        raw.keyboard.backward = true;
        raw.controller.connected = true;
        raw.controller.leftStick = Vec{0.0f, 1.0f};

        const WalkInput out = adaptWalkInput(raw, 0.016f, cfg);
        requireValidWalkInput(out);
        WI_REQUIRE(out.right == 0.0f);
        WI_REQUIRE(out.forward == 0.0f);
    }

    // Hybrid play: no WASD keys -> analog stick moves while mouse looks (dt-independent).
    {
        WalkRawInput raw{};
        raw.keyboard.mouseDelta = Vec{10.0f, -6.0f};
        raw.controller.connected = true;
        raw.controller.leftStick = Vec{0.0f, 0.6f}; // linear = 0.5

        const WalkInput dt0 = adaptWalkInput(raw, 0.0f, cfg);
        const WalkInput dtBig = adaptWalkInput(raw, 2.0f, cfg);
        requireValidWalkInput(dt0);
        requireValidWalkInput(dtBig);
        WI_REQUIRE_NEAR(dt0.forward, 0.5, 1e-6);
        WI_REQUIRE_NEAR(dt0.lookYawDeltaRad, 2.5 * kWalkDegreesToRadians, 1e-6);
        WI_REQUIRE_NEAR(dt0.lookPitchDeltaRad, 3.0 * kWalkDegreesToRadians, 1e-6);
        WI_REQUIRE_NEAR(dtBig.lookYawDeltaRad, dt0.lookYawDeltaRad, 1e-6);
        WI_REQUIRE_NEAR(dtBig.lookPitchDeltaRad, dt0.lookPitchDeltaRad, 1e-6);
    }

    // Unfocused raw input zeroes everything.
    {
        WalkRawInput raw{};
        raw.focused = false;
        raw.keyboard.forward = true;
        raw.keyboard.sprint = true;
        raw.keyboard.mouseDelta = Vec{100.0f, 50.0f};
        raw.controller.connected = true;
        raw.controller.leftStick = Vec{1.0f, 0.0f};
        raw.controller.rightStick = Vec{0.0f, 1.0f};
        raw.controller.crouch = true;
        requireZeroWalkInput(adaptWalkInput(raw, 0.05f, cfg));
    }
}

void testNativeInputSampleAndFrameAdapters() {
    // pp::input::Sample with keyboard + pad + mouse.
    {
        Sample s{};
        s.focused = true;
        s.desktop.set(index(Control::W));
        s.desktop.set(index(Control::D));
        s.desktop.set(index(Control::Shift));
        s.mouse = Vec{10.0f, 5.0f};
        s.pad.connected = true;
        s.pad.right = Vec{0.0f, 1.0f};

        const WalkInput out = adaptWalkInput(s, 0.05f);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.right, +kInvSqrt2, 1e-6);
        WI_REQUIRE_NEAR(out.forward, +kInvSqrt2, 1e-6);
        WI_REQUIRE(!out.crouch && out.sprint && out.stance == WalkStance::Sprint);
        WI_REQUIRE_NEAR(out.lookUp, 1.0, 1e-6);
        WI_REQUIRE_NEAR(out.lookYawDeltaRad, (10.0 * 0.08) * kWalkDegreesToRadians, 1e-6);
        WI_REQUIRE_NEAR(out.lookPitchDeltaRad,
                        (120.0 * 0.05 + 5.0 * 0.08) * kWalkDegreesToRadians, 1e-6);

        // Unfocused Sample zeroes everything.
        s.focused = false;
        requireZeroWalkInput(adaptWalkInput(s, 0.05f));
    }

    // Pad button mapping and L3 <-> R3 swap with swapSticks.
    {
        WalkInputConfig cfg{};
        cfg.sticks.swapSticks = true;

        Sample s{};
        s.pad.connected = true;
        s.pad.buttons.set(index(Control::L3)); // swapped away from sprint
        WalkInput out = adaptWalkInput(s, 0.016f, cfg);
        WI_REQUIRE(!out.sprint && !out.crouch);

        s.pad.buttons.reset();
        s.pad.buttons.set(index(Control::R3)); // physical sprint click when sticks swapped
        out = adaptWalkInput(s, 0.016f, cfg);
        WI_REQUIRE(out.sprint && !out.crouch);

        s.pad.buttons.set(index(Control::East)); // crouch overrides sprint
        out = adaptWalkInput(s, 0.016f, cfg);
        WI_REQUIRE(out.crouch && !out.sprint);
    }

    // Cross-domain bit isolation: pad bits in desktop bitset and desktop bits in pad bitset are ignored.
    {
        Sample s{};
        s.pad.connected = true;
        s.pad.buttons.set(index(Control::W));
        s.pad.buttons.set(index(Control::Shift));
        s.pad.buttons.set(index(Control::Ctrl));
        s.desktop.set(index(Control::East));
        s.desktop.set(index(Control::L3));
        requireZeroWalkInput(adaptWalkInput(s, 0.016f));
    }

    // Custom key bindings and out-of-range binding safety.
    {
        WalkInputConfig cfg{};
        cfg.keyCrouch = Control::C;
        cfg.padSprint = Control::LB;
        cfg.keyBackward = Control::Count; // invalid sentinel safely ignored

        Sample s{};
        s.desktop.set(index(Control::C));
        WalkInput out = adaptWalkInput(s, 0.016f, cfg);
        WI_REQUIRE(out.crouch && !out.sprint);

        s.desktop.reset();
        s.pad.connected = true;
        s.pad.buttons.set(index(Control::LB));
        out = adaptWalkInput(s, 0.016f, cfg);
        WI_REQUIRE(!out.crouch && out.sprint);
    }

    // pp::input::Frame adaptation.
    {
        Frame f{};
        f.movement = Vec{2.0f, 2.0f}; // over-unit -> normalized to unit disk
        f.lookDegrees = Vec{90.0f, -45.0f};
        f.held.set(index(Action::Walk));

        WalkInput out = adaptWalkInput(f);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.right, +kInvSqrt2, 1e-6);
        WI_REQUIRE_NEAR(out.forward, +kInvSqrt2, 1e-6);
        WI_REQUIRE(out.lookRight == 0.0f && out.lookUp == 0.0f);
        WI_REQUIRE_NEAR(out.lookYawDeltaRad, 0.5 * kPi, 1e-6);
        WI_REQUIRE_NEAR(out.lookPitchDeltaRad, -0.25 * kPi, 1e-6);
        WI_REQUIRE(!out.crouch && out.sprint && out.stance == WalkStance::Sprint);

        // Disable mapping Action::Walk to sprint.
        WalkInputConfig noWalkSprint{};
        noWalkSprint.frameWalkActionAsSprint = false;
        out = adaptWalkInput(f, noWalkSprint);
        WI_REQUIRE(!out.crouch && !out.sprint && out.stance == WalkStance::Normal);

        // Crouch overrides Walk/Sprint on Frame.
        f.held.set(index(Action::Crouch));
        out = adaptWalkInput(f);
        WI_REQUIRE(out.crouch && !out.sprint && out.stance == WalkStance::Crouch);

        // Pause shortcut Frame produces neutral zero WalkInput.
        const Frame pause = Frame::pauseShortcut(false);
        requireZeroWalkInput(adaptWalkInput(pause));
        f.requestPause = true;
        requireZeroWalkInput(adaptWalkInput(f));
    }
}

void testStatefulWalkInputAdapterToggles() {
    // Hold mode matches stateless adaptWalkInput.
    {
        WalkInputAdapter adapter{};
        WalkKeyboardInput kb{};
        kb.forward = true;
        kb.sprint = true;
        const WalkInput a = adapter.update(kb, 0.016f);
        const WalkInput b = adaptWalkInput(kb, 0.016f);
        WI_REQUIRE(a.forward == b.forward && a.right == b.right);
        WI_REQUIRE(a.crouch == b.crouch && a.sprint == b.sprint && a.stance == b.stance);
        WI_REQUIRE(!adapter.crouchLatched() && !adapter.sprintLatched());
    }

    // Toggle crouch and toggle sprint state transitions.
    {
        WalkInputConfig cfg{};
        cfg.toggleCrouch = true;
        cfg.toggleSprint = true;
        WalkInputAdapter adapter(cfg);

        WalkKeyboardInput kb{};
        // Tap sprint -> sprint latches.
        kb.sprint = true;
        WalkInput out = adapter.update(kb, 0.016f);
        WI_REQUIRE(!out.crouch && out.sprint && adapter.sprintLatched());

        // Holding sprint stays latched (no re-toggle while held).
        out = adapter.update(kb, 0.016f);
        WI_REQUIRE(!out.crouch && out.sprint && adapter.sprintLatched());

        // Releasing sprint keeps latch active.
        kb.sprint = false;
        out = adapter.update(kb, 0.016f);
        WI_REQUIRE(!out.crouch && out.sprint && adapter.sprintLatched());

        // Tapping crouch latches crouch AND clears sprint latch.
        kb.crouch = true;
        out = adapter.update(kb, 0.016f);
        WI_REQUIRE(out.crouch && !out.sprint && adapter.crouchLatched() && !adapter.sprintLatched());

        kb.crouch = false;
        out = adapter.update(kb, 0.016f);
        WI_REQUIRE(out.crouch && !out.sprint && adapter.crouchLatched());

        // Tapping sprint while crouched must NOT latch hidden sprint.
        kb.sprint = true;
        out = adapter.update(kb, 0.016f);
        WI_REQUIRE(out.crouch && !out.sprint && !adapter.sprintLatched());
        kb.sprint = false;
        adapter.update(kb, 0.016f);

        // Tapping crouch again unlatches crouch -> Normal stance (not hidden sprint).
        kb.crouch = true;
        out = adapter.update(kb, 0.016f);
        WI_REQUIRE(!out.crouch && !out.sprint && out.stance == WalkStance::Normal);
        WI_REQUIRE(!adapter.crouchLatched() && !adapter.sprintLatched());
        kb.crouch = false;
        adapter.update(kb, 0.016f);

        // Simultaneous crouch + sprint rising edges favor crouch.
        kb.crouch = true;
        kb.sprint = true;
        out = adapter.update(kb, 0.016f);
        WI_REQUIRE(out.crouch && !out.sprint && adapter.crouchLatched() && !adapter.sprintLatched());

        // Focus loss resets latches and outputs zero.
        WalkRawInput unfocused{};
        unfocused.focused = false;
        unfocused.keyboard.forward = true;
        out = adapter.update(unfocused, 0.016f);
        requireZeroWalkInput(out);
        WI_REQUIRE(!adapter.crouchLatched() && !adapter.sprintLatched());
    }

    // setConfig disabling toggle clears latch immediately, and Sample overload works.
    {
        WalkInputConfig cfg{};
        cfg.toggleCrouch = true;
        WalkInputAdapter adapter(cfg);

        Sample s{};
        s.desktop.set(index(Control::Ctrl));
        WI_REQUIRE(adapter.update(s, 0.016f).crouch);
        s.desktop.reset();
        WI_REQUIRE(adapter.update(s, 0.016f).crouch);
        WI_REQUIRE(adapter.crouchLatched());

        cfg.toggleCrouch = false;
        adapter.setConfig(cfg);
        WI_REQUIRE(!adapter.crouchLatched());
        WI_REQUIRE(!adapter.update(s, 0.016f).crouch);
    }
}

void testNonFiniteAndOverflowSafety() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float posInf = std::numeric_limits<float>::infinity();
    const float negInf = -posInf;
    const float maxF = (std::numeric_limits<float>::max)();

    // Non-finite inputs across keyboard, controller, and dt.
    {
        WalkRawInput raw{};
        raw.keyboard.mouseDelta = Vec{qnan, posInf};
        raw.controller.connected = true;
        raw.controller.leftStick = Vec{qnan, 0.5f};
        raw.controller.rightStick = Vec{negInf, qnan};

        for (const float badDt : {qnan, posInf, negInf, -1.0f}) {
            const WalkInput out = adaptWalkInput(raw, badDt);
            requireZeroWalkInput(out);
        }
    }

    // Huge finite inputs (FLT_MAX) remain finite and unit-disk clamped.
    {
        WalkInputConfig cfg{};
        cfg.mouseYawDegreesPerCount = 1000.0f;
        cfg.mousePitchDegreesPerCount = 1000.0f;

        WalkRawInput raw{};
        raw.keyboard.mouseDelta = Vec{maxF, -maxF};
        raw.controller.connected = true;
        raw.controller.leftStick = Vec{maxF, maxF};
        raw.controller.rightStick = Vec{-maxF, maxF};

        const WalkInput out = adaptWalkInput(raw, 0.05f, cfg);
        requireValidWalkInput(out);
        WI_REQUIRE_NEAR(out.right, +kInvSqrt2, 1e-6);
        WI_REQUIRE_NEAR(out.forward, +kInvSqrt2, 1e-6);
        WI_REQUIRE_NEAR(out.lookRight, -kInvSqrt2, 1e-6);
        WI_REQUIRE_NEAR(out.lookUp, +kInvSqrt2, 1e-6);
        WI_REQUIRE(out.lookYawDeltaRad > 0.0f);
        WI_REQUIRE(out.lookPitchDeltaRad < 0.0f);
    }

    // Negative / non-finite config rates and sensitivities sanitize to zero.
    {
        WalkInputConfig badCfg{};
        badCfg.sticks.moveDeadzone = qnan;
        badCfg.sticks.lookDeadzone = -0.5f;
        badCfg.sticks.yawPerSecond = -180.0f;
        badCfg.sticks.pitchPerSecond = qnan;
        badCfg.mouseYawDegreesPerCount = negInf;
        badCfg.mousePitchDegreesPerCount = -1.0f;
        badCfg.maxDtSeconds = qnan;

        WalkRawInput raw{};
        raw.keyboard.mouseDelta = Vec{50.0f, 50.0f};
        raw.controller.connected = true;
        raw.controller.leftStick = Vec{1.0f, 0.0f};
        raw.controller.rightStick = Vec{1.0f, 1.0f};

        const WalkInput out = adaptWalkInput(raw, 0.05f, badCfg);
        requireZeroWalkInput(out);
    }

    // Non-finite Frame fields sanitize cleanly.
    {
        Frame f{};
        f.movement = Vec{qnan, posInf};
        f.lookDegrees = Vec{negInf, qnan};
        requireZeroWalkInput(adaptWalkInput(f));

        f.movement = Vec{-0.0f, -0.0f};
        f.lookDegrees = Vec{-0.0f, -0.0f};
        requireZeroWalkInput(adaptWalkInput(f));
    }
}

} // namespace

int main() {
    try {
        testDefaultsAndIdle();
        testNormalizeStickAxis();
        testKeyboardWasdAndDiagonals();
        testCrouchAndSprintPriority();
        testRadialDeadzoneAndCurves();
        testAnalogControllerMovementAndLook();
        testKeyboardControllerPrecedenceAndMouseLook();
        testNativeInputSampleAndFrameAdapters();
        testStatefulWalkInputAdapterToggles();
        testNonFiniteAndOverflowSafety();
        std::cout << "walk_input_tests: all tests passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
