#include "audio/wasapi_backend.hpp"

#if defined(_WIN32) && defined(PP_AUDIO_ENABLE_WASAPI) && PP_AUDIO_ENABLE_WASAPI
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <windows.h>
#endif

namespace pp::audio {

WasapiAudioBackend::WasapiAudioBackend(std::uint32_t requestedSampleRate) noexcept
    : mixer_(requestedSampleRate) {
#if defined(_WIN32) && defined(PP_AUDIO_ENABLE_WASAPI) && PP_AUDIO_ENABLE_WASAPI
    statusMessage_ = "WASAPI ready (not initialized)";
#else
    statusMessage_ = "WASAPI disabled at compile time (PP_AUDIO_ENABLE_WASAPI=0)";
#endif
}

WasapiAudioBackend::~WasapiAudioBackend() {
    shutdown();
}

bool WasapiAudioBackend::initialize() {
    if (initialized_) return true;
#if defined(_WIN32) && defined(PP_AUDIO_ENABLE_WASAPI) && PP_AUDIO_ENABLE_WASAPI
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool didInitCom = SUCCEEDED(hr);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        statusMessage_ = "CoInitializeEx failed";
        return false;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                          __uuidof(IMMDeviceEnumerator),
                          reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) {
        statusMessage_ = "Failed to create MMDeviceEnumerator";
        if (didInitCom) CoUninitialize();
        return false;
    }

    IMMDevice* device = nullptr;
    hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    enumerator->Release();
    if (FAILED(hr) || !device) {
        statusMessage_ = "No default audio render endpoint";
        if (didInitCom) CoUninitialize();
        return false;
    }

    // Device endpoint verified; full threaded render pump remains optional.
    device->Release();
    if (didInitCom) CoUninitialize();
    initialized_ = true;
    statusMessage_ = "WASAPI default render endpoint verified";
    return true;
#else
    statusMessage_ = "WASAPI disabled at compile time (PP_AUDIO_ENABLE_WASAPI=0)";
    return false;
#endif
}

void WasapiAudioBackend::shutdown() noexcept {
    if (!initialized_) return;
    mixer_.stopAll();
    initialized_ = false;
}

std::uint32_t WasapiAudioBackend::outputSampleRate() const noexcept {
    return mixer_.outputSampleRate();
}

VoiceHandle WasapiAudioBackend::play(const AudioClip& clip,
                                     const SpatialSoundParams& params) {
    if (!initialized_) return kInvalidVoice;
    return mixer_.play(clip, params);
}

void WasapiAudioBackend::stop(VoiceHandle handle) {
    mixer_.stop(handle);
}

void WasapiAudioBackend::stopAll() {
    mixer_.stopAll();
}

bool WasapiAudioBackend::isPlaying(VoiceHandle handle) const noexcept {
    return mixer_.isPlaying(handle);
}

std::size_t WasapiAudioBackend::activeVoiceCount() const noexcept {
    return mixer_.activeVoiceCount();
}

void WasapiAudioBackend::setListener(const ListenerState& listener) noexcept {
    mixer_.setListener(listener);
}

void WasapiAudioBackend::setMasterGain(float gain) noexcept {
    mixer_.setMasterGain(gain);
}

float WasapiAudioBackend::masterGain() const noexcept {
    return mixer_.masterGain();
}

std::unique_ptr<IAudioBackend> createAudioBackend(AudioBackendKind kind,
                                                  std::uint32_t sampleRate) {
    switch (kind) {
    case AudioBackendKind::Software:
        return std::make_unique<SoftwareAudioMixer>(sampleRate);
    case AudioBackendKind::Wasapi:
        return std::make_unique<WasapiAudioBackend>(sampleRate);
    case AudioBackendKind::Null:
    default:
        return std::make_unique<NullAudioBackend>(sampleRate);
    }
}

} // namespace pp::audio
