#pragma once

#include "audio/audio_mixer.hpp"
#include "audio/script_audio.hpp"
#include "hud/hud_layout.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace pp::audio {

// High-level dino cue kinds mapped to Dinosaurs.sss cue keys registered by
// bindScriptAudioCues() ("dino:<name>:<group>").
enum class DinoCueKind {
    Foot = 0,
    Splash,
    Vocal,
    Pain,
    Death,
};

const char* dinoCueKindGroup(DinoCueKind kind) noexcept;
AudioCueCategory dinoCueFallbackCategory(DinoCueKind kind) noexcept;

// Apply PrimalPrey.exe Area Limitations sound percentage (VA 0x005F331C:
// "Area Limitations: Vision:%.0f%% Scent:%.0f%% Sound:%.0f%%") to a
// SpatialSoundParams struct. Clamps soundPct to [0, 100] and scales
// baseGain linearly (0% = silent, 100% = unchanged).
// Exact engine attenuation mapping remains pending full disassembly parity.
SpatialSoundParams applyAreaSoundLimitation(SpatialSoundParams params,
                                            float soundPct) noexcept;

inline SpatialSoundParams applyAreaSoundLimitation(
    SpatialSoundParams params,
    const pp::hud::AreaLimitations& limits) noexcept {
    if (!limits.valid) {
        return params;
    }
    return applyAreaSoundLimitation(params, limits.soundPct);
}

// Resolve and play a dino cue ("dino:<lower_name>:<group>") at a 3D world
// position, falling back to `dinoCueFallbackCategory(kind)` if the specific
// dino cue is not bound or its clip is missing in `bank`.
CuePlayResult playDinoCue(IAudioBackend& backend,
                          const AudioBank& bank,
                          AudioCueTable& cues,
                          std::string_view dinoName,
                          DinoCueKind kind,
                          const ListenerState& listener,
                          const SpatialSoundParams& params,
                          std::size_t fallbackVariantIndex = 0);

// Resolve and play a projectile collision impact cue
// ("proj:<lower_scheme>:<lower_material>") with fallback to
// "proj:<lower_scheme>:default" if the requested material is not bound.
CuePlayResult playProjectileImpact(IAudioBackend& backend,
                                   const AudioBank& bank,
                                   AudioCueTable& cues,
                                   std::string_view schemeName,
                                   std::string_view material,
                                   const ListenerState& listener,
                                   const SpatialSoundParams& params);

struct ScheduledSoundEvent {
    double delayRemainingSec = 0.0;
    std::string cueId;
    AudioCueCategory fallbackCategory = AudioCueCategory::Unknown;
    SpatialSoundParams params{};
    std::size_t fallbackVariantIndex = 0;
};

// Deterministic delayed one-shot sound queue supporting gameplay timings such
// as Dinosaurs.sss DeathDropSoundDelay (VA 0x005F29FC).
class ScheduledSoundQueue {
public:
    void clear() noexcept { pending_.clear(); }
    std::size_t pendingCount() const noexcept { return pending_.size(); }

    void schedule(std::string_view cueId,
                  double delaySec,
                  const SpatialSoundParams& params,
                  AudioCueCategory fallbackCategory = AudioCueCategory::Unknown,
                  std::size_t fallbackVariantIndex = 0);

    // Schedule a dino death-drop cue using the dino's DeathDropSoundDelaySec
    // from ScriptAudioConfig (defaults to 0.0s if `dinoName` is not found).
    void scheduleDinoDeathDrop(const ScriptAudioConfig& cfg,
                               std::string_view dinoName,
                               const SpatialSoundParams& params,
                               std::size_t fallbackVariantIndex = 0);

    // Advance all pending timers by `dtSec` (clamped >= 0) and play any events
    // whose delay reaches <= 0, preserving insertion order among simultaneous
    // fires. When `paramsTransform` is provided, it is applied at fire time so
    // live bus/ducking/AreaLimitations/3D settings take effect instead of stale
    // schedule-time snapshots.
    std::vector<CuePlayResult> tick(
        double dtSec,
        IAudioBackend& backend,
        const AudioBank& bank,
        AudioCueTable& cues,
        const ListenerState& listener,
        const std::function<SpatialSoundParams(SpatialSoundParams)>& paramsTransform = {});

private:
    std::vector<ScheduledSoundEvent> pending_;
};

} // namespace pp::audio
