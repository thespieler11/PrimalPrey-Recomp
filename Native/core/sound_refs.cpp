#include "core/sound_refs.hpp"
#include <algorithm>
#include <locale>
#include <set>
#include <sstream>

namespace pp {
namespace {

bool isAsciiDigits(std::string_view text) noexcept {
    if (text.empty()) return false;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

bool hasNumberedPrefix(std::string_view lower, std::string_view prefix) noexcept {
    return lower.size() > prefix.size() &&
           lower.substr(0, prefix.size()) == prefix &&
           isAsciiDigits(lower.substr(prefix.size()));
}

std::string valueToText(const sss::Value& value) {
    if (const auto* text = std::get_if<std::string>(&value)) return *text;
    if (const auto* number = std::get_if<std::int64_t>(&value)) return std::to_string(*number);
    if (const auto* flag = std::get_if<bool>(&value)) return *flag ? "true" : "false";
    if (const auto* pair = std::get_if<sss::ColonPair>(&value)) {
        return std::to_string(pair->first) + ":" + std::to_string(pair->second);
    }
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::get<double>(value);
    return out.str();
}

void tallyMatch(SoundMatchCounts& counts, SoundMatchKind kind) noexcept {
    ++counts.total;
    switch (kind) {
    case SoundMatchKind::Empty:
        ++counts.empty;
        break;
    case SoundMatchKind::NoneMarker:
        ++counts.marker;
        break;
    case SoundMatchKind::DirectUnique:
        ++counts.directUnique;
        break;
    case SoundMatchKind::DirectAmbiguous:
        ++counts.directAmbiguous;
        break;
    case SoundMatchKind::CatalogUnique:
        ++counts.catalogUnique;
        break;
    case SoundMatchKind::CatalogAmbiguous:
        ++counts.catalogAmbiguous;
        break;
    case SoundMatchKind::Unresolved:
        ++counts.unresolved;
        break;
    }
}

void appendUnique(std::vector<CatalogId>& list, CatalogId id) {
    if (list.empty() || list.back() != id) list.push_back(id);
}

} // namespace

std::string normalizeAsciiLower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string normalizeWavStem(std::string_view name) {
    std::string lower = normalizeAsciiLower(name);
    if (lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".wav") == 0) {
        lower.resize(lower.size() - 4);
    }
    return lower;
}

std::optional<SoundKeyFamily> classifySoundKey(std::string_view key) {
    const std::string lower = normalizeAsciiLower(key);
    if (lower == "loopsound") return SoundKeyFamily::LoopSound;
    if (hasNumberedPrefix(lower, "footsound")) return SoundKeyFamily::FootSound;
    if (hasNumberedPrefix(lower, "splashsound")) return SoundKeyFamily::SplashSound;
    if (hasNumberedPrefix(lower, "sound")) return SoundKeyFamily::Sound;
    return std::nullopt;
}

SoundIndex::SoundIndex(const std::vector<std::string>& wavBasenames) {
    indexWavs(wavBasenames);
}

SoundIndex::SoundIndex(const std::vector<std::string>& wavBasenames, const Catalog& catalog) {
    indexWavs(wavBasenames);
    indexCatalog(catalog);
}

void SoundIndex::indexWavs(const std::vector<std::string>& wavBasenames) {
    // Deduplicate identical raw basenames while keeping distinct names that collide on stem.
    const std::set<std::string> uniqueNames(wavBasenames.begin(), wavBasenames.end());
    wavs_.reserve(uniqueNames.size());
    for (const auto& basename : uniqueNames) {
        const std::size_t index = wavs_.size();
        std::string stem = normalizeWavStem(basename);
        wavs_.push_back(WavEntry{basename, stem});
        if (!stem.empty()) {
            wavByStem_[stem].push_back(index);
        }
    }
}

void SoundIndex::indexCatalog(const Catalog& catalog) {
    // Pass 1: capture all sound catalogue items (kind 2 and kind 20) in CatalogId order.
    for (const auto& [id, record] : catalog.records) {
        if (record.className != "SCatalogItem") continue;
        if (record.kind != 2 && record.kind != 20) continue;

        CatalogSoundItem item{};
        item.id = id;
        item.kind = record.kind;
        if (!record.strings.empty()) item.first = record.strings[0];
        if (record.strings.size() >= 2) item.second = record.strings[1];

        item.normalizedFirst = normalizeWavStem(item.first);
        item.normalizedSecondStem = normalizeWavStem(item.second);
        const std::string firstLower = normalizeAsciiLower(item.first);
        if (!firstLower.empty() && !item.normalizedSecondStem.empty()) {
            item.normalizedColonPair = firstLower + ":" + item.normalizedSecondStem;
        }
        if (record.kind == 20) {
            item.rawParameters = record.parameters;
        }
        if (!item.normalizedSecondStem.empty()) {
            const auto it = wavByStem_.find(item.normalizedSecondStem);
            if (it != wavByStem_.end()) {
                item.secondWavIndices = it->second;
            }
        }
        if (record.kind == 20) {
            std::set<CatalogId> deps;
            for (CatalogId depId : record.dependencies) {
                const auto depIt = catalog.records.find(depId);
                if (depIt != catalog.records.end() &&
                    depIt->second.className == "SCatalogItem" &&
                    depIt->second.kind == 2) {
                    deps.insert(depId);
                }
            }
            item.kind2Dependencies.assign(deps.begin(), deps.end());
        }

        catalogItems_.emplace(id, std::move(item));
    }

    // Pass 2: build deterministic identifier lookup tables and aggregate stats.
    std::set<std::string> kind2MatchedStems;
    std::set<std::string> kind20MatchedStems;

    for (const auto& [id, item] : catalogItems_) {
        if (!item.normalizedFirst.empty()) {
            appendUnique(catalogByFirst_[item.normalizedFirst], id);
        }
        if (!item.normalizedSecondStem.empty()) {
            appendUnique(catalogBySecond_[item.normalizedSecondStem], id);
        }
        if (!item.normalizedColonPair.empty()) {
            appendUnique(catalogByColonPair_[item.normalizedColonPair], id);
        }

        if (item.kind == 2) {
            ++catalogStats_.kind2Items;
            if (!item.secondWavIndices.empty()) {
                ++catalogStats_.kind2SecondMatchedItems;
                kind2MatchedStems.insert(item.normalizedSecondStem);
            }
        } else if (item.kind == 20) {
            ++catalogStats_.kind20Items;
            catalogStats_.kind20Dependencies += item.kind2Dependencies.size();
            if (!item.secondWavIndices.empty()) {
                ++catalogStats_.kind20SecondMatchedItems;
                kind20MatchedStems.insert(item.normalizedSecondStem);
            }
        }
    }

    catalogStats_.kind2SecondMatchedStems = kind2MatchedStems.size();
    catalogStats_.kind20SecondMatchedStems = kind20MatchedStems.size();
}

const CatalogSoundItem* SoundIndex::findCatalogItem(CatalogId id) const noexcept {
    const auto it = catalogItems_.find(id);
    return it == catalogItems_.end() ? nullptr : &it->second;
}

std::vector<std::size_t> SoundIndex::lookupWavStem(std::string_view name) const {
    const std::string stem = normalizeWavStem(name);
    if (stem.empty()) return {};
    const auto it = wavByStem_.find(stem);
    return it == wavByStem_.end() ? std::vector<std::size_t>{} : it->second;
}

SoundReference SoundIndex::resolveToken(std::string_view source, std::string_view object,
                                        std::string_view key, std::size_t line,
                                        SoundKeyFamily family,
                                        std::string_view rawValue) const {
    SoundReference ref{};
    ref.source = std::string(source);
    ref.object = std::string(object);
    ref.key = std::string(key);
    ref.line = line;
    ref.family = family;
    ref.rawValue = std::string(rawValue);

    const std::size_t lastColon = rawValue.rfind(':');
    if (lastColon != std::string_view::npos) {
        ref.hasColon = true;
        ref.tokenPrefix = std::string(rawValue.substr(0, lastColon));
        ref.finalComponent = std::string(rawValue.substr(lastColon + 1));
    } else {
        ref.finalComponent = std::string(rawValue);
    }

    if (rawValue.empty()) {
        ref.matchKind = SoundMatchKind::Empty;
        return ref;
    }

    const std::string rawLower = normalizeAsciiLower(rawValue);
    if (rawLower == "none") {
        ref.normalizedToken = rawLower;
        ref.normalizedFinalStem = rawLower;
        ref.matchKind = SoundMatchKind::NoneMarker;
        return ref;
    }

    ref.normalizedToken = normalizeWavStem(rawValue);
    ref.normalizedFinalStem = normalizeWavStem(ref.finalComponent);

    // Direct WAV stem match on full token, or on final component after a colon.
    if (!ref.normalizedToken.empty()) {
        const auto fullWav = wavByStem_.find(ref.normalizedToken);
        if (fullWav != wavByStem_.end()) {
            ref.directSource = DirectWavMatchSource::FullToken;
            ref.directWavIndices = fullWav->second;
        }
    }
    if (ref.directWavIndices.empty() && ref.hasColon && !ref.normalizedFinalStem.empty()) {
        const auto suffixWav = wavByStem_.find(ref.normalizedFinalStem);
        if (suffixWav != wavByStem_.end()) {
            ref.directSource = DirectWavMatchSource::AfterColon;
            ref.directWavIndices = suffixWav->second;
        }
    }

    // Exact catalogue string evidence against full normalized token only (never prefix-only).
    std::map<CatalogId, CatalogMatchEvidence> byId;
    auto recordCatalogHits = [&](const std::map<std::string, std::vector<CatalogId>>& table,
                                 const std::string& query, bool asFirst, bool asSecond,
                                 bool asPair) {
        if (query.empty()) return;
        const auto it = table.find(query);
        if (it == table.end()) return;
        for (CatalogId id : it->second) {
            const auto [entryIt, inserted] = byId.emplace(id, CatalogMatchEvidence{});
            auto& entry = entryIt->second;
            if (inserted) {
                const auto& item = catalogItems_.at(id);
                entry.id = item.id;
                entry.kind = item.kind;
                entry.rawParameters = item.rawParameters;
                entry.kind2Dependencies = item.kind2Dependencies;
                entry.itemSecondWavIndices = item.secondWavIndices;
                std::set<std::size_t> depWavs;
                for (CatalogId depId : item.kind2Dependencies) {
                    const auto depIt = catalogItems_.find(depId);
                    if (depIt != catalogItems_.end()) {
                        depWavs.insert(depIt->second.secondWavIndices.begin(),
                                       depIt->second.secondWavIndices.end());
                    }
                }
                entry.dependencySecondWavIndices.assign(depWavs.begin(), depWavs.end());
            }
            if (asFirst) entry.matchedFirst = true;
            if (asSecond) entry.matchedSecond = true;
            if (asPair) entry.matchedColonPair = true;
        }
    };

    recordCatalogHits(catalogByColonPair_, ref.normalizedToken, false, false, true);
    recordCatalogHits(catalogBySecond_, ref.normalizedToken, false, true, false);
    recordCatalogHits(catalogByFirst_, ref.normalizedToken, true, false, false);

    std::set<std::size_t> allCatalogWavs;
    ref.catalogMatches.reserve(byId.size());
    for (auto& [id, evidence] : byId) {
        (void)id;
        allCatalogWavs.insert(evidence.itemSecondWavIndices.begin(),
                              evidence.itemSecondWavIndices.end());
        allCatalogWavs.insert(evidence.dependencySecondWavIndices.begin(),
                              evidence.dependencySecondWavIndices.end());
        ref.catalogMatches.push_back(std::move(evidence));
    }
    ref.catalogWavIndices.assign(allCatalogWavs.begin(), allCatalogWavs.end());

    if (!ref.directWavIndices.empty()) {
        ref.matchKind = ref.directWavIndices.size() == 1 ? SoundMatchKind::DirectUnique
                                                         : SoundMatchKind::DirectAmbiguous;
    } else if (!ref.catalogMatches.empty()) {
        ref.matchKind = ref.catalogMatches.size() == 1 ? SoundMatchKind::CatalogUnique
                                                       : SoundMatchKind::CatalogAmbiguous;
    } else {
        ref.matchKind = SoundMatchKind::Unresolved;
    }

    return ref;
}

std::vector<SoundReference> SoundIndex::resolveDocument(const sss::Document& doc,
                                                        std::string_view source) const {
    std::vector<SoundReference> refs;
    for (const auto& obj : doc.objects()) {
        for (const auto& field : obj.fields) {
            const auto family = classifySoundKey(field.key);
            if (!family.has_value()) continue;
            const std::string raw = valueToText(field.value);
            refs.push_back(resolveToken(source, obj.name, field.key, field.line, *family, raw));
        }
    }
    return refs;
}

std::vector<SoundReference> collectDinoFootSoundReferences(
    const std::vector<SoundReference>& refs,
    std::string_view objectName) {
    const std::string targetLower = normalizeAsciiLower(objectName);
    std::vector<SoundReference> out;
    for (const auto& ref : refs) {
        if (ref.family != SoundKeyFamily::FootSound) continue;
        if (normalizeAsciiLower(ref.object) != targetLower) continue;
        out.push_back(ref);
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const SoundReference& a, const SoundReference& b) {
                         return normalizeAsciiLower(a.key) < normalizeAsciiLower(b.key);
                     });
    const std::size_t limit = clampDinoFootSoundCount(out.size());
    if (out.size() > limit) {
        out.resize(limit);
    }
    return out;
}

std::vector<SoundReference> collectDinoSplashSoundReferences(
    const std::vector<SoundReference>& refs,
    std::string_view objectName) {
    const std::string targetLower = normalizeAsciiLower(objectName);
    std::vector<SoundReference> out;
    for (const auto& ref : refs) {
        if (ref.family != SoundKeyFamily::SplashSound) continue;
        if (normalizeAsciiLower(ref.object) != targetLower) continue;
        out.push_back(ref);
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const SoundReference& a, const SoundReference& b) {
                         return normalizeAsciiLower(a.key) < normalizeAsciiLower(b.key);
                     });
    const std::size_t limit = clampDinoSplashSoundCount(out.size());
    if (out.size() > limit) {
        out.resize(limit);
    }
    return out;
}

SoundSummary summarizeSoundReferences(const std::vector<SoundReference>& refs) {
    SoundSummary summary{};
    summary.byFamily[SoundKeyFamily::Sound] = {};
    summary.byFamily[SoundKeyFamily::FootSound] = {};
    summary.byFamily[SoundKeyFamily::SplashSound] = {};
    summary.byFamily[SoundKeyFamily::LoopSound] = {};

    for (const auto& ref : refs) {
        tallyMatch(summary.overall, ref.matchKind);
        tallyMatch(summary.byFamily[ref.family], ref.matchKind);
    }
    return summary;
}

const char* soundKeyFamilyName(SoundKeyFamily family) noexcept {
    switch (family) {
    case SoundKeyFamily::Sound:
        return "Sound";
    case SoundKeyFamily::FootSound:
        return "FootSound";
    case SoundKeyFamily::SplashSound:
        return "SplashSound";
    case SoundKeyFamily::LoopSound:
        return "LoopSound";
    }
    return "Unknown";
}

} // namespace pp
