#include "bridge_core.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace pp::bridge {
namespace {
const char* const padNames[padControls] = {
    "A", "B", "X", "Y", "LB", "RB", "Back", "Start", "L3", "R3", "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "LT", "RT"};
const std::uint16_t masks[padControls] = {
    0x1000, 0x2000, 0x4000, 0x8000, 0x0100, 0x0200, 0x0020, 0x0010, 0x0040, 0x0080, 0x0001, 0x0002, 0x0004, 0x0008, 0, 0};

struct KeyName { const char* name; int dik; };
// DirectInput scan codes for the names config.cfg uses.
const KeyName keyNames[] = {
    {"esc", 0x01}, {"1", 0x02}, {"2", 0x03}, {"3", 0x04}, {"4", 0x05}, {"5", 0x06}, {"6", 0x07}, {"7", 0x08},
    {"8", 0x09}, {"9", 0x0A}, {"0", 0x0B}, {"minus", 0x0C}, {"equals", 0x0D}, {"backspace", 0x0E}, {"tab", 0x0F},
    {"q", 0x10}, {"w", 0x11}, {"e", 0x12}, {"r", 0x13}, {"t", 0x14}, {"y", 0x15}, {"u", 0x16}, {"i", 0x17},
    {"o", 0x18}, {"p", 0x19}, {"lbracket", 0x1A}, {"rbracket", 0x1B}, {"return", 0x1C}, {"lctrl", 0x1D},
    {"a", 0x1E}, {"s", 0x1F}, {"d", 0x20}, {"f", 0x21}, {"g", 0x22}, {"h", 0x23}, {"j", 0x24}, {"k", 0x25},
    {"l", 0x26}, {"semicolon", 0x27}, {"apostrophe", 0x28}, {"grave", 0x29}, {"lshift", 0x2A}, {"backslash", 0x2B},
    {"z", 0x2C}, {"x", 0x2D}, {"c", 0x2E}, {"v", 0x2F}, {"b", 0x30}, {"n", 0x31}, {"m", 0x32}, {"comma", 0x33},
    {"period", 0x34}, {"slash", 0x35}, {"rshift", 0x36}, {"lalt", 0x38}, {"space", 0x39}, {"capslock", 0x3A},
    {"f1", 0x3B}, {"f2", 0x3C}, {"f3", 0x3D}, {"f4", 0x3E}, {"f5", 0x3F}, {"f6", 0x40}, {"f7", 0x41}, {"f8", 0x42},
    {"f9", 0x43}, {"f10", 0x44}, {"f11", 0x57}, {"f12", 0x58}, {"rctrl", 0x9D}, {"ralt", 0xB8}, {"home", 0xC7},
    {"up", 0xC8}, {"pgup", 0xC9}, {"left", 0xCB}, {"right", 0xCD}, {"end", 0xCF}, {"down", 0xD0}, {"pgdn", 0xD1},
    {"insert", 0xD2}, {"delete", 0xD3}};

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}
bool number(const std::string& v, double& out) {
    char* end = nullptr;
    out = std::strtod(v.c_str(), &end);
    return end && *end == 0 && !v.empty() && std::isfinite(out);
}
bool boolean(const std::string& v, bool& out) {
    const auto l = lower(v);
    if (l == "1" || l == "true" || l == "on" || l == "yes") { out = true; return true; }
    if (l == "0" || l == "false" || l == "off" || l == "no") { out = false; return true; }
    return false;
}
float curveValue(const std::string& v, bool& ok) {
    const auto l = lower(v);
    ok = true;
    if (l == "linear") return 1;
    if (l == "quadratic") return 2;
    if (l == "cubic") return 3;
    double d = 0;
    ok = number(v, d) && d >= 1 && d <= 4;
    return float(d);
}
} // namespace

Settings::Settings() {
    const char* joy[padControls] = {"joy1", "joy2", "joy3", "joy4", "joy5", "joy6", "joy7", "joy8",
                                     "joy9", "joy10", "joy13", "joy14", "joy15", "joy16", "mouse2", "mouse1"};
    for (std::size_t i = 0; i < padControls; ++i) pad[i] = *parseTarget(joy[i]);
    moveForward = *parseTarget("bind:forward");
    moveBack = *parseTarget("bind:back");
    moveLeft = *parseTarget("bind:left");
    moveRight = *parseTarget("bind:right");
}

const char* padName(PadControl c) { return padNames[std::size_t(c)]; }
std::optional<PadControl> padFromName(const std::string& name) {
    for (std::size_t i = 0; i < padControls; ++i)
        if (lower(name) == lower(padNames[i])) return PadControl(i);
    return std::nullopt;
}
std::uint16_t xinputMask(PadControl c) { return masks[std::size_t(c)]; }

std::optional<int> dikFromName(const std::string& name) {
    const auto l = lower(name);
    for (const auto& k : keyNames) if (l == k.name) return k.dik;
    return std::nullopt;
}
std::string nameFromDik(int dik) {
    for (const auto& k : keyNames) if (k.dik == dik) return k.name;
    return {};
}

std::optional<Target> parseTarget(const std::string& text) {
    const auto t = lower(trim(text));
    Target r;
    if (t.empty() || t == "none") return r;
    if (t.rfind("bind:", 0) == 0 && t.size() > 5) {
        r.kind = TargetKind::Bind;
        r.command = trim(text).substr(5);
        return r;
    }
    if (t.rfind("key:", 0) == 0) {
        if (auto d = dikFromName(t.substr(4))) { r.kind = TargetKind::Key; r.code = *d; return r; }
        return std::nullopt;
    }
    auto num = [&](std::size_t prefix, int lo, int hi) -> std::optional<int> {
        const auto digits = t.substr(prefix);
        if (digits.empty() || digits.size() > 2 || !std::all_of(digits.begin(), digits.end(), ::isdigit)) return std::nullopt;
        const int n = std::stoi(digits);
        if (n < lo || n > hi) return std::nullopt;
        return n;
    };
    if (t.rfind("joy", 0) == 0) {
        if (auto n = num(3, 1, 32)) { r.kind = TargetKind::Joy; r.code = *n - 1; return r; }
        return std::nullopt;
    }
    if (t.rfind("mouse", 0) == 0) {
        if (auto n = num(5, 1, 3)) { r.kind = TargetKind::Mouse; r.code = *n - 1; return r; }
        return std::nullopt;
    }
    if (auto d = dikFromName(t)) { r.kind = TargetKind::Key; r.code = *d; return r; }
    return std::nullopt;
}

std::string targetText(const Target& t) {
    switch (t.kind) {
    case TargetKind::Joy: return "joy" + std::to_string(t.code + 1);
    case TargetKind::Mouse: return "mouse" + std::to_string(t.code + 1);
    case TargetKind::Key: return "key:" + nameFromDik(t.code);
    case TargetKind::Bind: return "bind:" + t.command;
    default: return "none";
    }
}

std::vector<std::string> parseIni(const std::string& text, Settings& s) {
    std::vector<std::string> warn;
    std::istringstream in(text);
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
        ++n;
        line = trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) { warn.push_back("line " + std::to_string(n) + ": no '='"); continue; }
        const auto key = lower(trim(line.substr(0, eq)));
        auto value = trim(line.substr(eq + 1));
        if (const auto c = value.find(" ;"); c != std::string::npos) value = trim(value.substr(0, c));
        double d = 0;
        bool b = false, ok = true;
        auto range = [&](float& f, double lo, double hi) { ok = number(value, d) && d >= lo && d <= hi; if (ok) f = float(d); };
        auto irange = [&](int& f, int lo, int hi) { ok = number(value, d) && d >= lo && d <= hi && d == std::floor(d); if (ok) f = int(d); };
        auto flag = [&](bool& f) { ok = boolean(value, b); if (ok) f = b; };
        if (key == "enabled") flag(s.enabled);
        else if (key == "pad_slot") irange(s.padSlot, -1, 3);
        else if (key == "move_mode") { const auto l = lower(value); ok = l == "keys" || l == "joystick"; if (ok) s.moveAsKeys = l == "keys"; }
        else if (key == "move_deadzone") range(s.moveDeadzone, 0, .9);
        else if (key == "move_key_press") range(s.moveKeyPress, .05, 1);
        else if (key == "move_key_release") range(s.moveKeyRelease, .01, 1);
        else if (key == "move_curve") { const float v = curveValue(value, ok); if (ok) s.moveCurve = v; }
        else if (key == "look_deadzone") range(s.lookDeadzone, 0, .9);
        else if (key == "look_outer_deadzone") range(s.lookOuterDeadzone, 0, .5);
        else if (key == "look_curve") { const float v = curveValue(value, ok); if (ok) s.lookCurve = v; }
        else if (key == "look_speed_x") range(s.lookSpeedX, 0, 20000);
        else if (key == "look_speed_y") range(s.lookSpeedY, 0, 20000);
        else if (key == "look_invert_y") flag(s.lookInvertY);
        else if (key == "mouse_scale_x") range(s.mouseScaleX, .05, 10);
        else if (key == "mouse_scale_y") range(s.mouseScaleY, .05, 10);
        else if (key == "mouse_invert_y") flag(s.mouseInvertY);
        else if (key == "scope_patch") flag(s.scopePatch);
        else if (key == "scope_percent_1") irange(s.scopePercent1, 1, 197);
        else if (key == "scope_percent_2") irange(s.scopePercent2, 1, 197);
        else if (key == "trigger_press") irange(s.triggerPress, 10, 100);
        else if (key == "trigger_release") irange(s.triggerRelease, 5, 95);
        else if (key == "rumble") flag(s.rumble);
        else if (key == "rumble_strength") range(s.rumbleStrength, 0, 1);
        else if (key == "rumble_on_fire") flag(s.rumbleOnFire);
        else if (key == "rumble_fire_ms") irange(s.rumbleFireMs, 0, 1000);
        else if (key.rfind("move_", 0) == 0 && (key == "move_forward" || key == "move_back" || key == "move_left" || key == "move_right")) {
            auto t = parseTarget(value);
            ok = t.has_value();
            if (ok) (key == "move_forward" ? s.moveForward : key == "move_back" ? s.moveBack : key == "move_left" ? s.moveLeft : s.moveRight) = *t;
        } else if (key.rfind("pad_", 0) == 0) {
            auto c = padFromName(key.substr(4));
            auto t = parseTarget(value);
            ok = c && t;
            if (ok) s.pad[std::size_t(*c)] = *t;
        } else { warn.push_back("line " + std::to_string(n) + ": unknown setting " + key); continue; }
        if (!ok) warn.push_back("line " + std::to_string(n) + ": bad value for " + key + ", kept default");
    }
    if (s.triggerRelease > s.triggerPress - 5) {
        warn.push_back("trigger_release must be at least 5 below trigger_press; using 40/55");
        s.triggerPress = 55; s.triggerRelease = 40;
    }
    if (s.moveKeyRelease >= s.moveKeyPress) {
        warn.push_back("move_key_release must be below move_key_press; using .40/.50");
        s.moveKeyPress = .5f; s.moveKeyRelease = .4f;
    }
    return warn;
}

std::string defaultIni() {
    const Settings s;
    std::ostringstream o;
    o << "; Primal Prey input bridge (dinput.dll). Delete this file to restore defaults.\n"
         "; See Docs/controls/SETTINGS.md for every setting.\n"
         "enabled=1\npad_slot=-1\n\n[left stick]\nmove_mode=keys\nmove_deadzone=0.20\n"
         "move_key_press=0.50\nmove_key_release=0.40\nmove_curve=linear\n"
         "move_forward=bind:forward\nmove_back=bind:back\nmove_left=bind:left\nmove_right=bind:right\n\n"
         "[right stick]\nlook_deadzone=0.16\nlook_outer_deadzone=0.02\nlook_curve=quadratic\n"
         "look_speed_x=1400\nlook_speed_y=900\nlook_invert_y=0\n\n"
         "[mouse]\nmouse_scale_x=1.0\nmouse_scale_y=1.0\nmouse_invert_y=0\n\n"
         "[scope]\nscope_patch=1\nscope_percent_1=43\nscope_percent_2=50\n\n"
         "[triggers]\ntrigger_press=55\ntrigger_release=40\n\n"
         "[rumble]\nrumble=1\nrumble_strength=0.6\nrumble_on_fire=1\nrumble_fire_ms=90\n\n"
         "[buttons] ; joyN = game bind joyN, mouseN, key:<name>, bind:<command> or none\n";
    for (std::size_t i = 0; i < padControls; ++i) o << "pad_" << padNames[i] << "=" << targetText(s.pad[i]) << "\n";
    return o.str();
}

std::vector<Bind> parseBinds(const std::string& cfg) {
    std::vector<Bind> out;
    std::istringstream in(cfg);
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (lower(line).rfind("bind ", 0) != 0) continue;
        std::size_t p = 5;
        while (p < line.size() && line[p] == ' ') ++p;
        const auto keyEnd = line.find(' ', p);
        if (keyEnd == std::string::npos) continue;
        Bind b;
        b.key = lower(line.substr(p, keyEnd - p));
        std::vector<std::string> fields;
        for (std::size_t q = keyEnd; fields.size() < 2;) {
            const auto a = line.find('"', q);
            if (a == std::string::npos) break;
            const auto z = line.find('"', a + 1);
            if (z == std::string::npos) break;
            fields.push_back(line.substr(a + 1, z - a - 1));
            q = z + 1;
        }
        if (fields.empty()) continue;
        b.command = fields[0];
        if (fields.size() > 1) b.second = fields[1];
        out.push_back(b);
    }
    return out;
}

std::optional<Target> resolve(const Target& t, const std::vector<Bind>& binds) {
    if (t.kind != TargetKind::Bind) return t;
    // Prefer a keyboard key, then a mouse button, then a joy button.
    for (int pass = 0; pass < 3; ++pass)
        for (const auto& b : binds) {
            if (lower(b.command) != lower(t.command)) continue;
            auto r = parseTarget(b.key);
            if (!r) continue;
            if ((pass == 0 && r->kind == TargetKind::Key) || (pass == 1 && r->kind == TargetKind::Mouse) ||
                (pass == 2 && r->kind == TargetKind::Joy)) return r;
        }
    return std::nullopt;
}

int scopeValue(int percent) {
    const long v = std::lround(129.0 * percent / 100.0);
    return int(std::clamp(v, 1L, 255L));
}

float shapeAxis(float v, float deadzone, float exponent) {
    const float m = std::abs(v);
    if (m <= deadzone) return 0;
    const float t = std::min(1.f, (m - deadzone) / (1 - deadzone));
    return std::copysign(std::pow(t, exponent), v);
}

Vec lookPerSecond(Vec stick, const Settings& s) {
    Vec v = pp::input::radial(stick, s.lookDeadzone);           // shared radial deadzone, rescaled to [0,1]
    const float m = std::hypot(v.x, v.y);
    if (m <= 0) return {};
    const float full = std::max(.01f, 1 - s.lookOuterDeadzone);
    const float t = std::min(1.f, m / full);
    const float scale = std::pow(t, s.lookCurve) / m;
    return {v.x * scale * s.lookSpeedX, v.y * scale * s.lookSpeedY};
}

int Fraction::take(double counts) {
    rest += counts;
    const double whole = std::trunc(rest);
    rest -= whole;
    return int(whole);
}

Mapper::Mapper(Settings s, const std::vector<Bind>& binds) : s_(std::move(s)) {
    for (std::size_t i = 0; i < padControls; ++i) pad_[i] = resolve(s_.pad[i], binds).value_or(Target{});
    const Target* m[4] = {&s_.moveForward, &s_.moveBack, &s_.moveLeft, &s_.moveRight};
    for (int i = 0; i < 4; ++i) move_[i] = resolve(*m[i], binds).value_or(Target{});
}

Output Mapper::update(const RawPad& pad, double seconds) {
    Output o;
    if (!s_.enabled || !pad.connected) { ltHeld_ = rtHeld_ = false; moveHeld_ = {}; return o; }
    auto set = [&](const Target& t) {
        if (t.kind == TargetKind::Joy) o.joy[t.code] = true;
        else if (t.kind == TargetKind::Key) o.keys[t.code] = true;
        else if (t.kind == TargetKind::Mouse) o.mouse[t.code] = true;
    };
    const pp::input::TriggerThresholds th{s_.triggerRelease, s_.triggerPress};
    const bool lt = th.down(pad.lt / 255.f, ltHeld_), rt = th.down(pad.rt / 255.f, rtHeld_);
    if (rt && !rtHeld_) {
        const auto& t = pad_[std::size_t(PadControl::RT)];
        o.firePressed = t.kind == TargetKind::Mouse && t.code == 0;
    }
    ltHeld_ = lt; rtHeld_ = rt;
    for (std::size_t i = 0; i < padControls; ++i) {
        const auto c = PadControl(i);
        const bool down = c == PadControl::LT ? lt : c == PadControl::RT ? rt : (pad.buttons & masks[i]) != 0;
        if (down) set(pad_[i]);
    }
    const Vec left{pp::input::axis(pad.lx), pp::input::axis(pad.ly)};
    const Vec mv = pp::input::radial(left, s_.moveDeadzone);
    o.moveX = shapeAxis(mv.x, 0, s_.moveCurve);
    o.moveY = shapeAxis(mv.y, 0, s_.moveCurve);
    if (s_.moveAsKeys) {
        const float comp[4] = {mv.y, -mv.y, -mv.x, mv.x}; // forward back left right
        for (int i = 0; i < 4; ++i) {
            moveHeld_[i] = comp[i] >= (moveHeld_[i] ? s_.moveKeyRelease : s_.moveKeyPress);
            if (moveHeld_[i]) set(move_[i]);
        }
    }
    Vec look = lookPerSecond({pp::input::axis(pad.rx), pp::input::axis(pad.ry)}, s_);
    if (s_.lookInvertY) look.y = -look.y;
    const double dt = std::clamp(seconds, 0.0, 0.1);
    o.lookX = fx_.take(look.x * dt);
    o.lookY = fy_.take(-look.y * dt);     // stick up = mouse up = negative counts
    return o;
}

std::vector<Event> rewriteMouse(const std::vector<Event>& real, int addX, int addY, MouseScaler& scaler,
                                const Settings& s, std::uint32_t time, std::uint32_t seq) {
    long x = 0, y = 0;
    bool sawX = false, sawY = false;
    std::uint32_t tx = time, ty = time, sx = seq, sy = seq;
    std::vector<Event> rest;
    for (const auto& e : real) {
        if (e.ofs == ofsX) { x += scaler.scaleX(std::int32_t(e.data), s); sawX = true; tx = e.time; sx = e.seq; }
        else if (e.ofs == ofsY) { y += scaler.scaleY(std::int32_t(e.data), s); sawY = true; ty = e.time; sy = e.seq; }
        else rest.push_back(e);
    }
    x += addX; y += addY;
    std::vector<Event> out;
    if (x || sawX) if (x) out.push_back({ofsX, std::uint32_t(std::int32_t(x)), tx, sx});
    if (y || sawY) if (y) out.push_back({ofsY, std::uint32_t(std::int32_t(y)), ty, sy});
    out.insert(out.end(), rest.begin(), rest.end());
    return out;
}

JoyState joyState(const Output& o, const Settings& s, const std::array<JoyRange, 8>& r) {
    JoyState j{};
    auto center = [](const JoyRange& g) { return std::int32_t((std::int64_t(g.min) + g.max) / 2); };
    auto scale = [&](const JoyRange& g, float v) {
        const double c = (double(g.min) + g.max) / 2, h = (double(g.max) - g.min) / 2;
        if (v == 0) return center(g);
        return std::int32_t(std::lround(c + std::clamp(v, -1.f, 1.f) * h));
    };
    std::int32_t* axes[8] = {&j.lX, &j.lY, &j.lZ, &j.lRx, &j.lRy, &j.lRz, &j.slider[0], &j.slider[1]};
    for (int i = 0; i < 8; ++i) *axes[i] = center(r[i]);
    if (!s.moveAsKeys) { j.lX = scale(r[0], o.moveX); j.lY = scale(r[1], -o.moveY); } // DirectInput +Y is down
    for (auto& p : j.pov) p = 0xFFFFFFFFu;
    for (int i = 0; i < 32; ++i) j.buttons[i] = o.joy[i] ? 0x80 : 0;
    return j;
}

void Rumble::effect(int id, float strength, std::uint64_t untilMs) {
    effects_.erase(std::remove_if(effects_.begin(), effects_.end(), [&](const Fx& f) { return f.id == id; }), effects_.end());
    if (untilMs) effects_.push_back({id, std::clamp(strength, 0.f, 1.f), untilMs});
}
void Rumble::fire(std::uint64_t now, const Settings& s) {
    if (s.rumble && s.rumbleOnFire) pulseUntil_ = now + std::uint64_t(s.rumbleFireMs);
}
float Rumble::value(std::uint64_t now, const Settings& s) {
    if (!s.rumble) return 0;
    float v = now < pulseUntil_ ? 1.f : 0.f;
    effects_.erase(std::remove_if(effects_.begin(), effects_.end(), [&](const Fx& f) { return f.until <= now; }), effects_.end());
    for (const auto& f : effects_) v = std::max(v, f.strength);
    return v * s.rumbleStrength;
}

const std::array<PushSite, 4>& scopeSites() {
    static const std::array<PushSite, 4> sites{{
        {0x00440DD8, 0x005F1D10, 1},  // "utility mousesensitivity 55"
        {0x00440EB3, 0x005F1D2C, 2},  // "utility mousesensitivity 65"
        {0x00440F8A, 0x005F1D48, 0},  // "utility mousesensitivity 129"
        {0x0047BB83, 0x005F63B0, 0},  // "utility mousesensitivity 129"
    }};
    return sites;
}

std::string scopeCommand(int which, const Settings& s) {
    const int v = which == 0 ? 129 : scopeValue(which == 1 ? s.scopePercent1 : s.scopePercent2);
    return "utility mousesensitivity " + std::to_string(v);
}

} // namespace pp::bridge
