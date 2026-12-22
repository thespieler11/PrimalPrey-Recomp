#pragma once

#include "core/scene.hpp"
#include "core/sss.hpp"
#include "core/stock_fog.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace pp::visuals {

// Weather, Sky, Time-of-Day, and Material-Tag visual state for Primal Prey 1.0.0.1.
//
// Evidence citations (image base 0x00400000, SHA-256 4FE6AEB8...B6278):
//   - 0x005F66A0: "exec Weather.sss" script loader
//   - 0x005EE910..0x005EE930, 0x005EEB6C..0x005EEB98, 0x005F0684..0x005F06A4:
//       console/game wind cvars "game_wind_dir", "game_wind_mph", "game_wind_mps"
//   - 0x005EEE04: "cl_showwind" debug cvar
//   - 0x005FE630: "Hunt_Init2::Celestial Skybox Objects..."
//   - 0x005FE698: "Hunt_Init2::Cloud Planes..."
//   - 0x005FF898: CArray<SD3D6CloudPlane> RTTI
//   - 0x005FEC8C..0x005FECB3: 5 skybox face suffixes (_front, _left, _back, _right, _top)
//       (reused from pp::kStockSkyboxFaceSuffixes in core/stock_fog.hpp)
//   - 0x004F98C3: 0x006497DA fallback clear/background RGB (100, 151, 218)
//       (reused from pp::kStockFallbackClearColorRgb in core/stock_fog.hpp)
//   - 0x004803DB: HuntSetup default TOD fog/sky gate = 2 (pp::kStockConfigDefaultTodGate)
//   - 0x004F587C..0x004F58B9: default Cluster 5 FOGCOLOR RGB scale = 1.0f
//   - 0x005C5240: f64 21600.0 (6h * 3600s sunrise offset, xref 0x0050C588)
//   - 0x005C5238: f64 4.6296296e-05 (1.0 / 21600.0, xref 0x0050C594, 0x0050C5D4)
//   - 0x005C4928: f64 1609.344 (meters per mile, SWeather::vtable[1] xref 0x004D7DDC)
//   - 0x005C4930: f64 3600.0 (seconds per hour, SWeather::vtable[1] xref 0x004D7DD6)
//   - 0x005C1B88: f64 0.4 (SWeather::CheckSpecial threshold, xref 0x004D6F7C)
//   - 0x005C1F9C: f32 4.0 (SWeatherElement::vtable[24] scale, xref 0x004D98CD)
//   - 0x005C49D0: f64 1000.0 (SWeatherElement::vtable[24] xref 0x004D9CCA)
//   - 0x006021B4: "Load Celestial Object(%d): Type %d; Time %d; File %s"
//   - Corpus scripts: weather.sss, todite.sss, alpha.sss, bark.sss, branches.sss, no_fog.sss

inline constexpr double kStockWeatherMilesToMeters = 1609.344; // 0x005C4928 (SWeather::vtable[1])
inline constexpr double kStockWeatherSecondsPerHour = 3600.0;  // 0x005C4930 (SWeather::vtable[1])
inline constexpr double kStockWeatherCheckSpecialThreshold = 0.4; // 0x005C1B88 (SWeather::CheckSpecial)
inline constexpr float kStockWeatherElementMinScale = 4.0f;    // 0x005C1F9C (SWeatherElement::vtable[24])
inline constexpr float kMphToMps = static_cast<float>(kStockWeatherMilesToMeters / kStockWeatherSecondsPerHour); // exact 0.44704 m/s
inline constexpr float kDegToRadF = 0.017453292519943295f;
inline constexpr float kPiF = 3.14159265358979323846f;
inline constexpr float kTwoPiF = 6.28318530717958647692f;
inline constexpr double kStockTodQuarterDaySeconds = 21600.0; // 0x005C5240 (xref 0x0050C588)
inline constexpr double kStockTodInvQuarterDaySeconds = 1.0 / 21600.0; // 0x005C5238 (xref 0x0050C594)
inline constexpr double kStockWeatherMsScale = 1000.0; // 0x005C49D0 (SWeatherElement::vtable[24])

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

namespace detail {

inline std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

inline std::string valueToString(const sss::Value& v) {
    if (const auto* s = std::get_if<std::string>(&v)) {
        return *s;
    }
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return std::to_string(*i);
    }
    if (const auto* d = std::get_if<double>(&v)) {
        std::ostringstream oss;
        oss << *d;
        return oss.str();
    }
    if (const auto* b = std::get_if<bool>(&v)) {
        return *b ? "1" : "0";
    }
    if (const auto* cp = std::get_if<sss::ColonPair>(&v)) {
        return std::to_string(cp->first) + ":" + std::to_string(cp->second);
    }
    return {};
}

inline double valueToDouble(const sss::Value& v, double fallback = 0.0) noexcept {
    if (const auto* d = std::get_if<double>(&v)) {
        return std::isfinite(*d) ? *d : fallback;
    }
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return static_cast<double>(*i);
    }
    if (const auto* b = std::get_if<bool>(&v)) {
        return *b ? 1.0 : 0.0;
    }
    if (const auto* s = std::get_if<std::string>(&v)) {
        char* end = nullptr;
        const double parsed = std::strtod(s->c_str(), &end);
        if (end && end != s->c_str() && std::isfinite(parsed)) {
            return parsed;
        }
    }
    return fallback;
}

inline float valueToFloat(const sss::Value& v, float fallback = 0.0f) noexcept {
    const double d = valueToDouble(v, static_cast<double>(fallback));
    constexpr double kMaxFloat = static_cast<double>(std::numeric_limits<float>::max());
    if (!std::isfinite(d) || std::abs(d) > kMaxFloat) {
        return fallback;
    }
    const float out = static_cast<float>(d);
    return std::isfinite(out) ? out : fallback;
}

inline std::int32_t valueToInt32(const sss::Value& v, std::int32_t fallback = 0) noexcept {
    constexpr std::int64_t kMinI32 = static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min());
    constexpr std::int64_t kMaxI32 = static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max());
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return static_cast<std::int32_t>(std::clamp(*i, kMinI32, kMaxI32));
    }
    if (const auto* d = std::get_if<double>(&v)) {
        if (!std::isfinite(*d)) {
            return fallback;
        }
        const double rounded = std::round(*d);
        if (rounded <= static_cast<double>(kMinI32)) {
            return std::numeric_limits<std::int32_t>::min();
        }
        if (rounded >= static_cast<double>(kMaxI32)) {
            return std::numeric_limits<std::int32_t>::max();
        }
        return static_cast<std::int32_t>(rounded);
    }
    if (const auto* b = std::get_if<bool>(&v)) {
        return *b ? 1 : 0;
    }
    if (const auto* s = std::get_if<std::string>(&v)) {
        char* end = nullptr;
        const long long parsed = std::strtoll(s->c_str(), &end, 10);
        if (end && end != s->c_str()) {
            return static_cast<std::int32_t>(std::clamp<long long>(parsed, kMinI32, kMaxI32));
        }
    }
    return fallback;
}

inline std::array<std::uint8_t, 3> parseRgbCsv(std::string_view csv,
                                               std::array<std::uint8_t, 3> fallback = {0, 0, 0}) noexcept {
    std::array<std::uint8_t, 3> out = fallback;
    std::size_t pos = 0;
    for (std::size_t ch = 0; ch < 3 && pos <= csv.size(); ++ch) {
        const std::size_t comma = csv.find(',', pos);
        const std::string_view part = (comma == std::string_view::npos)
            ? csv.substr(pos)
            : csv.substr(pos, comma - pos);
        std::string tmp(part);
        char* end = nullptr;
        const long val = std::strtol(tmp.c_str(), &end, 10);
        if (end && end != tmp.c_str()) {
            out[ch] = static_cast<std::uint8_t>(std::clamp<long>(val, 0, 255));
        }
        if (comma == std::string_view::npos) {
            break;
        }
        pos = comma + 1;
    }
    return out;
}

inline bool parseYesNoToken(std::string_view raw, bool fallback) noexcept {
    const std::string low = toLowerAscii(raw);
    if (low == "yes" || low == "1" || low == "true" || low == "enable" || low == "t" || low == "y") {
        return true;
    }
    if (low == "no" || low == "0" || low == "false" || low == "disable" || low == "f" || low == "n") {
        return false;
    }
    return fallback;
}

inline std::string stripInheritanceBase(std::string_view objName, std::string_view* outBase = nullptr) {
    const std::size_t colon = objName.find(':');
    if (colon == std::string_view::npos) {
        if (outBase) {
            outBase->remove_prefix(outBase->size());
        }
        return std::string(objName);
    }
    if (outBase) {
        *outBase = objName.substr(colon + 1);
    }
    return std::string(objName.substr(0, colon));
}

} // namespace detail

// ---------------------------------------------------------------------------
// 1. Wind State (game_wind_dir / game_wind_mph / game_wind_mps)
// ---------------------------------------------------------------------------

struct WindState {
    float directionDeg = 0.0f; // Meteorological heading in degrees [0, 360)
    float speedMph = 0.0f;     // game_wind_mph
    float speedMps = 0.0f;     // game_wind_mps (= speedMph * 0.44704)

    [[nodiscard]] static float wrapDirectionDeg(float dirDeg) noexcept {
        if (!std::isfinite(dirDeg)) {
            return 0.0f;
        }
        double wrapped = std::fmod(static_cast<double>(dirDeg), 360.0);
        if (wrapped < 0.0) {
            wrapped += 360.0;
        }
        float out = static_cast<float>(wrapped);
        if (!std::isfinite(out) || out < 0.0f || out >= 360.0f) {
            out = 0.0f;
        }
        return out;
    }

    void setFromMph(float dirDeg, float mph) noexcept {
        directionDeg = wrapDirectionDeg(dirDeg);
        speedMph = (std::isfinite(mph) && mph > 0.0f) ? mph : 0.0f;
        constexpr double kMphToMpsD = kStockWeatherMilesToMeters / kStockWeatherSecondsPerHour;
        const double mps = static_cast<double>(speedMph) * kMphToMpsD;
        speedMps = (std::isfinite(mps) && mps <= static_cast<double>(std::numeric_limits<float>::max()))
            ? static_cast<float>(mps)
            : std::numeric_limits<float>::max();
    }

    void setFromMps(float dirDeg, float mps) noexcept {
        directionDeg = wrapDirectionDeg(dirDeg);
        speedMps = (std::isfinite(mps) && mps > 0.0f) ? mps : 0.0f;
        constexpr double kMphToMpsD = kStockWeatherMilesToMeters / kStockWeatherSecondsPerHour;
        const double mph = static_cast<double>(speedMps) / kMphToMpsD;
        speedMph = (std::isfinite(mph) && mph <= static_cast<double>(std::numeric_limits<float>::max()))
            ? static_cast<float>(mph)
            : std::numeric_limits<float>::max();
    }

    [[nodiscard]] WindState sanitized() const noexcept {
        WindState out = *this;
        out.directionDeg = wrapDirectionDeg(out.directionDeg);
        if (!std::isfinite(out.speedMph) || out.speedMph < 0.0f) {
            out.speedMph = 0.0f;
        }
        if (!std::isfinite(out.speedMps) || out.speedMps < 0.0f) {
            out.speedMps = 0.0f;
        }
        return out;
    }

    // Horizontal wind velocity (x, z) in meters/second.
    std::array<float, 2> velocityXZ() const noexcept {
        if (!std::isfinite(directionDeg) || !std::isfinite(speedMps)) {
            return {0.0f, 0.0f};
        }
        constexpr double kDegToRadD = 3.14159265358979323846 / 180.0;
        const double rad = static_cast<double>(wrapDirectionDeg(directionDeg)) * kDegToRadD;
        const double vx = std::sin(rad) * static_cast<double>(speedMps);
        const double vz = std::cos(rad) * static_cast<double>(speedMps);
        return {
            std::isfinite(vx) ? static_cast<float>(vx) : 0.0f,
            std::isfinite(vz) ? static_cast<float>(vz) : 0.0f,
        };
    }
};

// ---------------------------------------------------------------------------
// 2. Weather Script (weather.sss) Profile & Deterministic Simulation State
// ---------------------------------------------------------------------------

struct ThunderCue {
    float minPrecip = 0.0f; // [0..1]
    float maxPrecip = 1.0f; // [0..1]
    std::string soundKey;   // e.g. "Weather:thunder01"
};

struct WeatherElementSpec {
    std::string name;
    std::string baseName;
    std::int32_t minElements = 0;
    std::int32_t maxElements = 0;
    std::int32_t minAddRate = 0;
    float dragFactor = 0.0f;
    float fallRate = 0.0f;
    float dropRange = 0.0f;
    std::string loopSound;
    std::int32_t loopMinVolume = -10000; // DirectSound hundredths of dB at 0 elements
    std::string mapTagName = "MapAllow????";
    bool hasThunder = false;
    bool isWet = false;
    std::string voiceClass = "elementname";
    float boxSize = 32.0f; // meters around camera
    std::string texture;
    float textureScale = 1.0f;
    bool isSprite = true;
    float minLength = 0.0f;
    float maxLength = 1.0f;
    std::array<std::uint8_t, 3> lineHeadRgb{0, 0, 0};
    std::uint8_t lineHeadTint = 255;
    std::array<std::uint8_t, 3> lineTailRgb{0, 0, 0};
    std::uint8_t lineTailTint = 255;
    std::int32_t intensityRange = 0;
};

struct WeatherProfile {
    std::vector<ThunderCue> thunderCues;
    std::vector<std::string> lightningModels;
    std::vector<std::string> activeElements;
    std::vector<WeatherElementSpec> elements;

    const WeatherElementSpec* findElement(std::string_view name) const noexcept {
        const std::string want = detail::toLowerAscii(name);
        for (const auto& elem : elements) {
            if (detail::toLowerAscii(elem.name) == want) {
                return &elem;
            }
        }
        return nullptr;
    }

    // Matches WeatherElement::MapTagName (e.g. "MapAllowRain", "MapAllowSnow" in weather.sss).
    const WeatherElementSpec* findElementByMapTag(std::string_view mapTagName) const noexcept {
        if (mapTagName.empty()) {
            return nullptr;
        }
        const std::string want = detail::toLowerAscii(mapTagName);
        for (const auto& elem : elements) {
            if (!elem.mapTagName.empty() && detail::toLowerAscii(elem.mapTagName) == want) {
                return &elem;
            }
        }
        return nullptr;
    }
};

// Zone weather permission flags derived from stock MapAllowRain / MapAllowSnow tags
// referenced by weather.sss WeatherElement::MapTagName.
struct ZoneWeatherFlags {
    bool allowRain = false;
    bool allowSnow = false;
    std::vector<std::string> matchedTags;
};

namespace detail {

inline bool parseZoneAllowTagValue(std::string_view text, std::size_t tagEnd) noexcept {
    // Advance past horizontal whitespace and optional '=' or ':' separator.
    std::size_t pos = tagEnd;
    while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '=' || text[pos] == ':')) {
        ++pos;
    }
    if (pos >= text.size() || text[pos] == '\r' || text[pos] == '\n' || text[pos] == '\0') {
        return true; // bare tag implies allowed
    }
    if (text[pos] == '"') {
        ++pos;
    }
    std::size_t end = pos;
    while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '-')) {
        ++end;
    }
    if (end == pos) {
        return true;
    }
    const std::string tok = toLowerAscii(text.substr(pos, end - pos));
    if (tok == "0" || tok == "no" || tok == "false" || tok == "off") {
        return false;
    }
    return true;
}

inline bool findZoneAllowTag(std::string_view zoneTextOrBytes,
                             std::string_view tagName,
                             bool& outAllowed) {
    const std::string hay = toLowerAscii(zoneTextOrBytes);
    const std::string needle = toLowerAscii(tagName);
    std::size_t pos = hay.find(needle);
    while (pos != std::string::npos) {
        const std::size_t end = pos + needle.size();
        const bool leftOk = (pos == 0) || !std::isalnum(static_cast<unsigned char>(hay[pos - 1]));
        const bool rightOk = (end == hay.size()) || !std::isalnum(static_cast<unsigned char>(hay[end]));
        if (leftOk && rightOk) {
            outAllowed = parseZoneAllowTagValue(zoneTextOrBytes, end);
            return true;
        }
        pos = hay.find(needle, pos + 1);
    }
    return false;
}

} // namespace detail

inline ZoneWeatherFlags parseZoneWeatherFlags(std::string_view zoneTextOrBytes) {
    ZoneWeatherFlags flags{};
    bool allowed = false;
    if (detail::findZoneAllowTag(zoneTextOrBytes, "MapAllowRain", allowed)) {
        flags.allowRain = allowed;
        flags.matchedTags.emplace_back("MapAllowRain");
    }
    if (detail::findZoneAllowTag(zoneTextOrBytes, "MapAllowSnow", allowed)) {
        flags.allowSnow = allowed;
        flags.matchedTags.emplace_back("MapAllowSnow");
    }
    return flags;
}

// Selects the WeatherElementSpec permitted by a zone's MapAllow* flags.
// Honors WeatherProfile::activeElements first when allowed; otherwise falls back to
// WeatherProfile::findElementByMapTag("MapAllowRain" / "MapAllowSnow").
inline const WeatherElementSpec* selectWeatherElementForZone(const WeatherProfile& profile,
                                                             const ZoneWeatherFlags& flags,
                                                             bool preferSnow = false) noexcept {
    auto isAllowed = [&flags](const WeatherElementSpec& elem) noexcept {
        const std::string tag = detail::toLowerAscii(elem.mapTagName);
        if (tag == "mapallowrain") {
            return flags.allowRain;
        }
        if (tag == "mapallowsnow") {
            return flags.allowSnow;
        }
        return false;
    };

    const WeatherElementSpec* snowElem = flags.allowSnow ? profile.findElementByMapTag("MapAllowSnow") : nullptr;
    const WeatherElementSpec* rainElem = flags.allowRain ? profile.findElementByMapTag("MapAllowRain") : nullptr;
    if (preferSnow && snowElem) {
        return snowElem;
    }
    if (!preferSnow && rainElem) {
        return rainElem;
    }

    for (const auto& name : profile.activeElements) {
        if (const WeatherElementSpec* elem = profile.findElement(name)) {
            if (isAllowed(*elem)) {
                return elem;
            }
        }
    }
    return snowElem ? snowElem : rainElem;
}

inline std::optional<ThunderCue> parseThunderCue(std::string_view spec) {
    // Format from weather.sss: "0.0:1.0:[Weather:thunder01]"
    const std::size_t firstColon = spec.find(':');
    if (firstColon == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t secondColon = spec.find(':', firstColon + 1);
    if (secondColon == std::string_view::npos) {
        return std::nullopt;
    }
    std::string minStr(spec.substr(0, firstColon));
    std::string maxStr(spec.substr(firstColon + 1, secondColon - firstColon - 1));
    std::string_view soundPart = spec.substr(secondColon + 1);
    if (soundPart.size() >= 2 && soundPart.front() == '[' && soundPart.back() == ']') {
        soundPart = soundPart.substr(1, soundPart.size() - 2);
    }
    char* minEnd = nullptr;
    char* maxEnd = nullptr;
    const double minD = std::strtod(minStr.c_str(), &minEnd);
    const double maxD = std::strtod(maxStr.c_str(), &maxEnd);
    if (!minEnd || minEnd == minStr.c_str() || !std::isfinite(minD) ||
        !maxEnd || maxEnd == maxStr.c_str() || !std::isfinite(maxD)) {
        return std::nullopt;
    }
    ThunderCue cue{};
    cue.minPrecip = static_cast<float>(std::clamp(minD, 0.0, 1.0));
    cue.maxPrecip = static_cast<float>(std::clamp(maxD, 0.0, 1.0));
    if (cue.maxPrecip < cue.minPrecip) {
        std::swap(cue.minPrecip, cue.maxPrecip);
    }
    cue.soundKey = std::string(soundPart);
    return cue;
}

inline void applyWeatherField(WeatherElementSpec& elem, const sss::Field& field) {
    const std::string key = detail::toLowerAscii(field.key);
    if (key == "minelements") {
        elem.minElements = detail::valueToInt32(field.value, elem.minElements);
    } else if (key == "maxelements") {
        elem.maxElements = detail::valueToInt32(field.value, elem.maxElements);
    } else if (key == "minaddrate") {
        elem.minAddRate = detail::valueToInt32(field.value, elem.minAddRate);
    } else if (key == "dragfactor") {
        elem.dragFactor = detail::valueToFloat(field.value, elem.dragFactor);
    } else if (key == "fallrate") {
        elem.fallRate = detail::valueToFloat(field.value, elem.fallRate);
    } else if (key == "droprange") {
        elem.dropRange = detail::valueToFloat(field.value, elem.dropRange);
    } else if (key == "loopsound") {
        elem.loopSound = detail::valueToString(field.value);
    } else if (key == "loopminvolume") {
        elem.loopMinVolume = detail::valueToInt32(field.value, elem.loopMinVolume);
    } else if (key == "maptagname") {
        elem.mapTagName = detail::valueToString(field.value);
    } else if (key == "hasthunder") {
        elem.hasThunder = detail::valueToInt32(field.value, elem.hasThunder ? 1 : 0) != 0;
    } else if (key == "iswet") {
        elem.isWet = detail::valueToInt32(field.value, elem.isWet ? 1 : 0) != 0;
    } else if (key == "voiceclass") {
        elem.voiceClass = detail::valueToString(field.value);
    } else if (key == "boxsize") {
        elem.boxSize = detail::valueToFloat(field.value, elem.boxSize);
    } else if (key == "texture") {
        elem.texture = detail::valueToString(field.value);
    } else if (key == "texturescale") {
        elem.textureScale = detail::valueToFloat(field.value, elem.textureScale);
    } else if (key == "issprite") {
        elem.isSprite = detail::valueToInt32(field.value, elem.isSprite ? 1 : 0) != 0;
    } else if (key == "minlength") {
        elem.minLength = detail::valueToFloat(field.value, elem.minLength);
    } else if (key == "maxlength") {
        elem.maxLength = detail::valueToFloat(field.value, elem.maxLength);
    } else if (key == "linehead") {
        elem.lineHeadRgb = detail::parseRgbCsv(detail::valueToString(field.value), elem.lineHeadRgb);
    } else if (key == "lineheadtint") {
        elem.lineHeadTint = static_cast<std::uint8_t>(
            std::clamp(detail::valueToInt32(field.value, elem.lineHeadTint), 0, 255));
    } else if (key == "linetail") {
        elem.lineTailRgb = detail::parseRgbCsv(detail::valueToString(field.value), elem.lineTailRgb);
    } else if (key == "linetailtint") {
        elem.lineTailTint = static_cast<std::uint8_t>(
            std::clamp(detail::valueToInt32(field.value, elem.lineTailTint), 0, 255));
    } else if (key == "intensityrange") {
        elem.intensityRange = detail::valueToInt32(field.value, elem.intensityRange);
    }
}

inline WeatherProfile parseWeatherSss(std::string_view text) {
    const sss::Document doc = sss::parse(text);
    WeatherProfile profile{};

    for (const auto& obj : doc.objects()) {
        std::string_view baseView{};
        const std::string name = detail::stripInheritanceBase(obj.name, &baseView);
        const std::string lowName = detail::toLowerAscii(name);

        if (lowName == "weather") {
            for (const auto& field : obj.fields) {
                const std::string key = detail::toLowerAscii(field.key);
                const std::string val = detail::valueToString(field.value);
                if (key.rfind("thunder", 0) == 0) {
                    if (auto cue = parseThunderCue(val)) {
                        profile.thunderCues.push_back(*cue);
                    }
                } else if (key.rfind("lightning", 0) == 0) {
                    if (!val.empty()) {
                        profile.lightningModels.push_back(val);
                    }
                } else if (key.rfind("element", 0) == 0) {
                    if (!val.empty()) {
                        profile.activeElements.push_back(val);
                    }
                }
            }
            continue;
        }

        WeatherElementSpec spec{};
        spec.name = name;
        spec.baseName = std::string(baseView);
        if (!spec.baseName.empty()) {
            if (const WeatherElementSpec* parent = profile.findElement(spec.baseName)) {
                spec = *parent;
                spec.name = name;
                spec.baseName = std::string(baseView);
            }
        }
        for (const auto& field : obj.fields) {
            applyWeatherField(spec, field);
        }
        profile.elements.push_back(std::move(spec));
    }

    return profile;
}

struct WeatherSimulationState {
    float precipitation = 0.0f;         // [0..1]
    std::int32_t activeParticles = 0;   // interpolated between 0 and MaxElements
    std::int32_t loopVolumeDb100 = -10000; // DirectSound hundredths of dB (0 = full volume)
    float lightningFlash = 0.0f;        // [0..1] instantaneous flash brightness
    float thunderCooldownSec = 0.0f;    // seconds until next thunder cue may trigger
    bool wetSurface = false;
    WindState wind{};
    std::array<float, 2> particleDriftXZ{0.0f, 0.0f}; // accumulated wind drift offset (m)
    float elapsedSec = 0.0f;
};

// PLACEHOLDER: pending original binary parity (lightning decay rate and thunder cadence).
inline constexpr float kPlaceholderLightningDecayPerSec = 3.5f;
inline constexpr float kPlaceholderThunderCooldownSec = 8.0f;

inline void triggerLightningFlash(WeatherSimulationState& state,
                                  float intensity = 1.0f,
                                  float cooldownSec = kPlaceholderThunderCooldownSec) noexcept {
    state.lightningFlash = std::isfinite(intensity) ? std::clamp(intensity, 0.0f, 1.0f) : 0.0f;
    state.thunderCooldownSec = (std::isfinite(cooldownSec) && cooldownSec > 0.0f) ? cooldownSec : 0.0f;
}

inline std::vector<const ThunderCue*> eligibleThunderCues(const WeatherProfile& profile,
                                                          float precipitation) {
    std::vector<const ThunderCue*> out;
    const float p = std::isfinite(precipitation) ? std::clamp(precipitation, 0.0f, 1.0f) : 0.0f;
    for (const auto& cue : profile.thunderCues) {
        if (p >= cue.minPrecip && p <= cue.maxPrecip) {
            out.push_back(&cue);
        }
    }
    return out;
}

inline void stepWeatherState(WeatherSimulationState& state,
                             const WeatherElementSpec* activeSpec,
                             float dtSec) noexcept {
    const float dt = (std::isfinite(dtSec) && dtSec > 0.0f) ? dtSec : 0.0f;
    if (!std::isfinite(state.elapsedSec) || state.elapsedSec < 0.0f) {
        state.elapsedSec = 0.0f;
    }
    const double nextElapsed = static_cast<double>(state.elapsedSec) + static_cast<double>(dt);
    constexpr double kMaxFloatD = static_cast<double>(std::numeric_limits<float>::max());
    state.elapsedSec = (std::isfinite(nextElapsed) && nextElapsed <= kMaxFloatD)
        ? static_cast<float>(nextElapsed)
        : std::numeric_limits<float>::max();
    state.precipitation = std::isfinite(state.precipitation)
        ? std::clamp(state.precipitation, 0.0f, 1.0f)
        : 0.0f;

    if (!std::isfinite(state.lightningFlash)) {
        state.lightningFlash = 0.0f;
    } else if (state.lightningFlash > 0.0f) {
        const double nextFlash = static_cast<double>(state.lightningFlash) -
            static_cast<double>(kPlaceholderLightningDecayPerSec) * static_cast<double>(dt);
        state.lightningFlash =
            (std::isfinite(nextFlash) && nextFlash > 0.0) ? static_cast<float>(nextFlash) : 0.0f;
    }
    if (!std::isfinite(state.thunderCooldownSec)) {
        state.thunderCooldownSec = 0.0f;
    } else if (state.thunderCooldownSec > 0.0f) {
        const double nextCooldown =
            static_cast<double>(state.thunderCooldownSec) - static_cast<double>(dt);
        state.thunderCooldownSec =
            (std::isfinite(nextCooldown) && nextCooldown > 0.0)
                ? static_cast<float>(nextCooldown)
                : 0.0f;
    }

    if (!activeSpec) {
        state.activeParticles = 0;
        state.loopVolumeDb100 = -10000;
        state.wetSurface = false;
        return;
    }

    if (state.precipitation <= 0.0f) {
        state.activeParticles = 0;
        state.loopVolumeDb100 = activeSpec->loopMinVolume;
        state.wetSurface = false;
    } else {
        const std::int32_t minElems = std::max(0, activeSpec->minElements);
        const std::int32_t maxElems = std::max(0, activeSpec->maxElements);
        const double span = static_cast<double>(std::max(0, maxElems - minElems));
        const double rawTarget = static_cast<double>(minElems) + span * static_cast<double>(state.precipitation);
        const std::int32_t target = static_cast<std::int32_t>(std::lround(std::clamp(
            rawTarget, 0.0, static_cast<double>(maxElems))));
        if (activeSpec->minAddRate > 0 && dt > 0.0f) {
            const double rawStep = static_cast<double>(activeSpec->minAddRate) * static_cast<double>(dt);
            const std::int64_t maxStep = std::isfinite(rawStep)
                ? static_cast<std::int64_t>(std::lround(std::clamp(
                      rawStep, 1.0, static_cast<double>(std::numeric_limits<std::int32_t>::max()))))
                : static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max());
            const std::int64_t cur = static_cast<std::int64_t>(state.activeParticles);
            const std::int64_t tgt = static_cast<std::int64_t>(target);
            if (cur < tgt) {
                state.activeParticles = static_cast<std::int32_t>(std::min(tgt, cur + maxStep));
            } else if (cur > tgt) {
                state.activeParticles = static_cast<std::int32_t>(std::max(tgt, cur - maxStep));
            }
        } else {
            state.activeParticles = target;
        }
        state.activeParticles = std::clamp(state.activeParticles, 0, maxElems);

        const double frac = (maxElems > 0)
            ? std::clamp(static_cast<double>(state.activeParticles) / static_cast<double>(maxElems), 0.0, 1.0)
            : 0.0;
        // Linear interpolation between LoopMinVolume (at 0 elements) and 0 (at max elements).
        const double rawVol = static_cast<double>(activeSpec->loopMinVolume) * (1.0 - frac);
        state.loopVolumeDb100 = static_cast<std::int32_t>(std::lround(std::clamp(
            rawVol,
            static_cast<double>(std::numeric_limits<std::int32_t>::min()),
            static_cast<double>(std::numeric_limits<std::int32_t>::max()))));
        state.wetSurface = activeSpec->isWet;
    }

    // Wind-coupled horizontal drift scaled by dragFactor (promoted to double to
    // avoid intermediate float overflow when large wind speeds are paired with small dt).
    const auto windXZ = state.wind.sanitized().velocityXZ();
    const double dragScaleD = std::isfinite(activeSpec->dragFactor)
        ? std::clamp(1.0 - static_cast<double>(activeSpec->dragFactor), 0.0, 1.0)
        : 0.0;
    const double dX = static_cast<double>(windXZ[0]) * dragScaleD * static_cast<double>(dt);
    const double dZ = static_cast<double>(windXZ[1]) * dragScaleD * static_cast<double>(dt);
    if (!std::isfinite(state.particleDriftXZ[0])) {
        state.particleDriftXZ[0] = 0.0f;
    }
    if (!std::isfinite(state.particleDriftXZ[1])) {
        state.particleDriftXZ[1] = 0.0f;
    }
    const double nextDriftX = static_cast<double>(state.particleDriftXZ[0]) + dX;
    const double nextDriftZ = static_cast<double>(state.particleDriftXZ[1]) + dZ;
    if (std::isfinite(nextDriftX) && std::fabs(nextDriftX) <= kMaxFloatD) {
        state.particleDriftXZ[0] = static_cast<float>(nextDriftX);
    }
    if (std::isfinite(nextDriftZ) && std::fabs(nextDriftZ) <= kMaxFloatD) {
        state.particleDriftXZ[1] = static_cast<float>(nextDriftZ);
    }
}

// Renderer-ready weather particle & lightning descriptor derived directly from
// weather.sss element properties and WeatherSimulationState.
struct WeatherRenderDesc {
    bool active = false;
    bool isSprite = true;
    std::string textureName;
    std::int32_t activeParticles = 0;
    float boxSizeMeters = 32.0f;
    float fallRateMps = 0.0f;
    float dropRange = 0.0f;
    float textureScale = 1.0f;
    float minLengthMeters = 0.0f;
    float maxLengthMeters = 1.0f;
    std::array<std::uint8_t, 3> lineHeadRgb{0, 0, 0};
    std::uint8_t lineHeadTint = 255;
    std::array<std::uint8_t, 3> lineTailRgb{0, 0, 0};
    std::uint8_t lineTailTint = 255;
    std::int32_t intensityRange = 0;
    std::array<float, 2> driftXZ{0.0f, 0.0f};
    std::array<float, 2> windVelocityXZ{0.0f, 0.0f};
    // Horizontal-to-vertical streak slant (windXZ * (1 - dragFactor) / fallRateMps).
    std::array<float, 2> streakSlopeXZ{0.0f, 0.0f};
    bool wetSurface = false;
    float lightningFlash = 0.0f;
    bool lightningActive = false;
    std::string lightningModelName;
};

inline WeatherRenderDesc buildWeatherRenderDesc(const WeatherSimulationState& state,
                                                const WeatherElementSpec* activeSpec,
                                                const WeatherProfile* profile = nullptr) {
    WeatherRenderDesc out{};
    const auto safeFinite = [](float v) noexcept {
        return std::isfinite(v) ? v : 0.0f;
    };
    out.activeParticles = std::max(0, state.activeParticles);
    out.driftXZ = {safeFinite(state.particleDriftXZ[0]), safeFinite(state.particleDriftXZ[1])};
    const auto rawWindXZ = state.wind.sanitized().velocityXZ();
    out.windVelocityXZ = {safeFinite(rawWindXZ[0]), safeFinite(rawWindXZ[1])};
    out.wetSurface = state.wetSurface;
    out.lightningFlash = std::isfinite(state.lightningFlash)
        ? std::clamp(state.lightningFlash, 0.0f, 1.0f)
        : 0.0f;
    out.lightningActive = out.lightningFlash > 0.0f;
    if (profile && !profile->lightningModels.empty()) {
        out.lightningModelName = profile->lightningModels.front();
    }

    if (activeSpec) {
        const auto nonNegFinite = [](float v) noexcept {
            return (std::isfinite(v) && v >= 0.0f) ? v : 0.0f;
        };
        out.isSprite = activeSpec->isSprite;
        out.textureName = activeSpec->texture;
        out.boxSizeMeters = nonNegFinite(activeSpec->boxSize);
        out.fallRateMps = nonNegFinite(activeSpec->fallRate);
        out.dropRange = nonNegFinite(activeSpec->dropRange);
        out.textureScale = nonNegFinite(activeSpec->textureScale);
        out.minLengthMeters = nonNegFinite(activeSpec->minLength);
        out.maxLengthMeters = std::max(out.minLengthMeters, nonNegFinite(activeSpec->maxLength));
        out.lineHeadRgb = activeSpec->lineHeadRgb;
        out.lineHeadTint = activeSpec->lineHeadTint;
        out.lineTailRgb = activeSpec->lineTailRgb;
        out.lineTailTint = activeSpec->lineTailTint;
        out.intensityRange = std::max(0, activeSpec->intensityRange);
        const double dDrag = std::isfinite(activeSpec->dragFactor)
            ? std::clamp(1.0 - static_cast<double>(activeSpec->dragFactor), 0.0, 1.0)
            : 0.0;
        if (out.fallRateMps > 0.0f) {
            constexpr double kMaxFloatD = static_cast<double>(std::numeric_limits<float>::max());
            const double dFall = static_cast<double>(out.fallRateMps);
            const double sx = (static_cast<double>(out.windVelocityXZ[0]) * dDrag) / dFall;
            const double sz = (static_cast<double>(out.windVelocityXZ[1]) * dDrag) / dFall;
            out.streakSlopeXZ[0] = (std::isfinite(sx) && std::fabs(sx) <= kMaxFloatD)
                ? static_cast<float>(sx)
                : 0.0f;
            out.streakSlopeXZ[1] = (std::isfinite(sz) && std::fabs(sz) <= kMaxFloatD)
                ? static_cast<float>(sz)
                : 0.0f;
        }
        out.active = (out.activeParticles > 0);
    }
    return out;
}

// Selects the first eligible thunder cue when cooldown has expired and precipitation
// is active on an element that permits thunder (HasThunder = 1 in weather.sss).
// Deterministic selection uses a caller-provided round-robin / index seed.
inline const ThunderCue* selectEligibleThunderCue(const WeatherProfile& profile,
                                                  const WeatherSimulationState& state,
                                                  const WeatherElementSpec* activeSpec,
                                                  std::size_t cueIndex = 0) noexcept {
    if (!activeSpec || !activeSpec->hasThunder) {
        return nullptr;
    }
    if (state.activeParticles <= 0 ||
        !std::isfinite(state.thunderCooldownSec) ||
        state.thunderCooldownSec > 0.0f) {
        return nullptr;
    }
    const float p = std::isfinite(state.precipitation)
        ? std::clamp(state.precipitation, 0.0f, 1.0f)
        : 0.0f;
    std::size_t eligibleCount = 0;
    for (const auto& cue : profile.thunderCues) {
        if (p >= cue.minPrecip && p <= cue.maxPrecip) {
            ++eligibleCount;
        }
    }
    if (eligibleCount == 0) {
        return nullptr;
    }
    const std::size_t target = cueIndex % eligibleCount;
    std::size_t seen = 0;
    for (const auto& cue : profile.thunderCues) {
        if (p >= cue.minPrecip && p <= cue.maxPrecip) {
            if (seen == target) {
                return &cue;
            }
            ++seen;
        }
    }
    return nullptr;
}

// Deterministic per-particle geometry descriptor emitted from WeatherRenderDesc
// (weather.sss BoxSize, MinLength/MaxLength, TextureScale, LineHead/Tail, IntensityRange).
struct WeatherParticleInstance {
    bool isSprite = true;
    std::array<float, 3> headPos{0.0f, 0.0f, 0.0f}; // world-space position (or sprite center)
    std::array<float, 3> tailPos{0.0f, 0.0f, 0.0f}; // line tail (equals headPos for sprites)
    float lengthMeters = 0.0f;
    float spriteScale = 0.0f;
    std::array<std::uint8_t, 4> headRgba{255, 255, 255, 255};
    std::array<std::uint8_t, 4> tailRgba{255, 255, 255, 255};
};

namespace detail {

inline std::uint32_t weatherHashU32(std::uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

inline float weatherHashUnitFloat(std::uint32_t seed, std::uint32_t index, std::uint32_t salt) noexcept {
    const std::uint32_t h = weatherHashU32(seed ^ (index * 0x9E3779B9u) ^ (salt * 0x85EBCA6Bu));
    return static_cast<float>(
        static_cast<double>(h & 0x00FFFFFFu) / static_cast<double>(0x01000000u));
}

inline double wrapSignedBoxDouble(double value, double boxSize) noexcept {
    if (!std::isfinite(value) || !std::isfinite(boxSize) || boxSize <= 0.0) {
        return 0.0;
    }
    const double halfD = boxSize * 0.5;
    double w = std::fmod(value + halfD, boxSize);
    if (!std::isfinite(w)) {
        return 0.0;
    }
    if (w < 0.0) {
        w += boxSize;
    }
    if (w >= boxSize) {
        w = 0.0;
    }
    return w - halfD;
}

inline float wrapSignedBox(float value, float boxSize) noexcept {
    if (!std::isfinite(value) || !std::isfinite(boxSize) || boxSize <= 0.0f) {
        return 0.0f;
    }
    return static_cast<float>(
        wrapSignedBoxDouble(static_cast<double>(value), static_cast<double>(boxSize)));
}

inline std::uint8_t clampRgbDelta(std::uint8_t base, std::int32_t delta) noexcept {
    return static_cast<std::uint8_t>(std::clamp<std::int32_t>(static_cast<std::int32_t>(base) + delta, 0, 255));
}

} // namespace detail

// Generates a deterministic camera-centered box of active rain streaks or snow
// sprites driven strictly by WeatherRenderDesc fields from weather.sss.
inline std::vector<WeatherParticleInstance> generateWeatherParticleBox(
    const WeatherRenderDesc& desc,
    const std::array<float, 3>& cameraPos = {0.0f, 0.0f, 0.0f},
    std::uint32_t seed = 0x51A7E123u) {
    std::vector<WeatherParticleInstance> out;
    if (!desc.active || desc.activeParticles <= 0 ||
        !std::isfinite(desc.boxSizeMeters) || desc.boxSizeMeters <= 0.0f ||
        !std::isfinite(cameraPos[0]) || !std::isfinite(cameraPos[1]) || !std::isfinite(cameraPos[2])) {
        return out;
    }

    const auto nonNegFinite = [](float v) noexcept {
        return (std::isfinite(v) && v >= 0.0f) ? v : 0.0f;
    };
    const auto safeFinite = [](float v) noexcept {
        return std::isfinite(v) ? v : 0.0f;
    };

    const std::size_t count = static_cast<std::size_t>(desc.activeParticles);
    out.reserve(count);
    const double minLenD = static_cast<double>(nonNegFinite(desc.minLengthMeters));
    const double maxLenD = std::max(minLenD, static_cast<double>(nonNegFinite(desc.maxLengthMeters)));
    const double boxD = static_cast<double>(desc.boxSizeMeters);
    const double rawFallShiftD = static_cast<double>(nonNegFinite(desc.fallRateMps)) *
                                 static_cast<double>(nonNegFinite(desc.dropRange));
    const double fallShiftD = std::isfinite(rawFallShiftD) ? rawFallShiftD : 0.0;
    const double driftXD = static_cast<double>(safeFinite(desc.driftXZ[0]));
    const double driftZD = static_cast<double>(safeFinite(desc.driftXZ[1]));
    const double slopeXD = static_cast<double>(safeFinite(desc.streakSlopeXZ[0]));
    const double slopeZD = static_cast<double>(safeFinite(desc.streakSlopeXZ[1]));
    const float spriteScale = nonNegFinite(desc.textureScale);
    const double camXD = static_cast<double>(cameraPos[0]);
    const double camYD = static_cast<double>(cameraPos[1]);
    const double camZD = static_cast<double>(cameraPos[2]);
    constexpr double kMaxFloatD = static_cast<double>(std::numeric_limits<float>::max());

    for (std::size_t i = 0; i < count; ++i) {
        const auto idx = static_cast<std::uint32_t>(i);
        const double uXD = static_cast<double>(detail::weatherHashUnitFloat(seed, idx, 1u));
        const double uYD = static_cast<double>(detail::weatherHashUnitFloat(seed, idx, 2u));
        const double uZD = static_cast<double>(detail::weatherHashUnitFloat(seed, idx, 3u));
        const double uLenD = static_cast<double>(detail::weatherHashUnitFloat(seed, idx, 4u));
        const double uIntD = static_cast<double>(detail::weatherHashUnitFloat(seed, idx, 5u));

        const double relXD = detail::wrapSignedBoxDouble((uXD - 0.5) * boxD + driftXD, boxD);
        const double relYD =
            detail::wrapSignedBoxDouble((uYD - 0.5) * boxD - fallShiftD * (0.5 + uLenD), boxD);
        const double relZD = detail::wrapSignedBoxDouble((uZD - 0.5) * boxD + driftZD, boxD);

        WeatherParticleInstance inst{};
        inst.isSprite = desc.isSprite;
        const auto safeAddD = [](double a, double b) noexcept {
            constexpr double kLimit = static_cast<double>(std::numeric_limits<float>::max());
            const double sum = a + b;
            return (std::isfinite(sum) && std::fabs(sum) <= kLimit)
                       ? static_cast<float>(sum)
                       : static_cast<float>(a);
        };
        const double headXD = camXD + relXD;
        const double headYD = camYD + relYD;
        const double headZD = camZD + relZD;
        inst.headPos = {
            safeAddD(camXD, relXD),
            safeAddD(camYD, relYD),
            safeAddD(camZD, relZD),
        };

        const std::int32_t range = std::max(0, desc.intensityRange);
        const std::int32_t delta = (range > 0)
            ? static_cast<std::int32_t>(std::lround(std::clamp(
                  (uIntD * 2.0 - 1.0) * static_cast<double>(range),
                  -static_cast<double>(range),
                  static_cast<double>(range))))
            : 0;
        inst.headRgba = {
            detail::clampRgbDelta(desc.lineHeadRgb[0], delta),
            detail::clampRgbDelta(desc.lineHeadRgb[1], delta),
            detail::clampRgbDelta(desc.lineHeadRgb[2], delta),
            desc.lineHeadTint,
        };
        inst.tailRgba = {
            detail::clampRgbDelta(desc.lineTailRgb[0], delta),
            detail::clampRgbDelta(desc.lineTailRgb[1], delta),
            detail::clampRgbDelta(desc.lineTailRgb[2], delta),
            desc.lineTailTint,
        };

        if (desc.isSprite) {
            inst.tailPos = inst.headPos;
            inst.lengthMeters = 0.0f;
            inst.spriteScale = spriteScale;
        } else {
            const double rawLenD = minLenD + (maxLenD - minLenD) * uLenD;
            const double lenD = (std::isfinite(rawLenD) && rawLenD <= kMaxFloatD) ? rawLenD : minLenD;
            inst.lengthMeters = static_cast<float>(lenD);
            inst.spriteScale = 0.0f;
            const double dxD = -slopeXD * lenD;
            const double dzD = -slopeZD * lenD;
            inst.tailPos = {
                std::isfinite(dxD) ? safeAddD(headXD, dxD) : inst.headPos[0],
                safeAddD(headYD, lenD),
                std::isfinite(dzD) ? safeAddD(headZD, dzD) : inst.headPos[2],
            };
        }
        out.push_back(inst);
    }

    return out;
}

// ---------------------------------------------------------------------------
// 3. Skybox (5-face), Cloud Plane & Time-of-Day Lighting State
// ---------------------------------------------------------------------------

struct SkyboxFaceNames {
    std::array<std::string, 5> faces; // _front, _left, _back, _right, _top
};

inline SkyboxFaceNames buildSkyboxFaceNames(std::string_view baseName) {
    SkyboxFaceNames out{};
    for (std::size_t i = 0; i < kStockSkyboxFaceSuffixes.size(); ++i) {
        out.faces[i] = std::string(baseName);
        out.faces[i].append(kStockSkyboxFaceSuffixes[i]);
    }
    return out;
}

struct CloudPlaneState {
    std::string textureName;
    float altitude = 200.0f; // PLACEHOLDER: pending original binary parity
    float uvOffsetU = 0.0f;
    float uvOffsetV = 0.0f;
    float uvScale = 1.0f;
    float windScrollFactor = 0.0025f; // PLACEHOLDER: pending original binary parity

    void step(const WindState& wind, float dtSec) noexcept {
        const float dt = (std::isfinite(dtSec) && dtSec > 0.0f) ? dtSec : 0.0f;
        const float safeScroll = std::isfinite(windScrollFactor) ? windScrollFactor : 0.0f;
        const auto v = wind.velocityXZ();
        const float vx = std::isfinite(v[0]) ? v[0] : 0.0f;
        const float vz = std::isfinite(v[1]) ? v[1] : 0.0f;
        const float baseU = std::isfinite(uvOffsetU) ? uvOffsetU : 0.0f;
        const float baseV = std::isfinite(uvOffsetV) ? uvOffsetV : 0.0f;
        const double nextU = static_cast<double>(baseU) +
            static_cast<double>(vx) * static_cast<double>(safeScroll) * static_cast<double>(dt);
        const double nextV = static_cast<double>(baseV) +
            static_cast<double>(vz) * static_cast<double>(safeScroll) * static_cast<double>(dt);
        double remU = std::isfinite(nextU) ? std::fmod(nextU, 1.0) : 0.0;
        double remV = std::isfinite(nextV) ? std::fmod(nextV, 1.0) : 0.0;
        if (remU < 0.0) {
            remU += 1.0;
        }
        if (remV < 0.0) {
            remV += 1.0;
        }
        uvOffsetU = static_cast<float>(remU);
        uvOffsetV = static_cast<float>(remV);
        if (uvOffsetU >= 1.0f) {
            uvOffsetU = 0.0f;
        }
        if (uvOffsetV >= 1.0f) {
            uvOffsetV = 0.0f;
        }
    }
};

// Parses Missions.sss "timeofday" strings (e.g. "06:30", "12:00", "18:00")
// into minute-of-day [0..1439]. Matches Missions.sss comment:
// "sunrise is at 6:00-6:30 sunset is at 18:00-18:30".
inline std::optional<std::int32_t> parseMissionTimeOfDayMinutes(std::string_view hhmm) noexcept {
    while (!hhmm.empty() && std::isspace(static_cast<unsigned char>(hhmm.front()))) {
        hhmm.remove_prefix(1);
    }
    while (!hhmm.empty() && std::isspace(static_cast<unsigned char>(hhmm.back()))) {
        hhmm.remove_suffix(1);
    }
    const std::size_t colon = hhmm.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 >= hhmm.size()) {
        return std::nullopt;
    }
    const std::string_view hPart = hhmm.substr(0, colon);
    const std::string_view mPart = hhmm.substr(colon + 1);
    for (char c : hPart) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return std::nullopt;
        }
    }
    for (char c : mPart) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return std::nullopt;
        }
    }
    std::int32_t hours = 0;
    std::int32_t mins = 0;
    for (char c : hPart) {
        hours = hours * 10 + (c - '0');
        if (hours > 24) {
            return std::nullopt;
        }
    }
    for (char c : mPart) {
        mins = mins * 10 + (c - '0');
        if (mins >= 60) {
            return std::nullopt;
        }
    }
    if (hours > 23) {
        return std::nullopt;
    }
    return hours * 60 + mins;
}

// Parsed mission time-of-day entry extracted from Missions.sss (e.g. Mission11..MissionN).
struct MissionTodEntry {
    std::string objectName;
    std::string missionName;
    std::string mapName;
    std::string timeOfDayRaw;
    std::int32_t minuteOfDay = 720;
};

// Parses all mission objects carrying a valid "timeofday" HH:MM string from Missions.sss
// via pp::sss::parse and parseMissionTimeOfDayMinutes.
inline std::vector<MissionTodEntry> parseMissionsTodTable(std::string_view missionsSssText) {
    std::vector<MissionTodEntry> out;
    if (missionsSssText.empty()) {
        return out;
    }
    const pp::sss::Document doc = pp::sss::parse(missionsSssText);
    for (const auto& obj : doc.objects()) {
        std::string missionName;
        std::string mapName;
        std::string timeRaw;
        bool hasTime = false;
        for (const auto& field : obj.fields) {
            const std::string key = detail::toLowerAscii(field.key);
            if (key == "name") {
                missionName = detail::valueToString(field.value);
            } else if (key == "mapname") {
                mapName = detail::valueToString(field.value);
            } else if (key == "timeofday") {
                timeRaw = detail::valueToString(field.value);
                hasTime = true;
            }
        }
        if (!hasTime) {
            continue;
        }
        const auto mins = parseMissionTimeOfDayMinutes(timeRaw);
        if (!mins.has_value()) {
            continue;
        }
        MissionTodEntry entry{};
        std::string_view baseView;
        entry.objectName = detail::stripInheritanceBase(obj.name, &baseView);
        entry.missionName = std::move(missionName);
        entry.mapName = std::move(mapName);
        entry.timeOfDayRaw = std::move(timeRaw);
        entry.minuteOfDay = *mins;
        out.push_back(std::move(entry));
    }
    return out;
}

inline const MissionTodEntry* findMissionTodByObjectName(
    const std::vector<MissionTodEntry>& table,
    std::string_view objectName) noexcept {
    const std::string want = detail::toLowerAscii(objectName);
    if (want.empty()) {
        return nullptr;
    }
    for (const auto& entry : table) {
        if (detail::toLowerAscii(entry.objectName) == want) {
            return &entry;
        }
    }
    return nullptr;
}

// Resolves a mission's starting minute-of-day from a parsed Missions.sss table,
// returning fallbackMinute (default 12:00 / 720) when the mission is not found.
inline std::int32_t resolveMissionStartMinuteOfDay(
    const std::vector<MissionTodEntry>& table,
    std::string_view objectName,
    std::int32_t fallbackMinute = 720) noexcept {
    if (const MissionTodEntry* entry = findMissionTodByObjectName(table, objectName)) {
        return entry->minuteOfDay;
    }
    return fallbackMinute;
}

// Celestial sun/moon arc state grounded in:
//   - 0x005FE630: "Hunt_Init2::Celestial Skybox Objects..."
//   - 0x006021B4: "Load Celestial Object(%d): Type %d; Time %d; File %s"
//   - 0x005C5240: kStockTodQuarterDaySeconds = 21600.0 (06:00 sunrise offset)
struct CelestialBodyState {
    std::int32_t minuteOfDay = 720;
    std::int32_t todSeconds = 43200;
    std::array<float, 3> sunDirection{0.0f, 1.0f, 0.0f};
    std::array<float, 3> moonDirection{0.0f, -1.0f, 0.0f};
    float sunElevationRad = kPiF * 0.5f;
    float moonElevationRad = -kPiF * 0.5f;
    float sunAzimuthRad = 0.0f;
    float daylightFactor = 1.0f;
    bool sunVisible = true;
    bool moonVisible = false;
};

inline CelestialBodyState evaluateCelestialArc(std::int32_t minuteOfDay) noexcept {
    CelestialBodyState out{};
    const std::int64_t period = static_cast<std::int64_t>(kStockMinutesPerDay);
    const std::int32_t wrapped = static_cast<std::int32_t>(
        ((static_cast<std::int64_t>(minuteOfDay) % period) + period) % period);
    out.minuteOfDay = wrapped;
    out.todSeconds = wrapped * kStockSecondsPerMinute;

    // Angle relative to 06:00 sunrise (kStockTodQuarterDaySeconds = 21600.0).
    constexpr double kPiD = 3.14159265358979323846;
    constexpr double kTwoPiD = 6.28318530717958647692;
    const double quarterPhase =
        (static_cast<double>(out.todSeconds) - kStockTodQuarterDaySeconds) * kStockTodInvQuarterDaySeconds;
    const double angle = quarterPhase * (kPiD * 0.5);
    const double sinEl = std::clamp(std::sin(angle), -1.0, 1.0);
    const double cosEl = std::cos(angle);
    const double azimuth =
        (static_cast<double>(wrapped) / static_cast<double>(kStockMinutesPerDay)) * kTwoPiD;

    out.sunElevationRad = static_cast<float>(std::asin(sinEl));
    out.moonElevationRad = -out.sunElevationRad;
    out.sunAzimuthRad = static_cast<float>(azimuth);
    out.sunDirection = {
        static_cast<float>(cosEl * std::sin(azimuth)),
        static_cast<float>(sinEl),
        static_cast<float>(cosEl * std::cos(azimuth)),
    };
    out.moonDirection = {-out.sunDirection[0], -out.sunDirection[1], -out.sunDirection[2]};
    out.sunVisible = (sinEl >= -0.05);
    out.moonVisible = (sinEl <= 0.05);
    out.daylightFactor = static_cast<float>(std::clamp((sinEl + 0.12) / 0.62, 0.0, 1.0));
    return out;
}

// Celestial billboard descriptor grounded in:
//   - 0x005FE630: "Hunt_Init2::Celestial Skybox Objects..."
//   - 0x006021B4: "Load Celestial Object(%d): Type %d; Time %d; File %s"
//   - Corpus STX assets: 0170-Moon.stx, 0171-Moon2.stx, 0172-Sun.stx, 0173-Sun2.stx
enum class CelestialObjectType : std::uint8_t {
    Sun = 0,
    Moon = 1,
};

inline constexpr std::array<std::string_view, 2> kStockSunTextureStems{"Sun", "Sun2"};
inline constexpr std::array<std::string_view, 2> kStockMoonTextureStems{"Moon", "Moon2"};

struct CelestialObjectDrawDesc {
    CelestialObjectType type = CelestialObjectType::Sun;
    std::string_view textureStem = "Sun";
    std::array<float, 3> direction{0.0f, 1.0f, 0.0f};
    float elevationRad = kPiF * 0.5f;
    float opacity = 1.0f; // [0..1], faded near horizon and under precipitation
};

// Emits visible sun/moon celestial billboard descriptors for the Sky draw pass.
// PLACEHOLDER: pending original binary parity (exact horizon fade & storm attenuation curves).
inline std::vector<CelestialObjectDrawDesc> buildCelestialObjectDraws(
    const CelestialBodyState& celestial,
    float precipitation = 0.0f) {
    std::vector<CelestialObjectDrawDesc> out;
    out.reserve(2);
    const double precipClamped = std::isfinite(precipitation)
        ? std::clamp(static_cast<double>(precipitation), 0.0, 1.0)
        : 0.0;
    const double weatherFade = 1.0 - 0.70 * precipClamped;

    auto allFinite3 = [](const std::array<float, 3>& v) noexcept {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    };
    auto horizonFade = [](float elevationRad) noexcept -> double {
        // Smooth fade from 0 at -0.05 rad (~-2.9 deg) to 1 at +0.20 rad (~+11.5 deg).
        return std::clamp((static_cast<double>(elevationRad) + 0.05) / 0.25, 0.0, 1.0);
    };

    if (celestial.sunVisible && std::isfinite(celestial.sunElevationRad) &&
        allFinite3(celestial.sunDirection)) {
        const float op = static_cast<float>(
            std::clamp(horizonFade(celestial.sunElevationRad) * weatherFade, 0.0, 1.0));
        if (op > 0.0f) {
            CelestialObjectDrawDesc desc{};
            desc.type = CelestialObjectType::Sun;
            desc.textureStem = kStockSunTextureStems[0];
            desc.direction = celestial.sunDirection;
            desc.elevationRad = celestial.sunElevationRad;
            desc.opacity = op;
            out.push_back(desc);
        }
    }
    if (celestial.moonVisible && std::isfinite(celestial.moonElevationRad) &&
        allFinite3(celestial.moonDirection)) {
        const float op = static_cast<float>(
            std::clamp(horizonFade(celestial.moonElevationRad) * weatherFade, 0.0, 1.0));
        if (op > 0.0f) {
            CelestialObjectDrawDesc desc{};
            desc.type = CelestialObjectType::Moon;
            desc.textureStem = kStockMoonTextureStems[0];
            desc.direction = celestial.moonDirection;
            desc.elevationRad = celestial.moonElevationRad;
            desc.opacity = op;
            out.push_back(desc);
        }
    }
    return out;
}

struct TimeOfDayLighting {
    std::int32_t minuteOfDay = 720; // [0..1439], 720 = 12:00 noon
    std::int32_t todGate = kStockConfigDefaultTodGate; // 0x004803DB
    std::array<float, 3> sunDirection{0.0f, 1.0f, 0.0f};
    std::array<float, 3> sunColor{1.0f, 1.0f, 1.0f};
    std::array<float, 3> ambientColor{0.35f, 0.35f, 0.40f};
    std::array<float, 3> clearColor{
        static_cast<float>(kStockFallbackClearColorRgb[0]) / 255.0f,
        static_cast<float>(kStockFallbackClearColorRgb[1]) / 255.0f,
        static_cast<float>(kStockFallbackClearColorRgb[2]) / 255.0f,
    };
    float sunElevationRad = kPiF * 0.5f;
    float sunAzimuthRad = 0.0f;
};

// PLACEHOLDER: pending original binary parity (exact TOD sun/ambient curve tables from binary).
inline TimeOfDayLighting evaluateTimeOfDayLighting(std::int32_t minuteOfDay,
                                                   const WeatherSimulationState* weather = nullptr,
                                                   std::int32_t todGate = kStockConfigDefaultTodGate) noexcept {
    const CelestialBodyState celestial = evaluateCelestialArc(minuteOfDay);

    TimeOfDayLighting out{};
    out.minuteOfDay = celestial.minuteOfDay;
    out.todGate = todGate;
    out.sunElevationRad = celestial.sunElevationRad;
    out.sunAzimuthRad = celestial.sunAzimuthRad;
    out.sunDirection = celestial.sunDirection;

    const double sinEl = std::sin(static_cast<double>(out.sunElevationRad));
    const double daylight = static_cast<double>(celestial.daylightFactor);
    const double safePrecip = (weather && std::isfinite(weather->precipitation))
        ? std::clamp(static_cast<double>(weather->precipitation), 0.0, 1.0)
        : 0.0;
    const double safeFlash = (weather && std::isfinite(weather->lightningFlash))
        ? std::clamp(static_cast<double>(weather->lightningFlash), 0.0, 1.0)
        : 0.0;
    const double rainDim = 1.0 - 0.35 * safePrecip;
    const double flashBoost = 0.65 * safeFlash;

    const double baseR = static_cast<double>(kStockFallbackClearColorRgb[0]) / 255.0;
    const double baseG = static_cast<double>(kStockFallbackClearColorRgb[1]) / 255.0;
    const double baseB = static_cast<double>(kStockFallbackClearColorRgb[2]) / 255.0;

    out.clearColor = {
        static_cast<float>(std::clamp(baseR * (0.08 + 0.92 * daylight) * rainDim + flashBoost, 0.0, 1.0)),
        static_cast<float>(std::clamp(baseG * (0.10 + 0.90 * daylight) * rainDim + flashBoost, 0.0, 1.0)),
        static_cast<float>(std::clamp(baseB * (0.16 + 0.84 * daylight) * rainDim + flashBoost, 0.0, 1.0)),
    };

    const double warmth = std::clamp(1.0 - std::abs(sinEl) * 1.4, 0.0, 1.0) * daylight;
    out.sunColor = {
        static_cast<float>(std::clamp((0.20 + 0.80 * daylight) * rainDim + flashBoost, 0.0, 1.0)),
        static_cast<float>(std::clamp((0.22 + 0.78 * daylight - 0.18 * warmth) * rainDim + flashBoost, 0.0, 1.0)),
        static_cast<float>(std::clamp((0.30 + 0.70 * daylight - 0.35 * warmth) * rainDim + flashBoost, 0.0, 1.0)),
    };

    out.ambientColor = {
        static_cast<float>(std::clamp((0.12 + 0.28 * daylight) * rainDim + flashBoost * 0.5, 0.0, 1.0)),
        static_cast<float>(std::clamp((0.14 + 0.28 * daylight) * rainDim + flashBoost * 0.5, 0.0, 1.0)),
        static_cast<float>(std::clamp((0.20 + 0.26 * daylight) * rainDim + flashBoost * 0.5, 0.0, 1.0)),
    };

    return out;
}

// Evaluates time-of-day lighting integrated with verified skybox .stx FOG-* tags
// via pp::StockTodFogEvaluation (core/stock_fog.hpp).
// Overrides clear/fog color with the exact evaluated skybox fog RGB when configured,
// and forwards FOG-WaterRGB when present.
inline TimeOfDayLighting evaluateTimeOfDayLightingFromStockFog(
    std::int32_t minuteOfDay,
    const StockTodFogEvaluation& stockFog,
    const WeatherSimulationState* weather = nullptr,
    std::int32_t todGate = kStockConfigDefaultTodGate) noexcept {
    TimeOfDayLighting out = evaluateTimeOfDayLighting(minuteOfDay, weather, todGate);
    if (stockFog.fogConfigured) {
        const double safePrecip = (weather && std::isfinite(weather->precipitation))
            ? std::clamp(static_cast<double>(weather->precipitation), 0.0, 1.0)
            : 0.0;
        const double safeFlash = (weather && std::isfinite(weather->lightningFlash))
            ? std::clamp(static_cast<double>(weather->lightningFlash), 0.0, 1.0)
            : 0.0;
        const double rainDim = 1.0 - 0.35 * safePrecip;
        const double flashBoost = 0.65 * safeFlash;
        out.clearColor = {
            static_cast<float>(std::clamp(static_cast<double>(stockFog.rgb8[0]) / 255.0 * rainDim + flashBoost, 0.0, 1.0)),
            static_cast<float>(std::clamp(static_cast<double>(stockFog.rgb8[1]) / 255.0 * rainDim + flashBoost, 0.0, 1.0)),
            static_cast<float>(std::clamp(static_cast<double>(stockFog.rgb8[2]) / 255.0 * rainDim + flashBoost, 0.0, 1.0)),
        };
    }
    return out;
}

struct SkyboxTodEvaluationResult {
    bool hasStockFog = false;
    StockTodFogEvaluation stockFog{};
    TimeOfDayLighting lighting{};
    std::optional<StockRgb8> waterFogRgb;
};

// Convenience wrapper that evaluates pp::evaluateStockTodFog across loaded skybox
// .stx entries and combines the result with WeatherSimulationState lighting.
inline SkyboxTodEvaluationResult evaluateSkyboxTod(
    const std::vector<StockTodFogEntry>& entries,
    std::int32_t minuteOfDay,
    const WeatherSimulationState* weather = nullptr,
    std::int32_t todGate = kStockConfigDefaultTodGate,
    const StockFogRuntimeMultipliers& multipliers = {{1.0f, 1.0f, 1.0f}, 1.0f},
    StockDistanceUnit outputUnit = StockDistanceUnit::ScaledWorld,
    float worldScale = kStockWorldScale) {
    SkyboxTodEvaluationResult out{};
    std::int32_t wrappedMin = minuteOfDay % kStockMinutesPerDay;
    if (wrappedMin < 0) {
        wrappedMin += kStockMinutesPerDay;
    }
    if (entries.empty()) {
        out.lighting = evaluateTimeOfDayLighting(wrappedMin, weather, todGate);
        return out;
    }
    const std::int32_t todSec = wrappedMin * kStockSecondsPerMinute;
    out.stockFog = evaluateStockTodFog(entries, todSec, multipliers, outputUnit, worldScale);
    out.hasStockFog = out.stockFog.fogConfigured;
    out.waterFogRgb = out.stockFog.primaryWaterRgb;
    out.lighting = evaluateTimeOfDayLightingFromStockFog(wrappedMin, out.stockFog, weather, todGate);
    return out;
}

// Joins parsed zone MapBackground%02d TOD slots with loaded skybox *_top.stx FOG-* data
// by case-insensitive skybox stem (matching e.g. "0074-day_top.stx" or "day_top.stx" to "day.stx").
inline std::vector<StockTodFogEntry> buildStockTodFogEntriesFromSlots(
    const std::vector<StockTodSlotSpec>& slots,
    const std::vector<std::pair<std::string, StockSkyboxFogData>>& skyboxFogByStem) {
    auto normalizeSkyboxStem = [](std::string_view raw) {
        if (raw.size() >= 5u &&
            (raw[0] == 'f' || raw[0] == 'F') &&
            (raw[1] == 'i' || raw[1] == 'I') &&
            (raw[2] == 'l' || raw[2] == 'L') &&
            (raw[3] == 'e' || raw[3] == 'E') &&
            raw[4] == ';') {
            raw.remove_prefix(5u);
        }
        const std::size_t slash = raw.find_last_of("/\\");
        if (slash != std::string_view::npos) {
            raw.remove_prefix(slash + 1u);
        }
        std::string out = detail::toLowerAscii(raw);
        const std::size_t dot = out.find_last_of('.');
        if (dot != std::string::npos) {
            const std::string_view ext(out.data() + dot, out.size() - dot);
            if (ext == ".stx" || ext == ".png" || ext == ".jpg" ||
                ext == ".jpeg" || ext == ".bmp" || ext == ".tga") {
                out.resize(dot);
            }
        }
        return out;
    };
    std::vector<StockTodFogEntry> entries;
    entries.reserve(slots.size());
    for (const auto& slot : slots) {
        const std::string wantStem = normalizeSkyboxStem(slot.skyboxStem);
        const StockSkyboxFogData* matchedFog = nullptr;
        for (const auto& [stem, fog] : skyboxFogByStem) {
            const std::string candidate = normalizeSkyboxStem(stem);
            if (candidate == wantStem) {
                matchedFog = &fog;
                break;
            }
            // Also accept numbered archive exports like "0074-day" matching zone stem "day".
            if (candidate.size() > wantStem.size() + 1 &&
                candidate.compare(candidate.size() - wantStem.size(), wantStem.size(), wantStem) == 0 &&
                candidate[candidate.size() - wantStem.size() - 1] == '-') {
                matchedFog = &fog;
                break;
            }
        }
        if (matchedFog) {
            StockTodFogEntry entry{};
            entry.slot = slot;
            entry.fog = *matchedFog;
            entries.push_back(std::move(entry));
        }
    }
    return entries;
}

// Per-frame combined sky, time-of-day, cloud plane, and weather snapshot
// ready for renderer and water-surface wiring.
struct SkyTodFrame {
    std::int32_t minuteOfDay = 720;
    bool hasStockFog = false;
    StockTodFogEvaluation stockFog{};
    TimeOfDayLighting lighting{};
    CelestialBodyState celestial{};
    std::optional<StockRgb8> waterFogRgb;
    float cloudUvOffsetU = 0.0f;
    float cloudUvOffsetV = 0.0f;
    float cloudAltitude = 0.0f;
    std::int32_t activeParticles = 0;
    std::int32_t weatherLoopVolumeDb100 = -10000;
    float precipitation = 0.0f;
    float lightningFlash = 0.0f;
    bool wetSurface = false;
};

// Coordinates zone MapBackground TOD slots joined with skybox *_top.stx FOG-* tags,
// CloudPlaneState wind scrolling, and WeatherSimulationState into one per-frame update.
struct SkyTodRig {
    std::vector<StockTodFogEntry> entries;
    CloudPlaneState clouds{};
    WeatherSimulationState weather{};
    const WeatherElementSpec* activeWeatherSpec = nullptr;
    std::int32_t todGate = kStockConfigDefaultTodGate;
    StockFogRuntimeMultipliers fogMultipliers{{1.0f, 1.0f, 1.0f}, 1.0f};
    StockDistanceUnit fogOutputUnit = StockDistanceUnit::ScaledWorld;
    float worldScale = kStockWorldScale;
    SkyTodFrame lastFrame{};

    void loadFromZoneSlots(
        const std::vector<StockTodSlotSpec>& slots,
        const std::vector<std::pair<std::string, StockSkyboxFogData>>& skyboxFogByStem) {
        entries = buildStockTodFogEntriesFromSlots(slots, skyboxFogByStem);
    }

    const WeatherElementSpec* selectWeatherFromZone(const WeatherProfile& profile,
                                                    const ZoneWeatherFlags& flags,
                                                    bool preferSnow = false) noexcept {
        activeWeatherSpec = selectWeatherElementForZone(profile, flags, preferSnow);
        return activeWeatherSpec;
    }

    const SkyTodFrame& update(std::int32_t minuteOfDay,
                              float dtSec,
                              const WindState& wind) {
        const WindState safeWind = wind.sanitized();
        weather.wind = safeWind;
        stepWeatherState(weather, activeWeatherSpec, dtSec);
        clouds.step(safeWind, dtSec);

        const SkyboxTodEvaluationResult eval = evaluateSkyboxTod(
            entries,
            minuteOfDay,
            &weather,
            todGate,
            fogMultipliers,
            fogOutputUnit,
            worldScale);

        SkyTodFrame frame{};
        frame.minuteOfDay = eval.lighting.minuteOfDay;
        frame.hasStockFog = eval.hasStockFog;
        frame.stockFog = eval.stockFog;
        frame.lighting = eval.lighting;
        frame.celestial = evaluateCelestialArc(eval.lighting.minuteOfDay);
        frame.waterFogRgb = eval.waterFogRgb;
        frame.cloudUvOffsetU = clouds.uvOffsetU;
        frame.cloudUvOffsetV = clouds.uvOffsetV;
        frame.cloudAltitude = clouds.altitude;
        frame.activeParticles = weather.activeParticles;
        frame.weatherLoopVolumeDb100 = weather.loopVolumeDb100;
        frame.precipitation = weather.precipitation;
        frame.lightningFlash = weather.lightningFlash;
        frame.wetSurface = weather.wetSurface;
        lastFrame = frame;
        return lastFrame;
    }
};

// ---------------------------------------------------------------------------
// 4. Material Tag Script Parser (todite.sss, alpha.sss, bark.sss, branches.sss, no_fog.sss)
// ---------------------------------------------------------------------------

enum class MaterialSortBucket : std::uint8_t {
    Opaque = 0,     // solid opaque draws (e.g. bark, no_fog)
    AlphaTest = 1,  // cutout/foliage draws (e.g. todite, branches)
    AlphaBlend = 2, // translucent draws (e.g. alpha, tsu)
    Overlay = 3,    // depth-disabled additive/multiply HUD/overlay draws
};

struct MaterialSortKey {
    std::uint64_t value = 0;
    MaterialSortBucket bucket = MaterialSortBucket::Opaque;

    bool operator<(const MaterialSortKey& other) const noexcept {
        return value < other.value;
    }
    bool operator==(const MaterialSortKey& other) const noexcept {
        return value == other.value;
    }
};

inline constexpr const char* materialSortBucketName(MaterialSortBucket bucket) noexcept {
    switch (bucket) {
    case MaterialSortBucket::Opaque:
        return "Opaque";
    case MaterialSortBucket::AlphaTest:
        return "AlphaTest";
    case MaterialSortBucket::AlphaBlend:
        return "AlphaBlend";
    case MaterialSortBucket::Overlay:
        return "Overlay";
    }
    return "Opaque";
}

struct VisualMaterialTags {
    std::string sortType = "Opaque";
    bool alphaBlend = false;
    bool alphaTest = false;
    std::uint8_t alphaRef = 0;
    std::string alphaFunc = "Greater";
    std::string srcBlend = "One";
    std::string dstBlend = "Zero";
    bool zWrite = true;
    bool zTest = true;
    std::string cull = "None";
    std::string zFunc = "LessEqual";
    bool fogEnabled = true; // Stock 1.0.0.1 default TXT-RSFog is "Yes" (0x00601300)
    bool lightEnabled = true;
    std::int32_t tsIndex = 0;
    float repeatU = 1.0f;
    float repeatV = 1.0f;
    std::string tsAddress = "Wrap";
    std::int32_t tsMipLevels = 0;
    std::string colorOp = "Modulate";
    std::string colorArg1 = "Texture";
    std::string colorArg2 = "Diffuse";
    std::string alphaOp = "SelectArg1";
    std::string alphaArg1 = "Texture";
    bool genRgbMip0 = false;
    bool lockRgbMip0 = false;
    std::string externRgbMip0;
    std::string externAlphaMip0;
    std::string downFilter;
    std::string upFilter;
    std::string d3dHint;    // TXT-D3DHint (0x00601110)
    std::string tsMagFilt;  // TXT-TSMagFilt (0x00601CB0)

    bool isAdditiveBlend() const noexcept {
        return alphaBlend &&
               detail::toLowerAscii(srcBlend) == "one" &&
               detail::toLowerAscii(dstBlend) == "one";
    }

    bool isMultiplyBlend() const noexcept {
        if (!alphaBlend) {
            return false;
        }
        const std::string src = detail::toLowerAscii(srcBlend);
        const std::string dst = detail::toLowerAscii(dstBlend);
        return (src == "zero" && dst == "srccolor") ||
               (src == "dstcolor" && dst == "srccolor");
    }

    bool isOpaque() const noexcept {
        return !alphaBlend && !alphaTest;
    }

    bool isAlphaTested() const noexcept {
        return alphaTest;
    }

    bool isAlphaSorted() const noexcept {
        return detail::toLowerAscii(sortType) == "alpha" || (alphaBlend && !alphaTest);
    }

    bool usesClampAddress() const noexcept {
        return detail::toLowerAscii(tsAddress) == "clamp";
    }

    bool isTwoSided() const noexcept {
        return detail::toLowerAscii(cull) == "none";
    }

    std::uint8_t blendModeCode() const noexcept {
        if (!alphaBlend) {
            return 0;
        }
        if (isAdditiveBlend()) {
            return 2;
        }
        if (isMultiplyBlend()) {
            return 3;
        }
        const std::string src = detail::toLowerAscii(srcBlend);
        const std::string dst = detail::toLowerAscii(dstBlend);
        if (src == "srcalpha" && dst == "invsrcalpha") {
            return 1;
        }
        return 4;
    }

    std::uint8_t compareFuncCode(std::string_view funcName, std::uint8_t defaultCode) const noexcept {
        const std::string low = detail::toLowerAscii(funcName);
        if (low == "never") {
            return 0;
        }
        if (low == "less") {
            return 1;
        }
        if (low == "equal") {
            return 2;
        }
        if (low == "lessequal") {
            return 3;
        }
        if (low == "greater") {
            return 4;
        }
        if (low == "notequal") {
            return 5;
        }
        if (low == "greaterequal") {
            return 6;
        }
        if (low == "always") {
            return 7;
        }
        return defaultCode;
    }

    std::uint8_t zFuncCode() const noexcept {
        return compareFuncCode(zFunc, 3); // Default LessEqual
    }

    std::uint8_t alphaFuncCode() const noexcept {
        return compareFuncCode(alphaFunc, 4); // Default Greater
    }

    MaterialSortBucket sortBucket() const noexcept {
        if (!zTest && (isAdditiveBlend() || isMultiplyBlend())) {
            return MaterialSortBucket::Overlay;
        }
        if (isAlphaSorted()) {
            return MaterialSortBucket::AlphaBlend;
        }
        if (alphaTest) {
            return MaterialSortBucket::AlphaTest;
        }
        return MaterialSortBucket::Opaque;
    }

    MaterialSortKey computeSortKey(std::uint16_t materialId = 0) const noexcept {
        const MaterialSortBucket bucket = sortBucket();
        const DrawState ds = toDrawState();
        std::uint64_t key = 0;
        key |= (static_cast<std::uint64_t>(bucket) & 0x3ULL) << 62;
        key |= (static_cast<std::uint64_t>(blendModeCode()) & 0x7ULL) << 59;
        key |= (alphaTest ? 1ULL : 0ULL) << 58;
        key |= (alphaBlend ? 1ULL : 0ULL) << 57;
        key |= (static_cast<std::uint64_t>(ds.depth) & 0x3ULL) << 55;
        key |= (static_cast<std::uint64_t>(ds.cull) & 0x3ULL) << 53;
        key |= (static_cast<std::uint64_t>(zFuncCode()) & 0x7ULL) << 50;
        key |= (fogEnabled ? 1ULL : 0ULL) << 49;
        key |= (lightEnabled ? 1ULL : 0ULL) << 48;
        key |= (usesClampAddress() ? 1ULL : 0ULL) << 47;
        key |= (static_cast<std::uint64_t>(alphaRef) & 0xFFULL) << 39;
        const std::uint64_t mipClamped = static_cast<std::uint64_t>(std::clamp(tsMipLevels, 0, 127));
        key |= mipClamped << 32;
        const std::uint64_t tsClamped = static_cast<std::uint64_t>(std::clamp(tsIndex, 0, 65535));
        key |= tsClamped << 16;
        key |= static_cast<std::uint64_t>(materialId);
        return MaterialSortKey{key, bucket};
    }

    DrawState toDrawState() const noexcept {
        DrawState ds{};
        if (alphaTest && alphaBlend) {
            ds.alpha = AlphaMode::AlphaTestAndBlend;
        } else if (alphaTest) {
            ds.alpha = AlphaMode::AlphaTest;
        } else if (alphaBlend) {
            ds.alpha = AlphaMode::AlphaBlend;
        } else {
            ds.alpha = AlphaMode::Opaque;
        }
        ds.alphaReference = static_cast<float>(alphaRef) / 255.0f;

        if (!zTest) {
            ds.depth = DepthMode::Disabled;
        } else if (!zWrite) {
            ds.depth = DepthMode::ReadOnly;
        } else {
            ds.depth = DepthMode::ReadWrite;
        }

        const std::string lowCull = detail::toLowerAscii(cull);
        if (lowCull == "back" || lowCull == "cw") {
            ds.cull = CullMode::Back;
        } else if (lowCull == "front" || lowCull == "ccw") {
            ds.cull = CullMode::Front;
        } else {
            ds.cull = CullMode::None;
        }

        const std::string lowColorOp = detail::toLowerAscii(colorOp);
        if (lowColorOp == "selectarg1") {
            ds.vertexColor = VertexColorMode::Ignore;
        } else if (lowColorOp == "modulate") {
            ds.vertexColor = VertexColorMode::ModulateRgb;
        }

        const AddressMode addr = usesClampAddress() ? AddressMode::Clamp : AddressMode::Wrap;
        ds.addressU = addr;
        ds.addressV = addr;

        const std::string lowMagFilt = detail::toLowerAscii(tsMagFilt);
        if (lowMagFilt == "point" || lowMagFilt == "nearest") {
            ds.filter = FilterMode::Point;
        } else {
            ds.filter = FilterMode::Linear;
        }
        return ds;
    }
};

inline VisualMaterialTags parseMaterialTagsSss(std::string_view text) {
    const sss::Document doc = sss::parse(text);
    VisualMaterialTags tags{};

    for (const auto& obj : doc.objects()) {
        for (const auto& field : obj.fields) {
            const std::string key = detail::toLowerAscii(field.key);
            const std::string val = detail::valueToString(field.value);
            if (key == "txt-sorttype") {
                tags.sortType = val;
            } else if (key == "txt-rsalphablend") {
                tags.alphaBlend = detail::parseYesNoToken(val, tags.alphaBlend);
            } else if (key == "txt-rsalphatest") {
                tags.alphaTest = detail::parseYesNoToken(val, tags.alphaTest);
            } else if (key == "txt-rsalpharef") {
                tags.alphaRef = static_cast<std::uint8_t>(
                    std::clamp(detail::valueToInt32(field.value, tags.alphaRef), 0, 255));
            } else if (key == "txt-rsalphafunc") {
                tags.alphaFunc = val;
            } else if (key == "txt-rssrcblend") {
                tags.srcBlend = val;
            } else if (key == "txt-rsdstblend") {
                tags.dstBlend = val;
            } else if (key == "txt-rszwrite") {
                tags.zWrite = detail::parseYesNoToken(val, tags.zWrite);
            } else if (key == "txt-rsztest") {
                tags.zTest = detail::parseYesNoToken(val, tags.zTest);
            } else if (key == "txt-rszfunc") {
                tags.zFunc = val;
            } else if (key == "txt-rscull") {
                tags.cull = val;
            } else if (key == "txt-rsfog") {
                tags.fogEnabled = detail::parseYesNoToken(val, tags.fogEnabled);
            } else if (key == "txt-light") {
                tags.lightEnabled = detail::parseYesNoToken(val, tags.lightEnabled);
            } else if (key == "txt-tsindex") {
                tags.tsIndex = detail::valueToInt32(field.value, tags.tsIndex);
            } else if (key == "txt-repeatu") {
                tags.repeatU = detail::valueToFloat(field.value, tags.repeatU);
            } else if (key == "txt-repeatv") {
                tags.repeatV = detail::valueToFloat(field.value, tags.repeatV);
            } else if (key == "txt-tsaddress") {
                tags.tsAddress = val;
            } else if (key == "txt-tsmiplevels") {
                tags.tsMipLevels = detail::valueToInt32(field.value, tags.tsMipLevels);
            } else if (key == "txt-tscolorop") {
                tags.colorOp = val;
            } else if (key == "txt-tscolorarg1") {
                tags.colorArg1 = val;
            } else if (key == "txt-tscolorarg2") {
                tags.colorArg2 = val;
            } else if (key == "txt-tsalphaop") {
                tags.alphaOp = val;
            } else if (key == "txt-tsalphaarg1") {
                tags.alphaArg1 = val;
            } else if (key == "genrgbmip-0") {
                tags.genRgbMip0 = detail::parseYesNoToken(val, tags.genRgbMip0);
            } else if (key == "lockrgbmip-0") {
                tags.lockRgbMip0 = detail::parseYesNoToken(val, tags.lockRgbMip0);
            } else if (key == "externrgbmip-0") {
                tags.externRgbMip0 = val;
            } else if (key == "externalphamip-0") {
                tags.externAlphaMip0 = val;
            } else if (key == "downfilter") {
                tags.downFilter = val;
            } else if (key == "upfilter") {
                tags.upFilter = val;
            } else if (key == "txt-d3dhint") {
                tags.d3dHint = val;
            } else if (key == "txt-tsmagfilt") {
                tags.tsMagFilt = val;
            }
        }
    }

    return tags;
}

inline constexpr std::array<std::string_view, 5> kStockMaterialTagStems{
    "todite",
    "alpha",
    "bark",
    "branches",
    "no_fog",
};

inline constexpr std::array<std::string_view, 4> kStockOverlayMaterialTagStems{
    "crosshair",
    "crosshair_add",
    "crosshair_multiply",
    "tsu",
};

inline constexpr std::array<std::string_view, 9> kStockAllMaterialTagStems{
    "todite",
    "alpha",
    "bark",
    "branches",
    "no_fog",
    "crosshair",
    "crosshair_add",
    "crosshair_multiply",
    "tsu",
};

struct VisualMaterialEntry {
    std::string stem;
    VisualMaterialTags tags{};
    DrawState drawState{};
};

// Lightweight cache mapping material script stems (e.g. "todite", "alpha", "bark",
// "branches", "no_fog") to parsed VisualMaterialTags and precomputed pp::DrawState.
struct VisualMaterialCache {
    std::vector<VisualMaterialEntry> entries;

    static std::string normalizeStem(std::string_view rawStem) {
        if (rawStem.size() >= 5u &&
            (rawStem[0] == 'f' || rawStem[0] == 'F') &&
            (rawStem[1] == 'i' || rawStem[1] == 'I') &&
            (rawStem[2] == 'l' || rawStem[2] == 'L') &&
            (rawStem[3] == 'e' || rawStem[3] == 'E') &&
            rawStem[4] == ';') {
            rawStem.remove_prefix(5u);
        }
        const std::size_t slash = rawStem.find_last_of("/\\");
        if (slash != std::string_view::npos) {
            rawStem.remove_prefix(slash + 1u);
        }
        std::string out = detail::toLowerAscii(rawStem);
        if (out.size() > 4 && out.compare(out.size() - 4, 4, ".sss") == 0) {
            out.resize(out.size() - 4);
        }
        return out;
    }

    void clear() noexcept {
        entries.clear();
    }

    std::size_t size() const noexcept {
        return entries.size();
    }

    bool empty() const noexcept {
        return entries.empty();
    }

    void setFromTags(std::string_view stem, const VisualMaterialTags& tags) {
        const std::string key = normalizeStem(stem);
        const DrawState ds = tags.toDrawState();
        for (auto& entry : entries) {
            if (entry.stem == key) {
                entry.tags = tags;
                entry.drawState = ds;
                return;
            }
        }
        entries.push_back(VisualMaterialEntry{key, tags, ds});
    }

    void loadFromSss(std::string_view stem, std::string_view sssText) {
        setFromTags(stem, parseMaterialTagsSss(sssText));
    }

    const VisualMaterialEntry* find(std::string_view stem) const noexcept {
        const std::string key = normalizeStem(stem);
        for (const auto& entry : entries) {
            if (entry.stem == key) {
                return &entry;
            }
        }
        return nullptr;
    }

    const DrawState* findDrawState(std::string_view stem) const noexcept {
        if (const auto* entry = find(stem)) {
            return &entry->drawState;
        }
        return nullptr;
    }

    DrawState drawStateOrDefault(std::string_view stem) const noexcept {
        if (const auto* ds = findDrawState(stem)) {
            return *ds;
        }
        return VisualMaterialTags{}.toDrawState();
    }

    bool isFogEnabled(std::string_view stem) const noexcept {
        if (const auto* entry = find(stem)) {
            return entry->tags.fogEnabled;
        }
        return true; // Stock 1.0.0.1 default TXT-RSFog is "Yes" (0x00601300)
    }

    MaterialSortBucket sortBucket(std::string_view stem) const noexcept {
        if (const auto* entry = find(stem)) {
            return entry->tags.sortBucket();
        }
        return MaterialSortBucket::Opaque;
    }

    MaterialSortKey computeSortKey(std::string_view stem, std::uint16_t materialId = 0) const noexcept {
        if (const auto* entry = find(stem)) {
            return entry->tags.computeSortKey(materialId);
        }
        return VisualMaterialTags{}.computeSortKey(materialId);
    }

    std::vector<const VisualMaterialEntry*> sortedEntries() const {
        struct IndexedKey {
            const VisualMaterialEntry* entry;
            MaterialSortKey key;
        };
        std::vector<IndexedKey> items;
        items.reserve(entries.size());
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const auto id = static_cast<std::uint16_t>(std::min<std::size_t>(i, 65535));
            items.push_back(IndexedKey{&entries[i], entries[i].tags.computeSortKey(id)});
        }
        std::sort(items.begin(), items.end(), [](const IndexedKey& a, const IndexedKey& b) {
            if (a.key.value != b.key.value) {
                return a.key.value < b.key.value;
            }
            return a.entry->stem < b.entry->stem;
        });
        std::vector<const VisualMaterialEntry*> out;
        out.reserve(items.size());
        for (const auto& item : items) {
            out.push_back(item.entry);
        }
        return out;
    }

    std::vector<std::string> sortedStems() const {
        const auto ordered = sortedEntries();
        std::vector<std::string> out;
        out.reserve(ordered.size());
        for (const auto* entry : ordered) {
            out.push_back(entry->stem);
        }
        return out;
    }
};

// Loads stock material tag scripts (5 world stems, plus optional 4 HUD/overlay stems)
// from a directory into cache. Matches filenames case-insensitively and returns count loaded.
inline std::size_t loadStockMaterialCacheFromDirectory(const std::filesystem::path& scriptsDir,
                                                       VisualMaterialCache& cache,
                                                       bool includeOverlayStems = true) {
    if (!std::filesystem::is_directory(scriptsDir)) {
        return 0;
    }

    auto wantedStem = [includeOverlayStems](std::string_view stem) noexcept {
        for (const std::string_view s : kStockMaterialTagStems) {
            if (stem == s) {
                return true;
            }
        }
        if (includeOverlayStems) {
            for (const std::string_view s : kStockOverlayMaterialTagStems) {
                if (stem == s) {
                    return true;
                }
            }
        }
        return false;
    };

    std::size_t loaded = 0;
    for (const auto& entry : std::filesystem::directory_iterator(scriptsDir)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string ext = detail::toLowerAscii(entry.path().extension().string());
        if (ext != ".sss") {
            continue;
        }
        const std::string stem = detail::toLowerAscii(entry.path().stem().string());
        if (!wantedStem(stem)) {
            continue;
        }
        std::ifstream in(entry.path(), std::ios::binary);
        if (!in) {
            continue;
        }
        std::ostringstream oss;
        oss << in.rdbuf();
        const std::string text = oss.str();
        if (!text.empty()) {
            cache.loadFromSss(stem, text);
            ++loaded;
        }
    }
    return loaded;
}

} // namespace pp::visuals
