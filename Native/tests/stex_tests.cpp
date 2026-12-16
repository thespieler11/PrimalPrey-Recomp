#include "assets.hpp"
#include "core/stex.hpp"
#include "core/wave.hpp"
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;
using pp::Reader;
using pp::require;
using pp::Skin;
using pp::StexAlphaSemantics;
using pp::StexFormat;
using pp::StexImage;
using pp::StexTexture;

template <class Action>
void expectInvalid(Action action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("malformed STEX input accepted");
}

struct Bytes {
    std::vector<char> data;

    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xffu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xffu));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v & 0xffffu));
        u16(static_cast<std::uint16_t>((v >> 16u) & 0xffffu));
    }
    void putU32At(std::size_t offset, std::uint32_t v) {
        data.at(offset + 0u) = static_cast<char>(v & 0xffu);
        data.at(offset + 1u) = static_cast<char>((v >> 8u) & 0xffu);
        data.at(offset + 2u) = static_cast<char>((v >> 16u) & 0xffu);
        data.at(offset + 3u) = static_cast<char>((v >> 24u) & 0xffu);
    }
    void fill(std::size_t n, std::uint8_t value) {
        data.insert(data.end(), n, static_cast<char>(value));
    }
    void raw(const std::vector<std::uint8_t>& bytes) {
        for (std::uint8_t b : bytes) u8(b);
    }
    void ascii(const std::string& s) { data.insert(data.end(), s.begin(), s.end()); }
    void str(const std::string& s) {
        u16(static_cast<std::uint16_t>(s.size()));
        ascii(s);
    }
};

struct MipSpec {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t rowStride = 0;
    std::uint8_t opaqueFill = 0;
    std::vector<std::uint8_t> colorBytes;
    std::vector<std::uint8_t> alphaBytes;
    std::size_t gapBefore = 0;
    bool overrideColorOffset = false;
    std::uint32_t forcedColorOffset = 0;
    bool overrideAlphaOffset = false;
    std::uint32_t forcedAlphaOffset = 0;
};

struct FixtureOffsets {
    std::size_t secondMagic = 0;
    std::size_t formatField = 0;
    std::size_t descriptorDims = 0;
    std::size_t descriptorOpaque = 0;
    std::size_t mipTable = 0;
    std::size_t mipTableEnd = 0;
    std::size_t basePayloadEnd = 0;
};

struct RegionSpec {
    std::uint8_t headerByte = 0;
    std::uint16_t points = 0;
    std::uint8_t pointByte = 0;
    std::vector<std::pair<std::string, std::string>> tags;
};

std::pair<std::vector<char>, FixtureOffsets> buildStexFixture(
    const std::string& format,
    std::uint32_t headerW,
    std::uint32_t headerH,
    const std::vector<MipSpec>& mips,
    const std::vector<std::pair<std::string, std::string>>& headerTags = {},
    const std::vector<RegionSpec>& regions = {},
    const std::vector<std::pair<std::string, std::string>>& descriptorTags = {},
    std::size_t trailingBytes = 0,
    std::uint8_t headerPrefixByte = 0,
    std::uint8_t headerFlagsByte = 0,
    std::uint8_t descriptorOpaqueByte = 0) {
    Bytes b;
    FixtureOffsets off{};

    b.ascii("STEX");
    b.u32(1u);
    b.fill(8u, headerPrefixByte);
    b.u32(headerW);
    b.u32(headerH);
    b.u32(static_cast<std::uint32_t>(mips.size()));
    b.fill(4u, headerFlagsByte);
    b.u32(static_cast<std::uint32_t>(headerTags.size()));
    b.u32(static_cast<std::uint32_t>(regions.size()));
    off.secondMagic = b.data.size();
    b.ascii("STEX");

    for (const auto& [k, v] : headerTags) {
        b.str(k);
        b.str(v);
    }
    for (const auto& reg : regions) {
        b.fill(2u, reg.headerByte);
        b.u16(reg.points);
        b.u16(static_cast<std::uint16_t>(reg.tags.size()));
        b.fill(static_cast<std::size_t>(reg.points) * 8u, reg.pointByte);
        for (const auto& [k, v] : reg.tags) {
            b.str(k);
            b.str(v);
        }
    }

    off.formatField = b.data.size();
    b.str(format);
    off.descriptorDims = b.data.size();
    b.u32(headerW);
    b.u32(headerH);
    off.descriptorOpaque = b.data.size();
    b.fill(1104u, descriptorOpaqueByte);
    b.u16(static_cast<std::uint16_t>(descriptorTags.size()));
    for (const auto& [k, v] : descriptorTags) {
        b.str(k);
        b.str(v);
    }

    off.mipTable = b.data.size();
    for (const auto& mip : mips) {
        b.u32(mip.width);
        b.u32(mip.height);
        b.u32(mip.rowStride);
        b.fill(16u, mip.opaqueFill);
        b.u32(0u); // colorOffset patched below
        b.u32(0u); // alphaOffset patched below
    }
    off.mipTableEnd = b.data.size();

    for (std::size_t i = 0; i < mips.size(); ++i) {
        const auto& mip = mips[i];
        const std::size_t entryOffset = off.mipTable + i * 36u;
        b.fill(mip.gapBefore, 0xCCu);

        std::uint32_t colorOffset = mip.overrideColorOffset
            ? mip.forcedColorOffset
            : (mip.colorBytes.empty() ? 0u : static_cast<std::uint32_t>(b.data.size()));
        b.raw(mip.colorBytes);

        std::uint32_t alphaOffset = mip.overrideAlphaOffset
            ? mip.forcedAlphaOffset
            : (mip.alphaBytes.empty() ? 0u : static_cast<std::uint32_t>(b.data.size()));
        b.raw(mip.alphaBytes);

        b.putU32At(entryOffset + 28u, colorOffset);
        b.putU32At(entryOffset + 32u, alphaOffset);
        if (i == 0u) {
            off.basePayloadEnd = b.data.size();
        }
    }

    b.fill(trailingBytes, 0xEEu);
    return {std::move(b.data), off};
}

std::uint16_t pack555(std::uint32_t r5, std::uint32_t g5, std::uint32_t b5, bool topBit = false) {
    return static_cast<std::uint16_t>(
        ((topBit ? 1u : 0u) << 15u) | ((r5 & 31u) << 10u) | ((g5 & 31u) << 5u) | (b5 & 31u));
}

void pushU16LE(std::vector<std::uint8_t>& out, std::uint16_t word) {
    out.push_back(static_cast<std::uint8_t>(word & 0xffu));
    out.push_back(static_cast<std::uint8_t>((word >> 8u) & 0xffu));
}

void requireExactViewerMatch(const std::vector<char>& bytes, const StexImage& base) {
    Reader legacyReader(bytes);
    const Skin legacy = pp::texture(legacyReader);
    const Skin projected = pp::toViewerSkin(base);
    require(projected.w == legacy.w && projected.h == legacy.h, "viewer skin dimension mismatch");
    require(projected.pixels == legacy.pixels, "viewer skin pixel mismatch");
}

void testRgb888PixelOrder() {
    MipSpec base{};
    base.width = 3;
    base.height = 2;
    base.rowStride = 9;
    // File stores BGR per pixel across 2 rows of 3 pixels.
    base.colorBytes = {
        0x10, 0x20, 0x30,   0x40, 0x50, 0x60,   0x70, 0x80, 0x90,
        0xA1, 0xB2, 0xC3,   0x00, 0xFF, 0x7F,   0xFE, 0x01, 0x02,
    };

    const auto [bytes, off] = buildStexFixture("888", 3, 2, {base});
    (void)off;
    Reader r(bytes);
    const StexTexture tex(r);
    require(tex.format == StexFormat::Rgb888, "888 format");
    require(tex.alphaSemantics == StexAlphaSemantics::Opaque, "888 alpha semantics");
    require(tex.colorBytesPerPixel() == 3u && !tex.hasAlphaMask() && !tex.isPacked(), "888 props");

    const StexImage img = tex.decodeLevel(0);
    require(img.width == 3u && img.height == 2u && img.rgbaRowPitch() == 12u, "888 image shape");
    require(img.alphaMask.empty() && img.packedColor.empty(), "888 auxiliary buffers");

    const std::vector<std::uint8_t> expectedRgba = {
        0x30, 0x20, 0x10, 0xFF,   0x60, 0x50, 0x40, 0xFF,   0x90, 0x80, 0x70, 0xFF,
        0xC3, 0xB2, 0xA1, 0xFF,   0x7F, 0xFF, 0x00, 0xFF,   0x02, 0x01, 0xFE, 0xFF,
    };
    require(img.rgba == expectedRgba, "888 RGBA byte order");
    requireExactViewerMatch(bytes, img);

    const auto cov = tex.summarizeCoverage();
    require(cov.postTableBytes == 18u && cov.baseCoveredBytes == 18u &&
                cov.lowerMipCoveredBytes == 0u && cov.interSpanGapBytes == 0u &&
                cov.trailingRemainderBytes == 0u,
            "888 coverage");
}

void testPacked555EndpointsAndOrder() {
    MipSpec base{};
    base.width = 4;
    base.height = 2;
    base.rowStride = 8;

    const std::vector<std::uint16_t> words = {
        pack555(0, 0, 0, false),
        pack555(31, 0, 0, false),
        pack555(0, 31, 0, false),
        pack555(0, 0, 31, false),
        pack555(31, 31, 31, false),
        pack555(4, 15, 16, false),
        pack555(30, 1, 2, true),
        pack555(0, 0, 0, true),
    };
    for (std::uint16_t w : words) pushU16LE(base.colorBytes, w);

    const auto [bytes, off] = buildStexFixture("555", 4, 2, {base});
    (void)off;
    Reader r(bytes);
    const StexTexture tex(r);
    require(tex.format == StexFormat::Rgb555 && tex.isPacked() && !tex.hasAlphaMask(), "555 props");

    const StexImage img = tex.decodeLevel(0);
    require(img.packedColor == words, "555 raw packed words preserved");
    require(img.packedTopBitCount == 2u, "555 top bit count");
    require(img.alphaMask.empty(), "555 empty alpha mask");

    const std::vector<std::uint8_t> expectedRgba = {
        0,   0,   0,   255,
        255, 0,   0,   255,
        0,   255, 0,   255,
        0,   0,   255, 255,
        255, 255, 255, 255,
        32,  123, 131, 255,
        246, 8,   16,  255,
        0,   0,   0,   255,
    };
    require(img.rgba == expectedRgba, "555 expanded RGBA endpoints");
    requireExactViewerMatch(bytes, img);
}

void testIndependentAlphaMasks8888And5551() {
    const std::vector<std::uint8_t> maskValues = {0u, 1u, 127u, 128u, 254u, 255u};

    // 8888: non-black RGB retained under every mask value including 0, 1, 127.
    {
        MipSpec base{};
        base.width = 6;
        base.height = 1;
        base.rowStride = 18;
        base.colorBytes = {
            0x11, 0x22, 0x33,
            0x44, 0x55, 0x66,
            0x77, 0x88, 0x99,
            0xAA, 0xBB, 0xCC,
            0xDD, 0xEE, 0xFF,
            0x12, 0x34, 0x56,
        };
        base.alphaBytes = maskValues;

        const auto [bytes, off] = buildStexFixture("8888", 6, 1, {base});
        (void)off;
        Reader r(bytes);
        const StexTexture tex(r);
        require(tex.format == StexFormat::Rgba8888 &&
                    tex.alphaSemantics == StexAlphaSemantics::MaskByte8888,
                "8888 semantics");

        const StexImage img = tex.decodeLevel(0);
        require(img.alphaMask == maskValues, "8888 raw mask preserved");
        const std::vector<std::uint8_t> expectedRgba = {
            0x33, 0x22, 0x11, 0u,
            0x66, 0x55, 0x44, 1u,
            0x99, 0x88, 0x77, 127u,
            0xCC, 0xBB, 0xAA, 128u,
            0xFF, 0xEE, 0xDD, 254u,
            0x56, 0x34, 0x12, 255u,
        };
        require(img.rgba == expectedRgba, "8888 non-destructive RGBA");

        const Skin viewer = pp::toViewerSkin(img);
        require(viewer.pixels[0] == 0u && viewer.pixels[1] == 0u && viewer.pixels[2] == 0u,
                "8888 viewer cutoff below 128");
        require(viewer.pixels[3] == 0xFFCCBBAAu && viewer.pixels[4] == 0xFFFFEEDDu &&
                    viewer.pixels[5] == 0xFF563412u,
                "8888 viewer cutoff at and above 128");
        requireExactViewerMatch(bytes, img);
    }

    // 5551: full RGB, packed top bit, and full 8-bit mask preserved independently of < 1 cutoff.
    {
        MipSpec base{};
        base.width = 6;
        base.height = 1;
        base.rowStride = 12;
        const std::vector<std::uint16_t> words = {
            pack555(31, 16, 4, true),   // mask 0, bit15=1
            pack555(1, 31, 0, false),   // mask 1, bit15=0
            pack555(0, 15, 31, true),   // mask 127, bit15=1
            pack555(31, 31, 0, false),  // mask 128, bit15=0
            pack555(16, 16, 16, false), // mask 254, bit15=0
            pack555(31, 31, 31, false), // mask 255, bit15=0
        };
        for (std::uint16_t w : words) pushU16LE(base.colorBytes, w);
        base.alphaBytes = maskValues;

        const auto [bytes, off] = buildStexFixture("5551", 6, 1, {base});
        (void)off;
        Reader r(bytes);
        const StexTexture tex(r);
        require(tex.format == StexFormat::Rgba5551 &&
                    tex.alphaSemantics == StexAlphaSemantics::MaskByte5551,
                "5551 semantics");

        const StexImage img = tex.decodeLevel(0);
        require(img.alphaMask == maskValues, "5551 raw mask preserved");
        require(img.packedColor == words && img.packedTopBitCount == 2u,
                "5551 packed words and top bit preserved independently");
        const std::vector<std::uint8_t> expectedRgba = {
            255, 131, 32,  0u,
            8,   255, 0,   1u,
            0,   123, 255, 127u,
            255, 255, 0,   128u,
            131, 131, 131, 254u,
            255, 255, 255, 255u,
        };
        require(img.rgba == expectedRgba, "5551 non-destructive RGBA");

        const Skin viewer = pp::toViewerSkin(img);
        require(viewer.pixels[0] == 0u, "5551 viewer cutoff at 0");
        require(viewer.pixels[1] != 0u && viewer.pixels[2] != 0u && viewer.pixels[3] != 0u &&
                    viewer.pixels[4] != 0u && viewer.pixels[5] != 0u,
                "5551 viewer cutoff nonzero");
        requireExactViewerMatch(bytes, img);
    }
}

void testMultipleMipsOpaqueOffsetsAndCoverage() {
    MipSpec m0{};
    m0.width = 4;
    m0.height = 2;
    m0.rowStride = 12;
    m0.opaqueFill = 0x11u;
    m0.colorBytes.resize(24u);
    for (std::size_t i = 0; i < 8u; ++i) {
        m0.colorBytes[i * 3u + 0u] = static_cast<std::uint8_t>(10u + i);
        m0.colorBytes[i * 3u + 1u] = static_cast<std::uint8_t>(40u + i);
        m0.colorBytes[i * 3u + 2u] = static_cast<std::uint8_t>(80u + i);
    }
    m0.alphaBytes = {0u, 1u, 64u, 127u, 128u, 192u, 254u, 255u};

    // Level 1 uses a padded row stride (8 bytes > 2 * 3 = 6 bytes) and a 5-byte gap before it.
    MipSpec m1{};
    m1.width = 2;
    m1.height = 1;
    m1.rowStride = 8;
    m1.opaqueFill = 0x22u;
    m1.gapBefore = 5u;
    m1.colorBytes = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0xDE, 0xAD};
    m1.alphaBytes = {127u, 128u};

    MipSpec m2{};
    m2.width = 1;
    m2.height = 1;
    m2.rowStride = 3;
    m2.opaqueFill = 0x33u;
    m2.colorBytes = {0xAA, 0xBB, 0xCC};
    m2.alphaBytes = {42u};

    RegionSpec region{};
    region.headerByte = 0x5Au;
    region.points = 2u;
    region.pointByte = 0x6Bu;
    region.tags = {{"rk", "rv"}};

    const auto [bytes, off] = buildStexFixture(
        "8888", 4, 2, {m0, m1, m2},
        {{"hk", "hv"}},
        {region},
        {{"dk", "dv"}},
        11u,
        0xA1u,
        0xB2u,
        0xC3u);

    Reader r(bytes);
    const StexTexture tex(r);
    require(tex.declaredLevels == 3u && tex.mips.size() == 3u, "mip count");
    require(tex.headerTags.size() == 1u && tex.headerTags[0].first == "hk" &&
                tex.headerTags[0].second == "hv",
            "header tag");
    require(tex.regions.size() == 1u && tex.regions[0].pointCount == 2u &&
                tex.regions[0].opaqueHeader.size == 2u &&
                tex.regions[0].opaquePoints.size == 16u &&
                tex.regions[0].tags.size() == 1u,
            "region metadata");
    require(tex.descriptorTags.size() == 1u && tex.descriptorTags[0].first == "dk",
            "descriptor tag");

    require(tex.layout.headerPrefix.offset == 8u && tex.layout.headerPrefix.size == 8u &&
                tex.rawBytes[tex.layout.headerPrefix.offset] == 0xA1u,
            "opaque header prefix offset");
    require(tex.layout.headerFlags.offset == 28u && tex.layout.headerFlags.size == 4u &&
                tex.rawBytes[tex.layout.headerFlags.offset] == 0xB2u,
            "opaque header flags offset");
    require(tex.layout.descriptorPayload.offset == off.descriptorOpaque &&
                tex.layout.descriptorPayload.size == 1104u &&
                tex.rawBytes[tex.layout.descriptorPayload.offset] == 0xC3u,
            "opaque descriptor offset");
    require(tex.mips[0].opaqueEntryBytes.size == 16u &&
                tex.rawBytes[tex.mips[0].opaqueEntryBytes.offset] == 0x11u &&
                tex.rawBytes[tex.mips[1].opaqueEntryBytes.offset] == 0x22u &&
                tex.rawBytes[tex.mips[2].opaqueEntryBytes.offset] == 0x33u,
            "opaque mip entry offsets");

    const StexImage lvl0 = tex.decodeLevel(0);
    requireExactViewerMatch(bytes, lvl0);

    const StexImage lvl1 = tex.decodeLevel(1);
    require(lvl1.width == 2u && lvl1.height == 1u && lvl1.levelIndex == 1u, "mip 1 shape");
    const std::vector<std::uint8_t> expectedLvl1 = {
        0x03, 0x02, 0x01, 127u,
        0x06, 0x05, 0x04, 128u,
    };
    require(lvl1.rgba == expectedLvl1, "mip 1 padded stride decode");

    const StexImage lvl2 = tex.decodeLevel(2);
    require(lvl2.width == 1u && lvl2.height == 1u && lvl2.levelIndex == 2u, "mip 2 shape");
    const std::vector<std::uint8_t> expectedLvl2 = {0xCC, 0xBB, 0xAA, 42u};
    require(lvl2.rgba == expectedLvl2, "mip 2 decode");

    expectInvalid([&] { (void)tex.decodeLevel(3); });

    const auto cov = tex.summarizeCoverage();
    require(cov.declaredLowerMips == 2u && cov.validLowerMips == 2u &&
                cov.zeroOffsetLowerMips == 0u && cov.colorOnlyLowerMips == 0u &&
                cov.invalidLowerMips == 0u && cov.overlappingMipSpans == 0u,
            "multi-mip counts");
    require(cov.baseCoveredBytes == 32u && cov.lowerMipCoveredBytes == 14u &&
                cov.interSpanGapBytes == 5u && cov.trailingRemainderBytes == 11u &&
                cov.baseCoveredBytes + cov.lowerMipCoveredBytes +
                    cov.interSpanGapBytes + cov.trailingRemainderBytes == cov.postTableBytes,
            "multi-mip coverage partition");

    // Unpopulated lower mip (zero offset) parses base cleanly but rejects decodeLevel(1).
    {
        MipSpec b0{};
        b0.width = 2;
        b0.height = 2;
        b0.rowStride = 4;
        for (int i = 0; i < 4; ++i) pushU16LE(b0.colorBytes, pack555(10, 20, 30));

        MipSpec b1{};
        b1.width = 1;
        b1.height = 1;
        b1.rowStride = 2;
        b1.overrideColorOffset = true;
        b1.forcedColorOffset = 0u;

        const auto [zbytes, zoff] = buildStexFixture("555", 2, 2, {b0, b1});
        (void)zoff;
        Reader zr(zbytes);
        const StexTexture ztex(zr);
        (void)ztex.decodeLevel(0);
        expectInvalid([&] { (void)ztex.decodeLevel(1); });
        const auto zcov = ztex.summarizeCoverage();
        require(zcov.declaredLowerMips == 1u && zcov.zeroOffsetLowerMips == 1u &&
                    zcov.validLowerMips == 0u,
                "zero-offset lower mip summary");
    }

    // Alpha-format lower mip with valid color span but zero alpha offset.
    {
        MipSpec b0{};
        b0.width = 2;
        b0.height = 2;
        b0.rowStride = 6;
        b0.colorBytes.assign(12u, 0x40u);
        b0.alphaBytes.assign(4u, 0xFFu);

        MipSpec b1{};
        b1.width = 1;
        b1.height = 1;
        b1.rowStride = 3;
        b1.colorBytes = {1u, 2u, 3u};
        b1.overrideAlphaOffset = true;
        b1.forcedAlphaOffset = 0u;

        const auto [cbytes, coff] = buildStexFixture("8888", 2, 2, {b0, b1});
        (void)coff;
        Reader cr(cbytes);
        const StexTexture ctex(cr);
        (void)ctex.decodeLevel(0);
        expectInvalid([&] { (void)ctex.decodeLevel(1); });
        const auto ccov = ctex.summarizeCoverage();
        require(ccov.colorOnlyLowerMips == 1u && ccov.validLowerMips == 0u,
                "color-only lower mip summary");
    }
}

void testMalformedInputs() {
    MipSpec base{};
    base.width = 2;
    base.height = 2;
    base.rowStride = 6;
    base.colorBytes.assign(12u, 0x2Au);
    base.alphaBytes.assign(4u, 0x80u);

    const auto [goodBytes, off] = buildStexFixture("8888", 2, 2, {base});

    const auto writeU32 = [](std::vector<char>& buf, std::size_t pos, std::uint32_t v) {
        buf.at(pos + 0u) = static_cast<char>(v & 0xffu);
        buf.at(pos + 1u) = static_cast<char>((v >> 8u) & 0xffu);
        buf.at(pos + 2u) = static_cast<char>((v >> 16u) & 0xffu);
        buf.at(pos + 3u) = static_cast<char>((v >> 24u) & 0xffu);
    };

    // Non-zero starting reader offset.
    {
        Reader r(goodBytes);
        r.pos = 1u;
        expectInvalid([&] { StexTexture t(r); });
    }
    // Wrong first magic, second magic, version.
    {
        auto bad = goodBytes;
        bad[0] = 'X';
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    {
        auto bad = goodBytes;
        bad[off.secondMagic] = 'X';
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    for (std::uint32_t badVer : {0u, 2u}) {
        auto bad = goodBytes;
        writeU32(bad, 4u, badVer);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    // Bad header dimensions and level counts.
    for (std::uint32_t badDim : {0u, 4097u}) {
        auto badW = goodBytes;
        writeU32(badW, 16u, badDim);
        Reader rw(badW);
        expectInvalid([&] { StexTexture t(rw); });

        auto badH = goodBytes;
        writeU32(badH, 20u, badDim);
        Reader rh(badH);
        expectInvalid([&] { StexTexture t(rh); });
    }
    for (std::uint32_t badLevels : {0u, 17u}) {
        auto bad = goodBytes;
        writeU32(bad, 24u, badLevels);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    // Huge tag and region counts rejected without excessive allocation.
    {
        auto bad = goodBytes;
        writeU32(bad, 32u, 0xFFFFFFFFu);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    {
        auto bad = goodBytes;
        writeU32(bad, 36u, 0xFFFFFFFFu);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    // Unsupported format strings.
    for (const std::string& fmt : {std::string("4444"), std::string(""), std::string("DXT1")}) {
        const auto [bad, boff] = buildStexFixture(fmt, 2, 2, {base});
        (void)boff;
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    // Descriptor width/height mismatch.
    {
        auto bad = goodBytes;
        writeU32(bad, off.descriptorDims, 3u);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    {
        auto bad = goodBytes;
        writeU32(bad, off.descriptorDims + 4u, 3u);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    // Base mip dimension mismatch.
    {
        auto bad = goodBytes;
        writeU32(bad, off.mipTable + 0u, 1u);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    {
        auto bad = goodBytes;
        writeU32(bad, off.mipTable + 4u, 1u);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    // Base mip malformed row strides.
    for (std::uint32_t badStride : {0u, 5u, 0xFFFFFFFFu}) {
        auto bad = goodBytes;
        writeU32(bad, off.mipTable + 8u, badStride);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    // Base mip malformed color offsets (inside header/table or past EOF).
    for (std::uint32_t badColorOff : {
             0u,
             static_cast<std::uint32_t>(off.mipTableEnd - 1u),
             static_cast<std::uint32_t>(goodBytes.size() - 11u),
             static_cast<std::uint32_t>(goodBytes.size()),
             0xFFFFFFFFu}) {
        auto bad = goodBytes;
        writeU32(bad, off.mipTable + 28u, badColorOff);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }
    // Base mip malformed alpha offsets (inside table, past EOF, overlapping color).
    for (std::uint32_t badAlphaOff : {
             0u,
             static_cast<std::uint32_t>(off.mipTableEnd - 1u),
             static_cast<std::uint32_t>(off.mipTableEnd),
             static_cast<std::uint32_t>(off.mipTableEnd + 11u),
             static_cast<std::uint32_t>(goodBytes.size() - 3u),
             0xFFFFFFFFu}) {
        auto bad = goodBytes;
        writeU32(bad, off.mipTable + 32u, badAlphaOff);
        Reader r(bad);
        expectInvalid([&] { StexTexture t(r); });
    }

    // Lower mip malformed dimensions, stride, offsets, and overlap rejected by decodeLevel(1).
    {
        MipSpec m1{};
        m1.width = 1;
        m1.height = 1;
        m1.rowStride = 3;
        m1.colorBytes = {1u, 2u, 3u};
        m1.alphaBytes = {4u};

        const auto [twoMipBytes, twoOff] = buildStexFixture("8888", 2, 2, {base, m1});
        const std::size_t m1Entry = twoOff.mipTable + 36u;

        const auto assertLevel1Rejected = [&](const std::vector<char>& mutated) {
            Reader r(mutated);
            const StexTexture t(r);
            (void)t.decodeLevel(0);
            expectInvalid([&] { (void)t.decodeLevel(1); });
        };

        // Zero width, oversize height, short stride, header offset, EOF overrun, overlapping alpha.
        {
            auto m = twoMipBytes;
            writeU32(m, m1Entry + 0u, 0u);
            assertLevel1Rejected(m);
        }
        {
            auto m = twoMipBytes;
            writeU32(m, m1Entry + 4u, 4097u);
            assertLevel1Rejected(m);
        }
        {
            auto m = twoMipBytes;
            writeU32(m, m1Entry + 8u, 2u);
            assertLevel1Rejected(m);
        }
        {
            auto m = twoMipBytes;
            writeU32(m, m1Entry + 28u, static_cast<std::uint32_t>(twoOff.mipTableEnd - 1u));
            assertLevel1Rejected(m);
        }
        {
            auto m = twoMipBytes;
            writeU32(m, m1Entry + 28u, static_cast<std::uint32_t>(twoMipBytes.size() - 2u));
            assertLevel1Rejected(m);
        }
        {
            auto m = twoMipBytes;
            const std::uint32_t m1ColorOff = static_cast<std::uint32_t>(twoOff.basePayloadEnd);
            writeU32(m, m1Entry + 32u, m1ColorOff + 2u);
            assertLevel1Rejected(m);
        }
    }

    // Every strict prefix up to basePayloadEnd must fail cleanly.
    for (std::size_t prefixLen = 0; prefixLen < off.basePayloadEnd; ++prefixLen) {
        Reader prefix(std::vector<char>(
            goodBytes.begin(),
            goodBytes.begin() + static_cast<std::ptrdiff_t>(prefixLen)));
        expectInvalid([&] { StexTexture t(prefix); });
    }
}

void runSyntheticTests() {
    testRgb888PixelOrder();
    testPacked555EndpointsAndOrder();
    testIndependentAlphaMasks8888And5551();
    testMultipleMipsOpaqueOffsetsAndCoverage();
    testMalformedInputs();
}

std::string lowerAscii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

fs::path stripTrailingSeparators(fs::path p) {
    auto s = p.native();
    const auto slash = static_cast<fs::path::value_type>('/');
    const auto colon = static_cast<fs::path::value_type>(':');
    while (s.size() > 1u && (s.back() == fs::path::preferred_separator || s.back() == slash)) {
        if (s.size() == 3u && s[1] == colon) break;
        s.pop_back();
    }
    return fs::path(s);
}

void runCorpusTest(const fs::path& rawRoot) {
    const fs::path root = stripTrailingSeparators(rawRoot);
    const auto rootStatus = fs::symlink_status(root);
    require(!fs::is_symlink(rootStatus), "STX corpus root symlink rejected");
    require(fs::is_directory(rootStatus), "STX corpus root is not a directory");

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto status = fs::symlink_status(entry.path());
        require(!fs::is_symlink(status), "STX corpus symlink entry rejected");
        require(fs::is_regular_file(status), "STX corpus non-regular entry rejected");
        require(lowerAscii(entry.path().extension().string()) == ".stx",
                "STX corpus non-stx entry rejected");
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    require(files.size() == 307u, "STX corpus expected exactly 307 .stx files");

    std::size_t count888 = 0;
    std::size_t count8888 = 0;
    std::size_t count555 = 0;
    std::size_t count5551 = 0;
    std::size_t exactBaseMatches = 0;

    std::size_t alphaFiles = 0;
    std::size_t alphaFilesWithZero = 0;
    std::size_t alphaFilesWithNonBinary = 0;
    std::size_t alphaFilesWithLowNonZero = 0;
    std::size_t alphaFilesWithHighNonFull = 0;
    std::uint64_t alphaPixelsZero = 0;
    std::uint64_t alphaPixels1To127 = 0;
    std::uint64_t alphaPixels128To254 = 0;
    std::uint64_t alphaPixels255 = 0;

    std::size_t packedFilesWithTopBit = 0;
    std::uint64_t packedPixelsWithTopBit = 0;

    std::size_t singleMipFiles = 0;
    std::size_t multiMipFiles = 0;
    std::uint32_t maxDeclaredLevels = 0;
    std::uint64_t totalDeclaredLowerMips = 0;
    std::uint64_t totalValidLowerMips = 0;
    std::uint64_t totalZeroOffsetLowerMips = 0;
    std::uint64_t totalColorOnlyLowerMips = 0;
    std::uint64_t totalInvalidLowerMips = 0;
    std::uint64_t totalOverlappingMipSpans = 0;

    std::uint64_t totalPostTableBytes = 0;
    std::uint64_t totalBaseCoveredBytes = 0;
    std::uint64_t totalLowerMipCoveredBytes = 0;
    std::uint64_t totalInterSpanGapBytes = 0;
    std::uint64_t totalTrailingRemainderBytes = 0;
    std::size_t filesWithInterSpanGap = 0;
    std::size_t filesWithTrailingRemainder = 0;
    std::size_t filesExactBaseCoverage = 0;
    std::size_t filesExactFullMipCoverage = 0;

    std::uint64_t totalHeaderTags = 0;
    std::uint64_t totalRegions = 0;
    std::uint64_t totalDescriptorTags = 0;

    for (const auto& path : files) {
        Reader fileReader(path);

        Reader legacyReader(fileReader.bytes);
        const Skin legacy = pp::texture(legacyReader);

        Reader stexReader(fileReader.bytes);
        const StexTexture tex(stexReader);
        const StexImage base = tex.decodeLevel(0);
        const Skin projected = pp::toViewerSkin(base);

        require(projected.w == legacy.w && projected.h == legacy.h,
                "STX corpus base dimension mismatch against texture()");
        require(projected.pixels == legacy.pixels,
                "STX corpus base pixel mismatch against texture()");
        ++exactBaseMatches;

        switch (tex.format) {
            case StexFormat::Rgb888: ++count888; break;
            case StexFormat::Rgba8888: ++count8888; break;
            case StexFormat::Rgb555: ++count555; break;
            case StexFormat::Rgba5551: ++count5551; break;
        }

        if (base.hasAlphaMask()) {
            ++alphaFiles;
            bool sawZero = false;
            bool sawLow = false;
            bool sawHigh = false;
            for (std::uint8_t a : base.alphaMask) {
                if (a == 0u) {
                    sawZero = true;
                    ++alphaPixelsZero;
                } else if (a < 128u) {
                    sawLow = true;
                    ++alphaPixels1To127;
                } else if (a < 255u) {
                    sawHigh = true;
                    ++alphaPixels128To254;
                } else {
                    ++alphaPixels255;
                }
            }
            if (sawZero) ++alphaFilesWithZero;
            if (sawLow) ++alphaFilesWithLowNonZero;
            if (sawHigh) ++alphaFilesWithHighNonFull;
            if (sawLow || sawHigh) ++alphaFilesWithNonBinary;
        }

        if (base.packedTopBitCount > 0u) {
            ++packedFilesWithTopBit;
            packedPixelsWithTopBit += static_cast<std::uint64_t>(base.packedTopBitCount);
        }

        if (tex.declaredLevels == 1u) {
            ++singleMipFiles;
        } else {
            ++multiMipFiles;
        }
        maxDeclaredLevels = std::max(maxDeclaredLevels, tex.declaredLevels);

        const auto cov = tex.summarizeCoverage();
        totalDeclaredLowerMips += cov.declaredLowerMips;
        totalValidLowerMips += cov.validLowerMips;
        totalZeroOffsetLowerMips += cov.zeroOffsetLowerMips;
        totalColorOnlyLowerMips += cov.colorOnlyLowerMips;
        totalInvalidLowerMips += cov.invalidLowerMips;
        totalOverlappingMipSpans += cov.overlappingMipSpans;

        totalPostTableBytes += cov.postTableBytes;
        totalBaseCoveredBytes += cov.baseCoveredBytes;
        totalLowerMipCoveredBytes += cov.lowerMipCoveredBytes;
        totalInterSpanGapBytes += cov.interSpanGapBytes;
        totalTrailingRemainderBytes += cov.trailingRemainderBytes;

        if (cov.interSpanGapBytes > 0u) ++filesWithInterSpanGap;
        if (cov.trailingRemainderBytes > 0u) ++filesWithTrailingRemainder;
        if (cov.baseCoveredBytes == cov.postTableBytes) ++filesExactBaseCoverage;
        if (cov.baseCoveredBytes + cov.lowerMipCoveredBytes == cov.postTableBytes) {
            ++filesExactFullMipCoverage;
        }

        totalHeaderTags += tex.headerTags.size();
        totalRegions += tex.regions.size();
        totalDescriptorTags += tex.descriptorTags.size();
    }

    require(exactBaseMatches == 307u, "STX corpus exact match count mismatch");

    std::cout
        << "stex_corpus files=" << files.size()
        << " exact_base_matches=" << exactBaseMatches << '\n'
        << "formats 888=" << count888
        << " 8888=" << count8888
        << " 555=" << count555
        << " 5551=" << count5551 << '\n'
        << "alpha_files=" << alphaFiles
        << " with_zero=" << alphaFilesWithZero
        << " with_nonbinary=" << alphaFilesWithNonBinary
        << " with_1_127=" << alphaFilesWithLowNonZero
        << " with_128_254=" << alphaFilesWithHighNonFull
        << " pixels_0=" << alphaPixelsZero
        << " pixels_1_127=" << alphaPixels1To127
        << " pixels_128_254=" << alphaPixels128To254
        << " pixels_255=" << alphaPixels255 << '\n'
        << "packed_top_bit files=" << packedFilesWithTopBit
        << " pixels=" << packedPixelsWithTopBit << '\n'
        << "mips single_level_files=" << singleMipFiles
        << " multi_level_files=" << multiMipFiles
        << " max_levels=" << maxDeclaredLevels
        << " declared_lower=" << totalDeclaredLowerMips
        << " valid_lower=" << totalValidLowerMips
        << " zero_offset_lower=" << totalZeroOffsetLowerMips
        << " color_only_lower=" << totalColorOnlyLowerMips
        << " invalid_lower=" << totalInvalidLowerMips
        << " overlapping_spans=" << totalOverlappingMipSpans << '\n'
        << "coverage post_table_bytes=" << totalPostTableBytes
        << " base_bytes=" << totalBaseCoveredBytes
        << " lower_mip_bytes=" << totalLowerMipCoveredBytes
        << " gap_bytes=" << totalInterSpanGapBytes
        << " trailing_bytes=" << totalTrailingRemainderBytes
        << " gap_files=" << filesWithInterSpanGap
        << " trailing_files=" << filesWithTrailingRemainder
        << " exact_base_files=" << filesExactBaseCoverage
        << " exact_full_mip_files=" << filesExactFullMipCoverage << '\n'
        << "metadata header_tags=" << totalHeaderTags
        << " regions=" << totalRegions
        << " descriptor_tags=" << totalDescriptorTags << '\n';
}

void testWaveHeaderCoexistence() {
    static_assert(!std::is_same_v<pp::ByteSpan, pp::StexByteSpan>,
                  "wave ByteSpan and STEX StexByteSpan must remain distinct types");
    const pp::ByteSpan waveSpan{4u, 8u};
    const pp::StexByteSpan stexSpan{12u, 16u};
    require(!waveSpan.empty() && waveSpan.offset == 4u && waveSpan.size == 8u,
            "wave ByteSpan fields");
    require(!stexSpan.empty() && stexSpan.offset == 12u && stexSpan.size == 16u &&
                stexSpan.end() == 28u,
            "STEX StexByteSpan fields");
}

void testOpaqueFormatIgnoresNonzeroAlphaOffset() {
    // Format 888 with a nonzero alphaOffset must remain opaque and ignore alphaOffset.
    {
        MipSpec base{};
        base.width = 2;
        base.height = 1;
        base.rowStride = 6;
        base.colorBytes = {0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u};
        base.overrideAlphaOffset = true;
        base.forcedAlphaOffset = 1234u;

        const auto [bytes, off] = buildStexFixture("888", 2, 1, {base}, {}, {}, {}, 4u);
        (void)off;
        Reader r(bytes);
        const StexTexture tex(r);
        require(!tex.hasAlphaMask() && tex.alphaSemantics == StexAlphaSemantics::Opaque,
                "888 remains opaque with nonzero alphaOffset");
        require(tex.mips[0].alphaOffset == 1234u && tex.mips[0].alphaByteSize == 0u,
                "888 preserves raw alphaOffset without treating it as an alpha plane");

        const StexImage img = tex.decodeLevel(0);
        require(img.alphaMask.empty(), "888 decode leaves alphaMask empty");
        const std::vector<std::uint8_t> expectedRgba = {
            0x33u, 0x22u, 0x11u, 255u,
            0x66u, 0x55u, 0x44u, 255u,
        };
        require(img.rgba == expectedRgba, "888 opaque RGBA values");

        const auto cov = tex.summarizeCoverage();
        require(cov.baseCoveredBytes == 6u && cov.trailingRemainderBytes == 4u,
                "888 coverage excludes alphaOffset");
    }

    // Format 555 with alphaOffset pointing to the color span must not fail overlap checks.
    {
        MipSpec base{};
        base.width = 2;
        base.height = 1;
        base.rowStride = 4;
        pushU16LE(base.colorBytes, pack555(31, 0, 0));
        pushU16LE(base.colorBytes, pack555(0, 31, 0));

        const auto [rawBytes, off] = buildStexFixture("555", 2, 1, {base});
        auto bytes = rawBytes;
        const std::uint32_t colorOff = static_cast<std::uint32_t>(off.mipTableEnd);
        bytes.at(off.mipTable + 32u) = static_cast<char>(colorOff & 0xffu);
        bytes.at(off.mipTable + 33u) = static_cast<char>((colorOff >> 8u) & 0xffu);
        bytes.at(off.mipTable + 34u) = static_cast<char>((colorOff >> 16u) & 0xffu);
        bytes.at(off.mipTable + 35u) = static_cast<char>((colorOff >> 24u) & 0xffu);

        Reader r(bytes);
        const StexTexture tex(r);
        require(!tex.hasAlphaMask() && !tex.mips[0].colorAlphaOverlap,
                "555 ignores alphaOffset overlap");
        const StexImage img = tex.decodeLevel(0);
        require(img.alphaMask.empty() && img.rgba[3] == 255u && img.rgba[7] == 255u,
                "555 opaque decode ignores alphaOffset");
    }
}

void testMutatedInMemoryMetadataAndStorageRejected() {
    MipSpec m0{};
    m0.width = 2;
    m0.height = 2;
    m0.rowStride = 6;
    m0.colorBytes.assign(12u, 0x3Au);
    m0.alphaBytes = {0u, 64u, 192u, 255u};

    MipSpec m1{};
    m1.width = 1;
    m1.height = 1;
    m1.rowStride = 3;
    m1.colorBytes = {0x10u, 0x20u, 0x30u};
    m1.alphaBytes = {0x80u};

    const auto [goodBytes, goodOff] = buildStexFixture("8888", 2, 2, {m0, m1});
    (void)goodOff;
    Reader goodReader(goodBytes);
    const StexTexture validTwoMip(goodReader);
    (void)validTwoMip.decodeLevel(0);
    (void)validTwoMip.decodeLevel(1);
    (void)validTwoMip.summarizeCoverage();

    MipSpec m1Zero{};
    m1Zero.width = 1;
    m1Zero.height = 1;
    m1Zero.rowStride = 3;
    m1Zero.overrideColorOffset = true;
    m1Zero.forcedColorOffset = 0u;
    m1Zero.overrideAlphaOffset = true;
    m1Zero.forcedAlphaOffset = 0u;
    const auto [zeroMipBytes, zeroMipOff] = buildStexFixture("8888", 2, 2, {m0, m1Zero});
    (void)zeroMipOff;
    Reader zeroMipReader(zeroMipBytes);
    const StexTexture validWithZeroLower(zeroMipReader);

    MipSpec base555{};
    base555.width = 2;
    base555.height = 1;
    base555.rowStride = 4;
    pushU16LE(base555.colorBytes, pack555(15, 15, 15));
    pushU16LE(base555.colorBytes, pack555(31, 31, 31));
    const auto [bytes555, off555] = buildStexFixture("555", 2, 1, {base555});
    (void)off555;
    Reader reader555(bytes555);
    const StexTexture valid555(reader555);

    const auto expectDecodeAndCoverageRejected = [](const StexTexture& mutated, std::size_t level) {
        expectInvalid([&] { (void)mutated.decodeLevel(level); });
        expectInvalid([&] { (void)mutated.summarizeCoverage(); });
    };

    // Mutated rawBytes storage and layout fileSize mismatches.
    {
        StexTexture mut = validTwoMip;
        mut.rawBytes.pop_back();
        expectDecodeAndCoverageRejected(mut, 0u);
        expectInvalid([&] { (void)mut.decodeLevel(1u); });
    }
    {
        StexTexture mut = validTwoMip;
        mut.rawBytes.clear();
        mut.layout.fileSize = 0u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.rawBytes.resize(mut.layout.mipTableEnd + 10u);
        mut.layout.fileSize = mut.rawBytes.size();
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.layout.fileSize = mut.rawBytes.size() + 64u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }

    // Mutated mip table bounds (including values that would underflow coverage math).
    {
        StexTexture mut = validTwoMip;
        mut.layout.mipTableEnd = mut.rawBytes.size() + 1u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.layout.mipTableEnd = 0u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.layout.mipTableOffset = 0u;
        mut.layout.mipTableEnd = mut.mips.size() * 36u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.layout.descriptorPayload.offset = 0u;
        mut.layout.mipTableOffset = 1106u;
        mut.layout.mipTableEnd = 1106u + mut.mips.size() * 36u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }

    // Mutated dimensions (zero, upper bound, 32-bit size_t overflow candidates, base mismatch).
    {
        StexTexture mut = validTwoMip;
        mut.width = 0u;
        mut.mips[0].width = 0u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.width = 4097u;
        mut.mips[0].width = 4097u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[1].height = 4097u;
        expectDecodeAndCoverageRejected(mut, 1u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[1].width = 0x40000001u;
        mut.mips[1].height = 4u;
        expectDecodeAndCoverageRejected(mut, 1u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[1].width = 0x10000u;
        mut.mips[1].height = 0x10000u;
        expectDecodeAndCoverageRejected(mut, 1u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.width = 1u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }

    // Mutated row stride with stale valid booleans.
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].rowStride = 5u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].rowStride = 0xFFFFFFFFu;
        expectDecodeAndCoverageRejected(mut, 0u);
    }

    // Mutated color/alpha offsets and overlap with stale valid booleans.
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].colorOffset = static_cast<std::uint32_t>(mut.layout.mipTableEnd - 1u);
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].colorOffset = static_cast<std::uint32_t>(mut.rawBytes.size() - 1u);
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].colorOffset = 0xFFFFFFFFu;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].alphaOffset = mut.mips[0].colorOffset;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].alphaOffset = static_cast<std::uint32_t>(mut.layout.mipTableEnd - 1u);
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].alphaOffset = static_cast<std::uint32_t>(mut.rawBytes.size());
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].colorOffset = static_cast<std::uint32_t>(mut.rawBytes.size());
        mut.mips[0].colorSpanValid = false;
        expectDecodeAndCoverageRejected(mut, 0u);
    }

    // Mutated format, formatString, and alphaSemantics.
    {
        StexTexture mut = validTwoMip;
        mut.format = StexFormat::Rgb555;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.alphaSemantics = StexAlphaSemantics::Opaque;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.alphaSemantics = StexAlphaSemantics::MaskByte5551;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.formatString = "555";
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.format = static_cast<StexFormat>(99u);
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.alphaSemantics = static_cast<StexAlphaSemantics>(99u);
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = valid555;
        mut.formatString = "5551";
        mut.format = StexFormat::Rgba5551;
        mut.alphaSemantics = StexAlphaSemantics::MaskByte5551;
        expectDecodeAndCoverageRejected(mut, 0u);
    }

    // Delta between cached mip flags/sizes and recomputed facts.
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].dimensionsValid = false;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].rowStrideValid = false;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].colorSpanValid = false;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].alphaSpanValid = false;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].colorAlphaOverlap = true;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].colorByteSize += 1u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].alphaByteSize += 1u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validWithZeroLower;
        mut.mips[1].colorSpanValid = true;
        mut.mips[1].alphaSpanValid = true;
        expectDecodeAndCoverageRejected(mut, 1u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.mips[0].level = 1u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.declaredLevels = 3u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
    {
        StexTexture mut = validTwoMip;
        mut.version = 2u;
        expectDecodeAndCoverageRejected(mut, 0u);
    }
}

void runPostReviewValidationTests() {
    testWaveHeaderCoexistence();
    testOpaqueFormatIgnoresNonzeroAlphaOffset();
    testMutatedInMemoryMetadataAndStorageRejected();
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            runSyntheticTests();
            runPostReviewValidationTests();
            return 0;
        }
        if (argc == 2) {
            runCorpusTest(fs::path(argv[1]));
            return 0;
        }
        throw std::runtime_error("usage: PreyStexTests [stx_corpus_dir]");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
