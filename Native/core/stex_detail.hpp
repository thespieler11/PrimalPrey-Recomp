#pragma once
#include "core/stex.hpp"
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

namespace pp::stex_detail {

inline constexpr std::uint32_t kStexVersion = 1u;
inline constexpr std::uint32_t kMaxStexDimension = 4096u;
inline constexpr std::uint32_t kMaxStexLevels = 16u;
inline constexpr std::size_t kHeaderPrefixOffset = 8u;
inline constexpr std::size_t kHeaderPrefixBytes = 8u;
inline constexpr std::size_t kHeaderFlagsOffset = 28u;
inline constexpr std::size_t kHeaderFlagsBytes = 4u;
inline constexpr std::size_t kMinDescriptorBaseOffset = 54u;
inline constexpr std::size_t kDescriptorOpaqueBytes = 1104u;
inline constexpr std::size_t kDescriptorTagCountBytes = 2u;
inline constexpr std::size_t kMipEntryBytes = 36u;
inline constexpr std::size_t kMipEntryOpaqueOffset = 12u;
inline constexpr std::size_t kMipEntryOpaqueBytes = 16u;

enum class RawValidationStatus : std::uint8_t {
    Ok,
    InvalidVersion,
    InvalidFormat,
    InvalidDimensions,
    InvalidDeclaredLevels,
    MipTableCountMismatch,
    RawByteSizeMismatch,
    HeaderPrefixSpanInvalid,
    HeaderFlagsSpanInvalid,
    DescriptorPayloadSpanInvalid,
    MipTableOffsetInvalid,
    MipTableSpanInvalid,
    MipLevelIndexMismatch,
    MipOpaqueSpanMismatch,
    BaseMipDimensionMismatch,
    MipCachedMetadataMismatch,
    MipDimensionsInvalid,
    MipRowStrideInvalid,
    MipColorSpanInvalid,
    MipAlphaSpanInvalid,
    MipColorAlphaOverlap,
};

struct FormatSpec {
    StexFormat format = StexFormat::Rgb888;
    StexAlphaSemantics alphaSemantics = StexAlphaSemantics::Opaque;
    std::uint32_t colorBytesPerPixel = 3u;
    bool packed = false;
    bool hasAlpha = false;
};

struct RgbaBufferMetrics {
    std::uint32_t rowBytes = 0;
    std::uint32_t totalBytes = 0;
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

inline bool tryDescribeFormat(StexFormat format, FormatSpec& out) noexcept {
    switch (format) {
        case StexFormat::Rgb888:
            out = {StexFormat::Rgb888, StexAlphaSemantics::Opaque, 3u, false, false};
            return true;
        case StexFormat::Rgba8888:
            out = {StexFormat::Rgba8888, StexAlphaSemantics::MaskByte8888, 3u, false, true};
            return true;
        case StexFormat::Rgb555:
            out = {StexFormat::Rgb555, StexAlphaSemantics::Opaque, 2u, true, false};
            return true;
        case StexFormat::Rgba5551:
            out = {StexFormat::Rgba5551, StexAlphaSemantics::MaskByte5551, 2u, true, true};
            return true;
    }
    return false;
}

inline bool isValidFormatAndAlpha(StexFormat format, StexAlphaSemantics alphaSemantics) noexcept {
    FormatSpec spec{};
    return tryDescribeFormat(format, spec) && spec.alphaSemantics == alphaSemantics;
}

inline bool tryParseFormatString(const std::string& formatString, FormatSpec& out) noexcept {
    if (formatString == "888") return tryDescribeFormat(StexFormat::Rgb888, out);
    if (formatString == "8888") return tryDescribeFormat(StexFormat::Rgba8888, out);
    if (formatString == "555") return tryDescribeFormat(StexFormat::Rgb555, out);
    if (formatString == "5551") return tryDescribeFormat(StexFormat::Rgba5551, out);
    return false;
}

inline bool tryValidateTextureFormat(const StexTexture& tex, FormatSpec& out) noexcept {
    return tryParseFormatString(tex.formatString, out) &&
           tex.format == out.format &&
           tex.alphaSemantics == out.alphaSemantics;
}

inline bool tryComputeRgbaBufferMetrics(std::uint32_t width,
                                        std::uint32_t height,
                                        std::uint32_t maxDimension,
                                        RgbaBufferMetrics& out) noexcept {
    if (width == 0u || height == 0u || width > maxDimension || height > maxDimension) {
        return false;
    }
    constexpr std::uint64_t kMaxU32 =
        static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max());
    constexpr std::uint64_t kMaxSizeT =
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max());
    const std::uint64_t rowBytes64 = static_cast<std::uint64_t>(width) * 4u;
    const std::uint64_t totalBytes64 = rowBytes64 * static_cast<std::uint64_t>(height);
    if (rowBytes64 > kMaxU32 || totalBytes64 > kMaxU32 || totalBytes64 > kMaxSizeT) {
        return false;
    }
    out.rowBytes = static_cast<std::uint32_t>(rowBytes64);
    out.totalBytes = static_cast<std::uint32_t>(totalBytes64);
    return true;
}

inline bool spansOverlap(std::uint64_t aOffset, std::uint64_t aSize,
                         std::uint64_t bOffset, std::uint64_t bSize) noexcept {
    if (aSize == 0u || bSize == 0u) return false;
    if (aOffset < bOffset) {
        return (bOffset - aOffset) < aSize;
    }
    return (aOffset - bOffset) < bSize;
}

inline bool spanFitsInPostTable(std::uint64_t offset, std::uint64_t size,
                                std::uint64_t minOffset, std::uint64_t fileSize) noexcept {
    constexpr std::uint64_t kMaxSizeT =
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max());
    if (size == 0u || minOffset > fileSize || fileSize > kMaxSizeT) return false;
    if (offset < minOffset) return false;
    if (size > fileSize) return false;
    return offset <= fileSize - size;
}

inline EvaluatedMipEntry evaluateMipEntry(const StexMipEntry& entry,
                                          const FormatSpec& fmt,
                                          std::uint64_t minPayloadOffset,
                                          std::uint64_t payloadLimitBytes) noexcept {
    EvaluatedMipEntry eval{};
    RgbaBufferMetrics rgba{};
    eval.dimensionsValid =
        tryComputeRgbaBufferMetrics(entry.width, entry.height, kMaxStexDimension, rgba);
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

inline RawValidationStatus inspectTextureEnvelope(const StexTexture& tex,
                                                  FormatSpec& outFmt) noexcept {
    if (tex.version != kStexVersion) {
        return RawValidationStatus::InvalidVersion;
    }
    if (!tryValidateTextureFormat(tex, outFmt)) {
        return RawValidationStatus::InvalidFormat;
    }
    if (tex.width == 0u || tex.height == 0u ||
        tex.width > kMaxStexDimension || tex.height > kMaxStexDimension) {
        return RawValidationStatus::InvalidDimensions;
    }
    if (tex.declaredLevels == 0u || tex.declaredLevels > kMaxStexLevels) {
        return RawValidationStatus::InvalidDeclaredLevels;
    }
    if (tex.mips.size() != static_cast<std::size_t>(tex.declaredLevels)) {
        return RawValidationStatus::MipTableCountMismatch;
    }

    const std::size_t actualBytes = tex.rawBytes.size();
    if (tex.layout.fileSize != actualBytes) {
        return RawValidationStatus::RawByteSizeMismatch;
    }
    if (tex.layout.headerPrefix.offset != kHeaderPrefixOffset ||
        tex.layout.headerPrefix.size != kHeaderPrefixBytes) {
        return RawValidationStatus::HeaderPrefixSpanInvalid;
    }
    if (tex.layout.headerFlags.offset != kHeaderFlagsOffset ||
        tex.layout.headerFlags.size != kHeaderFlagsBytes) {
        return RawValidationStatus::HeaderFlagsSpanInvalid;
    }
    if (tex.formatString.size() >
            std::numeric_limits<std::size_t>::max() - kMinDescriptorBaseOffset ||
        tex.layout.descriptorPayload.size != kDescriptorOpaqueBytes ||
        tex.layout.descriptorPayload.offset <
            kMinDescriptorBaseOffset + tex.formatString.size()) {
        return RawValidationStatus::DescriptorPayloadSpanInvalid;
    }
    if (tex.layout.descriptorPayload.offset > tex.layout.mipTableOffset ||
        (tex.layout.mipTableOffset - tex.layout.descriptorPayload.offset) <
            kDescriptorOpaqueBytes + kDescriptorTagCountBytes) {
        return RawValidationStatus::MipTableOffsetInvalid;
    }

    const std::size_t mipTableBytes = tex.mips.size() * kMipEntryBytes;
    if (tex.layout.mipTableOffset > tex.layout.mipTableEnd ||
        (tex.layout.mipTableEnd - tex.layout.mipTableOffset) != mipTableBytes ||
        tex.layout.mipTableEnd > actualBytes) {
        return RawValidationStatus::MipTableSpanInvalid;
    }
    return RawValidationStatus::Ok;
}

inline RawValidationStatus inspectMipEntryMetadata(const StexTexture& tex,
                                                   const FormatSpec& fmt,
                                                   std::size_t levelIndex,
                                                   EvaluatedMipEntry& outEval) noexcept {
    if (levelIndex >= tex.mips.size()) {
        return RawValidationStatus::MipLevelIndexMismatch;
    }
    const StexMipEntry& entry = tex.mips[levelIndex];
    if (static_cast<std::size_t>(entry.level) != levelIndex) {
        return RawValidationStatus::MipLevelIndexMismatch;
    }
    const std::size_t expectedOpaqueOffset =
        tex.layout.mipTableOffset + levelIndex * kMipEntryBytes + kMipEntryOpaqueOffset;
    if (entry.opaqueEntryBytes.offset != expectedOpaqueOffset ||
        entry.opaqueEntryBytes.size != kMipEntryOpaqueBytes) {
        return RawValidationStatus::MipOpaqueSpanMismatch;
    }
    if (levelIndex == 0u && (entry.width != tex.width || entry.height != tex.height)) {
        return RawValidationStatus::BaseMipDimensionMismatch;
    }

    outEval = evaluateMipEntry(
        entry, fmt,
        static_cast<std::uint64_t>(tex.layout.mipTableEnd),
        static_cast<std::uint64_t>(tex.rawBytes.size()));
    if (!outEval.matchesCachedFlags(entry)) {
        return RawValidationStatus::MipCachedMetadataMismatch;
    }
    return RawValidationStatus::Ok;
}

inline RawValidationStatus inspectDecodableMipEval(const EvaluatedMipEntry& eval,
                                                   bool hasAlpha) noexcept {
    if (!eval.dimensionsValid) {
        return RawValidationStatus::MipDimensionsInvalid;
    }
    if (!eval.rowStrideValid) {
        return RawValidationStatus::MipRowStrideInvalid;
    }
    if (!eval.colorSpanValid) {
        return RawValidationStatus::MipColorSpanInvalid;
    }
    if (hasAlpha) {
        if (!eval.alphaSpanValid) {
            return RawValidationStatus::MipAlphaSpanInvalid;
        }
        if (eval.colorAlphaOverlap) {
            return RawValidationStatus::MipColorAlphaOverlap;
        }
    }
    return RawValidationStatus::Ok;
}

inline RawValidationStatus inspectDecodableMipEntry(const StexTexture& tex,
                                                    const FormatSpec& fmt,
                                                    std::size_t levelIndex,
                                                    EvaluatedMipEntry& outEval) noexcept {
    const RawValidationStatus metaStatus =
        inspectMipEntryMetadata(tex, fmt, levelIndex, outEval);
    if (metaStatus != RawValidationStatus::Ok) {
        return metaStatus;
    }
    return inspectDecodableMipEval(outEval, fmt.hasAlpha);
}

} // namespace pp::stex_detail
