#include "audio/audio_hud_session.hpp"

#include <sstream>

namespace pp::audio {

bool AudioHudSession::loadCorpus(const std::filesystem::path& audioDir,
                                 const std::filesystem::path& scriptsDir,
                                 const std::filesystem::path& stxDir,
                                 std::vector<std::string>* errors) {
    const bool audioOk = sound_.loadCorpus(audioDir, scriptsDir, errors);
    const bool hudOk = hud_.loadCatalog(stxDir, errors);
    return audioOk && hudOk;
}

AudioHudStepResult AudioHudSession::step(const pp::hud::HudSnapshot& snapshot,
                                         double dtSec,
                                         const pp::hud::HudRuntimeInputs& hudInputs,
                                         const HudAudioTriggers& audioTriggers,
                                         float eyeHeight,
                                         IAudioBackend* liveTarget) {
    AudioHudStepResult out{};
    ++stats_.stepCalls;

    out.hudFrame = hud_.update(snapshot, dtSec, hudInputs);

    // Sync listener, AreaLimitations, HUD edge triggers, scheduler, and emitters.
    out.soundEvents = sound_.update(snapshot, dtSec, audioTriggers, eyeHeight, liveTarget);
    stats_.dispatchedSoundEvents += out.soundEvents.size();

    // Forward callbox audio events drained by HudRuntime through SoundRuntime.
    // On player death (health <= 0), only forward LoopStop so queued
    // LoopStart/Roar/Switch events cannot restart equipment audio after death.
    if (!out.hudFrame.callBoxAudioEvents.empty()) {
        if (snapshot.vitals.health <= 0.0f) {
            std::vector<pp::hud::CallBoxAudioEvent> stopOnly;
            for (const auto& ev : out.hudFrame.callBoxAudioEvents) {
                if (ev.kind == pp::hud::CallBoxAudioEventKind::LoopStop) {
                    stopOnly.push_back(ev);
                }
            }
            if (!stopOnly.empty()) {
                out.callBoxSoundEvents = sound_.dispatchCallBoxEvents(stopOnly);
                stats_.forwardedCallBoxEvents += stopOnly.size();
            }
        } else {
            out.callBoxSoundEvents = sound_.dispatchCallBoxEvents(out.hudFrame.callBoxAudioEvents);
            stats_.forwardedCallBoxEvents += out.hudFrame.callBoxAudioEvents.size();
        }
    }

    return out;
}

bool AudioHudSession::executeConsoleCommand(std::string_view command, std::string* outMessage) {
    if (sound_.executeConsoleCommand(command, outMessage)) {
        ++stats_.consoleCommands;
        return true;
    }
    if (hud_.executeConsoleCommand(command, outMessage)) {
        ++stats_.consoleCommands;
        return true;
    }
    return false;
}

std::string AudioHudSession::formatStatus() const {
    std::ostringstream oss;
    oss << "AudioHudSession: steps=" << stats_.stepCalls
        << " soundEvents=" << stats_.dispatchedSoundEvents
        << " forwardedCallBox=" << stats_.forwardedCallBoxEvents
        << " commands=" << stats_.consoleCommands << "\n";
    oss << hud_.formatStatus() << "\n";
    oss << sound_.formatSoundStatus();
    return oss.str();
}

void AudioHudSession::reset() noexcept {
    hud_.reset();
    sound_.reset();
    stats_ = AudioHudSessionStats{};
}

} // namespace pp::audio
