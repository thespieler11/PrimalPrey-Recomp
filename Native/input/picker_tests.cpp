#include "controller_picker.hpp"
#include "controls_menu.hpp"
#include "xinput_pad.hpp"
#include <iostream>
#include <stdexcept>
#include <utility>

using namespace pp::input;
namespace {
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error("Failed: " #expr); } while (false)

Pad buttons(std::uint16_t mask) {
    struct {
        std::uint16_t wButtons;
        std::uint8_t bLeftTrigger, bRightTrigger;
        std::int16_t sThumbLX, sThumbLY, sThumbRX, sThumbRY;
    } raw{};
    raw.wButtons = mask;
    return decodeXInput(raw);
}

void pick(Backend backend) {
    constexpr auto south = xinputMasks[index(Control::South)];
    const Device first{backend, 1}, second{backend, 3};
    ControllerPicker picker(backend);
    std::vector<PadSource> pads{{first, buttons(0)}, {second, buttons(south)}};
    auto tick = [&](std::uint16_t a, std::uint16_t b) {
        pads[0].pad = buttons(a);
        pads[1].pad = buttons(b);
        return picker.update(pads);
    };
    CHECK(!tick(0, south) && !tick(0, 0)); // held at attachment
    CHECK(!tick(south, south) && picker.ambiguous());
    CHECK(!tick(south, 0) && !tick(0, 0));
    CHECK(!tick(south, 0) && !tick(0, south) && picker.ambiguous());
    CHECK(!tick(0, 0));
    for (auto mask : xinputMasks) {
        if (mask == south) continue;
        CHECK(!tick(0, south) && !tick(0, south | mask) && picker.ambiguous());
        CHECK(!tick(0, south) && !tick(0, 0));
        CHECK(!tick(mask, south) && !tick(0, 0));
    }
    CHECK(!tick(0, south));
    picker.reset();
    CHECK(!tick(0, 0));
    CHECK(!tick(0, south));
    std::swap(pads[0], pads[1]);
    CHECK(!tick(0, 0)); // reordering invalidates an in-flight gesture
    CHECK(!tick(south, 0));
    pads[0].pad.connected = false;
    CHECK(!picker.update(pads) && !tick(0, 0));
    CHECK(!tick(south, 0) && !picker.update({}) && !tick(0, 0));
    for (auto d : {first, Device{backend, backend == Backend::XInput ? 4u : 0u},
                   Device{backend == Backend::XInput ? Backend::SDL3 : Backend::XInput, 2}}) {
        CHECK(!tick(south, 0));
        try {
            picker.update({{first, buttons(0)}, {d, buttons(0)}});
            CHECK(false);
        } catch (const std::invalid_argument&) {}
        CHECK(!tick(0, 0));
    }
    CHECK(!tick(south, 0) && !tick(south, 0));
    pads[0].pad = buttons(0);
    pads[0].pad.rt = .46f;
    pads[1].pad.left.x = .4f;
    const auto chosen = picker.update(pads);
    CHECK(chosen && chosen->id == second.id && chosen->backend == backend);
    CHECK(!picker.update(pads));

    // Reconnect must not convert the gesture into Resume or a gameplay edge.
    ControllerSession session(first);
    ControlsMenu menu;
    session.update(first, buttons(0), 0);
    session.update(first, buttons(xinputMasks[index(Control::Back)]), 0);
    CHECK(session.update(first, {}, 0).gameplay.requestPause);
    session.select(*chosen);
    const auto poll = [&](Pad pad) {
        const auto frame = session.update(second, pad, .016f);
        menu.update(session, frame);
        CHECK(frame.gameplay.pressed.none() && frame.gameplay.held.none());
    };
    poll(pads[0].pad);
    CHECK(session.paused() && !session.resume());
    poll(buttons(0));
    CHECK(menu.page() == Page::Pause && session.paused());
    poll(buttons(south));
    CHECK(!session.paused() && menu.page() == Page::Gameplay);
    poll(buttons(south));
    poll(buttons(0));
    CHECK(session.update(second, buttons(south), .016f).gameplay.pressed[index(Action::LegacyQ)]);
}
} // namespace

int main() try {
    pick(Backend::XInput);
    pick(Backend::SDL3);
    std::cout << "Selection and reconfirmation passed on both synthetic device lists\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
