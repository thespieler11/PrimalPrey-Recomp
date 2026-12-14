// Drive every documented controller intent against the compiled session.
// The ledger is restricted to unquoted ASCII fields by the layout contract.
#include "controller.hpp"
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace pp::input;

namespace {
constexpr Device device{Backend::XInput, 0};
constexpr float dt = 1.f / 60;

std::string output(const ControllerFrame& frame) {
    const auto& g = frame.gameplay;
    if (frame.menu != MenuEvent::None || frame.wheel != Wheel::None || frame.highlight)
        throw std::runtime_error("unexpected menu or open wheel");
    const auto count = (g.movement.x != 0) + (g.movement.y != 0) +
                      (g.lookDegrees.x != 0) + (g.lookDegrees.y != 0);
    if (static_cast<std::size_t>(count) + g.pressed.count() != 1 || g.requestPause != g.pressed[index(Action::Pause)])
        throw std::runtime_error("expected exactly one output");
    if (g.movement.x) return g.movement.x > 0 ? "move.right" : "move.left";
    if (g.movement.y) return g.movement.y > 0 ? "move.up" : "move.down";
    if (g.lookDegrees.x) return g.lookDegrees.x > 0 ? "look.right" : "look.left";
    if (g.lookDegrees.y) return g.lookDegrees.y > 0 ? "look.up" : "look.down";
    // Compare named enum members even if the bit positions change.
    #define MATCH(action) if (g.pressed[index(Action::action)]) return #action
    MATCH(Walk); MATCH(Crouch); MATCH(Primary); MATCH(Secondary);
    MATCH(Mission); MATCH(Help); MATCH(Pause);
    MATCH(LegacyR); MATCH(LegacyQ); MATCH(LegacyF); MATCH(LegacyE); MATCH(LegacyM); MATCH(LegacyB);
    MATCH(Slot1); MATCH(Slot2); MATCH(Slot3); MATCH(Slot4); MATCH(Slot5);
    MATCH(Slot6); MATCH(Slot7); MATCH(Slot8); MATCH(Slot9); MATCH(Slot10);
    MATCH(LegacyC); MATCH(LegacyX); MATCH(LegacyI); MATCH(LegacyT); MATCH(LegacyN);
    #undef MATCH
    throw std::runtime_error("no action");
}

ControllerFrame perform(const std::string& intent) {
    ControllerSession session(device);
    Pad pad;
    pad.connected = true;
    const auto tick = [&] { return session.update(device, pad, dt); };
    tick();
    const struct { const char* name; Control control; } direct[] = {
        {"Left stick click", Control::L3}, {"Right stick click", Control::R3},
        {"A in gameplay", Control::South}, {"B", Control::East}, {"X", Control::West},
        {"Y", Control::North}, {"D-pad left", Control::Left}, {"D-pad right", Control::Right},
        {"D-pad up", Control::Up}, {"Start", Control::Start}, {"Select", Control::Back}
    };
    for (auto key : direct) {
        if (intent != key.name) continue;
        pad.buttons.set(index(key.control));
        const auto first = tick();
        if (key.control != Control::Back) return first;
        if (first.gameplay.pressed.any() || first.gameplay.held.any())
            throw std::runtime_error("Select fired before release");
        pad.buttons.reset();
        return tick();
    }
    if (intent == "RT shared primary") pad.rt = 1;
    else if (intent == "LT secondary") pad.lt = 1;
    else if (intent.rfind("Left stick ", 0) == 0 || intent.rfind("Right stick ", 0) == 0) {
        Vec& stick = intent.front() == 'L' ? pad.left : pad.right;
        const auto direction = intent.substr(intent.rfind(' ') + 1);
        if (direction == "up") stick.y = 1;
        else if (direction == "down") stick.y = -1;
        else if (direction == "left") stick.x = -1;
        else if (direction == "right") stick.x = 1;
        else throw std::runtime_error("unknown stick direction");
    } else if (intent.rfind("LB held + radial slot ", 0) == 0 ||
               intent.rfind("RB held + radial slot ", 0) == 0) {
        const bool slots = intent.front() == 'L';
        const auto choice = std::stoul(intent.substr(intent.rfind(' ') + 1));
        const float angle = 6.28318530718f * static_cast<float>(choice - 1) / (slots ? 10 : 5);
        pad.buttons.set(index(slots ? Control::LB : Control::RB));
        pad.right = {std::sin(angle), std::cos(angle)};
        const auto held = tick();
        if (held.highlight != choice || held.wheel != (slots ? Wheel::Slots : Wheel::Extras) ||
            held.gameplay.pressed.any()) throw std::runtime_error("incorrect wheel preview");
        pad.buttons.reset();
    } else throw std::runtime_error("unknown controller intent");
    return tick();
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::ifstream file(argv[1]);
    std::string line;
    if (!std::getline(file, line)) return 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != "original_input,controller_intent,native_status,session_output") return 1;
    unsigned count = 0;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        try {
            const auto start = line.find(',') + 1;
            const auto intent = line.substr(start, line.find(',', start) - start);
            const auto expected = line.substr(line.rfind(',') + 1);
            const auto actual = output(perform(intent));
            if (actual != expected) throw std::runtime_error("received " + actual);
        } catch (const std::exception& e) {
            std::cerr << line << " - " << e.what() << '\n';
            return 1;
        }
        ++count;
    }
    std::cout << count << " staged routes exercised\n";
    return count == 37 && file.eof() ? 0 : 1;
}
