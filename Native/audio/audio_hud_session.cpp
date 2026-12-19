#include "audio/audio_hud_session.hpp"

#include <cctype>
#include <sstream>

namespace pp::audio {

namespace {

std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::vector<std::string_view> splitTokens(std::string_view sv) {
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < sv.size()) {
        while (i < sv.size() && std::isspace(static_cast<unsigned char>(sv[i]))) ++i;
        const std::size_t start = i;
        while (i < sv.size() && !std::isspace(static_cast<unsigned char>(sv[i]))) ++i;
        if (i > start) {
            tokens.push_back(sv.substr(start, i - start));
        }
    }
    return tokens;
}

} // namespace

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
    const auto tokens = splitTokens(command);
    if (!tokens.empty() && toLowerAscii(tokens[0]) == "session") {
        if (tokens.size() == 1 ||
            (tokens.size() == 2 && toLowerAscii(tokens[1]) == "status")) {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = formatStatus();
            return true;
        }
        if (tokens.size() == 2) {
            const std::string sub = toLowerAscii(tokens[1]);
            if (sub == "help" || sub == "?") {
                ++stats_.consoleCommands;
                if (outMessage) *outMessage = formatHelp();
                return true;
            }
            if (sub == "stats") {
                ++stats_.consoleCommands;
                if (outMessage) *outMessage = formatStats();
                return true;
            }
            if (sub == "audit") {
                ++stats_.consoleCommands;
                if (outMessage) *outMessage = formatAudit();
                return true;
            }
            if (sub == "reset") {
                reset();
                if (outMessage) *outMessage = "AudioHudSession reset.";
                return true;
            }
        }
        return false;
    }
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

std::string AudioHudSession::formatStats() const {
    std::ostringstream oss;
    oss << "steps=" << stats_.stepCalls
        << " soundEvents=" << stats_.dispatchedSoundEvents
        << " forwardedCallBox=" << stats_.forwardedCallBoxEvents
        << " forwardedEquip=" << stats_.forwardedEquipmentEvents
        << " commands=" << stats_.consoleCommands
        << " hudUpdates=" << hud_.stats().updateCalls
        << " hudCommands=" << hud_.stats().consoleCommands;
    return oss.str();
}

std::string AudioHudSession::formatAudit() const {
    const CueCoverageReport cues = sound_.auditCueCoverage();
    const EmitterAuditReport emitters = sound_.auditEmitters();
    std::ostringstream oss;
    oss << hud_.formatAudit() << "\n"
        << "audioAudit: clips=" << cues.totalClips
        << " bound=" << cues.boundClips
        << " unbound=" << cues.unboundStems.size()
        << " missingCue=" << cues.missingCueStems.size()
        << " complete=" << (cues.complete() ? 1 : 0)
        << " emitters=" << emitters.resolvedEmitters << "/" << emitters.totalEmitters
        << " unresolvedEmitters=" << emitters.unresolvedIds.size();
    return oss.str();
}

std::string AudioHudSession::formatHelp() const {
    return "Session commands:\n"
           " STATUS - Shows combined session, HUD, and sound status\n"
           " STATS - Shows session and HUD runtime counters\n"
           " AUDIT - Audits HUD STX/font readiness and audio cue/emitter coverage\n"
           " HELP - Lists session diagnostic commands\n"
           " RESET - Resets HUD, sound runtime, and session counters\n"
           "Also routes all SOUND ... and HUD ... commands.";
}

std::string AudioHudSession::formatStatus() const {
    std::ostringstream oss;
    oss << "AudioHudSession: " << formatStats() << "\n";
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
