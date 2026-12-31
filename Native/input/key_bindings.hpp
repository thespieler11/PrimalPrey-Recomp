#pragma once

// v1.0.15: Options > KEYS click-to-rebind.
// Bindings use the original config.cfg "bind <key> "<command>" "<secondary>"" syntax and
// live in the global Saves/config.cfg next to the executable, so they load at startup.
// Defaults are the original Primal Prey binds (game-data/config.cfg).

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace pp::keybind {

// Input codes: Win32 virtual-key codes for keyboard keys, plus three mouse buttons.
inline constexpr int kMouseLeft = 0x01;
inline constexpr int kMouseRight = 0x02;
inline constexpr int kMouseMiddle = 0x04;
inline constexpr int kVkEscape = 0x1B;

enum class KeyAction : int {
    MoveForward = 0,
    MoveBack,
    MoveLeft,
    MoveRight,
    TurnLeft,
    TurnRight,
    Fire,
    Scope,
    Reload,
    WeaponSwitch,
    Claim,
    Map,
    Crouch,
    Binoculars,
    NightVision,
    Thermal,
    CallBox,
    Pause,
    Count
};

inline constexpr int kActionCount = static_cast<int>(KeyAction::Count);

struct ActionInfo {
    KeyAction action;
    const char* label;     // KEYS tab label
    const char* command;   // original config.cfg bind command
    int defaultInput;
};

inline const std::array<ActionInfo, kActionCount>& actionInfos() {
    static const std::array<ActionInfo, kActionCount> kInfos = {{
        {KeyAction::MoveForward, "Move Forward", "forward", 'W'},
        {KeyAction::MoveBack, "Move Back", "back", 'S'},
        {KeyAction::MoveLeft, "Move Left", "left", 'A'},
        {KeyAction::MoveRight, "Move Right", "right", 'D'},
        {KeyAction::TurnLeft, "Turn Left", "tleft", 0x25},
        {KeyAction::TurnRight, "Turn Right", "tright", 0x27},
        {KeyAction::Fire, "Fire", "use", kMouseLeft},
        {KeyAction::Scope, "Scope", "use2", kMouseRight},
        {KeyAction::Reload, "Reload", "reload", 'R'},
        {KeyAction::WeaponSwitch, "Weapon Switch", "weapnext", 'E'},
        {KeyAction::Claim, "Claim", "claim", 'Q'},
        {KeyAction::Map, "Map / TSU", "set weapon TSU", 'M'},
        {KeyAction::Crouch, "Crouch", "crouch", 0xA2},
        {KeyAction::Binoculars, "Binoculars", "usebinoculars", 'B'},
        {KeyAction::NightVision, "Night Vision", "usenightvision", 'N'},
        {KeyAction::Thermal, "Thermal", "usethermal", 'T'},
        {KeyAction::CallBox, "Call Box", "set weapon callbox", 'C'},
        {KeyAction::Pause, "Pause / Menu", "exit", kVkEscape},
    }};
    return kInfos;
}

inline std::string lowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

inline std::string trimAscii(std::string_view s) {
    std::size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return std::string(s.substr(b, e - b));
}

struct KeyName {
    int input;
    const char* configName;
    const char* display;
};

inline const std::vector<KeyName>& keyNames() {
    static const std::vector<KeyName> kNames = [] {
        std::vector<KeyName> v = {
            {kMouseLeft, "mouse1", "Left Mouse"},
            {kMouseRight, "mouse2", "Right Mouse"},
            {kMouseMiddle, "mouse3", "Middle Mouse"},
            {0x08, "backspace", "Backspace"},
            {0x09, "tab", "Tab"},
            {0x0D, "return", "Enter"},
            {0x10, "shift", "Shift"},
            {0x11, "ctrl", "Ctrl"},
            {0x12, "alt", "Alt"},
            {0x1B, "esc", "Esc"},
            {0x20, "space", "Space"},
            {0x21, "pgup", "Page Up"},
            {0x22, "pgdn", "Page Down"},
            {0x23, "end", "End"},
            {0x24, "home", "Home"},
            {0x25, "left", "Left"},
            {0x26, "up", "Up"},
            {0x27, "right", "Right"},
            {0x28, "down", "Down"},
            {0x2D, "ins", "Insert"},
            {0x2E, "del", "Delete"},
            {0xA0, "lshift", "Left Shift"},
            {0xA1, "rshift", "Right Shift"},
            {0xA2, "lctrl", "Left Ctrl"},
            {0xA3, "rctrl", "Right Ctrl"},
            {0xA4, "lalt", "Left Alt"},
            {0xA5, "ralt", "Right Alt"},
            {0xBA, "semicolon", ";"},
            {0xBB, "equals", "="},
            {0xBC, "comma", ","},
            {0xBD, "minus", "-"},
            {0xBE, "period", "."},
            {0xBF, "slash", "/"},
            {0xC0, "~", "~"},
            {0xDB, "[", "["},
            {0xDC, "backslash", "\\"},
            {0xDD, "]", "]"},
            {0xDE, "'", "'"},
        };
        static char letters[26][2];
        static char digits[10][2];
        static char fkeys[12][4];
        for (int i = 0; i < 26; ++i) {
            letters[i][0] = static_cast<char>('a' + i);
            letters[i][1] = 0;
            char up[2] = {static_cast<char>('A' + i), 0};
            static char upLetters[26][2];
            upLetters[i][0] = up[0];
            upLetters[i][1] = 0;
            v.push_back({('A' + i), letters[i], upLetters[i]});
        }
        for (int i = 0; i < 10; ++i) {
            digits[i][0] = static_cast<char>('0' + i);
            digits[i][1] = 0;
            v.push_back({('0' + i), digits[i], digits[i]});
        }
        for (int i = 0; i < 12; ++i) {
            fkeys[i][0] = 'f';
            if (i < 9) {
                fkeys[i][1] = static_cast<char>('1' + i);
                fkeys[i][2] = 0;
            } else {
                fkeys[i][1] = '1';
                fkeys[i][2] = static_cast<char>('0' + (i - 9));
                fkeys[i][3] = 0;
            }
            static char fdisp[12][4];
            for (int k = 0; k < 4; ++k) fdisp[i][k] = fkeys[i][k];
            fdisp[i][0] = 'F';
            v.push_back({0x70 + i, fkeys[i], fdisp[i]});
        }
        return v;
    }();
    return kNames;
}

inline int inputFromConfigName(std::string_view name) {
    const std::string n = lowerAscii(trimAscii(name));
    if (n.empty()) return 0;
    for (const auto& k : keyNames()) {
        if (n == k.configName) return k.input;
    }
    if (n == "escape") return 0x1B;
    if (n == "enter") return 0x0D;
    if (n == "mouse4" || n == "mouse5") return 0;
    return 0;
}

inline std::string configNameForInput(int input) {
    if (input == 0) return "";
    for (const auto& k : keyNames()) {
        if (k.input == input) return k.configName;
    }
    return "";
}

inline std::string displayNameForInput(int input) {
    if (input == 0) return "---";
    for (const auto& k : keyNames()) {
        if (k.input == input) return k.display;
    }
    return "?";
}

// Normalize left/right modifier variants so a binding to "ctrl" matches either side,
// while explicit lctrl stays left-only.
inline bool inputMatchesKey(int bound, int vk) noexcept {
    if (bound == 0 || vk == 0) return false;
    if (bound == vk) return true;
    if (bound == 0x11 && (vk == 0xA2 || vk == 0xA3)) return true;
    if (bound == 0x10 && (vk == 0xA0 || vk == 0xA1)) return true;
    if (bound == 0x12 && (vk == 0xA4 || vk == 0xA5)) return true;
    if ((bound == 0xA2 || bound == 0xA3) && vk == 0x11) return true;
    return false;
}

// Keys reserved for the rebind UI / built-in tools: Esc cancels, F7/F8/F9 are the
// Issue Reporter, screenshot and TSU editor keys.
inline bool isLockedKey(int vk) noexcept {
    return vk == kVkEscape || vk == 0x76 || vk == 0x77 || vk == 0x78;
}

class KeyBindings {
public:
    KeyBindings() { resetDefaults(); }

    void resetDefaults() {
        for (int i = 0; i < kActionCount; ++i) {
            inputs_[static_cast<std::size_t>(i)] = actionInfos()[static_cast<std::size_t>(i)].defaultInput;
        }
    }

    int get(KeyAction a) const noexcept { return inputs_[static_cast<std::size_t>(a)]; }
    void set(KeyAction a, int input) noexcept { inputs_[static_cast<std::size_t>(a)] = input; }

    // Action currently using this keyboard vk (or mouse code), or -1.
    int actionForKey(int vk) const noexcept {
        for (int i = 0; i < kActionCount; ++i) {
            if (inputMatchesKey(inputs_[static_cast<std::size_t>(i)], vk)) return i;
        }
        return -1;
    }
    int actionForMouse(int mouseCode) const noexcept {
        for (int i = 0; i < kActionCount; ++i) {
            if (inputs_[static_cast<std::size_t>(i)] == mouseCode) return i;
        }
        return -1;
    }

    // Bind input to action. If another action owns that input, the two swap, so the
    // other action receives this action's previous input (never left silently duplicated).
    // Returns the action that was swapped with, or -1.
    int bind(KeyAction a, int input) noexcept {
        const int ai = static_cast<int>(a);
        if (input == 0 || inputs_[static_cast<std::size_t>(ai)] == input) return -1;
        int other = -1;
        for (int i = 0; i < kActionCount; ++i) {
            if (i != ai && inputs_[static_cast<std::size_t>(i)] == input) {
                other = i;
                break;
            }
        }
        const int prev = inputs_[static_cast<std::size_t>(ai)];
        inputs_[static_cast<std::size_t>(ai)] = input;
        if (other >= 0) inputs_[static_cast<std::size_t>(other)] = prev;
        return other;
    }

    bool isDefault() const noexcept {
        for (int i = 0; i < kActionCount; ++i) {
            if (inputs_[static_cast<std::size_t>(i)] != actionInfos()[static_cast<std::size_t>(i)].defaultInput) return false;
        }
        return true;
    }

    bool operator==(const KeyBindings& o) const noexcept { return inputs_ == o.inputs_; }

private:
    std::array<int, kActionCount> inputs_{};
};

// ---- config.cfg persistence -------------------------------------------------

inline bool commandMatches(std::string_view cmd, const ActionInfo& info) {
    const std::string c = lowerAscii(trimAscii(cmd));
    const std::string want = lowerAscii(info.command);
    if (c == want) return true;
    // Original aliases.
    if (info.action == KeyAction::Scope && c == "scopenext") return true;
    if (info.action == KeyAction::Map && (c == "set weapon tsu" || c == "tsu")) return true;
    return false;
}

struct BindLine {
    std::string key;
    std::string primary;
    std::string secondary;
};

inline bool parseBindLine(std::string_view line, BindLine& out) {
    std::string s = trimAscii(line);
    if (s.size() < 5 || lowerAscii(s.substr(0, 4)) != "bind" || !std::isspace(static_cast<unsigned char>(s[4]))) return false;
    std::size_t p = 4;
    while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
    std::size_t k0 = p;
    while (p < s.size() && !std::isspace(static_cast<unsigned char>(s[p]))) ++p;
    out.key = s.substr(k0, p - k0);
    std::vector<std::string> quoted;
    while (p < s.size()) {
        while (p < s.size() && s[p] != '"') ++p;
        if (p >= s.size()) break;
        ++p;
        std::size_t q0 = p;
        while (p < s.size() && s[p] != '"') ++p;
        quoted.push_back(s.substr(q0, p - q0));
        if (p < s.size()) ++p;
    }
    out.primary = quoted.size() > 0 ? quoted[0] : std::string{};
    out.secondary = quoted.size() > 1 ? quoted[1] : std::string{};
    return !out.key.empty();
}

// Apply bind lines from config text. Commands not mentioned keep defaults.
inline void applyConfigText(std::string_view text, KeyBindings& out) {
    out.resetDefaults();
    std::array<bool, kActionCount> seen{};
    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        BindLine b;
        if (!parseBindLine(line, b)) continue;
        const int input = inputFromConfigName(b.key);
        for (int i = 0; i < kActionCount; ++i) {
            const auto& info = actionInfos()[static_cast<std::size_t>(i)];
            if (!commandMatches(b.primary, info) && !commandMatches(b.secondary, info)) continue;
            if (seen[static_cast<std::size_t>(i)]) continue; // first key wins
            seen[static_cast<std::size_t>(i)] = true;
            if (input == 0) continue;
            // Resolve duplicates: the action that previously held this input takes
            // this action's previous input only if it was still default; else cleared.
            for (int j = 0; j < kActionCount; ++j) {
                if (j != i && out.get(static_cast<KeyAction>(j)) == input) {
                    out.set(static_cast<KeyAction>(j), 0);
                }
            }
            out.set(info.action, input);
        }
    }
    // Defaults that collide with an explicitly bound key are released.
    for (int i = 0; i < kActionCount; ++i) {
        if (seen[static_cast<std::size_t>(i)]) continue;
        const int d = out.get(static_cast<KeyAction>(i));
        for (int j = 0; j < kActionCount; ++j) {
            if (j != i && seen[static_cast<std::size_t>(j)] && out.get(static_cast<KeyAction>(j)) == d) {
                out.set(static_cast<KeyAction>(i), 0);
            }
        }
    }
}

inline std::string serializeBindLines(const KeyBindings& b) {
    std::string out;
    for (int i = 0; i < kActionCount; ++i) {
        const auto& info = actionInfos()[static_cast<std::size_t>(i)];
        const std::string key = configNameForInput(b.get(info.action));
        if (key.empty()) continue;
        out += "bind " + key + " \"" + info.command + "\" \"\"\r\n";
    }
    return out;
}

// Rewrite config text: drop bind lines for managed commands, then append current binds.
inline std::string rewriteConfigText(std::string_view text, const KeyBindings& b) {
    std::string out;
    std::string src(text);
    std::size_t pos = 0;
    while (pos < src.size()) {
        std::size_t nl = src.find('\n', pos);
        std::string line = nl == std::string::npos ? src.substr(pos) : src.substr(pos, nl - pos + 1);
        pos = nl == std::string::npos ? src.size() : nl + 1;
        BindLine bl;
        bool managed = false;
        if (parseBindLine(line, bl)) {
            for (const auto& info : actionInfos()) {
                if (commandMatches(bl.primary, info) || commandMatches(bl.secondary, info)) managed = true;
            }
            // Also drop binds of managed default keys that point at unmanaged commands? No.
        }
        if (!managed) out += line;
    }
    if (!out.empty() && out.back() != '\n') out += "\r\n";
    out += serializeBindLines(b);
    return out;
}

inline std::filesystem::path configPathForSaveDir(const std::filesystem::path& saveDir) {
    return saveDir / "config.cfg";
}

inline bool loadFromFile(const std::filesystem::path& configPath, KeyBindings& out) {
    out.resetDefaults();
    std::ifstream in(configPath, std::ios::binary);
    if (!in.is_open()) return false;
    std::ostringstream buf;
    buf << in.rdbuf();
    applyConfigText(buf.str(), out);
    return true;
}

inline bool saveToFile(const std::filesystem::path& configPath, const KeyBindings& b) {
    std::string text;
    {
        std::ifstream in(configPath, std::ios::binary);
        if (in.is_open()) {
            std::ostringstream buf;
            buf << in.rdbuf();
            text = buf.str();
        }
    }
    const std::string rewritten = rewriteConfigText(text, b);
    std::error_code ec;
    if (configPath.has_parent_path()) std::filesystem::create_directories(configPath.parent_path(), ec);
    const std::filesystem::path tmp = configPath.string() + ".keybind.tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(rewritten.data(), static_cast<std::streamsize>(rewritten.size()));
        if (!out.good()) return false;
    }
    std::filesystem::rename(tmp, configPath, ec);
    if (ec) {
        std::filesystem::remove(configPath, ec);
        ec.clear();
        std::filesystem::rename(tmp, configPath, ec);
    }
    return !ec;
}

// ---- process-wide live state ------------------------------------------------

struct RebindUiState {
    int listeningRow = -1;   // UI row index waiting for a key, -1 = idle
    bool invalidKey = false; // last pressed key was locked
};

inline KeyBindings& liveBindings() {
    static KeyBindings b;
    return b;
}
inline RebindUiState& uiState() {
    static RebindUiState s;
    return s;
}
inline std::filesystem::path& liveConfigPath() {
    static std::filesystem::path p;
    return p;
}
inline bool& liveLoaded() {
    static bool loaded = false;
    return loaded;
}

inline std::filesystem::path defaultSaveDir() {
#if defined(_WIN32)
    wchar_t buf[32768];
    const unsigned long n = GetModuleFileNameW(nullptr, buf, 32768);
    if (n > 0 && n < 32768) return std::filesystem::path(buf).parent_path() / "Saves";
#endif
    return std::filesystem::current_path() / "Saves";
}

inline void ensureLoaded(const std::filesystem::path& saveDir) {
    if (liveLoaded()) return;
    liveLoaded() = true;
    const std::filesystem::path dir = saveDir.empty() ? defaultSaveDir() : saveDir;
    liveConfigPath() = configPathForSaveDir(dir);
    loadFromFile(liveConfigPath(), liveBindings());
}

inline void ensureLoaded() { ensureLoaded(liveConfigPath().empty() ? defaultSaveDir() : liveConfigPath().parent_path()); }

inline void saveLive() {
    if (liveConfigPath().empty()) return;
    (void)saveToFile(liveConfigPath(), liveBindings());
}

// ---- input translation ------------------------------------------------------
// The engine reads fixed physical keys. Custom bindings are applied by translating
// a physical key into the default key of the action it is bound to.

inline int defaultKeyForAction(int actionIndex) noexcept {
    if (actionIndex < 0 || actionIndex >= kActionCount) return 0;
    return actionInfos()[static_cast<std::size_t>(actionIndex)].defaultInput;
}

inline bool isMouseCode(int input) noexcept {
    return input == kMouseLeft || input == kMouseRight || input == kMouseMiddle;
}

// Translate a physical keyboard vk. Returns the vk the engine should see, or 0 if the
// key should be swallowed. Sets mouseOut to a mouse code if the key is bound to an
// action whose default is a mouse button (Fire / Scope).
inline int translateKeyDown(int vk, int& mouseOut) noexcept {
    mouseOut = 0;
    const KeyBindings& b = liveBindings();
    if (b.isDefault()) return vk;
    const int act = b.actionForKey(vk);
    if (act >= 0) {
        const int def = defaultKeyForAction(act);
        if (isMouseCode(def)) {
            mouseOut = def;
            return 0;
        }
        return def;
    }
    // Not bound to anything: if this physical key is some action's default key, swallow it
    // (that action moved elsewhere). Otherwise pass through.
    for (int i = 0; i < kActionCount; ++i) {
        const int def = defaultKeyForAction(i);
        if (!isMouseCode(def) && inputMatchesKey(def, vk)) return 0;
    }
    return vk;
}

// Translate a physical mouse button. Returns mouse code the engine should see (0 = none),
// or sets keyOut to a keyboard vk if the button is bound to a keyboard action.
inline int translateMouse(int mouseCode, int& keyOut) noexcept {
    keyOut = 0;
    const KeyBindings& b = liveBindings();
    if (b.isDefault()) return mouseCode;
    const int act = b.actionForMouse(mouseCode);
    if (act >= 0) {
        const int def = defaultKeyForAction(act);
        if (isMouseCode(def)) return def;
        keyOut = def;
        return 0;
    }
    return 0;
}

// Is the given action's bound input currently held? Used by polling sites
// (GetAsyncKeyState) for Claim, Map, Thermal, Call Box.
template <typename KeyDownFn, typename MouseDownFn>
inline bool actionHeld(KeyAction a, KeyDownFn keyDown, MouseDownFn mouseDown) {
    const int input = liveBindings().get(a);
    if (input == 0) return false;
    if (isMouseCode(input)) return mouseDown(input);
    if (keyDown(input)) return true;
    if (input == 0xA2 || input == 0xA3) return keyDown(0x11) && keyDown(input);
    return false;
}

// ---- KEYS tab layout (640x480 virtual units) --------------------------------
// Two columns of ten rows. Rows 0..17 are actions (column-major), row 18 = Jump
// (Space, fixed: the original has no jump), row 19 = Reset Defaults.
inline constexpr float kKeysTop = 186.0f;
inline constexpr float kKeysStep = 22.0f;
inline constexpr int kKeysRowsPerCol = 10;
inline constexpr int kKeysRowCount = 20;
inline constexpr int kKeysJumpRow = 18;
inline constexpr int kKeysResetRow = 19;

inline float keysColX(int col) noexcept { return 64.0f + static_cast<float>(col) * 280.0f; }

// Returns UI row under virtual point, or -1.
inline int hitTestKeysRow(float vx, float vy) noexcept {
    for (int r = 0; r < kKeysRowCount; ++r) {
        const int col = r / kKeysRowsPerCol;
        const int rowInCol = r % kKeysRowsPerCol;
        const float x = keysColX(col) - 8.0f;
        const float y = kKeysTop + static_cast<float>(rowInCol) * kKeysStep;
        if (vx >= x && vx <= x + 270.0f && vy >= y && vy < y + kKeysStep) return r;
    }
    return -1;
}

inline int actionIndexForRow(int row) noexcept {
    if (row < 0 || row >= kActionCount) return -1;
    return row;
}

} // namespace pp::keybind
