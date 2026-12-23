#include "assets.hpp"
#include "core/catalog.hpp"
#include "core/sound_refs.hpp"
#include "core/sss.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {
using pp::require;
using Bytes = std::vector<char>;

void pushU8(Bytes& out, std::uint8_t v) {
    out.push_back(static_cast<char>(v));
}

void pushU16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8) & 0xFFu));
}

void pushU32(Bytes& out, std::uint32_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8) & 0xFFu));
    out.push_back(static_cast<char>((v >> 16) & 0xFFu));
    out.push_back(static_cast<char>((v >> 24) & 0xFFu));
}

void pushF32(Bytes& out, float v) {
    static_assert(sizeof(float) == 4);
    char raw[4]{};
    std::memcpy(raw, &v, 4);
    out.insert(out.end(), raw, raw + 4);
}

void pushShortString(Bytes& out, std::string_view text) {
    require(text.size() < 255, "synthetic catalogue string too long");
    pushU8(out, static_cast<std::uint8_t>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}

void pushZeros(Bytes& out, std::size_t count) {
    out.insert(out.end(), count, '\0');
}

struct SyntheticCatalogSpec {
    std::uint32_t kind = 2;
    std::string first;
    std::string second;
    std::string third;
    std::array<float, 2> params{0.0f, 0.0f};
    std::vector<std::string> extraStrings;
    std::vector<pp::CatalogId> dependencies;
};

pp::Catalog buildSyntheticCatalog(const std::vector<SyntheticCatalogSpec>& items) {
    Bytes out;
    pushZeros(out, 4);
    pushU32(out, 2);
    pushU8(out, 0);
    pushShortString(out, "SynthCat");
    pushShortString(out, "Test");
    pushShortString(out, "1.0");
    pushU16(out, 0);
    pushU16(out, static_cast<std::uint16_t>(items.size()));

    bool declaredClass = false;
    for (const auto& item : items) {
        if (!declaredClass) {
            declaredClass = true;
            pushU16(out, 0xFFFFu);
            pushU16(out, 3u);
            const std::string_view cls = "SCatalogItem";
            pushU16(out, static_cast<std::uint16_t>(cls.size()));
            out.insert(out.end(), cls.begin(), cls.end());
        } else {
            pushU16(out, 0x8001u);
        }

        pushU32(out, 0);
        pushU32(out, item.kind);
        pushShortString(out, item.first);
        pushShortString(out, item.second);
        pushShortString(out, item.third);
        pushZeros(out, 14);

        if (item.kind != 1 && item.kind != 2 && item.kind != 17) {
            pushU32(out, 1);
        }
        if (item.kind == 1 || item.kind == 2) {
            pushZeros(out, 2);
        } else if (item.kind == 20) {
            pushZeros(out, 44);
            pushF32(out, item.params[0]);
            pushF32(out, item.params[1]);
            pushU16(out, static_cast<std::uint16_t>(item.extraStrings.size()));
            for (const auto& extra : item.extraStrings) pushShortString(out, extra);
            pushZeros(out, 2);
        } else {
            require(false, "unsupported synthetic catalog kind");
        }

        pushU16(out, static_cast<std::uint16_t>(item.dependencies.size()));
        for (pp::CatalogId depId : item.dependencies) {
            pushU16(out, depId);
        }
    }

    pp::Reader reader(std::move(out));
    pp::Catalog catalog(reader);
    require(reader.pos == reader.bytes.size(), "synthetic catalog extent");
    return catalog;
}

std::string lowerExt(const pp::fs::path& path) {
    return pp::normalizeAsciiLower(path.extension().string());
}

void printCounts(const char* prefix, const pp::SoundMatchCounts& c) {
    std::cout << prefix << " total=" << c.total
              << " direct_unique=" << c.directUnique
              << " direct_ambiguous=" << c.directAmbiguous
              << " catalog_unique=" << c.catalogUnique
              << " catalog_ambiguous=" << c.catalogAmbiguous
              << " unresolved=" << c.unresolved
              << " empty=" << c.empty
              << " marker=" << c.marker << '\n';
}

void synthetic() {
    // Normalization and key classification edge cases.
    require(pp::normalizeAsciiLower("AbC_01:XyZ.WAV") == "abc_01:xyz.wav", "ASCII lowercase");
    require(pp::normalizeWavStem("StepGrass.WAV") == "stepgrass", "strip uppercase WAV");
    require(pp::normalizeWavStem("StepGrass.wav") == "stepgrass", "strip lowercase wav");
    require(pp::normalizeWavStem("StepGrass") == "stepgrass", "stem without extension");
    require(pp::normalizeWavStem("a.b.wav") == "a.b", "strip terminal wav only");
    require(pp::normalizeWavStem("a.wav.wav") == "a.wav", "strip one terminal wav");
    require(pp::normalizeWavStem(".wav").empty(), "bare wav extension normalizes empty");
    require(pp::normalizeWavStem("StepGrass.ogg") == "stepgrass.ogg", "preserve non-wav extension");

    require(pp::classifySoundKey("Sound00") == pp::SoundKeyFamily::Sound, "Sound00 family");
    require(pp::classifySoundKey("SOUND10") == pp::SoundKeyFamily::Sound, "SOUND10 family");
    require(pp::classifySoundKey("FootSound03") == pp::SoundKeyFamily::FootSound, "FootSound family");
    require(pp::classifySoundKey("SplashSound01") == pp::SoundKeyFamily::SplashSound, "SplashSound family");
    require(pp::classifySoundKey("LoopSound") == pp::SoundKeyFamily::LoopSound, "LoopSound family");
    require(!pp::classifySoundKey("Sound").has_value(), "unnumbered Sound ignored");
    require(!pp::classifySoundKey("LoopMinVolume").has_value(), "LoopMinVolume ignored");
    require(!pp::classifySoundKey("DeathDropSoundDelay").has_value(), "DeathDropSoundDelay ignored");
    require(!pp::classifySoundKey("SoundVolume").has_value(), "SoundVolume ignored");

    const std::vector<std::string> wavInput = {
        "StepGrass.WAV",
        "StepGrass.WAV", // Identical duplicate must deduplicate and remain unique.
        "RainLoop.wav",
        "Roar_01.WaV",
        "SharedStem.wav",
        "Clash.wav",
        "clash.WAV",     // Distinct raw basename colliding on stem must stay ambiguous.
        "none.wav",
        "FirstOnlyWav.wav",
    };

    // Catalog IDs allocated sequentially starting at 2 (slot 1 is SCatalogItem class).
    const std::vector<SyntheticCatalogSpec> specs = {
        // id=2: kind 2 matching Roar_01.WaV
        {2, "Waves", "Roar_01", "C:\\never\\open.wav", {0.0f, 0.0f}, {}, {}},
        // id=3: kind 2 matching SharedStem.wav
        {2, "Waves", "SharedStem.WAV", "", {0.0f, 0.0f}, {}, {}},
        // id=4: kind 2 where first == second (identical CatalogId matched two ways -> unique)
        {2, "SelfDup", "SelfDup", "", {0.0f, 0.0f}, {}, {}},
        // id=5: kind 2 colliding with kind 20 id=10 on Dino:BothKinds
        {2, "Dino", "BothKinds", "", {0.0f, 0.0f}, {}, {}},
        // id=6: kind 2 for exact first-only and second-only lookups
        {2, "SoloFirst", "UnusedSecond", "", {0.0f, 0.0f}, {}, {}},
        // id=7: non-sound kind 1 sharing Dino:RoarEvent (must be excluded from sound index)
        {1, "Dino", "RoarEvent", "", {0.0f, 0.0f}, {}, {}},
        // id=8: kind 20 with duplicate kind 2 dependency {2, 2} and raw float pair
        {20, "Dino", "RoarEvent", "X:\\bad\\path.wav", {5.0f, 200.0f}, {"Waves:Roar_01"}, {2, 2}},
        // id=9: kind 20 whose own second AND dep id=3 both resolve to SharedStem.wav
        {20, "Dino", "SharedStem", "", {2.5f, 75.0f}, {"Waves:SharedStem"}, {3}},
        // id=10: kind 20 without dependencies, collides with id=5 on Dino:BothKinds
        {20, "Dino", "BothKinds", "", {1.0f, 50.0f}, {}, {}},
        // id=11 & id=12: two kind 20 items sharing AmbigCat:DupEvent
        {20, "AmbigCat", "DupEvent", "", {3.0f, 60.0f}, {}, {2}},
        {20, "AmbigCat", "DupEvent", "", {4.0f, 80.0f}, {}, {3}},
        // id=13: kind 20 depending on non-sound kind 1 item id=7 (ignored)
        {20, "NonSoundDep", "IgnoredDepEvent", "", {1.0f, 10.0f}, {}, {7}},
    };

    // Build index and destroy temporary Catalog and WAV list immediately to verify ownership.
    pp::SoundIndex index;
    pp::SoundIndex reversedIndex;
    {
        const pp::Catalog cat = buildSyntheticCatalog(specs);
        index = pp::SoundIndex(wavInput, cat);
        std::vector<std::string> revWavs(wavInput.rbegin(), wavInput.rend());
        reversedIndex = pp::SoundIndex(revWavs, cat);
    }

    require(index.wavs().size() == 8 && index.uniqueWavStemCount() == 7, "WAV dedup and stem count");
    require(reversedIndex.wavs().size() == index.wavs().size(), "deterministic WAV count");
    for (std::size_t i = 0; i < index.wavs().size(); ++i) {
        require(index.wavs()[i].basename == reversedIndex.wavs()[i].basename &&
                    index.wavs()[i].normalizedStem == reversedIndex.wavs()[i].normalizedStem,
                "deterministic WAV order");
    }

    const auto& stats = index.catalogStats();
    require(stats.kind2Items == 5 && stats.kind20Items == 6 && stats.kind20Dependencies == 4,
            "synthetic catalog item and dependency counts");
    require(stats.kind2SecondMatchedItems == 2 && stats.kind2SecondMatchedStems == 2,
            "synthetic kind 2 stem counts");
    require(stats.kind20SecondMatchedItems == 1 && stats.kind20SecondMatchedStems == 1,
            "synthetic kind 20 stem counts");
    require(index.findCatalogItem(7) == nullptr, "non-sound catalog item excluded");

    const std::string sssSource =
        "Object TestDino {\n"
        "  set HerdSize \"2:3\"\n"
        "  set LoopMinVolume 10\n"
        "  set DeathDropSoundDelay 0.5\n"
        "  set Sound \"ignored_unnumbered\"\n"
        "  set FootSound00 \"stepgrass\"\n"
        "  set FOOTSOUND01 \"STEPGRASS.wav\"\n"
        "  set FootSound02 \"NONE\"\n"
        "  set FootSound03 \"none.wav\"\n"
        "  set SplashSound00 \"clash\"\n"
        "  set SplashSound01 \"stepgrass.ogg\"\n"
        "  set LoopSound \"Weather:RainLoop.WAV\"\n"
        "  set LoopSound \"\"\n"
        "  set Sound00 \"DINO:ROAREVENT\"\n"
        "  set Sound01 \"Dino:SharedStem\"\n"
        "  set Sound02 \"Dino:BothKinds\"\n"
        "  set Sound03 \"AmbigCat:DupEvent\"\n"
        "  set Sound04 \"SelfDup\"\n"
        "  set Sound05 \"SoloFirst\"\n"
        "  set Sound06 \"Dino:MissingEvent\"\n"
        "  set Sound07 \"Dino:\"\n"
        "  set Sound08 \"sounds\\StepGrass.wav\"\n"
        "  set Sound09 \"NonSoundDep:IgnoredDepEvent\"\n"
        "  set Sound10 \"UnusedSecond\"\n"
        "}\n";

    std::vector<pp::SoundReference> refs;
    {
        const auto doc = pp::sss::parse(sssSource);
        refs = index.resolveDocument(doc, "synthetic.sss");
    }
    require(refs.size() == 19, "synthetic resolved reference count");

    // 0: FootSound00 "stepgrass" -> DirectUnique (deduplicated StepGrass.WAV)
    require(refs[0].source == "synthetic.sss" && refs[0].object == "TestDino" &&
                refs[0].key == "FootSound00" && refs[0].line == 6 &&
                refs[0].family == pp::SoundKeyFamily::FootSound,
            "FootSound00 metadata");
    require(refs[0].matchKind == pp::SoundMatchKind::DirectUnique &&
                refs[0].directSource == pp::DirectWavMatchSource::FullToken &&
                refs[0].directWavIndices.size() == 1 &&
                index.wavs()[refs[0].directWavIndices[0]].basename == "StepGrass.WAV",
            "FootSound00 direct unique");

    // 1: FOOTSOUND01 "STEPGRASS.wav" -> DirectUnique (case + .wav normalization)
    require(refs[1].key == "FOOTSOUND01" && refs[1].line == 7 &&
                refs[1].matchKind == pp::SoundMatchKind::DirectUnique &&
                refs[1].directWavIndices == refs[0].directWavIndices,
            "FOOTSOUND01 case and extension normalization");

    // 2: FootSound02 "NONE" -> NoneMarker (distinct from unresolved and none.wav)
    require(refs[2].line == 8 && refs[2].matchKind == pp::SoundMatchKind::NoneMarker &&
                refs[2].directWavIndices.empty() && refs[2].catalogMatches.empty(),
            "FootSound02 none sentinel");

    // 3: FootSound03 "none.wav" -> DirectUnique (not treated as bare sentinel)
    require(refs[3].line == 9 && refs[3].matchKind == pp::SoundMatchKind::DirectUnique &&
                refs[3].directWavIndices.size() == 1 &&
                index.wavs()[refs[3].directWavIndices[0]].basename == "none.wav",
            "FootSound03 explicit none.wav");

    // 4: SplashSound00 "clash" -> DirectAmbiguous (Clash.wav and clash.WAV)
    require(refs[4].line == 10 && refs[4].family == pp::SoundKeyFamily::SplashSound &&
                refs[4].matchKind == pp::SoundMatchKind::DirectAmbiguous &&
                refs[4].directWavIndices.size() == 2 &&
                index.wavs()[refs[4].directWavIndices[0]].basename == "Clash.wav" &&
                index.wavs()[refs[4].directWavIndices[1]].basename == "clash.WAV",
            "SplashSound00 direct ambiguity");

    // 5: SplashSound01 "stepgrass.ogg" -> Unresolved
    require(refs[5].line == 11 && refs[5].matchKind == pp::SoundMatchKind::Unresolved,
            "SplashSound01 non-wav extension unresolved");

    // 6: LoopSound "Weather:RainLoop.WAV" -> DirectUnique AfterColon
    require(refs[6].line == 12 && refs[6].family == pp::SoundKeyFamily::LoopSound &&
                refs[6].hasColon && refs[6].tokenPrefix == "Weather" &&
                refs[6].finalComponent == "RainLoop.WAV" &&
                refs[6].matchKind == pp::SoundMatchKind::DirectUnique &&
                refs[6].directSource == pp::DirectWavMatchSource::AfterColon &&
                refs[6].directWavIndices.size() == 1 &&
                index.wavs()[refs[6].directWavIndices[0]].basename == "RainLoop.wav",
            "LoopSound colon direct match");

    // 7: LoopSound "" -> Empty (duplicate key preserved)
    require(refs[7].line == 13 && refs[7].family == pp::SoundKeyFamily::LoopSound &&
                refs[7].matchKind == pp::SoundMatchKind::Empty &&
                refs[7].directWavIndices.empty() && refs[7].catalogMatches.empty(),
            "LoopSound empty marker");

    // 8: Sound00 "DINO:ROAREVENT" -> CatalogUnique (id=8, raw params, dedup dep id=2 -> Roar_01)
    require(refs[8].line == 14 && refs[8].family == pp::SoundKeyFamily::Sound &&
                refs[8].matchKind == pp::SoundMatchKind::CatalogUnique &&
                refs[8].directWavIndices.empty() && refs[8].catalogMatches.size() == 1,
            "Sound00 catalog unique");
    {
        const auto& m = refs[8].catalogMatches[0];
        require(m.id == 8 && m.kind == 20 && m.matchedColonPair && !m.matchedFirst &&
                    !m.matchedSecond,
                "Sound00 catalog evidence");
        require(m.rawParameters.has_value() && (*m.rawParameters)[0] == 5.0f &&
                    (*m.rawParameters)[1] == 200.0f,
                "Sound00 raw kind 20 floats");
        require(m.kind2Dependencies.size() == 1 && m.kind2Dependencies[0] == 2,
                "Sound00 deduplicated kind 2 dependency");
        require(m.itemSecondWavIndices.empty() && m.dependencySecondWavIndices.size() == 1 &&
                    refs[8].catalogWavIndices.size() == 1 &&
                    index.wavs()[refs[8].catalogWavIndices[0]].basename == "Roar_01.WaV",
                "Sound00 dependency WAV resolution");
    }

    // 9: Sound01 "Dino:SharedStem" -> DirectUnique AfterColon + catalog id=9 with dedup WAV
    require(refs[9].line == 15 && refs[9].matchKind == pp::SoundMatchKind::DirectUnique &&
                refs[9].directSource == pp::DirectWavMatchSource::AfterColon &&
                refs[9].catalogMatches.size() == 1 && refs[9].catalogMatches[0].id == 9 &&
                refs[9].catalogMatches[0].matchedColonPair &&
                refs[9].catalogMatches[0].itemSecondWavIndices.size() == 1 &&
                refs[9].catalogMatches[0].dependencySecondWavIndices.size() == 1 &&
                refs[9].catalogWavIndices.size() == 1 &&
                index.wavs()[refs[9].catalogWavIndices[0]].basename == "SharedStem.wav",
            "Sound01 deduplicated WAV across kind 20 and kind 2 dependency");

    // 10: Sound02 "Dino:BothKinds" -> CatalogAmbiguous (id=5 kind 2, id=10 kind 20)
    require(refs[10].line == 16 && refs[10].matchKind == pp::SoundMatchKind::CatalogAmbiguous &&
                refs[10].catalogMatches.size() == 2 &&
                refs[10].catalogMatches[0].id == 5 && refs[10].catalogMatches[0].kind == 2 &&
                refs[10].catalogMatches[1].id == 10 && refs[10].catalogMatches[1].kind == 20 &&
                refs[10].catalogMatches[1].kind2Dependencies.empty(),
            "Sound02 kind 2 and kind 20 overlap stays ambiguous");

    // 11: Sound03 "AmbigCat:DupEvent" -> CatalogAmbiguous (id=11, id=12; 2 distinct WAVs)
    require(refs[11].line == 17 && refs[11].matchKind == pp::SoundMatchKind::CatalogAmbiguous &&
                refs[11].catalogMatches.size() == 2 &&
                refs[11].catalogMatches[0].id == 11 && refs[11].catalogMatches[1].id == 12 &&
                refs[11].catalogWavIndices.size() == 2,
            "Sound03 duplicate colon pair stays ambiguous");

    // 12: Sound04 "SelfDup" -> CatalogUnique (same id=4 matched by first and second)
    require(refs[12].line == 18 && refs[12].matchKind == pp::SoundMatchKind::CatalogUnique &&
                refs[12].catalogMatches.size() == 1 && refs[12].catalogMatches[0].id == 4 &&
                refs[12].catalogMatches[0].matchedFirst &&
                refs[12].catalogMatches[0].matchedSecond &&
                !refs[12].catalogMatches[0].matchedColonPair,
            "Sound04 identical CatalogId deduplicated across first and second");

    // 13: Sound05 "SoloFirst" -> CatalogUnique (exact first match)
    require(refs[13].line == 19 && refs[13].matchKind == pp::SoundMatchKind::CatalogUnique &&
                refs[13].catalogMatches.size() == 1 && refs[13].catalogMatches[0].id == 6 &&
                refs[13].catalogMatches[0].matchedFirst &&
                !refs[13].catalogMatches[0].matchedSecond,
            "Sound05 exact first match");

    // 14: Sound06 "Dino:MissingEvent" -> Unresolved (no broad category-only lookup on Dino)
    require(refs[14].line == 20 && refs[14].matchKind == pp::SoundMatchKind::Unresolved &&
                refs[14].catalogMatches.empty() && refs[14].directWavIndices.empty(),
            "Sound06 no broad category lookup");

    // 15: Sound07 "Dino:" -> Unresolved (empty final component)
    require(refs[15].line == 21 && refs[15].hasColon && refs[15].finalComponent.empty() &&
                refs[15].matchKind == pp::SoundMatchKind::Unresolved,
            "Sound07 empty final component");

    // 16: Sound08 "sounds\StepGrass.wav" -> Unresolved (recorded path not stripped or opened)
    require(refs[16].line == 22 && refs[16].matchKind == pp::SoundMatchKind::Unresolved,
            "Sound08 path string not fuzzy matched");

    // 17: Sound09 "NonSoundDep:IgnoredDepEvent" -> CatalogUnique with 0 kind 2 deps
    require(refs[17].line == 23 && refs[17].matchKind == pp::SoundMatchKind::CatalogUnique &&
                refs[17].catalogMatches.size() == 1 && refs[17].catalogMatches[0].id == 13 &&
                refs[17].catalogMatches[0].kind2Dependencies.empty() &&
                refs[17].catalogMatches[0].rawParameters.has_value() &&
                (*refs[17].catalogMatches[0].rawParameters)[0] == 1.0f &&
                (*refs[17].catalogMatches[0].rawParameters)[1] == 10.0f,
            "Sound09 non-kind-2 dependency ignored");

    // 18: Sound10 "UnusedSecond" -> CatalogUnique (exact second match)
    require(refs[18].line == 24 && refs[18].matchKind == pp::SoundMatchKind::CatalogUnique &&
                refs[18].catalogMatches.size() == 1 && refs[18].catalogMatches[0].id == 6 &&
                refs[18].catalogMatches[0].matchedSecond &&
                !refs[18].catalogMatches[0].matchedFirst,
            "Sound10 exact second match");

    // Summary check.
    const auto summary = pp::summarizeSoundReferences(refs);
    require(summary.overall.total == 19 && summary.overall.directUnique == 5 &&
                summary.overall.directAmbiguous == 1 && summary.overall.catalogUnique == 5 &&
                summary.overall.catalogAmbiguous == 2 && summary.overall.unresolved == 4 &&
                summary.overall.empty == 1 && summary.overall.marker == 1,
            "synthetic overall summary");
    const auto& footSum = summary.byFamily.at(pp::SoundKeyFamily::FootSound);
    const auto& splashSum = summary.byFamily.at(pp::SoundKeyFamily::SplashSound);
    const auto& loopSum = summary.byFamily.at(pp::SoundKeyFamily::LoopSound);
    const auto& soundSum = summary.byFamily.at(pp::SoundKeyFamily::Sound);
    require(footSum.total == 4 && footSum.directUnique == 3 && footSum.marker == 1,
            "synthetic FootSound summary");
    require(splashSum.total == 2 && splashSum.directAmbiguous == 1 && splashSum.unresolved == 1,
            "synthetic SplashSound summary");
    require(loopSum.total == 2 && loopSum.directUnique == 1 && loopSum.empty == 1,
            "synthetic LoopSound summary");
    require(soundSum.total == 11 && soundSum.directUnique == 1 && soundSum.catalogUnique == 5 &&
                soundSum.catalogAmbiguous == 2 && soundSum.unresolved == 3,
            "synthetic Sound summary");
}

void corpus(const pp::fs::path& waveRoot, const pp::fs::path& catalogPath,
            const pp::fs::path& sssRoot) {
    // Enumerate flat regular non-symlink WAV basenames only.
    std::vector<std::string> wavNames;
    for (const auto& entry : pp::fs::directory_iterator(waveRoot)) {
        const auto st = entry.symlink_status();
        if (pp::fs::is_symlink(st) || !pp::fs::is_regular_file(st)) continue;
        if (lowerExt(entry.path()) != ".wav") continue;
        wavNames.push_back(entry.path().filename().string());
    }
    std::sort(wavNames.begin(), wavNames.end());
    require(wavNames.size() == 118, "sound refs corpus WAV count");

    const auto catStatus = pp::fs::symlink_status(catalogPath);
    require(!pp::fs::is_symlink(catStatus) && pp::fs::is_regular_file(catStatus),
            "sound refs corpus catalog regular file");
    pp::Reader catReader(catalogPath);
    const pp::Catalog catalog(catReader);
    require(catReader.pos == catReader.bytes.size(), "sound refs corpus catalog extent");

    const pp::SoundIndex index(wavNames, catalog);
    require(index.wavs().size() == 118 && index.uniqueWavStemCount() == 118,
            "sound refs corpus distinct WAV stems");

    const auto& stats = index.catalogStats();
    require(stats.kind20Items == 148 && stats.kind20Dependencies == 145,
            "sound refs corpus kind 20 and dependency count");
    require(stats.kind2SecondMatchedItems == 121 && stats.kind2SecondMatchedStems == 117,
            "sound refs corpus kind 2 second label matches");
    require(stats.kind20SecondMatchedItems == 132 && stats.kind20SecondMatchedStems == 106,
            "sound refs corpus kind 20 second label matches");

    std::vector<pp::fs::path> sssPaths;
    for (const auto& entry : pp::fs::recursive_directory_iterator(sssRoot)) {
        const auto st = entry.symlink_status();
        if (pp::fs::is_symlink(st) || !pp::fs::is_regular_file(st)) continue;
        if (lowerExt(entry.path()) != ".sss") continue;
        sssPaths.push_back(entry.path());
    }
    std::sort(sssPaths.begin(), sssPaths.end());
    require(sssPaths.size() == 14, "sound refs corpus SSS count");

    std::vector<pp::SoundReference> allRefs;
    for (const auto& path : sssPaths) {
        const pp::Reader reader(path);
        const std::string text(reader.bytes.begin(), reader.bytes.end());
        const auto doc = pp::sss::parse(text);
        require(text == doc.roundTrip(), "sound refs corpus SSS round trip");
        auto docRefs = index.resolveDocument(doc);
        allRefs.insert(allRefs.end(), docRefs.begin(), docRefs.end());
    }

    const auto summary = pp::summarizeSoundReferences(allRefs);
    const auto& foot = summary.byFamily.at(pp::SoundKeyFamily::FootSound);
    const auto& splash = summary.byFamily.at(pp::SoundKeyFamily::SplashSound);
    const auto& loop = summary.byFamily.at(pp::SoundKeyFamily::LoopSound);
    const auto& sound = summary.byFamily.at(pp::SoundKeyFamily::Sound);

    require(foot.total == 28 && splash.total == 20, "sound refs corpus foot and splash counts");
    require(foot.directTotal() + splash.directTotal() == 44 &&
                foot.directAmbiguous + splash.directAmbiguous == 0,
            "sound refs corpus direct foot and splash assignments");
    require(foot.marker + splash.marker == 4, "sound refs corpus none markers");
    require(loop.total == 2 && loop.empty == 1, "sound refs corpus loop sound counts");
    require(sound.total == 22 && sound.directTotal() == 0,
            "sound refs corpus numbered sound counts");

    // Aggregate totals only, no raw names, file contents, or derived asset output.
    std::cout << "SOUND_REFS wav_files=" << index.wavs().size()
              << " wav_stems=" << index.uniqueWavStemCount()
              << " sss_files=" << sssPaths.size()
              << " kind2=" << stats.kind2Items
              << " kind20=" << stats.kind20Items
              << " kind20_deps=" << stats.kind20Dependencies
              << " kind2_wav_items=" << stats.kind2SecondMatchedItems
              << " kind2_wav_stems=" << stats.kind2SecondMatchedStems
              << " kind20_wav_items=" << stats.kind20SecondMatchedItems
              << " kind20_wav_stems=" << stats.kind20SecondMatchedStems << '\n';

    for (pp::SoundKeyFamily family : {pp::SoundKeyFamily::Sound, pp::SoundKeyFamily::FootSound,
                                      pp::SoundKeyFamily::SplashSound,
                                      pp::SoundKeyFamily::LoopSound}) {
        const std::string label = std::string("KEY family=") + pp::soundKeyFamilyName(family);
        printCounts(label.c_str(), summary.byFamily.at(family));
    }
    printCounts("TOTAL", summary.overall);
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            synthetic();
        } else if (argc == 4) {
            corpus(argv[1], argv[2], argv[3]);
        } else {
            return 2;
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
