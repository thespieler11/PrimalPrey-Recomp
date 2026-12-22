#pragma once

#include "app/display_timing.hpp"
#include "app/shell_settings_presets.hpp"

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace pp::app {

// Portable command-line parser for the M5 playable app shell host.
// Supports both `--flag value` and `--flag=value` syntax without throwing.

struct ShellCliArgs {
    std::optional<int> width;
    std::optional<int> height;
    std::optional<int> refreshHz;
    std::optional<DisplayMode> displayMode;
    std::optional<bool> vsync;
    std::optional<int> fpsCap;
    std::optional<float> fovDegrees;
    std::optional<ShellSettingsPreset> preset;
    std::string settingsPath;
    std::string initialContractId;
    std::string sssPath;
    std::string homePath;
    std::string prepareSourcePath;
    std::string dataDirPath;
    std::string uprezDirPath;
    bool prepareDryRun = false;
    bool preparePreserveExisting = false;
    bool startPlay = false;
    bool headless = false;
    bool showHelp = false;

    bool ok = true;
    std::string error;
};

namespace cli_detail {

inline std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char ch : sv) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

inline std::string_view trimAscii(std::string_view sv) noexcept {
    std::size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return sv.substr(start, end - start);
}

inline bool parseIntStrict(std::string_view sv, int& out) noexcept {
    sv = trimAscii(sv);
    if (sv.empty()) {
        return false;
    }
    std::string tmp(sv);
    errno = 0;
    char* end = nullptr;
    const long val = std::strtol(tmp.c_str(), &end, 10);
    if (end == tmp.c_str() || *end != '\0' || errno == ERANGE) {
        return false;
    }
    if (val < -1000000 || val > 1000000) {
        return false;
    }
    out = static_cast<int>(val);
    return true;
}

inline bool parseFloatStrict(std::string_view sv, float& out) noexcept {
    sv = trimAscii(sv);
    if (sv.empty()) {
        return false;
    }
    std::string tmp(sv);
    errno = 0;
    char* end = nullptr;
    const float val = std::strtof(tmp.c_str(), &end);
    if (end == tmp.c_str() || *end != '\0' || errno == ERANGE || !std::isfinite(val)) {
        return false;
    }
    out = val;
    return true;
}

inline bool parseDisplayModeName(std::string_view sv, DisplayMode& out) {
    const std::string lower = toLowerAscii(trimAscii(sv));
    if (lower == "windowed" || lower == "win") {
        out = DisplayMode::Windowed;
        return true;
    }
    if (lower == "borderless" || lower == "borderlessfullscreen" ||
        lower == "borderless_fullscreen" || lower == "borderless-fullscreen") {
        out = DisplayMode::BorderlessFullscreen;
        return true;
    }
    if (lower == "fullscreen" || lower == "exclusive" ||
        lower == "exclusivefullscreen" || lower == "exclusive_fullscreen" ||
        lower == "exclusive-fullscreen") {
        out = DisplayMode::ExclusiveFullscreen;
        return true;
    }
    return false;
}

} // namespace cli_detail

inline ShellCliArgs parseShellCliArgs(int argc, const char* const* argv) {
    ShellCliArgs args{};
    for (int i = 1; i < argc; ++i) {
        if (!argv || !argv[i]) {
            continue;
        }
        std::string_view token(argv[i]);
        std::string_view inlineValue;
        bool hasInlineValue = false;

        const std::size_t eqPos = token.find('=');
        if (eqPos != std::string_view::npos && token.substr(0, 2) == "--") {
            inlineValue = token.substr(eqPos + 1);
            token = token.substr(0, eqPos);
            hasInlineValue = true;
        }

        auto nextValue = [&](std::string_view flag) -> std::optional<std::string_view> {
            if (hasInlineValue) {
                return inlineValue;
            }
            if (i + 1 >= argc || !argv[i + 1]) {
                args.ok = false;
                args.error = "Missing value for " + std::string(flag);
                return std::nullopt;
            }
            return std::string_view(argv[++i]);
        };

        if (token == "--help" || token == "-h") {
            if (hasInlineValue) {
                args.ok = false;
                args.error = "Unexpected value for " + std::string(token);
                return args;
            }
            args.showHelp = true;
        } else if (token == "--headless") {
            if (hasInlineValue) {
                args.ok = false;
                args.error = "Unexpected value for " + std::string(token);
                return args;
            }
            args.headless = true;
        } else if (token == "--vsync") {
            if (hasInlineValue) {
                args.ok = false;
                args.error = "Unexpected value for " + std::string(token);
                return args;
            }
            args.vsync = true;
        } else if (token == "--no-vsync") {
            if (hasInlineValue) {
                args.ok = false;
                args.error = "Unexpected value for " + std::string(token);
                return args;
            }
            args.vsync = false;
        } else if (token == "--width") {
            const auto v = nextValue(token);
            if (!v) return args;
            int parsed = 0;
            if (!cli_detail::parseIntStrict(*v, parsed) || parsed < 320 || parsed > 16384) {
                args.ok = false;
                args.error = "Invalid --width value: " + std::string(*v);
                return args;
            }
            args.width = parsed;
        } else if (token == "--height") {
            const auto v = nextValue(token);
            if (!v) return args;
            int parsed = 0;
            if (!cli_detail::parseIntStrict(*v, parsed) || parsed < 200 || parsed > 16384) {
                args.ok = false;
                args.error = "Invalid --height value: " + std::string(*v);
                return args;
            }
            args.height = parsed;
        } else if (token == "--refresh") {
            const auto v = nextValue(token);
            if (!v) return args;
            int parsed = 0;
            if (!cli_detail::parseIntStrict(*v, parsed) || parsed < 24 || parsed > 500) {
                args.ok = false;
                args.error = "Invalid --refresh value: " + std::string(*v);
                return args;
            }
            args.refreshHz = parsed;
        } else if (token == "--fps-cap") {
            const auto v = nextValue(token);
            if (!v) return args;
            int parsed = 0;
            if (!cli_detail::parseIntStrict(*v, parsed) || parsed < 0 || parsed > 1000) {
                args.ok = false;
                args.error = "Invalid --fps-cap value: " + std::string(*v);
                return args;
            }
            args.fpsCap = parsed;
        } else if (token == "--fov") {
            const auto v = nextValue(token);
            if (!v) return args;
            float parsed = 0.0f;
            if (!cli_detail::parseFloatStrict(*v, parsed) || parsed < 20.0f || parsed > 120.0f) {
                args.ok = false;
                args.error = "Invalid --fov value: " + std::string(*v);
                return args;
            }
            args.fovDegrees = parsed;
        } else if (token == "--mode") {
            const auto v = nextValue(token);
            if (!v) return args;
            DisplayMode mode = DisplayMode::BorderlessFullscreen;
            if (!cli_detail::parseDisplayModeName(*v, mode)) {
                args.ok = false;
                args.error = "Invalid --mode value: " + std::string(*v);
                return args;
            }
            args.displayMode = mode;
        } else if (token == "--preset") {
            const auto v = nextValue(token);
            if (!v) return args;
            ShellSettingsPreset preset = ShellSettingsPreset::Default;
            if (!parseShellSettingsPreset(*v, preset)) {
                args.ok = false;
                args.error = "Invalid --preset value: " + std::string(*v);
                return args;
            }
            args.preset = preset;
        } else if (token == "--settings") {
            const auto v = nextValue(token);
            if (!v) return args;
            const std::string_view trimmed = cli_detail::trimAscii(*v);
            if (trimmed.empty()) {
                args.ok = false;
                args.error = "Empty value for --settings";
                return args;
            }
            args.settingsPath = std::string(trimmed);
        } else if (token == "--contract") {
            const auto v = nextValue(token);
            if (!v) return args;
            const std::string_view trimmed = cli_detail::trimAscii(*v);
            if (trimmed.empty()) {
                args.ok = false;
                args.error = "Empty value for --contract";
                return args;
            }
            args.initialContractId = std::string(trimmed);
        } else if (token == "--sss") {
            const auto v = nextValue(token);
            if (!v) return args;
            const std::string_view trimmed = cli_detail::trimAscii(*v);
            if (trimmed.empty()) {
                args.ok = false;
                args.error = "Empty value for --sss";
                return args;
            }
            args.sssPath = std::string(trimmed);
        } else if (token == "--home") {
            const auto v = nextValue(token);
            if (!v) return args;
            const std::string_view trimmed = cli_detail::trimAscii(*v);
            if (trimmed.empty()) {
                args.ok = false;
                args.error = "Empty value for --home";
                return args;
            }
            args.homePath = std::string(trimmed);
        } else if (token == "--play") {
            if (hasInlineValue) {
                args.ok = false;
                args.error = "Unexpected value for " + std::string(token);
                return args;
            }
            args.startPlay = true;
        } else if (token == "--prepare-source") {
            const auto v = nextValue(token);
            if (!v) return args;
            const std::string_view trimmed = cli_detail::trimAscii(*v);
            if (trimmed.empty()) {
                args.ok = false;
                args.error = "Empty value for --prepare-source";
                return args;
            }
            args.prepareSourcePath = std::string(trimmed);
        } else if (token == "--data-dir") {
            const auto v = nextValue(token);
            if (!v) return args;
            const std::string_view trimmed = cli_detail::trimAscii(*v);
            if (trimmed.empty()) {
                args.ok = false;
                args.error = "Empty value for --data-dir";
                return args;
            }
            args.dataDirPath = std::string(trimmed);
        } else if (token == "--uprez-dir") {
            const auto v = nextValue(token);
            if (!v) return args;
            const std::string_view trimmed = cli_detail::trimAscii(*v);
            if (trimmed.empty()) {
                args.ok = false;
                args.error = "Empty value for --uprez-dir";
                return args;
            }
            args.uprezDirPath = std::string(trimmed);
        } else if (token == "--prepare-dry-run") {
            if (hasInlineValue) {
                args.ok = false;
                args.error = "Unexpected value for " + std::string(token);
                return args;
            }
            args.prepareDryRun = true;
        } else if (token == "--prepare-preserve-existing") {
            if (hasInlineValue) {
                args.ok = false;
                args.error = "Unexpected value for " + std::string(token);
                return args;
            }
            args.preparePreserveExisting = true;
        } else {
            args.ok = false;
            args.error = "Unknown argument: " + std::string(token);
            return args;
        }
    }
    return args;
}

inline void applyCliOverrides(const ShellCliArgs& args, DisplayConfig& display, int& fpsCap) noexcept {
    if (!args.ok) {
        return;
    }
    if (args.width) display.width = *args.width;
    if (args.height) display.height = *args.height;
    if (args.refreshHz) display.refreshHz = *args.refreshHz;
    if (args.displayMode) display.mode = *args.displayMode;
    if (args.vsync) display.vsync = *args.vsync;
    if (args.fovDegrees) display.verticalFovDegrees = *args.fovDegrees;
    display = sanitizeDisplayConfig(display);
    if (args.fpsCap) {
        fpsCap = *args.fpsCap;
    }
}

inline std::string formatShellCliUsage(const char* progName = "app_shell") {
    const std::string exe = (progName && *progName) ? progName : "app_shell";
    return "Usage: " + exe + " [options]\n"
           "  --width <px>       Window width (320..16384)\n"
           "  --height <px>      Window height (200..16384)\n"
           "  --refresh <hz>     Refresh rate Hz (24..500)\n"
           "  --mode <mode>      windowed | borderless | fullscreen\n"
           "  --vsync            Enable VSync\n"
           "  --no-vsync         Disable VSync\n"
           "  --fps-cap <n>      FPS cap (0 = uncapped, up to 1000)\n"
           "  --fov <deg>        Vertical FOV degrees (20..120)\n"
           "  --preset <name>    default | high_refresh_competitive | controller_couch\n"
           "  --settings <path>  Settings INI file path\n"
           "  --contract <id>    Initial contract ID\n"
           "  --sss <path>            Missions.sss path\n"
           "  --home <path>           Game Home directory path\n"
           "  --play                  Start directly into gameplay\n"
           "  --prepare-source <path> Prepare game data from .iso or folder and exit\n"
           "  --data-dir <path>       Destination data dir for --prepare-source\n"
           "  --uprez-dir <path>      Optional uprez overlay dir for --prepare-source\n"
           "  --prepare-dry-run          Validate/count --prepare-source without writing files\n"
           "  --prepare-preserve-existing Keep existing base files in --data-dir (still applies uprez)\n"
           "  --headless                 Run without creating a window\n"
           "  --help, -h              Show this help text\n";
}

} // namespace pp::app
