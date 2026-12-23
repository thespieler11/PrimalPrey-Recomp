#include "assets.hpp"
#include "core/catalog.hpp"
#include "core/dino_placements.hpp"
#include "core/stex.hpp"
#include "core/vegetation.hpp"
#include "core/zone.hpp"
#include "core/zone_placements.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// Compile-time API surface checks for ZoneMap::regions and vegetation.hpp
// ---------------------------------------------------------------------------

static_assert(std::is_same_v<decltype(pp::ZoneMap::RegionPoint::x), float>,
              "ZoneMap::RegionPoint::x must be float");
static_assert(std::is_same_v<decltype(pp::ZoneMap::RegionPoint::z), float>,
              "ZoneMap::RegionPoint::z must be float");
static_assert(std::is_same_v<decltype(pp::ZoneMap::Region::offset), std::size_t>,
              "ZoneMap::Region::offset must be std::size_t");
static_assert(std::is_same_v<decltype(pp::ZoneMap::Region::name), std::string>,
              "ZoneMap::Region::name must be std::string");
static_assert(std::is_same_v<decltype(pp::ZoneMap::Region::pairs),
                             std::vector<std::pair<std::string, std::string>>>,
              "ZoneMap::Region::pairs type mismatch");
static_assert(std::is_same_v<decltype(pp::ZoneMap::Region::metaOffset), std::size_t>,
              "ZoneMap::Region::metaOffset must be std::size_t");
static_assert(std::is_same_v<decltype(pp::ZoneMap::Region::rawMeta), std::array<std::uint32_t, 2>>,
              "ZoneMap::Region::rawMeta type mismatch");
static_assert(std::is_same_v<decltype(pp::ZoneMap::Region::polygonOffset), std::size_t>,
              "ZoneMap::Region::polygonOffset must be std::size_t");
static_assert(std::is_same_v<decltype(pp::ZoneMap::Region::polygon),
                             std::vector<pp::ZoneMap::RegionPoint>>,
              "ZoneMap::Region::polygon type mismatch");
static_assert(std::is_same_v<decltype(pp::ZoneMap::regions), std::vector<pp::ZoneMap::Region>>,
              "ZoneMap::regions type mismatch");

static_assert(pp::kVegetationLodDistanceWorld == 900.0f &&
                  pp::kVegetationLodDistanceRaw == 56.25f &&
                  pp::kVegetationDefaultTreeDensity == 1 &&
                  pp::kVegetationUiLowTreeDensity == 1 &&
                  pp::kVegetationUiHighTreeDensity == 3 &&
                  pp::kVegetationDensitySlotCount == 4u &&
                  pp::kVegetationSurfaceMaskTerrainBit == 0x04u &&
                  pp::kVegetationSurfaceMaskWater == 0x43u &&
                  pp::kVegetationDefaultTreeYoungScale == 2.0f &&
                  pp::kVegetationDefaultTreeOldScale == 2.0f &&
                  pp::kVegetationMaxOscillator == 9u &&
                  pp::kVegetationSsmGroupFlagVisible == 0x02u &&
                  pp::kVegetationSsmGroupFlagAnchor == 0x08u &&
                  pp::kVegetationSsmGroupFlagCollision == 0x10u &&
                  pp::kVegetationSsmAnchorGroupName == "Normal",
              "vegetation.hpp verified constants mismatch");

static_assert(std::is_same_v<decltype(pp::matchZoneSurfaceCode(std::uint8_t{}, std::uint8_t{}, std::uint8_t{})),
                             bool>,
              "matchZoneSurfaceCode(raw) return type");
static_assert(std::is_same_v<decltype(pp::matchZoneSurfaceCode(
                                 std::uint8_t{}, std::declval<const pp::ZoneSurfaceQuerySlot&>())),
                             bool>,
              "matchZoneSurfaceCode(slot) return type");
static_assert(std::is_same_v<decltype(pp::queryZoneSurfaces(
                                 std::declval<const pp::ZoneMap&>(), 0.0, 0.0, 0.0,
                                 std::declval<const std::vector<pp::ZoneSurfaceQuerySlot>&>())),
                             pp::ZoneSurfaceQueryResult>,
              "queryZoneSurfaces return type");
static_assert(std::is_same_v<decltype(pp::queryZoneTerrainAndWaterSurfaces(
                                 std::declval<const pp::ZoneMap&>(), 0.0, 0.0, 0.0)),
                             pp::ZoneSurfaceQueryResult>,
              "queryZoneTerrainAndWaterSurfaces return type");
static_assert(std::is_same_v<decltype(pp::makeTreeDensityMask(0)), std::array<bool, 4>>,
              "makeTreeDensityMask return type");
static_assert(std::is_same_v<decltype(pp::passesTreeDensityFilter(0u, 0)), bool>,
              "passesTreeDensityFilter return type");
static_assert(std::is_same_v<decltype(pp::filterVegetationByDensity(
                                 std::declval<const std::vector<pp::VegetationInstance>&>(), 0)),
                             std::vector<pp::VegetationInstance>>,
              "filterVegetationByDensity return type");
static_assert(std::is_same_v<decltype(pp::parseTreeTextureTags(
                                 std::declval<const std::vector<std::pair<std::string, std::string>>&>())),
                             pp::TreeTextureTags>,
              "parseTreeTextureTags return type");
static_assert(std::is_same_v<decltype(pp::seasonalModelTextureFallbackBasename(std::string_view{})),
                             std::optional<std::string>>,
              "seasonalModelTextureFallbackBasename return type");
static_assert(std::is_same_v<decltype(pp::resolveCatalogKind24BillboardSkin(
                                 std::declval<const pp::Catalog&>(), std::string_view{})),
                             std::optional<pp::VegetationBillboardSkinLink>>,
              "resolveCatalogKind24BillboardSkin return type");
static_assert(std::is_same_v<decltype(pp::inspectVegetationSsmModel(
                                 std::declval<const std::vector<char>&>())),
                             pp::VegetationSsmMetadata>,
              "inspectVegetationSsmModel(bytes) return type");
static_assert(std::is_same_v<decltype(pp::inspectVegetationSsmModel(
                                 std::declval<const pp::Reader&>())),
                             pp::VegetationSsmMetadata>,
              "inspectVegetationSsmModel(Reader) return type");
static_assert(std::is_same_v<decltype(pp::resolveVegetationModelSkins(
                                 std::declval<const pp::Model&>())),
                             pp::VegetationModelSkinPlan>,
              "resolveVegetationModelSkins return type");
static_assert(std::is_same_v<decltype(pp::buildVegetationGroupVisibilityMask(
                                 std::declval<const pp::Model&>())),
                             std::vector<bool>>,
              "buildVegetationGroupVisibilityMask return type");
static_assert(std::is_same_v<decltype(pp::resolveZoneVegetationPopulation(
                                 std::declval<const pp::ZoneMap&>(),
                                 std::declval<const std::vector<char>&>())),
                             pp::VegetationPopulationResult>,
              "resolveZoneVegetationPopulation(bytes) return type");
static_assert(std::is_same_v<decltype(pp::resolveZoneVegetationPopulation(
                                 std::declval<const pp::ZoneMap&>(),
                                 std::declval<const pp::Reader&>())),
                             pp::VegetationPopulationResult>,
              "resolveZoneVegetationPopulation(Reader) return type");
static_assert(std::is_same_v<decltype(pp::extractZonePlacements(
                                 std::declval<const pp::VegetationPopulationResult&>())),
                             std::vector<pp::ZonePlacement>>,
              "extractZonePlacements return type");

namespace {
namespace fs = std::filesystem;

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
        std::uint32_t bits = 0u;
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

std::uint32_t floatBits(float v) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

bool nearFloat(float a, float b, float tol = 1e-5f) noexcept {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tol;
}

bool nearDouble(double a, double b, double tol = 1e-6) noexcept {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tol;
}

bool isAsciiDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string stripOptionalFourDigitPrefixLower(std::string_view filename) {
    if (filename.size() > 5u &&
        isAsciiDigit(filename[0]) &&
        isAsciiDigit(filename[1]) &&
        isAsciiDigit(filename[2]) &&
        isAsciiDigit(filename[3]) &&
        filename[4] == '-') {
        return toLowerAscii(filename.substr(5u));
    }
    return toLowerAscii(filename);
}

template <class Fn>
void expectThrowsRuntime(Fn&& fn, const char* label) {
    bool threw = false;
    try {
        fn();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    pp::require(threw, label);
}

// ---------------------------------------------------------------------------
// Synthetic Zone / SSM / Catalog Fixture Builders
// ---------------------------------------------------------------------------

struct SyntheticRegionSpec {
    std::string name;
    std::vector<std::pair<std::string, std::string>> pairs;
    std::array<std::uint32_t, 2> rawMeta{0u, 0u};
    std::vector<std::pair<std::uint32_t, std::uint32_t>> rawPointBits;
};

std::pair<std::uint32_t, std::uint32_t> ptBits(float x, float z) noexcept {
    return {floatBits(x), floatBits(z)};
}

std::vector<char> encodeSection10Payload(const std::vector<SyntheticRegionSpec>& regions) {
    Buf s10;
    s10.u32(static_cast<std::uint32_t>(regions.size()));
    for (const auto& reg : regions) {
        s10.str(reg.name);
        s10.u16(static_cast<std::uint16_t>(reg.pairs.size()));
        for (const auto& kv : reg.pairs) {
            s10.u16(static_cast<std::uint16_t>(kv.first.size()));
            s10.u16(static_cast<std::uint16_t>(kv.second.size()));
            s10.raw(kv.first.data(), kv.first.size());
            s10.raw(kv.second.data(), kv.second.size());
        }
        s10.u32(reg.rawMeta[0]);
        s10.u32(reg.rawMeta[1]);
        s10.u16(static_cast<std::uint16_t>(reg.rawPointBits.size()));
        for (const auto& pt : reg.rawPointBits) {
            s10.u32(pt.first);
            s10.u32(pt.second);
        }
    }
    return s10.data;
}

struct SyntheticSurfaceLayer {
    std::uint8_t code = 0x07u;
    float y = 0.f;
};

struct SyntheticVegDefSpec {
    std::uint16_t requests = 0u;
    std::uint32_t seed = 1u;
    std::uint8_t sideMode = 0u;
    std::array<std::uint8_t, 5> minScaleByte{128u, 128u, 128u, 128u, 128u};
    std::array<std::uint8_t, 5> maxScaleByte{128u, 128u, 128u, 128u, 128u};
    std::array<std::uint16_t, 5> primaryChoice{0u, 0u, 0u, 0u, 0u};
    std::array<std::uint16_t, 5> fallbackChoice{0u, 0u, 0u, 0u, 0u};
    std::array<float, 5> minYawRad{0.f, 0.f, 0.f, 0.f, 0.f};
    std::array<float, 5> maxYawRad{0.f, 0.f, 0.f, 0.f, 0.f};
    float maxOffsetDist = 0.f;
    std::uint8_t angleJitterDeg = 0u;
    float minSpacingHalf = 0.f;
    float falloffStartPct = 100.f;
    float falloffPullPct = 0.f;
    std::uint8_t closedLoop = 0u;
    std::vector<pp::VegetationPoint2D> points;
};

std::vector<char> buildSyntheticZone(
    std::uint32_t gridWidth,
    std::uint32_t gridHeight,
    float gridScale,
    std::uint32_t declared10,
    const std::vector<char>& payload10,
    const std::vector<std::string>& table0Names = {},
    const std::vector<std::string>& table1Names = {},
    const std::vector<SyntheticVegDefSpec>& vegDefs = {},
    const std::vector<SyntheticSurfaceLayer>& cell00Layers = {}) {
    Buf b;
    b.raw("SMAP", 4);
    b.u8(2);
    b.u8(2);
    b.u32(gridWidth);
    b.u32(gridHeight);
    b.f32(gridScale);
    b.f32(0.f);
    b.f32(0.f);
    b.f32(0.f);
    b.zeros(14);
    b.u32(0);

    Buf s5;
    s5.u32(1u);
    s5.str("PlayerStart");
    s5.f32(4.f);
    s5.f32(4.f);
    s5.f32(10.f);
    s5.f32(0.f);
    s5.f32(0.f);
    s5.f32(0.f);
    s5.zeros(29);
    b.section(5, static_cast<std::uint32_t>(s5.data.size() - 4u), s5.data);

    Buf zero4;
    zero4.u32(0u);
    b.section(7, 4u, zero4.data);
    b.section(10, declared10, payload10);

    Buf s12;
    s12.u32(static_cast<std::uint32_t>(table0Names.size()));
    for (const auto& s : table0Names) s12.str(s);
    s12.u32(static_cast<std::uint32_t>(table1Names.size()));
    for (const auto& s : table1Names) s12.str(s);
    b.section(12, static_cast<std::uint32_t>(s12.data.size()), s12.data);

    Buf s13;
    s13.u32(static_cast<std::uint32_t>(vegDefs.size()));
    for (const auto& r : vegDefs) {
        s13.u16(r.requests);
        s13.u32(r.seed);
        s13.u8(r.sideMode);
        for (std::uint8_t v : r.minScaleByte) s13.u8(v);
        for (std::uint8_t v : r.maxScaleByte) s13.u8(v);
        for (std::uint16_t v : r.primaryChoice) s13.u16(v);
        for (std::uint16_t v : r.fallbackChoice) s13.u16(v);
        for (float v : r.minYawRad) s13.f32(v);
        for (float v : r.maxYawRad) s13.f32(v);
        s13.f32(r.maxOffsetDist);
        s13.u8(r.angleJitterDeg);
        s13.f32(r.minSpacingHalf);
        s13.f32(r.falloffStartPct);
        s13.f32(r.falloffPullPct);
        s13.u8(r.closedLoop);
        s13.u16(static_cast<std::uint16_t>(r.points.size()));
        for (const auto& pt : r.points) {
            s13.f32(pt.x);
            s13.f32(pt.z);
        }
    }
    b.section(13, static_cast<std::uint32_t>(s13.data.size()), s13.data);

    Buf zero2;
    zero2.u16(0u);
    b.section(15, 4u, zero2.data);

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
    b.section(20, 1u, emptySingle);
    b.section(21, 1u, emptySingle);
    b.section(22, 0u, zero4.data);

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
            s23.u8(0u);
        }
    }
    b.section(23, static_cast<std::uint32_t>(s23.data.size()), s23.data);
    b.u8(2u);
    return b.data;
}

struct SyntheticSsmTri {
    std::array<std::uint16_t, 3> idx{0u, 1u, 2u};
    std::uint16_t group = 0u;
    std::array<std::uint32_t, 6> uvBits{0u, 0u, 0u, 0u, 0u, 0u};
};

struct SyntheticSsmGroup {
    std::uint32_t flags0 = 0x02u;
    std::uint32_t flags1 = 0u;
    std::string name;
    std::uint8_t frame0GroupByte = 1u;
    std::vector<std::pair<std::uint16_t, std::string>> skins;
    std::vector<std::pair<std::string, std::string>> tags;
};

struct SyntheticSsmClip {
    std::string name;
    std::vector<std::uint16_t> frames;
    std::vector<std::uint32_t> durationBits;
};

struct SyntheticSsmSpec {
    std::vector<std::array<std::uint32_t, 3>> vertexBits;
    std::vector<SyntheticSsmTri> tris;
    std::vector<std::pair<std::uint32_t, std::string>> materials;
    std::vector<SyntheticSsmGroup> groups;
    std::vector<SyntheticSsmClip> clips;
    std::vector<std::pair<std::string, std::string>> modelTags;
};

std::array<std::uint32_t, 3> vecBits(float x, float y, float z) noexcept {
    return {floatBits(x), floatBits(y), floatBits(z)};
}

std::vector<char> buildSyntheticSsm(const SyntheticSsmSpec& spec) {
    Buf b;
    b.raw("SSMO", 4);
    b.u32(1u);
    b.u16(static_cast<std::uint16_t>(spec.vertexBits.size()));
    b.u16(static_cast<std::uint16_t>(spec.tris.size()));
    b.u16(static_cast<std::uint16_t>(spec.materials.size()));
    b.u16(1u); // frameCount = 1
    b.u16(static_cast<std::uint16_t>(spec.clips.size()));
    b.u16(static_cast<std::uint16_t>(spec.groups.size()));
    b.u16(static_cast<std::uint16_t>(spec.modelTags.size()));

    for (const auto& t : spec.tris) {
        b.u16(t.idx[0]);
        b.u16(t.idx[1]);
        b.u16(t.idx[2]);
        b.u16(0u);
        for (std::uint32_t uv : t.uvBits) b.u32(uv);
        b.u16(t.group);
        b.u16(0u);
    }

    for (const auto& mat : spec.materials) {
        b.u32(mat.first);
        b.str(mat.second);
    }

    // Frame 0
    b.zeros(8);
    b.str("Frame-0");
    for (const auto& g : spec.groups) {
        b.u8(g.frame0GroupByte);
    }
    for (const auto& v : spec.vertexBits) {
        b.u32(v[0]);
        b.u32(v[1]);
        b.u32(v[2]);
    }

    for (const auto& clip : spec.clips) {
        b.zeros(8);
        b.u16(static_cast<std::uint16_t>(clip.frames.size()));
        b.str(clip.name);
        for (std::uint16_t fIdx : clip.frames) b.u16(fIdx);
        for (std::uint32_t dBits : clip.durationBits) b.u32(dBits);
    }

    for (const auto& g : spec.groups) {
        b.u32(g.flags0);
        b.u32(g.flags1);
        b.str(g.name);
        b.u16(static_cast<std::uint16_t>(g.skins.size()));
        for (const auto& s : g.skins) {
            b.u16(s.first);
            b.str(s.second);
        }
        b.u16(static_cast<std::uint16_t>(g.tags.size()));
        if (!g.tags.empty()) {
            b.u8(0u);
            for (const auto& kv : g.tags) {
                b.str(kv.first);
                b.str(kv.second);
            }
        }
    }

    if (!spec.modelTags.empty()) {
        b.u8(0u);
        for (const auto& kv : spec.modelTags) {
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

    std::uint16_t emitKind24(const std::string& cat,
                             const std::string& item,
                             const std::string& subdir,
                             const std::vector<std::string>& texturePaths,
                             const std::vector<std::uint16_t>& depIds = {}) {
        const std::uint16_t id = emitObjectHeader("SCatalogItem");
        b.u32(0u);
        b.u32(24u);
        text(cat);
        text(item);
        text(subdir);
        b.zeros(14);
        b.u32(1u);
        b.u16(static_cast<std::uint16_t>(texturePaths.size()));
        for (const auto& texPath : texturePaths) {
            (void)emitObjectHeader("STextureData");
            text(texPath);
            b.zeros(16);
        }
        b.u32(0u); // tags = 0
        b.zeros(6);
        b.u16(static_cast<std::uint16_t>(depIds.size()));
        for (std::uint16_t dep : depIds) b.u16(dep);
        return id;
    }

    pp::Catalog finish() const {
        pp::Reader reader(b.data);
        return pp::Catalog(reader);
    }
};

// ---------------------------------------------------------------------------
// 1. Synthetic Tests: ZoneMap::regions (Positive + Negative)
// ---------------------------------------------------------------------------

void verifySection10WalkAndParity(const pp::ZoneMap& map) {
    pp::require(map.sections.size() == 12u && map.sections[2].type == 10u,
                "zone section 10 index mismatch");
    const auto& sec10 = map.sections[2];
    pp::require(sec10.end - sec10.offset == 6u + static_cast<std::size_t>(sec10.declared),
                "section 10 declared span mismatch");
    pp::require(map.regions.size() == map.areas.size(),
                "regions and areas 1:1 size parity");

    std::size_t cursor = sec10.offset + 6u + 4u; // 6-byte section header + u32 count
    for (std::size_t i = 0u; i < map.regions.size(); ++i) {
        const auto& reg = map.regions[i];
        const auto& area = map.areas[i];
        pp::require(reg.offset == area.offset &&
                        reg.name == area.name &&
                        reg.polygon.size() == static_cast<std::size_t>(area.points),
                    "regions[i] vs areas[i] parity");
        pp::require(reg.offset == cursor, "region start offset walk mismatch");
        pp::require(reg.name.find('\0') == std::string::npos, "region name embedded NUL");

        cursor += 2u + reg.name.size() + 2u; // u16 nameLen + name + u16 pairCount
        for (const auto& kv : reg.pairs) {
            pp::require(kv.first.find('\0') == std::string::npos &&
                            kv.second.find('\0') == std::string::npos,
                        "region pair embedded NUL");
            cursor += 4u + kv.first.size() + kv.second.size();
        }
        pp::require(reg.metaOffset == cursor, "region metaOffset walk mismatch");
        cursor += 8u + 2u; // 8-byte rawMeta + u16 pointCount
        pp::require(reg.polygonOffset == cursor, "region polygonOffset walk mismatch");
        for (const auto& pt : reg.polygon) {
            pp::require(std::isfinite(pt.x) && std::isfinite(pt.z),
                        "region polygon coordinate non-finite");
        }
        cursor += reg.polygon.size() * 8u;
    }
    pp::require(cursor == sec10.end, "section 10 exact byte consumption");
}

void testSyntheticZoneRegionsPositive() {
    // 1. Empty Section 10 (count == 0).
    {
        const auto p10 = encodeSection10Payload({});
        const auto bytes = buildSyntheticZone(1u, 1u, 16.f,
                                              static_cast<std::uint32_t>(p10.size()), p10);
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);
        pp::require(map.regions.empty() && map.areas.empty(), "empty section 10 regions");
        verifySection10WalkAndParity(map);
        pp::require(pp::zonePlacements(map).empty() && pp::dinoPlacements(map).empty(),
                    "empty section 10 emits zero placements");
    }

    // 2. Multi-region Section 10: 0 pairs, duplicate/case-preserved pairs, empty name/key/value,
    //    non-zero rawMeta, 0-point & concave polygons, negative & -0.0f bit-exact coordinates.
    {
        const std::uint32_t negZeroBits = 0x80000000u;
        const std::uint32_t posZeroBits = 0x00000000u;
        const std::vector<SyntheticRegionSpec> specs{
            {
                "Territory TRex",
                {},
                {1u, 0u},
                {},
            },
            {
                "Concave Mix",
                {
                    {"Territory", "Styracosaurus"},
                    {"Key", "ValA"},
                    {"key", "ValB"},
                    {"Key", "ValC"},
                    {"EmptyVal", ""},
                    {"", "EmptyKey"},
                },
                {0x12345678u, 0xCAFEBABEu},
                {
                    {negZeroBits, floatBits(-12.5f)},
                    {floatBits(100.25f), posZeroBits},
                    {floatBits(40.f), floatBits(20.f)},
                    {floatBits(10.f), floatBits(90.75f)},
                },
            },
            {
                "",
                {{"Bland", "75"}},
                {0u, 0xFFFFFFFFu},
                {
                    ptBits(-1024.5f, 2048.125f),
                    ptBits(0.000244140625f, -0.000244140625f),
                    ptBits(1e-30f, -1e-30f),
                },
            },
        };
        const auto p10 = encodeSection10Payload(specs);
        const auto bytes = buildSyntheticZone(1u, 1u, 16.f,
                                              static_cast<std::uint32_t>(p10.size()), p10);
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);
        verifySection10WalkAndParity(map);
        pp::require(map.regions.size() == 3u, "synthetic section 10 region count");

        // Region 0
        pp::require(map.regions[0].name == "Territory TRex" &&
                        map.regions[0].pairs.empty() &&
                        map.regions[0].rawMeta == std::array<std::uint32_t, 2>{1u, 0u} &&
                        map.regions[0].polygon.empty(),
                    "synthetic region 0 lossless decode");

        // Region 1
        const auto& r1 = map.regions[1];
        pp::require(r1.name == "Concave Mix" &&
                        r1.pairs == specs[1].pairs &&
                        r1.rawMeta == std::array<std::uint32_t, 2>{0x12345678u, 0xCAFEBABEu} &&
                        r1.polygon.size() == 4u &&
                        floatBits(r1.polygon[0].x) == negZeroBits &&
                        floatBits(r1.polygon[0].z) == floatBits(-12.5f) &&
                        floatBits(r1.polygon[1].x) == floatBits(100.25f) &&
                        floatBits(r1.polygon[1].z) == posZeroBits &&
                        floatBits(r1.polygon[2].x) == floatBits(40.f) &&
                        floatBits(r1.polygon[2].z) == floatBits(20.f) &&
                        floatBits(r1.polygon[3].x) == floatBits(10.f) &&
                        floatBits(r1.polygon[3].z) == floatBits(90.75f),
                    "synthetic region 1 lossless pairs, rawMeta, and bit-exact polygon");

        // Region 2
        const auto& r2 = map.regions[2];
        pp::require(r2.name.empty() &&
                        r2.pairs.size() == 1u &&
                        r2.pairs[0] == std::pair<std::string, std::string>{"Bland", "75"} &&
                        r2.rawMeta == std::array<std::uint32_t, 2>{0u, 0xFFFFFFFFu} &&
                        r2.polygon.size() == 3u &&
                        floatBits(r2.polygon[0].x) == floatBits(-1024.5f) &&
                        floatBits(r2.polygon[2].x) == floatBits(1e-30f) &&
                        floatBits(r2.polygon[2].z) == floatBits(-1e-30f),
                    "synthetic region 2 empty name and small finite floats");

        // Lossless Section 10 retention must never invent placements or dinosaur spawns.
        pp::require(pp::zonePlacements(map).empty() && pp::dinoPlacements(map).empty(),
                    "populated section 10 regions must not invent spawns");
    }
}

void testSyntheticZoneRegionsNegative() {
    auto expectZoneReject = [](const std::vector<char>& bytes, const char* label) {
        expectThrowsRuntime([&]() {
            pp::Reader r(bytes);
            const pp::ZoneMap m(r);
            (void)m;
        }, label);
    };

    const SyntheticRegionSpec baseReg{
        "Alpha",
        {{"Territory", "TRex"}},
        {1u, 0u},
        {ptBits(1.f, 2.f), ptBits(3.f, 4.f)},
    };
    const auto validOne = encodeSection10Payload({baseReg});

    // 1. declared == 0 (missing u32 count).
    expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, 0u, {}), "s10 declared 0");

    // 2. declared past EOF.
    expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, 50000u, validOne), "s10 declared past EOF");

    // 3. declared shorter than record while subsequent sections remain (strict BoundedSlice).
    expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, 12u, validOne), "s10 declared shorter than record");

    // 4. Trailing byte when count == 0.
    {
        std::vector<char> extra{0, 0, 0, 0, 0};
        expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, 5u, extra), "s10 trailing byte count 0");
    }

    // 5. Trailing byte after valid record.
    {
        auto extra = validOne;
        extra.push_back(0);
        expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(extra.size()), extra),
                         "s10 trailing byte after record");
    }

    // 6. Inflated count (2 and 0xFFFFFFFF).
    {
        auto bad = validOne;
        bad[0] = 2;
        expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(bad.size()), bad),
                         "s10 inflated count 2");
        bad[0] = static_cast<char>(0xFF);
        bad[1] = static_cast<char>(0xFF);
        bad[2] = static_cast<char>(0xFF);
        bad[3] = static_cast<char>(0xFF);
        expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(bad.size()), bad),
                         "s10 inflated count UINT32_MAX");
    }

    // 7. Truncated inside name / pairCount / pair / meta / pointCount / polygon.
    for (std::size_t cut : {std::size_t{5}, std::size_t{8}, std::size_t{12}, std::size_t{16},
                            std::size_t{22}, std::size_t{30}, std::size_t{36}, validOne.size() - 1u}) {
        std::vector<char> trunc(validOne.begin(), validOne.begin() + static_cast<std::ptrdiff_t>(cut));
        expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(trunc.size()), trunc),
                         "s10 truncated record");
    }

    // 8. Inflated pairCount eating into meta/pointCount.
    {
        // validOne layout: [0..3] count=1, [4..5] nameLen=5, [6..10] "Alpha", [11..12] pairCount=1
        auto bad = validOne;
        bad[11] = 10;
        bad[12] = 0;
        expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(bad.size()), bad),
                         "s10 inflated pairCount");
    }

    // 9. Inflated pointCount eating into region 1's mandatory 14 bytes in a 2-region payload.
    {
        const SyntheticRegionSpec emptyReg{"", {}, {0u, 0u}, {}};
        auto twoRegs = encodeSection10Payload({emptyReg, emptyReg});
        // Region 0: [4..5] nameLen=0, [6..7] pairs=0, [8..15] meta, [16..17] pointCount=0
        twoRegs[16] = 2;
        twoRegs[17] = 0;
        expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(twoRegs.size()), twoRegs),
                         "s10 inflated pointCount across region boundary");
    }

    // 10. Embedded NUL in name, pair key, and pair value.
    {
        SyntheticRegionSpec badName = baseReg;
        badName.name = std::string("Al\0ha", 5u);
        const auto p = encodeSection10Payload({badName});
        expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(p.size()), p),
                         "s10 embedded NUL in name");
    }
    {
        SyntheticRegionSpec badKey = baseReg;
        badKey.pairs = {{std::string("K\0y", 3u), "Val"}};
        const auto p = encodeSection10Payload({badKey});
        expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(p.size()), p),
                         "s10 embedded NUL in pair key");
    }
    {
        SyntheticRegionSpec badVal = baseReg;
        badVal.pairs = {{"Key", std::string("V\0l", 3u)}};
        const auto p = encodeSection10Payload({badVal});
        expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(p.size()), p),
                         "s10 embedded NUL in pair value");
    }

    // 11. Non-finite binary32 polygon coordinates (qNaN, sNaN, +Inf, -Inf) in X and Z.
    for (std::uint32_t badBits : {0x7FC00001u, 0x7F800001u, 0x7F800000u, 0xFF800000u}) {
        {
            SyntheticRegionSpec badX = baseReg;
            badX.rawPointBits = {{badBits, floatBits(1.f)}};
            const auto p = encodeSection10Payload({badX});
            expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(p.size()), p),
                             "s10 non-finite polygon X");
        }
        {
            SyntheticRegionSpec badZ = baseReg;
            badZ.rawPointBits = {{floatBits(1.f), badBits}};
            const auto p = encodeSection10Payload({badZ});
            expectZoneReject(buildSyntheticZone(1u, 1u, 16.f, static_cast<std::uint32_t>(p.size()), p),
                             "s10 non-finite polygon Z");
        }
    }
}

// ---------------------------------------------------------------------------
// 2. Synthetic Tests: Surface Predicate & queryZoneSurfaces (004E8450 / 004E84A0)
// ---------------------------------------------------------------------------

void testSyntheticVegetationSurfaces() {
    // 1. matchZoneSurfaceCode exhaustive predicate modes.
    pp::require(pp::matchZoneSurfaceCode(0x43u, 0x43u, 0u) &&
                    !pp::matchZoneSurfaceCode(0x07u, 0x43u, 0u) &&
                    !pp::matchZoneSurfaceCode(0x47u, 0x43u, 0u) &&
                    pp::matchZoneSurfaceCode(0x00u, 0x00u, 0u),
                "matchZoneSurfaceCode mode 0 Exact");

    pp::require(pp::matchZoneSurfaceCode(0x07u, 0x04u, 1u) &&
                    pp::matchZoneSurfaceCode(0x04u, 0x04u, 1u) &&
                    !pp::matchZoneSurfaceCode(0x43u, 0x04u, 1u) &&
                    pp::matchZoneSurfaceCode(0x07u, 0x05u, 1u) &&
                    !pp::matchZoneSurfaceCode(0x06u, 0x05u, 1u) &&
                    pp::matchZoneSurfaceCode(0x00u, 0x00u, 1u),
                "matchZoneSurfaceCode mode 1 AllBits");

    pp::require(pp::matchZoneSurfaceCode(0x06u, 0x05u, 2u) &&
                    pp::matchZoneSurfaceCode(0x07u, 0x04u, 2u) &&
                    !pp::matchZoneSurfaceCode(0x08u, 0x05u, 2u) &&
                    !pp::matchZoneSurfaceCode(0xFFu, 0x00u, 2u),
                "matchZoneSurfaceCode mode 2 AnyBit");

    pp::require(!pp::matchZoneSurfaceCode(0x07u, 0x07u, 3u) &&
                    !pp::matchZoneSurfaceCode(0xFFu, 0xFFu, 255u),
                "matchZoneSurfaceCode unknown mode returns false");

    const pp::ZoneSurfaceQuerySlot slotTerrain{0x04u, pp::ZoneSurfacePredMode::AllBits};
    const pp::ZoneSurfaceQuerySlot slotWater{0x43u, pp::ZoneSurfacePredMode::Exact};
    const pp::ZoneSurfaceQuerySlot slotAny{0x18u, pp::ZoneSurfacePredMode::AnyBit};
    pp::require(pp::matchZoneSurfaceCode(0x07u, slotTerrain) &&
                    !pp::matchZoneSurfaceCode(0x43u, slotTerrain) &&
                    pp::matchZoneSurfaceCode(0x43u, slotWater) &&
                    !pp::matchZoneSurfaceCode(0x07u, slotWater) &&
                    pp::matchZoneSurfaceCode(0x10u, slotAny) &&
                    !pp::matchZoneSurfaceCode(0x07u, slotAny),
                "matchZoneSurfaceCode slot overload");

    // 2. Stacked surface layers in cell (0, 0).
    const auto p10 = encodeSection10Payload({});
    const std::vector<SyntheticSurfaceLayer> layers{
        {0x07u, 10.0f}, // terrain low
        {0x05u, 15.0f}, // terrain bit 0x04 set, code != 0x07
        {0x43u, 25.0f}, // water
        {0x07u, 30.0f}, // terrain high
        {0x10u, 50.0f}, // non-terrain/non-water highest overall
    };
    const auto bytes = buildSyntheticZone(2u, 2u, 16.f,
                                          static_cast<std::uint32_t>(p10.size()), p10,
                                          {}, {}, {}, layers);
    pp::Reader reader(bytes);
    const pp::ZoneMap map(reader);

    // maxY = 100.0 -> both slots match (terrain=30.0, water=25.0), highestAny=50.0.
    {
        const auto res = pp::queryZoneTerrainAndWaterSurfaces(map, 5.0, 5.0, 100.0);
        pp::require(res.matchedMask == 0x3u &&
                        res.heights.size() == 2u &&
                        nearDouble(res.heights[0], 30.0) &&
                        nearDouble(res.heights[1], 25.0) &&
                        res.highestAny.has_value() &&
                        nearDouble(*res.highestAny, 50.0),
                    "queryZoneTerrainAndWaterSurfaces maxY=100");
    }

    // Strict < maxY boundary: maxY = 30.0 excludes y=30.0 -> slot 0 selects code 0x05 at 15.0!
    {
        const auto res = pp::queryZoneTerrainAndWaterSurfaces(map, 5.0, 5.0, 30.0);
        pp::require(res.matchedMask == 0x3u &&
                        nearDouble(res.heights[0], 15.0) &&
                        nearDouble(res.heights[1], 25.0) &&
                        res.highestAny.has_value() &&
                        nearDouble(*res.highestAny, 50.0),
                    "queryZoneTerrainAndWaterSurfaces strict < maxY boundary");
    }

    // maxY = 25.0 excludes water at 25.0 -> only slot 0 matches (slot 1 stays 0.0 because mask != 0).
    {
        const auto res = pp::queryZoneTerrainAndWaterSurfaces(map, 5.0, 5.0, 25.0);
        pp::require(res.matchedMask == 0x1u &&
                        nearDouble(res.heights[0], 15.0) &&
                        res.heights[1] == 0.0 &&
                        res.highestAny.has_value() &&
                        nearDouble(*res.highestAny, 50.0),
                    "queryZoneTerrainAndWaterSurfaces partial match leaves unmatched slot 0");
    }

    // maxY = 10.0 excludes everything -> matchedMask == 0 and every slot falls back to highestAny (50.0).
    {
        const auto res = pp::queryZoneTerrainAndWaterSurfaces(map, 5.0, 5.0, 10.0);
        pp::require(res.matchedMask == 0u &&
                        res.heights.size() == 2u &&
                        nearDouble(res.heights[0], 50.0) &&
                        nearDouble(res.heights[1], 50.0) &&
                        res.highestAny.has_value() &&
                        nearDouble(*res.highestAny, 50.0),
                    "queryZoneTerrainAndWaterSurfaces zero-match highestAny fallback");
    }

    // Empty cell / out-of-bounds query.
    {
        const auto emptyCell = pp::queryZoneTerrainAndWaterSurfaces(map, 20.0, 20.0, 100.0);
        pp::require(emptyCell.matchedMask == 0u &&
                        !emptyCell.highestAny.has_value() &&
                        emptyCell.heights == std::vector<double>{0.0, 0.0},
                    "queryZoneTerrainAndWaterSurfaces empty cell");
        const auto oob = pp::queryZoneTerrainAndWaterSurfaces(map, -5.0, 5.0, 100.0);
        pp::require(oob.matchedMask == 0u && !oob.highestAny.has_value(),
                    "queryZoneTerrainAndWaterSurfaces out of bounds");
    }

    // Empty slots & 32-slot bit-31 boundary.
    {
        const auto noSlots = pp::queryZoneSurfaces(map, 5.0, 5.0, 100.0, {});
        pp::require(noSlots.matchedMask == 0u && noSlots.heights.empty() &&
                        noSlots.highestAny.has_value() && nearDouble(*noSlots.highestAny, 50.0),
                    "queryZoneSurfaces empty slots");

        std::vector<pp::ZoneSurfaceQuerySlot> slots32(
            32u, pp::ZoneSurfaceQuerySlot{0x80u, pp::ZoneSurfacePredMode::Exact});
        slots32[31] = pp::ZoneSurfaceQuerySlot{0x10u, pp::ZoneSurfacePredMode::AnyBit};
        const auto res32 = pp::queryZoneSurfaces(map, 5.0, 5.0, 100.0, slots32);
        pp::require(res32.matchedMask == 0x80000000u &&
                        res32.heights.size() == 32u &&
                        nearDouble(res32.heights[31], 50.0),
                    "queryZoneSurfaces 32 slots bit 31");
    }

    // Rejections: non-finite args and > 32 slots.
    const double nanD = std::numeric_limits<double>::quiet_NaN();
    const double infD = std::numeric_limits<double>::infinity();
    expectThrowsRuntime([&]() { (void)pp::queryZoneTerrainAndWaterSurfaces(map, nanD, 5.0, 100.0); },
                        "queryZoneSurfaces rejects NaN x");
    expectThrowsRuntime([&]() { (void)pp::queryZoneTerrainAndWaterSurfaces(map, 5.0, infD, 100.0); },
                        "queryZoneSurfaces rejects Inf z");
    expectThrowsRuntime([&]() { (void)pp::queryZoneTerrainAndWaterSurfaces(map, 5.0, 5.0, -infD); },
                        "queryZoneSurfaces rejects -Inf maxY");
    {
        std::vector<pp::ZoneSurfaceQuerySlot> slots33(33u);
        expectThrowsRuntime([&]() { (void)pp::queryZoneSurfaces(map, 5.0, 5.0, 100.0, slots33); },
                            "queryZoneSurfaces rejects > 32 slots");
    }
}

// ---------------------------------------------------------------------------
// 3. Synthetic Tests: gfx_treedensity Filter & TREE-* STX Tags
// ---------------------------------------------------------------------------

void testSyntheticDensityAndTreeTags() {
    // 1. makeTreeDensityMask & passesTreeDensityFilter.
    pp::require(pp::makeTreeDensityMask((std::numeric_limits<std::int32_t>::min)()) ==
                    std::array<bool, 4>{false, false, false, false} &&
                    pp::makeTreeDensityMask(-1) == std::array<bool, 4>{false, false, false, false} &&
                    pp::makeTreeDensityMask(0) == std::array<bool, 4>{true, false, false, false} &&
                    pp::makeTreeDensityMask(1) == std::array<bool, 4>{true, true, false, false} &&
                    pp::makeTreeDensityMask(2) == std::array<bool, 4>{true, true, true, false} &&
                    pp::makeTreeDensityMask(3) == std::array<bool, 4>{true, true, true, true} &&
                    pp::makeTreeDensityMask((std::numeric_limits<std::int32_t>::max)()) ==
                        std::array<bool, 4>{true, true, true, true},
                "makeTreeDensityMask verified thresholds");

    std::vector<pp::VegetationInstance> insts(8u);
    for (std::uint32_t i = 0u; i < 8u; ++i) {
        insts[i].densityCounter = i;
    }
    const std::array<std::pair<std::int32_t, std::size_t>, 5> expectedDensityCounts{{
        {-1, 0u},
        {0, 2u},
        {1, 4u},
        {2, 6u},
        {3, 8u},
    }};
    for (const auto& [density, expectedCount] : expectedDensityCounts) {
        const auto filtered = pp::filterVegetationByDensity(insts, density);
        pp::require(filtered.size() == expectedCount, "filterVegetationByDensity count");
        for (const auto& item : filtered) {
            pp::require(pp::passesTreeDensityFilter(item.densityCounter, density),
                        "filterVegetationByDensity consistency");
        }
    }

    // 2. parseTreeTextureTags defaults, precedence, clamping, and malformed input handling.
    {
        const auto def = pp::parseTreeTextureTags({});
        pp::require(def.youngScale == 2.0f && def.oldScale == 2.0f &&
                        def.oscillator1 == 0u && def.oscillator2 == 0u && def.shadeLevel == 0u &&
                        !def.hasYoungScale && !def.hasOldScale &&
                        !def.hasOscillator1 && !def.hasOscillator2 && !def.hasShadeLevel,
                    "parseTreeTextureTags defaults");

        const std::vector<std::pair<std::string, std::string>> header{
            {"tree-youngscale", "  12.5 "},
            {"TREE-Oscillator1", "15"},
            {"TREE-Oscillator2", "-1"},
            {"TREE-ShadeLevel", "200"},
        };
        const std::vector<std::pair<std::string, std::string>> desc{
            {"TREE-YoungScale", "99.0"},
            {"TREE-OldScale", " -0.0 "},
            {"TREE-Oscillator1", "2"},
        };
        const auto parsed = pp::parseTreeTextureTags(header, desc);
        pp::require(parsed.hasYoungScale && parsed.youngScale == 12.5f &&
                        parsed.hasOldScale && floatBits(parsed.oldScale) == floatBits(0.f) &&
                        parsed.hasOscillator1 && parsed.oscillator1 == 9u &&
                        parsed.hasOscillator2 && parsed.oscillator2 == 9u &&
                        parsed.hasShadeLevel && parsed.shadeLevel == 200u,
                    "parseTreeTextureTags precedence, clamping, and -0 canonicalization");

        const std::vector<std::pair<std::string, std::string>> malformed{
            {"TREE-YoungScale", "NaN"},
            {"TREE-OldScale", "1e40"},
            {"TREE-Oscillator1", "3abc"},
            {"TREE-Oscillator2", std::string("2\x01", 2u)},
            {"TREE-ShadeLevel", ""},
        };
        const auto bad = pp::parseTreeTextureTags(malformed);
        pp::require(bad.youngScale == 2.0f && bad.oldScale == 2.0f &&
                        bad.oscillator1 == 0u && bad.oscillator2 == 0u && bad.shadeLevel == 0u &&
                        !bad.hasYoungScale && !bad.hasOldScale &&
                        !bad.hasOscillator1 && !bad.hasOscillator2 && !bad.hasShadeLevel,
                    "parseTreeTextureTags ignores malformed/non-finite/control tokens");
    }
}

// ---------------------------------------------------------------------------
// 4. Synthetic Tests: Seasonal Fallback & Catalog Kind-24 Billboard Skins
// ---------------------------------------------------------------------------

void testSyntheticBillboardSkins() {
    // 1. seasonalModelTextureFallbackBasename exact affixes & safety.
    pp::require(pp::seasonalModelTextureFallbackBasename("SeasonalModels-seaweed01--24-0") ==
                    std::optional<std::string>{"seaweed01.stx"} &&
                    pp::seasonalModelTextureFallbackBasename("SeasonalModels-Mixed_Leaf--24-0") ==
                        std::optional<std::string>{"mixed_leaf.stx"},
                "seasonalModelTextureFallbackBasename valid cases");

    for (std::string_view bad : {
             std::string_view{""},
             std::string_view{"seasonalmodels-seaweed01--24-0"}, // prefix case-sensitive
             std::string_view{"SeasonalModels-seaweed01--24-1"}, // wrong suffix
             std::string_view{"SeasonalModels-seaweed01-sub-24-0"},
             std::string_view{"SeasonalModels---24-0"},
             std::string_view{"SeasonalModels-   --24-0"},
             std::string_view{"SeasonalModels-.--24-0"},
             std::string_view{"SeasonalModels-..--24-0"},
             std::string_view{"SeasonalModels-a/b--24-0"},
             std::string_view{"SeasonalModels-a\\b--24-0"},
             std::string_view{"SeasonalModels-a;b--24-0"},
             std::string_view{"SeasonalModels-a\nb--24-0"},
         }) {
        pp::require(!pp::seasonalModelTextureFallbackBasename(bad).has_value(),
                    "seasonalModelTextureFallbackBasename rejects invalid/unsafe input");
    }

    // 2. resolveCatalogKind24BillboardSkin via synthetic Catalog.
    SyntheticCatalogBuilder cb;
    cb.begin(7u);
    const auto idSea1 = cb.emitKind24(
        "SeasonalModels", "seaweed01", "models\\trees\\sprites",
        {"models\\trees\\sprites\\seaweed01.stx"});
    const auto idEmptySub = cb.emitKind24(
        "SeasonalModels", "reed01", "",
        {"file;models/trees/Reed01.STX"});
    (void)cb.emitKind24(
        "SeasonalModels", "dup_same", "subA",
        {"models\\a\\same_leaf.stx"});
    (void)cb.emitKind24(
        "SeasonalModels", "dup_same", "subB",
        {"models\\b\\SAME_LEAF.STX"});
    (void)cb.emitKind24(
        "SeasonalModels", "dup_diff", "subA",
        {"models\\a\\leaf_a.stx"});
    (void)cb.emitKind24(
        "SeasonalModels", "dup_diff", "subB",
        {"models\\b\\leaf_b.stx"});
    (void)cb.emitKind24(
        "SeasonalModels", "unsafe_tex", "subA",
        {"models\\..\\escape.stx", "models\\not_stx.bmp", "models\\dir\\"});
    const pp::Catalog cat = cb.finish();

    // Full 3-part match & 2-part empty-subdir match against 3-part record.
    {
        const auto full = pp::resolveCatalogKind24BillboardSkin(
            cat, "SeasonalModels-seaweed01-models\\trees\\sprites-24-0", false);
        pp::require(full.has_value() && full->itemId == idSea1 &&
                        full->stxBasename == "seaweed01.stx" &&
                        full->resolvedViaCatalog && !full->resolvedViaSeasonalFallback,
                    "kind-24 full 3-part catalog match");

        const auto twoPart = pp::resolveCatalogKind24BillboardSkin(
            cat, "  SEASONALMODELS-SEAWEED01--24-0 ", false);
        pp::require(twoPart.has_value() && twoPart->itemId == idSea1 &&
                        twoPart->stxBasename == "seaweed01.stx" &&
                        twoPart->resolvedViaCatalog && !twoPart->resolvedViaSeasonalFallback,
                    "kind-24 2-part fallback match against 3-part record");

        const auto directEmpty = pp::resolveCatalogKind24BillboardSkin(
            cat, "SeasonalModels-reed01--24-0", false);
        pp::require(directEmpty.has_value() && directEmpty->itemId == idEmptySub &&
                        directEmpty->stxBasename == "reed01.stx" &&
                        directEmpty->resolvedViaCatalog,
                    "kind-24 empty-subdir direct match");
    }

    // Duplicate same-basename succeeds; duplicate distinct-basename fails closed even with fallback=true.
    {
        const auto same = pp::resolveCatalogKind24BillboardSkin(cat, "SeasonalModels-dup_same--24-0", false);
        pp::require(same.has_value() && same->stxBasename == "same_leaf.stx" && same->resolvedViaCatalog,
                    "kind-24 duplicate identical stx basename allowed");

        const auto diffNoFb = pp::resolveCatalogKind24BillboardSkin(cat, "SeasonalModels-dup_diff--24-0", false);
        const auto diffWithFb = pp::resolveCatalogKind24BillboardSkin(cat, "SeasonalModels-dup_diff--24-0", true);
        pp::require(!diffNoFb.has_value() && !diffWithFb.has_value(),
                    "kind-24 ambiguous distinct stx basenames fail closed");
    }

    // Unsafe STextureData paths ignored; missing entry uses seasonal fallback only when allowed.
    {
        pp::require(!pp::resolveCatalogKind24BillboardSkin(cat, "SeasonalModels-unsafe_tex--24-0", false).has_value(),
                    "kind-24 rejects unsafe STextureData paths");

        pp::require(!pp::resolveCatalogKind24BillboardSkin(cat, "SeasonalModels-missing_fern--24-0", false).has_value(),
                    "kind-24 missing returns nullopt when seasonal fallback disabled");
        const auto fb = pp::resolveCatalogKind24BillboardSkin(cat, "SeasonalModels-missing_fern--24-0", true);
        pp::require(fb.has_value() && !fb->resolvedViaCatalog && fb->resolvedViaSeasonalFallback &&
                        fb->stxBasename == "missing_fern.stx" &&
                        fb->authoredTexturePath == "file;missing_fern.stx",
                    "kind-24 missing resolves via seasonal fallback when enabled");

        pp::require(!pp::resolveCatalogKind24BillboardSkin(cat, "", true).has_value() &&
                        !pp::resolveCatalogKind24BillboardSkin(cat, "bad\x01name", true).has_value(),
                    "kind-24 rejects empty/control rawName");
    }
}

// ---------------------------------------------------------------------------
// 5. Synthetic Tests: SSM Inspector & Model Skin / Visibility Planner
// ---------------------------------------------------------------------------

void testSyntheticSsmMetadataAndSkins() {
    // Rich 3-group synthetic tree:
    //   G0 "foliage" (flags0=0x02 visible), 1 skin -> "file;Leaf_Test.STX"
    //   G1 "Normal"  (flags0=0x08 anchor, unbound), 2 tris forming 3-4-5 right triangle scaled 0.5 -> maxEdge=2.5
    //   G2 "trunk"   (flags0=0x12 visible + collision), 2 skins -> [0] "SeasonalModels-bark01--24-0", [1] "file;unused.stx"
    SyntheticSsmSpec spec{};
    spec.vertexBits = {
        // G0 foliage verts (0..2)
        vecBits(-2.f, 0.f, 5.f),
        vecBits(3.f, 1.f, 5.f),
        vecBits(0.f, -1.f, 12.f),
        // G1 Normal anchor verts (3..6): rectangle (0,0,0), (1.5,0,0), (1.5,2.0,0), (0,2.0,0) -> diagonal=2.5, centroid=(0.75,1.0,0)
        vecBits(0.f, 0.f, 0.f),
        vecBits(1.5f, 0.f, 0.f),
        vecBits(1.5f, 2.f, 0.f),
        vecBits(0.f, 2.f, 0.f),
        // G2 trunk verts (7..9)
        vecBits(-0.5f, -0.5f, 0.f),
        vecBits(0.5f, 0.5f, 0.f),
        vecBits(0.f, 0.f, 6.f),
    };
    spec.tris = {
        {{0u, 1u, 2u}, 0u},
        {{3u, 4u, 5u}, 1u},
        {{3u, 5u, 6u}, 1u},
        {{7u, 8u, 9u}, 2u},
    };
    spec.materials = {
        {0x11u, "file;Leaf_Test.STX"},
        {0x22u, "SeasonalModels-bark01--24-0"},
        {0x33u, "file;unused.stx"},
    };
    spec.groups = {
        {0x02u, 0u, "foliage", 32u, {{0u, "NewSkin"}}, {}},
        {0x08u, 0u, "Normal", 1u, {}, {}},
        {0x12u, 0u, "trunk", 120u, {{1u, "NewSkin"}, {2u, "AltSkin"}}, {{"GroupTag", "Val"}}},
    };
    spec.clips = {
        {"idle", {0u}, {floatBits(0.25f)}},
    };
    spec.modelTags = {
        {"ClipToWater", "False"},
        {"DoShadows", "True"},
    };

    const auto ssmBytes = buildSyntheticSsm(spec);
    pp::Reader ssmReader(ssmBytes);
    const pp::Model model(ssmReader);
    const auto meta = pp::inspectVegetationSsmModel(ssmBytes);
    const auto metaReader = pp::inspectVegetationSsmModel(ssmReader);

    pp::require(meta.vertexCount == 10u && meta.triangleCount == 4u &&
                    meta.materialCount == 3u && meta.frameCount == 1u && meta.groupCount == 3u &&
                    meta.materialFlags == std::vector<std::uint32_t>{0x11u, 0x22u, 0x33u} &&
                    meta.frame0GroupBytes == std::vector<std::uint8_t>{32u, 1u, 120u} &&
                    meta.groups.size() == 3u &&
                    meta.groups[0].triangleCount == 1u &&
                    meta.groups[1].triangleCount == 2u &&
                    meta.groups[2].triangleCount == 1u &&
                    meta.anchorGroupIndex == std::optional<std::size_t>{1u} &&
                    meta.anchorTriangleCount == 2u &&
                    nearFloat(meta.anchorCentroidRaw.x, 0.75f) &&
                    nearFloat(meta.anchorCentroidRaw.y, 1.0f) &&
                    nearFloat(meta.anchorCentroidRaw.z, 0.0f) &&
                    nearFloat(meta.anchorMaxTriangleEdge, 2.5f) &&
                    !meta.clipToWater && meta.hasExplicitClipToWaterTag && meta.doShadows &&
                    meta.hasVisibleBounds &&
                    nearFloat(meta.visibleRawMin.x, -2.f) && nearFloat(meta.visibleRawMax.x, 3.f) &&
                    nearFloat(meta.visibleRawMin.y, -1.f) && nearFloat(meta.visibleRawMax.y, 1.f) &&
                    nearFloat(meta.visibleRawMin.z, 0.f) && nearFloat(meta.visibleRawMax.z, 12.f) &&
                    meta.hasTrunkBounds &&
                    nearFloat(meta.trunkRawMin.x, -0.5f) && nearFloat(meta.trunkRawMax.x, 0.5f) &&
                    nearFloat(meta.trunkRawMin.z, 0.f) && nearFloat(meta.trunkRawMax.z, 6.f) &&
                    meta.groupVisible == std::vector<bool>{true, false, true} &&
                    meta.groupSkinIndex == std::vector<std::size_t>{0u, 0u, 0u} &&
                    metaReader.anchorMaxTriangleEdge == meta.anchorMaxTriangleEdge &&
                    metaReader.groupVisible == meta.groupVisible,
                "inspectVegetationSsmModel rich synthetic tree");

    // Verify DoShadows is exact case-sensitive (004F308E) and ClipToWater defaults true when absent.
    {
        SyntheticSsmSpec lowerTagSpec = spec;
        lowerTagSpec.modelTags = {{"doshadows", "True"}};
        const auto m2 = pp::inspectVegetationSsmModel(buildSyntheticSsm(lowerTagSpec));
        pp::require(m2.clipToWater && !m2.hasExplicitClipToWaterTag && !m2.doShadows,
                    "DoShadows case-sensitive and ClipToWater default true");
    }

    // Verify exact "Normal" wins over case-insensitive "normal", and "normal" works as fallback.
    {
        SyntheticSsmSpec icaseSpec = spec;
        icaseSpec.groups[1].name = "normal";
        const auto mIcase = pp::inspectVegetationSsmModel(buildSyntheticSsm(icaseSpec));
        pp::require(mIcase.anchorGroupIndex == std::optional<std::size_t>{1u},
                    "case-insensitive anchor group fallback");

        SyntheticSsmSpec bothSpec = spec;
        bothSpec.groups[0].name = "normal";
        bothSpec.groups[1].name = "Normal";
        const auto mBoth = pp::inspectVegetationSsmModel(buildSyntheticSsm(bothSpec));
        pp::require(mBoth.anchorGroupIndex == std::optional<std::size_t>{1u},
                    "exact Normal anchor group takes precedence over lowercase normal");
    }

    // resolveVegetationModelSkins & buildVegetationGroupVisibilityMask (with and without ssmMeta).
    {
        const auto planWithMeta = pp::resolveVegetationModelSkins(model, &meta);
        pp::require(planWithMeta.anchorGroupIndex == std::optional<std::size_t>{1u} &&
                        !planWithMeta.clipToWater && planWithMeta.doShadows &&
                        planWithMeta.groupVisible == std::vector<bool>{true, false, true} &&
                        planWithMeta.groupSkinIndex == std::vector<std::size_t>{0u, 0u, 0u} &&
                        planWithMeta.materials.size() == 3u &&
                        planWithMeta.materials[0].isFileScheme &&
                        planWithMeta.materials[0].stxBasename == "leaf_test.stx" &&
                        !planWithMeta.materials[1].isFileScheme &&
                        planWithMeta.materials[1].stxBasename.empty() &&
                        planWithMeta.materials[1].seasonalFallbackStxBasename ==
                            std::optional<std::string>{"bark01.stx"} &&
                        planWithMeta.groups[0].visible && !planWithMeta.groups[0].isAnchorGroup &&
                        planWithMeta.groups[0].hasSkin && planWithMeta.groups[0].selectedSkinIndex == 0u &&
                        planWithMeta.groups[0].selectedSkinName == "NewSkin" &&
                        planWithMeta.groups[0].resolvedStxBasename == "leaf_test.stx" &&
                        !planWithMeta.groups[1].visible && planWithMeta.groups[1].isAnchorGroup &&
                        !planWithMeta.groups[1].hasSkin && !planWithMeta.groups[1].materialIndex.has_value() &&
                        planWithMeta.groups[2].visible && planWithMeta.groups[2].hasSkin &&
                        planWithMeta.groups[2].selectedSkinIndex == 0u &&
                        planWithMeta.groups[2].resolvedStxBasename == "bark01.stx",
                    "resolveVegetationModelSkins with ssmMeta");

        const auto planNoMeta = pp::resolveVegetationModelSkins(model, nullptr);
        pp::require(planNoMeta.anchorGroupIndex == std::optional<std::size_t>{1u} &&
                        planNoMeta.groupVisible == std::vector<bool>{true, false, true} &&
                        planNoMeta.groupSkinIndex == std::vector<std::size_t>{0u, 0u, 0u} &&
                        pp::buildVegetationGroupVisibilityMask(model, &meta) ==
                            std::vector<bool>{true, false, true} &&
                        pp::buildVegetationGroupVisibilityMask(model, nullptr) ==
                            std::vector<bool>{true, false, true},
                    "resolveVegetationModelSkins without ssmMeta and visibility mask helper");

        // Mismatched metadata counts throw.
        pp::VegetationSsmMetadata badGroupMeta = meta;
        badGroupMeta.groups.pop_back();
        expectThrowsRuntime([&]() { (void)pp::resolveVegetationModelSkins(model, &badGroupMeta); },
                            "resolveVegetationModelSkins rejects group count mismatch");

        pp::VegetationSsmMetadata badMatMeta = meta;
        badMatMeta.materials.pop_back();
        expectThrowsRuntime([&]() { (void)pp::resolveVegetationModelSkins(model, &badMatMeta); },
                            "resolveVegetationModelSkins rejects material count mismatch");
    }

    // Negative / malformed SSMO rejections in inspectVegetationSsmModel.
    {
        auto bad = spec;
        bad.tris[0].idx[0] = 99u;
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(buildSyntheticSsm(bad)); },
                            "inspectVegetationSsmModel rejects OOB tri vertex");
    }
    {
        auto bad = spec;
        bad.tris[0].group = 9u;
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(buildSyntheticSsm(bad)); },
                            "inspectVegetationSsmModel rejects OOB tri group");
    }
    {
        auto bad = spec;
        bad.tris[0].uvBits[0] = 0x7FC00001u;
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(buildSyntheticSsm(bad)); },
                            "inspectVegetationSsmModel rejects NaN UV");
    }
    {
        auto bad = spec;
        bad.vertexBits[0][1] = 0x7F800000u;
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(buildSyntheticSsm(bad)); },
                            "inspectVegetationSsmModel rejects +Inf vertex");
    }
    {
        auto bad = spec;
        bad.clips[0].frames[0] = 5u;
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(buildSyntheticSsm(bad)); },
                            "inspectVegetationSsmModel rejects OOB clip frame");
    }
    {
        auto bad = spec;
        bad.clips[0].durationBits[0] = 0x7FC00001u;
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(buildSyntheticSsm(bad)); },
                            "inspectVegetationSsmModel rejects NaN clip duration");
    }
    {
        auto bad = spec;
        bad.groups[0].skins[0].first = 99u;
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(buildSyntheticSsm(bad)); },
                            "inspectVegetationSsmModel rejects OOB skin material");
    }
    {
        auto bad = spec;
        bad.materials[0].second = std::string("a\0b.stx", 7u);
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(buildSyntheticSsm(bad)); },
                            "inspectVegetationSsmModel rejects NUL in material name");
    }
    {
        auto bad = spec;
        bad.groups[0].name = std::string("g\0n", 3u);
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(buildSyntheticSsm(bad)); },
                            "inspectVegetationSsmModel rejects NUL in group name");
    }
    {
        auto bad = spec;
        bad.groups[0].skins[0].second = std::string("s\0n", 3u);
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(buildSyntheticSsm(bad)); },
                            "inspectVegetationSsmModel rejects NUL in skin name");
    }
    {
        auto trailing = ssmBytes;
        trailing.push_back(0);
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(trailing); },
                            "inspectVegetationSsmModel rejects trailing byte");
    }
    {
        std::vector<char> trunc(ssmBytes.begin(), ssmBytes.end() - 1);
        expectThrowsRuntime([&]() { (void)pp::inspectVegetationSsmModel(trunc); },
                            "inspectVegetationSsmModel rejects truncation");
    }
}

// ---------------------------------------------------------------------------
// 6. Synthetic Tests: resolveZoneVegetationPopulation & extractZonePlacements
// ---------------------------------------------------------------------------

void testSyntheticVegetationPopulation() {
    const auto p10 = encodeSection10Payload({});
    const std::vector<std::string> table0{"SeasonalModels-seaweed01--24-0"};
    const std::vector<std::string> table1{
        "models\\trees\\Models\\conifer.SSM",
        "models\\trees\\Models\\coral_fan.SSM",
        "models\\trees\\Models\\no_meta.SSM",
    };

    auto makeDef = [](std::uint16_t req, std::uint32_t seed, std::uint16_t prim, std::uint16_t fb, float z) {
        SyntheticVegDefSpec d{};
        d.requests = req;
        d.seed = seed;
        d.minScaleByte = {128u, 128u, 128u, 128u, 128u};
        d.maxScaleByte = {128u, 128u, 128u, 128u, 128u};
        d.primaryChoice = {prim, prim, prim, prim, prim};
        d.fallbackChoice = {fb, fb, fb, fb, fb};
        d.points = {{2.f, z}, {10.f, z}};
        return d;
    };

    const std::vector<SyntheticVegDefSpec> defs{
        makeDef(8u, 101u, 1u, 1u, 4.f),  // 8 conifer (3D, counters 0..7)
        makeDef(4u, 202u, 2u, 0u, 8.f),  // 4 coral_fan (3D -> billboard 0 fallback, counters 8..11)
        makeDef(4u, 303u, 0u, 0u, 12.f), // 4 seaweed01 (direct billboard, counters 0..3)
        makeDef(2u, 404u, 3u, 3u, 14.f), // 2 no_meta (3D without metadata, counters 12..13)
    };
    const std::vector<SyntheticSurfaceLayer> layers{
        {0x07u, 20.f}, // terrain
        {0x43u, 30.f}, // water above terrain
    };
    const auto zoneBytes = buildSyntheticZone(2u, 2u, 16.f,
                                              static_cast<std::uint32_t>(p10.size()), p10,
                                              table0, table1, defs, layers);
    pp::Reader zoneReader(zoneBytes);
    const pp::ZoneMap map(zoneReader);

    // Build synthetic ssmMetadataByLowerBasename.
    pp::VegetationSsmMetadata coniferMeta{};
    coniferMeta.anchorGroupIndex = 1u;
    coniferMeta.anchorMaxTriangleEdge = 2.0f;
    coniferMeta.clipToWater = false;
    coniferMeta.hasExplicitClipToWaterTag = true;
    coniferMeta.doShadows = true;
    coniferMeta.groupVisible = {true, false, true};
    coniferMeta.groupSkinIndex = {0u, 0u, 0u};

    pp::VegetationSsmMetadata coralMeta{};
    coralMeta.anchorGroupIndex = 1u;
    coralMeta.anchorMaxTriangleEdge = 1.25f;
    coralMeta.clipToWater = true;
    coralMeta.doShadows = false;
    coralMeta.groupVisible = {true, false};
    coralMeta.groupSkinIndex = {0u, 0u};

    std::unordered_map<std::string, pp::VegetationSsmMetadata> metaMap{
        {"conifer.ssm", coniferMeta},
        {"coral_fan.ssm", coralMeta},
    };

    SyntheticCatalogBuilder cb;
    cb.begin(1u);
    (void)cb.emitKind24("SeasonalModels", "seaweed01", "models\\trees\\sprites",
                        {"models\\trees\\sprites\\seaweed01.stx"});
    const pp::Catalog cat = cb.finish();

    const float expectedNormScale = static_cast<float>(128.0 / 255.0);

    // 1. Default population with metadata + custom surface query via queryZoneTerrainAndWaterSurfaces.
    {
        pp::VegetationPopulationOptions opts{};
        opts.scatter.useSsmBasenameAsModel = true;
        opts.ssmMetadataByLowerBasename = &metaMap;
        opts.catalog = &cat;
        opts.scatter.customHeightQuery = [&](float x, float z, bool clipToWater) -> std::optional<float> {
            const auto q = pp::queryZoneTerrainAndWaterSurfaces(map, x, z, 1000.0);
            if (clipToWater && (q.matchedMask & 0x2u) != 0u) {
                return static_cast<float>(q.heights[1]);
            }
            if ((q.matchedMask & 0x1u) != 0u) {
                return static_cast<float>(q.heights[0]);
            }
            return std::nullopt;
        };

        const auto pop = pp::resolveZoneVegetationPopulation(map, zoneReader, opts);
        const auto popBytes = pp::resolveZoneVegetationPopulation(map, zoneBytes, opts);
        pp::require(pop.totalRequests == 18u && pop.totalAccepted2D == 18u &&
                        pop.skippedOutOfBounds == 0u && pop.skippedDirectBillboards == 4u &&
                        pop.skippedByDensity == 0u && pop.lodFallbackCount == 0u &&
                        pop.emittedObjects == 14u && pop.emittedBillboards == 0u &&
                        pop.instances.size() == 14u && popBytes.instances.size() == 14u &&
                        pop.instancesWithModelMetadata == 12u &&
                        pop.instancesWithNormalAnchor == 12u &&
                        pop.resolvedYCount == 14u && pop.unresolvedYCount == 0u,
                    "synthetic population default accounting");

        // Conifer (0..7) inherits clipToWater=false -> Y=20.0; coral (8..11) & no_meta (12..13) clipToWater=true -> Y=30.0.
        for (std::size_t i = 0u; i < 8u; ++i) {
            const auto& r = pop.instances[i];
            pp::require(r.activeModelRef == "conifer.ssm" && r.placement.model == "conifer.ssm" &&
                            !r.source.clipToWater && r.hasModelMetadata && r.doShadows &&
                            r.groupVisible == std::vector<bool>{true, false, true} &&
                            r.transform.hasResolvedY && nearFloat(r.placement.y, 20.f) &&
                            !r.transform.renderDispatchVerified &&
                            floatBits(r.transform.effectiveScale) == floatBits(expectedNormScale),
                        "synthetic conifer metadata + clipToWater=false terrain height");
        }
        for (std::size_t i = 8u; i < 12u; ++i) {
            const auto& r = pop.instances[i];
            pp::require(r.activeModelRef == "coral_fan.ssm" && r.source.clipToWater &&
                            r.hasModelMetadata && !r.doShadows &&
                            r.groupVisible == std::vector<bool>{true, false} &&
                            nearFloat(r.placement.y, 30.f),
                        "synthetic coral_fan metadata + clipToWater=true water height");
        }
        for (std::size_t i = 12u; i < 14u; ++i) {
            const auto& r = pop.instances[i];
            pp::require(r.activeModelRef == "no_meta.ssm" && r.source.clipToWater &&
                            !r.hasModelMetadata && r.groupVisible.empty() &&
                            nearFloat(r.placement.y, 30.f),
                        "synthetic no_meta default clipToWater=true");
        }

        // Explicit clipToWaterByLowerBasename overrides ssmMetadata.
        opts.scatter.clipToWaterByLowerBasename["conifer.ssm"] = true;
        const auto popOverride = pp::resolveZoneVegetationPopulation(map, zoneBytes, opts);
        pp::require(popOverride.instances[0].source.clipToWater &&
                        nearFloat(popOverride.instances[0].placement.y, 30.f),
                    "scatter.clipToWaterByLowerBasename overrides ssmMetadata");
    }

    // 2. All 4 VegetationScaleMode formulas + billboard scale invariance + no_meta divisor fallback.
    {
        pp::VegetationPopulationOptions opts{};
        opts.scatter.includeDirectBillboards = true;
        opts.scatter.modelUnitScale = 2.0f;
        opts.ssmMetadataByLowerBasename = &metaMap;
        opts.catalog = &cat;

        for (pp::VegetationScaleMode mode : {
                 pp::VegetationScaleMode::NormalizedRaw,
                 pp::VegetationScaleMode::DivideByAnchorMaxEdge,
                 pp::VegetationScaleMode::WorldToRawDiv16,
                 pp::VegetationScaleMode::DivideByAnchorMaxEdgeAnd16,
             }) {
            opts.scaleMode = mode;
            const auto pop = pp::resolveZoneVegetationPopulation(map, zoneBytes, opts);
            pp::require(pop.instances.size() == 18u && pop.emittedObjects == 14u &&
                            pop.emittedBillboards == 4u,
                        "scaleMode instance counts");

            // Check conifer (index 0, anchor=2.0), coral (index 8, anchor=1.25),
            // billboard (index 12, direct), no_meta (index 16, missing meta -> divisor=1.0).
            const auto& conifer = pop.instances[0];
            const auto& coral = pop.instances[8];
            const auto& bb = pop.instances[12];
            const auto& noMeta = pop.instances[16];

            const bool usesAnchor =
                (mode == pp::VegetationScaleMode::DivideByAnchorMaxEdge ||
                 mode == pp::VegetationScaleMode::DivideByAnchorMaxEdgeAnd16);
            const bool usesDiv16 =
                (mode == pp::VegetationScaleMode::WorldToRawDiv16 ||
                 mode == pp::VegetationScaleMode::DivideByAnchorMaxEdgeAnd16);

            const double div16 = usesDiv16 ? 16.0 : 1.0;
            const float expConifer = static_cast<float>(
                (static_cast<double>(expectedNormScale) / (div16 * (usesAnchor ? 2.0 : 1.0))) * 2.0);
            const float expCoral = static_cast<float>(
                (static_cast<double>(expectedNormScale) / (div16 * (usesAnchor ? 1.25 : 1.0))) * 2.0);
            const float expNoMeta = static_cast<float>(
                (static_cast<double>(expectedNormScale) / div16) * 2.0);
            const float expBb = static_cast<float>(static_cast<double>(expectedNormScale) * 2.0);

            pp::require(conifer.transform.scaleMode == mode &&
                            nearFloat(conifer.transform.anchorDivisor, usesAnchor ? 2.0f : 1.0f) &&
                            nearFloat(conifer.transform.effectiveScale, expConifer) &&
                            floatBits(conifer.placement.scale) == floatBits(conifer.transform.effectiveScale) &&
                            nearFloat(coral.transform.anchorDivisor, usesAnchor ? 1.25f : 1.0f) &&
                            nearFloat(coral.transform.effectiveScale, expCoral) &&
                            nearFloat(noMeta.transform.anchorDivisor, 1.0f) &&
                            nearFloat(noMeta.transform.effectiveScale, expNoMeta) &&
                            bb.activeIsDirectBillboard &&
                            bb.billboardStxBasename == std::optional<std::string>{"seaweed01.stx"} &&
                            nearFloat(bb.transform.anchorDivisor, 1.0f) &&
                            nearFloat(bb.transform.effectiveScale, expBb),
                        "VegetationScaleMode effectiveScale and billboard invariance");
        }
    }

    // 3. gfxTreeDensity filtering (-1..3).
    {
        pp::VegetationPopulationOptions opts{};
        opts.scatter.includeDirectBillboards = true;
        // 3D counters 0..13 -> mod4=[4,4,3,3]; BB counters 0..3 -> mod4=[1,1,1,1].
        const std::array<std::array<std::size_t, 3>, 5> expected{{
            {0u, 0u, 18u},  // density -1
            {4u, 1u, 13u},  // density 0
            {8u, 2u, 8u},   // density 1
            {11u, 3u, 4u},  // density 2
            {14u, 4u, 0u},  // density 3
        }};
        for (std::int32_t d = -1; d <= 3; ++d) {
            opts.gfxTreeDensity = d;
            const auto pop = pp::resolveZoneVegetationPopulation(map, zoneBytes, opts);
            const auto& exp = expected[static_cast<std::size_t>(d + 1)];
            pp::require(pop.emittedObjects == exp[0] &&
                            pop.emittedBillboards == exp[1] &&
                            pop.skippedByDensity == exp[2] &&
                            pop.instances.size() == exp[0] + exp[1],
                        "population gfxTreeDensity exact filtering");
        }
    }

    // 4. LOD fallback (near vs far, skipLodFallbackBillboards true vs false, extractZonePlacements).
    {
        pp::VegetationPopulationOptions opts{};
        opts.evaluateLodFallback = true;
        opts.ssmMetadataByLowerBasename = &metaMap;
        opts.catalog = &cat;

        // Near camera: dist < 56.25 -> 0 fallbacks.
        opts.cameraPosRaw = pp::Point{6.f, 0.f, 8.f};
        const auto nearPop = pp::resolveZoneVegetationPopulation(map, zoneBytes, opts);
        pp::require(nearPop.lodFallbackCount == 0u && nearPop.skippedLodFallbackBillboards == 0u &&
                        nearPop.emittedObjects == 14u && nearPop.emittedBillboards == 0u,
                    "LOD near camera emits 0 fallbacks");

        // Far camera + skipLodFallbackBillboards=true (default): 4 coral_fan switch to billboard 0 and are skipped.
        opts.cameraPosRaw = pp::Point{6.f, 0.f, 100.f};
        opts.skipLodFallbackBillboards = true;
        const auto farSkip = pp::resolveZoneVegetationPopulation(map, zoneBytes, opts);
        pp::require(farSkip.lodFallbackCount == 4u && farSkip.skippedLodFallbackBillboards == 4u &&
                        farSkip.emittedObjects == 10u && farSkip.emittedBillboards == 0u &&
                        pp::extractZonePlacements(farSkip, false).size() == 10u &&
                        pp::extractZonePlacements(farSkip, true).size() == 10u,
                    "LOD far camera skips billboard fallbacks when skipLodFallbackBillboards=true");

        // Far camera + skipLodFallbackBillboards=false: 4 coral_fan emitted as billboards with seaweed01.stx.
        opts.skipLodFallbackBillboards = false;
        const auto farKeep = pp::resolveZoneVegetationPopulation(map, zoneBytes, opts);
        pp::require(farKeep.lodFallbackCount == 4u && farKeep.skippedLodFallbackBillboards == 0u &&
                        farKeep.emittedObjects == 10u && farKeep.emittedBillboards == 4u &&
                        pp::extractZonePlacements(farKeep, false).size() == 10u &&
                        pp::extractZonePlacements(farKeep, true).size() == 14u,
                    "LOD far camera keeps billboard fallbacks and extractZonePlacements filters them");
        std::size_t fallbackChecked = 0u;
        for (const auto& inst : farKeep.instances) {
            if (inst.usesFallbackLod) {
                pp::require(inst.activeIsDirectBillboard &&
                                inst.activeSection12Id == 0u &&
                                inst.placement.kind == "billboard" &&
                                inst.billboardStxBasename == std::optional<std::string>{"seaweed01.stx"} &&
                                !inst.hasModelMetadata,
                            "LOD fallback billboard skin and metadata");
                ++fallbackChecked;
            }
        }
        pp::require(fallbackChecked == 4u, "LOD fallback billboard count");

        // Billboard resolution without catalog: allowSeasonalBillboardFallback true vs false.
        opts.catalog = nullptr;
        opts.allowSeasonalBillboardFallback = true;
        const auto noCatFb = pp::resolveZoneVegetationPopulation(map, zoneBytes, opts);
        pp::require(noCatFb.instances[8].usesFallbackLod &&
                        noCatFb.instances[8].billboardStxBasename == std::optional<std::string>{"seaweed01.stx"},
                    "billboard seasonal fallback without catalog");

        opts.allowSeasonalBillboardFallback = false;
        const auto noCatNoFb = pp::resolveZoneVegetationPopulation(map, zoneBytes, opts);
        pp::require(noCatNoFb.instances[8].usesFallbackLod &&
                        !noCatNoFb.instances[8].billboardStxBasename.has_value(),
                    "billboard without catalog and fallback disabled yields nullopt");
    }

    // 5. Rejections on invalid VegetationPopulationOptions.
    {
        pp::VegetationPopulationOptions badScale{};
        badScale.scaleMode = static_cast<pp::VegetationScaleMode>(99u);
        expectThrowsRuntime([&]() { (void)pp::resolveZoneVegetationPopulation(map, zoneBytes, badScale); },
                            "population rejects invalid VegetationScaleMode");

        pp::VegetationPopulationOptions badLod{};
        badLod.lodDistanceRaw = 0.f;
        expectThrowsRuntime([&]() { (void)pp::resolveZoneVegetationPopulation(map, zoneBytes, badLod); },
                            "population rejects non-positive lodDistanceRaw");

        pp::VegetationPopulationOptions nanLod{};
        nanLod.lodDistanceRaw = std::numeric_limits<float>::quiet_NaN();
        expectThrowsRuntime([&]() { (void)pp::resolveZoneVegetationPopulation(map, zoneBytes, nanLod); },
                            "population rejects NaN lodDistanceRaw");

        pp::VegetationPopulationOptions badCam{};
        badCam.cameraPosRaw = pp::Point{0.f, std::numeric_limits<float>::infinity(), 0.f};
        expectThrowsRuntime([&]() { (void)pp::resolveZoneVegetationPopulation(map, zoneBytes, badCam); },
                            "population rejects non-finite cameraPosRaw");
    }
}

void runSyntheticTests() {
    testSyntheticZoneRegionsPositive();
    testSyntheticZoneRegionsNegative();
    testSyntheticVegetationSurfaces();
    testSyntheticDensityAndTreeTags();
    testSyntheticBillboardSkins();
    testSyntheticSsmMetadataAndSkins();
    testSyntheticVegetationPopulation();
    std::cout << "population_synthetic ok\n";
}

// ---------------------------------------------------------------------------
// Corpus Helpers & Regression Tests
// ---------------------------------------------------------------------------

fs::path stripTrailingSeparators(fs::path p) {
    auto s = p.native();
    const auto slash = static_cast<fs::path::value_type>('/');
    const auto colon = static_cast<fs::path::value_type>(':');
    while (s.size() > 1u && (s.back() == fs::path::preferred_separator || s.back() == slash)) {
        if (s.size() == 3u && s[1] == colon) {
            break;
        }
        s.pop_back();
    }
    return fs::path(s);
}

std::vector<fs::path> enumerateFlatFiles(const fs::path& rawRoot, std::string_view expectedExtLower) {
    const fs::path root = stripTrailingSeparators(rawRoot);
    const auto rootStatus = fs::symlink_status(root);
    pp::require(!fs::is_symlink(rootStatus), "corpus root symlink rejected");
    pp::require(fs::is_directory(rootStatus), "corpus root is not a directory");

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto status = fs::symlink_status(entry.path());
        pp::require(!fs::is_symlink(status), "corpus symlink entry rejected");
        if (!fs::is_regular_file(status)) {
            continue;
        }
        if (toLowerAscii(entry.path().extension().string()) == expectedExtLower) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

bool sameRegionExact(const pp::ZoneMap::Region& a, const pp::ZoneMap::Region& b) noexcept {
    if (a.name != b.name || a.pairs != b.pairs || a.rawMeta != b.rawMeta ||
        a.polygon.size() != b.polygon.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < a.polygon.size(); ++i) {
        if (floatBits(a.polygon[i].x) != floatBits(b.polygon[i].x) ||
            floatBits(a.polygon[i].z) != floatBits(b.polygon[i].z)) {
            return false;
        }
    }
    return true;
}

std::pair<double, double> polygonVertexAverage(const std::vector<pp::ZoneMap::RegionPoint>& poly) {
    pp::require(!poly.empty(), "polygonVertexAverage requires non-empty polygon");
    double sx = 0.0;
    double sz = 0.0;
    for (const auto& pt : poly) {
        sx += static_cast<double>(pt.x);
        sz += static_cast<double>(pt.z);
    }
    const double invN = 1.0 / static_cast<double>(poly.size());
    return {sx * invN, sz * invN};
}

void checkHuntRegionsCorpus(const pp::ZoneMap& map) {
    verifySection10WalkAndParity(map);
    pp::require(map.regions.size() == 51u, "hunt zone section 10 region count");

    std::size_t totalVertices = 0u;
    std::map<std::string, std::size_t> schemaCounts;
    for (const auto& reg : map.regions) {
        totalVertices += reg.polygon.size();
        const std::string key = reg.pairs.empty() ? std::string("(empty)") : reg.pairs.front().first;
        ++schemaCounts[key];
    }
    pp::require(totalVertices == 1157u, "hunt zone section 10 total polygon vertices");

    const std::map<std::string, std::size_t> expectedSchema{
        {"(empty)", 1u},
        {"Bland", 6u},
        {"Fish", 10u},
        {"Food", 14u},
        {"Nest", 6u},
        {"Territory", 11u},
        {"visibility", 3u},
    };
    pp::require(schemaCounts == expectedSchema, "hunt zone section 10 schema counts");

    // Verify all 6 Nest regions (indices 16..21) and all 11 Territory regions (indices 28..38).
    const std::array<std::string_view, 6> expectedNests{
        "Styracosaurus", "Gastonia", "Lambeosaurus",
        "Styracosaurus", "Triceratops", "Iguanodon",
    };
    for (std::size_t i = 0u; i < expectedNests.size(); ++i) {
        const auto& reg = map.regions[16u + i];
        pp::require(reg.pairs.size() == 1u &&
                        reg.pairs[0].first == "Nest" &&
                        reg.pairs[0].second == expectedNests[i] &&
                        reg.rawMeta == std::array<std::uint32_t, 2>{1u, 0u} &&
                        reg.polygon.size() == 28u,
                    "hunt nest region lossless layout");
    }

    const std::array<std::pair<std::string_view, std::size_t>, 11> expectedTerritories{{
        {"Quetzalcoatlus", 12u},
        {"Gastonia", 65u},
        {"Iguanodon", 18u},
        {"Lambeosaurus", 28u},
        {"Styracosaurus", 15u},
        {"TRex", 9u},
        {"Triceratops", 10u},
        {"Troodon", 7u},
        {"Troodon", 46u},
        {"Utahraptor", 11u},
        {"Utahraptor", 19u},
    }};
    for (std::size_t i = 0u; i < expectedTerritories.size(); ++i) {
        const auto& reg = map.regions[28u + i];
        pp::require(reg.pairs.size() == 1u &&
                        reg.pairs[0].first == "Territory" &&
                        reg.pairs[0].second == expectedTerritories[i].first &&
                        reg.rawMeta == std::array<std::uint32_t, 2>{1u, 0u} &&
                        reg.polygon.size() == expectedTerritories[i].second,
                    "hunt territory region lossless layout");
    }

    // No invented spawns from Section 10 regions.
    pp::require(pp::zonePlacements(map).size() == 27u && pp::dinoPlacements(map).empty(),
                "hunt zone placement/dino no-invention invariant");
}

void checkHuntSurfacesCorpus(const pp::ZoneMap& map) {
    // 1. PlayerStart: single terrain face (code 0x07), no water.
    const auto spawn = map.header.terrainStart();
    const auto spawnQ = pp::queryZoneTerrainAndWaterSurfaces(map, spawn.x, spawn.z, 1000.0);
    const auto spawnCross = map.surfaces(spawn.x, spawn.z);
    pp::require(spawnCross.size() == 1u && spawnQ.matchedMask == 0x1u &&
                    nearDouble(spawnQ.heights[0], spawnCross[0].y, 1e-9) &&
                    spawnQ.heights[1] == 0.0 &&
                    spawnQ.highestAny.has_value() &&
                    nearDouble(*spawnQ.highestAny, spawnCross[0].y, 1e-9),
                "hunt PlayerStart surface query");

    // 2. S10[17] Gastonia Nest centroid: dry land above water (0x07 ~87.35, 0x43 ~85.36, 0x26 ~83.70).
    {
        const auto [cx, cz] = polygonVertexAverage(map.regions[17].polygon);
        const auto qHigh = pp::queryZoneTerrainAndWaterSurfaces(map, cx, cz, 1000.0);
        pp::require(qHigh.matchedMask == 0x3u &&
                        qHigh.heights[0] > 87.0 && qHigh.heights[0] < 88.0 &&
                        qHigh.heights[1] > 85.0 && qHigh.heights[1] < 86.0 &&
                        qHigh.heights[0] > qHigh.heights[1] &&
                        qHigh.highestAny.has_value() &&
                        nearDouble(*qHigh.highestAny, qHigh.heights[0], 1e-9),
                    "hunt S10[17] stacked terrain-over-water query");

        const auto qMid = pp::queryZoneTerrainAndWaterSurfaces(map, cx, cz, 86.0);
        pp::require(qMid.matchedMask == 0x3u &&
                        qMid.heights[0] > 83.0 && qMid.heights[0] < 84.5 &&
                        nearDouble(qMid.heights[1], qHigh.heights[1], 1e-9) &&
                        qMid.highestAny.has_value() &&
                        nearDouble(*qMid.highestAny, *qHigh.highestAny, 1e-9),
                    "hunt S10[17] maxY=86 drops terrain slot to lower 0x26 layer");

        const auto qLow = pp::queryZoneTerrainAndWaterSurfaces(map, cx, cz, 50.0);
        pp::require(qLow.matchedMask == 0u &&
                        nearDouble(qLow.heights[0], *qHigh.highestAny, 1e-9) &&
                        nearDouble(qLow.heights[1], *qHigh.highestAny, 1e-9),
                    "hunt S10[17] maxY=50 triggers highestAny fallback");
    }

    // 3. S10[31] Lambeosaurus Territory centroid: submerged terrain (water 85.36 > terrain 84.37).
    {
        const auto [cx, cz] = polygonVertexAverage(map.regions[31].polygon);
        const auto q = pp::queryZoneTerrainAndWaterSurfaces(map, cx, cz, 1000.0);
        pp::require(q.matchedMask == 0x3u &&
                        q.heights[1] > q.heights[0] &&
                        q.highestAny.has_value() &&
                        nearDouble(*q.highestAny, q.heights[1], 1e-9),
                    "hunt S10[31] submerged water-over-terrain query");
    }

    // 4. S10[33] TRex Territory centroid: dry land only (code 0x07 ~106.51, no water).
    {
        const auto [cx, cz] = polygonVertexAverage(map.regions[33].polygon);
        const auto q = pp::queryZoneTerrainAndWaterSurfaces(map, cx, cz, 1000.0);
        pp::require(q.matchedMask == 0x1u &&
                        q.heights[0] > 106.0 && q.heights[0] < 107.0 &&
                        q.heights[1] == 0.0,
                    "hunt S10[33] dry-land terrain-only query");
    }
}

struct ExpectedZoneScatter {
    std::size_t defs = 0u;
    std::size_t requests = 0u;
    std::size_t accepted2D = 0u;
    std::size_t oob = 0u;
    std::size_t billboards = 0u;
    std::size_t objects = 0u;
    std::array<std::size_t, 4> objMod4{};
    std::array<std::size_t, 4> bbMod4{};
    std::size_t coralFallbackCount = 0u;
};

void checkZonePopulationBasicCorpus(const pp::ZoneMap& map,
                                    const pp::Reader& reader,
                                    const ExpectedZoneScatter& exp) {
    pp::VegetationPopulationOptions allOpts{};
    allOpts.scatter.includeDirectBillboards = true;
    const auto allPop = pp::resolveZoneVegetationPopulation(map, reader, allOpts);
    pp::require(allPop.defs.size() == exp.defs &&
                    allPop.totalRequests == exp.requests &&
                    allPop.totalAccepted2D == exp.accepted2D &&
                    allPop.skippedOutOfBounds == exp.oob &&
                    allPop.emittedBillboards == exp.billboards &&
                    allPop.emittedObjects == exp.objects &&
                    allPop.instances.size() == exp.billboards + exp.objects,
                "corpus population scatter totals");

    // Verify exact gfx_treedensity filtering for -1..3 against verified mod-4 partitions.
    std::size_t cumObj = 0u;
    std::size_t cumBb = 0u;
    {
        pp::VegetationPopulationOptions dOpts = allOpts;
        dOpts.gfxTreeDensity = -1;
        const auto zeroPop = pp::resolveZoneVegetationPopulation(map, reader, dOpts);
        pp::require(zeroPop.instances.empty() &&
                        zeroPop.skippedByDensity == exp.objects + exp.billboards,
                    "corpus gfx_treedensity=-1 yields 0 instances");
    }
    for (std::size_t k = 0u; k < 4u; ++k) {
        cumObj += exp.objMod4[k];
        cumBb += exp.bbMod4[k];
        pp::VegetationPopulationOptions dOpts = allOpts;
        dOpts.gfxTreeDensity = static_cast<std::int32_t>(k);
        const auto dPop = pp::resolveZoneVegetationPopulation(map, reader, dOpts);
        pp::require(dPop.emittedObjects == cumObj &&
                        dPop.emittedBillboards == cumBb &&
                        dPop.skippedByDensity == (exp.objects - cumObj) + (exp.billboards - cumBb),
                    "corpus gfx_treedensity cumulative mod-4 count");
    }

    // Verify LOD fallback (D02 coral_fan.ssm -> Table-0 seaweed02 on hunts; 0 on gallery).
    pp::VegetationPopulationOptions lodOpts{};
    lodOpts.scatter.includeDirectBillboards = false;
    lodOpts.evaluateLodFallback = true;
    lodOpts.cameraPosRaw = pp::Point{-10000.f, 0.f, -10000.f};
    lodOpts.skipLodFallbackBillboards = true;
    const auto lodSkip = pp::resolveZoneVegetationPopulation(map, reader, lodOpts);
    pp::require(lodSkip.lodFallbackCount == exp.coralFallbackCount &&
                    lodSkip.skippedLodFallbackBillboards == exp.coralFallbackCount &&
                    lodSkip.emittedObjects == exp.objects - exp.coralFallbackCount &&
                    lodSkip.emittedBillboards == 0u,
                "corpus LOD fallback skip accounting");

    lodOpts.skipLodFallbackBillboards = false;
    const auto lodKeep = pp::resolveZoneVegetationPopulation(map, reader, lodOpts);
    pp::require(lodKeep.lodFallbackCount == exp.coralFallbackCount &&
                    lodKeep.skippedLodFallbackBillboards == 0u &&
                    lodKeep.emittedObjects == exp.objects - exp.coralFallbackCount &&
                    lodKeep.emittedBillboards == exp.coralFallbackCount &&
                    pp::extractZonePlacements(lodKeep, false).size() == exp.objects - exp.coralFallbackCount &&
                    pp::extractZonePlacements(lodKeep, true).size() == exp.objects,
                "corpus LOD fallback keep and extractZonePlacements accounting");
    for (const auto& inst : lodKeep.instances) {
        if (inst.usesFallbackLod) {
            pp::require(inst.activeIsDirectBillboard &&
                            inst.activeSection12Id == 1u &&
                            inst.billboardStxBasename == std::optional<std::string>{"seaweed02.stx"},
                        "corpus coral_fan LOD fallback resolves to seaweed02.stx");
        }
    }
}

void runZoneCorpus(const fs::path& zoneRoot) {
    pp::Reader r13(zoneRoot / "cretaceous13.zon");
    const pp::ZoneMap map13(r13);
    pp::Reader r24(zoneRoot / "cretaceous24.zon");
    const pp::ZoneMap map24(r24);
    pp::Reader rGal(zoneRoot / "trophy_gallery.ZON");
    const pp::ZoneMap mapGal(rGal);

    // 1. Section 10 lossless regions + c13/c24 parity + gallery empty.
    checkHuntRegionsCorpus(map13);
    checkHuntRegionsCorpus(map24);
    for (std::size_t i = 0u; i < map13.regions.size(); ++i) {
        pp::require(sameRegionExact(map13.regions[i], map24.regions[i]),
                    "cretaceous13 and cretaceous24 section 10 regions must match bit-for-bit");
    }
    verifySection10WalkAndParity(mapGal);
    pp::require(mapGal.regions.empty() && mapGal.areas.empty() &&
                    pp::dinoPlacements(mapGal).size() == 18u,
                "trophy_gallery section 10 empty and 18 mounted dinosaur trophies preserved");

    // 2. Surface queries on real hunt stacked terrain/water crossings.
    checkHuntSurfacesCorpus(map13);
    checkHuntSurfacesCorpus(map24);

    // 3. Verified scatter, gfx_treedensity, and LOD fallback totals on all 3 zones.
    const ExpectedZoneScatter exp13{41u, 3795u, 2831u, 20u, 297u, 2514u,
                                    {629u, 629u, 628u, 628u}, {75u, 74u, 74u, 74u}, 21u};
    const ExpectedZoneScatter exp24{41u, 3795u, 2891u, 20u, 297u, 2574u,
                                    {644u, 644u, 643u, 643u}, {75u, 74u, 74u, 74u}, 21u};
    const ExpectedZoneScatter expGal{18u, 377u, 231u, 0u, 0u, 231u,
                                     {58u, 58u, 58u, 57u}, {0u, 0u, 0u, 0u}, 0u};
    checkZonePopulationBasicCorpus(map13, r13, exp13);
    checkZonePopulationBasicCorpus(map24, r24, exp24);
    checkZonePopulationBasicCorpus(mapGal, rGal, expGal);

    std::cout << "population_zone_corpus regions=" << map13.regions.size()
              << " c13_obj=" << exp13.objects
              << " c24_obj=" << exp24.objects
              << " gal_obj=" << expGal.objects << '\n';
}

void runFullCorpus(const fs::path& zoneRoot,
                   const fs::path& modelRoot,
                   const fs::path& catalogPath,
                   const std::optional<fs::path>& textureRoot) {
    pp::Reader r13(zoneRoot / "cretaceous13.zon");
    const pp::ZoneMap map13(r13);
    pp::Reader rGal(zoneRoot / "trophy_gallery.ZON");
    const pp::ZoneMap mapGal(rGal);

    pp::Reader catReader(catalogPath);
    const pp::Catalog catalog(catReader);

    // Optional 307-STX texture corpus indexing & TREE-* tag verification.
    std::set<std::string> stxBasenamesLower;
    std::size_t stxFilesParsed = 0u;
    std::size_t stxWithTreeScaleTags = 0u;
    if (textureRoot.has_value()) {
        const auto stxFiles = enumerateFlatFiles(*textureRoot, ".stx");
        pp::require(stxFiles.size() == 307u, "expected 307 STX files in PREY_TEXTURE_ROOT");
        for (const auto& file : stxFiles) {
            const std::string lowerBase = stripOptionalFourDigitPrefixLower(file.filename().string());
            stxBasenamesLower.insert(lowerBase);

            pp::Reader stxReader(file);
            const pp::StexTexture stex(stxReader);
            const auto treeTags = pp::parseTreeTextureTags(stex.headerTags, stex.descriptorTags);
            ++stxFilesParsed;
            pp::require(!treeTags.hasOscillator1 && !treeTags.hasOscillator2 && !treeTags.hasShadeLevel &&
                            treeTags.oscillator1 == 0u && treeTags.oscillator2 == 0u &&
                            treeTags.shadeLevel == 0u,
                        "corpus STX TREE oscillator/shade defaults");
            if (treeTags.hasYoungScale || treeTags.hasOldScale) {
                pp::require(treeTags.hasYoungScale && treeTags.hasOldScale &&
                                treeTags.youngScale == 12.f && treeTags.oldScale == 24.f,
                            "corpus STX particle TREE-*Scale values");
                ++stxWithTreeScaleTags;
            } else {
                pp::require(treeTags.youngScale == 2.f && treeTags.oldScale == 2.f,
                            "corpus STX default TREE-*Scale=2.0");
            }
        }
        pp::require(stxBasenamesLower.size() == 303u && stxWithTreeScaleTags == 4u,
                    "corpus STX distinct basename count and 4 TREE-*Scale files");
    }

    // 1. Index 113 SSM files and inspect all 14 Section 12 Table-1 tree/foliage models.
    const auto ssmFiles = enumerateFlatFiles(modelRoot, ".ssm");
    pp::require(ssmFiles.size() == 113u, "expected 113 SSM files in PREY_MODEL_ROOT");
    std::map<std::string, std::vector<fs::path>> ssmByLowerBase;
    for (const auto& file : ssmFiles) {
        ssmByLowerBase[stripOptionalFourDigitPrefixLower(file.filename().string())].push_back(file);
    }

    const auto links13 = pp::decodeZoneVegetationLinks(map13);
    std::set<std::string> treeBasenames;
    for (const auto& link : links13) {
        if (!link.isDirectBillboard) {
            pp::require(!link.ssmBasename.empty(), "hunt section 12 table-1 entry must have ssmBasename");
            treeBasenames.insert(link.ssmBasename);
        }
    }
    pp::require(treeBasenames.size() == 14u, "expected 14 unique Section 12 Table-1 tree SSM models");

    std::unordered_map<std::string, pp::VegetationSsmMetadata> ssmMetaMap;
    std::size_t anchorEdge10000 = 0u;
    std::size_t anchorEdge10084 = 0u;
    std::size_t explicitClipTrue = 0u;
    std::size_t totalVisibleGroups = 0u;

    for (const std::string& lowerBase : treeBasenames) {
        const auto it = ssmByLowerBase.find(lowerBase);
        pp::require(it != ssmByLowerBase.end() && it->second.size() == 1u,
                    "unique corpus SSM file missing for Section 12 tree model");
        pp::Reader ssmReader(it->second.front());
        const pp::Model model(ssmReader);
        const auto meta = pp::inspectVegetationSsmModel(ssmReader);
        const auto plan = pp::resolveVegetationModelSkins(model, &meta);
        const auto visNoMeta = pp::buildVegetationGroupVisibilityMask(model, nullptr);

        pp::require(meta.anchorGroupIndex.has_value() &&
                        meta.groups[*meta.anchorGroupIndex].name == "Normal" &&
                        meta.groups[*meta.anchorGroupIndex].flags0 == pp::kVegetationSsmGroupFlagAnchor &&
                        meta.groups[*meta.anchorGroupIndex].skins.empty() &&
                        meta.anchorTriangleCount == 2u &&
                        !meta.groupVisible[*meta.anchorGroupIndex] &&
                        meta.clipToWater &&
                        meta.hasVisibleBounds &&
                        plan.groupVisible == meta.groupVisible &&
                        plan.groupSkinIndex == meta.groupSkinIndex &&
                        visNoMeta == meta.groupVisible,
                    "corpus tree SSM Normal anchor, visibility, and ClipToWater invariants");

        if (nearFloat(meta.anchorMaxTriangleEdge, 1.0000f, 1e-3f)) {
            ++anchorEdge10000;
        } else if (nearFloat(meta.anchorMaxTriangleEdge, 1.0084f, 1e-3f)) {
            ++anchorEdge10084;
        } else {
            pp::require(false, "unexpected corpus tree SSM Normal anchor maxEdge");
        }

        if (meta.hasExplicitClipToWaterTag) {
            pp::require(lowerBase == "lilly_pad.ssm" || lowerBase == "lilly_blossom.ssm",
                        "unexpected explicit ClipToWater model");
            ++explicitClipTrue;
        }

        for (const auto& gp : plan.groups) {
            if (gp.visible) {
                ++totalVisibleGroups;
                pp::require(gp.hasSkin && gp.selectedSkinIndex == 0u &&
                                gp.selectedSkinName == "NewSkin" &&
                                model.groupskins[gp.groupIndex].size() == 1u &&
                                !gp.resolvedStxBasename.empty(),
                            "corpus tree visible group single NewSkin invariant");
                if (textureRoot.has_value()) {
                    pp::require(stxBasenamesLower.count(gp.resolvedStxBasename) == 1u,
                                "corpus tree SSM material STX missing from 307-STX corpus");
                }
            } else {
                pp::require(gp.isAnchorGroup && !gp.hasSkin,
                            "corpus tree hidden group must be unbound Normal anchor");
            }
        }
        ssmMetaMap.emplace(lowerBase, meta);
    }
    pp::require(anchorEdge10000 == 7u && anchorEdge10084 == 7u &&
                    explicitClipTrue == 2u && totalVisibleGroups >= 14u,
                "corpus 14-model Normal anchor edge split and explicit ClipToWater count");

    // 2. Table-0 direct billboards in Dino.cat (seaweed01 -> id=468, seaweed02 -> id=466).
    {
        const auto s1 = pp::resolveCatalogKind24BillboardSkin(
            catalog, "SeasonalModels-seaweed01--24-0", false);
        const auto s2 = pp::resolveCatalogKind24BillboardSkin(
            catalog, "SeasonalModels-seaweed02--24-0", false);
        const auto s1Full = pp::resolveCatalogKind24BillboardSkin(
            catalog, "SeasonalModels-seaweed01-models\\trees\\sprites-24-0", false);
        const auto s2Full = pp::resolveCatalogKind24BillboardSkin(
            catalog, "SeasonalModels-seaweed02-models\\trees\\sprites-24-0", false);
        pp::require(s1.has_value() && s1->itemId == 468u && s1->stxBasename == "seaweed01.stx" &&
                        s1->resolvedViaCatalog && !s1->resolvedViaSeasonalFallback &&
                        s2.has_value() && s2->itemId == 466u && s2->stxBasename == "seaweed02.stx" &&
                        s2->resolvedViaCatalog && !s2->resolvedViaSeasonalFallback &&
                        s1Full.has_value() && s1Full->itemId == 468u &&
                        s2Full.has_value() && s2Full->itemId == 466u,
                    "corpus Dino.cat kind-24 seaweed01/02 billboard resolution");
        if (textureRoot.has_value()) {
            pp::require(stxBasenamesLower.count("seaweed01.stx") == 1u &&
                            stxBasenamesLower.count("seaweed02.stx") == 1u,
                        "corpus seaweed01/02 STX files present");
        }
    }

    // 3. Full resolveZoneVegetationPopulation with metadata + catalog on hunt & gallery.
    {
        pp::VegetationPopulationOptions popOpts{};
        popOpts.scatter.includeDirectBillboards = true;
        popOpts.scatter.useSsmBasenameAsModel = true;
        popOpts.gfxTreeDensity = pp::kVegetationUiHighTreeDensity;
        popOpts.scaleMode = pp::VegetationScaleMode::DivideByAnchorMaxEdgeAnd16;
        popOpts.ssmMetadataByLowerBasename = &ssmMetaMap;
        popOpts.catalog = &catalog;

        const auto pop13 = pp::resolveZoneVegetationPopulation(map13, r13, popOpts);
        pp::require(pop13.emittedObjects == 2514u && pop13.emittedBillboards == 297u &&
                        pop13.instancesWithModelMetadata == 2514u &&
                        pop13.instancesWithNormalAnchor == 2514u &&
                        pp::extractZonePlacements(pop13, false).size() == 2514u &&
                        pp::extractZonePlacements(pop13, true).size() == 2811u,
                    "corpus cretaceous13 full population metadata + billboard binding");

        std::size_t sea1Count = 0u;
        std::size_t sea2Count = 0u;
        for (const auto& inst : pop13.instances) {
            pp::require(!inst.transform.renderDispatchVerified &&
                            std::isfinite(inst.transform.effectiveScale) &&
                            inst.transform.effectiveScale > 0.f,
                        "corpus population transform invariants");
            if (inst.activeIsDirectBillboard) {
                pp::require(inst.billboardStxBasename.has_value() &&
                                inst.transform.anchorDivisor == 1.f,
                            "corpus billboard instance skin");
                if (*inst.billboardStxBasename == "seaweed01.stx") ++sea1Count;
                else if (*inst.billboardStxBasename == "seaweed02.stx") ++sea2Count;
            } else {
                pp::require(inst.hasModelMetadata &&
                                inst.transform.anchorDivisor >= 0.999f &&
                                inst.transform.anchorDivisor <= 1.010f &&
                                std::find(inst.groupVisible.begin(), inst.groupVisible.end(), false) !=
                                    inst.groupVisible.end() &&
                                std::find(inst.groupVisible.begin(), inst.groupVisible.end(), true) !=
                                    inst.groupVisible.end(),
                            "corpus 3D tree instance metadata and hidden Normal anchor");
            }
        }
        pp::require(sea1Count == 164u && sea2Count == 133u,
                    "corpus cretaceous13 seaweed01/02 instance split");

        const auto popGal = pp::resolveZoneVegetationPopulation(mapGal, rGal, popOpts);
        pp::require(popGal.emittedObjects == 231u && popGal.emittedBillboards == 0u &&
                        popGal.instancesWithModelMetadata == 231u &&
                        popGal.instancesWithNormalAnchor == 231u,
                    "corpus trophy_gallery full population metadata binding");
    }

    std::cout << "population_corpus tree_models=" << ssmMetaMap.size()
              << " visible_groups=" << totalVisibleGroups
              << " stx_parsed=" << stxFilesParsed
              << " stx_tree_scale=" << stxWithTreeScaleTags << '\n';
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            runSyntheticTests();
            return 0;
        }

        std::optional<fs::path> zoneRoot;
        std::optional<fs::path> modelRoot;
        std::optional<fs::path> catalogPath;
        std::optional<fs::path> textureRoot;

        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            auto needValue = [&](const char* flag) -> fs::path {
                pp::require(i + 1 < argc, flag);
                return fs::path(argv[++i]);
            };
            if (arg == "--zones") {
                zoneRoot = needValue("missing value after --zones");
            } else if (arg == "--models") {
                modelRoot = needValue("missing value after --models");
            } else if (arg == "--catalog") {
                catalogPath = needValue("missing value after --catalog");
            } else if (arg == "--textures") {
                textureRoot = needValue("missing value after --textures");
            } else {
                throw std::runtime_error(
                    "usage: PreyPopulationTests [--zones <dir>] [--models <dir> --catalog <file> [--textures <dir>]]");
            }
        }

        pp::require(zoneRoot.has_value(), "corpus mode requires --zones <dir>");
        if (!modelRoot.has_value() && !catalogPath.has_value() && !textureRoot.has_value()) {
            runZoneCorpus(*zoneRoot);
            return 0;
        }
        pp::require(modelRoot.has_value() && catalogPath.has_value(),
                    "cross-asset corpus mode requires both --models and --catalog");
        runFullCorpus(*zoneRoot, *modelRoot, *catalogPath, textureRoot);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
