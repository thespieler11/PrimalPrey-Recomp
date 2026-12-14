#pragma once
#include "controller_picker.hpp"
#include <stdexcept>

namespace pp::input {

// Diagnostics require South alone. Keep the game picker usable with drift.
inline void requirePickRest(const Pad& pad) {
    if (!sticksCentered(pad, {}) || !TriggerSettings{}.released(pad.lt, pad.rt))
        throw std::runtime_error("Unexpected stick or trigger motion during controller pick");
}

} // namespace pp::input
