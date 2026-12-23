#include "core/stock_fog.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

void require(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("Stock fog test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

#define PP_REQUIRE(cond) require((cond), #cond, __LINE__)

void requireNear(float actual, float expected, float tolerance, const char* label, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) || std::abs(actual - expected) > tolerance) {
        throw std::runtime_error("Stock fog near check failed at line " + std::to_string(line) +
                                 " (" + label + "): actual=" + std::to_string(actual) +
                                 " expected=" + std::to_string(expected) +
                                 " tol=" + std::to_string(tolerance));
    }
}

#define PP_REQUIRE_NEAR(actual, expected, tol) requireNear((actual), (expected), (tol), #actual, __LINE__)

template <typename Fn>
void requireThrowsInvalidArgument(Fn&& fn, const char* label, int line) {
    bool threw = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    if (!threw) {
        throw std::runtime_error("Expected std::invalid_argument at line " + std::to_string(line) +
                                 ": " + label);
    }
}

#define PP_REQUIRE_THROWS(expr) \
    requireThrowsInvalidArgument([&]() { static_cast<void>(expr); }, #expr, __LINE__)

std::uint32_t floatBits(float value) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

std::uint64_t doubleBits(double value) noexcept {
    std::uint64_t bits = 0u;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

struct ByteBuilder {
    std::vector<char> data;

    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v & 0xFFFFu));
        u16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
    }
    void f32(float v) { u32(floatBits(v)); }
    void putU32At(std::size_t offset, std::uint32_t v) {
        data.at(offset + 0u) = static_cast<char>(v & 0xFFu);
        data.at(offset + 1u) = static_cast<char>((v >> 8u) & 0xFFu);
        data.at(offset + 2u) = static_cast<char>((v >> 16u) & 0xFFu);
        data.at(offset + 3u) = static_cast<char>((v >> 24u) & 0xFFu);
    }
    void zeros(std::size_t n) { data.insert(data.end(), n, '\0'); }
    void raw(const char* p, std::size_t n) { data.insert(data.end(), p, p + n); }
    void raw(const std::vector<char>& v) { data.insert(data.end(), v.begin(), v.end()); }
    void ascii(const std::string& s) { data.insert(data.end(), s.begin(), s.end()); }
    void str(const std::string& s) {
        u16(static_cast<std::uint16_t>(s.size()));
        ascii(s);
    }
    void section(std::uint16_t type, std::uint32_t declared, const std::vector<char>& payload) {
        u16(type);
        u32(declared);
        raw(payload);
    }
};

// Minimal valid synthetic STEX v1 (1x1 RGB888) carrying caller-specified tags.
pp::StexTexture buildSyntheticStex(
    const pp::StockTagList& headerTags,
    const pp::StockTagList& descriptorTags = {},
    const pp::StockTagList& regionTags = {}) {
    ByteBuilder b;
    const std::uint32_t regionCount = regionTags.empty() ? 0u : 1u;

    b.raw("STEX", 4u);
    b.u32(1u); // version
    b.zeros(8u); // headerPrefix
    b.u32(1u); // width
    b.u32(1u); // height
    b.u32(1u); // declaredLevels
    b.zeros(4u); // headerFlags
    b.u32(static_cast<std::uint32_t>(headerTags.size()));
    b.u32(regionCount);
    b.raw("STEX", 4u);

    for (const auto& kv : headerTags) {
        b.str(kv.first);
        b.str(kv.second);
    }
    if (!regionTags.empty()) {
        b.zeros(2u); // opaqueHeader
        b.u16(0u);   // pointCount
        b.u16(static_cast<std::uint16_t>(regionTags.size()));
        for (const auto& kv : regionTags) {
            b.str(kv.first);
            b.str(kv.second);
        }
    }

    b.str("888");
    b.u32(1u); // descriptor width
    b.u32(1u); // descriptor height
    b.zeros(1104u); // descriptorPayload
    b.u16(static_cast<std::uint16_t>(descriptorTags.size()));
    for (const auto& kv : descriptorTags) {
        b.str(kv.first);
        b.str(kv.second);
    }

    const std::size_t mipEntryOffset = b.data.size();
    b.u32(1u); // mip width
    b.u32(1u); // mip height
    b.u32(3u); // rowStride (1 * 3 bytes for RGB888)
    b.zeros(16u); // opaqueEntryBytes
    b.u32(0u); // colorOffset patched below
    b.u32(0u); // alphaOffset

    const std::uint32_t colorOffset = static_cast<std::uint32_t>(b.data.size());
    b.u8(0x10u);
    b.u8(0x20u);
    b.u8(0x30u);
    b.putU32At(mipEntryOffset + 28u, colorOffset);

    pp::Reader reader(std::move(b.data));
    return pp::StexTexture(reader);
}

// Minimal valid synthetic SMAP 02 02 buffer parseable by both pp::Zone and pp::ZoneMap.
std::vector<char> buildSyntheticZoneBytes(const pp::StockTagList& zoneTags, float gridScale = 16.f) {
    ByteBuilder b;
    b.raw("SMAP", 4u);
    b.u8(2u);
    b.u8(2u);
    b.u32(1u); // width
    b.u32(1u); // height
    b.f32(gridScale);
    b.f32(0.f);
    b.f32(0.f);
    b.f32(0.f);
    b.zeros(14u); // opaque14
    b.u32(static_cast<std::uint32_t>(zoneTags.size()));
    for (const auto& kv : zoneTags) {
        b.u16(static_cast<std::uint16_t>(kv.first.size()));
        b.u16(static_cast<std::uint16_t>(kv.second.size()));
        b.ascii(kv.first);
        b.ascii(kv.second);
    }

    // Section 5: one PlayerStart actor (matches Zone::Zone and ZoneMap::ZoneMap).
    ByteBuilder s5;
    s5.u32(1u);
    s5.str("PlayerStart");
    s5.f32(1.f);
    s5.f32(1.f);
    s5.f32(5.f);
    s5.f32(0.f);
    s5.f32(0.f);
    s5.f32(0.f);
    s5.zeros(29u);
    b.section(5u, static_cast<std::uint32_t>(s5.data.size() - 4u), s5.data);

    ByteBuilder zero4;
    zero4.u32(0u);
    ByteBuilder zero8;
    zero8.u32(0u);
    zero8.u32(0u);
    ByteBuilder zero2;
    zero2.u16(0u);
    ByteBuilder s18;
    s18.u32(1u);
    s18.u16(0u);
    const std::vector<char> emptyCount{0};

    b.section(7u, 4u, zero4.data);
    b.section(10u, 4u, zero4.data);
    b.section(12u, 8u, zero8.data);
    b.section(13u, 4u, zero4.data);
    b.section(15u, 4u, zero2.data);
    b.section(16u, 4u, zero4.data);
    b.section(18u, 6u, s18.data);
    b.section(20u, 1u, emptyCount);
    b.section(21u, 1u, emptyCount);
    b.section(22u, 0u, zero4.data);
    b.section(23u, 4u, zero4.data);
    b.u8(2u); // trailer
    return b.data;
}

// Synthetic skybox expectation table matching 2172-x64-trace.out lines 111..118.
struct ExpectedSkyboxFixture {
    const char* stem;
    const char* colorTag;
    const char* nearTag;
    const char* farTag;
    const char* waterTag;
    pp::StockRgb8 colorRgb;
    std::uint32_t packedColorRgb;
    float nearScaled;
    std::uint32_t nearBits;
    float nearRaw;
    float farScaled;
    std::uint32_t farBits;
    float farRaw;
    pp::StockRgb8 waterRgb;
    std::uint32_t packedWaterRgb;
};

constexpr std::array<ExpectedSkyboxFixture, 8> kTrace2172Skyboxes{{
    {"dawn2",  "230 245 92",  "0",   "750",  "19 17 35",    {230u, 245u, 92u},  0x00E6F55Cu,
     0.f,   0x00000000u, 0.f,      750.f,  0x443B8000u, 46.875f, {19u, 17u, 35u},    0x00131123u},
    {"dawn",   "247 215 255", "0",   "1500", "19 17 35",    {247u, 215u, 255u}, 0x00F7D7FFu,
     0.f,   0x00000000u, 0.f,      1500.f, 0x44BB8000u, 93.75f,  {19u, 17u, 35u},    0x00131123u},
    {"day2",   "215 179 59",  "0",   "1000", "19 17 35",    {215u, 179u, 59u},  0x00D7B33Bu,
     0.f,   0x00000000u, 0.f,      1000.f, 0x447A0000u, 62.5f,   {19u, 17u, 35u},    0x00131123u},
    {"day",    "188 246 255", "250", "2000", "19 17 35",    {188u, 246u, 255u}, 0x00BCF6FFu,
     250.f, 0x437A0000u, 15.625f,  2000.f, 0x44FA0000u, 125.f,   {19u, 17u, 35u},    0x00131123u},
    {"dusk2",  "214 72 26",   "0",   "1000", "240 213 188", {214u, 72u, 26u},   0x00D6481Au,
     0.f,   0x00000000u, 0.f,      1000.f, 0x447A0000u, 62.5f,   {240u, 213u, 188u}, 0x00F0D5BCu},
    {"dusk",   "255 177 25",  "500", "2000", "240 213 188", {255u, 177u, 25u},  0x00FFB119u,
     500.f, 0x43FA0000u, 31.25f,   2000.f, 0x44FA0000u, 125.f,   {240u, 213u, 188u}, 0x00F0D5BCu},
    {"night2", "8 0 0",       "0",   "250",  "19 17 35",    {8u, 0u, 0u},       0x00080000u,
     0.f,   0x00000000u, 0.f,      250.f,  0x437A0000u, 15.625f, {19u, 17u, 35u},    0x00131123u},
    {"night",  "2 0 4",       "0",   "1000", "19 17 35",    {2u, 0u, 4u},       0x00020004u,
     0.f,   0x00000000u, 0.f,      1000.f, 0x447A0000u, 62.5f,   {19u, 17u, 35u},    0x00131123u},
}};

const ExpectedSkyboxFixture& findFixtureByStem(const std::string& stem) {
    for (const ExpectedSkyboxFixture& fx : kTrace2172Skyboxes) {
        if (stem == fx.stem) {
            return fx;
        }
    }
    throw std::runtime_error("unknown fixture stem: " + stem);
}

pp::StexTexture buildSkyboxTopStex(const ExpectedSkyboxFixture& fx) {
    return buildSyntheticStex({
        {"FOG-ColorRGB", fx.colorTag},
        {"FOG-RangeNear", fx.nearTag},
        {"FOG-RangeFar", fx.farTag},
        {"FOG-WaterRGB", fx.waterTag},
        {"TXT-RSFog", "No"},
    });
}

pp::StockTagList makeTrace2172ZoneTags(bool variant2) {
    return {
        {"MapName", "Late Cretaceous"},
        {"MapAllowSnow", "151:304"},
        {"MapAllowRain", "151:304"},
        {"FogBackground", "Fog_Background:night"},
        {"MapBackgroundNum", "5"},
        {"MapBackground00", variant2 ? "day2.stx" : "day.stx"},
        {"MapBackground01", variant2 ? "dawn2.stx" : "dawn.stx"},
        {"MapBackground02", variant2 ? "dusk2.stx" : "dusk.stx"},
        {"MapBackground03", variant2 ? "night2.stx" : "night.stx"},
        {"MapBackground00Start", "390"},
        {"MapBackground01Start", "330"},
        {"MapBackground02Start", "1050"},
        {"MapBackground03Start", "1110"},
        {"MapBackground00End", "1050"},
        {"MapBackground01End", "390"},
        {"MapBackground02End", "1110"},
        {"MapBackground03End", "1440"},
        {"MapBackground04", "night.stx"}, // Both cretaceous13 and cretaceous24 use night.stx for slot 04.
        {"MapBackground04Start", "0"},
        {"MapBackground04End", "330"},
    };
}

std::vector<pp::StockTodFogEntry> buildTrace2172TodEntries(bool variant2, bool fogGateEnabled) {
    const std::vector<char> zoneBytes = buildSyntheticZoneBytes(makeTrace2172ZoneTags(variant2));
    pp::Reader reader(zoneBytes);
    const pp::ZoneMap map(reader);
    const std::vector<pp::StockTodSlotSpec> slots = pp::parseZoneTodSlots(map);

    std::vector<pp::StockTodFogEntry> entries;
    entries.reserve(slots.size());
    for (const pp::StockTodSlotSpec& slot : slots) {
        const ExpectedSkyboxFixture& fx = findFixtureByStem(slot.skyboxStem);
        const pp::StexTexture faceNoFog = buildSyntheticStex({{"TXT-RSFog", "No"}});
        const pp::StexTexture faceTop = buildSkyboxTopStex(fx);
        const std::vector<const pp::StexTexture*> faces{
            &faceNoFog, &faceNoFog, &faceNoFog, &faceNoFog, &faceTop,
        };
        pp::StockTodFogEntry entry{};
        entry.slot = slot;
        entry.fog = pp::parseSkyboxFaceFogTags(faces, fogGateEnabled);
        entries.push_back(std::move(entry));
    }
    return entries;
}

pp::StockFogRuntimeMultipliers makeMultipliers(
    std::array<float, 3> colorScale, float startScale) noexcept {
    pp::StockFogRuntimeMultipliers mult{};
    mult.colorScale = colorScale;
    mult.startScale = startScale;
    return mult;
}

pp::StockFogRuntimeMultipliers makeUnitMultipliers() noexcept {
    return makeMultipliers({1.f, 1.f, 1.f}, 1.f);
}

void testBinaryConstantsAndHelpers() {
    PP_REQUIRE(floatBits(pp::kStockWorldScale) == 0x41800000u);
    PP_REQUIRE(doubleBits(pp::kStockFarClipHalfFactor) == 0x3FE0000000000000ull);
    PP_REQUIRE(floatBits(pp::kStockFarClipScale) == 0x3F666666u);
    PP_REQUIRE(doubleBits(pp::kStockInv255) == 0x3F70101010101010ull);
    PP_REQUIRE(pp::kStockMinutesPerDay == 1440);
    PP_REQUIRE(pp::kStockSecondsPerMinute == 60);
    PP_REQUIRE(pp::kStockSecondsPerDay == 86400);
    PP_REQUIRE(pp::kStockConfigDefaultLandpop == 25);
    PP_REQUIRE(pp::kStockConfigDefaultFogGate == true);

    PP_REQUIRE(pp::kStockFallbackClearColorRgb == (pp::StockRgb8{100u, 151u, 218u}));
    PP_REQUIRE(pp::packStockRgb(pp::kStockFallbackClearColorRgb) == 0x006497DAu);
    const std::array<float, 3> norm = pp::stockRgbToNormalized({0u, 128u, 255u});
    PP_REQUIRE(norm[0] == 0.f);
    PP_REQUIRE_NEAR(norm[1], 128.f / 255.f, 1e-7f);
    PP_REQUIRE(norm[2] == 1.f);

    // 0x5FEC8C..0x5FECB3: exact 5 skybox face suffixes in order.
    PP_REQUIRE(pp::kStockSkyboxFaceSuffixes[0] == "_front");
    PP_REQUIRE(pp::kStockSkyboxFaceSuffixes[1] == "_left");
    PP_REQUIRE(pp::kStockSkyboxFaceSuffixes[2] == "_back");
    PP_REQUIRE(pp::kStockSkyboxFaceSuffixes[3] == "_right");
    PP_REQUIRE(pp::kStockSkyboxFaceSuffixes[4] == "_top");

    const std::array<std::string, 5> stems = pp::makeStockSkyboxFaceStems("day2");
    PP_REQUIRE(stems == (std::array<std::string, 5>{
                            "day2_front", "day2_left", "day2_back", "day2_right", "day2_top"}));
    const std::array<std::string, 5> files = pp::makeStockSkyboxFaceFilenames("dawn");
    PP_REQUIRE(files == (std::array<std::string, 5>{
                            "dawn_front.stx", "dawn_left.stx", "dawn_back.stx",
                            "dawn_right.stx", "dawn_top.stx"}));

    // Runtime multipliers must default to NaN so unverified values cannot be used silently.
    const pp::StockFogRuntimeMultipliers uninit{};
    PP_REQUIRE(std::isnan(uninit.colorScale[0]));
    PP_REQUIRE(std::isnan(uninit.colorScale[1]));
    PP_REQUIRE(std::isnan(uninit.colorScale[2]));
    PP_REQUIRE(std::isnan(uninit.startScale));
}

void testRawStexFogAndMaterialTagParsing() {
    // 1. Parse all 8 stock skybox _top.stx tag tables through raw STEX v1 binary decoding.
    for (const ExpectedSkyboxFixture& fx : kTrace2172Skyboxes) {
        const pp::StexTexture topTex = buildSkyboxTopStex(fx);
        const pp::StockSkyboxFogData parsed = pp::parseStexFogTags(topTex, true);

        PP_REQUIRE(parsed.hasFog);
        PP_REQUIRE(parsed.hasColorRgbTag);
        PP_REQUIRE(parsed.hasRangeNearTag);
        PP_REQUIRE(parsed.hasRangeFarTag);
        PP_REQUIRE(parsed.fogGateEnabled);
        PP_REQUIRE(parsed.colorRgb == fx.colorRgb);
        PP_REQUIRE(parsed.packedColorRgb == fx.packedColorRgb);
        PP_REQUIRE(parsed.rangeNearScaled == fx.nearScaled);
        PP_REQUIRE(floatBits(parsed.rangeNearScaled) == fx.nearBits);
        PP_REQUIRE(parsed.rangeFarScaled == fx.farScaled);
        PP_REQUIRE(floatBits(parsed.rangeFarScaled) == fx.farBits);
        PP_REQUIRE(parsed.waterRgb.has_value());
        PP_REQUIRE(*parsed.waterRgb == fx.waterRgb);
        PP_REQUIRE(parsed.packedWaterRgb.has_value());
        PP_REQUIRE(*parsed.packedWaterRgb == fx.packedWaterRgb);

        // Verify exact raw-map conversion matches 2172-x64-trace.out div16 numbers.
        PP_REQUIRE(pp::convertStockDistance(
                       parsed.rangeNearScaled, pp::StockDistanceUnit::ScaledWorld,
                       pp::StockDistanceUnit::RawMap, pp::kStockWorldScale) == fx.nearRaw);
        PP_REQUIRE(pp::convertStockDistance(
                       parsed.rangeFarScaled, pp::StockDistanceUnit::ScaledWorld,
                       pp::StockDistanceUnit::RawMap, pp::kStockWorldScale) == fx.farRaw);

        // All 40 skybox faces in 2172-x64-trace.out carry TXT-RSFog='No'.
        const pp::StockMaterialFogTag matTag = pp::parseMaterialFogTag(topTex);
        PP_REQUIRE(matTag.status == pp::StockMaterialFogTagStatus::ExplicitDisabled);
        PP_REQUIRE(!matTag.fogEnabled);
        PP_REQUIRE(matTag.rawValue == "No");

        // 5-face skybox scan: _front/_left/_back/_right have only TXT-RSFog='No', _top has FOG-*.
        const pp::StexTexture plainFace = buildSyntheticStex({{"TXT-RSFog", "No"}});
        const std::vector<const pp::StexTexture*> fiveFaces{
            &plainFace, &plainFace, &plainFace, &plainFace, &topTex,
        };
        const pp::StockSkyboxFogData multiFace = pp::parseSkyboxFaceFogTags(fiveFaces, true);
        PP_REQUIRE(multiFace.hasFog);
        PP_REQUIRE(multiFace.packedColorRgb == fx.packedColorRgb);
        PP_REQUIRE(multiFace.rangeNearScaled == fx.nearScaled);
        PP_REQUIRE(multiFace.rangeFarScaled == fx.farScaled);
        PP_REQUIRE(multiFace.packedWaterRgb == fx.packedWaterRgb);
    }

    // 2. Only STEX headerTags are read; descriptorTags and region tags are ignored.
    {
        const pp::StockTagList hiddenTags{
            {"FOG-ColorRGB", "188 246 255"},
            {"FOG-RangeNear", "250"},
            {"FOG-RangeFar", "2000"},
            {"FOG-WaterRGB", "19 17 35"},
            {"TXT-RSFog", "No"},
        };
        const pp::StexTexture nonHeaderTex = buildSyntheticStex({}, hiddenTags, hiddenTags);
        const pp::StockSkyboxFogData fog = pp::parseStexFogTags(nonHeaderTex, true);
        PP_REQUIRE(!fog.hasFog);
        PP_REQUIRE(!fog.hasColorRgbTag && !fog.hasRangeNearTag && !fog.hasRangeFarTag);
        PP_REQUIRE(!fog.waterRgb.has_value());
        const pp::StockMaterialFogTag mat = pp::parseMaterialFogTag(nonHeaderTex);
        PP_REQUIRE(mat.status == pp::StockMaterialFogTagStatus::AbsentDefaultEnabled);
        PP_REQUIRE(mat.fogEnabled);
    }

    // 3. Multi-face override order and split-across-faces accumulation.
    {
        const pp::StexTexture faceA = buildSyntheticStex({
            {"FOG-ColorRGB", "10 20 30"},
            {"FOG-RangeNear", "+2.5e2"},
            {"FOG-WaterRGB", "19 17 35"},
        });
        const pp::StexTexture faceB = buildSyntheticStex({
            {"FOG-ColorRGB", "188 246 255"},
            {"FOG-RangeFar", "2000.0"},
        });
        const pp::StockSkyboxFogData merged = pp::parseSkyboxFaceFogTags({&faceA, &faceB}, true);
        PP_REQUIRE(merged.hasFog);
        PP_REQUIRE(merged.colorRgb == (pp::StockRgb8{188u, 246u, 255u}));
        PP_REQUIRE(merged.rangeNearScaled == 250.f);
        PP_REQUIRE(merged.rangeFarScaled == 2000.f);
        PP_REQUIRE(merged.packedWaterRgb.has_value() && *merged.packedWaterRgb == 0x00131123u);
    }

    // 4. Four-gate rule (0x004F947B..0x004F94A3): fogGateEnabled=false or any missing fog tag
    // leaves hasFog=false with zero guessed defaults while still parsing FOG-WaterRGB.
    {
        const pp::StexTexture dayTop = buildSkyboxTopStex(findFixtureByStem("day"));
        const pp::StockSkyboxFogData gatedOff = pp::parseStexFogTags(dayTop, false);
        PP_REQUIRE(!gatedOff.hasFog);
        PP_REQUIRE(gatedOff.hasColorRgbTag && gatedOff.hasRangeNearTag && gatedOff.hasRangeFarTag);
        PP_REQUIRE(!gatedOff.fogGateEnabled);
        PP_REQUIRE(gatedOff.colorRgb == (pp::StockRgb8{0u, 0u, 0u}));
        PP_REQUIRE(gatedOff.packedColorRgb == 0u);
        PP_REQUIRE(gatedOff.rangeNearScaled == 0.f);
        PP_REQUIRE(gatedOff.rangeFarScaled == 0.f);
        PP_REQUIRE(gatedOff.packedWaterRgb.has_value() && *gatedOff.packedWaterRgb == 0x00131123u);

        const pp::StockSkyboxFogData missingColor = pp::parseStexFogTags({
            {"FOG-RangeNear", "0"}, {"FOG-RangeFar", "1000"}, {"FOG-WaterRGB", "19 17 35"},
        }, true);
        PP_REQUIRE(!missingColor.hasFog);
        PP_REQUIRE(!missingColor.hasColorRgbTag && missingColor.hasRangeNearTag && missingColor.hasRangeFarTag);
        PP_REQUIRE(missingColor.packedWaterRgb.has_value() && *missingColor.packedWaterRgb == 0x00131123u);

        const pp::StockSkyboxFogData missingNear = pp::parseStexFogTags({
            {"FOG-ColorRGB", "2 0 4"}, {"FOG-RangeFar", "1000"},
        }, true);
        PP_REQUIRE(!missingNear.hasFog);
        PP_REQUIRE(missingNear.hasColorRgbTag && !missingNear.hasRangeNearTag && missingNear.hasRangeFarTag);

        const pp::StockSkyboxFogData missingFar = pp::parseStexFogTags({
            {"FOG-ColorRGB", "2 0 4"}, {"FOG-RangeNear", "0"},
        }, true);
        PP_REQUIRE(!missingFar.hasFog);
        PP_REQUIRE(missingFar.hasColorRgbTag && missingFar.hasRangeNearTag && !missingFar.hasRangeFarTag);

        // Negative zero normalizes to +0.0f.
        const pp::StockSkyboxFogData negZeroNear = pp::parseStexFogTags({
            {"FOG-ColorRGB", "2 0 4"}, {"FOG-RangeNear", "-0.0"}, {"FOG-RangeFar", "1000"},
        }, true);
        PP_REQUIRE(negZeroNear.hasFog);
        PP_REQUIRE(negZeroNear.rangeNearScaled == 0.f && !std::signbit(negZeroNear.rangeNearScaled));
    }

    // 5. All 12 TXT-RSFog binary tokens (0x601300..0x60134C) + absent + unrecognized + toggle.
    {
        const pp::StockMaterialFogTag absent = pp::parseMaterialFogTag(pp::StockTagList{});
        PP_REQUIRE(absent.status == pp::StockMaterialFogTagStatus::AbsentDefaultEnabled);
        PP_REQUIRE(absent.fogEnabled);
        PP_REQUIRE(absent.rawValue.empty());

        const std::array<const char*, 12> enableTokens{{
            "yes", "Yes", "1", "enable", "ENABLE", "true", "True", "t", "T", "y", "Y", "yEs",
        }};
        for (const char* tok : enableTokens) {
            const pp::StockMaterialFogTag tag = pp::parseMaterialFogTag({{"TXT-RSFog", tok}});
            PP_REQUIRE(tag.status == pp::StockMaterialFogTagStatus::ExplicitEnabled);
            PP_REQUIRE(tag.fogEnabled);
            PP_REQUIRE(tag.rawValue == tok);
        }

        const std::array<const char*, 12> disableTokens{{
            "no", "No", "0", "disable", "DISABLE", "false", "False", "f", "F", "n", "N", "nO",
        }};
        for (const char* tok : disableTokens) {
            const pp::StockMaterialFogTag tag = pp::parseMaterialFogTag({{"TXT-RSFog", tok}});
            PP_REQUIRE(tag.status == pp::StockMaterialFogTagStatus::ExplicitDisabled);
            PP_REQUIRE(!tag.fogEnabled);
            PP_REQUIRE(tag.rawValue == tok);
        }

        const std::array<const char*, 4> unknownTokens{{"", "maybe", "2", "No "}};
        for (const char* tok : unknownTokens) {
            const pp::StockMaterialFogTag tag = pp::parseMaterialFogTag({{"TXT-RSFog", tok}});
            PP_REQUIRE(tag.status == pp::StockMaterialFogTagStatus::UnrecognizedValue);
            PP_REQUIRE(tag.fogEnabled);
            PP_REQUIRE(tag.rawValue == tok);
        }

        const pp::FogParams masterOn{true, 250.f, 2000.f, {0.5f, 0.6f, 0.7f}};
        const pp::FogParams masterOff{false, 250.f, 2000.f, {0.5f, 0.6f, 0.7f}};
        const pp::StockMaterialFogTag matYes = pp::parseMaterialFogTag({{"TXT-RSFog", "Yes"}});
        const pp::StockMaterialFogTag matNo = pp::parseMaterialFogTag({{"TXT-RSFog", "No"}});

        PP_REQUIRE(pp::applyMaterialFogToggle(masterOn, matYes).enabled);
        PP_REQUIRE(!pp::applyMaterialFogToggle(masterOn, matNo).enabled);
        PP_REQUIRE(!pp::applyMaterialFogToggle(masterOff, matYes).enabled);
        PP_REQUIRE(!pp::applyMaterialFogToggle(masterOff, matNo).enabled);
    }
}

void testZoneTodParsingAndSelection() {
    // 1. Parse synthetic SMAP 02 02 Zone and ZoneMap matching cretaceous13 / trophy_gallery and cretaceous24.
    for (bool variant2 : {false, true}) {
        const pp::StockTagList tags = makeTrace2172ZoneTags(variant2);
        const std::vector<char> bytes = buildSyntheticZoneBytes(tags, 16.f);

        pp::Reader rZone(bytes);
        const pp::Zone zone(rZone);
        const std::vector<pp::StockTodSlotSpec> fromZone = pp::parseZoneTodSlots(zone);

        pp::Reader rMap(bytes);
        const pp::ZoneMap map(rMap);
        const std::vector<pp::StockTodSlotSpec> fromMap = pp::parseZoneTodSlots(map);

        const std::vector<pp::StockTodSlotSpec> fromTags = pp::parseZoneTodSlots(tags);

        PP_REQUIRE(fromZone.size() == 5u);
        PP_REQUIRE(fromMap.size() == 5u);
        PP_REQUIRE(fromTags.size() == 5u);

        const std::array<const char*, 5> expectedFiles = variant2
            ? std::array<const char*, 5>{"day2.stx", "dawn2.stx", "dusk2.stx", "night2.stx", "night.stx"}
            : std::array<const char*, 5>{"day.stx", "dawn.stx", "dusk.stx", "night.stx", "night.stx"};
        const std::array<const char*, 5> expectedStems = variant2
            ? std::array<const char*, 5>{"day2", "dawn2", "dusk2", "night2", "night"}
            : std::array<const char*, 5>{"day", "dawn", "dusk", "night", "night"};
        const std::array<std::int32_t, 5> expectedStart{390, 330, 1050, 1110, 0};
        const std::array<std::int32_t, 5> expectedEnd{1050, 390, 1110, 1440, 330};

        for (std::size_t i = 0u; i < 5u; ++i) {
            for (const auto* table : {&fromZone, &fromMap, &fromTags}) {
                const pp::StockTodSlotSpec& s = (*table)[i];
                PP_REQUIRE(s.slotIndex == static_cast<std::uint8_t>(i));
                PP_REQUIRE(s.backgroundFile == expectedFiles[i]);
                PP_REQUIRE(s.skyboxStem == expectedStems[i]);
                PP_REQUIRE(s.startMinute == expectedStart[i]);
                PP_REQUIRE(s.endMinute == expectedEnd[i]);
                PP_REQUIRE(!s.wrappedMidnight);
                PP_REQUIRE(s.hasExplicitStart);
                PP_REQUIRE(s.hasExplicitEnd);
            }
        }
    }

    // 2. Missing MapBackgroundNum, count == 0, omitted Start/End defaults, midnight wrap, >= 10 index.
    {
        PP_REQUIRE(pp::parseZoneTodSlots(pp::StockTagList{}).empty());
        PP_REQUIRE(pp::parseZoneTodSlots(pp::StockTagList{{"MapBackgroundNum", "0"}}).empty());

        const std::vector<pp::StockTodSlotSpec> defaultsAndWrap = pp::parseZoneTodSlots({
            {"MapBackgroundNum", "3"},
            {"MapBackground00", "day.stx"}, // omitted Start -> 0, End -> 1440
            {"MapBackground01", "night.stx"},
            {"MapBackground01Start", "1200"},
            {"MapBackground01End", "300"},  // start > end -> end += 1440 => 1740
            {"MapBackground02", "dusk.stx"},
            {"MapBackground02Start", "600"},
            {"MapBackground02End", "600"},  // start == end -> end += 1440 => 2040
        });
        PP_REQUIRE(defaultsAndWrap.size() == 3u);
        PP_REQUIRE(defaultsAndWrap[0].startMinute == 0 && defaultsAndWrap[0].endMinute == 1440);
        PP_REQUIRE(!defaultsAndWrap[0].hasExplicitStart && !defaultsAndWrap[0].hasExplicitEnd);
        PP_REQUIRE(!defaultsAndWrap[0].wrappedMidnight);

        PP_REQUIRE(defaultsAndWrap[1].startMinute == 1200 && defaultsAndWrap[1].endMinute == 1740);
        PP_REQUIRE(defaultsAndWrap[1].wrappedMidnight);
        PP_REQUIRE(defaultsAndWrap[1].hasExplicitStart && defaultsAndWrap[1].hasExplicitEnd);

        PP_REQUIRE(defaultsAndWrap[2].startMinute == 600 && defaultsAndWrap[2].endMinute == 2040);
        PP_REQUIRE(defaultsAndWrap[2].wrappedMidnight);

        // Two-digit index formatting across 00..10.
        pp::StockTagList eleven{{"MapBackgroundNum", "11"}};
        for (int i = 0; i < 11; ++i) {
            const std::string idx = (i < 10) ? ("0" + std::to_string(i)) : std::to_string(i);
            eleven.emplace_back("MapBackground" + idx, "day.stx");
        }
        const std::vector<pp::StockTodSlotSpec> elevenSlots = pp::parseZoneTodSlots(eleven);
        PP_REQUIRE(elevenSlots.size() == 11u);
        PP_REQUIRE(elevenSlots[10].slotIndex == 10u && elevenSlots[10].skyboxStem == "day");
    }

    // 3. Time selection on the exact 5-slot stock zone schedule from 2172-x64-trace.out.
    {
        const std::vector<pp::StockTodSlotSpec> slots =
            pp::parseZoneTodSlots(makeTrace2172ZoneTags(false));

        // 00:00 (0 s) and 05:29:59 (19799 s) -> slot 4 (night, 0..330)
        for (std::int32_t sec : {0, 19799}) {
            const pp::StockTodSelection sel = pp::selectStockTodSlots(slots, sec);
            PP_REQUIRE(sel.matchedPrimarySlot);
            PP_REQUIRE(sel.primarySlot == 4u && sel.secondarySlot == 4u);
            PP_REQUIRE(!sel.hasOverlapBlend && sel.blendByte == 0u && sel.blendWeight == 0.0);
        }

        // 05:30:00 (19800 s) -> slot 1 (dawn, 330..390) matches before slot 4; successor slot 2 doesn't match.
        {
            const pp::StockTodSelection sel = pp::selectStockTodSlots(slots, 19800);
            PP_REQUIRE(sel.matchedPrimarySlot);
            PP_REQUIRE(sel.primarySlot == 1u && sel.secondarySlot == 1u);
            PP_REQUIRE(!sel.hasOverlapBlend && sel.blendByte == 0u);
        }

        // 06:00:00 (21600 s) -> slot 1 (dawn)
        {
            const pp::StockTodSelection sel = pp::selectStockTodSlots(slots, 21600);
            PP_REQUIRE(sel.matchedPrimarySlot && sel.primarySlot == 1u && sel.secondarySlot == 1u);
            PP_REQUIRE(!sel.hasOverlapBlend && sel.blendByte == 0u);
        }

        // Exact 06:30:00 (23400 s): slot 0 [390..1050] matches first AND successor slot 1 [330..390]
        // also matches inclusively -> overlapSpanSec = (1050 - 330) * 60 = 43200,
        // blendF = (23400 - 19800) / 43200 = 1/12, _ftol((1/12) * 255.0) = 21.
        {
            const pp::StockTodSelection sel = pp::selectStockTodSlots(slots, 23400);
            PP_REQUIRE(sel.matchedPrimarySlot);
            PP_REQUIRE(sel.primarySlot == 0u && sel.secondarySlot == 1u);
            PP_REQUIRE(sel.hasOverlapBlend);
            PP_REQUIRE(sel.blendByte == 21u);
            PP_REQUIRE(sel.blendWeight == 21.0 * pp::kStockInv255);
        }

        // 06:30:01 (23401 s), 12:00:00 (43200 s), 17:30:00 (63000 s) -> slot 0 (day) with no blend.
        for (std::int32_t sec : {23401, 43200, 63000}) {
            const pp::StockTodSelection sel = pp::selectStockTodSlots(slots, sec);
            PP_REQUIRE(sel.matchedPrimarySlot);
            PP_REQUIRE(sel.primarySlot == 0u && sel.secondarySlot == 0u);
            PP_REQUIRE(!sel.hasOverlapBlend && sel.blendByte == 0u && sel.blendWeight == 0.0);
        }

        // 17:30:01 (63001 s) and 18:00:00 (64800 s) -> slot 2 (dusk, 1050..1110).
        for (std::int32_t sec : {63001, 64800}) {
            const pp::StockTodSelection sel = pp::selectStockTodSlots(slots, sec);
            PP_REQUIRE(sel.matchedPrimarySlot);
            PP_REQUIRE(sel.primarySlot == 2u && sel.secondarySlot == 2u);
            PP_REQUIRE(!sel.hasOverlapBlend && sel.blendByte == 0u);
        }

        // 18:30:00 (66600 s): slot 2 [1050..1110] and successor slot 3 [1110..1440] touch at 1110;
        // overlapEndMin (1110) == overlapStartMin (1110), so secondarySlot=3 but blendByte=0.
        {
            const pp::StockTodSelection sel = pp::selectStockTodSlots(slots, 66600);
            PP_REQUIRE(sel.matchedPrimarySlot);
            PP_REQUIRE(sel.primarySlot == 2u && sel.secondarySlot == 3u);
            PP_REQUIRE(!sel.hasOverlapBlend && sel.blendByte == 0u && sel.blendWeight == 0.0);
        }

        // 18:30:01 (66601 s) and 24:00:00 (86400 s) -> slot 3 (night, 1110..1440).
        for (std::int32_t sec : {66601, 86400}) {
            const pp::StockTodSelection sel = pp::selectStockTodSlots(slots, sec);
            PP_REQUIRE(sel.matchedPrimarySlot);
            PP_REQUIRE(sel.primarySlot == 3u && sel.secondarySlot == 3u);
            PP_REQUIRE(!sel.hasOverlapBlend && sel.blendByte == 0u);
        }
    }

    // 4. Synthetic overlapping slots and unmatched-gap fallback to slot 0.
    {
        const std::vector<pp::StockTodSlotSpec> overlapSlots = pp::parseZoneTodSlots({
            {"MapBackgroundNum", "2"},
            {"MapBackground00", "day.stx"},
            {"MapBackground00Start", "100"},
            {"MapBackground00End", "220"},
            {"MapBackground01", "dusk.stx"},
            {"MapBackground01Start", "160"},
            {"MapBackground01End", "280"},
        });

        // Unmatched before slot 0 (00:00 = 0 s) -> default primarySlot=0, matchedPrimarySlot=false.
        const pp::StockTodSelection gap = pp::selectStockTodSlots(overlapSlots, 0);
        PP_REQUIRE(!gap.matchedPrimarySlot);
        PP_REQUIRE(gap.primarySlot == 0u && gap.secondarySlot == 0u);
        PP_REQUIRE(!gap.hasOverlapBlend && gap.blendByte == 0u);

        // Start of overlap (160 min = 9600 s): blendF = 0.0 -> blendByte = 0.
        const pp::StockTodSelection ovStart = pp::selectStockTodSlots(overlapSlots, 160 * 60);
        PP_REQUIRE(ovStart.matchedPrimarySlot);
        PP_REQUIRE(ovStart.primarySlot == 0u && ovStart.secondarySlot == 1u);
        PP_REQUIRE(!ovStart.hasOverlapBlend && ovStart.blendByte == 0u && ovStart.blendWeight == 0.0);

        // Midpoint of overlap (190 min = 11400 s): blendF = 0.5 -> _ftol(127.5) == 127.
        const pp::StockTodSelection ovMid = pp::selectStockTodSlots(overlapSlots, 190 * 60);
        PP_REQUIRE(ovMid.matchedPrimarySlot);
        PP_REQUIRE(ovMid.primarySlot == 0u && ovMid.secondarySlot == 1u);
        PP_REQUIRE(ovMid.hasOverlapBlend);
        PP_REQUIRE(ovMid.blendByte == 127u);
        PP_REQUIRE(ovMid.blendWeight == 127.0 * pp::kStockInv255);

        // End of overlap (220 min = 13200 s): blendF = 1.0 -> blendByte = 255.
        const pp::StockTodSelection ovEnd = pp::selectStockTodSlots(overlapSlots, 220 * 60);
        PP_REQUIRE(ovEnd.matchedPrimarySlot);
        PP_REQUIRE(ovEnd.primarySlot == 0u && ovEnd.secondarySlot == 1u);
        PP_REQUIRE(ovEnd.hasOverlapBlend);
        PP_REQUIRE(ovEnd.blendByte == 255u);
        PP_REQUIRE(ovEnd.blendWeight == 255.0 * pp::kStockInv255);

        // Just past overlap (13201 s) -> slot 1 alone.
        const pp::StockTodSelection afterOv = pp::selectStockTodSlots(overlapSlots, 220 * 60 + 1);
        PP_REQUIRE(afterOv.matchedPrimarySlot);
        PP_REQUIRE(afterOv.primarySlot == 1u && afterOv.secondarySlot == 1u);
        PP_REQUIRE(!afterOv.hasOverlapBlend && afterOv.blendByte == 0u);
    }
}

void testScalingRuntimeMultipliersAndLinearFog() {
    // 1. Unit conversion exactness and explicit worldScale handling.
    PP_REQUIRE(pp::convertStockDistance(
                   250.f, pp::StockDistanceUnit::ScaledWorld,
                   pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale) == 250.f);
    PP_REQUIRE(pp::convertStockDistance(
                   15.625f, pp::StockDistanceUnit::RawMap,
                   pp::StockDistanceUnit::RawMap, pp::kStockWorldScale) == 15.625f);
    const float normZero = pp::convertStockDistance(
        -0.f, pp::StockDistanceUnit::ScaledWorld, pp::StockDistanceUnit::RawMap, pp::kStockWorldScale);
    PP_REQUIRE(normZero == 0.f && !std::signbit(normZero));

    PP_REQUIRE(pp::convertStockDistance(
                   125.f, pp::StockDistanceUnit::RawMap,
                   pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale) == 2000.f);
    // Explicit non-16 worldScale (e.g. 4.0f) must be honored rather than hardcoded 16.0f.
    PP_REQUIRE(pp::convertStockDistance(
                   1000.f, pp::StockDistanceUnit::ScaledWorld,
                   pp::StockDistanceUnit::RawMap, 4.f) == 250.f);
    PP_REQUIRE(pp::convertStockDistance(
                   250.f, pp::StockDistanceUnit::RawMap,
                   pp::StockDistanceUnit::ScaledWorld, 4.f) == 1000.f);

    const pp::StockFogRuntimeMultipliers unitMult = makeUnitMultipliers();

    // 2. End-to-end TOD fog evaluation on cretaceous13 and cretaceous24 across all 5 slots.
    const std::vector<pp::StockTodFogEntry> c13 = buildTrace2172TodEntries(false, true);
    const std::vector<pp::StockTodFogEntry> c24 = buildTrace2172TodEntries(true, true);

    // Check selectStockTodSlots(const vector<StockTodFogEntry>&, int32_t) overload.
    PP_REQUIRE(pp::selectStockTodSlots(c13, 43200).primarySlot == 0u);
    PP_REQUIRE(pp::selectStockTodSlots(c24, 66601).primarySlot == 3u);

    // cretaceous13 noon (12:00 = 43200 s) -> day: RGB 188 246 255, 250..2000 scaled / 15.625..125 raw.
    {
        const pp::StockTodFogEvaluation scaled = pp::evaluateStockTodFog(
            c13, 43200, unitMult, pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale);
        pp::validateFog(scaled.fog);
        pp::validateStockFogParams(scaled.fog);
        PP_REQUIRE(scaled.fogConfigured);
        PP_REQUIRE(scaled.selection.primarySlot == 0u && scaled.selection.blendByte == 0u);
        PP_REQUIRE(scaled.rgb8 == (pp::StockRgb8{188u, 246u, 255u}));
        PP_REQUIRE(scaled.packedRgb == 0x00BCF6FFu);
        PP_REQUIRE(scaled.baseStartScaled == 250.f);
        PP_REQUIRE(scaled.effectiveStartScaled == 250.f);
        PP_REQUIRE(scaled.endScaled == 2000.f);
        PP_REQUIRE(scaled.primaryWaterRgb.has_value() && *scaled.primaryWaterRgb == (pp::StockRgb8{19u, 17u, 35u}));
        PP_REQUIRE(scaled.outputUnit == pp::StockDistanceUnit::ScaledWorld);
        PP_REQUIRE(scaled.worldScale == pp::kStockWorldScale);
        PP_REQUIRE(scaled.fog.enabled && scaled.fog.start == 250.f && scaled.fog.end == 2000.f);
        PP_REQUIRE(scaled.fog.color == pp::stockRgbToNormalized(scaled.rgb8));

        const pp::StockTodFogEvaluation raw = pp::evaluateStockTodFog(
            c13, 43200, unitMult, pp::StockDistanceUnit::RawMap, pp::kStockWorldScale);
        pp::validateFog(raw.fog);
        PP_REQUIRE(raw.fogConfigured);
        PP_REQUIRE(raw.packedRgb == 0x00BCF6FFu);
        PP_REQUIRE(raw.baseStartScaled == 250.f && raw.effectiveStartScaled == 250.f && raw.endScaled == 2000.f);
        PP_REQUIRE(raw.outputUnit == pp::StockDistanceUnit::RawMap);
        PP_REQUIRE(raw.fog.start == 15.625f && raw.fog.end == 125.f);
    }

    // cretaceous24 dusk2 (18:00 = 64800 s), night2 (19:00 = 68400 s), and early-morning night (00:00 = 0 s).
    {
        const pp::StockTodFogEvaluation dusk2 = pp::evaluateStockTodFog(
            c24, 64800, unitMult, pp::StockDistanceUnit::RawMap, pp::kStockWorldScale);
        PP_REQUIRE(dusk2.fogConfigured && dusk2.selection.primarySlot == 2u);
        PP_REQUIRE(dusk2.packedRgb == 0x00D6481Au);
        PP_REQUIRE(dusk2.fog.start == 0.f && dusk2.fog.end == 62.5f);
        PP_REQUIRE(dusk2.primaryWaterRgb.has_value() &&
                   pp::packStockRgb(*dusk2.primaryWaterRgb) == 0x00F0D5BCu);

        const pp::StockTodFogEvaluation night2 = pp::evaluateStockTodFog(
            c24, 68400, unitMult, pp::StockDistanceUnit::RawMap, pp::kStockWorldScale);
        PP_REQUIRE(night2.fogConfigured && night2.selection.primarySlot == 3u);
        PP_REQUIRE(night2.packedRgb == 0x00080000u);
        PP_REQUIRE(night2.endScaled == 250.f && night2.fog.start == 0.f && night2.fog.end == 15.625f);

        // cretaceous24 slot 04 (00:00..05:30) uses night.stx (0..1000, RGB 2 0 4), distinct from night2.
        const pp::StockTodFogEvaluation nightSlot4 = pp::evaluateStockTodFog(
            c24, 0, unitMult, pp::StockDistanceUnit::RawMap, pp::kStockWorldScale);
        PP_REQUIRE(nightSlot4.fogConfigured && nightSlot4.selection.primarySlot == 4u);
        PP_REQUIRE(nightSlot4.packedRgb == 0x00020004u);
        PP_REQUIRE(nightSlot4.endScaled == 1000.f && nightSlot4.fog.start == 0.f && nightSlot4.fog.end == 62.5f);
    }

    // 3. Exact 06:30:00 (23400 s) Cluster 5 overlap blend (blendByte = 21) on both zones.
    {
        const double w = 21.0 * pp::kStockInv255;

        const pp::StockTodFogEvaluation c13Blend = pp::evaluateStockTodFog(
            c13, 23400, unitMult, pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale);
        PP_REQUIRE(c13Blend.fogConfigured);
        PP_REQUIRE(c13Blend.selection.primarySlot == 0u && c13Blend.selection.secondarySlot == 1u);
        PP_REQUIRE(c13Blend.selection.hasOverlapBlend && c13Blend.selection.blendByte == 21u);
        PP_REQUIRE(c13Blend.rgb8 == (pp::StockRgb8{192u, 243u, 255u}));
        PP_REQUIRE(c13Blend.packedRgb == 0x00C0F3FFu);
        const float expectedStart13 = static_cast<float>(250.0 + (0.0 - 250.0) * w);
        const float expectedEnd13 = static_cast<float>(2000.0 + (1500.0 - 2000.0) * w);
        PP_REQUIRE(c13Blend.baseStartScaled == expectedStart13);
        PP_REQUIRE(c13Blend.effectiveStartScaled == expectedStart13);
        PP_REQUIRE(c13Blend.endScaled == expectedEnd13);

        const pp::StockTodFogEvaluation c24Blend = pp::evaluateStockTodFog(
            c24, 23400, unitMult, pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale);
        PP_REQUIRE(c24Blend.fogConfigured && c24Blend.selection.blendByte == 21u);
        PP_REQUIRE(c24Blend.rgb8 == (pp::StockRgb8{216u, 184u, 61u}));
        PP_REQUIRE(c24Blend.packedRgb == 0x00D8B83Du);
        const float expectedEnd24 = static_cast<float>(1000.0 + (750.0 - 1000.0) * w);
        PP_REQUIRE(c24Blend.baseStartScaled == 0.f && c24Blend.effectiveStartScaled == 0.f);
        PP_REQUIRE(c24Blend.endScaled == expectedEnd24);
    }

    // 4. Runtime multipliers scale FOGCOLOR (truncating to uint8) and FOGTABLESTART only, leaving FOGTABLEEND unscaled.
    {
        pp::StockFogRuntimeMultipliers mult{};
        mult.colorScale = {0.5f, 0.25f, 0.75f};
        mult.startScale = 2.0f;

        // cretaceous13 dusk (18:00 = 64800 s): RGB 255 177 25, start 500, end 2000.
        // Scaled RGB: trunc(255*0.5)=127, trunc(177*0.25)=44, trunc(25*0.75)=18.
        // Start: base=500, effective=1000; End remains unscaled 2000.
        const pp::StockTodFogEvaluation eval = pp::evaluateStockTodFog(
            c13, 64800, mult, pp::StockDistanceUnit::RawMap, pp::kStockWorldScale);
        PP_REQUIRE(eval.fogConfigured);
        PP_REQUIRE(eval.rgb8 == (pp::StockRgb8{127u, 44u, 18u}));
        PP_REQUIRE(eval.packedRgb == 0x007F2C12u);
        PP_REQUIRE(eval.baseStartScaled == 500.f);
        PP_REQUIRE(eval.effectiveStartScaled == 1000.f);
        PP_REQUIRE(eval.endScaled == 2000.f);
        PP_REQUIRE(eval.fog.start == 62.5f);
        PP_REQUIRE(eval.fog.end == 125.f);

        // startScale = 0.0f zeroes effectiveStartScaled while keeping baseStartScaled and endScaled intact.
        mult.startScale = 0.f;
        const pp::StockTodFogEvaluation zeroStart = pp::evaluateStockTodFog(
            c13, 64800, mult, pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale);
        PP_REQUIRE(zeroStart.baseStartScaled == 500.f);
        PP_REQUIRE(zeroStart.effectiveStartScaled == 0.f && !std::signbit(zeroStart.effectiveStartScaled));
        PP_REQUIRE(zeroStart.endScaled == 2000.f);
        PP_REQUIRE(zeroStart.fog.start == 0.f && zeroStart.fog.end == 2000.f);
    }

    // 5. Unconfigured fog paths: primary missing fog, or active overlap with unconfigured secondary.
    {
        const std::vector<pp::StockTodFogEntry> c13Off = buildTrace2172TodEntries(false, false);
        const pp::StockTodFogEvaluation evalOff = pp::evaluateStockTodFog(
            c13Off, 43200, unitMult, pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale);
        PP_REQUIRE(!evalOff.fogConfigured);
        PP_REQUIRE(!evalOff.fog.enabled);
        PP_REQUIRE(evalOff.primaryWaterRgb.has_value() &&
                   pp::packStockRgb(*evalOff.primaryWaterRgb) == 0x00131123u);

        // Primary configured, secondary unconfigured: at 23400 s (blendByte=21 != 0) must disable fog;
        // at 43200 s (slot 0 alone) must remain configured.
        std::vector<pp::StockTodFogEntry> mixed = c13;
        mixed[1].fog.hasFog = false;
        const pp::StockTodFogEvaluation overlapUnconf = pp::evaluateStockTodFog(
            mixed, 23400, unitMult, pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale);
        PP_REQUIRE(overlapUnconf.selection.blendByte == 21u);
        PP_REQUIRE(!overlapUnconf.fogConfigured && !overlapUnconf.fog.enabled);

        const pp::StockTodFogEvaluation soloConf = pp::evaluateStockTodFog(
            mixed, 43200, unitMult, pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale);
        PP_REQUIRE(soloConf.fogConfigured && soloConf.fog.enabled);

        // Touching boundary at 18:30:00 (66600 s): slot 2 configured, slot 3 unconfigured, blendByte == 0
        // -> secondary is not blended, so fog stays configured from slot 2.
        std::vector<pp::StockTodFogEntry> touchMixed = c13;
        touchMixed[3].fog.hasFog = false;
        const pp::StockTodFogEvaluation touchEval = pp::evaluateStockTodFog(
            touchMixed, 66600, unitMult, pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale);
        PP_REQUIRE(touchEval.selection.primarySlot == 2u && touchEval.selection.secondarySlot == 3u);
        PP_REQUIRE(touchEval.selection.blendByte == 0u);
        PP_REQUIRE(touchEval.fogConfigured && touchEval.packedRgb == 0x00FFB119u);
    }

    // 6. D3DFOG_LINEAR vertex fog equation evaluation (0x004F97D9) and unit invariance.
    {
        const pp::FogParams disabled{false, 250.f, 2000.f, {0.5f, 0.5f, 0.5f}};
        for (float z : {-100.f, 0.f, 1000.f, 5000.f}) {
            const pp::StockLinearFogSample s =
                pp::evaluateStockLinearFog(disabled, z, pp::StockDistanceUnit::ScaledWorld);
            PP_REQUIRE(s.visibilityFactor == 1.f && s.fogBlend == 0.f);
        }

        const pp::FogParams dayScaled{true, 250.f, 2000.f, {188.f / 255.f, 246.f / 255.f, 1.f}};
        const pp::FogParams dayRaw{true, 15.625f, 125.f, {188.f / 255.f, 246.f / 255.f, 1.f}};

        PP_REQUIRE(pp::evaluateStockLinearFog(dayScaled, -50.f, pp::StockDistanceUnit::ScaledWorld).visibilityFactor == 1.f);
        PP_REQUIRE(pp::evaluateStockLinearFog(dayScaled, 250.f, pp::StockDistanceUnit::ScaledWorld).fogBlend == 0.f);
        PP_REQUIRE(pp::evaluateStockLinearFog(dayScaled, 2000.f, pp::StockDistanceUnit::ScaledWorld).fogBlend == 1.f);
        PP_REQUIRE(pp::evaluateStockLinearFog(dayScaled, 3000.f, pp::StockDistanceUnit::ScaledWorld).visibilityFactor == 0.f);

        const pp::StockLinearFogSample q1 =
            pp::evaluateStockLinearFog(dayScaled, 687.5f, pp::StockDistanceUnit::ScaledWorld);
        PP_REQUIRE(q1.visibilityFactor == 0.75f && q1.fogBlend == 0.25f);

        const pp::StockLinearFogSample midScaled =
            pp::evaluateStockLinearFog(dayScaled, 1125.f, pp::StockDistanceUnit::ScaledWorld);
        const pp::StockLinearFogSample midRaw =
            pp::evaluateStockLinearFog(dayRaw, 70.3125f, pp::StockDistanceUnit::RawMap);
        PP_REQUIRE(midScaled.visibilityFactor == 0.5f && midScaled.fogBlend == 0.5f);
        PP_REQUIRE(midRaw.visibilityFactor == 0.5f && midRaw.fogBlend == 0.5f);

        // Monotonic sweep across [0, 2200] scaled units with exact ScaledWorld == RawMap parity.
        float prevVis = 2.f;
        float prevBlend = -1.f;
        for (int z = 0; z <= 2200; z += 50) {
            const float zScaled = static_cast<float>(z);
            const float zRaw = zScaled / pp::kStockWorldScale;
            const pp::StockLinearFogSample a =
                pp::evaluateStockLinearFog(dayScaled, zScaled, pp::StockDistanceUnit::ScaledWorld);
            const pp::StockLinearFogSample b =
                pp::evaluateStockLinearFog(dayRaw, zRaw, pp::StockDistanceUnit::RawMap);
            PP_REQUIRE(a.visibilityFactor <= prevVis && a.fogBlend >= prevBlend);
            PP_REQUIRE_NEAR(a.visibilityFactor + a.fogBlend, 1.f, 1e-6f);
            PP_REQUIRE(a.visibilityFactor == b.visibilityFactor && a.fogBlend == b.fogBlend);
            prevVis = a.visibilityFactor;
            prevBlend = a.fogBlend;
        }
    }
}

void testStockFarClipMath() {
    // 1. Hunt span formula (0x004F34BC..0x004F3501): span = 20 + trunc((30 * gfx_landpop) / 255).
    PP_REQUIRE(pp::computeHuntSpan(0) == 20);
    PP_REQUIRE(pp::computeHuntSpan(8) == 20);  // installed
    PP_REQUIRE(pp::computeHuntSpan(9) == 21);
    PP_REQUIRE(pp::computeHuntSpan(17) == 22);
    PP_REQUIRE(pp::computeHuntSpan(18) == 22); // incident
    PP_REQUIRE(pp::computeHuntSpan(pp::kStockConfigDefaultLandpop) == 22); // ctor default 25
    PP_REQUIRE(pp::computeHuntSpan(26) == 23);
    PP_REQUIRE(pp::computeHuntSpan(254) == 49);
    PP_REQUIRE(pp::computeHuntSpan(255) == 50);

    std::int32_t prevSpan = 0;
    for (std::int32_t lp = 0; lp <= 255; ++lp) {
        const std::int32_t s = pp::computeHuntSpan(lp);
        PP_REQUIRE(s >= prevSpan && s >= 20 && s <= 50);
        prevSpan = s;
    }

    // 2. Exact Hunt / SHOT far-clip truncation using 0x3F666666 < 0.9.
    const pp::StockFarClipResult minFar0 = pp::computeHuntFarClip(0, pp::kStockWorldScale);
    const pp::StockFarClipResult minFar8 = pp::computeHuntFarClip(8, pp::kStockWorldScale);
    PP_REQUIRE(minFar0.span == 20 && minFar0.scaledInt == 1151);
    PP_REQUIRE(minFar0.scaledDistance == 1151.f && minFar0.rawMapDistance == 71.9375f);
    PP_REQUIRE(minFar0.worldScale == pp::kStockWorldScale);
    PP_REQUIRE(minFar8.span == 20 && minFar8.scaledInt == 1151 && minFar8.rawMapDistance == 71.9375f);

    const pp::StockFarClipResult defFar18 = pp::computeHuntFarClip(18, pp::kStockWorldScale);
    const pp::StockFarClipResult defFar25 = pp::computeHuntFarClip(25, pp::kStockWorldScale);
    PP_REQUIRE(defFar18.span == 22 && defFar18.scaledInt == 1267 && defFar18.rawMapDistance == 79.1875f);
    PP_REQUIRE(defFar25.span == 22 && defFar25.scaledInt == 1267 && defFar25.rawMapDistance == 79.1875f);

    const pp::StockFarClipResult maxFar = pp::computeHuntFarClip(255, pp::kStockWorldScale);
    PP_REQUIRE(maxFar.span == 50 && maxFar.scaledInt == 2879);
    PP_REQUIRE(maxFar.scaledDistance == 2879.f && maxFar.rawMapDistance == 179.9375f);

    // SHOT override default span = 200 -> mid = 12800 -> _ftol(12800 * 0x3F666666) = 11519 (strictly < 11520).
    const pp::StockFarClipResult shotFar = pp::computeHuntFarClipFromSpan(200, pp::kStockWorldScale);
    PP_REQUIRE(shotFar.span == 200 && shotFar.scaledInt == 11519);
    PP_REQUIRE(shotFar.scaledDistance == 11519.f && shotFar.rawMapDistance == 719.9375f);

    // Boundary safe Hunt spans: 1 and kStockMaxSafeHuntSpan (262143).
    const pp::StockFarClipResult span1 = pp::computeHuntFarClipFromSpan(1, pp::kStockWorldScale);
    PP_REQUIRE(span1.span == 1 && span1.scaledInt == 57 && span1.rawMapDistance == 3.5625f);

    const pp::StockFarClipResult spanMax =
        pp::computeHuntFarClipFromSpan(pp::kStockMaxSafeHuntSpan, pp::kStockWorldScale);
    PP_REQUIRE(spanMax.span == pp::kStockMaxSafeHuntSpan);
    PP_REQUIRE(spanMax.scaledInt == 15099436);
    PP_REQUIRE(spanMax.scaledDistance == 15099436.f && spanMax.rawMapDistance == 943714.75f);

    // Confirm 2172-x64-trace.out fog-far vs Hunt far-clip relationship:
    // cretaceous13 dawn/day/dusk (1500/2000/2000) exceed default far (1267) and stay below max far (2879),
    // while night (1000) and all cretaceous24 slots (250..1000) sit inside min far (1151).
    PP_REQUIRE(findFixtureByStem("dawn").farScaled > defFar25.scaledDistance &&
               findFixtureByStem("dawn").farScaled < maxFar.scaledDistance);
    PP_REQUIRE(findFixtureByStem("day").farScaled > defFar25.scaledDistance &&
               findFixtureByStem("day").farScaled < maxFar.scaledDistance);
    PP_REQUIRE(findFixtureByStem("dusk").farScaled > defFar25.scaledDistance &&
               findFixtureByStem("dusk").farScaled < maxFar.scaledDistance);
    for (const char* insideStem : {"night", "dawn2", "day2", "dusk2", "night2"}) {
        PP_REQUIRE(findFixtureByStem(insideStem).farScaled < minFar0.scaledDistance);
    }

    // 3. SSMV / gallery far-clip math (0x004DC795..0x004DC7C6): far = (ssmvSpan - 2) << 7.
    const pp::StockFarClipResult ssmvMin = pp::computeSsmvFarClip(3, pp::kStockWorldScale);
    PP_REQUIRE(ssmvMin.span == 3 && ssmvMin.scaledInt == 128);
    PP_REQUIRE(ssmvMin.scaledDistance == 128.f && ssmvMin.rawMapDistance == 8.f);

    const pp::StockFarClipResult ssmv10 = pp::computeSsmvFarClip(10, 4.f);
    PP_REQUIRE(ssmv10.span == 10 && ssmv10.scaledInt == 1024);
    PP_REQUIRE(ssmv10.scaledDistance == 1024.f && ssmv10.rawMapDistance == 256.f && ssmv10.worldScale == 4.f);

    const pp::StockFarClipResult ssmvMax =
        pp::computeSsmvFarClip(pp::kStockMaxSafeSsmvSpan, pp::kStockWorldScale);
    PP_REQUIRE(ssmvMax.span == pp::kStockMaxSafeSsmvSpan);
    PP_REQUIRE(ssmvMax.scaledInt == 16777088);
    PP_REQUIRE(ssmvMax.scaledDistance == 16777088.f && ssmvMax.rawMapDistance == 1048568.f);
}

void testStockUiViewDistancePresets() {
    // 0x0044759D (2190-x64-trace.out) writes SGraphicsData[+0x2C] (gfx_landpop):
    //   arg 0 (UI LOW radio 0x943)  -> 8  (0x08) at 0x004475D0
    //   arg 1 (UI HIGH radio 0x942) -> 18 (0x12) at 0x004475F0
    // UI load check at 0x0049E35D compares [SGraphicsData+0x2C] against 10 (0x0A): <= 10 LOW, > 10 HIGH.
    PP_REQUIRE(pp::kStockUiLowLandpop == 8);
    PP_REQUIRE(pp::kStockUiHighLandpop == 18);
    PP_REQUIRE(pp::kStockUiLowLandpop <= 10);
    PP_REQUIRE(pp::kStockUiHighLandpop > 10);
    PP_REQUIRE(pp::kStockUiLowLandpop < pp::kStockUiHighLandpop);
    PP_REQUIRE(pp::kStockUiHighLandpop < pp::kStockConfigDefaultLandpop);
    PP_REQUIRE(pp::kStockUiHighLandpop < pp::kStockHuntFullByteLandpop);

    // Exact LOW preset clip values via existing stock clip formula (0x004F34BC..0x004F3533).
    PP_REQUIRE(pp::computeHuntSpan(pp::kStockUiLowLandpop) == 20);
    const pp::StockFarClipResult uiLow =
        pp::computeHuntFarClip(pp::kStockUiLowLandpop, pp::kStockWorldScale);
    const pp::StockFarClipResult uiLowFromSpan =
        pp::computeHuntFarClipFromSpan(20, pp::kStockWorldScale);
    PP_REQUIRE(uiLow.span == 20);
    PP_REQUIRE(uiLow.scaledInt == 1151);
    PP_REQUIRE(uiLow.scaledDistance == 1151.f);
    PP_REQUIRE(floatBits(uiLow.scaledDistance) == 0x448FE000u);
    PP_REQUIRE(uiLow.rawMapDistance == 71.9375f);
    PP_REQUIRE(floatBits(uiLow.rawMapDistance) == 0x428FE000u);
    PP_REQUIRE(uiLow.worldScale == pp::kStockWorldScale);
    PP_REQUIRE(uiLow.scaledInt == uiLowFromSpan.scaledInt &&
               uiLow.scaledDistance == uiLowFromSpan.scaledDistance &&
               uiLow.rawMapDistance == uiLowFromSpan.rawMapDistance);
    PP_REQUIRE(pp::convertStockDistance(
                   uiLow.scaledDistance, pp::StockDistanceUnit::ScaledWorld,
                   pp::StockDistanceUnit::RawMap, pp::kStockWorldScale) == 71.9375f);
    PP_REQUIRE(pp::convertStockDistance(
                   uiLow.rawMapDistance, pp::StockDistanceUnit::RawMap,
                   pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale) == 1151.f);

    // Exact HIGH preset clip values via existing stock clip formula (0x004F34BC..0x004F3533).
    PP_REQUIRE(pp::computeHuntSpan(pp::kStockUiHighLandpop) == 22);
    const pp::StockFarClipResult uiHigh =
        pp::computeHuntFarClip(pp::kStockUiHighLandpop, pp::kStockWorldScale);
    const pp::StockFarClipResult uiHighFromSpan =
        pp::computeHuntFarClipFromSpan(22, pp::kStockWorldScale);
    PP_REQUIRE(uiHigh.span == 22);
    PP_REQUIRE(uiHigh.scaledInt == 1267);
    PP_REQUIRE(uiHigh.scaledDistance == 1267.f);
    PP_REQUIRE(floatBits(uiHigh.scaledDistance) == 0x449E6000u);
    PP_REQUIRE(uiHigh.rawMapDistance == 79.1875f);
    PP_REQUIRE(floatBits(uiHigh.rawMapDistance) == 0x429E6000u);
    PP_REQUIRE(uiHigh.worldScale == pp::kStockWorldScale);
    PP_REQUIRE(uiHigh.scaledInt == uiHighFromSpan.scaledInt &&
               uiHigh.scaledDistance == uiHighFromSpan.scaledDistance &&
               uiHigh.rawMapDistance == uiHighFromSpan.rawMapDistance);
    PP_REQUIRE(pp::convertStockDistance(
                   uiHigh.scaledDistance, pp::StockDistanceUnit::ScaledWorld,
                   pp::StockDistanceUnit::RawMap, pp::kStockWorldScale) == 79.1875f);
    PP_REQUIRE(pp::convertStockDistance(
                   uiHigh.rawMapDistance, pp::StockDistanceUnit::RawMap,
                   pp::StockDistanceUnit::ScaledWorld, pp::kStockWorldScale) == 1267.f);

    // UI HIGH (18) matches HuntSetup ctor default (25) span/far, while remaining strictly below
    // the unclamped full-byte formula endpoint (255 -> span 50, 2879 scaled / 179.9375 raw).
    const pp::StockFarClipResult ctorDefault =
        pp::computeHuntFarClip(pp::kStockConfigDefaultLandpop, pp::kStockWorldScale);
    PP_REQUIRE(uiHigh.span == ctorDefault.span &&
               uiHigh.scaledInt == ctorDefault.scaledInt &&
               uiHigh.scaledDistance == ctorDefault.scaledDistance &&
               uiHigh.rawMapDistance == ctorDefault.rawMapDistance);

    const pp::StockFarClipResult fullByte =
        pp::computeHuntFarClip(pp::kStockHuntFullByteLandpop, pp::kStockWorldScale);
    PP_REQUIRE(fullByte.span == 50 && fullByte.scaledInt == 2879 && fullByte.rawMapDistance == 179.9375f);
    PP_REQUIRE(uiLow.scaledDistance < uiHigh.scaledDistance &&
               uiHigh.scaledDistance < fullByte.scaledDistance);

    // Non-16 caller worldScale preserves scaled far clip and divides rawMapDistance accordingly.
    const pp::StockFarClipResult uiLowScale4 = pp::computeHuntFarClip(pp::kStockUiLowLandpop, 4.f);
    PP_REQUIRE(uiLowScale4.span == 20 && uiLowScale4.scaledInt == 1151 &&
               uiLowScale4.scaledDistance == 1151.f && uiLowScale4.rawMapDistance == 287.75f &&
               uiLowScale4.worldScale == 4.f);
    const pp::StockFarClipResult uiHighScale4 = pp::computeHuntFarClip(pp::kStockUiHighLandpop, 4.f);
    PP_REQUIRE(uiHighScale4.span == 22 && uiHighScale4.scaledInt == 1267 &&
               uiHighScale4.scaledDistance == 1267.f && uiHighScale4.rawMapDistance == 316.75f &&
               uiHighScale4.worldScale == 4.f);

    // Relationship to stock skybox FOG-RangeFar values: cretaceous13 dawn/day/dusk exceed UI HIGH,
    // while night and all cretaceous24 slots remain inside UI LOW.
    PP_REQUIRE(findFixtureByStem("dawn").farScaled > uiHigh.scaledDistance);
    PP_REQUIRE(findFixtureByStem("day").farScaled > uiHigh.scaledDistance);
    PP_REQUIRE(findFixtureByStem("dusk").farScaled > uiHigh.scaledDistance);
    for (const char* insideStem : {"night", "dawn2", "day2", "dusk2", "night2"}) {
        PP_REQUIRE(findFixtureByStem(insideStem).farScaled < uiLow.scaledDistance);
    }
}

void testErrorPaths() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float fltMax = (std::numeric_limits<float>::max)();
    const float fltDenorm = std::numeric_limits<float>::denorm_min();
    const auto badUnit = static_cast<pp::StockDistanceUnit>(99u);
    const std::string embeddedNul("abc\0def", 7u);

    // 1. Unit and worldScale validation / distance conversion errors.
    PP_REQUIRE_THROWS(pp::validateStockDistanceUnit(badUnit));
    PP_REQUIRE_THROWS(pp::validateStockWorldScale(0.f));
    PP_REQUIRE_THROWS(pp::validateStockWorldScale(-16.f));
    PP_REQUIRE_THROWS(pp::validateStockWorldScale(qnan));
    PP_REQUIRE_THROWS(pp::validateStockWorldScale(inf));
    PP_REQUIRE_THROWS(pp::validateStockWorldScale(fltDenorm));

    PP_REQUIRE_THROWS(pp::convertStockDistance(10.f, badUnit, pp::StockDistanceUnit::RawMap, 16.f));
    PP_REQUIRE_THROWS(pp::convertStockDistance(10.f, pp::StockDistanceUnit::RawMap, badUnit, 16.f));
    PP_REQUIRE_THROWS(pp::convertStockDistance(qnan, pp::StockDistanceUnit::ScaledWorld, pp::StockDistanceUnit::RawMap, 16.f));
    PP_REQUIRE_THROWS(pp::convertStockDistance(inf, pp::StockDistanceUnit::ScaledWorld, pp::StockDistanceUnit::RawMap, 16.f));
    PP_REQUIRE_THROWS(pp::convertStockDistance(fltMax, pp::StockDistanceUnit::RawMap, pp::StockDistanceUnit::ScaledWorld, 16.f));

    // 2. FogParams and StockFogRuntimeMultipliers validation errors.
    PP_REQUIRE_THROWS(pp::validateStockFogParams({true, qnan, 100.f, {0.5f, 0.5f, 0.5f}}));
    PP_REQUIRE_THROWS(pp::validateStockFogParams({true, 0.f, inf, {0.5f, 0.5f, 0.5f}}));
    PP_REQUIRE_THROWS(pp::validateStockFogParams({true, -1.f, 100.f, {0.5f, 0.5f, 0.5f}}));
    PP_REQUIRE_THROWS(pp::validateStockFogParams({true, 100.f, 100.f, {0.5f, 0.5f, 0.5f}}));
    PP_REQUIRE_THROWS(pp::validateStockFogParams({true, 200.f, 100.f, {0.5f, 0.5f, 0.5f}}));
    PP_REQUIRE_THROWS(pp::validateStockFogParams({true, 0.f, fltDenorm, {0.5f, 0.5f, 0.5f}}));
    PP_REQUIRE_THROWS(pp::validateStockFogParams({true, 0.f, 100.f, {-0.01f, 0.5f, 0.5f}}));
    PP_REQUIRE_THROWS(pp::validateStockFogParams({true, 0.f, 100.f, {0.5f, 1.01f, 0.5f}}));
    PP_REQUIRE_THROWS(pp::validateStockFogParams({true, 0.f, 100.f, {0.5f, 0.5f, qnan}}));
    // Disabled fog with finite colors and non-increasing distances is valid.
    pp::validateStockFogParams({false, 100.f, 100.f, {0.f, 0.f, 0.f}});

    PP_REQUIRE_THROWS(pp::validateStockFogRuntimeMultipliers(pp::StockFogRuntimeMultipliers{}));
    PP_REQUIRE_THROWS(pp::validateStockFogRuntimeMultipliers(makeMultipliers({-0.1f, 1.f, 1.f}, 1.f)));
    PP_REQUIRE_THROWS(pp::validateStockFogRuntimeMultipliers(makeMultipliers({1.f, inf, 1.f}, 1.f)));
    PP_REQUIRE_THROWS(pp::validateStockFogRuntimeMultipliers(makeMultipliers({1.f, 1.f, 1.f}, -0.1f)));
    PP_REQUIRE_THROWS(pp::validateStockFogRuntimeMultipliers(makeMultipliers({1.f, 1.f, 1.f}, qnan)));

    // 3. Far-clip argument errors.
    PP_REQUIRE_THROWS(pp::computeHuntSpan(-1));
    PP_REQUIRE_THROWS(pp::computeHuntSpan(256));
    PP_REQUIRE_THROWS(pp::computeHuntFarClip(-1, 16.f));
    PP_REQUIRE_THROWS(pp::computeHuntFarClip(256, 16.f));
    PP_REQUIRE_THROWS(pp::computeHuntFarClipFromSpan(0, 16.f));
    PP_REQUIRE_THROWS(pp::computeHuntFarClipFromSpan(-5, 16.f));
    PP_REQUIRE_THROWS(pp::computeHuntFarClipFromSpan(pp::kStockMaxSafeHuntSpan + 1, 16.f));
    PP_REQUIRE_THROWS(pp::computeHuntFarClipFromSpan(20, 0.f));
    PP_REQUIRE_THROWS(pp::computeSsmvFarClip(2, 16.f));
    PP_REQUIRE_THROWS(pp::computeSsmvFarClip(-1, 16.f));
    PP_REQUIRE_THROWS(pp::computeSsmvFarClip(pp::kStockMaxSafeSsmvSpan + 1, 16.f));
    PP_REQUIRE_THROWS(pp::computeSsmvFarClip(10, -1.f));

    // 4. Raw STEX tag parsing and material tag errors.
    const std::array<std::string, 11> badRgbValues{{
        "",
        embeddedNul,
        "10",
        "10 20",
        "10 20 30 40",
        "10  20 30",
        " 10 20 30",
        "10 20 30 ",
        "-1 20 30",
        "256 20 30",
        "10 abc 30",
    }};
    for (const std::string& badRgb : badRgbValues) {
        // Malformed FOG-ColorRGB fails closed even when fogGateEnabled == false.
        PP_REQUIRE_THROWS(pp::parseStexFogTags({{"FOG-ColorRGB", badRgb}}, false));
        PP_REQUIRE_THROWS(pp::parseStexFogTags({{"FOG-WaterRGB", badRgb}}, true));
    }

    const std::array<std::string, 10> badRangeValues{{
        "",
        embeddedNul,
        "-1",
        "-0.01",
        "NaN",
        "inf",
        " 250",
        "250px",
        "1e",
        "1e40",
    }};
    for (const std::string& badNum : badRangeValues) {
        PP_REQUIRE_THROWS(pp::parseStexFogTags({{"FOG-RangeNear", badNum}}, true));
        PP_REQUIRE_THROWS(pp::parseStexFogTags({{"FOG-RangeFar", badNum}}, true));
    }

    // Invalid range pairs rejected when all 4 gates hold.
    PP_REQUIRE_THROWS(pp::parseStexFogTags({
        {"FOG-ColorRGB", "1 2 3"}, {"FOG-RangeNear", "1000"}, {"FOG-RangeFar", "1000"},
    }, true));
    PP_REQUIRE_THROWS(pp::parseStexFogTags({
        {"FOG-ColorRGB", "1 2 3"}, {"FOG-RangeNear", "1500"}, {"FOG-RangeFar", "1000"},
    }, true));

    // parseSkyboxFaceFogTags empty list and null pointer.
    PP_REQUIRE_THROWS(pp::parseSkyboxFaceFogTags({}, true));
    PP_REQUIRE_THROWS(pp::parseSkyboxFaceFogTags({nullptr}, true));

    // parseMaterialFogTag embedded NUL and applyMaterialFogToggle bad FogParams.
    PP_REQUIRE_THROWS(pp::parseMaterialFogTag({{"TXT-RSFog", embeddedNul}}));
    PP_REQUIRE_THROWS(pp::applyMaterialFogToggle(
        {true, 500.f, 500.f, {0.5f, 0.5f, 0.5f}}, pp::StockMaterialFogTag{}));

    // 5. Skybox stem, zone TOD slot parsing, selection, evaluation, and linear fog errors.
    PP_REQUIRE_THROWS(pp::makeStockSkyboxFaceStems(""));
    PP_REQUIRE_THROWS(pp::makeStockSkyboxFaceStems(embeddedNul));
    PP_REQUIRE_THROWS(pp::makeStockSkyboxFaceFilenames(""));

    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({{"MapBackgroundNum", ""}}));
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({{"MapBackgroundNum", "-1"}}));
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({{"MapBackgroundNum", "256"}}));
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({{"MapBackgroundNum", "five"}}));
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({{"MapBackgroundNum", "99999999999"}}));
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({{"MapBackgroundNum", "1"}})); // missing MapBackground00
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({
        {"MapBackgroundNum", "1"}, {"MapBackground00", ".stx"},
    })); // length <= 4
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({
        {"MapBackgroundNum", "1"}, {"MapBackground00", embeddedNul},
    }));
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({
        {"MapBackgroundNum", "1"}, {"MapBackground00", "day.stx"}, {"MapBackground00Start", "-1"},
    }));
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({
        {"MapBackgroundNum", "1"}, {"MapBackground00", "day.stx"}, {"MapBackground00Start", "1441"},
    }));
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({
        {"MapBackgroundNum", "1"}, {"MapBackground00", "day.stx"}, {"MapBackground00End", "1441"},
    }));
    PP_REQUIRE_THROWS(pp::parseZoneTodSlots({
        {"MapBackgroundNum", "1"}, {"MapBackground00", "day.stx"}, {"MapBackground00End", "12.5"},
    }));

    // validateStockTodSlotSpec and selectStockTodSlots bounds.
    pp::StockTodSlotSpec badSlot{};
    badSlot.skyboxStem = "";
    badSlot.startMinute = 0;
    badSlot.endMinute = 60;
    PP_REQUIRE_THROWS(pp::validateStockTodSlotSpec(badSlot));
    badSlot.skyboxStem = embeddedNul;
    PP_REQUIRE_THROWS(pp::validateStockTodSlotSpec(badSlot));
    badSlot.skyboxStem = "day";
    badSlot.startMinute = -1;
    PP_REQUIRE_THROWS(pp::validateStockTodSlotSpec(badSlot));
    badSlot.startMinute = 1441;
    badSlot.endMinute = 1500;
    PP_REQUIRE_THROWS(pp::validateStockTodSlotSpec(badSlot));
    badSlot.startMinute = 100;
    badSlot.endMinute = 100;
    PP_REQUIRE_THROWS(pp::validateStockTodSlotSpec(badSlot));
    badSlot.endMinute = 2881;
    PP_REQUIRE_THROWS(pp::validateStockTodSlotSpec(badSlot));

    const std::vector<pp::StockTodSlotSpec> validSlots =
        pp::parseZoneTodSlots(makeTrace2172ZoneTags(false));
    PP_REQUIRE_THROWS(pp::selectStockTodSlots(std::vector<pp::StockTodSlotSpec>{}, 0));
    PP_REQUIRE_THROWS(pp::selectStockTodSlots(std::vector<pp::StockTodSlotSpec>(256u, validSlots[0]), 0));
    PP_REQUIRE_THROWS(pp::selectStockTodSlots(validSlots, -1));
    PP_REQUIRE_THROWS(pp::selectStockTodSlots(validSlots, 86401));

    // evaluateStockTodFog errors: default NaN multipliers, channel > 255, startScale >= end, bad range.
    const std::vector<pp::StockTodFogEntry> c13 = buildTrace2172TodEntries(false, true);
    PP_REQUIRE_THROWS(pp::evaluateStockTodFog(
        c13, 43200, pp::StockFogRuntimeMultipliers{}, pp::StockDistanceUnit::ScaledWorld, 16.f));
    PP_REQUIRE_THROWS(pp::evaluateStockTodFog(
        c13, 43200, makeMultipliers({1.f, 1.f, 1.1f}, 1.f), pp::StockDistanceUnit::ScaledWorld, 16.f)); // 255 * 1.1 > 255
    PP_REQUIRE_THROWS(pp::evaluateStockTodFog(
        c13, 43200, makeMultipliers({1.f, 1.f, 1.f}, 8.f), pp::StockDistanceUnit::ScaledWorld, 16.f)); // 250 * 8 == 2000
    PP_REQUIRE_THROWS(pp::evaluateStockTodFog(
        c13, 43200, makeUnitMultipliers(), badUnit, 16.f));
    PP_REQUIRE_THROWS(pp::evaluateStockTodFog(
        c13, 43200, makeUnitMultipliers(), pp::StockDistanceUnit::ScaledWorld, 0.f));

    std::vector<pp::StockTodFogEntry> corrupted = c13;
    corrupted[0].fog.rangeNearScaled = 2000.f;
    corrupted[0].fog.rangeFarScaled = 2000.f;
    PP_REQUIRE_THROWS(pp::evaluateStockTodFog(
        corrupted, 43200, makeUnitMultipliers(), pp::StockDistanceUnit::ScaledWorld, 16.f));

    // evaluateStockLinearFog errors.
    const pp::FogParams okFog{true, 250.f, 2000.f, {0.5f, 0.5f, 0.5f}};
    PP_REQUIRE_THROWS(pp::evaluateStockLinearFog(okFog, 500.f, badUnit));
    PP_REQUIRE_THROWS(pp::evaluateStockLinearFog(okFog, qnan, pp::StockDistanceUnit::ScaledWorld));
    PP_REQUIRE_THROWS(pp::evaluateStockLinearFog(okFog, inf, pp::StockDistanceUnit::ScaledWorld));
    PP_REQUIRE_THROWS(pp::evaluateStockLinearFog(
        {true, 500.f, 500.f, {0.5f, 0.5f, 0.5f}}, 500.f, pp::StockDistanceUnit::ScaledWorld));
}

} // namespace

int main() {
    try {
        testBinaryConstantsAndHelpers();
        testRawStexFogAndMaterialTagParsing();
        testZoneTodParsingAndSelection();
        testScalingRuntimeMultipliersAndLinearFog();
        testStockFarClipMath();
        testStockUiViewDistancePresets();
        testErrorPaths();
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
    return 0;
}
