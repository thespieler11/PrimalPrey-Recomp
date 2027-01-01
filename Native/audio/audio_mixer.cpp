#include "audio/audio_mixer.hpp"

#include "assets.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>

namespace pp::audio {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kHalfPi = 0.5f * kPi;

float clampf(float v, float lo, float hi) noexcept {
    if (!(v > lo)) return lo;
    if (v > hi) return hi;
    return v;
}

SpatialSoundParams sanitizeSpatialParams(SpatialSoundParams p) noexcept {
    if (!std::isfinite(p.position.x) || !std::isfinite(p.position.y) ||
        !std::isfinite(p.position.z)) {
        p.position = Vec3{};
    }
    p.minDistance = (std::isfinite(p.minDistance) && p.minDistance >= 0.0f)
                        ? p.minDistance
                        : kSoundDistanceEpsilon001;
    p.maxDistance = (std::isfinite(p.maxDistance) && p.maxDistance >= p.minDistance)
                        ? p.maxDistance
                        : p.minDistance;
    p.rolloffFactor = (std::isfinite(p.rolloffFactor) && p.rolloffFactor >= 0.0f)
                          ? p.rolloffFactor
                          : 0.0f;
    p.baseGain = std::isfinite(p.baseGain) ? clampf(p.baseGain, 0.0f, 4.0f) : 0.0f;
    p.playbackRate = std::isfinite(p.playbackRate)
                         ? clampf(p.playbackRate, kMinPlaybackRate, kMaxPlaybackRate)
                         : 1.0f;
    return p;
}

bool contains(std::string_view haystack, std::string_view needle) noexcept {
    return haystack.find(needle) != std::string_view::npos;
}

} // namespace

float millibelsToLinear(std::int32_t millibels) noexcept {
    if (millibels <= kMinMillibels) return 0.0f;
    if (millibels >= kMaxMillibels) return 1.0f;
    return std::pow(10.0f, static_cast<float>(millibels) / 2000.0f);
}

std::int32_t linearToMillibels(float gain) noexcept {
    if (!(gain > 0.0f)) return kMinMillibels;
    if (gain >= 1.0f) return kMaxMillibels;
    const float mb = 2000.0f * std::log10(gain);
    const std::int32_t rounded = static_cast<std::int32_t>(std::lround(mb));
    return std::clamp(rounded, kMinMillibels, kMaxMillibels);
}

std::int32_t computeDinoSoundMillibels(float distance,
                                       float minDistance,
                                       float maxDistance) noexcept {
    // Disassembly parity: 0x004C009A..0x004C0144
    if (!std::isfinite(distance) || !std::isfinite(minDistance) || !std::isfinite(maxDistance) ||
        distance > maxDistance) {
        return kMinMillibels; // -10000 (0xFFFFD8F0 @ 0x004C013C)
    }
    if (distance <= minDistance || maxDistance <= minDistance) {
        return kMaxMillibels; // 0 (@ 0x004C00FD)
    }
    // Use double intermediates so maxDistance - minDistance and distance - minDistance
    // cannot overflow when extreme finite float values are supplied.
    const double range = static_cast<double>(maxDistance) - static_cast<double>(minDistance);
    const double num = static_cast<double>(distance) - static_cast<double>(minDistance);
    if (!std::isfinite(range) || range <= 0.0 || !std::isfinite(num)) {
        return kMaxMillibels;
    }
    const double t = num / range;
    const float factor =
        static_cast<float>(1.0 - (t * static_cast<double>(kSoundAttenuationHalfSlope)));
    if (!std::isfinite(factor)) {
        return kMinMillibels;
    }
    // Original binary uses _ftol (truncate toward zero) on 10000.0f * factor, then subtracts 10000.
    const std::int32_t mb = static_cast<std::int32_t>(kSoundMaxDistance10000 * factor) - 10000;
    return std::clamp(mb, kMinMillibels, kMaxMillibels);
}

bool shouldCull3DSoundAtDistance(float distance) noexcept {
    // Disassembly parity: 0x004C5A0C (fcomp 400.0f; test ah, 0x41; jne keep)
    if (!std::isfinite(distance)) {
        return true;
    }
    return distance >= kSoundCreate3DBufferRange400;
}

const char* audioCueCategoryName(AudioCueCategory category) noexcept {
    switch (category) {
    case AudioCueCategory::WeaponFire:     return "weapon_fire";
    case AudioCueCategory::WeaponReload:   return "weapon_reload";
    case AudioCueCategory::WeaponNoAmmo:   return "weapon_no_ammo";
    case AudioCueCategory::FootstepDirt:   return "footstep_dirt";
    case AudioCueCategory::FootstepWater:  return "footstep_water";
    case AudioCueCategory::DinoVocal:      return "dino_vocal";
    case AudioCueCategory::DinoPain:       return "dino_pain";
    case AudioCueCategory::DinoDeath:      return "dino_death";
    case AudioCueCategory::PlayerPain:     return "player_pain";
    case AudioCueCategory::PlayerDeath:    return "player_death";
    case AudioCueCategory::AmbientLoop:    return "ambient_loop";
    case AudioCueCategory::WeatherThunder: return "weather_thunder";
    case AudioCueCategory::UiClick:        return "ui_click";
    case AudioCueCategory::Unknown:
    default:                               return "unknown";
    }
}

const char* outputLimiterModeName(OutputLimiterMode mode) noexcept {
    switch (mode) {
    case OutputLimiterMode::SoftClip: return "soft";
    case OutputLimiterMode::HardClip:
    default:                          return "hard";
    }
}

const char* attenuationModelName(AttenuationModel model) noexcept {
    switch (model) {
    case AttenuationModel::DinoLinearMillibel: return "dino";
    case AttenuationModel::InverseClamped:
    default:                                   return "inverse";
    }
}

AudioCueCategory classifyWavStem(std::string_view wavName) {
    const std::string s = normalizeWavStem(wavName);
    if (s.empty()) return AudioCueCategory::Unknown;

    if (contains(s, "footstep")) {
        return (contains(s, "water") || contains(s, "splash"))
                   ? AudioCueCategory::FootstepWater
                   : AudioCueCategory::FootstepDirt;
    }
    if (contains(s, "thunder")) {
        return AudioCueCategory::WeatherThunder;
    }
    if (contains(s, "noammo") || contains(s, "no-ammo") || contains(s, "no_ammo") ||
        contains(s, "empty") || contains(s, "dryfire") ||
        contains(s, "dry-fire") || contains(s, "dry_fire") ||
        ((contains(s, "ws-") || contains(s, "wp-") || contains(s, "weapon")) &&
         contains(s, "dry"))) {
        return AudioCueCategory::WeaponNoAmmo;
    }
    if (contains(s, "reload") || contains(s, "cock") || contains(s, "pump") ||
        ((contains(s, "ws-") || contains(s, "wp-") || contains(s, "weapon")) &&
         (contains(s, "load") || contains(s, "powerup")))) {
        return AudioCueCategory::WeaponReload;
    }
    if ((contains(s, "ws-") || contains(s, "wp-") || contains(s, "weapon")) &&
        contains(s, "beep")) {
        return AudioCueCategory::UiClick;
    }
    if ((contains(s, "ws-") || contains(s, "wp-") || contains(s, "weapon")) &&
        contains(s, "loop")) {
        return AudioCueCategory::AmbientLoop;
    }
    if (contains(s, "ws-") || contains(s, "wp-") || contains(s, "weapon") ||
        contains(s, "fire") || contains(s, "shot") || contains(s, "gun") ||
        contains(s, "rifle") || contains(s, "laser") || contains(s, "rail")) {
        return AudioCueCategory::WeaponFire;
    }
    if (contains(s, "player-pain") || contains(s, "player_pain") ||
        contains(s, "player pain") || contains(s, "player-hurt") ||
        contains(s, "player_hurt") || contains(s, "player hurt") ||
        contains(s, "bone crunch") || contains(s, "bone_crunch") ||
        contains(s, "bone-crunch")) {
        return AudioCueCategory::PlayerPain;
    }
    if (contains(s, "player-death") || contains(s, "player_death") ||
        contains(s, "player death")) {
        return AudioCueCategory::PlayerDeath;
    }
    if (contains(s, "death") || contains(s, "die") || contains(s, "fall")) {
        return AudioCueCategory::DinoDeath;
    }
    if (contains(s, "pain") || contains(s, "hurt") || contains(s, "hit")) {
        return AudioCueCategory::DinoPain;
    }
    if (contains(s, "callbox")) {
        if (contains(s, "loop")) {
            return AudioCueCategory::AmbientLoop;
        }
        if (contains(s, "roar") || contains(s, "bark") || contains(s, "growl") ||
            contains(s, "screech") || contains(s, "hiss") || contains(s, "snarl") ||
            contains(s, "grunt") || contains(s, "vocal")) {
            return AudioCueCategory::DinoVocal;
        }
        return AudioCueCategory::UiClick;
    }
    if (contains(s, "bird")) {
        return AudioCueCategory::AmbientLoop;
    }
    if (contains(s, "roar") || contains(s, "bark") || contains(s, "call") ||
        contains(s, "growl") || contains(s, "screech") || contains(s, "hiss") ||
        contains(s, "snarl") || contains(s, "grunt") || contains(s, "vocal") ||
        contains(s, "smalldino") || contains(s, "dyno")) {
        return AudioCueCategory::DinoVocal;
    }
    if (contains(s, "rain") || contains(s, "wind") || contains(s, "ambient") ||
        contains(s, "an-") || contains(s, "am-") || contains(s, "anphibian") ||
        contains(s, "cricket") || contains(s, "insect") ||
        contains(s, "water") || contains(s, "loop") || contains(s, "frogs") ||
        contains(s, "jungle-animal") || contains(s, "lava") ||
        contains(s, "swamp") || contains(s, "vortex") ||
        contains(s, "quicksand")) {
        return AudioCueCategory::AmbientLoop;
    }
    if (contains(s, "click") || contains(s, "menu") || contains(s, "button") ||
        contains(s, "ui-") || contains(s, "mouseover") ||
        contains(s, "transition-") || contains(s, "tsu-")) {
        return AudioCueCategory::UiClick;
    }
    return AudioCueCategory::Unknown;
}

SpatialGainResult computeSpatialGains(const ListenerState& listener,
                                      const SpatialSoundParams& params) noexcept {
    SpatialGainResult out{};
    const float clampedBase = clampf(params.baseGain, 0.0f, 4.0f);

    if (!params.positional) {
        out.distance = 0.0f;
        out.attenuation = 1.0f;
        out.pan = 0.0f;
        out.leftGain = clampedBase;
        out.rightGain = clampedBase;
        return out;
    }

    const double dx = static_cast<double>(params.position.x) -
                      static_cast<double>(listener.position.x);
    const double dy = static_cast<double>(params.position.y) -
                      static_cast<double>(listener.position.y);
    const double dz = static_cast<double>(params.position.z) -
                      static_cast<double>(listener.position.z);
    const double distD = std::hypot(dx, dy, dz);
    if (!std::isfinite(distD)) {
        out.distance = 0.0f;
        out.attenuation = 0.0f;
        out.pan = 0.0f;
        out.leftGain = 0.0f;
        out.rightGain = 0.0f;
        return out;
    }
    const double maxFloat = static_cast<double>(std::numeric_limits<float>::max());
    const float dist = static_cast<float>(std::min(distD, maxFloat));
    out.distance = dist;

    const double minD = (std::isfinite(params.minDistance) &&
                         params.minDistance > kSoundDistanceEpsilon001)
                            ? static_cast<double>(params.minDistance)
                            : static_cast<double>(kSoundDistanceEpsilon001);
    const double maxD = (std::isfinite(params.maxDistance) &&
                         static_cast<double>(params.maxDistance) > minD)
                            ? static_cast<double>(params.maxDistance)
                            : minD;
    const double rolloff = (std::isfinite(params.rolloffFactor) && params.rolloffFactor >= 0.0f)
                               ? static_cast<double>(params.rolloffFactor)
                               : 0.0;

    float atten = 1.0f;
    if (params.attenuationModel == AttenuationModel::DinoLinearMillibel) {
        const std::int32_t mb =
            computeDinoSoundMillibels(dist, static_cast<float>(minD), static_cast<float>(maxD));
        atten = clampf(millibelsToLinear(mb), 0.0f, 1.0f);
    } else if (distD >= maxD) {
        atten = 0.0f;
    } else if (distD > minD) {
        // Inverse-distance clamped rolloff faded smoothly to 0 at maxDistance.
        // DirectSound3D inverse-distance-clamped rolloff (SSoundEmitterInfo::Init 0x00593690: min=5m, max=200m, rolloff=1.0).
        const double overMin = distD - minD;
        const double denom = minD + rolloff * overMin;
        const double inv = (denom > 0.0 && std::isfinite(denom)) ? (minD / denom) : 0.0;
        const double window = 1.0 - overMin / (maxD - minD);
        atten = clampf(static_cast<float>(inv * window), 0.0f, 1.0f);
    }
    out.attenuation = atten;

    float pan = 0.0f;
    if (distD > 1e-4) {
        const double rx = static_cast<double>(listener.right.x);
        const double ry = static_cast<double>(listener.right.y);
        const double rz = static_cast<double>(listener.right.z);
        const double rightLen = std::hypot(rx, ry, rz);
        if (std::isfinite(rightLen) && rightLen > 1e-4) {
            const double dot = (dx / distD) * (rx / rightLen) +
                               (dy / distD) * (ry / rightLen) +
                               (dz / distD) * (rz / rightLen);
            if (std::isfinite(dot)) {
                pan = clampf(static_cast<float>(dot), -1.0f, 1.0f);
            }
        }
    }
    out.pan = pan;

    // Constant-power stereo pan law: angle in [0, pi/2].
    const float angle = (pan + 1.0f) * 0.5f * kHalfPi;
    const float gain = clampedBase * atten;
    out.leftGain = gain * std::cos(angle);
    out.rightGain = gain * std::sin(angle);
    return out;
}

bool AudioBank::loadDirectory(const std::filesystem::path& dir,
                              std::vector<std::string>* errors) {
    clips_.clear();
    byStem_.clear();
    byCategory_.clear();
    stats_ = AudioBankStats{};

    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        if (errors) errors->push_back("not a directory: " + dir.string());
        return false;
    }

    std::vector<std::filesystem::path> wavPaths;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        std::error_code entryEc;
        if (!entry.is_regular_file(entryEc) || entryEc) continue;
        if (entry.is_symlink(entryEc) || entryEc) continue;
        const std::string ext = normalizeAsciiLower(entry.path().extension().string());
        if (ext == ".wav") {
            wavPaths.push_back(entry.path());
        }
    }
    std::sort(wavPaths.begin(), wavPaths.end());

    for (const auto& path : wavPaths) {
        try {
            Reader reader(path);
            Wave wave(reader);
            DecodedWave decoded = decodeWave(wave, reader);

            AudioClip clip;
            clip.basename = path.filename().string();
            clip.stem = normalizeWavStem(clip.basename);
            clip.formatTag = wave.formatTag;
            clip.channels = wave.channels;
            clip.sampleRate = decoded.sampleRate;
            clip.decodedFrames = static_cast<std::uint64_t>(decoded.samples.size());
            clip.trimmedFrames = wave.excessFrames;
            clip.category = classifyWavStem(clip.basename);
            clip.pcm = std::move(decoded.samples);

            if (wave.isAdpcm()) ++stats_.adpcmCount;
            if (wave.isPcm()) ++stats_.pcmCount;
            stats_.totalDecodedFrames += clip.decodedFrames;
            stats_.totalTrimmedFrames += clip.trimmedFrames;
            clips_.push_back(std::move(clip));
        } catch (const std::exception& ex) {
            ++stats_.failedCount;
            if (errors) {
                std::ostringstream oss;
                oss << path.filename().string() << ": " << ex.what();
                errors->push_back(oss.str());
            }
        }
    }

    rebuildIndices();
    stats_.fileCount = clips_.size();
    return stats_.failedCount == 0;
}

void AudioBank::addClip(AudioClip clip) {
    if (clip.stem.empty() && !clip.basename.empty()) {
        clip.stem = normalizeWavStem(clip.basename);
    } else {
        clip.stem = normalizeWavStem(clip.stem);
    }
    if (clip.category == AudioCueCategory::Unknown && !clip.stem.empty()) {
        clip.category = classifyWavStem(clip.stem);
    }
    if (clip.decodedFrames == 0) {
        clip.decodedFrames = static_cast<std::uint64_t>(clip.pcm.size());
    }
    if (clip.formatTag == kWaveFormatAdpcm) ++stats_.adpcmCount;
    if (clip.formatTag == kWaveFormatPcm) ++stats_.pcmCount;
    stats_.totalDecodedFrames += clip.decodedFrames;
    stats_.totalTrimmedFrames += clip.trimmedFrames;

    clips_.push_back(std::move(clip));
    rebuildIndices();
    stats_.fileCount = clips_.size();
}

void AudioBank::rebuildIndices() {
    byStem_.clear();
    byCategory_.clear();
    stats_.byCategory.clear();
    for (std::size_t i = 0; i < clips_.size(); ++i) {
        const AudioClip& c = clips_[i];
        if (!c.stem.empty()) {
            byStem_.emplace(c.stem, i);
        }
        byCategory_[c.category].push_back(i);
        ++stats_.byCategory[c.category];
    }
}

const AudioClip* AudioBank::findClip(std::string_view nameOrStem) const {
    const std::string key = normalizeWavStem(nameOrStem);
    auto it = byStem_.find(key);
    if (it == byStem_.end()) return nullptr;
    return &clips_[it->second];
}

const AudioClip* AudioBank::pickVariant(AudioCueCategory category,
                                        std::size_t index) const {
    auto it = byCategory_.find(category);
    if (it == byCategory_.end() || it->second.empty()) return nullptr;
    const std::size_t slot = it->second[index % it->second.size()];
    return &clips_[slot];
}

std::uint64_t AudioBank::totalPcmBytes() const noexcept {
    std::uint64_t bytes = 0;
    for (const auto& clip : clips_) {
        bytes += static_cast<std::uint64_t>(clip.pcm.size()) * sizeof(std::int16_t);
    }
    return bytes;
}

void AudioCueTable::bind(std::string_view cueId, std::string_view wavStem) {
    if (cueId.empty() || wavStem.empty()) return;
    const std::string key = normalizeAsciiLower(cueId);
    const std::string stem = normalizeWavStem(wavStem);
    cues_[key].push_back(stem);
}

void AudioCueTable::populateDefaultsFromBank(const AudioBank& bank) {
    for (const auto& clip : bank.clips()) {
        if (clip.category == AudioCueCategory::Unknown) continue;
        bind(audioCueCategoryName(clip.category), clip.stem);
    }
}

const std::vector<std::string>* AudioCueTable::lookup(std::string_view cueId) const {
    auto it = cues_.find(normalizeAsciiLower(cueId));
    if (it == cues_.end()) return nullptr;
    return &it->second;
}

std::optional<std::string> AudioCueTable::nextVariant(std::string_view cueId) {
    const std::string key = normalizeAsciiLower(cueId);
    auto it = cues_.find(key);
    if (it == cues_.end() || it->second.empty()) return std::nullopt;
    std::size_t& cursor = cursors_[key];
    const std::string& chosen = it->second[cursor % it->second.size()];
    cursor = (cursor + 1) % it->second.size();
    return chosen;
}

bool AudioCueTable::containsStem(std::string_view wavStem) const {
    const std::string target = normalizeWavStem(wavStem);
    if (target.empty()) return false;
    for (const auto& [cueId, stems] : cues_) {
        (void)cueId;
        for (const auto& stem : stems) {
            if (stem == target) return true;
        }
    }
    return false;
}

CueCoverageReport auditBankCueCoverage(const AudioBank& bank,
                                       const AudioCueTable& cues) {
    CueCoverageReport report{};
    std::vector<std::string> bankStems;
    bankStems.reserve(bank.clips().size());
    for (const auto& clip : bank.clips()) {
        if (!clip.stem.empty()) {
            bankStems.push_back(clip.stem);
        }
    }
    std::sort(bankStems.begin(), bankStems.end());
    bankStems.erase(std::unique(bankStems.begin(), bankStems.end()), bankStems.end());

    std::vector<std::string> cueStems;
    for (const auto& [cueId, stems] : cues.entries()) {
        (void)cueId;
        for (const auto& stem : stems) {
            if (!stem.empty()) {
                cueStems.push_back(normalizeWavStem(stem));
            }
        }
    }
    std::sort(cueStems.begin(), cueStems.end());
    cueStems.erase(std::unique(cueStems.begin(), cueStems.end()), cueStems.end());

    report.totalClips = bankStems.size();
    for (const auto& stem : bankStems) {
        if (std::binary_search(cueStems.begin(), cueStems.end(), stem)) {
            ++report.boundClips;
        } else {
            report.unboundStems.push_back(stem);
        }
    }
    for (const auto& stem : cueStems) {
        if (!std::binary_search(bankStems.begin(), bankStems.end(), stem)) {
            report.missingCueStems.push_back(stem);
        }
    }
    return report;
}

SoftwareAudioMixer::SoftwareAudioMixer(std::uint32_t outputSampleRate) noexcept
    : outputSampleRate_(outputSampleRate > 0 ? outputSampleRate : 44100) {}

VoiceHandle SoftwareAudioMixer::play(const AudioClip& clip,
                                     const SpatialSoundParams& params) {
    if (clip.pcm.empty() || clip.sampleRate == 0) return kInvalidVoice;

    std::size_t slotIndex = kMaxVoices;
    for (std::size_t i = 0; i < kMaxVoices; ++i) {
        if (!voices_[i].active) {
            slotIndex = i;
            break;
        }
    }
    if (slotIndex == kMaxVoices) return kInvalidVoice;

    Voice& v = voices_[slotIndex];
    v = Voice{};
    v.active = true;
    v.paused = false;
    v.handle = nextHandle_++;
    if (nextHandle_ == kInvalidVoice) nextHandle_ = 1;
    v.clip = &clip;
    v.params = sanitizeSpatialParams(params);
    v.frameCursor = 0.0;
    v.cachedGains = computeSpatialGains(listener_, v.params);
    return v.handle;
}

void SoftwareAudioMixer::stop(VoiceHandle handle) {
    if (handle == kInvalidVoice) return;
    for (auto& v : voices_) {
        if (v.active && v.handle == handle) {
            v = Voice{};
            return;
        }
    }
}

void SoftwareAudioMixer::stopAll() {
    for (auto& v : voices_) {
        v = Voice{};
    }
}

bool SoftwareAudioMixer::isPlaying(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return false;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) return true;
    }
    return false;
}

std::size_t SoftwareAudioMixer::activeVoiceCount() const noexcept {
    std::size_t count = 0;
    for (const auto& v : voices_) {
        if (v.active) ++count;
    }
    return count;
}

void SoftwareAudioMixer::setListener(const ListenerState& listener) noexcept {
    listener_ = listener;
    refreshAllGains();
}

void SoftwareAudioMixer::setMasterGain(float gain) noexcept {
    if (!std::isfinite(gain)) return;
    masterGain_ = clampf(gain, 0.0f, 4.0f);
}

void SoftwareAudioMixer::setOutputBalance(float balance) noexcept {
    if (!std::isfinite(balance)) return;
    outputBalance_ = clampf(balance, -1.0f, 1.0f);
}

bool SoftwareAudioMixer::updateVoiceParams(VoiceHandle handle,
                                           const SpatialSoundParams& params) noexcept {
    if (handle == kInvalidVoice) return false;
    for (auto& v : voices_) {
        if (v.active && v.handle == handle) {
            v.fadeActive = false;
            v.fadeStopAtEnd = false;
            v.params = sanitizeSpatialParams(params);
            v.cachedGains = computeSpatialGains(listener_, v.params);
            return true;
        }
    }
    return false;
}

bool SoftwareAudioMixer::setVoicePaused(VoiceHandle handle, bool paused) noexcept {
    if (handle == kInvalidVoice) return false;
    for (auto& v : voices_) {
        if (v.active && v.handle == handle) {
            v.paused = paused;
            return true;
        }
    }
    return false;
}

bool SoftwareAudioMixer::isVoicePaused(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return false;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) {
            return v.paused;
        }
    }
    return false;
}

bool SoftwareAudioMixer::setVoicePlaybackRate(VoiceHandle handle, float rate) noexcept {
    if (handle == kInvalidVoice || !std::isfinite(rate)) return false;
    for (auto& v : voices_) {
        if (v.active && v.handle == handle) {
            v.params.playbackRate = clampf(rate, kMinPlaybackRate, kMaxPlaybackRate);
            return true;
        }
    }
    return false;
}

float SoftwareAudioMixer::voicePlaybackRate(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return 0.0f;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) {
            return v.params.playbackRate;
        }
    }
    return 0.0f;
}

bool SoftwareAudioMixer::setVoiceGain(VoiceHandle handle, float gain) noexcept {
    if (handle == kInvalidVoice || !std::isfinite(gain)) return false;
    for (auto& v : voices_) {
        if (v.active && v.handle == handle) {
            v.fadeActive = false;
            v.fadeStopAtEnd = false;
            v.params.baseGain = clampf(gain, 0.0f, 2.0f);
            v.cachedGains = computeSpatialGains(listener_, v.params);
            return true;
        }
    }
    return false;
}

float SoftwareAudioMixer::voiceGain(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return 0.0f;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) {
            return v.params.baseGain;
        }
    }
    return 0.0f;
}

bool SoftwareAudioMixer::fadeVoiceGain(VoiceHandle handle,
                                       float targetGain,
                                       double durationSec,
                                       bool stopAtEnd) noexcept {
    if (handle == kInvalidVoice || !std::isfinite(targetGain) ||
        !std::isfinite(durationSec) || durationSec < 0.0) {
        return false;
    }
    const float clampedTarget = clampf(targetGain, 0.0f, 2.0f);
    for (auto& v : voices_) {
        if (v.active && v.handle == handle) {
            if (durationSec == 0.0) {
                v.fadeActive = false;
                v.fadeStopAtEnd = false;
                if (stopAtEnd) {
                    v = Voice{};
                } else {
                    v.params.baseGain = clampedTarget;
                    v.cachedGains = computeSpatialGains(listener_, v.params);
                }
                return true;
            }
            v.fadeActive = true;
            v.fadeStopAtEnd = stopAtEnd;
            v.fadeStartGain = v.params.baseGain;
            v.fadeTargetGain = clampedTarget;
            v.fadeElapsedSec = 0.0;
            v.fadeDurationSec = durationSec;
            return true;
        }
    }
    return false;
}

bool SoftwareAudioMixer::isVoiceFading(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return false;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) {
            return v.fadeActive;
        }
    }
    return false;
}

bool SoftwareAudioMixer::setVoiceLoop(VoiceHandle handle, bool loop) noexcept {
    if (handle == kInvalidVoice) return false;
    for (auto& v : voices_) {
        if (v.active && v.handle == handle) {
            v.params.loop = loop;
            return true;
        }
    }
    return false;
}

bool SoftwareAudioMixer::isVoiceLooping(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return false;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) {
            return v.params.loop;
        }
    }
    return false;
}

bool SoftwareAudioMixer::setVoicePosition(VoiceHandle handle,
                                          const Vec3& position) noexcept {
    if (handle == kInvalidVoice || !std::isfinite(position.x) ||
        !std::isfinite(position.y) || !std::isfinite(position.z)) {
        return false;
    }
    for (auto& v : voices_) {
        if (v.active && v.handle == handle) {
            v.params.position = position;
            v.cachedGains = computeSpatialGains(listener_, v.params);
            return true;
        }
    }
    return false;
}

Vec3 SoftwareAudioMixer::voicePosition(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return Vec3{};
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) {
            return v.params.position;
        }
    }
    return Vec3{};
}

bool SoftwareAudioMixer::setVoicePositional(VoiceHandle handle,
                                            bool positional) noexcept {
    if (handle == kInvalidVoice) return false;
    for (auto& v : voices_) {
        if (v.active && v.handle == handle) {
            v.params.positional = positional;
            v.cachedGains = computeSpatialGains(listener_, v.params);
            return true;
        }
    }
    return false;
}

bool SoftwareAudioMixer::isVoicePositional(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return false;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) {
            return v.params.positional;
        }
    }
    return false;
}

std::size_t SoftwareAudioMixer::stopStem(std::string_view stem) {
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    std::size_t stopped = 0;
    for (auto& v : voices_) {
        if (v.active && v.clip && normalizeWavStem(v.clip->stem) == target) {
            v = Voice{};
            ++stopped;
        }
    }
    return stopped;
}

std::size_t SoftwareAudioMixer::setStemPaused(std::string_view stem, bool paused) {
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active && v.clip && normalizeWavStem(v.clip->stem) == target) {
            v.paused = paused;
            ++updated;
        }
    }
    return updated;
}

std::size_t SoftwareAudioMixer::setAllVoicesPaused(bool paused) {
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active) {
            v.paused = paused;
            ++updated;
        }
    }
    return updated;
}

std::size_t SoftwareAudioMixer::activeStemCount(std::string_view stem) const {
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    std::size_t count = 0;
    for (const auto& v : voices_) {
        if (v.active && v.clip && normalizeWavStem(v.clip->stem) == target) {
            ++count;
        }
    }
    return count;
}

std::size_t SoftwareAudioMixer::setStemGain(std::string_view stem, float gain) {
    if (!std::isfinite(gain)) return 0;
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    const float clampedGain = clampf(gain, 0.0f, 2.0f);
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active && v.clip && normalizeWavStem(v.clip->stem) == target) {
            v.fadeActive = false;
            v.fadeStopAtEnd = false;
            v.params.baseGain = clampedGain;
            v.cachedGains = computeSpatialGains(listener_, v.params);
            ++updated;
        }
    }
    return updated;
}

std::size_t SoftwareAudioMixer::setStemPlaybackRate(std::string_view stem, float rate) {
    if (!std::isfinite(rate)) return 0;
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    const float clampedRate = clampf(rate, kMinPlaybackRate, kMaxPlaybackRate);
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active && v.clip && normalizeWavStem(v.clip->stem) == target) {
            v.params.playbackRate = clampedRate;
            ++updated;
        }
    }
    return updated;
}

std::size_t SoftwareAudioMixer::setStemLoop(std::string_view stem, bool loop) {
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active && v.clip && normalizeWavStem(v.clip->stem) == target) {
            v.params.loop = loop;
            ++updated;
        }
    }
    return updated;
}

std::size_t SoftwareAudioMixer::setStemPositional(std::string_view stem, bool positional) {
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active && v.clip && normalizeWavStem(v.clip->stem) == target) {
            v.params.positional = positional;
            v.cachedGains = computeSpatialGains(listener_, v.params);
            ++updated;
        }
    }
    return updated;
}

std::size_t SoftwareAudioMixer::setStemRange(std::string_view stem,
                                             float minDistance,
                                             float maxDistance,
                                             float rolloffFactor) {
    if (!std::isfinite(minDistance) || !std::isfinite(maxDistance) ||
        !std::isfinite(rolloffFactor) ||
        minDistance < 0.0f || maxDistance <= minDistance ||
        rolloffFactor < 0.0f) {
        return 0;
    }
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active && v.clip && normalizeWavStem(v.clip->stem) == target) {
            v.params.minDistance = minDistance;
            v.params.maxDistance = maxDistance;
            v.params.rolloffFactor = rolloffFactor;
            v.cachedGains = computeSpatialGains(listener_, v.params);
            ++updated;
        }
    }
    return updated;
}

std::size_t SoftwareAudioMixer::setStemPosition(std::string_view stem,
                                                const Vec3& position) {
    if (!std::isfinite(position.x) ||
        !std::isfinite(position.y) || !std::isfinite(position.z)) {
        return 0;
    }
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active && v.clip && normalizeWavStem(v.clip->stem) == target) {
            v.params.position = position;
            v.cachedGains = computeSpatialGains(listener_, v.params);
            ++updated;
        }
    }
    return updated;
}

std::size_t SoftwareAudioMixer::setStemPositionSec(std::string_view stem,
                                                   double seconds) {
    if (!std::isfinite(seconds)) {
        return 0;
    }
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active && v.clip && v.clip->sampleRate > 0 &&
            normalizeWavStem(v.clip->stem) == target) {
            const std::size_t srcLen = v.clip->pcm.size();
            if (srcLen == 0) {
                v.frameCursor = 0.0;
            } else {
                const double sr = static_cast<double>(v.clip->sampleRate);
                const double lenD = static_cast<double>(srcLen);
                double cursor = (seconds <= 0.0) ? 0.0 : seconds * sr;
                if (v.params.loop) {
                    cursor = std::isfinite(cursor) ? std::fmod(cursor, lenD) : 0.0;
                    if (!std::isfinite(cursor) || cursor < 0.0) cursor = 0.0;
                } else {
                    const double maxFrame = static_cast<double>(srcLen - 1);
                    if (!std::isfinite(cursor) || cursor > maxFrame) cursor = maxFrame;
                }
                v.frameCursor = cursor;
            }
            ++updated;
        }
    }
    return updated;
}

std::size_t SoftwareAudioMixer::fadeStem(std::string_view stem,
                                         float targetGain,
                                         double durationSec,
                                         bool stopAtEnd) {
    if (!std::isfinite(targetGain) ||
        !std::isfinite(durationSec) || durationSec < 0.0) {
        return 0;
    }
    const std::string target = normalizeWavStem(stem);
    if (target.empty()) return 0;
    const float clampedTarget = clampf(targetGain, 0.0f, 2.0f);
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active && v.clip && normalizeWavStem(v.clip->stem) == target) {
            if (durationSec == 0.0) {
                v.fadeActive = false;
                v.fadeStopAtEnd = false;
                if (stopAtEnd) {
                    v = Voice{};
                } else {
                    v.params.baseGain = clampedTarget;
                    v.cachedGains = computeSpatialGains(listener_, v.params);
                }
            } else {
                v.fadeActive = true;
                v.fadeStopAtEnd = stopAtEnd;
                v.fadeStartGain = v.params.baseGain;
                v.fadeTargetGain = clampedTarget;
                v.fadeElapsedSec = 0.0;
                v.fadeDurationSec = durationSec;
            }
            ++updated;
        }
    }
    return updated;
}

std::size_t SoftwareAudioMixer::fadeAllVoices(float targetGain,
                                              double durationSec,
                                              bool stopAtEnd) {
    if (!std::isfinite(targetGain) || !std::isfinite(durationSec) ||
        durationSec < 0.0) {
        return 0;
    }
    const float clampedTarget = clampf(targetGain, 0.0f, 2.0f);
    std::size_t updated = 0;
    for (auto& v : voices_) {
        if (v.active) {
            if (durationSec == 0.0) {
                v.fadeActive = false;
                v.fadeStopAtEnd = false;
                if (stopAtEnd) {
                    v = Voice{};
                } else {
                    v.params.baseGain = clampedTarget;
                    v.cachedGains = computeSpatialGains(listener_, v.params);
                }
            } else {
                v.fadeActive = true;
                v.fadeStopAtEnd = stopAtEnd;
                v.fadeStartGain = v.params.baseGain;
                v.fadeTargetGain = clampedTarget;
                v.fadeElapsedSec = 0.0;
                v.fadeDurationSec = durationSec;
            }
            ++updated;
        }
    }
    return updated;
}

bool SoftwareAudioMixer::setVoiceRange(VoiceHandle handle,
                                       float minDistance,
                                       float maxDistance,
                                       float rolloffFactor) noexcept {
    if (handle == kInvalidVoice ||
        !std::isfinite(minDistance) || !std::isfinite(maxDistance) ||
        !std::isfinite(rolloffFactor) ||
        minDistance < 0.0f || maxDistance <= minDistance ||
        rolloffFactor < 0.0f) {
        return false;
    }
    for (auto& v : voices_) {
        if (v.active && v.handle == handle) {
            v.params.minDistance = minDistance;
            v.params.maxDistance = maxDistance;
            v.params.rolloffFactor = rolloffFactor;
            v.cachedGains = computeSpatialGains(listener_, v.params);
            return true;
        }
    }
    return false;
}

float SoftwareAudioMixer::voiceMinDistance(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return 0.0f;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) {
            return v.params.minDistance;
        }
    }
    return 0.0f;
}

float SoftwareAudioMixer::voiceMaxDistance(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return 0.0f;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) {
            return v.params.maxDistance;
        }
    }
    return 0.0f;
}

float SoftwareAudioMixer::voiceRolloffFactor(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return 0.0f;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle) {
            return v.params.rolloffFactor;
        }
    }
    return 0.0f;
}

bool SoftwareAudioMixer::setVoicePositionSec(VoiceHandle handle, double seconds) noexcept {
    if (handle == kInvalidVoice || !std::isfinite(seconds)) return false;
    for (auto& v : voices_) {
        if (v.active && v.handle == handle && v.clip && v.clip->sampleRate > 0) {
            const std::size_t srcLen = v.clip->pcm.size();
            if (srcLen == 0) {
                v.frameCursor = 0.0;
                return true;
            }
            const double sr = static_cast<double>(v.clip->sampleRate);
            const double lenD = static_cast<double>(srcLen);
            double target = (seconds <= 0.0) ? 0.0 : seconds * sr;
            if (v.params.loop) {
                target = std::isfinite(target) ? std::fmod(target, lenD) : 0.0;
                if (!std::isfinite(target) || target < 0.0) target = 0.0;
            } else {
                const double maxFrame = static_cast<double>(srcLen - 1);
                if (!std::isfinite(target) || target > maxFrame) target = maxFrame;
            }
            v.frameCursor = target;
            return true;
        }
    }
    return false;
}

double SoftwareAudioMixer::voicePositionSec(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return 0.0;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle && v.clip && v.clip->sampleRate > 0) {
            return v.frameCursor / static_cast<double>(v.clip->sampleRate);
        }
    }
    return 0.0;
}

double SoftwareAudioMixer::voiceDurationSec(VoiceHandle handle) const noexcept {
    if (handle == kInvalidVoice) return 0.0;
    for (const auto& v : voices_) {
        if (v.active && v.handle == handle && v.clip && v.clip->sampleRate > 0) {
            return static_cast<double>(v.clip->pcm.size()) /
                   static_cast<double>(v.clip->sampleRate);
        }
    }
    return 0.0;
}

std::vector<VoiceSnapshot> SoftwareAudioMixer::activeVoiceSnapshots() const {
    std::vector<VoiceSnapshot> out;
    out.reserve(kMaxVoices);
    for (const auto& v : voices_) {
        if (!v.active || !v.clip) continue;
        VoiceSnapshot snap{};
        snap.handle = v.handle;
        snap.stem = v.clip->stem;
        snap.positional = v.params.positional;
        snap.loop = v.params.loop;
        snap.paused = v.paused;
        snap.fading = v.fadeActive;
        snap.baseGain = v.params.baseGain;
        snap.playbackRate = v.params.playbackRate;
        snap.position = v.params.position;
        snap.minDistance = v.params.minDistance;
        snap.maxDistance = v.params.maxDistance;
        snap.rolloffFactor = v.params.rolloffFactor;
        snap.gains = v.cachedGains;
        snap.frameCursor = v.frameCursor;
        snap.totalFrames = v.clip->pcm.size();
        snap.sampleRate = v.clip->sampleRate;
        out.push_back(std::move(snap));
    }
    std::sort(out.begin(), out.end(),
              [](const VoiceSnapshot& a, const VoiceSnapshot& b) {
                  return a.handle < b.handle;
              });
    return out;
}

void SoftwareAudioMixer::refreshAllGains() noexcept {
    for (auto& v : voices_) {
        if (v.active) {
            v.cachedGains = computeSpatialGains(listener_, v.params);
        }
    }
}

void SoftwareAudioMixer::mixFloat(std::size_t frames,
                                  std::vector<float>& outInterleaved) {
    outInterleaved.assign(frames * 2, 0.0f);
    if (frames == 0) return;

    meter_.mixedFrames += frames;
    const bool silent = muted_ || (masterGain_ <= 0.0f);
    const float effectiveMaster = silent ? 0.0f : masterGain_;
    constexpr float kInvInt16 = 1.0f / 32768.0f;

    for (auto& v : voices_) {
        if (!v.active || !v.clip || v.clip->pcm.empty() || v.clip->sampleRate == 0) {
            v = Voice{};
            continue;
        }
        if (v.paused) {
            continue;
        }

        const auto& pcm = v.clip->pcm;
        const std::size_t srcLen = pcm.size();
        const float rate = clampf(v.params.playbackRate, kMinPlaybackRate, kMaxPlaybackRate);
        const double step = (static_cast<double>(v.clip->sampleRate) /
                             static_cast<double>(outputSampleRate_)) *
                            static_cast<double>(rate);
        float lGain = v.cachedGains.leftGain * effectiveMaster;
        float rGain = v.cachedGains.rightGain * effectiveMaster;
        const double invOutSr = 1.0 / static_cast<double>(outputSampleRate_);

        for (std::size_t i = 0; i < frames; ++i) {
            if (v.fadeActive) {
                v.fadeElapsedSec += invOutSr;
                const double t = (v.fadeDurationSec > 0.0)
                                     ? std::min(1.0, v.fadeElapsedSec / v.fadeDurationSec)
                                     : 1.0;
                const float nextGain =
                    v.fadeStartGain +
                    static_cast<float>(t) * (v.fadeTargetGain - v.fadeStartGain);
                v.params.baseGain = clampf(nextGain, 0.0f, 2.0f);
                v.cachedGains = computeSpatialGains(listener_, v.params);
                lGain = v.cachedGains.leftGain * effectiveMaster;
                rGain = v.cachedGains.rightGain * effectiveMaster;
            }

            if (!std::isfinite(v.frameCursor) || v.frameCursor < 0.0) {
                v.frameCursor = 0.0;
            }
            if (v.frameCursor >= static_cast<double>(srcLen)) {
                if (v.params.loop) {
                    v.frameCursor = std::fmod(v.frameCursor, static_cast<double>(srcLen));
                    if (!std::isfinite(v.frameCursor) || v.frameCursor < 0.0) {
                        v.frameCursor = 0.0;
                    }
                } else {
                    v = Voice{};
                    break;
                }
            }

            if (!silent) {
                const std::size_t cur0 = static_cast<std::size_t>(v.frameCursor);
                const double frac = v.frameCursor - static_cast<double>(cur0);
                std::size_t cur1 = cur0 + 1;
                if (cur1 >= srcLen) {
                    cur1 = v.params.loop ? 0 : cur0;
                }

                const float s0 = static_cast<float>(pcm[cur0]) * kInvInt16;
                const float s1 = static_cast<float>(pcm[cur1]) * kInvInt16;
                const float sample = s0 + static_cast<float>(frac) * (s1 - s0);

                outInterleaved[i * 2 + 0] += sample * lGain;
                outInterleaved[i * 2 + 1] += sample * rGain;
            }

            if (v.fadeActive && v.fadeElapsedSec >= v.fadeDurationSec) {
                v.params.baseGain = v.fadeTargetGain;
                v.fadeActive = false;
                if (v.fadeStopAtEnd) {
                    v = Voice{};
                    break;
                }
                v.fadeStopAtEnd = false;
                v.cachedGains = computeSpatialGains(listener_, v.params);
                lGain = v.cachedGains.leftGain * effectiveMaster;
                rGain = v.cachedGains.rightGain * effectiveMaster;
            }

            v.frameCursor += step;
            if (v.params.loop && v.frameCursor >= static_cast<double>(srcLen)) {
                v.frameCursor = std::fmod(v.frameCursor, static_cast<double>(srcLen));
            } else if (!v.params.loop && v.frameCursor >= static_cast<double>(srcLen)) {
                v = Voice{};
                break;
            }
        }
    }

    const float balLeft = (outputBalance_ > 0.0f) ? (1.0f - outputBalance_) : 1.0f;
    const float balRight = (outputBalance_ < 0.0f) ? (1.0f + outputBalance_) : 1.0f;

    double sumSqL = 0.0;
    double sumSqR = 0.0;
    for (std::size_t i = 0; i < frames; ++i) {
        float& l = outInterleaved[i * 2 + 0];
        float& r = outInterleaved[i * 2 + 1];
        if (!std::isfinite(l)) l = 0.0f;
        if (!std::isfinite(r)) r = 0.0f;
        if (outputMono_) {
            const float mid = 0.5f * (l + r);
            l = mid;
            r = mid;
        }
        l *= balLeft;
        r *= balRight;
        if (std::fabs(l) > 1.0f) ++meter_.clippedSamples;
        if (std::fabs(r) > 1.0f) ++meter_.clippedSamples;
        if (limiterMode_ == OutputLimiterMode::SoftClip) {
            l = clampf(std::tanh(l), -1.0f, 1.0f);
            r = clampf(std::tanh(r), -1.0f, 1.0f);
        } else {
            l = clampf(l, -1.0f, 1.0f);
            r = clampf(r, -1.0f, 1.0f);
        }
        const float absL = std::fabs(l);
        const float absR = std::fabs(r);
        if (absL > meter_.peakLeft) meter_.peakLeft = absL;
        if (absR > meter_.peakRight) meter_.peakRight = absR;
        sumSqL += static_cast<double>(l) * static_cast<double>(l);
        sumSqR += static_cast<double>(r) * static_cast<double>(r);
    }
    const double invFrames = 1.0 / static_cast<double>(frames);
    meter_.rmsLeft = static_cast<float>(std::sqrt(sumSqL * invFrames));
    meter_.rmsRight = static_cast<float>(std::sqrt(sumSqR * invFrames));
}

void SoftwareAudioMixer::mixInt16(std::size_t frames,
                                  std::vector<std::int16_t>& outInterleaved) {
    std::vector<float> tmp;
    mixFloat(frames, tmp);
    outInterleaved.resize(tmp.size());
    for (std::size_t i = 0; i < tmp.size(); ++i) {
        const float sample = !std::isfinite(tmp[i]) ? 0.0f : clampf(tmp[i], -1.0f, 1.0f);
        const float scaled = sample * 32767.0f;
        outInterleaved[i] = static_cast<std::int16_t>(std::lround(scaled));
    }
}

CuePlayResult playCueAt(IAudioBackend& backend,
                        const AudioBank& bank,
                        AudioCueTable& cues,
                        std::string_view cueId,
                        const ListenerState& listener,
                        const SpatialSoundParams& params) {
    CuePlayResult result{};
    auto stemOpt = cues.nextVariant(cueId);
    if (!stemOpt) return result;
    const AudioClip* clip = bank.findClip(*stemOpt);
    if (!clip) return result;
    result.stem = clip->stem;
    result.gains = computeSpatialGains(listener, params);
    backend.setListener(listener);
    result.handle = backend.play(*clip, params);
    return result;
}

CuePlayResult playCategoryAt(IAudioBackend& backend,
                             const AudioBank& bank,
                             AudioCueCategory category,
                             std::size_t variantIndex,
                             const ListenerState& listener,
                             const SpatialSoundParams& params) {
    CuePlayResult result{};
    const AudioClip* clip = bank.pickVariant(category, variantIndex);
    if (!clip) return result;
    result.stem = clip->stem;
    result.gains = computeSpatialGains(listener, params);
    backend.setListener(listener);
    result.handle = backend.play(*clip, params);
    return result;
}

} // namespace pp::audio
