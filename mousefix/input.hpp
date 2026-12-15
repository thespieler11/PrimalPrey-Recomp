#pragma once

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace pp::input {

struct Vec { float x = 0, y = 0; };

enum class Control {
    South, East, West, North, Start, Back, L3, R3, LB, RB, Up, Down, Left, Right, LT, RT,
    W, A, S, D, Shift, Ctrl, Esc, Tab, F1, Enter, Mouse1, Mouse2,
    ArrowUp, ArrowDown, ArrowLeft, ArrowRight,
    R, Q, F, E, Digit1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9, Digit0,
    M, C, X, I, B, T, N, Count
};
enum class Action {
    None, Forward, Backward, Left, Right, Walk, Crouch, Primary, Secondary,
    Mission, Help, Pause, Settings, Confirm, Cancel,
    // Opaque legacy binding IDs. The controller shim emits actions, never keys.
    LegacyR, LegacyQ, LegacyF, LegacyE, LegacyM, LegacyB,
    Slot1, Slot2, Slot3, Slot4, Slot5, Slot6, Slot7, Slot8, Slot9, Slot10,
    LegacyC, LegacyX, LegacyI, LegacyT, LegacyN,
    LookLeft, LookRight, LookUp, LookDown, Count
};

template<class T> constexpr std::size_t index(T value) {
    return static_cast<std::size_t>(value);
}
using Buttons = std::bitset<index(Control::Count)>;
static_assert(index(Control::Count) <= 64, "Monitor button masks use 64-bit integers");
using Actions = std::bitset<index(Action::Count)>;
using Bindings = std::array<Action, index(Control::Count)>;

enum class StickCurve { Linear, Quadratic, Cubic };

struct StickSettings {
    float moveDeadzone = .20f, lookDeadzone = .16f;
    float yawPerSecond = 180, pitchPerSecond = 120;
    bool invertStickY = false, swapSticks = false;
    StickCurve moveCurve = StickCurve::Linear, lookCurve = StickCurve::Linear;
};

struct TriggerThresholds {
    int release = 40, press = 55; // percentages, at least five points apart
    bool valid() const { return release >= 5 && press >= 10 && press <= 100 && release <= press - 5; }
    bool released(float travel) const { return travel < release / 100.f; }
    bool down(float travel, bool held) const { return travel >= (held ? release : press) / 100.f; }
};

struct TriggerSettings {
    TriggerThresholds left, right;
    bool released(float lt, float rt) const { return left.released(lt) && right.released(rt); }
};

struct Profile : StickSettings {
    Bindings bindings{};
    TriggerSettings triggers;
    float mouseDegreesPerCount = .08f;
    std::optional<float> mousePitchDegreesPerCount; // defaults to the horizontal sensitivity
    bool invertMouseY = false;
    Profile() : Profile(StickSettings{}) {}
    explicit Profile(StickSettings sticks);
};

// One selected device per session. Positive Y means up, triggers are in [0,1].
struct Pad {
    bool connected = false;
    Vec left, right;
    float lt = 0, rt = 0;
    Buttons buttons;
    // Discovery and paused menus only. Extra buttons have no action binding.
    bool unmappedButtonHeld = false;
};
struct Sample {
    Pad pad;
    Buttons desktop;
    Vec mouse; // relative counts accumulated once per step, positive Y up
    bool focused = true;
};
struct Frame {
    Vec movement, lookDegrees;
    Actions held, pressed;
    bool requestPause = false;

    static Frame pauseShortcut(bool settings) {
        Frame result;
        result.requestPause = true;
        result.pressed.set(index(settings ? Action::Settings : Action::Pause));
        result.held = result.pressed;
        return result;
    }
};

float axis(std::int16_t value);
Vec radial(Vec stick, float deadzone, StickCurve curve = StickCurve::Linear);
struct StickOutput { Vec movement, lookPerSecond; };
// Physical sides, even when the player swaps movement and look.
struct AnalogRest {
    bool leftCentered, rightCentered, ltReleased, rtReleased;
    bool centered() const { return leftCentered && rightCentered; }
    bool released() const { return ltReleased && rtReleased; }
    bool atRest() const { return centered() && released(); }
};
AnalogRest analogRest(const Pad& pad, const StickSettings& sticks, const TriggerSettings& triggers);
bool sticksCentered(const Pad& pad, const StickSettings& settings);
StickOutput mapSticks(const Pad& pad, const StickSettings& settings);

class Mapper {
public:
    explicit Mapper(Profile profile = {});
    // Call on context/profile/device changes, including a transient focus loss
    // between samples. The host owns pause and explicit resume.
    void reset();
    bool armed() const { return armed_; }
    Action binding(Control key) const { return profile_.bindings.at(index(key)); }
    const StickSettings& sticks() const { return profile_; }
    // Whether the latest sample satisfies the rearm gate.
    bool neutral() const { return neutral_; }
    // Optional ordered gamepad events between snapshots. Only update()
    // emits actions and supplies the final held state and neutral check.
    void noteButton(Control button, bool down);
    void noteDesktopButton(Control button, bool down);
    void noteTrigger(Control trigger, float travel);
    Frame update(const Sample& sample, float seconds);
private:
    Profile profile_;
    void transition(Control control, bool down);
    Buttons physical_;
    Actions held_, pending_;
    bool armed_ = false, neutral_ = false, wasFocused_ = true, wasConnected_ = false;
    bool lt_ = false, rt_ = false;
};

enum class MenuEvent { None, Up, Down, Left, Right, Confirm, Cancel };

// Separate from gameplay so the input that opened a menu can't confirm an item.
class Menu {
public:
    explicit Menu(StickSettings sticks = {});
    void reset();
    bool armed() const { return mapper_.armed(); }
    bool repeated() const { return repeated_; } // last update emitted an auto-repeat
    MenuEvent update(const Sample& sample, float seconds);
private:
    Mapper mapper_;
    MenuEvent direction_ = MenuEvent::None;
    bool stickHeld_ = false;
    bool repeated_ = false;
    double repeatIn_ = 0;
};

} // namespace pp::input
