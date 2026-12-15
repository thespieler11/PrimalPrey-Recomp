#pragma once
// Primal Prey input bridge: pure mapping logic shared by the dinput.dll proxy
// and its tests. Nothing here touches COM, XInput or the game process.
#include "input.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pp::bridge {

using pp::input::Vec;

// XInput controls in the order of the default joy button numbers.
enum class PadControl { A, B, X, Y, LB, RB, Back, Start, L3, R3, Up, Down, Left, Right, LT, RT, Count };
constexpr std::size_t padControls = static_cast<std::size_t>(PadControl::Count);
const char* padName(PadControl c);
std::optional<PadControl> padFromName(const std::string& name);

enum class TargetKind { None, Joy, Key, Mouse, Bind };
struct Target {
    TargetKind kind = TargetKind::None;
    int code = 0;          // Joy: button 0-31, Key: DIK code, Mouse: button 0-2
    std::string command;   // Bind: game command resolved through config.cfg
    bool operator==(const Target& o) const { return kind == o.kind && code == o.code && command == o.command; }
};
std::optional<Target> parseTarget(const std::string& text);
std::string targetText(const Target& t);
// Game key names as written by config.cfg ("w", "lshift", "return", "f1"...).
std::optional<int> dikFromName(const std::string& name);
std::string nameFromDik(int dik);

struct Settings {
    bool enabled = true;
    int padSlot = -1;                  // -1 = first connected XInput slot
    // Left stick
    bool moveAsKeys = true;            // false = feed the game's joystick X/Y axes
    float moveDeadzone = .20f;
    float moveKeyPress = .50f, moveKeyRelease = .40f;
    float moveCurve = 1.0f;            // response exponent for joystick mode
    // Right stick -> mouse counts
    float lookDeadzone = .16f;
    float lookOuterDeadzone = .02f;    // top of travel treated as full
    float lookCurve = 2.0f;            // 1 linear, 2 quadratic, 3 cubic
    float lookSpeedX = 1400, lookSpeedY = 900; // mouse counts per second at full tilt
    bool lookInvertY = false;
    // Mouse
    float mouseScaleX = 1, mouseScaleY = 1;
    bool mouseInvertY = false;
    // Scope / zoom: percent of hip sensitivity written to the game's own
    // "utility mousesensitivity" commands. 43/50 reproduce 55/65 of 129.
    bool scopePatch = true;
    int scopePercent1 = 43, scopePercent2 = 50;
    // Triggers
    int triggerPress = 55, triggerRelease = 40;
    // Rumble
    bool rumble = true;
    float rumbleStrength = .6f;
    bool rumbleOnFire = true;
    int rumbleFireMs = 90;
    std::array<Target, padControls> pad{};
    Target moveForward, moveBack, moveLeft, moveRight;
    Settings();
};
// Returns warnings for unknown keys or bad values; valid lines still apply.
std::vector<std::string> parseIni(const std::string& text, Settings& s);
std::string defaultIni();

struct Bind { std::string key, command, second; };
std::vector<Bind> parseBinds(const std::string& cfg);
// Turns Bind targets into the first key, mouse or joy input bound to the command.
std::optional<Target> resolve(const Target& t, const std::vector<Bind>& binds);

// The game's utility command, scaled from hip 129 (clamped 1-255).
int scopeValue(int percent);

struct RawPad {
    bool connected = false;
    std::uint16_t buttons = 0;         // XINPUT_GAMEPAD wButtons
    std::uint8_t lt = 0, rt = 0;
    std::int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};
std::uint16_t xinputMask(PadControl c); // 0 for triggers

Vec lookPerSecond(Vec stick, const Settings& s);
float shapeAxis(float v, float deadzone, float exponent);

// Accumulates fractional counts so slow stick motion is never lost.
struct Fraction {
    double rest = 0;
    int take(double counts);
};

struct Output {
    std::array<bool, 32> joy{};
    std::array<bool, 256> keys{};
    std::array<bool, 3> mouse{};
    int lookX = 0, lookY = 0;          // mouse counts this step, +Y = down
    float moveX = 0, moveY = 0;        // shaped left stick, +Y = up
    bool firePressed = false;
};

class Mapper {
public:
    explicit Mapper(Settings s = {}, const std::vector<Bind>& binds = {});
    Output update(const RawPad& pad, double seconds);
    const Settings& settings() const { return s_; }
    const std::array<Target, padControls>& resolved() const { return pad_; }
private:
    Settings s_;
    std::array<Target, padControls> pad_{};
    std::array<Target, 4> move_{};
    bool ltHeld_ = false, rtHeld_ = false;
    std::array<bool, 4> moveHeld_{};
    Fraction fx_, fy_;
};

struct MouseScaler {
    Fraction x, y;
    int scaleX(int raw, const Settings& s) { return x.take(raw * double(s.mouseScaleX)); }
    int scaleY(int raw, const Settings& s) { return y.take(raw * double(s.mouseScaleY) * (s.mouseInvertY ? -1 : 1)); }
};

// DIDEVICEOBJECTDATA fields the game reads (cbObjectData 16).
struct Event { std::uint32_t ofs = 0, data = 0, time = 0, seq = 0; };
constexpr std::uint32_t ofsX = 0, ofsY = 4, ofsButton0 = 12;
// One X and one Y event (scaled real + injected), then the remaining events in order.
std::vector<Event> rewriteMouse(const std::vector<Event>& real, int addX, int addY, MouseScaler& scaler,
                                const Settings& s, std::uint32_t time, std::uint32_t seq);

// Press/release transitions for injected buttons or keys.
template<std::size_t N> struct Edges {
    std::array<bool, N> held{};
    std::vector<std::pair<int, bool>> update(const std::array<bool, N>& want) {
        std::vector<std::pair<int, bool>> out;
        for (std::size_t i = 0; i < N; ++i)
            if (want[i] != held[i]) { held[i] = want[i]; out.push_back({int(i), want[i]}); }
        return out;
    }
};

struct JoyRange { std::int32_t min = 0, max = 65535; };
#pragma pack(push, 4)
struct JoyState {                      // DIJOYSTATE layout
    std::int32_t lX, lY, lZ, lRx, lRy, lRz;
    std::int32_t slider[2];
    std::uint32_t pov[4];
    std::uint8_t buttons[32];
};
#pragma pack(pop)
static_assert(sizeof(JoyState) == 80, "DIJOYSTATE is 80 bytes");
JoyState joyState(const Output& o, const Settings& s, const std::array<JoyRange, 8>& ranges);

// Rumble from DirectInput effects plus a short pulse on fire.
class Rumble {
public:
    void effect(int id, float strength, std::uint64_t untilMs);  // untilMs 0 = stop
    void stopAll() { effects_.clear(); }
    void fire(std::uint64_t nowMs, const Settings& s);
    float value(std::uint64_t nowMs, const Settings& s);
private:
    struct Fx { int id; float strength; std::uint64_t until; };
    std::vector<Fx> effects_;
    std::uint64_t pulseUntil_ = 0;
};

// In-memory retarget of the game's scope sensitivity commands.
struct PushSite { std::uint32_t va; std::uint32_t original; int which; }; // which: 0 hip, 1 zoom 1, 2 zoom 2
const std::array<PushSite, 4>& scopeSites();
// Checks "68 <imm32>" at every site; read(va, n) returns bytes or empty.
template<class Read> bool scopeSitesMatch(Read read) {
    for (const auto& site : scopeSites()) {
        auto b = read(site.va, 5);
        if (b.size() != 5 || b[0] != 0x68) return false;
        std::uint32_t imm = b[1] | (b[2] << 8) | (b[3] << 16) | (std::uint32_t(b[4]) << 24);
        if (imm != site.original) return false;
    }
    return true;
}
std::string scopeCommand(int which, const Settings& s);

} // namespace pp::bridge
