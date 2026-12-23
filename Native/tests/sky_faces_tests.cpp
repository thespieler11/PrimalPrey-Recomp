#include "renderer/sky_faces.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHalfPi = 0.5 * kPi;

// Static API contract checks.
static_assert(pp::kSkyFaceCount == 5u, "Skybox must have exactly 5 faces (no bottom face)");
static_assert(static_cast<std::uint8_t>(pp::SkyFace::Front) == 0u, "Front must match stock index 0");
static_assert(static_cast<std::uint8_t>(pp::SkyFace::Left) == 1u, "Left must match stock index 1");
static_assert(static_cast<std::uint8_t>(pp::SkyFace::Back) == 2u, "Back must match stock index 2");
static_assert(static_cast<std::uint8_t>(pp::SkyFace::Right) == 3u, "Right must match stock index 3");
static_assert(static_cast<std::uint8_t>(pp::SkyFace::Top) == 4u, "Top must match stock index 4");

static_assert(std::is_aggregate_v<pp::SkyVec3>, "SkyVec3 must be a C++17 aggregate");
static_assert(std::is_aggregate_v<pp::SkyUv>, "SkyUv must be a C++17 aggregate");
static_assert(std::is_aggregate_v<pp::SkyUvBounds>, "SkyUvBounds must be a C++17 aggregate");
static_assert(std::is_aggregate_v<pp::SkyFaceBasis>, "SkyFaceBasis must be a C++17 aggregate");
static_assert(std::is_aggregate_v<pp::SkyDirectionSample>, "SkyDirectionSample must be a C++17 aggregate");
static_assert(std::is_aggregate_v<pp::SkyCameraBasis>, "SkyCameraBasis must be a C++17 aggregate");
static_assert(std::is_aggregate_v<pp::SkyQuadVertex>, "SkyQuadVertex must be a C++17 aggregate");
static_assert(std::is_aggregate_v<pp::SkyFaceQuad>, "SkyFaceQuad must be a C++17 aggregate");

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

Vec3d toVec3d(pp::SkyVec3 v) noexcept {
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

Vec3d sub3(Vec3d a, Vec3d b) noexcept {
    return Vec3d{a.x - b.x, a.y - b.y, a.z - b.z};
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
        throw std::runtime_error("sky_faces test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("sky_faces near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tol));
    }
}

template <typename Fn>
void requireThrowsInvalidArgument(Fn&& fn, const char* expr, int line) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    } catch (const std::exception& ex) {
        throw std::runtime_error("Expected std::invalid_argument at line " + std::to_string(line) +
                                 " (" + expr + "), caught different exception: " + ex.what());
    }
    throw std::runtime_error("Expected std::invalid_argument at line " + std::to_string(line) +
                             " (" + expr + "), but nothing was thrown");
}

#define PP_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define PP_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)
#define PP_REQUIRE_THROWS_INVALID_ARG(expr) \
    requireThrowsInvalidArgument([&]() { static_cast<void>(expr); }, #expr, __LINE__)

void requireVec3Near(pp::SkyVec3 actual, Vec3d expected, double tol, int line) {
    requireNearCheck(static_cast<double>(actual.x), expected.x, tol, "vec.x", line);
    requireNearCheck(static_cast<double>(actual.y), expected.y, tol, "vec.y", line);
    requireNearCheck(static_cast<double>(actual.z), expected.z, tol, "vec.z", line);
}

#define PP_REQUIRE_VEC3_NEAR(actual, expected, tol) \
    requireVec3Near((actual), (expected), (tol), __LINE__)

// Independent reference D3D11 cubemap face formula for the 5 non-bottom faces.
struct RefD3D11Sample {
    bool openBottom = false;
    pp::SkyFace face = pp::SkyFace::Front;
    double u = 0.0;
    double v = 0.0;
};

RefD3D11Sample referenceD3D11FiveFace(double x, double y, double z) noexcept {
    const double ax = std::abs(x);
    const double ay = std::abs(y);
    const double az = std::abs(z);
    if (y < 0.0 && ay > ax && ay > az) {
        return RefD3D11Sample{true, pp::SkyFace::Front, 0.0, 0.0};
    }
    if (y > 0.0 && ay >= ax && ay >= az) {
        // D3D11 +Y: sc = +x, tc = +z, ma = +y
        return RefD3D11Sample{false, pp::SkyFace::Top, 0.5 * (1.0 + x / ay), 0.5 * (1.0 + z / ay)};
    }
    if (az >= ax) {
        if (z >= 0.0) {
            // D3D11 +Z: sc = +x, tc = -y, ma = +z
            return RefD3D11Sample{false, pp::SkyFace::Front, 0.5 * (1.0 + x / az), 0.5 * (1.0 - y / az)};
        }
        // D3D11 -Z: sc = -x, tc = -y, ma = -z
        return RefD3D11Sample{false, pp::SkyFace::Back, 0.5 * (1.0 - x / az), 0.5 * (1.0 - y / az)};
    }
    if (x >= 0.0) {
        // D3D11 +X: sc = -z, tc = -y, ma = +x
        return RefD3D11Sample{false, pp::SkyFace::Right, 0.5 * (1.0 - z / ax), 0.5 * (1.0 - y / ax)};
    }
    // D3D11 -X: sc = +z, tc = -y, ma = -x
    return RefD3D11Sample{false, pp::SkyFace::Left, 0.5 * (1.0 + z / ax), 0.5 * (1.0 - y / ax)};
}

void testStockSkyNamingAndParsing() {
    // 1. Exact 0x5FEC8C..0x5FECB3 suffix order and SkyHelper_50BCD0 draw order.
    PP_REQUIRE(pp::kStockSkyLoadOrder == (std::array<pp::SkyFace, 5u>{{
        pp::SkyFace::Front,
        pp::SkyFace::Left,
        pp::SkyFace::Back,
        pp::SkyFace::Right,
        pp::SkyFace::Top,
    }}));
    PP_REQUIRE(pp::kStockSkyDrawOrder == (std::array<pp::SkyFace, 5u>{{
        pp::SkyFace::Top,
        pp::SkyFace::Front,
        pp::SkyFace::Right,
        pp::SkyFace::Back,
        pp::SkyFace::Left,
    }}));
    PP_REQUIRE(pp::kSkyFaceSuffixes[0] == "_front");
    PP_REQUIRE(pp::kSkyFaceSuffixes[1] == "_left");
    PP_REQUIRE(pp::kSkyFaceSuffixes[2] == "_back");
    PP_REQUIRE(pp::kSkyFaceSuffixes[3] == "_right");
    PP_REQUIRE(pp::kSkyFaceSuffixes[4] == "_top");

    for (std::size_t i = 0u; i < pp::kSkyFaceCount; ++i) {
        const auto faceOpt = pp::skyFaceFromIndex(i);
        PP_REQUIRE(faceOpt.has_value());
        PP_REQUIRE(pp::isValidSkyFace(*faceOpt));
        PP_REQUIRE(pp::skyFaceIndex(*faceOpt) == i);
        PP_REQUIRE(pp::skyFaceSuffix(*faceOpt) == pp::kSkyFaceSuffixes[i]);
        PP_REQUIRE(pp::skyFaceName(*faceOpt) == pp::kSkyFaceNames[i]);
        PP_REQUIRE(pp::parseSkyFaceSuffix(pp::kSkyFaceSuffixes[i]) == faceOpt);
        PP_REQUIRE(pp::parseSkyFaceSuffix(pp::kSkyFaceNames[i]) == faceOpt);
    }
    PP_REQUIRE(!pp::skyFaceFromIndex(5u).has_value());
    PP_REQUIRE(!pp::isValidSkyFace(static_cast<pp::SkyFace>(5u)));
    PP_REQUIRE(pp::skyFaceSuffix(static_cast<pp::SkyFace>(99u)).empty());
    PP_REQUIRE(pp::skyFaceName(static_cast<pp::SkyFace>(99u)).empty());

    // Case-insensitive suffix parsing and strict 5-face rejection of _bottom.
    PP_REQUIRE(pp::parseSkyFaceSuffix("_FRONT") == pp::SkyFace::Front);
    PP_REQUIRE(pp::parseSkyFaceSuffix("Left") == pp::SkyFace::Left);
    PP_REQUIRE(pp::parseSkyFaceSuffix("_BaCk") == pp::SkyFace::Back);
    PP_REQUIRE(pp::parseSkyFaceSuffix("RIGHT") == pp::SkyFace::Right);
    PP_REQUIRE(pp::parseSkyFaceSuffix("_TOP") == pp::SkyFace::Top);
    PP_REQUIRE(!pp::parseSkyFaceSuffix("_bottom").has_value());
    PP_REQUIRE(!pp::parseSkyFaceSuffix("bottom").has_value());
    PP_REQUIRE(!pp::parseSkyFaceSuffix("").has_value());
    PP_REQUIRE(!pp::parseSkyFaceSuffix("_up").has_value());
    PP_REQUIRE(!pp::parseSkyFaceSuffix(std::string_view("_top\0", 5u)).has_value());

    // 2. All 8 stock Dino.cat SkyTextures stems x 5 faces = 40 filenames, catalog paths, and staged prefixes.
    PP_REQUIRE(pp::kStockSkyboxStems.size() == 8u);
    std::uint32_t stagedIndex = 55u;
    for (std::string_view stem : pp::kStockSkyboxStems) {
        const std::string bgFile = std::string(stem) + ".stx";
        const auto stripped = pp::stripStockSkyBackgroundExtension(bgFile);
        PP_REQUIRE(stripped.has_value() && *stripped == stem);

        const auto files = pp::makeStockSkyFaceFilenames(stem);
        for (std::size_t i = 0u; i < pp::kSkyFaceCount; ++i) {
            const pp::SkyFace expectedFace = pp::kStockSkyLoadOrder[i];
            const std::string expectedStem = std::string(stem) + std::string(pp::kSkyFaceSuffixes[i]);
            const std::string expectedFile = expectedStem + ".stx";
            PP_REQUIRE(pp::makeStockSkyFaceStem(stem, expectedFace) == expectedStem);
            PP_REQUIRE(pp::makeStockSkyFaceFilename(stem, expectedFace) == expectedFile);
            PP_REQUIRE(files[i] == expectedFile);

            // Bare filename.
            const auto parsedBare = pp::parseStockSkyFaceName(expectedFile);
            PP_REQUIRE(parsedBare.has_value());
            PP_REQUIRE(parsedBare->stem == stem);
            PP_REQUIRE(parsedBare->normalizedStem == stem);
            PP_REQUIRE(parsedBare->face == expectedFace);
            PP_REQUIRE(!parsedBare->hadNumericPrefix);

            // Dino.cat path with backslash and space ("2d art\Skyboxes\<stem>_<face>.stx").
            const std::string catPath = "2d art\\Skyboxes\\" + expectedFile;
            const auto parsedCat = pp::parseStockSkyFaceName(catPath);
            PP_REQUIRE(parsedCat.has_value());
            PP_REQUIRE(parsedCat->stem == stem);
            PP_REQUIRE(parsedCat->face == expectedFace);
            PP_REQUIRE(!parsedCat->hadNumericPrefix);

            // file;-prefixed catalog path.
            const auto parsedFileScheme = pp::parseStockSkyFaceName("FILE;" + catPath);
            PP_REQUIRE(parsedFileScheme.has_value());
            PP_REQUIRE(parsedFileScheme->stem == stem);
            PP_REQUIRE(parsedFileScheme->face == expectedFace);
            PP_REQUIRE(!parsedFileScheme->hadNumericPrefix);

            // Flat staged 4-digit numeric prefix ("0055-day_front.stx").
            std::ostringstream oss;
            oss << std::setw(4) << std::setfill('0') << stagedIndex++ << "-" << expectedFile;
            const auto parsedStaged = pp::parseStockSkyFaceName(oss.str());
            PP_REQUIRE(parsedStaged.has_value());
            PP_REQUIRE(parsedStaged->stem == stem);
            PP_REQUIRE(parsedStaged->face == expectedFace);
            PP_REQUIRE(parsedStaged->hadNumericPrefix);

            // Extensionless stem.
            const auto parsedStemOnly = pp::parseStockSkyFaceName(expectedStem);
            PP_REQUIRE(parsedStemOnly.has_value());
            PP_REQUIRE(parsedStemOnly->stem == stem);
            PP_REQUIRE(parsedStemOnly->face == expectedFace);
        }
    }

    // Case preservation vs normalizedStem and .jpg/.jpeg externalized images.
    {
        const auto parsedJpg = pp::parseStockSkyFaceName("Home/Skyboxes/Day2_Right.JPG");
        PP_REQUIRE(parsedJpg.has_value());
        PP_REQUIRE(parsedJpg->stem == "Day2");
        PP_REQUIRE(parsedJpg->normalizedStem == "day2");
        PP_REQUIRE(parsedJpg->face == pp::SkyFace::Right);
        PP_REQUIRE(!parsedJpg->hadNumericPrefix);

        const auto parsedJpeg = pp::parseStockSkyFaceName("0094-Night_TOP.jpeg");
        PP_REQUIRE(parsedJpeg.has_value());
        PP_REQUIRE(parsedJpeg->stem == "Night");
        PP_REQUIRE(parsedJpeg->normalizedStem == "night");
        PP_REQUIRE(parsedJpeg->face == pp::SkyFace::Top);
        PP_REQUIRE(parsedJpeg->hadNumericPrefix);
    }

    // Malformed, unsafe, or non-5-face names must fail closed.
    PP_REQUIRE(!pp::stripStockSkyBackgroundExtension(".stx").has_value());
    PP_REQUIRE(!pp::stripStockSkyBackgroundExtension("day.png").has_value());
    PP_REQUIRE(!pp::stripStockSkyBackgroundExtension("../day.stx").has_value());
    PP_REQUIRE(!pp::stripStockSkyBackgroundExtension("   .stx").has_value());
    PP_REQUIRE(!pp::stripStockSkyBackgroundExtension(std::string_view("day\0.stx", 8u)).has_value());

    const std::array<std::string_view, 14u> badNames{{
        "",
        "   ",
        "day_bottom.stx",
        "2d art\\Skyboxes\\day_bottom.stx",
        "_front.stx",
        "0071-_front.stx",
        "0071-   _top.stx",
        "../day_front.stx",
        "Skyboxes/./day_front.stx",
        "C:\\Skyboxes\\day_front.stx",
        "Skyboxes\\day_front.stx\\",
        "day_front.png",
        "day_north.stx",
        "file;",
    }};
    for (std::string_view bad : badNames) {
        PP_REQUIRE(!pp::parseStockSkyFaceName(bad).has_value());
    }
    PP_REQUIRE(!pp::parseStockSkyFaceName(std::string_view("day_front.stx\0", 14u)).has_value());
    PP_REQUIRE(!pp::parseStockSkyFaceName("day\n_front.stx").has_value());

    PP_REQUIRE_THROWS_INVALID_ARG(pp::makeStockSkyFaceStem("", pp::SkyFace::Front));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::makeStockSkyFaceStem("..", pp::SkyFace::Front));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::makeStockSkyFaceStem("a/b", pp::SkyFace::Front));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::makeStockSkyFaceStem("day", static_cast<pp::SkyFace>(5u)));
}

void testFaceBasesAndHandedness() {
    const std::array<Vec3d, 5u> expectedOutward{{
        {0.0, 0.0, 1.0},  // Front (+Z)
        {-1.0, 0.0, 0.0}, // Left  (-X)
        {0.0, 0.0, -1.0}, // Back  (-Z)
        {1.0, 0.0, 0.0},  // Right (+X)
        {0.0, 1.0, 0.0},  // Top   (+Y)
    }};

    for (std::size_t i = 0u; i < pp::kSkyFaceCount; ++i) {
        const pp::SkyFace face = pp::kStockSkyLoadOrder[i];
        const pp::SkyFaceBasis b = pp::skyFaceBasis(face);
        PP_REQUIRE(b.face == face);

        const Vec3d out = toVec3d(b.outward);
        const Vec3d u = toVec3d(b.uAxis);
        const Vec3d v = toVec3d(b.vAxis);
        const Vec3d negV{-v.x, -v.y, -v.z};

        PP_REQUIRE_VEC3_NEAR(b.outward, expectedOutward[i], 1e-7);
        PP_REQUIRE_NEAR(len3(out), 1.0, 1e-7);
        PP_REQUIRE_NEAR(len3(u), 1.0, 1e-7);
        PP_REQUIRE_NEAR(len3(v), 1.0, 1e-7);
        PP_REQUIRE_NEAR(dot3(out, u), 0.0, 1e-7);
        PP_REQUIRE_NEAR(dot3(out, v), 0.0, 1e-7);
        PP_REQUIRE_NEAR(dot3(u, v), 0.0, 1e-7);

        // D3D LH viewer frame inside cube: right = uAxis, up = -vAxis, forward = outward.
        const Vec3d crossRightUp = cross3(u, negV);
        PP_REQUIRE_NEAR(crossRightUp.x, out.x, 1e-7);
        PP_REQUIRE_NEAR(crossRightUp.y, out.y, 1e-7);
        PP_REQUIRE_NEAR(crossRightUp.z, out.z, 1e-7);

        // Inward face normal for CW winding: cross(uAxis, vAxis) == -outward.
        const Vec3d crossUV = cross3(u, v);
        PP_REQUIRE_NEAR(crossUV.x, -out.x, 1e-7);
        PP_REQUIRE_NEAR(crossUV.y, -out.y, 1e-7);
        PP_REQUIRE_NEAR(crossUV.z, -out.z, 1e-7);
    }
}

void testCardinalCentersScaleInvarianceAndD3D11Reference() {
    // 1. Exact cardinal face centers across extreme scales (1e-30 to 1e30).
    const std::array<float, 6u> scales{{1e-30f, 1e-6f, 1.f, 79.1875f, 1e6f, 1e30f}};
    for (pp::SkyFace face : pp::kStockSkyLoadOrder) {
        const pp::SkyFaceBasis b = pp::skyFaceBasis(face);
        for (float s : scales) {
            const pp::SkyVec3 dir{b.outward.x * s, b.outward.y * s, b.outward.z * s};
            const pp::SkyDirectionSample sample = pp::mapDirectionToSkyFace(dir);
            PP_REQUIRE(sample.valid);
            PP_REQUIRE(!sample.hitOpenBottom);
            PP_REQUIRE(!sample.clampedToBottomEdge);
            PP_REQUIRE(sample.face == face);
            PP_REQUIRE_NEAR(sample.u, 0.5, 1e-6);
            PP_REQUIRE_NEAR(sample.v, 0.5, 1e-6);
        }
    }

    // 2. Dense synthetic 3D grid cross-checked against independent D3D11 cubemap formulas.
    const std::array<double, 9u> coords{{-1.0, -0.75, -0.4, -0.1, 0.0, 0.1, 0.4, 0.75, 1.0}};
    std::size_t testedValid = 0u;
    std::size_t testedOpenBottom = 0u;

    for (double x : coords) {
        for (double y : coords) {
            for (double z : coords) {
                if (x == 0.0 && y == 0.0 && z == 0.0) {
                    continue;
                }
                const RefD3D11Sample ref = referenceD3D11FiveFace(x, y, z);
                const pp::SkyVec3 dir{
                    static_cast<float>(x),
                    static_cast<float>(y),
                    static_cast<float>(z),
                };
                const pp::SkyDirectionSample actual = pp::mapDirectionToSkyFace(
                    dir, pp::SkyBottomPolicy::RejectOpenBottom, pp::kSkyUvUnit);

                if (ref.openBottom) {
                    PP_REQUIRE(!actual.valid);
                    PP_REQUIRE(actual.hitOpenBottom);
                    PP_REQUIRE(!actual.clampedToBottomEdge);
                    ++testedOpenBottom;
                } else {
                    PP_REQUIRE(actual.valid);
                    PP_REQUIRE(!actual.hitOpenBottom);
                    PP_REQUIRE(!actual.clampedToBottomEdge);
                    PP_REQUIRE(actual.face == ref.face);
                    PP_REQUIRE_NEAR(actual.u, ref.u, 1e-6);
                    PP_REQUIRE_NEAR(actual.v, ref.v, 1e-6);
                    ++testedValid;
                }
            }
        }
    }
    PP_REQUIRE(testedValid > 500u);
    PP_REQUIRE(testedOpenBottom > 50u);
}

void testRoundTripInvertibilityAndUvBounds() {
    const pp::SkyUvBounds halfTexel256 = pp::makeHalfTexelSkyUvBounds(256u);
    PP_REQUIRE_NEAR(halfTexel256.minUv, 0.5 / 256.0, 1e-9);
    PP_REQUIRE_NEAR(halfTexel256.maxUv, 1.0 - 0.5 / 256.0, 1e-9);

    const pp::SkyUvBounds halfTexel2 = pp::makeHalfTexelSkyUvBounds(2u);
    PP_REQUIRE_NEAR(halfTexel2.minUv, 0.25, 1e-9);
    PP_REQUIRE_NEAR(halfTexel2.maxUv, 0.75, 1e-9);

    const std::array<pp::SkyUvBounds, 3u> uvBoundsSet{{
        pp::kSkyUvUnit,
        pp::kStockSkyUvInset,
        halfTexel256,
    }};

    const std::array<double, 7u> tGrid{{0.0, 0.05, 0.25, 0.5, 0.75, 0.95, 1.0}};

    for (pp::SkyUvBounds bounds : uvBoundsSet) {
        PP_REQUIRE(pp::isValidSkyUvBounds(bounds));
        const double lo = static_cast<double>(bounds.minUv);
        const double span = static_cast<double>(bounds.maxUv) - lo;

        for (pp::SkyFace face : pp::kStockSkyLoadOrder) {
            for (double tu : tGrid) {
                for (double tv : tGrid) {
                    const float u = static_cast<float>(lo + span * tu);
                    const float v = static_cast<float>(lo + span * tv);

                    const auto cubePt = pp::skyFaceUvToCubePoint(face, u, v, bounds);
                    const auto unitDir = pp::skyFaceUvToDirection(face, u, v, bounds);
                    PP_REQUIRE(cubePt.has_value());
                    PP_REQUIRE(unitDir.has_value());
                    PP_REQUIRE_NEAR(len3(toVec3d(*unitDir)), 1.0, 1e-6);

                    // Cube point must lie strictly on the unit cube face plane.
                    const pp::SkyFaceBasis b = pp::skyFaceBasis(face);
                    PP_REQUIRE_NEAR(dot3(toVec3d(*cubePt), toVec3d(b.outward)), 1.0, 1e-6);

                    const pp::SkyDirectionSample mapped = pp::mapDirectionToSkyFace(
                        *unitDir, pp::SkyBottomPolicy::RejectOpenBottom, bounds);
                    PP_REQUIRE(mapped.valid);
                    PP_REQUIRE(!mapped.hitOpenBottom);
                    PP_REQUIRE(mapped.u >= bounds.minUv && mapped.u <= bounds.maxUv);
                    PP_REQUIRE(mapped.v >= bounds.minUv && mapped.v <= bounds.maxUv);

                    // Strictly interior points must recover exact same face and UV.
                    if (tu > 0.0 && tu < 1.0 && tv > 0.0 && tv < 1.0) {
                        PP_REQUIRE(mapped.face == face);
                        PP_REQUIRE_NEAR(mapped.u, u, 1e-5);
                        PP_REQUIRE_NEAR(mapped.v, v, 1e-5);
                    }

                    // Even on shared seam edges/corners, reconstructing the direction must match.
                    const auto roundTripDir = pp::skyFaceUvToDirection(
                        mapped.face, mapped.u, mapped.v, bounds);
                    PP_REQUIRE(roundTripDir.has_value());
                    PP_REQUIRE_VEC3_NEAR(*roundTripDir, toVec3d(*unitDir), 1e-5);
                }
            }
        }
    }
}

void testAllEightSeamsAndTopStitching() {
    constexpr float kEps = 1e-4f;
    const std::array<float, 7u> samples{{-0.9f, -0.6f, -0.25f, 0.0f, 0.25f, 0.6f, 0.9f}};

    // 1. Four vertical side-to-side seams:
    //    Front(u=1) <-> Right(u=0) at (+1, y, +1)
    //    Right(u=1) <-> Back(u=0)  at (+1, y, -1)
    //    Back(u=1)  <-> Left(u=0)  at (-1, y, -1)
    //    Left(u=1)  <-> Front(u=0) at (-1, y, +1)
    for (float y : samples) {
        const double expectedV = 0.5 * (1.0 - static_cast<double>(y));

        // Front <-> Right
        {
            const auto onFront = pp::mapDirectionToSkyFace({1.f - kEps, y, 1.f});
            const auto onRight = pp::mapDirectionToSkyFace({1.f, y, 1.f - kEps});
            PP_REQUIRE(onFront.valid && onFront.face == pp::SkyFace::Front);
            PP_REQUIRE(onRight.valid && onRight.face == pp::SkyFace::Right);
            PP_REQUIRE_NEAR(onFront.u, 1.0, 2e-4);
            PP_REQUIRE_NEAR(onRight.u, 0.0, 2e-4);
            PP_REQUIRE_NEAR(onFront.v, expectedV, 2e-4);
            PP_REQUIRE_NEAR(onRight.v, expectedV, 2e-4);
            const auto d0 = pp::skyFaceUvToDirection(onFront.face, onFront.u, onFront.v);
            const auto d1 = pp::skyFaceUvToDirection(onRight.face, onRight.u, onRight.v);
            PP_REQUIRE(d0.has_value() && d1.has_value());
            PP_REQUIRE(len3(sub3(toVec3d(*d0), toVec3d(*d1))) < 5e-4);
        }
        // Right <-> Back
        {
            const auto onRight = pp::mapDirectionToSkyFace({1.f, y, -1.f + kEps});
            const auto onBack = pp::mapDirectionToSkyFace({1.f - kEps, y, -1.f});
            PP_REQUIRE(onRight.valid && onRight.face == pp::SkyFace::Right);
            PP_REQUIRE(onBack.valid && onBack.face == pp::SkyFace::Back);
            PP_REQUIRE_NEAR(onRight.u, 1.0, 2e-4);
            PP_REQUIRE_NEAR(onBack.u, 0.0, 2e-4);
            PP_REQUIRE_NEAR(onRight.v, expectedV, 2e-4);
            PP_REQUIRE_NEAR(onBack.v, expectedV, 2e-4);
            const auto d0 = pp::skyFaceUvToDirection(onRight.face, onRight.u, onRight.v);
            const auto d1 = pp::skyFaceUvToDirection(onBack.face, onBack.u, onBack.v);
            PP_REQUIRE(d0.has_value() && d1.has_value());
            PP_REQUIRE(len3(sub3(toVec3d(*d0), toVec3d(*d1))) < 5e-4);
        }
        // Back <-> Left
        {
            const auto onBack = pp::mapDirectionToSkyFace({-1.f + kEps, y, -1.f});
            const auto onLeft = pp::mapDirectionToSkyFace({-1.f, y, -1.f + kEps});
            PP_REQUIRE(onBack.valid && onBack.face == pp::SkyFace::Back);
            PP_REQUIRE(onLeft.valid && onLeft.face == pp::SkyFace::Left);
            PP_REQUIRE_NEAR(onBack.u, 1.0, 2e-4);
            PP_REQUIRE_NEAR(onLeft.u, 0.0, 2e-4);
            PP_REQUIRE_NEAR(onBack.v, expectedV, 2e-4);
            PP_REQUIRE_NEAR(onLeft.v, expectedV, 2e-4);
            const auto d0 = pp::skyFaceUvToDirection(onBack.face, onBack.u, onBack.v);
            const auto d1 = pp::skyFaceUvToDirection(onLeft.face, onLeft.u, onLeft.v);
            PP_REQUIRE(d0.has_value() && d1.has_value());
            PP_REQUIRE(len3(sub3(toVec3d(*d0), toVec3d(*d1))) < 5e-4);
        }
        // Left <-> Front
        {
            const auto onLeft = pp::mapDirectionToSkyFace({-1.f, y, 1.f - kEps});
            const auto onFront = pp::mapDirectionToSkyFace({-1.f + kEps, y, 1.f});
            PP_REQUIRE(onLeft.valid && onLeft.face == pp::SkyFace::Left);
            PP_REQUIRE(onFront.valid && onFront.face == pp::SkyFace::Front);
            PP_REQUIRE_NEAR(onLeft.u, 1.0, 2e-4);
            PP_REQUIRE_NEAR(onFront.u, 0.0, 2e-4);
            PP_REQUIRE_NEAR(onLeft.v, expectedV, 2e-4);
            PP_REQUIRE_NEAR(onFront.v, expectedV, 2e-4);
            const auto d0 = pp::skyFaceUvToDirection(onLeft.face, onLeft.u, onLeft.v);
            const auto d1 = pp::skyFaceUvToDirection(onFront.face, onFront.u, onFront.v);
            PP_REQUIRE(d0.has_value() && d1.has_value());
            PP_REQUIRE(len3(sub3(toVec3d(*d0), toVec3d(*d1))) < 5e-4);
        }
    }

    // 2. Four upper seams (verifies exact Top orientation with zero 90/180-deg twist):
    //    Top(u=(1+x)/2, v=1) <-> Front(u=(1+x)/2, v=0) along (x, +1, +1)
    //    Top(u=1, v=(1+z)/2) <-> Right(u=(1-z)/2, v=0) along (+1, +1, z)
    //    Top(u=(1+x)/2, v=0) <-> Back(u=(1-x)/2, v=0)  along (x, +1, -1)
    //    Top(u=0, v=(1+z)/2) <-> Left(u=(1+z)/2, v=0)  along (-1, +1, z)
    for (float t : samples) {
        // Top <-> Front
        {
            const auto onTop = pp::mapDirectionToSkyFace({t, 1.f, 1.f - kEps});
            const auto onFront = pp::mapDirectionToSkyFace({t, 1.f - kEps, 1.f});
            PP_REQUIRE(onTop.valid && onTop.face == pp::SkyFace::Top);
            PP_REQUIRE(onFront.valid && onFront.face == pp::SkyFace::Front);
            PP_REQUIRE_NEAR(onTop.v, 1.0, 2e-4);
            PP_REQUIRE_NEAR(onFront.v, 0.0, 2e-4);
            PP_REQUIRE_NEAR(onTop.u, onFront.u, 2e-4);
            PP_REQUIRE_NEAR(onTop.u, 0.5 * (1.0 + static_cast<double>(t)), 2e-4);
            const auto d0 = pp::skyFaceUvToDirection(onTop.face, onTop.u, onTop.v);
            const auto d1 = pp::skyFaceUvToDirection(onFront.face, onFront.u, onFront.v);
            PP_REQUIRE(d0.has_value() && d1.has_value());
            PP_REQUIRE(len3(sub3(toVec3d(*d0), toVec3d(*d1))) < 5e-4);
        }
        // Top <-> Right
        {
            const auto onTop = pp::mapDirectionToSkyFace({1.f - kEps, 1.f, t});
            const auto onRight = pp::mapDirectionToSkyFace({1.f, 1.f - kEps, t});
            PP_REQUIRE(onTop.valid && onTop.face == pp::SkyFace::Top);
            PP_REQUIRE(onRight.valid && onRight.face == pp::SkyFace::Right);
            PP_REQUIRE_NEAR(onTop.u, 1.0, 2e-4);
            PP_REQUIRE_NEAR(onRight.v, 0.0, 2e-4);
            PP_REQUIRE_NEAR(onTop.v, 1.0 - static_cast<double>(onRight.u), 2e-4);
            const auto d0 = pp::skyFaceUvToDirection(onTop.face, onTop.u, onTop.v);
            const auto d1 = pp::skyFaceUvToDirection(onRight.face, onRight.u, onRight.v);
            PP_REQUIRE(d0.has_value() && d1.has_value());
            PP_REQUIRE(len3(sub3(toVec3d(*d0), toVec3d(*d1))) < 5e-4);
        }
        // Top <-> Back
        {
            const auto onTop = pp::mapDirectionToSkyFace({t, 1.f, -1.f + kEps});
            const auto onBack = pp::mapDirectionToSkyFace({t, 1.f - kEps, -1.f});
            PP_REQUIRE(onTop.valid && onTop.face == pp::SkyFace::Top);
            PP_REQUIRE(onBack.valid && onBack.face == pp::SkyFace::Back);
            PP_REQUIRE_NEAR(onTop.v, 0.0, 2e-4);
            PP_REQUIRE_NEAR(onBack.v, 0.0, 2e-4);
            PP_REQUIRE_NEAR(onTop.u, 1.0 - static_cast<double>(onBack.u), 2e-4);
            const auto d0 = pp::skyFaceUvToDirection(onTop.face, onTop.u, onTop.v);
            const auto d1 = pp::skyFaceUvToDirection(onBack.face, onBack.u, onBack.v);
            PP_REQUIRE(d0.has_value() && d1.has_value());
            PP_REQUIRE(len3(sub3(toVec3d(*d0), toVec3d(*d1))) < 5e-4);
        }
        // Top <-> Left
        {
            const auto onTop = pp::mapDirectionToSkyFace({-1.f + kEps, 1.f, t});
            const auto onLeft = pp::mapDirectionToSkyFace({-1.f, 1.f - kEps, t});
            PP_REQUIRE(onTop.valid && onTop.face == pp::SkyFace::Top);
            PP_REQUIRE(onLeft.valid && onLeft.face == pp::SkyFace::Left);
            PP_REQUIRE_NEAR(onTop.u, 0.0, 2e-4);
            PP_REQUIRE_NEAR(onLeft.v, 0.0, 2e-4);
            PP_REQUIRE_NEAR(onTop.v, onLeft.u, 2e-4);
            const auto d0 = pp::skyFaceUvToDirection(onTop.face, onTop.u, onTop.v);
            const auto d1 = pp::skyFaceUvToDirection(onLeft.face, onLeft.u, onLeft.v);
            PP_REQUIRE(d0.has_value() && d1.has_value());
            PP_REQUIRE(len3(sub3(toVec3d(*d0), toVec3d(*d1))) < 5e-4);
        }
    }
}

void testOpenBottomPolicies() {
    // 1. Exact lower edge of side faces (y = -1, max(|x|, |z|) = 1) stays ON the side face at v = maxUv.
    const std::array<std::pair<pp::SkyVec3, pp::SkyFace>, 4u> lowerEdges{{
        {{0.3f, -1.f, 1.f}, pp::SkyFace::Front},
        {{1.f, -1.f, -0.4f}, pp::SkyFace::Right},
        {{-0.2f, -1.f, -1.f}, pp::SkyFace::Back},
        {{-1.f, -1.f, 0.6f}, pp::SkyFace::Left},
    }};
    for (const auto& entry : lowerEdges) {
        const auto s = pp::mapDirectionToSkyFace(
            entry.first, pp::SkyBottomPolicy::RejectOpenBottom, pp::kStockSkyUvInset);
        PP_REQUIRE(s.valid);
        PP_REQUIRE(!s.hitOpenBottom);
        PP_REQUIRE(!s.clampedToBottomEdge);
        PP_REQUIRE(s.face == entry.second);
        PP_REQUIRE_NEAR(s.v, pp::kStockSkyUvInset.maxUv, 1e-6);
    }

    // 2. Strictly inside open bottom (-y > max(|x|, |z|)).
    struct BottomProbe {
        pp::SkyVec3 dir;
        pp::SkyFace expectedClampedFace;
        double expectedUnitU;
    };
    const std::array<BottomProbe, 6u> probes{{
        {{0.f, -1.f, 0.f}, pp::SkyFace::Front, 0.5},
        {{0.25f, -2.f, 0.5f}, pp::SkyFace::Front, 0.5 * (1.0 + 0.25 / 0.5)},
        {{0.5f, -2.f, -0.25f}, pp::SkyFace::Right, 0.5 * (1.0 - (-0.25) / 0.5)},
        {{-0.25f, -2.f, -0.5f}, pp::SkyFace::Back, 0.5 * (1.0 - (-0.25) / 0.5)},
        {{-0.5f, -2.f, 0.25f}, pp::SkyFace::Left, 0.5 * (1.0 + 0.25 / 0.5)},
        {{1e-30f, -1.f, 0.f}, pp::SkyFace::Right, 0.5},
    }};
    for (const BottomProbe& p : probes) {
        const auto rejected = pp::mapDirectionToSkyFace(
            p.dir, pp::SkyBottomPolicy::RejectOpenBottom, pp::kSkyUvUnit);
        PP_REQUIRE(!rejected.valid);
        PP_REQUIRE(rejected.hitOpenBottom);
        PP_REQUIRE(!rejected.clampedToBottomEdge);

        const auto clamped = pp::mapDirectionToSkyFace(
            p.dir, pp::SkyBottomPolicy::ClampToSideBottomEdge, pp::kStockSkyUvInset);
        PP_REQUIRE(clamped.valid);
        PP_REQUIRE(clamped.hitOpenBottom);
        PP_REQUIRE(clamped.clampedToBottomEdge);
        PP_REQUIRE(clamped.face == p.expectedClampedFace);
        PP_REQUIRE_NEAR(clamped.u, p.expectedUnitU * pp::kStockSkyUvInset.maxUv, 1e-5);
        PP_REQUIRE_NEAR(clamped.v, pp::kStockSkyUvInset.maxUv, 1e-6);
    }

    // 3. Continuity across y = -1 edge under ClampToSideBottomEdge.
    for (float t : {-0.7f, 0.0f, 0.4f}) {
        const auto above = pp::mapDirectionToSkyFace(
            {t, -0.9999f, 1.f}, pp::SkyBottomPolicy::ClampToSideBottomEdge, pp::kSkyUvUnit);
        const auto below = pp::mapDirectionToSkyFace(
            {t, -1.0001f, 1.f}, pp::SkyBottomPolicy::ClampToSideBottomEdge, pp::kSkyUvUnit);
        PP_REQUIRE(above.valid && !above.hitOpenBottom && !above.clampedToBottomEdge);
        PP_REQUIRE(below.valid && below.hitOpenBottom && below.clampedToBottomEdge);
        PP_REQUIRE(above.face == pp::SkyFace::Front && below.face == pp::SkyFace::Front);
        PP_REQUIRE_NEAR(above.u, below.u, 1e-5);
        PP_REQUIRE_NEAR(above.v, 1.0, 2e-4);
        PP_REQUIRE_NEAR(below.v, 1.0, 1e-6);
    }
}

void testCameraViewRaysAndHorizonAlignment() {
    constexpr float kAspect = 16.f / 9.f;
    constexpr float kFov90 = static_cast<float>(kHalfPi);
    const pp::SkyVec3 worldUp{0.f, 1.f, 0.f};

    // 1. Cardinal yaw headings match D3D LH camera (+Z Front, +X Right, -Z Back, -X Left).
    struct HeadingCase {
        pp::SkyVec3 look;
        pp::SkyFace centerFace;
        pp::SkyFace rightSideFace;
        pp::SkyFace leftSideFace;
    };
    const std::array<HeadingCase, 4u> headings{{
        {{0.f, 0.f, 1.f}, pp::SkyFace::Front, pp::SkyFace::Right, pp::SkyFace::Left},
        {{1.f, 0.f, 0.f}, pp::SkyFace::Right, pp::SkyFace::Back, pp::SkyFace::Front},
        {{0.f, 0.f, -1.f}, pp::SkyFace::Back, pp::SkyFace::Left, pp::SkyFace::Right},
        {{-1.f, 0.f, 0.f}, pp::SkyFace::Left, pp::SkyFace::Front, pp::SkyFace::Back},
    }};

    for (const HeadingCase& h : headings) {
        const auto basis = pp::makeSkyCameraBasis(h.look, worldUp);
        PP_REQUIRE(basis.has_value());
        PP_REQUIRE(pp::isValidSkyCameraBasis(*basis));

        // Center ray (0.5, 0.5).
        const auto centerRay = pp::computeSkyViewRay(*basis, kFov90, kAspect, 0.5f, 0.5f);
        PP_REQUIRE(centerRay.has_value());
        const auto centerSample = pp::mapDirectionToSkyFace(*centerRay);
        PP_REQUIRE(centerSample.valid && centerSample.face == h.centerFace);
        PP_REQUIRE_NEAR(centerSample.u, 0.5, 1e-6);
        PP_REQUIRE_NEAR(centerSample.v, 0.5, 1e-6);

        // Looking left (viewportU = 0.25) decreases u; looking right (viewportU = 0.75) increases u.
        const auto leftRay = pp::computeSkyViewRay(*basis, kFov90, 1.f, 0.25f, 0.5f);
        const auto rightRay = pp::computeSkyViewRay(*basis, kFov90, 1.f, 0.75f, 0.5f);
        PP_REQUIRE(leftRay.has_value() && rightRay.has_value());
        const auto sLeft = pp::mapDirectionToSkyFace(*leftRay);
        const auto sRight = pp::mapDirectionToSkyFace(*rightRay);
        PP_REQUIRE(sLeft.valid && sLeft.face == h.centerFace && sLeft.u < 0.5f);
        PP_REQUIRE(sRight.valid && sRight.face == h.centerFace && sRight.u > 0.5f);

        // Wide horizontal edges at 16:9 with 90-deg vertical FOV (horiz half-tan = 16/9 > 1)
        // cross cleanly onto the adjacent right/left faces!
        const auto farRightRay = pp::computeSkyViewRay(*basis, kFov90, kAspect, 1.f, 0.5f);
        const auto farLeftRay = pp::computeSkyViewRay(*basis, kFov90, kAspect, 0.f, 0.5f);
        PP_REQUIRE(farRightRay.has_value() && farLeftRay.has_value());
        const auto sFarRight = pp::mapDirectionToSkyFace(*farRightRay);
        const auto sFarLeft = pp::mapDirectionToSkyFace(*farLeftRay);
        PP_REQUIRE(sFarRight.valid && sFarRight.face == h.rightSideFace);
        PP_REQUIRE(sFarLeft.valid && sFarLeft.face == h.leftSideFace);

        // Top of viewport (viewportV = 0.25) decreases v (higher on face); bottom increases v.
        const auto upRay = pp::computeSkyViewRay(*basis, kFov90, 1.f, 0.5f, 0.25f);
        const auto downRay = pp::computeSkyViewRay(*basis, kFov90, 1.f, 0.5f, 0.75f);
        PP_REQUIRE(upRay.has_value() && downRay.has_value());
        const auto sUp = pp::mapDirectionToSkyFace(*upRay);
        const auto sDown = pp::mapDirectionToSkyFace(*downRay);
        PP_REQUIRE(sUp.valid && sUp.face == h.centerFace && sUp.v < 0.5f);
        PP_REQUIRE(sDown.valid && sDown.face == h.centerFace && sDown.v > 0.5f);
    }

    // 2. Looking steeply upward (+89 deg pitch, matching free_fly.hpp max pitch) hits Top face.
    {
        const double pitch = 89.0 * (kPi / 180.0);
        const auto basis = pp::makeSkyCameraBasis(
            {0.f, static_cast<float>(std::sin(pitch)), static_cast<float>(std::cos(pitch))},
            worldUp);
        PP_REQUIRE(basis.has_value());
        const auto ray = pp::computeSkyViewRay(*basis, static_cast<float>(55.0 * kPi / 180.0), kAspect, 0.5f, 0.5f);
        PP_REQUIRE(ray.has_value());
        const auto sample = pp::mapDirectionToSkyFace(*ray);
        PP_REQUIRE(sample.valid && sample.face == pp::SkyFace::Top);
        PP_REQUIRE_NEAR(sample.u, 0.5, 1e-5);
        PP_REQUIRE(sample.v > 0.5f && sample.v < 0.52f);
    }

    // 3. Exact horizon match with D3D11Renderer::drawBoundarySky across pitches, yaws, and FOVs.
    const std::array<double, 6u> pitchDegs{{-60.0, -10.0, 0.0, 10.0, 45.0, 80.0}};
    const std::array<double, 3u> fovDegs{{42.0, 55.0, 90.0}};
    const std::array<double, 4u> yawDegs{{0.0, 37.0, 103.9937, -142.5}};

    for (double fovDeg : fovDegs) {
        const float fovRad = static_cast<float>(fovDeg * (kPi / 180.0));
        for (double pitchDeg : pitchDegs) {
            const float pitchRad = static_cast<float>(pitchDeg * (kPi / 180.0));
            const auto horizonY = pp::skyHorizonViewportY(pitchRad, fovRad);
            PP_REQUIRE(horizonY.has_value());

            const double expectedHorizonY =
                0.5 + 0.5 * std::tan(static_cast<double>(pitchRad)) /
                          std::tan(0.5 * static_cast<double>(fovRad));
            PP_REQUIRE_NEAR(*horizonY, expectedHorizonY, 1e-5);

            for (double yawDeg : yawDegs) {
                const double yaw = yawDeg * (kPi / 180.0);
                const double cp = std::cos(static_cast<double>(pitchRad));
                const double sp = std::sin(static_cast<double>(pitchRad));
                const pp::SkyVec3 look{
                    static_cast<float>(cp * std::sin(yaw)),
                    static_cast<float>(sp),
                    static_cast<float>(cp * std::cos(yaw)),
                };
                const auto basis = pp::makeSkyCameraBasis(look, worldUp);
                PP_REQUIRE(basis.has_value());

                const auto horizonRay = pp::computeSkyViewRay(*basis, fovRad, kAspect, 0.5f, *horizonY);
                PP_REQUIRE(horizonRay.has_value());
                PP_REQUIRE_NEAR(horizonRay->y, 0.0, 1e-5);

                const auto horizonSample = pp::mapDirectionToSkyFace(*horizonRay);
                PP_REQUIRE(horizonSample.valid);
                PP_REQUIRE(horizonSample.face != pp::SkyFace::Top);
                PP_REQUIRE_NEAR(horizonSample.v, 0.5, 1e-5);
            }
        }
    }
}

void testFiveFaceQuadMeshAndRayEquivalence() {
    // Stock UI HIGH far/2 = 1267 * 0.5 = 633.5, with non-zero camera center and stock UV inset.
    const float halfExtent = 633.5f;
    const pp::SkyVec3 center{125.25f, 42.5f, -310.75f};

    const auto loadOrderBox = pp::buildFiveFaceSkybox(
        halfExtent, center, pp::kStockSkyUvInset, false);
    const auto drawOrderBox = pp::buildFiveFaceSkybox(
        halfExtent, center, pp::kStockSkyUvInset, true);
    PP_REQUIRE(loadOrderBox.has_value());
    PP_REQUIRE(drawOrderBox.has_value());

    for (std::size_t i = 0u; i < pp::kSkyFaceCount; ++i) {
        PP_REQUIRE((*loadOrderBox)[i].face == pp::kStockSkyLoadOrder[i]);
        PP_REQUIRE((*drawOrderBox)[i].face == pp::kStockSkyDrawOrder[i]);
    }

    // Verify inward-facing CW winding, exact plane distance, exact triangle area,
    // and ray-vs-mesh barycentric UV equivalence on every triangle of every face.
    struct BaryWeights {
        double w0;
        double w1;
        double w2;
    };
    const std::array<BaryWeights, 6u> barySamples{{
        {0.6, 0.25, 0.15},
        {0.2, 0.55, 0.25},
        {0.15, 0.25, 0.6},
        {0.34, 0.33, 0.33},
        {0.8, 0.1, 0.1},
        {0.1, 0.8, 0.1},
    }};

    for (const pp::SkyFaceQuad& quad : *loadOrderBox) {
        const pp::SkyFaceBasis b = pp::skyFaceBasis(quad.face);
        const Vec3d out = toVec3d(b.outward);
        PP_REQUIRE(quad.indices == (std::array<std::uint32_t, 6u>{{0u, 1u, 2u, 0u, 2u, 3u}}));

        for (const pp::SkyQuadVertex& v : quad.vertices) {
            const Vec3d rel = sub3(toVec3d(v.position), toVec3d(center));
            PP_REQUIRE_NEAR(dot3(rel, out), static_cast<double>(halfExtent), 1e-3);
            PP_REQUIRE(v.u == pp::kStockSkyUvInset.minUv || v.u == pp::kStockSkyUvInset.maxUv);
            PP_REQUIRE(v.v == pp::kStockSkyUvInset.minUv || v.v == pp::kStockSkyUvInset.maxUv);
        }

        // Check both triangles (0,1,2) and (0,2,3).
        for (std::size_t tri = 0u; tri < 2u; ++tri) {
            const pp::SkyQuadVertex& v0 = quad.vertices[quad.indices[tri * 3u + 0u]];
            const pp::SkyQuadVertex& v1 = quad.vertices[quad.indices[tri * 3u + 1u]];
            const pp::SkyQuadVertex& v2 = quad.vertices[quad.indices[tri * 3u + 2u]];

            const Vec3d p0 = toVec3d(v0.position);
            const Vec3d p1 = toVec3d(v1.position);
            const Vec3d p2 = toVec3d(v2.position);
            const Vec3d n = cross3(sub3(p1, p0), sub3(p2, p0));

            // In D3D LH (frontCounterClockwise = false), CW inward-facing cross points along -outward.
            const double expectedArea = 2.0 * static_cast<double>(halfExtent) * static_cast<double>(halfExtent);
            PP_REQUIRE_NEAR(0.5 * len3(n), expectedArea, 1e-1);
            const Vec3d unitN = norm3(n);
            PP_REQUIRE_NEAR(dot3(unitN, out), -1.0, 1e-6);

            // Barycentric UV interpolation must exactly match mapDirectionToSkyFace(P - center).
            for (const BaryWeights& w : barySamples) {
                const double px = w.w0 * p0.x + w.w1 * p1.x + w.w2 * p2.x;
                const double py = w.w0 * p0.y + w.w1 * p1.y + w.w2 * p2.y;
                const double pz = w.w0 * p0.z + w.w1 * p1.z + w.w2 * p2.z;
                const double interpU = w.w0 * v0.u + w.w1 * v1.u + w.w2 * v2.u;
                const double interpV = w.w0 * v0.v + w.w1 * v1.v + w.w2 * v2.v;

                const pp::SkyVec3 ray{
                    static_cast<float>(px - static_cast<double>(center.x)),
                    static_cast<float>(py - static_cast<double>(center.y)),
                    static_cast<float>(pz - static_cast<double>(center.z)),
                };
                const pp::SkyDirectionSample sample = pp::mapDirectionToSkyFace(
                    ray, pp::SkyBottomPolicy::RejectOpenBottom, pp::kStockSkyUvInset);
                PP_REQUIRE(sample.valid);
                PP_REQUIRE(!sample.hitOpenBottom);
                PP_REQUIRE(sample.face == quad.face);
                PP_REQUIRE_NEAR(sample.u, interpU, 1e-4);
                PP_REQUIRE_NEAR(sample.v, interpV, 1e-4);
            }
        }
    }

    // Verify exact shared corner positions across all 8 cube seams (zero cracks!).
    const auto& qFront = (*loadOrderBox)[pp::skyFaceIndex(pp::SkyFace::Front)];
    const auto& qLeft = (*loadOrderBox)[pp::skyFaceIndex(pp::SkyFace::Left)];
    const auto& qBack = (*loadOrderBox)[pp::skyFaceIndex(pp::SkyFace::Back)];
    const auto& qRight = (*loadOrderBox)[pp::skyFaceIndex(pp::SkyFace::Right)];
    const auto& qTop = (*loadOrderBox)[pp::skyFaceIndex(pp::SkyFace::Top)];

    // Vertical seams (TR of face A == TL of face B; BR of face A == BL of face B).
    PP_REQUIRE_VEC3_NEAR(qFront.vertices[1].position, toVec3d(qRight.vertices[0].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qFront.vertices[2].position, toVec3d(qRight.vertices[3].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qRight.vertices[1].position, toVec3d(qBack.vertices[0].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qRight.vertices[2].position, toVec3d(qBack.vertices[3].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qBack.vertices[1].position, toVec3d(qLeft.vertices[0].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qBack.vertices[2].position, toVec3d(qLeft.vertices[3].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qLeft.vertices[1].position, toVec3d(qFront.vertices[0].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qLeft.vertices[2].position, toVec3d(qFront.vertices[3].position), 1e-4);

    // Top seams (Top: 0=BackLeft, 1=BackRight, 2=FrontRight, 3=FrontLeft).
    PP_REQUIRE_VEC3_NEAR(qTop.vertices[3].position, toVec3d(qFront.vertices[0].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qTop.vertices[2].position, toVec3d(qFront.vertices[1].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qTop.vertices[1].position, toVec3d(qRight.vertices[1].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qTop.vertices[0].position, toVec3d(qBack.vertices[1].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qTop.vertices[0].position, toVec3d(qLeft.vertices[0].position), 1e-4);
    PP_REQUIRE_VEC3_NEAR(qTop.vertices[3].position, toVec3d(qLeft.vertices[1].position), 1e-4);
}

void testInvalidAndNonFiniteRejections() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float posInf = std::numeric_limits<float>::infinity();
    const float negInf = -posInf;
    const float maxF = (std::numeric_limits<float>::max)();

    // Direction mapping rejections.
    PP_REQUIRE(!pp::mapDirectionToSkyFace({0.f, 0.f, 0.f}).valid);
    PP_REQUIRE(!pp::mapDirectionToSkyFace({0.f, 0.f, 0.f}, pp::SkyBottomPolicy::ClampToSideBottomEdge).valid);
    PP_REQUIRE(!pp::mapDirectionToSkyFace({qnan, 0.f, 1.f}).valid);
    PP_REQUIRE(!pp::mapDirectionToSkyFace({0.f, posInf, 1.f}).valid);
    PP_REQUIRE(!pp::mapDirectionToSkyFace({0.f, 0.f, negInf}).valid);
    PP_REQUIRE(!pp::mapDirectionToSkyFace({0.f, 0.f, 1.f}, static_cast<pp::SkyBottomPolicy>(9u)).valid);
    PP_REQUIRE(!pp::mapDirectionToSkyFace({0.f, 0.f, 1.f}, pp::SkyBottomPolicy::RejectOpenBottom, {0.5f, 0.5f}).valid);
    PP_REQUIRE(!pp::mapDirectionToSkyFace({0.f, 0.f, 1.f}, pp::SkyBottomPolicy::RejectOpenBottom, {-0.1f, 1.f}).valid);
    PP_REQUIRE(!pp::mapDirectionToSkyFace({0.f, 0.f, 1.f}, pp::SkyBottomPolicy::RejectOpenBottom, {0.f, 1.1f}).valid);
    PP_REQUIRE(!pp::mapDirectionToSkyFace({0.f, 0.f, 1.f}, pp::SkyBottomPolicy::RejectOpenBottom, {qnan, 1.f}).valid);

    // UV bounds validation and half-texel rejections.
    PP_REQUIRE(!pp::isValidSkyUvBounds({0.6f, 0.4f}));
    PP_REQUIRE(!pp::isValidSkyUvBounds({0.5f, 0.5f}));
    PP_REQUIRE(!pp::isValidSkyUvBounds({-0.01f, 1.f}));
    PP_REQUIRE(!pp::isValidSkyUvBounds({0.f, 1.01f}));
    PP_REQUIRE(!pp::isValidSkyUvBounds({qnan, 1.f}));
    PP_REQUIRE(!pp::isValidSkyUvBounds({0.f, posInf}));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::makeHalfTexelSkyUvBounds(0u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::makeHalfTexelSkyUvBounds(1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::makeHalfTexelSkyUvBounds(0xFFFFFFFFu));

    // Inverse UV -> cube/direction rejections.
    PP_REQUIRE(!pp::skyFaceUvToCubePoint(static_cast<pp::SkyFace>(5u), 0.5f, 0.5f).has_value());
    PP_REQUIRE(!pp::skyFaceUvToDirection(static_cast<pp::SkyFace>(5u), 0.5f, 0.5f).has_value());
    PP_REQUIRE(!pp::skyFaceUvToDirection(pp::SkyFace::Front, -0.01f, 0.5f).has_value());
    PP_REQUIRE(!pp::skyFaceUvToDirection(pp::SkyFace::Front, 0.5f, 1.01f).has_value());
    PP_REQUIRE(!pp::skyFaceUvToDirection(pp::SkyFace::Front, 1.f, 0.5f, pp::kStockSkyUvInset).has_value());
    PP_REQUIRE(!pp::skyFaceUvToDirection(pp::SkyFace::Front, qnan, 0.5f).has_value());
    PP_REQUIRE(!pp::skyFaceUvToDirection(pp::SkyFace::Front, 0.5f, posInf).has_value());

    // Camera basis, horizon, and view ray rejections.
    PP_REQUIRE(!pp::makeSkyCameraBasis({0.f, 0.f, 0.f}, {0.f, 1.f, 0.f}).has_value());
    PP_REQUIRE(!pp::makeSkyCameraBasis({0.f, 1.f, 0.f}, {0.f, 1.f, 0.f}).has_value());
    PP_REQUIRE(!pp::makeSkyCameraBasis({0.f, -1.f, 0.f}, {0.f, 1.f, 0.f}).has_value());
    PP_REQUIRE(!pp::makeSkyCameraBasis({qnan, 0.f, 1.f}, {0.f, 1.f, 0.f}).has_value());

    // Right-handed (inverted) basis must be rejected by isValidSkyCameraBasis and computeSkyViewRay.
    const pp::SkyCameraBasis rightHanded{{-1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}};
    PP_REQUIRE(!pp::isValidSkyCameraBasis(rightHanded));
    PP_REQUIRE(!pp::computeSkyViewRay(rightHanded, 1.f, 1.f, 0.5f, 0.5f).has_value());

    const auto goodBasis = pp::makeSkyCameraBasis({0.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
    PP_REQUIRE(goodBasis.has_value());
    PP_REQUIRE(!pp::computeSkyViewRay(*goodBasis, 0.f, 1.f, 0.5f, 0.5f).has_value());
    PP_REQUIRE(!pp::computeSkyViewRay(*goodBasis, static_cast<float>(kPi), 1.f, 0.5f, 0.5f).has_value());
    PP_REQUIRE(!pp::computeSkyViewRay(*goodBasis, 1.f, 0.f, 0.5f, 0.5f).has_value());
    PP_REQUIRE(!pp::computeSkyViewRay(*goodBasis, 1.f, -1.f, 0.5f, 0.5f).has_value());
    PP_REQUIRE(!pp::computeSkyViewRay(*goodBasis, 1.f, 1.f, qnan, 0.5f).has_value());
    PP_REQUIRE(!pp::computeSkyViewRay(*goodBasis, 1.f, 1.f, 0.5f, posInf).has_value());

    PP_REQUIRE(!pp::skyHorizonViewportY(static_cast<float>(kHalfPi), 1.f).has_value());
    PP_REQUIRE(!pp::skyHorizonViewportY(static_cast<float>(-kHalfPi), 1.f).has_value());
    PP_REQUIRE(!pp::skyHorizonViewportY(0.f, 0.f).has_value());
    PP_REQUIRE(!pp::skyHorizonViewportY(0.f, static_cast<float>(kPi)).has_value());
    PP_REQUIRE(!pp::skyHorizonViewportY(qnan, 1.f).has_value());

    // Quad builder rejections.
    PP_REQUIRE(!pp::buildSkyFaceQuad(static_cast<pp::SkyFace>(5u)).has_value());
    PP_REQUIRE(!pp::buildSkyFaceQuad(pp::SkyFace::Front, 0.f).has_value());
    PP_REQUIRE(!pp::buildSkyFaceQuad(pp::SkyFace::Front, -1.f).has_value());
    PP_REQUIRE(!pp::buildSkyFaceQuad(pp::SkyFace::Front, qnan).has_value());
    PP_REQUIRE(!pp::buildSkyFaceQuad(pp::SkyFace::Front, posInf).has_value());
    PP_REQUIRE(!pp::buildSkyFaceQuad(pp::SkyFace::Front, 1.f, {qnan, 0.f, 0.f}).has_value());
    PP_REQUIRE(!pp::buildSkyFaceQuad(pp::SkyFace::Front, maxF, {maxF, 0.f, 0.f}).has_value());
    PP_REQUIRE(!pp::buildFiveFaceSkybox(0.f).has_value());
}

} // namespace

int main() {
    try {
        testStockSkyNamingAndParsing();
        testFaceBasesAndHandedness();
        testCardinalCentersScaleInvarianceAndD3D11Reference();
        testRoundTripInvertibilityAndUvBounds();
        testAllEightSeamsAndTopStitching();
        testOpenBottomPolicies();
        testCameraViewRaysAndHorizonAlignment();
        testFiveFaceQuadMeshAndRayEquivalence();
        testInvalidAndNonFiniteRejections();
        std::cout << "sky_faces_tests: all 9 synthetic test groups passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "sky_faces_tests FAILED: " << ex.what() << "\n";
        return 1;
    }
}
