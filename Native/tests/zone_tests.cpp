#include "core/catalog.hpp"
#include "core/dino_placements.hpp"
#include "core/vegetation.hpp"
#include "core/zone.hpp"
#include "core/zone_placements.hpp"
#ifndef PP_PLACED_MODELS_CPU_ONLY
#define PP_PLACED_MODELS_CPU_ONLY 1
#endif
#include "renderer/placed_models.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

static_assert(std::is_same_v<decltype(pp::ZonePlacement::model), std::string>,
              "ZonePlacement::model must be std::string");
static_assert(std::is_same_v<decltype(pp::ZonePlacement::skin), std::string>,
              "ZonePlacement::skin must be std::string");
static_assert(std::is_same_v<decltype(pp::ZonePlacement::kind), std::string>,
              "ZonePlacement::kind must be std::string");
static_assert(std::is_same_v<decltype(pp::ZonePlacement::x), float>,
              "ZonePlacement::x must be float");
static_assert(std::is_same_v<decltype(pp::ZonePlacement::y), float>,
              "ZonePlacement::y must be float");
static_assert(std::is_same_v<decltype(pp::ZonePlacement::z), float>,
              "ZonePlacement::z must be float");
static_assert(std::is_same_v<decltype(pp::ZonePlacement::yawRadians), float>,
              "ZonePlacement::yawRadians must be float");
static_assert(std::is_same_v<decltype(pp::ZonePlacement::scale), float>,
              "ZonePlacement::scale must be float");
static_assert(std::is_same_v<decltype(pp::zonePlacements(std::declval<const pp::ZoneMap&>())),
                             std::vector<pp::ZonePlacement>>,
              "pp::zonePlacements(const ZoneMap&) must return std::vector<pp::ZonePlacement>");

static_assert(std::is_same_v<decltype(pp::decodeZoneVegetationLinks(std::declval<const pp::ZoneMap&>())),
                             std::vector<pp::VegetationModelLink>>,
              "decodeZoneVegetationLinks return type");
static_assert(std::is_same_v<decltype(pp::decodeZoneVegetationDefs(
                                 std::declval<const pp::ZoneMap&>(),
                                 std::declval<const std::vector<char>&>())),
                             std::vector<pp::VegetationRegionDef>>,
              "decodeZoneVegetationDefs(bytes) return type");
static_assert(std::is_same_v<decltype(pp::decodeZoneVegetationDefs(
                                 std::declval<const pp::ZoneMap&>(),
                                 std::declval<const pp::Reader&>())),
                             std::vector<pp::VegetationRegionDef>>,
              "decodeZoneVegetationDefs(Reader) return type");
static_assert(std::is_same_v<decltype(pp::decodeZoneActorTails(
                                 std::declval<const pp::ZoneMap&>(),
                                 std::declval<const std::vector<char>&>())),
                             std::vector<pp::ZoneActorTail>>,
              "decodeZoneActorTails(bytes) return type");
static_assert(std::is_same_v<decltype(pp::decodeZonePropPlacements(
                                 std::declval<const pp::ZoneMap&>(),
                                 std::declval<const std::vector<char>&>())),
                             std::vector<pp::ZonePlacement>>,
              "decodeZonePropPlacements return type");
static_assert(std::is_same_v<decltype(pp::resolveCatalogKind19SsmLink(
                                 std::declval<const pp::Catalog&>(),
                                 std::declval<std::string_view>())),
                             std::optional<pp::CatalogSsmLink>>,
              "resolveCatalogKind19SsmLink return type");
static_assert(std::is_same_v<decltype(pp::readSsmModelTag(
                                 std::declval<const std::vector<char>&>(),
                                 std::declval<std::string_view>())),
                             std::optional<std::string>>,
              "readSsmModelTag return type");
static_assert(std::is_same_v<decltype(pp::ssmClipsToWater(std::declval<const std::vector<char>&>())),
                             bool>,
              "ssmClipsToWater return type");
static_assert(std::is_same_v<decltype(pp::decodeZoneVegetation(
                                 std::declval<const pp::ZoneMap&>(),
                                 std::declval<const std::vector<char>&>(),
                                 std::declval<const pp::VegetationScatterOptions&>())),
                             pp::VegetationScatterResult>,
              "decodeZoneVegetation return type");
static_assert(std::is_same_v<decltype(pp::zoneVegetationPlacements(
                                 std::declval<const pp::ZoneMap&>(),
                                 std::declval<const std::vector<char>&>())),
                             std::vector<pp::ZonePlacement>>,
              "zoneVegetationPlacements return type");
static_assert(std::is_same_v<decltype(pp::zoneAllWorldPlacements(
                                 std::declval<const pp::ZoneMap&>(),
                                 std::declval<const std::vector<char>&>())),
                             std::vector<pp::ZonePlacement>>,
              "zoneAllWorldPlacements return type");

static_assert(static_cast<std::uint8_t>(pp::DinosaurSpecies::Unknown) == 0u &&
                  static_cast<std::uint8_t>(pp::DinosaurSpecies::Gastonia) == 2u &&
                  static_cast<std::uint8_t>(pp::DinosaurSpecies::Utahraptor) == 3u &&
                  static_cast<std::uint8_t>(pp::DinosaurSpecies::Styracosaurus) == 4u &&
                  static_cast<std::uint8_t>(pp::DinosaurSpecies::Iguanodon) == 5u &&
                  static_cast<std::uint8_t>(pp::DinosaurSpecies::Troodon) == 6u &&
                  static_cast<std::uint8_t>(pp::DinosaurSpecies::Triceratops) == 7u &&
                  static_cast<std::uint8_t>(pp::DinosaurSpecies::Quetzalcoatlus) == 8u &&
                  static_cast<std::uint8_t>(pp::DinosaurSpecies::Lambeosaurus) == 9u &&
                  static_cast<std::uint8_t>(pp::DinosaurSpecies::TRex) == 10u,
              "DinosaurSpecies enum IDs must match verified SZoneActor+0x1D8 values");
static_assert(std::is_same_v<decltype(pp::parseDinosaurSpecies(std::declval<std::string_view>())),
                             pp::DinosaurSpecies>,
              "parseDinosaurSpecies return type");
static_assert(std::is_same_v<decltype(pp::dinosaurSpeciesName(pp::DinosaurSpecies::TRex)),
                             std::string_view>,
              "dinosaurSpeciesName return type");
static_assert(std::is_same_v<decltype(pp::dinosaurSpeciesMissionBit(pp::DinosaurSpecies::TRex)),
                             std::uint32_t>,
              "dinosaurSpeciesMissionBit return type");
static_assert(std::is_same_v<decltype(pp::dinosaurScaleFromSize(100.f)), std::optional<float>>,
              "dinosaurScaleFromSize return type");
static_assert(std::is_same_v<decltype(pp::parseDinosaurActorIdentity(std::declval<std::string_view>())),
                             std::optional<pp::DinosaurActorIdentity>>,
              "parseDinosaurActorIdentity return type");
static_assert(std::is_same_v<decltype(pp::resolveDinosaurAnimalModel(
                                 std::declval<const pp::Catalog&>(), pp::DinosaurSpecies::TRex)),
                             std::optional<std::string>>,
              "resolveDinosaurAnimalModel return type");
static_assert(std::is_same_v<decltype(pp::resolveDinosaurTrophyModel(
                                 std::declval<const pp::Catalog&>(), pp::DinosaurSpecies::TRex, true)),
                             std::optional<std::string>>,
              "resolveDinosaurTrophyModel return type");
static_assert(std::is_same_v<decltype(pp::resolveDinosaurCatalogKind19Model(
                                 std::declval<const pp::Catalog&>(), std::declval<std::string_view>())),
                             std::optional<std::string>>,
              "resolveDinosaurCatalogKind19Model return type");
static_assert(std::is_same_v<decltype(pp::dinoPlacements(std::declval<const pp::ZoneMap&>())),
                             std::vector<pp::ZonePlacement>>,
              "dinoPlacements(ZoneMap) return type");
static_assert(std::is_same_v<decltype(pp::dinoPlacements(
                                 std::declval<const pp::ZoneMap&>(),
                                 std::declval<const pp::Catalog&>())),
                             std::vector<pp::ZonePlacement>>,
              "dinoPlacements(ZoneMap, Catalog) return type");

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

struct SyntheticActorSpec {
    std::string name;
    float fileX = 0.f;
    float fileZ = 0.f;
    float fileY = 0.f;
    std::array<float, 3> fields{};
};

std::vector<char> buildSyntheticZoneForPlacements(
    const std::vector<SyntheticActorSpec>& actors,
    const std::vector<std::string>& records7Names,
    const std::vector<std::pair<std::string, std::uint16_t>>& areas,
    const std::vector<std::string>& placementTable0,
    const std::vector<std::string>& placementTable1,
    const std::vector<std::pair<std::uint16_t, std::uint16_t>>& section13RequestsAndPoints) {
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
    s5.u32(static_cast<std::uint32_t>(actors.size()));
    for (const auto& a : actors) {
        s5.str(a.name);
        s5.f32(a.fileX);
        s5.f32(a.fileZ);
        s5.f32(a.fileY);
        s5.f32(a.fields[0]);
        s5.f32(a.fields[1]);
        s5.f32(a.fields[2]);
        s5.zeros(29);
    }
    b.section(5, static_cast<std::uint32_t>(s5.data.size() - 4u), s5.data);

    Buf s7;
    s7.u32(static_cast<std::uint32_t>(records7Names.size()));
    for (const auto& name : records7Names) {
        s7.zeros(4);
        s7.str(name);
        s7.zeros(40);
    }
    b.section(7, static_cast<std::uint32_t>(s7.data.size() - 11u * records7Names.size()), s7.data);

    Buf s10;
    s10.u32(static_cast<std::uint32_t>(areas.size()));
    for (const auto& area : areas) {
        s10.str(area.first);
        s10.u16(0);
        s10.zeros(8);
        s10.u16(area.second);
        s10.zeros(8u * area.second);
    }
    b.section(10, static_cast<std::uint32_t>(s10.data.size()), s10.data);

    Buf s12;
    s12.u32(static_cast<std::uint32_t>(placementTable0.size()));
    for (const auto& name : placementTable0) s12.str(name);
    s12.u32(static_cast<std::uint32_t>(placementTable1.size()));
    for (const auto& name : placementTable1) s12.str(name);
    b.section(12, static_cast<std::uint32_t>(s12.data.size()), s12.data);

    Buf s13;
    s13.u32(static_cast<std::uint32_t>(section13RequestsAndPoints.size()));
    const std::size_t totalChoices = placementTable0.size() + placementTable1.size();
    for (const auto& entry : section13RequestsAndPoints) {
        s13.u16(entry.first);
        s13.zeros(15);
        for (unsigned c = 0u; c < 10u; ++c) {
            const std::uint16_t choice =
                totalChoices > 0u ? static_cast<std::uint16_t>(c % totalChoices) : 0u;
            s13.u16(choice);
        }
        s13.zeros(58);
        s13.u16(entry.second);
        s13.zeros(8u * entry.second);
    }
    b.section(13, static_cast<std::uint32_t>(s13.data.size()), s13.data);

    Buf zero4;
    zero4.u32(0);
    Buf zero2;
    zero2.u16(0);
    Buf s18;
    s18.u32(1);
    s18.u16(0);
    const std::vector<char> emptySingle{0};

    b.section(15, 4, zero2.data);
    b.section(16, 4, zero4.data);
    b.section(18, 6, s18.data);
    b.section(20, 1, emptySingle);
    b.section(21, 1, emptySingle);
    b.section(22, 0, zero4.data);
    b.section(23, 4, zero4.data);
    b.u8(2);
    return b.data;
}

bool samePlacement(const pp::ZonePlacement& a, const pp::ZonePlacement& b) {
    return a.model == b.model &&
           a.skin == b.skin &&
           a.kind == b.kind &&
           floatBits(a.x) == floatBits(b.x) &&
           floatBits(a.y) == floatBits(b.y) &&
           floatBits(a.z) == floatBits(b.z) &&
           floatBits(a.yawRadians) == floatBits(b.yawRadians) &&
           floatBits(a.scale) == floatBits(b.scale);
}

void checkSyntheticPlacements() {
    // 1. PlayerStart-only zone with populated sections 7, 10, 12, and 13 must NOT invent
    //    any placements for sound emitters, territory/nest areas, or scatter regions.
    {
        const std::vector<SyntheticActorSpec> actors{
            {"PlayerStart", 10.f, 20.f, 30.f, {0.f, 0.f, 1.5f}},
        };
        const auto bytes = buildSyntheticZoneForPlacements(
            actors,
            {"Ambient-frogs02--20-0"},
            {{"Territory TRex", 4u}, {"Nest zone Gastonia", 4u}},
            {"billboard_bush"},
            {"tree_cycad", "tree_fern"},
            {{25u, 4u}});
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);
        pp::require(map.actors.size() == 1u && map.records7.size() == 1u &&
                    map.areas.size() == 2u && map.placementNames[0].size() == 1u &&
                    map.placementNames[1].size() == 2u && map.placements.size() == 1u,
                    "synthetic no-invention fixture counts");
        const auto decoded = pp::zonePlacements(map);
        pp::require(decoded.empty(), "must not invent placements from sections 7/10/12/13");
    }

    // 2. Mixed Section 5 actors: catalog kind-19 models (prop/tree/dinosaur) and direct .ssm
    //    references decode deterministically, while PlayerStart, non-19 catalog kinds,
    //    empty names, and non-model markers are excluded.
    {
        const std::vector<SyntheticActorSpec> actors{
            {"PlayerStart", 10.f, 20.f, 30.f, {0.f, 0.f, 1.89f}},
            {"Ambient-Fallen_log--19-0", 100.5f, 250.25f, 75.75f, {0.f, 0.f, -1.25f}},
            {"SeasonalModels-pine-models\\trees-19-0", 200.f, 300.f, 80.f, {0.f, 0.f, -0.0f}},
            {"Dinosaur-TRex--19-0", 300.f, 400.f, 90.f, {0.1f, 0.2f, 2.5f}},
            {"models\\animals\\gastonia.ssm", 400.f, 500.f, 95.f, {0.f, 0.f, 0.75f}},
            {"models\\trees\\cycad.SSM", 410.f, 510.f, 96.f, {0.f, 0.f, -0.5f}},
            {"file;props\\boulder.ssm", 420.f, 520.f, 97.f, {0.f, 0.f, 1.0f}},
            {"TestPlayerStart2", 1.f, 2.f, 3.f, {0.f, 0.f, 0.f}},
            {"Ambient-lava--20-0", 1.f, 2.f, 3.f, {0.f, 0.f, 0.f}},
            {"GroundTexture-dirt--24-0", 1.f, 2.f, 3.f, {0.f, 0.f, 0.f}},
            {"TrophyMarker01", 1.f, 2.f, 3.f, {0.f, 0.f, 0.f}},
            {"", 1.f, 2.f, 3.f, {0.f, 0.f, 0.f}},
            {"Ambient-rock-01--19-0", 50.f, 60.f, 70.f, {0.f, 0.f, 0.25f}},
        };
        const auto bytes = buildSyntheticZoneForPlacements(actors, {}, {}, {}, {}, {});
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);
        const auto decoded = pp::zonePlacements(map);
        pp::require(decoded.size() == 7u, "synthetic decoded placement count");

        pp::require(decoded[0].model == "Ambient-Fallen_log--19-0" &&
                    decoded[0].skin.empty() && decoded[0].kind == "prop" &&
                    decoded[0].x == 100.5f && decoded[0].y == 75.75f && decoded[0].z == 250.25f &&
                    decoded[0].yawRadians == -1.25f && decoded[0].scale == 1.f,
                    "synthetic prop placement");

        pp::require(decoded[1].model == "SeasonalModels-pine-models\\trees-19-0" &&
                    decoded[1].skin.empty() && decoded[1].kind == "tree" &&
                    decoded[1].x == 200.f && decoded[1].y == 80.f && decoded[1].z == 300.f &&
                    decoded[1].yawRadians == 0.f && !std::signbit(decoded[1].yawRadians) &&
                    decoded[1].scale == 1.f,
                    "synthetic tree catalog placement and -0 yaw normalization");

        pp::require(decoded[2].model == "Dinosaur-TRex--19-0" &&
                    decoded[2].skin.empty() && decoded[2].kind == "dinosaur" &&
                    decoded[2].x == 300.f && decoded[2].y == 90.f && decoded[2].z == 400.f &&
                    decoded[2].yawRadians == 2.5f && decoded[2].scale == 1.f,
                    "synthetic dinosaur catalog placement");

        pp::require(decoded[3].model == "models\\animals\\gastonia.ssm" &&
                    decoded[3].skin.empty() && decoded[3].kind == "dinosaur" &&
                    decoded[3].x == 400.f && decoded[3].y == 95.f && decoded[3].z == 500.f &&
                    decoded[3].yawRadians == 0.75f && decoded[3].scale == 1.f,
                    "synthetic dinosaur ssm placement");

        pp::require(decoded[4].model == "models\\trees\\cycad.SSM" &&
                    decoded[4].skin.empty() && decoded[4].kind == "tree" &&
                    decoded[4].x == 410.f && decoded[4].y == 96.f && decoded[4].z == 510.f &&
                    decoded[4].yawRadians == -0.5f && decoded[4].scale == 1.f,
                    "synthetic tree ssm placement");

        pp::require(decoded[5].model == "file;props\\boulder.ssm" &&
                    decoded[5].skin.empty() && decoded[5].kind == "prop" &&
                    decoded[5].x == 420.f && decoded[5].y == 97.f && decoded[5].z == 520.f &&
                    decoded[5].yawRadians == 1.0f && decoded[5].scale == 1.f,
                    "synthetic prop ssm placement");

        pp::require(decoded[6].model == "Ambient-rock-01--19-0" &&
                    decoded[6].skin.empty() && decoded[6].kind == "prop" &&
                    decoded[6].x == 50.f && decoded[6].y == 70.f && decoded[6].z == 60.f &&
                    decoded[6].yawRadians == 0.25f && decoded[6].scale == 1.f,
                    "synthetic hyphenated item name placement");

        // 3. Defensive fail-closed validation against mutated in-memory ZoneMap actors.
        {
            pp::ZoneMap badPos = map;
            badPos.actors[1].position.x = std::numeric_limits<float>::quiet_NaN();
            expectThrowsRuntime([&]() { (void)pp::zonePlacements(badPos); },
                                "zonePlacements rejects NaN actor position");
        }
        {
            pp::ZoneMap badInf = map;
            badInf.actors[1].position.y = std::numeric_limits<float>::infinity();
            expectThrowsRuntime([&]() { (void)pp::zonePlacements(badInf); },
                                "zonePlacements rejects Inf actor position");
        }
        {
            pp::ZoneMap badField = map;
            badField.actors[1].fields[2] = std::numeric_limits<float>::quiet_NaN();
            expectThrowsRuntime([&]() { (void)pp::zonePlacements(badField); },
                                "zonePlacements rejects NaN actor fields");
        }
        {
            pp::ZoneMap badNul = map;
            badNul.actors[1].name = std::string("Ambient-a\0b--19-0", 17u);
            expectThrowsRuntime([&]() { (void)pp::zonePlacements(badNul); },
                                "zonePlacements rejects embedded NUL in actor name");
        }
    }
}

struct SyntheticActorTailSpec {
    std::string name;
    float fileX = 0.f;
    float fileZ = 0.f;
    float fileY = 0.f;
    std::array<float, 3> fields{};
    float scale = 1.f;
    std::array<float, 2> skippedScales{1.f, 1.f};
    std::uint8_t flagsByte = 0u;
    std::uint32_t rawWord20 = 0u;
    std::uint32_t dword24 = 0u;
    std::uint32_t dword28 = 0u;
    std::uint32_t dword2C = 0u;
    std::optional<std::uint32_t> overrideScaleBits;
    std::optional<std::uint32_t> overrideSkipped0Bits;
};

struct SyntheticVegRegionSpec {
    std::uint16_t requests = 0u;
    std::uint32_t seed = 1u;
    std::uint8_t sideMode = 0u;
    std::array<std::uint8_t, 5> minScaleByte{128u, 128u, 128u, 128u, 128u};
    std::array<std::uint8_t, 5> maxScaleByte{128u, 128u, 128u, 128u, 128u};
    std::array<std::uint16_t, 5> primaryChoice{};
    std::array<std::uint16_t, 5> fallbackChoice{};
    std::array<float, 5> minYawRad{};
    std::array<float, 5> maxYawRad{};
    float maxOffsetDist = 0.f;
    std::uint8_t angleJitterDeg = 0u;
    float minSpacingHalf = 0.f;
    float falloffStartPct = 0.f;
    float falloffPullPct = 0.f;
    std::uint8_t closedLoop = 0u;
    std::vector<pp::VegetationPoint2D> points;
    std::optional<std::uint32_t> overrideMaxOffsetDistBits;
    std::optional<std::uint32_t> overridePoint0XBits;
};

struct SyntheticSurfaceLayer {
    std::uint8_t code = 0x07u;
    float y = 0.f;
};

std::vector<char> buildSyntheticZoneFull(
    std::uint32_t gridWidth,
    std::uint32_t gridHeight,
    float gridScale,
    const std::vector<SyntheticActorTailSpec>& actors,
    const std::vector<std::string>& placementTable0,
    const std::vector<std::string>& placementTable1,
    const std::vector<SyntheticVegRegionSpec>& vegRegions,
    const std::vector<SyntheticSurfaceLayer>& cell00Layers = {},
    const std::vector<std::string>& records7Names = {},
    const std::vector<std::pair<std::string, std::uint16_t>>& areas = {}) {
    Buf b;
    b.raw("SMAP", 4);
    b.u8(2);
    b.u8(2);
    b.u32(gridWidth);
    b.u32(gridHeight);
    b.f32(gridScale);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.zeros(14);
    b.u32(0);

    Buf s5;
    s5.u32(static_cast<std::uint32_t>(actors.size()));
    for (const auto& a : actors) {
        s5.str(a.name);
        s5.f32(a.fileX);
        s5.f32(a.fileZ);
        s5.f32(a.fileY);
        s5.f32(a.fields[0]);
        s5.f32(a.fields[1]);
        s5.f32(a.fields[2]);
        if (a.overrideScaleBits.has_value()) {
            s5.u32(*a.overrideScaleBits);
        } else {
            s5.f32(a.scale);
        }
        if (a.overrideSkipped0Bits.has_value()) {
            s5.u32(*a.overrideSkipped0Bits);
        } else {
            s5.f32(a.skippedScales[0]);
        }
        s5.f32(a.skippedScales[1]);
        s5.u8(a.flagsByte);
        s5.u32(a.rawWord20);
        s5.u32(a.dword24);
        s5.u32(a.dword28);
        s5.u32(a.dword2C);
    }
    b.section(5, static_cast<std::uint32_t>(s5.data.size() - 4u), s5.data);

    Buf s7;
    s7.u32(static_cast<std::uint32_t>(records7Names.size()));
    for (const auto& name : records7Names) {
        s7.zeros(4);
        s7.str(name);
        s7.zeros(40);
    }
    b.section(7, static_cast<std::uint32_t>(s7.data.size() - 11u * records7Names.size()), s7.data);

    Buf s10;
    s10.u32(static_cast<std::uint32_t>(areas.size()));
    for (const auto& area : areas) {
        s10.str(area.first);
        s10.u16(0);
        s10.zeros(8);
        s10.u16(area.second);
        s10.zeros(8u * area.second);
    }
    b.section(10, static_cast<std::uint32_t>(s10.data.size()), s10.data);

    Buf s12;
    s12.u32(static_cast<std::uint32_t>(placementTable0.size()));
    for (const auto& name : placementTable0) s12.str(name);
    s12.u32(static_cast<std::uint32_t>(placementTable1.size()));
    for (const auto& name : placementTable1) s12.str(name);
    b.section(12, static_cast<std::uint32_t>(s12.data.size()), s12.data);

    Buf s13;
    s13.u32(static_cast<std::uint32_t>(vegRegions.size()));
    for (const auto& r : vegRegions) {
        s13.u16(r.requests);
        s13.u32(r.seed);
        s13.u8(r.sideMode);
        for (std::uint8_t v : r.minScaleByte) s13.u8(v);
        for (std::uint8_t v : r.maxScaleByte) s13.u8(v);
        for (std::uint16_t v : r.primaryChoice) s13.u16(v);
        for (std::uint16_t v : r.fallbackChoice) s13.u16(v);
        for (float v : r.minYawRad) s13.f32(v);
        for (float v : r.maxYawRad) s13.f32(v);
        if (r.overrideMaxOffsetDistBits.has_value()) {
            s13.u32(*r.overrideMaxOffsetDistBits);
        } else {
            s13.f32(r.maxOffsetDist);
        }
        s13.u8(r.angleJitterDeg);
        s13.f32(r.minSpacingHalf);
        s13.f32(r.falloffStartPct);
        s13.f32(r.falloffPullPct);
        s13.u8(r.closedLoop);
        s13.u16(static_cast<std::uint16_t>(r.points.size()));
        for (std::size_t pIdx = 0u; pIdx < r.points.size(); ++pIdx) {
            if (pIdx == 0u && r.overridePoint0XBits.has_value()) {
                s13.u32(*r.overridePoint0XBits);
            } else {
                s13.f32(r.points[pIdx].x);
            }
            s13.f32(r.points[pIdx].z);
        }
    }
    b.section(13, static_cast<std::uint32_t>(s13.data.size()), s13.data);

    Buf zero2;
    zero2.u16(0);
    b.section(15, 4, zero2.data);

    // Section 16 vertices & Section 23 triangles for cell (0, 0) stacked surfaces.
    Buf s16;
    s16.u32(static_cast<std::uint32_t>(cell00Layers.size() * 4u));
    for (const auto& layer : cell00Layers) {
        const std::array<pp::Point, 4> quad{{
            {0.f, layer.y, 0.f},
            {gridScale, layer.y, 0.f},
            {gridScale, layer.y, gridScale},
            {0.f, layer.y, gridScale},
        }};
        for (const auto& pt : quad) {
            s16.f32(pt.x);
            s16.f32(pt.y);
            s16.f32(pt.z);
            s16.zeros(12);
        }
    }
    b.section(16, static_cast<std::uint32_t>(s16.data.size()), s16.data);

    const std::uint32_t totalCells = gridWidth * gridHeight;
    const std::uint32_t faceCount = static_cast<std::uint32_t>(cell00Layers.size() * 2u);
    Buf s18;
    s18.u32(totalCells);
    for (std::uint32_t c = 0u; c < totalCells; ++c) {
        if (c == 0u) {
            s18.u16(static_cast<std::uint16_t>(faceCount));
            for (std::uint32_t f = 0u; f < faceCount; ++f) {
                s18.u32(f);
            }
        } else {
            s18.u16(0u);
        }
    }
    b.section(18, static_cast<std::uint32_t>(s18.data.size()), s18.data);

    const std::vector<char> emptySingle{0};
    Buf zero4;
    zero4.u32(0);
    b.section(20, 1, emptySingle);
    b.section(21, 1, emptySingle);
    b.section(22, 0, zero4.data);

    Buf s23;
    s23.u32(faceCount);
    for (std::size_t li = 0u; li < cell00Layers.size(); ++li) {
        const std::uint32_t base = static_cast<std::uint32_t>(li * 4u);
        const std::array<std::array<std::uint32_t, 3>, 2> tris{{
            {base + 0u, base + 1u, base + 3u},
            {base + 1u, base + 2u, base + 3u},
        }};
        for (const auto& tri : tris) {
            s23.u8(0u);
            s23.u8(cell00Layers[li].code);
            s23.u32(3u);
            for (std::uint32_t v : tri) {
                s23.u32(v);
                s23.u8(255u);
                s23.u8(255u);
                s23.u8(255u);
            }
            s23.u8(0u); // 0 texture layers
        }
    }
    b.section(23, static_cast<std::uint32_t>(s23.data.size()), s23.data);
    b.u8(2);
    return b.data;
}

std::vector<char> buildSyntheticSsm(
    const std::vector<std::pair<std::string, std::string>>& modelTags,
    const std::vector<std::pair<std::string, std::string>>& groupTags = {},
    bool includeClip = true) {
    Buf b;
    b.raw("SSMO", 4);
    b.u32(1u);
    b.u16(3u); // vertices
    b.u16(1u); // triangles
    b.u16(1u); // materials
    b.u16(1u); // frameCount
    b.u16(includeClip ? 1u : 0u); // animations
    b.u16(1u); // groups
    b.u16(static_cast<std::uint16_t>(modelTags.size()));

    // 1 triangle (36 bytes).
    b.u16(0u);
    b.u16(1u);
    b.u16(2u);
    b.u16(0u);
    for (int i = 0; i < 6; ++i) b.f32(0.f);
    b.u16(0u);
    b.u16(0u);

    // 1 material.
    b.zeros(4);
    b.str("file;bark.stx");

    // 1 frame.
    b.zeros(8);
    b.str("frame0");
    b.u8(1u); // 1 group byte
    b.f32(0.f); b.f32(0.f); b.f32(0.f);
    b.f32(1.f); b.f32(0.f); b.f32(0.f);
    b.f32(0.f); b.f32(1.f); b.f32(0.f);

    // Optional animation clip.
    if (includeClip) {
        b.zeros(8);
        b.u16(1u);
        b.str("idle");
        b.u16(0u);
        b.f32(0.1f);
    }

    // 1 group with 1 skin and optional group tags.
    b.zeros(8);
    b.str("trunk");
    b.u16(1u);
    b.u16(0u);
    b.str("default");
    b.u16(static_cast<std::uint16_t>(groupTags.size()));
    if (!groupTags.empty()) {
        b.u8(0u);
        for (const auto& kv : groupTags) {
            b.str(kv.first);
            b.str(kv.second);
        }
    }

    // Model-level tags.
    if (!modelTags.empty()) {
        b.u8(0u);
        for (const auto& kv : modelTags) {
            b.str(kv.first);
            b.str(kv.second);
        }
    }
    return b.data;
}

struct SyntheticCatalogBuilder {
    Buf b;
    std::map<std::string, std::uint16_t> classSlots;
    std::uint16_t nextSlot = 1u;

    void text(const std::string& s) {
        pp::require(s.size() < 255u, "synthetic catalog text too long");
        b.u8(static_cast<std::uint8_t>(s.size()));
        b.raw(s.data(), s.size());
    }

    void begin(std::uint16_t rootCount) {
        b.zeros(4);
        b.u32(2u);
        b.u8(0u);
        text("Dino");
        text("1.0");
        text("");
        b.u16(0u);
        b.u16(rootCount);
    }

    std::uint16_t emitObjectHeader(const std::string& className) {
        const auto it = classSlots.find(className);
        if (it == classSlots.end()) {
            b.u16(0xFFFFu);
            const std::uint16_t schema =
                (className == "SCatalogItem" || className == "SFrame") ? 3u : 1u;
            b.u16(schema);
            b.u16(static_cast<std::uint16_t>(className.size()));
            b.raw(className.data(), className.size());
            classSlots[className] = nextSlot++;
        } else {
            b.u16(static_cast<std::uint16_t>(0x8000u | it->second));
        }
        return nextSlot++;
    }

    std::pair<std::uint16_t, std::vector<std::uint16_t>> emitKind22(
        const std::string& cat,
        const std::string& item,
        const std::string& subdir,
        const std::vector<std::pair<std::string, std::string>>& finders,
        const std::vector<std::uint16_t>& depIds = {}) {
        const std::uint16_t id = emitObjectHeader("SCatalogItem");
        b.u32(0u);
        b.u32(22u);
        text(cat);
        text(item);
        text(subdir);
        b.zeros(14);
        b.u32(1u);
        b.zeros(4);
        b.u16(static_cast<std::uint16_t>(finders.size()));
        std::vector<std::uint16_t> finderIds;
        finderIds.reserve(finders.size());
        for (const auto& f : finders) {
            finderIds.push_back(emitObjectHeader("SFileFinder"));
            text(f.first);
            text(f.second);
            b.zeros(12);
        }
        b.zeros(2);
        b.u16(static_cast<std::uint16_t>(depIds.size()));
        for (std::uint16_t dep : depIds) b.u16(dep);
        return {id, std::move(finderIds)};
    }

    std::uint16_t emitKind19(
        const std::string& cat,
        const std::string& item,
        const std::string& subdir,
        const std::vector<std::pair<std::string, std::string>>& frames,
        const std::vector<std::uint16_t>& depIds = {}) {
        const std::uint16_t id = emitObjectHeader("SCatalogItem");
        b.u32(0u);
        b.u32(19u);
        text(cat);
        text(item);
        text(subdir);
        b.zeros(14);
        b.u32(1u);
        text("");
        b.zeros(19);
        b.u16(static_cast<std::uint16_t>(frames.size()));
        for (const auto& fr : frames) {
            (void)emitObjectHeader("SModelFrame");
            text(fr.first);
            text(fr.second);
            b.zeros(22);
        }
        b.u16(static_cast<std::uint16_t>(depIds.size()));
        for (std::uint16_t dep : depIds) b.u16(dep);
        return id;
    }

    pp::Catalog finish() const {
        pp::Reader reader(b.data);
        return pp::Catalog(reader);
    }
};

void checkSyntheticVegetation() {
    // 1. Verified constants and VC6 MSVCRT LCG parity.
    {
        pp::require(pp::kVegetationWorldScale == 16.0f &&
                    pp::kVegetationHalfPi == 1.570795 &&
                    pp::kVegetationDegToRad == 0.0174532777778 &&
                    floatBits(pp::kVegetationHundredthF) == 0x3C23D70Au &&
                    pp::kVegetationInv255 == 1.0 / 255.0 &&
                    pp::kZoneActorStaticPropFlag == 0x80u &&
                    pp::kZoneActorPlayerStartFlag == 0x01u,
                    "vegetation verified constants");

        pp::MsvcrtLcg rng{};
        pp::require(rng.state == 1u, "MsvcrtLcg default seed");
        const std::array<std::int32_t, 5> expectedSeed1{41, 18467, 6334, 26500, 19169};
        for (std::int32_t v : expectedSeed1) {
            pp::require(rng.rand() == v, "MsvcrtLcg seed=1 VC6 sequence");
        }
        rng.srand(0u);
        pp::require(rng.rand() == 38 && rng.rand() == 7719, "MsvcrtLcg seed=0 VC6 sequence");
        rng.srand(1u);
        pp::require(rng.rand() == 41, "MsvcrtLcg deterministic re-seed");
    }

    // 2. SSMO v1 model tag reader and ClipToWater semantics.
    {
        const auto noTagBytes = buildSyntheticSsm({}, {{"ClipToWater", "False"}});
        {
            pp::Reader modelReader(noTagBytes);
            const pp::Model parsedModel(modelReader);
            pp::require(parsedModel.faces.size() == 1u, "synthetic SSM loads via pp::Model");
        }
        pp::Reader noTagReader(noTagBytes);
        pp::require(!pp::readSsmModelTag(noTagBytes, "ClipToWater").has_value() &&
                    !pp::readSsmModelTag(noTagReader, "ClipToWater").has_value() &&
                    pp::ssmClipsToWater(noTagBytes) &&
                    pp::ssmClipsToWater(noTagReader),
                    "SSM without ClipToWater model tag defaults to true and ignores group tags");

        const auto trueTagBytes = buildSyntheticSsm(
            {{"Author", "Test"}, {"cliptowater", "tRuE"}, {"ClipToWater", "False"}});
        const auto trueVal = pp::readSsmModelTag(trueTagBytes, "ClipToWater");
        pp::require(trueVal.has_value() && *trueVal == "tRuE" && pp::ssmClipsToWater(trueTagBytes),
                    "SSM ClipToWater=True case-insensitive first-match");

        const auto falseTagBytes = buildSyntheticSsm({{"ClipToWater", "False"}}, {}, false);
        pp::Reader falseReader(falseTagBytes);
        const auto falseVal = pp::readSsmModelTag(falseReader, "CLIPTOWATER");
        pp::require(falseVal.has_value() && *falseVal == "False" &&
                    !pp::ssmClipsToWater(falseTagBytes) && !pp::ssmClipsToWater(falseReader),
                    "SSM ClipToWater=False");

        const auto zeroTagBytes = buildSyntheticSsm({{"ClipToWater", "0"}});
        pp::require(!pp::ssmClipsToWater(zeroTagBytes), "SSM ClipToWater non-True evaluates false");

        // Malformed SSM rejections.
        {
            auto badSig = falseTagBytes;
            badSig[0] = 'X';
            expectThrowsRuntime([&]() { (void)pp::ssmClipsToWater(badSig); }, "SSM rejects wrong signature");
        }
        {
            auto badVer = falseTagBytes;
            badVer[4] = 2;
            expectThrowsRuntime([&]() { (void)pp::ssmClipsToWater(badVer); }, "SSM rejects version != 1");
        }
        {
            auto badCount = falseTagBytes;
            badCount[8] = 0;
            badCount[9] = 0;
            expectThrowsRuntime([&]() { (void)pp::ssmClipsToWater(badCount); }, "SSM rejects zero vertices");
        }
        {
            std::vector<char> trunc(falseTagBytes.begin(), falseTagBytes.end() - 1);
            expectThrowsRuntime([&]() { (void)pp::ssmClipsToWater(trunc); }, "SSM rejects truncation");
        }
        {
            auto trailing = falseTagBytes;
            trailing.push_back(0);
            expectThrowsRuntime([&]() { (void)pp::ssmClipsToWater(trailing); }, "SSM rejects trailing bytes");
        }
    }

    // 3. Catalog kind-19 -> SModelFrame -> kind-22 -> SFileFinder -> .ssm resolution.
    SyntheticCatalogBuilder catBuilder;
    catBuilder.begin(7u);
    const auto [k22AmbientId, k22AmbientFinders] = catBuilder.emitKind22(
        "ModelFiles", "Ambient", "",
        {
            {"ssm:rock01", "file;models\\props\\Haystack_Rock.SSM"},
            {"ssm:rock01_dup", "models/props/haystack_rock.ssm"},
            {"ssm:evil", "models\\..\\escape.ssm"},
            {"ssm:notssm", "models\\props\\rock.stx"},
            {"ssm:slash", "models\\props\\dir\\"},
            {"ssm:ambig", "models\\props\\rock_a.ssm"},
            {"ssm:ambig", "models\\props\\rock_b.ssm"},
        });
    const auto k19RockId = catBuilder.emitKind19(
        "Ambient", "Haystack_rock", "",
        {{"ModelFiles-Ambient--22-0", "rock01"}, {"ModelFiles-Ambient--22-0", "ssm:rock01_dup"}},
        {k22AmbientId});
    const auto k19EmptyContainerId = catBuilder.emitKind19(
        "Ambient", "EmptyContainerRock", "",
        {{"", "SSM:ROCK01"}},
        {k22AmbientId});
    (void)catBuilder.emitKind19(
        "Ambient", "TraversalRock", "",
        {{"ModelFiles-Ambient--22-0", "evil"}},
        {k22AmbientId});
    (void)catBuilder.emitKind19(
        "Ambient", "NonSsmRock", "",
        {{"ModelFiles-Ambient--22-0", "notssm"}},
        {k22AmbientId});
    (void)catBuilder.emitKind19(
        "Ambient", "SlashRock", "",
        {{"ModelFiles-Ambient--22-0", "slash"}},
        {k22AmbientId});
    (void)catBuilder.emitKind19(
        "Ambient", "AmbiguousRock", "",
        {{"ModelFiles-Ambient--22-0", "ambig"}},
        {k22AmbientId});
    const pp::Catalog vegCatalog = catBuilder.finish();

    {
        const auto resolved = pp::resolveCatalogKind19SsmLink(vegCatalog, "  ambient-haystack_rock--19-0 ");
        pp::require(resolved.has_value() &&
                    resolved->itemId == k19RockId &&
                    resolved->fileFinderId == k22AmbientFinders[0] &&
                    resolved->catalogKey == "ambient-haystack_rock--19-0" &&
                    resolved->authoredPath == "file;models\\props\\Haystack_Rock.SSM" &&
                    resolved->ssmBasename == "haystack_rock.ssm",
                    "resolveCatalogKind19SsmLink exact resolution and duplicate-same-basename tolerance");

        const auto resolvedEmptyCont =
            pp::resolveCatalogKind19SsmLink(vegCatalog, "Ambient-EmptyContainerRock--19-0");
        pp::require(resolvedEmptyCont.has_value() &&
                    resolvedEmptyCont->itemId == k19EmptyContainerId &&
                    resolvedEmptyCont->ssmBasename == "haystack_rock.ssm",
                    "resolveCatalogKind19SsmLink empty container matches dependency");

        pp::require(!pp::resolveCatalogKind19SsmLink(vegCatalog, "").has_value() &&
                    !pp::resolveCatalogKind19SsmLink(vegCatalog, "   ").has_value() &&
                    !pp::resolveCatalogKind19SsmLink(vegCatalog, "Ambient-a\nb--19-0").has_value() &&
                    !pp::resolveCatalogKind19SsmLink(vegCatalog, "Ambient-Missing--19-0").has_value() &&
                    !pp::resolveCatalogKind19SsmLink(vegCatalog, "Ambient-TraversalRock--19-0").has_value() &&
                    !pp::resolveCatalogKind19SsmLink(vegCatalog, "Ambient-NonSsmRock--19-0").has_value() &&
                    !pp::resolveCatalogKind19SsmLink(vegCatalog, "Ambient-SlashRock--19-0").has_value() &&
                    !pp::resolveCatalogKind19SsmLink(vegCatalog, "Ambient-AmbiguousRock--19-0").has_value(),
                    "resolveCatalogKind19SsmLink fails closed on unsafe/missing/ambiguous targets");
    }

    // 4. Section 12 links, Section 5 tails, scaled props, Section 13 defs & scatter.
    {
        const std::vector<SyntheticActorTailSpec> actors{
            {"PlayerStart", 10.f, 20.f, 30.f, {0.f, 0.f, 0.f}, 0.f, {0.f, 0.f},
             pp::kZoneActorPlayerStartFlag, 0u, 0u, 0u, 0u},
            {"Ambient-Haystack_rock--19-0", 12.5f, 34.5f, 56.5f, {0.f, 0.f, -0.0f}, 1.75f,
             {2.5f, 3.5f}, pp::kZoneActorStaticPropFlag, 0xABCD1234u, 0x11223344u, 0x55667788u,
             0x99AABBCCu},
            {"file;models\\props\\Boulder.SSM", 40.f, 50.f, 60.f, {0.f, 0.f, 1.25f}, 0.5f,
             {0.5f, 0.5f}, pp::kZoneActorStaticPropFlag, 0x00000007u, 1u, 2u, 3u},
            {"models\\..\\unsafe_prop.ssm", 45.f, 55.f, 65.f, {0.f, 0.f, -0.5f}, 2.25f,
             {2.25f, 2.25f}, pp::kZoneActorStaticPropFlag, 0u, 0u, 0u, 0u},
            {"Ambient-AmbiguousRock--19-0", 48.f, 58.f, 68.f, {0.f, 0.f, 0.25f}, 1.25f,
             {1.25f, 1.25f}, pp::kZoneActorStaticPropFlag, 0u, 0u, 0u, 0u},
            {"Ambient-frogs02--20-0", 1.f, 2.f, 3.f, {0.f, 0.f, 0.f}, 0.f, {0.f, 0.f}, 0u, 0u, 0u, 0u, 0u},
        };

        const std::vector<std::string> table0{
            "SeasonalModels-seaweed01--24-0",
        };
        const std::vector<std::string> table1{
            "models\\trees\\Models\\conifer.SSM",
            "file;models\\props\\coral_red.ssm",
            "models\\animals\\gastonia.ssm",
            "SeasonalModels-bush--19-0",
            "models\\..\\unsafe_tree.ssm",
            "unknown_prop_token",
        };

        // Def 0: exact deterministic single-request scatter on (10, 20) -> (50, 20) with seed=1.
        SyntheticVegRegionSpec def0{};
        def0.requests = 1u;
        def0.seed = 1u;
        def0.sideMode = 2u;
        def0.minScaleByte = {100u, 100u, 100u, 100u, 100u};
        def0.maxScaleByte = {100u, 100u, 100u, 100u, 100u};
        def0.primaryChoice = {1u, 1u, 1u, 1u, 1u};   // conifer.SSM
        def0.fallbackChoice = {2u, 2u, 2u, 2u, 2u};  // coral_red.ssm
        def0.minYawRad = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
        def0.maxYawRad = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
        def0.maxOffsetDist = 0.f;
        def0.angleJitterDeg = 0u;
        def0.minSpacingHalf = 0.f;
        def0.falloffStartPct = 25.f;
        def0.falloffPullPct = 50.f;
        def0.closedLoop = 1u;
        def0.points = {{10.f, 20.f}, {50.f, 20.f}};

        // Def 1: direct billboard (table 0, combinedId 0) inside cell (0, 0).
        SyntheticVegRegionSpec def1{};
        def1.requests = 2u;
        def1.seed = 7u;
        def1.sideMode = 2u;
        def1.minScaleByte = {120u, 120u, 120u, 120u, 120u};
        def1.maxScaleByte = {220u, 220u, 220u, 220u, 220u};
        def1.primaryChoice = {0u, 0u, 0u, 0u, 0u};
        def1.fallbackChoice = {1u, 1u, 1u, 1u, 1u};
        def1.minYawRad = {0.f, 0.f, 0.f, 0.f, 0.f};
        def1.maxYawRad = {6.28f, 6.28f, 6.28f, 6.28f, 6.28f};
        def1.maxOffsetDist = 0.f;
        def1.points = {{2.f, 2.f}, {8.f, 2.f}};

        // Def 2: min-spacing 3-attempt rejection on zero-length segment (accepts 1, drops 3).
        SyntheticVegRegionSpec def2{};
        def2.requests = 4u;
        def2.seed = 99u;
        def2.sideMode = 1u;
        def2.minScaleByte = {255u, 255u, 255u, 255u, 255u};
        def2.maxScaleByte = {255u, 255u, 255u, 255u, 255u};
        def2.primaryChoice = {2u, 2u, 2u, 2u, 2u}; // coral_red.ssm
        def2.fallbackChoice = {1u, 1u, 1u, 1u, 1u};
        def2.minYawRad = {0.f, 0.f, 0.f, 0.f, 0.f};
        def2.maxYawRad = {0.f, 0.f, 0.f, 0.f, 0.f};
        def2.maxOffsetDist = 0.f;
        def2.minSpacingHalf = 5.f;
        def2.points = {{4.f, 4.f}, {4.f, 4.f}};

        // Def 3: out-of-bounds segment (all 3 accepted 2D points skipped by bounds check).
        SyntheticVegRegionSpec def3{};
        def3.requests = 3u;
        def3.seed = 11u;
        def3.primaryChoice = {1u, 1u, 1u, 1u, 1u};
        def3.fallbackChoice = {1u, 1u, 1u, 1u, 1u};
        def3.points = {{-20.f, -20.f}, {-10.f, -20.f}};

        // Def 4: degenerate single-point region and zero-request region skip cleanly.
        SyntheticVegRegionSpec def4{};
        def4.requests = 2u;
        def4.primaryChoice = {1u, 1u, 1u, 1u, 1u};
        def4.fallbackChoice = {1u, 1u, 1u, 1u, 1u};
        def4.points = {{5.f, 5.f}};

        SyntheticVegRegionSpec def5{};
        def5.requests = 0u;
        def5.primaryChoice = {1u, 1u, 1u, 1u, 1u};
        def5.fallbackChoice = {1u, 1u, 1u, 1u, 1u};
        def5.points = {{2.f, 2.f}, {6.f, 2.f}};

        // Stacked surfaces in cell (0, 0) [0..10] x [0..10]:
        //   code 0x07 terrain at y=10 and y=20, code 0x43 water at y=25, code 0x05 other at y=30.
        const std::vector<SyntheticSurfaceLayer> layers{
            {0x07u, 10.f},
            {0x07u, 20.f},
            {0x43u, 25.f},
            {0x05u, 30.f},
        };

        const auto bytes = buildSyntheticZoneFull(
            10u, 10u, 10.f, actors, table0, table1, {def0, def1, def2, def3, def4, def5}, layers);
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);

        // Section 12 links.
        const auto links = pp::decodeZoneVegetationLinks(map);
        pp::require(links.size() == 7u, "synthetic section 12 link count");
        pp::require(links[0].combinedId == 0u && links[0].tableIndex == 0u &&
                    links[0].isDirectBillboard && links[0].kind == "billboard" &&
                    links[0].ssmBasename.empty(),
                    "synthetic table 0 billboard link");
        pp::require(links[1].combinedId == 1u && links[1].tableIndex == 1u &&
                    !links[1].isDirectBillboard && links[1].kind == "tree" &&
                    links[1].ssmBasename == "conifer.ssm",
                    "synthetic table 1 tree ssm link");
        pp::require(links[2].kind == "prop" && links[2].ssmBasename == "coral_red.ssm",
                    "synthetic table 1 file; prop ssm link");
        pp::require(links[3].kind == "dinosaur" && links[3].ssmBasename == "gastonia.ssm",
                    "synthetic table 1 animal ssm link");
        pp::require(links[4].kind == "tree" && links[4].ssmBasename.empty(),
                    "synthetic table 1 catalog tree link");
        pp::require(links[5].kind == "prop" && links[5].ssmBasename.empty(),
                    "synthetic table 1 traversal ssm rejected cleanly");
        pp::require(links[6].kind == "prop" && links[6].ssmBasename.empty(),
                    "synthetic table 1 unknown fallback prop link");

        // Section 5 actor tails (bytes and Reader overloads).
        const auto tails = pp::decodeZoneActorTails(map, bytes);
        const auto tailsFromReader = pp::decodeZoneActorTails(map, reader);
        pp::require(tails.size() == actors.size() && tailsFromReader.size() == tails.size(),
                    "synthetic actor tail count");
        pp::require(tails[0].actorIndex == 0u && tails[0].scale == 0.f &&
                    tails[0].flagsByte == pp::kZoneActorPlayerStartFlag,
                    "synthetic PlayerStart tail");
        pp::require(tails[1].actorIndex == 1u && tails[1].scale == 1.75f &&
                    tails[1].skippedScales[0] == 2.5f && tails[1].skippedScales[1] == 3.5f &&
                    tails[1].flagsByte == pp::kZoneActorStaticPropFlag &&
                    tails[1].word20 == 0x1234u && tails[1].dword24 == 0x11223344u &&
                    tails[1].dword28 == 0x55667788u && tails[1].dword2C == 0x99AABBCCu,
                    "synthetic prop tail exact fields and word20 low-16 mask");
        pp::require(tailsFromReader[1].scale == tails[1].scale &&
                    tailsFromReader[1].word20 == tails[1].word20 &&
                    tailsFromReader[1].dword2C == tails[1].dword2C,
                    "decodeZoneActorTails Reader overload parity");

        // Section 5 scaled prop placements (raw and catalog-resolved).
        const auto propsRaw = pp::decodeZonePropPlacements(map, reader);
        pp::require(propsRaw.size() == 4u, "synthetic scaled prop placement count");
        pp::require(propsRaw[0].model == "Ambient-Haystack_rock--19-0" &&
                    propsRaw[0].kind == "prop" && propsRaw[0].skin.empty() &&
                    propsRaw[0].x == 12.5f && propsRaw[0].y == 56.5f && propsRaw[0].z == 34.5f &&
                    propsRaw[0].yawRadians == 0.f && !std::signbit(propsRaw[0].yawRadians) &&
                    propsRaw[0].scale == 1.75f,
                    "synthetic scaled prop 0 raw");
        pp::require(propsRaw[1].model == "file;models\\props\\Boulder.SSM" &&
                    propsRaw[1].scale == 0.5f && propsRaw[1].yawRadians == 1.25f,
                    "synthetic scaled prop 1 raw");
        pp::require(propsRaw[2].model == "models\\..\\unsafe_prop.ssm" && propsRaw[2].scale == 2.25f &&
                    propsRaw[3].model == "Ambient-AmbiguousRock--19-0" && propsRaw[3].scale == 1.25f,
                    "synthetic scaled props 2 and 3 raw");

        const auto propsResolved = pp::decodeZonePropPlacements(map, bytes, &vegCatalog, true);
        pp::require(propsResolved.size() == 4u &&
                    propsResolved[0].model == "haystack_rock.ssm" &&
                    propsResolved[1].model == "boulder.ssm" &&
                    propsResolved[2].model == "models\\..\\unsafe_prop.ssm" &&
                    propsResolved[3].model == "Ambient-AmbiguousRock--19-0",
                    "synthetic scaled prop basename resolution with fail-closed fallbacks");

        // Section 13 full def round-trip.
        const auto defs = pp::decodeZoneVegetationDefs(map, bytes);
        const auto defsFromReader = pp::decodeZoneVegetationDefs(map, reader);
        pp::require(defs.size() == 6u && defsFromReader.size() == 6u, "synthetic section 13 def count");
        pp::require(defs[0].index == 0u && defs[0].requests == 1u && defs[0].seed == 1u &&
                    defs[0].sideMode == 2u && defs[0].minScaleByte == def0.minScaleByte &&
                    defs[0].maxScaleByte == def0.maxScaleByte &&
                    defs[0].primaryChoice == def0.primaryChoice &&
                    defs[0].fallbackChoice == def0.fallbackChoice &&
                    defs[0].minYawRad == def0.minYawRad && defs[0].maxYawRad == def0.maxYawRad &&
                    defs[0].maxOffsetDist == 0.f && defs[0].angleJitterDeg == 0u &&
                    defs[0].minSpacingHalf == 0.f && defs[0].falloffStartPct == 25.f &&
                    defs[0].falloffPullPct == 50.f && defs[0].closedLoop == 1u &&
                    defs[0].points.size() == 2u &&
                    defs[0].points[0].x == 10.f && defs[0].points[0].z == 20.f &&
                    defs[0].points[1].x == 50.f && defs[0].points[1].z == 20.f,
                    "synthetic section 13 def 0 exact round-trip");

        // Default scatter (billboards excluded, ZeroUnresolved Y, raw Section 12 model names).
        const auto scatter = pp::decodeZoneVegetation(map, reader);
        pp::require(scatter.totalRequests == 12u &&
                    scatter.totalAccepted2D == 7u && // def0:1 + def1:2 + def2:1 + def3:3 + def4:0 + def5:0
                    scatter.skippedOutOfBounds == 3u &&
                    scatter.skippedDirectBillboards == 2u &&
                    scatter.emittedObjects == 2u &&
                    scatter.emittedBillboards == 0u &&
                    scatter.instances.size() == 2u,
                    "synthetic scatter accounting");

        // Verify analytical exact coordinates & RNG slot for def 0 instance.
        pp::MsvcrtLcg refRng{};
        refRng.srand(1u);
        pp::require(refRng.rand() == 41, "def0 tPct draw");
        pp::require(refRng.rand() == 18467, "def0 segProbe draw");
        pp::require(refRng.rand() == 6334, "def0 segIdx draw");
        pp::require(refRng.rand() == 26500, "def0 falloffRoll draw");
        pp::require(refRng.rand() == 19169, "def0 revDir draw");
        (void)refRng.rand(); // jitter sign
        const std::uint8_t expectedDef0Slot = static_cast<std::uint8_t>(refRng.rand() % 5);
        const float expectedDef0X = (10.f - 50.f) * 41.f * pp::kVegetationHundredthF + 50.f;
        const float expectedNormScale0 = static_cast<float>(100.0 * pp::kVegetationInv255);

        const auto& i0 = scatter.instances[0];
        pp::require(i0.defIndex == 0u && i0.acceptedIndex == 0u &&
                    i0.slot == expectedDef0Slot && i0.primaryId == 1u && i0.fallbackId == 2u &&
                    i0.scaleByte == 100u && nearFloat(i0.normalizedScale, expectedNormScale0, 1e-7f) &&
                    i0.cellX == 3 && i0.cellZ == 2 && i0.densityCounter == 0u &&
                    !i0.isDirectBillboard && i0.clipToWater && !i0.hasResolvedY &&
                    i0.ssmBasename == "conifer.ssm" &&
                    i0.placement.model == "models\\trees\\Models\\conifer.SSM" &&
                    i0.placement.skin.empty() && i0.placement.kind == "tree" &&
                    floatBits(i0.placement.x) == floatBits(expectedDef0X) &&
                    nearFloat(i0.placement.x, 33.6f, 1e-4f) &&
                    i0.placement.y == 0.f && !std::signbit(i0.placement.y) &&
                    i0.placement.z == 20.f && i0.placement.yawRadians == 0.5f &&
                    floatBits(i0.placement.scale) == floatBits(i0.normalizedScale),
                    "synthetic def0 exact analytical scatter instance");

        const auto& i1 = scatter.instances[1];
        pp::require(i1.defIndex == 2u && i1.acceptedIndex == 0u && i1.primaryId == 2u &&
                    i1.scaleByte == 255u && nearFloat(i1.normalizedScale, 1.f, 1e-7f) &&
                    i1.cellX == 0 && i1.cellZ == 0 && i1.densityCounter == 1u &&
                    i1.ssmBasename == "coral_red.ssm" &&
                    i1.placement.x == 4.f && i1.placement.z == 4.f &&
                    i1.placement.y == 0.f && !i1.hasResolvedY,
                    "synthetic def2 min-spacing accepted instance");

        // Include direct billboards + useSsmBasenameAsModel + modelUnitScale.
        pp::VegetationScatterOptions bbOpts{};
        bbOpts.includeDirectBillboards = true;
        bbOpts.useSsmBasenameAsModel = true;
        bbOpts.modelUnitScale = 2.5f;
        const auto scatterBb = pp::decodeZoneVegetation(map, bytes, bbOpts);
        pp::require(scatterBb.skippedDirectBillboards == 0u &&
                    scatterBb.emittedObjects == 2u &&
                    scatterBb.emittedBillboards == 2u &&
                    scatterBb.instances.size() == 4u,
                    "synthetic includeDirectBillboards counts");
        pp::require(scatterBb.instances[0].placement.model == "conifer.ssm" &&
                    nearFloat(scatterBb.instances[0].placement.scale,
                              scatterBb.instances[0].normalizedScale * 2.5f, 1e-6f) &&
                    scatterBb.instances[0].densityCounter == 0u,
                    "synthetic basename model and modelUnitScale on object 0");
        pp::require(scatterBb.instances[1].isDirectBillboard &&
                    scatterBb.instances[1].placement.model == "SeasonalModels-seaweed01--24-0" &&
                    scatterBb.instances[1].placement.kind == "billboard" &&
                    scatterBb.instances[1].densityCounter == 0u &&
                    scatterBb.instances[1].scaleByte >= 120u &&
                    scatterBb.instances[1].scaleByte < 220u &&
                    scatterBb.instances[1].placement.yawRadians >= 0.f &&
                    scatterBb.instances[1].placement.yawRadians < 6.0f &&
                    scatterBb.instances[2].isDirectBillboard &&
                    scatterBb.instances[2].densityCounter == 1u &&
                    !scatterBb.instances[3].isDirectBillboard &&
                    scatterBb.instances[3].placement.model == "coral_red.ssm" &&
                    scatterBb.instances[3].densityCounter == 1u,
                    "synthetic independent billboard/object density counters and scale/yaw spans");

        // Height policies & ClipToWater wired via ssmClipsToWater().
        const auto coniferSsm = buildSyntheticSsm({});
        const auto coralSsm = buildSyntheticSsm({{"ClipToWater", "False"}});

        pp::VegetationScatterOptions lowOpts{};
        lowOpts.heightPolicy = pp::VegetationHeightPolicy::TerrainCode07Lowest;
        const auto lowScatter = pp::decodeZoneVegetation(map, bytes, lowOpts);
        pp::require(!lowScatter.instances[0].hasResolvedY && lowScatter.instances[0].placement.y == 0.f &&
                    lowScatter.instances[1].hasResolvedY && lowScatter.instances[1].placement.y == 10.f,
                    "TerrainCode07Lowest selects y=10 in cell (0,0) and leaves empty cell unresolved");

        pp::VegetationScatterOptions highOpts{};
        highOpts.heightPolicy = pp::VegetationHeightPolicy::TerrainCode07Highest;
        const auto highScatter = pp::decodeZoneVegetation(map, bytes, highOpts);
        pp::require(highScatter.instances[1].hasResolvedY && highScatter.instances[1].placement.y == 20.f,
                    "TerrainCode07Highest selects y=20 ignoring water/other codes");

        // TerrainCode07OrWater with clipToWater=true vs clipToWater=false for coral_red.ssm.
        pp::VegetationScatterOptions waterTrueOpts{};
        waterTrueOpts.heightPolicy = pp::VegetationHeightPolicy::TerrainCode07OrWater;
        waterTrueOpts.clipToWaterByLowerBasename["conifer.ssm"] = pp::ssmClipsToWater(coniferSsm);
        const auto waterTrueScatter = pp::decodeZoneVegetation(map, bytes, waterTrueOpts);
        pp::require(waterTrueScatter.instances[1].clipToWater &&
                    waterTrueScatter.instances[1].hasResolvedY &&
                    waterTrueScatter.instances[1].placement.y == 25.f,
                    "TerrainCode07OrWater picks water y=25 when clipToWater is true");

        pp::VegetationScatterOptions waterFalseOpts = waterTrueOpts;
        waterFalseOpts.clipToWaterByLowerBasename["coral_red.ssm"] = pp::ssmClipsToWater(coralSsm);
        const auto waterFalseScatter = pp::decodeZoneVegetation(map, bytes, waterFalseOpts);
        pp::require(!waterFalseScatter.instances[1].clipToWater &&
                    waterFalseScatter.instances[1].hasResolvedY &&
                    waterFalseScatter.instances[1].placement.y == 20.f,
                    "TerrainCode07OrWater picks terrain y=20 when ClipToWater=False");

        // customHeightQuery overrides heightPolicy and normalizes -0.0f.
        pp::VegetationScatterOptions customOpts{};
        customOpts.heightPolicy = pp::VegetationHeightPolicy::TerrainCode07Highest;
        customOpts.clipToWaterByLowerBasename["coral_red.ssm"] = false;
        std::size_t queryCalls = 0u;
        customOpts.customHeightQuery = [&](float qx, float qz, bool qClip) -> std::optional<float> {
            ++queryCalls;
            if (!qClip) {
                pp::require(qx == 4.f && qz == 4.f, "customHeightQuery args for coral");
                return -0.0f;
            }
            return 42.5f;
        };
        const auto customScatter = pp::decodeZoneVegetation(map, bytes, customOpts);
        pp::require(queryCalls == 2u &&
                    customScatter.instances[0].hasResolvedY &&
                    customScatter.instances[0].placement.y == 42.5f &&
                    customScatter.instances[1].hasResolvedY &&
                    customScatter.instances[1].placement.y == 0.f &&
                    !std::signbit(customScatter.instances[1].placement.y),
                    "customHeightQuery override and -0.0f normalization");

        // Convenience wrappers zoneVegetationPlacements and zoneAllWorldPlacements.
        const auto vegOnly = pp::zoneVegetationPlacements(map, reader);
        pp::require(vegOnly.size() == scatter.instances.size(), "zoneVegetationPlacements size");
        for (std::size_t i = 0u; i < vegOnly.size(); ++i) {
            pp::require(samePlacement(vegOnly[i], scatter.instances[i].placement),
                        "zoneVegetationPlacements parity");
        }
        const auto allWorld = pp::zoneAllWorldPlacements(map, reader, {}, &vegCatalog, true);
        pp::require(allWorld.size() == propsResolved.size() + vegOnly.size(),
                    "zoneAllWorldPlacements combined size");
        for (std::size_t i = 0u; i < propsResolved.size(); ++i) {
            pp::require(samePlacement(allWorld[i], propsResolved[i]),
                        "zoneAllWorldPlacements Section 5 prefix order");
        }
        for (std::size_t i = 0u; i < vegOnly.size(); ++i) {
            pp::require(samePlacement(allWorld[propsResolved.size() + i], vegOnly[i]),
                        "zoneAllWorldPlacements Section 13 suffix order");
        }

        // Invalid options and corrupted ZoneMap / buffer rejections.
        {
            pp::VegetationScatterOptions badPol{};
            badPol.heightPolicy = static_cast<pp::VegetationHeightPolicy>(99);
            expectThrowsRuntime([&]() { (void)pp::decodeZoneVegetation(map, bytes, badPol); },
                                "decodeZoneVegetation rejects invalid heightPolicy");
        }
        {
            pp::VegetationScatterOptions badScale{};
            badScale.modelUnitScale = 0.f;
            expectThrowsRuntime([&]() { (void)pp::decodeZoneVegetation(map, bytes, badScale); },
                                "decodeZoneVegetation rejects zero modelUnitScale");
            badScale.modelUnitScale = std::numeric_limits<float>::quiet_NaN();
            expectThrowsRuntime([&]() { (void)pp::decodeZoneVegetation(map, bytes, badScale); },
                                "decodeZoneVegetation rejects NaN modelUnitScale");
        }
        {
            pp::ZoneMap badLinksMap = map;
            badLinksMap.placementNames[0][0] = std::string("bad\0name", 8u);
            expectThrowsRuntime([&]() { (void)pp::decodeZoneVegetationLinks(badLinksMap); },
                                "decodeZoneVegetationLinks rejects embedded NUL in table 0");
        }
        {
            pp::ZoneMap badLinksMap = map;
            badLinksMap.placementNames[1][0] = std::string("bad\0ssm", 7u);
            expectThrowsRuntime([&]() { (void)pp::decodeZoneVegetationLinks(badLinksMap); },
                                "decodeZoneVegetationLinks rejects embedded NUL in table 1");
        }
        {
            pp::ZoneMap noSec5 = map;
            noSec5.sections.erase(
                std::remove_if(noSec5.sections.begin(), noSec5.sections.end(),
                               [](const pp::ZoneMap::Section& s) { return s.type == 5u; }),
                noSec5.sections.end());
            expectThrowsRuntime([&]() { (void)pp::decodeZoneActorTails(noSec5, bytes); },
                                "decodeZoneActorTails rejects missing section 5");
        }
        {
            pp::ZoneMap noSec13 = map;
            noSec13.sections.erase(
                std::remove_if(noSec13.sections.begin(), noSec13.sections.end(),
                               [](const pp::ZoneMap::Section& s) { return s.type == 13u; }),
                noSec13.sections.end());
            expectThrowsRuntime([&]() { (void)pp::decodeZoneVegetationDefs(noSec13, bytes); },
                                "decodeZoneVegetationDefs rejects missing section 13");
        }
        {
            std::vector<char> shortBuf(bytes.begin(), bytes.begin() + 64);
            expectThrowsRuntime([&]() { (void)pp::decodeZoneActorTails(map, shortBuf); },
                                "decodeZoneActorTails rejects truncated buffer");
            expectThrowsRuntime([&]() { (void)pp::decodeZoneVegetationDefs(map, shortBuf); },
                                "decodeZoneVegetationDefs rejects truncated buffer");
        }
        {
            pp::ZoneMap badReq = map;
            badReq.placements[0].requests = 999u;
            expectThrowsRuntime([&]() { (void)pp::decodeZoneVegetationDefs(badReq, bytes); },
                                "decodeZoneVegetationDefs rejects mismatched requests");
        }
        {
            pp::ZoneMap badActor = map;
            badActor.actors[1].name = "Mismatch";
            expectThrowsRuntime([&]() { (void)pp::decodeZoneActorTails(badActor, bytes); },
                                "decodeZoneActorTails rejects mismatched actor name");
        }
    }

    // 5. SideMode (0/1/2), radial falloff pull, and non-finite/non-positive rejections in raw bytes.
    {
        const std::vector<SyntheticActorTailSpec> baseActors{
            {"PlayerStart", 10.f, 10.f, 10.f, {0.f, 0.f, 0.f}},
        };
        const std::vector<std::string> treeTable{"models\\trees\\conifer.ssm"};

        auto runSide = [&](std::uint8_t sideMode, float falloffStart, float falloffPull) {
            SyntheticVegRegionSpec def{};
            def.requests = 24u;
            def.seed = 42u;
            def.sideMode = sideMode;
            def.primaryChoice = {0u, 0u, 0u, 0u, 0u};
            def.fallbackChoice = {0u, 0u, 0u, 0u, 0u};
            def.maxOffsetDist = 20.f;
            def.falloffStartPct = falloffStart;
            def.falloffPullPct = falloffPull;
            def.points = {{10.f, 50.f}, {50.f, 50.f}};
            const auto b = buildSyntheticZoneFull(10u, 10u, 10.f, baseActors, {}, treeTable, {def});
            pp::Reader r(b);
            const pp::ZoneMap m(r);
            return pp::decodeZoneVegetation(m, b);
        };

        const auto side1 = runSide(1u, 0.f, 0.f);
        const auto side2 = runSide(2u, 0.f, 0.f);
        const auto side0 = runSide(0u, 0.f, 0.f);
        const auto side2Pulled = runSide(2u, 100.f, 100.f);
        pp::require(side1.instances.size() == 24u && side2.instances.size() == 24u &&
                    side0.instances.size() == 24u && side2Pulled.instances.size() == 24u,
                    "sideMode scatter counts");

        bool sawNeg1 = false, sawPos2 = false, sawNeg0 = false, sawPos0 = false;
        double sumDistNoPull = 0.0, sumDistPulled = 0.0;
        for (std::size_t i = 0u; i < 24u; ++i) {
            pp::require(side1.instances[i].placement.z <= 50.f, "sideMode=1 offsets to -Z side");
            if (side1.instances[i].placement.z < 50.f) sawNeg1 = true;
            pp::require(side2.instances[i].placement.z >= 50.f, "sideMode=2 offsets to +Z side");
            if (side2.instances[i].placement.z > 50.f) sawPos2 = true;
            if (side0.instances[i].placement.z < 50.f) sawNeg0 = true;
            if (side0.instances[i].placement.z > 50.f) sawPos0 = true;
            sumDistNoPull += std::abs(side2.instances[i].placement.z - 50.f);
            sumDistPulled += std::abs(side2Pulled.instances[i].placement.z - 50.f);
        }
        pp::require(sawNeg1 && sawPos2 && sawNeg0 && sawPos0,
                    "sideMode 1/2/0 directional offset coverage");
        pp::require(sumDistPulled < sumDistNoPull,
                    "radial falloff pull reduces average offset distance");

        // Non-positive actor scale rejected by decodeZonePropPlacements.
        {
            const std::vector<SyntheticActorTailSpec> zeroScaleActors{
                {"PlayerStart", 10.f, 10.f, 10.f, {0.f, 0.f, 0.f}},
                {"Ambient-rock--19-0", 12.f, 12.f, 12.f, {0.f, 0.f, 0.f}, 0.f},
            };
            const auto b = buildSyntheticZoneFull(2u, 2u, 10.f, zeroScaleActors, {}, {}, {});
            pp::Reader r(b);
            const pp::ZoneMap m(r);
            expectThrowsRuntime([&]() { (void)pp::decodeZonePropPlacements(m, b); },
                                "decodeZonePropPlacements rejects zero actor scale");
        }
        // NaN actor tail scale rejected by decodeZoneActorTails.
        {
            SyntheticActorTailSpec nanActor{"Ambient-rock--19-0", 12.f, 12.f, 12.f, {0.f, 0.f, 0.f}};
            nanActor.overrideScaleBits = 0x7FC00001u;
            const auto b = buildSyntheticZoneFull(
                2u, 2u, 10.f, {{"PlayerStart", 10.f, 10.f, 10.f, {}}, nanActor}, {}, {}, {});
            pp::Reader r(b);
            const pp::ZoneMap m(r);
            expectThrowsRuntime([&]() { (void)pp::decodeZoneActorTails(m, b); },
                                "decodeZoneActorTails rejects NaN tail scale");
        }
        // NaN section 13 maxOffsetDist and point X rejected by decodeZoneVegetationDefs.
        {
            SyntheticVegRegionSpec nanDist{};
            nanDist.requests = 1u;
            nanDist.overrideMaxOffsetDistBits = 0x7FC00001u;
            nanDist.points = {{1.f, 1.f}, {2.f, 1.f}};
            const auto b = buildSyntheticZoneFull(2u, 2u, 10.f, baseActors, {}, treeTable, {nanDist});
            pp::Reader r(b);
            const pp::ZoneMap m(r);
            expectThrowsRuntime([&]() { (void)pp::decodeZoneVegetationDefs(m, b); },
                                "decodeZoneVegetationDefs rejects NaN maxOffsetDist");
        }
        {
            SyntheticVegRegionSpec nanPt{};
            nanPt.requests = 1u;
            nanPt.overridePoint0XBits = 0x7F800000u; // +Inf
            nanPt.points = {{1.f, 1.f}, {2.f, 1.f}};
            const auto b = buildSyntheticZoneFull(2u, 2u, 10.f, baseActors, {}, treeTable, {nanPt});
            pp::Reader r(b);
            const pp::ZoneMap m(r);
            expectThrowsRuntime([&]() { (void)pp::decodeZoneVegetationDefs(m, b); },
                                "decodeZoneVegetationDefs rejects Inf section 13 point");
        }
    }
}

void checkSyntheticDinoPlacements() {
    // 1. Species parsing, canonical names, verified mission bits, and aliases.
    {
        const std::array<std::pair<pp::DinosaurSpecies, const char*>, 9> canonical{{
            {pp::DinosaurSpecies::Gastonia, "Gastonia"},
            {pp::DinosaurSpecies::Utahraptor, "Utahraptor"},
            {pp::DinosaurSpecies::Styracosaurus, "Styracosaurus"},
            {pp::DinosaurSpecies::Iguanodon, "Iguanodon"},
            {pp::DinosaurSpecies::Troodon, "Troodon"},
            {pp::DinosaurSpecies::Triceratops, "Triceratops"},
            {pp::DinosaurSpecies::Quetzalcoatlus, "Quetzalcoatlus"},
            {pp::DinosaurSpecies::Lambeosaurus, "Lambeosaurus"},
            {pp::DinosaurSpecies::TRex, "TRex"},
        }};
        std::uint32_t bitUnion = 0u;
        for (std::size_t i = 0u; i < canonical.size(); ++i) {
            const auto sp = canonical[i].first;
            const char* name = canonical[i].second;
            pp::require(pp::parseDinosaurSpecies(name) == sp &&
                        pp::dinosaurSpeciesName(sp) == name &&
                        pp::dinosaurSpeciesMissionBit(sp) == (1u << i),
                        "canonical dinosaur species round-trip and mission bit");
            bitUnion |= pp::dinosaurSpeciesMissionBit(sp);
        }
        pp::require(bitUnion == 0x1FFu, "all 9 dinosaur mission bits cover 0x1FF");

        // Case insensitivity and verified binary/corpus aliases.
        pp::require(pp::parseDinosaurSpecies("STYRACHOSAURUS") == pp::DinosaurSpecies::Styracosaurus &&
                    pp::parseDinosaurSpecies("iguanadon") == pp::DinosaurSpecies::Iguanodon &&
                    pp::parseDinosaurSpecies("T_REX") == pp::DinosaurSpecies::TRex &&
                    pp::parseDinosaurSpecies("gastonia") == pp::DinosaurSpecies::Gastonia,
                    "dinosaur species aliases and case folding");
        pp::require(pp::parseDinosaurSpecies("") == pp::DinosaurSpecies::Unknown &&
                    pp::parseDinosaurSpecies("Fish") == pp::DinosaurSpecies::Unknown &&
                    pp::parseDinosaurSpecies("Dragonfly") == pp::DinosaurSpecies::Unknown &&
                    pp::parseDinosaurSpecies("gastonia_f_troph") == pp::DinosaurSpecies::Unknown &&
                    pp::dinosaurSpeciesName(pp::DinosaurSpecies::Unknown).empty() &&
                    pp::dinosaurSpeciesName(static_cast<pp::DinosaurSpecies>(1u)).empty() &&
                    pp::dinosaurSpeciesMissionBit(pp::DinosaurSpecies::Unknown) == 0u &&
                    pp::dinosaurSpeciesMissionBit(static_cast<pp::DinosaurSpecies>(1u)) == 0u,
                    "unknown/invalid dinosaur species handling");
    }

    // 2. SDinosaur::InitStats Size -> scale conversion.
    {
        const auto s100 = pp::dinosaurScaleFromSize(100.f);
        const auto s75 = pp::dinosaurScaleFromSize(75.f);
        const auto s250 = pp::dinosaurScaleFromSize(250.f);
        pp::require(s100.has_value() && *s100 == 1.f &&
                    s75.has_value() && nearFloat(*s75, 0.75f, 1e-6f) &&
                    s250.has_value() && *s250 == 2.5f,
                    "dinosaurScaleFromSize valid positive sizes");
        pp::require(!pp::dinosaurScaleFromSize(0.f).has_value() &&
                    !pp::dinosaurScaleFromSize(-0.f).has_value() &&
                    !pp::dinosaurScaleFromSize(-10.f).has_value() &&
                    !pp::dinosaurScaleFromSize(std::numeric_limits<float>::quiet_NaN()).has_value() &&
                    !pp::dinosaurScaleFromSize(std::numeric_limits<float>::infinity()).has_value() &&
                    !pp::dinosaurScaleFromSize(-std::numeric_limits<float>::infinity()).has_value() &&
                    !pp::dinosaurScaleFromSize(std::numeric_limits<float>::denorm_min()).has_value(),
                    "dinosaurScaleFromSize rejects zero, negative, non-finite, and underflow");
    }

    // 3. Actor identity classification.
    {
        const auto checkId = [](std::string_view name, pp::DinosaurSpecies sp, bool trophy, bool female) {
            const auto id = pp::parseDinosaurActorIdentity(name);
            pp::require(id.has_value() && id->species == sp &&
                        id->isTrophy == trophy && id->isFemale == female,
                        "parseDinosaurActorIdentity expected match");
        };
        checkId("Ambient-gastonia_f_troph--19-0", pp::DinosaurSpecies::Gastonia, true, true);
        checkId("Ambient-quetzalcoatlus_m_troph--19-0", pp::DinosaurSpecies::Quetzalcoatlus, true, false);
        checkId("Ambient-t_rex_f_troph--19-0", pp::DinosaurSpecies::TRex, true, true);
        checkId("Ambient-styrachosaurus_m_troph--19-0", pp::DinosaurSpecies::Styracosaurus, true, false);
        checkId("Dinosaur-TRex--19-0", pp::DinosaurSpecies::TRex, false, false);
        checkId("Dinosaurs-Iguanadon--19-0", pp::DinosaurSpecies::Iguanodon, false, false);
        checkId("FemaleDinos-Utahraptor--19-0", pp::DinosaurSpecies::Utahraptor, false, false);
        checkId("CorpseDinos-Troodon--19-0", pp::DinosaurSpecies::Troodon, false, false);
        checkId("HologramDinos-Lambeosaurus--19-0", pp::DinosaurSpecies::Lambeosaurus, false, false);
        checkId("models\\animals\\triceratops.ssm", pp::DinosaurSpecies::Triceratops, false, false);
        checkId("file;models/animals/T_REX_M_TROPH.SSM", pp::DinosaurSpecies::TRex, true, false);

        const std::array<std::string_view, 14> excluded{{
            "",
            "PlayerStart",
            "TestPlayerStart",
            "Dinosaur-TRex--20-0",
            "Ambient-gastonia_f_troph--24-0",
            "SeasonalModels-TRex--19-0",
            "Ambient-Haystack_rock--19-0",
            "Ambient-eggs--19-0",
            "Ambient-nest--19-0",
            "Ambient-trophy_sign--19-0",
            "Ambient-fish--19-0",
            "models\\animals\\dragonfly.ssm",
            "Ambient-rock_f_troph--19-0",
            "models\\animals\\.ssm",
        }};
        for (std::string_view name : excluded) {
            pp::require(!pp::parseDinosaurActorIdentity(name).has_value(),
                        "parseDinosaurActorIdentity must exclude non-dinosaur/invalid names");
        }
        const std::string withNul("Dinosaur-TRex\0--19-0", 20u);
        pp::require(!pp::parseDinosaurActorIdentity(withNul).has_value(),
                    "parseDinosaurActorIdentity rejects embedded NUL");
    }

    // 4. Synthetic Dino.cat model resolution (animals, trophyActors priority, trophies fallback, kind-19).
    SyntheticCatalogBuilder cb;
    cb.begin(5u);
    const auto [k22AnimalsId, animalFinders] = cb.emitKind22(
        "ModelFiles", "Animals", "",
        {
            {"TRex", "models\\animals\\t_rex.SSM"},
            {"Iguanodon", "models\\animals\\iguanodon.ssm"},
            {"Iguanodon", "MODELS\\ANIMALS\\IGUANODON.SSM"}, // case-insensitive identical duplicate OK
            {"Gastonia", "models\\animals\\gastonia.stx"},    // non-.ssm ignored
        });
    (void)k22AnimalsId;
    (void)animalFinders;
    const auto [k22TrophyActorsId, taFinders] = cb.emitKind22(
        "ModelFiles", "TrophyActors", "",
        {
            {"GastoniaF", "models\\animals\\gastonia_f_actor_troph.SSM"},
        });
    (void)k22TrophyActorsId;
    (void)taFinders;
    const auto [k22TrophiesId, tFinders] = cb.emitKind22(
        "ModelFiles", "Trophies", "",
        {
            {"ssm:gastonia_f_troph", "models\\animals\\gastonia_f_troph.SSM"},
            {"ssm:quetzalcoatlus_m_troph", "models\\animals\\quetzalcoatlus_m_troph.SSM"},
            {"ssm:t_rex_f_troph", "models\\animals\\t_rex_f_troph.SSM"},
        });
    (void)tFinders;
    (void)cb.emitKind19(
        "Ambient", "gastonia_f_troph", "",
        {{"ModelFiles-Trophies--22-0", "ssm:gastonia_f_troph"}},
        {k22TrophiesId});
    // Kind-19 without explicit dependency list exercises catalog-wide kind-22 lookup fallback.
    (void)cb.emitKind19(
        "Ambient", "quetzalcoatlus_m_troph", "",
        {{"ModelFiles-Trophies--22-0", "ssm:quetzalcoatlus_m_troph"}},
        {});
    const pp::Catalog dinoCatalog = cb.finish();

    {
        const auto trex = pp::resolveDinosaurAnimalModel(dinoCatalog, pp::DinosaurSpecies::TRex);
        const auto trexAlias = pp::resolveDinosaurAnimalModel(dinoCatalog, "t_rex");
        const auto iggy = pp::resolveDinosaurAnimalModel(dinoCatalog, "Iguanadon");
        pp::require(trex.has_value() && *trex == "models\\animals\\t_rex.SSM" &&
                    trexAlias == trex &&
                    iggy.has_value() && *iggy == "models\\animals\\iguanodon.ssm" &&
                    !pp::resolveDinosaurAnimalModel(dinoCatalog, pp::DinosaurSpecies::Gastonia).has_value() &&
                    !pp::resolveDinosaurAnimalModel(dinoCatalog, pp::DinosaurSpecies::Unknown).has_value() &&
                    !pp::resolveDinosaurAnimalModel(dinoCatalog, "NotADino").has_value(),
                    "resolveDinosaurAnimalModel resolution and non-.ssm/unknown filtering");

        const auto gastF = pp::resolveDinosaurTrophyModel(dinoCatalog, pp::DinosaurSpecies::Gastonia, true);
        const auto quetzM =
            pp::resolveDinosaurTrophyModel(dinoCatalog, pp::DinosaurSpecies::Quetzalcoatlus, false);
        const auto trexF = pp::resolveDinosaurTrophyModel(dinoCatalog, pp::DinosaurSpecies::TRex, true);
        pp::require(gastF.has_value() && *gastF == "models\\animals\\gastonia_f_actor_troph.SSM" &&
                    quetzM.has_value() && *quetzM == "models\\animals\\quetzalcoatlus_m_troph.SSM" &&
                    trexF.has_value() && *trexF == "models\\animals\\t_rex_f_troph.SSM" &&
                    !pp::resolveDinosaurTrophyModel(dinoCatalog, pp::DinosaurSpecies::Gastonia, false).has_value() &&
                    !pp::resolveDinosaurTrophyModel(dinoCatalog, pp::DinosaurSpecies::Unknown, true).has_value(),
                    "resolveDinosaurTrophyModel TrophyActors priority and Trophies fallback");

        const auto k19Gast =
            pp::resolveDinosaurCatalogKind19Model(dinoCatalog, "Ambient-gastonia_f_troph--19-0");
        const auto k19Quetz =
            pp::resolveDinosaurCatalogKind19Model(dinoCatalog, "Ambient-quetzalcoatlus_m_troph--19-0");
        pp::require(k19Gast.has_value() && *k19Gast == "models\\animals\\gastonia_f_troph.SSM" &&
                    k19Quetz.has_value() && *k19Quetz == "models\\animals\\quetzalcoatlus_m_troph.SSM" &&
                    !pp::resolveDinosaurCatalogKind19Model(dinoCatalog, "Ambient-gastonia_f_troph--20-0").has_value() &&
                    !pp::resolveDinosaurCatalogKind19Model(dinoCatalog, "Ambient-missing--19-0").has_value(),
                    "resolveDinosaurCatalogKind19Model disambiguates Trophies siblings");

        // Fail-closed ambiguity tests.
        SyntheticCatalogBuilder amb;
        amb.begin(5u);
        (void)amb.emitKind22("ModelFiles", "Animals", "", {{"TRex", "models\\animals\\a.ssm"}});
        (void)amb.emitKind22("ModelFiles", "Animals", "", {{"TRex", "models\\animals\\b.ssm"}});
        const auto [k22AmbTroph, ambTFinders] = amb.emitKind22(
            "ModelFiles", "Trophies", "",
            {
                {"ssm:t_rex_f_troph", "models\\animals\\t1.ssm"},
                {"ssm:trex_f_troph", "models\\animals\\t2.ssm"},
            });
        (void)ambTFinders;
        (void)amb.emitKind19("Ambient", "dup_k19", "",
                             {{"ModelFiles-Trophies--22-0", "ssm:t_rex_f_troph"}}, {k22AmbTroph});
        (void)amb.emitKind19("Ambient", "dup_k19", "",
                             {{"ModelFiles-Trophies--22-0", "ssm:t_rex_f_troph"}}, {k22AmbTroph});
        const pp::Catalog ambCat = amb.finish();
        pp::require(!pp::resolveDinosaurAnimalModel(ambCat, pp::DinosaurSpecies::TRex).has_value() &&
                    !pp::resolveDinosaurTrophyModel(ambCat, pp::DinosaurSpecies::TRex, true).has_value() &&
                    !pp::resolveDinosaurCatalogKind19Model(ambCat, "Ambient-dup_k19--19-0").has_value(),
                    "dino catalog resolvers fail closed on ambiguity");
    }

    // 5. dinoPlacements(map) and dinoPlacements(map, catalog) including no-invention & rejections.
    {
        // Hunt-like zone with Section 10 Territory/Nest polygons must emit 0 dinosaur placements.
        const auto noDinoBytes = buildSyntheticZoneFull(
            2u, 2u, 10.f,
            {
                {"PlayerStart", 1.f, 2.f, 3.f, {}},
                {"Ambient-Haystack_rock--19-0", 4.f, 5.f, 6.f, {}},
                {"Ambient-eggs--19-0", 7.f, 8.f, 9.f, {}},
                {"Ambient-trophy_sign--19-0", 10.f, 11.f, 12.f, {}},
            },
            {"billboard"}, {"models\\trees\\conifer.ssm"}, {}, {},
            {"Ambient-frogs02--20-0"},
            {{"Territory TRex", 4u}, {"Nest zone Gastonia", 4u}});
        pp::Reader noDinoReader(noDinoBytes);
        const pp::ZoneMap noDinoMap(noDinoReader);
        pp::require(pp::dinoPlacements(noDinoMap).empty() &&
                    pp::dinoPlacements(noDinoMap, dinoCatalog).empty(),
                    "dinoPlacements must not invent spawns from Section 10/12/13 or ambient props");

        // Authored Section 5 dinosaur actors (trophy + live, kind-19 + direct .ssm).
        const auto mixedBytes = buildSyntheticZoneFull(
            2u, 2u, 10.f,
            {
                {"PlayerStart", 1.f, 2.f, 3.f, {}},
                {"Ambient-gastonia_f_troph--19-0", 10.f, 20.f, 30.f, {0.f, 0.f, -0.0f}},
                {"Ambient-t_rex_f_troph--19-0", 11.f, 21.f, 31.f, {0.f, 0.f, 1.5f}},
                {"Dinosaur-TRex--19-0", 12.f, 22.f, 32.f, {0.f, 0.f, -2.25f}},
                {"models\\animals\\utahraptor.ssm", 13.f, 23.f, 33.f, {0.f, 0.f, 0.75f}},
                {"Ambient-Haystack_rock--19-0", 14.f, 24.f, 34.f, {}},
                {"Ambient-fish--19-0", 15.f, 25.f, 35.f, {}},
                {"models\\trees\\conifer.ssm", 16.f, 26.f, 36.f, {}},
                {"", 17.f, 27.f, 37.f, {}},
            },
            {}, {}, {});
        pp::Reader mixedReader(mixedBytes);
        const pp::ZoneMap mixedMap(mixedReader);

        const auto rawDinos = pp::dinoPlacements(mixedMap);
        pp::require(rawDinos.size() == 4u, "synthetic raw dinoPlacements count");
        pp::require(rawDinos[0].model == "Ambient-gastonia_f_troph--19-0" &&
                    rawDinos[0].kind == "dinosaur" && rawDinos[0].skin.empty() &&
                    rawDinos[0].x == 10.f && rawDinos[0].y == 30.f && rawDinos[0].z == 20.f &&
                    rawDinos[0].yawRadians == 0.f && !std::signbit(rawDinos[0].yawRadians) &&
                    rawDinos[0].scale == 1.f,
                    "synthetic raw dino placement 0 and -0 yaw normalization");
        pp::require(rawDinos[1].model == "Ambient-t_rex_f_troph--19-0" && rawDinos[1].yawRadians == 1.5f &&
                    rawDinos[2].model == "Dinosaur-TRex--19-0" && rawDinos[2].yawRadians == -2.25f &&
                    rawDinos[3].model == "models\\animals\\utahraptor.ssm" && rawDinos[3].yawRadians == 0.75f,
                    "synthetic raw dino placements 1..3");

        const auto resolvedPtr = pp::dinoPlacements(mixedMap, &dinoCatalog);
        const auto resolvedRef = pp::dinoPlacements(mixedMap, dinoCatalog);
        pp::require(resolvedPtr.size() == 4u && resolvedRef.size() == 4u,
                    "synthetic catalog-resolved dinoPlacements count");
        // [0]: resolved via kind-19 SModelFrame -> ModelFiles-Trophies--22-0.
        // [1]: no kind-19 record -> fallback to resolveDinosaurTrophyModel -> ModelFiles-Trophies--22-0.
        // [2]: no kind-19 record, live -> fallback to resolveDinosaurAnimalModel -> ModelFiles-Animals--22-0.
        // [3]: unresolved in catalog -> preserves original actor name.
        pp::require(resolvedPtr[0].model == "models\\animals\\gastonia_f_troph.SSM" &&
                    resolvedPtr[1].model == "models\\animals\\t_rex_f_troph.SSM" &&
                    resolvedPtr[2].model == "models\\animals\\t_rex.SSM" &&
                    resolvedPtr[3].model == "models\\animals\\utahraptor.ssm",
                    "synthetic catalog-resolved dinoPlacements fallback hierarchy");
        for (std::size_t i = 0u; i < resolvedPtr.size(); ++i) {
            pp::require(samePlacement(resolvedPtr[i], resolvedRef[i]),
                        "dinoPlacements pointer and reference overload parity");
        }

        // Defensive fail-closed rejections.
        {
            pp::ZoneMap badPos = mixedMap;
            badPos.actors[1].position.z = std::numeric_limits<float>::quiet_NaN();
            expectThrowsRuntime([&]() { (void)pp::dinoPlacements(badPos); },
                                "dinoPlacements rejects NaN actor position");
        }
        {
            pp::ZoneMap badField = mixedMap;
            badField.actors[1].fields[0] = std::numeric_limits<float>::infinity();
            expectThrowsRuntime([&]() { (void)pp::dinoPlacements(badField); },
                                "dinoPlacements rejects Inf actor fields");
        }
        {
            pp::ZoneMap badNul = mixedMap;
            badNul.actors[1].name = std::string("Dinosaur-a\0b--19-0", 18u);
            expectThrowsRuntime([&]() { (void)pp::dinoPlacements(badNul); },
                                "dinoPlacements rejects embedded NUL in actor name");
        }
    }
}

void addSyntheticSsmEntry(pp::SsmModelCorpus& corpus,
                          const std::string& filename,
                          const std::string& label,
                          const std::string& normFile,
                          const std::string& normStem,
                          bool hadNumericPrefix = false) {
    const std::uint32_t modelId = static_cast<std::uint32_t>(corpus.entries.size() + 1u);
    const std::size_t idx = corpus.entries.size();
    if (hadNumericPrefix) {
        ++corpus.prefixedCount;
    }
    corpus.idToEntry.emplace(modelId, idx);
    corpus.filenameMap[normFile].push_back(idx);
    if (!normStem.empty()) {
        corpus.stemMap[normStem].push_back(idx);
    }
    corpus.entries.push_back(pp::SsmCorpusEntry{
        modelId,
        pp::fs::path{},
        filename,
        label,
        normFile,
        normStem,
        hadNumericPrefix,
    });
}

void checkSyntheticExplicitMissingModelResolution() {
    // Regression coverage for audit2116.md HIGH model resolution concerns:
    // explicit SModelFrame -> SFileFinder targets whose .ssm is missing from the corpus
    // (or whose finder/container is missing from the catalog) must fail closed as NotFound
    // rather than falling through to shared kind-22 siblings or bare-stem corpus matches.
    SyntheticCatalogBuilder cb;
    cb.begin(13u);
    const auto [k22AmbientId, ambientFinders] = cb.emitKind22(
        "ModelFiles", "Ambient", "",
        {
            {"ssm:rock01", "models\\props\\Haystack_Rock.SSM"},
            {"ssm:log01", "models\\props\\Fallen_log.ssm"},
            {"ssm:trophy_gallery", "models\\props\\trophy_gallery.ssm"},
            {"ssm:dup_explicit", "models\\props\\dup_model.ssm"},
        });
    (void)ambientFinders;
    const auto [k22WeaponsId, weaponFinders] = cb.emitKind22(
        "ModelFiles", "Weapons", "",
        {
            {"rifle", "models\\weapons\\rifle.ssm"},
            {"projectile", "models\\weapons\\projectile.ssm"},
        });
    (void)weaponFinders;
    const auto [k22StemOnlyId, stemOnlyFinders] = cb.emitKind22(
        "ModelFiles", "StemOnly", "",
        {
            {"ssm:rock_proxy", "models\\props\\missing_explicit.ssm"},
        });
    (void)stemOnlyFinders;
    const auto [k22TrophiesId, trophyFinders] = cb.emitKind22(
        "ModelFiles", "Trophies", "",
        {
            {"ssm:gastonia_f_troph", "models\\animals\\gastonia_f_troph.SSM"},
            {"ssm:t_rex_m_troph", "models\\animals\\t_rex_m_troph.SSM"},
        });
    (void)trophyFinders;

    (void)cb.emitKind19("Ambient", "Haystack_rock", "",
                        {{"ModelFiles-Ambient--22-0", "ssm:rock01"}}, {k22AmbientId});
    (void)cb.emitKind19("Ambient", "trophy_gallery", "",
                        {{"ModelFiles-Ambient--22-0", "ssm:trophy_gallery"}}, {k22AmbientId});
    (void)cb.emitKind19("Ambient", "rock_proxy", "",
                        {{"ModelFiles-StemOnly--22-0", "ssm:rock_proxy"}}, {k22StemOnlyId});
    (void)cb.emitKind19("Ambient", "DupExplicit", "",
                        {{"ModelFiles-Ambient--22-0", "ssm:dup_explicit"}}, {k22AmbientId});
    (void)cb.emitKind19("Weapon", "Projectile", "",
                        {{"ModelFiles-Weapons--22-0", "projectile"}}, {k22WeaponsId});
    (void)cb.emitKind19("Ambient", "MissingFinder", "",
                        {{"ModelFiles-Ambient--22-0", "ssm:does_not_exist"}}, {k22AmbientId});
    (void)cb.emitKind19("Ambient", "MissingContainer", "",
                        {{"ModelFiles-Missing--22-0", "ssm:rock01"}}, {k22AmbientId});
    (void)cb.emitKind19("Ambient", "utahraptor_f_troph", "",
                        {{"ModelFiles-Trophies--22-0", "ssm:utahraptor_f_troph"}}, {k22TrophiesId});
    (void)cb.emitKind19("Ambient", "troodon_m_troph", "",
                        {{"ModelFiles-MissingTrophies--22-0", "ssm:gastonia_f_troph"}}, {k22TrophiesId});
    const pp::Catalog cat = cb.finish();

    // 1. core/vegetation.hpp & core/dino_placements.hpp explicit missing finder/container links.
    {
        const auto galleryLink = pp::resolveCatalogKind19SsmLink(cat, "Ambient-trophy_gallery--19-0");
        const auto projectileLink = pp::resolveCatalogKind19SsmLink(cat, "Weapon-Projectile--19-0");
        const auto rockLink = pp::resolveCatalogKind19SsmLink(cat, "Ambient-Haystack_rock--19-0");
        pp::require(galleryLink.has_value() && galleryLink->ssmBasename == "trophy_gallery.ssm" &&
                    projectileLink.has_value() && projectileLink->ssmBasename == "projectile.ssm" &&
                    rockLink.has_value() && rockLink->ssmBasename == "haystack_rock.ssm",
                    "resolveCatalogKind19SsmLink resolves explicit targets without sibling interference");

        pp::require(!pp::resolveCatalogKind19SsmLink(cat, "Ambient-MissingFinder--19-0").has_value() &&
                    !pp::resolveCatalogKind19SsmLink(cat, "Ambient-MissingContainer--19-0").has_value(),
                    "resolveCatalogKind19SsmLink returns nullopt on missing finder/container in shared kind-22");

        pp::require(!pp::resolveDinosaurCatalogKind19Model(cat, "Ambient-utahraptor_f_troph--19-0").has_value() &&
                    !pp::resolveDinosaurCatalogKind19Model(cat, "Ambient-troodon_m_troph--19-0").has_value(),
                    "resolveDinosaurCatalogKind19Model returns nullopt on missing finder/container in shared kind-22");

        const auto zoneBytes = buildSyntheticZoneFull(
            2u, 2u, 10.f,
            {
                {"PlayerStart", 1.f, 2.f, 3.f, {}},
                {"Ambient-Haystack_rock--19-0", 10.f, 20.f, 30.f, {}, 0.5f},
                {"Ambient-MissingFinder--19-0", 11.f, 21.f, 31.f, {}, 1.25f},
                {"Ambient-MissingContainer--19-0", 12.f, 22.f, 32.f, {}, 1.5f},
                {"Ambient-utahraptor_f_troph--19-0", 13.f, 23.f, 33.f, {}, 1.f},
                {"Ambient-troodon_m_troph--19-0", 14.f, 24.f, 34.f, {}, 1.f},
            },
            {}, {}, {});
        pp::Reader zoneReader(zoneBytes);
        const pp::ZoneMap zoneMap(zoneReader);

        const auto propsRaw = pp::decodeZonePropPlacements(zoneMap, zoneBytes, &cat, false);
        pp::require(propsRaw.size() == 5u &&
                    propsRaw[0].model == "Ambient-Haystack_rock--19-0" && propsRaw[0].scale == 0.5f &&
                    propsRaw[1].model == "Ambient-MissingFinder--19-0" && propsRaw[1].scale == 1.25f &&
                    propsRaw[2].model == "Ambient-MissingContainer--19-0" && propsRaw[2].scale == 1.5f &&
                    propsRaw[3].model == "Ambient-utahraptor_f_troph--19-0" &&
                    propsRaw[4].model == "Ambient-troodon_m_troph--19-0",
                    "decodeZonePropPlacements preserves raw keys when resolveModelToSsmBasename is false");

        const auto propsResolved = pp::decodeZonePropPlacements(zoneMap, zoneBytes, &cat, true);
        pp::require(propsResolved.size() == 5u &&
                    propsResolved[0].model == "haystack_rock.ssm" &&
                    propsResolved[1].model == "Ambient-MissingFinder--19-0" &&
                    propsResolved[2].model == "Ambient-MissingContainer--19-0" &&
                    propsResolved[3].model == "Ambient-utahraptor_f_troph--19-0" &&
                    propsResolved[4].model == "Ambient-troodon_m_troph--19-0",
                    "decodeZonePropPlacements keeps original keys for missing explicit finders/containers");

        const auto missingDinos = pp::dinoPlacements(zoneMap, cat);
        pp::require(missingDinos.size() == 2u &&
                    missingDinos[0].model == "Ambient-utahraptor_f_troph--19-0" &&
                    missingDinos[0].kind == "dinosaur" &&
                    missingDinos[1].model == "Ambient-troodon_m_troph--19-0" &&
                    missingDinos[1].kind == "dinosaur",
                    "dinoPlacements keeps original keys when explicit trophy finder/container is missing");
    }

    // 2. renderer/placed_models.hpp (CPU-only): explicit SModelFrame -> SFileFinder corpus misses
    //    must stop after Tier 0 as SkippedModelNotFound (never falling through to shared kind-22
    //    siblings as SkippedModelAmbiguous or wrong sibling/bare-stem bindings).
    {
        pp::SsmModelCorpus modelCorpus{};
        addSyntheticSsmEntry(modelCorpus, "Haystack_Rock.SSM", "Haystack_Rock.SSM",
                             "haystack_rock.ssm", "haystack_rock", false);
        addSyntheticSsmEntry(modelCorpus, "Fallen_log.ssm", "Fallen_log.ssm",
                             "fallen_log.ssm", "fallen_log", false);
        addSyntheticSsmEntry(modelCorpus, "rifle.ssm", "rifle.ssm",
                             "rifle.ssm", "rifle", false);
        addSyntheticSsmEntry(modelCorpus, "rock_proxy.ssm", "rock_proxy.ssm",
                             "rock_proxy.ssm", "rock_proxy", false);
        addSyntheticSsmEntry(modelCorpus, "0001-dup_model.ssm", "dup_model.ssm",
                             "dup_model.ssm", "dup_model", true);
        addSyntheticSsmEntry(modelCorpus, "0002-dup_model.ssm", "dup_model.ssm",
                             "dup_model.ssm", "dup_model", true);

        const pp::StxTextureCorpus emptyStxCorpus{};
        auto makeSpec = [](const char* model, const char* kind) {
            pp::PlacedModelSpec spec{};
            spec.model = model;
            spec.kind = kind;
            return spec;
        };

        const std::vector<pp::PlacedModelSpec> specs{
            makeSpec("Ambient-trophy_gallery--19-0", "prop"),
            makeSpec("Weapon-Projectile--19-0", "prop"),
            makeSpec("Ambient-rock_proxy--19-0", "prop"),
            makeSpec("models\\props\\missing_direct.ssm", "prop"),
            makeSpec("Ambient-DupExplicit--19-0", "prop"),
            makeSpec("Ambient-Haystack_rock--19-0", "prop"),
        };

        pp::PlacedModelAssemblyOptions skipOpts{};
        skipOpts.invalidPlacement = pp::InvalidPlacementPolicy::Skip;
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels(specs, modelCorpus, emptyStxCorpus, skipOpts, &cat);

        pp::require(scene.instances.size() == 6u &&
                    scene.stats.inputPlacements == 6u &&
                    scene.stats.assembledPlacements == 0u &&
                    scene.stats.skippedInvalidPlacements == 0u &&
                    scene.stats.skippedMissingModels == 4u &&
                    scene.stats.skippedAmbiguousModels == 1u &&
                    scene.stats.skippedModelLoadFailed == 1u,
                    "assemblePlacedModels explicit missing-model vs ambiguous/resolved accounting");

        // Multi-sibling shared container corpus miss must report SkippedModelNotFound (not Ambiguous).
        pp::require(scene.instances[0].status == pp::PlacedModelStatus::SkippedModelNotFound &&
                    scene.instances[0].matchedSsmFilename.empty(),
                    "explicit missing .ssm in multi-sibling shared kind-22 must report SkippedModelNotFound");

        // Single-present-sibling shared container corpus miss must report SkippedModelNotFound
        // (must not silently bind to sibling rifle.ssm).
        pp::require(scene.instances[1].status == pp::PlacedModelStatus::SkippedModelNotFound &&
                    scene.instances[1].matchedSsmFilename.empty(),
                    "explicit missing .ssm in single-sibling shared kind-22 must not bind to sibling");

        // Explicit missing .ssm whose item name collides with a bare stem in modelCorpus must
        // report SkippedModelNotFound (must not silently bind to rock_proxy.ssm).
        pp::require(scene.instances[2].status == pp::PlacedModelStatus::SkippedModelNotFound &&
                    scene.instances[2].matchedSsmFilename.empty(),
                    "explicit missing .ssm must not fall through to bare-stem corpus match");

        // Direct missing .ssm reports SkippedModelNotFound.
        pp::require(scene.instances[3].status == pp::PlacedModelStatus::SkippedModelNotFound &&
                    scene.instances[3].matchedSsmFilename.empty(),
                    "direct missing .ssm reports SkippedModelNotFound");

        // Genuine ambiguity on the explicit target still reports SkippedModelAmbiguous.
        pp::require(scene.instances[4].status == pp::PlacedModelStatus::SkippedModelAmbiguous &&
                    scene.instances[4].matchedSsmFilename.empty(),
                    "explicit ambiguous .ssm target still reports SkippedModelAmbiguous");

        // Positive control in the same shared kind-22 container resolves strictly to Haystack_Rock.SSM
        // (then fails synthetic disk load because filePath is empty).
        pp::require(scene.instances[5].status == pp::PlacedModelStatus::SkippedModelLoadFailed &&
                    scene.instances[5].matchedSsmFilename == "Haystack_Rock.SSM",
                    "positive control in shared kind-22 container still binds exact explicit .ssm");

        // InvalidPlacementPolicy::Reject fails closed on all three explicit missing-model cases.
        pp::PlacedModelAssemblyOptions rejectOpts{};
        rejectOpts.invalidPlacement = pp::InvalidPlacementPolicy::Reject;
        expectThrowsRuntime(
            [&]() {
                (void)pp::assemblePlacedModels(
                    std::vector<pp::PlacedModelSpec>{specs[0]}, modelCorpus, emptyStxCorpus, rejectOpts, &cat);
            },
            "assemblePlacedModels Reject throws on explicit missing multi-sibling model");
        expectThrowsRuntime(
            [&]() {
                (void)pp::assemblePlacedModels(
                    std::vector<pp::PlacedModelSpec>{specs[1]}, modelCorpus, emptyStxCorpus, rejectOpts, &cat);
            },
            "assemblePlacedModels Reject throws on explicit missing single-sibling model");
        expectThrowsRuntime(
            [&]() {
                (void)pp::assemblePlacedModels(
                    std::vector<pp::PlacedModelSpec>{specs[2]}, modelCorpus, emptyStxCorpus, rejectOpts, &cat);
            },
            "assemblePlacedModels Reject throws on explicit missing bare-stem-collision model");
    }
}

void checkZoneVegetationCorpus(const pp::ZoneMap& map,
                               const pp::Reader& reader,
                               const std::vector<pp::ZonePlacement>& basePlacements,
                               bool gallery) {
    const auto links = pp::decodeZoneVegetationLinks(map);
    const std::size_t n0 = map.placementNames[0].size();
    const std::size_t n1 = map.placementNames[1].size();
    pp::require(links.size() == n0 + n1, "corpus vegetation link count");
    for (std::size_t i = 0u; i < n0; ++i) {
        pp::require(links[i].combinedId == i && links[i].tableIndex == 0u &&
                    links[i].isDirectBillboard && links[i].kind == "billboard" &&
                    links[i].rawName == map.placementNames[0][i],
                    "corpus section 12 table 0 link alignment");
    }
    for (std::size_t i = 0u; i < n1; ++i) {
        const auto& l = links[n0 + i];
        pp::require(l.combinedId == n0 + i && l.tableIndex == 1u &&
                    !l.isDirectBillboard && l.rawName == map.placementNames[1][i] &&
                    (l.kind == "tree" || l.kind == "prop" || l.kind == "dinosaur"),
                    "corpus section 12 table 1 link alignment");
    }

    const auto defs = pp::decodeZoneVegetationDefs(map, reader);
    const auto defsBytes = pp::decodeZoneVegetationDefs(map, reader.bytes);
    pp::require(defs.size() == map.placements.size() && defs.size() == defsBytes.size(),
                "corpus section 13 def count");
    std::size_t sumRequests = 0u;
    for (std::size_t i = 0u; i < defs.size(); ++i) {
        const auto& d = defs[i];
        const auto& summary = map.placements[i];
        pp::require(d.index == i && d.offset == summary.offset &&
                    d.requests == summary.requests && d.points.size() == summary.points &&
                    d.seed == defsBytes[i].seed && d.sideMode == defsBytes[i].sideMode &&
                    std::isfinite(d.maxOffsetDist) && std::isfinite(d.minSpacingHalf) &&
                    std::isfinite(d.falloffStartPct) && std::isfinite(d.falloffPullPct),
                    "corpus section 13 def summary alignment");
        for (std::size_t k = 0u; k < 5u; ++k) {
            pp::require(d.primaryChoice[k] == summary.choices[k] &&
                        d.fallbackChoice[k] == summary.choices[5u + k] &&
                        std::isfinite(d.minYawRad[k]) && std::isfinite(d.maxYawRad[k]),
                        "corpus section 13 choice and yaw alignment");
        }
        sumRequests += d.requests;
    }

    const auto tails = pp::decodeZoneActorTails(map, reader);
    pp::require(tails.size() == map.actors.size(), "corpus actor tail count");
    for (std::size_t i = 0u; i < tails.size(); ++i) {
        pp::require(tails[i].actorIndex == i && std::isfinite(tails[i].scale) &&
                    std::isfinite(tails[i].skippedScales[0]) &&
                    std::isfinite(tails[i].skippedScales[1]),
                    "corpus actor tail finiteness");
    }

    const auto scaledProps = pp::decodeZonePropPlacements(map, reader);
    pp::require(scaledProps.size() == basePlacements.size(),
                "corpus scaled prop placements count matches zonePlacements");
    for (std::size_t i = 0u; i < scaledProps.size(); ++i) {
        pp::require(scaledProps[i].model == basePlacements[i].model &&
                    scaledProps[i].skin == basePlacements[i].skin &&
                    scaledProps[i].kind == basePlacements[i].kind &&
                    floatBits(scaledProps[i].x) == floatBits(basePlacements[i].x) &&
                    floatBits(scaledProps[i].y) == floatBits(basePlacements[i].y) &&
                    floatBits(scaledProps[i].z) == floatBits(basePlacements[i].z) &&
                    floatBits(scaledProps[i].yawRadians) == floatBits(basePlacements[i].yawRadians) &&
                    std::isfinite(scaledProps[i].scale) && scaledProps[i].scale > 0.f,
                    "corpus scaled prop placement alignment");
    }

    const auto scatter = pp::decodeZoneVegetation(map, reader);
    const auto scatterRepeat = pp::decodeZoneVegetation(map, reader.bytes);
    pp::require(scatter.totalRequests == sumRequests &&
                scatter.totalAccepted2D <= scatter.totalRequests &&
                scatter.emittedBillboards == 0u &&
                scatter.emittedObjects == scatter.instances.size() &&
                scatter.skippedOutOfBounds + scatter.skippedDirectBillboards +
                    scatter.emittedObjects + scatter.emittedBillboards == scatter.totalAccepted2D,
                "corpus vegetation scatter accounting");
    pp::require(scatter.instances.size() == scatterRepeat.instances.size() &&
                scatter.totalAccepted2D == scatterRepeat.totalAccepted2D &&
                scatter.skippedOutOfBounds == scatterRepeat.skippedOutOfBounds &&
                scatter.skippedDirectBillboards == scatterRepeat.skippedDirectBillboards,
                "corpus vegetation scatter determinism counts");

    const float cellStepWorld = map.header.scale * pp::kVegetationWorldScale;
    const float mapMaxWorldX = static_cast<float>(map.header.width) * cellStepWorld;
    const float mapMaxWorldZ = static_cast<float>(map.header.height) * cellStepWorld;
    for (std::size_t i = 0u; i < scatter.instances.size(); ++i) {
        const auto& inst = scatter.instances[i];
        pp::require(samePlacement(inst.placement, scatterRepeat.instances[i].placement),
                    "corpus vegetation scatter determinism placement parity");
        pp::require(!inst.isDirectBillboard && !inst.hasResolvedY && inst.clipToWater &&
                    inst.placement.y == 0.f && !std::signbit(inst.placement.y) &&
                    inst.defIndex < scatter.defs.size() && inst.slot < 5u &&
                    inst.primaryId == scatter.defs[inst.defIndex].primaryChoice[inst.slot] &&
                    inst.fallbackId == scatter.defs[inst.defIndex].fallbackChoice[inst.slot] &&
                    inst.placement.model == scatter.links[inst.primaryId].rawName &&
                    inst.placement.kind == scatter.links[inst.primaryId].kind &&
                    inst.placement.skin.empty() &&
                    inst.densityCounter == i &&
                    inst.cellX >= 0 && static_cast<unsigned>(inst.cellX) < map.header.width &&
                    inst.cellZ >= 0 && static_cast<unsigned>(inst.cellZ) < map.header.height &&
                    inst.placement.x >= 0.f &&
                    inst.placement.x * pp::kVegetationWorldScale < mapMaxWorldX &&
                    inst.placement.z >= 0.f &&
                    inst.placement.z * pp::kVegetationWorldScale < mapMaxWorldZ &&
                    std::isfinite(inst.placement.yawRadians) &&
                    floatBits(inst.placement.scale) == floatBits(inst.normalizedScale),
                    "corpus vegetation instance invariants");
    }

    // Including billboards preserves object count and drains skippedDirectBillboards.
    pp::VegetationScatterOptions bbOpts{};
    bbOpts.includeDirectBillboards = true;
    const auto scatterAll = pp::decodeZoneVegetation(map, reader, bbOpts);
    pp::require(scatterAll.skippedDirectBillboards == 0u &&
                scatterAll.emittedObjects == scatter.emittedObjects &&
                scatterAll.emittedBillboards == scatter.skippedDirectBillboards &&
                scatterAll.skippedOutOfBounds == scatter.skippedOutOfBounds &&
                scatterAll.instances.size() == scatterAll.emittedObjects + scatterAll.emittedBillboards,
                "corpus vegetation billboard inclusion conservation");
    std::uint32_t nextObjCounter = 0u;
    std::uint32_t nextBbCounter = 0u;
    for (const auto& inst : scatterAll.instances) {
        if (inst.isDirectBillboard) {
            pp::require(inst.densityCounter == nextBbCounter++ && inst.placement.kind == "billboard",
                        "corpus billboard monotonic density counter");
        } else {
            pp::require(inst.densityCounter == nextObjCounter++,
                        "corpus object monotonic density counter");
        }
    }

    // Heuristic height policy preserves 2D scatter and resolves finite Y wherever surfaces exist.
    pp::VegetationScatterOptions heightOpts{};
    heightOpts.heightPolicy = pp::VegetationHeightPolicy::TerrainCode07OrWater;
    const auto scatterHeight = pp::decodeZoneVegetation(map, reader, heightOpts);
    pp::require(scatterHeight.instances.size() == scatter.instances.size(),
                "corpus vegetation height policy preserves instance count");
    for (std::size_t i = 0u; i < scatterHeight.instances.size(); ++i) {
        const auto& a = scatter.instances[i];
        const auto& b = scatterHeight.instances[i];
        pp::require(floatBits(a.placement.x) == floatBits(b.placement.x) &&
                    floatBits(a.placement.z) == floatBits(b.placement.z) &&
                    floatBits(a.placement.yawRadians) == floatBits(b.placement.yawRadians) &&
                    floatBits(a.placement.scale) == floatBits(b.placement.scale) &&
                    std::isfinite(b.placement.y),
                    "corpus vegetation height policy 2D parity and finite Y");
        if (!map.surfaces(static_cast<double>(b.placement.x), static_cast<double>(b.placement.z)).empty()) {
            pp::require(b.hasResolvedY, "corpus vegetation height resolves when surface exists");
        }
    }

    // Convenience wrappers parity.
    const auto vegPlacements = pp::zoneVegetationPlacements(map, reader);
    pp::require(vegPlacements.size() == scatter.instances.size(),
                "corpus zoneVegetationPlacements size");
    for (std::size_t i = 0u; i < vegPlacements.size(); ++i) {
        pp::require(samePlacement(vegPlacements[i], scatter.instances[i].placement),
                    "corpus zoneVegetationPlacements parity");
    }
    const auto allWorld = pp::zoneAllWorldPlacements(map, reader);
    pp::require(allWorld.size() == scaledProps.size() + vegPlacements.size(),
                "corpus zoneAllWorldPlacements size");
    for (std::size_t i = 0u; i < scaledProps.size(); ++i) {
        pp::require(samePlacement(allWorld[i], scaledProps[i]),
                    "corpus zoneAllWorldPlacements prop prefix");
    }
    for (std::size_t i = 0u; i < vegPlacements.size(); ++i) {
        pp::require(samePlacement(allWorld[scaledProps.size() + i], vegPlacements[i]),
                    "corpus zoneAllWorldPlacements vegetation suffix");
    }
    (void)gallery;
}

void checkZoneDinoPlacementsCorpus(const pp::ZoneMap& map,
                                   const pp::Reader& reader,
                                   bool gallery) {
    const auto dinos = pp::dinoPlacements(map);
    if (!gallery) {
        // cretaceous13.zon / cretaceous24.zon have 0 Section 5 dinosaur actors; live hunt
        // dinosaurs are spawned at runtime from Section 10 Territory/Nest areas.
        pp::require(dinos.empty(), "hunt zone must emit 0 Section 5 dinosaur placements");
        return;
    }

    // trophy_gallery.ZON Section 5 contains all 18 authored mounted dinosaur trophies
    // (9 species x female/male) with unit scale.
    pp::require(dinos.size() == 18u, "trophy gallery must emit all 18 dinosaur trophies");
    const auto tails = pp::decodeZoneActorTails(map, reader);
    std::set<std::pair<std::uint8_t, bool>> seenSpeciesGender;
    std::size_t actorCursor = 0u;
    for (const auto& p : dinos) {
        const auto id = pp::parseDinosaurActorIdentity(p.model);
        pp::require(id.has_value() && id->isTrophy &&
                    id->species != pp::DinosaurSpecies::Unknown &&
                    p.kind == "dinosaur" && p.skin.empty() && p.scale == 1.f &&
                    std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
                    std::isfinite(p.yawRadians),
                    "trophy gallery dinosaur placement invariants");
        seenSpeciesGender.insert({static_cast<std::uint8_t>(id->species), id->isFemale});

        bool matched = false;
        while (actorCursor < map.actors.size()) {
            const std::size_t idx = actorCursor++;
            const auto& a = map.actors[idx];
            const float expectedYaw = (a.fields[2] == 0.f) ? 0.f : a.fields[2];
            if (a.name == p.model && a.position.x == p.x && a.position.y == p.y &&
                a.position.z == p.z && expectedYaw == p.yawRadians) {
                pp::require(tails[idx].scale == 1.f, "trophy gallery dinosaur actor unit scale");
                matched = true;
                break;
            }
        }
        pp::require(matched, "trophy gallery dinosaur must match Section 5 actor in order");
    }
    pp::require(seenSpeciesGender.size() == 18u,
                "trophy gallery must cover all 9 species x 2 genders");
    const std::array<pp::DinosaurSpecies, 9> allSpecies{
        pp::DinosaurSpecies::Gastonia,
        pp::DinosaurSpecies::Utahraptor,
        pp::DinosaurSpecies::Styracosaurus,
        pp::DinosaurSpecies::Iguanodon,
        pp::DinosaurSpecies::Troodon,
        pp::DinosaurSpecies::Triceratops,
        pp::DinosaurSpecies::Quetzalcoatlus,
        pp::DinosaurSpecies::Lambeosaurus,
        pp::DinosaurSpecies::TRex,
    };
    for (pp::DinosaurSpecies sp : allSpecies) {
        const auto code = static_cast<std::uint8_t>(sp);
        pp::require(seenSpeciesGender.count({code, false}) == 1u &&
                    seenSpeciesGender.count({code, true}) == 1u,
                    "trophy gallery species male/female coverage");
    }
}

std::vector<pp::ZonePlacement> checkZonePlacements(const pp::ZoneMap& map, bool gallery) {
    const auto placements = pp::zonePlacements(map);

    if (!gallery) {
        // cretaceous13.zon and cretaceous24.zon share identical Section 5 actors (28 total):
        // A00 PlayerStart + 27 authored Ambient-*--19-0 props (2164-x64-trace.out).
        pp::require(placements.size() == 27u, "hunt zone placement count");
        std::map<std::string, std::size_t> counts;
        for (std::size_t i = 0u; i < placements.size(); ++i) {
            const auto& p = placements[i];
            const auto& a = map.actors.at(i + 1u);
            const float expectedYaw = (a.fields[2] == 0.f) ? 0.f : a.fields[2];
            pp::require(p.model == a.name && p.model.find("PlayerStart") == std::string::npos &&
                        p.skin.empty() && p.kind == "prop" &&
                        p.x == a.position.x && p.y == a.position.y && p.z == a.position.z &&
                        p.yawRadians == expectedYaw && p.scale == 1.f &&
                        std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
                        std::isfinite(p.yawRadians),
                        "hunt placement actor alignment");
            ++counts[p.model];
        }
        const std::map<std::string, std::size_t> expectedCounts{
            {"Ambient-Fallen_log--19-0", 5u},
            {"Ambient-Haystack_rock--19-0", 6u},
            {"Ambient-Haystack_rock_arch--19-0", 1u},
            {"Ambient-eggs--19-0", 6u},
            {"Ambient-nest--19-0", 6u},
            {"Ambient-skeletal_remains--19-0", 3u},
        };
        pp::require(counts == expectedCounts, "hunt placement model distribution");
        // Spot-check authored coordinates and headings from 2164-x64-trace.out.
        pp::require(placements[0].model == "Ambient-Haystack_rock--19-0" &&
                    nearFloat(placements[0].x, 875.08f, 0.02f) &&
                    nearFloat(placements[0].y, 111.28f, 0.02f) &&
                    nearFloat(placements[0].z, 266.01f, 0.02f) &&
                    nearFloat(placements[0].yawRadians, -2.91f, 0.02f),
                    "hunt A01 Haystack_rock placement");
        pp::require(placements[1].model == "Ambient-Haystack_rock_arch--19-0" &&
                    nearFloat(placements[1].x, 876.08f, 0.02f) &&
                    nearFloat(placements[1].y, 80.93f, 0.02f) &&
                    nearFloat(placements[1].z, 221.38f, 0.02f) &&
                    placements[1].yawRadians == 0.f && !std::signbit(placements[1].yawRadians),
                    "hunt A02 Haystack_rock_arch placement");
        pp::require(placements[6].model == "Ambient-Fallen_log--19-0" &&
                    nearFloat(placements[6].x, 744.14f, 0.02f) &&
                    nearFloat(placements[6].y, 73.62f, 0.02f) &&
                    nearFloat(placements[6].z, 255.75f, 0.02f) &&
                    nearFloat(placements[6].yawRadians, 0.698f, 0.02f),
                    "hunt A07 Fallen_log placement");
        pp::require(placements[26].model == "Ambient-skeletal_remains--19-0" &&
                    nearFloat(placements[26].x, 574.88f, 0.02f) &&
                    nearFloat(placements[26].y, 85.36f, 0.02f) &&
                    nearFloat(placements[26].z, 401.18f, 0.02f) &&
                    placements[26].yawRadians == 0.f,
                    "hunt A27 skeletal_remains placement");
    } else {
        // Gallery: verify no invented placements beyond non-PlayerStart Section 5 actors
        // and strict structural alignment with map.actors in ascending order.
        pp::require(placements.size() <= map.actors.size() - 1u,
                    "gallery placement count bounded by non-PlayerStart actors");
        std::size_t actorCursor = 0u;
        for (const auto& p : placements) {
            pp::require(!p.model.empty() && p.model.find("PlayerStart") == std::string::npos &&
                        p.skin.empty() &&
                        (p.kind == "prop" || p.kind == "tree" || p.kind == "dinosaur") &&
                        std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
                        std::isfinite(p.yawRadians) && p.scale == 1.f,
                        "gallery placement invariants");
            bool matched = false;
            while (actorCursor < map.actors.size()) {
                const auto& a = map.actors[actorCursor++];
                const float expectedYaw = (a.fields[2] == 0.f) ? 0.f : a.fields[2];
                if (a.name == p.model && a.position.x == p.x && a.position.y == p.y &&
                    a.position.z == p.z && expectedYaw == p.yawRadians) {
                    matched = true;
                    break;
                }
            }
            pp::require(matched, "gallery placement must match an authored Section 5 actor in order");
        }
    }
    return placements;
}

std::vector<pp::ZonePlacement> check(const pp::fs::path& path, bool gallery, bool isCretaceous24) {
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
    const auto decodedPlacements = checkZonePlacements(map, gallery);
    checkZoneVegetationCorpus(map, reader, decodedPlacements, gallery);
    checkZoneDinoPlacementsCorpus(map, reader, gallery);
    std::cout << path.filename() << " faces " << map.triangles.size()
              << " spawn gap " << gap
              << " placements " << decodedPlacements.size() << '\n';
    return decodedPlacements;
}
} // namespace

int main(int argc, char** argv) {
    try {
        pp::require(argc == 2, "expected a private directory of ZON copies");
        const pp::fs::path dir(argv[1]);
        checkSyntheticSection20();
        checkSyntheticPlacements();
        checkSyntheticVegetation();
        checkSyntheticDinoPlacements();
        checkSyntheticExplicitMissingModelResolution();
        const auto c13Placements = check(dir / "cretaceous13.zon", false, false);
        const auto c24Placements = check(dir / "cretaceous24.zon", false, true);
        pp::require(c13Placements.size() == c24Placements.size(),
                    "hunt placement vector size parity");
        for (std::size_t i = 0u; i < c13Placements.size(); ++i) {
            pp::require(samePlacement(c13Placements[i], c24Placements[i]),
                        "cretaceous13 and cretaceous24 placements must match");
        }
        (void)check(dir / "trophy_gallery.ZON", true, false);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
