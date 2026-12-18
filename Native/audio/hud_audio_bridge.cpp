#include "audio/hud_audio_bridge.hpp"

#include <cmath>

namespace pp::audio {

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

SpatialSoundParams makeNonPositionalParams(const Vec3& pos, float gain = 1.0f) noexcept {
    SpatialSoundParams p{};
    p.position = pos;
    p.positional = false;
    p.loop = false;
    p.baseGain = gain;
    return p;
}

} // namespace

ListenerState computeListenerFromHud(const pp::hud::HudSnapshot& snapshot,
                                     float eyeHeight) noexcept {
    const float yawRad = pp::hud::normalizeAngleDeg(snapshot.viewerYawDeg) * kDegToRad;
    const float sinY = std::sin(yawRad);
    const float cosY = std::cos(yawRad);

    ListenerState listener{};
    listener.position = Vec3{snapshot.viewerX, eyeHeight, snapshot.viewerZ};
    // +Z = North (0 deg), +X = East (90 deg), clockwise.
    listener.forward = Vec3{sinY, 0.0f, cosY};
    listener.right = Vec3{cosY, 0.0f, -sinY};
    listener.up = Vec3{0.0f, 1.0f, 0.0f};
    return listener;
}

void HudAudioDispatcher::reset() noexcept {
    hasPrevious_ = false;
    previous_ = pp::hud::HudSnapshot{};
}

std::vector<HudAudioEvent> HudAudioDispatcher::diff(const pp::hud::HudSnapshot& current,
                                                    const HudAudioTriggers& triggers) {
    std::vector<HudAudioEvent> events;
    const Vec3 pos{current.viewerX, 0.0f, current.viewerZ};

    if (hasPrevious_) {
        const bool sameSlot = (current.weapon.slotIndex == previous_.weapon.slotIndex);
        if (sameSlot && !previous_.weapon.reloading &&
            current.weapon.ammoInMag < previous_.weapon.ammoInMag) {
            events.push_back(HudAudioEvent{
                AudioCueCategory::WeaponFire,
                audioCueCategoryName(AudioCueCategory::WeaponFire),
                makeNonPositionalParams(pos, 1.0f),
            });
        }
        if (current.weapon.reloading && !previous_.weapon.reloading) {
            events.push_back(HudAudioEvent{
                AudioCueCategory::WeaponReload,
                audioCueCategoryName(AudioCueCategory::WeaponReload),
                makeNonPositionalParams(pos, 0.9f),
            });
        }
        if (current.callboxActive && !previous_.callboxActive) {
            events.push_back(HudAudioEvent{
                AudioCueCategory::UiClick,
                audioCueCategoryName(AudioCueCategory::UiClick),
                makeNonPositionalParams(pos, 0.7f),
            });
        }
    }

    if (triggers.dryFireAttempt) {
        events.push_back(HudAudioEvent{
            AudioCueCategory::WeaponNoAmmo,
            audioCueCategoryName(AudioCueCategory::WeaponNoAmmo),
            makeNonPositionalParams(pos, 0.85f),
        });
    }
    if (triggers.footstep) {
        const AudioCueCategory cat = triggers.footstepInWater
            ? AudioCueCategory::FootstepWater
            : AudioCueCategory::FootstepDirt;
        events.push_back(HudAudioEvent{
            cat,
            audioCueCategoryName(cat),
            makeNonPositionalParams(pos, 0.65f),
        });
    }

    previous_ = current;
    hasPrevious_ = true;
    return events;
}

std::vector<CuePlayResult> HudAudioDispatcher::dispatch(IAudioBackend& backend,
                                                        const AudioBank& bank,
                                                        AudioCueTable& cues,
                                                        const pp::hud::HudSnapshot& current,
                                                        const HudAudioTriggers& triggers,
                                                        float eyeHeight) {
    const ListenerState listener = computeListenerFromHud(current, eyeHeight);
    const std::vector<HudAudioEvent> events = diff(current, triggers);
    std::vector<CuePlayResult> results;
    results.reserve(events.size());

    for (const auto& ev : events) {
        CuePlayResult res = playCueAt(backend, bank, cues, ev.cueId, listener, ev.params);
        if (!res.ok() && ev.category != AudioCueCategory::Unknown) {
            res = playCategoryAt(backend, bank, ev.category, 0, listener, ev.params);
        }
        results.push_back(std::move(res));
    }
    return results;
}

} // namespace pp::audio
