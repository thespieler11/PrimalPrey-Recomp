#pragma once

#include "core/sss.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp::ui {

// Dinopedia species card builder backed by Dinosaurs.sss.
// String/RTTI citations from _local_disasm/strings_gameplay.txt:
//   0x005EE348  "dinopedia_screen"
//   0x005FC6C4  "layout s screen:dinopedia_screen screens.scr:dinopedia"
//   0x005F7BF0  ".?AVSLayoutDinopedia@@"

namespace detail::dinopedia {

inline bool isSpaceAscii(unsigned char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

} // namespace detail::dinopedia

struct StatRange8 {
    // Order verified in Dinosaurs.sss comment:
    //   "DayFemaleMin:DayFemaleMax:DayMaleMin:DayMaleMax:
    //    NightFemaleMin:NightFemaleMax:NightMaleMin:NightMaleMax"
    std::int32_t dayFemaleMin = 0;
    std::int32_t dayFemaleMax = 0;
    std::int32_t dayMaleMin = 0;
    std::int32_t dayMaleMax = 0;
    std::int32_t nightFemaleMin = 0;
    std::int32_t nightFemaleMax = 0;
    std::int32_t nightMaleMin = 0;
    std::int32_t nightMaleMax = 0;
    bool valid = false;

    std::int32_t minValue() const noexcept {
        return std::min({dayFemaleMin, dayMaleMin, nightFemaleMin, nightMaleMin});
    }
    std::int32_t maxValue() const noexcept {
        return std::max({dayFemaleMax, dayMaleMax, nightFemaleMax, nightMaleMax});
    }

    static StatRange8 parse(std::string_view text) noexcept {
        StatRange8 r;
        if (text.empty()) {
            return r;
        }
        std::int32_t vals[8]{};
        std::size_t count = 0;
        std::size_t start = 0;
        while (start <= text.size()) {
            if (count >= 8u) {
                return r; // Too many fields (> 8).
            }
            const std::size_t colon = text.find(':', start);
            const std::size_t end = (colon == std::string_view::npos) ? text.size() : colon;
            const std::string_view tok = text.substr(start, end - start);
            if (tok.empty() || detail::dinopedia::isSpaceAscii(static_cast<unsigned char>(tok.front()))) {
                return r;
            }
            std::string tmp(tok);
            errno = 0;
            char* stop = nullptr;
            const long long v = std::strtoll(tmp.c_str(), &stop, 10);
            if (errno == ERANGE || stop == tmp.c_str() || *stop != '\0' ||
                v < std::numeric_limits<std::int32_t>::min() ||
                v > std::numeric_limits<std::int32_t>::max()) {
                return r;
            }
            vals[count++] = static_cast<std::int32_t>(v);
            if (colon == std::string_view::npos) break;
            start = colon + 1;
        }
        if (count == 8u) {
            r.dayFemaleMin = vals[0];
            r.dayFemaleMax = vals[1];
            r.dayMaleMin = vals[2];
            r.dayMaleMax = vals[3];
            r.nightFemaleMin = vals[4];
            r.nightFemaleMax = vals[5];
            r.nightMaleMin = vals[6];
            r.nightMaleMax = vals[7];
            r.valid = true;
        }
        return r;
    }
};

struct DinopediaCard {
    std::string speciesName;
    std::string parentGroup; // e.g. "Herbivore" / "Carnivore"
    std::string description;
    bool isCarnivore = false;
    double walkSpeed = 0.0;
    double runSpeed = 0.0;
    double flightHeight = 0.0;
    std::int32_t numLegs = 4;
    std::int32_t herdSizeMin = 0;
    std::int32_t herdSizeMax = 0;
    StatRange8 weightLbs;
    StatRange8 ageMonths;
    StatRange8 hitPoints;
    StatRange8 tranqPoints;
    StatRange8 attackDamage;
    StatRange8 sizePct;
};

class DinopediaCatalog {
public:
    static DinopediaCatalog buildFromSss(std::string_view sssText) {
        const sss::Document doc = sss::parse(sssText);

        struct RawObj {
            std::string name;
            std::string parent;
            std::map<std::string, sss::Value> fields;
        };

        auto trimAscii = [](std::string_view s) noexcept -> std::string_view {
            while (!s.empty() && detail::dinopedia::isSpaceAscii(static_cast<unsigned char>(s.front()))) {
                s.remove_prefix(1);
            }
            while (!s.empty() && detail::dinopedia::isSpaceAscii(static_cast<unsigned char>(s.back()))) {
                s.remove_suffix(1);
            }
            return s;
        };

        auto lower = [](std::string_view s) {
            std::string out;
            out.reserve(s.size());
            for (unsigned char c : s) {
                if (c >= 'A' && c <= 'Z') {
                    out.push_back(static_cast<char>(c - 'A' + 'a'));
                } else {
                    out.push_back(static_cast<char>(c));
                }
            }
            return out;
        };

        std::vector<RawObj> rawObjs;
        std::map<std::string, std::size_t> byNameLower;

        for (const auto& obj : doc.objects()) {
            RawObj r;
            const std::size_t colon = obj.name.find(':');
            if (colon == std::string::npos) {
                r.name = std::string(trimAscii(obj.name));
            } else {
                r.name = std::string(trimAscii(std::string_view(obj.name).substr(0, colon)));
                r.parent = std::string(trimAscii(std::string_view(obj.name).substr(colon + 1)));
            }
            for (const auto& f : obj.fields) {
                r.fields[lower(f.key)] = f.value;
            }
            const std::string nameLow = lower(r.name);
            if (!nameLow.empty()) {
                byNameLower[nameLow] = rawObjs.size();
            }
            rawObjs.push_back(std::move(r));
        }

        struct ResolvedObject {
            std::map<std::string, sss::Value> fields;
            bool carnivoreAncestor = false;
        };

        auto resolveFields = [&](std::size_t idx) {
            std::vector<std::size_t> chain;
            std::size_t cur = idx;
            bool carnivoreAncestor = false;
            for (int depth = 0; depth < 8; ++depth) {
                chain.push_back(cur);
                if (rawObjs[cur].parent.empty()) break;
                const std::string parentLow = lower(rawObjs[cur].parent);
                if (parentLow == "carnivore") {
                    carnivoreAncestor = true;
                }
                auto it = byNameLower.find(parentLow);
                if (it == byNameLower.end()) break;
                if (std::find(chain.begin(), chain.end(), it->second) != chain.end()) {
                    break; // Break parent inheritance cycle.
                }
                cur = it->second;
            }
            ResolvedObject out;
            out.carnivoreAncestor = carnivoreAncestor;
            for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                for (const auto& kv : rawObjs[*it].fields) {
                    out.fields[kv.first] = kv.second;
                }
            }
            return out;
        };

        auto getString = [](const std::map<std::string, sss::Value>& m, const char* key) -> std::string {
            auto it = m.find(key);
            if (it == m.end()) return {};
            if (const auto* s = std::get_if<std::string>(&it->second)) return *s;
            return {};
        };
        auto getDouble = [](const std::map<std::string, sss::Value>& m, const char* key) -> double {
            auto it = m.find(key);
            if (it == m.end()) return 0.0;
            if (const auto* d = std::get_if<double>(&it->second)) {
                return std::isfinite(*d) ? *d : 0.0;
            }
            if (const auto* i = std::get_if<std::int64_t>(&it->second)) return static_cast<double>(*i);
            return 0.0;
        };
        auto getInt = [](const std::map<std::string, sss::Value>& m, const char* key, std::int32_t def) -> std::int32_t {
            auto it = m.find(key);
            if (it == m.end()) return def;
            if (const auto* i = std::get_if<std::int64_t>(&it->second)) {
                if (*i < std::numeric_limits<std::int32_t>::min() ||
                    *i > std::numeric_limits<std::int32_t>::max()) {
                    return def;
                }
                return static_cast<std::int32_t>(*i);
            }
            if (const auto* d = std::get_if<double>(&it->second)) {
                if (!std::isfinite(*d) ||
                    *d < static_cast<double>(std::numeric_limits<std::int32_t>::min()) ||
                    *d > static_cast<double>(std::numeric_limits<std::int32_t>::max())) {
                    return def;
                }
                return static_cast<std::int32_t>(*d);
            }
            return def;
        };
        auto getBool = [](const std::map<std::string, sss::Value>& m, const char* key) -> bool {
            auto it = m.find(key);
            if (it == m.end()) return false;
            if (const auto* b = std::get_if<bool>(&it->second)) return *b;
            return false;
        };
        auto getPair = [](const std::map<std::string, sss::Value>& m, const char* key, std::int32_t& a, std::int32_t& b) {
            auto it = m.find(key);
            if (it == m.end()) return;
            if (const auto* p = std::get_if<sss::ColonPair>(&it->second)) {
                if (p->first < std::numeric_limits<std::int32_t>::min() ||
                    p->first > std::numeric_limits<std::int32_t>::max() ||
                    p->second < std::numeric_limits<std::int32_t>::min() ||
                    p->second > std::numeric_limits<std::int32_t>::max()) {
                    return;
                }
                a = static_cast<std::int32_t>(p->first);
                b = static_cast<std::int32_t>(p->second);
            } else if (const auto* s = std::get_if<std::string>(&it->second)) {
                const std::size_t col = s->find(':');
                if (col != std::string::npos) {
                    const std::string lhs = s->substr(0, col);
                    const std::string rhs = s->substr(col + 1);
                    if (lhs.empty() || rhs.empty() ||
                        detail::dinopedia::isSpaceAscii(static_cast<unsigned char>(lhs.front())) ||
                        detail::dinopedia::isSpaceAscii(static_cast<unsigned char>(rhs.front()))) {
                        return;
                    }
                    errno = 0;
                    char* stopA = nullptr;
                    const long long va = std::strtoll(lhs.c_str(), &stopA, 10);
                    if (errno == ERANGE || stopA == lhs.c_str() || *stopA != '\0' ||
                        va < std::numeric_limits<std::int32_t>::min() ||
                        va > std::numeric_limits<std::int32_t>::max()) {
                        return;
                    }
                    errno = 0;
                    char* stopB = nullptr;
                    const long long vb = std::strtoll(rhs.c_str(), &stopB, 10);
                    if (errno == ERANGE || stopB == rhs.c_str() || *stopB != '\0' ||
                        vb < std::numeric_limits<std::int32_t>::min() ||
                        vb > std::numeric_limits<std::int32_t>::max()) {
                        return;
                    }
                    a = static_cast<std::int32_t>(va);
                    b = static_cast<std::int32_t>(vb);
                }
            }
        };

        DinopediaCatalog cat;
        for (std::size_t i = 0; i < rawObjs.size(); ++i) {
            const std::string nameLow = lower(rawObjs[i].name);
            // Skip empty/whitespace-only names and abstract template base objects.
            if (nameLow.empty() || nameLow == "dinosaur" || nameLow == "herbivore" ||
                nameLow == "carnivore") {
                continue;
            }
            const auto resolved = resolveFields(i);
            const auto& merged = resolved.fields;
            DinopediaCard card;
            card.speciesName = rawObjs[i].name;
            card.parentGroup = rawObjs[i].parent;
            card.description = getString(merged, "desc");
            card.isCarnivore = getBool(merged, "carnivore") || resolved.carnivoreAncestor;
            card.walkSpeed = getDouble(merged, "walkspeed");
            card.runSpeed = getDouble(merged, "runspeed");
            card.flightHeight = getDouble(merged, "flightheight");
            card.numLegs = getInt(merged, "numlegs", 4);
            getPair(merged, "herdsize", card.herdSizeMin, card.herdSizeMax);
            card.weightLbs = StatRange8::parse(getString(merged, "weight"));
            card.ageMonths = StatRange8::parse(getString(merged, "age"));
            card.hitPoints = StatRange8::parse(getString(merged, "hitpoints"));
            card.tranqPoints = StatRange8::parse(getString(merged, "tranqpoints"));
            card.attackDamage = StatRange8::parse(getString(merged, "attackdamage"));
            card.sizePct = StatRange8::parse(getString(merged, "size"));
            cat.cards_.push_back(std::move(card));
        }

        return cat;
    }

    const std::vector<DinopediaCard>& cards() const noexcept { return cards_; }

    const DinopediaCard* find(std::string_view speciesName) const noexcept {
        bool hasContent = false;
        for (unsigned char c : speciesName) {
            if (!detail::dinopedia::isSpaceAscii(c)) {
                hasContent = true;
                break;
            }
        }
        if (!hasContent) {
            return nullptr;
        }
        for (const auto& c : cards_) {
            if (c.speciesName.size() == speciesName.size() &&
                std::equal(c.speciesName.begin(), c.speciesName.end(), speciesName.begin(),
                           [](unsigned char a, unsigned char b) {
                               const unsigned char la = (a >= 'A' && a <= 'Z') ? static_cast<unsigned char>(a - 'A' + 'a') : a;
                               const unsigned char lb = (b >= 'A' && b <= 'Z') ? static_cast<unsigned char>(b - 'A' + 'a') : b;
                               return la == lb;
                           })) {
                return &c;
            }
        }
        return nullptr;
    }

    std::vector<const DinopediaCard*> filterByDiet(bool carnivore) const {
        std::vector<const DinopediaCard*> out;
        for (const auto& c : cards_) {
            if (c.isCarnivore == carnivore) {
                out.push_back(&c);
            }
        }
        return out;
    }

private:
    std::vector<DinopediaCard> cards_;
};

} // namespace pp::ui
