#include "core/image_metrics.hpp"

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

constexpr double kPeak = 255.0;
constexpr double kPeakSq = kPeak * kPeak;
constexpr double kC1 = (0.01 * kPeak) * (0.01 * kPeak);
constexpr double kC2 = (0.03 * kPeak) * (0.03 * kPeak);

static_assert(std::is_same_v<decltype(pp::ImageMetrics::psnr), double>,
              "pp::ImageMetrics::psnr must be double");
static_assert(std::is_same_v<decltype(pp::ImageMetrics::ssim), double>,
              "pp::ImageMetrics::ssim must be double");
static_assert(std::is_same_v<decltype(pp::ImageMetrics::diff), std::vector<std::uint8_t>>,
              "pp::ImageMetrics::diff must be std::vector<std::uint8_t>");
static_assert(
    std::is_same_v<
        decltype(pp::compareRgb(std::declval<const std::vector<std::uint8_t>&>(),
                                std::declval<const std::vector<std::uint8_t>&>(),
                                std::declval<std::size_t>(),
                                std::declval<std::size_t>())),
        pp::ImageMetrics>,
    "pp::compareRgb must match the contracted signature");

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void require(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("ImageMetrics test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

#define PP_REQUIRE(cond) require((cond), #cond, __LINE__)

void requireNear(double actual, double expected, double tolerance, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tolerance) {
        throw std::runtime_error("ImageMetrics near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " diff=" + formatDouble(std::abs(actual - expected)) +
                                 " tol=" + formatDouble(tolerance));
    }
}

#define PP_REQUIRE_NEAR(actual, expected, tol) \
    requireNear((actual), (expected), (tol), #actual, __LINE__)

void requirePosInf(double actual, const char* expr, int line) {
    if (!std::isinf(actual) || actual <= 0.0) {
        throw std::runtime_error("ImageMetrics expected +infinity at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual));
    }
}

#define PP_REQUIRE_POS_INF(actual) requirePosInf((actual), #actual, __LINE__)

template <typename Fn>
void requireThrowsInvalidArgument(Fn&& fn, const char* expr, int line) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    } catch (const std::exception& ex) {
        throw std::runtime_error("Expected std::invalid_argument at line " + std::to_string(line) +
                                 " (" + expr + "), caught different std::exception: " + ex.what());
    } catch (...) {
        throw std::runtime_error("Expected std::invalid_argument at line " + std::to_string(line) +
                                 " (" + expr + "), caught non-std exception");
    }
    throw std::runtime_error("Expected std::invalid_argument at line " + std::to_string(line) +
                             " (" + expr + "), but no exception was thrown");
}

#define PP_REQUIRE_THROWS_INVALID_ARG(expr) \
    requireThrowsInvalidArgument([&]() { static_cast<void>(expr); }, #expr, __LINE__)

std::vector<std::uint8_t> makeUniformRgb(std::size_t width,
                                         std::size_t height,
                                         std::uint8_t r,
                                         std::uint8_t g,
                                         std::uint8_t b) {
    std::vector<std::uint8_t> out(width * height * 3u);
    for (std::size_t i = 0; i < width * height; ++i) {
        out[i * 3u + 0u] = r;
        out[i * 3u + 1u] = g;
        out[i * 3u + 2u] = b;
    }
    return out;
}

void setPixel(std::vector<std::uint8_t>& img,
              std::size_t width,
              std::size_t x,
              std::size_t y,
              std::uint8_t r,
              std::uint8_t g,
              std::uint8_t b) {
    const std::size_t idx = (y * width + x) * 3u;
    img[idx + 0u] = r;
    img[idx + 1u] = g;
    img[idx + 2u] = b;
}

std::uint8_t absDiffU8(std::uint8_t lhs, std::uint8_t rhs) {
    return static_cast<std::uint8_t>(lhs >= rhs ? (lhs - rhs) : (rhs - lhs));
}

double analyticalSsim(double muX, double muY, double varX, double varY, double covXY) {
    const double num = (2.0 * muX * muY + kC1) * (2.0 * covXY + kC2);
    const double den = (muX * muX + muY * muY + kC1) * (varX + varY + kC2);
    return num / den;
}

double psnrFromMse(double mse) {
    if (mse == 0.0) {
        return std::numeric_limits<double>::infinity();
    }
    return 10.0 * std::log10(kPeakSq / mse);
}

std::vector<std::uint8_t> permuteChannels(const std::vector<std::uint8_t>& src,
                                          std::size_t c0,
                                          std::size_t c1,
                                          std::size_t c2) {
    std::vector<std::uint8_t> dst(src.size());
    for (std::size_t i = 0; i < src.size(); i += 3u) {
        dst[i + 0u] = src[i + c0];
        dst[i + 1u] = src[i + c1];
        dst[i + 2u] = src[i + c2];
    }
    return dst;
}

void testIdenticalImages() {
    // 1x1 extremal and arbitrary pixels.
    for (const std::vector<std::uint8_t>& pixel :
         std::vector<std::vector<std::uint8_t>>{{0u, 0u, 0u}, {255u, 255u, 255u}, {37u, 149u, 211u}}) {
        const pp::ImageMetrics m = pp::compareRgb(pixel, pixel, 1u, 1u);
        PP_REQUIRE_POS_INF(m.psnr);
        PP_REQUIRE_NEAR(m.ssim, 1.0, 1e-12);
        PP_REQUIRE(m.diff == std::vector<std::uint8_t>({0u, 0u, 0u}));
    }

    // Exact 8x8 single tile with non-zero variance across all channels.
    std::vector<std::uint8_t> tile8(8u * 8u * 3u);
    for (std::size_t y = 0; y < 8u; ++y) {
        for (std::size_t x = 0; x < 8u; ++x) {
            setPixel(tile8,
                     8u,
                     x,
                     y,
                     static_cast<std::uint8_t>(x * 32u + y),
                     static_cast<std::uint8_t>(255u - y * 29u),
                     static_cast<std::uint8_t>((x * 17u + y * 43u) & 0xFFu));
        }
    }
    {
        const pp::ImageMetrics m = pp::compareRgb(tile8, tile8, 8u, 8u);
        PP_REQUIRE_POS_INF(m.psnr);
        PP_REQUIRE_NEAR(m.ssim, 1.0, 1e-10);
        PP_REQUIRE(m.diff == std::vector<std::uint8_t>(8u * 8u * 3u, 0u));
    }

    // Multi-tile 17x13 (full tiles + right, bottom, and corner partial tiles).
    std::vector<std::uint8_t> multi(17u * 13u * 3u);
    for (std::size_t y = 0; y < 13u; ++y) {
        for (std::size_t x = 0; x < 17u; ++x) {
            setPixel(multi,
                     17u,
                     x,
                     y,
                     static_cast<std::uint8_t>((x * 15u + y * 7u) & 0xFFu),
                     static_cast<std::uint8_t>((x * 3u + y * 19u + 11u) & 0xFFu),
                     static_cast<std::uint8_t>((255u - x * 9u - y * 5u) & 0xFFu));
        }
    }
    {
        const pp::ImageMetrics m = pp::compareRgb(multi, multi, 17u, 13u);
        PP_REQUIRE_POS_INF(m.psnr);
        PP_REQUIRE_NEAR(m.ssim, 1.0, 1e-10);
        PP_REQUIRE(m.diff == std::vector<std::uint8_t>(17u * 13u * 3u, 0u));
    }
}

void testAnalyticalUniformAndSingleDelta() {
    // 1. Maximal difference (all 0 vs all 255): PSNR == 0, SSIM == C1 / (255^2 + C1).
    const double expectedBlackWhiteSsim = kC1 / (kPeakSq + kC1);
    for (const std::pair<std::size_t, std::size_t>& dims :
         std::vector<std::pair<std::size_t, std::size_t>>{{1u, 1u}, {8u, 8u}}) {
        const std::size_t w = dims.first;
        const std::size_t h = dims.second;
        const std::vector<std::uint8_t> black = makeUniformRgb(w, h, 0u, 0u, 0u);
        const std::vector<std::uint8_t> white = makeUniformRgb(w, h, 255u, 255u, 255u);
        const pp::ImageMetrics m = pp::compareRgb(black, white, w, h);
        PP_REQUIRE_NEAR(m.psnr, 0.0, 1e-12);
        PP_REQUIRE_NEAR(m.ssim, expectedBlackWhiteSsim, 1e-12);
        PP_REQUIRE(m.diff == std::vector<std::uint8_t>(w * h * 3u, 255u));
    }

    // 2. Uniform shift: 100 -> 110 across an 8x8 tile.
    {
        const std::vector<std::uint8_t> a = makeUniformRgb(8u, 8u, 100u, 100u, 100u);
        const std::vector<std::uint8_t> b = makeUniformRgb(8u, 8u, 110u, 110u, 110u);
        const pp::ImageMetrics m = pp::compareRgb(a, b, 8u, 8u);
        PP_REQUIRE_NEAR(m.psnr, psnrFromMse(100.0), 1e-10);
        PP_REQUIRE_NEAR(m.ssim, analyticalSsim(100.0, 110.0, 0.0, 0.0, 0.0), 1e-12);
        PP_REQUIRE(m.diff == std::vector<std::uint8_t>(8u * 8u * 3u, 10u));
    }

    // 3. Single-pixel, single-channel +1 LSB change on uniform 8x8 (verifies 3*W*H PSNR denominator
    //    and 3-channel SSIM average).
    {
        const std::vector<std::uint8_t> a = makeUniformRgb(8u, 8u, 128u, 128u, 128u);
        std::vector<std::uint8_t> b = a;
        const std::size_t changedIdx = (5u * 8u + 3u) * 3u + 1u;
        b[changedIdx] = 129u;

        const pp::ImageMetrics m = pp::compareRgb(a, b, 8u, 8u);
        const double expectedMse = 1.0 / (8.0 * 8.0 * 3.0);
        const double expectedPsnr = psnrFromMse(expectedMse);
        // R and B channels are identical (SSIM == 1).
        // G channel: 63 samples at 128, 1 sample at 129 => muY = 128 + 1/64, population varY = 63 / 4096.
        const double ssimG = analyticalSsim(128.0, 128.0 + 1.0 / 64.0, 0.0, 63.0 / 4096.0, 0.0);
        const double expectedSsim = (1.0 + ssimG + 1.0) / 3.0;

        PP_REQUIRE_NEAR(m.psnr, expectedPsnr, 1e-10);
        PP_REQUIRE_NEAR(m.ssim, expectedSsim, 1e-10);

        std::vector<std::uint8_t> expectedDiff(8u * 8u * 3u, 0u);
        expectedDiff[changedIdx] = 1u;
        PP_REQUIRE(m.diff == expectedDiff);
    }
}

void testAnticorrelationAndCovariance() {
    // 1. Strongly anticorrelated 8x8 checkerboard (must produce negative SSIM, not clamped to 0).
    {
        std::vector<std::uint8_t> a(8u * 8u * 3u);
        std::vector<std::uint8_t> b(8u * 8u * 3u);
        for (std::size_t y = 0; y < 8u; ++y) {
            for (std::size_t x = 0; x < 8u; ++x) {
                const bool even = ((x + y) % 2u) == 0u;
                const std::uint8_t va = even ? 20u : 220u;
                const std::uint8_t vb = even ? 220u : 20u;
                setPixel(a, 8u, x, y, va, va, va);
                setPixel(b, 8u, x, y, vb, vb, vb);
            }
        }
        const pp::ImageMetrics m = pp::compareRgb(a, b, 8u, 8u);
        // muX = muY = 120, varX = varY = 100^2 = 10000, cov = -10000.
        const double expectedSsim = (-20000.0 + kC2) / (20000.0 + kC2);
        PP_REQUIRE(m.ssim < -0.99);
        PP_REQUIRE_NEAR(m.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m.psnr, psnrFromMse(40000.0), 1e-10);
        PP_REQUIRE(m.diff == std::vector<std::uint8_t>(8u * 8u * 3u, 200u));
    }

    // 2. Full-range [0, 255] anticorrelation on 8x8: PSNR == 0, SSIM ~ -0.9964.
    {
        std::vector<std::uint8_t> a(8u * 8u * 3u);
        std::vector<std::uint8_t> b(8u * 8u * 3u);
        for (std::size_t y = 0; y < 8u; ++y) {
            for (std::size_t x = 0; x < 8u; ++x) {
                const bool firstHalf = y < 4u;
                const std::uint8_t va = firstHalf ? 0u : 255u;
                const std::uint8_t vb = firstHalf ? 255u : 0u;
                setPixel(a, 8u, x, y, va, va, va);
                setPixel(b, 8u, x, y, vb, vb, vb);
            }
        }
        const pp::ImageMetrics m = pp::compareRgb(a, b, 8u, 8u);
        const double var = 127.5 * 127.5;
        const double expectedSsim = (-2.0 * var + kC2) / (2.0 * var + kC2);
        PP_REQUIRE(m.ssim < -0.996);
        PP_REQUIRE_NEAR(m.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m.psnr, 0.0, 1e-12);
        PP_REQUIRE(m.diff == std::vector<std::uint8_t>(8u * 8u * 3u, 255u));
    }

    // 3. Population vs sample covariance discriminator:
    //    Half values 100, half values 110, swapped in b.
    //    Population: varX = varY = 25, cov = -25 => SSIM = (-50 + C2) / (50 + C2) ~= +0.078532.
    //    Sample on 2x1 (n-1 = 1) would give var = 50, cov = -50 => SSIM ~= -0.261651 (wrong sign!).
    //    Sample on 8x8 (n-1 = 63) would give SSIM ~= +0.070703 (off by ~0.0078).
    {
        const double expectedSsim = (-50.0 + kC2) / (50.0 + kC2);
        const double expectedPsnr = psnrFromMse(100.0);

        const std::vector<std::uint8_t> a2 = {100u, 100u, 100u, 110u, 110u, 110u};
        const std::vector<std::uint8_t> b2 = {110u, 110u, 110u, 100u, 100u, 100u};
        const pp::ImageMetrics m2 = pp::compareRgb(a2, b2, 2u, 1u);
        PP_REQUIRE(m2.ssim > 0.0);
        PP_REQUIRE_NEAR(m2.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m2.psnr, expectedPsnr, 1e-10);
        PP_REQUIRE(m2.diff == std::vector<std::uint8_t>(6u, 10u));

        std::vector<std::uint8_t> a8(8u * 8u * 3u);
        std::vector<std::uint8_t> b8(8u * 8u * 3u);
        for (std::size_t y = 0; y < 8u; ++y) {
            for (std::size_t x = 0; x < 8u; ++x) {
                const bool low = x < 4u;
                const std::uint8_t va = low ? 100u : 110u;
                const std::uint8_t vb = low ? 110u : 100u;
                setPixel(a8, 8u, x, y, va, va, va);
                setPixel(b8, 8u, x, y, vb, vb, vb);
            }
        }
        const pp::ImageMetrics m8 = pp::compareRgb(a8, b8, 8u, 8u);
        PP_REQUIRE_NEAR(m8.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m8.psnr, expectedPsnr, 1e-10);
        PP_REQUIRE(m8.diff == std::vector<std::uint8_t>(8u * 8u * 3u, 10u));
    }

    // 4. Orthogonal (zero covariance) patterns on 8x8: vertical stripes vs horizontal stripes.
    {
        std::vector<std::uint8_t> a(8u * 8u * 3u);
        std::vector<std::uint8_t> b(8u * 8u * 3u);
        std::vector<std::uint8_t> expectedDiff(8u * 8u * 3u);
        for (std::size_t y = 0; y < 8u; ++y) {
            for (std::size_t x = 0; x < 8u; ++x) {
                const std::uint8_t va = (x % 2u == 0u) ? 80u : 160u;
                const std::uint8_t vb = (y % 2u == 0u) ? 80u : 160u;
                const std::uint8_t d = absDiffU8(va, vb);
                setPixel(a, 8u, x, y, va, va, va);
                setPixel(b, 8u, x, y, vb, vb, vb);
                setPixel(expectedDiff, 8u, x, y, d, d, d);
            }
        }
        const pp::ImageMetrics m = pp::compareRgb(a, b, 8u, 8u);
        // muX = muY = 120, varX = varY = 1600, cov = 0.
        const double expectedSsim = kC2 / (3200.0 + kC2);
        // Half pixels differ by 0, half by 80 => MSE = 3200.
        PP_REQUIRE_NEAR(m.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m.psnr, psnrFromMse(3200.0), 1e-10);
        PP_REQUIRE(m.diff == expectedDiff);
    }

    // 5. Pure contrast scaling (same mean, positive covariance < variance) on 8x8.
    {
        std::vector<std::uint8_t> a(8u * 8u * 3u);
        std::vector<std::uint8_t> b(8u * 8u * 3u);
        for (std::size_t y = 0; y < 8u; ++y) {
            for (std::size_t x = 0; x < 8u; ++x) {
                const bool low = x < 4u;
                const std::uint8_t va = low ? 90u : 150u;
                const std::uint8_t vb = low ? 110u : 130u;
                setPixel(a, 8u, x, y, va, va, va);
                setPixel(b, 8u, x, y, vb, vb, vb);
            }
        }
        const pp::ImageMetrics m = pp::compareRgb(a, b, 8u, 8u);
        // muX = muY = 120, varX = 900, varY = 100, cov = +300.
        const double expectedSsim = (600.0 + kC2) / (1000.0 + kC2);
        PP_REQUIRE_NEAR(m.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m.psnr, psnrFromMse(400.0), 1e-10);
        PP_REQUIRE(m.diff == std::vector<std::uint8_t>(8u * 8u * 3u, 20u));
    }

    // 6. Combined luminance shift + contrast change + negative covariance on 8x8.
    {
        std::vector<std::uint8_t> a(8u * 8u * 3u);
        std::vector<std::uint8_t> b(8u * 8u * 3u);
        std::vector<std::uint8_t> expectedDiff(8u * 8u * 3u);
        for (std::size_t y = 0; y < 8u; ++y) {
            for (std::size_t x = 0; x < 8u; ++x) {
                const bool firstHalf = y < 4u;
                const std::uint8_t va = firstHalf ? 40u : 120u;
                const std::uint8_t vb = firstHalf ? 200u : 160u;
                const std::uint8_t d = firstHalf ? 160u : 40u;
                setPixel(a, 8u, x, y, va, va, va);
                setPixel(b, 8u, x, y, vb, vb, vb);
                setPixel(expectedDiff, 8u, x, y, d, d, d);
            }
        }
        const pp::ImageMetrics m = pp::compareRgb(a, b, 8u, 8u);
        // muX = 80, muY = 180, varX = 1600, varY = 400, cov = -800.
        const double expectedSsim = analyticalSsim(80.0, 180.0, 1600.0, 400.0, -800.0);
        const double expectedMse = 0.5 * (160.0 * 160.0 + 40.0 * 40.0);
        PP_REQUIRE(m.ssim < 0.0);
        PP_REQUIRE_NEAR(m.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m.psnr, psnrFromMse(expectedMse), 1e-10);
        PP_REQUIRE(m.diff == expectedDiff);
    }
}

void testColorChannelsAndPacking() {
    // 1. Distinct analytical behavior per RGB channel on 8x8:
    //    R: identical ramp (SSIM_R = 1, diff_R = 0)
    //    G: uniform shift 50 -> 150 (diff_G = 100)
    //    B: anticorrelated {30, 230} <-> {230, 30} (diff_B = 200)
    std::vector<std::uint8_t> a(8u * 8u * 3u);
    std::vector<std::uint8_t> b(8u * 8u * 3u);
    std::vector<std::uint8_t> expectedDiff(8u * 8u * 3u);
    for (std::size_t y = 0; y < 8u; ++y) {
        for (std::size_t x = 0; x < 8u; ++x) {
            const std::uint8_t r = static_cast<std::uint8_t>((y * 8u + x) * 3u);
            const bool even = ((x + y) % 2u) == 0u;
            const std::uint8_t ba = even ? 30u : 230u;
            const std::uint8_t bb = even ? 230u : 30u;
            setPixel(a, 8u, x, y, r, 50u, ba);
            setPixel(b, 8u, x, y, r, 150u, bb);
            setPixel(expectedDiff, 8u, x, y, 0u, 100u, 200u);
        }
    }

    const double ssimR = 1.0;
    const double ssimG = analyticalSsim(50.0, 150.0, 0.0, 0.0, 0.0);
    const double ssimB = analyticalSsim(130.0, 130.0, 10000.0, 10000.0, -10000.0);
    const double expectedSsim = (ssimR + ssimG + ssimB) / 3.0;
    const double expectedMse = (0.0 + 100.0 * 100.0 + 200.0 * 200.0) / 3.0;
    const double expectedPsnr = psnrFromMse(expectedMse);

    const pp::ImageMetrics mRgb = pp::compareRgb(a, b, 8u, 8u);
    PP_REQUIRE_NEAR(mRgb.psnr, expectedPsnr, 1e-10);
    PP_REQUIRE_NEAR(mRgb.ssim, expectedSsim, 1e-10);
    PP_REQUIRE(mRgb.diff == expectedDiff);

    // 2. Channel permutation invariance (verifies equal RGB weighting, not luma/Rec.601/709).
    const pp::ImageMetrics mGbr =
        pp::compareRgb(permuteChannels(a, 1u, 2u, 0u), permuteChannels(b, 1u, 2u, 0u), 8u, 8u);
    PP_REQUIRE_NEAR(mGbr.psnr, expectedPsnr, 1e-10);
    PP_REQUIRE_NEAR(mGbr.ssim, expectedSsim, 1e-10);
    PP_REQUIRE(mGbr.diff == permuteChannels(expectedDiff, 1u, 2u, 0u));

    const pp::ImageMetrics mBrg =
        pp::compareRgb(permuteChannels(a, 2u, 0u, 1u), permuteChannels(b, 2u, 0u, 1u), 8u, 8u);
    PP_REQUIRE_NEAR(mBrg.psnr, expectedPsnr, 1e-10);
    PP_REQUIRE_NEAR(mBrg.ssim, expectedSsim, 1e-10);
    PP_REQUIRE(mBrg.diff == permuteChannels(expectedDiff, 2u, 0u, 1u));

    // 3. No cross-channel bleeding on a 3x1 packed RGB8 image (different constant per channel).
    {
        const std::vector<std::uint8_t> a3 = makeUniformRgb(3u, 1u, 10u, 200u, 50u);
        const std::vector<std::uint8_t> b3 = makeUniformRgb(3u, 1u, 10u, 200u, 150u);
        const pp::ImageMetrics m3 = pp::compareRgb(a3, b3, 3u, 1u);
        const double expectedSsim3 = (1.0 + 1.0 + analyticalSsim(50.0, 150.0, 0.0, 0.0, 0.0)) / 3.0;
        const double expectedPsnr3 = psnrFromMse(10000.0 / 3.0);
        PP_REQUIRE_NEAR(m3.ssim, expectedSsim3, 1e-12);
        PP_REQUIRE_NEAR(m3.psnr, expectedPsnr3, 1e-10);
        PP_REQUIRE(m3.diff == makeUniformRgb(3u, 1u, 0u, 0u, 100u));
    }
}

void testMultiTileAndPartialTiles() {
    // 1. 16x16 (four full 8x8 tiles, equal weight 64/256 = 1/4 each).
    {
        std::vector<std::uint8_t> a(16u * 16u * 3u);
        std::vector<std::uint8_t> b(16u * 16u * 3u);
        std::vector<std::uint8_t> expectedDiff(16u * 16u * 3u);
        for (std::size_t y = 0; y < 16u; ++y) {
            for (std::size_t x = 0; x < 16u; ++x) {
                std::uint8_t va = 0u;
                std::uint8_t vb = 0u;
                if (x < 8u && y < 8u) {
                    va = 120u;
                    vb = 120u;
                } else if (x >= 8u && y < 8u) {
                    va = 0u;
                    vb = 255u;
                } else if (x < 8u && y >= 8u) {
                    const bool even = ((x + y) % 2u) == 0u;
                    va = even ? 20u : 220u;
                    vb = even ? 220u : 20u;
                } else {
                    const bool leftHalf = (x - 8u) < 4u;
                    va = leftHalf ? 90u : 150u;
                    vb = leftHalf ? 110u : 130u;
                }
                const std::uint8_t d = absDiffU8(va, vb);
                setPixel(a, 16u, x, y, va, va, va);
                setPixel(b, 16u, x, y, vb, vb, vb);
                setPixel(expectedDiff, 16u, x, y, d, d, d);
            }
        }
        const double ssim00 = 1.0;
        const double ssim10 = kC1 / (kPeakSq + kC1);
        const double ssim01 = (-20000.0 + kC2) / (20000.0 + kC2);
        const double ssim11 = (600.0 + kC2) / (1000.0 + kC2);
        const double expectedSsim = 0.25 * (ssim00 + ssim10 + ssim01 + ssim11);
        const double expectedMse = 0.25 * (0.0 + kPeakSq + 40000.0 + 400.0);

        const pp::ImageMetrics m = pp::compareRgb(a, b, 16u, 16u);
        PP_REQUIRE_NEAR(m.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m.psnr, psnrFromMse(expectedMse), 1e-10);
        PP_REQUIRE(m.diff == expectedDiff);
    }

    // 2. 9x9 (64 px full tile, 8 px right partial, 8 px bottom partial, 1 px corner partial).
    //    Sharply tests pixel-weighted averaging vs unweighted tile averaging and 1x1 population var.
    {
        std::vector<std::uint8_t> a(9u * 9u * 3u);
        std::vector<std::uint8_t> b(9u * 9u * 3u);
        std::vector<std::uint8_t> expectedDiff(9u * 9u * 3u);
        for (std::size_t y = 0; y < 9u; ++y) {
            for (std::size_t x = 0; x < 9u; ++x) {
                if (x < 8u && y < 8u) {
                    setPixel(a, 9u, x, y, 100u, 150u, 200u);
                    setPixel(b, 9u, x, y, 100u, 150u, 200u);
                    setPixel(expectedDiff, 9u, x, y, 0u, 0u, 0u);
                } else if (x == 8u && y < 8u) {
                    setPixel(a, 9u, x, y, 0u, 0u, 0u);
                    setPixel(b, 9u, x, y, 255u, 255u, 255u);
                    setPixel(expectedDiff, 9u, x, y, 255u, 255u, 255u);
                } else if (x < 8u && y == 8u) {
                    const bool even = (x % 2u) == 0u;
                    const std::uint8_t va = even ? 20u : 220u;
                    const std::uint8_t vb = even ? 220u : 20u;
                    setPixel(a, 9u, x, y, va, va, va);
                    setPixel(b, 9u, x, y, vb, vb, vb);
                    setPixel(expectedDiff, 9u, x, y, 200u, 200u, 200u);
                } else {
                    setPixel(a, 9u, x, y, 40u, 80u, 120u);
                    setPixel(b, 9u, x, y, 140u, 80u, 220u);
                    setPixel(expectedDiff, 9u, x, y, 100u, 0u, 100u);
                }
            }
        }
        const double ssim00 = 1.0;
        const double ssim10 = kC1 / (kPeakSq + kC1);
        const double ssim01 = (-20000.0 + kC2) / (20000.0 + kC2);
        const double ssim11 = (analyticalSsim(40.0, 140.0, 0.0, 0.0, 0.0) + 1.0 +
                               analyticalSsim(120.0, 220.0, 0.0, 0.0, 0.0)) /
                              3.0;
        const double expectedSsim =
            (64.0 * ssim00 + 8.0 * ssim10 + 8.0 * ssim01 + 1.0 * ssim11) / 81.0;
        const double totalSse =
            0.0 + 8.0 * 3.0 * kPeakSq + 8.0 * 3.0 * 40000.0 + (10000.0 + 0.0 + 10000.0);
        const double expectedMse = totalSse / (81.0 * 3.0);

        const pp::ImageMetrics m = pp::compareRgb(a, b, 9u, 9u);
        PP_REQUIRE_NEAR(m.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m.psnr, psnrFromMse(expectedMse), 1e-10);
        PP_REQUIRE(m.diff == expectedDiff);
    }

    // 3. 11x5 (all tiles partial: 8x5 = 40 px and 3x5 = 15 px, no full 8x8 tile).
    {
        std::vector<std::uint8_t> a(11u * 5u * 3u);
        std::vector<std::uint8_t> b(11u * 5u * 3u);
        std::vector<std::uint8_t> expectedDiff(11u * 5u * 3u);
        for (std::size_t y = 0; y < 5u; ++y) {
            for (std::size_t x = 0; x < 11u; ++x) {
                if (x < 8u) {
                    setPixel(a, 11u, x, y, 60u, 60u, 60u);
                    setPixel(b, 11u, x, y, 60u, 60u, 60u);
                    setPixel(expectedDiff, 11u, x, y, 0u, 0u, 0u);
                } else {
                    setPixel(a, 11u, x, y, 0u, 0u, 0u);
                    setPixel(b, 11u, x, y, 255u, 255u, 255u);
                    setPixel(expectedDiff, 11u, x, y, 255u, 255u, 255u);
                }
            }
        }
        const double ssimLeft = 1.0;
        const double ssimRight = kC1 / (kPeakSq + kC1);
        const double expectedSsim = (40.0 * ssimLeft + 15.0 * ssimRight) / 55.0;
        const double expectedMse = (15.0 * kPeakSq) / 55.0;

        const pp::ImageMetrics m = pp::compareRgb(a, b, 11u, 5u);
        PP_REQUIRE_NEAR(m.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m.psnr, psnrFromMse(expectedMse), 1e-10);
        PP_REQUIRE(m.diff == expectedDiff);
    }

    // 4. 1x17 vertical strip and 17x1 horizontal strip (tiles of 8, 8, 1 pixels).
    {
        std::vector<std::uint8_t> a(17u * 3u);
        std::vector<std::uint8_t> b(17u * 3u);
        std::vector<std::uint8_t> expectedDiff(17u * 3u);
        for (std::size_t i = 0; i < 17u; ++i) {
            if (i < 8u) {
                a[i * 3u + 0u] = 180u;
                a[i * 3u + 1u] = 90u;
                a[i * 3u + 2u] = 45u;
                b[i * 3u + 0u] = 180u;
                b[i * 3u + 1u] = 90u;
                b[i * 3u + 2u] = 45u;
                expectedDiff[i * 3u + 0u] = 0u;
                expectedDiff[i * 3u + 1u] = 0u;
                expectedDiff[i * 3u + 2u] = 0u;
            } else if (i < 16u) {
                a[i * 3u + 0u] = 20u;
                a[i * 3u + 1u] = 20u;
                a[i * 3u + 2u] = 20u;
                b[i * 3u + 0u] = 120u;
                b[i * 3u + 1u] = 120u;
                b[i * 3u + 2u] = 120u;
                expectedDiff[i * 3u + 0u] = 100u;
                expectedDiff[i * 3u + 1u] = 100u;
                expectedDiff[i * 3u + 2u] = 100u;
            } else {
                a[i * 3u + 0u] = 0u;
                a[i * 3u + 1u] = 0u;
                a[i * 3u + 2u] = 0u;
                b[i * 3u + 0u] = 255u;
                b[i * 3u + 1u] = 255u;
                b[i * 3u + 2u] = 255u;
                expectedDiff[i * 3u + 0u] = 255u;
                expectedDiff[i * 3u + 1u] = 255u;
                expectedDiff[i * 3u + 2u] = 255u;
            }
        }
        const double ssim0 = 1.0;
        const double ssim1 = analyticalSsim(20.0, 120.0, 0.0, 0.0, 0.0);
        const double ssim2 = kC1 / (kPeakSq + kC1);
        const double expectedSsim = (8.0 * ssim0 + 8.0 * ssim1 + 1.0 * ssim2) / 17.0;
        const double expectedMse = (8.0 * 10000.0 + 1.0 * kPeakSq) / 17.0;

        const pp::ImageMetrics mVert = pp::compareRgb(a, b, 1u, 17u);
        PP_REQUIRE_NEAR(mVert.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(mVert.psnr, psnrFromMse(expectedMse), 1e-10);
        PP_REQUIRE(mVert.diff == expectedDiff);

        const pp::ImageMetrics mHoriz = pp::compareRgb(a, b, 17u, 1u);
        PP_REQUIRE_NEAR(mHoriz.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(mHoriz.psnr, psnrFromMse(expectedMse), 1e-10);
        PP_REQUIRE(mHoriz.diff == expectedDiff);
    }

    // 5. Non-overlapping tile isolation across the x=8 seam on 16x8.
    {
        std::vector<std::uint8_t> a(16u * 8u * 3u);
        std::vector<std::uint8_t> b(16u * 8u * 3u);
        for (std::size_t y = 0; y < 8u; ++y) {
            for (std::size_t x = 0; x < 16u; ++x) {
                if (x < 8u) {
                    setPixel(a, 16u, x, y, 20u, 20u, 20u);
                    setPixel(b, 16u, x, y, 20u, 20u, 20u);
                } else {
                    setPixel(a, 16u, x, y, 200u, 200u, 200u);
                    setPixel(b, 16u, x, y, 220u, 220u, 220u);
                }
            }
        }
        const double expectedSsim = 0.5 * (1.0 + analyticalSsim(200.0, 220.0, 0.0, 0.0, 0.0));
        const pp::ImageMetrics m = pp::compareRgb(a, b, 16u, 8u);
        PP_REQUIRE_NEAR(m.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(m.psnr, psnrFromMse(200.0), 1e-10);
    }
}

void testExactDiffExhaustiveAndSymmetry() {
    // 1. Exhaustive check of every (u, v) in [0, 255] x [0, 255] in both orderings.
    const std::size_t w = 256u;
    const std::size_t h = 256u;
    std::vector<std::uint8_t> a(w * h * 3u);
    std::vector<std::uint8_t> b(w * h * 3u);
    std::vector<std::uint8_t> expectedDiff(w * h * 3u);

    for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
            const auto u = static_cast<std::uint8_t>(x);
            const auto v = static_cast<std::uint8_t>(y);
            const auto vInv = static_cast<std::uint8_t>(255u - y);
            setPixel(a, w, x, y, u, v, u);
            setPixel(b, w, x, y, v, u, vInv);
            setPixel(expectedDiff, w, x, y, absDiffU8(u, v), absDiffU8(v, u), absDiffU8(u, vInv));
        }
    }

    const pp::ImageMetrics mFwd = pp::compareRgb(a, b, w, h);
    PP_REQUIRE(mFwd.diff == expectedDiff);
    PP_REQUIRE(std::isfinite(mFwd.psnr) && mFwd.psnr > 0.0);
    PP_REQUIRE(std::isfinite(mFwd.ssim) && mFwd.ssim >= -1.0 && mFwd.ssim <= 1.0);

    const pp::ImageMetrics mRev = pp::compareRgb(b, a, w, h);
    PP_REQUIRE(mRev.diff == expectedDiff);
    PP_REQUIRE_NEAR(mRev.psnr, mFwd.psnr, 1e-11);
    PP_REQUIRE_NEAR(mRev.ssim, mFwd.ssim, 1e-11);

    // 2. Independent two-pass reference check on a deterministic pseudo-random 19x13 color image
    //    (covers full 8x8 tiles plus 3x8, 8x5, and 3x5 partial tiles with asymmetric statistics).
    const std::size_t rw = 19u;
    const std::size_t rh = 13u;
    std::vector<std::uint8_t> ra(rw * rh * 3u);
    std::vector<std::uint8_t> rb(rw * rh * 3u);
    std::vector<std::uint8_t> refDiff(rw * rh * 3u);

    std::uint32_t state = 0x13579BDFu;
    auto nextByte = [&state]() -> std::uint8_t {
        state = state * 1664525u + 1013904223u;
        return static_cast<std::uint8_t>((state >> 24u) & 0xFFu);
    };

    double sumSqErr = 0.0;
    for (std::size_t i = 0; i < ra.size(); ++i) {
        ra[i] = nextByte();
        rb[i] = nextByte();
        refDiff[i] = absDiffU8(ra[i], rb[i]);
        const double d = static_cast<double>(ra[i]) - static_cast<double>(rb[i]);
        sumSqErr += d * d;
    }
    const double refPsnr = psnrFromMse(sumSqErr / static_cast<double>(ra.size()));

    double weightedSsimSum = 0.0;
    for (std::size_t ty = 0; ty < rh; ty += 8u) {
        const std::size_t th = (rh - ty < 8u) ? (rh - ty) : 8u;
        for (std::size_t tx = 0; tx < rw; tx += 8u) {
            const std::size_t tw = (rw - tx < 8u) ? (rw - tx) : 8u;
            const double count = static_cast<double>(tw * th);
            for (std::size_t c = 0; c < 3u; ++c) {
                double sumX = 0.0;
                double sumY = 0.0;
                for (std::size_t y = ty; y < ty + th; ++y) {
                    for (std::size_t x = tx; x < tx + tw; ++x) {
                        const std::size_t idx = (y * rw + x) * 3u + c;
                        sumX += static_cast<double>(ra[idx]);
                        sumY += static_cast<double>(rb[idx]);
                    }
                }
                const double muX = sumX / count;
                const double muY = sumY / count;
                double varX = 0.0;
                double varY = 0.0;
                double covXY = 0.0;
                for (std::size_t y = ty; y < ty + th; ++y) {
                    for (std::size_t x = tx; x < tx + tw; ++x) {
                        const std::size_t idx = (y * rw + x) * 3u + c;
                        const double dx = static_cast<double>(ra[idx]) - muX;
                        const double dy = static_cast<double>(rb[idx]) - muY;
                        varX += dx * dx;
                        varY += dy * dy;
                        covXY += dx * dy;
                    }
                }
                varX /= count;
                varY /= count;
                covXY /= count;
                weightedSsimSum += count * analyticalSsim(muX, muY, varX, varY, covXY);
            }
        }
    }
    const double refSsim = weightedSsimSum / static_cast<double>(rw * rh * 3u);

    const pp::ImageMetrics mRandFwd = pp::compareRgb(ra, rb, rw, rh);
    PP_REQUIRE(mRandFwd.diff == refDiff);
    PP_REQUIRE_NEAR(mRandFwd.psnr, refPsnr, 1e-10);
    PP_REQUIRE_NEAR(mRandFwd.ssim, refSsim, 1e-10);

    const pp::ImageMetrics mRandRev = pp::compareRgb(rb, ra, rw, rh);
    PP_REQUIRE(mRandRev.diff == refDiff);
    PP_REQUIRE_NEAR(mRandRev.psnr, refPsnr, 1e-10);
    PP_REQUIRE_NEAR(mRandRev.ssim, refSsim, 1e-10);
}

void testMalformedInputsAndOverflow() {
    const std::vector<std::uint8_t> empty;
    const std::vector<std::uint8_t> twoBytes = {1u, 2u};
    const std::vector<std::uint8_t> threeBytes = {10u, 20u, 30u};
    const std::vector<std::uint8_t> fourBytes(4u, 7u);
    const std::vector<std::uint8_t> elevenBytes(11u, 7u);
    const std::vector<std::uint8_t> twelveBytes(12u, 7u);
    const std::vector<std::uint8_t> thirteenBytes(13u, 7u);
    const std::vector<std::uint8_t> sixteenBytes(16u, 7u);

    // Zero dimensions.
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, 0u, 0u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, 0u, 5u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, 5u, 0u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(threeBytes, threeBytes, 0u, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(threeBytes, threeBytes, 1u, 0u));

    // Mismatched or wrong buffer sizes.
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, 1u, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, 8u, 8u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(twoBytes, twoBytes, 1u, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(fourBytes, fourBytes, 1u, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(elevenBytes, twelveBytes, 2u, 2u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(thirteenBytes, twelveBytes, 2u, 2u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(twelveBytes, elevenBytes, 2u, 2u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(twelveBytes, thirteenBytes, 2u, 2u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(fourBytes, fourBytes, 2u, 2u));    // grayscale size
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(sixteenBytes, sixteenBytes, 2u, 2u)); // RGBA size
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(threeBytes, twelveBytes, 1u, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(twelveBytes, threeBytes, 1u, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(threeBytes, empty, 1u, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, threeBytes, 1u, 1u));

    // Size-multiplication overflow traps for width * height and width * height * 3.
    constexpr std::size_t maxSize = std::numeric_limits<std::size_t>::max();
    constexpr std::size_t digits = static_cast<std::size_t>(std::numeric_limits<std::size_t>::digits);
    constexpr std::size_t msb = std::size_t{1} << (digits - 1u);
    constexpr std::size_t third = maxSize / 3u;
    constexpr std::size_t thirdPlusOne = third + 1u;

    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, maxSize, maxSize));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, maxSize, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, 1u, maxSize));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(threeBytes, threeBytes, maxSize, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(threeBytes, threeBytes, 1u, maxSize));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, third, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(threeBytes, threeBytes, third, 1u));

    // w * h overflows modulo 2^digits to 0 (matches empty.size() if unchecked).
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, msb, 2u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, 2u, msb));
    if constexpr ((digits % 2u) == 0u) {
        constexpr std::size_t halfPow = std::size_t{1} << (digits / 2u);
        PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, halfPow, halfPow));
    }

    // w * h does NOT overflow, but (w * h) * 3 wraps around (to 2 when maxSize % 3 == 0).
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(empty, empty, thirdPlusOne, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(twoBytes, twoBytes, thirdPlusOne, 1u));
    PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(twoBytes, twoBytes, 1u, thirdPlusOne));

    // w * h wraps to 1 => w * h * 3 wraps to 3 (exact size of threeBytes),
    // and 12 * inv3 wraps to 4 => * 3 wraps to 12 (exact size of twelveBytes).
    if constexpr ((maxSize % 3u) == 0u) {
        constexpr std::size_t inv3 = third * 2u + 1u;
        PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(threeBytes, threeBytes, 3u, inv3));
        PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(threeBytes, threeBytes, inv3, 3u));
        PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(twelveBytes, twelveBytes, 12u, inv3));
        PP_REQUIRE_THROWS_INVALID_ARG(pp::compareRgb(twelveBytes, twelveBytes, inv3, 12u));
    }
}

} // namespace

int main() {
    try {
        testIdenticalImages();
        testAnalyticalUniformAndSingleDelta();
        testAnticorrelationAndCovariance();
        testColorChannelsAndPacking();
        testMultiTileAndPartialTiles();
        testExactDiffExhaustiveAndSymmetry();
        testMalformedInputsAndOverflow();
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
    return 0;
}
