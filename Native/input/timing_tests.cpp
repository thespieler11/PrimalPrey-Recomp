// Exercise the shortcut loops with synthetic slots and local virtual SDL pads.
// No wall-clock sleeps, hardware polling or live recording labels.
#include "trial_series.hpp"
#include <iterator>

using namespace pp::input;
using namespace pp::input::diagnostic;

namespace {
struct Fields {
    std::uint16_t wButtons{};
    std::uint8_t bLeftTrigger{}, bRightTrigger{};
    std::int16_t sThumbLX{}, sThumbLY{}, sThumbRX{}, sThumbRY{};
};

struct Pads {
    DiagnosticSDL first{true};
    DiagnosticPad second;
    Pads() {
        for (const auto hint : DiagnosticSDL::fixtureHints)
            require(!SDL_GetHintBoolean(hint, true), "Hardware hint enabled in fixture");
    }
    static void set(DiagnosticPad& pad, const Fields& raw) {
        if (!pad.device) pad.attach();
        auto* j = SDL_GetGamepadJoystick(pad.device);
        require(j && SDL_IsJoystickVirtual(SDL_GetJoystickID(j)), "Expected virtual pad");
        require(SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, raw.wButtons & 0x1000) &&
                SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_START, raw.wButtons & 0x10) &&
                SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_BACK, raw.wButtons & 0x20),
                "Virtual button failed");
        const int values[] = {raw.sThumbLX, -raw.sThumbLY, raw.sThumbRX, -raw.sThumbRY,
                              257 * raw.bLeftTrigger - 32768, 257 * raw.bRightTrigger - 32768};
        for (int i = 0; i < 6; ++i)
            require(SDL_SetJoystickVirtualAxis(j, i, static_cast<Sint16>(values[i])), "Virtual axis failed");
    }
};

struct Timing {
    Pads* pads;
    std::string name;
    int elapsed = 0;
    unsigned step = 0;
    bool during(int a, int b) const { return a <= elapsed && elapsed < b; }
    auto now() const {
        return std::chrono::steady_clock::time_point{} + std::chrono::milliseconds(elapsed);
    }
    bool guideTest() const {
        return name == "guide-before" || name == "guide-pair" || name == "guide-other";
    }
    bool mappingTest() const {
        return name == "remap-before" || name == "steam-reconnect" || name == "remap-other";
    }
    Fields gesture() const {
        Fields r{};
        if (name == "idle") return r;
        if (name == "held-south" || name == "late-south") {
            if (name == "held-south" || elapsed >= 9700) r.wButtons = 0x1000;
            return r;
        }
        if (losesSelection() || name == "mirror" || name == "pick-motion" ||
            name == "still-present") {
            if (name == "no-repick" && elapsed >= 8000) return r;
            if (name == "held-final" && elapsed >= 10500) r.wButtons |= 0x20;
            if (during(400,600) || during(1100,1300) || during(4800,5000) ||
                during(8500,8700) || during(9300,9500)) r.wButtons |= 0x1000;
            if (during(1800,4400) || during(10200,10500)) r.wButtons |= 0x20;
            if (during(2300,4300)) r.wButtons |= 0x10;
            return r;
        }
        if (during(2300,2600)) r.wButtons |= 0x1000;
        if (name == "left" || name == "right") {
            const double angle = 6.28318530718 * std::clamp((elapsed - 3700) / 2600., 0., 1.);
            const double radius = std::clamp(std::min((elapsed - 3200) / 500., (6800 - elapsed) / 500.), 0., 1.);
            const auto x = static_cast<Sint16>(std::lround(32767 * radius * std::sin(angle)));
            const auto y = static_cast<Sint16>(std::lround(32767 * radius * std::cos(angle)));
            (name == "left" ? r.sThumbLX : r.sThumbRX) = x;
            (name == "left" ? r.sThumbLY : r.sThumbRY) = y;
        } else if (name == "triggers") {
            auto travel = [](int t) {
                const double v = std::clamp(std::min((t - 3200) / 700., (5700 - t) / 700.), 0., 1.);
                return static_cast<std::uint8_t>(std::lround(255 * v));
            };
            r.bLeftTrigger = travel(elapsed);
            r.bRightTrigger = travel(elapsed - 1100);
        } else {
            if (name != "start" && during(name == "start-first" ? 3700 : 3200, 5900)) r.wButtons |= 0x20;
            if (name != "select" && during(name == "select-first" ? 3700 : 3200, 5800)) r.wButtons |= 0x10;
        }
        return r;
    }
    Fields other() const {
        Fields r{};
        if (name == "mirror" && during(2300,4300)) return gesture();
        if (name == "pick-motion" && during(400,600)) r.bLeftTrigger = 153;
        if (name == "extra" && during(3700,4000)) r.wButtons = 0x20;
        return r;
    }
    bool losesSelection() const {
        return mappingTest() || guideTest() || name == "loss-gap" || name == "loss-error" || name == "recovery" ||
               name == "no-repick" || name == "held-final";
    }
    bool disconnected() const { return losesSelection() && during(5600,8000); }
    // First launch can precede the endpoint by a second.
    bool available() const {
        return name != "absent" && !(name == "select" && elapsed < 1000) &&
               !(name == "vanished" && elapsed > 1000);
    }
    Pad read(std::uint32_t id) const {
        require(!pads, "SDL run attempted to poll a slot");
        // One failing read on an otherwise empty slot or the first poll
        // at loss must invalidate the evidence, even if other slots work.
        if (name == "pick-error" && id == 2 && during(2300,2600)) return trialXInput(5, Fields{});
        if (name == "loss-error" && id == 3 && disconnected()) return trialXInput(5, Fields{});
        if (available() && id == 1) return trialXInput(0, other());
        const auto chosen = losesSelection() && elapsed >= 8000 ? 0u : 3u;
        const bool present = available() && !disconnected() && id == chosen;
        return trialXInput(present ? 0u : slotAbsent, gesture());
    }
    void update() {
        if (!pads || !available()) return;
        Pads::set(pads->first, other());
        if (disconnected()) pads->second.close();
        else Pads::set(pads->second, gesture());
    }
    void wait() {
        constexpr int gaps[] = {16,31,22,49,63,18,29,26,55,34,19};
        const int before = elapsed;
        elapsed += gaps[step++ % std::size(gaps)];
        // Keep a 100 ms interval just before a 101 ms miss, and a
        // separate oversleep that bypasses the next loop iteration.
        if (name == "gap" && before < 3800 && elapsed >= 3800) elapsed = before + 100;
        if (name == "gap" && before < 4000 && elapsed >= 4000) elapsed = before + 101;
        if (name == "tail-gap" && before < 7400 && elapsed >= 7400) elapsed = before + 350;
        if (name == "loss-gap" && before < 5600 && elapsed >= 5600) elapsed = before + 101;
        update();
        if (pads && guideTest()) {
            const int when = name == "guide-before" ? 250 : 3000;
            if (before < when && elapsed >= when) {
                auto& pad = name == "guide-other" ? pads->first : pads->second;
                auto* j = SDL_GetGamepadJoystick(pad.device);
                require(SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_GUIDE, true), "Guide fixture failed");
                SDL_UpdateGamepads();
                // Simulate an already-held button with no fresh event.
                SDL_FlushEvent(SDL_EVENT_GAMEPAD_BUTTON_DOWN);
                require(SDL_GetGamepadButton(pad.device, SDL_GAMEPAD_BUTTON_GUIDE), "Expected Guide held");
            }
        }
        // Inject a device notification into this process's virtual SDL queue
        // before South, during the pair on the other pad, or before re-pick.
        if (pads && mappingTest()) {
            const int when = name == "remap-before" ? 250 : name == "remap-other" ? 3000 : 8200;
            if (before < when && elapsed >= when) {
                SDL_Event event{};
                event.type = name == "steam-reconnect" ? SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED
                                                       : SDL_EVENT_GAMEPAD_REMAPPED;
                event.gdevice.which = name == "remap-other" ? pads->first.virtualId : pads->second.virtualId;
                require(event.gdevice.which && SDL_PushEvent(&event), "Missing test mapping notification");
            }
        }
    }
};

void series(const char* directory, bool sdl, const std::vector<PlannedTrial>& plan) {
    const char* label = sdl ? "SDL_virtual" : "XInput_synthetic";
    std::unique_ptr<Pads> pads;
    if (sdl) pads = std::make_unique<Pads>();
    TrialPicker picker(sdl ? Backend::SDL3 : Backend::XInput);
    SDLTrialPads handles;
    bool first = true;
    for (const auto& trial : plan) {
        Timing time{pads.get(), trial.name};
        time.update();
        if (!first) picker.repick();
        first = false;
        Recording recording(directory, "input", trial.number);
        Monitor monitor(label, &recording, trial.name);
        try {
            recording.attempt([&] {
                recordPicked(monitor, picker, sdl ? &handles : nullptr, false, time,
                             [&](std::uint32_t slot) { return time.read(slot); }, true);
            });
        } catch (const PickTimeout&) {
            if (time.elapsed < 10000) throw;
            recording.pickTimeout(label, trial.name);
            break;
        }
        require(time.name != "idle", "Unexpected pick during idle timeout");
        recording.finish();
    }
}

void exercise(const char* directory, bool sdl) {
    auto plan = newSeries(directory);
    const auto stopped = [&](const char* name, int run, const char* reason) {
        try {
            series(directory, sdl, {{name, run}});
        } catch (const TrialError& error) {
            require(std::string(error.what()) == reason, "Unexpected series failure");
            return;
        }
        throw std::runtime_error("Series failed to stop");
    };
    stopped("absent", 18, "No controller detected during the ten-second pick");
    if (!sdl) stopped("vanished", 19, "All controllers disappeared before the pick deadline");
    for (int run : {31, 32})
        stopped(run == 31 ? "held-south" : "late-south", run, "South still held at pick deadline");
    plan.push_back({"idle", 9});
    series(directory, sdl, plan);
    stopped("extra", 14, sdl ? "Another controller sent a button event during trial" :
                               "Another controller active during trial");
    stopped("gap", 23, "Sampling gap over 100 ms during recording");
    stopped("tail-gap", 24, "Recording ended more than 100 ms short");
    const char* label = sdl ? "SDL_virtual" : "XInput_synthetic";
    // Each recovery is a fresh shortcut launch with its own SDL event queue.
    std::vector<PlannedTrial> recoveries{
        {"mirror", 10}, {"idle", 11}, {"recovery", 12}, {"pick-motion", 13},
        {"still-present", 15}, {"no-repick", 16}, {"held-final", 17}, {"loss-gap", 25}
    };
    if (!sdl) {
        stopped("pick-error", 26, "XInput slot read failed, cannot establish controller presence");
        recoveries.push_back({"loss-error", 27});
    }
    if (sdl) recoveries.insert(recoveries.end(), {
        {"remap-before", 20}, {"steam-reconnect", 21}, {"remap-other", 22},
        {"guide-before", 28}, {"guide-pair", 29}, {"guide-other", 30}
    });
    for (const auto& trial : recoveries) {
        std::unique_ptr<Pads> pads;
        if (sdl) pads = std::make_unique<Pads>();
        Timing time{pads.get(), trial.name};
        time.update();
        Recording recording(directory, "recovery", trial.number);
        try {
            recording.attempt([&] {
                if (sdl) {
                    SDLDriver driver({}, ControllerProfile{}, SDLDriver::Discovery::VirtualOnly);
                    RestingSDL others(SDLDriver::Discovery::VirtualOnly);
                    recordRecovery(recording.file, label, driver, time, [&](SDLDriver& input, float seconds) {
                        return tickRecovery(input, seconds, others);
                    });
                } else {
                    XInputDriver driver;
                    recordRecovery(recording.file, label, driver, time, [&](XInputDriver& input, float seconds) {
                        return tickXInputRecovery(input, seconds, [&](std::uint32_t slot) { return time.read(slot); });
                    });
                }
            });
        } catch (const std::runtime_error& error) {
            const std::string reason = error.what();
            if (time.name == "loss-error" && time.disconnected() &&
                reason == "XInput slot read failed, cannot establish controller presence") continue;
            if (time.name == "loss-gap" && time.disconnected() &&
                reason == "Sampling gap over 100 ms during recovery") continue;
            if (time.guideTest() && reason == "Unsupported SDL button held during recording") continue;
            if (time.mappingTest() && reason == "SDL mapping changed during recovery") continue;
            if (time.name == "pick-motion" && time.during(400,600) &&
                reason == (sdl ? "Unexpected trigger motion on a resting controller" :
                                 "Unexpected stick or trigger motion during controller pick")) continue;
            if (time.name == "mirror" && time.during(2300,4300) &&
                reason == "Another controller active during recovery") continue;
            if ((time.name == "idle" || time.name == "still-present" || time.name == "no-repick" ||
                 time.name == "held-final") && time.elapsed >= 60000 && reason == "Recovery trial timed out")
                continue;
            throw;
        }
        require(time.name == "recovery", "Completed invalid recovery");
        recording.finish();
    }
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 3 || argc == 5, "Expected two new test directories and optionally two retry sheets");
    for (int i = 1; i <= 2; ++i) {
        const bool sdl = i == 2;
        if (argc == 3) exercise(argv[i], sdl);
        else {
            // Read the actual generated plans. Never publish synthetic
            // samples into either observation sheet's evidence directory.
            const auto plan = retrySeries(argv[i + 2], sdl ? "sdl" : "xinput");
            require(std::filesystem::create_directory(argv[i]), "Expected a new directory");
            series(argv[i], sdl, plan);
        }
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
