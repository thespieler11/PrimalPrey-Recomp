#pragma once

#include "audio/audio_mixer.hpp"
#include "hud/hud_layout.hpp"

#include <string>
#include <vector>

namespace pp::audio {

// Explicit edge/action triggers that are not derivable purely by diffing
// two HudSnapshot values (e.g. a dry-fire click or a footstep contact).
struct HudAudioTriggers {
    bool dryFireAttempt = false;
    bool footstep = false;
    bool footstepInWater = false;
};

struct HudAudioEvent {
    AudioCueCategory category = AudioCueCategory::Unknown;
    std::string cueId;
    SpatialSoundParams params{};
};

// Build a ListenerState from a HudSnapshot using the same world convention
// as pp::hud::computeBearingDegrees (+Z = North / 0 deg, +X = East / 90 deg, clockwise).
ListenerState computeListenerFromHud(const pp::hud::HudSnapshot& snapshot,
                                     float eyeHeight = 0.0f) noexcept;

// Stateful edge-detector that diffs consecutive HudSnapshot frames and emits
// deterministic audio cue events for weapon fire/reload, dry-fire, footsteps,
// and UI callbox activation.
class HudAudioDispatcher {
public:
    void reset() noexcept;

    // Diff `current` against the previously observed snapshot and update state.
    // The very first call after construction/reset establishes the baseline
    // and only emits explicit trigger events (dryFireAttempt, footstep).
    std::vector<HudAudioEvent> diff(const pp::hud::HudSnapshot& current,
                                    const HudAudioTriggers& triggers = {});

    // Diff and immediately play all resulting events on `backend`.
    // Tries playCueAt() first, then falls back to playCategoryAt() if the
    // cue id is not explicitly bound in `cues`.
    std::vector<CuePlayResult> dispatch(IAudioBackend& backend,
                                        const AudioBank& bank,
                                        AudioCueTable& cues,
                                        const pp::hud::HudSnapshot& current,
                                        const HudAudioTriggers& triggers = {},
                                        float eyeHeight = 0.0f);

private:
    bool hasPrevious_ = false;
    pp::hud::HudSnapshot previous_{};
};

} // namespace pp::audio
