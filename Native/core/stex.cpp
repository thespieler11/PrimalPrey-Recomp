#include "core/stex.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace pp {
namespace {

constexpr std::uint32_t kMaxStexDimension = 4096u;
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

struct FormatSpec {
    StexFormat format = StexFormat::Rgb888;
    StexAlphaSemantics alphaSemantics = StexAlphaSemantics::Opaque;
    std::uint32_t colorBytesPerPixel = 3u;
    bool packed = false;
    bool hasAlpha = false;
};

struct EvaluatedMipEntry {
    std::uint64_t colorByteSize = 0;
    std::uint64_t alphaByteSize = 0;
    bool dimensionsValid = false;
    bool rowStrideValid = false;
    bool colorSpanValid = false;
    bool alphaSpanValid = false;
    bool colorAlphaOverlap = false;

    bool canDecode(bool hasAlphaMask) const noexcept {
        return dimensionsValid && rowStrideValid && colorSpanValid &&
               (!hasAlphaMask || (alphaSpanValid && !colorAlphaOverlap));
    }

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

std::uint8_t expand5To8(std::uint32_t c5) noexcept {
    return static_cast<std::uint8_t>((c5 * 255u) / 31u);
}

bool tryParseFormatString(const std::string& formatString, FormatSpec& out) noexcept {
    if (formatString == "888") {
        out = {StexFormat::Rgb888, StexAlphaSemantics::Opaque, 3u, false, false};
        return true;
    }
    if (formatString == "8888") {
        out = {StexFormat::Rgba8888, StexAlphaSemantics::MaskByte8888, 3u, false, true};
        return true;
    }
    if (formatString == "555") {
        out = {StexFormat::Rgb555, StexAlphaSemantics::Opaque, 2u, true, false};
        return true;
    }
    if (formatString == "5551") {
        out = {StexFormat::Rgba5551, StexAlphaSemantics::MaskByte5551, 2u, true, true};
        return true;
    }
    return false;
}

bool tryValidateTextureFormat(const StexTexture& tex, FormatSpec& out) noexcept {
    if (!tryParseFormatString(tex.formatString, out)) return false;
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

EvaluatedMipEntry evaluateMipEntry(const StexMipEntry& entry,
                                   const FormatSpec& fmt,
                                   std::uint64_t minPayloadOffset,
                                   std::uint64_t payloadLimitBytes) noexcept {
    EvaluatedMipEntry eval{};
    constexpr std::uint64_t kMaxSizeT =
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max());
    if (entry.width > 0u && entry.height > 0u &&
        entry.width <= kMaxStexDimension && entry.height <= kMaxStexDimension) {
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

void validateTextureEnvelope(const StexTexture& tex, FormatSpec& outFmt) {
    require(tex.version == 1u, "unknown STEX version");
    require(tryValidateTextureFormat(tex, outFmt), "STEX format metadata inconsistent");
    require(tex.width > 0u && tex.height > 0u &&
                tex.width <= kMaxStexDimension && tex.height <= kMaxStexDimension &&
                tex.declaredLevels > 0u && tex.declaredLevels <= kMaxStexLevels,
            "STEX texture bounds");
    require(tex.mips.size() == tex.declaredLevels, "STEX mip table count mismatch");

    const std::size_t actualBytes = tex.rawBytes.size();
    require(tex.layout.fileSize == actualBytes, "STEX raw byte size mismatch");
    require(tex.layout.headerPrefix.offset == kHeaderPrefixOffset &&
                tex.layout.headerPrefix.size == kHeaderPrefixBytes,
            "STEX header prefix span invalid");
    require(tex.layout.headerFlags.offset == kHeaderFlagsOffset &&
                tex.layout.headerFlags.size == kHeaderFlagsBytes,
            "STEX header flags span invalid");
    require(tex.layout.descriptorPayload.size == kDescriptorOpaqueBytes &&
                tex.layout.descriptorPayload.offset >=
                    kMinDescriptorBaseOffset + tex.formatString.size(),
            "STEX descriptor payload span invalid");
    require(tex.layout.descriptorPayload.offset <= tex.layout.mipTableOffset &&
                (tex.layout.mipTableOffset - tex.layout.descriptorPayload.offset) >=
                    kDescriptorOpaqueBytes + 2u,
            "STEX mip table offset invalid");

    const std::size_t mipTableBytes = tex.mips.size() * kMipEntryBytes;
    require(tex.layout.mipTableOffset <= tex.layout.mipTableEnd &&
                (tex.layout.mipTableEnd - tex.layout.mipTableOffset) == mipTableBytes &&
                tex.layout.mipTableEnd <= actualBytes,
            "STEX mip table span invalid");
}

void validateMipEntryEnvelope(const StexTexture& tex,
                              const StexMipEntry& entry,
                              std::size_t levelIndex) {
    require(entry.level == levelIndex, "STEX mip level index mismatch");
    const std::size_t expectedOpaqueOffset =
        tex.layout.mipTableOffset + levelIndex * kMipEntryBytes + kMipEntryOpaqueOffset;
    require(entry.opaqueEntryBytes.offset == expectedOpaqueOffset &&
                entry.opaqueEntryBytes.size == kMipEntryOpaqueBytes,
            "STEX mip opaque span mismatch");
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
    require(version == 1u, "unknown STEX version");

    layout.headerPrefix = {r.pos, 8u};
    r.take(8u);

    width = r.dword();
    height = r.dword();
    declaredLevels = r.dword();
    require(width > 0u && height > 0u && declaredLevels > 0u &&
                width <= kMaxStexDimension && height <= kMaxStexDimension &&
                declaredLevels <= kMaxStexLevels,
            "STEX texture bounds");

    layout.headerFlags = {r.pos, 4u};
    r.take(4u);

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
    FormatSpec fmt{};
    require(tryParseFormatString(formatString, fmt), "unsupported STEX pixel format");
    format = fmt.format;
    alphaSemantics = fmt.alphaSemantics;

    const auto descriptorWidth = r.dword();
    const auto descriptorHeight = r.dword();
    require(descriptorWidth == width && descriptorHeight == height,
            "STEX descriptor size mismatch");

    layout.descriptorPayload = {r.pos, kDescriptorOpaqueBytes};
    r.take(kDescriptorOpaqueBytes);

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
    const std::size_t mipTableBytes = static_cast<std::size_t>(declaredLevels) * kMipEntryBytes;
    require(mipTableBytes <= r.bytes.size() - r.pos, "truncated STEX mip table");
    layout.mipTableEnd = layout.mipTableOffset + mipTableBytes;

    const std::uint64_t minPayloadOffset = static_cast<std::uint64_t>(layout.mipTableEnd);
    const std::uint64_t totalFileSize = static_cast<std::uint64_t>(layout.fileSize);

    mips.reserve(declaredLevels);
    for (std::uint32_t level = 0; level < declaredLevels; ++level) {
        StexMipEntry entry{};
        entry.level = level;
        entry.width = r.dword();
        entry.height = r.dword();
        entry.rowStride = r.dword();
        entry.opaqueEntryBytes = {r.pos, kMipEntryOpaqueBytes};
        r.take(kMipEntryOpaqueBytes);
        entry.colorOffset = r.dword();
        entry.alphaOffset = r.dword();

        const EvaluatedMipEntry eval =
            evaluateMipEntry(entry, fmt, minPayloadOffset, totalFileSize);
        entry.colorByteSize = eval.colorByteSize;
        entry.alphaByteSize = eval.alphaByteSize;
        entry.dimensionsValid = eval.dimensionsValid;
        entry.rowStrideValid = eval.rowStrideValid;
        entry.colorSpanValid = eval.colorSpanValid;
        entry.alphaSpanValid = eval.alphaSpanValid;
        entry.colorAlphaOverlap = eval.colorAlphaOverlap;
        mips.push_back(entry);
    }

    const auto& base = mips[0];
    require(base.width == width && base.height == height, "STEX base mip dimension mismatch");
    require(base.dimensionsValid, "STEX base mip dimensions");
    require(base.rowStrideValid, "STEX base mip row stride");
    require(base.colorSpanValid, "STEX base mip color span");
    if (fmt.hasAlpha) {
        require(base.alphaSpanValid, "STEX base mip alpha span");
        require(!base.colorAlphaOverlap, "STEX base mip overlapping color and alpha spans");
    }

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
    FormatSpec fmt{};
    validateTextureEnvelope(*this, fmt);
    require(levelIndex < mips.size(), "STEX mip level out of range");

    const auto& entry = mips[levelIndex];
    validateMipEntryEnvelope(*this, entry, levelIndex);
    if (levelIndex == 0u) {
        require(entry.width == width && entry.height == height, "STEX base mip dimension mismatch");
    }

    const EvaluatedMipEntry eval = evaluateMipEntry(
        entry, fmt,
        static_cast<std::uint64_t>(layout.mipTableEnd),
        static_cast<std::uint64_t>(rawBytes.size()));
    require(eval.dimensionsValid, "STEX mip dimensions invalid");
    require(eval.rowStrideValid, "STEX mip row stride invalid");
    require(eval.colorSpanValid, "STEX mip color span invalid");
    if (fmt.hasAlpha) {
        require(eval.alphaSpanValid, "STEX mip alpha span invalid");
        require(!eval.colorAlphaOverlap, "STEX mip overlapping color and alpha spans");
    }
    require(eval.matchesCachedFlags(entry), "STEX mip cached validation metadata mismatch");

    const bool hasAlpha = fmt.hasAlpha;
    const bool packed = fmt.packed;
    const std::uint64_t pixelCount64 =
        static_cast<std::uint64_t>(entry.width) * static_cast<std::uint64_t>(entry.height);
    constexpr std::uint64_t kMaxSizeT =
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max());
    require(pixelCount64 <= kMaxSizeT / 4u, "STEX mip output buffer overflow");
    const std::size_t pixelCount = static_cast<std::size_t>(pixelCount64);

    StexImage image{};
    image.width = entry.width;
    image.height = entry.height;
    image.levelIndex = entry.level;
    image.format = fmt.format;
    image.alphaSemantics = fmt.alphaSemantics;
    image.rgba.resize(pixelCount * 4u);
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
    FormatSpec fmt{};
    validateTextureEnvelope(*this, fmt);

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
        require(spanFitsInPostTable(offset, size, minPayloadOffset, payloadLimitBytes),
                "STEX coverage span out of bounds");
        const auto start = static_cast<std::size_t>(offset);
        const auto end = start + static_cast<std::size_t>(size);
        out.emplace_back(start, end);
    };

    const auto& baseEntry = mips[0];
    validateMipEntryEnvelope(*this, baseEntry, 0u);
    require(baseEntry.width == width && baseEntry.height == height,
            "STEX base mip dimension mismatch");
    const EvaluatedMipEntry baseEval =
        evaluateMipEntry(baseEntry, fmt, minPayloadOffset, payloadLimitBytes);
    require(baseEval.canDecode(hasAlpha), "STEX base mip invalid");
    require(baseEval.matchesCachedFlags(baseEntry), "STEX base mip cached validation metadata mismatch");

    appendSpan(baseSpans, baseEntry.colorOffset, baseEval.colorByteSize);
    appendSpan(allSpans, baseEntry.colorOffset, baseEval.colorByteSize);
    if (hasAlpha) {
        appendSpan(baseSpans, baseEntry.alphaOffset, baseEval.alphaByteSize);
        appendSpan(allSpans, baseEntry.alphaOffset, baseEval.alphaByteSize);
    }

    for (std::size_t i = 1; i < mips.size(); ++i) {
        const auto& entry = mips[i];
        validateMipEntryEnvelope(*this, entry, i);
        const EvaluatedMipEntry eval =
            evaluateMipEntry(entry, fmt, minPayloadOffset, payloadLimitBytes);
        require(eval.matchesCachedFlags(entry), "STEX mip cached validation metadata mismatch");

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
    require(pixelCount64 <= static_cast<std::uint64_t>(kMaxStexDimension) * kMaxStexDimension &&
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
