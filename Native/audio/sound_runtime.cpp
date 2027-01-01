#include "audio/sound_runtime.hpp"

#include "core/sss.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

namespace pp::audio {

namespace {

float finiteOr(float v, float fallback) noexcept {
    return std::isfinite(v) ? v : fallback;
}

double finiteOrDouble(double v, double fallback) noexcept {
    return std::isfinite(v) ? v : fallback;
}

void sanitizeEmitterDistances(float& minDistance, float& maxDistance) noexcept {
    minDistance = (std::isfinite(minDistance) && minDistance > 0.0f) ? minDistance : 2.0f;
    if (!(std::isfinite(maxDistance) && maxDistance > minDistance)) {
        const float fallbackMax = std::max(120.0f, minDistance);
        maxDistance = (fallbackMax > minDistance)
                          ? fallbackMax
                          : std::nextafter(minDistance, std::numeric_limits<float>::infinity());
    }
}

float safeBusScale(float areaScale, float busGain) noexcept {
    const float safeArea = std::isfinite(areaScale) ? std::clamp(areaScale, 0.0f, 1.0f) : 0.0f;
    const float safeBus = (std::isfinite(busGain) && busGain > 0.0f) ? busGain : 0.0f;
    const float product = safeArea * safeBus;
    return std::isfinite(product) ? std::clamp(product, 0.0f, 1.0f) : 0.0f;
}

std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::vector<std::string> tokenizeAscii(std::string_view sv) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    while (i < sv.size()) {
        while (i < sv.size() && std::isspace(static_cast<unsigned char>(sv[i]))) {
            ++i;
        }
        const std::size_t start = i;
        while (i < sv.size() && !std::isspace(static_cast<unsigned char>(sv[i]))) {
            ++i;
        }
        if (i > start) {
            tokens.push_back(toLowerAscii(sv.substr(start, i - start)));
        }
    }
    return tokens;
}

std::vector<std::string> tokenizePreserveCase(std::string_view sv) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    while (i < sv.size()) {
        while (i < sv.size() && std::isspace(static_cast<unsigned char>(sv[i]))) {
            ++i;
        }
        if (i >= sv.size()) break;
        if (sv[i] == '"') {
            ++i;
            const std::size_t start = i;
            while (i < sv.size() && sv[i] != '"') {
                ++i;
            }
            tokens.emplace_back(sv.substr(start, i - start));
            if (i < sv.size() && sv[i] == '"') ++i;
            continue;
        }
        const std::size_t start = i;
        while (i < sv.size() && !std::isspace(static_cast<unsigned char>(sv[i]))) {
            ++i;
        }
        if (i > start) {
            tokens.emplace_back(sv.substr(start, i - start));
        }
    }
    return tokens;
}

bool iequalsAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string_view trimAscii(std::string_view tok) noexcept {
    while (!tok.empty() && std::isspace(static_cast<unsigned char>(tok.front()))) {
        tok.remove_prefix(1);
    }
    while (!tok.empty() && std::isspace(static_cast<unsigned char>(tok.back()))) {
        tok.remove_suffix(1);
    }
    return tok;
}

bool hasHexPrefix(std::string_view tok) noexcept {
    if (!tok.empty() && (tok.front() == '+' || tok.front() == '-')) {
        tok.remove_prefix(1);
    }
    return tok.size() >= 2 && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X');
}

bool parseDoubleToken(std::string_view tok, double& outValue) noexcept {
    tok = trimAscii(tok);
    if (tok.empty() || hasHexPrefix(tok)) return false;
    const std::string str(tok);
    char* end = nullptr;
    errno = 0;
    const double parsed = std::strtod(str.c_str(), &end);
    if (errno == 0 && end == str.c_str() + str.size() && std::isfinite(parsed)) {
        outValue = parsed;
        return true;
    }
    return false;
}

bool parseIntToken(std::string_view tok, int& outValue) noexcept {
    tok = trimAscii(tok);
    if (tok.empty()) return false;
    const std::string str(tok);
    char* end = nullptr;
    errno = 0;
    const long parsed = std::strtol(str.c_str(), &end, 10);
    if (errno == 0 && end == str.c_str() + str.size() &&
        parsed >= INT_MIN && parsed <= INT_MAX) {
        outValue = static_cast<int>(parsed);
        return true;
    }
    return false;
}

bool parseUnsignedToken(std::string_view tok, unsigned long long maxVal, unsigned long long& outValue) noexcept {
    tok = trimAscii(tok);
    if (tok.empty()) return false;
    for (unsigned char c : tok) {
        if (!std::isdigit(c)) return false;
    }
    const std::string str(tok);
    char* end = nullptr;
    errno = 0;
    const unsigned long long parsed = std::strtoull(str.c_str(), &end, 10);
    if (errno == 0 && end == str.c_str() + str.size() && parsed <= maxVal) {
        outValue = parsed;
        return true;
    }
    return false;
}

bool parseFloatToken(std::string_view tok, float& outValue) noexcept {
    tok = trimAscii(tok);
    if (tok.empty() || hasHexPrefix(tok)) return false;
    const std::string str(tok);
    char* end = nullptr;
    errno = 0;
    const float parsed = std::strtof(str.c_str(), &end);
    if (errno == 0 && end == str.c_str() + str.size() && std::isfinite(parsed)) {
        outValue = parsed;
        return true;
    }
    return false;
}

bool parseBoolToken(std::string_view tok, bool& outValue) noexcept {
    tok = trimAscii(tok);
    if (tok == "1" || iequalsAscii(tok, "on") || iequalsAscii(tok, "true") ||
        iequalsAscii(tok, "yes")) {
        outValue = true;
        return true;
    }
    if (tok == "0" || iequalsAscii(tok, "off") || iequalsAscii(tok, "false") ||
        iequalsAscii(tok, "no")) {
        outValue = false;
        return true;
    }
    return false;
}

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
    (void)stopAllSounds();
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
    boundPlayerCues_ = bindPlayerSoundCues(cues_, bank_);
    boundWeaponCues_ = bindWeaponSoundCues(cues_, bank_);
    boundWorldUiCues_ = bindWorldAndUiSoundCues(cues_, bank_);
    boundResidualCues_ = bindCorpusResidualSoundCues(cues_, bank_);
    return ok;
}

void SoundRuntime::populateDefaultCues() {
    cues_.populateDefaultsFromBank(bank_);
    boundPlayerCues_ = bindPlayerSoundCues(cues_, bank_);
    boundWeaponCues_ = bindWeaponSoundCues(cues_, bank_);
    boundWorldUiCues_ = bindWorldAndUiSoundCues(cues_, bank_);
    boundResidualCues_ = bindCorpusResidualSoundCues(cues_, bank_);
}

float SoundRuntime::ambientGainScale() const noexcept {
    const float areaScale = areaLimits_.valid
        ? (std::isfinite(areaLimits_.soundPct)
               ? std::clamp(areaLimits_.soundPct / 100.0f, 0.0f, 1.0f)
               : 0.0f)
        : 1.0f;
    return safeBusScale(areaScale, buses_.effectiveGain(AudioBus::Ambient));
}

float SoundRuntime::sfxGainScale() const noexcept {
    const float areaScale = areaLimits_.valid
        ? (std::isfinite(areaLimits_.soundPct)
               ? std::clamp(areaLimits_.soundPct / 100.0f, 0.0f, 1.0f)
               : 0.0f)
        : 1.0f;
    return safeBusScale(areaScale, buses_.effectiveGain(AudioBus::Sfx));
}

SpatialSoundParams SoundRuntime::scaleParams(SpatialSoundParams params,
                                              AudioBus bus) const noexcept {
    if (!sound3DEnabled_) {
        params.positional = false;
    }
    params.attenuationModel = attenuationModel_;
    return buses_.applyBusGain(bus, applyAreaSoundLimitation(params, areaLimits_));
}

bool SoundRuntime::isCulledBy400(const SpatialSoundParams& scaled,
                                 float* outDistance) const noexcept {
    if (!cull3DAt400_ || !scaled.positional) {
        if (outDistance) {
            *outDistance = 0.0f;
        }
        return false;
    }
    const SpatialGainResult gains = computeSpatialGains(listener_, scaled);
    if (outDistance) {
        *outDistance = gains.distance;
    }
    return shouldCull3DSoundAtDistance(gains.distance);
}

std::vector<CuePlayResult> SoundRuntime::update(const pp::hud::HudSnapshot& snapshot,
                                                double dtSec,
                                                const HudAudioTriggers& triggers,
                                                float eyeHeight,
                                                IAudioBackend* liveTarget) {
    ++stats_.updateCalls;
    buses_.updateDuck(dtSec);
    listener_ = computeListenerFromHud(snapshot, eyeHeight);
    areaLimits_ = snapshot.areaLimitations;
    backend_.setListener(listener_);

    std::vector<CuePlayResult> results;
    if (!soundEnabled_) {
        stats_.activeVoices = backend_.activeVoiceCount();
        stats_.pendingScheduled = scheduler_.pendingCount();
        stats_.activeEmitters = 0;
        return results;
    }

    // Edge-detect HUD events, then play with AreaLimitations soundPct & bus scaling.
    const auto events = hudDispatcher_.diff(snapshot, triggers);
    results.reserve(events.size());
    for (const auto& ev : events) {
        const AudioBus bus = (ev.category == AudioCueCategory::UiClick) ? AudioBus::Ui : AudioBus::Sfx;
        const SpatialSoundParams scaled = scaleParams(ev.params, bus);
        if (isCulledBy400(scaled)) {
            ++stats_.culledSounds;
            results.push_back({});
            continue;
        }
        CuePlayResult res;
        if (!ev.cueId.empty()) {
            res = playCueAt(backend_, bank_, cues_, ev.cueId, listener_, scaled);
        }
        if (!res.ok() && ev.category == AudioCueCategory::WeaponFire) {
            // If all mixer voices are busy (e.g. ambient + portal/vortex SFX), evict a
            // lower-priority non-weapon voice via IAudioBackend so dart/weapon fire SFX
            // is never silently dropped.
            VoiceHandle victim = kInvalidVoice;
            for (auto it = recentNonWeaponVoices_.begin(); it != recentNonWeaponVoices_.end(); ) {
                if (!backend_.isPlaying(*it)) {
                    it = recentNonWeaponVoices_.erase(it);
                    continue;
                }
                victim = *it;
                recentNonWeaponVoices_.erase(it);
                break;
            }
            if (victim == kInvalidVoice) {
                for (auto& em : emitters_) {
                    if (em.activeVoice != kInvalidVoice && backend_.isPlaying(em.activeVoice)) {
                        victim = em.activeVoice;
                        em.activeVoice = kInvalidVoice;
                        break;
                    }
                }
            }
            if (victim != kInvalidVoice) {
                backend_.stop(victim);
                if (!ev.cueId.empty()) {
                    res = playCueAt(backend_, bank_, cues_, ev.cueId, listener_, scaled);
                }
            }
        }
        if (!res.ok() && ev.category != AudioCueCategory::Unknown) {
            res = playCategoryAt(backend_, bank_, ev.category, 0, listener_, scaled);
        }
        if (res.ok()) {
            ++stats_.dispatchedHudEvents;
            if (ev.category != AudioCueCategory::WeaponFire && res.handle != kInvalidVoice) {
                recentNonWeaponVoices_.push_back(res.handle);
                if (recentNonWeaponVoices_.size() > 32u) {
                    recentNonWeaponVoices_.erase(recentNonWeaponVoices_.begin());
                }
            }
        }
        results.push_back(std::move(res));
    }

    // Tick delayed one-shots (e.g. Dinosaurs.sss DeathDropSoundDelay), applying
    // live AreaLimitations, Sfx bus/ducking, and 3D settings at fire time.
    auto fired = scheduler_.tick(
        dtSec, backend_, bank_, cues_, listener_,
        [this](SpatialSoundParams p) { return scaleParams(p, AudioBus::Sfx); });
    for (auto& res : fired) {
        if (res.ok()) {
            ++stats_.firedScheduledEvents;
        }
        results.push_back(std::move(res));
    }

    // Update positioned map emitters (range culling & periodic one-shots).
    updateEmitters(dtSec, liveTarget, results);

    // Keep live weather loop scaled by Ambient bus, ducking, and AreaLimitations,
    // and prune stale handles if the backend stopped it externally.
    IAudioBackend& resolvedTarget = liveTarget ? *liveTarget : backend_;
    if (weather_.loopVoice() != kInvalidVoice) {
        if (!backend_.isPlaying(weather_.loopVoice())) {
            weather_.stopLoop(backend_);
        } else {
            weather_.applyLoopGainScale(ambientGainScale(), &resolvedTarget);
        }
    }

    // Keep live SDECallBox standby loop scaled by Sfx bus, ducking, and
    // AreaLimitations, and prune stale handles if the backend stopped it.
    // Stop the loop when the player is dead (health <= 0 or NaN).
    if (!(snapshot.vitals.health > 0.0f)) {
        stopCallBoxLoop();
    } else if (callBoxLoopVoice_ != kInvalidVoice) {
        if (!backend_.isPlaying(callBoxLoopVoice_)) {
            callBoxLoopVoice_ = kInvalidVoice;
            callBoxLoopEffectiveGain_ = 0.0f;
        } else {
            callBoxLoopEffectiveGain_ = kCallBoxLoopBaseGain * sfxGainScale();
            SpatialSoundParams cbParams{};
            cbParams.position = listener_.position;
            cbParams.positional = false;
            cbParams.baseGain = callBoxLoopEffectiveGain_;
            cbParams.loop = true;
            resolvedTarget.updateVoiceParams(callBoxLoopVoice_, cbParams);
        }
    }

    // Keep live equipped-weapon idle loop (SDWRail / SDWShrink vtable[17]/[18])
    // synchronized with snapshot.weapon.name and scaled by Sfx bus/duck/AreaLimitations.
    // Stop the loop when the player is dead (health <= 0 or NaN).
    const std::string_view idleLoopCue = weaponIdleLoopCueForName(snapshot.weapon.name);
    const bool railgunFullyCharged =
        (idleLoopCue == kWeaponCueRailgunLoop) &&
        snapshot.weapon.chargeMode &&
        (snapshot.weapon.charge >= 0.999f);
    // SDWShrink vtable[17]/[18]: ws-shrinkray-hum-loop only plays while firing with ammo,
    // never continuously while idle or empty.
    const bool shrinkrayNotFiring =
        (idleLoopCue == kWeaponCueShrinkrayLoop) &&
        (!snapshot.weapon.firing || (snapshot.weapon.ammoInMag <= 0 && !snapshot.weapon.chargeMode));
    const std::string_view activeLoopWeapon =
        (!(snapshot.vitals.health > 0.0f) || railgunFullyCharged || shrinkrayNotFiring)
            ? std::string_view{}
            : std::string_view(snapshot.weapon.name);
    weaponLoop_.update(backend_, bank_, cues_, activeLoopWeapon,
                       listener_, sfxGainScale(), &resolvedTarget);

    stats_.activeVoices = backend_.activeVoiceCount();
    stats_.pendingScheduled = scheduler_.pendingCount();
    return results;
}

CuePlayResult SoundRuntime::playEmitterSound(AmbientEmitter& emitter,
                                             const SpatialSoundParams& scaled) {
    CuePlayResult res = playCueAt(backend_, bank_, cues_, emitter.cueOrStem, listener_, scaled);
    if (!res.ok()) {
        if (const AudioClip* clip = bank_.findClip(emitter.cueOrStem)) {
            res.gains = computeSpatialGains(listener_, scaled);
            res.handle = backend_.play(*clip, scaled);
            if (res.ok()) {
                res.stem = clip->stem;
            }
        }
    }
    return res;
}

void SoundRuntime::updateEmitters(double dtSec,
                                  IAudioBackend* liveTarget,
                                  std::vector<CuePlayResult>& outResults) {
    const double stepSec = (std::isfinite(dtSec) && dtSec > 0.0) ? dtSec : 0.0;
    std::size_t activeCount = 0;

    for (auto& em : emitters_) {
        const SpatialSoundParams scaled = scaleParams(em.params, AudioBus::Ambient);
        em.lastGains = computeSpatialGains(listener_, scaled);

        const bool culledBy400 = isCulledBy400(scaled);
        const bool inRange = !scaled.positional ||
                             (!culledBy400 && scaled.maxDistance > 0.0f &&
                              em.lastGains.distance < scaled.maxDistance);
        const bool audible = ambientSoundsEnabled_ &&
                             (!em.isAmbientAnimal || ambientAnimalsEnabled_) &&
                             em.active && inRange && scaled.baseGain > 0.0f;

        if (!audible) {
            if (em.activeVoice != kInvalidVoice) {
                if (culledBy400) {
                    ++stats_.culledSounds;
                }
                backend_.stop(em.activeVoice);
                em.activeVoice = kInvalidVoice;
            }
            if (em.active && em.cooldownSec > 0.0) {
                em.cooldownSec = std::max(0.0, em.cooldownSec - stepSec);
            }
            continue;
        }

        if (em.params.loop) {
            if (em.activeVoice == kInvalidVoice || !backend_.isPlaying(em.activeVoice)) {
                CuePlayResult res = playEmitterSound(em, scaled);
                if (res.ok()) {
                    em.activeVoice = res.handle;
                    ++em.playCount;
                    ++stats_.emitterPlays;
                    outResults.push_back(std::move(res));
                }
            } else {
                IAudioBackend& resolvedTarget = liveTarget ? *liveTarget : backend_;
                resolvedTarget.updateVoiceParams(em.activeVoice, scaled);
            }
            if (em.activeVoice != kInvalidVoice && backend_.isPlaying(em.activeVoice)) {
                ++activeCount;
            }
        } else {
            if (em.activeVoice != kInvalidVoice && !backend_.isPlaying(em.activeVoice)) {
                em.activeVoice = kInvalidVoice;
            }
            if (em.cooldownSec > 0.0) {
                em.cooldownSec = std::max(0.0, em.cooldownSec - stepSec);
            }
            if (em.intervalSec > 0.0 && em.cooldownSec <= 0.0) {
                CuePlayResult res = playEmitterSound(em, scaled);
                if (res.ok()) {
                    em.activeVoice = res.handle;
                    em.cooldownSec = em.intervalSec;
                    ++em.playCount;
                    ++stats_.emitterPlays;
                    ++activeCount;
                    outResults.push_back(std::move(res));
                }
            } else if (em.activeVoice != kInvalidVoice) {
                ++activeCount;
            }
        }
    }

    stats_.activeEmitters = activeCount;
}

void SoundRuntime::syncActiveEmitterCount() noexcept {
    std::size_t activeCount = 0;
    for (const auto& em : emitters_) {
        if (em.activeVoice != kInvalidVoice && backend_.isPlaying(em.activeVoice)) {
            ++activeCount;
        }
    }
    stats_.activeEmitters = activeCount;
    stats_.activeVoices = backend_.activeVoiceCount();
}

bool SoundRuntime::addEmitter(AmbientEmitter emitter) {
    if (emitter.id.empty()) {
        return false;
    }
    emitter.activeVoice = kInvalidVoice;
    emitter.cooldownSec = 0.0;
    emitter.playCount = 0;
    emitter.lastGains = {};
    if (!std::isfinite(emitter.params.position.x) ||
        !std::isfinite(emitter.params.position.y) ||
        !std::isfinite(emitter.params.position.z)) {
        emitter.params.position = Vec3{0.0f, 0.0f, 0.0f};
    }
    sanitizeEmitterDistances(emitter.params.minDistance, emitter.params.maxDistance);
    emitter.params.rolloffFactor =
        (std::isfinite(emitter.params.rolloffFactor) && emitter.params.rolloffFactor > 0.0f)
            ? emitter.params.rolloffFactor
            : 1.0f;
    emitter.params.baseGain = std::isfinite(emitter.params.baseGain)
                                  ? std::clamp(emitter.params.baseGain, 0.0f, 1.0f)
                                  : 0.0f;
    emitter.intervalSec = emitter.params.loop
                              ? 0.0
                              : ((std::isfinite(emitter.intervalSec) && emitter.intervalSec > 0.0)
                                     ? emitter.intervalSec
                                     : 0.0);

    for (auto& existing : emitters_) {
        if (existing.id == emitter.id) {
            const bool hadVoice = existing.activeVoice != kInvalidVoice;
            if (hadVoice) {
                backend_.stop(existing.activeVoice);
            }
            existing = std::move(emitter);
            if (hadVoice) {
                syncActiveEmitterCount();
            }
            return true;
        }
    }
    emitters_.push_back(std::move(emitter));
    return true;
}

bool SoundRuntime::removeEmitter(std::string_view id) {
    const auto it = std::find_if(emitters_.begin(), emitters_.end(),
                                 [id](const AmbientEmitter& em) { return em.id == id; });
    if (it == emitters_.end()) {
        return false;
    }
    const bool hadVoice = it->activeVoice != kInvalidVoice;
    if (hadVoice) {
        backend_.stop(it->activeVoice);
    }
    emitters_.erase(it);
    if (hadVoice) {
        syncActiveEmitterCount();
    }
    return true;
}

bool SoundRuntime::setEmitterActive(std::string_view id, bool active) {
    const auto it = std::find_if(emitters_.begin(), emitters_.end(),
                                 [id](const AmbientEmitter& em) { return em.id == id; });
    if (it == emitters_.end()) {
        return false;
    }
    it->active = active;
    if (!active && it->activeVoice != kInvalidVoice) {
        backend_.stop(it->activeVoice);
        it->activeVoice = kInvalidVoice;
        syncActiveEmitterCount();
    }
    return true;
}

void SoundRuntime::stopAllEmitters() noexcept {
    for (auto& em : emitters_) {
        if (em.activeVoice != kInvalidVoice) {
            backend_.stop(em.activeVoice);
            em.activeVoice = kInvalidVoice;
        }
    }
    stats_.activeEmitters = 0;
    stats_.activeVoices = backend_.activeVoiceCount();
}

void SoundRuntime::clearEmitters() noexcept {
    stopAllEmitters();
    emitters_.clear();
}

const AmbientEmitter* SoundRuntime::findEmitter(std::string_view id) const {
    const auto it = std::find_if(emitters_.begin(), emitters_.end(),
                                 [id](const AmbientEmitter& em) { return em.id == id; });
    return it != emitters_.end() ? &(*it) : nullptr;
}

bool SoundRuntime::registerMapSoundEmitter(std::string_view id,
                                           std::string_view cueOrStem,
                                           const Vec3& position,
                                           bool loop,
                                           float minDistance,
                                           float maxDistance,
                                           double intervalSec,
                                           float baseGain,
                                           bool isAmbientAnimal,
                                           std::string* outMessage) {
    if (id.empty() || cueOrStem.empty()) {
        if (outMessage) {
            *outMessage = std::string(kMsgErrorLoadingEmitterPrefix) +
                          (id.empty() ? "<empty>" : std::string(id));
        }
        return false;
    }
    AmbientEmitter em{};
    em.id = std::string(id);
    em.cueOrStem = std::string(cueOrStem);
    em.params.position = position;
    em.params.positional = true;
    em.params.minDistance = minDistance;
    em.params.maxDistance = maxDistance;
    sanitizeEmitterDistances(em.params.minDistance, em.params.maxDistance);
    em.params.baseGain = std::isfinite(baseGain) ? std::clamp(baseGain, 0.0f, 1.0f) : 0.0f;
    em.params.loop = loop;
    em.intervalSec =
        loop ? 0.0 : ((std::isfinite(intervalSec) && intervalSec > 0.0) ? intervalSec : 0.0);
    em.active = true;
    em.isAmbientAnimal = isAmbientAnimal;
    if (!addEmitter(std::move(em))) {
        if (outMessage) {
            *outMessage = std::string(kMsgErrorLoadingEmitterPrefix) + std::string(id);
        }
        return false;
    }
    if (outMessage) {
        *outMessage = std::string(kMsgRegisterMapEmitterPrefix) + std::string(id);
    }
    return true;
}

std::size_t SoundRuntime::loadMapSoundEmitters(std::string_view configText,
                                               std::vector<std::string>* outLogs,
                                               std::vector<std::string>* outErrors) {
    std::size_t registered = 0;
    std::size_t lineNo = 0;
    std::size_t pos = 0;
    while (pos <= configText.size()) {
        const std::size_t eol = configText.find_first_of("\r\n", pos);
        const std::size_t end = (eol == std::string_view::npos) ? configText.size() : eol;
        std::string_view line = configText.substr(pos, end - pos);
        ++lineNo;
        if (eol == std::string_view::npos) {
            pos = configText.size() + 1;
        } else if (configText[eol] == '\r' && (eol + 1) < configText.size() &&
                   configText[eol + 1] == '\n') {
            pos = eol + 2;
        } else {
            pos = eol + 1;
        }

        // Strip leading whitespace.
        const std::size_t firstNonWs = line.find_first_not_of(" \t");
        if (firstNonWs == std::string_view::npos) continue;
        line = line.substr(firstNonWs);
        if (line.front() == '#' || line.front() == ';' ||
            (line.size() >= 2 && line[0] == '/' && line[1] == '/')) {
            continue;
        }

        const auto toks = tokenizePreserveCase(line);
        if (toks.empty()) continue;
        const std::string key = toLowerAscii(toks[0]);
        if (key != "mapsound" && key != "mapsoundloop") {
            continue;
        }
        if (toks.size() < 6) {
            if (outErrors) {
                const std::string errId = (toks.size() >= 2) ? toks[1] : toks[0];
                outErrors->push_back(std::string(kMsgErrorLoadingEmitterPrefix) + errId +
                                     " (line " + std::to_string(lineNo) +
                                     ": expected at least 6 tokens)");
            }
            continue;
        }
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (!parseFloatToken(toks[3], x) ||
            !parseFloatToken(toks[4], y) ||
            !parseFloatToken(toks[5], z)) {
            if (outErrors) {
                outErrors->push_back(std::string(kMsgErrorLoadingEmitterPrefix) + toks[1] +
                                     " (line " + std::to_string(lineNo) +
                                     ": invalid coordinates)");
            }
            continue;
        }
        const bool loop = (key == "mapsoundloop");
        float minDist = 2.0f;
        float maxDist = 120.0f;
        double intervalSec = 0.0;
        float gain = 1.0f;
        bool isAnimal = false;

        if (loop) {
            if (toks.size() >= 7 && (!parseFloatToken(toks[6], maxDist) || maxDist <= 0.0f)) {
                if (outErrors) {
                    outErrors->push_back(std::string(kMsgErrorLoadingEmitterPrefix) + toks[1] +
                                         " (line " + std::to_string(lineNo) +
                                         ": invalid maxDist)");
                }
                continue;
            }
            if (toks.size() >= 8 && (!parseFloatToken(toks[7], minDist) || minDist < 0.0f)) {
                if (outErrors) {
                    outErrors->push_back(std::string(kMsgErrorLoadingEmitterPrefix) + toks[1] +
                                         " (line " + std::to_string(lineNo) +
                                         ": invalid minDist)");
                }
                continue;
            }
        } else {
            if (toks.size() >= 7 && (!parseDoubleToken(toks[6], intervalSec) || intervalSec < 0.0)) {
                if (outErrors) {
                    outErrors->push_back(std::string(kMsgErrorLoadingEmitterPrefix) + toks[1] +
                                         " (line " + std::to_string(lineNo) +
                                         ": invalid intervalSec)");
                }
                continue;
            }
            if (toks.size() >= 8 && (!parseFloatToken(toks[7], maxDist) || maxDist <= 0.0f)) {
                if (outErrors) {
                    outErrors->push_back(std::string(kMsgErrorLoadingEmitterPrefix) + toks[1] +
                                         " (line " + std::to_string(lineNo) +
                                         ": invalid maxDist)");
                }
                continue;
            }
        }
        if (toks.size() >= 9 && (!parseFloatToken(toks[8], gain) || gain < 0.0f)) {
            if (outErrors) {
                outErrors->push_back(std::string(kMsgErrorLoadingEmitterPrefix) + toks[1] +
                                     " (line " + std::to_string(lineNo) +
                                     ": invalid gain)");
            }
            continue;
        }
        if (toks.size() >= 10) {
            const std::string animalTok = toLowerAscii(toks[9]);
            if (!parseBoolToken(animalTok, isAnimal)) {
                if (outErrors) {
                    outErrors->push_back(std::string(kMsgErrorLoadingEmitterPrefix) + toks[1] +
                                         " (line " + std::to_string(lineNo) +
                                         ": invalid animal flag)");
                }
                continue;
            }
        }

        std::string msg;
        if (registerMapSoundEmitter(toks[1], toks[2], Vec3{x, y, z}, loop,
                                    minDist, maxDist, intervalSec, gain, isAnimal, &msg)) {
            ++registered;
            if (outLogs) {
                outLogs->push_back(std::move(msg));
            }
        } else if (outErrors && !msg.empty()) {
            outErrors->push_back(std::move(msg));
        }
    }
    return registered;
}

bool SoundRuntime::loadMapSoundEmittersFromFile(const std::filesystem::path& path,
                                                std::size_t* outRegistered,
                                                std::vector<std::string>* outLogs,
                                                std::vector<std::string>* outErrors) {
    std::string text;
    if (!readTextFile(path, text)) {
        if (outErrors) {
            outErrors->push_back(std::string(kMsgErrorLoadingEmitterPrefix) + path.string());
        }
        if (outRegistered) *outRegistered = 0;
        return false;
    }
    const std::size_t count = loadMapSoundEmitters(text, outLogs, outErrors);
    if (outRegistered) *outRegistered = count;
    return true;
}

bool SoundRuntime::hasCueOrClip(std::string_view cueOrStem) const {
    if (cueOrStem.empty()) {
        return false;
    }
    if (const auto* stems = cues_.lookup(cueOrStem)) {
        for (const auto& stem : *stems) {
            if (bank_.findClip(stem) != nullptr) {
                return true;
            }
        }
    }
    return bank_.findClip(cueOrStem) != nullptr;
}

EmitterAuditReport SoundRuntime::auditEmitters() const {
    EmitterAuditReport report{};
    report.totalEmitters = emitters_.size();
    std::size_t index = 0;
    for (const auto& em : emitters_) {
        if (hasCueOrClip(em.cueOrStem)) {
            ++report.resolvedEmitters;
            if (em.params.loop || em.isAmbientAnimal) {
                report.diagnostics.push_back(
                    std::string(kMsgAmbientSoundRegisteredPrefix) + std::to_string(index) + ")");
            } else {
                report.diagnostics.push_back(
                    std::string(kMsgSoundRegisteredPrefix) + std::to_string(index) +
                    " (" + em.cueOrStem + ")");
            }
        } else {
            report.unresolvedIds.push_back(em.id);
            report.diagnostics.push_back(
                std::string(kMsgErrorLoadingEmitterPrefix) + em.id);
        }
        ++index;
    }
    return report;
}

std::string SoundRuntime::formatSoundStatus() const {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(1);
    ss << "SOUND SHOW"
       << " voices=" << backend_.activeVoiceCount()
       << " clips=" << bank_.clips().size()
       << " cues=" << cues_.cueCount()
       << " cov=" << auditCueCoverage().boundClips << "/" << bank_.clips().size()
       << " emitters=" << stats_.activeEmitters << "/" << emitters_.size()
       << " pending=" << scheduler_.pendingCount()
       << " master=" << finiteOr(backend_.masterGain(), 0.0f)
       << " area_sound_pct=" << (areaLimits_.valid ? finiteOr(areaLimits_.soundPct, 100.0f) : 100.0f)
       << " hud_ev=" << stats_.dispatchedHudEvents
       << " cb_ev=" << stats_.dispatchedCallBoxEvents
       << " sched_ev=" << stats_.firedScheduledEvents
       << " dino_ev=" << stats_.playedDinoCues
       << " proj_ev=" << stats_.playedProjectileImpacts
       << " em_plays=" << stats_.emitterPlays
       << " thunder=" << stats_.playedThunder
       << " imus=" << (buses_.interfaceMusicEnabled() ? 1 : 0)
       << " duck=" << finiteOr(buses_.currentDuckGain(), 1.0f)
       << " snd=" << (soundEnabled_ ? 1 : 0)
       << " 3d=" << (sound3DEnabled_ ? 1 : 0)
       << " 3dres=" << sound3DResolution_
       << " 3dsw=" << (sound3DSoftware_ ? 1 : 0)
       << " atten=" << attenuationModelName(attenuationModel_)
       << " cull3d=" << (cull3DAt400_ ? 1 : 0)
       << " cull_ev=" << stats_.culledSounds
       << " muted=" << (backend_.isMuted() ? 1 : 0)
       << " mono=" << (backend_.isOutputMono() ? 1 : 0)
       << " bal=" << finiteOr(backend_.outputBalance(), 0.0f)
       << " lim=" << outputLimiterModeName(backend_.limiterMode())
       << " ambi=" << (ambientSoundsEnabled_ ? 1 : 0)
       << " ambi_anim=" << (ambientAnimalsEnabled_ ? 1 : 0)
       << " wx=" << (weather_.activeElementName().empty() ? "none" : weather_.activeElementName())
       << " wx_gain=" << finiteOr(weather_.effectiveLoopGain(), 0.0f)
       << " cb_loop=" << (callBoxLoopVoice_ != kInvalidVoice ? 1 : 0)
       << " cb_gain=" << finiteOr(callBoxLoopGain(), 0.0f)
       << " wp_loop=" << (weaponLoop_.isActive() ? 1 : 0)
       << " wp_gain=" << finiteOr(weaponLoop_.effectiveGain(), 0.0f);
    return ss.str();
}

void SoundRuntime::setSound3DResolution(int resolution) noexcept {
    // PLACEHOLDER: pending PrimalPrey.exe parity for exact mode bounds.
    sound3DResolution_ = std::clamp(resolution, 0, 3);
}

void SoundRuntime::setSoundEnabled(bool enabled) noexcept {
    if (soundEnabled_ == enabled) {
        return;
    }
    soundEnabled_ = enabled;
    if (!enabled) {
        hudDispatcher_.reset();
        scheduler_.clear();
        weather_.stopLoop(backend_);
        stopCallBoxLoop();
        weaponLoop_.stop(backend_);
        stopAllEmitters();
        backend_.stopAll();
        stats_.activeVoices = backend_.activeVoiceCount();
        stats_.activeEmitters = 0;
        stats_.pendingScheduled = scheduler_.pendingCount();
    }
}

void SoundRuntime::setAmbientSoundsEnabled(bool enabled) noexcept {
    ambientSoundsEnabled_ = enabled;
    if (!enabled) {
        weather_.stopLoop(backend_);
        stopAllEmitters();
        stats_.activeEmitters = 0;
        stats_.activeVoices = backend_.activeVoiceCount();
    }
}

void SoundRuntime::setAmbientAnimalsEnabled(bool enabled) noexcept {
    ambientAnimalsEnabled_ = enabled;
    if (!enabled) {
        bool stoppedAny = false;
        for (auto& em : emitters_) {
            if (em.isAmbientAnimal && em.activeVoice != kInvalidVoice) {
                backend_.stop(em.activeVoice);
                em.activeVoice = kInvalidVoice;
                stoppedAny = true;
            }
        }
        if (stoppedAny) {
            syncActiveEmitterCount();
        }
    }
}

std::size_t SoundRuntime::stopAllSounds(std::string* outMessage) noexcept {
    if (!soundEnabled_) {
        if (outMessage) {
            *outMessage = std::string(kMsgStopDisabled);
        }
        return 0;
    }

    const std::size_t voicesBefore = backend_.activeVoiceCount();
    const std::size_t pendingBefore = scheduler_.pendingCount();
    const bool hasEmitterVoice = std::any_of(
        emitters_.begin(), emitters_.end(),
        [](const AmbientEmitter& em) { return em.activeVoice != kInvalidVoice; });
    if (voicesBefore == 0 && pendingBefore == 0 &&
        callBoxLoopVoice_ == kInvalidVoice &&
        !weaponLoop_.isActive() &&
        weather_.loopVoice() == kInvalidVoice &&
        !hasEmitterVoice) {
        if (outMessage) {
            *outMessage = std::string(kMsgStopNoSounds);
        }
        return 0;
    }

    scheduler_.clear();
    weather_.stopLoop(backend_);
    stopCallBoxLoop();
    weaponLoop_.stop(backend_);
    stopAllEmitters();
    backend_.stopAll();
    stats_.activeVoices = backend_.activeVoiceCount();
    stats_.activeEmitters = 0;
    stats_.pendingScheduled = scheduler_.pendingCount();

    if (outMessage) {
        *outMessage = "Stopping " + std::to_string(voicesBefore) + " sound(s).";
    }
    return voicesBefore;
}

bool SoundRuntime::stopSoundById(VoiceHandle handle, std::string* outMessage) noexcept {
    if (!soundEnabled_) {
        if (outMessage) {
            *outMessage = std::string(kMsgStopDisabled);
        }
        return false;
    }
    if (handle == kInvalidVoice || !backend_.isPlaying(handle)) {
        if (outMessage) {
            *outMessage = std::string(kMsgStopNotFoundPrefix) + std::to_string(handle);
        }
        return false;
    }

    backend_.stop(handle);

    if (callBoxLoopVoice_ == handle) {
        callBoxLoopVoice_ = kInvalidVoice;
        callBoxLoopEffectiveGain_ = 0.0f;
    }
    if (weather_.loopVoice() == handle) {
        weather_.stopLoop(backend_);
    }
    if (weaponLoop_.activeVoice() == handle) {
        weaponLoop_.stop(backend_);
    }
    for (auto& em : emitters_) {
        if (em.activeVoice == handle) {
            em.activeVoice = kInvalidVoice;
        }
    }
    syncActiveEmitterCount();
    stats_.activeVoices = backend_.activeVoiceCount();

    if (outMessage) {
        *outMessage = std::string(kMsgStoppingSoundPrefix) + std::to_string(handle);
    }
    return true;
}

CuePlayResult SoundRuntime::playCueById(std::string_view cueOrStem,
                                        const SpatialSoundParams& params,
                                        std::string* outMessage) {
    if (!soundEnabled_) {
        if (outMessage) {
            *outMessage = std::string(kMsgPlayDisabled);
        }
        return {};
    }
    if (cueOrStem.empty()) {
        if (outMessage) {
            *outMessage = std::string(kMsgGetActualPathNoWavPrefix) +
                          ") failed [no wav found]";
        }
        return {};
    }

    const SpatialSoundParams scaled = scaleParams(params, AudioBus::Sfx);
    float cullDist = 0.0f;
    if (isCulledBy400(scaled, &cullDist)) {
        ++stats_.culledSounds;
        if (outMessage) {
            std::ostringstream ss;
            ss << std::fixed << std::setprecision(1)
               << "Sound '" << cueOrStem << "' culled at distance "
               << cullDist << " (>= " << kSoundCreate3DBufferRange400 << ")";
            *outMessage = ss.str();
        }
        return {};
    }
    CuePlayResult res{};
    if (cues_.lookup(cueOrStem) != nullptr) {
        res = playCueAt(backend_, bank_, cues_, cueOrStem, listener_, scaled);
    }
    if (!res.ok()) {
        if (const AudioClip* clip = bank_.findClip(cueOrStem)) {
            res.stem = std::string(cueOrStem);
            if (scaled.positional) {
                res.gains = computeSpatialGains(listener_, scaled);
                backend_.setListener(listener_);
            } else {
                res.gains.distance = 0.0f;
                res.gains.attenuation = 1.0f;
                res.gains.pan = 0.0f;
                res.gains.leftGain = scaled.baseGain;
                res.gains.rightGain = scaled.baseGain;
            }
            res.handle = backend_.play(*clip, scaled);
        }
    }

    if (!res.ok()) {
        if (outMessage) {
            *outMessage = std::string(kMsgGetActualPathNoWavPrefix) +
                          std::string(cueOrStem) + ") failed [no wav found]";
        }
        return res;
    }

    ++stats_.playedManualCues;
    stats_.activeVoices = backend_.activeVoiceCount();
    if (outMessage) {
        std::ostringstream ss;
        ss << kMsgSoundRegisteredPrefix << res.handle << " (" << res.stem << ")";
        if (!sound3DEnabled_ && params.positional) {
            ss << " " << kMsgListener3DDisabled;
        }
        *outMessage = ss.str();
    }
    return res;
}

std::string SoundRuntime::formatQueuedSounds() const {
    const auto voices = backend_.activeVoiceSnapshots();
    const std::size_t active = voices.empty() ? backend_.activeVoiceCount() : voices.size();
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << kMsgPlayingQueuedHeaderPrefix << active << " Qued sounds ---------\n"
       << kMsgSoundsPlayedPrefix << stats_.totalPlayedSounds()
       << " pending_sched=" << scheduler_.pendingCount()
       << " active_emitters=" << stats_.activeEmitters
       << " wx_loop=" << (weather_.loopVoice() != kInvalidVoice ? 1 : 0)
       << " cb_loop=" << (callBoxLoopVoice_ != kInvalidVoice ? 1 : 0)
       << " wp_loop=" << (weaponLoop_.isActive() ? 1 : 0);
    for (const auto& v : voices) {
        const float effectiveVol = finiteOr(v.baseGain * v.gains.attenuation, 0.0f);
        ss << "\n  #" << v.handle << " " << v.stem
           << kMsgPlayingQueuedVolume << effectiveVol;
        if (v.positional) {
            ss << kMsgPlayingQueuedDistance3D << finiteOr(v.gains.distance, 0.0f)
               << " pan=" << finiteOr(v.gains.pan, 0.0f);
        }
        if (v.sampleRate > 0 && v.totalFrames > 0) {
            const double posSec = finiteOrDouble(v.frameCursor / static_cast<double>(v.sampleRate), 0.0);
            const double durSec = static_cast<double>(v.totalFrames) /
                                  static_cast<double>(v.sampleRate);
            ss << " pos=" << posSec << "/" << durSec << "s";
        }
        if (v.loop) {
            ss << " [loop]";
        }
        if (v.paused) {
            ss << " [paused]";
        }
        const float rate = finiteOr(v.playbackRate, 1.0f);
        if (rate < 1.0f - kSoundDistanceEpsilon001 ||
            rate > 1.0f + kSoundDistanceEpsilon001) {
            ss << " rate=" << rate;
        }
    }
    if (sound3DSoftware_) {
        ss << "\n" << kMsgCreate3DBufferSwFallback;
    }
    return ss.str();
}

std::string SoundRuntime::formatSoundBankStatus() const {
    const std::uint64_t totalBytes = bank_.totalPcmBytes();
    const std::uint64_t totalKb = (totalBytes / 1024u) + ((totalBytes % 1024u) != 0u ? 1u : 0u);
    const auto audit = auditCueCoverage();
    std::ostringstream ss;
    ss << "SoundBank clips=" << bank_.clips().size()
       << " cues=" << cues_.cueCount()
       << " pcm=" << totalKb << "k"
       << " missing_cues=" << audit.missingCueStems.size();
    for (const auto& missing : audit.missingCueStems) {
        ss << "\n  [0" << kMsgSoundNotLoadedKb << missing << "]]";
    }
    return ss.str();
}

std::string SoundRuntime::formatAmbientAnimalName(std::size_t index) {
    return std::string(kMsgAmbientAnimalPrefix) + std::to_string(index);
}

std::string SoundRuntime::formatSoundHelp() const {
    std::ostringstream ss;
    ss << kMsgSoundCmdHelp << "\n"
       << kMsgSoundCmdShowHelp << "\n"
       << kMsgSoundCmdShowEmitterHelp << "\n"
       << " QUEUED - Shows active queued/playing sounds\n"
       << " LIST|BANK - Shows loaded sound bank status\n"
       << " INIT [driver] - Shows [SDinoSound::Initialize] diagnostics\n"
       << " CLEANUP|RESET - Releases sound buffers and resets runtime state\n"
       << " LISTENER - Shows 3D listener state\n"
       << " DRIVERS - Lists enumerated sound drivers\n"
       << " DRIVER <module> - Looks up a sound driver index by module name\n"
       << " CAPS - Shows hardware 3D buffer and sound card memory capabilities\n"
       << " DURATION <stem> - Reports duration of a loaded sound buffer\n"
       << " FORMAT [<rate> <ch> <bits>] - Checks primary sound buffer format\n"
       << " BUFFER <stem> - Shows SDXSoundBuffer metadata for a loaded clip\n"
       << " 3DBUFFER <stem> - Shows SSound::Create3DBuffer diagnostics for a clip\n"
       << " PROBE <stem> <dist> [panX] - Reports 3D attenuation/pan gains at a distance\n"
       << " ERROR [code] - Formats a DirectSound error status code\n"
       << " WAVE <stem> - Shows SWave format and data diagnostics for a loaded clip\n"
       << " WAVELOAD <stem> - Shows SWave::Load status for a clip stem\n"
       << " WAVECONVERT <stem> - Shows SWave::ConvertToPCM status for a clip stem\n"
       << " WAVECHUNKS <stem> - Shows SWave RIFF/WAVE/fmt/data chunk sizes for a clip stem\n"
       << " EMITTERPATH <id> - Resolves the WAV path for a registered map emitter\n"
       << " PLAY <cue|stem> [x y z] [gain] [loop] - Plays a sound\n"
       << " STOP [id|all|stem] - Stops one, matching stem, or all playing sounds\n"
       << " PAUSE <id|all|stem> - Pauses one, matching stem, or all playing sounds\n"
       << " RESUME <id|all|stem> - Resumes one, matching stem, or all paused sounds\n"
       << " RATE <id|all|stem> <rate> - Sets playback rate [0.25..4.0] on playing sound(s)\n"
       << " GAIN <id|all|stem> <gain> - Sets base linear gain [0.0..2.0] on playing sound(s)\n"
       << " FADE <id|all|stem> <gain> <sec> [stop] - Smoothly fades voice gain\n"
       << " LOOP <id|all|stem> <on|off> - Enables or disables looping on playing sound(s)\n"
       << " POS <id|all|stem> <x> <y> <z> - Moves playing sound(s) in 3D world space\n"
       << " 3D <id|all|stem> <on|off> - Toggles 3D positional processing on playing sound(s)\n"
       << " RANGE <id|all|stem> <min> <max> [rolloff] - Sets 3D attenuation range and rolloff\n"
       << " SEEK <id|all|stem> <sec> - Seeks playing sound(s) to a position in seconds\n"
       << " INFO <id|all|stem> - Shows detailed playback state for playing sound(s)\n"
       << " MUTE [on|off|toggle] - Toggles or sets non-destructive output mute\n"
       << " MASTER [gain] - Queries or sets master output gain [0.0..4.0]\n"
       << " METER [reset] - Shows or resets output peak/RMS/clip telemetry\n"
       << " LIMITER [hard|soft|clip|tanh|toggle] - Shows or sets output limiter mode\n"
       << " BALANCE [center|-1.0..1.0] - Shows or sets output stereo balance\n"
       << " MONO [on|off|toggle] - Shows or sets output mono folddown\n"
       << " ATTEN [inverse|dino|toggle] - Shows or sets 3D attenuation model\n"
       << " CULL3D [on|off|toggle] - Shows or sets SSound 3D cull at >= 400.0";
    return ss.str();
}

std::string SoundRuntime::formatSoundInitReport(std::string_view driverName) const {
    if (!soundEnabled_) {
        return std::string(kMsgDinoSoundInitOff);
    }
    const std::string_view resolvedDriver =
        driverName.empty() ? std::string_view("SoftwareAudioMixer") : driverName;
    std::ostringstream ss;
    ss << (driverName.empty() ? kMsgDinoSoundInitDefaultDriver : kMsgDinoSoundInitSelectedDriver)
       << "\n" << kMsgSoundCreateInitialized
       << "\n" << kMsgDinoSoundInitPrefix << " : " << resolvedDriver << " initialized";
    if (!sound3DEnabled_ || sound3DSoftware_) {
        ss << "\n" << kMsgDinoSoundInitSunstorm3D;
    }
    // PLACEHOLDER: pending PrimalPrey.exe parity (headless software mixer reports 0 HW buffers)
    ss << "\n" << kMsgDinoSoundInitMaxHwBuffers << 0
       << "\n" << kMsgDinoSoundInitFreeHwBuffers << 0
       << "\n" << kMsgDinoSoundInitMax3DHwBuffers << 0
       << "\n" << kMsgDinoSoundInitFree3DHwBuffers << 0
       << "\n" << kMsgDinoSoundInitMax3DHwStaticBuffers << 0
       << "\n" << kMsgDinoSoundInitFree3DHwStaticBuffers << 0;
    return ss.str();
}

std::string SoundRuntime::formatSoundCleanupReport() const {
    std::ostringstream ss;
    ss << kMsgSoundCleanup;
    const auto& clips = bank_.clips();
    for (const auto& clip : clips) {
        ss << "\n" << kMsgSoundBufferCleanupReleasePrefix << clip.stem << ".";
    }
    ss << "\n" << kMsgSoundBufferCleanupTotalsPrefix << clips.size()
       << ", Memory = " << bank_.totalPcmBytes() << ".";
    return ss.str();
}

std::string SoundRuntime::formatListenerStatus() const {
    if (!sound3DEnabled_) {
        return std::string(kMsgListener3DDisabled);
    }
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << kMsgListener3DCreated
       << "\n  pos=(" << finiteOr(listener_.position.x, 0.0f) << ","
       << finiteOr(listener_.position.y, 0.0f) << ","
       << finiteOr(listener_.position.z, 0.0f) << ")"
       << " fwd=(" << finiteOr(listener_.forward.x, 0.0f) << ","
       << finiteOr(listener_.forward.y, 0.0f) << ","
       << finiteOr(listener_.forward.z, 0.0f) << ")"
       << " right=(" << finiteOr(listener_.right.x, 0.0f) << ","
       << finiteOr(listener_.right.y, 0.0f) << ","
       << finiteOr(listener_.right.z, 0.0f) << ")"
       << " up=(" << finiteOr(listener_.up.x, 0.0f) << ","
       << finiteOr(listener_.up.y, 0.0f) << ","
       << finiteOr(listener_.up.z, 0.0f) << ")";
    return ss.str();
}

std::string SoundRuntime::formatSoundDriversReport() const {
    if (!soundEnabled_) {
        return std::string(kMsgSoundDriverNoDrivers);
    }
    // PLACEHOLDER: pending PrimalPrey.exe parity (single headless software driver)
    std::ostringstream ss;
    ss << kMsgSoundDriversEnumeratedPrefix << 1 << " found\n"
       << kMsgSoundDriverFound << " SoftwareAudioMixer (index=0, 3dhw=0)";
    return ss.str();
}

int SoundRuntime::findDriverIndexByModule(std::string_view moduleName,
                                          std::string* outMessage) const {
    if (!soundEnabled_) {
        if (outMessage) {
            *outMessage = std::string(kMsgSoundDriverNoDrivers);
        }
        return -1;
    }
    const std::string lower = toLowerAscii(moduleName);
    if (lower == "softwareaudiomixer" || lower == "software" || lower == "default") {
        if (outMessage) {
            *outMessage = std::string(kMsgSoundDriverFound) +
                          " SoftwareAudioMixer (index=0)";
        }
        return 0;
    }
    if (outMessage) {
        *outMessage = std::string(kMsgSoundDriverModuleNotFoundPrefix) +
                      std::string(moduleName) + " not found";
    }
    return -1;
}

std::string SoundRuntime::formatSoundCapsReport() const {
    // PLACEHOLDER: pending PrimalPrey.exe parity (headless software mixer reports 0 HW caps)
    std::ostringstream ss;
    ss << kMsgSoundDoesDriverSupport3DHW << " : 0\n"
       << kMsgCapMaxHw3DAll << " : 0\n"
       << kMsgCapMaxHw3DStatic << " : 0\n"
       << kMsgCapMaxHw3DStreaming << " : 0\n"
       << kMsgCapFreeHw3DAll << " : 0\n"
       << kMsgCapFreeHw3DStatic << " : 0\n"
       << kMsgCapFreeHw3DStreaming << " : 0\n"
       << kMsgCapTotalSoundCardMem << " : 0\n"
       << kMsgCapFreeSoundCardMem << " : 0\n"
       << kMsgCapMaxFreeBlockSoundCardMem << " : 0";
    return ss.str();
}

std::string SoundRuntime::formatBufferDuration(std::string_view stem) const {
    const AudioClip* clip = bank_.findClip(stem);
    if (!clip) {
        return std::string(kMsgSoundBufferDurationInvalid);
    }
    if (clip->sampleRate == 0) {
        return std::string(kMsgSoundBufferDurationNoFormat);
    }
    const double sec =
        static_cast<double>(clip->pcm.size()) / static_cast<double>(clip->sampleRate);
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(3);
    ss << clip->stem << " duration=" << sec << "s"
       << " frames=" << clip->pcm.size()
       << " rate=" << clip->sampleRate;
    return ss.str();
}

bool SoundRuntime::formatSoundFormatReport(std::uint32_t requestedRate,
                                           std::uint16_t requestedChannels,
                                           std::uint16_t requestedBits,
                                           std::string* outMessage) const {
    const std::uint32_t actualRate = backend_.outputSampleRate();
    constexpr std::uint16_t kActualChannels = 2;
    constexpr std::uint16_t kActualBits = 16;

    if (!soundEnabled_) {
        if (outMessage) {
            *outMessage = std::string(kMsgSoundCreateFailed) + "\n" +
                          std::string(kMsgSoundCreateExSetFormatFailed);
        }
        return false;
    }

    const bool matches = (requestedRate == actualRate) &&
                         (requestedChannels == kActualChannels) &&
                         (requestedBits == kActualBits);
    if (outMessage) {
        std::ostringstream ss;
        ss << kMsgSoundSetFormat
           << " actual=" << actualRate << "Hz/" << kActualChannels << "ch/" << kActualBits << "bit"
           << " requested=" << requestedRate << "Hz/" << requestedChannels << "ch/"
           << requestedBits << "bit";
        if (!matches) {
            ss << "\n" << kMsgSoundPrimaryFormatMismatch;
        }
        *outMessage = ss.str();
    }
    return matches;
}

bool SoundRuntime::formatBufferInfo(std::string_view stem, std::string* outMessage) const {
    if (!soundEnabled_) {
        if (outMessage) {
            *outMessage = std::string(kMsgSoundBufferLoadNoObject);
        }
        return false;
    }
    const AudioClip* clip = bank_.findClip(stem);
    if (!clip) {
        if (outMessage) {
            *outMessage = std::string(kMsgSoundBufferDurationInvalid);
        }
        return false;
    }
    if (clip->sampleRate == 0) {
        if (outMessage) {
            *outMessage = std::string(kMsgSoundBufferDurationNoFormat);
        }
        return false;
    }
    const double sec =
        static_cast<double>(clip->pcm.size()) / static_cast<double>(clip->sampleRate);
    const std::size_t pcmBytes = clip->pcm.size() * sizeof(std::int16_t) * clip->channels;
    if (outMessage) {
        std::ostringstream ss;
        ss << std::fixed << std::setprecision(3);
        const std::uint32_t caps = sound3DEnabled_ ? kDsbcaps3DBuffer : kDsbcaps2DBuffer;
        ss << "SDXSoundBuffer stem=" << clip->stem
           << " rate=" << clip->sampleRate
           << " ch=" << clip->channels
           << " frames=" << clip->pcm.size()
           << " bytes=" << pcmBytes
           << " duration=" << sec << "s"
           << " 3d=" << (sound3DEnabled_ ? 1 : 0)
           << " sw=" << (sound3DSoftware_ ? 1 : 0)
           << " caps=0x" << std::hex << std::setw(5) << std::setfill('0') << caps
           << std::dec;
        *outMessage = ss.str();
    }
    return true;
}

bool SoundRuntime::formatWaveInfo(std::string_view stem, std::string* outMessage) const {
    const AudioClip* clip = bank_.findClip(stem);
    if (!clip) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveGetFormatInvalid) + "\n" +
                          std::string(kMsgWaveGetDataLengthInvalid);
        }
        return false;
    }
    if (clip->sampleRate == 0) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveGetFormatNoFmt);
        }
        return false;
    }
    const std::size_t pcmBytes = clip->pcm.size() * sizeof(std::int16_t) * clip->channels;
    const double sec =
        static_cast<double>(clip->pcm.size()) / static_cast<double>(clip->sampleRate);
    if (outMessage) {
        std::ostringstream ss;
        ss << std::fixed << std::setprecision(3);
        ss << "SWave stem=" << clip->stem
           << " file=" << clip->stem << ".wav"
           << " rate=" << clip->sampleRate
           << " ch=" << clip->channels
           << " bits=16"
           << " frames=" << clip->pcm.size()
           << " data_bytes=" << pcmBytes
           << " duration=" << sec << "s";
        *outMessage = ss.str();
    }
    return true;
}

bool SoundRuntime::formatWaveLoadReport(std::string_view stem, std::string* outMessage) const {
    const AudioClip* clip = bank_.findClip(stem);
    if (!clip) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveOpenFailedPrefix) + std::string(stem) + ".wav)";
        }
        return false;
    }
    if (clip->sampleRate == 0) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveGetFormatLengthInvalid) + "\n" +
                          std::string(kMsgWaveGetFormatLengthNoFmt);
        }
        return false;
    }
    if (clip->pcm.empty()) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveGetDataInvalid) + "\n" +
                          std::string(kMsgWaveGetDataInconsistent);
        }
        return false;
    }
    const std::size_t pcmBytes = clip->pcm.size() * sizeof(std::int16_t) * clip->channels;
    if (outMessage) {
        std::ostringstream ss;
        ss << "SWave::Load ok file=" << clip->stem << ".wav"
           << " fmt_ok=1"
           << " data_bytes=" << pcmBytes
           << " frames=" << clip->pcm.size();
        *outMessage = ss.str();
    }
    return true;
}

bool SoundRuntime::formatWaveConvertReport(std::string_view stem, std::string* outMessage) const {
    const AudioClip* clip = bank_.findClip(stem);
    if (!clip) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveConvertOpenStream) + " (" + std::string(stem) +
                          ".wav)";
        }
        return false;
    }
    if (clip->sampleRate == 0) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveConvertAcmMetrics) + "\n" +
                          std::string(kMsgWaveConvertSuggestedFormat);
        }
        return false;
    }
    if (clip->pcm.empty()) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveConvertStreamSize) + "\n" +
                          std::string(kMsgWaveConvertFailed);
        }
        return false;
    }
    const std::size_t pcmBytes = clip->pcm.size() * sizeof(std::int16_t) * clip->channels;
    if (outMessage) {
        std::ostringstream ss;
        ss << "SWave::ConvertToPCM ok stem=" << clip->stem
           << " out_fmt=PCM16"
           << " rate=" << clip->sampleRate
           << " ch=" << clip->channels
           << " out_bytes=" << pcmBytes;
        *outMessage = ss.str();
    }
    return true;
}

bool SoundRuntime::formatWaveChunkReport(std::string_view stem, std::string* outMessage) const {
    const AudioClip* clip = bank_.findClip(stem);
    if (!clip) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveLoadFindResourceFailed) + "\n" +
                          std::string(kMsgWaveGetFormatNoWave);
        }
        return false;
    }
    if (clip->sampleRate == 0) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveGetFormatLengthNoWave) + "\n" +
                          std::string(kMsgWaveGetFormatReadError);
        }
        return false;
    }
    if (clip->pcm.empty()) {
        if (outMessage) {
            *outMessage = std::string(kMsgWaveGetDataNoWave) + "\n" +
                          std::string(kMsgWaveGetDataNoFmt);
        }
        return false;
    }
    const std::size_t fmtBytes = 16;
    const std::size_t dataBytes = clip->pcm.size() * sizeof(std::int16_t) * clip->channels;
    const std::size_t riffSize = 4 + (8 + fmtBytes) + (8 + dataBytes);
    if (outMessage) {
        std::ostringstream ss;
        ss << "SWave chunks stem=" << clip->stem
           << " RIFF=" << riffSize
           << " WAVE=4"
           << " fmt=" << fmtBytes
           << " data=" << dataBytes;
        *outMessage = ss.str();
    }
    return true;
}

bool SoundRuntime::resolveEmitterSoundPath(std::string_view id, std::string* outMessage) const {
    if (id.empty()) {
        if (outMessage) {
            *outMessage = std::string(kMsgSoundEmitterInvalidParams);
        }
        return false;
    }
    const AmbientEmitter* em = findEmitter(id);
    if (!em) {
        if (outMessage) {
            *outMessage = std::string(kMsgSoundEmitterInvalidParams);
        }
        return false;
    }
    if (const auto* stems = cues_.lookup(em->cueOrStem)) {
        for (const auto& stem : *stems) {
            if (const AudioClip* clip = bank_.findClip(stem)) {
                if (outMessage) {
                    *outMessage = em->id + " -> " + clip->stem + ".wav";
                }
                return true;
            }
        }
    }
    if (const AudioClip* clip = bank_.findClip(em->cueOrStem)) {
        if (outMessage) {
            *outMessage = em->id + " -> " + clip->stem + ".wav";
        }
        return true;
    }
    if (outMessage) {
        *outMessage = std::string(kMsgGetActualPathNoWavPrefix) + em->cueOrStem +
                      ") failed [no wav found]";
    }
    return false;
}

bool SoundRuntime::format3DBufferInfo(std::string_view stem, std::string* outMessage) const {
    if (!soundEnabled_) {
        if (outMessage) {
            *outMessage = std::string(kMsgSoundBufferLoadNoObject);
        }
        return false;
    }
    if (!sound3DEnabled_) {
        if (outMessage) {
            *outMessage = std::string(kMsgCreate3DBufferNon3D);
        }
        return false;
    }
    const AudioClip* clip = bank_.findClip(stem);
    if (!clip) {
        if (outMessage) {
            *outMessage = std::string(kMsgCreate3DBufferFailed);
        }
        return false;
    }
    if (clip->sampleRate == 0 || clip->pcm.empty()) {
        if (outMessage) {
            *outMessage = std::string(kMsgCreate3DBufferCanNotLoad);
        }
        return false;
    }
    if (outMessage) {
        std::ostringstream ss;
        ss << std::fixed << std::setprecision(1);
        ss << "SDXSound3DBuffer stem=" << clip->stem
           << " range=" << kSoundCreate3DBufferRange400
           << " max_dist=" << kSoundMaxDistance10000
           << " caps=0x" << std::hex << std::setw(5) << std::setfill('0') << kDsbcaps3DBuffer
           << std::dec
           << " sw=" << (sound3DSoftware_ ? 1 : 0);
        if (sound3DSoftware_) {
            ss << "\n" << kMsgCreate3DBufferSwFallback;
        }
        *outMessage = ss.str();
    }
    return true;
}

bool SoundRuntime::formatSpatialProbe(std::string_view stem,
                                      float distance,
                                      float panX,
                                      std::string* outMessage) const {
    if (!std::isfinite(distance) || distance < 0.0f) {
        if (outMessage) {
            *outMessage = "Invalid probe distance.";
        }
        return false;
    }
    if (!std::isfinite(panX)) {
        if (outMessage) {
            *outMessage = "Invalid probe panX.";
        }
        return false;
    }
    const AudioClip* clip = bank_.findClip(stem);
    if (!clip) {
        if (outMessage) {
            *outMessage = std::string(kMsgCreate3DBufferFailed);
        }
        return false;
    }
    const float clampedPanX = std::clamp(panX, -1.0f, 1.0f);
    const float forwardZ = std::sqrt(std::max(0.0f, 1.0f - clampedPanX * clampedPanX));
    const ListenerState probeListener{};
    SpatialSoundParams params{};
    params.position = Vec3{clampedPanX * distance, 0.0f, forwardZ * distance};
    params.attenuationModel = attenuationModel_;
    if (attenuationModel_ == AttenuationModel::DinoLinearMillibel) {
        params.minDistance = kSoundDefaultMinDistance;
        params.maxDistance = kSoundDefaultMaxDistance;
    } else {
        params.minDistance = kSoundEmitterMinDistance; // PrimalPrey.exe SSoundEmitterInfo::Init (0x00593690): 5.0f
        params.maxDistance = kSoundMaxDistance10000;
    }
    params.baseGain = 1.0f;
    params.positional = true;
    const SpatialGainResult gains = computeSpatialGains(probeListener, params);
    const int millibels = (attenuationModel_ == AttenuationModel::DinoLinearMillibel)
                              ? computeDinoSoundMillibels(distance,
                                                          params.minDistance,
                                                          params.maxDistance)
                              : static_cast<int>(linearToMillibels(gains.attenuation));
    if (outMessage) {
        std::ostringstream ss;
        ss << std::fixed << std::setprecision(3);
        ss << "SpatialProbe stem=" << clip->stem
           << " dist=" << distance
           << " atten=" << gains.attenuation
           << " mB=" << millibels
           << " pan=" << gains.pan
           << " gainL=" << gains.leftGain
           << " gainR=" << gains.rightGain
           << " in3DRange=" << (distance <= kSoundCreate3DBufferRange400 ? 1 : 0)
           << " inMaxDist=" << (distance <= kSoundMaxDistance10000 ? 1 : 0)
           << " caps=0x" << std::hex << std::setw(5) << std::setfill('0') << kDsbcaps3DBuffer
           << std::dec
           << " model=" << attenuationModelName(attenuationModel_)
           << " culled=" << (shouldCull3DSoundAtDistance(distance) ? 1 : 0);
        *outMessage = ss.str();
    }
    return true;
}

std::string SoundRuntime::formatSoundError(int code) const {
    if (code == 0) {
        return "DS_OK (0)";
    }
    return std::string(kMsgSoundUndefinedError) + " (" + std::to_string(code) + ")";
}

bool SoundRuntime::executeConsoleCommand(std::string_view command, std::string* outMessage) {
    const auto tokens = tokenizeAscii(command);
    const bool hasNewline = command.find_first_of("\r\n") != std::string_view::npos;
    if (tokens.empty()) {
        if (outMessage) {
            *outMessage = hasNewline ? "Single-line sound command required."
                                     : "Empty sound command (try: sound help)";
        }
        return false;
    }
    if (hasNewline) {
        if (tokens[0] != "mapsound" && tokens[0] != "mapsoundloop") {
            if (outMessage) {
                *outMessage = "Single-line sound command required.";
            }
            return false;
        }
    }

    auto parseHandleAndStop = [&](std::string_view idTok) -> bool {
        unsigned long long parsed = 0;
        if (parseUnsignedToken(idTok, std::numeric_limits<VoiceHandle>::max(), parsed)) {
            return stopSoundById(static_cast<VoiceHandle>(parsed), outMessage);
        }
        if (outMessage) {
            *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(idTok);
        }
        return false;
    };

    auto pruneDeadLoopVoices = [&]() {
        if (callBoxLoopVoice_ != kInvalidVoice && !backend_.isPlaying(callBoxLoopVoice_)) {
            callBoxLoopVoice_ = kInvalidVoice;
            callBoxLoopEffectiveGain_ = 0.0f;
        }
        if (weather_.loopVoice() != kInvalidVoice && !backend_.isPlaying(weather_.loopVoice())) {
            weather_.stopLoop(backend_);
        }
        if (weaponLoop_.activeVoice() != kInvalidVoice && !backend_.isPlaying(weaponLoop_.activeVoice())) {
            weaponLoop_.stop(backend_);
        }
        for (auto& em : emitters_) {
            if (em.activeVoice != kInvalidVoice && !backend_.isPlaying(em.activeVoice)) {
                em.activeVoice = kInvalidVoice;
            }
        }
        syncActiveEmitterCount();
        stats_.activeVoices = backend_.activeVoiceCount();
    };

    auto parseAndPlay = [&](std::size_t startIdx) -> bool {
        static constexpr const char* kPlayUsage =
            "Usage: PLAY <cue|stem> [x y z] [gain] [loop]";
        const auto rawTokens = tokenizePreserveCase(command);
        if (rawTokens.size() <= startIdx) {
            if (outMessage) {
                *outMessage = kPlayUsage;
            }
            return false;
        }
        SpatialSoundParams params{};
        params.positional = false;
        params.baseGain = 1.0f;
        params.loop = false;
        const std::size_t argCount = rawTokens.size() - (startIdx + 1);
        if (argCount > 5) {
            if (outMessage) {
                *outMessage = kPlayUsage;
            }
            return false;
        }
        if (argCount >= 3) {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (!parseFloatToken(rawTokens[startIdx + 1], x) ||
                !parseFloatToken(rawTokens[startIdx + 2], y) ||
                !parseFloatToken(rawTokens[startIdx + 3], z)) {
                if (outMessage) {
                    *outMessage = kPlayUsage;
                }
                return false;
            }
            params.positional = true;
            params.position = Vec3{x, y, z};
            if (argCount >= 4) {
                float g = 1.0f;
                if (!parseFloatToken(rawTokens[startIdx + 4], g) || !std::isfinite(g)) {
                    if (outMessage) {
                        *outMessage = kPlayUsage;
                    }
                    return false;
                }
                params.baseGain = std::clamp(g, 0.0f, 1.0f);
            }
            if (argCount >= 5) {
                bool loopFlag = false;
                if (!parseBoolToken(toLowerAscii(rawTokens[startIdx + 5]), loopFlag)) {
                    if (outMessage) {
                        *outMessage = kPlayUsage;
                    }
                    return false;
                }
                params.loop = loopFlag;
            }
        } else if (argCount == 1) {
            float g = 1.0f;
            if (!parseFloatToken(rawTokens[startIdx + 1], g) || !std::isfinite(g)) {
                if (outMessage) {
                    *outMessage = kPlayUsage;
                }
                return false;
            }
            params.baseGain = std::clamp(g, 0.0f, 1.0f);
        } else if (argCount == 2) {
            if (outMessage) {
                *outMessage = kPlayUsage;
            }
            return false;
        }
        return playCueById(rawTokens[startIdx], params, outMessage).ok();
    };

    if (tokens[0] == "show") {
        if (tokens.size() != 1) {
            if (outMessage) *outMessage = "Usage: show";
            return false;
        }
        if (outMessage) *outMessage = formatSoundStatus();
        return true;
    }
    if (tokens[0] == "showemitter") {
        if (tokens.size() != 1) {
            if (outMessage) *outMessage = "Usage: showemitter";
            return false;
        }
        if (outMessage) *outMessage = formatSoundEmitters();
        return true;
    }
    if (tokens[0] == kCmdStopSound) {
        if (tokens.size() == 1) {
            stopAllSounds(outMessage);
            return true;
        }
        if (tokens.size() == 2) {
            return parseHandleAndStop(tokens[1]);
        }
        if (outMessage) *outMessage = "Usage: stopsound [id]";
        return false;
    }
    if (tokens[0] == "playsound") {
        return parseAndPlay(1);
    }

    if (tokens[0] == "mapsound" || tokens[0] == "mapsoundloop") {
        static constexpr const char* kMapSoundUsage =
            "Usage: mapsound <id> <cue|stem> <x> <y> <z> [interval] [maxDist] [gain] [animal]";
        static constexpr const char* kMapSoundLoopUsage =
            "Usage: mapsoundloop <id> <cue|stem> <x> <y> <z> [maxDist] [minDist] [gain] [animal]";
        const char* usage = (tokens[0] == "mapsoundloop") ? kMapSoundLoopUsage : kMapSoundUsage;
        if (tokens.size() > 10 ||
            command.find('\r') != std::string_view::npos ||
            command.find('\n') != std::string_view::npos) {
            if (outMessage) {
                *outMessage = usage;
            }
            return false;
        }
        std::vector<std::string> logs;
        std::vector<std::string> errs;
        const std::size_t count = loadMapSoundEmitters(command, &logs, &errs);
        if (count == 1) {
            if (outMessage && !logs.empty()) {
                *outMessage = std::move(logs.front());
            }
            return true;
        }
        if (outMessage) {
            if (!errs.empty()) {
                *outMessage = std::move(errs.front());
            } else {
                *outMessage = usage;
            }
        }
        return false;
    }

    if (tokens[0] == "mapsoundremove" || tokens[0] == "mapsounddel") {
        const auto rawTokens = tokenizePreserveCase(command);
        if (rawTokens.size() != 2) {
            if (outMessage) {
                *outMessage = "Usage: mapsoundremove <id>";
            }
            return false;
        }
        const bool removed = removeEmitter(rawTokens[1]);
        if (outMessage) {
            *outMessage = removed
                ? ("Removed map sound emitter " + rawTokens[1])
                : (std::string(kMsgErrorLoadingEmitterPrefix) + rawTokens[1]);
        }
        return removed;
    }
    if (tokens[0] == "mapsoundclear") {
        if (tokens.size() != 1) {
            if (outMessage) *outMessage = "Usage: mapsoundclear";
            return false;
        }
        const std::size_t prev = emitters_.size();
        clearEmitters();
        if (outMessage) {
            *outMessage = "Cleared " + std::to_string(prev) + " map sound emitter(s).";
        }
        return true;
    }
    if (tokens[0] == "mapsoundactive") {
        static constexpr const char* kMapSoundActiveUsage =
            "Usage: mapsoundactive <id> <0|1|on|off>";
        const auto rawTokens = tokenizePreserveCase(command);
        if (rawTokens.size() != 3) {
            if (outMessage) {
                *outMessage = kMapSoundActiveUsage;
            }
            return false;
        }
        bool flag = false;
        if (!parseBoolToken(tokens[2], flag)) {
            if (outMessage) {
                *outMessage = kMapSoundActiveUsage;
            }
            return false;
        }
        const bool found = setEmitterActive(rawTokens[1], flag);
        if (outMessage) {
            *outMessage = found
                ? ("Emitter " + rawTokens[1] + (flag ? " active." : " inactive."))
                : (std::string(kMsgErrorLoadingEmitterPrefix) + rawTokens[1]);
        }
        return found;
    }
    if (tokens[0] == "mapsoundcheck") {
        if (tokens.size() != 1) {
            if (outMessage) *outMessage = "Usage: mapsoundcheck";
            return false;
        }
        const EmitterAuditReport audit = auditEmitters();
        if (outMessage) {
            std::ostringstream ss;
            ss << "Emitter audit: " << audit.resolvedEmitters << "/" << audit.totalEmitters
               << " resolved";
            for (const auto& id : audit.unresolvedIds) {
                ss << "; " << kMsgErrorLoadingEmitterPrefix << id;
            }
            *outMessage = ss.str();
        }
        return true;
    }

    if (tokens[0] == "soundlist" || tokens[0] == "soundbank") {
        if (tokens.size() != 1) {
            if (outMessage) *outMessage = "Usage: " + std::string(tokens[0]);
            return false;
        }
        if (outMessage) *outMessage = formatSoundBankStatus();
        return true;
    }

    if (tokens[0] == "sound") {
        if (tokens.size() == 1) {
            if (outMessage) *outMessage = formatSoundHelp();
            return true;
        }
        if (tokens[1] == "help" || tokens[1] == "?") {
            if (tokens.size() != 2) {
                if (outMessage) *outMessage = "Usage: sound [help|?]";
                return false;
            }
            if (outMessage) *outMessage = formatSoundHelp();
            return true;
        }
        if (tokens.size() >= 2 && tokens[1] == "init") {
            std::string driverName;
            if (tokens.size() >= 3) {
                const auto rawTokens = tokenizePreserveCase(command);
                for (std::size_t i = 2; i < rawTokens.size(); ++i) {
                    if (i > 2) driverName.push_back(' ');
                    driverName += rawTokens[i];
                }
            }
            if (outMessage) *outMessage = formatSoundInitReport(driverName);
            return true;
        }
        if (tokens[1] == "cleanup" || tokens[1] == "reset") {
            if (tokens.size() != 2) {
                if (outMessage) *outMessage = "Usage: sound " + std::string(tokens[1]);
                return false;
            }
            const std::string report = formatSoundCleanupReport();
            reset();
            if (outMessage) *outMessage = report;
            return true;
        }
        if (tokens[1] == "listener") {
            if (tokens.size() == 2) {
                if (outMessage) *outMessage = formatListenerStatus();
                return true;
            }
            if (tokens.size() == 3 && tokens[2] == "create") {
                if (!soundEnabled_) {
                    if (outMessage) *outMessage = std::string(kMsgListener3DInvalidParams);
                    return false;
                }
                if (!sound3DEnabled_) {
                    if (outMessage) *outMessage = std::string(kMsgListener3DDisabled);
                    return false;
                }
                if (outMessage) *outMessage = formatListenerStatus();
                return true;
            }
            if (outMessage) *outMessage = "Usage: sound listener [create]";
            return false;
        }
        if (tokens[1] == "drivers") {
            if (tokens.size() != 2) {
                if (outMessage) *outMessage = "Usage: sound drivers";
                return false;
            }
            if (outMessage) *outMessage = formatSoundDriversReport();
            return true;
        }
        if (tokens.size() >= 2 && tokens[1] == "driver") {
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: sound driver <module>";
                return false;
            }
            const auto rawTokens = tokenizePreserveCase(command);
            return findDriverIndexByModule(rawTokens[2], outMessage) >= 0;
        }
        if (tokens[1] == "caps") {
            if (tokens.size() != 2) {
                if (outMessage) *outMessage = "Usage: sound caps";
                return false;
            }
            if (outMessage) *outMessage = formatSoundCapsReport();
            return true;
        }
        if (tokens.size() >= 2 && tokens[1] == "duration") {
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: sound duration <stem>";
                return false;
            }
            const auto rawTokens = tokenizePreserveCase(command);
            if (outMessage) *outMessage = formatBufferDuration(rawTokens[2]);
            return bank_.findClip(rawTokens[2]) != nullptr;
        }
        if (tokens.size() >= 2 && tokens[1] == "format") {
            if (tokens.size() == 2) {
                return formatSoundFormatReport(backend_.outputSampleRate(), 2, 16, outMessage);
            }
            if (tokens.size() == 5) {
                unsigned long long r = 0, ch = 0, b = 0;
                if (parseUnsignedToken(tokens[2], std::numeric_limits<std::uint32_t>::max(), r) &&
                    parseUnsignedToken(tokens[3], std::numeric_limits<std::uint16_t>::max(), ch) &&
                    parseUnsignedToken(tokens[4], std::numeric_limits<std::uint16_t>::max(), b)) {
                    return formatSoundFormatReport(static_cast<std::uint32_t>(r),
                                                   static_cast<std::uint16_t>(ch),
                                                   static_cast<std::uint16_t>(b),
                                                   outMessage);
                }
            }
            if (outMessage) {
                *outMessage = "Usage: sound format [rate channels bits]";
            }
            return false;
        }
        if (tokens.size() >= 2 && tokens[1] == "buffer") {
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: sound buffer <stem>";
                return false;
            }
            const auto rawTokens = tokenizePreserveCase(command);
            return formatBufferInfo(rawTokens[2], outMessage);
        }
        if (tokens.size() >= 2 && tokens[1] == "3dbuffer") {
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: sound 3dbuffer <stem>";
                return false;
            }
            const auto rawTokens = tokenizePreserveCase(command);
            return format3DBufferInfo(rawTokens[2], outMessage);
        }
        if (tokens.size() >= 2 && tokens[1] == "probe") {
            static constexpr const char* kProbeUsage =
                "Usage: sound probe <stem> <dist> [panX]";
            if (tokens.size() != 4 && tokens.size() != 5) {
                if (outMessage) {
                    *outMessage = kProbeUsage;
                }
                return false;
            }
            const auto rawTokens = tokenizePreserveCase(command);
            float dist = 0.0f;
            float panX = 0.0f;
            if (!parseFloatToken(rawTokens[3], dist)) {
                if (outMessage) {
                    *outMessage = kProbeUsage;
                }
                return false;
            }
            if (tokens.size() == 5 && !parseFloatToken(rawTokens[4], panX)) {
                if (outMessage) {
                    *outMessage = kProbeUsage;
                }
                return false;
            }
            return formatSpatialProbe(rawTokens[2], dist, panX, outMessage);
        }
        if (tokens.size() >= 2 && tokens[1] == "error") {
            if (tokens.size() == 2) {
                if (outMessage) *outMessage = formatSoundError(0);
                return true;
            }
            if (tokens.size() == 3) {
                int code = 0;
                if (parseIntToken(tokens[2], code)) {
                    if (outMessage) *outMessage = formatSoundError(code);
                    return true;
                }
            }
            if (outMessage) {
                *outMessage = "Usage: sound error [code]";
            }
            return false;
        }
        if (tokens.size() >= 2 && tokens[1] == "wave") {
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: sound wave <stem>";
                return false;
            }
            const auto rawTokens = tokenizePreserveCase(command);
            return formatWaveInfo(rawTokens[2], outMessage);
        }
        if (tokens.size() >= 2 && tokens[1] == "waveload") {
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: sound waveload <stem>";
                return false;
            }
            const auto rawTokens = tokenizePreserveCase(command);
            return formatWaveLoadReport(rawTokens[2], outMessage);
        }
        if (tokens.size() >= 2 && tokens[1] == "waveconvert") {
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: sound waveconvert <stem>";
                return false;
            }
            const auto rawTokens = tokenizePreserveCase(command);
            return formatWaveConvertReport(rawTokens[2], outMessage);
        }
        if (tokens.size() >= 2 && tokens[1] == "wavechunks") {
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: sound wavechunks <stem>";
                return false;
            }
            const auto rawTokens = tokenizePreserveCase(command);
            return formatWaveChunkReport(rawTokens[2], outMessage);
        }
        if (tokens.size() >= 2 && tokens[1] == "emitterpath") {
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: sound emitterpath <id>";
                return false;
            }
            const auto rawTokens = tokenizePreserveCase(command);
            return resolveEmitterSoundPath(rawTokens[2], outMessage);
        }
        if (tokens[1] == "show") {
            if (tokens.size() != 2) {
                if (outMessage) *outMessage = "Usage: sound show";
                return false;
            }
            if (outMessage) *outMessage = formatSoundStatus();
            return true;
        }
        if (tokens[1] == "showemitter") {
            if (tokens.size() != 2) {
                if (outMessage) *outMessage = "Usage: sound showemitter";
                return false;
            }
            if (outMessage) *outMessage = formatSoundEmitters();
            return true;
        }
        if (tokens[1] == "queued") {
            if (tokens.size() != 2) {
                if (outMessage) *outMessage = "Usage: sound queued";
                return false;
            }
            if (outMessage) *outMessage = formatQueuedSounds();
            return true;
        }
        if (tokens[1] == "list" || tokens[1] == "bank") {
            if (tokens.size() != 2) {
                if (outMessage) *outMessage = "Usage: sound " + std::string(tokens[1]);
                return false;
            }
            if (outMessage) *outMessage = formatSoundBankStatus();
            return true;
        }
        if (tokens[1] == "stats") {
            if (tokens.size() != 2) {
                if (outMessage) *outMessage = "Usage: sound stats";
                return false;
            }
            if (outMessage) {
                *outMessage = std::string(kMsgSoundsPlayedPrefix) +
                              std::to_string(stats_.totalPlayedSounds()) +
                              " active=" + std::to_string(backend_.activeVoiceCount()) +
                              " manual=" + std::to_string(stats_.playedManualCues);
            }
            return true;
        }
        if (tokens[1] == "stop") {
            if (tokens.size() == 2) {
                stopAllSounds(outMessage);
                return true;
            }
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: sound stop [all|id|stem]";
                return false;
            }
            if (tokens[2] == "all") {
                stopAllSounds(outMessage);
                return true;
            }
            bool isNumeric = false;
            if (!tokens[2].empty()) {
                isNumeric = true;
                for (unsigned char c : tokens[2]) {
                    if (!std::isdigit(c)) {
                        isNumeric = false;
                        break;
                    }
                }
            }
            if (isNumeric) {
                return parseHandleAndStop(tokens[2]);
            }
            const std::size_t stopped = backend_.stopStem(tokens[2]);
            pruneDeadLoopVoices();
            if (stopped > 0) {
                if (outMessage) {
                    *outMessage = "Stopped " + std::to_string(stopped) +
                                  " voice(s): " + std::string(tokens[2]);
                }
                return true;
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "pause" || tokens[1] == "resume") {
            if (tokens.size() != 3) {
                if (outMessage) {
                    *outMessage = "Usage: sound " + std::string(tokens[1]) + " <all|id|stem>";
                }
                return false;
            }
            const bool pauseFlag = (tokens[1] == "pause");
            if (tokens[2] == "all") {
                const std::size_t count = backend_.setAllVoicesPaused(pauseFlag);
                if (outMessage) {
                    *outMessage = (pauseFlag ? "Sound paused: " : "Sound resumed: ") +
                                  std::to_string(count) + " voice(s)";
                }
                return true;
            }
            bool isNumeric = !tokens[2].empty();
            for (unsigned char c : tokens[2]) {
                if (!std::isdigit(c)) {
                    isNumeric = false;
                    break;
                }
            }
            if (!isNumeric) {
                const std::size_t count = backend_.setStemPaused(tokens[2], pauseFlag);
                if (count > 0) {
                    if (outMessage) {
                        *outMessage = (pauseFlag ? "Sound paused: " : "Sound resumed: ") +
                                      std::to_string(count) + " voice(s): " +
                                      std::string(tokens[2]);
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            unsigned long long parsed = 0;
            if (parseUnsignedToken(tokens[2], std::numeric_limits<VoiceHandle>::max(), parsed)) {
                const auto handle = static_cast<VoiceHandle>(parsed);
                if (backend_.setVoicePaused(handle, pauseFlag)) {
                    if (outMessage) {
                        *outMessage = (pauseFlag ? "Sound paused: #" : "Sound resumed: #") +
                                      std::string(tokens[2]);
                    }
                    return true;
                }
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "rate") {
            static constexpr const char* kRateUsage =
                "Usage: sound rate <all|id|stem> <rate>";
            if (tokens.size() != 4) {
                if (outMessage) {
                    *outMessage = kRateUsage;
                }
                return false;
            }
            float rate = 1.0f;
            if (!parseFloatToken(tokens[3], rate) || !std::isfinite(rate)) {
                if (outMessage) {
                    *outMessage = kRateUsage;
                }
                return false;
            }
            const float clamped = std::clamp(rate, kMinPlaybackRate, kMaxPlaybackRate);
            if (tokens[2] == "all") {
                const auto snapshots = backend_.activeVoiceSnapshots();
                if (snapshots.empty()) {
                    if (outMessage) *outMessage = std::string(kMsgStopNoSounds);
                    return false;
                }
                std::size_t count = 0;
                for (const auto& v : snapshots) {
                    if (backend_.setVoicePlaybackRate(v.handle, clamped)) ++count;
                }
                if (outMessage) {
                    std::ostringstream ss;
                    ss << std::fixed << std::setprecision(2)
                       << "Sound rate: " << count << " voice(s) rate=" << clamped;
                    *outMessage = ss.str();
                }
                return count > 0;
            }
            bool isNumeric = !tokens[2].empty();
            for (unsigned char c : tokens[2]) {
                if (!std::isdigit(c)) {
                    isNumeric = false;
                    break;
                }
            }
            if (!isNumeric) {
                const std::size_t count = backend_.setStemPlaybackRate(tokens[2], clamped);
                if (count > 0) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound rate: " << count << " voice(s): "
                           << tokens[2] << " rate=" << clamped;
                        *outMessage = ss.str();
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            unsigned long long parsed = 0;
            if (parseUnsignedToken(tokens[2], std::numeric_limits<VoiceHandle>::max(), parsed)) {
                const auto handle = static_cast<VoiceHandle>(parsed);
                if (backend_.setVoicePlaybackRate(handle, clamped)) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound rate: #" << tokens[2] << " rate=" << clamped;
                        *outMessage = ss.str();
                    }
                    return true;
                }
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "gain") {
            static constexpr const char* kGainUsage =
                "Usage: sound gain <all|id|stem> <gain>";
            if (tokens.size() != 4) {
                if (outMessage) {
                    *outMessage = kGainUsage;
                }
                return false;
            }
            float gain = 1.0f;
            if (!parseFloatToken(tokens[3], gain) || !std::isfinite(gain)) {
                if (outMessage) {
                    *outMessage = kGainUsage;
                }
                return false;
            }
            const float clamped = std::clamp(gain, 0.0f, 2.0f);
            if (tokens[2] == "all") {
                const auto snapshots = backend_.activeVoiceSnapshots();
                if (snapshots.empty()) {
                    if (outMessage) *outMessage = std::string(kMsgStopNoSounds);
                    return false;
                }
                std::size_t count = 0;
                for (const auto& v : snapshots) {
                    if (backend_.setVoiceGain(v.handle, clamped)) ++count;
                }
                if (outMessage) {
                    std::ostringstream ss;
                    ss << std::fixed << std::setprecision(2)
                       << "Sound gain: " << count << " voice(s) gain=" << clamped;
                    *outMessage = ss.str();
                }
                return count > 0;
            }
            bool isNumeric = !tokens[2].empty();
            for (unsigned char c : tokens[2]) {
                if (!std::isdigit(c)) {
                    isNumeric = false;
                    break;
                }
            }
            if (!isNumeric) {
                const std::size_t count = backend_.setStemGain(tokens[2], clamped);
                if (count > 0) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound gain: " << count << " voice(s): "
                           << tokens[2] << " gain=" << clamped;
                        *outMessage = ss.str();
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            unsigned long long parsed = 0;
            if (parseUnsignedToken(tokens[2], std::numeric_limits<VoiceHandle>::max(), parsed)) {
                const auto handle = static_cast<VoiceHandle>(parsed);
                if (backend_.setVoiceGain(handle, clamped)) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound gain: #" << tokens[2] << " gain=" << backend_.voiceGain(handle);
                        *outMessage = ss.str();
                    }
                    return true;
                }
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "fade") {
            static constexpr const char* kFadeUsage =
                "Usage: sound fade <all|id|stem> <gain> <sec> [stop|0|1]";
            if (tokens.size() != 5 && tokens.size() != 6) {
                if (outMessage) {
                    *outMessage = kFadeUsage;
                }
                return false;
            }
            float targetGain = 1.0f;
            double durationSec = 0.0;
            bool stopAtEnd = false;
            if (tokens.size() == 6) {
                if (tokens[5] == "stop") {
                    stopAtEnd = true;
                } else if (!parseBoolToken(tokens[5], stopAtEnd)) {
                    if (outMessage) {
                        *outMessage = kFadeUsage;
                    }
                    return false;
                }
            }
            if (!parseFloatToken(tokens[3], targetGain) ||
                !parseDoubleToken(tokens[4], durationSec) ||
                !std::isfinite(targetGain) ||
                !std::isfinite(durationSec) ||
                durationSec < 0.0) {
                if (outMessage) {
                    *outMessage = kFadeUsage;
                }
                return false;
            }
            const float clampedGain = std::max(0.0f, std::min(2.0f, targetGain));
            if (tokens[2] == "all") {
                if (backend_.activeVoiceCount() == 0) {
                    if (outMessage) *outMessage = std::string(kMsgStopNoSounds);
                    return false;
                }
                const std::size_t count =
                    backend_.fadeAllVoices(clampedGain, durationSec, stopAtEnd);
                if (stopAtEnd) {
                    pruneDeadLoopVoices();
                } else {
                    stats_.activeVoices = backend_.activeVoiceCount();
                }
                if (outMessage) {
                    std::ostringstream ss;
                    ss << std::fixed << std::setprecision(2)
                       << "Sound fade: " << count << " voice(s)"
                       << " target=" << clampedGain
                       << " dur=" << durationSec << "s";
                    if (stopAtEnd) ss << " [stop]";
                    *outMessage = ss.str();
                }
                return count > 0;
            }
            bool isNumeric = !tokens[2].empty();
            for (unsigned char c : tokens[2]) {
                if (!std::isdigit(c)) {
                    isNumeric = false;
                    break;
                }
            }
            if (!isNumeric) {
                const std::size_t count =
                    backend_.fadeStem(tokens[2], clampedGain, durationSec, stopAtEnd);
                if (stopAtEnd) {
                    pruneDeadLoopVoices();
                } else {
                    stats_.activeVoices = backend_.activeVoiceCount();
                }
                if (count > 0) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound fade: " << count << " voice(s): "
                           << tokens[2]
                           << " target=" << clampedGain
                           << " dur=" << durationSec << "s";
                        if (stopAtEnd) ss << " [stop]";
                        *outMessage = ss.str();
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            unsigned long long parsed = 0;
            if (parseUnsignedToken(tokens[2], std::numeric_limits<VoiceHandle>::max(), parsed)) {
                const auto handle = static_cast<VoiceHandle>(parsed);
                if (backend_.fadeVoiceGain(handle, clampedGain, durationSec, stopAtEnd)) {
                    if (stopAtEnd) {
                        pruneDeadLoopVoices();
                    } else {
                        stats_.activeVoices = backend_.activeVoiceCount();
                    }
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound fade: #" << tokens[2]
                           << " target=" << clampedGain
                           << " dur=" << durationSec << "s";
                        if (stopAtEnd) ss << " [stop]";
                        *outMessage = ss.str();
                    }
                    return true;
                }
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "loop") {
            static constexpr const char* kLoopUsage =
                "Usage: sound loop <all|id|stem> <0|1|on|off>";
            if (tokens.size() != 4) {
                if (outMessage) {
                    *outMessage = kLoopUsage;
                }
                return false;
            }
            bool loopFlag = false;
            if (!parseBoolToken(tokens[3], loopFlag)) {
                if (outMessage) {
                    *outMessage = kLoopUsage;
                }
                return false;
            }
            if (tokens[2] == "all") {
                const auto snapshots = backend_.activeVoiceSnapshots();
                if (snapshots.empty()) {
                    if (outMessage) *outMessage = std::string(kMsgStopNoSounds);
                    return false;
                }
                std::size_t count = 0;
                for (const auto& v : snapshots) {
                    if (backend_.setVoiceLoop(v.handle, loopFlag)) ++count;
                }
                if (outMessage) {
                    *outMessage = "Sound loop: " + std::to_string(count) +
                                  " voice(s)" + (loopFlag ? " loop=1" : " loop=0");
                }
                return count > 0;
            }
            bool isNumeric = !tokens[2].empty();
            for (unsigned char c : tokens[2]) {
                if (!std::isdigit(c)) {
                    isNumeric = false;
                    break;
                }
            }
            if (!isNumeric) {
                const std::size_t count = backend_.setStemLoop(tokens[2], loopFlag);
                if (count > 0) {
                    if (outMessage) {
                        *outMessage = "Sound loop: " + std::to_string(count) +
                                      " voice(s): " + std::string(tokens[2]) +
                                      (loopFlag ? " loop=1" : " loop=0");
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            unsigned long long parsed = 0;
            if (parseUnsignedToken(tokens[2], std::numeric_limits<VoiceHandle>::max(), parsed)) {
                const auto handle = static_cast<VoiceHandle>(parsed);
                if (backend_.setVoiceLoop(handle, loopFlag)) {
                    if (outMessage) {
                        *outMessage = "Sound loop: #" + std::string(tokens[2]) +
                                      (loopFlag ? " loop=1" : " loop=0");
                    }
                    return true;
                }
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "pos") {
            static constexpr const char* kPosUsage =
                "Usage: sound pos <all|id|stem> <x> <y> <z>";
            if (tokens.size() != 6) {
                if (outMessage) {
                    *outMessage = kPosUsage;
                }
                return false;
            }
            Vec3 pos{};
            if (!parseFloatToken(tokens[3], pos.x) ||
                !parseFloatToken(tokens[4], pos.y) ||
                !parseFloatToken(tokens[5], pos.z)) {
                if (outMessage) {
                    *outMessage = kPosUsage;
                }
                return false;
            }
            if (tokens[2] == "all") {
                const auto snapshots = backend_.activeVoiceSnapshots();
                if (snapshots.empty()) {
                    if (outMessage) *outMessage = std::string(kMsgStopNoSounds);
                    return false;
                }
                std::size_t count = 0;
                for (const auto& v : snapshots) {
                    if (backend_.setVoicePosition(v.handle, pos)) ++count;
                }
                if (count > 0) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound pos: " << count << " voice(s)"
                           << " (" << pos.x << "," << pos.y << "," << pos.z << ")";
                        *outMessage = ss.str();
                    }
                    return true;
                }
                if (outMessage) *outMessage = std::string(kMsgStopNoSounds);
                return false;
            }
            bool isNumeric = !tokens[2].empty();
            for (unsigned char c : tokens[2]) {
                if (!std::isdigit(c)) {
                    isNumeric = false;
                    break;
                }
            }
            if (!isNumeric) {
                const std::size_t count = backend_.setStemPosition(tokens[2], pos);
                if (count > 0) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound pos: " << count << " voice(s): "
                           << tokens[2]
                           << " (" << pos.x << "," << pos.y << "," << pos.z << ")";
                        *outMessage = ss.str();
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            unsigned long long parsed = 0;
            if (parseUnsignedToken(tokens[2], std::numeric_limits<VoiceHandle>::max(), parsed)) {
                const auto handle = static_cast<VoiceHandle>(parsed);
                if (backend_.setVoicePosition(handle, pos)) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound pos: #" << tokens[2]
                           << " (" << pos.x << "," << pos.y << "," << pos.z << ")";
                        *outMessage = ss.str();
                    }
                    return true;
                }
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "3d") {
            static constexpr const char* k3dUsage =
                "Usage: sound 3d <all|id|stem> <0|1|on|off>";
            if (tokens.size() != 4) {
                if (outMessage) {
                    *outMessage = k3dUsage;
                }
                return false;
            }
            bool positionalFlag = false;
            if (!parseBoolToken(tokens[3], positionalFlag)) {
                if (outMessage) {
                    *outMessage = k3dUsage;
                }
                return false;
            }
            if (tokens[2] == "all") {
                const auto snapshots = backend_.activeVoiceSnapshots();
                if (snapshots.empty()) {
                    if (outMessage) *outMessage = std::string(kMsgStopNoSounds);
                    return false;
                }
                std::size_t count = 0;
                for (const auto& v : snapshots) {
                    if (backend_.setVoicePositional(v.handle, positionalFlag)) ++count;
                }
                if (outMessage) {
                    *outMessage = "Sound 3d: " + std::to_string(count) +
                                  " voice(s)" + (positionalFlag ? " 3d=1" : " 3d=0");
                }
                return count > 0;
            }
            bool isNumeric = !tokens[2].empty();
            for (unsigned char c : tokens[2]) {
                if (!std::isdigit(c)) {
                    isNumeric = false;
                    break;
                }
            }
            if (!isNumeric) {
                const std::size_t count = backend_.setStemPositional(tokens[2], positionalFlag);
                if (count > 0) {
                    if (outMessage) {
                        *outMessage = "Sound 3d: " + std::to_string(count) +
                                      " voice(s): " + std::string(tokens[2]) +
                                      (positionalFlag ? " 3d=1" : " 3d=0");
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            unsigned long long parsed = 0;
            if (parseUnsignedToken(tokens[2], std::numeric_limits<VoiceHandle>::max(), parsed)) {
                const auto handle = static_cast<VoiceHandle>(parsed);
                if (backend_.setVoicePositional(handle, positionalFlag)) {
                    if (outMessage) {
                        *outMessage = "Sound 3d: #" + std::string(tokens[2]) +
                                      (positionalFlag ? " 3d=1" : " 3d=0");
                    }
                    return true;
                }
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "range") {
            static constexpr const char* kRangeUsage =
                "Usage: sound range <all|id|stem> <min> <max> [rolloff]";
            if (tokens.size() != 5 && tokens.size() != 6) {
                if (outMessage) {
                    *outMessage = kRangeUsage;
                }
                return false;
            }
            float minDist = 0.0f;
            float maxDist = 0.0f;
            float rolloff = 1.0f;
            const bool rolloffOk = (tokens.size() == 5) || parseFloatToken(tokens[5], rolloff);
            if (!parseFloatToken(tokens[3], minDist) ||
                !parseFloatToken(tokens[4], maxDist) ||
                !rolloffOk ||
                !std::isfinite(minDist) ||
                !std::isfinite(maxDist) ||
                !std::isfinite(rolloff) ||
                minDist < 0.0f ||
                maxDist <= minDist ||
                rolloff <= 0.0f) {
                if (outMessage) {
                    *outMessage = kRangeUsage;
                }
                return false;
            }
            if (tokens[2] == "all") {
                const auto snapshots = backend_.activeVoiceSnapshots();
                if (snapshots.empty()) {
                    if (outMessage) *outMessage = std::string(kMsgStopNoSounds);
                    return false;
                }
                std::size_t count = 0;
                for (const auto& v : snapshots) {
                    if (backend_.setVoiceRange(v.handle, minDist, maxDist, rolloff)) ++count;
                }
                if (count > 0) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound range: " << count << " voice(s)"
                           << " min=" << minDist
                           << " max=" << maxDist
                           << " rolloff=" << rolloff;
                        *outMessage = ss.str();
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            bool isNumeric = !tokens[2].empty();
            for (unsigned char c : tokens[2]) {
                if (!std::isdigit(c)) {
                    isNumeric = false;
                    break;
                }
            }
            if (!isNumeric) {
                const std::size_t count = backend_.setStemRange(tokens[2], minDist, maxDist, rolloff);
                if (count > 0) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound range: " << count << " voice(s): "
                           << tokens[2]
                           << " min=" << minDist
                           << " max=" << maxDist
                           << " rolloff=" << rolloff;
                        *outMessage = ss.str();
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            unsigned long long parsed = 0;
            if (parseUnsignedToken(tokens[2], std::numeric_limits<VoiceHandle>::max(), parsed)) {
                const auto handle = static_cast<VoiceHandle>(parsed);
                if (backend_.setVoiceRange(handle, minDist, maxDist, rolloff)) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound range: #" << tokens[2]
                           << " min=" << minDist
                           << " max=" << maxDist
                           << " rolloff=" << rolloff;
                        *outMessage = ss.str();
                    }
                    return true;
                }
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "seek") {
            static constexpr const char* kSeekUsage =
                "Usage: sound seek <all|id|stem> <sec>";
            if (tokens.size() != 4) {
                if (outMessage) {
                    *outMessage = kSeekUsage;
                }
                return false;
            }
            double seconds = 0.0;
            if (!parseDoubleToken(tokens[3], seconds)) {
                if (outMessage) {
                    *outMessage = kSeekUsage;
                }
                return false;
            }
            seconds = std::max(0.0, seconds);
            if (tokens[2] == "all") {
                const auto snapshots = backend_.activeVoiceSnapshots();
                if (snapshots.empty()) {
                    if (outMessage) *outMessage = std::string(kMsgStopNoSounds);
                    return false;
                }
                std::size_t count = 0;
                for (const auto& v : snapshots) {
                    if (backend_.setVoicePositionSec(v.handle, seconds)) ++count;
                }
                if (count > 0) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound seek: " << count << " voice(s)"
                           << " pos=" << seconds << "s";
                        *outMessage = ss.str();
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            bool isNumeric = !tokens[2].empty();
            for (unsigned char c : tokens[2]) {
                if (!std::isdigit(c)) {
                    isNumeric = false;
                    break;
                }
            }
            if (!isNumeric) {
                const std::size_t count = backend_.setStemPositionSec(tokens[2], seconds);
                if (count > 0) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound seek: " << count << " voice(s): "
                           << tokens[2] << " pos=" << seconds << "s";
                        *outMessage = ss.str();
                    }
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }
            unsigned long long parsed = 0;
            if (parseUnsignedToken(tokens[2], std::numeric_limits<VoiceHandle>::max(), parsed)) {
                const auto handle = static_cast<VoiceHandle>(parsed);
                if (backend_.setVoicePositionSec(handle, seconds)) {
                    if (outMessage) {
                        std::ostringstream ss;
                        ss << std::fixed << std::setprecision(2)
                           << "Sound seek: #" << tokens[2]
                           << " pos=" << backend_.voicePositionSec(handle)
                           << "/" << backend_.voiceDurationSec(handle) << "s";
                        *outMessage = ss.str();
                    }
                    return true;
                }
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "info") {
            if (tokens.size() != 3) {
                if (outMessage) {
                    *outMessage = "Usage: sound info <all|id|stem>";
                }
                return false;
            }
            auto formatSnapshot = [](const VoiceSnapshot& v) {
                std::ostringstream ss;
                ss << std::fixed << std::setprecision(2)
                   << "Sound #" << v.handle << " " << v.stem
                   << " vol=" << finiteOr(v.baseGain * v.gains.attenuation, 0.0f)
                   << " rate=" << finiteOr(v.playbackRate, 1.0f);
                if (v.sampleRate > 0 && v.totalFrames > 0) {
                    const double posSec =
                        finiteOrDouble(v.frameCursor / static_cast<double>(v.sampleRate), 0.0);
                    const double durSec = static_cast<double>(v.totalFrames) /
                                          static_cast<double>(v.sampleRate);
                    ss << " pos=" << posSec << "/" << durSec << "s";
                }
                if (v.positional) {
                    ss << " dist=" << finiteOr(v.gains.distance, 0.0f)
                       << " pan=" << finiteOr(v.gains.pan, 0.0f)
                       << " xyz=(" << finiteOr(v.position.x, 0.0f) << ","
                       << finiteOr(v.position.y, 0.0f)
                       << "," << finiteOr(v.position.z, 0.0f) << ")"
                       << " range=(" << finiteOr(v.minDistance, 0.0f) << ".."
                       << finiteOr(v.maxDistance, 0.0f)
                       << ",r=" << finiteOr(v.rolloffFactor, 1.0f) << ")";
                }
                if (v.loop) ss << " [loop]";
                if (v.paused) ss << " [paused]";
                if (v.fading) ss << " [fading]";
                return ss.str();
            };

            const auto snapshots = backend_.activeVoiceSnapshots();
            if (tokens[2] == "all") {
                if (snapshots.empty()) {
                    if (outMessage) {
                        *outMessage = std::string(kMsgStopNoSounds);
                    }
                    return false;
                }
                if (outMessage) {
                    std::ostringstream ss;
                    for (std::size_t i = 0; i < snapshots.size(); ++i) {
                        if (i > 0) ss << "\n";
                        ss << formatSnapshot(snapshots[i]);
                    }
                    *outMessage = ss.str();
                }
                return true;
            }

            bool isNumeric = !tokens[2].empty();
            for (unsigned char c : tokens[2]) {
                if (!std::isdigit(c)) {
                    isNumeric = false;
                    break;
                }
            }
            if (!isNumeric) {
                std::ostringstream ss;
                std::size_t matches = 0;
                for (const auto& v : snapshots) {
                    if (toLowerAscii(v.stem) == tokens[2]) {
                        if (matches > 0) ss << "\n";
                        ss << formatSnapshot(v);
                        ++matches;
                    }
                }
                if (matches > 0) {
                    if (outMessage) *outMessage = ss.str();
                    return true;
                }
                if (outMessage) {
                    *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
                }
                return false;
            }

            unsigned long long parsed = 0;
            if (parseUnsignedToken(tokens[2], std::numeric_limits<VoiceHandle>::max(), parsed)) {
                const auto handle = static_cast<VoiceHandle>(parsed);
                for (const auto& v : snapshots) {
                    if (v.handle == handle) {
                        if (outMessage) {
                            *outMessage = formatSnapshot(v);
                        }
                        return true;
                    }
                }
            }
            if (outMessage) {
                *outMessage = std::string(kMsgStopNotFoundPrefix) + std::string(tokens[2]);
            }
            return false;
        }
        if (tokens[1] == "mute") {
            if (tokens.size() != 2 && tokens.size() != 3) {
                if (outMessage) {
                    *outMessage = "Usage: sound mute [on|off|toggle]";
                }
                return false;
            }
            bool targetMuted = !backend_.isMuted();
            if (tokens.size() == 3) {
                if (tokens[2] == "toggle") {
                    targetMuted = !backend_.isMuted();
                } else if (!parseBoolToken(tokens[2], targetMuted)) {
                    if (outMessage) {
                        *outMessage = "Usage: sound mute [on|off|toggle]";
                    }
                    return false;
                }
            }
            backend_.setMuted(targetMuted);
            if (outMessage) {
                std::ostringstream ss;
                ss << std::fixed << std::setprecision(2)
                   << "Output mute " << (targetMuted ? "on" : "off")
                   << " (master=" << finiteOr(backend_.masterGain(), 0.0f) << ").";
                *outMessage = ss.str();
            }
            return true;
        }
        if (tokens[1] == "master") {
            if (tokens.size() != 2 && tokens.size() != 3) {
                if (outMessage) {
                    *outMessage = "Usage: sound master [gain>=0.0]";
                }
                return false;
            }
            if (tokens.size() == 3) {
                float gain = 0.0f;
                if (!parseFloatToken(tokens[2], gain) || !std::isfinite(gain) || gain < 0.0f) {
                    if (outMessage) {
                        *outMessage = "Usage: sound master [gain>=0.0]";
                    }
                    return false;
                }
                backend_.setMasterGain(gain);
            }
            if (outMessage) {
                std::ostringstream ss;
                ss << std::fixed << std::setprecision(2)
                   << "Master gain " << finiteOr(backend_.masterGain(), 0.0f)
                   << (backend_.isMuted() ? " [muted]." : ".");
                *outMessage = ss.str();
            }
            return true;
        }
        if (tokens[1] == "meter") {
            if (tokens.size() != 2 && tokens.size() != 3) {
                if (outMessage) {
                    *outMessage = "Usage: sound meter [reset]";
                }
                return false;
            }
            if (tokens.size() == 3) {
                if (tokens[2] != "reset") {
                    if (outMessage) {
                        *outMessage = "Usage: sound meter [reset]";
                    }
                    return false;
                }
                backend_.resetOutputMeter();
                if (outMessage) {
                    *outMessage = "Output meter reset.";
                }
                return true;
            }
            const OutputMeterSnapshot m = backend_.outputMeter();
            if (outMessage) {
                std::ostringstream ss;
                ss << std::fixed << std::setprecision(3)
                   << "Output meter peak=(" << finiteOr(m.peakLeft, 0.0f) << ","
                   << finiteOr(m.peakRight, 0.0f) << ")"
                   << " rms=(" << finiteOr(m.rmsLeft, 0.0f) << ","
                   << finiteOr(m.rmsRight, 0.0f) << ")"
                   << " frames=" << m.mixedFrames
                   << " clipped=" << m.clippedSamples;
                *outMessage = ss.str();
            }
            return true;
        }
        if (tokens[1] == "limiter") {
            if (tokens.size() != 2 && tokens.size() != 3) {
                if (outMessage) {
                    *outMessage = "Usage: sound limiter [hard|soft|clip|tanh|toggle]";
                }
                return false;
            }
            if (tokens.size() == 3) {
                const std::string_view arg = tokens[2];
                if (arg == "hard" || arg == "clip") {
                    backend_.setLimiterMode(OutputLimiterMode::HardClip);
                } else if (arg == "soft" || arg == "tanh") {
                    backend_.setLimiterMode(OutputLimiterMode::SoftClip);
                } else if (arg == "toggle") {
                    const auto next = (backend_.limiterMode() == OutputLimiterMode::SoftClip)
                                          ? OutputLimiterMode::HardClip
                                          : OutputLimiterMode::SoftClip;
                    backend_.setLimiterMode(next);
                } else {
                    if (outMessage) {
                        *outMessage = "Usage: sound limiter [hard|soft|clip|tanh|toggle]";
                    }
                    return false;
                }
            }
            if (outMessage) {
                *outMessage = std::string("Output limiter: ") +
                              outputLimiterModeName(backend_.limiterMode());
            }
            return true;
        }
        if (tokens[1] == "balance") {
            if (tokens.size() != 2 && tokens.size() != 3) {
                if (outMessage) {
                    *outMessage = "Usage: sound balance [center|-1.0..1.0]";
                }
                return false;
            }
            if (tokens.size() == 3) {
                if (tokens[2] == "center") {
                    backend_.setOutputBalance(0.0f);
                } else {
                    float bal = 0.0f;
                    if (!parseFloatToken(tokens[2], bal) || !std::isfinite(bal) ||
                        bal < -1.0f || bal > 1.0f) {
                        if (outMessage) {
                            *outMessage = "Usage: sound balance [center|-1.0..1.0]";
                        }
                        return false;
                    }
                    backend_.setOutputBalance(bal);
                }
            }
            if (outMessage) {
                std::ostringstream ss;
                ss << std::fixed << std::setprecision(2)
                   << "Output balance: " << finiteOr(backend_.outputBalance(), 0.0f);
                *outMessage = ss.str();
            }
            return true;
        }
        if (tokens[1] == "mono") {
            if (tokens.size() != 2 && tokens.size() != 3) {
                if (outMessage) {
                    *outMessage = "Usage: sound mono [on|off|toggle]";
                }
                return false;
            }
            if (tokens.size() == 3) {
                bool targetMono = backend_.isOutputMono();
                if (tokens[2] == "toggle") {
                    targetMono = !targetMono;
                } else if (!parseBoolToken(tokens[2], targetMono)) {
                    if (outMessage) {
                        *outMessage = "Usage: sound mono [on|off|toggle]";
                    }
                    return false;
                }
                backend_.setOutputMono(targetMono);
            }
            if (outMessage) {
                *outMessage = std::string("Output mono: ") +
                              (backend_.isOutputMono() ? "on" : "off");
            }
            return true;
        }
        if (tokens[1] == "atten") {
            if (tokens.size() != 2 && tokens.size() != 3) {
                if (outMessage) {
                    *outMessage = "Usage: sound atten [inverse|dino|toggle]";
                }
                return false;
            }
            if (tokens.size() == 3) {
                const std::string_view arg = tokens[2];
                if (arg == "inverse" || arg == "inv") {
                    setAttenuationModel(AttenuationModel::InverseClamped);
                } else if (arg == "dino" || arg == "linear" || arg == "mb") {
                    setAttenuationModel(AttenuationModel::DinoLinearMillibel);
                } else if (arg == "toggle") {
                    const auto next = (attenuationModel_ == AttenuationModel::DinoLinearMillibel)
                                          ? AttenuationModel::InverseClamped
                                          : AttenuationModel::DinoLinearMillibel;
                    setAttenuationModel(next);
                } else {
                    if (outMessage) {
                        *outMessage = "Usage: sound atten [inverse|dino|toggle]";
                    }
                    return false;
                }
            }
            if (outMessage) {
                *outMessage = std::string("Attenuation model: ") +
                              attenuationModelName(attenuationModel_);
            }
            return true;
        }
        if (tokens[1] == "cull3d") {
            if (tokens.size() != 2 && tokens.size() != 3) {
                if (outMessage) {
                    *outMessage = "Usage: sound cull3d [on|off|toggle]";
                }
                return false;
            }
            if (tokens.size() == 3) {
                bool targetCull = cull3DAt400_;
                if (tokens[2] == "toggle") {
                    targetCull = !targetCull;
                } else if (!parseBoolToken(tokens[2], targetCull)) {
                    if (outMessage) {
                        *outMessage = "Usage: sound cull3d [on|off|toggle]";
                    }
                    return false;
                }
                setCull3DAt400(targetCull);
            }
            if (outMessage) {
                *outMessage = std::string("3D cull at 400: ") +
                              (cull3DAt400_ ? "on" : "off");
            }
            return true;
        }
        if (tokens.size() >= 2 && tokens[1] == "play") {
            return parseAndPlay(2);
        }
        if (tokens.size() >= 3) {
            if (outMessage) {
                *outMessage = "Unknown sound subcommand: " + tokens[1] + " (try: sound help)";
            }
            return false;
        }
    }

    if (tokens[0] == "set" && tokens.size() == 1) {
        if (outMessage) {
            *outMessage = "Usage: set <sound|sound3d|snd_3denabled|snd_3dsoftware|snd_3dresolution|ambisounds|ambientanimals|interfacemusic|snd_music|bus|duck> <value>";
        }
        return false;
    }

    const std::size_t varIdx = (tokens[0] == "set" && tokens.size() >= 2) ? 1 : 0;
    if (varIdx < tokens.size()) {
        const std::string_view var = tokens[varIdx];
        const bool hasValue = (tokens.size() == varIdx + 2);
        const std::string_view valTok = hasValue ? std::string_view(tokens[varIdx + 1]) : std::string_view{};
        bool flag = false;

        if (var == "sound") {
            if (hasValue && parseBoolToken(valTok, flag)) {
                setSoundEnabled(flag);
                if (outMessage) {
                    *outMessage = std::string(flag ? kMsgSoundOn : kMsgSoundOff);
                }
                return true;
            }
            if (outMessage) {
                *outMessage = "Usage: sound <0|1|on|off>";
            }
            return false;
        }
        if (var == "sound3d" || var == "3dsound" || var == kCvarSnd3DEnabled) {
            if (hasValue && parseBoolToken(valTok, flag)) {
                setSound3DEnabled(flag);
                if (outMessage) {
                    *outMessage = std::string(flag ? kMsgSound3DOn : kMsgSound3DOff);
                }
                return true;
            }
            if (outMessage) {
                *outMessage = "Usage: " + std::string(var) + " <0|1|on|off>";
            }
            return false;
        }
        if (var == kCvarSnd3DSoftware) {
            if (hasValue && parseBoolToken(valTok, flag)) {
                setSound3DSoftware(flag);
                if (outMessage) {
                    *outMessage = flag ? "3D software mixing enabled." : "3D software mixing disabled.";
                }
                return true;
            }
            if (outMessage) {
                *outMessage = "Usage: " + std::string(kCvarSnd3DSoftware) + " <0|1|on|off>";
            }
            return false;
        }
        if (var == kCvarSnd3DResolution) {
            int parsed = 0;
            if (hasValue && parseIntToken(valTok, parsed)) {
                setSound3DResolution(parsed);
                if (outMessage) {
                    *outMessage = "snd_3dresolution = " + std::to_string(sound3DResolution_);
                }
                return true;
            }
            if (outMessage) {
                *outMessage = "Usage: " + std::string(kCvarSnd3DResolution) + " <int>";
            }
            return false;
        }
        if (var == kCmdAmbiSounds) {
            if (hasValue && parseBoolToken(valTok, flag)) {
                setAmbientSoundsEnabled(flag);
                if (outMessage) {
                    *outMessage = flag ? "Ambient sounds enabled." : "Ambient sounds disabled.";
                }
                return true;
            }
            if (outMessage) {
                *outMessage = "Usage: " + std::string(kCmdAmbiSounds) + " <0|1|on|off>";
            }
            return false;
        }
        if (var == kCvarAmbientAnimals || var == kCvarAmbientAnimalsAlias) {
            if (hasValue && parseBoolToken(valTok, flag)) {
                setAmbientAnimalsEnabled(flag);
                if (outMessage) {
                    *outMessage = std::string(flag ? kMsgAmbientAnimalsOn : kMsgAmbientAnimalsOff);
                }
                return true;
            }
            if (outMessage) {
                *outMessage = "Usage: " + std::string(var) + " <0|1|on|off>";
            }
            return false;
        }
    }

    return buses_.executeCommand(command, outMessage);
}

std::string SoundRuntime::formatSoundEmitters() const {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "SOUND SHOWEMITTER count=" << emitters_.size()
       << " active=" << stats_.activeEmitters;
    for (const auto& em : emitters_) {
        ss << "\n  id=" << em.id
           << " cue=" << em.cueOrStem
           << " pos=(" << finiteOr(em.params.position.x, 0.0f) << ","
           << finiteOr(em.params.position.y, 0.0f) << ","
           << finiteOr(em.params.position.z, 0.0f) << ")"
           << " dist=" << finiteOr(em.lastGains.distance, 0.0f)
           << " atten=" << finiteOr(em.lastGains.attenuation, 0.0f)
           << " pan=" << finiteOr(em.lastGains.pan, 0.0f)
           << " loop=" << (em.params.loop ? 1 : 0)
           << " active=" << (em.active ? 1 : 0)
           << " anim=" << (em.isAmbientAnimal ? 1 : 0)
           << " playing=" << (em.activeVoice != kInvalidVoice ? 1 : 0)
           << " plays=" << em.playCount;
    }
    return ss.str();
}

bool SoundRuntime::setWeather(std::string_view elementName, float elementCount) {
    if (!soundEnabled_ || !ambientSoundsEnabled_) {
        return false;
    }
    const bool ok = weather_.setActiveElement(
        backend_, bank_, elementName, elementCount, ambientGainScale());
    stats_.activeVoices = backend_.activeVoiceCount();
    return ok;
}

float SoundRuntime::updateWeatherIntensity(float elementCount,
                                           IAudioBackend* liveTarget) noexcept {
    if (weather_.loopVoice() != kInvalidVoice && !backend_.isPlaying(weather_.loopVoice())) {
        weather_.stopLoop(backend_);
        stats_.activeVoices = backend_.activeVoiceCount();
    }
    IAudioBackend& resolvedTarget = liveTarget ? *liveTarget : backend_;
    return weather_.updateElementCount(elementCount, &resolvedTarget, ambientGainScale());
}

void SoundRuntime::stopWeather() noexcept {
    weather_.stopLoop(backend_);
    stats_.activeVoices = backend_.activeVoiceCount();
}

CuePlayResult SoundRuntime::triggerThunder(float precipLevel,
                                           const SpatialSoundParams& params) {
    if (!soundEnabled_ || !ambientSoundsEnabled_) {
        return {};
    }
    CuePlayResult res = weather_.triggerThunder(
        backend_, bank_, precipLevel, listener_, scaleParams(params, AudioBus::Ambient));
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
    if (!soundEnabled_) {
        return {};
    }
    const SpatialSoundParams scaled = scaleParams(params);
    if (isCulledBy400(scaled)) {
        ++stats_.culledSounds;
        stats_.activeVoices = backend_.activeVoiceCount();
        return {};
    }
    CuePlayResult res = playDinoCue(
        backend_, bank_, cues_, dinoName, kind, listener_, scaled, fallbackVariantIndex);
    if (!res.ok() && (kind == DinoCueKind::Pain || kind == DinoCueKind::Death)) {
        // Evict a lower-priority voice if mixer is saturated so shot-hit dino pain/death reactions are never dropped.
        VoiceHandle victim = kInvalidVoice;
        for (auto it = recentNonWeaponVoices_.begin(); it != recentNonWeaponVoices_.end(); ) {
            if (!backend_.isPlaying(*it)) {
                it = recentNonWeaponVoices_.erase(it);
                continue;
            }
            victim = *it;
            recentNonWeaponVoices_.erase(it);
            break;
        }
        if (victim == kInvalidVoice) {
            for (auto& em : emitters_) {
                if (em.activeVoice != kInvalidVoice && backend_.isPlaying(em.activeVoice)) {
                    victim = em.activeVoice;
                    em.activeVoice = kInvalidVoice;
                    break;
                }
            }
        }
        if (victim != kInvalidVoice) {
            backend_.stop(victim);
            res = playDinoCue(
                backend_, bank_, cues_, dinoName, kind, listener_, scaled, fallbackVariantIndex);
        }
    }
    if (res.ok()) {
        ++stats_.playedDinoCues;
    }
    stats_.activeVoices = backend_.activeVoiceCount();
    return res;
}

CuePlayResult SoundRuntime::playProjectileImpactAt(std::string_view schemeName,
                                                   std::string_view material,
                                                   const SpatialSoundParams& params) {
    if (!soundEnabled_) {
        return {};
    }
    const SpatialSoundParams scaled = scaleParams(params);
    if (isCulledBy400(scaled)) {
        ++stats_.culledSounds;
        stats_.activeVoices = backend_.activeVoiceCount();
        return {};
    }
    CuePlayResult res = playProjectileImpact(
        backend_, bank_, cues_, schemeName, material, listener_, scaled);
    if (res.ok()) {
        ++stats_.playedProjectileImpacts;
    }
    stats_.activeVoices = backend_.activeVoiceCount();
    return res;
}

void SoundRuntime::scheduleDinoDeathDrop(std::string_view dinoName,
                                         const SpatialSoundParams& params,
                                         std::size_t fallbackVariantIndex) {
    if (!soundEnabled_) {
        return;
    }
    // Store unscaled params; SoundRuntime::update() applies live bus, ducking,
    // AreaLimitations, and 3D settings when the delayed sound actually fires.
    scheduler_.scheduleDinoDeathDrop(
        scriptConfig_, dinoName, params, fallbackVariantIndex);
    stats_.pendingScheduled = scheduler_.pendingCount();
}

std::vector<CuePlayResult> SoundRuntime::dispatchCallBox(pp::hud::CallBoxState& callBox) {
    return dispatchCallBoxEvents(callBox.drainAudioEvents());
}

std::vector<CuePlayResult> SoundRuntime::dispatchCallBoxEvents(
    const std::vector<pp::hud::CallBoxAudioEvent>& events) {
    if (events.empty() || !soundEnabled_) {
        return {};
    }
    const float gainScale = sfxGainScale();
    auto results = pp::audio::dispatchCallBoxEvents(
        backend_, bank_, cues_, events, listener_, callBoxLoopVoice_, gainScale);
    callBoxLoopEffectiveGain_ =
        (callBoxLoopVoice_ != kInvalidVoice) ? (kCallBoxLoopBaseGain * gainScale) : 0.0f;
    for (const auto& res : results) {
        if (res.ok()) {
            ++stats_.dispatchedCallBoxEvents;
        }
    }
    stats_.activeVoices = backend_.activeVoiceCount();
    return results;
}

void SoundRuntime::stopCallBoxLoop() noexcept {
    if (callBoxLoopVoice_ != kInvalidVoice) {
        backend_.stop(callBoxLoopVoice_);
        callBoxLoopVoice_ = kInvalidVoice;
        callBoxLoopEffectiveGain_ = 0.0f;
        stats_.activeVoices = backend_.activeVoiceCount();
    }
}

void SoundRuntime::stopWeaponLoop() noexcept {
    if (weaponLoop_.isActive()) {
        weaponLoop_.stop(backend_);
        stats_.activeVoices = backend_.activeVoiceCount();
    }
}

void SoundRuntime::reset() noexcept {
    hudDispatcher_.reset();
    scheduler_.clear();
    weather_.stopLoop(backend_);
    stopCallBoxLoop();
    weaponLoop_.stop(backend_);
    clearEmitters();
    backend_.stopAll();
    cues_.resetCursors();
    areaLimits_ = {};
    listener_ = {};
    buses_.reset();
    soundEnabled_ = true;
    sound3DEnabled_ = true;
    sound3DResolution_ = 1;
    sound3DSoftware_ = true;
    attenuationModel_ = AttenuationModel::InverseClamped;
    cull3DAt400_ = false;
    ambientSoundsEnabled_ = true;
    ambientAnimalsEnabled_ = true;
    stats_ = {};
}

} // namespace pp::audio
