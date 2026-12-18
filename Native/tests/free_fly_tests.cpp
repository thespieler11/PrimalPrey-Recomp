#include "core/free_fly.hpp"
#include "core/camera.hpp"
#if defined(_WIN32)
#include "renderer/fly_window.hpp"
#endif

#include <array>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHalfPi = 0.5 * kPi;
constexpr double kSqrt2 = 1.41421356237309504880;
constexpr double kSqrt3 = 1.73205080756887729353;

// API contract checks.
static_assert(std::is_aggregate_v<pp::FlyPose>, "pp::FlyPose must be a C++17 aggregate");
static_assert(std::is_same_v<decltype(pp::FlyPose::x), float>, "FlyPose::x must be float");
static_assert(std::is_same_v<decltype(pp::FlyPose::y), float>, "FlyPose::y must be float");
static_assert(std::is_same_v<decltype(pp::FlyPose::z), float>, "FlyPose::z must be float");
static_assert(std::is_same_v<decltype(pp::FlyPose::yaw), float>, "FlyPose::yaw must be float");
static_assert(std::is_same_v<decltype(pp::FlyPose::pitch), float>, "FlyPose::pitch must be float");

static_assert(std::is_aggregate_v<pp::FlyInput>, "pp::FlyInput must be a C++17 aggregate");
static_assert(std::is_same_v<decltype(pp::FlyInput::forward), float>,
              "FlyInput::forward must be float");
static_assert(std::is_same_v<decltype(pp::FlyInput::right), float>,
              "FlyInput::right must be float");
static_assert(std::is_same_v<decltype(pp::FlyInput::up), float>,
              "FlyInput::up must be float");
static_assert(std::is_same_v<decltype(pp::FlyInput::mouseX), float>,
              "FlyInput::mouseX must be float");
static_assert(std::is_same_v<decltype(pp::FlyInput::mouseY), float>,
              "FlyInput::mouseY must be float");
static_assert(std::is_same_v<decltype(pp::FlyInput::fast), bool>,
              "FlyInput::fast must be bool");

static_assert(
    std::is_same_v<decltype(&pp::stepFly), void (*)(pp::FlyPose&, const pp::FlyInput&, float)>,
    "pp::stepFly must match void(FlyPose&, const FlyInput&, float)");

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

Vec3d toVec3d(const pp::FlyVec3& v) noexcept {
    return Vec3d{static_cast<double>(v.x), static_cast<double>(v.y), static_cast<double>(v.z)};
}

double dot3(Vec3d a, Vec3d b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3d cross3(Vec3d a, Vec3d b) noexcept {
    return Vec3d{
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

double len3(Vec3d v) noexcept {
    return std::sqrt(dot3(v, v));
}

Vec3d norm3(Vec3d v) noexcept {
    const double l = len3(v);
    return Vec3d{v.x / l, v.y / l, v.z / l};
}

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void requireCheck(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("free_fly test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("free_fly near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tol));
    }
}

#define PP_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define PP_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)

void requireFinitePose(const pp::FlyPose& pose) {
    PP_REQUIRE(std::isfinite(pose.x));
    PP_REQUIRE(std::isfinite(pose.y));
    PP_REQUIRE(std::isfinite(pose.z));
    PP_REQUIRE(std::isfinite(pose.yaw));
    PP_REQUIRE(std::isfinite(pose.pitch));
}

void testZeroDefaultsAndIdle() {
    const pp::FlyPose defaultPose{};
    PP_REQUIRE(defaultPose.x == 0.0f);
    PP_REQUIRE(defaultPose.y == 0.0f);
    PP_REQUIRE(defaultPose.z == 0.0f);
    PP_REQUIRE(defaultPose.yaw == 0.0f);
    PP_REQUIRE(defaultPose.pitch == 0.0f);

    const pp::FlyInput defaultInput{};
    PP_REQUIRE(defaultInput.forward == 0.0f);
    PP_REQUIRE(defaultInput.right == 0.0f);
    PP_REQUIRE(defaultInput.up == 0.0f);
    PP_REQUIRE(defaultInput.mouseX == 0.0f);
    PP_REQUIRE(defaultInput.mouseY == 0.0f);
    PP_REQUIRE(!defaultInput.fast);

    pp::FlyPose pose{};
    pp::stepFly(pose, pp::FlyInput{}, 0.05f);
    PP_REQUIRE(pose.x == 0.0f);
    PP_REQUIRE(pose.y == 0.0f);
    PP_REQUIRE(pose.z == 0.0f);
    PP_REQUIRE(pose.yaw == 0.0f);
    PP_REQUIRE(pose.pitch == 0.0f);

    pp::FlyPose saved{10.5f, -4.25f, 25.0f, 0.35f, -0.2f};
    const pp::FlyPose expected = saved;
    pp::stepFly(saved, pp::FlyInput{}, 0.016f);
    PP_REQUIRE_NEAR(saved.x, expected.x, 1e-6);
    PP_REQUIRE_NEAR(saved.y, expected.y, 1e-6);
    PP_REQUIRE_NEAR(saved.z, expected.z, 1e-6);
    PP_REQUIRE_NEAR(saved.yaw, expected.yaw, 1e-6);
    PP_REQUIRE_NEAR(saved.pitch, expected.pitch, 1e-6);
}

void testCameraAxisAlignment() {
    constexpr float dt = 0.05f;
    const double stepDist = static_cast<double>(pp::kDefaultFlyMoveSpeed) * static_cast<double>(dt);

    // At zero pose: +Z forward (W), +X right (D), +Y up (E), matching Native/core/camera.hpp.
    {
        pp::FlyPose p{};
        pp::FlyInput in{};
        in.forward = 1.0f; // W
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, 0.0, 1e-6);
        PP_REQUIRE_NEAR(p.y, 0.0, 1e-6);
        PP_REQUIRE_NEAR(p.z, stepDist, 1e-5);
    }
    {
        pp::FlyPose p{};
        pp::FlyInput in{};
        in.forward = -1.0f; // S
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, 0.0, 1e-6);
        PP_REQUIRE_NEAR(p.y, 0.0, 1e-6);
        PP_REQUIRE_NEAR(p.z, -stepDist, 1e-5);
    }
    {
        pp::FlyPose p{};
        pp::FlyInput in{};
        in.right = 1.0f; // D
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, stepDist, 1e-5);
        PP_REQUIRE_NEAR(p.y, 0.0, 1e-6);
        PP_REQUIRE_NEAR(p.z, 0.0, 1e-6);
    }
    {
        pp::FlyPose p{};
        pp::FlyInput in{};
        in.right = -1.0f; // A
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, -stepDist, 1e-5);
        PP_REQUIRE_NEAR(p.y, 0.0, 1e-6);
        PP_REQUIRE_NEAR(p.z, 0.0, 1e-6);
    }
    {
        pp::FlyPose p{};
        pp::FlyInput in{};
        in.up = 1.0f; // E
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, 0.0, 1e-6);
        PP_REQUIRE_NEAR(p.y, stepDist, 1e-5);
        PP_REQUIRE_NEAR(p.z, 0.0, 1e-6);
    }
    {
        pp::FlyPose p{};
        pp::FlyInput in{};
        in.up = -1.0f; // Q
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, 0.0, 1e-6);
        PP_REQUIRE_NEAR(p.y, -stepDist, 1e-5);
        PP_REQUIRE_NEAR(p.z, 0.0, 1e-6);
    }

    // Verify flyBasis matches Native/core/camera.cpp D3D LH cross-product construction across yaw/pitch.
    const pp::FlyBasis zeroBasis = pp::flyBasis(pp::FlyPose{});
    PP_REQUIRE_NEAR(zeroBasis.right.x, 1.0, 1e-6);
    PP_REQUIRE_NEAR(zeroBasis.right.y, 0.0, 1e-6);
    PP_REQUIRE_NEAR(zeroBasis.right.z, 0.0, 1e-6);
    PP_REQUIRE_NEAR(zeroBasis.up.x, 0.0, 1e-6);
    PP_REQUIRE_NEAR(zeroBasis.up.y, 1.0, 1e-6);
    PP_REQUIRE_NEAR(zeroBasis.up.z, 0.0, 1e-6);
    PP_REQUIRE_NEAR(zeroBasis.forward.x, 0.0, 1e-6);
    PP_REQUIRE_NEAR(zeroBasis.forward.y, 0.0, 1e-6);
    PP_REQUIRE_NEAR(zeroBasis.forward.z, 1.0, 1e-6);

    const std::array<float, 7> yaws = {
        static_cast<float>(-kPi),
        static_cast<float>(-kHalfPi),
        -0.7f,
        0.0f,
        0.4f,
        static_cast<float>(kHalfPi),
        2.3f,
    };
    const std::array<float, 7> pitches = {
        -pp::kDefaultFlyMaxPitchRadians,
        -0.8f,
        -0.2f,
        0.0f,
        0.35f,
        1.0f,
        pp::kDefaultFlyMaxPitchRadians,
    };
    const Vec3d worldUp{0.0, 1.0, 0.0};

    for (float yaw : yaws) {
        for (float pitch : pitches) {
            pp::FlyPose pose{};
            pose.yaw = yaw;
            pose.pitch = pitch;
            const pp::FlyBasis b = pp::flyBasis(pose);
            const Vec3d r = toVec3d(b.right);
            const Vec3d u = toVec3d(b.up);
            const Vec3d f = toVec3d(b.forward);

            // Orthonormality.
            PP_REQUIRE_NEAR(len3(r), 1.0, 1e-5);
            PP_REQUIRE_NEAR(len3(u), 1.0, 1e-5);
            PP_REQUIRE_NEAR(len3(f), 1.0, 1e-5);
            PP_REQUIRE_NEAR(dot3(r, u), 0.0, 1e-5);
            PP_REQUIRE_NEAR(dot3(r, f), 0.0, 1e-5);
            PP_REQUIRE_NEAR(dot3(u, f), 0.0, 1e-5);

            // Left-handed D3D basis matching Native/core/camera.cpp computeBasisD:
            //   right = normalize(worldUp x forward), up = normalize(forward x right).
            const Vec3d rawRight = cross3(worldUp, f);
            const double basisSine = len3(rawRight);
            PP_REQUIRE(basisSine > 1e-2); // far above camera.cpp kMinBasisSine (1e-6)
            const Vec3d refRight = norm3(rawRight);
            const Vec3d refUp = norm3(cross3(f, refRight));

            PP_REQUIRE_NEAR(r.x, refRight.x, 1e-5);
            PP_REQUIRE_NEAR(r.y, refRight.y, 1e-5);
            PP_REQUIRE_NEAR(r.z, refRight.z, 1e-5);
            PP_REQUIRE_NEAR(u.x, refUp.x, 1e-5);
            PP_REQUIRE_NEAR(u.y, refUp.y, 1e-5);
            PP_REQUIRE_NEAR(u.z, refUp.z, 1e-5);

            // Positive left-handed triple product: dot(cross(right, up), forward) == +1.
            PP_REQUIRE_NEAR(dot3(cross3(r, u), f), 1.0, 1e-5);
        }
    }
}

void testMouseLookAndRotatedMotion() {
    constexpr float dt = 0.05f;
    const double stepDist = static_cast<double>(pp::kDefaultFlyMoveSpeed) * static_cast<double>(dt);

    // Positive mouseX turns right (+yaw, +Z toward +X).
    {
        pp::FlyPose p{};
        pp::FlyInput look{};
        look.mouseX = 200.0f;
        pp::stepFly(p, look, dt);
        PP_REQUIRE_NEAR(p.yaw, 200.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity), 1e-6);
        PP_REQUIRE(p.yaw > 0.0f);
        PP_REQUIRE_NEAR(p.pitch, 0.0, 1e-6);
        const pp::FlyBasis b = pp::flyBasis(p);
        PP_REQUIRE(b.forward.x > 0.0f);
        PP_REQUIRE(b.forward.z > 0.0f);

        pp::FlyInput moveW{};
        moveW.forward = 1.0f;
        pp::stepFly(p, moveW, dt);
        PP_REQUIRE(p.x > 0.0f);
        PP_REQUIRE_NEAR(p.y, 0.0, 1e-6);
        PP_REQUIRE(p.z > 0.0f);
    }

    // Negative mouseX turns left (-yaw, +Z toward -X).
    {
        pp::FlyPose p{};
        pp::FlyInput look{};
        look.mouseX = -200.0f;
        pp::stepFly(p, look, dt);
        PP_REQUIRE(p.yaw < 0.0f);
        const pp::FlyBasis b = pp::flyBasis(p);
        PP_REQUIRE(b.forward.x < 0.0f);
    }

    // At yaw = +pi/2 (turned 90 deg right, facing +X): W -> +X, D -> -Z, E -> +Y.
    {
        pp::FlyPose p{};
        p.yaw = static_cast<float>(kHalfPi);
        pp::FlyInput in{};
        in.forward = 1.0f;
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, stepDist, 1e-5);
        PP_REQUIRE_NEAR(p.y, 0.0, 1e-5);
        PP_REQUIRE_NEAR(p.z, 0.0, 1e-5);
    }
    {
        pp::FlyPose p{};
        p.yaw = static_cast<float>(kHalfPi);
        pp::FlyInput in{};
        in.right = 1.0f;
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, 0.0, 1e-5);
        PP_REQUIRE_NEAR(p.y, 0.0, 1e-5);
        PP_REQUIRE_NEAR(p.z, -stepDist, 1e-5);
    }

    // At yaw = -pi/2 (facing -X): W -> -X, D -> +Z.
    {
        pp::FlyPose p{};
        p.yaw = static_cast<float>(-kHalfPi);
        pp::FlyInput in{};
        in.forward = 1.0f;
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, -stepDist, 1e-5);
        PP_REQUIRE_NEAR(p.z, 0.0, 1e-5);

        p = pp::FlyPose{};
        p.yaw = static_cast<float>(-kHalfPi);
        in = pp::FlyInput{};
        in.right = 1.0f;
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, 0.0, 1e-5);
        PP_REQUIRE_NEAR(p.z, stepDist, 1e-5);
    }

    // At yaw = pi (facing -Z): W -> -Z, D -> -X.
    {
        pp::FlyPose p{};
        p.yaw = static_cast<float>(kPi);
        pp::FlyInput in{};
        in.forward = 1.0f;
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, 0.0, 1e-5);
        PP_REQUIRE_NEAR(p.z, -stepDist, 1e-5);

        p = pp::FlyPose{};
        p.yaw = static_cast<float>(kPi);
        in = pp::FlyInput{};
        in.right = 1.0f;
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, -stepDist, 1e-5);
        PP_REQUIRE_NEAR(p.z, 0.0, 1e-5);
    }

    // Positive mouseY looks down (-pitch, forward.y < 0); W moves forward and down.
    {
        pp::FlyPose p{};
        pp::FlyInput lookDown{};
        lookDown.mouseY = 200.0f;
        pp::stepFly(p, lookDown, dt);
        PP_REQUIRE_NEAR(p.pitch, -200.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity), 1e-6);
        PP_REQUIRE(p.pitch < 0.0f);
        const pp::FlyBasis b = pp::flyBasis(p);
        PP_REQUIRE(b.forward.y < 0.0f);

        pp::FlyInput moveW{};
        moveW.forward = 1.0f;
        pp::stepFly(p, moveW, dt);
        PP_REQUIRE_NEAR(p.x, 0.0, 1e-6);
        PP_REQUIRE(p.y < 0.0f);
        PP_REQUIRE(p.z > 0.0f);
        PP_REQUIRE_NEAR(len3(Vec3d{p.x, p.y, p.z}), stepDist, 1e-5);
    }

    // Negative mouseY looks up (+pitch, forward.y > 0); W moves forward and up.
    {
        pp::FlyPose p{};
        pp::FlyInput lookUp{};
        lookUp.mouseY = -200.0f;
        pp::stepFly(p, lookUp, dt);
        PP_REQUIRE(p.pitch > 0.0f);
        const pp::FlyBasis b = pp::flyBasis(p);
        PP_REQUIRE(b.forward.y > 0.0f);

        pp::FlyInput moveW{};
        moveW.forward = 1.0f;
        pp::stepFly(p, moveW, dt);
        PP_REQUIRE(p.y > 0.0f);
        PP_REQUIRE(p.z > 0.0f);
        PP_REQUIRE_NEAR(len3(Vec3d{p.x, p.y, p.z}), stepDist, 1e-5);
    }

    // With non-zero pitch: D stays horizontal (dy == 0) and E rises strictly along world +Y.
    for (float pitch : {-0.75f, 0.75f}) {
        pp::FlyPose pRight{0.0f, 0.0f, 0.0f, 0.6f, pitch};
        pp::FlyInput inD{};
        inD.right = 1.0f;
        pp::stepFly(pRight, inD, dt);
        PP_REQUIRE_NEAR(pRight.y, 0.0, 1e-6);
        PP_REQUIRE_NEAR(len3(Vec3d{pRight.x, pRight.y, pRight.z}), stepDist, 1e-5);

        pp::FlyPose pUp{0.0f, 0.0f, 0.0f, 0.6f, pitch};
        pp::FlyInput inE{};
        inE.up = 1.0f;
        pp::stepFly(pUp, inE, dt);
        PP_REQUIRE_NEAR(pUp.x, 0.0, 1e-6);
        PP_REQUIRE_NEAR(pUp.y, stepDist, 1e-5);
        PP_REQUIRE_NEAR(pUp.z, 0.0, 1e-6);
    }

    // Yaw wraps cleanly into [-pi, pi] across multiple revolutions.
    {
        pp::FlyPose p{};
        const double fullTurnMouse = (2.0 * kPi) / static_cast<double>(pp::kDefaultFlyMouseSensitivity);
        pp::FlyInput spin{};
        spin.mouseX = static_cast<float>(3.0 * fullTurnMouse + 100.0);
        pp::stepFly(p, spin, dt);
        PP_REQUIRE(p.yaw >= static_cast<float>(-kPi) - 1e-5f);
        PP_REQUIRE(p.yaw <= static_cast<float>(kPi) + 1e-5f);
        PP_REQUIRE_NEAR(p.yaw, 100.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity), 1e-4);
    }
}

void testFastShift() {
    constexpr float dt = 0.05f;
    const double slowDist = static_cast<double>(pp::kDefaultFlyMoveSpeed) * static_cast<double>(dt);
    const double fastDist = slowDist * static_cast<double>(pp::kDefaultFlyFastMultiplier);

    // Cardinal fast motion.
    {
        pp::FlyPose slowPose{};
        pp::FlyPose fastPose{};
        pp::FlyInput in{};
        in.forward = 1.0f;
        pp::stepFly(slowPose, in, dt);
        in.fast = true;
        pp::stepFly(fastPose, in, dt);
        PP_REQUIRE_NEAR(slowPose.z, slowDist, 1e-5);
        PP_REQUIRE_NEAR(fastPose.z, fastDist, 1e-5);
        PP_REQUIRE_NEAR(fastPose.z / slowPose.z, pp::kDefaultFlyFastMultiplier, 1e-5);
    }

    // Fast shift must NOT scale mouse look rotation.
    {
        pp::FlyPose slowPose{};
        pp::FlyPose fastPose{};
        pp::FlyInput in{};
        in.mouseX = 150.0f;
        in.mouseY = -80.0f;
        in.fast = false;
        pp::stepFly(slowPose, in, dt);
        in.fast = true;
        pp::stepFly(fastPose, in, dt);
        PP_REQUIRE_NEAR(fastPose.yaw, slowPose.yaw, 1e-6);
        PP_REQUIRE_NEAR(fastPose.pitch, slowPose.pitch, 1e-6);
    }
}

void testDiagonalNormalization() {
    constexpr float dt = 0.05f;
    const double baseDist = static_cast<double>(pp::kDefaultFlyMoveSpeed) * static_cast<double>(dt);
    const double fastDist = baseDist * static_cast<double>(pp::kDefaultFlyFastMultiplier);

    // 2D horizontal diagonal (W + D) at zero pose.
    {
        pp::FlyPose p{};
        pp::FlyInput in{};
        in.forward = 1.0f;
        in.right = 1.0f;
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, baseDist / kSqrt2, 1e-5);
        PP_REQUIRE_NEAR(p.y, 0.0, 1e-6);
        PP_REQUIRE_NEAR(p.z, baseDist / kSqrt2, 1e-5);
        PP_REQUIRE_NEAR(len3(Vec3d{p.x, p.y, p.z}), baseDist, 1e-5);
    }

    // 2D vertical diagonals (W + E) and (D + E) at zero pose.
    {
        pp::FlyPose pWE{};
        pp::FlyInput inWE{};
        inWE.forward = 1.0f;
        inWE.up = 1.0f;
        pp::stepFly(pWE, inWE, dt);
        PP_REQUIRE_NEAR(pWE.y, baseDist / kSqrt2, 1e-5);
        PP_REQUIRE_NEAR(pWE.z, baseDist / kSqrt2, 1e-5);
        PP_REQUIRE_NEAR(len3(Vec3d{pWE.x, pWE.y, pWE.z}), baseDist, 1e-5);

        pp::FlyPose pDE{};
        pp::FlyInput inDE{};
        inDE.right = -1.0f;
        inDE.up = -1.0f;
        pp::stepFly(pDE, inDE, dt);
        PP_REQUIRE_NEAR(pDE.x, -baseDist / kSqrt2, 1e-5);
        PP_REQUIRE_NEAR(pDE.y, -baseDist / kSqrt2, 1e-5);
        PP_REQUIRE_NEAR(len3(Vec3d{pDE.x, pDE.y, pDE.z}), baseDist, 1e-5);
    }

    // 3D diagonal (W + D + E) and (S + A + Q) at zero pose.
    {
        pp::FlyPose p{};
        pp::FlyInput in{};
        in.forward = 1.0f;
        in.right = 1.0f;
        in.up = 1.0f;
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(p.x, baseDist / kSqrt3, 1e-5);
        PP_REQUIRE_NEAR(p.y, baseDist / kSqrt3, 1e-5);
        PP_REQUIRE_NEAR(p.z, baseDist / kSqrt3, 1e-5);
        PP_REQUIRE_NEAR(len3(Vec3d{p.x, p.y, p.z}), baseDist, 1e-5);

        pp::FlyPose pNeg{};
        pp::FlyInput inNeg{};
        inNeg.forward = -1.0f;
        inNeg.right = -1.0f;
        inNeg.up = -1.0f;
        pp::stepFly(pNeg, inNeg, dt);
        PP_REQUIRE_NEAR(pNeg.x, -baseDist / kSqrt3, 1e-5);
        PP_REQUIRE_NEAR(pNeg.y, -baseDist / kSqrt3, 1e-5);
        PP_REQUIRE_NEAR(pNeg.z, -baseDist / kSqrt3, 1e-5);
        PP_REQUIRE_NEAR(len3(Vec3d{pNeg.x, pNeg.y, pNeg.z}), baseDist, 1e-5);
    }

    // Pitched and yawed diagonals (including W+E while pitched up 45 deg): speed stays capped at baseDist.
    {
        pp::FlyPose p{0.0f, 0.0f, 0.0f, 0.85f, 0.78539816f};
        pp::FlyInput in{};
        in.forward = 1.0f;
        in.up = 1.0f;
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(len3(Vec3d{p.x, p.y, p.z}), baseDist, 1e-5);
    }
    {
        pp::FlyPose p{0.0f, 0.0f, 0.0f, -1.1f, -0.6f};
        pp::FlyInput in{};
        in.forward = 1.0f;
        in.right = 1.0f;
        in.up = 1.0f;
        in.fast = true;
        pp::stepFly(p, in, dt);
        PP_REQUIRE_NEAR(len3(Vec3d{p.x, p.y, p.z}), fastDist, 1e-4);
    }

    // Analog sub-unit inputs remain proportional; over-unit inputs clamp to unit speed.
    {
        pp::FlyPose pHalf{};
        pp::FlyInput inHalf{};
        inHalf.forward = 0.5f;
        pp::stepFly(pHalf, inHalf, dt);
        PP_REQUIRE_NEAR(pHalf.z, 0.5 * baseDist, 1e-5);

        pp::FlyPose pAnalogDiag{};
        pp::FlyInput inAnalogDiag{};
        inAnalogDiag.forward = 0.3f;
        inAnalogDiag.right = 0.4f;
        pp::stepFly(pAnalogDiag, inAnalogDiag, dt);
        PP_REQUIRE_NEAR(pAnalogDiag.z, 0.3 * baseDist, 1e-5);
        PP_REQUIRE_NEAR(pAnalogDiag.x, 0.4 * baseDist, 1e-5);
        PP_REQUIRE_NEAR(len3(Vec3d{pAnalogDiag.x, pAnalogDiag.y, pAnalogDiag.z}), 0.5 * baseDist, 1e-5);

        pp::FlyPose pOver{};
        pp::FlyInput inOver{};
        inOver.forward = 2.0f;
        inOver.right = 2.0f;
        pp::stepFly(pOver, inOver, dt);
        PP_REQUIRE_NEAR(len3(Vec3d{pOver.x, pOver.y, pOver.z}), baseDist, 1e-5);
    }
}

void testFrameIndependence() {
    // Compare 10 Hz (0.1s), 60 Hz, 120 Hz, and irregular dt steps over 1.0s total duration.
    const pp::FlyPose startPose{3.0f, -2.0f, 5.0f, 0.72f, -0.31f};
    pp::FlyInput moveIn{};
    moveIn.forward = 1.0f;
    moveIn.right = -1.0f;
    moveIn.up = 1.0f;
    moveIn.fast = true;

    pp::FlyPose p10 = startPose;
    for (int i = 0; i < 10; ++i) {
        pp::stepFly(p10, moveIn, 0.1f);
    }

    pp::FlyPose p60 = startPose;
    for (int i = 0; i < 60; ++i) {
        pp::stepFly(p60, moveIn, 1.0f / 60.0f);
    }

    pp::FlyPose p120 = startPose;
    for (int i = 0; i < 120; ++i) {
        pp::stepFly(p120, moveIn, 1.0f / 120.0f);
    }

    const std::array<float, 20> irregularDts = {
        0.004f, 0.033f, 0.016f, 0.095f, 0.012f,
        0.050f, 0.025f, 0.075f, 0.010f, 0.080f,
        0.005f, 0.045f, 0.090f, 0.060f, 0.040f,
        0.020f, 0.070f, 0.085f, 0.095f, 0.090f,
    }; // sum == 1.000s, every entry <= 0.1s
    pp::FlyPose pVar = startPose;
    for (float dt : irregularDts) {
        pp::stepFly(pVar, moveIn, dt);
    }

    // Independent analytical distance = kDefaultFlyMoveSpeed * kDefaultFlyFastMultiplier * 1.0s.
    const double expectedTotalDist =
        static_cast<double>(pp::kDefaultFlyMoveSpeed) *
        static_cast<double>(pp::kDefaultFlyFastMultiplier);

    for (const pp::FlyPose& actual : {p10, p60, p120, pVar}) {
        PP_REQUIRE_NEAR(actual.x, p10.x, 1e-3);
        PP_REQUIRE_NEAR(actual.y, p10.y, 1e-3);
        PP_REQUIRE_NEAR(actual.z, p10.z, 1e-3);
        const Vec3d delta{
            static_cast<double>(actual.x) - static_cast<double>(startPose.x),
            static_cast<double>(actual.y) - static_cast<double>(startPose.y),
            static_cast<double>(actual.z) - static_cast<double>(startPose.z),
        };
        PP_REQUIRE_NEAR(len3(delta), expectedTotalDist, 1e-3);
    }

    // Mouse deltas are independent of dtSeconds.
    pp::FlyPose mRef{};
    pp::FlyInput mIn{};
    mIn.mouseX = 120.0f;
    mIn.mouseY = -60.0f;
    pp::stepFly(mRef, mIn, 0.016f);

    for (float dt : {0.0f, 0.004f, 0.05f, 0.1f, 5.0f}) {
        pp::FlyPose mTest{};
        pp::stepFly(mTest, mIn, dt);
        PP_REQUIRE_NEAR(mTest.yaw, mRef.yaw, 1e-6);
        PP_REQUIRE_NEAR(mTest.pitch, mRef.pitch, 1e-6);
    }

    // Splitting mouse delta across N frames equals applying it in one frame.
    pp::FlyPose mSplit{};
    pp::FlyInput mSub{};
    mSub.mouseX = 6.0f;
    mSub.mouseY = -3.0f;
    for (int i = 0; i < 20; ++i) {
        pp::stepFly(mSplit, mSub, 0.005f);
    }
    PP_REQUIRE_NEAR(mSplit.yaw, mRef.yaw, 1e-5);
    PP_REQUIRE_NEAR(mSplit.pitch, mRef.pitch, 1e-5);
}

void testDtAndPitchClamping() {
    pp::FlyInput moveIn{};
    moveIn.forward = 1.0f;
    moveIn.right = 1.0f;
    moveIn.up = 1.0f;

    // Zero and negative dt produce no translation.
    for (float dt : {0.0f, -0.001f, -0.5f, -1000.0f}) {
        pp::FlyPose p{1.0f, 2.0f, 3.0f, 0.25f, -0.15f};
        pp::stepFly(p, moveIn, dt);
        PP_REQUIRE_NEAR(p.x, 1.0, 1e-6);
        PP_REQUIRE_NEAR(p.y, 2.0, 1e-6);
        PP_REQUIRE_NEAR(p.z, 3.0, 1e-6);
    }

    // Oversized dt clamps to kDefaultFlyMaxDtSeconds.
    pp::FlyPose pCap{};
    pp::stepFly(pCap, moveIn, pp::kDefaultFlyMaxDtSeconds);
    for (float hugeDt : {0.25f, 1.0f, 10.0f, 1e6f}) {
        pp::FlyPose pHuge{};
        pp::stepFly(pHuge, moveIn, hugeDt);
        PP_REQUIRE_NEAR(pHuge.x, pCap.x, 1e-6);
        PP_REQUIRE_NEAR(pHuge.y, pCap.y, 1e-6);
        PP_REQUIRE_NEAR(pHuge.z, pCap.z, 1e-6);
    }

    // Extreme mouseY clamps pitch to [-kDefaultFlyMaxPitchRadians, +kDefaultFlyMaxPitchRadians].
    {
        pp::FlyPose pDown{};
        pp::FlyInput hugeDown{};
        hugeDown.mouseY = 100000.0f;
        pp::stepFly(pDown, hugeDown, 0.016f);
        PP_REQUIRE_NEAR(pDown.pitch, -pp::kDefaultFlyMaxPitchRadians, 1e-6);
        PP_REQUIRE(pDown.pitch > static_cast<float>(-kHalfPi));

        // Immediately pitch back up without windup lag.
        pp::FlyInput backUp{};
        backUp.mouseY = -100.0f;
        pp::stepFly(pDown, backUp, 0.016f);
        PP_REQUIRE_NEAR(
            pDown.pitch,
            -static_cast<double>(pp::kDefaultFlyMaxPitchRadians) +
                100.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity),
            1e-5);
    }
    {
        pp::FlyPose pUp{};
        pp::FlyInput hugeUp{};
        hugeUp.mouseY = -100000.0f;
        pp::stepFly(pUp, hugeUp, 0.016f);
        PP_REQUIRE_NEAR(pUp.pitch, pp::kDefaultFlyMaxPitchRadians, 1e-6);
        PP_REQUIRE(pUp.pitch < static_cast<float>(kHalfPi));
    }

    // Pre-existing out-of-range pose.pitch is clamped even on an idle zero-dt step.
    {
        pp::FlyPose pHigh{0.0f, 0.0f, 0.0f, 0.0f, 3.0f};
        pp::stepFly(pHigh, pp::FlyInput{}, 0.0f);
        PP_REQUIRE_NEAR(pHigh.pitch, pp::kDefaultFlyMaxPitchRadians, 1e-6);

        pp::FlyPose pLow{0.0f, 0.0f, 0.0f, 0.0f, -2.5f};
        pp::stepFly(pLow, pp::FlyInput{}, 0.0f);
        PP_REQUIRE_NEAR(pLow.pitch, -pp::kDefaultFlyMaxPitchRadians, 1e-6);
    }
}

void testNonFiniteSafety() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float posInf = std::numeric_limits<float>::infinity();
    const float negInf = -posInf;

    // Non-finite dt must not corrupt pose or teleport.
    for (float badDt : {qnan, posInf, negInf}) {
        pp::FlyPose p{4.0f, 5.0f, 6.0f, 0.1f, 0.2f};
        pp::FlyInput in{};
        in.forward = 1.0f;
        pp::stepFly(p, in, badDt);
        requireFinitePose(p);
        PP_REQUIRE_NEAR(p.x, 4.0, 1e-6);
        PP_REQUIRE_NEAR(p.y, 5.0, 1e-6);
        PP_REQUIRE_NEAR(p.z, 6.0, 1e-6);
    }

    // Non-finite input axes and mouse deltas are sanitized to zero.
    {
        pp::FlyPose p{1.0f, 2.0f, 3.0f, 0.4f, -0.3f};
        pp::FlyInput badIn{qnan, posInf, negInf, qnan, posInf, true};
        pp::stepFly(p, badIn, 0.05f);
        requireFinitePose(p);
        PP_REQUIRE_NEAR(p.x, 1.0, 1e-6);
        PP_REQUIRE_NEAR(p.y, 2.0, 1e-6);
        PP_REQUIRE_NEAR(p.z, 3.0, 1e-6);
        PP_REQUIRE_NEAR(p.yaw, 0.4, 1e-6);
        PP_REQUIRE_NEAR(p.pitch, -0.3, 1e-6);
    }

    // Non-finite pre-existing pose fields are sanitized to finite values.
    {
        pp::FlyPose badPose{qnan, posInf, negInf, qnan, posInf};
        pp::stepFly(badPose, pp::FlyInput{}, 0.016f);
        requireFinitePose(badPose);
        PP_REQUIRE(std::abs(badPose.pitch) <= pp::kDefaultFlyMaxPitchRadians);
    }
}

void testCustomConfig() {
    pp::FlyConfig cfg{};
    cfg.moveSpeed = 10.0f;
    cfg.fastMultiplier = 5.0f;
    cfg.mouseSensitivity = 0.01f;
    cfg.maxDtSeconds = 0.2f;
    cfg.maxPitchRadians = 1.0f;

    pp::FlyPose p{};
    pp::FlyInput in{};
    in.forward = 1.0f;
    in.mouseX = 50.0f;
    in.mouseY = 500.0f; // clamps to -1.0 rad
    in.fast = true;
    pp::stepFlyWithConfig(p, in, 0.5f, cfg); // dt clamps to 0.2s -> distance = 50 * 0.2 = 10

    PP_REQUIRE_NEAR(p.yaw, 0.5, 1e-6);
    PP_REQUIRE_NEAR(p.pitch, -1.0, 1e-6);
    PP_REQUIRE_NEAR(len3(Vec3d{p.x, p.y, p.z}), 10.0, 1e-5);

    // Unsafe config values (negative or >= pi/2 pitch) clamp safely without NaN/singularity.
    pp::FlyConfig badCfg{};
    badCfg.moveSpeed = -5.0f;
    badCfg.fastMultiplier = std::numeric_limits<float>::quiet_NaN();
    badCfg.mouseSensitivity = -1.0f;
    badCfg.maxDtSeconds = -0.1f;
    badCfg.maxPitchRadians = 2.0f; // > pi/2, clamped strictly below pi/2

    pp::FlyPose pSafe{0.0f, 0.0f, 0.0f, 0.0f, 2.0f};
    pp::stepFlyWithConfig(pSafe, in, 0.05f, badCfg);
    requireFinitePose(pSafe);
    PP_REQUIRE(pSafe.pitch < static_cast<float>(kHalfPi));
    PP_REQUIRE_NEAR(pSafe.x, 0.0, 1e-6);
    PP_REQUIRE_NEAR(pSafe.y, 0.0, 1e-6);
    PP_REQUIRE_NEAR(pSafe.z, 0.0, 1e-6);
}

void testScalarHelpersAndCanonicalization() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float posInf = std::numeric_limits<float>::infinity();
    const float negInf = -posInf;
    const float fltMax = (std::numeric_limits<float>::max)();

    // Direct pp::clampFlyPitch checks.
    PP_REQUIRE_NEAR(pp::clampFlyPitch(0.5f), 0.5, 1e-6);
    PP_REQUIRE_NEAR(pp::clampFlyPitch(3.0f), pp::kDefaultFlyMaxPitchRadians, 1e-6);
    PP_REQUIRE_NEAR(pp::clampFlyPitch(-3.0f), -pp::kDefaultFlyMaxPitchRadians, 1e-6);
    PP_REQUIRE_NEAR(pp::clampFlyPitch(1.56f, 1.565f), 1.56, 1e-6);
    PP_REQUIRE_NEAR(pp::clampFlyPitch(-1.56f, 1.565f), -1.56, 1e-6);

    const float hardMaxHi = pp::clampFlyPitch(2.0f, 2.0f);
    const float hardMaxLo = pp::clampFlyPitch(-2.0f, 2.0f);
    PP_REQUIRE_NEAR(hardMaxHi, pp::detail::kFlyHardMaxPitchRadians, 1e-6);
    PP_REQUIRE_NEAR(hardMaxLo, -pp::detail::kFlyHardMaxPitchRadians, 1e-6);
    PP_REQUIRE(hardMaxHi < static_cast<float>(kHalfPi));
    PP_REQUIRE(hardMaxLo > static_cast<float>(-kHalfPi));

    for (float badPitch : {-0.0f, qnan, posInf, negInf}) {
        const float out = pp::clampFlyPitch(badPitch);
        PP_REQUIRE(out == 0.0f && !std::signbit(out));
    }
    for (float badLimit : {-1.0f, 0.0f, -0.0f, qnan, posInf, negInf}) {
        const float out = pp::clampFlyPitch(0.5f, badLimit);
        PP_REQUIRE(out == 0.0f && !std::signbit(out));
    }

    // Direct pp::wrapFlyYaw checks.
    PP_REQUIRE_NEAR(pp::wrapFlyYaw(0.5f), 0.5, 1e-6);
    PP_REQUIRE_NEAR(pp::wrapFlyYaw(static_cast<float>(2.0 * kPi + 0.25)), 0.25, 1e-5);
    PP_REQUIRE_NEAR(pp::wrapFlyYaw(static_cast<float>(-2.0 * kPi - 0.25)), -0.25, 1e-5);
    for (float badYaw : {-0.0f, qnan, posInf, negInf}) {
        const float out = pp::wrapFlyYaw(badYaw);
        PP_REQUIRE(out == 0.0f && !std::signbit(out));
    }
    // Regression: wrapFlyYaw must stay within [-kPi, +kPi] after binary32 narrowing and be
    // bitwise idempotent across the +/-pi seam (e.g., +/-3*pi previously narrowed past +/-pi
    // and flipped sign by 2*pi on a second wrap).
    for (float seamYaw : {
             static_cast<float>(kPi),
             static_cast<float>(-kPi),
             static_cast<float>(3.0 * kPi),
             static_cast<float>(-3.0 * kPi),
             static_cast<float>(5.0 * kPi),
             static_cast<float>(-5.0 * kPi),
         }) {
        const float once = pp::wrapFlyYaw(seamYaw);
        const float twice = pp::wrapFlyYaw(once);
        PP_REQUIRE(std::isfinite(once));
        PP_REQUIRE(std::abs(static_cast<double>(once)) <= kPi);
        PP_REQUIRE(twice == once && std::signbit(twice) == std::signbit(once));
    }

    // Direct pp::clampFlyDt checks.
    PP_REQUIRE_NEAR(pp::clampFlyDt(0.05f), 0.05, 1e-6);
    PP_REQUIRE_NEAR(pp::clampFlyDt(0.5f), pp::kDefaultFlyMaxDtSeconds, 1e-6);
    PP_REQUIRE_NEAR(pp::clampFlyDt(0.5f, 0.25f), 0.25, 1e-6);
    for (float badDt : {-1.0f, 0.0f, -0.0f, qnan, posInf, negInf}) {
        const float out = pp::clampFlyDt(badDt);
        PP_REQUIRE(out == 0.0f && !std::signbit(out));
    }
    for (float badCap : {-0.1f, 0.0f, -0.0f, qnan, posInf, negInf}) {
        const float out = pp::clampFlyDt(0.05f, badCap);
        PP_REQUIRE(out == 0.0f && !std::signbit(out));
    }

    // -0.0f canonicalization across flyBasis and stepFly (zero-dt and active-dt paths).
    {
        const pp::FlyBasis b = pp::flyBasis(pp::FlyPose{0.0f, 0.0f, 0.0f, -0.0f, -0.0f});
        PP_REQUIRE(!std::signbit(b.right.x) && !std::signbit(b.right.y) && !std::signbit(b.right.z));
        PP_REQUIRE(!std::signbit(b.up.x) && !std::signbit(b.up.y) && !std::signbit(b.up.z));
        PP_REQUIRE(!std::signbit(b.forward.x) && !std::signbit(b.forward.y) &&
                   !std::signbit(b.forward.z));

        for (float dt : {0.0f, 0.05f}) {
            pp::FlyPose p{-0.0f, -0.0f, -0.0f, -0.0f, -0.0f};
            pp::stepFly(p, pp::FlyInput{}, dt);
            PP_REQUIRE(p.x == 0.0f && !std::signbit(p.x));
            PP_REQUIRE(p.y == 0.0f && !std::signbit(p.y));
            PP_REQUIRE(p.z == 0.0f && !std::signbit(p.z));
            PP_REQUIRE(p.yaw == 0.0f && !std::signbit(p.yaw));
            PP_REQUIRE(p.pitch == 0.0f && !std::signbit(p.pitch));
        }
    }

    // float::max translation overflow falls back cleanly to prior finite coordinates.
    {
        pp::FlyConfig hugeCfg{};
        hugeCfg.moveSpeed = fltMax;
        hugeCfg.fastMultiplier = 10.0f;

        pp::FlyPose p{fltMax, -fltMax, fltMax, 0.0f, 0.0f};
        pp::FlyInput in{};
        in.forward = 1.0f;
        in.right = 1.0f;
        in.up = -1.0f;
        in.fast = true;
        pp::stepFlyWithConfig(p, in, 0.1f, hugeCfg);
        requireFinitePose(p);
        PP_REQUIRE(p.x == fltMax);
        PP_REQUIRE(p.y == -fltMax);
        PP_REQUIRE(p.z == fltMax);
    }
    {
        pp::FlyConfig hugeCfg{};
        hugeCfg.moveSpeed = 1.0e38f;
        hugeCfg.fastMultiplier = 100.0f;

        pp::FlyPose p{12.5f, -7.25f, 3.5f, 0.0f, 0.0f};
        pp::FlyInput in{};
        in.forward = 1.0f;
        in.fast = true;
        pp::stepFlyWithConfig(p, in, 0.1f, hugeCfg);
        requireFinitePose(p);
        PP_REQUIRE_NEAR(p.x, 12.5, 1e-6);
        PP_REQUIRE_NEAR(p.y, -7.25, 1e-6);
        PP_REQUIRE_NEAR(p.z, 3.5, 1e-6);
    }
}

void testFlyBasisCameraParityAndHighPitch() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float posInf = std::numeric_limits<float>::infinity();
    const float negInf = -posInf;
    const float hardMax = static_cast<float>(pp::detail::kFlyHardMaxPitchRadians);

    // Direct cross-check against Native/core/camera.hpp pp::computeCameraBasis across
    // standard pitches, high custom pitches (89..89.94 deg), and clamped out-of-range pitches.
    const std::array<float, 7> yaws = {
        static_cast<float>(-kPi),
        static_cast<float>(-kHalfPi),
        -0.7f,
        0.0f,
        0.4f,
        static_cast<float>(kHalfPi),
        2.3f,
    };
    const std::array<float, 11> pitches = {
        -2.0f,
        -hardMax,
        -1.56f,
        -pp::kDefaultFlyMaxPitchRadians,
        -0.5f,
        0.0f,
        0.5f,
        pp::kDefaultFlyMaxPitchRadians,
        1.56f,
        hardMax,
        2.0f,
    };

    for (float yaw : yaws) {
        for (float pitch : pitches) {
            pp::FlyPose pose{};
            pose.yaw = yaw;
            pose.pitch = pitch;
            const pp::FlyBasis fb = pp::flyBasis(pose);

            pp::CameraPose camPose{};
            camPose.eye = pp::Point{1.0f, 2.0f, 3.0f};
            camPose.lookDirection = pp::Point{fb.forward.x, fb.forward.y, fb.forward.z};
            camPose.up = pp::Point{0.0f, 1.0f, 0.0f};
            camPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

            const pp::CameraBasis cb = pp::computeCameraBasis(camPose);
            PP_REQUIRE_NEAR(fb.right.x, cb.right.x, 1e-5);
            PP_REQUIRE_NEAR(fb.right.y, cb.right.y, 1e-5);
            PP_REQUIRE_NEAR(fb.right.z, cb.right.z, 1e-5);
            PP_REQUIRE_NEAR(fb.up.x, cb.up.x, 1e-5);
            PP_REQUIRE_NEAR(fb.up.y, cb.up.y, 1e-5);
            PP_REQUIRE_NEAR(fb.up.z, cb.up.z, 1e-5);
            PP_REQUIRE_NEAR(fb.forward.x, cb.forward.x, 1e-5);
            PP_REQUIRE_NEAR(fb.forward.y, cb.forward.y, 1e-5);
            PP_REQUIRE_NEAR(fb.forward.z, cb.forward.z, 1e-5);
        }
    }

    // Non-finite angles passed directly to flyBasis sanitize cleanly and remain camera-valid.
    {
        const pp::FlyBasis fb = pp::flyBasis(pp::FlyPose{0.0f, 0.0f, 0.0f, qnan, posInf});
        pp::CameraPose camPose{};
        camPose.eye = pp::Point{0.0f, 0.0f, 0.0f};
        camPose.lookDirection = pp::Point{fb.forward.x, fb.forward.y, fb.forward.z};
        camPose.up = pp::Point{0.0f, 1.0f, 0.0f};
        const pp::CameraBasis cb = pp::computeCameraBasis(camPose);
        PP_REQUIRE_NEAR(fb.forward.x, cb.forward.x, 1e-6);
        PP_REQUIRE_NEAR(fb.forward.y, cb.forward.y, 1e-6);
        PP_REQUIRE_NEAR(fb.forward.z, cb.forward.z, 1e-6);

        const pp::FlyBasis fbNeg = pp::flyBasis(pp::FlyPose{0.0f, 0.0f, 0.0f, negInf, negInf});
        PP_REQUIRE_NEAR(fbNeg.forward.z, 1.0, 1e-6);
    }

    // Regression: flyBasis must match stepFlyWithConfig forward vector for custom
    // maxPitchRadians in (89 deg, kFlyHardMaxPitchRadians].
    for (float targetPitch : {1.56f, -1.56f}) {
        pp::FlyConfig cfg{};
        cfg.moveSpeed = 10.0f;
        cfg.maxPitchRadians = 1.565f;

        pp::FlyPose pose{0.0f, 0.0f, 0.0f, 0.45f, targetPitch};
        pp::FlyInput in{};
        in.forward = 1.0f;
        pp::stepFlyWithConfig(pose, in, 0.1f, cfg);

        PP_REQUIRE_NEAR(pose.pitch, targetPitch, 1e-6);
        const pp::FlyBasis b = pp::flyBasis(pose);
        const Vec3d actualDir = norm3(Vec3d{pose.x, pose.y, pose.z});
        PP_REQUIRE_NEAR(b.forward.x, actualDir.x, 1e-5);
        PP_REQUIRE_NEAR(b.forward.y, actualDir.y, 1e-5);
        PP_REQUIRE_NEAR(b.forward.z, actualDir.z, 1e-5);

        // Confirm pitch was NOT silently re-clamped to 89 degrees (cos differs by ~6.65e-3).
        const double expectedHoriz = std::cos(static_cast<double>(targetPitch));
        const double actualHoriz = std::hypot(static_cast<double>(b.forward.x),
                                              static_cast<double>(b.forward.z));
        PP_REQUIRE_NEAR(actualHoriz, expectedHoriz, 1e-5);
    }

    // Regression: config.maxPitchRadians > pi/2 clamps to kFlyHardMaxPitchRadians in both
    // stepFlyWithConfig and flyBasis so movement and basis remain consistent.
    {
        pp::FlyConfig cfg{};
        cfg.moveSpeed = 10.0f;
        cfg.maxPitchRadians = 2.0f;

        pp::FlyPose pose{0.0f, 0.0f, 0.0f, -0.8f, 2.0f};
        pp::FlyInput in{};
        in.forward = 1.0f;
        pp::stepFlyWithConfig(pose, in, 0.1f, cfg);

        PP_REQUIRE_NEAR(pose.pitch, pp::detail::kFlyHardMaxPitchRadians, 1e-6);
        const pp::FlyBasis b = pp::flyBasis(pose);
        const Vec3d actualDir = norm3(Vec3d{pose.x, pose.y, pose.z});
        PP_REQUIRE_NEAR(b.forward.x, actualDir.x, 1e-5);
        PP_REQUIRE_NEAR(b.forward.y, actualDir.y, 1e-5);
        PP_REQUIRE_NEAR(b.forward.z, actualDir.z, 1e-5);
    }
}

void testEdgeCasesAndLongSessionStability() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float posInf = std::numeric_limits<float>::infinity();
    const float negInf = -posInf;
    const float fltMax = (std::numeric_limits<float>::max)();
    const float fltDenorm = std::numeric_limits<float>::denorm_min();

    // Regression: partial-axis translation overflow rolls back all three coordinates atomically
    // instead of shearing sideways onto non-overflowing axes.
    {
        pp::FlyConfig hugeCfg{};
        hugeCfg.moveSpeed = 1.0e38f;
        hugeCfg.fastMultiplier = 100.0f;

        pp::FlyPose p{12.5f, -7.25f, 3.5f, 0.01f, 0.01f};
        pp::FlyInput in{};
        in.forward = 1.0f;
        in.fast = true;
        pp::stepFlyWithConfig(p, in, 0.1f, hugeCfg);
        requireFinitePose(p);
        PP_REQUIRE_NEAR(p.x, 12.5, 1e-6);
        PP_REQUIRE_NEAR(p.y, -7.25, 1e-6);
        PP_REQUIRE_NEAR(p.z, 3.5, 1e-6);
    }
    {
        pp::FlyConfig edgeCfg{};
        edgeCfg.moveSpeed = 1.0e38f;

        pp::FlyPose p{fltMax, 0.0f, 0.0f, 0.0f, 0.0f};
        pp::FlyInput in{};
        in.forward = 1.0f;
        in.right = 1.0f;
        pp::stepFlyWithConfig(p, in, 0.1f, edgeCfg);
        requireFinitePose(p);
        PP_REQUIRE(p.x == fltMax);
        PP_REQUIRE(p.y == 0.0f && !std::signbit(p.y));
        PP_REQUIRE(p.z == 0.0f && !std::signbit(p.z));
    }

    // Moving parallel to a FLT_MAX coordinate boundary without overflowing still translates cleanly.
    {
        pp::FlyPose p{fltMax, 0.0f, 0.0f, 0.0f, 0.0f};
        pp::FlyInput in{};
        in.forward = 1.0f;
        pp::stepFly(p, in, 0.05f);
        requireFinitePose(p);
        PP_REQUIRE(p.x == fltMax);
        PP_REQUIRE(p.y == 0.0f && !std::signbit(p.y));
        PP_REQUIRE_NEAR(p.z, static_cast<double>(pp::kDefaultFlyMoveSpeed) * 0.05, 1e-5);
    }

    // Regression: huge finite pre-existing pose.yaw wraps before adding mouseX so normal deltas
    // are not absorbed by floating-point precision loss.
    {
        pp::FlyPose pIdle{0.0f, 0.0f, 0.0f, 1.0e20f, 0.0f};
        pp::stepFly(pIdle, pp::FlyInput{}, 0.016f);

        pp::FlyPose pTurn{0.0f, 0.0f, 0.0f, 1.0e20f, 0.0f};
        pp::FlyInput turnIn{};
        turnIn.mouseX = 100.0f;
        pp::stepFly(pTurn, turnIn, 0.016f);

        requireFinitePose(pIdle);
        requireFinitePose(pTurn);
        PP_REQUIRE(std::abs(pTurn.yaw) <= static_cast<float>(kPi) + 1e-5f);
        const double expectedDelta = 100.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity);
        const double actualDelta = pp::detail::wrapYawD(
            static_cast<double>(pTurn.yaw) - static_cast<double>(pIdle.yaw));
        PP_REQUIRE_NEAR(actualDelta, expectedDelta, 1e-5);
    }

    // Regression: stepFly must keep pose.yaw within [-kPi, +kPi] after binary32 narrowing so
    // a subsequent idle step does not flip pose.yaw by 2*pi across the +/-pi seam.
    for (float sign : {1.0f, -1.0f}) {
        pp::FlyPose p{0.0f, 0.0f, 0.0f, sign * 0x1.91d7d6p+1f, 0.0f};
        pp::FlyInput stepIn{};
        stepIn.mouseX = sign * 1.0f;
        pp::stepFly(p, stepIn, 0.016f);
        requireFinitePose(p);
        PP_REQUIRE(std::abs(static_cast<double>(p.yaw)) <= kPi);

        const float yawAfterTurn = p.yaw;
        pp::stepFly(p, pp::FlyInput{}, 0.016f);
        PP_REQUIRE(p.yaw == yawAfterTurn && std::signbit(p.yaw) == std::signbit(yawAfterTurn));
    }
    {
        pp::FlyPose p{0.0f, 0.0f, 0.0f, 0x1.91d7d6p+1f, 0.0f};
        pp::FlyInput moveTurn{};
        moveTurn.mouseX = 1.0f;
        moveTurn.forward = 1.0f;
        pp::stepFly(p, moveTurn, 0.05f);
        requireFinitePose(p);
        PP_REQUIRE(std::abs(static_cast<double>(p.yaw)) <= kPi);
        const pp::FlyBasis b = pp::flyBasis(p);
        const Vec3d actualDir = norm3(Vec3d{p.x, p.y, p.z});
        PP_REQUIRE_NEAR(actualDir.x, b.forward.x, 1e-6);
        PP_REQUIRE_NEAR(actualDir.y, b.forward.y, 1e-6);
        PP_REQUIRE_NEAR(actualDir.z, b.forward.z, 1e-6);
    }

    // Regression: pre-existing out-of-range pose.pitch clamps before applying mouseY so reverse
    // mouse input responds immediately without windup lag.
    for (float highPitch : {10.0f, 1.0e30f}) {
        pp::FlyPose p{0.0f, 0.0f, 0.0f, 0.0f, highPitch};
        pp::FlyInput lookDown{};
        lookDown.mouseY = 100.0f;
        pp::stepFly(p, lookDown, 0.016f);
        requireFinitePose(p);
        PP_REQUIRE_NEAR(
            p.pitch,
            static_cast<double>(pp::kDefaultFlyMaxPitchRadians) -
                100.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity),
            1e-5);
    }
    for (float lowPitch : {-10.0f, -1.0e30f}) {
        pp::FlyPose p{0.0f, 0.0f, 0.0f, 0.0f, lowPitch};
        pp::FlyInput lookUp{};
        lookUp.mouseY = -100.0f;
        pp::stepFly(p, lookUp, 0.016f);
        requireFinitePose(p);
        PP_REQUIRE_NEAR(
            p.pitch,
            -static_cast<double>(pp::kDefaultFlyMaxPitchRadians) +
                100.0 * static_cast<double>(pp::kDefaultFlyMouseSensitivity),
            1e-5);
    }

    // Extreme finite mouse deltas and sensitivity stay finite, bounded, and camera-valid.
    {
        pp::FlyConfig extremeLookCfg{};
        extremeLookCfg.mouseSensitivity = fltMax;
        for (float mx : {fltMax, -fltMax}) {
            for (float my : {fltMax, -fltMax}) {
                pp::FlyPose p{1.0f, 2.0f, 3.0f, 0.25f, -0.25f};
                pp::FlyInput in{};
                in.mouseX = mx;
                in.mouseY = my;
                pp::stepFlyWithConfig(p, in, 0.016f, extremeLookCfg);
                requireFinitePose(p);
                PP_REQUIRE(std::abs(p.yaw) <= static_cast<float>(kPi) + 1e-5f);
                PP_REQUIRE(std::abs(p.pitch) <= pp::kDefaultFlyMaxPitchRadians + 1e-6f);

                const pp::FlyBasis fb = pp::flyBasis(p);
                pp::CameraPose camPose{};
                camPose.eye = pp::Point{p.x, p.y, p.z};
                camPose.lookDirection = pp::Point{fb.forward.x, fb.forward.y, fb.forward.z};
                camPose.up = pp::Point{0.0f, 1.0f, 0.0f};
                camPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
                const pp::CameraBasis cb = pp::computeCameraBasis(camPose);
                PP_REQUIRE_NEAR(fb.forward.x, cb.forward.x, 1e-5);
                PP_REQUIRE_NEAR(fb.forward.y, cb.forward.y, 1e-5);
                PP_REQUIRE_NEAR(fb.forward.z, cb.forward.z, 1e-5);
            }
        }
    }

    // Extreme finite movement axes normalize cleanly to unit speed without overflow.
    {
        pp::FlyPose p{};
        pp::FlyInput in{};
        in.forward = fltMax;
        in.right = -fltMax;
        in.up = fltMax;
        pp::stepFly(p, in, 0.05f);
        requireFinitePose(p);
        const double expectedDist = static_cast<double>(pp::kDefaultFlyMoveSpeed) * 0.05;
        PP_REQUIRE_NEAR(len3(Vec3d{p.x, p.y, p.z}), expectedDist, 1e-5);
    }

    // Subnormal positive/negative dt and non-finite/non-positive config fields stay finite and safe.
    {
        pp::FlyPose pNeg{2.0f, 3.0f, 4.0f, 0.0f, 0.0f};
        pp::FlyInput in{};
        in.forward = 1.0f;
        pp::stepFly(pNeg, in, -fltDenorm);
        requireFinitePose(pNeg);
        PP_REQUIRE_NEAR(pNeg.z, 4.0, 1e-6);

        pp::FlyPose pPos{0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        pp::stepFly(pPos, in, fltDenorm);
        requireFinitePose(pPos);
        PP_REQUIRE(pPos.z >= 0.0f);

        for (float badMult : {0.0f, -2.0f, qnan, posInf, negInf}) {
            pp::FlyConfig cfg{};
            cfg.fastMultiplier = badMult;
            pp::FlyPose p{1.0f, 2.0f, 3.0f, 0.0f, 0.0f};
            pp::FlyInput fastIn{};
            fastIn.forward = 1.0f;
            fastIn.fast = true;
            pp::stepFlyWithConfig(p, fastIn, 0.05f, cfg);
            requireFinitePose(p);
            PP_REQUIRE_NEAR(p.x, 1.0, 1e-6);
            PP_REQUIRE_NEAR(p.y, 2.0, 1e-6);
            PP_REQUIRE_NEAR(p.z, 3.0, 1e-6);
        }

        for (float badVal : {qnan, posInf, negInf}) {
            pp::FlyConfig cfg{};
            cfg.moveSpeed = badVal;
            cfg.mouseSensitivity = badVal;
            cfg.maxDtSeconds = badVal;
            pp::FlyPose p{5.0f, -6.0f, 7.0f, 0.3f, -0.2f};
            pp::FlyInput moveLook{1.0f, 1.0f, 1.0f, 50.0f, -50.0f, true};
            pp::stepFlyWithConfig(p, moveLook, 0.05f, cfg);
            requireFinitePose(p);
            PP_REQUIRE_NEAR(p.x, 5.0, 1e-6);
            PP_REQUIRE_NEAR(p.y, -6.0, 1e-6);
            PP_REQUIRE_NEAR(p.z, 7.0, 1e-6);
            PP_REQUIRE_NEAR(p.yaw, 0.3, 1e-6);
            PP_REQUIRE_NEAR(p.pitch, -0.2, 1e-6);
        }
    }

    // Long-session stress (20,000 frames): continuous multi-hundred-revolution yaw spinning,
    // repeated pitch saturation & reversal, irregular/bad dt spikes, and sporadic bad inputs
    // must keep pose finite, angles bounded, and basis orthonormal & camera-valid throughout.
    {
        pp::FlyPose pose{0.0f, 1.5f, -3.0f, 0.0f, 0.0f};
        for (int frame = 0; frame < 20000; ++frame) {
            pp::FlyInput in{};
            in.forward = (frame % 3 == 0) ? 1.0f : ((frame % 3 == 1) ? -0.5f : 0.0f);
            in.right = (frame % 5 == 0) ? 1.0f : ((frame % 5 == 2) ? -1.0f : 0.0f);
            in.up = (frame % 7 == 0) ? 0.5f : ((frame % 7 == 4) ? -0.5f : 0.0f);
            in.mouseX = (frame < 10000) ? 73.0f : -89.0f;
            in.mouseY = ((frame / 250) % 2 == 0) ? -12.0f : 12.0f;
            in.fast = (frame % 4 == 0);

            float dt = 1.0f / 60.0f;
            if (frame % 97 == 0) {
                dt = 5.0f; // stall spike -> clamped to maxDt
            } else if (frame % 101 == 0) {
                dt = -0.05f; // negative dt -> clamped to 0
            } else if (frame % 103 == 0) {
                dt = qnan;
            } else if (frame % 107 == 0) {
                dt = posInf;
            } else if (frame % 109 == 0) {
                dt = negInf;
            } else if (frame % 113 == 0) {
                dt = 0.0f;
            }

            if (frame % 131 == 0) {
                in.mouseX = qnan;
                in.mouseY = posInf;
            } else if (frame % 137 == 0) {
                in.mouseX = 1.0e20f;
                in.mouseY = -1.0e20f;
            } else if (frame % 139 == 0) {
                in.forward = qnan;
                in.right = negInf;
                in.up = fltMax;
            }

            pp::stepFly(pose, in, dt);

            if ((frame % 1000 == 0) || frame == 19999) {
                requireFinitePose(pose);
                PP_REQUIRE(std::abs(pose.yaw) <= static_cast<float>(kPi) + 1e-5f);
                PP_REQUIRE(std::abs(pose.pitch) <= pp::kDefaultFlyMaxPitchRadians + 1e-6f);

                const pp::FlyBasis fb = pp::flyBasis(pose);
                const Vec3d r = toVec3d(fb.right);
                const Vec3d u = toVec3d(fb.up);
                const Vec3d f = toVec3d(fb.forward);
                PP_REQUIRE_NEAR(len3(r), 1.0, 1e-5);
                PP_REQUIRE_NEAR(len3(u), 1.0, 1e-5);
                PP_REQUIRE_NEAR(len3(f), 1.0, 1e-5);
                PP_REQUIRE_NEAR(dot3(r, u), 0.0, 1e-5);
                PP_REQUIRE_NEAR(dot3(r, f), 0.0, 1e-5);
                PP_REQUIRE_NEAR(dot3(u, f), 0.0, 1e-5);
                PP_REQUIRE_NEAR(dot3(cross3(r, u), f), 1.0, 1e-5);

                pp::CameraPose camPose{};
                camPose.eye = pp::Point{pose.x, pose.y, pose.z};
                camPose.lookDirection = pp::Point{fb.forward.x, fb.forward.y, fb.forward.z};
                camPose.up = pp::Point{0.0f, 1.0f, 0.0f};
                camPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
                const pp::CameraBasis cb = pp::computeCameraBasis(camPose);
                PP_REQUIRE_NEAR(fb.forward.x, cb.forward.x, 1e-5);
                PP_REQUIRE_NEAR(fb.forward.y, cb.forward.y, 1e-5);
                PP_REQUIRE_NEAR(fb.forward.z, cb.forward.z, 1e-5);
            }
        }
    }
}

#if defined(_WIN32)
void testFlyWindowInputAndFocusPolicies() {
    using pp::detail::FlyEscAction;
    using pp::detail::FlyInputState;

    // Two-step click activation: first click on inactive client area focuses without
    // delivering WM_LBUTTONDOWN; focused client clicks and non-client clicks pass through.
    PP_REQUIRE(pp::detail::mouseActivateResult(false, HTCLIENT) == MA_ACTIVATEANDEAT);
    PP_REQUIRE(pp::detail::mouseActivateResult(true, HTCLIENT) == MA_ACTIVATE);
    PP_REQUIRE(pp::detail::mouseActivateResult(false, HTCAPTION) == MA_ACTIVATE);
    PP_REQUIRE(pp::detail::mouseActivateResult(false, HTCLOSE) == MA_ACTIVATE);
    PP_REQUIRE(pp::detail::mouseActivateResult(false, HTMINBUTTON) == MA_ACTIVATE);
    PP_REQUIRE(pp::detail::mouseActivateResult(false, HTSYSMENU) == MA_ACTIVATE);

    const auto makeMouse = [](LONG dx, LONG dy, USHORT flags = 0u) noexcept {
        RAWMOUSE m{};
        m.usFlags = flags;
        m.lLastX = dx;
        m.lLastY = dy;
        return m;
    };

    // Unfocused state ignores raw keyboard and mouse input.
    {
        FlyInputState state{};
        PP_REQUIRE(state.onRawKeyboard('W', 0x11u, RI_KEY_MAKE) == FlyEscAction::None);
        PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) == FlyEscAction::None);
        state.onRawMouse(makeMouse(40, -25));
        const pp::FlyInput out = state.consumeFrameInput();
        PP_REQUIRE(out.forward == 0.0f && out.right == 0.0f && out.up == 0.0f);
        PP_REQUIRE(out.mouseX == 0.0f && out.mouseY == 0.0f && !out.fast);
    }

    // Esc lifecycle: engaged -> disengage -> held auto-repeat suppressed -> release -> close.
    {
        FlyInputState state{};
        state.hasFocus = true;
        state.engaged = true;

        PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) ==
                   FlyEscAction::DisengageCursor);
        state.engaged = false;
        state.clearMouseDelta();

        // Holding Esc must not auto-repeat into CloseWindow.
        PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) == FlyEscAction::None);
        PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_BREAK) == FlyEscAction::None);

        // Fresh Esc press while disengaged closes the window.
        PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) ==
                   FlyEscAction::CloseWindow);
        PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) == FlyEscAction::None);
        PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_BREAK) == FlyEscAction::None);
    }

    // Regression: Ctrl+Esc, Alt+Esc, Win+Esc, Ctrl+Shift+Esc, and pre-focus external modifiers
    // must NOT close a disengaged window, while still allowing Esc to disengage an engaged cursor.
    {
        struct ModifierKey {
            USHORT vkey;
            USHORT makeCode;
            USHORT extraFlags;
        };
        const std::array<ModifierKey, 10> modifiers = {{
            {VK_CONTROL, 0x1Du, 0u},
            {VK_CONTROL, 0x1Du, RI_KEY_E0},
            {VK_LCONTROL, 0x1Du, 0u},
            {VK_RCONTROL, 0x1Du, RI_KEY_E0},
            {VK_MENU, 0x38u, 0u},
            {VK_MENU, 0x38u, RI_KEY_E0},
            {VK_LMENU, 0x38u, 0u},
            {VK_RMENU, 0x38u, RI_KEY_E0},
            {VK_LWIN, 0x5Bu, RI_KEY_E0},
            {VK_RWIN, 0x5Cu, RI_KEY_E0},
        }};

        for (const ModifierKey& mod : modifiers) {
            FlyInputState state{};
            state.hasFocus = true;
            state.engaged = false;

            PP_REQUIRE(state.onRawKeyboard(mod.vkey, mod.makeCode,
                                           static_cast<USHORT>(RI_KEY_MAKE | mod.extraFlags)) ==
                       FlyEscAction::None);
            PP_REQUIRE(state.hasSystemModifier());

            // Disengaged modifier+Esc must not close.
            PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) == FlyEscAction::None);

            // Releasing modifier before Esc must not allow held Esc auto-repeat to close.
            PP_REQUIRE(state.onRawKeyboard(mod.vkey, mod.makeCode,
                                           static_cast<USHORT>(RI_KEY_BREAK | mod.extraFlags)) ==
                       FlyEscAction::None);
            PP_REQUIRE(!state.hasSystemModifier());
            PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) == FlyEscAction::None);
            PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_BREAK) == FlyEscAction::None);

            // Plain Esc after full release closes normally.
            PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) ==
                       FlyEscAction::CloseWindow);
            PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_BREAK) == FlyEscAction::None);

            // Engaged modifier+Esc still disengages so the cursor is never trapped.
            state.engaged = true;
            PP_REQUIRE(state.onRawKeyboard(mod.vkey, mod.makeCode,
                                           static_cast<USHORT>(RI_KEY_MAKE | mod.extraFlags)) ==
                       FlyEscAction::None);
            PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) ==
                       FlyEscAction::DisengageCursor);
            state.engaged = false;
            PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) == FlyEscAction::None);
            PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_BREAK) == FlyEscAction::None);
            PP_REQUIRE(state.onRawKeyboard(mod.vkey, mod.makeCode,
                                           static_cast<USHORT>(RI_KEY_BREAK | mod.extraFlags)) ==
                       FlyEscAction::None);
        }

        // Pre-focus external system modifier (e.g., Alt held across Alt+Tab) suppresses close
        // while disengaged and still disengages when engaged.
        FlyInputState extState{};
        extState.hasFocus = true;
        PP_REQUIRE(extState.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE, true) ==
                   FlyEscAction::None);
        PP_REQUIRE(extState.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE, false) ==
                   FlyEscAction::None);
        PP_REQUIRE(extState.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_BREAK, false) ==
                   FlyEscAction::None);

        extState.engaged = true;
        PP_REQUIRE(extState.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE, true) ==
                   FlyEscAction::DisengageCursor);

        // Ctrl+Shift+Esc does not close and does not latch Shift.
        FlyInputState taskMgr{};
        taskMgr.hasFocus = true;
        taskMgr.onRawKeyboard(VK_LCONTROL, 0x1Du, RI_KEY_MAKE);
        taskMgr.onRawKeyboard(VK_LSHIFT, 0x2Au, RI_KEY_MAKE);
        PP_REQUIRE(taskMgr.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) == FlyEscAction::None);
        PP_REQUIRE(!taskMgr.consumeFrameInput().fast);
    }

    // Regression: Ctrl/Alt/Win chords ignore movement/shift key-downs while still honoring
    // key-ups so previously held keys never stick.
    {
        FlyInputState state{};
        state.hasFocus = true;

        state.onRawKeyboard(VK_CONTROL, 0x1Du, RI_KEY_MAKE);
        for (USHORT vk : {static_cast<USHORT>('W'), static_cast<USHORT>('A'),
                          static_cast<USHORT>('S'), static_cast<USHORT>('D'),
                          static_cast<USHORT>('Q'), static_cast<USHORT>('E'),
                          static_cast<USHORT>(VK_LSHIFT), static_cast<USHORT>(VK_RSHIFT)}) {
            state.onRawKeyboard(vk, 0u, RI_KEY_MAKE);
        }
        pp::FlyInput blocked = state.consumeFrameInput();
        PP_REQUIRE(blocked.forward == 0.0f && blocked.right == 0.0f && blocked.up == 0.0f);
        PP_REQUIRE(!blocked.fast);
        state.onRawKeyboard(VK_CONTROL, 0x1Du, RI_KEY_BREAK);

        // External modifier also blocks movement key-down.
        state.onRawKeyboard('W', 0x11u, RI_KEY_MAKE, true);
        PP_REQUIRE(state.consumeFrameInput().forward == 0.0f);

        // Hold W and Left Shift cleanly, then press Alt and release W and Left Shift while Alt
        // is still held: releases must clear the held keys cleanly.
        state.onRawKeyboard('W', 0x11u, RI_KEY_MAKE);
        state.onRawKeyboard(VK_LSHIFT, 0x2Au, RI_KEY_MAKE);
        pp::FlyInput moving = state.consumeFrameInput();
        PP_REQUIRE(moving.forward == 1.0f && moving.fast);

        state.onRawKeyboard(VK_MENU, 0x38u, RI_KEY_MAKE);
        state.onRawKeyboard('W', 0x11u, RI_KEY_BREAK);
        state.onRawKeyboard(VK_LSHIFT, 0x2Au, RI_KEY_BREAK);
        pp::FlyInput released = state.consumeFrameInput();
        PP_REQUIRE(released.forward == 0.0f && !released.fast);
        state.onRawKeyboard(VK_MENU, 0x38u, RI_KEY_BREAK);

        // Plain Shift is not a system modifier: Shift+W and Shift+Esc remain functional.
        state.onRawKeyboard(VK_LSHIFT, 0x2Au, RI_KEY_MAKE);
        state.onRawKeyboard(VK_RSHIFT, 0x36u, RI_KEY_MAKE);
        state.onRawKeyboard('W', 0x11u, RI_KEY_MAKE);
        pp::FlyInput fastMove = state.consumeFrameInput();
        PP_REQUIRE(fastMove.forward == 1.0f && fastMove.fast);
        state.onRawKeyboard(VK_LSHIFT, 0x2Au, RI_KEY_BREAK);
        PP_REQUIRE(state.consumeFrameInput().fast); // Right Shift still held.
        state.onRawKeyboard(VK_RSHIFT, 0x36u, RI_KEY_BREAK);
        PP_REQUIRE(!state.consumeFrameInput().fast);

        state.onRawKeyboard(VK_LSHIFT, 0x2Au, RI_KEY_MAKE);
        PP_REQUIRE(state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_MAKE) ==
                   FlyEscAction::CloseWindow);
        state.onRawKeyboard(VK_ESCAPE, 0x01u, RI_KEY_BREAK);
        state.onRawKeyboard(VK_LSHIFT, 0x2Au, RI_KEY_BREAK);
        state.onRawKeyboard('W', 0x11u, RI_KEY_BREAK);

        // Fake E0/E1 scancode prefixes and overrun vkey 0xFF are ignored.
        state.onRawKeyboard(0xFFu, 0u, RI_KEY_MAKE);
        state.onRawKeyboard(VK_SHIFT, 0x2Au, RI_KEY_MAKE | RI_KEY_E0);
        state.onRawKeyboard(VK_SHIFT, 0x2Au, RI_KEY_MAKE | RI_KEY_E1);
        state.onRawKeyboard(VK_CONTROL, 0x1Du, RI_KEY_MAKE | RI_KEY_E1);
        state.onRawKeyboard(VK_MENU, 0x38u, RI_KEY_MAKE | RI_KEY_E1);
        PP_REQUIRE(!state.hasSystemModifier());
        PP_REQUIRE(!state.consumeFrameInput().fast);
    }

    // Mouse accumulation, MOUSE_MOVE_ABSOLUTE rejection, consumeFrameInput delta reset,
    // and focus-loss clearAll().
    {
        FlyInputState state{};
        state.hasFocus = true;
        state.engaged = false;

        // Disengaged ignores mouse deltas.
        state.onRawMouse(makeMouse(25, -15));
        PP_REQUIRE(state.consumeFrameInput().mouseX == 0.0f);

        state.engaged = true;
        state.onRawMouse(makeMouse(1000, 2000, MOUSE_MOVE_ABSOLUTE));
        state.onRawMouse(makeMouse(12, -5));
        state.onRawMouse(makeMouse(-2, 8));
        state.onRawKeyboard('D', 0x20u, RI_KEY_MAKE);
        state.onRawKeyboard('E', 0x12u, RI_KEY_MAKE);

        const pp::FlyInput frame1 = state.consumeFrameInput();
        PP_REQUIRE_NEAR(frame1.right, 1.0, 1e-6);
        PP_REQUIRE_NEAR(frame1.up, 1.0, 1e-6);
        PP_REQUIRE_NEAR(frame1.mouseX, 10.0, 1e-6);
        PP_REQUIRE_NEAR(frame1.mouseY, 3.0, 1e-6);

        // Second consumeFrameInput resets mouse deltas to 0 while keeping held keys.
        const pp::FlyInput frame2 = state.consumeFrameInput();
        PP_REQUIRE_NEAR(frame2.right, 1.0, 1e-6);
        PP_REQUIRE_NEAR(frame2.up, 1.0, 1e-6);
        PP_REQUIRE(frame2.mouseX == 0.0f && frame2.mouseY == 0.0f);

        // Focus loss clears keys, modifiers, engaged state, and pending deltas.
        state.onRawKeyboard(VK_CONTROL, 0x1Du, RI_KEY_MAKE);
        state.onRawMouse(makeMouse(7, -9));
        state.hasFocus = false;
        state.clearAll();
        PP_REQUIRE(!state.engaged);
        PP_REQUIRE(!state.hasSystemModifier());
        PP_REQUIRE(!state.keyD && !state.keyE && !state.keyEsc);
        const pp::FlyInput cleared = state.consumeFrameInput();
        PP_REQUIRE(cleared.forward == 0.0f && cleared.right == 0.0f && cleared.up == 0.0f);
        PP_REQUIRE(cleared.mouseX == 0.0f && cleared.mouseY == 0.0f && !cleared.fast);
    }
}

void testFlyWindowCaptureAndFocusSafetyPolicies() {
    using pp::detail::FlyCaptureChangeAction;
    using pp::detail::FlyFrameSafetyAction;
    using pp::detail::FlyWindowFocusSnapshot;

    FlyWindowFocusSnapshot active{};
    active.hasHwnd = true;
    active.isForeground = true;
    active.isActive = true;
    active.hasKeyboardFocus = true;
    active.isVisible = true;
    active.isEnabled = true;
    active.isIconic = false;
    PP_REQUIRE(pp::detail::isActivationTargetEligible(active));
    PP_REQUIRE(pp::detail::hasForegroundFocusEligibility(active));
    PP_REQUIRE(pp::detail::canAcceptForegroundInputPolicy(active, true, false, false));

    // Activation before DefWindowProcW(WM_ACTIVATE) calls SetFocus is eligible without
    // keyboard focus yet, but foreground input/frame checks strictly require keyboard focus.
    {
        FlyWindowFocusSnapshot activating = active;
        activating.hasKeyboardFocus = false;
        PP_REQUIRE(pp::detail::isActivationTargetEligible(activating));
        PP_REQUIRE(!pp::detail::hasForegroundFocusEligibility(activating));
        PP_REQUIRE(!pp::detail::canAcceptForegroundInputPolicy(activating, true, false, false));
        PP_REQUIRE(pp::detail::evaluateFrameWindowSafety(activating, true, false, false, false, false) ==
                   FlyFrameSafetyAction::LoseFocusAndReset);
        PP_REQUIRE(pp::detail::evaluateFrameWindowSafety(activating, true, false, false, true, true) ==
                   FlyFrameSafetyAction::LoseFocusAndReset);
    }

    // Any missing window precondition (hwnd, foreground, visible, enabled, or non-iconic)
    // rejects activation/input and triggers LoseFocusAndReset in the frame safety check.
    {
        auto checkDisqualified = [](FlyWindowFocusSnapshot bad) {
            PP_REQUIRE(!pp::detail::isActivationTargetEligible(bad));
            PP_REQUIRE(!pp::detail::hasForegroundFocusEligibility(bad));
            PP_REQUIRE(!pp::detail::canAcceptForegroundInputPolicy(bad, true, false, false));
            PP_REQUIRE(pp::detail::evaluateFrameWindowSafety(bad, true, false, false, false, false) ==
                       FlyFrameSafetyAction::LoseFocusAndReset);
        };

        FlyWindowFocusSnapshot noHwnd = active;
        noHwnd.hasHwnd = false;
        checkDisqualified(noHwnd);

        FlyWindowFocusSnapshot notForeground = active;
        notForeground.isForeground = false;
        checkDisqualified(notForeground);

        FlyWindowFocusSnapshot notActive = active;
        notActive.isActive = false;
        checkDisqualified(notActive);

        FlyWindowFocusSnapshot hidden = active;
        hidden.isVisible = false;
        checkDisqualified(hidden);

        FlyWindowFocusSnapshot disabled = active;
        disabled.isEnabled = false;
        checkDisqualified(disabled);

        FlyWindowFocusSnapshot iconic = active;
        iconic.isIconic = true;
        checkDisqualified(iconic);
    }

    // Tracked focus, menu loops, and size/move loops gate input acceptance and release
    // any lingering cursor hold on frame safety checks.
    PP_REQUIRE(!pp::detail::canAcceptForegroundInputPolicy(active, false, false, false));
    PP_REQUIRE(!pp::detail::canAcceptForegroundInputPolicy(active, true, true, false));
    PP_REQUIRE(!pp::detail::canAcceptForegroundInputPolicy(active, true, false, true));
    PP_REQUIRE(pp::detail::evaluateFrameWindowSafety(active, false, false, false, true, true) ==
               FlyFrameSafetyAction::LostCaptureAndDisengage);
    PP_REQUIRE(pp::detail::evaluateFrameWindowSafety(active, true, true, false, true, true) ==
               FlyFrameSafetyAction::LostCaptureAndDisengage);
    PP_REQUIRE(pp::detail::evaluateFrameWindowSafety(active, true, false, true, true, true) ==
               FlyFrameSafetyAction::LostCaptureAndDisengage);

    // Capture ownership: refuse to steal pre-existing thread capture or double-engage, and
    // require both foreground eligibility and owned capture after SetCapture (re-entrancy guard).
    PP_REQUIRE(pp::detail::canBeginCursorEngage(true, false, false));
    PP_REQUIRE(!pp::detail::canBeginCursorEngage(false, false, false));
    PP_REQUIRE(!pp::detail::canBeginCursorEngage(true, true, false));
    PP_REQUIRE(!pp::detail::canBeginCursorEngage(true, false, true));

    PP_REQUIRE(pp::detail::canCompleteCursorEngage(true, true));
    PP_REQUIRE(!pp::detail::canCompleteCursorEngage(false, true));
    PP_REQUIRE(!pp::detail::canCompleteCursorEngage(true, false));
    PP_REQUIRE(!pp::detail::canCompleteCursorEngage(false, false));

    // WM_CAPTURECHANGED policy: self-initiated ReleaseCapture preserves keys/Esc anti-repeat,
    // while any external or non-client capture loss clears input and disengages.
    PP_REQUIRE(pp::detail::evaluateCaptureChanged(false, false) ==
               FlyCaptureChangeAction::ClearInputAndDisengage);
    PP_REQUIRE(pp::detail::evaluateCaptureChanged(false, true) ==
               FlyCaptureChangeAction::Ignore);
    PP_REQUIRE(pp::detail::evaluateCaptureChanged(true, false) ==
               FlyCaptureChangeAction::Ignore);
    PP_REQUIRE(pp::detail::evaluateCaptureChanged(true, true) ==
               FlyCaptureChangeAction::Ignore);

    // Frame safety check catches any cursor hold without capture ownership, and stays idle
    // when healthy.
    PP_REQUIRE(pp::detail::evaluateFrameWindowSafety(active, true, false, false, true, false) ==
               FlyFrameSafetyAction::LostCaptureAndDisengage);
    PP_REQUIRE(pp::detail::evaluateFrameWindowSafety(active, true, false, false, true, true) ==
               FlyFrameSafetyAction::None);
    PP_REQUIRE(pp::detail::evaluateFrameWindowSafety(active, true, false, false, false, false) ==
               FlyFrameSafetyAction::None);

    // Restore-after-minimized focus recovery (WM_SETFOCUS before WM_SIZE leaves hasFocus false):
    // recover only when really foreground, active, focused, visible, enabled, non-iconic,
    // and not in a menu or size/move loop; clear stale input and never auto-capture.
    {
        PP_REQUIRE(pp::detail::canRecoverFocusOnRestore(active, true, false, false, false));
        PP_REQUIRE(!pp::detail::canRecoverFocusOnRestore(active, false, false, false, false));
        PP_REQUIRE(!pp::detail::canRecoverFocusOnRestore(active, true, true, false, false));
        PP_REQUIRE(!pp::detail::canRecoverFocusOnRestore(active, true, false, true, false));
        PP_REQUIRE(!pp::detail::canRecoverFocusOnRestore(active, true, false, false, true));

        auto checkNoRestore = [](FlyWindowFocusSnapshot snap) {
            PP_REQUIRE(!pp::detail::canRecoverFocusOnRestore(snap, true, false, false, false));
        };
        FlyWindowFocusSnapshot s = active;
        s.hasHwnd = false;
        checkNoRestore(s);
        s = active;
        s.isForeground = false;
        checkNoRestore(s);
        s = active;
        s.isActive = false;
        checkNoRestore(s);
        s = active;
        s.hasKeyboardFocus = false;
        checkNoRestore(s);
        s = active;
        s.isVisible = false;
        checkNoRestore(s);
        s = active;
        s.isEnabled = false;
        checkNoRestore(s);
        s = active;
        s.isIconic = true;
        checkNoRestore(s);

        // Simulate minimize -> WM_SETFOCUS while iconic -> WM_SIZE(SIZE_RESTORED) recovery.
        pp::detail::FlyInputState state{};
        bool wasMinimized = true;
        FlyWindowFocusSnapshot iconicFocused = active;
        iconicFocused.isIconic = true;
        PP_REQUIRE(!pp::detail::hasForegroundFocusEligibility(iconicFocused));
        state.hasFocus = false;

        // Seed stale input/engaged flags to confirm restore recovery clears them without auto capture.
        state.keyW = true;
        state.keyLeftCtrl = true;
        state.keyEsc = true;
        state.pendingMouseX = 33.0;
        state.pendingMouseY = -17.0;
        state.engaged = true;

        FlyWindowFocusSnapshot bgRestored = active;
        bgRestored.isForeground = false;
        PP_REQUIRE(!pp::detail::canRecoverFocusOnRestore(bgRestored, wasMinimized, state.hasFocus, false, false));

        PP_REQUIRE(pp::detail::canRecoverFocusOnRestore(active, wasMinimized, state.hasFocus, false, false));
        wasMinimized = false;
        state.clearAll();
        state.hasFocus = true;
        PP_REQUIRE(!pp::detail::canRecoverFocusOnRestore(active, wasMinimized, false, false, false));

        PP_REQUIRE(state.hasFocus);
        PP_REQUIRE(!state.engaged);
        PP_REQUIRE(!state.hasSystemModifier());
        PP_REQUIRE(!state.keyW && !state.keyEsc);
        const pp::FlyInput cleanFrame = state.consumeFrameInput();
        PP_REQUIRE(cleanFrame.forward == 0.0f && cleanFrame.right == 0.0f && cleanFrame.up == 0.0f);
        PP_REQUIRE(cleanFrame.mouseX == 0.0f && cleanFrame.mouseY == 0.0f && !cleanFrame.fast);

        // Keyboard input resumes immediately, while mouse look stays disengaged until clicked.
        state.onRawKeyboard('W', 0x11u, RI_KEY_MAKE);
        RAWMOUSE m{};
        m.lLastX = 25;
        m.lLastY = -10;
        state.onRawMouse(m);
        const pp::FlyInput postRestore = state.consumeFrameInput();
        PP_REQUIRE_NEAR(postRestore.forward, 1.0, 1e-6);
        PP_REQUIRE(postRestore.mouseX == 0.0f && postRestore.mouseY == 0.0f);
    }

    // Restore-after-minimized keyboard focus request (WM_ACTIVATE while minimized skipped
    // SetFocus): allow SetFocus only when restored into an eligible foreground/active window
    // with no tracked or thread keyboard focus and outside menu or size/move loops.
    {
        FlyWindowFocusSnapshot restoredUnfocused = active;
        restoredUnfocused.hasKeyboardFocus = false;

        // Valid restore.
        PP_REQUIRE(pp::detail::canRequestKeyboardFocusOnRestore(
            restoredUnfocused, true, false, false, false, false));

        // Non-restore, already focused (tracked or thread), menu loop, and size/move rejections.
        PP_REQUIRE(!pp::detail::canRequestKeyboardFocusOnRestore(
            restoredUnfocused, false, false, false, false, false));
        PP_REQUIRE(!pp::detail::canRequestKeyboardFocusOnRestore(
            restoredUnfocused, true, true, false, false, false));
        PP_REQUIRE(!pp::detail::canRequestKeyboardFocusOnRestore(
            restoredUnfocused, true, false, true, false, false));
        PP_REQUIRE(!pp::detail::canRequestKeyboardFocusOnRestore(
            restoredUnfocused, true, false, false, true, false));
        PP_REQUIRE(!pp::detail::canRequestKeyboardFocusOnRestore(
            restoredUnfocused, true, false, false, false, true));
        PP_REQUIRE(!pp::detail::canRequestKeyboardFocusOnRestore(
            active, true, false, false, false, true));

        // Background and missing activation precondition rejections.
        auto checkNoFocusRequest = [](FlyWindowFocusSnapshot snap) {
            PP_REQUIRE(!pp::detail::canRequestKeyboardFocusOnRestore(
                snap, true, false, false, false, false));
        };
        FlyWindowFocusSnapshot s = restoredUnfocused;
        s.hasHwnd = false;
        checkNoFocusRequest(s);
        s = restoredUnfocused;
        s.isForeground = false;
        checkNoFocusRequest(s);
        s = restoredUnfocused;
        s.isActive = false;
        checkNoFocusRequest(s);
        s = restoredUnfocused;
        s.isVisible = false;
        checkNoFocusRequest(s);
        s = restoredUnfocused;
        s.isEnabled = false;
        checkNoFocusRequest(s);
        s = restoredUnfocused;
        s.isIconic = true;
        checkNoFocusRequest(s);
    }
}

struct FakeComObject {
    int id = 0;
    int refs = 1;
    int addRefs = 0;
    int releases = 0;
    std::array<int, 4>* destroyLog = nullptr;
    std::size_t* destroyCount = nullptr;

    ULONG AddRef() noexcept {
        ++addRefs;
        return static_cast<ULONG>(++refs);
    }

    ULONG Release() noexcept {
        ++releases;
        --refs;
        if (refs == 0 && destroyLog && destroyCount && *destroyCount < destroyLog->size()) {
            (*destroyLog)[(*destroyCount)++] = id;
        }
        return static_cast<ULONG>(refs);
    }
};

void testFlyWindowFrameComLifetimeAndPresentPolicy() {
    using pp::detail::FlyComRef;

    // acquire(nullptr) yields an empty ref cleanly.
    {
        FlyComRef<FakeComObject> empty = FlyComRef<FakeComObject>::acquire(nullptr);
        PP_REQUIRE(!empty);
        PP_REQUIRE(empty.get() == nullptr);
    }

    // Local COM refs keep swapchain and RTV alive if WM_CLOSE/WM_DESTROY releases host refs
    // synchronously during the render callback, and canPresentFrame blocks Present afterward.
    {
        std::array<int, 4> destroyLog{};
        std::size_t destroyCount = 0u;
        FakeComObject swapObj{1, 1, 0, 0, &destroyLog, &destroyCount};
        FakeComObject rtvObj{2, 1, 0, 0, &destroyLog, &destroyCount};
        FakeComObject otherSwapObj{3, 1, 0, 0, nullptr, nullptr};
        FakeComObject otherRtvObj{4, 1, 0, 0, nullptr, nullptr};

        FlyComRef<FakeComObject> hostSwapChain;
        *hostSwapChain.put() = &swapObj;
        FlyComRef<FakeComObject> hostRtv;
        *hostRtv.put() = &rtvObj;

        {
            FlyComRef<FakeComObject> frameSwapChain =
                FlyComRef<FakeComObject>::acquire(hostSwapChain.get());
            FlyComRef<FakeComObject> frameRtv =
                FlyComRef<FakeComObject>::acquire(hostRtv.get());

            PP_REQUIRE(swapObj.refs == 2 && swapObj.addRefs == 1);
            PP_REQUIRE(rtvObj.refs == 2 && rtvObj.addRefs == 1);
            PP_REQUIRE(pp::detail::canPresentFrame(
                false, true, hostSwapChain.get(), frameSwapChain.get(), hostRtv.get(), frameRtv.get()));

            // Pre-Present guards reject quit, destroyed HWND, nulled resources, or replaced refs.
            PP_REQUIRE(!pp::detail::canPresentFrame(
                true, true, hostSwapChain.get(), frameSwapChain.get(), hostRtv.get(), frameRtv.get()));
            PP_REQUIRE(!pp::detail::canPresentFrame(
                false, false, hostSwapChain.get(), frameSwapChain.get(), hostRtv.get(), frameRtv.get()));
            PP_REQUIRE(!pp::detail::canPresentFrame(
                false, true, nullptr, frameSwapChain.get(), hostRtv.get(), frameRtv.get()));
            PP_REQUIRE(!pp::detail::canPresentFrame(
                false, true, hostSwapChain.get(), frameSwapChain.get(), nullptr, frameRtv.get()));
            PP_REQUIRE(!pp::detail::canPresentFrame(
                false, true, nullptr, nullptr, hostRtv.get(), frameRtv.get()));
            PP_REQUIRE(!pp::detail::canPresentFrame(
                false, true, hostSwapChain.get(), frameSwapChain.get(), nullptr, nullptr));
            PP_REQUIRE(!pp::detail::canPresentFrame(
                false, true, &otherSwapObj, frameSwapChain.get(), hostRtv.get(), frameRtv.get()));
            PP_REQUIRE(!pp::detail::canPresentFrame(
                false, true, hostSwapChain.get(), frameSwapChain.get(), &otherRtvObj, frameRtv.get()));

            // Simulate synchronous WM_CLOSE / releaseSwapChainResources() inside render callback.
            hostRtv.reset();
            hostSwapChain.reset();

            // Borrowed RTV and swapchain stay alive for the remainder of the callback.
            PP_REQUIRE(rtvObj.refs == 1 && swapObj.refs == 1);
            PP_REQUIRE(destroyCount == 0u);
            PP_REQUIRE(!pp::detail::canPresentFrame(
                false, true, hostSwapChain.get(), frameSwapChain.get(), hostRtv.get(), frameRtv.get()));
        }

        // Reverse declaration order releases RTV (id 2) before swapchain (id 1).
        PP_REQUIRE(rtvObj.refs == 0 && swapObj.refs == 0);
        PP_REQUIRE(rtvObj.releases == 2 && swapObj.releases == 2);
        PP_REQUIRE(destroyCount == 2u);
        PP_REQUIRE(destroyLog[0] == 2 && destroyLog[1] == 1);
    }
}

void testFlyWindowOcclusionAndPresentClassification() {
    using pp::detail::FlyOccludedStep;
    using pp::detail::FlyOccludedStepKind;
    using pp::detail::FlyOcclusionTracker;
    using pp::detail::FlyPresentAction;
    using pp::detail::FlyPresentStatus;

    // HRESULT classification: DXGI_STATUS_OCCLUDED -> Occluded, FAILED -> Failed,
    // other SUCCEEDED codes -> Visible.
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(S_OK) == FlyPresentStatus::Visible);
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(S_FALSE) == FlyPresentStatus::Visible);
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(DXGI_STATUS_CLIPPED) ==
               FlyPresentStatus::Visible);
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(DXGI_STATUS_MODE_CHANGED) ==
               FlyPresentStatus::Visible);
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(DXGI_STATUS_OCCLUDED) ==
               FlyPresentStatus::Occluded);
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(DXGI_ERROR_DEVICE_REMOVED) ==
               FlyPresentStatus::Failed);
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(DXGI_ERROR_DEVICE_RESET) ==
               FlyPresentStatus::Failed);
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(DXGI_ERROR_DEVICE_HUNG) ==
               FlyPresentStatus::Failed);
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(DXGI_ERROR_INVALID_CALL) ==
               FlyPresentStatus::Failed);
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(E_FAIL) == FlyPresentStatus::Failed);
    PP_REQUIRE(pp::detail::classifyFlyPresentResult(E_OUTOFMEMORY) == FlyPresentStatus::Failed);

    // Defaults, visible Present pass-through, and onMinimized no-op while non-occluded.
    {
        FlyOcclusionTracker tracker{};
        PP_REQUIRE(!tracker.occluded);
        PP_REQUIRE(!tracker.probeImmediately);
        PP_REQUIRE(tracker.nextProbeAtMs == 0u);
        PP_REQUIRE(tracker.pollIntervalMs == FlyOcclusionTracker::kDefaultPollIntervalMs);
        PP_REQUIRE(tracker.pollIntervalMs == 50u);

        const FlyOccludedStep idleStep = tracker.evaluateStep(100u);
        PP_REQUIRE(idleStep.kind == FlyOccludedStepKind::Render && idleStep.waitMs == 0u);

        tracker.onMinimized();
        PP_REQUIRE(!tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 0u);

        PP_REQUIRE(tracker.onPresentResult(pp::detail::classifyFlyPresentResult(S_OK), 120u) ==
                   FlyPresentAction::Continue);
        PP_REQUIRE(!tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 0u);
        const FlyOccludedStep afterOk = tracker.evaluateStep(120u);
        PP_REQUIRE(afterOk.kind == FlyOccludedStepKind::Render && afterOk.waitMs == 0u);
    }

    // Occluded lifecycle: enter -> wait countdown -> deadline probe -> stay occluded ->
    // backward-clock guard -> recovery on visible test Present.
    {
        FlyOcclusionTracker tracker{};
        PP_REQUIRE(tracker.onPresentResult(
                       pp::detail::classifyFlyPresentResult(DXGI_STATUS_OCCLUDED), 1000u) ==
                   FlyPresentAction::EnterOccluded);
        PP_REQUIRE(tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 1050u);

        const FlyOccludedStep waitFull = tracker.evaluateStep(1000u);
        PP_REQUIRE(waitFull.kind == FlyOccludedStepKind::Wait && waitFull.waitMs == 50u);
        const FlyOccludedStep waitMid = tracker.evaluateStep(1020u);
        PP_REQUIRE(waitMid.kind == FlyOccludedStepKind::Wait && waitMid.waitMs == 30u);
        const FlyOccludedStep waitLast = tracker.evaluateStep(1049u);
        PP_REQUIRE(waitLast.kind == FlyOccludedStepKind::Wait && waitLast.waitMs == 1u);

        const FlyOccludedStep atDeadline = tracker.evaluateStep(1050u);
        PP_REQUIRE(atDeadline.kind == FlyOccludedStepKind::ProbeTest && atDeadline.waitMs == 0u);
        const FlyOccludedStep pastDeadline = tracker.evaluateStep(1080u);
        PP_REQUIRE(pastDeadline.kind == FlyOccludedStepKind::ProbeTest &&
                   pastDeadline.waitMs == 0u);

        // Stay occluded reschedules the next probe from the probe timestamp.
        PP_REQUIRE(tracker.onTestPresentResult(
                       pp::detail::classifyFlyPresentResult(DXGI_STATUS_OCCLUDED), 1055u) ==
                   FlyPresentAction::StayOccluded);
        PP_REQUIRE(tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 1105u);
        const FlyOccludedStep waitAgain = tracker.evaluateStep(1075u);
        PP_REQUIRE(waitAgain.kind == FlyOccludedStepKind::Wait && waitAgain.waitMs == 30u);

        // If clock lags behind the scheduled window (remaining > pollIntervalMs), probe immediately.
        const FlyOccludedStep clockBack = tracker.evaluateStep(1054u);
        PP_REQUIRE(clockBack.kind == FlyOccludedStepKind::ProbeTest && clockBack.waitMs == 0u);

        // Visible DXGI_PRESENT_TEST recovers and clears occlusion state.
        PP_REQUIRE(tracker.onTestPresentResult(
                       pp::detail::classifyFlyPresentResult(S_OK), 1105u) ==
                   FlyPresentAction::RecoverAndResetClock);
        PP_REQUIRE(!tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 0u);
        const FlyOccludedStep resumed = tracker.evaluateStep(1105u);
        PP_REQUIRE(resumed.kind == FlyOccludedStepKind::Render && resumed.waitMs == 0u);

        // Non-S_OK success (e.g., DXGI_STATUS_MODE_CHANGED) also recovers cleanly.
        PP_REQUIRE(tracker.onPresentResult(FlyPresentStatus::Occluded, 1200u) ==
                   FlyPresentAction::EnterOccluded);
        PP_REQUIRE(tracker.onTestPresentResult(
                       pp::detail::classifyFlyPresentResult(DXGI_STATUS_MODE_CHANGED), 1250u) ==
                   FlyPresentAction::RecoverAndResetClock);
        PP_REQUIRE(!tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 0u);
    }

    // Minimize while occluded arms an immediate probe on restore; subsequent occluded test
    // clears probeImmediately and resumes normal pacing, while visible test recovers.
    {
        FlyOcclusionTracker tracker{};
        PP_REQUIRE(tracker.onPresentResult(FlyPresentStatus::Occluded, 2000u) ==
                   FlyPresentAction::EnterOccluded);
        PP_REQUIRE(tracker.evaluateStep(2010u).kind == FlyOccludedStepKind::Wait);

        tracker.onMinimized();
        PP_REQUIRE(tracker.occluded && tracker.probeImmediately && tracker.nextProbeAtMs == 0u);
        const FlyOccludedStep immediate = tracker.evaluateStep(2010u);
        PP_REQUIRE(immediate.kind == FlyOccludedStepKind::ProbeTest && immediate.waitMs == 0u);

        PP_REQUIRE(tracker.onTestPresentResult(FlyPresentStatus::Occluded, 2010u) ==
                   FlyPresentAction::StayOccluded);
        PP_REQUIRE(tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 2060u);
        const FlyOccludedStep repaced = tracker.evaluateStep(2010u);
        PP_REQUIRE(repaced.kind == FlyOccludedStepKind::Wait && repaced.waitMs == 50u);

        tracker.onMinimized();
        PP_REQUIRE(tracker.probeImmediately);
        PP_REQUIRE(tracker.onTestPresentResult(FlyPresentStatus::Visible, 2015u) ==
                   FlyPresentAction::RecoverAndResetClock);
        PP_REQUIRE(!tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 0u);
    }

    // Failures during normal Present or DXGI_PRESENT_TEST return Fail and reset occlusion state.
    {
        FlyOcclusionTracker tracker{};
        PP_REQUIRE(tracker.onPresentResult(FlyPresentStatus::Occluded, 3000u) ==
                   FlyPresentAction::EnterOccluded);
        tracker.onMinimized();
        PP_REQUIRE(tracker.onPresentResult(
                       pp::detail::classifyFlyPresentResult(DXGI_ERROR_DEVICE_REMOVED), 3005u) ==
                   FlyPresentAction::Fail);
        PP_REQUIRE(!tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 0u);
        PP_REQUIRE(tracker.evaluateStep(3005u).kind == FlyOccludedStepKind::Render);

        PP_REQUIRE(tracker.onPresentResult(FlyPresentStatus::Occluded, 3100u) ==
                   FlyPresentAction::EnterOccluded);
        tracker.onMinimized();
        PP_REQUIRE(tracker.onTestPresentResult(
                       pp::detail::classifyFlyPresentResult(DXGI_ERROR_DEVICE_RESET), 3110u) ==
                   FlyPresentAction::Fail);
        PP_REQUIRE(!tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 0u);
        PP_REQUIRE(tracker.evaluateStep(3110u).kind == FlyOccludedStepKind::Render);
    }

    // Explicit reset(), visible onPresentResult while occluded, zero/custom pollIntervalMs,
    // INFINITE wait cap, and uint64 deadline saturation.
    {
        FlyOcclusionTracker tracker{};
        tracker.pollIntervalMs = 25u;
        PP_REQUIRE(tracker.onPresentResult(FlyPresentStatus::Occluded, 4000u) ==
                   FlyPresentAction::EnterOccluded);
        PP_REQUIRE(tracker.nextProbeAtMs == 4025u);
        const FlyOccludedStep customWait = tracker.evaluateStep(4010u);
        PP_REQUIRE(customWait.kind == FlyOccludedStepKind::Wait && customWait.waitMs == 15u);

        tracker.onMinimized();
        tracker.reset();
        PP_REQUIRE(!tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 0u);
        PP_REQUIRE(tracker.pollIntervalMs == 25u);
        PP_REQUIRE(tracker.evaluateStep(4010u).kind == FlyOccludedStepKind::Render);

        // Visible Present while occluded resets state and continues rendering.
        PP_REQUIRE(tracker.onPresentResult(FlyPresentStatus::Occluded, 4100u) ==
                   FlyPresentAction::EnterOccluded);
        PP_REQUIRE(tracker.onPresentResult(FlyPresentStatus::Visible, 4110u) ==
                   FlyPresentAction::Continue);
        PP_REQUIRE(!tracker.occluded && !tracker.probeImmediately && tracker.nextProbeAtMs == 0u);

        // Zero poll interval probes immediately without waiting.
        tracker.pollIntervalMs = 0u;
        PP_REQUIRE(tracker.onPresentResult(FlyPresentStatus::Occluded, 5000u) ==
                   FlyPresentAction::EnterOccluded);
        PP_REQUIRE(tracker.nextProbeAtMs == 5000u);
        const FlyOccludedStep zeroPollAt = tracker.evaluateStep(5000u);
        const FlyOccludedStep zeroPollBefore = tracker.evaluateStep(4999u);
        PP_REQUIRE(zeroPollAt.kind == FlyOccludedStepKind::ProbeTest && zeroPollAt.waitMs == 0u);
        PP_REQUIRE(zeroPollBefore.kind == FlyOccludedStepKind::ProbeTest &&
                   zeroPollBefore.waitMs == 0u);

        // Wait duration caps at 0xFFFFFFFEu so MsgWaitForMultipleObjectsEx never sees INFINITE.
        tracker.pollIntervalMs = 0xFFFFFFFFu;
        PP_REQUIRE(tracker.onPresentResult(FlyPresentStatus::Occluded, 10u) ==
                   FlyPresentAction::EnterOccluded);
        const FlyOccludedStep cappedWait = tracker.evaluateStep(10u);
        PP_REQUIRE(cappedWait.kind == FlyOccludedStepKind::Wait &&
                   cappedWait.waitMs == 0xFFFFFFFEu);
        const FlyOccludedStep backBeyondMax = tracker.evaluateStep(9u);
        PP_REQUIRE(backBeyondMax.kind == FlyOccludedStepKind::ProbeTest &&
                   backBeyondMax.waitMs == 0u);

        // Saturating deadline arithmetic near UINT64_MAX never wraps around.
        constexpr std::uint64_t kMaxU64 = (std::numeric_limits<std::uint64_t>::max)();
        tracker.pollIntervalMs = 50u;
        PP_REQUIRE(tracker.onPresentResult(FlyPresentStatus::Occluded, kMaxU64 - 10u) ==
                   FlyPresentAction::EnterOccluded);
        PP_REQUIRE(tracker.nextProbeAtMs == kMaxU64);
        const FlyOccludedStep nearMaxWait = tracker.evaluateStep(kMaxU64 - 10u);
        PP_REQUIRE(nearMaxWait.kind == FlyOccludedStepKind::Wait && nearMaxWait.waitMs == 10u);
        const FlyOccludedStep atMaxProbe = tracker.evaluateStep(kMaxU64);
        PP_REQUIRE(atMaxProbe.kind == FlyOccludedStepKind::ProbeTest && atMaxProbe.waitMs == 0u);

        PP_REQUIRE(tracker.onTestPresentResult(FlyPresentStatus::Occluded, kMaxU64) ==
                   FlyPresentAction::StayOccluded);
        PP_REQUIRE(tracker.nextProbeAtMs == kMaxU64);
        const FlyOccludedStep stayAtMax = tracker.evaluateStep(kMaxU64);
        PP_REQUIRE(stayAtMax.kind == FlyOccludedStepKind::ProbeTest && stayAtMax.waitMs == 0u);
    }
}

void testFlyWindowPumpFlyMessages() {
    constexpr std::size_t kMaxMessagesPerPump = 256u;

    // Empty source: invokes callable once, dispatches nothing, returns std::size_t(0).
    {
        std::size_t calls = 0u;
        auto emptyNext = [&]() -> bool {
            ++calls;
            return false;
        };
        static_assert(std::is_same_v<decltype(pp::detail::pumpFlyMessages(emptyNext)), std::size_t>,
                      "pp::detail::pumpFlyMessages must return std::size_t");
        PP_REQUIRE(pp::detail::pumpFlyMessages(emptyNext) == 0u);
        PP_REQUIRE(calls == 1u);
    }

    // Continuous flood: strictly bounded to 256 per invocation with no 257th consumption.
    {
        std::size_t calls = 0u;
        std::size_t consumed = 0u;
        auto floodNext = [&]() -> bool {
            ++calls;
            ++consumed;
            return true;
        };

        PP_REQUIRE(pp::detail::pumpFlyMessages(floodNext) == kMaxMessagesPerPump);
        PP_REQUIRE(calls == kMaxMessagesPerPump);
        PP_REQUIRE(consumed == kMaxMessagesPerPump);

        PP_REQUIRE(pp::detail::pumpFlyMessages(floodNext) == kMaxMessagesPerPump);
        PP_REQUIRE(calls == kMaxMessagesPerPump * 2u);
        PP_REQUIRE(consumed == kMaxMessagesPerPump * 2u);
    }

    // Exact 256-item batch: hits cap without probing a 257th time; next turn observes empty.
    {
        std::size_t remaining = kMaxMessagesPerPump;
        std::size_t turnCalls = 0u;
        auto exactNext = [&]() -> bool {
            ++turnCalls;
            if (remaining == 0u) {
                return false;
            }
            --remaining;
            return true;
        };

        PP_REQUIRE(pp::detail::pumpFlyMessages(exactNext) == kMaxMessagesPerPump);
        PP_REQUIRE(turnCalls == kMaxMessagesPerPump);
        PP_REQUIRE(remaining == 0u);

        turnCalls = 0u;
        PP_REQUIRE(pp::detail::pumpFlyMessages(exactNext) == 0u);
        PP_REQUIRE(turnCalls == 1u);
    }

    // Multi-turn FIFO drain (256 + 256 + 88 = 600): preserves order and leaves excess
    // messages untouched until subsequent turns, then reports 0 once empty.
    {
        constexpr std::size_t kTotal = kMaxMessagesPerPump * 2u + 88u;
        std::array<std::size_t, kTotal> queue{};
        std::array<std::size_t, kTotal> dispatched{};
        for (std::size_t i = 0u; i < kTotal; ++i) {
            queue[i] = 1000u + i;
        }
        std::size_t head = 0u;
        std::size_t dispatchedCount = 0u;
        std::size_t turnCalls = 0u;

        auto fifoNext = [&]() -> bool {
            ++turnCalls;
            if (head >= queue.size()) {
                return false;
            }
            dispatched[dispatchedCount++] = queue[head++];
            return true;
        };

        turnCalls = 0u;
        PP_REQUIRE(pp::detail::pumpFlyMessages(fifoNext) == kMaxMessagesPerPump);
        PP_REQUIRE(turnCalls == kMaxMessagesPerPump);
        PP_REQUIRE(head == kMaxMessagesPerPump && dispatchedCount == kMaxMessagesPerPump);

        turnCalls = 0u;
        PP_REQUIRE(pp::detail::pumpFlyMessages(fifoNext) == kMaxMessagesPerPump);
        PP_REQUIRE(turnCalls == kMaxMessagesPerPump);
        PP_REQUIRE(head == kMaxMessagesPerPump * 2u &&
                   dispatchedCount == kMaxMessagesPerPump * 2u);

        turnCalls = 0u;
        PP_REQUIRE(pp::detail::pumpFlyMessages(fifoNext) == 88u);
        PP_REQUIRE(turnCalls == 89u);
        PP_REQUIRE(head == kTotal && dispatchedCount == kTotal);

        turnCalls = 0u;
        PP_REQUIRE(pp::detail::pumpFlyMessages(fifoNext) == 0u);
        PP_REQUIRE(turnCalls == 1u);

        for (std::size_t i = 0u; i < kTotal; ++i) {
            PP_REQUIRE(dispatched[i] == 1000u + i);
        }
    }

    // Stop mid-stream (both stop sentinel returning false before dispatch, e.g. WM_QUIT,
    // and stop flag tripped by a dispatched message): halts promptly without consuming tail.
    {
        constexpr int kStopSentinel = -1;
        const std::array<int, 6> queue = {10, 20, 30, kStopSentinel, 40, 50};
        std::array<int, 6> dispatched{};
        std::size_t head = 0u;
        std::size_t dispatchedCount = 0u;
        std::size_t calls = 0u;

        auto sentinelNext = [&]() -> bool {
            ++calls;
            if (head >= queue.size()) {
                return false;
            }
            const int msg = queue[head++];
            if (msg == kStopSentinel) {
                return false;
            }
            dispatched[dispatchedCount++] = msg;
            return true;
        };

        PP_REQUIRE(pp::detail::pumpFlyMessages(sentinelNext) == 3u);
        PP_REQUIRE(calls == 4u);
        PP_REQUIRE(head == 4u);
        PP_REQUIRE(dispatchedCount == 3u);
        PP_REQUIRE(dispatched[0] == 10 && dispatched[1] == 20 && dispatched[2] == 30);
    }
    {
        const std::array<int, 5> queue = {1, 2, 3, 4, 5};
        std::array<int, 5> dispatched{};
        std::size_t head = 0u;
        std::size_t dispatchedCount = 0u;
        std::size_t calls = 0u;
        bool stopRequested = false;

        auto flagNext = [&]() -> bool {
            ++calls;
            if (stopRequested || head >= queue.size()) {
                return false;
            }
            const int msg = queue[head++];
            dispatched[dispatchedCount++] = msg;
            if (msg == 2) {
                stopRequested = true;
            }
            return true;
        };

        PP_REQUIRE(pp::detail::pumpFlyMessages(flagNext) == 2u);
        PP_REQUIRE(calls == 3u);
        PP_REQUIRE(head == 2u);
        PP_REQUIRE(dispatchedCount == 2u);
        PP_REQUIRE(dispatched[0] == 1 && dispatched[1] == 2);
    }
}

void testFlyWindowShouldFlushFrameCleanup() {
    using pp::detail::FlyPresentAction;
    using pp::detail::shouldFlushFrameCleanup;

    // Normal: only a completed, still-valid S_OK + Continue Present skips Flush.
    PP_REQUIRE(!shouldFlushFrameCleanup(true, true, S_OK, FlyPresentAction::Continue));

    // Non-S_OK success status codes still flush conservatively.
    PP_REQUIRE(shouldFlushFrameCleanup(true, true, S_FALSE, FlyPresentAction::Continue));
    PP_REQUIRE(shouldFlushFrameCleanup(true, true, DXGI_STATUS_CLIPPED, FlyPresentAction::Continue));
    PP_REQUIRE(shouldFlushFrameCleanup(
        true, true, DXGI_STATUS_MODE_CHANGED, FlyPresentAction::Continue));

    // Failure: incomplete Present (early exit/exception) or failed HRESULT/action flushes.
    PP_REQUIRE(shouldFlushFrameCleanup(false, true, S_OK, FlyPresentAction::Continue));
    PP_REQUIRE(shouldFlushFrameCleanup(false, true, E_FAIL, FlyPresentAction::Fail));
    PP_REQUIRE(shouldFlushFrameCleanup(
        true, true, DXGI_ERROR_DEVICE_REMOVED, FlyPresentAction::Fail));
    PP_REQUIRE(shouldFlushFrameCleanup(
        true, true, DXGI_ERROR_DEVICE_RESET, FlyPresentAction::Fail));
    PP_REQUIRE(shouldFlushFrameCleanup(true, true, E_FAIL, FlyPresentAction::Continue));
    PP_REQUIRE(shouldFlushFrameCleanup(true, true, S_OK, FlyPresentAction::Fail));

    // Occlusion: DXGI_STATUS_OCCLUDED and any occlusion-related action flush.
    PP_REQUIRE(shouldFlushFrameCleanup(
        true, true, DXGI_STATUS_OCCLUDED, FlyPresentAction::EnterOccluded));
    PP_REQUIRE(shouldFlushFrameCleanup(
        true, true, DXGI_STATUS_OCCLUDED, FlyPresentAction::StayOccluded));
    PP_REQUIRE(shouldFlushFrameCleanup(
        true, true, DXGI_STATUS_OCCLUDED, FlyPresentAction::Continue));
    PP_REQUIRE(shouldFlushFrameCleanup(true, true, S_OK, FlyPresentAction::EnterOccluded));
    PP_REQUIRE(shouldFlushFrameCleanup(true, true, S_OK, FlyPresentAction::StayOccluded));
    PP_REQUIRE(shouldFlushFrameCleanup(true, true, S_OK, FlyPresentAction::RecoverAndResetClock));

    // Invalidation: invalidated frame always flushes, even after S_OK + Continue.
    PP_REQUIRE(shouldFlushFrameCleanup(true, false, S_OK, FlyPresentAction::Continue));
    PP_REQUIRE(shouldFlushFrameCleanup(false, false, S_OK, FlyPresentAction::Continue));
    PP_REQUIRE(shouldFlushFrameCleanup(
        true, false, DXGI_STATUS_OCCLUDED, FlyPresentAction::EnterOccluded));
    PP_REQUIRE(shouldFlushFrameCleanup(
        true, false, DXGI_ERROR_DEVICE_REMOVED, FlyPresentAction::Fail));
}

void testFlyWindowFrameRefScopeAndDeferredRelease() {
    using pp::detail::FlyComRef;
    using pp::detail::FlyFrameRefScope;
    using pp::detail::FlyPresentAction;
    using pp::detail::canPresentFrame;
    using pp::detail::canReleaseFlyResources;
    using pp::detail::shouldFlushFrameCleanup;

    static_assert(std::is_same_v<decltype(canReleaseFlyResources(std::size_t{0u})), bool>,
                  "pp::detail::canReleaseFlyResources must return bool");
    static_assert(!std::is_copy_constructible_v<FlyFrameRefScope>,
                  "pp::detail::FlyFrameRefScope must be non-copyable");
    static_assert(!std::is_copy_assignable_v<FlyFrameRefScope>,
                  "pp::detail::FlyFrameRefScope must be non-copy-assignable");

    // canReleaseFlyResources is true strictly at zero depth.
    PP_REQUIRE(canReleaseFlyResources(0u));
    PP_REQUIRE(!canReleaseFlyResources(1u));
    PP_REQUIRE(!canReleaseFlyResources(2u));
    PP_REQUIRE(!canReleaseFlyResources((std::numeric_limits<std::size_t>::max)()));

    // Nested FlyFrameRefScope tracks depth cleanly and blocks release until outermost exits.
    {
        std::size_t depth = 0u;
        PP_REQUIRE(canReleaseFlyResources(depth));
        {
            FlyFrameRefScope outer(depth);
            PP_REQUIRE(depth == 1u);
            PP_REQUIRE(!canReleaseFlyResources(depth));
            {
                FlyFrameRefScope inner(depth);
                PP_REQUIRE(depth == 2u);
                PP_REQUIRE(!canReleaseFlyResources(depth));
            }
            PP_REQUIRE(depth == 1u);
            PP_REQUIRE(!canReleaseFlyResources(depth));
        }
        PP_REQUIRE(depth == 0u);
        PP_REQUIRE(canReleaseFlyResources(depth));
    }

    // Reentrant shutdown during a frame defers COM release until frame refs and scope drop,
    // then teardown destroys RTV (id 2) strictly before swapchain (id 1).
    {
        std::array<int, 4> destroyLog{};
        std::size_t destroyCount = 0u;
        FakeComObject swapObj{1, 1, 0, 0, &destroyLog, &destroyCount};
        FakeComObject rtvObj{2, 1, 0, 0, &destroyLog, &destroyCount};

        FlyComRef<FakeComObject> hostSwapChain;
        *hostSwapChain.put() = &swapObj;
        FlyComRef<FakeComObject> hostRtv;
        *hostRtv.put() = &rtvObj;

        std::size_t activeDepth = 0u;
        bool quitRequested = false;
        auto tryReleaseHostResources = [&]() {
            if (canReleaseFlyResources(activeDepth)) {
                hostRtv.reset();
                hostSwapChain.reset();
            }
        };

        {
            FlyFrameRefScope frameScope(activeDepth);
            FlyComRef<FakeComObject> frameSwapChain =
                FlyComRef<FakeComObject>::acquire(hostSwapChain.get());
            FlyComRef<FakeComObject> frameRtv =
                FlyComRef<FakeComObject>::acquire(hostRtv.get());

            PP_REQUIRE(activeDepth == 1u && !canReleaseFlyResources(activeDepth));
            PP_REQUIRE(swapObj.refs == 2 && rtvObj.refs == 2);
            PP_REQUIRE(canPresentFrame(
                quitRequested, true, hostSwapChain.get(), frameSwapChain.get(),
                hostRtv.get(), frameRtv.get()));

            // Simulate reentrant WM_CLOSE / WM_DESTROY during callback: release is deferred.
            quitRequested = true;
            tryReleaseHostResources();

            PP_REQUIRE(hostSwapChain.get() == &swapObj && hostRtv.get() == &rtvObj);
            PP_REQUIRE(swapObj.refs == 2 && rtvObj.refs == 2);
            PP_REQUIRE(destroyCount == 0u);
            PP_REQUIRE(!canPresentFrame(
                quitRequested, true, hostSwapChain.get(), frameSwapChain.get(),
                hostRtv.get(), frameRtv.get()));
            PP_REQUIRE(shouldFlushFrameCleanup(false, false, S_OK, FlyPresentAction::Continue));
        }

        // Frame refs and scope have dropped; host shutdown can now release in COM order.
        PP_REQUIRE(activeDepth == 0u && canReleaseFlyResources(activeDepth));
        PP_REQUIRE(swapObj.refs == 1 && rtvObj.refs == 1);
        PP_REQUIRE(swapObj.releases == 1 && rtvObj.releases == 1);
        PP_REQUIRE(destroyCount == 0u);

        tryReleaseHostResources();
        PP_REQUIRE(!hostSwapChain && !hostRtv);
        PP_REQUIRE(rtvObj.refs == 0 && swapObj.refs == 0);
        PP_REQUIRE(rtvObj.releases == 2 && swapObj.releases == 2);
        PP_REQUIRE(destroyCount == 2u);
        PP_REQUIRE(destroyLog[0] == 2 && destroyLog[1] == 1);
    }

    // Callback exception unwinds nested FlyFrameRefScope and borrowed COM refs cleanly,
    // returning depth to zero so subsequent shutdown releases RTV before swapchain.
    {
        std::array<int, 4> destroyLog{};
        std::size_t destroyCount = 0u;
        FakeComObject swapObj{1, 1, 0, 0, &destroyLog, &destroyCount};
        FakeComObject rtvObj{2, 1, 0, 0, &destroyLog, &destroyCount};

        FlyComRef<FakeComObject> hostSwapChain;
        *hostSwapChain.put() = &swapObj;
        FlyComRef<FakeComObject> hostRtv;
        *hostRtv.put() = &rtvObj;

        struct SimulatedCallbackError {};
        std::size_t activeDepth = 0u;
        bool caught = false;
        auto throwingCallback = [&]() {
            FlyFrameRefScope nestedScope(activeDepth);
            PP_REQUIRE(activeDepth == 2u && !canReleaseFlyResources(activeDepth));
            throw SimulatedCallbackError{};
        };

        try {
            FlyFrameRefScope frameScope(activeDepth);
            FlyComRef<FakeComObject> frameSwapChain =
                FlyComRef<FakeComObject>::acquire(hostSwapChain.get());
            FlyComRef<FakeComObject> frameRtv =
                FlyComRef<FakeComObject>::acquire(hostRtv.get());
            PP_REQUIRE(activeDepth == 1u && !canReleaseFlyResources(activeDepth));
            PP_REQUIRE(swapObj.refs == 2 && rtvObj.refs == 2);
            throwingCallback();
        } catch (const SimulatedCallbackError&) {
            caught = true;
        }

        PP_REQUIRE(caught);
        PP_REQUIRE(activeDepth == 0u && canReleaseFlyResources(activeDepth));
        PP_REQUIRE(swapObj.refs == 1 && rtvObj.refs == 1);
        PP_REQUIRE(swapObj.releases == 1 && rtvObj.releases == 1);
        PP_REQUIRE(destroyCount == 0u);
        PP_REQUIRE(shouldFlushFrameCleanup(false, true, S_OK, FlyPresentAction::Continue));

        if (canReleaseFlyResources(activeDepth)) {
            hostRtv.reset();
            hostSwapChain.reset();
        }
        PP_REQUIRE(rtvObj.refs == 0 && swapObj.refs == 0);
        PP_REQUIRE(rtvObj.releases == 2 && swapObj.releases == 2);
        PP_REQUIRE(destroyCount == 2u);
        PP_REQUIRE(destroyLog[0] == 2 && destroyLog[1] == 1);
    }
}

void testFlyWindowCanContinueFlyStartup() {
    using pp::detail::canContinueFlyStartup;

    static_assert(std::is_same_v<decltype(canContinueFlyStartup(false, true, true)), bool>,
                  "pp::detail::canContinueFlyStartup must return bool");

    // Full truth table for (quitRequested, sameWindow, windowAlive):
    // true only when !quitRequested && sameWindow && windowAlive.
    PP_REQUIRE(!canContinueFlyStartup(false, false, false));
    PP_REQUIRE(!canContinueFlyStartup(false, false, true));
    PP_REQUIRE(!canContinueFlyStartup(false, true, false));
    PP_REQUIRE(canContinueFlyStartup(false, true, true));
    PP_REQUIRE(!canContinueFlyStartup(true, false, false));
    PP_REQUIRE(!canContinueFlyStartup(true, false, true));
    PP_REQUIRE(!canContinueFlyStartup(true, true, false));
    PP_REQUIRE(!canContinueFlyStartup(true, true, true));
}

void testFlyWindowTeardownInputGuards() {
    using pp::detail::FlyWindowFocusSnapshot;
    using pp::detail::canAcceptFlyWindowInput;
    using pp::detail::canAcceptForegroundInputPolicy;

    static_assert(std::is_same_v<decltype(canAcceptFlyWindowInput(false, true)), bool>,
                  "pp::detail::canAcceptFlyWindowInput must return bool");

    // Full truth table for (quitRequested, sameWindow):
    // true only when !quitRequested && sameWindow.
    PP_REQUIRE(!canAcceptFlyWindowInput(false, false));
    PP_REQUIRE(canAcceptFlyWindowInput(false, true));
    PP_REQUIRE(!canAcceptFlyWindowInput(true, false));
    PP_REQUIRE(!canAcceptFlyWindowInput(true, true));

    // Quit/teardown blocks foreground input and cursor engagement even with an otherwise
    // fully eligible focused window snapshot.
    FlyWindowFocusSnapshot active{};
    active.hasHwnd = true;
    active.isForeground = true;
    active.isActive = true;
    active.hasKeyboardFocus = true;
    active.isVisible = true;
    active.isEnabled = true;
    active.isIconic = false;

    PP_REQUIRE(canAcceptForegroundInputPolicy(active, true, false, false));
    PP_REQUIRE(canAcceptForegroundInputPolicy(active, true, false, false, false));

    const bool canAcceptOnQuit = canAcceptForegroundInputPolicy(active, true, false, false, true);
    PP_REQUIRE(!canAcceptOnQuit);
    PP_REQUIRE(!pp::detail::canBeginCursorEngage(canAcceptOnQuit, false, false));
    PP_REQUIRE(!pp::detail::canCompleteCursorEngage(canAcceptOnQuit, true));
    PP_REQUIRE(pp::detail::mouseActivateResult(canAcceptOnQuit, HTCLIENT) == MA_ACTIVATEANDEAT);
}

void testFlyWindowFrameCleanupGuard() {
    enum class Event { Unbind, ResetRtv, Flush, ResetSwapChain, ResetContext };

    struct EventLog {
        std::array<Event, 8> items{};
        std::size_t count = 0u;
        void push(Event e) noexcept {
            if (count < items.size()) { items[count] = e; }
            ++count;
        }
    };

    struct FakeContext {
        EventLog* log = nullptr;
        std::size_t unbindCalls = 0u, flushCalls = 0u;
        bool unbindArgsZero = false;
        void OMSetRenderTargets(unsigned numViews, const void* rtvs, const void* dsv) noexcept {
            unbindArgsZero = (numViews == 0u && rtvs == nullptr && dsv == nullptr);
            ++unbindCalls;
            if (log) { log->push(Event::Unbind); }
        }
        void Flush() noexcept {
            ++flushCalls;
            if (log) { log->push(Event::Flush); }
        }
    };

    struct FakeContextRef {
        FakeContext* ptr = nullptr;
        EventLog* log = nullptr;
        explicit operator bool() const noexcept { return ptr != nullptr; }
        FakeContext* operator->() const noexcept { return ptr; }
        void reset() noexcept {
            if (ptr != nullptr) { ptr = nullptr; if (log) { log->push(Event::ResetContext); } }
        }
    };

    struct FakeHandleRef {
        bool held = true;
        EventLog* log = nullptr;
        Event resetEvent = Event::ResetRtv;
        explicit operator bool() const noexcept { return held; }
        void reset() noexcept {
            if (held) { held = false; if (log) { log->push(resetEvent); } }
        }
    };

    struct SimulatedFrameError {};
    struct Case {
        bool hasContext, clearFlushFlag, invalidateFrame, throwInScope;
        std::size_t expectedValidChecks, expectedFlushCalls, expectedEventCount;
        Event expectedEvents[5];
    };

    constexpr Case kCases[] = {
        // 1. Exceptional unwind keeps default flushContext == true and runs full cleanup order.
        {true, false, false, true, 0u, 1u, 5u,
         {Event::Unbind, Event::ResetRtv, Event::Flush, Event::ResetSwapChain, Event::ResetContext}},
        // 2. Invalidated normal exit still flushes even when flushContext was cleared to false.
        {true, true, true, false, 1u, 1u, 5u,
         {Event::Unbind, Event::ResetRtv, Event::Flush, Event::ResetSwapChain, Event::ResetContext}},
        // 3. Valid normal exit with flushContext == false skips Flush while keeping release order.
        {true, true, false, false, 1u, 0u, 4u,
         {Event::Unbind, Event::ResetRtv, Event::ResetSwapChain, Event::ResetContext}},
        // 4. Empty context skips OMSetRenderTargets/Flush while still releasing RTV before swapchain.
        {false, false, true, false, 0u, 0u, 2u,
         {Event::ResetRtv, Event::ResetSwapChain}},
    };

    for (const Case& tc : kCases) {
        EventLog log{};
        FakeContext ctx{&log};
        FakeContextRef frameContext{tc.hasContext ? &ctx : nullptr, &log};
        FakeHandleRef frameSwapChain{true, &log, Event::ResetSwapChain};
        FakeHandleRef frameRtv{true, &log, Event::ResetRtv};
        bool frameValid = true, allHeldDuringCheck = false, caught = false;
        std::size_t validChecks = 0u;
        auto isFrameStillValid = [&]() noexcept -> bool {
            ++validChecks;
            allHeldDuringCheck = static_cast<bool>(frameContext) &&
                                 static_cast<bool>(frameSwapChain) &&
                                 static_cast<bool>(frameRtv);
            return frameValid && allHeldDuringCheck;
        };

        try {
            pp::detail::FlyFrameCleanup cleanup{
                frameContext, frameSwapChain, frameRtv, isFrameStillValid};
            static_assert(std::is_same_v<decltype(cleanup.flushContext), bool>,
                          "pp::detail::FlyFrameCleanup::flushContext must be bool");
            static_assert(std::is_nothrow_destructible_v<decltype(cleanup)>,
                          "pp::detail::FlyFrameCleanup must be nothrow-destructible");
            PP_REQUIRE(cleanup.flushContext);
            if (tc.clearFlushFlag) { cleanup.flushContext = false; }
            if (tc.invalidateFrame) { frameValid = false; }
            if (tc.throwInScope) { throw SimulatedFrameError{}; }
        } catch (const SimulatedFrameError&) {
            caught = true;
        }

        PP_REQUIRE(caught == tc.throwInScope);
        PP_REQUIRE(validChecks == tc.expectedValidChecks);
        PP_REQUIRE(tc.expectedValidChecks == 0u || allHeldDuringCheck);
        PP_REQUIRE(!frameContext && !frameSwapChain && !frameRtv);
        PP_REQUIRE(ctx.unbindCalls == (tc.hasContext ? 1u : 0u) &&
                   ctx.unbindArgsZero == tc.hasContext &&
                   ctx.flushCalls == tc.expectedFlushCalls);
        PP_REQUIRE(log.count == tc.expectedEventCount);
        for (std::size_t i = 0u; i < tc.expectedEventCount; ++i) {
            PP_REQUIRE(log.items[i] == tc.expectedEvents[i]);
        }
    }
}
#endif

} // namespace

#if defined(_WIN32)
namespace pp {
namespace detail {

struct FlyWindowHostTestAccess {
    static HWND createMessageOnlyWindow(FlyWindowHost& host) noexcept {
        host.teardown();

        const HINSTANCE hInstance = GetModuleHandleW(nullptr);
        if (!hInstance) {
            return nullptr;
        }
        wchar_t candidateClassName[64]{};
        formatFlyWindowClassName(candidateClassName, reinterpret_cast<std::uintptr_t>(&host));

        WNDCLASSEXW existing{};
        existing.cbSize = sizeof(WNDCLASSEXW);
        if (GetClassInfoExW(hInstance, candidateClassName, &existing) != FALSE) {
            return nullptr;
        }

        host.hInstance_ = hInstance;
        for (std::size_t i = 0u; i < 64u; ++i) {
            host.className_[i] = candidateClassName[i];
        }

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc = &FlyWindowHost::windowProc;
        wc.hInstance = host.hInstance_;
        wc.lpszClassName = host.className_;
        if (RegisterClassExW(&wc) == 0u) {
            host.teardown();
            return nullptr;
        }
        host.classRegistered_ = true;

        const HWND createdHwnd = CreateWindowExW(
            0u,
            host.className_,
            L"",
            0u,
            0,
            0,
            0,
            0,
            HWND_MESSAGE,
            nullptr,
            host.hInstance_,
            &host);
        if (!createdHwnd || host.hwnd_ != createdHwnd || IsWindow(createdHwnd) == FALSE) {
            if (createdHwnd != nullptr && createdHwnd != host.hwnd_) {
                host.destroyAndDetachWindow(createdHwnd);
            }
            host.teardown();
            return nullptr;
        }
        return createdHwnd;
    }

    static WNDPROC productionWndProc() noexcept { return &FlyWindowHost::windowProc; }
    static HINSTANCE instance(const FlyWindowHost& host) noexcept { return host.hInstance_; }
    static const wchar_t* className(const FlyWindowHost& host) noexcept { return host.className_; }
    static bool classRegistered(const FlyWindowHost& host) noexcept { return host.classRegistered_; }
    static HWND hwnd(const FlyWindowHost& host) noexcept { return host.hwnd_; }
    static bool quitRequested(const FlyWindowHost& host) noexcept { return host.quitRequested_; }
    static std::size_t& activeFrameRefDepth(FlyWindowHost& host) noexcept {
        return host.activeFrameRefDepth_;
    }
    static bool canContinueStartup(const FlyWindowHost& host, HWND target) noexcept {
        return host.canContinueStartup(target);
    }
    static bool canAcceptWindowInput(const FlyWindowHost& host, HWND target) noexcept {
        return host.canAcceptWindowInput(target);
    }
    static bool pumpOneMessage(FlyWindowHost& host, int& exitCode) noexcept {
        return host.pumpOneMessage(exitCode);
    }
    static void attachSwapChainResources(FlyWindowHost& host,
                                         IDXGISwapChain* swapChain,
                                         ID3D11RenderTargetView* backBufferRtv) noexcept {
        host.swapChain_ = FlyComRef<IDXGISwapChain>::acquire(swapChain);
        host.backBufferRtv_ = FlyComRef<ID3D11RenderTargetView>::acquire(backBufferRtv);
    }
    static bool hasSwapChainResources(const FlyWindowHost& host) noexcept {
        return static_cast<bool>(host.swapChain_) || static_cast<bool>(host.backBufferRtv_);
    }
    static void seedNonCursorState(FlyWindowHost& host) noexcept {
        host.occlusion_.occluded = true;
        host.occlusion_.probeImmediately = true;
        host.occlusion_.nextProbeAtMs = 4321u;
        host.input_.hasFocus = true;
        host.input_.keyW = true;
        host.input_.keyLeftCtrl = true;
        host.input_.pendingMouseX = 12.0;
        host.inMenuLoop_ = true;
        host.inSizeMove_ = true;
    }
    static bool isStateCleared(const FlyWindowHost& host) noexcept {
        return !host.occlusion_.occluded &&
               !host.occlusion_.probeImmediately &&
               host.occlusion_.nextProbeAtMs == 0u &&
               !host.input_.hasFocus &&
               !host.input_.engaged &&
               !host.input_.keyW &&
               !host.input_.hasSystemModifier() &&
               host.input_.pendingMouseX == 0.0 &&
               host.input_.pendingMouseY == 0.0 &&
               !host.inMenuLoop_ &&
               !host.inSizeMove_ &&
               !host.hasCursorHold() &&
               !host.rawInputRegistered_;
    }
};

} // namespace detail
} // namespace pp

namespace {

void testFlyWindowMessageOnlyWndProcTeardown() {
    using pp::detail::FlyFrameRefScope;
    using pp::detail::FlyWindowHost;
    using pp::detail::FlyWindowHostTestAccess;

    auto drainAndDetectQuit = []() noexcept -> bool {
        MSG msg{};
        bool found = false;
        while (PeekMessageW(&msg, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) != FALSE) {
            found = true;
        }
        return found;
    };

    auto isClassRegistered = [](HINSTANCE hInstance, const wchar_t* className) noexcept -> bool {
        WNDCLASSEXW probe{};
        probe.cbSize = sizeof(WNDCLASSEXW);
        return hInstance != nullptr && className != nullptr && className[0] != L'\0' &&
               GetClassInfoExW(hInstance, className, &probe) != FALSE;
    };

    struct MessageWindowCleanup {
        FlyWindowHost& host;
        HINSTANCE hInstance = nullptr;
        wchar_t className[64]{};
        HWND hwnd = nullptr;

        explicit MessageWindowCleanup(FlyWindowHost& target) noexcept : host(target) {}
        MessageWindowCleanup(const MessageWindowCleanup&) = delete;
        MessageWindowCleanup& operator=(const MessageWindowCleanup&) = delete;

        ~MessageWindowCleanup() noexcept {
            if (hwnd != nullptr && IsWindow(hwnd) != FALSE &&
                FlyWindowHostTestAccess::hwnd(host) != hwnd) {
                DestroyWindow(hwnd);
            }
            host.teardown();
            if (hwnd != nullptr && IsWindow(hwnd) != FALSE) {
                DestroyWindow(hwnd);
            }
            if (hInstance != nullptr && className[0] != L'\0') {
                WNDCLASSEXW probe{};
                probe.cbSize = sizeof(WNDCLASSEXW);
                if (GetClassInfoExW(hInstance, className, &probe) != FALSE) {
                    UnregisterClassW(className, hInstance);
                }
            }
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) != FALSE) {
            }
        }
    };

    auto createVerifiedMessageWindow = [&](FlyWindowHost& host,
                                           MessageWindowCleanup& cleanup) -> HWND {
        PP_REQUIRE(!drainAndDetectQuit());
        const HWND hwnd = FlyWindowHostTestAccess::createMessageOnlyWindow(host);
        PP_REQUIRE(hwnd != nullptr);

        cleanup.hwnd = hwnd;
        cleanup.hInstance = FlyWindowHostTestAccess::instance(host);
        const wchar_t* name = FlyWindowHostTestAccess::className(host);
        for (std::size_t i = 0u; i < 64u; ++i) {
            cleanup.className[i] = name[i];
            if (name[i] == L'\0') {
                break;
            }
        }
        cleanup.className[63] = L'\0';

        WNDCLASSEXW classInfo{};
        classInfo.cbSize = sizeof(WNDCLASSEXW);
        PP_REQUIRE(GetClassInfoExW(cleanup.hInstance, cleanup.className, &classInfo) != FALSE);
        PP_REQUIRE(classInfo.lpfnWndProc == FlyWindowHostTestAccess::productionWndProc());
        PP_REQUIRE(FlyWindowHostTestAccess::classRegistered(host));

        // Verify strictly HWND_MESSAGE (never desktop, never visible, never focused/active).
        PP_REQUIRE(IsWindow(hwnd) != FALSE);
        PP_REQUIRE(IsWindowVisible(hwnd) == FALSE);
        PP_REQUIRE((GetWindowLongPtrW(hwnd, GWL_STYLE) & static_cast<LONG_PTR>(WS_VISIBLE)) == 0);
        const HWND messageParent = GetAncestor(hwnd, GA_PARENT);
        PP_REQUIRE(messageParent != nullptr && messageParent != GetDesktopWindow());
        PP_REQUIRE(GetParent(hwnd) == nullptr);
        PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, cleanup.className, nullptr) == hwnd);
        PP_REQUIRE(GetForegroundWindow() != hwnd);
        PP_REQUIRE(GetActiveWindow() != hwnd);
        PP_REQUIRE(GetFocus() != hwnd);

        // Verify production WM_NCCREATE attached host and GWLP_USERDATA.
        PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == hwnd);
        PP_REQUIRE(GetWindowLongPtrW(hwnd, GWLP_USERDATA) ==
                   reinterpret_cast<LONG_PTR>(&host));
        PP_REQUIRE(!FlyWindowHostTestAccess::quitRequested(host));
        PP_REQUIRE(FlyWindowHostTestAccess::activeFrameRefDepth(host) == 0u);
        PP_REQUIRE(FlyWindowHostTestAccess::canContinueStartup(host, hwnd));
        PP_REQUIRE(FlyWindowHostTestAccess::canAcceptWindowInput(host, hwnd));
        return hwnd;
    };

    // 1. Synchronous WM_CLOSE at zero frame-ref depth destroys the HWND_MESSAGE window
    //    immediately via production wndproc (WM_CLOSE -> WM_DESTROY -> WM_NCDESTROY),
    //    clears state without posting WM_QUIT, and teardown unregisters the class cleanly.
    {
        FlyWindowHost host;
        MessageWindowCleanup cleanup{host};
        const HWND hwnd = createVerifiedMessageWindow(host, cleanup);

        FlyWindowHostTestAccess::seedNonCursorState(host);
        PP_REQUIRE(!FlyWindowHostTestAccess::isStateCleared(host));

        const LRESULT closeResult = SendMessageW(hwnd, WM_CLOSE, 0u, 0);
        PP_REQUIRE(closeResult == 0);
        PP_REQUIRE(IsWindow(hwnd) == FALSE);
        PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, cleanup.className, nullptr) == nullptr);
        PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == nullptr);
        PP_REQUIRE(FlyWindowHostTestAccess::quitRequested(host));
        PP_REQUIRE(!FlyWindowHostTestAccess::canContinueStartup(host, hwnd));
        PP_REQUIRE(!FlyWindowHostTestAccess::canAcceptWindowInput(host, hwnd));
        PP_REQUIRE(FlyWindowHostTestAccess::isStateCleared(host));
        PP_REQUIRE(!drainAndDetectQuit());

        host.teardown();
        PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == nullptr);
        PP_REQUIRE(!FlyWindowHostTestAccess::classRegistered(host));
        PP_REQUIRE(!FlyWindowHostTestAccess::quitRequested(host));
        PP_REQUIRE(!isClassRegistered(cleanup.hInstance, cleanup.className));
        PP_REQUIRE(!drainAndDetectQuit());

        host.teardown();
        PP_REQUIRE(!isClassRegistered(cleanup.hInstance, cleanup.className));
        PP_REQUIRE(!drainAndDetectQuit());
    }

    // 2. Direct DestroyWindow exercises production WM_DESTROY + WM_NCDESTROY teardown
    //    (specifically WM_NCDESTROY clearing self->hwnd_ and GWLP_USERDATA) with no WM_QUIT.
    {
        FlyWindowHost host;
        MessageWindowCleanup cleanup{host};
        const HWND hwnd = createVerifiedMessageWindow(host, cleanup);

        FlyWindowHostTestAccess::seedNonCursorState(host);
        PP_REQUIRE(!FlyWindowHostTestAccess::isStateCleared(host));

        PP_REQUIRE(DestroyWindow(hwnd) != FALSE);
        PP_REQUIRE(IsWindow(hwnd) == FALSE);
        PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, cleanup.className, nullptr) == nullptr);
        PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == nullptr);
        PP_REQUIRE(FlyWindowHostTestAccess::quitRequested(host));
        PP_REQUIRE(!FlyWindowHostTestAccess::canContinueStartup(host, hwnd));
        PP_REQUIRE(!FlyWindowHostTestAccess::canAcceptWindowInput(host, hwnd));
        PP_REQUIRE(FlyWindowHostTestAccess::isStateCleared(host));
        PP_REQUIRE(!drainAndDetectQuit());

        host.teardown();
        PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == nullptr);
        PP_REQUIRE(!FlyWindowHostTestAccess::classRegistered(host));
        PP_REQUIRE(!FlyWindowHostTestAccess::quitRequested(host));
        PP_REQUIRE(!isClassRegistered(cleanup.hInstance, cleanup.className));
        PP_REQUIRE(!drainAndDetectQuit());
    }

    // 3. Deferred WM_CLOSE while activeFrameRefDepth_ > 0 marks quitRequested_, resets
    //    state, and blocks startup/input while keeping the HWND_MESSAGE window alive until
    //    the frame scope unwinds and host teardown completes destruction & class cleanup.
    {
        FlyWindowHost host;
        MessageWindowCleanup cleanup{host};
        const HWND hwnd = createVerifiedMessageWindow(host, cleanup);

        FlyWindowHostTestAccess::seedNonCursorState(host);
        PP_REQUIRE(!FlyWindowHostTestAccess::isStateCleared(host));

        {
            FlyFrameRefScope activeScope{FlyWindowHostTestAccess::activeFrameRefDepth(host)};
            PP_REQUIRE(FlyWindowHostTestAccess::activeFrameRefDepth(host) == 1u);

            const LRESULT deferredCloseResult = SendMessageW(hwnd, WM_CLOSE, 0u, 0);
            PP_REQUIRE(deferredCloseResult == 0);
            PP_REQUIRE(FlyWindowHostTestAccess::quitRequested(host));
            PP_REQUIRE(!FlyWindowHostTestAccess::canContinueStartup(host, hwnd));
            PP_REQUIRE(!FlyWindowHostTestAccess::canAcceptWindowInput(host, hwnd));
            PP_REQUIRE(FlyWindowHostTestAccess::isStateCleared(host));

            // Destruction stays deferred while activeFrameRefDepth_ > 0 (even on repeat WM_CLOSE).
            PP_REQUIRE(IsWindow(hwnd) != FALSE);
            PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, cleanup.className, nullptr) == hwnd);
            PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == hwnd);
            PP_REQUIRE(GetWindowLongPtrW(hwnd, GWLP_USERDATA) ==
                       reinterpret_cast<LONG_PTR>(&host));
            PP_REQUIRE(SendMessageW(hwnd, WM_CLOSE, 0u, 0) == 0);
            PP_REQUIRE(IsWindow(hwnd) != FALSE);
            PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == hwnd);
            PP_REQUIRE(!drainAndDetectQuit());
        }

        // Frame scope exited: window remains alive until host teardown runs.
        PP_REQUIRE(FlyWindowHostTestAccess::activeFrameRefDepth(host) == 0u);
        PP_REQUIRE(IsWindow(hwnd) != FALSE);
        PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == hwnd);
        PP_REQUIRE(FlyWindowHostTestAccess::quitRequested(host));

        host.teardown();
        PP_REQUIRE(IsWindow(hwnd) == FALSE);
        PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, cleanup.className, nullptr) == nullptr);
        PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == nullptr);
        PP_REQUIRE(!FlyWindowHostTestAccess::classRegistered(host));
        PP_REQUIRE(!FlyWindowHostTestAccess::quitRequested(host));
        PP_REQUIRE(!isClassRegistered(cleanup.hInstance, cleanup.className));
        PP_REQUIRE(!drainAndDetectQuit());
    }

    // 4. Nested frame references (depth 0 -> 1 -> 2 -> 1 -> 0) with WM_CLOSE during an active
    //    nested frame: destruction stays deferred across partial unwind (depth 2 -> 1, including
    //    a follow-up WM_CLOSE at depth 1), then completes synchronously via post-unwind WM_CLOSE
    //    once the outermost frame reference unwinds to depth 0, and teardown unregisters the class.
    {
        FlyWindowHost host;
        MessageWindowCleanup cleanup{host};
        const HWND hwnd = createVerifiedMessageWindow(host, cleanup);

        FlyWindowHostTestAccess::seedNonCursorState(host);
        PP_REQUIRE(!FlyWindowHostTestAccess::isStateCleared(host));

        {
            FlyFrameRefScope outerScope{FlyWindowHostTestAccess::activeFrameRefDepth(host)};
            PP_REQUIRE(FlyWindowHostTestAccess::activeFrameRefDepth(host) == 1u);

            {
                FlyFrameRefScope innerScope{FlyWindowHostTestAccess::activeFrameRefDepth(host)};
                PP_REQUIRE(FlyWindowHostTestAccess::activeFrameRefDepth(host) == 2u);

                // Close during nested active frame (depth 2): marks quit, clears state, defers destroy.
                PP_REQUIRE(SendMessageW(hwnd, WM_CLOSE, 0u, 0) == 0);
                PP_REQUIRE(FlyWindowHostTestAccess::quitRequested(host));
                PP_REQUIRE(!FlyWindowHostTestAccess::canContinueStartup(host, hwnd));
                PP_REQUIRE(!FlyWindowHostTestAccess::canAcceptWindowInput(host, hwnd));
                PP_REQUIRE(FlyWindowHostTestAccess::isStateCleared(host));
                PP_REQUIRE(IsWindow(hwnd) != FALSE);
                PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, cleanup.className, nullptr) == hwnd);
                PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == hwnd);
                PP_REQUIRE(GetWindowLongPtrW(hwnd, GWLP_USERDATA) ==
                           reinterpret_cast<LONG_PTR>(&host));
                PP_REQUIRE(!drainAndDetectQuit());
            }

            // Inner frame reference unwound (depth 2 -> 1): outer frame is still active, so the
            // window remains alive and a follow-up WM_CLOSE at depth 1 stays deferred.
            PP_REQUIRE(FlyWindowHostTestAccess::activeFrameRefDepth(host) == 1u);
            PP_REQUIRE(IsWindow(hwnd) != FALSE);
            PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, cleanup.className, nullptr) == hwnd);
            PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == hwnd);
            PP_REQUIRE(GetWindowLongPtrW(hwnd, GWLP_USERDATA) ==
                       reinterpret_cast<LONG_PTR>(&host));
            PP_REQUIRE(FlyWindowHostTestAccess::quitRequested(host));

            FlyWindowHostTestAccess::seedNonCursorState(host);
            PP_REQUIRE(!FlyWindowHostTestAccess::isStateCleared(host));

            PP_REQUIRE(SendMessageW(hwnd, WM_CLOSE, 0u, 0) == 0);
            PP_REQUIRE(FlyWindowHostTestAccess::quitRequested(host));
            PP_REQUIRE(!FlyWindowHostTestAccess::canContinueStartup(host, hwnd));
            PP_REQUIRE(!FlyWindowHostTestAccess::canAcceptWindowInput(host, hwnd));
            PP_REQUIRE(FlyWindowHostTestAccess::isStateCleared(host));
            PP_REQUIRE(IsWindow(hwnd) != FALSE);
            PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, cleanup.className, nullptr) == hwnd);
            PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == hwnd);
            PP_REQUIRE(GetWindowLongPtrW(hwnd, GWLP_USERDATA) ==
                       reinterpret_cast<LONG_PTR>(&host));
            PP_REQUIRE(!drainAndDetectQuit());
        }

        // Outer frame reference unwound (depth 1 -> 0): window stays alive until a post-unwind
        // WM_CLOSE or host.teardown() runs; post-unwind WM_CLOSE now destroys synchronously.
        PP_REQUIRE(FlyWindowHostTestAccess::activeFrameRefDepth(host) == 0u);
        PP_REQUIRE(IsWindow(hwnd) != FALSE);
        PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, cleanup.className, nullptr) == hwnd);
        PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == hwnd);
        PP_REQUIRE(GetWindowLongPtrW(hwnd, GWLP_USERDATA) ==
                   reinterpret_cast<LONG_PTR>(&host));
        PP_REQUIRE(FlyWindowHostTestAccess::quitRequested(host));

        PP_REQUIRE(SendMessageW(hwnd, WM_CLOSE, 0u, 0) == 0);
        PP_REQUIRE(IsWindow(hwnd) == FALSE);
        PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, cleanup.className, nullptr) == nullptr);
        PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == nullptr);
        PP_REQUIRE(FlyWindowHostTestAccess::quitRequested(host));
        PP_REQUIRE(!FlyWindowHostTestAccess::canContinueStartup(host, hwnd));
        PP_REQUIRE(!FlyWindowHostTestAccess::canAcceptWindowInput(host, hwnd));
        PP_REQUIRE(FlyWindowHostTestAccess::isStateCleared(host));
        PP_REQUIRE(FlyWindowHostTestAccess::classRegistered(host));
        PP_REQUIRE(isClassRegistered(cleanup.hInstance, cleanup.className));
        PP_REQUIRE(!drainAndDetectQuit());

        host.teardown();
        PP_REQUIRE(FlyWindowHostTestAccess::hwnd(host) == nullptr);
        PP_REQUIRE(!FlyWindowHostTestAccess::classRegistered(host));
        PP_REQUIRE(!FlyWindowHostTestAccess::quitRequested(host));
        PP_REQUIRE(!isClassRegistered(cleanup.hInstance, cleanup.className));
        PP_REQUIRE(!drainAndDetectQuit());

        host.teardown();
        PP_REQUIRE(!isClassRegistered(cleanup.hInstance, cleanup.className));
        PP_REQUIRE(!drainAndDetectQuit());
    }
}

struct PeerMarkerWindow {
    static constexpr UINT kFirst = WM_APP + 1u;
    static constexpr UINT kSecond = WM_APP + 2u;
    HINSTANCE hInstance = GetModuleHandleW(nullptr);
    wchar_t className[64]{};
    ATOM classAtom = 0u;
    HWND hwnd = nullptr;
    std::size_t firstCount = 0u, secondCount = 0u;

    PeerMarkerWindow() noexcept {
        if (!hInstance) { return; }
        pp::detail::formatFlyWindowClassName(className, reinterpret_cast<std::uintptr_t>(this));
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc = &wndProc;
        wc.hInstance = hInstance;
        wc.lpszClassName = className;
        if ((classAtom = RegisterClassExW(&wc)) == 0u) { return; }
        hwnd = CreateWindowExW(
            0u, className, L"", 0u, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hInstance, nullptr);
        if (hwnd != nullptr) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        }
    }
    PeerMarkerWindow(const PeerMarkerWindow&) = delete;
    PeerMarkerWindow& operator=(const PeerMarkerWindow&) = delete;
    ~PeerMarkerWindow() noexcept {
        if (hwnd != nullptr && IsWindow(hwnd) != FALSE) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            MSG msg{};
            while (PeekMessageW(&msg, hwnd, 0u, 0u, PM_REMOVE) != FALSE) {}
            DestroyWindow(hwnd);
        }
        if (classAtom != 0u) { UnregisterClassW(className, hInstance); }
    }
    static LRESULT CALLBACK wndProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) noexcept {
        auto* self = reinterpret_cast<PeerMarkerWindow*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
        if (self != nullptr && (msg == kFirst || msg == kSecond)) {
            ++(msg == kFirst ? self->firstCount : self->secondCount);
            return 0;
        }
        return DefWindowProcW(wnd, msg, wp, lp);
    }
};

struct ScopedCloseDuringPeekHook;
thread_local ScopedCloseDuringPeekHook* gCloseDuringPeekHook = nullptr;

struct ScopedCloseDuringPeekHook {
    HHOOK hook = nullptr;
    HWND hostHwnd = nullptr, peerHwnd = nullptr;
    bool triggered = false;
    LRESULT closeResult = -1;
    ScopedCloseDuringPeekHook* prev = nullptr;

    ScopedCloseDuringPeekHook(HWND host, HWND peer) noexcept
        : hostHwnd(host), peerHwnd(peer), prev(gCloseDuringPeekHook) {
        gCloseDuringPeekHook = this;
        hook = SetWindowsHookExW(WH_GETMESSAGE, &getMsgProc, nullptr, GetCurrentThreadId());
    }
    ScopedCloseDuringPeekHook(const ScopedCloseDuringPeekHook&) = delete;
    ScopedCloseDuringPeekHook& operator=(const ScopedCloseDuringPeekHook&) = delete;
    ~ScopedCloseDuringPeekHook() noexcept { unhook(); }
    void unhook() noexcept {
        if (hook != nullptr) { UnhookWindowsHookEx(hook); hook = nullptr; }
        if (gCloseDuringPeekHook == this) { gCloseDuringPeekHook = prev; }
    }
    static LRESULT CALLBACK getMsgProc(int code, WPARAM wParam, LPARAM lParam) noexcept {
        ScopedCloseDuringPeekHook* self = gCloseDuringPeekHook;
        const HHOOK nextHook = self ? self->hook : nullptr;
        if (code == HC_ACTION && self != nullptr && !self->triggered &&
            (wParam & static_cast<WPARAM>(PM_REMOVE)) != 0u && lParam != 0) {
            const auto* msg = reinterpret_cast<const MSG*>(lParam);
            if (msg->hwnd == self->peerHwnd && msg->message == PeerMarkerWindow::kFirst) {
                self->triggered = true;
                self->closeResult = SendMessageW(self->hostHwnd, WM_CLOSE, 0u, 0);
            }
        }
        return CallNextHookEx(nextHook, code, wParam, lParam);
    }
};

void testFlyWindowPumpOneMessageCloseDuringPeek() {
    using Access = pp::detail::FlyWindowHostTestAccess;
    constexpr UINT kFirst = PeerMarkerWindow::kFirst, kSecond = PeerMarkerWindow::kSecond;

    pp::detail::FlyWindowHost host;
    const HWND hostHwnd = Access::createMessageOnlyWindow(host);
    PP_REQUIRE(hostHwnd != nullptr);
    PeerMarkerWindow peer;
    PP_REQUIRE(peer.hwnd != nullptr && IsWindow(peer.hwnd) != FALSE && peer.hwnd != hostHwnd);

    MSG msg{};
    for (int i = 0; i < 64 && PeekMessageW(&msg, nullptr, 0u, 0u, PM_REMOVE) != FALSE; ++i) {
        PP_REQUIRE(msg.message != WM_QUIT);
        DispatchMessageW(&msg);
    }
    PP_REQUIRE(PostMessageW(peer.hwnd, kFirst, 0u, 0) != FALSE);
    PP_REQUIRE(PostMessageW(peer.hwnd, kSecond, 0u, 0) != FALSE);

    int exitCode = 77;
    ScopedCloseDuringPeekHook hookGuard{hostHwnd, peer.hwnd};
    PP_REQUIRE(hookGuard.hook != nullptr);
    const std::size_t pumped = pp::detail::pumpFlyMessages([&]() noexcept -> bool {
        return Access::pumpOneMessage(host, exitCode);
    });
    hookGuard.unhook();

    PP_REQUIRE(hookGuard.triggered && hookGuard.closeResult == 0);
    PP_REQUIRE(Access::quitRequested(host) && Access::hwnd(host) == nullptr &&
               IsWindow(hostHwnd) == FALSE);
    PP_REQUIRE(pumped < pp::detail::kMaxFlyMessagesPerPump);
    PP_REQUIRE(peer.firstCount == 1u && peer.secondCount == 0u);
    PP_REQUIRE(!Access::pumpOneMessage(host, exitCode));
    PP_REQUIRE(peer.firstCount == 1u && peer.secondCount == 0u && exitCode == 77);
    PP_REQUIRE(PeekMessageW(&msg, peer.hwnd, kSecond, kSecond, PM_REMOVE) != FALSE &&
               msg.hwnd == peer.hwnd && msg.message == kSecond);
    PP_REQUIRE(PeekMessageW(&msg, peer.hwnd, kFirst, kFirst, PM_REMOVE) == FALSE);
    PP_REQUIRE(PeekMessageW(&msg, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) == FALSE);

    host.teardown();
    PP_REQUIRE(!Access::classRegistered(host) && !Access::quitRequested(host));
}

struct ReentrantCloseProbe {
    HWND hwnd = nullptr;
    bool triggerClose = false;
    bool closeSent = false;
    bool aliveOnReleaseEntry = false;
    bool aliveBeforeClose = false;
    bool aliveAfterClose = false;
    LRESULT closeResult = -1;
    std::size_t releaseOrder = 0u;
    std::size_t* releaseSequence = nullptr;
    std::size_t* otherReleaseCalls = nullptr;
    std::size_t otherReleaseCallsBeforeClose = 0u;
    std::size_t otherReleaseCallsAfterClose = 0u;
    ULONG refs = 0u;
    std::size_t releaseCalls = 0u;

    ULONG addRef() noexcept { return ++refs; }

    ULONG release() noexcept {
        ++releaseCalls;
        if (releaseSequence != nullptr && releaseOrder == 0u) {
            releaseOrder = ++(*releaseSequence);
        }
        if (releaseCalls == 1u && hwnd != nullptr) {
            aliveOnReleaseEntry = (IsWindow(hwnd) != FALSE);
        }
        if (refs > 0u) {
            --refs;
        }
        if (triggerClose && !closeSent && hwnd != nullptr) {
            closeSent = true;
            aliveBeforeClose = (IsWindow(hwnd) != FALSE);
            if (otherReleaseCalls != nullptr) {
                otherReleaseCallsBeforeClose = *otherReleaseCalls;
            }
            closeResult = SendMessageW(hwnd, WM_CLOSE, 0u, 0);
            aliveAfterClose = (IsWindow(hwnd) != FALSE);
            if (otherReleaseCalls != nullptr) {
                otherReleaseCallsAfterClose = *otherReleaseCalls;
            }
        }
        return refs;
    }
};

struct FakeTeardownRtv final : public ID3D11RenderTargetView {
    ReentrantCloseProbe probe{};

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** ppv) override {
        if (ppv != nullptr) { *ppv = nullptr; }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return probe.addRef(); }
    ULONG STDMETHODCALLTYPE Release() override { return probe.release(); }
    void STDMETHODCALLTYPE GetDevice(ID3D11Device** ppDevice) override {
        if (ppDevice != nullptr) { *ppDevice = nullptr; }
    }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override {
        return E_NOTIMPL;
    }
    void STDMETHODCALLTYPE GetResource(ID3D11Resource** ppResource) override {
        if (ppResource != nullptr) { *ppResource = nullptr; }
    }
    void STDMETHODCALLTYPE GetDesc(D3D11_RENDER_TARGET_VIEW_DESC*) override {}
};

struct FakeTeardownSwapChain final : public IDXGISwapChain {
    ReentrantCloseProbe probe{};

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** ppv) override {
        if (ppv != nullptr) { *ppv = nullptr; }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return probe.addRef(); }
    ULONG STDMETHODCALLTYPE Release() override { return probe.release(); }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID, void** ppParent) override {
        if (ppParent != nullptr) { *ppParent = nullptr; }
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID, void** ppDevice) override {
        if (ppDevice != nullptr) { *ppDevice = nullptr; }
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE Present(UINT, UINT) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetBuffer(UINT, REFIID, void** ppSurface) override {
        if (ppSurface != nullptr) { *ppSurface = nullptr; }
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetFullscreenState(BOOL, IDXGIOutput*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFullscreenState(BOOL*, IDXGIOutput** ppTarget) override {
        if (ppTarget != nullptr) { *ppTarget = nullptr; }
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_SWAP_CHAIN_DESC*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ResizeBuffers(UINT, UINT, UINT, DXGI_FORMAT, UINT) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE ResizeTarget(const DXGI_MODE_DESC*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetContainingOutput(IDXGIOutput** ppOutput) override {
        if (ppOutput != nullptr) { *ppOutput = nullptr; }
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetFrameStatistics(DXGI_FRAME_STATISTICS*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetLastPresentCount(UINT*) override { return E_NOTIMPL; }
};

void testFlyWindowTeardownCloseDuringComRelease() {
    using Access = pp::detail::FlyWindowHostTestAccess;

    for (const bool triggerDuringRtvRelease : {true, false}) {
        std::size_t releaseSequence = 0u;
        FakeTeardownSwapChain swapChain{};
        FakeTeardownRtv rtv{};
        pp::detail::FlyWindowHost host;

        const HWND hwnd = Access::createMessageOnlyWindow(host);
        PP_REQUIRE(hwnd != nullptr && IsWindow(hwnd) != FALSE);
        PP_REQUIRE(IsWindowVisible(hwnd) == FALSE);
        PP_REQUIRE((GetWindowLongPtrW(hwnd, GWL_STYLE) & static_cast<LONG_PTR>(WS_VISIBLE)) == 0);
        const HWND messageParent = GetAncestor(hwnd, GA_PARENT);
        PP_REQUIRE(messageParent != nullptr && messageParent != GetDesktopWindow());
        PP_REQUIRE(GetForegroundWindow() != hwnd && GetActiveWindow() != hwnd &&
                   GetFocus() != hwnd);

        const HINSTANCE hInstance = Access::instance(host);
        wchar_t className[64]{};
        const wchar_t* hostClassName = Access::className(host);
        for (std::size_t i = 0u; i < 64u; ++i) {
            className[i] = hostClassName[i];
            if (hostClassName[i] == L'\0') {
                break;
            }
        }
        className[63] = L'\0';

        rtv.probe.hwnd = hwnd;
        rtv.probe.triggerClose = triggerDuringRtvRelease;
        rtv.probe.releaseSequence = &releaseSequence;
        rtv.probe.otherReleaseCalls = &swapChain.probe.releaseCalls;

        swapChain.probe.hwnd = hwnd;
        swapChain.probe.triggerClose = !triggerDuringRtvRelease;
        swapChain.probe.releaseSequence = &releaseSequence;
        swapChain.probe.otherReleaseCalls = &rtv.probe.releaseCalls;

        Access::attachSwapChainResources(host, &swapChain, &rtv);
        PP_REQUIRE(Access::hasSwapChainResources(host));
        PP_REQUIRE(rtv.probe.refs == 1u && swapChain.probe.refs == 1u);
        PP_REQUIRE(Access::activeFrameRefDepth(host) == 0u);

        host.teardown();

        PP_REQUIRE(rtv.probe.releaseCalls == 1u && rtv.probe.refs == 0u);
        PP_REQUIRE(swapChain.probe.releaseCalls == 1u && swapChain.probe.refs == 0u);
        PP_REQUIRE(rtv.probe.releaseOrder == 1u && swapChain.probe.releaseOrder == 2u);
        PP_REQUIRE(rtv.probe.aliveOnReleaseEntry);
        PP_REQUIRE(swapChain.probe.aliveOnReleaseEntry);

        const ReentrantCloseProbe& activeProbe =
            triggerDuringRtvRelease ? rtv.probe : swapChain.probe;
        PP_REQUIRE(activeProbe.closeSent);
        PP_REQUIRE(activeProbe.closeResult == 0);
        PP_REQUIRE(activeProbe.aliveBeforeClose);
        PP_REQUIRE(activeProbe.aliveAfterClose);
        if (triggerDuringRtvRelease) {
            PP_REQUIRE(rtv.probe.otherReleaseCallsBeforeClose == 0u);
            PP_REQUIRE(rtv.probe.otherReleaseCallsAfterClose == 0u);
        } else {
            PP_REQUIRE(swapChain.probe.otherReleaseCallsBeforeClose == 1u);
            PP_REQUIRE(swapChain.probe.otherReleaseCallsAfterClose == 1u);
        }

        PP_REQUIRE(IsWindow(hwnd) == FALSE);
        PP_REQUIRE(FindWindowExW(HWND_MESSAGE, nullptr, className, nullptr) == nullptr);
        PP_REQUIRE(Access::hwnd(host) == nullptr);
        PP_REQUIRE(!Access::hasSwapChainResources(host));
        PP_REQUIRE(!Access::classRegistered(host));
        PP_REQUIRE(!Access::quitRequested(host));
        PP_REQUIRE(Access::activeFrameRefDepth(host) == 0u);

        WNDCLASSEXW probeClass{};
        probeClass.cbSize = sizeof(WNDCLASSEXW);
        PP_REQUIRE(GetClassInfoExW(hInstance, className, &probeClass) == FALSE);

        MSG quitMsg{};
        PP_REQUIRE(PeekMessageW(&quitMsg, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) == FALSE);

        host.teardown();
        PP_REQUIRE(rtv.probe.releaseCalls == 1u && swapChain.probe.releaseCalls == 1u);
        PP_REQUIRE(GetClassInfoExW(hInstance, className, &probeClass) == FALSE);
        PP_REQUIRE(PeekMessageW(&quitMsg, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) == FALSE);
    }
}

} // namespace
#endif

int main() {
    try {
        testZeroDefaultsAndIdle();
        testCameraAxisAlignment();
        testMouseLookAndRotatedMotion();
        testFastShift();
        testDiagonalNormalization();
        testFrameIndependence();
        testDtAndPitchClamping();
        testNonFiniteSafety();
        testCustomConfig();
        testScalarHelpersAndCanonicalization();
        testFlyBasisCameraParityAndHighPitch();
        testEdgeCasesAndLongSessionStability();
#if defined(_WIN32)
        testFlyWindowInputAndFocusPolicies();
        testFlyWindowCaptureAndFocusSafetyPolicies();
        testFlyWindowFrameComLifetimeAndPresentPolicy();
        testFlyWindowOcclusionAndPresentClassification();
        testFlyWindowPumpFlyMessages();
        testFlyWindowShouldFlushFrameCleanup();
        testFlyWindowFrameRefScopeAndDeferredRelease();
        testFlyWindowCanContinueFlyStartup();
        testFlyWindowTeardownInputGuards();
        testFlyWindowFrameCleanupGuard();
        testFlyWindowMessageOnlyWndProcTeardown();
        testFlyWindowPumpOneMessageCloseDuringPeek();
        testFlyWindowTeardownCloseDuringComRelease();
#endif
        std::cout << "free_fly_tests: all synthetic checks passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "free_fly_tests FAILED: " << ex.what() << '\n';
        return 1;
    }
}
