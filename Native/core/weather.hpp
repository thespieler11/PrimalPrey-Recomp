#pragma once

#include "core/hunt.hpp"
#include "core/sss.hpp"

#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace pp {

// Typed loader for weather.sss (H:\PP-scratch\native\verify-1215\corpus\scripts\weather.sss).
// Parses the root "Weather" object (ThunderXX, LightningXX, ElementXX) and all
// "WeatherElement" definitions (with SSS inheritance, e.g. WeatherElementRain, WeatherElementSnow).

struct WeatherRgb {
    std::uint8_t r = 0u;
    std::uint8_t g = 0u;
    std::uint8_t b = 0u;
};

struct WeatherThunderCue {
    float minPrecipitation = 0.0f;
    float maxPrecipitation = 1.0f;
    std::string soundRef; // e.g. "[Weather:thunder01]"
    std::string rawValue;
};

struct WeatherConfig {
    std::string objectName;
    std::vector<WeatherThunderCue> thunderCues;
    std::vector<std::string> lightningModels;
    std::vector<std::string> elementNames;
};

struct WeatherElementSpec {
    std::string id;
    std::string parent;

    std::int32_t minElements = 0;
    std::int32_t maxElements = 0;
    float minAddRate = 0.0f;
    float dragFactor = 0.0f;
    float fallRate = 0.0f;
    float dropRange = 0.0f;
    std::string loopSound;
    std::int32_t loopMinVolume = -10000; // DirectSound millibels
    std::string mapTagName;
    bool hasThunder = false;
    bool isWet = false;
    std::string voiceClass;
    float boxSizeMeters = 32.0f;

    std::string texture;
    float textureScale = 1.0f;
    bool isSprite = true;

    // Line parameters (used when isSprite == false).
    float minLengthMeters = 0.0f;
    float maxLengthMeters = 1.0f;
    WeatherRgb lineHead{};
    std::uint8_t lineHeadTint = 255u;
    WeatherRgb lineTail{};
    std::uint8_t lineTailTint = 255u;
    std::int32_t intensityRange = 0;
};

struct WeatherScript {
    WeatherConfig weather{};
    bool hasWeatherObject = false;
    std::vector<WeatherElementSpec> elements;
    std::vector<sss::Diagnostic> diagnostics;

    const WeatherElementSpec* findElement(std::string_view id) const noexcept {
        for (const auto& elem : elements) {
            if (detail::hunt::iequalsAscii(elem.id, id)) {
                return &elem;
            }
        }
        return nullptr;
    }

    const WeatherElementSpec* findElementByMapTag(std::string_view tag) const noexcept {
        for (const auto& elem : elements) {
            if (detail::hunt::iequalsAscii(elem.mapTagName, tag)) {
                return &elem;
            }
        }
        return nullptr;
    }
};

namespace detail::weather {

inline bool startsWithLower(std::string_view s, std::string_view prefix) noexcept {
    if (s.size() < prefix.size()) {
        return false;
    }
    return detail::hunt::iequalsAscii(s.substr(0u, prefix.size()), prefix);
}

inline bool isDigits(std::string_view s) noexcept {
    if (s.empty()) {
        return false;
    }
    for (char c : s) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

inline WeatherRgb parseRgbTriplet(std::string_view raw) noexcept {
    WeatherRgb rgb{};
    std::size_t pos = 0u;
    std::uint8_t* comps[3] = {&rgb.r, &rgb.g, &rgb.b};
    for (int i = 0; i < 3; ++i) {
        const std::size_t comma = raw.find(',', pos);
        const std::string_view tok = detail::hunt::trimAscii(
            comma == std::string_view::npos ? raw.substr(pos) : raw.substr(pos, comma - pos));
        if (const auto v = detail::hunt::parseStrictInt64(tok); v.has_value()) {
            const std::int64_t clamped = *v < 0 ? 0 : (*v > 255 ? 255 : *v);
            *comps[i] = static_cast<std::uint8_t>(clamped);
        }
        if (comma == std::string_view::npos) {
            break;
        }
        pos = comma + 1u;
    }
    return rgb;
}

inline WeatherThunderCue parseThunderCue(std::string_view raw) {
    WeatherThunderCue cue{};
    cue.rawValue = std::string(raw);
    const std::size_t c1 = raw.find(':');
    if (c1 == std::string_view::npos) {
        cue.soundRef = std::string(raw);
        return cue;
    }
    const std::size_t c2 = raw.find(':', c1 + 1u);
    if (c2 == std::string_view::npos) {
        cue.soundRef = std::string(raw);
        return cue;
    }
    const std::string sMin(detail::hunt::trimAscii(raw.substr(0u, c1)));
    const std::string sMax(detail::hunt::trimAscii(raw.substr(c1 + 1u, c2 - c1 - 1u)));
    cue.minPrecipitation = static_cast<float>(std::strtod(sMin.c_str(), nullptr));
    cue.maxPrecipitation = static_cast<float>(std::strtod(sMax.c_str(), nullptr));
    cue.soundRef = std::string(detail::hunt::trimAscii(raw.substr(c2 + 1u)));
    return cue;
}

inline std::uint8_t clampByte(std::int64_t v) noexcept {
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return static_cast<std::uint8_t>(v);
}

} // namespace detail::weather

inline WeatherScript parseWeatherScript(const sss::Document& doc) {
    WeatherScript script{};
    script.diagnostics = doc.diagnostics();
    const auto resolved = detail::hunt::resolveSssInheritance(doc);

    for (const auto& obj : resolved) {
        if (detail::hunt::iequalsAscii(obj.name, "Weather")) {
            script.hasWeatherObject = true;
            script.weather.objectName = obj.name;
            for (const auto& kv : obj.fieldsLower) {
                const std::string_view k = kv.first;
                if (detail::weather::startsWithLower(k, "thunder") &&
                    detail::weather::isDigits(k.substr(7u))) {
                    script.weather.thunderCues.push_back(
                        detail::weather::parseThunderCue(detail::hunt::sssValueToString(kv.second)));
                } else if (detail::weather::startsWithLower(k, "lightning") &&
                           detail::weather::isDigits(k.substr(9u))) {
                    script.weather.lightningModels.push_back(
                        detail::hunt::sssValueToString(kv.second));
                } else if (detail::weather::startsWithLower(k, "element") &&
                           detail::weather::isDigits(k.substr(7u))) {
                    script.weather.elementNames.push_back(
                        detail::hunt::sssValueToString(kv.second));
                }
            }
            continue;
        }

        WeatherElementSpec elem{};
        elem.id = obj.name;
        elem.parent = obj.parent;

        auto readInt = [&](const char* key, std::int32_t& dst) {
            if (const auto it = obj.fieldsLower.find(key); it != obj.fieldsLower.end()) {
                if (const auto v = detail::hunt::sssValueToInt(it->second); v.has_value()) {
                    dst = static_cast<std::int32_t>(*v);
                }
            }
        };
        auto readFloat = [&](const char* key, float& dst) {
            if (const auto it = obj.fieldsLower.find(key); it != obj.fieldsLower.end()) {
                if (const auto v = detail::hunt::sssValueToDouble(it->second); v.has_value()) {
                    dst = static_cast<float>(*v);
                }
            }
        };
        auto readBool = [&](const char* key, bool& dst) {
            if (const auto it = obj.fieldsLower.find(key); it != obj.fieldsLower.end()) {
                dst = detail::hunt::sssValueToBool(it->second, dst);
            }
        };
        auto readString = [&](const char* key, std::string& dst) {
            if (const auto it = obj.fieldsLower.find(key); it != obj.fieldsLower.end()) {
                dst = detail::hunt::sssValueToString(it->second);
            }
        };

        readInt("minelements", elem.minElements);
        readInt("maxelements", elem.maxElements);
        readFloat("minaddrate", elem.minAddRate);
        readFloat("dragfactor", elem.dragFactor);
        readFloat("fallrate", elem.fallRate);
        readFloat("droprange", elem.dropRange);
        readString("loopsound", elem.loopSound);
        readInt("loopminvolume", elem.loopMinVolume);
        readString("maptagname", elem.mapTagName);
        readBool("hasthunder", elem.hasThunder);
        readBool("iswet", elem.isWet);
        readString("voiceclass", elem.voiceClass);
        readFloat("boxsize", elem.boxSizeMeters);
        readString("texture", elem.texture);
        readFloat("texturescale", elem.textureScale);
        readBool("issprite", elem.isSprite);
        readFloat("minlength", elem.minLengthMeters);
        readFloat("maxlength", elem.maxLengthMeters);
        if (const auto it = obj.fieldsLower.find("linehead"); it != obj.fieldsLower.end()) {
            elem.lineHead = detail::weather::parseRgbTriplet(
                detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("lineheadtint"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToInt(it->second); v.has_value()) {
                elem.lineHeadTint = detail::weather::clampByte(*v);
            }
        }
        if (const auto it = obj.fieldsLower.find("linetail"); it != obj.fieldsLower.end()) {
            elem.lineTail = detail::weather::parseRgbTriplet(
                detail::hunt::sssValueToString(it->second));
        }
        if (const auto it = obj.fieldsLower.find("linetailtint"); it != obj.fieldsLower.end()) {
            if (const auto v = detail::hunt::sssValueToInt(it->second); v.has_value()) {
                elem.lineTailTint = detail::weather::clampByte(*v);
            }
        }
        readInt("intensityrange", elem.intensityRange);

        script.elements.push_back(std::move(elem));
    }

    return script;
}

inline WeatherScript parseWeatherScript(std::string_view text) {
    return parseWeatherScript(sss::parse(text));
}

} // namespace pp
