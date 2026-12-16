#include "core/texture_upload.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace pp {
namespace {

constexpr std::uint32_t kMaxStexLevels = 16u;
constexpr std::size_t kHeaderPrefixOffset = 8u;
constexpr std::size_t kHeaderPrefixBytes = 8u;
constexpr std::size_t kHeaderFlagsOffset = 28u;
constexpr std::size_t kHeaderFlagsBytes = 4u;
constexpr std::size_t kMinDescriptorBaseOffset = 54u;
constexpr std::size_t kDescriptorOpaqueBytes = 1104u;
constexpr std::size_t kMipEntryBytes = 36u;
constexpr std::size_t kMipEntryOpaqueOffset = 12u;
constexpr std::size_t kMipEntryOpaqueBytes = 16u;

struct StexFormatInfo {
    StexFormat format = StexFormat::Rgb888;
    StexAlphaSemantics alphaSemantics = StexAlphaSemantics::Opaque;
    std::uint32_t colorBytesPerPixel = 3u;
    bool hasAlpha = false;
};

struct EvaluatedStexMip {
    std::uint64_t colorByteSize = 0;
    std::uint64_t alphaByteSize = 0;
    bool dimensionsValid = false;
    bool rowStrideValid = false;
    bool colorSpanValid = false;
    bool alphaSpanValid = false;
    bool colorAlphaOverlap = false;

    bool matchesCachedFlags(const StexMipEntry& entry) const noexcept {
        return entry.colorByteSize == colorByteSize &&
               entry.alphaByteSize == alphaByteSize &&
               entry.dimensionsValid == dimensionsValid &&
               entry.rowStrideValid == rowStrideValid &&
               entry.colorSpanValid == colorSpanValid &&
               entry.alphaSpanValid == alphaSpanValid &&
               entry.colorAlphaOverlap == colorAlphaOverlap;
    }
};

bool isValidTextureMipPolicy(TextureMipPolicy policy) noexcept {
    return policy == TextureMipPolicy::BaseOnly || policy == TextureMipPolicy::DeclaredLevels;
}

bool isValidFormatAndAlpha(StexFormat format, StexAlphaSemantics alphaSemantics) noexcept {
    switch (format) {
        case StexFormat::Rgb888:
            return alphaSemantics == StexAlphaSemantics::Opaque;
        case StexFormat::Rgba8888:
            return alphaSemantics == StexAlphaSemantics::MaskByte8888;
        case StexFormat::Rgb555:
            return alphaSemantics == StexAlphaSemantics::Opaque;
        case StexFormat::Rgba5551:
            return alphaSemantics == StexAlphaSemantics::MaskByte5551;
    }
    return false;
}

bool tryValidateStexFormat(const StexTexture& tex, StexFormatInfo& out) noexcept {
    if (tex.formatString == "888") {
        out = {StexFormat::Rgb888, StexAlphaSemantics::Opaque, 3u, false};
    } else if (tex.formatString == "8888") {
        out = {StexFormat::Rgba8888, StexAlphaSemantics::MaskByte8888, 3u, true};
    } else if (tex.formatString == "555") {
        out = {StexFormat::Rgb555, StexAlphaSemantics::Opaque, 2u, false};
    } else if (tex.formatString == "5551") {
        out = {StexFormat::Rgba5551, StexAlphaSemantics::MaskByte5551, 2u, true};
    } else {
        return false;
    }
    return tex.format == out.format && tex.alphaSemantics == out.alphaSemantics;
}

bool spansOverlap(std::uint64_t aOffset, std::uint64_t aSize,
                  std::uint64_t bOffset, std::uint64_t bSize) noexcept {
    if (aSize == 0u || bSize == 0u) return false;
    if (aOffset < bOffset) {
        return (bOffset - aOffset) < aSize;
    }
    return (aOffset - bOffset) < bSize;
}

bool spanFitsInPostTable(std::uint64_t offset, std::uint64_t size,
                         std::uint64_t minOffset, std::uint64_t fileSize) noexcept {
    constexpr std::uint64_t kMaxSizeT =
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max());
    if (size == 0u || minOffset > fileSize || fileSize > kMaxSizeT) return false;
    if (offset < minOffset) return false;
    if (size > fileSize) return false;
    return offset <= fileSize - size;
}

EvaluatedStexMip evaluateStexMip(const StexMipEntry& entry,
                                 const StexFormatInfo& fmt,
                                 std::uint64_t minPayloadOffset,
                                 std::uint64_t payloadLimitBytes) noexcept {
    EvaluatedStexMip eval{};
    constexpr std::uint64_t kMaxSizeT =
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max());
    if (entry.width > 0u && entry.height > 0u &&
        entry.width <= kMaxTextureUploadDimension &&
        entry.height <= kMaxTextureUploadDimension) {
        const std::uint64_t pixelCount64 =
            static_cast<std::uint64_t>(entry.width) * static_cast<std::uint64_t>(entry.height);
        eval.dimensionsValid = pixelCount64 <= kMaxSizeT / 4u;
    }
    if (!eval.dimensionsValid) {
        return eval;
    }

    const std::uint64_t minRowStride =
        static_cast<std::uint64_t>(entry.width) *
        static_cast<std::uint64_t>(fmt.colorBytesPerPixel);
    eval.rowStrideValid = static_cast<std::uint64_t>(entry.rowStride) >= minRowStride;
    if (eval.rowStrideValid) {
        eval.colorByteSize =
            static_cast<std::uint64_t>(entry.height) *
            static_cast<std::uint64_t>(entry.rowStride);
        eval.colorSpanValid = spanFitsInPostTable(
            entry.colorOffset, eval.colorByteSize, minPayloadOffset, payloadLimitBytes);
    }

    if (fmt.hasAlpha) {
        eval.alphaByteSize =
            static_cast<std::uint64_t>(entry.width) *
            static_cast<std::uint64_t>(entry.height);
        eval.alphaSpanValid = spanFitsInPostTable(
            entry.alphaOffset, eval.alphaByteSize, minPayloadOffset, payloadLimitBytes);
        if (eval.colorSpanValid && eval.alphaSpanValid) {
            eval.colorAlphaOverlap = spansOverlap(
                entry.colorOffset, eval.colorByteSize,
                entry.alphaOffset, eval.alphaByteSize);
        }
    } else {
        eval.alphaSpanValid = true;
    }
    return eval;
}

bool computeTightRgbaMetrics(std::uint32_t width,
                             std::uint32_t height,
                             std::uint32_t& outRowPitch,
                             std::uint32_t& outSlicePitch) noexcept {
    if (width == 0u || height == 0u ||
        width > kMaxTextureUploadDimension ||
        height > kMaxTextureUploadDimension) {
        return false;
    }
    constexpr std::uint64_t kMaxU32 =
        static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max());
    constexpr std::uint64_t kMaxSizeT =
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max());
    const std::uint64_t rowPitch64 = static_cast<std::uint64_t>(width) * 4u;
    const std::uint64_t slicePitch64 = rowPitch64 * static_cast<std::uint64_t>(height);
    if (rowPitch64 > kMaxU32 || slicePitch64 > kMaxU32 || slicePitch64 > kMaxSizeT) {
        return false;
    }
    outRowPitch = static_cast<std::uint32_t>(rowPitch64);
    outSlicePitch = static_cast<std::uint32_t>(slicePitch64);
    return true;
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
    if (!isValidFormatAndAlpha(plan.sourceFormat, plan.alphaSemantics)) {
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

        std::uint32_t expectedRowPitch = 0u;
        std::uint32_t expectedSlicePitch = 0u;
        if (!computeTightRgbaMetrics(lvl.width, lvl.height, expectedRowPitch, expectedSlicePitch)) {
            return {TextureUploadError::InvalidPitchOrSize, levelIndex, expectedW, expectedH,
                    lvl.width, lvl.height};
        }
        if (lvl.rowPitch != expectedRowPitch ||
            lvl.slicePitch != expectedSlicePitch ||
            lvl.rgba.size() != static_cast<std::size_t>(expectedSlicePitch)) {
            return {TextureUploadError::InvalidPitchOrSize, levelIndex, expectedW, expectedH,
                    lvl.width, lvl.height};
        }

        const std::uint64_t sliceBytes = static_cast<std::uint64_t>(expectedSlicePitch);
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
    if (texture.version != 1u) {
        return {TextureUploadError::InvalidSourceTexture, 0u, 0u, 0u, 0u, 0u};
    }

    StexFormatInfo fmt{};
    if (!tryValidateStexFormat(texture, fmt)) {
        return {TextureUploadError::InvalidFormat, 0u, 0u, 0u, 0u, 0u};
    }
    if (texture.width == 0u || texture.height == 0u ||
        texture.width > kMaxTextureUploadDimension ||
        texture.height > kMaxTextureUploadDimension) {
        return {TextureUploadError::InvalidDimensions, 0u, 0u, 0u,
                texture.width, texture.height};
    }
    if (texture.declaredLevels == 0u || texture.declaredLevels > kMaxStexLevels ||
        texture.mips.size() != texture.declaredLevels) {
        return {TextureUploadError::InvalidSourceTexture, 0u, 0u, 0u,
                texture.width, texture.height};
    }

    const std::size_t actualBytes = texture.rawBytes.size();
    if (texture.layout.fileSize != actualBytes ||
        texture.layout.headerPrefix.offset != kHeaderPrefixOffset ||
        texture.layout.headerPrefix.size != kHeaderPrefixBytes ||
        texture.layout.headerFlags.offset != kHeaderFlagsOffset ||
        texture.layout.headerFlags.size != kHeaderFlagsBytes) {
        return {TextureUploadError::InvalidSourceTexture, 0u, 0u, 0u,
                texture.width, texture.height};
    }
    if (texture.formatString.size() >
            std::numeric_limits<std::size_t>::max() - kMinDescriptorBaseOffset ||
        texture.layout.descriptorPayload.size != kDescriptorOpaqueBytes ||
        texture.layout.descriptorPayload.offset <
            kMinDescriptorBaseOffset + texture.formatString.size()) {
        return {TextureUploadError::InvalidSourceTexture, 0u, 0u, 0u,
                texture.width, texture.height};
    }
    if (texture.layout.descriptorPayload.offset > texture.layout.mipTableOffset ||
        (texture.layout.mipTableOffset - texture.layout.descriptorPayload.offset) <
            kDescriptorOpaqueBytes + 2u) {
        return {TextureUploadError::InvalidSourceTexture, 0u, 0u, 0u,
                texture.width, texture.height};
    }

    const std::size_t mipTableBytes = texture.mips.size() * kMipEntryBytes;
    if (texture.layout.mipTableOffset > texture.layout.mipTableEnd ||
        (texture.layout.mipTableEnd - texture.layout.mipTableOffset) != mipTableBytes ||
        texture.layout.mipTableEnd > actualBytes) {
        return {TextureUploadError::InvalidSourceTexture, 0u, 0u, 0u,
                texture.width, texture.height};
    }

    const std::uint32_t requestedCount =
        (policy == TextureMipPolicy::BaseOnly) ? 1u : texture.declaredLevels;
    const std::uint64_t minPayloadOffset = static_cast<std::uint64_t>(texture.layout.mipTableEnd);
    const std::uint64_t payloadLimitBytes = static_cast<std::uint64_t>(actualBytes);

    std::array<std::pair<std::size_t, std::size_t>, kMaxStexLevels * 2u> spans{};
    std::size_t spanCount = 0u;

    for (std::uint32_t i = 0u; i < requestedCount; ++i) {
        const auto& entry = texture.mips[i];
        if (entry.level != i) {
            return {TextureUploadError::InvalidMipIndex, i, 0u, 0u,
                    entry.width, entry.height};
        }
        const std::size_t expectedOpaqueOffset =
            texture.layout.mipTableOffset + static_cast<std::size_t>(i) * kMipEntryBytes +
            kMipEntryOpaqueOffset;
        if (entry.opaqueEntryBytes.offset != expectedOpaqueOffset ||
            entry.opaqueEntryBytes.size != kMipEntryOpaqueBytes) {
            return {TextureUploadError::InvalidSourceTexture, i, 0u, 0u,
                    entry.width, entry.height};
        }
        if (i == 0u && (entry.width != texture.width || entry.height != texture.height)) {
            return {TextureUploadError::InvalidMipDimensions, 0u, texture.width, texture.height,
                    entry.width, entry.height};
        }

        const EvaluatedStexMip eval =
            evaluateStexMip(entry, fmt, minPayloadOffset, payloadLimitBytes);
        if (!eval.matchesCachedFlags(entry)) {
            return {TextureUploadError::InvalidSourceTexture, i, 0u, 0u,
                    entry.width, entry.height};
        }
        if (!eval.dimensionsValid || !eval.rowStrideValid || !eval.colorSpanValid ||
            (fmt.hasAlpha && !eval.alphaSpanValid)) {
            return {TextureUploadError::MissingOrInvalidMipSpan, i, 0u, 0u,
                    entry.width, entry.height};
        }
        if (fmt.hasAlpha && eval.colorAlphaOverlap) {
            return {TextureUploadError::OverlappingMipSpans, i, 0u, 0u,
                    entry.width, entry.height};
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

        std::uint32_t expectedRowPitch = 0u;
        std::uint32_t expectedSlicePitch = 0u;
        if (!computeTightRgbaMetrics(entry.width, entry.height, expectedRowPitch, expectedSlicePitch)) {
            return {TextureUploadError::InvalidPitchOrSize, i, expectedW, expectedH,
                    entry.width, entry.height};
        }
        const std::uint64_t sliceBytes = static_cast<std::uint64_t>(expectedSlicePitch);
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
        std::uint32_t expectedRowPitch = 0u;
        std::uint32_t expectedSlicePitch = 0u;
        if (!computeTightRgbaMetrics(decoded.width, decoded.height,
                                     expectedRowPitch, expectedSlicePitch) ||
            decoded.rgbaRowPitch() != expectedRowPitch ||
            decoded.rgba.size() != static_cast<std::size_t>(expectedSlicePitch)) {
            return {TextureUploadError::InvalidPitchOrSize, i, decoded.width, decoded.height,
                    decoded.width, decoded.height};
        }

        TextureUploadLevel level{};
        level.level = decoded.levelIndex;
        level.width = decoded.width;
        level.height = decoded.height;
        level.rowPitch = expectedRowPitch;
        level.slicePitch = expectedSlicePitch;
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
