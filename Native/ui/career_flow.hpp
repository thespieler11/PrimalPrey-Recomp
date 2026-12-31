#pragma once

#include "core/catalog.hpp"
#include "core/equipment.hpp"
#include "core/hunt.hpp"
#include "core/projectiles.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp::ui {

inline constexpr bool isSpaceAscii(unsigned char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

inline constexpr std::string_view trimAscii(std::string_view s) noexcept {
    while (!s.empty() && isSpaceAscii(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && isSpaceAscii(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

inline constexpr bool hasNonWhitespace(std::string_view s) noexcept {
    return !trimAscii(s).empty();
}

inline std::optional<std::int32_t> parseInt32(std::string_view s) noexcept {
    s = trimAscii(s);
    if (s.empty()) return std::nullopt;
    std::size_t i = 0;
    bool negative = false;
    if (s[i] == '-') {
        negative = true;
        ++i;
    } else if (s[i] == '+') {
        ++i;
    }
    if (i >= s.size()) return std::nullopt;
    const std::uint64_t limit = negative
        ? static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max()) + 1u
        : static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max());
    std::uint64_t acc = 0;
    for (; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < '0' || c > '9') return std::nullopt;
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (acc > (limit - digit) / 10u) return std::nullopt;
        acc = acc * 10u + digit;
    }
    if (negative) {
        if (acc == static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max()) + 1u) {
            return std::numeric_limits<std::int32_t>::min();
        }
        return -static_cast<std::int32_t>(acc);
    }
    return static_cast<std::int32_t>(acc);
}

// Authentic Primal Prey 1.0.0.1 Menu & Career Flow screens.
// Screen layout strings cited from _local_disasm/strings_gameplay.txt:
//   MainMenu         0x005F0269  "layout s screen:mainmenu mainmenu.scr"
//   ProfileSelect    0x005EE308  "create_hunter" / 0x005F8900 "screens.scr:createhunter"
//   ContractSelect   0x005EE2E8  "mission_select" / 0x005F6158 "screens.scr:choosemission"
//   LoadoutStore     (in-career gear selection backed by Projectiles.sss / Equip.sss)
//   HuntBriefing     0x005F5EE4  "gameinfo screens.scr:missionstartdialog"
//   Loading          0x005EE318  "loading_screen" / 0x005F5FD4 "screens.scr:loadingscreen"
//   InHunt           (active hunt handoff state)
//   PostHuntSummary  0x005F543C  "screens.scr:missioncompletedialog" / 0x005F1250 "windialog"
//   TrophyRoom       0x005F5564  "session init trophy_gallery 1" / 0x005FC524 "STrophyRoom::STrophyRoom"
//   Dinopedia        0x005EE348  "dinopedia_screen" / 0x005FC6C4 "screens.scr:dinopedia"
//   Credits          0x005EE338  "credit_screen" / 0x005F04D4 "screens.scr:credits"
enum class ScreenId : std::uint8_t {
    MainMenu = 0u,
    ProfileSelect,
    ContractSelect,
    LoadoutStore,
    HuntBriefing,
    Loading,
    InHunt,
    PostHuntSummary,
    TrophyRoom,
    Dinopedia,
    Credits,
};

inline std::string_view screenName(ScreenId id) noexcept {
    switch (id) {
        case ScreenId::MainMenu: return "mainmenu";
        case ScreenId::ProfileSelect: return "create_hunter";
        case ScreenId::ContractSelect: return "mission_select";
        case ScreenId::LoadoutStore: return "loadout_store";
        case ScreenId::HuntBriefing: return "missionstartdialog";
        case ScreenId::Loading: return "loading_screen";
        case ScreenId::InHunt: return "in_hunt";
        case ScreenId::PostHuntSummary: return "missioncompletedialog";
        case ScreenId::TrophyRoom: return "trophy_gallery";
        case ScreenId::Dinopedia: return "dinopedia_screen";
        case ScreenId::Credits: return "credit_screen";
    }
    return "unknown";
}

// Authentic loadout selection limits from _local_disasm/strings_gameplay.txt:
//   0x005F8180  "Choose any two weapons to take on the hunt."
//   0x005F81B8  "Choose any three equipment items to take on the hunt."
inline constexpr std::size_t kMaxLoadoutWeapons = 2u;
inline constexpr std::size_t kMaxLoadoutEquipment = 3u;

struct EpisodeRank {
    int baseEpisode = 1; // 1..4
    int subEpisode = 1;  // 1..3

    bool meets(int reqBase, int reqSub) const noexcept {
        if (baseEpisode != reqBase) return baseEpisode > reqBase;
        return subEpisode >= reqSub;
    }

    bool meets(const EpisodeRank& req) const noexcept {
        return meets(req.baseEpisode, req.subEpisode);
    }

    bool operator==(const EpisodeRank& rhs) const noexcept {
        return baseEpisode == rhs.baseEpisode && subEpisode == rhs.subEpisode;
    }

    bool operator<(const EpisodeRank& rhs) const noexcept {
        if (baseEpisode != rhs.baseEpisode) return baseEpisode < rhs.baseEpisode;
        return subEpisode < rhs.subEpisode;
    }

    // Normalize out-of-range ranks (e.g. from corrupted saves) to [1..4, 1..3].
    void clamp() noexcept {
        if (baseEpisode < 1) baseEpisode = 1;
        if (baseEpisode > 4) baseEpisode = 4;
        if (subEpisode < 1) subEpisode = 1;
        if (subEpisode > 3) subEpisode = 3;
    }

    // Advance one sub-episode (1.1->1.2->1.3->2.1 ... capped at 4.3).
    bool advance() noexcept {
        clamp();
        if (baseEpisode >= 4 && subEpisode >= 3) {
            baseEpisode = 4;
            subEpisode = 3;
            return false;
        }
        if (subEpisode < 3) {
            ++subEpisode;
        } else {
            ++baseEpisode;
            subEpisode = 1;
        }
        return true;
    }
};

struct StoreItem {
    enum class Kind : std::uint8_t { Weapon = 0u, Equipment = 1u };

    Kind kind = Kind::Weapon;
    std::string id;          // SSS object id (e.g. "TrankProj", "CoverScent")
    std::string displayName; // SSS "name"
    std::string description; // SSS "desc"
    std::int64_t price = 0;
    std::int64_t uiRangeBar = 0;
    std::int64_t uiStunBar = 0;
    std::int64_t uiAmmoBar = 0;
    int baseEpisode = 0;
    int subEpisode = 0;
    std::string ssmSource;
    std::string ssmName;
};

struct ContractEntry {
    std::string objectName;
    std::string displayName;
    std::string description;
    std::string dinoDesc;
    std::string mapName;
    std::string timeOfDay;
    std::int32_t winWeight = 0;
    std::int32_t winTime = 0;
    std::int32_t rewardCredits = 0;
    std::int32_t specialKind = 0;
    bool perTakePayFlag = false;
    bool isRandom = false;
    bool isTrophyHunt = false;
    int triggerCount = 0;
    int requiredBaseEpisode = 1;
    int requiredSubEpisode = 1;
};

struct CareerCatalog {
    std::vector<ContractEntry> contracts;
    std::vector<StoreItem> weapons;
    std::vector<StoreItem> equipment;
    std::size_t catalogRecordCount = 0; // Optional Dino.cat record count for verification.

    const ContractEntry* findContract(std::string_view objectName) const noexcept {
        const std::string_view trimmed = trimAscii(objectName);
        if (trimmed.empty()) return nullptr;
        for (const auto& c : contracts) {
            if (detail::hunt::iequalsAscii(trimAscii(c.objectName), trimmed)) return &c;
        }
        return nullptr;
    }

    const StoreItem* findWeapon(std::string_view id) const noexcept {
        const std::string_view trimmed = trimAscii(id);
        if (trimmed.empty()) return nullptr;
        for (const auto& w : weapons) {
            if (detail::hunt::iequalsAscii(trimAscii(w.id), trimmed)) return &w;
        }
        return nullptr;
    }

    const StoreItem* findEquipment(std::string_view id) const noexcept {
        const std::string_view trimmed = trimAscii(id);
        if (trimmed.empty()) return nullptr;
        for (const auto& e : equipment) {
            if (detail::hunt::iequalsAscii(trimAscii(e.id), trimmed)) return &e;
        }
        return nullptr;
    }

    static CareerCatalog build(const MissionScript& missions,
                               const ProjectileScript& projectiles,
                               const EquipmentScript& equip,
                               const Catalog* dinoCatalog = nullptr) {
        CareerCatalog cat;
        if (dinoCatalog != nullptr) {
            cat.catalogRecordCount = dinoCatalog->records.size();
        }

        for (const auto& m : missions.missions) {
            // Skip abstract template objects ("Mission" and "RandomMission").
            if (detail::hunt::iequalsAscii(m.objectName, "Mission") ||
                detail::hunt::iequalsAscii(m.objectName, "RandomMission")) {
                continue;
            }
            ContractEntry entry;
            entry.objectName = std::string(trimAscii(m.objectName));
            entry.displayName = hasNonWhitespace(m.displayName)
                                    ? std::string(trimAscii(m.displayName))
                                    : entry.objectName;
            entry.mapName = std::string(trimAscii(m.mapName));
            entry.isRandom = m.isRandom;
            entry.isTrophyHunt = m.isTrophyHunt;
            entry.triggerCount = static_cast<int>(m.triggers.size());

            if (auto it = m.resolvedFields.find("desc"); it != m.resolvedFields.end()) {
                entry.description = std::string(trimAscii(it->second));
            }
            if (auto it = m.resolvedFields.find("dinodesc"); it != m.resolvedFields.end()) {
                entry.dinoDesc = std::string(trimAscii(it->second));
            }
            if (m.resolvedFields.find("timeofday") != m.resolvedFields.end()) {
                char buf[8]{};
                std::snprintf(buf, sizeof(buf), "%02d:%02d", m.timeOfDayHour, m.timeOfDayMinute);
                entry.timeOfDay = buf;
            }
            if (auto it = m.resolvedFields.find("winweight"); it != m.resolvedFields.end()) {
                if (auto v = parseInt32(it->second)) entry.winWeight = *v;
            }
            if (auto it = m.resolvedFields.find("wintime"); it != m.resolvedFields.end()) {
                if (auto v = parseInt32(it->second)) entry.winTime = *v;
            }

            std::int64_t paySum = 0;
            for (const auto& trig : m.triggers) {
                paySum += static_cast<std::int64_t>(trig.pay);
            }
            if (m.triggers.size() == 1u) {
                entry.specialKind = m.triggers[0].special;
                entry.perTakePayFlag = (m.triggers[0].quantity == 0);
            }
            if (paySum > std::numeric_limits<std::int32_t>::max()) {
                paySum = std::numeric_limits<std::int32_t>::max();
            } else if (paySum < std::numeric_limits<std::int32_t>::min()) {
                paySum = std::numeric_limits<std::int32_t>::min();
            }
            entry.rewardCredits = static_cast<std::int32_t>(paySum);

            // Derive episode/sub-episode from MissionXY naming (e.g. Mission11 -> ep 1, sub 1).
            if (entry.objectName.size() >= 9 &&
                detail::hunt::iequalsAscii(std::string_view(entry.objectName).substr(0, 7), "Mission")) {
                const char c1 = entry.objectName[7];
                const char c2 = entry.objectName[8];
                if (c1 >= '1' && c1 <= '4') entry.requiredBaseEpisode = c1 - '0';
                if (c2 >= '1' && c2 <= '3') entry.requiredSubEpisode = c2 - '0';
            }

            cat.contracts.push_back(std::move(entry));
        }

        for (const auto& p : projectiles.projectiles) {
            if (!p.ui.hasUiMetadata) {
                continue;
            }
            // Projectiles.sss FoamProj ("Stun Gun") is cut content ("removed because it sucked")
            // that reuses ElectronGun's model; exclude it from the store catalog.
            {
                std::string pid(trimAscii(p.id));
                std::string pname(trimAscii(p.ui.displayName));
                for (char& c : pid) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                for (char& c : pname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (pid == "foamproj" || pname == "stun gun") {
                    continue;
                }
            }
            StoreItem item;
            item.kind = StoreItem::Kind::Weapon;
            item.id = std::string(trimAscii(p.id));
            item.displayName = hasNonWhitespace(p.ui.displayName)
                                   ? std::string(trimAscii(p.ui.displayName))
                                   : item.id;
            item.description = std::string(trimAscii(p.ui.description));
            item.price = p.ui.price;
            item.uiRangeBar = p.ui.uiRangeBar;
            item.uiStunBar = p.ui.uiStunBar;
            item.uiAmmoBar = p.ui.uiAmmoBar;
            item.baseEpisode = static_cast<int>(p.ui.baseEpisode);
            item.subEpisode = static_cast<int>(p.ui.subEpisode);
            item.ssmSource = std::string(trimAscii(p.ui.ssmSource));
            item.ssmName = std::string(trimAscii(p.ui.ssmName));
            cat.weapons.push_back(std::move(item));
        }

        for (const auto& e : equip.items) {
            // Equip.sss defines MappingDevice (Price 0) for the TSU map, but it is not a
            // store/loadout item: the original PrimalPrey.exe equipment table at VA
            // 0x005F7D7C holds exactly 8 ids (Binoculars, Nightvision, CallBox,
            // CoverScent, WeaponScope, DinoBait, StasisMine, ThermalOptics) and the
            // original help says "Mapping Device (TSU) - always present".
            if (detail::hunt::iequalsAscii(trimAscii(e.id), "MappingDevice")) {
                continue;
            }
            StoreItem item;
            item.kind = StoreItem::Kind::Equipment;
            item.id = std::string(trimAscii(e.id));
            item.displayName = hasNonWhitespace(e.ui.displayName)
                                   ? std::string(trimAscii(e.ui.displayName))
                                   : item.id;
            item.description = std::string(trimAscii(e.ui.description));
            item.price = e.ui.price;
            item.uiRangeBar = e.ui.uiRangeBar;
            item.uiStunBar = e.ui.uiStunBar;
            item.uiAmmoBar = e.ui.uiAmmoBar;
            item.baseEpisode = static_cast<int>(e.ui.baseEpisode);
            item.subEpisode = static_cast<int>(e.ui.subEpisode);
            item.ssmSource = std::string(trimAscii(e.ui.ssmSource));
            item.ssmName = std::string(trimAscii(e.ui.ssmName));
            cat.equipment.push_back(std::move(item));
        }

        auto sortByPriceAsc = [](std::vector<StoreItem>& items) {
            std::stable_sort(items.begin(), items.end(),
                             [](const StoreItem& a, const StoreItem& b) {
                                 if (a.price != b.price) return a.price < b.price;
                                 if (a.baseEpisode != b.baseEpisode) return a.baseEpisode < b.baseEpisode;
                                 if (a.subEpisode != b.subEpisode) return a.subEpisode < b.subEpisode;
                                 return a.displayName < b.displayName;
                             });
        };
        sortByPriceAsc(cat.weapons);
        sortByPriceAsc(cat.equipment);

        return cat;
    }
};

struct TrophyRecord {
    std::string species;
    std::string sex;       // "male" / "female" / "unknown"
    std::int32_t weight = 0;
    std::string mapName;
    std::string missionName;
};

struct MissionScoreRecord {
    std::int32_t bestWeight = 0;      // Highest scored weight (lbs)
    std::int32_t bestTimeSeconds = 0; // Lowest completion time (seconds; 0 = unrecorded)
};

struct HunterProfileState {
    std::string name;
    // Original Primal Prey: a new hunter starts with $0 and must buy/select a weapon.
    std::int64_t credits = 0;
    std::int64_t totalEarned = 0; // "Total money earned to date: $" VA 0x005EE714
    EpisodeRank unlockedEpisode{};
    std::set<std::string> ownedWeapons;
    std::set<std::string> ownedEquipment;
    std::string equippedWeaponId;
    std::vector<std::string> equippedWeaponIds;
    std::set<std::string> equippedEquipmentIds;
    std::set<std::string> completedMissions;
    std::map<std::string, MissionScoreRecord> missionRecords;
    std::vector<TrophyRecord> trophies;

    bool isWeaponEquipped(std::string_view weaponId) const noexcept {
        const std::string_view target = trimAscii(weaponId);
        if (target.empty()) {
            return false;
        }
        if (detail::hunt::iequalsAscii(trimAscii(equippedWeaponId), target)) {
            return true;
        }
        for (const auto& wid : equippedWeaponIds) {
            if (detail::hunt::iequalsAscii(trimAscii(wid), target)) {
                return true;
            }
        }
        return false;
    }
};

struct HuntBriefingData {
    std::string hunterName;
    std::string contractObjectName;
    std::string contractDisplayName;
    std::string description;
    std::string dinoDesc;
    std::string mapName;
    std::string timeOfDay;
    std::int32_t rewardCredits = 0;
    std::int32_t specialKind = 0;
    bool perTakePayFlag = false;
    std::int32_t winTimeSeconds = 0;
    std::string equippedWeaponId;
    std::vector<std::string> equippedWeaponIds;
    std::vector<std::string> equippedEquipmentIds;
};

struct PostHuntOutcome {
    bool succeeded = false;
    std::string missionObjectName;
    std::int32_t prizeMoney = 0; // "Prize money: " VA 0x005EE974
    std::int32_t scoredWeight = 0;
    std::int32_t elapsedSeconds = 0;
    std::string notes;
    std::optional<TrophyRecord> trophy;
    // Hunter died (MissionFailureReason::HunterDowned): the weapon used on that hunt is lost.
    bool hunterDied = false;
    // Weapon in hand when the hunter died (empty = fall back to the equipped weapon).
    std::string weaponUsedId;
    // Filled by finishHunt with the original death dialog text.
    std::string deathMessage;
    std::string lostWeaponId;
};

struct TransitionResult {
    bool ok = false;
    std::string error;

    static TransitionResult success() { return {true, {}}; }
    static TransitionResult fail(std::string msg) { return {false, std::move(msg)}; }
};

class CareerFlow {
public:
    CareerFlow() = default;

    ScreenId currentScreen() const noexcept { return screen_; }
    const std::optional<HunterProfileState>& activeProfile() const noexcept { return activeProfile_; }
    std::optional<HunterProfileState>& activeProfile() noexcept { return activeProfile_; }
    const std::optional<ContractEntry>& selectedContract() const noexcept { return selectedContract_; }
    const std::optional<HuntBriefingData>& currentBriefing() const noexcept { return briefing_; }
    const std::optional<PostHuntOutcome>& lastOutcome() const noexcept { return lastOutcome_; }
    std::optional<PostHuntOutcome>& mutableLastOutcome() noexcept { return lastOutcome_; }

    TransitionResult transitionTo(ScreenId target) {
        if (target == screen_) {
            return TransitionResult::success();
        }
        if (!isTransitionAllowed(screen_, target)) {
            return TransitionResult::fail(
                "transition not allowed from " + std::string(screenName(screen_)) +
                " to " + std::string(screenName(target)));
        }
        if ((target == ScreenId::ContractSelect || target == ScreenId::LoadoutStore ||
             target == ScreenId::TrophyRoom) &&
            !activeProfile_.has_value()) {
            return TransitionResult::fail("active hunter profile required");
        }
        if (target == ScreenId::HuntBriefing && !selectedContract_.has_value()) {
            return TransitionResult::fail("selected contract required for hunt briefing");
        }
        if (target == ScreenId::Loading && !briefing_.has_value()) {
            return TransitionResult::fail("hunt briefing required before loading");
        }
        if (target == ScreenId::PostHuntSummary && !lastOutcome_.has_value()) {
            return TransitionResult::fail("post-hunt outcome required for summary");
        }
        screen_ = target;
        return TransitionResult::success();
    }

    TransitionResult selectProfile(HunterProfileState profile) {
        if (!hasNonWhitespace(profile.name)) {
            return TransitionResult::fail("hunter name must not be empty");
        }
        profile.name = std::string(trimAscii(profile.name));
        profile.unlockedEpisode.clamp();
        normalizeEquippedWeaponSlots(profile);
        auto trimStringSet = [](std::set<std::string>& values) {
            std::set<std::string> clean;
            for (const auto& v : values) {
                const std::string_view trimmed = trimAscii(v);
                if (!trimmed.empty()) {
                    clean.emplace(trimmed);
                }
            }
            values = std::move(clean);
        };
        trimStringSet(profile.ownedWeapons);
        trimStringSet(profile.ownedEquipment);
        trimStringSet(profile.equippedEquipmentIds);
        // Older saves may carry the Mapping Device as equipped gear; it is always
        // present and must not occupy one of the three equipment slots.
        for (auto it = profile.equippedEquipmentIds.begin();
             it != profile.equippedEquipmentIds.end();) {
            if (detail::hunt::iequalsAscii(trimAscii(*it), "MappingDevice")) {
                it = profile.equippedEquipmentIds.erase(it);
            } else {
                ++it;
            }
        }
        trimStringSet(profile.completedMissions);
        for (auto& t : profile.trophies) {
            t.species = std::string(trimAscii(t.species));
            t.sex = std::string(trimAscii(t.sex));
            t.mapName = std::string(trimAscii(t.mapName));
            t.missionName = std::string(trimAscii(t.missionName));
        }
        activeProfile_ = std::move(profile);
        selectedContract_.reset();
        briefing_.reset();
        return TransitionResult::success();
    }

    void clearProfile() {
        activeProfile_.reset();
        selectedContract_.reset();
        briefing_.reset();
        lastOutcome_.reset();
        screen_ = ScreenId::MainMenu;
    }

    TransitionResult selectContract(const CareerCatalog& catalog,
                                    std::string_view contractObjectName,
                                    bool enforceEpisodeGate = false) {
        if (!activeProfile_.has_value()) {
            return TransitionResult::fail("no active hunter profile");
        }
        const std::string_view trimmed = trimAscii(contractObjectName);
        const ContractEntry* entry = catalog.findContract(trimmed);
        if (!entry) {
            return TransitionResult::fail("contract not found: " + std::string(trimmed));
        }
        const int effectiveSubEp =
            (entry->isTrophyHunt || entry->isRandom) ? 1 : entry->requiredSubEpisode;
        if (enforceEpisodeGate &&
            !activeProfile_->unlockedEpisode.meets(entry->requiredBaseEpisode,
                                                   effectiveSubEp)) {
            return TransitionResult::fail("episode requirement not met for contract " + entry->objectName);
        }
        selectedContract_ = *entry;
        return TransitionResult::success();
    }

    std::vector<const ContractEntry*> availableContracts(const CareerCatalog& catalog,
                                                         bool enforceEpisodeGate = true) const {
        std::vector<const ContractEntry*> out;
        for (const auto& c : catalog.contracts) {
            if (!enforceEpisodeGate ||
                (activeProfile_.has_value() &&
                 activeProfile_->unlockedEpisode.meets(
                     c.requiredBaseEpisode,
                     (c.isTrophyHunt || c.isRandom) ? 1 : c.requiredSubEpisode))) {
                out.push_back(&c);
            }
        }
        return out;
    }

    bool unlockEpisode(EpisodeRank rank) {
        if (!activeProfile_.has_value()) {
            return false;
        }
        rank.clamp();
        activeProfile_->unlockedEpisode.clamp();
        if (activeProfile_->unlockedEpisode < rank) {
            activeProfile_->unlockedEpisode = rank;
            return true;
        }
        return false;
    }

    bool unlockNextEpisode() {
        if (!activeProfile_.has_value()) {
            return false;
        }
        return activeProfile_->unlockedEpisode.advance();
    }

    TransitionResult purchaseItem(const CareerCatalog& catalog, StoreItem::Kind kind, std::string_view itemId, bool enforceEpisodeGate = true) {
        if (!activeProfile_.has_value()) {
            return TransitionResult::fail("no active hunter profile");
        }
        const std::string_view trimmed = trimAscii(itemId);
        const StoreItem* item = (kind == StoreItem::Kind::Weapon)
                                    ? catalog.findWeapon(trimmed)
                                    : catalog.findEquipment(trimmed);
        if (!item) {
            return TransitionResult::fail("store item not found: " + std::string(trimmed));
        }
        auto& owned = (kind == StoreItem::Kind::Weapon)
                          ? activeProfile_->ownedWeapons
                          : activeProfile_->ownedEquipment;
        if (findSetCaseInsensitive(owned, item->id) != owned.end()) {
            return TransitionResult::success(); // already owned
        }
        if (enforceEpisodeGate && !activeProfile_->unlockedEpisode.meets(item->baseEpisode, item->subEpisode)) {
            return TransitionResult::fail("episode requirement not met for " + item->id);
        }
        if (item->price < 0) {
            return TransitionResult::fail("invalid negative price for " + item->id);
        }
        if (activeProfile_->credits < item->price) {
            return TransitionResult::fail(
                "insufficient credits: " + item->id + " will cost " +
                std::to_string(item->price) + " Credits.");
        }
        activeProfile_->credits -= item->price;
        owned.insert(item->id);
        return TransitionResult::success();
    }

    TransitionResult equipWeapon(std::string_view weaponId) {
        if (!activeProfile_.has_value()) {
            return TransitionResult::fail("no active hunter profile");
        }
        const std::string_view key = trimAscii(weaponId);
        const auto ownedIt = findSetCaseInsensitive(activeProfile_->ownedWeapons, key);
        if (ownedIt == activeProfile_->ownedWeapons.end()) {
            return TransitionResult::fail("weapon not owned: " + std::string(key));
        }
        const std::string canonicalKey(trimAscii(*ownedIt));
        normalizeEquippedWeaponSlots(*activeProfile_);
        auto& slots = activeProfile_->equippedWeaponIds;
        auto it = findVectorCaseInsensitive(slots, canonicalKey);
        if (it != slots.end()) {
            *it = canonicalKey;
            std::swap(slots.front(), *it);
        } else if (slots.empty()) {
            slots.push_back(canonicalKey);
        } else {
            slots.front() = canonicalKey;
        }
        activeProfile_->equippedWeaponId = canonicalKey;
        return TransitionResult::success();
    }

    TransitionResult equipWeaponSlot(std::string_view weaponId, bool equipped) {
        if (!activeProfile_.has_value()) {
            return TransitionResult::fail("no active hunter profile");
        }
        const std::string_view key = trimAscii(weaponId);
        normalizeEquippedWeaponSlots(*activeProfile_);
        auto& slots = activeProfile_->equippedWeaponIds;
        if (equipped) {
            const auto ownedIt = findSetCaseInsensitive(activeProfile_->ownedWeapons, key);
            if (ownedIt == activeProfile_->ownedWeapons.end()) {
                return TransitionResult::fail("weapon not owned: " + std::string(key));
            }
            const std::string canonicalKey(trimAscii(*ownedIt));
            if (findVectorCaseInsensitive(slots, canonicalKey) == slots.end()) {
                if (slots.size() >= kMaxLoadoutWeapons) {
                    return TransitionResult::fail(
                        "cannot equip more than " + std::to_string(kMaxLoadoutWeapons) +
                        " weapons");
                }
                slots.push_back(canonicalKey);
            }
            if (!hasNonWhitespace(activeProfile_->equippedWeaponId)) {
                activeProfile_->equippedWeaponId = slots.front();
            }
        } else {
            slots.erase(
                std::remove_if(slots.begin(), slots.end(),
                               [key](std::string_view w) noexcept {
                                   return detail::hunt::iequalsAscii(trimAscii(w), key);
                               }),
                slots.end());
            if (detail::hunt::iequalsAscii(trimAscii(activeProfile_->equippedWeaponId), key)) {
                activeProfile_->equippedWeaponId = slots.empty() ? std::string{} : slots.front();
            }
        }
        return TransitionResult::success();
    }

    TransitionResult equipEquipment(std::string_view equipmentId, bool equipped) {
        if (!activeProfile_.has_value()) {
            return TransitionResult::fail("no active hunter profile");
        }
        const std::string_view key = trimAscii(equipmentId);
        if (equipped) {
            const auto ownedIt = findSetCaseInsensitive(activeProfile_->ownedEquipment, key);
            if (ownedIt == activeProfile_->ownedEquipment.end()) {
                return TransitionResult::fail("equipment not owned: " + std::string(key));
            }
            const std::string canonicalKey(trimAscii(*ownedIt));
            if (findSetCaseInsensitive(activeProfile_->equippedEquipmentIds, canonicalKey) ==
                activeProfile_->equippedEquipmentIds.end()) {
                if (activeProfile_->equippedEquipmentIds.size() >= kMaxLoadoutEquipment) {
                    return TransitionResult::fail(
                        "cannot equip more than " + std::to_string(kMaxLoadoutEquipment) +
                        " equipment items");
                }
                activeProfile_->equippedEquipmentIds.insert(canonicalKey);
            }
        } else {
            for (auto it = activeProfile_->equippedEquipmentIds.begin();
                 it != activeProfile_->equippedEquipmentIds.end();) {
                if (detail::hunt::iequalsAscii(trimAscii(*it), key)) {
                    it = activeProfile_->equippedEquipmentIds.erase(it);
                } else {
                    ++it;
                }
            }
        }
        return TransitionResult::success();
    }

    TransitionResult prepareHuntBriefing() {
        if (!activeProfile_.has_value()) {
            return TransitionResult::fail("no active hunter profile");
        }
        if (!selectedContract_.has_value()) {
            return TransitionResult::fail("no contract selected");
        }
        HuntBriefingData b;
        b.hunterName = std::string(trimAscii(activeProfile_->name));
        b.contractObjectName = std::string(trimAscii(selectedContract_->objectName));
        b.contractDisplayName = std::string(trimAscii(selectedContract_->displayName));
        b.description = std::string(trimAscii(selectedContract_->description));
        b.dinoDesc = std::string(trimAscii(selectedContract_->dinoDesc));
        b.mapName = std::string(trimAscii(selectedContract_->mapName));
        b.timeOfDay = std::string(trimAscii(selectedContract_->timeOfDay));
        b.rewardCredits = selectedContract_->rewardCredits;
        b.specialKind = selectedContract_->specialKind;
        b.perTakePayFlag = selectedContract_->perTakePayFlag;
        b.winTimeSeconds = selectedContract_->winTime;
        b.equippedWeaponId = std::string(trimAscii(activeProfile_->equippedWeaponId));
        b.equippedWeaponIds.reserve(activeProfile_->equippedWeaponIds.size() + 1u);
        for (const auto& wid : activeProfile_->equippedWeaponIds) {
            const std::string_view trimmed = trimAscii(wid);
            if (!trimmed.empty() && !containsVectorCaseInsensitive(b.equippedWeaponIds, trimmed)) {
                b.equippedWeaponIds.emplace_back(trimmed);
            }
        }
        if (b.equippedWeaponIds.empty() && !b.equippedWeaponId.empty()) {
            b.equippedWeaponIds.push_back(b.equippedWeaponId);
        } else if (b.equippedWeaponId.empty() && !b.equippedWeaponIds.empty()) {
            b.equippedWeaponId = b.equippedWeaponIds.front();
        }
        b.equippedEquipmentIds.reserve(activeProfile_->equippedEquipmentIds.size());
        for (const auto& eid : activeProfile_->equippedEquipmentIds) {
            const std::string_view trimmed = trimAscii(eid);
            if (!trimmed.empty()) {
                b.equippedEquipmentIds.emplace_back(trimmed);
            }
        }
        briefing_ = std::move(b);
        return TransitionResult::success();
    }

    TransitionResult enterHuntBriefing() {
        const auto prep = prepareHuntBriefing();
        if (!prep.ok) {
            return prep;
        }
        return transitionTo(ScreenId::HuntBriefing);
    }

    TransitionResult finishHunt(PostHuntOutcome outcome) {
        if (screen_ != ScreenId::InHunt) {
            return TransitionResult::fail("cannot finish hunt when not in active hunt");
        }
        if (!activeProfile_.has_value()) {
            return TransitionResult::fail("no active hunter profile");
        }
        outcome.missionObjectName = std::string(trimAscii(outcome.missionObjectName));
        outcome.deathMessage.clear();
        outcome.lostWeaponId.clear();
        if (outcome.hunterDied && !outcome.succeeded) {
            // Dying on a hunt loses the weapons equipped during that mission so they must be rebought.
            std::vector<std::string> toLose;
            auto pushUnique = [&](std::string_view candidate) {
                const std::string trimmed(trimAscii(candidate));
                if (trimmed.empty()) return;
                for (const auto& existing : toLose) {
                    if (detail::hunt::iequalsAscii(existing, trimmed)) return;
                }
                toLose.push_back(trimmed);
            };
            pushUnique(outcome.weaponUsedId);
            for (const auto& eq : activeProfile_->equippedWeaponIds) {
                pushUnique(eq);
            }
            pushUnique(activeProfile_->equippedWeaponId);

            std::vector<std::string> lostCanonical;
            for (const auto& candidate : toLose) {
                auto ownedIt = findSetCaseInsensitive(activeProfile_->ownedWeapons, candidate);
                if (ownedIt != activeProfile_->ownedWeapons.end()) {
                    const std::string canonical(trimAscii(*ownedIt));
                    activeProfile_->ownedWeapons.erase(ownedIt);
                    auto& slots = activeProfile_->equippedWeaponIds;
                    slots.erase(std::remove_if(slots.begin(), slots.end(),
                                               [&canonical](const std::string& w) {
                                                   return detail::hunt::iequalsAscii(trimAscii(w), canonical);
                                               }),
                                slots.end());
                    if (detail::hunt::iequalsAscii(trimAscii(activeProfile_->equippedWeaponId), canonical)) {
                        activeProfile_->equippedWeaponId.clear();
                    }
                    lostCanonical.push_back(canonical);
                }
            }
            if (activeProfile_->equippedWeaponId.empty() && !activeProfile_->equippedWeaponIds.empty()) {
                activeProfile_->equippedWeaponId = activeProfile_->equippedWeaponIds.front();
            }
            if (!lostCanonical.empty()) {
                outcome.lostWeaponId = lostCanonical.front();
                if (lostCanonical.size() == 1u) {
                    outcome.deathMessage = "You have lost your " + lostCanonical.front();
                } else {
                    std::string joined;
                    for (std::size_t i = 0u; i < lostCanonical.size(); ++i) {
                        if (i > 0u) joined += " and ";
                        joined += lostCanonical[i];
                    }
                    outcome.deathMessage = "You have lost your " + joined;
                }
            } else {
                outcome.deathMessage = "You have died.";
            }
            outcome.notes = outcome.deathMessage;
        }
        if (outcome.succeeded) {
            if (outcome.prizeMoney > 0) {
                constexpr std::int64_t kMaxI64 = std::numeric_limits<std::int64_t>::max();
                const std::int64_t prize = outcome.prizeMoney;
                activeProfile_->credits =
                    (activeProfile_->credits > kMaxI64 - prize)
                        ? kMaxI64
                        : activeProfile_->credits + prize;
                activeProfile_->totalEarned =
                    (activeProfile_->totalEarned > kMaxI64 - prize)
                        ? kMaxI64
                        : activeProfile_->totalEarned + prize;
            }
            if (!outcome.missionObjectName.empty()) {
                activeProfile_->completedMissions.insert(outcome.missionObjectName);
                std::int32_t weightVal = outcome.scoredWeight;
                if (weightVal <= 0 && outcome.trophy.has_value() && outcome.trophy->weight > 0) {
                    weightVal = outcome.trophy->weight;
                }
                auto& rec = activeProfile_->missionRecords[outcome.missionObjectName];
                if (weightVal > rec.bestWeight) {
                    rec.bestWeight = weightVal;
                }
                if (outcome.elapsedSeconds > 0 &&
                    (rec.bestTimeSeconds <= 0 || outcome.elapsedSeconds < rec.bestTimeSeconds)) {
                    rec.bestTimeSeconds = outcome.elapsedSeconds;
                }
            }
        }
        if (outcome.trophy.has_value() && hasNonWhitespace(outcome.trophy->species)) {
            outcome.trophy->species = std::string(trimAscii(outcome.trophy->species));
            outcome.trophy->sex = hasNonWhitespace(outcome.trophy->sex)
                                      ? std::string(trimAscii(outcome.trophy->sex))
                                      : std::string("unknown");
            outcome.trophy->mapName = std::string(trimAscii(outcome.trophy->mapName));
            outcome.trophy->missionName = std::string(trimAscii(outcome.trophy->missionName));
            activeProfile_->trophies.push_back(*outcome.trophy);
        }
        lastOutcome_ = std::move(outcome);
        return transitionTo(ScreenId::PostHuntSummary);
    }

private:
    static std::set<std::string>::const_iterator findSetCaseInsensitive(
        const std::set<std::string>& values,
        std::string_view key) noexcept {
        const std::string_view target = trimAscii(key);
        if (target.empty()) {
            return values.end();
        }
        for (auto it = values.begin(); it != values.end(); ++it) {
            if (detail::hunt::iequalsAscii(trimAscii(*it), target)) {
                return it;
            }
        }
        return values.end();
    }

    static std::vector<std::string>::iterator findVectorCaseInsensitive(
        std::vector<std::string>& values,
        std::string_view key) noexcept {
        const std::string_view target = trimAscii(key);
        if (target.empty()) {
            return values.end();
        }
        for (auto it = values.begin(); it != values.end(); ++it) {
            if (detail::hunt::iequalsAscii(trimAscii(*it), target)) {
                return it;
            }
        }
        return values.end();
    }

    static bool containsVectorCaseInsensitive(
        const std::vector<std::string>& values,
        std::string_view key) noexcept {
        const std::string_view target = trimAscii(key);
        if (target.empty()) {
            return false;
        }
        for (const auto& v : values) {
            if (detail::hunt::iequalsAscii(trimAscii(v), target)) {
                return true;
            }
        }
        return false;
    }

    static void normalizeEquippedWeaponSlots(HunterProfileState& profile) {
        profile.equippedWeaponId = std::string(trimAscii(profile.equippedWeaponId));
        std::vector<std::string> cleanWeaponIds;
        cleanWeaponIds.reserve(profile.equippedWeaponIds.size() + 1u);
        for (const auto& wid : profile.equippedWeaponIds) {
            const std::string_view trimmed = trimAscii(wid);
            if (!trimmed.empty() && !containsVectorCaseInsensitive(cleanWeaponIds, trimmed)) {
                cleanWeaponIds.emplace_back(trimmed);
            }
        }
        if (cleanWeaponIds.empty() && !profile.equippedWeaponId.empty()) {
            cleanWeaponIds.push_back(profile.equippedWeaponId);
        } else if (!cleanWeaponIds.empty() && profile.equippedWeaponId.empty()) {
            profile.equippedWeaponId = cleanWeaponIds.front();
        }
        profile.equippedWeaponIds = std::move(cleanWeaponIds);
    }

    static bool isTransitionAllowed(ScreenId from, ScreenId to) noexcept {
        switch (from) {
            case ScreenId::MainMenu:
                return to == ScreenId::ProfileSelect ||
                       to == ScreenId::ContractSelect ||
                       to == ScreenId::TrophyRoom ||
                       to == ScreenId::Dinopedia ||
                       to == ScreenId::Credits;
            case ScreenId::ProfileSelect:
                return to == ScreenId::MainMenu ||
                       to == ScreenId::ContractSelect;
            case ScreenId::ContractSelect:
                return to == ScreenId::MainMenu ||
                       to == ScreenId::ProfileSelect ||
                       to == ScreenId::LoadoutStore ||
                       to == ScreenId::HuntBriefing ||
                       to == ScreenId::TrophyRoom;
            case ScreenId::LoadoutStore:
                return to == ScreenId::ContractSelect ||
                       to == ScreenId::HuntBriefing ||
                       to == ScreenId::Loading ||
                       to == ScreenId::MainMenu;
            case ScreenId::HuntBriefing:
                return to == ScreenId::ContractSelect ||
                       to == ScreenId::LoadoutStore ||
                       to == ScreenId::Loading;
            case ScreenId::Loading:
                return to == ScreenId::InHunt ||
                       to == ScreenId::ContractSelect;
            case ScreenId::InHunt:
                return to == ScreenId::PostHuntSummary ||
                       to == ScreenId::Loading ||
                       to == ScreenId::MainMenu;
            case ScreenId::PostHuntSummary:
                return to == ScreenId::TrophyRoom ||
                       to == ScreenId::ContractSelect ||
                       to == ScreenId::MainMenu;
            case ScreenId::TrophyRoom:
                return to == ScreenId::MainMenu ||
                       to == ScreenId::ContractSelect ||
                       to == ScreenId::Dinopedia;
            case ScreenId::Dinopedia:
                return to == ScreenId::MainMenu ||
                       to == ScreenId::TrophyRoom;
            case ScreenId::Credits:
                return to == ScreenId::MainMenu;
        }
        return false;
    }

    ScreenId screen_ = ScreenId::MainMenu;
    std::optional<HunterProfileState> activeProfile_;
    std::optional<ContractEntry> selectedContract_;
    std::optional<HuntBriefingData> briefing_;
    std::optional<PostHuntOutcome> lastOutcome_;
};

} // namespace pp::ui
