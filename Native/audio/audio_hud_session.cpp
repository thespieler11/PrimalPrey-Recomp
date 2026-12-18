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

    // Forward queued usestasismine equipment cue when alive.
    // (usebait has no dedicated .wav in verify-1215/corpus/audio.)
    if (snapshot.vitals.health > 0.0f && !out.hudFrame.equipmentUseEvents.empty()) {
        for (const pp::hud::EquipmentUseKind kind : out.hudFrame.equipmentUseEvents) {
            if (kind == pp::hud::EquipmentUseKind::StasisMine && sound_.soundEnabled()) {
                SpatialSoundParams params{};
                params.position = sound_.listener().position;
                params.baseGain = 0.9f * sound_.buses().effectiveGain(AudioBus::Sfx);
                if (snapshot.areaLimitations.valid) {
                    const float pct = snapshot.areaLimitations.soundPct;
                    const float clamped = pct < 0.0f ? 0.0f : (pct > 100.0f ? 100.0f : pct);
                    params.baseGain *= clamped * 0.01f;
                }
                const CuePlayResult res = playCueAt(
                    sound_.backend(), sound_.bank(), sound_.cues(),
                    kWeaponCueStasisMine, sound_.listener(), params);
                if (res.ok()) {
                    out.soundEvents.push_back(res);
                    ++stats_.dispatchedSoundEvents;
                    ++stats_.forwardedEquipmentEvents;
                }
            }
        }
    }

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
        << " forwardedEquip=" << stats_.forwardedEquipmentEvents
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
