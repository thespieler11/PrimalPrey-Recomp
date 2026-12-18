#pragma once

#include "audio/audio_mixer.hpp"
#include "audio/weather_audio.hpp"
#include "core/sss.hpp"

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace pp::audio {

// Audio fields extracted from Equip.sss matching PrimalPrey.exe strings_gameplay.txt:
// - Sound_Use    (VA 0x005F2064, 0x005F6F00)
// - Sound_NoAmmo (VA 0x005F2070)
struct EquipAudioEntry {
    std::string name;
    std::string parentName;
    std::string soundUseRef;
    std::string soundUseStem;
    std::string soundNoAmmoRef;
    std::string soundNoAmmoStem;
};

// Audio fields extracted from Dinosaurs.sss matching PrimalPrey.exe strings_gameplay.txt:
// - DeathDropSoundDelay (VA 0x005F29FC)
// - FootSound00 / FootSound%02d   (VA 0x005F2AC0, 0x005F2AD8)
// - SplashSound00 / SplashSound%02d (VA 0x005F2AE8, 0x005F2B04)
// Plus any additional *Sound* / *Call* string sound references (grouped by
// normalized base key with trailing digits stripped, e.g. "StepSound01" -> "step").
struct DinoAudioEntry {
    std::string name;
    std::string parentName;
    float deathDropSoundDelaySec = 0.0f;
    std::vector<std::string> footSoundRefs;
    std::vector<std::string> footSoundStems;
    std::vector<std::string> splashSoundRefs;
    std::vector<std::string> splashSoundStems;
    std::map<std::string, std::vector<std::string>> otherSoundStems;
};

struct ScriptAudioConfig {
    std::vector<EquipAudioEntry> equip;
    std::vector<DinoAudioEntry> dinos;

    const EquipAudioEntry* findEquip(std::string_view name) const noexcept;
    const DinoAudioEntry* findDino(std::string_view name) const noexcept;

    // Sorted, deduplicated list of all non-empty WAV stems referenced across
    // equip and dino audio entries.
    std::vector<std::string> allReferencedStems() const;
};

// Parse Equip.sss objects with parent inheritance ("Child:Parent" naming).
std::vector<EquipAudioEntry> parseEquipAudio(const pp::sss::Document& doc);

// Parse Dinosaurs.sss objects with parent inheritance ("Child:Parent" naming).
std::vector<DinoAudioEntry> parseDinoAudio(const pp::sss::Document& doc);

// Bind parsed script audio entries into an AudioCueTable using deterministic keys:
//   equip:<name>:use
//   equip:<name>:noammo
//   dino:<name>:foot
//   dino:<name>:splash
//   dino:<name>:<group>
// Returns the total number of cue bindings registered.
std::size_t bindScriptAudioCues(AudioCueTable& cues, const ScriptAudioConfig& cfg);

// Cross-check every stem referenced by `cfg` against `bank`, returning a sorted
// list of stems not present in `bank`.
std::vector<std::string> findMissingScriptAudioStems(const ScriptAudioConfig& cfg,
                                                     const AudioBank& bank);

} // namespace pp::audio
