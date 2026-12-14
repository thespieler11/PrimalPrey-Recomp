#pragma once
#include "desktop_input.hpp"
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_pen.h>
#include <SDL3/SDL_touch.h>

namespace pp::input {

// One logical keyboard and mouse, supplied by the host window's event pump.
// Construct only for desktop gameplay. The controller drivers never call it.
class SDLDesktopSession {
public:
    using Keys = std::bitset<SDL_SCANCODE_COUNT>;
    explicit SDLDesktopSession(SDL_WindowID window, const DesktopProfile& profile = {})
        : window_(window), session_(profile) {
        if (!window) throw std::invalid_argument("Expected a desktop window ID");
    }
    void begin(Keys held, SDL_MouseButtonFlags mouse) {
        keys_ = held;
        Buttons buttons;
        for (const auto& key : bindings)
            if (held[key.code]) buttons.set(index(key.control));
        buttons.set(index(Control::Mouse1), (mouse & SDL_BUTTON_LMASK) != 0);
        buttons.set(index(Control::Mouse2), (mouse & SDL_BUTTON_RMASK) != 0);
        session_.begin(buttons);
    }
    void stop() { session_.stop(); keys_.reset(); }
    bool active() const { return session_.active(); }
    bool armed() const { return session_.armed(); }
    Frame update(float seconds) { return session_.update(seconds); }

    void handleEvent(const SDL_Event& event) {
        if (!active()) return;
        switch (event.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            if (event.key.windowID != window_ || (event.type == SDL_EVENT_KEY_DOWN && event.key.repeat)) return;
            keyChange(event.key.scancode, event.type == SDL_EVENT_KEY_DOWN);
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (event.motion.windowID == window_ && mouseSource(event.motion.which))
                session_.motion(event.motion.xrel, -event.motion.yrel);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (event.button.windowID != window_ || !mouseSource(event.button.which)) return;
            if (event.button.button == SDL_BUTTON_LEFT || event.button.button == SDL_BUTTON_RIGHT)
                session_.button(event.button.button == SDL_BUTTON_LEFT ? Control::Mouse1 : Control::Mouse2,
                                event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            break;
        default: break;
        }
    }
private:
    static bool mouseSource(SDL_MouseID id) {
        return id != SDL_TOUCH_MOUSEID && id != SDL_PEN_MOUSEID;
    }
    struct Key { SDL_Scancode code; Control control; };
    inline static constexpr Key bindings[] = {
        {SDL_SCANCODE_W, Control::W}, {SDL_SCANCODE_A, Control::A},
        {SDL_SCANCODE_S, Control::S}, {SDL_SCANCODE_D, Control::D},
        {SDL_SCANCODE_LSHIFT, Control::Shift}, {SDL_SCANCODE_RSHIFT, Control::Shift},
        {SDL_SCANCODE_LCTRL, Control::Ctrl}, {SDL_SCANCODE_RCTRL, Control::Ctrl},
        {SDL_SCANCODE_ESCAPE, Control::Esc}, {SDL_SCANCODE_TAB, Control::Tab},
        {SDL_SCANCODE_F1, Control::F1}, {SDL_SCANCODE_RETURN, Control::Enter},
        {SDL_SCANCODE_KP_ENTER, Control::Enter},
        {SDL_SCANCODE_UP, Control::ArrowUp}, {SDL_SCANCODE_DOWN, Control::ArrowDown},
        {SDL_SCANCODE_LEFT, Control::ArrowLeft}, {SDL_SCANCODE_RIGHT, Control::ArrowRight}
    };
    void keyChange(SDL_Scancode code, bool down) {
        for (const auto& key : bindings) {
            if (key.code != code) continue;
            keys_.set(code, down);
            // One side of a modifier or one Return key may still be down.
            if (!down)
                for (const auto& alias : bindings)
                    if (alias.control == key.control && keys_[alias.code]) return;
            session_.button(key.control, down);
            return;
        }
    }
    SDL_WindowID window_;
    DesktopSession session_;
    Keys keys_;
};

} // namespace pp::input
