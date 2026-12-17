#include "core/zone.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Buf {
    std::vector<char> data;

    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    }
    void u32(std::uint32_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
    }
    void f32(float v) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &v, sizeof bits);
        u32(bits);
    }
    void raw(const char* p, std::size_t n) { data.insert(data.end(), p, p + n); }
    void raw(const std::vector<char>& v) { data.insert(data.end(), v.begin(), v.end()); }
    void zeros(std::size_t n) { data.insert(data.end(), n, '\0'); }
    void str(const std::string& s) {
        u16(static_cast<std::uint16_t>(s.size()));
        raw(s.data(), s.size());
    }
    void section(std::uint16_t type, std::uint32_t declared, const std::vector<char>& payload) {
        u16(type);
        u32(declared);
        raw(payload);
    }
};

std::uint32_t floatBits(float v) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

std::vector<char> encodeRecord20(
    std::uint8_t byte00,
    std::uint16_t word01,
    const std::array<std::uint32_t, 3>& dwords03,
    const std::array<std::uint8_t, 3>& bytes0F,
    const std::vector<std::string>& strings,
    const std::array<std::uint32_t, 3>& tailDwords00,
    const std::array<std::uint8_t, 3>& tailBytes0C,
    std::uint32_t tailDword0F) {
    Buf b;
    b.u8(byte00);
    b.u16(word01);
    for (auto v : dwords03) b.u32(v);
    for (auto v : bytes0F) b.u8(v);
    b.u8(static_cast<std::uint8_t>(strings.size()));
    for (const auto& s : strings) b.str(s);
    for (auto v : tailDwords00) b.u32(v);
    for (auto v : tailBytes0C) b.u8(v);
    b.u32(tailDword0F);
    return b.data;
}

std::vector<char> buildSyntheticZoneWithSection20(const std::vector<char>& payload20) {
    Buf b;
    b.raw("SMAP", 4);
    b.u8(2);
    b.u8(2);
    b.u32(1);
    b.u32(1);
    b.f32(16.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.zeros(14);
    b.u32(0);

    Buf s5;
    s5.u32(1);
    s5.str("PlayerStart");
    s5.f32(1.0f);
    s5.f32(1.0f);
    s5.f32(5.0f);
    s5.f32(0.0f);
    s5.f32(0.0f);
    s5.f32(0.0f);
    s5.zeros(29);
    b.section(5, static_cast<std::uint32_t>(s5.data.size() - 4u), s5.data);

    Buf zero4;
    zero4.u32(0);
    Buf zero8;
    zero8.u32(0);
    zero8.u32(0);
    Buf zero2;
    zero2.u16(0);
    Buf s18;
    s18.u32(1);
    s18.u16(0);
    const std::vector<char> empty21{0};

    b.section(7, 4, zero4.data);
    b.section(10, 4, zero4.data);
    b.section(12, 8, zero8.data);
    b.section(13, 4, zero4.data);
    b.section(15, 4, zero2.data);
    b.section(16, 4, zero4.data);
    b.section(18, 6, s18.data);
    b.section(20, static_cast<std::uint32_t>(payload20.size()), payload20);
    b.section(21, 1, empty21);
    b.section(22, 0, zero4.data);
    b.section(23, 4, zero4.data);
    b.u8(2);
    return b.data;
}

bool nearFloat(float a, float b, float tol = 1e-5f) {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tol;
}

bool nearPoint(const pp::Point& actual, float x, float y, float z, float tol = 1e-5f) {
    return nearFloat(actual.x, x, tol) && nearFloat(actual.y, y, tol) &&
           nearFloat(actual.z, z, tol);
}

bool isUnitPoint(const pp::Point& v, float tol = 1e-5f) {
    const double len = std::sqrt(double(v.x) * v.x + double(v.y) * v.y + double(v.z) * v.z);
    return std::isfinite(len) && std::abs(len - 1.0) <= tol;
}

template <typename Fn>
void expectThrowsRuntime(Fn&& fn, const char* label) {
    bool threw = false;
    try {
        fn();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    pp::require(threw, label);
}

struct ExpectedHuntRecord20 {
    std::uint8_t bodyIndex;
    std::uint16_t timeMinutes;
    std::array<std::uint32_t, 3> angleBits;
    std::array<std::uint8_t, 3> primaryRgb8;
    std::array<float, 3> tailFloats;
    const char* spritePath;
    pp::Point hypRayDir; // 2262-sun2111.out Section 5 under explicit Slot80Cos_Slot7cSin
};

void checkHuntSection20(const pp::ZoneMap& map, bool isCretaceous24) {
    const std::array<ExpectedHuntRecord20, 8> expected{{
        {0u, 360u, {0x3E860A89u, 0xBFBDE451u, 0xC0490FD8u},
         isCretaceous24 ? std::array<std::uint8_t, 3>{240u, 255u, 80u}
                        : std::array<std::uint8_t, 3>{228u, 180u, 255u},
         {0.75f, 5.0f, 0.4f}, "Models\\Celestial Models\\Sun.stx",
         pp::Point{-0.962250f, -0.084186f, 0.258818f}},
        {0u, 1080u, {0x3E860AADu, 0x3FBDE451u, 0xC0490FD8u},
         isCretaceous24 ? std::array<std::uint8_t, 3>{255u, 64u, 0u}
                        : std::array<std::uint8_t, 3>{255u, 192u, 32u},
         {0.75f, 5.0f, 0.4f}, "Models\\Celestial Models\\Sun.stx",
         pp::Point{0.962250f, -0.084186f, 0.258820f}},
        {0u, 0u, {0xC0384E89u, 0x332C7BAFu, 0xB3CC9B57u},
         isCretaceous24 ? std::array<std::uint8_t, 3>{16u, 0u, 0u}
                        : std::array<std::uint8_t, 3>{14u, 0u, 54u},
         {0.75f, 5.0f, 0.4f}, "Models\\Celestial Models\\Sun.stx",
         pp::Point{0.000000f, 0.965926f, 0.258819f}},
        {0u, 720u, {0x3E860A95u, 0xA8000000u, 0xC0490FDAu},
         isCretaceous24 ? std::array<std::uint8_t, 3>{221u, 185u, 69u}
                        : std::array<std::uint8_t, 3>{245u, 255u, 223u},
         {0.75f, 5.0f, 0.4f}, "Models\\Celestial Models\\Sun.stx",
         pp::Point{0.000000f, -0.965926f, 0.258819f}},
        {1u, 0u, {0x3F490FDAu, 0xB4ABC75Cu, 0xB3BD3A1Cu},
         isCretaceous24 ? std::array<std::uint8_t, 3>{32u, 0u, 4u}
                        : std::array<std::uint8_t, 3>{168u, 168u, 192u},
         {0.25f, 10.0f, 0.1f}, "models\\Celestial Models\\Moon.stx",
         pp::Point{0.000000f, -0.707107f, -0.707107f}},
        {1u, 1080u, {0x3F490FD9u, 0x3FBDE44Bu, 0x00000000u},
         isCretaceous24 ? std::array<std::uint8_t, 3>{128u, 33u, 0u}
                        : std::array<std::uint8_t, 3>{40u, 32u, 64u},
         {0.0f, 0.0f, 0.0f}, "models\\Celestial Models\\Moon.stx",
         pp::Point{-0.704416f, -0.061629f, -0.707107f}},
        {1u, 720u, {0x3F490FD6u, 0x40490FDAu, 0x33C3F59Bu},
         isCretaceous24 ? std::array<std::uint8_t, 3>{128u, 106u, 40u}
                        : std::array<std::uint8_t, 3>{48u, 87u, 96u},
         {0.0f, 0.0f, 0.0f}, "models\\Celestial Models\\Moon.stx",
         pp::Point{0.000000f, 0.707107f, -0.707107f}},
        {1u, 360u, {0x3F491013u, 0xBFBDE451u, 0xB6379467u},
         isCretaceous24 ? std::array<std::uint8_t, 3>{115u, 135u, 40u}
                        : std::array<std::uint8_t, 3>{128u, 102u, 64u},
         {0.0f, 0.0f, 0.0f}, "models\\Celestial Models\\Moon.stx",
         pp::Point{0.704412f, -0.061628f, -0.707111f}},
    }};

    const auto keys = map.timeLightKeys();
    pp::require(keys.size() == expected.size(), "hunt section 20 key count");
    for (std::size_t i = 0u; i < expected.size(); ++i) {
        const auto& k = keys[i];
        const auto& e = expected[i];
        pp::require(k.recordIndex == i && k.offset == map.records20[i].offset,
                    "hunt section 20 key index/offset");
        pp::require(k.bodyIndex == e.bodyIndex &&
                    k.runtimeBodyId == static_cast<std::uint8_t>(e.bodyIndex + 1u),
                    "hunt section 20 body ID");
        pp::require(k.timeMinutes == e.timeMinutes &&
                    k.timeSeconds == static_cast<std::uint32_t>(e.timeMinutes) * 60u,
                    "hunt section 20 key timestamp");
        pp::require(k.rawAngleBits == e.angleBits && k.anglesFinite,
                    "hunt section 20 raw angle bits");
        pp::require(k.primaryRgb8 == e.primaryRgb8, "hunt section 20 primary RGB8");
        for (std::size_t c = 0u; c < 3u; ++c) {
            pp::require(nearFloat(k.primaryRgb[c],
                                  static_cast<float>(static_cast<double>(e.primaryRgb8[c]) / 255.0),
                                  1e-6f),
                        "hunt section 20 scaled primary RGB");
            pp::require(nearFloat(k.tailFloats[c], e.tailFloats[c], 1e-6f),
                        "hunt section 20 tail floats");
        }
        pp::require(k.tailFloatsFinite &&
                    k.tailRgb8 == std::array<std::uint8_t, 3>{255u, 255u, 255u} &&
                    k.tailRgb == std::array<float, 3>{1.f, 1.f, 1.f},
                    "hunt section 20 tail RGB");
        pp::require(k.flags == 0x5u && k.enablesBillboard() && k.allocatesDirectionalLight(),
                    "hunt section 20 flags");
        pp::require(k.strings.size() == 1u && k.strings[0] == e.spritePath,
                    "hunt section 20 sprite string");

        // Default Unresolved trig order must never invent a world-space direction.
        pp::require(!pp::computeSection20Direction(k.anglesRad).has_value(),
                    "unresolved trig order must return nullopt");

        // Explicit Slot80Cos_Slot7cSin matches 2262-sun2111.out Section 5 vectors.
        const auto hypDir =
            pp::computeSection20Direction(k.anglesRad, pp::ZoneLightTrigOrder::Slot80Cos_Slot7cSin);
        pp::require(hypDir.has_value() && isUnitPoint(hypDir->rayDirection) &&
                    isUnitPoint(hypDir->toLightDirection),
                    "hunt section 20 hypothesis unit vector");
        pp::require(nearPoint(hypDir->rayDirection, e.hypRayDir.x, e.hypRayDir.y, e.hypRayDir.z, 1e-5f) &&
                    nearPoint(hypDir->toLightDirection, -e.hypRayDir.x, -e.hypRayDir.y, -e.hypRayDir.z, 1e-5f),
                    "hunt section 20 hypothesis direction vector");
    }

    const auto tracks = map.timeLightTracks();
    pp::require(tracks.size() == 2u, "hunt section 20 track count");
    pp::require(tracks[0].bodyIndex == 0u && tracks[0].runtimeBodyId == 1u &&
                tracks[0].bodyFlags == 0x5u && tracks[0].directionalLightSlot == 0 &&
                tracks[0].allocatesDirectionalLight() &&
                tracks[0].fileOrderIndices == std::vector<std::size_t>{0u, 1u, 2u, 3u},
                "hunt Sun track metadata");
    pp::require(tracks[1].bodyIndex == 1u && tracks[1].runtimeBodyId == 2u &&
                tracks[1].bodyFlags == 0x5u && tracks[1].directionalLightSlot == 1 &&
                tracks[1].allocatesDirectionalLight() &&
                tracks[1].fileOrderIndices == std::vector<std::size_t>{4u, 5u, 6u, 7u},
                "hunt Moon track metadata");
    for (const auto& track : tracks) {
        pp::require(track.keys.size() == 4u &&
                    track.keys[0].timeMinutes == 0u &&
                    track.keys[1].timeMinutes == 360u &&
                    track.keys[2].timeMinutes == 720u &&
                    track.keys[3].timeMinutes == 1080u,
                    "hunt track chronological key sort");
    }

    // Default (Unresolved) sampling at noon exposes exact raw keys and angles, no direction.
    const auto noonUnresolved = map.sampleTimeLights(43200);
    pp::require(noonUnresolved.size() == 2u, "hunt noon unresolved sample count");
    const auto& sunNoon = noonUnresolved[0];
    const auto& moonNoon = noonUnresolved[1];
    pp::require(sunNoon.bodyIndex == 0u && sunNoon.exactKeyMatch && !sunNoon.wrappedMidnight &&
                sunNoon.intervalFraction == 0.0 &&
                sunNoon.trigOrder == pp::ZoneLightTrigOrder::Unresolved &&
                !sunNoon.hasResolvedDirection() && !sunNoon.prevDirection.has_value() &&
                !sunNoon.nextDirection.has_value() &&
                sunNoon.prevKey.recordIndex == 3u && sunNoon.nextKey.recordIndex == 3u &&
                sunNoon.prevKey.rawAngleBits == expected[3].angleBits &&
                sunNoon.prevKey.primaryRgb8 == expected[3].primaryRgb8,
                "hunt Sun noon unresolved sample");
    pp::require(moonNoon.bodyIndex == 1u && moonNoon.exactKeyMatch && !moonNoon.wrappedMidnight &&
                moonNoon.intervalFraction == 0.0 && !moonNoon.hasResolvedDirection() &&
                moonNoon.prevKey.recordIndex == 6u &&
                moonNoon.prevKey.primaryRgb8 == expected[6].primaryRgb8,
                "hunt Moon noon unresolved sample");

    // Midnight 86400s normalizes cleanly to 0s exact match.
    const auto sunMidnight = map.sampleTimeLight(0u, 86400);
    pp::require(sunMidnight.has_value() && sunMidnight->timeOfDaySeconds == 0 &&
                sunMidnight->exactKeyMatch && !sunMidnight->wrappedMidnight &&
                sunMidnight->prevKey.recordIndex == 2u && !sunMidnight->hasResolvedDirection(),
                "hunt Sun 86400s midnight wrap normalization");

    // Between-key morning sample (09:00 = 32400s) and midnight-wrap sample (21:00 = 75600s).
    const auto sunMorning = map.sampleTimeLight(0u, 32400, pp::ZoneLightTrigOrder::Slot80Cos_Slot7cSin);
    pp::require(sunMorning.has_value() && !sunMorning->exactKeyMatch && !sunMorning->wrappedMidnight &&
                std::abs(sunMorning->intervalFraction - 0.5) < 1e-12 &&
                sunMorning->prevKey.timeMinutes == 360u && sunMorning->nextKey.timeMinutes == 720u &&
                sunMorning->hasResolvedDirection() &&
                isUnitPoint(sunMorning->direction->rayDirection) &&
                sunMorning->direction->toLightDirection.y > 0.5f,
                "hunt Sun 09:00 interpolated direction");

    const auto sunLateEvening = map.sampleTimeLight(0u, 75600, pp::ZoneLightTrigOrder::Slot80Cos_Slot7cSin);
    pp::require(sunLateEvening.has_value() && !sunLateEvening->exactKeyMatch &&
                sunLateEvening->wrappedMidnight &&
                std::abs(sunLateEvening->intervalFraction - 0.5) < 1e-12 &&
                sunLateEvening->prevKey.timeMinutes == 1080u &&
                sunLateEvening->nextKey.timeMinutes == 0u &&
                sunLateEvening->hasResolvedDirection() &&
                isUnitPoint(sunLateEvening->direction->rayDirection),
                "hunt Sun 21:00 midnight-wrap direction");

    // Alternate trig order produces a distinct unit vector at noon (never silently conflated).
    const auto sunNoonAlt = map.sampleTimeLight(0u, 43200, pp::ZoneLightTrigOrder::Slot80Sin_Slot7cCos);
    pp::require(sunNoonAlt.has_value() && sunNoonAlt->hasResolvedDirection() &&
                isUnitPoint(sunNoonAlt->direction->rayDirection) &&
                nearPoint(sunNoonAlt->direction->rayDirection, -0.965926f, 0.0f, 0.258819f, 1e-5f),
                "hunt Sun noon alternate trig order");

    // Missing body returns nullopt.
    pp::require(!map.sampleTimeLight(99u, 43200).has_value(), "hunt missing body returns nullopt");
}

void checkGallerySection20(const pp::ZoneMap& map) {
    // Gallery/SSMV (0050DF00) disables Section 20 directional lights at runtime; verify
    // structural Section 20 decoding and unresolved-default behavior without assuming
    // hunt-specific RGB or angle constants for trophy_gallery.ZON.
    const auto keys = map.timeLightKeys();
    pp::require(keys.size() == map.records20.size() && keys.size() == 8u,
                "gallery section 20 key count");
    for (std::size_t i = 0u; i < keys.size(); ++i) {
        const auto& k = keys[i];
        const auto& r = map.records20[i];
        pp::require(k.recordIndex == i && k.offset == r.offset &&
                    k.bodyIndex == r.byte00 &&
                    k.runtimeBodyId == static_cast<std::uint8_t>(r.byte00 + 1u) &&
                    k.timeMinutes == r.word01 &&
                    k.timeSeconds == static_cast<std::uint32_t>(r.word01) * 60u &&
                    k.rawAngleBits == r.dwords03 && k.primaryRgb8 == r.bytes0F &&
                    k.rawTailDwords == r.tailDwords00 && k.tailRgb8 == r.tailBytes0C &&
                    k.flags == r.tailDword0F && k.strings == r.strings,
                    "gallery section 20 raw key round-trip");
    }

    const auto tracks = map.timeLightTracks();
    std::size_t totalTrackKeys = 0u;
    std::size_t directionalTracks = 0u;
    for (const auto& track : tracks) {
        totalTrackKeys += track.keys.size();
        if (track.allocatesDirectionalLight()) {
            ++directionalTracks;
        }
        for (std::size_t j = 1u; j < track.keys.size(); ++j) {
            pp::require(track.keys[j - 1u].timeMinutes <= track.keys[j].timeMinutes,
                        "gallery track chronological order");
        }
    }
    pp::require(totalTrackKeys == keys.size(), "gallery tracks cover all records20");

    const auto samples = map.sampleTimeLights(43200);
    pp::require(samples.size() == directionalTracks, "gallery unresolved sample count");
    for (const auto& sample : samples) {
        pp::require(sample.trigOrder == pp::ZoneLightTrigOrder::Unresolved &&
                    !sample.hasResolvedDirection() && !sample.prevDirection.has_value() &&
                    !sample.nextDirection.has_value(),
                    "gallery unresolved sampling must not assume trig order");
    }
}

void checkSyntheticSection20() {
    // 1. Missing/empty Section 20 preserves existing behavior cleanly.
    {
        const std::vector<char> empty20{0};
        const auto bytes = buildSyntheticZoneWithSection20(empty20);
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);
        pp::require(map.records20.empty() && map.timeLightKeys().empty() &&
                    map.timeLightTracks().empty(),
                    "empty section 20 decoding");
        pp::require(!map.sampleTimeLight(0u, 43200).has_value() &&
                    map.sampleTimeLights(43200).empty() &&
                    map.sampleTimeLights(43200, pp::ZoneLightTrigOrder::Slot80Cos_Slot7cSin, false).empty(),
                    "empty section 20 sampling");
        expectThrowsRuntime([&]() { (void)map.sampleTimeLight(0u, -1); },
                            "empty section 20 rejects negative time");
        expectThrowsRuntime([&]() { (void)map.sampleTimeLights(86401); },
                            "empty section 20 rejects >86400 time");
        expectThrowsRuntime(
            [&]() {
                (void)map.sampleTimeLights(0, static_cast<pp::ZoneLightTrigOrder>(99));
            },
            "empty section 20 rejects invalid trig order");
    }

    // 2. Non-directional body (flags=0x1) vs directional body (flags=0x5), unsorted keys,
    //    midnight wrap without 0m key, single-key body, and bodyFlags from first record.
    {
        Buf p20;
        p20.u8(4);
        // Body 7 (non-directional billboard only, single key at 12:00).
        p20.raw(encodeRecord20(7u, 720u, {floatBits(0.f), floatBits(0.f), floatBits(0.f)},
                               {10u, 20u, 30u}, {"billboard.stx"},
                               {floatBits(1.f), floatBits(2.f), floatBits(3.f)},
                               {255u, 255u, 255u}, pp::kZoneTimeLightFlagBillboard));
        // Body 2 (directional, unsorted keys at 1080m then 360m, second record drops flag bit 2
        // to verify Hunt_Init 004DF892 keeps the first record's flags for the body).
        p20.raw(encodeRecord20(2u, 1080u, {floatBits(0.f), floatBits(0.f), floatBits(0.f)},
                               {200u, 100u, 0u}, {"sun.stx"},
                               {floatBits(0.f), floatBits(0.f), floatBits(0.f)},
                               {128u, 128u, 128u},
                               pp::kZoneTimeLightFlagBillboard | pp::kZoneTimeLightFlagDirectional));
        p20.raw(encodeRecord20(2u, 360u, {floatBits(0.f), floatBits(1.5707963f), floatBits(0.f)},
                               {0u, 200u, 100u}, {"sun.stx"},
                               {floatBits(0.f), floatBits(0.f), floatBits(0.f)},
                               {255u, 255u, 255u}, 0u));
        // Body 9 (directional with non-finite raw angle bits: ZoneMap must still load cleanly).
        p20.raw(encodeRecord20(9u, 0u, {0x7FC00001u, 0xFFFFFFFFu, 0x7F800000u},
                               {50u, 60u, 70u}, {},
                               {0x7FC00001u, floatBits(1.f), floatBits(2.f)},
                               {255u, 255u, 255u}, pp::kZoneTimeLightFlagDirectional));

        const auto bytes = buildSyntheticZoneWithSection20(p20.data);
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);
        const auto tracks = map.timeLightTracks();
        pp::require(tracks.size() == 3u, "synthetic track count");
        pp::require(tracks[0].bodyIndex == 7u && tracks[0].directionalLightSlot == -1 &&
                    !tracks[0].allocatesDirectionalLight(),
                    "synthetic billboard-only body slot");
        pp::require(tracks[1].bodyIndex == 2u && tracks[1].directionalLightSlot == 0 &&
                    tracks[1].bodyFlags == 0x5u && tracks[1].keys[0].timeMinutes == 360u &&
                    tracks[1].keys[1].timeMinutes == 1080u,
                    "synthetic directional body slot and first-record flags");
        pp::require(tracks[2].bodyIndex == 9u && tracks[2].directionalLightSlot == 1 &&
                    !tracks[2].keys[0].anglesFinite && !tracks[2].keys[0].tailFloatsFinite &&
                    tracks[2].keys[0].rawAngleBits[0] == 0x7FC00001u,
                    "synthetic non-finite key raw bits preserved");

        // directionalOnly=true returns bodies 2 and 9; directionalOnly=false returns all 3.
        pp::require(map.sampleTimeLights(0, pp::ZoneLightTrigOrder::Unresolved, true).size() == 2u &&
                    map.sampleTimeLights(0, pp::ZoneLightTrigOrder::Unresolved, false).size() == 3u,
                    "synthetic directionalOnly filter");

        // Single-key body at non-key timestamp returns exact constant key without NaN.
        const auto single = map.sampleTimeLight(7u, 18000, pp::ZoneLightTrigOrder::Slot80Cos_Slot7cSin);
        pp::require(single.has_value() && !single->exactKeyMatch && single->wrappedMidnight &&
                    single->intervalFraction == 0.0 && single->hasResolvedDirection() &&
                    nearPoint(single->direction->rayDirection, 0.f, -1.f, 0.f, 1e-5f),
                    "synthetic single-key track sampling");

        // Body 2 midnight wrap at 00:00 (0s) between 1080m (64800s) and 360m (21600s) -> f = 0.5.
        const auto wrap0 = map.sampleTimeLight(2u, 0, pp::ZoneLightTrigOrder::Slot80Cos_Slot7cSin);
        pp::require(wrap0.has_value() && !wrap0->exactKeyMatch && wrap0->wrappedMidnight &&
                    std::abs(wrap0->intervalFraction - 0.5) < 1e-12 &&
                    wrap0->prevKey.timeMinutes == 1080u && wrap0->nextKey.timeMinutes == 360u &&
                    wrap0->hasResolvedDirection() && isUnitPoint(wrap0->direction->rayDirection) &&
                    nearFloat(wrap0->primaryRgb[0], static_cast<float>(100.0 / 255.0), 1e-5f) &&
                    nearFloat(wrap0->primaryRgb[1], static_cast<float>(150.0 / 255.0), 1e-5f) &&
                    nearFloat(wrap0->primaryRgb[2], static_cast<float>(50.0 / 255.0), 1e-5f),
                    "synthetic midnight wrap without 0m key");

        // Body 9 with non-finite angles fails closed to nullopt direction even with explicit trig order.
        const auto nonFinite = map.sampleTimeLight(9u, 0, pp::ZoneLightTrigOrder::Slot80Cos_Slot7cSin);
        pp::require(nonFinite.has_value() && nonFinite->exactKeyMatch &&
                    !nonFinite->hasResolvedDirection() && !nonFinite->prevDirection.has_value() &&
                    nonFinite->prevKey.rawAngleBits[0] == 0x7FC00001u,
                    "synthetic non-finite angles fail closed");
    }

    // 3. Opposing-vector midpoint cancellation fails closed cleanly (no NaN / zero divide),
    //    and out-of-day key minute (>=1440) is rejected during sampling while raw decoding works.
    {
        pp::ZoneMap::TimeLightTrack cancelTrack{};
        cancelTrack.bodyIndex = 0u;
        cancelTrack.runtimeBodyId = 1u;
        cancelTrack.bodyFlags = pp::kZoneTimeLightFlagDirectional;
        cancelTrack.directionalLightSlot = 0;

        pp::ZoneMap::Record20 r0{};
        r0.word01 = 0u;
        r0.dwords03 = {floatBits(0.f), floatBits(0.f), floatBits(0.f)}; // ray (0, -1, 0)
        pp::ZoneMap::Record20 r1{};
        r1.word01 = 720u;
        r1.dwords03 = {floatBits(3.14159265f), floatBits(0.f), floatBits(0.f)}; // ray (0, +1, 0)
        cancelTrack.keys.push_back(pp::decodeSection20Key(r0, 0u));
        cancelTrack.keys.push_back(pp::decodeSection20Key(r1, 1u));

        const auto mid = pp::sampleTimeLightTrack(
            cancelTrack, 21600, pp::ZoneLightTrigOrder::Slot80Cos_Slot7cSin);
        pp::require(mid.has_value() && mid->prevDirection.has_value() &&
                    mid->nextDirection.has_value() && !mid->hasResolvedDirection(),
                    "antipodal direction cancellation fails closed");

        pp::ZoneMap::Record20 badMin{};
        badMin.word01 = 1440u;
        const auto decodedBad = pp::decodeSection20Key(badMin, 0u);
        pp::require(decodedBad.timeMinutes == 1440u && decodedBad.timeSeconds == 86400u,
                    "raw decode accepts arbitrary word01");
        pp::ZoneMap::TimeLightTrack badTrack{};
        badTrack.keys.push_back(decodedBad);
        expectThrowsRuntime([&]() { (void)pp::sampleTimeLightTrack(badTrack, 0); },
                            "sampling rejects key minute >= 1440");
    }
}

void check(const pp::fs::path& path, bool gallery, bool isCretaceous24) {
    pp::Reader reader(path);
    const pp::ZoneMap map(reader);
    pp::require(map.actors.size() == 28 && map.sections.size() == 12, "zone sections");
    pp::require(map.placements.size() == (gallery ? 18u : 41u), "zone placements");
    pp::require(map.vertices.size() == (gallery ? 4889u : 22598u) &&
                map.triangles.size() == (gallery ? 7789u : 43806u), "zone geometry");
    std::size_t links = 0, layers = 0;
    for (const auto& cell : map.cells) links += cell.size();
    for (const auto& face : map.triangles) layers += face.layers.size();
    pp::require(links == (gallery ? 17670u : 94337u) &&
                layers == (gallery ? 7789u : 105657u), "zone links or layers");
    const auto spawn = map.header.terrainStart();
    const auto starts = map.playerStarts();
    pp::require(starts.size() == 1 && starts[0].actorIndex == 0, "PlayerStart selection candidates");
    const auto& initial = starts.front();
    pp::require(initial.position.x == spawn.x && initial.position.z == spawn.z &&
                initial.position.y == 0.f && spawn.y != 0.f &&
                initial.angles.x == 0.f && initial.angles.y == 0.f && initial.angles.z == 0.f,
                "PlayerStart construction and stored height");
    const auto hits = map.surfaces(spawn.x, spawn.z);
    pp::require(hits.size() == 1 && hits[0].code == 7 &&
                hits[0].face == (gallery ? 2308u : 12808u), "spawn triangle");
    const auto gap = spawn.y - hits[0].y;
    pp::require(std::abs(gap - (gallery ? 10.357649 : 3.143102)) < 0.00001, "spawn height gap");
    const auto& indices = map.triangles.at(hits[0].face).vertices;
    std::set<unsigned> neighbors;
    for (unsigned i = 0; i < 3; ++i) {
        const auto& a = map.vertices.at(indices[i]).position;
        const auto& b = map.vertices.at(indices[(i + 1) % 3]).position;
        const auto mid = map.surfaces((double(a.x) + b.x) * .5, (double(a.z) + b.z) * .5);
        unsigned count = 0;
        for (const auto& surface : mid) {
            if (surface.code == 7 && std::abs(surface.y - (double(a.y) + b.y) * .5) < 1e-7) {
                ++count;
                if (surface.face != hits[0].face) neighbors.insert(surface.face);
            }
        }
        pp::require(count == 2 && neighbors.size() == i + 1, "spawn edge continuity");
    }
    const std::set<unsigned> expected = gallery ? std::set<unsigned>{2192, 2228, 2302}
                                                 : std::set<unsigned>{12803, 12809, 12815};
    pp::require(neighbors == expected, "spawn neighbors");
    if (gallery) {
        checkGallerySection20(map);
    } else {
        checkHuntSection20(map, isCretaceous24);
    }
    std::cout << path.filename() << " faces " << map.triangles.size() << " spawn gap " << gap << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        pp::require(argc == 2, "expected a private directory of ZON copies");
        const pp::fs::path dir(argv[1]);
        checkSyntheticSection20();
        check(dir / "cretaceous13.zon", false, false);
        check(dir / "cretaceous24.zon", false, true);
        check(dir / "trophy_gallery.ZON", true, false);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
