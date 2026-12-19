#pragma once
#include "core/catalog.hpp"
#include "core/sss.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pp {

enum class SoundKeyFamily {
    Sound,
    FootSound,
    SplashSound,
    LoopSound,
};

enum class SoundMatchKind {
    Empty,
    NoneMarker,
    DirectUnique,
    DirectAmbiguous,
    CatalogUnique,
    CatalogAmbiguous,
    Unresolved,
};

enum class DirectWavMatchSource {
    None,
    FullToken,
    AfterColon,
};

// Lowercase ASCII letters only, leaving all other bytes intact.
std::string normalizeAsciiLower(std::string_view text);

// Lowercase ASCII letters and strip a single terminal ".wav" extension if present.
std::string normalizeWavStem(std::string_view name);

// Classify numbered Sound, FootSound, SplashSound and unnumbered LoopSound keys.
std::optional<SoundKeyFamily> classifySoundKey(std::string_view key);

struct WavEntry {
    std::string basename;
    std::string normalizedStem;
};

struct CatalogSoundItem {
    CatalogId id = 0;
    std::uint32_t kind = 0; // 2 or 20
    std::string first;
    std::string second;
    std::string normalizedFirst;
    std::string normalizedSecondStem;
    std::string normalizedColonPair; // Empty unless both first and second are non-empty.
    std::optional<std::array<float, 2>> rawParameters; // Raw kind 20 floats, units uninterpreted.
    std::vector<CatalogId> kind2Dependencies;          // Deduplicated sorted kind 20 -> kind 2 IDs.
    std::vector<std::size_t> secondWavIndices;         // Indices into SoundIndex::wavs().
};

struct CatalogMatchEvidence {
    CatalogId id = 0;
    std::uint32_t kind = 0;
    bool matchedFirst = false;
    bool matchedSecond = false;
    bool matchedColonPair = false;
    std::optional<std::array<float, 2>> rawParameters;
    std::vector<CatalogId> kind2Dependencies;
    std::vector<std::size_t> itemSecondWavIndices;
    std::vector<std::size_t> dependencySecondWavIndices;
};

struct SoundReference {
    std::string source;
    std::string object;
    std::string key;
    std::size_t line = 0;
    SoundKeyFamily family = SoundKeyFamily::Sound;

    std::string rawValue;
    bool hasColon = false;
    std::string tokenPrefix;
    std::string finalComponent;
    std::string normalizedToken;
    std::string normalizedFinalStem;

    SoundMatchKind matchKind = SoundMatchKind::Unresolved;
    DirectWavMatchSource directSource = DirectWavMatchSource::None;
    std::vector<std::size_t> directWavIndices;
    std::vector<CatalogMatchEvidence> catalogMatches;
    std::vector<std::size_t> catalogWavIndices;
};

struct SoundCatalogStats {
    std::size_t kind2Items = 0;
    std::size_t kind20Items = 0;
    std::size_t kind20Dependencies = 0;
    std::size_t kind2SecondMatchedItems = 0;
    std::size_t kind2SecondMatchedStems = 0;
    std::size_t kind20SecondMatchedItems = 0;
    std::size_t kind20SecondMatchedStems = 0;
};

struct SoundMatchCounts {
    std::size_t total = 0;
    std::size_t directUnique = 0;
    std::size_t directAmbiguous = 0;
    std::size_t catalogUnique = 0;
    std::size_t catalogAmbiguous = 0;
    std::size_t unresolved = 0;
    std::size_t empty = 0;
    std::size_t marker = 0;

    std::size_t directTotal() const noexcept { return directUnique + directAmbiguous; }
    std::size_t catalogTotal() const noexcept { return catalogUnique + catalogAmbiguous; }
};

struct SoundSummary {
    SoundMatchCounts overall;
    std::map<SoundKeyFamily, SoundMatchCounts> byFamily;
};

class SoundIndex {
public:
    SoundIndex() = default;
    explicit SoundIndex(const std::vector<std::string>& wavBasenames);
    SoundIndex(const std::vector<std::string>& wavBasenames, const Catalog& catalog);

    const std::vector<WavEntry>& wavs() const noexcept { return wavs_; }
    std::size_t uniqueWavStemCount() const noexcept { return wavByStem_.size(); }
    const std::map<CatalogId, CatalogSoundItem>& catalogItems() const noexcept {
        return catalogItems_;
    }
    const SoundCatalogStats& catalogStats() const noexcept { return catalogStats_; }

    const CatalogSoundItem* findCatalogItem(CatalogId id) const noexcept;
    std::vector<std::size_t> lookupWavStem(std::string_view name) const;
    SoundReference resolveToken(std::string_view source, std::string_view object,
                                std::string_view key, std::size_t line,
                                SoundKeyFamily family, std::string_view rawValue) const;
    std::vector<SoundReference> resolveDocument(const sss::Document& doc,
                                                std::string_view source = {}) const;

private:
    void indexWavs(const std::vector<std::string>& wavBasenames);
    void indexCatalog(const Catalog& catalog);

    std::vector<WavEntry> wavs_;
    std::map<std::string, std::vector<std::size_t>> wavByStem_;
    std::map<CatalogId, CatalogSoundItem> catalogItems_;
    std::map<std::string, std::vector<CatalogId>> catalogByFirst_;
    std::map<std::string, std::vector<CatalogId>> catalogBySecond_;
    std::map<std::string, std::vector<CatalogId>> catalogByColonPair_;
    SoundCatalogStats catalogStats_;
};

SoundSummary summarizeSoundReferences(const std::vector<SoundReference>& refs);
const char* soundKeyFamilyName(SoundKeyFamily family) noexcept;

// PrimalPrey.exe sound distance fallback & cull thresholds:
//   - 0x004C4AA9 (0x004C4AD2 / 0x004C4B02): returns 10000.0f (0x005C1F78) when emitter
//     is null or fails RTTI dynamic_cast (0x5fc138 -> 0x5fc158).
//   - 0x004C59C0 (0x004C5A0C): skips sound playback early when distance > 400.0f (0x005C1634).
inline constexpr float kSoundDistanceFallback = 10000.0f;
inline constexpr float kSoundCullDistance = 400.0f;

inline constexpr bool shouldCullSoundByDistance(float distance) noexcept {
    return distance > kSoundCullDistance;
}

// PrimalPrey.exe SDinosaur FootSound loader (0x0044A430..0x0044A5F7):
//   - 0x0044A4B6: cmp [ebp-0x18], 4 -> caps FootSound00..FootSound03 at 4 entries.
//   - 0x0044A4F2: push 0x5f2acc ("Dinosaur") -> sound-table group passed to 0x4723b6.
//   - 0x0044A5F7: begins SplashSound00 loader loop (SplashSound00..01 in Dinosaurs.sss).
inline constexpr const char* kOriginalSoundGroupDinosaur = "Dinosaur";
inline constexpr std::uint32_t kOriginalSoundMaxDinoFootSounds = 4u;
inline constexpr std::uint32_t kOriginalSoundMaxDinoSplashSounds = 2u;

inline constexpr std::size_t clampDinoFootSoundCount(std::size_t count) noexcept {
    return count > kOriginalSoundMaxDinoFootSounds ? kOriginalSoundMaxDinoFootSounds : count;
}

inline constexpr std::size_t clampDinoSplashSoundCount(std::size_t count) noexcept {
    return count > kOriginalSoundMaxDinoSplashSounds ? kOriginalSoundMaxDinoSplashSounds : count;
}

// Collects FootSound references for a given SSS object name (ASCII case-insensitive),
// sorted by normalized key and capped at kOriginalSoundMaxDinoFootSounds (4).
std::vector<SoundReference> collectDinoFootSoundReferences(
    const std::vector<SoundReference>& refs,
    std::string_view objectName);

// Collects SplashSound references for a given SSS object name (ASCII case-insensitive),
// sorted by normalized key and capped at kOriginalSoundMaxDinoSplashSounds (2).
std::vector<SoundReference> collectDinoSplashSoundReferences(
    const std::vector<SoundReference>& refs,
    std::string_view objectName);

// Sound group identifiers for spatialized dinosaur footstep/splash audio cues
// (SDinosaur FootSound00..03 / SplashSound00..01, exe 0x0044A430..0x0044A5F7).
inline constexpr const char* kDinosaurFootSoundGroup = "DinoFootSounds";
inline constexpr const char* kDinosaurSplashSoundGroup = "DinoSplashSounds";

// PrimalPrey.exe "PlayerSounds" slot-to-name table ([SPlayer+0x1ac], 0x004B0B75..0x004B153C,
// .data 0x005FAC64..0x005FAE1C). Exact slot indices verified from code xrefs:
//   0..7 footsteps, 8 quicksand, 9 death, 10 bone crunch, 11..13 pain (matches vtable[37]).
inline constexpr std::array<std::string_view, 14> kPlayerSoundNames = {
    "footstep01",          // slot 0:  0x004B0BB0, 0x005FAC64
    "footstep02",          // slot 1:  0x004B0C50, 0x005FAC80
    "footstep-water01",    // slot 2:  0x004B0CF6, 0x005FAC9C
    "footstep-water02",    // slot 3:  0x004B0DA8, 0x005FACC0
    "footstep-mud01",      // slot 4:  0x004B0E66, 0x005FACE4
    "footstep-mud02",      // slot 5:  0x004B0F24, 0x005FAD04
    "footstep-stone01",    // slot 6:  0x004B0FE2, 0x005FAD24
    "footstep-stone02",    // slot 7:  0x004B10A0, 0x005FAD48
    "player-in-quicksand", // slot 8:  0x004B115E, 0x005FAD6C
    "player-death",        // slot 9:  0x004B1456, 0x005FADF0
    "bone crunch",         // slot 10: 0x004B1514, 0x005FAE10
    "player-pain01",       // slot 11: 0x004B121C, 0x005FAD90
    "player-pain02",       // slot 12: 0x004B12DA, 0x005FADB0
    "player-pain03",       // slot 13: 0x004B1398, 0x005FADD0
};

inline constexpr std::string_view resolvePlayerSoundName(std::uint32_t slot) noexcept {
    return slot < kPlayerSoundNames.size() ? kPlayerSoundNames[slot] : std::string_view{};
}

// Footstep & quicksand slot range within kPlayerSoundNames (0x004B0BB0..0x004B115E).
inline constexpr std::uint32_t kPlayerFootstepSlotFirst = 0u;
inline constexpr std::uint32_t kPlayerFootstepSlotLast = 7u;
inline constexpr std::uint32_t kPlayerQuicksandSoundSlot = 8u;

enum class PlayerFootstepSurface : std::uint8_t {
    Default = 0u,   // slots 0..1: footstep01/02
    Water = 1u,     // slots 2..3: footstep-water01/02
    Mud = 2u,       // slots 4..5: footstep-mud01/02
    Stone = 3u,     // slots 6..7: footstep-stone01/02
    Quicksand = 4u, // slot 8:     player-in-quicksand
};

inline constexpr bool isPlayerFootstepSoundSlot(std::uint32_t slot) noexcept {
    return slot <= kPlayerQuicksandSoundSlot;
}

inline constexpr std::uint32_t selectPlayerFootstepSoundSlot(PlayerFootstepSurface surface,
                                                             bool alternate) noexcept {
    const std::uint32_t offset = alternate ? 1u : 0u;
    switch (surface) {
    case PlayerFootstepSurface::Default:
        return 0u + offset;
    case PlayerFootstepSurface::Water:
        return 2u + offset;
    case PlayerFootstepSurface::Mud:
        return 4u + offset;
    case PlayerFootstepSurface::Stone:
        return 6u + offset;
    case PlayerFootstepSurface::Quicksand:
        return kPlayerQuicksandSoundSlot;
    }
    return 0u + offset;
}

inline constexpr std::string_view resolvePlayerFootstepSoundName(PlayerFootstepSurface surface,
                                                                 bool alternate) noexcept {
    return resolvePlayerSoundName(selectPlayerFootstepSoundSlot(surface, alternate));
}

// Minimal surface classification from walk terrain/water state.
// Maps positive water depth to Water (slots 2..3) and everything else to Default (slots 0..1).
// Mud (4..5), Stone (6..7), and Quicksand (8) material classification remain pending exe parity.
inline constexpr PlayerFootstepSurface classifyPlayerFootstepSurface(bool hasWater,
                                                                     float waterDepth) noexcept {
    if (hasWater && waterDepth > 0.0f) {
        return PlayerFootstepSurface::Water;
    }
    return PlayerFootstepSurface::Default;
}

} // namespace pp
