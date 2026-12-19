#include "audio/audio_bus.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <vector>

namespace pp::audio {

namespace {

float clamp01(float v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    return std::clamp(v, 0.0f, 1.0f);
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

std::vector<std::string> splitTokens(std::string_view s) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) {
            ++i;
        }
        if (i >= s.size()) break;
        const std::size_t start = i;
        while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) {
            ++i;
        }
        tokens.push_back(toLowerAscii(s.substr(start, i - start)));
    }
    return tokens;
}

std::string_view trimAscii(std::string_view sv) noexcept {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool hasHexPrefix(std::string_view tok) noexcept {
    if (!tok.empty() && (tok.front() == '+' || tok.front() == '-')) {
        tok.remove_prefix(1);
    }
    return tok.size() >= 2 && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X');
}

bool parseFloatToken(std::string_view token, float& out) noexcept {
    token = trimAscii(token);
    if (token.empty() || hasHexPrefix(token)) {
        return false;
    }
    const std::string buf(token);
    char* end = nullptr;
    errno = 0;
    const float v = std::strtof(buf.c_str(), &end);
    if (errno != 0 || end != buf.c_str() + buf.size() || !std::isfinite(v)) {
        return false;
    }
    out = v;
    return true;
}

bool parseBusName(std::string_view name, AudioBus& out) noexcept {
    if (name == "master") {
        out = AudioBus::Master;
        return true;
    }
    if (name == "sfx" || name == "fx") {
        out = AudioBus::Sfx;
        return true;
    }
    if (name == "ambient" || name == "amb") {
        out = AudioBus::Ambient;
        return true;
    }
    if (name == "music") {
        out = AudioBus::Music;
        return true;
    }
    if (name == "ui" || name == "interface") {
        out = AudioBus::Ui;
        return true;
    }
    return false;
}

} // namespace

const char* audioBusName(AudioBus bus) noexcept {
    switch (bus) {
        case AudioBus::Master: return "master";
        case AudioBus::Sfx: return "sfx";
        case AudioBus::Ambient: return "ambient";
        case AudioBus::Music: return "music";
        case AudioBus::Ui: return "ui";
    }
    return "master";
}

void AudioBusController::setBusGain(AudioBus bus, float gain) noexcept {
    const float clamped = clamp01(gain);
    switch (bus) {
        case AudioBus::Master: master_ = clamped; break;
        case AudioBus::Sfx: sfx_ = clamped; break;
        case AudioBus::Ambient: ambient_ = clamped; break;
        case AudioBus::Music: music_ = clamped; break;
        case AudioBus::Ui: ui_ = clamped; break;
    }
}

float AudioBusController::busGain(AudioBus bus) const noexcept {
    switch (bus) {
        case AudioBus::Master: return master_;
        case AudioBus::Sfx: return sfx_;
        case AudioBus::Ambient: return ambient_;
        case AudioBus::Music: return music_;
        case AudioBus::Ui: return ui_;
    }
    return master_;
}

void AudioBusController::setDuckLevel(float gain) noexcept {
    duckLevel_ = clamp01(gain);
}

void AudioBusController::setDuckRampTimes(float attackSec, float releaseSec) noexcept {
    duckAttackSec_ = (std::isfinite(attackSec) && attackSec > 0.0f) ? attackSec : 0.0f;
    duckReleaseSec_ = (std::isfinite(releaseSec) && releaseSec > 0.0f) ? releaseSec : 0.0f;
}

void AudioBusController::updateDuck(double dtSec) noexcept {
    const float target = duckActive_ ? duckLevel_ : 1.0f;
    if (!std::isfinite(dtSec) || dtSec <= 0.0 || currentDuckGain_ == target) {
        return;
    }
    const float rampSec = (target < currentDuckGain_) ? duckAttackSec_ : duckReleaseSec_;
    if (!std::isfinite(rampSec) || rampSec <= 0.0f) {
        currentDuckGain_ = target;
        return;
    }
    const double span = (duckLevel_ < 1.0f) ? (1.0 - static_cast<double>(duckLevel_)) : 1.0;
    const double delta = span * (dtSec / static_cast<double>(rampSec));
    if (!std::isfinite(delta) || delta <= 0.0) {
        currentDuckGain_ = target;
        return;
    }
    const float step = (delta > 1.0) ? 1.0f : static_cast<float>(delta);
    if (target < currentDuckGain_) {
        currentDuckGain_ = std::max(target, currentDuckGain_ - step);
    } else {
        currentDuckGain_ = std::min(target, currentDuckGain_ + step);
    }
}

float AudioBusController::effectiveGain(AudioBus bus) const noexcept {
    switch (bus) {
        case AudioBus::Master:
            return master_;
        case AudioBus::Sfx:
            return master_ * sfx_;
        case AudioBus::Ambient:
            return master_ * ambient_ * currentDuckGain_;
        case AudioBus::Music:
            return isMusicEnabled() ? (master_ * music_ * currentDuckGain_) : 0.0f;
        case AudioBus::Ui:
            return master_ * ui_;
    }
    return master_;
}

SpatialSoundParams AudioBusController::applyBusGain(AudioBus bus,
                                                    SpatialSoundParams params) const noexcept {
    params.baseGain = clamp01(params.baseGain * effectiveGain(bus));
    return params;
}

bool AudioBusController::executeCommand(std::string_view command, std::string* outMessage) {
    if (command.find_first_of("\r\n") != std::string_view::npos) {
        if (outMessage) {
            *outMessage = "Single-line audio bus command required.";
        }
        return false;
    }

    const auto tokens = splitTokens(command);
    if (tokens.empty()) {
        if (outMessage) {
            *outMessage = "Usage: [set] <interfacemusic|snd_music|bus|duck> <value>";
        }
        return false;
    }

    std::size_t idx = 0;
    if (tokens[0] == "set") {
        idx = 1;
        if (tokens.size() < 3) {
            if (outMessage) {
                *outMessage = "Usage: set <interfacemusic|snd_music|bus|duck> <value>";
            }
            return false;
        }
    }

    const std::string& key = tokens[idx];
    if (key == kInterfaceMusicVar) {
        if (tokens.size() != idx + 2) {
            if (outMessage) {
                *outMessage = "Usage: [set] interfacemusic <0|1>";
            }
            return false;
        }
        float val = 0.0f;
        if (!parseFloatToken(tokens[idx + 1], val)) {
            if (outMessage) {
                *outMessage = "Usage: [set] interfacemusic <0|1>";
            }
            return false;
        }
        const bool enabled = (val != 0.0f);
        interfaceMusicEnabled_ = enabled;
        if (outMessage) {
            *outMessage = std::string(enabled ? kMsgMusicOn : kMsgMusicOff);
        }
        return true;
    }

    if (key == kSndMusicVar) {
        if (tokens.size() != idx + 2) {
            if (outMessage) {
                *outMessage = "Usage: [set] snd_music <0|1|float>";
            }
            return false;
        }
        float val = 0.0f;
        if (!parseFloatToken(tokens[idx + 1], val)) {
            if (outMessage) {
                *outMessage = "Usage: [set] snd_music <0|1|float>";
            }
            return false;
        }
        if (val <= 0.0f) {
            sndMusicEnabled_ = false;
            music_ = 0.0f;
            if (outMessage) *outMessage = std::string(kMsgMusicOff);
        } else {
            sndMusicEnabled_ = true;
            music_ = clamp01(val);
            if (outMessage) *outMessage = std::string(kMsgMusicOn);
        }
        return true;
    }

    if (key == "bus") {
        if (tokens.size() != idx + 3) {
            if (outMessage) {
                *outMessage = "Usage: bus <master|sfx|ambient|music|ui> <float>";
            }
            return false;
        }
        AudioBus bus = AudioBus::Master;
        if (!parseBusName(tokens[idx + 1], bus)) {
            if (outMessage) {
                *outMessage = "Usage: bus <master|sfx|ambient|music|ui> <float>";
            }
            return false;
        }
        float val = 0.0f;
        if (!parseFloatToken(tokens[idx + 2], val)) {
            if (outMessage) {
                *outMessage = "Usage: bus <master|sfx|ambient|music|ui> <float>";
            }
            return false;
        }
        setBusGain(bus, val);
        if (outMessage) {
            std::ostringstream ss;
            ss << std::fixed << std::setprecision(2)
               << "bus " << audioBusName(bus) << "=" << busGain(bus);
            *outMessage = ss.str();
        }
        return true;
    }

    if (key == "duck") {
        if (tokens.size() != idx + 2) {
            if (outMessage) {
                *outMessage = "Usage: duck <0|1>";
            }
            return false;
        }
        float val = 0.0f;
        if (!parseFloatToken(tokens[idx + 1], val)) {
            if (outMessage) {
                *outMessage = "Usage: duck <0|1>";
            }
            return false;
        }
        duckActive_ = (val != 0.0f);
        if (outMessage) {
            *outMessage = duckActive_ ? "duck on" : "duck off";
        }
        return true;
    }

    if (outMessage) {
        *outMessage = "Unknown audio bus command: " + key;
    }
    return false;
}

std::string AudioBusController::formatStatus() const {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "BUS"
       << " master=" << master_
       << " sfx=" << sfx_
       << " amb=" << ambient_
       << " mus=" << music_
       << " ui=" << ui_
       << " imus=" << (interfaceMusicEnabled_ ? 1 : 0)
       << " smus=" << (sndMusicEnabled_ ? 1 : 0)
       << " duck=" << currentDuckGain_;
    return ss.str();
}

void AudioBusController::reset() noexcept {
    master_ = 1.0f;
    sfx_ = 1.0f;
    ambient_ = 1.0f;
    music_ = 1.0f;
    ui_ = 1.0f;
    interfaceMusicEnabled_ = true;
    sndMusicEnabled_ = true;
    duckActive_ = false;
    duckLevel_ = 0.35f;
    currentDuckGain_ = 1.0f;
    duckAttackSec_ = 0.08f;
    duckReleaseSec_ = 0.25f;
}

} // namespace pp::audio
