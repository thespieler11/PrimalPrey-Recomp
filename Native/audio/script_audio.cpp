#include "audio/script_audio.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <set>
#include <utility>

namespace pp::audio {

namespace {

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

bool equalsNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool startsWithNoCase(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(text[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

std::string fieldAsString(const pp::sss::Field& f) {
    if (const auto* s = std::get_if<std::string>(&f.value)) {
        return *s;
    }
    return {};
}

bool hasHexPrefix(std::string_view tok) noexcept {
    if (!tok.empty() && (tok.front() == '+' || tok.front() == '-')) {
        tok.remove_prefix(1);
    }
    return tok.size() >= 2 && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X');
}

std::optional<float> fieldAsFloat(const pp::sss::Field& f) {
    if (const auto* d = std::get_if<double>(&f.value)) {
        const float v = static_cast<float>(*d);
        return std::isfinite(v) ? std::optional<float>(v) : std::nullopt;
    }
    if (const auto* i = std::get_if<std::int64_t>(&f.value)) {
        return static_cast<float>(*i);
    }
    if (const auto* s = std::get_if<std::string>(&f.value)) {
        std::size_t start = 0;
        std::size_t endIdx = s->size();
        while (start < endIdx && std::isspace(static_cast<unsigned char>((*s)[start]))) {
            ++start;
        }
        while (endIdx > start && std::isspace(static_cast<unsigned char>((*s)[endIdx - 1]))) {
            --endIdx;
        }
        if (start == endIdx) {
            return std::nullopt;
        }
        const std::string_view trimmed(s->data() + start, endIdx - start);
        if (hasHexPrefix(trimmed)) {
            return std::nullopt;
        }
        const std::string copy(trimmed);
        errno = 0;
        char* end = nullptr;
        const float v = std::strtof(copy.c_str(), &end);
        if (errno == 0 && end == copy.c_str() + copy.size() && std::isfinite(v)) {
            return v;
        }
    }
    return std::nullopt;
}

void splitObjectName(std::string_view raw, std::string& outName, std::string& outParent) {
    const std::size_t colon = raw.find(':');
    if (colon == std::string_view::npos) {
        outName.assign(raw);
        outParent.clear();
    } else {
        outName.assign(raw.substr(0, colon));
        outParent.assign(raw.substr(colon + 1));
    }
}

std::vector<const pp::sss::Object*> buildInheritanceChain(
    const pp::sss::Object& obj,
    const std::map<std::string, const pp::sss::Object*>& rawObjects) {
    std::vector<const pp::sss::Object*> chain;
    std::string name;
    std::string curParent;
    splitObjectName(obj.name, name, curParent);
    curParent = toLowerAscii(curParent);

    for (int depth = 0; depth < 8 && !curParent.empty(); ++depth) {
        const auto it = rawObjects.find(curParent);
        if (it == rawObjects.end()) {
            break;
        }
        chain.push_back(it->second);
        std::string pName;
        std::string pParent;
        splitObjectName(it->second->name, pName, pParent);
        curParent = toLowerAscii(pParent);
    }
    std::reverse(chain.begin(), chain.end());
    chain.push_back(&obj);
    return chain;
}

void appendUnique(std::vector<std::string>& vec, std::string value) {
    if (value.empty()) {
        return;
    }
    if (std::find(vec.begin(), vec.end(), value) == vec.end()) {
        vec.push_back(std::move(value));
    }
}

// Check if a sound reference string looks like a sound stem or category ref
// (e.g. "As-footstep-small01", "[Weapon:shot]", or "thunder01.wav").
bool looksLikeSoundRef(std::string_view val) {
    if (val.empty()) {
        return false;
    }
    const std::string lower = toLowerAscii(val);
    if (lower == "none" || lower == "null") {
        return false;
    }
    for (unsigned char ch : val) {
        if (std::isspace(ch)) {
            return false;
        }
    }
    return true;
}

// Normalize keys like "PainSound01" -> "pain", "AttackSound" -> "attack".
std::string normalizeSoundGroup(std::string_view key) {
    std::string g = toLowerAscii(key);
    while (!g.empty() && std::isdigit(static_cast<unsigned char>(g.back()))) {
        g.pop_back();
    }
    constexpr std::string_view kSoundSuffix = "sound";
    if (g.size() > kSoundSuffix.size() &&
        g.compare(g.size() - kSoundSuffix.size(), kSoundSuffix.size(), kSoundSuffix) == 0) {
        g.resize(g.size() - kSoundSuffix.size());
    }
    while (!g.empty() && g.back() == '_') {
        g.pop_back();
    }
    return g;
}

std::string_view trimAscii(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

void applyEquipFields(EquipAudioEntry& entry, const pp::sss::Object& obj) {
    for (const auto& field : obj.fields) {
        const std::string key = toLowerAscii(field.key);
        if (key == "sound_use") {
            const std::string ref = fieldAsString(field);
            if (looksLikeSoundRef(ref)) {
                const std::string stem = extractSoundStem(ref);
                if (!stem.empty()) {
                    entry.soundUseRef = ref;
                    entry.soundUseStem = stem;
                }
            }
        } else if (key == "sound_noammo") {
            const std::string ref = fieldAsString(field);
            if (looksLikeSoundRef(ref)) {
                const std::string stem = extractSoundStem(ref);
                if (!stem.empty()) {
                    entry.soundNoAmmoRef = ref;
                    entry.soundNoAmmoStem = stem;
                }
            }
        }
    }
}

void applyDinoFields(DinoAudioEntry& entry, const pp::sss::Object& obj) {
    for (const auto& field : obj.fields) {
        const std::string key = toLowerAscii(field.key);
        if (key == "deathdropsounddelay") {
            if (const auto v = fieldAsFloat(field)) {
                entry.deathDropSoundDelaySec = (*v >= 0.0f) ? *v : 0.0f;
            }
        } else if (startsWithNoCase(key, "footsound")) {
            const std::string ref = fieldAsString(field);
            if (looksLikeSoundRef(ref)) {
                const std::string stem = extractSoundStem(ref);
                if (!stem.empty()) {
                    appendUnique(entry.footSoundRefs, ref);
                    appendUnique(entry.footSoundStems, stem);
                }
            }
        } else if (startsWithNoCase(key, "splashsound")) {
            const std::string ref = fieldAsString(field);
            if (looksLikeSoundRef(ref)) {
                const std::string stem = extractSoundStem(ref);
                if (!stem.empty()) {
                    appendUnique(entry.splashSoundRefs, ref);
                    appendUnique(entry.splashSoundStems, stem);
                }
            }
        } else if (key.find("sound") != std::string::npos) {
            const std::string ref = fieldAsString(field);
            if (looksLikeSoundRef(ref)) {
                const std::string stem = extractSoundStem(ref);
                const std::string group = normalizeSoundGroup(key);
                if (!stem.empty() && !group.empty()) {
                    appendUnique(entry.otherSoundStems[group], stem);
                }
            }
        }
    }
}

void applyProjectileCollisionFields(ProjectileCollisionAudio& entry, const pp::sss::Object& obj) {
    for (const auto& field : obj.fields) {
        const std::string key = toLowerAscii(field.key);
        if (!startsWithNoCase(key, "sound")) {
            continue;
        }
        const std::string raw = fieldAsString(field);
        const std::size_t colon = raw.find(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 >= raw.size()) {
            continue;
        }
        const std::string_view matView = trimAscii(std::string_view(raw).substr(0, colon));
        if (matView.empty() || !looksLikeSoundRef(matView)) {
            continue;
        }
        const std::string material = toLowerAscii(matView);
        std::string ref = raw.substr(colon + 1);
        if (ref.empty() || ref == "[]") {
            continue;
        }
        const std::string stem = extractSoundStem(ref);
        if (stem.empty() || !looksLikeSoundRef(stem)) {
            continue;
        }
        appendUnique(entry.refsByMaterial[material], ref);
        appendUnique(entry.stemsByMaterial[material], stem);
    }
}

} // namespace

const EquipAudioEntry* ScriptAudioConfig::findEquip(std::string_view name) const noexcept {
    for (const auto& entry : equip) {
        if (equalsNoCase(entry.name, name)) {
            return &entry;
        }
    }
    return nullptr;
}

const DinoAudioEntry* ScriptAudioConfig::findDino(std::string_view name) const noexcept {
    for (const auto& entry : dinos) {
        if (equalsNoCase(entry.name, name)) {
            return &entry;
        }
    }
    return nullptr;
}

const ProjectileCollisionAudio* ScriptAudioConfig::findProjectileCollision(
    std::string_view name) const noexcept {
    for (const auto& entry : projectileCollisions) {
        if (equalsNoCase(entry.name, name)) {
            return &entry;
        }
    }
    return nullptr;
}

std::vector<std::string> ScriptAudioConfig::allReferencedStems() const {
    std::set<std::string> unique;
    for (const auto& e : equip) {
        if (!e.soundUseStem.empty()) unique.insert(e.soundUseStem);
        if (!e.soundNoAmmoStem.empty()) unique.insert(e.soundNoAmmoStem);
    }
    for (const auto& d : dinos) {
        for (const auto& s : d.footSoundStems) unique.insert(s);
        for (const auto& s : d.splashSoundStems) unique.insert(s);
        for (const auto& kv : d.otherSoundStems) {
            for (const auto& s : kv.second) unique.insert(s);
        }
    }
    return std::vector<std::string>(unique.begin(), unique.end());
}

std::vector<std::string> ScriptAudioConfig::allProjectileStems() const {
    std::set<std::string> unique;
    for (const auto& p : projectileCollisions) {
        for (const auto& kv : p.stemsByMaterial) {
            for (const auto& s : kv.second) unique.insert(s);
        }
    }
    return std::vector<std::string>(unique.begin(), unique.end());
}

std::vector<EquipAudioEntry> parseEquipAudio(const pp::sss::Document& doc) {
    std::map<std::string, const pp::sss::Object*> rawObjects;
    for (const auto& obj : doc.objects()) {
        std::string name;
        std::string parent;
        splitObjectName(obj.name, name, parent);
        rawObjects[toLowerAscii(name)] = &obj;
    }

    std::vector<EquipAudioEntry> out;
    out.reserve(doc.objects().size());
    for (const auto& obj : doc.objects()) {
        EquipAudioEntry entry;
        splitObjectName(obj.name, entry.name, entry.parentName);
        const auto chain = buildInheritanceChain(obj, rawObjects);
        for (const auto* node : chain) {
            applyEquipFields(entry, *node);
        }
        if (!entry.soundUseStem.empty() || !entry.soundNoAmmoStem.empty()) {
            out.push_back(std::move(entry));
        }
    }
    return out;
}

std::vector<DinoAudioEntry> parseDinoAudio(const pp::sss::Document& doc) {
    std::map<std::string, const pp::sss::Object*> rawObjects;
    for (const auto& obj : doc.objects()) {
        std::string name;
        std::string parent;
        splitObjectName(obj.name, name, parent);
        rawObjects[toLowerAscii(name)] = &obj;
    }

    std::vector<DinoAudioEntry> out;
    out.reserve(doc.objects().size());
    for (const auto& obj : doc.objects()) {
        DinoAudioEntry entry;
        splitObjectName(obj.name, entry.name, entry.parentName);
        const auto chain = buildInheritanceChain(obj, rawObjects);
        for (const auto* node : chain) {
            applyDinoFields(entry, *node);
        }
        if (entry.deathDropSoundDelaySec > 0.0f ||
            !entry.footSoundStems.empty() ||
            !entry.splashSoundStems.empty() ||
            !entry.otherSoundStems.empty()) {
            out.push_back(std::move(entry));
        }
    }
    return out;
}

std::vector<ProjectileCollisionAudio> parseProjectileCollisionAudio(
    const pp::sss::Document& doc) {
    std::map<std::string, const pp::sss::Object*> rawObjects;
    for (const auto& obj : doc.objects()) {
        std::string name;
        std::string parent;
        splitObjectName(obj.name, name, parent);
        rawObjects[toLowerAscii(name)] = &obj;
    }

    std::vector<ProjectileCollisionAudio> out;
    for (const auto& obj : doc.objects()) {
        ProjectileCollisionAudio entry;
        splitObjectName(obj.name, entry.name, entry.parentName);
        const auto chain = buildInheritanceChain(obj, rawObjects);
        for (const auto* node : chain) {
            applyProjectileCollisionFields(entry, *node);
        }
        if (!entry.stemsByMaterial.empty()) {
            out.push_back(std::move(entry));
        }
    }
    return out;
}

std::size_t bindScriptAudioCues(AudioCueTable& cues, const ScriptAudioConfig& cfg) {
    std::size_t count = 0;
    for (const auto& e : cfg.equip) {
        const std::string base = "equip:" + toLowerAscii(e.name);
        if (!e.soundUseStem.empty()) {
            cues.bind(base + ":use", e.soundUseStem);
            ++count;
        }
        if (!e.soundNoAmmoStem.empty()) {
            cues.bind(base + ":noammo", e.soundNoAmmoStem);
            ++count;
        }
    }
    for (const auto& d : cfg.dinos) {
        const std::string base = "dino:" + toLowerAscii(d.name);
        for (const auto& stem : d.footSoundStems) {
            cues.bind(base + ":foot", stem);
            ++count;
        }
        for (const auto& stem : d.splashSoundStems) {
            cues.bind(base + ":splash", stem);
            ++count;
        }
        for (const auto& kv : d.otherSoundStems) {
            for (const auto& stem : kv.second) {
                cues.bind(base + ":" + kv.first, stem);
                ++count;
            }
        }
    }
    return count;
}

std::size_t bindProjectileCollisionCues(
    AudioCueTable& cues,
    const std::vector<ProjectileCollisionAudio>& collisions) {
    std::size_t count = 0;
    for (const auto& p : collisions) {
        const std::string base = "proj:" + toLowerAscii(p.name);
        for (const auto& kv : p.stemsByMaterial) {
            for (const auto& stem : kv.second) {
                cues.bind(base + ":" + kv.first, stem);
                ++count;
            }
        }
    }
    return count;
}

std::vector<std::string> findMissingScriptAudioStems(const ScriptAudioConfig& cfg,
                                                     const AudioBank& bank) {
    std::vector<std::string> missing;
    for (const auto& stem : cfg.allReferencedStems()) {
        if (bank.findClip(stem) == nullptr) {
            missing.push_back(stem);
        }
    }
    return missing;
}

std::vector<std::string> findMissingProjectileStems(const ScriptAudioConfig& cfg,
                                                    const AudioBank& bank) {
    std::vector<std::string> missing;
    for (const auto& stem : cfg.allProjectileStems()) {
        if (bank.findClip(stem) == nullptr) {
            missing.push_back(stem);
        }
    }
    return missing;
}

} // namespace pp::audio
