#pragma once

#include "audio/audio_mixer.hpp"
#include "core/sss.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace pp::audio {

// One thunder entry from weather.sss object Weather:
//   set Thunder00 "0.0:1.0:[Weather:thunder01]"
//   set Thunder01 "0.0:1.0:[Weather:thunder02]"
struct WeatherThunderEntry {
    std::string key;
    float minPrecip = 0.0f;
    float maxPrecip = 1.0f;
    std::string soundRef;  // e.g. "Weather:thunder01"
    std::string soundStem; // normalized lowercase WAV stem, e.g. "thunder01"
};

// Audio-relevant fields of weather.sss object WeatherElement and its subclasses
// (WeatherElementRain, WeatherElementSnow, etc.).
struct WeatherElementAudio {
    std::string name;
    std::string parentName;
    std::string voiceClass;
    std::string loopSoundRef;  // e.g. "Ambient:rain"
    std::string loopSoundStem; // e.g. "rain"
    std::int32_t loopMinVolumeMb = kMinMillibels; // volume at 0 elements; maxElements = 0 mB
    std::int32_t minElements = 0;
    std::int32_t maxElements = 0;
    bool hasThunder = false;
    bool isWet = false;
};

struct WeatherAudioConfig {
    std::vector<WeatherThunderEntry> thunder;
    std::vector<WeatherElementAudio> elements;

    const WeatherElementAudio* findElement(std::string_view name) const noexcept;
    std::vector<const WeatherThunderEntry*> eligibleThunder(float precipLevel) const;
};

// Extract a normalized lowercase WAV stem from a Primal Prey sound reference
// such as "Ambient:rain", "[Weather:thunder01]", or "thunder02.wav".
std::string extractSoundStem(std::string_view soundRef);

// Parse Weather and WeatherElement* objects from a weather.sss document,
// inheriting base defaults from parent objects (e.g. WeatherElementRain:WeatherElement).
WeatherAudioConfig parseWeatherAudioConfig(const pp::sss::Document& doc);

// Interpolate DirectSound millibels from weather.sss LoopMinVolume (at 0 elements)
// to 0 mB (full volume at maxElements). Returns kMinMillibels if maxElements <= 0.
std::int32_t computeWeatherLoopMillibels(const WeatherElementAudio& elem,
                                         float elementCount) noexcept;

// Convert computeWeatherLoopMillibels() directly to linear amplitude [0.0, 1.0].
float computeWeatherLoopGain(const WeatherElementAudio& elem,
                             float elementCount) noexcept;

// Stateful controller driving a looping ambient weather bed voice and
// deterministic thunder one-shots from a parsed WeatherAudioConfig.
class WeatherAudioController {
public:
    explicit WeatherAudioController(WeatherAudioConfig config = {}) noexcept;

    void setConfig(WeatherAudioConfig config);
    const WeatherAudioConfig& config() const noexcept { return config_; }

    // Start (or restart if element changed) the looping ambient bed for `elementName`.
    // Returns false if the element has no LoopSound or the clip is missing from `bank`.
    // `gainScale` applies external bus/duck/AreaLimitations scaling [0, 1] without
    // changing the underlying weather-intensity millibels.
    bool setActiveElement(IAudioBackend& backend,
                          const AudioBank& bank,
                          std::string_view elementName,
                          float elementCount,
                          float gainScale = 1.0f);

    // Update the active loop's volume from the current element count.
    // If `backend` is non-null, updates the live voice's baseGain in place via
    // IAudioBackend::updateVoiceParams().
    // When `gainScale < 0`, the previously applied gain scale is preserved.
    float updateElementCount(float elementCount,
                             IAudioBackend* backend = nullptr,
                             float gainScale = -1.0f) noexcept;

    // Update only the external bus/duck/AreaLimitations gain scale [0, 1] on the
    // active weather loop voice. Returns the resulting effective loop gain.
    float applyLoopGainScale(float gainScale,
                             IAudioBackend* backend = nullptr) noexcept;

    // Stop the active looping weather bed voice, if any.
    void stopLoop(IAudioBackend& backend) noexcept;

    // Trigger the next eligible thunder clip for `precipLevel` in [0, 1] using
    // deterministic round-robin selection.
    CuePlayResult triggerThunder(IAudioBackend& backend,
                                 const AudioBank& bank,
                                 float precipLevel,
                                 const ListenerState& listener,
                                 const SpatialSoundParams& params = {});

    VoiceHandle loopVoice() const noexcept { return loopVoice_; }
    float currentLoopGain() const noexcept { return currentLoopGain_; }
    float currentGainScale() const noexcept { return currentGainScale_; }
    float effectiveLoopGain() const noexcept { return currentLoopGain_ * currentGainScale_; }
    std::int32_t currentLoopMillibels() const noexcept { return currentLoopMillibels_; }
    const std::string& activeElementName() const noexcept { return activeElementName_; }

private:
    WeatherAudioConfig config_{};
    VoiceHandle loopVoice_ = kInvalidVoice;
    std::string activeElementName_;
    std::int32_t currentLoopMillibels_ = kMinMillibels;
    float currentLoopGain_ = 0.0f;
    float currentGainScale_ = 1.0f;
    std::size_t thunderCursor_ = 0;
};

} // namespace pp::audio
