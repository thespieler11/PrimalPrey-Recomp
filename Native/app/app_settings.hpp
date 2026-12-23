#pragma once

#include "app/app_shell.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>

namespace pp::app {

// Persistent human-readable INI-style serialization for M5 App Shell settings:
//   - DisplayConfig (mode, resolution, refresh rate, vsync, FOV, clips, aspect)
//   - SensitivitySettings (mouse/stick sensitivity, invert-Y, deadzones, toggles, autoReload)
//   - ActionBindingTable (keyboard primary/secondary, mouse, gamepad per action)
//
// Original binary cvar references (_local_disasm/strings_gameplay.txt):
//   - 0x005EEE5C: "cl_fov"
//   - 0x005EEBE8: "game_autoreload"

inline constexpr int kAppSettingsVersion = 1;

struct AppSettings {
    int version = kAppSettingsVersion;
    DisplayConfig display{};
    SensitivitySettings sensitivity{};
    std::array<ActionBinding, kAppActionCount> bindings = makeDefaultBindings();
};

struct AppSettingsParseResult {
    bool ok = false;
    int appliedKeys = 0;
    int ignoredKeys = 0;
    int malformedLines = 0;
    std::string error;
};

namespace settings_detail {

inline std::string trim(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

inline std::string toLower(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

inline bool parseBool(std::string_view value, bool& out) noexcept {
    const std::string low = toLower(trim(value));
    if (low == "1" || low == "true" || low == "yes" || low == "on") {
        out = true;
        return true;
    }
    if (low == "0" || low == "false" || low == "no" || low == "off") {
        out = false;
        return true;
    }
    return false;
}

inline bool parseInt(std::string_view value, int& out) noexcept {
    const std::string t = trim(value);
    if (t.empty()) return false;
    errno = 0;
    char* end = nullptr;
    const long v = std::strtol(t.c_str(), &end, 10);
    if (end == t.c_str() || *end != '\0' || errno == ERANGE ||
        v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max()) {
        return false;
    }
    out = static_cast<int>(v);
    return true;
}

inline bool parseFloat(std::string_view value, float& out) noexcept {
    const std::string t = trim(value);
    if (t.empty()) return false;
    errno = 0;
    char* end = nullptr;
    const float v = std::strtof(t.c_str(), &end);
    if (end == t.c_str() || *end != '\0' || errno == ERANGE || !std::isfinite(v)) return false;
    out = v;
    return true;
}

inline std::array<std::string_view, 4> splitComma4(std::string_view sv) {
    std::array<std::string_view, 4> parts{};
    std::size_t pos = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        if (pos > sv.size()) break;
        const std::size_t comma = sv.find(',', pos);
        if (comma == std::string_view::npos || i == 3) {
            parts[i] = sv.substr(pos);
            break;
        }
        parts[i] = sv.substr(pos, comma - pos);
        pos = comma + 1;
    }
    return parts;
}

} // namespace settings_detail

inline bool parseDisplayMode(std::string_view name, DisplayMode& out) noexcept {
    const std::string low = settings_detail::toLower(settings_detail::trim(name));
    if (low == "windowed" || low == "win" || low == "0") {
        out = DisplayMode::Windowed;
        return true;
    }
    if (low == "borderlessfullscreen" || low == "borderless_fullscreen" ||
        low == "borderless-fullscreen" || low == "borderless" || low == "1") {
        out = DisplayMode::BorderlessFullscreen;
        return true;
    }
    if (low == "exclusivefullscreen" || low == "exclusive_fullscreen" ||
        low == "exclusive-fullscreen" || low == "fullscreen" || low == "exclusive" || low == "2") {
        out = DisplayMode::ExclusiveFullscreen;
        return true;
    }
    return false;
}

inline const char* appActionName(AppAction action) noexcept {
    switch (action) {
        case AppAction::MoveForward: return "MoveForward";
        case AppAction::MoveBackward: return "MoveBackward";
        case AppAction::MoveLeft: return "MoveLeft";
        case AppAction::MoveRight: return "MoveRight";
        case AppAction::Crouch: return "Crouch";
        case AppAction::Sprint: return "Sprint";
        case AppAction::PrimaryFire: return "PrimaryFire";
        case AppAction::SecondaryAim: return "SecondaryAim";
        case AppAction::Reload: return "Reload";
        case AppAction::Slot1: return "Slot1";
        case AppAction::Slot2: return "Slot2";
        case AppAction::Slot3: return "Slot3";
        case AppAction::Slot4: return "Slot4";
        case AppAction::Slot5: return "Slot5";
        case AppAction::Slot6: return "Slot6";
        case AppAction::NextWeapon: return "NextWeapon";
        case AppAction::PrevWeapon: return "PrevWeapon";
        case AppAction::ToggleEquipment: return "ToggleEquipment";
        case AppAction::ToggleRadar: return "ToggleRadar";
        case AppAction::ToggleMissionInfo: return "ToggleMissionInfo";
        case AppAction::Pause: return "Pause";
        case AppAction::Confirm: return "Confirm";
        case AppAction::Cancel: return "Cancel";
        case AppAction::Count: break;
    }
    return "Unknown";
}

inline bool parseAppAction(std::string_view name, AppAction& out) noexcept {
    const std::string low = settings_detail::toLower(settings_detail::trim(name));
    for (std::size_t i = 0; i < kAppActionCount; ++i) {
        const auto act = static_cast<AppAction>(i);
        if (settings_detail::toLower(appActionName(act)) == low) {
            out = act;
            return true;
        }
    }
    return false;
}

inline const char* appKeyName(AppKey key) noexcept {
    switch (key) {
        case AppKey::None: return "None";
        case AppKey::W: return "W";
        case AppKey::A: return "A";
        case AppKey::S: return "S";
        case AppKey::D: return "D";
        case AppKey::Up: return "Up";
        case AppKey::Down: return "Down";
        case AppKey::Left: return "Left";
        case AppKey::Right: return "Right";
        case AppKey::LeftShift: return "LeftShift";
        case AppKey::LeftCtrl: return "LeftCtrl";
        case AppKey::C: return "C";
        case AppKey::B: return "B";
        case AppKey::R: return "R";
        case AppKey::Q: return "Q";
        case AppKey::E: return "E";
        case AppKey::F: return "F";
        case AppKey::Tab: return "Tab";
        case AppKey::M: return "M";
        case AppKey::Digit1: return "Digit1";
        case AppKey::Digit2: return "Digit2";
        case AppKey::Digit3: return "Digit3";
        case AppKey::Digit4: return "Digit4";
        case AppKey::Digit5: return "Digit5";
        case AppKey::Digit6: return "Digit6";
        case AppKey::Escape: return "Escape";
        case AppKey::Enter: return "Enter";
        case AppKey::Space: return "Space";
        case AppKey::BracketLeft: return "BracketLeft";
        case AppKey::BracketRight: return "BracketRight";
    }
    return "None";
}

inline bool parseAppKey(std::string_view name, AppKey& out) noexcept {
    const std::string low = settings_detail::toLower(settings_detail::trim(name));
    constexpr AppKey kAllKeys[] = {
        AppKey::None, AppKey::W, AppKey::A, AppKey::S, AppKey::D,
        AppKey::Up, AppKey::Down, AppKey::Left, AppKey::Right,
        AppKey::LeftShift, AppKey::LeftCtrl, AppKey::C,
        AppKey::R, AppKey::Q, AppKey::E, AppKey::F, AppKey::Tab, AppKey::M,
        AppKey::Digit1, AppKey::Digit2, AppKey::Digit3, AppKey::Digit4, AppKey::Digit5, AppKey::Digit6,
        AppKey::Escape, AppKey::Enter, AppKey::Space,
        AppKey::BracketLeft, AppKey::BracketRight, AppKey::B,
    };
    for (AppKey k : kAllKeys) {
        if (settings_detail::toLower(appKeyName(k)) == low) {
            out = k;
            return true;
        }
    }
    return false;
}

inline const char* appMouseBtnName(AppMouseBtn btn) noexcept {
    switch (btn) {
        case AppMouseBtn::None: return "None";
        case AppMouseBtn::Left: return "Left";
        case AppMouseBtn::Right: return "Right";
        case AppMouseBtn::Middle: return "Middle";
        case AppMouseBtn::WheelUp: return "WheelUp";
        case AppMouseBtn::WheelDown: return "WheelDown";
    }
    return "None";
}

inline bool parseAppMouseBtn(std::string_view name, AppMouseBtn& out) noexcept {
    const std::string low = settings_detail::toLower(settings_detail::trim(name));
    constexpr AppMouseBtn kAll[] = {
        AppMouseBtn::None, AppMouseBtn::Left, AppMouseBtn::Right,
        AppMouseBtn::Middle, AppMouseBtn::WheelUp, AppMouseBtn::WheelDown,
    };
    for (AppMouseBtn b : kAll) {
        if (settings_detail::toLower(appMouseBtnName(b)) == low) {
            out = b;
            return true;
        }
    }
    return false;
}

inline const char* appPadBtnName(AppPadBtn btn) noexcept {
    switch (btn) {
        case AppPadBtn::None: return "None";
        case AppPadBtn::South: return "South";
        case AppPadBtn::East: return "East";
        case AppPadBtn::West: return "West";
        case AppPadBtn::North: return "North";
        case AppPadBtn::LB: return "LB";
        case AppPadBtn::RB: return "RB";
        case AppPadBtn::LT: return "LT";
        case AppPadBtn::RT: return "RT";
        case AppPadBtn::L3: return "L3";
        case AppPadBtn::R3: return "R3";
        case AppPadBtn::Start: return "Start";
        case AppPadBtn::Back: return "Back";
        case AppPadBtn::DPadUp: return "DPadUp";
        case AppPadBtn::DPadDown: return "DPadDown";
        case AppPadBtn::DPadLeft: return "DPadLeft";
        case AppPadBtn::DPadRight: return "DPadRight";
    }
    return "None";
}

inline bool parseAppPadBtn(std::string_view name, AppPadBtn& out) noexcept {
    const std::string low = settings_detail::toLower(settings_detail::trim(name));
    constexpr AppPadBtn kAll[] = {
        AppPadBtn::None, AppPadBtn::South, AppPadBtn::East, AppPadBtn::West, AppPadBtn::North,
        AppPadBtn::LB, AppPadBtn::RB, AppPadBtn::LT, AppPadBtn::RT,
        AppPadBtn::L3, AppPadBtn::R3, AppPadBtn::Start, AppPadBtn::Back,
        AppPadBtn::DPadUp, AppPadBtn::DPadDown, AppPadBtn::DPadLeft, AppPadBtn::DPadRight,
    };
    for (AppPadBtn b : kAll) {
        if (settings_detail::toLower(appPadBtnName(b)) == low) {
            out = b;
            return true;
        }
    }
    return false;
}

inline AppSettings sanitizeAppSettings(const AppSettings& in) noexcept {
    AppSettings out = in;
    out.version = kAppSettingsVersion;
    out.display = sanitizeDisplayConfig(in.display);
    out.sensitivity = sanitizeSensitivity(in.sensitivity);
    for (std::size_t i = 0; i < kAppActionCount; ++i) {
        out.bindings[i].action = static_cast<AppAction>(i);
    }
    return out;
}

inline AppSettings captureSettings(const AppShell& shell) noexcept {
    AppSettings out{};
    out.version = kAppSettingsVersion;
    out.display = shell.display();
    out.sensitivity = shell.controls().settings();
    out.bindings = shell.controls().bindings().all();
    return out;
}

inline void applySettings(AppShell& shell, const AppSettings& settings) noexcept {
    const AppSettings clean = sanitizeAppSettings(settings);
    shell.setDisplay(clean.display);
    shell.controls().setSettings(clean.sensitivity);
    auto& table = shell.controls().bindings();
    table.setAll(clean.bindings);
}

inline std::string serializeAppSettings(const AppSettings& raw) {
    const AppSettings s = sanitizeAppSettings(raw);
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(6);
    oss << "# Primal Prey Native M5 App Settings\n";
    oss << "version=" << s.version << "\n\n";

    oss << "[display]\n";
    oss << "width=" << s.display.width << "\n";
    oss << "height=" << s.display.height << "\n";
    oss << "refreshHz=" << s.display.refreshHz << "\n";
    oss << "mode=" << displayModeName(s.display.mode) << "\n";
    oss << "vsync=" << (s.display.vsync ? "true" : "false") << "\n";
    oss << "cl_fov=" << s.display.verticalFovDegrees << "\n";
    oss << "nearClip=" << s.display.nearClip << "\n";
    oss << "farClip=" << s.display.farClip << "\n";
    oss << "aspectOverride=" << s.display.aspectOverride << "\n\n";

    oss << "[sensitivity]\n";
    oss << "mouseYawDegPerCount=" << s.sensitivity.mouseYawDegPerCount << "\n";
    oss << "mousePitchDegPerCount=" << s.sensitivity.mousePitchDegPerCount << "\n";
    oss << "invertMouseY=" << (s.sensitivity.invertMouseY ? "true" : "false") << "\n";
    oss << "invertStickY=" << (s.sensitivity.invertStickY ? "true" : "false") << "\n";
    oss << "stickYawDegPerSec=" << s.sensitivity.stickYawDegPerSec << "\n";
    oss << "stickPitchDegPerSec=" << s.sensitivity.stickPitchDegPerSec << "\n";
    oss << "moveDeadzone=" << s.sensitivity.moveDeadzone << "\n";
    oss << "lookDeadzone=" << s.sensitivity.lookDeadzone << "\n";
    oss << "scopeZoomSensMultiplier=" << s.sensitivity.scopeZoomSensMultiplier << "\n";
    oss << "toggleCrouch=" << (s.sensitivity.toggleCrouch ? "true" : "false") << "\n";
    oss << "toggleSprint=" << (s.sensitivity.toggleSprint ? "true" : "false") << "\n";
    oss << "game_autoreload=" << (s.sensitivity.autoReload ? "true" : "false") << "\n\n";

    oss << "[bindings]\n";
    for (std::size_t i = 0; i < kAppActionCount; ++i) {
        const auto& b = s.bindings[i];
        oss << appActionName(static_cast<AppAction>(i)) << "="
            << appKeyName(b.primaryKey) << ","
            << appKeyName(b.secondaryKey) << ","
            << appMouseBtnName(b.mouse) << ","
            << appPadBtnName(b.pad) << "\n";
    }
    return oss.str();
}

inline AppSettingsParseResult parseAppSettings(std::string_view text, AppSettings& out) {
    AppSettingsParseResult res{};
    AppSettings parsed = out;
    std::string section;

    // Strip optional UTF-8 BOM (common in Windows Notepad-edited INI files).
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.remove_prefix(3);
    }

    std::size_t lineStart = 0;
    while (lineStart <= text.size()) {
        std::size_t lineEnd = text.find('\n', lineStart);
        const bool lastLine = (lineEnd == std::string_view::npos);
        if (lastLine) lineEnd = text.size();

        std::string line = settings_detail::trim(text.substr(lineStart, lineEnd - lineStart));
        lineStart = lastLine ? (text.size() + 1) : (lineEnd + 1);

        if (line.empty() || line[0] == '#' || line[0] == ';') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            std::string sec = settings_detail::toLower(settings_detail::trim(line.substr(1, line.size() - 2)));
            if (sec.empty()) {
                ++res.malformedLines;
                section = "<invalid>";
            } else {
                section = std::move(sec);
            }
            continue;
        }

        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) {
            ++res.malformedLines;
            continue;
        }
        const std::string key = settings_detail::toLower(settings_detail::trim(line.substr(0, eq)));
        if (key.empty()) {
            ++res.malformedLines;
            continue;
        }
        const std::string val = settings_detail::trim(line.substr(eq + 1));

        bool applied = false;
        if (section.empty() && key == "version") {
            int ver = 0;
            if (settings_detail::parseInt(val, ver)) {
                parsed.version = ver;
                applied = true;
            }
        } else if (section == "display") {
            if (key == "width") applied = settings_detail::parseInt(val, parsed.display.width);
            else if (key == "height") applied = settings_detail::parseInt(val, parsed.display.height);
            else if (key == "refreshhz") applied = settings_detail::parseInt(val, parsed.display.refreshHz);
            else if (key == "mode") applied = parseDisplayMode(val, parsed.display.mode);
            else if (key == "vsync") applied = settings_detail::parseBool(val, parsed.display.vsync);
            else if (key == "cl_fov" || key == "verticalfovdegrees") {
                applied = settings_detail::parseFloat(val, parsed.display.verticalFovDegrees);
            } else if (key == "nearclip") applied = settings_detail::parseFloat(val, parsed.display.nearClip);
            else if (key == "farclip") applied = settings_detail::parseFloat(val, parsed.display.farClip);
            else if (key == "aspectoverride") applied = settings_detail::parseFloat(val, parsed.display.aspectOverride);
        } else if (section == "sensitivity") {
            if (key == "mouseyawdegpercount") applied = settings_detail::parseFloat(val, parsed.sensitivity.mouseYawDegPerCount);
            else if (key == "mousepitchdegpercount") applied = settings_detail::parseFloat(val, parsed.sensitivity.mousePitchDegPerCount);
            else if (key == "invertmousey") applied = settings_detail::parseBool(val, parsed.sensitivity.invertMouseY);
            else if (key == "invertsticky") applied = settings_detail::parseBool(val, parsed.sensitivity.invertStickY);
            else if (key == "stickyawdegpersec") applied = settings_detail::parseFloat(val, parsed.sensitivity.stickYawDegPerSec);
            else if (key == "stickpitchdegpersec") applied = settings_detail::parseFloat(val, parsed.sensitivity.stickPitchDegPerSec);
            else if (key == "movedeadzone") applied = settings_detail::parseFloat(val, parsed.sensitivity.moveDeadzone);
            else if (key == "lookdeadzone") applied = settings_detail::parseFloat(val, parsed.sensitivity.lookDeadzone);
            else if (key == "scopezoomsensmultiplier") applied = settings_detail::parseFloat(val, parsed.sensitivity.scopeZoomSensMultiplier);
            else if (key == "togglecrouch") applied = settings_detail::parseBool(val, parsed.sensitivity.toggleCrouch);
            else if (key == "togglesprint") applied = settings_detail::parseBool(val, parsed.sensitivity.toggleSprint);
            else if (key == "game_autoreload" || key == "autoreload") {
                applied = settings_detail::parseBool(val, parsed.sensitivity.autoReload);
            }
        } else if (section == "bindings") {
            AppAction act = AppAction::MoveForward;
            if (parseAppAction(key, act)) {
                const auto parts = settings_detail::splitComma4(val);
                AppKey k1 = AppKey::None;
                AppKey k2 = AppKey::None;
                AppMouseBtn m = AppMouseBtn::None;
                AppPadBtn p = AppPadBtn::None;
                if (parseAppKey(parts[0], k1) &&
                    parseAppKey(parts[1], k2) &&
                    parseAppMouseBtn(parts[2], m) &&
                    parseAppPadBtn(parts[3], p)) {
                    parsed.bindings[static_cast<std::size_t>(act)] = ActionBinding{act, k1, k2, m, p};
                    applied = true;
                }
            }
        }

        if (applied) {
            ++res.appliedKeys;
        } else {
            ++res.ignoredKeys;
        }
    }

    out = sanitizeAppSettings(parsed);
    res.ok = true;
    return res;
}

inline bool saveAppSettingsFile(const std::filesystem::path& path, const AppSettings& settings) {
    if (path.empty()) {
        return false;
    }
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
        return false;
    }
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::out | std::ios::trunc | std::ios::binary);
    if (!out.is_open()) {
        return false;
    }
    const std::string text = serializeAppSettings(settings);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    return out.good();
}

inline AppSettingsParseResult loadAppSettingsFile(const std::filesystem::path& path, AppSettings& out) {
    if (path.empty()) {
        AppSettingsParseResult res{};
        res.error = "Settings path is empty";
        return res;
    }
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
        AppSettingsParseResult res{};
        res.error = "Settings path is a directory";
        return res;
    }
    std::ifstream in(path, std::ios::in | std::ios::binary);
    if (!in.is_open()) {
        AppSettingsParseResult res{};
        res.error = "Unable to open settings file";
        return res;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    if (in.bad()) {
        AppSettingsParseResult res{};
        res.error = "Failed reading settings file";
        return res;
    }
    return parseAppSettings(buf.str(), out);
}

} // namespace pp::app
