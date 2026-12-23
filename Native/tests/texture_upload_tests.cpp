#include "assets.hpp"
#include "core/stex.hpp"
#include "core/texture_upload.hpp"
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;
using pp::Reader;
using pp::require;
using pp::StexAlphaSemantics;
using pp::StexFormat;
using pp::StexImage;
using pp::StexTexture;
using pp::TextureMipPolicy;
using pp::TextureUploadError;
using pp::TextureUploadException;
using pp::TextureUploadLevel;
using pp::TextureUploadPlan;
using pp::TextureUploadValidation;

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
    std::vector<std::uint8_t> colorBytes;
    std::vector<std::uint8_t> alphaBytes;
    bool overrideColorOffset = false;
    std::uint32_t forcedColorOffset = 0;
    bool overrideAlphaOffset = false;
    std::uint32_t forcedAlphaOffset = 0;
};

struct FixtureInfo {
    std::vector<char> bytes;
    std::size_t mipTable = 0;
    std::size_t mipTableEnd = 0;
    std::vector<std::uint32_t> colorOffsets;
    std::vector<std::uint32_t> alphaOffsets;
};

FixtureInfo buildStexFixture(const std::string& format,
                             std::uint32_t headerW,
                             std::uint32_t headerH,
                             const std::vector<MipSpec>& mips) {
    Bytes b;
    FixtureInfo info{};

    b.ascii("STEX");
    b.u32(1u);
    b.fill(8u, 0u);
    b.u32(headerW);
    b.u32(headerH);
    b.u32(static_cast<std::uint32_t>(mips.size()));
    b.fill(4u, 0u);
    b.u32(0u);
    b.u32(0u);
    b.ascii("STEX");

    b.str(format);
    b.u32(headerW);
    b.u32(headerH);
    b.fill(1104u, 0u);
    b.u16(0u);

    info.mipTable = b.data.size();
    for (const auto& mip : mips) {
        b.u32(mip.width);
        b.u32(mip.height);
        b.u32(mip.rowStride);
        b.fill(16u, 0u);
        b.u32(0u);
        b.u32(0u);
    }
    info.mipTableEnd = b.data.size();

    info.colorOffsets.reserve(mips.size());
    info.alphaOffsets.reserve(mips.size());
    for (std::size_t i = 0u; i < mips.size(); ++i) {
        const auto& mip = mips[i];
        const std::size_t entryOffset = info.mipTable + i * 36u;

        const std::uint32_t colorOffset = mip.overrideColorOffset
            ? mip.forcedColorOffset
            : (mip.colorBytes.empty() ? 0u : static_cast<std::uint32_t>(b.data.size()));
        b.raw(mip.colorBytes);

        const std::uint32_t alphaOffset = mip.overrideAlphaOffset
            ? mip.forcedAlphaOffset
            : (mip.alphaBytes.empty() ? 0u : static_cast<std::uint32_t>(b.data.size()));
        b.raw(mip.alphaBytes);

        b.putU32At(entryOffset + 28u, colorOffset);
        b.putU32At(entryOffset + 32u, alphaOffset);
        info.colorOffsets.push_back(colorOffset);
        info.alphaOffsets.push_back(alphaOffset);
    }

    info.bytes = std::move(b.data);
    return info;
}

std::uint16_t pack555(std::uint32_t r5, std::uint32_t g5, std::uint32_t b5, bool topBit = false) {
    return static_cast<std::uint16_t>(
        ((topBit ? 1u : 0u) << 15u) | ((r5 & 31u) << 10u) | ((g5 & 31u) << 5u) | (b5 & 31u));
}

MipSpec makeBgrMip(std::uint32_t w, std::uint32_t h, std::uint32_t extraRowBytes,
                   bool withAlpha, std::uint8_t seed) {
    MipSpec mip{};
    mip.width = w;
    mip.height = h;
    mip.rowStride = w * 3u + extraRowBytes;
    mip.colorBytes.assign(static_cast<std::size_t>(mip.rowStride) * h, 0xCCu);
    for (std::uint32_t y = 0u; y < h; ++y) {
        for (std::uint32_t x = 0u; x < w; ++x) {
            const std::size_t rowOff = static_cast<std::size_t>(y) * mip.rowStride +
                                       static_cast<std::size_t>(x) * 3u;
            const std::uint8_t idx = static_cast<std::uint8_t>(seed + y * w + x);
            mip.colorBytes[rowOff + 0u] = static_cast<std::uint8_t>(idx ^ 0x11u);
            mip.colorBytes[rowOff + 1u] = static_cast<std::uint8_t>(idx ^ 0x42u);
            mip.colorBytes[rowOff + 2u] = static_cast<std::uint8_t>(idx ^ 0xA5u);
        }
    }
    if (withAlpha) {
        const std::size_t pixels = static_cast<std::size_t>(w) * h;
        mip.alphaBytes.resize(pixels);
        const std::uint8_t samples[6] = {0u, 1u, 127u, 128u, 254u, 255u};
        for (std::size_t i = 0u; i < pixels; ++i) {
            mip.alphaBytes[i] = samples[(i + seed) % 6u];
        }
    }
    return mip;
}

MipSpec makePackedMip(std::uint32_t w, std::uint32_t h, std::uint32_t extraRowBytes,
                      bool withAlpha, std::uint8_t seed) {
    MipSpec mip{};
    mip.width = w;
    mip.height = h;
    mip.rowStride = w * 2u + extraRowBytes;
    mip.colorBytes.assign(static_cast<std::size_t>(mip.rowStride) * h, 0xEEu);
    for (std::uint32_t y = 0u; y < h; ++y) {
        for (std::uint32_t x = 0u; x < w; ++x) {
            const std::size_t rowOff = static_cast<std::size_t>(y) * mip.rowStride +
                                       static_cast<std::size_t>(x) * 2u;
            const std::uint32_t v = static_cast<std::uint32_t>(seed + y * w + x);
            const std::uint16_t word = pack555(v % 32u, (v * 3u) % 32u, (v * 7u) % 32u, (v & 1u) != 0u);
            mip.colorBytes[rowOff + 0u] = static_cast<std::uint8_t>(word & 0xffu);
            mip.colorBytes[rowOff + 1u] = static_cast<std::uint8_t>((word >> 8u) & 0xffu);
        }
    }
    if (withAlpha) {
        const std::size_t pixels = static_cast<std::size_t>(w) * h;
        mip.alphaBytes.resize(pixels);
        for (std::size_t i = 0u; i < pixels; ++i) {
            mip.alphaBytes[i] = static_cast<std::uint8_t>((i * 53u + seed) & 0xffu);
        }
    }
    return mip;
}

TextureUploadLevel makeTypedLevel(std::uint32_t level, std::uint32_t w, std::uint32_t h,
                                  std::uint8_t fill) {
    TextureUploadLevel lvl{};
    lvl.level = level;
    lvl.width = w;
    lvl.height = h;
    lvl.rowPitch = w * 4u;
    lvl.slicePitch = lvl.rowPitch * h;
    lvl.rgba.assign(static_cast<std::size_t>(lvl.slicePitch), fill);
    return lvl;
}

TextureUploadPlan makeTypedPlan(std::uint32_t w, std::uint32_t h,
                                std::uint32_t levelCount,
                                TextureMipPolicy policy,
                                StexFormat format = StexFormat::Rgb888,
                                StexAlphaSemantics alpha = StexAlphaSemantics::Opaque) {
    TextureUploadPlan plan{};
    plan.width = w;
    plan.height = h;
    plan.sourceFormat = format;
    plan.alphaSemantics = alpha;
    plan.mipPolicy = policy;
    std::uint32_t curW = w;
    std::uint32_t curH = h;
    for (std::uint32_t i = 0u; i < levelCount; ++i) {
        plan.levels.push_back(makeTypedLevel(i, curW, curH, static_cast<std::uint8_t>(0x20u + i)));
        const auto next = pp::nextTextureMipDimensions(curW, curH);
        curW = next.first;
        curH = next.second;
    }
    return plan;
}

template <class Action>
void expectUploadError(TextureUploadError expected, Action action) {
    try {
        action();
    } catch (const TextureUploadException& ex) {
        require(ex.validation().error == expected, "unexpected TextureUploadError code");
        return;
    }
    throw std::runtime_error("invalid texture upload input accepted");
}

void verifyPlanMatchesStex(const StexTexture& tex,
                           const TextureUploadPlan& plan,
                           std::size_t expectedLevels) {
    pp::validateTextureUploadPlan(plan);
    require(plan.width == tex.width && plan.height == tex.height, "plan base dims mismatch");
    require(plan.sourceFormat == tex.format && plan.alphaSemantics == tex.alphaSemantics,
            "plan format metadata mismatch");
    require(plan.levels.size() == expectedLevels, "plan level count mismatch");

    for (std::size_t i = 0u; i < expectedLevels; ++i) {
        const StexImage decoded = tex.decodeLevel(i);
        const TextureUploadLevel& lvl = plan.levels[i];
        require(lvl.level == i && lvl.level == decoded.levelIndex, "level index mismatch");
        require(lvl.width == decoded.width && lvl.height == decoded.height,
                "level dims mismatch");
        require(lvl.rowPitch == decoded.rgbaRowPitch() && lvl.rowPitch == lvl.width * 4u,
                "level row pitch mismatch");
        require(lvl.slicePitch == decoded.rgba.size() &&
                    lvl.slicePitch == lvl.rowPitch * lvl.height,
                "level slice pitch mismatch");
        require(lvl.rgba == decoded.rgba, "level RGBA bytes mismatch");
    }
}

void testMipDimensionMath() {
    require(pp::maxTextureMipLevels(0u, 4u) == 0u, "zero width max levels");
    require(pp::maxTextureMipLevels(4u, 0u) == 0u, "zero height max levels");
    require(pp::maxTextureMipLevels(1u, 1u) == 1u, "1x1 max levels");
    require(pp::maxTextureMipLevels(2u, 1u) == 2u, "2x1 max levels");
    require(pp::maxTextureMipLevels(1u, 2u) == 2u, "1x2 max levels");
    require(pp::maxTextureMipLevels(4u, 4u) == 3u, "4x4 max levels");
    require(pp::maxTextureMipLevels(5u, 5u) == 3u, "5x5 max levels");
    require(pp::maxTextureMipLevels(7u, 3u) == 3u, "7x3 max levels");
    require(pp::maxTextureMipLevels(8u, 2u) == 4u, "8x2 max levels");
    require(pp::maxTextureMipLevels(4096u, 4096u) == 13u, "4096x4096 max levels");

    require(pp::nextTextureMipDimensions(0u, 4u) == std::pair<std::uint32_t, std::uint32_t>{0u, 0u},
            "next dims zero");
    require(pp::nextTextureMipDimensions(7u, 3u) == std::pair<std::uint32_t, std::uint32_t>{3u, 1u},
            "next dims 7x3");
    require(pp::nextTextureMipDimensions(3u, 1u) == std::pair<std::uint32_t, std::uint32_t>{1u, 1u},
            "next dims 3x1");
    require(pp::nextTextureMipDimensions(1u, 1u) == std::pair<std::uint32_t, std::uint32_t>{1u, 1u},
            "next dims 1x1");
    require(pp::nextTextureMipDimensions(8u, 2u) == std::pair<std::uint32_t, std::uint32_t>{4u, 1u},
            "next dims 8x2");
}

void testValidTypedPlans() {
    // Full square chain 4x4 -> 2x2 -> 1x1.
    {
        const TextureUploadPlan plan =
            makeTypedPlan(4u, 4u, 3u, TextureMipPolicy::DeclaredLevels,
                          StexFormat::Rgb888, StexAlphaSemantics::Opaque);
        pp::validateTextureUploadPlan(plan);
        require(plan.totalPixels() == 21u && plan.totalRgbaBytes() == 84u, "4x4 full totals");
    }
    // Partial non-square chain 8x4 -> 4x2.
    {
        const TextureUploadPlan plan =
            makeTypedPlan(8u, 4u, 2u, TextureMipPolicy::DeclaredLevels,
                          StexFormat::Rgba8888, StexAlphaSemantics::MaskByte8888);
        pp::validateTextureUploadPlan(plan);
        require(plan.totalPixels() == 40u && plan.totalRgbaBytes() == 160u, "8x4 partial totals");
    }
    // Odd non-square full chain 7x3 -> 3x1 -> 1x1.
    {
        const TextureUploadPlan plan =
            makeTypedPlan(7u, 3u, 3u, TextureMipPolicy::DeclaredLevels,
                          StexFormat::Rgb555, StexAlphaSemantics::Opaque);
        pp::validateTextureUploadPlan(plan);
        require(plan.levels[1].width == 3u && plan.levels[1].height == 1u &&
                    plan.levels[2].width == 1u && plan.levels[2].height == 1u,
                "7x3 clamped halves");
    }
    // Single 1x1 under both BaseOnly and DeclaredLevels.
    {
        const TextureUploadPlan base1 =
            makeTypedPlan(1u, 1u, 1u, TextureMipPolicy::BaseOnly,
                          StexFormat::Rgba5551, StexAlphaSemantics::MaskByte5551);
        const TextureUploadPlan full1 =
            makeTypedPlan(1u, 1u, 1u, TextureMipPolicy::DeclaredLevels,
                          StexFormat::Rgba5551, StexAlphaSemantics::MaskByte5551);
        pp::validateTextureUploadPlan(base1);
        pp::validateTextureUploadPlan(full1);
    }
}

void testRejectedTypedPlans() {
    const TextureUploadPlan good =
        makeTypedPlan(4u, 2u, 3u, TextureMipPolicy::DeclaredLevels,
                      StexFormat::Rgba8888, StexAlphaSemantics::MaskByte8888);

    // Invalid policy enum.
    {
        TextureUploadPlan bad = good;
        bad.mipPolicy = static_cast<TextureMipPolicy>(99u);
        expectUploadError(TextureUploadError::InvalidPolicy, [&] { pp::validateTextureUploadPlan(bad); });
    }
    // Invalid format / alpha enums and mismatched pairs.
    {
        TextureUploadPlan bad = good;
        bad.sourceFormat = static_cast<StexFormat>(99u);
        expectUploadError(TextureUploadError::InvalidFormat, [&] { pp::validateTextureUploadPlan(bad); });
    }
    {
        TextureUploadPlan bad = good;
        bad.alphaSemantics = static_cast<StexAlphaSemantics>(99u);
        expectUploadError(TextureUploadError::InvalidFormat, [&] { pp::validateTextureUploadPlan(bad); });
    }
    {
        TextureUploadPlan bad = good;
        bad.sourceFormat = StexFormat::Rgb888;
        bad.alphaSemantics = StexAlphaSemantics::MaskByte8888;
        expectUploadError(TextureUploadError::InvalidFormat, [&] { pp::validateTextureUploadPlan(bad); });
    }
    {
        TextureUploadPlan bad = good;
        bad.sourceFormat = StexFormat::Rgba5551;
        bad.alphaSemantics = StexAlphaSemantics::Opaque;
        expectUploadError(TextureUploadError::InvalidFormat, [&] { pp::validateTextureUploadPlan(bad); });
    }
    // Invalid base dimensions (0 and > 4096).
    for (const auto [w, h] : std::vector<std::pair<std::uint32_t, std::uint32_t>>{
             {0u, 2u}, {2u, 0u}, {4097u, 1u}, {1u, 4097u}}) {
        TextureUploadPlan bad = good;
        bad.width = w;
        bad.height = h;
        expectUploadError(TextureUploadError::InvalidDimensions, [&] { pp::validateTextureUploadPlan(bad); });
    }
    // Empty levels list (missing data).
    {
        TextureUploadPlan bad = good;
        bad.levels.clear();
        expectUploadError(TextureUploadError::InvalidMipCount, [&] { pp::validateTextureUploadPlan(bad); });
    }
    // BaseOnly with multiple levels.
    {
        TextureUploadPlan bad = good;
        bad.mipPolicy = TextureMipPolicy::BaseOnly;
        expectUploadError(TextureUploadError::InvalidMipCount, [&] { pp::validateTextureUploadPlan(bad); });
    }
    // Extra terminal 1x1 level past 1x1 (4x2 -> 2x1 -> 1x1 -> 1x1 and 1x1 -> 1x1).
    {
        TextureUploadPlan bad = good;
        bad.levels.push_back(makeTypedLevel(3u, 1u, 1u, 0x77u));
        expectUploadError(TextureUploadError::InvalidMipCount, [&] { pp::validateTextureUploadPlan(bad); });
    }
    {
        TextureUploadPlan bad =
            makeTypedPlan(1u, 1u, 1u, TextureMipPolicy::DeclaredLevels);
        bad.levels.push_back(makeTypedLevel(1u, 1u, 1u, 0x11u));
        expectUploadError(TextureUploadError::InvalidMipCount, [&] { pp::validateTextureUploadPlan(bad); });
    }
    // Wrong level index.
    {
        TextureUploadPlan bad = good;
        bad.levels[1].level = 2u;
        expectUploadError(TextureUploadError::InvalidMipIndex, [&] { pp::validateTextureUploadPlan(bad); });
    }
    // Wrong base mip dimensions and wrong lower mip dimensions.
    {
        TextureUploadPlan bad = good;
        bad.levels[0] = makeTypedLevel(0u, 2u, 2u, 0x10u);
        expectUploadError(TextureUploadError::InvalidMipDimensions, [&] { pp::validateTextureUploadPlan(bad); });
    }
    {
        TextureUploadPlan bad = good;
        bad.levels[1] = makeTypedLevel(1u, 2u, 2u, 0x10u);
        expectUploadError(TextureUploadError::InvalidMipDimensions, [&] { pp::validateTextureUploadPlan(bad); });
    }
    {
        TextureUploadPlan bad =
            makeTypedPlan(7u, 3u, 2u, TextureMipPolicy::DeclaredLevels);
        bad.levels[1] = makeTypedLevel(1u, 4u, 2u, 0x10u);
        expectUploadError(TextureUploadError::InvalidMipDimensions, [&] { pp::validateTextureUploadPlan(bad); });
    }
    // Truncated row pitch, oversized row pitch, overflow row pitch.
    for (std::uint32_t badPitch : {0u, 15u, 20u, 0xFFFFFFFFu}) {
        TextureUploadPlan bad = good;
        bad.levels[0].rowPitch = badPitch;
        expectUploadError(TextureUploadError::InvalidPitchOrSize, [&] { pp::validateTextureUploadPlan(bad); });
    }
    // Truncated / oversized / overflow slice pitch.
    for (std::uint32_t badSlice : {0u, 31u, 33u, 0xFFFFFFFFu}) {
        TextureUploadPlan bad = good;
        bad.levels[0].slicePitch = badSlice;
        expectUploadError(TextureUploadError::InvalidPitchOrSize, [&] { pp::validateTextureUploadPlan(bad); });
    }
    // Truncated, oversized, and empty RGBA payload buffers.
    {
        TextureUploadPlan bad = good;
        bad.levels[0].rgba.pop_back();
        expectUploadError(TextureUploadError::InvalidPitchOrSize, [&] { pp::validateTextureUploadPlan(bad); });
    }
    {
        TextureUploadPlan bad = good;
        bad.levels[1].rgba.push_back(0u);
        expectUploadError(TextureUploadError::InvalidPitchOrSize, [&] { pp::validateTextureUploadPlan(bad); });
    }
    {
        TextureUploadPlan bad = good;
        bad.levels[2].rgba.clear();
        expectUploadError(TextureUploadError::InvalidPitchOrSize, [&] { pp::validateTextureUploadPlan(bad); });
    }
}

void testStexConversionsAndOwnership() {
    // 888 with padded source stride -> tight RGBA8.
    {
        const auto fx = buildStexFixture("888", 3u, 2u, {makeBgrMip(3u, 2u, 5u, false, 7u)});
        Reader r(fx.bytes);
        const StexTexture tex(r);
        const TextureUploadPlan base = pp::buildTextureUploadPlan(tex, TextureMipPolicy::BaseOnly);
        const TextureUploadPlan full = pp::buildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels);
        verifyPlanMatchesStex(tex, base, 1u);
        verifyPlanMatchesStex(tex, full, 1u);
    }

    // 8888 odd non-square full chain (7x3 -> 3x1 -> 1x1) preserving straight alpha verbatim.
    {
        const auto fx = buildStexFixture(
            "8888", 7u, 3u,
            {makeBgrMip(7u, 3u, 1u, true, 0u),
             makeBgrMip(3u, 1u, 2u, true, 19u),
             makeBgrMip(1u, 1u, 0u, true, 41u)});
        Reader r(fx.bytes);
        const StexTexture tex(r);

        const TextureUploadPlan base = pp::buildTextureUploadPlan(tex, TextureMipPolicy::BaseOnly);
        verifyPlanMatchesStex(tex, base, 1u);

        const TextureUploadPlan full = pp::buildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels);
        verifyPlanMatchesStex(tex, full, 3u);

        // Verify straight alpha values (0, 1, 127, 128, 254, 255) and non-zero RGB under alpha=0.
        require(full.levels[0].rgba[3] == 0u &&
                    (full.levels[0].rgba[0] != 0u || full.levels[0].rgba[1] != 0u ||
                     full.levels[0].rgba[2] != 0u),
                "straight RGB preserved under alpha 0");
        require(full.levels[0].rgba[7] == 1u && full.levels[0].rgba[11] == 127u &&
                    full.levels[0].rgba[15] == 128u && full.levels[0].rgba[19] == 254u &&
                    full.levels[0].rgba[23] == 255u,
                "straight alpha values preserved without thresholding");
    }

    // 555 non-square partial chain (8x2 -> 4x1) + move/ownership independence after StexTexture destruction.
    {
        TextureUploadPlan movedPlan{};
        std::vector<std::uint8_t> expectedLvl0;
        std::vector<std::uint8_t> expectedLvl1;
        const std::uint8_t* ptr0 = nullptr;
        const std::uint8_t* ptr1 = nullptr;

        {
            const auto fx = buildStexFixture(
                "555", 8u, 2u,
                {makePackedMip(8u, 2u, 4u, false, 3u),
                 makePackedMip(4u, 1u, 2u, false, 29u)});
            Reader r(fx.bytes);
            const StexTexture tex(r);
            expectedLvl0 = tex.decodeLevel(0u).rgba;
            expectedLvl1 = tex.decodeLevel(1u).rgba;

            TextureUploadPlan built = pp::buildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels);
            verifyPlanMatchesStex(tex, built, 2u);
            ptr0 = built.levels[0].rgba.data();
            ptr1 = built.levels[1].rgba.data();

            TextureUploadPlan moveConstructed(std::move(built));
            movedPlan = std::move(moveConstructed);
        }

        // Source StexTexture is now destroyed; movedPlan owns its RGBA buffers intact.
        pp::validateTextureUploadPlan(movedPlan);
        require(movedPlan.levels.size() == 2u, "moved plan level count");
        require(movedPlan.levels[0].rgba.data() == ptr0 && movedPlan.levels[1].rgba.data() == ptr1,
                "moved plan preserved buffer ownership without reallocation");
        require(movedPlan.levels[0].rgba == expectedLvl0 && movedPlan.levels[1].rgba == expectedLvl1,
                "moved plan RGBA bytes intact");
    }

    // 5551 single 1x1 texture.
    {
        const auto fx = buildStexFixture("5551", 1u, 1u, {makePackedMip(1u, 1u, 0u, true, 11u)});
        Reader r(fx.bytes);
        const StexTexture tex(r);
        const TextureUploadPlan full = pp::buildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels);
        verifyPlanMatchesStex(tex, full, 1u);
    }
}

void testRejectedStexConversions() {
    // BaseOnly succeeds when lower mip is zero-offset, while DeclaredLevels rejects explicitly.
    {
        MipSpec m0 = makeBgrMip(2u, 2u, 0u, false, 1u);
        MipSpec m1{};
        m1.width = 1u;
        m1.height = 1u;
        m1.rowStride = 3u;
        m1.overrideColorOffset = true;
        m1.forcedColorOffset = 0u;

        const auto fx = buildStexFixture("888", 2u, 2u, {m0, m1});
        Reader r(fx.bytes);
        const StexTexture tex(r);

        const TextureUploadPlan base = pp::buildTextureUploadPlan(tex, TextureMipPolicy::BaseOnly);
        verifyPlanMatchesStex(tex, base, 1u);

        // Preserve caller output plan on failure.
        TextureUploadPlan sentinel = base;
        const TextureUploadValidation check =
            pp::tryBuildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels, sentinel);
        require(check.error == TextureUploadError::MissingOrInvalidMipSpan && check.levelIndex == 1u,
                "zero-offset lower mip rejected");
        require(sentinel.levels.size() == 1u && sentinel.levels[0].rgba == base.levels[0].rgba,
                "caller plan preserved on failure");
        expectUploadError(TextureUploadError::MissingOrInvalidMipSpan,
                          [&] { (void)pp::buildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels); });
    }

    // Alpha format lower mip with valid color span but zero alpha offset.
    {
        MipSpec m0 = makeBgrMip(2u, 2u, 0u, true, 2u);
        MipSpec m1 = makeBgrMip(1u, 1u, 0u, false, 5u);
        m1.overrideAlphaOffset = true;
        m1.forcedAlphaOffset = 0u;

        const auto fx = buildStexFixture("8888", 2u, 2u, {m0, m1});
        Reader r(fx.bytes);
        const StexTexture tex(r);
        expectUploadError(TextureUploadError::MissingOrInvalidMipSpan,
                          [&] { (void)pp::buildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels); });
    }

    // Header-backed / mip-table-backed lower mip span rejected.
    {
        MipSpec m0 = makeBgrMip(2u, 2u, 0u, false, 3u);
        MipSpec m1 = makeBgrMip(1u, 1u, 0u, false, 4u);
        m1.overrideColorOffset = true;
        m1.forcedColorOffset = 16u;

        const auto fx = buildStexFixture("888", 2u, 2u, {m0, m1});
        Reader r(fx.bytes);
        const StexTexture tex(r);
        expectUploadError(TextureUploadError::MissingOrInvalidMipSpan,
                          [&] { (void)pp::buildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels); });
    }

    // Cross-level overlapping mip spans rejected (level 1 color aliases level 0 color).
    {
        MipSpec m0 = makeBgrMip(2u, 2u, 0u, false, 5u);
        MipSpec m1 = makeBgrMip(1u, 1u, 0u, false, 6u);
        const auto baseFx = buildStexFixture("888", 2u, 2u, {m0, m1});
        m1.overrideColorOffset = true;
        m1.forcedColorOffset = baseFx.colorOffsets[0];
        const auto overlapFx = buildStexFixture("888", 2u, 2u, {m0, m1});
        Reader r(overlapFx.bytes);
        const StexTexture tex(r);
        expectUploadError(TextureUploadError::OverlappingMipSpans,
                          [&] { (void)pp::buildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels); });
    }

    // Non-D3D11 lower mip dimensions (4x4 -> 4x4) with valid non-overlapping spans.
    {
        const auto fx = buildStexFixture(
            "888", 4u, 4u,
            {makeBgrMip(4u, 4u, 0u, false, 1u),
             makeBgrMip(4u, 4u, 0u, false, 9u)});
        Reader r(fx.bytes);
        const StexTexture tex(r);
        const TextureUploadValidation check =
            pp::inspectStexTextureUpload(tex, TextureMipPolicy::DeclaredLevels);
        require(check.error == TextureUploadError::InvalidMipDimensions &&
                    check.levelIndex == 1u &&
                    check.expectedWidth == 2u && check.expectedHeight == 2u &&
                    check.actualWidth == 4u && check.actualHeight == 4u,
                "invalid lower mip dims reported");
        expectUploadError(TextureUploadError::InvalidMipDimensions,
                          [&] { (void)pp::buildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels); });
    }

    // Extra terminal 1x1 level (2x2 -> 1x1 -> 1x1) with valid non-overlapping spans.
    {
        const auto fx = buildStexFixture(
            "888", 2u, 2u,
            {makeBgrMip(2u, 2u, 0u, false, 1u),
             makeBgrMip(1u, 1u, 0u, false, 2u),
             makeBgrMip(1u, 1u, 0u, false, 3u)});
        Reader r(fx.bytes);
        const StexTexture tex(r);
        const TextureUploadValidation check =
            pp::inspectStexTextureUpload(tex, TextureMipPolicy::DeclaredLevels);
        require(check.error == TextureUploadError::InvalidMipCount && check.levelIndex == 2u,
                "extra terminal level reported");
        expectUploadError(TextureUploadError::InvalidMipCount,
                          [&] { (void)pp::buildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels); });
    }

    // Invalid policy enum and mutated in-memory StexTexture rejected.
    {
        const auto fx = buildStexFixture("8888", 2u, 2u, {makeBgrMip(2u, 2u, 0u, true, 1u)});
        Reader r(fx.bytes);
        const StexTexture tex(r);

        expectUploadError(TextureUploadError::InvalidPolicy, [&] {
            (void)pp::buildTextureUploadPlan(tex, static_cast<TextureMipPolicy>(42u));
        });

        StexTexture mutBytes = tex;
        mutBytes.rawBytes.pop_back();
        expectUploadError(TextureUploadError::InvalidSourceTexture, [&] {
            (void)pp::buildTextureUploadPlan(mutBytes, TextureMipPolicy::BaseOnly);
        });

        StexTexture mutFlag = tex;
        mutFlag.mips[0].colorSpanValid = false;
        expectUploadError(TextureUploadError::InvalidSourceTexture, [&] {
            (void)pp::buildTextureUploadPlan(mutFlag, TextureMipPolicy::BaseOnly);
        });

        StexTexture mutFmt = tex;
        mutFmt.alphaSemantics = StexAlphaSemantics::Opaque;
        expectUploadError(TextureUploadError::InvalidFormat, [&] {
            (void)pp::buildTextureUploadPlan(mutFmt, TextureMipPolicy::BaseOnly);
        });
    }
}

void runSyntheticTests() {
    testMipDimensionMath();
    testValidTypedPlans();
    testRejectedTypedPlans();
    testStexConversionsAndOwnership();
    testRejectedStexConversions();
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

    std::size_t baseOkFiles = 0u;
    std::uint64_t baseLevels = 0u;
    std::uint64_t basePixels = 0u;
    std::uint64_t baseBytes = 0u;

    std::size_t fullOkFiles = 0u;
    std::size_t fullRejectedDimFiles = 0u;
    std::size_t fullSingleLevelFiles = 0u;
    std::size_t fullMultiLevelFiles = 0u;
    std::size_t fullPartialChainFiles = 0u;
    std::size_t fullCompleteChainFiles = 0u;
    std::uint64_t fullLevels = 0u;
    std::uint64_t fullPixels = 0u;
    std::uint64_t fullBytes = 0u;

    using DimRejectionKey = std::tuple<
        std::uint8_t, std::uint32_t, std::uint32_t, std::uint32_t,
        std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>;
    std::map<DimRejectionKey, std::size_t> dimRejectionGroups;

    for (const auto& path : files) {
        Reader fileReader(path);
        const StexTexture tex(fileReader);

        const TextureUploadPlan basePlan =
            pp::buildTextureUploadPlan(tex, TextureMipPolicy::BaseOnly);
        verifyPlanMatchesStex(tex, basePlan, 1u);
        ++baseOkFiles;
        baseLevels += basePlan.levels.size();
        basePixels += basePlan.totalPixels();
        baseBytes += basePlan.totalRgbaBytes();

        TextureUploadPlan fullPlan{};
        const TextureUploadValidation fullCheck =
            pp::tryBuildTextureUploadPlan(tex, TextureMipPolicy::DeclaredLevels, fullPlan);
        if (fullCheck.ok()) {
            verifyPlanMatchesStex(tex, fullPlan, tex.declaredLevels);
            ++fullOkFiles;
            fullLevels += fullPlan.levels.size();
            fullPixels += fullPlan.totalPixels();
            fullBytes += fullPlan.totalRgbaBytes();
            if (fullPlan.levels.size() == 1u) {
                ++fullSingleLevelFiles;
            } else {
                ++fullMultiLevelFiles;
            }
            const std::uint32_t maxLevels = pp::maxTextureMipLevels(tex.width, tex.height);
            if (fullPlan.levels.size() == maxLevels) {
                ++fullCompleteChainFiles;
            } else {
                ++fullPartialChainFiles;
            }
        } else if ((fullCheck.error == TextureUploadError::InvalidMipCount ||
                    fullCheck.error == TextureUploadError::InvalidMipDimensions) &&
                   fullCheck.levelIndex >= 1u) {
            ++fullRejectedDimFiles;
            const DimRejectionKey key{
                static_cast<std::uint8_t>(fullCheck.error),
                tex.width,
                tex.height,
                tex.declaredLevels,
                fullCheck.levelIndex,
                fullCheck.expectedWidth,
                fullCheck.expectedHeight,
                fullCheck.actualWidth,
                fullCheck.actualHeight,
            };
            ++dimRejectionGroups[key];
        } else {
            throw std::runtime_error(
                "unexpected STX full-plan rejection code " +
                std::to_string(static_cast<unsigned>(fullCheck.error)));
        }
    }

    require(baseOkFiles == 307u, "STX corpus base plan count mismatch");
    require(fullOkFiles + fullRejectedDimFiles == 307u, "STX corpus full plan partition mismatch");

    std::cout
        << "texture_upload_corpus files=" << files.size()
        << " base_ok=" << baseOkFiles
        << " base_levels=" << baseLevels
        << " base_pixels=" << basePixels
        << " base_bytes=" << baseBytes << '\n'
        << "full_ok=" << fullOkFiles
        << " full_rejected_dim=" << fullRejectedDimFiles
        << " full_levels=" << fullLevels
        << " full_pixels=" << fullPixels
        << " full_bytes=" << fullBytes
        << " full_single_level=" << fullSingleLevelFiles
        << " full_multi_level=" << fullMultiLevelFiles
        << " full_partial_chain=" << fullPartialChainFiles
        << " full_complete_chain=" << fullCompleteChainFiles << '\n';

    for (const auto& [key, count] : dimRejectionGroups) {
        std::cout
            << "dim_rejection_group count=" << count
            << " code=" << static_cast<unsigned>(std::get<0>(key))
            << " base=" << std::get<1>(key) << 'x' << std::get<2>(key)
            << " declared=" << std::get<3>(key)
            << " level=" << std::get<4>(key)
            << " expected=" << std::get<5>(key) << 'x' << std::get<6>(key)
            << " actual=" << std::get<7>(key) << 'x' << std::get<8>(key) << '\n';
    }
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            runSyntheticTests();
            return 0;
        }
        if (argc == 2) {
            runCorpusTest(fs::path(argv[1]));
            return 0;
        }
        throw std::runtime_error("usage: PreyTextureUploadTests [stx_corpus_dir]");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
