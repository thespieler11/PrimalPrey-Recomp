#include "audio/sound_runtime.hpp"

#include "core/sss.hpp"

#include <exception>
#include <fstream>
#include <sstream>

namespace pp::audio {

namespace {

bool readTextFile(const std::filesystem::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool parseSssFile(const std::filesystem::path& path,
                  pp::sss::Document& doc,
                  std::vector<std::string>* errors) {
    std::string text;
    if (!readTextFile(path, text)) {
        if (errors) {
            errors->push_back("Failed to read script: " + path.string());
        }
        return false;
    }
    try {
        doc = pp::sss::parse(text);
        return true;
    } catch (const std::exception& ex) {
        if (errors) {
            errors->push_back("Failed to parse script " + path.string() + ": " + ex.what());
        }
        return false;
    }
}

} // namespace

bool SoundRuntime::loadCorpus(const std::filesystem::path& audioDir,
                              const std::filesystem::path& scriptsDir,
                              std::vector<std::string>* errors) {
    bool ok = bank_.loadDirectory(audioDir, errors);
    cues_.populateDefaultsFromBank(bank_);

    if (!scriptsDir.empty()) {
        std::error_code ec;
        const auto weatherPath = scriptsDir / "weather.sss";
        if (std::filesystem::exists(weatherPath, ec)) {
            pp::sss::Document doc;
            if (parseSssFile(weatherPath, doc, errors)) {
                weather_.setConfig(parseWeatherAudioConfig(doc));
            } else {
                ok = false;
            }
        }

        const auto equipPath = scriptsDir / "Equip.sss";
        if (std::filesystem::exists(equipPath, ec)) {
            pp::sss::Document doc;
            if (parseSssFile(equipPath, doc, errors)) {
                scriptConfig_.equip = parseEquipAudio(doc);
            } else {
                ok = false;
            }
        }

        const auto dinosPath = scriptsDir / "Dinosaurs.sss";
        if (std::filesystem::exists(dinosPath, ec)) {
            pp::sss::Document doc;
            if (parseSssFile(dinosPath, doc, errors)) {
                scriptConfig_.dinos = parseDinoAudio(doc);
            } else {
                ok = false;
            }
        }

        const auto projPath = scriptsDir / "Projectiles.sss";
        if (std::filesystem::exists(projPath, ec)) {
            pp::sss::Document doc;
            if (parseSssFile(projPath, doc, errors)) {
                scriptConfig_.projectileCollisions = parseProjectileCollisionAudio(doc);
            } else {
                ok = false;
            }
        }
    }

    boundScriptCues_ = bindScriptAudioCues(cues_, scriptConfig_);
    boundProjectileCues_ = bindProjectileCollisionCues(cues_, scriptConfig_.projectileCollisions);
    return ok;
}

void SoundRuntime::populateDefaultCues() {
    cues_.populateDefaultsFromBank(bank_);
}

SpatialSoundParams SoundRuntime::scaleParams(SpatialSoundParams params) const noexcept {
    return applyAreaSoundLimitation(params, areaLimits_);
}

std::vector<CuePlayResult> SoundRuntime::update(const pp::hud::HudSnapshot& snapshot,
                                                double dtSec,
                                                const HudAudioTriggers& triggers,
                                                float eyeHeight) {
    ++stats_.updateCalls;
    listener_ = computeListenerFromHud(snapshot, eyeHeight);
    areaLimits_ = snapshot.areaLimitations;
    backend_.setListener(listener_);

    std::vector<CuePlayResult> results;

    // Edge-detect HUD events, then play with AreaLimitations soundPct scaling.
    const auto events = hudDispatcher_.diff(snapshot, triggers);
    results.reserve(events.size());
    for (const auto& ev : events) {
        const SpatialSoundParams scaled = scaleParams(ev.params);
        CuePlayResult res;
        if (!ev.cueId.empty()) {
            res = playCueAt(backend_, bank_, cues_, ev.cueId, listener_, scaled);
        }
        if (!res.ok() && ev.category != AudioCueCategory::Unknown) {
            res = playCategoryAt(backend_, bank_, ev.category, 0, listener_, scaled);
        }
        if (res.ok()) {
            ++stats_.dispatchedHudEvents;
        }
        results.push_back(std::move(res));
    }

    // Tick delayed one-shots (e.g. Dinosaurs.sss DeathDropSoundDelay).
    auto fired = scheduler_.tick(dtSec, backend_, bank_, cues_, listener_);
    for (auto& res : fired) {
        if (res.ok()) {
            ++stats_.firedScheduledEvents;
        }
        results.push_back(std::move(res));
    }

    stats_.activeVoices = backend_.activeVoiceCount();
    stats_.pendingScheduled = scheduler_.pendingCount();
    return results;
}

bool SoundRuntime::setWeather(std::string_view elementName, float elementCount) {
    const bool ok = weather_.setActiveElement(backend_, bank_, elementName, elementCount);
    stats_.activeVoices = backend_.activeVoiceCount();
    return ok;
}

float SoundRuntime::updateWeatherIntensity(float elementCount,
                                           SoftwareAudioMixer* mixer) noexcept {
    return weather_.updateElementCount(elementCount, mixer);
}

void SoundRuntime::stopWeather() noexcept {
    weather_.stopLoop(backend_);
    stats_.activeVoices = backend_.activeVoiceCount();
}

CuePlayResult SoundRuntime::triggerThunder(float precipLevel,
                                           const SpatialSoundParams& params) {
    CuePlayResult res = weather_.triggerThunder(
        backend_, bank_, precipLevel, listener_, scaleParams(params));
    if (res.ok()) {
        ++stats_.playedThunder;
    }
    stats_.activeVoices = backend_.activeVoiceCount();
    return res;
}

CuePlayResult SoundRuntime::playDinoCueAt(std::string_view dinoName,
                                          DinoCueKind kind,
                                          const SpatialSoundParams& params,
                                          std::size_t fallbackVariantIndex) {
    CuePlayResult res = playDinoCue(
        backend_, bank_, cues_, dinoName, kind, listener_, scaleParams(params), fallbackVariantIndex);
    if (res.ok()) {
        ++stats_.playedDinoCues;
    }
    stats_.activeVoices = backend_.activeVoiceCount();
    return res;
}

CuePlayResult SoundRuntime::playProjectileImpactAt(std::string_view schemeName,
                                                   std::string_view material,
                                                   const SpatialSoundParams& params) {
    CuePlayResult res = playProjectileImpact(
        backend_, bank_, cues_, schemeName, material, listener_, scaleParams(params));
    if (res.ok()) {
        ++stats_.playedProjectileImpacts;
    }
    stats_.activeVoices = backend_.activeVoiceCount();
    return res;
}

void SoundRuntime::scheduleDinoDeathDrop(std::string_view dinoName,
                                         const SpatialSoundParams& params,
                                         std::size_t fallbackVariantIndex) {
    scheduler_.scheduleDinoDeathDrop(
        scriptConfig_, dinoName, scaleParams(params), fallbackVariantIndex);
    stats_.pendingScheduled = scheduler_.pendingCount();
}

void SoundRuntime::reset() noexcept {
    hudDispatcher_.reset();
    scheduler_.clear();
    weather_.stopLoop(backend_);
    cues_.resetCursors();
    areaLimits_ = {};
    listener_ = {};
    stats_ = {};
}

} // namespace pp::audio
