#include "audio/sound_scene.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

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

float clamp01(float v) noexcept {
    if (!(v > 0.0f)) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

} // namespace

const char* dinoCueKindGroup(DinoCueKind kind) noexcept {
    switch (kind) {
    case DinoCueKind::Foot:   return "foot";
    case DinoCueKind::Splash: return "splash";
    case DinoCueKind::Vocal:  return "vocal";
    case DinoCueKind::Pain:   return "pain";
    case DinoCueKind::Death:  return "death";
    }
    return "vocal";
}

AudioCueCategory dinoCueFallbackCategory(DinoCueKind kind) noexcept {
    switch (kind) {
    case DinoCueKind::Foot:   return AudioCueCategory::FootstepDirt;
    case DinoCueKind::Splash: return AudioCueCategory::FootstepWater;
    case DinoCueKind::Vocal:  return AudioCueCategory::DinoVocal;
    case DinoCueKind::Pain:   return AudioCueCategory::DinoPain;
    case DinoCueKind::Death:  return AudioCueCategory::DinoDeath;
    }
    return AudioCueCategory::Unknown;
}

SpatialSoundParams applyAreaSoundLimitation(SpatialSoundParams params,
                                            float soundPct) noexcept {
    const float scale = clamp01(soundPct * 0.01f);
    // PLACEHOLDER: pending PrimalPrey.exe parity (Area Limitations sound scaling).
    params.baseGain = std::isfinite(params.baseGain)
        ? std::max(0.0f, params.baseGain) * scale
        : 0.0f;
    return params;
}

CuePlayResult playDinoCue(IAudioBackend& backend,
                          const AudioBank& bank,
                          AudioCueTable& cues,
                          std::string_view dinoName,
                          DinoCueKind kind,
                          const ListenerState& listener,
                          const SpatialSoundParams& params,
                          std::size_t fallbackVariantIndex) {
    const std::string cueId =
        "dino:" + toLowerAscii(dinoName) + ":" + dinoCueKindGroup(kind);
    CuePlayResult res = playCueAt(backend, bank, cues, cueId, listener, params);
    if (res.ok()) {
        return res;
    }
    return playCategoryAt(backend,
                          bank,
                          dinoCueFallbackCategory(kind),
                          fallbackVariantIndex,
                          listener,
                          params);
}

CuePlayResult playProjectileImpact(IAudioBackend& backend,
                                   const AudioBank& bank,
                                   AudioCueTable& cues,
                                   std::string_view schemeName,
                                   std::string_view material,
                                   const ListenerState& listener,
                                   const SpatialSoundParams& params) {
    const std::string base = "proj:" + toLowerAscii(schemeName) + ":";
    const std::string matKey = base + toLowerAscii(material);
    CuePlayResult res = playCueAt(backend, bank, cues, matKey, listener, params);
    if (res.ok()) {
        return res;
    }
    const std::string defaultKey = base + "default";
    if (defaultKey != matKey) {
        return playCueAt(backend, bank, cues, defaultKey, listener, params);
    }
    return res;
}

void ScheduledSoundQueue::schedule(std::string_view cueId,
                                   double delaySec,
                                   const SpatialSoundParams& params,
                                   AudioCueCategory fallbackCategory,
                                   std::size_t fallbackVariantIndex) {
    ScheduledSoundEvent ev{};
    ev.delayRemainingSec = (std::isfinite(delaySec) && delaySec > 0.0) ? delaySec : 0.0;
    ev.cueId.assign(cueId.data(), cueId.size());
    ev.fallbackCategory = fallbackCategory;
    ev.params = params;
    ev.params.position.x = std::isfinite(ev.params.position.x) ? ev.params.position.x : 0.0f;
    ev.params.position.y = std::isfinite(ev.params.position.y) ? ev.params.position.y : 0.0f;
    ev.params.position.z = std::isfinite(ev.params.position.z) ? ev.params.position.z : 0.0f;
    ev.params.baseGain = (std::isfinite(ev.params.baseGain) && ev.params.baseGain > 0.0f)
                             ? ev.params.baseGain
                             : 0.0f;
    ev.params.minDistance = (std::isfinite(ev.params.minDistance) && ev.params.minDistance > 0.0f)
                                ? ev.params.minDistance
                                : kSoundDefaultMinDistance;
    ev.params.maxDistance = (std::isfinite(ev.params.maxDistance) &&
                             ev.params.maxDistance > ev.params.minDistance)
                                ? ev.params.maxDistance
                                : std::max(kSoundDefaultMaxDistance, ev.params.minDistance + 1.0f);
    ev.params.rolloffFactor = (std::isfinite(ev.params.rolloffFactor) &&
                               ev.params.rolloffFactor > 0.0f)
                                  ? ev.params.rolloffFactor
                                  : 1.0f;
    ev.fallbackVariantIndex = fallbackVariantIndex;
    pending_.push_back(std::move(ev));
}

void ScheduledSoundQueue::scheduleDinoDeathDrop(const ScriptAudioConfig& cfg,
                                                std::string_view dinoName,
                                                const SpatialSoundParams& params,
                                                std::size_t fallbackVariantIndex) {
    double delay = 0.0;
    if (const DinoAudioEntry* dino = cfg.findDino(dinoName)) {
        delay = (std::isfinite(dino->deathDropSoundDelaySec) &&
                 dino->deathDropSoundDelaySec > 0.0f)
                    ? static_cast<double>(dino->deathDropSoundDelaySec)
                    : 0.0;
    }
    const std::string cueId = "dino:" + toLowerAscii(dinoName) + ":deathdrop";
    schedule(cueId, delay, params, AudioCueCategory::DinoDeath, fallbackVariantIndex);
}

std::vector<CuePlayResult> ScheduledSoundQueue::tick(
    double dtSec,
    IAudioBackend& backend,
    const AudioBank& bank,
    AudioCueTable& cues,
    const ListenerState& listener,
    const std::function<SpatialSoundParams(SpatialSoundParams)>& paramsTransform) {
    const double step = (std::isfinite(dtSec) && dtSec > 0.0) ? dtSec : 0.0;
    std::vector<CuePlayResult> fired;
    std::vector<ScheduledSoundEvent> remaining;
    remaining.reserve(pending_.size());

    for (auto& ev : pending_) {
        ev.delayRemainingSec -= step;
        if (ev.delayRemainingSec <= 1e-9) {
            const SpatialSoundParams playParams =
                paramsTransform ? paramsTransform(ev.params) : ev.params;
            CuePlayResult res{};
            if (!ev.cueId.empty()) {
                res = playCueAt(backend, bank, cues, ev.cueId, listener, playParams);
            }
            if (!res.ok() && ev.fallbackCategory != AudioCueCategory::Unknown) {
                res = playCategoryAt(backend,
                                     bank,
                                     ev.fallbackCategory,
                                     ev.fallbackVariantIndex,
                                     listener,
                                     playParams);
            }
            fired.push_back(std::move(res));
        } else {
            remaining.push_back(std::move(ev));
        }
    }

    pending_ = std::move(remaining);
    return fired;
}

} // namespace pp::audio
