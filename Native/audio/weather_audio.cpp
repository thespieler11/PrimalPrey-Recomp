#include "audio/weather_audio.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <utility>

namespace pp::audio {

namespace {

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

bool startsWithNoCase(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        const auto a = static_cast<unsigned char>(text[i]);
        const auto b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b)) {
            return false;
        }
    }
    return true;
}

bool equalsNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string_view trimAscii(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

std::optional<std::int64_t> fieldAsInt(const pp::sss::Field& f) {
    if (const auto* i = std::get_if<std::int64_t>(&f.value)) {
        return *i;
    }
    if (const auto* d = std::get_if<double>(&f.value)) {
        if (!std::isfinite(*d)) {
            return std::nullopt;
        }
        const double rounded = std::round(*d);
        if (rounded < -9223372036854775808.0 || rounded >= 9223372036854775808.0) {
            return std::nullopt;
        }
        return static_cast<std::int64_t>(rounded);
    }
    if (const auto* b = std::get_if<bool>(&f.value)) {
        return *b ? 1 : 0;
    }
    if (const auto* s = std::get_if<std::string>(&f.value)) {
        const std::string copy(trimAscii(*s));
        if (copy.empty()) {
            return std::nullopt;
        }
        char* end = nullptr;
        errno = 0;
        const long long v = std::strtoll(copy.c_str(), &end, 10);
        if (errno == 0 && end == copy.c_str() + copy.size()) {
            return static_cast<std::int64_t>(v);
        }
    }
    return std::nullopt;
}

std::string fieldAsString(const pp::sss::Field& f) {
    if (const auto* s = std::get_if<std::string>(&f.value)) {
        return *s;
    }
    return {};
}

bool hasHexPrefix(std::string_view tok) noexcept {
    if (!tok.empty() && (tok.front() == '+' || tok.front() == '-')) {
        tok.remove_prefix(1);
    }
    return tok.size() >= 2 && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X');
}

// Parse "min:max:[Category:stem]" into WeatherThunderEntry.
bool parseThunderValue(std::string_view key,
                       std::string_view raw,
                       WeatherThunderEntry& out) {
    const std::string_view s = trimAscii(raw);
    const std::size_t firstColon = s.find(':');
    if (firstColon == std::string_view::npos) {
        return false;
    }
    const std::size_t secondColon = s.find(':', firstColon + 1);
    if (secondColon == std::string_view::npos) {
        return false;
    }

    const std::string minStr(trimAscii(s.substr(0, firstColon)));
    const std::string maxStr(trimAscii(s.substr(firstColon + 1, secondColon - firstColon - 1)));
    if (minStr.empty() || hasHexPrefix(minStr) || maxStr.empty() || hasHexPrefix(maxStr)) {
        return false;
    }
    errno = 0;
    char* endMin = nullptr;
    const float minVal = std::strtof(minStr.c_str(), &endMin);
    if (errno != 0 || endMin != minStr.c_str() + minStr.size() || !std::isfinite(minVal)) {
        return false;
    }
    errno = 0;
    char* endMax = nullptr;
    const float maxVal = std::strtof(maxStr.c_str(), &endMax);
    if (errno != 0 || endMax != maxStr.c_str() + maxStr.size() || !std::isfinite(maxVal)) {
        return false;
    }
    if (minVal > maxVal) {
        return false;
    }

    std::string_view ref = trimAscii(s.substr(secondColon + 1));
    if (ref.size() >= 2 && ref.front() == '[' && ref.back() == ']') {
        ref = ref.substr(1, ref.size() - 2);
    }

    out.key = std::string(key);
    out.minPrecip = minVal;
    out.maxPrecip = maxVal;
    out.soundRef = std::string(ref);
    out.soundStem = extractSoundStem(ref);
    return !out.soundStem.empty();
}

void applyElementFields(WeatherElementAudio& elem, const pp::sss::Object& obj) {
    for (const auto& field : obj.fields) {
        const std::string key = toLowerAscii(field.key);
        if (key == "loopsound") {
            elem.loopSoundRef = fieldAsString(field);
            elem.loopSoundStem = extractSoundStem(elem.loopSoundRef);
        } else if (key == "loopminvolume") {
            if (const auto v = fieldAsInt(field)) {
                elem.loopMinVolumeMb = static_cast<std::int32_t>(
                    std::clamp<std::int64_t>(*v, kMinMillibels, kMaxMillibels));
            }
        } else if (key == "minelements") {
            if (const auto v = fieldAsInt(field)) {
                elem.minElements = static_cast<std::int32_t>(
                    std::clamp<std::int64_t>(*v, 0, std::numeric_limits<std::int32_t>::max()));
            }
        } else if (key == "maxelements") {
            if (const auto v = fieldAsInt(field)) {
                elem.maxElements = static_cast<std::int32_t>(
                    std::clamp<std::int64_t>(*v, 0, std::numeric_limits<std::int32_t>::max()));
            }
        } else if (key == "hasthunder") {
            if (const auto v = fieldAsInt(field)) {
                elem.hasThunder = (*v != 0);
            }
        } else if (key == "iswet") {
            if (const auto v = fieldAsInt(field)) {
                elem.isWet = (*v != 0);
            }
        } else if (key == "voiceclass") {
            elem.voiceClass = fieldAsString(field);
        }
    }
}

} // namespace

const WeatherElementAudio* WeatherAudioConfig::findElement(std::string_view name) const noexcept {
    for (const auto& elem : elements) {
        if (equalsNoCase(elem.name, name)) {
            return &elem;
        }
    }
    return nullptr;
}

std::vector<const WeatherThunderEntry*>
WeatherAudioConfig::eligibleThunder(float precipLevel) const {
    std::vector<const WeatherThunderEntry*> out;
    for (const auto& entry : thunder) {
        if (precipLevel >= entry.minPrecip && precipLevel <= entry.maxPrecip) {
            out.push_back(&entry);
        }
    }
    return out;
}

std::string extractSoundStem(std::string_view soundRef) {
    std::string_view s = trimAscii(soundRef);
    if (s.size() >= 2 && s.front() == '[' && s.back() == ']') {
        s = trimAscii(s.substr(1, s.size() - 2));
    }
    if (s.empty()) {
        return {};
    }
    const std::size_t colon = s.rfind(':');
    if (colon != std::string_view::npos) {
        s = s.substr(colon + 1);
    }
    const std::size_t slash = s.find_last_of("/\\");
    if (slash != std::string_view::npos) {
        s = s.substr(slash + 1);
    }
    std::string lower = toLowerAscii(trimAscii(s));
    constexpr std::string_view kWavExt = ".wav";
    if (lower.size() > kWavExt.size() &&
        lower.compare(lower.size() - kWavExt.size(), kWavExt.size(), kWavExt) == 0) {
        lower.resize(lower.size() - kWavExt.size());
    }
    return lower;
}

WeatherAudioConfig parseWeatherAudioConfig(const pp::sss::Document& doc) {
    WeatherAudioConfig config;
    std::map<std::string, const pp::sss::Object*> rawObjects;

    for (const auto& obj : doc.objects()) {
        const std::size_t colon = obj.name.find(':');
        const std::string name(trimAscii(
            (colon == std::string::npos) ? std::string_view(obj.name)
                                         : std::string_view(obj.name).substr(0, colon)));
        rawObjects[toLowerAscii(name)] = &obj;

        if (equalsNoCase(name, "Weather")) {
            for (const auto& field : obj.fields) {
                if (startsWithNoCase(field.key, "Thunder")) {
                    const std::string val = fieldAsString(field);
                    WeatherThunderEntry entry;
                    if (parseThunderValue(field.key, val, entry)) {
                        config.thunder.push_back(std::move(entry));
                    }
                }
            }
        }
    }

    for (const auto& obj : doc.objects()) {
        const std::size_t colon = obj.name.find(':');
        const std::string name(trimAscii(
            (colon == std::string::npos) ? std::string_view(obj.name)
                                         : std::string_view(obj.name).substr(0, colon)));
        const std::string parent(trimAscii(
            (colon == std::string::npos) ? std::string_view{}
                                         : std::string_view(obj.name).substr(colon + 1)));

        if (!startsWithNoCase(name, "WeatherElement")) {
            continue;
        }

        WeatherElementAudio elem;
        elem.name = name;
        elem.parentName = parent;

        // Apply base parent defaults (one level or simple chain).
        std::vector<const pp::sss::Object*> chain;
        std::string curParent = toLowerAscii(parent);
        for (int depth = 0; depth < 8 && !curParent.empty(); ++depth) {
            const auto it = rawObjects.find(curParent);
            if (it == rawObjects.end()) {
                break;
            }
            chain.push_back(it->second);
            const std::size_t pColon = it->second->name.find(':');
            if (pColon == std::string::npos) {
                break;
            }
            curParent = toLowerAscii(trimAscii(std::string_view(it->second->name).substr(pColon + 1)));
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            applyElementFields(elem, **it);
        }
        applyElementFields(elem, obj);
        if (elem.maxElements < elem.minElements) {
            elem.maxElements = elem.minElements;
        }

        config.elements.push_back(std::move(elem));
    }

    return config;
}

std::int32_t computeWeatherLoopMillibels(const WeatherElementAudio& elem,
                                         float elementCount) noexcept {
    if (elem.maxElements <= 0) {
        return kMinMillibels;
    }
    const std::int32_t minMb = std::clamp(elem.loopMinVolumeMb, kMinMillibels, kMaxMillibels);
    if (!(elementCount > 0.0f)) {
        return minMb;
    }
    const double t = std::clamp(
        static_cast<double>(elementCount) / static_cast<double>(elem.maxElements), 0.0, 1.0);
    const double mb = static_cast<double>(minMb) * (1.0 - t);
    return std::clamp(static_cast<std::int32_t>(std::lround(mb)), kMinMillibels, kMaxMillibels);
}

float computeWeatherLoopGain(const WeatherElementAudio& elem,
                             float elementCount) noexcept {
    return millibelsToLinear(computeWeatherLoopMillibels(elem, elementCount));
}

WeatherAudioController::WeatherAudioController(WeatherAudioConfig config) noexcept
    : config_(std::move(config)) {}

void WeatherAudioController::setConfig(WeatherAudioConfig config) {
    config_ = std::move(config);
    thunderCursor_ = 0;
}

bool WeatherAudioController::setActiveElement(IAudioBackend& backend,
                                              const AudioBank& bank,
                                              std::string_view elementName,
                                              float elementCount,
                                              float gainScale) {
    const WeatherElementAudio* elem = config_.findElement(elementName);
    if (!elem || elem->loopSoundStem.empty()) {
        stopLoop(backend);
        return false;
    }
    const AudioClip* clip = bank.findClip(elem->loopSoundStem);
    if (!clip) {
        stopLoop(backend);
        return false;
    }

    stopLoop(backend);

    currentLoopMillibels_ = computeWeatherLoopMillibels(*elem, elementCount);
    currentLoopGain_ = millibelsToLinear(currentLoopMillibels_);
    currentGainScale_ = (gainScale > 0.0f)
        ? (gainScale >= 1.0f ? 1.0f : gainScale)
        : 0.0f;

    SpatialSoundParams params{};
    params.positional = false;
    params.loop = true;
    params.baseGain = effectiveLoopGain();

    loopVoice_ = backend.play(*clip, params);
    if (loopVoice_ == kInvalidVoice) {
        activeElementName_.clear();
        currentLoopMillibels_ = kMinMillibels;
        currentLoopGain_ = 0.0f;
        currentGainScale_ = 1.0f;
        return false;
    }
    activeElementName_ = elem->name;
    return true;
}

float WeatherAudioController::updateElementCount(float elementCount,
                                                 IAudioBackend* backend,
                                                 float gainScale) noexcept {
    if (std::isfinite(gainScale) && gainScale >= 0.0f) {
        currentGainScale_ = std::clamp(gainScale, 0.0f, 1.0f);
    }
    if (activeElementName_.empty()) {
        currentLoopMillibels_ = kMinMillibels;
        currentLoopGain_ = 0.0f;
        return 0.0f;
    }
    const WeatherElementAudio* elem = config_.findElement(activeElementName_);
    if (!elem) {
        currentLoopMillibels_ = kMinMillibels;
        currentLoopGain_ = 0.0f;
        return 0.0f;
    }
    currentLoopMillibels_ = computeWeatherLoopMillibels(*elem, elementCount);
    currentLoopGain_ = millibelsToLinear(currentLoopMillibels_);

    if (backend && loopVoice_ != kInvalidVoice) {
        SpatialSoundParams params{};
        params.positional = false;
        params.loop = true;
        params.baseGain = effectiveLoopGain();
        backend->updateVoiceParams(loopVoice_, params);
    }
    return effectiveLoopGain();
}

float WeatherAudioController::applyLoopGainScale(float gainScale,
                                                 IAudioBackend* backend) noexcept {
    currentGainScale_ = (gainScale > 0.0f)
        ? (gainScale >= 1.0f ? 1.0f : gainScale)
        : 0.0f;
    if (backend && loopVoice_ != kInvalidVoice) {
        SpatialSoundParams params{};
        params.positional = false;
        params.loop = true;
        params.baseGain = effectiveLoopGain();
        backend->updateVoiceParams(loopVoice_, params);
    }
    return effectiveLoopGain();
}

void WeatherAudioController::stopLoop(IAudioBackend& backend) noexcept {
    if (loopVoice_ != kInvalidVoice) {
        backend.stop(loopVoice_);
        loopVoice_ = kInvalidVoice;
    }
    activeElementName_.clear();
    currentLoopMillibels_ = kMinMillibels;
    currentLoopGain_ = 0.0f;
    currentGainScale_ = 1.0f;
}

CuePlayResult WeatherAudioController::triggerThunder(IAudioBackend& backend,
                                                     const AudioBank& bank,
                                                     float precipLevel,
                                                     const ListenerState& listener,
                                                     const SpatialSoundParams& params) {
    CuePlayResult result{};
    const auto eligible = config_.eligibleThunder(precipLevel);
    if (eligible.empty()) {
        return result;
    }
    const WeatherThunderEntry* entry = eligible[thunderCursor_ % eligible.size()];
    ++thunderCursor_;

    const AudioClip* clip = bank.findClip(entry->soundStem);
    if (!clip) {
        return result;
    }
    result.stem = clip->stem;
    result.gains = computeSpatialGains(listener, params);
    result.handle = backend.play(*clip, params);
    return result;
}

} // namespace pp::audio
