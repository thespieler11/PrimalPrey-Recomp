#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace pp::app {

// Unified portable M5 action-binding table, mouse/scope sensitivity scaling,
// stance/weapon/equipment/radar toggles, and pause/focus-loss input release.
//
// Original binary string references (_local_disasm/strings_gameplay.txt):
//   - 0x005EEBE8: "game_autoreload"
//   - 0x005EEE38: "cl_scopeindex"
//   - 0x005EEE5C: "cl_fov"
//   - 0x005EF57C: "crouch"
//   - 0x005EF620: "reload"
//   - 0x005F2EEC: "Sprint"
//   - 0x005F7348: "Fire Weapon"
//   - 0x005F7354: "Reload Weapon" (0x005F7450: "reload")
//   - 0x005F7364: "Next Weapon"
//   - 0x005F7398: "Walk Forward"
//   - 0x005F73A8: "Walk Backwards"
//   - 0x005F73B8: "Walk Left"
//   - 0x005F73C4: "Walk Right"
//   - 0x005F73D0: "Crouch" (0x005F7494: "crouch")
//   - 0x005F742C: "Mission Re-Cap" (0x005F7514: "showmission")

enum class AppAction : std::uint8_t {
    MoveForward = 0,
    MoveBackward = 1,
    MoveLeft = 2,
    MoveRight = 3,
    Crouch = 4,
    Sprint = 5,
    PrimaryFire = 6,
    SecondaryAim = 7,
    Reload = 8,
    Slot1 = 9,
    Slot2 = 10,
    Slot3 = 11,
    Slot4 = 12,
    Slot5 = 13,
    Slot6 = 14,
    NextWeapon = 15,
    PrevWeapon = 16,
    ToggleEquipment = 17,
    ToggleRadar = 18,
    ToggleMissionInfo = 19,
    Pause = 20,
    Confirm = 21,
    Cancel = 22,
    Count = 23,
};

enum class AppKey : std::uint16_t {
    None = 0,
    W, A, S, D,
    Up, Down, Left, Right,
    LeftShift, LeftCtrl, C,
    R, Q, E, F, Tab, M,
    Digit1, Digit2, Digit3, Digit4, Digit5, Digit6,
    Escape, Enter, Space,
    BracketLeft, BracketRight, B,
};

enum class AppMouseBtn : std::uint8_t {
    None = 0,
    Left = 1,
    Right = 2,
    Middle = 3,
    WheelUp = 4,
    WheelDown = 5,
};

enum class AppPadBtn : std::uint8_t {
    None = 0,
    South, East, West, North,
    LB, RB, LT, RT,
    L3, R3, Start, Back,
    DPadUp, DPadDown, DPadLeft, DPadRight,
};

struct ActionBinding {
    AppAction action = AppAction::MoveForward;
    AppKey primaryKey = AppKey::None;
    AppKey secondaryKey = AppKey::None;
    AppMouseBtn mouse = AppMouseBtn::None;
    AppPadBtn pad = AppPadBtn::None;
};

constexpr std::size_t kAppActionCount = static_cast<std::size_t>(AppAction::Count);
constexpr int kMinWeaponSlot = 1;
constexpr int kMaxWeaponSlot = 6;
constexpr double kDegToRad = 3.14159265358979323846 / 180.0;

// PLACEHOLDER: pending original binary parity
// Default sensitivity, deadzone, and key/pad binding layout are clean-room
// M5 shell defaults aligned with Native/input/walk_input.hpp conventions.
inline std::array<ActionBinding, kAppActionCount> makeDefaultBindings() noexcept {
    std::array<ActionBinding, kAppActionCount> b{};
    auto set = [&](AppAction act, AppKey k1, AppKey k2, AppMouseBtn m, AppPadBtn p) {
        b[static_cast<std::size_t>(act)] = ActionBinding{act, k1, k2, m, p};
    };
    set(AppAction::MoveForward,       AppKey::W,            AppKey::Up,           AppMouseBtn::None,      AppPadBtn::None);
    set(AppAction::MoveBackward,      AppKey::S,            AppKey::Down,         AppMouseBtn::None,      AppPadBtn::None);
    set(AppAction::MoveLeft,          AppKey::A,            AppKey::Left,         AppMouseBtn::None,      AppPadBtn::None);
    set(AppAction::MoveRight,         AppKey::D,            AppKey::Right,        AppMouseBtn::None,      AppPadBtn::None);
    set(AppAction::Crouch,            AppKey::LeftCtrl,     AppKey::None,         AppMouseBtn::None,      AppPadBtn::East);
    set(AppAction::Sprint,            AppKey::LeftShift,    AppKey::None,         AppMouseBtn::None,      AppPadBtn::L3);
    set(AppAction::PrimaryFire,       AppKey::None,         AppKey::None,         AppMouseBtn::Left,      AppPadBtn::RT);
    set(AppAction::SecondaryAim,      AppKey::None,         AppKey::None,         AppMouseBtn::Right,     AppPadBtn::LT);
    set(AppAction::Reload,            AppKey::R,            AppKey::None,         AppMouseBtn::None,      AppPadBtn::West);
    set(AppAction::Slot1,             AppKey::Digit1,       AppKey::None,         AppMouseBtn::None,      AppPadBtn::None);
    set(AppAction::Slot2,             AppKey::Digit2,       AppKey::None,         AppMouseBtn::None,      AppPadBtn::None);
    set(AppAction::Slot3,             AppKey::Digit3,       AppKey::None,         AppMouseBtn::None,      AppPadBtn::None);
    set(AppAction::Slot4,             AppKey::Digit4,       AppKey::None,         AppMouseBtn::None,      AppPadBtn::None);
    set(AppAction::Slot5,             AppKey::Digit5,       AppKey::None,         AppMouseBtn::None,      AppPadBtn::None);
    set(AppAction::Slot6,             AppKey::Digit6,       AppKey::None,         AppMouseBtn::None,      AppPadBtn::None);
    set(AppAction::NextWeapon,        AppKey::BracketRight, AppKey::E,            AppMouseBtn::WheelUp,   AppPadBtn::RB);
    set(AppAction::PrevWeapon,        AppKey::BracketLeft,  AppKey::None,         AppMouseBtn::WheelDown, AppPadBtn::LB);
    set(AppAction::ToggleEquipment,   AppKey::B,            AppKey::None,         AppMouseBtn::Middle,    AppPadBtn::North);
    set(AppAction::ToggleRadar,       AppKey::M,            AppKey::Tab,          AppMouseBtn::None,      AppPadBtn::DPadUp);
    set(AppAction::ToggleMissionInfo, AppKey::F,            AppKey::None,         AppMouseBtn::None,      AppPadBtn::Back);
    set(AppAction::Pause,             AppKey::Escape,       AppKey::None,         AppMouseBtn::None,      AppPadBtn::Start);
    set(AppAction::Confirm,           AppKey::Enter,        AppKey::Space,        AppMouseBtn::None,      AppPadBtn::South);
    set(AppAction::Cancel,            AppKey::Escape,       AppKey::None,         AppMouseBtn::None,      AppPadBtn::East);
    return b;
}

class ActionBindingTable {
public:
    ActionBindingTable() noexcept : bindings_(makeDefaultBindings()) {}

    const ActionBinding& get(AppAction action) const noexcept {
        return bindings_[static_cast<std::size_t>(action)];
    }

    void resetDefaults() noexcept {
        bindings_ = makeDefaultBindings();
    }

    void bindKey(AppAction action, AppKey key, bool secondary = false) noexcept {
        if (key != AppKey::None) {
            for (auto& entry : bindings_) {
                if (entry.action == action) {
                    continue;
                }
                if (entry.primaryKey == key) {
                    entry.primaryKey = AppKey::None;
                }
                if (entry.secondaryKey == key) {
                    entry.secondaryKey = AppKey::None;
                }
            }
        }
        auto& target = bindings_[static_cast<std::size_t>(action)];
        if (secondary) {
            target.secondaryKey = key;
        } else {
            target.primaryKey = key;
        }
    }

    void bindMouse(AppAction action, AppMouseBtn button) noexcept {
        if (button != AppMouseBtn::None) {
            for (auto& entry : bindings_) {
                if (entry.action != action && entry.mouse == button) {
                    entry.mouse = AppMouseBtn::None;
                }
            }
        }
        bindings_[static_cast<std::size_t>(action)].mouse = button;
    }

    void bindPad(AppAction action, AppPadBtn button) noexcept {
        if (button != AppPadBtn::None) {
            for (auto& entry : bindings_) {
                if (entry.action != action && entry.pad == button) {
                    entry.pad = AppPadBtn::None;
                }
            }
        }
        bindings_[static_cast<std::size_t>(action)].pad = button;
    }

    const std::array<ActionBinding, kAppActionCount>& all() const noexcept {
        return bindings_;
    }

    // Replaces the full binding table verbatim (preserving intentional shared bindings
    // across gameplay and menu contexts, such as Pause/Cancel on Escape).
    void setAll(const std::array<ActionBinding, kAppActionCount>& bindings) noexcept {
        bindings_ = bindings;
        for (std::size_t i = 0; i < kAppActionCount; ++i) {
            bindings_[i].action = static_cast<AppAction>(i);
        }
    }

private:
    std::array<ActionBinding, kAppActionCount> bindings_{};
};

// PLACEHOLDER: pending original binary parity
// Default player sensitivity, stick rates, and zoom scaling values are native defaults.
struct SensitivitySettings {
    float mouseYawDegPerCount = 0.08f;
    float mousePitchDegPerCount = 0.08f;
    bool invertMouseY = false;
    bool invertStickY = false;
    float stickYawDegPerSec = 180.0f;
    float stickPitchDegPerSec = 120.0f;
    float moveDeadzone = 0.20f;
    float lookDeadzone = 0.16f;
    float scopeZoomSensMultiplier = 0.5f; // applied while SecondaryAim / zoomed
    bool toggleCrouch = false;
    bool toggleSprint = false;
    bool autoReload = true; // matches game_autoreload cvar name (0x005EEBE8)
};

inline float clampSensitivity(float v, float lo, float hi) noexcept {
    if (!std::isfinite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline SensitivitySettings sanitizeSensitivity(const SensitivitySettings& in) noexcept {
    SensitivitySettings out = in;
    out.mouseYawDegPerCount = clampSensitivity(in.mouseYawDegPerCount, 0.005f, 2.0f);
    out.mousePitchDegPerCount = clampSensitivity(in.mousePitchDegPerCount, 0.005f, 2.0f);
    out.stickYawDegPerSec = clampSensitivity(in.stickYawDegPerSec, 15.0f, 720.0f);
    out.stickPitchDegPerSec = clampSensitivity(in.stickPitchDegPerSec, 15.0f, 720.0f);
    out.moveDeadzone = clampSensitivity(in.moveDeadzone, 0.0f, 0.75f);
    out.lookDeadzone = clampSensitivity(in.lookDeadzone, 0.0f, 0.75f);
    out.scopeZoomSensMultiplier = clampSensitivity(in.scopeZoomSensMultiplier, 0.05f, 1.0f);
    return out;
}

struct RawFrameInput {
    std::uint64_t keyMask = 0;      // bit (1ULL << static_cast<uint64_t>(AppKey))
    std::uint16_t mouseMask = 0;    // bit (1U << static_cast<uint16_t>(AppMouseBtn))
    std::uint32_t padMask = 0;      // bit (1U << static_cast<uint32_t>(AppPadBtn))
    float mouseDeltaX = 0.0f;       // +X right (raw counts)
    float mouseDeltaY = 0.0f;       // +Y up (raw counts)
    float moveStickX = 0.0f;        // [-1, +1]
    float moveStickY = 0.0f;        // [-1, +1]
    float lookStickX = 0.0f;        // [-1, +1]
    float lookStickY = 0.0f;        // [-1, +1]
    std::int32_t wheelNotches = 0;  // + up / - down full WHEEL_DELTA notches this frame
    bool focused = true;
    bool padConnected = false;

    void setKey(AppKey key, bool down = true) noexcept {
        if (key == AppKey::None) return;
        const std::uint64_t bit = 1ULL << static_cast<std::uint64_t>(key);
        if (down) keyMask |= bit; else keyMask &= ~bit;
    }

    void setMouse(AppMouseBtn btn, bool down = true) noexcept {
        if (btn == AppMouseBtn::None) return;
        const std::uint16_t bit = static_cast<std::uint16_t>(1U << static_cast<std::uint16_t>(btn));
        if (down) mouseMask |= bit; else mouseMask = static_cast<std::uint16_t>(mouseMask & ~bit);
    }

    void setPad(AppPadBtn btn, bool down = true) noexcept {
        if (btn == AppPadBtn::None) return;
        const std::uint32_t bit = 1U << static_cast<std::uint32_t>(btn);
        if (down) padMask |= bit; else padMask &= ~bit;
    }

    bool hasKey(AppKey key) const noexcept {
        return key != AppKey::None && (keyMask & (1ULL << static_cast<std::uint64_t>(key))) != 0;
    }

    bool hasMouse(AppMouseBtn btn) const noexcept {
        return btn != AppMouseBtn::None && (mouseMask & (1U << static_cast<std::uint16_t>(btn))) != 0;
    }

    bool hasPad(AppPadBtn btn) const noexcept {
        return padConnected && btn != AppPadBtn::None &&
               (padMask & (1U << static_cast<std::uint32_t>(btn))) != 0;
    }
};

struct FrameInputSnapshot {
    float moveRight = 0.0f;         // [-1, +1]
    float moveForward = 0.0f;       // [-1, +1]
    float lookYawDeltaRad = 0.0f;   // + turns right
    float lookPitchDeltaRad = 0.0f; // + tilts up
    bool crouch = false;
    bool sprint = false;
    bool primaryFire = false;
    bool secondaryAim = false;
    bool reloadPressed = false;
    bool pausePressed = false;
    bool confirmPressed = false;
    bool cancelPressed = false;
    bool equipmentActive = false;
    bool radarEnabled = false;
    bool missionInfoVisible = false;
    int activeWeaponSlot = 1;
    bool released = false;
};

namespace controls_detail {

inline void applyRadialDeadzone(float inX, float inY, float dz, float& outX, float& outY) noexcept {
    outX = 0.0f;
    outY = 0.0f;
    if (!std::isfinite(inX) || !std::isfinite(inY)) return;
    if (!std::isfinite(dz)) {
        if (dz > 0.0f) return;
        dz = 0.0f;
    } else if (dz < 0.0f) {
        dz = 0.0f;
    } else if (dz >= 1.0f) {
        return;
    }
    const float lenSq = inX * inX + inY * inY;
    if (lenSq <= 0.0f) return;
    const float len = std::sqrt(lenSq);
    if (len <= dz) return;
    const float clamped = len > 1.0f ? 1.0f : len;
    const float scaled = (clamped - dz) / (1.0f - dz);
    outX = (inX / len) * scaled;
    outY = (inY / len) * scaled;
}

inline void clampUnitDisk(float& x, float& y) noexcept {
    if (!std::isfinite(x)) x = 0.0f;
    if (!std::isfinite(y)) y = 0.0f;
    const float lenSq = x * x + y * y;
    if (lenSq > 1.0f) {
        const float inv = 1.0f / std::sqrt(lenSq);
        x *= inv;
        y *= inv;
    }
}

} // namespace controls_detail

class ControlsState {
public:
    explicit ControlsState(const SensitivitySettings& settings = SensitivitySettings{}) noexcept
        : settings_(sanitizeSensitivity(settings)) {}

    ActionBindingTable& bindings() noexcept { return bindings_; }
    const ActionBindingTable& bindings() const noexcept { return bindings_; }

    const SensitivitySettings& settings() const noexcept { return settings_; }
    void setSettings(const SensitivitySettings& settings) noexcept {
        settings_ = sanitizeSensitivity(settings);
        if (!settings_.toggleCrouch) crouchLatched_ = false;
        if (!settings_.toggleSprint) sprintLatched_ = false;
    }

    int activeWeaponSlot() const noexcept { return activeWeaponSlot_; }
    bool radarEnabled() const noexcept { return radarEnabled_; }
    bool equipmentActive() const noexcept { return equipmentActive_; }
    bool missionInfoVisible() const noexcept { return missionInfoVisible_; }
    bool crouchLatched() const noexcept { return crouchLatched_; }
    bool sprintLatched() const noexcept { return sprintLatched_; }

    // Clears all transient held/edge/toggle-stance state on pause or focus loss.
    // Persistent HUD preferences (radarEnabled_, activeWeaponSlot_) are preserved.
    void releaseAll() noexcept {
        prevHeld_.fill(false);
        crouchLatched_ = false;
        sprintLatched_ = false;
    }

    // Re-latches currently held raw inputs into edge tracking without emitting
    // rising edges, so keys still held across a focused pause/resume transition
    // (e.g. Reload or Pause) do not spuriously re-trigger on the next frame.
    void syncHeldFromRaw(const RawFrameInput& raw) noexcept {
        if (!raw.focused) {
            prevHeld_.fill(false);
            return;
        }
        for (std::size_t i = 0; i < kAppActionCount; ++i) {
            prevHeld_[i] = actionHeld(raw, static_cast<AppAction>(i));
        }
    }

    void resetAll() noexcept {
        releaseAll();
        activeWeaponSlot_ = 1;
        radarEnabled_ = false;
        equipmentActive_ = false;
        missionInfoVisible_ = false;
    }

    bool actionHeld(const RawFrameInput& raw, AppAction action) const noexcept {
        const auto& entry = bindings_.get(action);
        return raw.hasKey(entry.primaryKey) ||
               raw.hasKey(entry.secondaryKey) ||
               raw.hasMouse(entry.mouse) ||
               raw.hasPad(entry.pad);
    }

    // Processes raw input for one simulation/app frame.
    // externalZoomScale multiplies look sensitivity while aiming (e.g. from FieldSession::lookSensitivityScale()).
    FrameInputSnapshot update(const RawFrameInput& raw,
                              double dtSeconds,
                              bool allowGameplayControls = true,
                              float externalZoomScale = 1.0f) noexcept {
        FrameInputSnapshot out{};
        out.activeWeaponSlot = activeWeaponSlot_;
        out.radarEnabled = radarEnabled_;
        out.equipmentActive = equipmentActive_;
        out.missionInfoVisible = missionInfoVisible_;

        if (!raw.focused) {
            releaseAll();
            out.released = true;
            return out;
        }

        std::array<bool, kAppActionCount> held{};
        std::array<bool, kAppActionCount> pressed{};
        for (std::size_t i = 0; i < kAppActionCount; ++i) {
            const bool h = actionHeld(raw, static_cast<AppAction>(i));
            held[i] = h;
            pressed[i] = h && !prevHeld_[i];
        }
        prevHeld_ = held;

        out.pausePressed = pressed[static_cast<std::size_t>(AppAction::Pause)];
        out.confirmPressed = pressed[static_cast<std::size_t>(AppAction::Confirm)];
        out.cancelPressed = pressed[static_cast<std::size_t>(AppAction::Cancel)];

        if (!allowGameplayControls) {
            crouchLatched_ = false;
            sprintLatched_ = false;
            out.released = true;
            return out;
        }

        // Weapon slot direct select & cycling.
        for (int slot = kMinWeaponSlot; slot <= kMaxWeaponSlot; ++slot) {
            const auto act = static_cast<AppAction>(
                static_cast<int>(AppAction::Slot1) + (slot - 1));
            if (pressed[static_cast<std::size_t>(act)]) {
                activeWeaponSlot_ = slot;
            }
        }
        auto stepWeaponSlot = [&](int delta) noexcept {
            const int span = kMaxWeaponSlot - kMinWeaponSlot + 1;
            int idx = (activeWeaponSlot_ - kMinWeaponSlot + (delta % span)) % span;
            if (idx < 0) {
                idx += span;
            }
            activeWeaponSlot_ = kMinWeaponSlot + idx;
        };
        const bool nextBoundWheelUp =
            bindings_.get(AppAction::NextWeapon).mouse == AppMouseBtn::WheelUp;
        const bool prevBoundWheelDown =
            bindings_.get(AppAction::PrevWeapon).mouse == AppMouseBtn::WheelDown;
        const bool nextBoundWheelDown =
            bindings_.get(AppAction::NextWeapon).mouse == AppMouseBtn::WheelDown;
        const bool prevBoundWheelUp =
            bindings_.get(AppAction::PrevWeapon).mouse == AppMouseBtn::WheelUp;

        if (raw.wheelNotches != 0) {
            constexpr int span = kMaxWeaponSlot - kMinWeaponSlot + 1;
            const int wrappedNotches = raw.wheelNotches % span;
            if (nextBoundWheelUp && raw.wheelNotches > 0) {
                stepWeaponSlot(wrappedNotches);
            } else if (nextBoundWheelDown && raw.wheelNotches < 0) {
                stepWeaponSlot(-wrappedNotches);
            } else if (pressed[static_cast<std::size_t>(AppAction::NextWeapon)]) {
                stepWeaponSlot(1);
            }
            if (prevBoundWheelDown && raw.wheelNotches < 0) {
                stepWeaponSlot(wrappedNotches);
            } else if (prevBoundWheelUp && raw.wheelNotches > 0) {
                stepWeaponSlot(-wrappedNotches);
            } else if (pressed[static_cast<std::size_t>(AppAction::PrevWeapon)]) {
                stepWeaponSlot(-1);
            }
        } else {
            if (pressed[static_cast<std::size_t>(AppAction::NextWeapon)]) {
                stepWeaponSlot(1);
            }
            if (pressed[static_cast<std::size_t>(AppAction::PrevWeapon)]) {
                stepWeaponSlot(-1);
            }
        }
        if (pressed[static_cast<std::size_t>(AppAction::ToggleEquipment)]) {
            equipmentActive_ = !equipmentActive_;
        }
        if (pressed[static_cast<std::size_t>(AppAction::ToggleRadar)]) {
            radarEnabled_ = !radarEnabled_;
        }
        if (pressed[static_cast<std::size_t>(AppAction::ToggleMissionInfo)]) {
            missionInfoVisible_ = !missionInfoVisible_;
        }

        out.activeWeaponSlot = activeWeaponSlot_;
        out.radarEnabled = radarEnabled_;
        out.equipmentActive = equipmentActive_;
        out.missionInfoVisible = missionInfoVisible_;

        // Movement: digital keys override stick for crisp cancellation.
        const bool fwd = held[static_cast<std::size_t>(AppAction::MoveForward)];
        const bool back = held[static_cast<std::size_t>(AppAction::MoveBackward)];
        const bool left = held[static_cast<std::size_t>(AppAction::MoveLeft)];
        const bool right = held[static_cast<std::size_t>(AppAction::MoveRight)];
        if (fwd || back || left || right) {
            out.moveRight = (right ? 1.0f : 0.0f) - (left ? 1.0f : 0.0f);
            out.moveForward = (fwd ? 1.0f : 0.0f) - (back ? 1.0f : 0.0f);
            controls_detail::clampUnitDisk(out.moveRight, out.moveForward);
        } else if (raw.padConnected) {
            controls_detail::applyRadialDeadzone(
                raw.moveStickX, raw.moveStickY, settings_.moveDeadzone,
                out.moveRight, out.moveForward);
        }

        // Stance toggles (crouch always overrides sprint).
        const bool rawCrouch = held[static_cast<std::size_t>(AppAction::Crouch)];
        const bool rawSprint = held[static_cast<std::size_t>(AppAction::Sprint)];
        const bool crouchRising = pressed[static_cast<std::size_t>(AppAction::Crouch)];
        const bool sprintRising = pressed[static_cast<std::size_t>(AppAction::Sprint)];

        if (settings_.toggleCrouch && crouchRising) {
            crouchLatched_ = !crouchLatched_;
        }
        const bool effectiveCrouch = settings_.toggleCrouch ? crouchLatched_ : rawCrouch;
        if (effectiveCrouch) {
            sprintLatched_ = false;
        } else if (settings_.toggleSprint && sprintRising) {
            sprintLatched_ = !sprintLatched_;
        }
        const bool effectiveSprint =
            effectiveCrouch ? false : (settings_.toggleSprint ? sprintLatched_ : rawSprint);

        out.crouch = effectiveCrouch;
        out.sprint = effectiveSprint;
        out.primaryFire = held[static_cast<std::size_t>(AppAction::PrimaryFire)];
        out.secondaryAim = held[static_cast<std::size_t>(AppAction::SecondaryAim)];
        out.reloadPressed = pressed[static_cast<std::size_t>(AppAction::Reload)];

        // Look: mouse + stick with invert-Y and scope-zoom sensitivity scaling.
        const double safeDt = (std::isfinite(dtSeconds) && dtSeconds > 0.0) ? dtSeconds : 0.0;
        const float safeExtZoom = clampSensitivity(externalZoomScale, 0.05f, 2.0f);
        const double zoomScale = out.secondaryAim
            ? (static_cast<double>(settings_.scopeZoomSensMultiplier) * static_cast<double>(safeExtZoom))
            : static_cast<double>(safeExtZoom);

        float stickLookX = 0.0f;
        float stickLookY = 0.0f;
        if (raw.padConnected) {
            controls_detail::applyRadialDeadzone(
                raw.lookStickX, raw.lookStickY, settings_.lookDeadzone,
                stickLookX, stickLookY);
            if (settings_.invertStickY) {
                stickLookY = -stickLookY;
            }
        }

        const double mx = std::isfinite(raw.mouseDeltaX) ? static_cast<double>(raw.mouseDeltaX) : 0.0;
        const double my = std::isfinite(raw.mouseDeltaY) ? static_cast<double>(raw.mouseDeltaY) : 0.0;

        const double yawDeg =
            (mx * static_cast<double>(settings_.mouseYawDegPerCount) +
             static_cast<double>(stickLookX) * static_cast<double>(settings_.stickYawDegPerSec) * safeDt) *
            zoomScale;
        const double pitchDeg =
            (my * static_cast<double>(settings_.mousePitchDegPerCount) * (settings_.invertMouseY ? -1.0 : 1.0) +
             static_cast<double>(stickLookY) * static_cast<double>(settings_.stickPitchDegPerSec) * safeDt) *
            zoomScale;

        const float yawRad = static_cast<float>(yawDeg * kDegToRad);
        const float pitchRad = static_cast<float>(pitchDeg * kDegToRad);
        out.lookYawDeltaRad = std::isfinite(yawRad) ? yawRad : 0.0f;
        out.lookPitchDeltaRad = std::isfinite(pitchRad) ? pitchRad : 0.0f;
        return out;
    }

private:
    ActionBindingTable bindings_{};
    SensitivitySettings settings_{};
    std::array<bool, kAppActionCount> prevHeld_{};
    int activeWeaponSlot_ = 1;
    bool radarEnabled_ = false;
    bool equipmentActive_ = false;
    bool missionInfoVisible_ = false;
    bool crouchLatched_ = false;
    bool sprintLatched_ = false;
};

} // namespace pp::app
