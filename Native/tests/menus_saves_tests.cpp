#include "assets.hpp"
#include "core/catalog.hpp"
#include "core/equipment.hpp"
#include "core/hunt.hpp"
#include "core/projectiles.hpp"
#include "core/saves.hpp"
#include "profile/sandbox_io.hpp"
#include "ui/career_flow.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

template <class Fn>
void expectThrow(Fn&& fn, const char* msg) {
    bool threw = false;
    try {
        fn();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    pp::require(threw, msg);
}

struct ScopedTempDir {
    std::filesystem::path dir;

    explicit ScopedTempDir(std::string_view tag) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir = std::filesystem::temp_directory_path() /
              ("pp_menus_saves_" + std::string(tag) + "_" + std::to_string(stamp));
        std::filesystem::create_directories(dir);
    }

    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

std::string readWholeFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    pp::require(static_cast<bool>(in), "failed to open corpus file");
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void testSandboxSafety() {
    using pp::profile::SandboxRoot;

    expectThrow([] { SandboxRoot::fromPath(""); }, "empty sandbox path must fail");
    expectThrow([] { SandboxRoot::fromPath("relative/sandbox"); }, "relative sandbox path must fail");
    expectThrow([] { SandboxRoot::fromPath("C:\\"); }, "drive root must fail");
    expectThrow([] { SandboxRoot::fromPath("C:\\temp\\..\\temp"); }, "parent traversal must fail");
    expectThrow([] { SandboxRoot::fromPath("C:\\Users\\x\\AppData\\Roaming\\PrimalPrey"); },
                "AppData path must fail");
    expectThrow([] { SandboxRoot::fromPath("C:\\GameVault\\Primal Prey"); },
                "GameVault path must fail");
    expectThrow([] { SandboxRoot::fromPath("%APPDATA%\\PrimalPrey"); },
                "unexpanded %APPDATA% must fail");
    expectThrow([] { SandboxRoot::fromPath("%LOCALAPPDATA%\\PrimalPrey"); },
                "unexpanded %LOCALAPPDATA% must fail");

    expectThrow([] { SandboxRoot::validateComponent(""); }, "empty component must fail");
    expectThrow([] { SandboxRoot::validateComponent("."); }, "dot component must fail");
    expectThrow([] { SandboxRoot::validateComponent(".."); }, "dotdot component must fail");
    expectThrow([] { SandboxRoot::validateComponent("a/b"); }, "slash component must fail");
    expectThrow([] { SandboxRoot::validateComponent("a\\b"); }, "backslash component must fail");
    expectThrow([] { SandboxRoot::validateComponent("a:b"); }, "colon component must fail");
    expectThrow([] { SandboxRoot::validateComponent("trail."); }, "trailing dot must fail");

    ScopedTempDir tmp("safety");
    const auto root = SandboxRoot::fromPath(tmp.dir);
    pp::require(root.valid(), "temp sandbox root must be valid");
    expectThrow([&] { root.resolveChild("../escape.txt"); }, "escape via resolveChild must fail");
}

void testSandboxPersistenceRoundTrip() {
    ScopedTempDir tmp("persist");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);

    // config.cfg round-trip
    pp::profile::GameConfig cfg;
    cfg.setLastHunter("TestHunter");
    cfg.setHudEnabled(true);
    cfg.setFov(75);
    store.saveConfig(cfg);

    const auto loadedCfg = store.loadConfig();
    pp::require(loadedCfg.lastHunter() == "TestHunter", "last_hunter round-trip");
    pp::require(loadedCfg.hudEnabled() == 1, "cl_hud round-trip");
    pp::require(loadedCfg.fov() == 75, "cl_fov round-trip");

    // Profile lifecycle
    store.createProfile("Alpha");
    store.createProfile("Bravo");
    const auto profiles = store.listProfiles();
    pp::require(profiles.size() == 2u && profiles[0] == "Alpha" && profiles[1] == "Bravo",
                "profile list sorted");
    pp::require(store.deleteProfile("Bravo"), "delete existing profile");
    pp::require(!store.deleteProfile("Missing"), "delete missing profile returns false");
    pp::require(store.listProfiles().size() == 1u, "profile count after delete");

    // DinoPrefs.txt round-trip
    auto prefs = pp::parseSaveScript(
        "-- hunter prefs\r\n"
        "set cl_scopeindex 2\r\n"
        "layout SlotA a:b name.ext:c\r\n");
    pp::profile::upsertSetInt(prefs, "credits", 1250, false);
    store.saveDinoPrefs("Alpha", prefs);
    const auto loadedPrefs = store.loadDinoPrefs("Alpha");
    pp::require(loadedPrefs.has_value(), "DinoPrefs loaded");
    pp::require(pp::profile::getLastSetInt(*loadedPrefs, "cl_scopeindex") == 2,
                "cl_scopeindex round-trip");
    pp::require(pp::profile::getLastSetInt(*loadedPrefs, "credits") == 1250,
                "credits round-trip");
    pp::require(loadedPrefs->entries.size() == 4u, "DinoPrefs entry count");

    // ep*.dat round-trip
    const pp::EpisodeMarker ep{2, 3, "AbCdE"};
    store.saveEpisodeMarker("Alpha", ep);
    const auto loadedEp = store.loadEpisodeMarker("Alpha", 2, 3);
    pp::require(loadedEp.has_value() && loadedEp->firstDigit == 2 &&
                    loadedEp->secondDigit == 3 && loadedEp->token == "AbCdE",
                "ep23.dat round-trip");

    // trophies.txt round-trip
    pp::TrophyObserved obs;
    obs.header = {1, 2, 3};
    obs.rowPrefix = 4;
    obs.firstWord = "TRex";
    obs.secondWord = "Male";
    obs.rowValues = {10, 20, 30, 40, 50, 60, 70, 80, 90};
    obs.subsequentLines = {"0", "", "0", ""};
    store.saveTrophies("Alpha", obs);
    const auto loadedTrophies = store.loadTrophies("Alpha");
    pp::require(loadedTrophies.has_value() &&
                    loadedTrophies->status == pp::TrophyStatus::observedSixLine &&
                    loadedTrophies->observed.has_value(),
                "trophies.txt parsed as observedSixLine");
    pp::require(loadedTrophies->observed->header[0] == 1 &&
                    loadedTrophies->observed->firstWord == "TRex" &&
                    loadedTrophies->observed->secondWord == "Male" &&
                    loadedTrophies->observed->rowValues[8] == 90,
                "trophies.txt fields round-trip");
}

void testCareerFlowSynthetic() {
    using namespace pp::ui;

    const std::string missionsText =
        "object Mission\n{\n  set name \"Base\"\n  set mapname \"cretaceous13.zon\"\n}\n"
        "object Mission11:Mission\n{\n"
        "  set name \"Art Research\"\n"
        "  set desc \"Capture a live Gastonia.\"\n"
        "  set dinodesc \"Hard shell.\"\n"
        "  set timeofday \"12:00\"\n"
        "  set trigger1 \"Gastonia 300 dontCare 1 1 13 0 0 0 0 1 0\"\n"
        "  set wintime \"200\"\n"
        "}\n";

    const std::string projectilesText =
        "object Projectile\n{\n  set DmgType 1\n}\n"
        "object TrankProj:Projectile\n{\n"
        "  set Name \"Tranq Pistol\"\n"
        "  set Desc \"Stuns dinos.\"\n"
        "  set Price 200\n"
        "  set Range 50\n"
        "  set Stun 80\n"
        "  set Ammo 60\n"
        "  set BaseEpisode 1\n"
        "  set SubEpisode 1\n"
        "}\n"
        "object RailProj:Projectile\n{\n"
        "  set Name \"Rail Gun\"\n"
        "  set Price 5000\n"
        "  set BaseEpisode 3\n"
        "  set SubEpisode 1\n"
        "}\n";

    const std::string equipText =
        "object CoverScent\n{\n"
        "  set Name \"Cover Scent\"\n"
        "  set Desc \"Hides hunter scent.\"\n"
        "  set Price 150\n"
        "  set BaseEpisode 1\n"
        "  set SubEpisode 1\n"
        "}\n";

    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(projectilesText),
        pp::parseEquipmentScript(equipText));

    pp::require(catalog.contracts.size() == 1u, "synthetic contract count");
    pp::require(catalog.weapons.size() == 2u, "synthetic weapon count");
    pp::require(catalog.equipment.size() == 1u, "synthetic equipment count");

    CareerFlow flow;
    pp::require(flow.currentScreen() == ScreenId::MainMenu, "starts on MainMenu");
    // Cannot jump straight to ContractSelect without profile
    pp::require(!flow.transitionTo(ScreenId::ContractSelect).ok, "requires active profile");
    // Cannot jump straight from MainMenu to InHunt
    pp::require(!flow.transitionTo(ScreenId::InHunt).ok, "disallowed transition");

    pp::require(flow.transitionTo(ScreenId::ProfileSelect).ok, "to ProfileSelect");
    HunterProfileState profile;
    profile.name = "SyntheticHunter";
    profile.credits = 500;
    pp::require(flow.selectProfile(profile).ok, "select profile");

    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok, "to ContractSelect");
    pp::require(flow.selectContract(catalog, "Mission11").ok, "select Mission11");

    pp::require(flow.transitionTo(ScreenId::LoadoutStore).ok, "to LoadoutStore");
    // Episode gate blocks RailProj (ep 3.1)
    pp::require(!flow.purchaseItem(catalog, StoreItem::Kind::Weapon, "RailProj").ok,
                "episode gate rejects RailProj");
    pp::require(flow.purchaseItem(catalog, StoreItem::Kind::Weapon, "TrankProj").ok,
                "purchase TrankProj");
    pp::require(flow.activeProfile()->credits == 300, "credits deducted for weapon");
    pp::require(flow.equipWeapon("TrankProj").ok, "equip TrankProj");
    pp::require(flow.purchaseItem(catalog, StoreItem::Kind::Equipment, "CoverScent").ok,
                "purchase CoverScent");
    pp::require(flow.activeProfile()->credits == 150, "credits deducted for equipment");
    pp::require(flow.equipEquipment("CoverScent", true).ok, "equip CoverScent");

    pp::require(flow.enterHuntBriefing().ok, "enter HuntBriefing");
    pp::require(flow.currentBriefing().has_value() &&
                    flow.currentBriefing()->equippedWeaponId == "TrankProj" &&
                    flow.currentBriefing()->equippedEquipmentIds.size() == 1u,
                "briefing carries loadout");
    pp::require(flow.transitionTo(ScreenId::Loading).ok, "to Loading");
    pp::require(flow.transitionTo(ScreenId::InHunt).ok, "to InHunt");

    PostHuntOutcome outcome;
    outcome.succeeded = true;
    outcome.missionObjectName = "Mission11";
    outcome.prizeMoney = 300;
    outcome.elapsedSeconds = 120;
    outcome.trophy = TrophyRecord{"Gastonia", "male", 4000, "cretaceous13.zon", "Art Research"};
    pp::require(flow.finishHunt(outcome).ok, "finish hunt -> PostHuntSummary");
    pp::require(flow.currentScreen() == ScreenId::PostHuntSummary, "on PostHuntSummary");
    pp::require(flow.activeProfile()->credits == 450, "prize money credited");
    pp::require(flow.activeProfile()->totalEarned == 300, "totalEarned updated");
    pp::require(flow.activeProfile()->trophies.size() == 1u, "trophy recorded");

    pp::require(flow.transitionTo(ScreenId::TrophyRoom).ok, "to TrophyRoom");
    pp::require(flow.transitionTo(ScreenId::Dinopedia).ok, "to Dinopedia");
    pp::require(flow.transitionTo(ScreenId::MainMenu).ok, "back to MainMenu");
    pp::require(flow.transitionTo(ScreenId::Credits).ok, "to Credits");
    pp::require(flow.transitionTo(ScreenId::MainMenu).ok, "Credits back to MainMenu");
}

void testCorpus(const std::filesystem::path& sssRoot, const std::filesystem::path& catalogPath) {
    using namespace pp::ui;

    const auto missions = pp::parseMissionScript(readWholeFile(sssRoot / "Missions.sss"));
    const auto projectiles = pp::parseProjectileScript(readWholeFile(sssRoot / "Projectiles.sss"));
    const auto equip = pp::parseEquipmentScript(readWholeFile(sssRoot / "Equip.sss"));

    std::unique_ptr<pp::Catalog> dinoCat;
    if (!catalogPath.empty()) {
        pp::Reader reader(catalogPath);
        dinoCat = std::make_unique<pp::Catalog>(reader);
    }

    const auto catalog = CareerCatalog::build(missions, projectiles, equip, dinoCat.get());
    pp::require(!catalog.contracts.empty(), "corpus contracts non-empty");
    pp::require(!catalog.weapons.empty(), "corpus weapons non-empty");
    pp::require(catalog.equipment.size() == 9u, "corpus has 9 equipment items");
    if (dinoCat) {
        pp::require(catalog.catalogRecordCount > 0u, "Dino.cat record count non-zero");
    }

    const auto* m11 = catalog.findContract("Mission11");
    pp::require(m11 != nullptr && m11->mapName == "cretaceous13.zon", "Mission11 loaded");

    CareerFlow flow;
    HunterProfileState profile;
    profile.name = "CorpusHunter";
    profile.credits = 2000;
    pp::require(flow.selectProfile(profile).ok, "corpus select profile");
    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok, "corpus ContractSelect");
    pp::require(flow.selectContract(catalog, "Mission11").ok, "corpus select Mission11");
    pp::require(flow.transitionTo(ScreenId::LoadoutStore).ok, "corpus LoadoutStore");
    // CallBox costs 2500 credits > 2000; Binoculars costs 300 credits (episode 1.1).
    pp::require(!flow.purchaseItem(catalog, StoreItem::Kind::Equipment, "CallBox").ok,
                "corpus CallBox rejected for insufficient credits");
    pp::require(flow.purchaseItem(catalog, StoreItem::Kind::Equipment, "Binoculars").ok,
                "corpus purchase Binoculars");
    pp::require(flow.activeProfile()->credits == 1700, "corpus credits deducted for Binoculars");
    pp::require(flow.equipEquipment("Binoculars", true).ok, "corpus equip Binoculars");
    pp::require(flow.enterHuntBriefing().ok, "corpus briefing");
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::filesystem::path sssRoot;
        std::filesystem::path catalogPath;
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            if (arg == "--sss" && i + 1 < argc) {
                sssRoot = argv[++i];
            } else if (arg == "--catalog" && i + 1 < argc) {
                catalogPath = argv[++i];
            } else {
                std::cerr << "Unknown argument: " << arg << '\n';
                return 2;
            }
        }

        if (!sssRoot.empty()) {
            testCorpus(sssRoot, catalogPath);
            std::cout << "menus_saves_corpus OK\n";
            return 0;
        }

        testSandboxSafety();
        testSandboxPersistenceRoundTrip();
        testCareerFlowSynthetic();
        std::cout << "menus_saves_synthetic OK\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << '\n';
        return 1;
    }
}
