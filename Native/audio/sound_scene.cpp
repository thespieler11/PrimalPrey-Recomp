#include "audio/sound_scene.hpp"

#include "audio/hud_audio_bridge.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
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

std::string normalizeSpeciesToken(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        if (std::isalpha(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    if (out == "tyrannosaurus" || out == "tyrannosaurusrex") {
        return "trex";
    }
    if (out == "velociraptor") {
        return "raptor";
    }
    if (out.find("triceratops") != std::string::npos || out == "trike") {
        return "triceratops";
    }
    if (out.find("trex") != std::string::npos || out.find("tyrannosaur") != std::string::npos) {
        return "trex";
    }
    if (out.find("utahraptor") != std::string::npos) {
        return "utahraptor";
    }
    if (out.find("styracosaurus") != std::string::npos) {
        return "styracosaurus";
    }
    if (out.find("gastonia") != std::string::npos) {
        return "gastonia";
    }
    if (out.find("iguanodon") != std::string::npos) {
        return "iguanodon";
    }
    if (out.find("lambeosaurus") != std::string::npos) {
        return "lambeosaurus";
    }
    if (out.find("quetzalcoatlus") != std::string::npos) {
        return "quetzalcoatlus";
    }
    if (out.find("troodon") != std::string::npos) {
        return "troodon";
    }
    return out;
}

bool isSmallDinoSpecies(std::string_view species) noexcept {
    return species == "troodon" ||
           species == "utahraptor" ||
           species == "raptor" ||
           species == "velociraptor" ||
           species == "quetzalcoatlus" ||
           species == "oviraptor" ||
           species == "coelophysis" ||
           species == "compsognathus" ||
           species == "compy" ||
           species == "microraptor" ||
           species == "smalldino";
}

const AudioClip* findDinoFootstepClip(const AudioBank& bank,
                                      std::string_view dinoName,
                                      bool splash,
                                      std::size_t variantIndex) {
    const std::string species = normalizeSpeciesToken(dinoName);
    const bool preferSmall = !species.empty() && isSmallDinoSpecies(species);

    auto collect = [&](bool small) {
        std::vector<const AudioClip*> matches;
        const std::string prefix = small
                                       ? (splash ? "as-footstep-small-water" : "as-footstep-small")
                                       : (splash ? "as-footstep-big-water" : "as-footstep-big");
        for (const AudioClip& clip : bank.clips()) {
            const std::string stem = toLowerAscii(clip.stem);
            if (stem.rfind(prefix, 0) != 0) {
                continue;
            }
            if (!splash && stem.find("water") != std::string::npos) {
                continue;
            }
            matches.push_back(&clip);
        }
        return matches;
    };

    std::vector<const AudioClip*> matches = collect(preferSmall);
    if (matches.empty()) {
        matches = collect(!preferSmall);
    }
    if (matches.empty()) {
        return nullptr;
    }
    return matches[variantIndex % matches.size()];
}

const AudioClip* findSpeciesDinoClip(const AudioBank& bank,
                                     std::string_view dinoName,
                                     DinoCueKind kind,
                                     std::size_t variantIndex) {
    if (kind == DinoCueKind::Foot || kind == DinoCueKind::Splash) {
        return findDinoFootstepClip(bank, dinoName, kind == DinoCueKind::Splash, variantIndex);
    }
    if (dinoName.empty() ||
        (kind != DinoCueKind::Vocal &&
         kind != DinoCueKind::Pain &&
         kind != DinoCueKind::Death)) {
        return nullptr;
    }
    const std::string species = normalizeSpeciesToken(dinoName);
    if (species.empty()) {
        return nullptr;
    }

    auto collectForSpecies = [&](std::string_view sp) {
        auto collectMatches = [&](std::string_view token) {
            std::vector<const AudioClip*> matches;
            const std::string prefix = "as-" + std::string(sp) + "-" + std::string(token);
            for (const AudioClip& clip : bank.clips()) {
                const std::string stem = toLowerAscii(clip.stem);
                if (stem.rfind(prefix, 0) != 0) {
                    continue;
                }
                if (stem.size() >= 3u && stem.compare(stem.size() - 3u, 3u, "old") == 0) {
                    continue;
                }
                matches.push_back(&clip);
            }
            return matches;
        };

        std::vector<const AudioClip*> found;
        if (kind == DinoCueKind::Vocal) {
            found = collectMatches("roar");
        } else if (kind == DinoCueKind::Pain) {
            found = collectMatches("pain");
            if (found.empty()) {
                found = collectMatches("roar");
            }
        } else if (kind == DinoCueKind::Death) {
            found = collectMatches("death");
            if (found.empty()) {
                found = collectMatches("pain");
            }
            if (found.empty()) {
                found = collectMatches("roar");
            }
        }
        return found;
    };

    std::vector<const AudioClip*> matches = collectForSpecies(species);
    if (matches.empty() && species == "raptor") {
        // The authentic Primal Prey corpus ships As-Utahraptor-* stems and no As-Raptor-*.
        matches = collectForSpecies("utahraptor");
    }
    if (matches.empty()) {
        return nullptr;
    }
    return matches[variantIndex % matches.size()];
}

float clamp01(float v) noexcept {
    if (!(v > 0.0f)) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

SpatialSoundParams sanitizeSpatialParams(SpatialSoundParams p) noexcept {
    p.position.x = std::isfinite(p.position.x) ? p.position.x : 0.0f;
    p.position.y = std::isfinite(p.position.y) ? p.position.y : 0.0f;
    p.position.z = std::isfinite(p.position.z) ? p.position.z : 0.0f;
    p.baseGain = (std::isfinite(p.baseGain) && p.baseGain > 0.0f) ? p.baseGain : 0.0f;
    p.minDistance = (std::isfinite(p.minDistance) && p.minDistance > 0.0f)
                        ? p.minDistance
                        : kSoundDefaultMinDistance;
    if (!std::isfinite(p.maxDistance) || !(p.maxDistance > p.minDistance)) {
        const float nextMin =
            std::nextafter(p.minDistance, std::numeric_limits<float>::infinity());
        const double fallbackD = std::max(static_cast<double>(kSoundDefaultMaxDistance),
                                          static_cast<double>(p.minDistance) + 1.0);
        const float fallback = static_cast<float>(std::min(
            fallbackD, static_cast<double>(std::numeric_limits<float>::max())));
        p.maxDistance = std::isfinite(nextMin) ? std::max(fallback, nextMin) : p.minDistance;
    }
    p.rolloffFactor = (std::isfinite(p.rolloffFactor) && p.rolloffFactor > 0.0f)
                          ? p.rolloffFactor
                          : 1.0f;
    return p;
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
    const std::string lowerName = toLowerAscii(dinoName);
    const std::string kindGroup = dinoCueKindGroup(kind);
    const std::string cueId = "dino:" + lowerName + ":" + kindGroup;
    CuePlayResult res = playCueAt(backend, bank, cues, cueId, listener, params);
    if (res.ok()) {
        return res;
    }
    const std::string normalized = normalizeSpeciesToken(dinoName);
    if (!normalized.empty() && normalized != lowerName) {
        const std::string normCueId = "dino:" + normalized + ":" + kindGroup;
        res = playCueAt(backend, bank, cues, normCueId, listener, params);
        if (res.ok()) {
            return res;
        }
    }
    if (const AudioClip* clip = findSpeciesDinoClip(bank, dinoName, kind, fallbackVariantIndex)) {
        const SpatialSoundParams safe = sanitizeSpatialParams(params);
        res.stem = clip->stem;
        res.gains = computeSpatialGains(listener, safe);
        backend.setListener(listener);
        res.handle = backend.play(*clip, safe);
        if (res.ok()) {
            return res;
        }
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
    ev.params = sanitizeSpatialParams(params);
    ev.fallbackVariantIndex = fallbackVariantIndex;
    pending_.push_back(std::move(ev));
}

void ScheduledSoundQueue::scheduleDinoDeathDrop(const ScriptAudioConfig& cfg,
                                                std::string_view dinoName,
                                                const SpatialSoundParams& params,
                                                std::size_t fallbackVariantIndex) {
    double delay = 0.0;
    const DinoAudioEntry* dino = cfg.findDino(dinoName);
    const std::string normalized = normalizeSpeciesToken(dinoName);
    if (dino == nullptr && !normalized.empty()) {
        dino = cfg.findDino(normalized);
    }
    if (dino != nullptr) {
        delay = (std::isfinite(dino->deathDropSoundDelaySec) &&
                 dino->deathDropSoundDelaySec > 0.0f)
                    ? static_cast<double>(dino->deathDropSoundDelaySec)
                    : 0.0;
    }
    const std::string resolvedKey = (dino != nullptr && !dino->name.empty())
                                        ? toLowerAscii(dino->name)
                                        : (!normalized.empty() ? normalized : toLowerAscii(dinoName));
    const std::string cueId = "dino:" + resolvedKey + ":deathdrop";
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
                paramsTransform ? sanitizeSpatialParams(paramsTransform(ev.params)) : ev.params;
            CuePlayResult res{};
            if (!ev.cueId.empty()) {
                res = playCueAt(backend, bank, cues, ev.cueId, listener, playParams);
                // When a species has no dedicated "dino:<name>:deathdrop" binding,
                // prefer the authentic corpus "dino:death_drop" (dyno-death-drop)
                // body-thud cue before falling back to a generic DinoDeath roar.
                if (!res.ok() && ev.cueId.size() > 10u &&
                    ev.cueId.compare(ev.cueId.size() - 10u, 10u, ":deathdrop") == 0) {
                    res = playCueAt(backend, bank, cues, kDinoCueDeathDrop, listener, playParams);
                }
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
