#pragma once

#include "core/scene.hpp"
#include "core/stock_fog.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace pp {

// Hardcoded authentic per-level / per-mission atmosphere & lighting vibes
// matching the original Primal Prey episodes, Missions.sss schedule, and
// original skybox/fog visual references across all 32 missions.
struct EpisodeAtmosphere {
    std::string skyboxStem = "day";
    std::string presetName = "ep1_day";
    std::array<float, 3> fogRgb{178.0f / 255.0f, 218.0f / 255.0f, 226.0f / 255.0f};
    std::array<float, 3> skyZenithRgb{130.0f / 255.0f, 192.0f / 255.0f, 222.0f / 255.0f};
    std::array<float, 3> sceneLightTint{1.0f, 1.0f, 1.0f};
    std::array<float, 3> sunDirection{0.32f, 0.88f, 0.34f};
    float fogStartMeters = 28.0f;
    float fogEndMeters = 135.0f;
    float customFogStartMeters = 85.0f;
    float customFogEndMeters = 440.0f;
    float shadowStrength = 0.30f;
    bool isNight = false;
    bool loadedFromStx = false;
};

struct HardcodedMissionAtmosphereEntry {
    const char* missionName;
    const char* mapName;
    int minuteOfDay;
    const char* skyboxStem;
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

inline std::string normalizeMissionKey(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        if (std::isalnum(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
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

// Explicit hardcoded table covering every stock Primal Prey mission from Missions.sss.
inline constexpr HardcodedMissionAtmosphereEntry kHardcodedMissions[] = {
    // Episode 1 (cretaceous13.zon)
    {"Art Research",             "cretaceous13.zon", 12 * 60, "day"},
    {"Styracosaurus Rodeo",      "cretaceous13.zon", 12 * 60, "day"},
    {"Styracosaurus Fume",       "cretaceous13.zon",  6 * 60, "dawn"},
    {"Raptor Research",          "cretaceous13.zon", 18 * 60, "dusk"},
    {"Styracosaurus Eggs",       "cretaceous13.zon", 12 * 60, "day"},
    {"Twin Raptors",             "cretaceous13.zon",  6 * 60, "dawn"},
    {"Episode 1 Trophy Hunt",    "cretaceous13.zon", 12 * 60, "day"},
    // Episode 2 (cretaceous24.zon)
    {"Iguanodon Trap",           "cretaceous24.zon", 18 * 60, "dusk2"},
    {"Iguanodon Pair",           "cretaceous24.zon",  0 * 60, "night2"},
    {"Wounding Teeth",           "cretaceous24.zon",  6 * 60, "dawn2"},
    {"Iquanodon Autopsy",        "cretaceous24.zon",  0 * 60, "night2"},
    {"Iguanodon Autopsy",        "cretaceous24.zon",  0 * 60, "night2"},
    {"Troodon Trophies",         "cretaceous24.zon",  0 * 60, "night2"},
    {"Multispecies Multikill",   "cretaceous24.zon",  6 * 60, "dawn2"},
    {"Episode 2 Trophy Hunt",    "cretaceous24.zon",  0 * 60, "night2"},
    // Episode 3 (cretaceous13.zon)
    {"Aero Research",            "cretaceous13.zon", 18 * 60, "dusk"},
    {"Triceratops Wager",        "cretaceous13.zon",  0 * 60, "night"},
    {"Wing Lizard",              "cretaceous13.zon", 12 * 60, "day"},
    {"Quetzalcoatlus Pair",      "cretaceous13.zon",  6 * 60, "dawn"},
    {"Triceratops Luau",         "cretaceous13.zon", 18 * 60, "dusk"},
    {"Triceratops Multikill",    "cretaceous13.zon",  0 * 60, "night"},
    {"Episode 3 Trophy Hunt",    "cretaceous13.zon", 18 * 60, "dusk"},
    // Episode 4 (cretaceous24.zon)
    {"Live Lambeosaurus",        "cretaceous24.zon", 12 * 60, "day2"},
    {"Lambeosaurus Trophy",      "cretaceous24.zon",  6 * 60, "dawn2"},
    {"Lambeosaurus Multikill",   "cretaceous24.zon", 18 * 60, "dusk2"},
    {"Trophy T-Rex",             "cretaceous24.zon", 12 * 60, "day2"},
    {"T-Rex Capture",            "cretaceous24.zon", 18 * 60, "dusk2"},
    {"T-Rex Theory",             "cretaceous24.zon",  6 * 60, "dawn2"},
    {"Episode 4 Trophy Hunt",    "cretaceous24.zon",  6 * 60, "dawn2"},
    // Special / Free-roam
    {"Fun With Missions",        "cretaceous13.zon", 12 * 60, "day"},
    {"Random Mission",           "cretaceous13.zon", 12 * 60, "day"},
    {"Trophy Gallery",           "trophy_gallery.zon", 12 * 60, "day"},
};

inline EpisodeAtmosphere buildPresetForSkyboxStem(std::string_view stem) {
    EpisodeAtmosphere out{};
    out.skyboxStem = std::string(stem);
    out.loadedFromStx = false;

    if (stem == "day") {
        // Cool misty pale cyan-blue-grey haze (matches original Ep1/Ep3 daylight reference).
        out.presetName = "cool_misty_day";
        out.fogRgb = {178.0f / 255.0f, 218.0f / 255.0f, 226.0f / 255.0f};
        out.skyZenithRgb = {128.0f / 255.0f, 192.0f / 255.0f, 224.0f / 255.0f};
        out.sceneLightTint = {0.98f, 1.00f, 1.00f};
        out.sunDirection = {0.32f, 0.88f, 0.34f};
        out.fogStartMeters = 155.0f;
        out.fogEndMeters = 380.0f;
        out.customFogStartMeters = 380.0f;
        out.customFogEndMeters = 1080.0f;
        out.shadowStrength = 0.30f;
        out.isNight = false;
    } else if (stem == "dawn") {
        // Soft cool lavender-mist morning (Ep1/Ep3 dawn).
        out.presetName = "misty_lavender_dawn";
        out.fogRgb = {206.0f / 255.0f, 190.0f / 255.0f, 216.0f / 255.0f};
        out.skyZenithRgb = {162.0f / 255.0f, 144.0f / 255.0f, 196.0f / 255.0f};
        out.sceneLightTint = {0.92f, 0.88f, 0.96f};
        out.sunDirection = {0.72f, 0.45f, 0.52f};
        out.fogStartMeters = 130.0f;
        out.fogEndMeters = 340.0f;
        out.customFogStartMeters = 230.0f;
        out.customFogEndMeters = 720.0f;
        out.shadowStrength = 0.25f;
        out.isNight = false;
    } else if (stem == "dusk") {
        // Golden-amber sunlit haze (matches original golden-amber sunset reference).
        out.presetName = "golden_amber_dusk";
        out.fogRgb = {242.0f / 255.0f, 174.0f / 255.0f, 40.0f / 255.0f};
        out.skyZenithRgb = {248.0f / 255.0f, 198.0f / 255.0f, 58.0f / 255.0f};
        out.sceneLightTint = {1.00f, 0.88f, 0.68f};
        out.sunDirection = {-0.78f, 0.34f, 0.52f};
        out.fogStartMeters = 145.0f;
        out.fogEndMeters = 365.0f;
        out.customFogStartMeters = 250.0f;
        out.customFogEndMeters = 760.0f;
        out.shadowStrength = 0.28f;
        out.isNight = false;
    } else if (stem == "night") {
        // Pitch-black sky & dark fog with dim ambient ground (matches original night reference).
        out.presetName = "pitch_black_night";
        out.fogRgb = {4.0f / 255.0f, 4.0f / 255.0f, 8.0f / 255.0f};
        out.skyZenithRgb = {2.0f / 255.0f, 2.0f / 255.0f, 5.0f / 255.0f};
        out.sceneLightTint = {0.28f, 0.30f, 0.36f};
        out.sunDirection = {0.20f, 0.92f, 0.34f};
        out.fogStartMeters = 24.0f;
        out.fogEndMeters = 120.0f;
        out.shadowStrength = 0.08f;
        out.isNight = true;
    } else if (stem == "dawn2") {
        // Rich yellow-olive hazy morning (matches original yellow-olive haze reference, no neon lime).
        out.presetName = "yellow_olive_dawn2";
        out.fogRgb = {172.0f / 255.0f, 178.0f / 255.0f, 76.0f / 255.0f};
        out.skyZenithRgb = {226.0f / 255.0f, 234.0f / 255.0f, 94.0f / 255.0f};
        out.sceneLightTint = {0.84f, 0.86f, 0.66f};
        out.sunDirection = {0.72f, 0.48f, 0.50f};
        out.fogStartMeters = 125.0f;
        out.fogEndMeters = 330.0f;
        out.customFogStartMeters = 220.0f;
        out.customFogEndMeters = 700.0f;
        out.shadowStrength = 0.24f;
        out.isNight = false;
    } else if (stem == "day2") {
        // Warm golden-ochre Cretaceous midday haze (Ep4 daytime).
        out.presetName = "golden_ochre_day2";
        out.fogRgb = {206.0f / 255.0f, 174.0f / 255.0f, 76.0f / 255.0f};
        out.skyZenithRgb = {218.0f / 255.0f, 182.0f / 255.0f, 78.0f / 255.0f};
        out.sceneLightTint = {0.98f, 0.92f, 0.78f};
        out.sunDirection = {0.35f, 0.86f, 0.36f};
        out.fogStartMeters = 145.0f;
        out.fogEndMeters = 365.0f;
        out.customFogStartMeters = 250.0f;
        out.customFogEndMeters = 760.0f;
        out.shadowStrength = 0.28f;
        out.isNight = false;
    } else if (stem == "dusk2") {
        // Fiery crimson-orange sunset (matches original fiery crimson dusk reference).
        out.presetName = "crimson_sunset_dusk2";
        out.fogRgb = {196.0f / 255.0f, 62.0f / 255.0f, 22.0f / 255.0f};
        out.skyZenithRgb = {216.0f / 255.0f, 74.0f / 255.0f, 22.0f / 255.0f};
        out.sceneLightTint = {0.84f, 0.54f, 0.42f};
        out.sunDirection = {-0.80f, 0.28f, 0.53f};
        out.fogStartMeters = 125.0f;
        out.fogEndMeters = 335.0f;
        out.customFogStartMeters = 225.0f;
        out.customFogEndMeters = 710.0f;
        out.shadowStrength = 0.24f;
        out.isNight = false;
    } else if (stem == "night2") {
        // Deep eerie dark night (Ep2 night missions).
        out.presetName = "deep_dark_night2";
        out.fogRgb = {6.0f / 255.0f, 3.0f / 255.0f, 5.0f / 255.0f};
        out.skyZenithRgb = {3.0f / 255.0f, 2.0f / 255.0f, 4.0f / 255.0f};
        out.sceneLightTint = {0.25f, 0.24f, 0.30f};
        out.sunDirection = {0.20f, 0.92f, 0.34f};
        out.fogStartMeters = 8.0f;
        out.fogEndMeters = 68.0f;
        out.shadowStrength = 0.08f;
        out.isNight = true;
    }

    out.customFogStartMeters = std::max(out.customFogStartMeters,
                                        std::max(out.fogStartMeters + 40.0f, out.fogEndMeters * 0.78f));
    out.customFogEndMeters = std::max(out.customFogEndMeters,
                                      std::max(out.customFogStartMeters + 180.0f, out.fogEndMeters * 2.40f));
    return out;
}

} // namespace episode_atmo
} // namespace detail

inline EpisodeAtmosphere resolveHardcodedMissionAtmosphere(
    std::string_view missionName,
    std::string_view mapName,
    std::int32_t minuteOfDay) {
    const std::string key = detail::episode_atmo::normalizeMissionKey(missionName);
    if (!key.empty()) {
        for (const auto& entry : detail::episode_atmo::kHardcodedMissions) {
            if (detail::episode_atmo::normalizeMissionKey(entry.missionName) == key) {
                return detail::episode_atmo::buildPresetForSkyboxStem(entry.skyboxStem);
            }
        }
    }
    const std::string stem = detail::episode_atmo::resolveSkyboxStemForMission(mapName, minuteOfDay);
    return detail::episode_atmo::buildPresetForSkyboxStem(stem);
}

inline EpisodeAtmosphere resolveEpisodeMissionAtmosphere(
    std::string_view mapName,
    std::int32_t minuteOfDay,
    const std::filesystem::path& /*homePath*/ = {},
    std::string_view missionName = {}) {
    return resolveHardcodedMissionAtmosphere(missionName, mapName, minuteOfDay);
}

} // namespace pp
