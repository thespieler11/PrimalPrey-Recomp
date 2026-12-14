#include "controller_driver.hpp"
#include <stdexcept>

namespace pp::input {

void SDLDriver::setInterrupted(Interruption reason, bool present) {
    host_.setInterrupted(reason, present);
    if (host_.blocked() && !host_.selected()) handles_.clear();
}

bool SDLDriver::handleEvent(const SDL_Event& event) {
    if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
        host_.notePickPress({Backend::SDL3, event.gbutton.which},
                            event.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH);
    const bool lost = handleSDLInputEvent(host_, event);
    if (lost || event.type == SDL_EVENT_GAMEPAD_REMOVED ||
        event.type == SDL_EVENT_GAMEPAD_REMAPPED || event.type == SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED)
        handles_.erase(event.gdevice.which);
    return lost;
}

std::optional<ControllerFrame> SDLDriver::tick(float seconds, std::vector<PadSource>* discoverySamples) {
    if (discoverySamples) discoverySamples->clear();
    if (const auto selected = host_.selected()) {
        const auto it = handles_.find(selected->id);
        auto result = pollSDL(host_, it == handles_.end() ? nullptr : it->second.get(), seconds);
        if (!host_.selected()) handles_.clear();
        return result;
    }
    if (host_.blocked()) return {};

    int count = 0;
    std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), SDL_free);
    auto fail = [&](const char* message) {
        host_.pick({}); // never complete a gesture across a failed enumeration
        handles_.clear();
        throw std::runtime_error(message);
    };
    if (!ids) fail("Failed to enumerate SDL gamepads");
    decltype(handles_) current;
    for (int i = 0; i < count; ++i) {
        const auto id = ids.get()[i];
        if (discovery_ == Discovery::VirtualOnly && !SDL_IsJoystickVirtual(id)) continue;
        auto old = handles_.extract(id);
        if (old) current.insert(std::move(old));
        else {
            Handle handle(SDL_OpenGamepad(id), SDL_CloseGamepad);
            if (!handle) fail("Failed to open an SDL gamepad during selection");
            current.emplace(id, std::move(handle));
        }
    }
    handles_ = std::move(current);
    std::vector<PadSource> local;
    auto& candidates = discoverySamples ? *discoverySamples : local;
    for (const auto& entry : handles_)
        candidates.push_back({{Backend::SDL3, entry.first}, readSDL(entry.second.get())});
    if (const auto chosen = host_.pick(candidates)) {
        auto keep = handles_.extract(chosen->id);
        handles_.clear();
        handles_.insert(std::move(keep));
    }
    return {};
}

} // namespace pp::input
