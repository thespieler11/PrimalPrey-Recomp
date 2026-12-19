#pragma once

#include "audio/sound_runtime.hpp"
#include "hud/hud_runtime.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace pp::audio {

struct AudioHudSessionStats {
    std::size_t stepCalls = 0;
    std::size_t forwardedCallBoxEvents = 0;
    std::size_t forwardedEquipmentEvents = 0;
    std::size_t dispatchedSoundEvents = 0;
    std::size_t consoleCommands = 0;
};

struct AudioHudStepResult {
    pp::hud::HudFrameOutput hudFrame{};
    std::vector<CuePlayResult> soundEvents;
    std::vector<CuePlayResult> callBoxSoundEvents;
};

// Unified headless M5 Audio + HUD session coordinator tying together:
//   - pp::hud::HudRuntime (reticle, compass/radar, fonts, screens, optics, callbox)
//   - pp::audio::SoundRuntime (bank, cues, listener, emitters, weather, buses)
//
// Each step() advances both runtimes deterministically, routes any drained
// SDECallBox audio events from HudRuntime into SoundRuntime::dispatchCallBoxEvents(),
// and exposes unified console command routing and status reporting.
class AudioHudSession {
public:
    explicit AudioHudSession(IAudioBackend& backend) noexcept : sound_(backend) {}

    // Load WAV corpus + scripts into SoundRuntime and STX metadata into HudRuntime.
    // Attempts both even if one fails so all diagnostics are collected in `errors`.
    bool loadCorpus(const std::filesystem::path& audioDir,
                    const std::filesystem::path& scriptsDir,
                    const std::filesystem::path& stxDir,
                    std::vector<std::string>* errors = nullptr);

    // Advance HUD and Audio by `dtSec` and forward callbox audio events.
    AudioHudStepResult step(const pp::hud::HudSnapshot& snapshot,
                            double dtSec,
                            const pp::hud::HudRuntimeInputs& hudInputs = {},
                            const HudAudioTriggers& audioTriggers = {},
                            float eyeHeight = 0.0f,
                            IAudioBackend* liveTarget = nullptr);

    // Route a console command to session diagnostics, SoundRuntime, or HudRuntime.
    // Supported session commands:
    //   "session [status|stats|audit|help|?|reset]"
    // Returns true if handled.
    bool executeConsoleCommand(std::string_view command, std::string* outMessage = nullptr);

    // Combined multi-line diagnostic report of session, HUD, and sound runtimes.
    std::string formatStatus() const;
    std::string formatStats() const;
    std::string formatAudit() const;
    std::string formatHelp() const;

    // Reset HUD state, sound runtime state, and session counters.
    void reset() noexcept;

    SoundRuntime& sound() noexcept { return sound_; }
    const SoundRuntime& sound() const noexcept { return sound_; }
    pp::hud::HudRuntime& hud() noexcept { return hud_; }
    const pp::hud::HudRuntime& hud() const noexcept { return hud_; }
    const AudioHudSessionStats& stats() const noexcept { return stats_; }

private:
    SoundRuntime sound_;
    pp::hud::HudRuntime hud_{};
    AudioHudSessionStats stats_{};
};

} // namespace pp::audio
