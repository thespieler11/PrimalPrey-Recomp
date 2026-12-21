#include "audio/wasapi_backend.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#if defined(_WIN32) && defined(PP_AUDIO_ENABLE_WASAPI) && PP_AUDIO_ENABLE_WASAPI
#include <audioclient.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <windows.h>
#endif

namespace pp::audio {

namespace {

#if defined(_WIN32) && defined(PP_AUDIO_ENABLE_WASAPI) && PP_AUDIO_ENABLE_WASAPI
bool isFloatMixFormat(const WAVEFORMATEX* fmt) noexcept {
    if (!fmt) return false;
    if (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        fmt->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(fmt);
        return IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != 0;
    }
    return false;
}

std::int16_t floatToPcm16(float s) noexcept {
    if (!std::isfinite(s)) return 0;
    const float clamped = std::clamp(s, -1.0f, 1.0f);
    return static_cast<std::int16_t>(clamped * 32767.0f);
}
#endif

} // namespace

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
    didInitCom_ = SUCCEEDED(hr);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        didInitCom_ = false;
        statusMessage_ = "CoInitializeEx failed";
        return false;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                          __uuidof(IMMDeviceEnumerator),
                          reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) {
        statusMessage_ = "Failed to create MMDeviceEnumerator";
        shutdown();
        return false;
    }

    IMMDevice* device = nullptr;
    hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    enumerator->Release();
    if (FAILED(hr) || !device) {
        statusMessage_ = "No default audio render endpoint";
        shutdown();
        return false;
    }
    device_ = device;

    IAudioClient* audioClient = nullptr;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void**>(&audioClient));
    if (FAILED(hr) || !audioClient) {
        statusMessage_ = "IMMDevice::Activate(IAudioClient) failed";
        shutdown();
        return false;
    }
    audioClient_ = audioClient;

    WAVEFORMATEX* mixFmt = nullptr;
    hr = audioClient->GetMixFormat(&mixFmt);
    if (FAILED(hr) || !mixFmt) {
        statusMessage_ = "IAudioClient::GetMixFormat failed";
        shutdown();
        return false;
    }

    mixChannels_ = mixFmt->nChannels;
    mixBitsPerSample_ = mixFmt->wBitsPerSample;
    mixIsFloat_ = isFloatMixFormat(mixFmt);
    const std::uint32_t mixRate = mixFmt->nSamplesPerSec;
    if (mixRate == 0 || mixChannels_ == 0) {
        CoTaskMemFree(mixFmt);
        statusMessage_ = "IAudioClient::GetMixFormat returned invalid rate/channels";
        shutdown();
        return false;
    }

    // 20 ms shared-mode buffer duration in 100-nanosecond units.
    constexpr REFERENCE_TIME kBufferDuration = 200000;
    const DWORD streamFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
    hr = audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags,
                                 kBufferDuration, 0, mixFmt, nullptr);
    CoTaskMemFree(mixFmt);
    if (FAILED(hr)) {
        statusMessage_ = "IAudioClient::Initialize(shared, event) failed";
        shutdown();
        return false;
    }

    HANDLE eventHandle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!eventHandle) {
        statusMessage_ = "CreateEventW failed for WASAPI render event";
        shutdown();
        return false;
    }
    renderEvent_ = eventHandle;

    hr = audioClient->SetEventHandle(eventHandle);
    if (FAILED(hr)) {
        statusMessage_ = "IAudioClient::SetEventHandle failed";
        shutdown();
        return false;
    }

    UINT32 bufferFrames = 0;
    hr = audioClient->GetBufferSize(&bufferFrames);
    if (FAILED(hr) || bufferFrames == 0) {
        statusMessage_ = "IAudioClient::GetBufferSize failed";
        shutdown();
        return false;
    }
    bufferFrameCount_ = bufferFrames;

    IAudioRenderClient* renderClient = nullptr;
    hr = audioClient->GetService(__uuidof(IAudioRenderClient),
                                 reinterpret_cast<void**>(&renderClient));
    if (FAILED(hr) || !renderClient) {
        statusMessage_ = "IAudioClient::GetService(IAudioRenderClient) failed";
        shutdown();
        return false;
    }
    renderClient_ = renderClient;

    // Recreate mixer at device mix sample rate while preserving output settings.
    {
        std::lock_guard<std::mutex> lock(mixerMutex_);
        const float savedGain = mixer_.masterGain();
        const bool savedMuted = mixer_.isMuted();
        const OutputLimiterMode savedLimiter = mixer_.limiterMode();
        const float savedBalance = mixer_.outputBalance();
        const bool savedMono = mixer_.isOutputMono();
        mixer_ = SoftwareAudioMixer(mixRate);
        mixer_.setMasterGain(savedGain);
        mixer_.setMuted(savedMuted);
        mixer_.setLimiterMode(savedLimiter);
        mixer_.setOutputBalance(savedBalance);
        mixer_.setOutputMono(savedMono);
    }

    // Pre-fill initial buffer with silence before starting the stream.
    BYTE* initialData = nullptr;
    if (SUCCEEDED(renderClient->GetBuffer(bufferFrames, &initialData)) && initialData) {
        renderClient->ReleaseBuffer(bufferFrames, AUDCLNT_BUFFERFLAGS_SILENT);
    }

    hr = audioClient->Start();
    if (FAILED(hr)) {
        statusMessage_ = "IAudioClient::Start failed";
        shutdown();
        return false;
    }

    stopRequested_.store(false);
    pumpActive_.store(true);
    initialized_ = true;
    renderThread_ = std::thread(&WasapiAudioBackend::renderLoop, this);
    statusMessage_ = "WASAPI shared-mode event-driven render pump running";
    return true;
#else
    statusMessage_ = "WASAPI disabled at compile time (PP_AUDIO_ENABLE_WASAPI=0)";
    return false;
#endif
}

void WasapiAudioBackend::renderLoop() noexcept {
#if defined(_WIN32) && defined(PP_AUDIO_ENABLE_WASAPI) && PP_AUDIO_ENABLE_WASAPI
    auto* audioClient = static_cast<IAudioClient*>(audioClient_);
    auto* renderClient = static_cast<IAudioRenderClient*>(renderClient_);
    auto eventHandle = static_cast<HANDLE>(renderEvent_);
    if (!audioClient || !renderClient || !eventHandle || mixChannels_ == 0) {
        pumpActive_.store(false);
        return;
    }

    std::vector<float> stereoScratch;
    while (!stopRequested_.load()) {
        const DWORD waitRes = WaitForSingleObject(eventHandle, 100);
        if (stopRequested_.load()) break;
        if (waitRes != WAIT_OBJECT_0) continue;

        UINT32 paddingFrames = 0;
        if (FAILED(audioClient->GetCurrentPadding(&paddingFrames))) break;
        if (paddingFrames >= bufferFrameCount_) continue;
        const UINT32 framesToWrite = bufferFrameCount_ - paddingFrames;

        BYTE* dst = nullptr;
        if (FAILED(renderClient->GetBuffer(framesToWrite, &dst)) || !dst) continue;

        {
            std::lock_guard<std::mutex> lock(mixerMutex_);
            mixer_.mixFloat(framesToWrite, stereoScratch);
        }

        if (mixIsFloat_ && mixBitsPerSample_ == 32) {
            auto* outF = reinterpret_cast<float*>(dst);
            const std::size_t channels = static_cast<std::size_t>(mixChannels_);
            for (UINT32 i = 0; i < framesToWrite; ++i) {
                const std::size_t fi = static_cast<std::size_t>(i);
                const float l = stereoScratch[fi * 2 + 0];
                const float r = stereoScratch[fi * 2 + 1];
                if (channels == 1) {
                    outF[fi] = 0.5f * (l + r);
                } else {
                    for (std::size_t ch = 0; ch < channels; ++ch) {
                        outF[fi * channels + ch] = (ch == 0) ? l : ((ch == 1) ? r : 0.0f);
                    }
                }
            }
        } else if (!mixIsFloat_ && mixBitsPerSample_ == 16) {
            auto* outI = reinterpret_cast<std::int16_t*>(dst);
            const std::size_t channels = static_cast<std::size_t>(mixChannels_);
            for (UINT32 i = 0; i < framesToWrite; ++i) {
                const std::size_t fi = static_cast<std::size_t>(i);
                const float l = stereoScratch[fi * 2 + 0];
                const float r = stereoScratch[fi * 2 + 1];
                if (channels == 1) {
                    outI[fi] = floatToPcm16(0.5f * (l + r));
                } else {
                    const std::int16_t li = floatToPcm16(l);
                    const std::int16_t ri = floatToPcm16(r);
                    for (std::size_t ch = 0; ch < channels; ++ch) {
                        outI[fi * channels + ch] = (ch == 0) ? li : ((ch == 1) ? ri : 0);
                    }
                }
            }
        } else {
            renderClient->ReleaseBuffer(framesToWrite, AUDCLNT_BUFFERFLAGS_SILENT);
            continue;
        }

        renderClient->ReleaseBuffer(framesToWrite, 0);
    }
    pumpActive_.store(false);
#endif
}

void WasapiAudioBackend::shutdown() noexcept {
    stopRequested_.store(true);
#if defined(_WIN32) && defined(PP_AUDIO_ENABLE_WASAPI) && PP_AUDIO_ENABLE_WASAPI
    if (renderEvent_) {
        SetEvent(static_cast<HANDLE>(renderEvent_));
    }
    if (renderThread_.joinable()) {
        renderThread_.join();
    }
    if (audioClient_) {
        static_cast<IAudioClient*>(audioClient_)->Stop();
    }
    if (renderClient_) {
        static_cast<IAudioRenderClient*>(renderClient_)->Release();
        renderClient_ = nullptr;
    }
    if (audioClient_) {
        static_cast<IAudioClient*>(audioClient_)->Release();
        audioClient_ = nullptr;
    }
    if (device_) {
        static_cast<IMMDevice*>(device_)->Release();
        device_ = nullptr;
    }
    if (renderEvent_) {
        CloseHandle(static_cast<HANDLE>(renderEvent_));
        renderEvent_ = nullptr;
    }
    bufferFrameCount_ = 0;
    pumpActive_.store(false);
    {
        std::lock_guard<std::mutex> lock(mixerMutex_);
        mixer_.stopAll();
    }
    if (didInitCom_) {
        CoUninitialize();
        didInitCom_ = false;
    }
    initialized_ = false;
#else
    if (renderThread_.joinable()) {
        renderThread_.join();
    }
    if (!initialized_) return;
    {
        std::lock_guard<std::mutex> lock(mixerMutex_);
        mixer_.stopAll();
    }
    pumpActive_.store(false);
    bufferFrameCount_ = 0;
    initialized_ = false;
#endif
}

std::uint32_t WasapiAudioBackend::outputSampleRate() const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.outputSampleRate();
}

VoiceHandle WasapiAudioBackend::play(const AudioClip& clip,
                                     const SpatialSoundParams& params) {
    if (!initialized_) return kInvalidVoice;
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.play(clip, params);
}

void WasapiAudioBackend::stop(VoiceHandle handle) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    mixer_.stop(handle);
}

void WasapiAudioBackend::stopAll() {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    mixer_.stopAll();
}

bool WasapiAudioBackend::isPlaying(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.isPlaying(handle);
}

std::size_t WasapiAudioBackend::activeVoiceCount() const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.activeVoiceCount();
}

void WasapiAudioBackend::setListener(const ListenerState& listener) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    mixer_.setListener(listener);
}

void WasapiAudioBackend::setMasterGain(float gain) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    mixer_.setMasterGain(gain);
}

float WasapiAudioBackend::masterGain() const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.masterGain();
}

void WasapiAudioBackend::setMuted(bool muted) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    mixer_.setMuted(muted);
}

bool WasapiAudioBackend::isMuted() const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.isMuted();
}

OutputMeterSnapshot WasapiAudioBackend::outputMeter() const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.outputMeter();
}

void WasapiAudioBackend::resetOutputMeter() noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    mixer_.resetOutputMeter();
}

void WasapiAudioBackend::setLimiterMode(OutputLimiterMode mode) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    mixer_.setLimiterMode(mode);
}

OutputLimiterMode WasapiAudioBackend::limiterMode() const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.limiterMode();
}

void WasapiAudioBackend::setOutputBalance(float balance) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    mixer_.setOutputBalance(balance);
}

float WasapiAudioBackend::outputBalance() const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.outputBalance();
}

void WasapiAudioBackend::setOutputMono(bool mono) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    mixer_.setOutputMono(mono);
}

bool WasapiAudioBackend::isOutputMono() const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.isOutputMono();
}

bool WasapiAudioBackend::updateVoiceParams(VoiceHandle handle,
                                           const SpatialSoundParams& params) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.updateVoiceParams(handle, params);
}

bool WasapiAudioBackend::setVoicePaused(VoiceHandle handle, bool paused) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setVoicePaused(handle, paused);
}

bool WasapiAudioBackend::isVoicePaused(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.isVoicePaused(handle);
}

bool WasapiAudioBackend::setVoicePlaybackRate(VoiceHandle handle, float rate) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setVoicePlaybackRate(handle, rate);
}

float WasapiAudioBackend::voicePlaybackRate(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.voicePlaybackRate(handle);
}

bool WasapiAudioBackend::setVoiceGain(VoiceHandle handle, float gain) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setVoiceGain(handle, gain);
}

float WasapiAudioBackend::voiceGain(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.voiceGain(handle);
}

bool WasapiAudioBackend::fadeVoiceGain(VoiceHandle handle,
                                       float targetGain,
                                       double durationSec,
                                       bool stopAtEnd) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.fadeVoiceGain(handle, targetGain, durationSec, stopAtEnd);
}

bool WasapiAudioBackend::isVoiceFading(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.isVoiceFading(handle);
}

bool WasapiAudioBackend::setVoiceLoop(VoiceHandle handle, bool loop) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setVoiceLoop(handle, loop);
}

bool WasapiAudioBackend::isVoiceLooping(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.isVoiceLooping(handle);
}

bool WasapiAudioBackend::setVoicePosition(VoiceHandle handle,
                                          const Vec3& position) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setVoicePosition(handle, position);
}

Vec3 WasapiAudioBackend::voicePosition(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.voicePosition(handle);
}

bool WasapiAudioBackend::setVoicePositional(VoiceHandle handle,
                                            bool positional) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setVoicePositional(handle, positional);
}

bool WasapiAudioBackend::isVoicePositional(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.isVoicePositional(handle);
}

std::size_t WasapiAudioBackend::stopStem(std::string_view stem) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.stopStem(stem);
}

std::size_t WasapiAudioBackend::setStemPaused(std::string_view stem, bool paused) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setStemPaused(stem, paused);
}

std::size_t WasapiAudioBackend::setAllVoicesPaused(bool paused) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setAllVoicesPaused(paused);
}

std::size_t WasapiAudioBackend::activeStemCount(std::string_view stem) const {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.activeStemCount(stem);
}

std::size_t WasapiAudioBackend::setStemGain(std::string_view stem, float gain) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setStemGain(stem, gain);
}

std::size_t WasapiAudioBackend::setStemPlaybackRate(std::string_view stem, float rate) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setStemPlaybackRate(stem, rate);
}

std::size_t WasapiAudioBackend::setStemLoop(std::string_view stem, bool loop) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setStemLoop(stem, loop);
}

std::size_t WasapiAudioBackend::setStemPositional(std::string_view stem, bool positional) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setStemPositional(stem, positional);
}

std::size_t WasapiAudioBackend::setStemPosition(std::string_view stem, const Vec3& position) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setStemPosition(stem, position);
}

std::size_t WasapiAudioBackend::setStemRange(std::string_view stem,
                                             float minDistance,
                                             float maxDistance,
                                             float rolloffFactor) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setStemRange(stem, minDistance, maxDistance, rolloffFactor);
}

std::size_t WasapiAudioBackend::setStemPositionSec(std::string_view stem, double seconds) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setStemPositionSec(stem, seconds);
}

std::size_t WasapiAudioBackend::fadeStem(std::string_view stem,
                                         float targetGain,
                                         double durationSec,
                                         bool stopAtEnd) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.fadeStem(stem, targetGain, durationSec, stopAtEnd);
}

std::size_t WasapiAudioBackend::fadeAllVoices(float targetGain,
                                              double durationSec,
                                              bool stopAtEnd) {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.fadeAllVoices(targetGain, durationSec, stopAtEnd);
}

bool WasapiAudioBackend::setVoiceRange(VoiceHandle handle,
                                       float minDistance,
                                       float maxDistance,
                                       float rolloffFactor) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setVoiceRange(handle, minDistance, maxDistance, rolloffFactor);
}

float WasapiAudioBackend::voiceMinDistance(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.voiceMinDistance(handle);
}

float WasapiAudioBackend::voiceMaxDistance(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.voiceMaxDistance(handle);
}

float WasapiAudioBackend::voiceRolloffFactor(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.voiceRolloffFactor(handle);
}

bool WasapiAudioBackend::setVoicePositionSec(VoiceHandle handle, double seconds) noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.setVoicePositionSec(handle, seconds);
}

double WasapiAudioBackend::voicePositionSec(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.voicePositionSec(handle);
}

double WasapiAudioBackend::voiceDurationSec(VoiceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.voiceDurationSec(handle);
}

std::vector<VoiceSnapshot> WasapiAudioBackend::activeVoiceSnapshots() const {
    std::lock_guard<std::mutex> lock(mixerMutex_);
    return mixer_.activeVoiceSnapshots();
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
