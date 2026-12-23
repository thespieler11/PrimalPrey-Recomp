// Regression test for the three archived, unquoted monitor CSV fixtures.
#include "controller.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

using namespace pp::input;

namespace {
bool replay(const std::string& path, const std::string& expected, unsigned rows, Device source) {
    std::ifstream file(path);
    std::string line;
    if (!std::getline(file, line)) {
        std::cerr << "Missing fixture " << path << '\n';
        return false;
    }
    Mapper mapper;
    ControllerSession session(source);
    const bool live = expected != "SDL_virtual";
    unsigned step = 0, edges = 0, pauses = 0;
    for (; std::getline(file, line); ++step) {
        std::replace(line.begin(), line.end(), ',', ' ');
        std::istringstream row(line);
        std::string name, phase;
        unsigned i, devices;
        bool armed, back, start, pause;
        unsigned long long buttons, pressed;
        Sample sample;
        auto& p = sample.pad;
        Vec move, look;
        if (!(row >> name >> i >> phase >> devices >> p.connected >> armed
                  >> p.left.x >> p.left.y >> p.right.x >> p.right.y >> p.lt >> p.rt
                  >> std::hex >> buttons >> std::dec >> back >> start
                  >> move.x >> move.y >> look.x >> look.y >> std::hex >> pressed >> std::dec >> pause)
            || !(row >> std::ws).eof() || name != expected || step != i || buttons >= (1u << 14)) {
            std::cerr << path << " malformed sample " << step << '\n';
            return false;
        }
        p.buttons = Buttons(buttons);
        // The virtual fixture has a fixed step. Neither idle trace has nonzero
        // look outside the deadzone, so a nominal dt suffices for these rows.
        const auto frame = mapper.update(sample, 1.f / 60);
        const auto close = [](float a, float b) { return std::abs(a - b) <= .0003f; };
        if (mapper.armed() != armed || p.buttons[index(Control::Back)] != back ||
            p.buttons[index(Control::Start)] != start || frame.pressed.to_ullong() != pressed ||
            frame.requestPause != pause || !close(frame.movement.x, move.x) ||
            !close(frame.movement.y, move.y) || !close(frame.lookDegrees.x, look.x) ||
            !close(frame.lookDegrees.y, look.y)) {
            std::cerr << path << " mapper mismatch at sample " << step << '\n';
            return false;
        }
        if (live) {
            const auto out = session.update(source, p, 1.f / 60);
            const auto& g = out.gameplay;
            if (!p.connected || session.paused() || g.requestPause || g.held.any() || g.pressed.any() ||
                g.movement.x || g.movement.y || g.lookDegrees.x || g.lookDegrees.y ||
                out.wheel != Wheel::None || out.menu != MenuEvent::None) {
                std::cerr << path << " unexpected idle response at sample " << step << '\n';
                return false;
            }
        }
        edges += static_cast<unsigned>(frame.pressed.count());
        pauses += pause;
    }
    std::cout << expected << " samples=" << step << " edges=" << edges << " pauses=" << pauses << '\n';
    return step == rows && edges == (live ? 0u : 6u) && pauses == (live ? 0u : 4u);
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::string dir = argv[1];
    return replay(dir + "/xinput.csv", "XInput_live", 168, {Backend::XInput, 1}) &&
           replay(dir + "/sdl.csv", "SDL_live", 305, {Backend::SDL3, 1}) &&
           replay(dir + "/virtual.csv", "SDL_virtual", 13, {Backend::SDL3, 1}) ? 0 : 1;
}
