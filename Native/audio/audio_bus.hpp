#pragma once

#include "audio/audio_mixer.hpp"

#include <string>
#include <string_view>

namespace pp::audio {

// Console variable names and commands cited from PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) strings_gameplay.txt:
// - 0x005F0508: "interfacemusic"
// - 0x005F5FB0: "set interfacemusic 0"
// - 0x005F60F8: "set interfacemusic 1"
// - 0x005F6140: "set interfacemusic 1"
// - 0x005F9654: "Set music on."
// - 0x005F96B4: "Set music off."
// - 0x005F9FA0: "set interfacemusic 1"
// - 0x00602470: "snd_music"
inline constexpr std::string_view kInterfaceMusicVar = "interfacemusic";
inline constexpr std::string_view kSndMusicVar = "snd_music";
inline constexpr std::string_view kCmdSetInterfaceMusicOff = "set interfacemusic 0";
inline constexpr std::string_view kCmdSetInterfaceMusicOn = "set interfacemusic 1";
inline constexpr std::string_view kMsgMusicOn = "Set music on.";
inline constexpr std::string_view kMsgMusicOff = "Set music off.";

enum class AudioBus {
    Master = 0,
    Sfx,
    Ambient,
    Music,
    Ui,
};

const char* audioBusName(AudioBus bus) noexcept;

// Per-bus volume controller with interfacemusic / snd_music gating and
// deterministic ducking for Ambient and Music buses.
class AudioBusController {
public:
    void setBusGain(AudioBus bus, float gain) noexcept;
    float busGain(AudioBus bus) const noexcept;

    void setInterfaceMusicEnabled(bool enabled) noexcept { interfaceMusicEnabled_ = enabled; }
    bool interfaceMusicEnabled() const noexcept { return interfaceMusicEnabled_; }

    void setSndMusicEnabled(bool enabled) noexcept { sndMusicEnabled_ = enabled; }
    bool sndMusicEnabled() const noexcept { return sndMusicEnabled_; }

    bool isMusicEnabled() const noexcept { return interfaceMusicEnabled_ && sndMusicEnabled_; }

    // Ducking smoothly attenuates Ambient and Music buses while keeping SFX/UI
    // at full level. Default duck level & ramp times are placeholders.
    void setDuckActive(bool active) noexcept { duckActive_ = active; }
    bool duckActive() const noexcept { return duckActive_; }
    void setDuckLevel(float gain) noexcept;
    float duckLevel() const noexcept { return duckLevel_; }
    float currentDuckGain() const noexcept { return currentDuckGain_; }
    void setDuckRampTimes(float attackSec, float releaseSec) noexcept;
    void updateDuck(double dtSec) noexcept;

    // Effective linear gain [0.0, 1.0] including Master, music toggles, and
    // current ducking factor where applicable.
    float effectiveGain(AudioBus bus) const noexcept;

    // Scale `params.baseGain` by `effectiveGain(bus)`.
    SpatialSoundParams applyBusGain(AudioBus bus, SpatialSoundParams params) const noexcept;

    // Parse and execute console commands:
    //   "set interfacemusic 0|1"
    //   "interfacemusic 0|1"
    //   "set snd_music 0|1|<float>"
    //   "snd_music 0|1|<float>"
    //   "bus <master|sfx|ambient|music|ui> <float>"
    //   "duck <0|1>"
    bool executeCommand(std::string_view command, std::string* outMessage = nullptr);

    std::string formatStatus() const;

    void reset() noexcept;

private:
    float master_ = 1.0f;
    float sfx_ = 1.0f;
    float ambient_ = 1.0f;
    float music_ = 1.0f;
    float ui_ = 1.0f;

    bool interfaceMusicEnabled_ = true;
    bool sndMusicEnabled_ = true;

    bool duckActive_ = false;
    float duckLevel_ = 0.35f;      // PLACEHOLDER: pending PrimalPrey.exe parity
    float currentDuckGain_ = 1.0f;
    float duckAttackSec_ = 0.08f;  // PLACEHOLDER: pending PrimalPrey.exe parity
    float duckReleaseSec_ = 0.25f; // PLACEHOLDER: pending PrimalPrey.exe parity
};

} // namespace pp::audio
