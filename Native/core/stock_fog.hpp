#pragma once

#include "core/scene.hpp"
#include "core/stex.hpp"
#include "core/zone.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp {

// Evidence-backed Primal Prey 1.0.0.1 stock fog and far-clip helpers.
//
// Verified binary constants and defaults (image base 0x00400000):
//   - 0x005C2A18: f32 16.0f (0x41800000) world scale (1 raw map unit = 16 scaled view-Z units)
//   - 0x005C18F0: f64 0.5   (0x3FE0000000000000) Hunt/SHOT far-clip half-span factor
//   - 0x005C5158: f32 0.8999999761581421f (0x3F666666) Hunt/SHOT far-clip scale before _ftol
//   - 0x005C50A0: f64 1/255 (0x3F70101010101010) Cluster 5 TOD blend weight scale
//   - 0x004803A9: HuntSetup ctor [this+0x04] = 25 (0x19) default gfx_landpop (-> parser +0x4218)
//   - 0x004803DB: HuntSetup ctor [this+0x18] = 2  default TOD fog/sky gate (-> parser +0x422C)
//   - 0x00480453: HuntSetup ctor [this+0x48] = 1  default fog gate (-> parser +0x425C)
//   - 0x004F587C..0x004F58B9 (Hunt_Init) / 0x0050D3F2..0x0050D409 (SSMV_Init):
//                 [parser +0x268/+0x26C/+0x270] = 1.0f (0x3F800000) Cluster 5 FOGCOLOR RGB scale
//   - 0x004DBC7F: SD3D6Parser ctor [esi+0x50] = 3000.0f (0x453B8000) initial far clip before InitSession
//   - 0x0052731D: SParser ctor [ebp+0x4C] = 1.0f (0x3F800000); SSMV pushes near = 1.0f at 0x004DC7B7
//   - 0x004F98C3: 0x006497DA fallback clear/background RGB (100, 151, 218)
//   - 0x005FEC8C..0x005FECB3: 5 skybox face suffixes (_front, _left, _back, _right, _top)
//   - 0x0044759D(1) (0x004475F0): UI 0x942 View Distance HIGH (and Quick-Detail High 0x8FE /
//                 post-LoadConfig level 3 0x0044748E) sets [SGraphicsData+0x2C] gfx_landpop = 18
//                 (0x12 -> span=22, far=1267 scaled / 79.1875 raw) and [+0x28] = 46 (0x2E)
//   - 0x0044759D(0) (0x004475D0): UI 0x943 View Distance LOW (and Quick-Detail Low/Med 0x8FC/0x8FD /
//                 post-LoadConfig levels 1-2 0x0044743A/0x00447464) sets [SGraphicsData+0x2C]
//                 gfx_landpop = 8 (-> span=20, far=1151 scaled / 71.9375 raw) and [+0x28] = 20 (0x14)
//   - 0x0049E35D..0x0049E37A: UI load threshold selects HIGH (0x942) iff gfx_landpop > 10, else LOW (0x943)
//   - 0x0052427D: SGraphicsData ctor [this+0x2C] = 20 (0x14) default gfx_landpop (-> span=22, far=1267)
//   - 0x0052407C..0x00524089 -> 0x00525F81..0x00525F84 (via 0x005263B0) -> 0x004DC36F -> 0x004F34BC..0x004F3687:
//                 unclamped end-to-end gfx_landpop transfer (config atoi -> SGraphicsData[+0x2C] ->
//                 HuntSetup[+0x04] -> SD3D6Parser[+0x4218] -> Hunt_SizeBuffers, 0 clamp/branch insns;
//                 255 is the full-byte formula endpoint, span=50 / far=2879 scaled, NOT the UI HIGH level)
//
// Still unverified in 1.0.0.1 (never silently defaulted here; callers must pass explicitly;
// 2184-x64-trace.out ran probe.py forward from 4DBA13/4F37CE/52E363 and missed all 3 prologues):
//   - SD3D6Parser ctor edi init before 0x004DBA13 -> +0x4850 (fog start multiplier) and +0x4C (near)
//   - FogColorMult esi/ebx init before 0x004F37CE -> +0x4840..+0x484C (Cluster 2 color multipliers)
//   - TXT-RSFog ebx init before 0x0052E363 -> [material+0x4CC] exact enable dword value
//   - SSMV setup struct [eax+0x00] caller -> parser +0x42A4 (SSMV far-clip span)

constexpr float kStockWorldScale = 16.0f;
constexpr double kStockFarClipHalfFactor = 0.5;
constexpr float kStockFarClipScale = 0.8999999761581421f; // exact binary32 0x3F666666
constexpr double kStockInv255 = 1.0 / 255.0;              // exact binary64 0x3F70101010101010
constexpr std::int32_t kStockMinutesPerDay = 1440;
constexpr std::int32_t kStockSecondsPerMinute = 60;
constexpr std::int32_t kStockSecondsPerDay = kStockMinutesPerDay * kStockSecondsPerMinute;
constexpr std::int32_t kStockUiHighLandpop = 18;          // 0x004475F0 via 0x0044759D(1) (UI 0x942 HIGH -> span=22, far=1267 scaled / 79.1875 raw)
constexpr std::int32_t kStockUiLowLandpop = 8;            // 0x004475D0 via 0x0044759D(0) (UI 0x943 LOW -> span=20, far=1151 scaled / 71.9375 raw)
constexpr std::int32_t kStockConfigDefaultLandpop = 25;   // 0x004803A9; informational, not auto-applied
constexpr std::int32_t kStockConfigDefaultTodGate = 2;    // 0x004803DB -> parser +0x422C
constexpr bool kStockConfigDefaultFogGate = true;         // 0x00480453; informational, not auto-applied
constexpr std::int32_t kStockHuntFullByteLandpop = 255;   // full-byte formula endpoint (unclamped transfer 0x0052407C..0x004F3687; stock UI HIGH is 18)
constexpr float kStockParserCtorDefaultFarClip = 3000.0f; // 0x004DBC7F (0x453B8000 -> parser +0x50)
constexpr float kStockSParserCtorDefaultNearClip = 1.0f;  // 0x0052731D (0x3F800000 -> SParser +0x4C); SSMV 0x004DC7B7
constexpr std::array<float, 3> kStockCluster5DefaultColorScale{1.0f, 1.0f, 1.0f}; // Hunt_Init 0x004F587C..0x004F58B9 / SSMV_Init 0x0050D3F2..0x0050D409
constexpr std::int32_t kStockMaxSafeHuntSpan = 262143;    // keeps mid*f32 exact in double and float32
constexpr std::int32_t kStockMaxSafeSsmvSpan = 131073;    // keeps (span-2)<<7 exact in int32 and float32

using StockTagList = std::vector<std::pair<std::string, std::string>>;
using StockRgb8 = std::array<std::uint8_t, 3>;

constexpr StockRgb8 kStockFallbackClearColorRgb{100u, 151u, 218u}; // 0x006497DA at 0x004F98C3
constexpr std::array<std::string_view, 5> kStockSkyboxFaceSuffixes{
    "_front",
    "_left",
    "_back",
    "_right",
    "_top",
};

enum class StockDistanceUnit : std::uint8_t {
    ScaledWorld = 0, // 1.0.0.1 D3D7 view-Z / scaled world units (FOG-RangeNear/Far, far clip)
    RawMap = 1,      // SMAP raw map units (ScaledWorld / worldScale)
};

enum class StockMaterialFogTagStatus : std::uint8_t {
    AbsentDefaultEnabled = 0, // TXT-RSFog missing; 1.0.0.1 defaults to "Yes" (0x00601300)
    ExplicitEnabled = 1,      // matched yes / 1 / enable / true / t / y
    ExplicitDisabled = 2,     // matched no / 0 / disable / false / f / n
    UnrecognizedValue = 3,    // tag present with token outside the 12 binary strings
};

struct StockMaterialFogTag {
    StockMaterialFogTagStatus status = StockMaterialFogTagStatus::AbsentDefaultEnabled;
    bool fogEnabled = true;
    std::string rawValue;
};

struct StockFarClipResult {
    std::int32_t span = 0;        // Hunt/SHOT +0x4218 or SSMV +0x42A4
    std::int32_t scaledInt = 0;   // exact integer written to +0x4228 or +0x42AC
    float scaledDistance = 0.f;   // D3D7 scaled view-Z units passed to SetProj (+0x6C)
    float rawMapDistance = 0.f;   // scaledDistance / worldScale
    float worldScale = 0.f;       // explicit caller-supplied scale used for rawMapDistance
};

struct StockSkyboxFogData {
    // True iff FOG-ColorRGB, FOG-RangeNear, FOG-RangeFar were all present AND fogGateEnabled was true
    // (0x004F947B..0x004F94A3). When false, no fog defaults are invented.
    bool hasFog = false;
    bool hasColorRgbTag = false;
    bool hasRangeNearTag = false;
    bool hasRangeFarTag = false;
    bool fogGateEnabled = false;
    StockRgb8 colorRgb{0u, 0u, 0u};
    std::uint32_t packedColorRgb = 0u; // 0x00RRGGBB (0x004F962C..0x004F9647)
    float rangeNearScaled = 0.f;       // verbatim D3D7 scaled view-Z units (no * 16.0f)
    float rangeFarScaled = 0.f;        // verbatim D3D7 scaled view-Z units (no * 16.0f)
    std::optional<StockRgb8> waterRgb; // FOG-WaterRGB parsed independently when present (0x004F9292..0x004F9444)
    std::optional<std::uint32_t> packedWaterRgb;
};

struct StockTodSlotSpec {
    std::uint8_t slotIndex = 0u;
    std::string backgroundFile;   // verbatim MapBackground%02d value (e.g. "day.stx")
    std::string skyboxStem;       // 4-char extension stripped (0x004F8D0A, e.g. "day")
    std::int32_t startMinute = 0; // MapBackground%02dStart (missing -> 0 at 0x004F8FB9)
    std::int32_t endMinute = 0;   // MapBackground%02dEnd (missing -> 1440 at 0x004F9015; +1440 if start >= end)
    bool wrappedMidnight = false;
    bool hasExplicitStart = false;
    bool hasExplicitEnd = false;
};

struct StockTodFogEntry {
    StockTodSlotSpec slot{};
    StockSkyboxFogData fog{};
};

struct StockTodSelection {
    std::uint8_t primarySlot = 0u;
    std::uint8_t secondarySlot = 0u;
    bool matchedPrimarySlot = false;
    bool hasOverlapBlend = false;
    std::uint8_t blendByte = 0u; // exact _ftol(blendF * 255.0) from 0x0050CE4E..0x0050CE60
    double blendWeight = 0.0;    // blendByte * kStockInv255 when blendByte != 0, else 0.0
};

// Explicit runtime multipliers applied during D3D7 submission (0x0050D0E5..0x0050D18E).
// Initialized to quiet_NaN so callers cannot accidentally rely on unverified defaults.
// Note: Cluster 5 multiplies RGB by parser +0x268/+0x26C/+0x270 (verified 1.0f in Hunt_Init
// 0x004F58AD..0x004F58B9) and FOGTABLESTART by +0x4850 (ctor edi init before 0x004DBA13 unverified).
struct StockFogRuntimeMultipliers {
    std::array<float, 3> colorScale{
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::quiet_NaN(),
    };
    float startScale = std::numeric_limits<float>::quiet_NaN();
};

struct StockTodFogEvaluation {
    StockTodSelection selection{};
    bool fogConfigured = false;
    StockRgb8 rgb8{0u, 0u, 0u};
    std::uint32_t packedRgb = 0u;    // 0x00RRGGBB submitted to D3DRENDERSTATE_FOGCOLOR (34)
    float baseStartScaled = 0.f;     // unscaled start written to parser +0x449C
    float effectiveStartScaled = 0.f; // baseStartScaled * startScale submitted to FOGTABLESTART (36)
    float endScaled = 0.f;           // unscaled end written to +0x44A0 and submitted to FOGTABLEEND (37)
    std::optional<StockRgb8> primaryWaterRgb;
    StockDistanceUnit outputUnit = StockDistanceUnit::ScaledWorld;
    float worldScale = 0.f;
    FogParams fog{};                 // validated FogParams in outputUnit
};

struct StockLinearFogSample {
    float visibilityFactor = 1.f; // D3D7 D3DFOG_LINEAR f = clamp((end - eyeZ) / (end - start), 0, 1)
    float fogBlend = 0.f;         // 1 - f = clamp((eyeZ - start) / (end - start), 0, 1)
};

namespace detail {
namespace stock_fog {

inline bool hasEmbeddedNul(std::string_view text) noexcept {
    return text.find('\0') != std::string_view::npos;
}

inline std::string toLowerAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        if (ch >= 'A' && ch <= 'Z') {
            out.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

inline std::string formatTwoDigitIndex(std::size_t index) {
    if (index < 10u) {
        return std::string("0") + static_cast<char>('0' + index);
    }
    return std::to_string(index);
}

inline std::int32_t parseStrictInt32(std::string_view text, const char* label) {
    const std::string name = label ? std::string(label) : std::string("integer value");
    if (text.empty() || hasEmbeddedNul(text)) {
        throw std::invalid_argument(name + " must be a non-empty base-10 integer");
    }
    std::size_t pos = 0u;
    bool negative = false;
    if (text[pos] == '-') {
        negative = true;
        ++pos;
    } else if (text[pos] == '+') {
        ++pos;
    }
    if (pos == text.size()) {
        throw std::invalid_argument(name + " must contain digits");
    }
    std::uint64_t mag = 0u;
    const std::uint64_t maxPositive = static_cast<std::uint64_t>((std::numeric_limits<std::int32_t>::max)());
    const std::uint64_t limit = negative ? (maxPositive + 1u) : maxPositive;
    for (; pos < text.size(); ++pos) {
        const char ch = text[pos];
        if (ch < '0' || ch > '9') {
            throw std::invalid_argument(name + " contains invalid integer characters");
        }
        const std::uint64_t digit = static_cast<std::uint64_t>(ch - '0');
        if (mag > (limit - digit) / 10u) {
            throw std::invalid_argument(name + " overflows int32");
        }
        mag = mag * 10u + digit;
    }
    if (negative) {
        if (mag == maxPositive + 1u) {
            return (std::numeric_limits<std::int32_t>::min)();
        }
        return -static_cast<std::int32_t>(mag);
    }
    return static_cast<std::int32_t>(mag);
}

inline float parseStrictFloat32(std::string_view text, const char* label) {
    const std::string name = label ? std::string(label) : std::string("float value");
    if (text.empty() || hasEmbeddedNul(text)) {
        throw std::invalid_argument(name + " must be a non-empty decimal float");
    }
    std::size_t pos = 0u;
    if (text[pos] == '+' || text[pos] == '-') {
        ++pos;
    }
    bool sawDigit = false;
    bool sawDot = false;
    while (pos < text.size()) {
        const char ch = text[pos];
        if (ch >= '0' && ch <= '9') {
            sawDigit = true;
            ++pos;
        } else if (ch == '.' && !sawDot) {
            sawDot = true;
            ++pos;
        } else {
            break;
        }
    }
    if (!sawDigit) {
        throw std::invalid_argument(name + " is not a valid decimal float");
    }
    if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
        ++pos;
        if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) {
            ++pos;
        }
        bool sawExpDigit = false;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
            sawExpDigit = true;
            ++pos;
        }
        if (!sawExpDigit) {
            throw std::invalid_argument(name + " has invalid float exponent");
        }
    }
    if (pos != text.size()) {
        throw std::invalid_argument(name + " contains trailing or invalid characters");
    }
    std::istringstream iss(std::string(text.data(), text.size()));
    iss.imbue(std::locale::classic());
    double parsed = 0.0;
    iss >> parsed;
    if (!iss || !iss.eof() || !std::isfinite(parsed)) {
        throw std::invalid_argument(name + " is out of finite float range");
    }
    const float value = static_cast<float>(parsed);
    if (!std::isfinite(value)) {
        throw std::invalid_argument(name + " overflows float32");
    }
    return (value == 0.f) ? 0.f : value;
}

inline StockRgb8 parseStrictRgb8(std::string_view text, const char* label) {
    const std::string name = label ? std::string(label) : std::string("RGB tag");
    if (text.empty() || hasEmbeddedNul(text)) {
        throw std::invalid_argument(name + " must be a non-empty 'R G B' string");
    }
    // 0x004F94D4..0x004F9647 splits on single ASCII space (0x005FEE20 / 0x005FEE24 = " ").
    const std::size_t sp1 = text.find(' ');
    if (sp1 == std::string_view::npos) {
        throw std::invalid_argument(name + " must contain three space-delimited RGB integers");
    }
    const std::size_t sp2 = text.find(' ', sp1 + 1u);
    if (sp2 == std::string_view::npos || text.find(' ', sp2 + 1u) != std::string_view::npos) {
        throw std::invalid_argument(name + " must contain exactly three space-delimited RGB integers");
    }
    const std::int32_t r = parseStrictInt32(text.substr(0u, sp1), label);
    const std::int32_t g = parseStrictInt32(text.substr(sp1 + 1u, sp2 - sp1 - 1u), label);
    const std::int32_t b = parseStrictInt32(text.substr(sp2 + 1u), label);
    if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) {
        throw std::invalid_argument(name + " RGB channels must be within [0, 255]");
    }
    return StockRgb8{
        static_cast<std::uint8_t>(r),
        static_cast<std::uint8_t>(g),
        static_cast<std::uint8_t>(b),
    };
}

inline void validateFogRangePairStrict(float start, float end, const char* label) {
    const std::string name = label ? std::string(label) : std::string("stock fog range");
    if (!std::isfinite(start) || !std::isfinite(end)) {
        throw std::invalid_argument(name + " distances must be finite");
    }
    if (start < 0.f) {
        throw std::invalid_argument(name + " start distance must be non-negative");
    }
    if (!(end > start)) {
        throw std::invalid_argument(name + " end distance must exceed start distance");
    }
    const float range = end - start;
    if (!std::isfinite(range) || !(range > 0.f)) {
        throw std::invalid_argument(name + " distance span must be finite and positive");
    }
    const float invRange = 1.f / range;
    if (!std::isfinite(invRange) || !(invRange > 0.f)) {
        throw std::invalid_argument(name + " inverse distance span must be finite and positive");
    }
}

inline const std::string* findTagValue(const StockTagList& tags, std::string_view key) noexcept {
    for (const auto& entry : tags) {
        if (entry.first == key) {
            return &entry.second;
        }
    }
    return nullptr;
}

inline void accumulateSkyboxFogTags(const StockTagList& headerTags,
                                    bool& hasColor,
                                    std::string& colorRaw,
                                    bool& hasWater,
                                    std::string& waterRaw,
                                    bool& hasNear,
                                    float& nearVal,
                                    bool& hasFar,
                                    float& farVal) {
    // Mirrors 0x004F917D..0x004F9278: exact tag-key matching across skybox face header tags.
    for (const auto& entry : headerTags) {
        if (entry.first == "FOG-WaterRGB") {
            hasWater = true;
            waterRaw = entry.second;
        } else if (entry.first == "FOG-ColorRGB") {
            hasColor = true;
            colorRaw = entry.second;
        } else if (entry.first == "FOG-RangeNear") {
            nearVal = parseStrictFloat32(entry.second, "FOG-RangeNear");
            if (nearVal < 0.f) {
                throw std::invalid_argument("FOG-RangeNear must be non-negative");
            }
            hasNear = true;
        } else if (entry.first == "FOG-RangeFar") {
            farVal = parseStrictFloat32(entry.second, "FOG-RangeFar");
            if (farVal < 0.f) {
                throw std::invalid_argument("FOG-RangeFar must be non-negative");
            }
            hasFar = true;
        }
    }
}

inline StockSkyboxFogData finalizeSkyboxFogData(bool hasColor,
                                                const std::string& colorRaw,
                                                bool hasWater,
                                                const std::string& waterRaw,
                                                bool hasNear,
                                                float nearVal,
                                                bool hasFar,
                                                float farVal,
                                                bool fogGateEnabled) {
    StockSkyboxFogData out{};
    out.hasColorRgbTag = hasColor;
    out.hasRangeNearTag = hasNear;
    out.hasRangeFarTag = hasFar;
    out.fogGateEnabled = fogGateEnabled;

    if (hasWater) {
        const StockRgb8 water = parseStrictRgb8(waterRaw, "FOG-WaterRGB");
        out.waterRgb = water;
        out.packedWaterRgb = (static_cast<std::uint32_t>(water[0]) << 16u) |
                             (static_cast<std::uint32_t>(water[1]) << 8u) |
                             static_cast<std::uint32_t>(water[2]);
    }

    // Always validate FOG-ColorRGB syntax if present so malformed data fails closed.
    std::optional<StockRgb8> parsedColor;
    if (hasColor) {
        parsedColor = parseStrictRgb8(colorRaw, "FOG-ColorRGB");
    }

    // 0x004F947B..0x004F94A3 requires all 3 fog tags AND parser +0x425C == 1.
    // When any gate is false, leave hasFog = false with zero guessed defaults.
    if (hasColor && hasNear && hasFar && fogGateEnabled) {
        validateFogRangePairStrict(nearVal, farVal, "STEX skybox fog range");
        out.hasFog = true;
        out.colorRgb = *parsedColor;
        out.packedColorRgb = (static_cast<std::uint32_t>(out.colorRgb[0]) << 16u) |
                             (static_cast<std::uint32_t>(out.colorRgb[1]) << 8u) |
                             static_cast<std::uint32_t>(out.colorRgb[2]);
        out.rangeNearScaled = nearVal;
        out.rangeFarScaled = farVal;
    }

    return out;
}

} // namespace stock_fog
} // namespace detail

constexpr std::uint32_t packStockRgb(StockRgb8 rgb) noexcept {
    return (static_cast<std::uint32_t>(rgb[0]) << 16u) |
           (static_cast<std::uint32_t>(rgb[1]) << 8u) |
           static_cast<std::uint32_t>(rgb[2]);
}

inline std::array<float, 3> stockRgbToNormalized(StockRgb8 rgb) noexcept {
    return {
        static_cast<float>(rgb[0]) / 255.f,
        static_cast<float>(rgb[1]) / 255.f,
        static_cast<float>(rgb[2]) / 255.f,
    };
}

inline void validateStockDistanceUnit(StockDistanceUnit unit) {
    if (unit != StockDistanceUnit::ScaledWorld && unit != StockDistanceUnit::RawMap) {
        throw std::invalid_argument("invalid StockDistanceUnit");
    }
}

inline void validateStockWorldScale(float worldScale) {
    if (!std::isfinite(worldScale) || !(worldScale > 0.f)) {
        throw std::invalid_argument("worldScale must be finite and strictly positive");
    }
    const float invScale = 1.f / worldScale;
    if (!std::isfinite(invScale) || !(invScale > 0.f)) {
        throw std::invalid_argument("inverse worldScale must be finite and strictly positive");
    }
}

inline float convertStockDistance(float value,
                                  StockDistanceUnit fromUnit,
                                  StockDistanceUnit toUnit,
                                  float worldScale) {
    validateStockDistanceUnit(fromUnit);
    validateStockDistanceUnit(toUnit);
    validateStockWorldScale(worldScale);
    if (!std::isfinite(value)) {
        throw std::invalid_argument("distance value must be finite");
    }
    if (fromUnit == toUnit) {
        return (value == 0.f) ? 0.f : value;
    }
    const double dVal = static_cast<double>(value);
    const double dScale = static_cast<double>(worldScale);
    const double converted = (fromUnit == StockDistanceUnit::ScaledWorld)
        ? (dVal / dScale)
        : (dVal * dScale);
    if (!std::isfinite(converted)) {
        throw std::invalid_argument("converted distance is not finite");
    }
    const float out = static_cast<float>(converted);
    if (!std::isfinite(out)) {
        throw std::invalid_argument("converted distance overflows float32");
    }
    return (out == 0.f) ? 0.f : out;
}

inline void validateStockFogParams(const FogParams& fog) {
    if (!std::isfinite(fog.start) || !std::isfinite(fog.end)) {
        throw std::invalid_argument("fog distances must be finite");
    }
    for (float ch : fog.color) {
        if (!std::isfinite(ch) || ch < 0.f || ch > 1.f) {
            throw std::invalid_argument("fog color channels must be finite and within [0, 1]");
        }
    }
    if (fog.enabled) {
        detail::stock_fog::validateFogRangePairStrict(fog.start, fog.end, "stock FogParams");
    }
}

inline void validateStockFogRuntimeMultipliers(const StockFogRuntimeMultipliers& multipliers) {
    for (float scale : multipliers.colorScale) {
        if (!std::isfinite(scale) || scale < 0.f) {
            throw std::invalid_argument("runtime fog colorScale channels must be finite and non-negative");
        }
    }
    if (!std::isfinite(multipliers.startScale) || multipliers.startScale < 0.f) {
        throw std::invalid_argument("runtime fog startScale must be finite and non-negative");
    }
}

// Builds Cluster 5 runtime multipliers using verified Hunt_Init / SSMV_Init RGB scale {1, 1, 1}
// (0x004F587C..0x004F58B9 -> +0x268..+0x270) while requiring explicit startScale (+0x4850 ctor
// edi init before 0x004DBA13 remains unverified).
inline StockFogRuntimeMultipliers makeStockCluster5RuntimeMultipliers(float startScale) {
    StockFogRuntimeMultipliers multipliers{};
    multipliers.colorScale = kStockCluster5DefaultColorScale;
    multipliers.startScale = startScale;
    validateStockFogRuntimeMultipliers(multipliers);
    return multipliers;
}

// ---------------------------------------------------------------------------
// 1. Stock far-clip math (0x004F34BC..0x004F3533, 0x004FE0BD..0x004FE0F3, 0x004DC795..0x004DC7C6)
// ---------------------------------------------------------------------------

// Exact Hunt span formula from 0x004F34BC..0x004F3501 (0 clamp/branch insns across the full
// config -> SGraphicsData -> HuntSetup -> Hunt_SizeBuffers transfer path):
//   span = 20 + trunc((30 * gfx_landpop) / 255)
// Requires explicit gfx_landpop in the full-byte domain [0, 255] (stock UI LOW = 8, UI HIGH = 18,
// HuntSetup ctor default = 25, full-byte formula endpoint = 255).
inline std::int32_t computeHuntSpan(std::int32_t gfxLandpop) {
    if (gfxLandpop < 0 || gfxLandpop > 255) {
        throw std::invalid_argument("gfxLandpop must be within [0, 255]");
    }
    return 20 + (30 * gfxLandpop) / 255;
}

// Exact Hunt_SizeBuffers (0x004F3507..0x004F3533) and SHOT (0x004FE0BD..0x004FE0F3) far-clip math:
//   mid = trunc(double(span << 7) * 0.5)
//   far = trunc(double(mid) * double(0x3F666666))
// Because 0x3F666666 (0.8999999761581421f) < 0.9, _ftol truncates strictly below mid * 0.9:
//   span=20 -> 1151, span=22 -> 1267, span=50 -> 2879, SHOT span=200 -> 11519.
inline StockFarClipResult computeHuntFarClipFromSpan(std::int32_t span, float worldScale) {
    validateStockWorldScale(worldScale);
    if (span < 1 || span > kStockMaxSafeHuntSpan) {
        throw std::invalid_argument("Hunt/SHOT span must be within [1, 262143]");
    }
    const std::int32_t shifted = span << 7;
    const std::int32_t mid = static_cast<std::int32_t>(static_cast<double>(shifted) * kStockFarClipHalfFactor);
    const std::int32_t farInt = static_cast<std::int32_t>(
        static_cast<double>(mid) * static_cast<double>(kStockFarClipScale));
    if (farInt <= 0) {
        throw std::invalid_argument("computed far clip must be strictly positive");
    }
    const float scaledDist = static_cast<float>(farInt);
    const float rawDist = convertStockDistance(
        scaledDist, StockDistanceUnit::ScaledWorld, StockDistanceUnit::RawMap, worldScale);

    StockFarClipResult result{};
    result.span = span;
    result.scaledInt = farInt;
    result.scaledDistance = scaledDist;
    result.rawMapDistance = rawDist;
    result.worldScale = worldScale;
    return result;
}

inline StockFarClipResult computeHuntFarClip(std::int32_t gfxLandpop, float worldScale) {
    return computeHuntFarClipFromSpan(computeHuntSpan(gfxLandpop), worldScale);
}

// Exact SSMV / gallery far-clip math from 0x004DC795..0x004DC7C6:
//   far = float((ssmvSpan - 2) << 7)
// Caller must pass ssmvSpan ([parser+0x42A4], copied from setup struct [eax+0x00]) explicitly.
inline StockFarClipResult computeSsmvFarClip(std::int32_t ssmvSpan, float worldScale) {
    validateStockWorldScale(worldScale);
    if (ssmvSpan < 3 || ssmvSpan > kStockMaxSafeSsmvSpan) {
        throw std::invalid_argument("ssmvSpan must be within [3, 131073]");
    }
    const std::int32_t farInt = (ssmvSpan - 2) << 7;
    const float scaledDist = static_cast<float>(farInt);
    const float rawDist = convertStockDistance(
        scaledDist, StockDistanceUnit::ScaledWorld, StockDistanceUnit::RawMap, worldScale);

    StockFarClipResult result{};
    result.span = ssmvSpan;
    result.scaledInt = farInt;
    result.scaledDistance = scaledDist;
    result.rawMapDistance = rawDist;
    result.worldScale = worldScale;
    return result;
}

// ---------------------------------------------------------------------------
// 2. Per-material TXT-RSFog tag parser (0x0052E3A3..0x0052E53D, strings 0x00601300..0x0060134C)
// ---------------------------------------------------------------------------

inline StockMaterialFogTag parseMaterialFogTag(const StockTagList& headerTags) {
    const std::string* value = detail::stock_fog::findTagValue(headerTags, "TXT-RSFog");
    StockMaterialFogTag out{};
    if (!value) {
        out.status = StockMaterialFogTagStatus::AbsentDefaultEnabled;
        out.fogEnabled = true;
        return out;
    }
    if (detail::stock_fog::hasEmbeddedNul(*value)) {
        throw std::invalid_argument("TXT-RSFog tag value contains embedded NUL");
    }
    out.rawValue = *value;
    const std::string lower = detail::stock_fog::toLowerAscii(*value);
    if (lower == "yes" || lower == "1" || lower == "enable" ||
        lower == "true" || lower == "t" || lower == "y") {
        out.status = StockMaterialFogTagStatus::ExplicitEnabled;
        out.fogEnabled = true;
    } else if (lower == "no" || lower == "0" || lower == "disable" ||
               lower == "false" || lower == "f" || lower == "n") {
        out.status = StockMaterialFogTagStatus::ExplicitDisabled;
        out.fogEnabled = false;
    } else {
        // 0x0052E3A3 pre-initializes [ebp+0x4CC] enabled before checking the 12 tokens.
        out.status = StockMaterialFogTagStatus::UnrecognizedValue;
        out.fogEnabled = true;
    }
    return out;
}

inline StockMaterialFogTag parseMaterialFogTag(const StexTexture& texture) {
    return parseMaterialFogTag(texture.headerTags);
}

// Cluster 3 (0x004FA9C9..0x004FAA04): effective FOGENABLE = masterFogEnabled && materialFogEnabled.
inline FogParams applyMaterialFogToggle(FogParams fog, const StockMaterialFogTag& materialTag) {
    validateStockFogParams(fog);
    if (!materialTag.fogEnabled) {
        fog.enabled = false;
    }
    return fog;
}

// ---------------------------------------------------------------------------
// 3. Skybox STEX FOG-* tag parsing (0x004F911A..0x004F96DD, 0x00541B20)
// ---------------------------------------------------------------------------

inline StockSkyboxFogData parseStexFogTags(const StockTagList& headerTags, bool fogGateEnabled) {
    bool hasColor = false;
    std::string colorRaw;
    bool hasWater = false;
    std::string waterRaw;
    bool hasNear = false;
    float nearVal = 0.f;
    bool hasFar = false;
    float farVal = 0.f;

    detail::stock_fog::accumulateSkyboxFogTags(
        headerTags, hasColor, colorRaw, hasWater, waterRaw, hasNear, nearVal, hasFar, farVal);
    return detail::stock_fog::finalizeSkyboxFogData(
        hasColor, colorRaw, hasWater, waterRaw, hasNear, nearVal, hasFar, farVal, fogGateEnabled);
}

inline StockSkyboxFogData parseStexFogTags(const StexTexture& texture, bool fogGateEnabled) {
    return parseStexFogTags(texture.headerTags, fogGateEnabled);
}

// Scans a skybox's loaded face textures in order (e.g. _front, _left, _back, _right, _top),
// matching 0x004F917D..0x004F9278 where all 8 stock skyboxes store FOG-* tags on _top.stx.
inline StockSkyboxFogData parseSkyboxFaceFogTags(const std::vector<const StexTexture*>& faces,
                                                 bool fogGateEnabled) {
    if (faces.empty()) {
        throw std::invalid_argument("skybox face list must not be empty");
    }
    bool hasColor = false;
    std::string colorRaw;
    bool hasWater = false;
    std::string waterRaw;
    bool hasNear = false;
    float nearVal = 0.f;
    bool hasFar = false;
    float farVal = 0.f;

    for (const StexTexture* face : faces) {
        if (!face) {
            throw std::invalid_argument("skybox face pointer must not be null");
        }
        detail::stock_fog::accumulateSkyboxFogTags(
            face->headerTags, hasColor, colorRaw, hasWater, waterRaw, hasNear, nearVal, hasFar, farVal);
    }
    return detail::stock_fog::finalizeSkyboxFogData(
        hasColor, colorRaw, hasWater, waterRaw, hasNear, nearVal, hasFar, farVal, fogGateEnabled);
}

// ---------------------------------------------------------------------------
// 4. Zone MapBackground* TOD slot parsing (0x004F8B45..0x004F903B)
// ---------------------------------------------------------------------------

inline std::array<std::string, 5> makeStockSkyboxFaceStems(std::string_view skyboxStem) {
    if (skyboxStem.empty() || detail::stock_fog::hasEmbeddedNul(skyboxStem)) {
        throw std::invalid_argument("skyboxStem must be non-empty without embedded NUL");
    }
    std::array<std::string, 5> stems{};
    for (std::size_t i = 0u; i < kStockSkyboxFaceSuffixes.size(); ++i) {
        stems[i].assign(skyboxStem.data(), skyboxStem.size());
        stems[i].append(kStockSkyboxFaceSuffixes[i].data(), kStockSkyboxFaceSuffixes[i].size());
    }
    return stems;
}

inline std::array<std::string, 5> makeStockSkyboxFaceFilenames(std::string_view skyboxStem) {
    std::array<std::string, 5> files = makeStockSkyboxFaceStems(skyboxStem);
    for (std::string& name : files) {
        name.append(".stx");
    }
    return files;
}

inline void validateStockTodSlotSpec(const StockTodSlotSpec& slot) {
    if (slot.skyboxStem.empty() || detail::stock_fog::hasEmbeddedNul(slot.skyboxStem)) {
        throw std::invalid_argument("TOD slot skyboxStem must be non-empty without embedded NUL");
    }
    if (slot.startMinute < 0 || slot.startMinute > kStockMinutesPerDay) {
        throw std::invalid_argument("TOD slot startMinute must be within [0, 1440]");
    }
    if (slot.endMinute <= slot.startMinute || slot.endMinute > kStockMinutesPerDay * 2) {
        throw std::invalid_argument("TOD slot endMinute must exceed startMinute and stay within [1, 2880]");
    }
}

inline std::vector<StockTodSlotSpec> parseZoneTodSlots(const StockTagList& zoneTags) {
    const std::string* countStr = detail::stock_fog::findTagValue(zoneTags, "MapBackgroundNum");
    if (!countStr) {
        return {};
    }
    const std::int32_t count = detail::stock_fog::parseStrictInt32(*countStr, "MapBackgroundNum");
    if (count < 0 || count > 255) {
        throw std::invalid_argument("MapBackgroundNum must be within [0, 255]");
    }

    std::vector<StockTodSlotSpec> slots;
    slots.reserve(static_cast<std::size_t>(count));
    for (std::int32_t i = 0; i < count; ++i) {
        const std::string idx = detail::stock_fog::formatTwoDigitIndex(static_cast<std::size_t>(i));
        const std::string fileKey = "MapBackground" + idx;
        const std::string startKey = fileKey + "Start";
        const std::string endKey = fileKey + "End";

        const std::string* fileVal = detail::stock_fog::findTagValue(zoneTags, fileKey);
        if (!fileVal) {
            throw std::invalid_argument("missing required zone tag " + fileKey);
        }
        if (fileVal->size() <= 4u || detail::stock_fog::hasEmbeddedNul(*fileVal)) {
            throw std::invalid_argument(fileKey + " must have length > 4 for 4-char extension strip");
        }

        StockTodSlotSpec spec{};
        spec.slotIndex = static_cast<std::uint8_t>(i);
        spec.backgroundFile = *fileVal;
        // 0x004F8D0A strips the final 4 characters (e.g. ".stx").
        spec.skyboxStem = fileVal->substr(0u, fileVal->size() - 4u);

        const std::string* startVal = detail::stock_fog::findTagValue(zoneTags, startKey);
        if (startVal) {
            spec.hasExplicitStart = true;
            spec.startMinute = detail::stock_fog::parseStrictInt32(*startVal, startKey.c_str());
        } else {
            spec.hasExplicitStart = false;
            spec.startMinute = 0; // 0x004F8FB9
        }

        const std::string* endVal = detail::stock_fog::findTagValue(zoneTags, endKey);
        if (endVal) {
            spec.hasExplicitEnd = true;
            spec.endMinute = detail::stock_fog::parseStrictInt32(*endVal, endKey.c_str());
        } else {
            spec.hasExplicitEnd = false;
            spec.endMinute = kStockMinutesPerDay; // 0x004F9015 (0x5A0)
        }

        if (spec.startMinute < 0 || spec.startMinute > kStockMinutesPerDay) {
            throw std::invalid_argument(startKey + " must be within [0, 1440]");
        }
        if (spec.endMinute < 0 || spec.endMinute > kStockMinutesPerDay) {
            throw std::invalid_argument(endKey + " must be within [0, 1440]");
        }

        // 0x004F902E..0x004F9038: if start >= end, add 1440 (0x5A0) to end.
        if (spec.startMinute >= spec.endMinute) {
            spec.endMinute += kStockMinutesPerDay;
            spec.wrappedMidnight = true;
        }
        validateStockTodSlotSpec(spec);
        slots.push_back(std::move(spec));
    }
    return slots;
}

inline std::vector<StockTodSlotSpec> parseZoneTodSlots(const Zone& zone) {
    return parseZoneTodSlots(zone.tags);
}

inline std::vector<StockTodSlotSpec> parseZoneTodSlots(const ZoneMap& map) {
    return parseZoneTodSlots(map.header.tags);
}

// ---------------------------------------------------------------------------
// 5. Time-of-day selector and fog evaluation (0x0050CD10..0x0050CE66, 0x0050CE70..0x0050D191)
// ---------------------------------------------------------------------------

inline StockTodSelection selectStockTodSlots(const std::vector<StockTodSlotSpec>& slots,
                                             std::int32_t timeOfDaySeconds) {
    if (slots.empty() || slots.size() > 255u) {
        throw std::invalid_argument("TOD slot table must contain between 1 and 255 entries");
    }
    if (timeOfDaySeconds < 0 || timeOfDaySeconds > kStockSecondsPerDay) {
        throw std::invalid_argument("timeOfDaySeconds must be within [0, 86400]");
    }
    for (const StockTodSlotSpec& slot : slots) {
        validateStockTodSlotSpec(slot);
    }

    StockTodSelection sel{};
    // Primary interval search (0x0050CD56..0x0050CDA8): first inclusive match, default 0 if none.
    for (std::size_t i = 0u; i < slots.size(); ++i) {
        const std::int32_t startSec = slots[i].startMinute * kStockSecondsPerMinute;
        const std::int32_t endSec = slots[i].endMinute * kStockSecondsPerMinute;
        if (timeOfDaySeconds >= startSec && timeOfDaySeconds <= endSec) {
            sel.primarySlot = static_cast<std::uint8_t>(i);
            sel.matchedPrimarySlot = true;
            break;
        }
    }
    sel.secondarySlot = sel.primarySlot;

    // Overlap check against immediate successor slot (0x0050CDB7..0x0050CE60).
    const std::size_t nextIndex = static_cast<std::size_t>(sel.primarySlot) + 1u;
    if (nextIndex < slots.size()) {
        const std::int32_t nextStartSec = slots[nextIndex].startMinute * kStockSecondsPerMinute;
        const std::int32_t nextEndSec = slots[nextIndex].endMinute * kStockSecondsPerMinute;
        if (timeOfDaySeconds >= nextStartSec && timeOfDaySeconds <= nextEndSec) {
            sel.secondarySlot = static_cast<std::uint8_t>(nextIndex);
            const std::int32_t overlapEndMin = slots[sel.primarySlot].endMinute;
            const std::int32_t overlapStartMin = slots[nextIndex].startMinute;
            if (overlapEndMin > overlapStartMin) {
                const std::int32_t overlapSpanSec =
                    (overlapEndMin - overlapStartMin) * kStockSecondsPerMinute;
                const double blendF =
                    (static_cast<double>(timeOfDaySeconds) -
                     static_cast<double>(overlapStartMin) * static_cast<double>(kStockSecondsPerMinute)) /
                    static_cast<double>(overlapSpanSec);
                std::int32_t blendInt = static_cast<std::int32_t>(blendF * 255.0);
                if (blendInt < 0) {
                    blendInt = 0;
                } else if (blendInt > 255) {
                    blendInt = 255;
                }
                sel.blendByte = static_cast<std::uint8_t>(blendInt);
                sel.hasOverlapBlend = (sel.blendByte != 0u);
                sel.blendWeight = sel.hasOverlapBlend
                    ? (static_cast<double>(sel.blendByte) * kStockInv255)
                    : 0.0;
            }
        }
    }

    return sel;
}

inline StockTodSelection selectStockTodSlots(const std::vector<StockTodFogEntry>& entries,
                                             std::int32_t timeOfDaySeconds) {
    std::vector<StockTodSlotSpec> specs;
    specs.reserve(entries.size());
    for (const StockTodFogEntry& entry : entries) {
        specs.push_back(entry.slot);
    }
    return selectStockTodSlots(specs, timeOfDaySeconds);
}

inline StockTodFogEvaluation evaluateStockTodFog(const std::vector<StockTodFogEntry>& entries,
                                                 std::int32_t timeOfDaySeconds,
                                                 const StockFogRuntimeMultipliers& multipliers,
                                                 StockDistanceUnit outputUnit,
                                                 float worldScale) {
    validateStockFogRuntimeMultipliers(multipliers);
    validateStockDistanceUnit(outputUnit);
    validateStockWorldScale(worldScale);

    const StockTodSelection sel = selectStockTodSlots(entries, timeOfDaySeconds);

    StockTodFogEvaluation out{};
    out.selection = sel;
    out.outputUnit = outputUnit;
    out.worldScale = worldScale;

    const StockTodFogEntry& primary = entries[sel.primarySlot];
    const StockTodFogEntry& secondary = entries[sel.secondarySlot];
    out.primaryWaterRgb = primary.fog.waterRgb;

    if (!primary.fog.hasFog || (sel.blendByte != 0u && !secondary.fog.hasFog)) {
        out.fogConfigured = false;
        out.fog.enabled = false;
        out.fog.start = 0.f;
        out.fog.end = 1.f;
        out.fog.color = {0.f, 0.f, 0.f};
        return out;
    }

    detail::stock_fog::validateFogRangePairStrict(
        primary.fog.rangeNearScaled, primary.fog.rangeFarScaled, "primary TOD fog range");
    if (sel.blendByte != 0u) {
        detail::stock_fog::validateFogRangePairStrict(
            secondary.fog.rangeNearScaled, secondary.fog.rangeFarScaled, "secondary TOD fog range");
    }

    // Exact Cluster 5 interpolation (0x0050CFB1..0x0050D0C4).
    float baseStart = primary.fog.rangeNearScaled;
    float baseEnd = primary.fog.rangeFarScaled;
    float r = static_cast<float>(primary.fog.colorRgb[0]);
    float g = static_cast<float>(primary.fog.colorRgb[1]);
    float b = static_cast<float>(primary.fog.colorRgb[2]);

    if (sel.blendByte != 0u) {
        const double w = sel.blendWeight;
        baseStart = static_cast<float>(
            static_cast<double>(baseStart) +
            (static_cast<double>(secondary.fog.rangeNearScaled) - static_cast<double>(baseStart)) * w);
        baseEnd = static_cast<float>(
            static_cast<double>(baseEnd) +
            (static_cast<double>(secondary.fog.rangeFarScaled) - static_cast<double>(baseEnd)) * w);
        r = static_cast<float>(
            static_cast<double>(r) +
            (static_cast<double>(secondary.fog.colorRgb[0]) - static_cast<double>(r)) * w);
        g = static_cast<float>(
            static_cast<double>(g) +
            (static_cast<double>(secondary.fog.colorRgb[1]) - static_cast<double>(g)) * w);
        b = static_cast<float>(
            static_cast<double>(b) +
            (static_cast<double>(secondary.fog.colorRgb[2]) - static_cast<double>(b)) * w);
    }

    // Apply explicit runtime multipliers (0x0050D0E5..0x0050D18E) with overflow rejection.
    const std::array<double, 3> scaledRgb{
        static_cast<double>(r) * static_cast<double>(multipliers.colorScale[0]),
        static_cast<double>(g) * static_cast<double>(multipliers.colorScale[1]),
        static_cast<double>(b) * static_cast<double>(multipliers.colorScale[2]),
    };
    for (std::size_t c = 0u; c < 3u; ++c) {
        if (!std::isfinite(scaledRgb[c]) || scaledRgb[c] < 0.0 || scaledRgb[c] > 255.0) {
            throw std::invalid_argument("scaled fog RGB channel out of [0, 255] range");
        }
        out.rgb8[c] = static_cast<std::uint8_t>(static_cast<std::int32_t>(scaledRgb[c]));
    }
    out.packedRgb = packStockRgb(out.rgb8);

    const double effStartD =
        static_cast<double>(baseStart) * static_cast<double>(multipliers.startScale);
    if (!std::isfinite(effStartD)) {
        throw std::invalid_argument("scaled fog start distance is not finite");
    }
    const float effStartScaled = static_cast<float>(effStartD);
    detail::stock_fog::validateFogRangePairStrict(
        effStartScaled, baseEnd, "evaluated stock fog range (scaled units)");

    const float outStart = convertStockDistance(
        effStartScaled, StockDistanceUnit::ScaledWorld, outputUnit, worldScale);
    const float outEnd = convertStockDistance(
        baseEnd, StockDistanceUnit::ScaledWorld, outputUnit, worldScale);
    detail::stock_fog::validateFogRangePairStrict(outStart, outEnd, "evaluated stock fog range (output units)");

    out.fogConfigured = true;
    out.baseStartScaled = (baseStart == 0.f) ? 0.f : baseStart;
    out.effectiveStartScaled = (effStartScaled == 0.f) ? 0.f : effStartScaled;
    out.endScaled = (baseEnd == 0.f) ? 0.f : baseEnd;
    out.fog.enabled = true;
    out.fog.start = outStart;
    out.fog.end = outEnd;
    out.fog.color = stockRgbToNormalized(out.rgb8);
    validateStockFogParams(out.fog);
    return out;
}

// Evaluates 1.0.0.1's sole verified fog equation (D3DFOG_LINEAR vertex fog, 0x004F97D9)
// at planar eye-space Z (== clipPos.w under SD3D6Raster M[2][3] = 1.0f).
// Caller must supply eyeZ and fog in the same unit system (validated via explicit distanceUnit).
inline StockLinearFogSample evaluateStockLinearFog(const FogParams& fog,
                                                   float eyeZ,
                                                   StockDistanceUnit distanceUnit) {
    validateStockDistanceUnit(distanceUnit);
    validateStockFogParams(fog);
    if (!std::isfinite(eyeZ)) {
        throw std::invalid_argument("eyeZ must be finite");
    }
    if (!fog.enabled) {
        return StockLinearFogSample{1.f, 0.f};
    }
    if (eyeZ <= fog.start) {
        return StockLinearFogSample{1.f, 0.f};
    }
    if (eyeZ >= fog.end) {
        return StockLinearFogSample{0.f, 1.f};
    }
    const double z = static_cast<double>(eyeZ);
    const double s = static_cast<double>(fog.start);
    const double e = static_cast<double>(fog.end);
    const double span = e - s;
    const double vis = (e - z) / span;
    const double blend = (z - s) / span;
    const float visF = (vis <= 0.0) ? 0.f : ((vis >= 1.0) ? 1.f : static_cast<float>(vis));
    const float blendF = (blend <= 0.0) ? 0.f : ((blend >= 1.0) ? 1.f : static_cast<float>(blend));
    return StockLinearFogSample{visF, blendF};
}

} // namespace pp
