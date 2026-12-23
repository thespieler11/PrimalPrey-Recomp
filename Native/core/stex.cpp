#include "core/stex.hpp"
#include "core/stex_detail.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace pp {
namespace {

std::uint8_t expand5To8(std::uint32_t c5) noexcept {
    return static_cast<std::uint8_t>((c5 * 255u) / 31u);
}

const char* rawValidationMessage(stex_detail::RawValidationStatus status) noexcept {
    switch (status) {
        case stex_detail::RawValidationStatus::Ok:
            return "STEX valid";
        case stex_detail::RawValidationStatus::InvalidVersion:
            return "unknown STEX version";
        case stex_detail::RawValidationStatus::InvalidFormat:
            return "STEX format metadata inconsistent";
        case stex_detail::RawValidationStatus::InvalidDimensions:
        case stex_detail::RawValidationStatus::InvalidDeclaredLevels:
            return "STEX texture bounds";
        case stex_detail::RawValidationStatus::MipTableCountMismatch:
            return "STEX mip table count mismatch";
        case stex_detail::RawValidationStatus::RawByteSizeMismatch:
            return "STEX raw byte size mismatch";
        case stex_detail::RawValidationStatus::HeaderPrefixSpanInvalid:
            return "STEX header prefix span invalid";
        case stex_detail::RawValidationStatus::HeaderFlagsSpanInvalid:
            return "STEX header flags span invalid";
        case stex_detail::RawValidationStatus::DescriptorPayloadSpanInvalid:
            return "STEX descriptor payload span invalid";
        case stex_detail::RawValidationStatus::MipTableOffsetInvalid:
            return "STEX mip table offset invalid";
        case stex_detail::RawValidationStatus::MipTableSpanInvalid:
            return "STEX mip table span invalid";
        case stex_detail::RawValidationStatus::MipLevelIndexMismatch:
            return "STEX mip level index mismatch";
        case stex_detail::RawValidationStatus::MipOpaqueSpanMismatch:
            return "STEX mip opaque span mismatch";
        case stex_detail::RawValidationStatus::BaseMipDimensionMismatch:
            return "STEX base mip dimension mismatch";
        case stex_detail::RawValidationStatus::MipCachedMetadataMismatch:
            return "STEX mip cached validation metadata mismatch";
        case stex_detail::RawValidationStatus::MipDimensionsInvalid:
            return "STEX mip dimensions invalid";
        case stex_detail::RawValidationStatus::MipRowStrideInvalid:
            return "STEX mip row stride invalid";
        case stex_detail::RawValidationStatus::MipColorSpanInvalid:
            return "STEX mip color span invalid";
        case stex_detail::RawValidationStatus::MipAlphaSpanInvalid:
            return "STEX mip alpha span invalid";
        case stex_detail::RawValidationStatus::MipColorAlphaOverlap:
            return "STEX mip overlapping color and alpha spans";
    }
    return "STEX validation failed";
}

void requireRawStatus(stex_detail::RawValidationStatus status) {
    require(status == stex_detail::RawValidationStatus::Ok, rawValidationMessage(status));
}

std::pair<std::size_t, std::size_t> measureMergedSpans(
    std::vector<std::pair<std::size_t, std::size_t>> spans,
    std::uint32_t* overlapCount) {
    if (spans.empty()) return {0u, 0u};
    std::sort(spans.begin(), spans.end());
    std::size_t covered = 0;
    std::size_t curStart = spans[0].first;
    std::size_t curEnd = spans[0].second;
    for (std::size_t i = 1; i < spans.size(); ++i) {
        const auto [start, end] = spans[i];
        if (start < curEnd) {
            if (overlapCount) ++(*overlapCount);
            if (end > curEnd) curEnd = end;
        } else if (start == curEnd) {
            if (end > curEnd) curEnd = end;
        } else {
            covered += curEnd - curStart;
            curStart = start;
            curEnd = end;
        }
    }
    covered += curEnd - curStart;
    return {covered, curEnd};
}

} // namespace

StexTexture::StexTexture(Reader& r) {
    require(r.pos == 0, "STEX reader must start at offset 0");
    layout.fileSize = r.bytes.size();

    r.magic("STEX");
    version = r.dword();
    require(version == stex_detail::kStexVersion, "unknown STEX version");

    layout.headerPrefix = {r.pos, stex_detail::kHeaderPrefixBytes};
    r.take(stex_detail::kHeaderPrefixBytes);

    width = r.dword();
    height = r.dword();
    declaredLevels = r.dword();
    require(width > 0u && height > 0u && declaredLevels > 0u &&
                width <= stex_detail::kMaxStexDimension &&
                height <= stex_detail::kMaxStexDimension &&
                declaredLevels <= stex_detail::kMaxStexLevels,
            "STEX texture bounds");

    layout.headerFlags = {r.pos, stex_detail::kHeaderFlagsBytes};
    r.take(stex_detail::kHeaderFlagsBytes);

    const auto headerTagCount = r.dword();
    const auto regionCount = r.dword();
    r.magic("STEX");

    require(static_cast<std::uint64_t>(headerTagCount) * 4u <= r.bytes.size() - r.pos,
            "truncated STEX header tags");
    headerTags.reserve(headerTagCount);
    for (std::uint32_t i = 0; i < headerTagCount; ++i) {
        auto key = r.str();
        auto value = r.str();
        headerTags.emplace_back(std::move(key), std::move(value));
    }

    require(static_cast<std::uint64_t>(regionCount) * 6u <= r.bytes.size() - r.pos,
            "truncated STEX regions");
    regions.reserve(regionCount);
    for (std::uint32_t i = 0; i < regionCount; ++i) {
        StexRegion region{};
        region.opaqueHeader = {r.pos, 2u};
        r.take(2u);
        region.pointCount = static_cast<std::uint16_t>(r.word());
        const auto regionTagCount = static_cast<std::uint16_t>(r.word());
        const std::size_t pointsBytes = static_cast<std::size_t>(region.pointCount) * 8u;
        region.opaquePoints = {r.pos, pointsBytes};
        r.take(pointsBytes);
        require(static_cast<std::uint64_t>(regionTagCount) * 4u <= r.bytes.size() - r.pos,
                "truncated STEX region tags");
        region.tags.reserve(regionTagCount);
        for (std::uint16_t j = 0; j < regionTagCount; ++j) {
            auto key = r.str();
            auto value = r.str();
            region.tags.emplace_back(std::move(key), std::move(value));
        }
        regions.push_back(std::move(region));
    }

    formatString = r.str();
    stex_detail::FormatSpec fmt{};
    require(stex_detail::tryParseFormatString(formatString, fmt), "unsupported STEX pixel format");
    format = fmt.format;
    alphaSemantics = fmt.alphaSemantics;

    const auto descriptorWidth = r.dword();
    const auto descriptorHeight = r.dword();
    require(descriptorWidth == width && descriptorHeight == height,
            "STEX descriptor size mismatch");

    layout.descriptorPayload = {r.pos, stex_detail::kDescriptorOpaqueBytes};
    r.take(stex_detail::kDescriptorOpaqueBytes);

    const auto descriptorTagCount = static_cast<std::uint16_t>(r.word());
    require(static_cast<std::uint64_t>(descriptorTagCount) * 4u <= r.bytes.size() - r.pos,
            "truncated STEX descriptor tags");
    descriptorTags.reserve(descriptorTagCount);
    for (std::uint16_t i = 0; i < descriptorTagCount; ++i) {
        auto key = r.str();
        auto value = r.str();
        descriptorTags.emplace_back(std::move(key), std::move(value));
    }

    layout.mipTableOffset = r.pos;
    const std::size_t mipTableBytes =
        static_cast<std::size_t>(declaredLevels) * stex_detail::kMipEntryBytes;
    require(mipTableBytes <= r.bytes.size() - r.pos, "truncated STEX mip table");
    layout.mipTableEnd = layout.mipTableOffset + mipTableBytes;

    const std::uint64_t minPayloadOffset = static_cast<std::uint64_t>(layout.mipTableEnd);
    const std::uint64_t totalFileSize = static_cast<std::uint64_t>(layout.fileSize);

    stex_detail::EvaluatedMipEntry baseEval{};
    mips.reserve(declaredLevels);
    for (std::uint32_t level = 0; level < declaredLevels; ++level) {
        StexMipEntry entry{};
        entry.level = level;
        entry.width = r.dword();
        entry.height = r.dword();
        entry.rowStride = r.dword();
        entry.opaqueEntryBytes = {r.pos, stex_detail::kMipEntryOpaqueBytes};
        r.take(stex_detail::kMipEntryOpaqueBytes);
        entry.colorOffset = r.dword();
        entry.alphaOffset = r.dword();

        const stex_detail::EvaluatedMipEntry eval =
            stex_detail::evaluateMipEntry(entry, fmt, minPayloadOffset, totalFileSize);
        entry.colorByteSize = eval.colorByteSize;
        entry.alphaByteSize = eval.alphaByteSize;
        entry.dimensionsValid = eval.dimensionsValid;
        entry.rowStrideValid = eval.rowStrideValid;
        entry.colorSpanValid = eval.colorSpanValid;
        entry.alphaSpanValid = eval.alphaSpanValid;
        entry.colorAlphaOverlap = eval.colorAlphaOverlap;
        if (level == 0u) {
            baseEval = eval;
        }
        mips.push_back(entry);
    }

    const auto& base = mips[0];
    require(base.width == width && base.height == height, "STEX base mip dimension mismatch");
    requireRawStatus(stex_detail::inspectDecodableMipEval(baseEval, fmt.hasAlpha));

    rawBytes.resize(r.bytes.size());
    for (std::size_t i = 0; i < r.bytes.size(); ++i) {
        rawBytes[i] = static_cast<std::uint8_t>(static_cast<unsigned char>(r.bytes[i]));
    }
}

std::uint32_t StexTexture::colorBytesPerPixel() const noexcept {
    return isPacked() ? 2u : 3u;
}

bool StexTexture::hasAlphaMask() const noexcept {
    return alphaSemantics != StexAlphaSemantics::Opaque;
}

bool StexTexture::isPacked() const noexcept {
    return format == StexFormat::Rgb555 || format == StexFormat::Rgba5551;
}

StexImage StexTexture::decodeLevel(std::size_t levelIndex) const {
    stex_detail::FormatSpec fmt{};
    requireRawStatus(stex_detail::inspectTextureEnvelope(*this, fmt));
    require(levelIndex < mips.size(), "STEX mip level out of range");

    const auto& entry = mips[levelIndex];
    stex_detail::EvaluatedMipEntry eval{};
    requireRawStatus(stex_detail::inspectDecodableMipEntry(*this, fmt, levelIndex, eval));

    stex_detail::RgbaBufferMetrics rgbaMetrics{};
    require(stex_detail::tryComputeRgbaBufferMetrics(
                entry.width, entry.height, stex_detail::kMaxStexDimension, rgbaMetrics),
            "STEX mip output buffer overflow");

    const bool hasAlpha = fmt.hasAlpha;
    const bool packed = fmt.packed;
    const std::size_t pixelCount =
        static_cast<std::size_t>(entry.width) * static_cast<std::size_t>(entry.height);

    StexImage image{};
    image.width = entry.width;
    image.height = entry.height;
    image.levelIndex = entry.level;
    image.format = fmt.format;
    image.alphaSemantics = fmt.alphaSemantics;
    image.rgba.resize(static_cast<std::size_t>(rgbaMetrics.totalBytes));
    if (hasAlpha) {
        image.alphaMask.resize(pixelCount);
    }
    if (packed) {
        image.packedColor.resize(pixelCount);
    }

    for (std::uint32_t y = 0; y < entry.height; ++y) {
        const std::size_t colorRow =
            static_cast<std::size_t>(entry.colorOffset) +
            static_cast<std::size_t>(y) * static_cast<std::size_t>(entry.rowStride);
        const std::size_t alphaRow = hasAlpha
            ? static_cast<std::size_t>(entry.alphaOffset) +
                  static_cast<std::size_t>(y) * static_cast<std::size_t>(entry.width)
            : 0u;
        for (std::uint32_t x = 0; x < entry.width; ++x) {
            const std::size_t pixelIndex =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(entry.width) +
                static_cast<std::size_t>(x);
            std::uint8_t red = 0;
            std::uint8_t green = 0;
            std::uint8_t blue = 0;
            if (packed) {
                const std::size_t src = colorRow + static_cast<std::size_t>(x) * 2u;
                const std::uint16_t word = static_cast<std::uint16_t>(
                    static_cast<std::uint16_t>(rawBytes[src]) |
                    (static_cast<std::uint16_t>(rawBytes[src + 1u]) << 8u));
                image.packedColor[pixelIndex] = word;
                if ((word & 0x8000u) != 0u) {
                    ++image.packedTopBitCount;
                }
                red = expand5To8((word >> 10u) & 31u);
                green = expand5To8((word >> 5u) & 31u);
                blue = expand5To8(word & 31u);
            } else {
                const std::size_t src = colorRow + static_cast<std::size_t>(x) * 3u;
                blue = rawBytes[src + 0u];
                green = rawBytes[src + 1u];
                red = rawBytes[src + 2u];
            }
            std::uint8_t alpha = 255u;
            if (hasAlpha) {
                alpha = rawBytes[alphaRow + static_cast<std::size_t>(x)];
                image.alphaMask[pixelIndex] = alpha;
            }
            const std::size_t dst = pixelIndex * 4u;
            image.rgba[dst + 0u] = red;
            image.rgba[dst + 1u] = green;
            image.rgba[dst + 2u] = blue;
            image.rgba[dst + 3u] = alpha;
        }
    }
    return image;
}

StexCoverageSummary StexTexture::summarizeCoverage() const {
    stex_detail::FormatSpec fmt{};
    requireRawStatus(stex_detail::inspectTextureEnvelope(*this, fmt));

    const std::size_t fileBytes = rawBytes.size();
    const std::uint64_t minPayloadOffset = static_cast<std::uint64_t>(layout.mipTableEnd);
    const std::uint64_t payloadLimitBytes = static_cast<std::uint64_t>(fileBytes);

    StexCoverageSummary summary{};
    summary.postTableBytes =
        fileBytes >= layout.mipTableEnd ? (fileBytes - layout.mipTableEnd) : 0u;
    summary.declaredLowerMips = mips.size() > 1u
        ? static_cast<std::uint32_t>(mips.size() - 1u)
        : 0u;

    const bool hasAlpha = fmt.hasAlpha;
    std::vector<std::pair<std::size_t, std::size_t>> baseSpans;
    std::vector<std::pair<std::size_t, std::size_t>> allSpans;

    const auto appendSpan = [minPayloadOffset, payloadLimitBytes](
                                std::vector<std::pair<std::size_t, std::size_t>>& out,
                                std::uint32_t offset, std::uint64_t size) {
        require(stex_detail::spanFitsInPostTable(offset, size, minPayloadOffset, payloadLimitBytes),
                "STEX coverage span out of bounds");
        const auto start = static_cast<std::size_t>(offset);
        const auto end = start + static_cast<std::size_t>(size);
        out.emplace_back(start, end);
    };

    const auto& baseEntry = mips[0];
    stex_detail::EvaluatedMipEntry baseEval{};
    requireRawStatus(stex_detail::inspectDecodableMipEntry(*this, fmt, 0u, baseEval));

    appendSpan(baseSpans, baseEntry.colorOffset, baseEval.colorByteSize);
    appendSpan(allSpans, baseEntry.colorOffset, baseEval.colorByteSize);
    if (hasAlpha) {
        appendSpan(baseSpans, baseEntry.alphaOffset, baseEval.alphaByteSize);
        appendSpan(allSpans, baseEntry.alphaOffset, baseEval.alphaByteSize);
    }

    for (std::size_t i = 1; i < mips.size(); ++i) {
        const auto& entry = mips[i];
        stex_detail::EvaluatedMipEntry eval{};
        requireRawStatus(stex_detail::inspectMipEntryMetadata(*this, fmt, i, eval));

        if (eval.canDecode(hasAlpha)) {
            ++summary.validLowerMips;
            appendSpan(allSpans, entry.colorOffset, eval.colorByteSize);
            if (hasAlpha) {
                appendSpan(allSpans, entry.alphaOffset, eval.alphaByteSize);
            }
        } else if (entry.colorOffset == 0u && (!hasAlpha || entry.alphaOffset == 0u)) {
            ++summary.zeroOffsetLowerMips;
        } else if (hasAlpha && eval.colorSpanValid && !eval.alphaSpanValid) {
            ++summary.colorOnlyLowerMips;
        } else {
            ++summary.invalidLowerMips;
        }
    }

    const auto [baseCovered, baseMaxEnd] = measureMergedSpans(std::move(baseSpans), nullptr);
    (void)baseMaxEnd;
    const auto [totalCovered, allMaxEnd] =
        measureMergedSpans(std::move(allSpans), &summary.overlappingMipSpans);

    const std::size_t maxEnd =
        allMaxEnd < layout.mipTableEnd ? layout.mipTableEnd
                                       : (allMaxEnd > fileBytes ? fileBytes : allMaxEnd);
    summary.baseCoveredBytes = baseCovered;
    summary.lowerMipCoveredBytes = totalCovered >= baseCovered ? (totalCovered - baseCovered) : 0u;
    summary.trailingRemainderBytes = fileBytes >= maxEnd ? (fileBytes - maxEnd) : 0u;
    const std::size_t activeWindow = maxEnd >= layout.mipTableEnd ? (maxEnd - layout.mipTableEnd) : 0u;
    summary.interSpanGapBytes = activeWindow >= totalCovered ? (activeWindow - totalCovered) : 0u;
    return summary;
}

Skin toViewerSkin(const StexImage& image) {
    const std::uint64_t pixelCount64 =
        static_cast<std::uint64_t>(image.width) * static_cast<std::uint64_t>(image.height);
    require(pixelCount64 <= static_cast<std::uint64_t>(stex_detail::kMaxStexDimension) *
                                stex_detail::kMaxStexDimension &&
                pixelCount64 * 4u == static_cast<std::uint64_t>(image.rgba.size()),
            "STEX image buffer size mismatch");

    const std::size_t pixelCount = static_cast<std::size_t>(pixelCount64);
    Skin skin{image.width, image.height, {}};
    skin.pixels.reserve(pixelCount);

    for (std::size_t i = 0; i < pixelCount; ++i) {
        const std::size_t src = i * 4u;
        const unsigned r = image.rgba[src + 0u];
        const unsigned g = image.rgba[src + 1u];
        const unsigned b = image.rgba[src + 2u];
        const unsigned a = image.rgba[src + 3u];

        bool transparent = false;
        if (image.alphaSemantics == StexAlphaSemantics::MaskByte5551) {
            transparent = a < 1u;
        } else if (image.alphaSemantics == StexAlphaSemantics::MaskByte8888) {
            transparent = a < 128u;
        }
        const unsigned color = (r << 16u) | (g << 8u) | b;
        skin.pixels.push_back(transparent ? 0u : (0xff000000u | color));
    }
    return skin;
}

} // namespace pp
