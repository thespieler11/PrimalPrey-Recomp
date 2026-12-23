#pragma once

#include "core/scene.hpp"
#include "core/stock_fog.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace pp {

// Authentic per-episode / per-mission skybox & fog atmosphere extracted from
// Home/2d art/Skyboxes/*_top.stx FOG-ColorRGB / FOG-RangeNear / FOG-RangeFar tags
// and Missions.sss timeofday + mapname (cretaceous13.zon vs cretaceous24.zon).
struct EpisodeAtmosphere {
    std::string skyboxStem = "day";
    std::array<float, 3> fogRgb{188.0f / 255.0f, 246.0f / 255.0f, 255.0f / 255.0f};
    std::array<float, 3> skyZenithRgb{115.0f / 255.0f, 185.0f / 255.0f, 245.0f / 255.0f};
    std::array<float, 3> sunDirection{0.35f, 0.85f, 0.35f};
    float fogStartMeters = 32.0f;
    float fogEndMeters = 125.0f;
    float customFogStartMeters = 90.0f;
    float customFogEndMeters = 340.0f;
    float shadowStrength = 0.32f;
    bool isNight = false;
    bool loadedFromStx = false;
};

namespace detail {
namespace episode_atmo {

inline std::string toLower(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

inline bool isVariant2Map(std::string_view mapName) {
    const std::string lower = toLower(mapName);
    return lower.find("cretaceous24") != std::string::npos ||
           lower.find("24.zon") != std::string::npos;
}

inline std::string resolveSkyboxStemForMission(std::string_view mapName,
                                               std::int32_t minuteOfDay) {
    int wrapped = minuteOfDay % 1440;
    if (wrapped < 0) wrapped += 1440;
    const char* tod = "day";
    if (wrapped < 300 || wrapped >= 1200) {
        tod = "night";
    } else if (wrapped < 540) {
        tod = "dawn";
    } else if (wrapped < 960) {
        tod = "day";
    } else {
        tod = "dusk";
    }
    std::string stem(tod);
    if (isVariant2Map(mapName)) {
        stem.push_back('2');
    }
    return stem;
}

inline bool tryReadStxFogTags(const std::filesystem::path& stxPath,
                              std::array<float, 3>& outFogRgb,
                              float& outRangeNear,
                              float& outRangeFar) {
    std::error_code ec;
    if (stxPath.empty() || !std::filesystem::is_regular_file(stxPath, ec)) {
        return false;
    }
    std::ifstream in(stxPath, std::ios::binary);
    if (!in) return false;
    // Header tags live in the first 4 KB of every stock skybox .stx.
    std::string buf(4096u, '\0');
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const std::streamsize got = in.gcount();
    if (got <= 0) return false;
    buf.resize(static_cast<std::size_t>(got));

    // Replace non-printable bytes with spaces so token scanning is trivial.
    for (char& ch : buf) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u < 32u || u > 126u) ch = ' ';
    }

    auto findTokenAfter = [&](std::string_view key, std::size_t& posOut) -> bool {
        const std::size_t pos = buf.find(key);
        if (pos == std::string::npos) return false;
        posOut = pos + key.size();
        return true;
    };

    std::size_t pos = 0u;
    if (!findTokenAfter("FOG-ColorRGB", pos)) {
        return false;
    }
    const char* p = buf.c_str() + pos;
    char* end = nullptr;
    const double r = std::strtod(p, &end);
    if (end == p) return false;
    p = end;
    const double g = std::strtod(p, &end);
    if (end == p) return false;
    p = end;
    const double b = std::strtod(p, &end);
    if (end == p) return false;
    outFogRgb = {
        static_cast<float>(std::clamp(r / 255.0, 0.0, 1.0)),
        static_cast<float>(std::clamp(g / 255.0, 0.0, 1.0)),
        static_cast<float>(std::clamp(b / 255.0, 0.0, 1.0)),
    };

    if (findTokenAfter("FOG-RangeNear", pos)) {
        const double rn = std::strtod(buf.c_str() + pos, &end);
        if (end != buf.c_str() + pos && std::isfinite(rn) && rn >= 0.0) {
            outRangeNear = static_cast<float>(rn);
        }
    }
    if (findTokenAfter("FOG-RangeFar", pos)) {
        const double rf = std::strtod(buf.c_str() + pos, &end);
        if (end != buf.c_str() + pos && std::isfinite(rf) && rf > 0.0) {
            outRangeFar = static_cast<float>(rf);
        }
    }
    return true;
}

} // namespace episode_atmo
} // namespace detail

inline EpisodeAtmosphere resolveEpisodeMissionAtmosphere(
    std::string_view mapName,
    std::int32_t minuteOfDay,
    const std::filesystem::path& homePath = {}) {
    EpisodeAtmosphere out{};
    out.skyboxStem = detail::episode_atmo::resolveSkyboxStemForMission(mapName, minuteOfDay);

    // Verified authentic stock values from Home/2d art/Skyboxes/*_top.stx:
    float rawNear = 250.0f;
    float rawFar = 2000.0f;
    if (out.skyboxStem == "day") {
        out.fogRgb = {188.0f / 255.0f, 246.0f / 255.0f, 255.0f / 255.0f};
        out.skyZenithRgb = {118.0f / 255.0f, 196.0f / 255.0f, 246.0f / 255.0f};
        out.sunDirection = {0.32f, 0.88f, 0.34f};
        rawNear = 250.0f; rawFar = 2000.0f;
        out.shadowStrength = 0.30f;
    } else if (out.skyboxStem == "dawn") {
        out.fogRgb = {247.0f / 255.0f, 215.0f / 255.0f, 255.0f / 255.0f};
        out.skyZenithRgb = {186.0f / 255.0f, 156.0f / 255.0f, 224.0f / 255.0f};
        out.sunDirection = {0.72f, 0.45f, 0.52f};
        rawNear = 0.0f; rawFar = 1500.0f;
        out.shadowStrength = 0.26f;
    } else if (out.skyboxStem == "dusk") {
        // Golden-amber sunset matching reference screenshot Fog_1.
        out.fogRgb = {255.0f / 255.0f, 177.0f / 255.0f, 25.0f / 255.0f};
        out.skyZenithRgb = {242.0f / 255.0f, 138.0f / 255.0f, 18.0f / 255.0f};
        out.sunDirection = {-0.78f, 0.34f, 0.52f};
        rawNear = 500.0f; rawFar = 2000.0f;
        out.shadowStrength = 0.28f;
    } else if (out.skyboxStem == "night") {
        out.fogRgb = {2.0f / 255.0f, 0.0f / 255.0f, 4.0f / 255.0f};
        out.skyZenithRgb = {2.0f / 255.0f, 2.0f / 255.0f, 6.0f / 255.0f};
        out.sunDirection = {0.20f, 0.92f, 0.34f};
        rawNear = 0.0f; rawFar = 1000.0f;
        out.shadowStrength = 0.10f;
        out.isNight = true;
    } else if (out.skyboxStem == "dawn2") {
        // Vivid yellow-olive haze matching reference screenshot Fog_2.
        out.fogRgb = {230.0f / 255.0f, 245.0f / 255.0f, 92.0f / 255.0f};
        out.skyZenithRgb = {205.0f / 255.0f, 225.0f / 255.0f, 68.0f / 255.0f};
        out.sunDirection = {0.72f, 0.48f, 0.50f};
        rawNear = 0.0f; rawFar = 750.0f;
        out.shadowStrength = 0.24f;
    } else if (out.skyboxStem == "day2") {
        // Golden-ochre Cretaceous haze.
        out.fogRgb = {215.0f / 255.0f, 179.0f / 255.0f, 59.0f / 255.0f};
        out.skyZenithRgb = {196.0f / 255.0f, 152.0f / 255.0f, 42.0f / 255.0f};
        out.sunDirection = {0.35f, 0.86f, 0.36f};
        rawNear = 0.0f; rawFar = 1000.0f;
        out.shadowStrength = 0.28f;
    } else if (out.skyboxStem == "dusk2") {
        // Fiery crimson-orange sunset matching reference screenshot Fog_3.
        out.fogRgb = {214.0f / 255.0f, 72.0f / 255.0f, 26.0f / 255.0f};
        out.skyZenithRgb = {182.0f / 255.0f, 46.0f / 255.0f, 14.0f / 255.0f};
        out.sunDirection = {-0.80f, 0.30f, 0.52f};
        rawNear = 0.0f; rawFar = 1000.0f;
        out.shadowStrength = 0.26f;
    } else if (out.skyboxStem == "night2") {
        out.fogRgb = {8.0f / 255.0f, 0.0f / 255.0f, 0.0f / 255.0f};
        out.skyZenithRgb = {4.0f / 255.0f, 1.0f / 255.0f, 2.0f / 255.0f};
        out.sunDirection = {0.20f, 0.92f, 0.34f};
        rawNear = 0.0f; rawFar = 250.0f;
        out.shadowStrength = 0.08f;
        out.isNight = true;
    }

    if (!homePath.empty()) {
        const std::filesystem::path topStx =
            homePath / "2d art" / "Skyboxes" / (out.skyboxStem + "_top.stx");
        if (detail::episode_atmo::tryReadStxFogTags(topStx, out.fogRgb, rawNear, rawFar)) {
            out.loadedFromStx = true;
        }
    }

    // Stock FOG-RangeNear/Far are in 1/16 world units (2000 raw = 125.0 m).
    // BoundaryFogPolicy requires fogStart > 0 and fogEnd > fogStart.
    constexpr float kStockRawToMeters = 1.0f / 16.0f;
    const float scaledNear = std::max(out.isNight ? 4.0f : 10.0f, rawNear * kStockRawToMeters);
    const float scaledFar = std::max(scaledNear + (out.isNight ? 40.0f : 65.0f), rawFar * kStockRawToMeters * 1.45f);
    out.fogStartMeters = scaledNear;
    out.fogEndMeters = scaledFar;
    // Extended/custom fog mode preserves the same per-episode density ratio at longer range.
    const float customScale = out.isNight ? 1.8f : 2.6f;
    out.customFogStartMeters = std::max(scaledNear * customScale, out.isNight ? 4.0f : 35.0f);
    out.customFogEndMeters = std::max(out.customFogStartMeters + 45.0f, scaledFar * customScale);
    return out;
}

} // namespace pp
