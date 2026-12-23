#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace pp {

struct ImageMetrics {
    double psnr = 0.0;
    double ssim = 0.0;
    std::vector<std::uint8_t> diff;
};

inline ImageMetrics compareRgb(const std::vector<std::uint8_t>& a,
                               const std::vector<std::uint8_t>& b,
                               std::size_t width,
                               std::size_t height) {
    if (width == 0 || height == 0) {
        throw std::invalid_argument("compareRgb: width and height must be non-zero");
    }

    constexpr std::size_t kChannels = 3;
    const std::size_t maxSize = (std::numeric_limits<std::size_t>::max)();
    if (width > maxSize / height) {
        throw std::invalid_argument("compareRgb: image dimensions overflow size_t");
    }
    const std::size_t pixelCount = width * height;
    if (pixelCount > maxSize / kChannels) {
        throw std::invalid_argument("compareRgb: RGB byte size overflows size_t");
    }
    const std::size_t expectedBytes = pixelCount * kChannels;
    if (a.size() != expectedBytes || b.size() != expectedBytes) {
        throw std::invalid_argument("compareRgb: input buffer size does not match width * height * 3");
    }

    std::vector<std::uint8_t> diff(expectedBytes);
    std::uint64_t sumSqError = 0;
    for (std::size_t i = 0; i < expectedBytes; ++i) {
        const std::uint8_t d = a[i] >= b[i]
            ? static_cast<std::uint8_t>(a[i] - b[i])
            : static_cast<std::uint8_t>(b[i] - a[i]);
        diff[i] = d;
        const std::uint64_t d64 = d;
        sumSqError += d64 * d64;
    }

    constexpr double kPeak = 255.0;
    double psnr = std::numeric_limits<double>::infinity();
    if (sumSqError != 0) {
        const double mse = static_cast<double>(sumSqError) / static_cast<double>(expectedBytes);
        psnr = 10.0 * std::log10((kPeak * kPeak) / mse);
    }

    constexpr double kC1 = (0.01 * kPeak) * (0.01 * kPeak);
    constexpr double kC2 = (0.03 * kPeak) * (0.03 * kPeak);
    constexpr std::size_t kTileSize = 8;

    double channelWeightedSsim[kChannels] = {0.0, 0.0, 0.0};
    const std::size_t rowStride = width * kChannels;

    for (std::size_t ty = 0; ty < height; ty += kTileSize) {
        const std::size_t tileH = (std::min)(kTileSize, height - ty);
        for (std::size_t tx = 0; tx < width; tx += kTileSize) {
            const std::size_t tileW = (std::min)(kTileSize, width - tx);
            const std::size_t tilePixels = tileW * tileH;

            std::uint64_t sumA[kChannels] = {0, 0, 0};
            std::uint64_t sumB[kChannels] = {0, 0, 0};
            std::uint64_t sumAA[kChannels] = {0, 0, 0};
            std::uint64_t sumBB[kChannels] = {0, 0, 0};
            std::uint64_t sumAB[kChannels] = {0, 0, 0};

            for (std::size_t dy = 0; dy < tileH; ++dy) {
                const std::size_t rowBase = (ty + dy) * rowStride + tx * kChannels;
                for (std::size_t dx = 0; dx < tileW; ++dx) {
                    const std::size_t idx = rowBase + dx * kChannels;
                    for (std::size_t c = 0; c < kChannels; ++c) {
                        const std::uint64_t va = a[idx + c];
                        const std::uint64_t vb = b[idx + c];
                        sumA[c] += va;
                        sumB[c] += vb;
                        sumAA[c] += va * va;
                        sumBB[c] += vb * vb;
                        sumAB[c] += va * vb;
                    }
                }
            }

            const auto n = static_cast<double>(tilePixels);
            const double n2 = n * n;
            const auto nU64 = static_cast<std::uint64_t>(tilePixels);

            for (std::size_t c = 0; c < kChannels; ++c) {
                const double muA = static_cast<double>(sumA[c]) / n;
                const double muB = static_cast<double>(sumB[c]) / n;
                const double varA = static_cast<double>(nU64 * sumAA[c] - sumA[c] * sumA[c]) / n2;
                const double varB = static_cast<double>(nU64 * sumBB[c] - sumB[c] * sumB[c]) / n2;
                const std::int64_t covNum =
                    static_cast<std::int64_t>(nU64 * sumAB[c]) -
                    static_cast<std::int64_t>(sumA[c] * sumB[c]);
                const double covAB = static_cast<double>(covNum) / n2;

                const double num = (2.0 * muA * muB + kC1) * (2.0 * covAB + kC2);
                const double den = (muA * muA + muB * muB + kC1) * (varA + varB + kC2);
                channelWeightedSsim[c] += n * (num / den);
            }
        }
    }

    const auto totalPixels = static_cast<double>(pixelCount);
    const double ssim =
        (channelWeightedSsim[0] / totalPixels +
         channelWeightedSsim[1] / totalPixels +
         channelWeightedSsim[2] / totalPixels) / static_cast<double>(kChannels);

    return ImageMetrics{psnr, ssim, std::move(diff)};
}

} // namespace pp
