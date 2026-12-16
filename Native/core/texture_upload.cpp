#include "core/texture_upload.hpp"
#include "core/stex_detail.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace pp {
namespace {

bool isValidTextureMipPolicy(TextureMipPolicy policy) noexcept {
    return policy == TextureMipPolicy::BaseOnly || policy == TextureMipPolicy::DeclaredLevels;
}

TextureUploadValidation mapEnvelopeStatus(stex_detail::RawValidationStatus status,
                                          const StexTexture& texture) noexcept {
    switch (status) {
        case stex_detail::RawValidationStatus::Ok:
            return {};
        case stex_detail::RawValidationStatus::InvalidVersion:
            return {TextureUploadError::InvalidSourceTexture, 0u, 0u, 0u, 0u, 0u};
        case stex_detail::RawValidationStatus::InvalidFormat:
            return {TextureUploadError::InvalidFormat, 0u, 0u, 0u, 0u, 0u};
        case stex_detail::RawValidationStatus::InvalidDimensions:
            return {TextureUploadError::InvalidDimensions, 0u, 0u, 0u,
                    texture.width, texture.height};
        default:
            return {TextureUploadError::InvalidSourceTexture, 0u, 0u, 0u,
                    texture.width, texture.height};
    }
}

TextureUploadValidation mapMipStatus(stex_detail::RawValidationStatus status,
                                     const StexTexture& texture,
                                     std::uint32_t levelIndex,
                                     const StexMipEntry& entry) noexcept {
    switch (status) {
        case stex_detail::RawValidationStatus::Ok:
            return {};
        case stex_detail::RawValidationStatus::MipLevelIndexMismatch:
            return {TextureUploadError::InvalidMipIndex, levelIndex, 0u, 0u,
                    entry.width, entry.height};
        case stex_detail::RawValidationStatus::BaseMipDimensionMismatch:
            return {TextureUploadError::InvalidMipDimensions, 0u,
                    texture.width, texture.height,
                    entry.width, entry.height};
        case stex_detail::RawValidationStatus::MipDimensionsInvalid:
        case stex_detail::RawValidationStatus::MipRowStrideInvalid:
        case stex_detail::RawValidationStatus::MipColorSpanInvalid:
        case stex_detail::RawValidationStatus::MipAlphaSpanInvalid:
            return {TextureUploadError::MissingOrInvalidMipSpan, levelIndex, 0u, 0u,
                    entry.width, entry.height};
        case stex_detail::RawValidationStatus::MipColorAlphaOverlap:
            return {TextureUploadError::OverlappingMipSpans, levelIndex, 0u, 0u,
                    entry.width, entry.height};
        default:
            return {TextureUploadError::InvalidSourceTexture, levelIndex, 0u, 0u,
                    entry.width, entry.height};
    }
}

} // namespace

TextureUploadException::TextureUploadException(TextureUploadValidation validation)
    : std::runtime_error(textureUploadErrorMessage(validation.error)),
      validation_(validation) {}

const char* textureUploadErrorMessage(TextureUploadError error) noexcept {
    switch (error) {
        case TextureUploadError::None:
            return "texture upload plan valid";
        case TextureUploadError::InvalidPolicy:
            return "texture upload mip policy invalid";
        case TextureUploadError::InvalidFormat:
            return "texture upload format or alpha semantics invalid";
        case TextureUploadError::InvalidDimensions:
            return "texture upload base dimensions invalid";
        case TextureUploadError::InvalidMipCount:
            return "texture upload mip level count invalid";
        case TextureUploadError::InvalidMipIndex:
            return "texture upload mip level index mismatch";
        case TextureUploadError::InvalidMipDimensions:
            return "texture upload mip level dimensions invalid";
        case TextureUploadError::InvalidPitchOrSize:
            return "texture upload RGBA row pitch or buffer size invalid";
        case TextureUploadError::StorageLimitExceeded:
            return "texture upload total RGBA storage limit exceeded";
        case TextureUploadError::InvalidSourceTexture:
            return "STEX source texture metadata or layout invalid";
        case TextureUploadError::MissingOrInvalidMipSpan:
            return "STEX mip payload span missing or invalid";
        case TextureUploadError::OverlappingMipSpans:
            return "STEX mip payload spans overlap";
    }
    return "texture upload validation failed";
}

std::uint32_t maxTextureMipLevels(std::uint32_t width, std::uint32_t height) noexcept {
    if (width == 0u || height == 0u) {
        return 0u;
    }
    std::uint32_t maxDim = width > height ? width : height;
    std::uint32_t levels = 1u;
    while (maxDim > 1u) {
        maxDim /= 2u;
        ++levels;
    }
    return levels;
}

std::pair<std::uint32_t, std::uint32_t> nextTextureMipDimensions(
    std::uint32_t width, std::uint32_t height) noexcept {
    if (width == 0u || height == 0u) {
        return {0u, 0u};
    }
    const std::uint32_t nextW = width > 1u ? (width / 2u) : 1u;
    const std::uint32_t nextH = height > 1u ? (height / 2u) : 1u;
    return {nextW, nextH};
}

TextureUploadValidation inspectTextureUploadPlan(const TextureUploadPlan& plan) noexcept {
    if (!isValidTextureMipPolicy(plan.mipPolicy)) {
        return {TextureUploadError::InvalidPolicy, 0u, 0u, 0u, 0u, 0u};
    }
    if (!stex_detail::isValidFormatAndAlpha(plan.sourceFormat, plan.alphaSemantics)) {
        return {TextureUploadError::InvalidFormat, 0u, 0u, 0u, 0u, 0u};
    }
    if (plan.width == 0u || plan.height == 0u ||
        plan.width > kMaxTextureUploadDimension ||
        plan.height > kMaxTextureUploadDimension) {
        return {TextureUploadError::InvalidDimensions, 0u, 0u, 0u, plan.width, plan.height};
    }
    if (plan.levels.empty()) {
        return {TextureUploadError::InvalidMipCount, 0u, plan.width, plan.height, 0u, 0u};
    }
    if (plan.mipPolicy == TextureMipPolicy::BaseOnly && plan.levels.size() != 1u) {
        return {TextureUploadError::InvalidMipCount, 1u, 0u, 0u,
                plan.levels[1].width, plan.levels[1].height};
    }

    std::uint32_t expectedW = plan.width;
    std::uint32_t expectedH = plan.height;
    bool reachedTerminal = false;
    std::uint64_t totalBytes = 0u;

    for (std::size_t idx = 0u; idx < plan.levels.size(); ++idx) {
        const auto& lvl = plan.levels[idx];
        const std::uint32_t levelIndex =
            idx <= static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max())
                ? static_cast<std::uint32_t>(idx)
                : std::numeric_limits<std::uint32_t>::max();
        if (reachedTerminal || idx >= static_cast<std::size_t>(kMaxTextureUploadLevels)) {
            return {TextureUploadError::InvalidMipCount, levelIndex, 0u, 0u,
                    lvl.width, lvl.height};
        }
        if (lvl.level != levelIndex) {
            return {TextureUploadError::InvalidMipIndex, levelIndex, expectedW, expectedH,
                    lvl.width, lvl.height};
        }
        if (lvl.width != expectedW || lvl.height != expectedH) {
            return {TextureUploadError::InvalidMipDimensions, levelIndex, expectedW, expectedH,
                    lvl.width, lvl.height};
        }

        stex_detail::RgbaBufferMetrics expectedRgba{};
        if (!stex_detail::tryComputeRgbaBufferMetrics(
                lvl.width, lvl.height, kMaxTextureUploadDimension, expectedRgba)) {
            return {TextureUploadError::InvalidPitchOrSize, levelIndex, expectedW, expectedH,
                    lvl.width, lvl.height};
        }
        if (lvl.rowPitch != expectedRgba.rowBytes ||
            lvl.slicePitch != expectedRgba.totalBytes ||
            lvl.rgba.size() != static_cast<std::size_t>(expectedRgba.totalBytes)) {
            return {TextureUploadError::InvalidPitchOrSize, levelIndex, expectedW, expectedH,
                    lvl.width, lvl.height};
        }

        const std::uint64_t sliceBytes = static_cast<std::uint64_t>(expectedRgba.totalBytes);
        if (sliceBytes > static_cast<std::uint64_t>(kMaxTextureUploadTotalBytes) - totalBytes) {
            return {TextureUploadError::StorageLimitExceeded, levelIndex, expectedW, expectedH,
                    lvl.width, lvl.height};
        }
        totalBytes += sliceBytes;

        if (expectedW == 1u && expectedH == 1u) {
            reachedTerminal = true;
        } else {
            const auto nextDims = nextTextureMipDimensions(expectedW, expectedH);
            expectedW = nextDims.first;
            expectedH = nextDims.second;
        }
    }

    return {};
}

void validateTextureUploadPlan(const TextureUploadPlan& plan) {
    const TextureUploadValidation check = inspectTextureUploadPlan(plan);
    if (!check.ok()) {
        throw TextureUploadException(check);
    }
}

TextureUploadValidation inspectStexTextureUpload(
    const StexTexture& texture, TextureMipPolicy policy) noexcept {
    if (!isValidTextureMipPolicy(policy)) {
        return {TextureUploadError::InvalidPolicy, 0u, 0u, 0u, 0u, 0u};
    }

    stex_detail::FormatSpec fmt{};
    const stex_detail::RawValidationStatus envelopeStatus =
        stex_detail::inspectTextureEnvelope(texture, fmt);
    if (envelopeStatus != stex_detail::RawValidationStatus::Ok) {
        return mapEnvelopeStatus(envelopeStatus, texture);
    }
    if (texture.width > kMaxTextureUploadDimension ||
        texture.height > kMaxTextureUploadDimension) {
        return {TextureUploadError::InvalidDimensions, 0u, 0u, 0u,
                texture.width, texture.height};
    }

    const std::uint32_t requestedCount =
        (policy == TextureMipPolicy::BaseOnly) ? 1u : texture.declaredLevels;

    std::array<std::pair<std::size_t, std::size_t>, stex_detail::kMaxStexLevels * 2u> spans{};
    std::size_t spanCount = 0u;

    for (std::uint32_t i = 0u; i < requestedCount; ++i) {
        const auto& entry = texture.mips[i];
        stex_detail::EvaluatedMipEntry eval{};
        const stex_detail::RawValidationStatus mipStatus =
            stex_detail::inspectDecodableMipEntry(
                texture, fmt, static_cast<std::size_t>(i), eval);
        if (mipStatus != stex_detail::RawValidationStatus::Ok) {
            return mapMipStatus(mipStatus, texture, i, entry);
        }

        const std::size_t colorStart = static_cast<std::size_t>(entry.colorOffset);
        const std::size_t colorEnd = colorStart + static_cast<std::size_t>(eval.colorByteSize);
        spans[spanCount++] = {colorStart, colorEnd};
        if (fmt.hasAlpha) {
            const std::size_t alphaStart = static_cast<std::size_t>(entry.alphaOffset);
            const std::size_t alphaEnd = alphaStart + static_cast<std::size_t>(eval.alphaByteSize);
            spans[spanCount++] = {alphaStart, alphaEnd};
        }
    }

    std::sort(spans.begin(), spans.begin() + static_cast<std::ptrdiff_t>(spanCount));
    for (std::size_t i = 1u; i < spanCount; ++i) {
        if (spans[i].first < spans[i - 1u].second) {
            return {TextureUploadError::OverlappingMipSpans, 0u, 0u, 0u,
                    texture.width, texture.height};
        }
    }

    std::uint32_t expectedW = texture.width;
    std::uint32_t expectedH = texture.height;
    bool reachedTerminal = false;
    std::uint64_t totalBytes = 0u;

    for (std::uint32_t i = 0u; i < requestedCount; ++i) {
        const auto& entry = texture.mips[i];
        if (reachedTerminal || i >= kMaxTextureUploadLevels) {
            return {TextureUploadError::InvalidMipCount, i, 0u, 0u,
                    entry.width, entry.height};
        }
        if (entry.width != expectedW || entry.height != expectedH) {
            return {TextureUploadError::InvalidMipDimensions, i, expectedW, expectedH,
                    entry.width, entry.height};
        }

        stex_detail::RgbaBufferMetrics expectedRgba{};
        if (!stex_detail::tryComputeRgbaBufferMetrics(
                entry.width, entry.height, kMaxTextureUploadDimension, expectedRgba)) {
            return {TextureUploadError::InvalidPitchOrSize, i, expectedW, expectedH,
                    entry.width, entry.height};
        }
        const std::uint64_t sliceBytes = static_cast<std::uint64_t>(expectedRgba.totalBytes);
        if (sliceBytes > static_cast<std::uint64_t>(kMaxTextureUploadTotalBytes) - totalBytes) {
            return {TextureUploadError::StorageLimitExceeded, i, expectedW, expectedH,
                    entry.width, entry.height};
        }
        totalBytes += sliceBytes;

        if (expectedW == 1u && expectedH == 1u) {
            reachedTerminal = true;
        } else {
            const auto nextDims = nextTextureMipDimensions(expectedW, expectedH);
            expectedW = nextDims.first;
            expectedH = nextDims.second;
        }
    }

    return {};
}

TextureUploadValidation tryBuildTextureUploadPlan(
    const StexTexture& texture, TextureMipPolicy policy, TextureUploadPlan& outPlan) {
    const TextureUploadValidation sourceCheck = inspectStexTextureUpload(texture, policy);
    if (!sourceCheck.ok()) {
        return sourceCheck;
    }

    const std::uint32_t requestedCount =
        (policy == TextureMipPolicy::BaseOnly) ? 1u : texture.declaredLevels;

    TextureUploadPlan plan{};
    plan.width = texture.width;
    plan.height = texture.height;
    plan.sourceFormat = texture.format;
    plan.alphaSemantics = texture.alphaSemantics;
    plan.mipPolicy = policy;
    plan.levels.reserve(requestedCount);

    for (std::uint32_t i = 0u; i < requestedCount; ++i) {
        StexImage decoded = texture.decodeLevel(i);
        stex_detail::RgbaBufferMetrics expectedRgba{};
        if (!stex_detail::tryComputeRgbaBufferMetrics(
                decoded.width, decoded.height, kMaxTextureUploadDimension, expectedRgba) ||
            decoded.rgbaRowPitch() != expectedRgba.rowBytes ||
            decoded.rgba.size() != static_cast<std::size_t>(expectedRgba.totalBytes)) {
            return {TextureUploadError::InvalidPitchOrSize, i, decoded.width, decoded.height,
                    decoded.width, decoded.height};
        }

        TextureUploadLevel level{};
        level.level = decoded.levelIndex;
        level.width = decoded.width;
        level.height = decoded.height;
        level.rowPitch = expectedRgba.rowBytes;
        level.slicePitch = expectedRgba.totalBytes;
        level.rgba = std::move(decoded.rgba);
        plan.levels.push_back(std::move(level));
    }

    const TextureUploadValidation planCheck = inspectTextureUploadPlan(plan);
    if (!planCheck.ok()) {
        return planCheck;
    }

    outPlan = std::move(plan);
    return planCheck;
}

TextureUploadPlan buildTextureUploadPlan(
    const StexTexture& texture, TextureMipPolicy policy) {
    TextureUploadPlan plan{};
    const TextureUploadValidation check = tryBuildTextureUploadPlan(texture, policy, plan);
    if (!check.ok()) {
        throw TextureUploadException(check);
    }
    return plan;
}

} // namespace pp
