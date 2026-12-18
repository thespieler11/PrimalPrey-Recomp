#pragma once

#include "audio/audio_mixer.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace pp::audio {

enum class AudioBackendKind {
    Null = 0,
    Software,
    Wasapi,
};

// Optional Windows WASAPI backend implementing IAudioBackend.
// When PP_AUDIO_ENABLE_WASAPI is not defined (default for headless CTest),
// compiles as a deterministic stub whose initialize() returns false.
class WasapiAudioBackend final : public IAudioBackend {
public:
    explicit WasapiAudioBackend(std::uint32_t requestedSampleRate = 44100) noexcept;
    ~WasapiAudioBackend() override;

    WasapiAudioBackend(const WasapiAudioBackend&) = delete;
    WasapiAudioBackend& operator=(const WasapiAudioBackend&) = delete;

    // Attempt to open the default Windows render endpoint in shared mode.
    // Returns false and populates statusMessage() when disabled or unavailable.
    bool initialize();
    void shutdown() noexcept;

    bool isInitialized() const noexcept { return initialized_; }
    static constexpr bool isCompiledIn() noexcept {
#if defined(_WIN32) && defined(PP_AUDIO_ENABLE_WASAPI) && PP_AUDIO_ENABLE_WASAPI
        return true;
#else
        return false;
#endif
    }
    const std::string& statusMessage() const noexcept { return statusMessage_; }

    std::uint32_t outputSampleRate() const noexcept override;
    VoiceHandle play(const AudioClip& clip,
                     const SpatialSoundParams& params) override;
    void stop(VoiceHandle handle) override;
    void stopAll() override;
    bool isPlaying(VoiceHandle handle) const noexcept override;
    std::size_t activeVoiceCount() const noexcept override;
    void setListener(const ListenerState& listener) noexcept override;
    void setMasterGain(float gain) noexcept override;
    float masterGain() const noexcept override;

    // Expose underlying deterministic mixer for tests and render pump.
    SoftwareAudioMixer& mixer() noexcept { return mixer_; }
    const SoftwareAudioMixer& mixer() const noexcept { return mixer_; }

private:
    SoftwareAudioMixer mixer_;
    bool initialized_ = false;
    std::string statusMessage_;
};

// Factory creating the requested backend. Falls back cleanly to a stubbed
// WasapiAudioBackend if WASAPI is unavailable or disabled at compile time.
std::unique_ptr<IAudioBackend> createAudioBackend(AudioBackendKind kind,
                                                  std::uint32_t sampleRate = 44100);

} // namespace pp::audio
