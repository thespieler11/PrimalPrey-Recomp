#pragma once

#include "core/audio_router.hpp"
#include "core/sound_refs.hpp"
#include "core/wave.hpp"
#include "core/wave_decode.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xaudio2.h>
#endif

namespace pp {

// Diagnostics reported by XAudio2PlaybackBackend.
struct XAudio2BackendStats {
    bool initialized = false;
    bool usingXAudio2Dll = false;
    std::uint64_t voicesStarted = 0u;
    std::uint64_t voicesStopped = 0u;
    std::uint64_t voicesFinished = 0u;
    std::uint64_t wavCacheHits = 0u;
    std::uint64_t wavCacheMisses = 0u;
    std::uint64_t wavDecodeFailures = 0u;
    std::uint64_t missingWavResolutions = 0u;
    std::uint64_t createVoiceFailures = 0u;
    std::uint64_t spatialUpdates = 0u;
    std::size_t activeSourceVoices = 0u;
    std::size_t cachedWavCount = 0u;
};

// Pure helper: builds a PCM16 mono WAVEFORMATEX description matching DecodedWave.
// Also validates sampleRate, channels, and non-empty PCM buffer bounds.
inline bool isValidDecodedWaveForPlayback(const DecodedWave& decoded) noexcept {
    return decoded.sampleRate > 0u &&
           decoded.channels > 0u &&
           !decoded.samples.empty() &&
           decoded.samples.size() <= (std::uint64_t{UINT32_MAX} / sizeof(std::int16_t));
}

// Pure helper: clamps pitchScale to XAudio2's safe default frequency ratio range.
inline float clampXAudio2FrequencyRatio(float pitchScale) noexcept {
    if (!std::isfinite(pitchScale) || pitchScale <= 0.0f) return 1.0f;
    return std::clamp(pitchScale, 0.25f, 4.0f);
}

// Pure helper: resolves a WAV file path on disk from a SoundIndex match or normalized soundName.
inline std::filesystem::path resolveAudioCueWavPath(
    const std::filesystem::path& audioDir,
    const AudioVoiceHandle& voice,
    const SoundIndex* soundIndex) {
    if (audioDir.empty()) return {};

    if (soundIndex != nullptr) {
        const auto& wavs = soundIndex->wavs();
        for (const std::size_t idx : voice.resolvedWavIndices) {
            if (idx >= wavs.size()) continue;
            const std::filesystem::path candidate = audioDir / wavs[idx].basename;
            std::error_code ec;
            if (std::filesystem::is_regular_file(candidate, ec) && !ec) {
                return candidate;
            }
        }
    }

    if (!voice.soundName.empty()) {
        std::string stem = voice.soundName;
        const std::string extLower = normalizeAsciiLower(
            std::filesystem::path(stem).extension().string());
        std::vector<std::filesystem::path> candidates;
        if (extLower == ".wav") {
            candidates.push_back(audioDir / stem);
        } else {
            candidates.push_back(audioDir / (stem + ".wav"));
            candidates.push_back(audioDir / (stem + ".WAV"));
        }
        for (const auto& candidate : candidates) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(candidate, ec) && !ec) {
                return candidate;
            }
        }
    }

    return {};
}

// Windows XAudio2 implementation of IAudioPlaybackBackend consuming AudioCueRouter
// cues and pp::decodeWave (MS ADPCM & PCM16).
//
// Dynamically loads xaudio2_9.dll (falling back to xaudio2_8.dll) so binaries remain
// link-clean without extra import libraries and degrade gracefully on headless hosts
// or environments without an active audio endpoint.
//
// Directly backs SPlayer::vtable[36] (0x004B68D0, vt=0x005C43A0) via
// IXAudio2SourceVoice::GetState(&state) (state.BuffersQueued > 0), matching
// voice->isPlaying() (0x518750).
class XAudio2PlaybackBackend final : public IAudioPlaybackBackend {
public:
    XAudio2PlaybackBackend() = default;
    ~XAudio2PlaybackBackend() override { shutdown(); }

    XAudio2PlaybackBackend(const XAudio2PlaybackBackend&) = delete;
    XAudio2PlaybackBackend& operator=(const XAudio2PlaybackBackend&) = delete;

    // Initializes XAudio2 engine + mastering voice and binds the audio directory/SoundIndex.
    // Returns false (non-throwing) if no XAudio2 DLL or audio output device is available.
    bool initialize(const std::filesystem::path& audioDir,
                    const SoundIndex* soundIndex = nullptr,
                    float masterVolume = 1.0f) {
        shutdown();
        audioDir_ = audioDir;
        soundIndex_ = soundIndex;
#if defined(_WIN32)
        using XAudio2CreateFn = HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);
        static const wchar_t* kDllNames[] = { L"xaudio2_9.dll", L"xaudio2_8.dll" };

        HMODULE mod = nullptr;
        XAudio2CreateFn createFn = nullptr;
        for (const wchar_t* dll : kDllNames) {
            HMODULE candidate = ::LoadLibraryW(dll);
            if (candidate == nullptr) continue;
            auto fn = reinterpret_cast<XAudio2CreateFn>(
                ::GetProcAddress(candidate, "XAudio2Create"));
            if (fn != nullptr) {
                mod = candidate;
                createFn = fn;
                break;
            }
            ::FreeLibrary(candidate);
        }
        if (createFn == nullptr) {
            return false;
        }

        const HRESULT coHr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(coHr)) {
            comInitialized_ = true;
        } else if (coHr != RPC_E_CHANGED_MODE) {
            ::FreeLibrary(mod);
            return false;
        }

        IXAudio2* engine = nullptr;
        HRESULT hr = createFn(&engine, 0u, XAUDIO2_DEFAULT_PROCESSOR);
        if (FAILED(hr) || engine == nullptr) {
            if (comInitialized_) {
                ::CoUninitialize();
                comInitialized_ = false;
            }
            ::FreeLibrary(mod);
            return false;
        }

        IXAudio2MasteringVoice* mastering = nullptr;
        hr = engine->CreateMasteringVoice(&mastering);
        if (FAILED(hr) || mastering == nullptr) {
            engine->Release();
            if (comInitialized_) {
                ::CoUninitialize();
                comInitialized_ = false;
            }
            ::FreeLibrary(mod);
            return false;
        }

        if (std::isfinite(masterVolume)) {
            mastering->SetVolume(std::clamp(masterVolume, 0.0f, 1.0f));
        }

        XAUDIO2_VOICE_DETAILS masterDetails{};
        mastering->GetVoiceDetails(&masterDetails);
        masteringChannels_ = masterDetails.InputChannels;

        xaudioModule_ = mod;
        engine_ = engine;
        masteringVoice_ = mastering;
        stats_.initialized = true;
        stats_.usingXAudio2Dll = true;
        return true;
#else
        (void)masterVolume;
        return false;
#endif
    }

    void setSoundIndex(const SoundIndex* soundIndex) noexcept {
        soundIndex_ = soundIndex;
    }

    void setSpatialParams(const AudioSpatialParams& params) noexcept {
        spatialParams_ = params;
        updateAllVoiceSpatialization();
    }

    const AudioSpatialParams& spatialParams() const noexcept {
        return spatialParams_;
    }

    const AudioListenerState& listenerState() const noexcept {
        return listener_;
    }

    void shutdown() noexcept {
#if defined(_WIN32)
        for (auto& kv : activeVoices_) {
            if (kv.second.voice != nullptr) {
                kv.second.voice->Stop(0u);
                kv.second.voice->DestroyVoice();
                kv.second.voice = nullptr;
            }
        }
        activeVoices_.clear();
        if (masteringVoice_ != nullptr) {
            masteringVoice_->DestroyVoice();
            masteringVoice_ = nullptr;
        }
        if (engine_ != nullptr) {
            engine_->Release();
            engine_ = nullptr;
        }
        if (comInitialized_) {
            ::CoUninitialize();
            comInitialized_ = false;
        }
        if (xaudioModule_ != nullptr) {
            ::FreeLibrary(xaudioModule_);
            xaudioModule_ = nullptr;
        }
#endif
        wavCache_.clear();
        stats_.initialized = false;
        stats_.usingXAudio2Dll = false;
        stats_.activeSourceVoices = 0u;
        stats_.cachedWavCount = 0u;
    }

    bool isInitialized() const noexcept { return stats_.initialized; }
    const XAudio2BackendStats& stats() const noexcept { return stats_; }

    // Pre-registers an already-decoded WAV buffer under normalized stem key.
    bool cacheDecodedWave(std::string_view nameOrStem, DecodedWave decoded) {
        if (!isValidDecodedWaveForPlayback(decoded)) return false;
        std::string key = normalizeWavStem(nameOrStem);
        if (key.empty()) return false;
        wavCache_[std::move(key)] = std::make_shared<DecodedWave>(std::move(decoded));
        stats_.cachedWavCount = wavCache_.size();
        return true;
    }

    void onVoiceStarted(const AudioVoiceHandle& voice) override {
#if defined(_WIN32)
        if (!stats_.initialized || engine_ == nullptr) return;
        const std::shared_ptr<DecodedWave> pcm = resolveOrDecodeWave(voice);
        if (!pcm || !isValidDecodedWaveForPlayback(*pcm)) {
            ++stats_.missingWavResolutions;
            return;
        }

        // Stop any existing voice with the same id before replacing.
        onVoiceStopped(voice.id);

        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = pcm->channels;
        wfx.nSamplesPerSec = pcm->sampleRate;
        wfx.wBitsPerSample = 16u;
        wfx.nBlockAlign = static_cast<WORD>((wfx.nChannels * wfx.wBitsPerSample) / 8u);
        wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
        wfx.cbSize = 0u;

        IXAudio2SourceVoice* srcVoice = nullptr;
        HRESULT hr = engine_->CreateSourceVoice(&srcVoice, &wfx);
        if (FAILED(hr) || srcVoice == nullptr) {
            ++stats_.createVoiceFailures;
            return;
        }

        XAUDIO2_BUFFER buffer{};
        buffer.AudioBytes = static_cast<UINT32>(pcm->samples.size() * sizeof(std::int16_t));
        buffer.pAudioData = reinterpret_cast<const BYTE*>(pcm->samples.data());
        buffer.Flags = XAUDIO2_END_OF_STREAM;
        if (voice.looping) {
            buffer.LoopCount = XAUDIO2_LOOP_INFINITE;
        }

        hr = srcVoice->SubmitSourceBuffer(&buffer);
        if (FAILED(hr)) {
            srcVoice->DestroyVoice();
            ++stats_.createVoiceFailures;
            return;
        }

        srcVoice->SetFrequencyRatio(clampXAudio2FrequencyRatio(voice.pitchScale));
        hr = srcVoice->Start(0u);
        if (FAILED(hr)) {
            srcVoice->DestroyVoice();
            ++stats_.createVoiceFailures;
            return;
        }

        ActiveVoice entry{};
        entry.voice = srcVoice;
        entry.pcm = pcm;
        entry.looping = voice.looping;
        entry.position = voice.position;
        entry.spatialized = isVoiceSpatialized(
            voice.soundGroup.empty() ? nullptr : voice.soundGroup.c_str());
        entry.inputChannels = pcm->channels;
        applyVoiceSpatialization(entry);
        activeVoices_[voice.id] = std::move(entry);
        ++stats_.voicesStarted;
        stats_.activeSourceVoices = activeVoices_.size();
#else
        (void)voice;
#endif
    }

    void onVoiceStopped(std::uint64_t voiceId) override {
#if defined(_WIN32)
        const auto it = activeVoices_.find(voiceId);
        if (it == activeVoices_.end()) return;
        if (it->second.voice != nullptr) {
            it->second.voice->Stop(0u);
            it->second.voice->DestroyVoice();
            it->second.voice = nullptr;
        }
        activeVoices_.erase(it);
        ++stats_.voicesStopped;
        stats_.activeSourceVoices = activeVoices_.size();
#else
        (void)voiceId;
#endif
    }

    void onAdvance(double /*dtSeconds*/) override {
#if defined(_WIN32)
        for (auto it = activeVoices_.begin(); it != activeVoices_.end();) {
            if (it->second.voice == nullptr) {
                it = activeVoices_.erase(it);
                continue;
            }
            if (!it->second.looping) {
                XAUDIO2_VOICE_STATE state{};
                it->second.voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
                if (state.BuffersQueued == 0u) {
                    it->second.voice->DestroyVoice();
                    it = activeVoices_.erase(it);
                    ++stats_.voicesFinished;
                    continue;
                }
            }
            ++it;
        }
        stats_.activeSourceVoices = activeVoices_.size();
#endif
    }

    bool isVoicePlaying(std::uint64_t voiceId) const noexcept override {
#if defined(_WIN32)
        const auto it = activeVoices_.find(voiceId);
        if (it == activeVoices_.end() || it->second.voice == nullptr) {
            return false;
        }
        XAUDIO2_VOICE_STATE state{};
        it->second.voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        return state.BuffersQueued > 0u;
#else
        (void)voiceId;
        return false;
#endif
    }

    void onVoiceUpdated(const AudioVoiceHandle& voice) override {
#if defined(_WIN32)
        const auto it = activeVoices_.find(voice.id);
        if (it == activeVoices_.end() || it->second.voice == nullptr) return;
        it->second.position = voice.position;
        it->second.voice->SetFrequencyRatio(clampXAudio2FrequencyRatio(voice.pitchScale));
        applyVoiceSpatialization(it->second);
#else
        (void)voice;
#endif
    }

    void onListenerUpdated(const AudioListenerState& listener) override {
        listener_ = listener;
        updateAllVoiceSpatialization();
    }

private:
    std::shared_ptr<DecodedWave> resolveOrDecodeWave(const AudioVoiceHandle& voice) {
        const std::string primaryKey = normalizeWavStem(voice.soundName);
        if (!primaryKey.empty()) {
            const auto it = wavCache_.find(primaryKey);
            if (it != wavCache_.end()) {
                ++stats_.wavCacheHits;
                return it->second;
            }
        }

        if (soundIndex_ != nullptr) {
            const auto& wavs = soundIndex_->wavs();
            for (const std::size_t idx : voice.resolvedWavIndices) {
                if (idx >= wavs.size()) continue;
                const auto it = wavCache_.find(wavs[idx].normalizedStem);
                if (it != wavCache_.end()) {
                    ++stats_.wavCacheHits;
                    return it->second;
                }
            }
        }

        const std::filesystem::path wavPath =
            resolveAudioCueWavPath(audioDir_, voice, soundIndex_);
        if (wavPath.empty()) {
            return nullptr;
        }

        ++stats_.wavCacheMisses;
        try {
            Reader reader(wavPath);
            const Wave wave(reader);
            DecodedWave decoded = decodeWave(wave, reader);
            if (!isValidDecodedWaveForPlayback(decoded)) {
                ++stats_.wavDecodeFailures;
                return nullptr;
            }
            auto ptr = std::make_shared<DecodedWave>(std::move(decoded));
            std::string stemKey = normalizeWavStem(wavPath.filename().string());
            if (!stemKey.empty()) {
                wavCache_[stemKey] = ptr;
            }
            if (!primaryKey.empty() && primaryKey != stemKey) {
                wavCache_[primaryKey] = ptr;
            }
            stats_.cachedWavCount = wavCache_.size();
            return ptr;
        } catch (...) {
            ++stats_.wavDecodeFailures;
            return nullptr;
        }
    }

#if defined(_WIN32)
    struct ActiveVoice {
        IXAudio2SourceVoice* voice = nullptr;
        std::shared_ptr<DecodedWave> pcm;
        bool looping = false;
        Point position{0.0f, 0.0f, 0.0f};
        bool spatialized = true;
        UINT32 inputChannels = 1u;
    };

    void applyVoiceSpatialization(ActiveVoice& entry) noexcept {
        if (entry.voice == nullptr) return;
        const AudioSpatialGain spatial = computeAudioSpatialGain(
            entry.position, listener_, spatialParams_, entry.spatialized);
        entry.voice->SetVolume(spatial.gain);
        if (masteringVoice_ != nullptr && masteringChannels_ == 2u && entry.inputChannels == 1u) {
            // Equal-power stereo pan from pan in [-1, 1].
            const float angle = (spatial.pan + 1.0f) * 0.7853981633974483f; // pi / 4
            const float matrix[2] = { std::cos(angle), std::sin(angle) };
            entry.voice->SetOutputMatrix(masteringVoice_, 1u, 2u, matrix);
        }
        ++stats_.spatialUpdates;
    }

    void updateAllVoiceSpatialization() noexcept {
        for (auto& kv : activeVoices_) {
            applyVoiceSpatialization(kv.second);
        }
    }

    HMODULE xaudioModule_ = nullptr;
    IXAudio2* engine_ = nullptr;
    IXAudio2MasteringVoice* masteringVoice_ = nullptr;
    UINT32 masteringChannels_ = 2u;
    bool comInitialized_ = false;
    std::unordered_map<std::uint64_t, ActiveVoice> activeVoices_;
#else
    void updateAllVoiceSpatialization() noexcept {}
#endif

    std::filesystem::path audioDir_;
    const SoundIndex* soundIndex_ = nullptr;
    AudioListenerState listener_{};
    AudioSpatialParams spatialParams_{};
    std::unordered_map<std::string, std::shared_ptr<DecodedWave>> wavCache_;
    XAudio2BackendStats stats_{};
};

} // namespace pp
