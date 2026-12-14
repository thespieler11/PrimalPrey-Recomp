#pragma once
#include "controller_picker.hpp"
#include "trial_error.hpp"

namespace pp::input {

// Diagnostics require South alone. Keep the game picker usable with drift.
inline void requirePickRest(const Pad& pad) {
    if (!sticksCentered(pad, {}) || !TriggerSettings{}.released(pad.lt, pad.rt))
        throw TrialError("Unexpected stick or trigger motion during controller pick");
}

} // namespace pp::input
