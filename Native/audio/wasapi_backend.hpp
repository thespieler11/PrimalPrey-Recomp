#pragma once

#include "audio/audio_mixer.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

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
    bool renderPumpActive() const noexcept { return pumpActive_.load(); }
    std::uint32_t bufferFrameCount() const noexcept { return bufferFrameCount_; }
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
    void setMuted(bool muted) noexcept override;
    bool isMuted() const noexcept override;
    OutputMeterSnapshot outputMeter() const noexcept override;
    void resetOutputMeter() noexcept override;
    void setLimiterMode(OutputLimiterMode mode) noexcept override;
    OutputLimiterMode limiterMode() const noexcept override;
    void setOutputBalance(float balance) noexcept override;
    float outputBalance() const noexcept override;
    void setOutputMono(bool mono) noexcept override;
    bool isOutputMono() const noexcept override;
    bool updateVoiceParams(VoiceHandle handle,
                           const SpatialSoundParams& params) noexcept override;
    bool setVoicePaused(VoiceHandle handle, bool paused) noexcept override;
    bool isVoicePaused(VoiceHandle handle) const noexcept override;
    bool setVoicePlaybackRate(VoiceHandle handle, float rate) noexcept override;
    float voicePlaybackRate(VoiceHandle handle) const noexcept override;
    bool setVoiceGain(VoiceHandle handle, float gain) noexcept override;
    float voiceGain(VoiceHandle handle) const noexcept override;
    bool fadeVoiceGain(VoiceHandle handle,
                       float targetGain,
                       double durationSec,
                       bool stopAtEnd = false) noexcept override;
    bool isVoiceFading(VoiceHandle handle) const noexcept override;
    bool setVoiceLoop(VoiceHandle handle, bool loop) noexcept override;
    bool isVoiceLooping(VoiceHandle handle) const noexcept override;
    bool setVoicePosition(VoiceHandle handle, const Vec3& position) noexcept override;
    Vec3 voicePosition(VoiceHandle handle) const noexcept override;
    bool setVoicePositional(VoiceHandle handle, bool positional) noexcept override;
    bool isVoicePositional(VoiceHandle handle) const noexcept override;
    std::size_t stopStem(std::string_view stem) override;
    std::size_t setStemPaused(std::string_view stem, bool paused) override;
    std::size_t setAllVoicesPaused(bool paused) override;
    std::size_t activeStemCount(std::string_view stem) const override;
    std::size_t setStemGain(std::string_view stem, float gain) override;
    std::size_t setStemPlaybackRate(std::string_view stem, float rate) override;
    std::size_t setStemLoop(std::string_view stem, bool loop) override;
    std::size_t setStemPositional(std::string_view stem, bool positional) override;
    std::size_t setStemPosition(std::string_view stem, const Vec3& position) override;
    std::size_t setStemRange(std::string_view stem,
                             float minDistance,
                             float maxDistance,
                             float rolloffFactor = 1.0f) override;
    std::size_t setStemPositionSec(std::string_view stem, double seconds) override;
    std::size_t fadeStem(std::string_view stem,
                         float targetGain,
                         double durationSec,
                         bool stopAtEnd = false) override;
    std::size_t fadeAllVoices(float targetGain,
                              double durationSec,
                              bool stopAtEnd = false) override;
    bool setVoiceRange(VoiceHandle handle,
                       float minDistance,
                       float maxDistance,
                       float rolloffFactor = 1.0f) noexcept override;
    float voiceMinDistance(VoiceHandle handle) const noexcept override;
    float voiceMaxDistance(VoiceHandle handle) const noexcept override;
    float voiceRolloffFactor(VoiceHandle handle) const noexcept override;
    bool setVoicePositionSec(VoiceHandle handle, double seconds) noexcept override;
    double voicePositionSec(VoiceHandle handle) const noexcept override;
    double voiceDurationSec(VoiceHandle handle) const noexcept override;
    std::vector<VoiceSnapshot> activeVoiceSnapshots() const override;

    // Expose underlying deterministic mixer for tests and render pump.
    SoftwareAudioMixer& mixer() noexcept { return mixer_; }
    const SoftwareAudioMixer& mixer() const noexcept { return mixer_; }

private:
    void renderLoop() noexcept;

    mutable std::mutex mixerMutex_;
    SoftwareAudioMixer mixer_;
    bool initialized_ = false;
    std::atomic<bool> pumpActive_{false};
    std::atomic<bool> stopRequested_{false};
    std::uint32_t bufferFrameCount_ = 0;
    std::thread renderThread_;
    std::string statusMessage_;

#if defined(_WIN32) && defined(PP_AUDIO_ENABLE_WASAPI) && PP_AUDIO_ENABLE_WASAPI
    void* device_ = nullptr;        // IMMDevice*
    void* audioClient_ = nullptr;   // IAudioClient*
    void* renderClient_ = nullptr;  // IAudioRenderClient*
    void* renderEvent_ = nullptr;   // HANDLE
    bool didInitCom_ = false;
    std::uint16_t mixChannels_ = 2;
    std::uint16_t mixBitsPerSample_ = 32;
    bool mixIsFloat_ = true;
#endif
};

// Factory creating the requested backend. Falls back cleanly to a stubbed
// WasapiAudioBackend if WASAPI is unavailable or disabled at compile time.
std::unique_ptr<IAudioBackend> createAudioBackend(AudioBackendKind kind,
                                                  std::uint32_t sampleRate = 44100);

} // namespace pp::audio
