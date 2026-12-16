#pragma once
#include "assets.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace pp {

enum class StexFormat : std::uint8_t {
    Rgb888,
    Rgba8888,
    Rgb555,
    Rgba5551,
};

enum class StexAlphaSemantics : std::uint8_t {
    Opaque,
    MaskByte8888,
    MaskByte5551,
};

struct StexByteSpan {
    std::size_t offset = 0;
    std::size_t size = 0;

    std::size_t end() const noexcept { return offset + size; }
    bool empty() const noexcept { return size == 0; }
};

struct StexRegion {
    StexByteSpan opaqueHeader{};
    std::uint16_t pointCount = 0;
    StexByteSpan opaquePoints{};
    std::vector<std::pair<std::string, std::string>> tags;
};

struct StexMipEntry {
    std::uint32_t level = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t rowStride = 0;
    StexByteSpan opaqueEntryBytes{};
    std::uint32_t colorOffset = 0;
    std::uint32_t alphaOffset = 0;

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
};

struct StexOpaqueLayout {
    StexByteSpan headerPrefix{};
    StexByteSpan headerFlags{};
    StexByteSpan descriptorPayload{};
    std::size_t mipTableOffset = 0;
    std::size_t mipTableEnd = 0;
    std::size_t fileSize = 0;
};

struct StexCoverageSummary {
    std::size_t postTableBytes = 0;
    std::size_t baseCoveredBytes = 0;
    std::size_t lowerMipCoveredBytes = 0;
    std::size_t interSpanGapBytes = 0;
    std::size_t trailingRemainderBytes = 0;
    std::uint32_t declaredLowerMips = 0;
    std::uint32_t validLowerMips = 0;
    std::uint32_t zeroOffsetLowerMips = 0;
    std::uint32_t colorOnlyLowerMips = 0;
    std::uint32_t invalidLowerMips = 0;
    std::uint32_t overlappingMipSpans = 0;
};

struct StexImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t levelIndex = 0;
    StexFormat format = StexFormat::Rgb888;
    StexAlphaSemantics alphaSemantics = StexAlphaSemantics::Opaque;
    std::vector<std::uint8_t> rgba;
    std::vector<std::uint8_t> alphaMask;
    std::vector<std::uint16_t> packedColor;
    std::size_t packedTopBitCount = 0;

    std::uint32_t rgbaRowPitch() const noexcept { return width * 4u; }
    bool hasAlphaMask() const noexcept { return alphaSemantics != StexAlphaSemantics::Opaque; }
};

struct StexTexture {
    std::uint32_t version = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t declaredLevels = 0;
    StexFormat format = StexFormat::Rgb888;
    StexAlphaSemantics alphaSemantics = StexAlphaSemantics::Opaque;
    std::string formatString;
    std::vector<std::pair<std::string, std::string>> headerTags;
    std::vector<StexRegion> regions;
    std::vector<std::pair<std::string, std::string>> descriptorTags;
    std::vector<StexMipEntry> mips;
    StexOpaqueLayout layout{};
    std::vector<std::uint8_t> rawBytes;

    explicit StexTexture(Reader& r);

    std::uint32_t colorBytesPerPixel() const noexcept;
    bool hasAlphaMask() const noexcept;
    bool isPacked() const noexcept;

    StexImage decodeLevel(std::size_t levelIndex) const;
    StexCoverageSummary summarizeCoverage() const;
};

Skin toViewerSkin(const StexImage& image);

} // namespace pp
