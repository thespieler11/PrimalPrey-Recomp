#pragma once

#include "core/sound_refs.hpp"
#include "core/wave.hpp"
#include "core/wave_decode.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pp::audio {

// DirectSound (DSOUND.dll, VA 0x005EC552) millibel range used by weather.sss
// LoopMinVolume (-10000 mB = -100 dB = silence, 0 mB = full volume).
inline constexpr std::int32_t kMinMillibels = -10000;
inline constexpr std::int32_t kMaxMillibels = 0;

// Constants & flags disassembled from PrimalPrey.exe (SHA-256 4FE6AEB8...B6278):
// - 0x004C009A..0x004C0144 (SDinoSound attenuation in millibels):
//     sound == nullptr fallback: minDistance = 50.0f (0x42480000 @ 0x004C00BB),
//                                maxDistance = 400.0f (0x43C80000 @ 0x004C00C2)
//     distance > maxDistance  -> -10000 mB (0xFFFFD8F0 @ 0x004C013C)
//     distance <= minDistance -> 0 mB (@ 0x004C00FD)
//     otherwise: t = (d - minD) / (maxD - minD)
//                factor = 1.0f - 0.5f * t   (f64 0.5 @ 0x005C18F0, f32 1.0 @ 0x005C0EE8)
//                mB = int(10000.0f * factor) - 10000  (f32 10000.0 @ 0x005C45B8)
// - 0x004C48A4 (SSound::Create3DBuffer):
//     3D buffer caps = 0x200B2 (DSBCAPS_STATIC | DSBCAPS_CTRL3D | DSBCAPS_CTRLFREQUENCY |
//                               DSBCAPS_CTRLVOLUME | DSBCAPS_MUTE3DATMAXDISTANCE) @ 0x004C48DB
//     2D buffer caps = 0x000E2 (DSBCAPS_STATIC | DSBCAPS_CTRLFREQUENCY | DSBCAPS_CTRLPAN |
//                               DSBCAPS_CTRLVOLUME) @ 0x004C4A45
// - 0x004C4AA9 (SSound distance helper): returns 10000.0f (0x005C1F78 @ 0x004C4AD2, 0x004C4B02)
//     when listener or 3D buffer is null, triggering the >= 400.0f cull check at 0x004C5A0C
//     (f32 400.0f @ 0x005C1634).
// - 0x004C1A07 / 0x004C28C0: SetMinDistance (+0x64) / SetMaxDistance (+0x60) with DS3D_DEFERRED=1;
//     0x004C40B0 commits deferred settings via IDirectSound3DListener::CommitDeferredSettings.
// - 0x005C1FC0 (f32 0.001f)   xref 0x004C0271 SDinoSound::vtable[0] (vt=0x005C45C0)
inline constexpr float kSoundCreate3DBufferRange400 = 400.0f;
inline constexpr float kSoundDefaultMinDistance = 50.0f;
inline constexpr float kSoundDefaultMaxDistance = 400.0f;
inline constexpr float kSoundAttenuationHalfSlope = 0.5f;
inline constexpr float kSoundMaxDistance10000 = 10000.0f;
inline constexpr float kSoundDistanceEpsilon001 = 0.001f;
// Exact disassembly parity from PrimalPrey.exe SSoundEmitterInfo::Init (0x00593690),
// called from SSoundEmitter ctors (0x005936D0, 0x00593740):
//   +0x2C (SSoundEmitter+0x64) = 0x40A00000 = 5.0f   (SetMinDistance via 0x004CA2E0 -> 0x00592820)
//   +0x28 (SSoundEmitter+0x60) = 0x43480000 = 200.0f (SetMaxDistance via 0x004CA2C0 -> 0x005927E0)
//   DirectSound3D default rolloff factor = 1.0f (never overridden by SDXSound/SDXSound3DListener).
inline constexpr float kSoundEmitterMinDistance = 5.0f;
inline constexpr float kSoundEmitterMaxDistance = 200.0f;
inline constexpr float kSoundEmitterRolloffFactor = 1.0f;
inline constexpr std::uint32_t kDsbcaps3DBuffer = 0x200B2u;
inline constexpr std::uint32_t kDsbcaps2DBuffer = 0x000E2u;

// Convert DirectSound millibels [-10000, 0] to linear amplitude [0.0, 1.0].
float millibelsToLinear(std::int32_t millibels) noexcept;

// Convert linear amplitude [0.0, 1.0] to DirectSound millibels [-10000, 0].
std::int32_t linearToMillibels(float gain) noexcept;

// Exact disassembly parity for SDinoSound distance attenuation (0x004C009A..0x004C0144).
// Returns DirectSound millibels in [-10000, 0].
std::int32_t computeDinoSoundMillibels(float distance,
                                       float minDistance = kSoundDefaultMinDistance,
                                       float maxDistance = kSoundDefaultMaxDistance) noexcept;

// Exact disassembly parity for SSound 3D cull threshold at 0x004C5A0C (distance >= 400.0f).
bool shouldCull3DSoundAtDistance(float distance) noexcept;

enum class AudioCueCategory {
    Unknown = 0,
    WeaponFire,
    WeaponReload,
    WeaponNoAmmo,
    FootstepDirt,
    FootstepWater,
    DinoVocal,
    DinoPain,
    DinoDeath,
    PlayerPain,
    PlayerDeath,
    AmbientLoop,
    WeatherThunder,
    UiClick,
};

const char* audioCueCategoryName(AudioCueCategory category) noexcept;

// Classify a WAV stem (case-insensitive, with or without ".wav") into a
// high-level gameplay cue category using Primal Prey's corpus naming.
AudioCueCategory classifyWavStem(std::string_view wavName);

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct ListenerState {
    Vec3 position{};
    Vec3 forward{0.0f, 0.0f, 1.0f};
    Vec3 right{1.0f, 0.0f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
};

inline constexpr float kMinPlaybackRate = 0.25f;
inline constexpr float kMaxPlaybackRate = 4.0f;

enum class AttenuationModel {
    // Smooth inverse-distance clamped rolloff faded to 0 at maxDistance.
    InverseClamped = 0,
    // Exact SDinoSound millibel ramp (0x004C009A..0x004C0144): 0 mB inside minDistance,
    // linear ramp to -5000 mB at maxDistance, hard mute (-10000 mB) beyond maxDistance.
    DinoLinearMillibel,
};

const char* attenuationModelName(AttenuationModel model) noexcept;

struct SpatialSoundParams {
    Vec3 position{};
    float minDistance = kSoundEmitterMinDistance;       // PrimalPrey.exe SSoundEmitterInfo::Init (0x00593690): 5.0f
    float maxDistance = kSoundEmitterMaxDistance;       // PrimalPrey.exe SSoundEmitterInfo::Init (0x00593690): 200.0f
    float rolloffFactor = kSoundEmitterRolloffFactor;   // DirectSound3D default (never overridden by SDXSound): 1.0f
    float baseGain = 1.0f;
    bool positional = true;
    bool loop = false;
    float playbackRate = 1.0f; // pitch/speed multiplier clamped to [kMinPlaybackRate, kMaxPlaybackRate]
    AttenuationModel attenuationModel = AttenuationModel::InverseClamped;
};

struct SpatialGainResult {
    float distance = 0.0f;
    float attenuation = 1.0f; // [0.0, 1.0]
    float pan = 0.0f;         // [-1.0 left, +1.0 right]
    float leftGain = 1.0f;
    float rightGain = 1.0f;
};

// Compute deterministic 3D inverse-distance-clamped attenuation and constant-power
// stereo panning relative to the listener. Exact SDXSound (005C7B24) /
// SSoundEmitter (005C7C68) curve constants remain pending disassembly parity.
SpatialGainResult computeSpatialGains(const ListenerState& listener,
                                      const SpatialSoundParams& params) noexcept;

struct AudioClip {
    std::string stem;      // normalized lowercase stem (no .wav)
    std::string basename;  // original filename
    std::uint16_t formatTag = 0;
    std::uint16_t channels = 1;
    std::uint32_t sampleRate = 0;
    std::uint64_t decodedFrames = 0;
    std::uint64_t trimmedFrames = 0;
    AudioCueCategory category = AudioCueCategory::Unknown;
    std::vector<std::int16_t> pcm; // mono signed 16-bit PCM
};

struct AudioBankStats {
    std::size_t fileCount = 0;
    std::size_t failedCount = 0;
    std::size_t adpcmCount = 0;
    std::size_t pcmCount = 0;
    std::uint64_t totalDecodedFrames = 0;
    std::uint64_t totalTrimmedFrames = 0;
    std::map<AudioCueCategory, std::size_t> byCategory;
};

class AudioBank {
public:
    // Validate and decode all regular .wav files in a flat directory using
    // pp::Wave and pp::decodeWave. Returns false if the directory cannot be read
    // or if any .wav file fails validation/decoding.
    bool loadDirectory(const std::filesystem::path& dir,
                       std::vector<std::string>* errors = nullptr);

    // Add an in-memory mono PCM16 clip directly (useful for synthetic tests).
    void addClip(AudioClip clip);

    const AudioClip* findClip(std::string_view nameOrStem) const;
    const std::deque<AudioClip>& clips() const noexcept { return clips_; }
    const AudioBankStats& stats() const noexcept { return stats_; }

    // Select a variant stem for the given category using deterministic modulo.
    const AudioClip* pickVariant(AudioCueCategory category, std::size_t index) const;

    // Total decoded mono PCM16 payload bytes across all loaded clips.
    std::uint64_t totalPcmBytes() const noexcept;

private:
    void rebuildIndices();

    // std::deque keeps element addresses stable across push_back (addClip),
    // preventing dangling const AudioClip* pointers in active mixer voices.
    std::deque<AudioClip> clips_;
    std::map<std::string, std::size_t> byStem_;
    std::map<AudioCueCategory, std::vector<std::size_t>> byCategory_;
    AudioBankStats stats_;
};

// Maps logical cue identifiers (e.g. "footstep_dirt", "weapon_rifle_fire") to
// ordered lists of WAV stems for deterministic variant playback.
class AudioCueTable {
public:
    void bind(std::string_view cueId, std::string_view wavStem);
    void populateDefaultsFromBank(const AudioBank& bank);

    const std::vector<std::string>* lookup(std::string_view cueId) const;
    std::optional<std::string> nextVariant(std::string_view cueId);
    bool containsStem(std::string_view wavStem) const;
    const std::map<std::string, std::vector<std::string>>& entries() const noexcept { return cues_; }
    std::size_t cueCount() const noexcept { return cues_.size(); }
    void resetCursors() noexcept { cursors_.clear(); }

private:
    std::map<std::string, std::vector<std::string>> cues_;
    std::map<std::string, std::size_t> cursors_;
};

// Audit how completely an AudioCueTable covers the clips loaded in an AudioBank.
struct CueCoverageReport {
    std::size_t totalClips = 0;
    std::size_t boundClips = 0;
    std::vector<std::string> unboundStems;    // in bank, not bound to any cue
    std::vector<std::string> missingCueStems; // bound in cue table, absent from bank

    bool allClipsBound() const noexcept { return unboundStems.empty(); }
    bool complete() const noexcept { return unboundStems.empty() && missingCueStems.empty(); }
};

CueCoverageReport auditBankCueCoverage(const AudioBank& bank,
                                       const AudioCueTable& cues);

using VoiceHandle = std::uint32_t;
inline constexpr VoiceHandle kInvalidVoice = 0;

struct OutputMeterSnapshot {
    float peakLeft = 0.0f;
    float peakRight = 0.0f;
    float rmsLeft = 0.0f;
    float rmsRight = 0.0f;
    std::uint64_t mixedFrames = 0;
    std::uint64_t clippedSamples = 0;
};

enum class OutputLimiterMode {
    HardClip = 0, // Clamp samples strictly to [-1.0f, 1.0f]
    SoftClip = 1, // Smooth tanh saturation into [-1.0f, 1.0f]
};

const char* outputLimiterModeName(OutputLimiterMode mode) noexcept;

struct VoiceSnapshot {
    VoiceHandle handle = kInvalidVoice;
    std::string stem;
    bool positional = false;
    bool loop = false;
    bool paused = false;
    bool fading = false;
    float baseGain = 0.0f;
    float playbackRate = 1.0f;
    Vec3 position{};
    float minDistance = 2.0f;
    float maxDistance = 120.0f;
    float rolloffFactor = 1.0f;
    SpatialGainResult gains{};
    double frameCursor = 0.0;
    std::size_t totalFrames = 0;
    std::uint32_t sampleRate = 0;
};

// Clean platform abstraction so headless CTest uses SoftwareAudioMixer and a
// future Windows WASAPI / XAudio2 backend can plug in without changing callers.
class IAudioBackend {
public:
    virtual ~IAudioBackend() = default;
    virtual std::uint32_t outputSampleRate() const noexcept = 0;
    virtual VoiceHandle play(const AudioClip& clip,
                             const SpatialSoundParams& params) = 0;
    virtual void stop(VoiceHandle handle) = 0;
    virtual void stopAll() = 0;
    virtual bool isPlaying(VoiceHandle handle) const noexcept = 0;
    virtual std::size_t activeVoiceCount() const noexcept = 0;
    virtual void setListener(const ListenerState& listener) noexcept = 0;
    virtual void setMasterGain(float gain) noexcept = 0;
    virtual float masterGain() const noexcept = 0;
    // Non-destructive output mute: zeroes mixed output while keeping active
    // voices advancing in sync and preserving masterGain().
    virtual void setMuted(bool /*muted*/) noexcept {}
    virtual bool isMuted() const noexcept { return false; }
    // Peak/RMS/clipping telemetry accumulated over mixed output blocks.
    virtual OutputMeterSnapshot outputMeter() const noexcept { return {}; }
    virtual void resetOutputMeter() noexcept {}
    // Final output stage limiter mode (hard clamp vs smooth tanh soft clip).
    virtual void setLimiterMode(OutputLimiterMode /*mode*/) noexcept {}
    virtual OutputLimiterMode limiterMode() const noexcept {
        return OutputLimiterMode::HardClip;
    }
    // Final output stage stereo balance [-1.0f left .. 0.0f center .. +1.0f right]
    // using a unity-at-center linear balance law, and mono folddown toggle
    // (applied before balance and limiting).
    virtual void setOutputBalance(float /*balance*/) noexcept {}
    virtual float outputBalance() const noexcept { return 0.0f; }
    virtual void setOutputMono(bool /*mono*/) noexcept {}
    virtual bool isOutputMono() const noexcept { return false; }
    // Update spatial/gain parameters on a live voice. Returns true if the
    // backend supports live updates and the handle is currently active.
    virtual bool updateVoiceParams(VoiceHandle /*handle*/,
                                   const SpatialSoundParams& /*params*/) noexcept {
        return false;
    }

    // Pause or resume a live voice without discarding its playback cursor.
    virtual bool setVoicePaused(VoiceHandle /*handle*/, bool /*paused*/) noexcept {
        return false;
    }
    virtual bool isVoicePaused(VoiceHandle /*handle*/) const noexcept {
        return false;
    }
    // Adjust a live voice's playback speed/pitch multiplier.
    virtual bool setVoicePlaybackRate(VoiceHandle /*handle*/, float /*rate*/) noexcept {
        return false;
    }
    virtual float voicePlaybackRate(VoiceHandle /*handle*/) const noexcept {
        return 0.0f;
    }

    // Adjust a live voice's base linear gain [0.0..2.0].
    virtual bool setVoiceGain(VoiceHandle /*handle*/, float /*gain*/) noexcept {
        return false;
    }
    virtual float voiceGain(VoiceHandle /*handle*/) const noexcept {
        return 0.0f;
    }

    // Smoothly ramp a live voice's base linear gain toward targetGain [0.0..2.0]
    // over durationSec seconds. When stopAtEnd is true, the voice stops once the
    // ramp completes.
    virtual bool fadeVoiceGain(VoiceHandle /*handle*/,
                               float /*targetGain*/,
                               double /*durationSec*/,
                               bool /*stopAtEnd*/ = false) noexcept {
        return false;
    }
    virtual bool isVoiceFading(VoiceHandle /*handle*/) const noexcept {
        return false;
    }

    // Toggle looping on a live voice.
    virtual bool setVoiceLoop(VoiceHandle /*handle*/, bool /*loop*/) noexcept {
        return false;
    }
    virtual bool isVoiceLooping(VoiceHandle /*handle*/) const noexcept {
        return false;
    }

    // Move a live voice in 3D world space and recompute spatial gains immediately.
    virtual bool setVoicePosition(VoiceHandle /*handle*/, const Vec3& /*position*/) noexcept {
        return false;
    }
    virtual Vec3 voicePosition(VoiceHandle /*handle*/) const noexcept {
        return Vec3{};
    }
    // Toggle 3D positional processing on a live voice and recompute gains immediately.
    virtual bool setVoicePositional(VoiceHandle /*handle*/, bool /*positional*/) noexcept {
        return false;
    }
    virtual bool isVoicePositional(VoiceHandle /*handle*/) const noexcept {
        return false;
    }
    // Stop all active voices playing the given stem (case-insensitive).
    // Returns the number of voices stopped.
    virtual std::size_t stopStem(std::string_view /*stem*/) {
        return 0;
    }
    // Pause or resume all active voices playing the given stem (case-insensitive).
    // Returns the number of voices updated.
    virtual std::size_t setStemPaused(std::string_view /*stem*/, bool /*paused*/) {
        return 0;
    }
    // Pause or resume all active voices. Returns the number of voices updated.
    virtual std::size_t setAllVoicesPaused(bool /*paused*/) {
        return 0;
    }
    // Count active voices playing the given stem (case-insensitive).
    virtual std::size_t activeStemCount(std::string_view /*stem*/) const {
        return 0;
    }
    // Adjust base linear gain [0.0..2.0] on all active voices matching stem
    // (case-insensitive), cancelling active fades. Returns voices updated.
    virtual std::size_t setStemGain(std::string_view /*stem*/, float /*gain*/) {
        return 0;
    }
    // Adjust playback rate [kMinPlaybackRate..kMaxPlaybackRate] on all active
    // voices matching stem (case-insensitive). Returns voices updated.
    virtual std::size_t setStemPlaybackRate(std::string_view /*stem*/, float /*rate*/) {
        return 0;
    }
    // Enable or disable looping on all active voices matching stem
    // (case-insensitive). Returns voices updated.
    virtual std::size_t setStemLoop(std::string_view /*stem*/, bool /*loop*/) {
        return 0;
    }
    // Toggle 3D positional processing on all active voices matching stem
    // (case-insensitive) and recompute spatial gains. Returns voices updated.
    virtual std::size_t setStemPositional(std::string_view /*stem*/, bool /*positional*/) {
        return 0;
    }
    // Move all active voices matching stem (case-insensitive) in 3D world space
    // and recompute spatial gains immediately. Returns voices updated.
    virtual std::size_t setStemPosition(std::string_view /*stem*/, const Vec3& /*position*/) {
        return 0;
    }
    // Update 3D attenuation range [minDistance, maxDistance] and rolloffFactor
    // on all active voices matching stem (case-insensitive). Returns voices updated.
    virtual std::size_t setStemRange(std::string_view /*stem*/,
                                     float /*minDistance*/,
                                     float /*maxDistance*/,
                                     float /*rolloffFactor*/ = 1.0f) {
        return 0;
    }
    // Seek all active voices matching stem (case-insensitive) to a playback
    // position in seconds (clamped for non-looping, wrapped for looping).
    // Returns voices updated.
    virtual std::size_t setStemPositionSec(std::string_view /*stem*/, double /*seconds*/) {
        return 0;
    }
    // Smoothly ramp gain on all active voices matching stem (case-insensitive).
    // Returns the number of voices updated.
    virtual std::size_t fadeStem(std::string_view /*stem*/,
                                 float /*targetGain*/,
                                 double /*durationSec*/,
                                 bool /*stopAtEnd*/ = false) {
        return 0;
    }
    // Smoothly ramp gain on all active voices.
    // Returns the number of voices updated.
    virtual std::size_t fadeAllVoices(float /*targetGain*/,
                                      double /*durationSec*/,
                                      bool /*stopAtEnd*/ = false) {
        return 0;
    }

    // Update 3D attenuation range [minDistance, maxDistance] and rolloffFactor
    // on a live voice and recompute spatial gains immediately.
    virtual bool setVoiceRange(VoiceHandle /*handle*/,
                               float /*minDistance*/,
                               float /*maxDistance*/,
                               float /*rolloffFactor*/ = 1.0f) noexcept {
        return false;
    }
    virtual float voiceMinDistance(VoiceHandle /*handle*/) const noexcept {
        return 0.0f;
    }
    virtual float voiceMaxDistance(VoiceHandle /*handle*/) const noexcept {
        return 0.0f;
    }
    virtual float voiceRolloffFactor(VoiceHandle /*handle*/) const noexcept {
        return 0.0f;
    }

    // Seek a live voice to a playback position in seconds (clamped for non-looping,
    // wrapped modulo clip length for looping).
    virtual bool setVoicePositionSec(VoiceHandle /*handle*/, double /*seconds*/) noexcept {
        return false;
    }
    virtual double voicePositionSec(VoiceHandle /*handle*/) const noexcept {
        return 0.0;
    }
    virtual double voiceDurationSec(VoiceHandle /*handle*/) const noexcept {
        return 0.0;
    }

    // Snapshot currently active voices for diagnostics (e.g. SOQueSound dump).
    virtual std::vector<VoiceSnapshot> activeVoiceSnapshots() const { return {}; }
};

class NullAudioBackend final : public IAudioBackend {
public:
    explicit NullAudioBackend(std::uint32_t sampleRate = 44100) noexcept
        : sampleRate_(sampleRate) {}

    std::uint32_t outputSampleRate() const noexcept override { return sampleRate_; }
    VoiceHandle play(const AudioClip&, const SpatialSoundParams&) override {
        return kInvalidVoice;
    }
    void stop(VoiceHandle) override {}
    void stopAll() override {}
    bool isPlaying(VoiceHandle) const noexcept override { return false; }
    std::size_t activeVoiceCount() const noexcept override { return 0; }
    void setListener(const ListenerState& listener) noexcept override { listener_ = listener; }
    void setMasterGain(float gain) noexcept override {
        if (std::isfinite(gain)) {
            masterGain_ = std::clamp(gain, 0.0f, 4.0f);
        }
    }
    float masterGain() const noexcept override { return masterGain_; }
    void setMuted(bool muted) noexcept override { muted_ = muted; }
    bool isMuted() const noexcept override { return muted_; }
    void setLimiterMode(OutputLimiterMode mode) noexcept override { limiterMode_ = mode; }
    OutputLimiterMode limiterMode() const noexcept override { return limiterMode_; }
    void setOutputBalance(float balance) noexcept override {
        if (std::isfinite(balance)) {
            outputBalance_ = std::clamp(balance, -1.0f, 1.0f);
        }
    }
    float outputBalance() const noexcept override { return outputBalance_; }
    void setOutputMono(bool mono) noexcept override { outputMono_ = mono; }
    bool isOutputMono() const noexcept override { return outputMono_; }

private:
    std::uint32_t sampleRate_ = 44100;
    ListenerState listener_{};
    float masterGain_ = 1.0f;
    bool muted_ = false;
    OutputLimiterMode limiterMode_ = OutputLimiterMode::HardClip;
    float outputBalance_ = 0.0f;
    bool outputMono_ = false;
};

// Deterministic headless stereo software mixer supporting linear resampling,
// looping, 3D attenuation/panning, and soft clamping to [-1, 1] / int16.
class SoftwareAudioMixer final : public IAudioBackend {
public:
    static constexpr std::size_t kMaxVoices = 32;

    explicit SoftwareAudioMixer(std::uint32_t outputSampleRate = 44100) noexcept;

    std::uint32_t outputSampleRate() const noexcept override { return outputSampleRate_; }
    VoiceHandle play(const AudioClip& clip,
                     const SpatialSoundParams& params) override;
    void stop(VoiceHandle handle) override;
    void stopAll() override;
    bool isPlaying(VoiceHandle handle) const noexcept override;
    std::size_t activeVoiceCount() const noexcept override;
    void setListener(const ListenerState& listener) noexcept override;
    void setMasterGain(float gain) noexcept override;
    float masterGain() const noexcept override { return masterGain_; }
    void setMuted(bool muted) noexcept override { muted_ = muted; }
    bool isMuted() const noexcept override { return muted_; }
    OutputMeterSnapshot outputMeter() const noexcept override { return meter_; }
    void resetOutputMeter() noexcept override { meter_ = {}; }
    void setLimiterMode(OutputLimiterMode mode) noexcept override { limiterMode_ = mode; }
    OutputLimiterMode limiterMode() const noexcept override { return limiterMode_; }
    void setOutputBalance(float balance) noexcept override;
    float outputBalance() const noexcept override { return outputBalance_; }
    void setOutputMono(bool mono) noexcept override { outputMono_ = mono; }
    bool isOutputMono() const noexcept override { return outputMono_; }

    bool updateVoiceParams(VoiceHandle handle, const SpatialSoundParams& params) noexcept override;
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

    // Mixes `frames` stereo frames (2 * frames floats) into `outInterleaved`.
    void mixFloat(std::size_t frames, std::vector<float>& outInterleaved);

    // Mixes `frames` stereo frames (2 * frames int16 samples) into `outInterleaved`.
    void mixInt16(std::size_t frames, std::vector<std::int16_t>& outInterleaved);

private:
    struct Voice {
        bool active = false;
        bool paused = false;
        bool fadeActive = false;
        bool fadeStopAtEnd = false;
        float fadeStartGain = 0.0f;
        float fadeTargetGain = 0.0f;
        double fadeElapsedSec = 0.0;
        double fadeDurationSec = 0.0;
        VoiceHandle handle = kInvalidVoice;
        const AudioClip* clip = nullptr;
        SpatialSoundParams params{};
        double frameCursor = 0.0;
        SpatialGainResult cachedGains{};
    };

    void refreshAllGains() noexcept;

    std::uint32_t outputSampleRate_ = 44100;
    ListenerState listener_{};
    float masterGain_ = 1.0f;
    bool muted_ = false;
    OutputLimiterMode limiterMode_ = OutputLimiterMode::HardClip;
    float outputBalance_ = 0.0f;
    bool outputMono_ = false;
    OutputMeterSnapshot meter_{};
    VoiceHandle nextHandle_ = 1;
    std::array<Voice, kMaxVoices> voices_{};
};

// Result of triggering a logical cue through playCueAt().
struct CuePlayResult {
    VoiceHandle handle = kInvalidVoice;
    std::string stem;
    SpatialGainResult gains{};

    bool ok() const noexcept { return handle != kInvalidVoice; }
};

// Resolve the next variant stem for `cueId` from `cues`, look up the decoded
// AudioClip in `bank`, compute spatial gains relative to `listener`, and start
// playback on `backend`. Returns an invalid handle if the cue or clip is missing
// or if the backend rejects playback (e.g. NullAudioBackend or voice pool full).
CuePlayResult playCueAt(IAudioBackend& backend,
                        const AudioBank& bank,
                        AudioCueTable& cues,
                        std::string_view cueId,
                        const ListenerState& listener,
                        const SpatialSoundParams& params);

// Overload that plays a specific category variant by deterministic index.
CuePlayResult playCategoryAt(IAudioBackend& backend,
                             const AudioBank& bank,
                             AudioCueCategory category,
                             std::size_t variantIndex,
                             const ListenerState& listener,
                             const SpatialSoundParams& params);

} // namespace pp::audio
