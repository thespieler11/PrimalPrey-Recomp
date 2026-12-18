#pragma once

#include "core/field_session.hpp"
#include "core/geometry.hpp"
#include "core/sound_refs.hpp"
#include "core/wave.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace pp {

// Clean-room, cross-platform audio cue router and active voice tracker.
//
// Bridges FieldAudioCueEvent emissions from FieldSession::step into a tracked
// voice table with optional SoundIndex stem lookup so higher layers (and any
// live XAudio2/WASAPI backend) can consume resolved cues deterministically.
//
// Directly backs SPlayer::vtable[36] (0x004B68D0, vt=0x005C43A0):
//   returns true iff [this+0x250] is in {4, 5, 6} (hurt light/medium/heavy),
//   the player voice slot pointer ([this] via 0x416900) is non-null, and
//   voice->isPlaying() (0x518750) returns non-zero.

inline constexpr float kAudioDefaultOneShotDurationPlaceholder = 0.85f; // PLACEHOLDER: pending PrimalPrey.exe parity — use decoded WAV duration once live audio backend is bound.

inline constexpr std::uint32_t kPlayerHurtSlotFirst = 11u; // SPlayer::vtable[37] (0x004B6738..0x004B67DA): rand() % 3 + 11
inline constexpr std::uint32_t kPlayerHurtSlotLast = 13u;

inline bool isPlayerSoundGroup(const char* soundGroup) noexcept {
    return soundGroup != nullptr && kPlayerSoundGroup != nullptr &&
           std::strcmp(soundGroup, kPlayerSoundGroup) == 0;
}

inline bool isWeaponSoundGroup(const char* soundGroup) noexcept {
    return soundGroup != nullptr && kWeaponSoundGroup != nullptr &&
           std::strcmp(soundGroup, kWeaponSoundGroup) == 0;
}

inline bool isPlayerHurtSoundSlot(const char* soundGroup, std::uint32_t soundSlot) noexcept {
    return isPlayerSoundGroup(soundGroup) &&
           soundSlot >= kPlayerHurtSlotFirst &&
           soundSlot <= kPlayerHurtSlotLast;
}

inline bool isPlayerDeathSoundSlot(const char* soundGroup, std::uint32_t soundSlot) noexcept {
    return isPlayerSoundGroup(soundGroup) &&
           (soundSlot == kPlayerDeathSoundSlotPrimary ||
            soundSlot == kPlayerDeathSoundSlotSecondary);
}

inline bool sameCStrOrNull(const char* a, const char* b) noexcept {
    if (a == b) return true;
    if (a == nullptr || b == nullptr) return false;
    return std::strcmp(a, b) == 0;
}

inline float waveDurationSeconds(const Wave& wave) noexcept {
    if (wave.sampleRate == 0u || wave.sampleFrames == 0u) return 0.0f;
    const double seconds =
        static_cast<double>(wave.sampleFrames) / static_cast<double>(wave.sampleRate);
    if (!std::isfinite(seconds) || seconds <= 0.0) return 0.0f;
    return static_cast<float>(seconds);
}

struct AudioVoiceHandle {
    std::uint64_t id = 0u;
    ActorId actorId = kInvalidActorId;
    std::size_t animalIndex = 0u;
    Point position{0.0f, 0.0f, 0.0f};
    float pitchScale = 1.0f;
    std::string soundName;
    std::string soundGroup;
    std::uint32_t soundSlot = 0u;
    bool looping = false;
    float remainingSeconds = 0.0f;
    bool active = false;
    std::vector<std::size_t> resolvedWavIndices;
};

struct AudioRouterStats {
    std::uint64_t cuesReceived = 0u;
    std::uint64_t oneShotsStarted = 0u;
    std::uint64_t loopsStarted = 0u;
    std::uint64_t loopsStopped = 0u;
    std::uint64_t playerHurtCues = 0u;
    std::uint64_t playerDeathCues = 0u;
    std::uint64_t dinosaurCallCues = 0u;
    std::uint64_t weaponLoopCues = 0u;
    std::uint64_t voicesRetired = 0u;
    std::uint64_t wavResolutions = 0u;
    std::uint64_t wavDurationHits = 0u;
    std::size_t activeVoiceCount = 0u;
    std::size_t activeLoopCount = 0u;
    bool playerHurtVoiceActive = false;
};

struct AudioCueDispatchRecord {
    std::uint64_t voiceId = 0u;
    bool stoppedLoop = false;
    std::vector<std::size_t> resolvedWavIndices;
};

class AudioCueRouter {
public:
    AudioCueRouter() = default;

    void setDefaultOneShotDurationSeconds(float seconds) noexcept {
        if (std::isfinite(seconds) && seconds > 0.0f) {
            defaultOneShotDurationSeconds_ = seconds;
        }
    }

    float defaultOneShotDurationSeconds() const noexcept {
        return defaultOneShotDurationSeconds_;
    }

    bool setWavStemDuration(std::string_view nameOrStem, float durationSeconds) {
        if (!std::isfinite(durationSeconds) || durationSeconds <= 0.0f) return false;
        std::string key = normalizeWavStem(nameOrStem);
        if (key.empty()) return false;
        wavStemDurations_[std::move(key)] = durationSeconds;
        return true;
    }

    bool registerWaveDuration(std::string_view nameOrStem, const Wave& wave) {
        return setWavStemDuration(nameOrStem, waveDurationSeconds(wave));
    }

    void clearWavDurations() noexcept {
        wavStemDurations_.clear();
    }

    std::size_t registeredWavDurationCount() const noexcept {
        return wavStemDurations_.size();
    }

    float lookupWavDuration(const char* soundName,
                            const std::vector<std::size_t>& resolvedWavIndices,
                            const SoundIndex* soundIndex) const noexcept {
        if (soundName != nullptr && soundName[0] != '\0') {
            const auto it = wavStemDurations_.find(normalizeWavStem(soundName));
            if (it != wavStemDurations_.end()) return it->second;
        }
        if (soundIndex != nullptr) {
            const auto& wavs = soundIndex->wavs();
            for (const std::size_t idx : resolvedWavIndices) {
                if (idx >= wavs.size()) continue;
                const auto it = wavStemDurations_.find(wavs[idx].normalizedStem);
                if (it != wavStemDurations_.end()) return it->second;
            }
        }
        return 0.0f;
    }

    void reset() noexcept {
        voices_.clear();
        nextVoiceId_ = 1u;
        stats_ = AudioRouterStats{};
    }

    AudioCueDispatchRecord submitCue(const FieldAudioCueEvent& cue,
                                     const SoundIndex* soundIndex = nullptr,
                                     float durationOverrideSeconds = 0.0f) {
        AudioCueDispatchRecord record{};
        ++stats_.cuesReceived;

        if (isWeaponSoundGroup(cue.soundGroup)) {
            ++stats_.weaponLoopCues;
        } else if (isPlayerHurtSoundSlot(cue.soundGroup, cue.soundSlot)) {
            ++stats_.playerHurtCues;
        } else if (isPlayerDeathSoundSlot(cue.soundGroup, cue.soundSlot)) {
            ++stats_.playerDeathCues;
        } else if (cue.soundGroup == nullptr && cue.soundName == nullptr) {
            ++stats_.dinosaurCallCues;
        }

        if (cue.stopLoop) {
            record.stoppedLoop = stopMatchingLoops(cue.actorId, cue.soundGroup, cue.soundName);
            refreshActiveCounts();
            return record;
        }

        std::vector<std::size_t> wavIndices;
        if (soundIndex != nullptr && cue.soundName != nullptr && cue.soundName[0] != '\0') {
            wavIndices = soundIndex->lookupWavStem(cue.soundName);
            if (!wavIndices.empty()) {
                ++stats_.wavResolutions;
            }
        }

        if (cue.looping) {
            for (AudioVoiceHandle& v : voices_) {
                if (!v.active || !v.looping) continue;
                if (v.actorId == cue.actorId &&
                    sameCStrOrNull(v.soundGroup.empty() ? nullptr : v.soundGroup.c_str(), cue.soundGroup) &&
                    sameCStrOrNull(v.soundName.empty() ? nullptr : v.soundName.c_str(), cue.soundName)) {
                    v.position = cue.position;
                    v.pitchScale = sanitizePitch(cue.pitchScale);
                    if (!wavIndices.empty()) {
                        v.resolvedWavIndices = wavIndices;
                    }
                    record.voiceId = v.id;
                    record.resolvedWavIndices = v.resolvedWavIndices;
                    refreshActiveCounts();
                    return record;
                }
            }
        }

        AudioVoiceHandle voice{};
        voice.id = nextVoiceId_++;
        voice.actorId = cue.actorId;
        voice.animalIndex = cue.animalIndex;
        voice.position = cue.position;
        voice.pitchScale = sanitizePitch(cue.pitchScale);
        if (cue.soundName != nullptr) voice.soundName = cue.soundName;
        if (cue.soundGroup != nullptr) voice.soundGroup = cue.soundGroup;
        voice.soundSlot = cue.soundSlot;
        voice.looping = cue.looping;
        float duration = defaultOneShotDurationSeconds_;
        if (!cue.looping) {
            if (std::isfinite(durationOverrideSeconds) && durationOverrideSeconds > 0.0f) {
                duration = durationOverrideSeconds;
            } else {
                const float wavDuration = lookupWavDuration(cue.soundName, wavIndices, soundIndex);
                if (wavDuration > 0.0f) {
                    duration = wavDuration;
                    ++stats_.wavDurationHits;
                }
            }
        }
        voice.remainingSeconds = cue.looping ? 0.0f : duration;
        voice.active = true;
        voice.resolvedWavIndices = wavIndices;

        record.voiceId = voice.id;
        record.resolvedWavIndices = voice.resolvedWavIndices;
        voices_.push_back(std::move(voice));

        if (cue.looping) {
            ++stats_.loopsStarted;
        } else {
            ++stats_.oneShotsStarted;
        }
        refreshActiveCounts();
        return record;
    }

    void advance(double dtSeconds) {
        if (!(dtSeconds > 0.0) || !std::isfinite(dtSeconds)) {
            refreshActiveCounts();
            return;
        }
        const float dt = static_cast<float>(dtSeconds);
        for (AudioVoiceHandle& v : voices_) {
            if (!v.active || v.looping) continue;
            v.remainingSeconds -= dt;
            if (v.remainingSeconds <= 0.0f) {
                v.remainingSeconds = 0.0f;
                v.active = false;
                ++stats_.voicesRetired;
            }
        }
        voices_.erase(
            std::remove_if(voices_.begin(), voices_.end(),
                           [](const AudioVoiceHandle& v) { return !v.active; }),
            voices_.end());
        refreshActiveCounts();
    }

    bool hasActiveVoice(std::uint64_t voiceId) const noexcept {
        for (const AudioVoiceHandle& v : voices_) {
            if (v.active && v.id == voiceId) return true;
        }
        return false;
    }

    bool hasActiveLoop(ActorId actorId, const char* soundGroup, const char* soundName) const noexcept {
        for (const AudioVoiceHandle& v : voices_) {
            if (!v.active || !v.looping) continue;
            if (v.actorId == actorId &&
                sameCStrOrNull(v.soundGroup.empty() ? nullptr : v.soundGroup.c_str(), soundGroup) &&
                sameCStrOrNull(v.soundName.empty() ? nullptr : v.soundName.c_str(), soundName)) {
                return true;
            }
        }
        return false;
    }

    // Matches the voice->isPlaying() (0x518750) portion of SPlayer::vtable[36] (0x004B68D0).
    bool isPlayerHurtVoicePlaying() const noexcept {
        for (const AudioVoiceHandle& v : voices_) {
            if (v.active && isPlayerHurtSoundSlot(
                                v.soundGroup.empty() ? nullptr : v.soundGroup.c_str(),
                                v.soundSlot)) {
                return true;
            }
        }
        return false;
    }

    // Matches SPlayer::vtable[36] (0x004B68D0, vt=0x005C43A0):
    //   hurt state in {4, 5, 6} AND active player hurt voice is playing.
    bool isPlayerHurtAndPlaying(std::uint32_t playerHurtState) const noexcept {
        return playerStateIsHurt(playerHurtState) && isPlayerHurtVoicePlaying();
    }

    const std::vector<AudioVoiceHandle>& activeVoices() const noexcept { return voices_; }
    const AudioRouterStats& stats() const noexcept { return stats_; }

private:
    static float sanitizePitch(float pitch) noexcept {
        if (!std::isfinite(pitch) || pitch <= 0.0f) return 1.0f;
        return pitch;
    }

    bool stopMatchingLoops(ActorId actorId, const char* soundGroup, const char* soundName) noexcept {
        bool stoppedAny = false;
        for (AudioVoiceHandle& v : voices_) {
            if (!v.active || !v.looping) continue;
            if (v.actorId == actorId &&
                sameCStrOrNull(v.soundGroup.empty() ? nullptr : v.soundGroup.c_str(), soundGroup) &&
                sameCStrOrNull(v.soundName.empty() ? nullptr : v.soundName.c_str(), soundName)) {
                v.active = false;
                ++stats_.loopsStopped;
                ++stats_.voicesRetired;
                stoppedAny = true;
            }
        }
        voices_.erase(
            std::remove_if(voices_.begin(), voices_.end(),
                           [](const AudioVoiceHandle& v) { return !v.active; }),
            voices_.end());
        return stoppedAny;
    }

    void refreshActiveCounts() noexcept {
        std::size_t active = 0u;
        std::size_t loops = 0u;
        bool hurtPlaying = false;
        for (const AudioVoiceHandle& v : voices_) {
            if (!v.active) continue;
            ++active;
            if (v.looping) ++loops;
            if (isPlayerHurtSoundSlot(v.soundGroup.empty() ? nullptr : v.soundGroup.c_str(),
                                      v.soundSlot)) {
                hurtPlaying = true;
            }
        }
        stats_.activeVoiceCount = active;
        stats_.activeLoopCount = loops;
        stats_.playerHurtVoiceActive = hurtPlaying;
    }

    std::vector<AudioVoiceHandle> voices_;
    std::map<std::string, float> wavStemDurations_;
    std::uint64_t nextVoiceId_ = 1u;
    float defaultOneShotDurationSeconds_ = kAudioDefaultOneShotDurationPlaceholder;
    AudioRouterStats stats_{};
};

} // namespace pp
