#include "core/free_fly.hpp"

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

} // namespace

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
        std::cout << "free_fly_tests: all synthetic checks passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "free_fly_tests FAILED: " << ex.what() << '\n';
        return 1;
    }
}
