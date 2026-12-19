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
#include <filesystem>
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

inline bool isPlayerFootstepCue(const char* soundGroup, std::uint32_t soundSlot) noexcept {
    return isPlayerSoundGroup(soundGroup) && isPlayerFootstepSoundSlot(soundSlot);
}

inline bool isDinosaurFootstepSoundGroup(const char* soundGroup) noexcept {
    return soundGroup != nullptr &&
           (std::strcmp(soundGroup, kDinosaurFootSoundGroup) == 0 ||
            std::strcmp(soundGroup, kDinosaurSplashSoundGroup) == 0);
}

inline bool sameCStrOrNull(const char* a, const char* b) noexcept {
    if (a == b) return true;
    if (a == nullptr || b == nullptr) return false;
    return std::strcmp(a, b) == 0;
}

inline bool isVoiceSpatialized(const char* soundGroup) noexcept {
    return !isPlayerSoundGroup(soundGroup) && !isWeaponSoundGroup(soundGroup);
}

// Resolves the effective sound name for a cue: uses cue.soundName when non-empty,
// or falls back to the exact 14-slot PlayerSounds table (0x005FAC64..0x005FAE1C)
// for "PlayerSounds" cues emitted with only a soundSlot.
inline const char* resolveCueSoundName(const FieldAudioCueEvent& cue) noexcept {
    if (cue.soundName != nullptr && cue.soundName[0] != '\0') {
        return cue.soundName;
    }
    if (isPlayerSoundGroup(cue.soundGroup)) {
        const std::string_view slotName = resolvePlayerSoundName(cue.soundSlot);
        if (!slotName.empty()) {
            return slotName.data();
        }
    }
    return nullptr;
}

inline float waveDurationSeconds(const Wave& wave) noexcept {
    if (wave.sampleRate == 0u || wave.sampleFrames == 0u) return 0.0f;
    const double seconds =
        static_cast<double>(wave.sampleFrames) / static_cast<double>(wave.sampleRate);
    if (!std::isfinite(seconds) || seconds <= 0.0) return 0.0f;
    return static_cast<float>(seconds);
}

struct AudioListenerState {
    Point position{0.0f, 0.0f, 0.0f};
    Point forward{0.0f, 0.0f, 1.0f};
    Point right{1.0f, 0.0f, 0.0f};

    static AudioListenerState fromYaw(const Point& pos, float yawRadians) noexcept {
        const float s = std::isfinite(yawRadians) ? std::sin(yawRadians) : 0.0f;
        const float c = std::isfinite(yawRadians) ? std::cos(yawRadians) : 1.0f;
        AudioListenerState state{};
        state.position = pos;
        // Matches ground_walk.hpp basis (+X right, +Y up, +Z forward).
        state.forward = Point{s, 0.0f, c};
        state.right = Point{c, 0.0f, -s};
        return state;
    }
};

// SDXSound3DBuffer constructor defaults (exe 0x005922D0, vt=0x005C7B6C):
//   [this+0x9c] = 360 (0x168) inside cone angle deg (0x005922EC)
//   [this+0xa0] = 360 (0x168) outside cone angle deg (0x00592315)
//   [this+0xa8] = 1.0e9f (0x4e6e6b28, DS3D_DEFAULTMAXDISTANCE) (0x0059231B)
//   [this+0xac] = 1.0f   (0x3f800000, DS3D_DEFAULTMINDISTANCE) (0x00592325)
inline constexpr float kOriginalSound3DMinDistance = 1.0f;
inline constexpr float kOriginalSound3DMaxDistance = 1.0e9f;
inline constexpr float kOriginalSound3DRolloffFactor = 1.0f; // DS3D_DEFAULTROLLOFFFACTOR
inline constexpr int kOriginalSound3DConeAngleDeg = 360;

struct AudioSpatialParams {
    // Matches SDXSound3DBuffer default [this+0xac] = 1.0f (exe 0x00592325).
    float minDistance = kOriginalSound3DMinDistance;
    // Aligned with kSoundCullDistance (400.0f, exe 0x004C59C0 / 0x004C5A0C, .rdata 0x005C1634)
    // and SSound::Create3DBuffer DSBCAPS_MUTE3DATMAXDISTANCE (0x004C48DB) so default spatial
    // attenuation does not hard-mute voices inside (240, 400] before dispatch culling.
    float maxDistance = kSoundCullDistance;
    // Verified: SDXSound3DListener::SetRolloffFactor (0x00593050, COM [lpVtbl+0x3c]),
    // SetAllParameters (0x00592EE0), SetDistanceFactor (0x00592F20), and
    // SetDopplerFactor (0x00592F60) have 0 direct callers and 0 data/vtable refs in
    // original-1.0.0.1.bin (only SetOrientation 0x00592FA0 and SetPosition 0x00592FF0
    // are called, at 0x004C1064/0x004C4888 and 0x004C107A/0x004C4811), so the exe
    // retains DS3D_DEFAULTROLLOFFFACTOR = 1.0f.
    float rolloffFactor = kOriginalSound3DRolloffFactor;
};

struct AudioSpatialGain {
    float gain = 1.0f;
    float pan = 0.0f;      // [-1 = full left, 0 = center, +1 = full right]
    float distance = 0.0f;
};

// Pure inverse-clamped distance attenuation + stereo pan helper.
// Non-spatialized voices (player pain/footsteps, weapon fire/loops) return gain=1, pan=0.
// PrimalPrey.exe SSound::Create3DBuffer (0x004C48DB) creates 3D buffers with DSBCAPS=0x200b2
// (DSBCAPS_STATIC | DSBCAPS_CTRL3D | DSBCAPS_CTRLFREQUENCY | DSBCAPS_CTRLVOLUME |
// DSBCAPS_MUTE3DATMAXDISTANCE), so voices are hard-muted once dist >= maxDistance.
inline constexpr std::uint32_t kOriginalSound3DBufferCaps = 0x000200b2u;

// Matches SSound 3D distance helper (exe 0x004C4AA9, called by 0x004C5A07):
// returns kSoundDistanceFallback (10000.0f, 0x005C1F78) for invalid/non-finite deltas,
// otherwise Euclidean 3D sqrt(dx^2 + dy^2 + dz^2) (0x004C4BAC..0x004C4BE8).
inline float computeAudioDistance(const Point& sourcePosition,
                                  const Point& listenerPosition) noexcept {
    const float dx = sourcePosition.x - listenerPosition.x;
    const float dy = sourcePosition.y - listenerPosition.y;
    const float dz = sourcePosition.z - listenerPosition.z;
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz)) {
        return kSoundDistanceFallback;
    }
    const float distSq = dx * dx + dy * dy + dz * dz;
    if (!std::isfinite(distSq) || distSq < 0.0f) {
        return kSoundDistanceFallback;
    }
    return (distSq > 0.0f) ? std::sqrt(distSq) : 0.0f;
}

inline AudioSpatialGain computeAudioSpatialGain(
    const Point& sourcePosition,
    const AudioListenerState& listener,
    const AudioSpatialParams& params = AudioSpatialParams{},
    bool spatialized = true) noexcept {
    AudioSpatialGain out{};
    if (!spatialized) {
        return out;
    }
    const float dx = sourcePosition.x - listener.position.x;
    const float dy = sourcePosition.y - listener.position.y;
    const float dz = sourcePosition.z - listener.position.z;
    const float dist = computeAudioDistance(sourcePosition, listener.position);
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz)) {
        out.gain = 0.0f;
        out.distance = dist;
        return out;
    }
    out.distance = dist;

    const float minD = (std::isfinite(params.minDistance) && params.minDistance > 0.0f)
                           ? params.minDistance
                           : 1.0f;
    const float maxD = (std::isfinite(params.maxDistance) && params.maxDistance > minD)
                           ? params.maxDistance
                           : minD;
    const float rolloff = (std::isfinite(params.rolloffFactor) && params.rolloffFactor >= 0.0f)
                              ? params.rolloffFactor
                              : 1.0f;

    if (dist <= minD) {
        out.gain = 1.0f;
    } else if (dist >= maxD) {
        out.gain = 0.0f;
    } else {
        const float denom = minD + rolloff * (dist - minD);
        out.gain = (denom > 0.0f) ? std::clamp(minD / denom, 0.0f, 1.0f) : 0.0f;
    }

    if (dist > 1.0e-4f) {
        const float invDist = 1.0f / dist;
        const float rx = listener.right.x;
        const float ry = listener.right.y;
        const float rz = listener.right.z;
        const float rLenSq = rx * rx + ry * ry + rz * rz;
        if (std::isfinite(rLenSq) && rLenSq > 1.0e-6f) {
            const float invRLen = 1.0f / std::sqrt(rLenSq);
            const float dot = (dx * rx + dy * ry + dz * rz) * invDist * invRLen;
            out.pan = std::clamp(dot, -1.0f, 1.0f);
        }
    }
    return out;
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
    std::uint64_t playerFootstepCues = 0u;
    std::uint64_t dinosaurFootstepCues = 0u;
    std::uint64_t dinosaurCallCues = 0u;
    std::uint64_t weaponLoopCues = 0u;
    std::uint64_t voicesRetired = 0u;
    std::uint64_t wavResolutions = 0u;
    std::uint64_t wavDurationHits = 0u;
    std::uint64_t cuesCulledByDistance = 0u;
    std::size_t activeVoiceCount = 0u;
    std::size_t activeLoopCount = 0u;
    bool playerHurtVoiceActive = false;
};

struct AudioCueDispatchRecord {
    std::uint64_t voiceId = 0u;
    bool stoppedLoop = false;
    bool culledByDistance = false;
    std::vector<std::size_t> resolvedWavIndices;
};

// Optional live playback backend hook (e.g. XAudio2 / WASAPI or a deterministic test double).
// AudioCueRouter owns cue routing and duration fallback; the backend owns hardware voice playback.
class IAudioPlaybackBackend {
public:
    virtual ~IAudioPlaybackBackend() = default;
    virtual void onVoiceStarted(const AudioVoiceHandle& voice) = 0;
    virtual void onVoiceStopped(std::uint64_t voiceId) = 0;
    virtual void onAdvance(double dtSeconds) = 0;
    virtual bool isVoicePlaying(std::uint64_t voiceId) const noexcept = 0;
    virtual void onVoiceUpdated(const AudioVoiceHandle& voice) { (void)voice; }
    virtual void onListenerUpdated(const AudioListenerState& listener) { (void)listener; }
};

struct WavDurationScanResult {
    std::size_t filesScanned = 0u;
    std::size_t durationsRegistered = 0u;
    std::size_t filesSkipped = 0u;
    double totalDurationSeconds = 0.0;
    std::vector<std::string> wavBasenames;
};

class AudioCueRouter {
public:
    AudioCueRouter() = default;

    void setPlaybackBackend(IAudioPlaybackBackend* backend) noexcept {
        backend_ = backend;
    }

    IAudioPlaybackBackend* playbackBackend() const noexcept {
        return backend_;
    }

    void setListenerState(const AudioListenerState& listener) noexcept {
        listener_ = listener;
        if (backend_ != nullptr) {
            backend_->onListenerUpdated(listener_);
        }
    }

    const AudioListenerState& listenerState() const noexcept {
        return listener_;
    }

    AudioSpatialGain computeVoiceSpatialGain(
        const AudioVoiceHandle& voice,
        const AudioSpatialParams& params = AudioSpatialParams{}) const noexcept {
        const char* group = voice.soundGroup.empty() ? nullptr : voice.soundGroup.c_str();
        return computeAudioSpatialGain(voice.position, listener_, params, isVoiceSpatialized(group));
    }

    // Opt-in PrimalPrey.exe 0x004C59C0 / 0x004C5A0C distance cull (> 400.0f) for spatialized cues.
    void setDistanceCullEnabled(bool enabled) noexcept {
        distanceCullEnabled_ = enabled;
    }

    bool distanceCullEnabled() const noexcept {
        return distanceCullEnabled_;
    }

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
        if (backend_ != nullptr) {
            for (const AudioVoiceHandle& v : voices_) {
                if (v.active) backend_->onVoiceStopped(v.id);
            }
        }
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
        } else if (isPlayerFootstepCue(cue.soundGroup, cue.soundSlot)) {
            ++stats_.playerFootstepCues;
        } else if (isDinosaurFootstepSoundGroup(cue.soundGroup)) {
            ++stats_.dinosaurFootstepCues;
        } else if (cue.soundGroup == nullptr && cue.soundName == nullptr) {
            ++stats_.dinosaurCallCues;
        }

        const char* effectiveSoundName = resolveCueSoundName(cue);

        if (cue.stopLoop) {
            record.stoppedLoop = stopMatchingLoops(cue.actorId, cue.soundGroup, effectiveSoundName);
            refreshActiveCounts();
            return record;
        }

        if (distanceCullEnabled_ && isVoiceSpatialized(cue.soundGroup)) {
            const float dist = computeAudioDistance(cue.position, listener_.position);
            if (shouldCullSoundByDistance(dist)) {
                record.culledByDistance = true;
                ++stats_.cuesCulledByDistance;
                refreshActiveCounts();
                return record;
            }
        }

        std::vector<std::size_t> wavIndices;
        if (soundIndex != nullptr && effectiveSoundName != nullptr && effectiveSoundName[0] != '\0') {
            wavIndices = soundIndex->lookupWavStem(effectiveSoundName);
            if (!wavIndices.empty()) {
                ++stats_.wavResolutions;
            }
        }

        if (cue.looping) {
            for (AudioVoiceHandle& v : voices_) {
                if (!v.active || !v.looping) continue;
                if (v.actorId == cue.actorId &&
                    sameCStrOrNull(v.soundGroup.empty() ? nullptr : v.soundGroup.c_str(), cue.soundGroup) &&
                    sameCStrOrNull(v.soundName.empty() ? nullptr : v.soundName.c_str(), effectiveSoundName)) {
                    v.position = cue.position;
                    v.pitchScale = sanitizePitch(cue.pitchScale);
                    if (!wavIndices.empty()) {
                        v.resolvedWavIndices = wavIndices;
                    }
                    if (backend_ != nullptr) {
                        backend_->onVoiceUpdated(v);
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
        if (effectiveSoundName != nullptr) voice.soundName = effectiveSoundName;
        if (cue.soundGroup != nullptr) voice.soundGroup = cue.soundGroup;
        voice.soundSlot = cue.soundSlot;
        voice.looping = cue.looping;
        float duration = defaultOneShotDurationSeconds_;
        if (!cue.looping) {
            if (std::isfinite(durationOverrideSeconds) && durationOverrideSeconds > 0.0f) {
                duration = durationOverrideSeconds;
            } else {
                const float wavDuration = lookupWavDuration(effectiveSoundName, wavIndices, soundIndex);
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
        if (backend_ != nullptr) {
            backend_->onVoiceStarted(voices_.back());
        }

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
        if (backend_ != nullptr) {
            backend_->onAdvance(dtSeconds);
        }
        const float dt = static_cast<float>(dtSeconds);
        for (AudioVoiceHandle& v : voices_) {
            if (!v.active || v.looping) continue;
            v.remainingSeconds -= dt;
            if (v.remainingSeconds <= 0.0f) {
                v.remainingSeconds = 0.0f;
                v.active = false;
                if (backend_ != nullptr) {
                    backend_->onVoiceStopped(v.id);
                }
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
    // When a live playback backend is attached, defers to backend->isVoicePlaying(id).
    bool isPlayerHurtVoicePlaying() const noexcept {
        for (const AudioVoiceHandle& v : voices_) {
            if (v.active && isPlayerHurtSoundSlot(
                                v.soundGroup.empty() ? nullptr : v.soundGroup.c_str(),
                                v.soundSlot)) {
                if (backend_ == nullptr || backend_->isVoicePlaying(v.id)) {
                    return true;
                }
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
                if (backend_ != nullptr) {
                    backend_->onVoiceStopped(v.id);
                }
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
                if (backend_ == nullptr || backend_->isVoicePlaying(v.id)) {
                    hurtPlaying = true;
                }
            }
        }
        stats_.activeVoiceCount = active;
        stats_.activeLoopCount = loops;
        stats_.playerHurtVoiceActive = hurtPlaying;
    }

    std::vector<AudioVoiceHandle> voices_;
    std::map<std::string, float> wavStemDurations_;
    IAudioPlaybackBackend* backend_ = nullptr;
    AudioListenerState listener_{};
    std::uint64_t nextVoiceId_ = 1u;
    float defaultOneShotDurationSeconds_ = kAudioDefaultOneShotDurationPlaceholder;
    bool distanceCullEnabled_ = false;
    AudioRouterStats stats_{};
};

// Resolves sibling corpus/audio directory relative to corpus/catalog/Dino.cat.
inline std::filesystem::path resolveSiblingAudioDir(const std::filesystem::path& catalogPath) {
    if (catalogPath.empty()) return {};
    return catalogPath.parent_path().parent_path() / "audio";
}

// Non-throwing startup scanner: reads .wav headers under audioDir with pp::Wave,
// registers stem durations into router, and returns sorted wav basenames for SoundIndex.
inline WavDurationScanResult scanWavDurationsFromDirectory(
    const std::filesystem::path& audioDir,
    AudioCueRouter& router) {
    WavDurationScanResult result{};
    std::error_code ec;
    if (audioDir.empty() || !std::filesystem::exists(audioDir, ec) || ec ||
        !std::filesystem::is_directory(audioDir, ec) || ec) {
        return result;
    }

    for (std::filesystem::directory_iterator it(
             audioDir, std::filesystem::directory_options::skip_permission_denied, ec),
         end;
         !ec && it != end; it.increment(ec)) {
        std::error_code entryEc;
        if (!it->is_regular_file(entryEc) || entryEc) continue;
        const std::filesystem::path entryPath = it->path();
        const std::string extLower = normalizeAsciiLower(entryPath.extension().string());
        if (extLower != ".wav") continue;

        ++result.filesScanned;
        const std::string basename = entryPath.filename().string();
        try {
            Reader reader(entryPath);
            const Wave wave(reader);
            const float duration = waveDurationSeconds(wave);
            if (duration > 0.0f && router.setWavStemDuration(basename, duration)) {
                ++result.durationsRegistered;
                result.totalDurationSeconds += static_cast<double>(duration);
                result.wavBasenames.push_back(basename);
            } else {
                ++result.filesSkipped;
            }
        } catch (...) {
            ++result.filesSkipped;
        }
    }

    std::sort(result.wavBasenames.begin(), result.wavBasenames.end());
    return result;
}

} // namespace pp
