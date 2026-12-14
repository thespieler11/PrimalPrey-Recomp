#pragma once
// Windowless recording and audits shared by the Windows shortcut and timing tests.
#include "xinput_pad.hpp"
#include "sdl_pad.hpp"
#include "controls_menu.hpp"
#include "diagnostic_sdl.hpp"
#include "trial_picker.hpp"
#include "recovery_capture.hpp"
#include "recovery_audit.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <iostream>
#include <stdexcept>
#include <string>

namespace pp::input::diagnostic {

struct Reading {
    Pad pad;
    Frame frame;
    bool armed;
    int devices;
    int step;
    ControllerFrame route{};
};

template<std::size_t N>
void require(bool ok, const char (&message)[N]) {
    if (!ok) throw TrialError(message);
}

// The gameplay reader pauses on any failure. In a diagnostic, only an
// explicitly absent slot may count as a missing controller or selection loss.
inline constexpr std::uint32_t slotAbsent = 1167;
template<class Gamepad>
Pad trialXInput(std::uint32_t status, const Gamepad& fields) {
    if (status == slotAbsent) return {};
    require(status == 0, "XInput slot read failed, cannot establish controller presence");
    return decodeXInput(fields);
}

#ifdef _WIN32
static_assert(ERROR_SUCCESS == 0 && ERROR_DEVICE_NOT_CONNECTED == slotAbsent);
inline Pad readTrialSlot(DWORD slot) {
    require(slot < XUSER_MAX_COUNT, "Invalid XInput trial slot");
    XINPUT_STATE state{};
    const auto status = XInputGetState(slot, &state);
    return trialXInput(status, state.Gamepad);
}
#endif

// A shortcut has no shell redirection. Reserve a fresh directory for each
// launch and publish the CSV only after an error-free close.
class Recording {
    std::filesystem::path run;
    std::string name;
public:
    std::ofstream file;
    explicit Recording(const std::filesystem::path& parent, const char* stem = "input", std::int64_t sequence = 0) : name(stem) {
        namespace fs = std::filesystem;
        const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        require(fs::is_directory(parent), "Expected an existing recording directory");
        run = parent / ("pad-" + std::to_string(sequence ? sequence : stamp));
        require(fs::create_directory(run), "Run directory already exists");
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(run / (name + ".partial"), std::ios::binary);
    }
    // Steam can hide the console. Keep the audit reason beside the partial
    // even when the event that stopped the trial never reached a CSV row.
    template<class Capture>
    void attempt(Capture capture) {
        try {
            capture();
        } catch (const TrialError& error) {
            std::ofstream note(run / "stop.txt", std::ios::binary);
            note << error.what() << '\n';
            note.close();
            if (!note) std::cerr << "Could not save the recording stop reason\n";
            throw;
        }
    }
    // Publish a single cue only in a planned series, before any timed
    // samples. The watcher never reads an unfinished marker.
    void pickReady(const char* source, const char* trial, std::chrono::milliseconds remaining) {
        std::ofstream marker;
        marker.exceptions(std::ios::badbit | std::ios::failbit);
        marker.open(run / "pick.pending", std::ios::binary);
        marker << source << ',' << trial << ',' << remaining.count() << '\n';
        marker.close();
        std::filesystem::rename(run / "pick.pending", run / "pick.ready");
    }
    // Preserve the partial. Only a clean wait for South reaching its
    // deadline gets a marker. Audit, roster and I/O failures never do.
    void pickTimeout(const char* source, const char* trial) {
        file.close();
        std::ofstream marker;
        marker.exceptions(std::ios::badbit | std::ios::failbit);
        marker.open(run / "pick.timeout", std::ios::binary);
        marker << source << ',' << trial << '\n';
        marker.close();
    }
    void finish() {
        file.close();
        std::filesystem::rename(run / (name + ".partial"), run / (name + ".csv"));
        std::cerr << "Recorded " << run / (name + ".csv") << '\n';
    }
};

// The CSV is a snapshot format. Reject SDL recordings that would hide
// transitions or additional buttons, even if the final mask looks correct.
struct TriggerAudit {
    bool sampled = false, current = false;
    bool resting = true, excursion = false;
    unsigned changes = 0;
    void observe(float travel) {
        excursion |= TriggerThresholds{}.down(travel, true);
        const bool next = TriggerThresholds{}.down(travel, current);
        if (next != current) ++changes;
        current = next;
    }
    bool matches(float travel) {
        // A snapshot can encode at most one change. It must also reach
        // the same side of the hysteresis band without intermediate events.
        observe(travel);
        const bool atRest = !TriggerThresholds{}.down(travel, true);
        const bool ok = changes <= 1 && current == TriggerThresholds{}.down(travel, sampled) &&
                        !(resting && excursion && atRest);
        resting = atRest;
        excursion = false;
        sampled = current;
        changes = 0;
        return ok;
    }
};

// A visible sweep can leave or enter the deadzone. Reject an excursion
// entirely between two resting snapshots on the same stick.
struct StickAudit {
    float deadzone;
    Vec latest{};
    bool resting = true, excursion = false;
    void observe(bool horizontal, float value) {
        if (horizontal) latest.x = value;
        else latest.y = -value;
        excursion |= std::hypot(latest.x, latest.y) > deadzone;
    }
    bool matches(Vec snapshot) {
        const bool atRest = std::hypot(snapshot.x, snapshot.y) <= deadzone;
        const bool ok = !(resting && excursion && atRest);
        latest = snapshot;
        resting = atRest;
        excursion = false;
        return ok;
    }
};

struct InputAudit {
    StickAudit move{StickSettings{}.moveDeadzone}, look{StickSettings{}.lookDeadzone};
    TriggerAudit lt, rt;
    Buttons downs, ups;
    bool unsupported = false;
    void observe(Device device, const SDL_Event& event) {
        if (device.backend != Backend::SDL3) return;
        if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && event.gaxis.which == device.id) {
            const auto channel = event.gaxis.axis;
            if (channel == SDL_GAMEPAD_AXIS_LEFTX || channel == SDL_GAMEPAD_AXIS_LEFTY)
                move.observe(channel == SDL_GAMEPAD_AXIS_LEFTX, axis(event.gaxis.value));
            if (channel == SDL_GAMEPAD_AXIS_RIGHTX || channel == SDL_GAMEPAD_AXIS_RIGHTY)
                look.observe(channel == SDL_GAMEPAD_AXIS_RIGHTX, axis(event.gaxis.value));
            const auto trigger = sdlTrigger(channel);
            if (trigger == Control::LT) lt.observe(event.gaxis.value / 32767.f);
            if (trigger == Control::RT) rt.observe(event.gaxis.value / 32767.f);
            return;
        }
        if ((event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.type != SDL_EVENT_GAMEPAD_BUTTON_UP) ||
            event.gbutton.which != device.id) return;
        auto& seen = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? downs : ups;
        for (std::size_t i = 0; i < index(Control::LT); ++i) {
            if (event.gbutton.button == sdlButtons[i]) {
                seen.set(i);
                return;
            }
        }
        unsupported = true; // includes Guide, never bind or forward it
    }
    bool matches(const Pad& pad) {
        const auto& buttons = pad.buttons;
        const bool moveOk = move.matches(pad.left), lookOk = look.matches(pad.right);
        const bool leftOk = lt.matches(pad.lt), rightOk = rt.matches(pad.rt);
        const bool ok = !unsupported && (downs & ~buttons).none() && (ups & buttons).none();
        unsupported = false;
        downs.reset();
        ups.reset();
        return ok && leftOk && rightOk && moveOk && lookOk;
    }
};

class Monitor {
    Mapper mapper;
    std::ostream& output;
    Recording* record;
    const char* planned;
    bool picked = false;
    std::optional<ControllerSession> session;
    Device endpoint{};
    InputAudit audit;
    double elapsed = 0;
    std::int64_t stamp = 0;
public:
    Reading peak{};
    int received = 0, edges = 0, pauses = 0;
    float best = -1;
    const char* source;
    Monitor(const char* name, Recording* recording, const char* trial = nullptr)
        : output(recording ? static_cast<std::ostream&>(recording->file) : std::cout),
          record(recording), planned(trial), source(name) {
        output << "source,step,phase,devices,connected,armed,lx,ly,rx,ry,lt,rt,buttons_hex,"
                  "select,start,move_x,move_y,yaw_deg,pitch_deg,pressed_hex,pause_request";
        if (record)
            output << ",device_id,session_pressed_hex,session_held_hex,session_pause_request,"
                      "session_paused,session_menu,session_wheel,elapsed_us,selection,"
                      "session_move_x,session_move_y,session_yaw_deg,session_pitch_deg";
        output << '\n' << std::fixed << std::setprecision(4);
    }

    void pin(Device device, bool byButton = false) {
        if (!record) return;
        require(!session, "Cannot switch devices during a recording");
        session.emplace(device);
        endpoint = device;
        picked = byButton;
    }

    bool recording() const { return record != nullptr; }
    void ready(std::chrono::steady_clock::duration remaining) {
        if (!planned || !record) return;
        record->pickReady(source, planned, std::chrono::duration_cast<std::chrono::milliseconds>(remaining));
        if (remaining >= std::chrono::seconds(2) &&
            (std::string(source) == "XInput_live" || std::string(source) == "SDL_live"))
            std::cerr << planned << " - press and release South alone now\n";
        planned = nullptr;
    }
    void handleEvent(const SDL_Event& event) {
        if (session && handleSDLInputEvent(*session, event))
            throw TrialError("Selected SDL device changed during recording");
        if (session) audit.observe(endpoint, event);
    }

    Reading sample(Pad pad, int count, int step, const char* phase, float seconds = 1.f / 60) {
        require(audit.matches(pad),
                "Unexpected SDL button or hidden button, stick or trigger transition. Review the layout.");
        if (record) {
            require(session || !pad.connected, "Missing device selection");
            // Sum the same uncapped intervals passed to the mapper. Live runs use
            // steady_clock, the virtual fixture uses its deterministic 60 Hz step.
            if (step) elapsed += seconds;
            const auto next = std::llround(elapsed * 1e6);
            if (picked && step) {
                require(next > stamp, "Recording clock did not advance");
                require(next - stamp <= 100000, "Sampling gap over 100 ms during recording");
            }
            stamp = next;
        }
        Sample s;
        s.pad = pad;
        const auto f = mapper.update(s, seconds);
        Reading row{pad, f, mapper.armed(), count, step};
        received += pad.connected;
        edges += static_cast<int>(f.pressed.count());
        pauses += f.requestPause;
        const float score = float(pad.connected) + std::hypot(pad.left.x, pad.left.y)
            + std::hypot(pad.right.x, pad.right.y) + pad.lt + pad.rt + .1f * pad.buttons.count();
        output << source << ',' << step << ',' << phase << ',' << count << ',' << pad.connected
                  << ',' << row.armed << ',';
        if (record) output << std::defaultfloat << std::setprecision(std::numeric_limits<float>::max_digits10);
        output << pad.left.x << ',' << pad.left.y << ',' << pad.right.x << ',' << pad.right.y << ','
                  << std::fixed << std::setprecision(record ? 6 : 4)
                  << pad.lt << ',' << pad.rt << ',' << std::setprecision(4) << std::hex << pad.buttons.to_ulong() << std::dec << ','
                  << pad.buttons[index(Control::Back)] << ',' << pad.buttons[index(Control::Start)]
                  << ',' << f.movement.x << ',' << f.movement.y << ',' << f.lookDegrees.x
                  << ',' << f.lookDegrees.y << ',' << std::hex << f.pressed.to_ullong() << std::dec
                  << ',' << f.requestPause;
        if (record) {
            if (session) row.route = session->update(endpoint, pad, seconds);
            const auto& route = row.route;
            const auto& g = route.gameplay;
            output << ',';
            if (session) output << endpoint.id;
            output << ',' << std::hex << g.pressed.to_ullong() << ',' << g.held.to_ullong()
                   << std::dec << ',' << g.requestPause << ',' << (session && session->paused())
                   << ',' << index(route.menu) << ',' << index(route.wheel) << ',' << stamp
                   << ',' << (picked ? "pick" : "fixed") << ',' << g.movement.x << ',' << g.movement.y
                   << ',' << g.lookDegrees.x << ',' << g.lookDegrees.y;
        }
        if (score > best) { best = score; peak = row; }
        output << std::endl;
        return row;
    }
};

// The Windows shortcut and the local two-pad fixture share selection,
// timing, event auditing and CSV publication. Only the fixture supplies time.
struct PickTimeout : std::runtime_error {
    PickTimeout() : std::runtime_error("No isolated South press and release within ten seconds") {}
};

class PickedRecording {
    using Clock = std::chrono::steady_clock;
    Monitor& monitor;
    TrialPicker& picker;
    Clock::time_point previous, end;
    const std::chrono::seconds duration;
    int step = 0;
    bool detected = false, present = false, neutral = false;
public:
    PickedRecording(Monitor& output, TrialPicker& selection, Clock::time_point now, bool sweep)
        : monitor(output), picker(selection), previous(now), end(now + std::chrono::seconds(10)),
          duration(sweep ? 20 : 5) {}
    bool pending(Clock::time_point now) const { return now < end; }
    void handleEvent(const SDL_Event& event) {
        picker.observe(event);
        monitor.handleEvent(event);
    }
    std::optional<Reading> update(const std::vector<PadSource>& pads, Clock::time_point now) {
        if (!pending(now)) return {};
        present = !pads.empty();
        detected |= present;
        const auto chosen = picker.update(pads);
        if (!chosen) {
            // The picker has already checked analog rest and rejected
            // anything except South. A stuck press is not an idle timeout.
            neutral = present && std::all_of(pads.begin(), pads.end(),
                [](const PadSource& pad) { return pad.pad.buttons.none(); });
            if (neutral) monitor.ready(end - now);
            return {};
        }
        const auto& source = pads[*chosen];
        if (!step) {
            monitor.pin(source.device, true);
            end = now + duration;
            previous = now;
        }
        const auto result = monitor.sample(source.pad, static_cast<int>(pads.size()), step++, picker.phase(),
                                           std::chrono::duration<float>(now - previous).count());
        previous = now;
        return result;
    }
    void finish() const {
        if (step) {
            // An oversleep can skip the loop entirely at the deadline.
            require(end - previous <= std::chrono::milliseconds(100),
                    "Recording ended more than 100 ms short");
            return;
        }
        // A delayed first connection can still succeed. Only issue the
        // selective retry marker if a controller was available at timeout.
        if (!detected) throw TrialError("No controller detected during the ten-second pick");
        if (!present) throw TrialError("All controllers disappeared before the pick deadline");
        if (!neutral) throw TrialError("South still held at pick deadline");
        throw PickTimeout{};
    }
};

inline void drainTrial(PickedRecording& trial) {
    SDL_UpdateGamepads();
    SDL_Event event{};
    while (SDL_PollEvent(&event)) trial.handleEvent(event);
}

inline std::optional<ControllerFrame> tickRecovery(SDLDriver& driver, float seconds, RestingSDL& others) {
    SDL_UpdateGamepads();
    SDL_Event event{};
    InputAudit audit;
    const auto selected = driver.host().selected();
    auto resting = driver.host().sampledPad().value_or(
        selected ? others.picking.previous(selected->id) : Pad{});
    while (SDL_PollEvent(&event)) {
        checkTrialRawButton(event);
        if (selected) {
            if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
                require(event.gbutton.which == selected->id, "Another controller active during recovery");
            if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
                if (event.gaxis.which == selected->id) checkRestingAxis(resting, event.gaxis);
                else others.observe(event.gaxis);
            }
            audit.observe(*selected, event);
        } else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
            others.picking.observe(event.gaxis);
        }
        // The driver reports selection loss only. A remap can also change
        // the pending pick or the routing of a secondary endpoint.
        driver.handleEvent(event);
        if (event.type == SDL_EVENT_GAMEPAD_REMAPPED || event.type == SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED)
            throw TrialError("SDL mapping changed during recovery");
        require(!driver.host().ambiguous(), "Ambiguous SDL events during recovery pick");
    }
    std::vector<PadSource> candidates;
    const auto frame = driver.tick(seconds, &candidates);
    others.picking.sample(candidates);
    // On a successful pick the driver has already closed the unused
    // handles. RestingSDL checks those pads through its own references.
    const auto current = driver.host().selected();
    if (current) {
        requireMappedButtons(SDL_GetGamepadFromID(current->id));
    } else {
        for (const auto& candidate : candidates)
            requireMappedButtons(SDL_GetGamepadFromID(candidate.device.id));
    }
    others.sample(current);
    require(audit.matches(driver.host().sampledPad().value_or(Pad{})),
            "Unexpected SDL button or hidden transition during recovery");
    return frame;
}


// The sampler supplies only a clock, a wait and a slot reader. Both the
// live and test loops timestamp each snapshot after enumeration and reads.
template<class Timing, class Reader>
void recordPicked(Monitor& monitor, TrialPicker& picker, SDLTrialPads* handles,
                  bool sweep, Timing& timing, Reader readSlot, bool virtualOnly = false) {
    PickedRecording trial(monitor, picker, timing.now(), sweep);
    while (trial.pending(timing.now())) {
        std::vector<PadSource> samples;
        if (handles) {
            drainTrial(trial);
            int count = 0;
            std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), SDL_free);
            require(ids != nullptr, "SDL enumeration failed");
            if (virtualOnly) {
                auto* end = std::remove_if(ids.get(), ids.get() + count,
                    [](SDL_JoystickID id) { return !SDL_IsJoystickVirtual(id); });
                count = static_cast<int>(end - ids.get());
            }
            require(count <= 4, "Expected up to four SDL endpoints");
            samples = handles->read(ids.get(), count);
        } else {
            for (std::uint32_t slot = 0; slot < 4; ++slot) {
                const auto pad = readSlot(slot);
                if (pad.connected) samples.push_back({{Backend::XInput, slot}, pad});
            }
        }
        trial.update(samples, timing.now());
        timing.wait();
    }
    trial.finish();
}

template<class Driver, class Timing, class Tick>
void recordRecovery(std::ostream& output, const char* source, Driver& driver, Timing& timing, Tick tick) {
    auto previous = timing.now();
    RecoveryCapture trial(output, source, previous);
    for (;;) {
        const auto now = timing.now();
        const auto frame = tick(driver, std::chrono::duration<float>(now - previous).count());
        previous = now;
        if (trial.sample(driver.host(), frame, timing.now())) return;
        timing.wait();
    }
}
} // namespace pp::input::diagnostic
